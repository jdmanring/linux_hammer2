/*
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2026-2027 James Manring
 *
 * Linux: a log for small saves, which upstream has not.
 *
 * An fsync(2) commits: the data, the inode, the index blocks above it, the
 * free map and a volume header, four writes at the least and two of them one
 * after the other.  With this log an fsync(2) of a file that was saved before
 * writes one record, the bytes written since and the file's size and times,
 * and the blocks follow with the next commit.  After a power cut the mount
 * puts the records' bytes into their files and commits.
 *
 * The log is blocks 41 to 63 of the first four zones, which nothing else uses,
 * on a volume of one disk mounted with "savelog".  The header then carries
 * version 4, which a driver without the log refuses.  All four copies of it do
 * before the first record, since a mount takes an older one where the newest
 * is damaged.
 *
 * What keeps an acknowledged save:
 *
 * - A record names its base, the PFS root's block table as the last header
 *   has it (hammer2_savelog_base()).  It counts on that base alone.
 * - A commit that moves the base contains every file with a record on the old
 *   one: a saved inode is HAMMER2_INODE_LOGGED and counted in save_files, its
 *   flush writes its dirty pages and ends both, and while the count is not 0
 *   neither root nor header is written.
 * - No record is written while a commit runs: it holds save_gate for writing.
 *   A saver waits for it rather than commit, or every save beside a commit
 *   would be one more.
 * - Buffers go out one at a time, each with REQ_FUA.  A save is answered with
 *   its buffer, and a buffer that fails shuts the log until the next commit.
 *
 * Order of locks: i_rwsem, save_gate, ip->lock, the log's lock.  Nobody commits
 * with the gate held.
 */

#include "hammer2.h"
#include "hammer2_mount.h"
#include "hammer2_xxhash.h"

#include <linux/bio.h>
#include <linux/pagemap.h>
#include <linux/random.h>

#define HAMMER2_SAVELOG_MAGIC	0x31474f4c56415332ULL	/* "2SAVLOG1" */
#define HAMMER2_SAVELOG_BLOCKS	(64 - HAMMER2_ZONE_FREEMAP_END)
#define HAMMER2_SAVELOG_AREA	((loff_t)HAMMER2_SAVELOG_BLOCKS * HAMMER2_PBUFSIZE)
#define HAMMER2_SAVELOG_ZONES	4
#define HAMMER2_SAVELOG_UNIT	4096		/* a write is a multiple of it */

/* On the disk, little endian as the rest of the volume. */
struct hammer2_savelog_head {
	uint64_t	check;		/* XXH64 of what follows, to length */
	uint64_t	magic;
	uint32_t	length;		/* of the buffer */
	uint32_t	nrec;
	struct uuid	fsid;
	uint64_t	base;
	uint64_t	run;		/* drawn when the log starts anew */
	uint64_t	seq;		/* one more than the buffer's before it */
} __packed;

struct hammer2_savelog_rec {
	uint64_t	inum;
	uint64_t	size;
	uint64_t	mtime;
	uint32_t	npiece;
	uint32_t	unused;
} __packed;	/* then the pieces' places, then their bytes */

struct hammer2_savelog_piece {
	uint64_t	pos;
	uint64_t	len;
} __packed;

struct hammer2_savelog {
	struct mutex	lock;
	wait_queue_head_t answer[2];	/* savers in an odd, an even buffer */
	wait_queue_head_t turn;		/* the one who writes the next buffer */
	wait_queue_head_t room;		/* who found the open buffer full */
	hammer2_pfs_t	*pmp;		/* whose records are in it, or NULL */
	bool		found;		/* they are of an earlier mount */
	bool		failed;
	bool		writing;	/* the other buffer is on its way */
	unsigned int	open;		/* the buffer records go to */
	struct page	*buf[2];
	size_t		len;		/* used of it */
	uint32_t	nrec;
	uint64_t	run;
	uint64_t	seq;		/* of the open buffer */
	uint64_t	done;		/* all up to it are on the disk */
	loff_t		pos;		/* in the log, of the open buffer */
	loff_t		size;
};

static unsigned long hammer2_savelog_count[2];
module_param_array_named(savelog_count, hammer2_savelog_count, ulong, NULL,
    0444);
MODULE_PARM_DESC(savelog_count, "fsync calls the log took, records a mount replayed");

