/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2011-2022 The DragonFly Project.  All rights reserved.
 * All rights reserved.
 *
 * This code is derived from software contributed to The DragonFly Project
 * by Matthew Dillon <dillon@dragonflybsd.org>
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in
 *    the documentation and/or other materials provided with the
 *    distribution.
 * 3. Neither the name of The DragonFly Project nor the names of its
 *    contributors may be used to endorse or promote products derived
 *    from this software without specific, prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
 * ``AS IS'' AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE
 * COPYRIGHT HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED
 * AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
 * OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT
 * OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

#include "hammer2.h"
#include "hammer2_mount.h"
#include "hammer2_xxhash.h"	/* Linux: hammer2_xxh64_wide() */
#ifdef HAMMER2_CCMS_LOCKTEST	/* Linux */
#include "hammer2_ccms.h"
#endif

#include <linux/hashtable.h>
#include <linux/jhash.h>
#include <linux/lz4.h>	/* LZ4_MEM_COMPRESS */
#include <linux/percpu_counter.h>
#include <linux/fs_context.h>
#include <linux/pagemap.h>	/* Linux: filemap_write_and_wait */
#include <linux/fs_parser.h>
#include <linux/mm.h>
#include <linux/module.h>
#include <linux/statfs.h>	/* Linux: uuid_to_fsid, struct kstatfs */

static int hammer2_recovery(hammer2_dev_t *);
static int hammer2_fixup_pfses(hammer2_dev_t *);
static void hammer2_update_pmps(hammer2_dev_t *);
static void hammer2_mount_helper(struct super_block *, hammer2_pfs_t *);
static int hammer2_sync_fs(struct super_block *, int);	/* Linux */
static int hammer2_sync_filesystem(struct super_block *);	/* Linux */
static void hammer2_sync_work(struct work_struct *);	/* Linux */
static void hammer2_reap_work(struct work_struct *);	/* Linux */
static void hammer2_save_work(struct work_struct *);	/* Linux */
static void hammer2_sync_writers_fn(struct work_struct *);	/* Linux */
static void hammer2_index_flush(hammer2_pfs_t *, hammer2_chain_t *, bool);	/* Linux */
#define HAMMER2_SYNC_BATCH	2048	/* Linux: inodes of one commit for room */
#define HAMMER2_SYNC_ASK	8192	/* files queued when a writer asks */
#define HAMMER2_SYNC_AHEAD	(SZ_64M >> PAGE_SHIFT)	/* pages ahead of an asked round */
#define HAMMER2_SYNC_SHARE	64	/* Linux: inodes that pay for a helper */
#define HAMMER2_SYNC_TAKE	8	/* Linux: inodes off the SYNCQ at a time */
#define HAMMER2_SYNC_RUN_RADIX	7	/* HAMMER2_IND_COUNT_NOM */
static void hammer2_unmount_helper(struct super_block *, hammer2_pfs_t *,
    hammer2_dev_t *);
static void hammer2_evict_inode(struct inode *);
static const struct super_operations hammer2_sops;
static void hammer2_lease_refresh(struct super_block *);	/* Linux */

/*
 * The globals upstream keeps in this file.  Nothing in the tree defined
 * them until now, which is why nothing linked: every carried file that
 * reads hammer2_dio_limit or bumps hammer2_count_chain_allocated
 * declares it extern in hammer2.h and waits for this file.
 */
TAILQ_HEAD(hammer2_mntlist, hammer2_dev);	/* <-> hammer2_dev::mntentry */
typedef struct hammer2_mntlist hammer2_mntlist_t;
static hammer2_mntlist_t hammer2_mntlist;

hammer2_pfslist_t hammer2_pfslist;
static hammer2_pfslist_t hammer2_spmplist;

hammer2_lk_t hammer2_mntlk;
static unsigned int hammer2_unmount_gen;	/* Linux: under hammer2_mntlk */
static atomic_long_t hammer2_bdi_seq;		/* Linux: device bdi names */
static DEFINE_SPINLOCK(hammer2_bdiuse_spin);	/* Linux: bdi_users writers */
static void hammer2_bdiuse_link(hammer2_pfs_t *, int);

uma_zone_t hammer2_zone_inode __read_mostly;
uma_zone_t hammer2_zone_xops __read_mostly;
uma_zone_t hammer2_zone_chain __read_mostly;
uma_zone_t hammer2_zone_lz4 __read_mostly;	/* Linux */

int hammer2_debug __read_mostly;
int hammer2_cluster_meta_read = 1;	/* for physical read-ahead */
int hammer2_cluster_data_read = 4;	/* for physical read-ahead */
int hammer2_dedup_enable = 1;
DEFINE_PER_CPU(int, hammer2_count_inode_allocated);
DEFINE_PER_CPU(int, hammer2_count_chain_allocated);
DEFINE_PER_CPU(int, hammer2_count_chain_modified);
/*
 * XXX Linux: lever 2's attachment instance (doc/SYNC_DESIGN.md, the
 * amendment of 2026-11-01, item 4).  Every element a PFS gains draws the
 * next value into pfs_attach[], at the local join and at a remote
 * registration, so a slot that was detached and filled again never reads
 * as the slot it was; the device pointer can, since a later allocation
 * reuses it.  A drawn value is never 0.  The super-root's one slot, set
 * at the device's mount, draws none: no pass runs on it.
 */
uint64_t hammer2_attach_seq;
int hammer2_device_error;	/* Linux: set by hpanic, read where a block turns dirty */
unsigned long hammer2_alloc_data_bytes;	/* Linux: what the freemap handed out */
unsigned long hammer2_alloc_meta_bytes;	/* Linux */
unsigned long hammer2_data_rewrites;	/* Linux: data blocks given new media */
#ifdef HAMMER2_FOLIO_SAMPLE
unsigned long hammer2_folio_changed;	/* Linux: folios changed under the core */
#endif
unsigned long hammer2_io_large_folios;	/* Linux: DIO folios past the block */
DEFINE_PER_CPU(int, hammer2_count_dio_allocated);
int hammer2_dio_limit;	/* Linux: 0, sized from memory at the load */
static int hammer2_sync_threads = 4;	/* Linux: of one PFS's sync */
int hammer2_bulkfree_tps;	/* XXX Linux: no limit, upstream's is 5000 */
int hammer2_limit_scan_depth;
int hammer2_limit_saved_chains;
/*
 * Linux: the NOFS scope every lock enters, on by default.  Read-only
 * after load, since a scope entered under one setting and left under
 * another would leave the task's flags wrong; off only for measuring
 * what the scope costs reclaim, which is what found the lock inversion
 * it exists for.
 */
int hammer2_nofs_scope = 1;
module_param_named(nofs_scope, hammer2_nofs_scope, int, 0444);
/*
 * Linux: every device block held in a buffer of the port's own and
 * read and written with a bio, the path hammer2_bread() takes by itself
 * only when the page cache cannot make a 64 KiB folio.  Set at load to
 * put every fixture and every fill through that path under the gates,
 * rather than waiting for memory to fragment; read-only after load for
 * the same reason as the scope above, a block read one way and written
 * the other would leave the page cache holding what the media no
 * longer does.
 */
int hammer2_io_buf_only;
module_param_named(io_buf_only, hammer2_io_buf_only, int, 0444);
long hammer2_limit_dirty_chains;
long hammer2_limit_dirty_inodes;
int hammer2_always_compress;

#ifdef HAMMER2_MALLOC
int malloc_leak_m_hammer2;
int malloc_leak_m_hammer2_lz4;
int malloc_leak_m_temp;
#endif

/*
 * XXX Linux: upstream exports the block above through sysctl(9) under
 * vfs.hammer2, read-write for the tunables and read-only for the
 * counters.  Linux's nearest thing that costs nothing to build is
 * module_param_named(), which puts the read-write half under
 * /sys/module/hammer2/parameters/ at 0644.  The names are upstream's
 * with the hammer2_ prefix dropped, exactly as sysctl drops it.
 *
 * Only the tunables.  Upstream's read-only sysctls, the four allocation
 * counters and supported_version, are NOT here and cannot be, because
 * perm is visibility in sysfs and nothing else: a 0444 parameter is
 * still settable on the insmod command line
 * (include/linux/moduleparam.h says so in as many words at the kernel of
 * record).  A counter that can be handed a value at load is a counter
 * hammer2_assert_clean() cannot trust, in both directions -- a nonzero
 * at load reports a leak that never happened, and a negative one hides a
 * real leak under a sum that reaches zero.  That is the check this file
 * moved to the unload path to make work, so exposing the counters this
 * way would take it back.  supported_version goes with them rather than
 * being settable to a version the code does not support; there is no
 * variable for it until there is somewhere read-only to put it.
 *
 * DEFER(a second filesystem-wide knob wants a per-mount value): move
 * these to /sys/fs/hammer2/, which is where ext4 and btrfs put theirs.
 * That is also the only place the counters and supported_version can go,
 * so the same move carries them.  A module parameter is one value for
 * every mount on the machine, which is what sysctl gave upstream too, so
 * nothing is lost on the tunables until that day.
 */
module_param_named(debug, hammer2_debug, int, 0644);
module_param_named(cluster_meta_read, hammer2_cluster_meta_read, int, 0644);
module_param_named(cluster_data_read, hammer2_cluster_data_read, int, 0644);
module_param_named(dedup_enable, hammer2_dedup_enable, int, 0644);
module_param_named(dio_limit, hammer2_dio_limit, int, 0644);
module_param_named(folio_radix, hammer2_folio_radix, uint, 0644);	/* Linux */
module_param_named(sync_threads, hammer2_sync_threads, int, 0644);
module_param_named(bulkfree_tps, hammer2_bulkfree_tps, int, 0644);
module_param_named(limit_scan_depth, hammer2_limit_scan_depth, int, 0644);
module_param_named(limit_saved_chains, hammer2_limit_saved_chains, int, 0644);
module_param_named(always_compress, hammer2_always_compress, int, 0644);
/*
 * XXX Linux: the synchronization thread reads a snapshot of the master
 * element taken at the start of each pass, rather than the live master
 * through the quorum's focus.  One since the debug and KASAN kernels
 * each read the snapshot pass clean on the cluster harness; zero is the
 * carried live-to-live pass, kept as the fallback and as the harness's
 * negative control.  See doc/SYNC_DESIGN.md.
 * DEFER(a release read through the snapshot pass alone for a stated period):
 * the live pass goes.
 */
int hammer2_sync_snapshot = 1;
module_param_named(sync_snapshot, hammer2_sync_snapshot, int, 0644);
/*
 * XXX Linux: one replaces the root rescan a snapshot pass makes after its
 * deferral drain with the root's stamp alone, or with the rest of a root
 * scan the deferral cap stopped; zero is the carried rescan, kept as the
 * comparison and the control.  Read once a pass.  See doc/SYNC_DESIGN.md,
 * "The walks a one-file pass repeats".
 */
int hammer2_sync_walks = 1;
module_param_named(sync_walks, hammer2_sync_walks, int, 0644);
/*
 * XXX Linux: lever 2.  One lets a snapshot pass whose candidate is eligible
 * skip every indirect block of the snapshot whose mirror_tid is below the
 * last verified generation; zero is the unpruned pass off a lease replica,
 * which prunes either way, the setting adding only its taint there.  Read
 * once a pass.  Unsafe off a lease: a slave key altered in a skipped range
 * is seen only by an unpruned round, so it can stand for sync_prune_k
 * passes, and only the lease bars the slave's frontend, so it taints the
 * kernel.  See doc/SYNC_DESIGN.md, "Skipping unchanged subtrees".
 */
int hammer2_sync_prune;
module_param_named_unsafe(sync_prune, hammer2_sync_prune, int, 0644);
/*
 * XXX Linux: lever 2's audit.  A pruned verification keeps the target, and
 * every sync_prune_k-th is followed by an unpruned round on the same
 * snapshot, whose every act or kept key is a difference the pruned rounds
 * skipped.  One, with no frontend write to the slave in the window, sets
 * sync_prune_missed, prints its line and keeps every later pass unpruned
 * until it is cleared by hand.  See doc/SYNC_DESIGN.md, "Backstops and
 * S5".
 */
int hammer2_sync_prune_k = 12;
module_param_named(sync_prune_k, hammer2_sync_prune_k, int, 0644);
int hammer2_sync_prune_missed;
module_param_named(sync_prune_missed, hammer2_sync_prune_missed, int, 0644);
/*
 * Linux: the HM2 XOP API server's bound on a wait for the peer: the window
 * continuation a request stops at, and the try for hammer2_mntlk a request
 * starts with.  See hammer2_remote.c; the client's bound of the design note
 * is stage 2b's and shares the parameter.
 */
int hammer2_remote_timeout_ms = 10000;
module_param_named(remote_timeout_ms, hammer2_remote_timeout_ms, int, 0644);

/*
 * Linux: how many requests this side has ended and the peer has not may
 * stand open on one link before it is ended (hammer2_rcall_end()).  Each
 * is under a kilobyte.  An honest peer stuck in one long storage call can
 * reach it under many callers, whose calls all time out by then: it redials.
 */
int hammer2_remote_unclosed_max = 4096;
#if defined(HAMMER2_LOCKDEBUG)
module_param_named(remote_unclosed_max, hammer2_remote_unclosed_max, int, 0644);
#endif
/*
 * Linux: how long a lease holder's fsync waits for a replica's VERIFIED
 * before it answers ETIMEDOUT (doc/LEASE_PROTOCOL_DESIGN.md, section 6).
 * DEFER(section 1's worst row read at a user's tree size): 30 s is
 * above one poll and one pass at the test cells' size.
 */
int hammer2_lease_ack_ms = 30000;
module_param_named(lease_ack_ms, hammer2_lease_ack_ms, int, 0644);
/*
 * Linux: how long a promotion waits for its rollback (P3, section 11 of
 * doc/LEASE_PROTOCOL_DESIGN.md) before the mount or remount answers EBUSY.
 * P3 is a full compare, 11.9 to 12.1 s at a million files on the release
 * build, so it is bounded on its own and not by remote_timeout_ms.
 * DEFER(section 1's worst row read at a user's tree size): 60 s is five
 * times that compare.
 */
int hammer2_lease_p3_ms = 60000;
module_param_named(lease_p3_ms, hammer2_lease_p3_ms, int, 0644);
/*
 * Linux: the cluster link's TLS.  The bound on a PSK handshake, read once
 * by each intake and fixed at load, so deadlines rise in intake order, and
 * whether an intake asking for no TLS is refused.  See hammer2_iocom.c and
 * doc/CLUSTER_PROTOCOL_DESIGN.md, the TLS link section.
 */
unsigned int hammer2_cluster_tls_timeout_ms = 10000;
module_param_named(cluster_tls_timeout_ms, hammer2_cluster_tls_timeout_ms,
    uint, 0444);
int hammer2_cluster_tls_required;
module_param_named(cluster_tls_required, hammer2_cluster_tls_required, int,
    0644);
module_param_named(alloc_data_bytes, hammer2_alloc_data_bytes, ulong, 0444);
module_param_named(alloc_meta_bytes, hammer2_alloc_meta_bytes, ulong, 0444);
module_param_named(data_rewrites, hammer2_data_rewrites, ulong, 0444);
/* the 4 KiB parts cut out of a larger block (hammer2_piece_cut()) */
unsigned long hammer2_pieces_cut;
module_param_named(pieces_cut, hammer2_pieces_cut, ulong, 0444);
/* a replica's reads that its own element answered (hammer2_own_enter()) */
unsigned long hammer2_own_reads;
module_param_named(own_reads, hammer2_own_reads, ulong, 0444);
#ifdef HAMMER2_FOLIO_SAMPLE
module_param_named(folio_changed, hammer2_folio_changed, ulong, 0444);
#endif
module_param_named(io_large_folios, hammer2_io_large_folios, ulong, 0444);
#if defined(HAMMER2_LOCKDEBUG)
/*
 * XXX Linux: fires hpanic() on the next mount, so what hpanic does to
 * the machine is measured rather than argued.  Debug build only.
 */
int hammer2_debug_hpanic;
module_param_named(debug_hpanic, hammer2_debug_hpanic, int, 0644);
/*
 * XXX Linux: stage 5.5's controls (doc/CLUSTER_PROTOCOL_DESIGN.md): a hold
 * in the link work after its quiesce, and one in hammer2_volconf_update()
 * between its alloc and its queue.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_link_hold_ms;
module_param_named(link_hold_ms, hammer2_link_hold_ms, uint, 0644);
unsigned int hammer2_volconf_hold_ms;
module_param_named(volconf_hold_ms, hammer2_volconf_hold_ms, uint, 0644);
/*
 * XXX Linux: one hold in hammer2_inode_chain_near() between finding the block
 * a search of the inode index begins at and locking it, so a sync that folds
 * the block into its parent can be aimed there.  A search of a directory has
 * the directory's lock, which that sync waits for.  Cleared by the search that
 * takes it.  Debug build only.
 */
unsigned int hammer2_near_hold_ms;
module_param_named(near_hold_ms, hammer2_near_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in SEEK_DATA/SEEK_HOLE after i_size is read, so a
 * truncate can be aimed inside the seek.  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_seek_hold_ms;
module_param_named(seek_hold_ms, hammer2_seek_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in a seek's walk with the file's inode locked and its
 * device block in use, so other inodes of that block can be changed and
 * committed meanwhile.  Cleared by the walk that takes it.  Debug build only.
 */
unsigned int hammer2_iblock_hold_ms;
module_param_named(iblock_hold_ms, hammer2_iblock_hold_ms, uint, 0644);
/*
 * XXX Linux: one hold in a random read after its block was looked for and
 * before its folio is in the cache, so a write of that block can be aimed
 * there.  Debug build only.
 */
unsigned int hammer2_place_hold_ms;
module_param_named(place_hold_ms, hammer2_place_hold_ms, uint, 0644);
/* the next cut of a block fails at its end, as on a full volume */
unsigned int hammer2_piece_fail;
module_param_named(piece_fail, hammer2_piece_fail, uint, 0644);
/*
 * XXX Linux: a hold in hammer2_pfsalloc() after its walk of
 * hammer2_pfslist has found or not found the PFS, before the PFS is
 * allocated, inserted or joined, so an unmount can be aimed between the
 * two.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_pfsalloc_hold_ms;
module_param_named(pfsalloc_hold_ms, hammer2_pfsalloc_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in hammer2_assign_physical() before the block asks
 * whether it may share media, so a change of the file's check setting can
 * be aimed inside one block's write.  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_check_hold_ms;
module_param_named(check_hold_ms, hammer2_check_hold_ms, uint, 0644);
/* Linux: ms a direct write waits for its device, as on a slow one */
unsigned int hammer2_direct_hold_ms;
module_param_named(direct_hold_ms, hammer2_direct_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in hammer2_writepages() after a block's physical size
 * is read and before the block is written, so a write that grows the
 * file can be aimed between the two.  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_wsize_hold_ms;
module_param_named(wsize_hold_ms, hammer2_wsize_hold_ms, uint, 0644);
/* Linux: a hold in each of a sync's helpers with a file in its hands */
unsigned int hammer2_writers_hold_ms;
module_param_named(writers_hold_ms, hammer2_writers_hold_ms, uint, 0644);
/* Linux: ms one bio of hammer2_dev_write_ahead() is kept from the device */
unsigned int hammer2_ahead_hold_ms;
module_param_named(ahead_hold_ms, hammer2_ahead_hold_ms, uint, 0644);
/* Linux: ms between two of its blocks, and how many were another's just then */
unsigned int hammer2_ahead_gap_ms;
module_param_named(ahead_gap_ms, hammer2_ahead_gap_ms, uint, 0644);
unsigned long hammer2_ahead_busy;
module_param_named(ahead_busy, hammer2_ahead_busy, ulong, 0444);
/* Linux: times hammer2_sync_send() sent, a count */
unsigned long hammer2_sync_sends;
module_param_named(sync_sends, hammer2_sync_sends, ulong, 0444);
/* Linux: times tasks shared hammer2_index_flush(), the PFS root's and a directory's */
unsigned long hammer2_index_flushes[2];
module_param_array_named(index_flushes, hammer2_index_flushes, ulong, NULL, 0444);
/* and the commits that left the PFS root's names behind */
unsigned long hammer2_root_left;
module_param_named(root_left, hammer2_root_left, ulong, 0444);
/* commits whose leader waited for more savers: they came, they did not */
unsigned long hammer2_gathers[2];
module_param_array_named(gathers, hammer2_gathers, ulong, NULL, 0444);
/* the removed inodes hammer2_reap_work() took out of the index */
unsigned long hammer2_reaped;
module_param_named(reaped, hammer2_reaped, ulong, 0444);
/* the blocks a flush went through by their one changed child */
unsigned long hammer2_flush_ones;
module_param_named(flush_ones, hammer2_flush_ones, ulong, 0444);
/*
 * Linux: a hold in a write, once, past the lock its timestamp takes and
 * ahead of its folio, so its data can land while a sync holds the inode.
 * Debug build only; zero holds nothing.
 */
unsigned int hammer2_write_hold_ms;
module_param_named(write_hold_ms, hammer2_write_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in the sync between a file's writeback and the lock of
 * its inode, once, so a write can be aimed between the two.  Debug build
 * only; zero holds nothing.
 */
static unsigned int hammer2_syncq_hold_ms;
module_param_named(syncq_hold_ms, hammer2_syncq_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in the sync past the lock of a file's inode and ahead
 * of the flush of its chains, once, so a block can be written between the
 * two.  Debug build only; zero holds nothing.
 */
static unsigned int hammer2_synclk_hold_ms;
module_param_named(synclk_hold_ms, hammer2_synclk_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in hammer2_vop_ncreate() where the inode was made and
 * its name or target refused, with the directory still locked, so a sync
 * can be aimed there.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_noname_hold_ms;
module_param_named(noname_hold_ms, hammer2_noname_hold_ms, uint, 0644);
/*
 * XXX Linux: a hold in hammer2_block_dirty() after it has read the file's
 * size and before it makes or dirties a folio, so a truncation can be
 * aimed between the two.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_blockdirty_hold_ms;
module_param_named(blockdirty_hold_ms, hammer2_blockdirty_hold_ms, uint,
    0644);
/*
 * XXX Linux: a hold inside hammer2_pfsalloc()'s walk of hammer2_pfslist,
 * after one entry is read and before the next, so an unmount freeing that
 * entry can be aimed at the walk. Debug build only; zero holds nothing.
 */
unsigned int hammer2_pfsalloc_walk_hold_ms;
module_param_named(pfsalloc_walk_hold_ms, hammer2_pfsalloc_walk_hold_ms,
    uint, 0644);
/*
 * XXX Linux: a hold in hammer2_pfs_snapshot() after its flush
 * transaction opens and before it locks the root, so a root directory
 * fsync(2), whose normal transaction does not wait for it, can flush
 * the root between the sync and the copy of pfs_iroot_blocksets.
 * Debug build only; zero holds nothing.
 */
unsigned int hammer2_snapshot_hold_ms;
module_param_named(snapshot_hold_ms, hammer2_snapshot_hold_ms, uint, 0644);
/*
 * Linux: a hold in hammer2_remote_snapshot_take() before a pass asks a
 * remote source for its snapshot, so two hosts that each copy a cluster of
 * the other's can be made to ask at once.  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_snapreq_hold_ms;
module_param_named(snapreq_hold_ms, hammer2_snapreq_hold_ms, uint, 0644);
/*
 * Linux: the first mapped file hammer2_mapped_refresh() comes to answers this
 * errno once, so a run can see the rest are read.  Debug build only.
 */
unsigned int hammer2_mapped_fail;
module_param_named(mapped_fail, hammer2_mapped_fail, uint, 0644);
/*
 * Linux: two holds around the delete of a snapshot on a connection
 * device.  The first is in hammer2_sync_pass_snap() before the pass
 * deletes its remote source's snapshot, so the link's end or an unmount
 * can be aimed between the pass's last read and that delete.  The second
 * is in hammer2_pfs_delete_byname() once the snapshot's PFS is freed, so
 * a free of the device that PFS held finishes before the delete goes on.
 * Debug build only; zero holds nothing.
 */
unsigned int hammer2_snapdel_hold_ms;
module_param_named(snapdel_hold_ms, hammer2_snapdel_hold_ms, uint, 0644);
/*
 * Linux: detach_late, while set, has a link's work item leave a slot whose
 * span has gone, as a busy hammer2_mntlk does.  snaps_leave has a link's
 * end forget the snapshots it held for its peer and delete none, as a
 * crash does.  Debug build only.
 */
int hammer2_detach_late;
module_param_named(detach_late, hammer2_detach_late, int, 0644);
int hammer2_snaps_leave;
module_param_named(snaps_leave, hammer2_snaps_leave, int, 0644);
/*
 * Linux: a hold at the start of hammer2_remote_dev_free(), the queued
 * free of a connection device, before it frees the device's DIOs.  The
 * unmount that leaves nothing mounted reads the allocation counts, and
 * this puts that read ahead of the free.  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_cdevfree_hold_ms;
module_param_named(cdevfree_hold_ms, hammer2_cdevfree_hold_ms, uint, 0644);
/*
 * Linux: a hold in hammer2_lease_grant() after the term's commit and
 * before the answer is decided, the placement the lease note's
 * fail_lease_at=persist names (doc/LEASE_PROTOCOL_DESIGN.md, section
 * 13): a power cut inside it leaves the term on the media and no answer.
 * Debug build only; zero holds nothing.
 */
unsigned int hammer2_lease_persist_hold_ms;
module_param_named(lease_persist_hold_ms, hammer2_lease_persist_hold_ms, uint,
    0644);
/*
 * Linux: a hold in hammer2_lease_elect() after the gather and before
 * hammer2_mntlk is taken again, inside the window where the PFS can be
 * unmounted under the election.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_lease_elect_hold_ms;
module_param_named(lease_elect_hold_ms, hammer2_lease_elect_hold_ms, uint,
    0644);
/*
 * Linux: a hold inside P3, after its first round, so a rollback outlasts
 * the lease's bound (the promote-long cell).  Debug build only; zero holds
 * nothing.
 */
unsigned int hammer2_lease_p3_hold_ms;
module_param_named(lease_p3_hold_ms, hammer2_lease_p3_hold_ms, uint, 0644);
/*
 * Linux: a hold in a verified pass between its target's delete and its
 * level, so an election can take the term there (the promote cell's level
 * arm).  Debug build only; zero holds nothing.
 */
unsigned int hammer2_sync_level_hold_ms;
module_param_named(sync_level_hold_ms, hammer2_sync_level_hold_ms, uint, 0644);
/* a replica's read of its own element, which the next pass waits for */
unsigned int hammer2_own_hold_ms;
module_param_named(own_hold_ms, hammer2_own_hold_ms, uint, 0644);
/*
 * Linux: nonzero answers every lease command with a zero record, as a
 * member whose device was replaced (the promote cell).  Debug build only.
 */
int hammer2_lease_rec_lost;
module_param_named(lease_rec_lost, hammer2_lease_rec_lost, int, 0644);
/*
 * Linux: a hold in the snapshot pass after a round that acted and before
 * the next, so an election can find the element holding part of a later
 * snapshot beside a target at the recorded cut (the promote cell).  Debug
 * build only; zero holds nothing.
 */
int hammer2_sync_round_hold_ms;
module_param_named(sync_round_hold_ms, hammer2_sync_round_hold_ms, int, 0644);
/*
 * Linux: the replica's next renewal tick sleeps this long before it sends,
 * once, so the holder's bound passes on a live link.  Debug build only;
 * zero holds nothing.
 */
unsigned int hammer2_lease_renew_hold_ms;
module_param_named(lease_renew_hold_ms, hammer2_lease_renew_hold_ms, uint,
    0644);
/*
 * Linux: the next abort of an HM2 transaction sleeps this long, once, after
 * the state is marked and before its simulated reply is handled, so the
 * thread that owns the call can write to it in between.  Debug build only;
 * zero holds nothing.
 */
unsigned int hammer2_dmsg_abort_hold_ms;
module_param_named(dmsg_abort_hold_ms, hammer2_dmsg_abort_hold_ms, uint,
    0644);
/*
 * Linux: the next request to a peer sleeps this long, once, between its test
 * of the link and the making of its transaction, so the link can end between
 * the two.  Debug build only; zero holds nothing.
 */
unsigned int hammer2_rcall_open_hold_ms;
module_param_named(rcall_open_hold_ms, hammer2_rcall_open_hold_ms, uint,
    0644);
/*
 * Linux: and the next to have made one sleeps this long, once, before it
 * writes it, so the device carrying the link can be unmounted in between.
 */
unsigned int hammer2_rcall_write_hold_ms;
module_param_named(rcall_write_hold_ms, hammer2_rcall_write_hold_ms, uint,
    0644);
/*
 * Linux: a cluster link's writer sleeps this long before each frame, so an
 * unmount's ten-second bound shuts the socket under it (fp_write()).  Debug
 * build only; zero holds nothing.
 */
unsigned int hammer2_send_hold_ms;
module_param_named(send_hold_ms, hammer2_send_hold_ms, uint, 0644);
/*
 * Linux: a PFS root read again sleeps this long between its XOP and the
 * root's lock.  Debug build only.
 */
unsigned int hammer2_reread_hold_ms;
module_param_named(reread_hold_ms, hammer2_reread_hold_ms, uint, 0644);

/*
 * Linux: the mounted PFS one of whose elements carries the label, for the
 * lease parameters below.  Under hammer2_mntlk.  Debug build only.
 */
hammer2_pfs_t *
hammer2_pfs_bylabel(const char *label)
{
	hammer2_pfs_t *pmp;
	int i;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->mp == NULL)
			continue;
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i)
			if (pmp->pfs_names[i] &&
			    strcmp(pmp->pfs_names[i], label) == 0)
				return (pmp);
	}
	return (NULL);
}

/*
 * Linux: "<label> <term>" grants term for the mounted PFS of that label,
 * as a lease request does (hammer2_lease_grant()); the write fails with
 * the grant's error, and the result prints.  A trigger, not a protocol.
 * Debug build only.
 */
static int
hammer2_lease_grant_set(const char *val, const struct kernel_param *kp)
{
	hammer2_pfs_t *pmp;
	char label[HAMMER2_INODE_MAXNAME];
	unsigned int term;
	int error = ENOENT;

	if (sscanf(val, "%255s %u", label, &term) != 2 || term == 0)
		return (-EINVAL);
	hammer2_lk_ex(&hammer2_mntlk);
	pmp = hammer2_pfs_bylabel(label);
	if (pmp)
		error = hammer2_lease_grant(pmp, term);
	hammer2_lk_unlock(&hammer2_mntlk);
	pr_info("hammer2: lease grant %s term %u error %d\n", label, term,
	    error);

	return (-error);
}

static const struct kernel_param_ops hammer2_lease_grant_ops = {
	.set = hammer2_lease_grant_set,
};
module_param_cb(lease_grant, &hammer2_lease_grant_ops, NULL, 0200);

/*
 * Linux: "<label> rec" or "<label> term <n>" sends that lease command for
 * the mounted PFS of that label over the link of its first local device
 * (hammer2_lease_ask_label()); the write fails with the transport's errno,
 * and the reply prints.  The trigger until the election exists.  Debug
 * build only.
 */
static int
hammer2_lease_ask_set(const char *val, const struct kernel_param *kp)
{
	char label[HAMMER2_INODE_MAXNAME], cmd[8];
	unsigned long long term = 0;
	int n;

	n = sscanf(val, "%255s %7s %llu", label, cmd, &term);
	if (n == 2 && strcmp(cmd, "rec") == 0)
		return (-hammer2_lease_ask_label(label, 0, 0));
	if (n == 3 && strcmp(cmd, "term") == 0)
		return (-hammer2_lease_ask_label(label, 1, term));
	return (-EINVAL);
}

static const struct kernel_param_ops hammer2_lease_ask_ops = {
	.set = hammer2_lease_ask_set,
};
module_param_cb(lease_ask, &hammer2_lease_ask_ops, NULL, 0200);

/*
 * Linux: "<label>" runs an election for the cluster of the mounted PFS of
 * that label (hammer2_lease_elect()), whose line prints the outcome; the write fails
 * with its errno, EAGAIN when this member was not elected.  The trigger
 * until a read-write mount asks for a term.  Debug build only.
 */
static int
hammer2_lease_elect_set(const char *val, const struct kernel_param *kp)
{
	char label[HAMMER2_INODE_MAXNAME];
	hammer2_pfs_t *pmp;
	struct uuid clid;

	if (sscanf(val, "%255s", label) != 1)
		return (-EINVAL);
	hammer2_lk_ex(&hammer2_mntlk);
	pmp = hammer2_pfs_bylabel(label);
	if (pmp)
		clid = pmp->pfs_clid;
	hammer2_lk_unlock(&hammer2_mntlk);
	if (pmp == NULL)
		return (-ENOENT);
	return (-hammer2_lease_elect(&clid, 0));
}

static const struct kernel_param_ops hammer2_lease_elect_ops = {
	.set = hammer2_lease_elect_set,
};
module_param_cb(lease_elect, &hammer2_lease_elect_ops, NULL, 0200);

/*
 * Linux: the lease commands served on a plaintext link, which A1 refuses
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 12), so a harness playing the
 * peer over a socketpair reaches the commands' bodies.  Debug build only.
 */
int hammer2_lease_plaintext;
module_param_named(lease_plaintext, hammer2_lease_plaintext, int, 0644);

/*
 * Linux: a lease replica's VERIFIED sent with its term (1) or its cut (2)
 * one past what its pass verified, so a run can show the holder credits
 * neither (doc/LEASE_PROTOCOL_DESIGN.md, section 12).  Debug build only.
 */
int hammer2_lease_verified_skew;
module_param_named(lease_verified_skew, hammer2_lease_verified_skew, int, 0644);

/*
 * Linux: a lease holder's fsync not waiting for the acknowledgment at
 * all (lease_ack_off), for the test cells whose subject is not the
 * acknowledgment, and not crediting an unchanged tree (lease_ack_idle_off),
 * the idle compare's control.  Debug build only.
 */
int hammer2_lease_ack_off;
module_param_named(lease_ack_off, hammer2_lease_ack_off, int, 0644);
int hammer2_lease_ack_idle_off;
module_param_named(lease_ack_idle_off, hammer2_lease_ack_idle_off, int, 0644);

/*
 * Linux: a lease holder's fsync sending no hint to its replica, the hint's
 * control: the replica's pass then waits out its 5 s poll.  Debug build
 * only.
 */
int hammer2_lease_hint_off;
module_param_named(lease_hint_off, hammer2_lease_hint_off, int, 0644);

/*
 * Linux: the hold behind every *_hold_ms parameter, so a test can aim
 * a race at a named point, as XFS's xfs_errortag_delay() does under
 * XFS_DEBUG.  The start and the end print, so a harness can count the
 * holds and order other events against them.
 */
void
hammer2_debug_hold(unsigned int ms, const char *what)
{
	if (ms == 0)
		return;
	pr_info("hammer2: %s held %u ms\n", what, ms);
	schedule_timeout_uninterruptible(msecs_to_jiffies(ms));
	pr_info("hammer2: %s hold ended\n", what);
}
/*
 * Linux: the lease note's fail_lease_at (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 13).  An election reaching the phase the parameter names,
 * prepare (the gather done, nothing granted), persist (this member's own
 * grant committed, the request not sent) or grant (a majority's grants
 * counted, nothing held), prints the phase and the term it asks, clears
 * the parameter and holds 120 s with no lock held, so the host can cut
 * the guest's power there.  Debug build only; empty fails nothing.  No
 * lock is taken, since the kernel holds the module's parameter lock
 * across a parameter's store and lease_elect's store runs an election:
 * taking it here deadlocked every election that parameter started.  The
 * read is unlocked as xop_gap_desc's is, and the clear puts a NUL in
 * the first byte, leaving the string empty as the locked clear did.
 */
static char hammer2_fail_lease_at[16];
module_param_string(fail_lease_at, hammer2_fail_lease_at,
    sizeof(hammer2_fail_lease_at), 0644);

void
hammer2_lease_fail_at(const char *phase, uint32_t want)
{
	if (!sysfs_streq(hammer2_fail_lease_at, phase) ||
	    xchg(&hammer2_fail_lease_at[0], 0) == 0)
		return;
	pr_info("hammer2: lease fail_lease_at %s: term %u\n", phase, want);
	hammer2_debug_hold(120000, "lease fail_lease_at");
}
/*
 * Linux: the volume step's next cache flush at site 1, before the volume
 * header, or site 2, after it, answers EIO although the device flushed,
 * which is all a filesystem sees of a flush that failed.  Site 3 fails
 * the volume step's chain flush instead, as a parent modify that ran out
 * of space would: the header is skipped and nothing marks the device,
 * which only the step's failure count shows the lease commit.  Site 4 is a
 * write of the save log, which is not made.  Cleared when it fires.  Debug build only; zero fails nothing.
 */
static int hammer2_fail_cache_flush;
module_param_named(fail_cache_flush, hammer2_fail_cache_flush, int, 0644);

int
hammer2_debug_cache_flush(int site)
{
	if (READ_ONCE(hammer2_fail_cache_flush) != site ||
	    cmpxchg(&hammer2_fail_cache_flush, site, 0) != site)
		return (0);
	pr_info("hammer2: cache flush %d failed by fail_cache_flush\n", site);
	return (EIO);
}
static int hammer2_debug_syncs;
/*
 * XXX Linux: the freemap allocator refuses every allocation past this
 * many, so what a full volume does once in many fills runs on demand.
 * Debug build only; zero, the default, allocates as always.
 */
int hammer2_fail_alloc_after;
int hammer2_alloc_count;
module_param_named(fail_alloc_after, hammer2_fail_alloc_after, int, 0644);
/* Linux: the st_rdev of the one device that counts and refuses, 0 for all */
unsigned int hammer2_fail_alloc_dev;
module_param_named(fail_alloc_dev, hammer2_fail_alloc_dev, uint, 0644);
/* Linux: what it has counted, so that a test can begin again at zero */
module_param_named(fail_alloc_seen, hammer2_alloc_count, int, 0644);
/*
 * XXX Linux: how many refusals fail_alloc_after issues before it clears
 * itself.  Zero, the default, refuses without end.
 */
int hammer2_fail_alloc_count;
module_param_named(fail_alloc_count, hammer2_fail_alloc_count, int, 0644);
/*
 * Linux: the count of unwritten inodes at which a call that changes
 * something waits for the syncer (hammer2_pfs_memory_wait()), which is
 * sized from memory at load and never below 100.  Debug build only.
 */
module_param_named(limit_dirty_inodes, hammer2_limit_dirty_inodes, long, 0644);
/*
 * XXX Linux: the next this many synchronization passes start as if the
 * rescan set had overflowed, so the pass that compares every inode runs
 * on demand; the set holds 64 entries and no harness fills it.  Debug
 * build only.
 */
int hammer2_sync_force_rescan;
module_param_named(sync_force_rescan, hammer2_sync_force_rescan, int, 0644);
/*
 * XXX Linux: the next this many PFS-root stamps of a synchronization round
 * that acted on nothing report EIO after the replace, as a failed one
 * would, so what a failed root stamp does to the verdict runs on demand.
 * A round that acted is followed by another, whose stamp would cover the
 * failure.
 * Debug build only.
 */
int hammer2_sync_fail_stamp;
module_param_named(sync_fail_stamp, hammer2_sync_fail_stamp, int, 0644);
/*
 * XXX Linux: asserts C_N, that nothing but the synchronization thread
 * writes the slave element between its verify rounds, in place of the
 * remote element's registration that establishes it, so the narrowed round
 * of 1b (doc/SYNC_DESIGN.md) runs on a local cluster.  Only a harness that
 * keeps the cluster PFS unmounted for the passes it times may set it.
 * Debug build only.
 */
int hammer2_sync_assert_cn;
module_param_named(sync_assert_cn, hammer2_sync_assert_cn, int, 0644);
/*
 * XXX Linux: the next this many narrowed verify rounds are preceded by
 * what a slot detach and a write through the gates it opens would do: the
 * PFS's detach count raised and one slave inode outside the round's keys
 * destroyed, so the narrowing's control runs on a local cluster.  Debug
 * build only.
 */
int hammer2_sync_narrow_alter;
module_param_named(sync_narrow_alter, hammer2_sync_narrow_alter, int, 0644);
/*
 * XXX Linux: lever 2's leg controls (doc/SYNC_DESIGN.md, the amendment's
 * item 10), HAMMER2_VETO_HOOK_* in hammer2.h.  A value is spent once, by
 * the next create for the two writers and by the next source capture for
 * the others, which prints "syncsnap: hook".  Debug build only.
 */
int hammer2_sync_veto_hook;
module_param_named(sync_veto_hook, hammer2_sync_veto_hook, int, 0644);
/*
 * XXX Linux: lever 2's pruned-pass shape (doc/SYNC_DESIGN.md, the
 * amendment's item 5, candidate (i)).  Nonzero keeps an XOP allocated
 * HAMMER2_XOP_MODIFYING off every SLAVE element, so a change made
 * through the cluster PFS reaches a slave only by the synchronization
 * pass; hammer2_xop_start_except() has the one exemption.  Debug build
 * only.
 */
int hammer2_sync_slave_nofront;
module_param_named(sync_slave_nofront, hammer2_sync_slave_nofront, int, 0644);
/*
 * XXX Linux: lever 2's audit controls.  sync_prune_alter: the next this
 * many pruned verifications are followed by one slave inode destroyed
 * inside the first range record over inodes the root scan skipped, which
 * only an unpruned round sees.  sync_audit_hold_ms: the audit round starts this
 * long after the pruned round it follows.  sync_audit_early_ms: a pass due
 * an audit starts its first pruned round this long after its snapshot.
 * sync_prune_alter_raise: the alter modifies the slave inode at a fresh
 * tid in place of destroying it, a chain newer than the snapshot's that
 * the audit must not read as a missed prune.  sync_prune_alter_held: the
 * alter takes the first inode in the range that the frontend holds in
 * memory, the state the live pass's sweep leaves behind.  Debug build
 * only.
 */
int hammer2_sync_prune_alter;
module_param_named(sync_prune_alter, hammer2_sync_prune_alter, int, 0644);
int hammer2_sync_prune_alter_raise;
module_param_named(sync_prune_alter_raise, hammer2_sync_prune_alter_raise, int, 0644);
int hammer2_sync_prune_alter_held;
module_param_named(sync_prune_alter_held, hammer2_sync_prune_alter_held, int, 0644);
int hammer2_sync_audit_hold_ms;
module_param_named(sync_audit_hold_ms, hammer2_sync_audit_hold_ms, int, 0644);
int hammer2_sync_audit_early_ms;
module_param_named(sync_audit_early_ms, hammer2_sync_audit_early_ms, int, 0644);
/*
 * Linux: a hold in the snapshot pass between its snapshot and its first
 * round, so fail_alloc_count can be set past the snapshot's own
 * allocations and its refusals land in the scan (cluster-sync.sh,
 * H2_FAULT and H2_FAULT2).  Debug build only; zero holds nothing.
 */
int hammer2_sync_scan_hold_ms;
module_param_named(sync_scan_hold_ms, hammer2_sync_scan_hold_ms, int, 0644);
/*
 * Linux: the live deferral's wait for a held inode.  A live pass that
 * meets the inode numbered sync_live_defer_inum, its tids equal, replaces
 * it all the same and holds its slave chain locked for
 * sync_live_defer_hold_ms before the deferral, which a frontend operation
 * on that inode can then meet.  Spent once.  Debug build only.
 */
int hammer2_sync_live_defer_hold_ms;
module_param_named(sync_live_defer_hold_ms, hammer2_sync_live_defer_hold_ms, int, 0644);
unsigned long long hammer2_sync_live_defer_inum;
module_param_named(sync_live_defer_inum, hammer2_sync_live_defer_inum, ullong, 0644);
/*
 * Linux: a pass that has scanned the inode numbered sync_live_defer_inum
 * waits this long before it stamps it, with no lock held, so the inode can
 * be removed in between (script/bad-copy.sh).  Spent once.  Debug build
 * only.
 */
int hammer2_sync_stamp_hold_ms;
module_param_named(sync_stamp_hold_ms, hammer2_sync_stamp_hold_ms, int, 0644);
/*
 * Linux: step 7b.  sync_verdict_hold_ms: a lease replica's pruned
 * pass that verified waits this long before its verdict records anything,
 * a window for a peer's frame to move the term the prune was decided
 * under.  Debug build only.
 */
int hammer2_sync_verdict_hold_ms;
module_param_named(sync_verdict_hold_ms, hammer2_sync_verdict_hold_ms, int, 0644);
/*
 * Linux: nonzero runs the live pass on a lease replica again, which
 * hammer2_sync_pass_live() refuses (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 11, I2); the control's placement in the built code.  Debug
 * build only.
 */
int hammer2_sync_lease_live;
module_param_named(sync_lease_live, hammer2_sync_lease_live, int, 0644);

/*
 * XXX Linux: 1 freezes and 0 unfreezes every synchronization thread of
 * every PFS, under hammer2_mntlk as hammer2_pfsfree_scan() freezes them;
 * a write returns once each thread has answered.  A read is the count
 * frozen.  The pruned-pass shape holds a thread across a change and an
 * unmount with it.  A device teardown unfreezes its PFS's threads.  Debug
 * build only.
 */
static int
hammer2_sync_freeze_set(const char *val, const struct kernel_param *kp)
{
	hammer2_pfs_t *pmp;
	bool on;
	int i, error;

	error = kstrtobool(val, &on);
	if (error)
		return (error);
	hammer2_lk_ex(&hammer2_mntlk);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == NULL)
				continue;
			if (on)
				hammer2_thr_freeze_async(&pmp->sync_thrs[i]);
			else
				hammer2_thr_unfreeze(&pmp->sync_thrs[i]);
		}
		for (i = 0; on && i < HAMMER2_MAXCLUSTER; ++i)
			if (pmp->pfs_hmps[i])
				hammer2_thr_freeze(&pmp->sync_thrs[i]);
	}
	hammer2_lk_unlock(&hammer2_mntlk);

	return (0);
}

