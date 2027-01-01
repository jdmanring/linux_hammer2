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

#include "hammer2.h"

struct hammer2_fiterate {
	hammer2_off_t	bpref;
	hammer2_off_t	bnext;
	int		loops;
	int		relaxed;
};

typedef struct hammer2_fiterate hammer2_fiterate_t;

static int hammer2_freemap_try_alloc(hammer2_chain_t **, hammer2_blockref_t *,
    int, hammer2_fiterate_t *, hammer2_tid_t, hammer2_ahead_t *);
static void hammer2_freemap_init(hammer2_dev_t *, hammer2_key_t,
    hammer2_chain_t *);
static int hammer2_bmap_alloc(hammer2_dev_t *, hammer2_bmap_data_t *, uint16_t,
    int, int, int, hammer2_key_t *, int);
static int hammer2_ahead_alloc(hammer2_dev_t *, hammer2_ahead_t *,	/* Linux */
    hammer2_blockref_t *, int);
static void hammer2_ahead_take(hammer2_dev_t *, hammer2_ahead_t *,
    hammer2_bmap_data_t *, hammer2_key_t);
static void hammer2_ahead_return(hammer2_dev_t *, hammer2_ahead_t *);
static int hammer2_freemap_iterate(hammer2_chain_t **, hammer2_chain_t **,
    hammer2_fiterate_t *);

/*
 * Linux: what the freemap handed out.  The types have a lock each.
 */
static void
hammer2_alloc_count_bytes(const hammer2_blockref_t *bref, size_t bytes)
{
	__atomic_fetch_add(bref->type == HAMMER2_BREF_TYPE_DATA ?
	    &hammer2_alloc_data_bytes : &hammer2_alloc_meta_bytes, bytes,
	    __ATOMIC_RELAXED);
}

/*
 * Calculate the device offset for the specified FREEMAP_NODE or FREEMAP_LEAF
 * bref.  Return a combined media offset and physical size radix.  Freemap
 * chains use fixed storage offsets in the 4MB reserved area at the
 * beginning of each 1GB zone.
 *
 * Rotate between eight possibilities.  Theoretically this means we have seven
 * good freemaps in case of a crash which we can use as a base for the fixup
 * scan at mount-time.
 */
static int
hammer2_freemap_reserve(hammer2_chain_t *chain, int radix)
{
	hammer2_blockref_t *bref = &chain->bref;
	hammer2_off_t off;
	int index, index_inc;
#ifdef INVARIANTS
	size_t bytes;

	/* Physical allocation size. */
	bytes = (size_t)1 << radix;
#endif
	/*
	 * Calculate block selection index 0..7 of current block.  If this
	 * is the first allocation of the block (verses a modification of an
	 * existing block), we use index 0, otherwise we use the next rotating
	 * index.
	 */
	if ((bref->data_off & ~HAMMER2_OFF_MASK_RADIX) == 0) {
		index = 0;
	} else {
		off = bref->data_off & ~HAMMER2_OFF_MASK_RADIX &
		    HAMMER2_SEGMASK;
		off = off / HAMMER2_PBUFSIZE;
		KKASSERT(off >= HAMMER2_ZONE_FREEMAP_00 &&
		    off < HAMMER2_ZONE_FREEMAP_END);
		index = (int)(off - HAMMER2_ZONE_FREEMAP_00) /
		    HAMMER2_ZONE_FREEMAP_INC;
		KKASSERT(index >= 0 && index < HAMMER2_NFREEMAPS);
		if (++index == HAMMER2_NFREEMAPS)
			index = 0;
	}

	/*
	 * Calculate the block offset of the reserved block.  This will
	 * point into the 4MB reserved area at the base of the appropriate
	 * 2GB zone, once added to the FREEMAP_x selection above.
	 */
	index_inc = index * HAMMER2_ZONE_FREEMAP_INC;

	switch (bref->keybits) {
	/* case HAMMER2_FREEMAP_LEVEL6_RADIX: not applicable */
	case HAMMER2_FREEMAP_LEVEL5_RADIX:	/* 4EB */
		KKASSERT(bref->type == HAMMER2_BREF_TYPE_FREEMAP_NODE);
		KKASSERT(bytes == HAMMER2_FREEMAP_LEVELN_PSIZE);
		off = H2FMBASE(bref->key, HAMMER2_FREEMAP_LEVEL5_RADIX) +
		    (index_inc + HAMMER2_ZONE_FREEMAP_00 +
		    HAMMER2_ZONEFM_LEVEL5) * HAMMER2_PBUFSIZE;
		break;
	case HAMMER2_FREEMAP_LEVEL4_RADIX:	/* 16PB */
		KKASSERT(bref->type == HAMMER2_BREF_TYPE_FREEMAP_NODE);
		KKASSERT(bytes == HAMMER2_FREEMAP_LEVELN_PSIZE);
		off = H2FMBASE(bref->key, HAMMER2_FREEMAP_LEVEL4_RADIX) +
		    (index_inc + HAMMER2_ZONE_FREEMAP_00 +
		    HAMMER2_ZONEFM_LEVEL4) * HAMMER2_PBUFSIZE;
		break;
	case HAMMER2_FREEMAP_LEVEL3_RADIX:	/* 64TB */
		KKASSERT(bref->type == HAMMER2_BREF_TYPE_FREEMAP_NODE);
		KKASSERT(bytes == HAMMER2_FREEMAP_LEVELN_PSIZE);
		off = H2FMBASE(bref->key, HAMMER2_FREEMAP_LEVEL3_RADIX) +
		    (index_inc + HAMMER2_ZONE_FREEMAP_00 +
		    HAMMER2_ZONEFM_LEVEL3) * HAMMER2_PBUFSIZE;
		break;
	case HAMMER2_FREEMAP_LEVEL2_RADIX:	/* 256GB */
		KKASSERT(bref->type == HAMMER2_BREF_TYPE_FREEMAP_NODE);
		KKASSERT(bytes == HAMMER2_FREEMAP_LEVELN_PSIZE);
		off = H2FMBASE(bref->key, HAMMER2_FREEMAP_LEVEL2_RADIX) +
		    (index_inc + HAMMER2_ZONE_FREEMAP_00 +
		    HAMMER2_ZONEFM_LEVEL2) * HAMMER2_PBUFSIZE;
		break;
	case HAMMER2_FREEMAP_LEVEL1_RADIX:	/* 1GB */
		KKASSERT(bref->type == HAMMER2_BREF_TYPE_FREEMAP_LEAF);
		KKASSERT(bytes == HAMMER2_FREEMAP_LEVELN_PSIZE);
		off = H2FMBASE(bref->key, HAMMER2_FREEMAP_LEVEL1_RADIX) +
		    (index_inc + HAMMER2_ZONE_FREEMAP_00 +
		    HAMMER2_ZONEFM_LEVEL1) * HAMMER2_PBUFSIZE;
		break;
	default:
		hpanic("bad radix %d", bref->keybits);
		return (HAMMER2_ERROR_EIO);	/* XXX Linux: hpanic returns */
	}
	bref->data_off = off | radix;

	return (0);
}

