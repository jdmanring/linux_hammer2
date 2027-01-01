/*
 * Copyright (c) 2015-2018 The DragonFly Project.  All rights reserved.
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
/*
 * This module implements the cluster synchronizer.  Basically the way
 * it works is that a thread is created for each cluster node in a PFS.
 * This thread is responsible for synchronizing the current node using
 * data from other nodes.
 *
 * Any out of sync master or slave can get back into synchronization as
 * long as a quorum of masters agree on the update_tid.  If a quorum is
 * not available it may still be possible to synchronize to the highest
 * available update_tid as a way of trying to catch up as much as possible
 * until a quorum is available.
 *
 * If no quorum is possible (which can happen even if all masters are
 * available, if the update_tid does not match), then manual intervention
 * may be required to resolve discrepancies.
 */
#include "hammer2.h"
#include "hammer2_mount.h"	/* Linux: HMNT2_PAGESUMS */

typedef struct hammer2_deferred_ip {
	struct hammer2_deferred_ip *next;
	hammer2_inode_t	*ip;
	int		scanned;	/* XXX Linux: see list->failed */
	/*
	 * XXX Linux: on a snapshot pass ip is an inode of the snapshot PFS,
	 * made from the snapshot's data as upstream makes the live one from a
	 * master's, and the slave is addressed apart from it: inum is the
	 * inode number both sides share and pin is the slave's inode chain as
	 * the scan saw it, referenced, so the recursion can tell that the
	 * chain it finds by number is the one that was deferred.
	 */
	hammer2_key_t	inum;
	hammer2_chain_t	*pin;
	hammer2_chain_t	*src;		/* Linux: a peer's inode, its data held */
	struct hammer2_rcall *ahead;	/* Linux: hammer2_remote_ahead() */
	int		asked;		/* Linux: for it, once */
} hammer2_deferred_ip_t;

typedef struct hammer2_deferred_list {
	hammer2_deferred_ip_t	*base;
	int			count;
	struct hammer2_rcall	*ahead;	/* Linux: of the entry being scanned */
	int			slice;	/* Linux: hammer2_thread.audit_key's round */
	/*
	 * XXX Linux: set when an action on any key of this pass returned
	 * non-zero, and read at every inode-root stamp.  The list is the one
	 * object every hammer2_sync_slaves() call of a pass shares, so a
	 * failure in a deferred child reaches its parent's stamp through it.
	 * Reset per pass.
	 */
	int			failed;
	/*
	 * XXX Linux: the keys this pass inserted, replaced or destroyed, read
	 * by the snapshot pass's verify rounds: a round that compares every
	 * inode the root holds and counts none has brought the slave to the
	 * snapshot.  Reset per pass.
	 */
	int			acted;
	/*
	 * XXX Linux: the keys this pass kept: a slave key the source lacks,
	 * kept by the cut rule (kept_cut, below), or on a snapshot pass a
	 * slave chain or inode newer than the snapshot's.  No later round
	 * of this pass replaces them, so the rounds stop.  Reset per pass.
	 */
	int			kept;
	/*
	 * XXX Linux: of those, the slave keys the snapshot lacks, kept by the
	 * cut rule.  Only these stop a verdict of verified: a key the cut
	 * keeps is absent from the snapshot, while a key kept as newer is
	 * present in both, and its tid can be the slave's flush raising an
	 * inode to its newest child over a master inode that lags its own
	 * children on media, which no later snapshot changes.  Reset per pass.
	 */
	int			kept_cut;
	/*
	 * XXX Linux: the entries this pass has scanned, kept until the
	 * pass-end flush with their slave inode chains referenced.  A
	 * mounted PFS's sync descends with FLUSH_INODE_STOP, skips each inode
	 * child it meets and leaves that inode's ONFLUSH set, but pre-clears
	 * ONFLUSH on the indirect blocks and root above it without re-flagging
	 * them (hammer2_flush_core), since upstream's dirty inodes each flush
	 * themselves from the inode down.  This thread's copies have no inode
	 * on the sync queue, so a sync landing mid-pass broke the path from
	 * the root to every subtree copied before it, and the pass-end flush
	 * from the root reached none of them: measured 2026-10-18, 22354
	 * modified chains left after the cluster unmount's sync, the flush
	 * complete in 15 ms with error 0, 22201 chains scrapped unflushed at
	 * the device teardown and the slave 16000 inodes short.  The path
	 * above each kept chain is re-flagged inside the pass-end flush's
	 * transaction, so no sync of this PFS runs between the two, and a
	 * kept chain the flush leaves modified fails the pass.
	 */
	hammer2_deferred_ip_t	*done;
	/*
	 * XXX Linux: the root walks a snapshot pass repeats, 1a of
	 * doc/SYNC_DESIGN.md.  walks is hammer2_sync_walks as the pass began.
	 * The pass sets root_call around its own call on the root, which
	 * records the break that left its scan in root_exit and, at the
	 * deferral cap, the lowest key neither cursor has compared in
	 * root_next, or root_end when neither has one.  The pass then starts
	 * the root's next call at root_beg, or with root_stamp the root's
	 * stamp alone, and root_nfail carries the root's kept and failed keys
	 * across those calls to its rescan note.
	 */
	int			walks;
	int			root_call;
	int			root_exit;
	int			root_end;
	int			root_stamp;
	int			root_nfail;
	hammer2_key_t		root_beg;
	hammer2_key_t		root_next;
	/*
	 * XXX Linux: 1b of doc/SYNC_DESIGN.md.  narrow is set for a verify
	 * round that compares again only the root keys the round before it
	 * acted on, thr->narrow[] by hammer2_sync_narrow_ok(); root_last is
	 * the root call's last key, HAMMER2_KEY_MAX but in such a round; and
	 * root_unclean is set by a root call of the round that ended anywhere
	 * but at the end of both key spaces.  root_cont marks a root call
	 * that goes on with a walk of the root this round already began, a
	 * narrowed key after the first or a resumed segment, which the root
	 * tid gate lets through: the round's first call took the root off
	 * the rescan set and may have stamped it.
	 */
	int			narrow;
	int			root_unclean;
	int			root_cont;
	hammer2_key_t		root_last;
	/*
	 * XXX Linux: lever 2's threshold for this pass's source scans, set by
	 * hammer2_sync_pass_snap() for an eligible pass under sync_prune and 0
	 * on every other pass; see hammer2_chain_lookup_core().  range_skips
	 * counts the times this pass's slave cursor was moved past a record.
	 * Reset per pass.
	 */
	hammer2_tid_t		prune_tid;
	int			range_skips;
} hammer2_deferred_list_t;


#define HAMMER2_SYNCHRO_DEBUG 1

static int hammer2_sync_slaves(hammer2_thread_t *thr, hammer2_inode_t *ip,
				hammer2_key_t inum, hammer2_chain_t *pin,
				hammer2_deferred_list_t *list, int isroot);
#if 0
static void hammer2_update_pfs_status(hammer2_thread_t *thr, uint32_t flags);
				nerror = hammer2_sync_insert(
						thr, &parent, &chain,
						focus->bref.modify_tid,
						idx, focus);
#endif
static int hammer2_sync_insert(hammer2_thread_t *thr,
			hammer2_chain_t **parentp, hammer2_chain_t **chainp,
			hammer2_tid_t modify_tid, int idx,
			hammer2_xop_head_t *xop, hammer2_chain_t *focus);
static int hammer2_sync_destroy(hammer2_thread_t *thr,
			hammer2_chain_t **parentp, hammer2_chain_t **chainp,
			hammer2_tid_t mtid, int idx);
static int hammer2_sync_table_foreign(hammer2_chain_t *chain,
			hammer2_chain_t *focus, hammer2_xop_head_t *xop);
static int hammer2_sync_replace(hammer2_thread_t *thr,
			hammer2_chain_t *parent, hammer2_chain_t *chain,
			hammer2_tid_t mtid, int idx,
			hammer2_xop_head_t *xop, hammer2_chain_t *focus,
			int isroot);

/*
 * XXX Linux: the thread's rescan set, the inodes whose last scan kept or
 * failed a key; see hammer2_thread.rescan.  The set is small and a pass
 * reads every inode key once, so the search is linear.  The thread is the
 * only writer and reader.
 */
static int
hammer2_sync_rescan_find(hammer2_thread_t *thr, hammer2_key_t inum)
{
	int i;

	for (i = 0; i < thr->nrescan; ++i) {
		if (thr->rescan[i] == inum)
			return (i);
	}
	return (-1);
}

/*
 * XXX Linux: 1b of doc/SYNC_DESIGN.md.  A root key a round replaced,
 * inserted, destroyed or deferred goes in the set the round records, once;
 * a full set is a round the next one cannot narrow.
 */
static void
hammer2_sync_narrow_note(hammer2_thread_t *thr, hammer2_key_t key)
{
	int r = thr->narrow_rec;
	int i;

	for (i = 0; i < thr->nnarrow[r]; ++i) {
		if (thr->narrow[r][i] == key)
			return;
	}
	if (thr->nnarrow[r] < HAMMER2_SYNC_NARROW_MAX)
		thr->narrow[r][thr->nnarrow[r]++] = key;
	else
		thr->narrow_over = 1;
}

/*
 * XXX Linux: C_N of 1b, that nothing but this thread writes a root key of
 * the slave element between its rounds: a remote element registered, whose
 * registration refuses every read-write mount and remount of the PFS, with
 * the gate built in.  *genp is the PFS's count of slot detaches, read under
 * the spin the detach raises it under; a detach between two readings is a
 * window in which the gates were open, whatever the slots read after it.
 */
static int
hammer2_sync_narrow_cn(hammer2_thread_t *thr, unsigned int *genp)
{
	hammer2_pfs_t *pmp = thr->pmp;
	int cn;

	hammer2_spin_sh(&pmp->iroot->cluster_spin);
	*genp = pmp->remote_detaches;
	cn = hammer2_remote_has_slot(pmp) && !HAMMER2_CTL_NOROGATE;
	hammer2_spin_unsh(&pmp->iroot->cluster_spin);
#if defined(HAMMER2_LOCKDEBUG)
	if (hammer2_sync_assert_cn)
		cn = 1;
#endif
	return (cn);
}

/*
 * An entry noted by this pass is the next pass's to act on; see
 * hammer2_thread.rescan_noted.
 */
static int
hammer2_sync_rescan_wanted(hammer2_thread_t *thr, hammer2_key_t inum)
{
	int i;

	if (thr->rescan_now)
		return (1);
	i = hammer2_sync_rescan_find(thr, inum);
	return (i >= 0 && thr->rescan_noted[i] != thr->rescan_pass);
}

/*
 * A scan that kept or failed a key puts its inode on the set, or renews
 * its entry with this pass's number; a clean scan takes it off.  A full set
 * asks the next pass to compare every inode.
 */
static void
hammer2_sync_rescan_note(hammer2_thread_t *thr, hammer2_key_t inum, int nfail)
{
	int i;

	i = hammer2_sync_rescan_find(thr, inum);
	if (nfail) {
		if (i >= 0) {
			thr->rescan_noted[i] = thr->rescan_pass;
			return;
		}
		if (thr->nrescan < HAMMER2_SYNC_RESCAN_MAX) {
			thr->rescan_noted[thr->nrescan] = thr->rescan_pass;
			thr->rescan[thr->nrescan++] = inum;
		} else {
			thr->rescan_all = 1;
		}
	} else if (i >= 0) {
		--thr->nrescan;
		thr->rescan[i] = thr->rescan[thr->nrescan];
		thr->rescan_noted[i] = thr->rescan_noted[thr->nrescan];
	}
}

/*
 * XXX Linux: the slave side of a snapshot pass.  Upstream reads the slave's
 * inode chain out of the inode it scans, which holds every element of the
 * cluster; the inode a snapshot pass scans belongs to the snapshot PFS and
 * holds the snapshot's chain alone, so the slave's chain is found under
 * this element by inode number instead, and the PFS root's out of this
 * PFS's root inode.  A chain other than the one the scan deferred means
 * the frontend replaced the inode since, or a later holder gave its number
 * to another file, and the key is left for the next pass, as is one that is
 * gone.  A deleted chain found there is not a replacement: a live pass
 * destroyed the slave's chain while the frontend held the inode, whose
 * cluster still holds it, and hammer2_chain_inode_find() answers from the
 * inode first.  Upstream's deferral repoints the inode to the chain it
 * inserted (hammer2_inode_get() with the element's index); a snapshot
 * pass's deferral builds the snapshot's inode instead, so the element is
 * repointed here, and without it every pass fails the key until the inode
 * leaves memory.  Both chains return locked shared, parent first, as
 * hammer2_inode_chain_and_parent() returns them, or both NULL.  The caller
 * holds no chain of the snapshot's tree across this; see the lock classes
 * in hammer2_os.h.
 */
static hammer2_chain_t *
hammer2_sync_slave_chain(hammer2_thread_t *thr, hammer2_key_t inum,
    hammer2_chain_t *pin, int isroot, hammer2_chain_t **parentp,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *chain = NULL;
	int error, stale = 0, retried = 0;

	*parentp = NULL;
	if (isroot) {
		chain = hammer2_inode_chain_and_parent(pmp->iroot, thr->clindex,
		    parentp, HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
		if (chain == NULL)	/* XXX Linux: as for any inode below */
			list->failed = 1;
		return (chain);
	}
again:
	error = hammer2_chain_inode_find(pmp, NULL, inum, thr->clindex,
	    HAMMER2_LOOKUP_SHARED | HAMMER2_LOOKUP_NODIRECT |
	    HAMMER2_LOOKUP_ALWAYS, parentp, &chain);
	if (chain && (error || (pin && chain != pin))) {
		if (pin && chain != pin) {
			hammer2_inode_t *hip = hammer2_inode_lookup(pmp, inum);

			kprintf("syncsnap: inum %016llx slave chain %p "
			    "is not the deferred %p flags %08x/%08x "
			    "tid %016llx/%016llx held %d\n",
			    (long long)inum, chain, pin, chain->flags,
			    pin->flags, (long long)chain->bref.modify_tid,
			    (long long)pin->bref.modify_tid, hip != NULL);
			if (hip)
				hammer2_inode_drop(hip);
			stale = error == 0 &&
			    (chain->flags & HAMMER2_CHAIN_DELETED);
		}
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
		if (stale && !retried) {
			if (*parentp) {
				hammer2_chain_unlock(*parentp);
				hammer2_chain_drop(*parentp);
				*parentp = NULL;
			}
			retried = 1;
			error = hammer2_inode_repoint_deleted(pmp, inum,
			    thr->clindex, pin);
			kprintf("syncsnap: inum %016llx slave element "
			    "repointed to the deferred %p error %d\n",
			    (long long)inum, pin, error);
			if (error == 0)
				goto again;
		}
	}
	if (chain == NULL) {
		if (*parentp) {
			hammer2_chain_unlock(*parentp);
			hammer2_chain_drop(*parentp);
			*parentp = NULL;
		}
		list->failed = 1;
	}
	return (chain);
}

/*
 * XXX Linux: the fields hammer2_sync_replace() copies onto a PFS root, as
 * one list for the two other places that need the same set: the snapshot
 * the thread takes (hammer2_pfs_snapshot(), so the snapshot's root carries
 * the master's fields and not a new PFS's defaults, which a slave root was
 * being brought to) and the idle test of hammer2_sync_pass_snap().
 * pfs_lsnap_tid is not among them: the arm max-merges it and every snapshot
 * moves it.
 */
void
hammer2_sync_root_meta_copy(hammer2_inode_meta_t *dst,
    const hammer2_inode_meta_t *src)
{
	dst->uflags = src->uflags;
	dst->rmajor = src->rmajor;
	dst->rminor = src->rminor;
	dst->ctime = src->ctime;
	dst->mtime = src->mtime;
	dst->atime = src->atime;
	dst->uid = src->uid;
	dst->gid = src->gid;
	dst->mode = src->mode;
	dst->ncopies = src->ncopies;
	dst->comp_algo = src->comp_algo;
	dst->check_algo = src->check_algo;
	dst->data_quota = src->data_quota;
	dst->inode_quota = src->inode_quota;
}

/*
 * XXX Linux: whether the fields above differ between two root metas.  Out
 * of line, since its copy would otherwise sit on hammer2_sync_pass_snap()'s
 * frame; a lease holder asks it of its root and its replica's.
 */
noinline int
hammer2_sync_root_meta_differs(const hammer2_inode_meta_t *a,
    const hammer2_inode_meta_t *b)
{
	hammer2_inode_meta_t t = *a;

	hammer2_sync_root_meta_copy(&t, b);
	return (bcmp(&t, a, sizeof(t)) != 0);
}

/*
 * Linux: which master a SLAVE was copied from, kept as the birth time of its
 * root, which the pass copies on no other path.  Transaction ids are one
 * volume's: a master made anew on another disk under the lost one's cluster
 * id can give a block the id the lost one's had, and a pass that goes by ids
 * keeps the lost one's block.  A pass verified against another master's root
 * sets it; one of 0 reads it.  Set last, it is on the media with or after
 * all the pass copied, so a cut before it compares by content again.
 */
static uint64_t
hammer2_sync_root_btime(hammer2_thread_t *thr, uint64_t btime)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *chain;
	uint64_t was = 0;

	if (btime)
		hammer2_trans_init(pmp, 0);
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	chain = hammer2_inode_chain(pmp->iroot, thr->clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	hammer2_inode_unlock(pmp->iroot);
	if (chain) {
		if (chain->error == 0)
			was = chain->data->ipdata.meta.btime;
		if (btime && chain->error == 0 &&
		    hammer2_chain_modify(chain, 0, 0, 0) == 0) {
			hammer2_sync_setflush(chain);
			chain->data->ipdata.meta.btime = btime;
		}
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (btime)
		hammer2_trans_done(pmp, 0);
	return (was);
}

/*
 * XXX Linux: the first key above a chain's range, or 0 with *endp set when
 * the range reaches the end of the key space.  A chain's key is aligned to
 * its keybits.
 */
static hammer2_key_t
hammer2_sync_key_after(hammer2_chain_t *chain, int *endp)
{
	hammer2_key_t last;

	if (chain->bref.keybits >= 64)
		last = HAMMER2_KEY_MAX;
	else
		last = chain->bref.key |
		    (((hammer2_key_t)1 << chain->bref.keybits) - 1);
	*endp = (last == HAMMER2_KEY_MAX);
	return (*endp ? 0 : last + 1);
}

/*
 * XXX Linux: where a root scan the deferral cap stopped resumes, 1a of
 * doc/SYNC_DESIGN.md: the lowest key neither cursor has compared.  The cap
 * breaks after the iteration's arm and before either cursor advances, so a
 * cursor whose arm consumed its key resumes above that key's range, one
 * whose arm did not resumes at it, and the destroy arm has already moved
 * the local cursor to its next chain.  A cursor at its end has no key.
 */
static void
hammer2_sync_resume_at(hammer2_deferred_list_t *list, hammer2_chain_t *chain,
    int advance_local, hammer2_chain_t *focus, int advance_xop)
{
	hammer2_key_t k;
	int end;

	list->root_end = 1;
	if (chain) {
		end = 0;
		k = advance_local ? hammer2_sync_key_after(chain, &end) :
		    chain->bref.key;
		if (!end) {
			list->root_next = k;
			list->root_end = 0;
		}
	}
	if (focus) {
		end = 0;
		k = advance_xop ? hammer2_sync_key_after(focus, &end) :
		    focus->bref.key;
		if (!end && (list->root_end || k < list->root_next)) {
			list->root_next = k;
			list->root_end = 0;
		}
	}
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: root scan capped, resume %016llx end %d\n",
		    (long long)list->root_next, list->root_end);
}

/*
 * Linux: holds the data of an inode of a peer's snapshot, which is asked for
 * again at each lock once it has gone.  NULL for a local one.
 */
static hammer2_chain_t *
hammer2_sync_hold_source(hammer2_chain_t *chain)
{
	if (chain == NULL || !hammer2_dev_is_conn(chain->hmp))
		return (NULL);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS |
	    HAMMER2_RESOLVE_SHARED);
	hammer2_chain_ref_hold(chain);
	hammer2_chain_unlock(chain);
	return (chain);
}

/* Linux: what an entry holds of the source, done with at its last scan. */
static void
hammer2_sync_defer_source(hammer2_deferred_ip_t *defer)
{
	hammer2_remote_ahead_end(defer->ahead);
	defer->ahead = NULL;
	if (defer->src)
		hammer2_chain_drop_unhold(defer->src);
	defer->src = NULL;
}

/* Linux: asks a peer ahead for the small files next on the list. */
static void
hammer2_sync_ahead(hammer2_deferred_list_t *list)
{
	hammer2_deferred_ip_t *defer = list->base->next;
	int i;

	for (i = 0; i < 32 && defer; ++i, defer = defer->next) {
		if (defer->src && !defer->asked)
			defer->ahead = hammer2_remote_ahead(defer->ip,
			    list->prune_tid, defer->pin->bref.modify_tid);
		defer->asked = 1;
	}
}

/* Release a deferral of either kind. */
static void
hammer2_sync_defer_free(hammer2_deferred_ip_t *defer)
{
	hammer2_sync_defer_source(defer);	/* Linux */
	if (defer->ip)
		hammer2_inode_drop(defer->ip);
	if (defer->pin)
		hammer2_chain_drop(defer->pin);
	/* XXX Linux: kfree(defer, M_HAMMER2) */
	hfree(defer, M_HAMMER2, sizeof(*defer));
}

/*
 * XXX Linux: a deferral this pass is finished with moves to the done list
 * for the pass-end flush's re-flag, its inode dropped and its slave chain
 * kept referenced; see hammer2_deferred_list.done.
 */
static void
hammer2_sync_defer_done(hammer2_deferred_list_t *list,
    hammer2_deferred_ip_t *defer)
{
	hammer2_sync_defer_source(defer);	/* Linux */
	if (defer->ip) {
		hammer2_inode_drop(defer->ip);
		defer->ip = NULL;
	}
	defer->next = list->done;
	list->done = defer;
}


/*
 * XXX Linux: re-flag the path from each kept slave inode chain to the volume
 * root; run inside the pass-end flush's transaction.  The chain is locked so
 * its parent pointer is stable for the walk, as the arms hold theirs.  The
 * done list is left for hammer2_sync_done_release() after the flush.
 */
static void
hammer2_sync_reflag(hammer2_deferred_list_t *list)
{
	hammer2_deferred_ip_t *defer;
	int n = 0;

	for (defer = list->done; defer != NULL; defer = defer->next) {
		if (defer->pin) {
			hammer2_chain_lock(defer->pin, HAMMER2_RESOLVE_NEVER);
			hammer2_sync_setflush(defer->pin);
			hammer2_chain_unlock(defer->pin);
			++n;
		}
	}
	if (n && (hammer2_debug & 0x8000))
		kprintf("sync_flush: reflagged %d inode path(s)\n", n);
}

/*
 * XXX Linux: release the done list after the pass-end flush, outside its
 * transaction, and count the kept chains still modified: every deferred
 * inode's, one deferred only for a rescan included.  The verify rounds
 * read the slave's chains in memory, not its media, and the flush returns
 * only the errors of writes it made, so a flush that never descended to
 * its pins returns success: with the re-flag before an interposed sync,
 * the flush reported error 0 with 60423 chains modified, the next round
 * verified, and the teardown scrapped 60582
 * (cluster-run-20261112-022618.klog:83537-83575).  A kept chain still
 * modified fails the flush instead, while each pin is attached under the
 * element root the flush descends from.  A pin a frontend write replaced
 * or detached, or modified again after the flush (normal transactions do
 * not interlock with ISFLUSH), counts too and fails a pass that wrote its
 * copy; the next pass takes a new snapshot and does the work again, so a
 * frontend rewriting the same inodes keeps every pass failing.  The drops
 * follow the transaction, so a drop's flush is not the one reported: a
 * pin's last drop with no parent flushes the chain TOP|ALL with no
 * transaction when it has children, and clears MODIFIED unwritten when it
 * has none (hammer2_chain_lastdrop()).
 */
static int
hammer2_sync_done_release(hammer2_deferred_list_t *list)
{
	hammer2_deferred_ip_t *defer;
	int n = 0;

	while ((defer = list->done) != NULL) {
		list->done = defer->next;
		if (defer->pin) {
			hammer2_chain_lock(defer->pin, HAMMER2_RESOLVE_NEVER);
			if (defer->pin->flags & HAMMER2_CHAIN_MODIFIED)
				++n;
			hammer2_chain_unlock(defer->pin);
		}
		hammer2_sync_defer_free(defer);
	}
	return (n);
}

/****************************************************************************
 *			    HAMMER2 SYNC THREADS 			    *
 ****************************************************************************/
static int h2dbg_setflush_walks;	/* XXX Linux */
static int h2dbg_setflush_inode_tail;	/* XXX Linux */

/*
 * XXX Linux: make a change the sync thread made visible to the flusher.
 * hammer2_chain_setflush() stops at the first inode chain, because a
 * frontend change reaches the flusher through its hammer2_inode, whose
 * flush bridges the inode chain to its parent; see
 * hammer2_xop_inode_flush().  This thread changes chains directly and
 * puts no inode on the sync queue, so nothing bridged them: the path from
 * the slave's PFS root down to its changes was never flagged, and the
 * final flush of an unmount, FLUSH_ALL included, never reached them and
 * the unmount scrapped them unwritten.  This flags the whole path to the
 * volume root, inode boundaries included.  The chain is held exclusively,
 * so its parent is stable, and the handoff up the path is
 * hammer2_chain_setflush()'s.
 *
 * A mounted PFS's own sync stops at inode boundaries whatever the flags,
 * so the slave's changes reach media when the PFS is no longer mounted or
 * its device is torn down.  A crash before then loses only work the next
 * pass redoes, the slave being compared with its masters by modify_tid.
 *
 * XXX Linux: idle-pass cost is not established by the old gate readings.
 * The gate below follows an unconditional re-mark of this same root, so it
 * cannot distinguish an idle pass from one with dirty descendants.  A
 * 2026-10-16 KASAN run saw root flags 00046102 before marking on idle
 * passes, then 00046302 and a flush decision; the active pass read
 * 000c6343 before marking.  This is a comparison from one debug-enabled
 * run, not a controlled cost measurement.  See the verification record.
 */
static int h2dbg_setflush_walks;	/* XXX Linux */
static int h2dbg_setflush_inode_tail;	/* XXX Linux */

void
hammer2_sync_setflush(hammer2_chain_t *chain)
{
	hammer2_chain_t *parent;

	hammer2_spin_sh(&chain->core.spin);
	for (;;) {
		atomic_set_int(&chain->flags, HAMMER2_CHAIN_ONFLUSH);
		parent = chain->parent;
		/*
		 * XXX Linux: how far the walk got, and on which type it stopped.
		 * Measured 2026-10-13: the element root the flush helper tests
		 * reads `not flagged (00046102)` on every pass, so this walk is
		 * not reaching it.  The count says whether it stopped at the
		 * first inode -- which is what the carried
		 * hammer2_chain_setflush() does, and why this helper exists --
		 * or at a NULL parent, which is a different defect.
		 */
		if (parent == NULL) {
			/*
			 * XXX Linux: the volume chain is the walk's proper end
			 * and not a stop worth a line: printed for every copied
			 * chain it made 104272 lines in one run, a console
			 * flood that measured itself (2026-10-18).
			 */
			if ((hammer2_debug & 0x8000) &&
			    chain->bref.type != HAMMER2_BREF_TYPE_VOLUME)
				kprintf("sync_setflush: stopped at %016llx/%d type %d "
				    "(NULL parent)\n",
				    (long long)chain->bref.key, chain->bref.keybits,
				    chain->bref.type);
			break;
		}
		hammer2_spin_sh(&parent->core.spin);
		hammer2_chain_flush_note(parent, chain);
		hammer2_spin_unsh(&chain->core.spin);
		chain = parent;
	}
	if (hammer2_debug & 0x8000) {
		atomic_add_int(&h2dbg_setflush_walks, 1);
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE &&
		    chain->parent != NULL)
			atomic_add_int(&h2dbg_setflush_inode_tail, 1);
	}
	hammer2_spin_unsh(&chain->core.spin);
}