static int
hammer2_sync_freeze_get(char *buf, const struct kernel_param *kp)
{
	hammer2_pfs_t *pmp;
	int i, n = 0;

	hammer2_lk_ex(&hammer2_mntlk);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry)
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i)
			if (pmp->sync_thrs[i].td &&
			    (READ_ONCE(pmp->sync_thrs[i].flags) &
			    HAMMER2_THREAD_FROZEN))
				++n;
	hammer2_lk_unlock(&hammer2_mntlk);

	return (sysfs_emit(buf, "%d\n", n));
}

static const struct kernel_param_ops hammer2_sync_freeze_ops = {
	.set = hammer2_sync_freeze_set,
	.get = hammer2_sync_freeze_get,
};
module_param_cb(sync_freeze, &hammer2_sync_freeze_ops, NULL, 0644);
/*
 * XXX Linux: 1 or 2 collapses the synchronization insert's indirect parent
 * into its own at the insert's second or first release of it, as the
 * flusher can, and clears itself once one is done.  Debug build only.
 */
int hammer2_sync_collapse_parent;
module_param_named(sync_collapse_parent, hammer2_sync_collapse_parent, int, 0644);
/*
 * XXX Linux: 1 or 2 runs a mounted PFS's root sync flush between a pass's
 * scan and its pass-end flush, the re-flag after it (1) or before it (2,
 * the control), and clears itself once spent.  Debug build only.
 */
int hammer2_sync_interflush;
module_param_named(sync_interflush, hammer2_sync_interflush, int, 0644);
/*
 * XXX Linux: what stage 2 of hammer2_vfs_sync_pmp() does when the PFS root
 * went back on the SIDEQ after stage 1 processed it.  1, the default,
 * leaves the root's names to their group where it may
 * (hammer2_sync_root_leave()); else, and always with 2, it restarts
 * stage 1 rootsync_free times without holding the root and, on the next
 * restart, holds the root on the SYNCQ until stage 2 has flushed it; 0
 * flushes the root as upstream does, the control.  rootsync_free 0
 * holds at the first restart, and a value past any sync's restarts never
 * holds, the two forms the bound was measured against.
 * rootsync_hold_ms holds stage 2 once per sync before it locks the root,
 * so a root operation can be aimed inside the window.  The counters are
 * syncs, stage 1 restarts, the restarts the root caused and the most in
 * one sync, and the hold's total and longest time from its capture to the
 * root's unlock; a harness writes 0 to each before a run.  Debug build
 * only.
 */
/* Linux: 0 leaves the next inode number to the PFS's mount, as upstream does */
static int hammer2_inum_seed = 1;
module_param_named(inum_seed, hammer2_inum_seed, int, 0644);
#define HAMMER2_INUM_SEED	READ_ONCE(hammer2_inum_seed)
static int hammer2_rootsync_mode = 1;
module_param_named(rootsync_mode, hammer2_rootsync_mode, int, 0644);
static int hammer2_rootsync_free = 8;
module_param_named(rootsync_free, hammer2_rootsync_free, int, 0644);
static unsigned int hammer2_rootsync_hold_ms;
module_param_named(rootsync_hold_ms, hammer2_rootsync_hold_ms, uint, 0644);
static DEFINE_SPINLOCK(hammer2_rootsync_spin);
static unsigned long hammer2_rootsync_syncs;
static unsigned long hammer2_rootsync_restarts;
static unsigned long hammer2_rootsync_root_restarts;
static unsigned long hammer2_rootsync_root_max;
static unsigned long hammer2_rootsync_hold_ns;
static unsigned long hammer2_rootsync_hold_max_ns;
module_param_named(rootsync_syncs, hammer2_rootsync_syncs, ulong, 0644);
module_param_named(rootsync_restarts, hammer2_rootsync_restarts, ulong, 0644);
module_param_named(rootsync_root_restarts, hammer2_rootsync_root_restarts,
    ulong, 0644);
module_param_named(rootsync_root_max, hammer2_rootsync_root_max, ulong, 0644);
module_param_named(rootsync_hold_ns, hammer2_rootsync_hold_ns, ulong, 0644);
module_param_named(rootsync_hold_max_ns, hammer2_rootsync_hold_max_ns, ulong,
    0644);
#define HAMMER2_ROOTSYNC_MODE	READ_ONCE(hammer2_rootsync_mode)
#define HAMMER2_ROOTSYNC_FREE	READ_ONCE(hammer2_rootsync_free)
#else
#define HAMMER2_INUM_SEED	1
#define HAMMER2_ROOTSYNC_MODE	1
#define HAMMER2_ROOTSYNC_FREE	8
#endif

/*
 * XXX Linux: this file is a rewrite with a carried body, and that is a
 * weaker claim than the one hammer2_ondisk.c makes.  There no carried
 * function had its control flow edited; here the function boundary itself
 * moves, because FreeBSD's hammer2_mount(struct mount *) maps onto Linux's
 * ->init_fs_context, ->parse_param, ->get_tree and a fill_super, with
 * MNT_UPDATE splitting off to ->reconfigure.  Statements carry; functions
 * do not.  The differences are collected here rather than repeated:
 *
 * - HAMMER2 spans up to HAMMER2_MAX_VOLUMES devices and hammer2_open_devvp()
 *   already opens all of them with the super_block as holder.  So this port
 *   does NOT use get_tree_bdev(), which opens exactly one device and takes
 *   sb->s_bdev for it.  It follows btrfs, the multi-device filesystem in
 *   tree: sget_fc() with set_anon_super_fc() and no sb->s_bdev at all.
 *   Where btrfs gives its one superblock a bdi of its own, every PFS
 *   superblock here takes a reference on its device's (see fill_super).
 *   Read against Linux v7.2, the kernel of record: fs/btrfs/super.c
 *   btrfs_get_tree_super(), and fs/super.c setup_bdev_super(), which is
 *   what get_tree_bdev() would have run and
 *   which ends in sb_set_blocksize(sb, block_size(bdev)) -- the device's
 *   block size, not HAMMER2_PBUFSIZE.
 *
 * - the PFS half below is DragonFly's and carries.  It is separated from
 *   the Linux entry so that half stays readable against the BSD ports.
 *
 * - a static with no user is a warning and a static FUNCTION with no
 *   user is not: script/test-syntax.sh passes -Wno-unused-function,
 *   because the carried files arrive with statics their unported
 *   callers would have used.  So nothing mechanical stops an
 *   unreachable helper from landing here ahead of its caller, and the
 *   rule that none does is a discipline rather than a gate.  The
 *   converse IS a gate, and caught a missing carry the first time this
 *   file used a forward declaration: a static DECLARED and never
 *   defined is -Wundefined-internal in clang and "used but never
 *   defined" in gcc, and neither is suppressed here.  The two halves of
 *   what looks like one check are not both on.
 *
 * - hammer2_pfsfree_scan() keeps its hammer2_vfs_sync_pmp() call.  While
 *   that symbol was declared in hammer2.h and defined nowhere, before
 *   0.4.7, the call stayed on purpose: a symbol missing at link time is
 *   visible, where a stub returning success would be silent on the one
 *   path that decides whether an unmount lost data.  It is upstream's now.
 */

void
hammer2_voldata_lock(hammer2_dev_t *hmp)
{
	hammer2_lk_ex(&hmp->vollk);
}

void
hammer2_voldata_unlock(hammer2_dev_t *hmp)
{
	hammer2_lk_unlock(&hmp->vollk);
}

/*
 * Linux: voldata changes in its first HAMMER2_VOLHDR_END bytes, ahead of the
 * copyinfo rows, and nowhere else.
 */
void
hammer2_voldata_modify_head(hammer2_dev_t *hmp)
{
	/* XXX Linux: one step, see hammer2_chain_setmodified() */
	if (hammer2_chain_setmodified(&hmp->vchain))
		hmp->vchain.bref.mirror_tid = hmp->voldata.mirror_tid + 1;
}

/* Linux: anywhere, with the volume data lock held. */
void
hammer2_voldata_modify(hammer2_dev_t *hmp)
{
	++hmp->volrow_gen;
	hammer2_voldata_modify_head(hmp);
}

/*
 * Linux: raise the PFS's transaction id past tid, never lower it.  The
 * id is also taken by hammer2_trans_sub() without a lock, so a store
 * could undo an id already issued.
 */
static void
hammer2_pfs_raise_tid(hammer2_pfs_t *pmp, hammer2_tid_t tid)
{
	hammer2_tid_t cur;

	do {
		cur = READ_ONCE(pmp->modify_tid);
		if (cur > tid)
			return;
	} while (!atomic_cmpset_64(&pmp->modify_tid, cur, tid + 1));
}

/*
 * Linux: raise the PFS's next inode number to inum, never lower it, and
 * answer the number it had.
 */
hammer2_tid_t
hammer2_pfs_raise_inum(hammer2_pfs_t *pmp, hammer2_tid_t inum)
{
	hammer2_tid_t cur, old;

	cur = READ_ONCE(pmp->inode_tid);
	while (cur < inum) {
		old = cmpxchg64(&pmp->inode_tid, cur, inum);
		if (old == cur)
			break;
		cur = old;
	}

	return (cur);
}

/*
 * Linux: rule 1 of doc/LEASE_PROTOCOL_DESIGN.md, section 7.  Before a
 * promoted member's first write in its term its transaction id goes past
 * the recorded cut and past every tid its element's root reads, the root's
 * own and its block table's four, as the attach reads them above.  Returns
 * the id before; the root's newest is put in *rootp.  Under hammer2_mntlk,
 * with no chain lock held.
 */
hammer2_tid_t
hammer2_pfs_raise_tid_cut(hammer2_pfs_t *pmp, int idx, hammer2_tid_t cut,
    hammer2_tid_t *rootp)
{
	hammer2_chain_t *chain;
	hammer2_blockref_t *bset;
	hammer2_tid_t old, root = 0;
	int i;

	old = READ_ONCE(pmp->modify_tid);
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	chain = hammer2_inode_chain(pmp->iroot, idx, HAMMER2_RESOLVE_ALWAYS);
	hammer2_inode_unlock(pmp->iroot);
	if (chain) {
		root = chain->bref.modify_tid;
		if (chain->error == 0) {	/* a bad block's ids are not read */
			bset = chain->data->ipdata.u.blockset.blockref;
			for (i = 0; i < HAMMER2_SET_COUNT; ++i)
				root = max(root, bset[i].modify_tid);
		}
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	hammer2_pfs_raise_tid(pmp, max(cut, root));
	*rootp = root;
	return (old);
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: the next file block written goes out at this transaction id, and
 * the PFS's own goes past it: two holders that each wrote one block at one
 * tid, which their counters reach by chance (section 7, rule 2).  Cleared
 * when it fires.  Debug build only.
 */
static unsigned long hammer2_write_tid_next;
module_param_named(write_tid_next, hammer2_write_tid_next, ulong, 0644);

void
hammer2_debug_write_tid(hammer2_inode_t *ip, hammer2_tid_t *tidp)
{
	unsigned long tid;

	if (READ_ONCE(hammer2_write_tid_next) == 0 ||
	    (tid = xchg(&hammer2_write_tid_next, 0)) == 0)
		return;
	pr_info("hammer2: a block's transaction id %016llx set to %016lx by write_tid_next\n",
	    (unsigned long long)*tidp, tid);
	*tidp = tid;
	hammer2_pfs_raise_tid(ip->pmp, tid);
#ifdef CONFIG_LOCKDEP
	ip->order_tid = 0;	/* below its order on purpose */
#endif
}
#endif

/* Linux: hammer2_pfslist by cluster id, under hammer2_mntlk as it is */
static DEFINE_HASHTABLE(hammer2_pfshash, 8);

static u32
hammer2_pfshash_key(const struct uuid *clid)
{
	return (jhash(clid, sizeof(*clid), 0));
}

hammer2_pfs_t *
hammer2_pfsalloc(hammer2_chain_t *chain, const hammer2_inode_data_t *ripdata,
    hammer2_dev_t *force_local)
{
	hammer2_pfs_t *pmp = NULL;
	hammer2_inode_t *iroot;
	hammer2_blockref_t *bset;	/* Linux */
	int i, j, fresh;

	/*
	 * Locate or create the PFS based on the cluster id.  If ripdata
	 * is NULL this is a spmp which is unique and is always allocated.
	 *
	 * If the device is mounted in local mode all PFSs are considered
	 * independent and not part of any cluster.
	 */
	if (ripdata && force_local == NULL) {
		/* XXX Linux: a hash, as a mount asks for every snapshot */
		HAMMER2_DEBUG_HOLD(hammer2_pfsalloc_walk_hold_ms,
		    "pfsalloc walk");
		hash_for_each_possible(hammer2_pfshash, pmp, clid_node,
		    hammer2_pfshash_key(&ripdata->meta.pfs_clid))
			if (pmp->force_local == NULL &&
			    bcmp(&pmp->pfs_clid, &ripdata->meta.pfs_clid,
			    sizeof(pmp->pfs_clid)) == 0)
				break;
		HAMMER2_DEBUG_HOLD(hammer2_pfsalloc_hold_ms, "pfsalloc");
	} else if (ripdata) {
		TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
			if (force_local != pmp->force_local)
				continue;
			if (pmp->pfs_names[0] &&
			    strcmp(pmp->pfs_names[0],
			    (const char *)ripdata->filename) == 0)
				break;
			/* Linux: the control for an unmount inside the walk */
			HAMMER2_DEBUG_HOLD(hammer2_pfsalloc_walk_hold_ms,
			    "pfsalloc walk");
		}
		/* Linux: the control for the callers' hammer2_mntlk */
		HAMMER2_DEBUG_HOLD(hammer2_pfsalloc_hold_ms, "pfsalloc");
	}

	/*
	 * Linux: a lease member admits no local element beside the one it
	 * has (doc/LEASE_PROTOCOL_DESIGN.md, section 4, route 2).  Its record
	 * and rows are its first local device's alone, so a second element
	 * would hold rows and a record no lease decision reads.  The element
	 * stays unattached until its device is opened again.  The member's
	 * volume lock is taken with the joining chain held, the order
	 * hammer2_flush_core() takes, and every caller passing a chain holds
	 * hammer2_mntlk, as the member test requires.  A snapshot's root, the
	 * ioctl's or a remote master's, carries a fresh cluster id, so the
	 * walk finds no PFS for it and its callers' use of chain->pmp holds.
	 */
	if (pmp && chain && force_local == NULL &&
	    hammer2_lease_member(pmp, NULL)) {
		hprintf("lease member admits no local element: %s left unattached\n",
		    (const char *)ripdata->filename);
		return (pmp);
	}
	/* Linux: a block in pieces is read on a PFS of one element alone */
	for (i = 0; pmp && chain && force_local == NULL &&
	    i < HAMMER2_MAXCLUSTER; ++i) {
		if (pmp->pfs_hmps[i] && ((hammer2_vol_opts(pmp->pfs_hmps[i]) |
		    hammer2_vol_opts(chain->hmp)) &
		    HAMMER2_VOL_OPT_SMALLBLOCKS)) {
			hprintf("%s is on a volume with small blocks, or its cluster is: left unattached\n",
			    (const char *)ripdata->filename);
			return (pmp);
		}
	}
	/*
	 * Linux: nor does a device mounted read-only join a PFS that is being
	 * written, whose next write would reach it with no recovery run.
	 */
	if (pmp && chain && force_local == NULL && chain->hmp->rdonly &&
	    pmp->mp && !pmp->rdonly) {
		hprintf("%s is on a device mounted read-only and its cluster is mounted read-write: left unattached\n",
		    (const char *)ripdata->filename);
		return (pmp);
	}

	if (pmp == NULL) {
		pmp = hmalloc(sizeof(*pmp), M_HAMMER2, M_WAITOK | M_ZERO);
		hammer2_dbg_pmp_born(pmp);	/* Linux */
		pmp->force_local = force_local;
		hammer2_trans_manage_init(pmp);
		hammer2_spin_init(&pmp->blockset_spin, "h2mp_bset");
		hammer2_xspin_init(&pmp->list_spin, "h2mp_list");
		pmp->soloq = alloc_percpu(struct hammer2_soloq);	/* Linux */
		/* without memory for it, hammer2_dirty_chains_add() counts here */
		raw_spin_lock_init(&pmp->inmem_dirty_chains.lock);
		(void)percpu_counter_init(&pmp->inmem_dirty_chains, 0,
		    GFP_KERNEL);	/* Linux */
		hammer2_lk_init(&pmp->trans_lock, "h2mp_tx");
		hammer2_lkc_init(&pmp->trans_cv, "h2mp_tx_cv");
		hammer2_lkc_init(&pmp->memory_cv, "h2memw");	/* Linux */
		hammer2_lk_init(&pmp->fsync_lock, "h2mp_fsync");	/* Linux */
		hammer2_xspin_init(&pmp->fsync_spin, "h2mp_fsspin");	/* Linux */
		init_rwsem(&pmp->save_gate);	/* Linux */
		INIT_DELAYED_WORK(&pmp->reap_work, hammer2_reap_work);	/* Linux */
		pmp->fsync_next = 1;	/* Linux */
		init_waitqueue_head(&pmp->fsync_lead);	/* Linux */
		init_waitqueue_head(&pmp->fsync_fill);	/* Linux */
		init_waitqueue_head(&pmp->fsync_wq[0]);	/* Linux */
		init_waitqueue_head(&pmp->fsync_wq[1]);	/* Linux */
		init_waitqueue_head(&pmp->lease_ack_wq);	/* Linux */
		INIT_DELAYED_WORK(&pmp->sync_work, hammer2_sync_work);	/* Linux */
		INIT_WORK(&pmp->save_work, hammer2_save_work);	/* Linux */
		for (i = 0; i < ARRAY_SIZE(pmp->writers.work); ++i) {
			pmp->writers.work[i].pmp = pmp;
			INIT_WORK(&pmp->writers.work[i].work,
			    hammer2_sync_writers_fn);	/* Linux */
		}
		pmp->fsync_last = jiffies - HAMMER2_SYNC_INTERVAL;
		pmp->sync_next = jiffies + HAMMER2_SYNC_INTERVAL;
		TAILQ_INIT(&pmp->syncq);
		TAILQ_INIT(&pmp->depq);
		TAILQ_INIT(&pmp->sbdev_list);	/* Linux */

		if (ripdata) {
			pmp->pfs_clid = ripdata->meta.pfs_clid;
			TAILQ_INSERT_TAIL(&hammer2_pfslist, pmp, mntentry);
			hash_add(hammer2_pfshash, &pmp->clid_node,
			    hammer2_pfshash_key(&pmp->pfs_clid)); /* Linux */
		} else {
			pmp->flags |= HAMMER2_PMPF_SPMP;
			TAILQ_INSERT_TAIL(&hammer2_spmplist, pmp, mntentry);
		}
	}

	/* Create the PFS's root inode. */
	fresh = 0;	/* Linux */
	if ((iroot = pmp->iroot) == NULL) {
		fresh = 1;	/* Linux */
		iroot = hammer2_inode_get(pmp, NULL, 1, -1);
		if (ripdata)
			iroot->meta = ripdata->meta;
		pmp->iroot = iroot;
		hammer2_inode_ref(iroot);
		hammer2_inode_unlock(iroot);
	}

	/* Stop here if no chain is passed in. */
	if (chain == NULL)
		goto done;

	/*
	 * When a chain is passed in we must add it to the PFS's root
	 * inode, update pmp->pfs_types[].
	 *
	 * When forcing local mode, mark the PFS as a MASTER regardless.
	 *
	 * At the moment empty spots can develop due to removals or failures.
	 * Ultimately we want to re-fill these spots but doing so might
	 * confused running code. XXX
	 */
	hammer2_inode_ref(iroot);
	/*
	 * Linux: the root inode is locked here under its chain, which the
	 * caller holds, the reverse of the order every path after mount
	 * uses, so the acquire records no order.  A root inode this call
	 * created is unreachable and the acquire warns if it ever has to
	 * wait.  One that already existed is not: the PFS may be mounted, or
	 * its sync thread may hold it for a pass, so a second element joining
	 * waits without the warning; hammer2_os.h says why neither can be
	 * waiting on the joining chain.  The level is the chain's, set before
	 * the lock is taken.
	 */
	hammer2_inode_lockdep_level(&iroot->lock, &chain->lock);
	if (fresh)
		hammer2_mtx_ex_fresh(&iroot->lock);
	else
		hammer2_mtx_ex_unordered(&iroot->lock);
	j = iroot->cluster.nchains;

	if (j == HAMMER2_MAXCLUSTER) {
		hprintf("cluster full\n");
		/* XXX fatal error? */
	} else {
		KKASSERT(chain->pmp == NULL);
		chain->pmp = pmp;
		hammer2_chain_ref(chain);
		iroot->cluster.array[j].chain = chain;
		if (force_local)
			pmp->pfs_types[j] = HAMMER2_PFSTYPE_MASTER;
		else
			pmp->pfs_types[j] = ripdata->meta.pfs_type;
		pmp->pfs_names[j] = hstrdup((const char *)ripdata->filename);
		if (hammer2_dev_is_conn(chain->hmp))	/* Linux */
			WRITE_ONCE(pmp->remote_ever, true);
		pmp->pfs_hmps[j] = chain->hmp;
		pmp->pfs_attach[j] =	/* XXX Linux */
		    atomic_fetchadd_64(&hammer2_attach_seq, 1) + 1;
		hammer2_spin_ex(&pmp->blockset_spin);
		pmp->pfs_iroot_blocksets[j] = chain->data->ipdata.u.blockset;
		hammer2_spin_unex(&pmp->blockset_spin);
		/*
		 * XXX Linux: the mount seeds the PFS's transaction id, but a
		 * synchronization thread runs on an element whose PFS is not
		 * mounted and takes its snapshot's cut from that id, which
		 * left unseeded sits below every key the element holds.  The
		 * root's own modify_tid lags the tids below it on media, on
		 * DragonFly's images too, while the entries of its block
		 * table carry the newest, so all five are read.
		 */
		hammer2_pfs_raise_tid(pmp, chain->bref.modify_tid);
		bset = chain->data->ipdata.u.blockset.blockref;
		for (i = 0; i < HAMMER2_SET_COUNT; ++i)
			hammer2_pfs_raise_tid(pmp, bset[i].modify_tid);

		/*
		 * XXX Linux: and its next inode number, which upstream seeds
		 * at the PFS's own mount.  A flush of the root writes the
		 * counter over the number on media (hammer2_flush.c), and a
		 * pass on a device mounted by another label flushes it: that
		 * wrote 0, the mount after it began at HAMMER2_INODE_START,
		 * and a create took the number, and the inode, of a file
		 * that was there.  A connection's element is left to the pass
		 * that copies it, which raises the counter to what it copied.
		 */
		if (HAMMER2_INUM_SEED && !hammer2_dev_is_conn(chain->hmp))
			hammer2_pfs_raise_inum(pmp, max_t(hammer2_tid_t,
			    HAMMER2_INODE_START,
			    chain->data->ipdata.meta.pfs_inum + 1));

		/*
		 * XXX Linux: a pass's snapshot also writes the root's settings
		 * from memory to every element, and those were the first
		 * joined element's: a SLAVE that was away put an old mode over
		 * the MASTER's.  Until a mount reads them they are a local
		 * MASTER's, of two the one changed last.
		 */
		if (ripdata && !hammer2_dev_is_conn(chain->hmp) &&
		    (pmp->flags & HAMMER2_PMPF_ROOTREAD) == 0 &&
		    pmp->pfs_types[j] == HAMMER2_PFSTYPE_MASTER &&
		    (iroot->meta.pfs_type != HAMMER2_PFSTYPE_MASTER ||
		    iroot->meta.ctime < ripdata->meta.ctime))
			iroot->meta = ripdata->meta;

		/*
		 * If the PFS is already mounted we must account
		 * for the mount_count here.
		 */
		if (pmp->mp) {
			++chain->hmp->mount_count;
			hammer2_bdiuse_link(pmp, j);	/* Linux */
		}
		++j;
	}
	iroot->cluster.nchains = j;
	hammer2_inum_unclear(pmp);	/* Linux */

	/*
	 * pfs_nmasters is the quorum's base: hammer2_cluster_check() takes
	 * it halved plus one, so it must not undercount or a cluster of two
	 * masters would decide on one.  Upstream computes it the same way,
	 * from the on-disk field first and the visible masters second.
	 *
	 * The on-disk field is what a master recorded about the cluster it
	 * belongs to, and is how this mount learns of masters it cannot
	 * see; MASTER PFSs are authoritative for it and refine it later.
	 * Masters are usually created with the field at 1, so the visible
	 * count is what detects that there are more.
	 */
	if (ripdata && pmp->pfs_nmasters < ripdata->meta.pfs_nmasters)
		pmp->pfs_nmasters = ripdata->meta.pfs_nmasters;
	{
		int count = 0;

		for (i = 0; i < iroot->cluster.nchains; ++i) {
			if (pmp->pfs_types[i] == HAMMER2_PFSTYPE_MASTER)
				++count;
		}
		if (pmp->pfs_nmasters < count)
			pmp->pfs_nmasters = count;
	}

	/*
	 * Create missing synchronization and support threads.
	 *
	 * Single-node masters (including snapshots) have nothing to
	 * synchronize and do not require this thread.
	 *
	 * Multi-node masters or any number of soft masters, slaves, copy,
	 * or other PFS types need the thread.
	 *
	 * Each thread is responsible for its particular cluster index.
	 * We use independent threads so stalls or mismatches related to
	 * any given target do not affect other targets.
	 *
	 * Upstream also creates the XOP helper threads here, which this port
	 * replaced with synchronous XOPs; see hammer2_xop_start_except().
	 */
	for (i = 0; i < iroot->cluster.nchains; ++i) {
		/*
		 * Single-node masters (including snapshots) have nothing
		 * to synchronize and will make direct xops support calls,
		 * thus they do not require this thread.
		 *
		 * Note that there can be thousands of snapshots.  We do not
		 * want to create thousands of threads.
		 */
		if (pmp->pfs_nmasters <= 1 &&
		    pmp->pfs_types[i] == HAMMER2_PFSTYPE_MASTER) {
			continue;
		}

		/*
		 * XXX Linux: a slot with no element is a hole a departure left,
		 * and an element that rejoins takes a new slot at nchains, so
		 * the hole stays.  Upstream starts a thread for it here.  Every
		 * teardown stops the thread of the slot it empties, none stops
		 * a thread started on a slot already empty, and the PFS was
		 * freed under it: the thread's next poll ran freed memory, and
		 * after an rmmod freed text.
		 */
		if (iroot->cluster.array[i].chain == NULL)
			continue;

		/*
		 * XXX Linux: a remote element's slot (hammer2_remote_register())
		 * is written by the host that owns it, never by a pass here, whose
		 * every poll the device's read-only open would refuse.  Its link's
		 * end empties the slot and stops no thread, so a thread here would
		 * run passes on an empty slot that an unmount's freeze, which skips
		 * empty slots, does not stop before its last sync.  Every caller
		 * holds hammer2_mntlk, under which a slot is detached.
		 */
		if (hammer2_dev_is_conn(pmp->pfs_hmps[i]))
			continue;

		/*
		 * Sync support thread
		 */
		if (pmp->sync_thrs[i].td == NULL) {
			hammer2_thr_create(&pmp->sync_thrs[i], pmp, NULL,
					   "h2nod", i, -1,
					   hammer2_primary_sync_thread);
		}
	}

	hammer2_assert_cluster(&iroot->cluster);

	hammer2_mtx_unlock(&iroot->lock);
	hammer2_inode_drop(iroot);
done:
	return (pmp);
}

/* XXX Linux: __unused is the kernel's own name. */
void
hammer2_pfsdealloc(hammer2_pfs_t *pmp, int clindex,
    int destroying __maybe_unused)
{
	hammer2_inode_t *iroot;
	hammer2_chain_t *chain;

	/*
	 * Cleanup our reference on iroot.  iroot is (should) not be needed
	 * by the flush code.
	 */
	iroot = pmp->iroot;
	if (iroot) {
		/*
		 * Stop synchronizing
		 *
		 * XXX flush after acquiring the iroot lock.
		 * XXX clean out the cluster index from all inode structures.
		 *
		 * XXX Linux: frozen and cleaned first, as hammer2_pfsfree_scan()
		 * does.  The caller holds hammer2_mntlk, so a pass the stop
		 * ends has its snapshot's delete refused, and the record of
		 * it would leave with the thread.
		 */
		hammer2_thr_freeze(&pmp->sync_thrs[clindex]);
		hammer2_sync_snap_cleanup(&pmp->sync_thrs[clindex]);
		hammer2_thr_delete(&pmp->sync_thrs[clindex]);

		/* Remove the cluster index from the group. */
		hammer2_mtx_ex(&iroot->lock);
		chain = iroot->cluster.array[clindex].chain;
		iroot->cluster.array[clindex].chain = NULL;
		pmp->pfs_types[clindex] = HAMMER2_PFSTYPE_NONE;
		/*
		 * XXX Linux: the name too.  Upstream leaves it for
		 * hammer2_pfsfree_scan() at the device's teardown, which never
		 * runs for a PFS that hammer2_pfs_delete_byname() frees at its
		 * last element: kmemleak read one string per snapshot pass, 30
		 * of 30 on 2026-10-18, and one for a deleted lone PFS.  A freed
		 * name also keeps a lookup by label from matching the slot.
		 */
		if (pmp->pfs_names[clindex]) {
			hstrfree(pmp->pfs_names[clindex]);
			pmp->pfs_names[clindex] = NULL;
		}
		hammer2_inode_uncache(iroot);	/* XXX Linux */
		hammer2_mtx_unlock(&iroot->lock);

		/* Release the chain. */
		if (chain) {
			/*
			 * XXX Linux: a chain that outlives its PFS keeps a
			 * pointer to one about to be freed, and the drop below
			 * reaches hammer2_chain_lastdrop(), which reads
			 * chain->pmp through hammer2_pfs_memory_wakeup().  That
			 * dereferences it, so a chain dropped after its PFS is
			 * freed faults on vmalloc memory.  pfsfree_scan() clears
			 * the pointer before the same drop for the chains in the
			 * PFS root's cluster, and this path, reached from the
			 * pfs-delete ioctl, does not.  All four origin trees
			 * carry this drop uncleared, so this is a carried defect
			 * fixed here first; a NULL pmp is a state the chain code
			 * expects, and every read of chain->pmp tests it.
			 */
			hammer2_chain_keep_drain(chain->hmp);	/* Linux */
			chain->pmp = NULL;
			atomic_set_int(&chain->flags, HAMMER2_CHAIN_RELEASE);
			hammer2_chain_drop(chain);
		}
	}
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * XXX Linux: see hammer2_os.h. Sixteen is more PFSes than a teardown of
 * one device frees, and the ring wrapping loses the oldest rather than
 * reporting a chain as clean, which is the safe direction for a probe.
 */
#define HAMMER2_DEAD_PMPS	16
static const void *hammer2_dead_pmp[HAMMER2_DEAD_PMPS];
static unsigned int hammer2_dead_pmp_next;

void
__hammer2_dbg_pmp_died(const void *pmp)
{
	hammer2_dead_pmp[hammer2_dead_pmp_next % HAMMER2_DEAD_PMPS] = pmp;
	hammer2_dead_pmp_next++;
}

int
__hammer2_dbg_pmp_dead(const void *pmp)
{
	int i;

	for (i = 0; i < HAMMER2_DEAD_PMPS; i++)
		if (hammer2_dead_pmp[i] == pmp)
			return (1);
	return (0);
}

/*
 * An address the allocator hands out again is a live PFS, and left in
 * the ring every chain of the new PFS read as carrying a freed one.
 */
void
__hammer2_dbg_pmp_born(const void *pmp)
{
	int i;

	for (i = 0; i < HAMMER2_DEAD_PMPS; i++)
		if (hammer2_dead_pmp[i] == pmp)
			hammer2_dead_pmp[i] = NULL;
}
#endif

void
hammer2_pfsfree(hammer2_pfs_t *pmp)
{
	hammer2_inode_t *iroot;
	hammer2_chain_t *chain;
	hammer2_dev_t *hmp;	/* Linux */
	int i, chains_still_present = 0;

	KKASSERT(!(pmp->flags & HAMMER2_PMPF_WAITING));

#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * XXX Linux: unhashed on purpose.  The unmount of a filled volume
	 * faults reading chain->pmp->mp, and the question is whether the
	 * PFS it faults on is one this teardown has already released, which
	 * can only be answered by comparing this address against the one
	 * the oops prints.  Debug builds only.
	 */
	hprintf("freeing pmp %px\n", pmp);
#endif

	TAILQ_FOREACH(hmp, &hammer2_mntlist, mntentry)	/* Linux */
		hammer2_savelog_forget(hmp, pmp);

	/* Cleanup our reference on iroot. */
	if (pmp->flags & HAMMER2_PMPF_SPMP)
		TAILQ_REMOVE(&hammer2_spmplist, pmp, mntentry);
	else {
		TAILQ_REMOVE(&hammer2_pfslist, pmp, mntentry);
		hash_del(&pmp->clid_node);	/* Linux */
	}

	/* Clean up iroot. */
	iroot = pmp->iroot;
	if (iroot) {
		for (i = 0; i < iroot->cluster.nchains; ++i) {
			hammer2_thr_delete(&pmp->sync_thrs[i]);
			chain = iroot->cluster.array[i].chain;
			if (chain && !RB_EMPTY(&chain->core.rbtree))
				chains_still_present = 1;
		}
		/*
		 * XXX Linux: and every slot past nchains.  hammer2_pfsfree_scan()
		 * trims nchains to 0 before calling here, so the loop above
		 * stops nothing on that path, and a thread left on a slot that
		 * is no longer counted (hammer2_remote_detach() stops none)
		 * would outlive the PFS it reads.  An empty slot returns at once.
		 */
		for (i = iroot->cluster.nchains; i < HAMMER2_MAXCLUSTER; ++i)
			hammer2_thr_delete(&pmp->sync_thrs[i]);
		KASSERTMSG(iroot->refs == 1,
		    "iroot inum %016llx refs %d not 1",
		    (long long)iroot->meta.inum, iroot->refs);
		hammer2_inode_drop(iroot);
		pmp->iroot = NULL;
	}

	/* Free remaining pmp resources. */
	if (chains_still_present) {
		KKASSERT(pmp->mp);
		hprintf("PFS still in use\n");
	} else {
		/*
		 * XXX Linux: every chain that still names this PFS must stop
		 * naming it before the storage goes, or the next drop of that
		 * chain reads a freed pmp.  hammer2_chain_lastdrop() calls
		 * hammer2_pfs_memory_wakeup(chain->pmp, -1), which dereferences
		 * it, and chain_drop is reached from 59 sites, so guarding the
		 * callers is not a repair.  The guard above counts the chains
		 * in the PFS root's cluster only, which is upstream's, and it
		 * is the under-count: the ordinary inodes this PFS still holds
		 * have clusters too, and eviction has not reached them yet, so
		 * the pmp was freed with their chains still pointing at it and
		 * the fault landed wherever those chains were dropped later.
		 * Measured on the KASAN guest as a vmalloc-out-of-bounds read
		 * of 8 bytes in hammer2_chain_drop, reached from
		 * hammer2_inode_repoint() under evict at an unmount, 278 s
		 * after the flush that had already marked the device in error;
		 * umount then exits with interrupts disabled and the domain
		 * wedges.  A NULL pmp is a state the chain code expects, and
		 * every read of chain->pmp tests it.
		 */
		hammer2_inum_hash_forget(pmp);

		hammer2_spin_destroy(&pmp->blockset_spin);
		hammer2_spin_destroy(&pmp->list_spin);
		free_percpu(pmp->soloq);	/* Linux */
		percpu_counter_destroy(&pmp->inmem_dirty_chains);
		hammer2_lk_destroy(&pmp->trans_lock);
		hammer2_lkc_destroy(&pmp->trans_cv);
		hammer2_lkc_destroy(&pmp->memory_cv);	/* Linux */
		hammer2_lk_destroy(&pmp->fsync_lock);	/* Linux */
		hammer2_spin_destroy(&pmp->fsync_spin);	/* Linux */
		hammer2_dbg_pmp_died(pmp);
		/* XXX Linux: hfree() after a grace period, hammer2_d_revalidate() */
		adjust_malloc_leak(-(int)sizeof(*pmp), M_HAMMER2);
		kvfree_rcu_mightsleep(pmp);
	}
}

/*
 * XXX Linux: a chain under a PFS root that the PFS's last sync could not
 * flush stays in the device's tree after the PFS is freed, naming it, and
 * the next flush of that device reads the freed PFS through it.  Measured
 * on a lease replica's full device: an inode chain the flush left with
 * UPDATE, its inode evicted, so the inode hash hammer2_pfsfree() walks no
 * longer reached it, faulted the unmount's sync of the next PFS.  Every
 * chain in memory under the root stops naming the PFS; a NULL pmp is the
 * state the chain code expects of a chain no PFS owns.  The parent's spin
 * is let go around the recursion, each child held by a reference, as
 * hammer2_unmount_scrap() does.
 */
static void
hammer2_pfs_unbind_chains(hammer2_chain_t *parent, hammer2_pfs_t *pmp)
{
	hammer2_chain_t *chain, *next;

	if (parent->pmp == pmp)
		WRITE_ONCE(parent->pmp, NULL);
	hammer2_spin_ex(&parent->core.spin);
	chain = RB_MIN(hammer2_chain_tree, &parent->core.rbtree);
	if (chain)
		hammer2_chain_ref(chain);
	hammer2_spin_unex(&parent->core.spin);
	while (chain) {
		hammer2_pfs_unbind_chains(chain, pmp);
		hammer2_spin_ex(&parent->core.spin);
		next = RB_NEXT(hammer2_chain_tree, &parent->core.rbtree, chain);
		if (next)
			hammer2_chain_ref(next);
		hammer2_spin_unex(&parent->core.spin);
		hammer2_chain_drop(chain);
		chain = next;
	}
}

void
hammer2_pfsfree_scan(hammer2_dev_t *hmp, int which)
{
	hammer2_pfs_t *pmp;
	hammer2_inode_t *iroot;
	hammer2_chain_t *rchain;
	struct hammer2_pfslist *wlist;
	int i;

	if (which == 0)
		wlist = &hammer2_pfslist;
	else
		wlist = &hammer2_spmplist;
again:
	TAILQ_FOREACH(pmp, wlist, mntentry) {
		if ((iroot = pmp->iroot) == NULL)
			continue;

		/* Determine if this PFS is affected. */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i)
			if (pmp->pfs_hmps[i] == hmp)
				break;
		if (i == HAMMER2_MAXCLUSTER)
			continue;

		/*
		 * XXX Linux: a remote element's slot never names a device
		 * being unmounted, so it would be left and the PFS would
		 * outlive its last local element; it leaves first, under the
		 * hammer2_mntlk every caller holds.  It stays with another
		 * local element: nothing would register it again before a
		 * redial, and the sync below asks no peer.
		 */
		for (i = 0; i < iroot->cluster.nchains; ++i)
			if (iroot->cluster.array[i].chain &&
			    pmp->pfs_hmps[i] != hmp &&
			    !hammer2_dev_is_conn(pmp->pfs_hmps[i]))
				break;
		if (i == iroot->cluster.nchains)
			hammer2_remote_detach_pmp(pmp);

#if defined(HAMMER2_LOCKDEBUG)
		hprintf("pfsfree_scan which %d syncing pmp %px\n",
		    which, pmp);
#endif
		/*
		 * Make sure all synchronization threads are locked
		 * down.
		 *
		 * XXX Linux: before the sync rather than after it, as
		 * upstream has it.  A pass between the two can modify a
		 * slave's chains after the last sync of an unmount, and the
		 * unmount then finds chains the final sync never saw.
		 */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == NULL)
				continue;
			hammer2_thr_freeze_async(&pmp->sync_thrs[i]);
		}
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == NULL)
				continue;
			hammer2_thr_freeze(&pmp->sync_thrs[i]);
		}

		/*
		 * XXX Linux: a snapshot a thread's last pass could not delete,
		 * its try-lock refused by the hammer2_mntlk this teardown
		 * holds, is deleted here under that lock, while the device it
		 * is on is alive and the element names are.  The delete frees
		 * a PFS on this list, so the walk restarts.
		 */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == NULL)
				continue;
			if (hammer2_sync_snap_cleanup(&pmp->sync_thrs[i]))
				goto again;
		}

		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);

		/*
		 * Lock the inode and clean out matching chains.
		 * Note that we cannot use hammer2_inode_lock_*()
		 * here because that would attempt to validate the
		 * cluster that we are in the middle of ripping
		 * apart.
		 */
		hammer2_mtx_ex(&iroot->lock);

		/* Remove the chain from matching elements of the PFS. */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] != hmp)
				continue;
			hammer2_thr_delete(&pmp->sync_thrs[i]);
			rchain = iroot->cluster.array[i].chain;
			iroot->cluster.array[i].chain = NULL;
			pmp->pfs_types[i] = HAMMER2_PFSTYPE_NONE;
			if (pmp->pfs_names[i]) {
				hstrfree(pmp->pfs_names[i]);
				pmp->pfs_names[i] = NULL;
			}
			if (rchain) {
				/*
				 * XXX A chain that outlives this drop keeps
				 * a pointer to a PFS about to be freed, and
				 * the flush this teardown runs next reads
				 * chain->pmp->mp through it.  Measured on a
				 * volume filled to ENOSPC: the PFS root
				 * chain is still ONRBTREE with an UPDATE the
				 * full volume never let complete, the drop
				 * does not free it, and the read faults.
				 * Clearing it is what this function already
				 * does for vchain and fchain below when the
				 * same PFS is the super-root's, and a NULL
				 * pmp is a state the chain code expects: it
				 * is what a super-root chain carries, and
				 * every read of chain->pmp tests it first.
				 * The chains under it too (just above).
				 */
				hammer2_pfs_unbind_chains(rchain, pmp);
				hammer2_chain_drop(rchain);
				/* focus hint */
				if (iroot->cluster.focus == rchain)
					iroot->cluster.focus = NULL;
			}
			pmp->pfs_hmps[i] = NULL;
		}
		hammer2_inode_uncache(iroot);	/* XXX Linux */
		hammer2_mtx_unlock(&iroot->lock);

		/* Cleanup trailing chains.  Gaps may remain. */
		for (i = HAMMER2_MAXCLUSTER - 1; i >= 0; --i)
			if (pmp->pfs_hmps[i])
				break;
		iroot->cluster.nchains = i + 1;
		hammer2_inum_unclear(pmp);	/* Linux */

		/* If the PMP has no elements remaining we can destroy it. */
		if (iroot->cluster.nchains == 0) {
			/*
			 * If this was the hmp's spmp, we need to clean
			 * a little more stuff out.
			 */
			if (hmp->spmp == pmp) {
				hmp->spmp = NULL;
				hmp->vchain.pmp = NULL;
				hmp->fchain.pmp = NULL;
			}

			/* Free the pmp and restart the loop. */
			hammer2_pfsfree(pmp);
			goto again;
		}

		/*
		 * If elements still remain we need to set the REMASTER
		 * flag and unfreeze it.
		 */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == NULL)
				continue;
			hammer2_thr_remaster(&pmp->sync_thrs[i]);
			hammer2_thr_unfreeze(&pmp->sync_thrs[i]);
		}
	}
}

