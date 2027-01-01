/*-
 * SPDX-License-Identifier: BSD-3-Clause
 *
 * Copyright (c) 2022-2023 Tomohiro Kusumi <tkusumi@netbsd.org>
 * Copyright (c) 2011-2023 The DragonFly Project.  All rights reserved.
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
#include <linux/posix_acl.h>
/* XXX Linux: <sys/priv.h> is FreeBSD's priv_check(9); the one call that
 * needed it is in hammer2_igetv(), which this port rewrote on
 * iget5_locked() and which does not make it.
 */

static void hammer2_inode_repoint(hammer2_inode_t *, hammer2_cluster_t *);
static void hammer2_inode_repoint_one(hammer2_inode_t *, hammer2_cluster_t *,
    int);

/*
 * XXX Linux: the inodes in memory by PFS and inode number.  Upstream has a
 * table in each hammer2_pfs, which every snapshot of a mounted device paid
 * for in memory, and each snapshot a synchronization pass takes in the time
 * to clear one and to walk it at its end.
 */
static hammer2_inum_hash_t *hammer2_inumhash __read_mostly;

/* Linux: take the inode *xipp out of its bucket, whose lock is held. */
static void
hammer2_inum_hash_remove(hammer2_inode_t **xipp)
{
	hammer2_inode_t *ip = *xipp;

	*xipp = ip->next;
	ip->next = NULL;
	atomic_clear_int(&ip->flags, HAMMER2_INODE_ONHASH);
	atomic_dec(&ip->pmp->inum_count);
}

int
hammer2_inum_hash_init(void)
{
	int i;

	hammer2_inumhash = kvmalloc_objs(*hammer2_inumhash,
	    HAMMER2_INUMHASH_SIZE);
	if (hammer2_inumhash == NULL)
		return (ENOMEM);
	for (i = 0; i < HAMMER2_INUMHASH_SIZE; ++i) {
		hammer2_spin_init(&hammer2_inumhash[i].spin, "h2mp_inum");
		hammer2_inumhash[i].base = NULL;
	}
	return (0);
}

void
hammer2_inum_hash_destroy(void)
{
	kvfree(hammer2_inumhash);
	hammer2_inumhash = NULL;
}

/*
 * Linux: the end of a PFS.  An inode still held is taken out, since the
 * next PFS may be given this one's address, and its chains stop naming the
 * PFS (hammer2_pfsfree()).
 */
void
hammer2_inum_hash_forget(hammer2_pfs_t *pmp)
{
	hammer2_inum_hash_t *hash;
	hammer2_inode_t *ip, **xipp;
	hammer2_chain_t *chain;
	int i, k;

	for (i = 0; i < HAMMER2_INUMHASH_SIZE &&
	    atomic_read(&pmp->inum_count) != 0; ++i) {
		hash = &hammer2_inumhash[i];
		hammer2_spin_ex(&hash->spin);
		for (xipp = &hash->base; (ip = *xipp) != NULL;) {
			if (ip->pmp != pmp) {
				xipp = &ip->next;
				continue;
			}
			for (k = 0; k < ip->cluster.nchains; ++k) {
				chain = ip->cluster.array[k].chain;
				if (chain)
					chain->pmp = NULL;
			}
			for (k = 0; k < ip->ccache_nchains; ++k) {
				chain = ip->ccache[k].chain;
				if (chain)
					chain->pmp = NULL;
			}
			if (ip->name_parent)
				ip->name_parent->pmp = NULL;
			hammer2_inum_hash_remove(xipp);
		}
		hammer2_spin_unex(&hash->spin);
	}
}

/*
 * Linux: the sideq's list lock was a third of the time of a chmod(2) by eight
 * programs, each queueing an inode of its own.  An inode no other has to go
 * with is put on a list of the CPU it is changed on, and moved from there to
 * depq with the rest of a batch, or by the first that needs its place in the
 * queue: whoever pairs it with another, marks it or takes the queue for a sync.
 * The caller holds pmp->list_spin.
 */
static void
hammer2_soloq_move_locked(hammer2_pfs_t *pmp, int cpu)
{
	struct hammer2_soloq *soloq = per_cpu_ptr(pmp->soloq, cpu);
	hammer2_inode_t *ip, *next;
	hammer2_depend_t *depend;

	if (llist_empty(&soloq->list))
		return;
	llist_for_each_entry_safe(ip, next,
	    llist_reverse_order(llist_del_all(&soloq->list)), solo) {
		depend = &ip->depend_static;
		TAILQ_INSERT_TAIL(&pmp->depq, depend, entry);
		TAILQ_INSERT_TAIL(&depend->sideq, ip, qentry);
		ip->depend = depend;
		++depend->count;
		++pmp->sideq_count;
		atomic_clear_int(&ip->flags, HAMMER2_INODE_SOLO);
	}
}

void
hammer2_soloq_settle_locked(hammer2_pfs_t *pmp)
{
	int cpu;

	if (pmp->soloq)
		for_each_possible_cpu(cpu)
			hammer2_soloq_move_locked(pmp, cpu);
}

/* An inode flagged a moment ago is on its list within a few instructions. */
void
hammer2_inode_settle_locked(hammer2_inode_t *ip)
{
	while (READ_ONCE(ip->flags) & HAMMER2_INODE_SOLO) {
		hammer2_soloq_move_locked(ip->pmp, READ_ONCE(ip->solo_cpu));
		cpu_relax();
	}
}

/*
 * Linux: mark a group for the sync that takes marked ones alone.  They stand
 * ahead of the others on depq, so that it stops at the first of those: it
 * walked them all, tens of thousands, for each fsync(2) and each round of the
 * syncer.  The caller holds pmp->list_spin and the group is on depq.
 */
void
hammer2_depend_mark_locked(hammer2_pfs_t *pmp, hammer2_depend_t *depend)
{
	depend->pass2 = 1;
	if (TAILQ_FIRST(&pmp->depq) != depend) {
		TAILQ_REMOVE(&pmp->depq, depend, entry);
		TAILQ_INSERT_HEAD(&pmp->depq, depend, entry);
	}
}

/*
 * Caller holds pmp->list_spin and the inode should be locked.  Merge ip
 * with the specified depend.
 *
 * If the ip is on SYNCQ it stays there and (void *)-1 is returned, indicating
 * that successive calls must ensure the ip is on a pass2 depend (or they are
 * all SYNCQ).  If the passed-in depend is not NULL and not (void *)-1 then
 * we can set pass2 on it and return.
 *
 * If the ip is not on SYNCQ it is merged with the passed-in depend, creating
 * a self-depend if necessary, and depend->pass2 is set according
 * to the PASS2 flag.  SIDEQ is set.
 */
static hammer2_depend_t *
hammer2_inode_setdepend_locked(hammer2_inode_t *ip, hammer2_depend_t *depend)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_depend_t *dtmp;
	hammer2_inode_t *iptmp;
#ifdef INVARIANTS
	int sanitychk = 0;
#endif
	hammer2_inode_settle_locked(ip);	/* Linux */

	/*
	 * If ip is SYNCQ its entry is used for the syncq list and it will
	 * no longer be associated with a dependency.  Merging this status
	 * with a passed-in depend implies PASS2.
	 */
	if (ip->flags & HAMMER2_INODE_SYNCQ) {
		if (depend == (void *)-1 || depend == NULL)
			return ((void *)-1);
		hammer2_depend_mark_locked(pmp, depend);	/* Linux */
		hammer2_trans_setflags(pmp, HAMMER2_TRANS_RESCAN);
		return (depend);
	}

	/*
	 * If ip is already SIDEQ, merge ip->depend into the passed-in depend.
	 * If it is not, associate the ip with the passed-in depend, creating
	 * a single-entry dependency using depend_static if necessary.
	 *
	 * NOTE: The use of ip->depend_static always requires that the
	 *	 specific ip containing the structure is part of that
	 *	 particular depend_static's dependency group.
	 */
	if (ip->flags & HAMMER2_INODE_SIDEQ) {
		/*
		 * Merge ip->depend with the passed-in depend.  If the
		 * passed-in depend is not a special case, all ips associated
		 * with ip->depend (including the original ip) must be moved
		 * to the passed-in depend.
		 */
		if (depend == NULL) {
			depend = ip->depend;
		} else if (depend == (void *)-1) {
			depend = ip->depend;
			depend->pass2 = 1;
		} else if (depend != ip->depend) {
			dtmp = ip->depend;
			while ((iptmp = TAILQ_FIRST(&dtmp->sideq)) != NULL) {
#ifdef INVARIANTS
				if (iptmp == ip)
					sanitychk = 1;
#endif
				TAILQ_REMOVE(&dtmp->sideq, iptmp, qentry);
				TAILQ_INSERT_TAIL(&depend->sideq, iptmp, qentry);
				iptmp->depend = depend;
			}
			KKASSERT(sanitychk == 1);
			depend->count += dtmp->count;
			depend->pass2 |= dtmp->pass2;
			TAILQ_REMOVE(&pmp->depq, dtmp, entry);
			dtmp->count = 0;
			dtmp->pass2 = 0;
		}
	} else {
		/*
		 * Add ip to the sideq, creating a self-dependency if
		 * necessary.
		 */
		hammer2_inode_ref(ip);
		atomic_set_int(&ip->flags, HAMMER2_INODE_SIDEQ);
		if (depend == NULL) {
			depend = &ip->depend_static;
			TAILQ_INSERT_TAIL(&pmp->depq, depend, entry);
		} else if (depend == (void *)-1) {
			depend = &ip->depend_static;
			depend->pass2 = 1;
			TAILQ_INSERT_TAIL(&pmp->depq, depend, entry);
		} /* else add ip to passed-in depend */
		TAILQ_INSERT_TAIL(&depend->sideq, ip, qentry);
		ip->depend = depend;
		++depend->count;
		++pmp->sideq_count;
	}

	if (ip->flags & HAMMER2_INODE_SYNCQ_PASS2)
		depend->pass2 = 1;
	if (depend->pass2) {
		hammer2_depend_mark_locked(pmp, depend);	/* Linux */
		hammer2_trans_setflags(pmp, HAMMER2_TRANS_RESCAN);
	}

	return (depend);
}

/*
 * Put a solo inode on the SIDEQ (meaning that its dirty).
 * This can also occur from inode_lock4() and inode_depend().
 *
 * Caller must pass-in a locked inode.
 */
void
hammer2_inode_delayed_sideq(hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp = ip->pmp;
	struct hammer2_soloq *soloq;	/* Linux */
	u_int flags;
	int full;

	for (;;) {
		/* Optimize case to avoid pmp spinlock. */
		flags = READ_ONCE(ip->flags);
		if (flags & (HAMMER2_INODE_SYNCQ | HAMMER2_INODE_SIDEQ))
			return;
		/* Linux: one a sync has put off sets the sync's flags too */
		if (pmp->soloq == NULL || (flags & HAMMER2_INODE_SYNCQ_PASS2)) {
			hammer2_spin_ex(&pmp->list_spin);
			hammer2_inode_setdepend_locked(ip, NULL);
			hammer2_spin_unex(&pmp->list_spin);
			return;
		}

		/* Linux: hammer2_soloq_move_locked() */
		hammer2_inode_ref(ip);
		soloq = get_cpu_ptr(pmp->soloq);
		if (atomic_cmpset_int(&ip->flags, flags,
		    flags | HAMMER2_INODE_SIDEQ | HAMMER2_INODE_SOLO))
			break;
		put_cpu_ptr(pmp->soloq);
		hammer2_inode_drop(ip);
	}
	WRITE_ONCE(ip->solo_cpu, smp_processor_id());
	if (llist_add(&ip->solo, &soloq->list))
		soloq->count = 0;
	full = ++soloq->count >= HAMMER2_SOLO_BATCH;
	if (full) {
		hammer2_spin_ex(&pmp->list_spin);
		hammer2_soloq_move_locked(pmp, smp_processor_id());
		hammer2_spin_unex(&pmp->list_spin);
	}
	put_cpu_ptr(pmp->soloq);
}

/*
 * Linux: take an inode off the SIDEQ, whose reference is the caller's then.
 * It hosts no other inode's group.  Caller holds pmp->list_spin.
 */
void
hammer2_inode_unqueue_locked(hammer2_inode_t *ip)
{
	hammer2_depend_t *depend = ip->depend;

	TAILQ_REMOVE(&depend->sideq, ip, qentry);
	if (--depend->count == 0) {
		TAILQ_REMOVE(&ip->pmp->depq, depend, entry);
		depend->pass2 = 0;
	}
	ip->depend = NULL;
	--ip->pmp->sideq_count;
	atomic_clear_int(&ip->flags, HAMMER2_INODE_SIDEQ);
}

/*
 * Linux: forget an inode that has no name left and that no sync has put on
 * the media, as a program's temporary file.  Its directory holds neither the
 * entry nor its removal once both are made in memory, so the rest of its
 * group owes the media nothing for it, and its chain goes with the last drop.
 * One whose data was written out has chains below it and is left to the sync,
 * which rips them apart in a transaction, as is one a sync has taken and one
 * whose own structure holds others' group.  Returns 0 where it is left.
 *
 * Inode must be locked.
 */
int
hammer2_inode_discard(hammer2_inode_t *ip)
{
	hammer2_chain_t *chain;
	int gone;

	if ((ip->flags & HAMMER2_INODE_CREATING) == 0 ||
	    ip->cluster.nchains != 1)
		return (0);
	chain = hammer2_inode_chain(ip, 0, HAMMER2_RESOLVE_NEVER);
	if (chain == NULL)
		return (0);
	gone = chain->parent == NULL && chain->core.chain_count == 0;
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
	if (gone) {
		hammer2_spin_ex(&ip->pmp->list_spin);
		hammer2_inode_settle_locked(ip);
		gone = (ip->flags & (HAMMER2_INODE_SIDEQ |
		    HAMMER2_INODE_SYNCQ | HAMMER2_INODE_SYNCQ_PASS2)) ==
		    HAMMER2_INODE_SIDEQ &&
		    (ip->depend != &ip->depend_static ||
		    ip->depend->count == 1);
		if (gone)
			hammer2_inode_unqueue_locked(ip);
		hammer2_spin_unex(&ip->pmp->list_spin);
	}
	if (gone)
		hammer2_inode_drop(ip);		/* the sideq's ref */

	return (gone);
}