/*
 * Normal freemap allocator.
 *
 * Use available hints to allocate space using the freemap.  Create missing
 * freemap infrastructure on-the-fly as needed (including marking initial
 * allocations using the iterator as allocated, instantiating new 2GB zones,
 * and dealing with the end-of-media edge case).
 *
 * bpref is only used as a heuristic to determine locality of reference.
 * This function is a NOP if bytes is 0.
 */
int
hammer2_freemap_alloc(hammer2_chain_t *chain, size_t bytes)
{
	hammer2_ahead_t *ah;
	hammer2_dev_t *hmp = chain->hmp;
	hammer2_blockref_t *bref = &chain->bref;
	hammer2_chain_t *parent;
	hammer2_tid_t mtid;
	hammer2_fiterate_t iter;
	int radix, error, retried = 0;	/* Linux: retried */
	unsigned int hindex;

	/*
	 * If allocating or downsizing to zero we just get rid of whatever
	 * data_off we had.
	 */
	if (bytes == 0) {
		bref->data_off = 0;
		return (0);
	}

	KKASSERT(hmp->spmp);
	mtid = hammer2_trans_sub(hmp->spmp);

	/*
	 * Validate the allocation size.  It must be a power of 2.
	 * For now require that the caller be aware of the minimum
	 * allocation (1K).
	 */
	radix = hammer2_getradix(bytes);
	KKASSERT((size_t)1 << radix == bytes);

	if (bref->type == HAMMER2_BREF_TYPE_FREEMAP_NODE ||
	    bref->type == HAMMER2_BREF_TYPE_FREEMAP_LEAF) {
		/*
		 * Freemap blocks themselves are assigned from the reserve
		 * area, not allocated from the freemap.
		 */
		return (hammer2_freemap_reserve(chain, radix));
	}

#if defined(HAMMER2_LOCKDEBUG)
	/*
	 * XXX Linux: a refusal on demand, debug build only.  The reserve
	 * keeps a fill from ever reaching an allocation failure, so the
	 * paths behind one are run by counting allocations and refusing
	 * every one past the module parameter, as a full freemap would.
	 */
	if (hammer2_fail_alloc_after && (hammer2_fail_alloc_dev == 0 ||
	    hammer2_fail_alloc_dev == new_encode_dev(
	    TAILQ_FIRST(&hmp->devvp_list)->devno)) &&
	    __atomic_fetch_add(&hammer2_alloc_count, 1, __ATOMIC_RELAXED) >=
	    hammer2_fail_alloc_after) {
		/*
		 * XXX Linux: fail_alloc_count bounds the refusals; the knob
		 * clears itself on the last one, so a window of failures
		 * inside one synchronization pass needs no timing from
		 * outside.  Zero refuses without end, as before.
		 */
		if (hammer2_fail_alloc_count &&
		    __atomic_sub_fetch(&hammer2_fail_alloc_count, 1,
				       __ATOMIC_RELAXED) == 0)
			hammer2_fail_alloc_after = 0;
		return (HAMMER2_ERROR_ENOSPC);
	}
#endif

	KKASSERT(bytes >= HAMMER2_ALLOC_MIN && bytes <= HAMMER2_ALLOC_MAX);

	/*
	 * Heuristic tracking index.  We would like one for each distinct
	 * bref type if possible.  heur_freemap[] has room for two classes
	 * for each type.  At a minimum we have to break-up our heuristic
	 * by device block sizes.
	 */
	hindex = HAMMER2_PBUFRADIX - HAMMER2_LBUFRADIX;
	KKASSERT(hindex < HAMMER2_FREEMAP_HEUR_NRADIX);
	hindex += bref->type * HAMMER2_FREEMAP_HEUR_NRADIX;
	hindex &= HAMMER2_FREEMAP_HEUR_TYPES * HAMMER2_FREEMAP_HEUR_NRADIX - 1;
	KKASSERT(hindex < HAMMER2_FREEMAP_HEUR_SIZE);

	iter.bpref = hmp->heur_freemap[hindex];
	iter.relaxed = hmp->freemap_relaxed;

	/*
	 * Make sure bpref is in-bounds.  It's ok if bpref covers a zone's
	 * reserved area, the try code will iterate past it.
	 */
	if (iter.bpref > hmp->total_size)
		iter.bpref = hmp->total_size - 1;

	/*
	 * Linux: from the segment taken ahead for this type and lane, which
	 * is the thread's, so that one writer's blocks stay together, and one
	 * a type for each 2 GiB of the volume.  Its lock comes
	 * before the freemap's chains and is held until the block's bits are
	 * set, so a segment is given back only between two allocations.
	 */
	ah = &hmp->ahead[bref->type % HAMMER2_FREEMAP_HEUR_TYPES *
	    HAMMER2_AHEAD_LANES + current->pid %
	    clamp_t(int, hmp->total_size >> 31, 1, HAMMER2_AHEAD_LANES)];
	hammer2_mtx_ex(&ah->lock);
	if (ah->base) {
		error = hammer2_ahead_alloc(hmp, ah, bref, radix);
		if (error != HAMMER2_ERROR_ENOSPC) {
			hammer2_mtx_unlock(&ah->lock);
			return (error);
		}
		hammer2_ahead_return(hmp, ah);
	}
again:
	/* Iterate the freemap looking for free space before and after. */
	parent = &hmp->fchain;
	hammer2_chain_ref(parent);
	hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
	error = HAMMER2_ERROR_EAGAIN;
	iter.bnext = iter.bpref;
	iter.loops = 0;

	while (error == HAMMER2_ERROR_EAGAIN)
		error = hammer2_freemap_try_alloc(&parent, bref, radix, &iter,
		    mtid, ah);
	if (error == 0)
		hammer2_alloc_count_bytes(bref, bytes);	/* Linux */
	hmp->freemap_relaxed |= iter.relaxed; /* heuristical, SMP race ok */
	hmp->heur_freemap[hindex] = iter.bnext;
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
	hammer2_mtx_unlock(&ah->lock);

	/* Linux: what the other types took ahead, before a refusal */
	if (error == HAMMER2_ERROR_ENOSPC && retried == 0 &&
	    atomic64_read(&hmp->ahead_free)) {
		retried = 1;
		hammer2_ahead_return_all(hmp);
		hammer2_mtx_ex(&ah->lock);
		goto again;
	}

	/*
	 * XXX Linux: what the refusal saw.  A block refused here in
	 * writeback is data write(2) accepted, and the free count the
	 * write entry judged it by is the reading that says whether the
	 * count or the map ran out first.
	 */
	if (error == HAMMER2_ERROR_ENOSPC)
		hprintf("no block of radix %d for type %d, %lld bytes counted free, relaxed %d loops %d\n",
		    radix, bref->type, (long long)hammer2_dev_free(hmp),
		    iter.relaxed, iter.loops);

	return (error);
}

