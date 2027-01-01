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

/*
 * Determine if the specified directory is empty.
 *
 *	Returns 0 on success.
 *
 *	Returns HAMMER_ERROR_EAGAIN if caller must re-lookup the entry and
 *	retry. (occurs if we race a ripup on oparent or ochain).
 *
 *	Or returns a permanent HAMMER2_ERROR_* error mask.
 *
 * The caller must pass in an exclusively locked oparent and ochain.  This
 * function will handle the case where the chain is a directory entry or
 * the inode itself.  The original oparent,ochain will be locked upon return.
 *
 * This function will unlock the underlying oparent,ochain temporarily when
 * doing an inode lookup to avoid deadlocks.  The caller MUST handle the EAGAIN
 * result as this means that oparent is no longer the parent of ochain, or
 * that ochain was destroyed while it was unlocked.
 */
static int
checkdirempty(hammer2_chain_t *oparent, hammer2_chain_t *ochain, int clindex)
{
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next, inum;
	int error = 0, didunlock = 0;

	/*
	 * Find the inode, set it up as a locked 'chain'.  ochain can be the
	 * inode itself, or it can be a directory entry.
	 */
	if (ochain->bref.type == HAMMER2_BREF_TYPE_DIRENT) {
		inum = ochain->bref.embed.dirent.inum;
		hammer2_chain_unlock(ochain);
		hammer2_chain_unlock(oparent);

		parent = NULL;
		chain = NULL;
		error = hammer2_chain_inode_find(ochain->pmp, NULL, inum, clindex,
		    0, &parent, &chain);
		if (parent) {
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
		}
		didunlock = 1;
	} else {
		/* The directory entry *is* the directory inode. */
		chain = hammer2_chain_lookup_init(ochain, 0);
	}

	/*
	 * Determine if the directory is empty or not by checking its
	 * visible namespace (the area which contains directory entries).
	 */
	if (error == 0) {
		parent = chain;
		chain = NULL;
		if (parent)
			chain = hammer2_chain_lookup(&parent, &key_next,
			    HAMMER2_DIRHASH_VISIBLE, HAMMER2_KEY_MAX, &error,
			    0);
		if (chain) {
			error = HAMMER2_ERROR_ENOTEMPTY;
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
		hammer2_chain_lookup_done(parent);
	} else {
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			chain = NULL; /* safety */
		}
	}

	if (didunlock) {
		hammer2_chain_lock(oparent, HAMMER2_RESOLVE_ALWAYS);
		hammer2_chain_lock(ochain, HAMMER2_RESOLVE_ALWAYS);
		if ((ochain->flags & HAMMER2_CHAIN_DELETED) ||
		    (oparent->flags & HAMMER2_CHAIN_DELETED) ||
		    ochain->parent != oparent) {
			hprintf("CHECKDIR inum %016llx RETRY\n",
			    (long long)inum);
			error = HAMMER2_ERROR_EAGAIN;
		}
	}
	return (error);
}

/*
 * Backend for hammer2_vfs_root().
 *
 * This is called when a newly mounted PFS has not yet synchronized
 * to the inode_tid and modify_tid.
 */
