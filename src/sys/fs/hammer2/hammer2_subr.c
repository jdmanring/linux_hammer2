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

/* XXX Linux: dirent's DT_* come from the kernel's own <linux/fs.h>, and
 * the signal check below no longer reads a struct proc, so signalvar
 * went with it.
 */

int
hammer2_get_dtype(uint8_t type)
{
	switch (type) {
	case HAMMER2_OBJTYPE_UNKNOWN:
		return (DT_UNKNOWN);
	case HAMMER2_OBJTYPE_DIRECTORY:
		return (DT_DIR);
	case HAMMER2_OBJTYPE_REGFILE:
		return (DT_REG);
	case HAMMER2_OBJTYPE_FIFO:
		return (DT_FIFO);
	case HAMMER2_OBJTYPE_CDEV:
		return (DT_CHR);
	case HAMMER2_OBJTYPE_BDEV:
		return (DT_BLK);
	case HAMMER2_OBJTYPE_SOFTLINK:
		return (DT_LNK);
	case HAMMER2_OBJTYPE_SOCKET:
		return (DT_SOCK);
	case HAMMER2_OBJTYPE_WHITEOUT:
		return (DT_UNKNOWN);
	default:
		return (DT_UNKNOWN);
	}
	/* not reached */
}

int
hammer2_get_vtype(uint8_t type)
{
	switch (type) {
	case HAMMER2_OBJTYPE_UNKNOWN:
		return (VBAD);
	case HAMMER2_OBJTYPE_DIRECTORY:
		return (VDIR);
	case HAMMER2_OBJTYPE_REGFILE:
		return (VREG);
	case HAMMER2_OBJTYPE_FIFO:
		return (VFIFO);
	case HAMMER2_OBJTYPE_CDEV:
		return (VCHR);
	case HAMMER2_OBJTYPE_BDEV:
		return (VBLK);
	case HAMMER2_OBJTYPE_SOFTLINK:
		return (VLNK);
	case HAMMER2_OBJTYPE_SOCKET:
		return (VSOCK);
	case HAMMER2_OBJTYPE_WHITEOUT:
		return (VBAD);
	default:
		return (VBAD);
	}
	/* not reached */
}

uint8_t
hammer2_get_obj_type(uint8_t vtype)
{
	switch (vtype) {
	case VDIR:
		return (HAMMER2_OBJTYPE_DIRECTORY);
	case VREG:
		return (HAMMER2_OBJTYPE_REGFILE);
	case VFIFO:
		return (HAMMER2_OBJTYPE_FIFO);
	case VSOCK:
		return (HAMMER2_OBJTYPE_SOCKET);
	case VCHR:
		return (HAMMER2_OBJTYPE_CDEV);
	case VBLK:
		return (HAMMER2_OBJTYPE_BDEV);
	case VLNK:
		return (HAMMER2_OBJTYPE_SOFTLINK);
	default:
		return (HAMMER2_OBJTYPE_UNKNOWN);
	}
	/* not reached */
}

/*
 * Convert a HAMMER2 64-bit time to a timespec.
 */
void
hammer2_time_to_timespec(uint64_t xtime, struct timespec64 *ts)
{					/* XXX Linux: was struct timespec */
	ts->tv_sec = (unsigned long)(xtime / 1000000);
	ts->tv_nsec = (unsigned int)(xtime % 1000000) * 1000L;
}

uint64_t
hammer2_timespec_to_time(const struct timespec64 *ts)
{					/* XXX Linux: was struct timespec */
	uint64_t xtime;

	xtime = (unsigned)(ts->tv_nsec / 1000) +
	    (unsigned long)ts->tv_sec * 1000000ULL;

	return (xtime);
}

/*
 * Convert a uuid to a unix uid or gid.
 */
uint32_t
hammer2_to_unix_xid(const struct uuid *uuid)
{
	return (*(const uint32_t *)&uuid->node[2]);
}

void
hammer2_guid_to_uuid(struct uuid *uuid, uint32_t guid)
{
	bzero(uuid, sizeof(*uuid));
	*(uint32_t *)&uuid->node[2] = guid;
}

/*
 * Borrow HAMMER1's directory hash algorithm #1 with a few modifications.
 * The filename is split into fields which are hashed separately and then
 * added together.
 *
 * Differences include: bit 63 must be set to 1 for HAMMER2 (HAMMER1 sets
 * it to 0), this is because bit63=0 is used for hidden hardlinked inodes.
 * (This means we do not need to do a 0-check/or-with-0x100000000 either).
 *
 * Also, the iscsi crc code is used instead of the old crc32 code.
 */
