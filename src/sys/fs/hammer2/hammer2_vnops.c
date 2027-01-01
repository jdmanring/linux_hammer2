// SPDX-License-Identifier: BSD-3-Clause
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
 * The vnode operations, which on Linux are three tables rather than one
 * vop vector: inode_operations, file_operations and
 * address_space_operations.
 *
 * WHAT IS HERE AND WHY IT IS FIRST.  Until this file the root inode
 * carried no operations at all: hammer2_igetv() set i_mode and nothing
 * else, so d_make_root() produced a directory the VFS could not look up
 * in, could not read and could not stat correctly.  The read path was
 * planned ahead of this and could not have run: ->read_folio is reached
 * through a regular file's inode, a regular file's inode is reached
 * through ->lookup on its parent, and there was no ->lookup.
 *
 * ->lookup is upstream's hammer2_lookup() with the parts Linux does
 * itself removed, which is most of its length.  The dcache resolves "."
 * and "..", so the ISDOTDOT and single-dot branches are not carried, and
 * the nameiop cases are not carried either: FreeBSD's lookup is told
 * which operation the name is being resolved for and pre-checks write
 * access to the directory, where Linux calls ->lookup with no such
 * intent and checks permission in the operation itself.  What remains is
 * the nresolve XOP, which is the part that reads the media, and it is
 * carried unchanged in shape.
 *
 * ->iterate_shared is upstream's hammer2_readdir() with the cookie array
 * and the artificial entries dropped, for the reasons written above it.
 *
 * A regular file reads through ->read_iter and ->read_folio, and a
 * symlink reads its target through the same ->read_folio, the way
 * hammer2_vop_readlink() reads it with hammer2_read_file().
 */

#include "hammer2.h"
#include "hammer2_xxhash.h"	/* Linux: HAMMER2_XXH_LANES */

#include <linux/pagemap.h>	/* Linux: write_begin_get_folio, folio_* */
#include <linux/pipe_fs_i.h>	/* Linux: pipe_buf_usage */
#include <linux/part_stat.h>	/* Linux: what a disk has written */
#include <linux/writeback.h>	/* Linux: writeback_iter */
#include <linux/falloc.h>	/* Linux: FALLOC_FL_MODE_MASK, fallocate(2) */
#include <linux/folio_batch.h>	/* Linux: the siblings of a split block */
#include <linux/fiemap.h>	/* Linux: fiemap_prep, fiemap_fill_next_extent */
#include <linux/filelock.h>	/* Linux: generic_setlease */
#include <linux/namei.h>	/* Linux: LOOKUP_RCU */
#include <linux/dirent.h>	/* Linux: linux_dirent64, the readdir budget */

/*
 * Linux: the smallest entry getdents64(2) writes, the header up to the
 * name plus a one-byte name and its NUL, rounded as the kernel rounds it,
 * so a buffer of n bytes holds at most n / HAMMER2_DIRENT64_MIN entries;
 * HAMMER2_READDIR_NMAX (hammer2.h) bounds what is fed past the buffer's
 * end.  See hammer2_vop_readdir().
 */
#define HAMMER2_DIRENT64_MIN \
	ALIGN(offsetof(struct linux_dirent64, d_name) + 2, sizeof(u64))

static int hammer2_vop_setattr(const struct mnt_idmap *, struct dentry *,
    struct iattr *);
static int hammer2_zero_tail(struct inode *, loff_t);	/* Linux */
static void hammer2_block_dirty(struct inode *, pgoff_t, pgoff_t, bool);	/* Linux */
static int hammer2_resize_prepare(struct inode *, loff_t);	/* Linux */
static int hammer2_remove_locked(struct inode *, struct dentry *,
    struct inode *, int);	/* Linux */
static int hammer2_vop_fsync(struct file *, loff_t, loff_t, int);
static int hammer2_fsync_file(struct file *, loff_t, loff_t,
    uint64_t *);	/* Linux */

/*
 * Linux: the inode a name in this directory has, referenced and locked, and
 * the PFS's cache generation from before it was read.  Returns a positive
 * errno, ENOENT for no such name.
 */
static int
hammer2_nresolve(hammer2_inode_t *dip, const struct qstr *name,
    hammer2_inode_t **ipp, unsigned int *genp)
{
	hammer2_xop_nresolve_t *xop;
	hammer2_inode_t *tip = NULL;
	bool guarded = false;
	int error;

	*ipp = NULL;
	hammer2_inode_lock(dip, HAMMER2_RESOLVE_SHARED);
again:
	xop = hammer2_xop_alloc(dip, 0);
	/*
	 * The cast is the sign difference and nothing else: the qstr's name is
	 * const unsigned char *, and the XOP takes the const char * that
	 * the carried core uses throughout.  clang reports it under
	 * -Wpointer-sign and gcc does not, which is why the syntax gate
	 * runs both.
	 */
	hammer2_xop_setname(&xop->head, (const char *)name->name, name->len);
	hammer2_xop_start(&xop->head, &hammer2_nresolve_desc);

	error = hammer2_xop_collect(&xop->head, 0);
	/*
	 * Linux: the target changed beside the call, once more under its
	 * order; the fed chain is the target's inode, keyed by its number,
	 * and collect_key is one past it (hammer2.h).
	 */
	if (error == HAMMER2_ERROR_EDEADLK && !guarded) {
		hammer2_key_t inum = xop->head.collect_key - 1;

		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		tip = hammer2_xop_rerun_begin(dip->pmp, inum);
		guarded = true;
		goto again;
	}
	hammer2_xop_rerun_end(tip);	/* Linux: before the target is locked */
	error = hammer2_error_to_errno(error);
	if (error == 0)
		*ipp = hammer2_inode_get(dip->pmp, &xop->head, -1, -1);
	hammer2_inode_unlock(dip);
	*genp = xop->head.cache_gen;
	/*
	 * The retire is last, as it is upstream: hammer2_inode_get() reads
	 * the cluster this XOP owns.
	 */
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);

	return (error);
}

/*
 * Linux: a write through a descriptor, which no mount count stops.  One open
 * across an emergency remount to read-only is refused until a remount back is
 * done, the reread of a promotion with it (hammer2_lease_refresh()).
 */
static inline bool
hammer2_rdonly(const struct inode *inode)
{
	return (VTOI(inode)->pmp->rdonly || sb_rdonly(inode->i_sb));
}

/*
 * Linux: a cached name, on a PFS whose cluster another host writes
 * (hammer2_pfs_peer_dentries()).  d_time is the PFS's cache generation the name
 * and its inode were last read at, set after both, so an equal one is the
 * whole answer and is the only one given under RCU, where neither inode may
 * be looked into.  See hammer2_inode_revalidate().
 */
static int
hammer2_d_revalidate(struct inode *dir, const struct qstr *name,
    struct dentry *dentry, unsigned int flags)
{
	hammer2_pfs_t *pmp = READ_ONCE(dentry->d_sb->s_fs_info);
	hammer2_inode_t *ip;
	struct inode *inode;
	unsigned int gen;
	int error;

	if (pmp == NULL)	/* a walk under RCU into an unmount */
		return (-ECHILD);
	gen = atomic_read_acquire(&pmp->cache_gen);
	if (gen == 0 || READ_ONCE(dentry->d_time) == gen)
		return (1);
	if (flags & LOOKUP_RCU)
		return (-ECHILD);

	error = hammer2_inode_revalidate(dir, 0);
	if (error)
		return (hammer2_vfs_errno(error));
	error = hammer2_nresolve(VTOI(dir), name, &ip, &gen);
	if (ip)
		hammer2_inode_unlock(ip);
	if (error && error != ENOENT)
		return (hammer2_vfs_errno(error));
	inode = d_inode(dentry);
	if (ip != (inode ? VTOI(inode) : NULL))
		return (0);
	if (inode) {
		error = hammer2_inode_revalidate(inode, 0);
		if (error == ESTALE)
			return (0);
		if (error)
			return (hammer2_vfs_errno(error));
	}
	WRITE_ONCE(dentry->d_time, gen);

	return (1);
}

/*
 * Linux: hammer2_inode_revalidate() for a walk's end and for stat(2).  The
 * mount's root is served from memory when the peer it is read through is
 * gone: umount(8), df(1) and the remount that takes the dead holder's term
 * all reach the mount through it, and it stays this mount's root whatever
 * the peer would have said.
 */
static int
hammer2_attr_revalidate(struct inode *inode)
{
	hammer2_inode_t *ip = VTOI(inode);
	int error;

	/* its own first test, for a stat(2) of what is in memory */
	if ((READ_ONCE(ip->flags) & HAMMER2_INODE_STALE) == 0 &&
	    /* hammer2_inode_revalidate() stores it behind what it read */
	    smp_load_acquire(&ip->cache_gen) ==
	    atomic_read_acquire(&ip->pmp->cache_gen))
		return (0);
	error = hammer2_inode_revalidate(inode, 0);
	if ((error == ENOTCONN || error == ETIMEDOUT) && ip == ip->pmp->iroot)
		error = 0;

	return (error);
}

/* Linux: a name reached with no lookup, a mount's root or a /proc link. */
static int
hammer2_d_weak_revalidate(struct dentry *dentry,
    unsigned int flags __maybe_unused)
{
	int error = 0;

	if (d_inode(dentry))
		error = hammer2_attr_revalidate(d_inode(dentry));

	return (error ? hammer2_vfs_errno(error) : 1);
}

const struct dentry_operations hammer2_dentry_ops = {
	.d_revalidate		= hammer2_d_revalidate,
	.d_weak_revalidate	= hammer2_d_weak_revalidate,
};

/*
 * Resolve one name in a directory.
 *
 * Returns a dentry rather than an errno: d_splice_alias() attaches the
 * inode to the dentry and returns NULL in the ordinary case, and a NULL
 * inode makes the dentry negative, which is how a missing name is
 * reported.  ENOENT from the XOP is therefore not an error here, which
 * is the one place this differs in kind from upstream rather than in
 * detail.
 */
static struct dentry *
hammer2_vop_lookup(struct inode *dir, struct dentry *dentry,
    unsigned int flags __maybe_unused)
{
	hammer2_inode_t *ip;
	struct inode *inode = NULL;
	struct dentry *alias;
	unsigned int gen;
	int error;

	/*
	 * Strictly less, which is the bound upstream asserts at both call
	 * sites in hammer2_inode.c: HAMMER2_INODE_MAXNAME is the size of
	 * the on-media filename array, so a name of exactly that length
	 * does not fit the comparison the core makes.  The VFS rejects
	 * anything past NAME_MAX before ->lookup is reached, which is 255
	 * and smaller again, so this guard is unreachable through a path
	 * walk.  It is still the core's bound and is written as the core
	 * writes it.
	 */
	if (dentry->d_name.len >= HAMMER2_INODE_MAXNAME)
		return (ERR_PTR(-ENAMETOOLONG));	/* Linux: negative */

	error = hammer2_inode_revalidate(dir, 0);	/* Linux */
	if (error)
		return (ERR_PTR(hammer2_vfs_errno(error)));
	error = hammer2_nresolve(VTOI(dir), &dentry->d_name, &ip, &gen);
	if (ip) {
		error = hammer2_igetv(ip, 0, &inode);
		/*
		 * hammer2_inode_unlock() drops the reference as well as
		 * releasing the lock, in this port as in DragonFly.  The
		 * comment above hammer2_inode_get() reads "dispose of both
		 * via hammer2_inode_unlock() + hammer2_inode_drop()", where
		 * both is the lock and the reference and not two
		 * references, so there is no drop to make here.
		 */
		hammer2_inode_unlock(ip);
		if (error == 0) {	/* Linux: one found in memory */
			error = hammer2_inode_revalidate(inode, 0);
			if (error) {
				iput(inode);
				return (ERR_PTR(hammer2_vfs_errno(error)));
			}
		}
	}

	if (error && error != ENOENT)
		return (ERR_PTR(hammer2_vfs_errno(error)));	/* Linux */

	dentry->d_time = gen;	/* Linux: hammer2_d_revalidate() */
	alias = d_splice_alias(inode, dentry);
	if (!IS_ERR_OR_NULL(alias))
		WRITE_ONCE(alias->d_time, gen);
	/* Linux: a first row added since the name was allocated flags it here */
	if (!IS_ERR(alias))
		hammer2_dentry_peer(alias ? alias : dentry);
	return (alias);
}

/*
 * Linux: what a 32-bit program's directory position can hold.  Its off_t has
 * 31 bits and a sign, and glibc ends its readdir(3) with EOVERFLOW at the
 * first entry whose position is larger, so such a caller is given the upper
 * bits of the key, as ext4 gives it; nfsd says by the file's mode which its
 * client can hold.  Names can share those bits ("a.b" and "b.a" always do),
 * so the whole position of the entry a call stopped at is kept in the file's
 * read-ahead state, which nothing uses on a directory and f_pos_lock covers,
 * and the call that comes back with the position it was given goes on there.
 * Any other position is a seek and starts at the first name that has it.
 */
static bool
hammer2_dirpos_is32(const struct file *file)
{
	if (file->f_mode & FMODE_32BITHASH)
		return (true);
	return (!(file->f_mode & FMODE_64BITHASH) &&
	    (BITS_PER_LONG == 32 || in_compat_syscall()));
}

static void
hammer2_dirpos_set(struct file *file, struct dir_context *ctx,
    hammer2_key_t key, bool is32)
{
	ctx->pos = key & HAMMER2_DIRHASH_USERMSK;
	if (is32) {
		file->f_ra.prev_pos = ctx->pos;
		ctx->pos = max(ctx->pos >> 32, 2);	/* 0 and 1 are the dots */
	}
}

static hammer2_key_t
hammer2_dirpos_get(const struct file *file, const struct dir_context *ctx,
    bool is32)
{
	loff_t last = file->f_ra.prev_pos;

	if (!is32)
		return (ctx->pos);
	if (last >= 0 && ctx->pos == max(last >> 32, 2))
		return (last);
	return (ctx->pos <= 2 ? 0 : (hammer2_key_t)ctx->pos << 32);
}

/*
 * Linux: the entries of a directory from (key) on that can be read out of
 * their table (hammer2_chain_dirents()), up to HAMMER2_READDIR_BREFS.  Leaves
 * in *key_nextp the key to go on from, 0 at the end of the directory.  Returns
 * 0 with the key unmoved where the next entry takes the XOP: a name the
 * blockref does not hold, an error on the way, or a cluster of several
 * elements, whose entries are its quorum's to answer, or a replica's source's
 * (hammer2_own_enter()).
 */
