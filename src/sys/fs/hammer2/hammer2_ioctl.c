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
#include "hammer2_ioctl.h"
#include "hammer2_mount.h"

#include <linux/uaccess.h>	/* XXX Linux: copy_to_user; was sys/filio.h and geom/geom.h */

/*
 * Return 1 if read-only mounted otherwise 0.  DragonFly allows bwrite(9)
 * against a read-only mounted device, but FreeBSD does not.
 */
static int
hammer2_is_rdonly(const struct super_block *mp)	/* XXX Linux: was struct mount */
{
	if (sb_rdonly(mp)) {	/* XXX Linux: was mnt_flag & MNT_RDONLY */
		hprintf("read-only mounted\n");
		return (1);
	}

	return (0);
}

static int hammer2_ioctl_recluster(hammer2_inode_t *ip, void *data);

/*
 * Retrieve ondisk version.
 */
static int
hammer2_ioctl_version_get(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_version_t *v = data;
	hammer2_dev_t *hmp = ip->pmp->pfs_hmps[0];

	if (hmp == NULL)
		return (EINVAL);

	if (hmp)
		v->version = hmp->voldata.version;
	else
		v->version = -1;

	return (0);
}

static int
hammer2_ioctl_recluster(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_recluster_t *recl = data;
	struct file *fp;
	hammer2_cluster_t *cluster;
	int error;

	fp = holdfp(curthread, recl->fd, -1);
	if (fp) {
		/*
		 * XXX Linux: upstream pins the mount with VFS_ROOT() and
		 * vput() around the reconnect.  The ioctl runs on an open
		 * file of this super block, which pins it for the call.
		 */
		error = 0;
		if (error == 0) {
			/*
			 * XXX Linux: upstream hands the descriptor to the
			 * focus's device.  With a remote master registered
			 * the focus is a proxy on the connection device, and
			 * after a detach the focus is cleared, so the socket
			 * goes to the first slot on a block device, the pick
			 * hammer2_vfs_statfs() makes, and no focus is read
			 * (doc/CLUSTER_PROTOCOL_DESIGN.md, the seven ioctls).
			 */
			hammer2_dev_t *hmp = hammer2_pfs_first_bdev(ip->pmp);

			cluster = &ip->pmp->iroot->cluster;
			if (hmp != NULL) {
				/* XXX Linux: the intake's errno, was 0 */
				error = hammer2_cluster_reconnect(hmp, fp,
				    &recl->tls);
			} else {
				kprintf("hammer2: recluster: "
					"nchains=%d no block device\n",
					cluster->nchains);
				error = EINVAL;
			}
		}
	} else {
		error = EINVAL;
	}
	return error;
}

/*
 * Retrieve information about a remote
 */
static int
hammer2_ioctl_remote_scan(hammer2_inode_t *ip, void *data)
{
	hammer2_dev_t *hmp;
	hammer2_ioc_remote_t *remote = data;
	int copyid = remote->copyid;

	hmp = hammer2_pfs_first_bdev(ip->pmp);	/* XXX Linux: was pfs_hmps[0] */
	if (hmp == NULL)
		return (EINVAL);

	if (copyid < 0 || copyid >= HAMMER2_COPYID_COUNT)
		return (EINVAL);

	hammer2_voldata_lock(hmp);
	remote->copy1 = hmp->voldata.copyinfo[copyid];

	/*
	 * Adjust nextid (GET only)
	 *
	 * XXX Linux: under the volume data lock; upstream reads copyinfo[]
	 * after the unlock, beside an ADD or DEL that writes it.
	 */
	while (++copyid < HAMMER2_COPYID_COUNT &&
	       hmp->voldata.copyinfo[copyid].copyid == 0) {
		;
	}
	hammer2_voldata_unlock(hmp);
	if (copyid == HAMMER2_COPYID_COUNT)
		remote->nextid = -1;
	else
		remote->nextid = copyid;

	return(0);
}

/*
 * XXX Linux: the fields a row carries from userland, checked before the
 * row reaches the volume header (HAMMER2_AGENT_HANDOFF.md's validation
 * list): the strings are terminated, the type is one the format names
 * and the flags are the bits the format defines.  Upstream copies the
 * structure as it arrives.
 */
static int
hammer2_ioctl_remote_check(hammer2_volconf_t *copy)
{
	copy->label[sizeof(copy->label) - 1] = 0;
	copy->path[sizeof(copy->path) - 1] = 0;
	if (copy->remote_pfs_type >= HAMMER2_PFSTYPE_MAX)
		return (EINVAL);
	if (copy->flags & ~(DMSG_VOLF_ENABLED | DMSG_VOLF_INPROG))
		return (EINVAL);
	return (0);
}

/*
 * XXX Linux: whether row copyid, in use, is the last row, or the last MASTER
 * row, of a cluster this member has granted a term in.  Removing the last
 * row carries the term away, and an add would bring it back as zero, a term
 * this member could grant twice (doc/LEASE_PROTOCOL_DESIGN.md, section 12);
 * removing the last MASTER row takes this member out of the cluster, which an
 * ADD asks for by that row's type NONE and nothing does by the way.  With
 * the cluster's PFS deleted from this device its record is of no tree, and the
 * rows go.  Under hammer2_mntlk, and the caller holds the volume data lock.
 */
static int
hammer2_ioctl_remote_holds_term(hammer2_dev_t *hmp, int copyid)
{
	hammer2_volconf_t *v = &hmp->voldata.copyinfo[copyid];
	const struct uuid clid = v->pfs_clid;	/* the row is packed */
	hammer2_volconf_t *o, rec;
	hammer2_pfs_t *pmp;
	int i, n;

	if (v->copyid == 0)
		return (0);
	n = hammer2_lease_read_locked(hmp, &v->pfs_clid, &rec);
	if (rec.lease_term == 0)
		return (0);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry)
		if (bcmp(&pmp->pfs_clid, &clid, sizeof(clid)) == 0)
			break;
	if (pmp == NULL)
		return (0);
	if (n == 1 || v->remote_pfs_type != HAMMER2_PFSTYPE_MASTER)
		return (n == 1);
	for (i = 1; i < HAMMER2_COPYID_COUNT - 1; ++i) {
		o = &hmp->voldata.copyinfo[i];
		if (i != copyid && o->copyid &&
		    o->remote_pfs_type == HAMMER2_PFSTYPE_MASTER &&
		    bcmp(&o->pfs_clid, &v->pfs_clid, sizeof(o->pfs_clid)) == 0)
			return (0);
	}
	return (1);
}

/*
 * Linux: whether this host holds the cluster's term, or is being elected to
 * it.  Its peers renew a term by the link's key and not by a row, so a holder
 * that left would keep it and wait for copies it no longer takes.  Under
 * hammer2_mntlk.
 */
static int
hammer2_ioctl_remote_held(const struct uuid *clid)
{
	hammer2_pfs_t *pmp;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry)
		if (pmp->lease_holder &&
		    bcmp(&pmp->pfs_clid, clid, sizeof(*clid)) == 0)
			return (1);
	return (0);
}

/*
 * Linux: whether the cluster's MASTER on this device has files, as the row
 * that makes it a member is written: they came from no holder, so its
 * record starts above a blank member's and no pass replaces them
 * (hammer2_disk.h, HAMMER2_LEASE_CUT_OWN).  At a later row a member's
 * first pass may have copied some.  hammer2_lease_joins_writer() refused
 * a PFS mounted read-write, so the root is as its last flush left it, or
 * as the mount of its device read it.  Under hammer2_mntlk.
 */
static int
hammer2_lease_owns_files(hammer2_dev_t *hmp, const struct uuid *clid)
{
	hammer2_pfs_t *pmp;
	int i, j, n = 0;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (pmp->iroot == NULL ||
		    bcmp(&pmp->pfs_clid, clid, sizeof(*clid)) != 0)
			continue;
		i = hammer2_lease_slot(pmp);
		if (i < 0 || pmp->pfs_hmps[i] != hmp)
			continue;
		hammer2_spin_sh(&pmp->blockset_spin);
		for (j = 0; j < HAMMER2_SET_COUNT; ++j)
			n += pmp->pfs_iroot_blocksets[i].blockref[j].type !=
			    HAMMER2_BREF_TYPE_EMPTY;
		hammer2_spin_unsh(&pmp->blockset_spin);
	}
	return (n != 0);
}

/*
 * Add new remote entry
 */
static int
hammer2_ioctl_remote_add(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_remote_t *remote = data;
	hammer2_volconf_t rec;	/* XXX Linux: the lease record */
	struct uuid clid;	/* XXX Linux */
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_dev_t *hmp;
	int copyid = remote->copyid;
	int error = 0;

	hmp = hammer2_pfs_first_bdev(pmp);	/* XXX Linux: was pfs_hmps[0] */
	if (hmp == NULL)
		return (EINVAL);
	/*
	 * XXX Linux: copyids 0 and 255 are reserved (hammer2_disk.h, beside
	 * copyinfo[]): 0 is an empty slot and 255 the local media.  Upstream
	 * stores a row under either, and its pick below reaches 255.
	 */
	if (copyid == 0 || copyid >= HAMMER2_COPYID_COUNT - 1)
		return (EINVAL);
	if (hammer2_ioctl_remote_check(&remote->copy1))	/* XXX Linux */
		return (EINVAL);
	if (hmp->rdonly)	/* XXX Linux: a row is a volume header write */
		return (EROFS);
	if (hammer2_dev_in_error(hmp))	/* Linux */
		return (EIO);

	hammer2_lk_ex(&hammer2_mntlk);	/* Linux: no mount in between */
	if (hammer2_lease_joins_writer(hmp, &remote->copy1)) {
		hammer2_lk_unlock(&hammer2_mntlk);
		return (EBUSY);
	}
	hammer2_voldata_lock(hmp);
	if (copyid < 0) {
		/* XXX Linux: to 254, was HAMMER2_COPYID_COUNT */
		for (copyid = 1; copyid < HAMMER2_COPYID_COUNT - 1; ++copyid) {
			if (hmp->voldata.copyinfo[copyid].copyid == 0)
				break;
		}
		if (copyid == HAMMER2_COPYID_COUNT - 1) {
			error = ENOSPC;
			goto failed;
		}
	}
	/*
	 * XXX Linux: the lease record is the volume's, not userland's
	 * (doc/LEASE_PROTOCOL_DESIGN.md, section 12): a row takes the
	 * record its cluster's rows already carry, which keeps it over a
	 * row of the cluster written again and gives it to a second row, and
	 * userland's bytes for it are ignored.  A cluster with no row here
	 * starts at zero.  A row written over another cluster's row deletes
	 * that row, and is refused as its delete would be, and so is one
	 * that turns a MASTER row into another type's.  NONE is how a member
	 * leaves its cluster (hammer2_lease_left_locked()), the holder once
	 * it is mounted read-only.
	 */
	clid = remote->copy1.pfs_clid;		/* the row is packed */
	if ((bcmp(&hmp->voldata.copyinfo[copyid].pfs_clid,
	    &remote->copy1.pfs_clid, sizeof(remote->copy1.pfs_clid)) != 0 ||
	    (hmp->voldata.copyinfo[copyid].remote_pfs_type ==
	    HAMMER2_PFSTYPE_MASTER &&
	    remote->copy1.remote_pfs_type != HAMMER2_PFSTYPE_MASTER &&
	    (remote->copy1.remote_pfs_type != HAMMER2_PFSTYPE_NONE ||
	    hammer2_ioctl_remote_held(&clid)))) &&
	    hammer2_ioctl_remote_holds_term(hmp, copyid)) {
		error = EBUSY;
		goto failed;
	}
	/*
	 * XXX Linux: a member that left does not come back.  It may have
	 * written a term of its own since, whose number and record could lead
	 * the cluster's and put its tree over acknowledged writes.
	 */
	if (remote->copy1.remote_pfs_type == HAMMER2_PFSTYPE_MASTER &&
	    hammer2_lease_left_locked(hmp, &clid)) {
		error = EBUSY;
		goto failed;
	}
	hammer2_lease_read_locked(hmp, &remote->copy1.pfs_clid, &rec);
	remote->copy1.lease_term = rec.lease_term;
	remote->copy1.lease_data_term = rec.lease_data_term;
	remote->copy1.lease_flags = rec.lease_flags;
	remote->copy1.lease_cut = rec.lease_cut;
	if (remote->copy1.remote_pfs_type == HAMMER2_PFSTYPE_MASTER &&
	    hammer2_lease_members_locked(hmp, &clid) == 0 &&
	    rec.lease_term == 0 && rec.lease_data_term == 0 &&
	    rec.lease_cut == 0 && hammer2_lease_owns_files(hmp, &clid))
		remote->copy1.lease_cut = HAMMER2_LEASE_CUT_OWN;
	hammer2_voldata_modify(hmp);
	remote->copy1.copyid = copyid;
	hmp->voldata.copyinfo[copyid] = remote->copy1;
	hammer2_volconf_update(hmp, copyid);
failed:
	hammer2_voldata_unlock(hmp);
	if (error == 0)		/* Linux: a replica by its rows (R1) */
		hammer2_lease_replica_update();
	hammer2_lk_unlock(&hammer2_mntlk);
	return (error);
}