/*
 * XXX Linux: write what a pass copied.  A mounted PFS's sync clears
 * ONFLUSH on its way down and stops at each child inode, leaving that
 * inode's subtree to the inode's own flush, and the chains this thread
 * changes have no inode on the sync queue to do it.  So the first sync
 * after a pass erased the path hammer2_sync_setflush() had flagged and
 * the copies stayed in memory until an unmount scrapped them.  The thread
 * flushes its own element instead, from the slave's PFS root down through
 * every inode, in a flush transaction taken in the order
 * hammer2_vfs_sync_pmp() takes it, and flags the root's parent so the next
 * flush of the device writes the volume header.
 *
 * The flush is unconditional.  The root's own flags cannot gate it: a
 * mounted PFS's sync clears the root's ONFLUSH on its way down, so a test
 * before the re-mark skipped the flush on the pass that needed it, and a
 * test after the re-mark reads the bit the walk just set.  Measured on the
 * kernel of record, an idle pass's flush takes 0.03 ms median, 0.05 ms p90,
 * from the root-before print to the completed one, against a 5.12 s pass
 * cadence; an earlier 0.94 ms reading priced two more prints inside that
 * window.  hammer2_vfs_sync_pmp() spends the same flush every sync interval
 * for the same reason.  DEFER(an idle pass's flush measured above a tenth of the cadence):
 * a per-pass count of actions and stamps, read here, proved to cover every
 * mutation the pass can make.
 */
#if defined(HAMMER2_LOCKDEBUG)
/*
 * XXX Linux: the debug build's knob sync_interflush, set to 1 or 2, runs
 * the flush a mounted PFS's sync runs on the root, FLUSH_INODE_STOP in a
 * flush transaction of its own, after a pass that kept chains has finished
 * its scan and before the pass-end flush's transaction, where an unmount's
 * sync landed when the re-flag ran outside it.  2 runs the re-flag first,
 * as it ran then and in place of the flush's own, and is the control: its
 * pass-end flush must leave the kept chains modified.  The knob waits for
 * a pass that kept chains while the PFS is mounted, since
 * FLUSH_INODE_STOP stops at an inode only under a
 * mount (hammer2_flush_core()) and an unmount clears pmp->mp before the
 * teardown's last pass ends, and clears itself once spent.
 */
static int
hammer2_sync_interflush_run(hammer2_thread_t *thr,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *chain;
	int mode = hammer2_sync_interflush;
	int error = 0;

	if (mode != 1 && mode != 2)
		return (0);
	if (list->done == NULL || pmp->mp == NULL)
		return (0);
	WRITE_ONCE(hammer2_sync_interflush, 0);
	if (mode == 2)
		hammer2_sync_reflag(list);
	hammer2_trans_init(pmp, HAMMER2_TRANS_ISFLUSH);
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	chain = hammer2_inode_chain(pmp->iroot, thr->clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	hammer2_inode_unlock(pmp->iroot);
	if (chain) {
		error = hammer2_flush(chain, HAMMER2_FLUSH_TOP |
		    HAMMER2_FLUSH_INODE_STOP | HAMMER2_FLUSH_FSSYNC);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	hammer2_trans_done(pmp, HAMMER2_TRANS_ISFLUSH);
	kprintf("sync_interflush: clindex %d mode %d chain %d error %08x\n",
	    thr->clindex, mode, chain != NULL, error);
	return (mode == 2);
}
#endif

static int
hammer2_sync_flush(hammer2_thread_t *thr, hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *chain;
	int error = 0;
	int n, reflagged = 0;

#if defined(HAMMER2_LOCKDEBUG)
	reflagged = hammer2_sync_interflush_run(thr, list);
#endif
	/*
	 * XXX Linux: the re-flag runs inside the transaction.  Outside it an
	 * unmount's sync took the flush transaction between the re-flag and
	 * this one, cleared ONFLUSH from the indirect blocks on its way down
	 * to the kept inodes it stops at, and this flush then skipped the
	 * top indirect block: 11039 kept inode chains of 11039 left modified
	 * with the path's first gap one level above each
	 * (cluster-run-20261112-013415.klog:62238-62313), 42280 chains
	 * scrapped at the teardown (:63379).  hammer2_trans_init() admits
	 * one flush transaction per PFS at a time, so no flush of this PFS
	 * runs between the two.  A flush through another PFS of the device,
	 * the super-root's or the volume's, reaches this element only once
	 * pmp->mp is cleared, and then writes past the inodes rather than
	 * stopping at them.
	 */
	hammer2_trans_init(pmp, HAMMER2_TRANS_ISFLUSH);
	if (!reflagged)		/* the knob's control re-flagged before */
		hammer2_sync_reflag(list);	/* XXX Linux: see hammer2_deferred_list.done */
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	chain = hammer2_inode_chain(pmp->iroot, thr->clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	hammer2_inode_unlock(pmp->iroot);
	if (chain) {
		if (hammer2_debug & 0x8000)
			kprintf("sync_flush: clindex %d root-before %08x\n",
			    thr->clindex, chain->flags);
		hammer2_sync_setflush(chain);
		/*
		 * XXX Linux: the return value was DISCARDED, so a flush
		 * that wrote nothing was indistinguishable from one that
		 * wrote everything. That is the shape of the 2026-10-13
		 * loss: the thread copied 3873 inodes into the slave's
		 * element, flagged the path, ran this flush at the end of
		 * the pass, and the slave's media held 801 of them. With
		 * the error thrown away there was nothing to read.
		 *
		 * Read and report it. The caller prints it and does NOT
		 * retry the pass, so this alone turns a silent failure
		 * into a visible one rather than repairing it.
		 */
		error = hammer2_flush(chain, HAMMER2_FLUSH_TOP |
		    HAMMER2_FLUSH_ALL | HAMMER2_FLUSH_FSSYNC);
		if (hammer2_debug & 0x8000)
			kprintf("sync_flush: clindex %d completed flags %08x error %08x modified %d\n",
			    thr->clindex, chain->flags, error, hammer2_count(hammer2_count_chain_modified));
		if (error) {
			kprintf("sync_flush: clindex %d chain %p "
			    "flush error %08x\n",
			    thr->clindex, chain, error);
		} else {
			/*
			 * XXX Linux: keep the element's slot at the root this
			 * flush wrote, as hammer2_xop_inode_flush() does for a
			 * frontend flush.  A snapshot copies the slot, and when
			 * only this thread writes the element (a slave over the
			 * wire) no other flush refreshes it, so a target would
			 * name an older root.  Not on a failed flush, whose
			 * blockset may name blocks never written.
			 */
			hammer2_spin_ex(&pmp->blockset_spin);
			pmp->pfs_iroot_blocksets[thr->clindex] =
			    chain->data->ipdata.u.blockset;
			hammer2_spin_unex(&pmp->blockset_spin);
		}
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	} else if (hammer2_debug & 0x8000) {
		kprintf("sync_flush: clindex %d no element chain\n",
		    thr->clindex);
	}
	hammer2_trans_done(pmp, HAMMER2_TRANS_ISFLUSH);
	n = hammer2_sync_done_release(list);
	if (n) {
		kprintf("sync_flush: clindex %d %d kept chain(s) left modified\n",
		    thr->clindex, n);
		if (error == 0)
			error = HAMMER2_ERROR_EIO;
	}

	return (error);
}

/*
 * XXX Linux: one synchronization pass over this thread's element: the
 * root scan, the deferred directories drained bottom-up, the flush.  The
 * body is upstream's loop from hammer2_primary_sync_thread(), moved here
 * so the live pass and the snapshot pass share it; snap_pmp is NULL for
 * the live pass and the snapshot's PFS otherwise, in which case every
 * hammer2_sync_slaves() call reads from the snapshot's tree.
 */
static int
hammer2_sync_pass(hammer2_thread_t *thr, hammer2_pfs_t *snap_pmp,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_deferred_ip_t *defer;
	int error;
	int ferror;		/* XXX Linux: the write-back's own result */
	int walks;		/* XXX Linux: see hammer2_deferred_list.walks */
	int k, nk;		/* XXX Linux: see hammer2_deferred_list.narrow */
	int stop;
	hammer2_key_t kbeg, klast;
	int ranges0;		/* XXX Linux: hammer2_prune_ranges at the start */

	if (hammer2_debug & 0x8000)
		kprintf("sync_slaves pfs %s clindex %d\n",
			pmp->pfs_names[thr->clindex], thr->clindex);
	hammer2_own_end(pmp);			/* Linux */
	hammer2_trans_init(pmp, 0);

	hammer2_inode_ref(pmp->iroot);
	list->failed = 0;	/* XXX Linux */
	list->acted = 0;	/* XXX Linux */
	list->kept = 0;		/* XXX Linux */
	list->kept_cut = 0;	/* XXX Linux */
	list->range_skips = 0;	/* XXX Linux */
	ranges0 = READ_ONCE(hammer2_prune_ranges);
	/*
	 * XXX Linux: a rescan set that overflowed asks this pass to compare
	 * every inode, and an entry this pass notes is the next one's; see
	 * hammer2_thread.rescan.
	 */
	++thr->rescan_pass;
#if defined(HAMMER2_LOCKDEBUG)
	if (hammer2_sync_force_rescan > 0) {	/* XXX Linux */
		--hammer2_sync_force_rescan;
		thr->rescan_all = 1;
	}
#endif
	thr->rescan_now = thr->rescan_all;
	thr->rescan_all = 0;
	thr->rescan_upto = 0;
	if (thr->rescan_now && (hammer2_debug & 0x8000))
		kprintf("syncthr: rescan all clindex %d\n", thr->clindex);
	/*
	 * XXX Linux: 1a of doc/SYNC_DESIGN.md.  On a snapshot pass the root
	 * rescan after the drain is replaced: a root scan that reached the end
	 * of both key spaces is followed by the root's stamp alone, and one
	 * the deferral cap stopped, rescan_now or not, is resumed from the
	 * lowest key neither cursor compared.  The live pass, whose master
	 * moves between the calls, keeps the carried rescan.
	 */
	walks = (snap_pmp != NULL && list->walks);
	/*
	 * XXX Linux: 1b, see hammer2_deferred_list.narrow.  A narrowed round
	 * runs the root's scan once per key the round before it acted on,
	 * from that key to that key, each with its own deferral drain; any
	 * other round runs it once over the whole key space.
	 */
	if (!walks)
		list->narrow = 0;
	nk = list->narrow ? thr->nnarrow[!thr->narrow_rec] : 1;
	list->root_unclean = 0;
	error = 0;
	stop = 0;
	k = 0;

next_key:	/* XXX Linux: 1b */
	kbeg = list->narrow ? thr->narrow[!thr->narrow_rec][k] :
	    list->slice ? thr->audit_key : HAMMER2_KEY_MIN;
	klast = list->narrow ? kbeg : HAMMER2_KEY_MAX;
	list->root_beg = kbeg;
	list->root_last = klast;
	list->root_stamp = 0;
	list->root_cont = (k > 0);
	if (k == 0)
		list->root_nfail = 0;	/* XXX Linux: the root's across its keys */

	for (;;) {
		int didbreak = 0;
		/* XXX lock synchronize pmp->modify_tid */
		if (!walks)
			list->root_nfail = 0;	/* XXX Linux */
		list->root_call = 1;		/* XXX Linux */
		error = hammer2_sync_slaves(thr,
		    snap_pmp ? snap_pmp->iroot : pmp->iroot, 0, NULL, list, 1);
		list->root_call = 0;		/* XXX Linux */
		list->root_beg = kbeg;
		list->root_stamp = 0;
		list->root_cont = (k > 0);
		if (hammer2_debug & 0x8000) {
			kprintf("sync_slaves error %d defer %p\n",
				error, list->base);
		}
		if (error != HAMMER2_ERROR_EAGAIN)
			break;
		while ((defer = list->base) != NULL) {
			/*
			 * XXX Linux: in a failing pass a deferred directory's
			 * children stay unstamped, so its rescan would defer
			 * them again and keep it at the head of the list.
			 * Each entry is scanned once; see the pass-end break
			 * below for the root's half of the same loop.
			 */
			if (list->failed && defer->scanned) {
				--list->count;
				list->base = defer->next;
				hammer2_sync_defer_done(list, defer);
				continue;
			}
			defer->scanned = 1;
			if (!list->failed)	/* Linux */
				hammer2_sync_ahead(list);
			list->ahead = defer->ahead;
			defer->ahead = NULL;
			defer->asked = 1;
			error = hammer2_sync_slaves(thr, defer->ip,
			    defer->inum, defer->pin, list,
			    (defer->ip == pmp->iroot));
			hammer2_remote_ahead_end(list->ahead);	/* not scanned */
			list->ahead = NULL;
			if (error &&
			    error != HAMMER2_ERROR_EAGAIN &&
			    error != HAMMER2_ERROR_ENOENT) {
				break;
			}
			if (hammer2_thr_break(thr)) {
				didbreak = 1;
				break;
			}

			/*
			 * If no additional defers occurred we can
			 * remove this one, otherwise keep it on
			 * the list and retry once the additional
			 * defers have completed.
			 */
			if (defer == list->base) {
				--list->count;
				list->base = defer->next;
				hammer2_sync_defer_done(list, defer);
				defer = NULL;	/* safety */
			}
		}

		/*
		 * If the thread is being remastered, frozen, or
		 * stopped, clean up any left-over deferals.
		 */
		if (didbreak ||
		    (error && error != HAMMER2_ERROR_EAGAIN)) {
			kprintf("didbreak\n");
			while ((defer = list->base) != NULL) {
				--list->count;
				list->base = defer->next;
				hammer2_sync_defer_done(list, defer);
			}
			if (error == 0 || error == HAMMER2_ERROR_EAGAIN)
				error = HAMMER2_ERROR_EINPROGRESS;
			stop = 1;
			break;
		}

		/*
		 * XXX Linux: a failed key withheld every stamp of this
		 * pass, so a root rescan finds the deferred directories
		 * still differing and defers them again: measured as 4492
		 * rescans in 760 s before the thread blocked
		 * (cluster-hang-20261016-074222).  The deferrals were
		 * drained once above; the pass ends here and the next one
		 * retries the key, which is what the withheld stamp is for.
		 */
		if (list->failed) {
			error = 0;
			stop = 1;
			break;
		}

		/*
		 * XXX Linux: 1a, see above.  A scan that ended at the end of
		 * both key spaces, or at the cap with neither cursor holding a
		 * key, is followed by the stamp alone; one the cap stopped
		 * before that, by the rest of it.  Any other end keeps the
		 * carried rescan from the first key.
		 */
		if (walks) {
			if (list->root_exit == 3 && !list->root_end) {
				list->root_beg = list->root_next;
				list->root_cont = 1;
			} else if (list->root_exit == 1 || list->root_exit == 3)
				list->root_stamp = 1;
		}
	}
	if (!stop && error == 0 && !list->failed && ++k < nk)
		goto next_key;		/* XXX Linux: 1b */
	list->root_last = HAMMER2_KEY_MAX;

	/*
	 * XXX Linux: a root scan that fails breaks the loop above before
	 * its deferrals are drained, and the list is the thread's, so they
	 * reached the next pass.  Their inodes are this pass's source, under
	 * the snapshot form the snapshot PFS's, freed when the pass deletes
	 * it: the next pass's drain allocated an XOP on that freed pmp
	 * (wire-run-20261026-105103, a scanall feed refused).  The next
	 * pass's root scan defers them again.
	 */
	while ((defer = list->base) != NULL) {
		--list->count;
		list->base = defer->next;
		hammer2_sync_defer_done(list, defer);
	}
	hammer2_inode_drop(pmp->iroot);
	hammer2_trans_done(pmp, 0);
	/*
	 * XXX Linux: the write-back's own error was discarded, so a pass
	 * whose copies never reached media looked exactly like one that
	 * wrote them. Read it: the flush is what carries what the scan
	 * copied, and a failure here means the scan's stamps were set
	 * against a slave that did not receive them. Reported through the
	 * same path as a scan error, which the loop above treats as a
	 * pass to retry rather than one that succeeded.
	 */
	ferror = hammer2_sync_flush(thr, list);
	if (ferror && error == 0)
		error = ferror;

	/*
	 * XXX Linux: lever 2's scope (doc/SYNC_DESIGN.md, the amendment's item
	 * 8), printed by every pass of every kind: the range records returned
	 * module-wide while it ran, which only a pruned snapshot pass may
	 * move, and the times its own slave cursor skipped one.
	 */
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: ranges clindex %d %s fed %d skipped %d "
		    "total %d\n", thr->clindex, snap_pmp ? "snapshot" : "live",
		    READ_ONCE(hammer2_prune_ranges) - ranges0,
		    list->range_skips, READ_ONCE(hammer2_prune_ranges));
	return (error);
}

/*
 * XXX Linux: a pass that reads a snapshot of the master element rather
 * than the live master.  The source element is the one the root's quorum
 * focus names; without one the live pass runs, which finds the same and
 * copies nothing.  The snapshot is a PFS of its own under the super-root of
 * that element's device, named for this element with a suffix, taken by
 * the ioctl's own code with the PFS flush in place of hammer2_sync(), and
 * deleted after the pass's flush.  One left by a crash is deleted before
 * the new one is taken.  hammer2_mntlk is tried, never waited for: an
 * unmount holds it while it waits for this thread to stop.  The scan reads
 * the snapshot through its PFS root inode and, for each directory it
 * defers, an inode of the snapshot PFS made from the scan's cluster, so the
 * source side is upstream's ipcluster and scanall XOPs unchanged and only
 * the slave side is found differently.  See doc/SYNC_DESIGN.md.
 *
 * The pass is skipped while the master has not changed since the last
 * verified one: the master root's flushed blockset and the root fields the
 * PFSROOT arm copies are compared with the snapshot's that verified
 * (hammer2_thread.last_blockset).  An idle master whose root tid still
 * differs from the slave root's, which is every master once after a
 * snapshot, since the snapshot writes its root, gets the live pass once:
 * its root scan is one level, inode by inode and by tid, and its PFSROOT
 * arm copies the live root's fields and stamps the slave root with the live
 * tid, which is the condition under which hammer2_cluster_check() serves
 * the slave.
 *
 * A pass that acted is run again against the same snapshot, the root pushed
 * onto the rescan set so the tid gate cannot pass it, until a round acts on
 * nothing or HAMMER2_SYNC_VERIFY_ROUNDS have run; a pass whose last round
 * acted on nothing and failed nothing is verified.  Before the first pass
 * after a verified one the slave element is snapshotted too,
 * <name>.h2sync-tgt on its own device, deleted when a pass verifies and
 * kept across a failed or interrupted pass, a crash and an unmount: the
 * last known-good slave, by the primitives the port has.
 * DEFER(a consumer that reads a slave element directly, a static mount or a standalone slave mount):
 * the design note's fork-and-swap of a live target is not built.  No tree
 * swaps a cluster element's root under a live mount, and nothing in this
 * port reads a slave element's mixed state: the cluster mount serves reads
 * from the master and a lone SLAVE label is refused at mount, so the slave
 * is written in place and this snapshot is what a failed pass leaves intact.
 */
#define HAMMER2_SYNC_VERIFY_ROUNDS	3

/*
 * XXX Linux: whether the round after this one may be narrowed, 1b of
 * doc/SYNC_DESIGN.md: under sync_walks, with no pass comparing every inode,
 * every root call of this round ended at the end of both key spaces,
 * nothing failed, the round's keys fitted and there were some, the rescan
 * set holds nothing but the snapshot root the rounds put there, and C_N
 * held at the pass's start and holds now with no detach between.  *whyp
 * names the first that does not.
 */
static int
hammer2_sync_narrow_ok(hammer2_thread_t *thr, hammer2_deferred_list_t *list,
    hammer2_key_t rinum, int cn0, unsigned int gen0, const char **whyp)
{
	unsigned int gen;
	int i;

	*whyp = NULL;
	if (!list->walks)
		*whyp = "walks";
	else if (thr->rescan_now || thr->rescan_all)
		*whyp = "rescan all";
	else if (list->root_unclean)
		*whyp = "root unclean";
	else if (list->failed)
		*whyp = "failed";
	else if (thr->narrow_over)
		*whyp = "keys over";
	else if (thr->nnarrow[thr->narrow_rec] == 0)
		*whyp = "no keys";
	else if (!cn0 || !hammer2_sync_narrow_cn(thr, &gen))
		*whyp = "no C_N";
	else if (gen != gen0)
		*whyp = "detached";
	for (i = 0; *whyp == NULL && i < thr->nrescan; ++i) {
		if (thr->rescan[i] != rinum)
			*whyp = "rescan set";
	}
	return (*whyp == NULL);
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: spends sync_veto_hook when it holds a value from lo to hi, and
 * says so in the log.  Returns the value spent, or 0.
 */
int
hammer2_veto_hook_take(int lo, int hi, int clindex)
{
	int v;

	v = READ_ONCE(hammer2_sync_veto_hook);
	if (v < lo || v > hi || cmpxchg(&hammer2_sync_veto_hook, v, 0) != v)
		return (0);
	kprintf("syncsnap: hook %d clindex %d\n", v, clindex);
	return (v);
}

/*
 * Linux: item 10's writer, a create held where it calls this when the
 * hook is its own, long enough for a pass to take its snapshot.
 */
void
hammer2_veto_hook_writer(int hook)
{
	if (!hammer2_veto_hook_take(hook, hook, -1))
		return;
	kprintf("syncsnap: veto writer %d held\n", hook);
	schedule_timeout_uninterruptible(
	    msecs_to_jiffies(HAMMER2_VETO_HOOK_HOLD_MS));
	kprintf("syncsnap: veto writer %d released\n", hook);
}

/*
 * XXX Linux: sync_narrow_alter, see hammer2_vfsops.c.  The detach count is
 * raised as hammer2_remote_detach() raises it, and the slave inode with the
 * highest key outside the narrowed round's keys is destroyed through the
 * scan's own helper, under a transaction of its own.
 */
static void
hammer2_sync_narrow_alter_key(hammer2_thread_t *thr,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *parent, *pparent, *chain;
	hammer2_key_t key_next, key = 0;
	int r = thr->narrow_rec;
	int error = 0, found = 0, i;

	hammer2_spin_ex(&pmp->iroot->cluster_spin);
	++pmp->remote_detaches;
	hammer2_spin_unex(&pmp->iroot->cluster_spin);

	hammer2_trans_init(pmp, 0);
	parent = hammer2_sync_slave_chain(thr, 0, NULL, 1, &pparent, list);
	if (pparent) {
		hammer2_chain_unlock(pparent);
		hammer2_chain_drop(pparent);
	}
	if (parent == NULL)
		goto done;
	chain = hammer2_chain_lookup(&parent, &key_next, HAMMER2_KEY_MIN,
	    HAMMER2_KEY_MAX, &error, HAMMER2_LOOKUP_SHARED |
	    HAMMER2_LOOKUP_NODIRECT | HAMMER2_LOOKUP_NODATA);
	while (chain) {
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
			for (i = 0; i < thr->nnarrow[r]; ++i) {
				if (thr->narrow[r][i] == chain->bref.key)
					break;
			}
			if (i == thr->nnarrow[r]) {
				key = chain->bref.key;
				found = 1;
			}
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    HAMMER2_KEY_MAX, &error, HAMMER2_LOOKUP_SHARED |
		    HAMMER2_LOOKUP_NODIRECT | HAMMER2_LOOKUP_NODATA);
	}
	/* the walk leaves parent on the deepest indirect block it read */
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	parent = NULL;
	if (found) {
		parent = hammer2_sync_slave_chain(thr, 0, NULL, 1, &pparent,
		    list);
		if (pparent) {
			hammer2_chain_unlock(pparent);
			hammer2_chain_drop(pparent);
		}
	}
	if (found && parent) {
		chain = hammer2_chain_lookup(&parent, &key_next, key, key,
		    &error, HAMMER2_LOOKUP_SHARED | HAMMER2_LOOKUP_NODIRECT |
		    HAMMER2_LOOKUP_NODATA);
		if (chain)
			error = hammer2_sync_destroy(thr, &parent, &chain, 0,
			    thr->clindex);
		kprintf("syncsnap: narrow alter destroyed %016llx error %d\n",
		    (long long)key, error);
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
done:
	hammer2_trans_done(pmp, 0);
}

/*
 * XXX Linux: sync_prune_alter, see hammer2_vfsops.c.  One slave inode
 * keyed inside the first range record over inodes the root scan skipped
 * is destroyed through the scan's own helper, under a transaction of its
 * own: a difference no pruned round can see.  An inode the frontend holds
 * in memory is passed over, since its cluster keeps the destroyed chain
 * for this element and hammer2_chain_inode_find() returns that chain
 * ahead of the media's.  sync_prune_alter_held takes the first inode the
 * frontend does hold instead, the state the live pass's sweep leaves.  With
 * sync_prune_alter_raise the inode is modified at a fresh tid instead, as
 * the slave's flush raises a chain over a master chain lagging its
 * children: newer than the snapshot's, and no difference a copy settles.
 * The raise is then written by the pass's own flush, since it models a
 * chain the slave's flush wrote: left modified, the chain sits under no
 * inode in memory, no later flush of the mounted element reaches it, and
 * the capture's count leg vetoes every pass until the unmount.
 */
static void
hammer2_sync_prune_alter_key(hammer2_thread_t *thr,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_chain_t *parent, *pparent, *chain;
	hammer2_inode_t *ip;
	hammer2_key_t key_next, rkey = 0;
	hammer2_tid_t rtid = 0;
	int error = 0, cached = 0, raised = 0;

	hammer2_trans_init(pmp, 0);
	parent = hammer2_sync_slave_chain(thr, 0, NULL, 1, &pparent, list);
	if (pparent) {
		hammer2_chain_unlock(pparent);
		hammer2_chain_drop(pparent);
	}
	chain = NULL;
	if (parent)
		chain = hammer2_chain_lookup(&parent, &key_next,
		    thr->dbg_range_beg, thr->dbg_range_end, &error,
		    HAMMER2_LOOKUP_NODIRECT | HAMMER2_LOOKUP_NODATA);
	while (chain) {
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
			ip = hammer2_inode_lookup(pmp, chain->bref.key);
			if (ip)
				hammer2_inode_drop(ip);
			if ((ip != NULL) ==
			    (READ_ONCE(hammer2_sync_prune_alter_held) != 0))
				break;
			++cached;
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    thr->dbg_range_end, &error,
		    HAMMER2_LOOKUP_NODIRECT | HAMMER2_LOOKUP_NODATA);
	}
	if (chain && READ_ONCE(hammer2_sync_prune_alter_raise)) {
		error = hammer2_chain_modify(chain, hammer2_trans_sub(pmp), 0, 0);
		if (error == 0)
			hammer2_sync_setflush(chain);	/* as a copy is */
		raised = 1;
		rkey = chain->bref.key;
		rtid = chain->bref.modify_tid;
	} else if (chain) {
		key_next = chain->bref.key;
		error = hammer2_sync_destroy(thr, &parent, &chain, 0,
		    thr->clindex);
		kprintf("syncsnap: prune alter destroyed %016llx in %016llx-%016llx error %d cached %d\n",
		    (long long)key_next, (long long)thr->dbg_range_beg,
		    (long long)thr->dbg_range_end, error, cached);
	} else {
		kprintf("syncsnap: prune alter found no inode in %016llx-%016llx error %d cached %d\n",
		    (long long)thr->dbg_range_beg,
		    (long long)thr->dbg_range_end, error, cached);
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_trans_done(pmp, 0);
	if (raised) {
		if (error == 0)
			error = hammer2_sync_flush(thr, list);
		kprintf("syncsnap: prune alter raised %016llx in %016llx-%016llx tid %016llx error %d cached %d\n",
		    (long long)rkey, (long long)thr->dbg_range_beg,
		    (long long)thr->dbg_range_end, (long long)rtid, error,
		    cached);
	}
}
#endif

/*
 * XXX Linux: whether the element's device is under so many sixteenths of
 * its reserve.  Upstream's pass asks nothing: a slave whose device is
 * smaller than its master's, or shared, was filled to the last block, the
 * reserve with it, and then no PFS of the device could commit or remove
 * anything, while every pass that failed there took a few blocks more.
 * Root's writes stop at eight sixteenths, a lease holder's by its replica's
 * room as well, so a pass copies what was admitted down to six.  Under that
 * it still carries removals and changes other than data, to four, where
 * removals by hand stop (hammer2_remove_refused()), and under five it does
 * not start.  A rollback puts back what was admitted once, so all of it goes
 * down to four; what it replaced is a bulkfree's to return.  SMP races ok.
 */
static int
hammer2_sync_noroom(hammer2_thread_t *thr, int sixteenths)
{
	hammer2_dev_t *hmp = thr->pmp->pfs_hmps[thr->clindex];
	hammer2_off_t free;

	if (hmp == NULL)
		return (0);
	free = hammer2_dev_free(hmp);
	if (free >= hmp->free_reserved / 16 * (thr->p3 == 2 ? 4 : sixteenths))
		return (0);
	pr_warn_ratelimited("hammer2: sync: clindex %d has %llu MiB free of a reserve of %llu MiB: %s until there is room\n",
	    thr->clindex, (unsigned long long)free >> 20,
	    (unsigned long long)hmp->free_reserved >> 20,
	    sixteenths == 5 ? "no pass" : "nothing copied");
	return (1);
}

/*
 * Linux: the live pass, refused on a lease replica
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 11, I2).  The live pass
 * reads a moving source with no target and no verdict; on a replica
 * the source is the holder's element, which writes throughout its
 * term, so a pass cut mid-way leaves the replica mixed with nothing
 * to roll back to (S8, S10).  With two masters its collects find no
 * quorum and it copies nothing; with three it could.  The replica's
 * root is stamped by the snapshot pass that verifies, and an idle
 * source costs that pass's idle test, so nothing is lost.  The
 * holder takes no pass in its term (route 3), so a replica is the
 * only lease member that reaches here, with one that has left its cluster
 * and has nobody to copy.  A SLAVE beside a lease runs none
 * for the same reason: nothing of a live pass says what term it read.
 */
static int
hammer2_sync_pass_live(hammer2_thread_t *thr, hammer2_deferred_list_t *list)
{
	int error;

	if (hammer2_sync_noroom(thr, 5))	/* XXX Linux */
		return (0);
	if ((hammer2_lease_member(thr->pmp, NULL) ||
	    hammer2_lease_follower(thr->pmp))
#if defined(HAMMER2_LOCKDEBUG)
	    && !READ_ONCE(hammer2_sync_lease_live)
#endif
	    ) {
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: live pass not run on lease replica clindex %d\n",
			    thr->clindex);
		return (0);
	}
	error = hammer2_sync_pass(thr, NULL, list);
	/* Linux: as at a snapshot pass's verdict, for a SLAVE beside a peer */
	if (list->acted && hammer2_remote_has_slot(thr->pmp))
		atomic_inc_return_release(&thr->pmp->cache_gen);
	return (error);
}

/*
 * XXX Linux: step 7b.  The lease fields of this element's rows for the
 * PFS's cluster (term and recorded cut; and, where asked, the data term
 * and whether the element held it), zero when the element is a
 * connection's or no row names the cluster.  The voldata lock is the one
 * hammer2_lease_record_level() takes at the verdict; the pass holds no
 * chain lock where this is called.  Kept out of line so the row is not
 * on hammer2_sync_pass_snap()'s frame, which a KASAN build otherwise
 * takes past CONFIG_FRAME_WARN.
 */
static noinline void
hammer2_sync_lease_rec(hammer2_pfs_t *pmp, int idx, uint32_t *term,
    uint64_t *cut, uint32_t *dterm, int *held)
{
	hammer2_dev_t *hmp = pmp->pfs_hmps[idx];
	hammer2_volconf_t rec;

	bzero(&rec, sizeof(rec));
	if (hmp != NULL && !hammer2_dev_is_conn(hmp)) {
		hammer2_voldata_lock(hmp);
		hammer2_lease_read_locked(hmp, &pmp->pfs_clid, &rec);
		hammer2_voldata_unlock(hmp);
	}
	*term = rec.lease_term;
	*cut = rec.lease_cut;
	if (dterm)
		*dterm = rec.lease_data_term;
	if (held)
		*held = !!(rec.lease_flags & HAMMER2_LEASEF_HELD);
}

/*
 * Linux: a replica's first commit of a term, which an operator who adds or
 * replaces a member waits for (doc/USER_GUIDE.md).
 */
static noinline void
hammer2_sync_caught_up(hammer2_pfs_t *pmp, int idx, uint32_t before)
{
	uint32_t term, dterm;
	uint64_t cut;

	hammer2_sync_lease_rec(pmp, idx, &term, &cut, &dterm, NULL);
	if (dterm != before)
		pr_info("hammer2: %s holds the tree of term %u whole\n",
		    pmp->pfs_names[idx], dterm);
}

/*
 * Linux: hammer2_mntlk for a synchronization thread.  An unmount holds the
 * lock while it waits for the thread to stop, so the thread never sleeps on
 * it.  A host that copies two clusters has two threads that want it several
 * times a pass each, and one refused gave up a verified pass's credit until
 * the next poll, 5 s in which both came round together again.  So it tries
 * until it has the lock, is told to stop, or a second has gone by, and one
 * refused still has its next pass at once and not at the poll.
 */
int
hammer2_sync_mntlk(hammer2_thread_t *thr)
{
	unsigned long deadline = jiffies + HZ;

	while (!hammer2_lk_tryex(&hammer2_mntlk)) {
		if (hammer2_thr_break(thr) || time_after(jiffies, deadline)) {
			thr->lock_busy = 1;
			return (0);
		}
		usleep_range(200, 400);
	}
	return (1);
}

static int
hammer2_sync_pfs_delete(hammer2_thread_t *thr, hammer2_dev_t *hmp,
    const char *name, int flags)
{
	if (!hammer2_sync_mntlk(thr))
		return (EAGAIN);
	return (hammer2_pfs_delete_byname(hmp, name,
	    flags | HAMMER2_PFSDEL_GIVEUP));
}

/*
 * Linux: whether a lease replica's element is its target: no pass of this
 * mount has written the element since the target was taken, and the root the
 * media gave it is the target's, its blockset, which names every block below
 * it with its check code, and its own fields.  A mount after a crash finds the
 * target the last verdict took beside the element that verdict committed, and
 * neither a rollback nor a compare of every inode has anything to find there.
 * A root changed since its last flush, or on a device in error, is not known
 * to be the media's.  Under hammer2_mntlk.
 */
int
hammer2_sync_tgt_same(hammer2_pfs_t *pmp, int idx, hammer2_pfs_t *tgt)
{
	hammer2_chain_t *chain;
	hammer2_inode_meta_t meta;
	hammer2_blockset_t bset;
	int same = 0;

	if (pmp->tgt_touched || tgt->iroot == NULL)
		return (0);
	hammer2_inode_lock(tgt->iroot, HAMMER2_RESOLVE_SHARED);
	meta = tgt->iroot->meta;
	hammer2_inode_unlock(tgt->iroot);
	hammer2_spin_sh(&tgt->blockset_spin);
	bset = tgt->pfs_iroot_blocksets[0];
	hammer2_spin_unsh(&tgt->blockset_spin);

	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	chain = hammer2_inode_chain(pmp->iroot, idx, HAMMER2_RESOLVE_ALWAYS);
	hammer2_inode_unlock(pmp->iroot);
	if (chain == NULL)
		return (0);
	if (chain->error == 0 && chain->data != NULL &&
	    !(chain->flags & HAMMER2_CHAIN_MODIFIED) &&
	    !hammer2_dev_in_error(chain->hmp))
		same = bcmp(&chain->data->ipdata.u.blockset, &bset,
		    sizeof(bset)) == 0 &&
		    !hammer2_sync_root_meta_differs(&chain->data->ipdata.meta,
		    &meta);
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
	return (same);
}

/*
 * Linux: a lease replica's next target, taken at the verdict, whose level is
 * recorded and whose commit is still to come: one header then carries both.
 * Taken as the next pass began, it needed a commit of its own, for which the
 * fsync(2) on the holder that asked for that pass waited.  The last round acted
 * on nothing and flushed, so the element's slot is the tree just verified
 * (HAMMER2_PFSSNAP_FLUSHED).  Nobody writes the element before the next pass
 * but an election's winner, which sets the holder under the same lock.  A lock
 * not had at once, or a snapshot refused, leaves the target to that pass.
 */
static void
hammer2_sync_tgt_next(hammer2_thread_t *thr, const char *tname)
{
	hammer2_pfs_t *pmp = thr->pmp;
	int error = EBUSY;

	if (!hammer2_lk_tryex(&hammer2_mntlk))
		return;
	if (READ_ONCE(pmp->lease_holder) == 0 && !hammer2_thr_break(thr) &&
	    hammer2_pfs_find_byname(pmp->pfs_hmps[thr->clindex], tname,
	    NULL) == NULL)
		error = hammer2_pfs_snapshot(pmp, thr->clindex, tname,
		    HAMMER2_PFSSNAP_PMPSYNC | HAMMER2_PFSSNAP_MNTLOCKED |
		    HAMMER2_PFSSNAP_FLUSHED, NULL, NULL, NULL);
	if (error == 0) {
		thr->tgt_valid = 1;
		pmp->tgt_touched = 0;
	}
	hammer2_lk_unlock(&hammer2_mntlk);
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: next target %s error %d\n", tname, error);
}

/*
 * Linux: P3, the promotion's rollback (doc/LEASE_PROTOCOL_DESIGN.md,
 * section 11; row 8).  An election that won a term asks the member's own
 * slot for it by the election's ticket in pmp->lease_p3, before its held
 * rows.  The element is compared with its target, the element as it was
 * before the last pass that did not verify and so the state at the
 * recorded cut, and every chain the element changed at or after that cut
 * is put back or destroyed (thr->p3, see hammer2_sync_slaves()).  The
 * rounds are the snapshot pass's with every inode compared and nothing
 * pruned or narrowed, until one acts on nothing.
 *
 * This is not hammer2_sync_pass_snap() and does not reach its verdict: it
 * records no level, commits nothing, sends no VERIFIED, credits nothing
 * and deletes no target.  The election does what a promotion needs after
 * the answer, so a P3 it gave up on leaves the element as its record says
 * and nothing else.  The thread's own pass state is reset as at its start,
 * since the element was rewritten, the errseq cursor apart.
 *
 * Returns 0 when this slot has no request, else 1, also when
 * hammer2_mntlk was not to be had.  The request is read again under that
 * lock, so one the election withdrew first starts nothing.
 */
static int
hammer2_sync_pass_p3(hammer2_thread_t *thr, hammer2_dev_t **wg,
    hammer2_deferred_list_t *list)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_pfs_t *tgt = NULL;
	char tname[HAMMER2_INODE_MAXNAME];
	unsigned int ticket;
	uint32_t term;
	uint64_t cut;
	int error, round, n, verdict;

	ticket = READ_ONCE(pmp->lease_p3);
	if (ticket == 0 || READ_ONCE(pmp->lease_p3_idx) != thr->clindex ||
	    READ_ONCE(pmp->lease_p3_done) == ticket)	/* this thread's own */
		return (0);
	if (!hammer2_sync_mntlk(thr))
		return (1);
	if (pmp->lease_p3 != ticket || pmp->lease_p3_idx != thr->clindex) {
		/* both are written under the lock; the reads above are hints */
		hammer2_lk_unlock(&hammer2_mntlk);
		return (0);
	}
	n = snprintf(tname, sizeof(tname), "%s.h2sync-tgt",
	    pmp->pfs_names[thr->clindex]);
	if (n > 0 && n < (int)sizeof(tname))
		tgt = hammer2_pfs_find_byname(pmp->pfs_hmps[thr->clindex],
		    tname, NULL);
	if (tgt == NULL || tgt->iroot == NULL) {
		/*
		 * No pass runs without its target, so an element with none is
		 * at its recorded cut: a pass running when the election began
		 * verified and deleted it (M1) before this request was read.
		 */
		hammer2_lk_unlock(&hammer2_mntlk);
		pr_info("hammer2: lease rollback clindex %d: no target, the element is at its cut\n",
		    thr->clindex);
		hammer2_lease_p3_answer(pmp, ticket, 0);
		return (1);
	}
	atomic_add_int(&tgt->pass_hold, 1);	/* see hammer2_pfs.pass_hold */
	pmp->tgt_touched = 1;
	error = hammer2_pfs_wbegin(pmp, wg);
	hammer2_lk_unlock(&hammer2_mntlk);
	if (error) {
		atomic_add_int(&tgt->pass_hold, -1);
		pr_info("hammer2: lease rollback clindex %d refused: a device of the PFS is frozen\n",
		    thr->clindex);
		hammer2_lease_p3_answer(pmp, ticket, EBUSY);
		return (1);
	}

	hammer2_sync_lease_rec(pmp, thr->clindex, &term, &cut, NULL, NULL);
	thr->p3_cut = cut;
	thr->p3_missed = 0;
	thr->p3 = 2;
	list->walks = READ_ONCE(hammer2_sync_walks);	/* as a snapshot pass */
	list->prune_tid = 0;
	list->narrow = 0;
	for (round = 1;; ++round) {
		thr->rescan_all = 1;
		hammer2_sync_rescan_note(thr, tgt->iroot->meta.inum, 1);
		error = hammer2_sync_pass(thr, tgt, list);
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: rollback clindex %d round %d acted %d failed %d error %d\n",
			    thr->clindex, round, list->acted, list->failed,
			    error);
		if (error || list->failed || list->acted == 0 ||
		    round > HAMMER2_SYNC_VERIFY_ROUNDS)
			break;
		HAMMER2_DEBUG_HOLD(hammer2_lease_p3_hold_ms, "lease rollback");
	}
	thr->p3 = 0;
	verdict = (error || list->failed) ? EIO : list->acted ? EAGAIN : 0;
	pr_info("hammer2: lease rollback clindex %d from %s to cut %016llx term %u: rounds %d, last acted %d failed %d error %d, %s\n",
	    thr->clindex, tname, (unsigned long long)cut, term, round,
	    list->acted, list->failed, error,
	    verdict ? "not verified" : "verified");

	thr->snap_cut = 0;
	thr->have_tid = 0;		/* Linux: it was taken back */
	thr->last_gen = 0;
	bzero(&thr->last_blockset, sizeof(thr->last_blockset));
	bzero(&thr->last_meta, sizeof(thr->last_meta));
	thr->tgt_valid = 0;
	thr->tgt_left = 0;
	hammer2_pfs_wend(wg);
	atomic_add_int(&tgt->pass_hold, -1);
	hammer2_lease_p3_answer(pmp, ticket, verdict);
	return (1);
}