static int
hammer2_freemap_try_alloc(hammer2_chain_t **parentp, hammer2_blockref_t *bref,
    int radix, hammer2_fiterate_t *iter, hammer2_tid_t mtid,
    hammer2_ahead_t *ah)
{
	hammer2_dev_t *hmp = (*parentp)->hmp;
	hammer2_off_t l0size, l1size, l1mask, key;
	hammer2_key_t key_dummy, base_key;
	hammer2_chain_t *chain;
	hammer2_bmap_data_t *bmap;
	uint16_t class;
	int error, count, start, n, availchk;
#ifdef INVARIANTS
	size_t bytes;

	/* Calculate the number of bytes being allocated. */
	bytes = (size_t)1 << radix;
#endif
	class = (bref->type << 8) | HAMMER2_PBUFRADIX;

	/*
	 * Lookup the level1 freemap chain, creating and initializing one
	 * if necessary.  Intermediate levels will be created automatically
	 * when necessary by hammer2_chain_create().
	 */
	key = H2FMBASE(iter->bnext, HAMMER2_FREEMAP_LEVEL1_RADIX);
	l0size = HAMMER2_FREEMAP_LEVEL0_SIZE;
	l1size = HAMMER2_FREEMAP_LEVEL1_SIZE;
	l1mask = l1size - 1;

	chain = hammer2_chain_lookup(parentp, &key_dummy, key, key + l1mask,
	    &error, HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_MATCHIND);
	if (chain == NULL && error) {	/* XXX Linux: unread, not missing */
		hprintf("error %d looking up the leaf at data_off %016llx\n",
		    error, (long long)bref->data_off);
	} else if (chain == NULL) {
		/*
		 * Create the missing leaf, be sure to initialize
		 * the auxillary freemap tracking information in
		 * the bref.check.freemap structure.
		 */
		error = hammer2_chain_create(parentp, &chain, NULL, hmp->spmp,
		    HAMMER2_METH_DEFAULT, key, HAMMER2_FREEMAP_LEVEL1_RADIX,
		    HAMMER2_BREF_TYPE_FREEMAP_LEAF, HAMMER2_FREEMAP_LEVELN_PSIZE,
		    mtid, 0, 0);
		KKASSERT(error == 0);
		/*
		 * XXX Linux: DragonFly's checks on this modify and the two
		 * below, which the FreeBSD port dropped.  A modify whose new
		 * block cannot be had (hammer2_io_new(), ENOMEM or a failed
		 * folio) returns with chain->data NULL, which the bzero()
		 * would write through.
		 */
		if (error == 0)
			error = hammer2_chain_modify(chain, mtid, 0, 0);
		if (error == 0) {
			bzero(&chain->data->bmdata[0],
			    HAMMER2_FREEMAP_LEVELN_PSIZE);
			chain->bref.check.freemap.bigmask = (uint32_t)-1;
			chain->bref.check.freemap.avail = l1size;
			/* bref.methods should already be inherited. */
			hammer2_freemap_init(hmp, key, chain);
		}
	} else if (chain->error) {
		/* Error during lookup. */
		hprintf("error %d at data_off %016llx\n",
		    chain->error, (long long)bref->data_off);
		error = HAMMER2_ERROR_EIO;
	} else if ((chain->bref.check.freemap.bigmask &
	    ((size_t)1 << radix)) == 0) {
		/* Already flagged as not having enough space. */
		error = HAMMER2_ERROR_ENOSPC;
	} else {
		/* XXX Linux: modified below, where upstream does it twice. */
		error = 0;
	}

	/* Scan 4MB entries. */
	if (error == 0) {
		KKASSERT(chain->bref.type == HAMMER2_BREF_TYPE_FREEMAP_LEAF);
		start = (int)((iter->bnext - key) >>
		    HAMMER2_FREEMAP_LEVEL0_RADIX);
		KKASSERT(start >= 0 && start < HAMMER2_FREEMAP_COUNT);
		error = hammer2_chain_modify(chain, mtid, 0, 0); /* XXX Linux */
		if (error)
			goto skip_scan;

		error = HAMMER2_ERROR_ENOSPC;
		for (count = 0; count < HAMMER2_FREEMAP_COUNT; ++count) {
			if (start + count >= HAMMER2_FREEMAP_COUNT &&
			    start - count < 0)
				break;

			/*
			 * Calculate bmap pointer from thart starting index
			 * forwards.
			 * NOTE: bmap pointer is invalid if n >= FREEMAP_COUNT.
			 */
			n = start + count;
			/*
			 * XXX Linux: the pointer after the bound, not before,
			 * AND not at all when the chain has no data.  A
			 * freemap leaf whose I/O failed is returned by
			 * hammer2_chain_lookup() with error EIO and
			 * chain->data still NULL -- hammer2_chain_load_data()
			 * sets the error and returns without assigning data --
			 * so `&chain->data->bmdata[n]` is a pointer into NULL
			 * and `bmap->avail` below dereferences it.  Measured
			 * 2026-10-14 under fail_make_request: a NULL+0x18
			 * dereference here, RIP hammer2_freemap_alloc+0xa31,
			 * reached from hammer2_chain_modify() when one freemap
			 * read failed; the guest then wedged with a kworker in
			 * hammer2_vfs_sync_pmp and bash in lookup_open.
			 */
			bmap = (chain->data != NULL && n < HAMMER2_FREEMAP_COUNT) ?
			    &chain->data->bmdata[n] : NULL;
			if (chain->data == NULL)
				availchk = 0;
			else if (n >= HAMMER2_FREEMAP_COUNT)
				availchk = 0;
			else if (bmap->avail)
				availchk = 1;
			else if (radix < HAMMER2_FREEMAP_BLOCK_RADIX &&
			    (bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK))
				availchk = 1;
			else
				availchk = 0;

			/*
			 * Try to allocate from a matching freemap class
			 * superblock.  If we are in relaxed mode we allocate
			 * from any freemap class superblock.
			 * NOTE: superblock ???
			 */
			if (availchk && (bmap->class == 0 ||
			    bmap->class == class || iter->relaxed)) {
				base_key = key + n * l0size;
				error = hammer2_bmap_alloc(hmp, bmap, class, n,
				    (int)bref->key, radix, &base_key, 0);
				if (error != HAMMER2_ERROR_ENOSPC) {
					if (error == 0 && iter->relaxed == 0)
						hammer2_ahead_take(hmp, ah,
						    bmap, key + n * l0size);
					key = base_key;
					break;
				}
			}

			/*
			 * Calculate bmap pointer from the starting index
			 * backwards (locality).
			 *
			 * Must recalculate after potentially having called
			 * hammer2_bmap_alloc() above in case chain was
			 * reallocated.
			 * NOTE: bmap pointer is invalid if n < 0.
			 */
			n = start - count;
			/*
			 * XXX Linux: the pointer after the bound, not before,
			 * and not at all without chain->data -- the same NULL
			 * a failed freemap leaf leaves, guarded at the forward
			 * site above.
			 */
			bmap = (chain->data != NULL && n >= 0) ?
			    &chain->data->bmdata[n] : NULL;
			if (chain->data == NULL)
				availchk = 0;
			else if (n < 0)
				availchk = 0;
			else if (bmap->avail)
				availchk = 1;
			else if (radix < HAMMER2_FREEMAP_BLOCK_RADIX &&
			    (bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK))
				availchk = 1;
			else
				availchk = 0;

			/*
			 * Try to allocate from a matching freemap class
			 * superblock.  If we are in relaxed mode we allocate
			 * from any freemap class superblock.
			 * NOTE: superblock ???
			 */
			if (availchk && (bmap->class == 0 ||
			    bmap->class == class || iter->relaxed)) {
				base_key = key + n * l0size;
				error = hammer2_bmap_alloc(hmp, bmap, class, n,
				    (int)bref->key, radix, &base_key, 0);
				if (error != HAMMER2_ERROR_ENOSPC) {
					if (error == 0 && iter->relaxed == 0)
						hammer2_ahead_take(hmp, ah,
						    bmap, key + n * l0size);
					key = base_key;
					break;
				}
			}
		}

		/*
		 * We only know for sure that we can clear the bitmap bit
		 * if we scanned the entire array (start == 0) in relaxed mode.
		 */
		if (error == HAMMER2_ERROR_ENOSPC && start == 0 &&
		    iter->relaxed)
			chain->bref.check.freemap.bigmask &=
			    (uint32_t)~((size_t)1 << radix);

		/* XXX also scan down from original count. */
skip_scan:
		;
	}

	if (error == 0) {
		/*
		 * Assert validity.  Must be beyond the static allocator used
		 * by newfs_hammer2 (and thus also beyond the aux area),
		 * not go past the volume size, and must not be in the
		 * reserved segment area for a zone.
		 */
		KKASSERT(key >= hmp->voldata.allocator_beg &&
		    key + bytes <= hmp->total_size);
		KKASSERT((key & HAMMER2_ZONE_MASK64) >= HAMMER2_ZONE_SEG);
		bref->data_off = key | radix;

		/*
		 * Record dedupability.  The dedup bits are cleared
		 * when bulkfree transitions the freemap from 11->10,
		 * and asserted to be clear on the 10->00 transition.
		 *
		 * We must record the bitmask with the chain locked
		 * at the time we set the allocation bits to avoid
		 * racing a bulkfree.
		 */
		if (bref->type == HAMMER2_BREF_TYPE_DATA)
			hammer2_io_dedup_set(hmp, bref);
	} else if (error == HAMMER2_ERROR_ENOSPC) {
		/*
		 * Return EAGAIN with next iteration in iter->bnext, or
		 * return ENOSPC if the allocation map has been exhausted.
		 */
		error = hammer2_freemap_iterate(parentp, &chain, iter);
	}

	/* Cleanup. */
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	return (error);
}