void
hammer2_xop_ipcluster(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_ipcluster_t *xop = &arg->xop_ipcluster;
	hammer2_chain_t *chain;
	int error;

	chain = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (chain)
		error = chain->error;
	else
		error = HAMMER2_ERROR_EIO;

	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Backend for hammer2_readdir().
 */
void
hammer2_xop_readdir(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_readdir_t *xop = &arg->xop_readdir;
	hammer2_chain_t *chain, *parent;
	hammer2_key_t lkey, key_next;
	int error = 0;
	int fed = 0;	/* XXX Linux: chains fed, see the bound below */

	lkey = xop->lkey;

	/*
	 * The inode's chain is the iterator.  If we cannot acquire it our
	 * contribution ends here.
	 */
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL) {
		hprintf("NULL parent\n");
		goto done;
	}

	/*
	 * Directory scan [re]start and loop, the feed inherits the chain's
	 * lock so do not unlock it on the iteration.
	 */
	chain = hammer2_chain_lookup(&parent, &key_next, lkey, lkey, &error,
	    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	if (chain == NULL)
		chain = hammer2_chain_lookup(&parent, &key_next, lkey,
		    HAMMER2_KEY_MAX, &error,
		    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED |
		    HAMMER2_LOOKUP_AHEAD);	/* Linux */
	while (chain) {
		error = hammer2_xop_feed(&xop->head, chain, clindex, 0);
		if (error)
			goto break2;
		/*
		 * XXX Linux: this runs in the frontend's thread, so nothing
		 * drains the FIFO while it feeds, and a scan to the end made
		 * every getdents(2) on a directory of n entries walk n chains
		 * and grow the FIFO to hold them: xfstests generic/676, which
		 * seeks in a directory of 4000, took 700 s.  DragonFly's
		 * backend thread blocks on a full FIFO and is aborted when the
		 * frontend retires.  Here the scan stops after the nmax
		 * entries the frontend asked for, sized from the caller's
		 * buffer so one descent from the inode serves one getdents(2),
		 * and leaves in rkey the key the frontend's next XOP starts
		 * from, the lowest of the elements' so that no entry a slower
		 * element has not fed is emitted.  rkey stays HAMMER2_KEY_MAX
		 * at the end.
		 */
		if (++fed == xop->nmax) {
			if (chain->bref.key < HAMMER2_KEY_MAX &&
			    chain->bref.key + 1 < xop->rkey)
				xop->rkey = chain->bref.key + 1;
			goto break2;
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    HAMMER2_KEY_MAX, &error,
		    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED |
		    HAMMER2_LOOKUP_AHEAD);	/* Linux */
	}
break2:
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
done:
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
}

/*
 * XXX Linux: hammer2_inode_chain() for a search of names in directory (dip),
 * which begins at the index block the last hammer2_xop_nresolve() there ended
 * in where it covers the keys.  An entry is made, removed or renamed right
 * after its name was looked up, and going down from the inode again locked
 * every block on the way alone.
 */
static hammer2_chain_t *
hammer2_xop_name_parent(hammer2_inode_t *dip, int clindex, int how,
    hammer2_key_t key_beg, hammer2_key_t key_end)
{
	hammer2_chain_t *kept;

	hammer2_spin_sh(&dip->cluster_spin);
	kept = dip->name_parent;
	if (kept)
		hammer2_chain_ref(kept);
	hammer2_spin_unsh(&dip->cluster_spin);

	return (hammer2_inode_chain_near(dip, clindex,
	    HAMMER2_RESOLVE_ALWAYS | how, kept, key_beg, key_end));
}

/*
 * XXX Linux: the number of the inode a name has, read from the entry in
 * (parent)'s table.  The chain a lookup made for the entry was allocated,
 * linked, locked, unlinked and freed for that number alone.  Entries of one
 * hash follow each other.  Returns 0 where the name was not found before
 * *keyp, from which the search goes on; that is 0 at the end of all keys.
 */
static hammer2_key_t
hammer2_xop_name_inum(hammer2_chain_t *parent, hammer2_key_t *keyp,
    const char *name, size_t name_len)
{
	hammer2_key_t key_beg = *keyp;
	hammer2_blockref_t bref;

	while (hammer2_chain_dirents(parent, *keyp, &bref, 1, keyp) &&
	    bref.key <= key_beg + HAMMER2_DIRHASH_LOMASK) {
		if (bref.embed.dirent.namlen == name_len &&
		    bcmp(bref.check.buf, name, name_len) == 0) {
			*keyp = key_beg;	/* the chain reads a number of 0 */
			return (bref.embed.dirent.inum);
		}
		if (*keyp == 0)
			break;
	}

	return (0);
}

/*
 * Backend for hammer2_nresolve().
 *
 * XXX Linux: a chain is freed with its last reference and its parent with its
 * last child, so nothing held the directory's own blocks after a lookup, and
 * the next one made and freed the chain of each block on its way again.  The
 * block the last name was looked for in is kept in the directory, which holds
 * the blocks above it, and the search begins at the first of them that covers
 * the name's keys.  It is kept with the chains of ccache, and is as they are a
 * reference and nothing more: neither a lock nor a buffer.
 */
void
hammer2_xop_nresolve(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_nresolve_t *xop = &arg->xop_nresolve;
	hammer2_inode_t *dip = xop->head.ip1;	/* XXX Linux */
	hammer2_chain_t *chain, *parent, *kept;
	hammer2_key_t lhc, key_next, key, inum = 0;	/* XXX Linux: key, inum */
	const char *name;
	size_t name_len;
	unsigned long listed = READ_ONCE(dip->listed);	/* XXX Linux */
	int error, ahead = 0;

	/*
	 * XXX Linux: ls -l and find look up each name they have just listed.
	 * The order is the names' hash and says nothing of the inodes, whose
	 * blocks were read one at a time; within a second of a listing, or of
	 * the lookup before, the blocks that follow are asked for as well.
	 */
	if (listed && time_before(jiffies, listed + HZ)) {
		ahead = HAMMER2_LOOKUP_AHEAD;
		if (listed != (jiffies | 1))
			WRITE_ONCE(dip->listed, jiffies | 1);
	}

	chain = NULL;
	name = xop->head.name1;
	name_len = xop->head.name1_len;
	lhc = hammer2_dirhash(name, name_len);

	parent = hammer2_xop_name_parent(dip, clindex, HAMMER2_RESOLVE_SHARED,
	    lhc, lhc + HAMMER2_DIRHASH_LOMASK);		/* XXX Linux */
	kept = NULL;
	if (parent == NULL) {
		hprintf("NULL parent\n");
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/* Lookup the directory entry. */
	chain = hammer2_chain_lookup(&parent, &key_next, lhc,
	    lhc + HAMMER2_DIRHASH_LOMASK, &error,
	    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED |
	    HAMMER2_LOOKUP_NODIRENT);			/* XXX Linux */
	if (chain == NULL && error == 0) {		/* XXX Linux */
		key = lhc;
		inum = hammer2_xop_name_inum(parent, &key, name, name_len);
		/* a long name, or the next table, holds the rest of the hash */
		if (inum == 0 && key && key <= lhc + HAMMER2_DIRHASH_LOMASK)
			chain = hammer2_chain_lookup(&parent, &key_next, key,
			    lhc + HAMMER2_DIRHASH_LOMASK, &error,
			    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	}
	while (chain) {
		if (hammer2_chain_dirent_test(chain, name, name_len))
			break;
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    lhc + HAMMER2_DIRHASH_LOMASK, &error,
		    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	}

	/* XXX Linux: the block the search ended in, for the next one */
	if (parent->bref.type == HAMMER2_BREF_TYPE_INDIRECT &&
	    READ_ONCE(dip->name_parent) != parent) {
		hammer2_chain_ref(parent);
		hammer2_spin_ex(&dip->cluster_spin);
		kept = dip->name_parent;
		WRITE_ONCE(dip->name_parent, parent);
		hammer2_spin_unex(&dip->cluster_spin);
	}

	/* Locate the target inode for a directory entry. */
	if (chain && chain->error == 0 &&
	    chain->bref.type == HAMMER2_BREF_TYPE_DIRENT)
		inum = chain->bref.embed.dirent.inum;
	if (inum) {
		error = hammer2_chain_inode_find(dip->pmp, dip, inum, clindex,
		    HAMMER2_LOOKUP_SHARED | ahead, &parent, &chain);
	} else if (chain && error == 0) {
		error = chain->error;
	}
done:
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (kept)	/* XXX Linux: the one it replaced, with no chain locked */
		hammer2_chain_drop(kept);
}

/*
 * Backend for hammer2_vop_nremove(), hammer2_vop_nrmdir(), and
 * backend for pfs_delete.
 *
 * This function locates and removes a directory entry, and will lookup
 * and return the underlying inode.  For directory entries the underlying
 * inode is not removed.  If the directory entry is the actual inode itself,
 * it may be conditonally removed and returned.
 *
 * WARNING!  Any target inode's nlinks may not be synchronized to the
 *	     in-memory inode.  The frontend's hammer2_inode_unlink_finisher()
 *	     is responsible for the final disposition of the actual inode.
 */
void
hammer2_xop_unlink(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_unlink_t *xop = &arg->xop_unlink;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next, lhc;
	const char *name;
	size_t name_len;
	uint8_t type;
	int error, error2, dopermanent, doforce;
again:
	/* Requires exclusive lock. */
	name = xop->head.name1;
	name_len = xop->head.name1_len;
	lhc = hammer2_dirhash(name, name_len);
	parent = hammer2_xop_name_parent(xop->head.ip1, clindex, 0,
	    lhc, lhc + HAMMER2_DIRHASH_LOMASK);		/* XXX Linux */
	chain = NULL;
	if (parent == NULL) {
		hprintf("NULL parent\n");
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/* Lookup the directory entry. */
	chain = hammer2_chain_lookup(&parent, &key_next, lhc,
	    lhc + HAMMER2_DIRHASH_LOMASK, &error, HAMMER2_LOOKUP_ALWAYS);
	while (chain) {
		if (hammer2_chain_dirent_test(chain, name, name_len))
			break;
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    lhc + HAMMER2_DIRHASH_LOMASK, &error,
		    HAMMER2_LOOKUP_ALWAYS);
	}

	/*
	 * The directory entry will either be a BREF_TYPE_DIRENT or a
	 * BREF_TYPE_INODE.  We always permanently delete DIRENTs, but
	 * must go by xop->dopermanent for BREF_TYPE_INODE.
	 *
	 * Note that the target chain's nlinks may not be synchronized with
	 * the in-memory hammer2_inode_t structure, so we don't try to do
	 * anything fancy here.  The frontend deals with nlinks
	 * synchronization.
	 */
	if (chain && chain->error == 0) {
		dopermanent = xop->dopermanent & H2DOPERM_PERMANENT;
		doforce = xop->dopermanent & H2DOPERM_FORCE;

		/*
		 * If the directory entry is the actual inode then use its
		 * type for the directory typing tests, otherwise if it is
		 * a directory entry, pull the type field from the entry.
		 *
		 * Directory entries are always permanently deleted
		 * (because they aren't the actual inode).
		 */
		if (chain->bref.type == HAMMER2_BREF_TYPE_DIRENT) {
			type = chain->bref.embed.dirent.type;
			dopermanent |= HAMMER2_DELETE_PERMANENT;
		} else {
			type = chain->data->ipdata.meta.type;
		}

		/*
		 * Check directory typing and delete the entry.
		 *
		 * Unfortunately, checkdirempty() may have to unlock (parent).
		 * If it no longer matches chain->parent after re-locking,
		 * EAGAIN is returned.
		 */
		if (type == HAMMER2_OBJTYPE_DIRECTORY && doforce) {
			/*
			 * If doforce then execute the operation even if
			 * the directory is not empty or errored.  We
			 * ignore chain->error here, allowing an errored
			 * chain (aka directory entry) to still be deleted.
			 */
			error = hammer2_chain_delete(parent, chain,
			    xop->head.mtid, dopermanent);
		} else if (type == HAMMER2_OBJTYPE_DIRECTORY &&
		    xop->isdir == 0) {
			error = HAMMER2_ERROR_EISDIR;
		} else if (type == HAMMER2_OBJTYPE_DIRECTORY &&
		    (error = checkdirempty(parent, chain, clindex)) != 0) {
			/* error may be EAGAIN or ENOTEMPTY. */
			if (error == HAMMER2_ERROR_EAGAIN) {
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
				hammer2_chain_unlock(parent);
				hammer2_chain_drop(parent);
				goto again;
			}
		} else if (type != HAMMER2_OBJTYPE_DIRECTORY &&
		    xop->isdir >= 1) {
			error = HAMMER2_ERROR_ENOTDIR;
		} else {
			/*
			 * Delete the directory entry.  chain might also
			 * be a directly-embedded inode.
			 *
			 * Allow the deletion to proceed even if the chain
			 * is errored.  Give priority to error-on-delete over
			 * chain->error.
			 */
			error = hammer2_chain_delete(parent, chain,
			    xop->head.mtid, dopermanent);
			if (error == 0)
				error = chain->error;
		}
	} else {
		if (chain && error == 0)
			error = chain->error;
	}

	/*
	 * If chain is a directory entry we must resolve it.  We do not try
	 * to manipulate the contents as it might not be synchronized with
	 * the frontend hammer2_inode_t, nor do we try to lookup the
	 * frontend hammer2_inode_t here (we are the backend!).
	 */
	if (chain && chain->bref.type == HAMMER2_BREF_TYPE_DIRENT &&
	    (xop->dopermanent & H2DOPERM_IGNINO) == 0) {
		lhc = chain->bref.embed.dirent.inum;
		error2 = hammer2_chain_inode_find(chain->pmp, NULL, lhc, clindex,
		    0, &parent, &chain);
		if (error2) {
			hprintf("lhc %016llx failed\n", (long long)lhc);
			error2 = 0; /* silently ignore */
		}
		if (error == 0)
			error = error2;
	}

	/*
	 * Return the inode target for further action.  Typically used by
	 * hammer2_inode_unlink_finisher().
	 */
done:
	hammer2_xop_feed(&xop->head, chain, clindex, error);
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

/*
 * Backend for hammer2_vop_nrename().
 *
 * This handles the backend rename operation.  Typically this renames
 * directory entries but can also be used to rename embedded inodes.
 *
 * NOTE! The frontend is responsible for updating the inode meta-data in
 *	 the file being renamed and for decrementing the target-replaced
 *	 inode's nlinks, if present.
 */
void
hammer2_xop_nrename(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_nrename_t *xop = &arg->xop_nrename;
	hammer2_pfs_t *pmp;
	hammer2_chain_t *parent, *chain, *nchain = NULL, *tmp;
	hammer2_inode_t *ip;
	hammer2_inode_data_t *wipdata;
	hammer2_key_t key_next, lhc, okey;
	const char *name;
	size_t name_len;
	int e2, error, ndel = 0;

	/*
	 * If ip4 is non-NULL we must check to see if the entry being
	 * overwritten is a non-empty directory.
	 */
	ip = xop->head.ip4;
	if (ip) {
		chain = hammer2_inode_chain(ip, clindex,
		    HAMMER2_RESOLVE_ALWAYS);
		if (chain == NULL) {
			error = HAMMER2_ERROR_EIO;
			parent = NULL;
			goto done;
		}
		if ((error = chain->error) != 0) {	/* XXX Linux: no data */
			parent = NULL;
			goto done;
		}
		if (chain->data->ipdata.meta.type == HAMMER2_OBJTYPE_DIRECTORY &&
		    (error = checkdirempty(NULL, chain, clindex)) != 0) {
			KKASSERT(error != HAMMER2_ERROR_EAGAIN);
			parent = NULL;
			goto done;
		}
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}

	/*
	 * We need the precise parent chain to issue the deletion.
	 *
	 * If this is a directory entry we must locate the underlying
	 * inode.  If it is an embedded inode we can act directly on it.
	 */
	ip = xop->head.ip2;
	pmp = ip->pmp;
	chain = NULL;
	error = 0;

	if (xop->ip_key & HAMMER2_DIRHASH_VISIBLE) {
		/* Find ip's direct parent chain. */
		chain = hammer2_inode_chain(ip, clindex,
		    HAMMER2_RESOLVE_ALWAYS);
		if (chain == NULL) {
			error = HAMMER2_ERROR_EIO;
			parent = NULL;
			goto done;
		}
		if (ip->flags & HAMMER2_INODE_CREATING) {
			parent = NULL;
		} else {
			parent = hammer2_chain_getparent(chain,
			    HAMMER2_RESOLVE_ALWAYS);
			if (parent == NULL) {
				error = HAMMER2_ERROR_EIO;
				goto done;
			}
		}
	} else {
		/*
		 * The directory entry for the head.ip1 inode
		 * is in fdip, do a namespace search.
		 */
		name = xop->head.name1;
		name_len = xop->head.name1_len;
		lhc = hammer2_dirhash(name, name_len);
		parent = hammer2_xop_name_parent(xop->head.ip1, clindex, 0,
		    lhc, lhc + HAMMER2_DIRHASH_LOMASK);	/* XXX Linux */
		if (parent == NULL) {
			hprintf("NULL parent\n");
			error = HAMMER2_ERROR_EIO;
			goto done;
		}

		/* Lookup the directory entry. */
		chain = hammer2_chain_lookup(&parent, &key_next, lhc,
		    lhc + HAMMER2_DIRHASH_LOMASK, &error,
		    HAMMER2_LOOKUP_ALWAYS);
		while (chain) {
			if (hammer2_chain_dirent_test(chain, name, name_len))
				break;
			chain = hammer2_chain_next(&parent, chain, &key_next,
			    lhc + HAMMER2_DIRHASH_LOMASK, &error,
			    HAMMER2_LOOKUP_ALWAYS);
		}
	}

	if (chain == NULL) {
		/* XXX Shouldn't happen, but does under fsstress. */
		hprintf("\"%s\" -> \"%s\" ENOENT\n",
		    xop->head.name1, xop->head.name2);
		if (error == 0)
			error = HAMMER2_ERROR_ENOENT;
		goto done;
	}

	if (chain->error) {
		error = chain->error;
		goto done;
	}

	/*
	 * XXX Linux: upstream deletes the entry, gives it its new name and
	 * then inserts it, and a volume without room can refuse the last two,
	 * which left the file with no name.  What can be refused comes first
	 * here: a directory entry gets a new chain, made detached, and an
	 * embedded inode is made modified.  The new name is inserted ahead of
	 * the removal of the one it replaces, whose key is another, and a
	 * refusal after the deletion puts the entry back at its own key, in
	 * the slot the deletion freed.
	 */
	okey = chain->bref.key;
	nchain = chain;
	if (chain->bref.type == HAMMER2_BREF_TYPE_DIRENT) {
		nchain = NULL;
		tmp = NULL;
		error = hammer2_chain_create(&tmp, &nchain, chain->hmp, pmp,
		    chain->bref.methods, xop->lhc, 0, HAMMER2_BREF_TYPE_DIRENT,
		    xop->head.name2_len <= sizeof(chain->bref.check.buf) ?
		    0 : HAMMER2_ALLOC_MIN, xop->head.mtid, 0, 0);
		if (error == 0) {
			hammer2_chain_lockdep_detached(&nchain->lock);
			error = hammer2_chain_modify(nchain, xop->head.mtid,
			    0, 0);
		}
		if (error)
			goto done;
		nchain->bref.embed.dirent = chain->bref.embed.dirent;
		nchain->bref.embed.dirent.namlen = xop->head.name2_len;
		/* Both are zero past the name, the chain being new. */
		bcopy(xop->head.name2, nchain->bytes ? nchain->data->buf :
		    nchain->bref.check.buf, xop->head.name2_len);
	} else {
		error = hammer2_chain_modify(chain, xop->head.mtid, 0, 0);
		if (error)
			goto done;
	}

	/*
	 * Delete it, then create it in the new namespace.
	 *
	 * An error can occur if the chain being deleted requires
	 * modification and the media is full.
	 */
	error = hammer2_chain_delete(parent, chain, xop->head.mtid, 0);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		parent = NULL; /* safety */
	} else {
		hprintf("NULL parent\n");
		error = EINVAL;
	}
	if (error)
		goto done;
	hammer2_chain_lockdep_detached(&chain->lock);	/* XXX Linux */

	parent = hammer2_xop_name_parent(xop->head.ip3, clindex, 0,
	    xop->lhc, xop->lhc);	/* XXX Linux */
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		goto undo;
	}
	tmp = hammer2_chain_lookup(&parent, &key_next, xop->lhc, xop->lhc,
	    &error, 0);
	KKASSERT(tmp == NULL);
	if (error == 0)
		error = hammer2_chain_create(&parent, &nchain, NULL, pmp,
		    HAMMER2_METH_DEFAULT, xop->lhc, 0, HAMMER2_BREF_TYPE_INODE,
		    HAMMER2_INODE_BYTES, xop->head.mtid, 0, 0);
	if (error)
		goto undo;

	/*
	 * Delete all matching directory entries.  That is, get rid of
	 * multiple duplicates if present, as a self-healing mechanism.
	 * This will result in some ping-ponging of the directory key
	 * iterator but that is ok.
	 *
	 * XXX Linux: the iterator has an error of its own.  Upstream shares
	 * one, and the next step cleared that of a deletion just refused, so
	 * the rename answered 0 and the directory had the name twice.
	 */
	tmp = hammer2_chain_lookup(&parent, &key_next,
	    xop->lhc & ~HAMMER2_DIRHASH_LOMASK,
	    xop->lhc | HAMMER2_DIRHASH_LOMASK, &e2, HAMMER2_LOOKUP_ALWAYS);
	while (tmp) {
		/*
		 * XXX Linux: the dirent test takes a chain whose read
		 * failed as the name when the name sits in the data,
		 * and this loop runs over the whole range, so such a
		 * chain may hold another name.  It is deleted only as
		 * the DIRENT of the inode being replaced, whose number
		 * its blockref carries; keeping that one would leave
		 * two entries of the name and the inode a link short.
		 */
		if (tmp != nchain &&
		    hammer2_chain_dirent_test(tmp, xop->head.name2,
		    xop->head.name2_len) &&
		    (tmp->data != NULL || tmp->error == 0 ||
		    (tmp->bref.type == HAMMER2_BREF_TYPE_DIRENT &&
		    (xop->head.name2_len <= sizeof(tmp->bref.check.buf) ||
		    (xop->tip_inum != 0 &&
		    tmp->bref.embed.dirent.inum == xop->tip_inum))))) {
			e2 = hammer2_chain_delete(parent, tmp,
			    xop->head.mtid, 0);
			if (error == 0)
				error = e2;
			if (e2 == 0)
				++ndel;
		}
		tmp = hammer2_chain_next(&parent, tmp, &key_next,
		    xop->lhc | HAMMER2_DIRHASH_LOMASK, &e2,
		    HAMMER2_LOOKUP_ALWAYS);
	}
	/*
	 * XXX Linux: the undo puts the source back and not an entry deleted
	 * here, so an iterator that stopped after the old name went left
	 * neither name.  With the name gone the rename has nothing to undo.
	 */
	if (error == 0 && ndel == 0)
		error = e2;
	if (error) {
		/* The lookup puts parent on the block that holds it. */
		tmp = hammer2_chain_lookup(&parent, &key_next, xop->lhc,
		    xop->lhc, &e2, 0);
		if (tmp) {
			hammer2_chain_delete(parent, tmp, xop->head.mtid, 0);
			hammer2_chain_unlock(tmp);
			hammer2_chain_drop(tmp);
		}
		goto undo;
	}

	/*
	 * The frontend will officially replicate the field adjustments of an
	 * embedded inode and is the real final authority, but we also do it
	 * here to maintain consistency in case of a crash.
	 */
	if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
		wipdata = &chain->data->ipdata;
		bzero(wipdata->filename, sizeof(wipdata->filename));
		bcopy(xop->head.name2, wipdata->filename, xop->head.name2_len);
		wipdata->meta.name_key = xop->lhc;
		wipdata->meta.name_len = xop->head.name2_len;
		wipdata->meta.iparent = xop->head.ip3->meta.inum;
	}
	goto done;
undo:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	e2 = HAMMER2_ERROR_EIO;
	if (parent) {
		tmp = hammer2_chain_lookup(&parent, &key_next, okey, okey,
		    &e2, 0);
		KKASSERT(tmp == NULL);
		if (e2 == 0)
			e2 = hammer2_chain_create(&parent, &chain, NULL, pmp,
			    HAMMER2_METH_DEFAULT, okey, 0,
			    HAMMER2_BREF_TYPE_INODE, HAMMER2_INODE_BYTES,
			    xop->head.mtid, 0, 0);
	}
	if (e2)
		hprintf("\"%s\" is lost, error %08x\n", xop->head.name1, e2);
done:
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (nchain && nchain != chain) {
		hammer2_chain_unlock(nchain);
		hammer2_chain_drop(nchain);
	}
}

/*
 * Directory collision resolver scan helper (backend, threaded).
 *
 * Used by the inode create code to locate an unused lhc.
 */
void
hammer2_xop_scanlhc(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_scanlhc_t *xop = &arg->xop_scanlhc;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	int error = 0;

	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL) {
		hprintf("NULL parent\n");
		chain = NULL;
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/*
	 * Lookup all possibly conflicting directory entries, the feed
	 * inherits the chain's lock so do not unlock it on the iteration.
	 */
	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc,
	    xop->lhc + HAMMER2_DIRHASH_LOMASK, &error,
	    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	while (chain) {
		error = hammer2_xop_feed(&xop->head, chain, clindex, 0);
		if (error) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			chain = NULL; /* safety */
			goto done;
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    xop->lhc + HAMMER2_DIRHASH_LOMASK, &error,
		    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	}
done:
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
}

/*
 * Generic lookup of a specific key.
 */
void
hammer2_xop_lookup(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_lookup_t *xop = &arg->xop_lookup;
	hammer2_chain_t *chain, *parent;
	hammer2_key_t key_next;
	int error = 0;

	chain = NULL;
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL) {
		hprintf("NULL parent\n");
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/*
	 * Lookup all possibly conflicting directory entries, the feed
	 * inherits the chain's lock so do not unlock it on the iteration.
	 */
	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc, xop->lhc,
	    &error, HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
	if (error == 0) {
		if (chain)
			error = chain->error;
		else
			error = HAMMER2_ERROR_ENOENT;
	}
done:	/* XXX Linux: above the feed, or a gone element never answers */
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
}

void
hammer2_xop_delete(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_lookup_t *xop = &arg->xop_lookup;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	int error = 0;

	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	chain = NULL;
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/*
	 * Lookup all possibly conflicting directory entries, the feed
	 * inherits the chain's lock so do not unlock it on the iteration.
	 */
	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc, xop->lhc,
	    &error, HAMMER2_LOOKUP_NODATA);
	if (error == 0) {
		if (chain)
			error = chain->error;
		else
			error = HAMMER2_ERROR_ENOENT;
	}
	if (chain)
		error = hammer2_chain_delete(parent, chain, xop->head.mtid,
		    HAMMER2_DELETE_PERMANENT);
done:	/* XXX Linux: as in hammer2_xop_lookup() */
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
}

