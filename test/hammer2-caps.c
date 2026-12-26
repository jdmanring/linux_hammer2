// SPDX-License-Identifier: BSD-3-Clause
/*
 * What a mounted volume answers to the operations a Linux program may ask of
 * a filesystem, one line each: a name and "ok", an errno or a value.  Run as
 * root by script/capabilities.sh, which holds the expected answers and runs it
 * on a tmpfs beside the volume as the reference; it judges nothing itself.  usage: hammer2-caps <directory on the volume>
 */
#define _GNU_SOURCE
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/sendfile.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/swap.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <sys/xattr.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <signal.h>
#include <sys/quota.h>
#include <linux/falloc.h>
#include <linux/fs.h>
#include <linux/fscrypt.h>
#include <linux/fsverity.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#ifndef RWF_NOAPPEND
#define RWF_NOAPPEND	0x20
#endif
#ifndef RWF_ATOMIC
#define RWF_ATOMIC	0x40
#endif
#ifndef RWF_DONTCACHE
#define RWF_DONTCACHE	0x80
#endif
#ifndef FALLOC_FL_WRITE_ZEROES
#define FALLOC_FL_WRITE_ZEROES	0x80
#endif

static char buf[1 << 20], back[1 << 20];

/* r is a system call's return: -1 prints the errno's name */
static void
say(const char *name, long r)
{
	printf("%s %s\n", name, r < 0 ? strerrorname_np(errno) : "ok");
}

static int
newfile(const char *name, size_t n)
{
	int fd = open(name, O_RDWR | O_CREAT | O_TRUNC, 0644);

	if (fd < 0 || (n && write(fd, buf, n) != (ssize_t)n)) {
		printf("setup-%s %s\n", name, strerrorname_np(errno));
		exit(2);
	}
	return (fd);
}

static void
longname(const char *name, int n)
{
	char p[600];

	memset(p, 'n', n);
	p[n] = 0;
	say(name, mknod(p, S_IFREG | 0644, 0));
	unlink(p);
}

static void
falloc(const char *name, int mode)
{
	int fd = newfile("fa", 262144);

	say(name, fallocate(fd, mode, 65536, 65536));
	close(fd);
}

static void
node(const char *name, mode_t type, dev_t dev)
{
	struct stat st;

	unlink("node");
	if (mknod("node", type | 0600, dev) < 0 || lstat("node", &st) < 0)
		say(name, -1);
	else
		printf("%s %s\n", name, (st.st_mode & S_IFMT) == type &&
		    st.st_rdev == dev ? "ok" : "wrong");
}

static void
rwf(const char *name, int fd, int wr, int flags)
{
	struct iovec v = { buf, 4096 };

	say(name, wr ? pwritev2(fd, &v, 1, 0, flags) :
	    preadv2(fd, &v, 1, 0, flags));
}

static void
stamp(const char *name, time_t sec, long nsec)
{
	struct timespec t[2] = { { sec, nsec }, { sec, nsec } };
	struct stat st;

	if (utimensat(AT_FDCWD, "f", t, 0) < 0 || stat("f", &st) < 0)
		say(name, -1);
	else
		printf("%s %lld.%09ld\n", name, (long long)st.st_mtim.tv_sec,
		    st.st_mtim.tv_nsec);
}