/*
 * Lock an inode, with SYNCQ semantics.
 *
 * HAMMER2 offers shared and exclusive locks on inodes.  Pass a mask of
 * flags for options:
 *
 *	- pass HAMMER2_RESOLVE_SHARED if a shared lock is desired.
 *	  shared locks are not subject to SYNCQ semantics, exclusive locks
 *	  are.
 *
 *	- pass HAMMER2_RESOLVE_ALWAYS if you need the inode's meta-data.
 *	  Most front-end inode locks do.
 *
 * This function, along with lock4, has SYNCQ semantics.  If the inode being
 * locked is on the SYNCQ, that is it has been staged by the syncer, we must
 * block until the operation is complete (even if we can lock the inode).  In
 * order to reduce the stall time, we re-order the inode to the front of the
 * pmp->syncq prior to blocking.  This reordering VERY significantly improves
 * performance.
 */
void
hammer2_inode_lock(hammer2_inode_t *ip, int how)
{
	hammer2_pfs_t *pmp;
	/* XXX Linux: was __unused, which the kernel defines for its own use.
	 */
	int error __maybe_unused;

	hammer2_inode_ref(ip);
	pmp = ip->pmp;

	/* Inode structure mutex - Shared lock */
	if (how & HAMMER2_RESOLVE_SHARED) {
		hammer2_mtx_sh(&ip->lock);
		return;
	}

	/*
	 * Inode structure mutex - Exclusive lock
	 *
	 * An exclusive lock (if not recursive) must wait for inodes on
	 * SYNCQ to flush first, to ensure that meta-data dependencies such
	 * as the nlink count and related directory entries are not split
	 * across flushes.
	 *
	 * If the vnode is locked by the current thread it must be unlocked
	 * across the tsleep() to avoid a deadlock.
	 */
	hammer2_mtx_ex(&ip->lock);
	if (hammer2_mtx_refs(&ip->lock) > 1)
		return;
	/* XXX Linux: FreeBSD asserts SA_XLOCKED | SA_NOTRECURSED here.  A
	 * Linux rw_semaphore has no not-recursed predicate to ask for,
	 * because it cannot be recursed and lives; the NetBSD and OpenBSD
	 * ports both drop this line and keep only the exclusive assert at
	 * the end of the loop below, which is what this follows.
	 */
	while ((ip->flags & HAMMER2_INODE_SYNCQ) && pmp) {
		hammer2_spin_ex(&pmp->list_spin);
		if (ip->flags & HAMMER2_INODE_SYNCQ) {
			atomic_set_int(&ip->flags, HAMMER2_INODE_SYNCQ_WAKEUP);
			TAILQ_REMOVE(&pmp->syncq, ip, qentry);
			TAILQ_INSERT_HEAD(&pmp->syncq, ip, qentry);
			hammer2_spin_unex(&pmp->list_spin);
			/* XXX2 DragonFly doesn't use timeout here */
			/* XXX Linux: was &ip->flags, an address FreeBSD's
			 * msleep(9) takes as a wait channel.  The wait
			 * queue this port sleeps on lives in the inode;
			 * hammer2.h says why.
			 */
			error = hammer2_mtx_sleep(&ip->syncq_cv, &ip->lock,
			    "h2sync", hz / 100);
			debug_hprintf("inum %016llx wokeup error %d\n",
			    (long long)ip->meta.inum, error);
			continue;
		}
		hammer2_spin_unex(&pmp->list_spin);
		hammer2_mtx_assert_ex(&ip->lock);
		break;
	}
}

/*
 * Exclusively lock up to four inodes, in order, with SYNCQ semantics.
 * ip1 and ip2 must not be NULL.  ip3 and ip4 may be NULL, but if ip3 is
 * NULL then ip4 must also be NULL.
 *
 * This creates a dependency between up to four inodes.
 */
void
hammer2_inode_lock4(hammer2_inode_t *ip1, hammer2_inode_t *ip2,
    hammer2_inode_t *ip3, hammer2_inode_t *ip4)
{
	hammer2_inode_t *ips[4], *iptmp, *ipslp;
	hammer2_depend_t *depend;
	hammer2_pfs_t *pmp;
	size_t count, i;

	pmp = ip1->pmp; /* may be NULL */
	KKASSERT(pmp == ip2->pmp);

	ips[0] = ip1;
	ips[1] = ip2;
	if (ip3 == NULL) {
		count = 2;
	} else if (ip4 == NULL) {
		count = 3;
		ips[2] = ip3;
		KKASSERT(pmp == ip3->pmp);
	} else {
		count = 4;
		ips[2] = ip3;
		ips[3] = ip4;
		KKASSERT(pmp == ip3->pmp);
		KKASSERT(pmp == ip4->pmp);
	}

	for (i = 0; i < count; ++i)
		hammer2_inode_ref(ips[i]);
restart:
	/* Lock the inodes in order. */
	for (i = 0; i < count; ++i)
		hammer2_mtx_ex_nested(&ips[i]->lock, i); /* XXX Linux: level */

	/*
	 * Associate dependencies, record the first inode found on SYNCQ
	 * (operation is allowed to proceed for inodes on PASS2) for our
	 * sleep operation, this inode is theoretically the last one sync'd
	 * in the sequence.
	 *
	 * All inodes found on SYNCQ are moved to the head of the syncq
	 * to reduce stalls.
	 */
	hammer2_spin_ex(&pmp->list_spin);
	depend = NULL;
	ipslp = NULL;
	for (i = 0; i < count; ++i) {
		iptmp = ips[i];
		depend = hammer2_inode_setdepend_locked(iptmp, depend);
		if (iptmp->flags & HAMMER2_INODE_SYNCQ) {
			TAILQ_REMOVE(&pmp->syncq, iptmp, qentry);
			TAILQ_INSERT_HEAD(&pmp->syncq, iptmp, qentry);
			if (ipslp == NULL) {
				ipslp = iptmp;
				/* XXX Linux: the syncer's wake, as below */
				atomic_set_int(&iptmp->flags,
				    HAMMER2_INODE_SYNCQ_WAKEUP);
			}
		}
	}
	hammer2_spin_unex(&pmp->list_spin);

	/*
	 * Block and retry if any of the inodes are on SYNCQ.  It is
	 * important that we allow the operation to proceed in the
	 * PASS2 case, to avoid deadlocking against the vnode.
	 */
	if (ipslp) {
		/*
		 * XXX Linux: on the queue before the locks go, so that the
		 * syncer's wake ends the wait.  Upstream sleeps two ticks on
		 * &ipslp->flags whatever happens.
		 */
		DEFINE_WAIT(wait);

		prepare_to_wait(&ipslp->syncq_cv, &wait, TASK_IDLE);
		for (i = 0; i < count; ++i)
			hammer2_mtx_unlock(&ips[i]->lock);
		schedule_timeout(2);
		finish_wait(&ipslp->syncq_cv, &wait);
		goto restart;
	}
}

/*
 * Release an inode lock.  If another thread is blocked on SYNCQ_WAKEUP
 * we wake them up.
 */
void
hammer2_inode_unlock(hammer2_inode_t *ip)
{
	/*
	 * XXX Linux: without list_spin, as DragonFly.  The flag is set by a
	 * holder of the exclusive lock, or under a wait of two ticks.
	 */
	if (ip->flags & HAMMER2_INODE_SYNCQ_WAKEUP) {
		atomic_clear_int(&ip->flags, HAMMER2_INODE_SYNCQ_WAKEUP);
		hammer2_mtx_unlock(&ip->lock);
		hammer2_mtx_wakeup(&ip->syncq_cv);	/* XXX Linux: was &ip->flags */
	} else {
		hammer2_mtx_unlock(&ip->lock);
	}
	hammer2_inode_drop(ip);
}

/*
 * If either ip1 or ip2 have been tapped by the syncer, make sure that both
 * are.  This ensure that dependencies (e.g. dirent-v-inode) are synced
 * together.  For dirent-v-inode depends, pass the dirent as ip1.
 *
 * If neither ip1 or ip2 have been tapped by the syncer, merge them into a
 * single dependency.  Dependencies are entered into pmp->depq.  This
 * effectively flags the inodes SIDEQ.
 *
 * Both ip1 and ip2 must be locked by the caller.  This also ensures
 * that we can't race the end of the syncer's queue run.
 */
void
hammer2_inode_depend(hammer2_inode_t *ip1, hammer2_inode_t *ip2)
{
	hammer2_pfs_t *pmp;
	hammer2_depend_t *depend;

	pmp = ip1->pmp;
	hammer2_spin_ex(&pmp->list_spin);
	depend = hammer2_inode_setdepend_locked(ip1, NULL);
	depend = hammer2_inode_setdepend_locked(ip2, depend);
	hammer2_spin_unex(&pmp->list_spin);
}

/*
 * Select a chain out of an inode's cluster and lock it.
 * The inode does not have to be locked.
 */
hammer2_chain_t *
hammer2_inode_chain(hammer2_inode_t *ip, int clindex, int how)
{
	hammer2_chain_t *chain;
	hammer2_cluster_t *cluster;

	hammer2_spin_sh(&ip->cluster_spin);
	cluster = &ip->cluster;
	if (clindex >= cluster->nchains)
		chain = NULL;
	else
		chain = cluster->array[clindex].chain;
	if (chain) {
		hammer2_chain_ref(chain);
		hammer2_spin_unsh(&ip->cluster_spin);
		hammer2_chain_lock(chain, how);
	} else {
		hammer2_spin_unsh(&ip->cluster_spin);
	}

	return (chain);
}

/*
 * XXX Linux: hammer2_inode_chain() for a search of one key range, which begins
 * at the block nearest above (hint) that covers the range, where one does, and
 * at the inode's chain otherwise.  (hint) is NULL or a chain the caller has a
 * reference to, which is dropped here; it may be of any tree.
 */
hammer2_chain_t *
hammer2_inode_chain_near(hammer2_inode_t *ip, int clindex, int how,
    hammer2_chain_t *hint, hammer2_key_t key_beg, hammer2_key_t key_end)
{
	hammer2_chain_t *chain = NULL, *top = NULL;

	if (hint) {
		hammer2_spin_sh(&ip->cluster_spin);
		if (clindex < ip->cluster.nchains)
			top = ip->cluster.array[clindex].chain;
		hammer2_spin_unsh(&ip->cluster_spin);
		if (top)
			chain = hammer2_chain_cover(hint, top, key_beg, key_end);
		hammer2_chain_drop(hint);
	}
	if (chain) {
#if defined(HAMMER2_LOCKDEBUG)
		if (ip == ip->pmp->iroot)
			hammer2_debug_hold(xchg(&hammer2_near_hold_ms, 0),
			    "near");
#endif
		hammer2_chain_lock(chain, how);
		if ((chain->flags & HAMMER2_CHAIN_DELETED) == 0)
			return (chain);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}

	return (hammer2_inode_chain(ip, clindex, how));
}

/*
 * XXX Linux: calls that found an inode with no chain at the cluster index
 * asked for.  Cumulative and never reset; see the note in the function.
 */
static unsigned int hammer2_chain_and_parent_null;

hammer2_chain_t *
hammer2_inode_chain_and_parent(hammer2_inode_t *ip, int clindex,
    hammer2_chain_t **parentp, int how)
{
	hammer2_chain_t *chain, *parent;

	for (;;) {
		hammer2_spin_sh(&ip->cluster_spin);
		if (clindex >= ip->cluster.nchains)
			chain = NULL;
		else
			chain = ip->cluster.array[clindex].chain;
		if (chain) {
			hammer2_chain_ref(chain);
			hammer2_spin_unsh(&ip->cluster_spin);
			hammer2_chain_lock(chain, how);
		} else {
			hammer2_spin_unsh(&ip->cluster_spin);
			/*
			 * XXX Linux: an element with no chain is an ordinary
			 * outcome on this port's sync path, and the carried
			 * code immediately dereferences it.  The next line is
			 * `parent = chain->parent`, and a NULL chain there
			 * reads the field at offset 0x370, which is what the
			 * KASAN guest reported on 2026-10-12 as a null-ptr
			 * deref at hammer2_inode_chain_and_parent+0xfe.  An
			 * offset inside this function is this function's, so
			 * that fault is this line, not the bref read in the
			 * caller, which is a different frame.  Upstream carries
			 * the identical unguarded line, so the deref is
			 * DragonFly's; what this port adds is a path that can
			 * reach an empty element, where upstream panics at the
			 * insert instead.
			 *
			 * The contract is "the chain, or NULL if the inode has
			 * no element at clindex".  Return the NULL and let the
			 * caller test it, rather than faulting here.
			 *
			 * Counted rather than printed per call: this fires for
			 * EVERY inode on EVERY sync pass while an element is
			 * empty, which the same run measured at 60,672 calls,
			 * and 60,672 printk calls to a serial console are
			 * themselves a fault.  That run logged two soft lockups
			 * on the CPU whose hardirq time crossed 50%, matching
			 * the rate these calls peaked at.  A static counter is
			 * enough because the reading is cumulative and the log
			 * is read whole; nothing resets it, so read it as a
			 * monotonic total across mounts.
			 *
			 * ponytail: one static, no per-inode state.  Add a
			 * per-clindex breakdown if a reading needs to separate
			 * two columns, which no reading has yet.
			 */
			if ((++hammer2_chain_and_parent_null & 0x3ff) == 1) {
				hprintf("chain_and_parent: ip %p clindex %d "
				    "nchains %d chain NULL, %u so far\n",
				    ip, clindex, ip->cluster.nchains,
				    hammer2_chain_and_parent_null);
			}
			*parentp = NULL;
			return (NULL);
		}

		/* Get parent, lock order must be (parent, chain). */
		parent = chain->parent;
		if (parent) {
			hammer2_chain_ref(parent);
			hammer2_chain_unlock(chain);
			hammer2_chain_lock(parent, how);
			hammer2_chain_lock(chain, how);
		}
		if (ip->cluster.array[clindex].chain == chain &&
		    chain->parent == parent)
			break;

		/* Retry. */
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		if (parent) {
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
		}
	}
	*parentp = parent;

	return (chain);
}