/*
 * Linux: the source snapshot of a pass whose source is a remote master, with
 * hammer2_pfs_snapshot()'s results.  Called under hammer2_mntlk, which is let
 * go while the master is asked (hammer2_remote_snapshot_take()): held again on
 * 0, and not on an errno.  A term won or a record moved in between is another
 * pass's to read, so the snapshot is given back.
 */
static noinline int
hammer2_sync_snap_remote(hammer2_thread_t *thr, int m, const char *name,
    hammer2_tid_t *tidp, hammer2_pfs_t **spmpp, struct hammer2_snapgen *sg)
{
	/*
	 * XXX Linux: lever 2, item 6.  The master captured and ran every leg
	 * on its own device and sent a candidate only if all passed; none, an
	 * older peer's answer or a failed call, leaves the remote veto, so
	 * such a source never prunes.
	 */
	struct hammer2_snapgen rsg = { 0 };
	hammer2_pfs_t *pmp = thr->pmp;
	uint64_t cut[2];
	uint32_t term[2], dterm[2];
	int held[2], error;

	hammer2_sync_lease_rec(pmp, thr->clindex, &term[0], &cut[0], &dterm[0],
	    &held[0]);
	error = hammer2_remote_snapshot_take(thr, m, name, tidp, spmpp, &rsg);
	sg->hterm = rsg.hterm;		/* the lease's source */
	sg->hcut = rsg.hcut;
	sg->btime = rsg.btime;
	sg->gen = error ? 0 : rsg.gen;
	sg->veto = sg->gen ? 0 :
	    HAMMER2_SNAPGEN_NOCUT | HAMMER2_SNAPGEN_REMOTE;
	if (error)
		return (error);
	hammer2_sync_lease_rec(pmp, thr->clindex, &term[1], &cut[1], &dterm[1],
	    &held[1]);
	if (READ_ONCE(pmp->lease_holder) || term[0] != term[1] ||
	    cut[0] != cut[1] || dterm[0] != dterm[1] || held[0] != held[1]) {
		error = hammer2_pfs_delete_byname((*spmpp)->pfs_hmps[0], name,
		    HAMMER2_PFSDEL_GIVEUP);
		pr_info("hammer2: syncsnap: clindex %d: the term moved while the source was asked, no pass, delete error %d\n",
		    thr->clindex, error);
		*spmpp = NULL;
		thr->lock_busy = 1;	/* the next pass at once */
		return (EAGAIN);
	}
	return (0);
}

static int
hammer2_sync_pass_snap(hammer2_thread_t *thr, hammer2_deferred_list_t *list)
{
	hammer2_chain_t *root_src;	/* Linux: see hammer2_sync_hold_source() */
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_pfs_t *snap_pmp = NULL;
	hammer2_pfs_t *tgt;			/* Linux */
	hammer2_dev_t *hmp;
	hammer2_xop_ipcluster_t *xop2;
	hammer2_chain_t *focus;
	hammer2_chain_t *chain;
	hammer2_inode_meta_t mmeta;	/* the master root's, as flushed */
	hammer2_tid_t root_tid = 0;
	hammer2_tid_t mtid = 0;		/* the master root chain's tid */
	hammer2_tid_t stid = 0;		/* the slave root chain's tid */
	struct hammer2_snapgen sg;	/* XXX Linux: lever 2's candidate */
	uint64_t att_src, att_slv;	/* XXX Linux: and its attachments */
	char name[HAMMER2_INODE_MAXNAME];
	char tname[HAMMER2_INODE_MAXNAME];
	int idx, m, n, error, derror, round, verified, idle;
	int cn0, narrowed, detached;	/* XXX Linux: 1b */
	int audit, auditing, whole, limit, diff;	/* XXX Linux: N8d */
	int sliced = 0;		/* Linux: the last round was an audit's piece */
	int replica, credit;			/* XXX Linux: 7b */
	int withheld;				/* Linux: M1 */
	uint32_t lterm;				/* XXX Linux: 7b, and lcut */
	uint64_t lcut = 0;
	hammer2_dev_t *cdev = NULL;		/* Linux: row 8, rule 2 */
	uint32_t dterm = 0, sterm = 0, sdterm = 0;
	uint64_t cw = 0;
	uint64_t newborn = 0;
	int held = 0, sheld = 0, demote = 0, many = 0;
	int bycontent;
	int follow = hammer2_lease_follower(pmp);	/* Linux */
	unsigned int fs0, fd0, fs1;
	unsigned int gen0, gen;
	const char *why;

	idx = thr->clindex;

	/*
	 * Elect the source element, and read its root's tid and meta for the
	 * idle test below.
	 */
	/*
	 * XXX Linux: a lease replica's source is the holder's element by
	 * name (doc/LEASE_PROTOCOL_DESIGN.md, section 5), which against the
	 * PFS's two masters no collect over the other slot makes a quorum.
	 * Started with no index named, R1 leaves every local slot out, this
	 * one with them, and the check counts the holder's root as the
	 * quorum (hammer2_xop_start_except()).  A detached holder leaves no
	 * chain and no source.
	 */
	m = -1;
	error = 0;
	bzero(&mmeta, sizeof(mmeta));
	/*
	 * Linux: a hinted pass takes no idle test, and a lease replica's one
	 * source is the one member it registers, so its root is not asked for:
	 * a writer waits for this pass.
	 */
	if (READ_ONCE(pmp->lease_replica) && thr->hinted) {
		for (n = 0; n < HAMMER2_MAXCLUSTER; ++n) {
			if (n == idx || !hammer2_pfs_slot_is_conn(pmp, n))
				continue;
			if (m >= 0) {
				m = -1;
				break;
			}
			m = n;
		}
	}
	if (m >= 0)
		goto elected;
	hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
	xop2 = hammer2_xop_alloc(pmp->iroot, HAMMER2_XOP_MODIFYING);
	hammer2_xop_start_except(&xop2->head, &hammer2_ipcluster_desc,
	    READ_ONCE(pmp->lease_replica) ? -1 : idx);
	hammer2_inode_unlock(pmp->iroot);
	error = hammer2_xop_collect(&xop2->head, 0);
	if (error == 0 && (focus = xop2->head.cluster.focus) != NULL) {
		for (n = 0; n < xop2->head.cluster.nchains; ++n) {
			if (xop2->head.cluster.array[n].chain == focus) {
				m = n;
				break;
			}
		}
		const hammer2_inode_data_t *ripdata;

		mtid = focus->bref.modify_tid;
		/*
		 * One gdata for both fields: each call references the
		 * focus's dio and pdata releases one, so a second call kept
		 * a remote root's block for good, three per run by kmemleak.
		 */
		ripdata = &hammer2_xop_gdata(&xop2->head)->ipdata;
		mmeta = ripdata->meta;
		/*
		 * XXX Linux: a remote element's blockset is written by no
		 * flush here, only by its registration, so the idle test below
		 * could never match again once the master had changed and
		 * every pass took a snapshot; the master's root as it answered
		 * this read is the element's blockset.
		 */
		if (hammer2_pfs_slot_is_conn(pmp, m)) {
			hammer2_spin_ex(&pmp->blockset_spin);
			pmp->pfs_iroot_blocksets[m] = ripdata->u.blockset;
			hammer2_spin_unex(&pmp->blockset_spin);
		}
		hammer2_xop_pdata(&xop2->head);
	}
	hammer2_xop_retire(&xop2->head, HAMMER2_XOPMASK_VOP);
elected:

	/*
	 * XXX Linux: first the snapshot whose delete the last pass was
	 * refused.  It is in memory and, for a remote source, on a connection
	 * device the slot may no longer name, so it is found by its own
	 * cluster id, under the lock, which keeps the device found.  Left
	 * alone, the delete at the next pass's end would take it for that
	 * pass's snapshot, the two having one name, and every pass after
	 * would leave one PFS behind with its device.  Ahead of the test for
	 * a source: with the link down no pass finds one, and the snapshot
	 * would keep its connection device until a second dial or the
	 * unmount.  Ahead of the idle test as well, since the master's own
	 * copy stands until its SNAPDEL.  A lock still held puts the pass
	 * off.
	 */
	if (thr->snap_left && pmp->pfs_names[idx] != NULL) {
		snprintf(name, sizeof(name), "%s.h2sync-src",
		    pmp->pfs_names[idx]);
		if (!hammer2_sync_mntlk(thr)) {
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: stale %s error %d\n", name,
				    EAGAIN);
			return (0);
		}
		hmp = hammer2_pfs_dev_byclid(&thr->snap_clid);
		derror = ENOENT;
		if (hmp)
			derror = hammer2_pfs_delete_byname(hmp, name,
			    HAMMER2_PFSDEL_GIVEUP | HAMMER2_PFSDEL_SNAPONLY);
		else
			hammer2_lk_unlock(&hammer2_mntlk);
		thr->snap_left = 0;
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: stale %s deleted, left by a refused "
			    "delete, error %d\n", name, derror);
	}

	if (m < 0 || m == idx || pmp->pfs_hmps[m] == NULL ||
	    pmp->pfs_names[idx] == NULL) {
		/*
		 * No source to snapshot: no quorum, or the focus is this
		 * element itself, a master with no other master to read.  The
		 * live pass runs then, as before this one existed, but not on
		 * a lease replica (hammer2_sync_pass_live()): its collect finds
		 * the same, copies nothing, and is counted as a pass.
		 *
		 * XXX Linux: a remote master's device is a connection, on
		 * which hammer2_sync_snap_remote() has the master take the
		 * snapshot on its own device and serve it over the link
		 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the client side), so it is
		 * a source like a local one from here on.
		 */
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: noquorum clindex %d error %d\n",
			    idx, error);
		return (hammer2_sync_pass_live(thr, list));
	}

	n = snprintf(name, sizeof(name), "%s.h2sync-src",
	    pmp->pfs_names[idx]);
	if (n < 0 || n >= (int)sizeof(name)) {
		kprintf("syncsnap: name too long for %s, live pass\n",
		    pmp->pfs_names[idx]);
		return (hammer2_sync_pass_live(thr, list));
	}
	snprintf(tname, sizeof(tname), "%s.h2sync-tgt", pmp->pfs_names[idx]);

	/*
	 * Linux: row 8, rule 2 (doc/LEASE_PROTOCOL_DESIGN.md, section 7).  A
	 * replica whose own record says held is a demoted holder: its element
	 * may carry writes of its term that no member verified.  Its pass runs
	 * only against a source that holds a later term, asked here without a
	 * lock, and compares every chain at or past that holder's cut, C_w, as
	 * different whatever its tid.  A held element runs no idle test, since
	 * its stray writes may sit under a root the source shares, and no pass
	 * without such a source.  Among three or more members the replica of
	 * an old term whose last pass did not finish has strays as well, so
	 * every member's first pass in a term runs the rule, and the source's
	 * term and C_w come with its snapshot instead, below.  A SLAVE beside
	 * a lease has the same strays from the same source and is among them.
	 */
	if (follow || READ_ONCE(pmp->lease_replica)) {
		many = follow || hammer2_lease_nmembers(pmp, NULL) > 2;
		hammer2_sync_lease_rec(pmp, idx, &lterm, &lcut, &dterm, &held);
	}
	/*
	 * Linux: files this member had before the cluster's first term are in
	 * no other member's tree, and the pass would delete them.
	 */
	if (READ_ONCE(pmp->lease_replica) && dterm == 0 && !held &&
	    lcut == HAMMER2_LEASE_CUT_OWN) {
		pr_info_ratelimited("hammer2: %s has files from before its cluster's first term, no pass replaces them\n",
		    pmp->pfs_names[idx]);
		return (0);
	}
	if (held && !many) {
		derror = hammer2_lease_source_rec(pmp, m, 0, &cdev, &sterm,
		    &sdterm, &sheld, &cw);
		if (derror || !sheld || sdterm <= dterm) {
			if (cdev)
				hammer2_remote_dev_drop(cdev);
			pr_info_ratelimited("hammer2: syncsnap: clindex %d held at data term %u, no later holder answered (error %d, held %d, data term %u): no pass\n",
			    idx, dterm, derror, derror ? 0 : sheld,
			    derror ? 0 : sdterm);
			return (0);
		}
	}

	/*
	 * The idle test.  The blockset is read as the flush left it, so a
	 * change still dirty in memory is seen one flush later, which the
	 * snapshot's own flush then carries; the live pass compared in-memory
	 * chains and saw it at once.
	 *
	 * Linux: a hinted pass takes no idle test.  The holder asks when its
	 * own compare does not say this element has its tree, and an equal
	 * root sends no VERIFIED to tell it: one the holder's syncer committed
	 * under no fsync's ticket, one verified for a mount of the holder that
	 * has ended, or one whose VERIFIED or commit failed.  The pass is
	 * pruned to nothing and its VERIFIED covers the asker.  Nor does the
	 * first pass of a term among three or more members: the root compared
	 * was another source's.  Nor does one asked to compare every inode.
	 */
	hammer2_spin_sh(&pmp->blockset_spin);
	idle = !held && !(many && dterm < lterm) && !thr->hinted &&
	    !thr->rescan_all &&
	    (bcmp(&pmp->pfs_iroot_blocksets[m], &thr->last_blockset,
	    sizeof(thr->last_blockset)) == 0);
	hammer2_spin_unsh(&pmp->blockset_spin);
	if (idle && hammer2_sync_root_meta_differs(&mmeta, &thr->last_meta))
		idle = 0;
	if (idle) {
		hammer2_inode_lock(pmp->iroot, HAMMER2_RESOLVE_SHARED);
		chain = hammer2_inode_chain(pmp->iroot, idx,
		    HAMMER2_RESOLVE_NEVER);
		hammer2_inode_unlock(pmp->iroot);
		if (chain) {
			stid = chain->bref.modify_tid;
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: idle clindex %d master %016llx "
			    "slave %016llx\n",
			    idx, (long long)mtid, (long long)stid);
		/*
		 * Linux: a replica learns from its renewals that its source
		 * holds the term no longer.  A SLAVE beside a lease sends none,
		 * and an old holder's root never changes again, so an idle
		 * source is asked at each poll, and let go when it says no.
		 */
		if (follow) {
			derror = hammer2_lease_source_rec(pmp, m,
			    DMSG_HM2_LEASEREC_HOLDS, &cdev, &sterm, &sdterm,
			    &sheld, &cw);
			if (derror == EAGAIN && hammer2_sync_mntlk(thr)) {
				hammer2_remote_detach_why(pmp,
				    "it does not hold the lease");
				hammer2_lease_reregister(pmp, 1);
				hammer2_lk_unlock(&hammer2_mntlk);
			}
			if (derror)
				return (0);
			hammer2_remote_dev_drop(cdev);
		}
		if (chain == NULL || stid == mtid)
			return (0);
		/*
		 * The idle stamp is the live pass, not run on a lease replica
		 * (hammer2_sync_pass_live()): with the master idle its root
		 * scan finds every inode's tid equal and acts on none, and its
		 * PFSROOT arm copies the live root's fields and stamps the
		 * slave root with the live tid; `idlestamp` counts them.
		 */
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: idlestamp clindex %d tid %016llx\n",
			    idx, (long long)mtid);
		return (hammer2_sync_pass_live(thr, list));
	}
	/*
	 * Linux: a lease replica copies the holder of a term alone.  The one
	 * other member of two is registered with no term held, so it is asked:
	 * a blank member made in a lost holder's place is no source for the
	 * one that has every acknowledged write, and a copy of a member that
	 * let its term go would be recorded at a cut above that member's own.
	 * The snapshot's answer below decides, this one spares the snapshot,
	 * and is not asked where the holder's own hint began the pass.
	 */
	if (READ_ONCE(pmp->lease_replica) && !many && !held && !thr->hinted) {
		derror = hammer2_lease_source_rec(pmp, m,
		    DMSG_HM2_LEASEREC_HOLDS, &cdev, &sterm, &sdterm, &sheld,
		    &cw);
		if (derror) {
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: clindex %d source holds no term, error %d: no pass\n",
				    idx, derror);
			return (0);
		}
		hammer2_remote_dev_drop(cdev);
		cdev = NULL;
	}
	if (hammer2_sync_noroom(thr, 5)) {	/* XXX Linux */
		if (cdev)
			hammer2_remote_dev_drop(cdev);
		return (0);
	}

	/*
	 * A snapshot a crash left behind.  XXX Linux: a remote master deletes
	 * its own stale one at the snapshot request, and here nothing of the
	 * name is in memory to find, a refused delete's having gone above.
	 *
	 * The begin and end lines bracket the snapshot form, from here to the
	 * snapshot's delete, so its cost is read from the log's timestamps
	 * against the thread's cadence.
	 */
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: begin clindex %d\n", idx);
#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * Linux: lever 2's instrument, what precedes this pass in its
	 * thread; prevcut is the cut of the last pass that reached its
	 * verdict.
	 */
	if (hammer2_debug & 0x8000)
		kprintf("lever2: pass clindex %d verified before %d prevcut %016llx\n",
		    idx, thr->dbg_nverified, (unsigned long long)thr->snap_cut);
