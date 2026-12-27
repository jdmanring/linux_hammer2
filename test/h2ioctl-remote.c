// SPDX-License-Identifier: BSD-3-Clause
/* The copyinfo[] ioctls driven past every edge of their fields.
 *
 * HAMMER2IOC_REMOTE_SCAN, _ADD, _DEL and _REP read and write the rows of
 * the volume header's copyinfo[] that the cluster's links are admitted by.
 * script/ioctl-remote.sh runs this on a guest, as root, on a mounted
 * volume with no rows: `rw` on a read-write mount, then `ro` after a
 * read-only remount.
 *
 * On a second volume it drives every writing ioctl on a device in error:
 * `errsetup` adds row "pre" and PFS PREPFS before the device fails, `err`
 * issues each writer once with arguments it would take on a healthy
 * device, and `errafter`, after a remount, reads what the media kept.
 * HAMMER2IOC_DESTROY is not among them: it is built only with
 * HAMMER2_INVARIANTS and answers EOPNOTSUPP otherwise.
 *
 * `leaseadd` and `lease` drive the rows a granted term lives in, around
 * a grant the script makes between them, and `leave` turns the last of them
 * into no master's, which takes ROOT out of its cluster.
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

	/*
	 * The lease bytes are the volume's (doc/LEASE_PROTOCOL_DESIGN.md,
	 * section 12): a row of a cluster with no row here starts at zero,
	 * and an add over it keeps what it holds, whatever userland sends.
	 */
	memset(&r, 0, sizeof(r));
	r.copyid = -1;
	r.fd = -1;
	snprintf((char *)r.copy1.path, sizeof(r.copy1.path), "lease");
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_MASTER;
	r.copy1.lease_term = 7;
	r.copy1.lease_data_term = 7;
	r.copy1.lease_flags = HAMMER2_LEASEF_HELD;
	r.copy1.lease_cut = 0x1234;
	rc = req(HAMMER2IOC_REMOTE_ADD, &r);
	id = r.copy1.copyid;
	n = rc == 0 && scan(id, &r) == 0 && r.copy1.lease_term == 0 &&
	    r.copy1.lease_data_term == 0 && r.copy1.lease_flags == 0 &&
	    r.copy1.lease_cut == 0;
	r.copyid = id;
	r.fd = -1;
	r.copy1.lease_term = 9;
	r.copy1.lease_cut = 0x5678;
	rc = req(HAMMER2IOC_REMOTE_ADD, &r);
	say("add-lease-bytes-ignored", n && rc == 0 && scan(id, &r) == 0 &&
	    r.copy1.lease_term == 0 && r.copy1.lease_cut == 0 ? 0 : 1);
	say("del-lease-row", del(id, NULL));
	say("rows-after-lease", rows());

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

/* A PFS request carrying a label and fresh identifiers. */
static int
pfsreq(unsigned long cmd, const char *name, uint32_t flags)
{
	hammer2_ioc_pfs_t pfs;
	int ufd;

	memset(&pfs, 0, sizeof(pfs));
	snprintf(pfs.name, sizeof(pfs.name), "%s", name);
	pfs.pfs_type = HAMMER2_PFSTYPE_MASTER;
	pfs.pfs_flags = flags;
	ufd = open("/dev/urandom", O_RDONLY);
	if (ufd < 0 || read(ufd, &pfs.pfs_fsid, sizeof(pfs.pfs_fsid)) !=
	    sizeof(pfs.pfs_fsid) || read(ufd, &pfs.pfs_clid,
	    sizeof(pfs.pfs_clid)) != sizeof(pfs.pfs_clid))
		return (-EBADE);
	close(ufd);
	return (ioctl(fd, cmd, &pfs) < 0 ? -errno : 0);
}

/*
 * Whether copyid 1 holds row "pre": 0 yes, 1 no.  A deleted row keeps its
 * strings and has its copyid cleared, so the copyid is read too.
 */
static int
pre_row(void)
{
	hammer2_ioc_remote_t r;

	return (scan(1, &r) == 0 && r.copy1.copyid == 1 &&
	    strcmp((char *)r.copy1.path, "pre") == 0 ? 0 : 1);
}

/* The cluster id of the PFS labelled name; 0 or the negated errno. */
static int
clid_of(const char *name, struct uuid *clid)
{
	hammer2_ioc_pfs_t pfs;

	memset(&pfs, 0, sizeof(pfs));
	snprintf(pfs.name, sizeof(pfs.name), "%s", name);
	if (ioctl(fd, HAMMER2IOC_PFS_LOOKUP, &pfs) < 0)
		return (-errno);
	*clid = pfs.pfs_clid;
	return (0);
}

