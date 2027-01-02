// SPDX-License-Identifier: BSD-3-Clause
/*
 * Copyright (c) 2026 James Manring.  All rights reserved.
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2013-2023 The DragonFly Project.  All rights reserved.
 *
 * This code is derived from software contributed to The DragonFly Project
 * by Matthew Dillon <dillon@dragonflybsd.org>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 * 3. Neither the name of The DragonFly Project nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific, prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE
 * COPYRIGHT HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
 * ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * The DIO layer, one hammer2_io per 64KB physical buffer.
 *
 * The hash and dedup halves are the FreeBSD port's, which replaced the
 * lockless DIO_INPROG state machine with a per-dio mutex. The OS-facing
 * half is written against the block device page cache: set_blocksize(),
 * called per device by hammer2_open_devvp(), makes every folio in that
 * mapping a 64KB folio, so one hammer2_io holds exactly one. Caching, writeback and reclaim belong to the page cache;
 * this file holds a folio reference for the life of DIO_GOOD, dirties it
 * on a dirty last drop, and kicks writeback on DIO_FLUSH.  When the page
 * cache cannot make a 64KB folio, memory being fragmented below that,
 * the dio holds the block in a buffer of its own instead, read and
 * written with a bio, which is the one thing a BSD buffer cache has that
 * a page cache pinned to one order does not; see hammer2_io_buf_get().
 *
 * The format sits exactly on BLK_MAX_BLOCK_SIZE, which is 64KB only under
 * CONFIG_TRANSPARENT_HUGEPAGE. Without it the mount would fail EINVAL
 * saying nothing about why, so the assert below moves that to the build.
 * See doc/README.porting.md.
 */

#include "hammer2.h"

#include <linux/bio.h>
#include <linux/blkdev.h>
#include <linux/buffer_head.h>
#include <linux/highmem.h>
#include <linux/mm.h>
#include <linux/pagemap.h>
#include <linux/sched/mm.h>
#include <linux/sort.h>
#include <linux/vmalloc.h>
#include <linux/writeback.h>

/*
 * Operations for hammer2_io_getblk().  FreeBSD keeps these private to
 * its hammer2_io.c and so does this file; the core reaches them through
 * hammer2_io_new/newnz/bread/getquick.
 */
#define HAMMER2_DOP_READ	1
#define HAMMER2_DOP_NEW		2
#define HAMMER2_DOP_NEWNZ	3
#define HAMMER2_DOP_READQ	4
#define HAMMER2_DOP_FRESH	5	/* Linux: a new block nobody has filled */

static_assert(HAMMER2_PBUFRADIX >= PAGE_SHIFT,
	      "a HAMMER2 logical block is smaller than a page, so a file "
	      "mapping cannot carry whole-block folios");
static_assert(HAMMER2_PBUFSIZE <= BLK_MAX_BLOCK_SIZE,
	      "HAMMER2_PBUFSIZE exceeds BLK_MAX_BLOCK_SIZE: this kernel lacks "
	      "CONFIG_TRANSPARENT_HUGEPAGE and cannot mount HAMMER2; "
	      "see doc/README.porting.md");
/*
 * hammer2_io_data() hands the core a pointer it keeps across sleeps, so
 * the folio's memory must be permanently mapped: folio_address(), not
 * kmap_local_folio().  True on every 64-bit target; a 32-bit HIGHMEM
 * kernel would need the core to map and unmap around every access.
 * XXX A 32-bit HIGHMEM target would need mapping per access here.
 */
static_assert(!IS_ENABLED(CONFIG_HIGHMEM),
	      "hammer2 assumes a permanently mapped page cache");

/*
 * Page cache index of device offset `pbase` relative to the volume's
 * start.  pbase is HAMMER2_PBUFSIZE-aligned, so the index is aligned to
 * the folio order the mapping enforces as its minimum.
 */
static inline pgoff_t
hammer2_io_index(hammer2_io_t *dio)
{
	return (pgoff_t)((dio->pbase - dio->dbase) >> PAGE_SHIFT);
}

/*
 * Byte offset of the dio's block inside its folio.  set_blocksize() sets
 * the mapping's folio orders to the block's and up to
 * MAX_PAGECACHE_ORDER (mapping_set_folio_min_order()), and read-ahead
 * builds folios past the minimum, so a block can sit anywhere inside a
 * larger, naturally aligned folio.  Taking the folio's start as the
 * block's handed the core another block's bytes, which failed its check
 * code, once a remount had refilled the cache by read-ahead.
 */
static inline size_t
hammer2_io_foff(hammer2_io_t *dio, struct folio *folio)
{
	return (offset_in_folio(folio, (loff_t)(dio->pbase - dio->dbase)));
}

static inline struct address_space *
hammer2_io_mapping(hammer2_io_t *dio)
{
	return dio->bdev_file->f_mapping;
}

/* Linux: numbers what a dio takes in from a disk; 0 is a peer's block */
static atomic64_t hammer2_io_births = ATOMIC64_INIT(0);

/*
 * The folio must cover the whole physical buffer, because
 * hammer2_io_data() hands the core a folio_address() pointer and the core
 * reads and writes psize bytes through it.  A short folio is a buffer
 * overrun, so this is a length check and not an assertion: KKASSERT is
 * compiled out unless HAMMER2_INVARIANTS is set, which is not the default
 * build, and the invariant has to hold in the build people run.
 *
 * The guarantee comes from the mapping's minimum folio order, which
 * hammer2_open_devvp() sets with set_blocksize() on every device before
 * any read, and whose failure it treats as a mount failure.  Reaching
 * here means that request did not take, and the only safe answer is to
 * fail the I/O.
 * Returns a positive errno, the core's convention.
 *
 * FreeBSD has no equivalent: getblk() is told the size it must return.
 * The folio order is a property of the mapping rather than of the call,
 * so this check is ours and has no upstream counterpart to track.
 */
static int
hammer2_io_folio_check(hammer2_io_t *dio, struct folio *folio)
{
	if (folio_size(folio) > (size_t)dio->psize)
		hammer2_io_large_folios++;	/* Linux: unlocked, a diagnostic */
	if (likely(folio_size(folio) >= (size_t)dio->psize))
		return (0);

	/* One line, not split: a message split across lines cannot be grepped. */
	WARN_ONCE(1, "hammer2: folio %zu < psize %d at pbase %016llx, minimum folio order not set\n",
		  folio_size(folio), dio->psize,
		  (unsigned long long)dio->pbase);

	return (EIO);
}

static __inline void
hammer2_assert_io_refs(hammer2_io_t *dio)
{
	KKASSERT(dio);
	hammer2_mtx_assert_ex(&dio->lock);
	KKASSERT((READ_ONCE(dio->refs) & HAMMER2_DIO_MASK) != 0);
}

void
hammer2_io_hash_init(hammer2_dev_t *hmp)
{
	hammer2_io_hash_t *hash;
	int i;

	for (i = 0; i < HAMMER2_IOHASH_SIZE; ++i) {
		hash = &hmp->iohash[i];
		hammer2_mtx_init(&hash->lock, "h2dev_io");
	}
}

void
hammer2_io_hash_destroy(hammer2_dev_t *hmp)
{
	hammer2_io_hash_t *hash;
	int i;

	for (i = 0; i < HAMMER2_IOHASH_SIZE; ++i) {
		hash = &hmp->iohash[i];
		hammer2_mtx_destroy(&hash->lock);
	}
}

static __inline hammer2_io_hash_t *
hammer2_io_hashv(hammer2_dev_t *hmp, hammer2_off_t pbase)
{
	int hv;

	hv = (int)pbase + (int)(pbase >> 16);
	return (&hmp->iohash[hv & HAMMER2_IOHASH_MASK]);
}

/*
 * Linux: the lock of the bucket a block's dio is in.  DragonFly locks each
 * bucket too, with a spinlock; this one is held while a dio is allocated and
 * while its own lock is waited for, so it is one that sleeps.  The FreeBSD
 * port takes one lock for the device in its place, and a dio whose block was
 * being read then held up every other block of the device.
 */
static __inline hammer2_mtx_t *
hammer2_io_lockp(hammer2_dev_t *hmp, hammer2_off_t data_off)
{
	return (&hammer2_io_hashv(hmp, data_off & ~HAMMER2_PBUFMASK64)->lock);
}

static hammer2_io_t *hammer2_io_hash_lookup(hammer2_dev_t *hmp,
    hammer2_off_t pbase, uint64_t *refsp);
static hammer2_io_t *hammer2_io_hash_enter(hammer2_dev_t *hmp,
    hammer2_io_t *dio, uint64_t *refsp);
static void hammer2_io_trim(hammer2_dev_t *);	/* Linux */

/*
 * Linux: free a dio nothing references.  The last holder drops its reference
 * under the dio's lock, so its release of that lock may still be running.
 */
static void
hammer2_io_free(hammer2_io_t *dio)
{
	hammer2_mtx_destroy(&dio->lock);
	adjust_malloc_leak(-(int)sizeof(*dio), M_HAMMER2);
	kvfree_rcu(dio, rcu);
}

/* What the hash cleanup ages a dio by. */
static inline void
hammer2_io_touch(hammer2_io_t *dio)
{
	int act = READ_ONCE(dio->act), now = getticks();

	if (READ_ONCE(dio->ticks) != now)
		WRITE_ONCE(dio->ticks, now);
	if (act < 10)
		WRITE_ONCE(dio->act, act + 1);
}

/*
 * Returns the locked DIO corresponding to the data|radix offset.
 */
static hammer2_io_t *
hammer2_io_alloc(hammer2_dev_t *hmp, hammer2_off_t data_off, uint8_t btype,
    int createit)
{
	hammer2_volume_t *vol;
	hammer2_io_t *dio, *xio;
	hammer2_off_t lbase, pbase, pmask;
	int lsize, psize;

	hammer2_mtx_assert_ex(hammer2_io_lockp(hmp, data_off));

	psize = HAMMER2_PBUFSIZE;
	pmask = ~(hammer2_off_t)(psize - 1);
	if ((int)(data_off & HAMMER2_OFF_MASK_RADIX))
		lsize = 1 << (int)(data_off & HAMMER2_OFF_MASK_RADIX);
	else
		lsize = 0;
	lbase = data_off & ~HAMMER2_OFF_MASK_RADIX;
	pbase = lbase & pmask;

	if (pbase == 0 || ((lbase + lsize - 1) & pmask) != pbase) {
		hpanic("illegal base: %016llx %016llx+%08x / %016llx",
		    (long long)pbase, (long long)lbase, lsize,
		    (long long)pmask);
		return (NULL);	/* XXX Linux: hpanic returns */
	}

	/* Access or allocate dio, bump dio->refs to prevent destruction. */
	dio = hammer2_io_hash_lookup(hmp, pbase, NULL);
	if (dio) {
		/* NOP */
	} else if (createit) {
		/*
		 * Linux: a connection device has no volume, and its offsets
		 * are handles that the volume lookup would panic on; its
		 * blocks live in dio->buf alone (hammer2_io_getblk_conn()).
		 */
		vol = NULL;
		if (hmp->rconn == NULL) {
			vol = hammer2_get_volume(hmp, pbase);
			if (vol == NULL)	/* XXX Linux: hpanic returns */
				return (NULL);
		}
		dio = hmalloc(sizeof(*dio), M_HAMMER2, M_WAITOK | M_ZERO);
		dio->hmp = hmp;
		dio->bdev_file = vol ? vol->dev->bdev_file : NULL;
		dio->ra = vol ? &vol->dev->ra : NULL;	/* Linux */
		dio->dbase = vol ? vol->offset : 0;
		KKASSERT((dio->dbase & HAMMER2_FREEMAP_LEVEL1_MASK) == 0);
		dio->pbase = pbase;
		dio->psize = psize;
		dio->btype = btype;
		dio->refs = 1;
		dio->act = 5;
		INIT_LIST_HEAD(&dio->keep);	/* Linux */
		hammer2_mtx_init(&dio->lock, "h2io");
		hammer2_mtx_ex(&dio->lock);
		xio = hammer2_io_hash_enter(hmp, dio, NULL);
		if (xio == NULL) {
			this_cpu_add(hammer2_count_dio_allocated, 1);
		} else {
			hammer2_mtx_unlock(&dio->lock);
			hammer2_io_free(dio);
			dio = xio;
			hammer2_mtx_ex(&dio->lock);
		}
	} else {
		return (NULL);
	}

	hammer2_io_touch(dio);

	hammer2_assert_io_refs(dio);

	return (dio);
}