/*
 * Drop every chain parked under parent with UPDATE or MODIFIED set after
 * the final sync of an unmount, children first.  The parked chain holds
 * no ref, so the ref taken here is the one the last drop releases, and
 * with the flags cleared and no children left the drop frees it and
 * removes it from parent's tree.  A chain still referenced by someone is
 * left alone rather than looped on.
 *
 * Each chain's line is rate-limited, so the lines alone cap a count at
 * the burst: two teardowns that scrapped thousands of inodes printed ten
 * lines each and no "suppressed" line, since that prints only on a later
 * call.  sc counts every chain scrapped, and the caller prints the count
 * once, unlimited.
 */
struct hammer2_scrap_count {
	int		inode;
	int		indirect;
	int		data;
	int		other;
	hammer2_key_t	ilo;
	hammer2_key_t	ihi;
};

static void
hammer2_unmount_scrap(hammer2_chain_t *parent, struct hammer2_scrap_count *sc)
{
	hammer2_chain_t *chain, *next;

	hammer2_spin_ex(&parent->core.spin);
	RB_FOREACH_SAFE(chain, hammer2_chain_tree, &parent->core.rbtree,
	    next) {
		if (chain->refs != 0)
			continue;
		hammer2_chain_ref(chain);
		hammer2_spin_unex(&parent->core.spin);

		hammer2_unmount_scrap(chain, sc);
		switch (chain->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			++sc->inode;
			if (chain->bref.key < sc->ilo)
				sc->ilo = chain->bref.key;
			if (chain->bref.key > sc->ihi)
				sc->ihi = chain->bref.key;
			break;
		case HAMMER2_BREF_TYPE_INDIRECT:
			++sc->indirect;
			break;
		case HAMMER2_BREF_TYPE_DATA:
			++sc->data;
			break;
		default:
			++sc->other;
			break;
		}
		hprintf("scrapping unflushed %s %016llx/%d flags %08x\n",
		    hammer2_breftype_to_str(chain->bref.type),
		    (long long)chain->bref.key, chain->bref.keybits,
		    chain->flags);
		if (chain->flags & HAMMER2_CHAIN_MODIFIED) {
			atomic_clear_int(&chain->flags, HAMMER2_CHAIN_MODIFIED);
			this_cpu_add(hammer2_count_chain_modified, -1);
		}
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_UPDATE);
		hammer2_chain_drop(chain);

		hammer2_spin_ex(&parent->core.spin);
	}
	hammer2_spin_unex(&parent->core.spin);
}

/*
 * Upstream calls this from its vfs_init, where on Linux it can only read
 * globals the module loader has just zeroed.  It is moved to the unload
 * path, which is where the counters can be anything but zero and so the
 * only place the check can fail.  Zero here is the healthy signature at
 * unload and the inert one at load, and reading it in the wrong place
 * would have made a leak check that cannot report a leak.
 */
static int
hammer2_assert_clean(void)
{
	int error = 0;

	if (hammer2_count(hammer2_count_inode_allocated) > 0) {
		hprintf("%d inode left\n", hammer2_count(hammer2_count_inode_allocated));
		error = EINVAL;
	}
	KKASSERT(hammer2_count(hammer2_count_inode_allocated) == 0);

	if (hammer2_count(hammer2_count_chain_allocated) > 0) {
		hprintf("%d chain left\n", hammer2_count(hammer2_count_chain_allocated));
#if defined(HAMMER2_LOCKDEBUG)
		hammer2_chain_dump_live();	/* Linux */
#endif
		error = EINVAL;
	}
	KKASSERT(hammer2_count(hammer2_count_chain_allocated) == 0);

	if (hammer2_count(hammer2_count_chain_modified) > 0) {
		hprintf("%d modified chain left\n",
		    hammer2_count(hammer2_count_chain_modified));
		error = EINVAL;
	}
	KKASSERT(hammer2_count(hammer2_count_chain_modified) == 0);

	if (hammer2_count(hammer2_count_dio_allocated) > 0) {
		hprintf("%d dio left\n", hammer2_count(hammer2_count_dio_allocated));
		error = EINVAL;
	}
	KKASSERT(hammer2_count(hammer2_count_dio_allocated) == 0);

	/*
	 * XXX Linux: upstream asserts each count.  With the assertions
	 * compiled out a leak was a line above and nothing else, and no
	 * run's count of kernel reports reads those lines: the slab warns
	 * for an inode left at unload, and nothing does for a chain or a
	 * DIO, which no cache holds.  One warning per load, as the
	 * assertion would have been one panic.
	 */
	WARN_ONCE(error, "hammer2: objects left allocated with nothing mounted\n");

	return (error);
}

/*
 * XXX Linux: upstream derives this from desiredvnodes, FreeBSD's target
 * size for the vnode cache, which is itself derived from physical
 * memory.  Linux exports no equivalent, so the derivation is made from
 * physical memory directly and upstream's clamp of the chains is kept.
 * The high end is reached at 40 GiB of RAM for the saved chains, 20 GiB for
 * the dirty ones and 10 GiB for the inodes, which holds unwritten new files
 * to about 1 GiB; the factor of five to saved_chains is upstream's.
 *
 * hammer2_limit_dirty_chains and hammer2_limit_dirty_inodes are
 * upstream's sysctls, and the two limits hammer2_pfs_memory_wait()
 * stalls a writer at; the BSD ports dropped the wait and kept only the
 * first as a local, so nothing there reads either.  Carried here since
 * 2026-09-06, when a tree of six hundred thousand files pinned 2.4 GiB
 * of unreclaimable slab between one sync and the next.
 *
 * That is 4 KiB a file, and a new file is one inode and two chains, so the
 * limits are the counts at which they take a tenth of memory, the share of
 * dirty pages the kernel starts to write at (vm.dirty_background_ratio).
 * The syncer starts at half of each.  At upstream's, 4% of memory and
 * 65536 inodes at most, every task that changed something stopped 0.2 to
 * 0.4 s for one of them creating 40000 files.
 */
static void
hammer2_init_limits(void)
{
	unsigned long saved_chains = totalram_pages() / 10;
	unsigned long dirty_chains = totalram_pages() / 5;
	unsigned long dirty_inodes = totalram_pages() / 10;

	if (dirty_chains > HAMMER2_LIMIT_DIRTY_CHAINS)
		dirty_chains = HAMMER2_LIMIT_DIRTY_CHAINS;
	if (dirty_chains < 1000)
		dirty_chains = 1000;
	if (dirty_inodes > HAMMER2_LIMIT_DIRTY_INODES)
		dirty_inodes = HAMMER2_LIMIT_DIRTY_INODES;
	if (dirty_inodes < 100)
		dirty_inodes = 100;
	hammer2_limit_dirty_chains = (long)dirty_chains;
	hammer2_limit_dirty_inodes = (long)dirty_inodes;
	saved_chains = clamp(saved_chains, 1000, HAMMER2_LIMIT_DIRTY_CHAINS);
	hammer2_limit_saved_chains = (int)(saved_chains * 5);
}

/*
 * XXX Linux: the mount options.
 *
 * FreeBSD's mount_hammer2 hands the kernel an int of HMNT2_* bits under
 * the name "hflags", because that is what nmount(2) gives it.  Only two
 * bits are defined, and hammer2_mount() rejects one of them outright:
 * HMNT2_LOCAL is broken in DragonFly, so the whole of hflags that a
 * mount can actually set is HMNT2_EMERG.  A single named flag is what
 * Linux would spell that, so this port does, and there is no numeric
 * hflags option to get wrong.  hammer2_mount.h keeps the bits, since
 * the carried core reads pmp->hflags against them.
 *
 * "source" is not here.  Returning -ENOPARAM for a key this table does
 * not know sends it to vfs_parse_fs_param_source(), which is the
 * generic handling and sets fc->source; read at v7.2 in
 * fs/fs_context.c, vfs_parse_fs_param().  The device-and-label split
 * that FreeBSD does on its "from" option happens where fc->source is
 * final, which is ->get_tree and not here.
 */
enum hammer2_param {
	Opt_emerg,
	Opt_pagesums,			/* Linux: hammer2_page_sums() */
	Opt_savelog,			/* Linux: hammer2_savelog.c */
	Opt_nosavelog,
	Opt_smallblocks,		/* Linux: hammer2_write_pieces() */
	Opt_nosmallblocks,
	Opt_cluster_fd,
	Opt_cluster_tls,		/* Linux: the link's TLS, as RECLUSTER's */
	Opt_cluster_tls_role,
	Opt_cluster_tls_keyring,
	Opt_cluster_tls_key,
	Opt_cluster_tls_clid,
};

static const struct constant_table hammer2_param_tls[] = {
	{ "psk",	HAMMER2_LINK_TLS_PSK },
	{}
};

static const struct constant_table hammer2_param_tls_role[] = {
	{ "client",	HAMMER2_LINK_TLS_CLIENT },
	{ "server",	HAMMER2_LINK_TLS_SERVER },
	{}
};

static const struct fs_parameter_spec hammer2_fs_parameters[] = {
	fsparam_flag("emerg", Opt_emerg),
	fsparam_flag("pagesums", Opt_pagesums),
	fsparam_flag("savelog", Opt_savelog),
	fsparam_flag("nosavelog", Opt_nosavelog),
	fsparam_flag("smallblocks", Opt_smallblocks),
	fsparam_flag("nosmallblocks", Opt_nosmallblocks),
	fsparam_s32("cluster_fd", Opt_cluster_fd),
	fsparam_enum("cluster_tls", Opt_cluster_tls, hammer2_param_tls),
	fsparam_enum("cluster_tls_role", Opt_cluster_tls_role,
	    hammer2_param_tls_role),
	fsparam_s32("cluster_tls_keyring", Opt_cluster_tls_keyring),
	fsparam_s32("cluster_tls_key", Opt_cluster_tls_key),
	fsparam_string("cluster_tls_clid", Opt_cluster_tls_clid),
	{}
};

/*
 * The fs_context private state.  FreeBSD reads its options straight out
 * of the mount structure inside hammer2_mount(); Linux parses them one
 * at a time, before there is a super_block, so they have to be kept
 * somewhere until ->get_tree runs.
 */
struct hammer2_fs_context {
	int	hflags;
	int	cluster_fd;	/* -1 unless the mount passed one */
	struct hammer2_link_tls tls;	/* zeroed is no TLS */
};

static int
hammer2_parse_param(struct fs_context *fc, struct fs_parameter *param)
{
	struct hammer2_fs_context *ctx = fc->fs_private;
	struct fs_parse_result result;
	int opt;

	opt = fs_parse(fc, hammer2_fs_parameters, param, &result);
	if (opt < 0)
		return (opt);	/* Linux: -ENOPARAM falls through to source */

	switch (opt) {
	case Opt_emerg:
		ctx->hflags |= HMNT2_EMERG;
		break;
	case Opt_pagesums:
		ctx->hflags |= HMNT2_PAGESUMS;
		break;
	case Opt_savelog:
		ctx->hflags |= HMNT2_SAVELOG;
		break;
	case Opt_nosavelog:
		ctx->hflags |= HMNT2_NOSAVELOG;
		break;
	case Opt_smallblocks:
		ctx->hflags |= HMNT2_SMALLBLOCKS;
		break;
	case Opt_nosmallblocks:
		ctx->hflags |= HMNT2_NOSMALLBLOCKS;
		break;
	case Opt_cluster_fd:
		ctx->cluster_fd = result.int_32;
		break;
	case Opt_cluster_tls:
		ctx->tls.mode = result.uint_32;
		break;
	case Opt_cluster_tls_role:
		ctx->tls.role = result.uint_32;
		break;
	case Opt_cluster_tls_keyring:
		ctx->tls.keyring = result.int_32;
		break;
	case Opt_cluster_tls_key:
		if (ctx->tls.nkeys == HAMMER2_LINK_TLS_MAXKEYS)
			return (invalfc(fc, "more than %d cluster_tls_key",
			    HAMMER2_LINK_TLS_MAXKEYS));
		ctx->tls.keys[ctx->tls.nkeys++] = result.int_32;
		break;
	case Opt_cluster_tls_clid:
		/* binds to the cluster_tls_key before it; stage 5.5 */
		if (ctx->tls.nkeys == 0)
			return (invalfc(fc, "cluster_tls_clid before any cluster_tls_key"));
		if (ctx->tls.nbind == HAMMER2_LINK_TLS_MAXBIND)
			return (invalfc(fc, "more than %d cluster_tls_clid",
			    HAMMER2_LINK_TLS_MAXBIND));
		if (guid_parse(param->string,
		    (guid_t *)&ctx->tls.bind[ctx->tls.nbind].clid))
			return (invalfc(fc, "cluster_tls_clid is not a uuid"));
		ctx->tls.bind[ctx->tls.nbind++].slot = ctx->tls.nkeys - 1;
		break;
	default:
		return (-EINVAL);
	}

	return (0);
}

static void
hammer2_free_fs_context(struct fs_context *fc)
{
	kfree(fc->fs_private);
	fc->fs_private = NULL;
}

/*
 * The device half of FreeBSD's hammer2_mount().  Given fc->source, this
 * ends with an hmp on hammer2_mntlist whose volumes are open, whose
 * vchain and fchain are set up, whose super-root inode is read, and whose
 * PFSs are on hammer2_pfslist.  The PFS half, which picks one of those
 * PFSs by label and builds a root inode and a root dentry, is what
 * remains.
 *
 * Two orderings differ from FreeBSD and neither is a preference.
 *
 * sget_fc() comes before the device is opened, where FreeBSD is handed a
 * struct mount and opens whenever it likes.  Opening a block device
 * claims it for a holder, the holder ops any filesystem passes are
 * fs_holder_ops, and all four of its callbacks start at
 * bdev_super_lock(), which does sb = bdev->bd_holder and then requires
 * s_root and SB_ACTIVE.  The holder has to be a live superblock, so
 * there has to be one before the open.  btrfs orders it the same way.
 * Both read at the kernel of record.
 *
 * The superblock is created with a NULL test function, so every mount
 * gets a fresh one and sget_fc() never hands back an existing
 * superblock.  That is deliberate: upstream answers "is this PFS already
 * mounted" with an explicit pmp->mp check, and a test function would be
 * a second answer to the same question that could disagree with the
 * first.  One question, one place.
 */
static int hammer2_remount_impl(hammer2_dev_t *);	/* Linux: the replica's device */
static int hammer2_remount_pfs(hammer2_pfs_t *);	/* Linux */

