// SPDX-License-Identifier: BSD-3-Clause
/*
 * compress-save <dir> <shadow dir> <seed> save|bulk: writes to four files
 * that compress, in every order, and the bytes they must then have.
 *
 * save: text of some lines to some pages goes to the end of a file, over its
 * last blocks, or the file is cut, and most of these are followed by an fsync
 * or by a writeback nobody waits for.  bulk: runs of up to 2 MiB, by write or
 * through a mapping, with nothing asked for; the caller syncs meanwhile.
 * The bytes the files must have go to the shadow directory.
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#define FILES	4
#define MAX	(16L << 20)

static char want[FILES][MAX], text[(16L << 20) + 256];

/* lines as a system log has them, some of them of bytes that do not compress */
static void
mktext(void)
{
	static const char *const w[] = { "device", "link", "up", "nvme0n1",
	    "registered", "driver", "failed", "with", "error", "eth0",
	    "resuming", "usb 3-1:", "new", "speed", "started", "service" };
	size_t n = 0;
	long i, j, t;

	for (i = 0; n < sizeof(text) - 256; i++) {
		n += sprintf(text + n, "[%6ld.%03ld000] ", i / 7,
		    random() % 1000);
		for (j = random() % 7, t = random(); j >= 0; j--)
			n += sprintf(text + n, "%s ", w[(t + j) % 16]);
		if (i % 40000 < 1500)
			for (j = 0; j < 80; j++)
				text[n++] = random();
		text[n++] = '\n';
	}
}

int
main(int argc, char **argv)
{
	long size[FILES] = { 0 }, at, len, t, saves = 0, quiet = 0, i, ops;
	int fd[FILES], k, f, bulk;
	char p[4096], *m;

	if (argc != 5)
		errx(2, "usage: compress-save <dir> <shadow dir> <seed> save|bulk");
	srandom(atoi(argv[3]));
	bulk = strcmp(argv[4], "bulk") == 0;
	ops = bulk ? 600 : 4000;
	mktext();
	for (k = 0; k < FILES; k++) {
		snprintf(p, sizeof(p), "%s/f%d", argv[1], k);
		fd[k] = open(p, O_RDWR | O_CREAT | O_TRUNC, 0644);
		if (fd[k] < 0)
			err(2, "%s", p);
	}
	for (i = 0; i < ops; i++) {
		k = random() % FILES;
		len = 1 + random() % (bulk ? 2 << 20 :
		    random() % 4 ? 5000 : 40000);
		t = random() % ((16L << 20) - len);
		at = size[k];
		if (random() % 3 == 0 && at)	/* over what is there */
			at -= random() % (bulk || at < 100000 ? at : 100000);
		if (at + len > MAX || random() % 200 == 0) {
			size[k] = random() % (size[k] + 1);
			if (ftruncate(fd[k], size[k]))
				err(1, "ftruncate");
			memset(want[k] + size[k], 0, MAX - size[k]);
			continue;
		}
		memcpy(want[k] + at, text + t, len);
		if (bulk && random() % 2 && at + len <= size[k]) {
			m = mmap(NULL, size[k], PROT_WRITE, MAP_SHARED, fd[k],
			    0);
			if (m == MAP_FAILED)
				err(1, "mmap");
			memcpy(m + at, text + t, len);
			munmap(m, size[k]);
		} else if (pwrite(fd[k], text + t, len, at) != len)
			err(1, "pwrite");
		if (at + len > size[k])
			size[k] = at + len;
		if (bulk)
			continue;
		if (random() % 4) {
			if (fsync(fd[k]))
				err(1, "fsync");
			saves++;
		} else if (random() % 2) {
			if (sync_file_range(fd[k], 0, 0,
			    SYNC_FILE_RANGE_WRITE))
				err(1, "sync_file_range");
			quiet++;
		}
	}
	for (k = 0; k < FILES; k++) {
		if (fsync(fd[k]))
			err(1, "fsync");
		snprintf(p, sizeof(p), "%s/f%d", argv[2], k);
		f = open(p, O_WRONLY | O_CREAT | O_TRUNC, 0644);
		if (f < 0 || write(f, want[k], size[k]) != size[k])
			err(1, "%s", p);
	}
	printf("seed %s: %ld writes, %ld fsyncs, %ld writebacks not waited for\n",
	    argv[3], ops, saves, quiet);
	return (0);
}