/*
 * Bring the dio's folio in from the device, uptodate, holding one
 * reference.  read_mapping_folio() returns the folio UNLOCKED with the
 * read complete, or an ERR_PTR; it blocks in process context, which is
 * the whole reason reading 1's rw_semaphore mapping stays legal.
 *
 * Read-ahead: the BSDs pass a cluster hint (hammer2_cluster_*_read,
 * blocks) to cluster_read(), and read_cache_folio() carries none: a
 * folio absent from the device mapping is one synchronous read of one
 * block.  Measured 2026-09-06 as the ceiling of a sequential read, 380
 * MiB/s from a host-cached disk on a guest where ext4 reads at 6400, so
 * on a miss the kernel's own read-ahead is asked for the block that was
 * missed, with the device's ra state, and the read that follows finds
 * its folio in flight.  page_cache_sync_ra() then ramps the window
 * within the device's ra_pages as it does for any file.
 *
 * The distance is ra_pages, which hammer2_ondisk.c raises to 4 MiB at
 * open, and not the cluster hint: the hint scales nothing any more.  It
 * was passed to page_cache_sync_ra() as if it were the number of pages
 * the request needs, which made a random 4 KiB read ask for 256 KiB;
 * how far ahead to read is the kernel's state machine's answer, and the
 * hint is only a switch, a value below 1 turning the read-ahead off.
 * The figures from the 2026-09-06 measurement are the debug kernel's;
 * on the release build of the same kernel the read ran at 2.7 GiB/s
 * with the window hammer2_open_devvp() sets then, and 5.3 with
 * hammer2_readahead() verifying blocks on every CPU.
 */
/*
 * The device mapping's mask with the retry the file mapping carries:
 * its folios are the same order-4 allocation, and its mask is the block
 * layer's, so the instruction travels with each grab instead.  No
 * warning on failure, since a failure here is answered by the dio's own
 * buffer and the page cache's own step-down loop is as quiet about the
 * orders it falls through; the allocator's report on a closure run was
 * the same four stacks into hammer2_bread() with the buffer already
 * taking over beneath them, and the count is read from the debug print
 * in hammer2_io_buf_get() instead.
 */
static inline gfp_t
hammer2_io_gfp(hammer2_io_t *dio)
{
	return (mapping_gfp_mask(hammer2_io_mapping(dio)) |
	    __GFP_RETRY_MAYFAIL | __GFP_NOWARN);
}

/* Linux */
static void
hammer2_bio_wait_done(struct bio *bio)
{
	complete(bio->bi_private);
}

/*
 * Linux: submit_bio_wait() without its timer.  That one wakes every minute
 * to keep the hung task detector off a very long request, so it arms and
 * cancels a timer for each: 4 % of a cold 4 KiB read.  A wait for a
 * folio's read or writeback has none either.
 *
 * The block layer's writeback throttle holds a write back behind a flusher's
 * unless it has REQ_IDLE beside REQ_SYNC, as a journal's writes do: a commit
 * waited there with its cache flush for as long as for the disk.
 */
int
hammer2_bio_wait(struct bio *bio)
{
	DECLARE_COMPLETION_ONSTACK(done);

	bio->bi_private = &done;
	bio->bi_end_io = hammer2_bio_wait_done;
	bio->bi_opf |= REQ_SYNC | REQ_IDLE;
	submit_bio(bio);
	wait_for_completion_io(&done);

	return (blk_status_to_errno(bio->bi_status));
}

/* Linux: blkdev_issue_flush(), with the wait above */
int
hammer2_dev_cache_flush(struct file *bdev_file)
{
	struct bio bio;

	bio_init(&bio, file_bdev(bdev_file), NULL, 0,
	    REQ_OP_WRITE | REQ_PREFLUSH);
	return (-hammer2_bio_wait(&bio));
}

/*
 * Linux: a write of hammer2_dev_write_start() has ended.  A folio with
 * buffers may be in several of its bios, so the last of its buffers to be
 * done ends the folio's writeback, as in bh_end_async_write().  One whose
 * buffers were made after it was sent has none marked and was sent whole.
 */
static void
hammer2_dev_write_done(struct bio *bio)
{
	struct hammer2_sent *sent = bio->bi_private;
	int error = blk_status_to_errno(bio->bi_status);
	struct buffer_head *bh, *head;
	struct folio_iter fi;
	unsigned long flags;
	bool busy;
	int n = 0;

	bio_for_each_folio_all(fi, bio) {
		n++;
		if (error)
			mapping_set_error(fi.folio->mapping, error);
		busy = false;
		head = folio_buffers(fi.folio);
		if (head) {
			spin_lock_irqsave(&head->b_uptodate_lock, flags);
			bh = head;
			do {
				if (!buffer_async_write(bh))
					continue;
				if (bh_offset(bh) >= fi.offset &&
				    bh_offset(bh) < fi.offset + fi.length)
					clear_buffer_async_write(bh);
				else
					busy = true;
			} while ((bh = bh->b_this_page) != head);
			spin_unlock_irqrestore(&head->b_uptodate_lock, flags);
		}
		if (!busy)
			folio_end_writeback(fi.folio);
	}
	bio_put(bio);
	hammer2_sent_done(sent, n);
}

/*
 * Linux: add a range of a folio under writeback to the bio being filled.  It
 * counts among the writes under way by its folios, as a straight write does
 * by its block (hammer2_write_room()).
 */
static struct bio *
hammer2_dev_write_add(hammer2_dev_t *hmp, bool ahead, struct bio *bio,
    struct block_device *bdev, struct folio *folio, size_t off, size_t len)
{
	sector_t sector = (folio_pos(folio) + off) >> SECTOR_SHIFT;
	struct hammer2_sent *sent;

	if (bio && bio_end_sector(bio) == sector &&
	    bio_add_folio(bio, folio, len, off)) {
		sent = bio->bi_private;
		atomic_inc(&sent->count);
		return (bio);
	}
	if (bio)
		submit_bio(bio);
	if (ahead) {
		sent = &hmp->direct_out[2];
		atomic_inc(&sent->count);
	} else {
		sent = hammer2_sent_join(hmp);
	}
	bio = bio_alloc(bdev, 16, ahead ? REQ_OP_WRITE :
	    REQ_OP_WRITE | REQ_SYNC | REQ_IDLE, GFP_NOIO);
	bio->bi_iter.bi_sector = sector;
	bio->bi_end_io = hammer2_dev_write_done;
	bio->bi_private = sent;
	bio_add_folio_nofail(bio, folio, len, off);
	return (bio);
}

/* Linux: send a folio that is locked and was dirty; unlocks it. */
static struct bio *
hammer2_dev_write_folio(hammer2_dev_t *hmp, bool ahead, struct bio *bio,
    struct block_device *bdev, struct folio *folio)
{
	struct buffer_head *bh, *head;
	size_t size, off, end;

	size = min_t(loff_t, folio_size(folio),
	    i_size_read(folio->mapping->host) - folio_pos(folio));
	head = folio_buffers(folio);
	off = end = 0;
	if (head) {
		/* All are marked before the first is sent. */
		bh = head;
		do {
			if (test_clear_buffer_dirty(bh) &&
			    bh_offset(bh) < size) {
				set_buffer_async_write(bh);
				end = size;
			}
		} while ((bh = bh->b_this_page) != head);
	} else {
		end = size;
	}
	folio_start_writeback(folio);
	if (end == 0) {
		folio_end_writeback(folio);
	} else if (head == NULL) {
		bio = hammer2_dev_write_add(hmp, ahead, bio,
		    bdev, folio, 0, size);
	} else {
		/* bh is the end of a run that began at off. */
		bh = head;
		end = 0;
		do {
			if (buffer_async_write(bh)) {
				if (end == 0)
					off = bh_offset(bh);
				end = min(bh_offset(bh) + bh->b_size,
				    size);
			} else if (end) {
				bio = hammer2_dev_write_add(hmp,
				    ahead, bio, bdev, folio,
				    off, end - off);
				end = 0;
			}
		} while ((bh = bh->b_this_page) != head);
		if (end)
			bio = hammer2_dev_write_add(hmp, ahead,
			    bio, bdev, folio, off, end - off);
	}
	folio_unlock(folio);
	return (bio);
}

/*
 * Linux: sync_blockdev() for a commit.  The block device's own writeback
 * sends a bio for each dirty buffer, makes buffers for a folio that is
 * dirty whole, and marks its writes in the way of a flusher's, which the
 * block layer's writeback throttling then holds back: a commit after
 * 20,000 new files waited there for 6 ms.  This one sends each run of
 * dirty bytes as one bio, and REQ_IDLE beside REQ_SYNC says that somebody
 * waits, as a journal's writes do (JBD2_JOURNAL_REQ_FLAGS).
 *
 * The folio's lock and its writeback bit keep the flusher's pass over the
 * same mapping and try_to_free_buffers() away from the buffers, so they
 * are not locked one by one.
 *
 * Each of them joins the generation hammer2_direct_wait() waits for, so
 * the commit sleeps once for all it has sent and not once a folio.
 */
void
hammer2_dev_write_start(hammer2_dev_t *hmp, struct file *bdev_file)
{
	struct address_space *mapping = bdev_file->f_mapping;
	struct writeback_control wbc = {
		.sync_mode = WB_SYNC_ALL,
		.nr_to_write = LONG_MAX,
		.range_end = LLONG_MAX,
	};
	struct folio *folio = NULL;
	struct bio *bio = NULL;
	struct blk_plug plug;
	int error;

	blk_start_plug(&plug);
	while ((folio = writeback_iter(mapping, &wbc, folio, &error)) != NULL) {
		if (folio_test_owner_2(folio)) {	/* hammer2_io_setnow() */
			folio_redirty_for_writepage(&wbc, folio);
			folio_unlock(folio);
			continue;
		}
		bio = hammer2_dev_write_folio(hmp, false, bio,
		    file_bdev(bdev_file), folio);
	}
	if (bio)
		submit_bio(bio);
	blk_finish_plug(&plug);
}

#if defined(HAMMER2_LOCKDEBUG)
/* Linux: one bio at a time is held, so that a commit can overtake it. */
static struct bio *hammer2_ahead_bio;

static void
hammer2_ahead_work_fn(struct work_struct *work __maybe_unused)
{
	struct bio *bio = xchg(&hammer2_ahead_bio, NULL);

	if (bio) {
		submit_bio(bio);
		pr_info("hammer2: write ahead let go\n");
	}
}
static DECLARE_DELAYED_WORK(hammer2_ahead_work, hammer2_ahead_work_fn);

static void
hammer2_ahead_submit(struct bio *bio)
{
	unsigned int ms = READ_ONCE(hammer2_ahead_hold_ms);

	if (ms == 0 || cmpxchg(&hammer2_ahead_bio, NULL, bio) != NULL) {
		submit_bio(bio);
		return;
	}
	pr_info("hammer2: write ahead held %u ms\n", ms);
	queue_delayed_work(system_dfl_wq, &hammer2_ahead_work,
	    msecs_to_jiffies(ms));
}
#else
#define hammer2_ahead_submit(bio)	submit_bio(bio)
#endif

static int
hammer2_place_cmp(const void *a, const void *b)
{
	return (cmp_int(*(const u64 *)a, *(const u64 *)b));
}

/*
 * Linux: send the file data blocks no table names ahead of any commit, for ip,
 * a file whose writeback goes on: no more at a time than there is room for
 * (without ip, all of them), and in no generation.  A commit that names one of
 * them meanwhile finds it under writeback and waits for it
 * (hammer2_dev_write_wait()).
 *
 * The places are the (left) oldest in (fifo), where hammer2_io_later() puts
 * those of file data and hammer2_sync_send() inodes'.  Whatever became of a
 * block since shows on its folio, and one still under writeback goes back.
 * Several tasks fill blocks side by side, so the places are sorted, or each
 * block is a request of its own: 3,905 for 400 MB, where 150 will do.
 *
 * With "named", a block that a commit at work has named since goes as well: its
 * last step would send it, and waits for it by the folio (its writeback bit).
 */
void
hammer2_dev_write_ahead(hammer2_dev_t *hmp, hammer2_places_t *fifo,
    unsigned int left, hammer2_inode_t *ip, bool named)
{
	unsigned int n = 0, m, i;
	u64 *pbase = hmp->send_places;
	hammer2_volume_t *vol;
	struct bio *bio = NULL;
	struct blk_plug plug;
	struct folio *folio;
	bool later;

	blk_start_plug(&plug);
	for (; left; left -= m) {
		m = kfifo_out_spinlocked(fifo, pbase,
		    min_t(unsigned int, left, ARRAY_SIZE(hmp->send_places)),
		    &hmp->direct_fifo_spin);
		if (m == 0)
			break;
		sort(pbase, m, sizeof(pbase[0]), hammer2_place_cmp, NULL);
		for (i = 0; i < m; i++) {
			vol = hammer2_get_volume(hmp, pbase[i]);
			if (vol == NULL)	/* XXX Linux: hpanic returns */
				goto done;
#if defined(HAMMER2_LOCKDEBUG)
			if (bio && READ_ONCE(hammer2_ahead_gap_ms))
				msleep(READ_ONCE(hammer2_ahead_gap_ms));
#endif
			/*
			 * Never a wait for the lock: its holder may wait for a
			 * write that is still in bio, and a place is here once
			 * for each block written in it.  A busy one is left to
			 * the commit that names it.
			 */
			folio = __filemap_get_folio(
			    vol->dev->bdev_file->f_mapping,
			    (pbase[i] - vol->offset) >> PAGE_SHIFT,
			    FGP_LOCK | FGP_NOWAIT, 0);
			if (IS_ERR(folio)) {
#if defined(HAMMER2_LOCKDEBUG)
				if (PTR_ERR(folio) == -EAGAIN)
					++hammer2_ahead_busy;
#endif
				continue;
			}
			later = folio_test_owner_2(folio);
			if (folio_test_writeback(folio) &&
			    folio_test_dirty(folio) && later)
				kfifo_in_spinlocked(fifo,
				    &pbase[i], 1, &hmp->direct_fifo_spin);
			if (folio_test_writeback(folio) ||
			    (!later && !named) ||
			    !folio_clear_dirty_for_io(folio)) {
				folio_unlock(folio);
				folio_put(folio);
				continue;
			}
			bio = hammer2_dev_write_folio(hmp, later, bio,
			    file_bdev(vol->dev->bdev_file), folio);
			folio_put(folio);
			if (++n % HAMMER2_SEND_LATER == 0 && ip) {
				if (bio)
					hammer2_ahead_submit(bio);
				bio = NULL;
				hammer2_write_room(ip, hmp, NULL, false);
			}
		}
	}
done:
	if (bio)
		hammer2_ahead_submit(bio);
	blk_finish_plug(&plug);
}

