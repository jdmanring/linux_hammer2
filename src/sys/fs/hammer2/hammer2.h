/* SPDX-License-Identifier: BSD-3-Clause */
/*
 * Copyright (c) 2026 James Manring.  All rights reserved.
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2011-2022 The DragonFly Project.  All rights reserved.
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
 * "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
 * LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS
 * FOR A PARTICULAR PURPOSE ARE DISCLAIMED.  IN NO EVENT SHALL THE
 * COPYRIGHT HOLDERS OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT,
 * INCIDENTAL, SPECIAL, EXEMPLARY OR CONSEQUENTIAL DAMAGES (INCLUDING,
 * BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
 * LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
 * CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN
 * ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

/*
 * In-memory structures of HAMMER2 for Linux.
 *
 * Section order, structs and prototypes follow the FreeBSD port, which
 * deletes the dmsg/iocom/ccms layer and the XOP thread pool. What is
 * OS-facing is marked in place. See doc/README.porting.md.
 *
 * The cluster layer is carried back from DragonFly piece by piece, the
 * synchronization thread, the cache-state machine and now the dmsg
 * message core with its iocom, each in upstream's position; the XOP
 * thread pool is a decision this port has to make for itself: the
 * ports' synchronous XOPs are a mapping choice, not a ceiling on what
 * this port carries.
 */

#ifndef _FS_HAMMER2_HAMMER2_H_
#define _FS_HAMMER2_HAMMER2_H_

#include "hammer2_os.h"

#include <linux/fs.h>
#include <linux/bio.h>
#include <linux/cred.h>
#include <linux/crc32.h>
#include <linux/errno.h>
#include <linux/kfifo.h>
#include <linux/exportfs.h>	/* Linux: struct export_operations */
#include <linux/time64.h>
#include <linux/types.h>
#include <linux/workqueue.h>	/* Linux: the syncer */

#include <sys/queue.h>
#include <sys/tree.h>

#include "hammer2_disk.h"
#include "hammer2_ioctl.h"
#include "hammer2_rb.h"

struct hammer2_io;
struct hammer2_chain;
struct hammer2_depend;
struct hammer2_inode;
struct hammer2_dev;
struct hammer2_pfs;
union hammer2_xop;

typedef struct hammer2_io hammer2_io_t;
typedef struct hammer2_chain hammer2_chain_t;
typedef struct hammer2_depend hammer2_depend_t;
typedef struct hammer2_inode hammer2_inode_t;
typedef struct hammer2_dev hammer2_dev_t;

/*
 * Linux: a mounted PFS's place on the list of a device one of its local
 * master elements sits on, one per cluster slot, so the reserve check on
 * any PFS mastered there can count the dirty pages this one will allocate
 * there (hammer2_pfs_dirty_bytes()).  bdi is the PFS superblock's, NULL
 * while the slot is not linked.
 */
struct hammer2_bdiuse {
	struct list_head	link;		/* on hammer2_dev's bdi_users */
	struct backing_dev_info	*bdi;
};
typedef struct hammer2_pfs hammer2_pfs_t;
typedef union hammer2_xop hammer2_xop_t;

/* global list of PFS */
TAILQ_HEAD(hammer2_pfslist, hammer2_pfs); /* <-> hammer2_pfs::mntentry */
typedef struct hammer2_pfslist hammer2_pfslist_t;

/* per HAMMER2 list of block devices */
TAILQ_HEAD(hammer2_devvp_list, hammer2_devvp); /* <-> hammer2_devvp::entry */
typedef struct hammer2_devvp_list hammer2_devvp_list_t;

/* per PFS list of inode */

/* per chain rbtree of sub-chain */
RB_HEAD(hammer2_chain_tree, hammer2_chain); /* <-> hammer2_chain::rbnode */
typedef struct hammer2_chain_tree hammer2_chain_tree_t;

/* per PFS list of depend */
TAILQ_HEAD(hammer2_depq_head, hammer2_depend); /* <-> hammer2_depend::entry */
typedef struct hammer2_depq_head hammer2_depq_head_t;

/* per PFS / depend list of inode */
TAILQ_HEAD(hammer2_inoq_head, hammer2_inode); /* <-> hammer2_inode::qentry */
typedef struct hammer2_inoq_head hammer2_inoq_head_t;

/*
 * Cap the dynamic calculation for the maximum number of dirty
 * chains and dirty inodes allowed.
 */
#define HAMMER2_LIMIT_DIRTY_CHAINS	(1024*1024)
#define HAMMER2_LIMIT_DIRTY_INODES	(262144)	/* XXX Linux: was 65536 */

#define HAMMER2_IOHASH_SIZE		32768
#define HAMMER2_IOHASH_MASK		(HAMMER2_IOHASH_SIZE - 1)

#define HAMMER2_INUMHASH_SIZE		131072	/* XXX Linux: 32768 a PFS */
#define HAMMER2_INUMHASH_MASK		(HAMMER2_INUMHASH_SIZE - 1)

#define HAMMER2_INUM_RUN		1024	/* Linux: see inum_clear */

/*
 * HAMMER2 dio - Management structure wrapping one 64 KiB physical buffer.
 *
 * HAMMER2 uses an I/O abstraction that allows it to cache and manipulate
 * fixed-sized filesystem buffers frontend by variable-sized hammer2_chain
 * structures.
 *
 * Linux: the buffer is a folio in the block device's page cache, held by
 * reference while DIO_GOOD; the page cache owns its memory and its
 * writeback.  refs and the dedup masks are protected by `lock`, as on
 * the BSD ports, and refs is 64 bits wide so the DIO_ flags are
 * DragonFly's values rather than FreeBSD's 32-bit ones.
 */
struct hammer2_io {
	struct hammer2_io	*next;
	hammer2_mtx_t		lock;
	hammer2_dev_t		*hmp;
	struct file		*bdev_file;	/* Linux: was struct vnode *devvp */
	struct file_ra_state	*ra;		/* Linux: the device's read-ahead state */
	struct folio		*folio;		/* Linux: was struct buf *bp */
	char			*buf;		/* Linux: the block when the page cache had no folio for it */
	uint64_t		refs;
	hammer2_off_t		dbase;		/* offset of device within volumes */
	hammer2_off_t		pbase;
	int			psize;
	int			act;		/* activity */
	int			btype;
	int			ticks;
	int			error;
	uint64_t		dedup_valid;	/* valid for dedup operation */
	uint64_t		dedup_alloc;	/* allocated / de-dupable */
	uint64_t		good[4];	/* Linux: see hammer2_io_good() */
	uint64_t		birth;		/* Linux: new with each folio, see hammer2_chain_tested() */
	uint32_t		counts[4];	/* Linux: see hammer2_io_counts() */
	uint32_t		parts;		/* Linux: see hammer2_io_mark() */
	bool			now;		/* Linux: see hammer2_io_setnow() */
	uint64_t		dead;		/* Linux: see hammer2_io_forget() */
	struct list_head	keep;		/* Linux: on hmp->iokeep */
	struct rcu_head		rcu;		/* Linux: see hammer2_io_free() */
};

struct hammer2_io_hash {
	hammer2_mtx_t		lock;	/* XXX Linux: a spinlock upstream */
	struct hammer2_io	*base;
};

typedef struct hammer2_io_hash	hammer2_io_hash_t;

#define HAMMER2_DIO_GOOD	0x4000000000000000ULL	/* dio->folio is stable */
#define HAMMER2_DIO_DIRTY	0x1000000000000000ULL	/* flush last drop */
#define HAMMER2_DIO_FLUSH	0x0800000000000000ULL	/* immediate flush */
#define HAMMER2_DIO_DIRECT	0x0400000000000000ULL	/* Linux: see hammer2_io_direct() */
#define HAMMER2_DIO_RELEASE	0x0200000000000000ULL	/* Linux: not kept at the last drop */
#define HAMMER2_DIO_MASK	0x00FFFFFFFFFFFFFFULL

struct hammer2_inum_hash {
	hammer2_spin_t		spin;
	struct hammer2_inode	*base;
};

typedef struct hammer2_inum_hash hammer2_inum_hash_t;

/*
 * The chain structure tracks a portion of the media topology from the
 * root (volume) down.  Chains represent volumes, inodes, indirect blocks,
 * data blocks, and freemap nodes and leafs.
 */
struct hammer2_reptrack {
	struct hammer2_reptrack	*next;
	hammer2_chain_t		*chain;
	hammer2_spin_t		spin;
};

typedef struct hammer2_reptrack hammer2_reptrack_t;

/*
 * Core topology for chain (embedded in chain).  Protected by a spinlock.
 */
struct hammer2_chain_core {
	hammer2_reptrack_t	*reptrack;
	hammer2_chain_tree_t	rbtree;		/* sub-chains */
	hammer2_spin_t		spin;
	int			live_zero;	/* blockref array opt */
	unsigned int		live_count;	/* live (not deleted) chains in tree */
	unsigned int		chain_count;	/* live + deleted chains under core */
	int			generation;	/* generation number (inserts only) */
	struct hammer2_chain	*flush_one;	/* Linux: hammer2_chain_flush_note() */
	unsigned int		flush_walks;	/* Linux: flushes among the children */
};

typedef struct hammer2_chain_core hammer2_chain_core_t;

/*
 * Primary chain structure keeps track of the topology in-memory.
 */
struct hammer2_chain {
	RB_ENTRY(hammer2_chain) rbnode;		/* live chain(s) */
#if defined(HAMMER2_LOCKDEBUG)
	TAILQ_ENTRY(hammer2_chain) dbg_entry;	/* Linux: every chain */
#endif
	hammer2_blockref_t	bref;		/* XXX Linux: its key beside rbnode */
	hammer2_mtx_t		lock;
	hammer2_mtx_t		diolk;		/* xop focus interlock */
	hammer2_chain_core_t	core;
	hammer2_dev_t		*hmp;
	hammer2_pfs_t		*pmp;		/* A PFS or super-root (spmp) */
	hammer2_chain_t		*parent;
	hammer2_io_t		*dio;		/* physical data buffer */
	hammer2_media_data_t	*data;		/* data pointer shortcut */
	unsigned int		refs;
	unsigned int		lockcnt;
	unsigned int		flags;		/* for HAMMER2_CHAIN_xxx */
	unsigned int		bytes;		/* physical data size */
	int			error;		/* on-lock data error state */
	int			cache_index;	/* heur speeds up lookup */
	struct list_head	keep;		/* Linux: on hmp->keep */
	uint64_t		tested;		/* Linux: see hammer2_chain_tested() */
};

/*
 * Passed to hammer2_chain_create(), causes methods to be inherited from
 * parent.
 */
#define HAMMER2_METH_DEFAULT		-1

/*
 * Special notes on flags:
 *
 * INITIAL	- This flag allows a chain to be created and for storage to
 *		  be allocated without having to immediately instantiate the
 *		  related buffer.  The data is assumed to be all-zeros.  It
 *		  is primarily used for indirect blocks.
 *
 * MODIFIED	- The chain's media data has been modified.  Prevents chain
 *		  free on lastdrop if still in the topology.
 *
 * UPDATE	- Chain might not be modified but parent blocktable needs
 *		  an update.  Prevents chain free on lastdrop if still in
 *		  the topology.
 *
 * BLKMAPPED	- Indicates that the chain is present in the parent blockmap.
 *
 * BLKMAPUPD	- Indicates that the chain is present but needs to be updated
 *		  in the parent blockmap.
 */
#define HAMMER2_CHAIN_MODIFIED		0x00000001	/* dirty chain data */
#define HAMMER2_CHAIN_ALLOCATED		0x00000002	/* kmalloc'd chain */
#define HAMMER2_CHAIN_DESTROY		0x00000004
#define HAMMER2_CHAIN_DEDUPABLE		0x00000008	/* registered w/dedup */
#define HAMMER2_CHAIN_DELETED		0x00000010	/* deleted chain */
#define HAMMER2_CHAIN_INITIAL		0x00000020	/* initial create */
#define HAMMER2_CHAIN_UPDATE		0x00000040	/* need parent update */
#define HAMMER2_CHAIN_NOTTESTED		0x00000080	/* crc not generated */
#define HAMMER2_CHAIN_TESTEDGOOD	0x00000100	/* crc tested good */
#define HAMMER2_CHAIN_ONFLUSH		0x00000200	/* on a flush list */
#define HAMMER2_CHAIN_UNNAMED		0x00000400	/* Linux: flushed, in no table yet */
#define HAMMER2_CHAIN_VOLUMESYNC	0x00000800	/* needs volume sync */
#define HAMMER2_CHAIN_KEEPHINT		0x00001000	/* Linux: used since kept */
#define HAMMER2_CHAIN_COUNTEDBREFS	0x00002000	/* block table stats */
#define HAMMER2_CHAIN_ONRBTREE		0x00004000	/* on parent RB tree */
#define HAMMER2_CHAIN_RELEASE		0x00020000	/* don't keep around */
#define HAMMER2_CHAIN_BLKMAPPED		0x00040000	/* present in blkmap */
#define HAMMER2_CHAIN_BLKMAPUPD		0x00080000	/* +needs updating */
#define HAMMER2_CHAIN_IOINPROG		0x00100000	/* I/O interlock */
#define HAMMER2_CHAIN_IOSIGNAL		0x00200000	/* I/O interlock */
#define HAMMER2_CHAIN_PFSBOUNDARY	0x00400000	/* super->pfs inode */
#define HAMMER2_CHAIN_HINT_LEAF_COUNT	0x00800000	/* redo leaf count */

#define HAMMER2_CHAIN_FLUSH_MASK	(HAMMER2_CHAIN_MODIFIED |	\
					 HAMMER2_CHAIN_UPDATE |		\
					 HAMMER2_CHAIN_ONFLUSH |	\
					 HAMMER2_CHAIN_DESTROY)

/*
 * HAMMER2 error codes, used by chain->error and cluster->error.  The error
 * code is typically set on-lock unless no I/O was requested, and set on
 * I/O otherwise.  If set for a cluster it generally means that the cluster
 * code could not find a valid copy to present.
 *
 * All HAMMER2 error codes are flags and can be accumulated by ORing them
 * together.
 *
 * EIO		- An I/O error occurred
 * CHECK	- I/O succeeded but did not match the check code
 *
 * NOTE: API allows callers to check zero/non-zero to determine if an error
 *	 condition exists.
 *
 * NOTE: Chain's data field is usually NULL on an IO error but not necessarily
 *	 NULL on other errors.  Check chain->error, not chain->data.
 */
#define HAMMER2_ERROR_EIO		0x00000001	/* device I/O error */
#define HAMMER2_ERROR_CHECK		0x00000002	/* check code error */
#define HAMMER2_ERROR_BADBREF		0x00000010	/* illegal bref */
#define HAMMER2_ERROR_ENOSPC		0x00000020	/* allocation failure */
#define HAMMER2_ERROR_ENOENT		0x00000040	/* entry not found */
#define HAMMER2_ERROR_ENOTEMPTY		0x00000080	/* dir not empty */
#define HAMMER2_ERROR_EAGAIN		0x00000100	/* retry */
#define HAMMER2_ERROR_ETIMEDOUT		0x00040000	/* timed out */
#define HAMMER2_ERROR_ENOTDIR		0x00000200	/* not directory */
#define HAMMER2_ERROR_EISDIR		0x00000400	/* is directory */
#define HAMMER2_ERROR_EINPROGRESS	0x00000800	/* already running */
#define HAMMER2_ERROR_ABORTED		0x00001000	/* aborted operation */
#define HAMMER2_ERROR_EOF		0x00002000	/* end of scan */
#define HAMMER2_ERROR_EINVAL		0x00004000	/* catch-all */
#define HAMMER2_ERROR_EEXIST		0x00008000	/* entry exists */
/*
 * XXX Linux: DragonFly's two quorum codes, which the FreeBSD port dropped
 * with the cluster code it did not carry.  hammer2_cluster_check() tells a
 * quorum that does not hold the key apart from masters that disagree on it,
 * at differing transaction ids or some holding it and the rest not, and
 * hammer2_xop_collect() steps over the first, as upstream's does, and
 * fails the second, which reaches the VFS as EIO; see there.
 */
#define HAMMER2_ERROR_EDEADLK		0x00010000	/* masters disagree */
#define HAMMER2_ERROR_ESRCH		0x00020000	/* quorum lacks the key */
/*
 * XXX Linux: no quorum reachable, a master the cluster counts being absent
 * or cut off from this host, doc/CLUSTER_PROTOCOL_DESIGN.md, decision C.
 */
#define HAMMER2_ERROR_ENOTCONN		0x00080000	/* quorum unreachable */
#define HAMMER2_ERROR_EOPNOTSUPP	0x10000000	/* unsupported */

/*
 * Flags passed to hammer2_chain_lookup() and hammer2_chain_next().
 *
 * NOTES:
 *	NODATA	    - Asks that the chain->data not be resolved in order
 *		      to avoid I/O.
 *
 *	NODIRECT    - Prevents a lookup of offset 0 in an inode from returning
 *		      the inode itself if the inode is in DIRECTDATA mode
 *		      (i.e. file is <= 512 bytes).  Used by the synchronization
 *		      code to prevent confusion.
 *
 *	SHARED	    - The input chain is expected to be locked shared,
 *		      and the output chain is locked shared.
 *
 *	MATCHIND    - Allows an indirect block / freemap node to be returned
 *		      when the passed key range matches the radix.  Remember
 *		      that key_end is inclusive (e.g. {0x000,0xFFF},
 *		      not {0x000,0x1000}).
 *
 *		      (Cannot be used for remote or cluster ops).
 *
 *	ALWAYS	    - Always resolve the data.  If ALWAYS and NODATA are both
 *		      missing, bulk file data is not resolved but inodes and
 *		      other meta-data will.
 */
#define HAMMER2_LOOKUP_NODATA		0x00000002	/* data left NULL */
#define HAMMER2_LOOKUP_NODIRECT		0x00000004	/* no offset=0 DD */
#define HAMMER2_LOOKUP_SHARED		0x00000100
#define HAMMER2_LOOKUP_MATCHIND		0x00000200	/* return all chains */
#define HAMMER2_LOOKUP_ALWAYS		0x00000800	/* resolve data */
#define HAMMER2_LOOKUP_AHEAD		0x00001000	/* Linux: a scan, read ahead */
#define HAMMER2_LOOKUP_NODIRENT		0x00002000	/* Linux: stop above it */

/*
 * Flags passed to hammer2_chain_modify() and hammer2_chain_resize().
 *
 * NOTE: OPTDATA allows us to avoid instantiating buffers for INDIRECT
 *	 blocks in the INITIAL-create state.
 */
#define HAMMER2_MODIFY_OPTDATA		0x00000002	/* data can be NULL */

/*
 * Flags passed to hammer2_chain_lock().
 *
 * NOTE: NONBLOCK is only used for hammer2_chain_repparent() and getparent(),
 *	 other functions (e.g. hammer2_chain_lookup(), etc) can't handle its
 *	 operation.
 */
#define HAMMER2_RESOLVE_NEVER		1
#define HAMMER2_RESOLVE_MAYBE		2
#define HAMMER2_RESOLVE_ALWAYS		3
#define HAMMER2_RESOLVE_MASK		0x0F

#define HAMMER2_RESOLVE_SHARED		0x10	/* request shared lock */
#define HAMMER2_RESOLVE_LOCKAGAIN	0x20	/* another shared lock */
#define HAMMER2_RESOLVE_SIBLING	0x40	/* XXX Linux: lockdep level below */
#define HAMMER2_RESOLVE_FRESH		0x100	/* XXX Linux: no lockdep order */
#define HAMMER2_RESOLVE_NONBLOCK	0x80	/* non-blocking */

/*
 * Flags passed to hammer2_chain_delete().
 */
#define HAMMER2_DELETE_PERMANENT	0x0001