static int
hammer2_get_tree(struct fs_context *fc)
{
	struct hammer2_fs_context *ctx = fc->fs_private;
	struct super_block *sb;
	struct inode *root_inode;
	hammer2_dev_t *hmp = NULL, *hmp_tmp, *force_local;
	hammer2_dev_t *mhmp = NULL;	/* Linux: a lease member's device */
	hammer2_pfs_t *pmp = NULL, *spmp;
	hammer2_devvp_list_t devvpl;
	hammer2_devvp_t *e, *e_tmp;
	hammer2_chain_t *parent, *schain, *chain;
	const hammer2_inode_data_t *ripdata;
	hammer2_key_t key_dummy, key_next, lhc;
	hammer2_xop_head_t *xop;
	char *devstr, *label;
	int rdonly = (fc->sb_flags & SB_RDONLY) != 0;
	int i, error, devvp_found, lease = 0, member;

	/*
	 * XXX Linux: FreeBSD reads the device out of the "from" mount
	 * option and errors if it is absent.  fc->source is the same
	 * string, and it is checked here for the same reason: this
	 * filesystem is FS_REQUIRES_DEV, but the VFS only enforces that
	 * through get_tree_bdev(), which a multi-device filesystem cannot
	 * use.  Nothing else would reject a bare "mount -t hammer2 none".
	 */
	if (fc->source == NULL || fc->source[0] == '\0')
		return (-EINVAL);	/* Linux: the VFS half is negative */

	/*
	 * A read-write mount runs upstream's flush recovery below, in
	 * hammer2_recovery() and hammer2_fixup_pfses(), which the shipped
	 * module refused from 0.3 until the recovery had been measured: on
	 * an image DragonFly was cut off writing, on a header rewritten so
	 * the freemap lagged (script/cut-flush.sh), and across the 0.6
	 * crash matrix on media both this port and the FreeBSD port wrote
	 * (script/crash-matrix.sh).  A read-only mount runs none of it,
	 * upstream making the recovery conditional on the mount being
	 * writable, and hammer2_reconfigure() runs the same two on the
	 * transition rather than letting a remount reach the writable
	 * state with nothing replayed.
	 */

	/*
	 * XXX Linux: FreeBSD copies the device string into an MNAMELEN
	 * stack buffer because the '@' split writes a NUL into it.  A
	 * private copy is still needed for that reason, but it is taken
	 * on the heap and sized to the string: MNAMELEN is 1024 and this
	 * is a kernel stack.  fc->source itself must not be written to,
	 * because a later reconfigure and every mount error message read
	 * it back whole.
	 */
retry:					/* Linux: see the pmp->mp check */
	hmp = NULL;
	pmp = NULL;
	devstr = hstrdup(fc->source);
	debug_hprintf("devstr \"%s\"\n", devstr);

	/*
	 * Extract device and label, automatically mount @DATA if no label
	 * specified.  Error out if no label or device is specified.  This is
	 * a convenience to match the default label created by newfs_hammer2,
	 * our preference is that a label always be specified.
	 *
	 * NOTE: We allow 'mount @LABEL <blah>'... that is, a mount command
	 *	 that does not specify a device, as long as some HAMMER2 label
	 *	 has already been mounted from that device.  This makes
	 *	 mounting snapshots a lot easier.
	 */
	label = strchr(devstr, '@');
	if (label == NULL || label[1] == 0) {
		/*
		 * DragonFly HAMMER2 uses either "BOOT", "ROOT" or "DATA"
		 * based on label[-1].
		 */
		label = "DATA";
	} else {
		*label = '\0';
		label++;
	}

	debug_hprintf("device \"%s\" label \"%s\" rdonly %d\n",
	    devstr, label, rdonly);

	/*
	 * Linux: the superblock has to exist before a device can be opened
	 * under it, for the holder reason in this function's comment.  From
	 * here on every failure goes through deactivate_locked_super(),
	 * which reaches ->kill_sb, so anything hung off the superblock is
	 * unwound by the VFS and anything not yet hung off it is unwound
	 * here.
	 */
	sb = sget_fc(fc, NULL, set_anon_super_fc);
	if (IS_ERR(sb))
		return (PTR_ERR(sb));	/* Linux: already negative */

	/* Initialize all device vnodes. */
	TAILQ_INIT(&devvpl);
	error = hammer2_init_devvp(sb, devstr, &devvpl);
	if (error) {
		hprintf("failed to initialize devvp in %s\n", devstr);
		hammer2_cleanup_devvp(&devvpl);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		return (-error);	/* Linux: the VFS half is negative */
	}

	/*
	 * Determine if the device has already been mounted.  After this
	 * check hmp will be non-NULL if we are doing the second or more
	 * HAMMER2 mounts from the same device.
	 */
	hammer2_lk_ex(&hammer2_mntlk);
	if (!TAILQ_EMPTY(&devvpl)) {
		/*
		 * XXX Linux: FreeBSD matches the device vnode pointer and
		 * falls back to the underlying device, because devfs can
		 * hand out more than one vnode for one device.  There is no
		 * vnode here and nothing is open yet, so the fallback is
		 * the whole comparison: e->devno is what lookup_bdev()
		 * resolved and is the same quantity as v_rdev.
		 */
		TAILQ_FOREACH(hmp_tmp, &hammer2_mntlist, mntentry) {
			TAILQ_FOREACH(e_tmp, &hmp_tmp->devvp_list, entry) {
				devvp_found = 0;
				TAILQ_FOREACH(e, &devvpl, entry) {
					if (e_tmp->devno == e->devno)
						devvp_found = 1;
				}
				if (!devvp_found)
					goto next_hmp;
			}
			hmp = hmp_tmp;
			debug_hprintf("hmp matched\n");
			/*
			 * Linux: a secondary mount reuses the open this
			 * device already has, and registers its own
			 * superblock against it in hammer2_register_sb(),
			 * so the device's callbacks reach every mount on
			 * it at 7.3 and above.  Below 7.3 the holder is a
			 * superblock and only the first mount's is reached.
			 */
			break;
next_hmp:
			continue;
		}
		/*
		 * XXX Linux: FreeBSD checks here that a device it has not
		 * matched is not mounted by something else, on a
		 * vfs_mountedon() call its own port already has commented
		 * out.  Linux answers that question at the open instead:
		 * bdev_file_open_by_path() claims the device for a holder
		 * and fails with EBUSY if another holder has it, so a
		 * device carrying some other filesystem is refused by
		 * hammer2_open_devvp() below rather than here.
		 */
	} else {
		/* Match the label to a pmp already probed. */
		TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
			for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
				if (pmp->pfs_names[i] &&
				    strcmp(pmp->pfs_names[i], label) == 0) {
					hmp = pmp->pfs_hmps[i];
					break;
				}
			}
			if (hmp)
				break;
		}
		if (hmp == NULL) {
			hprintf("PFS label \"%s\" not found\n", label);
			hammer2_cleanup_devvp(&devvpl);
			hammer2_lk_unlock(&hammer2_mntlk);
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-ENOENT);
		}
	}

	/*
	 * Open the device if this isn't a secondary mount and construct the
	 * HAMMER2 device mount (hmp).
	 */
	if (hmp == NULL) {
		/* Now open the device(s). */
		KKASSERT(!TAILQ_EMPTY(&devvpl));
		error = hammer2_open_devvp(sb, &devvpl);
		if (error) {
			hammer2_close_devvp(&devvpl);
			hammer2_cleanup_devvp(&devvpl);
			hammer2_lk_unlock(&hammer2_mntlk);
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-error);
		}

		/* Construct volumes and link with device vnodes. */
		hmp = hmalloc(sizeof(*hmp), M_HAMMER2, M_WAITOK | M_ZERO);
		hmp->mmsg = M_HAMMER2_MSG;	/* Linux: was kmalloc_create() */
		INIT_LIST_HEAD(&hmp->bdi_users);	/* Linux */
		for (i = 0; i < HAMMER2_AHEAD_SLOTS; ++i) /* Linux */
			hammer2_mtx_init(&hmp->ahead[i].lock, "h2dev_ahead");
		hmp->bdev_file = NULL;
		error = hammer2_init_volumes(&devvpl, hmp->volumes,
		    &hmp->voldata, &hmp->volhdrno, &hmp->bdev_file);
		if (error == 0 && hmp->bdev_file)	/* Linux */
			error = hammer2_volhdr_hold(hmp, hmp->voldata.volu_size);
		if (error) {
			hammer2_volhdr_drop(hmp);	/* Linux */
			hammer2_close_devvp(&devvpl);
			hammer2_cleanup_devvp(&devvpl);
			hammer2_lk_unlock(&hammer2_mntlk);
			hfree(hmp, M_HAMMER2, sizeof(*hmp));
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-error);
		}
		hammer2_link_devinit(hmp);	/* XXX Linux: before any uninit */
		if (!hmp->bdev_file) {
			hprintf("failed to initialize root volume\n");
			hammer2_unmount_helper(NULL, NULL, hmp);
			hammer2_lk_unlock(&hammer2_mntlk);
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-EINVAL);
		}

		hmp->rdonly = rdonly;
		hmp->hflags = ctx->hflags & HMNT2_DEVFLAGS;

		TAILQ_INSERT_TAIL(&hammer2_mntlist, hmp, mntentry);
		init_waitqueue_head(&hmp->wr_wq);	/* Linux */
		hammer2_io_hash_init(hmp);
		hammer2_direct_init(hmp);	/* Linux */
		hammer2_chain_keep_init(hmp);	/* Linux */

		hammer2_lk_init(&hmp->vollk, "h2dev_vol");
		hammer2_lk_init(&hmp->bulklk, "h2dev_bulk");
		hammer2_lk_init(&hmp->bflk, "h2dev_bf");

		/*
		 * vchain setup.  vchain.data is embedded.
		 * vchain.refs is initialized and will never drop to 0.
		 */
		hmp->vchain.hmp = hmp;
		hmp->vchain.refs = 1;
		hmp->vchain.data = (void *)&hmp->voldata;
		hmp->vchain.bref.type = HAMMER2_BREF_TYPE_VOLUME;
		hmp->vchain.bref.data_off = 0 | HAMMER2_PBUFRADIX;
		hammer2_chain_init(&hmp->vchain);

		/*
		 * fchain setup.  fchain.data is embedded.
		 * fchain.refs is initialized and will never drop to 0.
		 *
		 * The data is not used but needs to be initialized to
		 * pass assertion muster.  We use this chain primarily
		 * as a placeholder for the freemap's top-level radix tree
		 * so it does not interfere with the volume's topology
		 * radix tree.
		 */
		hmp->fchain.hmp = hmp;
		hmp->fchain.refs = 1;
		hmp->fchain.data = (void *)&hmp->voldata.freemap_blockset;
		hmp->fchain.bref.type = HAMMER2_BREF_TYPE_FREEMAP;
		hmp->fchain.bref.data_off = 0 | HAMMER2_PBUFRADIX;
		hmp->fchain.bref.methods =
		    HAMMER2_ENC_CHECK(HAMMER2_CHECK_FREEMAP) |
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE);
		hammer2_chain_init(&hmp->fchain);

		/* Initialize volume header related fields. */
		KKASSERT(hmp->voldata.magic == HAMMER2_VOLUME_ID_HBO ||
		    hmp->voldata.magic == HAMMER2_VOLUME_ID_ABO);
		hmp->volsync = hmp->voldata;
		hmp->volrow_gen = hmp->volsync_gen = 1;		/* Linux */
		hmp->free_reserved = hmp->voldata.allocator_size / 20;

		/*
		 * Must use hmp instead of volume header for these two
		 * in order to handle volume versions transparently.
		 */
		if (hmp->voldata.version >= HAMMER2_VOL_VERSION_MULTI_VOLUMES) {
			hmp->nvolumes = hmp->voldata.nvolumes;
			hmp->total_size = hmp->voldata.total_size;
		} else {
			hmp->nvolumes = 1;
			hmp->total_size = hmp->voldata.volu_size;
		}
		KKASSERT(hmp->nvolumes > 0);

		/* Move devvpl entries to hmp. */
		TAILQ_INIT(&hmp->devvp_list);
		while ((e = TAILQ_FIRST(&devvpl)) != NULL) {
			TAILQ_REMOVE(&devvpl, e, entry);
			TAILQ_INSERT_TAIL(&hmp->devvp_list, e, entry);
		}
		KKASSERT(TAILQ_EMPTY(&devvpl));
		KKASSERT(!TAILQ_EMPTY(&hmp->devvp_list));

		/*
		 * Really important to get these right or teardown code
		 * will get confused.
		 */
		hmp->spmp = hammer2_pfsalloc(NULL, NULL, hmp);
		spmp = hmp->spmp;
		spmp->pfs_hmps[0] = hmp;

		/*
		 * Dummy-up vchain and fchain's modify_tid.
		 * mirror_tid is inherited from the volume header.
		 */
		hmp->vchain.bref.mirror_tid = hmp->voldata.mirror_tid;
		hmp->vchain.bref.modify_tid = hmp->vchain.bref.mirror_tid;
		hmp->vchain.pmp = spmp;
		hmp->fchain.bref.mirror_tid = hmp->voldata.freemap_tid;
		hmp->fchain.bref.modify_tid = hmp->fchain.bref.mirror_tid;
		hmp->fchain.pmp = spmp;

		/*
		 * First locate the super-root inode, which is key 0
		 * relative to the volume header's blockset.
		 *
		 * Then locate the root inode by scanning the directory keyspace
		 * represented by the label.
		 */
		parent = hammer2_chain_lookup_init(&hmp->vchain, 0);
		schain = hammer2_chain_lookup(&parent, &key_dummy,
		    HAMMER2_SROOT_KEY, HAMMER2_SROOT_KEY, &error, 0);
		hammer2_chain_lookup_done(parent);
		if (schain == NULL) {
			hprintf("invalid super-root\n");
			hammer2_unmount_helper(NULL, NULL, hmp);
			hammer2_lk_unlock(&hammer2_mntlk);
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-EINVAL);
		}
		if (schain->error) {
			hprintf("chain error %08x reading super-root\n",
			    schain->error);
			hammer2_chain_unlock(schain);
			hammer2_chain_drop(schain);
			schain = NULL;
			hammer2_unmount_helper(NULL, NULL, hmp);
			hammer2_lk_unlock(&hammer2_mntlk);
			hstrfree(devstr);
			deactivate_locked_super(sb);
			return (-EINVAL);
		}

		/*
		 * The super-root always uses an inode_tid of 1 when
		 * creating PFSs.
		 */
		spmp->inode_tid = 1;
		spmp->modify_tid = schain->bref.modify_tid + 1;

		/*
		 * Sanity-check schain's pmp and finish initialization.
		 * Any chain belonging to the super-root topology should
		 * have a NULL pmp (not even set to spmp).
		 */
		ripdata = &schain->data->ipdata;
		KKASSERT(schain->pmp == NULL);
		spmp->pfs_clid = ripdata->meta.pfs_clid;

		/*
		 * Replace the dummy spmp->iroot with a real one.  It's
		 * easier to just do a wholesale replacement than to try
		 * to update the chain and fixup the iroot fields.
		 *
		 * The returned inode is locked with the supplied cluster.
		 */
		xop = uma_zalloc(hammer2_zone_xops, M_WAITOK | M_ZERO);
		hammer2_dummy_xop_from_chain(xop, schain);
		hammer2_inode_drop(spmp->iroot);
		spmp->iroot = hammer2_inode_get(spmp, xop, -1, -1);
		spmp->spmp_hmp = hmp;
		spmp->pfs_types[0] = ripdata->meta.pfs_type;
		spmp->rdonly = rdonly;
		hammer2_inode_ref(spmp->iroot);
		hammer2_inode_unlock(spmp->iroot);
		hammer2_chain_unlock(schain);
		hammer2_chain_drop(schain);
		schain = NULL;
		uma_zfree(hammer2_zone_xops, xop);
		/* Leave spmp->iroot with one ref. */

		/*
		 * Upstream runs this on a read-write mount to replay an
		 * interrupted flush, and it is carried above.  It WRITES, so
		 * it is reached only when the mount is read-write, and
		 * hammer2_reconfigure() runs it again on the read-only to
		 * read-write transition, which is the only other way to
		 * arrive at that state.
		 * script/cut-flush.sh records the replay running on a cut-off
		 * image and on a header made to lag, and script/crash-matrix.sh
		 * the recovery across kill, panic, power loss and a torn header.
		 *
		 * A recovery that stops part of the way leaves freemap
		 * chains modified.  The teardown's flush commits none of
		 * them: the device is in error by then, so no header follows,
		 * and the blocks it may have written are in a freemap copy
		 * the header on the media does not name.
		 */
		if (!hmp->rdonly) {
			error = hammer2_recovery(hmp);
			/*
			 * XXX Linux: upstream and the ports mount the volume
			 * here whatever the recovery said.  The remount path
			 * refuses, and so does this.
			 */
			if (error) {
				hammer2_unmount_helper(NULL, NULL, hmp);
				hammer2_lk_unlock(&hammer2_mntlk);
				hstrfree(devstr);
				deactivate_locked_super(sb);
				return (hammer2_vfs_errno(hammer2_error_to_errno(error)));
			}
			/* A label it cannot read is printed and costs no block. */
			hammer2_fixup_pfses(hmp);
		}

		/*
		 * A false-positive lock order reversal may be detected.
		 * There are 2 directions of locking, which is a bad design.
		 * chain is locked -> hammer2_inode_get() -> lock inode
		 * inode is locked -> hammer2_inode_chain() -> lock chain
		 */
		hammer2_update_pmps(hmp);
		if (hammer2_savelog_open(hmp))	/* Linux: no memory for it */
			hprintf("save log: no memory, every save commits\n");
		hammer2_iocom_init(hmp);
		hammer2_bulkfree_init(hmp);

		/*
		 * Ref the cluster management messaging descriptor.  The mount
		 * program deals with the other end of the communications pipe.
		 *
		 * Root mounts typically do not supply one.
		 */
		if (ctx->cluster_fd >= 0) {
			struct file *fp;
			int lerr;

			fp = holdfp(curthread, ctx->cluster_fd, -1);
			if (fp) {
				/* XXX Linux: the mount completes with no link */
				lerr = hammer2_cluster_reconnect(hmp, fp,
				    &ctx->tls);
				if (lerr)
					hprintf("cluster_fd: no link, error %d\n",
					    lerr);
			} else {
				kprintf("hammer2_mount: bad cluster_fd!\n");
			}
		}
	} else {
		/* hmp->devvp_list is already constructed. */
		hammer2_cleanup_devvp(&devvpl);
		if (ctx->hflags & HMNT2_DEVFLAGS)
			hprintf("WARNING: mount flags pertaining to the whole "
			    "device may only be specified on the first mount "
			    "of the device: %08x\n",
			    ctx->hflags & HMNT2_DEVFLAGS);
	}

	/*
	 * Force local mount (disassociate all PFSs from their clusters).
	 * Used primarily for debugging.
	 */
	force_local = (hmp->hflags & HMNT2_LOCAL) ? hmp : NULL;

	/*
	 * Lookup the mount point under the media-localized super-root.
	 * Scanning hammer2_pfslist doesn't help us because it represents
	 * PFS cluster ids which can aggregate several named PFSs together.
	 */
	spmp = hmp->spmp;
	hammer2_inode_lock(spmp->iroot, 0);
	parent = hammer2_inode_chain(spmp->iroot, 0, HAMMER2_RESOLVE_ALWAYS);
	lhc = hammer2_dirhash(label, strlen(label));
	chain = hammer2_chain_lookup(&parent, &key_next, lhc,
	    lhc + HAMMER2_DIRHASH_LOMASK, &error, 0);
	while (chain) {
		/*
		 * XXX Linux: an inode whose read failed has no data and its
		 * name cannot be read, so it stops the search and the chain
		 * error below names it, rather than strcmp() reading NULL.
		 */
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE &&
		    (chain->data == NULL ||
		    strcmp(label, (char *)chain->data->ipdata.filename) == 0))
			break;
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    lhc + HAMMER2_DIRHASH_LOMASK, &error, 0);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_inode_unlock(spmp->iroot);

	/* PFS could not be found? */
	if (chain == NULL) {
		hammer2_unmount_helper(NULL, NULL, hmp);
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);

		if (error) {
			hprintf("PFS label \"%s\" error %08x\n", label, error);
			return (-EINVAL);
		}
		hprintf("PFS label \"%s\" not found\n", label);
		return (-ENOENT);
	}

	/* Acquire the pmp structure. */
	if (chain->error) {
		hprintf("PFS label \"%s\" chain error %08x\n",
		    label, chain->error);
	} else {
		ripdata = &chain->data->ipdata;
		pmp = hammer2_pfsalloc(NULL, ripdata, force_local);
	}
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);

	/* PFS to mount must exist at this point. */
	if (pmp == NULL) {
		hprintf("failed to acquire PFS structure\n");
		hammer2_unmount_helper(NULL, NULL, hmp);
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		return (-EINVAL);
	}

	/*
	 * XXX Linux: kill_anon_super() evicts every inode before
	 * ->kill_sb reaches hammer2_unmount(), which is what clears
	 * pmp->mp, so a mount racing an unmount finds the PFS still
	 * mounted for that whole eviction.  DragonFly and FreeBSD fail it
	 * EBUSY; a get_tree_bdev() filesystem waits for the dying super
	 * block instead, and this does the same.  A super block whose
	 * s_active is zero is in ->kill_sb and cannot come back, so the
	 * mount lets go of everything, waits for an unmount to finish and
	 * starts over.  The wait is on a counter, not on pmp, which the
	 * unmount may free.  A live mount is still refused.
	 */
	if (pmp->mp) {
		int dying = atomic_read(&pmp->mp->s_active) == 0;
		unsigned int gen = hammer2_unmount_gen;

		hprintf("%s\n", dying ? "PFS unmounting, waiting" :
		    "PFS already mounted!");
		hammer2_unmount_helper(NULL, NULL, hmp);
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		if (!dying)
			return (-EBUSY);
		error = wait_var_event_killable(&hammer2_unmount_gen,
		    /* pairs with store_release_wake_up() in hammer2_unmount() */
		    smp_load_acquire(&hammer2_unmount_gen) != gen);
		if (error)
			return (error);	/* Linux: already negative */
		goto retry;
	}

	/* Linux fill-super */
	sb->s_op = &hammer2_sops;
	sb->s_export_op = &hammer2_export_ops;	/* Linux */
	sb->s_magic = HAMMER2_VOLUME_ID_HBO;
	sb->s_maxbytes = MAX_LFS_FILESIZE;
	/*
	 * The format's unit is the microsecond, so every time the VFS sets is
	 * truncated to one, and the time stat shows is the time a remount
	 * reads back; at a granularity of 1 it kept nanoseconds the media
	 * cannot hold.
	 */
	sb->s_time_gran = NSEC_PER_USEC;
	/*
	 * The format stores a timestamp as unsigned microseconds in 64 bits,
	 * so the VFS is told that range and notify_change() truncates to it,
	 * rather than a negative or far-future time wrapping in
	 * hammer2_timespec_to_time(): xfstests generic/634 read a time back
	 * different from the one it had set.  The top second is left out so
	 * its microseconds cannot carry past the width.
	 */
	sb->s_time_min = 0;
	sb->s_time_max = (time64_t)(U64_MAX / 1000000) - 1;
	sb->s_blocksize = HAMMER2_PBUFSIZE;
	sb->s_blocksize_bits = HAMMER2_PBUFRADIX;
	snprintf(sb->s_id, sizeof(sb->s_id), "%pg",
	    file_bdev(hmp->bdev_file));

	/*
	 * Linux: one bdi per device, which every PFS superblock mounted from
	 * it shares, as setup_bdev_super() gives each superblock on a block
	 * device that device's bdi and fuse gives a submount its parent's.
	 * The reserve check counts the dirty pages on its superblock's bdi
	 * against the device's free count, so a bdi per superblock let each
	 * PFS fill the space past the reserve that another PFS had already
	 * dirtied: two PFS writing 255 MiB each past root's threshold were
	 * both admitted, and writeback found no block for either.  The
	 * device owns the bdi and unregisters it when it is freed, after
	 * kill_anon_super() has written back and released every superblock.
	 */
	error = 0;
	if (hmp->bdi == NULL) {
		hmp->bdi = bdi_alloc(NUMA_NO_NODE);
		if (hmp->bdi == NULL)
			error = -ENOMEM;
		else
			error = bdi_register(hmp->bdi, "hammer2-%ld",
			    atomic_long_inc_return(&hammer2_bdi_seq));
		if (error && hmp->bdi) {
			bdi_put(hmp->bdi);	/* never registered */
			hmp->bdi = NULL;
		}
	}
	if (error == 0)
		sb->s_bdi = bdi_get(hmp->bdi);
	if (error) {
		hprintf("bdi setup failed: %d\n", error);
		hammer2_unmount_helper(NULL, NULL, hmp);
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		return error;
	}
	/*
	 * Linux: the window ->readahead is handed, and so the number of
	 * blocks verifying at once; btrfs sets its bdi to the same 4 MiB.
	 * A disk set to read further ahead is read as far, as under ext4.
	 */
	sb->s_bdi->ra_pages = max3(sb->s_bdi->ra_pages, SZ_4M >> PAGE_SHIFT,
	    file_bdev(hmp->bdev_file)->bd_disk->bdi->ra_pages);

	/* Connect up mount pointers. */
	hammer2_mount_helper(sb, pmp);

	/* Linux: this superblock's own claim on every device it spans. */
	error = hammer2_register_sb(sb, pmp);
	if (error) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);	/* ->kill_sb unmounts */
		return (-error);
	}

	/*
	 * XXX Linux: a PFS with a remote element registered is read-only
	 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the client side); the registration
	 * holds hammer2_mntlk, which this mount holds too.
	 */
	/*
	 * Linux: a lease member's read-write mount asks for the term below,
	 * read-only until a grant, which detaches every remote slot
	 * (doc/LEASE_PROTOCOL_DESIGN.md, section 4, M3).
	 */
	/*
	 * Linux: a member's read-only mount is a replica.  Its device opens
	 * read-write whatever this mount's flag, so the pass and the term can
	 * write it (section 4, "What a read-write device open writes"), the
	 * upgrade the remount makes; a device that refuses it stays
	 * read-only and its slot gets no thread.  pmp->rdonly and SB_RDONLY stay
	 * set.  Its frontend reads the holder's element alone from the end of
	 * this mount on (lease_replica, below).  A read-only mount made before
	 * the row that makes it a member becomes a replica at that row's add
	 * (hammer2_lease_replica_update()).
	 */
	member = hammer2_lease_member(pmp, &mhmp);
	lease = !rdonly && member;
	if (rdonly && member && mhmp->rdonly) {
		error = hammer2_remount_impl(mhmp);
		if (error)
			hprintf("lease replica: device left read-only, error %d\n",
			    error);
		error = 0;
	}
	if (!rdonly && !lease && hammer2_remote_has_slot(pmp) &&
	    !HAMMER2_CTL_NOROGATE) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		hprintf("read-write mount refused: a remote element is registered\n");
		deactivate_locked_super(sb);	/* ->kill_sb unmounts */
		return (-EROFS);
	}

	/*
	 * XXX Linux: a synchronization pass's source snapshot is not
	 * mounted.  The pass reads it as immutable, and a mount of either
	 * kind holds it against the delete by name that begins every later
	 * pass, so a read-only one would stop them (doc/SYNC_DESIGN.md, 1b).
	 * With no mount of a source, no remount reaches one.
	 */
	if (hammer2_remote_is_source(pmp) && !HAMMER2_CTL_NOSRCGATE) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		hprintf("mount refused: a synchronization source\n");
		deactivate_locked_super(sb);	/* ->kill_sb unmounts */
		return (-EROFS);
	}

	hammer2_lease_thr_start(pmp);	/* Linux: the member's own slot */
	if (rdonly && member)	/* Linux: a replica's source, once more */
		hammer2_lease_reregister(pmp, 0);

	/* Update readonly hmp if !rdonly. */
	error = rdonly ? 0 : hammer2_remount_pfs(pmp);
	if (error) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		hprintf("read-write mount refused %d\n", error);
		deactivate_locked_super(sb);	/* ->kill_sb unmounts */
		return (-error);
	}
	pmp->rdonly = rdonly || lease;	/* Linux: lease, until the grant */

	/*
	 * Seed the PFS's inode and transaction ids from its root inode,
	 * which is upstream's hammer2_vfs_root() and the same block in the
	 * FreeBSD port.  Without it both start at zero: the first write
	 * left the file's modify_tid at 1 and the PFS root's pfs_inum at 0
	 * on media, and the next created inode would take a number below
	 * HAMMER2_INODE_START.  The ports loop on a failed collect because
	 * two mounts can race to the root; this mount holds hammer2_mntlk,
	 * so one attempt is the whole loop and a failure fails the mount.
	 */
	hammer2_inode_lock(pmp->iroot, 0);
	if ((pmp->flags & HAMMER2_PMPF_ROOTREAD) == 0) {
		hammer2_xop_ipcluster_t *ixop;
		const hammer2_inode_meta_t *meta;

		ixop = hammer2_xop_alloc(pmp->iroot, HAMMER2_XOP_MODIFYING);
		hammer2_xop_start(&ixop->head, &hammer2_ipcluster_desc);
		/*
		 * Linux: the collect answers in HAMMER2_ERROR_* bits and this
		 * error leaves the mount as an errno, where EIO's bit, 1,
		 * would read as EPERM.
		 */
		error = hammer2_error_to_errno(hammer2_xop_collect(&ixop->head,
		    0));
		if (error == 0) {
			meta = &hammer2_xop_gdata(&ixop->head)->ipdata.meta;
			pmp->iroot->meta = *meta;
			hammer2_pfs_raise_inum(pmp, max_t(hammer2_tid_t,
			    HAMMER2_INODE_START, meta->pfs_inum + 1));
			hammer2_xop_pdata(&ixop->head);
			atomic_set_int(&pmp->flags, HAMMER2_PMPF_ROOTREAD);
			hammer2_pfs_raise_tid(pmp,	/* Linux */
			    ixop->head.cluster.focus->bref.modify_tid);
			debug_hprintf("PFS nextino %016llx mod %016llx\n",
			    (long long)pmp->inode_tid,
			    (long long)pmp->modify_tid);
		}
		hammer2_xop_retire(&ixop->head, HAMMER2_XOPMASK_VOP);
	}
	/* Linux: before the root's, off until a peer's row turns them on */
	set_default_d_op(sb, &hammer2_dentry_ops);
	sb->s_d_flags &= ~(DCACHE_OP_REVALIDATE | DCACHE_OP_WEAK_REVALIDATE);
	hammer2_pfs_peer_dentries(pmp, sb);
	if (error == 0)
		error = hammer2_igetv(pmp->iroot, 0, &root_inode);
	hammer2_inode_unlock(pmp->iroot);
	if (error) {
		hprintf("failed to get root inode: %d\n", error);
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		return (hammer2_vfs_errno(error));	/* Linux */
	}

	sb->s_root = d_make_root(root_inode);
	if (sb->s_root == NULL) {
		hprintf("failed to make root dentry\n");
		hammer2_lk_unlock(&hammer2_mntlk);
		hstrfree(devstr);
		deactivate_locked_super(sb);
		return (-ENOMEM);
	}

	/*
	 * Linux: set after the root seed, which reads this member's own
	 * element as any mount does; the superblock is not visible before.
	 */
	WRITE_ONCE(pmp->lease_replica,
	    rdonly && hammer2_lease_replica_rows(pmp));
	hammer2_lk_unlock(&hammer2_mntlk);
	hstrfree(devstr);

	if (!member && hammer2_savelog_mount(sb, rdonly)) {	/* Linux */
		pmp->rdonly = 1;
		sb->s_flags |= SB_RDONLY;
	}

	/*
	 * Linux: the lease's read-write mount asks for the term before the
	 * superblock is visible; refused, it unmounts having written
	 * nothing through it (section 9: EROFS, or ENOTCONN when no
	 * majority answered).
	 */
	if (lease) {
		error = hammer2_lease_elect(&pmp->pfs_clid,
		    HAMMER2_LEASE_ELECT_MOUNT);
		if (error) {
			hprintf("read-write mount refused: lease %d\n", error);
			deactivate_locked_super(sb);
			return (-error);
		}
		hammer2_lease_refresh(sb);
	}

	fc->root = dget(sb->s_root);
	sb->s_flags |= SB_ACTIVE;

	return 0;
}

/*
 * Linux: a member that has just taken the term, before the VFS lets a writer
 * in: s_umount is held and SB_RDONLY still set.  What is in memory was read
 * through the last holder or is of this member's own earlier term, and the
 * element it writes from now on is neither.  What nothing uses goes; each
 * inode in use, a working directory or an open file, is read again from the
 * element, since a create or a chmod writes the whole of ip->meta back.  One
 * the element does not hold answers ESTALE from here on; one that could not
 * be read is read again, or refused, by the call that needs it.
 */
static void
hammer2_lease_refresh(struct super_block *sb)
{
	struct inode *inode, *old = NULL;
	int error, n = 0, stale = 0, failed = 0;

	atomic_inc_return_release(&MPTOPMP(sb)->cache_gen);
	shrink_dcache_sb(sb);
	evict_inodes(sb);

	spin_lock(&sb->s_inode_list_lock);
	list_for_each_entry(inode, &sb->s_inodes, i_sb_list) {
		if ((inode_state_read_once(inode) & I_NEW) || !igrab(inode))
			continue;
		spin_unlock(&sb->s_inode_list_lock);
		iput(old);	/* the reference that kept our place */
		old = inode;
		error = hammer2_inode_revalidate(inode, 1);
		++n;
		if (error == ESTALE)
			++stale;
		else if (error)
			++failed;
		cond_resched();
		spin_lock(&sb->s_inode_list_lock);
	}
	spin_unlock(&sb->s_inode_list_lock);
	iput(old);
	pr_info("hammer2: lease holder read %d inodes in use again: %d stale, %d failed\n",
	    n, stale, failed);
}

struct hammer2_recovery_elm {
	TAILQ_ENTRY(hammer2_recovery_elm) entry;
	hammer2_chain_t *chain;
	hammer2_tid_t sync_tid;
};

TAILQ_HEAD(hammer2_recovery_list, hammer2_recovery_elm);

struct hammer2_recovery_info {
	struct hammer2_recovery_list list;
	hammer2_tid_t mtid;
	int depth;
};

static int hammer2_recovery_scan(hammer2_dev_t *, hammer2_chain_t *,
    struct hammer2_recovery_info *, hammer2_tid_t);

#define HAMMER2_RECOVERY_MAXDEPTH	10

/*
 * Recovery re-scans the topology from the last flushed freemap_tid up to
 * mirror_tid and re-marks the blocks it finds allocated, which is what
 * makes a filesystem whose last flush was interrupted safe to write to
 * again.  It WRITES: hammer2_freemap_adjust() with DORECOVER, and
 * hammer2_flush() at each PFS boundary.
 *
 * The recursion is bounded by HAMMER2_RECOVERY_MAXDEPTH rather than by
 * the shape of the tree.  hammer2_recovery_scan() defers anything deeper
 * onto info->list, which hammer2_recovery() then drains at depth zero, so
 * the stack cost is a fixed ten frames whatever the topology is.
 */
static int
hammer2_recovery(hammer2_dev_t *hmp)
{
	struct hammer2_recovery_info info;
	struct hammer2_recovery_elm *elm;
	hammer2_chain_t *parent;
	hammer2_tid_t sync_tid, mirror_tid;
	int error;

	hammer2_ahead_set(hmp, 0);	/* Linux: its marks go in the freemap */
	hammer2_trans_init(hmp->spmp, 0);

	sync_tid = hmp->voldata.freemap_tid;
	mirror_tid = hmp->voldata.mirror_tid;

	if (sync_tid >= mirror_tid)
		debug_hprintf("no recovery needed\n");
	else
		hprintf("freemap recovery %016llx-%016llx\n",
		    (long long)sync_tid + 1, (long long)mirror_tid);

	TAILQ_INIT(&info.list);
	info.depth = 0;
	parent = hammer2_chain_lookup_init(&hmp->vchain, 0);
	error = hammer2_recovery_scan(hmp, parent, &info, sync_tid);
	hammer2_chain_lookup_done(parent);

	while ((elm = TAILQ_FIRST(&info.list)) != NULL) {
		TAILQ_REMOVE(&info.list, elm, entry);
		parent = elm->chain;
		sync_tid = elm->sync_tid;
		hfree(elm, M_HAMMER2, sizeof(*elm));

		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		error |= hammer2_recovery_scan(hmp, parent, &info,
		    hmp->voldata.freemap_tid);
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent); /* drop elm->chain ref */
	}

	hammer2_trans_done(hmp->spmp, 0);

	/*
	 * XXX Linux: a freemap brought up to date in part would be committed
	 * by the next sync, whose header then says it is current, and no later
	 * mount would recover the rest: blocks of live files stay free to the
	 * allocator.  So the device goes in error, no header follows, and both
	 * callers refuse to write.
	 */
	if (error) {
		pr_err(KBUILD_MODNAME ": %pg: the freemap could not be brought up to date after an interrupted write (error %08x). Nothing was committed; a read-only mount (-o ro) reaches its files\n",
		    file_bdev(hmp->bdev_file), error);
		WRITE_ONCE(hmp->wrerror, 1);
	} else {
		hammer2_ahead_set(hmp, 1);	/* Linux */
	}

	return (error);
}

static int
hammer2_recovery_scan(hammer2_dev_t *hmp, hammer2_chain_t *parent,
    struct hammer2_recovery_info *info, hammer2_tid_t sync_tid)
{
	hammer2_chain_t *chain;
	hammer2_blockref_t bref;
	struct hammer2_recovery_elm *elm;
	const hammer2_inode_data_t *ripdata;
	int tmp_error, rup_error, error, first;

	/*
	 * Adjust freemap to ensure that the block(s) are marked allocated.
	 * XXX Linux: an error here and at the leaf below ends the recovery,
	 * where upstream's returns nothing.
	 */
	if (parent->bref.type != HAMMER2_BREF_TYPE_VOLUME) {
		error = hammer2_freemap_adjust(hmp, &parent->bref,
		    HAMMER2_FREEMAP_DORECOVER);
		if (error)
			return (error);
	}

	/* Check type for recursive scan. */
	switch (parent->bref.type) {
	case HAMMER2_BREF_TYPE_VOLUME:
		/* data already instantiated */
		break;
	case HAMMER2_BREF_TYPE_INODE:
		/*
		 * Must instantiate data for DIRECTDATA test and also
		 * for recursion.
		 */
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		/*
		 * XXX Linux: a read that failed leaves no data, which the
		 * scan below reports for an indirect block by the parent's
		 * error, as this does.
		 */
		if (parent->data == NULL) {
			error = parent->error ? parent->error :
			    HAMMER2_ERROR_EIO;
			hammer2_chain_unlock(parent);
			return (error);
		}
		ripdata = &parent->data->ipdata;
		if (ripdata->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) {
			/* not applicable to recovery scan */
			hammer2_chain_unlock(parent);
			return (0);
		}
		hammer2_chain_unlock(parent);
		break;
	case HAMMER2_BREF_TYPE_INDIRECT:
		/* Must instantiate data for recursion. */
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		hammer2_chain_unlock(parent);
		break;
	case HAMMER2_BREF_TYPE_DIRENT:
	case HAMMER2_BREF_TYPE_DATA:
	case HAMMER2_BREF_TYPE_FREEMAP:
	case HAMMER2_BREF_TYPE_FREEMAP_NODE:
	case HAMMER2_BREF_TYPE_FREEMAP_LEAF:
		/* not applicable to recovery scan */
		return (0);
		break;
	default:
		return (HAMMER2_ERROR_BADBREF);
	}

	/* Defer operation if depth limit reached. */
	if (info->depth >= HAMMER2_RECOVERY_MAXDEPTH) {
		elm = hmalloc(sizeof(*elm), M_HAMMER2, M_ZERO | M_WAITOK);
		elm->chain = parent;
		elm->sync_tid = sync_tid;
		hammer2_chain_ref(parent);
		TAILQ_INSERT_TAIL(&info->list, elm, entry);
		/* unlocked by caller */
		return (0);
	}

	/*
	 * Recursive scan of the last flushed transaction only.  We are
	 * doing this without pmp assignments so don't leave the chains
	 * hanging around after we are done with them.
	 *
	 * error	Cumulative error this level only
	 * rup_error	Cumulative error for recursion
	 * tmp_error	Specific non-cumulative recursion error
	 */
	chain = NULL;
	first = 1;
	rup_error = 0;
	error = 0;

	for (;;) {
		error |= hammer2_chain_scan(parent, &chain, &bref, &first,
		    HAMMER2_LOOKUP_NODATA);
		/* Problem during scan or EOF. */
		if (error)
			break;

		/* If this is a leaf. */
		if (chain == NULL) {
			if (bref.mirror_tid > sync_tid)
				rup_error |= hammer2_freemap_adjust(hmp, &bref,
				    HAMMER2_FREEMAP_DORECOVER);
			continue;
		}

		/* This may or may not be a recursive node. */
		atomic_set_int(&chain->flags, HAMMER2_CHAIN_RELEASE);
		if (bref.mirror_tid > sync_tid) {
			++info->depth;
			tmp_error = hammer2_recovery_scan(hmp, chain, info,
			    sync_tid);
			--info->depth;
		} else {
			tmp_error = 0;
		}

		/*
		 * Flush the recovery at the PFS boundary to stage it for
		 * the final flush of the super-root topology.
		 */
		if (tmp_error == 0 &&
		    (bref.flags & HAMMER2_BREF_FLAG_PFSROOT) &&
		    (chain->flags & HAMMER2_CHAIN_ONFLUSH))
			tmp_error = hammer2_flush(chain, /* XXX Linux: kept */
			    HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_ALL);
		rup_error |= tmp_error;
	}
	return ((error | rup_error) & ~HAMMER2_ERROR_EOF);
}

/*
 * This fixes up an error introduced in earlier H2 implementations where
 * moving a PFS inode into an indirect block wound up causing the
 * HAMMER2_BREF_FLAG_PFSROOT flag in the bref to get cleared.
 */
static int
hammer2_fixup_pfses(hammer2_dev_t *hmp)
{
	const hammer2_inode_data_t *ripdata;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	hammer2_pfs_t *spmp;
	int error = 0, error2;

	/*
	 * Lookup mount point under the media-localized super-root.
	 *
	 * cluster->pmp will incorrectly point to spmp and must be fixed
	 * up later on.
	 */
	spmp = hmp->spmp;
	hammer2_inode_lock(spmp->iroot, 0);
	parent = hammer2_inode_chain(spmp->iroot, 0, HAMMER2_RESOLVE_ALWAYS);
	chain = hammer2_chain_lookup(&parent, &key_next, HAMMER2_KEY_MIN,
	    HAMMER2_KEY_MAX, &error, 0);

	while (chain) {
		/*
		 * XXX Linux: the carried continue never advanced the chain,
		 * as in hammer2_update_spans().
		 */
		if (chain->bref.type != HAMMER2_BREF_TYPE_INODE)
			goto next;
		if (chain->error) {
			hprintf("I/O error scanning PFS labels\n");
			error |= chain->error;
		} else if ((chain->bref.flags & HAMMER2_BREF_FLAG_PFSROOT) == 0) {
			ripdata = &chain->data->ipdata;
			hammer2_trans_init(hmp->spmp, 0);
			error2 = hammer2_chain_modify(chain,
			    chain->bref.modify_tid, 0, 0);
			if (error2 == 0) {
				hprintf("correct mis-flagged PFS %s\n",
				    ripdata->filename);
				chain->bref.flags |= HAMMER2_BREF_FLAG_PFSROOT;
			} else {
				error |= error2;
			}
			hammer2_flush(chain,
			    HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_ALL);
			hammer2_trans_done(hmp->spmp, 0);
		}
next:
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    HAMMER2_KEY_MAX, &error, 0);
	}

	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_inode_unlock(spmp->iroot);

	return (error);
}

/*
 * Scan PFSs under the super-root and create hammer2_pfs structures.
 */
static void
hammer2_update_pmps(hammer2_dev_t *hmp)
{
	hammer2_dev_t *force_local;
	hammer2_pfs_t *spmp;
	const hammer2_inode_data_t *ripdata;
	hammer2_chain_t *parent;
	hammer2_chain_t *chain;
	hammer2_key_t key_next;
	int error;

	/*
	 * Force local mount (disassociate all PFSs from their clusters).
	 * Used primarily for debugging.
	 */
	force_local = (hmp->hflags & HMNT2_LOCAL) ? hmp : NULL;

	/* Lookup mount point under the media-localized super-root. */
	spmp = hmp->spmp;
	hammer2_inode_lock(spmp->iroot, 0);
	parent = hammer2_inode_chain(spmp->iroot, 0, HAMMER2_RESOLVE_ALWAYS);
	chain = hammer2_chain_lookup(&parent, &key_next, HAMMER2_KEY_MIN,
	    HAMMER2_KEY_MAX, &error, 0);
	while (chain) {
		if (chain->error) {
			hprintf("chain error %08x reading PFS root\n",
			    chain->error);
		} else if (chain->bref.type != HAMMER2_BREF_TYPE_INODE) {
			hprintf("non inode chain type %d under super-root\n",
			    chain->bref.type);
		} else {
			ripdata = &chain->data->ipdata;
			hammer2_pfsalloc(chain, ripdata, force_local);
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    HAMMER2_KEY_MAX, &error, 0);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_inode_unlock(spmp->iroot);
}

/*
 * Mount helper, hook the system mount into our PFS.
 * The mount lock is held.
 *
 * We must bump the mount_count on related devices for any mounted PFSs.
 */
static void
hammer2_mount_helper(struct super_block *sb, hammer2_pfs_t *pmp)
{
	hammer2_cluster_t *cluster;
	hammer2_chain_t *rchain;
	errseq_t stale = 0;	/* Linux */
	int i;

	sb->s_fs_info = pmp;
	pmp->mp = sb;
	/*
	 * Linux: an error of an earlier mount that no fsync read is not this
	 * one's: the PFS outlives its unmount while its device is mounted,
	 * where the superblock and its own sequence do not.  Marked as read
	 * and not cleared, since a replica's commit holds a cursor on it.
	 */
	errseq_check_and_advance(&pmp->fsync_err, &stale);
#if defined(HAMMER2_LOCKDEBUG)
	if (hammer2_debug_hpanic == 1)
		hpanic("debug_hpanic is 1, so this mount stops here");
#endif
	/* Linux: the syncer, from here until the unmount cancels it. */
	WRITE_ONCE(pmp->sync_asked, 0);
	queue_delayed_work(system_dfl_long_wq, &pmp->sync_work, HAMMER2_SYNC_INTERVAL);

	/* After pmp->mp is set adjust hmp->mount_count. */
	cluster = &pmp->iroot->cluster;
	for (i = 0; i < cluster->nchains; ++i) {
		rchain = cluster->array[i].chain;
		if (rchain == NULL)
			continue;
		if (hammer2_dev_is_conn(rchain->hmp))	/* XXX Linux: no mount */
			continue;
		++rchain->hmp->mount_count;
		hammer2_bdiuse_link(pmp, i);	/* Linux */
	}
}

/*
 * Linux: put the mounted PFS's bdi on the list of the device behind its
 * cluster slot j, if that element is a local master, so the reserve check
 * on any PFS mastered on that device counts the pages this one will
 * allocate there.  Every PFS superblock holds the bdi of the device it was
 * mounted from, while its writeback allocates on every master element's
 * device: a cluster mounted from one disk and mastered on a second fills
 * the second, and a PFS on the second counted only the second's bdi.
 * Called beside each mount_count increment a mounted PFS makes, which is
 * what keeps the device, and so the list, alive while the slot is linked.
 * Every caller that can join a mounted PFS holds hammer2_mntlk; the
 * snapshot ioctl calls hammer2_pfsalloc() without it, but a snapshot has
 * a new cluster id and joins no PFS.  pmp->mp is read under the spin lock
 * all the same: an unmount clears it before hammer2_bdiuse_unlink() takes
 * the lock, and a slot linked after that unlink would stay listed for an
 * unmounted PFS.
 */
static void
hammer2_bdiuse_link(hammer2_pfs_t *pmp, int j)
{
	struct hammer2_bdiuse *u = &pmp->bdiuse[j];
	hammer2_dev_t *hmp = pmp->pfs_hmps[j];
	struct super_block *sb;

	if (hmp == NULL || hammer2_dev_is_conn(hmp))
		return;
	if (pmp->pfs_types[j] != HAMMER2_PFSTYPE_MASTER &&
	    pmp->pfs_types[j] != HAMMER2_PFSTYPE_SOFT_MASTER)
		return;
	spin_lock(&hammer2_bdiuse_spin);
	sb = READ_ONCE(pmp->mp);
	if (sb != NULL && u->bdi == NULL) {
		u->bdi = sb->s_bdi;
		list_add_tail_rcu(&u->link, &hmp->bdi_users);
	}
	spin_unlock(&hammer2_bdiuse_spin);
}

/*
 * Linux: take every slot of an unmounting PFS off its devices' lists, and
 * wait out the readers before a device whose mount_count this unmount
 * drops to zero can be freed, since a reader on another device's list may
 * hold this PFS's entry and the bdi it names.
 */
static void
hammer2_bdiuse_unlink(hammer2_pfs_t *pmp)
{
	bool any = false;
	int j;

	spin_lock(&hammer2_bdiuse_spin);
	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j) {
		if (pmp->bdiuse[j].bdi == NULL)
			continue;
		list_del_rcu(&pmp->bdiuse[j].link);
		any = true;
	}
	spin_unlock(&hammer2_bdiuse_spin);
	if (!any)
		return;
	synchronize_rcu_expedited();	/* as bdi_unregister() */
	for (j = 0; j < HAMMER2_MAXCLUSTER; ++j)
		pmp->bdiuse[j].bdi = NULL;
}

