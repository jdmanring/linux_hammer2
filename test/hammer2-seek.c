// SPDX-License-Identifier: BSD-3-Clause
/* SEEK_DATA and SEEK_HOLE on a HAMMER2 file.
 *
 * The failure this exists to catch is a wrong ANSWER, not a refusal.  A
 * filesystem that registers no ->llseek of its own gets
 * generic_file_llseek(), which treats the whole file as data: SEEK_HOLE
 * then returns i_size for a file that is mostly hole, and a sparse file
 * copied with `cp --sparse=always` or archived with `tar -S` comes out
 * dense and looks correct.
 *
 * So the test builds a file whose holes are known, asks where the data
 * is, and fails if the answer is the one the generic path would give.
 * The file is one logical block of data, one block of hole, one block of
 * data, then a truncate into what would be a fourth block.
 *
 * Every line it prints is prefixed, and the last two are the counts the
 * gate reads:
 *
 *     seek-ok <what>        a check that passed
 *     seek-fail <what>      a check that failed
 *     seek-checks <n>       how many checks ran
 *     seek-failures <n>     how many failed
 *
 * The prefix is what lets the gate do no quoting.  This runs inside a
 * single-quoted ssh command, where a quote ends the string early and
 * hands the rest of the script to this machine instead of the guest, so
 * the guest side prints what it is given and counts nothing itself.
 *
 * The hole is asserted to be real on media before the checks.  A file
 * whose middle block was written as zeroes is not sparse, SEEK_HOLE on
 * it correctly reports no hole, and the run would then be measuring a
 * different file from the one it built.
 */
#define _GNU_SOURCE
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include <linux/fiemap.h>
#include <linux/fs.h>

static int fails;
static int checks;

static void
fail(const char *what, long got, long want)
{
	printf("seek-fail %s: got %ld, want %ld\n", what, got, want);
	fails++;
}

/*
 * Where a SEEK_DATA or SEEK_HOLE leaves the file position.  lseek(2) moves
 * the position to the answer, so a read() after `lseek(fd, 0, SEEK_DATA)`
 * reads the data found, and a failed seek leaves the position alone.  An
 * answer that is right with the position left behind passes every answer
 * check above and still copies the wrong bytes.
 *
 * Before each probe the position is set to SENTINEL, odd and past the end
 * of every file built here, so no answer equals it and a position the seek
 * never moved cannot pass as one it moved to.  After a success the
 * position must equal the answer and, below i_size, one read() must return
 * the byte pread() finds there; after a failure it must still be SENTINEL.
 * One check per probe, printed as "position after <what>".  The read()
 * cannot fail once the position equals the answer, since read() and
 * pread() then ask the same offset; it shows the read path takes the
 * position the seek set, and is not counted as a check of its own.
 */
#define SENTINEL	((1L << 40) + 7)

static int
is_scan(int whence)
{
	return (whence == SEEK_DATA || whence == SEEK_HOLE);
}

static void
position(int fd, const char *what, off_t want)
{
	struct stat st;
	off_t cur = lseek(fd, 0, SEEK_CUR);
	char a, b;

	checks++;
	if (cur != want) {
		printf("seek-fail position after %s: at %ld, want %ld\n", what,
		    (long)cur, (long)want);
		fails++;
		return;
	}
	if (want != SENTINEL && fstat(fd, &st) == 0 && want < st.st_size &&
	    (read(fd, &a, 1) != 1 || pread(fd, &b, 1, want) != 1 || a != b)) {
		printf("seek-fail position after %s: read() at %ld did not "
		    "return the byte there\n", what, (long)want);
		fails++;
		return;
	}
	lseek(fd, want, SEEK_SET);	/* the read() moved it on by one */
	printf("seek-ok   position after %s: %ld\n", what, (long)cur);
}

/* One probe: ask `whence` at `from` and compare with `want`. */
static void
probe(int fd, const char *what, int whence, long from, long want)
{
	off_t got;

	if (is_scan(whence))
		lseek(fd, SENTINEL, SEEK_SET);
	got = lseek(fd, from, whence);
	checks++;
	if (got != (off_t)want)
		fail(what, (long)got, (long)want);
	else
		printf("seek-ok   %s: %ld -> %ld\n", what, from, (long)got);
	if (is_scan(whence) && got >= 0)
		position(fd, what, got);
}

/*
 * A seek that finds nothing is ENXIO, which lseek reports as -1.  The
 * errno is checked as well as the -1: every lseek failure returns -1, so
 * a probe that read only the return took EINVAL for ENXIO, and the
 * negative-offset checks passed on a build that answered EINVAL to all
 * four of generic/448's questions.
 */
static void
probe_enxio(int fd, const char *what, int whence, long from)
{
	off_t got;

	lseek(fd, SENTINEL, SEEK_SET);
	checks++;
	errno = 0;
	got = lseek(fd, from, whence);
	if (got != -1)
		fail(what, (long)got, -1);
	else if (errno != ENXIO) {
		printf("seek-fail %s: -1 with errno %d, want ENXIO (%d)\n",
		    what, errno, ENXIO);
		fails++;
	} else
		printf("seek-ok   %s: %ld -> -1 ENXIO\n", what, from);
	position(fd, what, got == -1 ? SENTINEL : got);
}

/*
 * One probe whose answer may fall anywhere in [lo, hi].  lseek(2) lets a
 * filesystem report a hole as data, so a SEEK_HOLE may land late and a
 * SEEK_DATA early, but never may data be reported as a hole: the bounds
 * are what that one-sided contract allows.
 */
static void
probe_range(int fd, const char *what, int whence, long from, long lo,
    long hi)
{
	off_t got;

	lseek(fd, SENTINEL, SEEK_SET);
	got = lseek(fd, from, whence);
	checks++;
	if (got < (off_t)lo || got > (off_t)hi) {
		printf("seek-fail %s: got %ld, want %ld..%ld\n", what,
		    (long)got, lo, hi);
		fails++;
	} else
		printf("seek-ok   %s: %ld -> %ld\n", what, from, (long)got);
	if (got >= 0)
		position(fd, what, got);
}