/*
 * Linux: filemap_fdatawait_range() on the device for a commit, which does not
 * wait for the file data that hammer2_dev_write_start() left alone and the
 * flusher is sending.  Returns the VFS's negative errno.
 */
int
hammer2_dev_write_wait(struct file *bdev_file)
{
	struct address_space *mapping = bdev_file->f_mapping;
	struct folio_batch fbatch;
	pgoff_t index = 0;
	unsigned int i;

	folio_batch_init(&fbatch);
	while (filemap_get_folios_tag(mapping, &index, -1,
	    PAGECACHE_TAG_WRITEBACK, &fbatch)) {
		for (i = 0; i < folio_batch_count(&fbatch); i++)
			if (!folio_test_owner_2(fbatch.folios[i]))
				folio_wait_writeback(fbatch.folios[i]);
		folio_batch_release(&fbatch);
		cond_resched();
	}
	return (filemap_check_errors(mapping));
}

/*
 * Linux: the block in a buffer of the dio's own, for a page cache that
 * could not make the 64 KiB folio the device mapping is pinned to.  The
 * file mapping steps down to a page in that case and writeback fills
 * the block around it; the device mapping cannot, because
 * hammer2_io_data() hands the core one pointer to the whole block.  A
 * BSD buffer cache never has this problem, its buffer being memory of
 * its own, and this is that: vmalloc, which wants pages and not a
 * contiguous run of them, read and written through a bio of the
 * block's pages.  Measured before it existed: three order-4 grabs
 * failed in hammer2_bread() reading a Nix closure on a 4 GiB guest,
 * and the reader lost 24 files to EIO.
 *
 * The page cache holds no folio for the block while the dio holds it
 * this way, since the grab that failed looked before it allocated and
 * one dio covers one block, so the media is the truth for a read.  On
 * a dirty last drop hammer2_io_buf_put() offers the block back to the
 * page cache first, and only writes it with a bio when the cache still
 * cannot hold it; a folio read ahead into the cache in the meantime
 * would then be stale, so the range is invalidated after the write.
 */
static int
hammer2_io_buf_io(hammer2_io_t *dio, char *buf, blk_opf_t opf)
{
	struct bio *bio;
	unsigned int i, npages = dio->psize >> PAGE_SHIFT;
	int error;

	bio = bio_alloc(file_bdev(dio->bdev_file), npages, opf, GFP_NOFS);
	bio->bi_iter.bi_sector = (dio->pbase - dio->dbase) >> SECTOR_SHIFT;
	for (i = 0; i < npages; i++)
		__bio_add_page(bio, vmalloc_to_page(buf + i * PAGE_SIZE),
		    PAGE_SIZE, 0);
	error = hammer2_bio_wait(bio);
	bio_put(bio);

	return (-error);	/* the core's errnos are positive */
}

static int
hammer2_io_buf_get(hammer2_io_t *dio, int read, int zero)
{
	int error;

	memset(dio->good, 0, sizeof(dio->good));	/* Linux: of the folio it had */
	dio->birth = atomic64_inc_return(&hammer2_io_births);
	/* a commit runs in its caller, and a killed one is refused memory */
	dio->buf = __vmalloc(dio->psize, GFP_NOFS | __GFP_NOFAIL);
	if (read) {
		error = hammer2_io_buf_io(dio, dio->buf, REQ_OP_READ);
		if (error) {
			vfree(dio->buf);
			dio->buf = NULL;
			return (error);
		}
	} else if (zero) {
		memset(dio->buf, 0, dio->psize);
	}
	pr_debug("hammer2: block %llx held in a buffer of the port's own, %s\n",
	    (unsigned long long)dio->pbase, read ? "read" : "new");
	atomic_add_int(&dio->hmp->iobuf_count, 1);

	return (0);
}

static void
hammer2_io_buf_put(hammer2_io_t *dio, char *buf, int flush)
{
	struct address_space *mapping = hammer2_io_mapping(dio);
	pgoff_t index = hammer2_io_index(dio);
	struct folio *folio;
	unsigned int nofs;
	int error;

	nofs = memalloc_nofs_save();
	folio = hammer2_io_buf_only ? ERR_PTR(-ENOMEM) :
	    __filemap_get_folio(mapping, index,
	    FGP_LOCK | FGP_ACCESSED | FGP_CREAT, hammer2_io_gfp(dio));
	memalloc_nofs_restore(nofs);
	/* the rest of a larger folio not uptodate is not this block's to validate */
	if (!IS_ERR(folio) && hammer2_io_folio_check(dio, folio) == 0 &&
	    (folio_size(folio) == (size_t)dio->psize ||
	    folio_test_uptodate(folio))) {
		memcpy(folio_address(folio) + hammer2_io_foff(dio, folio), buf,
		    dio->psize);
		folio_mark_uptodate(folio);
		folio_clear_owner_2(folio);	/* hammer2_io_setnow() */
		folio_unlock(folio);
		folio_mark_dirty_lock(folio);
		if (flush) {	/* the caller's: the last drop has cleared it */
			loff_t start = (loff_t)(dio->pbase - dio->dbase);

			filemap_fdatawrite_range(mapping, start,
			    start + dio->psize - 1);
		}
		folio_put(folio);
		return;
	}
	if (!IS_ERR(folio)) {
		folio_unlock(folio);
		folio_put(folio);
	}
	error = hammer2_io_buf_io(dio, buf, REQ_OP_WRITE | REQ_SYNC);
	if (error)
		mapping_set_error(mapping, -error);
	invalidate_inode_pages2_range(mapping, index,
	    index + (dio->psize >> PAGE_SHIFT) - 1);
}

/*
 * The block's folio when it is in memory whole, with a reference, and NULL
 * otherwise, a window read ahead of it where the hints ask for one.
 */
static struct folio *
hammer2_io_readahead(hammer2_io_t *dio)
{
	struct address_space *mapping = hammer2_io_mapping(dio);
	pgoff_t index = hammer2_io_index(dio);
	struct folio *folio;
	int hint;

	hint = dio->btype == HAMMER2_BREF_TYPE_DATA ?
	    hammer2_cluster_data_read : hammer2_cluster_meta_read;
	folio = filemap_get_folio(mapping, index);
	if (!IS_ERR(folio)) {
		/*
		 * The kernel's mark: a stream of data has come to where its
		 * next window is asked for.  Left alone it stops at the end
		 * of each.  Index blocks and inodes lie in no such order.
		 */
		if (dio->btype == HAMMER2_BREF_TYPE_DATA && hint > 0 &&
		    dio->ra->ra_pages && folio_test_readahead(folio)) {
			DEFINE_READAHEAD(ractl, NULL, dio->ra, mapping, index);

			/*
			 * Each such call makes larger folios than the last,
			 * and a changed block writes back the whole of its
			 * folio: one block to each.
			 */
			dio->ra->order = 0;
			page_cache_async_ra(&ractl, folio,
			    dio->psize >> PAGE_SHIFT);
		}
		if (folio_test_uptodate(folio)) {
			folio_mark_accessed(folio);
			return (folio);
		}
		folio_put(folio);
		return (NULL);
	}
	if (hint < 1 || dio->ra->ra_pages == 0)
		return (NULL);
	{
		DEFINE_READAHEAD(ractl, NULL, dio->ra, mapping, index);

		/*
		 * req_count is the pages THIS REQUEST needs, not how far
		 * ahead to read: page_cache_sync_ra() reads it as-is for a
		 * standalone small random read (mm/readahead.c) and lets
		 * ra->size, bounded by ra_pages, do the look-ahead on a
		 * sequential stream.  Passing the hint here made the
		 * argument 4 x the block's own 16 pages, so a random 4 KiB
		 * read asked for 64 pages and got 256 KiB from the device
		 * where one 64 KiB block is what it needs.  The block's own
		 * pages are the whole request; the hint reaches the window
		 * through ra_pages, which mount sets to 4 MiB.
		 */
		page_cache_sync_ra(&ractl, dio->psize >> PAGE_SHIFT);
	}
	return (NULL);
}

/*
 * Linux: start the read of the block at data_off, which a scan comes to next,
 * and do not wait for it.  True where the block was not in memory, and then
 * those after it, up to (blocks) in all and the end of the segment, are read
 * with it.
 */
bool
hammer2_io_ahead(hammer2_dev_t *hmp, hammer2_off_t data_off,
    unsigned int blocks)
{
	struct file_ra_state ra = { };	/* this block and no window */
	hammer2_off_t pbase = data_off & ~(hammer2_off_t)HAMMER2_PBUFMASK64;
	struct address_space *mapping;
	hammer2_volume_t *vol;
	struct folio *folio;
	pgoff_t index;

	if (hmp->rconn || pbase == 0 || pbase >= hmp->total_size ||
	    hammer2_cluster_meta_read < 1)
		return (false);
	vol = hammer2_get_volume(hmp, pbase);
	if (vol == NULL)
		return (false);
	mapping = vol->dev->bdev_file->f_mapping;
	index = (pbase - vol->offset) >> PAGE_SHIFT;
	folio = filemap_get_folio(mapping, index);
	if (!IS_ERR(folio)) {
		folio_put(folio);
		return (false);
	}

	DEFINE_READAHEAD(ractl, NULL, &ra, mapping, index);
	filemap_invalidate_lock_shared(mapping);
	blocks = min_t(u64, blocks, (HAMMER2_SEGSIZE64 -
	    (pbase & HAMMER2_SEGMASK64)) / HAMMER2_PBUFSIZE);
	page_cache_ra_unbounded(&ractl,
	    blocks * (HAMMER2_PBUFSIZE >> PAGE_SHIFT), 0);
	filemap_invalidate_unlock_shared(mapping);

	return (true);
}

static int
hammer2_bread(hammer2_dev_t *hmp, hammer2_io_t *dio)
{
	struct folio *folio;
	unsigned int nofs;
	int error;

	/*
	 * The device mapping's own gfp mask permits filesystem reclaim,
	 * and this is called under chain and inode locks, so the grab
	 * runs in a NOFS scope; xfs does the same around its buffer cache.
	 */
	nofs = memalloc_nofs_save();
	if (hammer2_io_buf_only) {	/* Linux */
		error = hammer2_io_buf_get(dio, 1, 0);
		memalloc_nofs_restore(nofs);
		return (error);
	}
	folio = hammer2_io_readahead(dio);	/* in memory: found once */
	while (folio == NULL) {
		folio = mapping_read_folio_gfp(hammer2_io_mapping(dio),
		    hammer2_io_index(dio), hammer2_io_gfp(dio));
		if (folio != ERR_PTR(-EINTR))
			break;
		/*
		 * Linux: the caller was killed and the read goes on.  It is
		 * waited for, as bread(9) does: a flush runs in its caller,
		 * and takes a block it did not get for one the media lost.
		 */
		folio = filemap_get_folio(hammer2_io_mapping(dio),
		    hammer2_io_index(dio));
		if (IS_ERR(folio)) {
			folio = NULL;	/* read, and reclaimed since */
			continue;
		}
		folio_wait_locked(folio);
		if (!folio_test_uptodate(folio)) {
			folio_put(folio);
			folio = ERR_PTR(-EIO);
		}
	}
	if (IS_ERR(folio) && PTR_ERR(folio) == -ENOMEM)	/* Linux */
		error = hammer2_io_buf_get(dio, 1, 0);
	memalloc_nofs_restore(nofs);
	if (IS_ERR(folio) && PTR_ERR(folio) == -ENOMEM)
		return (error);
	if (IS_ERR(folio))
		return (int)-PTR_ERR(folio);	/* the core's errnos are positive */
	error = hammer2_io_folio_check(dio, folio);
	if (error) {
		folio_put(folio);
		return (error);
	}
	dio->folio = folio;
	if (!folio_test_checked(folio) || dio->birth == 0 ||
	    folio_size(folio) != (size_t)dio->psize) {
		memset(dio->good, 0, sizeof(dio->good));	/* Linux */
		dio->birth = atomic64_inc_return(&hammer2_io_births);
		if (folio_size(folio) == (size_t)dio->psize)
			folio_set_checked(folio);
	}
	hammer2_inc_iostat(&hmp->iostat_read, dio->btype, dio->psize);

	return (0);
}

