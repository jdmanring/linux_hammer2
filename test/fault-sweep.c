// SPDX-License-Identifier: BSD-3-Clause
/*
 * One change to a mounted volume with one fault in it, for
 * script/fault-sweep.sh.
 *
 *	fault-sweep io <n> <dir> <op> <key> <acks>	the op's n-th request fails
 *	fault-sweep mem <n> <dir> <op> <key> <acks>	its n-th allocation fails
 *	fault-sweep disk <n> <dir> <op> <key> <acks>	the n-th request to the disk fails,
 *						whoever asks, the syncfs included
 *	fault-sweep work <n> <dir> <op> <key> <acks>	an allocation by the module fails,
 *						in whatever task: see work()
 *	fault-sweep kill <ms> <dir> <op> <key> <acks>	the op is killed after ms
 *	fault-sweep make <count> <dir> <op> - <acks>	what the op's rounds use up
 *	fault-sweep check <n> <dir> - - <acks>		read what was answered for: all
 *						with 0, else what the last n lines name
 *
 * The fault is the kernel's /proc/self/fail-nth, which counts what this task
 * asks for of the kinds the script leaves on: requests to a disk marked
 * make-it-fail, or memory.  For "disk" it is the switch in debugfs, which
 * counts the requests of every task, and for "work" failslab's.  Every block of a file
 * holds the file's number and its own place, so that a block given to two
 * files shows in one of them whatever the order.  <acks> is a log, the last
 * line of a path counts: what an op and the syncfs(2) after it answered 0
 * for is owed, and of anything else only that it is absent or its own.
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define BLK	4096
#define SIZE	(65536 + 5 * BLK)	/* a block of the volume and a tail */
#define SMALL	(2 * BLK)
#define PATCH	(3 * BLK)	/* the one page "patch" writes again */
#define PATCHED	3		/* as a version: 2 there and 1 elsewhere */
#define MANY	150		/* files of one round: enough that a sync takes helpers */

/* What a path is owed to be; HELD is a file there with blocks of its own. */
enum kind { GONE, ANY, REG, DIR_, LNK, HELD };

struct ack {
	char path[128];
	int kind, fail;	/* owed when the op answered 0, and when not */
	uint64_t id, gen;
	long size;
	int line;
};

static const char *top, *acks;
static struct ack pend[MANY];
static int npend;
static const char *knob = "fail_make_request";

static void die(const char *);

/* One value of the kernel's switch for what fails. */
static long
attr(const char *name, long set)
{
	char p[96], v[24] = "";
	int fd, n;

	snprintf(p, sizeof(p), "/sys/kernel/debug/%s/%s", knob, name);
	if (set >= 0) {
		fd = open(p, O_WRONLY);
		n = snprintf(v, sizeof(v), "%ld", set);
		if (fd < 0 || write(fd, v, n) != n)
			die(name);
		close(fd);
	}
	memset(v, 0, sizeof(v));
	fd = open(p, O_RDONLY);
	if (fd < 0 || read(fd, v, sizeof(v) - 1) < 1)
		die(name);
	close(fd);
	return (atol(v));
}

/*
 * The kernel counts on and fails a request when the count is a multiple of
 * the interval, so with the count known the n-th from now fails where the
 * interval is the count and n.  The count is kept in a file from the boot on.
 */
static void
arm(int n)
{
	FILE *f = fopen("/tmp/fault-count", "r");
	long c = 0;

	if (f && fscanf(f, "%ld", &c) != 1)
		die("fault-count");
	if (f)
		fclose(f);
	f = fopen("/tmp/fault-count", "w");
	if (f == NULL || fprintf(f, "%ld\n", c + n) < 1 || fclose(f))
		die("fault-count");
	if (attr("probability", -1) != 0 || attr("space", 0) != 0 ||
	    attr("interval", c + n) != c + n || attr("times", 1) != 1)
		die("the switch does not take its values");
	attr("probability", 100);
}

