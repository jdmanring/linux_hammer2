/* The copyinfo[] ioctls driven past every edge of their fields.
 *
 * HAMMER2IOC_REMOTE_SCAN, _ADD, _DEL and _REP read and write the rows of
 * the volume header's copyinfo[] that the cluster's links are admitted by.
 * script/ioctl-remote.sh runs this on a guest, as root, on a mounted
 * volume with no rows: `rw` on a read-write mount, then `ro` after a
 * read-only remount.
 *
 * Output is one `case <name> <value>` line per case, value being 0 for
 * success or the negated errno, as test/hammer2-ioctl-exercise.c prints,
 * except the few cases that report a count or a yes (0) or no (1). The
 * script holds the expected value of each; this program judges nothing.
 *
 * The header is included as the module sees it, so a renumbered command or
 * a changed structure breaks the build rather than passing quietly.
 */
#include <sys/ioctl.h>
#include <fcntl.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <stdint.h>
#include <limits.h>

#define __packed	__attribute__((__packed__))
#include "hammer2_ioctl.h"

static int fd;

static void
say(const char *name, int v)
{
	printf("case %s %d\n", name, v);
}

/* One request; 0 or the negated errno. */
static int
req(unsigned long cmd, hammer2_ioc_remote_t *r)
{
	return (ioctl(fd, cmd, r) < 0 ? -errno : 0);
}

static int
scan(int copyid, hammer2_ioc_remote_t *r)
{
	memset(r, 0, sizeof(*r));
	r->copyid = copyid;
	return (req(HAMMER2IOC_REMOTE_SCAN, r));
}

static int
add(int copyid, const char *path, int type, int flags,
    hammer2_ioc_remote_t *r)
{
	memset(r, 0, sizeof(*r));
	r->copyid = copyid;
	r->fd = -1;
	snprintf((char *)r->copy1.path, sizeof(r->copy1.path), "%s", path);
	r->copy1.remote_pfs_type = type;
	r->copy1.flags = flags;
	return (req(HAMMER2IOC_REMOTE_ADD, r));
}

static int
del(int copyid, const char *path)
{
	hammer2_ioc_remote_t r;

	memset(&r, 0, sizeof(r));
	r.copyid = copyid;
	r.fd = -1;
	if (path != NULL)
		snprintf((char *)r.copy1.path, sizeof(r.copy1.path), "%s",
		    path);
	return (req(HAMMER2IOC_REMOTE_DEL, &r));
}

static int
rep(int copyid)
{
	hammer2_ioc_remote_t r;

	memset(&r, 0, sizeof(r));
	r.copyid = copyid;
	return (req(HAMMER2IOC_REMOTE_REP, &r));
}

/* Rows a walk by nextid finds, from copyid 0, as hammer2 remote does. */
static int
rows(void)
{
	hammer2_ioc_remote_t r;
	int id = 0, n = 0;

	while (id >= 0) {
		if (scan(id, &r) != 0)
			return (-1);
		if (r.copy1.copyid != 0)
			n++;
		id = r.nextid;
	}
	return (n);
}

static void
run_rw(void)
{
	hammer2_ioc_remote_t r;
	char p[64];
	int rc, id, n, i;

	say("scan-copyid-neg", scan(-1, &r));
	say("scan-copyid-256", scan(256, &r));
	say("scan-copyid-0", scan(0, &r));
	say("scan-copyid-255", scan(255, &r));
	say("rows-at-start", rows());

	say("add-copyid-256", add(256, "a", HAMMER2_PFSTYPE_MASTER, 0, &r));
	say("add-copyid-0", add(0, "a", HAMMER2_PFSTYPE_MASTER, 0, &r));
	say("add-copyid-255", add(255, "a", HAMMER2_PFSTYPE_MASTER, 0, &r));
	say("add-type-unknown", add(-1, "a", HAMMER2_PFSTYPE_MAX, 0, &r));
	say("add-flags-unknown", add(-1, "a", HAMMER2_PFSTYPE_MASTER,
	    DMSG_VOLF_CONN_RR, &r));
	say("rows-after-refusals", rows());

	/* label and path filled to their last byte, no terminator */
	memset(&r, 0, sizeof(r));
	r.copyid = -1;
	r.fd = -1;
	memset(r.copy1.label, 'L', sizeof(r.copy1.label));
	memset(r.copy1.path, 'P', sizeof(r.copy1.path));
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_SLAVE;
	rc = req(HAMMER2IOC_REMOTE_ADD, &r);
	say("add-unterminated", rc);
	id = r.copy1.copyid;
	say("add-auto-copyid-in-range", rc == 0 && id >= 1 && id <= 254 ?
	    0 : 1);
	rc = scan(id, &r);
	say("add-unterminated-reads-terminated", rc == 0 &&
	    r.copy1.label[sizeof(r.copy1.label) - 1] == 0 &&
	    r.copy1.path[sizeof(r.copy1.path) - 1] == 0 &&
	    strlen((char *)r.copy1.path) == sizeof(r.copy1.path) - 1 ? 0 : 1);
	/* the stored path, terminated, names the row for DEL by path */
	say("del-unterminated-by-path", del(-1, (char *)r.copy1.path));
	say("rows-after-unterminated", rows());

	/* every free row taken by the pick, then the next one refused */
	n = 0;
	for (i = 0; i < 300; i++) {
		snprintf(p, sizeof(p), "fill:%d", i);
		rc = add(-1, p, HAMMER2_PFSTYPE_MASTER, 0, &r);
		if (rc != 0)
			break;
		n++;
	}
	say("add-fill-rows", n);
	say("add-fill-last", rc);
	scan(255, &r);
	say("add-fill-stops-at-254", n == 254 && rc == -ENOSPC &&
	    r.copy1.copyid == 0 ? 0 : 1);
	say("rows-after-fill", rows());

	say("del-copyid-256", del(256, NULL));
	say("del-copyid-0", del(0, NULL));
	say("del-copyid-255", del(255, NULL));
	say("del-path-unknown", del(-1, "no-such-path"));
	say("del-copyid-5", del(5, NULL));
	say("del-empty-slot", del(5, NULL));
	say("del-by-path", del(-1, "fill:9"));
	say("rows-after-dels", rows());

	say("rep-copyid-neg", rep(-1));
	say("rep-copyid-1", rep(1));

	/* a command of the right number and the wrong size, and no buffer */
	say("forged-size", ioctl(fd, _IOWR('h', _IOC_NR(HAMMER2IOC_REMOTE_ADD),
	    int), &n) < 0 ? -errno : 0);
	say("unmapped-buffer", ioctl(fd, HAMMER2IOC_REMOTE_SCAN, (void *)8) < 0 ?
	    -errno : 0);
}

static void
run_ro(void)
{
	hammer2_ioc_remote_t r;

	say("ro-scan", scan(1, &r));
	say("ro-rows", rows());		/* what the rw run left, after a remount */
	say("ro-add", add(-1, "ro", HAMMER2_PFSTYPE_MASTER, 0, &r));
	say("ro-del", del(1, NULL));
	say("ro-rep", rep(1));
}

int
main(int argc, char **argv)
{
	if (argc != 3 || (strcmp(argv[1], "rw") && strcmp(argv[1], "ro"))) {
		fprintf(stderr, "usage: h2ioctl-remote rw|ro <mount>\n");
		return (2);
	}
	fd = open(argv[2], O_RDONLY);
	if (fd < 0) {
		perror(argv[2]);
		return (2);
	}
	if (!strcmp(argv[1], "rw"))
		run_rw();
	else
		run_ro();
	close(fd);
	return (0);
}
