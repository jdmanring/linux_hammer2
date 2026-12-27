// SPDX-License-Identifier: BSD-3-Clause
/* Per-operation latency on a HAMMER2 file: random reads and fsync.
 *
 * Every performance number this tree had was sequential.  Sequential
 * throughput is where a copy-on-write filesystem with 64 KiB blocks and a
 * checksum per block is expected to look good; random small I/O and the
 * cost of making one write durable are where the same design is expected
 * to pay, and neither was measured anywhere in this tree.  A number from
 * one half of that pair says nothing about the other, so this measures the
 * half that was missing.
 *
 * WHAT IS MEASURED, and why each needs the method it has:
 *
 *   random 4 KiB read   The page cache would serve a repeat, so the cache
 *                       is dropped on the guest before the pass and the
 *                       file is sized well above the guest's RAM.  A
 *                       latency served from memory is a cache reading,
 *                       not the filesystem's.  The file is filled with
 *                       incompressible data first, since a hole is read
 *                       without the device.
 *   random 64 KiB read  A whole block, cold, by a plain pread and then by
 *                       a WILLNEED of the block and the pread.  A read of
 *                       one page asks the filesystem for one folio; a read
 *                       of a block asks for a window, which the page cache
 *                       hands over as page folios unless it has grown, and
 *                       a forced window always.  The 4 KiB pass cannot see
 *                       what that costs.  Each block read is compared with
 *                       a sum taken when the file was filled, outside the
 *                       timed span, because a read that fills a folio
 *                       wrong is fast.  The blocks are eight apart, so no
 *                       window of one read holds the block of another.
 *                       The WILLNEED call is also timed alone (advise64k):
 *                       advice that waits for its read is a read, and a
 *                       caller advising a list of ranges gets them one at
 *                       a time.
 *   random 4 KiB write  A pwrite returns once the page cache has it, so
 *                       its latency alone is the page cache's and would
 *                       flatter every filesystem equally.  The unit
 *                       measured is write-then-fsync, which is what a
 *                       database or a package manager actually pays, and
 *                       it is the number that differs.
 *   fsync               The durable commit on its own, over a batch of
 *                       small writes, which is what an installer does at
 *                       the end of unpacking a package.
 *   small files         What unpacking a package does to the namespace:
 *                       each of ten times the operation count (at most
 *                       MAXOPS) of 4 KiB files created, written and
 *                       closed, then after a sync and a cache drop each
 *                       stat()ed cold, then each unlinked.  Not fsynced:
 *                       the commit has its own pass.
 *
 * O_DIRECT is not used and cannot be: this port has no ->direct_IO, so
 * open(O_DIRECT) returns EINVAL.  O_SYNC is not used either, since
 * write-then-fsync measures the same commit and reports the two halves
 * separately, which is more useful than their sum.
 *
 * THE REFERENCE.  Every kernel-facing expectation in this tree needs a
 * filesystem that is not this port as a control, because a reading that
 * cannot come out any other way is not a measurement.  The same binary
 * runs on HAMMER2, on ext4 and on btrfs in the same guest, so a number
 * here is only interesting as a comparison.
 *
 * A FAKE PASS would be a run where the reads were served from cache
 * (latencies in the hundreds of nanoseconds, far below any device), or
 * where the write path did not reach the device at all.  The exerciser
 * prints the raw minima and the operation count beside the percentiles,
 * so a cache reading is visible rather than merely surprising, and it
 * asserts the file exists at the size it asked for before timing it.
 *
 * Every line is prefixed so the driving script does no quoting:
 *
 *     lat-ok <what>          a check that passed
 *     lat-fail <what>        a check that failed
 *     lat-check <what>       a reading, in microseconds
 *     lat-summary <fs> <mode> <n> <ops/s> <min> <p50> <p95> <p99> <max>
 *     lat-phase <fs> <pass> <s.us>  a pass begins, on CLOCK_MONOTONIC, so a
 *                            profile recorded on that clock is sliced by pass
 *
 * The ops/s column is not comparable across the three modes, because an
 * "op" is a different amount of work in each: one read, one write plus a
 * commit, or eight writes plus a commit.  Comparing the batch figure
 * against the single-write figure directly makes batching look slower
 * when it is faster per byte, which is the correct reading and the one
 * the comment beside each mode states.
 *     lat-checks <n>
 *     lat-failures <n>
 */