/* Was it met?  If not, reads of our own bring the count to where it is known. */
static int
disarm(const char *dev, int n)
{
	char p[128];
	void *b;
	int fd, met = attr("times", -1) == 0;

	snprintf(p, sizeof(p), "%.*s", (int)strcspn(dev, "@"), dev);
	fd = open(p, O_RDONLY | O_DIRECT);
	if (fd < 0 || posix_memalign(&b, 4096, 4096))
		die(p);
	while (!met && attr("times", -1) != 0 && n-- > 0)
		if (pread(fd, b, 4096, 0) < 0 && errno != EIO)
			die(p);
	if (attr("times", -1) != 0)
		die("the switch counts otherwise");
	attr("probability", 0);
	free(b);
	close(fd);
	return (met);
}

/*
 * The module's allocations are counted in bytes: the one fails that goes past
 * "space".  The first round fails none and keeps what the op and its syncfs
 * took; each after it goes a hundredth of that further.  Was one met?
 */
#define WORK_ROUNDS	100
#define WORK_ALL	(1L << 30)

static void
work(int n)
{
	FILE *f = fopen("/tmp/fault-work", "r");
	long all = 0, space = WORK_ALL;

	knob = "failslab";
	if (n > 1) {
		if (f == NULL || fscanf(f, "%ld", &all) != 1)
			die("fault-work");
		space = all * (n - 2) / WORK_ROUNDS;
	}
	if (f)
		fclose(f);
	if (attr("probability", -1) != 0 || attr("interval", 1) != 1 ||
	    attr("space", space) != space || attr("times", 1) != 1)
		die("the switch does not take its values");
	attr("probability", 100);
}

static int
worked(int n)
{
	int met = attr("times", -1) == 0;
	FILE *f;

	attr("probability", 0);
	attr("times", 0);
	if (n == 1) {
		f = fopen("/tmp/fault-work", "w");
		if (f == NULL || met || fprintf(f, "%ld\n", WORK_ALL - attr("space", -1)) < 1 ||
		    fclose(f))
			die("fault-work");
	}
	return (met);
}

static void
die(const char *what)
{
	printf("sweep: %s: %s\n", what, strerror(errno));
	exit(3);
}

static const char *
at(const char *op, const char *pre, const char *key)
{
	static char buf[4][256];
	static int turn;
	char *p = buf[turn++ % 4];

	snprintf(p, sizeof(buf[0]), "%s/%s/%s%s", top, op, pre, key);
	return (p);
}

/* The i-th file of a round of "many". */
static const char *
one(const char *op, const char *k, int i)
{
	char key[32];

	snprintf(key, sizeof(key), "%s.%d", k, i);
	return (at(op, "n", key));
}

static uint64_t
idof(const char *op, const char *key)
{
	uint64_t h = 14695981039346656037u;

	for (; *op; op++)
		h = (h ^ (unsigned char)*op) * 1099511628211u;
	for (h *= 31; *key; key++)
		h = (h ^ (unsigned char)*key) * 1099511628211u;
	return (h | 1);
}

/* The bytes [from, to) of the file: its number, the place, the version. */
static int
put(int fd, uint64_t id, uint64_t gen, long from, long to)
{
	uint64_t b[BLK / 8];
	long o;
	int i;

	for (o = from; o < to; o += BLK) {
		for (i = 0; i < BLK / 8; i += 4) {
			b[i] = id;
			b[i + 1] = o;
			b[i + 2] = gen;
			b[i + 3] = id * (o + i + gen);	/* does not compress away */
		}
		errno = ENOSPC;
		if (pwrite(fd, b, BLK, o) != BLK)
			return (-1);
	}
	return (0);
}

/* 0 when each block read is the file's own; gen 0 takes any, and zeroes. */
static int
own(int fd, uint64_t id, uint64_t gen, long size)
{
	uint64_t b[BLK / 8], want;
	long o = 0;
	ssize_t n;
	int i;

	while ((n = pread(fd, b, BLK, o)) == BLK) {
		want = gen == PATCHED ? 1 + (o == PATCH) : gen;
		if (b[0] != 0 || gen != 0)
			for (i = 0; i < BLK / 8; i += 4)
				if (b[i] != id || b[i + 1] != (uint64_t)o ||
				    (want && b[i + 2] != want) ||
				    b[i + 3] != id * (o + i + b[i + 2])) {
					errno = EBADMSG;
					return (-1);
				}
		o += BLK;
	}
	if (n < 0)
		return (-1);
	errno = EBADMSG;
	return (gen && o != size ? -1 : 0);
}

