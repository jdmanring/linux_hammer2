/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2011-2022 The DragonFly Project.  All rights reserved.
 *
 * This code is derived from software contributed to The DragonFly Project
 * by Matthew Dillon <dillon@backplane.com>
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

#include <linux/bio.h>		/* Linux: the volume header's write */

#include "hammer2.h"

#define HAMMER2_FLUSH_DEPTH_LIMIT	60 /* stack recursion limit */

/*
 * Recursively flush the specified chain.  The chain is locked and
 * referenced by the caller and will remain so on return.  The chain
 * will remain referenced throughout but can temporarily lose its
 * lock during the recursion to avoid unnecessarily stalling user
 * processes.
 */
struct hammer2_flush_info {
	hammer2_chain_t *parent;
	int		depth;
	int		error; /* cumulative error */
	int		flags;
	bool		held;	/* XXX Linux: parent is locked, for the next call */
#ifdef HAMMER2_SCAN_DEBUG
	long		scan_count;
	long		scan_mod_count;
	long		scan_upd_count;
	long		scan_onf_count;
	long		scan_del_count;
	long		scan_btype[7];
#endif
};

typedef struct hammer2_flush_info hammer2_flush_info_t;

static int hammer2_flush_core(hammer2_flush_info_t *, hammer2_chain_t *, int);
static int hammer2_flush_recurse(hammer2_chain_t *, void *);

/*
 * Any per-pfs transaction initialization goes here.
 */
void
hammer2_trans_manage_init(hammer2_pfs_t *pmp)
{
}

/*
 * Transaction support for any modifying operation.  Transactions are used
 * in the pmp layer by the frontend and in the spmp layer by the backend.
 *
 * TRANS_ISFLUSH	- Flush transaction.  Interlocks against other flush
 *			  transactions.
 * TRANS_BUFCACHE	- Buffer cache transaction.  No interlock.
 */
/*
 * XXX trans_lock protects trans.flags.
 * DragonFly uses tsleep_interlock(9) here without taking mutex.
 * Other BSD's ultimately need to get rid of trans_lock.
 */
void
hammer2_trans_init(hammer2_pfs_t *pmp, uint32_t flags)
{
	uint32_t oflags, nflags;
	int dowait;

#ifndef INVARIANTS
	/*
	 * XXX Linux: nothing waits for a transaction that is no flush, and the
	 * assertion in hammer2_trans_done() alone reads their count.
	 */
	if ((flags & HAMMER2_TRANS_ISFLUSH) == 0)
		return;
#endif

	/*
	 * XXX Linux: the lock is for what waits, a flush, and for the wake of
	 * it.  The rest is the compare and swap, as in DragonFly.  One that
	 * is lost is tried again at once, as lib/lockref.c does: another task
	 * got through, and there is no holder to wait out.
	 */
	if (flags & HAMMER2_TRANS_ISFLUSH)
		hammer2_lk_ex(&pmp->trans_lock);
	for (;;) {
		oflags = pmp->trans.flags;
		cpu_ccfence();
		dowait = 0;

		if (flags & HAMMER2_TRANS_ISFLUSH) {
			/* Interlock against other flush transactions. */
			if (oflags & HAMMER2_TRANS_ISFLUSH) {
				nflags = oflags | HAMMER2_TRANS_WAITING;
				dowait = 1;
			} else {
				nflags = (oflags | flags) + 1;
			}
		} else if (flags & HAMMER2_TRANS_BUFCACHE) {
			/*
			 * Requesting strategy transaction from buffer-cache,
			 * or a VM getpages/putpages through the buffer cache.
			 * We must allow such transactions in all situations
			 * to avoid deadlocks.
			 */
			nflags = (oflags | flags) + 1;
		} else {
			/*
			 * Normal transaction.  We do not interlock against
			 * BUFCACHE or ISFLUSH.
			 *
			 * Note that vnode locks may be held going into
			 * this call.
			 *
			 * NOTE: Remember that non-modifying operations
			 *	 such as read, stat, readdir, etc, do
			 *	 not use transactions.
			 */
			nflags = (oflags | flags) + 1;
		}
		if (atomic_cmpset_int(&pmp->trans.flags, oflags, nflags)) {
			if (dowait == 0)
				break;
			hammer2_lkc_sleep(&pmp->trans_cv, &pmp->trans_lock,
			    "h2pmp_tr", 0);
			/* retry */
		}
		/* retry */
	}
	if (flags & HAMMER2_TRANS_ISFLUSH)
		hammer2_lk_unlock(&pmp->trans_lock);
}

/*
 * Start a sub-transaction, there is no 'subdone' function.  This will
 * issue a new modify_tid (mtid) for the current transaction, which is a
 * CLC (cluster level change) id and not a per-node id.
 *
 * This function must be called for each XOP when multiple XOPs are run in
 * sequence within a transaction.
 *
 * Callers typically update the inode with the transaction mtid manually
 * to enforce sequencing.
 */
hammer2_tid_t
hammer2_trans_sub(hammer2_pfs_t *pmp)
{
	hammer2_tid_t mtid;

	mtid = atomic_fetchadd_64(&pmp->modify_tid, 1);

	return (mtid);
}

void
hammer2_trans_setflags(hammer2_pfs_t *pmp, uint32_t flags)
{
	atomic_set_int(&pmp->trans.flags, flags);
}

/*
 * Typically used to clear trans flags asynchronously.  If TRANS_WAITING
 * is in the mask, and was previously set, this function will wake up
 * any waiters.
 */
void
hammer2_trans_clearflags(hammer2_pfs_t *pmp, uint32_t flags)
{
	uint32_t oflags, nflags;

	hammer2_lk_ex(&pmp->trans_lock);
	for (;;) {
		oflags = pmp->trans.flags;
		cpu_ccfence();
		nflags = oflags & ~flags;
		if (atomic_cmpset_int(&pmp->trans.flags, oflags, nflags)) {
			if ((oflags ^ nflags) & HAMMER2_TRANS_WAITING)
				hammer2_lkc_wakeup(&pmp->trans_cv);
			break;
		}
		cpu_pause();
		/* retry */
	}
	hammer2_lk_unlock(&pmp->trans_lock);
}

void
hammer2_trans_done(hammer2_pfs_t *pmp, uint32_t flags)
{
	uint32_t oflags, nflags;
	int locked = 0;	/* Linux */

#ifndef INVARIANTS
	if ((flags & HAMMER2_TRANS_ISFLUSH) == 0)
		return;		/* XXX Linux: hammer2_trans_init() */
#endif

	/*
	 * Clean-up the transaction.  Wakeup any waiters when finishing
	 * a flush transaction or transitioning the non-flush transaction
	 * count from 2->1 while a flush transaction is pending.
	 */
	for (;;) {
		oflags = pmp->trans.flags;
		cpu_ccfence();
		KKASSERT(oflags & HAMMER2_TRANS_MASK);

		nflags = (oflags - 1) & ~flags;
		if (flags & HAMMER2_TRANS_ISFLUSH)
			nflags &= ~HAMMER2_TRANS_WAITING;

		if ((oflags & (HAMMER2_TRANS_ISFLUSH|HAMMER2_TRANS_MASK)) ==
		    (HAMMER2_TRANS_ISFLUSH|2))
			nflags &= ~HAMMER2_TRANS_WAITING;

		/*
		 * XXX Linux: a waiter sets the flag and joins the queue under
		 * the lock, so the wake that clears it is made under it too.
		 */
		if (((oflags ^ nflags) & HAMMER2_TRANS_WAITING) && !locked) {
			hammer2_lk_ex(&pmp->trans_lock);
			locked = 1;
			continue;
		}

		if (atomic_cmpset_int(&pmp->trans.flags, oflags, nflags)) {
			if ((oflags ^ nflags) & HAMMER2_TRANS_WAITING)
				hammer2_lkc_wakeup(&pmp->trans_cv);
			break;
		}
		/* retry */
	}
	if (locked)
		hammer2_lk_unlock(&pmp->trans_lock);
}

/*
 * Obtain new, unique inode number (not serialized by caller).
 */
hammer2_tid_t
hammer2_trans_newinum(hammer2_pfs_t *pmp)
{
	hammer2_tid_t tid;

	tid = atomic_fetchadd_64(&pmp->inode_tid, 1);

	return (tid);
}

/*
 * Assert that a strategy call is ok here.  Currently we allow strategy
 * calls in all situations, including during flushes.
 */
void
hammer2_trans_assert_strategy(hammer2_pfs_t *pmp)
{
#if 0
	KKASSERT((pmp->trans.flags & HAMMER2_TRANS_ISFLUSH) == 0);
#endif
}