int
main(int argc, char **argv)
{
	struct file_clone_range cr = { 0 };
	struct {
		struct file_dedupe_range r;
		struct file_dedupe_range_info i;
	} dd = { .r = { .src_length = 65536, .dest_count = 1 } };
	struct fstrim_range tr = { .len = ~0ULL };
	struct fsverity_enable_arg va = { .version = 1, .hash_algorithm = 1,
	    .block_size = 4096 };
	struct fscrypt_policy_v1 ep = { .version = 0 };
	struct sockaddr_un un = { AF_UNIX, "s" };
	struct mount_attr ma = { 0 };
	struct statfs sf;
	struct statx sx;
	struct stat st;
	char lab[256], *m;
	int fd, d, d2, x, i, ino, w[2];
	long n;
	off_t o1, o2;
	pid_t pid;

	if (argc != 2 || chdir(argv[1]) < 0)
		return (2);
	setvbuf(stdout, NULL, _IOLBF, 0);
	umask(0);
	for (i = 0; i < (int)sizeof(buf); ++i)
		buf[i] = i * 2654435761u >> 13;
	d = open(".", O_RDONLY | O_DIRECTORY);
	fd = newfile("f", 262144);
	fsync(fd);

	/* files, names and links */
	node("node-fifo", S_IFIFO, 0);
	node("node-char", S_IFCHR, makedev(1, 3));
	node("node-block", S_IFBLK, makedev(259, 1048575));
	node("node-whiteout", S_IFCHR, makedev(0, 0));
	unlink("node");
	x = socket(AF_UNIX, SOCK_STREAM, 0);
	say("node-socket", bind(x, (struct sockaddr *)&un, sizeof(un)));
	close(x);
	longname("name-255", 255);
	longname("name-256", 256);
	longname("name-257", 257);
	memset(lab, 0, sizeof(lab));
	memset(back, 'l', 4095);
	back[4095] = 0;
	say("symlink-4095", symlink(back, "sl"));
	memset(back, 0, sizeof(back));
	n = readlink("sl", back, sizeof(back));
	printf("symlink-read %ld\n", n);
	say("link", link("f", "f2"));
	say("link-directory", mkdir("dir", 0755) < 0 ? -1 : link("dir", "dir2"));
	say("link-count", stat("f", &st) < 0 || st.st_nlink != 2 ? -1 : 0);
	newfile("a", 10);
	newfile("b", 20);
	say("rename-replace", rename("a", "b"));
	newfile("a", 10);
	say("rename-noreplace", renameat2(AT_FDCWD, "a", AT_FDCWD, "c", RENAME_NOREPLACE));
	newfile("a", 10);
	say("rename-noreplace-exists", renameat2(AT_FDCWD, "a", AT_FDCWD, "c", RENAME_NOREPLACE));
	say("rename-exchange", renameat2(AT_FDCWD, "a", AT_FDCWD, "c", RENAME_EXCHANGE));
	say("rename-whiteout", renameat2(AT_FDCWD, "a", AT_FDCWD, "c", RENAME_WHITEOUT));
	say("tmpfile", open(".", O_TMPFILE | O_RDWR, 0600));
	say("setgid-directory", chown("dir", 0, 12345) < 0 || chmod("dir", 02755) < 0 ||
	    mkdir("dir/sub", 0755) < 0 || stat("dir/sub", &st) < 0 ? -1 : 0);
	printf("setgid-inherited %s\n", st.st_gid == 12345 && (st.st_mode & S_ISGID) ? "ok" : "no");

	/* attributes */
	say("xattr-user-set", setxattr("f", "user.x", "1", 1, 0));
	say("xattr-trusted-set", setxattr("f", "trusted.x", "1", 1, 0));
	say("xattr-security-set", setxattr("f", "security.x", "1", 1, 0));
	say("xattr-get", getxattr("f", "user.x", lab, 1));
	printf("xattr-list %zd\n", listxattr("f", lab, sizeof(lab)));
	say("acl-get", getxattr("f", "system.posix_acl_access", lab, sizeof(lab)));
	say("acl-set", setxattr("f", "system.posix_acl_access", "\2\0\0\0", 4, 0));
	i = 0;
	say("flags-get", ioctl(fd, FS_IOC_GETFLAGS, &i));
	i = FS_IMMUTABLE_FL;
	say("flags-set", ioctl(fd, FS_IOC_SETFLAGS, &i));
	i = 0;
	ioctl(fd, FS_IOC_SETFLAGS, &i);
	say("project-get", ioctl(fd, FS_IOC_FSGETXATTR, back));
	stamp("time-grain", 1000000000, 123456789);
	stamp("time-before-1970", -10, 0);
	stamp("time-2500", 16725225600, 0);
	stamp("time-top", 0x7fffffffffff, 0);
	memset(&sx, 0, sizeof(sx));
	statx(AT_FDCWD, "f", 0, STATX_BASIC_STATS | STATX_BTIME | STATX_DIOALIGN |
	    STATX_WRITE_ATOMIC, &sx);
	printf("statx-btime %s\n", sx.stx_mask & STATX_BTIME ? "ok" : "no");
	printf("statx-dioalign %s\n", sx.stx_mask & STATX_DIOALIGN ? "ok" : "no");
	printf("statx-blksize %u\n", sx.stx_blksize);
	stamp("time-set", 1000000000, 0);
	n = pread(fd, back, 4096, 0);
	stat("f", &st);
	printf("atime-moves-with-read %s\n", st.st_atim.tv_sec > st.st_mtim.tv_sec ? "ok" : "no");

	/* data */
	say("open-direct", open("f", O_RDWR | O_DIRECT));
	falloc("fallocate", 0);
	falloc("fallocate-keep-size", FALLOC_FL_KEEP_SIZE);
	falloc("fallocate-punch", FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE);
	falloc("fallocate-zero", FALLOC_FL_ZERO_RANGE);
	falloc("fallocate-unshare", FALLOC_FL_UNSHARE_RANGE);
	falloc("fallocate-collapse", FALLOC_FL_COLLAPSE_RANGE);
	falloc("fallocate-insert", FALLOC_FL_INSERT_RANGE);
	falloc("fallocate-write-zeroes", FALLOC_FL_WRITE_ZEROES);
	d2 = newfile("clone", 0);
	cr.src_fd = fd;
	say("clone", ioctl(d2, FICLONERANGE, &cr));
	d2 = newfile("dedupe", 262144);
	dd.i.dest_fd = d2;
	n = ioctl(fd, FIDEDUPERANGE, &dd);
	if (n == 0 && dd.i.status < 0) {
		errno = -dd.i.status;
		n = -1;
	}
	say("dedupe-range", n);
	d2 = newfile("cfr", 0);
	o1 = o2 = 0;
	n = copy_file_range(fd, &o1, d2, &o2, 262144, 0);
	printf("copy-file-range %s\n", n == 262144 && pread(d2, back, 262144, 0) == 262144 &&
	    memcmp(buf, back, 262144) == 0 ? "ok" : n < 0 ? strerrorname_np(errno) : "wrong");
	d2 = newfile("sf", 0);
	o1 = 0;
	printf("sendfile %s\n", sendfile(d2, fd, &o1, 262144) == 262144 ? "ok" : "no");
	pipe(w);
	o1 = 0;
	printf("splice-read %s\n", splice(fd, &o1, w[1], NULL, 65536, 0) > 0 ? "ok" : "no");
	o2 = 0;
	printf("splice-write %s\n", splice(w[0], NULL, d2, &o2, 65536, 0) > 0 ? "ok" : "no");
	rwf("read-nowait", fd, 0, RWF_NOWAIT);
	rwf("read-dontcache", fd, 0, RWF_DONTCACHE);
	rwf("write-dsync", fd, 1, RWF_DSYNC);
	rwf("write-atomic", fd, 1, RWF_ATOMIC);
	rwf("write-append", d2, 1, RWF_APPEND);
	say("size-top", ftruncate(d2, 0x7fffffffffffffffLL));
	fstat(d2, &st);
	printf("size-top-is %lld\n", (long long)st.st_size);
	ftruncate(d2, 0);
	say("size-sparse-write", pwrite(d2, "x", 1, 1LL << 50));
	say("sync-file-range", sync_file_range(fd, 0, 0, SYNC_FILE_RANGE_WRITE));
	say("fdatasync", fdatasync(fd));
	say("syncfs", syncfs(fd));
	m = mmap(NULL, 65536, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	say("mmap-shared", m == MAP_FAILED ? -1 : 0);
	if (m != MAP_FAILED) {
		m[5] ^= 1;
		say("msync", msync(m, 65536, MS_SYNC));
	}
	say("mmap-sync-dax", mmap(NULL, 65536, PROT_READ | PROT_WRITE,
	    MAP_SHARED_VALIDATE | MAP_SYNC, fd, 0) == MAP_FAILED ? -1 : 0);

	/* locks, watches and leases */
	say("flock", flock(fd, LOCK_EX | LOCK_NB));
	flock(fd, LOCK_UN);
	{
		struct flock fl = { .l_type = F_WRLCK };

		say("lock-posix", fcntl(fd, F_SETLK, &fl));
		fl.l_type = F_UNLCK;
		fcntl(fd, F_SETLK, &fl);
		fl.l_type = F_WRLCK;
		say("lock-ofd", fcntl(fd, F_OFD_SETLK, &fl));
	}
	close(newfile("lease", 10));
	say("lease-write", fcntl(x = open("lease", O_RDWR), F_SETLEASE, F_WRLCK));
	fcntl(x, F_SETLEASE, F_UNLCK);
	ino = inotify_init1(IN_NONBLOCK);
	inotify_add_watch(ino, ".", IN_CREATE);
	close(newfile("watched", 1));
	say("inotify", read(ino, back, sizeof(back)));

	/* the volume */
	say("trim", ioctl(d, FITRIM, &tr));
	say("label-get", ioctl(d, FS_IOC_GETFSLABEL, lab));
	say("uuid-get", ioctl(d, FS_IOC_GETFSUUID, back));
	/* where it is served it ends the filesystem, so only this one is asked */
	fstatfs(d, &sf);
	if (sf.f_type == 0x48414d32)
		say("shutdown", ioctl(d, _IOR('X', 125, __u32), &(__u32){ 0 }));
	say("verity", ioctl(open("f", O_RDONLY), FS_IOC_ENABLE_VERITY, &va));
	say("encryption-policy", ioctl(d, FS_IOC_SET_ENCRYPTION_POLICY, &ep));
	x = newfile("swap", 1 << 20);
	for (i = 1; i < 16; ++i)
		write(x, buf, 1 << 20);
	fsync(x);
	close(x);
	system("mkswap swap > /dev/null 2>&1");
	n = swapon("swap", 0);
	say("swap-file", n);
	if (n == 0)
		swapoff("swap");
	say("quota", syscall(SYS_quotactl_fd, d,
	    QCMD(Q_GETINFO, USRQUOTA), 0, back));
	x = syscall(SYS_open_tree, AT_FDCWD, ".", OPEN_TREE_CLONE);
	pid = fork();
	if (pid == 0) {
		if (unshare(CLONE_NEWUSER) < 0)
			_exit(1);
		pause();
		_exit(0);
	}
	usleep(200000);
	snprintf(lab, sizeof(lab), "/proc/%d/uid_map", pid);
	i = open(lab, O_WRONLY);
	n = write(i, "0 100000 65536", 14);
	close(i);
	snprintf(lab, sizeof(lab), "/proc/%d/gid_map", pid);
	i = open(lab, O_WRONLY);
	n = write(i, "0 100000 65536", 14);
	close(i);
	snprintf(lab, sizeof(lab), "/proc/%d/ns/user", pid);
	ma.attr_set = MOUNT_ATTR_IDMAP;
	ma.userns_fd = open(lab, O_RDONLY);
	say("idmapped-mount", syscall(SYS_mount_setattr, x, "", AT_EMPTY_PATH, &ma, sizeof(ma)));
	kill(pid, 9);
	waitpid(pid, NULL, 0);
	statfs(".", &sf);
	printf("statfs-type 0x%lx\n", (long)sf.f_type);
	printf("statfs-bsize %ld\n", (long)sf.f_bsize);
	printf("statfs-namelen %ld\n", (long)sf.f_namelen);
	printf("statfs-ffree %ld\n", (long)sf.f_ffree);
	return (0);
}
