// SPDX-License-Identifier: BSD-3-Clause
/*
 * Force ->iterate_shared to resume: one entry per getdents64 call.
 *
 * With a second argument, "sweep", the directory is read once per buffer
 * size from 128 bytes to 32 KiB and every pass must return the same
 * entries: the same count and the same order-independent sum of name
 * hashes.  A filesystem that sizes its own read from the buffer, as this
 * port does from dir_context.count since 1.0.38, has a chunk boundary at
 * every size, and this is what checks that no boundary drops or repeats
 * an entry.  Exit 1 on a mismatch or a runaway.
 *
 * With "compat" the same sweep is made through the 32-bit system call entry,
 * which a 64-bit program on x86 may use, and must return the entries the
 * 64-bit call returns, each with a position that fits the 31 bits of a
 * program built without large files: glibc ends that program's readdir(3)
 * with EOVERFLOW at the first that does not.  "names" first makes 120 files
 * whose names are one another's parts in another order, which this
 * filesystem's hash gives one upper half, so a call that stops among them
 * cannot tell where from the position alone.
 *
 * With "seek" two calls through the 32-bit entry are followed by a seek to the
 * position of the first name they returned, as seekdir(3) seeks to what
 * telldir(3) answered while the library had read further ahead, and every
 * name the two calls returned after that one must be listed again.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/syscall.h>

struct linux_dirent64 {
	unsigned long long d_ino;
	long long d_off;
	unsigned short d_reclen;
	unsigned char d_type;
	char d_name[];
};

static unsigned long long
fnv(const char *s)
{
	unsigned long long h = 1469598103934665603ULL;

	while (*s)
		h = (h ^ (unsigned char)*s++) * 1099511628211ULL;
	return (h);
}

static int compat;		/* list through the 32-bit entry */
static long long maxoff;	/* the largest position seen by it */

static int
getdents(int fd, char *buf, size_t size)
{
#ifdef __x86_64__
	int n;

	if (compat) {
		/* 220 is getdents64 there; the buffer is below 4 GiB */
		__asm__ volatile ("int $0x80" : "=a" (n) : "a" (220), "b" (fd),
		    "c" (buf), "d" (size) : "memory", "r8", "r9", "r10", "r11");
		return (n);
	}
#endif
	return (syscall(SYS_getdents64, fd, buf, size));
}

/* One pass; prints each name when verbose.  Returns entries or -1. */
static int
pass(const char *path, char *buf, size_t size, int verbose,
    unsigned long long *sum, int *calls)
{
	int fd, n, seen = 0;

	*sum = 0;
	*calls = 0;
	fd = open(path, O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		perror("open");
		return (-1);
	}
	while ((n = getdents(fd, buf, size)) > 0) {
		int off = 0;
		++*calls;
		while (off < n) {
			struct linux_dirent64 *d = (void *)(buf + off);
			if (verbose)
				printf("  %s\n", d->d_name);
			*sum += fnv(d->d_name);
			if (compat && (unsigned long long)d->d_off >
			    (unsigned long long)maxoff)
				maxoff = d->d_off;
			++seen;
			off += d->d_reclen;
		}
		if (*calls > 100000) {
			printf("RUNAWAY: more than 100000 calls\n");
			close(fd);
			return (-1);
		}
	}
	close(fd);
	if (n < 0) {
		perror("getdents64");
		return (-1);
	}
	return (seen);
}