/*
 * Delete existing remote entry
 */
static int
hammer2_ioctl_remote_del(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_remote_t *remote = data;
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_dev_t *hmp;
	int copyid = remote->copyid;
	int error = 0;

	hmp = hammer2_pfs_first_bdev(pmp);	/* XXX Linux: was pfs_hmps[0] */
	if (hmp == NULL)
		return (EINVAL);
	/* XXX Linux: 0 and 255 are reserved, as in the ADD above */
	if (copyid == 0 || copyid >= HAMMER2_COPYID_COUNT - 1)
		return (EINVAL);
	if (hmp->rdonly)	/* XXX Linux */
		return (EROFS);
	if (hammer2_dev_in_error(hmp))	/* Linux */
		return (EIO);
	remote->copy1.path[sizeof(remote->copy1.path) - 1] = 0;
	hammer2_lk_ex(&hammer2_mntlk);	/* Linux: as the ADD above */
	hammer2_voldata_lock(hmp);
	if (copyid < 0) {
		/* XXX Linux: to 254, was HAMMER2_COPYID_COUNT */
		for (copyid = 1; copyid < HAMMER2_COPYID_COUNT - 1; ++copyid) {
			if (hmp->voldata.copyinfo[copyid].copyid == 0)
				continue;
			if (strcmp(remote->copy1.path,
			    hmp->voldata.copyinfo[copyid].path) == 0) {
				break;
			}
		}
		if (copyid == HAMMER2_COPYID_COUNT - 1) {
			error = ENOENT;
			goto failed;
		}
	} else if (hmp->voldata.copyinfo[copyid].copyid == 0) {
		/* XXX Linux: an empty row is not there, as by path above */
		error = ENOENT;
		goto failed;
	}
	if (hammer2_ioctl_remote_holds_term(hmp, copyid)) {	/* XXX Linux */
		error = EBUSY;
		goto failed;
	}
	hammer2_voldata_modify(hmp);
	hmp->voldata.copyinfo[copyid].copyid = 0;
	hammer2_volconf_update(hmp, copyid);
failed:
	hammer2_voldata_unlock(hmp);
	if (error == 0)		/* Linux: as the ADD above */
		hammer2_lease_replica_update();
	hammer2_lk_unlock(&hammer2_mntlk);
	return (error);
}

/*
 * Replace existing remote entry
 */
static int
hammer2_ioctl_remote_rep(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_remote_t *remote = data;
	hammer2_dev_t *hmp;
	int copyid = remote->copyid;

	hmp = hammer2_pfs_first_bdev(ip->pmp);	/* XXX Linux: was pfs_hmps[0] */
	if (hmp == NULL)
		return (EINVAL);
	if (copyid < 0 || copyid >= HAMMER2_COPYID_COUNT)
		return (EINVAL);
	if (hmp->rdonly)	/* XXX Linux: as ADD and DEL */
		return (EROFS);
	if (hammer2_dev_in_error(hmp))	/* Linux */
		return (EIO);

	hammer2_voldata_lock(hmp);
	hammer2_voldata_modify(hmp);
	/*hammer2_volconf_update(hmp, copyid);*/
	hammer2_voldata_unlock(hmp);

	return(0);
}

/*
 * Retrieve communications socket
 */
static int
hammer2_ioctl_socket_get(hammer2_inode_t *ip, void *data)
{
	return (EOPNOTSUPP);
}

/*
 * Set communications socket for connection
 */
static int
hammer2_ioctl_socket_set(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_remote_t *remote = data;
	hammer2_dev_t *hmp;
	int copyid = remote->copyid;

	hmp = hammer2_pfs_first_bdev(ip->pmp);	/* XXX Linux: was pfs_hmps[0] */
	if (hmp == NULL)
		return (EINVAL);
	if (copyid < 0 || copyid >= HAMMER2_COPYID_COUNT)
		return (EINVAL);

	hammer2_voldata_lock(hmp);
	hammer2_voldata_unlock(hmp);

	return(0);
}

/*
 * Used to scan and retrieve PFS information.  PFS's are directories under
 * the super-root.
 *
 * To scan PFSs pass name_key=0.  The function will scan for the next
 * PFS and set all fields, as well as set name_next to the next key.
 * When no PFSs remain, name_next is set to (hammer2_key_t)-1.
 *
 * To retrieve a particular PFS by key, specify the key but note that
 * the ioctl will return the lowest key >= specified_key, so the caller
 * must verify the key.
 *
 * To retrieve the PFS associated with the file descriptor, pass
 * name_key set to (hammer2_key_t)-1.
 */
static int
hammer2_ioctl_pfs_get(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_pfs_t *pfs = data;
	hammer2_dev_t *hmp = ip->pmp->pfs_hmps[0];
	const hammer2_inode_data_t *ripdata;
	hammer2_chain_t *chain, *parent;
	hammer2_key_t key_next, save_key;
	int error = 0;

	if (hmp == NULL)
		return (EINVAL);

	save_key = pfs->name_key;

	if (save_key == (hammer2_key_t)-1) {
		hammer2_inode_lock(ip->pmp->iroot, 0);
		parent = NULL;
		chain = hammer2_inode_chain(ip->pmp->iroot, 0,
		    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	} else {
		hammer2_inode_lock(hmp->spmp->iroot, 0);
		parent = hammer2_inode_chain(hmp->spmp->iroot, 0,
		    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
		chain = hammer2_chain_lookup(&parent, &key_next, pfs->name_key,
		    HAMMER2_KEY_MAX, &error, HAMMER2_LOOKUP_SHARED);
	}

	/* Locate next PFS. */
	while (chain) {
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE)
			break;
		if (parent == NULL) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			chain = NULL;
			break;
		}
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    HAMMER2_KEY_MAX, &error, HAMMER2_LOOKUP_SHARED);
	}
	error = hammer2_error_to_errno(error);

	/* Load the data being returned by the ioctl. */
	if (chain && chain->error == 0) {
		ripdata = &chain->data->ipdata;
		pfs->name_key = ripdata->meta.name_key;
		pfs->pfs_type = ripdata->meta.pfs_type;
		pfs->pfs_subtype = ripdata->meta.pfs_subtype;
		pfs->pfs_clid = ripdata->meta.pfs_clid;
		pfs->pfs_fsid = ripdata->meta.pfs_fsid;
		KKASSERT(ripdata->meta.name_len < sizeof(pfs->name));
		bcopy(ripdata->filename, pfs->name, ripdata->meta.name_len);
		pfs->name[ripdata->meta.name_len] = 0;
		ripdata = NULL; /* safety */

		/*
		 * Calculate name_next, if any.  We are only accessing
		 * chain->bref so we can ignore chain->error (if the key
		 * is used later it will error then).
		 */
		if (parent == NULL) {
			pfs->name_next = (hammer2_key_t)-1;
		} else {
			chain = hammer2_chain_next(&parent, chain, &key_next,
			    HAMMER2_KEY_MAX, &error, HAMMER2_LOOKUP_SHARED);
			error = hammer2_error_to_errno(error);	/* Linux */
			if (chain)
				pfs->name_next = chain->bref.key;
			else
				pfs->name_next = (hammer2_key_t)-1;
		}
	} else {
		/* XXX Linux: upstream answers ENOENT for a PFS it cannot read. */
		if (chain && error == 0)
			error = hammer2_error_to_errno(chain->error);
		pfs->name_next = (hammer2_key_t)-1;
		if (error == 0)
			error = ENOENT;
	}

	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}

	if (save_key == (hammer2_key_t)-1)
		hammer2_inode_unlock(ip->pmp->iroot);
	else
		hammer2_inode_unlock(hmp->spmp->iroot);

	return (error);
}

/*
 * Find a specific PFS by name.
 */
static int
hammer2_ioctl_pfs_lookup(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_pfs_t *pfs = data;
	hammer2_dev_t *hmp = ip->pmp->pfs_hmps[0];
	const hammer2_inode_data_t *ripdata;
	hammer2_chain_t *chain, *parent;
	hammer2_key_t key_next, lhc;
	size_t len;
	int error = 0;

	if (hmp == NULL)
		return (EINVAL);

	hammer2_inode_lock(hmp->spmp->iroot, HAMMER2_RESOLVE_SHARED);
	parent = hammer2_inode_chain(hmp->spmp->iroot, 0,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);

	pfs->name[sizeof(pfs->name) - 1] = 0;
	len = strlen(pfs->name);
	lhc = hammer2_dirhash(pfs->name, len);

	chain = hammer2_chain_lookup(&parent, &key_next, lhc,
	    lhc + HAMMER2_DIRHASH_LOMASK, &error, HAMMER2_LOOKUP_SHARED);
	while (chain) {
		if (hammer2_chain_dirent_test(chain, pfs->name, len))
			break;
		chain = hammer2_chain_next(&parent, chain, &key_next,
		    lhc + HAMMER2_DIRHASH_LOMASK, &error,
		    HAMMER2_LOOKUP_SHARED);
	}
	error = hammer2_error_to_errno(error);

	/* Load the data being returned by the ioctl. */
	if (chain && chain->error == 0) {
		KKASSERT(chain->bref.type == HAMMER2_BREF_TYPE_INODE);
		ripdata = &chain->data->ipdata;
		pfs->name_key = ripdata->meta.name_key;
		pfs->pfs_type = ripdata->meta.pfs_type;
		pfs->pfs_subtype = ripdata->meta.pfs_subtype;
		pfs->pfs_clid = ripdata->meta.pfs_clid;
		pfs->pfs_fsid = ripdata->meta.pfs_fsid;

		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	} else if (chain) {
		/*
		 * XXX Linux: upstream leaves a matched chain with an error
		 * locked and referenced, and reports the name absent.
		 */
		if (error == 0)
			error = hammer2_error_to_errno(chain->error);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	} else if (error == 0) {
		error = ENOENT;
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}

	hammer2_inode_unlock(hmp->spmp->iroot);

	return (error);
}

/*
 * Create a new PFS under the super-root.
 */