/*
 * Flags passed to hammer2_chain_insert() or hammer2_chain_rename()
 * or hammer2_chain_create().
 */
#define HAMMER2_INSERT_PFSROOT		0x0004
#define HAMMER2_INSERT_SAMEPARENT	0x0008
#define HAMMER2_INSERT_RUN		0x0010	/* Linux: the keys after it come too */
#define HAMMER2_INSERT_RUN_RADIX	(HAMMER2_IND_RADIX_NOM - \
					HAMMER2_BLOCKREF_RADIX)	/* Linux */

/*
 * Flags passed to hammer2_freemap_adjust().
 */
#define HAMMER2_FREEMAP_DORECOVER	1

/*
 * HAMMER2 cluster - A set of chains representing the same entity.
 *
 * Currently a valid cluster can only have 1 set of chains (nchains)
 * representing the same entity.
 */
#define HAMMER2_XOPFIFO		16

/*
 * A worker thread's pending-XOP queue.  DragonFly keeps one per
 * hammer2_thread so a collector can find the XOPs a thread is holding
 * without walking the cluster; the head is over hammer2_xop_head, which
 * is declared below, so the typedef carries the struct tag.
 */
struct hammer2_xop_head;
TAILQ_HEAD(hammer2_xop_list, hammer2_xop_head);
typedef struct hammer2_xop_list	hammer2_xop_list_t;

#define HAMMER2_MAXCLUSTER	8
#define HAMMER2_XOPMASK_VOP	((uint32_t)0x80000000U)

#define HAMMER2_XOPMASK_ALLDONE	(HAMMER2_XOPMASK_VOP)

struct hammer2_cluster_item {
	hammer2_chain_t		*chain;
	uint32_t		flags;		/* for HAMMER2_CITEM_xxx */
	int			error;
};

typedef struct hammer2_cluster_item hammer2_cluster_item_t;

#define HAMMER2_CLUSTER_INODE	0x00000001	/* embedded in inode struct */
#define HAMMER2_CLUSTER_LOCKED	0x00000004	/* cluster lks not recursive */
#define HAMMER2_CLUSTER_WRHARD	0x00000100	/* hard-mount can write */
#define HAMMER2_CLUSTER_RDHARD	0x00000200	/* hard-mount can read */
#define HAMMER2_CLUSTER_UNHARD	0x00000400	/* unsynchronized masters */
#define HAMMER2_CLUSTER_NOHARD	0x00000800	/* no masters visible */
#define HAMMER2_CLUSTER_WRSOFT	0x00001000	/* soft-mount can write */
#define HAMMER2_CLUSTER_RDSOFT	0x00002000	/* soft-mount can read */
#define HAMMER2_CLUSTER_UNSOFT	0x00004000	/* unsynchronized slaves */
#define HAMMER2_CLUSTER_NOSOFT	0x00008000	/* no slaves visible */
#define HAMMER2_CLUSTER_MSYNCED	0x00010000	/* all masters synchronized */
#define HAMMER2_CLUSTER_SSYNCED	0x00020000	/* known slaves synchronized */
#define HAMMER2_CLUSTER_LEASEONE 0x00040000	/* Linux: a lease replica's XOP, one element decides (R1) */

#define HAMMER2_CLUSTER_ANYDATA	(HAMMER2_CLUSTER_RDHARD |	\
				 HAMMER2_CLUSTER_RDSOFT)
#define HAMMER2_CLUSTER_RDOK	(HAMMER2_CLUSTER_RDHARD |	\
				 HAMMER2_CLUSTER_RDSOFT)
#define HAMMER2_CLUSTER_WROK	(HAMMER2_CLUSTER_WRHARD |	\
				 HAMMER2_CLUSTER_WRSOFT)

#define HAMMER2_CITEM_INVALID	0x00000001
#define HAMMER2_CITEM_FEMOD	0x00000002
#define HAMMER2_CITEM_NULL	0x00000004
#define HAMMER2_CITEM_LEASESKIP	0x00000008	/* Linux: a slot a replica left out (R1) */

struct hammer2_cluster {
	hammer2_cluster_item_t	array[HAMMER2_MAXCLUSTER];
	hammer2_pfs_t		*pmp;
	hammer2_chain_t		*focus;		/* current focus (or mod) */
	int			focus_index;
	int			nchains;
	int			error;		/* error code valid on lock */
	int			refs;
	uint32_t		flags;		/* HAMMER2_CLUSTER_xxx */
	int			ddflag;		/* focus bref is an inode */
};

typedef struct hammer2_cluster	hammer2_cluster_t;

struct hammer2_depend {
	TAILQ_ENTRY(hammer2_depend) entry;
	hammer2_inoq_head_t	sideq;
	long			count;
	int			pass2;
};

/*
 * HAMMER2 inode.
 *
 * Linux: `vp` is the VFS inode this one is attached to, or NULL, and
 * VTOI() comes back through inode->i_private.  See the header comment
 * for why it is a pointer and not an embedded struct inode.
 */
#define HAMMER2_SAVE_RANGES	8	/* Linux: writes(2) one record takes */

struct hammer2_inode {
	struct hammer2_inode	*next;		/* inode tree */
	TAILQ_ENTRY(hammer2_inode) qentry;	/* SYNCQ/SIDEQ */
	struct llist_node	solo;		/* Linux: SOLO */
	int			solo_cpu;	/* Linux: whose list it is on */
	unsigned int		flags;		/* for HAMMER2_INODE_xxx */
	hammer2_depend_t	*depend;	/* non-NULL if SIDEQ */
	/*
	 * XXX Linux: upstream has these three and (flags) after (meta).  A
	 * sync's walk of its queue reads them beside the links: one cache
	 * line, not three.
	 */
	hammer2_pfs_t		*pmp;		/* PFS mount */
	struct inode		*vp;		/* Linux: was struct vnode * */
	unsigned int		refs;		/* +vpref, +flushref */
	hammer2_depend_t	depend_static;	/* (in-place allocation) */
	hammer2_mtx_t		lock;		/* inode lock */
	/*
	 * XXX Linux: the SYNCQ wait channel.  FreeBSD's hammer2_lkc_t is an
	 * int and its sleep is msleep(9) on an ADDRESS, so that port sleeps
	 * on &ip->flags with nothing in the structure.  A Linux
	 * wait_queue_head_t is an object and has to live somewhere, and
	 * this port's hammer2_os.h already made that choice for every other
	 * condition variable in the tree (trans_cv below).
	 * The alternative was the shim's tsleep(), which its own XXX says
	 * ignores the wakeup: this site has a real waker in
	 * hammer2_inode_unlock(), so that mapping would turn an exclusive
	 * inode lock into a poll with a tick of latency.
	 */
	hammer2_lkc_t		syncq_cv;
	atomic64_t		wb_bytes;	/* Linux: written, not flushed */
	atomic_t		wb_running;	/* Linux: hammer2_inode_writing() */
	hammer2_key_t		sync_size;	/* Linux: a sync has had the data below it */
	atomic64_t		grown;		/* Linux: dirty past sync_size */
	int			sync_takes;	/* Linux: a commit writes that now */
	loff_t			sync_wrote;	/* Linux: written while a user's sync ran */
	int			sync_gen;	/* Linux: the sync sync_wrote is of */
	hammer2_mtx_t		truncate_lock;	/* prevent truncates */
	hammer2_spin_t		cluster_spin;	/* update cluster */
	hammer2_cluster_t	cluster;
	hammer2_cluster_item_t	ccache[HAMMER2_MAXCLUSTER];
	int			ccache_nchains;
	unsigned long		listed;		/* Linux: jiffies of a listing */
	unsigned long		fsynced;	/* Linux: jiffies of its fsync(2) */
	hammer2_chain_t		*name_parent;	/* Linux: hammer2_xop_nresolve(), hammer2_seek_element() */
	hammer2_inode_meta_t	meta;		/* copy of meta-data */
	hammer2_off_t		osize;
	uint8_t			comp_heuristic;
	struct rw_semaphore	xop_sem;	/* Linux: the order, below */
#ifdef CONFIG_LOCKDEP
	hammer2_tid_t		order_tid;	/* Linux: next, when last taken */
#endif
	atomic_t		willneed;	/* Linux: hammer2_fadvise() */
	unsigned long		pieces;		/* Linux: hammer2_inode_pieces() */
	struct mutex		cache_lock;	/* Linux: one hammer2_inode_revalidate() */
	unsigned int		cache_gen;	/* Linux: the PFS's when last read */
	hammer2_tid_t		cache_tid;	/* Linux: the inode's its pages are of */
	/* Linux: hammer2_savelog.c; the ranges are under i_rwsem and its lock */
	atomic64_t		save_gen;	/* moves with every change */
	s64			save_more;	/* save_gen of the last no record has */
	s64			save_clean;	/* and of the last commit's */
	int			save_n;		/* written and not saved: */
	struct hammer2_save_range {
		loff_t		pos;
		size_t		len;
	}			save_range[HAMMER2_SAVE_RANGES];
	uint64_t		save_seq;	/* the buffer its last record is in */
};

/*
 * Linux: the order.  The port runs an XOP's elements one after another
 * on the calling thread (hammer2_xop_start_except()), so a frontend XOP
 * beside one that changes a tree can find its change on one master and
 * not yet on the next, which hammer2_cluster_check() fails as a
 * disagreement.  An XOP whose descriptor is marked ordered
 * (hammer2_admin.c) holds xop_sem for write on every inode it names, in
 * address order, across its element loop.  A frontend collect that fails
 * EDEADLK runs once more holding an inode's read side, any inode lock it
 * holds taken first, and an EDEADLK under it is a disagreement on media.
 * The read, bmap and the seek's scan hold their own file's, under its
 * inode lock.  A lookup holds its target's, found by number in the hash
 * (hammer2_xop_rerun_begin()), where an inode with a local XOP in flight
 * stays: by name under the directory's lock, its target the inode number
 * the failed collect stopped at; by number and the rename's ancestor walk
 * under none, and only on a hash miss, so their rerun is guarded only
 * when the inode entered the hash during the first XOP.  An inode
 * embedded in its directory (old media) is fed keyed by its name's hash,
 * the rerun misses and runs once more unguarded, failing if the window is
 * still open or the masters disagree.  An unlink names its target in order_ip
 * and holds the order through its collect (HAMMER2_XOP_ORDERHOLD), its first
 * element having removed the name.  The writeback of a folio smaller than
 * its block holds the file's order for write from before it fills the block
 * to after its write XOP (HAMMER2_XOP_ORDERED, hammer2_strategy_fill()), with
 * no inode lock, and opens its BUFCACHE transaction inside the order where
 * every other XOP opens its transaction first: a BUFCACHE begin takes only
 * trans_lock and never sleeps on a flush, so the order is never held across
 * a wait on one.  Upstream steps over the key.  A block write whose XOP was
 * allocated with fewer than two elements runs one at most, has no element
 * to be behind, and holds the read side: block writes of one file then
 * overlap as upstream's do (the flusher beside an fsync spun for the write
 * side at every block), and each still excludes the fill, the inode's
 * chain sync and flush, and every other ordered XOP, which hold it for
 * write.
 */

/*
 * MODIFIED	- Inode is in a modified state, ip->meta may have changes.
 * RESIZED	- Inode truncated (any) or inode extended beyond
 *		  EMBEDDED_BYTES.
 *
 * SYNCQ	- Inode is included in the current filesystem sync.  The
 *		  DELETING and CREATING flags will be acted upon.
 *
 * SIDEQ	- Inode has likely been disconnected from the vnode topology
 *		  and so is not visible to the vnode-based filesystem syncer
 *		  code, but is dirty and must be included in the next
 *		  filesystem sync.  These inodes are moved to the SYNCQ at
 *		  the time the sync occurs.
 *
 *		  Inodes are not placed on this queue simply because they have
 *		  become dirty, if a vnode is attached.
 *
 * DELETING	- Inode is flagged for deletion during the next filesystem
 *		  sync.  That is, the inode's chain is currently connected
 *		  and must be deleting during the current or next fs sync.
 *
 * CREATING	- Inode is flagged for creation during the next filesystem
 *		  sync.  That is, the inode's chain topology exists (so
 *		  kernel buffer flushes can occur), but is currently
 *		  disconnected and must be inserted during the current or
 *		  next fs sync.  If the DELETING flag is also set, the
 *		  topology can be thrown away instead.
 *
 * If an inode that is already part of the current filesystem sync is
 * modified by the frontend, including by buffer flushes, the inode lock
 * code detects the SYNCQ flag and moves the inode to the head of the
 * flush-in-progress, then blocks until the flush has gotten past it.
 */
#define HAMMER2_INODE_MODIFIED		0x0001
#define HAMMER2_INODE_ONHASH		0x0008
#define HAMMER2_INODE_RESIZED		0x0010	/* requires inode_chain_sync */
#define HAMMER2_INODE_ISUNLINKED	0x0040
#define HAMMER2_INODE_SIDEQ		0x0100	/* on side processing queue */
#define HAMMER2_INODE_NOSIDEQ		0x0200	/* disable sideq operation */
#define HAMMER2_INODE_DIRTYDATA		0x0400	/* interlocks inode flush */
#define HAMMER2_INODE_SYNCQ		0x0800	/* sync interlock, sequenced */
#define HAMMER2_INODE_DELETING		0x1000	/* sync interlock, chain topo */
#define HAMMER2_INODE_CREATING		0x2000	/* sync interlock, chain topo */
#define HAMMER2_INODE_SYNCQ_WAKEUP	0x4000	/* sync interlock wakeup */
#define HAMMER2_INODE_SYNCQ_PASS2	0x8000	/* force retry delay */
#define HAMMER2_INODE_STALE		0x10000	/* Linux: see hammer2_inode_revalidate() */
#define HAMMER2_INODE_SOLO		0x20000	/* Linux: SIDEQ, but on a CPU's list yet */
#define HAMMER2_INODE_LOGGED		0x40000	/* Linux: has a record, see hammer2_savelog.c */
#define HAMMER2_INODE_LOST		0x80000	/* Linux: a page of it could not be written */

/* Linux: the lone inodes a CPU has put on the sideq since it last moved them. */
struct hammer2_soloq {
	struct llist_head	list;
	int			count;	/* its own CPU's */
};
#define HAMMER2_SOLO_BATCH		32

/*
 * Transaction management sub-structure under hammer2_pfs.
 */
struct hammer2_trans {
	uint32_t		flags;
};

typedef struct hammer2_trans hammer2_trans_t;

#define HAMMER2_TRANS_ISFLUSH		0x80000000	/* flush code */
#define HAMMER2_TRANS_BUFCACHE		0x40000000	/* bio strategy */
#define HAMMER2_TRANS_SIDEQ		0x20000000	/* run sideq */
#define HAMMER2_TRANS_WAITING		0x08000000	/* someone waiting */
#define HAMMER2_TRANS_RESCAN		0x04000000	/* rescan sideq */
#define HAMMER2_TRANS_MASK		0x00FFFFFF	/* count mask */

#define HAMMER2_FREEMAP_HEUR_NRADIX	4	/* pwr 2 PBUFRADIX-LBUFRADIX */
#define HAMMER2_FREEMAP_HEUR_TYPES	8
#define HAMMER2_FREEMAP_HEUR_SIZE	(HAMMER2_FREEMAP_HEUR_NRADIX * \
					 HAMMER2_FREEMAP_HEUR_TYPES)

/*
 * Linux: a segment (4 MiB) one type of block is allocated from.  The freemap
 * has every block of it allocated, bmap has what is really taken, so neither
 * the freemap nor the count in the volume header changes again until the
 * segment is used up.  After a crash what was left of it stays allocated,
 * which a bulkfree returns, on any implementation.
 */
typedef struct hammer2_ahead {
	hammer2_mtx_t		lock;
	hammer2_key_t		base;		/* 0 when there is none */
	hammer2_bmap_data_t	bmap;
} ____cacheline_aligned hammer2_ahead_t;

/*
 * Linux: threads that allocate at once pack their small blocks into segments
 * of their own, not all into one device block whose lock they would wait for.
 */
#define HAMMER2_AHEAD_LANES	8	/* a type's; fewer under 16 GiB */
#define HAMMER2_AHEAD_SLOTS	(HAMMER2_FREEMAP_HEUR_TYPES * \
				 HAMMER2_AHEAD_LANES)

#define HAMMER2_AHEAD_MIN		(1024 * 1024)

#define HAMMER2_DEDUP_HEUR_SIZE		(65536 * 4)
#define HAMMER2_DEDUP_HEUR_MASK		(HAMMER2_DEDUP_HEUR_SIZE - 1)

#define HAMMER2_FLUSH_TOP		0x0001
#define HAMMER2_FLUSH_ALL		0x0002
#define HAMMER2_FLUSH_INODE_STOP	0x0004	/* stop at sub-inode */
#define HAMMER2_FLUSH_FSSYNC		0x0008	/* part of filesystem sync */
#define HAMMER2_FLUSH_NAMES_STOP	0x0010	/* Linux: not the PFS root's names */

/*
 * Support structure for dedup heuristic.
 */
struct hammer2_dedup {
	hammer2_off_t		data_off;
	uint64_t		data_crc;
	uint32_t		ticks;
	uint32_t		saved_error;
};

typedef struct hammer2_dedup hammer2_dedup_t;

/*
 * HAMMER2 XOP - container for VOP/XOP operation.
 *
 * This structure is used to distribute a VOP operation across multiple
 * nodes.  Unlike DragonFly HAMMER2, XOP is currently just a function called
 * by VOP to handle chains.
 */
typedef void (*hammer2_xop_func_t)(union hammer2_xop *, void *, int);

struct hammer2_xop_desc {
	hammer2_xop_func_t	storage_func;	/* local storage function */
	const char		*id;
	int			ordered;	/* Linux: takes the order */
};

typedef struct hammer2_xop_desc hammer2_xop_desc_t;

struct hammer2_xop_fifo {
	hammer2_chain_t		**array;
	int			*errors;
	int			ri;
	int			wi;
	int			flags;
};

typedef struct hammer2_xop_fifo hammer2_xop_fifo_t;

struct hammer2_xop_head {
	/*
	 * Linux: the first FIFO and a name of ordinary length, which nearly
	 * every XOP needs and which were three allocations each time.
	 * Set before they are read, so they are not zeroed: keep them first.
	 */
	hammer2_chain_t		*fifo_array[HAMMER2_XOPFIFO];
	int			fifo_errors[HAMMER2_XOPFIFO];
	char			name_buf[48];
	hammer2_tid_t		mtid;
	hammer2_xop_fifo_t	collect[HAMMER2_MAXCLUSTER];
	hammer2_cluster_t	cluster;
	hammer2_xop_desc_t	*desc;
	hammer2_inode_t		*ip1;
	hammer2_inode_t		*ip2;
	hammer2_inode_t		*ip3;
	hammer2_inode_t		*ip4;
	hammer2_io_t		*focus_dio;
	hammer2_key_t		collect_key;
	uint32_t		run_mask;
	uint32_t		chk_mask;
	int			flags;
	int			fifo_size;
	int			error;
	char			*name1;
	size_t			name1_len;
	char			*name2;
	size_t			name2_len;
	void			*scratch;
	hammer2_inode_t		*order_ip;	/* Linux: ordered, no dependency */
	hammer2_inode_t		*order[5];	/* Linux: xop_sem held, by address */
	int			norder;		/* Linux */
	uint32_t		failed;		/* Linux: elements that fed an error */
	unsigned int		cache_gen;	/* Linux: the PFS's at the alloc */
};

typedef struct hammer2_xop_head hammer2_xop_head_t;

#define fifo_mask(xop_head)	((xop_head)->fifo_size - 1)

struct hammer2_xop_ipcluster {
	hammer2_xop_head_t	head;
};