hammer2_key_t
hammer2_dirhash(const char *aname, size_t len)
{
	uint32_t crcx, whole;	/* Linux: whole */
	uint64_t key;
	size_t i, j;

	key = 0;

	/* m32 */
	crcx = 0;
	for (i = j = 0; i < len; ++i) {
		if (aname[i] == '.' ||
		    aname[i] == '-' ||
		    aname[i] == '_' ||
		    aname[i] == '~') {
			if (i != j)
				crcx += hammer2_icrc32(aname + j, i - j);
			j = i + 1;
		}
	}
	whole = hammer2_icrc32(aname, len);	/* Linux: a name of one run is hashed once */
	if (i != j)
		crcx += j ? hammer2_icrc32(aname + j, i - j) : whole;

	/*
	 * The directory hash utilizes the top 32 bits of the 64-bit key.
	 * Bit 63 must be set to 1.
	 */
	crcx |= 0x80000000U;
	key |= (uint64_t)crcx << 32;

	/*
	 * l16 - crc of entire filename
	 * This crc reduces degenerate hash collision conditions.
	 */
	crcx = whole ^ (whole << 16);
	key |= crcx & 0xFFFF0000U;

	/*
	 * Set bit 15.  This allows readdir to strip bit 63 so a positive
	 * 64-bit cookie/offset can always be returned, and still guarantee
	 * that the values 0x0000-0x7FFF are available for artificial entries
	 * ('.' and '..').
	 */
	key |= 0x8000U;

	return (key);
}

/*
 * Convert bytes to radix with no limitations.
 *
 * 0 bytes is special-cased to a radix of zero (which would normally
 * translate to (1 << 0) == 1).
 */
int
hammer2_getradix(size_t bytes)
{
	int radix;

	/*
	 * Optimize the iteration by pre-checking commonly used radixes.
	 */
	if (bytes == HAMMER2_PBUFSIZE)
		radix = HAMMER2_PBUFRADIX;
	else if (bytes >= HAMMER2_LBUFSIZE)
		radix = HAMMER2_LBUFRADIX;
	else if (bytes >= HAMMER2_ALLOC_MIN)	/* clamp */
		radix = HAMMER2_RADIX_MIN;
	else
		radix = 0;

	/*
	 * Iterate as needed.  Note that bytes == 0 is expected to return
	 * a radix of 0 as a special case.
	 */
	while (((size_t)1 << radix) < bytes)
		++radix;
	return (radix);
}

/*
 * The logical block size is currently always PBUFSIZE.
 */
int
hammer2_calc_logical(hammer2_inode_t *ip, hammer2_off_t uoff,
    hammer2_key_t *lbasep, hammer2_key_t *leofp)
{
	if (lbasep)
		*lbasep = uoff & ~HAMMER2_PBUFMASK64;
	if (leofp)
		*leofp = (ip->meta.size + HAMMER2_PBUFMASK64) &
		    ~HAMMER2_PBUFMASK64;

	return (HAMMER2_PBUFSIZE);
}

int
hammer2_get_logical(void)
{
	return (hammer2_calc_logical(NULL, 0, NULL, NULL));
}

/*
 * Calculate the physical block size.  pblksize <= lblksize.  Primarily
 * used to calculate a smaller physical block for the logical block
 * containing the file EOF.
 *
 * Returns 0 if the requested base offset is beyond the file EOF.
 */
int
hammer2_calc_physical(hammer2_inode_t *ip, hammer2_key_t lbase)
{
	int lblksize, pblksize, eofbytes;

	lblksize = hammer2_calc_logical(ip, lbase, NULL, NULL);
	if (lbase + lblksize <= ip->meta.size)
		return (lblksize);
	if (lbase >= ip->meta.size)
		return (0);
	eofbytes = (int)(ip->meta.size - lbase);
	pblksize = lblksize;
	while (pblksize >= eofbytes && pblksize >= HAMMER2_ALLOC_MIN)
		pblksize >>= 1;
	pblksize <<= 1;

	return (pblksize);
}

