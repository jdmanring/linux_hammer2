/* SPDX-License-Identifier: BSD-3-Clause - stub, see linux/kernel.h */
#ifndef _H2_STUB_BLKDEV_H_
#define _H2_STUB_BLKDEV_H_
#include <linux/kernel.h>
#define SZ_64K 0x10000
/* The two facts reading 2 rests on, transcribed from v7.1. */
#define BLK_MAX_BLOCK_SIZE SZ_64K
struct block_device;
struct file;

/*
 * Transcribed from v7.2 include/linux/blkdev.h, where file_bdev() and
 * sync_blockdev() are declared unconditionally.
 * hammer2_os.h calls both, so without them the shim compiles here
 * only by declaring struct file inside a parameter list, which one
 * compiler warns about and another does not: the gate then passes or
 * fails on which cc the machine has.
 */
struct block_device *file_bdev(struct file *bdev_file);
int sync_blockdev(struct block_device *bdev);
#endif
