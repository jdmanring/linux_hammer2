/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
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

#define H2XOPDESCRIPTOR(label)					\
	hammer2_xop_desc_t hammer2_##label##_desc = {		\
		.storage_func = hammer2_xop_##label,		\
		.id = #label					\
	}

/*
 * XXX Linux: a descriptor declared with this one takes the order, xop_sem
 * for write on every inode the XOP names, across its element loop (see
 * hammer2.h and hammer2_xop_start_except()).  These are the XOPs that
 * change a tree.  HAMMER2_XOP_MODIFYING is not the selector: scanlhc,
 * ipcluster and the sync thread's scanall carry it and change nothing.
 * A flush does change the inode chain it begins at: it raises the chain's
 * modify_tid to its largest flushed child's (hammer2_flush.c), and the
 * collapse of an emptied indirect block modifies the chain at that
 * block's tid (hammer2_chain_indirect_maintenance()).  Below the inode it
 * stops at every other inode (FLUSH_INODE_STOP).  So the flush of an
 * inode is ordered on that inode, through inode_flush_ordered, and a
 * flush of the PFS root is not (hammer2_inode_chain_flush() selects by
 * ip == pmp->iroot): the root's chain is keyed by name and compared by no
 * reader, and the sync's last flush of it (HAMMER2_XOP_VOLHDR) begins the
 * super-root's ISFLUSH transaction, which no holder of the order may.
 * The HM2 client maps both flush descriptors to one command
 * (hammer2_remote_desc_idx()).
 */
#define H2XOPDESCRIPTOR_ORDERED(label)				\
	hammer2_xop_desc_t hammer2_##label##_desc = {		\
		.storage_func = hammer2_xop_##label,		\
		.id = #label,					\
		.ordered = 1					\
	}

H2XOPDESCRIPTOR(ipcluster);
H2XOPDESCRIPTOR(readdir);
H2XOPDESCRIPTOR(nresolve);
H2XOPDESCRIPTOR_ORDERED(unlink);
H2XOPDESCRIPTOR_ORDERED(nrename);
H2XOPDESCRIPTOR(scanlhc);
H2XOPDESCRIPTOR(scanall);
H2XOPDESCRIPTOR(lookup);
H2XOPDESCRIPTOR_ORDERED(delete);
H2XOPDESCRIPTOR_ORDERED(inode_mkdirent);
H2XOPDESCRIPTOR_ORDERED(inode_create);
H2XOPDESCRIPTOR_ORDERED(inode_create_det);
H2XOPDESCRIPTOR_ORDERED(inode_create_ins);
H2XOPDESCRIPTOR_ORDERED(inode_destroy);
H2XOPDESCRIPTOR_ORDERED(inode_chain_sync);
H2XOPDESCRIPTOR_ORDERED(inode_unlinkall);
H2XOPDESCRIPTOR_ORDERED(inode_connect);
H2XOPDESCRIPTOR(inode_flush);
hammer2_xop_desc_t hammer2_inode_flush_ordered_desc = {	/* Linux */
	.storage_func = hammer2_xop_inode_flush,
	.id = "inode_flush",
	.ordered = 1
};
H2XOPDESCRIPTOR(strategy_read);
H2XOPDESCRIPTOR_ORDERED(strategy_write);
H2XOPDESCRIPTOR(bmap);
H2XOPDESCRIPTOR(seek);		/* Linux */

/* Linux */
static void
hammer2_xop_fifo_free(hammer2_xop_head_t *xop, hammer2_xop_fifo_t *fifo,
    size_t nmemb)
{
	if (fifo->array != xop->fifo_array) {
		hfree(fifo->array, M_HAMMER2, nmemb * sizeof(*fifo->array));
		hfree(fifo->errors, M_HAMMER2, nmemb * sizeof(*fifo->errors));
	}
}

/*
 * Allocate or reallocate XOP FIFO.  This doesn't exist in DragonFly
 * where XOP is handled by dedicated kernel threads and when FIFO stalls
 * threads wait for frontend to collect results.
 */
static void
hammer2_xop_fifo_alloc(hammer2_xop_head_t *xop, hammer2_xop_fifo_t *fifo,
    size_t new_nmemb, size_t old_nmemb)
{
	int flags = M_WAITOK | M_ZERO;
	hammer2_chain_t **array;
	int *errors;

	/* Assert new vs old nmemb requirements. */
	KKASSERT(new_nmemb > old_nmemb);
	if (old_nmemb == 0)
		KKASSERT(!fifo->array && !fifo->errors);
	else
		KKASSERT(fifo->array && fifo->errors);

	/* Assert new_nmemb requirements. */
	KKASSERT((new_nmemb & (new_nmemb - 1)) == 0);
	KKASSERT(new_nmemb >= HAMMER2_XOPFIFO);

	/* XXX Linux: the first FIFO's first size is in the XOP, zeroed with it */
	if (old_nmemb == 0 && fifo == &xop->collect[0] &&
	    new_nmemb == HAMMER2_XOPFIFO) {
		fifo->array = xop->fifo_array;
		fifo->errors = xop->fifo_errors;
		return;
	}

	array = hmalloc(new_nmemb * sizeof(*array), M_HAMMER2, flags);
	errors = hmalloc(new_nmemb * sizeof(*errors), M_HAMMER2, flags);
	KKASSERT(array && errors);
	if (old_nmemb) {
		memcpy(array, fifo->array, old_nmemb * sizeof(*array));
		memcpy(errors, fifo->errors, old_nmemb * sizeof(*errors));
		hammer2_xop_fifo_free(xop, fifo, old_nmemb);
	}
	fifo->array = array;
	fifo->errors = errors;

	/*
	 * XXX Linux: an entry at index k lives at k & (old - 1) and is read
	 * at k & (new - 1), which differ when k has the old size's bit set.
	 * Moving those to the upper half keeps every queued entry where the
	 * new mask looks.  It is a no-op while ri is zero, which is how the
	 * synchronous start leaves a FIFO it is filling.
	 */
	if (old_nmemb) {
		int k;

		for (k = fifo->ri; k != fifo->wi; ++k) {
			size_t o = k & (old_nmemb - 1), n = k & (new_nmemb - 1);

			if (o == n)
				continue;
			fifo->array[n] = fifo->array[o];
			fifo->errors[n] = fifo->errors[o];
		}
	}
}

/*
 * Allocate a XOP request.
 * Once allocated a XOP request can be started, collected, and retired,
 * and can be retired early if desired.
 */
void *
hammer2_xop_alloc(hammer2_inode_t *ip, int flags)
{
	hammer2_xop_t *xop;
	int i;

	xop = uma_zalloc(hammer2_zone_xops, M_WAITOK | M_ZERO);
	KKASSERT(xop->head.cluster.array[0].chain == NULL);

	xop->head.ip1 = ip;
	xop->head.flags = flags;

	if (flags & HAMMER2_XOP_MODIFYING)
		xop->head.mtid = hammer2_trans_sub(ip->pmp);
	else
		xop->head.mtid = 0;

	xop->head.cluster.nchains = ip->cluster.nchains;
	xop->head.cluster.pmp = ip->pmp;
	/* Linux: before any element reads, see hammer2_inode_revalidate() */
	xop->head.cache_gen = atomic_read_acquire(&ip->pmp->cache_gen);
	hammer2_assert_cluster(&ip->cluster);

	/* run_mask - Frontend associated with XOP. */
	xop->head.run_mask = HAMMER2_XOPMASK_VOP;

	/*
	 * One FIFO per chain in the cluster, not one for the cluster.
	 * hammer2_xop_start() walks every index up to nchains and each
	 * storage function feeds collect[i] for its own i, so a cluster
	 * with more than one chain reads and writes FIFOs beyond the first.
	 * This allocated collect[0] alone, which was correct only while
	 * hammer2_assert_cluster() refused nchains != 1.
	 */
	xop->head.fifo_size = HAMMER2_XOPFIFO;
	for (i = 0; i < xop->head.cluster.nchains; ++i)
		hammer2_xop_fifo_alloc(&xop->head, &xop->head.collect[i],
		    xop->head.fifo_size, 0);

	hammer2_inode_ref(ip);

	return (xop);
}