/* block 0: data, block 1: hole, block 2: data, then a truncate past it */
static int
build(const char *path, const char *buf, long bsize, long nbytes)
{
	int fd;

	if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0) {
		perror(path);
		return (-1);
	}
	if (pwrite(fd, buf, bsize, 0) != bsize ||
	    pwrite(fd, buf, bsize, 2 * bsize) != bsize) {
		fprintf(stderr, "seek-setup pwrite failed\n");
		close(fd);
		return (-1);
	}
	if (ftruncate(fd, nbytes) != 0) {
		fprintf(stderr, "seek-setup ftruncate failed\n");
		close(fd);
		return (-1);
	}
	return (fd);
}

/*
 * The same file, asked before anything has synced it.  Upstream disabled
 * FIOSEEKHOLE in 0d0182bdb4 because its blockref tree lags the file's
 * buffers after a write, and the answer from the tree alone reports
 * written data as a hole.  A copy that trusts that answer writes zeroes
 * where the data was.  The phase above cannot see this: its fsync() has
 * already put every block in the tree.
 *
 * The probes run microseconds after the writes, inside the writeback
 * interval, so the data is dirty in the page cache when they ask.  A pass
 * that came from writeback winning that race would look identical; it is
 * not likely at this distance, and the control is the same run on tmpfs
 * and btrfs, which must pass.
 */
static void
unsynced(const char *path, const char *buf, long bsize, long nbytes)
{
	int fd = build(path, buf, bsize, nbytes);

	if (fd < 0) {
		checks++;
		fails++;
		printf("seek-fail unsynced: the file could not be built\n");
		return;
	}
	probe(fd, "unsynced SEEK_DATA at 0", SEEK_DATA, 0, 0);
	probe(fd, "unsynced SEEK_DATA in data", SEEK_DATA, 2 * bsize + 10,
	    2 * bsize + 10);
	probe_range(fd, "unsynced SEEK_DATA in hole", SEEK_DATA, bsize + 100,
	    bsize + 100, 2 * bsize);
	probe_range(fd, "unsynced SEEK_HOLE at 0", SEEK_HOLE, 0, bsize, nbytes);
	probe_range(fd, "unsynced SEEK_HOLE in data", SEEK_HOLE,
	    2 * bsize + 10, 3 * bsize, nbytes);
	close(fd);
	unlink(path);
}

/*
 * The same file written back and not flushed, the state 0d0182bdb4's
 * message names: "certain portions of the hammer2 btree may not yet be
 * synchronized even when the file buffers are synced".  sync_file_range()
 * waiting before and after leaves no page dirty or under writeback, so
 * the page cache's tags answer nothing, while the blocks the strategy
 * writes made are chains in memory that no flush has put under the
 * inode's blockrefs on media; fsync() would flush them, which is why the
 * phase below cannot see this either.  The walk merges a parent's live
 * children (hammer2_chain_scan()).  A flush between the write-back and
 * these questions would make them the after-fsync shape, which passes;
 * the syncer runs every 30 s or past half the dirty-chain or dirty-inode
 * limit.  The run's own reading that no flush came first is the last
 * question, asked with seek_media_only set: every block of this file is a
 * data chain no flush has cleared, so the walk then finds no data, and a
 * flush before it, and so before the five, leaves a block to find.
 */
#define H2_SUPER_MAGIC	0x48414d32	/* HAMMER2_SUPER_MAGIC */
#define MEDIA_ONLY	"/sys/module/hammer2/parameters/seek_media_only"
#define DEPTH_MAX	"/sys/module/hammer2/parameters/seek_depth_max"

/*
 * Writes seek_media_only: 0 when written, 1 where no HAMMER2_LOCKDEBUG
 * module answers for the file (another filesystem, or a module without
 * seek_depth_max, which the same option adds), -1 when such a module's
 * parameter could not be written.
 */
static int
media_only(const char *path, const char *v)
{
	struct statfs sfs;
	int fd, ok;

	if (statfs(path, &sfs) != 0 || sfs.f_type != H2_SUPER_MAGIC ||
	    access(DEPTH_MAX, F_OK) != 0)
		return (1);
	if ((fd = open(MEDIA_ONLY, O_WRONLY)) < 0)
		return (-1);
	ok = write(fd, v, 1) == 1;
	close(fd);
	return (ok ? 0 : -1);
}

/* 1 when the parameter is set and the caller may ask */
static int
media_on(const char *path, const char *name)
{
	int rc = media_only(path, "1");

	if (rc == 1)
		printf("seek-note %s: no HAMMER2_LOCKDEBUG module answers for "
		    "this file, so no media-only reading\n", name);
	else if (rc != 0) {
		checks++;
		fails++;
		printf("seek-fail %s: seek_media_only could not be set\n",
		    name);
	}
	return (rc == 0);
}

static void
media_off(const char *path, const char *name)
{
	if (media_only(path, "0") != 0) {
		checks++;
		fails++;
		printf("seek-fail %s: seek_media_only could not be cleared, so "
		    "no answer after this one can be trusted\n", name);
	}
}

static void
written_back(const char *path, const char *buf, long bsize, long nbytes)
{
	int fd = build(path, buf, bsize, nbytes), e;
	off_t d;

	if (fd < 0 || sync_file_range(fd, 0, 0,
	    SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE |
	    SYNC_FILE_RANGE_WAIT_AFTER) != 0) {
		checks++;
		fails++;
		printf("seek-fail written back: the file could not be built "
		    "or written back\n");
		if (fd >= 0)
			close(fd);
		return;
	}
	probe(fd, "written back SEEK_DATA at 0", SEEK_DATA, 0, 0);
	probe(fd, "written back SEEK_DATA in data", SEEK_DATA,
	    2 * bsize + 10, 2 * bsize + 10);
	probe_range(fd, "written back SEEK_DATA in hole", SEEK_DATA,
	    bsize + 100, bsize + 100, 2 * bsize);
	probe_range(fd, "written back SEEK_HOLE at 0", SEEK_HOLE, 0, bsize,
	    nbytes);
	probe_range(fd, "written back SEEK_HOLE in data", SEEK_HOLE,
	    2 * bsize + 10, 3 * bsize, nbytes);
	if (media_on(path, "written back")) {
		d = lseek(fd, 0, SEEK_DATA);
		e = errno;
		media_off(path, "written back");
		checks++;
		if (d != -1 || e != ENXIO) {
			fails++;
			printf("seek-fail written back: with seek_media_only "
			    "SEEK_DATA at 0 answered %lld, want ENXIO, so a "
			    "flush came before the questions\n", (long long)d);
		} else
			printf("seek-ok   written back: with seek_media_only no "
			    "data, so no flush came before the questions\n");
	}
	close(fd);
	unlink(path);
}