/*
 * Linux: what the sync reads of an inode and its chain, asked for two inodes
 * and one ahead.  The inode is referenced; its chain is only an address here.
 */
static inline void
hammer2_inode_prefetch(const hammer2_inode_t *ip)
{
	prefetchw(&ip->lock);
	prefetch(&ip->cluster);
	prefetch(&ip->meta);
}

static inline void
hammer2_inode_prefetch_chain(const hammer2_inode_t *ip)
{
	const hammer2_chain_t *chain = READ_ONCE(ip->cluster.array[0].chain);

	prefetch(chain);
	prefetchw(&chain->lock);
	prefetch(&chain->core);
	prefetchw(&chain->flags);
}

/*
 * Linux: removed inodes are taken out of the index beside the program that
 * removes them, where the next sync did it for all of them: 20,000 were two
 * thirds of its work.  A volume header may not lose an inode ahead of its
 * name, so this runs under save_gate, with no commit under way, and marks the
 * group it takes from: the next commit, of whatever file, has the directory
 * too.  That makes the commit a longer one, so nothing is done here while
 * somebody saves (hammer2_fsync_lately()).  One program loses nothing to it,
 * but eight lost more time at the queue's lock than their sync gained: where
 * removals come faster than one program makes them, it waits for a pause.  The
 * inode whose depend_static is the group's stays in it.
 */
#define HAMMER2_REAP_START	1024	/* removed inodes that start the work */
#define HAMMER2_REAP_BATCH	128	/* and as many under one hold of the gate */
/* START of them sooner than this is more than one program */
#define HAMMER2_REAP_CROWD	(4 * NSEC_PER_MSEC)

static void
hammer2_reap_work(struct work_struct *work)
{
	hammer2_pfs_t *pmp = container_of(work, hammer2_pfs_t,
	    reap_work.work);
	hammer2_inode_t *ips[HAMMER2_REAP_BATCH], *ip, *next;
	hammer2_chain_t *held = NULL;
	hammer2_depend_t *depend;
	int error = 0, i, n, looks;

	do {
		if (hammer2_fsync_lately(&pmp->fsync_last) ||
		    (READ_ONCE(pmp->reap_fast) && ktime_get_ns() -
		    READ_ONCE(pmp->reap_when) < HAMMER2_REAP_CROWD) ||
		    !down_read_trylock(&pmp->save_gate))
			break;		/* the sync has them */
		n = 0;
		if (pmp->mp == NULL || sb_rdonly(pmp->mp) ||
		    hammer2_pfs_in_error(pmp) || hammer2_sync_whole(pmp) ||
		    !hammer2_inode_alone(pmp->iroot))
			goto unlock;

		hammer2_spin_ex(&pmp->list_spin);
		TAILQ_FOREACH(depend, &pmp->depq, entry)
			if (depend->count > HAMMER2_REAP_BATCH)
				break;
		looks = depend ? HAMMER2_REAP_BATCH * 2 : 0;
		for (ip = looks ? TAILQ_FIRST(&depend->sideq) : NULL;
		    ip && looks-- && n < HAMMER2_REAP_BATCH; ip = next) {
			next = TAILQ_NEXT(ip, qentry);
			if (!(ip->flags & HAMMER2_INODE_DELETING) ||
			    READ_ONCE(ip->vp) || depend == &ip->depend_static) {
				/* out of the way of the next look */
				TAILQ_REMOVE(&depend->sideq, ip, qentry);
				TAILQ_INSERT_TAIL(&depend->sideq, ip, qentry);
				continue;
			}
			hammer2_inode_unqueue_locked(ip);
			ips[n++] = ip;	/* with the queue's reference */
		}
		if (n)
			hammer2_depend_mark_locked(pmp, depend);
		hammer2_spin_unex(&pmp->list_spin);

		for (i = 0; i < n; i++) {
			ip = ips[i];
			if (i + 1 < n)
				hammer2_inode_prefetch_chain(ips[i + 1]);
			hammer2_mtx_ex(&ip->lock);
			if (error == 0)
				error = hammer2_inode_chain_des(ip, &held);
			if (error)	/* the sync tries again, and tells */
				hammer2_inode_delayed_sideq(ip);
			else
				atomic_clear_int(&ip->flags,
				    HAMMER2_INODE_RESIZED |
				    HAMMER2_INODE_MODIFIED |
				    HAMMER2_INODE_DIRTYDATA);
			hammer2_inode_unlock(ip);	/* unlock+drop */
		}
#if defined(HAMMER2_LOCKDEBUG)
		hammer2_reaped += n;
#endif
unlock:
		up_read(&pmp->save_gate);
		hammer2_pfs_memory_wakeup(pmp, 0);	/* the queue is shorter */
		cond_resched();
	} while (error == 0 && n == HAMMER2_REAP_BATCH);
	if (held)
		hammer2_chain_drop_unhold(held);
}

/* Linux: HAMMER2_REAP_START more were removed. */
static void
hammer2_reap_soon(hammer2_pfs_t *pmp)
{
	uint64_t now = ktime_get_ns();

	WRITE_ONCE(pmp->reap_fast, now - READ_ONCE(pmp->reap_when) <
	    HAMMER2_REAP_CROWD);
	WRITE_ONCE(pmp->reap_when, now);
	mod_delayed_work(system_dfl_wq, &pmp->reap_work,
	    pmp->reap_fast ? msecs_to_jiffies(10) : 0);
}

/*
 * The VFS is done with an inode: upstream's hammer2_inactive() and
 * hammer2_reclaim() in one call.  An inode whose last name was removed
 * carries ISUNLINKED from hammer2_inode_unlink_finisher(); the media
 * copy is deleted here, as hammer2_inactive() does, by marking DELETING
 * and queueing the inode for the syncer, which is what upstream calls
 * "dispose of the inode as much as possible right here".  The rest is
 * hammer2_reclaim(): disconnect the vnode and drop its reference.  As
 * upstream says there, the inode cannot be synchronized from inside
 * this call.
 */
static void
hammer2_evict_inode(struct inode *inode)
{
	hammer2_inode_t *ip = VTOI(inode);
	bool reap = false;	/* Linux */

	truncate_inode_pages_final(&inode->i_data);
	clear_inode(inode);

	if (ip == NULL)
		return;
	hammer2_grown_settle(inode);	/* Linux */
	hammer2_inode_lock(ip, 0);
	if ((ip->flags & (HAMMER2_INODE_ISUNLINKED | HAMMER2_INODE_DELETING)) ==
	    HAMMER2_INODE_ISUNLINKED) {
		atomic_set_int(&ip->flags, HAMMER2_INODE_DELETING);
		if (hammer2_inode_discard(ip) == 0) {
			hammer2_inode_delayed_sideq(ip);
			/*
			 * Alone in its group its name is gone from the media
			 * and it is not: a crash leaves it there for good, so
			 * it goes with whatever is committed next.
			 */
			hammer2_sync_mark(ip->pmp, ip, 1);
			reap = (inode->i_sb->s_flags & SB_ACTIVE) &&
			    !hammer2_fsync_lately(&ip->pmp->fsync_last) &&
			    atomic_inc_return(&ip->pmp->reap_seen) %
			    HAMMER2_REAP_START == 0;
		}
	}
	ip->vp = NULL;
	hammer2_inode_unlock(ip);
	if (reap)	/* Linux */
		hammer2_reap_soon(ip->pmp);
	hammer2_inode_drop(ip);
}

/*
 * Returns 0 if the filesystem has tons of free space.
 * Returns 1 if the filesystem has less than 10% remaining.
 * Returns 2 if the filesystem has less than 2%/5% (user/root) remaining.
 *
 * Carried from the FreeBSD port.  This is what keeps the flush's own
 * space: a volume allowed to fill to its last block cannot complete the
 * flush that would commit what was written, and everything since the
 * previous flush is lost.  Measured here before this was carried: two
 * files of five hundred and thirty-three read back whole.
 *
 * XXX Linux: the credential is the Linux one, and root is the root user
 * id rather than a uid of zero in a ucred.
 */
int
hammer2_vfs_enospace(hammer2_inode_t *ip, loff_t bytes, const struct cred *cred)
{
	hammer2_dev_t *hmp;
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_off_t free_reserved, free_nominal;
	int i = smp_load_acquire(&pmp->free_ticks);	/* Linux: before free_* */

	if (i == 0 || i != getticks()) {
		free_reserved = HAMMER2_SEGSIZE;
		free_nominal = 0x7FFFFFFFFFFFFFFFLLU;
		for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
			hmp = pmp->pfs_hmps[i];
			if (hmp == NULL)
				continue;
			if (pmp->pfs_types[i] != HAMMER2_PFSTYPE_MASTER &&
			    pmp->pfs_types[i] != HAMMER2_PFSTYPE_SOFT_MASTER)
				continue;
			if (free_nominal > hammer2_dev_free(hmp)) /* Linux */
				free_nominal = hammer2_dev_free(hmp);
			if (free_reserved < hmp->free_reserved)
				free_reserved = hmp->free_reserved;
		}
		/* Linux: a lease holder's replica, which is no element (F1) */
		hammer2_lease_enospace(pmp, &free_nominal, &free_reserved);
		/* SMP races ok */
		pmp->free_reserved = free_reserved;
		pmp->free_nominal = free_nominal;
		smp_store_release(&pmp->free_ticks, getticks());	/* Linux: after free_* */
	} else {
		free_reserved = pmp->free_reserved;
		free_nominal = pmp->free_nominal;
	}

	if (cred && !uid_eq(cred->fsuid, GLOBAL_ROOT_UID)) {	/* Linux */
		if ((int64_t)(free_nominal - bytes) < (int64_t)free_reserved)
			goto refuse;
	} else {
		if ((int64_t)(free_nominal - bytes) < (int64_t)free_reserved / 2)
			goto refuse;
	}

	if ((int64_t)(free_nominal - bytes) < (int64_t)free_reserved * 2)
		return (1);

	return (0);
refuse:
	/* Linux: what the refusal judged by, for the debug log */
	pr_debug("hammer2: enospace refuses %lld bytes with %lld free, reserve %lld, %lu data and %lu meta allocated\n",
	    (long long)bytes, (long long)free_nominal, (long long)free_reserved,
	    hammer2_alloc_data_bytes, hammer2_alloc_meta_bytes);
	return (2);
}

/*
 * Linux: whether so much is queued that a sync should run now.  Upstream asks
 * at half of each limit, and the limit on files grows with memory; but the
 * files of a copy hang together and go in one commit, and an fsync(2) beside
 * it waits as long as that commit has files to write.  So while there are
 * such calls, a sync runs for fewer files.  Without them the larger one is
 * cheaper: files that are renamed, linked and removed go to the media once.
 */
static bool
hammer2_sync_due(hammer2_pfs_t *pmp)
{
	return (percpu_counter_read_positive(&pmp->inmem_dirty_chains) >
	    hammer2_limit_dirty_chains / 2 ||
	    pmp->sideq_count > hammer2_limit_dirty_inodes / 2 ||
	    (pmp->sideq_count > HAMMER2_SYNC_ASK &&
	    hammer2_fsync_lately(&pmp->fsync_last)));
}

/*
 * Linux: ask for a sync now, once until one has begun.  Every operation past
 * half a limit asks, and moving the work each time took its queue's lock
 * from all of them.
 */
static void
hammer2_sync_ask(hammer2_pfs_t *pmp)
{
	if (READ_ONCE(pmp->sync_asked) == 0 && xchg(&pmp->sync_asked, 1) == 0)
		mod_delayed_work(system_dfl_long_wq, &pmp->sync_work, 0);
}

/*
 * Linux: the chains in memory that wait for a sync, counted for each
 * processor.  Near the limit the exact sum is taken, since what stands on the
 * processors alone could keep a writer waiting at a small limit.
 */
static void
hammer2_dirty_chains_add(hammer2_pfs_t *pmp, int n)
{
	struct percpu_counter *c = &pmp->inmem_dirty_chains;
	unsigned long flags;

	if (likely(c->counters)) {
		percpu_counter_add(c, n);
		return;
	}
	raw_spin_lock_irqsave(&c->lock, flags);
	c->count += n;
	raw_spin_unlock_irqrestore(&c->lock, flags);
}

static bool
hammer2_dirty_chains_over(hammer2_pfs_t *pmp)
{
	struct percpu_counter *c = &pmp->inmem_dirty_chains;

	return (percpu_counter_read_positive(c) >= hammer2_limit_dirty_chains &&
	    (c->counters == NULL ||
	    percpu_counter_sum_positive(c) >= hammer2_limit_dirty_chains));
}

/*
 * It is possible for an excessive number of dirty chains or dirty inodes
 * to build up.  When this occurs we start an asynchronous filesystem sync.
 * If the level continues to build up, we stall, waiting for it to drop,
 * with some hysteresis.
 *
 * XXX Linux: upstream's, which the BSD ports dropped.  DragonFly's kernel
 * calls hammer2_vfs_modifying() before every modifying VOP; here each
 * modifying entry in hammer2_vnops.c calls this beside the reserve
 * check.  trigger_syncer() is the delayed work below, run at once; the
 * tsleep interlock is wait_event's re-test under the queue's lock.
 */
void
hammer2_pfs_memory_wait(hammer2_pfs_t *pmp)
{
	if (pmp == NULL || pmp->mp == NULL)
		return;

	for (;;) {
		/*
		 * Start the syncer running at 1/2 the limit to try
		 * to avoid sleeping.
		 */
		if (hammer2_sync_due(pmp))
			hammer2_sync_ask(pmp);

		/*
		 * Stall at the limit waiting for the counts to drop.
		 * This code will typically be woken up once the count
		 * drops below 3/4 the limit, or in one second.
		 */
		if (!hammer2_dirty_chains_over(pmp) &&
		    pmp->sideq_count < hammer2_limit_dirty_inodes)
			break;

		atomic_set_int(&pmp->memory_waiting, 1);
		if (wait_event_interruptible_timeout(pmp->memory_cv,
		    !hammer2_dirty_chains_over(pmp) &&
		    pmp->sideq_count < hammer2_limit_dirty_inodes,
		    HZ) == -ERESTARTSYS)
			break;
		/*
		 * XXX Linux: a sync that left inodes unwritten for want of
		 * room lowers neither count however long this waits, and the
		 * removal that would make the room waited here with the rest.
		 * A caller has still waited a round, and what it then adds
		 * needs room of its own.
		 */
		if (READ_ONCE(pmp->sync_owed))
			break;
	}
}

/*
 * Wake up any stalled frontend ops waiting, with hysteresis, using
 * 2/3 of the limit.
 */
void
hammer2_pfs_memory_wakeup(hammer2_pfs_t *pmp, int count)
{
	if (pmp) {
		if (count)
			hammer2_dirty_chains_add(pmp, count);
		if (READ_ONCE(pmp->memory_waiting) &&
		    percpu_counter_read_positive(&pmp->inmem_dirty_chains) <=
		    hammer2_limit_dirty_chains * 2 / 3 &&
		    pmp->sideq_count <= hammer2_limit_dirty_inodes * 2 / 3) {
			WRITE_ONCE(pmp->memory_waiting, 0);
			hammer2_lkc_wakeup(&pmp->memory_cv);
		}
	}
}

void
hammer2_pfs_memory_inc(hammer2_pfs_t *pmp)
{
	if (pmp)
		hammer2_dirty_chains_add(pmp, 1);
}

/*
 * Linux: a sync of the whole volume begins.  Its commit writes what each file
 * has grown by, and every fsync(2) waits for that; a program that writes
 * faster than the disk had added seconds of it by then.  So such a writer is
 * slowed from here on (hammer2_sync_pace()), and what it added is written
 * before the commit.
 */
static void
hammer2_sync_hold(struct super_block *sb)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);

	atomic_inc(&pmp->sync_ahead);
	WRITE_ONCE(pmp->sync_far, 0);
	sync_inodes_sb(sb);
}

/*
 * Linux: files written ahead of the kernel's writeback, which goes through
 * a sync's files in one task: after 20,000 new files that was more than half
 * of the sync.  Several tasks take the changed inodes from depq,
 * HAMMER2_SYNC_FILES at a time, each from where the last one stopped.  What
 * they have written the kernel finds clean, and what they have not it writes
 * itself, so nothing depends on them.  An inode a commit has taken off the
 * queue meanwhile ends the walk: the commit writes its inodes' data in several
 * tasks as it is.
 */
#define HAMMER2_SYNC_FILES	32

/*
 * The tasks of a sync: twice sync_threads where a program waits for it, since
 * more of them beside programs that work take from those.
 */
static int
hammer2_sync_tasks(bool waited)
{
	int n = READ_ONCE(hammer2_sync_threads);

	if (n > 1 && waited)
		n *= 2;
	return (min3(n, HAMMER2_SYNC_THREADS_MAX, (int)num_online_cpus()));
}

static int
hammer2_sync_writers_take(hammer2_pfs_t *pmp, hammer2_inode_t **ips)
{
	struct hammer2_sync_writers *w = &pmp->writers;
	hammer2_inode_t *ip = NULL, *last;
	hammer2_depend_t *depend = NULL;
	int n = 0;

	hammer2_spin_ex(&pmp->list_spin);
	last = w->last;
	if (w->left <= 0) {
		/* over */
	} else if (!w->begun) {
		w->begun = true;
		hammer2_soloq_settle_locked(pmp);
		depend = TAILQ_FIRST(&pmp->depq);
	} else if (last && (last->flags & (HAMMER2_INODE_SIDEQ |
	    HAMMER2_INODE_SOLO)) == HAMMER2_INODE_SIDEQ) {
		ip = TAILQ_NEXT(last, qentry);
		if (ip == NULL)
			depend = TAILQ_NEXT(last->depend, entry);
	}
	while (n < HAMMER2_SYNC_FILES) {
		if (ip == NULL) {
			if (depend == NULL)
				break;
			ip = TAILQ_FIRST(&depend->sideq);
			depend = TAILQ_NEXT(depend, entry);
			continue;
		}
		hammer2_inode_ref(ip);
		ips[n++] = ip;
		if (n == HAMMER2_SYNC_FILES)
			break;
		depend = TAILQ_NEXT(ip->depend, entry);
		ip = TAILQ_NEXT(ip, qentry);
	}
	w->left = n ? w->left - n : 0;
	w->last = n ? ips[n - 1] : NULL;
	if (n)
		hammer2_inode_ref(ips[n - 1]);
	hammer2_spin_unex(&pmp->list_spin);
	if (last)
		hammer2_inode_drop(last);
	return (n);
}

static void
hammer2_sync_writers_run(hammer2_pfs_t *pmp)
{
	hammer2_inode_t *ips[HAMMER2_SYNC_FILES];
	struct inode *vp;
	int i, n;

	while ((n = hammer2_sync_writers_take(pmp, ips)) != 0) {
		for (i = 0; i < n; ++i) {
			rcu_read_lock();
			vp = READ_ONCE(ips[i]->vp);
			if (vp && (!S_ISREG(vp->i_mode) ||
			    !mapping_tagged(vp->i_mapping,
			    PAGECACHE_TAG_DIRTY) || !igrab(vp)))
				vp = NULL;
			rcu_read_unlock();
			if (vp) {
				if (i == 0)
					HAMMER2_DEBUG_HOLD(
					    hammer2_writers_hold_ms,
					    "sync writers");
				filemap_flush(vp->i_mapping);
				iput(vp);
			}
			hammer2_inode_drop(ips[i]);
		}
		cond_resched();
	}
}

static void
hammer2_sync_writers_fn(struct work_struct *work)
{
	hammer2_sync_writers_run(container_of(work,
	    struct hammer2_sync_writer, work)->pmp);
}

/*
 * Start them, or have them begin again, where there are enough changed inodes.
 * Only for a sync that somebody waits for: beside programs that create files
 * they took a quarter of the rate.  Not once its ->sync_fs has begun, which
 * ends them and then writes data itself (sync_user), nor while they are being
 * ended.
 */
void
hammer2_sync_writers(hammer2_pfs_t *pmp)
{
	struct hammer2_sync_writers *w = &pmp->writers;
	long queued = READ_ONCE(pmp->sideq_count);
	int i, n;

	n = hammer2_sync_tasks(true) - 1;
	n = min_t(long, n, queued / (4 * HAMMER2_SYNC_FILES));
	if (n < 2)
		return;
	hammer2_spin_ex(&pmp->list_spin);
	if (w->ending == 0 && atomic_read(&pmp->sync_user) == 0) {
		w->on = 1;
		w->begun = false;
		w->left = queued;
		for (i = 0; i < n; ++i)
			queue_work(system_dfl_wq, &w->work[i].work);
	}
	hammer2_spin_unex(&pmp->list_spin);
}

/*
 * End them: ahead of the commit, and of an unmount's eviction, which must not
 * meet an inode they hold.  One that has not begun is taken back.
 */
static void
hammer2_sync_writers_end(hammer2_pfs_t *pmp)
{
	struct hammer2_sync_writers *w = &pmp->writers;
	hammer2_inode_t *last;
	int i;

	hammer2_spin_ex(&pmp->list_spin);
	if (w->on == 0) {
		hammer2_spin_unex(&pmp->list_spin);
		return;
	}
	w->ending++;
	w->left = 0;
	hammer2_spin_unex(&pmp->list_spin);
	for (i = 0; i < ARRAY_SIZE(w->work); ++i)
		cancel_work_sync(&w->work[i].work);
	hammer2_spin_ex(&pmp->list_spin);
	last = w->last;
	w->last = NULL;
	w->ending--;
	w->on = 0;
	hammer2_spin_unex(&pmp->list_spin);
	if (last)
		hammer2_inode_drop(last);
}

/* Linux: the port's own first pass, which slows no writer. */
static void
hammer2_sync_push(struct super_block *sb, unsigned long nr, enum wb_reason why)
{
	atomic_inc(&MPTOPMP(sb)->sync_push);
	if (why == WB_REASON_SYNC)
		hammer2_sync_writers(MPTOPMP(sb));
	writeback_inodes_sb_nr(sb, nr, why);
	if (why == WB_REASON_SYNC)
		hammer2_sync_writers_end(MPTOPMP(sb));
	atomic_dec(&MPTOPMP(sb)->sync_push);
}

/*
 * Linux: sends an eighth of what the files have grown by, for
 * hammer2_save_wait().  An unmount and a freeze hold s_umount and wait for
 * this work to end, so it only tries the lock.
 */
static void
hammer2_save_work(struct work_struct *work)
{
	hammer2_pfs_t *pmp = container_of(work, hammer2_pfs_t, save_work);
	struct super_block *sb = pmp->mp;

	if (sb && down_read_trylock(&sb->s_umount)) {
		if (!sb_rdonly(sb))
			hammer2_sync_push(sb,
			    atomic64_read(&pmp->grown) / 8 >> PAGE_SHIFT,
			    WB_REASON_BACKGROUND);
		up_read(&sb->s_umount);
	}
}

/*
 * Linux: a group goes in one commit however big it is, and a copied tree is
 * one group.  The commit writes what each file has grown by and waits for the
 * disk, and every fsync(2) waits for the commit: 67,000 files held them for
 * five seconds.  So the files of a group bigger than a batch are written ahead
 * of it, with what queues up behind them meanwhile, and their writeback sends
 * the blocks on (hammer2_write_send()).  Nothing is marked and no error is
 * taken: the commit meets both.
 */
static void
hammer2_sync_files(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	hammer2_inode_t *ip, *last = NULL, *ips[32];
	hammer2_depend_t *depend;
	struct inode *vp;
	int i, n;

	while (hmp && !hammer2_dev_in_error(hmp)) {
		n = 0;
		ip = NULL;
		hammer2_spin_ex(&pmp->list_spin);
		if (last == NULL) {
			TAILQ_FOREACH(depend, &pmp->depq, entry)
				if (depend->count > HAMMER2_SYNC_BATCH) {
					ip = TAILQ_FIRST(&depend->sideq);
					break;
				}
		} else if ((last->flags & (HAMMER2_INODE_SIDEQ |
		    HAMMER2_INODE_SOLO)) == HAMMER2_INODE_SIDEQ) {
			/* else a commit has it, and its group with it */
			ip = TAILQ_NEXT(last, qentry);
		}
		for (; ip && n < ARRAY_SIZE(ips); ip = TAILQ_NEXT(ip, qentry)) {
			hammer2_inode_ref(ip);
			ips[n++] = ip;
		}
		hammer2_spin_unex(&pmp->list_spin);
		if (last)
			hammer2_inode_drop(last);
		last = NULL;
		if (n == 0)
			break;
		for (i = 0; i < n; ++i) {
			rcu_read_lock();
			vp = READ_ONCE(ips[i]->vp);
			if (vp && (!S_ISREG(vp->i_mode) || !igrab(vp)))
				vp = NULL;
			rcu_read_unlock();
			if (vp) {
				filemap_flush_range(vp->i_mapping,
				    READ_ONCE(ips[i]->sync_size) &
				    ~HAMMER2_PBUFMASK64, LLONG_MAX);
				iput(vp);
			}
			if (i < n - 1)
				hammer2_inode_drop(ips[i]);
		}
		last = ips[n - 1];
		cond_resched();
	}
	if (last)
		hammer2_inode_drop(last);
}

/*
 * Linux: the syncer.  DragonFly's runs every thirty seconds and on
 * trigger_syncer(); this port flushed metadata on sync(2) alone until a
 * tree of six hundred thousand files held every modified chain in
 * memory between one sync and the next.  A whole-filesystem sync, so
 * the page cache's dirty folios go first as they do for sync(2).  The
 * superblock's lock is tried, not taken: an unmount holds it for write
 * while it cancels this work, and a work waiting on it would run after
 * the superblock was gone.
 */
static void
hammer2_sync_work(struct work_struct *work)
{
	hammer2_pfs_t *pmp = container_of(to_delayed_work(work),
	    hammer2_pfs_t, sync_work);
	struct super_block *sb = pmp->mp;
	unsigned int commit;
	long left, n;
	int asked, whole;
	bool held = false;

	/* cleared ahead of the sync, so a later writer's request is kept */
	asked = xchg(&pmp->sync_asked, 0);
	/* the syncer's own round is not put off by the ones asked for */
	if (time_after_eq(jiffies, pmp->sync_next))
		asked = 0;
	if (!asked)
		pmp->sync_next = jiffies + HAMMER2_SYNC_INTERVAL;
	/* an ask that came while the last sync still ran may be answered */
	if (sb && !pmp->rdonly && (!asked || hammer2_sync_due(pmp)) &&
	    down_read_trylock(&sb->s_umount)) {
		/*
		 * The files' data goes ahead of the commits, which write what
		 * a file has grown by since: inside a commit it keeps every
		 * fsync(2) waiting.  In the syncer's own round a file that
		 * has grown by much more waits to grow further, or it would
		 * fill the commit however often it was written ahead.
		 */
		WRITE_ONCE(pmp->sync_own, !asked);
		if (!sb_rdonly(sb)) {
			hammer2_sync_push(sb, asked ? HAMMER2_SYNC_AHEAD :
			    LONG_MAX, WB_REASON_PERIODIC);
			if (asked && hammer2_fsync_lately(&pmp->fsync_last) &&
			    !hammer2_sync_whole(pmp))
				hammer2_sync_files(pmp);
			held = !asked;
			if (held)
				hammer2_sync_hold(sb);
		}

		/*
		 * Commit what is queued now in batches, so that an fsync(2)
		 * is answered and a writer finds room after one of them,
		 * where a whole sync kept both for a second and more.  The
		 * fsyncs that wait commit before the next batch is marked,
		 * or the first of them would commit that batch with its own;
		 * the time bounds a commit that failed and covered nobody.
		 */
		left = hammer2_sync_whole(pmp) || sb_rdonly(sb) ? 0 :
		    READ_ONCE(pmp->sideq_count);
		whole = !asked || left == 0;
		for (; left > 0; left -= n) {
			hammer2_spin_ex(&pmp->fsync_spin);
			commit = pmp->fsync_next - !pmp->fsync_led;
			hammer2_spin_unex(&pmp->fsync_spin);
			wait_event_timeout(pmp->fsync_wq[commit & 1],
			    hammer2_fsync_ended(pmp, commit), HZ / 10);
			n = hammer2_sync_mark(pmp, NULL, HAMMER2_SYNC_BATCH);
			if (n == 0)
				break;
			/* the whole sync ends a device in error */
			if (hammer2_fsync_commit(pmp, 0, NULL)) {
				whole = 1;
				break;
			}
		}
		if (whole)
			hammer2_sync_filesystem(sb);
		if (held)	/* a device in error is read-only by now */
			atomic_dec(&pmp->sync_ahead);
		WRITE_ONCE(pmp->sync_own, 0);
		up_read(&sb->s_umount);
	}
	if (pmp->mp)
		queue_delayed_work(system_dfl_long_wq, &pmp->sync_work,
		    max_t(long, pmp->sync_next - jiffies, 0));
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: a busy wait between a frontend's read of a remote element's
 * slot and its look at the device, inside the read section
 * (hammer2_pfs_in_error(), hammer2_pfs_bdev()), so the end of a link can
 * be aimed between the two.  Debug build only; zero holds nothing.
 */
static unsigned int hammer2_slot_hold_ms;
module_param_named(slot_hold_ms, hammer2_slot_hold_ms, uint, 0644);

void
hammer2_debug_slot_hold(const hammer2_dev_t *hmp, int i)
{
	unsigned int ms = READ_ONCE(hammer2_slot_hold_ms);

	if (ms == 0 || !hammer2_dev_is_conn(hmp))
		return;
	pr_info("hammer2: slot %d held %u ms\n", i, ms);
	mdelay(ms);
	pr_info("hammer2: slot %d hold ended\n", i);
}
#endif

/*
 * Linux: slot i's device when it is a block device's, NULL for an empty
 * slot and for a remote element's.  The caller is a frontend path of a
 * mounted PFS, which keeps its local devices (hammer2_pfs_in_error() has
 * the rule), so what this returns may be used after it.  A connection's
 * device is looked at here and not handed out.
 */
hammer2_dev_t *
hammer2_pfs_bdev(hammer2_pfs_t *pmp, int i)
{
	hammer2_dev_t *hmp;

	rcu_read_lock();
	hmp = READ_ONCE(pmp->pfs_hmps[i]);
	HAMMER2_DEBUG_SLOT_HOLD(hmp, i);
	if (hammer2_dev_is_conn(hmp))
		hmp = NULL;
	rcu_read_unlock();
	return (hmp);
}

/*
 * Linux: the first slot whose device is a block device, the one statfs,
 * the socket intake and the remote-row ioctls act on.  A slot registered
 * from a span sits on a connection device with no media and may precede
 * the local ones (doc/CLUSTER_PROTOCOL_DESIGN.md, the remote element).
 */
hammer2_dev_t *
hammer2_pfs_first_bdev(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	int i;

	for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp && hmp->bdev_file)
			return (hmp);
	}
	return (NULL);
}

/*
 * Report the filesystem's size and identity.
 *
 * This is upstream's hammer2_vfs_statfs() with its two loops collapsed and
 * its credential check replaced by the field Linux already has for it.
 *
 * Upstream walks iroot's chains and overwrites every field on each pass,
 * so the last non-NULL device wins and the earlier ones are computed and
 * discarded; the first is taken here instead, which is the same answer for
 * the single-device case and an honest one rather than an arbitrary one
 * for a cluster this port cannot mount anyway.
 *
 * The credential check is the interesting half. Upstream subtracts the 5%
 * reserve from all three block counts when the caller is not root, which
 * is a question Linux answers with the fields themselves: f_bfree is what
 * is free and f_bavail is what an unprivileged writer may have, so the
 * reserve is subtracted from one and not the other, and no caller identity
 * is consulted. df reads f_bavail, which is why a full disk still shows a
 * few percent free to root.
 *
 * f_fsid is the PFS uuid rather than the device, because a device carries
 * more than one PFS and each is a separate filesystem to the VFS. Folding
 * sixteen bytes to eight is uuid_to_fsid(), which is the kernel's own
 * helper for exactly this.
 *
 * WHY THERE IS NO NULL CHECK HERE WHEN hammer2_unmount() HAS ONE.  That
 * one exists because a superblock reaches teardown when the mount failed
 * before hammer2_mount_helper() ran, so its pmp really can be NULL.  This
 * is reached only through a dentry, which requires sb->s_root, which
 * hammer2_get_tree() sets after the root inode is resolved and returns an
 * error without setting when that fails.  So pmp and pmp->iroot are both
 * live whenever this runs, and a check for either would be a branch that
 * cannot be taken.  Upstream makes the same assumption and says so about
 * the cluster rather than the inode: iroot exists, but may not have
 * validated its cluster yet, which is why the chain array is read
 * defensively below and the inode pointer is not.
 */
static int
hammer2_statfs(struct dentry *dentry, struct kstatfs *buf)
{
	struct super_block *sb = dentry->d_sb;
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	hammer2_dev_t *hmp;
	hammer2_off_t avail;

	hmp = hammer2_pfs_first_bdev(pmp);
	if (hmp == NULL)
		return (-EIO);		/* Linux: the VFS half is negative */

	/*
	 * HAMMER2_PBUFSIZE is what upstream reports as f_bsize and is the
	 * unit its allocator counts in, so the division below is upstream's
	 * and not a choice made here.
	 */
	buf->f_type = HAMMER2_SUPER_MAGIC;
	buf->f_bsize = HAMMER2_PBUFSIZE;
	buf->f_frsize = HAMMER2_PBUFSIZE;
	buf->f_blocks = hmp->voldata.allocator_size / HAMMER2_PBUFSIZE;
	avail = hammer2_dev_free(hmp);
	buf->f_bfree = avail / HAMMER2_PBUFSIZE;
	avail -= min(avail, hmp->free_reserved);
	buf->f_bavail = avail / HAMMER2_PBUFSIZE;

	buf->f_files = hammer2_inode_inode_count(pmp->iroot);
	buf->f_ffree = 0;	/* Linux: as upstream, inodes are not preallocated */

	/*
	 * Strictly less, which is the bound the core compares against at
	 * both call sites in hammer2_inode.c, so the longest name that fits
	 * is one below the array.
	 */
	buf->f_namelen = HAMMER2_INODE_MAXNAME - 1;
	buf->f_fsid = uuid_to_fsid((__u8 *)&pmp->iroot->meta.pfs_fsid);

	return (0);
}

/*
 * Linux: freeze and thaw (FIFREEZE/FITHAW, fsfreeze(8)).  No BSD port
 * carries these; the VFS contract is the one in fs/super.c, and it does
 * most of the work before the vop is reached: freeze_super() waits every
 * writer out, runs sync_filesystem(), and only then calls ->freeze_fs,
 * which is where a filesystem quiesces anything of its own that the
 * freeze cannot see.
 *
 * What this port has that the freeze cannot see is its own syncer.
 * hammer2_sync_work() is delayed work that reschedules itself every
 * HAMMER2_SYNC_INTERVAL and calls sync_filesystem() from a workqueue
 * thread, so it is not a writer the VFS froze out and it would dirty the
 * volume again while the freeze is meant to hold it still.  Cancelling
 * it is the whole of what this vop has to do beyond the sync already
 * taken; ->unfreeze_fs starts it again.  The syncer's own s_umount is a
 * down_read_trylock(), so it cannot be waiting on the lock this is
 * called under.
 *
 * AN EARLIER RECORD HERE WAS WRONG AND THE MEASUREMENT IS WHY.  This vop
 * was written on 2026-09-29, wedged a volume the first time it was
 * driven, was withdrawn the same day with a DEFER, and was then restored
 * after the wedge was reproduced and attributed.  The withdrawal was
 * made on a hypothesis about this vop's locking that a probe refuted,
 * and the comment that stood here during the withdrawal named that
 * hypothesis as a leading candidate.  That was a defect of its own: a
 * cause written into a source comment without being measured.  What the
 * measurement showed, four probes on the withdrawn build:
 *
 *   - freeze and thaw alone: both return, 10 of 10 iterations, and the
 *     volume unmounts and the module unloads clean afterwards.
 *   - a write while frozen BLOCKS, and a thaw from another process
 *     releases it; the write then lands.
 *   - an unlink while frozen blocks the same way, and a cross-process
 *     thaw releases it.
 *   - freeze and unlink in ONE process, thawed from ANOTHER: also
 *     released.  This is the exact shape that wedged, and it does not
 *     wedge on its own.
 *
 * So the wedge was the exerciser's, not this vop's: it froze the
 * filesystem, wrote and unlinked from the same process that had to thaw,
 * and a write on a frozen filesystem blocks until the thaw, which that
 * process could never reach.  It deadlocked itself.  The vop is carried
 * and `test/hammer2-fiemap.c` measures it, with every blocking call in a
 * child so the thaw is always reached, which is the structure the
 * withdrawn test lacked.
 *
 * The port has writers the freeze cannot see besides the syncer: the
 * dmsg server's snapshot, delete and lease commands, the sync thread's
 * pass and the writing ioctls write a device with no sb_start_write(),
 * and a device's mounts are several superblocks, any of which a freeze
 * may hold.  Each such writer counts itself in on every local device of
 * its PFS (hammer2_pfs_wbegin()), and this vop waits until no writer is
 * counted on any local device of its own.  A writer counted in after
 * this superblock reads frozen refuses instead.  A superblock mounted
 * read-only is frozen with no call here (freeze_super() in fs/super.c),
 * so a writer counted in before such a freeze is not waited for.
 */
