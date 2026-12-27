// SPDX-License-Identifier: BSD-3-Clause
/*
 * fsync-errseq <dir> <fail-cmd> <heal-cmd> orig|484|seek same|other|mode [<ready-cmd>]:
 * what each descriptor is told after one fsync fails on the device.
 * script/fsync-errseq.sh runs it, on HAMMER2 and on ext4 over one dm
 * target, and has the readings.
 *
 * orig: files a, b and c are written and fsync'ed through descriptors A,
 * B and C, so the last of the three leaves nothing dirty.  Then b is
 * rewritten through B, <fail-cmd> makes the device fail, fsync(B) runs
 * and <heal-cmd> restores the device.  Then, in order: fsync(A) twice, an
 * unrelated file whose descriptor predates the failure; syncfs(B), after
 * fsync(B) reported; syncfs(C) twice; fsync on a descriptor D opened on a
 * after the failure; fsync(B) again.
 *
 * 484 is xfstests generic/484's sequence: a page written to s and
 * fsync'ed, the descriptor closed; <fail-cmd>; s opened again, the page
 * rewritten, fdatasync; <heal-cmd>; s opened read-only and syncfs called
 * twice, then opened read-only again and syncfs called once.  The test
 * wants EIO from the fdatasync, EIO from one of the first two syncfs
 * calls and nothing from the last.
 *
 * seek: h holds one 64 KiB block of 'h', fsync'ed, and a second of 'H' whose
 * fsync meets the failing device, so the block is in the page cache and not
 * in the file's tree.  Then what read(2) returns of it is compared with what
 * a copy made by SEEK_DATA and SEEK_HOLE takes, and with what FIEMAP lists.
 *
 * <ready-cmd> runs once in each sequence, after its first fsyncs and ahead of
 * the failure.
 *
 * A file is filled with the first letter of its name.  The rewrite's
 * bytes decide which of HAMMER2's writes meets the failing device.  With
 * "same", which is what the xfstests case writes, the block deduplicates
 * against the one already there and allocates nothing, so the first
 * thing to need the device is the inode's own update in the flush.  With
 * "other" the rewrite is the letter's capital, the data block needs a new
 * allocation, and the bytes on the media afterwards say which write they
 * are.  With "mode" there is no rewrite but an fchmod(2), so the inode's
 * update comes first whatever the volume remembers of its blocks: a
 * bulkfree in <ready-cmd> forgets them all.  Each result prints as "<step> <rc> <errno name>", the
 * name "-" for a call that returned 0.  Each step's name is also written
 * to the trace marker before its call when tracefs is mounted, so a
 * kernel trace of the run can be read by step.  Exit 2 means the sequence
 * could not be set up.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/fiemap.h>
#include <linux/fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <unistd.h>

static int mark = -1;
static int mode;	/* change a file's mode in place of its bytes */

static void
at(const char *step)
{
	if (mark >= 0 && write(mark, step, strlen(step)) < 0)
		mark = -1;
}

static void
put(const char *step, int rc)
{
	printf("%s %d %s\n", step, rc, rc ? strerrorname_np(errno) : "-");
	fflush(stdout);
}

/* One page of <fill> at 0 over what is there, or the mode in its place. */
static void
change(int fd, int fill)
{
	char b[4096];

	memset(b, fill, sizeof(b));
	if (mode ? fchmod(fd, 0600) : pwrite(fd, b, sizeof(b), 0) !=
	    (ssize_t)sizeof(b)) {
		perror(mode ? "fchmod" : "pwrite");
		exit(2);
	}
}

/* Open <dir>/<n>, and write one page of <fill> at 0 where one is given. */
static int
mk(const char *dir, const char *n, int flags, int fill)
{
	char p[4096], b[4096];
	int fd;

	snprintf(p, sizeof(p), "%s/%s", dir, n);
	fd = open(p, flags, 0644);
	if (fd < 0) {
		perror(p);
		exit(2);
	}
	if (fill == 0)
		return (fd);
	memset(b, fill, sizeof(b));
	if (pwrite(fd, b, sizeof(b), 0) != (ssize_t)sizeof(b)) {
		perror("pwrite");
		exit(2);
	}
	return (fd);
}

static void
run(const char *cmd)
{
	if (system(cmd) != 0) {
		fprintf(stderr, "%s failed\n", cmd);
		exit(2);
	}
}

static void
ready(char **v)
{
	if (v[6] != NULL)
		run(v[6]);
}

static int
seq484(char **v, int other)
{
	int fd;

	fd = mk(v[1], "s", O_RDWR | O_CREAT, 's');
	at("w1-fsync"); put("w1-fsync", fsync(fd));
	close(fd);
	ready(v);
	run(v[2]);
	fd = mk(v[1], "s", O_RDWR, 0);
	change(fd, other ? 'S' : 's');
	at("fdatasync-failing"); put("fdatasync-failing", fdatasync(fd));
	close(fd);
	run(v[3]);
	fd = mk(v[1], "s", O_RDONLY, 0);
	at("syncfs-R-1"); put("syncfs-R-1", syncfs(fd));
	at("syncfs-R-2"); put("syncfs-R-2", syncfs(fd));
	close(fd);
	fd = mk(v[1], "s", O_RDONLY, 0);
	at("syncfs-R2"); put("syncfs-R2", syncfs(fd));
	at("end");
	close(fd);
	return (0);
}