/*
 * Flush the chain and all modified sub-chains through the specified
 * synchronization point, propagating blockref updates back up.  As
 * part of this propagation, mirror_tid and inode/data usage statistics
 * propagates back upward.
 *
 * Returns a HAMMER2 error code, 0 if no error.  Note that I/O errors from
 * buffers dirtied during the flush operation can occur later.
 *
 * modify_tid (clc - cluster level change) is not propagated.
 * update_tid (clc) is used for validation and is not propagated by this
 * function.
 *
 * This routine can be called from several places but the most important
 * is from VFS_SYNC (frontend) via hammer2_xop_inode_flush (backend).
 *
 * chain is locked on call and will remain locked on return.  The chain's
 * UPDATE flag indicates that its parent's block table (which is not yet
 * part of the flush) should be updated.
 *
 * flags:
 *	HAMMER2_FLUSH_TOP	Indicates that this is the top of the flush.
 *				Is cleared for the recursion.
 *	HAMMER2_FLUSH_ALL	Recurse everything.
 *	HAMMER2_FLUSH_INODE_STOP
 *				Stop at PFS inode or normal inode boundary.
 */
int
hammer2_flush(hammer2_chain_t *chain, int flags)
{
	hammer2_flush_info_t info;
	int loops;

	/*
	 * Execute the recursive flush and handle deferrals.
	 *
	 * Chains can be ridiculously long (thousands deep), so to
	 * avoid blowing out the kernel stack the recursive flush has a
	 * depth limit.  Elements at the limit are placed on a list
	 * for re-execution after the stack has been popped.
	 */
	bzero(&info, sizeof(info));
	info.flags = flags & ~HAMMER2_FLUSH_TOP;

	/*
	 * Calculate parent (can be NULL), if not NULL the flush core
	 * expects the parent to be referenced so it can easily lock/unlock
	 * it without it getting ripped up.
	 */
	if ((info.parent = chain->parent) != NULL)
		hammer2_chain_ref(info.parent);

	/*
	 * Extra ref needed because flush_core expects it when replacing
	 * chain.
	 */
	hammer2_chain_ref(chain);
	loops = 0;

	for (;;) {
		/*
		 * [re]flush chain as the deep recursion may have generated
		 * additional modifications.
		 */
		if (info.parent != chain->parent) {
			/*
			 * info.parent is NULL on the first iteration when
			 * chain had no parent at entry (line 309 above), and
			 * the guard is the same one lines 342 and 368 in this
			 * function already use.  Without it the first
			 * iteration of a root chain's re-flush -- or any
			 * iteration whose held parent was detached mid-pass
			 * -- dereferences NULL in hammer2_chain_drop()'s
			 * entry KKASSERT.
			 */
			if (info.parent)
				hammer2_chain_drop(info.parent);
			info.parent = chain->parent;
			/*
			 * XXX Linux: chain->parent can be NULL here -- the
			 * entry above guards the same pointer for the same
			 * reason, and this file states it twice more
			 * ("chain->parent can be NULL, usually due to
			 * destroy races or detached inodes", and the
			 * KKASSERT below).  A parent detached during the
			 * pass reaches this assignment as NULL and the
			 * unguarded ref faults; the guest wedged with
			 * 82718 modified chains left.  Upstream FreeBSD
			 * has the same unguarded line, so this is the
			 * guard its own entry already applies, not a new
			 * shape.
			 */
			if (info.parent)
				hammer2_chain_ref(info.parent);
		}
		if (hammer2_flush_core(&info, chain, flags) == 0)
			break;

		if (++loops % 1000 == 0)
			hprintf("excessive loops\n");
	}
#ifdef HAMMER2_SCAN_DEBUG
	if (info.scan_count >= 10)
		hprintf("scan_count %ld (%ld,%ld,%ld,%ld) "
		    "bt(%ld,%ld,%ld,%ld,%ld,%ld)\n",
		    info.scan_count,
		    info.scan_mod_count,
		    info.scan_upd_count,
		    info.scan_onf_count,
		    info.scan_del_count,
		    info.scan_btype[1],
		    info.scan_btype[2],
		    info.scan_btype[3],
		    info.scan_btype[4],
		    info.scan_btype[5],
		    info.scan_btype[6]);
#endif
	/*
	 * XXX Linux: lever 2's latch (doc/SYNC_DESIGN.md, the amendment's
	 * item 1).  A failed flush can leave a written chain's parent
	 * unupdated with nothing to flush it again, and the sync above it
	 * returns 0, so the device refuses every candidate until it is
	 * mounted again.  Set here, since the lastdrop caller discards the
	 * return.
	 */
	if (info.error)
		atomic_set_int(&chain->hmp->flush_failed, 1);
	/* Linux: what is torn down is not left out of anything */
	if ((chain->flags & HAMMER2_CHAIN_DESTROY) == 0)
		hammer2_dev_unread(chain, info.error);
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: sync_veto_hook 5, the latch as a failed flush sets it */
	if (READ_ONCE(chain->hmp->dbg_latch_hook) &&
	    xchg(&chain->hmp->dbg_latch_hook, 0))
		atomic_set_int(&chain->hmp->flush_failed, 1);
#endif
	hammer2_chain_drop(chain);
	if (info.parent)
		hammer2_chain_drop(info.parent);

	return (info.error);
}

/*
 * Linux: hammer2_icrc32() over the header but its last word.  A commit changes
 * its two ends and not the 56 KiB between them, which the code went over again
 * at every fsync(2).  A CRC is linear: over the middle it is what it is of the
 * middle begun at 0, xor what the state ahead of it becomes over as many
 * zeros, which is the xor of what each of its bits becomes.  Both are kept
 * until a row changes.  The volume data lock is held.
 */
static uint32_t
hammer2_volhdr_icrc(hammer2_dev_t *hmp)
{
	const char *vol = (const char *)&hmp->voldata;
	const char *zero = page_address(ZERO_PAGE(0));
	const int last = HAMMER2_VOLUME_BYTES - HAMMER2_VOLHDR_END;
	uint32_t crc, mid;
	int i, off;

	if (hmp->volmid_gen != hmp->volrow_gen) {
		hmp->volmid_crc = crc32c(0, vol + HAMMER2_VOLHDR_END,
		    last - HAMMER2_VOLHDR_END);
		for (i = 0; i < 32; ++i) {
			crc = 1U << i;
			for (off = HAMMER2_VOLHDR_END; off < last;
			    off += HAMMER2_VOLHDR_END)
				crc = crc32c(crc, zero, HAMMER2_VOLHDR_END);
			hmp->volmid_shift[i] = crc;
		}
		hmp->volmid_gen = hmp->volrow_gen;
	}
	crc = crc32c(~0U, vol, HAMMER2_VOLHDR_END);
	mid = hmp->volmid_crc;
	for (i = 0; i < 32; ++i)
		mid ^= hmp->volmid_shift[i] & -(crc >> i & 1);
	crc = ~crc32c(mid, vol + last, HAMMER2_VOLUME_ICRCVH_SIZE - last);
#if defined(HAMMER2_LOCKDEBUG)
	WARN_ONCE(crc != hammer2_icrc32(vol, HAMMER2_VOLUME_ICRCVH_SIZE),
	    "hammer2: the volume header's check code is not its own\n");
#endif

	return (crc);
}

/* Linux: a volume header, or its two ends where the rows are the same. */
static void
hammer2_volhdr_copy(hammer2_volume_data_t *dst,
    const hammer2_volume_data_t *src, bool whole)
{
	const size_t last = HAMMER2_VOLUME_BYTES - HAMMER2_VOLHDR_END;

	if (whole) {
		*dst = *src;
		return;
	}
	memcpy(dst, src, HAMMER2_VOLHDR_END);
	memcpy((char *)dst + last, (const char *)src + last,
	    HAMMER2_VOLHDR_END);
}

/*
 * Linux: takes a chain that is being torn down, and whose content or whose
 * parent's cannot be read, out of the flusher's hands: nothing names its block
 * any more, so nothing is written and the drop frees it.
 */
static void
hammer2_flush_scrap(hammer2_chain_t *chain)
{
	atomic_set_int(&chain->flags, HAMMER2_CHAIN_DESTROY);
	if (chain->flags & HAMMER2_CHAIN_MODIFIED) {
		atomic_set_int(&chain->flags, HAMMER2_CHAIN_UNNAMED);
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_MODIFIED);
		this_cpu_add(hammer2_count_chain_modified, -1);
		hammer2_pfs_memory_wakeup(chain->pmp, -1);
		hammer2_io_dedup_delete(chain->hmp, chain->bref.type,
		    chain->bref.data_off, chain->bytes);
	}
	atomic_clear_int(&chain->flags, HAMMER2_CHAIN_UPDATE |
	    HAMMER2_CHAIN_BLKMAPPED | HAMMER2_CHAIN_BLKMAPUPD);
}

/*
 * Linux: the children of (chain) that want the flush, the only one where one
 * alone was noted (hammer2_chain_flush_note()).  Its core.spin is held.
 */
static void
hammer2_flush_children(hammer2_chain_t *chain, hammer2_flush_info_t *info)
{
	hammer2_chain_t *one = chain->core.flush_one;
	bool alone = one && one != HAMMER2_FLUSH_MANY &&
	    (chain->flags & HAMMER2_CHAIN_DESTROY) == 0;
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_chain_t *c;

	/* who has just flagged one and not noted it yet holds a lock of it */
	if (alone) {
		++hammer2_flush_ones;
		RB_FOREACH(c, hammer2_chain_tree, &chain->core.rbtree)
			WARN_ONCE(c != one &&
			    (c->flags & HAMMER2_CHAIN_FLUSH_MASK) &&
			    !hammer2_mtx_islocked(&c->lock) &&
			    !rwlock_is_contended(&chain->core.spin.lock) &&
			    (c->flags & HAMMER2_CHAIN_FLUSH_MASK),
			    "hammer2: chain %016llx/%d type %d flags %08x wants the flush and was not noted\n",
			    (long long)c->bref.key, c->bref.keybits,
			    c->bref.type, c->flags);
	}
#endif
	chain->core.flush_one = NULL;
	if (alone)
		hammer2_flush_recurse(one, info);
	else
		RB_SCAN(hammer2_chain_tree, &chain->core.rbtree, NULL,
		    hammer2_flush_recurse, info);
}