static int
hammer2_ioctl_pfs_create(hammer2_inode_t *ip, void *data)
{
	hammer2_inode_data_t *nipdata;
	hammer2_chain_t *nchain;
	hammer2_dev_t *hmp, *force_local;
	hammer2_ioc_pfs_t *pfs = data;
	hammer2_inode_t *nip = NULL;
	hammer2_pfs_t *xpmp;	/* Linux */
	hammer2_volconf_t rec;	/* Linux */
	hammer2_tid_t mtid;
	int error;

	hmp = ip->pmp->pfs_hmps[0];
	if (hmp == NULL)
		return (EINVAL);

	if (pfs->name[0] == 0)
		return (EINVAL);
	pfs->name[sizeof(pfs->name) - 1] = 0;
	/* XXX Linux: the synchronization pass's names (stage 5.5, rule 5) */
	if (hammer2_remote_reserved_name(pfs->name))
		return (EINVAL);

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	/*
	 * XXX Linux: hammer2_pfsalloc() below walks and inserts into
	 * hammer2_pfslist and counts the device's mounts, which mount and
	 * unmount change under hammer2_mntlk, and a lookup shows the name
	 * free only while no other create can insert it.  Taken before the
	 * transaction, as every other holder takes it.  Upstream and the
	 * three BSD ports take no lock here.
	 */
	hammer2_lk_ex(&hammer2_mntlk);

	/*
	 * XXX Linux: a lookup that fails other than by ENOENT has not shown
	 * the name free, and the create walks the hash range by key alone,
	 * so it would insert a second PFS of the name.
	 */
	error = hammer2_ioctl_pfs_lookup(ip, pfs);
	if (error == 0)
		error = EEXIST;
	if (error != ENOENT)
		goto unlock;

	/*
	 * XXX Linux: the three BSD ports refuse every type but MASTER here,
	 * having no synchronization thread for any other type to start.
	 * This port carries hammer2_synchro.c and takes the types a cluster
	 * element can be: hammer2_pfsalloc() starts the thread a SLAVE or a
	 * soft type needs, and a single MASTER still gets none.  DragonFly
	 * tests nothing, so a caller could store NONE, which the cluster code
	 * reads as an empty slot, SUPROOT, the super-root's own type, or any
	 * byte up to 255 in a PFS root on media.
	 */
	switch (pfs->pfs_type) {
	case HAMMER2_PFSTYPE_CACHE:
	case HAMMER2_PFSTYPE_SLAVE:
	case HAMMER2_PFSTYPE_SOFT_SLAVE:
	case HAMMER2_PFSTYPE_SOFT_MASTER:
	case HAMMER2_PFSTYPE_MASTER:
		break;
	default:
		error = EINVAL;
		goto unlock;
	}
	if (pfs->pfs_subtype > HAMMER2_PFSSUBTYPE_AUTOSNAP) {	/* Linux */
		error = EINVAL;
		goto unlock;
	}
	/*
	 * Linux: a PFS of a lease member's cluster would be an element it
	 * refuses to attach (hammer2_pfsalloc()), so it is not written.  The
	 * walk looks for the member, which is listed; the new PFS is not
	 * yet (doc/LEASE_PROTOCOL_DESIGN.md, section 4, route 2).
	 */
	TAILQ_FOREACH(xpmp, &hammer2_pfslist, mntentry) {
		if (xpmp->force_local == NULL &&
		    bcmp(&xpmp->pfs_clid, &pfs->pfs_clid,
		    sizeof(xpmp->pfs_clid)) == 0 &&
		    hammer2_lease_member(xpmp, NULL)) {
			error = EBUSY;
			goto unlock;
		}
	}
	/*
	 * Linux: nor is one whose cluster's rows here still carry the record
	 * of the tree that was deleted, which would put this empty one ahead
	 * of the members that hold the cluster's.  A master's cut alone says
	 * as much, or that it has files no pass may replace
	 * (HAMMER2_LEASE_CUT_OWN); a slave votes on none and is copied anew.
	 * The rows go first.
	 */
	hammer2_voldata_lock(hmp);
	hammer2_lease_read_locked(hmp, &pfs->pfs_clid, &rec);
	hammer2_voldata_unlock(hmp);
	if (rec.lease_term ||
	    (rec.lease_cut && pfs->pfs_type == HAMMER2_PFSTYPE_MASTER)) {
		error = EBUSY;
		goto unlock;
	}

	hammer2_trans_init(hmp->spmp, HAMMER2_TRANS_ISFLUSH);
	mtid = hammer2_trans_sub(hmp->spmp);
	nip = hammer2_inode_create_pfs(hmp->spmp, pfs->name, strlen(pfs->name),
	    &error);
	if (error == 0) {
		atomic_set_int(&nip->flags, HAMMER2_INODE_NOSIDEQ);
		hammer2_inode_modify(nip);
		nchain = hammer2_inode_chain(nip, 0, HAMMER2_RESOLVE_ALWAYS);
		error = hammer2_chain_modify(nchain, mtid, 0, 0);
		KKASSERT(error == 0);
		nipdata = &nchain->data->ipdata;

		nip->meta.pfs_type = pfs->pfs_type;
		nip->meta.pfs_subtype = pfs->pfs_subtype;
		nip->meta.pfs_clid = pfs->pfs_clid;
		nip->meta.pfs_fsid = pfs->pfs_fsid;
		nip->meta.op_flags |= HAMMER2_OPFLAG_PFSROOT;

		/*
		 * Set default compression and check algorithm.  This
		 * can be changed later.
		 *
		 * Do not allow compression on PFS's with the special name
		 * "boot", the boot loader can't decompress (yet).
		 */
		nip->meta.comp_algo =
		    HAMMER2_ENC_ALGO(HAMMER2_COMP_DEFAULT);
		nip->meta.check_algo =
		    HAMMER2_ENC_ALGO(HAMMER2_CHECK_DEFAULT);

		if (strcasecmp(pfs->name, "boot") == 0)
			nip->meta.comp_algo =
			    HAMMER2_ENC_ALGO(HAMMER2_COMP_AUTOZERO);

		/* Super-root isn't mounted, fsync it. */
		hammer2_chain_unlock(nchain);
		hammer2_inode_ref(nip);
		hammer2_inode_unlock(nip);
		error = hammer2_inode_chain_sync(nip);	/* XXX was dropped */
		if (error == 0)
			error = hammer2_inode_chain_flush(nip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC);
		hammer2_inode_drop(nip);
		/* nip is dead */

		/*
		 * We still have a ref on the chain, relock and associate
		 * with an appropriate PFS.
		 */
		force_local = (hmp->hflags & HMNT2_LOCAL) ? hmp : NULL;

		hammer2_chain_lock(nchain, HAMMER2_RESOLVE_ALWAYS);
		/*
		 * XXX Linux: the flush above left the chain unmodified, so the
		 * unlock dropped its data and this lock reads it again; a read
		 * that fails leaves no data, and the PFS is created on media
		 * but not associated, as a failed flush would leave it.
		 */
		if (error) {
			hprintf("PFS %s created but not written, error %08x\n",
			    pfs->name, error);
		} else if (nchain->data == NULL) {
			error = nchain->error ? nchain->error :
			    HAMMER2_ERROR_EIO;
			hprintf("PFS %s created but not read back, error %08x\n",
			    pfs->name, error);
		} else {
			nipdata = &nchain->data->ipdata;
			debug_hprintf("ADD LOCAL PFS (IOCTL): %s\n",
			    nipdata->filename);
			hammer2_pfsalloc(nchain, nipdata, force_local);
		}

		hammer2_chain_unlock(nchain);
		hammer2_chain_drop(nchain);
	}
	hammer2_trans_done(hmp->spmp,
	    HAMMER2_TRANS_ISFLUSH | HAMMER2_TRANS_SIDEQ);
	hammer2_lk_unlock(&hammer2_mntlk);	/* Linux */

	/*
	 * XXX Linux: the error here is the core's, from the create or the
	 * read back, and the boundary only negates; the returns above and
	 * below are errnos already.
	 */
	return (hammer2_error_to_errno(error));
unlock:					/* Linux */
	hammer2_lk_unlock(&hammer2_mntlk);
	return (error);
}

/*
 * Destroy an existing PFS under the super-root.
 */
static int
hammer2_ioctl_pfs_delete(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_pfs_t *pfs = data;
	hammer2_dev_t *hmp;

	hmp = ip->pmp->pfs_hmps[0];
	if (hmp == NULL)
		return (EINVAL);

	if (pfs->name[0] == 0)
		return (EINVAL);
	pfs->name[sizeof(pfs->name) - 1] = 0;

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	return (hammer2_pfs_delete_byname(hmp, pfs->name, 0));
}

/*
 * XXX Linux: the PFS registered on hmp under name, with its element index
 * in *idxp, or NULL.  The caller holds hammer2_mntlk.  The delete below
 * finds its target this way, and the synchronization thread asks whether
 * a target snapshot a crash or an unmount left stands before it takes one:
 * the snapshot's create walks the hash collision space to an unused key
 * without comparing names (hammer2_inode_create_pfs()), so a second PFS of
 * the same name would be made beside the first, and EEXIST never returns.
 */
hammer2_pfs_t *
hammer2_pfs_find_byname(hammer2_dev_t *hmp, const char *name, int *idxp)
{
	hammer2_pfs_t *pmp;
	int i;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] == hmp && pmp->pfs_names[i] &&
			    strcmp(pmp->pfs_names[i], name) == 0) {
				if (idxp)
					*idxp = i;
				return (pmp);
			}
		}
	}
	return (NULL);
}

/*
 * XXX Linux: the device holding a PFS of the cluster id, its first element,
 * or NULL.  Under hammer2_mntlk, which also keeps a connection device
 * found here: the PFS is on the list with its chain in that slot, and the
 * chain counts the device.  A pass's snapshot is looked for this way and
 * not by its name, which two slaves of one label share.
 */
hammer2_dev_t *
hammer2_pfs_dev_byclid(const struct uuid *clid)
{
	hammer2_pfs_t *pmp;
	int i;

	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		if (bcmp(&pmp->pfs_clid, clid, sizeof(*clid)) != 0)
			continue;
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i])
				return (pmp->pfs_hmps[i]);
		}
	}
	return (NULL);
}

/*
 * XXX Linux: the media half of a PFS's delete, which destroys the PFS
 * under its device using the per-device super-root.
 */
static int
hammer2_pfs_delete_media(hammer2_dev_t *hmp, const char *name)
{
	hammer2_pfs_t *spmp;
	hammer2_xop_unlink_t *xop;
	hammer2_inode_t *dip;
	int error;

	spmp = hmp->spmp;
	dip = spmp->iroot;
	hammer2_trans_init(spmp, 0);
	hammer2_inode_lock(dip, 0);

	xop = hammer2_xop_alloc(dip, HAMMER2_XOP_MODIFYING);
	hammer2_xop_setname(&xop->head, name, strlen(name));
	xop->isdir = 2;
	xop->dopermanent = H2DOPERM_PERMANENT | H2DOPERM_FORCE;
	hammer2_xop_start(&xop->head, &hammer2_unlink_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	error = hammer2_error_to_errno(error);
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);

	hammer2_inode_unlock(dip);
	hammer2_trans_done(spmp, HAMMER2_TRANS_SIDEQ);

	return (error);
}

/*
 * XXX Linux: the body of the pfs-delete ioctl, callable from the
 * synchronization thread, which deletes the snapshots it took.  The
 * caller has checked the name and the mount's writability.
 * With HAMMER2_PFSDEL_GIVEUP the caller has hammer2_mntlk, which that thread
 * takes in a way of its own (hammer2_sync_mntlk()), and it is let go here
 * before the delete's own writes.
 */
