// SPDX-License-Identifier: BSD-3-Clause
/* The copyinfo[] ioctls beside a remount, an unmount and each other.
 *
 * `race <mount> <seconds>` opens the mount again for every round, since a
 * descriptor held across rounds would keep the superblock, and writes one of
 * four rows every racer shares, reads all four, deletes one and closes. A row
 * is a function of one number, repeated through its label, path and cluster
 * id, so a row read beside a write that was not kept out of it disagrees
 * with itself and is counted as torn. Between a lazy unmount and the next
 * mount the path is a directory of another filesystem, whose ENOTTY is a
 * round that met no mount.
 *
 * `final <mount>` deletes the shared rows and adds row 20, and `check
 * <mount>` says whether row 20 is the only one and whole: what was answered
 * after the races has to be what a later mount reads.
 *
 * script/ioctl-race.sh runs these on a guest and holds the expected counts;
 * this program judges nothing. Output is one line of names and numbers.
 */
#include <sys/ioctl.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define __packed	__attribute__((__packed__))
#include "hammer2_ioctl.h"

#define FIRST	10
#define SHARED	4
#define LAST	20

static void
fill(hammer2_volconf_t *c, uint32_t v)
{
	uint32_t id[4] = { v, v, v, v };
	int i;

	memset(c, 0, sizeof(*c));
	snprintf((char *)c->label, sizeof(c->label), "%08x", v);
	for (i = 0; i < 7; i++)
		snprintf((char *)c->path + 8 * i, 9, "%08x", v);
	memcpy(&c->pfs_clid, id, sizeof(id));
	c->remote_pfs_type = HAMMER2_PFSTYPE_SLAVE;
}

/* Whether a row in use agrees with itself. */
static int
whole(const hammer2_volconf_t *c)
{
	hammer2_volconf_t w;
	uint32_t v;

	memcpy(&v, &c->pfs_clid, sizeof(v));
	fill(&w, v);
	return (memcmp(w.label, c->label, sizeof(w.label)) == 0 &&
	    memcmp(w.path, c->path, sizeof(w.path)) == 0 &&
	    memcmp(&w.pfs_clid, &c->pfs_clid, sizeof(w.pfs_clid)) == 0);
}

static int
req(int fd, unsigned long cmd, hammer2_ioc_remote_t *r)
{
	return (ioctl(fd, cmd, r) < 0 ? errno : 0);
}

static int
add(int fd, int copyid, uint32_t v)
{
	hammer2_ioc_remote_t r;

	memset(&r, 0, sizeof(r));
	r.copyid = copyid;
	r.fd = -1;
	fill(&r.copy1, v);
	return (req(fd, HAMMER2IOC_REMOTE_ADD, &r));
}

static int
del(int fd, int copyid)
{
	hammer2_ioc_remote_t r;

	memset(&r, 0, sizeof(r));
	r.copyid = copyid;
	r.fd = -1;
	return (req(fd, HAMMER2IOC_REMOTE_DEL, &r));
}

static int
scan(int fd, int copyid, hammer2_ioc_remote_t *r)
{
	memset(r, 0, sizeof(*r));
	r->copyid = copyid;
	return (req(fd, HAMMER2IOC_REMOTE_SCAN, r));
}

static int
race(const char *mnt, int secs)
{
	long adds = 0, dels = 0, seen = 0, torn = 0, erofs = 0, away = 0;
	long odd = 0, noopen = 0;
	int fd, e, i, last = 0;
	time_t end = time(NULL) + secs;
	uint32_t v = (uint32_t)getpid() << 16;
	hammer2_ioc_remote_t r;

	while (time(NULL) < end) {
		fd = open(mnt, O_RDONLY | O_DIRECTORY);
		if (fd < 0) {
			noopen++;
			continue;
		}
		e = add(fd, FIRST + v % SHARED, v);
		v++;
		if (e == ENOTTY) {
			away++;
			close(fd);
			usleep(1000);
			continue;
		}
		if (e == 0)
			adds++;
		else if (e == EROFS)
			erofs++;
		else
			odd++, last = e;
		for (i = 0; i < SHARED; i++) {
			e = scan(fd, FIRST + i, &r);
			if (e) {
				odd++, last = e;
			} else if (r.copy1.copyid != 0) {
				seen++;
				torn += !whole(&r.copy1);
			}
		}
		e = del(fd, FIRST + (v >> 3) % SHARED);
		if (e == 0)
			dels++;
		else if (e == EROFS)
			erofs++;
		else if (e != ENOENT)
			odd++, last = e;
		close(fd);
	}
	printf("race adds %ld dels %ld seen %ld torn %ld erofs %ld away %ld "
	    "noopen %ld odd %ld last %d\n", adds, dels, seen, torn, erofs,
	    away, noopen, odd, last);
	return (0);
}

int
main(int argc, char **argv)
{
	hammer2_ioc_remote_t r;
	int fd, e, i, n = 0, ok = 0;

	if (argc == 4 && strcmp(argv[1], "race") == 0)
		return (race(argv[2], atoi(argv[3])));
	if (argc != 3 || (strcmp(argv[1], "final") && strcmp(argv[1], "check"))) {
		fprintf(stderr, "usage: h2ioctl-race race <mount> <seconds> | "
		    "final <mount> | check <mount>\n");
		return (2);
	}
	fd = open(argv[2], O_RDONLY | O_DIRECTORY);
	if (fd < 0) {
		perror(argv[2]);
		return (2);
	}
	if (strcmp(argv[1], "final") == 0) {
		for (i = 0; i < SHARED; i++) {
			e = del(fd, FIRST + i);
			if (e != 0 && e != ENOENT)
				n = e;
		}
		printf("final del %d add %d\n", n, add(fd, LAST, 0xf1a1f1a1));
		return (0);
	}
	for (i = 1; i < HAMMER2_COPYID_COUNT; i++) {
		e = scan(fd, i, &r);
		if (e != 0) {
			printf("check error %d\n", e);
			return (1);
		}
		if (r.copy1.copyid != 0) {
			n++;
			if (i == LAST)
				ok = whole(&r.copy1);
		}
	}
	printf("check rows %d last-whole %d\n", n, ok);
	return (0);
}