/* Where on the disk a place in the log is. */
static sector_t
hammer2_savelog_sector(loff_t pos)
{
	loff_t at = pos % HAMMER2_SAVELOG_AREA;

	return ((pos / HAMMER2_SAVELOG_AREA * HAMMER2_ZONE_BYTES64 +
	    HAMMER2_ZONE_FREEMAP_END * HAMMER2_PBUFSIZE + at) >> SECTOR_SHIFT);
}

/* A buffer of any length has to fit, so that a reader finds the next one. */
static loff_t
hammer2_savelog_next(loff_t pos, size_t len)
{
	pos += len;
	if (pos % HAMMER2_SAVELOG_AREA + HAMMER2_PBUFSIZE >
	    HAMMER2_SAVELOG_AREA)
		pos = roundup(pos, HAMMER2_SAVELOG_AREA);
	return (pos);
}

static int
hammer2_savelog_io(hammer2_dev_t *hmp, struct page *page, loff_t pos,
    size_t len, blk_opf_t opf)
{
	struct bio_vec bvec;
	struct bio bio;
	int error;

	bio_init(&bio, file_bdev(hmp->bdev_file), &bvec, 1, opf);
	bio.bi_iter.bi_sector = hammer2_savelog_sector(pos);
	__bio_add_page(&bio, page, len, 0);
	error = hammer2_bio_wait(&bio);
	bio_uninit(&bio);
	return (error);
}

/*
 * What a record lies on: the PFS's tree as the header on the disk has it.  Its
 * blocks' places, tids and check codes are in the table, so no two trees
 * have one value.  Never 0, which is not known.
 */
static uint64_t
hammer2_savelog_base(hammer2_pfs_t *pmp)
{
	struct {
		hammer2_blockset_t blockset;
		struct uuid clid;
	} *on;
	uint64_t base;

	on = kmalloc_obj(*on, GFP_NOFS | __GFP_NOFAIL);
	hammer2_spin_ex(&pmp->blockset_spin);
	on->blockset = pmp->pfs_iroot_blocksets[0];
	hammer2_spin_unex(&pmp->blockset_spin);
	on->clid = pmp->pfs_clid;
	base = XXH64(on, sizeof(*on), XXH_HAMMER2_SEED) ?: 1;
	kfree(on);
	return (base);
}

static bool
hammer2_savelog_ready(hammer2_dev_t *hmp)
{
	return (hmp->volsync.version == HAMMER2_VOL_VERSION_OPTIONS &&
	    (hmp->volsync.reserved00A0[0] & HAMMER2_VOL_OPT_ALL));
}

static void
hammer2_savelog_restart(struct hammer2_savelog *log)
{
	log->pmp = NULL;
	log->found = false;
	log->failed = false;
	log->pos = 0;
	log->run = get_random_u64();
	log->done = log->seq - 1;	/* a commit has the rest */
	log->nrec = 0;
	log->len = sizeof(struct hammer2_savelog_head);
}

/*
 * The file changed.  With more, in a way no record carries: its next save is
 * a commit.  Called once the change can be seen by a writeback, or with the
 * inode lock held over it.
 */
void
hammer2_save_changed(hammer2_inode_t *ip, bool more)
{
	s64 gen = atomic64_inc_return(&ip->save_gen);

	if (more)
		WRITE_ONCE(ip->save_more, gen);
}

/* A write(2) put len bytes at pos; i_rwsem is held. */
void
hammer2_save_wrote(hammer2_inode_t *ip, loff_t pos, size_t len)
{
	struct hammer2_save_range *last = ip->save_n ?
	    &ip->save_range[ip->save_n - 1] : NULL;

	if (last && last->pos + last->len == pos) {
		last->len += len;
	} else if (last && pos >= last->pos &&
	    pos + len <= last->pos + last->len) {
		;
	} else if (ip->save_n < HAMMER2_SAVE_RANGES) {
		ip->save_range[ip->save_n].pos = pos;
		ip->save_range[ip->save_n++].len = len;
	} else {
		hammer2_save_changed(ip, true);
		return;
	}
	hammer2_save_changed(ip, false);
}

/*
 * A commit that began when save_gen was gen has the file as it was then.
 * i_rwsem is not held: where a write came since, all stays as it is.
 */
void
hammer2_save_committed(hammer2_inode_t *ip, s64 gen)
{
	struct hammer2_savelog *log = ip->pmp->savelog;
	struct inode *inode = ip->vp;

	if (log == NULL || !inode_trylock(inode))
		return;
	mutex_lock(&log->lock);
	if (atomic64_read(&ip->save_gen) == gen) {
		WRITE_ONCE(ip->save_clean, gen);
		ip->save_n = 0;
	}
	mutex_unlock(&log->lock);
	inode_unlock(inode);
}