void
hammer2_update_time(uint64_t *timep)
{
	struct timespec64 ts;			/* XXX Linux: was struct timespec */

	/* XXX Linux: vfs_timestamp() honours the vfs.timestamp_precision
	 * sysctl, which Linux has no equivalent of; OpenBSD's port drops
	 * the same call for a plain gettime(). This keeps the microsecond
	 * arithmetic, which is HAMMER2's on-disk unit, and the clock is
	 * DragonFly's default one, getnanotime(), the tick clock.  It is
	 * the only clock an inode here is stamped from: the kernel's own
	 * readings, current_time() and inode_set_ctime_current(), return
	 * the coarse clock or the multigrain floor another filesystem on
	 * the machine raised, whichever is later, so a stamp from them can
	 * be ahead of one taken here a moment afterwards, which put a
	 * rename's ctime before a write's mtime; ->update_time and
	 * ->setattr in hammer2_vnops.c take theirs here instead.
	 */
	ktime_get_coarse_real_ts64(&ts);
	*timep = (unsigned long)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/*
 * Increment iostat, usually without any lock taken.
 */
void
hammer2_inc_iostat(hammer2_iostat_t *ios, int btype, size_t bytes)
{
	hammer2_iostat_unit_t *p = NULL;
#ifdef HAMMER2_INVARIANTS
	switch (btype) {
	case HAMMER2_BREF_TYPE_INODE:
		p = &ios->inode;
		break;
	case HAMMER2_BREF_TYPE_INDIRECT:
		p = &ios->indirect;
		break;
	case HAMMER2_BREF_TYPE_DATA:
		p = &ios->data;
		break;
	case HAMMER2_BREF_TYPE_DIRENT:
		p = &ios->dirent;
		break;
	case HAMMER2_BREF_TYPE_FREEMAP_NODE:
		p = &ios->freemap_node;
		break;
	case HAMMER2_BREF_TYPE_FREEMAP_LEAF:
		p = &ios->freemap_leaf;
		break;
	case HAMMER2_BREF_TYPE_FREEMAP:
		p = &ios->freemap;
		break;
	case HAMMER2_BREF_TYPE_VOLUME:
		p = &ios->volume;
		break;
	default:
		KKASSERT(0);
		break;
	}
#endif
	if (p) {
		KKASSERT(bytes > 0);;
		p->count++;
		p->bytes += bytes;
	}
}

/*
 * Print iostat, usually without any lock taken.
 */
void
hammer2_print_iostat(const hammer2_iostat_t *ios, const char *msg)
{
	debug_hprintf("iostat %s count: "
	    "inode %lu indirect %lu data %lu dirent %lu freemap_node %lu "
	    "freemap_leaf %lu freemap %lu volume %lu\n",
	    msg, ios->inode.count, ios->indirect.count, ios->data.count,
	    ios->dirent.count, ios->freemap_node.count, ios->freemap_leaf.count,
	    ios->freemap.count, ios->volume.count);

	debug_hprintf("iostat %s bytes: "
	    "inode %lx indirect %lx data %lx dirent %lx freemap_node %lx "
	    "freemap_leaf %lx freemap %lx volume %lx\n",
	    msg, ios->inode.bytes, ios->indirect.bytes, ios->data.bytes,
	    ios->dirent.bytes, ios->freemap_node.bytes, ios->freemap_leaf.bytes,
	    ios->freemap.bytes, ios->volume.bytes);
}

/*
 * Check for pending signal to allow interruption.
 */
int
hammer2_signal_check(void)
{
	/* XXX Linux: all three BSD ports return the pending signal number,
	 * taken under the proc lock.  Linux exposes no signal number to a
	 * filesystem and signal_pending() needs no lock, so this returns
	 * EINTR where they return a signal.  Every caller tests the result
	 * for non-zero and none reads the value, which is what makes the
	 * substitution safe; hammer2_os.h's tsleep() already answers the
	 * same way.
	 */
	return (signal_pending(current) ? EINTR : 0);
}

const char *
hammer2_breftype_to_str(uint8_t type)
{
	switch (type) {
	case HAMMER2_BREF_TYPE_EMPTY:
		return ("empty");
	case HAMMER2_BREF_TYPE_INODE:
		return ("inode");
	case HAMMER2_BREF_TYPE_INDIRECT:
		return ("indirect");
	case HAMMER2_BREF_TYPE_DATA:
		return ("data");
	case HAMMER2_BREF_TYPE_DIRENT:
		return ("dirent");
	case HAMMER2_BREF_TYPE_FREEMAP_NODE:
		return ("freemap_node");
	case HAMMER2_BREF_TYPE_FREEMAP_LEAF:
		return ("freemap_leaf");
	case HAMMER2_BREF_TYPE_INVALID:
		return ("invalid");
	case HAMMER2_BREF_TYPE_FREEMAP:
		return ("freemap");
	case HAMMER2_BREF_TYPE_VOLUME:
		return ("volume");
	default:
		return ("unknown");
	}
}

uid_t
hammer2_inode_to_uid(const hammer2_inode_t *ip)
{
	return (hammer2_to_unix_xid(&ip->meta.uid));
}

gid_t
hammer2_inode_to_gid(const hammer2_inode_t *ip)
{
	return (hammer2_to_unix_xid(&ip->meta.gid));
}

/*
 * XXX Linux: hammer2_getnewfsid() and its makeudev() helper are not
 * carried.  All three BSD ports build the fsid by hashing the mount
 * path out of mnt_stat.f_mntonname, and a Linux filesystem is never
 * told its mount path: the same filesystem can be mounted at several
 * places at once, so the value does not exist to be hashed.  Its only
 * caller was hammer2_vfsops.c, and Linux reports an fsid from ->statfs()
 * rather than storing one at mount time.  HAMMER2 carries a real fsid
 * in the volume header, which is the source to use.
 */