/*
 * Generic scan
 *
 * WARNING! Fed chains must be locked shared so ownership can be transfered
 *	    and to prevent frontend/backend stalls that would occur with an
 *	    exclusive lock.  The shared lock also allows chain->data to be
 *	    retained.
 */
#if defined(HAMMER2_LOCKDEBUG)
/*
 * Linux: ends one element's scan of a regular file, by clindex, on EIO
 * before its first chain, so a test can read the seek's answer when one
 * master fails and another holds a key past the cursor.
 */
static int hammer2_scan_fail_elm = -1;
module_param_named(scan_fail_elm, hammer2_scan_fail_elm, int, 0644);
#endif

void
hammer2_xop_scanall(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_scanall_t *xop = &arg->xop_scanall;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	hammer2_key_t last;	/* XXX Linux */
	int cost = 0;		/* XXX Linux: fed so far, see the limit below */
	int flags = xop->lookup_flags;	/* Linux */
	int error = 0;

	/* Assert required flags. */
	KKASSERT(xop->resolve_flags & HAMMER2_RESOLVE_SHARED);
	KKASSERT(xop->lookup_flags & HAMMER2_LOOKUP_SHARED);
	if (xop->have_tid)	/* Linux: each loaded below, or not at all */
		flags = (flags & ~HAMMER2_LOOKUP_ALWAYS) | HAMMER2_LOOKUP_NODATA;

	/*
	 * The inode's chain is the iterator.  If we cannot acquire it our
	 * contribution ends here.
	 */
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    xop->resolve_flags);
	if (parent == NULL) {
		hprintf("NULL parent\n");
		goto done;
	}

