// SPDX-License-Identifier: BSD-3-Clause
/* The file-handle surface: name_to_handle_at(2) and open_by_handle_at(2).
 *
 * These two syscalls drive a filesystem's export_operations table, and they
 * need no nfsd: name_to_handle_at() calls ->encode_fh, open_by_handle_at()
 * calls ->fh_to_dentry and, for a directory, the reconnect path that calls
 * ->get_parent.  So a mount with a correct table answers both and a mount
 * with no table answers neither.
 *
 * What this does NOT drive, so the reading is not read as more than it is:
 * ->fh_to_parent, and the acceptance callback nfsd uses.  The handles here
 * are connectable, which sets HANDLE_CHECK_SUBTREE (fs/fhandle.c), so
 * vfs_dentry_acceptable walks up from the decoded dentry and accepts only
 * inside the mount directory the handle was opened by.  The decode goes
 * through d_obtain_alias, which returns a cached dentry for the inode when
 * one exists.  This program never drops the cache and creates each file
 * just before encoding it, so the decode gets the create's connected
 * dentry back and the walk accepts it at once.  On a cold cache the dentry
 * would be disconnected, the walk would reject it, no alias would exist,
 * and the decode would fall to ->fh_to_parent; that is what a
 * subtree-checked nfsd export builds and script/nfsd-export.sh measures.
 * So the regular-file checks below prove the decode returns the object the
 * handle names, not that a refusal path ran.
 *
 * The failure this exists to catch is a handle that opens the WRONG object.
 * "The open succeeded" is satisfied by a decoder that ignores the inode
 * number and hands back any inode, and by a decoder whose length guard is
 * off by one, so the positive checks are paired with a control that says
 * which object came back:
 *
 *   - two files with different contents are encoded and reopened, and each
 *     must read its own bytes and report its own st_ino;
 *   - a handle whose inode number has a bit flipped must be REFUSED, not
 *     resolved to a neighbour;
 *   - a handle for a file that is unlinked must go stale, and a file
 *     created after it must not be reachable through it.
 *
 * The directory check is the only one that forces ->get_parent to run: a
 * directory dentry from d_obtain_alias() is DCACHE_DISCONNECTED, so the
 * kernel reconnects it, and a ->get_parent that returned NULL would be a
 * kernel oops here rather than a failed check.
 *
 * Every line is prefixed, and the last two are the counts the gate reads:
 *
 *     fh-ok <what>          a check that passed
 *     fh-fail <what>        a check that failed
 *     fh-checks <n>         how many checks ran
 *     fh-failures <n>       how many failed
 *     fh-decode-enomem ok | fail <why> | skip <why>
 *
 * The last line is one more reading and not one of the counted checks,
 * since it needs a kernel built with failslab: a decode whose inode
 * allocation fails must answer ENOMEM.  See decode_enomem() below.
 *
 * The prefix is what lets the gate do no quoting.  This runs inside a
 * single-quoted ssh command, where a quote ends the string early and hands
 * the rest of the script to this machine instead of the guest, so the guest
 * side prints what it is given and counts nothing itself.
 *
 * Usage: hammer2-fh <writable-mount-dir>.  It makes its own files under the
 * directory and removes them.
 *
 * Two more forms carry a handle across a change of the volume under it:
 * hammer2-fh -s <out> <file>... keeps the files' handles, and
 * hammer2-fh -o <mount-dir> <in> opens each and prints "fh-kept <n> opened
 * <n> stale <n>" and a "fh-opened <number>" line for each that opens.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/syscall.h>

/* From <linux/fcntl.h>, a stable ABI; a libc older than the syscall has
 * neither the op nor these, so both are spelled here rather than assumed. */
#ifndef AT_HANDLE_CONNECTABLE
#define AT_HANDLE_CONNECTABLE	0x002
#endif
#ifndef MAX_HANDLE_SZ
#define MAX_HANDLE_SZ		128
#endif

/* FILEID_INO64_GEN / FILEID_INO64_GEN_PARENT, the types the port encodes. */
#define FILEID_INO64_GEN		0x81
#define FILEID_INO64_GEN_PARENT		0x82

static int checks, failures;

static void
ok(const char *what)
{
	printf("fh-ok %s\n", what);
	checks++;
}

static void
fail(const char *what)
{
	printf("fh-fail %s\n", what);
	checks++;
	failures++;
}

static struct file_handle *
fh_alloc(void)
{
	struct file_handle *h;

	h = malloc(sizeof(*h) + MAX_HANDLE_SZ);
	if (h == NULL)
		exit(2);
	memset(h, 0, sizeof(*h) + MAX_HANDLE_SZ);
	h->handle_bytes = MAX_HANDLE_SZ;
	return (h);
}