struct hammer2_xop_readdir {
	hammer2_xop_head_t	head;
	hammer2_key_t		lkey;
	hammer2_key_t		rkey;	/* XXX Linux: resume, see hammer2_xop_readdir() */
	int			nmax;	/* XXX Linux: entries to feed before stopping */
};

struct hammer2_xop_nresolve {
	hammer2_xop_head_t	head;
};

struct hammer2_xop_unlink {
	hammer2_xop_head_t	head;
	int			isdir;
	int			dopermanent;
};

#define H2DOPERM_PERMANENT	0x01
#define H2DOPERM_FORCE		0x02
#define H2DOPERM_IGNINO		0x04

struct hammer2_xop_nrename {
	hammer2_xop_head_t	head;
	hammer2_tid_t		lhc;
	int			ip_key;
	hammer2_tid_t		tip_inum;	/* Linux: the replaced inode */
};

struct hammer2_xop_scanlhc {
	hammer2_xop_head_t	head;
	hammer2_key_t		lhc;
};

struct hammer2_xop_scanall {
	hammer2_xop_head_t	head;
	hammer2_key_t		key_beg;	/* inclusive */
	hammer2_key_t		key_end;	/* inclusive */
	int			resolve_flags;
	int			lookup_flags;
	hammer2_tid_t		prune_tid;	/* XXX Linux: lever 2, 0 off */
	hammer2_tid_t		have_tid;	/* Linux: see hammer2_scan_have() */
	struct hammer2_rcall	*ahead;		/* Linux: the scan, asked already */
	int			limit;	/* XXX Linux: bytes to feed, 0 for all */
};

/*
 * Linux: whether a scan feeds this block or inode by its blockref alone, since
 * what the reader scans was last brought up to have_tid and should hold it.
 * The reader compares ids as it does for one fed whole, and loads the one it
 * turns out to lack.  A block with no check code has nothing to be told by.
 */
static __inline bool
hammer2_scan_have(const hammer2_blockref_t *bref, hammer2_tid_t have_tid)
{
	return (have_tid != 0 && bref->modify_tid <= have_tid &&
	    (bref->type == HAMMER2_BREF_TYPE_DATA ||
	    bref->type == HAMMER2_BREF_TYPE_INODE) &&
	    HAMMER2_DEC_CHECK(bref->methods) != HAMMER2_CHECK_NONE &&
	    HAMMER2_DEC_CHECK(bref->methods) != HAMMER2_CHECK_DISABLED);
}

/*
 * Linux: what the synchronization thread asks a source for at a time, and
 * the least a chain counts for, so 64 blocks or 256 entries.  See
 * hammer2_xop_scanall().
 */
#define HAMMER2_SCAN_LIMIT	(4 * 1024 * 1024)
#define HAMMER2_SCAN_COST	(HAMMER2_SCAN_LIMIT / 256)

struct hammer2_xop_lookup {
	hammer2_xop_head_t	head;
	hammer2_key_t		lhc;
};

struct hammer2_xop_mkdirent {
	hammer2_xop_head_t	head;
	hammer2_dirent_head_t	dirent;
	hammer2_key_t		lhc;
};

struct hammer2_xop_create {
	hammer2_xop_head_t	head;
	hammer2_inode_meta_t	meta;
	hammer2_key_t		lhc;
	int			flags;
};

struct hammer2_xop_destroy {
	hammer2_xop_head_t	head;
};

struct hammer2_xop_fsync {
	hammer2_xop_head_t	head;
	hammer2_inode_meta_t	meta;
	hammer2_off_t		osize;
	u_int			ipflags;
	int			clear_directdata;
	int			sync_error;	/* Linux: hammer2_xop_inode_sync_flush() */
	int			hold;		/* Linux: asks for (held) */
	hammer2_chain_t		*held;		/* Linux: the inode's chain, locked */
	hammer2_chain_t		**heldp;	/* Linux: the index block held for the next */
};

struct hammer2_xop_unlinkall {
	hammer2_xop_head_t	head;
	hammer2_key_t		key_beg;
	hammer2_key_t		key_end;
};

struct hammer2_xop_connect {
	hammer2_xop_head_t	head;
	hammer2_key_t		lhc;
};

struct hammer2_xop_flush {
	hammer2_xop_head_t	head;
};

struct folio_batch;	/* Linux */
/*
 * Linux: the index block a writeback last wrote a block under, referenced and
 * not locked, and the file's chain it was found from.
 */
struct hammer2_wcursor {
	hammer2_chain_t		*root;
	hammer2_chain_t		*index;
	bool			spare;	/* nobody waits for this writeback */
	blk_opf_t		opf;	/* wbc_to_write_flags() */
};

/* Linux: a block's compressed form, made ahead of its write */
struct hammer2_comp {
	char			*buf;	/* the write takes it */
	int			size;
	int			algo;
	bool			done;
};

struct hammer2_xop_strategy {
	hammer2_xop_head_t	head;
	hammer2_key_t		lbase;
	/*
	 * XXX Linux: the destination of a logical file read, which the BSD
	 * ports carry as struct buf *bp.  A struct bio is the block layer's
	 * request object and is not what any caller here holds: ->read_folio
	 * is handed a folio, and ->writepages iterates folios.  See
	 * README.porting.md.
	 */
	struct folio		*folio;		/* Linux: was struct buf *bp */
	struct folio_batch	*siblings;	/* Linux: the block's other folios */
	char			*block;		/* Linux: a sub-block folio's block, filled once */
	int			pblksize;	/* Linux: decided once, with block */
	bool			waited;		/* Linux: an fsync's or a sync's */
	uint64_t		sum;		/* Linux: XXH64() of the block, or 0 */
	u32			parts;		/* Linux: hammer2_folio_unmap()'s */
	struct hammer2_wcursor	*cur;		/* Linux: the writeback's, or NULL */
	struct hammer2_comp	*comp;		/* Linux: hammer2_compress_begin()'s */
};

struct hammer2_xop_bmap {
	hammer2_xop_head_t	head;
	sector_t		lbn;		/* Linux: was daddr_t */
	int			runp;
	int			runb;
	hammer2_off_t		offset;
};

/*
 * Linux: hammer2_xop_seek(), the blockref walk behind SEEK_DATA, SEEK_HOLE
 * and FIEMAP on a cluster of local elements.  It feeds no chain: the
 * answer is in the fields below, which each voting element (a MASTER or
 * the SUPROOT) writes before the frontend collects, into r when one
 * votes and into its own rs[clindex] when several do.
 */
#define HAMMER2_SEEK_MODE_DATA	1	/* Linux: the first data at or after */
#define HAMMER2_SEEK_MODE_HOLE	2	/* Linux: the first key no block covers */
#define HAMMER2_SEEK_MODE_MAP	3	/* Linux: every data block, into v */

struct hammer2_fiemap_ref {			/* Linux */
	hammer2_key_t	key;
	hammer2_off_t	poff;
	hammer2_tid_t	tid;		/* modify_tid, compared across elements */
	uint8_t		keybits;
	uint8_t		methods;
};

/*
 * Linux: a seek's or a map's question and answer.  DATA leaves the first
 * data key at or after key_beg in key and sets found; HOLE leaves the
 * first key at or after key_beg no block covers, past key_end when every
 * block to there is data; MAP fills v with up to max data blocks, n of
 * them, and leaves the key after the last in key.  With several voting
 * elements DATA and HOLE record the blocks that decided the answer in v
 * too, for the frontend to compare, and HOLE stops with full set when v
 * fills, its key the cursor to go on from.
 */
struct hammer2_seek_req {			/* Linux */
	hammer2_key_t		key_beg;	/* inclusive */
	hammer2_key_t		key_end;	/* inclusive */
	int			mode;
	struct hammer2_fiemap_ref *v;		/* MAP, or several voters */
	int			max;		/* v's entries */
	hammer2_key_t		key;		/* the answer */
	int			found;		/* DATA */
	int			n;		/* v's entries filled */
	int			full;		/* HOLE: v filled first */
	int			walked;		/* this element walked */
	struct hammer2_chain	*leaf;		/* the index block it ended in */
};

struct hammer2_xop_seek {			/* Linux */
	hammer2_xop_head_t	head;
	struct hammer2_seek_req	r;
	struct hammer2_seek_req	*rs;		/* several voters, by clindex */
};

typedef struct hammer2_xop_ipcluster hammer2_xop_ipcluster_t;
typedef struct hammer2_xop_readdir hammer2_xop_readdir_t;
typedef struct hammer2_xop_nresolve hammer2_xop_nresolve_t;
typedef struct hammer2_xop_unlink hammer2_xop_unlink_t;
typedef struct hammer2_xop_nrename hammer2_xop_nrename_t;
typedef struct hammer2_xop_scanlhc hammer2_xop_scanlhc_t;
typedef struct hammer2_xop_scanall hammer2_xop_scanall_t;
typedef struct hammer2_xop_lookup hammer2_xop_lookup_t;
typedef struct hammer2_xop_mkdirent hammer2_xop_mkdirent_t;
typedef struct hammer2_xop_create hammer2_xop_create_t;
typedef struct hammer2_xop_destroy hammer2_xop_destroy_t;
typedef struct hammer2_xop_fsync hammer2_xop_fsync_t;
typedef struct hammer2_xop_unlinkall hammer2_xop_unlinkall_t;
typedef struct hammer2_xop_connect hammer2_xop_connect_t;
typedef struct hammer2_xop_flush hammer2_xop_flush_t;
typedef struct hammer2_xop_strategy hammer2_xop_strategy_t;
typedef struct hammer2_xop_bmap hammer2_xop_bmap_t;
typedef struct hammer2_xop_seek hammer2_xop_seek_t;	/* Linux */

union hammer2_xop {
	hammer2_xop_head_t	head;
	hammer2_xop_ipcluster_t	xop_ipcluster;
	hammer2_xop_readdir_t	xop_readdir;
	hammer2_xop_nresolve_t	xop_nresolve;
	hammer2_xop_unlink_t	xop_unlink;
	hammer2_xop_nrename_t	xop_nrename;
	hammer2_xop_scanlhc_t	xop_scanlhc;
	hammer2_xop_scanall_t	xop_scanall;
	hammer2_xop_lookup_t	xop_lookup;
	hammer2_xop_mkdirent_t	xop_mkdirent;
	hammer2_xop_create_t	xop_create;
	hammer2_xop_destroy_t	xop_destroy;
	hammer2_xop_fsync_t	xop_fsync;
	hammer2_xop_unlinkall_t	xop_unlinkall;
	hammer2_xop_connect_t	xop_connect;
	hammer2_xop_flush_t	xop_flush;
	hammer2_xop_strategy_t	xop_strategy;
	hammer2_xop_bmap_t	xop_bmap;
	hammer2_xop_seek_t	xop_seek;	/* Linux */
};

/*
 * flags to hammer2_xop_collect().
 */
#define HAMMER2_XOP_COLLECT_NOWAIT	0x00000001
#define HAMMER2_XOP_COLLECT_WAITALL	0x00000002

/*
 * flags to hammer2_xop_alloc().
 *
 * MODIFYING	- This is a modifying transaction, allocate a mtid.
 */
#define HAMMER2_XOP_MODIFYING		0x00000001
#define HAMMER2_XOP_STRATEGY		0x00000002
#define HAMMER2_XOP_INODE_STOP		0x00000004
#define HAMMER2_XOP_VOLHDR		0x00000008
#define HAMMER2_XOP_FSSYNC		0x00000010
#define HAMMER2_XOP_ORDERHOLD		0x00000020	/* Linux: frontend releases */
#define HAMMER2_XOP_ORDERED		0x00000040	/* Linux: frontend holds it */
#define HAMMER2_XOP_NAMES_STOP		0x00000080	/* Linux: HAMMER2_FLUSH_NAMES_STOP */
#define HAMMER2_XOP_OWN			0x00000100	/* Linux: counted by hammer2_own_enter() */

/*
 * Block device management structure.
 *
 * Linux: the device is a `struct file` from bdev_file_open_by_path(),
 * whose f_mapping is the page cache the DIO layer reads through.  The
 * name devvp is kept because the core and every port spell it so.
 */
struct hammer2_devvp {
	TAILQ_ENTRY(hammer2_devvp) entry;
	struct file		*bdev_file;	/* Linux: was struct vnode *devvp */
	char			*path;		/* device path */
	dev_t			devno;		/* Linux: was devvp->v_rdev */
	int			open;		/* 1 if bdev_file open */
	struct file_ra_state	ra;		/* Linux: for the DIO layer's read-ahead */
	errseq_t		wb_err;		/* Linux: the device mapping's errors already reported */
};

typedef struct hammer2_devvp hammer2_devvp_t;

/*
 * Volume management structure.
 */
struct hammer2_volume {
	hammer2_devvp_t		*dev;		/* device management */
	hammer2_off_t		offset;		/* offset within volumes */
	hammer2_off_t		size;		/* volume size */
	int			id;		/* volume id */
};

typedef struct hammer2_volume hammer2_volume_t;

/*
 * I/O stat structure.
 */
struct hammer2_iostat_unit {
	unsigned long		count;
	unsigned long		bytes;
};

typedef struct hammer2_iostat_unit hammer2_iostat_unit_t;

struct hammer2_iostat {
	hammer2_iostat_unit_t	inode;
	hammer2_iostat_unit_t	indirect;
	hammer2_iostat_unit_t	data;
	hammer2_iostat_unit_t	dirent;
	hammer2_iostat_unit_t	freemap_node;
	hammer2_iostat_unit_t	freemap_leaf;
	hammer2_iostat_unit_t	freemap;
	hammer2_iostat_unit_t	volume;
};

typedef struct hammer2_iostat hammer2_iostat_t;

/*
 * Global (per partition) management structure, represents a hard block
 * device.  Typically referenced by hammer2_chain structures when applicable.
 *
 * Note that a single hammer2_dev can be indirectly tied to multiple system
 * mount points.  There is no direct relationship.  System mounts are
 * per-cluster-id, not per-block-device, and a single hard mount might contain
 * many PFSs.
 */
/*
 * XXX Linux: a DMSG_SPAN_PROTO_2 span received from the peer, listed
 * while its LNK_SPAN transaction is open; stage 1 of the cluster
 * protocol note, which stage 2 registers as a remote element.
 */
struct hammer2_span {
	TAILQ_ENTRY(hammer2_span) entry;
	struct kdmsg_state	*state;
	struct uuid		peer_id;	/* the peer PFS's cluster id */
	struct uuid		pfs_id;
	uint8_t			pfs_type;
	uint8_t			tried;		/* registration attempted */
	uint8_t			slotted;	/* registered as an element */
	char			pfs_label[DMSG_LABEL_SIZE];
	char			peer_label[DMSG_LABEL_SIZE];	/* the PFS's name */
};

TAILQ_HEAD(hammer2_span_list, hammer2_span);

/*
 * XXX Linux: what a link proved, installed at the descriptor swap and read
 * under link_spin by every check of stage 5.5 of the cluster note.  Zeroed,
 * as the device is allocated, it proved nothing and admits nothing; a
 * plaintext link admits as before; a PSK link admits the cluster ids its
 * intake bound to the key the handshake reported.
 */
#define HAMMER2_LINK_REC_NOTHING	0
#define HAMMER2_LINK_REC_PLAIN		1
#define HAMMER2_LINK_REC_PSK		2

struct hammer2_link_rec {
	int			mode;
	int			serial;		/* the key the link proved */
	int			nclid;
	struct uuid		clid[HAMMER2_LINK_TLS_MAXBIND];
};

/*
 * XXX Linux: one connection to one other member.  Upstream's device has one
 * iocom, whose other end is a daemon that meshes; here the other end is the
 * member itself, so a device has one of these per member it is linked to
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 17).  The key a link proved names
 * its entry, a plaintext link being the key 0 (hammer2_link_peer()).  The
 * entries are set up with the device's iocom and go with it.
 */
#define HAMMER2_MAXPEERS	(HAMMER2_MAXCLUSTER - 1)

typedef struct hammer2_peer {
	struct hammer2_dev	*hmp;
	kdmsg_iocom_t		iocom;		/* handle is this entry */
	struct hammer2_span_list spanq;		/* the peer's PROTO_2 spans */
	int			nspans;		/* entries on spanq */
	hammer2_spin_t		span_spin;	/* spanq, nspans */
	struct hammer2_remote	*remote;	/* the HM2 XOP API server */
	struct hammer2_link_rec	link_rec;	/* hmp->link_spin: what the link proved */
	struct hammer2_link_rec	link_next;	/* staged for the swap */
} hammer2_peer_t;

/*
 * Linux: the voter's promises (doc/LEASE_PROTOCOL_DESIGN.md, section 8),
 * one a cluster: no term above term of clid is granted before w has passed
 * since at.  A renewal and a grant this member served set it, whichever
 * link carried them, and a link's end leaves it; it goes with the device.
 * It names the member it was made to, whose released record alone ends it.
 * The device's setup is a promise for any term (opened), since a renewal
 * before a reload is forgotten.
 */
struct hammer2_promise {
	struct uuid		clid;
	struct uuid		fsid;		/* the holder's element */
	uint32_t		term;		/* lowered by hammer2_lease_follow() alone */
	int			kind;		/* HAMMER2_LEASE_PROMISE_*, 0 unused */
	int			granted;	/* this member granted term to fsid */
	unsigned long		at;		/* 0 none */
	unsigned long		w;
};

struct hammer2_promises {
	spinlock_t		lock;		/* every field */
	struct hammer2_promise	p[HAMMER2_COPYID_COUNT];	/* every cluster has a row */
	unsigned long		opened;		/* the device's setup, never 0 */
	unsigned long		opened_w;
	uint32_t		opened_term;	/* the highest term on its media then */
};

/* Linux: the writes of one generation still out (hammer2_direct_wait()) */
struct hammer2_sent {
	atomic_t		count;
	wait_queue_head_t	wq;
	struct hammer2_dev	*hmp;
};

typedef STRUCT_KFIFO(u64, 4096) hammer2_places_t;	/* Linux: of blocks */