int
hammer2_pfs_delete_byname(hammer2_dev_t *hmp, const char *name, int flags)
{
	hammer2_pfs_t *pmp;
	struct uuid clid;	/* Linux */
	int error, i;
	int conn;		/* Linux */

	/*
	 * The PFS should be probed, so we should be able to
	 * locate it.  We only delete the PFS from the
	 * specific H2 block device (hmp), not all of
	 * them.  We must remove the PFS from the cluster
	 * before we can destroy it.
	 */
	/* the caller may hold it; see hammer2_sync_snap_cleanup() */
	if ((flags & (HAMMER2_PFSDEL_LOCKED | HAMMER2_PFSDEL_GIVEUP)) == 0)
		hammer2_lk_ex(&hammer2_mntlk);

	pmp = hammer2_pfs_find_byname(hmp, name, &i);

	if (pmp == NULL) {
		/*
		 * XXX Linux: or forgotten by a delete whose unlink the media
		 * refused, at the end of this function.  That PFS is in no
		 * list until its device is opened again and holds its blocks
		 * meanwhile, and a pass that took a snapshot of its name made
		 * a second of the name beside it.  While the device counts
		 * one, a name no list has is taken from the media, under the
		 * lock a create of the name registers under.
		 */
		error = ENOENT;
		if (!hammer2_dev_is_conn(hmp) &&
		    READ_ONCE(hmp->pfsdel_owed) != 0) {
			error = hammer2_pfs_delete_media(hmp, name);
			if (error == 0)
				atomic_add_int(&hmp->pfsdel_owed, -1);
		}
		if ((flags & HAMMER2_PFSDEL_LOCKED) == 0)
			hammer2_lk_unlock(&hammer2_mntlk);
		return (error);
	}
	/*
	 * XXX Linux: or held by a synchronization pass as its source
	 * snapshot.  The pass keeps the PFS from its snapshot to its own
	 * delete with no lock, and this ioctl refuses no name, so a delete
	 * by name in between freed the PFS under the pass's scan.
	 */
	if (pmp->mp || pmp->pass_hold) {
		if ((flags & HAMMER2_PFSDEL_LOCKED) == 0)
			hammer2_lk_unlock(&hammer2_mntlk);
		return (EBUSY);
	}
	/*
	 * XXX Linux: a stale delete of a synchronization pass's name takes
	 * only a snapshot, so a PFS of the name made by another utility, or
	 * before this port reserved the names, is kept and the pass or the
	 * peer's SNAPSHOT refused (stage 5.5, rule 5).  Rate-limited, since
	 * a pass retries every cadence and a peer chooses how often it asks.
	 */
	if ((flags & HAMMER2_PFSDEL_SNAPONLY) && (pmp->iroot == NULL ||
	    pmp->iroot->meta.pfs_subtype != HAMMER2_PFSSUBTYPE_SNAPSHOT)) {
		if ((flags & HAMMER2_PFSDEL_LOCKED) == 0)
			hammer2_lk_unlock(&hammer2_mntlk);
		hprintf("PFS %s kept: a stale delete takes only a snapshot\n",
		    name);
		return (EEXIST);
	}

	/*
	 * Ok, we found the pmp and we have the index.  Permanently remove
	 * the PFS from the cluster.
	 */
	debug_hprintf("FOUND PFS %s CLINDEX %d\n", name, i);
	clid = pmp->pfs_clid;	/* Linux: for the master's delete below */
	/*
	 * XXX Linux: a connection device lives until its last proxy, and once
	 * its link has ended the chains of this PFS may be the last, so the
	 * dealloc and the free below may drop its last reference.  It is
	 * read here, with the PFS's chain standing, and held for the SNAPDEL.
	 */
	conn = hammer2_dev_is_conn(hmp);
	if (conn)
		hammer2_remote_dev_ref(hmp);
	hammer2_pfsdealloc(pmp, i, 1);

	/*
	 * XXX Linux: with the last local element gone the remote slots go, as
	 * at an unmount.  Left, they kept a PFS of no element here on the
	 * list, and the cluster's last row on this device could not be deleted
	 * while a link stood (hammer2_ioctl_remote_holds_term()).
	 */
	if (!conn && pmp->iroot) {
		for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
			if (pmp->iroot->cluster.array[i].chain &&
			    !hammer2_dev_is_conn(pmp->pfs_hmps[i]))
				break;
		}
		if (i == pmp->iroot->cluster.nchains)
			hammer2_remote_detach_why(pmp, "element deleted");
	}

	/*
	 * XXX Linux: a PFS whose last element was just removed stayed on
	 * hammer2_pfslist until its device was torn down, since only
	 * hammer2_pfsfree_scan() frees a PFS at zero elements.  One such
	 * structure per pfs-delete was a slow accumulation; the
	 * synchronization thread deleting a snapshot every pass would make
	 * it a fast one.  An unmounted PFS left with no chain in any slot is
	 * freed here, under the same lock pfsfree_scan() holds for it.
	 */
	if (pmp->mp == NULL && pmp->iroot) {
		for (i = 0; i < pmp->iroot->cluster.nchains; ++i) {
			if (pmp->iroot->cluster.array[i].chain)
				break;
		}
		if (i == pmp->iroot->cluster.nchains)
			hammer2_pfsfree(pmp);
	}

	if ((flags & HAMMER2_PFSDEL_LOCKED) == 0)
		hammer2_lk_unlock(&hammer2_mntlk);

	/*
	 * XXX Linux: a snapshot on a connection device is the master's, taken
	 * for the thread's pass; its PFS here held a proxy of the root and
	 * is freed above, and the master deletes the snapshot itself at
	 * SNAPDEL, named by the cluster id the freed PFS carried.  The link's
	 * loss is not this delete's failure: the master deletes what a lost
	 * link left at the link's end.  A caller that keeps the lock sends
	 * nothing, since the master's service of it waits for the master's
	 * own; what it leaves goes at the link's end or at this host's next
	 * request.
	 */
	if (conn) {
		/* Linux: see hammer2_snapdel_hold_ms */
		HAMMER2_DEBUG_HOLD(hammer2_snapdel_hold_ms, "snapshot freed");
		error = (flags & HAMMER2_PFSDEL_LOCKED) ? 0 :
		    hammer2_remote_snapshot_del(hmp, &clid, name);
		hammer2_remote_dev_drop(hmp);
		return (error == ENOTCONN ? 0 : error);
	}

	/*
	 * Now destroy the PFS under its device using the per-device
	 * super-root.
	 */
	error = hammer2_pfs_delete_media(hmp, name);
	if (error && error != ENOENT)	/* Linux: forgotten above, named here */
		atomic_add_int(&hmp->pfsdel_owed, 1);
	return (error);
}

static int
hammer2_ioctl_pfs_snapshot(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_pfs_t *pfs = data;

	if (ip->pmp->pfs_hmps[0] == NULL)
		return (EINVAL);

	if (pfs->name[0] == 0)
		return (EINVAL);
	pfs->name[sizeof(pfs->name) - 1] = 0;
	/* XXX Linux: the synchronization pass's names (stage 5.5, rule 5) */
	if (hammer2_remote_reserved_name(pfs->name))
		return (EINVAL);

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	/*
	 * XXX Linux: the caller's flags are its own, NOSYNC alone.  Passed
	 * whole they reached the synchronization thread's bits beside it in
	 * hammer2_pfs_snapshot(), and MNTLOCKED from user space registered
	 * the snapshot without hammer2_mntlk.
	 */
	return (hammer2_pfs_snapshot(ip->pmp, 0, pfs->name,
	    pfs->pfs_flags & HAMMER2_PFSFLAGS_NOSYNC, NULL, NULL, NULL));
}

/*
 * Linux: the device's flush generation for lever 2's candidate
 * (doc/SYNC_DESIGN.md, skipping unchanged subtrees, the capture), read
 * twice under two holds of the voldata lock, since the FREEMAP arm of the
 * flush raises it outside that lock; the two must agree.
 */
static void
hammer2_snap_gen(hammer2_dev_t *hmp, hammer2_tid_t *gen)
{
	hammer2_voldata_lock(hmp);
	gen[0] = hmp->voldata.mirror_tid;
	hammer2_voldata_unlock(hmp);
	hammer2_voldata_lock(hmp);
	gen[1] = hmp->voldata.mirror_tid;
	hammer2_voldata_unlock(hmp);
}

/*
 * Linux: lever 2's queue leg, whether any inode of the PFS is on a
 * dependency's sideq or on the syncq.
 */
static int
hammer2_snap_queued(hammer2_pfs_t *pmp)
{
	hammer2_depend_t *depend;
	int queued;

	hammer2_spin_ex(&pmp->list_spin);
	hammer2_soloq_settle_locked(pmp);
	queued = !TAILQ_EMPTY(&pmp->syncq);
	TAILQ_FOREACH(depend, &pmp->depq, entry) {
		if (queued)
			break;
		queued = !TAILQ_EMPTY(&depend->sideq);
	}
	hammer2_spin_unex(&pmp->list_spin);
	return (queued);
}

#if defined(HAMMER2_LOCKDEBUG)

/*
 * Linux: the instrument's count of the PFS's two queues, with the first
 * four inode numbers of each, copied under the list lock and printed
 * after it.
 */
static void
hammer2_snap_queues(hammer2_pfs_t *pmp, const char *name)
{
	hammer2_depend_t *depend;
	hammer2_inode_t *qip;
	hammer2_tid_t side[4] = { 0 }, sync[4] = { 0 };
	int nside = 0, nsync = 0;

	hammer2_spin_ex(&pmp->list_spin);
	hammer2_soloq_settle_locked(pmp);
	TAILQ_FOREACH(depend, &pmp->depq, entry) {
		TAILQ_FOREACH(qip, &depend->sideq, qentry) {
			if (nside < 4)
				side[nside] = qip->meta.inum;
			nside++;
		}
	}
	TAILQ_FOREACH(qip, &pmp->syncq, qentry) {
		if (nsync < 4)
			sync[nsync] = qip->meta.inum;
		nsync++;
	}
	hammer2_spin_unex(&pmp->list_spin);
	kprintf("lever2: queues %s sideq %d first %016llx %016llx %016llx %016llx syncq %d first %016llx %016llx %016llx %016llx\n",
	    name, nside, (unsigned long long)side[0],
	    (unsigned long long)side[1], (unsigned long long)side[2],
	    (unsigned long long)side[3], nsync, (unsigned long long)sync[0],
	    (unsigned long long)sync[1], (unsigned long long)sync[2],
	    (unsigned long long)sync[3]);
}
#endif

/*
 * XXX Linux: the body of the snapshot ioctl, callable from the
 * synchronization thread, which snapshots the master element it reads
 * from and the slave element it writes.  Upstream snapshots element 0;
 * clindex names the element here.  HAMMER2_PFSSNAP_PMPSYNC flushes the
 * PFS through hammer2_vfs_sync_pmp() rather than hammer2_sync(), whose
 * read of s_umount a thread that an unmount is waiting to stop must not
 * take.  *mtidp receives the snapshot transaction's id, the point in time
 * the snapshot represents, and *pmpp the PFS the snapshot
 * was registered as, so the thread need not walk hammer2_pfslist for it.
 * The caller has checked the name and the mount's writability; the thread
 * holds hammer2_mntlk across the call and passes HAMMER2_PFSSNAP_MNTLOCKED,
 * since hammer2_pfsalloc() inserts into a list the unmount walks under it.
 * XXX Linux: the ioctl registers after releasing the transaction and bulklk,
 * then takes the lock for the registration alone.  Upstream registers inside
 * both, where the lock would deadlock against unmount.
 *
 * XXX Linux: sg, when not NULL, receives lever 2's candidate
 * (doc/SYNC_DESIGN.md, the amendment of 2026-11-01, items 1 to 3): the
 * device's flush generation at the cut and a mask of every leg or read
 * that refused it.  Only the thread's source call passes it.
 */
int
hammer2_pfs_snapshot(hammer2_pfs_t *pmp, int clindex, const char *name,
	int flags, hammer2_tid_t *mtidp, hammer2_pfs_t **pmpp,
	struct hammer2_snapgen *sg)
{
	hammer2_dev_t *hmp, *force_local;
	hammer2_inode_t *ip;
	hammer2_chain_t *chain, *nchain;
	hammer2_inode_t *nip;
	hammer2_chain_t *regchain = NULL;
	int mntlocked;
	hammer2_inode_data_t *wipdata;
	hammer2_tid_t mtid, starting_inum;
	hammer2_tid_t gen_t[2] = { 0 }, gen_e[2] = { 0 };
	u_int failed, veto = HAMMER2_SNAPGEN_NOCUT;	/* Linux */
	int error = 0;
#if defined(HAMMER2_LOCKDEBUG)
	hammer2_tid_t gen_s[2] = { 0 };
	static hammer2_blockset_t slot_saved;	/* under blockset_spin */
	int dirty_s = 0, dirty_t = 0, dirty_e = 0;
	unsigned int rootq0 = 0, rootq1 = 0;
	int lever2 = (hammer2_debug & 0x8000) != 0;
	int eq, ferror;
	char vbuf[8];
#endif

	if (sg) {		/* Linux */
		sg->hterm = 0;
		sg->btime = (flags & HAMMER2_PFSSNAP_PMPSYNC) != 0;
		sg->gen = 0;
		sg->veto = veto;
	}