/*
 * Allocate (1<<radix) bytes from the bmap whos base data offset is (*basep).
 *
 * If the linear iterator is mid-block we use it directly (the bitmap should
 * already be marked allocated), otherwise we search for a block in the
 * bitmap that fits the allocation request.
 *
 * A partial bitmap allocation sets the minimum bitmap granularity (16KB)
 * to fully allocated and adjusts the linear allocator to allow the
 * remaining space to be allocated.
 *
 * sub_key is the lower 32 bits of the chain->bref.key for the chain whos
 * bref is being allocated.  If the radix represents an allocation >= 16KB
 * (aka HAMMER2_FREEMAP_BLOCK_RADIX) we try to use this key to select the
 * blocks directly out of the bmap.
 */
static int
hammer2_bmap_alloc(hammer2_dev_t *hmp, hammer2_bmap_data_t *bmap,
    uint16_t class, int n, int sub_key, int radix, hammer2_key_t *basep,
    int ahead)
{
	hammer2_bitmap_t bmmask, pbmmask;
	hammer2_io_t *dio;
	size_t size, bgsize;
	int bmradix, offset, i, j, pbmradix;

	size = (size_t)1 << radix;

	/* Take into account 2-bits per block when calculating bmradix. */
	if (radix <= HAMMER2_FREEMAP_BLOCK_RADIX) {
		bmradix = 2;
		/* (16K) 2 bits per allocation block */
	} else {
		bmradix = (hammer2_bitmap_t)2 <<
		    (radix - HAMMER2_FREEMAP_BLOCK_RADIX);
		/* (32K-64K) 4, 8 bits per allocation block */
	}

	/*
	 * Use the linear iterator to pack small allocations, otherwise
	 * fall-back to finding a free 16KB chunk.  The linear iterator
	 * is only valid when *NOT* on a freemap chunking boundary (16KB).
	 * If it is the bitmap must be scanned.  It can become invalid
	 * once we pack to the boundary.  We adjust it after a bitmap
	 * allocation only for sub-16KB allocations (so the perfectly good
	 * previous value can still be used for fragments when 16KB+
	 * allocations are made inbetween fragmentary allocations).
	 *
	 * Beware of hardware artifacts when bmradix == 64 (intermediate
	 * result can wind up being '1' instead of '0' if hardware masks
	 * bit-count & 63).
	 *
	 * NOTE: j needs to be even in the j= calculation.  As an artifact
	 *	 of the /2 division, our bitmask has to clear bit 0.
	 *
	 * NOTE: TODO this can leave little unallocatable fragments lying
	 *	 around.
	 */
	if (((uint32_t)bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK) + size <=
	    HAMMER2_FREEMAP_BLOCK_SIZE &&
	    (bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK) &&
	    bmap->linear < HAMMER2_SEGSIZE) {
		/*
		 * Use linear iterator if it is not block-aligned to avoid
		 * wasting space.
		 *
		 * Calculate the bitmapq[] index (i) and calculate the
		 * shift count within the 64-bit bitmapq[] entry.
		 *
		 * The freemap block size is 16KB, but each bitmap
		 * entry is two bits so use a little trick to get
		 * a (j) shift of 0, 2, 4, ... 62 in 16KB chunks.
		 */
		KKASSERT(bmap->linear >= 0);
		KKASSERT(bmap->linear + size <= HAMMER2_SEGSIZE);
		KKASSERT((bmap->linear & (HAMMER2_ALLOC_MIN - 1)) == 0);
		offset = bmap->linear;
		i = offset / (HAMMER2_SEGSIZE / HAMMER2_BMAP_ELEMENTS);
		j = (offset / (HAMMER2_FREEMAP_BLOCK_SIZE / 2)) & 62;
		bmmask = (bmradix == HAMMER2_BMAP_BITS_PER_ELEMENT) ?
		    HAMMER2_BMAP_ALLONES : ((hammer2_bitmap_t)1 << bmradix) - 1;
		bmmask <<= j;
		bmap->linear = offset + size;
	} else {
		/*
		 * Try to index a starting point based on sub_key.  This
		 * attempts to restore sequential block ordering on-disk
		 * whenever possible, even if data is committed out of
		 * order.
		 *
		 * i - Index bitmapq[], full data range represented is
		 *     HAMMER2_BMAP_SIZE.
		 *
		 * j - Index within bitmapq[i], full data range represented is
		 *     HAMMER2_BMAP_INDEX_SIZE.
		 */
		i = -1;
		j = -1;

		switch (class >> 8) {
		case HAMMER2_BREF_TYPE_DATA:
			if (radix >= HAMMER2_FREEMAP_BLOCK_RADIX) {
				i = (sub_key & HAMMER2_BMAP_MASK) /
				    (HAMMER2_BMAP_SIZE / HAMMER2_BMAP_ELEMENTS);
				j = (sub_key & HAMMER2_BMAP_INDEX_MASK) /
				    (HAMMER2_BMAP_INDEX_SIZE /
				    HAMMER2_BMAP_BLOCKS_PER_ELEMENT);
				j = j * 2;
			}
			break;
		default:
			break;
		}
		if (i >= 0) {
			KKASSERT(i < HAMMER2_BMAP_ELEMENTS);
			KKASSERT(j < 2 * HAMMER2_BMAP_BLOCKS_PER_ELEMENT);
			KKASSERT(j + bmradix <= HAMMER2_BMAP_BITS_PER_ELEMENT);
			bmmask = (bmradix == HAMMER2_BMAP_BITS_PER_ELEMENT) ?
			    HAMMER2_BMAP_ALLONES :
			    ((hammer2_bitmap_t)1 << bmradix) - 1;
			bmmask <<= j;

			/*
			 * XXX Linux: only behind a block in use.  A chunk of a
			 * file that begins inside a segment otherwise goes on
			 * at its own place in the next one, ahead of room the
			 * chunk after it then steps back to, and so does every
			 * chunk behind that.
			 */
			if ((bmap->bitmapq[i] & bmmask) == 0 &&
			    ((i | j) == 0 || (j ? bmap->bitmapq[i] >> (j - 2) :
			    bmap->bitmapq[i - 1] >> 62) & 3))
				goto success;
		}

		/*
		 * General element scan.
		 * WARNING: (j) is iterating a bit index (by 2's)
		 */
		for (i = 0; i < HAMMER2_BMAP_ELEMENTS; ++i) {
			hammer2_bitmap_t avail = ~bmap->bitmapq[i];

			bmmask = (bmradix == HAMMER2_BMAP_BITS_PER_ELEMENT) ?
			    HAMMER2_BMAP_ALLONES : ((hammer2_bitmap_t)1 << bmradix) - 1;
			/*
			 * XXX Linux: the slots at once, where upstream tests
			 * one at a time.  Each fold leaves a bit set where the
			 * run of free bits above it is twice as long; the last
			 * mask keeps the bits a slot starts at.
			 */
			for (j = 1; j < bmradix; j <<= 1)
				avail &= avail >> j;
			avail &= HAMMER2_BMAP_ALLONES / bmmask;
			if (avail) {
				j = __ffs64(avail);
				bmmask <<= j;
				goto success;
			}
		}
		/* Fragments might remain. */
		/* KKASSERT(bmap->avail == 0); */
		return (HAMMER2_ERROR_ENOSPC);
success:
		offset = i * (HAMMER2_SEGSIZE / HAMMER2_BMAP_ELEMENTS) +
		    (j * (HAMMER2_FREEMAP_BLOCK_SIZE / 2));
		if (size & HAMMER2_FREEMAP_BLOCK_MASK)
			bmap->linear = offset + size;
	}

	/* 8 x (64/2) -> 256 x 16K -> 4MB */
	KKASSERT(i >= 0 && i < HAMMER2_BMAP_ELEMENTS);

	/*
	 * Optimize the buffer cache to avoid unnecessary read-before-write
	 * operations.
	 *
	 * The device block size could be larger than the allocation size
	 * so the actual bitmap test is somewhat more involved.  We have
	 * to use a compatible buffer size for this operation.
	 */
	if ((bmap->bitmapq[i] & bmmask) == 0 && HAMMER2_PBUFSIZE != size) {
		pbmradix = (hammer2_bitmap_t)2 <<
		    (HAMMER2_PBUFRADIX - HAMMER2_FREEMAP_BLOCK_RADIX);
		pbmmask = (pbmradix == HAMMER2_BMAP_BITS_PER_ELEMENT) ?
		    HAMMER2_BMAP_ALLONES : ((hammer2_bitmap_t)1 << pbmradix) - 1;

		while ((pbmmask & bmmask) == 0)
			pbmmask <<= pbmradix;

		if ((bmap->bitmapq[i] & pbmmask) == 0 &&	/* Linux */
		    class >> 8 == HAMMER2_BREF_TYPE_INDIRECT && !hmp->rconn) {
			hammer2_io_fresh(hmp, class >> 8,
			    *basep + (offset & ~HAMMER2_PBUFMASK));
		} else if ((bmap->bitmapq[i] & pbmmask) == 0) {
			/* XXX Linux: cleared, the block is written whole */
			hammer2_io_new(hmp, class >> 8,
			    (*basep + (offset & ~HAMMER2_PBUFMASK)) |
			    hammer2_getradix(HAMMER2_PBUFSIZE),
			    HAMMER2_PBUFSIZE, &dio);
			hammer2_io_putblk(&dio);
		}
	}

	/*
	 * Calculate the bitmap-granular change in bgsize for the volume
	 * header.  We cannot use the fine-grained change here because
	 * the bulkfree code can't undo it.  If the bitmap element is already
	 * marked allocated it has already been accounted for.
	 */
	if (radix < HAMMER2_FREEMAP_BLOCK_RADIX) {
		if (bmap->bitmapq[i] & bmmask)
			bgsize = 0;
		else
			bgsize = HAMMER2_FREEMAP_BLOCK_SIZE;
	} else {
		bgsize = size;
	}

	/*
	 * Adjust the bitmap, set the class (it might have been 0),
	 * and available bytes, update the allocation offset (*basep)
	 * from the L0 base to the actual offset.
	 *
	 * Do not override the class if doing a relaxed class allocation.
	 *
	 * avail must reflect the bitmap-granular availability.  The allocator
	 * tests will also check the linear iterator.
	 */
	bmap->bitmapq[i] |= bmmask;
	if (bmap->class == 0)
		bmap->class = class;
	bmap->avail -= bgsize;
	*basep += offset;

	/*
	 * Adjust the volume header's allocator_free parameter.  This
	 * parameter has to be fixed up by bulkfree which has no way to
	 * figure out sub-16K chunking, so it must be adjusted by the
	 * bitmap-granular size.
	 */
	if (ahead) {	/* Linux: counted when the segment was taken */
		atomic64_sub(bgsize, &hmp->ahead_free);
	} else if (bgsize) {
		hammer2_voldata_lock(hmp);
		hammer2_voldata_modify_head(hmp);	/* Linux */
		hmp->voldata.allocator_free -= bgsize;
		hammer2_voldata_unlock(hmp);
	}

	return (0);
}