struct hammer2_dev {
	TAILQ_ENTRY(hammer2_dev) mntentry;	/* hammer2_mntlist */
	int			wrerror;	/* Linux: a write to a volume failed, no header after it */
	int			pfsdel_owed;	/* Linux: PFS in no list whose unlink was refused */
	atomic_t		wr_inflight;	/* Linux: port writers outside the VFS, hammer2_pfs_wbegin() */
	wait_queue_head_t	wr_wq;		/* Linux: ->freeze_fs waits on wr_inflight */
	hammer2_devvp_list_t	devvp_list;	/* list of devices including *bdev_file */
	hammer2_io_hash_t	iohash[HAMMER2_IOHASH_SIZE];
	struct malloc_type	*mmsg;
	hammer2_peer_t		peers[HAMMER2_MAXPEERS]; /* XXX Linux: was iocom */
	struct hammer2_promises	promise;	/* Linux: the voter's */
	struct hammer2_rconn	*rconn;		/* XXX Linux: set on a connection device */
	struct list_head	links;		/* XXX Linux: the pending link attempts */
	int			nlinks;		/* XXX Linux: entries on links */
	hammer2_spin_t		link_spin;	/* XXX Linux: links, each attempt's fields */
	hammer2_mtx_t		link_mtx;	/* XXX Linux: intakes and teardown */
	struct delayed_work	link_work;	/* XXX Linux: runs the reconnect tail */
	hammer2_pfs_t		*spmp;		/* super-root pmp for transactions */
	struct file		*bdev_file;	/* Linux: root volume; was devvp */
	struct backing_dev_info	*bdi;		/* Linux: every PFS sb's s_bdi */
	struct list_head	bdi_users;	/* Linux: hammer2_bdiuse, RCU */
	hammer2_chain_t		vchain;		/* anchor chain (topology) */
	hammer2_chain_t		fchain;		/* anchor chain (freemap) */
	hammer2_volume_data_t	voldata;
	hammer2_volume_data_t	volsync;	/* synchronized voldata */
	/*
	 * Linux: which copyinfo rows voldata, volsync and each header on the
	 * media hold, raised by hammer2_voldata_modify().  0 is not known.
	 */
	uint64_t		volrow_gen;
	uint64_t		volsync_gen;
	uint64_t		volhdr_gen[HAMMER2_NUM_VOLHDRS];
	struct folio		*volhdr_folio[HAMMER2_NUM_VOLHDRS]; /* Linux: hammer2_volhdr_hold() */
	uint64_t		volmid_gen;	/* Linux: the rows volmid_crc is of */
	uint32_t		volmid_crc;	/* Linux: hammer2_volhdr_icrc() */
	uint32_t		volmid_shift[32];	/* Linux */
	hammer2_volume_t	volumes[HAMMER2_MAX_VOLUMES]; /* list of volumes */
	hammer2_off_t		total_size;	/* total size of volumes */
	uint32_t		hflags;		/* HMNT2 flags applicable to device */
	int			rdonly;		/* read-only mount */
	int			mount_count;	/* number of actively mounted PFSs */
	int			nvolumes;	/* total number of volumes */
	int			volhdrno;	/* last volhdrno written */
	int			iofree_count;
	int			iobuf_count;	/* Linux: dios in the port's own buffer */
	struct list_lru		keep;		/* Linux: hammer2_chain_keepable() */
	struct list_lru		iokeep;		/* Linux: hammer2_io_keepable() */
	struct shrinker		*keep_shrinker;	/* Linux: NULL, nothing is kept */
	spinlock_t		direct_spin;	/* Linux: direct_gen and joining it */
	int			direct_gen;	/* Linux: see hammer2_direct_wait() */
	struct hammer2_sent	direct_out[3];	/* the last: no commit waits */
	spinlock_t		direct_fifo_spin;	/* Linux */
	hammer2_places_t	direct_fifo;	/* see hammer2_write_send() */
	hammer2_places_t	sync_fifo;	/* see hammer2_sync_send() */
	u64			send_places[128];	/* (direct_send) */
	unsigned long		direct_send;	/* Linux: bit 0, one at a time */
	wait_queue_head_t	direct_room;	/* Linux: see hammer2_write_room() */
	int			direct_low;	/* Linux: blocks out that end its wait */
	spinlock_t		rate_spin;	/* Linux: the two readings of the speed */
	unsigned long		rate_when;	/* Linux: see hammer2_dev_rate() */
	unsigned long		rate_sectors;
	unsigned long		rate;		/* blocks a second */
	unsigned long		fsync_last;	/* Linux: jiffies, of any PFS on it */
	unsigned long		busy_ticks;	/* Linux: see hammer2_dev_second() */
	unsigned long		busy_sectors;
	loff_t			busy_rate;	/* bytes a second */
	atomic_t		direct_copies;	/* of them, from a copy */
	wait_queue_head_t	direct_wq;
	struct mutex		direct_lk;	/* Linux: one wait at a time */
	struct llist_head	direct_done;
	struct work_struct	direct_work;
	int			io_iterator;
	hammer2_lk_t		vollk;		/* lockmgr lock */
	hammer2_lk_t		bulklk;		/* bulkfree operation lock */
	u_int			flush_failed;	/* XXX Linux: lever 2's latch */
	u_int			volflush_errors; /* XXX Linux: volume steps that failed */
	u_int			volhdrs_written; /* Linux */
	struct hammer2_savelog	*savelog;	/* Linux: hammer2_savelog.c */
	bool			smallblocks;	/* Linux: hammer2_write_pieces() */
#if defined(HAMMER2_LOCKDEBUG)
	u_int			dbg_latch_hook;	/* Linux: sync_veto_hook 5 */
#endif
	hammer2_lk_t		bflk;		/* bulk-free manual function lock */
	int			freemap_relaxed;
	hammer2_off_t		free_reserved;	/* nominal free reserved */
	hammer2_off_t		heur_freemap[HAMMER2_FREEMAP_HEUR_SIZE];
	hammer2_ahead_t		ahead[HAMMER2_AHEAD_SLOTS]; /* Linux */
	atomic64_t		ahead_free;	/* Linux: not in allocator_free */
	int			ahead_on;	/* Linux: set by the recovery */
	/* XXX Linux: HAMMER2_DEDUP_HEUR_SIZE of them, made at the first write */
	hammer2_dedup_t		*heur_dedup;
	uint8_t			*heur_mark;	/* Linux: as many, behind them */
	hammer2_iostat_t	iostat_read;	/* read I/O stat */
	hammer2_iostat_t	iostat_write;	/* write I/O stat */
};

/*
 * Per-cluster management structure.  This structure will be tied to a
 * system mount point if the system is mounting the PFS.
 *
 * This structure is also used to represent the super-root that hangs off
 * of a hard mount point.  The super-root is not really a cluster element.
 * In this case the spmp_hmp field will be non-NULL.  It's just easier to do
 * this than to special case super-root manipulation in the hammer2_chain*
 * code as being only hammer2_dev-related.
 *
 * WARNING! The chains making up pfs->iroot's cluster are accounted for in
 *	    hammer2_dev->mount_count when the pfs is associated with a mount
 *	    point.
 */

/*
 * A worker thread.  DragonFly keeps one of these per thread and hangs the
 * pending XOPs off it, so a remaster or freeze request is a flag on a
 * structure that already exists rather than a message.  Carried whole
 * from upstream's hammer2.h, and declared here, before the PFS, for the
 * reason upstream declares it there: the PFS holds its sync threads by
 * value.  The flag word is also the wait channel, as it is upstream;
 * tsleep() and wakeup() in hammer2_os.h make any address one.
 */
#define HAMMER2_SYNC_RESCAN_MAX	64	/* XXX Linux: see rescan below */
#define HAMMER2_SYNC_NARROW_MAX	64	/* XXX Linux: see narrow below */
struct hammer2_thread {
	struct hammer2_pfs	*pmp;
	struct hammer2_dev	*hmp;
	hammer2_xop_list_t	xopq;
	thread_t		td;
	uint32_t		flags;
	int			clindex;	/* cluster element index */
	int			repidx;
	char			*scratch;	/* MAXPHYS */
	/*
	 * XXX Linux: the snapshot pass's previous cut, the transaction id of
	 * the snapshot the pass before this one read, 0 before the first.  A
	 * slave key absent from this pass's snapshot is destroyed only if it
	 * predates that cut: writers are not interlocked against a flush
	 * here, so a key written while a snapshot's flush walked its tree can
	 * be missing from it with an id below the flushed maximum, and would
	 * have been flushed into the next.  See hammer2_sync_slaves().
	 */
	hammer2_tid_t		snap_cut;
	/*
	 * XXX Linux: lever 2's last verified generation (doc/SYNC_DESIGN.md,
	 * the amendment of 2026-11-01, items 2 and 4), adopted by a verified
	 * snapshot pass whose candidate no leg refused, with the attachment
	 * instances of the source slot and of this thread's own at that
	 * pass.  0 is none: the thread's start, or either slot attached
	 * again since.
	 */
	hammer2_tid_t		last_gen;
	uint64_t		last_att_src;
	uint64_t		last_att_slv;
	errseq_t		commit_seen;	/* Linux: a lease replica's commit's cursor on pmp->fsync_err */
	/*
	 * Linux: P3, the promotion's rollback (doc/LEASE_PROTOCOL_DESIGN.md,
	 * section 11; row 8).  While p3 is set the pass's source is the
	 * element's own target and its compare treats an element chain at or
	 * above p3_cut, the recorded cut, as different from its source, with
	 * every keep arm off.  Set and cleared by hammer2_sync_pass_p3().
	 * Rule 2 (section 7, row 8) is the same compare against the holder,
	 * which hammer2_sync_pass_snap() sets for a demoted holder's first
	 * round.  With p3_missed a term may have passed between the data
	 * term and the source's, whose holder left the line at a cut nobody
	 * here knows, so a leaf below p3_cut is compared by its content too.
	 */
	int			p3;		/* 2 a rollback, 1 rule 2 */
	int			p3_missed;
	int			lock_busy;	/* hammer2_mntlk not had: no poll */
	hammer2_tid_t		p3_cut;
	/*
	 * Linux: the birth time of the master a SLAVE's compare by content went
	 * through with, its mark not set yet: the passes from there go by ids,
	 * each over every inode, and the first one verified sets the mark.
	 */
	uint64_t		born_done;
#if defined(HAMMER2_LOCKDEBUG)
	int			dbg_nverified;	/* Linux: verified snapshot passes, the instrument's */
	hammer2_key_t		dbg_range_beg;	/* Linux: sync_prune_alter's range */
	hammer2_key_t		dbg_range_end;
	int			dbg_range_set;
#endif
	/*
	 * XXX Linux: the inodes whose last scan kept or failed a key, which
	 * the next pass scans whether or not their tids agree.  The pass
	 * stamps an inode's tid only after a clean scan, but the flush raises
	 * a parent's tid to the newest child it writes back (hammer2_flush.c,
	 * the blockref update), so a block replaced beside one kept left the
	 * slave's inode at the master's tid with the kept block still under
	 * it, and no later pass looked: measured 2026-10-18, three blocks of a
	 * file rewritten shorter kept on the slave for good.  A set that
	 * overflows asks the next pass to compare every inode.  Kept across
	 * the thread's restarts, since a stale entry costs one scan.  See
	 * hammer2_sync_slaves().
	 *
	 * An entry speaks to the passes after the one that noted it, never to
	 * that pass's own root rescan: the pass holds one snapshot, so a scan
	 * of the inode within it keeps the same key again.  Measured 2026-10-19
	 * without the pass number: a kept key deferred its directory on every
	 * root rescan of its pass, 176763 root rescans and 1060910 stamps of
	 * the directory in one run, and no pass ended
	 * (cluster-run-20261019-011005).
	 */
	hammer2_key_t		rescan[HAMMER2_SYNC_RESCAN_MAX];
	int			rescan_noted[HAMMER2_SYNC_RESCAN_MAX]; /* pass */
	int			nrescan;
	int			rescan_pass;	/* counts hammer2_sync_pass() */
	int			rescan_all;	/* the set overflowed */
	int			rescan_now;	/* this pass compares every inode */
	/*
	 * XXX Linux: the passes still owed to a bit of hammer2_pfs.slave_missed.
	 * They keep nothing for being newer than the master's unless it was
	 * written at or after snap_cut: what the master refused is newer on
	 * the slave.  Two, since snap_cut is the pass before's, and the first
	 * is what moves it past the change.
	 */
	int			missed;
	/*
	 * XXX Linux: the highest PFS-root key this pass deferred.  Every inode
	 * is a child of the root, and a deferred one is stamped by its own
	 * scan, so a root rescan under rescan_now deferring every agreeing
	 * inode again never ended; it defers only above this key.
	 */
	hammer2_key_t		rescan_upto;
	/*
	 * XXX Linux: the source element, plus one, whose snapshot the last
	 * pass could not delete because hammer2_mntlk was held; 0 when none.
	 * An unmount that held it deletes the snapshot itself, see
	 * hammer2_sync_snap_cleanup(), and after any other holder the next
	 * pass does, ahead of its test for a source, so with the link down
	 * as well.  snap_clid is that snapshot's own cluster id, by which
	 * both find it: a remote source's is on a connection device, which
	 * the source's slot no longer names once the link has ended or been
	 * made again, and its name is the same for every pass.
	 */
	int			snap_left;
	struct uuid		snap_clid;	/* Linux */
	/*
	 * XXX Linux: the idle test of hammer2_sync_pass_snap(): the master
	 * element's root blockset and the root meta fields the PFSROOT arm
	 * copies, as the snapshot of the last verified pass held them.  The
	 * flush rewrites that blockset for any change it writes back under
	 * the root (hammer2_flush.c, pfs_iroot_blocksets) and nothing else
	 * does, so an equal blockset and equal fields mean no snapshot and no
	 * scan.  The root's own modify_tid cannot be the test: every snapshot
	 * writes pfs_lsnap_tid on the master root, and the next inode sync
	 * stamps the root chain anew.
	 */
	hammer2_blockset_t	last_blockset;
	hammer2_inode_meta_t	last_meta;
	int		hinted;		/* Linux: a lease holder waits on an answer to its hint */
	/*
	 * XXX Linux: the target snapshot, <name>.h2sync-tgt on this element's
	 * device: the slave as it was before the first pass after a verified
	 * one, kept until a pass verifies and deleted then, kept across a
	 * failed or interrupted pass, a crash and an unmount.  tgt_left is a
	 * delete of it that an unmount's lock refused, for
	 * hammer2_sync_snap_cleanup().  A lease replica's verdict takes the
	 * next one itself (hammer2_sync_tgt_next()).
	 */
	int			tgt_valid;
	int			tgt_left;
	/*
	 * XXX Linux: lever 2's audit (doc/SYNC_DESIGN.md, "Backstops and
	 * S5").  Verifications since the last whose last round was unpruned
	 * that were pruned; off a lease replica they keep the target, and the
	 * sync_prune_k-th is audited.  whole_term is one more than the lease
	 * term in this element's rows at its last unpruned verification, 0
	 * for none this thread: a lease replica prunes only in that term
	 * (doc/LEASE_PROTOCOL_DESIGN.md, section 7).
	 */
	int			pruned_since;
	uint64_t		whole_term;
	/*
	 * Linux: where a lease replica's next audit begins.  A save waits for
	 * the pass, so there an audit is one piece of the root's scan, and the
	 * audits go round the tree.
	 */
	hammer2_key_t		audit_key;
	hammer2_tid_t		have_tid;	/* Linux: the last verified cut, less one */
	/*
	 * XXX Linux: 1b of doc/SYNC_DESIGN.md.  The PFS-root keys a snapshot
	 * round replaced, inserted, destroyed or deferred, recorded in the set
	 * narrow_rec names while the next round reads the other; a round whose
	 * keys do not fit sets narrow_over, and the round after it is the
	 * carried one.
	 */
	hammer2_key_t		narrow[2][HAMMER2_SYNC_NARROW_MAX];
	int			nnarrow[2];
	int			narrow_rec;
	int			narrow_over;
};
typedef struct hammer2_thread	hammer2_thread_t;

#define HAMMER2_THREAD_UNMOUNTING	0x0001	/* unmount request */
#define HAMMER2_THREAD_DEV		0x0002	/* related to dev, not pfs */
#define HAMMER2_THREAD_WAITING		0x0004	/* thread in idle tsleep */
#define HAMMER2_THREAD_REMASTER		0x0008	/* remaster request */
#define HAMMER2_THREAD_STOP		0x0010	/* exit request */
#define HAMMER2_THREAD_FREEZE		0x0020	/* force idle */
#define HAMMER2_THREAD_FROZEN		0x0040	/* thread is frozen */
#define HAMMER2_THREAD_XOPQ		0x0080	/* work pending */
#define HAMMER2_THREAD_STOPPED		0x0100	/* thread has stopped */
#define HAMMER2_THREAD_UNFREEZE		0x0200	/* resume */
#define HAMMER2_THREAD_HINT		0x0400	/* Linux: one more pass, a holder asks */

/*
 * Linux: a lease holder's newest credit from one other member, named by its
 * element's pfs_fsid (doc/LEASE_PROTOCOL_DESIGN.md, sections 5 and 6): the
 * fsync tickets the verified snapshot's sync took, the term and cut the
 * member recorded, and the snapshot's root, its blockset and the fields no
 * blockset names; and F1, that member's room against the holder's then.
 */
struct hammer2_lease_ack {
	struct uuid		fsid;
	int			serial;		/* its link's key, 0 none */
	uint32_t		term;		/* 0 an unused entry */
	int			cl;		/* the element the snapshot was of */
	int			level;		/* the tree this member released */
	uint64_t		ticket;
	uint64_t		cut;
	hammer2_blockset_t	blockset;
	hammer2_inode_meta_t	meta;
	int64_t			fdelta;		/* the holder's free less the member's */
	hammer2_off_t		freserved;	/* the member's reserve, 0 no figure */
	uint32_t		fterm;		/* the term that figure came in */
};

#define HAMMER2_SYNC_THREADS_MAX	16	/* Linux: of a sync, the caller one of them */