/*
 * This is the core of the chain flushing code.  The chain is locked by the
 * caller and must also have an extra ref on it by the caller, and remains
 * locked and will have an extra ref on return.  info.parent is referenced
 * but not locked, or locked where info.held says so (XXX Linux), and is on
 * return as it was.
 *
 * Upon return, the caller can test the UPDATE bit on the chain to determine
 * if the parent needs updating.
 *
 * If non-zero is returned, the chain's parent changed during the flush and
 * the caller must retry the operation.
 *
 * (1) Determine if this node is a candidate for the flush, return if it is
 *     not.  fchain and vchain are always candidates for the flush.
 *
 * (2) If we recurse too deep the chain is entered onto the deferral list and
 *     the current flush stack is aborted until after the deferral list is
 *     run.
 *
 * (3) Recursively flush live children (rbtree).  This can create deferrals.
 *     A successful flush clears the MODIFIED and UPDATE bits on the children
 *     and typically causes the parent to be marked MODIFIED as the children
 *     update the parent's block table.  A parent might already be marked
 *     MODIFIED due to a deletion (whos blocktable update in the parent is
 *     handled by the frontend), or if the parent itself is modified by the
 *     frontend for other reasons.
 *
 * (4) Permanently disconnected sub-trees are cleaned up by the front-end.
 *     Deleted-but-open inodes can still be individually flushed via the
 *     filesystem syncer.
 *
 * (5) Delete parents on the way back up if they are normal indirect blocks
 *     and have no children.
 *
 * (6) Note that an unmodified child may still need the block table in its
 *     parent updated (e.g. rename/move).  The child will have UPDATE set
 *     in this case.
 *
 *		WARNING ON BREF MODIFY_TID/MIRROR_TID
 *
 * blockref.modify_tid is consistent only within a PFS, and will not be
 * consistent during synchronization.  mirror_tid is consistent across the
 * block device regardless of the PFS.
 */