/*
 * Temporarily release a lock held shared or exclusive.  Caller must
 * hold the lock shared or exclusive on call and lock will be released
 * on return.
 *
 * Restore a lock that was temporarily released.
 */
static int
hammer2_inode_lock_temp_release(hammer2_inode_t *ip)
{
	return (hammer2_mtx_temp_release(&ip->lock));
}

static void
hammer2_inode_lock_temp_restore(hammer2_inode_t *ip, int ostate)
{
	hammer2_mtx_temp_restore(&ip->lock, ostate);
}

static __inline hammer2_inum_hash_t *
inumhash(hammer2_pfs_t *pmp, hammer2_tid_t inum)
{
	u32 hv;

	/* XXX Linux: a PFS's numbers run on from one bucket to the next */
	hv = (u32)inum + hash_ptr(pmp, 32);
	return (&hammer2_inumhash[hv & HAMMER2_INUMHASH_MASK]);
}

/*
 * Lookup an inode by inode number.
 */
hammer2_inode_t *
hammer2_inode_lookup(hammer2_pfs_t *pmp, hammer2_tid_t inum)
{
	hammer2_inum_hash_t *hash;
	hammer2_inode_t *ip;

	KKASSERT(pmp);
	if (pmp->spmp_hmp) {
		ip = NULL;
	} else {
		hash = inumhash(pmp, inum);
		hammer2_spin_sh(&hash->spin);
		for (ip = hash->base; ip; ip = ip->next) {
			if (ip->meta.inum == inum && ip->pmp == pmp) {
				hammer2_inode_ref(ip);
				break;
			}
		}
		hammer2_spin_unsh(&hash->spin);
	}

	return (ip);
}

#if defined(HAMMER2_LOCKDEBUG) && defined(CONFIG_LOCKDEP)
/*
 * Linux: the falsifier of the order (hammer2.h).  A modify at a nonzero
 * mtid of an inode chain of a user PFS, whose inode is in the hash, must
 * be made by a task holding that inode's xop_sem, for write or, as a block
 * write that runs one element does, for read (the other holder of the read
 * side, a guarded rerun, modifies nothing); order_check
 * counts the ones that were not, and the first warns.  The PFS root's
 * chain is keyed by its name in the super-root and is not looked up,
 * since hammer2_inode_chain_ins() and _des() change it under the
 * inserted inode's order alone.  A chain with no parent is a new inode's,
 * detached until the next sync inserts it, and its blocks are read through
 * the inode all that time, so it is checked like any other while the inode
 * has a VFS inode.  With none the modify is the create's own, under the
 * directory's order (hammer2_xop_inode_create_det()), or follows the
 * eviction of an inode no sync has inserted, and neither is counted; ip->vp
 * is read once with no lock, so that verdict is one instant's.  The PFS's
 * synchronization threads are not counted: they modify the element their
 * pass copies into directly, outside any XOP (hammer2_synchro.c), which is
 * a slave or a master the quorum already outvotes, and a pass writes
 * nothing where the masters disagree.  A pass also flushes its own element
 * with FLUSH_ALL, which raises and collapses that element's dirty inode
 * chains outside any order, master or not, so a lookup can meet an inode at
 * two tids between two elements' passes; that is not counted here either.
 * The hash is walked under its spin with no reference taken, so the check
 * drops nothing in the middle of a modify.  With
 * lockdep off after a report, lockdep_is_held_type() answers that the
 * lock is held, and the count stops.  While an ordered XOP runs with the
 * order withdrawn (xop_order_off, counted in hammer2_xop_withdrawn from
 * its start to the end of its loop), a modify counts in order_check_off
 * and does not warn: that count is the check's own control, and one
 * reading 0 after an order-off window means the check could not see a
 * missing order.  A genuine miss beside such an XOP counts there too.
 * Not seen here: a flush's raise of a parent's modify_tid to its child's,
 * which is an assignment rather than a modify (the ordered flush covers
 * it with the collapse it does see), and any chain but an inode's.
 */
static unsigned int hammer2_order_check;
module_param_named(order_check, hammer2_order_check, uint, 0444);
static unsigned int hammer2_order_check_off;
module_param_named(order_check_off, hammer2_order_check_off, uint, 0444);

void
hammer2_inode_order_check(hammer2_chain_t *chain, hammer2_tid_t mtid)
{
	hammer2_pfs_t *pmp = chain->pmp;
	hammer2_inum_hash_t *hash;
	hammer2_inode_t *ip;
	hammer2_key_t inum;
	int held = 1;
	int i;

	if (mtid == 0 || chain->bref.type != HAMMER2_BREF_TYPE_INODE ||
	    pmp == NULL || pmp->spmp_hmp != NULL ||
	    (chain->bref.flags & HAMMER2_BREF_FLAG_PFSROOT))
		return;
	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i)
		if (pmp->sync_thrs[i].td == current)
			return;
	/* An inode embedded in a directory on old media is keyed by name. */
	inum = chain->data ? chain->data->ipdata.meta.inum : chain->bref.key;
	hash = inumhash(pmp, inum);
	hammer2_spin_sh(&hash->spin);
	for (ip = hash->base; ip; ip = ip->next) {
		if (ip->meta.inum == inum && ip->pmp == pmp) {
			if (chain->parent == NULL && READ_ONCE(ip->vp) == NULL)
				break;
			held = lockdep_is_held(&ip->xop_sem);
			break;
		}
	}
	hammer2_spin_unsh(&hash->spin);
	if (held)
		return;
	if (READ_ONCE(hammer2_xop_withdrawn) != 0) {
		__atomic_fetch_add(&hammer2_order_check_off, 1, __ATOMIC_RELAXED);
		return;
	}
	__atomic_fetch_add(&hammer2_order_check, 1, __ATOMIC_RELAXED);
	WARN_ONCE(1, "hammer2: inode %016llx modified at %016llx without its order\n",
	    (unsigned long long)inum, (unsigned long long)mtid);
}
#endif

/*
 * Adding a ref to an inode is only legal if the inode already has at least
 * one ref.
 * Can be called with spinlock held.
 */
void
hammer2_inode_ref(hammer2_inode_t *ip)
{
	atomic_add_int(&ip->refs, 1);
}

/*
 * Drop an inode reference, freeing the inode when the last reference goes
 * away.
 */
void
hammer2_inode_drop(hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp;
	hammer2_inum_hash_t *hash;
	hammer2_inode_t **xipp;
	unsigned int refs;

	while (ip) {
		refs = ip->refs;
		cpu_ccfence();
		if (refs == 1) {
			/*
			 * Transition to zero, must interlock with
			 * the inode inumber lookup tree (if applicable).
			 * It should not be possible for anyone to race
			 * the transition to 0.
			 */
			pmp = ip->pmp;
			KKASSERT(pmp);
			hash = inumhash(pmp, ip->meta.inum);

			hammer2_spin_ex(&hash->spin);
			if (atomic_cmpset_int(&ip->refs, 1, 0)) {
				KKASSERT(hammer2_mtx_refs(&ip->lock) == 0);
				if (ip->flags & HAMMER2_INODE_ONHASH) {
					xipp = &hash->base;
					while (*xipp != ip)
						xipp = &(*xipp)->next;
					hammer2_inum_hash_remove(xipp);
				}
				hammer2_spin_unex(&hash->spin);
				ip->pmp = NULL;

				/*
				 * Cleaning out ip->cluster isn't entirely
				 * trivial.
				 */
				hammer2_inode_repoint(ip, NULL);
				hammer2_lkc_destroy(&ip->syncq_cv); /* XXX Linux */
				hammer2_mtx_destroy(&ip->lock);
				hammer2_mtx_destroy(&ip->truncate_lock);
				hammer2_spin_destroy(&ip->cluster_spin);

				uma_zfree(hammer2_zone_inode, ip);
				this_cpu_add(hammer2_count_inode_allocated,
				    -1);
				ip = NULL; /* Will terminate loop. */
			} else {
				hammer2_spin_unex(&hash->spin);
			}
		} else {
			/* Non zero transition. */
			if (atomic_cmpset_int(&ip->refs, refs, refs - 1))
				break;
		}
	}
}

/*
 * XXX Linux: hammer2_igetv()'s replacement.
 *
 * Every line of FreeBSD's body is vnode lifecycle: vfs_hash_get(),
 * getnewvnode(), insmntque(), vfs_hash_insert(), hammer2_vinit(), and a
 * vnode lock taken with LK_NOWITNESS.  Linux has no member of that family
 * with the same shape.  iget5_locked() does the hash lookup, the
 * allocation and the insert in one call and hands back an inode either
 * already live or in I_NEW, so the temp-release dance FreeBSD needs
 * around its two racing hash operations has nothing to race against and
 * is gone rather than translated.  This is the file upstream keeps
 * hammer2_igetv() in, so the replacement stays here.
 *
 * The carried hammer2.h had already decided the two halves this port
 * cannot choose freely: the function takes a struct inode ** and
 * hammer2_inode holds a struct inode *vp rather than embedding one.  A
 * pointer rather than an embedded inode means the association is ip->vp
 * plus inode->i_private, not container_of() from an alloc_inode().
 *
 * THE CONTRACT IS NOT FreeBSD's.  hammer2_igetv() there returns a LOCKED
 * vnode with a reference.  This returns an inode with a reference and no
 * HAMMER2 lock held on it, already out of I_NEW.  The declaration in
 * hammer2.h says so, because that is where a caller looks.
 */

/*
 * XXX Linux: identity is the hammer2_inode pointer, not the inum.
 *
 * That is exact rather than a shortcut, and what makes it exact is
 * hammer2_inode_get(): every hammer2_inode_t is interned in
 * hammer2_inumhash, so one pointer exists per (pmp, inum) and comparing
 * pointers compares both at once.  Comparing the inum here would
 * re-implement that hash's job beside it and could disagree with it.
 *
 * iget5_locked() takes a u64 hashval as of Linux v7.2, so the 64-bit inum
 * is not truncated on the way in.  i_ino is an unsigned long and does
 * truncate on a 32-bit host, which is a getattr question and not this
 * one.  Masked with HAMMER2_DIRHASH_USERMSK, as FreeBSD masks it.
 *
 * Both callbacks run under inode_hash_lock and must not sleep.  Neither
 * does: one comparison, and three stores plus an atomic increment.
 */
static int
hammer2_iget_test(struct inode *inode, void *data)
{
	return (VTOI(inode) == (hammer2_inode_t *)data);
}

static int
hammer2_iget_set(struct inode *inode, void *data)
{
	hammer2_inode_t *ip = data;

	inode->i_ino = ip->meta.inum & HAMMER2_DIRHASH_USERMSK;
	inode->i_private = ip;
	ip->vp = inode;
	hammer2_inode_ref(ip);	/* the inode's reference on ip */

	return (0);
}

/*
 * XXX Linux: the BSD ports convert HAMMER2_OBJTYPE_* to enum vtype in
 * hammer2_vinit() and store it in v_type.  Linux has no v_type: the type
 * lives in the S_IFMT bits of i_mode, so the conversion lands here, at
 * the one place an inode is constructed.  hammer2_get_vtype() stays the
 * carried half and this is the Linux half, kept apart so the carried
 * function reads unchanged.
 */
static umode_t
hammer2_vtype_to_ifmt(int vtype)	/* Linux */
{
	switch (vtype) {
	case VDIR:
		return (S_IFDIR);
	case VREG:
		return (S_IFREG);
	case VFIFO:
		return (S_IFIFO);
	case VSOCK:
		return (S_IFSOCK);
	case VCHR:
		return (S_IFCHR);
	case VBLK:
		return (S_IFBLK);
	case VLNK:
		return (S_IFLNK);
	default:
		return (0);
	}
}

/*
 * Linux: the inode's attributes from ip->meta, under the inode lock, when it
 * is made and when hammer2_inode_revalidate() has read it again.
 */
static void
hammer2_vinode_attr(struct inode *inode, hammer2_inode_t *ip)
{
	struct timespec64 ts;

	/*
	 * XXX Linux: the rest of what hammer2_vinit() has no equivalent
	 * for.  The BSD ports answer a stat out of the hammer2_inode_t
	 * through VOP_GETATTR; Linux answers it out of the struct inode,
	 * so every field a stat reports is copied here and nothing calls
	 * back into the filesystem for it.
	 *
	 * i_size is set with i_size_write() rather than by assignment
	 * because a 64-bit size is not written atomically on a 32-bit
	 * kernel, and this module builds on one.  An inode still I_NEW has
	 * no reader; one read again has (hammer2_inode_revalidate()).
	 */
	i_uid_write(inode, hammer2_inode_to_uid(ip));	/* Linux */
	i_gid_write(inode, hammer2_inode_to_gid(ip));	/* Linux */
	i_size_write(inode, ip->meta.size);		/* Linux */
	/*
	 * A clamp, not a translation.  set_nlink(0) tells the VFS the
	 * inode is unlinked and pending eviction, which is a different
	 * statement from the one the media makes: HAMMER2 counts links
	 * for directories and the field is documented in hammer2_disk.h
	 * as typically only meaningful for them.  Reading a zero through
	 * unchanged would have the VFS discard a live file.  The port's
	 * rule for the OS half is a warning plus recovery plus a
	 * survivable operation, so it warns once and reports one link.
	 */
	if (ip->meta.nlinks == 0) {	/* Linux */
		WARN_ONCE(1, "hammer2: inum %016llx has zero links\n",
		    (long long)ip->meta.inum);
		set_nlink(inode, 1);
	} else {
		set_nlink(inode, ip->meta.nlinks);
	}

	/*
	 * i_blocks is what generic_fillattr() copies into stat->blocks,
	 * and nothing else fills it, so an unset one reports every file
	 * as occupying nothing to stat and du.  The value is upstream's
	 * va_bytes from hammer2_getattr(), in the 512-byte units Linux
	 * counts in rather than the bytes BSD does.
	 */
	if (S_ISDIR(inode->i_mode))	/* Linux */
		inode->i_blocks = HAMMER2_INODE_BYTES >> 9;
	else
		inode->i_blocks = hammer2_inode_data_count(ip) >> 9;

	/*
	 * Through the accessors, not the members.  i_atime, i_mtime and
	 * i_ctime became __i_atime and friends behind these, and the
	 * accessors are what both ends of the supported range provide:
	 * all three are declared in <linux/fs.h> at v6.15 and at v7.2,
	 * read at the tags rather than recalled.
	 */
	hammer2_time_to_timespec(ip->meta.ctime, &ts);	/* Linux */
	inode_set_ctime_to_ts(inode, ts);
	hammer2_time_to_timespec(ip->meta.mtime, &ts);
	inode_set_mtime_to_ts(inode, ts);
	/*
	 * Linux, and the same gate the three BSD ports carry.  HAMMER2 does
	 * not maintain atime: DragonFly reports the mtime in its place and
	 * has its set path under an `if 0`, marked atime not supported, and
	 * the FreeBSD, NetBSD and OpenBSD ports default to the same
	 * substitution, reporting the stored atime only when HAMMER2_ATIME
	 * is defined.  The knob was defined by this port's Makefile and
	 * read by no source file, so it turned nothing on and the stored
	 * atime was reported unconditionally, which is a divergence from
	 * the origin tree rather than the port's own choice.  The set path
	 * above stays ungated, as in the three ports: a `utimes(2)` is
	 * stored either way, and only the reading of it is gated.
	 */
#ifdef HAMMER2_ATIME
	hammer2_time_to_timespec(ip->meta.atime, &ts);
#else
	hammer2_time_to_timespec(ip->meta.mtime, &ts);
#endif
	inode_set_atime_to_ts(inode, ts);
}