/* A page of the file was not written, and is clean in memory all the same. */
void
hammer2_page_lost(struct address_space *mapping, int error)
{
	hammer2_inode_t *ip = VTOI(mapping->host);

	if ((ip->flags & HAMMER2_INODE_LOGGED) && !(ip->flags & HAMMER2_INODE_LOST))
		hprintf("save log: inode %llu lost a page, error %d: no more commits until the next mount\n",
		    (long long)ip->meta.inum, error);
	atomic_set_int(&ip->flags, HAMMER2_INODE_LOST);
	WRITE_ONCE(ip->pmp->save_lost, 1);
	mapping_set_error(mapping, error);
}

/* The next commit has to contain the inode, with its pages. */
static void
hammer2_save_owe(hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp = ip->pmp;

	if (READ_ONCE(ip->flags) & HAMMER2_INODE_LOGGED)
		return;
	hammer2_mtx_ex(&ip->lock);
	if ((ip->flags & HAMMER2_INODE_LOGGED) == 0) {
		atomic_inc(&pmp->save_files);
		atomic_set_int(&ip->flags, HAMMER2_INODE_LOGGED);
	}
	hammer2_inode_touch(ip);
	hammer2_mtx_unlock(&ip->lock);
	hammer2_sync_mark(pmp, ip, 0);
}

/*
 * A commit has flushed the inode and its pages; its lock is held.  With a page
 * lost the record is all there is of it, and has to stay: nothing of the PFS
 * is committed from here on, and the next mount replays it.
 */
void
hammer2_save_paid(hammer2_inode_t *ip)
{
	if ((ip->flags & (HAMMER2_INODE_LOGGED | HAMMER2_INODE_LOST)) ==
	    HAMMER2_INODE_LOGGED) {
		atomic_clear_int(&ip->flags, HAMMER2_INODE_LOGGED);
		atomic_dec(&ip->pmp->save_files);
	}
}

/* The file's record goes into the open buffer.  False where a page is gone. */
static bool
hammer2_savelog_put(struct hammer2_savelog *log, hammer2_inode_t *ip)
{
	struct address_space *mapping = ip->vp->i_mapping;
	char *buf = page_address(log->buf[log->open]);
	struct hammer2_savelog_rec *rec = (void *)(buf + log->len);
	struct hammer2_savelog_piece *piece = (void *)(rec + 1);
	char *to = (char *)(piece + ip->save_n);
	struct folio *folio;
	loff_t pos, end;
	size_t n;
	int i;

	rec->inum = ip->meta.inum;
	rec->size = i_size_read(ip->vp);
	rec->mtime = READ_ONCE(ip->meta.mtime);
	rec->npiece = ip->save_n;
	rec->unused = 0;
	for (i = 0; i < ip->save_n; i++) {
		piece[i].pos = pos = ip->save_range[i].pos;
		piece[i].len = ip->save_range[i].len;
		for (end = pos + piece[i].len; pos < end; pos += n, to += n) {
			folio = filemap_get_folio(mapping, pos >> PAGE_SHIFT);
			if (IS_ERR(folio))
				return (false);
			if (!folio_test_uptodate(folio)) {
				folio_put(folio);
				return (false);
			}
			n = min_t(loff_t, end - pos,
			    folio_size(folio) - offset_in_folio(folio, pos));
			memcpy_from_folio(to, folio,
			    offset_in_folio(folio, pos), n);
			folio_put(folio);
		}
	}
	log->len = round_up(to - buf, sizeof(uint64_t));
	memset(to, 0, buf + log->len - to);
	log->nrec++;
	return (true);
}

