// SPDX-License-Identifier: BSD-3-Clause
/*
 * Files saved over and over, and what a power cut left of them.
 *
 *	save-log run <dir> <ack dir> <tasks> <seconds> [plain]
 *	save-log check <dir> <ack dir> <tasks> [plain]
 *
 * Each task has a file.  A step changes it in a way its number decides, then
 * calls fsync(2) or fdatasync(2), and only then is the step's number put into
 * the task's file in <ack dir>, which is not on the volume under test.  Most
 * steps are one to three write(2) calls of any place and length; the rest cut
 * the file, grow it, punch or zero a part of it, change its mode or store
 * through a mapping.  Beside them one more task makes, renames and removes
 * files of its own and saves some, so that commits come in between.  plain has
 * the writes alone, and no such task, so that saves without a commit between
 * them come in long rows.  A save
 * that is refused is not acknowledged and the next step goes on; a step that
 * finds the volume full ends its task.
 *
 * check goes through the same steps in memory.  The file has to be as the
 * acknowledged step left it, or as a later one did, and a byte may be as the
 * step after that would leave it, which was under way.  script/save-log.sh makes
 * the cuts, and reads the acknowledged steps ahead of each.
 */
#define _GNU_SOURCE
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/falloc.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/param.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define LARGEST	(512 * 1024)	/* of a file */
#define PIECE	6000
#define AHEAD	5000		/* steps between the reading and the cut */

struct file {
	unsigned char	b[LARGEST + 4096];
	long		size;
	mode_t		mode;
};

static struct file now, next;
static struct {
	long		pos, len;
	unsigned char	b[PIECE];
} piece[3];		/* of the last step, one may lie over another */
static int pieces;
static int full, plain;
static unsigned char disk[LARGEST + 8192];

static uint64_t
rnd(uint64_t *s)
{
	uint64_t z = (*s += 0x9e3779b97f4a7c15ULL);

	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
	z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
	return (z ^ (z >> 31));
}

static void
fill(unsigned char *p, long n, uint64_t *s)
{
	while (n-- > 0)
		*p++ = 1 + rnd(s) % 255;	/* no 0, which is a hole's */
}

static void refused(const char *);

static void
put(int fd, const unsigned char *b, long len, long pos)
{
	ssize_t r = pwrite(fd, b, len, pos);

	if (r >= 0 && r < len)
		errno = ENOSPC;
	if (r != len)
		refused("write");
}

/* The step could not be made.  What it did is for the next one to find. */
static void
refused(const char *what)
{
	if (errno != ENOSPC)
		err(1, "%s", what);
	full = 1;
}

/* Step n of task t, on the file in memory and, with fd, on the real one. */
static void
step(struct file *f, int fd, int t, long n)
{
	uint64_t s = ((uint64_t)t << 48) + n;
	unsigned int what = rnd(&s) % (plain ? 86 : 100);
	long pos, len, old = f->size;
	unsigned char *m;
	int i;

	pieces = 0;
	if (n == 0) {
		f->size = 1000 + rnd(&s) % 200000;
		fill(f->b, f->size, &s);
		f->mode = 0644;
		if (fd >= 0)
			put(fd, f->b, f->size, 0);
		return;
	}
	pos = rnd(&s) % (f->size + 1);
	if (what < 86) {
		for (i = 1 + rnd(&s) % 3; i; i--) {
			len = 1 + rnd(&s) % (rnd(&s) % 4 ? 300 : PIECE);
			if (rnd(&s) % 3 == 0)
				pos = f->size + (rnd(&s) % 8 ? 0 : rnd(&s) % 9000);
			else
				pos = rnd(&s) % (f->size + 1);
			if (pos + len > LARGEST)
				pos = rnd(&s) % (LARGEST - len);
			fill(f->b + pos, len, &s);
			if (pos + len > f->size)
				f->size = pos + len;
			if (fd >= 0) {
				put(fd, f->b + pos, len, pos);
			} else {
				piece[pieces].pos = pos;
				piece[pieces].len = len;
				memcpy(piece[pieces++].b, f->b + pos, len);
			}
		}
	} else if (what < 90) {
		f->size = 600 + rnd(&s) % (f->size < 300000 ? f->size + 20000 : 250000);
		if (f->size < old)
			memset(f->b + f->size, 0, old - f->size);
		if (fd >= 0 && ftruncate(fd, f->size))
			refused("ftruncate");
	} else if (what < 95) {
		len = 1 + rnd(&s) % 90000;
		if (pos + len > f->size)
			len = f->size - pos;
		if (len == 0)
			pos = 0, len = 1;
		memset(f->b + pos, 0, len);
		if (fd >= 0 && fallocate(fd, FALLOC_FL_KEEP_SIZE | (what < 93 ?
		    FALLOC_FL_PUNCH_HOLE : FALLOC_FL_ZERO_RANGE), pos, len))
			refused("fallocate");
	} else if (what < 97) {
		f->mode = 0600 + rnd(&s) % 64;
		if (fd >= 0 && fchmod(fd, f->mode))
			refused("fchmod");
	} else {
		len = 1 + rnd(&s) % PIECE;
		if (pos + len > f->size)
			len = f->size - pos;
		fill(f->b + pos, len, &s);
		if (fd >= 0 && len) {
			m = mmap(NULL, f->size, PROT_READ | PROT_WRITE,
			    MAP_SHARED, fd, 0);
			if (m == MAP_FAILED)
				err(1, "mmap");
			memcpy(m + pos, f->b + pos, len);
			if (what == 99)
				(void)!fsync(fd);	/* saved while mapped */
			munmap(m, f->size);
		}
	}
}