#endif
	/* One read of the slot: a local source's device, or nothing. */
	hmp = hammer2_pfs_bdev(pmp, m);
	error = hmp == NULL ? ENOENT :
	    hammer2_sync_pfs_delete(thr, hmp, name, HAMMER2_PFSDEL_SNAPONLY);
	if (error == 0) {
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: stale %s deleted\n", name);
	} else if (error != ENOENT) {
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: stale %s error %d\n", name, error);
		if (cdev)		/* Linux: rule 2's, above */
			hammer2_remote_dev_drop(cdev);
		return (0);
	}

	if (!hammer2_sync_mntlk(thr)) {
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: busy clindex %d\n", idx);
		if (cdev)
			hammer2_remote_dev_drop(cdev);
		return (0);
	}
	/*
	 * Linux: row 8.  An election that set the holder after the loop's
	 * skip read it takes no snapshot here: every writer of lease_holder
	 * holds this lock, so a pass that took its target before the holder
	 * was set has it found by the election's rollback, and one after
	 * takes none and writes nothing of the old term onto the holder.
	 */
	if (READ_ONCE(pmp->lease_holder)) {
		hammer2_lk_unlock(&hammer2_mntlk);
		if (cdev)
			hammer2_remote_dev_drop(cdev);
		pr_info_ratelimited("hammer2: sync pass skipped on clindex %d: lease holder\n",
		    idx);
		return (0);
	}
	/*
	 * Linux: rule 2, decided under the lock that every writer of the
	 * slots and of the record's held flag takes: the element still held,
	 * and the source slot still the device asked.  Rule 3 on the answer
	 * then raises this member's term toward the holder's, so the level a
	 * verified demotion pass records is in the holder's term.  The rule's
	 * fields are set at the rounds; rescan all here, ahead of the prune.
	 */
	if (cdev) {
		hammer2_sync_lease_rec(pmp, idx, &lterm, &lcut, &dterm, &held);
		demote = held && sdterm > dterm && pmp->pfs_hmps[m] == cdev;
		hammer2_remote_dev_drop(cdev);
		cdev = NULL;
		if (!demote) {
			hammer2_lk_unlock(&hammer2_mntlk);
			pr_info("hammer2: syncsnap: clindex %d demotion withdrawn: held %d data term %u, source slot %s\n",
			    idx, held, dterm, pmp->pfs_hmps[m] ? "kept" : "gone");
			return (0);
		}
		hammer2_lease_promise(pmp, sterm, sdterm);
		thr->rescan_all = 1;
		pr_info("hammer2: syncsnap: clindex %d demoted: held at data term %u, source holds term %u data term %u cut %016llx\n",
		    idx, dterm, sterm, sdterm, (unsigned long long)cw);
	}
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: item 10's hooks a capture spends, see hammer2_vfsops.c */
	sg.hook = hammer2_veto_hook_take(HAMMER2_VETO_HOOK_QUEUE,
	    HAMMER2_VETO_HOOK_REATTACH, idx);
	sg.stale = thr->dbg_nverified ? &thr->last_blockset : NULL;
	if (sg.hook == HAMMER2_VETO_HOOK_LATCH && hmp != NULL)
		WRITE_ONCE(hmp->dbg_latch_hook, 1);
#endif
	/*
	 * XXX Linux: N8d, the audit's window opens before the source
	 * snapshot is taken.  A frontend write to the slave after the cut
	 * leaves a key the snapshot lacks, which a pruned round can skip
	 * and the audit round keeps as newer: it is the frontend's, not a
	 * skipped difference, wherever in the pass it landed.
	 */
	fs0 = READ_ONCE(pmp->slave_front_start);
	fd0 = READ_ONCE(pmp->slave_front_done);
	if (hammer2_pfs_slot_is_conn(pmp, m) && !HAMMER2_CTL_NOSNAPROUTE) {
		error = hammer2_sync_snap_remote(thr, m, name, &root_tid,
		    &snap_pmp, &sg);
	} else {
		error = hammer2_pfs_snapshot(pmp, m, name,
		    HAMMER2_PFSSNAP_PMPSYNC | HAMMER2_PFSSNAP_MNTLOCKED,
		    &root_tid, &snap_pmp, &sg);
		if (error || snap_pmp == NULL)
			hammer2_lk_unlock(&hammer2_mntlk);
	}
	if (error || snap_pmp == NULL) {
		kprintf("syncsnap: snapshot %s error %d\n", name, error);
		return (0);
	}
	/*
	 * Linux: among three or more members the source is whoever said it
	 * held the term when it was registered, and may hold it no longer.
	 * Its snapshot says what it held as it was taken: this member's level
	 * is recorded in that term alone, so one held no more, or older than
	 * the rows' own, copies nothing, and its slot goes, for the poll to
	 * ask every link again.  A term above the rows' data term makes this
	 * the first pass in it, which runs rule 2 against the cut that holder
	 * was elected at.
	 */
	if (many) {
		hammer2_sync_lease_rec(pmp, idx, &lterm, &lcut, &dterm, &held);
		if (sg.hterm == 0 || sg.hterm < lterm ||
		    (held && sg.hterm <= dterm)) {
			/* the snapshot's PFS keeps the device past the slot */
			hmp = pmp->pfs_hmps[m];
			hammer2_remote_detach_why(pmp,
			    "it does not hold this member's term");
			/*
			 * A holder elected since waits on this member, so its
			 * links are asked now and not at the poll.  The one
			 * let go refuses, by the test it failed here.
			 */
			if (sg.hterm < lterm)
				hammer2_lease_reregister(pmp, 1);
			derror = hammer2_pfs_delete_byname(hmp, name,
			    HAMMER2_PFSDEL_GIVEUP);
			pr_info("hammer2: syncsnap: clindex %d: source holds term %u, this member's %u, data term %u held %d: no pass, delete error %d\n",
			    idx, sg.hterm, lterm, dterm, held, derror);
			return (0);
		}
		hammer2_lease_promise(pmp, sg.hterm, sg.hterm);
		sterm = sg.hterm;
		if (sterm > dterm) {
			demote = 1;
			cw = sg.hcut;
			thr->rescan_all = 1;
			pr_info("hammer2: syncsnap: clindex %d first pass in term %u: data term %u held %d, source elected at cut %016llx\n",
			    idx, sterm, dterm, held, (unsigned long long)cw);
		}
	} else if (READ_ONCE(pmp->lease_replica) && sg.hterm == 0) {
		/* let go since it was asked, above */
		derror = hammer2_pfs_delete_byname(pmp->pfs_hmps[m], name,
		    HAMMER2_PFSDEL_GIVEUP);
		pr_info("hammer2: syncsnap: clindex %d: source let its term go: no pass, delete error %d\n",
		    idx, derror);
		return (0);
	}
	/*
	 * XXX Linux: held from here to this pass's own delete of it, see
	 * hammer2_pfs.pass_hold.  Every return below passes one of the two
	 * drops.
	 */
	atomic_add_int(&snap_pmp->pass_hold, 1);
	/*
	 * XXX Linux: lever 2's guard on the adopted generation
	 * (doc/SYNC_DESIGN.md, the amendment's item 4), read under
	 * hammer2_mntlk as the local join writes it.  The generation stands
	 * only while the source slot and this thread's own still carry the
	 * attachments it was adopted under; the line says what the pass
	 * does with it.
	 */
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: item 10's reattach, the instance a detach and join draw */
	if (sg.hook == HAMMER2_VETO_HOOK_REATTACH)
		pmp->pfs_attach[m] =
		    atomic_fetchadd_64(&hammer2_attach_seq, 1) + 1;
#endif
	att_src = pmp->pfs_attach[m];
	att_slv = pmp->pfs_attach[idx];
	if (thr->last_gen != 0 && (thr->last_att_src != att_src ||
	    thr->last_att_slv != att_slv))
		thr->last_gen = 0;
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: prune clindex %d %s veto %04x gen %016llx last %016llx\n",
		    idx, (sg.veto == 0 && thr->last_gen != 0) ?
		    "eligible" : "unpruned", sg.veto,
		    (unsigned long long)sg.gen,
		    (unsigned long long)thr->last_gen);
	/*
	 * A target whose delete a verified pass could not finish, the lock
	 * being held by something other than an unmount (a bulkfree scan
	 * holds it across its sync of the device): deleted now, so the pass
	 * below takes a fresh one and a later unverified pass is not left
	 * with a stale target marked for the unmount to delete.
	 */
	if (thr->tgt_left) {
		derror = hammer2_pfs_delete_byname(pmp->pfs_hmps[idx], tname,
		    HAMMER2_PFSDEL_LOCKED);
		if (derror == 0 || derror == ENOENT)
			thr->tgt_valid = 0;
		thr->tgt_left = 0;
	}
	/* Linux: one taken at the last verdict may be gone, with an election */
	tgt = hammer2_pfs_find_byname(pmp->pfs_hmps[idx], tname, NULL);
	if (tgt == NULL)
		thr->tgt_valid = 0;
	if (thr->tgt_valid == 0) {
		/*
		 * The slave as it is before this pass writes it.  One a crash
		 * or an unmount left is the same thing, the slave before the
		 * last pass that did not verify, and is kept; it is found by
		 * name, since the snapshot's create would make a second PFS of
		 * the name beside it (hammer2_pfs_find_byname()).  Without a
		 * target the pass does not run: a pass that failed halfway
		 * would otherwise be snapshotted by the next as the last
		 * known-good slave.
		 */
		if (tgt) {
			derror = EEXIST;
		} else {
			derror = hammer2_pfs_snapshot(pmp, idx, tname,
			    HAMMER2_PFSSNAP_PMPSYNC | HAMMER2_PFSSNAP_MNTLOCKED,
			    NULL, NULL, NULL);
		}
		if (derror == 0 || derror == EEXIST) {
			thr->tgt_valid = 1;
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: target %s %s\n", tname,
				    derror ? "kept" : "taken");
			/*
			 * XXX Linux: a kept target is a slave holding the writes
			 * of a pass that did not verify, found by a thread that
			 * did not run it.  That pass's rescan set, the inodes
			 * whose tids it left equal to the master's over a kept
			 * or failed key (hammer2_thread.rescan), went with the
			 * thread, so this pass compares every inode once.
			 * Measured on 0b1a0a9c: a key the master punched, kept
			 * by the first pass after a restart, survived a second
			 * restart under an inode reading the master's tid, and
			 * the pass after it verified with the stale block in
			 * place.  A lease replica's that no pass has run over
			 * is the element.
			 */
			if (derror == EEXIST &&
			    !(READ_ONCE(pmp->lease_replica) &&
			    hammer2_sync_tgt_same(pmp, idx, tgt)))
				thr->rescan_all = 1;
			/*
			 * The snapshot's flush stops at its inode, so a taken
			 * target is followed by the sync, which writes each
			 * device's header and waits: both names are on the media
			 * before the pass when it succeeds.  A kept target leaves
			 * the source's name to the next sync of a PFS mounted
			 * from the master's device, so a cut in the pass can
			 * leave the source with no name, nothing to delete.  Only
			 * a taken target is the slave before the pass; with none
			 * the next mount takes a fresh one of the slave as the
			 * cut left it, whole by the pass's one flush.
			 */
			if (derror == 0)
				hammer2_vfs_sync_pmp(pmp, MNT_WAIT);
		} else {
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: target %s error %d\n",
				    tname, derror);
			atomic_add_int(&snap_pmp->pass_hold, -1);
			derror = hammer2_pfs_delete_byname(pmp->pfs_hmps[m],
			    name, HAMMER2_PFSDEL_GIVEUP);
			if (derror && (hammer2_debug & 0x8000))
				kprintf("syncsnap: delete %s error %d\n",
				    name, derror);
			return (0);
		}
	}
	pmp->tgt_touched = 1;	/* Linux: from here the pass writes */
	hammer2_lk_unlock(&hammer2_mntlk);
	root_src = hammer2_sync_hold_source(snap_pmp->iroot->cluster.array[0].chain);
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: pass clindex %d src %d tid %016llx\n",
		    idx, m, (long long)root_tid);

	/*
	 * The pass, and the rounds that verify it against the same snapshot.
	 * A round that acts on nothing ends them whether or not it failed,
	 * and so does one that kept a slave key the snapshot lacks: the
	 * frontend wrote the slave after the cut, the next snapshot's to
	 * settle.  A key kept as newer ends nothing (see the break below).
	 * Measured 2026-10-18: the first pass after a slave's return, whose
	 * cut is 0 so every stale tail is kept, acted 29 then 5 then 5 over
	 * three rounds against one snapshot, and the next snapshot settled
	 * the 5 in one.  The cut stays the previous snapshot's for every
	 * round.
	 */
	list->walks = hammer2_sync_walks;	/* XXX Linux: read once a pass */
	/*
	 * XXX Linux: 1b.  A round after the first compares again only the root
	 * keys the round before it acted on, when hammer2_sync_narrow_ok()
	 * finds C_N and the rest held; the detach count is read at the pass's
	 * start, at each such choice and at the verdict.
	 */
	list->narrow = 0;
	narrowed = 0;
	detached = 0;
	cn0 = hammer2_sync_narrow_cn(thr, &gen0);
	/*
	 * XXX Linux: lever 2.  An eligible pass under sync_prune skips, in
	 * every round, each subtree of the snapshot not flushed since the
	 * generation the last verified pass adopted: that pass compared it,
	 * and the slave holds what it held (doc/SYNC_DESIGN.md, "The prune
	 * predicate and its proof").
	 */
	list->prune_tid = 0;
	audit = auditing = 0;
	limit = HAMMER2_SYNC_VERIFY_ROUNDS;
#if defined(HAMMER2_LOCKDEBUG)
	thr->dbg_range_set = 0;	/* Linux: sync_prune_alter's, this pass's */
#endif
	/*
	 * XXX Linux: N8d (doc/SYNC_DESIGN.md, "Backstops and S5").  A pass
	 * asked to compare every inode, and every pass once a missed prune
	 * was detected, runs unpruned; the pass after sync_prune_k - 1
	 * pruned verifications is audited.
	 */
	/*
	 * XXX Linux: step 7b.  A lease replica credits a pruned verification
	 * below, so it prunes only once a verification in the term its rows
	 * now carry was unpruned: the first verified pass of every member in a
	 * new term compares every subtree (doc/LEASE_PROTOCOL_DESIGN.md,
	 * section 7), a holder remounted read-only, which is a replica again,
	 * among them.  A lease replica prunes whatever sync_prune reads, its
	 * mount read-only at the VFS barring its frontend and the audit's
	 * interval being ruled; sync_prune_missed set by hand keeps it unpruned.
	 */
	replica = READ_ONCE(pmp->lease_replica);
	lterm = 0;
	lcut = 0;
	if (replica)
		hammer2_sync_lease_rec(pmp, idx, &lterm, &lcut, NULL, NULL);
	/*
	 * Linux: a SLAVE of one master, copied from another or from none:
	 * round 1 is rule 2's with no cut, every leaf compared by content and
	 * none kept.  Several masters have a birth time each over one tree,
	 * and a lease's members go by the cut their rows record.
	 *
	 * That round keeps nothing, a rule made for an element no frontend
	 * writes, and a SLAVE beside a mounted cluster is written: what came
	 * after the snapshot is taken back, and the element's own flush can
	 * leave the inode above it at the id the master's has.  So the mark is
	 * left to the pass after it, which goes by ids over every inode.  The
	 * audit's count of frontend writes cannot spare that pass: a
	 * truncation's deletes are a chain sync, which it leaves out.
	 */
	if (!replica && !follow && sg.btime && pmp->pfs_nmasters <= 1 &&
	    pmp->pfs_types[idx] == HAMMER2_PFSTYPE_SLAVE) {
		newborn = snap_pmp->iroot->meta.btime;
		if (newborn == hammer2_sync_root_btime(thr, 0))
			newborn = 0;
	}
	bycontent = newborn && newborn != thr->born_done;
	if (newborn)
		thr->rescan_all = 1;
	if (bycontent) {
		demote = 1;
		cw = HAMMER2_TID_MAX;
		pr_info("hammer2: syncsnap: clindex %d was not copied from this master: compared by content\n",
		    idx);
	}
	if ((READ_ONCE(hammer2_sync_prune) || replica) && sg.veto == 0 &&
	    thr->last_gen != 0) {
		if (READ_ONCE(hammer2_sync_prune_missed) || thr->rescan_all ||
		    (replica && thr->whole_term != (uint64_t)lterm + 1)) {
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: prune off clindex %d: %s\n", idx,
				    thr->rescan_all ? "rescan all" :
				    READ_ONCE(hammer2_sync_prune_missed) ?
				    "disabled" : "new term");
		} else {
			list->prune_tid = thr->last_gen;
			audit = thr->pruned_since + 1 >=
			    max(READ_ONCE(hammer2_sync_prune_k), 1);
		}
	}
	if (list->prune_tid && (hammer2_debug & 0x8000))
		kprintf("syncsnap: pruning clindex %d below %016llx\n", idx,
		    (unsigned long long)list->prune_tid);
	if (audit)	/* Linux: sync_audit_early_ms, see hammer2_vfsops.c */
		HAMMER2_DEBUG_HOLD(hammer2_sync_audit_early_ms,
		    "sync audit early");
	HAMMER2_DEBUG_HOLD(hammer2_sync_scan_hold_ms, "sync scan");
	if (demote) {	/* Linux: rule 2, decided above */
		thr->p3_cut = cw;
		thr->p3_missed = bycontent || (many && sterm > dterm + 1);
		thr->p3 = 1;
	}
	for (round = 1;; ++round) {
		/*
		 * Every round scans the root whatever its tid, see
		 * hammer2_thread.rescan: a round is a compare of the root
		 * level and never a skip at the tid gate, which the snapshot
		 * root's tid, counted on its device's super-root, could pass
		 * against the slave root's by coincidence.
		 */
		hammer2_sync_rescan_note(thr, snap_pmp->iroot->meta.inum, 1);
		thr->narrow_rec = !thr->narrow_rec;	/* XXX Linux: 1b */
		thr->nnarrow[thr->narrow_rec] = 0;
		thr->narrow_over = 0;
		if (list->narrow && (hammer2_debug & 0x8000))
			kprintf("syncsnap: narrowed clindex %d round %d keys %d\n",
			    idx, round, thr->nnarrow[!thr->narrow_rec]);
		error = hammer2_sync_pass(thr, snap_pmp, list);
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: verify clindex %d round %d acted %d "
			    "failed %d kept %d error %d\n",
			    idx, round, list->acted, list->failed, list->kept,
			    error);
		sliced = list->slice;	/* Linux: later rounds are whole */
		list->slice = 0;
		if (thr->p3) {
			/*
			 * Linux: rule 2 compares at the cut, keep arms off, in
			 * round 1 alone: a chain it replaced carries the holder's
			 * tid, at or past C_w for every write of the holder's
			 * term, and would differ again in every round after.
			 * Round 1 destroyed every key the holder lacks and
			 * replaced every chain at or past C_w, so the keep arms
			 * of the rounds after it meet only what this element's
			 * flush raised, as on any replica's pass.  A key it
			 * failed ends the pass unverified, since no later round
			 * sees that chain as different.
			 */
			thr->p3 = 0;
			if (list->failed)
				break;
			if (bycontent && error == 0)
				thr->born_done = newborn;
		}
		if (auditing) {
			/*
			 * XXX Linux: N8d.  The snapshot did not move, so every act
			 * of this unpruned round, and every key it keeps that the
			 * snapshot lacks (kept_cut), is a difference the pruned
			 * rounds skipped, unless the frontend wrote the slave since
			 * the source snapshot was taken or was writing it then.  A
			 * key kept as newer is not one: the slave's own flush
			 * raises a chain over a master chain lagging its children,
			 * which no write made and no copy settles, and an unpruned
			 * round keeps it as a pruned one passes over it.  A round
			 * that failed or erred with neither reads nothing.
			 */
			auditing = 0;
			fs1 = READ_ONCE(pmp->slave_front_start);
			diff = list->acted + list->kept_cut;
			if (diff && fs0 == fd0 && fs1 == fs0) {
				WRITE_ONCE(hammer2_sync_prune_missed, 1);
				if (replica)	/* XXX Linux: step 7b */
					pr_warn("hammer2: syncsnap: prune missed clindex %d acted %d kept absent %d after %d pruned verifications; pruning disabled, recorded cut %016llx\n",
					    idx, list->acted, list->kept_cut,
					    thr->pruned_since,
					    (unsigned long long)lcut);
				else
					pr_warn("hammer2: syncsnap: prune missed clindex %d acted %d kept absent %d after %d pruned verifications; pruning disabled\n",
					    idx, list->acted, list->kept_cut,
					    thr->pruned_since);
			} else if (diff) {
				pr_info("hammer2: syncsnap: audit void clindex %d acted %d kept absent %d: the frontend wrote the slave\n",
				    idx, list->acted, list->kept_cut);
			} else if (error || list->failed) {
				pr_info("hammer2: syncsnap: audit unread clindex %d failed %d error %d\n",
				    idx, list->failed, error);
			} else if (hammer2_debug & 0x8000) {
				kprintf("syncsnap: audit clean clindex %d after %d pruned verifications, kept newer %d\n",
				    idx, thr->pruned_since, list->kept);
			}
		}
		if (audit && list->prune_tid && error == 0 &&
		    list->acted == 0 && list->kept_cut == 0 && list->failed == 0) {
			/*
			 * XXX Linux: N8d, the audit round: whole, neither pruned
			 * nor narrowed, and beside the rounds the pruned
			 * verification took.  It follows a pruned round that
			 * would verify, a key kept as newer included: a chain
			 * the slave's flush raised stays newer from pass to pass,
			 * and requiring none would leave such a slave unaudited
			 * and its target kept for good.
			 */
			list->prune_tid = 0;
			list->narrow = 0;
			list->slice = replica;	/* Linux */
			auditing = 1;
			limit = round + 1 + HAMMER2_SYNC_VERIFY_ROUNDS;
#if defined(HAMMER2_LOCKDEBUG)
			HAMMER2_DEBUG_HOLD(hammer2_sync_audit_hold_ms, "sync audit");
#endif
			continue;
		}
		/*
		 * XXX Linux: a round that kept a key the snapshot lacks ends
		 * the rounds, and so does one that acted on nothing.  One that
		 * kept a key as newer and acted runs again: a chain the slave's
		 * flush raised over a master chain lagging its children stays
		 * newer until the master writes it, and ending there left a
		 * slave whose every pass acts, under a steady writer, unverified
		 * for good.
		 */
		if (error || list->acted == 0 || list->kept_cut ||
		    round >= limit)
			break;
		/* Linux: the promote cell's window, see hammer2_vfsops.c */
		HAMMER2_DEBUG_HOLD(hammer2_sync_round_hold_ms, "sync round");
		/*
		 * Linux: row 8.  An election that won asked this slot for its
		 * rollback: the pass ends here, unverified since its last round
		 * acted, and its target stands for the rollback, which undoes
		 * what a further round would copy.
		 */
		if (READ_ONCE(pmp->lease_p3) &&
		    READ_ONCE(pmp->lease_p3_idx) == idx) {
			pr_info("hammer2: syncsnap: pass ended at round %d clindex %d: a rollback is asked\n",
			    round, idx);
			break;
		}
		if (demote) {		/* Linux: rule 2's rounds are whole */
			list->narrow = 0;
			why = "demotion";
		} else {
			list->narrow = hammer2_sync_narrow_ok(thr, list,	/* XXX Linux */
			    snap_pmp->iroot->meta.inum, cn0, gen0, &why);
		}
		narrowed |= list->narrow;
#if defined(HAMMER2_LOCKDEBUG)
		if (list->narrow && hammer2_sync_narrow_alter > 0) {
			--hammer2_sync_narrow_alter;
			hammer2_sync_narrow_alter_key(thr, list);
		}