/* Close the open buffer and write it, once the one before is answered. */
static void
hammer2_savelog_write(hammer2_dev_t *hmp, struct hammer2_savelog *log,
    uint64_t base)
{
	struct page *page = log->buf[log->open];
	struct hammer2_savelog_head *head = page_address(page);
	size_t len = round_up(log->len, HAMMER2_SAVELOG_UNIT);
	loff_t pos = log->pos;
	uint64_t seq = log->seq;
	int error;

	memset((char *)head + log->len, 0, len - log->len);
	head->magic = HAMMER2_SAVELOG_MAGIC;
	head->length = len;
	head->nrec = log->nrec;
	head->fsid = hmp->voldata.fsid;
	head->base = base;
	head->run = log->run;
	head->seq = seq;
	head->check = XXH64(&head->magic, len - sizeof(head->check),
	    XXH_HAMMER2_SEED);

	log->writing = true;
	log->open ^= 1;
	log->len = sizeof(*head);
	log->nrec = 0;
	log->seq++;
	log->pos = hammer2_savelog_next(pos, len);
	mutex_unlock(&log->lock);
	wake_up_all(&log->room);

	if (log->failed || HAMMER2_DEBUG_CACHE_FLUSH(4))
		error = -EIO;
	else
		error = hammer2_savelog_io(hmp, page, pos, len,
		    REQ_OP_WRITE | REQ_FUA | REQ_META);

	mutex_lock(&log->lock);
	log->writing = false;
	if (error) {
		hprintf("save log: write failed %d, saves commit\n", error);
		log->failed = true;
	} else {
		log->done = seq;
	}
	mutex_unlock(&log->lock);
	wake_up(&log->turn);
	wake_up_all(&log->answer[seq & 1]);
}

/*
 * An fsync(2) by one record.  False where it has to be a commit: nothing was
 * promised then, and the commit takes what a record may have.
 */
bool
hammer2_savelog_fsync(struct inode *inode)
{
	hammer2_inode_t *ip = VTOI(inode);
	hammer2_pfs_t *pmp = ip->pmp;
	struct hammer2_savelog *log = pmp->savelog;
	hammer2_dev_t *hmp;
	size_t need;
	uint64_t seq, base;
	bool leads, saved = false;
	int i;

	if (log == NULL || !S_ISREG(inode->i_mode))
		return (false);
	hmp = pmp->pfs_hmps[0];
again:
	inode_lock_shared(inode);
	down_read(&pmp->save_gate);
	base = pmp->save_base;
	if (base == 0 || READ_ONCE(ip->save_more) > READ_ONCE(ip->save_clean) ||
	    (READ_ONCE(ip->flags) & (HAMMER2_INODE_CREATING |
	    HAMMER2_INODE_DELETING | HAMMER2_INODE_LOST)) ||
	    inode->i_nlink == 0 ||	/* the replay finds it by its number */
	    (READ_ONCE(ip->meta.op_flags) & HAMMER2_OPFLAG_DIRECTDATA) ||
	    mapping_writably_mapped(inode->i_mapping) ||
	    hammer2_sync_whole(pmp) || hammer2_save_room(ip) == 0)
		goto out;

	mutex_lock(&log->lock);
	if (log->failed || (log->pmp && log->pmp != pmp)) {
		mutex_unlock(&log->lock);
		goto out;
	}
	if (ip->save_n == 0) {
		/* Another caller's record has it, or a commit had. */
		seq = ip->save_seq;
		leads = false;
		mutex_unlock(&log->lock);
		goto wait;
	}
	need = sizeof(struct hammer2_savelog_rec) + sizeof(uint64_t) +
	    ip->save_n * sizeof(struct hammer2_savelog_piece);
	for (i = 0; i < ip->save_n; i++)
		need += ip->save_range[i].len;
	if (sizeof(struct hammer2_savelog_head) + need > HAMMER2_PBUFSIZE ||
	    log->pos + HAMMER2_PBUFSIZE > log->size) {
		mutex_unlock(&log->lock);
		goto out;
	}
	seq = log->seq;
	if (log->len + need > HAMMER2_PBUFSIZE) {
		mutex_unlock(&log->lock);
		up_read(&pmp->save_gate);
		inode_unlock_shared(inode);
		wait_event(log->room, READ_ONCE(log->seq) != seq);
		goto again;
	}
	if (!hammer2_savelog_put(log, ip)) {
		mutex_unlock(&log->lock);
		goto out;
	}
	log->pmp = pmp;
	leads = log->nrec == 1;
	ip->save_n = 0;
	ip->save_seq = seq;
	mutex_unlock(&log->lock);
	hammer2_save_owe(ip);
wait:
	inode_unlock_shared(inode);
	if (leads) {
		mutex_lock(&log->lock);
		while (log->writing) {
			mutex_unlock(&log->lock);
			wait_event(log->turn, !READ_ONCE(log->writing));
			mutex_lock(&log->lock);
		}
		hammer2_savelog_write(hmp, log, base);
	}
	wait_event(log->answer[seq & 1], READ_ONCE(log->done) >= seq ||
	    READ_ONCE(log->failed));
	saved = READ_ONCE(log->done) >= seq;
	up_read(&pmp->save_gate);
	if (saved)
		__atomic_fetch_add(&hammer2_savelog_count[0], 1,
		    __ATOMIC_RELAXED);
	return (saved);
out:
	up_read(&pmp->save_gate);
	inode_unlock_shared(inode);
	return (false);
}