#if defined(HAMMER2_LOCKDEBUG)
	if (clindex == READ_ONCE(hammer2_scan_fail_elm) &&
	    xop->head.ip1->meta.type == HAMMER2_OBJTYPE_REGFILE) {
		error = HAMMER2_ERROR_EIO;	/* XXX Linux: scan_fail_elm */
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		goto done;
	}
#endif

	/*
	 * Generic scan of exact records.  Note that indirect blocks are
	 * automatically recursed and will not be returned.
	 *
	 * XXX Linux: unless lever 2's threshold is set, when an indirect block
	 * below it is fed as a range record; see hammer2_chain_lookup_core().
	 * Zero is the carried scan.
	 */
	chain = hammer2_chain_lookup_prune(&parent, &key_next, xop->key_beg,
	    xop->key_end, &error, flags, xop->prune_tid);
	while (chain) {
		if (xop->have_tid &&
		    chain->bref.type != HAMMER2_BREF_TYPE_INDIRECT &&
		    !hammer2_scan_have(&chain->bref, xop->have_tid)) {
			hammer2_chain_unlock(chain);
			hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS |
			    HAMMER2_RESOLVE_SHARED);
		}
		error = hammer2_xop_feed(&xop->head, chain, clindex, 0);
		if (error)
			goto break2;
		/*
		 * XXX Linux: as hammer2_xop_readdir() does, and for its
		 * reason: nothing drains the FIFO while this feeds, so a scan
		 * to the end holds a whole file's blocks at once, and behind a
		 * connection it is one request, whose bound a file longer than
		 * the link carries in that time never meets.  Past the limit
		 * the scan stops, key_end becomes the last key it covered, and
		 * a later element scans no further.
		 */
		cost += hammer2_scan_have(&chain->bref, xop->have_tid) ?
		    HAMMER2_SCAN_COST :
		    max_t(int, chain->bytes, HAMMER2_SCAN_COST);
		if (xop->limit && cost >= xop->limit) {
			last = chain->bref.keybits >= 64 ? HAMMER2_KEY_MAX :
			    (chain->bref.key |
			     (((hammer2_key_t)1 << chain->bref.keybits) - 1));
			if (last < xop->key_end)
				xop->key_end = last;
			goto break2;
		}
		chain = hammer2_chain_next_prune(&parent, chain, &key_next,
		    xop->key_end, &error, flags, xop->prune_tid);
	}
break2:
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
done:
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
}

/*
 * Helper to create a directory entry.
 */
void
hammer2_xop_inode_mkdirent(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_mkdirent_t *xop = &arg->xop_mkdirent;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	size_t data_len;
	int error;

	parent = hammer2_xop_name_parent(xop->head.ip1, clindex, 0,
	    xop->lhc, xop->lhc);	/* XXX Linux */
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		chain = NULL;
		goto fail;
	}

	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc, xop->lhc,
	    &error, 0);
	if (chain) {
		error = HAMMER2_ERROR_EEXIST;
		goto fail;
	}
	if (error)	/* XXX Linux: unread, the name may be there */
		goto fail;

	/*
	 * We may be able to embed the directory entry directly in the
	 * blockref.
	 */
	if (xop->dirent.namlen <= sizeof(chain->bref.check.buf))
		data_len = 0;
	else
		data_len = HAMMER2_ALLOC_MIN;
	error = hammer2_chain_create(&parent, &chain, NULL, xop->head.ip1->pmp,
	    HAMMER2_METH_DEFAULT, xop->lhc, 0, HAMMER2_BREF_TYPE_DIRENT,
	    data_len, xop->head.mtid, 0, 0);
	if (error == 0) {
		/*
		 * WARNING: chain->data->buf is sized to chain->bytes,
		 *	    do not use sizeof(chain->data->buf), which
		 *	    will be much larger.
		 */
		error = hammer2_chain_modify(chain, xop->head.mtid, 0, 0);
		if (error == 0) {
			chain->bref.embed.dirent = xop->dirent;
			if (xop->dirent.namlen <= sizeof(chain->bref.check.buf))
				bcopy(xop->head.name1, chain->bref.check.buf,
				    xop->dirent.namlen);
			else
				bcopy(xop->head.name1, chain->data->buf,
				    xop->dirent.namlen);
		}
	}
fail:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Inode create helper (threaded, backend).
 *
 * Used by ncreate, nmknod, nsymlink, nmkdir.
 * Used by nlink and rename to create HARDLINK pointers.
 *
 * Frontend holds the parent directory ip locked exclusively.  We
 * create the inode and feed the exclusively locked chain to the
 * frontend.
 */
void
hammer2_xop_inode_create(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_create_t *xop = &arg->xop_create;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	int error;

	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		chain = NULL;
		goto fail;
	}

	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc, xop->lhc,
	    &error, 0);
	if (chain) {
		error = HAMMER2_ERROR_EEXIST;
		goto fail;
	}
	if (error)	/* XXX Linux: unread, the name may be there */
		goto fail;

	error = hammer2_chain_create(&parent, &chain, NULL, xop->head.ip1->pmp,
	    HAMMER2_METH_DEFAULT, xop->lhc, 0, HAMMER2_BREF_TYPE_INODE,
	    HAMMER2_INODE_BYTES, xop->head.mtid, 0, xop->flags);
	if (error == 0) {
		error = hammer2_chain_modify(chain, xop->head.mtid, 0, 0);
		if (error == 0) {
			chain->data->ipdata.meta = xop->meta;
			if (xop->head.name1) {
				bcopy(xop->head.name1,
				    chain->data->ipdata.filename,
				    xop->head.name1_len);
				chain->data->ipdata.meta.name_len =
				    xop->head.name1_len;
			}
			chain->data->ipdata.meta.name_key = xop->lhc;
		}
	}