static int
hammer2_freeze_fs(struct super_block *sb)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	hammer2_dev_t *hmp;
	int i;

	cancel_delayed_work_sync(&pmp->sync_work);	/* Linux */
	cancel_work_sync(&pmp->save_work);	/* Linux */
	cancel_delayed_work_sync(&pmp->reap_work);	/* Linux */
	smp_mb();	/* Linux: frozen stored before the counts are read */
	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp)
			wait_event(hmp->wr_wq,
			    atomic_read(&hmp->wr_inflight) == 0);
	}
	return (0);
}

/*
 * Linux: a writer outside the VFS counts itself in on every local device
 * of pmp, its devices recorded in wg[HAMMER2_MAXCLUSTER], then refuses
 * with EBUSY if any mounted PFS with an element on one of them reads
 * frozen.  The count comes first and the frozen read after it, so a
 * freeze either sees the count in hammer2_freeze_fs() or is seen here.
 * Called under hammer2_mntlk, which keeps each pmp->mp read here alive
 * (the unmount clears it under the lock).  The writer never sleeps here.
 * hammer2_pfs_wend() counts it out.
 */
int
hammer2_pfs_wbegin(hammer2_pfs_t *pmp, hammer2_dev_t **wg)
{
	struct super_block *sb;
	hammer2_pfs_t *p;
	hammer2_dev_t *hmp;
	int i, j, frozen = 0;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		wg[i] = hammer2_pfs_bdev(pmp, i);
		if (wg[i])
			atomic_inc(&wg[i]->wr_inflight);
	}
	smp_mb__after_atomic();	/* the counts before the frozen reads */
	TAILQ_FOREACH(p, &hammer2_pfslist, mntentry) {
		sb = p->mp;
		if (sb == NULL ||
		    READ_ONCE(sb->s_writers.frozen) == SB_UNFROZEN)
			continue;
		for (j = 0; j < HAMMER2_MAXCLUSTER && !frozen; ++j) {
			hmp = hammer2_pfs_bdev(p, j);
			for (i = 0; hmp && i < HAMMER2_MAXCLUSTER; ++i)
				if (wg[i] == hmp)
					frozen = 1;
		}
		if (frozen)
			break;
	}
	if (frozen) {
		hammer2_pfs_wend(wg);
		return (EBUSY);
	}
	return (0);
}

void
hammer2_pfs_wend(hammer2_dev_t **wg)
{
	int i;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		if (wg[i] && atomic_dec_and_test(&wg[i]->wr_inflight))
			wake_up_all(&wg[i]->wr_wq);
		wg[i] = NULL;
	}
}

static int
hammer2_unfreeze_fs(struct super_block *sb)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);

	if (!pmp->rdonly) {
		WRITE_ONCE(pmp->sync_asked, 0);
		queue_delayed_work(system_dfl_long_wq, &pmp->sync_work, HAMMER2_SYNC_INTERVAL);
	}
	return (0);
}

static const struct super_operations hammer2_sops = {
	.evict_inode	= hammer2_evict_inode,
	.statfs		= hammer2_statfs,		/* Linux */
	.sync_fs	= hammer2_sync_fs,		/* Linux */
	.freeze_fs	= hammer2_freeze_fs,		/* Linux: XXX */
	.unfreeze_fs	= hammer2_unfreeze_fs,		/* Linux: XXX */
};

/*
 * XXX Linux: upstream's read-only to read-write transition, without the
 * two loops that take and drop a write reference on each device vnode.
 * There is no such reference here: the block device file is opened once
 * at mount and never reopened, which is what every filesystem in the
 * tree does, and the writes go out as this module's own bios rather
 * than through that file.  What hammer2_access_devvp() asks on Linux is
 * whether the device is write-protected, which is the question those
 * loops were standing in for.
 *
 * hmp->rdonly is device-wide and is cleared once; pmp->rdonly is
 * per-mount.  Upstream cannot drop the write reference when the last
 * read-write PFS on a device goes back to read-only and says so in an
 * XXX; here there is nothing to drop, so the device simply stays
 * writable for as long as it is mounted.
 */
static int
hammer2_remount_impl(hammer2_dev_t *hmp)
{
	hammer2_volume_t *vol;
	int i, error;

	if (hammer2_dev_in_error(hmp))	/* Linux: a recovery that failed */
		return (EIO);
	for (i = 0; i < hmp->nvolumes; ++i) {
		vol = &hmp->volumes[i];
		error = hammer2_access_devvp(vol->dev->bdev_file, 0);
		if (error)
			return (error);
	}

	for (i = 0; i < hmp->nvolumes; ++i) {
		vol = &hmp->volumes[i];
		if (vol->id == HAMMER2_ROOT_VOLUME) {
			error = hammer2_recovery(hmp);
			if (error)
				return (hammer2_error_to_errno(error));
			hammer2_fixup_pfses(hmp);	/* Linux: as the mount */
		}
	}
	hmp->rdonly = 0;
	hmp->spmp->rdonly = 0;

	return (0);
}

/*
 * Linux: a PFS about to be written makes each local device it has an element
 * on writable, which is what recovers a freemap a crash left behind.  FreeBSD
 * does it for the one device of the mount.  A device whose first mount was
 * read-only has had no recovery, and the first commit on it would say its
 * freemap is current, with blocks of live files still free.
 */
static int
hammer2_remount_pfs(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	int i, error;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp == NULL || !hmp->rdonly)
			continue;
		error = hammer2_remount_impl(hmp);
		if (error)
			return (error);
	}
	return (0);
}

/*
 * Linux: give back what this PFS's devices took ahead.  A sync follows, since
 * only a sync of a PFS writes the volume header that names the freemap; what
 * the unmount of a device flushes after its last PFS's reaches no header.
 */
static void
hammer2_pfs_ahead_return(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	int i;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp)
			hammer2_ahead_return_all(hmp);
	}
}

/*
 * XXX Linux: FreeBSD's MNT_UPDATE branch of hammer2_mount(), which is
 * hammer2_remount() there, reached through ->reconfigure rather than
 * through a second call into the mount path.
 *
 * A NULL ->reconfigure does NOT make the VFS refuse a remount.
 * reconfigure_super() calls the operation only when it is present and
 * then applies fc->sb_flags under fc->sb_flags_mask either way, so
 * "mount -o remount,rw" on a superblock mounted read-only would clear
 * SB_RDONLY with nothing consulted.  Read at the kernel of record, in
 * fs/super.c.
 *
 * The recovery below runs with s_umount held by reconfigure_super().
 * hammer2_recovery() and hammer2_fixup_pfses() walk chains and flush
 * them; neither reaches sync_filesystem(), which wants that lock held
 * rather than taking it, and which the read-only arm calls.
 */
static int
hammer2_reconfigure(struct fs_context *fc)
{
	struct super_block *sb = fc->root->d_sb;
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	int rdonly, error, lease;

	if (!(fc->sb_flags_mask & SB_RDONLY))
		return (0);

	rdonly = (fc->sb_flags & SB_RDONLY) != 0;
	/* Linux: the flag alone went read-only with the error, not the PFS */
	if (!rdonly && hammer2_pfs_in_error(pmp))
		return (-EIO);
	if (rdonly == pmp->rdonly)
		return (0);
	/*
	 * Linux: a lease holder past its bound leaves by the unmount alone,
	 * not as a replica in place (doc/LEASE_PROTOCOL_DESIGN.md, section
	 * 7); ext4 refuses this change after a shutdown with the same errno.
	 */
	if (hammer2_lease_down(pmp))
		return (-EROFS);

	if (rdonly) {
		/*
		 * Read-write to read-only is per-mount: the device stays
		 * open as it is, and a sibling PFS on it that is still
		 * read-write is unaffected.
		 *
		 * Linux: sync_filesystem() first, as ext4 does on this
		 * transition, so every dirty folio is written whether or not
		 * its inode is on this PFS's queue.  A write fault queues the
		 * inode through ->update_time, so the PFS sync alone covers a
		 * fault that stamped it; one that read the time unchanged
		 * does not queue it.  SB_RDONLY is applied after this
		 * returns, so the sync is not skipped as a read-only one.
		 */
		error = hammer2_sync_filesystem(sb);	/* Linux */
		if (error)
			return (error);
		/* Linux: a root filesystem is powered off from here */
		hammer2_lk_ex(&hammer2_mntlk);
		hammer2_pfs_ahead_return(pmp);
		hammer2_lk_unlock(&hammer2_mntlk);
		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		hammer2_lk_ex(&hammer2_mntlk);
		pmp->rdonly = 1;
		/* Linux: and no page of the term is kept by the next reread */
		WRITE_ONCE(pmp->cache_own, atomic_read(&pmp->cache_gen) + 1);
		hammer2_lease_release(pmp);	/* Linux: the handover's record */
		/* Linux: the holder's quorum of one ends after its last sync */
		hammer2_lease_holder_set(pmp, 0, 0, 0);
		wake_up_all(&pmp->lease_ack_wq);	/* Linux: fsyncs see the term end */
		/* Linux: and a member read-only is a replica (R1) */
		WRITE_ONCE(pmp->lease_replica, hammer2_lease_replica_rows(pmp));
		if (pmp->lease_replica)	/* Linux: its source, once more */
			hammer2_lease_reregister(pmp, 0);
		hammer2_lk_unlock(&hammer2_mntlk);
		return (0);
	}

	/*
	 * XXX Linux: a PFS with a remote element is read-only until the
	 * protocol that writes through one is settled
	 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the client side).  The test and
	 * the write of pmp->rdonly are under hammer2_mntlk, which the
	 * registration holds while it tests pmp->rdonly, so a remount cannot
	 * pass its test while a registration installs a slot.
	 */
	hammer2_lk_ex(&hammer2_mntlk);
	lease = hammer2_lease_member(pmp, NULL);	/* Linux */
	if (!lease && hammer2_remote_has_slot(pmp) && !HAMMER2_CTL_NOROGATE) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hprintf("read-write remount refused: a remote element is registered\n");
		return (-EROFS);
	}
	error = hammer2_remount_pfs(pmp);
	if (error) {
		hammer2_lk_unlock(&hammer2_mntlk);
		hprintf("read-write remount refused %d\n", error);
		return (-error);	/* Linux: the VFS half */
	}
	if (!lease) {
		pmp->rdonly = 0;
		hammer2_lk_unlock(&hammer2_mntlk);
		error = hammer2_savelog_mount(sb, 0);	/* Linux */
		if (error)
			pmp->rdonly = 1;
		return (error);
	}
	hammer2_lk_unlock(&hammer2_mntlk);

	/*
	 * Linux: a lease member asks for the term (section 4, M3); the
	 * election clears pmp->rdonly in its grant's hold of the lock.
	 */
	error = hammer2_lease_elect(&pmp->pfs_clid, HAMMER2_LEASE_ELECT_MOUNT);
	if (error)
		hprintf("read-write remount refused: lease %d\n", error);
	else
		hammer2_lease_refresh(sb);
	return (-error);
}

static const struct fs_context_operations hammer2_context_ops = {
	.parse_param	= hammer2_parse_param,
	.get_tree	= hammer2_get_tree,
	.reconfigure	= hammer2_reconfigure,
	.free		= hammer2_free_fs_context,
};

static int
hammer2_init_fs_context(struct fs_context *fc)
{
	struct hammer2_fs_context *ctx;

	ctx = kzalloc_obj(struct hammer2_fs_context);
	if (ctx == NULL)
		return (-ENOMEM);
	ctx->cluster_fd = -1;	/* Linux: as mount_hammer2 leaves it */

	fc->fs_private = ctx;
	fc->ops = &hammer2_context_ops;

	return (0);
}

/*
 * Unmount helper, unhook the system mount from our PFS.
 *
 * If hmp is supplied a mount responsible for being the first to open
 * the block device failed and the block device and all PFSs using the
 * block device must be cleaned up.
 *
 * If pmp is supplied multiple devices might be backing the PFS and each
 * must be disconnected.  This might not be the last PFS using some of the
 * underlying devices.  Also, we have to adjust our hmp->mount_count
 * accounting for the devices backing the pmp which is now undergoing an
 * unmount.
 */
static void
hammer2_unmount_helper(struct super_block *sb, hammer2_pfs_t *pmp,
    hammer2_dev_t *hmp)
{
	hammer2_cluster_t *cluster;
	hammer2_chain_t *rchain;
	int i;

	/*
	 * If no device supplied this is a high-level unmount and we have to
	 * to disconnect the mount, adjust mount_count, and locate devices
	 * that might now have no mounts.
	 */
	if (pmp) {
		KKASSERT(hmp == NULL);
		KKASSERT(MPTOPMP(sb) == pmp);
		hammer2_unregister_sb(pmp);	/* Linux: before mp is cleared */
		cancel_delayed_work_sync(&pmp->sync_work);	/* Linux */
		cancel_work_sync(&pmp->save_work);	/* Linux */
		cancel_delayed_work_sync(&pmp->reap_work);	/* Linux */
		hammer2_lease_holder_set(pmp, 0, 0, 0);	/* Linux: after the syncs */
		WRITE_ONCE(pmp->lease_down, 0);
		WRITE_ONCE(pmp->lease_replica, 0);
		WRITE_ONCE(pmp->own_ok, 0);	/* Linux */
		pmp->savelog = NULL;	/* Linux */
		atomic_set(&pmp->save_files, 0);
		pmp->save_lost = 0;
		pmp->mp = NULL;
		WRITE_ONCE(sb->s_fs_info, NULL);	/* Linux: hammer2_d_revalidate() */
		hammer2_bdiuse_unlink(pmp);	/* Linux */

		/*
		 * After pmp->mp is cleared we have to account for
		 * mount_count.
		 */
		cluster = &pmp->iroot->cluster;
		for (i = 0; i < cluster->nchains; ++i) {
			rchain = cluster->array[i].chain;
			if (rchain == NULL)
				continue;
			if (hammer2_dev_is_conn(rchain->hmp))	/* XXX Linux */
				continue;
			--rchain->hmp->mount_count;
			/* Scrapping hmp now may invalidate the pmp. */
		}
again:
		TAILQ_FOREACH(hmp, &hammer2_mntlist, mntentry) {
			if (hmp->mount_count == 0) {
				hammer2_unmount_helper(NULL, NULL, hmp);
				goto again;
			}
		}
		return;
	}

	/*
	 * Try to terminate the block device.  We can't terminate it if
	 * there are still PFSs referencing it.
	 */
	if (hmp->mount_count) {
		hprintf("%d PFS mounts still exist\n", hmp->mount_count);
		return;
	}

	/*
	 * Decomission the network before we start messing with the
	 * device and PFS.
	 */
	hammer2_iocom_uninit(hmp);

	hammer2_bulkfree_uninit(hmp);
	hammer2_savelog_free(hmp);	/* Linux */
	hammer2_chain_keep_stop(hmp);	/* Linux */
	hammer2_pfsfree_scan(hmp, 0);

	hammer2_ahead_set(hmp, 0);	/* Linux */

	/*
	 * Flush whatever is left.  Unmounted but modified PFS's might still
	 * have some dirty chains on them.
	 */
	hammer2_chain_lock(&hmp->vchain, HAMMER2_RESOLVE_ALWAYS);
	hammer2_chain_lock(&hmp->fchain, HAMMER2_RESOLVE_ALWAYS);

	if (hmp->fchain.flags & HAMMER2_CHAIN_FLUSH_MASK) {
		hammer2_voldata_modify(hmp);
		hammer2_flush(&hmp->fchain,
		    HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_ALL);
	}
	hammer2_chain_unlock(&hmp->fchain);

	if (hmp->vchain.flags & HAMMER2_CHAIN_FLUSH_MASK)
		hammer2_flush(&hmp->vchain,
		    HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_ALL);
	hammer2_chain_unlock(&hmp->vchain);

	if ((hmp->vchain.flags | hmp->fchain.flags) &
	    HAMMER2_CHAIN_FLUSH_MASK) {
		hprintf("chains left over after final sync "
		    "vchain %08x fchain %08x\n",
		    hmp->vchain.flags, hmp->fchain.flags);
		/*
		 * XXX Linux: upstream asserts here.  A device in error leaves
		 * them, and so does a block the flush could not read.
		 */
	}

	hammer2_pfsfree_scan(hmp, 1);
	KKASSERT(hmp->spmp == NULL);

	/* Finish up with the device vnode. */
	hammer2_io_discard(hmp);	/* Linux: before the close writes it back */
	hammer2_volhdr_drop(hmp);	/* Linux */
	if (!TAILQ_EMPTY(&hmp->devvp_list)) {
		hammer2_close_devvp(&hmp->devvp_list);
		hammer2_cleanup_devvp(&hmp->devvp_list);
	}
	KKASSERT(TAILQ_EMPTY(&hmp->devvp_list));

	/*
	 * Clear vchain/fchain flags that might prevent final cleanup
	 * of these chains.
	 */
	if (hmp->vchain.flags & HAMMER2_CHAIN_MODIFIED) {
		this_cpu_add(hammer2_count_chain_modified, -1);
		atomic_clear_int(&hmp->vchain.flags, HAMMER2_CHAIN_MODIFIED);
	}
	if (hmp->vchain.flags & HAMMER2_CHAIN_UPDATE)
		atomic_clear_int(&hmp->vchain.flags, HAMMER2_CHAIN_UPDATE);

	if (hmp->fchain.flags & HAMMER2_CHAIN_MODIFIED) {
		this_cpu_add(hammer2_count_chain_modified, -1);
		atomic_clear_int(&hmp->fchain.flags, HAMMER2_CHAIN_MODIFIED);
	}
	if (hmp->fchain.flags & HAMMER2_CHAIN_UPDATE)
		atomic_clear_int(&hmp->fchain.flags, HAMMER2_CHAIN_UPDATE);

	/*
	 * XXX Linux: a chain whose flush failed keeps UPDATE, and
	 * hammer2_chain_lastdrop() parks it at zero refs on its parent's
	 * tree until a flush clears the flag.  No flush follows the final
	 * sync above, so the drops below would leave every such subtree
	 * allocated, which the unload's leak check counts.  Scrap them
	 * bottom-up here and say what is lost: nothing in them reached
	 * the disk, and the fill's writers were told so at the time.
	 */
	{
		struct hammer2_scrap_count sc = { .ilo = HAMMER2_KEY_MAX };

		hammer2_unmount_scrap(&hmp->vchain, &sc);
		hammer2_unmount_scrap(&hmp->fchain, &sc);
		hprintf_each("unmount scrapped %d chain(s): %d inode %d indirect %d data %d other, inode keys %016llx-%016llx\n",
		    sc.inode + sc.indirect + sc.data + sc.other, sc.inode,
		    sc.indirect, sc.data, sc.other,
		    (unsigned long long)(sc.inode ? sc.ilo : 0),
		    (unsigned long long)sc.ihi);
	}

#ifdef HAMMER2_INVARIANTS
	hammer2_dump_chain(&hmp->vchain, 0, 0, -1, 'v');
	hammer2_dump_chain(&hmp->fchain, 0, 0, -1, 'f');
#endif
	/*
	 * Final drop of embedded volume/freemap root chain to clean up
	 * [vf]chain.core ([vf]chain structure is not flagged ALLOCATED so
	 * it is cleaned out and then left to rot).
	 */
	hammer2_chain_drop(&hmp->vchain);
	hammer2_chain_drop(&hmp->fchain);

	hammer2_chain_keep_uninit(hmp);	/* Linux */
	hammer2_direct_drain(hmp);	/* Linux */
	hammer2_io_hash_cleanup_all(hmp);
	if (hmp->iofree_count)
		hprintf("XXX %d I/O's left hanging\n", hmp->iofree_count);

	TAILQ_REMOVE(&hammer2_mntlist, hmp, mntentry);
	hammer2_mtx_destroy(&hmp->link_mtx);	/* XXX Linux */
	hammer2_io_hash_destroy(hmp);

	hammer2_lk_destroy(&hmp->vollk);
	hammer2_lk_destroy(&hmp->bulklk);
	hammer2_lk_destroy(&hmp->bflk);
	for (i = 0; i < HAMMER2_AHEAD_SLOTS; ++i)	/* Linux */
		hammer2_mtx_destroy(&hmp->ahead[i].lock);

	hammer2_print_iostat(&hmp->iostat_read, "read");
	hammer2_print_iostat(&hmp->iostat_write, "write");

	WARN_ON_ONCE(!list_empty(&hmp->bdi_users));	/* Linux */
	if (hmp->bdi) {		/* Linux: every sb's reference is dropped */
		bdi_unregister(hmp->bdi);
		bdi_put(hmp->bdi);
	}
	kvfree(hmp->heur_dedup);	/* Linux */
	/* Linux: after a grace period, hammer2_sent_done() */
	adjust_malloc_leak(-(int)sizeof(*hmp), M_HAMMER2);
	kvfree_rcu_mightsleep(hmp);

#ifdef HAMMER2_MALLOC
	if (TAILQ_EMPTY(&hammer2_mntlist)) {
		if (malloc_leak_m_hammer2)
			hprintf("XXX M_HAMMER2 %d bytes leaked\n",
			    malloc_leak_m_hammer2);
		if (malloc_leak_m_hammer2_lz4)
			hprintf("XXX M_HAMMER2_LZ4 %d bytes leaked\n",
			    malloc_leak_m_hammer2_lz4);
		if (malloc_leak_m_temp)
			hprintf("XXX M_TEMP %d bytes leaked\n",
			    malloc_leak_m_temp);
	}
#endif
}

/*
 * XXX Linux: upstream's hammer2_unmount() returns an error and the VFS
 * can refuse the unmount on it.  Linux's ->kill_sb returns void and is
 * called after the unmount has already been decided, so there is no
 * error to return and no caller to return it to.  What upstream does
 * with the value is fail the unmount when vflush() fails, which is the
 * one branch that cannot happen here: kill_anon_super() has already run
 * by the time this is called, and evicting every inode and the root
 * dentry is exactly what vflush() was for.
 */
/*
 * XXX Linux: the loop over the SYNCQ of upstream's hammer2_vfs_sync_pmp(), a
 * function so that more than one thread can run it at once.  Takes (max)
 * inodes off the queue at most and returns the bits of its dorestart.
 */
static int
hammer2_sync_queue(hammer2_pfs_t *pmp, int roothold, int max, long *nowedp)
{
	hammer2_chain_t *held = NULL, *cursor = NULL;	/* Linux */
	hammer2_inode_t *ip, *next, *few[HAMMER2_SYNC_TAKE];	/* Linux */
	uint32_t fewflags[HAMMER2_SYNC_TAKE];	/* Linux */
	struct {	/* one index block's inodes, see below */
		hammer2_inode_t	*ips[1 << HAMMER2_SYNC_RUN_RADIX];
		uint32_t	flags[1 << HAMMER2_SYNC_RUN_RADIX];
	} *run = max > HAMMER2_SYNC_TAKE ?
	    kmalloc(sizeof(*run), GFP_NOFS | __GFP_NOWARN) : NULL;
	hammer2_inode_t **ips = run ? run->ips : few;
	uint32_t *flags = run ? run->flags : fewflags;
	const int room = run ? ARRAY_SIZE(run->ips) : HAMMER2_SYNC_TAKE;
	struct inode *vp;	/* XXX Linux: was struct vnode * */
	uint32_t pass2;
	int owed;	/* Linux */
	int dorestart = 0, error, loops = 0;
	int take, i = 0, n = 0;	/* Linux */
	hammer2_key_t old;	/* Linux */
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);	/* Linux */
	hammer2_chain_t *chain;	/* Linux */
	u64 pbase, places[HAMMER2_AHEAD_LANES];	/* Linux */
	int np = 0, p;	/* Linux */

	for (;;) {
		/*
		 * XXX Linux: several inodes under one hold of the spin lock,
		 * which every frontend takes to queue what it changed.  An
		 * inode off the SYNCQ and not yet locked is where DragonFly
		 * leaves one as well, and PASS2 brings back what a frontend
		 * does to it there.  One at a time near the queue's end, so
		 * that no thread sits on work the others have run out of.
		 * Ahead of that a thread takes on to the end of a run of one
		 * index block, 128 numbers wide at the least where the index
		 * is full: each inode is put in, taken out and flushed under
		 * that block's lock, and new ones have consecutive numbers.
		 * (cursor) is the block the last new one went into, past the
		 * way down from the PFS root, where the threads would meet.
		 */
		if (i == n) {
			if (np && n >= HAMMER2_PBUFSIZE / HAMMER2_INODE_BYTES)
				hammer2_sync_send(hmp, places, np);
			i = n = np = 0;
			take = clamp(READ_ONCE(pmp->sideq_count) /
			    HAMMER2_SYNC_SHARE, 1, HAMMER2_SYNC_TAKE);
			hammer2_spin_ex(&pmp->list_spin);
			ip = TAILQ_FIRST(&pmp->syncq);
			while (ip && max > 0 && (n < take ||
			    (take == HAMMER2_SYNC_TAKE && n < room &&
			    (ip->meta.inum ^ ips[n - 1]->meta.inum) >>
			    HAMMER2_SYNC_RUN_RADIX == 0))) {
				next = TAILQ_NEXT(ip, qentry);
				/*
				 * XXX The PFS root is held on the SYNCQ for
				 * stage 2, see below.  A frontend waiting on
				 * it moves it to the head.
				 */
				if (roothold && ip == pmp->iroot) {
					ip = next;
					continue;
				}

				/*
				 * Remove the inode from the SYNCQ, transfer
				 * the syncq ref to us.  We must clear SYNCQ to
				 * allow any potential front-end deadlock to
				 * proceed.  We must set PASS2 so the
				 * dependency code knows what to do.
				 */
				pass2 = ip->flags;
				cpu_ccfence();
				if (atomic_cmpset_int(&ip->flags, pass2,
				    (pass2 & ~(HAMMER2_INODE_SYNCQ |
				    HAMMER2_INODE_SYNCQ_WAKEUP)) |
				    HAMMER2_INODE_SYNCQ_PASS2) == 0)
					continue;
				TAILQ_REMOVE(&pmp->syncq, ip, qentry);
				--pmp->sideq_count;
				--max;
				flags[n] = pass2;
				ips[n++] = ip;
				ip = next;
			}
			hammer2_spin_unex(&pmp->list_spin);
			if (n == 0)
				break;

			/* Tickle anyone waiting on ip->flags. */
			for (take = 0; take < n; ++take)
				if (flags[take] & HAMMER2_INODE_SYNCQ_WAKEUP)
					hammer2_mtx_wakeup(
					    &ips[take]->syncq_cv); /* XXX Linux */
		}
		pass2 = flags[i];
		ip = ips[i++];
		/* XXX Linux: after a long run none of them is in a cache */
		if (i < n)
			hammer2_inode_prefetch_chain(ips[i]);
		if (i + 1 < n)
			hammer2_inode_prefetch(ips[i + 1]);

		/* The hysteresis on the dirty inode count. */
		if (++loops > hammer2_limit_dirty_inodes / 20) {
			loops = 0;
			hammer2_pfs_memory_wakeup(pmp, 0);
		}

		/*
		 * We need the vp in order to vfsync() dirty buffers, so if
		 * one isn't attached we can skip it.
		 *
		 * Ordering the inode lock and then the vnode lock has the
		 * potential to deadlock.  If we had left SYNCQ set that could
		 * also deadlock us against the frontend even if we don't hold
		 * any locks, but the latter is not a problem now since we
		 * cleared it.  igetv will temporarily release the inode lock
		 * in a safe manner to work-around the deadlock.
		 *
		 * Unfortunately it is still possible to deadlock when the
		 * frontend obtains multiple inode locks, because all the
		 * related vnodes are already locked (nor can the vnode locks
		 * be released and reacquired without messing up RECLAIM and
		 * INACTIVE sequencing).
		 *
		 * The solution for now is to move the vp back onto SIDEQ
		 * and set dorestart, which will restart the flush after we
		 * exhaust the current SYNCQ.  Note that additional
		 * dependencies may build up, so we definitely need to move
		 * the whole SIDEQ back to SYNCQ when we restart.
		 */
		vp = ip->vp; /* NULL after vflush() */
		if (vp) {
			if (igrab(vp) == NULL) {	/* XXX Linux: was vget() */
				/*
				 * Failed to get the vnode, requeue the inode
				 * (PASS2 is already set so it will be found
				 * again on the restart).  Then unlock.
				 */
				vp = NULL;
				dorestart |= 1;
				debug_hprintf("inum %016llx vget failed\n",
				    (long long)ip->meta.inum);
				hammer2_mtx_ex(&ip->lock);
				hammer2_inode_delayed_sideq(ip);
				hammer2_mtx_unlock(&ip->lock);
				hammer2_inode_drop(ip);

				/*
				 * If PASS2 was previously set we might
				 * be looping too hard, ask for a delay
				 * along with the restart.
				 */
				if (pass2 & HAMMER2_INODE_SYNCQ_PASS2)
					dorestart |= 2;
				continue;
			}
		}

		/*
		 * XXX Linux: the mapping is written back before ip->lock is
		 * taken, where upstream's vfsync() runs under it.  A writer
		 * in hammer2_write_end() holds a folio lock and takes
		 * ip->lock to extend the file, and writeback_iter() under
		 * this lock waits for that folio; upstream's vnode lock
		 * serializes the two and i_rwsem is not held here.  The
		 * sanitizer kernel's fill sat in that cycle at file 438
		 * with lockdep silent, a folio lock being a bit and not a
		 * class.  hammer2_fsync() already flushes first.
		 */
		/*
		 * Linux: only what the file has grown by, for its new size
		 * not to go without it.  Who asks for a file's data has
		 * written it ahead of the sync, and the rest is writeback's:
		 * written here it kept every fsync(2) waiting, and a file
		 * somebody writes without end is never clean.  A pass's
		 * snapshot asks for none and leaves it to the pass after it.
		 * A truncation lowers sync_size, so what is written after one
		 * is new.
		 */
		error = 0;
		if (vp && (READ_ONCE(ip->meta.size) > READ_ONCE(ip->sync_size) ||
		    (ip->flags & HAMMER2_INODE_LOGGED))) {
			hammer2_mtx_ex(&ip->lock);
			/* All of it where a record has what its pages have. */
			old = ip->flags & HAMMER2_INODE_LOGGED ? 0 :
			    ip->sync_size;
			ip->sync_size = ip->meta.size;
			WRITE_ONCE(ip->sync_takes, 1);	/* hammer2_save_wait() */
			hammer2_mtx_unlock(&ip->lock);
			error = -hammer2_inode_writeback(vp,
			    old & ~HAMMER2_PBUFMASK64, LLONG_MAX);
			if (error)
				hprintf("inum %016llx vnode flush failed %d\n",
				    (long long)ip->meta.inum, error);
		}
#if defined(HAMMER2_LOCKDEBUG)
		if (vp && S_ISREG(vp->i_mode))
			hammer2_debug_hold(xchg(&hammer2_syncq_hold_ms, 0),
			    "sync inode");
#endif

		/*
		 * Relock the inode, and we inherit a ref from the above.
		 * We will check for a race after we acquire the vnode.
		 */
		/* XXX2 DragonFly takes inode lock before vget */
		hammer2_mtx_ex(&ip->lock);
		WRITE_ONCE(ip->sync_takes, 0);	/* Linux: the lock keeps the size */
		if (error)	/* Linux: written again at the next sync */
			ip->sync_size = 0;

		/*
		 * If the inode wound up on a SIDEQ again it will already be
		 * prepped for another PASS2.  In this situation if we flush
		 * it now we will just wind up flushing it again in the same
		 * syncer run, so we might as well not flush it now.
		 *
		 * XXX Linux: queued alone, it is taken back and flushed now.
		 * The writeback above queues every file with unwritten data
		 * that way, its blocks changing its inode, and the sync then
		 * ran a second round over all of them.  Alone, no other inode
		 * has to reach the media with it.  Not where it has grown
		 * since: the new size would go without its pages, and the
		 * second round writes them.
		 */
		if ((ip->flags & HAMMER2_INODE_SIDEQ) && !(vp &&
		    ip->meta.size > ip->sync_size && error == 0 &&
		    (mapping_tagged(vp->i_mapping, PAGECACHE_TAG_DIRTY) ||
		    hammer2_inode_writing(ip)))) {
			hammer2_spin_ex(&pmp->list_spin);
			hammer2_inode_settle_locked(ip);
			if (ip->depend == &ip->depend_static &&
			    ip->depend->count == 1) {
				hammer2_inode_unqueue_locked(ip);
				hammer2_spin_unex(&pmp->list_spin);
				hammer2_inode_drop(ip);	/* the sideq's ref */
			} else {
				hammer2_spin_unex(&pmp->list_spin);
			}
		}
		if (ip->flags & HAMMER2_INODE_SIDEQ) {
			if (ip->flags & HAMMER2_INODE_LOGGED)	/* Linux */
				hammer2_sync_mark(pmp, ip, 0);
			hammer2_mtx_unlock(&ip->lock);
			hammer2_inode_drop(ip);
			if (vp)
				iput(vp);	/* XXX Linux: was vput() */
			dorestart |= 1;
			continue;
		}

#if defined(HAMMER2_LOCKDEBUG)
		if (vp && S_ISREG(vp->i_mode))
			hammer2_debug_hold(xchg(&hammer2_synclk_hold_ms, 0),
			    "sync locked inode");
#endif

		/*
		 * Ok we have the inode exclusively locked and if vp is
		 * not NULL that will also be exclusively locked.  Do the
		 * meat of the flush.  Linux: the vnode flush ran above.
		 */

		/*
		 * If the inode has not yet been inserted into the tree
		 * we must do so.  Then sync and flush it.  The flush should
		 * update the parent.
		 */
		owed = 0;	/* XXX Linux: what the backend refused */
		if (ip->flags & HAMMER2_INODE_DELETING) {
			debug_hprintf("inum %016llx destroy\n",
			    (long long)ip->meta.inum);
			owed = hammer2_inode_chain_des(ip, &held); /* Linux */
			/*
			 * XXX Linux: off the index, and with no vnode, it is
			 * reached by nothing.  Upstream gives it a new block
			 * for its last link count and flushes that.  What its
			 * chains still hold goes with the last drop.
			 */
			if (owed == 0 && ip->cluster.nchains == 1) {
				atomic_clear_int(&ip->flags,
				    HAMMER2_INODE_RESIZED |
				    HAMMER2_INODE_MODIFIED |
				    HAMMER2_INODE_DIRTYDATA);
				goto flushed;
			}
		} else if (ip->flags & HAMMER2_INODE_CREATING) {
			debug_hprintf("inum %016llx insert\n",
			    (long long)ip->meta.inum);
			owed = hammer2_inode_chain_ins(ip, &cursor);	/* Linux */
		}
		if (ip->meta.type == HAMMER2_OBJTYPE_DIRECTORY &&
		    ip != pmp->iroot && ip->cluster.nchains == 1)	/* Linux */
			hammer2_index_flush(pmp, ip->cluster.array[0].chain,
			    false);

		/*
		 * Because I kinda messed up the design and index the inodes
		 * under the root inode, along side the directory entries,
		 * we can't flush the inode index under the iroot until the
		 * end.  If we do it now we might miss effects created by
		 * other inodes on the SYNCQ.
		 *
		 * Do a normal (non-FSSYNC) flush instead, which allows the
		 * vnode code to work the same.  We don't want to force iroot
		 * back onto the SIDEQ, and we also don't want the flush code
		 * to update pfs_iroot_blocksets until the final flush later.
		 *
		 * XXX at the moment this will likely result in a double-flush
		 * of the iroot chain.
		 */
		debug_hprintf("inum %016llx pinum %016llx chain-sync\n",
		    (long long)ip->meta.inum, (long long)ip->meta.iparent);
		if (ip != pmp->iroot && ip->cluster.nchains == 1 &&
		    (ip->flags & (HAMMER2_INODE_RESIZED |
		    HAMMER2_INODE_MODIFIED))) {		/* XXX Linux */
			owed |= hammer2_inode_chain_sync_flush(ip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC, &held);
			goto flushed;
		}
		owed |= hammer2_inode_chain_sync(ip);

		if (ip == pmp->iroot) {
			owed |= hammer2_inode_chain_flush(ip,
			    HAMMER2_XOP_INODE_STOP);
			if (owed == 0)
				WRITE_ONCE(pmp->root_names, 0);	/* Linux */
		} else
			owed |= hammer2_inode_chain_flush(ip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC);
flushed:
		chain = ip->cluster.array[0].chain;	/* Linux */
		if (chain && chain->hmp == hmp && owed == 0 &&
		    np < ARRAY_SIZE(places) &&
		    (ip->flags & HAMMER2_INODE_DELETING) == 0) {
			pbase = READ_ONCE(chain->bref.data_off) &
			    ~HAMMER2_PBUFMASK64;
			for (p = 0; p < np && places[p] != pbase; p++)
				;
			if (pbase && p == np)
				places[np++] = pbase;
		}
		hammer2_sync_error(pmp, ip, owed);	/* Linux */
		if (owed == 0 && error == 0)
			hammer2_save_paid(ip);		/* Linux */
		/*
		 * XXX Linux: ahead of the queueing below, where upstream has
		 * it after.  A write(2) marks its file dirty with no lock of
		 * the inode's, so a file somebody writes is always queued
		 * there, and with PASS2 still set the sync ran again for it,
		 * for as long as it was written.  The inode is in the tree;
		 * what came since is the next sync's.
		 */
		atomic_clear_int(&ip->flags, HAMMER2_INODE_SYNCQ_PASS2);
		if (vp) {
			if ((ip->flags & (HAMMER2_INODE_MODIFIED |
			    HAMMER2_INODE_RESIZED |
			    HAMMER2_INODE_DIRTYDATA)) == 0 || owed) {
				/*
				 * DragonFly uses DragonFly's vsyncscan specific
				 * vclrisdirty() here.
				 */
			} else {
				hammer2_inode_delayed_sideq(ip);
			}
			iput(vp);	/* XXX Linux: was vput() */
			vp = NULL; /* safety */
		}
		/*
		 * XXX Linux: what found no space is owed to the next sync, the
		 * inode in memory being the only one that knows.  Queued once
		 * PASS2 is clear, or this sync would restart for it without
		 * end, and not in an unmount, whose last sync has none after
		 * it to take the reference.  An inode that cannot be read is
		 * told once and tried at its next change: queued, it would
		 * fail every fsync(2) of every file from here on.
		 */
		if (owed & HAMMER2_ERROR_ENOSPC)
			WRITE_ONCE(pmp->sync_short, 1);
		if (((owed & HAMMER2_ERROR_ENOSPC) ||
		    (ip->flags & HAMMER2_INODE_LOGGED)) &&
		    pmp->mp && (pmp->mp->s_flags & SB_ACTIVE)) {
			hammer2_inode_delayed_sideq(ip);
			++*nowedp;
		}
		hammer2_inode_unlock(ip); /* unlock+drop */
		/* ip pointer invalid */

		/*
		 * If the inode got dirted after we dropped our locks,
		 * it will have already been moved back to the SIDEQ.
		 */
	}
	if (held)	/* Linux: the index block of the last inode */
		hammer2_chain_drop_unhold(held);
	if (cursor)
		hammer2_chain_drop_unhold(cursor);
	kfree(run);

	return (dorestart);
}