void
hammer2_xop_setname(hammer2_xop_head_t *xop, const char *name, size_t name_len)
{
	if (name_len < sizeof(xop->name_buf))
		xop->name1 = xop->name_buf;	/* Linux: zeroed with the XOP */
	else
		xop->name1 = hmalloc(name_len + 1, M_HAMMER2,
		    M_WAITOK | M_ZERO);
	xop->name1_len = name_len;
	bcopy(name, xop->name1, name_len);
}

void
hammer2_xop_setname2(hammer2_xop_head_t *xop, const char *name, size_t name_len)
{
	xop->name2 = hmalloc(name_len + 1, M_HAMMER2, M_WAITOK | M_ZERO);
	xop->name2_len = name_len;
	bcopy(name, xop->name2, name_len);
}

size_t
hammer2_xop_setname_inum(hammer2_xop_head_t *xop, hammer2_key_t inum)
{
	const size_t name_len = 18;

	xop->name1 = xop->name_buf;	/* Linux */
	xop->name1_len = name_len;
	snprintf(xop->name1, name_len + 1, "0x%016llx", (long long)inum);

	return (name_len);
}

void
hammer2_xop_setip2(hammer2_xop_head_t *xop, hammer2_inode_t *ip2)
{
	xop->ip2 = ip2;
	hammer2_inode_ref(ip2);
}

void
hammer2_xop_setip3(hammer2_xop_head_t *xop, hammer2_inode_t *ip3)
{
	xop->ip3 = ip3;
	hammer2_inode_ref(ip3);
}

void
hammer2_xop_setip4(hammer2_xop_head_t *xop, hammer2_inode_t *ip4)
{
	xop->ip4 = ip4;
	hammer2_inode_ref(ip4);
}

/*
 * (Backend) Returns non-zero if the frontend is still attached.
 */
static __inline int
hammer2_xop_active(const hammer2_xop_head_t *xop)
{
	if (xop->run_mask & HAMMER2_XOPMASK_VOP)
		return (1);
	else
		return (0);
}

/*
 * hashinit(9) based hash to track inode dependencies.
 */
static int
xop_testset_ipdep(hammer2_inode_t *ip, int idx)
{
	hammer2_ipdep_list_t *ipdep;
	hammer2_inode_t *iptmp;

	hammer2_lk_assert_ex(&ip->pmp->xop_lock[idx]);

	ipdep = &ip->pmp->ipdep_lists[idx];
	LIST_FOREACH(iptmp, ipdep, ientry)
		if (iptmp == ip)
			return (1); /* collision */

	LIST_INSERT_HEAD(ipdep, ip, ientry);
	return (0);
}

static void
xop_unset_ipdep(hammer2_inode_t *ip, int idx)
{
	hammer2_ipdep_list_t *ipdep;
	hammer2_inode_t *iptmp;

	hammer2_lk_assert_ex(&ip->pmp->xop_lock[idx]);

	ipdep = &ip->pmp->ipdep_lists[idx];
	LIST_FOREACH(iptmp, ipdep, ientry)
		if (iptmp == ip) {
			LIST_REMOVE(ip, ientry);
			return;
		}
}

static void
hammer2_xop_testset_ipdep(hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_lk_t *mtx;
	hammer2_lkc_t *cv;

	mtx = &pmp->xop_lock[ip->ipdep_idx];
	cv = &pmp->xop_cv[ip->ipdep_idx];

	hammer2_lk_ex(mtx);
again:
	if (xop_testset_ipdep(ip, ip->ipdep_idx)) {
		/*
		 * XXX Linux: the 2026-10-12 deadlock is a task asleep here
		 * with no other task holding a hammer2 frame at all, so the
		 * entry it waits on has no live owner and the run stops.  Two
		 * readings of the callers produced two different mechanisms
		 * and neither held up, so the collision is printed with the
		 * inode and its bucket rather than argued about: the inode
		 * identifies WHICH task holds the entry when the same inode is
		 * offered twice, and the bucket says whether the entries in
		 * the list are the one inode or several.  The list is walked
		 * under the same lock the test took, so it is stable here.
		 */
#if defined(HAMMER2_LOCKDEBUG)
		{
			hammer2_ipdep_list_t *dl = &ip->pmp->ipdep_lists[ip->ipdep_idx];
			hammer2_inode_t *dt;

			kprintf("ipdep wait: ip %p inum %016llx idx %d, list:",
			    ip, (long long)ip->meta.inum, ip->ipdep_idx);
			LIST_FOREACH(dt, dl, ientry)
				kprintf(" %p/%016llx",
				    dt, (long long)dt->meta.inum);
			kprintf("\n");
		}
#endif
		/*
		 * XXX Linux: HAMMER2_PMPF_WAITING is not set here.  The flag
		 * is one bit for the whole PFS and the condition variable is
		 * one per index, so a retire on another index cleared it on
		 * behalf of a sleeper it did not wake, and the sleeper's own
		 * retire then found it clear and woke nobody.  Seen once on
		 * a writeback worker, asleep for good with the inode it
		 * waited on held by no XOP.  The retire wakes unconditionally.
		 */
		hammer2_lkc_sleep(cv, mtx, "h2pmp_xop", 0);
		goto again;
	}
	hammer2_lk_unlock(mtx);
}

static void
hammer2_xop_unset_ipdep(hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_lk_t *mtx;
	hammer2_lkc_t *cv;

	mtx = &pmp->xop_lock[ip->ipdep_idx];
	cv = &pmp->xop_cv[ip->ipdep_idx];

	hammer2_lk_ex(mtx);
	xop_unset_ipdep(ip, ip->ipdep_idx);
	/*
	 * XXX Linux: whatever the PFS's flag says, see testset.  A sleeper
	 * joins the queue under this lock, so an empty one has none.
	 */
	if (waitqueue_active(cv))
		hammer2_lkc_wakeup(cv);
	hammer2_lk_unlock(mtx);
}

/*
 * Linux: a XOP that only read and has been collected lets the next one on its
 * inode start, before its frontend waits for a lock whose holder may be
 * waiting for that start.  A promotion had read the root and waited for its
 * lock, a listing had that lock and waited for its XOP, and neither returned.
 * A lookup by number starts at the PFS root with no lock of it and waits for
 * the file's; a rename into or out of the root holds both as it starts.  The
 * lookup cannot lock the root first: a rename locks its two directories by
 * address, and the one looked up may be the other.  A XOP that waits for no
 * lock its ip1's users hold has no need of this.
 */
void
hammer2_xop_undepend(hammer2_xop_head_t *xop)
{
	hammer2_xop_unset_ipdep(xop->ip1);
	xop->flags |= HAMMER2_XOP_UNDEPENDED;
}

/*
 * Linux: the order (hammer2.h).  The debug build's xop_order_off, set,
 * takes nothing, which leaves a guarded rerun unprotected and is the
 * control for a test that holds an ordered XOP open.  xop_gap_ms sleeps
 * that long between the elements of the XOP whose descriptor id
 * xop_gap_desc names ("strategy_write", "inode_chain_sync"), so the
 * window in which a change is on one master and not yet the next is held
 * where the XOP runs, with the order held across it.  xop_reruns counts
 * the frontends' reruns, a lookup's that missed the hash and ran
 * unguarded among them (script/cluster-quorum.sh).
 */