static int
hammer2_readdir_brefs(hammer2_inode_t *ip, hammer2_key_t key,
    hammer2_blockref_t *brefs, hammer2_key_t *key_nextp)
{
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_dummy;
	int error, i = 0, n = 0;
	bool own = false;

	*key_nextp = key;
	if (ip->cluster.nchains != 1) {
		/* a replica's own, where that may be read */
		own = READ_ONCE(ip->pmp->lease_replica) &&
		    hammer2_own_enter(ip->pmp);
		if (!own)
			return (0);
		while (i < ip->cluster.nchains &&
		    hammer2_pfs_bdev(ip->pmp, i) == NULL)
			++i;
	}
	parent = hammer2_inode_chain(ip, i,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL)
		goto done;
	if (parent->hmp->rconn == NULL && parent->error == 0 &&
	    (parent->flags & HAMMER2_CHAIN_DELETED) == 0) {
		chain = hammer2_chain_lookup(&parent, &key_dummy, key,
		    HAMMER2_KEY_MAX, &error,
		    HAMMER2_LOOKUP_NODATA | HAMMER2_LOOKUP_SHARED);
		if (chain) {
			if (chain->bref.key > key)
				key = chain->bref.key;
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			n = hammer2_chain_dirents(parent, key, brefs,
			    HAMMER2_READDIR_BREFS, &key);
			if (n)
				*key_nextp = key;
		} else if (error == 0) {
			*key_nextp = 0;
		}
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
done:
	if (own)
		hammer2_own_exit(ip->pmp);

	return (n);
}

/*
 * Read one directory.
 *
 * This is upstream's hammer2_vop_readdir() with the cookie array and the
 * artificial entries dropped.  The cookie array is a DragonFly NFS
 * export interface that Linux does not have: nfsd reads ctx->pos, which
 * this fills with the same values the array would have carried.  The
 * artificial entries are dir_emit_dots(), which resolves "." and ".."
 * from the dentry the same way the dcache resolves them for ->lookup, so
 * the mount-point check upstream makes against pmp->iroot is the VFS's
 * to make and not this module's.
 *
 * WHAT THE COOKIE IS.  A directory is hash-ordered, not sequential, so
 * ctx->pos is a key and not an index.  hammer2_dirhash() sets bit 63 on
 * every key it produces and bit 15 below it, which reserves 0x0000-0x7FFF
 * for the artificial entries and leaves bit 63 free to be stripped, so
 * that what reaches userspace is always a positive 64-bit quantity.  So a
 * position is a key with bit 63 cleared, and resuming means putting it
 * back.  A 32-bit caller has the upper half of it (hammer2_dirpos_set()).
 *
 * WHY ctx->pos TRAILS BY ONE ENTRY.  It is set to the key of the entry
 * about to be emitted, not the one after it, because the key of the next
 * entry is not known until the XOP feeds it.  A dir_emit() that returns
 * false therefore leaves ctx->pos on the entry that did not fit and the
 * next call re-reads it, which is what upstream's saveoff does on the
 * same break.  Exhaustion is the one case that can advance past the last
 * entry, and it sets HAMMER2_DIRHASH_USERMSK, whose lookup finds nothing
 * on a subsequent call.
 */
static int
hammer2_vop_readdir(struct file *file, struct dir_context *ctx)
{
	hammer2_xop_readdir_t *xop;
	hammer2_blockref_t bref;
	hammer2_inode_t *ip = VTOI(file_inode(file));
	hammer2_blockref_t *brefs;
	hammer2_key_t lkey, rkey;
	size_t room, per;
	int dtype, error, i, n, nmax, emitted = 0;
	bool more, is32 = hammer2_dirpos_is32(file);

	if (hammer2_lease_down(ip->pmp))	/* Linux */
		return (-EIO);
	error = hammer2_inode_revalidate(file_inode(file), 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	if (ctx->pos < 2)
		file->f_ra.prev_pos = -1;	/* Linux: a listing begins */
	if (!dir_emit_dots(file, ctx))
		return (0);	/* Linux: not an error, the buffer is full */

	brefs = hmalloc(HAMMER2_READDIR_BREFS * sizeof(*brefs), M_HAMMER2,
	    M_WAITOK);
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);

	/*
	 * Linux: one XOP per chunk of what the caller's buffer holds, rather
	 * than one per directory.  The backend runs in this thread, so
	 * nothing drains its FIFO while it feeds, and a scan to the end
	 * walked every entry past the position on every call; it now feeds
	 * nmax entries and leaves in rkey the key it stopped before,
	 * HAMMER2_KEY_MAX when it reached the end, and the next XOP starts
	 * there.  nmax comes from ctx->count, the space left in the caller's
	 * buffer, which the kernel of record offers as a hint and the actor
	 * draws down as it emits: the first chunk assumes the smallest entry
	 * there is, each later one the mean size of the entries this call
	 * has emitted, and both are capped, since a 32 KiB buffer asks for
	 * 1365 of the smallest entries and holds a third as many real ones,
	 * and every entry fed past the buffer's end is a chain allocated for
	 * nothing.  A caller that passes no hint gets a FIFO's worth,
	 * doubled each time its buffer outlasts a chunk; the hint's third
	 * value, INT_MAX for unlimited, is answered by the cap.  An entry at
	 * or past rkey is one some element has not fed, so it waits for that
	 * next XOP rather than being emitted from the elements that did.
	 * hammer2_xop_readdir() has the cost this replaces.
	 */
	room = ctx->count;	/* 0 when the caller says nothing */
	nmax = room ? clamp_t(size_t, room / HAMMER2_DIRENT64_MIN, 1,
	    HAMMER2_READDIR_NMAX) : HAMMER2_XOPFIFO - 1;
	lkey = hammer2_dirpos_get(file, ctx, is32) | HAMMER2_DIRHASH_VISIBLE;
	do {
		error = 0;
		more = true;
		n = hammer2_readdir_brefs(ip, lkey, brefs, &rkey);
		for (i = 0; i < n && more; i++) {
			hammer2_dirpos_set(file, ctx, brefs[i].key, is32);
			more = dir_emit(ctx, brefs[i].check.buf,
			    brefs[i].embed.dirent.namlen,
			    brefs[i].embed.dirent.inum,
			    hammer2_get_dtype(brefs[i].embed.dirent.type));
			if (more) {
				/* as below */
				hammer2_dirpos_set(file, ctx, brefs[i].key + 1,
				    is32);
				emitted++;
			}
		}
		if (rkey == 0) {	/* the end of the directory */
			if (more)
				error = ENOENT;
			break;
		}
		if (n) {
			lkey = rkey;
			continue;
		}

		xop = hammer2_xop_alloc(ip, 0);
		xop->lkey = lkey;
		xop->rkey = HAMMER2_KEY_MAX;
		xop->nmax = nmax;
		hammer2_xop_start(&xop->head, &hammer2_readdir_desc);
		rkey = xop->rkey;

		for (;;) {
			const hammer2_inode_data_t *ripdata;
			const char *dname;
			uint16_t namlen;
			bool ok = true;

			error = hammer2_xop_collect(&xop->head, 0);
			/*
			 * Linux: a disagreement at or past rkey can be an
			 * element that stopped at its nmax short of the key,
			 * which the check counts as answering without it.  It
			 * is the chunk's end, as an entry there is, and the
			 * next XOP reads it from rkey with every element.
			 */
			if (error == HAMMER2_ERROR_EDEADLK &&
			    rkey != HAMMER2_KEY_MAX &&
			    xop->head.collect_key - 1 >= rkey) {
				error = 0;
				break;
			}
			error = hammer2_error_to_errno(error);
			if (error)
				break;
			hammer2_cluster_bref(&xop->head.cluster, &bref);
			if (rkey != HAMMER2_KEY_MAX && bref.key >= rkey)
				break;
			hammer2_dirpos_set(file, ctx, bref.key, is32);

			if (bref.type == HAMMER2_BREF_TYPE_INODE) {
				ripdata = &hammer2_xop_gdata(&xop->head)->ipdata;
				dtype = hammer2_get_dtype(ripdata->meta.type);
				/*
				 * The cast is the sign difference and nothing
				 * else, as at the setname call in ->lookup:
				 * filename is unsigned char[] on the media and
				 * dir_emit() takes const char *.  clang reports
				 * it under -Wpointer-sign and gcc does not.
				 */
				ok = dir_emit(ctx, (const char *)ripdata->filename,
				    ripdata->meta.name_len,
				    ripdata->meta.inum & HAMMER2_DIRHASH_USERMSK,
				    dtype);
				hammer2_xop_pdata(&xop->head);
			} else if (bref.type == HAMMER2_BREF_TYPE_DIRENT) {
				/*
				 * A name that fits the blockref's check area is
				 * stored there and the entry has no data block,
				 * which is why the get is conditional and the put
				 * has to match it.
				 */
				dtype = hammer2_get_dtype(bref.embed.dirent.type);
				namlen = bref.embed.dirent.namlen;
				if (namlen <= sizeof(bref.check.buf))
					dname = bref.check.buf;
				else
					dname = hammer2_xop_gdata(&xop->head)->buf;
				ok = dir_emit(ctx, dname, namlen,
				    bref.embed.dirent.inum, dtype);
				if (namlen > sizeof(bref.check.buf))
					hammer2_xop_pdata(&xop->head);
			} else {
				/*
				 * Upstream prints and continues.  A type that
				 * cannot be named is media this module does not
				 * understand, so it is reported once and the
				 * listing goes on rather than truncating.
				 */
				WARN_ONCE(1, "hammer2: bad chain type %d in readdir\n",
				    bref.type);	/* Linux */
			}
			if (!ok) {
				more = false;	/* the buffer is full */
				break;
			}
			/*
			 * Linux: the position is the next entry's, not this
			 * one's, once it has been emitted; dir_context has it
			 * so, and upstream's offset is where a full buffer stops
			 * the scan, which is always an entry not yet written.  A
			 * scan that ends on an error after this entry would
			 * otherwise hand the next getdents(2) this entry again,
			 * measured 2026-10-18 as a listing of one name without
			 * end once the kernel returned the entries written
			 * before the error.
			 */
			hammer2_dirpos_set(file, ctx, bref.key + 1, is32);
			emitted++;
		}
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		lkey = rkey;
		if (room == 0) {
			nmax = min(nmax * 2, HAMMER2_READDIR_NMAX);
		} else {
			per = emitted ? (room - ctx->count) / emitted : 0;
			if (per < HAMMER2_DIRENT64_MIN)
				per = HAMMER2_DIRENT64_MIN;
			nmax = clamp_t(size_t, ctx->count / per, 1,
			    HAMMER2_READDIR_NMAX);
		}
	} while (more && rkey != HAMMER2_KEY_MAX &&
	    (error == 0 || error == ENOENT));

	/* ENOENT here is the end: the loop went round on every other one. */
	if (error == ENOENT) {
		error = 0;
		hammer2_dirpos_set(file, ctx, HAMMER2_DIRHASH_USERMSK, is32);
	}
	if (emitted)	/* Linux: the names looked up next, see nresolve */
		WRITE_ONCE(ip->listed, jiffies | 1);
	hammer2_inode_unlock(ip);
	hfree(brefs, M_HAMMER2, HAMMER2_READDIR_BREFS * sizeof(*brefs));

	return (hammer2_vfs_errno(error));	/* Linux: negative, EDOM is EIO */
}

/*
 * Create a new inode under dir and give it the name, which is the body
 * shared by upstream's hammer2_create(), hammer2_mknod(), hammer2_mkdir()
 * and hammer2_symlink(), each of which repeats it.  The directory is
 * locked before the new inode, as upstream says, to avoid deadlock;
 * inode_depend() precedes igetv() because igetv() may release the inode
 * lock.  The mtime update on the directory is upstream's, and its link
 * count moves with a subdirectory as hammer2_mkdir() moves it.  The
 * Linux inode's own copies of the directory's times and link count are
 * kept beside the meta so stat is right without a flush.
 *
 * A symlink's target is written last, as hammer2_symlink() does with
 * hammer2_write_file(), through page_symlink() over the same
 * ->write_begin and ->write_end a regular file uses, with the new inode
 * unlocked as upstream has it there.
 */
static int
hammer2_vop_ncreate(const struct mnt_idmap *idmap, struct inode *dir,
    struct dentry *dentry, umode_t mode, dev_t rdev, const char *target)
{
	hammer2_inode_t *dip = VTOI(dir), *nip;
	struct inode *inode = NULL;
	struct timespec64 ts;
	hammer2_tid_t inum, skip;
	uint64_t mtime;
	int error;

	if (hammer2_pfs_refuses(dip->pmp))	/* Linux */
		return (-EIO);
	if (dip->pmp->rdonly || (dip->pmp->flags & HAMMER2_PMPF_EMERG))
		return (-EROFS);
	hammer2_pfs_memory_wait(dip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if (hammer2_vfs_enospace(dip, 0, current_cred()) > 1)
		return (-ENOSPC);
	if (S_ISDIR(mode) && dip->meta.nlinks >= U32_MAX)	/* Linux */
		return (-EMLINK);
	if (dentry->d_name.len > HAMMER2_INODE_MAXNAME)
		return (-ENAMETOOLONG);

	hammer2_trans_init(dip->pmp, 0);
	hammer2_inode_lock(dip, 0);
	/*
	 * Linux: a number that a file has is passed by, each time further, so
	 * that a volume whose root names one too low is written again after a
	 * few tries.  Upstream answers EEXIST for a name that is not there.
	 */
	for (skip = 1; ; skip <<= 1) {
		inum = hammer2_trans_newinum(dip->pmp);
		nip = hammer2_inode_create_normal(dip, mode, rdev, idmap, inum,
		    &error);
		if (error != HAMMER2_ERROR_EEXIST || skip > U32_MAX)
			break;
		hammer2_pfs_raise_inum(dip->pmp, inum + skip);
	}
	/*
	 * Linux: a target the inode cannot hold leaves it here, as upstream's
	 * hammer2_extend_file() has it leave.  page_symlink() goes straight to
	 * ->write_begin, and with the file still in its inode the writeback
	 * kept the first HAMMER2_EMBEDDED_BYTES and dropped the rest with no
	 * error: readlink(2) then answered the cut target.
	 */
	if (error == 0 && target != NULL &&
	    strlen(target) > HAMMER2_EMBEDDED_BYTES) {
		hammer2_inode_modify(nip);
		nip->meta.op_flags &= ~HAMMER2_OPFLAG_DIRECTDATA;
		error = hammer2_inode_chain_sync(nip);
	}
	if (error) {
		error = hammer2_error_to_errno(error);
	} else {
		/*
		 * Linux: the VFS inode is made ahead of the name, where
		 * upstream makes it after.  It can fail for want of memory,
		 * and the name stayed in the directory with the caller told
		 * that nothing was made.
		 */
		error = hammer2_igetv(nip, 0, &inode);
		if (error == 0)
			error = hammer2_dirent_create(dip,
			    (const char *)dentry->d_name.name,	/* Linux: u8 */
			    dentry->d_name.len, nip->meta.inum,
			    nip->meta.type);
	}
	if (nip) {
		if (error)
			hammer2_inode_unlink_finisher(nip, NULL);
		hammer2_inode_unlock(nip);
	}
	if (error && inode)	/* Linux: evicted below, which removes it */
		clear_nlink(inode);

	if (error == 0 && target != NULL) {
		/*
		 * Linux: page_symlink() returns the negative errno the VFS
		 * uses and the return below negates a positive one, so its
		 * failure went back to symlink(2) as a positive number, which
		 * no caller reads as an error.  cp reported it with whatever
		 * errno the last failed call had left.
		 *
		 * A target that left the inode takes its block before the
		 * call returns, and a link that cannot be written is taken
		 * back, name and inode, in this transaction.  FreeBSD leaves
		 * the dirent when hammer2_write_file() fails, and a block
		 * refused at the next sync left a link that read empty.
		 */
		error = -page_symlink(inode, target, strlen(target) + 1);
		if (error == 0 && strlen(target) > HAMMER2_EMBEDDED_BYTES)
			error = -filemap_write_and_wait(inode->i_mapping);
		if (error) {
			if (hammer2_remove_locked(dir, dentry, inode, 0))
				hprintf("inum %016llx: refused link kept\n",
				    (unsigned long long)VTOI(inode)->meta.inum);
			d_drop(dentry);	/* it says there is no such name */
		}
	}
	if (error && inode)
		HAMMER2_DEBUG_HOLD(hammer2_noname_hold_ms, "no name");

	if (error == 0) {
		hammer2_update_time(&mtime);
		hammer2_inode_modify(dip);
		dip->meta.mtime = mtime;
		dip->meta.ctime = mtime;
		if (S_ISDIR(mode) && dip->meta.nlinks != 1)
			++dip->meta.nlinks;
		/* Linux: the VFS copy of the time just stored. */
		hammer2_time_to_timespec(mtime, &ts);
		inode_set_mtime_to_ts(dir, inode_set_ctime_to_ts(dir, ts));
		if (S_ISDIR(mode))
			set_nlink(dir, dip->meta.nlinks);	/* Linux */
		d_instantiate(dentry, inode);		/* Linux */
	}
	hammer2_inode_unlock(dip);
	/*
	 * Linux: an inode that got no name goes with the directory unlocked.
	 * Its eviction waits until the syncer has taken it off the SYNCQ, and
	 * the syncer takes the directory's lock first, the two being queued
	 * together.
	 */
	if (error && inode)
		iput(inode);
	hammer2_trans_done(dip->pmp, HAMMER2_TRANS_SIDEQ);

	return (hammer2_vfs_errno(error));
}

static int
hammer2_vop_create(const struct mnt_idmap *idmap, struct inode *dir,
    struct dentry *dentry, umode_t mode)
{
	return (hammer2_vop_ncreate(idmap, dir, dentry, mode | S_IFREG, 0,
	    NULL));
}

static int
hammer2_vop_mknod(const struct mnt_idmap *idmap, struct inode *dir,
    struct dentry *dentry, umode_t mode, dev_t rdev)
{
	return (hammer2_vop_ncreate(idmap, dir, dentry, mode, rdev, NULL));
}

static struct dentry *
hammer2_vop_mkdir(const struct mnt_idmap *idmap, struct inode *dir,
    struct dentry *dentry, umode_t mode)
{
	int error;

	error = hammer2_vop_ncreate(idmap, dir, dentry, mode | S_IFDIR, 0,
	    NULL);
	return (error ? ERR_PTR(error) : NULL);
}

static int
hammer2_vop_symlink(const struct mnt_idmap *idmap, struct inode *dir,
    struct dentry *dentry, const char *target)
{
	return (hammer2_vop_ncreate(idmap, dir, dentry, S_IFLNK | 0777, 0,
	    target));
}

/*
 * XXX Linux: whether a removal is refused for want of room.  DragonFly has
 * the reserve's test compiled out of its removals ("allow removals, except
 * user to also bulkfree"); the BSD ports compile it in, at the threshold
 * root's own writes stop at, so a volume root filled takes no removal and
 * keeps every file it has.  A removal copies metadata and frees nothing
 * until the bulkfree scan, and the flush that commits it needs room too, so
 * it is let into the half of the reserve no write enters and stopped at
 * half of that.  In emergency mode, which is there for removals and refuses
 * every other change of a name, nothing stops it here.
 */
static int
hammer2_remove_refused(hammer2_inode_t *dip)
{
	hammer2_pfs_t *pmp = dip->pmp;

	if (pmp->flags & HAMMER2_PMPF_EMERG)
		return (0);
	return (hammer2_vfs_enospace(dip, 0, current_cred()) > 1 &&
	    (int64_t)pmp->free_nominal < (int64_t)pmp->free_reserved / 4);
}

/*
 * Remove a name, which is upstream's hammer2_remove() and hammer2_rmdir()
 * with isdir telling them apart, as the unlink XOP already does.  The
 * XOP finds the entry by name and deletes it; hammer2_inode_get() on its
 * result is the inode the name pointed to, which is the dentry's, and
 * hammer2_inode_unlink_finisher() drops its link count and marks it
 * ISUNLINKED at zero, which hammer2_evict_inode() acts on when the VFS
 * lets go of it.  Linux has no chflags, so that check has no place
 * here, as at ->setattr.
 */
static int
hammer2_vop_nremove(struct inode *dir, struct dentry *dentry, int isdir)
{
	hammer2_inode_t *dip = VTOI(dir);
	int error;

	if (hammer2_pfs_refuses(dip->pmp))	/* Linux */
		return (-EIO);
	if (dip->pmp->rdonly)
		return (-EROFS);
	hammer2_pfs_memory_wait(dip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if (hammer2_remove_refused(dip))	/* XXX Linux */
		return (-ENOSPC);

	hammer2_trans_init(dip->pmp, 0);
	hammer2_inode_lock(dip, 0);
	error = hammer2_remove_locked(dir, dentry, d_inode(dentry), isdir);
	hammer2_inode_unlock(dip);
	hammer2_trans_done(dip->pmp, HAMMER2_TRANS_SIDEQ);

	return (hammer2_vfs_errno(error));
}

/*
 * Linux: the removal itself, inside the caller's transaction with the
 * directory locked, which hammer2_vop_ncreate() also asks for when a
 * symbolic link's target could not be written.  The inode is passed
 * because that caller's dentry has none yet.
 */
static int
hammer2_remove_locked(struct inode *dir, struct dentry *dentry,
    struct inode *inode, int isdir)
{
	hammer2_inode_t *dip = VTOI(dir);
	hammer2_inode_t *ip;
	hammer2_xop_unlink_t *xop;
	struct timespec64 ts;
	uint64_t mtime;
	int error;

	/*
	 * Linux: the target's order too, held through the collect
	 * (hammer2.h).  The first element removes the name, then feeds the
	 * target's inode chain, so a change to the target between two
	 * elements or during the collect would fail the collect with the
	 * name already gone and leave the inode linked with no name.  The
	 * target is not ip2, which would take an XOP dependency held until
	 * the retire, after hammer2_inode_get() locks it.
	 */
	xop = hammer2_xop_alloc(dip, HAMMER2_XOP_MODIFYING |
	    HAMMER2_XOP_ORDERHOLD);
	xop->head.order_ip = VTOI(inode);
	hammer2_xop_setname(&xop->head,
	    (const char *)dentry->d_name.name,	/* Linux: u8 */
	    dentry->d_name.len);
	xop->isdir = isdir;
	xop->dopermanent = 0;
	hammer2_xop_start(&xop->head, &hammer2_unlink_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	hammer2_xop_order_release(&xop->head);	/* Linux: before inode_get */
	error = hammer2_error_to_errno(error);
	if (error == 0) {
		ip = hammer2_inode_get(dip->pmp, &xop->head, -1, -1);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		if (ip) {
			KKASSERT(ip->vp == inode);
			/*
			 * XXX Linux: ahead of the finisher, where upstream
			 * has it after.  Both are done under the two locks a
			 * sync takes to flush either inode, and the finisher
			 * then finds ip queued and leaves the queue's lock.
			 */
			hammer2_inode_depend(dip, ip);
			hammer2_inode_unlink_finisher(ip, NULL);
			/*
			 * Linux: the VFS copy of the ctime the finisher
			 * stored on an inode that keeps a link, set under
			 * the lock that stored it.  One it emptied has no
			 * stamp to copy, and nothing on the media will be
			 * read against the kernel's.
			 */
			if (ip->meta.nlinks) {
				hammer2_time_to_timespec(ip->meta.ctime, &ts);
				inode_set_ctime_to_ts(inode, ts);
			} else {
				inode_set_ctime_current(inode);
			}
			hammer2_inode_unlock(ip);
		}
	} else {
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	}

	if (error == 0) {
		hammer2_update_time(&mtime);
		hammer2_inode_modify(dip);
		dip->meta.mtime = mtime;
		dip->meta.ctime = mtime;
		if (isdir && dip->meta.nlinks != 1)
			--dip->meta.nlinks;
		/* Linux: the VFS copy of the time just stored. */
		hammer2_time_to_timespec(mtime, &ts);
		inode_set_mtime_to_ts(dir, inode_set_ctime_to_ts(dir, ts));
		if (isdir) {
			set_nlink(dir, dip->meta.nlinks);	/* Linux */
			clear_nlink(inode);		/* Linux */
		} else {
			drop_nlink(inode);		/* Linux */
		}
	}

	return (error);
}

static int
hammer2_vop_unlink(struct inode *dir, struct dentry *dentry)
{
	return (hammer2_vop_nremove(dir, dentry, 0));
}

static int
hammer2_vop_rmdir(struct inode *dir, struct dentry *dentry)
{
	return (hammer2_vop_nremove(dir, dentry, 1));
}

/*
 * Rename, which is upstream's hammer2_rename() from the transaction on.
 * Everything before it there is FreeBSD's vnode layer: the four vnodes
 * arrive unlocked and are relocked in an order that can fail and
 * restart, and the two names are resolved again in case they moved.
 * Linux calls ->rename with both directories and the target locked by
 * lock_rename(), and the dentries it passes are the resolution, so
 * none of that has a counterpart here.  What remains is upstream's: the
 * four inodes locked in address order, the target's collision space
 * scanned for a free hash, the nrename XOP, the moved inode's name and
 * parent updated, the replaced target's link dropped, and the two
 * directories' times and link counts adjusted.  The Linux inodes'
 * copies of the link counts and times move beside the meta.
 *
 * RENAME_NOREPLACE is what the VFS already checked; the other two flags
 * name operations upstream has no XOP for.
 */
static int
hammer2_vop_rename(const struct mnt_idmap *idmap __maybe_unused,
    struct inode *fdir, struct dentry *fdentry, struct inode *tdir,
    struct dentry *tdentry, unsigned int flags)
{
	struct inode *finode = d_inode(fdentry);
	struct inode *tinode = d_inode(tdentry);
	hammer2_inode_t *fdip = VTOI(fdir); /* source directory */
	hammer2_inode_t *fip = VTOI(finode); /* file being renamed */
	hammer2_inode_t *tdip = VTOI(tdir); /* target directory */
	hammer2_inode_t *tip = tinode ? VTOI(tinode) : NULL; /* replaced */
	hammer2_inode_t *ip1, *ip2, *ip3, *ip4;
	hammer2_xop_scanlhc_t *sxop;
	hammer2_xop_nrename_t *xop4;
	hammer2_key_t tlhc, lhcbase;
	struct timespec64 ts;
	uint64_t mtime;
	int error, update_fdip = 0, update_tdip = 0;

	if (flags & ~RENAME_NOREPLACE)
		return (-EINVAL);
	if (hammer2_pfs_refuses(fdip->pmp))	/* Linux */
		return (-EIO);
	if (fdip->pmp->rdonly || (fdip->pmp->flags & HAMMER2_PMPF_EMERG))
		return (-EROFS);
	hammer2_pfs_memory_wait(fdip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if (hammer2_vfs_enospace(fdip, 0, current_cred()) > 1)
		return (-ENOSPC);
	if (tdentry->d_name.len > HAMMER2_INODE_MAXNAME)
		return (-ENAMETOOLONG);

	if (fip->meta.type == HAMMER2_OBJTYPE_DIRECTORY &&
	    fdip->meta.inum != tdip->meta.inum) {
		error = hammer2_checkpath(fip, tdip);
		if (error)
			return (hammer2_vfs_errno(error));
		if (tdip->meta.nlinks >= U32_MAX)	/* Linux */
			return (-EMLINK);
	}

	hammer2_trans_init(tdip->pmp, 0);
	hammer2_inode_ref(fip); /* extra ref */
	if (tip)
		hammer2_inode_ref(tip); /* extra ref */

	/*
	 * For now try to avoid deadlocks with a simple pointer address
	 * test.  (tip) can be NULL.
	 */
	ip1 = fdip;
	ip2 = tdip;
	ip3 = fip;
	ip4 = tip; /* may be NULL */

	if (fdip > tdip) {
		ip1 = tdip;
		ip2 = fdip;
	}
	if (tip && fip > tip) {
		ip3 = tip;
		ip4 = fip;
	}
	hammer2_inode_lock4(ip1, ip2, ip3, ip4);

	/*
	 * XXX Linux: a directory that changes its parent goes with whatever
	 * is committed next.  Two such moves can share no inode and be valid
	 * only in order: X/W/Z to q/Z and then X to q/Z/Y/X, which without
	 * the first leaves X, W, Z and Y in a loop no path reaches.  A sync
	 * that restarts takes only the groups marked PASS2 and took the
	 * second alone, its group holding the PFS root.
	 */
	if (fip->meta.type == HAMMER2_OBJTYPE_DIRECTORY && fdip != tdip) {
		hammer2_spin_ex(&fip->pmp->list_spin);
		hammer2_inode_settle_locked(fip);
		if (fip->flags & HAMMER2_INODE_SIDEQ)
			hammer2_depend_mark_locked(fip->pmp, fip->depend);
		hammer2_spin_unex(&fip->pmp->list_spin);
	}

	/*
	 * Resolve the collision space for (tdip, tname, tname_len).
	 *
	 * tdip must be held exclusively locked to prevent races since
	 * multiple filenames can end up in the same collision space.
	 */
	tlhc = hammer2_dirhash((const char *)tdentry->d_name.name,
	    tdentry->d_name.len);
	lhcbase = tlhc;
	sxop = hammer2_xop_alloc(tdip, HAMMER2_XOP_MODIFYING);
	sxop->lhc = tlhc;
	hammer2_xop_start(&sxop->head, &hammer2_scanlhc_desc);
	while ((error = hammer2_xop_collect(&sxop->head, 0)) == 0) {
		if (tlhc != sxop->head.cluster.focus->bref.key)
			break;
		++tlhc;
	}
	error = hammer2_error_to_errno(error);
	hammer2_xop_retire(&sxop->head, HAMMER2_XOPMASK_VOP);
	if (error) {
		if (error != ENOENT)
			goto done;
		++tlhc;
		error = 0;
	}
	if ((lhcbase ^ tlhc) & ~HAMMER2_DIRHASH_LOMASK) {
		error = ENOSPC;
		goto done;
	}

	/*
	 * Ready to go, issue the rename to the backend.  Note that meta-data
	 * updates to the related inodes occur separately from the rename
	 * operation.  ip1|2|3|4 are fdip, fip, tdip, tip in this order.
	 *
	 * NOTE: While it is not necessary to update ip->meta.name*, doing
	 *	 so aids catastrophic recovery and debugging.
	 */
	if (error == 0) {
		xop4 = hammer2_xop_alloc(fdip, HAMMER2_XOP_MODIFYING);
		xop4->lhc = tlhc;
		xop4->ip_key = fip->meta.name_key;
		if (tip)				/* Linux */
			xop4->tip_inum = tip->meta.inum;
		hammer2_xop_setip2(&xop4->head, fip);
		hammer2_xop_setip3(&xop4->head, tdip);
		if (tip && tip->meta.type == HAMMER2_OBJTYPE_DIRECTORY)
			hammer2_xop_setip4(&xop4->head, tip);
		hammer2_xop_setname(&xop4->head,
		    (const char *)fdentry->d_name.name, fdentry->d_name.len);
		hammer2_xop_setname2(&xop4->head,
		    (const char *)tdentry->d_name.name, tdentry->d_name.len);
		hammer2_xop_start(&xop4->head, &hammer2_nrename_desc);
		error = hammer2_xop_collect(&xop4->head, 0);
		error = hammer2_error_to_errno(error);
		hammer2_xop_retire(&xop4->head, HAMMER2_XOPMASK_VOP);
		if (error == ENOENT)
			error = 0;
		/*
		 * Update inode meta-data.
		 *
		 * WARNING!  The in-memory inode (ip) structure does not
		 *	     maintain a copy of the inode's filename buffer.
		 */
		if (error == 0 &&
		    (fip->meta.name_key & HAMMER2_DIRHASH_VISIBLE)) {
			hammer2_inode_modify(fip);
			fip->meta.name_len = tdentry->d_name.len;
			fip->meta.name_key = tlhc;
		}
		if (error == 0) {
			hammer2_inode_modify(fip);
			fip->meta.iparent = tdip->meta.inum;
			/* XXX Linux: upstream stamps a refused one too */
			update_fdip = 1;
			update_tdip = 1;
		}
	}
done:
	/*
	 * If no error, the backend has replaced the target directory entry.
	 * We must adjust nlinks on the original replace target if it exists.
	 */
	if (error == 0 && tip) {
		hammer2_inode_unlink_finisher(tip, NULL);
		/* Linux: as the unlink sets the replaced inode's ctime. */
		if (tip->meta.nlinks) {
			hammer2_time_to_timespec(tip->meta.ctime, &ts);
			inode_set_ctime_to_ts(tinode, ts);
		} else {
			inode_set_ctime_current(tinode);
		}
		if (tip->meta.type == HAMMER2_OBJTYPE_DIRECTORY)
			clear_nlink(tinode);		/* Linux */
		else
			drop_nlink(tinode);		/* Linux */
	}

	/* Update directory mtimes to represent the something changed. */
	if (update_fdip || update_tdip) {
		hammer2_update_time(&mtime);
		hammer2_inode_modify(fip);	/* Linux: as the VFS stamps it */
		fip->meta.ctime = mtime;	/* Linux */
		if (update_fdip) {
			hammer2_inode_modify(fdip);
			fdip->meta.mtime = mtime;
			fdip->meta.ctime = mtime;	/* Linux */
			if (fip->meta.type == HAMMER2_OBJTYPE_DIRECTORY &&
			    fdip->meta.nlinks != 1)
				--fdip->meta.nlinks;
		}
		if (update_tdip) {
			hammer2_inode_modify(tdip);
			tdip->meta.mtime = mtime;
			tdip->meta.ctime = mtime;	/* Linux */
			if (fip->meta.type == HAMMER2_OBJTYPE_DIRECTORY &&
			    tdip->meta.nlinks != 1)
				++tdip->meta.nlinks;
		}
	}
	if (error == 0) {
		/* Linux: the VFS inodes' copies of the above. */
		hammer2_time_to_timespec(mtime, &ts);
		inode_set_mtime_to_ts(fdir, inode_set_ctime_to_ts(fdir, ts));
		inode_set_mtime_to_ts(tdir, inode_set_ctime_to_ts(tdir, ts));
		inode_set_ctime_to_ts(finode, ts);
		if (S_ISDIR(finode->i_mode) && fdir != tdir) {
			set_nlink(fdir, fdip->meta.nlinks);
			set_nlink(tdir, tdip->meta.nlinks);
		}
	}
	if (tip) {
		hammer2_inode_unlock(tip);
		hammer2_inode_drop(tip);
	}
	hammer2_inode_unlock(fip);
	hammer2_inode_unlock(tdip);
	hammer2_inode_unlock(fdip);
	hammer2_inode_drop(fip);
	hammer2_trans_done(tdip->pmp, HAMMER2_TRANS_SIDEQ);

	return (hammer2_vfs_errno(error));
}

/*
 * Hard link, which is upstream's hammer2_link(): a directory entry
 * naming the inode, its link count bumped, the times updated.  The
 * target must be an indexed inode, as every inode this port creates is
 * and every inode DragonFly writes has been since the hardlink rewrite;
 * upstream asserts it, and here it is an error, since the media is the
 * source of the claim.  The Linux inode takes a reference for the new
 * dentry, as every filesystem's ->link does.
 */
static int
hammer2_vop_link(struct dentry *odentry, struct inode *dir,
    struct dentry *dentry)
{
	struct inode *inode = d_inode(odentry);
	hammer2_inode_t *tdip = VTOI(dir); /* target directory */
	hammer2_inode_t *ip = VTOI(inode); /* inode we are hardlinking to */
	struct timespec64 ts;
	uint64_t cmtime;
	int error;

	if (ip->meta.nlinks >= U32_MAX)	/* Linux */
		return (-EMLINK);
	hammer2_pfs_memory_wait(tdip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if (hammer2_vfs_enospace(tdip, 0, current_cred()) > 1)
		return (-ENOSPC);
	if (hammer2_pfs_refuses(tdip->pmp))	/* Linux */
		return (-EIO);
	if (tdip->pmp->rdonly || (tdip->pmp->flags & HAMMER2_PMPF_EMERG))
		return (-EROFS);
	if (dentry->d_name.len > HAMMER2_INODE_MAXNAME)
		return (-ENAMETOOLONG);
	if (ip->meta.name_key & HAMMER2_DIRHASH_VISIBLE) {
		WARN_ONCE(1, "hammer2: link to an unindexed inode %016llx\n",
		    (long long)ip->meta.inum);
		return (-EOPNOTSUPP);
	}

	KKASSERT(ip->pmp);
	hammer2_trans_init(ip->pmp, 0);

	hammer2_inode_lock4(tdip, ip, NULL, NULL);
	hammer2_update_time(&cmtime);

	/*
	 * Create the directory entry and bump nlinks.
	 * Also update ip's ctime.
	 */
	error = hammer2_dirent_create(tdip, (const char *)dentry->d_name.name,
	    dentry->d_name.len, ip->meta.inum, ip->meta.type);
	if (error == 0) {	/* XXX Linux: upstream counts a refused one too */
		hammer2_inode_modify(ip);
		++ip->meta.nlinks;
		ip->meta.ctime = cmtime;

		/* Update dip's [cm]time. */
		hammer2_inode_modify(tdip);
		tdip->meta.mtime = cmtime;
		tdip->meta.ctime = cmtime;
		/* Linux: the VFS copies, set under the locks that stored them. */
		hammer2_time_to_timespec(cmtime, &ts);
		inode_set_ctime_to_ts(inode, ts);
		inode_set_mtime_to_ts(dir, inode_set_ctime_to_ts(dir, ts));
	}
	hammer2_inode_unlock(ip);
	hammer2_inode_unlock(tdip);

	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);

	if (error == 0) {
		inc_nlink(inode);
		ihold(inode);
		d_instantiate(dentry, inode);
	}
	return (hammer2_vfs_errno(error));
}

/*
 * Linux: ->getattr is defined below with the other read-side entries, and
 * the directory table is the first of the four to name it.  A static
 * function called before its definition is an error in clang
 * (-Wundefined-internal) and in gcc ("used but never defined"), which
 * script/test-syntax.sh does not suppress, so it is declared here.
 */
static int hammer2_getattr(const struct mnt_idmap *, const struct path *,
	struct kstat *, u32, unsigned int);
static int hammer2_vfs_update_time(struct inode *, enum fs_update_time,
	unsigned int);

const struct inode_operations hammer2_dir_iops = {
	.getattr	= hammer2_getattr,		/* Linux */
	.update_time	= hammer2_vfs_update_time,	/* Linux */
	.lookup		= hammer2_vop_lookup,
	.create		= hammer2_vop_create,
	.mknod		= hammer2_vop_mknod,
	.mkdir		= hammer2_vop_mkdir,
	.symlink	= hammer2_vop_symlink,
	.unlink		= hammer2_vop_unlink,
	.rmdir		= hammer2_vop_rmdir,
	.rename		= hammer2_vop_rename,
	.link		= hammer2_vop_link,
	.setattr	= hammer2_vop_setattr,
};

/*
 * THE FILE OPERATIONS ARE NOT OPTIONAL, WHICH IS NOT OBVIOUS FROM THE
 * INODE OPERATIONS BEING THE HALF THAT MATTERS HERE.  do_dentry_open()
 * in fs/open.c reads i_fop straight out of the inode and takes a NULL
 * through WARN_ON before failing the open with ENODEV, at v6.15 as at
 * v7.2.  So an inode handed to the VFS with no file_operations does not
 * refuse an open quietly, it prints a kernel warning first, and the
 * first `ls` on a mount point would produce one.  These two tables exist
 * so that never happens; what is deferred is what is in them.
 *
 * The regular-file table gained ->read_iter and the mapping gained
 * ->read_folio when the read path landed, so a read reaches the media.
 *
 * generic_file_llseek() permits a seek to a position that is not a valid
 * directory key, which then starts the scan at the next key above it and
 * skips entries.  DragonFly carries the same exposure, since a cookie is
 * a hash and not an index in both, so this matches it rather than
 * inventing a check the core does not make.
 */
/*
 * Linux: the ioctl entry.  FreeBSD's hammer2_ioctl() hands the command
 * to hammer2_ioctl_impl() with the argument already copied in by the
 * syscall layer; here the copy is this function's, sized by the command
 * word, and the result copied back for a command that reads.  Every
 * command wants CAP_SYS_ADMIN except HAMMER2IOC_VERSION_GET and
 * HAMMER2IOC_INODE_GET, which any user may issue.  DragonFly leaves
 * HAMMER2IOC_BULKFREE_SCAN open as well, but a scan syncs every PFS on
 * the device under hammer2_mntlk and then holds the device's bulkfree
 * lock for its pass, so any user with a file open could repeat both; it
 * wants the capability here, as ext4's FITRIM does (fs/ext4/ioctl.c).  The
 * FreeBSD port checks nothing, and a snapshot or a PFS deletion is not
 * an operation to hand to every user with a file open.
 */
/*
 * Linux: the ten commands that write, each of which refuses a read-only
 * mount, refuse a frozen one with EBUSY rather than sleep.  A read-write
 * mount's own freeze is waited on through sb_start_write(), as a writer
 * the VFS knows, since the snapshot and growfs paths take its
 * s_umount (hammer2_sync()); a freeze of any other PFS on its devices
 * through the device gate (hammer2_pfs_wbegin()), taken under
 * hammer2_mntlk before any other port lock.  0 for any other command.
 */
static int
hammer2_ioctl_wbegin(struct file *file, unsigned int cmd, hammer2_dev_t **wg,
    int *started)
{
	struct super_block *sb = file_inode(file)->i_sb;
	int error;

	switch (cmd) {
	case HAMMER2IOC_REMOTE_ADD:
	case HAMMER2IOC_REMOTE_DEL:
	case HAMMER2IOC_REMOTE_REP:
	case HAMMER2IOC_PFS_CREATE:
	case HAMMER2IOC_PFS_DELETE:
	case HAMMER2IOC_PFS_SNAPSHOT:
	case HAMMER2IOC_INODE_SET:
	case HAMMER2IOC_BULKFREE_SCAN:
	case HAMMER2IOC_DESTROY:
	case HAMMER2IOC_GROWFS:
		break;
	default:
		return (0);
	}
	if (!sb_rdonly(sb)) {
		if (!sb_start_write_trylock(sb))
			return (EBUSY);
		*started = 1;
	}
	hammer2_lk_ex(&hammer2_mntlk);
	error = hammer2_pfs_wbegin(MPTOPMP(sb), wg);
	hammer2_lk_unlock(&hammer2_mntlk);
	if (error && *started) {
		sb_end_write(sb);
		*started = 0;
	}
	return (error);
}

static long
hammer2_ioctl(struct file *file, unsigned int cmd, unsigned long arg)
{
	hammer2_dev_t *wg[HAMMER2_MAXCLUSTER] = { NULL };
	void *data;
	unsigned int size = _IOC_SIZE(cmd);
	int error, started = 0;

	if (_IOC_TYPE(cmd) != 'h')
		return (-ENOTTY);
	switch (cmd) {
	case HAMMER2IOC_VERSION_GET:
	case HAMMER2IOC_INODE_GET:
		break;
	default:
		if (!capable(CAP_SYS_ADMIN))
			return (-EPERM);
	}
	if (size == 0)	/* the command word bounds it at 16 KiB */
		return (-EINVAL);
	data = kzalloc(size, GFP_KERNEL);
	if (data == NULL)
		return (-ENOMEM);
	if ((_IOC_DIR(cmd) & _IOC_WRITE) &&
	    copy_from_user(data, (void __user *)arg, size)) {
		kfree(data);
		return (-EFAULT);
	}
	error = hammer2_ioctl_wbegin(file, cmd, wg, &started);
	if (error == 0) {
		error = hammer2_ioctl_impl(file_inode(file), cmd, data,
		    file->f_flags, file->f_cred);
		hammer2_pfs_wend(wg);
		if (started)
			sb_end_write(file_inode(file)->i_sb);
	}
	if (error == 0 && (_IOC_DIR(cmd) & _IOC_READ) &&
	    copy_to_user((void __user *)arg, data, size))
		error = EFAULT;
	kfree(data);
	return (hammer2_vfs_errno(error));
}

/*
 * Linux: ->open, which only samples the descriptor's cursor on its PFS's
 * write errors.  hammer2_vop_fsync() reads and advances it; the cursor is
 * an errseq_t and is kept in private_data as a number.  A descriptor
 * opened after an error some fsync has reported starts past it, and one
 * opened after an error nobody has read reports it, as a mapping's does.
 */
static int
hammer2_vop_open(struct inode *inode, struct file *file)
{
	int error;

	if (hammer2_lease_down(VTOI(inode)->pmp))
		return (-EIO);	/* a lease holder past its bound */
	error = hammer2_inode_revalidate(inode, 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	file->private_data = (void *)(unsigned long)
	    errseq_sample(&VTOI(inode)->pmp->fsync_err);
	if (S_ISREG(inode->i_mode))
		file->f_mode |= FMODE_NOWAIT;	/* hammer2_file_read_iter() */
	return (0);
}

/*
 * Linux: a position a program sets is no call's own, so the key kept for a
 * 32-bit caller's next call (hammer2_dirpos_get()) goes, and the listing
 * starts at the first name with the short value.  Kept, a seek back among
 * names that share the value went on from where the last call ended and
 * left out the names between: seekdir(3) to what telldir(3) answered, in a
 * program whose library had read further ahead than it had handed on.
 */
static loff_t
hammer2_dir_llseek(struct file *file, loff_t offset, int whence)
{
	loff_t pos = generic_file_llseek(file, offset, whence);

	if (pos >= 0 && (whence != SEEK_CUR || offset != 0))
		file->f_ra.prev_pos = -1;
	return (pos);
}

const struct file_operations hammer2_dir_fops = {
	.open		= hammer2_vop_open,		/* Linux */
	.llseek		= hammer2_dir_llseek,		/* Linux */
	.read		= generic_read_dir,
	.iterate_shared	= hammer2_vop_readdir,
	.fsync		= hammer2_vop_fsync,
	.unlocked_ioctl	= hammer2_ioctl,		/* Linux */
	.setlease	= generic_setlease,		/* Linux */
};

/*
 * Linux: pages on a device that still need a block, across every
 * writeback it carries.  Under cgroup writeback the superblock's own
 * writeback is the root cgroup's alone, and a writer in any other
 * cgroup dirties pages the root's counter never sees; the walk is the
 * one the kernel's own accounting makes.  A page leaves the dirty count
 * when writeback starts on it and its block is allocated only when the
 * strategy runs, so the pages under writeback are counted too: without
 * them a writer arriving in that window was admitted into space the
 * writeback still needed, and four 4 MiB files of a fill were accepted
 * and lost, about one fill in eight.  A page whose block is already
 * allocated is counted twice for the rest of its writeback, which
 * refuses a little early and loses nothing.
 *
 * wb_stat() is the per-CPU counter's cheap read, which may sit up to
 * wb_stat_error() pages (nr_cpu_ids * WB_STAT_BATCH, 384 on twelve CPUs)
 * from the count either way, so the two counters of one bdi_writeback can
 * be off by twice that, 768 pages.  exact asks wb_stat_sum() instead,
 * which takes each counter's lock and adds every CPU's part.  A cheap
 * read stores that bound, summed over the writebacks it read, in *errp.
 */
loff_t
hammer2_bdi_dirty_bytes(struct backing_dev_info *bdi, bool exact,
    loff_t *errp)
{
	struct bdi_writeback *wb;
	s64 pages = 0;
	loff_t err = 0;

	rcu_read_lock();
	list_for_each_entry_rcu(wb, &bdi->wb_list, bdi_node) {
		if (!wb_tryget(wb))
			continue;
		if (exact) {
			pages += wb_stat_sum(wb, WB_RECLAIMABLE);
			pages += wb_stat_sum(wb, WB_WRITEBACK);
		} else {
			pages += wb_stat(wb, WB_RECLAIMABLE);
			pages += wb_stat(wb, WB_WRITEBACK);
			err += 2 * wb_stat_error();
		}
		wb_put(wb);
	}
	rcu_read_unlock();
	if (errp != NULL)
		*errp = err << PAGE_SHIFT;
	return ((loff_t)pages << PAGE_SHIFT);
}

/*
 * Linux: the dirty bytes that will allocate on the PFS's most loaded local
 * master device.  For each such device, the bdis on its bdi_users list
 * (every mounted PFS with a master element there, hammer2_bdiuse_link()),
 * each counted once, summed; the largest sum is returned, and *errp the
 * largest of the sums' cheap-read error bounds.  hammer2_vfs_enospace()
 * sets the result against the smallest free count over the same devices,
 * so a PFS mastered on two devices is judged as if its fullest device
 * held its busiest device's dirty pages, which can refuse early and never
 * late.  A PFS with no local master counts its own superblock's bdi.
 */
#define HAMMER2_DIRTY_SEEN	16
static loff_t
hammer2_pfs_dirty_bytes(hammer2_pfs_t *pmp, struct inode *inode, bool exact,
    loff_t *errp)
{
	struct backing_dev_info *seen[HAMMER2_DIRTY_SEEN];
	struct hammer2_bdiuse *u;
	hammer2_dev_t *hmp;
	loff_t sum, err, e, best = 0, besterr = 0;
	bool any = false;
	int i, k, n;

	rcu_read_lock();
	for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
		hmp = READ_ONCE(pmp->pfs_hmps[i]);
		if (hmp == NULL || hammer2_dev_is_conn(hmp))
			continue;
		if (pmp->pfs_types[i] != HAMMER2_PFSTYPE_MASTER &&
		    pmp->pfs_types[i] != HAMMER2_PFSTYPE_SOFT_MASTER)
			continue;
		sum = err = 0;
		n = 0;
		list_for_each_entry_rcu(u, &hmp->bdi_users, link) {
			for (k = 0; k < n && seen[k] != u->bdi; ++k)
				;
			if (k < n)
				continue;	/* a bdi two PFS share */
			if (n < HAMMER2_DIRTY_SEEN)	/* else counted twice */
				seen[n++] = u->bdi;
			sum += hammer2_bdi_dirty_bytes(u->bdi, exact, &e);
			err += e;
			any = true;
		}
		best = max(best, sum);
		besterr = max(besterr, err);
	}
	rcu_read_unlock();
	if (!any)
		best = hammer2_bdi_dirty_bytes(inode->i_sb->s_bdi, exact,
		    &besterr);
	if (errp != NULL)
		*errp = besterr;
	return (best);
}

/*
 * Linux: whether bytes falls under hammer2_vfs_enospace()'s refusal
 * threshold on the free count and reserve it cached this tick: the
 * reserve for a user, half of it for root.  It repeats that function's
 * test so a margin can be read without a call that prints a refusal;
 * a drift between the two changes only whether the exact sum is taken,
 * since the verdict is always hammer2_vfs_enospace()'s.
 */
static bool
hammer2_enospace_under(hammer2_pfs_t *pmp, loff_t bytes)
{
	int64_t floor = (int64_t)pmp->free_reserved;

	if (uid_eq(current_cred()->fsuid, GLOBAL_ROOT_UID))
		floor /= 2;
	return ((int64_t)(pmp->free_nominal - bytes) < floor);
}

/*
 * Linux: hammer2_vfs_enospace() for a write of bytes, with what is dirty
 * on the device counted against the reserve beside it.  The cheap count
 * decides only where its error cannot change the verdict: a refusal, or
 * an admission whose margin is within the error, is judged again on the
 * exact sum, as the kernel's dirty throttle (wb_dirty_limits()) sums when
 * its threshold is within 2 * wb_stat_error().  The sum is two per-CPU
 * walks per bdi_writeback, so it is taken only near the threshold.  The
 * error grows with the CPU count and the reserve with the volume: on 256
 * CPUs the cheap count can be 144 MiB low, past root's half reserve on a
 * volume under 5.6 GiB, and an admission on it alone could spend the
 * space the commit's flush needs.  On the cheap count alone a user's
 * 64 KiB write after syncfs(2) was also refused while statfs reported
 * three blocks free past the reserve.  The count is every mounted PFS's
 * that will allocate on the PFS's master devices
 * (hammer2_pfs_dirty_bytes()), so another PFS's dirty pages are counted,
 * a cluster's on each device it masters.  *dirtyp is the count the
 * verdict was judged on.
 */
static int
hammer2_enospace_judge(hammer2_inode_t *ip, struct inode *inode, loff_t bytes,
    loff_t *dirtyp)
{
	loff_t cheap, exact, err;
	int r, was;

	cheap = hammer2_pfs_dirty_bytes(ip->pmp, inode, false, &err);
	*dirtyp = cheap;
	r = hammer2_vfs_enospace(ip, bytes + cheap, current_cred());
	if (r < 2 && !hammer2_enospace_under(ip->pmp, bytes + cheap + err))
		return (r);
	exact = hammer2_pfs_dirty_bytes(ip->pmp, inode, true, NULL);
	if (r < 2 ? exact <= cheap : exact >= cheap)
		return (r);
	*dirtyp = exact;
	was = r;
	r = hammer2_vfs_enospace(ip, bytes + exact, current_cred());
	if (was > 1 && r < 2)
		pr_debug("hammer2: enospace admits %lld bytes on the exact dirty count %lld, the cheap count %lld refused\n",
		    (long long)bytes, (long long)exact, (long long)cheap);
	else if (was < 2 && r > 1)
		pr_debug("hammer2: exact sum refuses %lld bytes on the dirty count %lld, the cheap count %lld admitted\n",
		    (long long)bytes, (long long)exact, (long long)cheap);
	return (r);
}

/*
 * Linux: the judgment, and before a refusal everything dirty in the file
 * system is written and judged again, as XFS does (xfs_flush_inodes()): a big
 * folio counts whole for the one block changed in it (hammer2_folio_dirty()),
 * and a volume with room for the block must not answer that it is full.
 */
static int
hammer2_enospace_dirty(hammer2_inode_t *ip, struct inode *inode, loff_t bytes,
    loff_t *dirtyp)
{
	struct super_block *sb = inode->i_sb;
	int r;

	r = hammer2_enospace_judge(ip, inode, bytes, dirtyp);
	if (r < 2 || *dirtyp == 0 || !down_read_trylock(&sb->s_umount))
		return (r);
	sync_inodes_sb(sb);
	up_read(&sb->s_umount);
	smp_store_release(&ip->pmp->free_ticks, 0);	/* count free again */
	return (hammer2_enospace_judge(ip, inode, bytes, dirtyp));
}

#define HAMMER2_SAVE_DIRTY_MIN	SZ_32M

/*
 * Linux: the bytes the disk writes in a second of work.  The kernel's smoothed
 * reading begins with a guess of 100 MB/s, and held to that a fast disk wrote
 * the block of each small overwrite again and again.  So the disk's own count
 * is read over each quarter second it was busy, long enough that a burst does
 * not pass for its speed, and the best stands: small saves keep a disk busy
 * and write little.  The first reading is of all since the disk appeared.
 *
 * shortcut: the best is kept until the unmount; let it fall with time once a
 * disk is seen whose speed drops for good.
 */
static loff_t
hammer2_dev_second(hammer2_dev_t *hmp, const struct bdi_writeback *wb)
{
	struct block_device *bdev = file_bdev(hmp->bdev_file);
	unsigned long busy = part_stat_read(bdev, io_ticks), sectors;
	loff_t rate;

	if ((long)(busy - READ_ONCE(hmp->busy_ticks)) >= HZ / 4 &&
	    spin_trylock(&hmp->rate_spin)) {
		busy = part_stat_read(bdev, io_ticks);
		if ((long)(busy - hmp->busy_ticks) >= HZ / 4) {
			sectors = part_stat_read(bdev, sectors[STAT_WRITE]);
			rate = mul_u64_u64_div_u64((u64)(sectors -
			    hmp->busy_sectors) << SECTOR_SHIFT, HZ,
			    busy - hmp->busy_ticks);
			hmp->busy_sectors = sectors;
			WRITE_ONCE(hmp->busy_ticks, busy);
			if (rate > hmp->busy_rate)
				WRITE_ONCE(hmp->busy_rate, rate);
		}
		spin_unlock(&hmp->rate_spin);
	}
	return (max3((loff_t)HAMMER2_SAVE_DIRTY_MIN,
	    (loff_t)READ_ONCE(wb->avg_write_bandwidth) << PAGE_SHIFT,
	    READ_ONCE(hmp->busy_rate)));
}

/*
 * Linux: beside a sync of the whole volume these writers share an eighth of
 * the disk's speed: one whose file has grown far past what the last sync had,
 * and, if a user waits for the sync, one that has written much since it began.
 * At full speed they fill the memory again behind each pass of the sync over
 * the data.  Stopped, as ext4's are, they would stand still for as long as the
 * disk takes to write the memory, half a minute at 20 MB/s.
 */
static void
hammer2_sync_pace(hammer2_inode_t *ip, loff_t bytes, bool grows)
{
	hammer2_pfs_t *pmp = ip->pmp;
	const bool user = hammer2_sync_user(pmp);
	int gen = atomic_read(&pmp->sync_gen);
	unsigned long mibs, now, slot, speed;
	long old;
	loff_t wrote;

	if (!user && !grows)
		return;
	if (user && READ_ONCE(ip->sync_gen) != gen) {
		WRITE_ONCE(ip->sync_wrote, 0);
		WRITE_ONCE(ip->sync_gen, gen);
	}
	wrote = READ_ONCE(ip->sync_wrote);
	WRITE_ONCE(ip->sync_wrote, wrote + bytes);
	if (grows && hammer2_sync_far(ip) && !READ_ONCE(pmp->sync_far))
		WRITE_ONCE(pmp->sync_far, 1);
	/* a sleep a MiB, as the clock is too coarse for a small write's share */
	mibs = (wrote + bytes) / SZ_1M - wrote / SZ_1M;
	if (mibs == 0 || !hammer2_sync_held(ip))
		return;
	speed = READ_ONCE(ip->vp->i_sb->s_bdi->wb.avg_write_bandwidth) / 8 + 1;
	now = jiffies;
	old = atomic_long_read(&pmp->sync_slot);
	do {
		slot = time_after((unsigned long)old, now) ? old : now;
		slot += mibs * HZ * (SZ_1M / PAGE_SIZE) / speed;
		if (time_after(slot, now + HZ))
			slot = now + HZ;
	} while (!atomic_long_try_cmpxchg(&pmp->sync_slot, &old, slot));
	schedule_timeout_killable(max(slot - now, 1UL));
}

/* Linux: bytes of what the file has grown by are writeback's now. */
static void
hammer2_grown_sent(hammer2_inode_t *ip, s64 bytes)
{
	s64 old = atomic64_read(&ip->grown), take;

	do {
		take = min(old, bytes);
		if (take <= 0)
			return;
	} while (!atomic64_try_cmpxchg(&ip->grown, &old, old - take));
	atomic64_sub(take, &ip->pmp->grown);
}

/* Linux: what was dropped unwritten is not owed once no page is dirty. */
void
hammer2_grown_settle(struct inode *inode)
{
	if (!mapping_tagged(inode->i_mapping, PAGECACHE_TAG_DIRTY))
		hammer2_grown_sent(VTOI(inode), S64_MAX);
}

/*
 * Linux: while programs call fsync(2), what the others leave in memory is what
 * a save waits for once a commit takes it, so they leave a second of the
 * disk's work at most.  The kernel's own limit is a share of the memory, half
 * a minute of a slow disk's work, and the administrator's to set.
 *
 * A commit writes of a file what lies past the size the last sync had, so
 * that alone is counted, from the write that dirties a folio
 * (hammer2_write_end()) to its writeback.  A change below that size is not:
 * sent early, its block goes out again for each change in it, and a new file
 * would wait for pages no commit takes.
 *
 * Over half of the limit a writer with a MiB or more of it sends its own file,
 * and one of small files has hammer2_save_work() send an eighth, if the flusher
 * is idle.  It does not wait for that: the flusher shares the disk with the
 * other writers and takes seconds, and the count is under the limit long before
 * it ends.  Over the whole a writer sleeps, a second at most.  One write in
 * each MiB does so, whoever made the rest, so a writer waits by what it writes
 * and not by the call.
 *
 * While a commit writes what this file has grown by, the writer waits for it,
 * a second at most.  The commit takes a file that has grown since once more, for
 * its size not to go without its data, and a writer that keeps up with the disk
 * had it do so six times, with every fsync(2) behind it.
 */
static void
hammer2_save_wait(hammer2_inode_t *ip, size_t bytes)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(pmp);
	struct bdi_writeback *wb = &ip->vp->i_sb->s_bdi->wb;
	unsigned long end = jiffies + HZ;
	loff_t most;
	s64 grown = atomic64_read(&pmp->grown), own, wrote;

	if (hmp == NULL || !hammer2_fsync_lately(&hmp->fsync_last))
		return;
	while (READ_ONCE(ip->sync_takes) && time_before(jiffies, end) &&
	    !fatal_signal_pending(current))
		schedule_timeout_killable(max(HZ / 50, 1));
	/* the least the limit can be, ahead of reading the disk's counts */
	if (grown <= HAMMER2_SAVE_DIRTY_MIN / 2 ||
	    grown <= READ_ONCE(hmp->busy_rate) / 2)
		return;
	wrote = atomic64_add_return(bytes, &pmp->grown_wrote);
	if (wrote / SZ_1M == (wrote - (s64)bytes) / SZ_1M)
		return;
	most = hammer2_dev_second(hmp, wb);
	while (grown > most / 2) {
		own = atomic64_read(&ip->grown);
		if (own >= SZ_1M) {
			filemap_flush_range(ip->vp->i_mapping,
			    READ_ONCE(ip->sync_size), LLONG_MAX);
			hammer2_grown_settle(ip->vp);
		} else if (!writeback_in_progress(wb)) {
			queue_work(system_dfl_long_wq, &pmp->save_work);
		}
		own = grown;
		grown = atomic64_read(&pmp->grown);
		if (grown <= most || fatal_signal_pending(current) ||
		    time_after_eq(jiffies, end))
			break;
		if (grown >= own)
			schedule_timeout_killable(max(HZ / 50, 1));
		grown = atomic64_read(&pmp->grown);
	}
}

/*
 * Linux: hammer2_vfs_modifying() for a write to a file.  The limit is there
 * for what programs leave to the syncer, and at it one that makes files holds
 * every writer of the volume for as long as their commit takes.  A file that
 * a program itself saves leaves little: it goes on while less than a MiB of it
 * waits for a flush.  bytes: of a write past the last sync's size, or 0.
 */
static void
hammer2_write_wait(hammer2_inode_t *ip, size_t bytes)
{
	unsigned long last = READ_ONCE(ip->fsynced);

	if (last == 0 || !hammer2_fsync_lately(&last) ||
	    atomic64_read(&ip->wb_bytes) >= SZ_1M) {
		hammer2_pfs_memory_wait(ip->pmp);
		if (bytes)
			hammer2_save_wait(ip, bytes);
	}
}

/*
 * A regular file reads through the page cache.  ->read_iter is what sets
 * FMODE_CAN_READ in do_dentry_open(): without it an open succeeds and
 * every read fails EINVAL whatever the address space can do, which is the
 * state this table recorded until the read path landed.
 */
/* Linux: room for a save that commits later: what makes a write wait is not near. */
bool
hammer2_save_room(hammer2_inode_t *ip)
{
	loff_t dirty;

	return (hammer2_enospace_judge(ip, ip->vp, 0, &dirty) == 0);
}

/*
 * A buffered write, which is upstream's hammer2_write() and
 * hammer2_write_file() with the copy loop handed to the page cache.
 * Upstream wraps the write in a transaction so the size change and the
 * inode modify inside it are ordered against a flush, and closes it with
 * SIDEQ so the inode reaches the sync queue; the same here, around the
 * generic writer, whose ->write_begin and ->write_end below do the per
 * block work.  The mtime and the modify after a successful write are
 * upstream's, from the end of hammer2_write_file().
 */
static ssize_t
hammer2_file_write_iter(struct kiocb *iocb, struct iov_iter *from)
{
	struct inode *inode = file_inode(iocb->ki_filp);
	hammer2_inode_t *ip = VTOI(inode);
	loff_t dirty;
	ssize_t ret;
	int promoted = 0;
	bool grows;

	if (iocb->ki_flags & IOCB_NOWAIT)	/* Linux: as ext4's buffered write */
		return (-EOPNOTSUPP);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (-EIO);
	if (hammer2_rdonly(inode))
		return (-EROFS);
	/*
	 * XXX Linux: upstream's case 1, under twice the reserve, makes the
	 * write semi-synchronous with IO_DIRECT.  A data-sync write is the
	 * page cache's form of it: the write goes through ->fsync before
	 * it returns, so the strategy allocates the blocks now and the
	 * free count the refusal reads stays current.  Without it the page
	 * cache accepted 511 files of a fill the free count saw nothing of
	 * until the flush, and 37 of them were lost.  The data-sync is
	 * this filesystem's, so it is fsync's commit without a lease
	 * holder's wait for a replica: a plain write answering ETIMEDOUT,
	 * and the wait held inside the write's freeze count, are the
	 * caller's O_DSYNC only.  The holder's committed bytes are charged
	 * against the replica's last figure (hammer2_lease_enospace()).
	 */
	/*
	 * XXX Linux: the free count moves when a block is allocated, and
	 * the page cache holds what write(2) accepted until writeback
	 * allocates it, so a write is judged with everything dirty on this
	 * device counted against the reserve as well as itself.  Without
	 * that, fifteen files of a fill were still lost to a flush that
	 * found the reserve already eaten by data the count had not seen.
	 */
	grows = (iocb->ki_flags & IOCB_APPEND) ||
	    iocb->ki_pos + iov_iter_count(from) > READ_ONCE(ip->sync_size);
	hammer2_write_wait(ip, grows ? iov_iter_count(from) : 0);
	if (hammer2_sync_user(ip->pmp) || hammer2_sync_far(ip))
		hammer2_sync_pace(ip, iov_iter_count(from), grows);
	switch (hammer2_enospace_dirty(ip, inode, iov_iter_count(from),
	    &dirty)) {
	case 2:
		return (-ENOSPC);
	case 1:
		promoted = !iocb_is_dsync(iocb);
		break;
	default:
		break;
	}
	hammer2_trans_init(ip->pmp, 0);
	/*
	 * Linux: generic_file_write_iter(), with the tail of the block that
	 * holds the old end zeroed before a write that starts past it, as
	 * ->setattr and an extending fallocate do.  Otherwise the bytes a
	 * truncate left past the end in that block come back as file data
	 * (xfstests generic/112, a truncate then a write past the end).
	 * The size is read under i_rwsem, which keeps it still.  The times
	 * are stamped on the way, by file_update_time() through
	 * hammer2_vfs_update_time().
	 */
	inode_lock(inode);
	ret = generic_write_checks(iocb, from);
	if (ret > 0 && iocb->ki_pos + ret > i_size_read(inode))
		ret = hammer2_resize_prepare(inode, iocb->ki_pos + ret) ?: ret;
	if (ret > 0 && iocb->ki_pos > i_size_read(inode))
		ret = hammer2_zero_tail(inode, i_size_read(inode)) ?: ret;
	if (ret > 0)
		ret = __generic_file_write_iter(iocb, from);
	if (ret > 0)
		hammer2_save_wrote(ip, iocb->ki_pos - ret, ret);	/* Linux */
	inode_unlock(inode);
	if (ret > 0 && promoted)
		ret = hammer2_fsync_file(iocb->ki_filp, iocb->ki_pos - ret,
		    iocb->ki_pos - 1, NULL) ?: ret;
	else if (ret > 0)
		ret = generic_write_sync(iocb, ret);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
	return (ret);
}

/*
 * Linux: after a folio smaller than its block is dirtied, dirty the rest
 * of what the block takes on the media; first to next is the folio
 * already dirtied.  A block is written whole whatever part of it changed
 * (hammer2_gather_block()), and the reserve judges a write by the bytes
 * dirty in the page cache (hammer2_enospace_dirty()), so the count covers
 * the allocation only when dirty folios cover the block.  A read or a
 * read fault leaves page folios, and a write or a write fault that landed
 * in one counted a page for a block: one byte rewritten in each of 13,568
 * files of 20 KiB that had just been read was accepted on a volume with
 * room for under half of their blocks, as were 16,000 stores through
 * mappings of such files, and the commit that ran out kept none of them.
 *
 * What the block takes is read from the file's size alone: the power of
 * two that holds the block's part of the file, a block at the most, which
 * is what hammer2_calc_physical() makes of ip->meta.size once a size
 * change has reached it.  The caller keeps the size from shrinking: a
 * write and a size change by i_rwsem, a write fault by the mapping's
 * invalidate lock, which a truncation cuts the page cache under
 * (hammer2_vop_setattr()).  Without it a fault that had read the size
 * before a truncation went on to make and dirty folios of a block the
 * file no longer reached.  A read fills such a folio with zeros
 * (hammer2_read_done()), so no byte of the file was at risk; the block's
 * write then had no physical size to write it at.  A write that extends
 * the file beside a fault is met under the folio's lock: a folio made
 * past the old end is zeroed only while it is still past the end.
 *
 * A folio of the block the cache does not hold is read.  With window set
 * the caller holds the invalidate lock and the folios the block lacks are
 * read as one readahead window, a lookup for each run of them, where a
 * read apiece makes one for each folio.  A folio that cannot be read is
 * left clean and the block is counted short by it; the block's write
 * reads the block again and reports a media error there
 * (hammer2_strategy_fill()).  Past the end of the file the folios are
 * zero, as hammer2_zero_tail() leaves them.  The judgment that admitted
 * the operation counted its own bytes, or its folio for a fault, so one
 * operation passes the reserve's mark by less than the block at each end
 * of a write and less than one block for a fault.  No folio is held while
 * another is locked.
 */
static void
hammer2_block_dirty(struct inode *inode, pgoff_t first, pgoff_t next,
    bool window)
{
	const pgoff_t per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	struct address_space *mapping = inode->i_mapping;
	struct folio *folio;
	pgoff_t index, eof, end;
	bool locked;

	index = first & ~(per - 1);
	eof = (i_size_read(inode) + PAGE_SIZE - 1) >> PAGE_SHIFT;
	if (index >= eof)
		return;
	end = index + min_t(pgoff_t, per, roundup_pow_of_two(eof - index));
	HAMMER2_DEBUG_HOLD(hammer2_blockdirty_hold_ms, "block dirty");
	if (window) {
		DEFINE_READAHEAD(ractl, NULL, NULL, mapping, index);

		page_cache_ra_unbounded(&ractl,
		    min(eof, index + per) - index, 0);
	}
	while (index < end) {
		if (index >= first && index < next) {
			index = next;
			continue;
		}
		if (index < eof)
			folio = read_mapping_folio(mapping, index, NULL);
		else
			folio = filemap_grab_folio(mapping, index);
		if (IS_ERR(folio)) {
			index++;
			continue;
		}
		locked = index >= eof;
		if (!locked && !folio_test_dirty(folio)) {
			folio_lock(folio);
			locked = true;
		}
		if (locked && folio->mapping == mapping &&
		    (folio_test_uptodate(folio) ||
		    folio_pos(folio) >= i_size_read(inode))) {
			if (!folio_test_uptodate(folio)) {
				folio_zero_range(folio, 0, folio_size(folio));
				folio_mark_uptodate(folio);
			}
			folio_mark_dirty(folio);
		}
		if (locked)
			folio_unlock(folio);
		index = max(index + 1, folio_next_index(folio));
		folio_put(folio);
	}
}

/*
 * Linux: the block at index of a clean big folio gets a folio of its own, and
 * the kernel splits the rest into the largest folios that fit around it.
 *
 * truncate_inode_pages_range() is the exported call that splits a folio, where
 * its range covers only a part of one, and it zeroes that part.  The range
 * here is empty, so it zeroes nothing.  It begins a page into the block, since
 * one that ended ahead of offset 0 would mean the whole file.  The split goes
 * down to pages in the block, whose folios are then replaced by the copy.
 *
 * It is for a file written at random in small parts.  The kernel counts a
 * dirty folio whole against its limits, so with 2 MiB counted for each 4 KiB
 * the flusher ran without a pause and sent the same blocks again and again.
 *
 * A folio the kernel cannot split, held since it was looked at here, it drops
 * from the cache; it is clean, and is read again.
 */
static bool
hammer2_folio_cut(struct address_space *mapping, pgoff_t index)
{
	const unsigned int per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	const pgoff_t first = index & ~(pgoff_t)(per - 1);
	const loff_t at = ((loff_t)first + 1) << PAGE_SHIFT;
	struct folio *folio, *part;
	unsigned int nofs;
	bool cut = false;

	part = filemap_alloc_folio(mapping_gfp_mask(mapping) | __GFP_NOWARN,
	    HAMMER2_PBUFRADIX - PAGE_SHIFT, NULL);
	if (part == NULL)
		return (false);

	filemap_invalidate_lock(mapping);
	folio = filemap_lock_folio(mapping, first);
	if (IS_ERR(folio))
		goto unlock;
	folio_wait_writeback(folio);
	if (hammer2_folio_big(folio) && folio_test_uptodate(folio) &&
	    !folio_test_dirty(folio)) {
		unmap_mapping_pages(mapping, folio->index,
		    folio_nr_pages(folio), false);
		if (!folio_test_dirty(folio) &&	/* by a mapped store */
		    folio_ref_count(folio) == folio_nr_pages(folio) + 1) {
			memcpy_from_folio(folio_address(part), folio,
			    offset_in_folio(folio, (loff_t)first << PAGE_SHIFT),
			    HAMMER2_PBUFSIZE);
			cut = true;
		}
	}
	folio_unlock(folio);
	folio_put(folio);
	if (!cut)
		goto unlock;
	truncate_inode_pages_range(mapping, at, at - 1);
	/* dirtied since the lock was let go, it is refused here and stays */
	cut = invalidate_inode_pages2_range(mapping, first,
	    first + per - 1) == 0;
	if (cut) {
		folio_mark_uptodate(part);
		nofs = memalloc_nofs_save();
		if (filemap_add_folio(mapping, part, first,
		    mapping_gfp_mask(mapping)) == 0)
			folio_unlock(part);
		memalloc_nofs_restore(nofs);
	}
unlock:
	filemap_invalidate_unlock(mapping);
	folio_put(part);
	return (cut);
}

/*
 * Linux: put block folios in the place of the clean big folio at index, ahead
 * of a store through a mapping, which dirties its folio whole: the kernel
 * says no more than that when the mapping goes.  A write marks the blocks it
 * changes instead (hammer2_folio_dirty()).  True where it was done.
 *
 * The invalidate lock taken here keeps a read or a fault from making a folio
 * in the range: one made after the big one went, then written and let go,
 * would have its bytes replaced by the older ones here.  A folio held by more
 * than the page cache and the fault's own reference stays, since a store
 * made through that hold would be lost with it; it is then dirtied whole.
 */
static bool
hammer2_folio_break(struct address_space *mapping, pgoff_t index)
{
	const unsigned int per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	struct folio *part[1 << (HAMMER2_FOLIORADIX_MAX - HAMMER2_PBUFRADIX)];
	struct folio *folio;
	unsigned int i, got = 0, n, nofs;
	bool copied = false, broken = false;
	pgoff_t first;

	folio = filemap_get_folio(mapping, index);
	if (IS_ERR(folio))
		return (false);
	first = folio->index;
	n = folio_nr_pages(folio) / per;
	if (!hammer2_folio_big(folio) || folio_test_dirty(folio) ||
	    n > ARRAY_SIZE(part))
		n = 0;
	folio_put(folio);
	if (n == 0)
		return (false);

	for (; got < n; got++) {
		part[got] = filemap_alloc_folio(mapping_gfp_mask(mapping) |
		    __GFP_NOWARN, HAMMER2_PBUFRADIX - PAGE_SHIFT, NULL);
		if (part[got] == NULL)
			goto out;
	}

	filemap_invalidate_lock(mapping);
	folio = filemap_lock_folio(mapping, first);
	if (IS_ERR(folio))
		goto unlock;
	folio_wait_writeback(folio);
	if (folio->index == first && folio_nr_pages(folio) == n * per &&
	    folio_test_uptodate(folio) && !folio_test_dirty(folio)) {
		unmap_mapping_pages(mapping, first, n * per, false);
		if (!folio_test_dirty(folio) &&	/* by a mapped store */
		    folio_ref_count(folio) == n * per + 2) {
			for (i = 0; i < n; i++)
				memcpy_from_folio(folio_address(part[i]), folio,
				    (size_t)i << HAMMER2_PBUFRADIX,
				    HAMMER2_PBUFSIZE);
			copied = true;
		}
	}
	folio_unlock(folio);
	folio_put(folio);
	/* dirtied since the lock was let go, it is refused here and stays */
	if (copied && invalidate_inode_pages2_range(mapping, first,
	    first + n * per - 1) == 0) {
		broken = true;
		nofs = memalloc_nofs_save();
		for (i = 0; i < n; i++) {
			folio_mark_uptodate(part[i]);
			if (filemap_add_folio(mapping, part[i], first + i * per,
			    mapping_gfp_mask(mapping)) == 0)
				folio_unlock(part[i]);
		}
		memalloc_nofs_restore(nofs);
	}
unlock:
	filemap_invalidate_unlock(mapping);
out:
	while (got)
		folio_put(part[--got]);
	return (broken);
}

/*
 * Zero the cached tail of the block that holds byte off, from off to the
 * end of the folio, and dirty it so the zeros reach the disk.  This is
 * what nvtruncbuf() and nvextendbuf() do for upstream in the buffer
 * cache: a block is stored whole, so the bytes past a shrunken end stay
 * on the media until something overwrites them, and a later extend would
 * read them back as file data.  Runs outside ip->lock, since the read it
 * may take goes through ->read_folio, which takes that lock shared.
 *
 * Linux: the folio is waited on before it is zeroed.  The mapping is
 * marked stable because the write XOP hashes a whole-block folio itself
 * rather than a copy, so a folio under writeback is one the core is
 * reading: zeroing it here would change bytes the core has already read
 * and is about to either copy to the media or compare against a dedup
 * candidate, and a false match there points the file at another block's
 * content.  read_mapping_folio() takes no FGP_STABLE of its own, so the
 * wait is made here, once, rather than by asking for the folio again.
 */
static int
hammer2_zero_tail(struct inode *inode, loff_t off)
{
	struct folio *folio;
	loff_t pos, bend, end;

	if (off == 0 || (off & HAMMER2_PBUFMASK64) == 0)
		return (0);
	/*
	 * Linux: to the end of the logical block, not of one folio.  Under
	 * memory pressure the block is cached as several smaller folios,
	 * and the media keeps the old bytes past off until the block is
	 * rewritten, so a later extend read them back as file data.  fsx
	 * (xfstests generic/075) found it: a truncate inside a block, then
	 * an extend, read bytes the file no longer held.
	 */
	bend = (off | HAMMER2_PBUFMASK64) + 1;
	for (pos = off; pos < bend; pos = folio_pos(folio) + folio_size(folio)) {
		/*
		 * Only the folio holding off has bytes to keep.  One wholly
		 * past it is zeroed entire, so it is grabbed rather than
		 * read: a read past the end asks the tree for a block a
		 * file held in its inode does not have, and fails EIO
		 * (xfstests generic/438, an extending fallocate).
		 */
		if (pos == off)
			folio = read_mapping_folio(inode->i_mapping,
			    pos >> PAGE_SHIFT, NULL);
		else
			folio = filemap_grab_folio(inode->i_mapping,
			    pos >> PAGE_SHIFT);
		if (IS_ERR(folio))
			return (PTR_ERR(folio));
		if (pos == off)
			folio_lock(folio);
		else if (!folio_test_uptodate(folio)) {
			folio_zero_range(folio, 0, folio_size(folio));
			folio_mark_uptodate(folio);
		}
		/*
		 * The lock is held and the writeback is waited on under it:
		 * a writer that is already in the core's hands cannot be
		 * holding the lock, so no writer can begin while the wait
		 * runs and the zeroing below then lands on a folio nobody
		 * else is reading.
		 */
		folio_wait_stable(folio);
		end = min_t(loff_t, bend - folio_pos(folio), folio_size(folio));
		folio_zero_segment(folio, pos - folio_pos(folio), end);
		hammer2_folio_dirty(folio, pos - folio_pos(folio),
		    end - (pos - folio_pos(folio)));
		folio_unlock(folio);
		folio_put(folio);
	}
	/* Linux: the block's folios before off */
	hammer2_block_dirty(inode, off >> PAGE_SHIFT, off >> PAGE_SHIFT,
	    false);
	return (0);
}

/*
 * Linux: what has to be done before a file's size changes to nsize, called
 * under i_rwsem inside a transaction, so that a refusal changes nothing.
 *
 * A truncation the backend refused is finished first.  Until its blocks are
 * gone the file must not grow over them.
 *
 * A file stored in its inode moves out before it outgrows it, where upstream
 * converts at the new size with the buffer still held.  The page is let go
 * here between the tail's zeroing and the conversion, and a writeback in
 * that gap put the bytes into the inode, which the conversion then cleared:
 * the file read back as zeros with no error.  The bytes now go with the
 * file into its first block, each element moving its own or keeping them
 * (hammer2_strategy_leave_inode()), and the page is no part of it.
 *
 * With two masters one element can leave where the other has no room.  The
 * caller is refused and the flag goes back here.  Each master then holds
 * every byte, one in its inode and one in a block, and a read through both
 * fails, as for any block two masters hold at different tids, until the file
 * is written anew.
 */
static int
hammer2_resize_prepare(struct inode *inode, loff_t nsize)
{
	hammer2_inode_t *ip = VTOI(inode);
	bool outgrow = nsize > HAMMER2_EMBEDDED_BYTES &&
	    (ip->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA);
	int error;

	if (!outgrow && (ip->flags & HAMMER2_INODE_RESIZED) == 0)
		return (0);
	hammer2_inode_lock(ip, 0);
	if (outgrow) {
		hammer2_inode_modify(ip);
		ip->meta.op_flags &= ~HAMMER2_OPFLAG_DIRECTDATA;
	}
	error = hammer2_inode_chain_sync(ip);
	if (error && outgrow)
		ip->meta.op_flags |= HAMMER2_OPFLAG_DIRECTDATA;
	hammer2_inode_unlock(ip);
	return (hammer2_vfs_errno(hammer2_error_to_errno(error)));
}

/*
 * Truncate the file to nsize, which is upstream's hammer2_truncate_file()
 * with the buffer cache part taken out: the caller has already run
 * truncate_setsize() and hammer2_zero_tail() before taking ip->lock,
 * where upstream drops and retakes ip->lock around vtruncbuf() under
 * truncate_lock.  That retake is the reverse of the order every other
 * path takes the two locks in, and lockdep reported it as such on the
 * first truncate here.  What remains records the old and new sizes under
 * RESIZED so the chain sync that follows deletes the data chains past
 * the new end.
 */
static void
hammer2_truncate_file(hammer2_inode_t *ip, hammer2_key_t nsize)
{
	hammer2_mtx_assert_locked(&ip->lock);

	KKASSERT((ip->flags & HAMMER2_INODE_RESIZED) == 0);
	ip->osize = ip->meta.size;
	ip->meta.size = nsize;
	ip->sync_size = min(ip->sync_size, nsize);	/* Linux */
	/* Linux: pages cut unwritten: no more is owed than the file still has */
	hammer2_grown_sent(ip, atomic64_read(&ip->grown) -
	    (s64)(nsize - ip->sync_size));
	atomic_set_int(&ip->flags, HAMMER2_INODE_RESIZED);
	hammer2_inode_modify(ip);
}

/*
 * Extend the file to nsize without writing, which is upstream's
 * hammer2_extend_file() with writing == 0, and with the page cache part
 * taken out as above.  A file that crosses the embedded size has left its
 * inode already (hammer2_resize_prepare()).
 */
static void
hammer2_extend_file(hammer2_inode_t *ip, hammer2_key_t nsize)
{
	hammer2_mtx_assert_locked(&ip->lock);

	KKASSERT((ip->flags & HAMMER2_INODE_RESIZED) == 0);
	hammer2_inode_modify(ip);
	ip->osize = ip->meta.size;
	ip->meta.size = nsize;
}

/*
 * Set attributes, which is upstream's hammer2_setattr() with the
 * permission checks handed to setattr_prepare() and the attribute copy
 * to setattr_copy(), as every Linux filesystem does; what remains is
 * the size change and copying the result into ip->meta so the flush
 * writes it.  The uflags branch is not carried: Linux has no chflags
 * through setattr.  A truncation takes the chain sync before the
 * transaction closes, for the reason upstream gives at its done label.
 */
static int
hammer2_vop_setattr(const struct mnt_idmap *idmap, struct dentry *dentry,
    struct iattr *attr)
{
	struct inode *inode = d_inode(dentry);
	hammer2_inode_t *ip = VTOI(inode);
	struct folio *tail;	/* Linux: read ahead of the cut */
	struct timespec64 ts;
	uint64_t ctime;
	int error, resize;

	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (-EIO);
	if (hammer2_rdonly(inode))
		return (-EROFS);
	error = hammer2_inode_revalidate(inode, 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	/*
	 * Normally disallow setattr if there is no space, unless we
	 * are in emergency mode (might be needed to chflags -R noschg
	 * files prior to removal).
	 */
	hammer2_pfs_memory_wait(ip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if ((ip->pmp->flags & HAMMER2_PMPF_EMERG) == 0 &&
	    hammer2_vfs_enospace(ip, 0, current_cred()) > 1)
		return (-ENOSPC);
	error = setattr_prepare(idmap, dentry, attr);
	if (error)
		return (error);

	/*
	 * Linux: the page cache side of a size change, under the i_rwsem
	 * the VFS holds for the call, before ip->lock.  The order of the
	 * two locks is what keeps the tail zeroing off ip->lock.
	 */
	resize = (attr->ia_valid & ATTR_SIZE) &&
	    attr->ia_size != i_size_read(inode);
	if (resize) {
		if (!S_ISREG(inode->i_mode))
			return (-EINVAL);
		hammer2_trans_init(ip->pmp, 0);
		error = hammer2_resize_prepare(inode, attr->ia_size);
		hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
		if (error)
			return (error);
		if (attr->ia_size < i_size_read(inode)) {
			/*
			 * Linux: the page cache is cut under the mapping's
			 * invalidate lock, as ext4_setattr() cuts its own.
			 * A write fault's hammer2_block_dirty() makes and
			 * dirties the other folios of its block from a size
			 * it read beforehand, and takes the lock shared: it
			 * runs before the cut, which takes its folios, or
			 * after it, where it reads the new size.
			 *
			 * The block the new end falls in is read first, as
			 * xfs_setattr_size() zeroes its tail ahead of its
			 * own size change: hammer2_zero_tail() reads it to
			 * zero it, and a block that cannot be read then
			 * failed the call with the size changed in memory
			 * and not on the media.  It fails here with nothing
			 * changed; past the cut only an allocation can, or a
			 * second read of a block reclaim took in between.
			 */
			if (attr->ia_size & HAMMER2_PBUFMASK64) {
				tail = read_mapping_folio(inode->i_mapping,
				    attr->ia_size >> PAGE_SHIFT, NULL);
				if (IS_ERR(tail))
					return (PTR_ERR(tail));
				folio_put(tail);
			}
			filemap_invalidate_lock(inode->i_mapping);
			truncate_setsize(inode, attr->ia_size);
			error = hammer2_zero_tail(inode, attr->ia_size);
			filemap_invalidate_unlock(inode->i_mapping);
		} else {
			error = hammer2_zero_tail(inode, i_size_read(inode));
			if (error == 0)	/* else grown in memory alone */
				truncate_setsize(inode, attr->ia_size);
		}
		if (error)
			return (error);
		/*
		 * Linux: truncate(2) by path passes ATTR_SIZE alone, and
		 * ftruncate(2) adds the two times, so a size change that
		 * names neither takes them, as xfs_setattr_size() does
		 * (xfstests generic/313).
		 */
		if (!(attr->ia_valid & (ATTR_CTIME | ATTR_MTIME)))
			attr->ia_valid |= ATTR_CTIME | ATTR_MTIME;
	}
	/*
	 * Linux: notify_change() filled ia_ctime, and ia_mtime and ia_atime
	 * where the caller set neither, from the kernel's clock, which runs
	 * ahead of the one hammer2_update_time() reads by the multigrain
	 * floor any other filesystem on the machine raises.  Every stamp the
	 * media takes is read from that one function, so these are too; a
	 * time the caller set is kept.
	 */
	hammer2_update_time(&ctime);
	hammer2_time_to_timespec(ctime, &ts);
	attr->ia_ctime = ts;
	if ((attr->ia_valid & (ATTR_MTIME | ATTR_MTIME_SET)) == ATTR_MTIME)
		attr->ia_mtime = ts;
	if ((attr->ia_valid & (ATTR_ATIME | ATTR_ATIME_SET)) == ATTR_ATIME)
		attr->ia_atime = ts;

	hammer2_trans_init(ip->pmp, 0);
	hammer2_inode_lock(ip, 0);

	if (resize) {
		if (attr->ia_size < ip->meta.size) {
			hammer2_mtx_ex(&ip->truncate_lock);
			hammer2_truncate_file(ip, attr->ia_size);
			hammer2_mtx_unlock(&ip->truncate_lock);
		} else {
			hammer2_extend_file(ip, attr->ia_size);
		}
	}

	setattr_copy(idmap, inode, attr);
	hammer2_inode_modify(ip);
	if (attr->ia_valid & ATTR_MODE)
		ip->meta.mode = inode->i_mode & 07777;
	if (attr->ia_valid & ATTR_UID)
		hammer2_guid_to_uuid(&ip->meta.uid, i_uid_read(inode));
	if (attr->ia_valid & ATTR_GID)
		hammer2_guid_to_uuid(&ip->meta.gid, i_gid_read(inode));
	if (attr->ia_valid & ATTR_ATIME) {
		ts = inode_get_atime(inode);
		ip->meta.atime = hammer2_timespec_to_time(&ts);
	}
	if (attr->ia_valid & ATTR_MTIME) {
		ts = inode_get_mtime(inode);
		ip->meta.mtime = hammer2_timespec_to_time(&ts);
	}
	ts = inode_get_ctime(inode);
	ip->meta.ctime = hammer2_timespec_to_time(&ts);

	/*
	 * Linux: a refusal is told here.  The size has changed in memory and
	 * the blocks are owed to the next sync, which tells it again.
	 */
	if (ip->flags & HAMMER2_INODE_RESIZED)
		error = hammer2_vfs_errno(hammer2_error_to_errno(
		    hammer2_inode_chain_sync(ip)));
	hammer2_inode_unlock(ip);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
	return (error);
}

/*
 * Linux: the leader waits for the savers of the last commit, which come back
 * with their next save as soon as it has let them go.  Without it those that
 * waited behind that commit run the next one while the others write, and the
 * two halves take turns: each of eight programs waited for two commits a save.
 * As many tickets as that commit had are waited for, and no longer than it
 * took, as jbd2_journal_stop() has it.  Programs that do something else between
 * their saves do not come: unless two in three waits succeed, more and more
 * commits go without.  One saver waits for nobody.
 */
#define HAMMER2_GATHER_MAX	NSEC_PER_MSEC
#define HAMMER2_GATHER_MISSES	14

static void
hammer2_fsync_gather(hammer2_pfs_t *pmp)
{
	uint64_t now, expect = pmp->fsync_expect;
	bool came;

	if (atomic64_read(&pmp->fsync_ticket) >= expect)
		return;
	if (pmp->fsync_skip) {
		--pmp->fsync_skip;
		return;
	}
	now = ktime_get_ns();
	if (now >= pmp->fsync_until)
		return;
	WRITE_ONCE(pmp->fsync_gather, expect);
	smp_mb();	/* a saver draws its ticket, and then reads this */
	wait_event_hrtimeout(pmp->fsync_fill,
	    atomic64_read(&pmp->fsync_ticket) >= expect,
	    ns_to_ktime(pmp->fsync_until - now));
	WRITE_ONCE(pmp->fsync_gather, 0);
	came = atomic64_read(&pmp->fsync_ticket) >= expect;
	if (came && pmp->fsync_missed) {
		--pmp->fsync_missed;
	} else if (!came) {
		pmp->fsync_missed = min(pmp->fsync_missed + 2,
		    HAMMER2_GATHER_MISSES);
		pmp->fsync_skip = 1U << pmp->fsync_missed / 2;
	}
#if defined(HAMMER2_LOCKDEBUG)
	++hammer2_gathers[!came];
#endif
}

/*
 * Linux: the commit fsync(2) runs, shared between concurrent callers.  A
 * caller takes a ticket once its own data is written and its inode queued,
 * and the same step joins the next commit, which the first to join leads.
 * The leader waits for the running commit, closes its own to newcomers and
 * runs the sync: every ticket up to then belongs to an inode queued and
 * marked before the sync began, so the sync commits it.
 * Without this each fsync ran its own sync behind the others, and sixteen
 * writers committed no faster than one.  The others sleep until their
 * commit has ended, on a queue the callers of the one after it do not
 * use.  On one queue the end of each commit woke 32 savers under the
 * queue's lock, which those it had not covered took again to sleep and
 * the newcomers waited for: half the time of the CPUs.  The next leader is
 * woken first.  XFS keeps a queue for each log buffer to the same end
 * (xlog_wait_on_iclog()).  A commit that returns an error
 * covers nothing, so its callers join the next; the PFS sync returns
 * none of its flushes' errors, which reach a covered caller through the
 * PFS's error sequence.  Returns the VFS's negative errno, with *ticketp,
 * when not NULL, the ticket this call took.
 *
 * Without HAMMER2_COMMIT_ALL the caller has marked what it wants
 * (hammer2_sync_mark()), and the commit leaves every other changed inode on
 * the sideq.  A directory's fsync wants everything: ext4 and XFS keep a move
 * made below it or beside it, which shares no inode with it, and so did this
 * port while every commit was whole (xfstests generic/335).  One ticket that
 * wants everything makes the commit that covers it a whole one, and so does a
 * PFS hammer2_sync_whole() names.
 *
 * HAMMER2_COMMIT_HINT is of an fsync(2) with something to commit.  On a lease
 * holder it waits for a replica as well, and the replica is asked as the
 * ticket is taken: its snapshot is requested while this commit runs, and
 * waits for it.  Asked after the commit, the request's way here and back came
 * on top.  A hint another ticket sent since covers this one.
 */
int
hammer2_fsync_commit(hammer2_pfs_t *pmp, int how, uint64_t *ticketp)
{
	hammer2_dev_t *hmp;
	uint64_t ticket = 0, covered, before, began, now;
	unsigned int commit;
	int error = 0, hint = 0, all, leader;

	might_lock(&pmp->fsync_lock);
	for (;;) {
		hammer2_spin_ex(&pmp->fsync_spin);
		if (ticket == 0) {
			ticket = atomic64_inc_return(&pmp->fsync_ticket);
			if (ticket == READ_ONCE(pmp->fsync_gather))
				wake_up(&pmp->fsync_fill);
			hint = how & HAMMER2_COMMIT_HINT;
			if (hint)
				WRITE_ONCE(pmp->fsync_last, jiffies);
		}
		pmp->fsync_all |= how & HAMMER2_COMMIT_ALL;
		commit = pmp->fsync_next;
		leader = !pmp->fsync_led;
		pmp->fsync_led = 1;
		hammer2_spin_unex(&pmp->fsync_spin);
		hmp = hint ? hammer2_pfs_first_bdev(pmp) : NULL;
		if (hmp)	/* hammer2_write_room() */
			WRITE_ONCE(hmp->fsync_last, jiffies);
		if (hint && READ_ONCE(pmp->lease_holder) &&
		    READ_ONCE(pmp->lease_need) &&
		    READ_ONCE(pmp->lease_hinted) < ticket)
			hammer2_lease_hint(pmp);
		hint = 0;
		if (leader)
			break;
		wait_event(pmp->fsync_wq[commit & 1],
		    hammer2_fsync_ended(pmp, commit));
		if (atomic64_read(&pmp->fsync_done) >= ticket)
			goto done;
	}

	wait_event(pmp->fsync_lead, hammer2_fsync_ended(pmp, commit - 1));
	hammer2_fsync_gather(pmp);
	hammer2_lk_ex(&pmp->fsync_lock);
	began = ktime_get_ns();
	before = atomic64_read(&pmp->fsync_done);
	hammer2_spin_ex(&pmp->fsync_spin);
	covered = atomic64_read(&pmp->fsync_ticket);
	all = pmp->fsync_all;
	pmp->fsync_all = 0;
	pmp->fsync_led = 0;
	++pmp->fsync_next;
	hammer2_spin_unex(&pmp->fsync_spin);

	if (!hammer2_pfs_in_error(pmp))
		error = hammer2_vfs_errno(hammer2_vfs_sync_pmp(pmp,
		    all ? MNT_WAIT : MNT_MARKED));
	if (error == 0)
		error = hammer2_vfs_sync_devs(pmp);
	if (hammer2_pfs_in_error(pmp))
		error = -EIO;
	if (error == 0)
		atomic64_set(&pmp->fsync_done, covered);
	hammer2_lk_unlock(&pmp->fsync_lock);
	now = ktime_get_ns();
	pmp->fsync_until = now + min_t(uint64_t, now - began,
	    HAMMER2_GATHER_MAX);
	pmp->fsync_expect = atomic64_read(&pmp->fsync_ticket) +
	    covered - before;
	smp_store_release(&pmp->fsync_ended, commit); /* hammer2_fsync_ended() */
	wake_up(&pmp->fsync_lead);
	wake_up_all(&pmp->fsync_wq[commit & 1]);
done:
	if (ticketp)
		*ticketp = ticket;
	return (error);
}

/*
 * fsync, which is upstream's hammer2_fsync(): write the file's dirty
 * data first, so the strategy XOPs have assigned its blocks, then sync
 * the inode's meta-data if it changed and flush the chains under it.
 * vop_stdfsync() is file_write_and_wait_range() here.  As upstream says,
 * this is not a flush transaction; the inode stays on the sideq and the
 * syncer carries it to the volume root.
 *
 * Linux: and then this commits the file, because fsync(2) on Linux means
 * the file survives a crash once the call returns, and upstream's flush
 * leaves the inode unreachable from the volume header until the next
 * sync.  xfstests' dm-flakey tests read it, losing state fsync had
 * acknowledged.  DragonFly 6.4.2 loses an fsync'ed file across a power
 * cut the same way, and its comment above says so; the BSD ports carry
 * upstream's body unchanged.  The commit is the one ->sync_fs runs, the
 * PFS sync and then the devices, shared by concurrent callers in
 * hammer2_fsync_commit(), so its cost is a sync's.  All of it, upstream's
 * flush too, is a filesystem-internal write held off by a freeze, since
 * hammer2_freeze_fs() stops only the syncer and a freeze's sync does not
 * wait for a normal transaction.  A commit's error is the PFS's
 * (hammer2_sync_error()); each descriptor reads it once here, on a cursor
 * of its own, and once more from syncfs(2), whose cursor this leaves alone.
 * A flush that fails here is recorded the way the sync records one, so a
 * later syncfs(2) reports it: nothing else would, since
 * hammer2_inode_chain_sync() clears the inode's flags before it runs and
 * is not run again until the inode changes.  The two calls return the core's
 * codes, which upstream's VFS takes as they are; HAMMER2_ERROR_EIO is 1,
 * and negated alone it left as EPERM.
 *
 * Linux: this is the vop's body, with *ticketp the commit's ticket or 0,
 * and NULL from a caller that waits for no replica and so asks none;
 * hammer2_vop_fsync() below waits on it, the write path's promotion
 * under twice the reserve does not.
 */
static int
hammer2_fsync_file(struct file *file, loff_t start, loff_t end,
    uint64_t *ticketp)
{
	struct inode *inode = file_inode(file);
	struct super_block *sb = inode->i_sb;	/* Linux */
	hammer2_inode_t *ip = VTOI(inode);
	errseq_t since;				/* Linux */
	int error1 = 0, error2, how;
	s64 gen = 0;				/* Linux */

	if (ticketp)
		*ticketp = 0;			/* Linux */
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (-EIO);
	if (ip->pmp->rdonly)
		return (0);
	sb_start_intwrite(sb);	/* Linux */
	if (ip->pmp->savelog) {
		/* an error that waits for this descriptor is told below */
		if (filemap_check_wb_err(inode->i_mapping,
		    READ_ONCE(file->f_wb_err)) == 0 &&
		    errseq_check(&ip->pmp->fsync_err, (errseq_t)(unsigned long)
		    READ_ONCE(file->private_data)) == 0 &&
		    hammer2_savelog_fsync(inode)) {
			sb_end_intwrite(sb);
			return (0);
		}
		/* the whole file, or its next save is a commit again */
		start = 0;
		end = LLONG_MAX;
		gen = atomic64_read(&ip->save_gen);
	}
	hammer2_trans_init(ip->pmp, 0);

	/* Linux: the blocks are named; the commit waits for the device */
	error1 = hammer2_inode_writeback(inode, start, end);
	/* one that has to wait for another's commit waits for its data first */
	if (!hammer2_fsync_ended(ip->pmp, READ_ONCE(ip->pmp->fsync_next) - 1))
		filemap_fdatawait_range_keep_errors(inode->i_mapping, start,
		    end);
	error2 = file_check_and_advance_wb_err(file);
	if (error1 == 0)
		error1 = error2;

	hammer2_inode_lock(ip, 0);
	/*
	 * Linux: the commit below takes the inodes on the sideq and passes
	 * over the rest.  Pages this call found clean may have been written
	 * by a writeback still running, which queues the inode at its end.
	 */
	hammer2_inode_delayed_sideq(ip);
	/*
	 * Linux: that commit syncs and flushes the inode itself, and tells a
	 * failure to this file the same way.  Only while another one runs,
	 * which this call could but wait for, is it done here, beside it.
	 */
	if (!hammer2_fsync_ended(ip->pmp,
	    READ_ONCE(ip->pmp->fsync_next) - 1) ||
	    READ_ONCE(ip->pmp->fsync_gather)) {
		if (error1 == 0 && (ip->flags &
		    (HAMMER2_INODE_RESIZED | HAMMER2_INODE_MODIFIED)))
			error1 = hammer2_sync_error(ip->pmp, ip,
			    hammer2_inode_chain_sync(ip));
		error2 = hammer2_sync_error(ip->pmp, ip,
		    hammer2_inode_chain_flush(ip, HAMMER2_XOP_INODE_STOP));
		if (error2)
			error1 = error2;
	}
	hammer2_inode_unlock(ip);
	hammer2_trans_done(ip->pmp, 0);
	/*
	 * Linux: vfsync() wrote the vnode's buffers to the device and
	 * waited; the strategy XOPs above left them in the device's page
	 * cache.  Write them through now, and give a device's error to
	 * this file's mapping, so every descriptor on it reads it once,
	 * the way file_write_and_wait_range() above reports the mapping's
	 * own.  Both cursors advance on every return, so a failure this
	 * call reports is not reported to this descriptor again.
	 */
	if (error1 == 0) {
		WRITE_ONCE(ip->fsynced, jiffies | 1);
		how = S_ISDIR(inode->i_mode) ? HAMMER2_COMMIT_ALL : 0;
		if (hammer2_sync_mark(ip->pmp, ip, 0) && ticketp)
			how |= HAMMER2_COMMIT_HINT;	/* Linux */
		error1 = hammer2_fsync_commit(ip->pmp, how, ticketp);
		if (error1)
			mapping_set_error(inode->i_mapping, error1);
	}
	filemap_fdatawait_range_keep_errors(inode->i_mapping, start, end);
	error2 = file_check_and_advance_wb_err(file);
	if (error1 == 0)
		error1 = error2;
	spin_lock(&file->f_lock);
	since = (errseq_t)(unsigned long)file->private_data;
	error2 = errseq_check_and_advance(&ip->pmp->fsync_err, &since);
	file->private_data = (void *)(unsigned long)since;
	spin_unlock(&file->f_lock);
	if (error1 == 0)
		error1 = error2;
	if (error1 == 0)	/* Linux */
		hammer2_save_committed(ip, gen);
	sb_end_intwrite(sb);	/* Linux */
	return (error1);
}

/*
 * Linux: a lease holder's commit counts once a replica holds it
 * (doc/LEASE_PROTOCOL_DESIGN.md, section 6), waited for outside
 * the freeze's count so a freeze never waits out the bound.
 */
static int
hammer2_vop_fsync(struct file *file, loff_t start, loff_t end,
    int datasync __maybe_unused)
{
	uint64_t ticket;
	int error;

	error = hammer2_fsync_file(file, start, end, &ticket);
	if (error == 0 && ticket)
		error = hammer2_lease_ack_wait(VTOI(file_inode(file))->pmp,
		    ticket);
	return (error);
}

/*
 * Linux: without ->mmap_prepare a file on this filesystem cannot be
 * mapped, and so cannot be executed: the ELF loader maps the segments it
 * is given and the mapping is what fails, which surfaces as ENOEXEC on a
 * binary whose bytes read back byte for byte correct.  Measured before
 * this line existed: /bin/true copied onto a HAMMER2 volume compared
 * identical with cmp and refused to run, while the same file copied off
 * it onto tmpfs ran.  Shared libraries were the same defect and are
 * measured too: the loader run out of a volume, given a library path
 * into it, maps every library from HAMMER2 and exits 0.
 *
 * generic_file_mmap_prepare() wants ->read_folio, which the mapping has,
 * and installs generic_file_vm_ops, whose write fault dirties a folio
 * that filemap_fault() has already brought uptodate through that same
 * ->read_folio and leaves ->writepages to write it.  That is what ext2,
 * fat, jfs and hpfs use unchanged.  ext4 and xfs do not: they wrap it to
 * install a ->page_mkwrite of their own, which reserves space while the
 * faulting thread can still be told the answer.  Here the allocation
 * happens in the strategy XOP at writeback, so a mapping dirtied on a
 * full volume failed where nothing was left to report it to, until the
 * write fault below learned to refuse.  ->mmap_prepare rather than ->mmap because the kernel of
 * record takes either and the in-tree filesystems have moved; fs.h warns
 * when a table sets both.
 */
/*
 * Linux: the write fault asks the reserve check the write entry asks,
 * with the folio it is about to dirty as the size, and answers a
 * refusal with SIGBUS as ext4 does when it cannot allocate at the
 * fault.  The freemap cannot reserve at fault time; what it can do is
 * refuse, and a mapped write on a full volume was accepted, synced and
 * read back with nothing asked while write(2) beside it was refused,
 * so a mapping could take the whole reserve the flush needs.  Any
 * other cgroup's dirty pages are counted as the write entry counts
 * them.  Each verdict is printed for the debug log with the folio size,
 * the dirty count it was judged on, and the free count and reserve as
 * the check left them cached; only another caller at a later tick can
 * move those two before the print reads them.
 */
static vm_fault_t
hammer2_page_mkwrite(struct vm_fault *vmf)
{
	struct inode *inode = file_inode(vmf->vma->vm_file);
	hammer2_inode_t *ip = VTOI(inode);
	struct folio *folio = page_folio(vmf->page);
	loff_t bytes, dirty;
	vm_fault_t fault;
	int r;

	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (VM_FAULT_SIGBUS);
	if (hammer2_rdonly(inode))
		return (VM_FAULT_SIGBUS);
	hammer2_pfs_memory_wait(ip->pmp);	/* Linux: hammer2_vfs_modifying() */
	if (hammer2_folio_big(folio)) {
		/*
		 * Linux: a store dirties its folio whole, so a file stored
		 * into through a mapping is cached a block to a folio from
		 * here on, and the big one the fault holds is broken.
		 */
		hammer2_mapping_lower_folios(inode->i_mapping,
		    HAMMER2_PBUFRADIX);
		if (hammer2_folio_break(inode->i_mapping, vmf->pgoff))
			return (VM_FAULT_NOPAGE);
	}
	bytes = folio_size(folio);
	r = hammer2_enospace_dirty(ip, inode, bytes, &dirty);
	pr_debug("hammer2: fault %s %lld bytes on the dirty count %lld, %lld free, reserve %lld\n",
	    r > 1 ? "refuses" : "admits", (long long)bytes, (long long)dirty,
	    (long long)ip->pmp->free_nominal,
	    (long long)ip->pmp->free_reserved);
	if (r > 1)
		return (VM_FAULT_SIGBUS);
	WRITE_ONCE(ip->pieces, jiffies | 1);	/* hammer2_inode_pieces() */
	if (bytes < HAMMER2_PBUFSIZE && !folio_test_dirty(folio)) {
		/*
		 * Linux: under the fault's own freeze hold, and under the
		 * invalidate lock a truncation cuts the page cache under,
		 * which keeps the size from shrinking beneath it;
		 * ext4_page_mkwrite() takes the two in this order.
		 */
		sb_start_pagefault(inode->i_sb);
		filemap_invalidate_lock_shared(inode->i_mapping);
		hammer2_block_dirty(inode, folio->index,
		    folio_next_index(folio), true);
		filemap_invalidate_unlock_shared(inode->i_mapping);
		sb_end_pagefault(inode->i_sb);
	}
	fault = filemap_page_mkwrite(vmf);
	hammer2_save_changed(ip, true);
	return (fault);
}

/* Linux: a mapping with no data: its file's number or its PFS's term is lost. */
static int
hammer2_file_gone(struct file *file)
{
	hammer2_inode_t *ip = VTOI(file_inode(file));

	return ((READ_ONCE(ip->flags) & HAMMER2_INODE_STALE) ||
	    hammer2_lease_down(ip->pmp));
}

/*
 * Linux: a mapping a lease holder made before its bound passed faults
 * nothing in after it, cached or not (decision C: a cut-off holder never
 * serves its data as current).  A page the process already has mapped
 * stays readable until it unmaps, as on ext4 and XFS after a shutdown,
 * whose fault path is filemap_fault() unguarded.  map_pages is fault-
 * around, which maps cached folios without calling ->fault.
 */
static vm_fault_t
hammer2_filemap_fault(struct vm_fault *vmf)
{
	if (hammer2_file_gone(vmf->vma->vm_file))
		return (VM_FAULT_SIGBUS);
	if (hammer2_fault_window(vmf))
		return (VM_FAULT_MAJOR | VM_FAULT_RETRY);
	return (filemap_fault(vmf));
}

/*
 * The range asked for is 64 KiB, one folio here.  What the page cache holds
 * of the page table's whole range is mapped instead, 2 MiB on x86, which is
 * what a file system with folios that large maps in one fault.  Nothing is
 * read for it, and a mapping advised MADV_RANDOM keeps the kernel's range.
 */
static vm_fault_t
hammer2_filemap_map_pages(struct vm_fault *vmf, pgoff_t start, pgoff_t end)
{
	struct vm_area_struct *vma = vmf->vma;
	pgoff_t pte_off = pte_index(vmf->address);

	if (hammer2_file_gone(vma->vm_file))
		return (0);
	if (!(vma->vm_flags & VM_RAND_READ)) {
		start = vmf->pgoff - min(pte_off,
		    vmf->pgoff - vma_start_pgoff(vma));
		end = min(vmf->pgoff + (PTRS_PER_PTE - 1 - pte_off),
		    vma_start_pgoff(vma) + vma_pages(vma) - 1);
	}
	return (filemap_map_pages(vmf, start, end));
}

/*
 * The mapping is among the file's now, so a pass from here on finds it
 * (hammer2_mapped_refresh()), and one since the file was read below is asked
 * about again.
 */
static int
hammer2_file_mapped(unsigned long start, unsigned long end, pgoff_t pgoff,
    const struct file *file, void **vm_private_data)
{
	hammer2_pfs_t *pmp = VTOI(file_inode(file))->pmp;

	if (!READ_ONCE(pmp->cache_anymap))
		WRITE_ONCE(pmp->cache_anymap, 1);
	smp_mb();	/* the mapping and its mark, then the generation */
	return (hammer2_vfs_errno(hammer2_inode_revalidate(file_inode(file),
	    0)));
}

static const struct vm_operations_struct hammer2_file_vm_ops = {
	.mapped		= hammer2_file_mapped,		/* Linux */
	.fault		= hammer2_filemap_fault,	/* Linux */
	.map_pages	= hammer2_filemap_map_pages,	/* Linux */
	.page_mkwrite	= hammer2_page_mkwrite,
};

static int
hammer2_file_mmap_prepare(struct vm_area_desc *desc)
{
	int error;

	if (hammer2_lease_down(VTOI(file_inode(desc->file))->pmp))
		return (-EIO);	/* a lease holder past its bound */
	error = hammer2_inode_revalidate(file_inode(desc->file), 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	error = generic_file_mmap_prepare(desc);
	if (error)
		return (error);
	desc->vm_ops = &hammer2_file_vm_ops;
	return (0);
}

/*
 * One logical block's physical offset, through the carried bmap XOP.
 *
 * This is upstream's hammer2_bmap_impl() with the parts a Linux ->bmap
 * and ->llseek need and no vnode buffer object to hand back.  The XOP
 * reports ENOENT for an offset no chain covers, which is a hole: the
 * read path takes the same answer at the same place and zeroes the
 * folio rather than failing, so a hole is reported here as a hole and
 * never as an error.
 *
 * Returns 0 and sets *poff, or an errno.  The errno is POSITIVE, which
 * is this module's convention inside the core: hammer2_error_to_errno()
 * returns positive values and the VFS entry points negate them.  ENOENT
 * means the block is a hole.  Getting the sign wrong is silent, since a
 * positive ENOENT compared against a negative one is never equal, and
 * the caller then takes the errno for a file position.
 *
 * The XOP's offset is whichever element ran last, which may lack the block
 * or hold an older one, so the address is the focus's own, the chain the
 * quorum check chose.  A block only a remote element holds has no address
 * on this host: with a remote focus the address is a local element's the
 * check matched to it, and is otherwise HAMMER2_BMAP_UNKNOWN, never an
 * invented one.
 */
#define HAMMER2_BMAP_UNKNOWN	((hammer2_off_t)-1)	/* Linux */

static hammer2_off_t
hammer2_bmap_offset(hammer2_cluster_t *cluster, hammer2_off_t none) /* Linux */
{
	hammer2_chain_t *chain;
	int i;

	if (cluster->focus == NULL)
		return (none);
	/* a piece of a block says nothing of the rest */
	if (cluster->focus->bref.type == HAMMER2_BREF_TYPE_DATA &&
	    cluster->focus->bref.keybits < HAMMER2_PBUFRADIX)
		return (HAMMER2_BMAP_UNKNOWN);
	if (!hammer2_dev_is_conn(cluster->focus->hmp))
		return (cluster->focus->bref.data_off);
	for (i = 0; i < cluster->nchains; ++i) {
		chain = cluster->array[i].chain;
		if (chain && chain->error == 0 &&
		    !hammer2_dev_is_conn(chain->hmp) &&
		    (cluster->array[i].flags & HAMMER2_CITEM_INVALID) == 0)
			return (chain->bref.data_off);
	}
	return (HAMMER2_BMAP_UNKNOWN);
}

static int
hammer2_bmap_lbn(struct inode *inode, sector_t lbn, hammer2_off_t *poff)
{
	hammer2_inode_t *ip = VTOI(inode);
	hammer2_xop_bmap_t *xop;
	bool guarded = false;
	int cerror;

again:
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	if (guarded)
		down_read(&ip->xop_sem);
	xop = hammer2_xop_alloc(ip, 0);
	xop->lbn = lbn;
	hammer2_xop_start(&xop->head, &hammer2_bmap_desc);
	cerror = hammer2_xop_collect(&xop->head, 0);
	if (cerror == 0)
		*poff = hammer2_bmap_offset(&xop->head.cluster, xop->offset);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	if (guarded)
		up_read(&ip->xop_sem);
	hammer2_inode_unlock(ip);
	/* a change beside the call: once more under the order (hammer2.h) */
	if (cerror == HAMMER2_ERROR_EDEADLK && !guarded) {
		guarded = true;
		HAMMER2_XOP_RERUN();
		goto again;
	}

	return (hammer2_error_to_errno(cerror));
}

/*
 * Linux: the seek's and the map's answer from hammer2_xop_scanall(), for a
 * cluster hammer2_xop_seek() does not walk, one with a remote element,
 * which has no blockref array on this host, and for a range on which
 * several voting elements' walks disagree (hammer2_seek_vote()), where
 * the scan's collect decides key by key.  The scan feeds every chain in
 * its range before the frontend's first collect
 * (hammer2_xop_start_except()), so it runs over a chunk of key space at a
 * time and stops at the first chunk that holds the
 * answer.  A chunk that held no data doubles up to HAMMER2_SEEK_HOLE_MAX,
 * since an empty range costs one lookup however large; one that held data
 * doubles only up to HAMMER2_SEEK_DATA_MAX, since each of its blocks costs
 * a chain.
 *
 * On two voting elements the quorum is both, so the first block the walks
 * differ on is held by one alone or by the two at two tids, which the
 * collect fails (hammer2_cluster_check()), and a call that falls back ends
 * there with EIO: SEEK_HOLE and the map inside the batch that disagreed,
 * SEEK_DATA after crossing the holes before the block, which cost a lookup
 * per chunk and no chain.  A hole the scan reaches first is the answer.
 * On three or more a block a quorum holds at one tid is data and one a
 * quorum lacks is a hole while the slots differ, so the scan runs on key
 * by key, and a run only a minority hold costs it a chain per block.  A
 * writer beside a two-master SEEK_HOLE loop has waited 1.68 to 2.09 times
 * the seek's median in each reading at 16 GiB, beside agreeing masters and
 * beside a split whose seeks each read the tree once, and why is not
 * attributed; cluster-quorum.sh holds the writer to three times the
 * seek's rule, a check of its own.  The split's reading is taken on the HAMMER2_LOCKDEBUG
 * module H2_QUORUM_SPLIT needs.
 * DEFER(H2_WIRE_SEEKTIME's 1 GiB SEEK_HOLE above 2.5 s on h2debug-7.4tls, a PFS with a remote element mounted read-write, cluster-quorum.sh's two-master 16 GiB SEEK_HOLE above 50 ms on h2release-7.4tls with or without H2_QUORUM_SPLIT, or a third MASTER in cluster-quorum.sh):
 * a seek request the cluster transport carries would let a remote element
 * walk, and a quorum over the elements' blockref lists would let masters
 * that disagree walk rather than scan.
 */
#define HAMMER2_SEEK_CHUNK	((hammer2_key_t)HAMMER2_XOPFIFO * HAMMER2_PBUFSIZE)
#define HAMMER2_SEEK_DATA_MAX	((hammer2_key_t)1024 * HAMMER2_PBUFSIZE)
#define HAMMER2_SEEK_HOLE_MAX	((hammer2_key_t)1 << 30)

static int
hammer2_seek_scanall(hammer2_inode_t *ip, struct hammer2_seek_req *r)
{
	hammer2_xop_scanall_t *sxop;
	hammer2_blockref_t *bref;
	hammer2_key_t cur = r->key_beg, end, next, chunk = HAMMER2_SEEK_CHUNK;
	hammer2_key_t key0;
	bool held, guarded = false;
	int error, n0;

	r->key = r->key_beg;
	r->found = 0;
	r->n = 0;
	for (;;) {
		cond_resched();
		if (fatal_signal_pending(current))
			return (EINTR);
		end = (r->key_end - cur < chunk) ? r->key_end : cur + chunk - 1;
		held = false;
		key0 = r->key;
		n0 = r->n;
		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		if (guarded)
			down_read(&ip->xop_sem);
		sxop = hammer2_xop_alloc(ip, 0);
		sxop->key_beg = cur;
		sxop->key_end = end;
		sxop->resolve_flags = HAMMER2_RESOLVE_ALWAYS |
		    HAMMER2_RESOLVE_SHARED;
		sxop->lookup_flags = HAMMER2_LOOKUP_NODATA |
		    HAMMER2_LOOKUP_SHARED;
		hammer2_xop_start(&sxop->head, &hammer2_scanall_desc);
		while ((error = hammer2_xop_collect(&sxop->head, 0)) == 0) {
			bref = &sxop->head.cluster.focus->bref;
			if (bref->type != HAMMER2_BREF_TYPE_DATA)
				continue;
			if (bref->keybits > 63) {
				error = HAMMER2_ERROR_BADBREF;
				break;
			}
			held = true;
			next = bref->key + ((hammer2_key_t)1 << bref->keybits);
			if (r->mode == HAMMER2_SEEK_MODE_DATA) {
				r->key = max(bref->key, r->key);
				r->found = 1;
				break;
			}
			if (r->mode == HAMMER2_SEEK_MODE_HOLE) {
				if (bref->key > r->key)
					break;		/* a hole at r->key */
				r->key = next;
				continue;
			}
			if (r->n == r->max)
				break;
			r->v[r->n].key = bref->key;
			r->v[r->n].keybits = bref->keybits;
			r->v[r->n].methods = bref->methods;
			r->v[r->n].poff = hammer2_bmap_offset(&sxop->head.cluster,
			    HAMMER2_BMAP_UNKNOWN);
			++r->n;
			r->key = next;
		}
		if (error == HAMMER2_ERROR_ENOENT)
			error = 0;
		/*
		 * A key the masters disagree on fails the collect at that key,
		 * collect_key past it.  Past r->key, the hole at r->key is
		 * every master's and is the answer; at it, the call fails.
		 */
		if (error == HAMMER2_ERROR_EDEADLK &&
		    r->mode == HAMMER2_SEEK_MODE_HOLE &&
		    sxop->head.collect_key - 1 > r->key)
			error = 0;
		hammer2_xop_retire(&sxop->head, HAMMER2_XOPMASK_VOP);
		if (guarded)
			up_read(&ip->xop_sem);
		hammer2_inode_unlock(ip);
		/*
		 * A change beside the chunk: the chunk once more under the
		 * order (hammer2.h), from its entry state.  Each chunk has a
		 * rerun of its own, so the chunks of a long file under
		 * writeback share no count.
		 */
		if (error == HAMMER2_ERROR_EDEADLK && !guarded) {
			guarded = true;
			HAMMER2_XOP_RERUN();
			r->key = key0;
			r->n = n0;
			continue;
		}
		guarded = false;
		if (error != 0 || r->found || end == r->key_end ||
		    (r->mode == HAMMER2_SEEK_MODE_HOLE && r->key <= end) ||
		    (r->mode == HAMMER2_SEEK_MODE_MAP && r->n == r->max))
			break;
		cur = end + 1;
		if (chunk < (held ? HAMMER2_SEEK_DATA_MAX : HAMMER2_SEEK_HOLE_MAX))
			chunk *= 2;
	}
	return (hammer2_error_to_errno(error));
}

/*
 * Linux: whether hammer2_xop_seek() walks on this PFS: one with no
 * remote element, which has no blockref array on this host.  The test
 * reads every slot of the PFS (hammer2_remote_has_slot()), not only those
 * the XOP runs, so an element joining the inode's cluster under
 * cluster_spin, which the inode lock does not exclude, cannot slip a
 * remote one past it.  The debug build's seek_scanall parameter sends
 * every seek and map to hammer2_seek_scanall(), so a test can compare the
 * two readers on one file; seek_walked counts the tree reads the walk
 * answered, and seek_fellback the reads hammer2_seek_vote() handed to the
 * scan after a first walk: voting elements that disagreed, an element
 * joined since the call began, or a remote slot or seek_scanall appearing
 * between batches; so the test knows which reader each answer came from.
 * seek_agree_break, 1 or 2, breaks the comparison of the elements'
 * answers (hammer2_seek_agree()) for that comparison's control.
 */
#if defined(HAMMER2_LOCKDEBUG)
static unsigned int hammer2_seek_force_scanall;
module_param_named(seek_scanall, hammer2_seek_force_scanall, uint, 0644);
static unsigned int hammer2_seek_walked;
module_param_named(seek_walked, hammer2_seek_walked, uint, 0444);
static unsigned int hammer2_seek_fellback;
module_param_named(seek_fellback, hammer2_seek_fellback, uint, 0444);
static unsigned int hammer2_seek_agree_break;
module_param_named(seek_agree_break, hammer2_seek_agree_break, uint, 0644);
#define HAMMER2_SEEK_COUNT(c)	WRITE_ONCE(c, (c) + 1)
#else
#define HAMMER2_SEEK_COUNT(c)	((void)0)
#endif

static bool
hammer2_seek_walks(hammer2_pfs_t *pmp)
{
#if defined(HAMMER2_LOCKDEBUG)
	if (READ_ONCE(hammer2_seek_force_scanall)) {
		pr_info_once("hammer2: seek scanall forced\n");
		return (false);
	}
#endif
	return (!hammer2_remote_has_slot(pmp));
}

/*
 * Linux: the elements that decide a key, as hammer2_cluster_check() counts
 * them: a MASTER or the SUPROOT.
 */
static int
hammer2_voters(hammer2_pfs_t *pmp, int nchains)
{
	int i, n = 0;

	for (i = 0; i < nchains; ++i)
		switch (pmp->pfs_types[i]) {
		case HAMMER2_PFSTYPE_MASTER:
		case HAMMER2_PFSTYPE_SUPROOT:
			++n;
			break;
		}
	return (n);
}

/*
 * Linux: whether the elements that walked answered alike, block for block:
 * the same answer and the same deciding blocks at the same keybits and
 * modify_tid.  The physical address and the methods are each element's
 * own and are not compared: the compression heuristic is the inode's
 * (ip->comp_heuristic, hammer2_strategy.c), so one element's write of a
 * block can move it before the next element's write of the same block
 * reads it, and two masters can hold one block at one tid compressed and
 * not.  The caller reports one element's address and methods together, as
 * the scan reports its focus's.  Returns the highest-index element that
 * walked, the focus hammer2_cluster_check() would choose among matching
 * masters, or -1 when they differ.  Alike is the quorum's answer at every
 * key: each block in the range is held by every voting element at one
 * tid.  A difference fixes no rule of its own; the caller asks the scan,
 * whose collect decides key by key.
 */
static int
hammer2_seek_agree(struct hammer2_seek_req *rs, int nc)
{
	struct hammer2_seek_req *a, *b;
	int i, j, k = -1;
	unsigned int brk = 0;

#if defined(HAMMER2_LOCKDEBUG)
	brk = READ_ONCE(hammer2_seek_agree_break);
#endif
	for (i = 0; i < nc; ++i) {
		if (!rs[i].walked)
			continue;
		if (k < 0 || brk == 2) {
			if (k < 0)
				k = i;
			if (brk == 2)
				return (k);	/* the control: the first, unread */
			continue;
		}
		a = &rs[k];
		b = &rs[i];
		if (a->key != b->key || a->found != b->found ||
		    a->n != b->n || a->full != b->full)
			return (-1);
		for (j = 0; j < a->n; ++j)
			if (a->v[j].key != b->v[j].key ||
			    a->v[j].keybits != b->v[j].keybits ||
			    (brk != 1 && a->v[j].tid != b->v[j].tid))
				return (-1);
		k = i;
	}
	return (k);
}

/*
 * Linux: the seek's and the map's answer on several voting elements.
 * Each walks into its own request and v, HAMMER2_SEEK_VOTE_REFS blocks at
 * a time, and the frontend compares them (hammer2_seek_agree()): alike,
 * the answer stands, and a SEEK_HOLE whose v filled goes on from its
 * cursor in a new XOP; otherwise the scan answers from the cursor, and for
 * a map only this batch, the next walking again.  The elements walk one
 * after another in this thread (hammer2_xop_start_except()), so a writer
 * waits for the sum of the walks.  nc is the element count v was sized
 * for; an XOP with more, an element joined since, goes to the scan.
 */
#define HAMMER2_SEEK_VOTE_REFS	1024

static int
hammer2_seek_vote(hammer2_inode_t *ip, struct hammer2_seek_req *r, int nc)
{
	struct hammer2_seek_req *rs, r2;
	struct hammer2_fiemap_ref *rv;
	hammer2_xop_seek_t *xop;
	hammer2_key_t cur = r->key_beg;
	int error, i, k, refs;

	rs = kcalloc(nc, sizeof(*rs), GFP_KERNEL);
	/* SEEK_DATA records the one block it answers at */
	refs = (r->mode == HAMMER2_SEEK_MODE_DATA) ? 1 : HAMMER2_SEEK_VOTE_REFS;
	rv = kvmalloc_array((size_t)nc * refs, sizeof(*rv), GFP_KERNEL);
	if (rs == NULL || rv == NULL) {
		kfree(rs);
		kvfree(rv);
		return (hammer2_seek_scanall(ip, r));
	}
	for (;;) {
		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		xop = hammer2_xop_alloc(ip, 0);
		if (xop->head.cluster.nchains > nc ||
		    !hammer2_seek_walks(ip->pmp)) {
			hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
			hammer2_inode_unlock(ip);
			k = -1;
			error = 0;
			break;
		}
		for (i = 0; i < nc; ++i) {
			memset(&rs[i], 0, sizeof(rs[i]));
			rs[i].key_beg = cur;
			rs[i].key_end = r->key_end;
			rs[i].mode = r->mode;
			rs[i].v = rv + (size_t)i * refs;
			rs[i].max = (r->mode == HAMMER2_SEEK_MODE_MAP) ?
			    min(r->max, refs) : refs;
		}
		xop->rs = rs;
		hammer2_xop_start(&xop->head, &hammer2_seek_desc);
		error = hammer2_xop_collect(&xop->head, 0);
		if (error == HAMMER2_ERROR_ENOENT)	/* the walks fed no chain */
			error = 0;
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		hammer2_inode_unlock(ip);
		if (error != 0)
			break;
		k = hammer2_seek_agree(rs, nc);
		if (k < 0 || r->mode != HAMMER2_SEEK_MODE_HOLE || !rs[k].full)
			break;
		HAMMER2_SEEK_COUNT(hammer2_seek_walked);
		cur = rs[k].key;
	}
	if (error == 0 && k >= 0) {
		HAMMER2_SEEK_COUNT(hammer2_seek_walked);
		r->key = rs[k].key;
		r->found = rs[k].found;
		r->n = 0;
		if (r->mode == HAMMER2_SEEK_MODE_MAP) {
			memcpy(r->v, rs[k].v, rs[k].n * sizeof(*r->v));
			r->n = rs[k].n;
		}
	}
	kfree(rs);
	kvfree(rv);
	if (error != 0)
		return (hammer2_error_to_errno(error));
	if (k < 0) {
		HAMMER2_SEEK_COUNT(hammer2_seek_fellback);
		r2 = *r;
		r2.key_beg = cur;
		error = hammer2_seek_scanall(ip, &r2);
		r->key = r2.key;
		r->found = r2.found;
		r->n = r2.n;
	}
	return (error);
}

/*
 * Linux: the blockref tree's answer to a seek or a map (struct
 * hammer2_seek_req): hammer2_xop_seek()'s walk on a cluster of local
 * elements, by this thread and with no operation for one element, through
 * hammer2_seek_vote() where several vote, and hammer2_seek_scanall() for a
 * cluster with a remote element.
 * Returns 0 or a positive errno.
 */
static int
hammer2_seek_tree(struct inode *inode, struct hammer2_seek_req *r)
{
	hammer2_inode_t *ip = VTOI(inode);
	hammer2_xop_seek_t *xop;
	int error, nc;

	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	if (!hammer2_seek_walks(ip->pmp)) {
		hammer2_inode_unlock(ip);
		return (hammer2_seek_scanall(ip, r));
	}
	if (ip->cluster.nchains == 1 && hammer2_voters(ip->pmp, 1)) {
		error = hammer2_seek_element(ip, 0, r);
		hammer2_inode_unlock(ip);
		if (error == 0)
			HAMMER2_SEEK_COUNT(hammer2_seek_walked);
		return (hammer2_error_to_errno(error));
	}
	xop = hammer2_xop_alloc(ip, 0);
	if (hammer2_voters(ip->pmp, xop->head.cluster.nchains) > 1) {
		nc = xop->head.cluster.nchains;
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		hammer2_inode_unlock(ip);
		return (hammer2_seek_vote(ip, r, nc));
	}
	xop->r = *r;
	hammer2_xop_start(&xop->head, &hammer2_seek_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	if (error == HAMMER2_ERROR_ENOENT) {	/* the walk fed no chain */
		HAMMER2_SEEK_COUNT(hammer2_seek_walked);
		*r = xop->r;
		error = 0;
	}
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	hammer2_inode_unlock(ip);

	return (hammer2_error_to_errno(error));
}

/*
 * Linux: whether the page cache can hold data the blockref tree does not: a
 * folio dirty or under writeback, or, on a mapping whose writeback has
 * failed once, any folio at all, since a failed one ends clean.  The error is
 * read last: it is recorded before the folio it is about leaves its tag.
 */
static bool
hammer2_seek_cached(struct address_space *mapping)
{
	return (mapping_tagged(mapping, PAGECACHE_TAG_DIRTY) ||
	    mapping_tagged(mapping, PAGECACHE_TAG_WRITEBACK) ||
	    READ_ONCE(mapping->wb_err) != 0);
}

/*
 * Linux: the first byte in [from, to] held by such a folio, or -1.
 * hammer2_seek_data_hole() says why that order of reading is safe.
 */
static loff_t
hammer2_seek_tagged(struct address_space *mapping, loff_t from, loff_t to)
{
	static const xa_mark_t tags[] = {
	    PAGECACHE_TAG_DIRTY, PAGECACHE_TAG_WRITEBACK
	};
	struct folio_batch fbatch;
	loff_t first = -1, pos;
	pgoff_t index;
	unsigned int n;
	int i;

	for (i = 0; i <= ARRAY_SIZE(tags); ++i) {
		index = from >> PAGE_SHIFT;
		folio_batch_init(&fbatch);
		if (i < ARRAY_SIZE(tags))
			n = filemap_get_folios_tag(mapping, &index,
			    to >> PAGE_SHIFT, tags[i], &fbatch);
		else if (READ_ONCE(mapping->wb_err) != 0)
			n = filemap_get_folios(mapping, &index,
			    to >> PAGE_SHIFT, &fbatch);
		else
			break;
		if (n) {
			pos = max(folio_pos(fbatch.folios[0]), from);
			if (first < 0 || pos < first)
				first = pos;
		}
		folio_batch_release(&fbatch);
	}
	return (first);
}

/*
 * Linux: the end of the run of blocks from (pos) that such folios lie in, or
 * (pos) where its block has none.  A batch is read at a time and not a block:
 * the end of 256 MiB just written took 0.7 ms to find, 5 % of copying them.
 */
static loff_t
hammer2_seek_tagged_end(struct address_space *mapping, loff_t pos, loff_t size,
    unsigned int bsize)
{
	static const xa_mark_t tags[] = {
	    PAGECACHE_TAG_DIRTY, PAGECACHE_TAG_WRITEBACK
	};
	struct folio_batch fbatch;
	loff_t from;
	pgoff_t index;
	unsigned int k;
	int i;

	do {
		from = pos;
		for (i = 0; i <= ARRAY_SIZE(tags) && pos < size; ++i) {
			index = pos >> PAGE_SHIFT;
			folio_batch_init(&fbatch);
			if (i < ARRAY_SIZE(tags))
				filemap_get_folios_tag(mapping, &index,
				    (size - 1) >> PAGE_SHIFT, tags[i], &fbatch);
			else if (READ_ONCE(mapping->wb_err) != 0)
				filemap_get_folios(mapping, &index,
				    (size - 1) >> PAGE_SHIFT, &fbatch);
			for (k = 0; k < folio_batch_count(&fbatch); ++k) {
				if (folio_pos(fbatch.folios[k]) >= pos + bsize)
					break;
				pos = max_t(loff_t, pos, round_up(
				    folio_next_pos(fbatch.folios[k]), bsize));
			}
			folio_batch_release(&fbatch);
		}
		cond_resched();
	} while (pos != from);
	return (pos);
}

/*
 * Linux: the bytes below i_size held by folios tagged dirty or under
 * writeback, each folio counted once.  A file with no such folio costs
 * two tag tests.
 *
 * ponytail: walks every tagged folio, so a stat beside a large dirty file
 * costs one pass over its dirty folios; a per-inode delalloc counter kept
 * by ->dirty_folio and writeback completion, as btrfs keeps one, if that
 * stat shows in a profile.
 */
static u64
hammer2_tagged_bytes(struct inode *inode)
{
	struct address_space *mapping = inode->i_mapping;
	loff_t size = i_size_read(inode);
	struct folio_batch fbatch;
	struct folio *folio;
	pgoff_t index, end;
	u64 bytes = 0;
	int tag, i;

	if (size <= 0)
		return (0);
	end = (size - 1) >> PAGE_SHIFT;
	for (tag = 0; tag < 2; ++tag) {
		xa_mark_t mark = tag ? PAGECACHE_TAG_WRITEBACK :
		    PAGECACHE_TAG_DIRTY;

		if (!mapping_tagged(mapping, mark))
			continue;
		index = 0;
		folio_batch_init(&fbatch);
		while (filemap_get_folios_tag(mapping, &index, end, mark,
		    &fbatch)) {
			for (i = 0; i < folio_batch_count(&fbatch); ++i) {
				folio = fbatch.folios[i];
				/* a redirtied folio under writeback: once */
				if (tag && folio_test_dirty(folio))
					continue;
				bytes += min_t(u64,
				    hammer2_folio_dirty_bytes(folio),
				    size - folio_pos(folio));
			}
			folio_batch_release(&fbatch);
			cond_resched();
		}
	}
	return (bytes);
}

/*
 * Linux: the debug build's hold between a seek's or a map's page cache tag
 * read and its tree read (hammer2_debug_hold()), so a writeback can be
 * completed between the two.
 */
#if defined(HAMMER2_LOCKDEBUG)
static unsigned int hammer2_seek_tag_hold_ms;
module_param_named(seek_tag_hold_ms, hammer2_seek_tag_hold_ms, uint, 0644);
#endif

/*
 * Linux: SEEK_DATA and SEEK_HOLE.  Called and returning with i_rwsem held
 * shared; returns the answer or a negative errno, and leaves the file
 * position to hammer2_llseek().
 *
 * A hole is an offset no block covers, and the bytes past i_size are a
 * hole by definition, so no answer passes i_size.  An offset before the
 * start or at or past the end fails with ENXIO for either whence, as
 * iomap_seek_hole() and iomap_seek_data() fail it.  A file whose data is
 * embedded in its inode (HAMMER2_OPFLAG_DIRECTDATA) has no blockref tree
 * and is data from 0 to i_size.
 *
 * The blockref tree records a block at its writeback, so a block written
 * and not yet written back is held by a folio tagged dirty or under
 * writeback, and such a block is data.  A folio leaves its tags only after
 * its block is in the tree, and i_rwsem keeps write(2) from tagging
 * another, so a tag read made before a tree read sees every block of data
 * the tree read misses.  SEEK_DATA reads the tags first and asks the tree
 * only below the first tagged block.  SEEK_HOLE asks the tree, reads the
 * tags over the hole it found, and accepts a hole only from a tree read
 * made after the tags called that block clean.  Against write(2), a
 * mapping tagged nowhere stays so under i_rwsem, and its tags are not
 * read.
 *
 * A writeback that fails ends with the folio clean and its block not in the
 * tree (hammer2_xop_strategy_write()), while read(2) still returns the cached
 * bytes.  Called a hole, it is a block cp(1) leaves out of its copy without
 * an error, so once a mapping has recorded a writeback error every cached
 * block of it is data, a hole that was read into the cache with them.  The
 * bytes last as long as the folio, as they do for read(2).
 *
 * One case falls outside that.  A write through a shared mapping takes no
 * i_rwsem, so a fault after the tag read can dirty a block the tree then
 * calls a hole; iomap's seek leaves the same window.
 */
static loff_t
hammer2_seek_data_hole(struct file *file, loff_t offset, int whence)
{
	struct inode *inode = file->f_mapping->host;
	struct address_space *mapping = file->f_mapping;
	struct hammer2_seek_req r = { 0 };
	loff_t isize = i_size_read(inode);
	unsigned int bsize = i_blocksize(inode);
	loff_t cur = offset & ~((loff_t)bsize - 1), clean = -1, pos;
	bool tagged;
	int error;

	if (offset < 0 || offset >= isize)
		return (-ENXIO);
	/* Linux: the seek's race control; i_size is read, the tree not yet. */
	HAMMER2_DEBUG_HOLD(hammer2_seek_hold_ms, "seek");
	if (VTOI(inode)->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA)
		return (whence == SEEK_DATA ? offset : isize);

	tagged = hammer2_seek_cached(mapping);
	r.key_end = (hammer2_key_t)isize - 1;
	if (whence == SEEK_DATA) {
		pos = -1;
		if (tagged) {
			pos = hammer2_seek_tagged(mapping, cur, isize - 1);
			if (pos >= 0) {
				pos &= ~((loff_t)bsize - 1);
				if (pos <= cur)
					return (offset);
				r.key_end = (hammer2_key_t)pos - 1;
			}
			HAMMER2_DEBUG_HOLD(hammer2_seek_tag_hold_ms, "seek tag");
		}
		r.mode = HAMMER2_SEEK_MODE_DATA;
		r.key_beg = (hammer2_key_t)cur;
		error = hammer2_seek_tree(inode, &r);
		if (error != 0)
			return (hammer2_vfs_errno(error));
		if (r.found)
			return (max_t(loff_t, (loff_t)r.key, offset));
		return (pos >= 0 ? pos : -ENXIO);
	}

	r.mode = HAMMER2_SEEK_MODE_HOLE;
	for (;;) {
		r.key_beg = (hammer2_key_t)cur;
		error = hammer2_seek_tree(inode, &r);
		if (error != 0)
			return (hammer2_vfs_errno(error));
		if (r.key >= (hammer2_key_t)isize)
			return (isize);
		pos = (loff_t)r.key;
		if (!tagged || pos == clean)
			return (max(pos, offset));
		HAMMER2_DEBUG_HOLD(hammer2_seek_tag_hold_ms, "seek tag");
		pos = hammer2_seek_tagged_end(mapping, pos, isize, bsize);
		if (pos >= isize)
			return (isize);
		clean = cur = pos;
	}
}

/*
 * Linux: lseek(2).  SEEK_DATA and SEEK_HOLE hold i_rwsem shared for the
 * whole seek, as btrfs_file_llseek() holds it, so the size, the tags and
 * the tree are read under one hold, the answer lies within the size the
 * seek read, and a truncate waits for the seek.  Under it the seek takes
 * the inode lock and chain locks, which sit below i_rwsem in the module's
 * order as hammer2_vop_setattr() takes them, and no folio lock.  On a
 * cluster of local elements the tree read is a walk of blockref arrays
 * that makes no chain for a block on the media (hammer2_xop_seek()).  A
 * success sets the file position through vfs_setpos(), as ext4_llseek()
 * ends; a failure leaves it where it was.
 */
static loff_t
hammer2_llseek(struct file *file, loff_t offset, int whence)
{
	struct inode *inode = file->f_mapping->host;
	loff_t maxbytes = inode->i_sb->s_maxbytes;
	loff_t pos;
	int error;

	if (hammer2_lease_down(VTOI(inode)->pmp))
		return (-EIO);	/* a lease holder past its bound, as XFS */
	error = hammer2_inode_revalidate(inode, 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	switch (whence) {
	case SEEK_DATA:
	case SEEK_HOLE:
		break;
	default:
		return (generic_file_llseek_size(file, offset, whence,
		    maxbytes, i_size_read(inode)));
	}
	inode_lock_shared(inode);
	pos = hammer2_seek_data_hole(file, offset, whence);
	inode_unlock_shared(inode);
	if (pos < 0)
		return (pos);
	return (vfs_setpos(file, pos, maxbytes));
}

static sector_t
hammer2_bmap(struct address_space *mapping, sector_t lbn)
{
	hammer2_off_t poff;
	int error;

	error = hammer2_bmap_lbn(mapping->host, lbn, &poff);
	if (error != 0 || poff == HAMMER2_BMAP_UNKNOWN)
		return (0);	/* a hole, an error, or no address on this host */
	/*
	 * Linux: FIBMAP counts in filesystem blocks (bmap() in fs/inode.c),
	 * not sectors.  The first run returned sectors, and filefrag -B read
	 * every block 128 times too far out (xfstests generic/519).
	 */
	return (poff >> mapping->host->i_blkbits);
}

/*
 * Linux: fallocate(2).  No BSD port has this.  FreeBSD, DragonFly and OpenBSD
 * carry no fallocate vop at all, and NetBSD's entries in its vop table are
 * genfs_eopnotsupp, so there is no upstream arrangement to follow and this is
 * marked XXX where it decides something the format did not.
 *
 * WHAT THE FORMAT GIVES.  A write whose block is all zeros does not store
 * that block: hammer2_write_file_core() calls zero_write(), which deletes the
 * chain where one exists.  So a hole and a zeroed range are the same thing on
 * this media, and the only question a mode has to answer is whether the file
 * should also get bigger.
 *
 *   FALLOC_FL_PUNCH_HOLE   deallocate the range.  Zeroing it is exactly that,
 *                          since the block is then not stored.
 *   FALLOC_FL_ZERO_RANGE   the same, and on this format it cannot be
 *                          distinguished from a punch afterwards.
 *   KEEP_SIZE              leave i_size alone, which is what a punch always
 *                          does and what a plain allocate does not.
 *   plain allocate         extend i_size to cover the range; its bytes stay.
 *
 * Preallocation in the sense ext4 means it, blocks reserved and readable as
 * zeros, is what this cannot provide: the media does not hold a zero block,
 * so a preallocated range costs nothing until it is written and reads back as
 * a hole.  That is not a weaker fallocate, it is what the format's block
 * elision makes of one, and it is the reason the range is zeroed here rather
 * than allocated.
 *
 * The zeroing goes through the page cache, which is the path that already
 * turns zeros into chain deletion, under the lock order the size change in
 * ->setattr uses: i_rwsem for the call, the page cache touched before
 * ip->lock, and ->read_folio (which the read of a folio may take) taking
 * ip->lock shared.  The transaction and ip->lock are then taken for the
 * size change alone.
 */
static long
hammer2_fallocate_locked(struct file *file, int mode, loff_t offset,
    loff_t len)
{
	struct inode *inode = file_inode(file);
	hammer2_inode_t *ip = VTOI(inode);
	loff_t end = offset + len;
	loff_t isize = i_size_read(inode);
	bool keep_size = (mode & FALLOC_FL_KEEP_SIZE) != 0;
	int error;

	/*
	 * vfs_fallocate() has already rejected the modes this format does not
	 * carry and checked the range against s_maxbytes, but it hands every
	 * mode it recognizes down, so the refusals below are this port's and
	 * are why they are named rather than left to a default.
	 */
	switch (mode & FALLOC_FL_MODE_MASK) {
	case FALLOC_FL_PUNCH_HOLE:
		/*
		 * A punch is defined to keep the size, and the VFS has already
		 * refused a punch without the flag.
		 */
		break;
	case FALLOC_FL_ZERO_RANGE:
		break;
	case FALLOC_FL_ALLOCATE_RANGE:
		break;
	case FALLOC_FL_COLLAPSE_RANGE:
	case FALLOC_FL_INSERT_RANGE:
		/*
		 * These move data rather than write it, and this port has no
		 * range shift: the blockref tree is keyed by logical offset, so
		 * a shift is a re-key of every chain past the point, which no
		 * upstream port does either.
		 */
		return (-EOPNOTSUPP);
	case FALLOC_FL_UNSHARE_RANGE:
		/*
		 * Every write here is already a copy on write, so there is
		 * nothing shared to unshare, and the mode is a plain allocate:
		 * without KEEP_SIZE it still extends the file, which returning
		 * 0 early skipped (xfstests generic/075 read the size short).
		 */
		break;
	case FALLOC_FL_WRITE_ZEROES:
		/*
		 * The device is not told to write zeroes and the format has no
		 * command for it; a zeroed range is a hole here as above.
		 */
		return (-EOPNOTSUPP);
	default:
		return (-EOPNOTSUPP);
	}

	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (-EIO);
	if (hammer2_rdonly(inode))
		return (-EROFS);
	/*
	 * The same reservation check the write and setattr paths make.  A
	 * punch frees space rather than taking it, so only the modes that can
	 * grow the file are checked.
	 */
	if (!(mode & (FALLOC_FL_PUNCH_HOLE | FALLOC_FL_ZERO_RANGE))) {
		hammer2_pfs_memory_wait(ip->pmp);	/* Linux */
		if (hammer2_vfs_enospace(ip, len, current_cred()) > 1)
			return (-ENOSPC);
	}

	/*
	 * A punch, or a zero range with KEEP_SIZE, past the end finds
	 * nothing to free, and the range is clamped to the end of the file:
	 * the bytes past i_size are a hole already.  A zero range without
	 * KEEP_SIZE extends the file, so its range is not clamped.  The
	 * alignment is not forced, since the page cache can zero a partial
	 * folio and the block elision reads whatever it is given.
	 */
	if ((mode & FALLOC_FL_PUNCH_HOLE) ||
	    ((mode & FALLOC_FL_ZERO_RANGE) && keep_size)) {
		if (offset >= isize)
			return (0);
		if (end > isize)
			end = isize;
	}

	/* An empty range after clamping is nothing to do, not an error. */
	if (end <= offset)
		return (0);

	/*
	 * The size change first, under the transaction and ip->lock, as
	 * ->setattr does it.  A punch and KEEP_SIZE leave the size where it
	 * is; an allocate or a zero range extends to cover the range, and the
	 * extend is what makes the new tail read back as zeros rather than as
	 * the media that was there.
	 *
	 * It runs BEFORE the folios are read.  Reading a folio of a range
	 * past the current size asks the blockref tree for a block the inode
	 * does not have: on a file of size 0 the chain's key is at 0 and the
	 * read is for the block after it, which hammer2_read_folio() refuses
	 * with EIO and a WARN_ONCE.  Measured: fallocate(fd, 0, 0, 131072)
	 * on a new file returned EIO and tripped "chain key 0 above read at
	 * 1000", while the same call on a file whose size was already
	 * 131072 returned 0 with no warning.  xfstests' seek sanity test
	 * calls exactly that to probe for unwritten-extent support and
	 * aborts on it, so this is what made generic/436 fail.
	 */
	if (!keep_size && !(mode & FALLOC_FL_PUNCH_HOLE) && end > isize) {
		/*
		 * RLIMIT_FSIZE and s_maxbytes, which a write meets in
		 * generic_write_checks() and an extending allocate here, as
		 * ext4 and xfs check them (xfstests generic/228).
		 */
		error = inode_newsize_ok(inode, end);
		if (error)
			return (error);
		hammer2_trans_init(ip->pmp, 0);
		error = hammer2_resize_prepare(inode, end);
		hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
		if (error)
			return (error);
		/* As ->setattr does: the old tail block must not reappear. */
		error = hammer2_zero_tail(inode, isize);
		if (error)
			return (error);
		hammer2_trans_init(ip->pmp, 0);
		hammer2_inode_lock(ip, 0);
		hammer2_extend_file(ip, end);
		hammer2_inode_unlock(ip);
		hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
		truncate_setsize(inode, end);
	}

	/*
	 * The page cache side, in folio-sized steps, before ip->lock.  Each
	 * folio is locked, waited on and zeroed the way hammer2_zero_tail()
	 * does, and for the same reason: the write XOP hashes a whole-block
	 * folio itself, so a folio under writeback is one the core is reading
	 * and zeroing it would change bytes it has already read.
	 *
	 * ONLY a punch or a zero range zeroes anything.  A plain allocate is
	 * not a write path: its postcondition is that the range is allocated
	 * and reads back, and the bytes already in it stay.  Zeroing on that
	 * mode destroys them.  Measured: a plain allocate over a written
	 * 200000-byte file left all 200000 bytes zero on this port while
	 * tmpfs and btrfs kept them, and the folio loop was the only thing
	 * that could have written them.  The mode reaches the page cache
	 * only to flush it below.
	 */
	if (mode & (FALLOC_FL_PUNCH_HOLE | FALLOC_FL_ZERO_RANGE)) {
		loff_t pos = offset & ~(loff_t)(PAGE_SIZE - 1);
		struct timespec64 ts;
		uint64_t mtime;

		/*
		 * This is a write, and is bracketed as write_iter brackets one:
		 * the content changes, so the modification time moves as a
		 * write moves it, and the inode is marked modified and queued.
		 * The queueing alone is also hammer2_writepages()'s, for every
		 * dirty folio whatever dirtied it; before it was, a zero range
		 * that extended nothing left the inode on no queue and unmount
		 * scrapped its deletions as unflushed indirect blocks (xfstests
		 * generic/610 read the zeroed bytes back after a remount).
		 */
		hammer2_trans_init(ip->pmp, 0);
		error = 0;
		while (pos < end) {
			struct folio *folio;

			folio = read_mapping_folio(inode->i_mapping,
			    pos >> PAGE_SHIFT, file);
			if (IS_ERR(folio)) {
				error = PTR_ERR(folio);
				break;
			}
			folio_lock(folio);
			folio_wait_stable(folio);
			{
				loff_t zstart = max_t(loff_t, offset,
				    folio_pos(folio));
				loff_t zend = min_t(loff_t, end,
				    folio_pos(folio) + folio_size(folio));

				if (zend > zstart) {
					folio_zero_segment(folio,
					    (size_t)(zstart - folio_pos(folio)),
					    (size_t)(zend - folio_pos(folio)));
					hammer2_folio_dirty(folio,
					    zstart - folio_pos(folio),
					    zend - zstart);
				}
			}
			folio_unlock(folio);
			/*
			 * Advance past the folio just zeroed, not by a page.
			 * read_mapping_folio() returns the folio CONTAINING
			 * the index, and a block folio covers sixteen pages,
			 * so stepping by a page took the same folio sixteen
			 * times.  The work those repeats do is small, the
			 * lookup being a hash probe on a folio already in
			 * the cache and the zeroing of pages already zeroed
			 * a no-op, so the saving is the walk and not a
			 * sixteenth of the work: a 512 MiB punch measured
			 * 0.734 s against 0.579 s, over three runs each, on
			 * the debug kernel of record.  What the step did
			 * wrong was the walk, taking a folio it had already
			 * finished, and the next folio's index is what the
			 * loop actually wants.
			 */
			pos = (loff_t)(folio_next_index(folio)) << PAGE_SHIFT;
			folio_put(folio);
		}
		hammer2_update_time(&mtime);
		hammer2_mtx_ex(&ip->lock);
		hammer2_inode_modify(ip);
		ip->meta.mtime = mtime;
		ip->meta.ctime = mtime;
		/*
		 * The VFS copies, which stat showed stale until a remount,
		 * set under the lock that stored them.
		 */
		hammer2_time_to_timespec(mtime, &ts);
		inode_set_mtime_to_ts(inode, inode_set_ctime_to_ts(inode, ts));
		hammer2_mtx_unlock(&ip->lock);
		hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
		if (error)
			return (error);
	}

	error = filemap_write_and_wait_range(inode->i_mapping, offset,
	    end - 1);
	if (error)
		return (error);
	return (0);
}

/*
 * vfs_fallocate() takes no inode lock, so the call takes i_rwsem itself,
 * as ext4_fallocate() does.  Without it the size the call reads at entry
 * could be overtaken by a write before truncate_setsize() set the size to
 * the end of the range, dropping the written pages past it: a writer
 * extending a file beside a racing allocate lost 575 to 1001 of 2048
 * writes in three runs, where tmpfs lost none.
 */
static long
hammer2_fallocate(struct file *file, int mode, loff_t offset, loff_t len)
{
	struct inode *inode = file_inode(file);
	long error;

	inode_lock(inode);
	error = hammer2_fallocate_locked(file, mode, offset, len);
	inode_unlock(inode);
	return (error);
}

/*
 * Linux: advice is not waited for.  hammer2_readahead() reads a window of
 * one block in its caller, which suits a read or a fault that sleeps on
 * the folio next and does not suit a WILLNEED, whose caller goes on to
 * advise the next range.  Nothing in a readahead_control says which of
 * the two it serves, so the advice is counted on the inode while it runs
 * and a window that finds the count raised takes the worker.  A read of
 * the same file beside it takes the worker too and loses the handoff's
 * few microseconds, nothing else.  posix_fadvise(), readahead() and
 * madvise() all arrive here through vfs_fadvise().
 */
static int
hammer2_fadvise(struct file *file, loff_t offset, loff_t len, int advice)
{
	hammer2_inode_t *ip = VTOI(file_inode(file));
	int error;

	if (advice != POSIX_FADV_WILLNEED)
		return (generic_fadvise(file, offset, len, advice));
	atomic_inc(&ip->willneed);
	error = generic_fadvise(file, offset, len, advice);
	atomic_dec(&ip->willneed);
	return (error);
}

/*
 * Linux: the generic reads, refused on a lease holder past its bound so it
 * never serves cached data as current (doc/CLUSTER_PROTOCOL_DESIGN.md,
 * decision C), as ext4's and XFS's reads are after a shutdown.
 */
static ssize_t
hammer2_file_read_iter(struct kiocb *iocb, struct iov_iter *to)
{
	hammer2_inode_t *ip = VTOI(file_inode(iocb->ki_filp));
	ssize_t done, n;
	int error;

	if (hammer2_lease_down(ip->pmp))
		return (-EIO);
	/* what may be older than another host's is read again, which sleeps */
	if ((iocb->ki_flags & IOCB_NOWAIT) && READ_ONCE(ip->cache_gen) !=
	    atomic_read(&ip->pmp->cache_gen))
		return (-EAGAIN);
	error = hammer2_inode_revalidate(file_inode(iocb->ki_filp), 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	/*
	 * io_uring asks twice, NOWAIT and then WAITQ, before it gives a read to
	 * a worker thread, and each time the kernel would read what is missing
	 * right here, one request after the other.  Where several reads were
	 * sent at once, which its plug shows, they are left to the workers,
	 * who read side by side.
	 */
	if ((iocb->ki_flags & IOCB_WAITQ) && current->plug &&
	    !filemap_range_has_page(iocb->ki_filp->f_mapping, iocb->ki_pos,
	    iocb->ki_pos))
		return (-EAGAIN);
	if ((iocb->ki_flags & (IOCB_NOWAIT | IOCB_NOIO)) == IOCB_NOWAIT &&
	    current->plug) {
		iocb->ki_flags |= IOCB_NOIO;
		done = generic_file_read_iter(iocb, to);
		iocb->ki_flags &= ~IOCB_NOIO;
		return (done);
	}
	if (iocb->ki_flags & (IOCB_NOWAIT | IOCB_NOIO | IOCB_WAITQ))
		return (generic_file_read_iter(iocb, to));

	/* What is cached first, as gfs2_file_read_iter() does. */
	iocb->ki_flags |= IOCB_NOIO;
	done = generic_file_read_iter(iocb, to);
	iocb->ki_flags &= ~IOCB_NOIO;
	if (iov_iter_count(to) == 0 || (done < 0 && done != -EAGAIN) ||
	    (done >= 0 && iocb->ki_pos >= i_size_read(file_inode(
	    iocb->ki_filp))))
		return (done);
	hammer2_read_random(iocb->ki_filp, iocb->ki_pos, iov_iter_count(to));
	n = generic_file_read_iter(iocb, to);

	return (done > 0 ? done + max_t(ssize_t, n, 0) : n);
}

static ssize_t
hammer2_file_splice_read(struct file *in, loff_t *ppos,
    struct pipe_inode_info *pipe, size_t len, unsigned int flags)
{
	unsigned int room;
	int error;

	if (hammer2_lease_down(VTOI(file_inode(in))->pmp))
		return (-EIO);
	error = hammer2_inode_revalidate(file_inode(in), 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	room = pipe->max_usage - min(pipe->max_usage, pipe_buf_usage(pipe));
	if (len && room)	/* as hammer2_file_read_iter() */
		hammer2_read_random(in, *ppos, min_t(size_t, len,
		    (size_t)room << PAGE_SHIFT));
	return (filemap_splice_read(in, ppos, pipe, len, flags));
}

const struct file_operations hammer2_file_fops = {
	.fop_flags	= FOP_BUFFER_RASYNC,		/* Linux */
	.open		= hammer2_vop_open,		/* Linux */
	.llseek		= hammer2_llseek,		/* Linux */
	.read_iter	= hammer2_file_read_iter,	/* Linux */
	.write_iter	= hammer2_file_write_iter,	/* Linux */
	.splice_read	= hammer2_file_splice_read,	/* Linux */
	.splice_write	= iter_file_splice_write,	/* Linux */
	.mmap_prepare	= hammer2_file_mmap_prepare,	/* Linux */
	/* Linux: an address where one entry can map a folio of 2 MiB */
	.get_unmapped_area = thp_get_unmapped_area,
	.fsync		= hammer2_vop_fsync,
	.fallocate	= hammer2_fallocate,		/* Linux: XXX */
	.fadvise	= hammer2_fadvise,		/* Linux */
	.unlocked_ioctl	= hammer2_ioctl,		/* Linux */
	.setlease	= generic_setlease,		/* Linux */
};

/*
 * Prepare one folio for a write.  The folio is a whole logical block
 * unless memory could not give one, or several where the write covers them
 * all, so this is upstream's per-block
 * choice in hammer2_write_file(): a write that covers the folio needs
 * nothing read, a folio past the end of the file is zero, and a partial
 * overwrite reads the folio first, which upstream does with bread() and
 * this does with ->read_folio on the folio it will then hand back
 * locked.  A folio smaller than the block is the same choice made over
 * the part of the block it covers, and the rest of the block is filled
 * at writeback, once for every element (hammer2_strategy_fill()).
 */
static int
hammer2_write_begin(const struct kiocb *iocb,
    struct address_space *mapping, loff_t pos, unsigned int len,
    struct folio **foliop, void **fsdata __maybe_unused)
{
	struct inode *inode = mapping->host;
	struct folio *folio;
	pgoff_t index = pos >> PAGE_SHIFT, bindex;
	bool small;	/* Linux: a folio smaller than its block */
	bool cut = false;	/* Linux: hammer2_folio_cut() was asked */
	unsigned int order;
	int error;

	/*
	 * A file still in its inode is written no further than the inode
	 * holds: every caller moves it out first (hammer2_resize_prepare(),
	 * hammer2_vop_ncreate()).  One that had not would lose the rest at
	 * writeback with no error, so it is refused here.
	 */
	if (pos + len > HAMMER2_EMBEDDED_BYTES &&
	    (VTOI(inode)->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA)) {
		WARN_ONCE(1, "hammer2: a write past the bytes an inode holds\n");
		return (-EIO);
	}
#if defined(HAMMER2_LOCKDEBUG)
	if (S_ISREG(inode->i_mode))
		hammer2_debug_hold(xchg(&hammer2_write_hold_ms, 0), "write");
#endif

	/*
	 * Linux: a file of half a block or less is cached in what it needs
	 * and not in a block, so that a tree of small files does not hold
	 * sixteen times its size.  A folio is asked for as large as the
	 * write, or as the pages before it: the file's folios then add up to
	 * the power of two its block takes on the media
	 * (hammer2_calc_physical()), which the reserve counts dirty bytes
	 * for.
	 */
again:
	if (pos + len <= HAMMER2_PBUFSIZE / 2 &&
	    i_size_read(inode) <= HAMMER2_PBUFSIZE / 2) {
		folio = write_begin_get_folio(iocb, mapping, index,
		    max_t(size_t, len, index << PAGE_SHIFT));
		if (IS_ERR(folio))
			return (PTR_ERR(folio));
		goto found;
	}

	/* what is cached is written where it is, whatever its size */
	folio = __filemap_get_folio(mapping, index, FGP_LOCK | FGP_WRITE |
	    (iocb && (iocb->ki_flags & IOCB_DONTCACHE) ? FGP_DONTCACHE : 0), 0);
	if (!IS_ERR(folio)) {
		size_t off = offset_in_folio(folio, pos);

		/*
		 * A big folio stays whole for a lone save, whose block is
		 * marked in its map, and for a file written in order, which
		 * enters each folio at its start.
		 */
		if (off != 0 && len < HAMMER2_PBUFSIZE && !cut &&
		    hammer2_folio_big(folio) && folio_test_uptodate(folio) &&
		    !folio_test_dirty(folio) && !folio_test_writeback(folio) &&
		    mapping_tagged(mapping, PAGECACHE_TAG_DIRTY)) {
			folio_unlock(folio);
			folio_put(folio);
			hammer2_folio_cut(mapping, index);
			cut = true;
			goto again;
		}
		hammer2_folio_wait(folio, off,
		    min_t(size_t, len, folio_size(folio) - off));
		goto found;
	}

	/*
	 * Ask for the block, at the block's own index.  The page cache
	 * sizes a new folio by the alignment of the index it is asked at
	 * as well as by the order asked for, so asked at the write's own
	 * page, a write inside a block would get a page whatever memory
	 * held.  Asked at the block's index it gets the block when the
	 * allocation succeeds; when it does not, or when a smaller folio
	 * already sits at that index and stops short of pos, the write
	 * takes the folio at its own page and writeback fills the block
	 * around it.  What the helper adds to the flags is the
	 * uncached one when the iocb carries it.
	 */
	/*
	 * The page cache asks for any order above the mapping's minimum
	 * with __GFP_NORETRY, so under fragmentation the block folio fails
	 * at once and the write takes pages.  The write XOP turns each page
	 * into a whole block, and each after the first into a fresh one by
	 * the core's dedup rule: sixteen blocks of media for one block of
	 * data, none of it counted by the reserve, which is what lost four
	 * files of a fill.  So the block folio is allocated here with the
	 * mapping's own mask, which retries reclaim and compaction before
	 * failing, and the page cache is asked only when that fails or a
	 * folio already sits in the block.  A failure is expected and has
	 * its fallback, so it is not reported as the page cache's own
	 * order request does not report it.
	 */
	bindex = index & ~(pgoff_t)((HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1);
	/* Linux: one folio for as many whole blocks as the write covers */
	order = min_t(unsigned int, ilog2(len), PAGE_SHIFT +
	    mapping_max_folio_order(mapping)) - min(ilog2(len), PAGE_SHIFT);
	if (index)
		order = min_t(unsigned int, order, __ffs(index));
	if (order > HAMMER2_PBUFRADIX - PAGE_SHIFT &&
	    offset_in_page(pos) == 0) {
		folio = filemap_alloc_folio((mapping_gfp_mask(mapping) &
		    ~__GFP_RETRY_MAYFAIL) | __GFP_NORETRY | __GFP_NOWARN,
		    order, NULL);
		if (folio) {
			if (iocb && (iocb->ki_flags & IOCB_DONTCACHE))
				__folio_set_dropbehind(folio);
			if (filemap_add_folio(mapping, folio, index,
			    mapping_gfp_mask(mapping)) == 0)
				goto found;
			folio_put(folio);
		}
	}
	folio = filemap_alloc_folio(mapping_gfp_mask(mapping) | __GFP_NOWARN,
	    HAMMER2_PBUFRADIX - PAGE_SHIFT, NULL);
	if (folio) {
		if (iocb && (iocb->ki_flags & IOCB_DONTCACHE))
			__folio_set_dropbehind(folio);
		if (filemap_add_folio(mapping, folio, bindex,
		    mapping_gfp_mask(mapping)) != 0) {
			folio_put(folio);
			folio = NULL;
		}
	}
	if (folio == NULL) {
		pr_debug("hammer2: no block folio at %llx, asking the cache\n",
		    (unsigned long long)bindex << PAGE_SHIFT);
		folio = write_begin_get_folio(iocb, mapping, bindex,
		    HAMMER2_PBUFSIZE);
	}
	if (!IS_ERR(folio) && folio_next_index(folio) <= index) {
		folio_unlock(folio);
		folio_put(folio);
		folio = write_begin_get_folio(iocb, mapping, index, len);
	}
	if (IS_ERR(folio))
		return (PTR_ERR(folio));

found:
	/*
	 * Linux: a folio smaller than its block, in a block the file reaches,
	 * is read even when the write covers it, so a block the masters
	 * disagree on fails the write(2) itself, as upstream's bread() does.
	 * Its writeback fills the block once from the page cache, reading it
	 * through the quorum where a slot is not cached
	 * (hammer2_strategy_fill()).  A cold read leaves page-sized folios as
	 * often as whole blocks, since readahead grows from the mapping's
	 * minimum order.  With one voting element nothing is read here.  A
	 * folio already uptodate is not read either, and its block is written
	 * from the page cache.
	 */
	small = folio_size(folio) < HAMMER2_PBUFSIZE &&
	    hammer2_voters(VTOI(inode)->pmp,
	    READ_ONCE(VTOI(inode)->cluster.nchains)) > 1 &&
	    (folio_pos(folio) & ~((loff_t)HAMMER2_PBUFSIZE - 1)) <
	    i_size_read(inode);
	if (!folio_test_uptodate(folio)) {
		if (!small && pos == folio_pos(folio) &&
		    len >= folio_size(folio)) {
			/* Covered entirely by the write; nothing to read. */
		} else if (!small && folio_pos(folio) >= i_size_read(inode)) {
			folio_zero_range(folio, 0, folio_size(folio));
			folio_mark_uptodate(folio);
		} else {
			error = mapping->a_ops->read_folio(NULL, folio);
			if (error) {
				folio_put(folio);
				if (error == AOP_TRUNCATED_PAGE)
					goto again;	/* Linux: a big one */
				return (error);
			}
			folio_lock(folio);
			if (folio->mapping != mapping) {
				/* Linux: dropped from the cache since */
				folio_unlock(folio);
				folio_put(folio);
				goto again;
			}
			if (!folio_test_uptodate(folio)) {
				folio_unlock(folio);
				folio_put(folio);
				return (-EIO);
			}
		}
	}
	*foliop = folio;
	return (0);
}

/*
 * Finish one folio's write: mark it dirty, extend the file if the write
 * reached past its end, the way hammer2_extend_file() does, and note
 * that the inode has dirty data so the flush code waits for it.
 *
 * A folio that was not read because the write was to cover it stays not
 * uptodate if the copy came up short, and the caller retries with the
 * data faulted in; that is the generic writer's contract.
 *
 * The extend takes ip->lock under the folio lock, which is the order the
 * read path already uses in hammer2_read_folio().  A file that crosses the
 * embedded size has left its inode already (hammer2_resize_prepare()).
 */
static int
hammer2_write_end(const struct kiocb *iocb __maybe_unused,
    struct address_space *mapping, loff_t pos, unsigned int len,
    unsigned int copied, struct folio *folio, void *fsdata __maybe_unused)
{
	struct inode *inode = mapping->host;
	hammer2_inode_t *ip = VTOI(inode);
	loff_t end = pos + copied;
	pgoff_t first = folio->index, next = folio_next_index(folio);
	bool part;	/* Linux: newly dirty, and less than its block */
	bool empty = false;	/* Linux: a big folio the copy did not fill */
	bool fresh;	/* Linux: newly dirty, past the last sync's size */

	/*
	 * A symbolic link is left out.  Its target is a page at the most,
	 * which is its whole block, so there is nothing more to dirty; and
	 * its write runs with the directory's inode lock held
	 * (hammer2_vop_ncreate()), where the invalidate lock taken below
	 * would follow an inode lock that every read takes it ahead of.
	 */
	part = next - first < HAMMER2_PBUFSIZE >> PAGE_SHIFT &&
	    !folio_test_dirty(folio) && !S_ISLNK(inode->i_mode);
	if (!folio_test_uptodate(folio)) {
		if (copied < len) {
			copied = 0;
			empty = hammer2_folio_big(folio);
		} else {
			folio_mark_uptodate(folio);
		}
	}
	if (copied) {
		fresh = !folio_test_dirty(folio) &&
		    end > READ_ONCE(ip->sync_size);
		hammer2_folio_dirty(folio, offset_in_folio(folio, pos), copied);
		if (fresh) {	/* Linux: its writeback waits for the lock */
			atomic64_add(folio_size(folio), &ip->grown);
			atomic64_add(folio_size(folio), &ip->pmp->grown);
		}
		if (end > i_size_read(inode)) {
			hammer2_mtx_ex(&ip->lock);
			hammer2_inode_touch(ip);	/* Linux */
			ip->osize = ip->meta.size;
			ip->meta.size = end;
			hammer2_mtx_unlock(&ip->lock);
			i_size_write(inode, end);
		} else if (copied < HAMMER2_PBUFSIZE) {
			WRITE_ONCE(ip->pieces, jiffies | 1);
		}
		atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
	}
	folio_unlock(folio);
	if (empty)	/* Linux: the caller asks for less, made anew */
		invalidate_inode_pages2_range(mapping, first, next - 1);
	if (copied && part) {	/* Linux: the lock is for its read window */
		filemap_invalidate_lock_shared(mapping);
		hammer2_block_dirty(inode, first, next, true);
		filemap_invalidate_unlock_shared(mapping);
	}
	folio_put(folio);
	return (copied);
}

/*
 * Write back dirty folios, one strategy XOP per block, which is what the
 * BSD ports' hammer2_strategy_write() does per buffer: mark the inode
 * DIRTYDATA, open a BUFCACHE transaction, start a MODIFYING|STRATEGY xop
 * with the folio and its position.  The xop ends the folio's writeback
 * and closes the transaction, as upstream's does.  XOPs run synchronously
 * in this port, so each folio's write is complete when the loop moves on.
 */
/*
 * The other dirty folios of the block a folio smaller than the block
 * belongs to, taken out of the dirty set and put under writeback here so
 * the write XOP lays them all into the one block write.  Written one
 * folio per XOP, a split block took fresh media for every folio after
 * the first, since the core registers a data block for dedup as its
 * bytes go out and will not overwrite a registered block: sixteen
 * blocks of media for one block of data, none of it counted by the
 * write entry's reserve, which is what lost four files of a fill.  A
 * sibling that is locked or already under writeback is left to its own
 * XOP.  Each folio added carries a reference the caller releases once
 * the XOP has ended its writeback.
 */
static void
hammer2_gather_block(struct address_space *mapping, struct folio *folio,
    struct folio_batch *siblings)
{
	struct folio_batch found;
	struct folio *f;
	pgoff_t start, end;
	unsigned int i;

	start = folio->index & ~(pgoff_t)((HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1);
	end = start + (HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1;
	folio_batch_init(&found);
	if (filemap_get_folios_tag(mapping, &start, end, PAGECACHE_TAG_DIRTY,
	    &found) == 0)
		return;
	for (i = 0; i < folio_batch_count(&found); i++) {
		f = found.folios[i];
		if (f == folio || !folio_trylock(f))
			continue;
		if (f->mapping == mapping && !folio_test_writeback(f) &&
		    folio_clear_dirty_for_io(f)) {
			folio_start_writeback(f);
			folio_get(f);
			folio_batch_add(siblings, f);
		}
		folio_unlock(f);
	}
	folio_batch_release(&found);
}

/*
 * Linux: the debug build's write_except, an element index or -1, writes
 * each block on every element but that one, through upstream's
 * hammer2_xop_start_except(), so a test can make two MASTERs hold
 * different blocks of one file without a crash (script/cluster-quorum.sh).
 */
#if defined(HAMMER2_LOCKDEBUG)
static int hammer2_write_except = -1;
module_param_named(write_except, hammer2_write_except, int, 0644);
#define HAMMER2_WRITE_EXCEPT	READ_ONCE(hammer2_write_except)
#else
#define HAMMER2_WRITE_EXCEPT	(-1)
#endif

/*
 * Linux: start the write of the block at pos, from folio or, where block is
 * set, from that.  held says the caller has the file's order, sum is the
 * block's (hammer2_write_sums()) or 0, parts names what of it has changed or
 * is 0, cur is the writeback's or NULL, comp the block's compressed form if
 * that was made ahead, or NULL.
 */
static void
hammer2_write_block(hammer2_inode_t *ip, struct folio *folio, loff_t pos,
    int pblksize, struct folio_batch *siblings, char *block, int held,
    bool waited, uint64_t sum, u32 parts, struct hammer2_wcursor *cur,
    struct hammer2_comp *comp)
{
	hammer2_xop_strategy_t *xop;

	atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
	hammer2_trans_assert_strategy(ip->pmp);
	hammer2_trans_init(ip->pmp, HAMMER2_TRANS_BUFCACHE);
	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING |
	    HAMMER2_XOP_STRATEGY | (held ? HAMMER2_XOP_ORDERED : 0));
	xop->folio = folio;
	xop->siblings = siblings;
	xop->block = block;
	xop->pblksize = pblksize;
	xop->waited = waited;
	xop->sum = sum;
	xop->parts = parts;
	xop->cur = cur;
	xop->comp = comp;
	xop->lbase = pos;
	/* the descriptor takes the order, or the caller holds it */
	hammer2_xop_start_except(&xop->head,
	    &hammer2_strategy_write_desc, HAMMER2_WRITE_EXCEPT);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
}

/*
 * Linux: blocks that go together, so that their check codes are made and they
 * are compressed side by side.  Their folios are unlocked and under writeback,
 * which a truncation waits for before the size on the media's side shrinks, so
 * no block here loses its place under its write.  They are held in the
 * ascending order writeback_iter() asks of a caller that gathers.  A folio is
 * not touched once its last block is sent.
 */
struct hammer2_wgroup;
struct hammer2_wbatch {
	struct folio	*folio[HAMMER2_XXH_LANES];
	loff_t		pos[HAMMER2_XXH_LANES];
	u32		parts[HAMMER2_XXH_LANES];
	unsigned int	n;
	struct hammer2_wcursor cur;
	struct hammer2_wgroup *prev;	/* being compressed, not written yet */
};

/*
 * Linux: a full batch whose blocks the helpers compress while the one ahead of
 * it is written, which the caller does alone.
 */
struct hammer2_wgroup {
	struct folio	*folio[HAMMER2_XXH_LANES];
	loff_t		pos[HAMMER2_XXH_LANES];
	u32		parts[HAMMER2_XXH_LANES];
	const void	*run[HAMMER2_XXH_LANES];
	struct hammer2_comp comp[HAMMER2_XXH_LANES];
	struct hammer2_comp_set *cs;
};

static void
hammer2_write_group(hammer2_inode_t *ip, struct hammer2_wbatch *b, bool waited)
{
	struct hammer2_wgroup *g = b->prev;
	unsigned int i;

	if (g == NULL)
		return;
	b->prev = NULL;
	hammer2_compress_end(g->cs);
	for (i = 0; i < HAMMER2_XXH_LANES; i++)
		hammer2_write_block(ip, g->folio[i], g->pos[i],
		    hammer2_calc_physical(ip, g->pos[i]), NULL, NULL, 0, waited,
		    0, g->parts[i], &b->cur, &g->comp[i]);
	hammer2_compress_drop(g->comp, HAMMER2_XXH_LANES);
	kfree(g);
}

/* True where the batch became the group being compressed. */
static bool
hammer2_write_pipe(hammer2_inode_t *ip, struct hammer2_wbatch *b, bool waited)
{
	struct hammer2_wgroup *g;
	unsigned int i;

	if (!hammer2_compress_helps(ip))
		return (false);
	g = kzalloc_obj(*g, GFP_NOFS | __GFP_NOWARN);
	if (g == NULL)
		return (false);
	memcpy(g->folio, b->folio, sizeof(g->folio));
	memcpy(g->pos, b->pos, sizeof(g->pos));
	memcpy(g->parts, b->parts, sizeof(g->parts));
	for (i = 0; i < HAMMER2_XXH_LANES; i++)
		if (!waited || !g->parts[i])	/* hammer2_write_batch() */
			g->run[i] = folio_address(g->folio[i]) +
			    offset_in_folio(g->folio[i], g->pos[i]);
	g->cs = hammer2_compress_begin(ip, g->run, HAMMER2_XXH_LANES,
	    b->cur.spare, g->comp);
	if (g->cs == NULL) {
		kfree(g);
		return (false);
	}
	hammer2_write_group(ip, b, waited);
	b->prev = g;
	b->n = 0;
	return (true);
}

static void
hammer2_write_batch(hammer2_inode_t *ip, struct hammer2_wbatch *b, bool waited)
{
	const void *run[HAMMER2_XXH_LANES];
	uint64_t sum[HAMMER2_XXH_LANES];
	struct hammer2_comp comp[HAMMER2_XXH_LANES] = { };
	struct hammer2_comp_set *cs;
	unsigned int i;

	hammer2_write_group(ip, b, waited);	/* in the file's order */
	if (b->n == 0)
		return;
	for (i = 0; i < b->n; i++)
		run[i] = folio_address(b->folio[i]) +
		    offset_in_folio(b->folio[i], b->pos[i]);
	hammer2_write_sums(ip, run, b->n, sum);
	/* a block saved in part goes on from its last save */
	for (i = 0; i < b->n; i++)
		if (waited && b->parts[i])
			run[i] = NULL;
	cs = hammer2_compress_begin(ip, run, b->n, b->cur.spare, comp);
	if (cs)
		hammer2_compress_end(cs);
	for (i = 0; i < b->n; i++) {
		HAMMER2_DEBUG_HOLD(hammer2_wsize_hold_ms, "write size");
		hammer2_write_block(ip, b->folio[i], b->pos[i],
		    hammer2_calc_physical(ip, b->pos[i]), NULL, NULL, 0, waited,
		    sum[i], b->parts[i], &b->cur, &comp[i]);
	}
	/* the last block of a file may be smaller than its folio's */
	hammer2_compress_drop(comp, b->n);
	b->n = 0;
}

static void
hammer2_write_add(hammer2_inode_t *ip, struct hammer2_wbatch *b,
    struct folio *folio, loff_t pos, u32 parts, bool waited)
{
	b->folio[b->n] = folio;
	b->pos[b->n] = pos;
	b->parts[b->n] = parts;
	if (++b->n == HAMMER2_XXH_LANES && !hammer2_write_pipe(ip, b, waited))
		hammer2_write_batch(ip, b, waited);
}

/*
 * Linux: a big folio, locked and under writeback: its changed blocks.  It may
 * reach past the end of the file, where there is nothing to write.
 */
static void
hammer2_write_big(hammer2_inode_t *ip, struct hammer2_wbatch *b,
    struct folio *folio, bool waited)
{
	loff_t pos = folio_pos(folio), end;
	u32 map;

	end = min3((loff_t)(pos + folio_size(folio)),
	    i_size_read(folio->mapping->host),
	    (loff_t)READ_ONCE(ip->meta.size));
	map = end > pos ?
	    GENMASK((end - pos - 1) >> HAMMER2_PBUFRADIX, 0) : 0;
	map = hammer2_folio_write_start(folio, map);
	folio_unlock(folio);
	for (; map; map &= map - 1)
		hammer2_write_add(ip, b, folio,
		    pos + ((loff_t)__ffs(map) << HAMMER2_PBUFRADIX), 0, waited);
}

/*
 * Linux: does a writeback of the file run, in any task?  It marks a folio
 * clean ahead of naming its block in the tree, so until it ends a folio
 * found clean may have no block yet.  The caller has looked for dirty folios
 * first; ->writepages counts itself before it takes one.
 */
bool
hammer2_inode_writing(hammer2_inode_t *ip)
{
	smp_rmb();	/* pairs with ->writepages, wb_running */
	return (atomic_read_acquire(&ip->wb_running) != 0);
}

/*
 * Linux: write the file's dirty folios in the range and return once each has
 * its block in the tree.  A block sent straight to the device may still be
 * on its way there: the volume step waits for those ahead of its header, with
 * the metadata's (hammer2_direct_wait()), so a commit waits for the device
 * once and not for the data first.  Returns the VFS's negative errno.
 */
int
hammer2_inode_writeback(struct inode *inode, loff_t start, loff_t end)
{
	struct address_space *mapping = inode->i_mapping;
	int error, error2;

	error = filemap_fdatawrite_range(mapping, start, end);
	if (hammer2_inode_writing(VTOI(inode)))
		filemap_fdatawait_range_keep_errors(mapping, start, end);
	error2 = filemap_check_errors(mapping);
	return (error ? error : error2);
}

/*
 * Linux: a block goes to the device from its folio, which is closed to its
 * writer until the device has it.  Behind all that the device's queue takes
 * that was ten seconds on a slow disk, so no more is under way than the disk
 * writes in 1/HAMMER2_SEND_SHARE of a second, by the kernel's own reading of
 * its speed.  Whoever is over it sleeps until half of that is left: a time to
 * sleep, worked out from a speed read too low, let a fast disk run dry.  An
 * fsync(2) does not stand in this line, or a small save waits for a big copy.
 *
 * A save waits for the device twice: for all that is under way when its commit
 * comes to it, and for what has queued up ahead of its header since.  So while
 * programs call fsync(2) the share is a smaller one.
 */
#define HAMMER2_SEND_SHARE	4
#define HAMMER2_SEND_MIN	64		/* blocks */
#define HAMMER2_SEND_SHARE_SAVE	64
#define HAMMER2_SEND_MIN_SAVE	16

/*
 * Linux: the blocks the disk writes in a second.  The kernel's reading begins
 * with a guess of 100 MB/s and comes to a fast disk's speed in seconds.  The
 * block layer's count is read over a tenth of a second: over one wait, which
 * may last microseconds, a slow disk that finished some writes together read
 * as a very fast one.
 */
static unsigned long
hammer2_dev_rate(hammer2_dev_t *hmp, const struct bdi_writeback *wb)
{
	unsigned long now, n;

	if (time_after_eq(jiffies, READ_ONCE(hmp->rate_when) + HZ / 10) &&
	    spin_trylock(&hmp->rate_spin)) {
		now = jiffies;
		if (time_after_eq(now, hmp->rate_when + HZ / 10)) {
			n = part_stat_read(file_bdev(hmp->bdev_file),
			    sectors[STAT_WRITE]);
			WRITE_ONCE(hmp->rate, mult_frac((n -
			    hmp->rate_sectors) >> (HAMMER2_PBUFRADIX -
			    SECTOR_SHIFT), HZ, now - hmp->rate_when));
			hmp->rate_sectors = n;
			WRITE_ONCE(hmp->rate_when, now);
		}
		spin_unlock(&hmp->rate_spin);
	}
	return (max(READ_ONCE(hmp->rate), READ_ONCE(wb->avg_write_bandwidth) /
	    (HAMMER2_PBUFSIZE / PAGE_SIZE)));
}

void
hammer2_write_room(hammer2_inode_t *ip, hammer2_dev_t *hmp,
    struct hammer2_wbatch *b, bool waited)
{
	bool saves;
	int most;

	if (hmp == NULL)
		return;
	saves = hammer2_fsync_lately(&hmp->fsync_last);
	most = max_t(unsigned long,
	    saves ? HAMMER2_SEND_MIN_SAVE : HAMMER2_SEND_MIN,
	    hammer2_dev_rate(hmp, &ip->vp->i_sb->s_bdi->wb) /
	    (saves ? HAMMER2_SEND_SHARE_SAVE : HAMMER2_SEND_SHARE));
	if (hammer2_direct_under(hmp) <= most)
		return;
	if (b)
		hammer2_write_batch(ip, b, waited);
	WRITE_ONCE(hmp->direct_low, most / 2);
	/* the bound: writes that do not stand here may keep the device full */
	wait_event_timeout(hmp->direct_room,
	    hammer2_direct_under(hmp) <= READ_ONCE(hmp->direct_low), HZ);
}

/*
 * Linux: a small file's block, and what goes to the media compressed, is
 * written to the device's page cache.  Left there it is the flusher's, which
 * sends all it finds at once: a small save beside a copied tree stood behind
 * 230 MiB of it, or behind a commit that sent as much.  So the writeback that
 * put it there sends it on, a MiB at a time in the room there is.  One caller
 * at a time does it, and the others wait: the syncer's round went on past a
 * flusher that was at it, and its commit then sent 430 MiB.
 *
 * Where no program saves, a large sync still has its data on the way while it
 * works: sent by its last step alone, 46 of the 170 ms of one after 80,000 new
 * files were a wait for the disk, idle until then.  Nobody waits for the
 * sender there, and a commit's own writes (waited) do not stand for room.
 */
static void
hammer2_write_send(hammer2_inode_t *ip, hammer2_dev_t *hmp, bool waited)
{
	bool saves;

	if (hmp == NULL || hammer2_dev_in_error(hmp))
		return;
	saves = hammer2_fsync_lately(&hmp->fsync_last);
	if ((saves && waited) || kfifo_len(&hmp->direct_fifo) <
	    (saves ? HAMMER2_SEND_LATER : HAMMER2_SEND_LARGE))
		return;
	if (saves)
		wait_on_bit_lock(&hmp->direct_send, 0, TASK_UNINTERRUPTIBLE);
	else if (test_and_set_bit_lock(0, &hmp->direct_send))
		return;
	if (kfifo_len(&hmp->direct_fifo) >= HAMMER2_SEND_LATER)
		hammer2_dev_write_ahead(hmp, &hmp->direct_fifo,
		    kfifo_len(&hmp->direct_fifo), waited ? NULL : ip, !saves);
	clear_and_wake_up_bit(0, &hmp->direct_send);
}

/*
 * Linux: a large sync's inodes go to the disk while it works, as its data does.
 * Sent by the volume step alone, the disk stood idle until then and a third of
 * the sync was the wait for it.  An inode lies beside those its program made
 * and a task takes them by number, so two or three tasks fill a block, some
 * time apart: the newest places stay, and the volume step sends what they name
 * in the end.  One changed after it went goes once more, ahead of the header.
 * With none to add (n 0) the tasks are done, and all that is left goes.
 * It takes up to three times the requests, so not where each may be a seek.
 */
void
hammer2_sync_send(hammer2_dev_t *hmp, const u64 *places, int n)
{
	const unsigned int stay = n ? HAMMER2_SEND_LARGE : 0;

	if (bdev_rot(file_bdev(hmp->bdev_file)))
		return;
	kfifo_in_spinlocked(&hmp->sync_fifo, places, n, &hmp->direct_fifo_spin);
	if (kfifo_len(&hmp->sync_fifo) <= 3 * stay ||
	    hammer2_dev_in_error(hmp) ||
	    hammer2_fsync_lately(&hmp->fsync_last) ||
	    test_and_set_bit_lock(0, &hmp->direct_send))
		return;
	if (kfifo_len(&hmp->sync_fifo) > 3 * stay) {
#ifdef HAMMER2_LOCKDEBUG
		++hammer2_sync_sends;	/* under direct_send */
#endif
		hammer2_dev_write_ahead(hmp, &hmp->sync_fifo,
		    kfifo_len(&hmp->sync_fifo) - stay, NULL, true);
	}
	clear_and_wake_up_bit(0, &hmp->direct_send);
}

/*
 * Linux: the flusher does one thing after another, and a sync(2) that begins
 * beside the syncer's own round waits behind it there, unseen.  The round then
 * slows the writers as that sync will, to its own end.  The work may be another
 * PFS's of the device, whose user waits for this round no less.
 */
static void
hammer2_sync_behind(hammer2_pfs_t *pmp, struct super_block *sb)
{
	if (READ_ONCE(pmp->sync_own) == 1 && !hammer2_sync_user(pmp) &&
	    !list_empty(&sb->s_bdi->wb.work_list) &&
	    cmpxchg(&pmp->sync_own, 1, 2) == 1)
		atomic_inc(&pmp->sync_gen);
}

static int
hammer2_writepages(struct address_space *mapping,
    struct writeback_control *wbc)
{
	hammer2_inode_t *ip = VTOI(mapping->host);
	struct folio *folio = NULL;
	struct hammer2_wbatch batch = { };
	struct folio_batch siblings;
	struct blk_plug plug;
	hammer2_key_t lbase;
	char *block;
	hammer2_dev_t *hmp = hammer2_pfs_first_bdev(ip->pmp);
	const bool waited = wbc->sync_mode == WB_SYNC_ALL;
	bool wrote = false;
	unsigned int i;
	int error = 0, held, lblksize, pblksize;

	/*
	 * A lease holder past its bound writes no file data: the folios stay
	 * dirty to the unmount's eviction, as ext4 leaves them after a
	 * shutdown, and the inode is not queued to the syncer again.
	 */
	if (hammer2_lease_down(ip->pmp))
		return (-EIO);
	/*
	 * Old data, or the syncer's round until a writer asks for room; an
	 * fsync beside it has no for_sync.
	 */
	batch.cur.opf = wbc_to_write_flags(wbc);
	batch.cur.spare = wbc->for_kupdate || (READ_ONCE(ip->pmp->sync_own) &&
	    !READ_ONCE(ip->pmp->sync_asked) && (!waited || wbc->for_sync));
	/*
	 * The first pass of the kernel's sync_filesystem(), which alone asks
	 * for this but for the port's own (sync_push).  The writers are slowed
	 * from here on, or they fill the memory again behind it.  The
	 * second hammer2_sync_fs() after it ends it.
	 */
	if (wbc->tagged_writepages && !waited &&
	    !READ_ONCE(ip->pmp->sync_first) &&
	    !atomic_read(&ip->pmp->sync_push) &&
	    !xchg(&ip->pmp->sync_first, 1)) {
		atomic_inc(&ip->pmp->sync_gen);
		hammer2_sync_writers(ip->pmp);
	} else if (wbc->for_sync && !READ_ONCE(ip->pmp->writers.on) &&
	    !READ_ONCE(ip->pmp->sync_first) &&
	    !atomic_read(&ip->pmp->sync_ahead)) {
		hammer2_sync_writers(ip->pmp);	/* sync(2), which has none */
	}
	atomic_inc(&ip->wb_running);
	smp_mb__after_atomic();		/* hammer2_inode_writing() */
	/* neighbouring blocks go to the device as one request; a sleep sends them */
	blk_start_plug(&plug);
	for (;;) {
		if (!waited || wbc->for_sync)
			hammer2_write_room(ip, hmp, &batch, waited);
		if (wbc->tagged_writepages || wbc->for_sync)
			hammer2_sync_behind(ip->pmp, mapping->host->i_sb);
		folio = writeback_iter(mapping, wbc, folio, &error);
		if (folio == NULL)
			break;
		wrote = true;
		hammer2_grown_sent(ip, folio_size(folio));
		folio_start_writeback(folio);
		if (folio_size(folio) == HAMMER2_PBUFSIZE) {
			u32 parts = hammer2_folio_unmap(folio);

			folio_unlock(folio);
			hammer2_write_add(ip, &batch, folio, folio_pos(folio),
			    parts, waited);
			error = 0;
			continue;
		}
		if (hammer2_folio_big(folio)) {
			hammer2_write_big(ip, &batch, folio, waited);
			error = 0;
			continue;
		}
		hammer2_write_batch(ip, &batch, waited);
		folio_unlock(folio);
		folio_batch_init(&siblings);
		block = NULL;
		held = 0;
		lblksize = hammer2_calc_logical(ip, folio_pos(folio), &lbase,
		    NULL);
		/*
		 * What the media holds of the block is as large as the file
		 * reaches into it, so one folio can hold all of a small
		 * file's.  A folio smaller than its block is written under
		 * the file's order, taken before the size is read and kept
		 * to the end of the write.  Read ahead of the order, the size
		 * could be older than a write of the grown block that went
		 * first (two writebacks of one mapping run at once, the
		 * flusher's and an fsync's), and the block was then cut back
		 * to it, over bytes the fsync had answered for.
		 */
		if (folio_size(folio) < (size_t)lblksize)
			held = hammer2_xop_order_lock(ip);
		pblksize = hammer2_calc_physical(ip, lbase);
		HAMMER2_DEBUG_HOLD(hammer2_wsize_hold_ms, "write size");
		if (folio_size(folio) < (size_t)lblksize &&
		    (folio_pos(folio) != (loff_t)lbase ||
		    folio_size(folio) < (size_t)pblksize)) {
			/*
			 * A folio smaller than its block: the block is filled
			 * once, under the file's order so no ordered XOP on
			 * the file changes it between the fill and the write,
			 * and every element writes the same bytes
			 * (hammer2_strategy_fill()).  On a failed fill the
			 * folio and its siblings end their writeback with the
			 * mapping's error, nothing is written, and a line
			 * names the inode, the error and the lbase.
			 */
			hammer2_gather_block(mapping, folio, &siblings);
			block = hmalloc(HAMMER2_PBUFSIZE, M_HAMMER2, M_WAITOK);
			error = hammer2_strategy_fill(ip, folio, lbase, block);
			if (error) {
				hprintf("inode %016llx error %08x at lbase %016llx\n",
				    (unsigned long long)ip->meta.inum, error,
				    (long long)lbase);
				hammer2_page_lost(mapping, hammer2_vfs_errno(
				    hammer2_error_to_errno(error)));
				folio_end_writeback(folio);
				for (i = 0; i < folio_batch_count(&siblings); i++)
					folio_end_writeback(siblings.folios[i]);
				folio_batch_release(&siblings);
				hfree(block, M_HAMMER2, HAMMER2_PBUFSIZE);
				if (held)
					hammer2_xop_order_unlock(ip);
				error = 0;
				continue;
			}
		}

		hammer2_write_block(ip, folio, folio_pos(folio), pblksize,
		    &siblings, block, held, waited, 0, 0, &batch.cur, NULL);
		folio_batch_release(&siblings);
		if (block)
			hfree(block, M_HAMMER2, HAMMER2_PBUFSIZE);
		if (held)
			hammer2_xop_order_unlock(ip);
		error = 0;
	}
	hammer2_write_batch(ip, &batch, waited);
	if (batch.cur.index)
		hammer2_chain_drop(batch.cur.index);
	blk_finish_plug(&plug);
	atomic_fetch_dec_release(&ip->wb_running);
	hammer2_write_send(ip, hmp, waited && !wbc->for_sync);
	/*
	 * Linux: the sync reaches an inode's chains through the sync queue
	 * alone, and the flush stops at an inode it does not find there
	 * (HAMMER2_FLUSH_INODE_STOP), so an inode whose blocks the strategy
	 * has just written or deleted is queued here, after the writes, as
	 * write_iter queues after its write.  Upstream has no such line;
	 * which of DragonFly's paths queues a mapped write's inode there
	 * is not read here, and the line is the measured repair below.
	 * Here a folio dirtied through a mapping, or by the zero
	 * range of fallocate(2), reached the strategy with its inode on no
	 * queue, and sync(2) and unmount both left the new blocks
	 * unreferenced: a mapped write to a synced file read back as the old
	 * bytes after a remount, and xfstests generic/610's zero range came
	 * back.  No folio lock is held here, and no caller of writeback
	 * holds ip->lock, which the sync's own writeback moved out from
	 * under it for the write_end() cycle described there.  It is marked
	 * modified as well, so the sync stamps it later than every block
	 * written here (hammer2_xop_start_except()): a replica holds a file's
	 * pages by that tid.
	 */
	if (wrote) {
		hammer2_grown_settle(mapping->host);
		hammer2_mtx_ex(&ip->lock);
		hammer2_inode_touch(ip);
		hammer2_mtx_unlock(&ip->lock);
	}
	return (error);
}

/* Linux: put a record's bytes in the file as the write(2) did; negative errno. */
int
hammer2_save_apply(struct inode *inode, loff_t pos, const char *data, size_t len,
    uint64_t mtime)
{
	struct address_space *mapping = inode->i_mapping;
	hammer2_inode_t *ip = VTOI(inode);
	struct timespec64 ts;
	struct folio *folio;
	void *fsdata = NULL;
	size_t n;
	int error = 0;

	hammer2_trans_init(ip->pmp, 0);
	inode_lock(inode);
	if (pos + len > i_size_read(inode))
		error = hammer2_resize_prepare(inode, pos + len);
	if (error == 0 && pos > i_size_read(inode))
		error = hammer2_zero_tail(inode, i_size_read(inode));
	for (; error == 0 && len; pos += n, data += n, len -= n) {
		n = min_t(size_t, len, PAGE_SIZE - offset_in_page(pos));
		error = hammer2_write_begin(NULL, mapping, pos, n, &folio,
		    &fsdata);
		if (error)
			break;
		memcpy_to_folio(folio, offset_in_folio(folio, pos), data, n);
		if (hammer2_write_end(NULL, mapping, pos, n, n, folio,
		    fsdata) != n)
			error = -EIO;
	}
	hammer2_mtx_ex(&ip->lock);
	hammer2_inode_touch(ip);
	ip->meta.mtime = ip->meta.ctime = mtime;
	hammer2_time_to_timespec(mtime, &ts);
	inode_set_mtime_to_ts(inode, inode_set_ctime_to_ts(inode, ts));
	hammer2_mtx_unlock(&ip->lock);
	inode_unlock(inode);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
	return (error);
}

/*
 * A big folio's private word is the map of its dirty blocks
 * (hammer2_folio_map()), which ->release_folio and ->invalidate_folio drop.
 * ->migrate_folio is the kernel's own, as in xfs, and takes the word along:
 * without it every folio of a mapping with ->writepages is refused to
 * compaction with a warning from mm/migrate.c, once per boot.
 */
const struct address_space_operations hammer2_file_aops = {
	.read_folio	= hammer2_read_folio,
	.readahead	= hammer2_readahead,		/* Linux */
	.dirty_folio	= hammer2_dirty_folio,		/* Linux */
	.release_folio	= hammer2_release_folio,	/* Linux */
	.invalidate_folio = hammer2_invalidate_folio,	/* Linux */
	.write_begin	= hammer2_write_begin,		/* Linux */
	.write_end	= hammer2_write_end,		/* Linux */
	.writepages	= hammer2_writepages,		/* Linux */
	.migrate_folio	= filemap_migrate_folio,	/* Linux */
	.bmap		= hammer2_bmap,			/* Linux */
};

/*
 * Linux: fiemap, the extent map ioctl (FIEMAP).  Neither DragonFly nor
 * any BSD port has it; of the four, only the FreeBSD port answers the
 * seek ioctls FIOSEEKDATA and FIOSEEKHOLE, which ->llseek above answers
 * here, and the other three refuse them with EOPNOTSUPP.  FIEMAP is what
 * filefrag(8), lvm, and a defragmenter read to learn where a file's
 * blocks are.
 *
 * The map is the seek's tree read with each block's blockref kept
 * (HAMMER2_SEEK_MODE_MAP, hammer2_seek_tree()), HAMMER2_FIEMAP_REFS blocks
 * at a time, under i_rwsem shared for the whole call as xfs_vn_fiemap(),
 * ext4_fiemap() and btrfs_fiemap() hold it, with the page cache's dirty and
 * writeback tags read before the tree as SEEK_DATA reads them.
 *
 * Each block is an extent at its own data_off with the low six bits, the
 * stored size's radix, masked off.  A compressed block, whose stored size
 * is not its logical one and whose bytes at that address are not the
 * file's, is reported alone with FIEMAP_EXTENT_ENCODED and its logical
 * length.  Adjacent uncompressed blocks that are adjacent on the media are
 * merged, with FIEMAP_EXTENT_MERGED, since two blocks are two allocations
 * and the caller is told a physical run, not that it was allocated
 * together.  A block only a remote element holds has no address on this
 * host and is FIEMAP_EXTENT_UNKNOWN (hammer2_bmap_offset()).  A block the
 * tree does not hold whose folio is tagged dirty or under writeback is
 * FIEMAP_EXTENT_DELALLOC, which the kernel marks unknown as well; the map
 * writes nothing back unless the caller asks with FIEMAP_FLAG_SYNC, which
 * fiemap_prep() honours.  A hole is skipped.  The extents are copied out
 * with no hammer2 lock held, since a copy can fault.
 */
#define HAMMER2_FIEMAP_REFS	1024		/* Linux: blocks per tree read */
/*
 * Linux: hammer2_fiemap() reads a batch shorter than HAMMER2_FIEMAP_REFS as
 * the end of the range, and the vote clamps a map's batch to its own size.
 */
static_assert(HAMMER2_SEEK_VOTE_REFS >= HAMMER2_FIEMAP_REFS);

/*
 * Linux: the extent being built, and the step that adds one block's worth
 * to it or emits it and starts the next.  Returns 1 when the caller's
 * array is full, as fiemap_fill_next_extent() does.
 */
struct hammer2_fiemap_run {			/* Linux */
	u64	logical;
	u64	phys;
	u64	len;
	u32	flags;
};

static int
hammer2_fiemap_flush(struct fiemap_extent_info *fieinfo,
    struct hammer2_fiemap_run *r, u32 last)
{
	int ret = 0;

	if (r->len)
		ret = fiemap_fill_next_extent(fieinfo, r->logical, r->phys,
		    r->len, r->flags | last);
	r->len = 0;
	return (ret);
}

static int
hammer2_fiemap_add(struct fiemap_extent_info *fieinfo,
    struct hammer2_fiemap_run *r, u64 logical, u64 phys, u64 len, u32 flags)
{
	int ret;

	if (r->len && logical == r->logical + r->len && flags == r->flags &&
	    !(flags & FIEMAP_EXTENT_ENCODED) &&
	    ((flags & (FIEMAP_EXTENT_UNKNOWN | FIEMAP_EXTENT_DELALLOC)) ||
	    phys == r->phys + r->len)) {
		r->len += len;
		return (0);
	}
	ret = hammer2_fiemap_flush(fieinfo, r, 0);
	if (ret != 0)
		return (ret);
	r->logical = logical;
	r->phys = phys;
	r->len = len;
	r->flags = flags;
	return (0);
}

/*
 * Linux: the blocks in [from, *top] whose folios are tagged dirty or
 * under writeback, at most max of them, into t; *np is how many.  When t
 * fills, *top is lowered to just before the first block left out, so the
 * caller scans the tree no further than the tags it read.
 */
static void
hammer2_fiemap_tags(struct address_space *mapping, loff_t from, loff_t *top,
    u32 bsize, loff_t *t, int max, int *np)
{
	loff_t pos;
	int n = 0;

	while (from <= *top &&
	    (pos = hammer2_seek_tagged(mapping, from, *top)) >= 0) {
		pos &= ~((loff_t)bsize - 1);
		if (n == max) {
			*top = pos - 1;
			break;
		}
		t[n++] = pos;
		from = pos + bsize;
	}
	*np = n;
}

static int
hammer2_fiemap(struct inode *inode, struct fiemap_extent_info *fieinfo,
	u64 start, u64 len)
{
	struct address_space *mapping = inode->i_mapping;
	struct hammer2_fiemap_run run = { 0 };
	struct hammer2_seek_req r = { 0 };
	struct hammer2_fiemap_ref *v;
	loff_t *t;
	u32 bsize = i_blocksize(inode);
	loff_t isize, cur, end, cend, next;
	u64 llen, plen;
	u32 flags;
	bool tagged;
	int error, ret = 0, i, j, n, nt;

	if (hammer2_lease_down(VTOI(inode)->pmp))
		return (-EIO);	/* a lease holder past its bound */
	error = hammer2_inode_revalidate(inode, 0);	/* Linux */
	if (error)
		return (hammer2_vfs_errno(error));
	error = fiemap_prep(inode, fieinfo, start, &len, 0);
	if (error)
		return (error);
	v = kvmalloc_array(HAMMER2_FIEMAP_REFS, sizeof(*v), GFP_KERNEL);
	t = kvmalloc_array(HAMMER2_FIEMAP_REFS, sizeof(*t), GFP_KERNEL);
	if (v == NULL || t == NULL) {
		kvfree(v);
		kvfree(t);
		return (-ENOMEM);
	}

	inode_lock_shared(inode);
	isize = i_size_read(inode);
	/*
	 * A file of HAMMER2_EMBEDDED_BYTES or less keeps its data in the
	 * inode and has no data block.  As the seek answers it whole, it is
	 * one extent from 0, reported as btrfs reports an inline extent,
	 * FIEMAP_EXTENT_DATA_INLINE at physical 0.
	 */
	if (VTOI(inode)->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) {
		if (start < (u64)isize)
			ret = fiemap_fill_next_extent(fieinfo, 0, 0, isize,
			    FIEMAP_EXTENT_DATA_INLINE | FIEMAP_EXTENT_LAST);
		error = 0;
		goto out;
	}
	cur = (loff_t)start & ~((loff_t)bsize - 1);
	end = (start + len > (u64)isize || start + len < start) ? isize :
	    (loff_t)(start + len);
	r.mode = HAMMER2_SEEK_MODE_MAP;
	r.v = v;
	r.max = HAMMER2_FIEMAP_REFS;
	while (cur < end) {
		cend = end - 1;
		tagged = hammer2_seek_cached(mapping);
		/*
		 * The tags are read before the tree, as SEEK_DATA reads them.
		 * A folio leaves its tags only after its chain is in the
		 * tree, or after a failed writeback, whose block the map
		 * lists as the seek calls it data (hammer2_seek_data_hole()).
		 * So a block tagged here is either in the tree read
		 * that follows, which is the answer reported, or DELALLOC; a
		 * tag read after the tree read could find a writeback that
		 * ended between the two and call its block neither.  At most
		 * HAMMER2_FIEMAP_REFS tagged blocks are kept, and the tree read
		 * ends before the first one left out.
		 */
		nt = 0;
		if (tagged) {
			hammer2_fiemap_tags(mapping, cur, &cend, bsize, t,
			    HAMMER2_FIEMAP_REFS, &nt);
			HAMMER2_DEBUG_HOLD(hammer2_seek_tag_hold_ms, "seek tag");
		}
		r.key_beg = (hammer2_key_t)cur;
		r.key_end = (hammer2_key_t)cend;
		error = hammer2_seek_tree(inode, &r);
		if (error != 0)
			break;
		n = r.n;
		next = (n == HAMMER2_FIEMAP_REFS) ? (loff_t)r.key : cend + 1;
		for (i = 0, j = 0; i <= n && ret == 0; ++i) {
			loff_t gap_end = (i < n) ? (loff_t)v[i].key - 1 : next - 1;

			/* a tag under a chain read below cur is the chain's */
			for (; j < nt && t[j] <= gap_end && ret == 0; ++j)
				if (t[j] >= cur)
					ret = hammer2_fiemap_add(fieinfo, &run,
					    t[j], 0, bsize,
					    FIEMAP_EXTENT_MERGED |
					    FIEMAP_EXTENT_DELALLOC);
			if (ret != 0 || i == n)
				break;
			llen = (u64)1 << v[i].keybits;
			flags = FIEMAP_EXTENT_MERGED;
			plen = 0;
			if (v[i].poff == HAMMER2_BMAP_UNKNOWN ||
			    (v[i].poff & ~HAMMER2_OFF_MASK_RADIX) == 0)
				flags |= FIEMAP_EXTENT_UNKNOWN;
			else if (v[i].poff & HAMMER2_OFF_MASK_RADIX)
				plen = (u64)1 << (v[i].poff &
				    HAMMER2_OFF_MASK_RADIX);
			if (!(flags & FIEMAP_EXTENT_UNKNOWN) &&
			    (HAMMER2_DEC_COMP(v[i].methods) != HAMMER2_COMP_NONE ||
			    plen != llen))
				flags |= FIEMAP_EXTENT_ENCODED;
			ret = hammer2_fiemap_add(fieinfo, &run, v[i].key,
			    (flags & FIEMAP_EXTENT_UNKNOWN) ? 0 :
			    v[i].poff & ~HAMMER2_OFF_MASK_RADIX, llen, flags);
			cur = (loff_t)(v[i].key + llen);
		}
		if (ret != 0)
			break;
		cur = next;
	}
	if (error == 0 && ret == 0)
		ret = hammer2_fiemap_flush(fieinfo, &run,
		    run.logical + run.len >= (u64)isize ? FIEMAP_EXTENT_LAST : 0);
out:
	inode_unlock_shared(inode);
	kvfree(t);
	kvfree(v);
	if (error != 0)
		return (hammer2_vfs_errno(error));
	return (ret < 0 ? ret : 0);
}

/* Linux: the blocks hammer2_getattr() reports, of 512 bytes. */
static u64
hammer2_file_blocks(struct inode *inode)
{
	hammer2_inode_t *ip = VTOI(inode);
	u64 count = hammer2_inode_data_count(ip);
	u64 bytes;

	/* The sum below is at most the file's size: nothing to add up for it. */
	if (count >= round_up((u64)i_size_read(inode), 512))
		return (count >> 9);
	bytes = hammer2_tagged_bytes(inode);
	smp_rmb();	/* with folio_end_writeback(), after wb_bytes' add */
	bytes += atomic64_read(&ip->wb_bytes);
	if (S_ISREG(inode->i_mode) &&
	    (READ_ONCE(ip->meta.op_flags) & HAMMER2_OPFLAG_DIRECTDATA))
		bytes += HAMMER2_EMBEDDED_BYTES;
	bytes = round_up(min_t(u64, bytes, i_size_read(inode)), 512);

	return (max_t(u64, bytes, hammer2_inode_data_count(ip)) >> 9);
}

/*
 * Linux: the block count, computed per call.
 *
 * st_blocks is how du, cp --sparse and every backup tool decide what a
 * file occupies, and i_blocks is what generic_fillattr() copies into
 * it.  On the media the value is the inode's own blockref counter, which
 * only the flush maintains, so what is written and not yet flushed is
 * counted from the page cache beside it (hammer2_file_blocks()).
 *
 * hammer2_igetv() sets i_blocks once, when the inode is first read in.
 * A file that then grows in this mount keeps reporting the allocation it
 * had at that moment: measured on a fresh volume, a 512 KiB file written
 * in one mount reported 0 blocks of 512, and the same file reported 1056
 * after a remount, which is where the number on media is read back.
 * Upstream has no such window, because hammer2_getattr() computes
 * va_bytes inside getattr() and every stat therefore re-derives it.
 *
 * So this is upstream's arrangement rather than a new one: getattr
 * recomputes both fields the same way hammer2_getattr() does, and the
 * assignment in hammer2_igetv() stays for the inode's first reader.
 */
static int
hammer2_getattr(const struct mnt_idmap *idmap, const struct path *path,
	struct kstat *stat, u32 request_mask __maybe_unused,
	unsigned int flags)
{
	struct inode *inode = d_inode(path->dentry);
	hammer2_inode_t *ip = VTOI(inode);
	int error;

	if (!(flags & AT_STATX_DONT_SYNC)) {	/* Linux */
		error = (flags & AT_STATX_FORCE_SYNC) ?
		    hammer2_inode_revalidate(inode, 0) :
		    hammer2_attr_revalidate(inode);
		if (error)
			return (hammer2_vfs_errno(error));
	}
	generic_fillattr(idmap, request_mask, inode, stat);

	/*
	 * The same two lines hammer2_igetv() writes at instantiation,
	 * repeated here because stat is answered from the inode's cached
	 * meta and that meta moves as the file does.
	 *
	 * Linux: data_count moves only when the inode is flushed, so a file
	 * written into the page cache, or written back and not yet flushed,
	 * read 0 blocks, and tar and cp read a file of 0 blocks as all holes
	 * (xfstests generic/614, which runs here since fiemap reports such
	 * blocks as delalloc).  XFS and btrfs add their delayed allocation to
	 * the count.  Here the page cache's tagged folios stand in for it, and
	 * wb_bytes for what writeback has written since the inode's last
	 * flush.  A byte moves from the first to the second to data_count and
	 * is in one of them throughout, so they are read in that order.  The
	 * larger of the sum, which the file's size bounds, and data_count is
	 * reported: a rewrite of allocated blocks is not counted twice, and a
	 * file with data not yet flushed never reads 0.
	 *
	 * Linux: a file kept in its inode takes no block, and its sectors
	 * are counted as ext4 counts inline data, for the same programs: a
	 * file of 512 bytes and 0 blocks is one hole to them for good.
	 *
	 * Linux: the inode's lock is a saver's for as long as its commit
	 * takes, so the count is read without it.  The bytes can go from one
	 * place to the next between two of the reads, or into the inode and
	 * out of it, so a file that has a size and read 0 is read again under
	 * the lock.
	 */
	if (S_ISDIR(inode->i_mode)) {
		stat->blocks = HAMMER2_INODE_BYTES >> 9;
		return (0);
	}
	stat->blocks = hammer2_file_blocks(inode);
	if (stat->blocks == 0 && i_size_read(inode)) {
		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		stat->blocks = hammer2_file_blocks(inode);
		hammer2_inode_unlock(ip);
	}

	return (0);
}

/*
 * The kernel asks for a modification stamp here, from file_update_time()
 * under write(2), a write through a mapping (filemap_page_mkwrite()) and
 * a write into a fifo (pipe_write()), and for an access stamp from
 * touch_atime().  Without it generic_update_time() stamped the VFS inode
 * from the kernel's clock and the media never heard of a write through a
 * mapping, so its file read the old mtime back after a remount, and a
 * write(2) copied the kernel's stamp to the media after the fact, where
 * two writers could leave stat with one writer's stamp and the media
 * with the other's.  The stamp is hammer2_update_time()'s, the clock
 * every stamp this filesystem stores is read from, and the VFS copy is
 * set under the lock that stores it.  The access time a read stamps is
 * not stored (the mtime-as-atime decision in doc/README.porting.md), so
 * that one stays the kernel's, set in memory without making the inode dirty,
 * as there is no ->write_inode to clean it and the dirty list's lock is the
 * whole device's; under HAMMER2_ATIME it is stored like the
 * others, since a build that reports the stored atime and never stores a
 * read's reads the create's back after every remount.  A nowait write
 * cannot take the inode lock, which is the answer generic_update_time()
 * gives for a filesystem that dirties its inodes itself.
 */
static int
hammer2_vfs_update_time(struct inode *inode, enum fs_update_time type,
    unsigned int flags)
{
	hammer2_inode_t *ip = VTOI(inode);
	struct timespec64 ts;
	uint64_t now;

#ifndef HAMMER2_ATIME
	if (type != FS_UPD_CMTIME)
		return (min(inode_update_time(inode, type, flags), 0));
#endif
	if (flags & IOCB_NOWAIT)
		return (-EAGAIN);
	if (hammer2_pfs_refuses(ip->pmp))
		return (-EIO);
	if (hammer2_rdonly(inode))
		return (-EROFS);
	hammer2_trans_init(ip->pmp, 0);
	hammer2_mtx_ex(&ip->lock);
	hammer2_update_time(&now);
	hammer2_inode_touch(ip);	/* who else stamps marks the change */
	hammer2_time_to_timespec(now, &ts);
	if (type == FS_UPD_ATIME) {
		ip->meta.atime = now;
		inode_set_atime_to_ts(inode, ts);
	} else {
		ip->meta.mtime = now;
		ip->meta.ctime = now;
		inode_set_mtime_to_ts(inode, inode_set_ctime_to_ts(inode, ts));
	}
	hammer2_mtx_unlock(&ip->lock);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);
	return (0);
}

const struct inode_operations hammer2_file_iops = {
	.setattr	= hammer2_vop_setattr,
	.getattr	= hammer2_getattr,		/* Linux */
	.update_time	= hammer2_vfs_update_time,	/* Linux */
	.fiemap		= hammer2_fiemap,		/* Linux */
};

/*
 * A symlink's target is its file data, the first HAMMER2_EMBEDDED_BYTES
 * of it in the inode and the rest in data blocks, and every port reads
 * it that way: hammer2_vop_readlink() calls hammer2_read_file(), as the
 * NetBSD port's hammer2_readlink() does.  On Linux that is page_get_link()
 * over the same ->read_folio a regular file uses, so the symlink carries
 * the file mapping and the inode is marked nohighmem, which
 * page_get_link() asserts.
 *
 * Linux: a lease holder past its bound answers EIO, as XFS's readlink does
 * after a shutdown, ahead of page_get_link(), which serves a cached page
 * without ->read_folio.
 */
static const char *
hammer2_get_link(struct dentry *dentry, struct inode *inode,
    struct delayed_call *done)
{
	int error;

	if (dentry == NULL)	/* RCU, where VTOI(inode) may be freed; as XFS */
		return (ERR_PTR(-ECHILD));
	if (hammer2_lease_down(VTOI(inode)->pmp))
		return (ERR_PTR(-EIO));
	error = hammer2_inode_revalidate(inode, 0);	/* Linux */
	if (error)
		return (ERR_PTR(hammer2_vfs_errno(error)));
	return (page_get_link(dentry, inode, done));
}

const struct inode_operations hammer2_symlink_iops = {
	.get_link	= hammer2_get_link,		/* Linux */
	.getattr	= hammer2_getattr,		/* Linux */
	.update_time	= hammer2_vfs_update_time,	/* Linux */
	.setattr	= hammer2_vop_setattr,
};

/*
 * A device node, fifo or socket: its file operations are the kernel's,
 * from init_special_inode(), and only its attributes are this
 * filesystem's.
 */
const struct inode_operations hammer2_special_iops = {
	.getattr	= hammer2_getattr,		/* Linux */
	.update_time	= hammer2_vfs_update_time,	/* Linux */
	.setattr	= hammer2_vop_setattr,
};