struct hammer2_sync_helper {
	struct work_struct	work;
	hammer2_pfs_t		*pmp;
	int			dorestart;
	long			nowed;
};

static void
hammer2_sync_helper_fn(struct work_struct *work)
{
	struct hammer2_sync_helper *h = container_of(work,
	    struct hammer2_sync_helper, work);

	h->dorestart |= hammer2_sync_queue(h->pmp, 1, INT_MAX, &h->nowed);
}

/*
 * Linux: empty the SYNCQ, with helpers beside the caller where it is long.
 *
 * What a program changes faster than its sync writes out it waits for in
 * hammer2_pfs_memory_wait(), so the rate of a long run of creates, removals
 * or attribute changes is the sync's, and one thread wrote an inode in 8 us.
 *
 * Each inode is one thread's, taken off the queue under list_spin, and a
 * thread holds one inode's lock and no other's.  What two of them meet at is
 * what the sync met the frontends at: the inode index under the PFS root,
 * where a new inode goes in under its parent's lock, and a flushed one lets its
 * own chain go to take its parent's first and looks again whose child it is;
 * and the freemap, under its own chains' locks.  So each thread takes a run of
 * inodes with an index block of their own (hammer2_sync_queue()).  Two PFS of
 * one volume have always synced at once.  All of them are done before the
 * caller goes on to the root and the volume header, so the order on the media
 * is the same: the index is flushed with the root, and leaves out an inode not
 * flushed yet.
 *
 * The PFS root is flushed by the caller with no helper running, since that
 * flush walks the chain the others insert below.  It goes first, because a
 * frontend waits for a directory that is SYNCQ and the root is the one most
 * of them need.
 *
 * A helper that has not started when the caller has emptied the queue is
 * taken back, so none is waited for that a machine short of memory cannot
 * start.  A PFS with more than one element keeps to one thread.
 */
static int
hammer2_sync_queue_all(hammer2_pfs_t *pmp, int roothold, long *nowedp)
{
	struct hammer2_sync_helper *h = NULL;
	hammer2_inode_t *ip = pmp->iroot;
	int dorestart = 0, i, n;

	n = hammer2_sync_tasks(hammer2_sync_user(pmp));
	n = min(n - 1, READ_ONCE(pmp->sideq_count) / HAMMER2_SYNC_SHARE);
	if (n > 0 && ip && ip->cluster.nchains == 1)
		h = kcalloc(n, sizeof(*h), GFP_NOFS | __GFP_NOWARN);
	if (h && roothold == 0) {
		hammer2_spin_ex(&pmp->list_spin);
		i = ip->flags & HAMMER2_INODE_SYNCQ;
		if (i) {
			TAILQ_REMOVE(&pmp->syncq, ip, qentry);
			TAILQ_INSERT_HEAD(&pmp->syncq, ip, qentry);
		}
		hammer2_spin_unex(&pmp->list_spin);
		if (i)
			dorestart |= hammer2_sync_queue(pmp, 0, 1, nowedp);
	}
	for (i = 0; h && i < n; i++) {
		INIT_WORK(&h[i].work, hammer2_sync_helper_fn);
		h[i].pmp = pmp;
		queue_work(system_dfl_wq, &h[i].work);
	}
	if (h)
		dorestart |= hammer2_sync_queue(pmp, 1, INT_MAX, nowedp);
	for (i = 0; h && i < n; i++) {
		cancel_work_sync(&h[i].work);
		dorestart |= h[i].dorestart;
		*nowedp += h[i].nowed;
	}
	if (h)		/* Linux: the disk has them while the index is flushed */
		hammer2_sync_send(hammer2_pfs_first_bdev(pmp), NULL, 0);
	/* The whole queue, or the root where another inode went ahead of it. */
	dorestart |= hammer2_sync_queue(pmp, roothold, INT_MAX, nowedp);
	hammer2_pfs_memory_wakeup(pmp, 0);	/* XXX Linux: upstream's */
	kfree(h);

	return (dorestart);
}

/*
 * Linux: the index blocks above a sync's inodes, flushed by several tasks.
 *
 * The flush of the PFS root went through them in one task, 4.6 of 40 ms of the
 * sync after the removal of 80,000 files.  Two of them side by
 * side have only the block above in common, whose lock each flush takes for
 * its own line in it, as the flushes of two inodes do with their index block.
 * The root's inode is locked and every inode of the sync is in.  The root's
 * flush follows: it finds these done, and does again those with an error, and
 * any for which the list had no room.  A large directory's blocks go the same
 * way, one directory's at a time: several are flushed by a task each.  Every
 * block in memory is looked at for the ones that changed, which a sync of a few
 * inodes does not pay for.
 */
#define HAMMER2_INDEX_MAX	2048	/* blocks in the list */
#define HAMMER2_INDEX_SHARE	8	/* blocks that pay for a task */

struct hammer2_index_flush {
	struct hammer2_index_work {
		struct work_struct		work;
		struct hammer2_index_flush	*w;
	} work[HAMMER2_SYNC_THREADS_MAX - 1];
	atomic_t	next;
	int		n;
	hammer2_chain_t	*chains[HAMMER2_INDEX_MAX];	/* referenced */
};

static void
hammer2_index_flush_run(struct hammer2_index_flush *w)
{
	hammer2_chain_t *chain;
	u64 pbase;
	int i;

	while ((i = atomic_inc_return(&w->next) - 1) < w->n) {
		chain = w->chains[i];
		hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS);
		if (chain->error == 0 && chain->parent)
			hammer2_flush(chain, HAMMER2_FLUSH_TOP |
			    HAMMER2_FLUSH_INODE_STOP | HAMMER2_FLUSH_FSSYNC);
		pbase = chain->bref.data_off & ~HAMMER2_PBUFMASK64;
		if (pbase && (chain->flags & (HAMMER2_CHAIN_DELETED |
		    HAMMER2_CHAIN_MODIFIED)) == 0)
			hammer2_sync_send(chain->hmp, &pbase, 1);
		hammer2_chain_unlock(chain);
	}
}

static void
hammer2_index_flush_fn(struct work_struct *work)
{
	hammer2_index_flush_run(container_of(work, struct hammer2_index_work,
	    work)->w);
}

/* Whether index blocks are what lies below (parent), by the first of it. */
static bool
hammer2_index_above(hammer2_chain_t *parent)
{
	hammer2_chain_t *chain;
	bool above;

	hammer2_spin_sh(&parent->core.spin);
	chain = RB_MIN(hammer2_chain_tree, &parent->core.rbtree);
	above = chain && chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT;
	hammer2_spin_unsh(&parent->core.spin);

	return (above);
}

/* Add the index blocks right below (parent) that have something to flush. */
static int
hammer2_index_flush_below(struct hammer2_index_flush *w,
    hammer2_chain_t *parent, bool leave)
{
	hammer2_chain_t *chain;
	int n = w->n;

	if (!hammer2_index_above(parent))
		return (0);
	hammer2_spin_sh(&parent->core.spin);
	if (parent->core.chain_count <= HAMMER2_INDEX_MAX - n)
		RB_FOREACH(chain, hammer2_chain_tree, &parent->core.rbtree)
			if (chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT &&
			    (chain->flags & HAMMER2_CHAIN_FLUSH_MASK) &&
			    !(leave && (chain->bref.key &
			    HAMMER2_DIRHASH_VISIBLE))) {
				hammer2_chain_ref(chain);
				w->chains[n++] = chain;
			}
	hammer2_spin_unsh(&parent->core.spin);
	swap(n, w->n);

	return (w->n - n);
}

/* (leave) is for the PFS root, see hammer2_sync_root_leave(). */
static void
hammer2_index_flush(hammer2_pfs_t *pmp, hammer2_chain_t *root, bool leave)
{
	struct hammer2_index_flush *w;
	hammer2_chain_t *chain;
	int i, t;

	t = hammer2_sync_tasks(hammer2_sync_user(pmp));
	if (t < 2 || root == NULL || READ_ONCE(pmp->sync_queued) <
	    HAMMER2_SYNC_SHARE * HAMMER2_INDEX_SHARE ||
	    (root->flags & HAMMER2_CHAIN_ONFLUSH) == 0)
		return;
	/* two levels of them, or there are four at the most */
	hammer2_spin_sh(&root->core.spin);
	chain = RB_MIN(hammer2_chain_tree, &root->core.rbtree);
	if (chain)
		hammer2_chain_ref(chain);
	hammer2_spin_unsh(&root->core.spin);
	if (chain == NULL)
		return;
	i = chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT &&
	    hammer2_index_above(chain);
	hammer2_chain_drop(chain);
	if (i == 0 || test_and_set_bit_lock(0, &pmp->index_busy))
		return;
	w = kvmalloc_obj(*w, GFP_NOFS | __GFP_NOWARN);
	if (w == NULL)
		goto done;
	atomic_set(&w->next, 0);
	w->n = 0;
	hammer2_index_flush_below(w, root, leave);
	for (i = 0; i < w->n; ) {	/* down to the lowest */
		chain = w->chains[i];
		if (hammer2_index_flush_below(w, chain, false)) {
			w->chains[i] = w->chains[--w->n];
			hammer2_chain_drop(chain);
		} else {
			i++;
		}
	}
	t = min(t, w->n / HAMMER2_INDEX_SHARE) - 1;
	for (i = 0; i < t; i++) {
		INIT_WORK(&w->work[i].work, hammer2_index_flush_fn);
		w->work[i].w = w;
		queue_work(system_dfl_wq, &w->work[i].work);
	}
#if defined(HAMMER2_LOCKDEBUG)
	if (t > 0)
		++hammer2_index_flushes[root != pmp->iroot->cluster.array[0].chain];
#endif
	if (t > 0)
		hammer2_index_flush_run(w);
	for (i = 0; i < t; i++)
		cancel_work_sync(&w->work[i].work);
	if (t > 0)
		hammer2_sync_send(root->hmp, NULL, 0);
	for (i = 0; i < w->n; i++)
		hammer2_chain_drop(w->chains[i]);
	kvfree(w);
done:
	clear_bit_unlock(0, &pmp->index_busy);
}

/*
 * Linux: the sync loop below drops what the chain sync and flush return,
 * as every tree does, and sync(2) returns zero unconditionally in the
 * kernel of record; syncfs(2) and fsync(2) read the writeback error
 * sequence, which a data write's completion sets and the metadata side
 * never does.  A flush that cannot make room for a PFS root's update on
 * a full volume fails where no user reads, so the error is recorded on
 * the inode's mapping when it has one, on the superblock otherwise, and
 * mapping_set_error() puts it on the superblock in either case.  The
 * superblock's sequence is what syncfs(2) reads and what fsync(2) reads
 * for its commit, since hammer2_vfs_sync_pmp() returns no error of its
 * own; hammer2_vfs_sync_devs() records a device's write error there, the
 * third route.
 *
 * fsync(2) reads a second sequence, pmp->fsync_err, set wherever the
 * superblock's is.  A device's write error names no file, so every
 * descriptor opened before it is told at its next fsync, and that needs
 * a cursor per descriptor.  The superblock's sequence has one, f_sb_err,
 * and it is syncfs(2)'s: an fsync that advanced it marked the error seen,
 * and a descriptor opened afterwards then read nothing from syncfs
 * (xfstests generic/484).  In the kernel of record syncfs(2) alone
 * advances f_sb_err (fs/sync.c).  Takes the core's error code and returns
 * the VFS's negative errno.
 */
int
hammer2_sync_error(hammer2_pfs_t *pmp, hammer2_inode_t *ip, int error)
{
	int err;

	if (error == 0)
		return (0);
	err = hammer2_vfs_errno(hammer2_error_to_errno(error));
	errseq_set(&pmp->fsync_err, err);
	if (ip->vp)
		mapping_set_error(ip->vp->i_mapping, err);
	else if (pmp->mp)
		errseq_set(&pmp->mp->s_wb_err, err);
	return (err);
}

/*
 * Linux: whether a round that a writer asked for leaves the group to the
 * syncer's own.  Its commit would write all that a file has grown by, which
 * a program that writes faster than the disk makes seconds of, and a few
 * inodes do not make the queue long.  The own round slows that writer first.
 * With much metadata in memory nothing is left out: the group may hold it.
 */
static bool
hammer2_sync_leave(hammer2_pfs_t *pmp, hammer2_depend_t *depend)
{
	hammer2_inode_t *ip;

	if (!hammer2_fsync_lately(&pmp->fsync_last) ||
	    READ_ONCE(pmp->sync_own) || depend->count > HAMMER2_SYNC_TAKE ||
	    percpu_counter_read_positive(&pmp->inmem_dirty_chains) >
	    hammer2_limit_dirty_chains / 2)
		return (false);
	TAILQ_FOREACH(ip, &depend->sideq, qentry)
		if (hammer2_sync_far(ip))
			return (true);
	return (false);
}

/*
 * Linux: mark for the next sync the group (ip) is in, or without one the
 * oldest groups until they hold (max) inodes, and return how many they hold.
 * With both the group is marked if it holds no more than (max).
 * A group is what upstream's hammer2_inode_depend() and hammer2_inode_lock4()
 * put together because the media must show all of it or none: a new inode
 * with its directory, a rename's two directories with what it moved.  An
 * inode that is not queued has nothing to write, or is being written by a
 * sync that the caller's commit waits for.
 */
long
hammer2_sync_mark(hammer2_pfs_t *pmp, hammer2_inode_t *ip, long max)
{
	hammer2_depend_t *depend, *next;
	long n = 0;

	hammer2_spin_ex(&pmp->list_spin);
	if (ip) {
		hammer2_inode_settle_locked(ip);
		if (ip->flags & HAMMER2_INODE_SIDEQ) {
			n = ip->depend->count;
			if (max == 0 || n <= max)
				hammer2_depend_mark_locked(pmp, ip->depend);
		}
	} else {
		hammer2_soloq_settle_locked(pmp);
		TAILQ_FOREACH_SAFE(depend, &pmp->depq, entry, next) {
			if (n >= max)
				break;
			if (hammer2_sync_leave(pmp, depend))
				continue;
			hammer2_depend_mark_locked(pmp, depend);
			n += depend->count;
		}
	}
	hammer2_spin_unex(&pmp->list_spin);
	return (n);
}

static inline void
hammer2_inode_syncq_locked(hammer2_inode_t *ip)
{
	KKASSERT(ip->flags & HAMMER2_INODE_SIDEQ);
	atomic_set_int(&ip->flags, HAMMER2_INODE_SYNCQ);
	atomic_clear_int(&ip->flags, HAMMER2_INODE_SIDEQ);
	ip->depend = NULL;
}

/*
 * Linux: what upstream's hammer2_vfs_sync_pmp() does to each inode of a group
 * ahead of TAILQ_CONCAT() to the SYNCQ.  An inode's links come from memory, so
 * the walk goes at the pace of one read after the other, with list_spin held:
 * 12 ms for 120,000 inodes.  From both ends at once there are two in flight.
 */
static void
hammer2_depend_syncq_locked(hammer2_depend_t *depend)
{
	hammer2_inode_t *ip = TAILQ_FIRST(&depend->sideq);
	hammer2_inode_t *last = container_of(depend->sideq.tqh_last,
	    hammer2_inode_t, qentry.tqe_next);

	while (ip) {
		hammer2_inode_syncq_locked(ip);
		if (ip == last)
			break;
		hammer2_inode_syncq_locked(last);
		ip = TAILQ_NEXT(ip, qentry);
		if (ip == last)
			break;
		last = container_of(last->qentry.tqe_prev, hammer2_inode_t,
		    qentry.tqe_next);
	}
}

/*
 * Linux: whether a commit of this PFS is always of all of it.  A cluster's
 * passes and a lease holder's tickets are about the tree and not a file.
 * Two states leave a group that is not whole by itself.  An inode the last
 * sync found no room for is queued again alone, whatever it was changed
 * with.  A device that is or was in emergency mode has blocks modified in
 * place, which their parents on the media do not match until every inode
 * is flushed.
 */
int
hammer2_sync_whole(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp = hammer2_pfs_bdev(pmp, 0);

	return (pmp->iroot == NULL || pmp->iroot->cluster.nchains != 1 ||
	    READ_ONCE(pmp->lease_holder) != 0 ||
	    READ_ONCE(pmp->sync_owed) != 0 || hmp == NULL ||
	    (hmp->hflags & (HMNT2_EMERG | HMNT2_EMERGED)) != 0);
}

/*
 * Linux: whether the changed names of the PFS root stay out of this commit,
 * with the inodes of the root's group, as another directory's do.  They hang
 * in the same tree as the index of every inode, which each commit writes, so
 * a save anywhere took the root's group with it: 1,200 new files for one
 * line of a log.  The key ranges of names and index part right below the
 * root, and the flush leaves the names' side alone.  The root's own table is
 * what goes to the media, so a name taken out of that one, or put into it by
 * a flush that is not a sync's, has to go with its group (root_names).
 * (ip) is the root, locked, with a change no sync has taken (SIDEQ).
 */
static bool
hammer2_sync_root_leave(hammer2_pfs_t *pmp)
{
	return (HAMMER2_ROOTSYNC_MODE == 1 &&
	    READ_ONCE(pmp->root_names) == 0 && !hammer2_sync_whole(pmp));
}

/*
 * Sync a PFS.  Upstream's hammer2_vfs_sync_pmp() as the FreeBSD port
 * carries it, with the vnode calls translated and nothing else moved:
 *
 * XXX Linux: vget(vp, LK_EXCLUSIVE|LK_NOWAIT) becomes igrab(), a reference
 * and no lock.  The vnode lock it took is i_rwsem here, and the write
 * path will hold i_rwsem above ip->lock, so taking it below ip->lock in
 * this walk would be the inversion every later path avoids.  What the
 * lock bought upstream, keeping the frontend off the inode while it is
 * flushed, ip->lock buys here, since every frontend path takes it.
 * XXX Linux: vn_fsync_buf() becomes filemap_write_and_wait() on the
 * inode's mapping, which is what the VFS's own sync has already done for
 * every inode by the time ->sync_fs is called; it is kept because the
 * unmount path and the write path call this directly.
 * XXX Linux: wakeup(&ip->flags) is the syncq condition variable, as in
 * hammer2_inode.c.
 * XXX Linux: with MNT_MARKED it starts as a restart does and takes the groups
 * marked PASS2 alone.  The inodes it leaves are in the state a frontend's
 * change during any sync leaves an inode in: on the sideq, with their chains
 * unflushed and their old brefs in the index, whether or not the index moved
 * them (hammer2_chain_delete_obref()).  The PFS root is flushed as ever, with
 * its group where it has one.
 */
int
hammer2_vfs_sync_pmp(hammer2_pfs_t *pmp, int waitfor)
{
	hammer2_inode_t *ip;
	hammer2_depend_t *depend, *depend_next;
	long nowed = 0;	/* Linux */
	int i, error, dorestart;	/* Linux: i */
	hammer2_dev_t *hmp;	/* Linux */
	int roothold = 0, rootfree = 0;	/* XXX */
	u_int failed, written;	/* Linux */
	bool leave = false;	/* Linux */
#if defined(HAMMER2_LOCKDEBUG)
	unsigned long restarts = 0, rootrestarts = 0;
	ktime_t holdstart = 0;
	int held = 0;
#endif

	/*
	 * Move all inodes on sideq to syncq.  This will clear sideq.
	 * This should represent all flushable inodes.  These inodes
	 * will already have refs due to being on syncq or sideq.  We
	 * must do this all at once with the spinlock held to ensure that
	 * all inode dependencies are part of the same flush.
	 *
	 * We should be able to do this asynchronously from frontend
	 * operations because we will be locking the inodes later on
	 * to actually flush them, and that will partition any frontend
	 * op using the same inode.  Either it has already locked the
	 * inode and we will block, or it has not yet locked the inode
	 * and it will block until we are finished flushing that inode.
	 *
	 * When restarting, only move the inodes flagged as PASS2 from
	 * SIDEQ to SYNCQ.  PASS2 propagation by inode_lock4() and
	 * inode_depend() are atomic with the spin-lock.
	 */
	/*
	 * XXX Linux: no chain should be held here.  One is, on a volume
	 * that has filled, and it is the other half of the lock cycle
	 * doc/README.status.md records.  Compiled away without
	 * HAMMER2_LOCKDEBUG.
	 */
	(void)hammer2_dbg_held_chains("sync_pmp entry");
	down_write(&pmp->save_gate);	/* Linux: hammer2_savelog.c */
	hmp = hammer2_pfs_first_bdev(pmp);
	failed = hmp ? READ_ONCE(hmp->volflush_errors) : 0;
	written = hmp ? READ_ONCE(hmp->volhdrs_written) : 0;
	hammer2_trans_init(pmp, HAMMER2_TRANS_ISFLUSH);
	debug_hprintf("FILESYSTEM SYNC BOUNDARY\n");
	/* XXX Linux: was 0.  Asked here, where no other sync runs. */
	dorestart = waitfor == MNT_MARKED && !hammer2_sync_whole(pmp);
	WRITE_ONCE(pmp->sync_queued, 0);	/* Linux */
	/* Linux: an unmount does not queue the inode again, so it keeps this */
	if (pmp->mp == NULL || (pmp->mp->s_flags & SB_ACTIVE))
		WRITE_ONCE(pmp->sync_short, 0);

	/*
	 * Move inodes from depq to syncq, releasing the related
	 * depend structures.
	 */
restart:
	debug_hprintf("FILESYSTEM SYNC RESTART (%d)\n", dorestart);
	hammer2_trans_setflags(pmp, 0);
	hammer2_trans_clearflags(pmp, HAMMER2_TRANS_RESCAN);

	/*
	 * Move inodes from depq to syncq.  When restarting, only depq's
	 * marked pass2 are moved.
	 */
	hammer2_spin_ex(&pmp->list_spin);
	hammer2_soloq_settle_locked(pmp);	/* Linux */
	depend_next = TAILQ_FIRST(&pmp->depq);

	while ((depend = depend_next) != NULL) {
		depend_next = TAILQ_NEXT(depend, entry);
		if (dorestart && depend->pass2 == 0) {
			/* XXX Linux: was continue, hammer2_depend_mark_locked() */
#if defined(HAMMER2_LOCKDEBUG)
			for (; depend; depend = TAILQ_NEXT(depend, entry))
				WARN_ONCE(depend->pass2, "hammer2: a marked group stands behind an unmarked one\n");
#endif
			break;
		}
		hammer2_depend_syncq_locked(depend);	/* Linux */

		/* NOTE: pmp->sideq_count includes both sideq and syncq */
		TAILQ_CONCAT(&pmp->syncq, &depend->sideq, qentry);

		depend->count = 0;
		depend->pass2 = 0;
		TAILQ_REMOVE(&pmp->depq, depend, entry);
	}

	hammer2_spin_unex(&pmp->list_spin);
	hammer2_trans_clearflags(pmp, HAMMER2_TRANS_WAITING);
	hammer2_pfs_memory_wakeup(pmp, 0);	/* XXX Linux: upstream's */
	dorestart = 0;

	/*
	 * Now run through all inodes on syncq.
	 * Flush transactions only interlock with other flush transactions.
	 * Any conflicting frontend operations will block on the inode, but
	 * may hold a vnode lock while doing so.
	 */
	WRITE_ONCE(pmp->sync_queued,	/* Linux: a restart's are fewer */
	    max(pmp->sync_queued, READ_ONCE(pmp->sideq_count)));
	dorestart |= hammer2_sync_queue_all(pmp, roothold, &nowed);	/* XXX Linux */

	if (dorestart || (pmp->trans.flags & HAMMER2_TRANS_RESCAN)) {
		/*
		 * bit 2 is set if something above thinks we might be
		 * looping too hard, try to unclog the frontend
		 * dependency and wait a bit before restarting.
		 *
		 * NOTE: The frontend could be stuck in h2memw, though
		 *	 it isn't supposed to be holding vnode locks
		 *	 in that case.
		 */
		if (dorestart & 2)
			tsleep(&dorestart, 0, "h2syndel", 2);
		debug_hprintf("FILESYSTEM SYNC STAGE 1 RESTART\n");
		dorestart = 1;
#if defined(HAMMER2_LOCKDEBUG)
		++restarts;
#endif
		goto restart;
	}
	debug_hprintf("FILESYSTEM SYNC STAGE 2 BEGIN\n");

	/*
	 * XXX Linux: a file with a record could not be flushed.  A new root
	 * would end the record, so nothing is committed without that file.
	 */
	if (atomic_read(&pmp->save_files)) {
		WRITE_ONCE(pmp->sync_short, 1);
		errseq_set(&pmp->fsync_err, -EIO);
		if (pmp->mp)
			errseq_set(&pmp->mp->s_wb_err, -EIO);
	}

	/*
	 * We have to flush the PFS root last, even if it does not appear to
	 * be dirty, because all the inodes in the PFS are indexed under it.
	 * The normal flushing of iroot above would only occur if directory
	 * entries under the root were changed.
	 *
	 * Specifying VOLHDR will cause an additionl flush of hmp->spmp
	 * for the media making up the cluster.
	 */
	if ((ip = pmp->iroot) != NULL) {
#if defined(HAMMER2_LOCKDEBUG)
		if (!held && !roothold) {
			held = 1;
			hammer2_debug_hold(READ_ONCE(hammer2_rootsync_hold_ms),
			    "rootsync");
		}
#endif
		hammer2_inode_ref(ip);
		hammer2_mtx_ex(&ip->lock);

		/*
		 * XXX The root's directory entries live in the chain this
		 * flush writes, and a frontend op edits them under the
		 * root's lock at any time, putting the root and the inodes
		 * it paired with on a new, non-PASS2 dependency once stage 1
		 * has processed the root.  Flushed now, the root would carry
		 * a new entry whose inode is still CREATING, or a link or
		 * rename whose other inodes wait for the next sync, and the
		 * volume header written below points at it, as does the
		 * snapshot that copies pfs_iroot_blocksets.  Every such edit
		 * leaves the root SIDEQ before it unlocks the root, so with
		 * the lock held, SIDEQ means one happened.  Mark its group
		 * PASS2 and restart stage 1, which flushes the group, up to
		 * HAMMER2_ROOTSYNC_FREE times in one sync: the root stays
		 * open to frontends meanwhile, and a sync that meets a root
		 * edit each time could otherwise restart without end.  The
		 * next time, move its group to the SYNCQ here, as stage 1's
		 * capture would, and restart stage 1, which flushes the group
		 * and passes over the root, so the root stays SYNCQ until
		 * this flush.  The move is made before the root's lock is let
		 * go: a frontend waiting on that lock gets it next, and must
		 * find the root SYNCQ and wait, or it edits the root after
		 * its group has gone to the SYNCQ and leaves the inodes it
		 * paired with for the next sync.  Every frontend lock of the
		 * root waits while it is SYNCQ, and a SYNCQ inode cannot go
		 * SIDEQ, so the check fires at most HAMMER2_ROOTSYNC_FREE + 1
		 * times per sync.
		 */
		hammer2_spin_ex(&pmp->list_spin);
		hammer2_inode_settle_locked(ip);	/* Linux */
		if (ip->flags & HAMMER2_INODE_SYNCQ) {
			/* The hold ends; only the move below puts it here. */
			TAILQ_REMOVE(&pmp->syncq, ip, qentry);
			--pmp->sideq_count;
			atomic_clear_int(&ip->flags, HAMMER2_INODE_SYNCQ);
			hammer2_spin_unex(&pmp->list_spin);
			hammer2_inode_drop(ip);		/* the syncq's ref */
		} else if ((ip->flags & HAMMER2_INODE_SIDEQ) &&
		    hammer2_sync_root_leave(pmp)) {		/* Linux */
			leave = true;
			hammer2_spin_unex(&pmp->list_spin);
#if defined(HAMMER2_LOCKDEBUG)
			++hammer2_root_left;
#endif
		} else if ((ip->flags & HAMMER2_INODE_SIDEQ) &&
		    HAMMER2_ROOTSYNC_MODE != 0) {
			depend = ip->depend;
			if (rootfree++ >= HAMMER2_ROOTSYNC_FREE) {
				hammer2_depend_syncq_locked(depend);	/* Linux */
				TAILQ_CONCAT(&pmp->syncq, &depend->sideq, qentry);
				depend->count = 0;
				depend->pass2 = 0;
				TAILQ_REMOVE(&pmp->depq, depend, entry);
				roothold = 1;
			} else {
				hammer2_depend_mark_locked(pmp, depend);
			}
			hammer2_spin_unex(&pmp->list_spin);
			hammer2_mtx_unlock(&ip->lock);
			hammer2_inode_drop(ip);
#if defined(HAMMER2_LOCKDEBUG)
			++restarts;
			++rootrestarts;
			if (roothold)
				holdstart = ktime_get();
#endif
			debug_hprintf("FILESYSTEM SYNC ROOT RESTART\n");
			dorestart = 1;
			goto restart;
		} else {
			hammer2_spin_unex(&pmp->list_spin);
		}
		if (!leave)	/* Linux */
			hammer2_sync_error(pmp, ip,
			    hammer2_inode_chain_sync(ip));	/* Linux */
		if (ip->cluster.nchains == 1 && !READ_ONCE(pmp->sync_short))
			hammer2_index_flush(pmp, ip->cluster.array[0].chain,
			    leave);
		/*
		 * XXX Linux: on one local element the volume step runs with
		 * the root unlocked.  It waits for the device, and every
		 * create, lookup and listing in the root waited with it.  The
		 * flush above it has put the root into its parent's block
		 * table, and the volume step stops at the root of a mounted
		 * PFS (hammer2_flush_core()), so what a frontend changes from
		 * here is left for the next sync, as a change to any other
		 * PFS of the device is.
		 */
		if (READ_ONCE(pmp->sync_short)) {
			/*
			 * XXX Linux: an inode found no room.  Upstream commits
			 * the rest, and one change's halves are in different
			 * inodes: with the old directory of a rename written
			 * and the new one left out, a power cut took 40 of 40
			 * moved files.  The next sync has the inode again.
			 */
			hammer2_mtx_unlock(&ip->lock);
			for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
				hmp = hammer2_pfs_bdev(pmp, i);
				if (hmp)
					atomic_add_int(&hmp->volflush_errors, 1);
			}
		} else if (hammer2_sync_whole(pmp)) {
			hammer2_sync_error(pmp, ip,
			    hammer2_inode_chain_flush(ip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC |
			    HAMMER2_XOP_VOLHDR));	/* Linux */
			hammer2_mtx_unlock(&ip->lock);
		} else {
			hammer2_sync_error(pmp, ip,
			    hammer2_inode_chain_flush(ip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC |
			    (leave ? HAMMER2_XOP_NAMES_STOP : 0)));
			if (!leave)	/* Linux: the table is as its group's sync left it */
				WRITE_ONCE(pmp->root_names, 0);
			hammer2_mtx_unlock(&ip->lock);
			hammer2_sync_error(pmp, ip,
			    hammer2_inode_chain_flush(ip, HAMMER2_XOP_VOLHDR));
		}
		hammer2_inode_drop(ip);
	}
	debug_hprintf("FILESYSTEM SYNC STAGE 2 DONE\n");
#if defined(HAMMER2_LOCKDEBUG)
	{
		unsigned long ns = roothold ?
		    (unsigned long)ktime_to_ns(ktime_sub(ktime_get(),
		    holdstart)) : 0;

		spin_lock(&hammer2_rootsync_spin);
		++hammer2_rootsync_syncs;
		hammer2_rootsync_restarts += restarts;
		hammer2_rootsync_root_restarts += rootrestarts;
		if (rootrestarts > hammer2_rootsync_root_max)
			hammer2_rootsync_root_max = rootrestarts;
		hammer2_rootsync_hold_ns += ns;
		if (ns > hammer2_rootsync_hold_max_ns)
			hammer2_rootsync_hold_max_ns = ns;
		spin_unlock(&hammer2_rootsync_spin);
	}
#endif

	hammer2_bioq_sync(pmp);
	WRITE_ONCE(pmp->sync_owed, nowed);	/* Linux */

	error = 0; /* XXX */
	hammer2_trans_done(pmp, HAMMER2_TRANS_ISFLUSH);
	hammer2_savelog_commit(pmp, failed, written);	/* Linux */
	up_write(&pmp->save_gate);

	return (error);
}

/*
 * Linux: what vfsync() does for upstream's fsync and VOP_FSYNC on the
 * device vnode does for its flush: write the devices' dirty buffers
 * through and wait, and say whether a device refused.  The buffers are
 * the block device's own page cache here, so a write that fails is
 * recorded by the block layer on that mapping and on nothing fsync(2)
 * or syncfs(2) reads; the core prints the error its flush meets and
 * drops it, as every tree does.  Each device keeps a cursor on that
 * mapping's error sequence, sampled when it is opened, so a new error
 * is reported once, here, and the superblock keeps it for syncfs(2);
 * fsync adds it to the file's own mapping.  Measured by xfstests
 * generic/441 and generic/484: before this both read success over a
 * device returning EIO, since fsync returned before the device was
 * written and the test had restored it by the time it was.  Returns
 * the VFS's negative errno.  A device that failed a write is in error,
 * and so is every PFS with an element on it (hammer2_pfs_in_error()),
 * which then refuses writes as it does after hpanic.
 *
 * The writeback takes every dirty block of the device, where vfsync()
 * wrote the vnode's own buffers.  That cost fsync nothing it would not
 * pay anyway once fsync committed the PFS: the volume flush writes every
 * dirty block of the device back before it writes the header, so a range
 * per inode would leave nothing out.
 */
/*
 * Linux: take up what the device's writeback has recorded since it was last
 * asked, or (err), the error of a writeback the caller made.
 */
static int
hammer2_devvp_error(hammer2_dev_t *hmp, hammer2_devvp_t *e, int err)
{
	int seq;

	seq = errseq_check_and_advance(&e->bdev_file->f_mapping->wb_err,
	    &e->wb_err);
	if (err == 0)
		err = seq;
	if (err) {
		pr_err(KBUILD_MODNAME ": %s: a write failed (%d), nothing more is committed to this volume\n",
		    e->path, err);
		WRITE_ONCE(hmp->wrerror, 1);
		hammer2_lease_dev_error(hmp);
	}
	return (err);
}

/*
 * Linux: wait for what hammer2_dev_write_start() sent and say whether a write
 * to the device has failed, in this writeback or in the flusher's since the
 * last one.  What was made dirty since the start belongs to the next commit.
 * The mapping's error sequence is read on the device's own cursor beside
 * the writeback's return, because that return is the mapping's AS_EIO
 * bit and whoever reads the bit first clears it, an fsync(2) of the
 * device node among them.
 *
 * A failed write puts the device in error.  The buffer cache does not
 * write a buffer again once its write has failed: bh_end_async_write()
 * leaves it clean and not up to date, where DragonFly's requeues a
 * B_ERROR buffer until it is written (flushbufqueues(), vfs_bio.c).  So
 * the blocks of a flush whose writeback failed are lost, and the next
 * flush, finding its chains clean and the device writing again, would
 * commit a volume header that names them.  Measured: a volume given one
 * failed writeback and then a sync did not mount again, its super-root
 * failing its check code.  With the device in error no header is written
 * (hammer2_xop_inode_flush()) and the media stays at its last commit;
 * btrfs leaves its superblock unwritten for the same reason
 * (btrfs_commit_transaction()).  Returns the VFS's negative errno.
 *
 * DEFER(a failed data write is told from a failed metadata write): only
 * the second needs the volume stopped.
 */
int
hammer2_devvp_sync(hammer2_dev_t *hmp, hammer2_devvp_t *e)
{
	if (hammer2_dev_in_error(hmp))
		return (-EIO);
	return (hammer2_devvp_error(hmp, e,
	    hammer2_dev_write_wait(e->bdev_file)));
}