#if defined(HAMMER2_LOCKDEBUG)
static unsigned int hammer2_xop_order_off;
module_param_named(xop_order_off, hammer2_xop_order_off, uint, 0644);
static unsigned int hammer2_xop_gap_ms;
module_param_named(xop_gap_ms, hammer2_xop_gap_ms, uint, 0644);
static char hammer2_xop_gap_desc[32];
module_param_string(xop_gap_desc, hammer2_xop_gap_desc,
    sizeof(hammer2_xop_gap_desc), 0644);
unsigned int hammer2_xop_reruns;
module_param_named(xop_reruns, hammer2_xop_reruns, uint, 0444);
unsigned int hammer2_xop_withdrawn;	/* ordered XOPs running with none */
#define HAMMER2_XOP_ORDER_OFF	READ_ONCE(hammer2_xop_order_off)
#define HAMMER2_XOP_WITHDRAW(n)	\
	__atomic_add_fetch(&hammer2_xop_withdrawn, (n), __ATOMIC_RELAXED)
#else
#define HAMMER2_XOP_ORDER_OFF	0
#define HAMMER2_XOP_WITHDRAW(n)	((void)(n))
#endif

/* Linux: one init_rwsem() call site, so every inode's is one lockdep class. */
void
hammer2_xop_order_init(hammer2_inode_t *ip)
{
	init_rwsem(&ip->xop_sem);
}

/*
 * Linux: xop_sem for write on every inode the XOP names, sorted by
 * address with NULLs and duplicates dropped, each at its position as the
 * lockdep subclass.  Lockdep records only that the subclasses ascend and
 * cannot see an address-order violation; the sort makes one impossible.
 * A held order is a NOFS scope, as every lock the shim takes is
 * (hammer2_nofs_enter()): the strategy write holds it with no inode lock.
 */
static void
hammer2_xop_order_take(hammer2_xop_head_t *xop)
{
	hammer2_inode_t *ips[] = { xop->ip1, xop->ip2, xop->ip3, xop->ip4,
	    xop->order_ip };
	hammer2_inode_t *ip;
	int i, j, n = 0;

	BUILD_BUG_ON(ARRAY_SIZE(ips) > ARRAY_SIZE(xop->order));
	for (i = 0; i < (int)ARRAY_SIZE(ips); ++i) {
		ip = ips[i];
		for (j = 0; ip != NULL && j < n; ++j)
			if (xop->order[j] == ip)
				ip = NULL;
		if (ip == NULL)
			continue;
		for (j = n++; j > 0 &&
		    (uintptr_t)xop->order[j - 1] > (uintptr_t)ip; --j)
			xop->order[j] = xop->order[j - 1];
		xop->order[j] = ip;
	}
	for (i = 0; i < n; ++i) {
		down_write_nested(&xop->order[i]->xop_sem, i);
#ifdef CONFIG_LOCKDEP
		xop->order[i]->order_tid = READ_ONCE(xop->ip1->pmp->modify_tid);
#endif
	}
	if (n > 0)
		hammer2_nofs_enter();
	xop->norder = n;
}

/*
 * Linux: the read side, for a block write whose XOP was allocated with
 * fewer than two elements and so has no next element to be behind
 * (hammer2.h).  norder is -1 while it is held.
 */
static void
hammer2_xop_order_share(hammer2_xop_head_t *xop)
{
	xop->order[0] = xop->ip1;
	down_read(&xop->ip1->xop_sem);
	hammer2_nofs_enter();
	xop->norder = -1;
}

void
hammer2_xop_order_release(hammer2_xop_head_t *xop)
{
	if (xop->norder == 0)
		return;
	if (xop->norder < 0) {
		xop->norder = 0;
		up_read(&xop->order[0]->xop_sem);
	}
	while (xop->norder > 0)
		up_write(&xop->order[--xop->norder]->xop_sem);
	hammer2_nofs_leave();
}

/*
 * Linux: the order held by a frontend across work of its own and the XOP
 * it then starts with HAMMER2_XOP_ORDERED: the writeback of a folio
 * smaller than its block, which fills the block once before its write
 * (hammer2_strategy_fill()).  With xop_order_off set nothing is taken, the
 * caller starts its XOP without the flag, and the start counts it
 * withdrawn as it counts any other.
 */
int
hammer2_xop_order_lock(hammer2_inode_t *ip)
{
	if (HAMMER2_XOP_ORDER_OFF)
		return (0);
	down_write(&ip->xop_sem);
#ifdef CONFIG_LOCKDEP
	ip->order_tid = READ_ONCE(ip->pmp->modify_tid);
#endif
	hammer2_nofs_enter();
	return (1);
}

void
hammer2_xop_order_unlock(hammer2_inode_t *ip)
{
	up_write(&ip->xop_sem);
	hammer2_nofs_leave();
}

/*
 * Linux: the rerun of a lookup whose collect failed EDEADLK on an inode's
 * chain (hammer2.h).  The inode is found by number in the hash, which an
 * inode with a local XOP in flight does not leave (a frontend holding it
 * holds a reference), and its read side is taken.  A miss means no local
 * XOP on it is in flight, and the rerun runs unguarded.  The caller holds
 * no inode lock it would need after this; hammer2_xop_rerun_end() is
 * called before hammer2_inode_get() locks the target.
 */
hammer2_inode_t *
hammer2_xop_rerun_begin(hammer2_pfs_t *pmp, hammer2_tid_t inum)
{
	hammer2_inode_t *ip;

	HAMMER2_XOP_RERUN();
	ip = hammer2_inode_lookup(pmp, inum);
	if (ip) {
		down_read(&ip->xop_sem);
		hammer2_nofs_enter();	/* a held order, hammer2_xop_order_take() */
	}
	return (ip);
}

void
hammer2_xop_rerun_end(hammer2_inode_t *ip)
{
	if (ip == NULL)
		return;
	up_read(&ip->xop_sem);
	hammer2_nofs_leave();
	hammer2_inode_drop(ip);
}

#ifdef HAMMER2_INVARIANTS
//#define XOP_ADMIN_DEBUG
static __inline void
xop_storage_func(hammer2_xop_head_t *xop, hammer2_inode_t *ip, void *scratch,
    int i)
{
#ifdef XOP_ADMIN_DEBUG
	hprintf("xop_%s inum %016llx index %d\n",
	    xop->desc->id, (long long)ip->meta.inum, i);
#endif
	xop->desc->storage_func((hammer2_xop_t *)xop, scratch, i);
#ifdef XOP_ADMIN_DEBUG
	hprintf("xop_%s inum %016llx index %d done\n",
	    xop->desc->id, (long long)ip->meta.inum, i);
#endif
}
#else
#define xop_storage_func(xop, ip, scratch, i)	\
	xop->desc->storage_func((hammer2_xop_t *)xop, scratch, i)
#endif