/*
 * Get the dio's folio WITHOUT reading it: the caller is about to write
 * every byte of the physical buffer (DOP_NEW zeroes it here, DOP_NEWNZ
 * fills it).  filemap_grab_folio() returns it locked; it is marked
 * uptodate so a later read finds it, and unlocked before return since
 * this file holds references, never locks, across the dio's life.
 */
static int
hammer2_getblk_new(hammer2_io_t *dio, int zero)
{
	struct folio *folio;
	unsigned int nofs;
	int error;

	nofs = memalloc_nofs_save();	/* as hammer2_bread() */
	if (hammer2_io_buf_only) {	/* Linux */
		error = hammer2_io_buf_get(dio, 0, zero);
		memalloc_nofs_restore(nofs);
		return (error);
	}
	folio = __filemap_get_folio(hammer2_io_mapping(dio),
	    hammer2_io_index(dio), FGP_LOCK | FGP_ACCESSED | FGP_CREAT,
	    hammer2_io_gfp(dio));
	if (IS_ERR(folio) && PTR_ERR(folio) == -ENOMEM)	/* Linux */
		error = hammer2_io_buf_get(dio, 0, zero);
	memalloc_nofs_restore(nofs);
	if (IS_ERR(folio) && PTR_ERR(folio) == -ENOMEM)
		return (error);
	if (IS_ERR(folio))
		return (int)-PTR_ERR(folio);	/* the core's errnos are positive */
	error = hammer2_io_folio_check(dio, folio);
	/*
	 * Linux: a grab creates a folio of the minimum order, so a larger one
	 * is read-ahead's and holds other blocks; marking it uptodate after
	 * a failed read would hand them out as read.
	 */
	if (error == 0 && folio_size(folio) > (size_t)dio->psize &&
	    !folio_test_uptodate(folio)) {
		WARN_ONCE(1, "hammer2: block %016llx inside a folio that failed its read\n",
		    (unsigned long long)dio->pbase);
		error = EIO;
	}
	if (error) {
		/* grab returns it locked, and it never became uptodate. */
		folio_unlock(folio);
		folio_put(folio);
		return (error);
	}
	if (zero)
		folio_zero_range(folio, hammer2_io_foff(dio, folio),
		    dio->psize);
	folio_mark_uptodate(folio);
	if (folio_size(folio) == (size_t)dio->psize)
		folio_set_checked(folio);	/* dio->good is clear */
	dio->birth = atomic64_inc_return(&hammer2_io_births);
	folio_unlock(folio);
	dio->folio = folio;

	return (0);
}

/*
 * Linux: the block of a connection device, which is a reply from the peer
 * and not a read of any media (doc/CLUSTER_PROTOCOL_DESIGN.md, the remote
 * element).  The offset is a handle, and hammer2_remote_fetch() returns
 * the block the feed stashed for it or asks the peer for it again.  The
 * round trip runs before the dio is entered and with no dio or hash lock
 * held, so a slow peer serializes nothing else on the device; a dio found
 * GOOD takes the carried path, and one filled by another thread while
 * this one fetched keeps its block and the fetched one is freed.  Nothing
 * is created or written here: proxies are never made locally, and a
 * write reaching a connection device is refused.
 */
static hammer2_io_t *
hammer2_io_getblk_conn(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase,
    int lsize, int op)
{
	hammer2_io_t *dio;
	char *buf = NULL;
	int error;

	if (op != HAMMER2_DOP_READ && op != HAMMER2_DOP_READQ) {
		WARN_ONCE(1, "hammer2: block %016llx created on a connection device\n",
		    (unsigned long long)lbase);
		return (NULL);
	}
	hammer2_mtx_ex(hammer2_io_lockp(hmp, lbase));
	dio = hammer2_io_alloc(hmp, lbase, btype, 0);
	hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
	if (dio) {
		if (READ_ONCE(dio->refs) & HAMMER2_DIO_GOOD) {
			hammer2_mtx_unlock(&dio->lock);
			return (dio);
		}
		hammer2_mtx_unlock(&dio->lock);	/* the reference holds it */
	} else if (op == HAMMER2_DOP_READQ) {
		return (NULL);
	}

	error = hammer2_remote_fetch(hmp, lbase, lsize, &buf);

	if (dio == NULL) {
		hammer2_mtx_ex(hammer2_io_lockp(hmp, lbase));
		dio = hammer2_io_alloc(hmp, lbase, btype, 1);
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
		if (dio == NULL) {
			if (buf)
				hammer2_remote_block_freed(hmp, 1);
			kvfree(buf);
			return (NULL);
		}
	} else {
		hammer2_mtx_ex(&dio->lock);
	}
	if (READ_ONCE(dio->refs) & HAMMER2_DIO_GOOD) {
		if (buf)
			hammer2_remote_block_freed(hmp, 1);
		kvfree(buf);
	} else if (error == 0 && (dio->folio || dio->buf)) {
		/* a block without GOOD: the fill is refused, never overwritten */
		WARN_ONCE(1, "hammer2: connection dio %016llx holds a block\n",
		    (unsigned long long)lbase);
		hammer2_remote_block_freed(hmp, 1);
		kvfree(buf);
		dio->error = EIO;
	} else if (error == 0) {
		dio->buf = buf;
		dio->error = 0;
		atomic_set_64(&dio->refs, HAMMER2_DIO_GOOD);
	} else {
		dio->error = error;
	}
	hammer2_mtx_unlock(&dio->lock);

	return (dio);
}

/* Linux: dio is locked and referenced, and is locked again on return. */
static void
hammer2_io_direct_wait(hammer2_io_t *dio)
{
	while (READ_ONCE(dio->refs) & HAMMER2_DIO_DIRECT) {
		hammer2_mtx_unlock(&dio->lock);
		wait_event(dio->hmp->direct_wq,
		    !(READ_ONCE(dio->refs) & HAMMER2_DIO_DIRECT));
		hammer2_mtx_ex(&dio->lock);
	}
}

/*
 * Linux: take the whole physical block at lbase for one write that goes to
 * the device from a file's own folio, with nothing of it in the device
 * mapping.  Returns a referenced dio with DIRECT set, or NULL when the block
 * is in memory already and has to be written there.
 *
 * DIRECT holds the device mapping off the block until the write is done
 * (hammer2_io_getblk()): a page read in ahead of it would hold the bytes of
 * the block's last owner and answer for the new ones afterward.
 */
hammer2_io_t *
hammer2_io_direct(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase)
{
	struct folio *folio;
	hammer2_io_t *dio;
	bool cached = true;

	if (hmp->rconn || hammer2_io_buf_only || hammer2_dev_in_error(hmp))
		return (NULL);
	hammer2_mtx_ex(hammer2_io_lockp(hmp, lbase));
	dio = hammer2_io_alloc(hmp, lbase, btype, 1);
	hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
	if (dio == NULL)
		return (NULL);
	hammer2_io_direct_wait(dio);
	if (!(READ_ONCE(dio->refs) & HAMMER2_DIO_GOOD)) {
		folio = filemap_get_folio(hammer2_io_mapping(dio),
		    hammer2_io_index(dio));
		cached = !IS_ERR(folio);
		if (cached)
			folio_put(folio);
	}
	if (!cached) {
		dio->dead = 0;
		dio->act = 0;	/* no buffer comes of it to be used again */
		memset(dio->good, 0, sizeof(dio->good));
		atomic_set_64(&dio->refs, HAMMER2_DIO_DIRECT);
		hammer2_inc_iostat(&hmp->iostat_write, btype, dio->psize);
	}
	hammer2_mtx_unlock(&dio->lock);
	if (cached)
		hammer2_io_putblk(&dio);
	else
		hammer2_io_trim(hmp);	/* its last drop may not */
	return (dio);
}

/*
 * Linux: the write is on the device, and the block is let go from the bio's
 * completion, with no lock.  Nobody changes a dio with DIRECT set: whoever
 * takes one waits for that to go (hammer2_io_direct_wait()), and has a
 * reference while it waits, so the last one goes with nobody to wake.  A dio
 * at no reference can be freed at once and is not looked at again.  False
 * where hammer2_io_direct_done() has a page to throw out.
 */
bool
hammer2_io_direct_end(hammer2_io_t *dio)
{
	hammer2_dev_t *hmp = dio->hmp;
	loff_t start = dio->pbase - dio->dbase;
	uint64_t refs;

	if (filemap_range_has_page(hammer2_io_mapping(dio), start,
	    start + dio->psize - 1) || !list_empty_careful(&dio->keep))
		return (false);
	do {
		refs = READ_ONCE(dio->refs);
	} while (!atomic_cmpset_64(&dio->refs, refs,
	    (refs - 1) & ~HAMMER2_DIO_DIRECT));
	if ((refs & HAMMER2_DIO_MASK) == 1)
		atomic_add_int(&hmp->iofree_count, 1);
	else
		wake_up_all(&hmp->direct_wq);
	return (true);
}

/*
 * Linux: the write is on the device.  The driver kept the device mapping off
 * the block; a reader of the device node did not have to, and what it brought
 * in may be older than the write, as after any direct write.
 */
void
hammer2_io_direct_done(hammer2_io_t *dio)
{
	hammer2_dev_t *hmp = dio->hmp;
	pgoff_t index = hammer2_io_index(dio);

	hammer2_mtx_ex(&dio->lock);
	invalidate_inode_pages2_range(hammer2_io_mapping(dio), index,
	    index + (dio->psize >> PAGE_SHIFT) - 1);
	atomic_clear_64(&dio->refs, (uint64_t)HAMMER2_DIO_DIRECT);
	hammer2_mtx_unlock(&dio->lock);
	wake_up_all(&hmp->direct_wq);
	hammer2_io_putblk(&dio);
}

/*
 * Linux: take a block that someone holds loaded, with no lock.  GOOD goes
 * with the last reference in one step (hammer2_io_putblk()), so a count above
 * zero beside it is a buffer that stays until this reference is dropped too.
 * The hash is walked under RCU, which is what frees a dio
 * (hammer2_io_free()); an entry taken off it meanwhile has no references and
 * is not taken, and a walk that misses one falls to the locked path.
 */
static hammer2_io_t *
hammer2_io_getfast(hammer2_dev_t *hmp, hammer2_off_t data_off, int lsize)
{
	hammer2_off_t lbase = data_off & ~HAMMER2_OFF_MASK_RADIX;
	hammer2_off_t pbase = lbase & ~HAMMER2_PBUFMASK64;
	hammer2_io_t *dio;
	uint64_t refs;

	if (((lbase + lsize - 1) & ~HAMMER2_PBUFMASK64) != pbase)
		return (NULL);
	rcu_read_lock();
	/* pairs with the release that links a dio, as the next one does */
	dio = smp_load_acquire(&hammer2_io_hashv(hmp, pbase)->base);
	for (; dio; dio = smp_load_acquire(&dio->next)) {	/* the same */
		if (dio->pbase != pbase)
			continue;
		do {
			refs = READ_ONCE(dio->refs);
			if ((refs & HAMMER2_DIO_GOOD) == 0) {	/* kept or in use */
				dio = NULL;
				break;
			}
		} while (!atomic_cmpset_64(&dio->refs, refs, refs + 1));
		break;
	}
	rcu_read_unlock();
	if (dio)
		hammer2_io_touch(dio);
	return (dio);
}

/*
 * Linux: drop a reference that is not the last, with no lock.  One of a dirty
 * block goes the locked way, which marks what changed (hammer2_io_putblk()).
 * A folio that is dirty already says nothing of that: its buffers are marked
 * part by part (hammer2_io_mark()), and dirty for another part it let the one
 * just changed stay unmarked until the last drop, past a volume header that
 * named it.
 */
static bool
hammer2_io_putfast(hammer2_io_t *dio)
{
	uint64_t refs;

	do {
		refs = READ_ONCE(dio->refs);
		if ((refs & HAMMER2_DIO_MASK) <= 1)
			return (false);
		if (refs & HAMMER2_DIO_DIRTY)
			return (false);
	} while (!atomic_cmpset_64(&dio->refs, refs, refs - 1));
	return (true);
}

/*
 * Linux: what changed of a block, in parts of 4 KiB.  A block is one folio
 * with one buffer of 64 KiB, since that is the block size set on the device,
 * and its writeback sends all of it for a 1 KiB inode or one 16 KiB table.
 * The device mapping's writeback writes the dirty buffers of a folio, of
 * whatever size they are, so a folio of which part changed is given buffers
 * and those of the part are marked.  Each dirty buffer is a request of its
 * own until the block layer merges them, so the buffers are the largest that
 * hold nothing else: a table of 16 KiB is one.  No part named is the whole
 * block, and so is a folio dirty without buffers.
 */
#define HAMMER2_DIO_PARTSIZE	(1 << HAMMER2_PARTRADIX)

/* dio->lock is held. */
static void
hammer2_io_setpart(hammer2_io_t *dio, hammer2_off_t lbase, int lsize)
{
	int off = (int)((lbase & ~HAMMER2_OFF_MASK_RADIX) - dio->pbase);

	dio->parts |= GENMASK((off + lsize - 1) / HAMMER2_DIO_PARTSIZE,
	    off / HAMMER2_DIO_PARTSIZE);
	/* hammer2_io_good() no longer answers for what is in the part */
	memset(&dio->good[off >> 14], 0,
	    (((off + lsize - 1) >> 14) - (off >> 14) + 1) *
	    sizeof(dio->good[0]));
	if (dio->dead)
		dio->dead &= ~hammer2_dedup_mask(dio, lbase, lsize);
}