#endif
		if (!list->narrow && (hammer2_debug & 0x8000))
			kprintf("syncsnap: carried round clindex %d round %d: %s\n",
			    idx, round + 1, why);
	}
	list->narrow = 0;
	thr->p3 = 0;			/* Linux: rule 2, a loop that erred in round 1 */
	/* XXX Linux: N8d, the last round unpruned, and not a piece alone */
	whole = (list->prune_tid == 0 && !sliced);
	/*
	 * XXX Linux: step 7b, choice (b) of doc/LEASE_PROTOCOL_DESIGN.md,
	 * section 1.  On a lease replica a pruned verification records the
	 * level, commits and acknowledges as an unpruned one does: every
	 * subtree a flush touched since the adopted generation was compared
	 * whole, the acknowledged write's among them.  Off a lease replica
	 * only an unpruned one does.
	 */
	credit = whole || replica;
	list->prune_tid = 0;	/* XXX Linux: lever 2, this pass's alone */
	/*
	 * XXX Linux: and kept no key the snapshot lacks.  Such a key is one the
	 * slave holds and the snapshot does not, so a round that kept one and
	 * acted on nothing else is the verdict newer below, not a slave equal
	 * to the snapshot.  A key kept as newer does not stop it; see
	 * hammer2_deferred_list.kept_cut (doc/SYNC_DESIGN.md, "Verify is the
	 * pass re-run").
	 */
	verified = (error == 0 && list->acted == 0 && list->failed == 0 &&
	    list->kept_cut == 0);
	/* XXX Linux: see hammer2_thread.missed */
	if (thr->missed && error == 0 && list->failed == 0)
		--thr->missed;
	if (thr->missed)
		verified = 0;
	/*
	 * XXX Linux: 1b.  A narrowed verification stands only if no slot was
	 * detached since the pass began: a detach opens the read-write gates,
	 * and a write through them reaches the slave element
	 * (doc/SYNC_DESIGN.md, the first open question, read).
	 */
	if (verified && narrowed) {
		(void)hammer2_sync_narrow_cn(thr, &gen);
		if (gen != gen0) {
			verified = 0;
			detached = 1;
		}
	}
	thr->snap_cut = root_tid;	/* the next pass's cut, see hammer2.h */
	if (verified)
		thr->have_tid = root_tid - 1;	/* Linux */

	/*
	 * XXX Linux: lever 2's adoption (doc/SYNC_DESIGN.md, the amendment's
	 * item 2): only a verified pass, only a candidate no leg refused, and
	 * only with both slots as they were at the capture.  A narrowed pass
	 * adopts as any other: its first round compared every subtree changed
	 * since the last generation, and its narrowed rounds stand on C_N
	 * held with no detach to here, the claim its verdict, level and
	 * acknowledgment rest on.  Adopting nothing there left a remote
	 * slave, whose small passes narrow, with no generation to prune
	 * below.  Any other pass keeps what it had.  The lock is not held
	 * here; a slot filled again after this read is met by the next
	 * pass's guard, which runs before that pass could prune.
	 */
	if (verified && sg.veto == 0 &&
	    READ_ONCE(pmp->pfs_attach[m]) == att_src &&
	    READ_ONCE(pmp->pfs_attach[idx]) == att_slv) {
		thr->last_gen = sg.gen;
		thr->last_att_src = att_src;
		thr->last_att_slv = att_slv;
	}
	/*
	 * Linux: this element now has what the peer had at the snapshot, and
	 * what the frontend read before it may be older; ahead of the
	 * acknowledgment, so a file a holder's fsync returned for is read
	 * here as it was synced (hammer2_inode_revalidate()).
	 */
	if (verified && hammer2_dev_is_conn(snap_pmp->pfs_hmps[0])) {
		/*
		 * With what it kept as newer: its own flush raised that, and a
		 * promotion would serve it.  After what the pass wrote.
		 */
		if (replica)
			smp_store_release(&pmp->own_ok, 1); /* see own_enter */
		atomic_inc_return_release(&pmp->cache_gen);
	}

	if (verified && !whole && replica)	/* Linux: see hammer2_vfsops.c */
		HAMMER2_DEBUG_HOLD(hammer2_sync_verdict_hold_ms, "sync verdict");
	withheld = 0;
	if (verified && credit && thr->tgt_valid) {
		/*
		 * Linux: M1, (m1') of row 8 (doc/LEASE_PROTOCOL_DESIGN.md,
		 * section 11).  The target goes before the level is recorded,
		 * so no header can carry this cut beside a target taken below
		 * it, which a promotion's rollback would read as the cut and
		 * lose this pass's copy by.  A header written between the two
		 * carries the old cut, no target and an element already at the
		 * new one, which understates what the member holds.  A delete
		 * refused for the lock withholds the credit: no level, commit
		 * or VERIFIED from this verdict, and the next pass, which
		 * deletes the target first, verifies again: the snapshot's
		 * root is not adopted below, so the idle test does not skip
		 * that pass while the master is idle.
		 */
		derror = hammer2_sync_pfs_delete(thr, pmp->pfs_hmps[idx],
		    tname, 0);
		if (derror == 0 || derror == ENOENT) {
			thr->tgt_valid = 0;
			thr->tgt_left = 0;
		} else {
			thr->tgt_left = 1;
			credit = 0;
			withheld = 1;
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: delete %s error %d, credit withheld\n",
				    tname, derror);
		}
	}
	if (verified && credit)		/* Linux: see hammer2_vfsops.c */
		HAMMER2_DEBUG_HOLD(hammer2_sync_level_hold_ms, "sync level");
	if (verified && credit && hammer2_dev_is_conn(snap_pmp->pfs_hmps[0])) {
		/*
		 * XXX Linux: row 8.  A copy from another host carries the
		 * source's inode numbers, which this PFS's allocator never
		 * sees (a local cluster shares one allocator): it is set
		 * from the root's pfs_inum at mount and written back over that
		 * field by the flush (hammer2_flush.c).  A replica promoted to
		 * holder then allocated a number the pass had copied, and its
		 * create failed EEXIST ("backend unable to insert inum").  The
		 * snapshot's root names the source's next number when it was
		 * taken, above every inode it holds, so the allocator is raised
		 * to it before the level and the commit, whose flush writes it
		 * to this root.
		 */
		hammer2_tid_t want, old;

		hammer2_inode_lock(snap_pmp->iroot, HAMMER2_RESOLVE_SHARED);
		want = snap_pmp->iroot->meta.pfs_inum;
		hammer2_inode_unlock(snap_pmp->iroot);
		old = hammer2_pfs_raise_inum(pmp, want);
		if (old < want && (hammer2_debug & 0x8000))
			kprintf("syncsnap: inode numbers clindex %d from %016llx to %016llx\n",
			    idx, (unsigned long long)old,
			    (unsigned long long)want);
	}
	if (verified && bycontent) {
		thr->rescan_all = 1;	/* Linux: no idle test ahead of that pass */
	} else if (verified && newborn) {
		(void)hammer2_sync_root_btime(thr, newborn);
		(void)hammer2_sync_flush(thr, list);
	}
	if (verified) {
		/*
		 * XXX Linux: the replica's level, (term, not held, this cut),
		 * into the cluster's rows on its own device, after the verdict
		 * and before anything commits (doc/LEASE_PROTOCOL_DESIGN.md,
		 * section 3, L2).  A cluster on local devices has no row and
		 * records nothing.
		 */
		if (credit && !hammer2_pfs_slot_is_conn(pmp, idx)) {
			derror = hammer2_lease_record_level(pmp,
			    pmp->pfs_hmps[idx], root_tid,
			    many ? &sterm : whole ? NULL : &lterm);
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: level clindex %d cut %016llx "
				    "error %d\n", idx, (unsigned long long)root_tid,
				    derror);
			/*
			 * XXX Linux: step 7b.  A peer's frame raised the term
			 * since the prune was decided: this pruned pass is
			 * not the new term's first, unpruned one, and credits
			 * nothing.  Row 8: or this member took the term after
			 * the delete above, and the pass credits nothing.
			 * Among three or more members, the rows' term is no
			 * longer the one the source held at the snapshot.
			 */
			if (derror == ESTALE)
				credit = 0;
		}
		/*
		 * XXX Linux: a lease replica commits its own device at the
		 * verdict (doc/LEASE_PROTOCOL_DESIGN.md, section 6, row 7).
		 * The pass's flush writes no volume header, so the copy and the
		 * level above reached the media only at the next sync of some
		 * other PFS on the device.  The commit is the fsync path's,
		 * which a replica's frontend never takes, being read-only; the
		 * thread holds no transaction and no lock here.  The PFS sync
		 * returns none of its flushes' errors, so a header write or
		 * cache flush that failed is read from the PFS's error
		 * sequence, on the thread's own cursor, as a descriptor reads
		 * it at fsync(2): an error recorded since the last verdict
		 * fails this one, and once read it fails no later commit,
		 * which copies and commits again.  No descriptor of a
		 * read-only replica advances the sequence, so a sample taken
		 * here would read an error left unseen as new at every
		 * verdict after it.
		 */
		/*
		 * XXX Linux: N8d.  Off a lease replica a verification whose last
		 * round was pruned records, commits and acknowledges nothing
		 * (doc/SYNC_DESIGN.md, "Backstops and S5"); on one it does, step
		 * 7b above.
		 */
		if (credit && replica) {
			int eerror;

			hammer2_sync_tgt_next(thr, tname);
			derror = hammer2_fsync_commit(pmp,
			    HAMMER2_COMMIT_ALL, NULL);
			eerror = errseq_check_and_advance(&pmp->fsync_err,
			    &thr->commit_seen);
			if (derror == 0)
				derror = eerror;
			if (hammer2_debug & 0x8000)
				kprintf("syncsnap: commit clindex %d error %d\n",
				    idx, derror);
			if (derror == 0)
				hammer2_sync_caught_up(pmp, idx, dterm);
			else if (thr->tgt_valid)
				thr->tgt_left = 1;	/* not on the media */
			/*
			 * XXX Linux: the commit answered, VERIFIED to the
			 * holder over the snapshot's own link, whose device
			 * the pass's hold still keeps; sent before the
			 * snapshot's delete, on one link to an ordered queue,
			 * so the holder still has the snapshot's entry.  A
			 * failed commit sends nothing (section 6).
			 */
			if (derror == 0 &&
			    hammer2_dev_is_conn(snap_pmp->pfs_hmps[0])) {
				uint32_t answer = 0;

				derror = hammer2_lease_verified(pmp,
				    snap_pmp->pfs_hmps[0], &answer);
				/* credited, or refused for good; a frozen holder is neither */
				if (derror == 0 && answer != DMSG_HM2_LEASE_BUSY)
					thr->hinted = 0;
				if (hammer2_debug & 0x8000)
					kprintf("syncsnap: acknowledged clindex %d error %d answer %u\n",
					    idx, derror, answer);
			}
		}
		/*
		 * What the snapshot held is what the slave holds; the next
		 * idle test reads against it.  The snapshot PFS was registered
		 * from its root's data by hammer2_pfsalloc(), and nothing else
		 * holds it.
		 */
		if (!withheld) {	/* Linux: M1, above */
			hammer2_spin_sh(&snap_pmp->blockset_spin);
			thr->last_blockset = snap_pmp->pfs_iroot_blocksets[0];
			hammer2_spin_unsh(&snap_pmp->blockset_spin);
			hammer2_inode_lock(snap_pmp->iroot,
			    HAMMER2_RESOLVE_SHARED);
			thr->last_meta = snap_pmp->iroot->meta;
			hammer2_inode_unlock(snap_pmp->iroot);
		}
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: verified clindex %d rounds %d\n",
			    idx, round);
#if defined(HAMMER2_LOCKDEBUG)
		thr->dbg_nverified++;		/* Linux */
#endif
		/*
		 * XXX Linux: N8d and step 7b.  The audit counts pruned
		 * verifications since the last unpruned one whatever the target
		 * did.  Off a lease replica a pruned verification keeps the
		 * target; on one the level it recorded is this pass's cut, and
		 * the target is that cut's snapshot only once retaken
		 * (doc/LEASE_PROTOCOL_DESIGN.md, sections 3 and 11), so it is
		 * deleted as at an unpruned verification, ahead of the level
		 * (M1, above).
		 */
		if (whole || sliced)
			thr->pruned_since = 0;
		else
			++thr->pruned_since;
		if (whole && replica)
			thr->whole_term = (uint64_t)lterm + 1;
		if (!whole) {
			if (hammer2_debug & 0x8000) {
				if (credit)	/* XXX Linux: step 7b */
					kprintf("syncsnap: pruned verification clindex %d credited, %d since unpruned\n",
					    idx, thr->pruned_since);
				else	/* XXX Linux: N8d, the target outlives it */
					kprintf("syncsnap: pruned verification clindex %d keeps %s, %d since taken\n",
					    idx, tname, thr->pruned_since);
			}
#if defined(HAMMER2_LOCKDEBUG)
			if (hammer2_sync_prune_alter > 0 && thr->dbg_range_set) {
				--hammer2_sync_prune_alter;
				hammer2_sync_prune_alter_key(thr, list);
			}
#endif
		}
	} else if (detached) {
		/*
		 * XXX Linux: 1b, see above.  The target stands, and the next
		 * pass decides afresh; read apart from a pass that ran out of
		 * rounds.
		 */
		thr->tgt_left = 0;
		kprintf("syncsnap: detached clindex %d rounds %d acted %d\n",
		    idx, round, list->acted);
	} else if (error == 0 && list->kept) {
		/*
		 * Unverified, the rounds ended on a kept key: one the cut kept,
		 * or one kept as newer in a round that acted or failed.  Read
		 * apart from one out of rounds; no unmount deletes the target.
		 */
		thr->tgt_left = 0;
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: newer clindex %d rounds %d kept %d "
			    "acted %d\n",
			    idx, round, list->kept, list->acted);
	} else if (error == HAMMER2_ERROR_EINPROGRESS) {
		/*
		 * The thread was asked to stop mid-pass (an unmount of its
		 * device, a remaster); the target stands and the next thread
		 * finds it.  Read apart from a pass that ran out of rounds.
		 */
		thr->tgt_left = 0;
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: interrupted clindex %d rounds %d "
			    "acted %d\n", idx, round, list->acted);
	} else {
		thr->tgt_left = 0;	/* the target stands */
		kprintf("syncsnap: unverified clindex %d rounds %d acted %d "
		    "failed %d error %d\n",
		    idx, round, list->acted, list->failed, error);
	}

	/*
	 * Every chain of the snapshot was dropped with the scan and the
	 * pass's flush has run; the snapshot can go.  One the lock refuses
	 * is the next pass's stale one.
	 */
#if defined(HAMMER2_LOCKDEBUG)
	/* Linux: see hammer2_snapdel_hold_ms; the snapshot's chain holds the device */
	if (hammer2_dev_is_conn(snap_pmp->pfs_hmps[0]))
		HAMMER2_DEBUG_HOLD(hammer2_snapdel_hold_ms, "snapshot delete");
#endif
	thr->snap_clid = snap_pmp->pfs_clid;	/* Linux: read while it stands */
	/*
	 * XXX Linux: the snapshot's own device, read with the id above while
	 * the pass's hold stands.  The hold ends here and the PFS is not
	 * read again: a delete by name may free it before the one below
	 * takes the lock, which then finds nothing of the name.
	 */
	hmp = snap_pmp->pfs_hmps[0];
	if (root_src)
		hammer2_chain_drop_unhold(root_src);
	atomic_add_int(&snap_pmp->pass_hold, -1);
	derror = hammer2_sync_pfs_delete(thr, hmp, name, 0);
	if (derror && (hammer2_debug & 0x8000))
		kprintf("syncsnap: delete %s error %d\n", name, derror);
	/*
	 * A refused delete is recorded, with the snapshot's cluster id
	 * above.  When the lock that refused it is an unmount's, the unmount
	 * deletes the snapshot under that lock once this thread is frozen
	 * (hammer2_sync_snap_cleanup()); after any other holder the next pass
	 * does, before it takes its own.  Measured 2026-10-18: the final
	 * unmount of a run left `CL.h2sync-src` on the master's media, 40039
	 * inodes counted twice.
	 */
	thr->snap_left = derror ? m + 1 : 0;
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: end clindex %d\n", idx);

	return (error);
}

/*
 * XXX Linux: delete the snapshots a frozen thread's last pass left behind
 * for want of the lock, see hammer2_sync_pass_snap(): the source snapshot,
 * and the target snapshot only when the pass had verified, since an
 * unverified pass keeps it on purpose.  Called by hammer2_pfsfree_scan()
 * under hammer2_mntlk, with the thread frozen and the element names
 * intact.  Returns 1 when a PFS was removed from hammer2_pfslist, so the
 * caller can restart its walk of that list.
 */
static int
hammer2_sync_snap_cleanup_one(hammer2_thread_t *thr, int m,
    const char *suffix, const struct uuid *clid)
{
	hammer2_pfs_t *pmp = thr->pmp;
	hammer2_dev_t *hmp;
	char name[HAMMER2_INODE_MAXNAME];
	int n, error;

	n = snprintf(name, sizeof(name), "%s%s", pmp->pfs_names[thr->clindex],
	    suffix);
	if (n < 0 || n >= (int)sizeof(name))
		return (0);
	/*
	 * The source snapshot's own device, found by the snapshot's cluster
	 * id: a remote source's is the link's, which slot m no longer names
	 * once the link has ended or been made again.  The target's is the
	 * slave's own.
	 */
	hmp = clid ? hammer2_pfs_dev_byclid(clid) : NULL;
	if (hmp == NULL)
		hmp = pmp->pfs_hmps[m];
	if (hmp == NULL)
		return (0);
	error = hammer2_pfs_delete_byname(hmp, name, HAMMER2_PFSDEL_LOCKED);
	if (hammer2_debug & 0x8000)
		kprintf("syncsnap: unmount deleted %s error %d\n", name, error);
	return (error == 0);
}

int
hammer2_sync_snap_cleanup(hammer2_thread_t *thr)
{
	hammer2_pfs_t *pmp = thr->pmp;
	int freed = 0;

	if (pmp == NULL || pmp->pfs_names[thr->clindex] == NULL)
		return (0);
	if (thr->snap_left) {
		freed |= hammer2_sync_snap_cleanup_one(thr, thr->snap_left - 1,
		    ".h2sync-src", &thr->snap_clid);
		thr->snap_left = 0;
	}
	/* Linux: or taken for a next pass that never ran */
	if (thr->tgt_left || (thr->tgt_valid && !pmp->tgt_touched)) {
		if (hammer2_sync_snap_cleanup_one(thr, thr->clindex,
		    ".h2sync-tgt", NULL)) {
			freed = 1;
			thr->tgt_valid = 0;
		}
		thr->tgt_left = 0;
	}
	return (freed);
}

/*
 * Primary management thread for an element of a node.  A thread will exist
 * for each element requiring management.
 *
 * No management threads are needed for the SPMP or for any PMP with only
 * a single MASTER.
 *
 * On the SPMP - handles bulkfree and dedup operations
 * On a PFS    - handles remastering and synchronization
 */
void
hammer2_primary_sync_thread(void *arg)
{
	hammer2_thread_t *thr = arg;
	hammer2_deferred_list_t list;
	hammer2_dev_t *wg[HAMMER2_MAXCLUSTER];	/* Linux */
	int error;
	uint32_t flags;
	uint32_t nflags;

	bzero(&list, sizeof(list));
	/*
	 * XXX Linux: a recreated thread's are stale.  hammer2_thr_create()
	 * does not zero the structure, and an element that left and rejoined
	 * is compared with its master once before the idle test is trusted;
	 * a target snapshot it left on media is found by name.
	 */
	thr->snap_cut = 0;
	thr->last_gen = 0;		/* XXX Linux: lever 2, item 4 */
	bzero(&thr->last_blockset, sizeof(thr->last_blockset));
	bzero(&thr->last_meta, sizeof(thr->last_meta));
	thr->tgt_valid = 0;
	thr->tgt_left = 0;
	thr->lock_busy = 0;		/* Linux */
	thr->pruned_since = 0;		/* XXX Linux: lever 2's audit */
	thr->whole_term = 0;		/* XXX Linux: 7b */
	thr->audit_key = HAMMER2_KEY_MIN;	/* Linux */
	thr->have_tid = 0;		/* Linux */
	thr->hinted = 0;		/* Linux */
	thr->born_done = 0;		/* Linux */
	thr->commit_seen = errseq_sample(&thr->pmp->fsync_err);	/* Linux */
	thr->p3 = 0;			/* Linux */
#if defined(HAMMER2_LOCKDEBUG)
	thr->dbg_nverified = 0;		/* Linux */
#endif

	for (;;) {
		flags = thr->flags;
		cpu_ccfence();

		/*
		 * Handle stop request
		 */
		if (flags & HAMMER2_THREAD_STOP)
			break;

		/*
		 * Handle freeze request
		 */
		if (flags & HAMMER2_THREAD_FREEZE) {
			nflags = (flags & ~(HAMMER2_THREAD_FREEZE |
					    HAMMER2_THREAD_WAITING)) |
				 HAMMER2_THREAD_FROZEN;
			if (!atomic_cmpset_int(&thr->flags, flags, nflags))
				continue;
			if (flags & HAMMER2_THREAD_WAITING)
				wakeup(&thr->flags);
			continue;
		}

		if (flags & HAMMER2_THREAD_UNFREEZE) {
			nflags = flags & ~(HAMMER2_THREAD_UNFREEZE |
					   HAMMER2_THREAD_FROZEN |
					   HAMMER2_THREAD_WAITING);
			if (!atomic_cmpset_int(&thr->flags, flags, nflags))
				continue;
			if (flags & HAMMER2_THREAD_WAITING)
				wakeup(&thr->flags);
			continue;
		}

		/*
		 * Force idle if frozen until unfrozen or stopped.
		 */
		if (flags & HAMMER2_THREAD_FROZEN) {
			nflags = flags | HAMMER2_THREAD_WAITING;

			/* XXX Linux: tsleep_interlock() and PINTERLOCKED */
			if (atomic_cmpset_int(&thr->flags, flags, nflags))
				tsleep_word(&thr->flags, nflags, 0, "frozen", 0);
			continue;
		}

		/*
		 * Reset state on REMASTER request
		 */
		if (thr->flags & HAMMER2_THREAD_REMASTER) {
			nflags = flags & ~HAMMER2_THREAD_REMASTER;
			if (atomic_cmpset_int(&thr->flags, flags, nflags)) {
				/* reset state here */
			}
			continue;
		}

		/*
		 * Linux: a lease holder's hint, cleared before the pass it
		 * asks for, so one landing during that pass runs one more.
		 */
		if (flags & HAMMER2_THREAD_HINT) {
			nflags = flags & ~HAMMER2_THREAD_HINT;
			if (atomic_cmpset_int(&thr->flags, flags, nflags))
				thr->hinted = 1;	/* until answered */
			continue;
		}

		/*
		 * Synchronization scan.
		 *
		 * XXX Linux: one pass, live or from a snapshot of the master
		 * element; the pass body is hammer2_sync_pass() below.
		 */
		/*
		 * XXX Linux: the pass writes its element through chain calls
		 * and its own flush, which nothing refuses on a device opened
		 * read-only, a CL mounted with no read-write PFS beside it,
		 * and the block layer does not consult the open mode, so the
		 * pass would write a volume whose mount-time recovery never
		 * ran.  It refuses, and says so on every poll.
		 */
		if (!HAMMER2_CTL_NOPASSREFUSE && thr->pmp->pfs_hmps[thr->clindex] &&
		    thr->pmp->pfs_hmps[thr->clindex]->rdonly) {
			pr_warn_ratelimited("hammer2: sync pass refused on clindex %d: device opened read-only\n",
			    thr->clindex);
			error = 0;
		} else if (hammer2_sync_pass_p3(thr, wg, &list)) {
			/*
			 * Linux: an election's rollback runs ahead of the
			 * holder's skip below, since the election sets the
			 * holder before its gather; its answer goes to the
			 * election, not to this loop.
			 */
			error = 0;
		} else if (READ_ONCE(thr->pmp->lease_holder)) {
			/*
			 * Linux: the holder is the source and its own slot takes
			 * no pass in its term (doc/LEASE_PROTOCOL_DESIGN.md,
			 * section 4, route 3); the thread stays for a demotion.
			 * A member's own slot has its thread from its mount or
			 * its row's add (hammer2_lease_thr_start()).
			 */
			pr_info_ratelimited("hammer2: sync pass skipped on clindex %d: lease holder\n",
			    thr->clindex);
			error = 0;
		} else if (!hammer2_sync_mntlk(thr)) {
			/*
			 * Linux: the device gate's walk below needs the lock,
			 * which a thread an unmount waits on must not sleep on;
			 * the pass is tried again shortly, not at the poll.
			 */
			error = 0;
		} else {
			/*
			 * Linux: the pass writes its target and a local
			 * source, which a freeze of any PFS mounted on either
			 * refuses (hammer2_pfs_wbegin()).
			 */
			error = hammer2_pfs_wbegin(thr->pmp, wg);
			/*
			 * Linux: a lease replica with no source asks its links
			 * for one at each poll until a member may be
			 * (hammer2_remote_lease_source()), whether or not it
			 * can copy one: the holder's term rests on its
			 * renewals.  A SLAVE beside a lease asks as it does.
			 */
			if ((READ_ONCE(thr->pmp->lease_replica) ||
			    hammer2_lease_follower(thr->pmp)) &&
			    !hammer2_remote_has_slot(thr->pmp))
				hammer2_lease_reregister(thr->pmp, 1);
			hammer2_lk_unlock(&hammer2_mntlk);
			if (error) {
				pr_info_ratelimited("hammer2: sync pass refused on clindex %d: a device of the PFS is frozen\n",
				    thr->clindex);
				error = 0;
			} else {
				/* XXX Linux: see hammer2_pfs.slave_missed */
				if (READ_ONCE(thr->pmp->slave_missed) &
				    (1U << thr->clindex)) {
					atomic_clear_32(&thr->pmp->slave_missed,
					    1U << thr->clindex);
					thr->missed = 2;
					pr_info_ratelimited("hammer2: sync clindex %d: a change reached one of master and slave alone, comparing every inode\n",
					    thr->clindex);
				}
				if (thr->missed)
					thr->rescan_all = 1;
				if (hammer2_sync_snapshot)
					error = hammer2_sync_pass_snap(thr, &list);
				else
					error = hammer2_sync_pass_live(thr, &list);
				/* XXX Linux: snap_cut is no part of a live pass */
				if (!hammer2_sync_snapshot && error == 0 &&
				    list.failed == 0)
					thr->missed = 0;
				hammer2_pfs_wend(wg);
			}
		}

		if (error && error != HAMMER2_ERROR_EINPROGRESS)
			kprintf("hammer2_sync_slaves: error %d\n", error);

		if (hammer2_mapped_refresh(thr->pmp))	/* Linux */
			thr->lock_busy = 1;	/* tried again shortly */

		/*
		 * Wait for event, or 5-second poll.
		 */
		nflags = flags | HAMMER2_THREAD_WAITING;
		/* XXX Linux: tsleep_interlock(), see hammer2_os.h */
		if (atomic_cmpset_int(&thr->flags, flags, nflags)) {
			tsleep_word(&thr->flags, nflags, 0, "h2idle",
			    thr->lock_busy ? hz / 20 + 1 : hz * 5);	/* Linux: lock_busy */
		}
		thr->lock_busy = 0;
	}
	thr->td = NULL;
	hammer2_thr_signal(thr, HAMMER2_THREAD_STOPPED);
	/* thr structure can go invalid after this point */
}

#if 0
/*
 * Given a locked cluster created from pmp->iroot, update the PFS's
 * reporting status.
 */
static
void
hammer2_update_pfs_status(hammer2_thread_t *thr, uint32_t flags)
{
	hammer2_pfs_t *pmp = thr->pmp;

	flags &= HAMMER2_CLUSTER_ZFLAGS;
	if (pmp->cluster_flags == flags)
		return;
	pmp->cluster_flags = flags;

	kprintf("pfs %p", pmp);
	if (flags & HAMMER2_CLUSTER_MSYNCED)
		kprintf(" masters-all-good");
	if (flags & HAMMER2_CLUSTER_SSYNCED)
		kprintf(" slaves-all-good");

	if (flags & HAMMER2_CLUSTER_WRHARD)
		kprintf(" quorum/rw");
	else if (flags & HAMMER2_CLUSTER_RDHARD)
		kprintf(" quorum/ro");

	if (flags & HAMMER2_CLUSTER_UNHARD)
		kprintf(" out-of-sync-masters");
	else if (flags & HAMMER2_CLUSTER_NOHARD)
		kprintf(" no-masters-visible");

	if (flags & HAMMER2_CLUSTER_WRSOFT)
		kprintf(" soft/rw");
	else if (flags & HAMMER2_CLUSTER_RDSOFT)
		kprintf(" soft/ro");

	if (flags & HAMMER2_CLUSTER_UNSOFT)
		kprintf(" out-of-sync-slaves");
	else if (flags & HAMMER2_CLUSTER_NOSOFT)
		kprintf(" no-slaves-visible");
	kprintf("\n");
}
#endif