static void
owe(const char *path, int kind, int fail, uint64_t id, uint64_t gen, long size)
{
	struct ack *a = &pend[npend++];

	snprintf(a->path, sizeof(a->path), "%s", path + strlen(top) + 1);
	a->kind = kind; a->fail = fail; a->id = id; a->gen = gen; a->size = size;
}

static void
settle(int good)
{
	FILE *f = fopen(acks, "a");
	int i;

	if (f == NULL)
		die(acks);
	for (i = 0; i < npend; i++)
		fprintf(f, "%s %d %llu %llu %ld\n", pend[i].path,
		    good ? pend[i].kind : pend[i].fail, (unsigned long long)pend[i].id,
		    (unsigned long long)pend[i].gen, pend[i].size);
	if (fclose(f))
		die(acks);
}

static int
fresh(const char *path, uint64_t id, long size, int sync)
{
	int fd = open(path, O_CREAT | O_EXCL | O_RDWR, 0644), r, e;

	if (fd < 0)
		return (-1);
	r = put(fd, id, 1, 0, size);
	if (r == 0 && sync)
		r = fsync(fd);
	e = errno;
	close(fd);
	errno = e;
	return (r);
}

static int
count(const char *path)
{
	DIR *d = opendir(path);
	struct dirent *e;
	int n = 0, s;

	if (d == NULL)
		return (-1);
	for (errno = 0; (e = readdir(d)) != NULL; errno = 0)
		n += e->d_name[0] != '.';
	s = errno;
	closedir(d);
	errno = s;
	return (s ? -1 : n);
}

/* What the op is about to change, noted ahead of it: 0, or 2 for no such op. */
static int
plan(const char *op, const char *k)
{
	uint64_t id = idof(op, k);
	const char *p = at(op, "p", k), *n = at(op, "n", k);
	int i;

	if (!strcmp(op, "many"))
		for (i = 0; i < MANY; i++)
			owe(one(op, k, i), REG, ANY, id + 2 * i, 1, SMALL);
	else if (!strcmp(op, "create"))
		owe(n, REG, ANY, id, 1, 0);
	else if (!strcmp(op, "save") || !strcmp(op, "after"))
		owe(n, REG, ANY, id, 1, SIZE);
	else if (!strcmp(op, "mkdir"))
		owe(n, DIR_, ANY, 0, 0, 0);
	else if (!strcmp(op, "symlink"))
		owe(n, LNK, ANY, 0, 0, 0);
	else if (!strcmp(op, "link")) {
		owe(p, REG, REG, id, 1, SIZE);
		owe(n, REG, ANY, id, 1, SIZE);
	} else if (!strcmp(op, "rename")) {
		owe(p, GONE, ANY, id, 1, SIZE);
		owe(n, REG, ANY, id, 1, SIZE);
	} else if (!strcmp(op, "unlink") || !strcmp(op, "rmdir"))
		owe(p, GONE, ANY, id, 1, SIZE);
	else if (!strcmp(op, "rewrite"))
		owe(p, REG, HELD, id, 2, SIZE);
	else if (!strcmp(op, "patch"))
		owe(p, REG, HELD, id, PATCHED, SIZE);
	else if (!strcmp(op, "append"))
		owe(p, REG, HELD, id, 1, SIZE + SMALL);
	else if (!strcmp(op, "shrink"))
		owe(p, REG, HELD, id, 1, SMALL);
	else if (!strcmp(op, "chmod"))
		owe(p, REG, REG, id, 1, SIZE);
	else if (!strcmp(op, "syncfs") || !strcmp(op, "umount"))
		owe(n, REG, ANY, id, 1, SMALL);
	else if (strcmp(op, "read") && strcmp(op, "readdir") && strcmp(op, "mount"))
		return (2);
	return (0);
}

/* Ahead of the fault: what the op needs in memory. */
static int
ready(const char *op, const char *k)
{
	if (!strcmp(op, "syncfs") || !strcmp(op, "umount"))
		return (fresh(at(op, "n", k), idof(op, k), SMALL, 0));
	return (0);
}