/* The largest size of which each aligned piece is all named, or not at all. */
static unsigned int
hammer2_io_partsize(uint32_t parts)
{
	unsigned int n, i;
	uint32_t m;

	for (n = HAMMER2_DIO_PARTS / 2; n > 1; n /= 2) {
		for (i = 0; i < HAMMER2_DIO_PARTS; i += n) {
			m = parts & GENMASK(i + n - 1, i);
			if (m && m != GENMASK(i + n - 1, i))
				break;
		}
		if (i == HAMMER2_DIO_PARTS)
			break;
	}
	return (n * HAMMER2_DIO_PARTSIZE);
}

/*
 * Linux: the locked folio is about to be dirty with what no table names.  The
 * place of file data goes to the sender ahead, and a full fifo leaves it to
 * the commit that names it.  Inodes change until their flush and are not sent.
 */
static void
hammer2_io_later(hammer2_io_t *dio, struct folio *folio)
{
	hammer2_dev_t *hmp = dio->hmp;
	u64 pbase = dio->pbase;

	if (folio_test_dirty(folio))
		return;
	if (!folio_test_writeback(folio))
		folio_set_owner_2(folio);
	if (dio->btype == HAMMER2_BREF_TYPE_DATA && folio_test_owner_2(folio))
		kfifo_in_spinlocked(&hmp->direct_fifo, &pbase, 1,
		    &hmp->direct_fifo_spin);
}

/* Linux: a new block of this type waits for the commit that names it. */
static bool
hammer2_io_waits(int btype)
{
	return (btype == HAMMER2_BREF_TYPE_DATA ||
	    btype == HAMMER2_BREF_TYPE_INODE);
}

/*
 * Mark the folio dirty where the dio is.  dio->lock is held, and it orders
 * ahead of the folio's lock here as in folio_mark_dirty_lock().
 */
static void
hammer2_io_mark(hammer2_io_t *dio, struct folio *folio)
{
	struct buffer_head *bh, *head;
	uint32_t parts = dio->parts;
	unsigned int size = hammer2_io_partsize(parts), i = 0, n;
	bool later = !dio->now && folio_size(folio) == HAMMER2_PBUFSIZE;

	/* Ahead of the dirty mark: a commit that finds that finds this. */
	if (!later && folio_test_owner_2(folio))
		folio_clear_owner_2(folio);
	if (parts == 0 || parts == GENMASK(HAMMER2_DIO_PARTS - 1, 0) ||
	    folio_size(folio) != HAMMER2_PBUFSIZE ||
	    bdev_logical_block_size(file_bdev(dio->bdev_file)) > size) {
		if (later) {
			folio_lock(folio);
			hammer2_io_later(dio, folio);
			folio_mark_dirty(folio);
			folio_unlock(folio);
			return;
		}
		/* The change, then the test: a writeback clears, then copies. */
		smp_mb();
		if (!folio_test_dirty(folio) || folio_buffers(folio))
			folio_mark_dirty_lock(folio);
		return;
	}

	folio_lock(folio);
	if (later)
		hammer2_io_later(dio, folio);
	head = folio_buffers(folio);
	if (!folio_test_dirty(folio) && (head == NULL ||
	    (head->b_size != size && try_to_free_buffers(folio))))
		create_empty_buffers(folio, size, BIT(BH_Uptodate));
	bh = head = folio_buffers(folio);
	if (head == NULL) {
		folio_mark_dirty(folio);
	} else {
		/* Buffers kept from before may be larger than the part. */
		n = head->b_size / HAMMER2_DIO_PARTSIZE;
		do {
			if (parts & GENMASK(i + n - 1, i))
				mark_buffer_dirty(bh);
			i += n;
			bh = bh->b_this_page;
		} while (bh != head);
	}
	folio_unlock(folio);
}

/*
 * Linux: an inode's chain is being flushed, so its block goes with this commit
 * (hammer2_io_setnow()).  A new file's inode went with every commit there was
 * before its own, a third of what small saves beside a copied tree wrote.  The
 * caller's reference keeps dio->now until the block is marked for the last time.
 */
void
hammer2_io_named(hammer2_io_t *dio)
{
	struct folio *folio = dio->folio;

	if (READ_ONCE(dio->now) && !(folio && folio_test_owner_2(folio)))
		return;
	hammer2_mtx_ex(&dio->lock);
	dio->now = true;
	if (folio && folio_test_owner_2(folio))
		folio_clear_owner_2(folio);
	hammer2_mtx_unlock(&dio->lock);
}

/*
 * Linux: a table takes the address of a data block, so the block goes with
 * this commit.  A volume header needs on the media what it names and no more,
 * and file data is named by nothing until the flush of its chain: a commit
 * leaves it to the flusher, or to the commit of its file.  Without that one
 * save had to send what every other program had written.
 *
 * The folio's owner_2 flag says so, set only on a folio that was clean and
 * not under writeback: all that is on its way in it is such data.  dio->now is
 * set by any other change of the block, and takes the flag back at the next
 * mark.  The buffer layer sets the same flag on a folio it has read, which is
 * clean.
 */
void
hammer2_io_setnow(hammer2_dev_t *hmp, const hammer2_blockref_t *bref)
{
	hammer2_off_t pbase = bref->data_off &
	    ~(hammer2_off_t)HAMMER2_PBUFMASK64;
	hammer2_volume_t *vol;
	struct folio *folio;

	if (hmp->rconn || pbase == 0)
		return;
	vol = hammer2_get_volume(hmp, pbase);
	if (vol == NULL)
		return;
	folio = filemap_get_folio(vol->dev->bdev_file->f_mapping,
	    (pbase - vol->offset) >> PAGE_SHIFT);
	if (IS_ERR(folio))
		return;
	if (folio_test_owner_2(folio))
		folio_clear_owner_2(folio);
	folio_put(folio);
}

/*
 * The block of a chain that is gone, which was made since the last flush of
 * it and which no table on the media or in memory names: a file created and
 * removed again, or changed ahead of its removal, a directory's table that
 * emptied.  Nothing reads it, so it is not written either.  DragonFly means
 * hammer2_io_inval() to do that and leaves it empty.
 *
 * The buffers of a folio are of 4 KiB at the least and hold four inodes, so
 * dio->dead has a bit for each KiB and a buffer is cleaned when all of it is
 * dead.  A block taken in the same place again takes its bits back
 * (hammer2_io_setpart()).  The bits go with a dio the list of kept ones lets
 * go of, and the buffer is then written as it always was.
 */
void
hammer2_io_forget(hammer2_dev_t *hmp, const hammer2_blockref_t *bref)
{
	const int bits = 64 / HAMMER2_DIO_PARTS;	/* of dead, a part */
	const uint64_t frags = GENMASK_ULL(bits - 1, 0);
	hammer2_off_t data_off = bref->data_off;
	struct buffer_head *bh, *head;
	struct folio *folio;
	hammer2_io_t *dio;
	uint32_t parts = 0, m;
	bool dirty = false;
	int i, n;

	if (hmp->rconn || (data_off & ~HAMMER2_OFF_MASK_RADIX) == 0)
		return;

	hammer2_mtx_ex(hammer2_io_lockp(hmp, data_off));
	dio = hammer2_io_alloc(hmp, data_off, bref->type, 0);
	hammer2_mtx_unlock(hammer2_io_lockp(hmp, data_off));
	if (dio == NULL)
		return;

	dio->dead |= hammer2_dedup_mask(dio, data_off,
	    1U << (int)(data_off & HAMMER2_OFF_MASK_RADIX));
	for (i = 0; i < HAMMER2_DIO_PARTS; ++i)
		if ((dio->dead >> (i * bits) & frags) == frags)
			parts |= BIT(i);

	folio = dio->folio;
	if (parts == 0 || folio == NULL ||
	    folio_size(folio) != HAMMER2_PBUFSIZE)
		goto done;

	/* Or the last drop of the dio marks them again. */
	if ((READ_ONCE(dio->refs) & HAMMER2_DIO_DIRTY) && dio->parts) {
		dio->parts &= ~parts;
		if (dio->parts == 0)
			atomic_clear_64(&dio->refs,
			    (uint64_t)HAMMER2_DIO_DIRTY);
	}

	folio_lock(folio);
	bh = head = folio_buffers(folio);
	if (head) {
		n = head->b_size / HAMMER2_DIO_PARTSIZE;
		i = 0;
		do {
			m = GENMASK(i + n - 1, i);
			if ((parts & m) == m)
				clear_buffer_dirty(bh);
			else if (buffer_dirty(bh))
				dirty = true;
			i += n;
			bh = bh->b_this_page;
		} while (bh != head);
	} else {
		dirty = parts != GENMASK(HAMMER2_DIO_PARTS - 1, 0);
	}
	if (!dirty && folio_test_dirty(folio)) {
		folio_cancel_dirty(folio);
		/*
		 * The mapping's list of dirty folios loses an entry only as
		 * its writeback starts, so it is sent through that here, as
		 * ext4 does with a clean one it meets.  Each save walked past
		 * all that were left there until memory ran short.
		 */
		if (!folio_test_writeback(folio)) {
			folio_start_writeback(folio);
			folio_end_writeback(folio);
		}
	}
	folio_unlock(folio);
done:
	hammer2_mtx_unlock(&dio->lock);
	hammer2_io_putblk(&dio);
}

/*
 * Acquire the requested dio.
 * If DIO_GOOD is set the buffer already exists and is good to go.
 */
hammer2_io_t *
hammer2_io_getblk(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase, int lsize,
    int op)
{
	hammer2_io_t *dio;
	bool quick = op == HAMMER2_DOP_READQ;	/* Linux */
	int error;

	KKASSERT((1 << (int)(lbase & HAMMER2_OFF_MASK_RADIX)) == lsize);
	if (hmp->rconn)		/* Linux: a connection device, see above */
		return (hammer2_io_getblk_conn(hmp, btype, lbase, lsize, op));
	if (op == HAMMER2_DOP_READ || quick) {	/* Linux */
		dio = hammer2_io_getfast(hmp, lbase, lsize);
		if (dio)
			return (dio);
	}

	hammer2_mtx_ex(hammer2_io_lockp(hmp, lbase));
	if (op == HAMMER2_DOP_READQ) {
		dio = hammer2_io_alloc(hmp, lbase, btype, 0);
		if (dio == NULL) {
			hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
			return (NULL);
		}
		op = HAMMER2_DOP_READ;
	} else {
		dio = hammer2_io_alloc(hmp, lbase, btype, 1);
		if (dio == NULL) {	/* XXX Linux: hpanic returns */
			hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
			return (NULL);
		}
	}
	KKASSERT(dio);
	hammer2_assert_io_refs(dio); /* dio locked + refs > 0 */
	hammer2_mtx_unlock(hammer2_io_lockp(hmp, lbase));
	/*
	 * Linux: a file's folio is on its way to this block and the device
	 * mapping must not be filled ahead of it.  The dedup probe passes on;
	 * anyone else waits the write out.
	 */
	if (READ_ONCE(dio->refs) & HAMMER2_DIO_DIRECT) {
		if (quick) {
			hammer2_mtx_unlock(&dio->lock);
			hammer2_io_putblk(&dio);
			return (NULL);
		}
		hammer2_io_direct_wait(dio);
	}

	/* Buffer is already GOOD, handle the op and return. */
	if (READ_ONCE(dio->refs) & HAMMER2_DIO_GOOD) {
		switch (op) {
		case HAMMER2_DOP_NEW:
			memset(hammer2_io_data(dio, lbase), 0, lsize);
			fallthrough;
		case HAMMER2_DOP_NEWNZ:
			hammer2_io_setpart(dio, lbase, lsize);
			dio->now |= !hammer2_io_waits(btype);
			atomic_set_64(&dio->refs, HAMMER2_DIO_DIRTY);
			break;
		default:
			break;
		}
		hammer2_mtx_unlock(&dio->lock);
		return (dio);
	}

	/* GOOD is not set. */
	KKASSERT(dio->folio == NULL && dio->buf == NULL);

	error = 0;
	if (dio->pbase == (lbase & ~HAMMER2_OFF_MASK_RADIX) &&
	    dio->psize == lsize) {
		/* The whole physical buffer is being created. */
		switch (op) {
		case HAMMER2_DOP_NEW:
		case HAMMER2_DOP_NEWNZ:
			error = hammer2_getblk_new(dio, op == HAMMER2_DOP_NEW);
			if (error == 0) {
				hammer2_io_setpart(dio, lbase, lsize);
				dio->now |= !hammer2_io_waits(btype);
				atomic_set_64(&dio->refs, HAMMER2_DIO_DIRTY);
			}
			break;
		case HAMMER2_DOP_FRESH:		/* Linux */
			error = hammer2_getblk_new(dio, 1);
			break;
		default:
			error = hammer2_bread(hmp, dio);
			break;
		}
	} else {
		/* A logical buffer inside it: the rest must come from disk. */
		error = hammer2_bread(hmp, dio);
		if (dio->folio || dio->buf) {
			KKASSERT(error == 0);
			switch (op) {
			case HAMMER2_DOP_NEW:
				memset(hammer2_io_data(dio, lbase), 0, lsize);
				fallthrough;
			case HAMMER2_DOP_NEWNZ:
				hammer2_io_setpart(dio, lbase, lsize);
				dio->now |= !hammer2_io_waits(btype);
				atomic_set_64(&dio->refs, HAMMER2_DIO_DIRTY);
				break;
			default:
				break;
			}
		}
	}
	KKASSERT(error == 0 || (dio->folio == NULL && dio->buf == NULL));

	dio->error = error;
	if (error == 0)
		atomic_set_64(&dio->refs, HAMMER2_DIO_GOOD);

	hammer2_mtx_unlock(&dio->lock);

	/*
	 * Upstream carries "XXX error handling" here: an errored dio is
	 * returned with dio->error set and no buffer, and every caller
	 * reads ->error.  Kept, so the callers' contract is unchanged.
	 */

	return (dio);
}

