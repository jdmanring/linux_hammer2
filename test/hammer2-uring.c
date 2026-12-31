// SPDX-License-Identifier: BSD-3-Clause
/*
 * Thirty-two cold reads sent to io_uring in one call.
 *
 *	hammer2-uring <file> <the same bytes elsewhere>
 *
 * Each read is 4 KiB of a 64 KiB block of its own.  Prints how often the
 * call that sends them slept, and how many read wrong.  A driver that makes
 * them one after the other in the calling thread sleeps there for each; one
 * that leaves them to io_uring's workers does not.  script/big-folio.sh judges
 * the count.  No liburing: the ring is used as the kernel documents it.
 */
#define _GNU_SOURCE
#include <err.h>
#include <fcntl.h>
#include <linux/io_uring.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>

#define READS	32

static char buf[READS][4096] __attribute__((aligned(4096)));

static long
slept(void)
{
	struct rusage r;

	getrusage(RUSAGE_SELF, &r);
	return (r.ru_nvcsw);
}

int
main(int argc, char **argv)
{
	struct io_uring_params p = { 0 };
	struct io_uring_sqe *sqe;
	struct io_uring_cqe *cqe;
	unsigned int *tail, *arr;
	char want[4096], *ring;
	long n0, sending;
	int fd, ref, u, i, n, bad = 0;

	if (argc != 3)
		errx(2, "usage: hammer2-uring <file> <reference>");
	if ((fd = open(argv[1], O_RDONLY)) < 0 ||
	    (ref = open(argv[2], O_RDONLY)) < 0)
		err(2, "open");
	posix_fadvise(fd, 0, 0, POSIX_FADV_RANDOM);
	if ((u = syscall(__NR_io_uring_setup, READS, &p)) < 0)
		err(2, "io_uring_setup");
	ring = mmap(NULL, p.cq_off.cqes + p.cq_entries * sizeof(*cqe) +
	    p.sq_off.array + p.sq_entries * 4, PROT_READ | PROT_WRITE,
	    MAP_SHARED, u, IORING_OFF_SQ_RING);
	sqe = mmap(NULL, p.sq_entries * sizeof(*sqe), PROT_READ | PROT_WRITE,
	    MAP_SHARED, u, IORING_OFF_SQES);
	if (ring == MAP_FAILED || sqe == MAP_FAILED ||
	    !(p.features & IORING_FEAT_SINGLE_MMAP))
		err(2, "ring");
	tail = (void *)(ring + p.sq_off.tail);
	arr = (void *)(ring + p.sq_off.array);
	cqe = (void *)(ring + p.cq_off.cqes);
	for (i = 0; i < READS; i++) {
		sqe[i].opcode = IORING_OP_READ;
		sqe[i].fd = fd;
		sqe[i].addr = (uintptr_t)buf[i];
		sqe[i].len = sizeof(buf[i]);
		sqe[i].off = (i * 7 % READS) * 65536L + 8192;
		sqe[i].user_data = i;
		arr[i] = i;
	}
	__atomic_store_n(tail, READS, __ATOMIC_RELEASE);
	n0 = slept();
	if (syscall(__NR_io_uring_enter, u, READS, 0, 0, NULL, 0) != READS)
		err(2, "io_uring_enter");
	sending = slept() - n0;
	if (syscall(__NR_io_uring_enter, u, 0, READS,
	    IORING_ENTER_GETEVENTS, NULL, 0) < 0)
		err(2, "io_uring_enter, the wait");
	for (n = 0; n < READS; n++) {
		i = cqe[n].user_data;
		if (pread(ref, want, sizeof(want), sqe[i].off) != 4096)
			err(2, "reference");
		bad += cqe[n].res != 4096 || memcmp(buf[i], want, 4096);
	}
	printf("reads sent together: slept %ld times in sending 32, wrong %d\n",
	    sending, bad);
	return (0);
}