/*
 * The end of a sync of the PFS, with the gate held: what its records lie on
 * from here on.  Not known where a step failed, or while a header that failed
 * is still owed, and then there are no records.
 */
void
hammer2_savelog_commit(hammer2_pfs_t *pmp, u_int failed, u_int written)
{
	struct hammer2_savelog *log = pmp->savelog;
	hammer2_dev_t *hmp = pmp->pfs_hmps[0];
	uint64_t base = 0;

	if (log == NULL)
		return;
	if (READ_ONCE(hmp->volflush_errors) == failed &&
	    !READ_ONCE(pmp->sync_short) && !hammer2_dev_in_error(hmp) &&
	    hammer2_savelog_ready(hmp) &&
	    (pmp->save_base || READ_ONCE(hmp->volhdrs_written) != written))
		base = hammer2_savelog_base(pmp);
	mutex_lock(&log->lock);
	if (base && base != pmp->save_last && (log->pmp == pmp ||
	    log->pmp == NULL))
		hammer2_savelog_restart(log);
	if (base)
		pmp->save_last = base;
	pmp->save_base = base;
	mutex_unlock(&log->lock);
}

void
hammer2_savelog_free(hammer2_dev_t *hmp)
{
	struct hammer2_savelog *log = hmp->savelog;
	int i;

	if (log == NULL)
		return;
	for (i = 0; i < 2; i++)
		if (log->buf[i])
			__free_pages(log->buf[i], get_order(HAMMER2_PBUFSIZE));
	kfree(log);
	hmp->savelog = NULL;
}

/* A PFS goes, and its records are nobody's.  hammer2_mntlk is held. */
void
hammer2_savelog_forget(hammer2_dev_t *hmp, hammer2_pfs_t *pmp)
{
	if (hmp->savelog && hmp->savelog->pmp == pmp)
		hammer2_savelog_restart(hmp->savelog);
}

/* Read the buffer at pos and say whether it is a first one, or follows last. */
static bool
hammer2_savelog_read(hammer2_dev_t *hmp, struct page *page, loff_t pos,
    const struct hammer2_savelog_head *last)
{
	struct hammer2_savelog_head *head = page_address(page);

	return (hammer2_savelog_io(hmp, page, pos, HAMMER2_PBUFSIZE,
	    REQ_OP_READ | REQ_META) == 0 &&
	    head->magic == HAMMER2_SAVELOG_MAGIC &&
	    head->length >= sizeof(*head) && head->length <= HAMMER2_PBUFSIZE &&
	    head->length % HAMMER2_SAVELOG_UNIT == 0 &&
	    bcmp(&head->fsid, &hmp->voldata.fsid, sizeof(head->fsid)) == 0 &&
	    (last == NULL || (head->run == last->run &&
	    head->base == last->base && head->seq == last->seq + 1)) &&
	    head->check == XXH64(&head->magic, head->length -
	    sizeof(head->check), XXH_HAMMER2_SEED));
}

static int
hammer2_savelog_alloc(hammer2_dev_t *hmp)
{
	struct hammer2_savelog *log;
	int i;

	/* an old header counts no volumes, and version 4's count is tested */
	if (hmp->nvolumes != 1 || hammer2_dev_is_conn(hmp) ||
	    hmp->voldata.version < HAMMER2_VOL_VERSION_MULTI_VOLUMES ||
	    bdev_logical_block_size(file_bdev(hmp->bdev_file)) >
	    HAMMER2_SAVELOG_UNIT) {
		hprintf("save log: not for this volume\n");
		return (0);
	}
	log = kzalloc_obj(*log, GFP_KERNEL);
	if (log == NULL)
		return (ENOMEM);
	mutex_init(&log->lock);
	init_waitqueue_head(&log->answer[0]);
	init_waitqueue_head(&log->answer[1]);
	init_waitqueue_head(&log->turn);
	init_waitqueue_head(&log->room);
	log->seq = 1;
	hmp->savelog = log;
	for (i = 0; i < 2; i++) {
		log->buf[i] = alloc_pages(GFP_KERNEL | __GFP_COMP,
		    get_order(HAMMER2_PBUFSIZE));
		if (log->buf[i] == NULL) {
			hammer2_savelog_free(hmp);
			return (ENOMEM);
		}
	}
	for (i = 0; i < HAMMER2_SAVELOG_ZONES &&
	    hmp->voldata.volu_size >= i * HAMMER2_ZONE_BYTES64 +
	    HAMMER2_SEGSIZE; i++)
		log->size += HAMMER2_SAVELOG_AREA;
	hammer2_savelog_restart(log);
	return (0);
}