static int
hammer2_flush_core(hammer2_flush_info_t *info, hammer2_chain_t *chain,
    int flags)
{
	hammer2_dev_t *hmp = chain->hmp;
	hammer2_chain_t *parent;
	hammer2_blockref_t *base;
	hammer2_inode_data_t *ipdata;
	int count, save_error, retry = 0;
	const bool held = info->held;	/* XXX Linux: see hammer2_flush_recurse() */
	bool upkeep;	/* Linux */

	info->held = false;

	/*
	 * Optimize downward recursion to locate nodes needing action.
	 * Nothing to do if none of these flags are set.
	 */
	if ((chain->flags & HAMMER2_CHAIN_FLUSH_MASK) == 0)
		return (0);

	/* NOTE: parent can be NULL, usually due to destroy races. */
	parent = info->parent;
	KKASSERT(chain->parent == parent);

	/*
	 * Downward search recursion.
	 *
	 * We must be careful on cold stops, which often occur on inode
	 * boundaries due to the way hammer2_vfs_sync() sequences the flush.
	 * Be sure to issue an appropriate chain_setflush()
	 */
	/*
	 * XXX Linux: the read of chain->pmp->mp below faults when a filled
	 * volume is unmounted, on a PFS this teardown has already freed.
	 * The pointer is not NULL, so the test cannot tell. Name the chain
	 * carrying it, which the oops does not: it reports the address and
	 * the instruction and nothing about what held them. Compiled away
	 * without HAMMER2_LOCKDEBUG, and it does not change what happens
	 * next, so the fault it describes still occurs.
	 */
	if (chain->pmp && hammer2_dbg_pmp_dead(chain->pmp))
		hprintf("%s chain %016llx/%d holds freed pmp, flags %08x\n",
		    hammer2_breftype_to_str(chain->bref.type),
		    (long long)chain->bref.key, chain->bref.keybits,
		    chain->flags);

	if ((chain->flags & HAMMER2_CHAIN_PFSBOUNDARY) &&
	    (flags & HAMMER2_FLUSH_ALL) == 0 &&
	    (flags & HAMMER2_FLUSH_TOP) == 0 &&
	    chain->pmp && chain->pmp->mp) {
		/*
		 * If FLUSH_ALL is not specified the caller does not want
		 * to recurse through PFS roots that have been mounted.
		 *
		 * (If the PFS has not been mounted there may not be
		 *  anything monitoring its chains and its up to us
		 *  to flush it).
		 *
		 * The typical sequence is to flush dirty PFS's starting at
		 * their root downward, then flush the device root (vchain).
		 * It is this second flush that typically leaves out the
		 * ALL flag.
		 *
		 * However we must still process the PFSROOT chains for block
		 * table updates in their parent (which IS part of our flush).
		 *
		 * NOTE: The volume root, vchain, does not set PFSBOUNDARY.
		 *
		 * NOTE: We must re-set ONFLUSH in the parent to retain if
		 *	 this chain (that we are skipping) requires work.
		 */
		if (chain->flags & (HAMMER2_CHAIN_ONFLUSH |
		    HAMMER2_CHAIN_DESTROY | HAMMER2_CHAIN_MODIFIED))
			hammer2_chain_setflush_child(chain);	/* Linux */
		goto done;
	} else if (chain->bref.type == HAMMER2_BREF_TYPE_INODE &&
	    (flags & HAMMER2_FLUSH_INODE_STOP) &&
	    (flags & HAMMER2_FLUSH_ALL) == 0 &&
	    (flags & HAMMER2_FLUSH_TOP) == 0 &&
	    chain->pmp && chain->pmp->mp) {
		/*
		 * When FLUSH_INODE_STOP is specified we are being asked not
		 * to include any inode changes for inodes we encounter,
		 * with the exception of the inode that the flush began with.
		 * So: INODE, INODE_STOP, and TOP==0 basically.
		 *
		 * Dirty inodes are flushed based on the hammer2_inode
		 * in-memory structure, issuing a chain_setflush() here
		 * will only cause unnecessary traversals of the topology.
		 */
		goto done;
	} else if (info->depth == HAMMER2_FLUSH_DEPTH_LIMIT) {
		/* Recursion depth reached. */
		hpanic("flush depth limit");
		info->error |= HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
		goto done;
	} else if (chain->flags &
	    (HAMMER2_CHAIN_ONFLUSH | HAMMER2_CHAIN_DESTROY)) {
		/*
		 * Downward recursion search (actual flush occurs bottom-up).
		 * pre-clear ONFLUSH.  It can get set again due to races or
		 * flush errors, which we want so the scan finds us again in
		 * the next flush.
		 *
		 * We must also recurse if DESTROY is set so we can finally
		 * get rid of the related children, otherwise the node will
		 * just get re-flushed on lastdrop.
		 *
		 * WARNING!  The recursion will unlock/relock info->parent
		 *	     (which is 'chain'), potentially allowing it
		 *	     to be ripped up.
		 */
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_ONFLUSH);
		smp_mb__after_atomic();	/* XXX Linux: see hammer2_flush_recurse() */
		save_error = info->error;
		info->error = 0;
		info->parent = chain;

		/*
		 * We may have to do this twice to catch any indirect
		 * block maintenance that occurs.
		 */
		hammer2_spin_ex(&chain->core.spin);
		hammer2_flush_children(chain, info);	/* XXX Linux: RB_SCAN */
		if (chain->flags & HAMMER2_CHAIN_ONFLUSH) {
			atomic_clear_int(&chain->flags, HAMMER2_CHAIN_ONFLUSH);
			smp_mb__after_atomic();		/* XXX Linux */
			hammer2_flush_children(chain, info);
		}
		hammer2_spin_unex(&chain->core.spin);
		info->parent = parent;

		/*
		 * Re-set the flush bits if the flush was incomplete or
		 * an error occurred.  If an error occurs it is typically
		 * an allocation error.  Errors do not cause deferrals.
		 */
		if (info->error)
			hammer2_chain_setflush(chain);
		/*
		 * XXX Linux: the root of a PFS goes into its parent whole or
		 * not at all.  With one of its index blocks refused room and
		 * the next one not, the volume header, this sync's or another
		 * PFS's, committed one half of a rename.
		 */
		if (info->error && (chain->flags & HAMMER2_CHAIN_PFSBOUNDARY) &&
		    (flags & HAMMER2_FLUSH_TOP) &&
		    (flags & HAMMER2_FLUSH_FSSYNC))
			goto done;
		info->error |= save_error;

		/*
		 * If we lost the parent->chain association we have to
		 * stop processing this chain because it is no longer
		 * in this recursion.  If it moved, it will be handled
		 * by the ONFLUSH flag elsewhere.
		 */
		/*
		 * XXX Linux: not so for the chain a flush began with.  Its
		 * ONFLUSH is clear and a sync's flush of the root stops at an
		 * inode, so nothing else would flush it.  The sync's helpers
		 * insert inodes beside this one, and the indirect block made
		 * for an insert can take it over while it is unlocked for its
		 * children.  The caller takes up the new parent, and that is
		 * not worth a line in the log.
		 */
		if (chain->parent != parent) {
			retry = !!(flags & HAMMER2_FLUSH_TOP);
			if (!retry)
				hprintf("lost child2\n");
			goto done;
		}
	}

	/*
	 * Now we are in the bottom-up part of the recursion.
	 *
	 * We continue to try to update the chain on lower-level errors, but
	 * the flush code may decide not to flush the volume root.
	 *
	 * XXX should we continue to try to update the chain if an error
	 *     occurred?
	 */

	/*
	 * Both parent and chain must be locked in order to flush chain,
	 * in order to properly update the parent under certain conditions.
	 *
	 * In addition, we can't safely unlock/relock the chain once we
	 * start flushing the chain itself, which we would have to do later
	 * on in order to lock the parent if we didn't do that now.
	 */
	/* XXX Linux: tried from below first, as hammer2_chain_getparent() does */
	if (!held && (parent == NULL || hammer2_chain_lock(parent,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_NONBLOCK) != 0)) {
		hammer2_chain_ref_hold(chain);
		hammer2_chain_unlock(chain);
		if (parent)
			hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		hammer2_chain_lock(chain, HAMMER2_RESOLVE_MAYBE);
		hammer2_chain_drop_unhold(chain);
	}

	/*
	 * XXX Linux: what is torn down needs no content.  Upstream refuses it
	 * below, the chain stays under its parent with its flags, and
	 * hammer2_chain_lastdrop() flushes the parent again without end.
	 */
	if (((parent && parent->error) || chain->error) &&
	    chain->parent == parent && (parent ?
	    parent->flags : chain->flags) & HAMMER2_CHAIN_DESTROY) {
		hammer2_flush_scrap(chain);
		goto skipupdate;
	}

	/* Can't process if we can't access their content. */
	if ((parent && parent->error) || chain->error) {
		hprintf("chain error during flush\n");
		info->error |= chain->error;
		if (parent) {
			info->error |= parent->error;
			if (!held)
				hammer2_chain_unlock(parent);
		}
		goto done;
	}

	if (chain->parent != parent) {
		if (!(flags & HAMMER2_FLUSH_TOP))	/* Linux: as above */
			hprintf("lost child3\n");
		KKASSERT(parent != NULL);
		if (!held)
			hammer2_chain_unlock(parent);
		retry = 1;
		goto done;
	}

	/*
	 * Propagate the DESTROY flag downwards.  This dummies up the flush
	 * code and tries to invalidate related buffer cache buffers to
	 * avoid the disk write.
	 */
	if (parent && (parent->flags & HAMMER2_CHAIN_DESTROY))
		atomic_set_int(&chain->flags, HAMMER2_CHAIN_DESTROY);

	/*
	 * XXX Linux: the upkeep the update below asks for runs ahead of the
	 * check value where the block is modified.  A block found empty or
	 * merged into its parent is let go as it is.  With its modified bit
	 * gone, upstream's order gives it a new block and copies it there,
	 * to be deleted at once, and leaves the first to be written.
	 */
	upkeep = chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT && parent &&
	    (parent->flags & HAMMER2_CHAIN_DESTROY) == 0 &&
	    (chain->flags & HAMMER2_CHAIN_MODIFIED) &&
	    (chain->flags & HAMMER2_CHAIN_UPDATE);
	if (upkeep && hammer2_chain_indirect_maintenance(parent, chain))
		goto skipupdate;

	/*
	 * Dispose of the modified bit.
	 *
	 * If parent is present, the UPDATE bit should already be set.
	 * UPDATE should already be set.
	 * bref.mirror_tid should already be set.
	 */
	if (chain->flags & HAMMER2_CHAIN_MODIFIED) {
		KKASSERT((chain->flags & HAMMER2_CHAIN_UPDATE) ||
		    chain->parent == NULL);
		/* XXX Linux: until the parent's table has the block, below */
		atomic_set_int(&chain->flags, HAMMER2_CHAIN_UNNAMED);
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_MODIFIED);
		this_cpu_add(hammer2_count_chain_modified, -1);
		hammer2_pfs_memory_wakeup(chain->pmp, -1);  /* XXX Linux: upstream's */

		/*
		 * Issue the flush.  This is indirect via the DIO.
		 *
		 * NOTE: A DELETED node that reaches this point must be
		 *	 flushed for synchronization point consistency.
		 *
		 * NOTE: Even though MODIFIED was already set, the related DIO
		 *	 might not be dirty due to a system buffer cache
		 *	 flush and must be set dirty if we are going to make
		 *	 further modifications to the buffer.  Chains with
		 *	 embedded data don't need this.
		 */
		if (chain->bref.type != HAMMER2_BREF_TYPE_DATA)
			debug_hprintf("flush %s chain %016llx %016llx/%d\n",
			    hammer2_breftype_to_str(chain->bref.type),
			    (long long)chain->bref.data_off,
			    (long long)chain->bref.key, chain->bref.keybits);

		/*
		 * Update chain CRCs for flush.
		 *
		 * NOTE: Volume headers are NOT flushed here as they require
		 *	 special processing.
		 */
		switch (chain->bref.type) {
		case HAMMER2_BREF_TYPE_FREEMAP:
			/*
			 * Update the volume header's freemap_tid to the
			 * freemap's flushing mirror_tid.
			 *
			 * (note: embedded data, do not call setdirty)
			 */
			KKASSERT(hmp->vchain.flags & HAMMER2_CHAIN_MODIFIED);
			KKASSERT(chain == &hmp->fchain);
			hmp->voldata.freemap_tid = chain->bref.mirror_tid;
			debug_hprintf("sync freemap mirror_tid %016llx\n",
			    (long long)chain->bref.mirror_tid);

			/*
			 * The freemap can be flushed independently of the
			 * main topology, but for the case where it is
			 * flushed in the same transaction, and flushed
			 * before vchain (a case we want to allow for
			 * performance reasons), make sure modifications
			 * made during the flush under vchain use a new
			 * transaction id.
			 *
			 * Otherwise the mount recovery code will get confused.
			 */
			++hmp->voldata.mirror_tid;
			break;
		case HAMMER2_BREF_TYPE_VOLUME:
			/*
			 * The free block table is flushed by
			 * hammer2_vfs_sync() before it flushes vchain.
			 * We must still hold fchain locked while copying
			 * voldata to volsync, however.
			 *
			 * These do not error per-say since their data does
			 * not need to be re-read from media on lock.
			 *
			 * (note: embedded data, do not call setdirty)
			 */
			hammer2_chain_lock(&hmp->fchain,
			    HAMMER2_RESOLVE_ALWAYS);
			hammer2_voldata_lock(hmp);
			debug_hprintf("sync volume mirror_tid %016llx\n",
			    (long long)chain->bref.mirror_tid);

			/*
			 * Update the volume header's mirror_tid to the
			 * main topology's flushing mirror_tid.  It is
			 * possible that voldata.mirror_tid is already
			 * beyond bref.mirror_tid due to the bump we made
			 * above in BREF_TYPE_FREEMAP.
			 */
			if (hmp->voldata.mirror_tid < chain->bref.mirror_tid)
				hmp->voldata.mirror_tid =
				    chain->bref.mirror_tid;

			/*
			 * The volume header is flushed manually by the
			 * syncer, not here.  All we do here is adjust the
			 * crc's.
			 */
			KKASSERT(chain->data != NULL);
			KKASSERT(chain->dio == NULL);

			hmp->voldata.icrc_sects[HAMMER2_VOL_ICRC_SECT1] =
			    hammer2_icrc32((char *)&hmp->voldata +
			    HAMMER2_VOLUME_ICRC1_OFF,
			    HAMMER2_VOLUME_ICRC1_SIZE);
			hmp->voldata.icrc_sects[HAMMER2_VOL_ICRC_SECT0] =
			    hammer2_icrc32((char *)&hmp->voldata +
			    HAMMER2_VOLUME_ICRC0_OFF,
			    HAMMER2_VOLUME_ICRC0_SIZE);
			hmp->voldata.icrc_volheader =
			    hammer2_volhdr_icrc(hmp);	/* Linux */
			debug_hprintf("sync volhdr %016llx %016llx\n",
			    (long long)hmp->voldata.mirror_tid,
			    (long long)hmp->vchain.bref.mirror_tid);
			/* Linux: whole where a row changed since the last */
			hammer2_volhdr_copy(&hmp->volsync, &hmp->voldata,
			    hmp->volsync_gen != hmp->volrow_gen);
			hmp->volsync_gen = hmp->volrow_gen;
			atomic_set_int(&chain->flags, HAMMER2_CHAIN_VOLUMESYNC);
			hammer2_voldata_unlock(hmp);
			hammer2_chain_unlock(&hmp->fchain);
			break;
		case HAMMER2_BREF_TYPE_DATA:
			/*
			 * Data elements have already been flushed via the
			 * logical file buffer cache.  Their hash was set in
			 * the bref by the vop_write code.  Do not re-dirty.
			 *
			 * Make sure any device buffer(s) have been flushed
			 * out here (there aren't usually any to flush) XXX.
			 */
			break;
		case HAMMER2_BREF_TYPE_INDIRECT:
		case HAMMER2_BREF_TYPE_FREEMAP_NODE:
		case HAMMER2_BREF_TYPE_FREEMAP_LEAF:
			/*
			 * Buffer I/O will be cleaned up when the volume is
			 * flushed (but the kernel is free to flush it before
			 * then, as well).
			 *
			 * XXX Linux: the check value is the block's by this
			 * very computation, so it is kept as one that passed.
			 * The chain is let go after the flush, and the next
			 * change below it looked the block up and hashed it
			 * again, once for each level and each fsync(2).
			 */
			hammer2_chain_setcheck(chain, chain->data);
			hammer2_io_setgood(chain->dio, &chain->bref);
			hammer2_chain_tested(chain);
			break;
		case HAMMER2_BREF_TYPE_DIRENT:
			/*
			 * A directory entry can use the check area to store
			 * the filename for filenames <= 64 bytes, don't blow
			 * it up!
			 */
			if (chain->bytes)
				hammer2_chain_setcheck(chain, chain->data);
			break;
		case HAMMER2_BREF_TYPE_INODE:
			/*
			 * NOTE: We must call io_setdirty() to make any late
			 *	 changes to the inode data, the system might
			 *	 have already flushed the buffer.
			 */
			if (chain->data->ipdata.meta.op_flags &
			    HAMMER2_OPFLAG_PFSROOT) {
				/*
				 * non-NULL pmp if mounted as a PFS.  We must
				 * sync fields cached in the pmp? XXX
				 */
				hammer2_io_setdirty(chain->dio,
				    chain->bref.data_off,
				    chain->bytes, true);	/* XXX Linux: which part */
				ipdata = &chain->data->ipdata;
				if (chain->pmp)
					ipdata->meta.pfs_inum =
					    chain->pmp->inode_tid;
			} else {
				/* Can't be mounted as a PFS. */
			}
			hammer2_chain_setcheck(chain, chain->data);
			hammer2_chain_tested(chain);	/* XXX Linux: as above */
			hammer2_io_named(chain->dio);	/* XXX Linux */
			break;
		default:
			hpanic("bad blockref type %d", chain->bref.type);
			info->error |= HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			break;
		}

		/*
		 * If the chain was destroyed try to avoid unnecessary I/O
		 * that might not have yet occurred.  Remove the data range
		 * from dedup candidacy and attempt to invalidation that
		 * potentially dirty portion of the I/O buffer.
		 */
		if (chain->flags & HAMMER2_CHAIN_DESTROY)
			hammer2_io_dedup_delete(hmp, chain->bref.type,
			    chain->bref.data_off, chain->bytes);
	}

	/*
	 * If UPDATE is set the parent block table may need to be updated.
	 * This can fail if the hammer2_chain_modify() fails.
	 *
	 * NOTE: UPDATE may be set on vchain or fchain in which case
	 *	 parent could be NULL, or on an inode that has not yet
	 *	 been inserted into the radix tree.  It's easiest to allow
	 *	 the case and test for NULL.  parent can also wind up being
	 *	 NULL due to a deletion so we need to handle the case anyway.
	 *
	 * NOTE: UPDATE can be set when chains are renamed into or out of
	 *	 an indirect block, without the chain itself being flagged
	 *	 MODIFIED.
	 *
	 * If no parent exists we can just clear the UPDATE bit.  If the
	 * chain gets reattached later on the bit will simply get set
	 * again.
	 */
	if ((chain->flags & HAMMER2_CHAIN_UPDATE) && parent == NULL)
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_UPDATE);

	/*
	 * When flushing an inode outside of a FLUSH_FSSYNC we must NOT
	 * update the parent block table to point at the flushed inode.
	 * The block table should only ever be updated by the filesystem
	 * sync code.  If we do, inode<->inode dependencies (such as
	 * directory entries vs inode nlink count) can wind up not being
	 * flushed together and result in a broken topology if a crash/reboot
	 * occurs at the wrong time.
	 */
	if (chain->bref.type == HAMMER2_BREF_TYPE_INODE &&
	    (flags & HAMMER2_FLUSH_INODE_STOP) &&
	    (flags & HAMMER2_FLUSH_FSSYNC) == 0 &&
	    (flags & HAMMER2_FLUSH_ALL) == 0 &&
	    chain->pmp && chain->pmp->mp) {
		debug_hprintf("inum %016llx do not update parent, non-fssync\n",
		    (long long)chain->bref.key);
		goto skipupdate;
	}
	if (chain->bref.type == HAMMER2_BREF_TYPE_INODE)
		debug_hprintf("inum %016llx update parent\n",
		    (long long)chain->bref.key);

	/*
	 * The chain may need its blockrefs updated in the parent, normal
	 * path.
	 */
	if (chain->flags & HAMMER2_CHAIN_UPDATE) {
		/*
		 * Clear UPDATE flag, mark parent modified, update its
		 * modify_tid if necessary, and adjust the parent blockmap.
		 */
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_UPDATE);

		/*
		 * (optional code)
		 *
		 * Avoid actually modifying and updating the parent if it
		 * was flagged for destruction.  This can greatly reduce
		 * disk I/O in large tree removals because the
		 * hammer2_io_setinval() call in the upward recursion
		 * (see MODIFIED code above) can only handle a few cases.
		 */
		if (parent->flags & HAMMER2_CHAIN_DESTROY) {
			if (parent->bref.modify_tid < chain->bref.modify_tid)
				parent->bref.modify_tid =
				    chain->bref.modify_tid;
			atomic_clear_int(&chain->flags,
			    HAMMER2_CHAIN_BLKMAPPED | HAMMER2_CHAIN_BLKMAPUPD);
			goto skipupdate;
		}

		/*
		 * The flusher is responsible for deleting empty indirect
		 * blocks at this point.  If we don't do this, no major harm
		 * will be done but the empty indirect blocks will stay in
		 * the topology and make it a messy and inefficient.
		 *
		 * The flusher is also responsible for collapsing the
		 * content of an indirect block into its parent whenever
		 * possible (with some hysteresis).  Not doing this will also
		 * not harm the topology, but would make it messy and
		 * inefficient.
		 */
		if (chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT && !upkeep)
			if (hammer2_chain_indirect_maintenance(parent, chain))
				goto skipupdate;

		/*
		 * We are updating the parent's blockmap, the parent must
		 * be set modified.  If this fails we re-set the UPDATE flag
		 * in the child.
		 *
		 * NOTE! A modification error can be ENOSPC.  We still want
		 *	 to flush modified chains recursively, not break out,
		 *	 so we just skip the update in this situation and
		 *	 continue.  That is, we still need to try to clean
		 *	 out dirty chains and buffers.
		 *
		 *	 This may not help bulkfree though. XXX
		 *
		 * XXX Linux: lever 2's skip depends on this modify raising the
		 * parent's mirror_tid for every child flushed into it, so an
		 * indirect block below a pass's threshold has nothing beneath
		 * it flushed since (doc/SYNC_DESIGN.md, the amendment's item
		 * 7).  A modify that fails here skips the update, and the
		 * flush's error sets the device's latch, which refuses every
		 * pruned pass after it (item 1).
		 */
		save_error = hammer2_chain_modify(parent, 0, 0, 0);
		if (save_error) {
			info->error |= save_error;
			hprintf("%s parent %016llx/%d error %08x\n",
			    hammer2_breftype_to_str(parent->bref.type),
			    (long long)parent->bref.key, parent->bref.keybits,
			    save_error);
			atomic_set_int(&chain->flags, HAMMER2_CHAIN_UPDATE);
			/* XXX Linux: or no later flush comes down to it */
			hammer2_chain_setflush(parent);
			goto skipupdate;
		}
		if (parent->bref.modify_tid < chain->bref.modify_tid)
			parent->bref.modify_tid = chain->bref.modify_tid;

		/* Calculate blockmap pointer. */
		switch (parent->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			/*
			 * Access the inode's block array.  However, there is
			 * no block array if the inode is flagged DIRECTDATA.
			 */
			if (parent->data &&
			    (parent->data->ipdata.meta.op_flags &
			    HAMMER2_OPFLAG_DIRECTDATA) == 0)
				base = &parent->data->ipdata.u.blockset.blockref[0];
			else
				base = NULL;
			count = HAMMER2_SET_COUNT;
			break;
		case HAMMER2_BREF_TYPE_INDIRECT:
		case HAMMER2_BREF_TYPE_FREEMAP_NODE:
			if (parent->data)
				base = &parent->data->npdata[0];
			else
				base = NULL;
			count = parent->bytes / sizeof(hammer2_blockref_t);
			break;
		case HAMMER2_BREF_TYPE_VOLUME:
			base = &chain->hmp->voldata.sroot_blockset.blockref[0];
			count = HAMMER2_SET_COUNT;
			break;
		case HAMMER2_BREF_TYPE_FREEMAP:
			base = &parent->data->npdata[0];
			count = HAMMER2_SET_COUNT;
			break;
		default:
			hpanic("bad blockref type %d", parent->bref.type);
			info->error |= HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			base = NULL;
			break;
		}

		/* Blocktable updates */
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_UNNAMED); /* XXX Linux */
		if (base && (chain->flags & HAMMER2_CHAIN_BLKMAPUPD)) {
			if (chain->flags & HAMMER2_CHAIN_BLKMAPPED) {
				hammer2_spin_ex(&parent->core.spin);
				hammer2_base_delete(parent, base, count, chain,
				    NULL);
				hammer2_spin_unex(&parent->core.spin);
				/* base_delete clears both bits */
			} else {
				atomic_clear_int(&chain->flags,
				    HAMMER2_CHAIN_BLKMAPUPD);
			}
		}
		if (base && (chain->flags & HAMMER2_CHAIN_BLKMAPPED) == 0) {
			hammer2_spin_ex(&parent->core.spin);
			hammer2_base_insert(parent, base, count, chain,
			    &chain->bref);
			hammer2_spin_unex(&parent->core.spin);
			/* base_insert sets BLKMAPPED */
		}
	}
