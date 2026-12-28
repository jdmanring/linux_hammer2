// SPDX-License-Identifier: BSD-3-Clause
/*
 * h2collide <new directory> <names> <length> [<length>]: files whose names
 * all have one directory hash, so that they share one collision space of a
 * HAMMER2 directory, made, looked up, listed, renamed, linked and removed
 * there.  With a second length the names have the two in turn.
 *
 * hammer2_dirhash() of a name without '.', '-', '_' and '~' is a function of
 * the name's CRC-32C alone, and a CRC is linear: of <length> letters that are
 * each 'a' or 'c', the sets of changes that leave it as it is are the null
 * space of a matrix with 32 rows.  That matrix has full rank, so letters of
 * the second length are changed until they have the first one's CRC.  Exits 1 on a wrong answer, 2 where the
 * check could not be made.
 */
#define _GNU_SOURCE	/* syncfs() */
#include <dirent.h>
#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAXLEN	200

static int fd, len, bad, two;	/* two: names of odd numbers have a length of their own */
static int lens[2];
static uint8_t basis[2][MAXLEN][MAXLEN];	/* which letters each change flips */
static uint8_t shift[2][MAXLEN];	/* and which give the length the hash */

static uint32_t
crc32c(const char *p)
{
	uint32_t c = ~0U;
	int i, k;

	for (i = 0; i < len; ++i)
		for (c ^= (uint8_t)p[i], k = 0; k < 8; ++k)
			c = (c >> 1) ^ (0x82f63b78 & -(c & 1));
	return (~c);
}

/* Name n of the space: the changes that the bits of n select, together. */
static const char *
name(unsigned int n)
{
	static char s[MAXLEN + 1];
	int i, b, w = two && (n & 1);

	memset(s, 0, sizeof(s));
	for (len = lens[w], i = 0; i < len; ++i)
		s[i] = shift[w][i] ? 'c' : 'a';
	for (b = 0; n >> b; ++b)
		for (i = 0; (n >> b & 1) && i < len; ++i)
			s[i] ^= basis[w][b][i] ? 'a' ^ 'c' : 0;
	return (s);
}

/* The changes of length w that leave its hash, and those that make it want. */
static int
null_space(int w, uint32_t *wantp)
{
	uint32_t v[MAXLEN], zero, piv[32] = { 0 };
	uint8_t how[MAXLEN][MAXLEN] = { 0 }, phow[32][MAXLEN] = { 0 };
	char s[MAXLEN + 1] = "";
	int i, k, b, n = 0;

	len = lens[w];
	memset(s, 'a', len);
	zero = crc32c(s);
	for (i = 0; i < len; ++i) {
		s[i] = 'c';
		v[i] = crc32c(s) ^ zero;
		s[i] = 'a';
		how[i][i] = 1;
		for (b = 0; b < 32 && v[i]; ++b) {
			if ((v[i] >> b & 1) == 0)
				continue;
			if (piv[b] == 0) {
				piv[b] = v[i];
				memcpy(phow[b], how[i], len);
				break;
			}
			v[i] ^= piv[b];
			for (k = 0; k < len; ++k)
				how[i][k] ^= phow[b][k];
		}
		if (v[i] == 0)
			memcpy(basis[w][n++], how[i], len);
	}
	if (w == 0)
		*wantp = zero;
	for (zero ^= *wantp, b = 0; b < 32; ++b) {
		if ((zero >> b & 1) == 0)
			continue;
		if (piv[b] == 0)
			return (0);
		zero ^= piv[b];
		for (k = 0; k < len; ++k)
			shift[w][k] ^= phow[b][k];
	}
	return (n);
}

static void
want(int is, int e, const char *what, unsigned int n)
{
	if (is == e)
		return;
	if (bad++ < 10)
		printf("name %u: %s gave %s, expected %s\n", n, what,
		    is ? strerror(is) : "success", e ? strerror(e) : "success");
}