/* A MASTER row at copyid (-1 picks) naming cluster clid. */
static int
addc(int copyid, const char *path, const struct uuid *clid,
    hammer2_ioc_remote_t *r)
{
	memset(r, 0, sizeof(*r));
	r->copyid = copyid;
	r->fd = -1;
	snprintf((char *)r->copy1.path, sizeof(r->copy1.path), "%s", path);
	r->copy1.remote_pfs_type = HAMMER2_PFSTYPE_MASTER;
	r->copy1.pfs_clid = *clid;
	return (req(HAMMER2IOC_REMOTE_ADD, r));
}

/* The copyid of the row holding path, or -1. */
static int
find(const char *path)
{
	hammer2_ioc_remote_t r;
	int id = 0;

	while (id >= 0) {
		if (scan(id, &r) != 0)
			return (-1);
		if (r.copy1.copyid != 0 &&
		    strcmp((char *)r.copy1.path, path) == 0)
			return (r.copy1.copyid);
		id = r.nextid;
	}
	return (-1);
}

/* Row path's lease term, or -1 when no row holds path. */
static int
term_of(const char *path)
{
	hammer2_ioc_remote_t r;
	int id = find(path);

	return (id > 0 && scan(id, &r) == 0 ? (int)r.copy1.lease_term : -1);
}

/*
 * The grant's rows (doc/LEASE_PROTOCOL_DESIGN.md, sections 2 and 12),
 * on a volume whose PFS ROOT is mounted.  `leaseadd` makes row "lease"
 * naming ROOT's cluster; the script then grants a term through the debug
 * build's lease_grant parameter, and `lease` drives the refusals that
 * keep the granted term.
 */
static void
run_leaseadd(void)
{
	hammer2_ioc_remote_t r;
	struct uuid c;

	say("lease-clid", clid_of("ROOT", &c));
	/* An enabled one would make a member of ROOT, written with no lease. */
	memset(&r, 0, sizeof(r));
	r.copyid = r.fd = -1;
	strcpy((char *)r.copy1.path, "writer");
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_MASTER;
	r.copy1.flags = DMSG_VOLF_ENABLED;
	r.copy1.pfs_clid = c;
	say("lease-add-under-writer", req(HAMMER2IOC_REMOTE_ADD, &r));
	say("lease-add", addc(-1, "lease", &c, &r));
	say("lease-add-term", term_of("lease"));
}

static void
run_lease(void)
{
	hammer2_ioc_remote_t r;
	struct uuid c, o;
	int id;

	say("lease-clid-again", clid_of("ROOT", &c));
	say("lease-row-term", term_of("lease"));
	/* The cluster's last row carries the term away: refused. */
	say("lease-del-last", del(-1, "lease"));
	say("lease-row-after-del", term_of("lease"));
	/* Another cluster written over it deletes it: refused alike. */
	memset(&o, 0x5a, sizeof(o));
	id = find("lease");
	say("lease-add-other-over", addc(id, "lease", &o, &r));
	say("lease-row-clid-kept", scan(id, &r) == 0 &&
	    memcmp(&r.copy1.pfs_clid, &c, sizeof(c)) == 0 ? 0 : 1);
	/* A second row of the cluster takes the record, term and all. */
	say("lease-add-second", addc(-1, "lease2", &c, &r));
	say("lease-second-term", term_of("lease2"));
	/* Not the last row: deleted; then the last again: refused. */
	say("lease-del-second", del(-1, "lease2"));
	say("lease-del-last-again", del(-1, "lease"));
	/* The last MASTER row is the membership: another type is refused. */
	memset(&r, 0, sizeof(r));
	r.copyid = id;
	r.fd = -1;
	strcpy((char *)r.copy1.path, "lease");
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_SLAVE;
	r.copy1.pfs_clid = c;
	say("lease-retype-last", req(HAMMER2IOC_REMOTE_ADD, &r));
	/* And a SLAVE's row beside it does not let it go. */
	r.copyid = -1;
	strcpy((char *)r.copy1.path, "slave");
	say("lease-add-slave", req(HAMMER2IOC_REMOTE_ADD, &r));
	say("lease-del-last-master", del(-1, "lease"));
	say("lease-del-slave", del(-1, "slave"));
	say("lease-row-final-term", term_of("lease"));
}

/* `leave`: the member's last MASTER row turned into no master's. */
static void
run_leave(void)
{
	hammer2_ioc_remote_t r;
	struct uuid c;

	say("leave-clid", clid_of("ROOT", &c));
	memset(&r, 0, sizeof(r));
	r.copyid = find("lease");
	r.fd = -1;
	strcpy((char *)r.copy1.path, "lease");
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_NONE;
	r.copy1.pfs_clid = c;
	say("leave-retype", req(HAMMER2IOC_REMOTE_ADD, &r));
	say("leave-term", term_of("lease"));
	/* The term stays, and no MASTER row brings the member back. */
	say("leave-del-last", del(-1, "lease"));
	say("leave-add-master", addc(-1, "back", &c, &r));
	r.copyid = find("lease");
	r.copy1.remote_pfs_type = HAMMER2_PFSTYPE_MASTER;
	say("leave-retype-back", req(HAMMER2IOC_REMOTE_ADD, &r));
	say("leave-rows-term", term_of("lease"));
}