/*
 * Linux: the free space of a device, with what is taken ahead and not used.
 */
hammer2_off_t
hammer2_dev_free(hammer2_dev_t *hmp)
{
	return (READ_ONCE(hmp->voldata.allocator_free) +
	    atomic64_read(&hmp->ahead_free));
}

/*
 * Linux: the blocks of an element of the bitmap that are free, two bits each.
 */
static hammer2_bitmap_t
hammer2_bitmap_free(hammer2_bitmap_t map)
{
	map = ~(map | (map >> 1)) & (HAMMER2_BMAP_ALLONES / 3);

	return (map * 3);
}

/*
 * Linux: moves bytes between the free count of the volume header and the one
 * in memory.
 */
static void
hammer2_ahead_count(hammer2_dev_t *hmp, int64_t bytes)
{
	hammer2_voldata_lock(hmp);
	hammer2_voldata_modify_head(hmp);
	hmp->voldata.allocator_free -= bytes;
	atomic64_add(bytes, &hmp->ahead_free);
	hammer2_voldata_unlock(hmp);
}

/*
 * Linux: allocate from the segment taken ahead, whose lock is held.  The
 * conditions are the ones hammer2_freemap_try_alloc() tests.
 */
static int
hammer2_ahead_alloc(hammer2_dev_t *hmp, hammer2_ahead_t *ah,
    hammer2_blockref_t *bref, int radix)
{
	hammer2_bmap_data_t *bmap = &ah->bmap;
	hammer2_key_t key = ah->base;
	int error;

	if (bmap->avail == 0 && (radix >= HAMMER2_FREEMAP_BLOCK_RADIX ||
	    (bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK) == 0))
		return (HAMMER2_ERROR_ENOSPC);
	error = hammer2_bmap_alloc(hmp, bmap, bmap->class, 0, (int)bref->key,
	    radix, &key, 1);
	if (error)
		return (error);
	bref->data_off = key | radix;
	if (bref->type == HAMMER2_BREF_TYPE_DATA)
		hammer2_io_dedup_set(hmp, bref);
	hammer2_alloc_count_bytes(bref, (size_t)1 << radix);
	return (0);
}