#if 0
static
void
dumpcluster(const char *label,
	    hammer2_cluster_t *cparent, hammer2_cluster_t *cluster)
{
	hammer2_chain_t *chain;
	int i;

	if ((hammer2_debug & 1) == 0)
		return;

	kprintf("%s\t", label);
	KKASSERT(cparent->nchains == cluster->nchains);
	for (i = 0; i < cparent->nchains; ++i) {
		if (i)
			kprintf("\t");
		kprintf("%d ", i);
		if ((chain = cparent->array[i].chain) != NULL) {
			kprintf("%016jx%s ",
				chain->bref.key,
				((cparent->array[i].flags &
				  HAMMER2_CITEM_INVALID) ? "(I)" : "   ")
			);
		} else {
			kprintf("      NULL      %s ", "   ");
		}
		if ((chain = cluster->array[i].chain) != NULL) {
			kprintf("%016jx%s ",
				chain->bref.key,
				((cluster->array[i].flags &
				  HAMMER2_CITEM_INVALID) ? "(I)" : "   ")
			);
		} else {
			kprintf("      NULL      %s ", "   ");
		}
		kprintf("\n");
	}
}
#endif

/*
 * Each out of sync node sync-thread must issue an all-nodes XOP scan of
 * the inode.  This creates a multiplication effect since the XOP scan itself
 * issues to all nodes.  However, this is the only way we can safely
 * synchronize nodes which might have disparate I/O bandwidths and the only
 * way we can safely deal with stalled nodes.
 *
 * XXX serror / merror rollup and handling.
 */
static int h2dbg_file_nlt;	/* XXX Linux */
static int h2dbg_file_neq;	/* XXX Linux */
static int h2dbg_file_ngt;	/* XXX Linux */
/*
 * XXX Linux: how many copies the action switch below attempted and how many
 * returned non-zero.  The value of nerror is discarded (see the comment at
 * the discard), so a copy that fails leaves no trace and the pass still
 * stamps the element root's modify_tid, after which every later pass reads
 * want_update == 0 and does not retry.  These separate the two candidates
 * for the interrupted pass's shortfall: a copy that failed and was masked,
 * or a pass that never reached the missing inodes.  Debug reads them from
 * the same print as the file-key counters; not in any shipped path.
 */
static int h2dbg_act_tried;	/* XXX Linux */
static int h2dbg_act_failed;	/* XXX Linux */
static int h2dbg_act_last;	/* XXX Linux: the most recent non-zero nerror */
static int h2dbg_act_replace;	/* XXX Linux: the two arms a first pass never takes */
static int h2dbg_act_destroy;	/* XXX Linux */
static int h2dbg_rescan;	/* XXX Linux: scans the rescan set asked for */
static int h2dbg_newer_kept;	/* XXX Linux: n < 0 with the chain newer, kept */

#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: sync_live_defer_inum and sync_live_defer_hold_ms, see
 * hammer2_vfsops.c.  The live arm replaces the named inode although its
 * tids are equal, and holds its slave chain locked ahead of the deferral,
 * once.
 */
static int
hammer2_sync_live_defer_forced(int snap, hammer2_chain_t *focus)
{
	return (!snap && focus->bref.type == HAMMER2_BREF_TYPE_INODE &&
	    READ_ONCE(hammer2_sync_live_defer_hold_ms) != 0 &&
	    focus->bref.key == READ_ONCE(hammer2_sync_live_defer_inum));
}

static void
hammer2_sync_live_defer_hold(hammer2_chain_t *focus)
{
	if (!hammer2_sync_live_defer_forced(0, focus))
		return;
	HAMMER2_DEBUG_HOLD(hammer2_sync_live_defer_hold_ms, "sync live defer");
	WRITE_ONCE(hammer2_sync_live_defer_hold_ms, 0);
}

/* Linux: sync_stamp_hold_ms, see hammer2_vfsops.c */
static void
hammer2_sync_stamp_hold(hammer2_key_t inum)
{
	if (READ_ONCE(hammer2_sync_stamp_hold_ms) == 0 ||
	    inum != READ_ONCE(hammer2_sync_live_defer_inum))
		return;
	HAMMER2_DEBUG_HOLD(hammer2_sync_stamp_hold_ms, "sync stamp");
	WRITE_ONCE(hammer2_sync_stamp_hold_ms, 0);
}
#else
#define hammer2_sync_live_defer_forced(snap, focus)	0	/* Linux */
#define hammer2_sync_live_defer_hold(focus)	((void)0)	/* Linux */
#define hammer2_sync_stamp_hold(inum)	((void)(inum))	/* Linux */
#endif

/*
 * Linux: whether a data block or directory entry of this element is the
 * source's, told by what its blockref says of the content and not by its
 * tid, for a compare that cannot rest on one: two holders' counters both
 * start past the same cut, so each may have written the key at one tid.  A
 * copy keeps its source's methods, so its check code is the source's too.
 * A block with no check code cannot be told and reads as another.  An inode
 * is not judged: a first pass stamps each from its source whole, and
 * hammer2_sync_table_foreign() finds the one that cannot be.
 */
static int
hammer2_sync_leaf_same(hammer2_chain_t *chain, hammer2_chain_t *focus)
{
	const hammer2_blockref_t *a = &chain->bref, *b = &focus->bref;

	if (b->type != HAMMER2_BREF_TYPE_DATA &&
	    b->type != HAMMER2_BREF_TYPE_DIRENT)
		return (1);
	if (a->type != b->type || a->methods != b->methods ||
	    chain->bytes != focus->bytes)
		return (0);
	if (b->type == HAMMER2_BREF_TYPE_DIRENT) {
		if (bcmp(&a->embed, &b->embed, sizeof(a->embed)))
			return (0);
		if (chain->bytes == 0)	/* the name is in the check area */
			return (!bcmp(&a->check, &b->check, sizeof(a->check)));
	}
	switch (HAMMER2_DEC_CHECK(b->methods)) {
	case HAMMER2_CHECK_ISCSI32:
		return (a->check.iscsi32.value == b->check.iscsi32.value);
	case HAMMER2_CHECK_XXHASH64:
		return (a->check.xxhash64.value == b->check.xxhash64.value);
	case HAMMER2_CHECK_SHA192:
		return (!bcmp(a->check.sha192.data, b->check.sha192.data,
		    sizeof(a->check.sha192.data)));
	default:
		return (0);
	}
}

/*
 * XXX Linux: the source's next key within a piece of its scan, or ENOENT at
 * the piece's end, xop->key_end.  Past that key an element of several may
 * have stopped where another fed on, so a key there, or a disagreement on
 * one, belongs to the next piece, as at a readdir's rkey.
 */
static int
hammer2_sync_scan_collect(hammer2_xop_scanall_t *xop, hammer2_key_t last)
{
	int error = hammer2_xop_collect(&xop->head, 0);

	if (xop->key_end >= last)
		return (error);
	if (error == 0 && xop->head.cluster.focus->bref.key > xop->key_end)
		return (HAMMER2_ERROR_ENOENT);
	if (error == HAMMER2_ERROR_EDEADLK &&
	    xop->head.collect_key - 1 > xop->key_end)
		return (HAMMER2_ERROR_ENOENT);
	return (error);
}

/*
 * XXX Linux: ip is the inode scanned, this PFS's on the live path and the
 * snapshot PFS's on a snapshot pass, and the source is read through its
 * cluster's XOPs either way.  On a snapshot pass the slave is no element of
 * that inode and is found by inode number and the pinned slave chain
 * (NULL for the root); see hammer2_sync_slave_chain() above and
 * doc/SYNC_DESIGN.md.  The compare loop and the three arms are the same
 * code on both.
 */