/*
 * The device's first mount, with its PFSs known.  A recovery, which is ahead of
 * this, moves no PFS's tree.  Whose saves are in the log is asked of each PFS.
 */
int
hammer2_savelog_open(hammer2_dev_t *hmp)
{
	struct hammer2_savelog_head *head;
	struct hammer2_savelog *log;
	hammer2_pfs_t *pmp;
	int error;

	if ((hammer2_vol_opts(hmp) & HAMMER2_VOL_OPT_SAVELOG) == 0)
		return (0);
	error = hammer2_savelog_alloc(hmp);
	log = hmp->savelog;
	if (error || log == NULL ||
	    !hammer2_savelog_read(hmp, log->buf[0], 0, NULL))
		return (error);
	head = page_address(log->buf[0]);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry)
		if (pmp->pfs_hmps[0] == hmp &&
		    hammer2_savelog_base(pmp) == head->base) {
			log->pmp = pmp;
			log->found = true;
		}
	return (0);
}

/*
 * The mount's option is carried out by the header of the next commit, and the
 * log is used from there on.  hammer2_mntlk is held.
 */
static int
hammer2_savelog_option(hammer2_dev_t *hmp)
{
	const uint64_t both = HAMMER2_VOL_OPT_SAVELOG |
	    HAMMER2_VOL_OPT_SMALLBLOCKS;
	hammer2_volume_data_t *vol = &hmp->voldata;
	uint64_t opts = hammer2_vol_opts(hmp), want = opts;
	hammer2_pfs_t *pmp;
	bool used = false, others = false;
	int error = 0, i;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (hmp->savelog && pmp->savelog == hmp->savelog)
			used = true;		/* since a mount before */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i)
			if (pmp->pfs_hmps[i] == hmp && pmp->iroot &&
			    (pmp->iroot->cluster.nchains > 1 ||
			    READ_ONCE(pmp->remote_ever)))
				others = true;
	}
	if ((opts & HAMMER2_VOL_OPT_SAVELOG) &&
	    (hmp->hflags & HMNT2_NOSAVELOG) && !used) {
		if (hmp->savelog && hmp->savelog->found) {
			hprintf("save log: stays on, %s has saves waiting in it\n",
			    hmp->savelog->pmp->pfs_names[0]);
		} else {
			hammer2_savelog_free(hmp);
			want &= ~HAMMER2_VOL_OPT_SAVELOG;
		}
	} else if (!(opts & HAMMER2_VOL_OPT_SAVELOG) &&
	    (hmp->hflags & HMNT2_SAVELOG)) {
		error = hammer2_savelog_alloc(hmp);
		if (error == 0 && hmp->savelog)
			want |= HAMMER2_VOL_OPT_SAVELOG;
	}
	if (!(opts & HAMMER2_VOL_OPT_SMALLBLOCKS) &&
	    (hmp->hflags & HMNT2_SMALLBLOCKS)) {
		if (hmp->nvolumes != 1 || hammer2_dev_is_conn(hmp) || others ||
		    hmp->voldata.version < HAMMER2_VOL_VERSION_MULTI_VOLUMES)
			hprintf("small blocks: not for a volume of version 1, of several devices or with a part in a cluster\n");
		else
			want |= HAMMER2_VOL_OPT_SMALLBLOCKS;
	}
	if (error || want == opts)
		return (error);

	hammer2_voldata_lock(hmp);
	if (want & both) {
		if (opts == 0)
			want |= (uint64_t)vol->version << 8;
		vol->reserved00A0[0] = want & ~(uint64_t)HAMMER2_VOL_OPT_ALL;
		vol->version = HAMMER2_VOL_VERSION_OPTIONS;
	} else {
		vol->version = (opts >> 8) & 0xff;
		vol->reserved00A0[0] = 0;
	}
	hammer2_voldata_modify_head(hmp);
	hammer2_voldata_unlock(hmp);
	return (0);
}