/*
 * Linux: take the segment at base ahead.  Its leaf is locked and modified,
 * and one block was just allocated from it.
 */
static void
hammer2_ahead_take(hammer2_dev_t *hmp, hammer2_ahead_t *ah,
    hammer2_bmap_data_t *bmap, hammer2_key_t base)
{
	int i;

	hammer2_mtx_assert_locked(&ah->lock);
	if (ah->base || !READ_ONCE(hmp->ahead_on) ||
	    bmap->avail < HAMMER2_AHEAD_MIN)
		return;
	ah->bmap = *bmap;
	ah->base = base;
	for (i = 0; i < HAMMER2_BMAP_ELEMENTS; ++i)
		bmap->bitmapq[i] |= hammer2_bitmap_free(bmap->bitmapq[i]);
	bmap->avail = 0;
	bmap->linear = HAMMER2_SEGSIZE;
	hammer2_ahead_count(hmp, ah->bmap.avail);
}

/*
 * Linux: give back what is left of a segment, whose lock is held.  A leaf
 * that cannot be read or modified keeps it allocated, as a crash does.
 */
static void
hammer2_ahead_return(hammer2_dev_t *hmp, hammer2_ahead_t *ah)
{
	hammer2_chain_t *parent, *chain;
	hammer2_bmap_data_t *bmap;
	hammer2_key_t key, key_dummy;
	int64_t avail = ah->bmap.avail;
	int error;

	key = H2FMBASE(ah->base, HAMMER2_FREEMAP_LEVEL1_RADIX);
	parent = &hmp->fchain;
	hammer2_chain_ref(parent);
	hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
	chain = hammer2_chain_lookup(&parent, &key_dummy, key,
	    key + HAMMER2_FREEMAP_LEVEL1_MASK, &error,
	    HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_MATCHIND);
	if (chain && error == 0)
		error = chain->error;
	if (chain && error == 0)
		error = hammer2_chain_modify(chain,
		    hammer2_trans_sub(hmp->spmp), 0, 0);
	if (chain && error == 0) {
		bmap = &chain->data->bmdata[(ah->base - key) >>
		    HAMMER2_FREEMAP_LEVEL0_RADIX];
		/*
		 * Whole: nothing else changes a segment that is taken, and a
		 * chunk a bulkfree had staged is allocated again by the small
		 * block that was packed into it.
		 */
		*bmap = ah->bmap;
		chain->bref.check.freemap.bigmask = (uint32_t)-1;
		hammer2_ahead_count(hmp, -avail);
	} else {
		hprintf("error %d giving back the segment at %016llx\n",
		    error, (long long)ah->base);
		atomic64_sub(avail, &hmp->ahead_free);
	}
	ah->base = 0;
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
}

/*
 * Linux: give back every segment there is.
 */
void
hammer2_ahead_return_all(hammer2_dev_t *hmp)
{
	hammer2_ahead_t *ah;
	int i;

	for (i = 0; i < HAMMER2_AHEAD_SLOTS; ++i) {
		ah = &hmp->ahead[i];
		hammer2_mtx_ex(&ah->lock);
		if (ah->base)
			hammer2_ahead_return(hmp, ah);
		hammer2_mtx_unlock(&ah->lock);
	}
}

/*
 * Linux: allow segments to be taken ahead or not, and give back every one
 * there is.  A bulkfree and the recovery compare the freemap with the tree,
 * and a device that is let go, or whose mount turns read-only, leaves nothing
 * allocated that no block uses.
 */
void
hammer2_ahead_set(hammer2_dev_t *hmp, int on)
{
	WRITE_ONCE(hmp->ahead_on, on);
	hammer2_ahead_return_all(hmp);
}

/*
 * Initialize a freemap for the storage area (in bytes) that begins at (key).
 */