skipupdate:
	if (parent && !held)
		hammer2_chain_unlock(parent);

	/* Final cleanup after flush. */
done:
	KKASSERT(chain->refs > 0);

	return (retry);
}

/*
 * Flush recursion helper, called from flush_core, calls flush_core.
 *
 * Flushes the children of the caller's chain (info->parent), restricted
 * by sync_tid.  This function may set info->error as a side effect.
 *
 * WARNING! If we do not call hammer2_flush_core() we must update
 *	    bref.mirror_tid ourselves to indicate that the flush has
 *	    processed the child.
 *
 * WARNING! parent->core spinlock is held on entry and return.
 */
static int
hammer2_flush_recurse(hammer2_chain_t *child, void *data)
{
	hammer2_flush_info_t *info = data;
	hammer2_chain_t *parent = info->parent;
	bool locked, held;	/* Linux */

#ifdef HAMMER2_SCAN_DEBUG
	++info->scan_count;
	if (child->flags & HAMMER2_CHAIN_MODIFIED)
		++info->scan_mod_count;
	if (child->flags & HAMMER2_CHAIN_UPDATE)
		++info->scan_upd_count;
	if (child->flags & HAMMER2_CHAIN_ONFLUSH)
		++info->scan_onf_count;
#endif
	/*
	 * XXX Linux: a child with nothing to flush, under a parent that has no
	 * DESTROY to hand down, is stepped over here.  Upstream goes through
	 * all of what follows to find that out, for each inode in memory below
	 * each index block, and the lock on the child reads its block and
	 * checks it.  One that is modified after this look sets its flag first
	 * and ONFLUSH in the parent then, which was cleared ahead of the scan.
	 */
	if ((child->flags & HAMMER2_CHAIN_FLUSH_MASK) == 0 &&
	    (parent->flags & HAMMER2_CHAIN_DESTROY) == 0)
		return (0);

	/*
	 * (child can never be fchain or vchain so a special check isn't
	 *  needed).
	 *
	 * We must ref the child before unlocking the spinlock.
	 *
	 * The caller has added a ref to the parent so we can temporarily
	 * unlock it in order to lock the child.  However, if it no longer
	 * winds up being the child of the parent we must skip this child.
	 *
	 * NOTE! chain locking errors are fatal.  They are never out-of-space
	 *	 errors.
	 */
	hammer2_chain_ref(child);
	hammer2_spin_unex(&parent->core.spin);

	/*
	 * XXX Linux: a child with nothing below it to flush keeps the parent
	 * locked.  Upstream lets the parent go for the child, and the child
	 * for the two of them, which is for the time the child's own children
	 * take, and is most of the lock work of a sync over many small files.
	 * The child's lock is asked for and not waited for, so the parent is
	 * never held behind another's I/O.
	 */
	locked = parent->data && hammer2_chain_lock(child,
	    HAMMER2_RESOLVE_MAYBE | HAMMER2_RESOLVE_NONBLOCK) == 0;
	held = locked && ((child->flags & (HAMMER2_CHAIN_ONFLUSH |
	    HAMMER2_CHAIN_DESTROY)) | (parent->flags &
	    HAMMER2_CHAIN_DESTROY)) == 0;
	if (!held) {
		hammer2_chain_ref_hold(parent);
		hammer2_chain_unlock(parent);
	}
	if (!locked)
		hammer2_chain_lock(child, HAMMER2_RESOLVE_MAYBE);
	if (child->parent != parent) {
		hprintf("lost child1\n");
		goto done;
	}
	if (child->error && (parent->flags & HAMMER2_CHAIN_DESTROY) == 0) {
		hprintf("child error %d during flush lock\n", child->error);
		info->error |= child->error;
		goto done;
	}

	/*
	 * Must propagate the DESTROY flag downwards, otherwise the
	 * parent could end up never being removed because it will
	 * be requeued to the flusher if it survives this run due to
	 * the flag.
	 */
	if (parent && (parent->flags & HAMMER2_CHAIN_DESTROY))
		atomic_set_int(&child->flags, HAMMER2_CHAIN_DESTROY);
#ifdef HAMMER2_SCAN_DEBUG
	if (child->flags & HAMMER2_CHAIN_DESTROY)
		++info->scan_del_count;
#endif
	/*
	 * Special handling of the root inode.  Because the root inode
	 * contains an index of all the inodes in the PFS in addition to
	 * its normal directory entries, any flush that is not part of a
	 * filesystem sync must only flush the directory entries, and not
	 * anything else.
	 *
	 * The child might be an indirect block, but H2 guarantees that
	 * the key-range will fully partition the inode index from the
	 * directory entries so the case just works naturally.
	 */
	if ((parent->bref.flags & HAMMER2_BREF_FLAG_PFSROOT) &&
	    (child->flags & HAMMER2_CHAIN_DESTROY) == 0 &&
	    parent->bref.type == HAMMER2_BREF_TYPE_INODE &&
	    (info->flags & (HAMMER2_FLUSH_FSSYNC | HAMMER2_FLUSH_NAMES_STOP)) !=
	    HAMMER2_FLUSH_FSSYNC)
		/* XXX Linux: and the other way round, for hammer2_sync_root_leave() */
		if (!(child->bref.key & HAMMER2_DIRHASH_VISIBLE) ==
		    !(info->flags & HAMMER2_FLUSH_FSSYNC)) {
			if (child->flags & HAMMER2_CHAIN_FLUSH_MASK)
				hammer2_chain_setflush(parent);
			goto done;
		}

	/*
	 * Recurse and collect deferral data.  We're in the media flush,
	 * this can cross PFS boundaries.
	 */
	if (child->flags & HAMMER2_CHAIN_FLUSH_MASK) {
#ifdef HAMMER2_SCAN_DEBUG
		if (child->bref.type < 7)
			++info->scan_btype[child->bref.type];
#endif
		++info->depth;
		info->held = held;
		hammer2_flush_core(info, child, info->flags);
		--info->depth;
	}

done:
	if ((child->flags & HAMMER2_CHAIN_FLUSH_MASK) && child->parent == parent)
		hammer2_chain_flush_note(parent, child);	/* Linux */
	/* Relock to continue the loop. */
	hammer2_chain_unlock(child);
	if (!held) {
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_MAYBE);
		hammer2_chain_drop_unhold(parent);
	}
	if (parent->error) {
		hprintf("parent error %d during flush lock\n", parent->error);
		info->error |= parent->error;
	}
	hammer2_chain_drop(child);
	KKASSERT(info->parent == parent);
	hammer2_spin_ex(&parent->core.spin);

	return (0);
}