static int
make(unsigned int n, unsigned int id)
{
	int f = openat(fd, name(n), O_CREAT | O_EXCL | O_WRONLY, 0644), e = 0;

	if (f < 0)
		return (errno);
	if (write(f, &id, sizeof(id)) != sizeof(id))
		e = errno ? errno : EIO;
	close(f);
	return (e);
}

static void
holds(unsigned int n, unsigned int id)
{
	unsigned int is = ~id;
	int f = openat(fd, name(n), O_RDONLY);

	want(f < 0 ? errno : 0, 0, "open", n);
	if (f < 0)
		return;
	if ((read(f, &is, sizeof(is)) != sizeof(is) || is != id) && bad++ < 10)
		printf("name %u holds %u, expected %u\n", n, is, id);
	close(f);
}

static void
listed(unsigned int n)
{
	DIR *d = fdopendir(openat(fd, ".", O_RDONLY));
	struct dirent *e;
	unsigned int is = 0;

	if (d == NULL)
		err(2, "opendir");
	while ((e = readdir(d)) != NULL)
		is += e->d_name[0] != '.';
	closedir(d);
	if (is != n && bad++ < 10)
		printf("%u names listed, expected %u\n", is, n);
}

int
main(int argc, char **argv)
{
	unsigned int i, n;
	uint32_t c;
	int w, asked;

	if (argc < 4 || argc > 5 || (n = atoi(argv[2])) < 4 || n > 128)
		errx(2, "usage: h2collide <new directory> <4..128> <40..200> [<40..200>]");
	two = argc == 5;
	for (w = 0; w <= two; ++w)
		if ((lens[w] = atoi(argv[3 + w])) < 40 || lens[w] > MAXLEN ||
		    null_space(w, &c) < 8)
			errx(2, "no names of length %s", argv[3 + w]);
	for (c = crc32c(name(0)), i = 1; i < 2 * n; ++i)
		if (crc32c(name(i)) != c)
			errx(2, "name %u is not in the space", i);
	if (mkdir(argv[1], 0755) || (fd = open(argv[1], O_RDONLY)) < 0)
		err(2, "%s", argv[1]);

	for (i = 0; i < n; ++i) {
		want(faccessat(fd, name(i), F_OK, 0) ? errno : 0, ENOENT,
		    "a look before the create", i);
		want(make(i, i), 0, "create", i);
		want(make(i, i), EEXIST, "a second create", i);
	}
	listed(n);
	for (i = 0; i < n; ++i)
		holds(i, i);
	/* the even names go, and come back into the holes they left */
	for (i = 0; i < n; i += 2)
		want(unlinkat(fd, name(i), 0) ? errno : 0, 0, "unlink", i);
	listed(n / 2);
	for (i = 0; i < n; i += 2)
		want(make(i, i + 1000), 0, "create after unlink", i);
	/* the odd ones take names of the space that were never used */
	for (i = 1; i < n; i += 2) {
		char from[MAXLEN + 1];

		strcpy(from, name(i));
		want(renameat(fd, from, fd, name(n + i)) ? errno : 0, 0,
		    "rename", i);
	}
	want(mkdirat(fd, name(1), 0755) ? errno : 0, 0, "mkdir", 1);
	want(mkdirat(fd, name(1), 0755) ? errno : 0, EEXIST, "a second mkdir", 1);
	listed(n / 2 + (n + 1) / 2 + 1);
	/* a name with a dentry is found with the filesystem never asked */
	syncfs(fd);
	w = open("/proc/sys/vm/drop_caches", O_WRONLY);
	asked = w >= 0 && write(w, "2", 1) == 1;
	for (i = 0; i < n; ++i)
		holds(i & 1 ? n + i : i, i & 1 ? i : i + 1000);
	printf("%u names of one hash, %d wrong\n", n, bad);
	if (bad == 0 && !asked)
		errx(2, "the dentries were not dropped: not root");
	return (bad != 0);
}