	/*
	 * XXX Linux: hammer2_sync() needs the mount; the PFS sync does not,
	 * and the synchronization thread runs on a PFS whose cluster is not
	 * mounted whenever only a device of it is, which is the harness's
	 * divergence phase and every pass between a cluster unmount and the
	 * device's own.  Measured 2026-10-18: 14 passes refused with EINVAL
	 * while the live path in the same phase destroyed and replaced keys.
	 */
	ip = pmp->iroot;
	if (ip == NULL ||
	    (pmp->mp == NULL && (flags & HAMMER2_PFSSNAP_PMPSYNC) == 0))
		return (EINVAL);

	hmp = pmp->pfs_hmps[clindex];
	if (hmp == NULL)
		return (EINVAL);
	/*
	 * XXX Linux: an element on a connection device is a remote master's,
	 * which takes the snapshot itself when a pass asks it
	 * (hammer2_remote_snapshot_take()).  It is refused before the body,
	 * which takes locks such a device never initialized and creates under
	 * a super-root it does not have.
	 */
	if (hammer2_dev_is_conn(hmp))	/* XXX Linux */
		return (EOPNOTSUPP);

	/*
	 * XXX Linux: the ioctl's sync runs ahead of bulklk.  hammer2_sync()
	 * takes s_umount, a remount holds s_umount while it takes
	 * hammer2_mntlk, and the server's snapshot for a peer holds
	 * hammer2_mntlk while it takes bulklk, so the sync under bulklk
	 * closed a cycle.  bulklk holds off no frontend writer, so a write
	 * landing after the sync is the snapshot's or not as it was before.
	 */
	if ((flags & (HAMMER2_PFSFLAGS_NOSYNC | HAMMER2_PFSSNAP_PMPSYNC)) == 0) {
		failed = READ_ONCE(hmp->volflush_errors);
		hammer2_sync(pmp->mp, MNT_WAIT);
		/* Linux: not committed, so the snapshot would be of before */
		if (READ_ONCE(hmp->volflush_errors) != failed)
			return (hammer2_dev_in_error(hmp) ? EIO : ENOSPC);
	}

	hammer2_lk_ex(&hmp->bulklk);

	/*
	 * NOSYNC is for debugging.  We skip the filesystem sync and use
	 * a normal transaction (which is less likely to stall).  used for
	 * testing filesystem consistency.
	 *
	 * In normal mode we sync the filesystem and use a flush transaction.
	 */
	if (flags & HAMMER2_PFSFLAGS_NOSYNC) {
		hammer2_trans_init(pmp, 0);
	} else {
		/* Linux: FLUSHED, whose caller commits the snapshot itself */
		if ((flags & (HAMMER2_PFSSNAP_PMPSYNC |
		    HAMMER2_PFSSNAP_FLUSHED)) == HAMMER2_PFSSNAP_PMPSYNC) {
#if defined(HAMMER2_LOCKDEBUG)
			WRITE_ONCE(pmp->nofront_exempt, current);
#endif
			error = hammer2_vfs_sync_dev(pmp, hmp);
#if defined(HAMMER2_LOCKDEBUG)
			WRITE_ONCE(pmp->nofront_exempt, NULL);
#endif
			/*
			 * Linux: the pass copies what the snapshot holds and a
			 * lease replica commits it, so a snapshot of a state
			 * this device did not commit puts the copy ahead of its
			 * source's media, whose next mount issues transaction
			 * ids the copy holds.  The target's own, taken with no
			 * sg, is what the pass runs over and is not refused.
			 */
			if (error && sg) {
				hammer2_lk_unlock(&hmp->bulklk);
				return (error);
			}
		}	/* XXX Linux: else hammer2_sync(), above bulklk */
#if defined(HAMMER2_LOCKDEBUG)
		/*
		 * Linux: item 10's queue and count legs, each alone: the
		 * root put back on the sideq after the sync, or the device's
		 * volume chain modified under no inode, which only a device
		 * flush clears.
		 */
		if (sg && sg->hook == HAMMER2_VETO_HOOK_QUEUE) {
			hammer2_trans_init(pmp, 0);
			hammer2_inode_lock(ip, 0);
			hammer2_inode_modify(ip);
			hammer2_inode_unlock(ip);
			hammer2_trans_done(pmp, HAMMER2_TRANS_SIDEQ);
		} else if (sg && sg->hook == HAMMER2_VETO_HOOK_COUNT) {
			hammer2_voldata_lock(hmp);
			hammer2_voldata_modify(hmp);
			hammer2_voldata_unlock(hmp);
		}
		if (lever2) {
			hammer2_snap_gen(hmp, gen_s);
			dirty_s = hammer2_count(hammer2_count_chain_modified);
		}
#endif
		hammer2_trans_init(pmp, HAMMER2_TRANS_ISFLUSH);
		/*
		 * XXX Linux: lever 2's cut (doc/SYNC_DESIGN.md, the
		 * amendment's item 1): the generation and three of the four
		 * legs, read once here, before the body's own work.  The
		 * fourth, the slot's equality, is read at the copy below.
		 */
		if (sg) {
			veto = 0;
			hammer2_snap_gen(hmp, gen_t);
			if (hammer2_snap_queued(pmp))
				veto |= HAMMER2_SNAPGEN_QUEUE;
			if (hammer2_count(hammer2_count_chain_modified) != 0)
				veto |= HAMMER2_SNAPGEN_COUNT;
			if (READ_ONCE(hmp->flush_failed))
				veto |= HAMMER2_SNAPGEN_LATCH;
		}
		/* Linux: the control for the slot's writer, see hammer2_flush.c */
		HAMMER2_DEBUG_HOLD(hammer2_snapshot_hold_ms, "snapshot");
	}
#if defined(HAMMER2_LOCKDEBUG)
	if (lever2) {
		if (veto & HAMMER2_SNAPGEN_NOCUT)
			hammer2_snap_gen(hmp, gen_t);
		dirty_t = hammer2_count(hammer2_count_chain_modified);
	}
#endif
	mtid = hammer2_trans_sub(pmp);
	if (mtidp)		/* Linux */
		*mtidp = mtid;
	hammer2_inode_lock(ip, 0);
#if defined(HAMMER2_LOCKDEBUG)
	if (lever2)
		rootq0 = ip->flags & (HAMMER2_INODE_SIDEQ | HAMMER2_INODE_SYNCQ);
#endif
	hammer2_inode_modify(ip);
#if defined(HAMMER2_LOCKDEBUG)
	if (lever2)
		rootq1 = ip->flags & (HAMMER2_INODE_SIDEQ | HAMMER2_INODE_SYNCQ);
#endif
	ip->meta.pfs_lsnap_tid = mtid;

	chain = hammer2_inode_chain(ip, clindex, HAMMER2_RESOLVE_ALWAYS);
	if (chain == NULL || chain->error) {
		/*
		 * XXX Linux: an element with no chain, which pfs-delete leaves
		 * behind in a slot, or with a block that cannot be read;
		 * upstream dereferences both.
		 */
		error = ENOENT;
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
			error = EIO;
		}
		hammer2_inode_unlock(ip);
		if (flags & HAMMER2_PFSFLAGS_NOSYNC)
			hammer2_trans_done(pmp, 0);
		else
			hammer2_trans_done(pmp,
			    HAMMER2_TRANS_ISFLUSH | HAMMER2_TRANS_SIDEQ);
		hammer2_lk_unlock(&hmp->bulklk);
		return (error);
	}
	hmp = chain->hmp;
	/*
	 * XXX Linux: with no sync ahead of it a snapshot is of the root the
	 * element's last flush left in the slot, which has to be the root as it
	 * is: nothing modified it since, and the slot was moved with it.
	 */
	if (flags & HAMMER2_PFSSNAP_FLUSHED) {
		hammer2_spin_sh(&pmp->blockset_spin);
		if ((chain->flags & (HAMMER2_CHAIN_MODIFIED |
		    HAMMER2_CHAIN_ONFLUSH)) || chain->data == NULL ||
		    bcmp(&pmp->pfs_iroot_blocksets[clindex],
		    &chain->data->ipdata.u.blockset,
		    sizeof(hammer2_blockset_t)) != 0)
			error = HAMMER2_ERROR_EAGAIN;
		hammer2_spin_unsh(&pmp->blockset_spin);
		if (error) {
			nip = NULL;
			goto done;
		}
	}
#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * Linux: lever 2's equality test on the target call
	 * (doc/SYNC_DESIGN.md, the amendment's item 5).  A slave root left
	 * dirty since the pass's last flush is flushed here, inside the
	 * body's own flush transaction (a second would wait on this one for
	 * good), and the slot taken from it, so the target copies a flushed
	 * root.  Only the PFS root and its chain are held, as in
	 * hammer2_sync_flush().
	 */
	if (sg == NULL && (flags & HAMMER2_PFSSNAP_PMPSYNC) &&
	    READ_ONCE(hammer2_sync_slave_nofront)) {
		hammer2_spin_sh(&pmp->blockset_spin);
		eq = bcmp(&pmp->pfs_iroot_blocksets[clindex],
		    &chain->data->ipdata.u.blockset,
		    sizeof(chain->data->ipdata.u.blockset)) == 0;
		hammer2_spin_unsh(&pmp->blockset_spin);
		if (!eq) {
			hammer2_sync_setflush(chain);
			ferror = hammer2_flush(chain, HAMMER2_FLUSH_TOP |
			    HAMMER2_FLUSH_ALL | HAMMER2_FLUSH_FSSYNC);
			kprintf("syncsnap: stale slot flushed for %s status %08x\n",
			    name, ferror);
			if (ferror == 0) {
				hammer2_spin_ex(&pmp->blockset_spin);
				pmp->pfs_iroot_blocksets[clindex] =
				    chain->data->ipdata.u.blockset;
				hammer2_spin_unex(&pmp->blockset_spin);
			}
		}
	}