/*
 * Linux: a cache flush of the volume step failed, before the volume
 * header ("before") or after it ("after"), so the device goes in error
 * as for a failed write.  The flush before orders everything the header
 * names, so the caller writes no header over its failure; the flush
 * after is what makes the header durable.  Either error reaches only the
 * sync that issued it: a request of the module's own sets no error on
 * the mapping, so another PFS of the device, whose change that header
 * carried, would read nothing.  A failed header write needs no call
 * here, since it is in the mapping's sequence, which the next
 * hammer2_devvp_sync() on the device reads and marks by.  The mark is
 * read by every later sync on the device and by hammer2_pfs_in_error().
 * XFS shuts down rather than write its log over a data-device flush that
 * failed (xlog_write_iclog()).  error is the core's positive errno.
 */
void
hammer2_dev_flush_failed(hammer2_dev_t *hmp, const char *when, int error)
{
	pr_err(KBUILD_MODNAME ": %pg: the cache flush %s the volume header failed (%d), nothing more is committed to this volume\n",
	    file_bdev(hmp->bdev_file), when, -error);
	WRITE_ONCE(hmp->wrerror, 1);
	hammer2_lease_dev_error(hmp);
}

/*
 * Linux: a change could not be put into the tree because a block it goes
 * into is unreadable or fails its check (error, the core's code).  Upstream
 * leaves that inode out and commits the rest, and one operation's halves are
 * different inodes': files moved into a directory whose own flush failed
 * were gone from the old one and never came to the new.  So the device goes
 * in error, no header follows, and the media stays at its last commit, as
 * after a failed write; XFS and btrfs stop a volume there too.  A full
 * volume is not this case: its flush is tried again.  Nor is a slave,
 * which holds nothing its master does not: its pass ends unverified and
 * runs again, and the disk's other PFSs go on.
 */
void
hammer2_dev_unread(hammer2_chain_t *chain, int error)
{
	hammer2_dev_t *hmp = chain->hmp;
	hammer2_pfs_t *pmp = chain->pmp;
	bool slave = false;
	int i;

	if ((error & (HAMMER2_ERROR_EIO | HAMMER2_ERROR_CHECK)) == 0 ||
	    hammer2_dev_in_error(hmp))
		return;
	for (i = 0; pmp && i < HAMMER2_MAXCLUSTER; ++i) {
		if (pmp->pfs_hmps[i] != hmp)
			continue;
		slave = pmp->pfs_types[i] == HAMMER2_PFSTYPE_SLAVE;
		if (!slave)	/* or a master of the same disk */
			break;
	}
	if (slave)
		return;
	pr_err(KBUILD_MODNAME ": %pg: a block that a change goes into cannot be read (error %08x), nothing more is committed to this volume\n",
	    file_bdev(hmp->bdev_file), error);
	WRITE_ONCE(hmp->wrerror, 1);
	hammer2_lease_dev_error(hmp);
}

/*
 * Linux: sync a PFS and say whether one device of it committed, EIO when
 * it did not.  hammer2_vfs_sync_pmp() returns 0 whatever happened.  A
 * header or block write that failed is in the device mapping's error
 * sequence, sampled before the sync, and a failed cache flush or earlier
 * write marks the device (hammer2_dev_in_error()).  A flush of its chains
 * that failed skips the header and marks neither, so the volume step
 * counts its own failures (volflush_errors, hammer2_xop_inode_flush()),
 * and a count that moved across the sync fails the commit as well; a
 * failure of another PFS's sync on the device inside the window fails it
 * too, which refuses a vote or a snapshot and never promises one.  Not the
 * PFS's sequence, which also carries the cluster's errors: with an element
 * detached the inode flush collects ENOTCONN while this header is written,
 * and a committed term read as failed refused a vote.  The caller keeps
 * hmp.
 */
int
hammer2_vfs_sync_dev(hammer2_pfs_t *pmp, hammer2_dev_t *hmp)
{
	struct address_space *mapping = hmp->bdev_file->f_mapping;
	errseq_t since = errseq_sample(&mapping->wb_err);
	u_int failed = READ_ONCE(hmp->volflush_errors);

	hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
	if (errseq_check(&mapping->wb_err, since) || hammer2_dev_in_error(hmp) ||
	    READ_ONCE(hmp->volflush_errors) != failed)
		return (EIO);
	return (0);
}

int
hammer2_vfs_sync_devs(hammer2_pfs_t *pmp)
{
	hammer2_dev_t *hmp;
	hammer2_devvp_t *e;
	int i, err, error = 0;

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);
		if (hmp == NULL)
			continue;
		TAILQ_FOREACH(e, &hmp->devvp_list, entry) {
			if (e->bdev_file == NULL)
				continue;
			/*
			 * The commit wrote the device before its header, so
			 * what is dirty now is a later operation's, and
			 * fsync(2) waits for none of it.
			 */
			err = hammer2_dev_in_error(hmp) ? -EIO :
			    hammer2_devvp_error(hmp, e, 0);
			if (err)
				error = err;
		}
	}
	if (error) {
		errseq_set(&pmp->fsync_err, error);
		if (pmp->mp)
			errseq_set(&pmp->mp->s_wb_err, error);
	}
	return (error);
}

/*
 * Linux: the body ->sync_fs ran before it waited on a lease.  The VFS
 * calls ->sync_fs after writing back every inode, so the syncq walk above
 * is what remains: the chains, the PFS root and the volume header, in that
 * order, and then the devices beneath them.  It is the commit
 * fsync(2) shares (hammer2_fsync_commit()), whose ticket, taken here after
 * sync_inodes_sb() wrote every inode back, it returns through *ticketp
 * when that is not NULL.  It takes no hammer2_mntlk: ->sync_fs runs under
 * s_umount, a remount holds s_umount while it takes hammer2_mntlk, and a
 * wait after a body that took it would close that cycle for the bound.
 */
static int
hammer2_sync_fs_body(struct super_block *sb, uint64_t *ticketp)
{
	hammer2_dev_t *hmp;
	int i, error = 0;

#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * 2 fires on the second sync after it is set, the syncer's
	 * counted too.  What the first wrote is on the media.
	 */
	if (hammer2_debug_hpanic == 2 && ++hammer2_debug_syncs == 2)
		hpanic("debug_hpanic is 2, so this second sync stops here");
#endif
	/* a file grew far beside the caller's passes or since */
	if (xchg(&MPTOPMP(sb)->sync_far, 0))
		sync_inodes_sb(sb);
	/* A device in error writes nothing more, and says so here. */
	if (!hammer2_pfs_in_error(MPTOPMP(sb)))
		error = hammer2_fsync_commit(MPTOPMP(sb), HAMMER2_COMMIT_ALL,
		    ticketp);
	if (hammer2_pfs_in_error(MPTOPMP(sb))) {
		/* Each device in error; hammer2_io_discard() asks which. */
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			hmp = hammer2_pfs_bdev(MPTOPMP(sb), i);
			if (hmp)
				hammer2_io_discard(hmp);
		}
		errseq_set(&sb->s_wb_err, -EIO);
		sb->s_flags |= SB_RDONLY;
		return (-EIO);
	}
	return (error);
}

/*
 * Linux: ->sync_fs.  A lease holder's syncfs(2) and sync(2) wait, after
 * the commit, until a replica holds it, as its fsync(2) does
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 6), with the same bound and
 * errnos.  Two callers with wait set do not: the unmount, whose
 * superblock has no active reference left and which discards the error,
 * and the freeze, which asks for a still local image and whose
 * acknowledgment would need the replica's snapshot to write this volume.
 * They are told apart by the state the VFS sets, not by the caller.  A
 * waiting caller holds s_umount shared, so an unmount, freeze or remount
 * queued behind it waits up to the bound.
 */
static int
hammer2_sync_fs(struct super_block *sb, int wait)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	uint64_t ticket = 0;
	int error = 0;

	if (!wait && !READ_ONCE(pmp->sync_first))	/* sync(2) has no such pass */
		atomic_inc(&pmp->sync_gen);
	atomic_inc(&pmp->sync_user);	/* hammer2_sync_pace() */
	hammer2_sync_writers_end(pmp);
	/*
	 * The kernel calls twice, to start and then to wait, and a commit
	 * here is one act that waits.  Two were made of each sync(2).  The
	 * first has what is still much written with the writers slowed, or
	 * the kernel's next pass over the data has them run ahead once more.
	 */
	if (!wait) {
		if (xchg(&pmp->sync_far, 0) || hammer2_bdi_dirty_bytes(sb->s_bdi,
		    false, NULL) > HAMMER2_SYNC_GROWN)
			sync_inodes_sb(sb);
		/* the kernel's next step: its failure means no second call */
		error = sync_blockdev_nowait(sb->s_bdev);
		if (error)
			WRITE_ONCE(pmp->sync_first, 0);
	} else {
		error = hammer2_sync_fs_body(sb, &ticket);
		WRITE_ONCE(pmp->sync_first, 0);
	}
	atomic_dec(&pmp->sync_user);
	if (!wait)
		return (error);
	/* Linux: a lease holder past its bound answers EIO, never 0 */
	if (hammer2_lease_down(MPTOPMP(sb)))
		return (-EIO);
	if (error == 0 && ticket && atomic_read(&sb->s_active) &&
	    READ_ONCE(sb->s_writers.frozen) == SB_UNFROZEN)
		error = hammer2_lease_ack_wait(MPTOPMP(sb), ticket);
	return (error);
}

/*
 * Linux: sync_filesystem() (fs/sync.c) for the port's own callers,
 * calling the body above where it waits in ->sync_fs, and not where it
 * only starts one, as hammer2_sync_fs() does nothing there: the syncer,
 * hammer2_sync() and the read-write to read-only remount must not wait on
 * a peer, and through ->sync_fs they would.  It never calls
 * sync_filesystem() or ->sync_fs, which would bring the wait back.
 */
static int
hammer2_sync_filesystem(struct super_block *sb)
{
	int error;

	WARN_ON(!rwsem_is_locked(&sb->s_umount));
	if (sb_rdonly(sb))
		return (0);
	hammer2_sync_push(sb, LONG_MAX, WB_REASON_SYNC);
	hammer2_sync_hold(sb);
	error = hammer2_sync_fs_body(sb, NULL);
	atomic_dec(&MPTOPMP(sb)->sync_ahead);
	if (error)
		return (error);
	return (sync_blockdev(sb->s_bdev));
}

/*
 * Linux: the whole-filesystem sync the ioctls ask for before a snapshot
 * and after an inode change.  FreeBSD's hammer2_sync() runs the PFS
 * sync alone because its vnode walk flushes the buffers itself; here the
 * dirty folios live in the page cache, so the kernel's own sync is what
 * writes them back before ->sync_fs above walks the chains.  It wants
 * s_umount held by the caller, as the sync(2) path holds it.
 */
int
hammer2_sync(struct super_block *sb, int waitfor __maybe_unused)
{
	int error;

	down_read(&sb->s_umount);
	error = hammer2_sync_filesystem(sb);
	up_read(&sb->s_umount);

	return (-error);
}

static void
hammer2_unmount(struct super_block *sb)
{
	hammer2_pfs_t *pmp = MPTOPMP(sb);
	hammer2_dev_t *hmp = NULL;	/* Linux */
	int i;	/* Linux */

	/* Still NULL during mount before hammer2_mount_helper() called. */
	if (pmp == NULL)
		return;

	hammer2_lk_ex(&hammer2_mntlk);

	/*
	 * If mount initialization proceeded far enough we must sync the
	 * underlying mount points.  Three syncs are required to fully
	 * flush the filesystem (freemap updates lag by one flush, and one
	 * extra for safety).
	 *
	 * hammer2_vfs_sync_pmp() is upstream's sync, carried above, which
	 * says 0 always.
	 */
	if (pmp->iroot) {
		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		hammer2_pfs_ahead_return(pmp);	/* Linux */
		for (i = 0; i < HAMMER2_MAXCLUSTER && hmp == NULL; ++i)
			hmp = hammer2_pfs_bdev(pmp, i);
		/* XXX Linux: umount(2) has no error to give, so the log has it */
		if (hmp == NULL)
			hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		else if (hammer2_vfs_sync_dev(pmp, hmp) &&
		    !hammer2_dev_in_error(hmp))
			pr_err("hammer2: %s: no room for the last changes, some of them may be gone\n",
			    sb->s_id);
		/*
		 * XXX Linux: a page of a file with a record was lost, and the
		 * record is all there is of it (hammer2_save_paid()).  The
		 * teardown below commits once more, and so does any other PFS
		 * of the device, which takes an unmounted one's changes along
		 * (hammer2_flush_core()).  Either ends the record, so the
		 * device takes nothing from here on, as after a failed write.
		 */
		if (hmp && READ_ONCE(pmp->save_lost) &&
		    atomic_read(&pmp->save_files) &&
		    !hammer2_dev_in_error(hmp)) {
			pr_err("hammer2: %s: saves in the log could not be put into their files, nothing more is committed to this volume until it is mounted anew\n",
			    sb->s_id);
			WRITE_ONCE(hmp->wrerror, 1);
		}
	} else {
		debug_hprintf("no root inode"); /* failed before allocation */
	}

	hammer2_unmount_helper(sb, pmp, NULL);
	/* Linux: a mount waiting on this PFS in hammer2_get_tree() */
	store_release_wake_up(&hammer2_unmount_gen, hammer2_unmount_gen + 1);

	/*
	 * Linux: the counts are read with the lock still held, so that no
	 * mount adds to one between the list's test and the read, and after
	 * the module's queue has run: a connection device releases its DIOs
	 * from there (hammer2_remote_dev_free()), queued as late as this
	 * unmount's own drop of the last proxy.  Nothing on that queue takes
	 * the lock.
	 */
	if (TAILQ_EMPTY(&hammer2_mntlist)) {
		flush_workqueue(hammer2_ra_wq);
		hammer2_assert_clean();
	}
	hammer2_lk_unlock(&hammer2_mntlk);
}


/*
 * kill_anon_super() runs first and the private teardown after, which is
 * the order btrfs_kill_super() uses at v7.2: the generic call drops
 * every inode and the root dentry, and those hold the references the
 * teardown is about to free.  It is also what makes upstream's vflush()
 * unnecessary here; see hammer2_unmount().
 */
static void
hammer2_kill_sb(struct super_block *sb)
{
	/* a sync(2) that found the volume gone has left them to this */
	if (MPTOPMP(sb))
		hammer2_sync_writers_end(MPTOPMP(sb));
	kill_anon_super(sb);
	hammer2_unmount(sb);

	/*
	 * XXX Linux: hammer2_assert_clean() reads these same counters, but
	 * on the unload path, which a module that will not unload never
	 * reaches.  The one failure they would explain is therefore the one
	 * they cannot report, and a full volume produces it: the filesystem
	 * unmounts and the module goes on holding a reference.  Say what is
	 * outstanding where an unmount can be seen whether or not an unload
	 * follows.  The counters are module wide, so a second mount's
	 * objects are counted here too; this says what the module holds,
	 * not what this superblock leaked.
	 *
	 * Printed unconditionally, and that is the point.  This function
	 * runs only if the superblock is actually destroyed, so a run whose
	 * module will not unload and whose log has no line from here says
	 * the superblock itself is pinned rather than that the counters
	 * were clean.  Printing only a nonzero count would make those two
	 * cases produce the same silence.
	 */
	hprintf("after unmount: %d inode, %d chain, %d modified, "
	    "%d dio still allocated\n",
	    hammer2_count(hammer2_count_inode_allocated),
	    hammer2_count(hammer2_count_chain_allocated),
	    hammer2_count(hammer2_count_chain_modified),
	    hammer2_count(hammer2_count_dio_allocated));
}

/*
 * Linux: one lockdep class per (lock, blockref type, keybits, level).
 * init_rwsem() gives every chain lock the class of its one call site, so
 * a parent chain locked above its child read as one lock taken twice and
 * lockdep disabled itself at the first mount.  keybits is the number of
 * key bits a blockref masks off, 0 at a leaf, so along any parent-to-child
 * walk within one type it strictly decreases, and the type separates the
 * volume, freemap, indirect, inode and data levels from each other.  What
 * neither separates is one inode chain under another, both leaves of type
 * INODE, a directory above its entry, and directory depth has no bound;
 * that is the level, see hammer2_chain_lockdep_nest().  Lockdep's
 * subclasses carry a level up to eight, and a real Nix closure is deeper
 * than that in its second minute, so the level is part of the class
 * instead, and the classes are made as the tree is walked: the first time
 * a (lock, type, keybits, level) is seen a key is allocated, registered
 * with lockdep and kept in an xarray under the composite index, and every
 * key is unregistered at module exit.  The name carries the level, so a
 * report reads "h2ch_inode/3"; the held-chain printer below matches on
 * the prefix.
 *
 * hammer2_chain_lockdep_nest() runs under the parent's core spinlock, so
 * the registry cannot sleep: an entry is allocated GFP_ATOMIC under the
 * xarray's own lock, which lockdep_register_key() accepts since it takes
 * no lock a spinlock holder may not, and is published only once it is
 * registered.  An allocation that fails leaves the lock in the class it
 * has, its initializer's, with one warning; lockdep then sees that site's
 * class in the tree's order and may report it, which is the failure a
 * debug kernel should show rather than hide.  Without CONFIG_LOCKDEP the
 * calls compile to nothing and none of this is reached.
 *
 * The key itself comes from a static pool while the pool lasts.  Every
 * lockdep_init_map() checks its key with static_obj(), and a key that is
 * neither kernel nor module data fails every test there before the
 * dynamic-key hash answers; the last of those tests walks every module's
 * per-cpu area for every possible CPU.  A chain is classed four times
 * through this registry between its allocation and its nest, so on the
 * lockdep kernel xfstests generic/676, which instantiates 1.2 million
 * directory chains through seekdir, spent 21 percent of its CPU in that
 * walk and ran past its bound.  A key in the module's own data is
 * answered by the module address tree instead.  The pool is a page, and
 * a class past it registers a dynamic key as before.
 *
 * A pool key's class is dropped by lockdep only when the module's memory
 * is released, after the exit function and the going notifiers, and a
 * class registered anywhere in that window compares its name with every
 * class's.  So a pool class's name sits in module data beside its key;
 * one kept in the entry was read by that compare after the exit freed it.
 */
#ifdef CONFIG_LOCKDEP
enum { H2LD_CHAIN, H2LD_CORE, H2LD_DIOLK, H2LD_INODE, H2LD_RCHAIN,
    H2LD_RDIOLK };

struct hammer2_lockdep_class {
	struct lock_class_key *key;	/* a pool slot, or dynkey registered */
	struct lock_class_key dynkey;
	int ready;			/* registered, see the lookup */
	char *name;			/* a pool name, or dynname */
	char dynname[32];
};

static DEFINE_XARRAY(hammer2_lockdep_classes);
static struct lock_class_key hammer2_lockdep_keys[256];
static char hammer2_lockdep_knames[256][32];
static unsigned int hammer2_lockdep_nkeys;	/* under the xarray lock */

static const char *const hammer2_lockdep_names[6][9] = {
	{ "h2ch_empty", "h2ch_inode", "h2ch_indirect", "h2ch_data",
	  "h2ch_dirent", "h2ch_freemap_node", "h2ch_freemap_leaf",
	  "h2ch_freemap", "h2ch_volume" },
	{ "h2core_empty", "h2core_inode", "h2core_indirect", "h2core_data",
	  "h2core_dirent", "h2core_freemap_node", "h2core_freemap_leaf",
	  "h2core_freemap", "h2core_volume" },
	{ "h2dio_empty", "h2dio_inode", "h2dio_indirect", "h2dio_data",
	  "h2dio_dirent", "h2dio_freemap_node", "h2dio_freemap_leaf",
	  "h2dio_freemap", "h2dio_volume" },
	{ "h2ip" },
	{ "h2ch_remote_empty", "h2ch_remote_inode", "h2ch_remote_indirect",
	  "h2ch_remote_data", "h2ch_remote_dirent", "h2ch_remote_freemap_node",
	  "h2ch_remote_freemap_leaf", "h2ch_remote_freemap",
	  "h2ch_remote_volume" },
	{ "h2dio_remote_empty", "h2dio_remote_inode", "h2dio_remote_indirect",
	  "h2dio_remote_data", "h2dio_remote_dirent",
	  "h2dio_remote_freemap_node", "h2dio_remote_freemap_leaf",
	  "h2dio_remote_freemap", "h2dio_remote_volume" },
};

/*
 * The two pseudo-types at the root, FREEMAP and VOLUME, are separate
 * classes: unmount holds the volume root while locking the freemap root.
 */
static unsigned int
hammer2_chain_key_index(const hammer2_chain_t *chain, unsigned int *kb)
{
	unsigned int t = chain->bref.type;

	if (t == HAMMER2_BREF_TYPE_FREEMAP)
		t = 7;
	else if (t == HAMMER2_BREF_TYPE_VOLUME)
		t = 8;
	else if (t > HAMMER2_BREF_TYPE_FREEMAP_LEAF)
		t = 0;
	*kb = min_t(unsigned int, chain->bref.keybits, 64U);
	return (t);
}

/*
 * The class for a (lock, type, keybits, level), made on first sight.  A
 * lockless load answers every lookup after the first; the lock is taken
 * only to make an entry, and an entry is stored before it is registered
 * so a reader that finds one not yet ready takes the lock too and waits
 * for the maker to finish.  NULL only when memory for the entry could not
 * be had.
 */
static struct hammer2_lockdep_class *
hammer2_lockdep_lookup(unsigned int fam, unsigned int t, unsigned int kb,
    unsigned int level)
{
	unsigned long idx = ((unsigned long)level << 16) | (fam << 12) |
	    (t << 8) | kb;
	struct hammer2_lockdep_class *c;
	unsigned long flags;

	c = xa_load(&hammer2_lockdep_classes, idx);
	if (c && smp_load_acquire(&c->ready))	/* pairs with the release */
		return (c);

	xa_lock_irqsave(&hammer2_lockdep_classes, flags);
	c = xa_load(&hammer2_lockdep_classes, idx);
	if (c == NULL) {
		c = kzalloc_obj(*c, GFP_ATOMIC);
		if (c && __xa_insert(&hammer2_lockdep_classes, idx, c,
		    GFP_ATOMIC)) {
			kfree(c);
			c = NULL;
		}
		if (c) {
			if (hammer2_lockdep_nkeys <
			    ARRAY_SIZE(hammer2_lockdep_keys)) {
				c->key = &hammer2_lockdep_keys[
				    hammer2_lockdep_nkeys];
				c->name = hammer2_lockdep_knames[
				    hammer2_lockdep_nkeys++];
			} else {
				c->key = &c->dynkey;
				c->name = c->dynname;
				lockdep_register_key(c->key);
			}
			snprintf(c->name, sizeof(c->dynname), "%s/%u",
			    hammer2_lockdep_names[fam][t], level);
			/* published to lockless readers only once registered */
			smp_store_release(&c->ready, 1);
		}
	}
	xa_unlock_irqrestore(&hammer2_lockdep_classes, flags);
	WARN_ONCE(c == NULL, "hammer2: no memory for a lockdep class\n");
	return (c);
}

/* Called once at module exit, when no lock of any class is left. */
static void
hammer2_lockdep_unregister(void)
{
	struct hammer2_lockdep_class *c;
	unsigned long idx;

	xa_for_each(&hammer2_lockdep_classes, idx, c) {
		xa_erase(&hammer2_lockdep_classes, idx);
		if (c->key == &c->dynkey)
			lockdep_unregister_key(c->key);
		kfree(c);
	}
	xa_destroy(&hammer2_lockdep_classes);
}

/*
 * The chain lock and diolk of a chain at a level.  diolk, which
 * hammer2_chain_modify() holds across the freemap allocation that
 * modifies a freemap chain under it, is classed the same way; on one
 * class per call site the first write read as an inode's diolk taken
 * twice.  Both are set through the map rather than the held lock, since
 * a chain re-inserted under a new parent, the rename XOP's move of a
 * directory entry, is held while it is classed and holds its old
 * acquisition detached at the last subclass, see
 * hammer2_chain_lockdep_detached(); the new class takes at the next
 * acquire.
 */
static void
hammer2_chain_lockdep_set(hammer2_chain_t *chain, unsigned int level,
    int remote)
{
	unsigned int kb, t = hammer2_chain_key_index(chain, &kb);
	struct hammer2_lockdep_class *c;

	c = hammer2_lockdep_lookup(remote ? H2LD_RCHAIN : H2LD_CHAIN, t, kb,
	    level);
	if (c)
		lockdep_set_class_and_name(&chain->lock, c->key, c->name);
	c = hammer2_lockdep_lookup(remote ? H2LD_RDIOLK : H2LD_DIOLK, t, kb,
	    level);
	if (c)
		lockdep_set_class_and_name(&chain->diolk, c->key,
		    c->name);
}

/*
 * Linux: the class a chain's lock has before its parent is known, level
 * 0, which is the level of the two roots that never have one.
 * hammer2_chain_init() initializes the core spinlock after this is
 * called, so a root's core spinlock keeps its call site's class, which no
 * other lock shares; every other chain's is classed at its nest.
 */
void
hammer2_chain_lockdep_class(hammer2_mtx_t *p)
{
	hammer2_chain_lockdep_set(container_of(p, hammer2_chain_t, lock), 0,
	    0);
}

/*
 * Linux: a remote element's proxy chain, hammer2_remote_proxy().  It is
 * never placed under a parent, so it would keep the level-0 class of the
 * roots above, which is the super-root inode's: a sync pass that relocks
 * the master's proxy under the inode lock then read as the super-root
 * taken under a file, closing a cycle with the mount's own super-root,
 * PFS root, file order (debug kernel, 2026-10-20).  The proxy has the
 * level its chain has on the peer, which the caller derives from the
 * inode it asked about and the PFS root every inode lives under, and a
 * family of its own, since the classes carry no
 * tree and the pass holds the slave's chain at the level it relocks the
 * proxy at.  The inode lock of an inode whose focus is a proxy takes its
 * level from it, hammer2_inode_lockdep_nest(), as it does from a chain.
 */
void
hammer2_chain_lockdep_remote(hammer2_mtx_t *p, unsigned int level)
{
	p->level = level;
	hammer2_chain_lockdep_set(container_of(p, hammer2_chain_t, lock),
	    level, 1);
}

/*
 * Linux: the nesting level, the one thing type and keybits cannot carry.
 * The notation is the VFS's own for i_rwsem: a child nests one level
 * under its parent, so a chain's level is its parent's, plus one when
 * the parent is an inode.  Set where the core links a chain under its
 * parent, the one place the parent is known, and kept in the wrapper so
 * a child's level, and the level of the inode above the chain, can be
 * read from it.  The core spinlock nests the other way, child before
 * parent, and its class carries the same level; the classes being
 * distinct per level, no subclass is needed in either direction.  It is
 * classed here rather than at init because hammer2_chain_init()
 * initializes the spinlock after the lock, and only an initialized lock
 * keeps a class.
 */
void
hammer2_chain_lockdep_nest(hammer2_mtx_t *child, hammer2_mtx_t *parent)
{
	hammer2_chain_t *pchain = container_of(parent, hammer2_chain_t, lock);
	hammer2_chain_t *cchain = container_of(child, hammer2_chain_t, lock);
	struct hammer2_lockdep_class *c;
	unsigned int kb, t = hammer2_chain_key_index(cchain, &kb);
	unsigned int level = parent->level;

	if (pchain->bref.type == HAMMER2_BREF_TYPE_INODE)
		level++;
	child->level = level;
	hammer2_chain_lockdep_set(cchain, level, 0);
	c = hammer2_lockdep_lookup(H2LD_CORE, t, kb, level);
	if (c)
		lockdep_set_class_and_name(&cchain->core.spin.lock, c->key,
		    c->name);
}

/*
 * Linux: the chain locks this task holds, printed.  Declared in
 * hammer2_os.h, where the reasoning is; sits with the other lockdep
 * helpers because it reads the same records they write.  Returns the
 * count so a caller can assert on it as well as read the log.
 */
#if defined(HAMMER2_LOCKDEBUG) && defined(CONFIG_LOCKDEP)
int
__hammer2_dbg_held_chains(const char *where)
{
	hammer2_chain_t *chain;
	struct lockdep_map *map;
	hammer2_mtx_t *mtx;
	int i, n = 0;

	for (i = 0; i < current->lockdep_depth; i++) {
		map = current->held_locks[i].instance;
		if (map == NULL || map->name == NULL ||
		    strncmp(map->name, "h2ch_", 5) != 0)
			continue;
		mtx = container_of(map, hammer2_mtx_t, dep_map);
		chain = container_of(mtx, hammer2_chain_t, lock);
		/*
		 * XXX Linux: keybits is printed because it is the one value that
		 * decides whether a held stack is legal.  The invariant is that
		 * keybits strictly decreases from parent to child within a type,
		 * and a report on 2026-10-12 could not be settled without it: two
		 * INDIRECT chains of the same type and level were held at once,
		 * which the lockdep class scheme cannot separate, so the class
		 * name alone says nothing about whether it was one chain twice
		 * or two distinct chains.  keybits answers that directly, and a
		 * stack that is not strictly decreasing is a topology defect
		 * rather than a lock one.  No carried file changes; the printer
		 * is this port's.
		 */
		hprintf("%s: chain type %d key %016llx kb %d class %s "
		    "depth %d lockcnt %u\n", where, chain->bref.type,
		    (long long)chain->bref.key, chain->bref.keybits,
		    map->name, hammer2_mtx_refs(mtx),
		    chain->lockcnt);
		n++;
	}
	return (n);
}
#endif

/*
 * Linux: an inode lock nests at the level of the inode's own chain, so a
 * directory's inode lock sits one level above its entry's, the same
 * shape as the chains beneath them.  The class is the level's; the lock
 * is not yet held at either caller.  hammer2_inode_lockdep_nest() reads
 * the cluster focus, which hammer2_inode_repoint() has set by the time
 * hammer2_inode_get() initializes the lock; hammer2_pfsalloc() names the
 * chain of a PFS root it creates the inode for.
 */
void
hammer2_inode_lockdep_level(hammer2_mtx_t *p, const hammer2_mtx_t *chain)
{
	struct hammer2_lockdep_class *c;

	p->level = chain ? chain->level : 0;
	c = hammer2_lockdep_lookup(H2LD_INODE, 0, 0, p->level);
	if (c)
		lockdep_set_class_and_name(p, c->key, c->name);
}

void
hammer2_inode_lockdep_nest(hammer2_mtx_t *p)
{
	hammer2_inode_t *ip = container_of(p, hammer2_inode_t, lock);
	hammer2_chain_t *chain = ip->cluster.focus;

	hammer2_inode_lockdep_level(p, chain ? &chain->lock : NULL);
}

/*
 * Linux: a chain deleted from its parent and still held, see the note
 * at the nesting levels in hammer2_os.h.  The held acquisition moves to
 * the last subclass, which nothing else uses; the next acquisition,
 * after the chain is inserted under its new parent, is in the class
 * hammer2_chain_lockdep_nest() gives it there.
 */
void
hammer2_chain_lockdep_detached(hammer2_mtx_t *p)
{
	lock_set_subclass(&p->dep_map, MAX_LOCKDEP_SUBCLASSES - 1,
	    _RET_IP_);
}

/*
 * Linux: the level of an inode that has no chain yet, one under its
 * parent's, the level hammer2_chain_lockdep_nest() will give its chain.
 * hammer2_inode_create_normal() calls this after hammer2_inode_get() has
 * locked the fresh inode, which recorded no order, so the held
 * acquisition itself is moved to the class and every later acquire
 * nests as the chain's will.
 */
void
hammer2_inode_lockdep_nest_under(hammer2_mtx_t *p,
    const hammer2_mtx_t *parent)
{
	struct hammer2_lockdep_class *c;

	p->level = parent->level + 1;
	c = hammer2_lockdep_lookup(H2LD_INODE, 0, 0, p->level);
	if (c)
		lock_set_class(&p->dep_map, c->name, c->key, 0, _RET_IP_);
}

#else
static void hammer2_lockdep_unregister(void) {}
#endif	/* CONFIG_LOCKDEP */

struct file_system_type hammer2_fs_type = {
	.owner			= THIS_MODULE,
	.name			= "hammer2",
	.init_fs_context	= hammer2_init_fs_context,
	.parameters		= hammer2_fs_parameters,
	.kill_sb		= hammer2_kill_sb,
	.fs_flags		= FS_REQUIRES_DEV,
};
MODULE_ALIAS_FS("hammer2");

static int __init
hammer2_module_init(void)
{
	int error;

	/*
	 * Linux: DragonFly keeps two dios for each of the kernel's buffers,
	 * at most 100000.  The limit is on the structures kept at no
	 * reference: such a dio has put its folio, so the memory its block
	 * takes is the page cache's to keep or reclaim.
	 */
	if (hammer2_dio_limit == 0)
		hammer2_dio_limit = min(totalram_pages() / 64, 100000UL);

	/*
	 * XXX Linux: upstream asserts that uma_zcreate(9) never returns
	 * NULL.  kmem_cache_create() can, so the assertion becomes an
	 * error path.  This is the one place in the shim's uma_ mapping
	 * where the Linux primitive is weaker than the BSD one.
	 */
	hammer2_zone_inode = uma_zcreate("h2inozone", sizeof(hammer2_inode_t),
	    0);
	if (hammer2_zone_inode == NULL)
		return (-ENOMEM);

	hammer2_zone_xops = uma_zcreate("h2xopszone", sizeof(hammer2_xop_t), 0);
	if (hammer2_zone_xops == NULL) {
		error = -ENOMEM;
		goto fail_xops;
	}

	/* a chain stays one for a grace period: hammer2_inode_data_count() */
	hammer2_zone_chain = uma_zcreate("h2chainzone", sizeof(hammer2_chain_t),
	    SLAB_TYPESAFE_BY_RCU);
	if (hammer2_zone_chain == NULL) {
		error = -ENOMEM;
		goto fail_chain;
	}

	hammer2_zone_lz4 = uma_zcreate("h2lz4zone", LZ4_MEM_COMPRESS, 0);
	if (hammer2_zone_lz4 == NULL || hammer2_inum_hash_init()) {
		error = -ENOMEM;
		goto fail_hash;
	}

	hammer2_lk_init(&hammer2_mntlk, "h2_mnt");
	TAILQ_INIT(&hammer2_mntlist);
	TAILQ_INIT(&hammer2_pfslist);
	TAILQ_INIT(&hammer2_spmplist);
	hammer2_init_limits();

	/*
	 * Linux: the readahead workers, unbound so a read spans the CPUs
	 * and no more of them than CPUs.  With the default of 256 the
	 * first run made several hundred, every one spinning for the
	 * lock the one ahead of it held.
	 */
	hammer2_ra_wq = alloc_workqueue("hammer2_ra", WQ_UNBOUND,
	    num_online_cpus());
	if (hammer2_ra_wq == NULL) {
		error = -ENOMEM;
		goto fail_register;
	}
	hammer2_xxh64_pick();

	error = register_filesystem(&hammer2_fs_type);
	if (error)
		goto fail_wq;

#ifdef HAMMER2_CCMS_LOCKTEST	/* Linux */
	error = ccms_locktest_start();
	if (error) {
		unregister_filesystem(&hammer2_fs_type);
		goto fail_wq;
	}
#endif
	return (0);

fail_wq:
	destroy_workqueue(hammer2_ra_wq);
	hammer2_ra_wq = NULL;
fail_register:
	hammer2_lk_destroy(&hammer2_mntlk);
	hammer2_inum_hash_destroy();
fail_hash:
	uma_zdestroy(hammer2_zone_lz4);		/* or NULL, which is nothing */
	hammer2_zone_lz4 = NULL;
	uma_zdestroy(hammer2_zone_chain);
	hammer2_zone_chain = NULL;
fail_chain:
	uma_zdestroy(hammer2_zone_xops);
	hammer2_zone_xops = NULL;
fail_xops:
	uma_zdestroy(hammer2_zone_inode);
	hammer2_zone_inode = NULL;

	return (error);
}

static void __exit
hammer2_module_exit(void)
{
#ifdef HAMMER2_CCMS_LOCKTEST	/* Linux */
	ccms_locktest_stop();
#endif
	unregister_filesystem(&hammer2_fs_type);
	/* Linux: every inode is evicted with the last mount, so this is idle. */
	destroy_workqueue(hammer2_ra_wq);
	hammer2_ra_wq = NULL;
	hammer2_zlib_exit();
	hammer2_lz4_exit();
	hammer2_lk_destroy(&hammer2_mntlk);

	/*
	 * Before the zones, not after.  A nonzero counter here means live
	 * objects in the cache about to be destroyed, and
	 * kmem_cache_destroy() complains about that itself; running the
	 * check first puts the message that says which counter ahead of
	 * the one that says the cache was not empty.
	 */
	hammer2_assert_clean();

	hammer2_inum_hash_destroy();
	uma_zdestroy(hammer2_zone_lz4);
	hammer2_zone_lz4 = NULL;
	uma_zdestroy(hammer2_zone_chain);
	hammer2_zone_chain = NULL;
	uma_zdestroy(hammer2_zone_xops);
	hammer2_zone_xops = NULL;
	uma_zdestroy(hammer2_zone_inode);
	hammer2_zone_inode = NULL;

	/*
	 * Linux: after the zones, so no lock of a class is left; each key
	 * is an expedited RCU wait in lockdep, so a lockdep kernel's rmmod
	 * takes a moment per class the run created.
	 */
	hammer2_lockdep_unregister();
}

module_init(hammer2_module_init);
module_exit(hammer2_module_exit);

/*
 * Dual BSD/GPL, not BSD alone: the tree is BSD-3-Clause, which the
 * kernel lists in LICENSES/preferred/, and the dual tag is what keeps
 * EXPORT_SYMBOL_GPL symbols reachable.  doc/README.kernel-style.md has
 * the reasoning.
 */
MODULE_LICENSE("Dual BSD/GPL");
MODULE_DESCRIPTION("HAMMER2 filesystem");
MODULE_AUTHOR("James Manring <james_manring@yahoo.com>");