/*
 * Start a XOP on every cluster element except one.
 *
 * This is upstream's hammer2_xop_start_except() reduced to what the port
 * can honour.  Upstream assigns the work to a worker thread drawn from a
 * pool partitioned by inode and cluster element, and the except index
 * exists because a thread must not be asked to fetch the element it is
 * itself standing on.  This port runs XOPs synchronously, which
 * README.porting.md records as the FreeBSD port's choice and this one's,
 * so there is no pool to partition and no thread to exclude: the storage
 * function runs in the caller for each element but the excepted one, and
 * the routing is the whole of what the callers in synchro.c need.
 *
 * What is NOT carried is the worker pool, and nothing here pretends
 * otherwise.  The callers in synchro.c start an ipcluster or scanall XOP
 * for the elements other than their own, which is how a master reads
 * what a slave holds; the synchronous port answers that by running each of
 * them here.  A pool would let them overlap, and the port does not overlap
 * XOPs except strategy ones, which is the choice already recorded.
 *
 * hammer2_writepages() calls this with the debug build's write_except,
 * -1 otherwise.  Every other XOP arrives through hammer2_xop_start(),
 * which is this function with a notidx of -1, as it is upstream.  The
 * port had two copies of the element selection, and they drifted: the one
 * here read the inode's cluster with no spin held and ran every element
 * the inode claimed, including one allocated after the XOP, with no FIFO.
 */
void
hammer2_xop_start_except(hammer2_xop_head_t *xop, hammer2_xop_desc_t *desc,
    int notidx)
{
	hammer2_inode_t *ip1 = xop->ip1;
	hammer2_pfs_t *fpmp = ip1->pmp;	/* Linux: the audit's counters */
	uint32_t front = 0;
	uint32_t mask;
	int i, withdrawn;	/* Linux: withdrawn */
	int replica, own;	/* Linux: R1 */
#if defined(HAMMER2_LOCKDEBUG)
	uint32_t skipped = 0;	/* Linux: sync_slave_nofront */
#endif

	KKASSERT(ip1);
	hammer2_assert_cluster(&ip1->cluster);
	xop->desc = desc;

	xop->scratch = NULL;	/* Linux: no storage function here uses one */

	/*
	 * XXX Linux: DragonFly serializes only non-strategy XOPs on an inode
	 * and spreads strategy XOPs across its worker groups by block; the
	 * synchronous ports gate every XOP, which serialized the reads of
	 * one file across every CPU and left the readahead workers spinning
	 * for the dependency lock.  The strategy XOP holds the inode shared
	 * and its chains shared, and those are the guards it runs under.
	 *
	 * XXX Linux: the dependencies are taken once per XOP, here, because
	 * hammer2_xop_retire() releases them once, at the last retire.  The
	 * FreeBSD port takes them inside the loop, once per cluster element,
	 * which is the same thing while a cluster has one element; with two,
	 * the second element found the first's dependency set and slept on
	 * it for good, holding whatever the caller held.  The periodic sync
	 * did so holding the PFS root exclusively, which wedged the sync
	 * thread and the unmount behind it.
	 *
	 * Linux: the order is taken first, before the dependencies, and
	 * released after the element loop (hammer2.h), or by the frontend
	 * after its collect where it asked (HAMMER2_XOP_ORDERHOLD).  With xop_order_off
	 * set, hammer2_xop_withdrawn counts the ordered XOP for the length
	 * of its loop instead, which is what order_check reads.  A block
	 * write that can run one element at most takes the read side: two
	 * of them on one file then overlap, as upstream's do, and each
	 * still waits out an XOP holding the order for write.
	 * DEFER(a guarded read failing EIO on a PFS with a remote MASTER mounted read-write):
	 * a peer writes its own element while this host's read runs two
	 * elements, the peer's reached through its server path, which takes
	 * none of this host's order locks, so the read can meet the write
	 * between its elements.  A lease PFS cannot: only the holder writes,
	 * and a replica's read runs the one remote element it registers, its
	 * source's (R1, below), however many masters there are.
	 */
	withdrawn = 0;
	if (desc->ordered && !(xop->flags & HAMMER2_XOP_ORDERED)) {
		if (HAMMER2_XOP_ORDER_OFF)
			withdrawn = 1;
		else if ((xop->flags & HAMMER2_XOP_STRATEGY) &&
		    xop->cluster.nchains < 2)
			hammer2_xop_order_share(xop);
		else
			hammer2_xop_order_take(xop);
	}
	if (withdrawn)
		HAMMER2_XOP_WITHDRAW(1);
	/*
	 * XXX Linux: an ordered XOP's tid is drawn again under the order.  A
	 * block write runs with no inode lock, so with the allocation's the
	 * inode could be synced and flushed at a later tid between the two,
	 * and the block then land under it at the older: the inode's
	 * modify_tid did not move, and a pass that compares it with a slave's
	 * took the slave's copy, without the block, for this one.  The flush
	 * takes the order for write, so a tid drawn here is later than that of
	 * any flush before the block; one after it raises the inode.  The
	 * other way round, an inode sync that waited out a block write stamped
	 * the inode below the tid the write had left there.  Two block writes
	 * of one file share the order, and either may stamp the inode past the
	 * other's tid (it splits the inode's block table): both are in the
	 * next flush, and the inode is stamped again at the next sync
	 * (hammer2_writepages()).
	 */
	if (desc->ordered && xop->mtid) {
		xop->mtid = hammer2_trans_sub(ip1->pmp);
		if (desc == &hammer2_strategy_write_desc)
			HAMMER2_DEBUG_WRITE_TID(ip1, &xop->mtid);
	}
	if (!(xop->flags & HAMMER2_XOP_STRATEGY))
		hammer2_xop_testset_ipdep(ip1);
	if (xop->ip2)
		hammer2_xop_testset_ipdep(xop->ip2);
	if (xop->ip3 && xop->ip3 != xop->ip1) /* rename */
		hammer2_xop_testset_ipdep(xop->ip3);
	if (xop->ip4 && xop->ip4 != xop->ip2) /* rename */
		hammer2_xop_testset_ipdep(xop->ip4);

	/*
	 * XXX Linux: the elements to run are read from the inode once, into
	 * chk_mask, before any runs.  A strategy XOP holds no inode lock, so
	 * the cluster can change while it runs, and the write's completion
	 * asks whether a later element will run; reading the live cluster
	 * for that and for this loop separately could leave the folio with
	 * no element to complete it, or two.  chk_mask is the set retire
	 * already cleans, so recording it early changes nothing there.
	 *
	 * Upstream reads this array under pmp->xop_spin and marks in place
	 * that it is not stable without one.  The spin held here is the
	 * inode's, because what needs covering is the array rather than the
	 * worker queue the upstream spin also protected.
	 */
	/*
	 * Linux: a lease replica's frontend reaches the holder's element
	 * alone (doc/LEASE_PROTOCOL_DESIGN.md, section 4, R1).  Each local
	 * slot of the PFS is left out and marked, and the check counts
	 * neither it nor its absence, whether or not the inode holds a chain
	 * there: one first resolved through the holder holds none, and a slot
	 * unmarked would count in progress.  The PFS sync's chain sync and flush
	 * are the other way round: their commits (the pass's, the term's) are
	 * the replica's own writes, so they run the local slots alone, and the
	 * holder's element is left out and marked; run there, the chain sync
	 * of a modified root failed on the proxy and set the PFS's error
	 * sequence at every snapshot the pass took.  The thread names its own
	 * slot (notidx) or runs on a snapshot PFS, and is never marked, but for
	 * a replica's election of its source, which names none and is marked
	 * like a read (hammer2_sync_pass_snap()).
	 */
	replica = notidx < 0 && READ_ONCE(ip1->pmp->lease_replica);
	own = replica && (desc == &hammer2_inode_chain_sync_desc ||
	    desc == &hammer2_inode_flush_desc ||
	    desc == &hammer2_inode_flush_ordered_desc);

	/* Linux: a holder's as well, whose term may end before its check */
	if (replica || READ_ONCE(ip1->pmp->lease_holder))
		xop->cluster.flags |= HAMMER2_CLUSTER_LEASEONE;
	hammer2_spin_sh(&ip1->cluster_spin);
	for (i = 0; i < ip1->cluster.nchains &&
	    i < xop->cluster.nchains; ++i) {	/* FIFOs exist to here */
		if (replica && (own ? hammer2_pfs_bdev(ip1->pmp, i) == NULL :
		    hammer2_pfs_bdev(ip1->pmp, i) != NULL)) {	/* Linux: R1 */
			xop->cluster.array[i].flags |= HAMMER2_CITEM_LEASESKIP;
			continue;
		}
		if (i == notidx || ip1->cluster.array[i].chain == NULL)
			continue;
#if defined(HAMMER2_LOCKDEBUG)
		/*
		 * Linux: sync_slave_nofront.  The one write it lets through
		 * is the PFS root's VOLHDR flush in the sync a snapshot body
		 * runs on its thread, without which the slave device's
		 * volume header would sit dirty in the next cut's count.
		 */
		if (READ_ONCE(hammer2_sync_slave_nofront) &&
		    (xop->flags & HAMMER2_XOP_MODIFYING) &&
		    ip1->pmp->pfs_types[i] == HAMMER2_PFSTYPE_SLAVE &&
		    !((xop->flags & HAMMER2_XOP_VOLHDR) &&
		    READ_ONCE(ip1->pmp->nofront_exempt) == current)) {
			skipped |= 1U << i;
			continue;
		}
#endif
		/*
		 * Linux: a write the synchronization pass's audit counts; see
		 * hammer2_pfs.slave_front_start.  The pass's own XOPs name its
		 * slot and never come here.
		 */
		if ((xop->flags & HAMMER2_XOP_MODIFYING) &&
		    fpmp->pfs_types[i] == HAMMER2_PFSTYPE_SLAVE &&
		    desc != &hammer2_inode_flush_desc &&
		    desc != &hammer2_inode_flush_ordered_desc &&
		    desc != &hammer2_inode_chain_sync_desc &&
		    desc != &hammer2_ipcluster_desc)
			front |= 1U << i;
		atomic_set_32(&xop->chk_mask, 1U << i);
	}
#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * Linux: with every element a SLAVE there is no other to run, and a
	 * strategy write completes its folio only inside an element's run,
	 * so the skipped ones run after all.
	 */
	if (xop->chk_mask == 0 && skipped) {
		pr_notice_once("hammer2: sync_slave_nofront found no element but a SLAVE\n");
		atomic_set_32(&xop->chk_mask, skipped);
	}
#endif
	/*
	 * An element added since hammer2_xop_alloc() has no FIFO and is not
	 * run.  Membership grows after mount when an element joins a
	 * mounted PFS, a later local mount's (hammer2_pfsalloc()) or a
	 * remote registration's, either of which can race a frontend XOP;
	 * the XOP reads the elements it started with and the next one runs
	 * the new element, so it is said and not warned.
	 */
	if (ip1->cluster.nchains > xop->cluster.nchains)
		pr_notice_once("hammer2: cluster grew from %d to %d under an XOP\n",
		    xop->cluster.nchains, ip1->cluster.nchains);
	hammer2_spin_unsh(&ip1->cluster_spin);

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		mask = 1LLU << i;
		if ((xop->chk_mask & mask) == 0)
			continue;
#if defined(HAMMER2_LOCKDEBUG)
		if ((xop->chk_mask & (mask - 1)) &&	/* Linux: xop_gap_ms */
		    READ_ONCE(hammer2_xop_gap_ms) &&
		    sysfs_streq(hammer2_xop_gap_desc, desc->id))
			msleep(READ_ONCE(hammer2_xop_gap_ms));
#endif
		atomic_set_32(&xop->run_mask, mask);
		if (front & mask)	/* Linux */
			atomic_add_int(&fpmp->slave_front_start, 1);

		if (hammer2_xop_active(xop)) {
			/* XXX Linux: a remote element runs over its connection */
			if (!hammer2_remote_xop(xop, i))
				xop_storage_func(xop, ip1, xop->scratch, i);
			hammer2_xop_retire(xop, mask);
		} else {
			hammer2_xop_feed(xop, NULL, i, ECONNABORTED);
			hammer2_xop_retire(xop, mask);
		}
		if (front & mask)	/* Linux */
			atomic_add_int(&fpmp->slave_front_done, 1);
	}
	if (!(xop->flags & HAMMER2_XOP_ORDERHOLD))	/* Linux */
		hammer2_xop_order_release(xop);
	if (withdrawn)
		HAMMER2_XOP_WITHDRAW(-1);	/* Linux */
}