/*
 * XXX Linux: a block of metadata that nothing uses keeps its folio, its GOOD
 * flag and what was read of its check codes, on a list of the device's that
 * memory pressure takes from.  Without it each lock of a chain whose block
 * nobody else held took two locks and the page cache's lookup to have the
 * folio again.  DragonFly's buffer cache holds the buffer in that place.
 *
 * A kept dio has no reference, is not DIRTY (its folio is marked before the
 * reference goes) and is taken again like one in use.  A walk of the list
 * takes a reference first, so the last drop is the walk's.  File data stays
 * with the file's own page cache.
 */
static bool
hammer2_io_keepable(const hammer2_io_t *dio, uint64_t refs)
{
	return ((refs & (HAMMER2_DIO_GOOD | HAMMER2_DIO_FLUSH |
	    HAMMER2_DIO_DIRECT | HAMMER2_DIO_RELEASE)) == HAMMER2_DIO_GOOD &&
	    dio->btype != HAMMER2_BREF_TYPE_DATA && dio->folio &&
	    READ_ONCE(dio->hmp->keep_shrinker) &&
	    !hammer2_dev_in_error(dio->hmp));
}

struct hammer2_iokeep_walk {
	struct list_head	dispose;
	bool			all;	/* used since or not */
};

static enum lru_status
hammer2_io_keep_isolate(struct list_head *item, struct list_lru_one *lru,
    void *arg)
{
	hammer2_io_t *dio = container_of(item, hammer2_io_t, keep);
	struct hammer2_iokeep_walk *walk = arg;

	if (!walk->all && READ_ONCE(dio->act) > 0) {
		WRITE_ONCE(dio->act, 0);
		return (LRU_ROTATE);
	}
	/* one in use stays, since its last drop may have seen it listed */
	if (atomic_cmpset_64(&dio->refs, HAMMER2_DIO_GOOD,
	    HAMMER2_DIO_GOOD | 1) == 0)
		return (walk->all ? LRU_SKIP : LRU_ROTATE);
	list_lru_isolate_move(lru, item, &walk->dispose);
	return (LRU_REMOVED);
}