/* Two calls, a seek back to the first name's position, then the rest. */
static int
seek(const char *path, char *buf)
{
	static char held[64][16];
	int fd, n, off, nheld = 0, calls = 0, found = 0, i;
	long long mark = -1;

	compat = 1;
	fd = open(path, O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		perror("open");
		return (1);
	}
	while (calls < 2 && (n = getdents(fd, buf, 128)) > 0) {
		for (off = 0; off < n;) {
			struct linux_dirent64 *d = (void *)(buf + off);

			off += d->d_reclen;
			if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, ".."))
				continue;
			if (mark < 0)
				mark = d->d_off;
			else if (nheld < 64)
				strncpy(held[nheld++], d->d_name, 15);
		}
		if (mark >= 0)
			calls++;
	}
	if (mark < 0 || nheld == 0 || lseek(fd, mark, SEEK_SET) != mark) {
		printf("seek: no two calls, or no seek\n");
		close(fd);
		return (1);
	}
	while ((n = getdents(fd, buf, 32768)) > 0)
		for (off = 0; off < n;) {
			struct linux_dirent64 *d = (void *)(buf + off);

			off += d->d_reclen;
			for (i = 0; i < nheld; i++)
				if (held[i][0] && !strcmp(held[i], d->d_name)) {
					held[i][0] = 0;
					found++;
				}
		}
	close(fd);
	printf("seek: %d of %d names after the mark listed again\n", found,
	    nheld);
	return (found != nheld);
}

/* the permutations of a.b.c.d.e as file names in the current directory */
static int
names(char *p, int k)
{
	int i, fd;
	char c;

	if (k == 5) {
		fd = open(p, O_CREAT | O_WRONLY, 0644);
		return (fd < 0 ? -1 : close(fd));
	}
	for (i = k; i < 5; i++) {
		c = p[2 * k]; p[2 * k] = p[2 * i]; p[2 * i] = c;
		if (names(p, k + 1))
			return (-1);
		c = p[2 * k]; p[2 * k] = p[2 * i]; p[2 * i] = c;
	}
	return (0);
}

int
main(int argc, char **argv)
{
	static const size_t sizes[] = { 128, 280, 1024, 4096, 32768, 64 };
	char *buf = mmap(NULL, 32768, PROT_READ | PROT_WRITE,
	    MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0);
	char name[] = "a.b.c.d.e";
	unsigned long long sum, sum0 = 0;
	int seen, seen0 = 0, calls, bad = 0;
	unsigned i, nsizes = 5;

	if (argc < 2 || buf == MAP_FAILED) {
		fprintf(stderr, "usage: getdents-resume <dir> [sweep|compat|names|seek]\n");
		return (1);
	}
	if (argc > 2 && strcmp(argv[2], "seek") == 0)
		return (seek(argv[1], buf));
	if (argc > 2 && strcmp(argv[2], "names") == 0) {
		if (chdir(argv[1]) || names(name, 0)) {
			perror("names");
			return (1);
		}
		return (0);
	}
	if (argc < 3) {
		seen = pass(argv[1], buf, 64, 1, &sum, &calls);
		if (seen < 0)
			return (1);
		printf("entries=%d calls=%d\n", seen, calls);
		return (0);
	}
	if (strcmp(argv[2], "compat") == 0) {
		/* the last size takes one short name a call */
		nsizes = 6;
		seen0 = pass(argv[1], buf, 32768, 0, &sum0, &calls);
		if (seen0 < 0)
			return (1);
		compat = 1;
	}
	for (i = 0; i < nsizes; i++) {
		seen = pass(argv[1], buf, sizes[i], 0, &sum, &calls);
		if (seen < 0)
			return (1);
		if (i == 0 && !compat) {
			seen0 = seen;
			sum0 = sum;
		} else if (seen != seen0 || sum != sum0) {
			bad++;
		}
		printf("size=%zu entries=%d calls=%d %s\n", sizes[i], seen,
		    calls, i == 0 && !compat ? "reference" :
		    (seen == seen0 && sum == sum0) ? "same" : "DIFFERENT");
	}
	printf("sweep: sizes=%u entries=%d mismatches=%d\n", i, seen0, bad);
	if (compat) {
		printf("compat: largest position %llx\n", maxoff);
		bad += (unsigned long long)maxoff > 0x7fffffff;
	}
	return (bad ? 1 : 0);
}