static
int
hammer2_sync_slaves(hammer2_thread_t *thr, hammer2_inode_t *ip,
		    hammer2_key_t inum, hammer2_chain_t *pin,
		    hammer2_deferred_list_t *list, int isroot)
{
	hammer2_xop_scanall_t *xop;
	hammer2_chain_t *parent;
	hammer2_chain_t *chain;
	hammer2_pfs_t *pmp;
	hammer2_key_t key_next;
	hammer2_tid_t sync_tid;
	hammer2_tid_t slave_tid;	/* XXX Linux: this element's inode chain tid */
	hammer2_tid_t have_tid;	/* Linux: see hammer2_scan_have() */
	hammer2_chain_t *held;	/* Linux: the source's, loaded after all */
	int lacking;		/* Linux: how many were */
	int needrescan;
	int want_update;
	int serror;		/* slave error */
	int merror;		/* master error (from xop_collect) */
	int nerror;		/* temporary error */
	int idx;
	int n;
	int snap;		/* XXX Linux: ip is the snapshot's, see below */
	int iters;		/* XXX Linux: loop turns, per pass */
	int exit_reason;	/* XXX Linux: which break left the loop */
	int swept;		/* XXX Linux: sweep destroys this pass */
	int nfail;		/* XXX Linux: this call's kept or failed keys */
	hammer2_key_t lastsrc = 0;	/* XXX Linux: see the sweep's destroy */
	hammer2_key_t rinum;	/* XXX Linux: the inode's number on both sides */
	u64 t_start, t_fed, t_first, t_end;	/* XXX Linux: root scan, ns */
	int fifo;		/* XXX Linux: the FIFO's size at the scan's end */
	int rootcall;		/* XXX Linux: see hammer2_deferred_list.walks */
	hammer2_key_t beg;	/* XXX Linux: the piece's first key, both sides */
	hammer2_key_t end;	/* XXX Linux: and its last */
	hammer2_key_t last;	/* XXX Linux: the scan's, see list->root_last */
	int piece = 0;		/* XXX Linux: see next_piece */
	int acted;		/* XXX Linux: list->acted before this turn's arm */
	hammer2_key_t kact;	/* XXX Linux: the key this turn's arm acts on */

	pmp = thr->pmp;
	rootcall = (isroot && list->root_call);
	beg = rootcall ? list->root_beg : HAMMER2_KEY_MIN;
	last = rootcall ? list->root_last : HAMMER2_KEY_MAX;
	/*
	 * XXX Linux: on a snapshot pass the inode scanned belongs to the
	 * snapshot PFS, so the two XOPs below read the snapshot's tree through
	 * the same code that reads the live masters', and the slave, which is
	 * no element of that inode, is addressed by inode number instead; see
	 * hammer2_sync_pass_snap() and hammer2_sync_slave_chain().  The live
	 * path is unchanged: ip is this PFS's inode and holds every element.
	 */
	snap = (ip->pmp != pmp);
	idx = thr->clindex;	/* cluster node we are responsible for */
	needrescan = 0;
	want_update = 0;
	sync_tid = 0;
	slave_tid = 0;		/* XXX Linux */
	chain = NULL;
	parent = NULL;
	nfail = rootcall ? list->root_nfail : 0;	/* XXX Linux */
	rinum = ip->meta.inum;	/* XXX Linux: the snapshot's inode has the master's */

#if 0
	/*
	 * Nothing to do if all slaves are synchronized.
	 * Nothing to do if cluster not authoritatively readable.
	 */
	if (pmp->cluster_flags & HAMMER2_CLUSTER_SSYNCED)
		return(0);
	if ((pmp->cluster_flags & HAMMER2_CLUSTER_RDHARD) == 0)
		return(HAMMER2_ERROR_INCOMPLETE);
#endif

	merror = 0;

	/*
	 * XXX Linux: the failing run's passes each take one action and return,
	 * and nothing records why.  iters counts the loop's turns and
	 * exit_reason names the break that left it: 1 and 2 are the loop-head
	 * ends (both scans done, or the XOP errored), 3 is the deferral
	 * threshold.  Printed with the file-key counters once per pass.
	 */
	iters = 0;
	exit_reason = 0;
	swept = 0;
	/*
	 * Resolve the root inode of the PFS and determine if synchronization
	 * is needed by checking modify_tid.
	 *
	 * Retain the synchronization TID from the focus inode and use it
	 * later to synchronize the focus inode if/when the recursion
	 * succeeds.
	 */
	{
		hammer2_xop_ipcluster_t *xop2;
		hammer2_chain_t *focus;

		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		xop2 = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
		/*
		 * XXX Linux: on a snapshot pass the inode's cluster is the
		 * snapshot's one element, and this element's index names
		 * nothing in it; excluding that index would exclude the
		 * snapshot itself whenever this element is element 0.
		 */
		hammer2_xop_start_except(&xop2->head, &hammer2_ipcluster_desc,
					 snap ? -1 : idx);
		hammer2_inode_unlock(ip);
		merror = hammer2_xop_collect(&xop2->head, 0);
		/*
		 * XXX Linux: a source that could not be read is a pass that
		 * cannot verify, not a skipped inode; see list->failed.
		 */
		if (merror)
			list->failed = 1;
		if (merror == 0 && (focus = xop2->head.cluster.focus) != NULL) {
			sync_tid = focus->bref.modify_tid;
			if (snap) {
				chain = hammer2_sync_slave_chain(thr, inum, pin,
				    isroot, &parent, list);
			} else {
				chain = hammer2_inode_chain_and_parent(ip, idx,
							    &parent,
							    HAMMER2_RESOLVE_ALWAYS |
							    HAMMER2_RESOLVE_SHARED);
				/* Linux: skipped below, so the pass cannot verify */
				if (chain == NULL)
					list->failed = 1;
			}
			/*
			 * XXX Linux: the carried code read
			 * `chain->bref.modify_tid` on the line above its own
			 * `if (chain)` test, so a NULL chain was a null-ptr
			 * deref rather than a skipped update.
			 *
			 * Which way the NULL case should go has now been
			 * measured both ways, and neither is right, because
			 * neither is where the defect is.  Returning 1 (ask for
			 * the update) sends the inode into the scan below, which
			 * does `parent = hammer2_inode_chain()` at
			 * hammer2_synchro.c:556 and then
			 * `hammer2_chain_lookup(&parent, ...)` with that NULL,
			 * faulting at +0x28.  Returning 0 (skip) silently loses
			 * the element (the pass now fails for it): measured on the 2026-10-13 images as
			 * 4,000 inodes and 4,000 data blocks absent from the
			 * slave while all 4,801 dirents arrived.  0 is the state
			 * this tree ships, because a fault on the sync thread
			 * never sets HAMMER2_THREAD_FROZEN and the unmount then
			 * waits for it in a loop with no bound: that run hung
			 * past 1500 s, which is worse than a copy that does not
			 * converge.
			 *
			 * An empty element is created when a chain cannot be
			 * placed, which left the destination's cluster element
			 * unbuilt.  Two things fixed that and neither is here.
			 * The split bound in hammer2_chain_create_indirect()
			 * sizes the new block one radix level under its parent,
			 * so no block is built that its parent cannot hold and
			 * the guard that used to refuse them does not fire: the
			 * run of 2026-10-13 records 0 refusals and 0 calls to
			 * create_indirect across its passes, against 340 and
			 * 536026 before the bound.  The clamp in
			 * hammer2_sync_insert() narrows a copied radix to the
			 * receiving parent's.
			 *
			 * This ternary is not either of those.  It keeps a copy
			 * off a NULL element when one still arises, and what it
			 * avoids is a fault on the sync thread, which never sets
			 * HAMMER2_THREAD_FROZEN and leaves the unmount waiting
			 * in a loop with no bound.
			 */
			slave_tid = chain ? chain->bref.modify_tid : 0;
			want_update = chain ? (chain->bref.modify_tid != sync_tid) : 0;
			/*
			 * XXX Linux: or the rescan set asks for it, the tids
			 * agreeing by the flush's propagation and not by a clean
			 * scan; see hammer2_thread.rescan.  Or the call goes on
			 * with a root walk the round began, see list->root_cont.
			 */
			if (chain && rootcall && list->root_cont &&
			    !list->root_stamp)
				want_update = 1;
			if (chain && want_update == 0 &&
			    hammer2_sync_rescan_wanted(thr, rinum)) {
				want_update = 1;
				atomic_add_int(&h2dbg_rescan, 1);
			}
			/*
			 * XXX Linux: on a snapshot pass an inode the frontend
			 * wrote after the snapshot was taken is ahead of it, as
			 * is one the slave's flush raised over a master inode
			 * lagging its children.  A scan would keep each newer
			 * key and put back each one the frontend deleted, the
			 * insert arm having nothing to compare a missing key
			 * against; the inode is skipped and counted as kept,
			 * which ends the rounds and not the verdict (kept_cut).
			 * The root is not tested: its snapshot tid is a fresh
			 * one on another counter.
			 */
			/*
			 * Linux: P3 (hammer2_sync_pass_p3()) rolls the element
			 * back to its target, so an inode the element changed at
			 * or after the recorded cut is compared and never kept.
			 */
			if (thr->p3 && chain && slave_tid >= thr->p3_cut)
				want_update = 1;
			if (snap && !isroot && chain && slave_tid > sync_tid &&
			    !(thr->missed && slave_tid < thr->snap_cut) &&
			    !thr->p3) {
				want_update = 0;
				++list->kept;
				if (hammer2_debug & 0x8000)
					kprintf("syncsnap: newer inode %016llx\n",
					    (long long)rinum);
			}
			if (chain) {
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
				chain = NULL;
			}
			if (parent) {
				hammer2_chain_unlock(parent);
				hammer2_chain_drop(parent);
				parent = NULL;
			}
		}
		hammer2_xop_retire(&xop2->head, HAMMER2_XOPMASK_VOP);
	}

	if (want_update == 0)
		return(0);

	/*
	 * XXX Linux: the root's stamp alone, in place of the root rescan
	 * after the drain; see hammer2_sync_pass().
	 */
	if (rootcall && list->root_stamp) {
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: root stamp without a rescan\n");
		goto stamp;
	}

	/*
	 * XXX Linux: the source is scanned in pieces of HAMMER2_SCAN_LIMIT, one
	 * XOP each, and the loop below runs once a piece over the keys that XOP
	 * covered, both sides.  See hammer2_xop_scanall() for the reason.
	 */
	t_fed = t_first = 0;
	t_start = ktime_get_ns();
	/* Linux: a file has what it was stamped with, the root its last cut */
	have_tid = !snap || thr->p3 || thr->missed ? 0 : !isroot ? slave_tid :
	    thr->rescan_now ? 0 : thr->have_tid;
	lacking = 0;
next_piece:
	/*
	 * The inode is left unlocked during the scan.  Issue a XOP
	 * that does *not* include our cluster index to iterate
	 * properly synchronized elements and resolve our cluster index
	 * against it.
	 */
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
	xop->key_beg = beg;	/* XXX Linux: HAMMER2_KEY_MIN, but see beg */
	xop->key_end = last;	/* XXX Linux: HAMMER2_KEY_MAX, but see last */
	xop->limit = HAMMER2_SCAN_LIMIT;	/* XXX Linux */
	xop->resolve_flags = HAMMER2_RESOLVE_SHARED |
			     HAMMER2_RESOLVE_ALWAYS;
	xop->lookup_flags = HAMMER2_LOOKUP_SHARED |
			    HAMMER2_LOOKUP_NODIRECT |
			    HAMMER2_LOOKUP_ALWAYS;
	/*
	 * XXX Linux: lever 2, on a snapshot pass's source scan alone
	 * (doc/SYNC_DESIGN.md, the amendment's item 8).  A source behind a
	 * connection gets the threshold in the long scan request, which
	 * its master honors only as a candidate it sent on that link
	 * (doc/CLUSTER_PROTOCOL_DESIGN.md, "Lever 2 over the wire").
	 */
	xop->prune_tid = snap ? list->prune_tid : 0;
	xop->have_tid = have_tid;	/* Linux */
	xop->ahead = list->ahead;	/* Linux: the first piece's */
	list->ahead = NULL;
	/*
	 * XXX Linux: the storage functions run inline to their end inside
	 * the start (hammer2_admin.c), so the start's time is the feed's,
	 * printed with the root scan's line below, its first piece's.
	 */
	hammer2_xop_start_except(&xop->head, &hammer2_scanall_desc,
				 snap ? -1 : idx);	/* XXX Linux: see above */
	hammer2_remote_ahead_end(xop->ahead);	/* Linux: its link has ended */
	xop->ahead = NULL;
	end = xop->key_end;	/* XXX Linux: the last key every element covered */
	if (piece == 0)
		t_fed = ktime_get_ns();
	if (snap) {
		/*
		 * XXX Linux: the slave's inode chain is found under this
		 * element once the snapshot's inode is unlocked, so that no
		 * lock of the snapshot's tree is held while one of this tree's
		 * is taken.  The chain lock classes carry a chain's type and
		 * level and not which tree it is in, see hammer2_os.h, and the
		 * two trees have the same shape; the scan itself holds the
		 * snapshot's chains the way the FIFO holds a master's, held
		 * and not locked.
		 */
		hammer2_chain_t *pparent;

		hammer2_inode_unlock(ip);
		parent = hammer2_sync_slave_chain(thr, inum, pin, isroot,
		    &pparent, list);
		if (pparent) {
			hammer2_chain_unlock(pparent);
			hammer2_chain_drop(pparent);
		}
	} else {
		parent = hammer2_inode_chain(ip, idx,
					     HAMMER2_RESOLVE_ALWAYS |
					     HAMMER2_RESOLVE_SHARED);
		hammer2_inode_unlock(ip);
	}

	/*
	 * XXX Linux: an inode with no chain on this element cannot be
	 * scanned, and hammer2_chain_lookup() faults on the NULL parent.
	 * The pass fails and the inode is not stamped, so the next pass
	 * reaches it again.
	 */
	if (parent == NULL) {
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		list->failed = 1;
		return (HAMMER2_ERROR_EIO);
	}

	chain = hammer2_chain_lookup(&parent, &key_next,
				     beg, end,	/* XXX Linux */
				     &serror,
				     HAMMER2_LOOKUP_SHARED |
				     HAMMER2_LOOKUP_NODIRECT |
				     HAMMER2_LOOKUP_NODATA);
	merror = hammer2_sync_scan_collect(xop, last);	/* XXX Linux */
	if (piece == 0)
		t_first = ktime_get_ns();
	/*
	 * XXX Linux: the root scan's line; one per deferred inode was 20000
	 * lines a copy pass on a serial console (2026-10-18).  A resumed
	 * scan names the key it began at, and the line is the first piece's.
	 */
	if ((hammer2_debug & 0x8000) && isroot && piece == 0) {
		/* XXX Linux: %jx, which printk does not implement */
		kprintf("START_SCAN IP=%016llx chain=%p (%016llx) end %016llx beg %016llx\n",
			ip->meta.name_key, chain,
			(chain ? chain->bref.key : -1), (long long)last,
			(long long)beg);
	}

	for (;;) {
		/*
		 * We are done if our scan is done and the XOP scan is done.
		 * We are done if the XOP scan failed (that is, we don't
		 * have authoritative data to synchronize with).
		 */
		int advance_local = 0;
		int advance_xop = 0;
		int dodefer = 0;
		int range;		/* XXX Linux: lever 2, see the range arm */
		hammer2_key_t skip_beg = 0;	/* XXX Linux: and where it goes on */
		int skip_local = 0;	/* XXX Linux */
		hammer2_chain_t *focus;

		++iters;
		/*
		 * XXX Linux: a slave key past the call's last, which only
		 * hammer2_sync_destroy()'s reposition to HAMMER2_KEY_MAX can
		 * return, ends the local side, or a narrowed round's sweep
		 * would destroy keys it was never given; see list->root_last.
		 */
		if (chain && chain->bref.key > end) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			chain = NULL;
		}
		if (chain == NULL && merror == HAMMER2_ERROR_ENOENT) {
			exit_reason = 1;
			break;
		}
		if (merror && merror != HAMMER2_ERROR_ENOENT) {
			exit_reason = 2;
			break;
		}

		/*
		 * Compare
		 */
		if (chain && merror == HAMMER2_ERROR_ENOENT) {
			/*
			 * If we have local chains but the XOP scan is done,
			 * the chains need to be deleted.
			 *
			 * XXX Linux: this is the sweep, and the counter for it
			 * belongs here.  It was first placed in the `n < 0` arm
			 * on `merror == HAMMER2_ERROR_ENOENT`, which this path
			 * never reaches with: the arm runs with the same merror,
			 * so the test was true only if the counter was already in
			 * the arm, and the arm is entered from here with `n` set
			 * rather than from the compare.  The counter read 0 in
			 * every run, and two entries were written retracting the
			 * sweep on the strength of that 0.  Counted here, where
			 * the sweep decides to delete, it can only be 0 if the
			 * sweep does not run.
			 */
			++swept;
			n = -1;
			focus = NULL;
		} else if (chain == NULL) {
			/*
			 * If our local scan is done but the XOP scan is not,
			 * we need to create the missing chain(s).
			 */
			n = 1;
			focus = xop->head.cluster.focus;
		} else {
			/*
			 * Otherwise compare to determine the action
			 * needed.
			 */
			focus = xop->head.cluster.focus;
			n = hammer2_chain_cmp(chain, focus);
		}
		if (focus)	/* XXX Linux: the source's last key, for the sweep */
			lastsrc = focus->bref.key;
		/*
		 * XXX Linux: lever 2's range record, the one indirect block a
		 * source scan feeds; see hammer2_chain_lookup_core().
		 */
		range = (focus != NULL &&
		    focus->bref.type == HAMMER2_BREF_TYPE_INDIRECT);
		acted = list->acted;	/* XXX Linux: see list->narrow */
		/*
		 * Linux: a block or inode said to be here is not, or is looked
		 * into all the same.  Its data is held for the arms, which read
		 * it with no lock.  After a copy cut short, whose flush raised
		 * the file's id past what it had, each block would be asked for
		 * like this, so the next pieces come whole.  A scan asked ahead
		 * named what it had by itself (hammer2_sync_ahead()), so a pass
		 * that compares every block finds some it did not say it had.
		 */
		held = NULL;
		if (focus && n >= 0 && focus->data == NULL &&
		    (focus->bref.type == HAMMER2_BREF_TYPE_DATA ||
		    focus->bref.type == HAMMER2_BREF_TYPE_INODE) &&
		    (!hammer2_scan_have(&focus->bref, xop->have_tid) ||
		    n > 0 || chain->bref.modify_tid != focus->bref.modify_tid ||
		    (focus->bref.type == HAMMER2_BREF_TYPE_INODE &&
		    hammer2_sync_rescan_wanted(thr, focus->bref.key)))) {
			held = focus;
			hammer2_chain_lock(held, HAMMER2_RESOLVE_ALWAYS |
			    HAMMER2_RESOLVE_SHARED);
			hammer2_chain_ref_hold(held);
			hammer2_chain_unlock(held);
			if (++lacking == 8)
				have_tid = 0;
			if (held->error || held->data == NULL) {
				hammer2_chain_drop_unhold(held);
				list->failed = 1;
				++nfail;
				merror = HAMMER2_ERROR_EIO;
				exit_reason = 7;
				break;
			}
		}
		kact = (n < 0 && chain) ? chain->bref.key :
		    (focus ? focus->bref.key : 0);

		/*
		 * XXX Linux: the instrument the six refuted changes assumed.
		 * Every arm below decides whether an inode is copied, replaced,
		 * deleted or left alone, and no reading so far has said WHICH arm
		 * the file keys take.  A directory holding 4001 entries has its
		 * file keys in the hash space above the inode-number range, and
		 * the counts of `sync_insert` say those keys are offered 4001
		 * times while only 75 inode-type chains are created, so the arm
		 * taken for them is the question, not the mechanism behind the
		 * arm.
		 *
		 * keybits 0 with a key above 2^63 is a file hash: inode numbers
		 * are small and directories hash to the top of the space.  The
		 * three counters are printed once per pass at the end of the root
		 * scan rather than per key, since a per-key print is the console
		 * flood this file already carries two of.
		 */
		{
			uint64_t kh = (focus ? focus->bref.key :
			    (chain ? chain->bref.key : 0));
			if ((hammer2_debug & 0x8000) &&
			    !range &&	/* XXX Linux: lever 2, not a key */
			    kh > 0x8000000000000000ULL && kh != 0xffffffffffffffffULL) {
				if (n < 0)
					atomic_add_int(&h2dbg_file_nlt, 1);
				else if (n == 0)
					atomic_add_int(&h2dbg_file_neq, 1);
				else
					atomic_add_int(&h2dbg_file_ngt, 1);
			}
		}

		/*
		 * Take action based on comparison results.
		 */
		/*
		 * XXX Linux: the per-iteration state of the sweep path.  Two fixes
		 * to this path have hung the loop in two different places, and
		 * neither could be diagnosed from the pass totals.  This prints the
		 * values the arm decision was just made from, so the next change is
		 * written against the state rather than a guess about it.  Gated on
		 * 0x10000, a bit no other print in this file uses.  Read-only.
		 *
		 * MEASURED 2026-10-15, and it disposes of the first version of this
		 * gate: `iters < 64` alone caps the print out of the region the
		 * defect lives in.  The failing run's destroy pass
		 * (`cluster-run-20261015-014720`) ran 3816 turns and destroyed at
		 * the end of them, so the print covered turns 1 to 63 of a pass
		 * whose damage lands at turn ~3800, and every reading taken from it
		 * described the head of a healthy pass.  A turn that is about to
		 * take the `n < 0` arm is the one worth printing and there are few
		 * of them, so it is printed whatever its turn number is.
		 */
		if ((hammer2_debug & 0x10000) && (iters < 64 || n < 0)) {
			kprintf("sweepstate it %d n %d merror %08x "
			    "focus %016llx/%d local %016llx/%d\n",
			    iters, n, merror,
			    (focus ? focus->bref.key : 0),
			    (focus ? focus->bref.type : -1),
			    (chain ? chain->bref.key : 0),
			    (chain ? chain->bref.type : -1));
		}
		if (n < 0) {
			/*
			 * Delete extranious local data.  This will
			 * automatically advance the chain.
			 *
			 * XXX Linux: two ways reach this arm and only one is a
			 * deletion.  The compare arm takes it when the local
			 * chain sorts before the master's focus, which is a real
			 * leftover.  The entry above takes it when the XOP scan
			 * has ended but the local scan has not, and that
			 * end-of-scan is not always an end: hammer2_xop_scanall()
			 * feeds NULL with error 0 when hammer2_inode_chain()
			 * cannot resolve the element, and
			 * hammer2_xop_collect() reads the all-NULL cluster as
			 * ENOENT exactly as it reads a completed scan.  The
			 * pass then deletes every key the element still holds,
			 * including keys the master holds.
			 *
			 * Kept apart on the 2026-10-14 run: `n<0` was 0 for every
			 * pass up to the one that lost keys, which then read
			 * `n<0 66` with `n>0` flat at 57, and the 66 destroys
			 * landed in 3 ms, one per key, with no compare between
			 * them.  A compare arm cannot produce that shape.
			 *
			 * The counters below count and nothing else; the delete
			 * stays on both paths.  Skipping it on the sweep path
			 * livelocked the pass, measured the same day: that path
			 * sets `n = -1` on every iteration by construction, so a
			 * skipped destroy sets neither advance flag and the loop
			 * re-enters with the same chain forever.  The hung-task
			 * report names it, kworker/5:1 blocked in
			 * hammer2_chain_lock under hammer2_inode_chain_flush from
			 * hammer2_vfs_sync_pmp 122 s in, where the pass's own
			 * `START_SCAN` had run 222 s earlier.
			 */
			/*
			 * XXX Linux: on a snapshot pass the test is against the
			 * previous pass's snapshot cut, thr->snap_cut, and not
			 * this inode's tid: a key the frontend wrote while this
			 * snapshot's flush walked its tree can be missing from
			 * the snapshot with a tid below the flushed maximum,
			 * since writers are not interlocked against a flush
			 * here (hammer2_trans_init()), and would have been
			 * flushed into the next one.  Measured 2026-10-18 as
			 * 1997 entries destroyed on the slave during a 20000-file
			 * write, 836 of them never re-inserted, every one present
			 * on the master.  A key older than the previous cut and
			 * absent from this snapshot has been deleted on the
			 * master, or was never there.
			 */
			if (!thr->p3 &&		/* Linux: P3 keeps nothing */
			    (snap ? (chain->bref.modify_tid >= thr->snap_cut) :
			    (chain->bref.modify_tid > sync_tid))) {
				/*
				 * XXX Linux: the chain was written on this element
				 * after the master state this pass copies, so the
				 * master's scan, which reflects that state, has no
				 * focus for its key.  The compare reads the key as
				 * one the master no longer holds and destroys it,
				 * and the key is then gone from the slave while the
				 * master still holds it: measured on
				 * `cluster-run-20261014-171347`, 66 keys destroyed
				 * and the same 66 present on the master and absent
				 * from the slave.
				 *
				 * Keep it and advance the local cursor alone, as the
				 * destroy arm below does inside hammer2_sync_destroy():
				 * the focus sorts above this key and has not been
				 * compared.  Advancing the source as well passed over
				 * one source key per kept key, which the next compare
				 * then read as absent.  The loop the revert of the
				 * first guard recorded (4c4d348, 180 keys re-attempted
				 * 69 times each, EAGAIN on every pass) repeated across
				 * passes: in that tree the slave-side error rolled up
				 * into merror withheld the stamp, read from its code,
				 * no log of it being kept.  Within a scan the local
				 * cursor moves on every iteration, so the loop ends
				 * when it exhausts.  The change that set neither
				 * cursor did hang the pass.
				 *
				 * EINPROGRESS so the inode goes on the rescan set
				 * without failing the pass: the kept chain is not yet
				 * known to match the master, and the next pass compares
				 * it again; see the EINPROGRESS arm below.
				 */
				atomic_add_int(&h2dbg_newer_kept, 1);
				++list->kept;	/* XXX Linux */
				++list->kept_cut;	/* XXX Linux */
				if (snap && (hammer2_debug & 0x8000)) /* XXX Linux */
					kprintf("syncsnap: kept absent %016llx/%d "
					    "tid %016llx cut %016llx focus %016llx\n",
					    (long long)chain->bref.key,
					    chain->bref.type,
					    (long long)chain->bref.modify_tid,
					    (long long)thr->snap_cut,
					    (long long)(focus ? focus->bref.key : 0));
				advance_local = 1;
				nerror = HAMMER2_ERROR_EINPROGRESS;
			} else {
				/*
				 * XXX Linux: the focus key and type, printed on the
				 * destroy.  The sweep arm above is tested first, so
				 * this arm is reached only with `merror` not ENOENT,
				 * and `hammer2_cluster_check()` returns EIO rather
				 * than leaving a NULL focus after a quorum agrees --
				 * the compare's `n < 0` therefore means the master's
				 * focus key is HIGHER than the local key, not that
				 * the master lacks it.  Read here, a focus key above
				 * the destroyed key is a scan that jumped over a live
				 * key mid-scan; a focus key equal to or overlapping
				 * the local key refutes that and reopens the compare.
				 */
				if (hammer2_debug & 0x8000)
					kprintf("destroy focus %016llx/%d local %016llx/%d last %016llx\n",
					    (focus ? focus->bref.key : 0),
					    (focus ? focus->bref.type : -1),
					    chain->bref.key, chain->bref.type,
					    lastsrc);
				nerror = hammer2_sync_destroy(thr, &parent,
							      &chain, 0, idx);
				atomic_add_int(&h2dbg_act_destroy, 1);
				++list->acted;	/* XXX Linux */
			}
		} else if (range) {
			/*
			 * XXX Linux: lever 2's slave half (doc/SYNC_DESIGN.md,
			 * "Slave half").  The source fed one record for a subtree
			 * no flush has touched since the last verified pass
			 * compared it, so the slave's keys inside it are what
			 * that pass left and none is compared, replaced or swept:
			 * the local cursor is moved past the range in one lookup.
			 * A local key past the range, or none, moves the source
			 * on.  A key below it took the arm above.  A local chain
			 * that overlaps the range without lying inside it cannot
			 * come of two trees holding the same keys, since a leaf's
			 * range is smaller than an indirect block's; the scan ends
			 * failed rather than guess.
			 */
			hammer2_key_t r_last, c_last;

			r_last = focus->bref.key +
			    ((hammer2_key_t)1 << focus->bref.keybits) - 1;
			nerror = 0;
			if (chain == NULL || n > 0) {
				advance_xop = 1;
			} else {
				c_last = (chain->bref.keybits >= 64) ?
				    HAMMER2_KEY_MAX : chain->bref.key +
				    ((hammer2_key_t)1 << chain->bref.keybits) - 1;
				if (chain->bref.key < focus->bref.key ||
				    c_last > r_last) {
					kprintf("syncsnap: range %016llx/%d against "
					    "%016llx/%d, scan ended\n",
					    (long long)focus->bref.key,
					    focus->bref.keybits,
					    (long long)chain->bref.key,
					    chain->bref.keybits);
					list->failed = 1;
					++nfail;
					merror = HAMMER2_ERROR_EIO;
					exit_reason = 5;
					break;
				}
				skip_local = 1;
				skip_beg = r_last + 1;	/* 0 past the key space */
				++list->range_skips;
#if defined(HAMMER2_LOCKDEBUG)
				/* Linux: sync_prune_alter's, the first over inodes */
				if (isroot && !thr->dbg_range_set &&
				    focus->bref.key < HAMMER2_DIRHASH_VISIBLE) {
					thr->dbg_range_beg = focus->bref.key;
					thr->dbg_range_end = r_last;
					thr->dbg_range_set = 1;
				}
#endif
			}
		} else if (n == 0 && snap && !thr->p3 &&
			   !(thr->missed &&
			     chain->bref.modify_tid < thr->snap_cut) &&
			   chain->bref.modify_tid > focus->bref.modify_tid) {
			/*
			 * XXX Linux: the slave's chain is newer than the
			 * snapshot's: the frontend wrote it after the snapshot
			 * was taken or while its flush ran, or the slave's
			 * flush raised it over a master chain lagging its
			 * children.  Replacing it would put the older copy
			 * back for a pass (98 replacements for 5 rewritten
			 * files, 2026-10-18).  Kept, both cursors advance,
			 * and EINPROGRESS puts the inode on the rescan set.
			 */
			atomic_add_int(&h2dbg_newer_kept, 1);
			++list->kept;	/* XXX Linux */
			if (hammer2_debug & 0x8000) /* XXX Linux */
				kprintf("syncsnap: kept newer %016llx/%d "
				    "tid %016llx source %016llx\n",
				    (long long)chain->bref.key,
				    chain->bref.type,
				    (long long)chain->bref.modify_tid,
				    (long long)focus->bref.modify_tid);
			advance_local = 1;
			advance_xop = 1;
			nerror = HAMMER2_ERROR_EINPROGRESS;
		} else if (n == 0 && (chain->bref.modify_tid !=
				     focus->bref.modify_tid ||
				     hammer2_sync_live_defer_forced(snap,
				     focus) ||	/* XXX Linux */
				     (thr->p3 &&	/* Linux: P3, see above */
				      (chain->bref.modify_tid >= thr->p3_cut ||
				       (thr->p3_missed &&
				        (!hammer2_sync_leaf_same(chain, focus) ||
					 hammer2_sync_table_foreign(chain,
					 focus, &xop->head))))))) {
			atomic_add_int(&h2dbg_act_replace, 1);	/* XXX Linux */
			++list->acted;	/* XXX Linux */
			if (thr->p3 && (hammer2_debug & 0x8000) &&	/* Linux */
			    chain->bref.modify_tid == focus->bref.modify_tid &&
			    chain->bref.modify_tid < thr->p3_cut)
				kprintf("syncsnap: one tid, two contents %016llx/%d tid %016llx cut %016llx\n",
				    (long long)chain->bref.key,
				    chain->bref.type,
				    (long long)chain->bref.modify_tid,
				    (long long)thr->p3_cut);
			/*
			 * Matching key but local data or meta-data requires
			 * updating.  If we will recurse, we still need to
			 * update to compatible content first but we do not
			 * synchronize modify_tid until the entire recursion
			 * has completed successfully.
			 */
			advance_local = 1;
			advance_xop = 1;
			if (focus->bref.type != HAMMER2_BREF_TYPE_INODE) {
				nerror = hammer2_sync_replace(
						thr, parent, chain,
						focus->bref.modify_tid,
						idx, &xop->head, focus, 0);
			} else if (!hammer2_sync_table_foreign(chain, focus,
			    &xop->head)) {
				nerror = hammer2_sync_replace(
						thr, parent, chain,
						0,
						idx, &xop->head, focus, 0);
				dodefer = 1;
			} else if (hammer2_sync_noroom(thr, 6)) {
				nerror = HAMMER2_ERROR_ENOSPC;	/* XXX Linux */
			} else {
				/*
				 * XXX Linux: the insert arm makes the inode
				 * anew on the next turn.  A key that could not
				 * be destroyed is passed over.
				 */
				nerror = hammer2_sync_destroy(thr, &parent,
				    &chain, 0, idx);
				advance_local = 0;
				advance_xop = (nerror != 0);
			}
		} else if (n == 0) {
			/*
			 * 100% match, advance both
			 */
			advance_local = 1;
			advance_xop = 1;
			nerror = 0;
			/*
			 * XXX Linux: unless the inode is on the rescan set, in
			 * which case the tids agree by the flush's propagation
			 * and not by a clean scan, and the recursion runs as the
			 * replace arm's would; see hammer2_thread.rescan.  An
			 * inode chain's key is its number.
			 */
			if (focus->bref.type == HAMMER2_BREF_TYPE_INODE &&
			    hammer2_sync_rescan_wanted(thr, focus->bref.key) &&
			    !(isroot && thr->rescan_now &&
			      focus->bref.key <= thr->rescan_upto))
				dodefer = 1;
		} else if (n > 0 && hammer2_sync_noroom(thr, 6)) {
			/*
			 * XXX Linux: refused ahead of the insert, whose helper
			 * lets go of the local chain: a failed one leaves none,
			 * and the scan then steps over the rest of its indirect
			 * block, the removals that make room among it.
			 */
			nerror = HAMMER2_ERROR_ENOSPC;
			advance_xop = 1;
		} else if (n > 0) {
			/*
			 * Insert missing local data.
			 *
			 * If we will recurse, we still need to update to
			 * compatible content first but we do not synchronize
			 * modify_tid until the entire recursion has
			 * completed successfully.
			 */
			/*
			 * XXX Linux: on a snapshot pass a key the snapshot holds
			 * and the slave lacks, under an inode the frontend wrote
			 * after the snapshot was taken, is one the frontend has
			 * deleted since, and this arm has nothing to compare it
			 * against: it puts the deleted key back for a pass.
			 * Counted first, so the rule that follows is written
			 * against a number; see the verification record.
			 */
			if (snap && !isroot && slave_tid > sync_tid &&
			    (hammer2_debug & 0x8000))
				kprintf("syncsnap: reinsert %016llx/%d under newer "
				    "inode %016llx\n", (long long)focus->bref.key,
				    focus->bref.type, (long long)rinum);
			++list->acted;	/* XXX Linux */
			if (focus->bref.type == HAMMER2_BREF_TYPE_INODE) {
				nerror = hammer2_sync_insert(
						thr, &parent, &chain,
						0,
						idx, &xop->head, focus);
				dodefer = 2;
			} else {
				nerror = hammer2_sync_insert(
						thr, &parent, &chain,
						focus->bref.modify_tid,
						idx, &xop->head, focus);
			}
			advance_local = 1;
			advance_xop = 1;
			/*
			 * XXX Linux: a refused insert hands back no chain,
			 * and hammer2_chain_next() from none ends the local
			 * side or steps over the rest of an indirect block.
			 * The keys the slave holds there then read as
			 * missing and were inserted over themselves.  The
			 * local side goes on from the key after this one.
			 */
			if (chain == NULL && nerror) {
				advance_local = 0;
				skip_local = 1;
				skip_beg = focus->bref.key + 1;
			}
		}

		/*
		 * XXX Linux: every arm above sets nerror and the carried code
		 * never reads it, so a key whose copy failed was followed by the
		 * stamp of the element root's modify_tid below, and every later
		 * pass read the two equal and did not retry.  Rolling the error
		 * into merror was tried on 2026-10-13 and reverted: the first
		 * failure then ended the scan, and the next pass retried the
		 * same early keys, 75 inode keys about 52 times each across 44
		 * passes, with the keys after them never reached.
		 *
		 * The record is one bit on the pass's deferral list instead.  The
		 * scan goes on past the failed key, so every key that can be
		 * copied is, and no inode root is stamped for the rest of the
		 * pass, so the next pass rescans and reaches the failed key again.
		 * EINPROGRESS from the two kept arms is not a failure: it puts
		 * the inode on the rescan set, below.
		 *
		 * DEFER(a failing pass is measured rewriting unrelated inodes):
		 * the bit is pass-wide, so a failure under one directory
		 * withholds the stamp from every inode the pass touches after
		 * it, and the next pass replaces each of those inodes' roots
		 * again.  Scoping it to the failed inode's ancestry needs the
		 * deferral entry to name its parent.
		 */
		if (advance_local || advance_xop) {
			atomic_add_int(&h2dbg_act_tried, 1);
			if (nerror) {
				atomic_add_int(&h2dbg_act_failed, 1);
				h2dbg_act_last = nerror;
			}
		}
		if (nerror == HAMMER2_ERROR_EINPROGRESS) {
			/*
			 * XXX Linux: a key kept as newer than the source is not
			 * a failure: nothing is retried for it, and its inode
			 * goes on the rescan set so the next pass, with its cut
			 * advanced, destroys a stale one or finds the next
			 * snapshot agreeing with it.  Withholding the stamp for it
			 * was measured 2026-10-18 on a resumed copy: one kept key
			 * ended each pass after a single deferral drain with no
			 * inode stamped, a thousand inodes handled and replaced
			 * again per pass, and no update line for the harness to
			 * read progress by.  The entry waits for the next pass; one
			 * read by this pass's own root rescan deferred the
			 * directory without end, see hammer2_thread.rescan_noted.
			 */
			++nfail;	/* XXX Linux: see hammer2_thread.rescan */
		} else if (nerror) {
			list->failed = 1;
			++nfail;	/* XXX Linux: see hammer2_thread.rescan */
		}

		/*
		 * We cannot recurse depth-first because the XOP is still
		 * running in node threads for this scan.  Create a placemarker
		 * by obtaining and record the hammer2_inode.
		 *
		 * We excluded our node from the XOP so we must temporarily
		 * add it to xop->head.cluster so it is properly incorporated
		 * into the inode.
		 *
		 * The deferral is pushed onto a LIFO list for bottom-up
		 * synchronization.
		 */
		/*
		 * XXX Linux: and only if the arm succeeded.  A deferred inode
		 * whose insert or replace failed has no element chain to
		 * recurse into: measured 2026-10-16 with three allocations
		 * refused in the first pass, the recursion's
		 * hammer2_inode_chain() returned NULL and the scan's lookup
		 * faulted on it, taking the sync thread with it.  The failed
		 * key is reached again by the next pass, since its root is
		 * not stamped.
		 */
		if (merror == 0 && dodefer && nerror == 0) {
			hammer2_inode_t *nip;
			hammer2_deferred_ip_t *defer;

			KKASSERT(focus->bref.type == HAMMER2_BREF_TYPE_INODE);

			/* XXX Linux: kmalloc(), DragonFly's three-argument one */
			defer = hmalloc(sizeof(*defer), M_HAMMER2,
					M_WAITOK | M_ZERO);
			if (snap) {
				/*
				 * XXX Linux: the inode is the snapshot's, made as
				 * the live one is below but from the scan's own
				 * cluster, which holds the snapshot's chain and no
				 * element of this PFS; the slave's chain is pinned
				 * beside it.  See hammer2_deferred_ip.
				 */
				nip = hammer2_inode_get(ip->pmp, &xop->head, -1,
				    -1);
				defer->inum = nip->meta.inum;
				defer->pin = chain;
				hammer2_chain_ref(chain);
				defer->src = hammer2_sync_hold_source(focus);	/* Linux */
			} else {
				KKASSERT(xop->head.cluster.array[idx].chain ==
				    NULL);
				hammer2_sync_live_defer_hold(focus);	/* Linux */
				xop->head.cluster.array[idx].flags =
								HAMMER2_CITEM_INVALID;
				xop->head.cluster.array[idx].chain = chain;
				nip = hammer2_inode_get(pmp, &xop->head, -1,
				    idx);
				xop->head.cluster.array[idx].chain = NULL;
				/*
				 * XXX Linux: a held inode is not waited for with
				 * the slave chain locked, see hammer2_inode_get().
				 * The key fails and the next pass defers it.
				 */
				if (nip == NULL) {
					if (hammer2_debug & 0x8000)
						kprintf("syncthr: inum %016llx "
						    "held, deferral left for "
						    "the next pass\n",
						    (long long)focus->bref.key);
					hfree(defer, M_HAMMER2, sizeof(*defer));
					list->failed = 1;
					++nfail;
					goto nodefer;
				}
				/*
				 * XXX Linux: the slave's chain is kept for the
				 * pass-end flush's re-flag on this path too; see
				 * hammer2_deferred_list.done.
				 */
				defer->pin = chain;
				hammer2_chain_ref(chain);
			}

			hammer2_inode_ref(nip);
			hammer2_inode_unlock(nip);
			defer->ip = nip;

			defer->next = list->base;
			list->base = defer;
			++list->count;
			needrescan = 1;
			if (isroot && focus->bref.key > thr->rescan_upto)
				thr->rescan_upto = focus->bref.key; /* XXX Linux */
			if (rootcall)	/* XXX Linux: see list->narrow */
				hammer2_sync_narrow_note(thr, focus->bref.key);
		}
nodefer:	/* XXX Linux: see the live deferral above */
		if (held)	/* Linux */
			hammer2_chain_drop_unhold(held);
		if (rootcall && list->acted != acted)	/* XXX Linux */
			hammer2_sync_narrow_note(thr, kact);

		/*
		 * If at least one deferral was added and the deferral
		 * list has grown too large, stop adding more.  This
		 * will trigger an HAMMER2_ERROR_EAGAIN return.
		 */
		if (needrescan && list->count > 1000) {
			exit_reason = 3;
			if (rootcall)	/* XXX Linux: see hammer2_sync_pass() */
				hammer2_sync_resume_at(list, chain, advance_local,
				    focus, advance_xop);
			break;
		}

		/*
		 * XXX Linux: the scan's parent deleted under it.  The insert and
		 * destroy helpers release *parentp to relock it, and in that
		 * window the flusher's hammer2_chain_indirect_maintenance() can
		 * collapse an indirect parent into its own, which deletes it and
		 * clears its parent pointer.  The next climb from it, in
		 * hammer2_chain_next() or a helper's lookup, dereferences NULL in
		 * hammer2_chain_repparent().  A fault of that signature was read
		 * 2026-10-28 in the resumed pass of cluster-sync.sh's crash shape,
		 * with this collapse its candidate cause, and the debug knob
		 * sync_collapse_parent reproduces it.  The scan ends
		 * as a failed one, so no stamp covers it, and the inode is noted
		 * for the next pass, which reaches the keys after it.  The same
		 * for a helper's EAGAIN, which the destroy also returns when its
		 * chain left the parent intact (moved by a frontend's indirect
		 * create, or deleted), leaving no chain to go on from.
		 */
		if ((parent->flags & HAMMER2_CHAIN_DELETED) ||
		    nerror == HAMMER2_ERROR_EAGAIN) {
			kprintf("syncsnap: scan parent %016llx/%d %s, scan ended\n",
			    (long long)parent->bref.key, parent->bref.keybits,
			    (parent->flags & HAMMER2_CHAIN_DELETED) ?
			    "deleted" : "left by its chain");
			list->failed = 1;
			++nfail;
			merror = HAMMER2_ERROR_EAGAIN;
			exit_reason = 4;
			break;
		}

		/*
		 * Advancements for iteration.
		 */
		if (advance_xop) {
			merror = hammer2_sync_scan_collect(xop, last); /* XXX Linux */
		}
		if (advance_local) {
			/* XXX Linux: the FreeBSD port's chain_next(), no key_beg */
			chain = hammer2_chain_next(&parent, chain, &key_next,
						   end,	/* XXX Linux */
						   &serror,
						   HAMMER2_LOOKUP_SHARED |
						   HAMMER2_LOOKUP_NODIRECT |
						   HAMMER2_LOOKUP_NODATA);
		}
		if (skip_local) {	/* XXX Linux: lever 2, see the range arm */
			if (chain) {	/* none after a refused insert */
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
			}
			chain = NULL;
			if (skip_beg != 0 && skip_beg <= end)
				chain = hammer2_chain_lookup(&parent, &key_next,
				    skip_beg, end, &serror,
				    HAMMER2_LOOKUP_SHARED |
				    HAMMER2_LOOKUP_NODIRECT |
				    HAMMER2_LOOKUP_NODATA);
		}
	}
	t_end = ktime_get_ns();
	fifo = xop->head.fifo_size;
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	/*
	 * XXX Linux: both sides ended at the piece's last key and the scan has
	 * more.  chain is NULL by exit 1.  A thread asked to stop ends the scan
	 * interrupted, or an unmount would wait out a file of any length.
	 */
	if (exit_reason == 1 && rootcall && list->slice) {	/* Linux */
		thr->audit_key = end < last ? end + 1 : HAMMER2_KEY_MIN;
		last = end;
	}
	if (exit_reason == 1 && end < last) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		parent = NULL;
		if (!hammer2_thr_break(thr)) {
			beg = end + 1;
			++piece;
			exit_reason = 0;
			cond_resched();
			goto next_piece;
		}
		list->failed = 1;
		++nfail;
		merror = HAMMER2_ERROR_EINPROGRESS;
		exit_reason = 6;
	}
	/*
	 * XXX Linux: the arm the file keys took, printed once per root scan.
	 * These are cumulative and the run is read from them at the end, so a
	 * repeated line is the expected shape rather than a flood: one per
	 * `hammer2_sync_slaves()` call on the PFS root.  On the root alone
	 * since 2026-10-18: one per deferred inode was 20000 lines a copy
	 * pass, and the harness reads the last root line and the largest
	 * sweep, which a directory scan's local counters never carried.
	 */
	if ((hammer2_debug & 0x8000) && isroot) {
		kprintf("filekeys n<0 %d  n==0 %d  n>0 %d  acted %d failed %d last %d kept %d sweep %d iters %d exit %d replaced %d destroyed %d rescan %d feed_ms %llu first_ms %llu merge_ms %llu fifo %d\n",
		    h2dbg_file_nlt, h2dbg_file_neq, h2dbg_file_ngt,
		    h2dbg_act_tried, h2dbg_act_failed, h2dbg_act_last,
		    h2dbg_newer_kept, swept, iters,
		    exit_reason, h2dbg_act_replace, h2dbg_act_destroy,
		    h2dbg_rescan,
		    div_u64(t_fed - t_start, NSEC_PER_MSEC),
		    div_u64(t_first - t_fed, NSEC_PER_MSEC),
		    div_u64(t_end - t_first, NSEC_PER_MSEC), fifo);
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
stamp:	/* XXX Linux: see the root's stamp alone above */
	if (rootcall) {
		list->root_exit = exit_reason;
		if (exit_reason != 1 && !list->root_stamp)
			list->root_unclean = 1;	/* XXX Linux: see list->narrow */
	}

	/*
	 * If we added deferrals we want the caller to synchronize them
	 * and then call us again.
	 *
	 * NOTE: In this situation we do not yet want to synchronize our
	 *	 inode, setting the error code also has that effect.
	 */
	if ((merror == 0 || merror == HAMMER2_ERROR_ENOENT) && needrescan)
		merror = HAMMER2_ERROR_EAGAIN;

	/*
	 * If no error occurred we can synchronize the inode meta-data
	 * and modify_tid.  Only limited changes are made to PFSROOTs.
	 *
	 * XXX inode lock was lost
	 *
	 * XXX Linux: and only if no key of this pass failed, see list->failed.
	 */
	if ((merror == 0 || merror == HAMMER2_ERROR_ENOENT) && !list->failed) {
		hammer2_xop_ipcluster_t *xop2;
		hammer2_chain_t *focus;

		hammer2_sync_stamp_hold(rinum);	/* Linux */
		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		xop2 = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
		hammer2_xop_start_except(&xop2->head, &hammer2_ipcluster_desc,
					 snap ? -1 : idx);	/* XXX Linux */
		hammer2_inode_unlock(ip);
		merror = hammer2_xop_collect(&xop2->head, 0);
		if (merror == 0) {
			focus = xop2->head.cluster.focus;
			if ((hammer2_debug & 0x8000) && focus) {
				const char *filename;

				filename = hammer2_xop_gdata(&xop2->head)->
						ipdata.filename;
				kprintf("syncthr: update inode %p (%s)\n",
					focus, filename);
				hammer2_xop_pdata(&xop2->head);
			}
			/*
			 * XXX Linux: the slave's chain and its parent come out of
			 * the inode on the live path and are found by inode
			 * number on a snapshot pass; see hammer2_sync_slave_chain().
			 */
			if (snap) {
				chain = hammer2_sync_slave_chain(thr, inum, pin,
				    isroot, &parent, list);
			} else {
				chain = hammer2_inode_chain_and_parent(ip, idx,
							    &parent,
							    HAMMER2_RESOLVE_ALWAYS |
							    HAMMER2_RESOLVE_SHARED);
			}

			/*
			 * XXX Linux: upstream asserts a parent.  Here an
			 * element with no chain is an ordinary outcome of the
			 * flush path, and an inode removed since the scan has
			 * a chain with no parent, so it is a skipped update
			 * rather than a fault, and a failure of the pass,
			 * which must not verify an inode it did not stamp.
			 * The removed inode's chain is locked: kept, this
			 * thread's own flush waited for it for good.
			 */
			if (parent == NULL) {
				if (chain) {
					hammer2_chain_unlock(chain);
					hammer2_chain_drop(chain);
				}
				list->failed = 1;	/* XXX Linux */
				++nfail;
				hammer2_xop_retire(&xop2->head,
				    HAMMER2_XOPMASK_VOP);
				hammer2_sync_rescan_note(thr, rinum, nfail);
				return (merror);
			}
			KKASSERT(parent != NULL);
			nerror = hammer2_sync_replace(
					thr, parent, chain,
					sync_tid,
					idx, &xop2->head, focus, isroot);
#if defined(HAMMER2_LOCKDEBUG)
			if (isroot && list->acted == 0 &&	/* XXX Linux */
			    hammer2_sync_fail_stamp > 0) {
				--hammer2_sync_fail_stamp;
				kprintf("syncsnap: root stamp failed on demand\n");
				nerror = HAMMER2_ERROR_EIO;
			}
#endif
			if (nerror) {	/* XXX Linux: see list->failed */
				list->failed = 1;
				++nfail;
			}
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
			/* XXX */
		}
		hammer2_xop_retire(&xop2->head, HAMMER2_XOPMASK_VOP);
	} else if (merror == HAMMER2_ERROR_ENOENT) {
		/*
		 * XXX Linux: the scan's own end, which the stamp above used
		 * to absorb by reissuing the collect.  With the stamp
		 * withheld it reached the caller as a pass error: measured
		 * 2026-10-16, two `error 64` prints on a run that converged.
		 * The failure that withheld the stamp is in list->failed, so
		 * this returns what a completed scan returns.
		 */
		merror = 0;
	}

	/*
	 * XXX Linux: a scan that kept or failed a key puts this inode on the
	 * rescan set, a clean one takes it off; see hammer2_thread.rescan.
	 */
	if (rootcall)
		list->root_nfail = nfail;
	hammer2_sync_rescan_note(thr, rinum, nfail);

	return merror;
}