/*
 * Start a XOP request, queueing it to all nodes in the cluster to
 * execute the cluster op.
 */
void
hammer2_xop_start(hammer2_xop_head_t *xop, hammer2_xop_desc_t *desc)
{
	hammer2_xop_start_except(xop, desc, -1);
}

/*
 * Retire a XOP.  Used by both the VOP frontend and by the XOP backend.
 */
void
hammer2_xop_retire(hammer2_xop_head_t *xop, uint32_t mask)
{
	hammer2_chain_t *chain, *dropch[HAMMER2_MAXCLUSTER];
	hammer2_inode_t *ip;
	hammer2_xop_fifo_t *fifo;
	uint32_t omask;
	int prior_nchains, i;

	/* Remove the frontend collector or remove a backend feeder. */
	KASSERTMSG(xop->run_mask & mask,
	    "run_mask %x vs mask %x", xop->run_mask, mask);
	omask = atomic_fetchadd_32(&xop->run_mask, -mask);

	/* More than one entity left. */
	if ((omask & HAMMER2_XOPMASK_ALLDONE) != mask)
		return;

	/*
	 * All collectors are gone, we can cleanup and dispose of the XOP.
	 * Cleanup the collection cluster.
	 */
	/*
	 * Cleanup the xop's cluster.  If there is an inode reference,
	 * cache the cluster chains in the inode to improve performance,
	 * preventing them from recursively destroying the chain recursion.
	 *
	 * Note that ip->ccache[i] does NOT necessarily represent usable
	 * chains or chains that are related to the inode.  The chains are
	 * simply held to prevent bottom-up lastdrop destruction of
	 * potentially valuable resolved chain data.
	 */
	if (xop->ip1) {
		/*
		 * Cache cluster chains in a convenient inode.  The chains
		 * are cache ref'd but not held.  The inode simply serves
		 * as a place to cache the chains to prevent the chains
		 * from being cleaned up.
		 */
		ip = xop->ip1;
		hammer2_spin_ex(&ip->cluster_spin);
		prior_nchains = ip->ccache_nchains;
		for (i = 0; i < prior_nchains; ++i) {
			dropch[i] = ip->ccache[i].chain;
			ip->ccache[i].chain = NULL;
		}
		for (i = 0; i < xop->cluster.nchains; ++i) {
			ip->ccache[i] = xop->cluster.array[i];
			if (ip->ccache[i].chain)
				hammer2_chain_ref(ip->ccache[i].chain);
		}
		ip->ccache_nchains = i;
		hammer2_spin_unex(&ip->cluster_spin);

		/* Drop prior cache. */
		for (i = 0; i < prior_nchains; ++i) {
			chain = dropch[i];
			if (chain)
				hammer2_chain_drop(chain);
		}
	}

	for (i = 0; i < xop->cluster.nchains; ++i) {
		xop->cluster.array[i].flags = 0;
		chain = xop->cluster.array[i].chain;
		if (chain) {
			xop->cluster.array[i].chain = NULL;
			hammer2_chain_drop_unhold(chain);
		}
	}

	/*
	 * Cleanup the fifos.  Since we are the only entity left on this
	 * xop we don't have to worry about fifo flow control.
	 */
	mask = xop->chk_mask;
	for (i = 0; mask && i < HAMMER2_MAXCLUSTER; ++i) {
		fifo = &xop->collect[i];
		while (fifo->ri != fifo->wi) {
			chain = fifo->array[fifo->ri & fifo_mask(xop)];
			if (chain)
				hammer2_chain_drop_unhold(chain);
			++fifo->ri;
		}
		mask &= ~(1U << i);
	}

	/*
	 * Linux: hammer2_xop_start_except() released the order on the task
	 * that took it; a retire can run on another, which must not.
	 */
	WARN_ON_ONCE(xop->norder != 0);

	/* The inode is only held at this point, simply drop it. */
	if (xop->ip1) {
		/* XXX Linux: strategy XOPs never took it, see hammer2_xop_start() */
		if (!(xop->flags & (HAMMER2_XOP_STRATEGY |
		    HAMMER2_XOP_UNDEPENDED)))	/* Linux */
			hammer2_xop_unset_ipdep(xop->ip1);
		hammer2_inode_drop(xop->ip1);
		xop->ip1 = NULL;
	}
	if (xop->ip2) {
		hammer2_xop_unset_ipdep(xop->ip2);
		hammer2_inode_drop(xop->ip2);
		xop->ip2 = NULL;
	}
	if (xop->ip3) {
		if (xop->ip3 && xop->ip3 != xop->ip1) /* rename */
			hammer2_xop_unset_ipdep(xop->ip3);
		hammer2_inode_drop(xop->ip3);
		xop->ip3 = NULL;
	}
	if (xop->ip4) {
		if (xop->ip4 && xop->ip4 != xop->ip2) /* rename */
			hammer2_xop_unset_ipdep(xop->ip4);
		hammer2_inode_drop(xop->ip4);
		xop->ip4 = NULL;
	}

	if (xop->name1) {
		if (xop->name1 != xop->name_buf)
			hfree(xop->name1, M_HAMMER2, strlen(xop->name1) + 1);
		xop->name1 = NULL;
		xop->name1_len = 0;
	}
	if (xop->name2) {
		hfree(xop->name2, M_HAMMER2, strlen(xop->name2) + 1);
		xop->name2 = NULL;
		xop->name2_len = 0;
	}

	for (i = 0; i < xop->cluster.nchains; ++i) {
		fifo = &xop->collect[i];
		KKASSERT(fifo->array == NULL || xop->fifo_size > 0);
		KKASSERT(fifo->errors == NULL || xop->fifo_size > 0);
		hammer2_xop_fifo_free(xop, fifo, xop->fifo_size);
	}

	if (xop->scratch)
		hfree(xop->scratch, M_HAMMER2, hammer2_get_logical());

	uma_zfree(hammer2_zone_xops, xop);
}