static int
fh_encode(int dirfd, const char *name, struct file_handle *h)
{
	int mnt_id = 0;

	/*
	 * mount_id is not optional: name_to_handle_at(2) put_user()s the
	 * mount id through it on every call and returns EFAULT for a NULL,
	 * whether or not the caller wants the value.
	 */
	return (name_to_handle_at(dirfd, name, h, &mnt_id,
	    AT_HANDLE_CONNECTABLE));
}

/* Read a whole small file and return its length, or -1. */
static long
slurp(int fd, char *buf, size_t n)
{
	long got = read(fd, buf, n);

	return (got);
}

static int
put_str(const char *path, const char *s)
{
	ssize_t n = (ssize_t)strlen(s);
	int fd, r;

	fd = open(path, O_WRONLY);
	if (fd < 0)
		return (-1);
	r = write(fd, s, n) == n ? 0 : -1;
	close(fd);
	return (r);
}

/*
 * A decode that cannot allocate its inode answers ENOMEM.  The port's
 * decoder once returned that errno to exportfs as a positive pointer,
 * which is not an error to IS_ERR() and was used as a dentry, so the
 * unfixed module does not fail this reading: the kernel faults in
 * open_by_handle_at(2), the process dies there, and the gate finds no
 * count lines.
 *
 * failslab fails the allocation: on the VFS's inode cache alone
 * (cache-filter), for this task alone (task-filter), once, sleeping
 * allocations included.  The cache is dropped first so the decode has
 * to allocate; if the open succeeds the inode was still cached and
 * nothing was driven, which is a skip and not a pass.
 */
#define FAILSLAB	"/sys/kernel/debug/failslab/"
#define INODE_SLAB	"/sys/kernel/slab/inode_cache/failslab"

static void
decode_enomem(int mfd, const char *dir)
{
	struct file_handle *h;
	char path[4096];
	int fd, e, driven = 0;

	if (access(FAILSLAB "task-filter", W_OK) != 0 ||
	    access(INODE_SLAB, W_OK) != 0) {
		printf("fh-decode-enomem skip no failslab on this kernel\n");
		return;
	}
	snprintf(path, sizeof(path), "%s/g", dir);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	h = fh_alloc();
	if (fd < 0 || fh_encode(mfd, "g", h) != 0) {
		printf("fh-decode-enomem skip no handle to decode\n");
		goto out;
	}
	close(fd);
	fd = -1;
	sync();
	put_str("/proc/sys/vm/drop_caches", "2");
	if (put_str(FAILSLAB "cache-filter", "Y") != 0 ||
	    put_str(FAILSLAB "task-filter", "Y") != 0 ||
	    put_str(FAILSLAB "ignore-gfp-wait", "N") != 0 ||
	    put_str(FAILSLAB "verbose", "0") != 0 ||
	    put_str(FAILSLAB "interval", "1") != 0 ||
	    put_str(FAILSLAB "probability", "100") != 0 ||
	    put_str(FAILSLAB "times", "1") != 0 ||
	    put_str(INODE_SLAB, "1") != 0 ||
	    put_str("/proc/self/make-it-fail", "1") != 0) {
		printf("fh-decode-enomem skip failslab could not be set\n");
	} else {
		fd = open_by_handle_at(mfd, h, O_RDONLY);
		e = errno;
		driven = 1;
	}
	put_str("/proc/self/make-it-fail", "0");
	put_str(INODE_SLAB, "0");
	put_str(FAILSLAB "probability", "0");
	put_str(FAILSLAB "task-filter", "N");
	put_str(FAILSLAB "cache-filter", "N");
	if (!driven)
		;
	else if (fd >= 0)
		printf("fh-decode-enomem skip the inode was still cached\n");
	else if (e == ENOMEM)
		printf("fh-decode-enomem ok\n");
	else
		printf("fh-decode-enomem fail errno %d where ENOMEM is wanted\n",
		    e);
out:
	if (fd >= 0)
		close(fd);
	unlink(path);
	free(h);
}

/*
 * A record is the file_handle and its whole buffer; see fh_alloc().  Two a
 * file, its own and the one that names its parent, a subtree-checked export's.
 */
#ifndef AT_HANDLE_CONNECTABLE
#define AT_HANDLE_CONNECTABLE	0x002
#endif

static int
keep(int argc, char **argv)
{
	int i, id, fd = open(argv[2], O_WRONLY | O_CREAT | O_TRUNC, 0600);
	size_t n = sizeof(struct file_handle) + MAX_HANDLE_SZ;

	for (i = 6; fd >= 0 && i < 2 * argc; i++) {
		struct file_handle *h = fh_alloc();

		if (name_to_handle_at(AT_FDCWD, argv[i / 2], h, &id,
		    i % 2 ? AT_HANDLE_CONNECTABLE : 0) != 0 ||
		    write(fd, h, n) != (ssize_t)n) {
			perror(argv[i / 2]);
			return (1);
		}
		free(h);
	}
	return (fd < 0 || close(fd) != 0);
}