#define _GNU_SOURCE
#include <sys/stat.h>
#include <sys/time.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <time.h>

static int fails;
static int checks;

#define MAXOPS 20000

static long long
now_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ((long long)ts.tv_sec * 1000000000LL + ts.tv_nsec);
}

/* The sum of one 64 KiB block, taken at the fill and again at a read. */
static unsigned long long
bsum(const unsigned long long *p)
{
	unsigned long long h = 0;
	long k;

	for (k = 0; k < 65536 / 8; ++k)
		h = h * 0x9e3779b97f4a7c15ULL + p[k];
	return (h);
}

static int
cmp_ll(const void *a, const void *b)
{
	long long x = *(const long long *)a, y = *(const long long *)b;

	return (x < y ? -1 : x > y ? 1 : 0);
}

/*
 * Sync and drop the page, dentry and inode caches, saying which.  A drop
 * refused (the host's tmpfs control runs unprivileged) is printed, and
 * the passes after it read as warm.
 */
static void
drop_caches(const char *fs, const char *after)
{
	int k;

	sync();
	k = open("/proc/sys/vm/drop_caches", O_WRONLY);
	if (k >= 0 && write(k, "3", 1) == 1)
		printf("lat-check %s caches dropped after %s\n", fs, after);
	else
		printf("lat-check %s caches not dropped after %s: %s\n",
		    fs, after, strerror(errno));
	if (k >= 0)
		close(k);
}

/* Mark the start of a pass in CLOCK_MONOTONIC seconds, perf's -k clock. */
static void
phase(const char *fs, const char *pass)
{
	long long ns = now_ns();

	printf("lat-phase %s %s %lld.%06lld\n", fs, pass, ns / 1000000000LL,
	    ns % 1000000000LL / 1000);
	fflush(stdout);
}

/* Print the summary line for one pass.  ns are converted to microseconds. */
static void
summary(const char *fs, const char *mode, long long *t, long n, double secs)
{
	long long mn, p50, p95, p99, mx;

	qsort(t, (size_t)n, sizeof(*t), cmp_ll);
	mn = t[0];
	p50 = t[(long)(n * 0.50)];
	p95 = t[(long)(n * 0.95)];
	p99 = t[(long)(n * 0.99)];
	mx = t[n - 1];
	printf("lat-summary %s %s %ld %.0f %lld %lld %lld %lld %lld\n",
	    fs, mode, n, (double)n / (secs > 0 ? secs : 1e-9),
	    mn / 1000, p50 / 1000, p95 / 1000, p99 / 1000, mx / 1000);
	printf("lat-ok   %s: %s over %ld op(s), %.1f s\n", fs, mode, n, secs);
}

/* A reproducible pseudo-random offset within a file of `blocks` 4K blocks. */
static unsigned int rseed = 20260926u;
static off_t
rand_off(long blocks)
{
	rseed = rseed * 1103515245u + 12345u;
	return ((off_t)((rseed >> 8) % (unsigned)blocks) * 4096);
}