static int
run(const char *op, const char *k, const char *dev)
{
	uint64_t id = idof(op, k);
	const char *p = at(op, "p", k), *n = at(op, "n", k);
	int fd, r, e;

	if (!strcmp(op, "many")) {
		for (e = 0; e < MANY; e++)
			if (fresh(one(op, k, e), id + 2 * e, SMALL, 0))
				return (-1);
		return (0);
	}
	if (!strcmp(op, "create"))
		return (fresh(n, id, 0, 0));
	if (!strcmp(op, "save") || !strcmp(op, "after"))
		return (fresh(n, id, SIZE, 1));
	if (!strcmp(op, "mkdir"))
		return (mkdir(n, 0755));
	if (!strcmp(op, "symlink"))
		return (symlink("where", n));
	if (!strcmp(op, "link"))
		return (link(p, n));
	if (!strcmp(op, "rename"))
		return (rename(p, n));
	if (!strcmp(op, "unlink"))
		return (unlink(p));
	if (!strcmp(op, "rmdir"))
		return (rmdir(p));
	if (!strcmp(op, "chmod"))
		return (chmod(p, 0600));
	if (!strcmp(op, "shrink"))
		return (truncate(p, SMALL));
	if (!strcmp(op, "readdir")) {
		r = count(at(op, "", ""));
		if (r >= 0 && r != atoi(getenv("SWEEP_COUNT"))) {
			errno = EBADMSG;	/* fewer names and no error */
			return (-1);
		}
		return (r < 0 ? -1 : 0);
	}
	if (!strcmp(op, "mount"))
		return (mount(dev, top, "hammer2", 0, NULL));
	if (!strcmp(op, "umount"))
		return (umount2(top, 0));
	fd = open(!strcmp(op, "syncfs") ? top : p,
	    !strcmp(op, "syncfs") || !strcmp(op, "read") ? O_RDONLY : O_RDWR);
	if (fd < 0)
		return (-1);
	if (!strcmp(op, "syncfs"))
		r = syncfs(fd);
	else if (!strcmp(op, "read"))
		r = own(fd, id, 1, SIZE);
	else if ((r = !strcmp(op, "rewrite") ? put(fd, id, 2, 0, SIZE) :
	    !strcmp(op, "patch") ? put(fd, id, 2, PATCH, PATCH + BLK) :
	    put(fd, id, 1, SIZE, SIZE + SMALL)) == 0)
		r = fsync(fd);
	e = errno;
	close(fd);
	errno = e;
	return (r);
}

static int
check(int last)
{
	static struct ack a[40000];
	int n = 0, i, j, fd, bad = 0, owed = 0, lines = 0;
	char line[256], path[512], *q;
	struct stat st;
	FILE *f = fopen(acks, "r");
	unsigned long long id, gen;

	if (f == NULL)
		die(acks);
	while (fgets(line, sizeof(line), f)) {
		struct ack x;

		if (sscanf(line, "%127s %d %llu %llu %ld", x.path, &x.kind,
		    &id, &gen, &x.size) != 5)
			die("a line of the acks");
		x.id = id; x.gen = gen; x.line = ++lines;
		for (j = 0; j < n && strcmp(a[j].path, x.path); j++)
			;
		if (j == 40000)
			die("too many paths");
		a[j] = x;
		n += j == n;
	}
	fclose(f);
	for (i = 0; i < n; i++) {
		const char *why = NULL;

		if (last && a[i].line <= lines - last)
			continue;
		if (snprintf(path, sizeof(path), "%s/%s", top, a[i].path) >=
		    (int)sizeof(path))
			die("a path");
		owed += a[i].kind != ANY;
		if (lstat(path, &st)) {
			if (errno != ENOENT)
				why = strerror(errno);
			else if (a[i].kind != GONE && a[i].kind != ANY)
				why = "answered for and absent";
			else if (a[i].kind == ANY &&
			    (q = strstr(path, "rename/p")) != NULL) {
				q[7] = 'n';	/* refused: one name or the other */
				if (lstat(path, &st))
					why = "gone under both names";
			}
		} else if (a[i].kind == GONE)
			why = "removed and still there";
		else if ((a[i].kind == DIR_ && !S_ISDIR(st.st_mode)) ||
		    (a[i].kind == LNK && !S_ISLNK(st.st_mode)) ||
		    ((a[i].kind == REG || a[i].kind == HELD) &&
		    !S_ISREG(st.st_mode)))
			why = "of another kind";
		else if (S_ISDIR(st.st_mode)) {
			if (count(path) < 0)
				why = strerror(errno);
		} else if (S_ISREG(st.st_mode)) {
			fd = open(path, O_RDONLY);
			if (fd < 0 || own(fd, a[i].id,
			    a[i].kind == REG ? a[i].gen : 0, a[i].size))
				why = errno == EBADMSG ?
				    "holds what is not its own" : strerror(errno);
			if (fd >= 0)
				close(fd);
		}
		if (why && bad++ < 8)
			printf("bad %s: %s\n", a[i].path, why);
	}
	printf("check: paths %d owed %d bad %d\n", n, owed, bad);
	return (n == 0 ? 3 : bad != 0);
}