/*
 * The written-back window over more shapes than written_back() takes.
 * Each shape gives, per block, how many bytes from the block's start are
 * written (0 a hole, bsize the whole block), and the answers lseek(2) may
 * give follow from that: SEEK_DATA exactly, since every write starts at
 * a block's start, and SEEK_HOLE at one of two ends, the end of the bytes
 * written, where a filesystem ending data at its page ends it, or the end
 * of the run of data blocks, where HAMMER2 ends it at its block's.
 *
 * In the window, after sync_file_range() as in written_back(): every
 * answer must fall in its range, FIEMAP must cover exactly the data
 * blocks where the filesystem has it, and, on a HAMMER2_LOCKDEBUG module,
 * the same questions asked with seek_media_only set must answer the
 * layout the last flush left, with at least one answer changed.  The
 * parameter reads the parents' blockref arrays without any data chain a
 * flush has not cleared; a delete takes its blockref out of the array at
 * once, so a block punched since the flush reads as a hole there too.
 * That is the run's own reading that it asked inside the window: a flush
 * cannot be taken back, so a flush before the second asking leaves the
 * live layout, and one before the first leaves it too.  The shapes are
 * the ones the five probes above do not take: a block that does not
 * compress, a file of more blocks than an inode holds blockrefs for, so
 * they move to an indirect block made in memory, a flushed file whose
 * hole is filled and whose block is punched, and a page written into a
 * hole.  That page takes a whole-block folio, so the writeback writes the
 * block whole; a folio smaller than its block, which
 * hammer2_strategy_fill() completes, is not driven here.
 */
#define WIN_MAX		8

struct win_shape {
	const char *name;
	int nblk;
	long before[WIN_MAX];	/* written and flushed first, or all 0 */
	long after[WIN_MAX];	/* the layout asked in the window */
	int punch;		/* the block punched after the flush, or -1 */
};

static void
win_fill(int fd, int blk, long n, long bsize, unsigned int seed)
{
	unsigned char *b = malloc(bsize);
	unsigned int x = seed * 2654435761u + 1;
	long i;

	if (b == NULL)
		return;
	for (i = 0; i < n; i++) {	/* xorshift: no compression, no dedup */
		x ^= x << 13;
		x ^= x >> 17;
		x ^= x << 5;
		b[i] = (unsigned char)x;
	}
	if (pwrite(fd, b, n, (off_t)blk * bsize) != n)
		printf("seek-note %d: a pwrite of %ld was short\n", blk, n);
	free(b);
}

/* the answers at 10 bytes into each block, SEEK_DATA then SEEK_HOLE */
static void
win_ask(int fd, int nblk, long bsize, long *got)
{
	int i;

	for (i = 0; i < nblk; i++) {
		got[2 * i] = lseek(fd, i * bsize + 10, SEEK_DATA);
		got[2 * i + 1] = lseek(fd, i * bsize + 10, SEEK_HOLE);
	}
}

static int
win_bad(const struct win_shape *s, long bsize, const long *got)
{
	long size = s->nblk * bsize, lo, hi;
	int i, j, bad = 0;

	for (i = 0; i < s->nblk; i++) {
		/* SEEK_DATA: here if written past the probe, else the next */
		for (j = i; j < s->nblk && s->after[j] <= (j == i ? 10 : 0); j++)
			;
		lo = j == i ? i * bsize + 10 : j < s->nblk ? j * bsize : -1;
		if (got[2 * i] != lo) {
			printf("seek-fail %s: SEEK_DATA at block %d: got %ld, "
			    "want %ld\n", s->name, i, got[2 * i], lo);
			bad++;
		}
		/* SEEK_HOLE: the written bytes' end or the run's end */
		if (s->after[i] <= 10) {
			lo = hi = i * bsize + 10;
		} else {
			for (j = i; j < s->nblk && s->after[j] == bsize; j++)
				;
			lo = j < s->nblk ? j * bsize + s->after[j] : size;
			if (j < s->nblk && s->after[j] == 0)
				lo = j * bsize;
			for (j = i; j < s->nblk && s->after[j] > 0; j++)
				;
			hi = j * bsize;
			if (lo > size)
				lo = size;
		}
		if (got[2 * i + 1] != lo && got[2 * i + 1] != hi) {
			printf("seek-fail %s: SEEK_HOLE at block %d: got %ld, "
			    "want %ld or %ld\n", s->name, i, got[2 * i + 1], lo,
			    hi);
			bad++;
		}
	}
	return (bad);
}

/* blocks FIEMAP covers, as a mask; -1 where the filesystem has none */
static long
win_map(int fd, long bsize, int nblk)
{
	union {
		struct fiemap fm;
		char b[sizeof(struct fiemap) +
		    WIN_MAX * 2 * sizeof(struct fiemap_extent)];
	} m;
	long mask = 0, b;
	unsigned int i;

	memset(&m, 0, sizeof(m));
	m.fm.fm_length = (unsigned long long)nblk * bsize;
	m.fm.fm_extent_count = WIN_MAX * 2;
	if (ioctl(fd, FS_IOC_FIEMAP, &m.fm) != 0)
		return (-1);
	for (i = 0; i < m.fm.fm_mapped_extents; i++)
		for (b = m.fm.fm_extents[i].fe_logical / bsize;
		    b * bsize < (long)(m.fm.fm_extents[i].fe_logical +
		    m.fm.fm_extents[i].fe_length) && b < nblk; b++)
			mask |= 1L << b;
	return (mask);
}