static void
hammer2_freemap_init(hammer2_dev_t *hmp, hammer2_key_t key,
    hammer2_chain_t *chain)
{
	hammer2_off_t lokey, hikey;
	hammer2_bmap_data_t *bmap;
	int count;

	/*
	 * Calculate the portion of the 1GB map that should be initialized
	 * as free.  Portions below or after will be initialized as allocated.
	 * SEGMASK-align the areas so we don't have to worry about sub-scans
	 * or endianess when using memset.
	 *
	 * WARNING! It is possible for lokey to be larger than hikey if the
	 *	    entire 2GB segment is within the static allocation.
	 */
	/*
	 * (1) Ensure that all statically allocated space from newfs_hammer2
	 *     is marked allocated, and take it up to the level1 base for
	 *     this key.
	 */
	lokey = (hmp->voldata.allocator_beg + HAMMER2_SEGMASK64) &
	    ~HAMMER2_SEGMASK64;
	if (lokey < H2FMBASE(key, HAMMER2_FREEMAP_LEVEL1_RADIX))
		lokey = H2FMBASE(key, HAMMER2_FREEMAP_LEVEL1_RADIX);

	/*
	 * (2) Ensure that the reserved area is marked allocated (typically
	 *     the first 4MB of each 2GB area being represented).  Since
	 *     each LEAF represents 1GB of storage and the zone is 2GB, we
	 *     have to adjust lowkey upward every other LEAF sequentially.
	 */
	if (lokey < H2FMZONEBASE(key) + HAMMER2_ZONE_SEG64)
		lokey = H2FMZONEBASE(key) + HAMMER2_ZONE_SEG64;

	/*
	 * (3) Ensure that any trailing space at the end-of-volume is marked
	 *     allocated.
	 */
	hikey = key + HAMMER2_FREEMAP_LEVEL1_SIZE;
	if (hikey > hmp->total_size)
		hikey = hmp->total_size & ~HAMMER2_SEGMASK64;

	/* Heuristic highest possible value. */
	chain->bref.check.freemap.avail = HAMMER2_FREEMAP_LEVEL1_SIZE;
	bmap = &chain->data->bmdata[0];

	/* Initialize bitmap (bzero'd by caller). */
	for (count = 0; count < HAMMER2_FREEMAP_COUNT; ++count) {
		if (key < lokey || key >= hikey) {
			memset(bmap->bitmapq, -1, sizeof(bmap->bitmapq));
			bmap->avail = 0;
			bmap->linear = HAMMER2_SEGSIZE;
			chain->bref.check.freemap.avail -=
			    HAMMER2_FREEMAP_LEVEL0_SIZE;
		} else {
			bmap->avail = HAMMER2_FREEMAP_LEVEL0_SIZE;
		}
		key += HAMMER2_FREEMAP_LEVEL0_SIZE;
		++bmap;
	}
}

/*
 * The current level1 freemap has been exhausted, iterate to the next
 * one, return ENOSPC if no freemaps remain.
 *
 * At least two loops are required.  If we are not in relaxed mode and
 * we run out of storage we enter relaxed mode and do a third loop.
 * The relaxed mode is recorded back in the hmp so once we enter the mode
 * we remain relaxed until stuff begins to get freed and only do 2 loops.
 *
 * XXX This should rotate back to the beginning to handle freed-up space
 * XXX or use intermediate entries to locate free space. TODO
 */
static int
hammer2_freemap_iterate(hammer2_chain_t **parentp, hammer2_chain_t **chainp,
    hammer2_fiterate_t *iter)
{
	hammer2_dev_t *hmp = (*parentp)->hmp;

	iter->bnext &= ~HAMMER2_FREEMAP_LEVEL1_MASK;
	iter->bnext += HAMMER2_FREEMAP_LEVEL1_SIZE;

	if (iter->bnext >= hmp->total_size) {
		iter->bnext = 0;
		if (++iter->loops >= 2) {
			if (iter->relaxed == 0)
				iter->relaxed = 1;
			else
				return (HAMMER2_ERROR_ENOSPC);
		}
	}
	return (HAMMER2_ERROR_EAGAIN);
}

/*
 * Adjust the bit-pattern for data in the freemap bitmap according to
 * (how).  This code is called from on-mount recovery to fixup (mark
 * as allocated) blocks whos freemap upates might not have been committed
 * in the last crash and is used by the bulk freemap scan to stage frees.
 *
 * WARNING! Cannot be called with a empty-data bref (radix == 0).
 *
 * XXX Currently disabled when how == 0 (the normal real-time case).
 * At the moment we depend on the bulk freescan to actually free blocks.
 * It will still call this routine with a non-zero how to stage possible
 * frees and to do the actual free.
 *
 * XXX Linux: returns an error where upstream returns nothing.  A block the
 * recovery could not mark is one the allocator may hand out again, so both
 * callers have to know.
 */
int
hammer2_freemap_adjust(hammer2_dev_t *hmp, hammer2_blockref_t *bref, int how)
{
	hammer2_off_t data_off = bref->data_off;
	hammer2_chain_t *chain, *parent;
	hammer2_bmap_data_t *bmap;
	hammer2_key_t key, key_dummy;
	hammer2_off_t l1size, l1mask;
	hammer2_tid_t mtid;
	hammer2_bitmap_t *bitmap;
	const hammer2_bitmap_t bmmask00 = 0;
	//hammer2_bitmap_t bmmask01;
	//hammer2_bitmap_t bmmask10;
	hammer2_bitmap_t bmmask11;
	uint16_t class;
	int error, radix, start, count, off, modified = 0;
	size_t bgsize = 0;

	KKASSERT(how == HAMMER2_FREEMAP_DORECOVER);

	KKASSERT(hmp->spmp);
	mtid = hammer2_trans_sub(hmp->spmp);

	radix = (int)data_off & HAMMER2_OFF_MASK_RADIX;
	/*
	 * XXX Linux: a directory entry whose name fits its blockref has no
	 * block, and the recovery comes here with it.  Upstream asserts.
	 */
	if (radix == 0)
		return (0);
	KKASSERT(radix <= HAMMER2_RADIX_MAX);

	data_off &= ~HAMMER2_OFF_MASK_RADIX;

	class = (bref->type << 8) | HAMMER2_PBUFRADIX;

	/*
	 * We can't adjust the freemap for data allocations made by
	 * newfs_hammer2.
	 */
	if (data_off < hmp->voldata.allocator_beg)
		return (0);

	KKASSERT((data_off & HAMMER2_ZONE_MASK64) >= HAMMER2_ZONE_SEG);

	/* Lookup the level1 freemap chain.  The chain must exist. */
	key = H2FMBASE(data_off, HAMMER2_FREEMAP_LEVEL1_RADIX);
	l1size = HAMMER2_FREEMAP_LEVEL1_SIZE;
	l1mask = l1size - 1;

	parent = &hmp->fchain;
	hammer2_chain_ref(parent);
	hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);

	chain = hammer2_chain_lookup(&parent, &key_dummy, key, key + l1mask,
	    &error, HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_MATCHIND);

	/* Stop early if we are trying to free something but no leaf exists. */
	if (chain == NULL && how != HAMMER2_FREEMAP_DORECOVER) {
		hprintf("no chain at data_off %016llx\n",
		    (long long)bref->data_off);
		goto done;
	}
	/* XXX Linux: the pointer tested as well as the error */
	if (chain && chain->error) {
		error = chain->error;	/* XXX Linux: returned */
		hprintf("error %d at data_off %016llx\n",
		    chain->error, (long long)bref->data_off);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
		goto done;
	}
	/*
	 * XXX Linux: a lookup that failed says nothing of whether the leaf
	 * exists, and a leaf created in its place calls every block it covers
	 * free.
	 */
	if (chain == NULL && error) {
		hprintf("error %d looking up the leaf at data_off %016llx\n",
		    error, (long long)bref->data_off);
		goto done;
	}

	/*
	 * Create any missing leaf(s) if we are doing a recovery (marking
	 * the block(s) as being allocated instead of being freed).  Be sure
	 * to initialize the auxillary freemap tracking info in the
	 * bref.check.freemap structure.
	 */
	if (chain == NULL && how == HAMMER2_FREEMAP_DORECOVER) {
		error = hammer2_chain_create(&parent, &chain, NULL, hmp->spmp,
		    HAMMER2_METH_DEFAULT, key, HAMMER2_FREEMAP_LEVEL1_RADIX,
		    HAMMER2_BREF_TYPE_FREEMAP_LEAF,
		    HAMMER2_FREEMAP_LEVELN_PSIZE, mtid, 0, 0);
		if (error == 0)
			error = hammer2_chain_modify(chain, mtid, 0, 0);
		/*
		 * XXX Linux: upstream's "handle error", here as the lookup's
		 * error is handled above.  The pass went on to bzero() and to
		 * the bitmap through chain->data, NULL after a failed modify
		 * and chain itself after a failed create.
		 */
		if (error) {
			hprintf("error %d creating leaf at data_off %016llx\n",
			    error, (long long)bref->data_off);
			if (chain) {
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
				chain = NULL;
			}
			goto done;
		}
		bzero(&chain->data->bmdata[0], HAMMER2_FREEMAP_LEVELN_PSIZE);
		chain->bref.check.freemap.bigmask = (uint32_t)-1;
		chain->bref.check.freemap.avail = l1size;
		/* bref.methods should already be inherited. */
		hammer2_freemap_init(hmp, key, chain);
	}

	/*
	 * Calculate the bitmask (runs in 2-bit pairs).
	 *
	 * XXX Linux: upstream masks with 15, half of a 64-bit element's 32
	 * blocks, so a block in the upper half of every 512 KiB had a block of
	 * the lower half marked for it and stayed free after the recovery.
	 */
	start = ((int)(data_off >> HAMMER2_FREEMAP_BLOCK_RADIX) &
	    (HAMMER2_BMAP_BLOCKS_PER_ELEMENT - 1)) * 2;
	//bmmask01 = (hammer2_bitmap_t)1 << start;
	//bmmask10 = (hammer2_bitmap_t)2 << start;
	bmmask11 = (hammer2_bitmap_t)3 << start;

	/*
	 * Fixup the bitmap.  Partial blocks cannot be fully freed unless
	 * a bulk scan is able to roll them up.
	 */
	if (radix < HAMMER2_FREEMAP_BLOCK_RADIX)
		count = 1;
	else
		count = 1 << (radix - HAMMER2_FREEMAP_BLOCK_RADIX);

	/*
	 * [re]load the bmap and bitmap pointers.  Each bmap entry covers
	 * a 4MB swath.  The bmap itself (LEVEL1) covers 2GB.
	 *
	 * Be sure to reset the linear iterator to ensure that the adjustment
	 * is not ignored.
	 */