struct hammer2_pfs {
	TAILQ_ENTRY(hammer2_pfs) mntentry;	/* hammer2_pfslist */
	struct hlist_node	clid_node;	/* Linux: hammer2_pfshash */
	hammer2_spin_t          blockset_spin;
	/*
	 * Linux: four groups below start a cache line.  Every change writes
	 * the list lock, the transaction count, and the ids and lists from
	 * modify_tid on; every call, a read too, reads what lies between them.
	 */
	hammer2_xspin_t		list_spin ____cacheline_aligned_in_smp;
	hammer2_lk_t		trans_lock;	/* XXX temporary */
	hammer2_lkc_t		trans_cv;
	struct super_block	*mp ____cacheline_aligned_in_smp; /* Linux: was struct mount * */
	hammer2_devvp_list_t	sbdev_list;	/* Linux: this mount's claims on its devices */
	struct uuid		pfs_clid;
	hammer2_trans_t		trans ____cacheline_aligned_in_smp;
	hammer2_inode_t		*iroot ____cacheline_aligned_in_smp; /* PFS root inode */
	hammer2_dev_t		*spmp_hmp;	/* only if super-root pmp */
	hammer2_dev_t		*force_local;	/* only if 'local' mount */
	hammer2_dev_t		*pfs_hmps[HAMMER2_MAXCLUSTER];
	uint64_t		pfs_attach[HAMMER2_MAXCLUSTER]; /* XXX Linux: see hammer2_attach_seq */
#if defined(HAMMER2_LOCKDEBUG)
	struct task_struct	*nofront_exempt; /* Linux: sync_slave_nofront */
#endif
	char			*pfs_names[HAMMER2_MAXCLUSTER];
	uint8_t			pfs_types[HAMMER2_MAXCLUSTER];
	uint8_t			pfs_nmasters;	/* masters in this cluster */
	bool			remote_ever;	/* Linux: a slot was a connection's, ahead of the slot */
	struct hammer2_bdiuse	bdiuse[HAMMER2_MAXCLUSTER]; /* Linux */
	/*
	 * XXX Linux: the slots hammer2_remote_detach() has cleared on this PFS,
	 * under the root's cluster_spin; read by the synchronization pass's
	 * narrowed verify round, 1b of doc/SYNC_DESIGN.md.
	 */
	unsigned int		remote_detaches;
	/*
	 * XXX Linux: modifying XOPs run on a SLAVE element of this PFS, at
	 * their start and after their retire, flushes and chain syncs
	 * excepted; read by the synchronization pass's audit round, which a
	 * frontend write to the slave voids (hammer2_xop_start_except()).
	 */
	unsigned int		slave_front_start;
	unsigned int		slave_front_done;
	/*
	 * XXX Linux: a bit for each SLAVE element that was given a change some
	 * elements made and some failed, whichever it did.  The inode's chain
	 * sync stamps all with one transaction id, so no pass that trusts equal
	 * ids finds the difference: the element's thread takes the bit and
	 * compares every inode (hammer2_thread.missed).  Memory only.
	 */
	uint32_t		slave_missed;
	/*
	 * XXX Linux: synchronization passes reading this PFS as their source
	 * snapshot.  Raised under hammer2_mntlk by the pass that took the
	 * snapshot and dropped ahead of that pass's own delete of it; while
	 * it stands hammer2_pfs_delete_byname() answers EBUSY, as it does
	 * for a mounted PFS.
	 */
	int			pass_hold;
	hammer2_thread_t	sync_thrs[HAMMER2_MAXCLUSTER];
	hammer2_blockset_t	pfs_iroot_blocksets[HAMMER2_MAXCLUSTER];
	int			flags;		/* for HAMMER2_PMPF_xxx */
	int			rdonly;		/* read-only mount */
	int			free_ticks;	/* free_* calculations */
	hammer2_off_t		free_reserved;
	hammer2_off_t		free_nominal;
	atomic_t		data_gen;	/* Linux: data blocks made, moved or deleted, see hammer2_ra_place() */
	hammer2_key_t		inum_clear;	/* Linux: no inode in the index from here to the end of its run */
	unsigned int		inum_gen;	/* Linux: elements joined and left, list_spin */
	hammer2_tid_t		modify_tid ____cacheline_aligned_in_smp; /* modify transaction id */
	hammer2_tid_t		inode_tid;	/* inode allocator */
	hammer2_inoq_head_t	syncq;		/* SYNCQ flagged inodes */
	hammer2_depq_head_t	depq;		/* SIDEQ flagged inodes */
	struct hammer2_soloq __percpu *soloq;	/* Linux: and the SOLO ones, NULL without memory for it */
	long			sideq_count;	/* total inodes on depq */
	long			sync_owed;	/* Linux: inodes the last sync could not write for want of room */
	int			sync_short;	/* Linux: that sync, or an unmount's, commits nothing */
	int			root_names;	/* Linux: the root's own table has lost or gained a name since the last sync of its group */
	struct hammer2_savelog	*savelog;	/* Linux: the device's, hammer2_savelog.c */
	struct rw_semaphore	save_gate;	/* Linux: a commit of this PFS, or savers */
	struct delayed_work	reap_work;	/* Linux: hammer2_reap_work() */
	atomic_t		reap_seen;	/* Linux: removed inodes, counted */
	uint64_t		reap_when;	/* Linux: the last START of them, ns */
	bool			reap_fast;	/* Linux: and they came quickly */
	uint64_t		save_base;	/* Linux: what a record lies on, 0 not known */
	uint64_t		save_last;	/* Linux: the last one known */
	atomic_t		save_files;	/* Linux: HAMMER2_INODE_LOGGED inodes */
	int			save_lost;	/* Linux: the log alone has what one holds */
	unsigned long		index_busy;	/* Linux: bit 0, hammer2_index_flush() */
	long			sync_queued;	/* Linux: inodes of the sync that runs */
	struct percpu_counter	inmem_dirty_chains;	/* XXX Linux: upstream's, dropped by the BSD ports */
	int			memory_waiting;	/* Linux: HAMMER2_DIRTYCHAIN_WAITING */
	hammer2_lkc_t		memory_cv ____cacheline_aligned_in_smp;	/* Linux: the wakeup for hammer2_pfs_memory_wait() */
	struct delayed_work	sync_work;	/* Linux: the syncer, trigger_syncer() upstream */
	struct work_struct	save_work;	/* Linux: see hammer2_save_wait() */
	struct hammer2_sync_writers {	/* Linux: see hammer2_sync_writers() */
		struct hammer2_sync_writer {
			struct work_struct	work;
			struct hammer2_pfs	*pmp;
		} work[HAMMER2_SYNC_THREADS_MAX - 1];
		int			on;	/* list_spin has all of these */
		int			ending;
		bool			begun;
		long			left;
		hammer2_inode_t		*last;
	} writers;
	int			sync_asked;	/* Linux: see hammer2_sync_ask() */
	int			sync_own;	/* Linux: the syncer's; 2: work waits */
	unsigned long		fsync_last;	/* Linux: jiffies of the last fsync(2) */
	unsigned long		sync_next;	/* Linux: jiffies of the syncer's own round */
	atomic_t		sync_ahead;	/* Linux: syncs of all, see hammer2_sync_hold() */
	int			sync_far;	/* Linux: a file grew far past its last sync */
	atomic_t		sync_user;	/* Linux: users' syncs at work */
	atomic_t		sync_push;	/* Linux: the port's own first passes */
	atomic64_t		grown;		/* Linux: its files' */
	atomic64_t		grown_wrote;	/* Linux: see hammer2_save_wait() */
	int			sync_first;	/* Linux: a user's sync is in its first */
	atomic_t		sync_gen;	/* Linux: counts their beginnings */
	atomic_long_t		sync_slot;	/* Linux: when the next slowed write may end */
	hammer2_lk_t		fsync_lock;	/* Linux: one fsync commit at a time */
	atomic64_t		fsync_ticket;	/* Linux: fsyncs ready for a commit */
	atomic64_t		fsync_done;	/* Linux: tickets the last commit covered */
	int			fsync_all;	/* Linux: a ticket wants more than its group */
	hammer2_xspin_t		fsync_spin;	/* Linux: the tickets, fsync_all and the next two */
	int			fsync_led;	/* Linux: commit fsync_next has its leader */
	unsigned int		fsync_next;	/* Linux: the commit a caller joins */
	unsigned int		fsync_ended;	/* Linux: the last one that ended */
	wait_queue_head_t	fsync_lead;	/* Linux: the next one's leader */
	wait_queue_head_t	fsync_fill;	/* Linux: and while it waits for more, hammer2_fsync_gather() */
	uint64_t		fsync_gather;	/* Linux: the ticket it waits for, or 0 */
	uint64_t		fsync_expect;	/* Linux: what the last commit's savers will have reached; this and the next three are the leader's */
	uint64_t		fsync_until;	/* Linux: the longest wait for it, a time in ns */
	unsigned int		fsync_skip;	/* Linux: commits that wait for nobody */
	unsigned int		fsync_missed;	/* Linux: rises where the savers do not come */
	wait_queue_head_t	fsync_wq[2];	/* Linux: the others of an even and of an odd one */
	errseq_t		fsync_err;	/* Linux: write errors as ->fsync reads them */
	unsigned int		lease_electing;	/* Linux: the running election's ticket, under hammer2_mntlk */
	uint32_t		lease_holder;	/* Linux: the term this mount holds or is taking, 0 if none; under hammer2_mntlk */
	uint32_t		lease_replica;	/* Linux: a lease member mounted read-only, its frontend reading the holder's element alone (R1); under hammer2_mntlk */
	int			own_ok;		/* Linux: a replica's own element is what its source had (hammer2_own_enter()) */
	atomic_t		own_users;	/* Linux: reads of it in flight */
	struct hammer2_lease_clock *lease_clock;	/* Linux: the holder's renewal anchors, published for the reader thread and the frontend; under hammer2_mntlk */
	atomic_t		cache_gen ____cacheline_aligned_in_smp;	/* Linux: moves when what is in memory may be older than another host's, see hammer2_inode_revalidate() */
	bool			sums_seen;	/* Linux: a block had page sums: look for them, see hammer2_block_folio() */
	int			cache_anymap;	/* Linux: a file of it was mapped in this mount or an earlier one */
	unsigned int		cache_mapped;	/* Linux: the cache_gen mapped files were last read again at */
	unsigned int		cache_own;	/* Linux: what was read before this one may be a lost term's */
	int			lease_down;	/* Linux: the holder's shutdown state, set once by cmpxchg when its bound passed, without hammer2_mntlk, and cleared at the unmount */
	unsigned int		lease_grants;	/* Linux: terms granted since the mount, to another member or to itself; under hammer2_mntlk */
	int			lease_granted;	/* Linux: the key serial of the link this member last granted a term on */
	int			lease_need;	/* Linux: how many other members' credits and renewals the term rests on; under hammer2_mntlk */
	uint64_t		lease_hinted;	/* Linux: the fsync tickets taken before the last hint sent */
	uint64_t		lease_acked;	/* Linux: the fsync tickets lease_need members' VERIFIED cover; written under hammer2_mntlk and blockset_spin */
	uint32_t		lease_ack_seq;	/* Linux: moves with every credit; as lease_acked */
	struct hammer2_lease_ack lease_acks[HAMMER2_MAXPEERS];	/* Linux: under blockset_spin */
	wait_queue_head_t	lease_ack_wq;	/* Linux: fsyncs waiting on a credit or a term change */
	int			tgt_touched;	/* Linux: a pass has written the element since its target; under hammer2_mntlk */
	unsigned int		lease_p3;	/* Linux: P3 asked of slot lease_p3_idx's thread by this election ticket, 0 none; under hammer2_mntlk */
	int			lease_p3_idx;
	unsigned int		lease_p3_done;	/* Linux: the ticket the thread last answered, released after lease_p3_verdict */
	int			lease_p3_verdict;	/* Linux: 0 rolled back and verified, else an errno */
	/* XXX Linux: inumhash is the module's, 1.3 MB in each PFS upstream */
	atomic_t		inum_count;	/* Linux: this PFS's inodes in it */
};


#define HAMMER2_PMPF_SPMP	0x00000001
#define HAMMER2_PMPF_EMERG	0x00000002
#define HAMMER2_PMPF_ROOTREAD	0x00000004	/* Linux: iroot->meta read by a mount */
#define HAMMER2_PMPF_WAITING	0x10000000

#define HAMMER2_CHECK_NULL	0x00000001

/* Linux: s_fs_info and i_private are the VFS's private-pointer slots. */
#define MPTOPMP(sb)	((hammer2_pfs_t *)(sb)->s_fs_info)
#define VTOI(inode)	((hammer2_inode_t *)(inode)->i_private)

extern struct hammer2_pfslist hammer2_pfslist;

extern hammer2_lk_t hammer2_mntlk;

extern int hammer2_debug;
extern int hammer2_sync_snapshot;	/* XXX Linux: see hammer2_synchro.c */
extern int hammer2_sync_walks;		/* XXX Linux: see hammer2_synchro.c */
extern int hammer2_sync_prune;		/* XXX Linux: see hammer2_synchro.c */
extern int hammer2_sync_prune_k;	/* XXX Linux */
extern int hammer2_sync_prune_missed;	/* XXX Linux */
extern int hammer2_remote_timeout_ms;	/* Linux: see hammer2_remote.c */
extern int hammer2_remote_unclosed_max;	/* Linux */
extern int hammer2_lease_ack_ms;	/* Linux */
extern int hammer2_lease_p3_ms;	/* Linux */
extern unsigned int hammer2_cluster_tls_timeout_ms; /* Linux: see hammer2_iocom.c */
extern int hammer2_cluster_tls_required;	/* Linux: see hammer2_iocom.c */
hammer2_dev_t *hammer2_pfs_bdev(hammer2_pfs_t *, int);	/* Linux */
hammer2_dev_t *hammer2_pfs_first_bdev(hammer2_pfs_t *);	/* Linux */
int hammer2_pfs_wbegin(hammer2_pfs_t *, hammer2_dev_t **);	/* Linux */
void hammer2_pfs_wend(hammer2_dev_t **);	/* Linux */
extern int hammer2_io_buf_only;		/* Linux */
extern int hammer2_cluster_meta_read;
extern int hammer2_cluster_data_read;
extern int hammer2_dedup_enable;
DECLARE_PER_CPU(int, hammer2_count_inode_allocated);	/* XXX Linux: was int */
DECLARE_PER_CPU(int, hammer2_count_chain_allocated);	/* XXX Linux: was int */
DECLARE_PER_CPU(int, hammer2_count_chain_modified);	/* XXX Linux: was int */
/* Linux: an object is counted on one CPU and may leave on another */
#define hammer2_count(c)	({ int cpu_, n_ = 0; for_each_possible_cpu(cpu_) n_ += per_cpu(c, cpu_); n_; })
extern uint64_t hammer2_attach_seq;	/* XXX Linux */
extern unsigned long hammer2_alloc_data_bytes;	/* Linux */
extern unsigned long hammer2_alloc_meta_bytes;	/* Linux */
extern unsigned long hammer2_data_rewrites;	/* Linux */
extern unsigned long hammer2_pieces_cut;	/* Linux */
extern unsigned long hammer2_own_reads;	/* Linux */
/*
 * Linux: the write path hashes each block before and after the core
 * reads it and counts a difference.  Two hashes a block, so the sample is
 * built on a kernel with lockdep or KASAN, where the runs that read the
 * count are taken, and on no other; there the parameter does not exist.
 */
#if defined(CONFIG_LOCKDEP) || defined(CONFIG_KASAN)
#define HAMMER2_FOLIO_SAMPLE
extern unsigned long hammer2_folio_changed;
#endif
extern unsigned long hammer2_io_large_folios;	/* Linux */
#if defined(HAMMER2_LOCKDEBUG)
extern int hammer2_fail_alloc_after;	/* Linux */
extern unsigned int hammer2_fail_alloc_dev;	/* Linux */
extern int hammer2_debug_hpanic;	/* Linux */
extern unsigned int hammer2_link_hold_ms;	/* Linux */
extern unsigned int hammer2_volconf_hold_ms;	/* Linux */
extern unsigned int hammer2_near_hold_ms;	/* Linux */
extern unsigned int hammer2_seek_hold_ms;	/* Linux */
extern unsigned int hammer2_iblock_hold_ms;	/* Linux */
extern unsigned int hammer2_place_hold_ms;	/* Linux */
extern unsigned int hammer2_piece_fail;	/* Linux */
extern unsigned int hammer2_pfsalloc_hold_ms;	/* Linux */
extern unsigned int hammer2_check_hold_ms;	/* Linux */
extern unsigned int hammer2_direct_hold_ms;	/* Linux */
extern unsigned int hammer2_wsize_hold_ms;	/* Linux */
extern unsigned int hammer2_writers_hold_ms;	/* Linux */
extern unsigned int hammer2_ahead_hold_ms;	/* Linux */
extern unsigned int hammer2_ahead_gap_ms;	/* Linux */
extern unsigned long hammer2_ahead_busy;	/* Linux */
extern unsigned long hammer2_sync_sends;	/* Linux */
extern unsigned long hammer2_index_flushes[2];	/* Linux */
extern unsigned long hammer2_root_left;	/* Linux */
extern unsigned long hammer2_gathers[2];	/* Linux */
extern unsigned long hammer2_reaped;	/* Linux */
extern unsigned long hammer2_flush_ones;	/* Linux */
extern unsigned int hammer2_write_hold_ms;	/* Linux */
extern unsigned int hammer2_noname_hold_ms;	/* Linux */
extern unsigned int hammer2_blockdirty_hold_ms;	/* Linux */
extern unsigned int hammer2_pfsalloc_walk_hold_ms;	/* Linux */
extern unsigned int hammer2_snapshot_hold_ms;	/* Linux */
extern unsigned int hammer2_snapreq_hold_ms;	/* Linux */
extern unsigned int hammer2_mapped_fail;	/* Linux */
extern unsigned int hammer2_snapdel_hold_ms;	/* Linux */
extern int hammer2_detach_late;	/* Linux */
extern int hammer2_snaps_leave;	/* Linux */
extern unsigned int hammer2_cdevfree_hold_ms;	/* Linux */
extern unsigned int hammer2_lease_persist_hold_ms;	/* Linux */
extern unsigned int hammer2_lease_elect_hold_ms;	/* Linux */
extern unsigned int hammer2_lease_p3_hold_ms;	/* Linux */
extern unsigned int hammer2_sync_level_hold_ms;	/* Linux */
extern unsigned int hammer2_own_hold_ms;	/* Linux */
extern int hammer2_lease_rec_lost;	/* Linux */
extern int hammer2_sync_round_hold_ms;	/* Linux */
extern unsigned int hammer2_lease_renew_hold_ms;	/* Linux */
extern unsigned int hammer2_dmsg_abort_hold_ms;	/* Linux */
extern unsigned int hammer2_rcall_open_hold_ms;	/* Linux */
extern unsigned int hammer2_rcall_write_hold_ms;	/* Linux */
extern unsigned int hammer2_reread_hold_ms;	/* Linux */
extern int hammer2_lease_plaintext;	/* Linux */
extern int hammer2_lease_verified_skew;	/* Linux */
extern int hammer2_lease_ack_off;	/* Linux */
extern int hammer2_lease_ack_idle_off;	/* Linux */
extern int hammer2_lease_hint_off;	/* Linux */
extern int hammer2_alloc_count;		/* Linux */
extern int hammer2_fail_alloc_count;	/* Linux */
extern int hammer2_sync_force_rescan;	/* Linux */
extern int hammer2_sync_fail_stamp;	/* Linux */
extern int hammer2_sync_collapse_parent;	/* Linux */
extern int hammer2_sync_interflush;	/* Linux */
extern int hammer2_sync_assert_cn;	/* Linux */
extern int hammer2_sync_narrow_alter;	/* Linux */
extern int hammer2_sync_veto_hook;	/* Linux */
extern int hammer2_sync_slave_nofront;	/* Linux */
extern int hammer2_sync_prune_alter;	/* Linux */
extern int hammer2_sync_prune_alter_raise;	/* Linux */
extern int hammer2_sync_prune_alter_held;	/* Linux */
extern int hammer2_sync_audit_hold_ms;	/* Linux */
extern int hammer2_sync_audit_early_ms;	/* Linux */
extern int hammer2_sync_scan_hold_ms;	/* Linux */
extern int hammer2_sync_live_defer_hold_ms;	/* Linux */
extern unsigned long long hammer2_sync_live_defer_inum;	/* Linux */
extern int hammer2_sync_stamp_hold_ms;	/* Linux */
extern int hammer2_sync_verdict_hold_ms;	/* Linux */
extern int hammer2_sync_lease_live;	/* Linux */
int hammer2_veto_hook_take(int, int, int);	/* Linux */
void hammer2_veto_hook_writer(int);	/* Linux */
extern unsigned int hammer2_xop_reruns;	/* Linux */
extern unsigned int hammer2_xop_withdrawn;	/* Linux */
void hammer2_chain_dump_live(void);	/* Linux */
void hammer2_debug_hold(unsigned int, const char *);	/* Linux */
#define HAMMER2_DEBUG_HOLD(ms, what)	hammer2_debug_hold(READ_ONCE(ms), (what))
void hammer2_debug_slot_hold(const struct hammer2_dev *, int);	/* Linux */
#define HAMMER2_DEBUG_SLOT_HOLD(hmp, i)	hammer2_debug_slot_hold((hmp), (i))
int hammer2_debug_cache_flush(int);	/* Linux */
#define HAMMER2_DEBUG_CACHE_FLUSH(site)	hammer2_debug_cache_flush(site)
void hammer2_debug_write_tid(hammer2_inode_t *, hammer2_tid_t *);	/* Linux */
#define HAMMER2_DEBUG_WRITE_TID(ip, tidp)	hammer2_debug_write_tid((ip), (tidp))
void hammer2_lease_fail_at(const char *, uint32_t);	/* Linux */
#define HAMMER2_LEASE_FAIL_AT(phase, want)	\
	hammer2_lease_fail_at((phase), (uint32_t)(want))	/* Linux */
#define HAMMER2_XOP_RERUN()	\
	__atomic_fetch_add(&hammer2_xop_reruns, 1, __ATOMIC_RELAXED)	/* Linux */
#else
#define HAMMER2_DEBUG_HOLD(ms, what)	((void)0)	/* Linux */
#define HAMMER2_DEBUG_SLOT_HOLD(hmp, i)	((void)0)	/* Linux */
#define HAMMER2_DEBUG_CACHE_FLUSH(site)	0	/* Linux */
#define HAMMER2_DEBUG_WRITE_TID(ip, tidp)	((void)0)	/* Linux */
#define HAMMER2_LEASE_FAIL_AT(phase, want)	((void)0)	/* Linux */
#define HAMMER2_XOP_RERUN()	((void)0)	/* Linux */
#endif
#if defined(HAMMER2_LOCKDEBUG) && defined(CONFIG_LOCKDEP)
void hammer2_inode_order_check(hammer2_chain_t *, hammer2_tid_t);	/* Linux */
#else
#define hammer2_inode_order_check(chain, mtid)	((void)(chain), (void)(mtid))	/* Linux */
#endif
DECLARE_PER_CPU(int, hammer2_count_dio_allocated);	/* XXX Linux: was int */
extern int hammer2_dio_limit;
extern int hammer2_bulkfree_tps;
extern int hammer2_limit_scan_depth;
extern int hammer2_limit_saved_chains;
extern long hammer2_limit_dirty_chains;
extern long hammer2_limit_dirty_inodes;
extern int hammer2_always_compress;