struct hammer2_savelog_run {
	char		*data;
	size_t		len;
	struct dentry	**file;		/* a record's each */
	unsigned int	nrec;
};

/*
 * Go through the records.  The first time each file is found and each number
 * is checked, and nothing changes; the second time they are put.
 */
static int
hammer2_savelog_walk(struct super_block *sb, struct hammer2_savelog_run *run,
    bool put)
{
	struct hammer2_savelog_head *head;
	struct hammer2_savelog_rec *rec;
	struct hammer2_savelog_piece *piece;
	struct inode *inode;
	hammer2_inode_t *ip;
	char *p, *end, *from;
	unsigned int n = 0, i, k;
	uint64_t size;
	int error;

	for (p = run->data; p < run->data + run->len; p = end) {
		head = (void *)p;
		end = p + head->length;
		p += sizeof(*head);
		for (i = 0; i < head->nrec; i++, n++) {
			rec = (void *)p;
			piece = (void *)(rec + 1);
			if (n >= run->nrec ||
			    end - p < sizeof(*rec) || rec->npiece == 0 ||
			    rec->npiece > HAMMER2_SAVE_RANGES ||
			    end - (char *)piece < rec->npiece * sizeof(*piece))
				goto bad;
			from = (char *)(piece + rec->npiece);
			if (!put) {
				run->file[n] = hammer2_get_inode(sb, rec->inum, 0);
				if (IS_ERR(run->file[n])) {
					error = PTR_ERR(run->file[n]);
					run->file[n] = NULL;
					hprintf("save log: inode %llu of a record: error %d\n",
					    rec->inum, error);
					return (error);
				}
			}
			inode = d_inode(run->file[n]);
			ip = VTOI(inode);
			/* the size the records before this one leave */
			size = ip->save_seq ?: i_size_read(inode);
			if (!put && (!S_ISREG(inode->i_mode) ||
			    rec->size < size || rec->size > sb->s_maxbytes ||
			    (ip->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA)))
				goto bad;
			for (k = 0; k < rec->npiece; k++) {
				if (piece[k].len == 0 ||
				    piece[k].len > end - from ||
				    piece[k].pos > rec->size ||
				    piece[k].len > rec->size - piece[k].pos)
					goto bad;
				size = max(size, piece[k].pos + piece[k].len);
				if (put) {
					error = hammer2_save_apply(inode,
					    piece[k].pos, from, piece[k].len,
					    rec->mtime);
					if (error) {
						hprintf("save log: inode %llu: error %d\n",
						    rec->inum, error);
						return (error);
					}
				}
				from += piece[k].len;
			}
			if (!put && size != rec->size)
				goto bad;
			if (put)
				hammer2_save_owe(ip);
			else
				ip->save_seq = size;	/* which is not 0 */
			p += round_up(from - p, sizeof(uint64_t));
			if (p > end)
				goto bad;
		}
	}
	return (0);
bad:
	hprintf("save log: record %u is not one this driver wrote\n", n);
	return (-EUCLEAN);
}

static int
hammer2_savelog_replay(struct super_block *sb, hammer2_dev_t *hmp)
{
	struct hammer2_savelog *log = hmp->savelog;
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	struct hammer2_savelog_head *head = page_address(log->buf[0]);
	struct hammer2_savelog_head *last = NULL;
	struct hammer2_savelog_run run = { };
	unsigned int i;
	loff_t pos = 0;
	int error = -ENOMEM;

	/* until every record is in its file a commit must not end them */
	atomic_inc(&pmp->save_files);
	run.data = kvmalloc(log->size, GFP_KERNEL);
	if (run.data == NULL)
		return (error);
	while (pos + HAMMER2_PBUFSIZE <= log->size &&
	    hammer2_savelog_read(hmp, log->buf[0], pos, last)) {
		last = memcpy(run.data + run.len, head, head->length);
		run.len += head->length;
		if (head->nrec > HAMMER2_PBUFSIZE / sizeof(struct hammer2_savelog_rec))
			break;
		run.nrec += head->nrec;
		pos = hammer2_savelog_next(pos, head->length);
	}
	run.file = kvcalloc(run.nrec + 1, sizeof(*run.file), GFP_KERNEL);
	if (run.file == NULL)
		goto done;
	error = hammer2_savelog_walk(sb, &run, false);
	if (error)
		goto done;
	error = hammer2_savelog_walk(sb, &run, true);
	if (error == 0) {
		atomic_dec(&pmp->save_files);
		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		error = hammer2_vfs_sync_devs(pmp);
		if (error == 0 && (pmp->save_base == 0 || log->found))
			error = -EIO;
		if (error)
			atomic_inc(&pmp->save_files);
	}
	if (error) {
		/* files have changed, and hammer2_unmount()'s last commit would end the records */
		WRITE_ONCE(pmp->save_lost, 1);
	} else {
		hprintf("save log: %u save(s) of an earlier mount are in their files\n",
		    run.nrec);
		hammer2_savelog_count[1] += run.nrec;
	}
done:
	if (run.file)
		for (i = 0; i < run.nrec; i++)
			if (run.file[i]) {
				VTOI(d_inode(run.file[i]))->save_seq = 0;
				dput(run.file[i]);
			}
	kvfree(run.file);
	kvfree(run.data);
	return (error);
}