static void
window_shapes(const char *path, long bsize)
{
	long P = 4096;
	struct win_shape shapes[] = {
		{ "window, uncompressible", 5,
		    { 0 }, { bsize, 0, bsize, 0, bsize }, -1 },
		{ "window, indirect", 8, { 0 },
		    { bsize, bsize, 0, bsize, bsize, bsize, 0, bsize }, -1 },
		{ "window, filled and punched", 5,
		    { bsize, 0, bsize, 0, bsize },
		    { bsize, bsize, 0, 0, bsize }, 2 },
		{ "window, a page into a hole", 3,
		    { bsize, 0, bsize }, { bsize, P, bsize }, -1 },
	};
	long got[2 * WIN_MAX], ctl[2 * WIN_MAX], want, map;
	struct win_shape mo;
	char mname[64];
	unsigned int n;
	int fd, i, d;

	for (n = 0; n < sizeof(shapes) / sizeof(shapes[0]); n++) {
		struct win_shape *s = &shapes[n];

		checks++;
		if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0 ||
		    ftruncate(fd, s->nblk * bsize) != 0) {
			fails++;
			printf("seek-fail %s: the file could not be built\n",
			    s->name);
			if (fd >= 0)
				close(fd);
			continue;
		}
		for (i = 0; i < s->nblk; i++)
			if (s->before[i])
				win_fill(fd, i, s->before[i], bsize, n * 16 + i);
		if (s->before[0] && fsync(fd) != 0)
			printf("seek-note %s: fsync failed\n", s->name);
		for (i = 0; i < s->nblk; i++)
			if (s->after[i] && s->after[i] != s->before[i])
				win_fill(fd, i, s->after[i], bsize,
				    n * 16 + i + 8);
		if (s->punch >= 0 && fallocate(fd, FALLOC_FL_PUNCH_HOLE |
		    FALLOC_FL_KEEP_SIZE, s->punch * bsize, bsize) != 0)
			printf("seek-note %s: the punch failed: %s\n", s->name,
			    strerror(errno));
		if (sync_file_range(fd, 0, 0, SYNC_FILE_RANGE_WAIT_BEFORE |
		    SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER) != 0) {
			fails++;
			printf("seek-fail %s: the file could not be written "
			    "back\n", s->name);
			close(fd);
			continue;
		}
		win_ask(fd, s->nblk, bsize, got);
		if (win_bad(s, bsize, got))
			fails++;
		else
			printf("seek-ok   %s: %d answers in the window\n",
			    s->name, 2 * s->nblk);

		for (want = 0, i = 0; i < s->nblk; i++)
			if (s->after[i])
				want |= 1L << i;
		if ((map = win_map(fd, bsize, s->nblk)) >= 0) {
			checks++;
			if (map != want) {
				fails++;
				printf("seek-fail %s: FIEMAP covers %#lx, want "
				    "%#lx\n", s->name, map, want);
			} else
				printf("seek-ok   %s: FIEMAP covers %#lx\n",
				    s->name, map);
		}

		if (media_on(path, s->name)) {
			win_ask(fd, s->nblk, bsize, ctl);
			media_off(path, s->name);
			/*
			 * What the last flush left, less a block written or
			 * punched since.  Holds while no shape moves a flushed
			 * block's chain under a new parent before the window:
			 * the moved chain would be unflushed and read a hole.
			 */
			mo = *s;
			snprintf(mname, sizeof(mname), "%s, media only",
			    s->name);
			mo.name = mname;
			for (i = 0; i < s->nblk; i++)
				mo.after[i] = s->before[0] &&
				    s->before[i] == s->after[i] ? s->after[i] : 0;
			for (d = 0, i = 0; i < 2 * s->nblk; i++)
				d += ctl[i] != got[i];
			checks++;
			if (win_bad(&mo, bsize, ctl) || d == 0) {
				fails++;
				printf("seek-fail %s: seek_media_only did not "
				    "answer the layout the last flush left (%d "
				    "of %d answers changed), so a flush came "
				    "between\n", s->name, d, 2 * s->nblk);
			} else
				printf("seek-ok   %s: seek_media_only answered "
				    "the layout the last flush left, %d of %d "
				    "answers changed\n", s->name, d,
				    2 * s->nblk);
		}
		close(fd);
		unlink(path);
	}
}

/*
 * One byte at `off` in a file three blocks long, synced or not.  The
 * offsets that matter are either side of a block boundary and on it,
 * since the scan asks by block and rounds.  The bounds hold on any block
 * size: the data must be found no later than the byte, and the hole
 * after it no earlier than the byte after it.  Not the end of HAMMER2's
 * 64 KiB block: tmpfs and btrfs end the data at their own 4 KiB, which
 * lseek(2) allows, and a bound taken from this driver's granularity is
 * the mistake this exerciser's first version made.
 */
static void
one_byte(const char *path, long off, int synced, long bsize)
{
	long size = 3 * bsize;
	char what[96];
	int fd;

	if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0 ||
	    ftruncate(fd, size) != 0 || pwrite(fd, "B", 1, off) != 1) {
		checks++;
		fails++;
		printf("seek-fail byte at %ld: the file could not be built\n",
		    off);
		if (fd >= 0)
			close(fd);
		return;
	}
	if (synced)
		fsync(fd);
	snprintf(what, sizeof(what), "%s byte at %ld, SEEK_DATA at 0",
	    synced ? "synced" : "unsynced", off);
	probe_range(fd, what, SEEK_DATA, 0, 0, off);
	snprintf(what, sizeof(what), "%s byte at %ld, SEEK_HOLE at it",
	    synced ? "synced" : "unsynced", off);
	probe_range(fd, what, SEEK_HOLE, off, off + 1, size);
	close(fd);
	unlink(path);
}

/*
 * A write through a shared mapping and no msync(): the folio is dirtied
 * at the fault, and the tree knows nothing of it until writeback.
 */
/*
 * A file small enough to live in the inode.  HAMMER2 stores up to
 * HAMMER2_EMBEDDED_BYTES (512) of a file's data in the inode's own
 * metadata, with HAMMER2_OPFLAG_DIRECTDATA set and no blockref tree at
 * all, so a scan of the tree finds nothing and has no answer to give.
 * The file is still all data from 0 to i_size, so the contract is that
 * SEEK_DATA answers the offset asked and SEEK_HOLE answers i_size.
 *
 * This is the case a copier trips over: `cp` asks SEEK_HOLE at 0, and an
 * answer of 0 says the whole file is a hole, so it writes a file of the
 * right length filled with zeros and reports success.
 */