/*
 * Linux: the volume header is copied into the block device's page cache, the
 * mapping the volume headers were read from at mount, and not through the DIO
 * layer: hammer2_io_alloc() refuses a physical base of zero, which is where
 * header 0 lives, and header 0 is the one written on every volume under two
 * zones and on every fourth flush above that.  The first flush on a 2 GiB
 * image panicked there.  The folio covers the whole header because the
 * mapping's minimum folio order is the block's.
 *
 * A commit changes the header's first 512-byte sectors and the check code over
 * the whole at the very end, and those two pieces alone are sent where the
 * header in that place was written by this mount and has the rows of this one.
 * One of them on the media without the other is a header whose check code
 * fails.  The mount takes the newest one that passes, but fsck_hammer2 finds
 * fault with the volume, so the two are sent together, after the flush, and a
 * power cut has to fall between two writes of one moment to part them.  A
 * volume with no other header has it written whole.
 */
struct hammer2_volhdr_io {
	struct folio		*folio;		/* NULL when there is no header to write */
	loff_t			blkoff;
	int			j;		/* the header's place */
	bool			part;		/* its two ends alone are sent */
};

/*
 * Compose the header.
 */
static int
hammer2_volhdr_start(hammer2_dev_t *hmp, struct hammer2_volhdr_io *io)
{
	struct address_space *mapping = hmp->bdev_file->f_mapping;
	struct block_device *bdev = file_bdev(hmp->bdev_file);
	hammer2_volume_data_t *hdr;
	size_t off;
	typeof(hmp->volsync_gen) gen;

	io->j = hmp->volhdrno + 1;
	if (io->j < 0)
		io->j = 0;
	if (io->j >= HAMMER2_NUM_VOLHDRS)
		io->j = 0;
	if (io->j * HAMMER2_ZONE_BYTES64 + HAMMER2_SEGSIZE >
	    hmp->volsync.volu_size)
		io->j = 0;
	debug_hprintf("sync volhdr %d size %016llx\n",
	    io->j, (long long)hmp->volsync.volu_size);

	gen = hmp->volhdr_gen[io->j];
	hmp->volhdr_gen[io->j] = 0;	/* until all of it is on the media */

	io->blkoff = (loff_t)io->j * HAMMER2_ZONE_BYTES64;
	/*
	 * Taken unread, since one that has left the cache is written whole
	 * below.  A larger folio whose read failed holds other blocks too,
	 * and is read again.
	 */
	io->folio = __filemap_get_folio(mapping, io->blkoff >> PAGE_SHIFT,
	    FGP_LOCK | FGP_ACCESSED | FGP_CREAT | FGP_NOFS,
	    mapping_gfp_mask(mapping));
	if (!IS_ERR(io->folio) && !folio_test_uptodate(io->folio) &&
	    folio_size(io->folio) > HAMMER2_VOLUME_BYTES) {
		folio_unlock(io->folio);
		folio_put(io->folio);
		io->folio = read_mapping_folio(mapping,
		    io->blkoff >> PAGE_SHIFT, hmp->bdev_file);
		if (!IS_ERR(io->folio))
			folio_lock(io->folio);
	}
	if (IS_ERR(io->folio)) {
		int error = -PTR_ERR(io->folio);

		hprintf("no block for volume header %d: error %d\n", io->j,
		    error);
		io->folio = NULL;
		return (error);
	}
	if (folio_size(io->folio) < HAMMER2_VOLUME_BYTES) {
		WARN_ONCE(1, "hammer2: volume header %d: folio %zu < %d\n",
		    io->j, folio_size(io->folio), (int)HAMMER2_VOLUME_BYTES);
		folio_unlock(io->folio);
		folio_put(io->folio);
		io->folio = NULL;
		return (EIO);
	}

	off = offset_in_folio(io->folio, io->blkoff);
	hdr = folio_address(io->folio) + off;
	folio_wait_writeback(io->folio);
	/* The last commit's header is whole on the media, in another place. */
	io->part = hmp->volhdrno >= 0 && hmp->volhdr_gen[hmp->volhdrno] &&
	    gen == hmp->volsync_gen &&
	    folio_test_uptodate(io->folio) && !folio_test_dirty(io->folio) &&
	    bdev_physical_block_size(bdev) <= HAMMER2_VOLHDR_END;
	hammer2_volhdr_copy(hdr, &hmp->volsync, !io->part);
#if defined(HAMMER2_LOCKDEBUG)
	WARN_ONCE(memcmp(hdr, &hmp->volsync, HAMMER2_VOLUME_BYTES) != 0,
	    "hammer2: volume header %d has other rows\n", io->j);
#endif
	folio_mark_uptodate(io->folio);
	folio_unlock(io->folio);

	return (0);
}