/*
 * The version was changed: four commits, which go to the four copies of the
 * header in turn.  The last says that it is in all of them, and only then does
 * hammer2_savelog_ready() let a record count on a base.
 */
static void
hammer2_savelog_headers(hammer2_pfs_t *pmp, hammer2_dev_t *hmp)
{
	u_int written;
	int i;

	for (i = 1; i <= HAMMER2_NUM_VOLHDRS; i++) {
		hammer2_voldata_lock(hmp);
		if (i == HAMMER2_NUM_VOLHDRS &&
		    hmp->voldata.version == HAMMER2_VOL_VERSION_OPTIONS)
			hmp->voldata.reserved00A0[0] |= HAMMER2_VOL_OPT_ALL;
		hammer2_voldata_modify_head(hmp);
		hammer2_voldata_unlock(hmp);
		written = READ_ONCE(hmp->volhdrs_written);
		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		if (READ_ONCE(hmp->volhdrs_written) == written)
			break;		/* saves commit, the next mount goes on */
	}
}

/*
 * A mount or a remount, ahead of its first user; s_umount is held.  A writable
 * one puts the saves in the log that are this PFS's into their files.  Where
 * that fails, the error makes the mount a read-only one of the last commit,
 * and the saves stay.
 */
int
hammer2_savelog_mount(struct super_block *sb, int rdonly)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	struct hammer2_savelog *log;
	unsigned long active;
	uint32_t version;
	bool found, headers;
	int error = 0;

	if (hmp == NULL || pmp->iroot->cluster.nchains != 1 ||
	    pmp->pfs_hmps[0] != hmp)
		return (0);
	hammer2_lk_ex(&hammer2_mntlk);
	version = hmp->voldata.version;
	if (!rdonly)
		error = hammer2_savelog_option(hmp);
	headers = !rdonly && (hmp->voldata.version != version ||
	    (version == HAMMER2_VOL_VERSION_OPTIONS &&
	    (hmp->voldata.reserved00A0[0] & HAMMER2_VOL_OPT_ALL) == 0));
	hmp->smallblocks = (hammer2_vol_opts(hmp) &
	    HAMMER2_VOL_OPT_SMALLBLOCKS) &&
	    (hmp->hflags & HMNT2_NOSMALLBLOCKS) == 0;
	log = hmp->savelog;
	if (log) {
		/* an unmount that could not commit left them */
		if (log->pmp == pmp && atomic_read(&pmp->save_files) == 0)
			log->found = true;
		pmp->save_last = hammer2_savelog_base(pmp);
		pmp->save_base = hammer2_savelog_ready(hmp) ?
		    pmp->save_last : 0;
	}
	pmp->savelog = log;
	hammer2_lk_unlock(&hammer2_mntlk);
	found = log && log->found && log->pmp == pmp;
	if (error || (!found && !headers))
		return (-error);
	if (rdonly) {
		hprintf("save log: saves are waiting for a writable mount\n");
		return (0);
	}

	if (found && atomic_read(&pmp->save_files)) {
		hprintf("save log: not replayed into files half done, unmount and mount again\n");
		return (-EIO);
	}

	/* ext4_orphan_cleanup() does this: an iput() must not end an inode. */
	active = sb->s_flags & SB_ACTIVE;
	sb->s_flags |= SB_ACTIVE;
	if (found)
		error = hammer2_savelog_replay(sb, hmp);
	if (error == 0 && headers)
		hammer2_savelog_headers(pmp, hmp);
	sb->s_flags = (sb->s_flags & ~SB_ACTIVE) | active;
	if (error)
		hprintf("save log: not replayed, error %d: read-only at the last commit\n",
		    error);
	return (error);
}