/*
 * The mount is reached as the working directory: with a cluster's link
 * ended, an open of its root asks the peer and is refused, and a path walk
 * is not.
 */
static int
reopen(const char *mnt, const char *in)
{
	int f, kept = 0, opened = 0, stale = 0;
	int fd = open(in, O_RDONLY);
	struct file_handle *h = fh_alloc();
	size_t n = sizeof(*h) + MAX_HANDLE_SZ;
	struct stat st;

	if (fd < 0 || chdir(mnt) != 0) {
		perror(mnt);
		return (2);
	}
	while (read(fd, h, n) == (ssize_t)n) {
		kept++;
		f = open_by_handle_at(AT_FDCWD, h, O_RDONLY);
		if (f >= 0 && fstat(f, &st) == 0) {
			printf("fh-opened %llu\n", (unsigned long long)st.st_ino);
			opened++;
			close(f);
		} else if (f < 0 && errno == ESTALE)
			stale++;
	}
	printf("fh-kept %d opened %d stale %d\n", kept, opened, stale);
	return (0);
}

int
main(int argc, char **argv)
{
	char pat_a[4096], buf[4096];
	struct file_handle *ha, *hb, *hdir, *hbad;
	int mfd, fd, i;
	long n;
	char path[4096];

	if (argc > 3 && strcmp(argv[1], "-s") == 0)
		return (keep(argc, argv));
	if (argc == 4 && strcmp(argv[1], "-o") == 0)
		return (reopen(argv[2], argv[3]));
	if (argc < 2) {
		fprintf(stderr, "usage: %s <mount-dir>\n", argv[0]);
		return (2);
	}
	snprintf(path, sizeof(path), "%s", argv[1]);
	if (mkdir(path, 0777) != 0 && errno != EEXIST) {
		perror("mkdir");
		return (2);
	}

	memset(pat_a, 'A', sizeof(pat_a));
	for (i = 0; i < (int)sizeof(pat_a); i++)
		buf[i] = 'B';

	/* Two files whose contents are distinct and known. */
	snprintf(path, sizeof(path), "%s/a", argv[1]);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { perror("open a"); return (2); }
	write(fd, pat_a, sizeof(pat_a));
	close(fd);
	snprintf(path, sizeof(path), "%s/b", argv[1]);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd < 0) { perror("open b"); return (2); }
	write(fd, buf, 2048);
	close(fd);

	mfd = open(argv[1], O_RDONLY | O_DIRECTORY);
	if (mfd < 0) { perror("open mount"); return (2); }

	ha = fh_alloc();
	hb = fh_alloc();

	/*
	 * A buffer too short for the parent form must be REFUSED with the
	 * size needed, not answered with the shorter type.  The shorter type
	 * carries no parent, so a subtree-checked export cannot reconnect
	 * the handle and the caller believes it holds a connectable one.  It
	 * is reachable: handle_bytes is the caller's, up to MAX_HANDLE_SZ.
	 * Before the encoder refused here, 12, 16 and 20 bytes all returned
	 * a 0x10081 handle with no parent instead of EOVERFLOW.
	 */
	{
		struct file_handle *hs = fh_alloc();
		int mnt_id = 0;
		int rc;

		hs->handle_bytes = 16;	/* under the 24 the parent form needs */
		rc = name_to_handle_at(mfd, "a", hs, &mnt_id,
		    AT_HANDLE_CONNECTABLE);
		if (rc != 0 && errno == EOVERFLOW &&
		    hs->handle_bytes == 24)
			ok("a short buffer is refused with the size needed");
		else
			fail("a short buffer is refused with the size needed");
		free(hs);
	}

	/* (a) encode and reopen a regular file, and read its bytes back. */
	if (fh_encode(mfd, "a", ha) != 0) {
		fail("encode a regular file");
	} else if ((ha->handle_type & 0xff) != FILEID_INO64_GEN_PARENT) {
		/* A connectable non-directory carries its parent. */
		fail("a file encodes as the parent form");
	} else {
		ok("encode a regular file");
		fd = open_by_handle_at(mfd, ha, O_RDONLY);
		if (fd < 0) {
			fail("reopen a regular file by handle");
		} else {
			n = slurp(fd, buf, sizeof(buf));
			if (n == (long)sizeof(pat_a) &&
			    memcmp(buf, pat_a, sizeof(pat_a)) == 0)
				ok("the reopened file reads its own bytes");
			else
				fail("the reopened file reads its own bytes");
			close(fd);
		}
	}

	/* The contrast: b's handle must open b, not a.  A decoder that
	 * ignores the inode number makes these two agree. */
	if (fh_encode(mfd, "b", hb) != 0) {
		fail("encode a second file");
	} else {
		int fa = open_by_handle_at(mfd, ha, O_RDONLY);
		int fb = open_by_handle_at(mfd, hb, O_RDONLY);

		if (fa < 0 || fb < 0) {
			fail("both handles reopen");
		} else {
			struct stat sa, sb;

			fstat(fa, &sa);
			fstat(fb, &sb);
			if (sa.st_ino != sb.st_ino &&
			    sa.st_size != sb.st_size)
				ok("the two handles open two different files");
			else
				fail("the two handles open two different files");
		}
		if (fa >= 0) close(fa);
		if (fb >= 0) close(fb);
	}

	/* (c) the negative control: a forged handle is refused. */
	if (ha->handle_bytes >= 12) {
		hbad = fh_alloc();
		memcpy(hbad, ha, sizeof(*ha) + ha->handle_bytes);
		/* Flip a bit in the middle of the 64-bit inode number. */
		hbad->f_handle[3] ^= 0x40;
		fd = open_by_handle_at(mfd, hbad, O_RDONLY);
		if (fd < 0)
			ok("a forged handle is refused");
		else {
			fail("a forged handle is refused");
			close(fd);
		}
		free(hbad);
	}

	/* (d) a directory handle reopens and lists: this runs get_parent. */
	hdir = fh_alloc();
	if (fh_encode(mfd, ".", hdir) != 0) {
		fail("encode a directory");
	} else {
		int dfd = open_by_handle_at(mfd, hdir, O_RDONLY | O_DIRECTORY);

		if (dfd < 0) {
			fail("reopen a directory by handle");
		} else {
			char dbuf[4096];
			long dn = syscall(SYS_getdents64, dfd, dbuf,
			    sizeof(dbuf));

			if (dn > 0)
				ok("a directory handle reopens and lists");
			else
				fail("a directory handle reopens and lists");
			close(dfd);
		}
	}

	/* (b) unlink: the handle goes stale, and a later file does not
	 * answer for it.  A non-recycling inode allocator is the claim. */
	snprintf(path, sizeof(path), "%s/c", argv[1]);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		struct file_handle *hc = fh_alloc();

		close(fd);
		if (fh_encode(mfd, "c", hc) == 0) {
			unsigned int saved = hc->handle_bytes;
			unsigned char savedb[24];

			memcpy(savedb, hc->f_handle,
			    saved < 24 ? saved : 24);
			unlink(path);
			fd = open_by_handle_at(mfd, hc, O_RDONLY);
			if (fd < 0)
				ok("a handle to a removed file is refused");
			else {
				fail("a handle to a removed file is refused");
				close(fd);
			}
			/* Create a new file and confirm it is not reachable
			 * through the stale handle's number. */
			snprintf(path, sizeof(path), "%s/d", argv[1]);
			fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
			if (fd >= 0) {
				struct stat sd;

				close(fd);
				fstatat(mfd, "d", &sd, 0);
				memcpy(hc->f_handle, savedb,
				    saved < 24 ? saved : 24);
				hc->handle_bytes = saved;
				fd = open_by_handle_at(mfd, hc, O_RDONLY);
				if (fd < 0) {
					ok("a new file does not answer a stale handle");
				} else {
					struct stat sf;

					fstat(fd, &sf);
					if (sf.st_ino != sd.st_ino)
						ok("a new file does not answer a stale handle");
					else
						fail("a new file does not answer a stale handle");
					close(fd);
				}
			}
		}
		free(hc);
	}

	/* (e) rename: a handle taken before the move still opens it. */
	snprintf(path, sizeof(path), "%s/e", argv[1]);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0) {
		struct file_handle *he = fh_alloc();
		char p2[4096];

		write(fd, pat_a, sizeof(pat_a));
		close(fd);
		if (fh_encode(mfd, "e", he) == 0) {
			snprintf(p2, sizeof(p2), "%s/f", argv[1]);
			if (rename(path, p2) == 0) {
				fd = open_by_handle_at(mfd, he, O_RDONLY);
				if (fd >= 0) {
					n = slurp(fd, buf, sizeof(buf));
					if (n == (long)sizeof(pat_a) &&
					    memcmp(buf, pat_a, sizeof(pat_a)) == 0)
						ok("a handle survives a rename");
					else
						fail("a handle survives a rename");
					close(fd);
				} else {
					fail("a handle survives a rename");
				}
			}
		}
		free(he);
	}

	printf("fh-checks %d\n", checks);
	printf("fh-failures %d\n", failures);
	fflush(stdout);
	decode_enomem(mfd, argv[1]);
	free(ha);
	free(hb);
	free(hdir);
	close(mfd);
	return (failures ? 1 : 0);
}