/*
 * (Backend) Feed chain data.
 * The chain must be locked (either shared or exclusive).  The caller may
 * unlock and drop the chain on return.  This function will add an extra
 * ref and hold the chain's data for the pass-back.
 *
 * No xop lock is needed because we are only manipulating fields under
 * our direct control.
 *
 * Returns 0 on success and a HAMMER2 error code if sync is permanently
 * lost.  The caller retains a ref on the chain but by convention
 * the lock is typically inherited by the xop (caller loses lock).
 *
 * Returns non-zero on error.  In this situation the caller retains a
 * ref on the chain but loses the lock (we unlock here).
 */
int
hammer2_xop_feed(hammer2_xop_head_t *xop, hammer2_chain_t *chain, int clindex,
    int error)
{
	hammer2_xop_fifo_t *fifo;
	size_t old_fifo_size;
	int i;	/* Linux */

	/* Early termination (typically of xop_readir). */
	if (hammer2_xop_active(xop) == 0) {
		error = HAMMER2_ERROR_ABORTED;
		goto done;
	}

	/*
	 * Entry into the XOP collector.
	 * We own the fifo->wi for our clindex.
	 */
	fifo = &xop->collect[clindex];
	while (fifo->ri == fifo->wi - xop->fifo_size) {
		if ((xop->run_mask & HAMMER2_XOPMASK_VOP) == 0) {
			error = HAMMER2_ERROR_ABORTED;
			goto done;
		}
		old_fifo_size = xop->fifo_size;
		xop->fifo_size *= 2;
		/*
		 * XXX Linux: every element's FIFO, not this one alone.  The
		 * size and the mask are the XOP's and the arrays are each
		 * element's, so growing one left the others at the old size
		 * under the new mask, and the next element to feed wrote past
		 * its arrays.  KASAN caught it in a readdir of 36 entries on a
		 * two-element cluster.
		 */
		for (i = 0; i < xop->cluster.nchains; ++i)
			hammer2_xop_fifo_alloc(xop, &xop->collect[i],
			    xop->fifo_size, old_fifo_size);
	}

	if (chain)
		hammer2_chain_ref_hold(chain);
	if (error == 0 && chain)
		error = chain->error;
	fifo->errors[fifo->wi & fifo_mask(xop)] = error;
	fifo->array[fifo->wi & fifo_mask(xop)] = chain;
	++fifo->wi;

	error = 0;
done:
	return (error);
}

/*
 * (Frontend) collect a response from a running cluster op.
 * Responses are collected into a cohesive response >= collect_key.
 *
 * Returns 0 on success plus a filled out xop->cluster structure.
 * Return ENOENT on normal termination.
 * Otherwise return an error.
 */