extern hammer2_xop_desc_t hammer2_ipcluster_desc;
extern hammer2_xop_desc_t hammer2_readdir_desc;
/* hammer2_vnops.c */
extern const struct dentry_operations hammer2_dentry_ops;	/* Linux */
extern const struct inode_operations hammer2_dir_iops;	/* Linux */
extern const struct inode_operations hammer2_file_iops;	/* Linux */
extern const struct inode_operations hammer2_symlink_iops;	/* Linux */
extern const struct inode_operations hammer2_special_iops;	/* Linux */
extern const struct file_operations hammer2_dir_fops;	/* Linux */
extern const struct file_operations hammer2_file_fops;	/* Linux */
extern const struct address_space_operations hammer2_file_aops;	/* Linux */
int hammer2_fsync_commit(hammer2_pfs_t *, int, uint64_t *);	/* Linux */
#define HAMMER2_COMMIT_ALL	1	/* Linux: more than the marked groups */
#define HAMMER2_COMMIT_HINT	2	/* Linux: a lease's replicas are asked with the ticket */

/* Linux: whether an fsync commit of this number has ended, see above. */
static __always_inline int
hammer2_fsync_ended(const hammer2_pfs_t *pmp, unsigned int commit)
{
	/* pairs with the release at the end of hammer2_fsync_commit() */
	return ((int)(smp_load_acquire(&pmp->fsync_ended) - commit) >= 0);
}

#define HAMMER2_SYNC_INTERVAL	(30 * HZ)	/* Linux: DragonFly's syncer period */
#define HAMMER2_SYNC_GROWN	SZ_64M	/* Linux: more is slowed by a sync of all */

/*
 * Linux: what the chain's buffer holds fits its check value.  Good until the
 * dio takes in another folio, when the block has come from the disk again.
 */
static inline void
hammer2_chain_tested(hammer2_chain_t *chain)
{
	chain->tested = chain->dio->birth;
	atomic_set_int(&chain->flags, HAMMER2_CHAIN_TESTEDGOOD);
}

/* Linux: whether a program called fsync(2) within the last round's time. */
static __inline bool
hammer2_fsync_lately(const unsigned long *last)
{
	return (time_before(jiffies, READ_ONCE(*last) + HAMMER2_SYNC_INTERVAL));
}

/* Linux: the straight writes still out, in blocks. */
static __inline int
hammer2_direct_under(const hammer2_dev_t *hmp)
{
	return (atomic_read(&hmp->direct_out[0].count) +
	    atomic_read(&hmp->direct_out[1].count) +
	    atomic_read(&hmp->direct_out[2].count));
}

/* Linux: whether the file has much that no sync has had. */
static __inline bool
hammer2_sync_far(const hammer2_inode_t *ip)
{
	return (READ_ONCE(ip->meta.size) >
	    READ_ONCE(ip->sync_size) + HAMMER2_SYNC_GROWN);
}

/* Linux: whether a user waits for a sync of the whole volume. */
static __inline bool
hammer2_sync_user(hammer2_pfs_t *pmp)
{
	return (READ_ONCE(pmp->sync_first) || atomic_read(&pmp->sync_user) ||
	    READ_ONCE(pmp->sync_own) == 2);
}

/* Linux: whether a sync slows the file's writers, see hammer2_sync_pace(). */
static __inline bool
hammer2_sync_held(const hammer2_inode_t *ip)
{
	const bool user = hammer2_sync_user(ip->pmp);

	if ((user || atomic_read(&ip->pmp->sync_ahead)) &&
	    hammer2_sync_far(ip))
		return (true);
	return (user &&
	    READ_ONCE(ip->sync_gen) == atomic_read(&ip->pmp->sync_gen) &&
	    READ_ONCE(ip->sync_wrote) > HAMMER2_SYNC_GROWN);
}

/* hammer2_export.c */
extern const struct export_operations hammer2_export_ops;	/* Linux */

extern hammer2_xop_desc_t hammer2_nresolve_desc;
extern hammer2_xop_desc_t hammer2_unlink_desc;
extern hammer2_xop_desc_t hammer2_nrename_desc;
extern hammer2_xop_desc_t hammer2_scanlhc_desc;
extern hammer2_xop_desc_t hammer2_scanall_desc;
extern hammer2_xop_desc_t hammer2_lookup_desc;
extern hammer2_xop_desc_t hammer2_delete_desc;
extern hammer2_xop_desc_t hammer2_inode_mkdirent_desc;
extern hammer2_xop_desc_t hammer2_inode_create_desc;
extern hammer2_xop_desc_t hammer2_inode_create_det_desc;
extern hammer2_xop_desc_t hammer2_inode_create_ins_desc;
extern hammer2_xop_desc_t hammer2_inode_destroy_desc;
extern hammer2_xop_desc_t hammer2_inode_chain_sync_desc;
extern hammer2_xop_desc_t hammer2_inode_unlinkall_desc;
extern hammer2_xop_desc_t hammer2_inode_connect_desc;
extern hammer2_xop_desc_t hammer2_inode_flush_desc;
extern hammer2_xop_desc_t hammer2_inode_flush_ordered_desc;	/* Linux */
extern hammer2_xop_desc_t hammer2_inode_sync_flush_desc;	/* Linux */
extern hammer2_xop_desc_t hammer2_strategy_read_desc;
extern hammer2_xop_desc_t hammer2_strategy_write_desc;
extern hammer2_xop_desc_t hammer2_bmap_desc;
extern hammer2_xop_desc_t hammer2_seek_desc;	/* Linux */

/* hammer2_admin.c */
void *hammer2_xop_alloc(hammer2_inode_t *, int);
void hammer2_xop_setname(hammer2_xop_head_t *, const char *, size_t);
void hammer2_xop_setname2(hammer2_xop_head_t *, const char *, size_t);
size_t hammer2_xop_setname_inum(hammer2_xop_head_t *, hammer2_key_t);
void hammer2_xop_setip2(hammer2_xop_head_t *, hammer2_inode_t *);
void hammer2_xop_setip3(hammer2_xop_head_t *, hammer2_inode_t *);
void hammer2_xop_setip4(hammer2_xop_head_t *, hammer2_inode_t *);
void hammer2_thr_signal(hammer2_thread_t *, uint32_t);
void hammer2_thr_signal2(hammer2_thread_t *, uint32_t, uint32_t);
void hammer2_thr_wait(hammer2_thread_t *, uint32_t);
int hammer2_thr_wait_any(hammer2_thread_t *, uint32_t, int);
void hammer2_thr_wait_neg(hammer2_thread_t *, uint32_t);
void hammer2_thr_create(hammer2_thread_t *, hammer2_pfs_t *,
    hammer2_dev_t *, const char *, int, int, void (*)(void *));
void hammer2_thr_delete(hammer2_thread_t *);
void hammer2_thr_remaster(hammer2_thread_t *);
void hammer2_thr_freeze_async(hammer2_thread_t *);
void hammer2_thr_freeze(hammer2_thread_t *);
void hammer2_thr_unfreeze(hammer2_thread_t *);
int hammer2_thr_break(hammer2_thread_t *);

void hammer2_xop_start(hammer2_xop_head_t *, hammer2_xop_desc_t *);
void hammer2_xop_start_except(hammer2_xop_head_t *, hammer2_xop_desc_t *, int);
void hammer2_xop_retire(hammer2_xop_head_t *, uint32_t);
void hammer2_xop_order_init(hammer2_inode_t *);	/* Linux */
void hammer2_xop_order_release(hammer2_xop_head_t *);	/* Linux */
int hammer2_xop_order_lock(hammer2_inode_t *);	/* Linux */
void hammer2_xop_order_unlock(hammer2_inode_t *);	/* Linux */
hammer2_inode_t *hammer2_xop_rerun_begin(hammer2_pfs_t *, hammer2_tid_t);	/* Linux */
void hammer2_xop_rerun_end(hammer2_inode_t *);	/* Linux */
int hammer2_xop_feed(hammer2_xop_head_t *, hammer2_chain_t *, int, int);
int hammer2_xop_collect(hammer2_xop_head_t *, int);

/* hammer2_bulkfree.c */
void hammer2_bulkfree_init(hammer2_dev_t *);
void hammer2_bulkfree_uninit(hammer2_dev_t *);
/* Linux: what a bulkfree scan read with no link left, for hammer2_ioctl.c */
#define HAMMER2_NAMELESS_MAX	8000
typedef struct hammer2_nameless {
	int			count;
	long			more;	/* no room for, left to the next scan */
	hammer2_tid_t		inum[HAMMER2_NAMELESS_MAX];
} hammer2_nameless_t;

int hammer2_bulkfree_pass(hammer2_dev_t *, hammer2_chain_t *,
    struct hammer2_ioc_bulkfree *, hammer2_nameless_t *);	/* XXX Linux */

/* hammer2_chain.c */
int hammer2_chain_cmp(const hammer2_chain_t *, const hammer2_chain_t *);
/* Linux: more children than one may want the flush, or it is not known */
#define HAMMER2_FLUSH_MANY	((struct hammer2_chain *)-1L)
void hammer2_chain_setflush(hammer2_chain_t *);
void hammer2_chain_setflush_child(hammer2_chain_t *);	/* Linux */
void hammer2_chain_flush_note(hammer2_chain_t *, hammer2_chain_t *); /* Linux */
/* Linux: public as DragonFly declares it; the remote element allocates proxies */
hammer2_chain_t *hammer2_chain_alloc(hammer2_dev_t *, hammer2_pfs_t *,
    hammer2_blockref_t *);
void hammer2_chain_init(hammer2_chain_t *);
void hammer2_chain_ref(hammer2_chain_t *);
void hammer2_chain_ref_hold(hammer2_chain_t *);
void hammer2_chain_drop(hammer2_chain_t *);
void hammer2_chain_keep_init(hammer2_dev_t *);	/* Linux */
void hammer2_chain_keep_drain(hammer2_dev_t *);	/* Linux */
void hammer2_chain_keep_stop(hammer2_dev_t *);
void hammer2_chain_keep_uninit(hammer2_dev_t *);	/* Linux */
void hammer2_chain_unhold(hammer2_chain_t *);
void hammer2_chain_drop_unhold(hammer2_chain_t *);
void hammer2_chain_rehold(hammer2_chain_t *);
int hammer2_chain_lock(hammer2_chain_t *, int);
void hammer2_chain_unlock(hammer2_chain_t *);
hammer2_chain_t *hammer2_chain_lookup_data(hammer2_chain_t **, hammer2_key_t,
    hammer2_blockref_t *, int *);	/* Linux */
int hammer2_chain_peek(hammer2_chain_t *, hammer2_key_t,
    const hammer2_blockref_t **);
int hammer2_chain_dirents(hammer2_chain_t *, hammer2_key_t,
    hammer2_blockref_t *, int, hammer2_key_t *);	/* Linux */
int hammer2_chain_resize(hammer2_chain_t *, hammer2_tid_t, hammer2_off_t, int,
    int);
int hammer2_chain_setmodified(hammer2_chain_t *);	/* XXX Linux */
int hammer2_chain_modify(hammer2_chain_t *, hammer2_tid_t, hammer2_off_t, int);
int hammer2_chain_modify_ip(hammer2_inode_t *, hammer2_chain_t *, hammer2_tid_t,
    int);
hammer2_chain_t *hammer2_chain_lookup_init(hammer2_chain_t *, int);
void hammer2_chain_lookup_done(hammer2_chain_t *);
hammer2_chain_t *hammer2_chain_getparent(hammer2_chain_t *, int);
hammer2_chain_t *hammer2_chain_lookup(hammer2_chain_t **, hammer2_key_t *,
    hammer2_key_t, hammer2_key_t, int *, int);
hammer2_chain_t *hammer2_chain_next(hammer2_chain_t **, hammer2_chain_t *,
    hammer2_key_t *, hammer2_key_t, int *, int);
/* XXX Linux: lever 2's skip, see hammer2_chain_lookup_core() */
hammer2_chain_t *hammer2_chain_lookup_prune(hammer2_chain_t **, hammer2_key_t *,
    hammer2_key_t, hammer2_key_t, int *, int, hammer2_tid_t);
hammer2_chain_t *hammer2_chain_next_prune(hammer2_chain_t **, hammer2_chain_t *,
    hammer2_key_t *, hammer2_key_t, int *, int, hammer2_tid_t);
extern int hammer2_prune_ranges;	/* XXX Linux */
int hammer2_chain_scan(hammer2_chain_t *, hammer2_chain_t **,
    hammer2_blockref_t *, int *, int);
int hammer2_chain_create(hammer2_chain_t **, hammer2_chain_t **,
    hammer2_dev_t *, hammer2_pfs_t *, int, hammer2_key_t, int, int, size_t,
    hammer2_tid_t, hammer2_off_t, int);
int hammer2_chain_indirect_maintenance(hammer2_chain_t *, hammer2_chain_t *);
int hammer2_chain_delete(hammer2_chain_t *, hammer2_chain_t *, hammer2_tid_t,
    int);
void hammer2_base_delete(hammer2_chain_t *, hammer2_blockref_t *, int,
    hammer2_chain_t *, hammer2_blockref_t *);
void hammer2_base_insert(hammer2_chain_t *, hammer2_blockref_t *, int,
    hammer2_chain_t *, hammer2_blockref_t *);
void hammer2_chain_setcheck(hammer2_chain_t *, void *);
hammer2_chain_t *hammer2_chain_cover(hammer2_chain_t *,
    const hammer2_chain_t *, hammer2_key_t, hammer2_key_t);	/* Linux */
int hammer2_chain_inode_find(hammer2_pfs_t *, hammer2_inode_t *,
    hammer2_key_t, int, int, hammer2_chain_t **, hammer2_chain_t **);
hammer2_chain_t *hammer2_chain_bulksnap(hammer2_dev_t *);
void hammer2_chain_bulkdrop(hammer2_chain_t *);
int hammer2_chain_dirent_test(const hammer2_chain_t *, const char *, size_t);
void hammer2_dump_chain(hammer2_chain_t *, int, int, int, char);

RB_PROTOTYPE(hammer2_chain_tree, hammer2_chain, rbnode, hammer2_chain_cmp);
RB_PROTOTYPE_SCAN(hammer2_chain_tree, hammer2_chain, rbnode);

/* hammer2_cluster.c */
uint8_t hammer2_cluster_type(const hammer2_cluster_t *);
void hammer2_cluster_bref(const hammer2_cluster_t *, hammer2_blockref_t *);
void hammer2_dummy_xop_from_chain(hammer2_xop_head_t *, hammer2_chain_t *);
void hammer2_cluster_unhold(hammer2_cluster_t *);
void hammer2_cluster_rehold(hammer2_cluster_t *);
int hammer2_cluster_check(hammer2_cluster_t *, hammer2_key_t, int);