/*
 * What names the new blocks.  A failure is recorded where a failed writeback of
 * the device is, which is where hammer2_devvp_sync() finds it and ends the
 * volume's commits.  The header has to be durable when fsync(2)
 * returns on this commit, and a write the drive has acknowledged may still sit
 * in its volatile cache, so it is written with REQ_FUA: the drive answers when
 * the header is on the media, or the block layer flushes behind the write where
 * the drive has no such command, or does neither where it has no write cache.
 */
static int
hammer2_volhdr_end(hammer2_dev_t *hmp, struct hammer2_volhdr_io *io,
    blk_opf_t preflush)
{
	const blk_opf_t opf = REQ_OP_WRITE | REQ_SYNC | REQ_IDLE | REQ_META |
	    REQ_FUA;
	const size_t last = HAMMER2_VOLUME_BYTES - HAMMER2_VOLHDR_END;
	struct block_device *bdev = file_bdev(hmp->bdev_file);
	size_t off = offset_in_folio(io->folio, io->blkoff);
	struct bio_vec bvec;
	struct bio bio, *tail;
	int error;

	folio_lock(io->folio);
	bio_init(&bio, bdev, &bvec, 1, opf | preflush);
	bio.bi_iter.bi_sector = io->blkoff >> SECTOR_SHIFT;
	bio_add_folio_nofail(&bio, io->folio,
	    io->part ? HAMMER2_VOLHDR_END : HAMMER2_VOLUME_BYTES, off);
	if (io->part) {
		tail = bio_alloc(bdev, 1, opf, GFP_NOIO);
		tail->bi_iter.bi_sector = (io->blkoff + last) >> SECTOR_SHIFT;
		bio_add_folio_nofail(tail, io->folio, HAMMER2_VOLHDR_END,
		    off + last);
		bio_chain(tail, &bio);
		submit_bio(tail);
	}
	error = hammer2_bio_wait(&bio);
	bio_uninit(&bio);
	if (error)
		mapping_set_error(hmp->bdev_file->f_mapping, error);
	else
		hmp->volhdr_gen[io->j] = hmp->volsync_gen;
	folio_unlock(io->folio);

	return (-error);
}

/*
 * flush helper (backend threaded)
 * Flushes chain topology for the specified inode.
 *
 * HAMMER2_XOP_INODE_STOP	The flush recursion stops at inode boundaries.
 *				Inodes belonging to the same flush are flushed
 *				separately.
 *
 * chain->parent can be NULL, usually due to destroy races or detached inodes.
 * Primarily called from vfs_sync().
 */
void
hammer2_xop_inode_flush(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_inode_flush_chain(arg, hammer2_inode_chain(arg->head.ip1,
	    clindex, HAMMER2_RESOLVE_ALWAYS), clindex);	/* XXX Linux */
}