fail:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Linux: an element joined the PFS or left it, and what a create noted of the
 * inode numbers is no more so.  Counted, so that a create which looked before
 * does not note it after.  Called once the elements read as they now are.
 */
void
hammer2_inum_unclear(hammer2_pfs_t *pmp)
{
	smp_wmb();	/* pairs with hammer2_xop_inode_create_det()'s */
	hammer2_spin_ex(&pmp->list_spin);
	WRITE_ONCE(pmp->inum_gen, pmp->inum_gen + 1);
	WRITE_ONCE(pmp->inum_clear, 0);
	hammer2_spin_unex(&pmp->list_spin);
}

/*
 * Create inode as above but leave it detached from the hierarchy.
 */
void
hammer2_xop_inode_create_det(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_create_t *xop = &arg->xop_create;
	hammer2_chain_t *parent = NULL, *chain = NULL, *null_parent, *root;
	hammer2_inode_t *pip, *iroot;
	hammer2_pfs_t *pmp;		/* XXX Linux */
	hammer2_key_t key_next, key_end, clear;
	unsigned int gen;		/* XXX Linux */
	int error;

	pip = xop->head.ip1;
	pmp = pip->pmp;
	iroot = pmp->iroot;

	/*
	 * XXX Linux: on one element the numbers of a run are looked for at
	 * once, and the creates that get the rest of it go by that.  Every
	 * create in the PFS took and gave back the root and each block of the
	 * inode index here, to find a number unused that the allocator had
	 * just counted up to.  Only a sync inserts into the index, inodes
	 * whose numbers were given out here.  Another element's inodes come in
	 * with numbers from another host, so with several each number is
	 * looked for.
	 */
	key_end = xop->lhc;
	gen = READ_ONCE(pmp->inum_gen);
	smp_rmb();	/* the elements are read after it, see below */
	if (iroot->cluster.nchains == 1) {
		clear = READ_ONCE(pmp->inum_clear);
		key_end |= HAMMER2_INUM_RUN - 1;
		if (clear <= xop->lhc && (clear | (HAMMER2_INUM_RUN - 1)) ==
		    key_end) {
			/* a mounted PFS keeps its only element */
			root = iroot->cluster.array[clindex].chain;
			goto create;
		}
	}

	/*
	 * XXX Linux: shared, as nothing under the root changes here.  Every
	 * create in the PFS comes through, and held exclusively they waited
	 * for each other at the root and at each block of the inode index.
	 */
	parent = hammer2_inode_chain(iroot, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		goto fail;
	}

	chain = hammer2_chain_lookup(&parent, &key_next, xop->lhc, key_end,
	    &error, HAMMER2_LOOKUP_SHARED);
	if (chain && chain->bref.key == xop->lhc) {
		error = HAMMER2_ERROR_EEXIST;
		goto fail;
	}
	if (chain) {		/* XXX Linux: the nearest above it */
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
	} else if (error) {	/* XXX Linux: unread, the name may be there */
		goto fail;
	} else if (key_end != xop->lhc) {
		/* not where an element joined, or came and went, meanwhile */
		hammer2_spin_ex(&pmp->list_spin);
		if (pmp->inum_gen == gen)
			WRITE_ONCE(pmp->inum_clear, xop->lhc);
		hammer2_spin_unex(&pmp->list_spin);
	}
	root = parent;
create:
	/*
	 * Create as a detached chain with no parent.  We must specify
	 * methods.
	 */
	null_parent = NULL;
	error = hammer2_chain_create(&null_parent, &chain, root->hmp,
	    pmp, HAMMER2_ENC_COMP(pip->meta.comp_algo) +
	    HAMMER2_ENC_CHECK(pip->meta.check_algo), xop->lhc, 0,
	    HAMMER2_BREF_TYPE_INODE, HAMMER2_INODE_BYTES,
	    xop->head.mtid, 0, xop->flags);
	/* XXX Linux: its lock level, that of a chain in the inode index. */
	if (chain)
		hammer2_chain_lockdep_nest(&chain->lock, &root->lock);
	if (error == 0) {
		error = hammer2_chain_modify(chain, xop->head.mtid, 0, 0);
		if (error == 0) {
			chain->data->ipdata.meta = xop->meta;
			if (xop->head.name1) {
				bcopy(xop->head.name1,
				    chain->data->ipdata.filename,
				    xop->head.name1_len);
				chain->data->ipdata.meta.name_len =
				    xop->head.name1_len;
			}
			chain->data->ipdata.meta.name_key = xop->lhc;
		}
	}
fail:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Take a detached chain and insert it into the topology.
 *
 * XXX Linux: the XOP's body, which hammer2_inode_chain_ins() also calls with
 * no XOP.  The inode's chain is returned locked, NULL where there is none.
 * (cursorp), where not NULL, is hammer2_sync_queue()'s: the block the insert
 * before this one ended at, with a reference and its data held.
 */
int
hammer2_inode_insert_chain(hammer2_inode_t *ip, int clindex,
    hammer2_tid_t mtid, hammer2_chain_t **cursorp, hammer2_chain_t **chainp)
{
	const hammer2_key_t lhc = ip->meta.inum;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	int error, how;

	/*
	 * (parent) will be the insertion point for inode under iroot.
	 *
	 * XXX Linux: found with shared locks, then locked alone and searched
	 * again from there, since another insert may have split it between
	 * the two.  Upstream takes every block from the root down alone, and
	 * the sync's helpers waited for each other at the root.  A block
	 * deleted between the two has no parent to go back to: the second
	 * try is upstream's.
	 */
	how = HAMMER2_RESOLVE_SHARED;

	/*
	 * XXX Linux: new inodes have consecutive numbers, so the block the
	 * insert before this one ended at is the insertion point of this one
	 * too, or has it below.  It is still in the index unless deleted, and
	 * then as when its range ends short of the key the way down is taken.
	 */
	parent = NULL;
	if (cursorp && *cursorp) {
		parent = *cursorp;
		*cursorp = NULL;
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		hammer2_chain_unhold(parent);
		if ((parent->flags & HAMMER2_CHAIN_DELETED) == 0 &&
		    ((lhc ^ parent->bref.key) >> parent->bref.keybits) ==
		    0) {
			how = 0;
		} else {
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
			parent = NULL;
		}
	}
again:
	if (parent == NULL)
		parent = hammer2_inode_chain(ip->pmp->iroot, clindex,
		    HAMMER2_RESOLVE_ALWAYS | how);
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		chain = NULL;
		goto fail;
	}

	chain = hammer2_chain_lookup(&parent, &key_next, lhc, lhc, &error,
	    how ? HAMMER2_LOOKUP_SHARED : 0);
	if (how && chain == NULL && error == 0) {
		hammer2_chain_unlock(parent);
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
		if (parent->flags & HAMMER2_CHAIN_DELETED) {
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
			parent = NULL;
			how = 0;
			goto again;
		}
		chain = hammer2_chain_lookup(&parent, &key_next, lhc, lhc,
		    &error, 0);
	}
	if (chain) {
		/* XXX not an error where an earlier try inserted this one */
		error = chain == ip->cluster.array[clindex].chain ?
		    0 : HAMMER2_ERROR_EEXIST;
		goto fail;
	}
	if (error) {	/* XXX the lookup stopped short of the insertion point */
		hammer2_dev_unread(ip->pmp->iroot->cluster.array[clindex].chain,
		    error);	/* Linux */
		goto fail;
	}

	/*
	 * (chain) is the detached inode that is being inserted.
	 *
	 * XXX Linux: linked by its blockref alone.  Its data is read by the
	 * store of the meta-data after this, which a new inode always owes
	 * and which answers for a block that cannot be read.
	 */
	chain = hammer2_inode_chain(ip, clindex, HAMMER2_RESOLVE_NEVER);
	if (chain == NULL) {
		error = HAMMER2_ERROR_EIO;
		chain = NULL;
		goto fail;
	}

	/*
	 * This create call will insert the non-NULL chain into parent.
	 * Most of the auxillary fields are ignored since the chain already
	 * exists.
	 *
	 * XXX Linux: where every number that shares an index block with this
	 * one is handed out, the rest are on their way behind it.
	 */
	error = hammer2_chain_create(&parent, &chain, NULL, ip->pmp,
	    HAMMER2_METH_DEFAULT, lhc, 0, HAMMER2_BREF_TYPE_INODE,
	    HAMMER2_INODE_BYTES, mtid, 0, READ_ONCE(ip->pmp->inode_tid) >
	    (lhc | (HAMMER2_IND_COUNT_NOM - 1)) ? HAMMER2_INSERT_RUN : 0);
	/* XXX Linux: referenced, and its data held, for the next insert */
	if (error == 0 && cursorp &&
	    parent->bref.type == HAMMER2_BREF_TYPE_INDIRECT) {
		hammer2_chain_ref_hold(parent);
		*cursorp = parent;
	}
fail:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	*chainp = chain;
	return (error);
}