#endif

	/*
	 * Create the snapshot directory under the super-root.
	 *
	 * Set PFS type, generate a unique filesystem id, and generate
	 * a cluster id.  Use the same clid when snapshotting a PFS root,
	 * which theoretically allows the snapshot to be used as part of
	 * the same cluster (perhaps as a cache).
	 *
	 * Note that pfs_lsnap_tid must be set in the snapshot as well,
	 * ensuring that any nocrc/nocomp file data modifications force
	 * a copy-on-write.
	 *
	 * Copy the (flushed) blockref array.  Theoretically we could use
	 * chain_duplicate() but it becomes difficult to disentangle
	 * the shared core so for now just brute-force it.
	 */
	hammer2_chain_unlock(chain);
	nip = hammer2_inode_create_pfs(hmp->spmp, name, strlen(name), &error);
	hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS);

	if (nip) {
		atomic_set_int(&nip->flags, HAMMER2_INODE_NOSIDEQ);
		hammer2_inode_modify(nip);
		/*
		 * XXX Linux: the snapshot root is locked here under the
		 * chain it copies, which lives in another tree at the same
		 * level, so it takes the level of a chain under that one.
		 */
		if (nip->cluster.array[0].chain)
			hammer2_chain_lockdep_nest(
			    &nip->cluster.array[0].chain->lock, &chain->lock);
		nchain = hammer2_inode_chain(nip, 0, HAMMER2_RESOLVE_ALWAYS);
		error = hammer2_chain_modify(nchain, mtid, 0, 0);
		/*
		 * XXX Linux: upstream asserts this modify, which holds in
		 * hammer2_ioctl_pfs_create() under the super-root's flush
		 * transaction.  Here the transaction is the source PFS's, so
		 * a device sync can flush the new chain after
		 * hammer2_inode_create_pfs() unlocks it, and the modify then
		 * allocates and can fail with its data NULL.  The source
		 * chain was relocked above, which reads its data again after
		 * the unlock dropped it, and a failed read leaves it NULL.
		 * Either fails the snapshot and leaves the new root on media
		 * with the create's defaults, type NONE and zero ids, and
		 * registered nowhere until a remount, so a delete by name
		 * cannot find it before then.
		 */
		if (error == 0 && chain->data == NULL)
			error = chain->error ? chain->error : HAMMER2_ERROR_EIO;
		if (error) {
			hprintf("snapshot %s not taken, error %08x\n", name,
			    error);
			hammer2_chain_unlock(chain);
			hammer2_chain_unlock(nchain);
			hammer2_chain_drop(nchain);
			hammer2_inode_unlock(nip);
			goto done;
		}
		wipdata = &nchain->data->ipdata;

		starting_inum = ip->pmp->inode_tid + 1;
		nip->meta.pfs_inum = starting_inum;
		nip->meta.pfs_type = HAMMER2_PFSTYPE_MASTER;
		nip->meta.pfs_subtype = HAMMER2_PFSSUBTYPE_SNAPSHOT;
		nip->meta.op_flags |= HAMMER2_OPFLAG_PFSROOT;
		nip->meta.pfs_lsnap_tid = mtid;
		/*
		 * XXX Linux: the synchronization thread's snapshot carries the
		 * source root's own fields, the ones hammer2_sync_replace()
		 * copies onto a PFS root, so a slave root brought to the
		 * snapshot's is brought to the master's and not to a new PFS's
		 * defaults (mode 0755, the creation time, the super-root's
		 * algorithms); the thread's idle test reads the same fields
		 * back.  The ioctl's snapshots keep upstream's shape.
		 */
		if (flags & HAMMER2_PFSSNAP_PMPSYNC) {
			hammer2_sync_root_meta_copy(&nip->meta,
			    &chain->data->ipdata.meta);
			/* names the source, see hammer2_sync_root_btime() */
			nip->meta.btime = chain->data->ipdata.meta.btime;
		}
		nchain->bref.embed.stats = chain->bref.embed.stats;

		kern_uuidgen(&nip->meta.pfs_fsid, 1);
		kern_uuidgen(&nip->meta.pfs_clid, 1);
		nchain->bref.flags |= HAMMER2_BREF_FLAG_PFSROOT;

		/* XXX hack blockset copy */
		/* XXX doesn't work with real cluster */
		/*
		 * XXX Linux: it works for one named element, which is what the
		 * synchronization thread asks for: the blockset copied is that
		 * element's flushed root, and the snapshot is of that element.
		 */
		wipdata->meta = nip->meta;
		hammer2_spin_ex(&pmp->blockset_spin);
#if defined(HAMMER2_LOCKDEBUG)
		/*
		 * Linux: item 10's equality leg, the slot as the last
		 * verified pass copied it, put back before the spin is let go.
		 */
		if (sg && sg->hook == HAMMER2_VETO_HOOK_SLOT && sg->stale) {
			slot_saved = pmp->pfs_iroot_blocksets[clindex];
			pmp->pfs_iroot_blocksets[clindex] = *sg->stale;
		}
#endif
		wipdata->u.blockset = pmp->pfs_iroot_blocksets[clindex];
		/*
		 * XXX Linux: lever 2's equality leg, read here rather than at
		 * the cut because the root chain is locked only here, under
		 * the lock the flush holds when it refreshes the slot.  A
		 * refresh between the cut and here brings only chains
		 * modified after the cut, which the generation puts above any
		 * pruned range; a modify here that the slot does not yet
		 * hold refuses a sound candidate, never the reverse.
		 */
		if (sg && bcmp(&wipdata->u.blockset,
		    &chain->data->ipdata.u.blockset,
		    sizeof(wipdata->u.blockset)) != 0)
			veto |= HAMMER2_SNAPGEN_SLOT;
#if defined(HAMMER2_LOCKDEBUG)
		if (sg && sg->hook == HAMMER2_VETO_HOOK_SLOT && sg->stale)
			pmp->pfs_iroot_blocksets[clindex] = slot_saved;
#endif
		hammer2_spin_unex(&pmp->blockset_spin);
		/*
		 * XXX Linux: whether the slot copied equals the element's root
		 * chain as it stands in memory, held locked here.  A slot no
		 * flush refreshed makes a snapshot older than the element it
		 * names; equal says nothing of the media, and an in-memory
		 * change to the root's blockset outside a flush reads stale.
		 */
		if (hammer2_debug & 0x8000)
			kprintf("syncsnap: snapshot %s blockset %s\n", name,
			    bcmp(&wipdata->u.blockset,
			    &chain->data->ipdata.u.blockset,
			    sizeof(wipdata->u.blockset)) ? "stale" : "equal");

		KKASSERT(wipdata == &nchain->data->ipdata);

		/*
		 * XXX Linux: the source chain has been copied and is not
		 * read again.  The flush below locks the super-root's chain,
		 * which a mount locks before the chain of the PFS root it
		 * looks up, so holding this one across the flush is the
		 * reverse of that order; lockdep reported the cycle.
		 */
		hammer2_chain_unlock(chain);

		hammer2_chain_unlock(nchain);
		hammer2_inode_ref(nip);
		hammer2_inode_unlock(nip);
		error = hammer2_inode_chain_sync(nip);	/* XXX was dropped */
		if (error == 0)
			error = hammer2_inode_chain_flush(nip,
			    HAMMER2_XOP_INODE_STOP | HAMMER2_XOP_FSSYNC);
		    /* XXX | HAMMER2_XOP_VOLHDR */
		hammer2_inode_drop(nip);
		/* nip is dead */

		force_local = (hmp->hflags & HMNT2_LOCAL) ? hmp : NULL;

		hammer2_chain_lock(nchain, HAMMER2_RESOLVE_ALWAYS);
		/* XXX Linux: read back as in hammer2_ioctl_pfs_create() */
		if (error) {
			hprintf("snapshot %s created but not written, error %08x\n",
			    name, error);
		} else if (nchain->data == NULL) {
			error = nchain->error ? nchain->error :
			    HAMMER2_ERROR_EIO;
			hprintf("snapshot %s created but not read back, error %08x\n",
			    name, error);
		} else {
			wipdata = &nchain->data->ipdata;
			debug_hprintf("SNAPSHOT LOCAL PFS (IOCTL): %s\n",
			    wipdata->filename);
			hammer2_chain_ref(nchain);
			regchain = nchain;
		}

		hammer2_chain_unlock(nchain);
		hammer2_chain_drop(nchain);
	}

done:
	if (nip == NULL)	/* XXX Linux: otherwise released above */
		hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);

	/*
	 * XXX Linux: lever 2's second point, after the copy and before the
	 * transaction closes; the generation must not have moved since the
	 * cut.  hmp is the element's device here as at the cut (chain->hmp,
	 * the same device).
	 */
	if (sg) {
		if ((veto & HAMMER2_SNAPGEN_NOCUT) == 0) {
			hammer2_snap_gen(hmp, gen_e);
			if (gen_t[0] != gen_t[1] || gen_e[0] != gen_e[1])
				veto |= HAMMER2_SNAPGEN_READS;
			if (gen_t[0] != gen_e[0])
				veto |= HAMMER2_SNAPGEN_POINTS;
		}
		if (error)
			veto |= HAMMER2_SNAPGEN_NOCUT;
		sg->gen = gen_t[0];
		sg->veto = veto;
	}

#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * Linux: the instrument's end of the window, after the copy and
	 * before its transaction closes (a flush transaction unless
	 * HAMMER2_PFSFLAGS_NOSYNC, under which the sync read stays 0; the
	 * flags are printed).  hmp is the element's device here as at the
	 * reads above (chain->hmp, the same device).  A call ending at the
	 * chainless element's ENOENT above prints nothing.
	 */
	if (lever2) {
		if (sg == NULL || (sg->veto & HAMMER2_SNAPGEN_NOCUT))
			hammer2_snap_gen(hmp, gen_e);
		dirty_e = hammer2_count(hammer2_count_chain_modified);
		if (sg)
			snprintf(vbuf, sizeof(vbuf), "%04x", sg->veto);
		else
			snprintf(vbuf, sizeof(vbuf), "-");
		kprintf("lever2: snapshot %s clindex %d flags %08x tid %016llx error %08x gen sync %016llx/%016llx trans %016llx/%016llx end %016llx/%016llx dirty %d/%d/%d root %04x/%04x veto %s\n",
		    name, clindex, flags, (unsigned long long)mtid, error,
		    (unsigned long long)gen_s[0], (unsigned long long)gen_s[1],
		    (unsigned long long)gen_t[0], (unsigned long long)gen_t[1],
		    (unsigned long long)gen_e[0], (unsigned long long)gen_e[1],
		    dirty_s, dirty_t, dirty_e, rootq0, rootq1, vbuf);
		hammer2_snap_queues(pmp, name);
	}
#endif
	hammer2_inode_unlock(ip);
	if (flags & HAMMER2_PFSFLAGS_NOSYNC)
		hammer2_trans_done(pmp, 0);
	else
		hammer2_trans_done(pmp,
		    HAMMER2_TRANS_ISFLUSH | HAMMER2_TRANS_SIDEQ);

	hammer2_lk_unlock(&hmp->bulklk);

	/*
	 * XXX Linux: upstream registers above, inside the flush transaction
	 * and bulklk.  Unmount holds hammer2_mntlk while it waits for the
	 * transaction, and the sync thread holds the lock while it waits for
	 * bulklk, so the take belongs after both are released.  The caller
	 * that already holds the lock skips it.  The chain is still held by
	 * the reference pfsalloc takes below, as upstream assumes.
	 */
	mntlocked = (flags & HAMMER2_PFSSNAP_MNTLOCKED) != 0;
	if (!mntlocked)
		hammer2_lk_ex(&hammer2_mntlk);
	if (regchain != NULL) {
		hammer2_chain_lock(regchain, HAMMER2_RESOLVE_ALWAYS);
		if (regchain->data != NULL) {
			hammer2_pfsalloc(regchain, &regchain->data->ipdata,
			    force_local);
			regchain->pmp->inode_tid = starting_inum;
			if (pmpp)		/* Linux */
				*pmpp = regchain->pmp;
		}
		hammer2_chain_unlock(regchain);
		hammer2_chain_drop(regchain);
	}
	if (!mntlocked)
		hammer2_lk_unlock(&hammer2_mntlk);

	return (hammer2_error_to_errno(error));
}

/*
 * Retrieve the raw inode structure, non-inclusive of node-specific data.
 */
static int
hammer2_ioctl_inode_get(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_inode_t *ino = data;
	int error;

	error = hammer2_inode_revalidate(ip->vp, 0);	/* Linux */
	if (error)
		return (error);
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);

	ino->data_count = hammer2_inode_data_count(ip);
	ino->inode_count = hammer2_inode_inode_count(ip);
	bzero(&ino->ip_data, sizeof(ino->ip_data));
	ino->ip_data.meta = ip->meta;

	hammer2_inode_unlock(ip);

	return (0);
}

/*
 * Set various parameters in an inode which cannot be set through
 * normal filesystem VNOPS.
 */
static int
hammer2_ioctl_inode_set(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_inode_t *ino = data;

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	/*
	 * XXX Linux: refuse an algorithm the write path has no arm for.  The
	 * bytes were stored as given, and a later write took the default arm:
	 * an unknown check algorithm hpanic()s in hammer2_chain_setcheck(),
	 * an unknown compression method is printed and the block written
	 * uncompressed.  The level a compression byte carries is clamped
	 * where it is used, so only the method is read here.
	 */
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_CHECK) &&
	    HAMMER2_DEC_ALGO(ino->ip_data.meta.check_algo) >
	    HAMMER2_CHECK_FREEMAP)
		return (EINVAL);
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_COMP) &&
	    HAMMER2_DEC_ALGO(ino->ip_data.meta.comp_algo) > HAMMER2_COMP_ZLIB)
		return (EINVAL);

	hammer2_trans_init(ip->pmp, 0);
	hammer2_inode_lock(ip, 0);

	if ((ino->flags & HAMMER2IOC_INODE_FLAG_CHECK) &&
	    ip->meta.check_algo != ino->ip_data.meta.check_algo) {
		hammer2_inode_modify(ip);
		ip->meta.check_algo = ino->ip_data.meta.check_algo;
	}
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_COMP) &&
	    ip->meta.comp_algo != ino->ip_data.meta.comp_algo) {
		hammer2_inode_modify(ip);
		ip->meta.comp_algo = ino->ip_data.meta.comp_algo;
	}

	/* Ignore these flags for now... */
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_IQUOTA) &&
	    ip->meta.inode_quota != ino->ip_data.meta.inode_quota) {
		hammer2_inode_modify(ip);
		ip->meta.inode_quota = ino->ip_data.meta.inode_quota;
	}
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_DQUOTA) &&
	    ip->meta.data_quota != ino->ip_data.meta.data_quota) {
		hammer2_inode_modify(ip);
		ip->meta.data_quota = ino->ip_data.meta.data_quota;
	}
	if ((ino->flags & HAMMER2IOC_INODE_FLAG_COPIES) &&
	    ip->meta.ncopies != ino->ip_data.meta.ncopies) {
		hammer2_inode_modify(ip);
		ip->meta.ncopies = ino->ip_data.meta.ncopies;
	}

	hammer2_inode_unlock(ip);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_SIDEQ);

	return (0);
}