/* hammer2_flush.c */
void hammer2_trans_manage_init(hammer2_pfs_t *);
void hammer2_trans_init(hammer2_pfs_t *, uint32_t);
void hammer2_trans_setflags(hammer2_pfs_t *, uint32_t);
void hammer2_trans_clearflags(hammer2_pfs_t *, uint32_t);
hammer2_tid_t hammer2_trans_sub(hammer2_pfs_t *);
void hammer2_trans_done(hammer2_pfs_t *, uint32_t);
hammer2_tid_t hammer2_trans_newinum(hammer2_pfs_t *);
void hammer2_trans_assert_strategy(hammer2_pfs_t *);
int hammer2_flush(hammer2_chain_t *, int);
void hammer2_xop_inode_flush(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_flush_chain(hammer2_xop_t *, hammer2_chain_t *, int);	/* Linux */

/* hammer2_freemap.c */
int hammer2_freemap_alloc(hammer2_chain_t *, size_t);
void hammer2_ahead_set(hammer2_dev_t *, int);	/* Linux */
void hammer2_ahead_return_all(hammer2_dev_t *);	/* Linux */
hammer2_off_t hammer2_dev_free(hammer2_dev_t *);	/* Linux */
int hammer2_freemap_adjust(hammer2_dev_t *, hammer2_blockref_t *, int);

/* hammer2_inode.c */
int hammer2_inum_hash_init(void);		/* XXX Linux: the module's */
void hammer2_inum_hash_destroy(void);
void hammer2_inum_hash_forget(hammer2_pfs_t *);	/* Linux */
void hammer2_inode_delayed_sideq(hammer2_inode_t *);
void hammer2_inode_settle_locked(hammer2_inode_t *);	/* Linux */
void hammer2_depend_mark_locked(hammer2_pfs_t *, hammer2_depend_t *);	/* Linux */
void hammer2_soloq_settle_locked(hammer2_pfs_t *);	/* Linux */
void hammer2_inode_unqueue_locked(hammer2_inode_t *);
int hammer2_inode_discard(hammer2_inode_t *);
void hammer2_inode_lock(hammer2_inode_t *, int);
void hammer2_inode_lock4(hammer2_inode_t *, hammer2_inode_t *,
    hammer2_inode_t *, hammer2_inode_t *);
void hammer2_inode_unlock(hammer2_inode_t *);
void hammer2_inode_depend(hammer2_inode_t *, hammer2_inode_t *);
hammer2_chain_t *hammer2_inode_chain(hammer2_inode_t *, int, int);
hammer2_chain_t *hammer2_inode_chain_near(hammer2_inode_t *, int, int,
    hammer2_chain_t *, hammer2_key_t, hammer2_key_t);	/* Linux */
hammer2_chain_t *hammer2_inode_chain_and_parent(hammer2_inode_t *, int,
    hammer2_chain_t **, int);
hammer2_inode_t *hammer2_inode_lookup(hammer2_pfs_t *, hammer2_tid_t);
void hammer2_inode_uncache(hammer2_inode_t *);	/* XXX Linux */
int hammer2_inode_repoint_deleted(hammer2_pfs_t *, hammer2_tid_t, int,
    hammer2_chain_t *);	/* Linux */
void hammer2_inode_ref(hammer2_inode_t *);
void hammer2_inode_drop(hammer2_inode_t *);
/*
 * XXX Linux: THE CONTRACT DIFFERS FROM THE BSD PORTS'.  There
 * hammer2_igetv() returns a LOCKED vnode holding a reference.  Here it
 * returns an inode holding a reference and no HAMMER2 lock, already out
 * of I_NEW, because iget5_locked() constructs and publishes in one call.
 * The caller must hold ip->lock across the call and iput() the inode when
 * done.  The flags argument is accepted and ignored: it carried LK_*
 * bits, which have no Linux counterpart.
 */
int hammer2_igetv(hammer2_inode_t *, int, struct inode **);
int hammer2_inode_revalidate(struct inode *, int);	/* Linux */
int hammer2_mapped_refresh(hammer2_pfs_t *);	/* Linux */
int hammer2_inode_xop_lookup(hammer2_pfs_t *, hammer2_tid_t,
    hammer2_xop_lookup_t **);	/* Linux */
hammer2_inode_t *hammer2_inode_get(hammer2_pfs_t *, hammer2_xop_head_t *,
    hammer2_tid_t, int);
hammer2_inode_t *hammer2_inode_create_pfs(hammer2_pfs_t *, const char *,
    size_t, int *);
/*
 * Linux: the BSD signature takes struct vattr and struct ucred; what the
 * body reads from them is the mode with its type, the device number and
 * the caller's identity, so those are the arguments here.
 */
hammer2_inode_t *hammer2_inode_create_normal(hammer2_inode_t *, umode_t, dev_t,
    const struct mnt_idmap *, hammer2_key_t, int *);
int hammer2_dirent_create(hammer2_inode_t *, const char *, size_t,
    hammer2_key_t, uint8_t);
hammer2_key_t hammer2_inode_data_count(const hammer2_inode_t *);
hammer2_key_t hammer2_inode_inode_count(const hammer2_inode_t *);
int hammer2_inode_unlink_finisher(hammer2_inode_t *, struct inode **);
void hammer2_inode_touch(hammer2_inode_t *);	/* Linux */
void hammer2_inode_modify(hammer2_inode_t *);
int hammer2_inode_chain_sync(hammer2_inode_t *);
int hammer2_inode_chain_sync_flush(hammer2_inode_t *, int, hammer2_chain_t **);	/* Linux */
int hammer2_inode_chain_ins(hammer2_inode_t *, hammer2_chain_t **);
int hammer2_inode_chain_des(hammer2_inode_t *, hammer2_chain_t **);
bool hammer2_inode_alone(const hammer2_inode_t *);	/* Linux */
int hammer2_inode_chain_flush(hammer2_inode_t *, int);
int hammer2_checkpath(const hammer2_inode_t *, hammer2_inode_t *);

/* hammer2_io.c */
void hammer2_io_hash_init(hammer2_dev_t *);
void hammer2_io_hash_destroy(hammer2_dev_t *);
hammer2_io_t *hammer2_io_getblk(hammer2_dev_t *, int, hammer2_off_t, int, int);
void hammer2_io_putblk(hammer2_io_t **);
void hammer2_io_hash_cleanup_all(hammer2_dev_t *);
unsigned long hammer2_io_keep_scan(hammer2_dev_t *, struct shrink_control *);
void hammer2_io_keep_drain(hammer2_dev_t *);	/* Linux */
void hammer2_io_discard(hammer2_dev_t *);	/* Linux */
void hammer2_io_push_bufs(hammer2_dev_t *);	/* Linux */
int hammer2_bio_wait(struct bio *);	/* Linux */
int hammer2_dev_cache_flush(struct file *);	/* Linux */
struct hammer2_sent *hammer2_sent_join(hammer2_dev_t *);	/* Linux */
void hammer2_sent_done(struct hammer2_sent *, int);	/* Linux */
void hammer2_dev_write_start(hammer2_dev_t *, struct file *);	/* Linux */
void hammer2_dev_write_ahead(hammer2_dev_t *, hammer2_places_t *, unsigned int,
    hammer2_inode_t *, bool);	/* Linux */
bool hammer2_io_ahead(hammer2_dev_t *, hammer2_off_t, unsigned int); /* Linux */
hammer2_io_t *hammer2_io_direct(hammer2_dev_t *, int, hammer2_off_t);	/* Linux */
void hammer2_io_direct_done(hammer2_io_t *);	/* Linux */
bool hammer2_io_direct_end(hammer2_io_t *);	/* Linux */
void hammer2_direct_init(hammer2_dev_t *);	/* Linux */
void hammer2_direct_wait(hammer2_dev_t *);	/* Linux */
void hammer2_direct_drain(hammer2_dev_t *);	/* Linux */
char *hammer2_io_data(hammer2_io_t *, hammer2_off_t);
int hammer2_io_new(hammer2_dev_t *, int, hammer2_off_t, int, hammer2_io_t **);
int hammer2_io_newnz(hammer2_dev_t *, int, hammer2_off_t, int, hammer2_io_t **);
void hammer2_io_fresh(hammer2_dev_t *, int, hammer2_off_t);	/* Linux */
int hammer2_io_bread(hammer2_dev_t *, int, hammer2_off_t, int, hammer2_io_t **);
hammer2_io_t *hammer2_io_getquick(hammer2_dev_t *, hammer2_off_t, int);
void hammer2_io_ref(hammer2_io_t *);
void hammer2_io_bawrite(hammer2_io_t **);
int hammer2_io_good(const hammer2_io_t *, const hammer2_blockref_t *);
void hammer2_io_setgood(hammer2_io_t *, const hammer2_blockref_t *);
uint32_t hammer2_io_counts(hammer2_io_t *, const hammer2_blockref_t *,
    uint32_t);
void hammer2_io_bdwrite(hammer2_io_t **);
int hammer2_io_bwrite(hammer2_io_t **);
void hammer2_io_setdirty(hammer2_io_t *, hammer2_off_t, int, bool);
void hammer2_io_named(hammer2_io_t *);	/* Linux */
void hammer2_io_brelse(hammer2_io_t **);
void hammer2_io_bqrelse(hammer2_io_t **);
void hammer2_io_inval(hammer2_io_t *, hammer2_off_t, unsigned int);
void hammer2_io_bkvasync(hammer2_io_t *);
uint64_t hammer2_dedup_mask(hammer2_io_t *, hammer2_off_t, u_int);
void hammer2_io_dedup_set(hammer2_dev_t *, hammer2_blockref_t *);
void hammer2_io_forget(hammer2_dev_t *, const hammer2_blockref_t *); /* Linux */
void hammer2_io_setnow(hammer2_dev_t *, const hammer2_blockref_t *); /* Linux */
int hammer2_dev_write_wait(struct file *);	/* Linux */
void hammer2_io_dedup_delete(hammer2_dev_t *, uint8_t, hammer2_off_t,
    unsigned int);
void hammer2_io_dedup_assert(hammer2_dev_t *, hammer2_off_t, unsigned int);

/* hammer2_ioctl.c */
int hammer2_ioctl_impl(struct inode *, unsigned int, void *, int,
    const struct cred *);
/*
 * XXX Linux: the snapshot and delete ioctl bodies, callable by the
 * synchronization thread.  HAMMER2_PFSSNAP_PMPSYNC is a flag of
 * hammer2_pfs_snapshot() beside the ioctl's HAMMER2_PFSFLAGS_* bits.
 */
#define HAMMER2_PFSSNAP_PMPSYNC		0x40000000
#define HAMMER2_PFSSNAP_MNTLOCKED	0x20000000
#define HAMMER2_PFSSNAP_FLUSHED		0x10000000	/* of the element as its last flush left it, no sync */
#define HAMMER2_PFSDEL_GIVEUP		0x00000001	/* the caller's hold of hammer2_mntlk is let go here */
#define HAMMER2_PFSDEL_LOCKED		0x00000002
#define HAMMER2_PFSDEL_SNAPONLY		0x00000004	/* a stale delete: snapshots only */

/*
 * XXX Linux: lever 2's candidate (doc/SYNC_DESIGN.md, the amendment of
 * 2026-11-01, items 1 to 3), filled by hammer2_pfs_snapshot() for the
 * synchronization thread's source call: the source device's flush
 * generation at the cut, and a mask of every leg or read that refused
 * it, 0 when it may be adopted.
 */
#define HAMMER2_SNAPGEN_NOCUT	0x0001	/* no cut read, or the call failed */
#define HAMMER2_SNAPGEN_REMOTE	0x0002	/* a remote master's, not carried */
#define HAMMER2_SNAPGEN_READS	0x0004	/* two reads at one point differ */
#define HAMMER2_SNAPGEN_POINTS	0x0008	/* the cut and the copy differ */
#define HAMMER2_SNAPGEN_QUEUE	0x0010	/* an inode on a source queue */
#define HAMMER2_SNAPGEN_COUNT	0x0020	/* a chain still modified */
#define HAMMER2_SNAPGEN_LATCH	0x0040	/* the device failed a flush */
#define HAMMER2_SNAPGEN_SLOT	0x0080	/* the copied slot is not the root's */

struct hammer2_snapgen {
	hammer2_tid_t	gen;
	u_int		veto;
	uint32_t	hterm;	/* Linux: a remote source's held term, 0 none */
	uint64_t	hcut;	/* Linux: and the cut it was elected at */
	int		btime;	/* Linux: the snapshot's root has its source's */
#if defined(HAMMER2_LOCKDEBUG)
	int		hook;	/* Linux: the sync_veto_hook the pass took */
	const hammer2_blockset_t *stale;	/* Linux: the last verified copy */
#endif
};

/*
 * Linux: sync_veto_hook's values, doc/SYNC_DESIGN.md amendment item 10.
 * The first two are spent by a create, the rest by a pass's source
 * capture.  Debug build only.
 */
#define HAMMER2_VETO_HOOK_WRITER	1	/* held before its inode's modify */
#define HAMMER2_VETO_HOOK_WRITER_AFTER	2	/* held after it */
#define HAMMER2_VETO_HOOK_QUEUE		3
#define HAMMER2_VETO_HOOK_COUNT		4
#define HAMMER2_VETO_HOOK_LATCH		5
#define HAMMER2_VETO_HOOK_SLOT		6
#define HAMMER2_VETO_HOOK_REATTACH	7	/* the source slot's instance */
#define HAMMER2_VETO_HOOK_HOLD_MS	20000

int hammer2_pfs_snapshot(hammer2_pfs_t *, int, const char *, int,
    hammer2_tid_t *, hammer2_pfs_t **, struct hammer2_snapgen *);
int hammer2_pfs_delete_byname(hammer2_dev_t *, const char *, int);
hammer2_pfs_t *hammer2_pfs_find_byname(hammer2_dev_t *, const char *, int *);
hammer2_dev_t *hammer2_pfs_dev_byclid(const struct uuid *);

/* hammer2_ondisk.c */
int hammer2_open_devvp(struct super_block *, const hammer2_devvp_list_t *);
int hammer2_close_devvp(const hammer2_devvp_list_t *);
int hammer2_volhdr_hold(hammer2_dev_t *, hammer2_off_t);	/* Linux */
void hammer2_volhdr_drop(hammer2_dev_t *);	/* Linux */
int hammer2_register_sb(struct super_block *, hammer2_pfs_t *);	/* Linux */
void hammer2_unregister_sb(hammer2_pfs_t *);	/* Linux */
extern struct file_system_type hammer2_fs_type;	/* Linux: the device holder */
/*
 * Linux: hammer2_close_devvp() must be called before
 * hammer2_cleanup_devvp(), which frees the list.  FreeBSD's cleanup
 * vrele()s whatever is left, and this one puts whatever is left for the
 * same reason, but a caller relying on that leaks nothing and reports
 * nothing either.
 */
int hammer2_init_devvp(const struct super_block *, const char *,
    hammer2_devvp_list_t *);
void hammer2_cleanup_devvp(hammer2_devvp_list_t *);
int hammer2_init_volumes(const hammer2_devvp_list_t *, hammer2_volume_t *,
    hammer2_volume_data_t *, int *, struct file **);
hammer2_volume_t *hammer2_get_volume(hammer2_dev_t *, hammer2_off_t);
int hammer2_access_devvp(struct file *, int);
/*
 * Linux: FreeBSD's hammer2_getw_devvp/putw_devvp take the device vnode's
 * lock around volume-header writes; a bdev file has no such lock and the
 * volume-header write path is H2's, so there is nothing to declare here.
 */

/* hammer2_strategy.c */
/*
 * Linux: FreeBSD's hammer2_strategy(struct vop_strategy_args *) is the
 * buffer-cache entry point.  The read side here is read_folio on the
 * inode's address_space and is declared with the VFS entry (H1, next
 * file after this header); the XOPs below are what it drives.
 */
void hammer2_xop_strategy_read(hammer2_xop_t *, void *, int);
void hammer2_xop_strategy_write(hammer2_xop_t *, void *, int);
struct hammer2_comp_set;	/* Linux */
bool hammer2_compress_helps(const hammer2_inode_t *);	/* Linux */
struct hammer2_comp_set *hammer2_compress_begin(hammer2_inode_t *,
    const void **, unsigned int, bool, struct hammer2_comp *);	/* Linux */
void hammer2_compress_end(struct hammer2_comp_set *);	/* Linux */
void hammer2_compress_drop(struct hammer2_comp *, unsigned int); /* Linux */
void hammer2_write_sums(hammer2_inode_t *, const void **, unsigned int,
    uint64_t *);	/* Linux */
int hammer2_strategy_leave_inode(hammer2_inode_t *, hammer2_chain_t **,
    hammer2_key_t, hammer2_tid_t);	/* Linux */
void hammer2_bioq_sync(hammer2_pfs_t *);
void hammer2_dedup_clear(hammer2_dev_t *);

/* hammer2_synchro.c */
void hammer2_primary_sync_thread(void *);
int hammer2_sync_snap_cleanup(hammer2_thread_t *);	/* XXX Linux */
int hammer2_sync_mntlk(hammer2_thread_t *);		/* Linux */
int hammer2_sync_tgt_same(hammer2_pfs_t *, int, hammer2_pfs_t *); /* Linux */
void hammer2_sync_root_meta_copy(hammer2_inode_meta_t *,
    const hammer2_inode_meta_t *);			/* XXX Linux */
void hammer2_sync_setflush(hammer2_chain_t *);		/* XXX Linux */
int hammer2_sync_root_meta_differs(const hammer2_inode_meta_t *,
    const hammer2_inode_meta_t *);	/* Linux */

/* hammer2_msgops.c */
int hammer2_msg_dbg_rcvmsg(kdmsg_msg_t *);
int hammer2_msg_adhoc_input(kdmsg_msg_t *);

/* hammer2_iocom.c */
void hammer2_iocom_init(hammer2_dev_t *);
void hammer2_iocom_uninit(hammer2_dev_t *);
int hammer2_cluster_reconnect(hammer2_dev_t *, struct file *,
    const struct hammer2_link_tls *);	/* XXX Linux: the TLS inputs */
void hammer2_link_devinit(hammer2_dev_t *);	/* XXX Linux */
void hammer2_volconf_update(hammer2_dev_t *, int);

/*
 * hammer2_remote.c (Linux: the HM2 XOP API server, doc/CLUSTER_PROTOCOL_DESIGN.md)
 */
void hammer2_lease_setup(hammer2_dev_t *);	/* Linux */
void hammer2_remote_init(hammer2_peer_t *);
void hammer2_remote_quiesce(hammer2_peer_t *, int);
void hammer2_remote_resume(hammer2_peer_t *);
void hammer2_remote_swap(hammer2_peer_t *);
int hammer2_link_binds(hammer2_peer_t *, const struct uuid *);
int hammer2_link_binds_key(hammer2_peer_t *, const struct uuid *);
void hammer2_remote_connected(hammer2_peer_t *);
void hammer2_remote_uninit(hammer2_peer_t *);
int hammer2_remote_rcvmsg(kdmsg_msg_t *);
void hammer2_remote_span(hammer2_peer_t *);
void hammer2_remote_detach_pmp(hammer2_pfs_t *);
void hammer2_remote_detach_why(hammer2_pfs_t *, const char *);
int hammer2_remote_xop(hammer2_xop_head_t *, int);
int hammer2_remote_fetch(hammer2_dev_t *, hammer2_off_t, int, char **);
struct hammer2_rcall *hammer2_remote_ahead(hammer2_inode_t *, hammer2_tid_t, hammer2_tid_t);
void hammer2_remote_ahead_end(struct hammer2_rcall *);
int hammer2_remote_snapshot_take(hammer2_thread_t *, int, const char *,
    hammer2_tid_t *, hammer2_pfs_t **, struct hammer2_snapgen *);
int hammer2_remote_snapshot_del(hammer2_dev_t *, const struct uuid *,
    const char *);
int hammer2_remote_has_slot(hammer2_pfs_t *);
int hammer2_remote_is_source(hammer2_pfs_t *);
int hammer2_remote_reserved_name(const char *);
void hammer2_remote_block_freed(hammer2_dev_t *, int);
void hammer2_remote_dev_ref(hammer2_dev_t *);
void hammer2_remote_dev_drop(hammer2_dev_t *);
int hammer2_lease_read_locked(hammer2_dev_t *, const struct uuid *,
	    hammer2_volconf_t *);
int hammer2_lease_record_level(hammer2_pfs_t *, hammer2_dev_t *,
	    uint64_t, const uint32_t *);
int hammer2_lease_grant(hammer2_pfs_t *, uint32_t);
void hammer2_lease_promise(hammer2_pfs_t *, uint32_t, uint32_t);
#define HAMMER2_LEASE_ELECT_MOUNT	0x0001	/* Linux: a read-write mount asks */
int hammer2_lease_elect(const struct uuid *, int);
int hammer2_lease_holder_set(hammer2_pfs_t *, uint32_t, int, unsigned long);
int hammer2_lease_down(hammer2_pfs_t *);
void hammer2_lease_release(hammer2_pfs_t *);	/* Linux */
void hammer2_lease_dev_error(const hammer2_dev_t *);
int hammer2_lease_renew_serve(hammer2_peer_t *, kdmsg_msg_t *);
int hammer2_lease_member(hammer2_pfs_t *, hammer2_dev_t **);
int hammer2_lease_nmembers(hammer2_pfs_t *, hammer2_dev_t **);
int hammer2_lease_left_locked(hammer2_dev_t *, const struct uuid *);
int hammer2_lease_replica_rows(hammer2_pfs_t *);
int hammer2_lease_follower(hammer2_pfs_t *);
void hammer2_lease_replica_update(void);
bool hammer2_own_enter(hammer2_pfs_t *);
void hammer2_own_exit(hammer2_pfs_t *);
void hammer2_own_end(hammer2_pfs_t *);
int hammer2_lease_joins_writer(hammer2_dev_t *, const hammer2_volconf_t *);
int hammer2_lease_slot(hammer2_pfs_t *);	/* Linux */
int hammer2_lease_members_locked(hammer2_dev_t *, const struct uuid *);
void hammer2_dentry_peer(struct dentry *);	/* Linux */
void hammer2_pfs_peer_dentries(hammer2_pfs_t *, struct super_block *);
void hammer2_lease_thr_start(hammer2_pfs_t *);
void hammer2_lease_reregister(hammer2_pfs_t *, int);	/* Linux */
void hammer2_lease_p3_answer(hammer2_pfs_t *, unsigned int, int);	/* Linux */
hammer2_tid_t hammer2_pfs_raise_inum(hammer2_pfs_t *, hammer2_tid_t); /* Linux */
hammer2_tid_t hammer2_pfs_raise_tid_cut(hammer2_pfs_t *, int, hammer2_tid_t,
    hammer2_tid_t *);	/* Linux */
int hammer2_lease_ask(hammer2_dev_t *, int, const struct uuid *, uint64_t,
	    uint64_t, const hammer2_volconf_t *, hammer2_volconf_t *, uint32_t *);
int hammer2_lease_verified(hammer2_pfs_t *, hammer2_dev_t *, uint32_t *);
int hammer2_lease_source_rec(hammer2_pfs_t *, int, uint64_t, hammer2_dev_t **,
    uint32_t *, uint32_t *, int *, uint64_t *);	/* Linux */
void hammer2_lease_enospace(hammer2_pfs_t *, hammer2_off_t *, hammer2_off_t *);
int hammer2_lease_ack_wait(hammer2_pfs_t *, uint64_t);
void hammer2_lease_hint(hammer2_pfs_t *);
#if defined(HAMMER2_LOCKDEBUG)
int hammer2_lease_ask_label(const char *, int, uint64_t);
hammer2_pfs_t *hammer2_pfs_bylabel(const char *);
#endif

/*
 * Linux: a connection device holds a remote element's proxy chains and no
 * block device; hammer2_remote.c.  A function rather than a macro, so a
 * slot read as the argument is loaded once and cannot be NULL at the
 * second read.
 */
static inline int
hammer2_dev_is_conn(const hammer2_dev_t *hmp)
{
	return (hmp != NULL && hmp->rconn != NULL);
}

/*
 * Linux: the most entries one readdir XOP feeds, which with the end marker
 * fills a 256-slot FIFO; the frontend's budget and a peer's request are
 * both held to it.  See hammer2_vop_readdir().
 */
#define HAMMER2_READDIR_NMAX	255
#define HAMMER2_READDIR_BREFS	64	/* Linux: see hammer2_readdir_brefs() */

/* hammer2_subr.c */
int hammer2_get_dtype(uint8_t);
int hammer2_get_vtype(uint8_t);
uint8_t hammer2_get_obj_type(uint8_t);
void hammer2_time_to_timespec(uint64_t, struct timespec64 *);
uint64_t hammer2_timespec_to_time(const struct timespec64 *);
uint32_t hammer2_to_unix_xid(const struct uuid *);
void hammer2_guid_to_uuid(struct uuid *, uint32_t);
hammer2_key_t hammer2_dirhash(const char *, size_t);
int hammer2_getradix(size_t);
int hammer2_calc_logical(hammer2_inode_t *, hammer2_off_t, hammer2_key_t *,
    hammer2_key_t *);
int hammer2_get_logical(void);
int hammer2_calc_physical(hammer2_inode_t *, hammer2_key_t);
void hammer2_update_time(uint64_t *);
void hammer2_inc_iostat(hammer2_iostat_t *, int, size_t);
void hammer2_print_iostat(const hammer2_iostat_t *, const char *);
int hammer2_signal_check(void);
const char *hammer2_breftype_to_str(uint8_t);
uid_t hammer2_inode_to_uid(const hammer2_inode_t *);
gid_t hammer2_inode_to_gid(const hammer2_inode_t *);

/* hammer2_vfsops.c */
hammer2_pfs_t *hammer2_pfsalloc(hammer2_chain_t *, const hammer2_inode_data_t *,
    hammer2_dev_t *);
void hammer2_pfsdealloc(hammer2_pfs_t *, int, int);
void hammer2_pfsfree(hammer2_pfs_t *);
void hammer2_pfsfree_scan(hammer2_dev_t *, int);
int hammer2_sync(struct super_block *, int);
int hammer2_vfs_sync_pmp(hammer2_pfs_t *, int);
void hammer2_sync_writers(hammer2_pfs_t *); /* Linux */
long hammer2_sync_mark(hammer2_pfs_t *, hammer2_inode_t *, long); /* Linux */
int hammer2_sync_whole(hammer2_pfs_t *);	/* Linux */
int hammer2_vfs_sync_dev(hammer2_pfs_t *, hammer2_dev_t *);
int hammer2_vfs_sync_devs(hammer2_pfs_t *);	/* Linux */
int hammer2_devvp_sync(hammer2_dev_t *, hammer2_devvp_t *);	/* Linux */
void hammer2_dev_flush_failed(hammer2_dev_t *, const char *, int);	/* Linux */
void hammer2_dev_unread(hammer2_chain_t *, int);	/* Linux */
int hammer2_sync_error(hammer2_pfs_t *, hammer2_inode_t *, int);	/* Linux */
void hammer2_voldata_lock(hammer2_dev_t *);
void hammer2_voldata_unlock(hammer2_dev_t *);
void hammer2_voldata_modify(hammer2_dev_t *);
void hammer2_voldata_modify_head(hammer2_dev_t *);	/* Linux */
loff_t hammer2_bdi_dirty_bytes(struct backing_dev_info *, bool, loff_t *);	/* Linux */
int hammer2_vfs_enospace(hammer2_inode_t *, loff_t, const struct cred *);
void hammer2_pfs_memory_wait(hammer2_pfs_t *);
void hammer2_pfs_memory_inc(hammer2_pfs_t *);
void hammer2_pfs_memory_wakeup(hammer2_pfs_t *, int);

/* hammer2_xops.c */
void hammer2_xop_ipcluster(hammer2_xop_t *, void *, int);
void hammer2_xop_readdir(hammer2_xop_t *, void *, int);
int hammer2_read_folio(struct file *, struct folio *);	/* Linux */
void hammer2_page_sums(hammer2_chain_t *, const char *);	/* Linux */

/* hammer2_savelog.c (Linux) */
void hammer2_save_changed(hammer2_inode_t *, bool);
void hammer2_save_wrote(hammer2_inode_t *, loff_t, size_t);
void hammer2_save_committed(hammer2_inode_t *, s64);
void hammer2_save_paid(hammer2_inode_t *);
bool hammer2_savelog_fsync(struct inode *);
/* Linux: a volume's additions, HAMMER2_VOL_OPT_SAVELOG and so on */
static inline uint64_t
hammer2_vol_opts(const hammer2_dev_t *hmp)
{
	return (hmp->voldata.version == HAMMER2_VOL_VERSION_OPTIONS ?
	    hmp->voldata.reserved00A0[0] : 0);
}
void hammer2_savelog_commit(hammer2_pfs_t *, u_int, u_int);
int hammer2_savelog_open(hammer2_dev_t *);
int hammer2_savelog_mount(struct super_block *, int);
void hammer2_savelog_free(hammer2_dev_t *);
void hammer2_savelog_forget(hammer2_dev_t *, hammer2_pfs_t *);
bool hammer2_save_room(hammer2_inode_t *);
void hammer2_page_lost(struct address_space *, int);
int hammer2_save_apply(struct inode *, loff_t, const char *, size_t, uint64_t);
struct dentry *hammer2_get_inode(struct super_block *, hammer2_tid_t, uint32_t);
void hammer2_read_random(struct file *, loff_t, size_t);	/* Linux */
bool hammer2_fault_window(struct vm_fault *);	/* Linux */
void hammer2_zlib_exit(void);				/* Linux */
void hammer2_lz4_exit(void);				/* Linux */
void hammer2_folio_dirty(struct folio *, size_t, size_t);	/* Linux */
void hammer2_grown_settle(struct inode *);	/* Linux */
bool hammer2_dirty_folio(struct address_space *, struct folio *);	/* Linux */
void hammer2_invalidate_folio(struct folio *, size_t, size_t);	/* Linux */
bool hammer2_release_folio(struct folio *, gfp_t);	/* Linux */
u64 hammer2_folio_dirty_bytes(struct folio *);	/* Linux */
u32 hammer2_folio_unmap(struct folio *);	/* Linux */
u32 hammer2_folio_write_start(struct folio *, u32);	/* Linux */
void hammer2_folio_write_done(struct folio *, size_t);	/* Linux */
void hammer2_folio_wait(struct folio *, size_t, size_t);	/* Linux */
bool hammer2_inode_writing(hammer2_inode_t *);	/* Linux */
int hammer2_inode_writeback(struct inode *, loff_t, loff_t);	/* Linux */
struct hammer2_wbatch;	/* Linux */
void hammer2_sync_send(hammer2_dev_t *, const u64 *, int);	/* Linux */
#define HAMMER2_SEND_LATER	16	/* Linux: blocks, a MiB */
#define HAMMER2_SEND_LARGE	64	/* Linux: where no program saves */
void hammer2_write_room(hammer2_inode_t *, hammer2_dev_t *,
    struct hammer2_wbatch *, bool);	/* Linux */
int hammer2_strategy_fill(hammer2_inode_t *, struct folio *, hammer2_key_t,
    char *);	/* Linux */
void hammer2_readahead(struct readahead_control *);	/* Linux */
extern struct workqueue_struct *hammer2_ra_wq;	/* Linux */
extern unsigned int hammer2_ra_lanes;	/* Linux */
extern unsigned int hammer2_folio_radix;	/* Linux */

#define HAMMER2_FOLIORADIX_MAX	21	/* Linux: 2 MiB, 32 blocks */
#define HAMMER2_PARTRADIX	12	/* Linux: the parts of a block, 4 KiB */
#define HAMMER2_DIO_PARTS	(HAMMER2_PBUFSIZE >> HAMMER2_PARTRADIX)

/* Linux: a folio of several blocks, each read and written by an XOP */
static inline bool
hammer2_folio_big(const struct folio *folio)
{
	return (folio_size(folio) > HAMMER2_PBUFSIZE);
}
void hammer2_xop_nresolve(hammer2_xop_t *, void *, int);
void hammer2_xop_unlink(hammer2_xop_t *, void *, int);
void hammer2_xop_nrename(hammer2_xop_t *, void *, int);
void hammer2_xop_scanlhc(hammer2_xop_t *, void *, int);
void hammer2_xop_scanall(hammer2_xop_t *, void *, int);
void hammer2_xop_lookup(hammer2_xop_t *, void *, int);
void hammer2_xop_delete(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_mkdirent(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_create(hammer2_xop_t *, void *, int);
void hammer2_inum_unclear(hammer2_pfs_t *);	/* Linux */
void hammer2_xop_inode_create_det(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_create_ins(hammer2_xop_t *, void *, int);
int hammer2_inode_insert_chain(hammer2_inode_t *, int, hammer2_tid_t,
    hammer2_chain_t **, hammer2_chain_t **);	/* Linux */
int hammer2_inode_destroy_chain(hammer2_inode_t *, int, hammer2_tid_t,
    hammer2_chain_t **);	/* Linux */
void hammer2_xop_inode_destroy(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_chain_sync(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_sync_flush(hammer2_xop_t *, void *, int);	/* Linux */
void hammer2_xop_inode_unlinkall(hammer2_xop_t *, void *, int);
void hammer2_xop_inode_connect(hammer2_xop_t *, void *, int);
void hammer2_xop_bmap(hammer2_xop_t *, void *, int);
void hammer2_xop_seek(hammer2_xop_t *, void *, int);	/* Linux */
int hammer2_seek_element(hammer2_inode_t *, int, struct hammer2_seek_req *);

/*
 * Linux: whether a device, or a PFS, is in error and takes no more writes.
 * hpanic has no device in scope and marks the module.  A write that fails
 * marks its device where it is found, hammer2_devvp_sync(), whichever
 * flush found it, and a PFS is in error when a device it has an element
 * on is: every PFS of that device at once, with no mark of its own to
 * fall behind.
 *
 * A slot of pfs_hmps[] names a device its PFS does not own.  A local
 * device stays while the PFS is mounted, since every element's device
 * carries a mount count from it.  A remote element's does not: its slot
 * empties when its link ends (hammer2_remote_detach()) with the PFS
 * still mounted.  So a frontend path reads a slot and looks at its
 * device inside one RCU read section, here and in hammer2_pfs_bdev(),
 * which hands out local devices only, and a connection's device is
 * freed a grace period after its last reference
 * (hammer2_remote_dev_free()).  The synchronization pass asks what a
 * slot holds the same way, hammer2_pfs_slot_is_conn(), where it does
 * not hold hammer2_mntlk, under which a slot is detached before its
 * device can go.  The remote element's own code takes the root
 * inode's cluster_spin and a reference instead.  An ioctl reads slot 0
 * of its mounted PFS as upstream's does: a connection's device is in
 * slot 0 only of a pass's source snapshot, which is not mounted
 * (hammer2_get_tree()).
 *
 * DEFER(a write on a PFS with a remote element): hammer2_vfs_enospace()
 * looks into each slot's device as upstream's does, with no read
 * section.  A PFS with a remote element mounts read-only, and a lease
 * holder empties its remote slots first, so no write reaches one.
 */
static __inline int
hammer2_dev_in_error(const hammer2_dev_t *hmp)
{
	return (READ_ONCE(hammer2_device_error) || READ_ONCE(hmp->wrerror));
}

static __inline int
hammer2_pfs_in_error(const hammer2_pfs_t *pmp)
{
	const hammer2_dev_t *hmp;
	int i, r = 0;

	if (READ_ONCE(hammer2_device_error))
		return (1);
	rcu_read_lock();
	for (i = 0; i < HAMMER2_MAXCLUSTER && r == 0; ++i) {
		hmp = READ_ONCE(pmp->pfs_hmps[i]);
		HAMMER2_DEBUG_SLOT_HOLD(hmp, i);
		if (hmp && READ_ONCE(hmp->wrerror))
			r = 1;
	}
	rcu_read_unlock();
	return (r);
}

/*
 * Linux: what the frontend's modifying entries refuse EIO, a device of the
 * PFS in error or a lease holder past its bound (hammer2_lease_down()).  The
 * sync thread and the syncer read hammer2_pfs_in_error() alone, since the
 * shutdown state leaves their writes to the demotion (doc/
 * LEASE_PROTOCOL_DESIGN.md, section 7); so do the commits under fsync and
 * syncfs (hammer2_fsync_commit(), hammer2_sync_fs_body()).  A holder past
 * its bound never reaches the first, hammer2_fsync_file() answering EIO
 * ahead of it; hammer2_sync_fs() runs the second and answers EIO after.
 */
static __inline int
hammer2_pfs_refuses(hammer2_pfs_t *pmp)
{
	return (hammer2_pfs_in_error(pmp) || hammer2_lease_down(pmp));
}

static __inline int
hammer2_pfs_slot_is_conn(const hammer2_pfs_t *pmp, int i)
{
	int r;

	rcu_read_lock();
	r = hammer2_dev_is_conn(READ_ONCE(pmp->pfs_hmps[i]));
	rcu_read_unlock();
	return (r);
}

/*
 * XXX no way to return multiple errnos.
 *
 * Linux: returns a POSITIVE errno, the module-internal convention (see
 * the header comment).  The VFS entry points negate it.
 */
static __inline int
hammer2_error_to_errno(int error)
{
	if (error == 0)
		return (0);
	else if (error & HAMMER2_ERROR_EIO)
		return (EIO);
	else if (error & HAMMER2_ERROR_CHECK)
		return (EDOM);
	else if (error & HAMMER2_ERROR_BADBREF)
		return (EIO); /* no EBADBREF */
	else if (error & HAMMER2_ERROR_ENOSPC)
		return (ENOSPC);
	else if (error & HAMMER2_ERROR_ENOENT)
		return (ENOENT);
	else if (error & HAMMER2_ERROR_ENOTEMPTY)
		return (ENOTEMPTY);
	else if (error & HAMMER2_ERROR_EAGAIN)
		return (EAGAIN);
	else if (error & HAMMER2_ERROR_ENOTDIR)
		return (ENOTDIR);
	else if (error & HAMMER2_ERROR_EISDIR)
		return (EISDIR);
	else if (error & HAMMER2_ERROR_EINPROGRESS)
		return (EINPROGRESS);
	else if (error & HAMMER2_ERROR_ETIMEDOUT)
		return (ETIMEDOUT);
	else if (error & HAMMER2_ERROR_ABORTED)
		return (EINTR);
	//else if (error & HAMMER2_ERROR_EOF)
	//	return (xxx);
	else if (error & HAMMER2_ERROR_EINVAL)
		return (EINVAL);
	else if (error & HAMMER2_ERROR_EEXIST)
		return (EEXIST);
	else if (error & HAMMER2_ERROR_EDEADLK)
		return (EIO);	/* XXX Linux: masters disagree, decision C */
	else if (error & HAMMER2_ERROR_ESRCH)
		return (ESRCH);
	else if (error & HAMMER2_ERROR_ENOTCONN)
		return (ENOTCONN);	/* XXX Linux: see the bit */
	else if (error & HAMMER2_ERROR_EOPNOTSUPP)
		return (EOPNOTSUPP);
	else
		return (EDOM);
}

static __inline int
hammer2_errno_to_error(int error)
{
	switch (error) {
	case 0:
		return (0);
	case EIO:
	case ENOMEM:	/* XXX Linux: a commit's, EINVAL below */
		return (HAMMER2_ERROR_EIO);
	case EDOM:
		return (HAMMER2_ERROR_CHECK);
	//case EIO:
	//	return (HAMMER2_ERROR_BADBREF);
	case ENOSPC:
		return (HAMMER2_ERROR_ENOSPC);
	case ENOENT:
		return (HAMMER2_ERROR_ENOENT);
	case ENOTEMPTY:
		return (HAMMER2_ERROR_ENOTEMPTY);
	case EAGAIN:
		return (HAMMER2_ERROR_EAGAIN);
	case ENOTDIR:
		return (HAMMER2_ERROR_ENOTDIR);
	case EISDIR:
		return (HAMMER2_ERROR_EISDIR);
	case EINPROGRESS:
		return (HAMMER2_ERROR_EINPROGRESS);
	case ETIMEDOUT:
		return (HAMMER2_ERROR_ETIMEDOUT);
	case EINTR:
		return (HAMMER2_ERROR_ABORTED);
	//case xxx:
	//	return (HAMMER2_ERROR_EOF);
	case EINVAL:
		return (HAMMER2_ERROR_EINVAL);
	case EEXIST:
		return (HAMMER2_ERROR_EEXIST);
	case EOPNOTSUPP:
		return (HAMMER2_ERROR_EOPNOTSUPP);
	case ENOTCONN:
		return (HAMMER2_ERROR_ENOTCONN);	/* XXX Linux */
	default:
		return (HAMMER2_ERROR_EINVAL);
	}
}

/*
 * Linux: FreeBSD bumps focus_dio->refs with atomic_add_32 here, which is
 * DragonFly's lockless convention leaking through; refs is protected by
 * the dio lock on the ports and hammer2_io_ref() takes it.
 */
static __inline const hammer2_media_data_t *
hammer2_xop_gdata(hammer2_xop_head_t *xop)
{
	hammer2_chain_t *focus = xop->cluster.focus;
	const void *data;

	if (focus->dio) {
		hammer2_mtx_sh(&focus->diolk);
		if ((xop->focus_dio = focus->dio) != NULL)
			hammer2_io_ref(xop->focus_dio);
		data = focus->data;
		hammer2_mtx_unlock(&focus->diolk);
	} else {
		data = focus->data;
	}

	return (data);
}

static __inline void
hammer2_xop_pdata(hammer2_xop_head_t *xop)
{
	if (xop->focus_dio)
		hammer2_io_putblk(&xop->focus_dio);
}

static __inline void
hammer2_assert_cluster(const hammer2_cluster_t *cluster)
{
	/*
	 * A cluster holds one chain per PFS in the set, and the array is
	 * HAMMER2_MAXCLUSTER wide, so the bound is the array's.
	 *
	 * This asserted nchains == 1, which made a multi-chain cluster a
	 * KASSERT failure before any of the code that handles one could
	 * run. Widening it is only sound because the state behind it was
	 * widened with it: hammer2_xop_alloc() now allocates a FIFO per
	 * chain rather than collect[0] alone, and hammer2_cluster_check()
	 * runs DragonFly's quorum passes rather than the single-chain
	 * short circuit. A bound relaxed without that backing would let
	 * nchains past a guard into code that indexes past its allocation,
	 * which is the failure this assert exists to catch.
	 *
	 * nchains > 1 is reachable and is exercised: hammer2_pfsalloc()
	 * appends at nchains and the super-root scan calls it once per
	 * PFS root chain, so a volume whose super-root lists more than
	 * one root chain for a PFS produces one. script/cluster-sync.sh
	 * builds that volume, a MASTER and a SLAVE sharing one cluster
	 * id across two devices, and doc/history/verification-record.md
	 * carries its readings. script/cluster-quorum.sh builds the other
	 * shape, two MASTERs of one cluster id, where pfs_nmasters is 2 and
	 * the quorum passes in hammer2_cluster_check() have to agree across
	 * both chains rather than accept the only master present. What is
	 * still unexercised is a quorum that cannot be met, a master absent
	 * from a cluster whose quorum needs it.
	 */
	KASSERTMSG(cluster->nchains >= 0 &&
	    cluster->nchains <= HAMMER2_MAXCLUSTER,
	    "unexpected cluster nchains %d", cluster->nchains);
}

static __inline void
hammer2_assert_inode_meta(const hammer2_inode_t *ip)
{
	KASSERTMSG(ip, "NULL ip");
	KASSERTMSG(ip->meta.type, "type 0");
}

/*
 * Linux: iscsi_crc32() is CRC-32C with the standard pre- and
 * post-inversion, and the kernel's crc32c() is the raw update with
 * neither, so both are applied here.  H0_VENDORED_LIBRARIES.md has the
 * vector that settles the polynomial (e3069283 for "123456789");
 * scripts/test-hammer2-checkalg.sh re-runs it.  The _ext form continues
 * a running value and has no caller in the core; kept for parity.
 */
#define hammer2_icrc32(buf, size)	(~crc32c(~0U, (buf), (size)))
#define hammer2_icrc32c(buf, size, crc)	(~crc32c(~(crc), (buf), (size)))

#endif /* !_FS_HAMMER2_HAMMER2_H_ */