/* Linux: the same on the inode's chain, which comes locked and goes here. */
void
hammer2_xop_inode_flush_chain(hammer2_xop_t *arg, hammer2_chain_t *chain,
    int clindex)
{
	hammer2_xop_flush_t *xop = &arg->xop_flush;
	hammer2_dev_t *hmp;
	hammer2_pfs_t *pmp;
	hammer2_inode_t *ip;
	hammer2_devvp_t *e;
	struct hammer2_volhdr_io io = { };	/* XXX Linux: was struct buf */
	int flush_error = 0, fsync_error = 0, total_error = 0, vol_error = 0;
	int error;	/* XXX Linux */
	int j, xflags, ispfsroot = 0;
	blk_opf_t preflush = 0;	/* Linux */

	xflags = HAMMER2_FLUSH_TOP;
	if (xop->head.flags & HAMMER2_XOP_INODE_STOP)
		xflags |= HAMMER2_FLUSH_INODE_STOP;
	if (xop->head.flags & HAMMER2_XOP_FSSYNC)
		xflags |= HAMMER2_FLUSH_FSSYNC;
	if (xop->head.flags & HAMMER2_XOP_NAMES_STOP)	/* Linux */
		xflags |= HAMMER2_FLUSH_NAMES_STOP;

	/* Flush core chains. */
	ip = xop->head.ip1;
	pmp = ip->pmp;
	if (chain) {
		hmp = chain->hmp;
		/* XXX Linux: VOLHDR without FSSYNC is the volume step alone */
		if ((chain->flags & HAMMER2_CHAIN_FLUSH_MASK) &&
		    (xop->head.flags & (HAMMER2_XOP_VOLHDR |
		    HAMMER2_XOP_FSSYNC)) != HAMMER2_XOP_VOLHDR) {
			/*
			 * Due to flush partitioning the chain topology
			 * above the inode's chain may no longer be flagged.
			 * When asked to flush an inode, remark the topology
			 * leading to that inode.
			 */
			if (chain->parent)
				hammer2_chain_setflush_child(chain); /* Linux */
			if (ip == pmp->iroot && (xflags & HAMMER2_FLUSH_FSSYNC) == 0)
				WRITE_ONCE(pmp->root_names, 1);	/* Linux */
			error = hammer2_flush(chain, xflags);
			total_error |= error; /* XXX was dropped */

			/* XXX cluster */
			/*
			 * XXX Linux: only the sync's FSSYNC flush moves the
			 * slot a snapshot copies.  An fsync(2) of the root
			 * flushes it without the inodes its new entries name,
			 * and keeps UPDATE, so the sync still writes the slot.
			 * Nor does a flush that failed: its root may have no
			 * data, or name blocks never written.
			 */
			if (error == 0 && ip == pmp->iroot && pmp != hmp->spmp &&
			    (xflags & HAMMER2_FLUSH_FSSYNC)) {
				hammer2_spin_ex(&pmp->blockset_spin);
				pmp->pfs_iroot_blocksets[clindex] =
				    chain->data->ipdata.u.blockset;
				hammer2_spin_unex(&pmp->blockset_spin);
			}
			/* Linux: a header may follow, without this PFS's sync */
			if (error && ip == pmp->iroot &&
			    (xflags & HAMMER2_FLUSH_FSSYNC))
				atomic_add_int(&hmp->volflush_errors, 1);
		}
		if (chain->flags & HAMMER2_CHAIN_PFSBOUNDARY)
			ispfsroot = 1;
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
	} else {
		hmp = NULL;
	}

	/*
	 * Only flush the volume header if asked to, plus the inode must also
	 * be the PFS root.
	 */
	if ((xop->head.flags & HAMMER2_XOP_VOLHDR) == 0)
		goto skip;
	if (ispfsroot == 0)
		goto skip;

	/*
	 * Flush volume roots.  Avoid replication, we only want to
	 * flush each hammer2_dev (hmp) once.
	 */
	for (j = clindex - 1; j >= 0; --j)
		if ((chain = ip->cluster.array[j].chain) != NULL)
			if (chain->hmp == hmp) {
				chain = NULL; /* safety */
				goto skip;
			}
	chain = NULL; /* safety */

	/*
	 * spmp transaction.  The super-root is never directly mounted so
	 * there shouldn't be any vnodes, let alone any dirty vnodes
	 * associated with it, so we shouldn't have to mess around with any
	 * vnode flushes here.
	 */
	hammer2_trans_init(hmp->spmp, HAMMER2_TRANS_ISFLUSH);

	/*
	 * We must flush the superroot down to the PFS iroot.  Remember
	 * that hammer2_chain_setflush() stops at inode boundaries, so
	 * the pmp->iroot has been flushed and flagged down to the superroot,
	 * but the volume root (vchain) probably has not yet been flagged.
	 */
	if (hmp->spmp->iroot) {
		chain = hmp->spmp->iroot->cluster.array[0].chain;
		if (chain) {
			hammer2_chain_ref(chain);
			hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS);
			flush_error |= hammer2_flush(chain,
			    HAMMER2_FLUSH_TOP | HAMMER2_FLUSH_INODE_STOP |
			    HAMMER2_FLUSH_FSSYNC);
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
	}

	/*
	 * Media mounts have two 'roots', vchain for the topology
	 * and fchain for the free block table.  Flush both.
	 *
	 * Note that the topology and free block table are handled
	 * independently, so the free block table can wind up being
	 * ahead of the topology.  We depend on the bulk free scan
	 * code to deal with any loose ends.
	 *
	 * vchain and fchain do not error on-lock since their data does
	 * not have to be re-read from media.
	 */
	hammer2_chain_ref(&hmp->vchain);
	hammer2_chain_lock(&hmp->vchain, HAMMER2_RESOLVE_ALWAYS);
	hammer2_chain_ref(&hmp->fchain);
	hammer2_chain_lock(&hmp->fchain, HAMMER2_RESOLVE_ALWAYS);
	if (hmp->fchain.flags & HAMMER2_CHAIN_FLUSH_MASK) {
		/*
		 * This will also modify vchain as a side effect,
		 * mark vchain as modified now.
		 */
		hammer2_voldata_modify_head(hmp);	/* Linux */
		chain = &hmp->fchain;
		flush_error |= hammer2_flush(chain, HAMMER2_FLUSH_TOP);
		KKASSERT(chain == &hmp->fchain);
	}
	hammer2_chain_unlock(&hmp->fchain);
	hammer2_chain_unlock(&hmp->vchain);
	hammer2_chain_drop(&hmp->fchain);
	/* vchain dropped down below */

	hammer2_chain_lock(&hmp->vchain, HAMMER2_RESOLVE_ALWAYS);
	if (hmp->vchain.flags & HAMMER2_CHAIN_FLUSH_MASK) {
		chain = &hmp->vchain;
		flush_error |= hammer2_flush(chain, HAMMER2_FLUSH_TOP);
		KKASSERT(chain == &hmp->vchain);
	}
	hammer2_chain_unlock(&hmp->vchain);
	hammer2_chain_drop(&hmp->vchain);
	if (HAMMER2_DEBUG_CACHE_FLUSH(3))	/* Linux: a failed chain flush */
		flush_error |= HAMMER2_ERROR_EIO;

	/*
	 * We can't safely flush the volume header until we have
	 * flushed any device buffers which have built up.
	 *
	 * XXX this isn't being incremental
	 */
	hammer2_io_push_bufs(hmp);	/* Linux */
	/*
	 * Linux: nothing on the media names these blocks before the header
	 * does, so they go out beside the file data that went to the device
	 * without them, to every device at once, and are waited for with it.
	 */
	if (!hammer2_dev_in_error(hmp))
		TAILQ_FOREACH(e, &hmp->devvp_list, entry)
			hammer2_dev_write_start(hmp, e->bdev_file);
	if (flush_error == 0 && !hammer2_dev_in_error(hmp) &&	/* Linux */
	    (hmp->vchain.flags & HAMMER2_CHAIN_VOLUMESYNC))
		vol_error = hammer2_volhdr_start(hmp, &io);
	hammer2_direct_wait(hmp);	/* Linux */
	TAILQ_FOREACH(e, &hmp->devvp_list, entry) {
		/*
		 * XXX Linux: VOP_FSYNC on a device vnode writes back the
		 * device's dirty buffers.  A block device's dirty pages are
		 * written back by one call, which takes no lock from
		 * the caller, so the vn_lock/VOP_UNLOCK pair goes with it.
		 */
		KKASSERT(e->bdev_file);
		fsync_error = -hammer2_devvp_sync(hmp, e);	/* Linux */
		if (fsync_error || flush_error)
			hprintf("fsync_error %d flush_error 0x%04x "
			    "device \"%s\"\n",
			    fsync_error, flush_error, e->path);
	}

	/*
	 * The flush code sets CHAIN_VOLUMESYNC to indicate that the
	 * volume header needs synchronization via hmp->volsync.
	 *
	 * XXX synchronize the flag & data with only this flush
	 */
	if (fsync_error == 0 && flush_error == 0 &&
	    (io.folio || vol_error) &&	/* Linux: the flag, read above */
	    !hammer2_dev_in_error(hmp)) {	/* XXX Linux */
		/*
		 * Synchronize the disk before flushing the volume header.
		 *
		 * XXX Linux: FreeBSD builds a GEOM bio to carry BIO_FLUSH.
		 * NetBSD and OpenBSD both collapse the same operation to a
		 * single VOP_IOCTL(DIOCCACHESYNC), and Linux has that one
		 * call, so this follows those two ports rather than this one.
		 *
		 * XXX Linux: every device, where upstream flushes the root
		 * volume's alone.  The header names blocks on all of them.
		 *
		 * XXX Linux: a volume of one device sends the flush with a
		 * header written whole, which the block layer issues after it
		 * and not at all where it failed.  That is the rule of a request queue
		 * (blk_flush_complete_seq()); a stacked device has its own.
		 */
		if (hmp->nvolumes == 1 && !io.part &&
		    queue_is_mq(bdev_get_queue(file_bdev(hmp->bdev_file))))
			preflush = REQ_PREFLUSH;
		else
			TAILQ_FOREACH(e, &hmp->devvp_list, entry) {
				fsync_error = hammer2_dev_cache_flush(
				    e->bdev_file);
				if (fsync_error)
					break;
			}
		if (fsync_error == 0)	/* Linux */
			fsync_error = HAMMER2_DEBUG_CACHE_FLUSH(1);
		if (fsync_error) {	/* XXX Linux: no header over it */
			hammer2_dev_flush_failed(hmp, "before", fsync_error);
			goto volhdr_done;
		}

		/*
		 * Then we can safely flush the version of the
		 * volume header synchronized by the flush code.
		 *
		 * XXX Linux: where the flush went with it, the two failures
		 * cannot be told apart, and either marks the device as a
		 * failed flush does.  A header that got no memory for its
		 * block was not sent at all, and the next sync owes it.
		 */
		if (vol_error == 0) {
			atomic_clear_int(&hmp->vchain.flags,
			    HAMMER2_CHAIN_VOLUMESYNC);
			vol_error = hammer2_volhdr_end(hmp, &io, preflush);
			if (vol_error && preflush)
				hammer2_dev_flush_failed(hmp, "or the write of",
				    vol_error);
		}
		if (vol_error == 0) {	/* Linux */
			vol_error = HAMMER2_DEBUG_CACHE_FLUSH(2);
			if (vol_error)
				hammer2_dev_flush_failed(hmp, "after",
				    vol_error);
		}
		hmp->volhdrno = io.j;
		if (vol_error)
			fsync_error = vol_error;
		else
			hmp->volhdrs_written++;		/* Linux */
	}
volhdr_done:	/* XXX Linux */
	if (io.folio)
		folio_put(io.folio);
	if (flush_error)
		total_error = flush_error;
	if (fsync_error)
		total_error = hammer2_errno_to_error(fsync_error);
	if (total_error)	/* Linux: hammer2_vfs_sync_dev() reads it */
		atomic_add_int(&hmp->volflush_errors, 1);

	/* spmp trans */
	hammer2_trans_done(hmp->spmp, HAMMER2_TRANS_ISFLUSH);
skip:
	hammer2_xop_feed(&xop->head, NULL, clindex, total_error);
}