static void
embedded(const char *path, long bsize)
{
	char what[128];
	long sizes[] = { 1, 512 };
	int i;
	int fd;

	(void)bsize;
	for (i = 0; i < 2; i++) {
		long n = sizes[i];

		/* Written small on purpose: build() writes whole blocks. */
		if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0) {
			perror(path);
			continue;
		}
		if (write(fd, "E", 1) != 1) {
			fprintf(stderr, "seek-setup small write failed\n");
			close(fd);
			continue;
		}
		if (ftruncate(fd, n) != 0) {
			fprintf(stderr, "seek-setup small truncate failed\n");
			close(fd);
			continue;
		}
		fsync(fd);
		close(fd);
		if ((fd = open(path, O_RDONLY)) < 0)
			continue;
		snprintf(what, sizeof(what), "%ld-byte file in the inode, "
		    "SEEK_DATA at 0", n);
		probe(fd, what, SEEK_DATA, 0, 0);
		snprintf(what, sizeof(what), "%ld-byte file in the inode, "
		    "SEEK_HOLE at 0", n);
		probe(fd, what, SEEK_HOLE, 0, n);
		snprintf(what, sizeof(what), "%ld-byte file in the inode, "
		    "SEEK_DATA at the last byte", n);
		probe(fd, what, SEEK_DATA, n - 1, n - 1);
		snprintf(what, sizeof(what), "%ld-byte file in the inode, "
		    "SEEK_HOLE at the last byte", n);
		probe(fd, what, SEEK_HOLE, n - 1, n);
		close(fd);
		unlink(path);
	}
}

/*
 * A writer and a seeker on the same file at once.  The writer fills the
 * file's blocks one at a time in increasing order, unsynced, and after
 * each one publishes how many it has finished through a shared counter.
 * The seeker reads the counter, then asks SEEK_HOLE from 0: every block
 * below the counter it read was complete before the question was asked,
 * so the hole may not start inside them.  It may start anywhere at or
 * past them, since the writer is still going.  SEEK_DATA from 0 has to
 * answer 0 once the first block is done.
 *
 * This is the window the seek's page cache read closes, with writeback
 * racing new dirty folios rather than settled ones: a seek that read the
 * tree, then tags a writeback had meanwhile cleared, could report a
 * finished block as a hole.  The order of those two reads is controlled
 * by seekprobe wbrace in script/seek-matrix.sh.
 *
 * The count of questions asked is printed and asserted, since a seeker
 * that never overlapped the writer would pass without testing anything.
 */
#define RACE_BLOCKS	64

static void
concurrent(const char *path, long bsize)
{
	volatile long *done, *seen;
	char *buf;
	pid_t pid;
	long asked = 0, bad = 0, i;
	int fd, st;

	checks++;
	done = mmap(NULL, 2 * sizeof(*done), PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	seen = done + 1;
	buf = malloc(bsize);
	if (done == MAP_FAILED || buf == NULL ||
	    (fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0 ||
	    ftruncate(fd, RACE_BLOCKS * bsize) != 0) {
		printf("seek-fail concurrent: the file could not be built\n");
		fails++;
		free(buf);
		return;
	}
	*done = 0;
	*seen = 0;
	memset(buf, 'C', bsize);
	pid = fork();
	if (pid == 0) {
		for (i = 0; i < RACE_BLOCKS; i++) {
			int w;

			if (pwrite(fd, buf, bsize, i * bsize) != bsize)
				_exit(1);
			__atomic_store_n(done, i + 1, __ATOMIC_RELEASE);
			/*
			 * Paced by the seeker, so the overlap does not depend
			 * on machine speed: unpaced, tmpfs finished all 64
			 * blocks before the seeker asked twice, and a fixed
			 * 2 ms pause let a KASAN kernel's slower seek fall
			 * to 35 questions.  The writer waits until a question
			 * has been asked about the block it just finished,
			 * then pauses so the next write lands mid-scan.  The
			 * wait is bounded at 2 s, since the seeker stops
			 * asking once the last block is published.
			 */
			for (w = 0; w < 20000 && __atomic_load_n(seen,
			    __ATOMIC_ACQUIRE) < i + 1; w++)
				usleep(100);
			usleep(2000);
		}
		_exit(0);
	}
	while (__atomic_load_n(done, __ATOMIC_ACQUIRE) < RACE_BLOCKS) {
		long n = __atomic_load_n(done, __ATOMIC_ACQUIRE);
		off_t h, d;

		if (n == 0)
			continue;
		asked++;
		h = lseek(fd, 0, SEEK_HOLE);
		d = lseek(fd, 0, SEEK_DATA);
		__atomic_store_n(seen, n, __ATOMIC_RELEASE);
		if (h < n * bsize || d != 0) {
			if (bad++ == 0)
				printf("seek-fail concurrent: with %ld block(s) "
				    "done, SEEK_HOLE at 0 said %ld and SEEK_DATA "
				    "%ld\n", n, (long)h, (long)d);
		}
	}
	waitpid(pid, &st, 0);
	close(fd);
	unlink(path);
	free(buf);
	munmap((void *)done, 2 * sizeof(*done));
	if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
		printf("seek-fail concurrent: the writer failed\n");
		fails++;
	} else if (asked < RACE_BLOCKS) {
		printf("seek-fail concurrent: only %ld question(s) overlapped "
		    "the writer, so the race was not run\n", asked);
		fails++;
	} else if (bad) {
		printf("seek-fail concurrent: %ld of %ld answers called a "
		    "finished block a hole\n", bad, asked);
		fails++;
	} else
		printf("seek-ok   concurrent: %ld answers during %d block "
		    "writes, none calling a finished block a hole\n", asked,
		    RACE_BLOCKS);
}

static void
mapped(const char *path, long bsize)
{
	long size = 3 * bsize, off = 2 * bsize + 5;
	char *p;
	int fd;

	checks++;
	if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0 ||
	    ftruncate(fd, size) != 0 ||
	    (p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd,
	    0)) == MAP_FAILED) {
		fails++;
		printf("seek-fail mapped: the mapping could not be built\n");
		if (fd >= 0)
			close(fd);
		return;
	}
	checks--;
	p[off] = 'M';
	probe_range(fd, "mapped, SEEK_DATA at 0", SEEK_DATA, 0, 0, off);
	probe_range(fd, "mapped, SEEK_HOLE at the byte", SEEK_HOLE, off,
	    off + 1, size);
	munmap(p, size);
	close(fd);
	unlink(path);
}

