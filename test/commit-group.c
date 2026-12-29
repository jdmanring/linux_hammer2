// SPDX-License-Identifier: BSD-3-Clause
/*
 * The guest's half of script/commit-group.sh: changes of files, each made
 * durable by one fsync(2) and then acknowledged by number, beside tasks that
 * create files without end, and the reading of what was acknowledged.
 *
 *   commit-group prep  <dir> <items>   the files the changes start from
 *   commit-group run   <dir> <items> <savers> <creators>
 *                                      <savers> tasks for each case below and
 *                                      <creators> that only create; ends when
 *                                      it is killed
 *   commit-group check <dir>           reads "<case> <number>" lines and looks
 *                                      for each by name and content
 *
 *   new     a new file in an old directory, fsync of the file
 *   deep    a new file three new directories down, fsync of the file
 *   move    an old file renamed into another directory, fsync of the file
 *   over    an old file renamed over another, fsync of the file
 *   link    a second name in another directory, fsync of the file
 *   names   three new files, fsync of their directory
 *   append  100 bytes at the end of an old file, fsync of the file
 *   dirren  an old directory renamed into another, 100 bytes at the end of
 *           the file in it, fsync of the file. Nobody asked for the rename, so
 *           the file may be under either name, but must be whole and under one.
 *
 * A file's bytes follow from its case and number, so a file with another's
 * content is seen.  Everything is below <dir>, which must not be the root of
 * the PFS: every commit writes the root, asked or not.
 *
 * run prints "ack <case> <number> ." once an fsync has returned 0, each line
 * by one write(2), "stopped" with the errno when a call fails, "spent <case>"
 * when the old files are used up, and ten times a second "made <n> .", the
 * inodes made less those removed.  prep ends with the same line.  check
 * exits 1 when an item is not as it was acknowledged.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

#define TAIL	100	/* bytes an append adds */
#define LOADDIRS 64	/* directories of one creating task, a group each */
#define LOADRUN	256	/* files it makes in one before it goes to the next */
#define LOADMAX	60000	/* files it makes at most: the image must stay readable */
#define PATHS	64
#define SHOWN	5	/* items of a case printed when they are wrong */

enum { NEW, DEEP, MOVE, OVER, LINK, NAMES, APPEND, DIRREN, NCASE };
static const char *const cases[NCASE] = {
	"new", "deep", "move", "over", "link", "names", "append", "dirren"
};
static const char *const dirs[] = {
	"new", "deep", "movefrom", "moveto", "overfrom", "overto", "linkfrom",
	"linkto", "names", "append", "dirfrom", "dirto", "load"
};
static atomic_long *made;

static void
stop_at(int line, const char *what, int k)
{
	dprintf(1, "stopped %s %d at line %d: %s\n", what, k, line, strerror(errno));
	_exit(1);
}
#define stop(what, k)	stop_at(__LINE__, what, k)

/* 100 bytes stay in the inode, 3,100 and more take a block. */
static int
size(int k)
{
	return (100 + k % 4 * 3000);
}

static void
fill(char *buf, int c, int k, int len)
{
	int i;

	for (i = 0; i < len; i++)
		buf[i] = '!' + (c * 13 + k * 31 + i / 64 * 7 + i) % 94;
}

/* Bytes (from) to (to) of case (c), item (k), at the end of the file. */
static void
put(const char *path, int c, int k, int from, int to, int save)
{
	char buf[16384];
	int fd;

	fill(buf, c, k, to);
	if ((fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644)) < 0 ||
	    write(fd, buf + from, to - from) != to - from ||
	    (save && fsync(fd) != 0) || close(fd) != 0)
		stop(path, k);
	if (from == 0)
		atomic_fetch_add(made, 1);
}

static void
save(const char *path, int k)
{
	int fd = open(path, O_RDONLY);

	if (fd < 0 || fsync(fd) != 0 || close(fd) != 0)
		stop(path, k);
}

static void
commit(void)
{
	int fd = open(".", O_RDONLY);

	if (fd < 0 || syncfs(fd) != 0 || close(fd) != 0)
		stop("syncfs", 0);
}

static void
makedir(const char *path, int k)
{
	if (mkdir(path, 0755) != 0)
		stop(path, k);
	atomic_fetch_add(made, 1);
}