int
hammer2_igetv(hammer2_inode_t *ip, int flags __maybe_unused,
    struct inode **vpp)
{
	struct super_block *sb;
	struct inode *inode, *fresh;
	umode_t ifmt;
	int vtype, ostate;
	bool none;

	KKASSERT(ip);
	KKASSERT(ip->pmp);
	KKASSERT(ip->pmp->mp);
	sb = ip->pmp->mp;

	hammer2_mtx_assert_locked(&ip->lock);
	hammer2_assert_inode_meta(ip);

	*vpp = NULL;
	/*
	 * Linux: the inode lock is released around the hash lookup, as
	 * the FreeBSD port releases it around vfs_hash_get().  The lookup
	 * waits for an inode of the same number that is being evicted,
	 * and hammer2_evict_inode() takes this lock to disconnect it, so
	 * a lookup holding the lock and kswapd evicting waited on each
	 * other for good.  hammer2_iget_set() stores ip->vp with the lock
	 * released, which is safe because the evicting inode cleared it
	 * under the lock before the hash let a new one be inserted.
	 *
	 * With no ip->vp there is no inode to find, so the search that
	 * iget5_locked() makes ahead of allocating one is passed over.  The
	 * insert looks again, for one made or on its way out meanwhile.
	 */
	none = ip->vp == NULL;
	ostate = hammer2_inode_lock_temp_release(ip);
	fresh = none ? new_inode(sb) : NULL;
	if (fresh)
		inode = inode_insert5(fresh,
		    ip->meta.inum & HAMMER2_DIRHASH_USERMSK,
		    hammer2_iget_test, hammer2_iget_set, ip);
	else
		inode = iget5_locked(sb,
		    ip->meta.inum & HAMMER2_DIRHASH_USERMSK,
		    hammer2_iget_test, hammer2_iget_set, ip);
	hammer2_inode_lock_temp_restore(ip, ostate);
	if (fresh && inode != fresh)
		iput(fresh);
	if (inode == NULL)
		return (ENOMEM);	/* Linux: positive, the VFS negates */

	/*
	 * Already constructed by an earlier caller.  iget5_locked() took the
	 * reference and there is nothing to fill in.
	 *
	 * XXX Linux: i_state became a struct in 6.19 and is read through
	 * inode_state_read_once(), which is the idiom fs/ext4/inode.c and
	 * fs/isofs/inode.c use at the kernel of record.  hammer2_os.h
	 * defines it for the releases below that, where i_state is a
	 * scalar.  inode_state_read() is the other
	 * accessor and is wrong here: it asserts i_lock, which is not held
	 * on return from iget5_locked().
	 */
	if ((inode_state_read_once(inode) & I_NEW) == 0) {
		*vpp = inode;
		return (0);
	}

	/*
	 * XXX Linux: hammer2_vinit()'s body, which the BSD ports run after
	 * the hash insert.  Only an unallocated inode may have no type.
	 *
	 * Every exit from here on is iget_failed() and not iput().
	 * fs/bad_inode.c at v7.2 defines it as make_bad_inode() plus
	 * unlock_new_inode() plus iput(), and it is the unlock_new_inode()
	 * that matters: an I_NEW inode released without it leaves every
	 * waiter in __wait_on_freeing_inode(), which is a mount that hangs
	 * rather than one that fails, and a hang writes no report.
	 */
	vtype = hammer2_get_vtype(ip->meta.type);
	ifmt = hammer2_vtype_to_ifmt(vtype);
	if (ip->meta.mode != 0 && ifmt == 0) {
		hprintf("inum %016llx has mode %o and no type\n",
		    (long long)ip->meta.inum, ip->meta.mode);
		iget_failed(inode);
		return (EINVAL);
	}

	inode->i_mode = ifmt | (ip->meta.mode & 07777);

	hammer2_vinode_attr(inode, ip);	/* Linux */
	/* Linux: there are none here, and a walk through a directory asks. */
	cache_no_acl(inode);

	/*
	 * XXX Linux: the operations tables, which have no BSD counterpart
	 * at this point in the code: a BSD vnode is given its vop vector
	 * by getnewvnode() at allocation, from the mount, and the type
	 * decides nothing.  Here the type decides the table.
	 *
	 * A directory is listable, a regular file is readable, and a
	 * symlink reads its target through the file mapping.  A device
	 * node falls to the file table, which is wrong and not reachable:
	 * nothing has made one on this media.
	 */
	/*
	 * Linux: a folio of this mapping is a whole logical block when the
	 * page cache can make one, an order-4 allocation, which the
	 * allocator calls costly and gives up on after one round of reclaim
	 * unless told to keep trying: 730951 small files filled memory with
	 * cache fragmented below 64 KiB and the next write got ENOMEM with
	 * three gigabytes free.  __GFP_RETRY_MAYFAIL is the kernel's name
	 * for that instruction, and it still fails rather than invoking the
	 * OOM killer, which is what a write path wants.  Since the mapping's
	 * minimum order became a page the block grab is one the page cache
	 * makes with __GFP_NORETRY of its own and steps down from, so the
	 * flag now governs the page grab at the bottom of that descent, the
	 * one whose failure is a refused write.  __GFP_FS stays: the grabs on this
	 * mapping happen with no HAMMER2 lock held, and the ones that do
	 * are in the NOFS scope the locks enter.  xfs clears the bit here
	 * because its reclaim recurses into it; a run with it cleared
	 * reclaimed at seven percent efficiency, scanning dirty pages it
	 * could not write, and failed the same allocation.
	 */
	mapping_set_gfp_mask(inode->i_mapping,
	    mapping_gfp_mask(inode->i_mapping) | __GFP_RETRY_MAYFAIL);	/* Linux */
	if (S_ISDIR(inode->i_mode)) {
		inode->i_op = &hammer2_dir_iops;	/* Linux */
		inode->i_fop = &hammer2_dir_fops;	/* Linux */
	} else if (S_ISLNK(inode->i_mode)) {
		inode->i_op = &hammer2_symlink_iops;	/* Linux */
		inode->i_mapping->a_ops = &hammer2_file_aops;	/* Linux */
		/*
		 * Linux: inode_nohighmem() is what a symlink's mapping gets
		 * on every filesystem, and it replaces the mask with GFP_USER,
		 * which drops __GFP_MOVABLE and the retry bit set above, so
		 * every symlink target sat in an unmovable 64 KiB folio.
		 * Clear the one bit the helper exists to clear.
		 */
		mapping_set_gfp_mask(inode->i_mapping,
		    mapping_gfp_mask(inode->i_mapping) & ~__GFP_HIGHMEM);
		hammer2_mapping_set_block_folios(inode->i_mapping,
		    HAMMER2_PBUFRADIX);	/* Linux */
	} else if (!S_ISREG(inode->i_mode)) {
		/*
		 * Linux: a device node, fifo or socket.  DragonFly gives a
		 * device node the spec vnode ops and its device through
		 * addaliasu(), a fifo the fifo ops and a socket its type
		 * alone; init_special_inode() is the same thing here.  Opened as a regular file instead,
		 * a device node read as an empty file and refused a write
		 * on a read-only mount, and stat showed every one as 0:0.
		 */
		inode->i_op = &hammer2_special_iops;	/* Linux */
		init_special_inode(inode, inode->i_mode,
		    MKDEV(ip->meta.rmajor, ip->meta.rminor));	/* Linux */
	} else {
		inode->i_op = &hammer2_file_iops;	/* Linux */
		inode->i_fop = &hammer2_file_fops;	/* Linux */
		inode->i_mapping->a_ops = &hammer2_file_aops;	/* Linux */
		hammer2_mapping_set_block_folios(inode->i_mapping,
		    clamp_t(unsigned int, READ_ONCE(hammer2_folio_radix),
		    HAMMER2_PBUFRADIX, HAMMER2_FOLIORADIX_MAX));	/* Linux */
		/*
		 * Linux: the write XOP hashes the folio itself, so a
		 * writer must not change it between the check code and
		 * the copy to the device buffer.  With this set a write
		 * and a write fault wait for the writeback to end, a
		 * write into a big folio for its own blocks alone, as
		 * btrfs asks of an inode that carries a data checksum.
		 */
		mapping_set_stable_writes(inode->i_mapping);	/* Linux */
	}

	/*
	 * hammer2_evict_inode() in hammer2_vfsops.c performs the other
	 * half of hammer2_iget_set(), calling hammer2_inode_drop() and
	 * clearing ip->vp when the VFS evicts the inode.
	 */
	unlock_new_inode(inode);
	*vpp = inode;

	return (0);
}

/*
 * Linux: the inode number of this one is another file's, or no file's: out of
 * the number hash, so the next hammer2_inode_get() makes the file that has it
 * now, and every call on what still holds this one answers ESTALE.  A lease
 * member that lost its last writes with its term finds its lost inodes'
 * numbers given to other files by the holder after it.
 */
static void
hammer2_inode_forget(hammer2_inode_t *ip)
{
	hammer2_inum_hash_t *hash = inumhash(ip->pmp, ip->meta.inum);
	hammer2_inode_t **xipp;

	atomic_set_int(&ip->flags, HAMMER2_INODE_STALE);
	hammer2_spin_ex(&hash->spin);
	if (ip->flags & HAMMER2_INODE_ONHASH) {
		for (xipp = &hash->base; *xipp != ip; xipp = &(*xipp)->next)
			;
		hammer2_inum_hash_remove(xipp);
	}
	hammer2_spin_unex(&hash->spin);
}

/*
 * Linux: by number off the PFS root, the XOP left for the caller to retire
 * after hammer2_inode_get().  A change beside the call runs it once more
 * under the target's order (hammer2.h).  Returns a positive errno.
 */