int
hammer2_xop_collect(hammer2_xop_head_t *xop, int flags)
{
	hammer2_xop_fifo_t *fifo;
	hammer2_chain_t *chain;
	hammer2_key_t lokey;
	int i, keynull, adv, error;

	/*
	 * First loop tries to advance pieces of the cluster which
	 * are out of sync.
	 */
again:
	lokey = HAMMER2_KEY_MAX;
	keynull = HAMMER2_CHECK_NULL;

	for (i = 0; i < xop->cluster.nchains; ++i) {
		chain = xop->cluster.array[i].chain;
		if (chain == NULL) {
			adv = 1;
		} else if (chain->bref.key < xop->collect_key) {
			adv = 1;
		} else {
			keynull &= ~HAMMER2_CHECK_NULL;
			if (lokey > chain->bref.key)
				lokey = chain->bref.key;
			adv = 0;
		}
		if (adv == 0)
			continue;

		/* Advance element if possible, advanced element may be NULL. */
		if (chain)
			hammer2_chain_drop_unhold(chain);

		fifo = &xop->collect[i];
		if (fifo->ri != fifo->wi) {
			chain = fifo->array[fifo->ri & fifo_mask(xop)];
			error = fifo->errors[fifo->ri & fifo_mask(xop)];
			++fifo->ri;
			xop->cluster.array[i].chain = chain;
			xop->cluster.array[i].error = error;
			if (chain == NULL)
				xop->cluster.array[i].flags |=
				    HAMMER2_CITEM_NULL;
			--i; /* Loop on same index. */
		} else {
			/*
			 * Retain CITEM_NULL flag.  If set just repeat EOF.
			 * If not, the NULL,0 combination indicates an
			 * operation in-progress.
			 */
			xop->cluster.array[i].chain = NULL;
			/* Retain any CITEM_NULL setting. */
			/*
			 * XXX Linux: an element started (chk_mask), already
			 * retired (run_mask) and having fed (wi) will feed
			 * nothing more, so its empty FIFO is its end.  A
			 * one-chain XOP (the strategy read, nresolve, the
			 * lookup by inode number, bmap) feeds no end after
			 * its chain, and a key the quorum steps over (ESRCH)
			 * drained every element to here, so the check read
			 * them all as in progress and the call failed
			 * EINPROGRESS.  Upstream runs its elements on worker
			 * threads, and from its code, not run, its strategy
			 * read would leave the bio uncompleted in this state.
			 * An element left out by hammer2_xop_start_except()
			 * was never started, and one that fed nothing has
			 * not answered; both stay in progress, as the sync
			 * thread reads the first.
			 */
			if ((xop->chk_mask & ~xop->run_mask & (1U << i)) != 0 &&
			    fifo->wi != 0)
				xop->cluster.array[i].flags |=
				    HAMMER2_CITEM_NULL;
		}
	}

	/*
	 * Determine whether the lowest collected key meets clustering
	 * requirements.  Returns HAMMER2_ERROR_*:
	 *
	 * 0		 - key valid, cluster can be returned.
	 *
	 * ENOENT	 - normal end of scan, return ENOENT.
	 *
	 * ESRCH	 - sufficient elements collected, quorum agreement
	 *		   that lokey is not a valid element and should be
	 *		   skipped.
	 *
	 * EDEADLK	 - sufficient elements collected, no quorum agreement
	 *		   (and no agreement possible).  In this situation a
	 *		   repair is needed, for now we loop.
	 *
	 * EIO		 - IO error or CRC check error from hammer2_cluster_check()
	 *
	 * XXX Linux: the two skips were dropped with the codes when the port
	 * collapsed the check's result to EIO, and came back on 2026-10-18
	 * with a listing that returned the entry before a slave-only key on
	 * every getdents(2); the EDEADLK skip went again in 1.0.92, below.
	 * The elements run to completion before the collect, so upstream's
	 * EINPROGRESS wait has nothing to wait for.
	 */
	error = hammer2_cluster_check(&xop->cluster, lokey, keynull);

	if (lokey == HAMMER2_KEY_MAX)
		xop->collect_key = lokey;
	else
		xop->collect_key = lokey + 1;

	if (error == HAMMER2_ERROR_ESRCH) {
		if (lokey != HAMMER2_KEY_MAX)
			goto again;
		error = HAMMER2_ERROR_ENOENT;
	}
	/*
	 * XXX Linux: masters that disagree on media fail the key rather than
	 * loop past it (doc/CLUSTER_PROTOCOL_DESIGN.md, decision C: EIO for a
	 * reachable quorum that disagrees).  Stepped over, the key read as a
	 * hole: a read zero-filled the block, and from the code a partial
	 * write into it would read those zeros and write them back over both
	 * masters' copies.  collect_key is already past the key.  The print
	 * is rate-limited.
	 */
	if (error == HAMMER2_ERROR_EDEADLK) {
		/* XXX Linux: %jx, which printk does not implement */
		pr_warn_ratelimited("hammer2: no quorum possible lokey %016llx\n",
			(unsigned long long)lokey);
	}

	return (error);
}

/****************************************************************************
 *			    HAMMER2 THREAD API				    *
 ****************************************************************************/

/*
 * The worker threads a PFS or a device keeps for the synchronization and
 * bulkfree machinery.  Carried from DragonFly's hammer2_admin.c, which
 * this port already carries the XOP half of.
 *
 * These are flags-and-wakeup, not messages: a request is a bit set on the
 * thread's own flag word and a wakeup on that address, and the thread
 * decides what to do when it next looks.  The flag word is the wait
 * channel, as upstream has it.  Each tsleep_interlock()/tsleep(PINTERLOCKED)
 * pair is a marked edit to tsleep_word(), whose comment in hammer2_os.h
 * says why the pair cannot be shimmed and why the word's own value is the
 * condition that closes the same window.
 */

/*
 * Set flags and wakeup any waiters.
 *
 * WARNING! During teardown (thr) can disappear the instant our cmpset
 *	    succeeds.
 */
void
hammer2_thr_signal(hammer2_thread_t *thr, uint32_t flags)
{
	uint32_t oflags;
	uint32_t nflags;

	for (;;) {
		oflags = thr->flags;
		cpu_ccfence();
		nflags = (oflags | flags) & ~HAMMER2_THREAD_WAITING;

		if (oflags & HAMMER2_THREAD_WAITING) {
			if (atomic_cmpset_int(&thr->flags, oflags, nflags)) {
				wakeup(&thr->flags);
				break;
			}
		} else {
			if (atomic_cmpset_int(&thr->flags, oflags, nflags))
				break;
		}
	}
}

/*
 * Set and clear flags and wakeup any waiters.
 *
 * WARNING! During teardown (thr) can disappear the instant our cmpset
 *	    succeeds.
 */
void
hammer2_thr_signal2(hammer2_thread_t *thr, uint32_t posflags,
    uint32_t negflags)
{
	uint32_t oflags;
	uint32_t nflags;

	for (;;) {
		oflags = thr->flags;
		cpu_ccfence();
		nflags = (oflags | posflags) &
			 ~(negflags | HAMMER2_THREAD_WAITING);
		if (oflags & HAMMER2_THREAD_WAITING) {
			if (atomic_cmpset_int(&thr->flags, oflags, nflags)) {
				wakeup(&thr->flags);
				break;
			}
		} else {
			if (atomic_cmpset_int(&thr->flags, oflags, nflags))
				break;
		}
	}
}

/*
 * Wait until all the bits in flags are set.
 *
 * WARNING! During teardown (thr) can disappear the instant our cmpset
 *	    succeeds.
 */
void
hammer2_thr_wait(hammer2_thread_t *thr, uint32_t flags)
{
	uint32_t oflags;
	uint32_t nflags;
	int waited;

	/*
	 * XXX Linux: bounded.  The loop below waits for bits the thread sets
	 * as it enters the state, and this port measured what an unbounded
	 * one costs on 2026-10-13: the sync thread oopsed inside its kthread,
	 * so it never reached the code that sets HAMMER2_THREAD_FROZEN, and
	 * the unmount sat here printing the same line every 62 seconds at
	 * t=3695, 3757, 3819 and 3880 with a live td and the bit unset until
	 * the run was killed at its 1500 s bound.  A fault the port cannot
	 * prevent must not also become a wedged unmount, so the wait now
	 * gives up: it marks the device in error, which is how every other
	 * unrecoverable condition in this module fails, and returns with the
	 * bits it has.  hpanic's contract is that it returns; see
	 * doc/README.porting.md.
	 *
	 * The bound is generous because the work being waited on is a sync
	 * thread reaching its next loop, which the same log shows taking well
	 * under a second when the thread is healthy: both waits that resolved
	 * did so inside one sleep timeout, and the frozen state is entered
	 * before the thread sleeps rather than after a pass.
	 *
	 * ponytail: 120 tries of hz*60 is two hours, a ceiling rather than a
	 * budget, so the ordinary path pays one comparison per iteration and
	 * a genuinely wedged teardown is still two hours. Lower it if a real
	 * teardown ever approaches it.
	 */
	waited = 0;
	while ((thr->flags & flags) != flags) {
		oflags = thr->flags;
		cpu_ccfence();
		if ((oflags & flags) == flags)
			break;
		if (++waited > 120) {
			kprintf("thr_wait: thr %p want %04x td %p flags %04x "
			    "not set after %d tries, device in error\n",
			    thr, flags, thr->td, thr->flags, waited - 1);
			/* XXX Linux: hpanic marks the device in error and returns */
			hpanic("thread did not reach state %04x", flags);
			break;
		}
		nflags = oflags | HAMMER2_THREAD_WAITING;
		/* XXX Linux: tsleep_interlock() and PINTERLOCKED, see os.h */
		if (atomic_cmpset_int(&thr->flags, oflags, nflags)) {
			tsleep_word(&thr->flags, nflags, 0, "h2twait", hz*60);
		}
	}
}