static void
run_errsetup(void)
{
	hammer2_ioc_remote_t r;
	struct uuid c;

	/* Row "pre" names ROOT's cluster, so the script can grant on it. */
	say("setup-clid", clid_of("ROOT", &c));
	say("setup-add-pre", addc(-1, "pre", &c, &r));
	say("setup-pre-row", pre_row());
	say("setup-pfs-create", pfsreq(HAMMER2IOC_PFS_CREATE, "PREPFS", 0));
}

/* The device is in error: every writer, each on a valid request. */
static void
run_err(const char *file)
{
	hammer2_ioc_remote_t r;
	hammer2_ioc_inode_t ino;
	hammer2_ioc_bulkfree_t bfi;
	hammer2_ioc_growfs_t grow;
	int ffd;

	say("err-add", add(-1, "err", HAMMER2_PFSTYPE_MASTER, 0, &r));
	say("err-del", del(-1, "pre"));
	say("err-rep", rep(1));
	say("err-pre-row", pre_row());
	/* What memory holds after the grant refused on the marked device. */
	say("err-pre-term", term_of("pre"));
	say("err-rows", rows());
	say("err-pfs-create", pfsreq(HAMMER2IOC_PFS_CREATE, "ERRPFS", 0));
	say("err-pfs-delete", pfsreq(HAMMER2IOC_PFS_DELETE, "PREPFS", 0));
	say("err-snapshot", pfsreq(HAMMER2IOC_PFS_SNAPSHOT, "ERRSNAP",
	    HAMMER2_PFSFLAGS_NOSYNC));
	ffd = open(file, O_RDONLY);
	memset(&ino, 0, sizeof(ino));
	if (ffd < 0 || ioctl(ffd, HAMMER2IOC_INODE_GET, &ino) < 0) {
		say("err-inode-get", -errno);
	} else {
		say("err-inode-get", 0);
		ino.flags = HAMMER2IOC_INODE_FLAG_COMP;	/* the value it holds */
		say("err-inode-set", ioctl(ffd, HAMMER2IOC_INODE_SET, &ino) < 0 ?
		    -errno : 0);
	}
	if (ffd >= 0)
		close(ffd);
	memset(&bfi, 0, sizeof(bfi));
	bfi.size = 8 * 1024 * 1024;
	say("err-bulkfree", ioctl(fd, HAMMER2IOC_BULKFREE_SCAN, &bfi) < 0 ?
	    -errno : 0);
	memset(&grow, 0, sizeof(grow));
	say("err-growfs", ioctl(fd, HAMMER2IOC_GROWFS, &grow) < 0 ?
	    -errno : 0);
	say("err-growfs-modified", grow.modified);
}

/* After a remount: what the media holds. */
static void
run_errafter(void)
{
	hammer2_ioc_pfs_t pfs;
	const char *names[] = { "PREPFS", "ERRPFS", "ERRSNAP" };
	char label[32];
	int i;

	say("after-pre-row", pre_row());
	say("after-pre-term", term_of("pre"));
	say("after-rows", rows());
	for (i = 0; i < 3; i++) {
		memset(&pfs, 0, sizeof(pfs));
		snprintf(pfs.name, sizeof(pfs.name), "%s", names[i]);
		snprintf(label, sizeof(label), "after-lookup-%s", names[i]);
		say(label, ioctl(fd, HAMMER2IOC_PFS_LOOKUP, &pfs) < 0 ?
		    -errno : 0);
	}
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
	if (!(argc == 3 && (!strcmp(argv[1], "rw") || !strcmp(argv[1], "ro") ||
	    !strcmp(argv[1], "errsetup") || !strcmp(argv[1], "errafter") ||
	    !strcmp(argv[1], "leaseadd") || !strcmp(argv[1], "lease") ||
	    !strcmp(argv[1], "leave"))) &&
	    !(argc == 4 && !strcmp(argv[1], "err"))) {
		fprintf(stderr, "usage: h2ioctl-remote rw|ro|errsetup|errafter|"
		    "leaseadd|lease|leave <mount>, h2ioctl-remote err <mount> "
		    "<file>\n");
		return (2);
	}
	fd = open(argv[2], O_RDONLY);
	if (fd < 0) {
		perror(argv[2]);
		return (2);
	}
	if (!strcmp(argv[1], "rw"))
		run_rw();
	else if (!strcmp(argv[1], "ro"))
		run_ro();
	else if (!strcmp(argv[1], "errsetup"))
		run_errsetup();
	else if (!strcmp(argv[1], "err"))
		run_err(argv[3]);
	else if (!strcmp(argv[1], "leaseadd"))
		run_leaseadd();
	else if (!strcmp(argv[1], "lease"))
		run_lease();
	else if (!strcmp(argv[1], "leave"))
		run_leave();
	else
		run_errafter();
	close(fd);
	return (0);
}