int
hammer2_inode_xop_lookup(hammer2_pfs_t *pmp, hammer2_tid_t inum,
    hammer2_xop_lookup_t **xopp)
{
	hammer2_xop_lookup_t *xop;
	hammer2_inode_t *tip = NULL;
	bool guarded = false;
	int error;

again:
	xop = hammer2_xop_alloc(pmp->iroot, 0);
	xop->lhc = inum;
	hammer2_xop_start(&xop->head, &hammer2_lookup_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	if (error == HAMMER2_ERROR_EDEADLK && !guarded) {
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		tip = hammer2_xop_rerun_begin(pmp, inum);
		guarded = true;
		goto again;
	}
	hammer2_xop_rerun_end(tip);	/* before the target is locked */
	*xopp = xop;

	return (hammer2_error_to_errno(error));
}

/* Linux: changes of this host's own, in memory or on their way to media. */
static bool
hammer2_inode_changed(hammer2_inode_t *ip, struct inode *inode)
{
	return ((READ_ONCE(ip->flags) & (HAMMER2_INODE_MODIFIED |
	    HAMMER2_INODE_RESIZED | HAMMER2_INODE_DIRTYDATA |
	    HAMMER2_INODE_CREATING | HAMMER2_INODE_ISUNLINKED)) ||
	    mapping_tagged(inode->i_mapping, PAGECACHE_TAG_DIRTY) ||
	    mapping_tagged(inode->i_mapping, PAGECACHE_TAG_WRITEBACK));
}

/*
 * Linux: an inode in memory read again when another host may have changed the
 * file since.  A mount that reads through a peer, or that takes over a tree a
 * peer wrote, has dentries, attributes and pages nothing on this host
 * invalidates: a member that had been the holder appended at the end a file
 * had before the next holder grew it, over that holder's acknowledged bytes.
 *
 * pmp->cache_gen moves at each pass that verified this host's element against
 * a peer's and at a promotion, so an unclustered PFS's never moves and the
 * calls below cost it one compare.  An inode whose own is older asks the
 * element its frontend reads, by number, and keeps its pages when the inode's
 * modify_tid, which a flush raises to its newest block's, is the one they
 * were read at.  The generation is read before the element, so what is then
 * in memory is no older than the last verified pass: once an fsync on the
 * holder has returned, a member counted for it reads the file as it was
 * synced or newer.  A peer that does not answer fails the call.
 *
 * With force, at a promotion, the pages go whatever the modify_tid, since
 * they may hold writes the last holder never had acknowledged, and so do those
 * read or written before this host's own term ended (pmp->cache_own): a lost
 * write leaves the modify_tid the pages were read at.  Without force an inode
 * of a read-write PFS with changes of its own is left as it is, and asked
 * about again by the next call.
 *
 * A page a process has mapped is not looked at by a load from it, and a fault
 * cannot ask, the locks it holds being ones no request may wait under: it goes
 * when a call that reaches here finds the file changed, and the element's
 * thread makes that call for every mapped file after each pass
 * (hammer2_mapped_refresh()).
 *
 * No HAMMER2 or folio lock is held by the caller.  Returns a positive errno.
 */
int
hammer2_inode_revalidate(struct inode *inode, int force)
{
	/* a read-write PFS's own changes are not another host's to replace */
	const bool own = !VTOI(inode)->pmp->rdonly && !force;
	bool left = false;
	hammer2_inode_t *nip, *ip = VTOI(inode);
	hammer2_pfs_t *pmp = ip->pmp;
	const hammer2_inode_meta_t *meta;
	hammer2_xop_lookup_t *lxop;
	hammer2_xop_ipcluster_t *ixop;
	hammer2_xop_head_t *xop;
	hammer2_tid_t tid = 0;
	unsigned int gen;
	int error, pages;

	if (READ_ONCE(ip->flags) & HAMMER2_INODE_STALE)
		return (ESTALE);
	gen = atomic_read_acquire(&pmp->cache_gen);
	/* pairs with the release below: the attributes and pages are this one's */
	if (smp_load_acquire(&ip->cache_gen) == gen && !force)
		return (0);

	mutex_lock(&ip->cache_lock);
	if (ip->cache_gen == gen && !force) {
		mutex_unlock(&ip->cache_lock);
		return (0);
	}
	if (own && hammer2_inode_changed(ip, inode)) {
		mutex_unlock(&ip->cache_lock);
		return (0);
	}

	if (force)
		ip->cache_tid = 0;	/* a failure below leaves them to go */
	if (ip == pmp->iroot) {	/* the root is no key beneath itself */
		ixop = hammer2_xop_alloc(ip, 0);
		xop = &ixop->head;
		hammer2_xop_start(xop, &hammer2_ipcluster_desc);
		error = hammer2_error_to_errno(hammer2_xop_collect(xop, 0));
		HAMMER2_DEBUG_HOLD(hammer2_reread_hold_ms, "root read again");
	} else {
		error = hammer2_inode_xop_lookup(pmp, ip->meta.inum, &lxop);
		xop = &lxop->head;
	}
	if (error == 0)
		tid = xop->cluster.focus->bref.modify_tid;
	pages = (error == 0 || error == ENOENT) &&
	    (force || error || tid != ip->cache_tid ||
	    (int)(ip->cache_gen - READ_ONCE(pmp->cache_own)) < 0) &&
	    (S_ISREG(inode->i_mode) || S_ISLNK(inode->i_mode));
	if (pages) {
		/* held to past the size, so no page is filled between the two */
		filemap_invalidate_lock(inode->i_mapping);
		if (invalidate_inode_pages2(inode->i_mapping)) {
			if (own)	/* written since the test above */
				left = true;
			else	/* before a forced remount: lost all the same */
				truncate_inode_pages(inode->i_mapping, 0);
		}
	}
	if (error == ENOENT && ip != pmp->iroot) {
		hammer2_inode_lock(ip, 0);
		if (left || (own && hammer2_inode_changed(ip, inode))) {
			left = true;
			error = 0;
		} else {
			hammer2_inode_forget(ip);
			error = ESTALE;
		}
		hammer2_inode_unlock(ip);
	}
	if (error == 0 && !left) {
		if (ip == pmp->iroot) {
			hammer2_inode_lock(ip, 0);
			nip = ip;
		} else {
			nip = hammer2_inode_get(pmp, xop, -1, -1);
		}
		meta = &hammer2_xop_gdata(xop)->ipdata.meta;
		if (nip != ip) {	/* another file's number by now */
			error = ESTALE;
		} else if (own && hammer2_inode_changed(ip, inode)) {
			left = true;
		} else if (ip == pmp->iroot) {
			/* the rest of a PFS root is this element's identity */
			ip->meta.uid = meta->uid;
			ip->meta.gid = meta->gid;
			ip->meta.mode = meta->mode;
			ip->meta.uflags = meta->uflags;
			ip->meta.ctime = meta->ctime;
			ip->meta.mtime = meta->mtime;
			ip->meta.atime = meta->atime;
			ip->meta.nlinks = meta->nlinks;
			ip->meta.comp_algo = meta->comp_algo;
			ip->meta.check_algo = meta->check_algo;
		} else if (meta->nlinks == 0) {	/* removed, not reclaimed */
			hammer2_inode_forget(ip);
			error = ESTALE;
		} else {
			ip->meta = *meta;
			ip->sync_size = meta->size;	/* Linux */
		}
		hammer2_xop_pdata(xop);
		if (error == 0 && !left) {
			inode->i_mode = (inode->i_mode & S_IFMT) |
			    (ip->meta.mode & 07777);
			hammer2_vinode_attr(inode, ip);
		}
		hammer2_inode_unlock(nip);
	}
	if (pages)
		filemap_invalidate_unlock(inode->i_mapping);
	hammer2_xop_retire(xop, HAMMER2_XOPMASK_VOP);
	if (error == 0 && !left) {
		ip->cache_tid = tid;
		/* pairs with the acquire above */
		smp_store_release(&ip->cache_gen, gen);
	}
	mutex_unlock(&ip->cache_lock);

	return (error);
}

/*
 * Linux: after a pass, on the element's own thread and under no lock, the
 * mapped files of a PFS another host changes are read again, so a process that
 * only loads from a mapping sees what the last verified pass brought.  s_umount
 * keeps the inodes and is tried, since an unmount holds it while it stops this
 * thread; hammer2_mntlk, tried as well, keeps the superblock until then.  A
 * file that cannot be read keeps none of the others from it.  One whose error
 * took half a request's bound ends the walk, since a silent peer would be
 * waited for at each; the error does not say so, a peer's media error and a
 * link that is down reading ENOTCONN as well, and both of those at once.  The
 * next poll asks for what is left.  EAGAIN when hammer2_mntlk was busy, else 0.
 */
int
hammer2_mapped_refresh(hammer2_pfs_t *pmp)
{
	struct inode *inode, *old = NULL;
	struct super_block *sb;
	unsigned long half, t0;
	unsigned int gen;
	int error = 0, e, n = 0;

	half = msecs_to_jiffies(READ_ONCE(hammer2_remote_timeout_ms) / 2);
	gen = atomic_read_acquire(&pmp->cache_gen);
	if (READ_ONCE(pmp->cache_mapped) == gen)
		return (0);
	/* pairs with the one in hammer2_file_mapped() */
	smp_mb();
	if (!READ_ONCE(pmp->cache_anymap)) {	/* no walk of every inode */
		WRITE_ONCE(pmp->cache_mapped, gen);
		return (0);
	}
	if (!hammer2_lk_tryex(&hammer2_mntlk))
		return (EAGAIN);
	sb = pmp->mp;
	if (sb && !down_read_trylock(&sb->s_umount))
		sb = NULL;
	hammer2_lk_unlock(&hammer2_mntlk);
	if (sb == NULL)
		return (0);	/* unmounted, or on its way there or to a remount */

	spin_lock(&sb->s_inode_list_lock);
	list_for_each_entry(inode, &sb->s_inodes, i_sb_list) {
		if ((inode_state_read_once(inode) & I_NEW) ||
		    !S_ISREG(inode->i_mode))
			continue;
		if (VTOI(inode) == NULL || !mapping_mapped(inode->i_mapping) ||
		    !igrab(inode))
			continue;
		spin_unlock(&sb->s_inode_list_lock);
		iput(old);	/* the reference that kept our place */
		old = inode;
		t0 = jiffies;
		e = hammer2_inode_revalidate(inode, 0);
#if defined(HAMMER2_LOCKDEBUG)
		if (READ_ONCE(hammer2_mapped_fail))
			e = xchg(&hammer2_mapped_fail, 0);
#endif
		if (e && e != ESTALE)	/* whose next fault answers SIGBUS */
			error = e;
		++n;
		cond_resched();
		spin_lock(&sb->s_inode_list_lock);
		if ((e && time_after_eq(jiffies, t0 + half)) ||
		    rwsem_is_contended(&sb->s_umount))
			break;
	}
	if (error == 0 && !rwsem_is_contended(&sb->s_umount))
		WRITE_ONCE(pmp->cache_mapped, gen);
	spin_unlock(&sb->s_inode_list_lock);
	iput(old);
	up_read(&sb->s_umount);
	if (n && (hammer2_debug & 0x8000))
		kprintf("syncsnap: %d mapped files read again, error %d\n", n,
		    error);
	return (0);
}

/*
 * Returns the inode associated with the arguments, allocating a new
 * hammer2_inode structure if necessary, then synchronizing it to the passed
 * xop cluster.  When synchronizing, if idx >= 0, only cluster index (idx)
 * is synchronized.  Otherwise the whole cluster is synchronized.  inum will
 * be extracted from the passed-in xop and the inum argument will be ignored.
 *
 * If xop is passed as NULL then a new hammer2_inode is allocated with the
 * specified inum, and returned.   For normal inodes, the inode will be
 * indexed in memory and if it already exists the existing ip will be
 * returned instead of allocating a new one.  The superroot and PFS inodes
 * are not indexed in memory.
 *
 * The returned inode will be locked and the caller may dispose of both
 * via hammer2_inode_unlock() + hammer2_inode_drop().
 *
 * The hammer2_inode structure regulates the interface between the high level
 * kernel VNOPS API and the filesystem backend (the chains).
 */
hammer2_inode_t *
hammer2_inode_get(hammer2_pfs_t *pmp, hammer2_xop_head_t *xop,
    hammer2_tid_t inum, int idx)
{
	hammer2_inum_hash_t *hash;
	hammer2_inode_t *nip, *xip, **xipp;
	const hammer2_inode_data_t *iptmp = NULL;

	KKASSERT(xop == NULL ||
	    hammer2_cluster_type(&xop->cluster) == HAMMER2_BREF_TYPE_INODE);
	KKASSERT(pmp);

	/*
	 * XXX Linux: the block is held to the return.  The unhold below drops
	 * the chain's hold of it, and what brings a block of another host's
	 * back is a second request, which fails with the link and leaves the
	 * chain no data to read, or answers with a later version of it.
	 */
	if (xop) {
		iptmp = &hammer2_xop_gdata(xop)->ipdata;
		inum = iptmp->meta.inum;
	}
again:
	nip = hammer2_inode_lookup(pmp, inum);
	if (nip) {
		/*
		 * We may have to unhold the cluster to avoid a deadlock
		 * against vnlru (and possibly other XOPs).
		 */
		/*
		 * XXX Linux: an inode fetched from the inode tree hangs from
		 * the PFS root whatever directory names it, so its lock's
		 * lockdep class cannot put a directory above its entry; the
		 * callers that hold a directory here, lookup, remove and
		 * rename, take the entry at subclass 1, as the VFS takes a
		 * child's i_rwsem at I_MUTEX_CHILD under its parent's.  The
		 * trylock records no order, which is why this was seen only
		 * where it missed.
		 */
		/*
		 * XXX Linux: except the caller's own element.  The sync pass
		 * puts its slave chain at idx locked, not held
		 * (hammer2_sync_slaves()), and an unhold of it can neither
		 * drop a hold nor take the lock its own thread has: it spun
		 * in hammer2_chain_unhold() for good, h2race1 every two
		 * seconds, the first time the inode lock was contended under
		 * a remote master, and the unmount waited on the thread.
		 */
		if (xop) {
			if (hammer2_mtx_ex_try(&nip->lock) != 0) {
				int i;

				/*
				 * XXX Linux: a caller naming its element (idx >= 0,
				 * the sync pass's live deferral) holds that
				 * element's chain locked, and a frontend XOP holding
				 * this inode's lock runs every element in the
				 * frontend's own thread (hammer2_xop_start_except()),
				 * so waiting here is a cycle.  DragonFly's frontend
				 * returns at its masters' quorum and lets the lock
				 * go.  The caller gets NULL and leaves the key for
				 * its next pass.
				 */
				if (idx >= 0) {
					hammer2_inode_drop(nip);
					hammer2_xop_pdata(xop);
					return (NULL);
				}
				for (i = 0; i < xop->cluster.nchains; ++i)
					if (i != idx && xop->cluster.array[i].chain)
						hammer2_chain_unhold(
						    xop->cluster.array[i].chain);
				hammer2_mtx_ex_nested(&nip->lock, 1);
				for (i = 0; i < xop->cluster.nchains; ++i)
					if (i != idx && xop->cluster.array[i].chain)
						hammer2_chain_rehold(
						    xop->cluster.array[i].chain);
			}
		} else {
			hammer2_mtx_ex_nested(&nip->lock, 1);
		}

		/*
		 * Handle SMP race (not applicable to the super-root spmp
		 * which can't index inodes due to duplicative inode numbers).
		 */
		if (pmp->spmp_hmp == NULL &&
		    (nip->flags & HAMMER2_INODE_ONHASH) == 0) {
			hammer2_mtx_unlock(&nip->lock);
			hammer2_inode_drop(nip);
			goto again;
		}
		/*
		 * Linux: the number of a file the last holder lost, given to
		 * another by the holder after it; see hammer2_inode_forget().
		 */
		if (xop && idx < 0 && xop->cache_gen && nip != pmp->iroot &&
		    (iptmp->meta.type != nip->meta.type ||
		    iptmp->meta.btime != nip->meta.btime)) {
			hammer2_inode_forget(nip);
			hammer2_mtx_unlock(&nip->lock);
			hammer2_inode_drop(nip);
			goto again;
		}
		if (xop) {
			hammer2_xop_pdata(xop);
			if (idx >= 0)
				hammer2_inode_repoint_one(nip, &xop->cluster,
				    idx);
			else
				hammer2_inode_repoint(nip, &xop->cluster);
		}
		return (nip);
	}

	/*
	 * We couldn't find the inode number, create a new inode and try to
	 * insert it, handle insertion races.
	 */
	nip = uma_zalloc(hammer2_zone_inode, M_WAITOK | M_ZERO);
	this_cpu_add(hammer2_count_inode_allocated, 1);
	hammer2_spin_init(&nip->cluster_spin, "h2ip_cl");

	nip->cluster.pmp = pmp;
	if (xop) {
		nip->meta = iptmp->meta;
		nip->sync_size = nip->meta.size;	/* Linux */
		hammer2_inode_repoint(nip, &xop->cluster);
		nip->cache_gen = xop->cache_gen;	/* Linux */
		nip->cache_tid = xop->cluster.focus->bref.modify_tid;
	} else {
		nip->meta.inum = inum;
		nip->cache_gen = atomic_read(&pmp->cache_gen);	/* Linux */
	}

	nip->pmp = pmp;


	/*
	 * ref and lock on nip gives it state compatible to after a
	 * hammer2_inode_lock() call.
	 * Note that hammer2_inactive() via vput() from hammer2_vfs_sync_pmp()
	 * requires recursive lock.
	 */
	nip->refs = 1;
	hammer2_lkc_init(&nip->syncq_cv, "h2ip_sq");	/* XXX Linux */
	hammer2_mtx_init_recurse(&nip->lock, "h2ip");
	hammer2_inode_lockdep_nest(&nip->lock);	/* XXX Linux: its level */
	hammer2_mtx_init(&nip->truncate_lock, "h2ip_tr");
	hammer2_xop_order_init(nip);	/* Linux */
	mutex_init(&nip->cache_lock);	/* Linux */
	hammer2_mtx_ex_fresh(&nip->lock);	/* XXX Linux: no order recorded */
	TAILQ_INIT(&nip->depend_static.sideq);
	/* XXX Linux: FreeBSD's cluster_init_vn() initializes the clustered
	 * write state it keeps per inode.  Neither the NetBSD nor the
	 * OpenBSD port has the call, hammer2.h here has no clusterw field,
	 * and the write path is a rewrite, so there is nothing to init.
	 */

	/*
	 * Attempt to add the inode.  If it fails we raced another inode
	 * get.  Undo all the work and try again.
	 */
	if (pmp->spmp_hmp == NULL) {
		hash = inumhash(pmp, nip->meta.inum);
		hammer2_spin_ex(&hash->spin);
		for (xipp = &hash->base;
		    (xip = *xipp) != NULL;
		    xipp = &xip->next) {
			if (xip->meta.inum == nip->meta.inum &&
			    xip->pmp == pmp) {
				hammer2_spin_unex(&hash->spin);
				hammer2_mtx_unlock(&nip->lock);
				hammer2_inode_drop(nip);
				goto again;
			}
		}
		nip->next = NULL;
		*xipp = nip;
		atomic_set_int(&nip->flags, HAMMER2_INODE_ONHASH);
		atomic_inc(&pmp->inum_count);
		hammer2_spin_unex(&hash->spin);
	}

	if (xop)
		hammer2_xop_pdata(xop);

	return (nip);
}

/*
 * Create a PFS inode under the superroot.  This function will create the
 * inode, its media chains, and also insert it into the media.
 *
 * Caller must be in a flush transaction because we are inserting the inode
 * onto the media.
 */
hammer2_inode_t *
hammer2_inode_create_pfs(hammer2_pfs_t *spmp, const char *name, size_t name_len,
    int *errorp)
{
	hammer2_xop_create_t *xop;
	hammer2_xop_scanlhc_t *sxop;
	hammer2_inode_t *pip, *nip;
	hammer2_tid_t pip_inum;
	hammer2_key_t lhc, lhcbase;
	uint8_t pip_comp_algo, pip_check_algo;
	int error;

	pip = spmp->iroot;
	nip = NULL;

	lhc = hammer2_dirhash(name, name_len);
	*errorp = 0;

	/*
	 * Locate the inode or indirect block to create the new
	 * entry in.  At the same time check for key collisions
	 * and iterate until we don't get one.
	 *
	 * Lock the directory exclusively for now to guarantee that
	 * we can find an unused lhc for the name.  Due to collisions,
	 * two different creates can end up with the same lhc so we
	 * cannot depend on the OS to prevent the collision.
	 */
	hammer2_inode_lock(pip, 0);

	pip_comp_algo = pip->meta.comp_algo;
	pip_check_algo = pip->meta.check_algo;
	pip_inum = (pip == pip->pmp->iroot) ? 1 : pip->meta.inum;

	/* Locate an unused key in the collision space. */
	lhcbase = lhc;
	sxop = hammer2_xop_alloc(pip, HAMMER2_XOP_MODIFYING);
	sxop->lhc = lhc;
	hammer2_xop_start(&sxop->head, &hammer2_scanlhc_desc);
	while ((error = hammer2_xop_collect(&sxop->head, 0)) == 0) {
		if (lhc != sxop->head.cluster.focus->bref.key)
			break;
		++lhc;
	}
	hammer2_xop_retire(&sxop->head, HAMMER2_XOPMASK_VOP);
	if (error) {
		if (error != HAMMER2_ERROR_ENOENT)
			goto done2;
		++lhc;
		error = 0;
	}
	if ((lhcbase ^ lhc) & ~HAMMER2_DIRHASH_LOMASK) {
		error = HAMMER2_ERROR_ENOSPC;
		goto done2;
	}

	/* Create the inode with the lhc as the key. */
	xop = hammer2_xop_alloc(pip, HAMMER2_XOP_MODIFYING);
	xop->lhc = lhc;
	xop->flags = HAMMER2_INSERT_PFSROOT;
	bzero(&xop->meta, sizeof(xop->meta));
	xop->meta.type = HAMMER2_OBJTYPE_DIRECTORY;
	xop->meta.inum = 1;
	xop->meta.iparent = pip_inum;
	/* Inherit parent's inode compression mode. */
	xop->meta.comp_algo = pip_comp_algo;
	xop->meta.check_algo = pip_check_algo;
	xop->meta.version = HAMMER2_INODE_VERSION_ONE;
	hammer2_update_time(&xop->meta.ctime);
	xop->meta.mtime = xop->meta.ctime;
	xop->meta.atime = xop->meta.ctime;
	xop->meta.btime = xop->meta.ctime;
	xop->meta.mode = 0755;
	xop->meta.nlinks = 1;
	hammer2_xop_setname(&xop->head, name, name_len);
	xop->meta.name_len = name_len;
	xop->meta.name_key = lhc;
	KKASSERT(name_len < HAMMER2_INODE_MAXNAME);
	hammer2_xop_start(&xop->head, &hammer2_inode_create_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	if (error) {
		*errorp = error;
		goto done;
	}

	/*
	 * Set up the new inode if not a hardlink pointer.
	 *
	 * NOTE: *_get() integrates chain's lock into the inode lock.
	 *
	 * NOTE: Only one new inode can currently be created per
	 *	 transaction.  If the need arises we can adjust
	 *	 hammer2_trans_init() to allow more.
	 *
	 * NOTE: nipdata will have chain's blockset data.
	 */
	nip = hammer2_inode_get(pip->pmp, &xop->head, -1, -1);
	nip->comp_heuristic = 0;
done:
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
done2:
	/*
	 * XXX Linux: upstream returns no inode and no error from the two
	 * exits above, which the PFS create reads as success and
	 * dereferences, and the snapshot reports as taken.
	 */
	if (error)
		*errorp = error;
	hammer2_inode_unlock(pip);

	return (nip);
}

/*
 * Linux: the S_IFMT half of i_mode as a vtype, the reverse of
 * hammer2_vtype_to_ifmt() above and the one place it is needed, since
 * the create path is the only one that starts from a Linux mode.
 */
static int
hammer2_ifmt_to_vtype(umode_t mode)	/* Linux */
{
	switch (mode & S_IFMT) {
	case S_IFDIR:
		return (VDIR);
	case S_IFREG:
		return (VREG);
	case S_IFIFO:
		return (VFIFO);
	case S_IFSOCK:
		return (VSOCK);
	case S_IFCHR:
		return (VCHR);
	case S_IFBLK:
		return (VBLK);
	case S_IFLNK:
		return (VLNK);
	default:
		return (VNON);
	}
}

/*
 * Create a new, normal inode.  This function will create the inode,
 * the media chains, but will not insert the chains onto the media topology
 * (doing so would require a flush transaction and cause long stalls).
 *
 * Normally the caller will create a directory entry pointing to the inode
 * in the same transaction, and the inode's meta-data will be flushed
 * to the media as part of the next flush.
 *
 * The returned inode will be locked and the caller may dispose of both
 * via hammer2_inode_unlock() + hammer2_inode_drop().  However, if the
 * caller needs to resolve a hard link, it may do so before disposing of
 * the inode.
 *
 * XXX Linux: FreeBSD takes struct vattr and struct ucred; what the body
 * reads from them is the type and mode, the device number, and the
 * caller's identity for the owner and the setgid trim, which arrive as
 * the mode, rdev and the idmap.  vop_helper_create_uid() is
 * inode_init_owner()'s rule, written out here because the Linux inode
 * does not exist yet: the owner is the caller, the group is the parent's
 * under a setgid parent and the caller's otherwise, and the setgid bit
 * is stripped by mode_strip_sgid() where the caller is not in that
 * group, which is priv_check_cred(PRIV_VFS_RETAINSUGID) here.  The
 * parent's Linux inode is pip->vp, which every caller holds a reference
 * to through the dentry the VFS passed.
 */
hammer2_inode_t *
hammer2_inode_create_normal(hammer2_inode_t *pip, umode_t mode, dev_t rdev,
    const struct mnt_idmap *idmap, hammer2_key_t inum, int *errorp)
{
	hammer2_xop_create_t *xop;
	hammer2_inode_t *dip, *nip;
	hammer2_tid_t pip_inum;
	struct inode *dir = pip->vp;	/* Linux */
	kuid_t kuid;			/* Linux */
	kgid_t kgid;			/* Linux */
	struct uuid pip_gid;
	uint8_t pip_comp_algo, pip_check_algo;
	int error;

	dip = pip->pmp->iroot;
	KKASSERT(dip != NULL);
	KKASSERT(dir != NULL);

	*errorp = 0;

	pip_gid = pip->meta.gid;
	pip_comp_algo = pip->meta.comp_algo;
	pip_check_algo = pip->meta.check_algo;
	pip_inum = (pip == pip->pmp->iroot) ? 1 : pip->meta.inum;

	/*
	 * XXX Linux: a volume whose root names a number too low gives one
	 * that a file has, and upstream asserts that none does.  With the
	 * file in memory the new file's fields went over its own, and the
	 * refused create then removed it.  It is looked for first, since its
	 * lock may not be waited for under this directory's, and again after.
	 */
	nip = hammer2_inode_lookup(dip->pmp, inum);
	if (nip) {
		hammer2_inode_drop(nip);
		*errorp = HAMMER2_ERROR_EEXIST;
		return (NULL);
	}

	/* Create the in-memory inode structure for the specified inode. */
	nip = hammer2_inode_get(dip->pmp, NULL, inum, -1);
	if ((nip->flags & HAMMER2_INODE_CREATING) ||
	    nip->cluster.nchains) {
		hammer2_inode_unlock(nip);
		*errorp = HAMMER2_ERROR_EEXIST;
		return (NULL);
	}
	hammer2_inode_lockdep_nest_under(&nip->lock, &pip->lock); /* XXX Linux */
	nip->comp_heuristic = 0;
	atomic_set_int(&nip->flags, HAMMER2_INODE_CREATING);

	/* Setup the inode meta-data. */
	nip->meta.type = hammer2_get_obj_type(hammer2_ifmt_to_vtype(mode));

	switch (nip->meta.type) {
	case HAMMER2_OBJTYPE_CDEV:
	case HAMMER2_OBJTYPE_BDEV:
		nip->meta.rmajor = MAJOR(rdev);	/* Linux */
		nip->meta.rminor = MINOR(rdev);	/* Linux */
		break;
	default:
		break;
	}

	KKASSERT(nip->meta.inum == inum);
	nip->meta.iparent = pip_inum;

	/* Inherit parent's inode compression mode. */
	nip->meta.comp_algo = pip_comp_algo;
	nip->meta.check_algo = pip_check_algo;
	nip->meta.version = HAMMER2_INODE_VERSION_ONE;
	hammer2_update_time(&nip->meta.ctime);
	nip->meta.mtime = nip->meta.ctime;
	nip->meta.atime = nip->meta.ctime;
	nip->meta.btime = nip->meta.ctime;
	nip->meta.nlinks = nip->meta.type == HAMMER2_OBJTYPE_DIRECTORY ? 2 : 1;

	/* Linux: inode_init_owner()'s rule, see above. */
	kuid = mapped_fsuid(idmap, i_user_ns(dir));
	if (dir->i_mode & S_ISGID) {
		kgid = dir->i_gid;
		if (S_ISDIR(mode))
			mode |= S_ISGID;
	} else {
		kgid = mapped_fsgid(idmap, i_user_ns(dir));
	}
	mode = mode_strip_sgid(idmap, dir, mode);
	nip->meta.mode = mode & 07777;
	hammer2_guid_to_uuid(&nip->meta.uid, from_kuid(&init_user_ns, kuid));
	if (dir->i_mode & S_ISGID)
		nip->meta.gid = pip_gid;
	else
		hammer2_guid_to_uuid(&nip->meta.gid,
		    from_kgid(&init_user_ns, kgid));

	/*
	 * Regular files and softlinks allow a small amount of data to be
	 * directly embedded in the inode.  This flag will be cleared if
	 * the size is extended past the embedded limit.
	 */
	if (nip->meta.type == HAMMER2_OBJTYPE_REGFILE ||
	    nip->meta.type == HAMMER2_OBJTYPE_SOFTLINK)
		nip->meta.op_flags |= HAMMER2_OPFLAG_DIRECTDATA;

	/*
	 * Create the inode using (inum) as the key.  Pass pip for
	 * method inheritance.
	 */
	xop = hammer2_xop_alloc(pip, HAMMER2_XOP_MODIFYING);
	xop->lhc = inum;
	xop->flags = 0;
	xop->meta = nip->meta;
	xop->meta.name_len = hammer2_xop_setname_inum(&xop->head, inum);
	xop->meta.name_key = inum;
	nip->meta.name_len = xop->meta.name_len;
	nip->meta.name_key = xop->meta.name_key;
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: item 10's writer, its tid drawn and nothing modified */
	hammer2_veto_hook_writer(HAMMER2_VETO_HOOK_WRITER);
#endif
	/*
	 * Create the inode media chains but leave them detached.  We are
	 * not in a flush transaction so we can't mess with media topology
	 * above normal inodes (i.e. the index of the inodes themselves).
	 *
	 * We've already set the INODE_CREATING flag.  The inode's media
	 * chains will be inserted onto the media topology on the next
	 * filesystem sync.
	 */
	hammer2_xop_start(&xop->head, &hammer2_inode_create_det_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	/*
	 * Associate the media chains created by the backend with the
	 * frontend inode.
	 */
	if (error == 0)
		hammer2_inode_repoint(nip, &xop->head.cluster);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	/*
	 * XXX Linux: queued for the sync once it has chains, where upstream
	 * queues it ahead of the XOP.  The sync of one that was refused found
	 * no element to write, and the next fsync(2) of any file failed.
	 */
	if (error == 0) {
		/* Linux: into the directory's group at once, not one of its own */
		hammer2_inode_depend(pip, nip);
		hammer2_inode_modify(nip);
	}
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: the same writer with its inode queued */
	hammer2_veto_hook_writer(HAMMER2_VETO_HOOK_WRITER_AFTER);
#endif
	/*
	 * XXX Linux: upstream returns the refused inode, which stays under a
	 * number that may be another file's until a sync that cannot delete
	 * it.  It has nothing on media, so it goes here.
	 */
	if (error) {
		*errorp = error;
		hammer2_inode_forget(nip);
		atomic_clear_int(&nip->flags, HAMMER2_INODE_CREATING);
		hammer2_inode_unlock(nip);
		nip = NULL;
	}

	return (nip);
}

/*
 * Create a directory entry under dip with the specified name, inode number,
 * and OBJTYPE (type).
 *
 * This returns a UNIX errno code, not a HAMMER2_ERROR_* code.
 *
 * Caller must hold dip locked.
 */
int
hammer2_dirent_create(hammer2_inode_t *dip, const char *name, size_t name_len,
    hammer2_key_t inum, uint8_t type)
{
	hammer2_xop_mkdirent_t *xop;
	hammer2_xop_scanlhc_t *sxop;
	hammer2_key_t lhc, lhcbase;
	int error = 0;
	int scan = dip->cluster.nchains != 1;	/* XXX Linux */

	KKASSERT(name != NULL);
	lhc = hammer2_dirhash(name, name_len);

	/*
	 * Locate the inode or indirect block to create the new
	 * entry in.  At the same time check for key collisions
	 * and iterate until we don't get one.
	 *
	 * Lock the directory exclusively for now to guarantee that
	 * we can find an unused lhc for the name.  Due to collisions,
	 * two different creates can end up with the same lhc so we
	 * cannot depend on the OS to prevent the collision.
	 */
	hammer2_inode_modify(dip);

	/*
	 * If name specified, locate an unused key in the collision space.
	 * Otherwise use the passed-in lhc directly.
	 *
	 * XXX Linux: on one element the entry is made without a scan first,
	 * at the key the scan gives where the space is empty, one past lhc.
	 * The backend looks for the key before it inserts and changes nothing
	 * where it is taken, and then the scan is made.  Several elements can
	 * differ on what is there, and each would decide alone.
	 */
	lhcbase = lhc;
	if (!scan) {
		++lhc;
		goto create;
	}
again:
	sxop = hammer2_xop_alloc(dip, HAMMER2_XOP_MODIFYING);
	sxop->lhc = lhc;
	hammer2_xop_start(&sxop->head, &hammer2_scanlhc_desc);
	while ((error = hammer2_xop_collect(&sxop->head, 0)) == 0) {
		if (lhc != sxop->head.cluster.focus->bref.key)
			break;
		++lhc;
	}
	hammer2_xop_retire(&sxop->head, HAMMER2_XOPMASK_VOP);
	if (error) {
		if (error != HAMMER2_ERROR_ENOENT)
			goto done2;
		++lhc;
		error = 0;
	}
	if ((lhcbase ^ lhc) & ~HAMMER2_DIRHASH_LOMASK) {
		error = HAMMER2_ERROR_ENOSPC;
		goto done2;
	}

create:
	/* Create the directory entry with the lhc as the key. */
	xop = hammer2_xop_alloc(dip, HAMMER2_XOP_MODIFYING);
	xop->lhc = lhc;
	bzero(&xop->dirent, sizeof(xop->dirent));
	xop->dirent.inum = inum;
	xop->dirent.type = type;
	xop->dirent.namlen = name_len;
	KKASSERT(name_len < HAMMER2_INODE_MAXNAME);
	hammer2_xop_setname(&xop->head, name, name_len);
	hammer2_xop_start(&xop->head, &hammer2_inode_mkdirent_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	if (error == HAMMER2_ERROR_EEXIST && !scan) {	/* XXX Linux */
		scan = 1;
		lhc = lhcbase;
		goto again;
	}
done2:
	return (hammer2_error_to_errno(error));
}

/*
 * XXX Linux: drop the chains an inode keeps for later calls and nothing else,
 * ccache's and the block of its last name.  Upstream has the first in both
 * repoints.  The PFS root's go as well with each element that leaves it: one
 * of the element's own would be dropped after its device was freed.
 */
void
hammer2_inode_uncache(hammer2_inode_t *ip)
{
	hammer2_chain_t *dropch[HAMMER2_MAXCLUSTER], *name_parent;
	int i;

	hammer2_spin_ex(&ip->cluster_spin);
	for (i = 0; i < ip->ccache_nchains; ++i) {
		dropch[i] = ip->ccache[i].chain;
		ip->ccache[i].flags = 0;
		ip->ccache[i].chain = NULL;
	}
	ip->ccache_nchains = 0;
	name_parent = ip->name_parent;
	ip->name_parent = NULL;
	hammer2_spin_unex(&ip->cluster_spin);

	if (name_parent)
		hammer2_chain_drop(name_parent);
	while (--i >= 0)
		if (dropch[i])
			hammer2_chain_drop(dropch[i]);
}

/*
 * Repoint ip->cluster's chains to cluster's chains and fixup the default
 * focus.  All items, valid or invalid, are repointed.
 *
 * Cluster may be NULL to clean out any chains in ip->cluster.
 */
static void
hammer2_inode_repoint(hammer2_inode_t *ip, hammer2_cluster_t *cluster)
{
	hammer2_chain_t *dropch[HAMMER2_MAXCLUSTER];
	hammer2_chain_t *ochain, *nchain;
	int i;

	bzero(dropch, sizeof(dropch));

	hammer2_inode_uncache(ip);

	/*
	 * Replace chains in ip->cluster with chains from cluster and
	 * adjust the focus if necessary.
	 *
	 * NOTE: nchain and/or ochain can be NULL due to gaps
	 *	 in the cluster arrays.
	 */
	hammer2_spin_ex(&ip->cluster_spin);
	for (i = 0; cluster && i < cluster->nchains; ++i) {
		/* Do not replace elements which are the same. */
		nchain = cluster->array[i].chain;
		if (i < ip->cluster.nchains) {
			ochain = ip->cluster.array[i].chain;
			if (ochain == nchain)
				continue;
		} else {
			ochain = NULL;
		}

		/* Make adjustments. */
		ip->cluster.array[i].chain = nchain;
		if (nchain)
			hammer2_chain_ref(nchain);
		dropch[i] = ochain;
	}

	/* Release any left-over chains in ip->cluster. */
	while (i < ip->cluster.nchains) {
		nchain = ip->cluster.array[i].chain;
		if (nchain)
			ip->cluster.array[i].chain = NULL;
		dropch[i] = nchain;
		++i;
	}

	/*
	 * Fixup fields.  Note that the inode-embedded cluster is never
	 * directly locked.
	 */
	if (cluster) {
		ip->cluster.nchains = cluster->nchains;
		ip->cluster.focus = cluster->focus;
		hammer2_assert_cluster(&ip->cluster);
	} else {
		ip->cluster.nchains = 0;
		ip->cluster.focus = NULL;
	}

	hammer2_spin_unex(&ip->cluster_spin);

	/* Cleanup outside of spinlock. */
	while (--i >= 0)
		if (dropch[i])
			hammer2_chain_drop(dropch[i]);
}

/*
 * Repoint a single element from the cluster to the ip.  Does not change
 * focus and requires inode to be re-locked to clean-up flags.
 */
static void
hammer2_inode_repoint_one(hammer2_inode_t *ip, hammer2_cluster_t *cluster,
    int idx)
{
	hammer2_chain_t *ochain, *nchain;
	int i;

	hammer2_inode_uncache(ip);

	/* Replace inode chain at index. */
	hammer2_spin_ex(&ip->cluster_spin);
	KKASSERT(idx < cluster->nchains);
	if (idx < ip->cluster.nchains) {
		ochain = ip->cluster.array[idx].chain;
		nchain = cluster->array[idx].chain;
	} else {
		ochain = NULL;
		nchain = cluster->array[idx].chain;
		for (i = ip->cluster.nchains; i <= idx; ++i)
			bzero(&ip->cluster.array[i],
			    sizeof(ip->cluster.array[i]));
		ip->cluster.nchains = idx + 1;
		hammer2_assert_cluster(&ip->cluster);
	}
	if (ochain != nchain) {
		/* Make adjustments. */
		ip->cluster.array[idx].chain = nchain;
	}
	hammer2_spin_unex(&ip->cluster_spin);

	if (ochain != nchain) {
		if (nchain)
			hammer2_chain_ref(nchain);
		if (ochain)
			hammer2_chain_drop(ochain);
	}
}

/*
 * Linux: the snapshot pass's counterpart of the repoint its deferral would
 * get from hammer2_inode_get() on a live pass.  Element idx of the inode
 * numbered inum, if the frontend holds it in memory and its chain there is
 * deleted, is pointed at nchain, the chain the pass put on that element's
 * media.  A chain that is not deleted is the frontend's and is left alone.
 * The inode lock is only tried: the caller is the synchronization thread,
 * which holds no inode lock here, and a held lock leaves the key for the
 * pass's next round.  Returns 0 when the element holds nchain on return,
 * ENOENT when no inode is in memory, EAGAIN otherwise.
 */
int
hammer2_inode_repoint_deleted(hammer2_pfs_t *pmp, hammer2_tid_t inum,
    int idx, hammer2_chain_t *nchain)
{
	hammer2_cluster_t cluster;
	hammer2_inode_t *ip;
	hammer2_chain_t *ochain;
	int error = EAGAIN;

	if (nchain->flags & HAMMER2_CHAIN_DELETED)
		return (EAGAIN);
	ip = hammer2_inode_lookup(pmp, inum);
	if (ip == NULL)
		return (ENOENT);
	if (hammer2_mtx_ex_try(&ip->lock) == 0) {
		ochain = idx < ip->cluster.nchains ?
		    ip->cluster.array[idx].chain : NULL;
		if (ochain == nchain) {
			error = 0;
		} else if (ochain && (ochain->flags & HAMMER2_CHAIN_DELETED)) {
			bzero(&cluster, sizeof(cluster));
			cluster.nchains = idx + 1;
			cluster.array[idx].chain = nchain;
			hammer2_inode_repoint_one(ip, &cluster, idx);
			error = 0;
		}
		hammer2_mtx_unlock(&ip->lock);
	}
	hammer2_inode_drop(ip);
	return (error);
}

hammer2_key_t
hammer2_inode_data_count(const hammer2_inode_t *ip)
{
	hammer2_chain_t *chain;
	hammer2_key_t count = 0, n;
	int i;

	/*
	 * XXX Linux: hammer2_getattr() holds no lock.  The chain may be let
	 * go meanwhile and its memory be another chain's, never anything
	 * else in this RCU section, and then the inode has a new one.
	 */
	rcu_read_lock();
	for (i = 0; i < READ_ONCE(ip->cluster.nchains); ++i) {
again:
		chain = READ_ONCE(ip->cluster.array[i].chain);
		if (chain == NULL)
			continue;
		n = READ_ONCE(chain->bref.embed.stats.data_count);
		smp_rmb();	/* with the last drop: reused after it was let go */
		if (chain != READ_ONCE(ip->cluster.array[i].chain))
			goto again;
		if (count < n)
			count = n;
	}
	rcu_read_unlock();

	return (count);
}

hammer2_key_t
hammer2_inode_inode_count(const hammer2_inode_t *ip)
{
	hammer2_chain_t *chain;
	hammer2_key_t count = 0;
	int i;

	for (i = 0; i < ip->cluster.nchains; ++i) {
		chain = ip->cluster.array[i].chain;
		if (chain == NULL)
			continue;
		if (count < chain->bref.embed.stats.inode_count)
			count = chain->bref.embed.stats.inode_count;
	}

	return (count);
}

/*
 * Called with a locked inode to finish unlinking an inode after xop_unlink
 * had been run.  This function is responsible for decrementing nlinks.
 */
int
hammer2_inode_unlink_finisher(hammer2_inode_t *ip, struct inode **vprecyclep)
{					/* XXX Linux: was struct vnode ** */
	struct inode *vp;		/* XXX Linux: was struct vnode * */
	uint64_t ctime;
	int has_links;

	has_links = ip->meta.type != HAMMER2_OBJTYPE_DIRECTORY &&
	    (int64_t)ip->meta.nlinks > 1;

	/*
	 * Decrement nlinks.  Catch a bad nlinks count here too (e.g. 0 or
	 * negative), and just assume a transition to 0.
	 */
	if (has_links) {
		hammer2_update_time(&ctime);
	} else {
		atomic_set_int(&ip->flags, HAMMER2_INODE_ISUNLINKED);

		/*
		 * Scrap the vnode as quickly as possible.  The vp association
		 * stays intact while we hold the inode locked.  However, vp
		 * can be NULL here.
		 */
		vp = ip->vp;
		cpu_ccfence();

		/*
		 * If no vp is associated there is no high-level state to
		 * deal with and we can scrap the inode immediately.
		 */
		if (vp == NULL) {
			if ((ip->flags & HAMMER2_INODE_DELETING) == 0) {
				atomic_set_int(&ip->flags,
				    HAMMER2_INODE_DELETING);
				hammer2_inode_delayed_sideq(ip);
			}
			return (0);
		}

		/*
		 * Because INODE_ISUNLINKED is set with the inode lock
		 * held, the vnode cannot be ripped up from under us.
		 * There may still be refs so knote anyone waiting for
		 * a delete notification.
		 *
		 * The vnode is not necessarily ref'd due to the unlinking
		 * itself, so we have to defer handling to the end of the
		 * VOP, which will then call hammer2_inode_vprecycle().
		 */
		KKASSERT(vprecyclep == NULL);
	}

	/* Adjust nlinks and retain the inode on the media for now. */
	hammer2_inode_modify(ip);
	if (has_links) {
		--ip->meta.nlinks;
		ip->meta.ctime = ctime;
	} else {
		ip->meta.nlinks = 0;
	}

	return (0);
}

/*
 * Mark an inode as being modified, meaning that the caller will modify
 * ip->meta.
 *
 * If a vnode is present we set the vnode dirty and the nominal filesystem
 * sync will also handle synchronizing the inode meta-data.  Unless NOSIDEQ
 * we must ensure that the inode is on pmp->sideq.
 *
 * NOTE: We must always queue the inode to the sideq.  This allows H2 to
 *	 shortcut vsyncscan() and flush inodes and their related vnodes
 *	 in a two stages.  H2 still calls vfsync() for each vnode.
 *
 * NOTE: No mtid (modify_tid) is passed into this routine.  The caller is
 *	 only modifying the in-memory inode.  A modify_tid is synchronized
 *	 later when the inode gets flushed.
 *
 * NOTE: As an exception to the general rule, the inode MAY be locked
 *	 shared for this particular call.
 */
void
hammer2_inode_modify(hammer2_inode_t *ip)
{
	hammer2_save_changed(ip, true);		/* XXX Linux */
	hammer2_inode_touch(ip);
}

/* XXX Linux: the same for a change that the save log's record carries. */
void
hammer2_inode_touch(hammer2_inode_t *ip)
{
	atomic_set_int(&ip->flags, HAMMER2_INODE_MODIFIED);
	/* DragonFly uses DragonFly's vsyncscan specific vsetisdirty() here. */

	if (ip->pmp && (ip->flags & HAMMER2_INODE_NOSIDEQ) == 0)
		hammer2_inode_delayed_sideq(ip);
}

/*
 * Synchronize the inode's frontend state with the chain state prior
 * to any explicit flush of the inode or any strategy write call.  This
 * does not flush the inode's chain or its sub-topology to media (higher
 * level layers are responsible for doing that).
 *
 * Called with a locked inode inside a normal transaction.
 * Inode must be locked.
 */
int
hammer2_inode_chain_sync(hammer2_inode_t *ip)
{
	return (hammer2_inode_chain_sync_flush(ip, 0, NULL));
}

/*
 * XXX Linux: the body of hammer2_inode_chain_sync(), which with
 * hammer2_inode_chain_flush()'s (flags) flushes the inode in the same XOP.
 * The sync asks that for each modified inode of a PFS of one element: two
 * XOPs were set up, ordered and retired, and the chain's block was let go and
 * got again between them.  (heldp) is hammer2_inode_destroy_chain()'s.
 */
int
hammer2_inode_chain_sync_flush(hammer2_inode_t *ip, int flags,
    hammer2_chain_t **heldp)
{
	hammer2_xop_fsync_t *xop;
	s64 wb = atomic64_read(&ip->wb_bytes);	/* Linux */
	int error = 0, flush_error = 0;
	int xop_flags;	/* XXX */

	if (ip->flags & (HAMMER2_INODE_RESIZED | HAMMER2_INODE_MODIFIED)) {
		xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING | flags);
		xop->clear_directdata = 0;
		if (ip->flags & HAMMER2_INODE_RESIZED) {
			if ((ip->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) &&
			    ip->meta.size > HAMMER2_EMBEDDED_BYTES) {
				ip->meta.op_flags &= ~HAMMER2_OPFLAG_DIRECTDATA;
				xop->clear_directdata = 1;
			} else if ((ip->meta.op_flags &
			    HAMMER2_OPFLAG_DIRECTDATA) &&
			    ip->meta.size < ip->osize) {
				/*
				 * Linux: a shrink inside the inode zeroes the
				 * embedded bytes past the new size.  They stay
				 * in u.data otherwise and a later extend reads
				 * them back as file data (xfstests generic/393:
				 * write 40, truncate to 0, truncate to 50).
				 * The blockset is not in use while DIRECTDATA
				 * is set, so this is the same store the data
				 * came from.
				 */
				xop->clear_directdata = 1;
			}
			xop->osize = ip->osize;
		} else {
			xop->osize = ip->meta.size; /* safety */
		}
		xop->ipflags = ip->flags;
		xop_flags = ip->flags & (HAMMER2_INODE_RESIZED |
		    HAMMER2_INODE_MODIFIED);
		xop->meta = ip->meta;
		atomic_clear_int(&ip->flags,
		    HAMMER2_INODE_RESIZED | HAMMER2_INODE_MODIFIED);
		if (flags) {	/* XXX Linux */
			atomic_clear_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
			xop->heldp = heldp;
			hammer2_xop_start(&xop->head,
			    &hammer2_inode_sync_flush_desc);
			flush_error = hammer2_xop_collect(&xop->head, 0);
			if (flush_error == HAMMER2_ERROR_ENOENT)
				flush_error = 0;
			error = xop->sync_error;
			if (error == 0 && flush_error == 0)
				atomic64_sub(wb, &ip->wb_bytes);
		} else {
			hammer2_xop_start(&xop->head,
			    &hammer2_inode_chain_sync_desc);
			error = hammer2_xop_collect(&xop->head, 0);
		}
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		if (error == HAMMER2_ERROR_ENOENT)
			error = 0;
		if (error) {
			hprintf("unable to fsync inode %016llx\n",
			    (long long)ip->meta.inum);
			/* XXX still owed: the next sync tries again */
			atomic_set_int(&ip->flags, xop_flags);
		}
	}

	return (error | flush_error);
}

/*
 * XXX Linux: true where the inode's one element is the PFS's one master, on a
 * disk of this host.  No quorum is counted and no peer, slave or lease has to
 * hear of a change of its place in the index, so the sync changes that with
 * no XOP around it.
 */
static bool
hammer2_inode_alone(const hammer2_inode_t *ip)
{
	hammer2_pfs_t *pmp = ip->pmp;

	return (ip->cluster.nchains == 1 && pmp->pfs_nmasters <= 1 &&
	    pmp->pfs_types[0] == HAMMER2_PFSTYPE_MASTER &&
	    !READ_ONCE(pmp->lease_replica) && !READ_ONCE(pmp->lease_holder) &&
	    hammer2_pfs_bdev(pmp, 0));
}

/*
 * When an inode is flagged INODE_CREATING its chains have not actually
 * been inserting into the on-media tree yet.
 *
 * XXX Linux: (cursorp), where not NULL, is hammer2_sync_queue()'s, the block
 * the insert before this one ended at.  It is a block of the lone element's.
 * The inode's order is taken without an XOP too: a write of the file's blocks
 * may run, and changes the chain that goes in here.
 */
int
hammer2_inode_chain_ins(hammer2_inode_t *ip, hammer2_chain_t **cursorp)
{
	hammer2_xop_create_t *xop;
	hammer2_chain_t *chain;		/* Linux */
	int error = 0;

	if (ip->flags & HAMMER2_INODE_CREATING) {
		atomic_clear_int(&ip->flags, HAMMER2_INODE_CREATING);
		if (hammer2_inode_alone(ip) &&
		    hammer2_xop_order_lock(ip)) {	/* XXX Linux */
			error = hammer2_inode_insert_chain(ip, 0,
			    hammer2_trans_sub(ip->pmp), cursorp, &chain);
			if (chain) {
				hammer2_inode_order_check(chain,
				    chain->bref.modify_tid);
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
			}
			hammer2_xop_order_unlock(ip);
			goto done;
		}
		xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
		xop->lhc = ip->meta.inum;
		xop->flags = 0;
		hammer2_xop_start(&xop->head, &hammer2_inode_create_ins_desc);
		error = hammer2_xop_collect(&xop->head, 0);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
done:
		if (error == HAMMER2_ERROR_ENOENT)
			error = 0;
		if (error) {
			hprintf("backend unable to insert inum %016llx\n",
			    (long long)ip->meta.inum);
			atomic_set_int(&ip->flags, HAMMER2_INODE_CREATING); /* XXX */
		}
	}
	return (error);
}

/*
 * When an inode is flagged INODE_DELETING it has been deleted (no directory
 * entry or open refs are left, though as an optimization H2 might leave
 * nlinks == 1 to avoid unnecessary block updates).  The backend flush then
 * needs to actually remove it from the topology.
 *
 * NOTE: backend flush must still sync and flush the deleted inode to clean
 *	 out related chains.
 *
 * NOTE: We must clear not only INODE_DELETING, but also INODE_ISUNLINKED
 *	 to prevent the vnode reclaim code from trying to delete it twice.
 *
 * XXX Linux: an inode with no vnode, whose lock the caller holds, is reached
 * by no other operation, so there is none to be ordered against, and where it
 * is alone (hammer2_inode_alone()) its element is asked without an XOP.
 */
int
hammer2_inode_chain_des(hammer2_inode_t *ip, hammer2_chain_t **heldp)
{
	hammer2_xop_destroy_t *xop;
	int error = 0;
	int xop_flags = ip->flags & (HAMMER2_INODE_DELETING |
	    HAMMER2_INODE_ISUNLINKED);	/* XXX */

	if (ip->flags & HAMMER2_INODE_DELETING) {
		atomic_clear_int(&ip->flags,
		    HAMMER2_INODE_DELETING | HAMMER2_INODE_ISUNLINKED);
		if (ip->vp == NULL &&
		    hammer2_inode_alone(ip)) {		/* XXX Linux */
			error = hammer2_inode_destroy_chain(ip, 0,
			    hammer2_trans_sub(ip->pmp), heldp);
		} else {
			xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
			hammer2_xop_start(&xop->head,
			    &hammer2_inode_destroy_desc);
			error = hammer2_xop_collect(&xop->head, 0);
			hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		}
		if (error == HAMMER2_ERROR_ENOENT)
			error = 0;
		if (error) {
			hprintf("backend unable to delete inode %016llx\n",
			    (long long)ip->meta.inum);
			atomic_set_int(&ip->flags, xop_flags);	/* XXX */
		} else {
			/* XXX Linux: or a sync that owes it more inserts it */
			atomic_clear_int(&ip->flags, HAMMER2_INODE_CREATING);
		}
	}
	return (error);
}

/*
 * Flushes the inode's chain and its sub-topology to media.  Interlocks
 * HAMMER2_INODE_DIRTYDATA by clearing it prior to the flush.  Any strategy
 * function creating or modifying a chain under this inode will re-set the
 * flag.
 *
 * Inode must be locked.
 */
int
hammer2_inode_chain_flush(hammer2_inode_t *ip, int flags)
{
	hammer2_xop_flush_t *xop;
	s64 wb = atomic64_read(&ip->wb_bytes);	/* Linux */
	int error;

	atomic_clear_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING | flags);
	hammer2_xop_start(&xop->head, ip == ip->pmp->iroot ?	/* Linux */
	    &hammer2_inode_flush_desc : &hammer2_inode_flush_ordered_desc);
	error = hammer2_xop_collect(&xop->head, HAMMER2_XOP_COLLECT_WAITALL);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	if (error == HAMMER2_ERROR_ENOENT)
		error = 0;
	if (error == 0)		/* Linux: data_count holds them now */
		atomic64_sub(wb, &ip->wb_bytes);

	return (error);
}

/*
 * Check if source directory is in the path of the target directory.
 */
int
hammer2_checkpath(const hammer2_inode_t *dip, hammer2_inode_t *tdip)
{
	hammer2_xop_lookup_t *xop;
	hammer2_chain_t *chain;
	hammer2_inode_t *ip, *aip;	/* Linux: aip */
	const hammer2_inode_data_t *ipdata;
	hammer2_tid_t inum = tdip->meta.inum;
	bool guarded;	/* Linux */
	int error;

	KKASSERT(dip != tdip);
	KKASSERT(dip->meta.type == HAMMER2_OBJTYPE_DIRECTORY);
	KKASSERT(tdip->meta.type == HAMMER2_OBJTYPE_DIRECTORY);

	while (inum != 1) {
		if (inum == tdip->meta.inum) {
			ip = tdip;
			hammer2_inode_ref(ip);
		} else {
			ip = hammer2_inode_lookup(dip->pmp, inum);
		}
		if (ip) {
			if (dip->meta.inum == ip->meta.iparent) {
				hammer2_inode_drop(ip);
				return (EINVAL);
			}
			inum = ip->meta.iparent;
			hammer2_inode_drop(ip);
			ip = NULL;
			continue;
		}
		if (inum == tdip->meta.inum) {
			chain = hammer2_inode_chain(tdip, 0,
			    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
			if (chain && chain->error) {	/* Linux: no data */
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
				return (EIO);
			}
			if (chain) {
				ipdata = &chain->data->ipdata;
				if (dip->meta.inum == ipdata->meta.iparent) {
					hammer2_chain_unlock(chain);
					hammer2_chain_drop(chain);
					return (EINVAL);
				}
				inum = ipdata->meta.iparent;
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
			} else {
				return (EIO);
			}
		} else {
			guarded = false;	/* Linux */
			aip = NULL;
again:
			xop = hammer2_xop_alloc(dip->pmp->iroot, 0);
			xop->lhc = inum;
			hammer2_xop_start(&xop->head, &hammer2_lookup_desc);
			error = hammer2_xop_collect(&xop->head, 0);
			/* Linux: once more under the ancestor's order (hammer2.h) */
			if (error == HAMMER2_ERROR_EDEADLK && !guarded) {
				hammer2_xop_retire(&xop->head,
				    HAMMER2_XOPMASK_VOP);
				aip = hammer2_xop_rerun_begin(dip->pmp, inum);
				guarded = true;
				goto again;
			}
			hammer2_xop_rerun_end(aip);	/* Linux */
			if (error == 0) {
				ipdata = &hammer2_xop_gdata(&xop->head)->ipdata;
				if (dip->meta.inum == ipdata->meta.iparent) {
					hammer2_xop_pdata(&xop->head);
					hammer2_xop_retire(&xop->head,
					    HAMMER2_XOPMASK_VOP);
					return (EINVAL);
				}
				inum = ipdata->meta.iparent;
				hammer2_xop_pdata(&xop->head);
			}
			hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
			if (error) {
				error = hammer2_error_to_errno(error);
				switch (error) {
				case ENOENT:
					hprintf("inum %016llx chain not found\n",
					    (long long)inum);
					return (0); /* XXX not synced yet */
				default:
					return (error);
				}
			}
		}
	}

	return (0);
}