static void
prep(int items)
{
	char a[PATHS];
	size_t i;
	int k;

	for (i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
		makedir(dirs[i], 0);
	for (k = 0; k < items; k++) {
		snprintf(a, sizeof(a), "movefrom/f%d", k);
		put(a, MOVE, k, 0, size(k), 0);
		snprintf(a, sizeof(a), "overfrom/f%d", k);
		put(a, OVER, k, 0, size(k), 0);
		snprintf(a, sizeof(a), "overto/f%d", k);
		put(a, NCASE, k, 0, size(k), 0);
		snprintf(a, sizeof(a), "linkfrom/f%d", k);
		put(a, LINK, k, 0, size(k), 0);
		snprintf(a, sizeof(a), "append/f%d", k);
		put(a, APPEND, k, 0, size(k), 0);
		snprintf(a, sizeof(a), "dirfrom/d%d", k);
		makedir(a, k);
		snprintf(a, sizeof(a), "dirfrom/d%d/f", k);
		put(a, DIRREN, k, 0, size(k), 0);
	}
}

static void
change(int c, int k)
{
	char a[PATHS], b[PATHS];
	int i;

	switch (c) {
	case NEW:
		snprintf(a, sizeof(a), "new/f%d", k);
		put(a, c, k, 0, size(k), 1);
		break;
	case DEEP:
		snprintf(a, sizeof(a), "deep/d%d", k);
		makedir(a, k);
		snprintf(a, sizeof(a), "deep/d%d/a", k);
		makedir(a, k);
		snprintf(a, sizeof(a), "deep/d%d/a/b", k);
		makedir(a, k);
		snprintf(a, sizeof(a), "deep/d%d/a/b/f", k);
		put(a, c, k, 0, size(k), 1);
		break;
	case MOVE:
	case OVER:
		snprintf(a, sizeof(a), "%sfrom/f%d", cases[c], k);
		snprintf(b, sizeof(b), "%sto/f%d", cases[c], k);
		if (rename(a, b) != 0)
			stop(a, k);
		if (c == OVER)
			atomic_fetch_sub(made, 1);
		save(b, k);
		break;
	case LINK:
		snprintf(a, sizeof(a), "linkfrom/f%d", k);
		snprintf(b, sizeof(b), "linkto/f%d", k);
		if (link(a, b) != 0)
			stop(a, k);
		save(a, k);
		break;
	case NAMES:
		for (i = 0; i < 3; i++) {
			snprintf(a, sizeof(a), "names/f%d.%d", k, i);
			put(a, c, k, 0, 0, 0);
		}
		save("names", k);
		break;
	case APPEND:
		snprintf(a, sizeof(a), "append/f%d", k);
		put(a, c, k, size(k), size(k) + TAIL, 1);
		break;
	case DIRREN:
		snprintf(a, sizeof(a), "dirfrom/d%d", k);
		snprintf(b, sizeof(b), "dirto/d%d", k);
		if (rename(a, b) != 0)
			stop(a, k);
		snprintf(b, sizeof(b), "dirto/d%d/f", k);
		put(b, c, k, size(k), size(k) + TAIL, 1);
		break;
	}
}

static void
saver(int c, int k, int step, int items)
{
	for (;; k += step) {
		if (k >= items && c != NEW && c != DEEP && c != NAMES) {
			dprintf(1, "spent %s\n", cases[c]);
			for (;;)
				pause();
		}
		change(c, k);
		dprintf(1, "ack %s %d .\n", cases[c], k);
	}
}

static void
creator(int t)
{
	char a[PATHS];
	int n, fd;

	for (n = 0; n < LOADMAX; n++) {
		snprintf(a, sizeof(a), "load/t%d-%d/f%d", t,
		    n / LOADRUN % LOADDIRS, n);
		if ((fd = open(a, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0 ||
		    close(fd) != 0)
			stop(a, n);
		atomic_fetch_add(made, 1);
	}
	for (;;)
		pause();
}

static void
run(int items, int savers, int creators)
{
	char a[PATHS];
	int c, i, t;

	/* On the media before the first file, so each is a group of its own. */
	for (t = 0; t < creators; t++)
		for (i = 0; i < LOADDIRS; i++) {
			snprintf(a, sizeof(a), "load/t%d-%d", t, i);
			makedir(a, i);
		}
	commit();
	for (i = 0; i < NCASE * savers + creators; i++) {
		c = i / savers;
		switch (fork()) {
		case -1:
			stop("fork", i);
			break;
		case 0:
			prctl(PR_SET_PDEATHSIG, SIGKILL);
			if (c < NCASE)
				saver(c, i % savers, savers, items);
			creator(i - NCASE * savers);
		}
	}
	for (;;) {
		dprintf(1, "made %ld .\n", atomic_load(made));
		usleep(100000);
	}
}

/* NULL when the file holds the first (len) bytes of its item and no more. */
static const char *
wrong(const char *path, int c, int k, int len)
{
	static char want[16384], got[16384];
	ssize_t n;
	int fd;

	if ((fd = open(path, O_RDONLY)) < 0)
		return (strerror(errno));
	n = read(fd, got, sizeof(got));
	if (n < 0) {
		close(fd);
		return (strerror(errno));
	}
	close(fd);
	fill(want, c, k, len);
	if (n != len)
		return ("another size");
	return (memcmp(want, got, len) ? "another content" : NULL);
}

static int
gone(const char *path)
{
	struct stat st;

	return (lstat(path, &st) != 0 && errno == ENOENT);
}

static const char *
look(int c, int k, int *under)
{
	struct stat sa, sb;
	char a[PATHS], b[PATHS];
	const char *why;
	int i;

	switch (c) {
	case NEW:
		snprintf(a, sizeof(a), "new/f%d", k);
		return (wrong(a, c, k, size(k)));
	case DEEP:
		snprintf(a, sizeof(a), "deep/d%d/a/b/f", k);
		return (wrong(a, c, k, size(k)));
	case MOVE:
	case OVER:
		snprintf(a, sizeof(a), "%sfrom/f%d", cases[c], k);
		snprintf(b, sizeof(b), "%sto/f%d", cases[c], k);
		if ((why = wrong(b, c, k, size(k))) != NULL)
			return (why);
		return (gone(a) ? NULL : "the old name is there too");
	case LINK:
		snprintf(a, sizeof(a), "linkfrom/f%d", k);
		snprintf(b, sizeof(b), "linkto/f%d", k);
		if ((why = wrong(a, c, k, size(k))) != NULL ||
		    (why = wrong(b, c, k, size(k))) != NULL)
			return (why);
		if (stat(a, &sa) != 0 || stat(b, &sb) != 0)
			return (strerror(errno));
		return (sa.st_ino == sb.st_ino && sa.st_nlink == 2 ? NULL :
		    "not one file with two links");
	case NAMES:
		for (i = 0; i < 3; i++) {
			snprintf(a, sizeof(a), "names/f%d.%d", k, i);
			if ((why = wrong(a, c, k, 0)) != NULL)
				return (why);
		}
		return (NULL);
	case APPEND:
		snprintf(a, sizeof(a), "append/f%d", k);
		return (wrong(a, c, k, size(k) + TAIL));
	default:
		snprintf(a, sizeof(a), "dirfrom/d%d", k);
		snprintf(b, sizeof(b), "dirto/d%d", k);
		i = gone(a);
		if (i == gone(b))
			return (i ? "neither name is there" :
			    "both names are there");
		under[i]++;
		snprintf(a, sizeof(a), "dir%s/d%d/f", i ? "to" : "from", k);
		return (wrong(a, c, k, size(k) + TAIL));
	}
}

static int
check(void)
{
	int n[NCASE] = { 0 }, bad[NCASE] = { 0 }, under[2] = { 0, 0 };
	int c, k, all = 0, allbad = 0;
	const char *why;
	char name[16];

	while (scanf("%15s %d", name, &k) == 2) {
		for (c = 0; c < NCASE && strcmp(name, cases[c]) != 0; c++)
			;
		if (c == NCASE) {
			fprintf(stderr, "no case %s\n", name);
			return (2);
		}
		n[c]++;
		if ((why = look(c, k, under)) != NULL && bad[c]++ < SHOWN)
			printf("BAD %s %d: %s\n", cases[c], k, why);
	}
	for (c = 0; c < NCASE; c++) {
		printf("case %s checked %d bad %d\n", cases[c], n[c], bad[c]);
		all += n[c];
		allbad += bad[c];
	}
	printf("dirren under the old name %d, the new %d\n", under[0], under[1]);
	printf("checked %d\n", all);
	return (allbad != 0);
}

int
main(int argc, char **argv)
{
	int items = argc > 3 ? atoi(argv[3]) : 0;

	made = mmap(NULL, sizeof(*made), PROT_READ | PROT_WRITE,
	    MAP_SHARED | MAP_ANONYMOUS, -1, 0);
	if (made == MAP_FAILED || argc < 3 || chdir(argv[2]) != 0) {
		perror(argc < 3 ? "commit-group: arguments" : argv[2]);
		return (2);
	}
	if (strcmp(argv[1], "check") == 0)
		return (check());
	if (strcmp(argv[1], "prep") == 0 && argc == 4 && items > 0) {
		prep(items);
		commit();
		printf("made %ld .\n", atomic_load(made));
		return (0);
	}
	if (strcmp(argv[1], "run") == 0 && argc == 6 && items > 0 &&
	    atoi(argv[4]) > 0 && atoi(argv[5]) >= 0)
		run(items, atoi(argv[4]), atoi(argv[5]));
	fprintf(stderr, "commit-group: prep, run or check; see the source\n");
	return (2);
}