again:
	bmap = &chain->data->bmdata[(int)(data_off >> HAMMER2_SEGRADIX) &
	    (HAMMER2_FREEMAP_COUNT - 1)];
	bitmap = &bmap->bitmapq[(int)(data_off >> (HAMMER2_SEGRADIX - 3)) & 7];
	off = (int)(data_off & HAMMER2_SEGMASK);

	if (modified)
		bmap->linear = 0;

	while (count) {
		KKASSERT(bmmask11);
		if (how == HAMMER2_FREEMAP_DORECOVER) {
			/*
			 * Recovery request, mark as allocated.
			 *
			 * XXX Linux: and take the linear iterator out of a
			 * chunk this block lies in at or past it.  Small
			 * blocks share a chunk, so one allocated since the
			 * freemap's last flush finds the chunk's bits set, and
			 * upstream leaves the iterator to hand it out again.
			 */
			if ((*bitmap & bmmask11) != bmmask11 ||
			    ((bmap->linear & HAMMER2_FREEMAP_BLOCK_MASK) &&
			    bmap->linear >= (off & ~HAMMER2_FREEMAP_BLOCK_MASK) &&
			    bmap->linear < off + (1 << radix))) {
				if (modified == 0) {
					/* XXX Linux: the error, as above */
					error = hammer2_chain_modify(chain,
					    mtid, 0, 0);
					if (error) {
						hprintf("error %d at data_off %016llx\n",
						    error, (long long)bref->data_off);
						hammer2_chain_unlock(chain);
						hammer2_chain_drop(chain);
						goto done;
					}
					modified = 1;
					goto again;
				}
				if ((*bitmap & bmmask11) == bmmask00) {
					bmap->avail -=
					    HAMMER2_FREEMAP_BLOCK_SIZE;
					bgsize += HAMMER2_FREEMAP_BLOCK_SIZE;
				}
				if (bmap->class == 0)
					bmap->class = class;
				*bitmap |= bmmask11;
			}
		}
		--count;
		//bmmask01 <<= 2;
		//bmmask10 <<= 2;
		bmmask11 <<= 2;
	}

	/*
	 * chain->bref.check.freemap.bigmask (XXX)
	 *
	 * Setting bigmask is a hint to the allocation code that there might
	 * be something allocatable.  We also set this in recovery... it
	 * doesn't hurt and we might want to use the hint for other validation
	 * operations later on.
	 *
	 * We could calculate the largest possible allocation and set the
	 * radixes that could fit, but its easier just to set bigmask to -1.
	 */
	if (modified) {
		chain->bref.check.freemap.bigmask = -1;
		hmp->freemap_relaxed = 0; /* reset heuristic */
	}

	hammer2_chain_unlock(chain);
	hammer2_chain_drop(chain);
done:
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);

	if (bgsize) {
		hammer2_voldata_lock(hmp);
		hammer2_voldata_modify_head(hmp);	/* Linux */
		hmp->voldata.allocator_free -= bgsize;
		hammer2_voldata_unlock(hmp);
	}
	return (error);
}

/*
 * Validate the freemap, in three stages.
 *
 * stage-1	ALLOCATED     -> POSSIBLY FREE
 *		POSSIBLY FREE -> POSSIBLY FREE (type corrected)
 *
 *	This transitions bitmap entries from ALLOCATED to POSSIBLY FREE.
 *	The POSSIBLY FREE state does not mean that a block is actually free
 *	and may be transitioned back to ALLOCATED in stage-2.
 *
 *	This is typically done during normal filesystem operations when
 *	something is deleted or a block is replaced.
 *
 *	This is done by bulkfree in-bulk after a memory-bounded meta-data
 *	scan to try to determine what might be freeable.
 *
 *	This can be done unconditionally through a freemap scan when the
 *	intention is to brute-force recover the proper state of the freemap.
 *
 * stage-2	POSSIBLY FREE -> ALLOCATED	(scan metadata topology)
 *
 *	This is done by bulkfree during a meta-data scan to ensure that
 *	all blocks still actually allocated by the filesystem are marked
 *	as such.
 *
 *	NOTE! Live filesystem transitions to POSSIBLY FREE can occur while
 *	      the bulkfree stage-2 and stage-3 is running.  The live filesystem
 *	      will use the alternative POSSIBLY FREE type (2) to prevent
 *	      stage-3 from improperly transitioning unvetted possibly-free
 *	      blocks to FREE.
 *
 * stage-3	POSSIBLY FREE (type 1) -> FREE	(scan freemap)
 *
 *	This is done by bulkfree to finalize POSSIBLY FREE states.
 *
 */