/*
 * Shrunk into the first block and grown back: the data ends at the cut,
 * and nothing after it is data, synced or not.
 */
static void
regrow(const char *path, const char *buf, int synced, long bsize)
{
	long size = 3 * bsize, cut = bsize / 2;
	char what[96];
	int fd;

	if ((fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644)) < 0 ||
	    pwrite(fd, buf, bsize, 0) != bsize || fsync(fd) != 0 ||
	    ftruncate(fd, cut) != 0 || ftruncate(fd, size) != 0) {
		checks++;
		fails++;
		printf("seek-fail regrow: the file could not be built\n");
		if (fd >= 0)
			close(fd);
		return;
	}
	if (synced)
		fsync(fd);
	snprintf(what, sizeof(what), "%s regrown, SEEK_HOLE at 0",
	    synced ? "synced" : "unsynced");
	probe_range(fd, what, SEEK_HOLE, 0, cut, size);
	snprintf(what, sizeof(what), "%s regrown, SEEK_DATA at 0",
	    synced ? "synced" : "unsynced");
	probe(fd, what, SEEK_DATA, 0, 0);
	close(fd);
	unlink(path);
}

/*
 * Run `hammer2 setcomp <algo> <dir>`.  0 when the command ran and exited
 * 0, which on this driver means the inode ioctl took the setting.
 */
static int
setcomp(const char *algo, const char *dir)
{
	int st;
	pid_t pid = fork();

	if (pid == 0) {
		int nul = open("/dev/null", O_WRONLY);

		if (nul >= 0) {
			dup2(nul, 1);
			dup2(nul, 2);
		}
		execlp("hammer2", "hammer2", "setcomp", algo, dir, (char *)NULL);
		_exit(127);
	}
	if (pid < 0 || waitpid(pid, &st, 0) != pid)
		return (-1);
	return (WIFEXITED(st) ? WEXITSTATUS(st) : -1);
}

/*
 * The block count of the three-block test file, written under the calling
 * directory's compression and synced, so the two sides below compare.
 * -1 on failure.
 */
static long
written_blocks(const char *t, const char *buf, long bsize, long nbytes)
{
	struct stat st;
	int fd = build(t, buf, bsize, nbytes);

	if (fd < 0)
		return (-1);
	if (fsync(fd) != 0 || fstat(fd, &st) != 0) {
		close(fd);
		unlink(t);
		return (-1);
	}
	close(fd);
	unlink(t);
	return ((long)st.st_blocks);
}

/*
 * The unsynced questions again, under compression.  A compressed block is
 * written by a different path, hammer2_compress_and_write(), so the seek's
 * writeback has to reach that path too before the scan.  The file is the
 * same as everywhere else here, and its contents compress to almost
 * nothing.
 *
 * Compression is set per directory with `hammer2 setcomp` and inherited by
 * the files made in it.  The volume's default is LZ4, so the comparison
 * side is set to none explicitly rather than assumed.  That compression
 * actually happened is asserted, not trusted: the file written under zlib
 * has to occupy fewer blocks of 512 than the same file under none, and the
 * file under none has to hold both its data blocks.  Without that, a
 * setcomp that silently did nothing would pass every seek check below on
 * uncompressed data and report it as compressed.
 *
 * Only on HAMMER2, whose statfs type is HAMMER2_SUPER_MAGIC: the control
 * filesystems have no setcomp, and the phase prints that it was skipped.
 */

static void
compressed(const char *path, const char *buf, long bsize, long nbytes)
{
	char dd[4096], dn[4096 + 16], dz[4096 + 16], tn[4096 + 32],
	    tz[4096 + 32];
	struct statfs sfs;
	long bn, bz;
	char *slash;

	snprintf(dd, sizeof(dd), "%s", path);
	if ((slash = strrchr(dd, '/')) != NULL)
		*slash = 0;
	else
		snprintf(dd, sizeof(dd), ".");
	if (statfs(dd, &sfs) != 0 || sfs.f_type != H2_SUPER_MAGIC) {
		printf("seek-skip compression: not a HAMMER2 mount\n");
		return;
	}
	snprintf(dn, sizeof(dn), "%s/.h2seek-none", dd);
	snprintf(dz, sizeof(dz), "%s/.h2seek-zlib", dd);
	snprintf(tn, sizeof(tn), "%s/f", dn);
	snprintf(tz, sizeof(tz), "%s/f", dz);

	checks++;
	if ((mkdir(dn, 0755) != 0 && errno != EEXIST) ||
	    (mkdir(dz, 0755) != 0 && errno != EEXIST) ||
	    setcomp("none", dn) != 0 || setcomp("zlib:9", dz) != 0) {
		fails++;
		printf("seek-fail compression: setcomp did not take\n");
		goto out;
	}
	bn = written_blocks(tn, buf, bsize, nbytes);
	bz = written_blocks(tz, buf, bsize, nbytes);
	if (bn < 2 * bsize / 512 || bz < 0 || bz >= bn) {
		fails++;
		printf("seek-fail compression: %ld blocks of 512 under none "
		    "against %ld under zlib, so nothing was compressed\n",
		    bn, bz);
		goto out;
	}
	printf("seek-ok   compression: %ld blocks of 512 under none against "
	    "%ld under zlib\n", bn, bz);

	unsynced(tz, buf, bsize, nbytes);
out:
	unlink(tn);
	unlink(tz);
	rmdir(dn);
	rmdir(dz);
}

/*
 * Two descriptors on one file.  The position is per open file, so seeks
 * on one leave the other where it was, and each seek on the first leaves
 * it at its own answer, not the one before.  No answer in the sequence is
 * 0, where a fresh descriptor already stands, so a seek that never moves
 * the position cannot pass one of these.
 */