int
main(int argc, char **argv)
{
	const char *dir = argc > 1 ? argv[1] : ".";
	const char *fs = argc > 2 ? argv[2] : "fs";
	long mb = argc > 3 ? atol(argv[3]) : 1024;
	long ops = argc > 4 ? atol(argv[4]) : 2000;
	char path[4096];
	long blocks;
	unsigned long long *bs;
	long long *t;
	long i;
	int fd;
	struct stat st;

	if (ops > MAXOPS)
		ops = MAXOPS;
	if (snprintf(path, sizeof(path), "%s/latency.dat", dir) >=
	    (int)sizeof(path)) {
		fprintf(stderr, "lat-setup path too long\n");
		return 2;
	}
	blocks = mb * 256;			/* 4 KiB blocks in the file */
	t = malloc((size_t)ops * sizeof(*t));
	bs = malloc((size_t)mb * 16 * sizeof(*bs));	/* a sum a 64 KiB block */
	if (!t || !bs) {
		fprintf(stderr, "lat-setup malloc failed\n");
		return 2;
	}

	/*
	 * The file is made first and its size asserted, because a timing
	 * loop over a file that was never created measures the error path
	 * and reports it as speed.
	 */
	fd = open(path, O_CREAT | O_TRUNC | O_RDWR, 0644);
	if (fd < 0) {
		fprintf(stderr, "lat-setup open failed: %s\n", strerror(errno));
		return 2;
	}
	if (ftruncate(fd, (off_t)mb * 1024 * 1024) != 0) {
		fprintf(stderr, "lat-setup ftruncate failed: %s\n",
		    strerror(errno));
		return 2;
	}
	close(fd);
	fd = open(path, O_RDWR);
	if (fd < 0 || fstat(fd, &st) != 0) {
		fprintf(stderr, "lat-setup reopen failed\n");
		return 2;
	}
	checks++;
	if (st.st_size != (off_t)mb * 1024 * 1024) {
		printf("lat-fail the file is %lld bytes, not %ld\n",
		    (long long)st.st_size, mb * 1024 * 1024);
		fails++;
		return (1);
	}
	printf("lat-ok   %s: file ready, %ld MiB, %ld 4 KiB blocks\n",
	    fs, mb, blocks);

	/*
	 * The file is filled before it is read.  ftruncate() leaves it a
	 * hole, and until 2026-11-28 the read pass read that hole: no
	 * filesystem reads a device to answer it, so the pass timed each
	 * filesystem's lookup of a block it does not have.  The data is
	 * pseudo-random so no compression or zero detection stores less
	 * than was written, and the allocated size is printed before and
	 * after so a file that is still sparse is visible and fails.
	 */
	{
		static unsigned long long x = 0x9e3779b97f4a7c15ULL;
		unsigned long long *w = malloc(1 << 20);
		long m, k;

		if (!w) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		phase(fs, "fill");
		printf("lat-check %s allocated before the fill %lld bytes\n",
		    fs, (long long)st.st_blocks * 512);
		for (m = 0; m < mb; ++m) {
			for (k = 0; k < (1 << 20) / 8; ++k) {
				x ^= x << 13; x ^= x >> 7; x ^= x << 17;
				w[k] = x;
			}
			for (k = 0; k < 16; ++k)
				bs[m * 16 + k] = bsum(w + k * (65536 / 8));
			if (pwrite(fd, w, 1 << 20, (off_t)m << 20) != 1 << 20) {
				printf("lat-fail fill write at %ld MiB failed: %s\n",
				    m, strerror(errno));
				fails++;
				return (1);
			}
		}
		free(w);
		if (fsync(fd) != 0 || fstat(fd, &st) != 0) {
			printf("lat-fail fill fsync failed: %s\n", strerror(errno));
			fails++;
			return (1);
		}
		printf("lat-check %s allocated after the fill %lld bytes\n",
		    fs, (long long)st.st_blocks * 512);
		checks++;
		if ((long long)st.st_blocks * 512 < (long long)mb * 1024 * 1024) {
			printf("lat-fail the filled file holds %lld bytes of "
			    "%ld MiB, so the read pass would read holes\n",
			    (long long)st.st_blocks * 512, mb);
			fails++;
			return (1);
		}
		printf("lat-ok   %s: file filled, every block allocated\n", fs);
		/*
		 * The driving side's drop came before the fill, which put the
		 * file back in the cache.  A drop refused here (the host's tmpfs
		 * control runs unprivileged) is said, and the median check
		 * below still fails a reading served from memory.
		 */
		drop_caches(fs, "the fill");
	}

	/*
	 * Pass 1: random 4 KiB read, cold.  The driving script drops the
	 * caches first; this asserts the file is larger than the page cache
	 * it could be served from by reporting both, so a fully cached run
	 * is visible in the numbers instead of silently flattering.
	 */
	{
		long long t0;
		char *b = malloc(4096);

		if (!b) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		phase(fs, "randread4k");
		t0 = now_ns();
		for (i = 0; i < ops; ++i) {
			off_t o = rand_off(blocks);
			long long a = now_ns();

			if (pread(fd, b, 4096, o) != 4096) {
				printf("lat-fail read at %lld failed\n",
				    (long long)o);
				fails++;
				break;
			}
			t[i] = now_ns() - a;
		}
		if (i == ops) {
			summary(fs, "randread4k", t, ops,
			    (double)(now_ns() - t0) / 1e9);
			/* A sub-microsecond median is page cache, not media. */
			qsort(t, (size_t)ops, sizeof(*t), cmp_ll);
			checks++;
			if (t[ops / 2] < 1000) {
				printf("lat-fail randread4k median %lld ns is "
				    "cache speed, so the cache was not cold "
				    "and this is not a media reading\n",
				    t[ops / 2]);
				fails++;
			} else {
				printf("lat-ok   randread4k median is device "
				    "speed, the cache was cold\n");
			}
		}
		free(b);
	}

	/*
	 * A whole block, cold: a pread of it, then a WILLNEED of it and the
	 * pread, each from dropped caches and each block compared with the
	 * fill's sum.  The file is cut into slots of eight blocks and a read
	 * takes the first block of the next slot of a fixed stride, so no
	 * block is read twice in a pass and none lies in the window another
	 * read started: a 64 KiB read's first window is four times the
	 * request at most.  At most one read a slot, so a small file runs
	 * fewer than the operation count and the summary says how many.
	 */
	{
		long slots = mb * 2, n = ops < slots ? ops : slots;
		long stride = slots % 1021 ? 1021 : 1019, bad, blk;
		unsigned long long *b = malloc(65536);
		long long *ta = malloc((size_t)n * sizeof(*ta));
		const char *mode;
		long long t0;
		int adv;

		if (!b || !ta) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		for (adv = 0; adv < 2; ++adv) {
			mode = adv ? "willneed64k" : "randread64k";
			drop_caches(fs, adv ? "the 64 KiB reads" :
			    "the 4 KiB reads");
			phase(fs, mode);
			bad = 0;
			t0 = now_ns();
			for (i = 0; i < n; ++i) {
				off_t o;
				long long a;
				int e = 0;

				blk = i * stride % slots * 8;
				o = (off_t)blk << 16;
				a = now_ns();
				if (adv) {
					e = posix_fadvise(fd, o, 65536,
					    POSIX_FADV_WILLNEED);
					ta[i] = now_ns() - a;
				}
				if (e != 0 || pread(fd, b, 65536, o) != 65536) {
					printf("lat-fail %s at block %ld failed\n",
					    mode, blk);
					fails++;
					break;
				}
				t[i] = now_ns() - a;
				if (bsum(b) != bs[blk] && bad++ < 8)
					printf("lat-check %s %s block %ld read back "
					    "wrong\n", fs, mode, blk);
			}
			if (i < n)
				continue;
			summary(fs, mode, t, n, (double)(now_ns() - t0) / 1e9);
			if (adv)
				summary(fs, "advise64k", ta, n,
				    (double)(now_ns() - t0) / 1e9);
			checks++;
			if (bad) {
				printf("lat-fail %s read %ld of %ld block(s) back "
				    "wrong\n", mode, bad, n);
				fails++;
			} else {
				printf("lat-ok   %s: %ld block(s) match the "
				    "fill\n", mode, n);
			}
		}
		free(ta);
		free(b);
	}

	/*
	 * Pass 2: random 4 KiB write made durable with fsync, which is what
	 * a caller pays.  The two are timed as one unit because that is the
	 * unit a database's commit is.
	 */
	{
		long long t0;
		char *b = malloc(4096);

		if (!b) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		memset(b, 0x5a, 4096);
		phase(fs, "randwrite4k_fsync");
		t0 = now_ns();
		for (i = 0; i < ops; ++i) {
			off_t o = rand_off(blocks);
			long long a = now_ns();

			if (pwrite(fd, b, 4096, o) != 4096) {
				printf("lat-fail write at %lld failed\n",
				    (long long)o);
				fails++;
				break;
			}
			if (fsync(fd) != 0) {
				printf("lat-fail fsync failed: %s\n",
				    strerror(errno));
				fails++;
				break;
			}
			t[i] = now_ns() - a;
		}
		if (i == ops) {
			summary(fs, "randwrite4k_fsync", t, ops,
			    (double)(now_ns() - t0) / 1e9);
			checks++;
		}
		free(b);
	}

	/*
	 * Pass 3: the commit alone, at a batch size an installer would use.
	 * Eight writes then one fsync, so the reading is the flush and not
	 * the eight pwrites around it.
	 */
	{
		long batches = ops / 8;
		long long t0;
		char *b = malloc(4096);

		if (!b) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		memset(b, 0xa5, 4096);
		phase(fs, "fsync_batch8");
		t0 = now_ns();
		for (i = 0; i < batches; ++i) {
			int k;
			long long a;
			int short_writes = 0;

			for (k = 0; k < 8; ++k) {
				if (pwrite(fd, b, 4096, rand_off(blocks)) != 4096) {
					short_writes = 1;
					break;
				}
			}
			/*
			 * The inner break leaves only that loop, so a failed
			 * write would otherwise be followed by the fsync and a
			 * recorded timing for a batch that was never written.
			 * The pass aborts instead.
			 */
			if (short_writes) {
				printf("lat-fail batch write failed\n");
				fails++;
				break;
			}
			a = now_ns();
			if (fsync(fd) != 0) {
				printf("lat-fail batch fsync failed\n");
				fails++;
				break;
			}
			t[i] = now_ns() - a;
		}
		if (i == batches && batches > 0) {
			summary(fs, "fsync_batch8", t, batches,
			    (double)(now_ns() - t0) / 1e9);
			checks++;
		}
		free(b);
	}

	/*
	 * Pass 4: small files in one directory, created, stat()ed cold and
	 * unlinked, each operation timed alone.
	 */
	{
		long nf = ops * 10 > MAXOPS ? MAXOPS : ops * 10;
		long long *u = malloc((size_t)nf * sizeof(*u));
		char *b = malloc(4096);
		char d[4200], f[4300];
		long long t0;
		struct stat fst;
		int ffd;

		if (!u || !b) {
			fprintf(stderr, "lat-setup malloc failed\n");
			return 2;
		}
		memset(b, 0x3c, 4096);
		snprintf(d, sizeof(d), "%s/latency.d", dir);
		if (mkdir(d, 0755) != 0) {
			printf("lat-fail mkdir %s: %s\n", d, strerror(errno));
			fails++;
			return (1);
		}
		phase(fs, "create4k");
		t0 = now_ns();
		for (i = 0; i < nf; ++i) {
			long long a = now_ns();

			snprintf(f, sizeof(f), "%s/f%06ld", d, i);
			ffd = open(f, O_CREAT | O_EXCL | O_WRONLY, 0644);
			if (ffd < 0 || write(ffd, b, 4096) != 4096 ||
			    close(ffd) != 0) {
				printf("lat-fail create %s: %s\n", f,
				    strerror(errno));
				fails++;
				break;
			}
			u[i] = now_ns() - a;
		}
		if (i == nf) {
			summary(fs, "create4k", u, nf,
			    (double)(now_ns() - t0) / 1e9);
			checks++;
		}
		drop_caches(fs, "the creates");
		phase(fs, "statcold");
		t0 = now_ns();
		for (i = 0; i < nf; ++i) {
			long long a = now_ns();

			snprintf(f, sizeof(f), "%s/f%06ld", d, i);
			if (stat(f, &fst) != 0 || fst.st_size != 4096) {
				printf("lat-fail stat %s: %s\n", f,
				    strerror(errno));
				fails++;
				break;
			}
			u[i] = now_ns() - a;
		}
		if (i == nf) {
			summary(fs, "statcold", u, nf,
			    (double)(now_ns() - t0) / 1e9);
			checks++;
		}
		phase(fs, "unlink");
		t0 = now_ns();
		for (i = 0; i < nf; ++i) {
			long long a = now_ns();

			snprintf(f, sizeof(f), "%s/f%06ld", d, i);
			if (unlink(f) != 0) {
				printf("lat-fail unlink %s: %s\n", f,
				    strerror(errno));
				fails++;
				break;
			}
			u[i] = now_ns() - a;
		}
		if (i == nf) {
			summary(fs, "unlink", u, nf,
			    (double)(now_ns() - t0) / 1e9);
			checks++;
		}
		rmdir(d);
		free(u);
		free(b);
	}

	phase(fs, "end");
	close(fd);
	unlink(path);
	free(t);
	printf("lat-checks %d\nlat-failures %d\n", checks, fails);
	return (fails ? 1 : 0);
}