static void
hammer2_io_keep_dispose(struct hammer2_iokeep_walk *walk)
{
	hammer2_io_t *dio, *next;
	struct address_space *mapping;
	pgoff_t index;

	list_for_each_entry_safe(dio, next, &walk->dispose, keep) {
		mapping = hammer2_io_mapping(dio);
		index = hammer2_io_index(dio);
		atomic_set_64(&dio->refs, HAMMER2_DIO_RELEASE);
		/* its last drop elsewhere may be listing it again */
		list_del_init_careful(&dio->keep);
		hammer2_io_putblk(&dio);
		/*
		 * The folio is what pressure is after; one in use stays.  A
		 * drain leaves it to the close of the device, or to
		 * hammer2_io_discard(), which take the mapping whole.
		 */
		if (!walk->all)
			invalidate_mapping_pages(mapping, index, index +
			    (HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1);
	}
}

/* Under the shrinker of hammer2_chain_keep_init(). */
unsigned long
hammer2_io_keep_scan(hammer2_dev_t *hmp, struct shrink_control *sc)
{
	struct hammer2_iokeep_walk walk = {
		.dispose = LIST_HEAD_INIT(walk.dispose),
	};
	unsigned long n;

	n = list_lru_shrink_walk(&hmp->iokeep, sc, hammer2_io_keep_isolate,
	    &walk);
	hammer2_io_keep_dispose(&walk);
	return (n);
}

/* Every kept block nothing uses goes. */
void
hammer2_io_keep_drain(hammer2_dev_t *hmp)
{
	struct hammer2_iokeep_walk walk = {
		.dispose = LIST_HEAD_INIT(walk.dispose),
		.all = true,
	};

	if (hmp->iokeep.node == NULL)
		return;
	while (list_lru_walk(&hmp->iokeep, hammer2_io_keep_isolate, &walk,
	    ULONG_MAX))
		hammer2_io_keep_dispose(&walk);
}

/*
 * Release our ref on *diop.
 * On the 1->0 transition we clear DIO_GOOD and dispose of dio->folio.
 * Linux: or keep both, see hammer2_io_keepable().
 */
void
hammer2_io_putblk(hammer2_io_t **diop)
{
	hammer2_dev_t *hmp;
	hammer2_io_t *dio;
	struct folio *folio;
	char *buf;
	uint64_t orefs, nrefs;	/* Linux: nrefs */
	bool keep;		/* Linux */

	dio = *diop;
	*diop = NULL;
	if (dio == NULL)	/* Linux: a chain whose first read failed */
		return;

	if (hammer2_io_putfast(dio))	/* Linux */
		return;

	hammer2_mtx_ex(&dio->lock);
	if ((READ_ONCE(dio->refs) & HAMMER2_DIO_MASK) == 0) {
		hammer2_mtx_unlock(&dio->lock);
		return; /* lost race */
	}
	hammer2_assert_io_refs(dio);

	/*
	 * Drop refs.
	 * On the 1->0 transition clear DIO_GOOD.
	 * On any other transition we can return early.
	 */
	do {	/* Linux: against hammer2_io_getfast() and _putfast() */
		orefs = READ_ONCE(dio->refs);
		nrefs = orefs - 1;
		keep = false;
		if ((nrefs & HAMMER2_DIO_MASK) != 0)
			continue;
		keep = hammer2_io_keepable(dio, orefs);
		if (keep) {
			if (orefs & HAMMER2_DIO_DIRTY)
				hammer2_io_mark(dio, dio->folio);
			nrefs &= ~HAMMER2_DIO_DIRTY;
		} else {
			nrefs &= ~(HAMMER2_DIO_GOOD | HAMMER2_DIO_DIRTY |
			    HAMMER2_DIO_FLUSH |	/* as DragonFly clears it */
			    HAMMER2_DIO_RELEASE);
		}
	} while (!atomic_cmpset_64(&dio->refs, orefs, nrefs));
	if (keep) {
		/* Taken again meanwhile or not, a change of it needs the lock. */
		if (orefs & HAMMER2_DIO_DIRTY)
			hammer2_inc_iostat(&dio->hmp->iostat_write, dio->btype,
			    dio->psize);
		dio->parts = 0;
		dio->now = false;
		if (list_empty_careful(&dio->keep))
			list_lru_add_obj(&dio->hmp->iokeep, &dio->keep);
		hammer2_mtx_unlock(&dio->lock);
		return;
	}
	if ((nrefs & HAMMER2_DIO_MASK) != 0) {
		/*
		 * Linux: DragonFly's dio holds its buffer locked until the
		 * last drop, so nothing writes the buffer while a chain may
		 * still change it.  A page cache folio is not held that way:
		 * writeback can clean it while the dio is referenced, and a
		 * chain modified afterwards then reaches the page cache's
		 * dirty set only on the last drop, which another chain in
		 * the same block can hold off past a volume header naming
		 * the modified chain.  A dirty dio's folio is therefore
		 * marked again on every drop, when the holder's changes are
		 * complete, so the writeback before a volume header writes
		 * every block a released chain modified.  A block in the
		 * port's own buffer is pushed by the volume flush instead
		 * (hammer2_io_push_bufs()), since offering it back costs a
		 * copy of the whole block and can cost a write.
		 */
		if ((orefs & (HAMMER2_DIO_GOOD | HAMMER2_DIO_DIRTY)) ==
		    (HAMMER2_DIO_GOOD | HAMMER2_DIO_DIRTY) &&
		    !hammer2_dev_in_error(dio->hmp) &&
		    dio->folio)
			hammer2_io_mark(dio, dio->folio);
		hammer2_mtx_unlock(&dio->lock);
		return;
	}

	/* Lastdrop (1->0 transition) case. */
	hmp = dio->hmp;
	if (!list_empty_careful(&dio->keep))	/* Linux: kept before */
		list_lru_del_obj(&hmp->iokeep, &dio->keep);
	/*
	 * Linux: after hpanic() marked the device in error, a dirty block
	 * is disposed of as if the write had failed, so nothing written
	 * after the fault reaches the media; see hpanic in hammer2_os.h.
	 */
	if ((orefs & HAMMER2_DIO_DIRTY) && hammer2_dev_in_error(dio->hmp)) {
		pr_warn_once(KBUILD_MODNAME ": device in error, block %016llx dropped unwritten\n",
		    (long long)dio->pbase);
		orefs &= ~HAMMER2_DIO_DIRTY;
	}
	folio = dio->folio;
	if (folio && hammer2_dev_in_error(dio->hmp)) {
		/* A folio dirtied by an earlier drop is taken back too. */
		folio_lock(folio);
		folio_cancel_dirty(folio);
		folio_unlock(folio);
	}
	dio->folio = NULL;
	buf = dio->buf;
	dio->buf = NULL;

	/*
	 * Dispose of the folio reference.  The BSD version chooses among
	 * bdwrite (delay), bawrite/cluster_write (issue now) and
	 * brelse/bqrelse here; on Linux "delay" is what marking a page
	 * cache folio dirty already means, and "issue now" is
	 * filemap_fdatawrite_range over exactly this buffer.  Dillon's
	 * reasoning for defaulting to delay is kept from upstream:
	 *
	 *   Allows dirty buffers to accumulate and possibly be canceled
	 *   (e.g. by a 'rm'), by default we will burst-write later.  Due
	 *   to the way chains are locked, buffers may be cycled in and
	 *   out quite often and disposal here can cause multiple writes
	 *   or write-read stalls.  If FLUSH is set we do want to issue
	 *   the actual write; this typically occurs in the write-behind
	 *   case when writing to large files.
	 */
	if ((orefs & HAMMER2_DIO_GOOD) && folio) {
		if (orefs & HAMMER2_DIO_DIRTY) {
			hammer2_io_mark(dio, folio);
			if (orefs & HAMMER2_DIO_FLUSH) {
				loff_t start = (loff_t)(dio->pbase - dio->dbase);

				filemap_fdatawrite_range(hammer2_io_mapping(dio),
				    start, start + dio->psize - 1);
			}
			hammer2_inc_iostat(&hmp->iostat_write, dio->btype,
			    dio->psize);
		}
		folio_put(folio);
	} else if (folio) {
		/* Errored disposal of buffer. */
		folio_put(folio);
	}
	if (buf) {	/* Linux: the block the page cache could not hold */
		if ((orefs & HAMMER2_DIO_GOOD) && (orefs & HAMMER2_DIO_DIRTY) &&
		    hmp->rconn) {
			/* Linux: a connection device has nothing to write to */
			WARN_ONCE(1, "hammer2: block %016llx dirtied on a connection device\n",
			    (unsigned long long)dio->pbase);
		} else if ((orefs & HAMMER2_DIO_GOOD) &&
		    (orefs & HAMMER2_DIO_DIRTY)) {
			hammer2_io_buf_put(dio, buf,
			    (orefs & HAMMER2_DIO_FLUSH) != 0);
			hammer2_inc_iostat(&hmp->iostat_write, dio->btype,
			    dio->psize);
		}
		if (hmp->rconn)
			hammer2_remote_block_freed(hmp, 0);
		else
			atomic_add_int(&hmp->iobuf_count, -1);
		kvfree(buf);	/* Linux: vmalloc here, kvmalloc on a connection device */
	}

	/* Update iofree_count before disposing of the dio. */
	atomic_add_int(&hmp->iofree_count, 1);

	dio->parts = 0;		/* Linux */
	dio->now = false;
	KKASSERT(!(READ_ONCE(dio->refs) & HAMMER2_DIO_GOOD));
	hammer2_mtx_unlock(&dio->lock);
	/* Another process may come in and get/put this dio. */

	hammer2_io_trim(hmp);	/* Linux */
}

char *
hammer2_io_data(hammer2_io_t *dio, hammer2_off_t lbase)
{
	struct folio *folio;
	int off;

	folio = dio->folio;
	KASSERTMSG(folio != NULL || dio->buf != NULL, "NULL dio folio");

	off = (int)((lbase & ~HAMMER2_OFF_MASK_RADIX) - dio->pbase);

	KASSERTMSG(off >= 0, "bad offset not 0x%x >= 0x%x", off, 0);
	KASSERTMSG(off < dio->psize, "bad offset not 0x%x < 0x%x",
	    off, dio->psize);

	if (dio->buf)	/* Linux: the block the page cache could not hold */
		return (dio->buf + off);
	return ((char *)folio_address(folio) + hammer2_io_foff(dio, folio) +
	    off);
}

int
hammer2_io_new(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase, int lsize,
    hammer2_io_t **diop)
{
	*diop = hammer2_io_getblk(hmp, btype, lbase, lsize, HAMMER2_DOP_NEW);
	if (*diop == NULL)	/* XXX Linux: hpanic returns */
		return (HAMMER2_ERROR_EIO);
	return ((*diop)->error);
}

int
hammer2_io_newnz(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase, int lsize,
    hammer2_io_t **diop)
{
	*diop = hammer2_io_getblk(hmp, btype, lbase, lsize, HAMMER2_DOP_NEWNZ);
	if (*diop == NULL)	/* XXX Linux: hpanic returns */
		return (HAMMER2_ERROR_EIO);
	return ((*diop)->error);
}

/*
 * Linux: a physical block of which nothing is allocated, so that what is put
 * into it needs no read.  It is not dirty: each piece marks its own part, where
 * upstream's buffer is written whole for the first 16 KiB table in it.
 */
void
hammer2_io_fresh(hammer2_dev_t *hmp, int btype, hammer2_off_t pbase)
{
	hammer2_io_t *dio;

	dio = hammer2_io_getblk(hmp, btype, pbase | HAMMER2_PBUFRADIX,
	    HAMMER2_PBUFSIZE, HAMMER2_DOP_FRESH);
	hammer2_io_putblk(&dio);
}

int
hammer2_io_bread(hammer2_dev_t *hmp, int btype, hammer2_off_t lbase, int lsize,
    hammer2_io_t **diop)
{
	*diop = hammer2_io_getblk(hmp, btype, lbase, lsize, HAMMER2_DOP_READ);
	if (*diop == NULL)	/* XXX Linux: hpanic returns */
		return (HAMMER2_ERROR_EIO);
	return ((*diop)->error);
}

hammer2_io_t *
hammer2_io_getquick(hammer2_dev_t *hmp, hammer2_off_t lbase, int lsize)
{
	return (hammer2_io_getblk(hmp, 0, lbase, lsize, HAMMER2_DOP_READQ));
}

/*
 * Ref a dio that is already owned, by DragonFly's atomic_add_64 on refs.
 */
void
hammer2_io_ref(hammer2_io_t *dio)
{
	atomic_add_64(&dio->refs, 1);
}

/*
 * Linux: the blocks of a buffer that passed their check code, so that a
 * chain dropped and looked up again does not hash its block again while the
 * page cache still holds it.  DragonFly had such a mask of what was checked
 * and gave it up, since a block can be reached through two chains and one
 * of them name other content than the other.  What is kept here is not that
 * a block was checked but the check value it passed with, folded with its
 * place and size, so a blockref that wants another value finds no match and
 * the block is hashed.
 *
 * Good only for the folio it was taken from: PG_checked, which a new folio
 * has clear, is set with the four words cleared, and a folio holding more
 * than one buffer is left out.  A part being dirtied clears its own, and not
 * those beside it: a save writes the index block of a file and then the one
 * above it into the same buffer, and the next save reads both.  One is
 * taken by the holder of the block's chain, once the block passed or once
 * the flush made its check value, and a dirty buffer does not stand against
 * it: the block changes only after hammer2_chain_modify() under that same
 * lock, which dirties the buffer again.  Four words: the indirect blocks a
 * lookup walks are 16 KiB, four to a buffer.
 */
static uint64_t
hammer2_io_good_word(const hammer2_blockref_t *bref)
{
	uint64_t place = bref->data_off &
	    (HAMMER2_PBUFMASK64 | HAMMER2_OFF_MASK_RADIX);

	switch (HAMMER2_DEC_CHECK(bref->methods)) {
	case HAMMER2_CHECK_XXHASH64:
		return (bref->check.xxhash64.value ^
		    ((place + 1) * GOLDEN_RATIO_64));
	case HAMMER2_CHECK_ISCSI32:
		return (bref->check.iscsi32.value ^
		    ((place + 1) * GOLDEN_RATIO_64));
	case HAMMER2_CHECK_FREEMAP:
		return (bref->check.freemap.icrc32 ^
		    ((place + 1) * GOLDEN_RATIO_64));
	default:
		return (0);
	}
}

#define HAMMER2_IO_GOOD_SLOT(bref)	(((bref)->data_off >> 14) & 3)

/* Linux */
int
hammer2_io_good(const hammer2_io_t *dio, const hammer2_blockref_t *bref)
{
	uint64_t word = hammer2_io_good_word(bref);

	return (word != 0 &&
	    READ_ONCE(dio->good[HAMMER2_IO_GOOD_SLOT(bref)]) == word);
}

/* Linux */
void
hammer2_io_setgood(hammer2_io_t *dio, const hammer2_blockref_t *bref)
{
	hammer2_mtx_ex(&dio->lock);
	if (dio->folio && folio_test_checked(dio->folio) &&
	    folio_size(dio->folio) == (size_t)dio->psize) {
		dio->counts[HAMMER2_IO_GOOD_SLOT(bref)] = 0;
		WRITE_ONCE(dio->good[HAMMER2_IO_GOOD_SLOT(bref)],
		    hammer2_io_good_word(bref));
	}
	hammer2_mtx_unlock(&dio->lock);
}

/*
 * Linux: what hammer2_chain_countbrefs() read of a block table, kept as long
 * as the table's check value is and good for the same content.  Non-zero
 * counts are stored, zero asks; returns those kept, or zero.
 */
uint32_t
hammer2_io_counts(hammer2_io_t *dio, const hammer2_blockref_t *bref,
    uint32_t counts)
{
	const int slot = HAMMER2_IO_GOOD_SLOT(bref);

	if (!hammer2_io_good(dio, bref))
		return (0);
	hammer2_mtx_ex(&dio->lock);
	if (!hammer2_io_good(dio, bref))
		counts = 0;
	else if (counts)
		dio->counts[slot] = counts;
	else
		counts = dio->counts[slot];
	hammer2_mtx_unlock(&dio->lock);

	return (counts);
}

/*
 * FreeBSD sets these flag bits with an atomic OR outside the dio lock.
 * The lock is taken instead: it is a sleeping lock and the bits share a
 * word with the refcount that putblk reads under it.
 */
static inline void
hammer2_io_setflags(hammer2_io_t *dio, uint64_t flags)
{
	hammer2_mtx_ex(&dio->lock);
	atomic_set_64(&dio->refs, flags);
	if (flags & HAMMER2_DIO_DIRTY)
		memset(dio->good, 0, sizeof(dio->good));	/* Linux */
	hammer2_mtx_unlock(&dio->lock);
}

void
hammer2_io_bawrite(hammer2_io_t **diop)
{
	hammer2_io_setflags(*diop, HAMMER2_DIO_DIRTY | HAMMER2_DIO_FLUSH);
	hammer2_io_putblk(diop);
}

void
hammer2_io_bdwrite(hammer2_io_t **diop)
{
	hammer2_io_setflags(*diop, HAMMER2_DIO_DIRTY);
	hammer2_io_putblk(diop);
}

int
hammer2_io_bwrite(hammer2_io_t **diop)
{
	hammer2_io_setflags(*diop, HAMMER2_DIO_DIRTY | HAMMER2_DIO_FLUSH);
	hammer2_io_putblk(diop);

	return (0); /* upstream: XXX */
}

void
hammer2_io_setdirty(hammer2_io_t *dio, hammer2_off_t lbase, int lsize,
    bool now)
{
	/*
	 * Linux: four inodes share a part and sixteen a check mark's 16 KiB.
	 * The marks are taken back by the last drop, which the caller's
	 * reference holds off, and by hammer2_io_forget() for a part none of
	 * which is in use, so what is found set here stays set.
	 */
	int off = (int)((lbase & ~HAMMER2_OFF_MASK_RADIX) - dio->pbase);
	uint32_t parts = GENMASK((off + lsize - 1) / HAMMER2_DIO_PARTSIZE,
	    off / HAMMER2_DIO_PARTSIZE);

	if ((READ_ONCE(dio->refs) & HAMMER2_DIO_DIRTY) &&
	    (READ_ONCE(dio->parts) & parts) == parts &&
	    (!now || READ_ONCE(dio->now)) &&
	    READ_ONCE(dio->dead) == 0 && lsize <= 16384 &&
	    READ_ONCE(dio->good[off >> 14]) == 0)
		return;

	hammer2_mtx_ex(&dio->lock);
	hammer2_io_setpart(dio, lbase, lsize);	/* Linux */
	dio->now |= now;
	atomic_set_64(&dio->refs, HAMMER2_DIO_DIRTY);
	hammer2_mtx_unlock(&dio->lock);
}

void
hammer2_io_brelse(hammer2_io_t **diop)
{
	hammer2_io_putblk(diop);
}

void
hammer2_io_bqrelse(hammer2_io_t **diop)
{
	hammer2_io_putblk(diop);
}

/*
 * Two DragonFly entry points the carried core still calls
 * (hammer2_flush.c:932, hammer2_chain.c:847) and FreeBSD dropped:
 *
 * hammer2_io_inval() is a NOP upstream too ("for now, don't try to
 * invalidate the data areas", hammer2_io.c:660), kept so the callers
 * stay byte-identical.
 *
 * hammer2_io_bkvasync() is bkvasync(9): on DragonFly a buffer's kernel
 * virtual mapping can be stale on another CPU after the buffer is
 * recycled and must be synchronised before the data is read.  A page
 * cache folio is the memory, not a mapping of it, so there is nothing
 * to synchronise.
 */
void
hammer2_io_inval(hammer2_io_t *dio __always_unused,
    hammer2_off_t data_off __always_unused, unsigned int bytes __always_unused)
{
}

void
hammer2_io_bkvasync(hammer2_io_t *dio)
{
	KKASSERT(dio->folio != NULL || dio->buf != NULL);
}

/*
 * ---- Carried from FreeBSD below this line: the hash and the dedup
 * ---- masks.  Neither touches the buffer; the one port mark is in the cleanup.
 */

/*
 * Lookup and reference the requested dio.
 */
static hammer2_io_t *
hammer2_io_hash_lookup(hammer2_dev_t *hmp, hammer2_off_t pbase, uint64_t *refsp)
{
	hammer2_io_hash_t *hash;
	hammer2_io_t *dio;
	uint64_t refs;

	hash = hammer2_io_hashv(hmp, pbase);
	hammer2_mtx_assert_ex(&hash->lock);

	if (refsp)
		*refsp = 0;

	for (dio = hash->base; dio; dio = dio->next) {
		if (dio->pbase == pbase) {
			hammer2_mtx_ex(&dio->lock);
			refs = atomic_fetchadd_64(&dio->refs, 1);
			if ((refs & (HAMMER2_DIO_MASK | HAMMER2_DIO_GOOD)) == 0)
				atomic_add_int(&dio->hmp->iofree_count, -1);
			if (refsp)
				*refsp = refs;
			break;
		}
	}

	if (dio)
		hammer2_assert_io_refs(dio);
	return (dio);
}

/*
 * Enter a dio into the hash.  If the pbase already exists in the hash,
 * the xio in the hash is referenced and returned.  If dio is sucessfully
 * entered into the hash, NULL is returned.
 */
static hammer2_io_t *
hammer2_io_hash_enter(hammer2_dev_t *hmp, hammer2_io_t *dio, uint64_t *refsp)
{
	hammer2_io_hash_t *hash;
	hammer2_io_t *xio, **xiop;
	uint64_t refs;

	hash = hammer2_io_hashv(hmp, dio->pbase);
	hammer2_mtx_assert_ex(&hash->lock);
	hammer2_assert_io_refs(dio);

	if (refsp)
		*refsp = 0;

	for (xiop = &hash->base; (xio = *xiop) != NULL; xiop = &xio->next) {
		if (xio->pbase == dio->pbase) {
			refs = atomic_fetchadd_64(&xio->refs, 1);
			if ((refs & (HAMMER2_DIO_MASK | HAMMER2_DIO_GOOD)) == 0)
				atomic_add_int(&xio->hmp->iofree_count, -1);
			if (refsp)
				*refsp = refs;
			goto done;
		}
	}
	dio->next = NULL;
	smp_store_release(xiop, dio);	/* Linux: hammer2_io_getfast() */
done:
	return (xio);
}

/*
 * Clean out a limited number of freeable DIOs.
 */
static void
hammer2_io_hash_cleanup(hammer2_dev_t *hmp, int dio_limit)
{
	hammer2_io_hash_t *hash;
	hammer2_io_t *dio, **diop, *cleanbase, **cleanapp;
	int count, maxscan, act, i;

	count = READ_ONCE(hmp->iofree_count) - dio_limit + 32;
	if (count <= 0)
		return;

	cleanbase = NULL;
	cleanapp = &cleanbase;
	i = atomic_fetchadd_int(&hmp->io_iterator, 1);	/* Linux */
	maxscan = HAMMER2_IOHASH_SIZE;

	while (count > 0 && maxscan--) {
		hash = &hmp->iohash[i & HAMMER2_IOHASH_MASK];
		i = atomic_fetchadd_int(&hmp->io_iterator, 1);
		/* Linux: a bucket or a dio in use is passed by, not waited for */
		if (READ_ONCE(hash->base) == NULL ||
		    hammer2_mtx_ex_try(&hash->lock) != 0)
			continue;
		diop = &hash->base;
		while ((dio = *diop) != NULL) {
			/*
			 * XXX Linux: one in use, or too young, is passed by
			 * without its lock; hammer2_io_getfast() counts the
			 * age without it too.
			 */
			act = READ_ONCE(dio->act);
			if (act > 0) {
				act -= (getticks() - READ_ONCE(dio->ticks)) /
				    hz + 1;
				WRITE_ONCE(dio->act, max(act, 0));
			}
			if (act > 0 || (READ_ONCE(dio->refs) &
			    (HAMMER2_DIO_MASK | HAMMER2_DIO_GOOD)) != 0) {
				diop = &dio->next;
				continue;
			}
			/*
			 * XXX Linux: hammer2_io_putblk() drops the last ref
			 * and then disposes of the buffer, still under
			 * dio->lock.  The FreeBSD port reads refs here under
			 * the hash lock alone, so a dio inside that window
			 * reads as free, is unhashed, and is freed under its
			 * holder, whose unlock then lands on freed memory.
			 * DragonFly keeps DIO_INPROG set across the window;
			 * the port takes the lock the holder is under, in
			 * the order hammer2_io_hash_lookup() already uses.
			 */
			if (hammer2_mtx_ex_try(&dio->lock) != 0) {
				diop = &dio->next;
				continue;
			}
			if ((READ_ONCE(dio->refs) &		/* Linux: or kept */
			    (HAMMER2_DIO_MASK | HAMMER2_DIO_GOOD)) != 0) {
				hammer2_mtx_unlock(&dio->lock);
				diop = &dio->next;
				continue;
			}
			KKASSERT(dio->folio == NULL);
			hammer2_mtx_unlock(&dio->lock);
			WRITE_ONCE(*diop, dio->next);
			WRITE_ONCE(dio->next, NULL);
			WRITE_ONCE(*cleanapp, dio);
			cleanapp = &dio->next;
			--count;
			/* diop remains unchanged */
			this_cpu_add(hammer2_count_dio_allocated, -1);
			atomic_add_int(&hmp->iofree_count, -1);
		}
		hammer2_mtx_unlock(&hash->lock);
	}

	/* Get rid of dios on clean list without holding any locks. */
	while ((dio = cleanbase) != NULL) {
		cleanbase = dio->next;
		WRITE_ONCE(dio->next, NULL);
		KKASSERT(dio->folio == NULL &&
		    (READ_ONCE(dio->refs) & HAMMER2_DIO_MASK) == 0);
		if (READ_ONCE(dio->refs) & HAMMER2_DIO_DIRTY)
			hprintf("dirty buffer %016llx/%d\n",
			    (long long)dio->pbase, dio->psize);
		hammer2_io_free(dio);
	}
}

/*
 * We cache free buffers so re-use cases can use a shared lock,
 * but if too many build up we have to clean them out.
 * Linux: apart from hammer2_io_putblk(), for hammer2_io_direct().
 */
static void
hammer2_io_trim(hammer2_dev_t *hmp)
{
	int dio_limit = hammer2_dio_limit;

	if (dio_limit < 256)
		dio_limit = 256;
	if (dio_limit > 1024*1024)
		dio_limit = 1024*1024;
	if (READ_ONCE(hmp->iofree_count) > dio_limit)
		hammer2_io_hash_cleanup(hmp, dio_limit);
}

/*
 * Linux: a device in error writes nothing more.  The io layer's own
 * dirty marks are refused at the last drop above, but a folio dirtied
 * before the fault is the block device's to write back, at the next
 * periodic writeback or when the device is closed at unmount, so the
 * device mapping is emptied without writing it, as a removed device's
 * is.  A dio still holding a folio keeps the memory; a later read
 * comes from the media, and one of a block that never got there is an
 * error (hammer2_chain_load_data()).
 * Called from ->sync_fs and before the device closes.
 */
void
hammer2_io_discard(hammer2_dev_t *hmp)
{
	int i;

	if (!hammer2_dev_in_error(hmp))
		return;
	hammer2_io_keep_drain(hmp);	/* so a later read is the media's */
	for (i = 0; i < hmp->nvolumes; ++i)
		if (hmp->volumes[i].dev && hmp->volumes[i].dev->bdev_file)
			truncate_inode_pages(
			    hmp->volumes[i].dev->bdev_file->f_mapping, 0);
}

/*
 * Destroy all DIOs associated with the media.
 */
void
hammer2_io_hash_cleanup_all(hammer2_dev_t *hmp)
{
	hammer2_io_hash_t *hash;
	hammer2_io_t *dio;
	int i;

	for (i = 0; i < HAMMER2_IOHASH_SIZE; ++i) {
		hash = &hmp->iohash[i];
		if (READ_ONCE(hash->base) == NULL)	/* Linux: most are */
			continue;
		hammer2_mtx_ex(&hash->lock);
		while ((dio = hash->base) != NULL) {
			hash->base = dio->next;
			dio->next = NULL;
			KKASSERT(dio->folio == NULL &&
			    (READ_ONCE(dio->refs) & HAMMER2_DIO_MASK) == 0);
			if (READ_ONCE(dio->refs) & HAMMER2_DIO_DIRTY)
				hprintf("dirty buffer %016llx/%d\n",
				    (long long)dio->pbase, dio->psize);
			hammer2_io_free(dio);
			this_cpu_add(hammer2_count_dio_allocated, -1);
			atomic_add_int(&hmp->iofree_count, -1);
		}
		hammer2_mtx_unlock(&hash->lock);
	}
}

/*
 * Linux: a dirty dio held in the port's own buffer reaches the page cache
 * or the media only when the buffer is offered back, which putblk does at
 * the last drop, so another holder of the block can keep it from the
 * writeback a volume flush issues before its header.  The flush pushes
 * every such dio still referenced first, the buffer's counterpart of the
 * folio mark putblk makes at every drop.  None exists unless the page
 * cache refused a block or io_buf_only is set, and the walk is skipped
 * then.
 *
 * DEFER(a commit stall measured under io_buf_only): the walk holds
 * a bucket's lock across hammer2_io_buf_put(), which writes synchronously when
 * the page cache refuses the block; take a reference per dio and push it
 * outside the lock instead.
 */
void
hammer2_io_push_bufs(hammer2_dev_t *hmp)
{
	hammer2_io_t *dio;
	int i;

	if (hmp->rconn || READ_ONCE(hmp->iobuf_count) == 0 ||
	    hammer2_dev_in_error(hmp))
		return;
	for (i = 0; i < HAMMER2_IOHASH_SIZE; ++i) {
		if (READ_ONCE(hmp->iohash[i].base) == NULL)
			continue;
		hammer2_mtx_ex(&hmp->iohash[i].lock);
		for (dio = hmp->iohash[i].base; dio; dio = dio->next) {
			hammer2_mtx_ex(&dio->lock);
			if (dio->buf && (READ_ONCE(dio->refs) & HAMMER2_DIO_MASK) &&
			    (READ_ONCE(dio->refs) & (HAMMER2_DIO_GOOD | HAMMER2_DIO_DIRTY)) ==
			    (HAMMER2_DIO_GOOD | HAMMER2_DIO_DIRTY))
				hammer2_io_buf_put(dio, dio->buf,
				    (READ_ONCE(dio->refs) & HAMMER2_DIO_FLUSH) != 0);
			hammer2_mtx_unlock(&dio->lock);
		}
		hammer2_mtx_unlock(&hmp->iohash[i].lock);
	}
}

#define HAMMER2_DEDUP_FRAG	(HAMMER2_PBUFSIZE / 64)
#define HAMMER2_DEDUP_FRAGRADIX	(HAMMER2_PBUFRADIX - 6)

uint64_t
hammer2_dedup_mask(hammer2_io_t *dio, hammer2_off_t data_off, unsigned int bytes)
{
	int bbeg, bits;
	uint64_t mask;

	bbeg = (int)((data_off & ~HAMMER2_OFF_MASK_RADIX) - dio->pbase) >>
	    HAMMER2_DEDUP_FRAGRADIX;
	bits = (int)((bytes + (HAMMER2_DEDUP_FRAG - 1)) >>
	    HAMMER2_DEDUP_FRAGRADIX);

	if (bbeg + bits == 64)
		mask = (uint64_t)-1;
	else
		mask = ((uint64_t)1 << (bbeg + bits)) - 1;
	mask &= ~(((uint64_t)1 << bbeg) - 1);

	return (mask);
}

/*
 * Set dedup validation bits in a DIO.  We do not need the buffer cache
 * buffer for this.  This must be done concurrent with setting bits in
 * the freemap so as to interlock with bulkfree's clearing of those bits.
 */
void
hammer2_io_dedup_set(hammer2_dev_t *hmp, hammer2_blockref_t *bref)
{
	hammer2_io_t *dio;
	uint64_t mask;
	int lsize;

	hammer2_mtx_ex(hammer2_io_lockp(hmp, bref->data_off));
	dio = hammer2_io_alloc(hmp, bref->data_off, bref->type, 1);
	if (dio == NULL) {	/* XXX Linux: hpanic returns */
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, bref->data_off));
		return;
	}
	KKASSERT(dio);
	hammer2_assert_io_refs(dio); /* dio locked + refs > 0 */
	hammer2_mtx_unlock(hammer2_io_lockp(hmp, bref->data_off));

	if ((int)(bref->data_off & HAMMER2_OFF_MASK_RADIX))
		lsize = 1 << (int)(bref->data_off & HAMMER2_OFF_MASK_RADIX);
	else
		lsize = 0;

	mask = hammer2_dedup_mask(dio, bref->data_off, lsize);
	dio->dedup_valid &= ~mask;
	dio->dedup_alloc |= mask;

	hammer2_mtx_unlock(&dio->lock);
	hammer2_io_putblk(&dio);
}