int
main(int argc, char **argv)
{
	const char *mode, *op, *k, *dev = getenv("SWEEP_DEV");
	int n, fd, r, e = 0, left = -1, i, status, ended = 1;
	char num[16];
	struct timespec ts;
	pid_t pid;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (argc != 7)
		return (3);
	mode = argv[1]; n = atoi(argv[2]); top = argv[3]; op = argv[4];
	k = argv[5]; acks = argv[6];
	if (!strcmp(mode, "check"))
		return (check(n));
	if (!strcmp(mode, "make")) {
		if (mkdir(at(op, "", ""), 0755))
			die(op);
		for (i = 1; i <= n; i++) {
			snprintf(num, sizeof(num), "%d", i);
			npend = 0;
			r = !strcmp(op, "rmdir") ? mkdir(at(op, "p", num), 0755) :
			    fresh(at(op, "p", num), idof(op, num), SIZE, 0);
			if (r)
				die("make");
			owe(at(op, "p", num), !strcmp(op, "rmdir") ? DIR_ : REG,
			    ANY, idof(op, num), 1, SIZE);
			settle(1);
		}
		return (0);
	}
	if (plan(op, k) || ready(op, k))
		die(op);
	if (!strcmp(mode, "io") || !strcmp(mode, "mem")) {
		fd = open("/proc/self/fail-nth", O_RDWR);
		if (fd < 0 || pwrite(fd, argv[2], strlen(argv[2]), 0) < 0)
			die("fail-nth");
		r = run(op, k, dev);
		e = r ? errno : 0;
		memset(num, 0, sizeof(num));
		if (pread(fd, num, sizeof(num) - 1, 0) < 1 || pwrite(fd, "0", 1, 0) != 1)
			die("fail-nth");
		left = atoi(num);
		ended = left != 0;		/* past the op's last request */
	} else if (!strcmp(mode, "disk") || !strcmp(mode, "work")) {
		if (!strcmp(mode, "disk"))
			arm(n);
		else
			work(n);
		r = run(op, k, dev);
		e = r ? errno : 0;
	} else if (!strcmp(mode, "kill")) {
		pid = fork();
		if (pid < 0)
			die("fork");
		if (pid == 0) {
			r = run(op, k, dev);
			_exit(r ? errno : 0);
		}
		ts.tv_sec = n / 1000;
		ts.tv_nsec = n % 1000 * 1000000L;
		nanosleep(&ts, NULL);
		kill(pid, SIGKILL);
		if (waitpid(pid, &status, 0) != pid)
			die("wait");
		ended = WIFEXITED(status);
		e = ended ? WEXITSTATUS(status) : EINTR;
	} else
		return (3);
	/* The volume is asked to save it; a mount that is gone cannot be. */
	r = 0;
	if (strcmp(op, "umount") && strcmp(op, "mount")) {
		fd = open(top, O_RDONLY);
		r = fd < 0 || syncfs(fd) ? errno : 0;
	}
	if (!strcmp(mode, "disk"))
		ended = !disarm(dev, n);
	else if (!strcmp(mode, "work"))
		ended = !worked(n);
	settle(e == 0 && r == 0 && strcmp(op, "umount"));
	printf("%s %s %d: answer %d sync %d %s\n", mode, op, n, e, r,
	    ended ? "over" : "met");
	return (ended ? 1 : 0);
}