void
hammer2_xop_inode_create_ins(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_create_t *xop = &arg->xop_create;
	hammer2_chain_t *chain;
	int error;

	error = hammer2_inode_insert_chain(xop->head.ip1, clindex,
	    xop->head.mtid, NULL, &chain);
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Inode delete helper (backend, threaded).
 *
 * XXX Linux: the XOP's body, which hammer2_inode_chain_des() also calls with
 * no XOP.  (heldp), where not NULL, is the index block the call before this
 * one took its inode from, with a reference and its data held.
 */
int
hammer2_inode_destroy_chain(hammer2_inode_t *ip, int clindex,
    hammer2_tid_t mtid, hammer2_chain_t **heldp)
{
	hammer2_chain_t *parent, *chain, *old = NULL;
	int error;

	/* We need the precise parent chain to issue the deletion. */
	/* XXX Linux: not its data, which only the parent's entry goes by */
	chain = hammer2_inode_chain(ip, clindex, HAMMER2_RESOLVE_NEVER);
	if (chain == NULL) {
		parent = NULL;
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	/*
	 * XXX Linux: a delete one element refused is asked of every element
	 * again (hammer2_inode_chain_des()), and the one whose own went
	 * through has no parent left to find.
	 */
	if (chain->flags & HAMMER2_CHAIN_DELETED) {
		parent = NULL;
		error = 0;
		goto done;
	}

	if (ip->flags & HAMMER2_INODE_CREATING) {
		/*
		 * Inode's chains are not linked into the media topology
		 * because it is a new inode (which is now being destroyed).
		 */
		parent = NULL;
	} else {
		/* Inode's chains are linked into the media topology. */
		parent = hammer2_chain_getparent(chain, HAMMER2_RESOLVE_ALWAYS);
		if (parent == NULL) {
			error = HAMMER2_ERROR_EIO;
			goto done;
		}
	}
	KKASSERT(chain->parent == parent);

	/* We have the correct parent, we can issue the deletion. */
	error = hammer2_chain_delete(parent, chain, mtid, 0); /* XXX */
	if (heldp && parent && parent != *heldp &&
	    parent->bref.type == HAMMER2_BREF_TYPE_INDIRECT) {
		old = *heldp;
		hammer2_chain_ref_hold(parent);
		*heldp = parent;
	}
done:
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (chain) {
		hammer2_dev_unread(chain, error);	/* Linux */
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (old)	/* with no other block locked */
		hammer2_chain_drop_unhold(old);
	return (error);
}

void
hammer2_xop_inode_destroy(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_destroy_t *xop = &arg->xop_destroy;

	hammer2_xop_feed(&xop->head, NULL, clindex,
	    hammer2_inode_destroy_chain(xop->head.ip1, clindex,
	    xop->head.mtid, NULL));
}

void
hammer2_xop_inode_unlinkall(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_unlinkall_t *xop = &arg->xop_unlinkall;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_next;
	int error;

	/* We need the precise parent chain to issue the deletion. */
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	chain = NULL;
	if (parent == NULL) {
		error = 0;
		goto done;
	}
	chain = hammer2_chain_lookup(&parent, &key_next, xop->key_beg,
	    xop->key_end, &error, HAMMER2_LOOKUP_ALWAYS);
	while (chain) {
		hammer2_chain_delete(parent, chain, xop->head.mtid,
		    HAMMER2_DELETE_PERMANENT);
		hammer2_xop_feed(&xop->head, chain, clindex, chain->error);
		/* Depend on function to unlock the shared lock. */
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    xop->key_end, &error, HAMMER2_LOOKUP_ALWAYS);
	}
done:
	if (error == 0)
		error = HAMMER2_ERROR_ENOENT;
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

void
hammer2_xop_inode_connect(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_connect_t *xop = &arg->xop_connect;
	hammer2_pfs_t *pmp;
	hammer2_chain_t *parent, *chain;
	hammer2_inode_data_t *wipdata;
	hammer2_key_t key_dummy;
	int error;

	/*
	 * Get directory, then issue a lookup to prime the parent chain
	 * for the create.  The lookup is expected to fail.
	 */
	pmp = xop->head.ip1->pmp;
	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	if (parent == NULL) {
		chain = NULL;
		error = HAMMER2_ERROR_EIO;
		goto fail;
	}

	chain = hammer2_chain_lookup(&parent, &key_dummy, xop->lhc, xop->lhc,
	    &error, 0);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
		error = HAMMER2_ERROR_EEXIST;
		goto fail;
	}
	if (error)
		goto fail;

	/*
	 * Adjust the filename in the inode, set the name key.
	 *
	 * NOTE: Frontend must also adjust ip2->meta on success, we can't
	 *	 do it here.
	 */
	chain = hammer2_inode_chain(xop->head.ip2, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	error = hammer2_chain_modify(chain, xop->head.mtid, 0, 0);
	if (error)
		goto fail;

	wipdata = &chain->data->ipdata;

	hammer2_inode_modify(xop->head.ip2);
	if (xop->head.name1) {
		bzero(wipdata->filename, sizeof(wipdata->filename));
		bcopy(xop->head.name1, wipdata->filename, xop->head.name1_len);
		wipdata->meta.name_len = xop->head.name1_len;
	}
	wipdata->meta.name_key = xop->lhc;

	/* Reconnect the chain to the new parent directory. */
	error = hammer2_chain_create(&parent, &chain, NULL, pmp,
	    HAMMER2_METH_DEFAULT, xop->lhc, 0, HAMMER2_BREF_TYPE_INODE,
	    HAMMER2_INODE_BYTES, xop->head.mtid, 0, 0);
fail:
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Synchronize the in-memory inode with the chain.  This does not flush
 * the chain to disk.  Instead, it makes front-end inode changes visible
 * in the chain topology, thus visible to the backend.  This is done in an
 * ad-hoc manner outside of the filesystem vfs_sync, and in a controlled
 * manner inside the vfs_sync.
 */
void
hammer2_xop_inode_chain_sync(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_fsync_t *xop = &arg->xop_fsync;
	hammer2_chain_t *parent, *chain = NULL;
	hammer2_key_t lbase, key_next;
	int error = 0;

	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS);
	if (parent == NULL) {
		error = HAMMER2_ERROR_EIO;
		goto done;
	}
	if (parent->error) {
		error = parent->error;
		goto done;
	}

	if ((xop->ipflags & HAMMER2_INODE_RESIZED) == 0) {
		/* osize must be ignored */
	} else if (xop->meta.size < xop->osize) {
		/*
		 * We must delete any chains beyond the EOF.  The chain
		 * straddling the EOF will be pending in the bioq.
		 */
		lbase = (xop->meta.size + HAMMER2_PBUFMASK64) &
		    ~HAMMER2_PBUFMASK64;
		chain = hammer2_chain_lookup(&parent, &key_next, lbase,
		    HAMMER2_KEY_MAX, &error,
		    HAMMER2_LOOKUP_NODATA | HAMMER2_LOOKUP_NODIRECT);
		while (chain) {
			/* Degenerate embedded case, nothing to loop on. */
			switch (chain->bref.type) {
			case HAMMER2_BREF_TYPE_DIRENT:
			case HAMMER2_BREF_TYPE_INODE:
				KKASSERT(0);
				break;
			case HAMMER2_BREF_TYPE_DATA:
				error = hammer2_chain_delete(parent, chain,
				    xop->head.mtid, HAMMER2_DELETE_PERMANENT);
				break;
			}
			/*
			 * XXX Upstream drops the status, writes the new size
			 * and leaves the block, which a later extend reads
			 * back.  The size waits for the blocks to go.
			 */
			if (error)
				goto done;
			chain = hammer2_chain_next(&parent, chain, &key_next,
			    HAMMER2_KEY_MAX, &error,
			    HAMMER2_LOOKUP_NODATA | HAMMER2_LOOKUP_NODIRECT);
		}

		/* Reset to point at inode for following code, if necessary. */
		if (parent->bref.type != HAMMER2_BREF_TYPE_INODE) {
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
			parent = hammer2_inode_chain(xop->head.ip1, clindex,
			    HAMMER2_RESOLVE_ALWAYS);
			/* XXX Linux: gone, or its block unread since */
			if (parent == NULL || parent->error) {
				error = HAMMER2_ERROR_EIO;
				goto done;
			}
			hprintf("truncate reset on '%s'\n",
			    parent->data->ipdata.filename);
		}
	}

	/*
	 * Sync the inode meta-data, potentially clear the blockset area
	 * of direct data so it can be used for blockrefs.
	 */
	if (error == 0) {
		error = hammer2_chain_modify(parent, xop->head.mtid, 0, 0);
		if (error == 0) {
			hammer2_inode_meta_t *wmeta = &parent->data->ipdata.meta;
			hammer2_inode_meta_t ometa = *wmeta;

			*wmeta = xop->meta;
			/*
			 * XXX Linux: a PFS root's cluster elements differ in
			 * type, sub-type and fsid, and xop->meta is the focus
			 * element's, so the carried assignment wrote the
			 * master's identity over every other element's root.
			 * Measured on the kept slave images of 2026-10-15,
			 * 10-16 and 10-18: a root created SLAVE reads MASTER
			 * with the master's pfs_fsid once the cluster's root
			 * inode has been dirtied and synced, and the slave's
			 * next mount then counts two masters and finds no
			 * quorum.  The element keeps its own identity; the rest
			 * of the meta is the cluster's.  All four origin trees
			 * carry the assignment unguarded.
			 */
			if (ometa.op_flags & HAMMER2_OPFLAG_PFSROOT) {
				wmeta->pfs_type = ometa.pfs_type;
				wmeta->pfs_subtype = ometa.pfs_subtype;
				wmeta->pfs_clid = ometa.pfs_clid;
				wmeta->pfs_fsid = ometa.pfs_fsid;
				/* hammer2_sync_root_btime()'s mark */
				wmeta->btime = ometa.btime;
			}
			/*
			 * XXX Linux: the element's own flag decides, where
			 * upstream asks the caller's and clears the table.
			 * An element out of its inode stays out whatever the
			 * caller holds, its table being in use: the caller's
			 * flag goes back when another element had no room.
			 * A shrink inside the inode keeps the bytes below
			 * the new end, which writeback may have put there
			 * since the page was cut.  And an element that
			 * leaves takes its bytes with it or stays in its inode
			 * (hammer2_strategy_leave_inode()): the bytes below
			 * the new size, a truncation having cut the rest, and
			 * the size with them where it stays.
			 */
			if ((ometa.op_flags & HAMMER2_OPFLAG_DIRECTDATA) == 0) {
				wmeta->op_flags &= ~HAMMER2_OPFLAG_DIRECTDATA;
			} else if (xop->meta.op_flags &
			    HAMMER2_OPFLAG_DIRECTDATA) {
				if (xop->clear_directdata)
					bzero(parent->data->ipdata.u.data +
					    xop->meta.size,
					    HAMMER2_EMBEDDED_BYTES -
					    xop->meta.size);
			} else {
				error = hammer2_strategy_leave_inode(
				    xop->head.ip1, &parent,
				    min(ometa.size, xop->meta.size),
				    xop->head.mtid);
				if (error) {
					wmeta = &parent->data->ipdata.meta;
					*wmeta = ometa;
					if (wmeta->size > xop->meta.size)
						wmeta->size = xop->meta.size;
				}
			}
		}
	}
	if (error == 0 && xop->hold) {		/* XXX Linux */
		xop->held = parent;
		parent = NULL;
	}
done:
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_dev_unread(parent, error);	/* Linux */
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	xop->sync_error = error;	/* XXX Linux */
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
}

/*
 * Linux: hammer2_xop_inode_chain_sync() and then hammer2_xop_inode_flush(),
 * whose arguments are the XOP head's, on the one element of a PFS.  The chain
 * stays locked between the two, so that it and its block are got once.  The
 * index block above it is held for the inodes to come, which mostly are in the
 * same one: each got its data, changed one entry and put it back, dirty.
 */
void
hammer2_xop_inode_sync_flush(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_fsync_t *xop = &arg->xop_fsync;
	hammer2_chain_t *parent = NULL;

	xop->hold = 1;
	hammer2_xop_inode_chain_sync(arg, scratch, clindex);
	if (xop->held && xop->heldp) {
		parent = xop->held->parent;
		if (parent == *xop->heldp || (parent &&
		    parent->bref.type != HAMMER2_BREF_TYPE_INDIRECT))
			parent = NULL;
		if (parent)
			hammer2_chain_ref(parent);
	}
	if (xop->held)
		hammer2_xop_inode_flush_chain(arg, xop->held, clindex);
	else
		hammer2_xop_inode_flush(arg, scratch, clindex);
	if (parent) {
		if (*xop->heldp)	/* with no other block locked */
			hammer2_chain_drop_unhold(*xop->heldp);
		hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS |
		    HAMMER2_RESOLVE_SHARED);
		hammer2_chain_ref_hold(parent);
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		*xop->heldp = parent;
	}
}

/*
 * Backend for hammer2_bmap().
 */
void
hammer2_xop_bmap(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_bmap_t *xop = &arg->xop_bmap;
	hammer2_inode_t *ip = xop->head.ip1;
	hammer2_chain_t *chain, *parent;
	hammer2_key_t lbase, key_dummy;
	int error = 0;

	chain = NULL;
	parent = hammer2_inode_chain(ip, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL) {
		hprintf("NULL parent\n");
		error = HAMMER2_ERROR_EIO;
		goto done;
	}

	xop->offset = HAMMER2_OFF_MASK;
	lbase = (hammer2_key_t)xop->lbn * hammer2_get_logical();
	chain = hammer2_chain_lookup(&parent, &key_dummy, lbase, lbase,
	    &error, HAMMER2_LOOKUP_SHARED);
	if (error == 0) {
		if (chain) {
			error = chain->error;
			if (error == 0)
				xop->offset = chain->bref.data_off;
		} else {
			error = HAMMER2_ERROR_ENOENT;
		}
	}
done:
	hammer2_xop_feed(&xop->head, chain, clindex, error);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
}

/*
 * Linux: one parent's part of hammer2_xop_seek()'s walk.  The scan starts
 * at the cursor, r->key, rather than at the parent's first blockref,
 * so a walk from deep in a file loads no indirect block it would only
 * skip: hammer2_chain_scan() resumes after the blockref it is handed, and
 * a key one below the cursor with no keybits resumes at the cursor itself.
 * A blockref ending at or before the cursor is skipped all the same.
 *
 * hammer2_chain_scan() hands back an on-media DATA blockref with no chain
 * and an INDIRECT one locked, and merges the parent's live children, so a
 * block written back and not yet flushed is seen and a deleted one is
 * not.  The walk recurses into an INDIRECT holding the parent locked
 * shared, which keeps the parent's data, and so its blockref array,
 * resident.  A live DATA chain is read for its blockref and released by
 * the next scan call.
 *
 * The scan is asked for no data, so the INDIRECT comes back with its
 * block unread.  A hole seek with one voting element steps over one whose
 * blockref says every slot holds a block (hammer2_seek_leaf_full()), and
 * a dense file is then crossed in the blocks above its leaves' own.  Any
 * other is read before the walk recurses into it.
 *
 * The media bounds nothing here: an indirect block whose array names
 * itself passes its check and recurses for good.  So the walk refuses a
 * blockref with HAMMER2_ERROR_BADBREF, which is EIO, past
 * HAMMER2_SEEK_DEPTH_MAX levels, or with keybits too large to shift.
 * Sixteen is bulkfree's bound for its own recursion over the same tree
 * (hammer2_bulkfree.c): this function's frame is 208 bytes on the kernel
 * of record, so about 3 KiB of stack, and 392 under KASAN, whose stacks
 * are twice the size.  A child at its parent's keybits is not refused:
 * the carried hammer2_chain_create_indirect() could build one before
 * 1.0.21 bounded its ncount, and media holding one must still read.
 *
 * Returns 0 to go on with the caller's parent, -1 when the answer is
 * found, which no HAMMER2_ERROR_* bit can be, or a HAMMER2_ERROR_* code.
 */
#define HAMMER2_SEEK_DEPTH_MAX	16

#if defined(HAMMER2_LOCKDEBUG)
/* Linux: lowers the bound so a test can reach it on a well-formed file. */
static unsigned int hammer2_seek_depth_max = HAMMER2_SEEK_DEPTH_MAX;
module_param_named(seek_depth_max, hammer2_seek_depth_max, uint, 0644);
#define HAMMER2_SEEK_DEPTH	READ_ONCE(hammer2_seek_depth_max)
/*
 * Linux: fails the walk of one element, by clindex, so a test can read
 * the call's error when one voting element fails and another answers.
 */
static int hammer2_seek_fail_elm = -1;
module_param_named(seek_fail_elm, hammer2_seek_fail_elm, int, 0644);
/*
 * Linux: skips a data chain carrying a flag a flush clears; a clean data
 * chain leaves its parent's tree at its last drop, so outside a concurrent
 * holder that is every resident data chain the walk meets.  The walk then
 * answers from the blockref arrays the last flush left, less any block
 * deleted since: test/hammer2-seek.c's written-back control.
 */
static int hammer2_seek_media_only;
module_param_named(seek_media_only, hammer2_seek_media_only, int, 0644);
#define HAMMER2_SEEK_MEDIA_ONLY	READ_ONCE(hammer2_seek_media_only)
/*
 * Linux: how a hole seek treats an indirect block whose leaf_count says
 * full.  1 steps over it where hammer2_seek_leaf_full() allows; 0 never
 * does, so a test can ask one file both ways; 2 takes the count's word
 * for a block that is dirty or has a child in memory, the control for
 * that function's last two tests.  seek_leaf_skipped counts the blocks
 * stepped over.
 */
static unsigned int hammer2_seek_leaf = 1;
module_param_named(seek_leaf, hammer2_seek_leaf, uint, 0644);
static unsigned int hammer2_seek_leaf_skipped;
module_param_named(seek_leaf_skipped, hammer2_seek_leaf_skipped, uint, 0444);
#define HAMMER2_SEEK_LEAF	READ_ONCE(hammer2_seek_leaf)
#define HAMMER2_SEEK_LEAF_COUNT()					\
	WRITE_ONCE(hammer2_seek_leaf_skipped, hammer2_seek_leaf_skipped + 1)
#else
#define HAMMER2_SEEK_DEPTH	HAMMER2_SEEK_DEPTH_MAX
#define HAMMER2_SEEK_MEDIA_ONLY	0
#define HAMMER2_SEEK_LEAF	1
#define HAMMER2_SEEK_LEAF_COUNT()	((void)0)
#endif

/*
 * Linux: whether an indirect block holds a data block in every 64 KiB
 * slot of its range, read from its blockref without reading the block.
 * leaf_count is the number of leaves beneath a blockref, kept by
 * hammer2_base_insert() and hammer2_base_delete() and read by nothing
 * else.  It saturates at HAMMER2_BLOCKREF_LEAF_MAX and never comes back
 * down from there, so a range of 4 GiB or more is never judged by it.
 *
 * The count is the media's, and two things move it late.  A block
 * created is counted when the flush inserts its blockref, so until then
 * the count is low, which only costs a descent.  A block deleted leaves
 * its own parent's count at once and no ancestor's until the flush puts
 * the parent's blockref back, and the flush clears an ancestor's flags
 * before it descends and lets its lock go while a child is flushed.  So
 * the count is believed only on a chain that is clean and has no child
 * in memory: a chain that is dirty or being flushed is in memory and
 * keeps every chain above it there.  The caller holds this chain shared,
 * and a change beneath it starts by locking it.
 */
static int
hammer2_seek_leaf_full(hammer2_chain_t *chain, const hammer2_blockref_t *bref)
{
	unsigned int n, mode = HAMMER2_SEEK_LEAF;

	if (mode == 0 || (hammer2_vol_opts(chain->hmp) &
	    HAMMER2_VOL_OPT_SMALLBLOCKS) ||	/* leaves of less than a block */
	    bref->keybits < HAMMER2_PBUFRADIX ||
	    bref->keybits > 31 ||
	    (bref->key & (((hammer2_key_t)1 << bref->keybits) - 1)) ||
	    bref->leaf_count != 1U << (bref->keybits - HAMMER2_PBUFRADIX))
		return (0);
	if (mode == 2)
		return (1);
	if (chain->flags & HAMMER2_CHAIN_FLUSH_MASK)
		return (0);
	hammer2_spin_sh(&chain->core.spin);
	n = chain->core.chain_count;
	hammer2_spin_unsh(&chain->core.spin);
	return (n == 0);
}

static int
hammer2_xop_seek_walk(struct hammer2_seek_req *r, hammer2_chain_t *parent,
    unsigned int depth)
{
	hammer2_blockref_t bref;
	hammer2_chain_t *chain = NULL;
	hammer2_key_t end;
	int first, error;

	cond_resched();
	if (fatal_signal_pending(current))
		return (HAMMER2_ERROR_ABORTED);
	first = (r->key == 0);
	bref.key = r->key - 1;
	bref.keybits = 0;
	for (;;) {
		error = hammer2_chain_scan(parent, &chain, &bref, &first,
		    HAMMER2_LOOKUP_SHARED | HAMMER2_LOOKUP_NODATA);
		if (error) {
			if (error == HAMMER2_ERROR_EOF)
				error = 0;
			break;
		}
		if (bref.keybits > 63) {
			error = HAMMER2_ERROR_BADBREF;
			break;
		}
		/* past the range, or a hole at the cursor */
		if (bref.key > r->key_end ||
		    (r->mode == HAMMER2_SEEK_MODE_HOLE && bref.key > r->key)) {
			error = -1;
			break;
		}
		end = bref.key + ((hammer2_key_t)1 << bref.keybits);
		if (end != 0 && end <= r->key)
			continue;		/* wholly below the cursor */
		if (bref.type == HAMMER2_BREF_TYPE_INDIRECT) {
			if (depth >= HAMMER2_SEEK_DEPTH) {
				error = HAMMER2_ERROR_BADBREF;
				break;
			}
			/* one voter: several compare blocks this would skip */
			if (r->mode == HAMMER2_SEEK_MODE_HOLE && r->v == NULL &&
			    hammer2_seek_leaf_full(chain, &bref)) {
				HAMMER2_SEEK_LEAF_COUNT();
				r->key = end;
				if (end == 0 || end > r->key_end) {
					error = -1;
					break;
				}
				continue;
			}
			/*
			 * The scan locked the chain without reading its
			 * block.  A second lock reads it as the scan's own
			 * would have, and the scan's keeps it resident.
			 */
			hammer2_chain_lock(chain, HAMMER2_RESOLVE_MAYBE |
			    HAMMER2_RESOLVE_SHARED | HAMMER2_RESOLVE_LOCKAGAIN);
			hammer2_chain_unlock(chain);
			error = hammer2_xop_seek_walk(r, chain, depth + 1);
			if (error == -1 && r->leaf == NULL) {
				hammer2_chain_ref(chain);
				r->leaf = chain;
			}
			if (error)
				break;
			continue;
		}
		if (bref.type != HAMMER2_BREF_TYPE_DATA)
			continue;
		if (HAMMER2_SEEK_MEDIA_ONLY && chain &&
		    (chain->flags & HAMMER2_CHAIN_FLUSH_MASK))
			continue;	/* Linux: the control above */
		/* v, for MAP and for several voters: the deciding blocks */
		if (r->v && r->n == r->max) {
			if (r->mode == HAMMER2_SEEK_MODE_HOLE)
				r->full = 1;
			error = -1;
			break;
		}
		if (r->v) {
			r->v[r->n].key = bref.key;
			r->v[r->n].keybits = bref.keybits;
			r->v[r->n].tid = bref.modify_tid;
			r->v[r->n].methods = bref.methods;
			r->v[r->n].poff = bref.data_off;
			++r->n;
		}
		switch (r->mode) {
		case HAMMER2_SEEK_MODE_DATA:
			if (bref.key > r->key)
				r->key = bref.key;
			r->found = 1;
			error = -1;
			break;
		case HAMMER2_SEEK_MODE_HOLE:
		case HAMMER2_SEEK_MODE_MAP:
			r->key = end;
			error = (end == 0 || end > r->key_end) ? -1 : 0;
			break;
		}
		if (error)
			break;
	}
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	return (error);
}

/*
 * Linux: the backend for SEEK_DATA, SEEK_HOLE and FIEMAP on a cluster of
 * local elements, a walk of the inode's blockref tree from key_beg that
 * stops at the answer and makes no chain for a block on the media.  A
 * remote element has no blockref array here, so the frontend takes
 * hammer2_xop_scanall() for a PFS with one.  Only a voting element walks,
 * a MASTER or the SUPROOT, the elements hammer2_cluster_check() counts; a
 * slave feeds its end at once, since it never decides a key.
 *
 * The answer is left in the element's struct hammer2_seek_req: xop->r
 * when one element votes, as hammer2_xop_bmap() leaves its offset, and
 * xop->rs[clindex] when several do, with the deciding blocks in its v for
 * the frontend to compare (hammer2_seek_tree()).  An inode whose data is
 * embedded answers as data throughout.  It feeds no chain, so the collect
 * returns ENOENT on success and the walk's error otherwise.
 */
void
hammer2_xop_seek(hammer2_xop_t *arg, void *scratch, int clindex)
{
	hammer2_xop_seek_t *xop = &arg->xop_seek;
	int error = 0;

	switch (xop->head.ip1->pmp->pfs_types[clindex]) {
	case HAMMER2_PFSTYPE_MASTER:
	case HAMMER2_PFSTYPE_SUPROOT:
		error = hammer2_seek_element(xop->head.ip1, clindex,
		    xop->rs ? &xop->rs[clindex] : &xop->r);
		break;
	default:
		break;
	}
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
}

/*
 * Linux: one element's walk, for the operation above and, where the cluster
 * is one local element, for the seek itself.  The caller holds the inode
 * lock.  The walk holds the inode chain shared throughout, so this file's
 * writeback, which modifies it, waits for the walk.
 */
int
hammer2_seek_element(hammer2_inode_t *ip, int clindex,
    struct hammer2_seek_req *r)
{
	hammer2_chain_t *parent;
	int error;

	r->key = r->key_beg;
	r->found = 0;
	r->n = 0;
	r->full = 0;
	r->walked = 1;
	r->leaf = NULL;
	parent = hammer2_xop_name_parent(ip, clindex, HAMMER2_RESOLVE_SHARED,
	    r->key, r->key);
again:
	if (parent == NULL)
		return (HAMMER2_ERROR_EIO);
	error = parent->error;
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_debug_hold(xchg(&hammer2_iblock_hold_ms, 0), "inode block");
	if (error == 0 && clindex == READ_ONCE(hammer2_seek_fail_elm))
		error = HAMMER2_ERROR_BADBREF;
#endif
	if (error == 0 && parent->bref.type == HAMMER2_BREF_TYPE_INDIRECT) {
		error = hammer2_xop_seek_walk(r, parent, 1);
		if (error == 0) {	/* past its end, from the inode */
			hammer2_chain_unlock(parent);
			hammer2_chain_drop(parent);
			parent = hammer2_inode_chain(ip, clindex,
			    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
			goto again;
		}
		if (error == -1)
			error = 0;
	} else if (error == 0 && (parent->data->ipdata.meta.op_flags &
	    HAMMER2_OPFLAG_DIRECTDATA)) {
		if (r->mode == HAMMER2_SEEK_MODE_DATA)
			r->found = 1;
		else if (r->mode == HAMMER2_SEEK_MODE_HOLE)
			r->key = r->key_end + 1;
	} else if (error == 0) {
		error = hammer2_xop_seek_walk(r, parent, 0);
		if (error == -1)
			error = 0;
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
	if (r->leaf) {		/* the next one begins here, as a name does */
		hammer2_spin_ex(&ip->cluster_spin);
		swap(ip->name_parent, r->leaf);
		hammer2_spin_unex(&ip->cluster_spin);
		if (r->leaf)
			hammer2_chain_drop(r->leaf);
	}

	return (error);
}