/*
 * Recursively dump chains of a given inode.
 */
static int
hammer2_ioctl_debug_dump(hammer2_inode_t *ip, unsigned int flags __maybe_unused)	/* XXX Linux: was __unused */
{
#ifdef HAMMER2_INVARIANTS
	hammer2_chain_t *chain;
	int i;

	for (i = 0; i < ip->cluster.nchains; ++i) {
		chain = ip->cluster.array[i].chain;
		if (chain) {
			hprintf("cluster #%d\n", i);
			hammer2_dump_chain(chain, 0, 0, -1, 'i');
		}
	}

	return (0);
#else
	return (EOPNOTSUPP);
#endif
}

/*
 * Turn on or off emergency mode on a filesystem.
 */
static int
hammer2_ioctl_emerg_mode(hammer2_inode_t *ip, u_int mode)
{
	hammer2_pfs_t *pmp = ip->pmp;
	hammer2_dev_t *hmp;
	int i;

	if (mode) {
		hprintf("WARNING: Emergency mode enabled\n");
		atomic_set_int(&pmp->flags, HAMMER2_PMPF_EMERG);
	} else {
		hprintf("WARNING: Emergency mode disabled\n");
		atomic_clear_int(&pmp->flags, HAMMER2_PMPF_EMERG);
	}

	for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
		hmp = hammer2_pfs_bdev(pmp, i);	/* XXX Linux: was pfs_hmps[i] */
		if (hmp == NULL)
			continue;
		if (mode)
			atomic_set_int(&hmp->hflags, HMNT2_EMERG);
		else {
			atomic_set_int(&hmp->hflags, HMNT2_EMERGED);	/* Linux */
			atomic_clear_int(&hmp->hflags, HMNT2_EMERG);
		}
	}

	return (0);
}

/*
 * Linux: remove from the PFS those of the inodes a scan read with a link
 * count of 0 that nothing in memory accounts for.  A removed file keeps its
 * inode until its last descriptor closes, and one a crash cut off from that
 * has no name, no list that says so and blocks no scan can free.  A number is
 * the PFS's own and the scan does not say whose it read, so each is looked up
 * again and judged by what this PFS has under it.  In memory with a vnode is
 * an open file; without one it is on its way out already.  The next sync
 * takes them off the media as it does an evicted one.
 */
static long
hammer2_ioctl_nameless(hammer2_pfs_t *pmp, const hammer2_nameless_t *nl)
{
	hammer2_xop_lookup_t *xop;
	hammer2_inode_t *ip;
	long removed = 0;
	int i;

	if (pmp->mp == NULL || pmp->iroot == NULL || pmp->rdonly ||
	    hammer2_is_rdonly(pmp->mp) || hammer2_pfs_refuses(pmp))
		return (0);
	for (i = 0; i < nl->count; ++i) {
		cond_resched();
		ip = hammer2_inode_lookup(pmp, nl->inum[i]);
		if (ip) {
			hammer2_inode_drop(ip);
			continue;
		}
		ip = NULL;
		if (hammer2_inode_xop_lookup(pmp, nl->inum[i], &xop) == 0)
			ip = hammer2_inode_get(pmp, &xop->head, -1, -1);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
		if (ip == NULL)
			continue;
		if (ip->meta.nlinks == 0 && ip->vp == NULL &&
		    ip->meta.inum == nl->inum[i] &&
		    (ip->flags & HAMMER2_INODE_DELETING) == 0) {
			atomic_set_int(&ip->flags, HAMMER2_INODE_ISUNLINKED |
			    HAMMER2_INODE_DELETING);
			hammer2_inode_delayed_sideq(ip);
			++removed;
		}
		hammer2_inode_unlock(ip);
	}

	return (removed);
}

/*
 * Do a bulkfree scan on media related to the PFS.  This routine will
 * flush all PFSs associated with the media before doing the bulkfree
 * scan.
 *
 * This version can only run on non-clustered media.  A new ioctl or a
 * temporary mount of @LOCAL will be needed to run on clustered media.
 */
static int
hammer2_ioctl_bulkfree_scan(hammer2_inode_t *ip, void *data)
{
	hammer2_nameless_t *nl;		/* Linux */
	long removed;
	hammer2_ioc_bulkfree_t *bfi = data;
	hammer2_dev_t *hmp;
	hammer2_pfs_t *pmp;
	hammer2_chain_t *vchain;
	int error = 0, didsnap, etmp, i;

	ip = ip->pmp->iroot;

	hmp = ip->pmp->pfs_hmps[0];
	if (hmp == NULL)
		return (EINVAL);
	if (bfi == NULL)
		return (EINVAL);

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	/*
	 * Bulkfree has to be serialized to guarantee at least one sync
	 * inbetween bulkfrees.
	 */
	hammer2_lk_ex(&hmp->bflk);
	hammer2_ahead_set(hmp, 0);	/* Linux: the freemap says what is used */

	/* Sync all mounts related to the media. */
	hammer2_lk_ex(&hammer2_mntlk);
	TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
		for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
			if (pmp->pfs_hmps[i] != hmp)
				continue;
			/* XXX Linux: was hammer2_vfs_sync_pmp(), always 0 */
			etmp = hammer2_vfs_sync_dev(pmp, hmp);
			if (etmp && (error == 0 || error == ENOSPC))
				error = etmp;
			break;
		}
	}
	hammer2_lk_unlock(&hammer2_mntlk);

	/*
	 * XXX Linux: of a PFS whose sync did not commit, the blocks given out
	 * since the last one are reached from memory alone.  Two passes freed
	 * them under a file that then read as EIO.  On a sound device it is
	 * room that the sync lacked.  The live topology below is no way out,
	 * an inode that is not in the tree yet is missing from it.
	 */
	if (error) {
		if (!hammer2_dev_in_error(hmp))
			error = ENOSPC;
		goto failed;
	}
	if (error && error != ENOSPC)
		goto failed;

	/*
	 * If we have an ENOSPC error we have to bulkfree on the live
	 * topology.  Otherwise we can bulkfree on a snapshot.
	 */
	if (error) {
		hprintf("WARNING: bulkfree forced to use live topology due to "
		    "ENOSPC\n");
		vchain = &hmp->vchain;
		hammer2_chain_ref(vchain);
		didsnap = 0;
	} else {
		vchain = hammer2_chain_bulksnap(hmp);
		didsnap = 1;
	}

	/*
	 * Normal bulkfree operations do not require a transaction because
	 * they operate on a snapshot, and so can run concurrently with
	 * any operation except another bulkfree.
	 *
	 * If we are running bulkfree on the live topology we have to be
	 * in a FLUSH transaction.
	 */
	if (didsnap == 0)
		hammer2_trans_init(hmp->spmp, HAMMER2_TRANS_ISFLUSH);
	nl = hmalloc(sizeof(*nl), M_HAMMER2, M_WAITOK | M_ZERO);	/* Linux */
	error = hammer2_bulkfree_pass(hmp, vchain, bfi, nl);
	if (didsnap) {
		hammer2_chain_bulkdrop(vchain);
	} else {
		hammer2_chain_drop(vchain);
		hammer2_trans_done(hmp->spmp, HAMMER2_TRANS_ISFLUSH |
		    HAMMER2_TRANS_SIDEQ);
	}
	error = hammer2_error_to_errno(error);

	/*
	 * Linux: this PFS, then the others mounted from the device, those of
	 * them without a remote element: hammer2_mntlk keeps them mounted and
	 * no peer is waited for under it.
	 */
	if (nl->count) {
		removed = hammer2_ioctl_nameless(ip->pmp, nl);
		hammer2_lk_ex(&hammer2_mntlk);
		TAILQ_FOREACH(pmp, &hammer2_pfslist, mntentry) {
			int here = 0;

			for (i = 0; i < HAMMER2_MAXCLUSTER; ++i) {
				if (pmp->pfs_hmps[i] == hmp)
					here = 1;
				if (hammer2_pfs_slot_is_conn(pmp, i))
					break;
			}
			if (here && i == HAMMER2_MAXCLUSTER && pmp != ip->pmp)
				removed += hammer2_ioctl_nameless(pmp, nl);
		}
		hammer2_lk_unlock(&hammer2_mntlk);
		if (removed)
			kprintf("HAMMER2: bulkfree removed %ld files a crash left with no name, their space is free after two more passes%s\n",
			    removed, nl->more ? ", more are left" : "");
	}
	hfree(nl, M_HAMMER2, sizeof(*nl));

failed:
	hammer2_ahead_set(hmp, 1);	/* Linux */
	hammer2_lk_unlock(&hmp->bflk);
	return (error);
}

/*
 * Unconditionally delete meta-data in a hammer2 filesystem.
 */
static int
hammer2_ioctl_destroy(hammer2_inode_t *ip, void *data)
{
#ifdef HAMMER2_INVARIANTS
	hammer2_ioc_destroy_t *iocd = data;
	hammer2_pfs_t *pmp = ip->pmp;
	int error;

	if (pmp->rdonly)
		return (EROFS);
	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	switch (iocd->cmd) {
	case HAMMER2_DELETE_FILE:
		/*
		 * Destroy a bad directory entry by name.  Caller must
		 * pass the directory as fd.
		 */
		{
		hammer2_xop_unlink_t *xop;

		if (iocd->path[sizeof(iocd->path)-1]) {
			error = EINVAL;
			break;
		}
		if (ip->meta.type != HAMMER2_OBJTYPE_DIRECTORY) {
			error = EINVAL;
			break;
		}
		hammer2_trans_init(pmp, 0);
		hammer2_inode_lock(ip, 0);

		xop = hammer2_xop_alloc(ip, HAMMER2_XOP_MODIFYING);
		hammer2_xop_setname(&xop->head, iocd->path, strlen(iocd->path));
		xop->isdir = -1;
		xop->dopermanent =
		    H2DOPERM_PERMANENT | H2DOPERM_FORCE | H2DOPERM_IGNINO;
		hammer2_xop_start(&xop->head, &hammer2_unlink_desc);
		error = hammer2_xop_collect(&xop->head, 0);
		error = hammer2_error_to_errno(error);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);

		hammer2_inode_unlock(ip);
		hammer2_trans_done(pmp, HAMMER2_TRANS_SIDEQ);
		}
		break;
	case HAMMER2_DELETE_INUM:
		/* Destroy a bad inode by inode number. */
		{
		hammer2_xop_lookup_t *xop;

		if (iocd->inum < 1) {
			error = EINVAL;
			break;
		}
		hammer2_trans_init(pmp, 0);

		xop = hammer2_xop_alloc(pmp->iroot, HAMMER2_XOP_MODIFYING);
		xop->lhc = iocd->inum;
		hammer2_xop_start(&xop->head, &hammer2_delete_desc);
		error = hammer2_xop_collect(&xop->head, 0);
		error = hammer2_error_to_errno(error);
		hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);

		hammer2_trans_done(pmp, HAMMER2_TRANS_SIDEQ);
		}
		break;
	default:
		error = EINVAL;
		break;
	}

	return (error);
#else
	return (EOPNOTSUPP);
#endif
}

/*
 * Grow a filesystem into its partition size.
 */