/*
 * Clear dedup validation bits in a DIO.  This is typically done when
 * a modified chain is destroyed or by the bulkfree code.  No buffer
 * is needed for this operation.  If the DIO no longer exists it is
 * equivalent to the bits not being set.
 */
void
hammer2_io_dedup_delete(hammer2_dev_t *hmp, uint8_t btype,
    hammer2_off_t data_off, unsigned int bytes)
{
	hammer2_io_t *dio;
	uint64_t mask;

	if ((data_off & ~HAMMER2_OFF_MASK_RADIX) == 0)
		return;
	if (btype != HAMMER2_BREF_TYPE_DATA)
		return;

	hammer2_mtx_ex(hammer2_io_lockp(hmp, data_off));
	dio = hammer2_io_alloc(hmp, data_off, btype, 0);
	if (dio) {
		hammer2_assert_io_refs(dio); /* dio locked + refs > 0 */
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, data_off));

		if (data_off < (hammer2_off_t)dio->pbase ||
		    (data_off & ~HAMMER2_OFF_MASK_RADIX) +
		    (hammer2_off_t)bytes >
		    (hammer2_off_t)dio->pbase + dio->psize) {
			hpanic("bad data_off %016llx/%d %016llx",
			    (long long)data_off, bytes, (long long)dio->pbase);
			hammer2_mtx_unlock(&dio->lock); /* XXX Linux: hpanic returns */
			hammer2_io_putblk(&dio);
			return;
		}

		mask = hammer2_dedup_mask(dio, data_off, bytes);
		dio->dedup_alloc &= ~mask;
		dio->dedup_valid &= ~mask;

		hammer2_mtx_unlock(&dio->lock);
		hammer2_io_putblk(&dio);
	} else {
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, data_off));
	}
}

/*
 * Assert that dedup allocation bits in a DIO are not set.  This operation
 * does not require a buffer.  The DIO does not need to exist.
 */
void
hammer2_io_dedup_assert(hammer2_dev_t *hmp, hammer2_off_t data_off,
    unsigned int bytes)
{
#ifdef INVARIANTS	/* XXX Linux: no lookup for an assertion left out */
	hammer2_io_t *dio;

	hammer2_mtx_ex(hammer2_io_lockp(hmp, data_off));
	dio = hammer2_io_alloc(hmp, data_off, HAMMER2_BREF_TYPE_DATA, 0);
	if (dio) {
		hammer2_assert_io_refs(dio); /* dio locked + refs > 0 */
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, data_off));

		KASSERTMSG((dio->dedup_alloc &
		    hammer2_dedup_mask(dio, data_off, bytes)) == 0,
		    "%016llx/%d %016llx/%016llx",
		    (long long)data_off, bytes,
		    (long long)hammer2_dedup_mask(dio, data_off, bytes),
		    (long long)dio->dedup_alloc);

		hammer2_mtx_unlock(&dio->lock);
		hammer2_io_putblk(&dio);
	} else {
		hammer2_mtx_unlock(hammer2_io_lockp(hmp, data_off));
	}
#endif
}
