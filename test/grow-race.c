// SPDX-License-Identifier: BSD-3-Clause
/*
 * grow-race <dir> <files> <truncate|fallocate> <writers>
 *
 * Makes each file 100 bytes long, which HAMMER2 stores in the inode, and
 * grows it to 5000 by the call named, while <writers> threads start
 * writeback on the file being grown.  Then drops the caches and compares the
 * first 100 bytes.  Exits 0 when every file kept them, 1 when one did not
 * and 2 when a call failed.  Run by script/refused-writes.sh, as root.
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile int cur = -1, stop;

static void *
writeback(void *arg)
{
	(void)arg;
	while (!stop) {
		int fd = cur;

		if (fd >= 0)
			sync_file_range(fd, 0, 0, SYNC_FILE_RANGE_WRITE);
	}
	return (NULL);
}

int
main(int argc, char **argv)
{
	pthread_t tid[8];
	char name[32], want[100], got[100];
	int i, fd, files, writers, alloc, lost = 0;

	if (argc != 5 || chdir(argv[1])) {
		fprintf(stderr, "grow-race <dir> <files> <truncate|fallocate> <writers>\n");
		return (2);
	}
	files = atoi(argv[2]);
	alloc = strcmp(argv[3], "fallocate") == 0;
	writers = atoi(argv[4]);
	if (files < 1 || writers < 0 || writers > 8)
		return (2);
	for (i = 0; i < writers; i++)
		if (pthread_create(&tid[i], NULL, writeback, NULL))
			return (2);
	for (i = 0; i < files; i++) {
		snprintf(name, sizeof(name), "g%d", i);
		memset(want, 'A' + i % 26, sizeof(want));
		fd = open(name, O_CREAT | O_RDWR | O_TRUNC, 0644);
		if (fd < 0 || write(fd, want, sizeof(want)) != sizeof(want)) {
			perror(name);
			return (2);
		}
		cur = fd;
		if (alloc ? fallocate(fd, 0, 0, 5000) : ftruncate(fd, 5000)) {
			perror("grow");
			return (2);
		}
		cur = -1;
		close(fd);
	}
	stop = 1;
	for (i = 0; i < writers; i++)
		pthread_join(tid[i], NULL);
	sync();
	fd = open("/proc/sys/vm/drop_caches", O_WRONLY);
	if (fd < 0 || write(fd, "3", 1) != 1) {
		perror("drop_caches");
		return (2);
	}
	close(fd);
	for (i = 0; i < files; i++) {
		snprintf(name, sizeof(name), "g%d", i);
		memset(want, 'A' + i % 26, sizeof(want));
		fd = open(name, O_RDONLY);
		if (fd < 0 || read(fd, got, sizeof(got)) != sizeof(got) ||
		    memcmp(want, got, sizeof(got)))
			lost++;
		if (fd >= 0)
			close(fd);
	}
	printf("%s with %d writer(s): %d of %d files lost their bytes\n",
	    argv[3], writers, lost, files);
	return (lost != 0);
}