static int
hammer2_ioctl_growfs(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_growfs_t *grow = data;
	hammer2_dev_t *hmp;
	hammer2_off_t size, delta;
	hammer2_tid_t mtid;
	struct folio *folio;	/* XXX Linux: was struct buf, GEOM consumer, daddr_t */
	int i, error;

	hmp = ip->pmp->pfs_hmps[0];
	if (hmp == NULL)
		return (EINVAL);

	if (hammer2_is_rdonly(ip->pmp->mp))
		return (EROFS);
	if (hammer2_pfs_refuses(ip->pmp))	/* Linux */
		return (EIO);

	if (hmp->nvolumes > 1) {
		hprintf("growfs currently unsupported with multiple volumes\n");
		return (EOPNOTSUPP);
	}
	KKASSERT(hmp->total_size == hmp->voldata.volu_size);

	/* Get media size. */
	/* XXX Linux: the block device's own size, not a GEOM provider's. */
	size = bdev_nr_bytes(file_bdev(TAILQ_FIRST(&hmp->devvp_list)->bdev_file));
	hprintf("growfs partition-auto to %016llx\n", (long long)size);

	/* Expand to devvp size unless specified. */
	grow->modified = 0;
	if (grow->size == 0) {
		grow->size = size;
	} else if (grow->size > size) {
		hprintf("growfs size %016llx exceeds device size %016llx\n",
		    (long long)grow->size, (long long)size);
		return (EINVAL);
	}

	/*
	 * This is typically ~8MB alignment to avoid edge cases accessing
	 * reserved blocks at the base of each 2GB zone.
	 */
	grow->size &= ~HAMMER2_VOLUME_ALIGNMASK64;
	delta = grow->size - hmp->voldata.volu_size;

	/* Maximum allowed size is 2^63. */
	if (grow->size > 0x7FFFFFFFFFFFFFFFLU) {
		hprintf("growfs failure, limit is 2^63 - 1 bytes\n");
		return (EINVAL);
	}

	/* We can't shrink a filesystem. */
	if (grow->size < hmp->voldata.volu_size) {
		hprintf("growfs failure, would shrink from %016llx to %016llx\n",
		    (long long)hmp->voldata.volu_size, (long long)grow->size);
		return (EINVAL);
	}

	if (delta == 0) {
		hprintf("growfs - size did not change\n");
		return (0);
	}

	error = hammer2_volhdr_hold(hmp, grow->size);	/* Linux */
	if (error)
		return (error);

	/*
	 * Clear any new volume header backups that we extend into.
	 * Skip volume headers that are already part of the filesystem.
	 */
	for (i = 0; i < HAMMER2_NUM_VOLHDRS; ++i) {
		if (i * HAMMER2_ZONE_BYTES64 < hmp->voldata.volu_size)
			continue;
		if (i * HAMMER2_ZONE_BYTES64 >= grow->size)
			break;
		hprintf("growfs - clear volhdr %d\n", i);
		/*
		 * XXX Linux: upstream's bread() and bwrite() on the device, as
		 * hammer2_xop_inode_flush() writes a header here.  Not the DIO
		 * layer: the copy lies past the end of the volume until the
		 * sizes below move, and hammer2_io_alloc() refuses it.
		 */
		folio = read_mapping_folio(hmp->bdev_file->f_mapping,
		    (i * HAMMER2_ZONE_BYTES64) >> PAGE_SHIFT, hmp->bdev_file);
		if (IS_ERR(folio)) {
			hprintf("I/O error %d\n", (int)-PTR_ERR(folio));
			return (EINVAL);
		}
		if (WARN_ON_ONCE(folio_size(folio) < HAMMER2_VOLUME_BYTES)) {
			folio_put(folio);
			return (EIO);
		}
		folio_lock(folio);
		folio_zero_range(folio, offset_in_folio(folio,
		    i * HAMMER2_ZONE_BYTES64), HAMMER2_VOLUME_BYTES);
		folio_mark_dirty(folio);
		folio_unlock(folio);
		folio_put(folio);
		error = filemap_write_and_wait_range(hmp->bdev_file->f_mapping,
		    i * HAMMER2_ZONE_BYTES64,
		    i * HAMMER2_ZONE_BYTES64 + HAMMER2_VOLUME_BYTES - 1);
		if (error) {
			hprintf("I/O error %d\n", -error);
			return (EINVAL);
		}
	}

	hammer2_trans_init(hmp->spmp, HAMMER2_TRANS_ISFLUSH);
	mtid = hammer2_trans_sub(hmp->spmp);

	hprintf("growfs - expand by %016llx to %016llx mtid %016llx\n",
	    (long long)delta, (long long)grow->size, (long long)mtid);

	hammer2_voldata_lock(hmp);
	hammer2_voldata_modify(hmp);

	/*
	 * NOTE: Just adjusting total_size for a single-volume filesystem
	 *	 or for the last volume in a multi-volume filesystem, is
	 *	 fine.  But we can't grow any other partition in a multi-volume
	 *	 filesystem.  For now we just punt (at the top) on any
	 *	 multi-volume filesystem.
	 */
	hmp->voldata.volu_size = grow->size;
	/*
	 * XXX Linux: DragonFly's 24a9bebad.  A version 1 volume keeps 0 here,
	 * and hammer2_verify_volumes_1() refuses to mount one that does not.
	 */
	if (hmp->voldata.version >= HAMMER2_VOL_VERSION_MULTI_VOLUMES)
		hmp->voldata.total_size += delta;
	hmp->voldata.allocator_size += delta;
	hmp->voldata.allocator_free += delta;
	hmp->total_size += delta;
	hmp->volumes[0].size += delta; /* note: indexes first (only) volume */

	hammer2_voldata_unlock(hmp);

	hammer2_trans_done(hmp->spmp,
	    HAMMER2_TRANS_ISFLUSH | HAMMER2_TRANS_SIDEQ);
	grow->modified = 1;

	/*
	 * Flush the mess right here and now.  We could just let the
	 * filesystem syncer do it, but this was a sensitive operation
	 * so don't take any chances.
	 */
	return (hammer2_sync(ip->pmp->mp, MNT_WAIT)); /* XXX Linux: was 0 */
}

/*
 * Get a list of volumes.
 */
static int
hammer2_ioctl_volume_list(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_volume_list_t *vollist = data;
	hammer2_ioc_volume_t entry;
	hammer2_volume_t *vol;
	hammer2_dev_t *hmp = ip->pmp->pfs_hmps[0];
	int i, error = 0, cnt = 0;

	if (hmp == NULL)
		return (EINVAL);

	for (i = 0; i < hmp->nvolumes; ++i) {
		if (cnt >= vollist->nvolumes)
			break;
		vol = &hmp->volumes[i];
		bzero(&entry, sizeof(entry));
		/* Copy hammer2_volume_t fields. */
		entry.id = vol->id;
		/*
		 * XXX Linux: was bcopy of sizeof(entry.path) from a string
		 * kstrdup() sized to its length, a read past the allocation
		 * that KASAN reports; the string copy is what was meant.
		 */
		strscpy_pad(entry.path, vol->dev->path);
		entry.offset = vol->offset;
		entry.size = vol->size;
		/*
		 * XXX Linux: was copyout.  volumes is a user pointer carried
		 * in a header the four trees share, so the address space is
		 * named here rather than there.
		 */
		error = copy_to_user((void __user *)&vollist->volumes[cnt],
		    &entry, sizeof(entry)) ? EFAULT : 0;
		if (error)
			return (error);
		cnt++;
	}
	vollist->nvolumes = cnt;
	vollist->version = hmp->voldata.version;
	/* XXX Linux: was bcopy, as above */
	strscpy_pad(vollist->pfs_name, ip->pmp->pfs_names[0]);

	return (error);
}

/*
 * Get a list of volumes (version 2).
 */
static int
hammer2_ioctl_volume_list2(hammer2_inode_t *ip, void *data)
{
	hammer2_ioc_volume_list2_t *vollist = data;
	hammer2_ioc_volume2_t *entry;
	hammer2_volume_t *vol;
	hammer2_dev_t *hmp = ip->pmp->pfs_hmps[0];
	int i, error = 0, cnt = 0;

	if (hmp == NULL)
		return (EINVAL);

	for (i = 0; i < hmp->nvolumes; ++i) {
		if (cnt >= vollist->nvolumes)
			break;
		vol = &hmp->volumes[i];
		entry = &vollist->volumes[cnt];
		/* Copy hammer2_volume_t fields. */
		entry->id = vol->id;
		strscpy_pad(entry->path, vol->dev->path);	/* XXX Linux */
		entry->offset = vol->offset;
		entry->size = vol->size;
		cnt++;
	}
	vollist->nvolumes = cnt;
	vollist->version = hmp->voldata.version;
	/* XXX Linux: was bcopy, as above */
	strscpy_pad(vollist->pfs_name, ip->pmp->pfs_names[0]);

	return (error);
}

int
hammer2_ioctl_impl(struct inode *vp, unsigned int com, void *data, int fflag,
    const struct cred *cred)	/* XXX Linux: was struct vnode, u_long, struct ucred */
{
	hammer2_inode_t *ip = VTOI(vp);
	int error;

	switch (com) {
	case HAMMER2IOC_VERSION_GET:
		error = hammer2_ioctl_version_get(ip, data);
		break;
	case HAMMER2IOC_RECLUSTER:
		error = hammer2_ioctl_recluster(ip, data);
		break;
	case HAMMER2IOC_REMOTE_SCAN:
		error = hammer2_ioctl_remote_scan(ip, data);
		break;
	case HAMMER2IOC_REMOTE_ADD:
		error = hammer2_ioctl_remote_add(ip, data);
		break;
	case HAMMER2IOC_REMOTE_DEL:
		error = hammer2_ioctl_remote_del(ip, data);
		break;
	case HAMMER2IOC_REMOTE_REP:
		error = hammer2_ioctl_remote_rep(ip, data);
		break;
	case HAMMER2IOC_SOCKET_GET:
		error = hammer2_ioctl_socket_get(ip, data);
		break;
	case HAMMER2IOC_SOCKET_SET:
		error = hammer2_ioctl_socket_set(ip, data);
		break;
	case HAMMER2IOC_PFS_GET:
		error = hammer2_ioctl_pfs_get(ip, data);
		break;
	case HAMMER2IOC_PFS_LOOKUP:
		error = hammer2_ioctl_pfs_lookup(ip, data);
		break;
	case HAMMER2IOC_PFS_CREATE:
		error = hammer2_ioctl_pfs_create(ip, data);
		break;
	case HAMMER2IOC_PFS_DELETE:
		error = hammer2_ioctl_pfs_delete(ip, data);
		break;
	case HAMMER2IOC_PFS_SNAPSHOT:
		error = hammer2_ioctl_pfs_snapshot(ip, data);
		break;
	case HAMMER2IOC_INODE_GET:
		error = hammer2_ioctl_inode_get(ip, data);
		break;
	case HAMMER2IOC_INODE_SET:
		error = hammer2_ioctl_inode_set(ip, data);
		break;
	case HAMMER2IOC_DEBUG_DUMP:
		error = hammer2_ioctl_debug_dump(ip, *(unsigned int *)data);
		break;
	case HAMMER2IOC_EMERG_MODE:
		error = hammer2_ioctl_emerg_mode(ip, *(unsigned int *)data);
		break;
	case HAMMER2IOC_BULKFREE_SCAN:
		error = hammer2_ioctl_bulkfree_scan(ip, data);
		break;
	case HAMMER2IOC_DESTROY:
		error = hammer2_ioctl_destroy(ip, data);
		break;
	case HAMMER2IOC_GROWFS:
		error = hammer2_ioctl_growfs(ip, data);
		break;
	case HAMMER2IOC_VOLUME_LIST:
		error = hammer2_ioctl_volume_list(ip, data);
		break;
	case HAMMER2IOC_VOLUME_LIST2:
		error = hammer2_ioctl_volume_list2(ip, data);
		break;
	/* XXX Linux: FIOSEEKDATA and FIOSEEKHOLE are ->llseek here, not ioctls. */
	default:
		/*
		 * XXX Linux: EOPNOTSUPP on a BSD reaches userland as ENOTTY,
		 * the ioctl layer mapping it; nothing maps it here, so an
		 * unrecognized command reported "Operation not supported"
		 * where every other Linux driver reports "Inappropriate
		 * ioctl for device". The refusals above stay EOPNOTSUPP:
		 * they are commands this port has, declining the request.
		 */
		error = ENOTTY;
		break;
	}
	/* XXX Linux: the in_seek assertion went with the seek ioctls above. */

	return (error);
}