#if defined(HAMMER2_LOCKDEBUG)
/*
 * XXX Linux: the debug build's knob sync_collapse_parent, set to 1 or 2,
 * runs the flusher's collapse of an unlocked indirect parent into its own
 * at the insert's second or first release of it, and clears itself once a
 * collapse is done.  That window is the candidate for the fault the guard
 * in hammer2_sync_slaves() describes.
 */
static void
hammer2_sync_collapse(hammer2_chain_t *parent, int at)
{
	hammer2_chain_t *gp;
	int done;

	gp = parent->parent;
	if (hammer2_sync_collapse_parent != at ||
	    parent->bref.type != HAMMER2_BREF_TYPE_INDIRECT || gp == NULL)
		return;
	hammer2_chain_ref(gp);
	hammer2_chain_lock(gp, HAMMER2_RESOLVE_ALWAYS);
	hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
	done = 0;
	if (parent->parent == gp &&
	    (parent->flags & HAMMER2_CHAIN_DELETED) == 0)
		done = hammer2_chain_indirect_maintenance(gp, parent);
	hammer2_chain_unlock(parent);
	hammer2_chain_unlock(gp);
	hammer2_chain_drop(gp);
	if (done) {
		hammer2_sync_collapse_parent = 0;
		kprintf("syncsnap: collapse of %016llx/%d on demand at %d\n",
		    (long long)parent->bref.key, parent->bref.keybits, at);
	}
}
#endif

/*
 * XXX Linux: the check code of a block just copied.  The source's own stands
 * where its data has passed it: nothing between the two can differ then, and a
 * byte that went wrong in the copy is found by the next reader.
 */
static void
hammer2_sync_copycheck(hammer2_chain_t *chain, hammer2_chain_t *focus)
{
	if ((focus->flags & (HAMMER2_CHAIN_TESTEDGOOD |
	    HAMMER2_CHAIN_NOTTESTED | HAMMER2_CHAIN_MODIFIED)) !=
	    HAMMER2_CHAIN_TESTEDGOOD || focus->bytes != chain->bytes ||
	    focus->bref.type != HAMMER2_BREF_TYPE_DATA ||
	    chain->bref.type != HAMMER2_BREF_TYPE_DATA ||
	    (chain->hmp->hflags & HMNT2_PAGESUMS)) {
		hammer2_chain_setcheck(chain, chain->data);
		return;
	}
	atomic_clear_int(&chain->flags, HAMMER2_CHAIN_NOTTESTED);
	chain->bref.check = focus->bref.check;
}

/*
 * Create a missing chain by copying the focus from another device.
 *
 * On entry *parentp and focus are both locked shared.  The chain will be
 * created and returned in *chainp also locked shared.
 */
static
int
hammer2_sync_insert(hammer2_thread_t *thr,
		    hammer2_chain_t **parentp, hammer2_chain_t **chainp,
		    hammer2_tid_t mtid, int idx, hammer2_xop_head_t *xop,
		    hammer2_chain_t *focus)
{
	hammer2_chain_t *chain;
	hammer2_key_t dummy;
	int error;

	/*
	 * XXX Linux: the held-chain dump, at the site the 2026-10-12 lock
	 * report was taken from.  That report was a recursive-locking
	 * warning on `h2core_indirect/2#2` acquired twice at one site in
	 * this function, and the class scheme prints only type and level, so
	 * two distinct INDIRECT chains of one keybits name identically.  The
	 * dump beside the class registry prints each held chain's key and
	 * keybits, which is the value the invariant is stated in: keybits
	 * strictly decreases from parent to child within a type.  A held
	 * stack that is not strictly decreasing is a topology defect, and one
	 * with no repeated keybits is a lock defect; the two want different
	 * fixes, which is why the value is worth printing.
	 *
	 * The acquisition the report named is the inlined
	 * hammer2_spin_sh(&parent->core.spin) inside hammer2_sync_setflush(),
	 * reached from the hammer2_chain_create() call further down, so the
	 * stack is complete only after that.  This prints on entry, where
	 * *parentp is the chain already held shared, which is the half of the
	 * stack the report showed as already-held.
	 */
	(void)hammer2_dbg_held_chains("sync_insert entry");

	/*
	 * The decisive reading, and it does not depend on lockdep: the parent
	 * being inserted into and the focus being copied, side by side, with
	 * their type and keybits.  The invariant is that keybits strictly
	 * decreases from parent to child within a type, so if this prints a
	 * parent whose keybits is not greater than the focus's, the sync path
	 * is building a topology that the radix descent lookup relies on and
	 * that the invariant forbids.  Two INDIRECT entries at equal keybits
	 * is exactly the shape the 2026-10-12 lock report could not settle,
	 * since the class scheme names both identically.  A false negative is
	 * possible and is why the dump above is kept beside it: this prints
	 * only on the insert path, and the report's stack also arises from a
	 * delete and a reinsert inside one create.
	 */
	if ((*parentp)->bref.type == HAMMER2_BREF_TYPE_INDIRECT &&
	    focus->bref.type == HAMMER2_BREF_TYPE_INDIRECT)
		hprintf("sync_insert: parent indirect kb %d key %016llx, "
		    "focus indirect kb %d key %016llx%s\n",
		    (*parentp)->bref.keybits, (long long)(*parentp)->bref.key,
		    focus->bref.keybits, (long long)focus->bref.key,
		    (*parentp)->bref.keybits <= focus->bref.keybits ?
		    "  <- NOT strictly decreasing" : "");

#if HAMMER2_SYNCHRO_DEBUG
	if (hammer2_debug & 1)
	/* XXX Linux: %jx, which printk does not implement */
	kprintf("insert rec par=%p/%d.%016llx slave %d %d.%016llx mod=%016llx\n",
		*parentp,
		(*parentp)->bref.type,
		(*parentp)->bref.key,
		idx,
		focus->bref.type, focus->bref.key, mtid);
#endif

	/*
	 * Parent requires an exclusive lock for the insertion.
	 * We must unlock the child to avoid deadlocks while
	 * relocking the parent.
	 */
	if (*chainp) {
		hammer2_chain_unlock(*chainp);
		hammer2_chain_drop(*chainp);
		*chainp = NULL;
	}
	hammer2_chain_unlock(*parentp);
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_sync_collapse(*parentp, 2);	/* XXX Linux */
#endif
	hammer2_chain_lock(*parentp, HAMMER2_RESOLVE_ALWAYS);
	/*
	 * XXX Linux: the parent collapsed by the flusher while unlocked; the
	 * lookup below would climb from it.  See the scan's own test.
	 */
	if ((*parentp)->flags & HAMMER2_CHAIN_DELETED) {
		error = HAMMER2_ERROR_EAGAIN;
		chain = NULL;
		goto failed;
	}

	/*
	 * We must reissue the lookup to properly position (*parentp)
	 * for the insertion.
	 */
	chain = hammer2_chain_lookup(parentp, &dummy,
				     focus->bref.key, focus->bref.key,
				     &error,
				     HAMMER2_LOOKUP_NODIRECT |
				     HAMMER2_LOOKUP_ALWAYS);
	KKASSERT(chain == NULL);
	/*
	 * XXX Linux: a lookup that failed stopped at a block it could not
	 * read, and nothing is created below one.  The local scan ends there
	 * as well, so each of the master's keys beneath it comes here, fails,
	 * and leaves the pass unverified.
	 */
	if (error)
		goto failed;

	/*
	 * XXX Linux: a block beneath an inode whose data is embedded.  The
	 * lookup above finds nothing there under NODIRECT, and
	 * hammer2_chain_create() would take the embedded bytes for a blockset,
	 * its assertion being compiled out.  A file the master grew between its
	 * directory's scan, which replaces the inode, and its own reaches here,
	 * and a remote master can feed one on purpose.
	 */
	if ((*parentp)->bref.type == HAMMER2_BREF_TYPE_INODE &&
	    (*parentp)->data != NULL &&
	    ((*parentp)->data->ipdata.meta.op_flags &
	     HAMMER2_OPFLAG_DIRECTDATA)) {
		pr_warn_ratelimited("hammer2: sync insert refused: a block beneath direct-data inode %016llx\n",
		    (unsigned long long)(*parentp)->data->ipdata.meta.inum);
		error = HAMMER2_ERROR_EIO;
		goto failed;
	}

	chain = NULL;
	/*
	 * XXX Linux: the radix this hands chain_create() comes from the FOCUS
	 * (the other device's chain) and is inserted under whichever parent
	 * the scan above left in *parentp.  When the two trees differ in
	 * radix there the new block is born wider than its parent and cannot
	 * be inserted: measured 2026-10-13 as a radix-7 block for key 0x460
	 * refused under an INDIRECT parent of 0x440/6, whose keyspace 0x440-0x47f
	 * DOES contain the create key, so the parent was right and only the
	 * radix was wrong.  Printed here, where both values exist, because the
	 * reading that decides whether to fix the radix or the parent
	 * selection is this pair and nothing else.
	 *
	 * Gated on the debug bit like the START_SCAN print above, and it was
	 * not when it was added: ungated it is one line per element copied,
	 * 102,370 lines and 22 MB for a 4,000-file set, straight out the
	 * guest's serial console.  That starved the CPU irq#4 lands on and
	 * produced five soft lockups on ttyS0 in the 2026-10-13 run against
	 * zero in the twelve runs before it, so the probe was manufacturing a
	 * warning the run then reported.  The values are still wanted, so the
	 * bit turns them on rather than the line being dropped.
	 */
	if (hammer2_debug & 0x8000)
		kprintf("sync_insert: focus %016llx/%d into parent %016llx/%d type %d\n",
		    (long long)focus->bref.key, focus->bref.keybits,
		    (long long)(*parentp)->bref.key, (*parentp)->bref.keybits,
		    (*parentp)->bref.type);
	/*
	 * XXX Linux: the radix handed to hammer2_chain_create() here is the
	 * SOURCE's, and the source's tree need not be shaped like this one.
	 * Measured 2026-10-13 in the wedged log: 543902 inserts, every one with
	 * `focus .../0 ... type 2` and a parent at keybits 5, 6 or 7, and a
	 * `create_indirect` line for each producing `-> keybits 7`. A keybits-7
	 * block spans the whole of a keybits-7 parent's keyspace, so it is not
	 * that parent's child and cannot be represented: the destination either
	 * refuses it (340 refusals measured) or rebuilds it per key (536026
	 * create_indirect calls) until the run wedges.
	 *
	 * The clamp is HERE and not in hammer2_chain_indkey_dir(), because that
	 * function is shared with the master's own inserts. Capping it there was
	 * tried and narrowed BOTH trees, and the slave then covered no file keys
	 * at all: 0 of 1001 presented, against 4001 of 8080. This path is the
	 * only one that copies a radix from another device, so it is the only
	 * one that can hand back a block too wide for the tree receiving it.
	 */
	{
		int cbits = focus->bref.keybits;
		hammer2_key_t ckey = focus->bref.key;

		if ((*parentp)->bref.keybits > 0 &&
		    cbits >= (*parentp)->bref.keybits) {
			cbits = (*parentp)->bref.keybits - 1;
			if (cbits < 0)
				cbits = 0;
			/*
			 * The key was normalized to the source's radix, so it
			 * has to be renormalized to the narrower one or the
			 * block lands on the wrong boundary.  Same mask the
			 * radix helpers apply.
			 */
			ckey &= ~(((hammer2_key_t)1 << cbits) - 1);
		}
		error = hammer2_chain_create(parentp, &chain, NULL, thr->pmp,
				     focus->bref.methods,
				     ckey, cbits,
				     focus->bref.type, focus->bytes,
				     mtid, 0, 0);
	}
	if (error == 0) {
		const hammer2_media_data_t *data;

		error = hammer2_chain_modify(chain, mtid, 0, 0);
		if (error)
			goto failed;
		hammer2_sync_setflush(chain);	/* XXX Linux */

		/*
		 * Copy focus to new chain
		 */

		/* type already set */
		chain->bref.methods = focus->bref.methods;
		/* keybits already set */
		chain->bref.vradix = focus->bref.vradix;
		/* mirror_tid set by flush */
		KKASSERT(chain->bref.modify_tid == mtid);
		chain->bref.flags = focus->bref.flags;
		/* key already present */
		/* check code will be recalculated */

		/*
		 * Copy data body.
		 */
		switch(chain->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			data = hammer2_xop_gdata(xop);

			if ((data->ipdata.meta.op_flags &
			     HAMMER2_OPFLAG_DIRECTDATA) == 0) {
				/* do not copy block table */
				bcopy(data, chain->data,
				      offsetof(hammer2_inode_data_t, u));
				hammer2_xop_pdata(xop);
				break;
			}
			hammer2_xop_pdata(xop);
			/* fall through copy whole thing */
		case HAMMER2_BREF_TYPE_DATA:
			data = hammer2_xop_gdata(xop);
			bcopy(data, chain->data, chain->bytes);
			hammer2_sync_copycheck(chain, focus);
			hammer2_xop_pdata(xop);
			break;
		case HAMMER2_BREF_TYPE_DIRENT:
			/*
			 * Directory entries embed data in the blockref.
			 */
			if (chain->bytes) {
				data = hammer2_xop_gdata(xop);
				bcopy(data, chain->data, chain->bytes);
				hammer2_chain_setcheck(chain, chain->data);
				hammer2_xop_pdata(xop);
			} else {
				chain->bref.check = focus->bref.check;
			}
			chain->bref.embed = focus->bref.embed;
			break;
		default:
			KKASSERT(0);
			break;
		}
	}

failed:
	if (chain)
		hammer2_chain_unlock(chain);	/* unlock, leave ref */
	*chainp = chain;			/* will be returned locked */

	/*
	 * Avoid an ordering deadlock when relocking shared.
	 */
	hammer2_chain_unlock(*parentp);
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_sync_collapse(*parentp, 1);	/* XXX Linux */
#endif
	hammer2_chain_lock(*parentp, HAMMER2_RESOLVE_SHARED |
				     HAMMER2_RESOLVE_ALWAYS);
	if (chain) {
		hammer2_chain_lock(chain, HAMMER2_RESOLVE_SHARED |
					  HAMMER2_RESOLVE_ALWAYS);
		/*
		 * XXX Linux: the carried line assigned chain->error here, which
		 * a failed hammer2_chain_modify() does not set, so an insert
		 * whose allocation was refused returned 0 and its key was
		 * stamped as copied.  The first error wins.
		 */
		if (error == 0)
			error = chain->error;
	}

	return error;
}

/*
 * Destroy an extranious chain.
 *
 * Both *parentp and *chainp are locked shared.
 *
 * On return, *chainp will be adjusted to point to the next element in the
 * iteration and locked shared.
 */
static
int
hammer2_sync_destroy(hammer2_thread_t *thr,
		     hammer2_chain_t **parentp, hammer2_chain_t **chainp,
		     hammer2_tid_t mtid, int idx)
{
	hammer2_chain_t *chain;
	hammer2_key_t key_next;
	hammer2_key_t save_key;
	int error;
	int derror;		/* XXX Linux: the delete's own */

	chain = *chainp;

#if HAMMER2_SYNCHRO_DEBUG
	/*
	 * XXX Linux: fires on 0x0001 (as carried, so 0x8001 keeps printing
	 * destroys) or on 0x4000 alone. The per-chain prints share 0x0001 with
	 * the insert and replace prints, and enabling it floods the pass with
	 * one line per insert until the interrupted stop lands after a couple
	 * of copies, which hides the shortfall the destroy is read against. A
	 * run at 0x8000|0x4000 carries the destroy keys with the pass running
	 * at its normal length.
	 */
	if (hammer2_debug & (1 | 0x4000))
	/* XXX Linux: %jx, which printk does not implement */
	kprintf("destroy rec %p/%p slave %d %d.%016llx\n",
		*parentp, chain,
		idx, chain->bref.type, chain->bref.key);
#endif

	save_key = chain->bref.key;
	if (save_key != HAMMER2_KEY_MAX)
		++save_key;

	/*
	 * Try to avoid unnecessary I/O.
	 *
	 * XXX accounting not propagated up properly.  We might have to do
	 *     a RESOLVE_MAYBE here and pass 0 for the flags.
	 */
	hammer2_chain_unlock(chain);	/* relock exclusive */
	hammer2_chain_unlock(*parentp);
	hammer2_chain_lock(*parentp, HAMMER2_RESOLVE_ALWAYS);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_NEVER);

	/*
	 * XXX Linux: the parent collapsed by the flusher while unlocked, and
	 * the chain moved with its siblings to the parent's parent; deleting
	 * it through the old parent would take it out of a tree it is no
	 * longer in.  See the scan's own test.
	 */
	if (((*parentp)->flags & HAMMER2_CHAIN_DELETED) ||
	    chain->parent != *parentp) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		*chainp = NULL;
		hammer2_chain_unlock(*parentp);
		hammer2_chain_lock(*parentp, HAMMER2_RESOLVE_SHARED |
					     HAMMER2_RESOLVE_ALWAYS);
		return (HAMMER2_ERROR_EAGAIN);
	}

	/*
	 * XXX Linux: the carried call discarded the delete's return, and the
	 * helper behind it modifies the parent, which can fail.  Kept and
	 * returned ahead of the re-lookup's, which still has to run to
	 * position *chainp.
	 */
	derror = hammer2_chain_delete(*parentp, chain, mtid,
				      HAMMER2_DELETE_PERMANENT);
	hammer2_sync_setflush(*parentp);	/* XXX Linux */
	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
	chain = NULL;			/* safety */

	hammer2_chain_unlock(*parentp);	/* relock shared */
	hammer2_chain_lock(*parentp, HAMMER2_RESOLVE_SHARED |
				     HAMMER2_RESOLVE_ALWAYS);
	if ((*parentp)->flags & HAMMER2_CHAIN_DELETED) {	/* XXX Linux */
		*chainp = NULL;
		return (derror ? derror : HAMMER2_ERROR_EAGAIN);
	}
	*chainp = hammer2_chain_lookup(parentp, &key_next,
				     save_key, HAMMER2_KEY_MAX,
				     &error,
				     HAMMER2_LOOKUP_SHARED |
				     HAMMER2_LOOKUP_NODIRECT |
				     HAMMER2_LOOKUP_NODATA);
	return (derror ? derror : error);
}

/*
 * XXX Linux: whether the element's inode has a block table that the source's
 * inode of the same number cannot take over, since the source's holds a small
 * file's bytes or is of another type.  hammer2_sync_replace() keeps the table.
 * The bytes were then written over it with its blocks' chains left in memory,
 * and the flush of one stopped the device; a directory's full table was given
 * a file's block, and its split made indirect blocks past the key space.  A
 * master made anew in place of a lost one gives the numbers out again, and so
 * does the writer that takes a lost one's place.  The chain is locked shared,
 * on return too.
 */
static int
hammer2_sync_table_foreign(hammer2_chain_t *chain, hammer2_chain_t *focus,
			hammer2_xop_head_t *xop)
{
	const hammer2_inode_meta_t *meta;
	uint8_t embedded, type;

	if (chain->bref.type != HAMMER2_BREF_TYPE_INODE ||
	    focus->bref.type != HAMMER2_BREF_TYPE_INODE)
		return (0);
	meta = &hammer2_xop_gdata(xop)->ipdata.meta;
	embedded = meta->op_flags & HAMMER2_OPFLAG_DIRECTDATA;
	type = meta->type;
	hammer2_xop_pdata(xop);
	hammer2_chain_unlock(chain);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS |
				  HAMMER2_RESOLVE_SHARED);
	if (chain->error)
		return (0);
	meta = &chain->data->ipdata.meta;

	return ((meta->op_flags & HAMMER2_OPFLAG_DIRECTDATA) == 0 &&
	    (embedded || meta->type != type));
}

/*
 * cparent is locked exclusively, with an extra ref, cluster is not locked.
 * Replace element [i] in the cluster.
 */
static
int
hammer2_sync_replace(hammer2_thread_t *thr,
		     hammer2_chain_t *parent, hammer2_chain_t *chain,
		     hammer2_tid_t mtid, int idx,
		     hammer2_xop_head_t *xop, hammer2_chain_t *focus,
		     int isroot)
{
	uint8_t otype;
	int nradix;
	int error;

#if HAMMER2_SYNCHRO_DEBUG
	if (hammer2_debug & 1)
	/* XXX Linux: %jx, which printk does not implement */
	kprintf("replace rec %p slave %d %d.%016llx mod=%016llx\n",
		chain,
		idx,
		focus->bref.type, focus->bref.key, mtid);
#endif
	hammer2_chain_unlock(chain);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS);
	error = chain->error;
	/* XXX Linux: a data block's copy ahead of an inode's */
	if (error == 0 && hammer2_sync_noroom(thr,
	    focus->bref.type == HAMMER2_BREF_TYPE_DATA ? 6 : 4))
		error = HAMMER2_ERROR_ENOSPC;
	if (error == 0) {
		const hammer2_media_data_t *data;

		if (chain->bytes != focus->bytes) {
			/* XXX what if compressed? */
			/*
			 * XXX Linux: upstream takes the radix of chain->bytes,
			 * the slave's own size, so the resize changed nothing
			 * and the copy below ran for the slave's old length out
			 * of the master's shorter block.  KASAN read 64 KiB
			 * from a block with 6 KiB left when a rewritten file
			 * shrank (cluster-run-20261016-152207).  The master's
			 * size is the one the slave is being brought to.
			 */
			nradix = hammer2_getradix(focus->bytes);
			error = hammer2_chain_resize(chain, mtid, 0, nradix, 0);
			if (error)
				goto failed;
		}
		error = hammer2_chain_modify(chain, mtid, 0, 0);
		if (error)
			goto failed;
		hammer2_sync_setflush(chain);	/* XXX Linux */
		otype = chain->bref.type;
		data = hammer2_xop_gdata(xop);
		chain->bref.type = focus->bref.type;
		chain->bref.methods = focus->bref.methods;
		chain->bref.keybits = focus->bref.keybits;
		chain->bref.vradix = focus->bref.vradix;
		/* mirror_tid updated by flush */
		KKASSERT(mtid == 0 || chain->bref.modify_tid == mtid);
		chain->bref.flags = focus->bref.flags;
		/* key already present */
		/* check code will be recalculated */

		/*
		 * Copy data body.
		 */
		switch(chain->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			/*
			 * Special case PFSROOTs, only limited changes can
			 * be made since the meta-data contains miscellanious
			 * distinguishing fields.
			 */
			if (isroot) {
				chain->data->ipdata.meta.uflags =
					data->ipdata.meta.uflags;
				chain->data->ipdata.meta.rmajor =
					data->ipdata.meta.rmajor;
				chain->data->ipdata.meta.rminor =
					data->ipdata.meta.rminor;
				chain->data->ipdata.meta.ctime =
					data->ipdata.meta.ctime;
				chain->data->ipdata.meta.mtime =
					data->ipdata.meta.mtime;
				chain->data->ipdata.meta.atime =
					data->ipdata.meta.atime;
				/* not btime */
				chain->data->ipdata.meta.uid =
					data->ipdata.meta.uid;
				chain->data->ipdata.meta.gid =
					data->ipdata.meta.gid;
				chain->data->ipdata.meta.mode =
					data->ipdata.meta.mode;
				chain->data->ipdata.meta.ncopies =
					data->ipdata.meta.ncopies;
				chain->data->ipdata.meta.comp_algo =
					data->ipdata.meta.comp_algo;
				chain->data->ipdata.meta.check_algo =
					data->ipdata.meta.check_algo;
				chain->data->ipdata.meta.data_quota =
					data->ipdata.meta.data_quota;
				chain->data->ipdata.meta.inode_quota =
					data->ipdata.meta.inode_quota;

				/*
				 * last snapshot tid controls overwrite
				 */
				if (chain->data->ipdata.meta.pfs_lsnap_tid <
				    data->ipdata.meta.pfs_lsnap_tid) {
					chain->data->ipdata.meta.pfs_lsnap_tid =
					data->ipdata.meta.pfs_lsnap_tid;
				}

				hammer2_chain_setcheck(chain, chain->data);
				break;
			}

			/*
			 * Normal replacement.
			 */
			if ((data->ipdata.meta.op_flags &
			     HAMMER2_OPFLAG_DIRECTDATA) == 0) {
				/*
				 * If DIRECTDATA is transitioning to 0 or the
				 * old chain is not an inode we have to
				 * initialize the block table.
				 */
				if (otype != HAMMER2_BREF_TYPE_INODE ||
				    (chain->data->ipdata.meta.op_flags &
				     HAMMER2_OPFLAG_DIRECTDATA)) {
					kprintf("chain inode trans "
						"away from dd\n");
					bzero(&chain->data->ipdata.u,
					      sizeof(chain->data->ipdata.u));
				}
				bcopy(data, chain->data,
				      offsetof(hammer2_inode_data_t, u));
				/* XXX setcheck on inode should not be needed */
				hammer2_chain_setcheck(chain, chain->data);
				break;
			}
			/* fall through */
		case HAMMER2_BREF_TYPE_DATA:
			bcopy(data, chain->data, chain->bytes);
			hammer2_sync_copycheck(chain, focus);
			break;
		case HAMMER2_BREF_TYPE_DIRENT:
			/*
			 * Directory entries embed data in the blockref.
			 */
			if (chain->bytes) {
				bcopy(data, chain->data, chain->bytes);
				hammer2_chain_setcheck(chain, chain->data);
			} else {
				chain->bref.check = focus->bref.check;
			}
			chain->bref.embed = focus->bref.embed;
			break;
		default:
			KKASSERT(0);
			break;
		}
		hammer2_xop_pdata(xop);
	}

failed:
	hammer2_chain_unlock(chain);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_SHARED |
				  HAMMER2_RESOLVE_MAYBE);

	return error;
}