/*
 * Wait until any of the bits in flags are set, with timeout.
 *
 * WARNING! During teardown (thr) can disappear the instant our cmpset
 *	    succeeds.
 *
 * Upstream's test is for ETIMEDOUT, and DragonFly's tsleep() reports a
 * timeout as EWOULDBLOCK, so as written the timeout never ends the wait.
 * Both of upstream's callers, the XOP helper and bulkfree threads, are
 * absent here, so nothing in this port waits on it; the text is upstream's
 * and the defect is upstream's to settle.
 */
int
hammer2_thr_wait_any(hammer2_thread_t *thr, uint32_t flags, int timo)
{
	uint32_t oflags;
	uint32_t nflags;
	int error;

	error = 0;
	for (;;) {
		oflags = thr->flags;
		cpu_ccfence();
		if (oflags & flags)
			break;
		nflags = oflags | HAMMER2_THREAD_WAITING;
		/* XXX Linux: tsleep_interlock() and PINTERLOCKED, see os.h */
		if (atomic_cmpset_int(&thr->flags, oflags, nflags)) {
			error = tsleep_word(&thr->flags, nflags, 0,
				       "h2twait", timo);
		}
		if (error == ETIMEDOUT) {
			error = HAMMER2_ERROR_ETIMEDOUT;
			break;
		}
	}
	return (error);
}

/*
 * Wait until the bits in flags are clear.
 *
 * WARNING! During teardown (thr) can disappear the instant our cmpset
 *	    succeeds.
 */
void
hammer2_thr_wait_neg(hammer2_thread_t *thr, uint32_t flags)
{
	uint32_t oflags;
	uint32_t nflags;
	int waited;

	/*
	 * XXX Linux: bounded as hammer2_thr_wait() is, for the same fault:
	 * the unmount's unfreeze waits for the sync thread to clear
	 * HAMMER2_THREAD_FROZEN itself, which a thread that faulted while
	 * frozen never does.
	 */
	waited = 0;
	for (;;) {
		oflags = thr->flags;
		cpu_ccfence();
		if ((oflags & flags) == 0)
			break;
		if (++waited > 120) {
			kprintf("thr_wait_neg: thr %p want %04x clear td %p flags %04x after %d tries, device in error\n",
			    thr, flags, thr->td, thr->flags, waited - 1);
			hpanic("thread did not leave state %04x", flags);
			break;
		}
		nflags = oflags | HAMMER2_THREAD_WAITING;
		/* XXX Linux: tsleep_interlock() and PINTERLOCKED, see os.h */
		if (atomic_cmpset_int(&thr->flags, oflags, nflags)) {
			tsleep_word(&thr->flags, nflags, 0, "h2twait", hz*60);
		}
	}
}

/*
 * Initialize the supplied thread structure and start the thread.
 *
 * NOTE: the structure can be retained across mounts and unmounts for this
 *	 pmp, so the flags are put in a sane state first.
 */
void
hammer2_thr_create(hammer2_thread_t *thr, hammer2_pfs_t *pmp,
    hammer2_dev_t *hmp, const char *id, int clindex, int repidx,
    void (*func)(void *))
{
	int error;

	thr->pmp = pmp;		/* xop helpers */
	thr->hmp = hmp;		/* bulkfree */
	thr->clindex = clindex;
	thr->repidx = repidx;
	TAILQ_INIT(&thr->xopq);
	atomic_clear_int(&thr->flags, HAMMER2_THREAD_STOP |
				      HAMMER2_THREAD_STOPPED |
				      HAMMER2_THREAD_FREEZE |
				      HAMMER2_THREAD_FROZEN);
	if (thr->scratch == NULL)
		thr->scratch = hmalloc(MAXPHYS, M_HAMMER2, M_WAITOK | M_ZERO);
	if (repidx >= 0) {
		error = lwkt_create(func, thr, &thr->td, NULL, 0,
		    repidx % ncpus, "%s-%s.%02d", id,
		    pmp->pfs_names[clindex], repidx);
	} else if (pmp) {
		error = lwkt_create(func, thr, &thr->td, NULL, 0, -1,
		    "%s-%s", id, pmp->pfs_names[clindex]);
	} else {
		error = lwkt_create(func, thr, &thr->td, NULL, 0, -1, "%s", id);
	}
	/*
	 * XXX Linux: DragonFly's lwkt_create() cannot fail.  kthread_create()
	 * can, on memory or a fatal signal to the mounting task, and leaves
	 * thr->td NULL, which every other function here takes to mean the
	 * thread was never started.  The scratch buffer is released with it
	 * so a thread that does not exist holds nothing.
	 */
	if (error) {
		hprintf("cannot start thread %s: error %d\n", id, error);
		hfree(thr->scratch, M_HAMMER2, MAXPHYS);
		thr->scratch = NULL;
	}
}

/*
 * Terminate a thread.  Returns silently if the thread was never
 * initialized or has already been deleted.
 *
 * This is safe whether or not the thread is running, as it will either
 * stop or not stop depending on the flags.
 */
void
hammer2_thr_delete(hammer2_thread_t *thr)
{
	thread_t td = READ_ONCE(thr->td);	/* Linux: the thread clears it */

	if (td == NULL)
		return;
	hammer2_thr_signal(thr, HAMMER2_THREAD_STOP);
	hammer2_thr_wait(thr, HAMMER2_THREAD_STOPPED);
	/*
	 * XXX Linux: STOPPED is signalled from inside the thread body, which
	 * still has to return through the trampoline in this module's text,
	 * and the body clears thr->td itself, which is why it is read above.
	 * kthread_stop_put() waits for the task to exit and drops the
	 * reference lwkt_create() took, so a module unloaded after an unmount
	 * is not freeing code a thread is still running.
	 */
	kthread_stop_put(td);
	thr->td = NULL;
	thr->pmp = NULL;
	if (thr->scratch) {
		hfree(thr->scratch, M_HAMMER2, MAXPHYS);
		thr->scratch = NULL;
	}
	KKASSERT(TAILQ_EMPTY(&thr->xopq));
}

/*
 * Asynchronous remaster request.  Ask the synchronization thread to start
 * over soon, without waiting; it recalculates mastership when it does.
 */
void
hammer2_thr_remaster(hammer2_thread_t *thr)
{
	if (thr->td == NULL)
		return;
	hammer2_thr_signal(thr, HAMMER2_THREAD_REMASTER);
}

void
hammer2_thr_freeze_async(hammer2_thread_t *thr)
{
	hammer2_thr_signal(thr, HAMMER2_THREAD_FREEZE);
}

void
hammer2_thr_freeze(hammer2_thread_t *thr)
{
	if (thr->td == NULL)
		return;
	hammer2_thr_signal(thr, HAMMER2_THREAD_FREEZE);
	hammer2_thr_wait(thr, HAMMER2_THREAD_FROZEN);
}

void
hammer2_thr_unfreeze(hammer2_thread_t *thr)
{
	if (thr->td == NULL)
		return;
	hammer2_thr_signal(thr, HAMMER2_THREAD_UNFREEZE);
	hammer2_thr_wait_neg(thr, HAMMER2_THREAD_FROZEN);
}

int
hammer2_thr_break(hammer2_thread_t *thr)
{
	if (thr->flags & (HAMMER2_THREAD_STOP |
			  HAMMER2_THREAD_REMASTER |
			  HAMMER2_THREAD_FREEZE)) {
		return (1);
	}
	return (0);
}