#define BLK 65536

static int
seqseek(char **v)
{
	static char b[2 * BLK], taken[2 * BLK];
	struct fiemap *fm;
	off_t d, h = 0;
	long i, lost = 0;
	unsigned long long mapped = 0;
	int fd;

	fd = mk(v[1], "h", O_RDWR | O_CREAT, 'h');
	memset(b, 'h', BLK);
	memset(b + BLK, 'H', BLK);
	if (pwrite(fd, b, BLK, 0) != BLK) {
		perror("pwrite");
		return (2);
	}
	put("h-fsync", fsync(fd));
	ready(v);
	if (pwrite(fd, b + BLK, BLK, BLK) != BLK) {
		perror("pwrite");
		return (2);
	}
	run(v[2]);
	put("h-fsync-failing", fsync(fd));
	run(v[3]);

	memset(b, 0, sizeof(b));
	if (pread(fd, b, sizeof(b), 0) != (ssize_t)sizeof(b)) {
		perror("pread");
		return (2);
	}
	printf("seek-read-byte %02x\n", (unsigned char)b[BLK]);
	printf("seek-data-at %ld\n", (long)lseek(fd, BLK, SEEK_DATA));
	printf("seek-hole-at %ld\n", (long)lseek(fd, 0, SEEK_HOLE));
	while ((d = lseek(fd, h, SEEK_DATA)) >= 0) {
		h = lseek(fd, d, SEEK_HOLE);
		if (h <= d || h > (off_t)sizeof(b)) {
			fprintf(stderr, "seek went from %ld to %ld\n",
			    (long)d, (long)h);
			return (2);
		}
		memset(taken + d, 1, h - d);
	}
	for (i = 0; i < (long)sizeof(b); ++i)
		lost += (b[i] != 0 && taken[i] == 0);
	printf("seek-copy-lost %ld\n", lost);

	fm = calloc(1, sizeof(*fm) + 32 * sizeof(fm->fm_extents[0]));
	if (fm == NULL)
		return (2);
	fm->fm_length = sizeof(b);
	fm->fm_extent_count = 32;
	if (ioctl(fd, FS_IOC_FIEMAP, fm) < 0) {
		perror("fiemap");
		return (2);
	}
	for (i = 0; i < (long)fm->fm_mapped_extents; ++i)
		mapped += fm->fm_extents[i].fe_length;
	printf("seek-fiemap-bytes %llu\n", mapped);
	return (0);
}

int
main(int c, char **v)
{
	int A, B, C, D, other;

	if ((c != 6 && c != 7) || (strcmp(v[4], "orig") && strcmp(v[4], "484") &&
	    strcmp(v[4], "seek")) ||
	    (strcmp(v[5], "same") && strcmp(v[5], "other") && strcmp(v[5], "mode"))) {
		fprintf(stderr, "usage: fsync-errseq dir fail-cmd heal-cmd "
		    "orig|484|seek same|other|mode [ready-cmd]\n");
		return (2);
	}
	other = !strcmp(v[5], "other");
	mode = !strcmp(v[5], "mode");
	mark = open("/sys/kernel/tracing/trace_marker", O_WRONLY);
	if (!strcmp(v[4], "484"))
		return (seq484(v, other));
	if (!strcmp(v[4], "seek"))
		return (seqseek(v));
	A = mk(v[1], "a", O_RDWR | O_CREAT, 'a');
	B = mk(v[1], "b", O_RDWR | O_CREAT, 'b');
	C = mk(v[1], "c", O_RDWR | O_CREAT, 'c');
	put("setup-fsync-a", fsync(A));
	put("setup-fsync-b", fsync(B));
	put("setup-fsync-c", fsync(C));
	ready(v);
	change(B, other ? 'B' : 'b');
	run(v[2]);
	at("fsync-B-failing"); put("fsync-B-failing", fsync(B));
	run(v[3]);
	at("fsync-A-1"); put("fsync-A-1", fsync(A));
	at("fsync-A-2"); put("fsync-A-2", fsync(A));
	at("syncfs-B"); put("syncfs-B", syncfs(B));
	at("syncfs-C-1"); put("syncfs-C-1", syncfs(C));
	at("syncfs-C-2"); put("syncfs-C-2", syncfs(C));
	D = mk(v[1], "a", O_RDONLY, 0);
	at("fsync-D-new"); put("fsync-D-new", fsync(D));
	at("fsync-B-again"); put("fsync-B-again", fsync(B));
	at("end");
	return (0);
}