static void
save(const char *dir, const char *ack, int t, time_t end)
{
	char path[4096];
	int fd, a;
	long n, told = 0;

	snprintf(path, sizeof(path), "%s/s%d", ack, t);
	if ((a = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644)) < 0)
		err(1, "%s", path);
	snprintf(path, sizeof(path), "%s/s%d", dir, t);
	if ((fd = open(path, O_RDWR | O_CREAT | O_TRUNC, 0644)) < 0)
		err(1, "%s", path);
	for (n = 0; time(NULL) < end; n++) {
		step(&now, fd, t, n);
		if (full)
			break;
		if (n % 2 ? fdatasync(fd) : fsync(fd)) {
			if (errno != EIO && errno != ENOSPC)
				err(1, "task %d step %ld: fsync", t, n);
			told++;
			continue;
		}
		if (pwrite(a, &n, sizeof(n), 0) != sizeof(n))
			err(1, "ack");
	}
	printf("task %d: %ld steps, %ld refused%s\n", t, n, told,
	    full ? ", then full" : "");
}

static void
others(const char *dir, time_t end)
{
	char a[4096], b[4096];
	uint64_t s = time(NULL);
	long n;
	int fd;

	for (n = 0; time(NULL) < end; n++) {
		snprintf(a, sizeof(a), "%s/o%ld", dir, n % 50);
		snprintf(b, sizeof(b), "%s/p%ld", dir, n % 30);
		fd = open(a, O_RDWR | O_CREAT, 0644);
		if (fd < 0 || pwrite(fd, a, sizeof(a), rnd(&s) % 90000) < 0)
			refused(a);
		if (n % 7 == 0)
			(void)!fsync(fd);
		if (fd >= 0)
			close(fd);
		if (n % 5 == 0 && rename(a, b) && errno != ENOENT)
			refused("rename");
		if (n % 11 == 0)
			unlink(b);
		if (n % 97 == 0)
			sync();
		usleep(rnd(&s) % 20000);
	}
}

static long
load(const char *dir, int t, mode_t *mode)
{
	char path[4096];
	struct stat st;
	ssize_t r;
	long n = 0;
	int fd;

	snprintf(path, sizeof(path), "%s/s%d", dir, t);
	memset(disk, 0, sizeof(disk));
	if ((fd = open(path, O_RDONLY)) < 0)
		return (-1);
	while ((r = read(fd, disk + n, sizeof(disk) - n)) > 0)
		n += r;
	if (r < 0 || fstat(fd, &st))
		err(1, "read %s", path);
	*mode = st.st_mode & 07777;
	close(fd);
	return (n);
}

/* Is the file on the disk one between the two in memory? */
static long
differs(long size)
{
	long i;
	int k;

	/* a step of some writes may have been cut between them */
	if (size < MIN(now.size, next.size) || size > MAX(now.size, next.size))
		return (-2);
	for (i = 0; i < size; i++)
		if (disk[i] != (i < now.size ? now.b[i] : 0) &&
		    disk[i] != (i < next.size ? next.b[i] : 0)) {
			for (k = 0; k < pieces; k++)
				if (i >= piece[k].pos &&
				    i < piece[k].pos + piece[k].len &&
				    disk[i] == piece[k].b[i - piece[k].pos])
					break;
			if (k == pieces)
				return (i);
		}
	return (-1);
}

static int
check(const char *dir, const char *ack, int t)
{
	char path[4096];
	long last = -1, n, size, at, far = -1, where = -1;
	mode_t mode = 0;
	int a;

	snprintf(path, sizeof(path), "%s/s%d", ack, t);
	if ((a = open(path, O_RDONLY)) >= 0) {
		if (read(a, &last, sizeof(last)) != sizeof(last))
			last = -1;
		close(a);
	}
	if (last < 0) {
		printf("task %d: nothing acknowledged\n", t);
		return (0);
	}
	for (n = 0; n <= last; n++)
		step(&now, -1, t, n);
	size = load(dir, t, &mode);
	for (; n <= last + AHEAD; n++) {
		next = now;
		step(&next, -1, t, n);
		at = differs(size);
		if (at == -1 && (mode == now.mode || mode == next.mode)) {
			printf("task %d: right at step %ld, %ld asked for\n",
			    t, n - 1, last);
			return (0);
		}
		if (at > far)
			far = at, where = n - 1;
		now = next;
	}
	printf("task %d: LOST step %ld: size %ld mode %o, closest to step %ld, up to byte %ld\n",
	    t, last, size, mode, where, far);
	return (1);
}

int
main(int argc, char **argv)
{
	int t, tasks, st, bad = 0;
	time_t end;

	plain = strcmp(argv[argc - 1], "plain") == 0;
	argc -= plain;
	if (argc == 6 && strcmp(argv[1], "run") == 0) {
		tasks = atoi(argv[4]);
		end = time(NULL) + atoi(argv[5]);
		for (t = 0; t < tasks + !plain; t++)
			if (fork() == 0) {
				if (t < tasks)
					save(argv[2], argv[3], t, end);
				else
					others(argv[2], end);
				return (0);
			}
	} else if (argc == 5 && strcmp(argv[1], "check") == 0) {
		tasks = atoi(argv[4]);
		for (t = 0; t < tasks; t++)
			if (fork() == 0)
				return (check(argv[2], argv[3], t));
	} else {
		errx(2, "usage: save-log run|check <dir> <ack dir> <tasks> [seconds] [plain]");
	}
	while (wait(&st) > 0)
		bad += st != 0;
	printf("%d bad\n", bad);
	return (bad != 0);
}