static void
descriptors(const char *path, const char *buf, long bsize, long nbytes)
{
	struct { int whence; long from, want; const char *what; } seq[] = {
		{ SEEK_HOLE, 0, bsize, "two fds, SEEK_HOLE at 0" },
		{ SEEK_DATA, bsize + 100, 2 * bsize, "two fds, SEEK_DATA in hole" },
		{ SEEK_HOLE, 2 * bsize + 10, 3 * bsize, "two fds, SEEK_HOLE in data" },
		{ SEEK_HOLE, bsize + 100, bsize + 100, "two fds, SEEK_HOLE in hole" },
	};
	int fd = build(path, buf, bsize, nbytes), fd2, i;

	if (fd < 0 || fsync(fd) != 0 || (fd2 = open(path, O_RDONLY)) < 0) {
		checks++;
		fails++;
		printf("seek-fail two fds: the file could not be built\n");
		if (fd >= 0)
			close(fd);
		unlink(path);
		return;
	}
	lseek(fd2, SENTINEL, SEEK_SET);
	for (i = 0; i < 4; i++) {
		off_t got = lseek(fd, seq[i].from, seq[i].whence);

		if (got != (off_t)seq[i].want) {
			checks++;
			fail(seq[i].what, (long)got, seq[i].want);
		} else
			position(fd, seq[i].what, got);
	}
	position(fd2, "two fds, seeks on the other descriptor", SENTINEL);
	/*
	 * Its own start: a failure above leaves fd wherever that seek left it,
	 * and this check would then fail for the seek before it.
	 */
	lseek(fd, bsize + 100, SEEK_SET);
	lseek(fd2, 0, SEEK_DATA);
	position(fd, "two fds, a seek on the other descriptor", bsize + 100);
	close(fd2);
	close(fd);
	unlink(path);
}

/*
 * Whether `fd`'s hole is real on media: a twin of the file with the hole's
 * block written must hold more.  A block count against the file's size
 * cannot say, since HAMMER2 compresses by default and a file of 'A' then
 * holds far less than its size whether the hole is there or not.  The twin
 * shares the original's layout and fill, so its count differs only by the
 * block, and is removed before this returns.  Returns 1 when the hole is
 * real, printing both counts.
 */
static int
hole_on_media(int fd, const char *path, const char *buf, long bsize,
    long nblocks, long hole, long size)
{
	char tpath[4096 + 8];
	struct stat st, tw;
	long i;
	int tfd, ok;

	snprintf(tpath, sizeof(tpath), "%s.twin", path);
	tfd = open(tpath, O_CREAT | O_TRUNC | O_RDWR, 0644);
	for (i = 0; tfd >= 0 && i < nblocks; i++)
		if (pwrite(tfd, buf, bsize, i * bsize) != bsize)
			break;
	ok = tfd >= 0 && i == nblocks && ftruncate(tfd, size) == 0 &&
	    fsync(tfd) == 0 && fstat(tfd, &tw) == 0 && fstat(fd, &st) == 0 &&
	    tw.st_blocks > st.st_blocks;
	printf("seek-%s block %ld %s a hole on media: %ld blocks of 512 against "
	    "%ld with it written\n", ok ? "ok  " : "fail", hole,
	    ok ? "is" : "is not", tfd >= 0 ? (long)st.st_blocks : -1L,
	    tfd >= 0 ? (long)tw.st_blocks : -1L);
	if (tfd >= 0)
		close(tfd);
	unlink(tpath);
	return (ok);
}

/*
 * A hole past many data blocks.  SEEK_HOLE collects one chain per block
 * from a scan that feeds HAMMER2_XOPFIFO (16) chains at a time, so a hole
 * after 40 data blocks is found only after the FIFO has drained and
 * refilled twice; the base file's data runs of one block never refill it.
 * Blocks 0 to 39 data, 40 a hole, 41 data, synced.
 */
#define DEEP_BLOCKS	40

static void
deep(const char *path, const char *buf, long bsize)
{
	long i, size = (DEEP_BLOCKS + 2) * bsize;
	int fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);

	for (i = 0; fd >= 0 && i < DEEP_BLOCKS + 2; i++)
		if (i != DEEP_BLOCKS && pwrite(fd, buf, bsize, i * bsize) != bsize)
			break;
	checks++;
	if (fd < 0 || i != DEEP_BLOCKS + 2 || fsync(fd) != 0 ||
	    !hole_on_media(fd, path, buf, bsize, DEEP_BLOCKS + 2, DEEP_BLOCKS,
	    size)) {
		printf("seek-fail deep: the file could not be built with its "
		    "hole\n");
		fails++;
		if (fd >= 0)
			close(fd);
		unlink(path);
		return;
	}
	probe(fd, "deep, SEEK_HOLE at 0", SEEK_HOLE, 0, DEEP_BLOCKS * bsize);
	probe(fd, "deep, SEEK_HOLE in block 20", SEEK_HOLE, 20 * bsize + 1,
	    DEEP_BLOCKS * bsize);
	probe(fd, "deep, SEEK_DATA in the hole", SEEK_DATA,
	    DEEP_BLOCKS * bsize + 1, (DEEP_BLOCKS + 1) * bsize);
	probe(fd, "deep, SEEK_HOLE in the last block", SEEK_HOLE,
	    (DEEP_BLOCKS + 1) * bsize, size);
	close(fd);
	unlink(path);
}

/*
 * A file with data never reads 0 blocks: GNU tar with --sparse, asked for a
 * file of 512 bytes or more and 0 blocks, stores one hole and reads nothing.
 * Asked with the data dirty, after its writeback and ahead of any flush of
 * the inode (sync_file_range() writes the pages and nothing else), and after
 * an fsync, of a file kept in its inode, one just past that, and blocks.
 */
static void
counted(const char *path, const char *buf, long bsize)
{
	static const char *const when[] = { "dirty", "written back", "synced" };
	const long sizes[] = { 512, 513, 4096, bsize, 16 * bsize };
	char what[64];
	struct stat st;
	size_t s;
	long off;
	int fd, w, rc;

	for (s = 0; s < sizeof(sizes) / sizeof(sizes[0]); s++) {
		fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);
		for (off = 0, rc = fd < 0; !rc && off < sizes[s]; off += bsize)
			rc = pwrite(fd, buf, sizes[s] < bsize ? sizes[s] : bsize,
			    off) <= 0;
		for (w = 0; w < 3; w++) {
			if (!rc && w == 1)
				rc = sync_file_range(fd, 0, 0,
				    SYNC_FILE_RANGE_WAIT_BEFORE |
				    SYNC_FILE_RANGE_WRITE |
				    SYNC_FILE_RANGE_WAIT_AFTER);
			else if (!rc && w == 2)
				rc = fsync(fd);
			snprintf(what, sizeof(what), "blocks of %ld bytes %s",
			    sizes[s], when[w]);
			checks++;
			if (rc || fstat(fd, &st) != 0)
				fail(what, -1, 1);
			else if (st.st_blocks == 0)
				fail(what, 0, 1);
			else
				printf("seek-ok %s: %ld\n", what,
				    (long)st.st_blocks);
		}
		if (fd >= 0)
			close(fd);
		unlink(path);
	}
}

int
main(int argc, char **argv)
{
	const char *path = argc > 1 ? argv[1] : "seek-test";
	long bsize = 65536;			/* HAMMER2_PBUFSIZE */
	long nbytes = 3 * bsize + bsize / 2;
	char dpath[4096];
	char *buf;
	int fd;

	buf = malloc(bsize);
	if (!buf)
		return 2;
	memset(buf, 'A', bsize);

	/* First, before any sync of its own has run on this file. */
	snprintf(dpath, sizeof(dpath), "%s.unsynced", path);
	unsynced(dpath, buf, bsize, nbytes);
	written_back(dpath, buf, bsize, nbytes);
	window_shapes(dpath, bsize);
	{
		long offs[] = { bsize - 1, bsize, bsize + 1 };
		int i, s;

		for (s = 0; s < 2; s++)
			for (i = 0; i < 3; i++)
				one_byte(dpath, offs[i], s, bsize);
		regrow(dpath, buf, 0, bsize);
		regrow(dpath, buf, 1, bsize);
		mapped(dpath, bsize);
		compressed(dpath, buf, bsize, nbytes);
		embedded(dpath, bsize);
		concurrent(dpath, bsize);
	}

	if ((fd = build(path, buf, bsize, nbytes)) < 0)
		return 2;
	fsync(fd);

	/* The hole has to be real before anything below means anything. */
	checks++;
	if (!hole_on_media(fd, path, buf, bsize, 3, 1, nbytes))
		fails++;

	/* Data where data is: the start of block 0. */
	probe(fd, "SEEK_DATA at 0", SEEK_DATA, 0, 0);
	/* The first hole starts at the end of block 0. */
	probe(fd, "SEEK_HOLE at 0", SEEK_HOLE, 0, bsize);
	/* Inside the hole: data resumes at block 2.  SEEK_HOLE inside a hole
	 * answers the offset asked, not the hole's start, because the next
	 * hole at or after that offset is the one already being stood in. */
	probe(fd, "SEEK_DATA in hole", SEEK_DATA, bsize + 100, 2 * bsize);
	probe(fd, "SEEK_HOLE in hole", SEEK_HOLE, bsize + 100, bsize + 100);
	/* Inside block 2, which holds data: the next hole is block 3, made
	 * by the ftruncate with nothing ever written into it. */
	probe(fd, "SEEK_HOLE in data", SEEK_HOLE, 2 * bsize + 10, 3 * bsize);
	/* No data at or after block 3, and none at i_size. */
	probe_enxio(fd, "SEEK_DATA in last hole", SEEK_DATA, 3 * bsize);
	probe_enxio(fd, "SEEK_DATA at i_size", SEEK_DATA, nbytes);
	/* At i_size both whences find nothing: the caller is already at the
	 * implicit hole after the last byte, and the kernel reports ENXIO
	 * rather than handing back the offset it was given. */
	probe_enxio(fd, "SEEK_HOLE at i_size", SEEK_HOLE, nbytes);
	/*
	 * A negative offset is before the start of the file, so both whences
	 * find nothing and the answer is ENXIO, not EINVAL.  That is what
	 * iomap_seek_hole() and iomap_seek_data() do and what
	 * generic_file_llseek() does, comparing the offset as unsigned so a
	 * negative one reads as past the end, and tmpfs agrees.  This port
	 * answered EINVAL until xfstests generic/448 asked it four ways.
	 *
	 * The offsets are the ones generic/448 asks with, -1 and LLONG_MIN,
	 * on a file of size 0, which is the shape that case uses.  A
	 * negative answer of 0 would mean a scan from before the file
	 * answered as though it were at its start.
	 */
	probe_enxio(fd, "SEEK_HOLE at -1", SEEK_HOLE, -1);
	probe_enxio(fd, "SEEK_DATA at -1", SEEK_DATA, -1);
	probe_enxio(fd, "SEEK_HOLE at LLONG_MIN", SEEK_HOLE, LLONG_MIN);
	probe_enxio(fd, "SEEK_DATA at LLONG_MIN", SEEK_DATA, LLONG_MIN);
	{
		/*
		 * Its own file: truncating `path` would empty the file `fd`
		 * still has open, and the SEEK_END below would then read 0.
		 */
		char zpath[4096 + 8];
		int zfd;

		snprintf(zpath, sizeof(zpath), "%s.zero", path);
		zfd = open(zpath, O_CREAT | O_TRUNC | O_RDWR, 0644);
		if (zfd < 0) {
			checks++;
			fails++;
			printf("seek-fail a zero-length file could not be "
			    "made for the negative-offset checks\n");
		} else {
			probe_enxio(zfd, "SEEK_HOLE at -1 on a file of size 0",
			    SEEK_HOLE, -1);
			probe_enxio(zfd, "SEEK_DATA at -1 on a file of size 0",
			    SEEK_DATA, -1);
			close(zfd);
		}
		unlink(zpath);
	}

	/* SEEK_SET/CUR/END must still work; they go through the same entry. */
	probe(fd, "SEEK_SET", SEEK_SET, 1234, 1234);
	probe(fd, "SEEK_CUR", SEEK_CUR, 100, 1334);
	probe(fd, "SEEK_END", SEEK_END, 0, nbytes);

	close(fd);
	unlink(path);
	snprintf(dpath, sizeof(dpath), "%s.fds", path);
	descriptors(dpath, buf, bsize, nbytes);
	snprintf(dpath, sizeof(dpath), "%s.deep", path);
	deep(dpath, buf, bsize);
	snprintf(dpath, sizeof(dpath), "%s.counted", path);
	counted(dpath, buf, bsize);
	printf("seek-checks %d\nseek-failures %d\n", checks, fails);
	return fails ? 1 : 0;
}
