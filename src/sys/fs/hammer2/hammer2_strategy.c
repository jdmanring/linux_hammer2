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
 * The strategy layer: the two data-path XOP handlers and the live dedup
 * heuristic.
 *
 * WHAT IS HERE AND WHAT IS NOT.  This file exists ahead of the read path
 * because the module could not link without it.  hammer2_admin.c carries
 * upstream's XOP descriptor table, which names strategy_read and
 * strategy_write, and hammer2_bulkfree.c calls hammer2_dedup_clear().
 * Three undefined symbols out of modpost is not a state a driver can be
 * loaded from, and 0.3 asks for a module that loads and unloads.
 *
 * hammer2_dedup_clear() is carried.  Both XOP handlers are floors: they
 * feed an error through the XOP protocol and warn once.  Neither was
 * reachable then, because an XOP is started from a vnode operation and
 * the port had no ->read_folio and no ->writepages to start one.  That
 * is the whole of the reason: the mount path returns success now, so
 * nothing upstream of the vnode operations holds these back.  The floors
 * are what makes that unreachability visible at link time rather than
 * asserted here.
 *
 * WHY A FLOOR RATHER THAN A CARRY.  Upstream's file is 1132 lines and is
 * not carryable: it includes <sys/bio.h>, hammer2_lz4.h and
 * <contrib/zlib/zlib.h>, and its read half copies into a struct buf.  The
 * two compression dependencies are not dependencies on Linux, which was
 * measured rather than assumed: the kernel exports LZ4_decompress_safe()
 * from vmlinux under the name upstream already calls, and zlib_inflate(),
 * zlib_inflateInit2() and zlib_inflate_workspacesize() beside it.
 *
 * Present was the only question asked of them until 2026-09-03, when the
 * SHA-256 context struct turned out to have been renamed one release above
 * the declared floor with its function names and argument order unchanged.
 * A name that resolves says nothing about the shape behind it.  So both
 * headers were compared rather than looked up: <linux/lz4.h> and
 * <linux/zlib.h> are byte-identical at v6.15 and at v7.2, which is the
 * whole range this module claims, and these four declarations cannot have
 * moved inside it.
 *
 * Nothing needs vendoring.  What remains is
 * the buffer, and that is the rewrite: the destination of a read is a
 * folio, which is why hammer2_xop_strategy carries one.
 *
 * The write handler is a floor for a second reason on top of the first.
 * The write path is 0.5.  It is not deferred here because it is hard; it
 * is deferred because a read-only milestone that can write is not a
 * read-only milestone.
 */

#include "hammer2.h"
#include "hammer2_mount.h"	/* Linux: HMNT2_PAGESUMS */
#include "hammer2_xxhash.h"	/* Linux: XXH64 for the dedup heuristic */

#include <linux/highmem.h>
#include <linux/lz4.h>	/* Linux: LZ4_decompress_safe */
#include <linux/vmalloc.h>	/* Linux: the zlib workspace */
#include <linux/zlib.h>	/* Linux: zlib_inflate */	/* Linux: memcpy_to_folio, folio_zero_range */
#include <linux/pagemap.h>	/* Linux: folio_pos, folio_unlock */
#include <linux/folio_batch.h>	/* Linux: the siblings of a split block */

/*
 * Linux: a block's hash before the core reads it, and the count of a
 * block whose hash differs after (hammer2.h, HAMMER2_FOLIO_SAMPLE).
 */
static inline uint64_t
hammer2_folio_sample(const void *data, size_t bytes)
{
#ifdef HAMMER2_FOLIO_SAMPLE
	return (XXH64(data, bytes, XXH_HAMMER2_SEED));
#else
	return (0);
#endif
}

static inline void
hammer2_folio_sampled(uint64_t before, const void *data, size_t bytes)
{
#ifdef HAMMER2_FOLIO_SAMPLE
	if (before != XXH64(data, bytes, XXH_HAMMER2_SEED))
		__atomic_fetch_add(&hammer2_folio_changed, 1, __ATOMIC_RELAXED);
#endif
}

#ifdef CONFIG_X86_64
/*
 * Linux: XXH64() of one run in one register (hammer2_xxhash.h), and a copy of
 * it past the cache where dst is not NULL, whose bytes are loaded once, so
 * the sum is of what was stored.  bytes is a multiple of 128 and not 0, dst
 * is aligned to 32.
 */
#define HAMMER2_XXH_SUM1(x)						\
	    "vpaddq %%ymm" #x ", %%ymm0, %%ymm0\n\t"			\
	    "vprolq $31, %%ymm0, %%ymm0\n\t"				\
	    "vpmullq %%ymm5, %%ymm0, %%ymm0\n\t"
#define HAMMER2_XXH_SUM4						\
	    HAMMER2_XXH_SUM1(1) HAMMER2_XXH_SUM1(2)			\
	    HAMMER2_XXH_SUM1(3) HAMMER2_XXH_SUM1(4)

DEFINE_STATIC_KEY_FALSE(hammer2_xxh64_vec);

uint64_t
hammer2_xxh64_one(void *dst, const void *src, size_t bytes, uint64_t seed)
{
	const uint8_t (*s)[128] = src, (*e)[128] = src + bytes;
	uint8_t (*d)[128] = dst;
	const uint64_t p1 = HAMMER2_XXH_P1, p2 = HAMMER2_XXH_P2;
	uint64_t v[4] = { seed + HAMMER2_XXH_P1 + HAMMER2_XXH_P2,
	    seed + HAMMER2_XXH_P2, seed, seed - HAMMER2_XXH_P1 };
	uint64_t h;

	kernel_fpu_begin();
	asm volatile("vmovdqu %0, %%ymm0\n\t"
	    "vpbroadcastq %1, %%ymm5\n\t"
	    "vpbroadcastq %2, %%ymm6" : : "m" (v), "m" (p1), "m" (p2));
	for (; d && s < e; s++, d++) {
		asm volatile("vmovdqu (%1), %%ymm1\n\t"
		    "vmovdqu 32(%1), %%ymm2\n\t"
		    "vmovdqu 64(%1), %%ymm3\n\t"
		    "vmovdqu 96(%1), %%ymm4\n\t"
		    "vmovntdq %%ymm1, (%2)\n\t"
		    "vmovntdq %%ymm2, 32(%2)\n\t"
		    "vmovntdq %%ymm3, 64(%2)\n\t"
		    "vmovntdq %%ymm4, 96(%2)\n\t"
		    "vpmullq %%ymm6, %%ymm1, %%ymm1\n\t"
		    "vpmullq %%ymm6, %%ymm2, %%ymm2\n\t"
		    "vpmullq %%ymm6, %%ymm3, %%ymm3\n\t"
		    "vpmullq %%ymm6, %%ymm4, %%ymm4\n\t"
		    HAMMER2_XXH_SUM4
		    : "=m" (*d) : "r" (s), "r" (d), "m" (*s));
	}
	for (; s < e; s++) {
		asm volatile("vpmullq (%0), %%ymm6, %%ymm1\n\t"
		    "vpmullq 32(%0), %%ymm6, %%ymm2\n\t"
		    "vpmullq 64(%0), %%ymm6, %%ymm3\n\t"
		    "vpmullq 96(%0), %%ymm6, %%ymm4\n\t"
		    HAMMER2_XXH_SUM4 : : "r" (s), "m" (*s));
	}
	asm volatile("vmovdqu %%ymm0, %0" : "=m" (v));
	kernel_fpu_end();
	if (dst)
		wmb();	/* the stores past the cache */
	h = hammer2_xxh64_end(v[0], v[1], v[2], v[3], bytes);
#if defined(HAMMER2_LOCKDEBUG)
	WARN_ONCE(static_key_enabled(&hammer2_xxh64_vec) &&
	    h != xxh64(dst ? dst : src, bytes, seed),
	    "hammer2: the vector check code is wrong\n");
#endif
	return (h);
}

/*
 * Linux: whether two runs are the same, for lengths that
 * hammer2_xxh64_usevec() takes.  0xf6 is z0 | (z1 ^ memory).
 */
static bool
hammer2_same_vec(const void *a, const void *b, size_t bytes)
{
	const uint8_t (*s)[128] = a, (*e)[128] = a + bytes, (*t)[128] = b;
	bool same;

	kernel_fpu_begin();
	asm volatile("vpxor %%ymm0, %%ymm0, %%ymm0" : :);
	for (; s < e; s++, t++) {
		asm volatile("vmovdqu64 (%0), %%zmm1\n\t"
		    "vmovdqu64 64(%0), %%zmm2\n\t"
		    "vpternlogq $0xf6, (%1), %%zmm1, %%zmm0\n\t"
		    "vpternlogq $0xf6, 64(%1), %%zmm2, %%zmm0"
		    : : "r" (s), "r" (t), "m" (*s), "m" (*t));
	}
	asm volatile("vextracti64x4 $1, %%zmm0, %%ymm1\n\t"
	    "vpor %%ymm1, %%ymm0, %%ymm0\n\t"
	    "vptest %%ymm0, %%ymm0" : "=@ccz" (same));
	kernel_fpu_end();

	return (same);
}

/* Linux: blocks are summed side by side where that is right and faster. */
static void
hammer2_xxh64_pick_lanes(const uint32_t *buf)
{
	const size_t bytes = HAMMER2_PBUFSIZE / 2;
	const void *run[HAMMER2_XXH_LANES];
	uint64_t sum[HAMMER2_XXH_LANES], one[HAMMER2_XXH_LANES];
	uint64_t t0, t1, t2, plain = U64_MAX, side = U64_MAX;
	int i, j;

	if (!hammer2_xxh64_wide() && !(boot_cpu_has(X86_FEATURE_AVX2) &&
	    cpu_has_xfeatures(XFEATURE_MASK_FPSSE | XFEATURE_MASK_YMM, NULL)))
		return;
	for (j = 0; j < HAMMER2_XXH_LANES; j++)
		run[j] = buf + 16 * j;
	for (i = 0; i < 8; i++) {
		t0 = ktime_get_ns();
		for (j = 0; j < HAMMER2_XXH_LANES; j++)
			one[j] = xxh64(run[j], bytes, i);
		t1 = ktime_get_ns();
		hammer2_xxh64_lanes(run, bytes, i, sum);
		t2 = ktime_get_ns();
		if (memcmp(one, sum, sizeof(sum)) != 0) {
			pr_warn("hammer2: blocks sum wrongly side by side, not used\n");
			return;
		}
		plain = min(plain, t1 - t0);
		side = min(side, t2 - t1);
	}
	if (side < plain)
		hammer2_ra_lanes = HAMMER2_XXH_LANES;
	pr_debug("hammer2: xxh64 of 8 runs %llu ns, side by side %llu ns\n",
	    plain, side);
}

void
hammer2_xxh64_pick(void)
{
	uint64_t t0, t1, t2, plain = U64_MAX, vec = U64_MAX;
	const int half = HAMMER2_PBUFSIZE / sizeof(uint32_t) / 2;
	uint32_t *buf;
	bool good = true;
	int i;

	buf = kmalloc(HAMMER2_PBUFSIZE, GFP_KERNEL | __GFP_NOWARN);
	if (buf == NULL)
		return;
	for (i = 0; i < 2 * half; i++)
		buf[i] = (i % half) * 0x9e3779b1U;
	hammer2_xxh64_pick_lanes(buf);
	if (!hammer2_xxh64_wide()) {
		kfree(buf);
		return;
	}
	for (i = 0; i < 8; i++) {
		uint64_t a, b;

		t0 = ktime_get_ns();
		a = xxh64(buf, HAMMER2_PBUFSIZE, i);
		t1 = ktime_get_ns();
		b = hammer2_xxh64_one(NULL, buf, HAMMER2_PBUFSIZE, i);
		t2 = ktime_get_ns();
		good = good && a == b;
		/* The halves are equal, and then but for one bit of two turns. */
		good = good && hammer2_same_vec(buf, buf + half,
		    HAMMER2_PBUFSIZE / 2);
		buf[half + i * 8] ^= 1;
		good = good && !hammer2_same_vec(buf, buf + half,
		    HAMMER2_PBUFSIZE / 2);
		buf[half + i * 8] ^= 1;
		plain = min(plain, t1 - t0);
		vec = min(vec, t2 - t1);
	}
	kfree(buf);
	if (good && vec < plain)
		static_branch_enable(&hammer2_xxh64_vec);
	if (!good)
		pr_warn("hammer2: AVX-512 sums or compares wrongly, not used\n");
	pr_debug("hammer2: xxh64 of 64 KiB %llu ns, vector %llu ns\n",
	    plain, vec);
}
#else
#define hammer2_same_vec(a, b, bytes)	false
#endif

/* Linux: bcmp() of two blocks, which is most of what a found one costs. */
static bool
hammer2_same(const void *a, const void *b, size_t bytes)
{
	bool same;

	if (!hammer2_xxh64_usevec(bytes))
		return (bcmp(a, b, bytes) == 0);
	same = hammer2_same_vec(a, b, bytes);
#if defined(HAMMER2_LOCKDEBUG)
	WARN_ONCE(same != (bcmp(a, b, bytes) == 0),
	    "hammer2: the vector comparison is wrong\n");
#endif
	return (same);
}

/*
 * Clear the live dedup heuristic.  Carried.
 */
void
hammer2_dedup_clear(hammer2_dev_t *hmp)
{
	int i;

	if (smp_load_acquire(&hmp->heur_mark) == NULL)	/* Linux */
		return;
	for (i = 0; i < HAMMER2_DEDUP_HEUR_SIZE; ++i) {
		hmp->heur_dedup[i].data_off = 0;
		hmp->heur_dedup[i].ticks = getticks() - 1;
	}
}

/*
 * XXX Linux: both handlers below are floors, not translations.
 *
 * The XOP protocol requires exactly one hammer2_xop_feed() per handler
 * call: upstream's frontend waits on the FIFO, and here, where the
 * elements run before the collect, an element that fed nothing reads as
 * still running and the call fails EINPROGRESS (hammer2_xop_collect()).
 * Feeding a NULL chain with an error is how every carried handler reports
 * one, so that is what these do.
 *
 * WARN_ONCE rather than KKASSERT: this is code written for the OS half,
 * where the port's rule is a warning plus recovery plus an errno, and the
 * recovery is the error fed to the frontend.  A reachable floor must be
 * loud once and survivable, not fatal.
 */

/*
 * Backend for a logical read: resolve the chain covering xop->lbase and
 * feed it to the frontend.
 *
 * This is the first half of upstream's hammer2_xop_strategy_read() and
 * none of the second.  Upstream's second half races the frontend to
 * complete a bio, because a DragonFly XOP runs on a backend thread and
 * either end may finish first.  hammer2_xop_start() in this port calls the
 * storage function inline on the calling thread, so there is no race to
 * win: the frontend collects after start returns, exactly as ->lookup and
 * ->iterate_shared do.  That is why hammer2_xop_strategy carries no
 * finished flag, no lock and no bio, which was decided when the struct was
 * written; the write, whose completion is in the backend, completes at its
 * last cluster element instead, as hammer2_xop_strategy_write() says.
 */
void
hammer2_xop_strategy_read(hammer2_xop_t *arg, void *scratch __maybe_unused,
    int clindex)
{
	hammer2_xop_strategy_t *xop = &arg->xop_strategy;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_dummy, lbase;
	int error;

	lbase = xop->lbase;

	parent = hammer2_inode_chain(xop->head.ip1, clindex,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent) {
		chain = hammer2_chain_lookup(&parent, &key_dummy, lbase, lbase,
		    &error, HAMMER2_LOOKUP_ALWAYS | HAMMER2_LOOKUP_SHARED);
		if (chain)
			error = chain->error;
	} else {
		error = HAMMER2_ERROR_EIO;
		chain = NULL;
	}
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
 * Decompress one LZ4 block into the folio.
 *
 * The on-media block begins with the compressed length as a plain int,
 * which upstream reads the same way, and the rest is the LZ4 stream.  The
 * logical size is always HAMMER2_PBUFSIZE, hammer2_calc_logical() having
 * no other answer, so the destination is a fixed 64 KiB.
 *
 * WHAT IS CHECKED THAT UPSTREAM ASSERTS.  Upstream reads the length and
 * KKASSERTs that it fits, which compiles out unless invariants are on, and
 * on a decompression failure it zeroes its buffer and reports success.
 * Both are readings of media this module does not trust: a length is four
 * bytes off a disk that may be corrupt or hostile, and LZ4_decompress_safe()
 * is bounded by the length it is given, so a length past the end of the
 * block is the one input that could make it read beyond the buffer.  It is
 * a branch here rather than an assertion, and a failure returns an errno
 * rather than a folio full of zeroes that every later reader would take as
 * the file's contents.
 *
 * A folio is usually the whole block: hammer2_igetv() sets the file
 * mapping's largest folio order to the block's and asks for it first, so
 * one read_folio and one decompression serve a block, as one logical
 * buffer does upstream.  Under memory pressure a folio can be one page,
 * and then the block is decompressed once per folio, which is the cost
 * of writing at all rather than refusing: forty-three reads of a
 * 176000-byte file where a block folio needs three.
 *
 * The block is decoded into buf, HAMMER2_PBUFSIZE bytes the caller owns,
 * and its logical length returned through dsizep.
 */
static int
hammer2_decompress_lz4(hammer2_chain_t *focus, const char *data, char *buf,
    size_t *dsizep)
{
	int csize, dsize;

	if (focus->bytes <= sizeof(int)) {
		WARN_ONCE(1, "hammer2: lz4 block of %u bytes\n", focus->bytes);
		return (EIO);
	}
	csize = *(const int *)data;
	if (csize <= 0 || (size_t)csize > focus->bytes - sizeof(int)) {
		WARN_ONCE(1, "hammer2: lz4 length %d in a %u byte block\n",
		    csize, focus->bytes);
		return (EIO);
	}

	dsize = LZ4_decompress_safe(data + sizeof(int), buf, csize,
	    HAMMER2_PBUFSIZE);
	if (dsize < 0) {
		WARN_ONCE(1, "hammer2: lz4 decompression failed at %llx\n",
		    (unsigned long long)focus->bref.key);
		return (EIO);
	}
	*dsizep = dsize;

	return (0);
}

/*
 * Linux: zlib's workspaces, [0] to inflate and [1] to deflate.  The last one
 * given back stays for the next block: mapping and unmapping 11 pages, or 67,
 * for each block costs more than its slot.
 */
#define HAMMER2_AGAIN_ROOM	(HAMMER2_PBUFSIZE / 8 * 5)
#define HAMMER2_AGAIN_MEM	(LZ4HC_MEM_COMPRESS + HAMMER2_AGAIN_ROOM)
#define HAMMER2_COMP_TASKS	8
static void *hammer2_zlib_kept[3][HAMMER2_COMP_TASKS]; /* 2: hammer2_compress_again()'s */

static void *
hammer2_zlib_take(int deflate)
{
	void *ws = NULL;
	int i;

	for (i = 0; i < HAMMER2_COMP_TASKS && ws == NULL; i++)
		if (READ_ONCE(hammer2_zlib_kept[deflate][i]))
			ws = xchg(&hammer2_zlib_kept[deflate][i], NULL);
	/* a writeback asks: reclaim must not wait for its folios */
	return (ws ? ws : __vmalloc(deflate == 2 ? HAMMER2_AGAIN_MEM : deflate ?
	    zlib_deflate_workspacesize(MAX_WBITS, MAX_MEM_LEVEL) :
	    zlib_inflate_workspacesize(), GFP_NOFS));
}

static void
hammer2_zlib_give(int deflate, void *ws)
{
	int i;

	for (i = 0; i < HAMMER2_COMP_TASKS && ws; i++)
		if (cmpxchg(&hammer2_zlib_kept[deflate][i], NULL, ws) == NULL)
			return;
	vfree(ws);
}

void
hammer2_zlib_exit(void)
{
	int i;

	for (i = 0; i < 3 * HAMMER2_COMP_TASKS; i++)
		vfree(hammer2_zlib_kept[i / HAMMER2_COMP_TASKS]
		    [i % HAMMER2_COMP_TASKS]);
}

/*
 * Decompress one ZLIB block into the folio.
 *
 * The kernel's zlib differs from userland's in shape and not in name,
 * which is the distinction this tree has been caught by before: a symbol
 * that resolves says nothing about the contract behind it.  There is no
 * inflateInit(); zlib_inflateInit() is a macro over zlib_inflateInit2()
 * and, like it, requires the caller to have already placed a workspace of
 * zlib_inflate_workspacesize() bytes in the stream.  Upstream's
 * inflateInit() allocates its own.
 *
 * The workspace is vmalloc'd because it is tens of kilobytes and is not
 * touched by any DMA, which is what the kernel's own callers of this
 * interface do.  There is no compressed length prefix here as there is for
 * LZ4: the block is the stream and avail_in is the whole of it, which is
 * upstream's reading too.
 *
 * The block buffer is the caller's.
 */
static int
hammer2_decompress_zlib(hammer2_chain_t *focus, const char *data, char *buf,
    size_t *dsizep)
{
	struct z_stream_s strm;
	int ret;

	memset(&strm, 0, sizeof(strm));
	strm.workspace = hammer2_zlib_take(0);	/* Linux */
	if (strm.workspace == NULL)
		return (ENOMEM);

	ret = zlib_inflateInit(&strm);
	if (ret != Z_OK) {
		hammer2_zlib_give(0, strm.workspace);
		WARN_ONCE(1, "hammer2: zlib init returned %d\n", ret);
		return (EIO);
	}

	/*
	 * Both casts are the sign difference and nothing else: zlib counts
	 * in Byte, which is unsigned char, and the media pointer and the
	 * scratch are both char *.  clang reports either under
	 * -Wpointer-sign and gcc reports neither.
	 */
	strm.next_in = (unsigned char *)data;
	strm.avail_in = focus->bytes;
	strm.next_out = (unsigned char *)buf;
	strm.avail_out = HAMMER2_PBUFSIZE;

	ret = zlib_inflate(&strm, Z_FINISH);
	*dsizep = HAMMER2_PBUFSIZE - strm.avail_out;
	zlib_inflateEnd(&strm);
	hammer2_zlib_give(0, strm.workspace);

	/*
	 * Upstream zeroes its buffer here and reports success.  A stream
	 * that did not end is a block this module could not decode, and
	 * saying so is the only answer that cannot be mistaken for a file
	 * of zeroes.
	 */
	if (ret != Z_STREAM_END) {
		WARN_ONCE(1, "hammer2: zlib inflate returned %d at %llx\n",
		    ret, (unsigned long long)focus->bref.key);
		return (EIO);
	}

	return (0);
}

/*
 * Decode one chain to the logical bytes of the block it holds.  On
 * return *srcp and *dsizep are the bytes and their count, and *basep the
 * file offset they begin at: the media itself for a block stored
 * uncompressed, the inode's own data for a file small enough to live
 * there, or *bufp for a compressed block: into, HAMMER2_PBUFSIZE bytes the
 * caller has for it, or where it has none a block-sized scratch this
 * allocates and the caller frees.  The read half of the strategy XOP
 * decodes through here and copies the part its folio covers out, and so
 * does the fill's quorum read (hammer2_strategy_fill_read()), for the
 * part of a block the page cache does not hold.  Positive errno.
 */
static int
hammer2_strategy_decode(hammer2_chain_t *focus, const char *data,
    char *into, hammer2_key_t *basep, const char **srcp, size_t *dsizep,
    char **bufp)
{
	char *buf;
	int error;

	*bufp = NULL;
	if (focus->bref.type == HAMMER2_BREF_TYPE_INODE) {
		/*
		 * The first HAMMER2_EMBEDDED_BYTES of a small file live in
		 * the inode itself, so the block base is the file base.
		 */
		const hammer2_inode_data_t *ripdata;

		ripdata = (const hammer2_inode_data_t *)data;
		*basep = 0;
		*srcp = ripdata->u.data;
		*dsizep = HAMMER2_EMBEDDED_BYTES;
		return (0);
	}

	if (focus->bref.type != HAMMER2_BREF_TYPE_DATA) {
		WARN_ONCE(1, "hammer2: bad chain type %d in read\n",
		    focus->bref.type);
		return (EIO);
	}
	*basep = focus->bref.key;

	switch (HAMMER2_DEC_COMP(focus->bref.methods)) {
	case HAMMER2_COMP_NONE:
	case HAMMER2_COMP_AUTOZERO:
		/*
		 * Stored uncompressed, so focus->bytes is the logical size
		 * and the wanted bytes can be copied straight out of it.
		 */
		*srcp = data;
		*dsizep = focus->bytes;
		return (0);
	case HAMMER2_COMP_LZ4:
	case HAMMER2_COMP_ZLIB:
		buf = into;
		if (buf == NULL)
			buf = *bufp = hmalloc(HAMMER2_PBUFSIZE, M_HAMMER2,
			    M_WAITOK);
		if (buf == NULL)
			return (ENOMEM);
		if (HAMMER2_DEC_COMP(focus->bref.methods) == HAMMER2_COMP_LZ4)
			error = hammer2_decompress_lz4(focus, data, buf, dsizep);
		else
			error = hammer2_decompress_zlib(focus, data, buf, dsizep);
		if (error) {
			if (*bufp)
				hfree(*bufp, M_HAMMER2, HAMMER2_PBUFSIZE);
			*bufp = NULL;
			return (error);
		}
		*srcp = buf;
		return (0);
	default:
		WARN_ONCE(1, "hammer2: compression method %d is not read yet\n",
		    HAMMER2_DEC_COMP(focus->bref.methods));
		return (EIO);
	}
}

/*
 * Linux: a folio of several blocks.  Each block is an XOP of its own, and
 * the low half of folio->private tells of those still out, only while
 * the folio is locked for its read or under writeback; it is zero before
 * either ends.  A read counts them, as erofs counts a folio's parts, and a
 * block that could not be read leaves HAMMER2_FOLIO_BAD beside the count.
 * A write has a bit for each, all set before the first is sent, so that a
 * writer to the folio waits for its own block alone.
 *
 * The upper half is the map of the dirty blocks, as iomap keeps one, so a
 * write of a few bytes sends one block to a new place and not all of them.
 * A folio with a map holds a reference for it, which the kernel counts for
 * any private data.  A dirty folio with no map is dirty whole, so a map can
 * be dropped at any time: the kernel asks for that ahead of a split.  The
 * bits are set ahead of the folio's dirty flag, and a write takes them after
 * it has cleared the flag, so one set beside it is written by the next.
 *
 * The kernel counts a dirty folio in full, and so does the reserve, which
 * writes everything back before it refuses (hammer2_enospace_dirty()).
 *
 * A folio of one block has the map too, of its parts of 4 KiB, which a block
 * written in place goes out by (hammer2_write_direct()).
 */
#define HAMMER2_FOLIO_OUT	0xffffffffL
#define HAMMER2_FOLIO_BAD	0x10000L	/* of a read */
#define HAMMER2_FOLIO_MAP	32

/* Linux: a regular file's largest folio */
unsigned int hammer2_folio_radix = HAMMER2_FOLIORADIX_MAX;

/* Linux: the piece of a folio of a block or more that has a bit in its map */
static unsigned int
hammer2_folio_unit(const struct folio *folio)
{
	return (hammer2_folio_big(folio) ? HAMMER2_PBUFRADIX :
	    HAMMER2_PARTRADIX);
}

static atomic_long_t *
hammer2_folio_out(struct folio *folio)
{
	BUILD_BUG_ON(sizeof(folio->private) != sizeof(atomic_long_t));
	BUILD_BUG_ON(sizeof(folio->private) != sizeof(u64));
	return ((atomic_long_t *)&folio->private);
}

/*
 * Linux: add blocks to the map.  Its reference is taken first: a folio with
 * private data and one reference short of it reads as held by nobody.
 */
static void
hammer2_folio_map(struct folio *folio, u32 map)
{
	atomic_long_t *word = hammer2_folio_out(folio);

	if (((u64)atomic_long_read(word) >> HAMMER2_FOLIO_MAP & map) == map)
		return;
	folio_get(folio);
	if ((u64)atomic_long_fetch_or((long)map << HAMMER2_FOLIO_MAP, word) >>
	    HAMMER2_FOLIO_MAP)
		folio_put(folio);
}

/* Linux: take the map, 0 where there is none. */
u32
hammer2_folio_unmap(struct folio *folio)
{
	u32 map;

	map = (u64)atomic_long_fetch_andnot((long)GENMASK(63,
	    HAMMER2_FOLIO_MAP), hammer2_folio_out(folio)) >> HAMMER2_FOLIO_MAP;
	if (map)
		folio_put(folio);
	return (map);
}

/* Linux: ->dirty_folio, the folio whole. */
bool
hammer2_dirty_folio(struct address_space *mapping, struct folio *folio)
{
	if (folio_size(folio) >= HAMMER2_PBUFSIZE)
		hammer2_folio_map(folio, GENMASK((folio_size(folio) >>
		    hammer2_folio_unit(folio)) - 1, 0));
	return (filemap_dirty_folio(mapping, folio));
}

/* Linux: len bytes at off of a locked folio have changed. */
void
hammer2_folio_dirty(struct folio *folio, size_t off, size_t len)
{
	unsigned int unit = hammer2_folio_unit(folio);

	if (folio_size(folio) < HAMMER2_PBUFSIZE || len == folio_size(folio)) {
		folio_mark_dirty(folio);
		return;
	}
	if (folio_test_dirty(folio) &&
	    (unsigned long)folio->private >> HAMMER2_FOLIO_MAP == 0)
		return;		/* dirty whole */
	hammer2_folio_map(folio, GENMASK((off + len - 1) >> unit, off >> unit));
	filemap_dirty_folio(folio->mapping, folio);
}

/* Linux: ->release_folio, called with the folio locked: dirty whole now. */
bool
hammer2_release_folio(struct folio *folio, gfp_t gfp __maybe_unused)
{
	if (folio_size(folio) >= HAMMER2_PBUFSIZE)
		hammer2_folio_unmap(folio);
	return (true);
}

/*
 * Linux: ->invalidate_folio.  The part that goes has been zeroed under the
 * folio's lock: a dirty folio's map has it from here on, and not only once
 * hammer2_zero_tail() comes to it.  The kernel of record splits the folio
 * next, and releases it first, so it goes whole anyway: this is for a folio
 * that is not split.
 */
void
hammer2_invalidate_folio(struct folio *folio, size_t off, size_t len)
{
	unsigned int unit = hammer2_folio_unit(folio);

	if (off == 0 && len == folio_size(folio))
		hammer2_release_folio(folio, 0);
	else if (len && (unsigned long)folio->private >> HAMMER2_FOLIO_MAP)
		hammer2_folio_map(folio, GENMASK((off + len - 1) >> unit,
		    off >> unit));
}

/* Linux: the bytes a folio dirty or under writeback has yet to write. */
u64
hammer2_folio_dirty_bytes(struct folio *folio)
{
	u32 map = hammer2_folio_big(folio) ?
	    (u64)atomic_long_read(hammer2_folio_out(folio)) >>
	    HAMMER2_FOLIO_MAP : 0;

	return (map ? (u64)hweight32(map) << HAMMER2_PBUFRADIX :
	    folio_size(folio));
}

/*
 * Linux: a big folio's writeback begins.  Of the blocks the file reaches,
 * those the map names go out.  With none the writeback is over.
 */
u32
hammer2_folio_write_start(struct folio *folio, u32 reach)
{
	u32 map = hammer2_folio_unmap(folio);

	if (map)
		reach &= map;
	BUILD_BUG_ON(HAMMER2_FOLIORADIX_MAX - HAMMER2_PBUFRADIX > 5);
	if (reach)
		atomic_long_or(reach, hammer2_folio_out(folio));
	else
		folio_end_writeback(folio);
	return (reach);
}

/* Linux: the write of a folio is done, or of a big one that of a block. */
void
hammer2_folio_write_done(struct folio *folio, size_t off)
{
	if (hammer2_folio_big(folio)) {
		long bit = BIT(off >> HAMMER2_PBUFRADIX);

		if ((atomic_long_fetch_andnot(bit, hammer2_folio_out(folio)) &
		    HAMMER2_FOLIO_OUT) != bit)
			return;
	}
	folio_end_writeback(folio);
}

/*
 * Linux: wait until no block with any of len bytes at off of a locked folio
 * is out.  The folio's lock keeps a new writeback from starting.  A folio
 * may be dirtied under writeback: the kernel writes it again.
 */
void
hammer2_folio_wait(struct folio *folio, size_t off, size_t len)
{
	if (folio_test_writeback(folio) && (!hammer2_folio_big(folio) ||
	    (atomic_long_read_acquire(hammer2_folio_out(folio)) &
	    GENMASK((off + len - 1) >> HAMMER2_PBUFRADIX,
	    off >> HAMMER2_PBUFRADIX)) != 0))
		folio_wait_stable(folio);
}

/*
 * Linux: zero len bytes, or none.  folio_zero_range() goes on to visit every
 * page of the folio, which costs more than the zeroing does for one block of
 * a large one.
 */
static void
hammer2_folio_zero(struct folio *folio, size_t off, size_t len)
{
	if (len)
		memset(folio_address(folio) + off, 0, len);
}

/* Linux: lay the part of a decoded block that fsize bytes at off cover. */
static void
hammer2_strategy_read_copy(struct folio *folio, size_t off, size_t fsize,
    const char *src, size_t dsize, hammer2_off_t skip)
{
	size_t len;

	if (skip >= (hammer2_off_t)dsize) {
		hammer2_folio_zero(folio, off, fsize);
		return;
	}
	len = dsize - skip;
	if (len > fsize)
		len = fsize;
	memcpy_to_folio(folio, off, src + skip, len);
	if (len < fsize)
		hammer2_folio_zero(folio, off + len, fsize - len);
}

/*
 * Fill xop->folio from the collected chain, and the folios of
 * xop->siblings the chain covers, each marked in *filledp.  Returns a
 * positive errno by the core's convention; the VFS boundary negates.
 *
 * WHAT DIFFERS FROM UPSTREAM, AND WHY IT IS NOT A LIBERTY.  Upstream
 * panics on an unknown compression type and on an unknown bref type, and
 * on a failed LZ4 decompression it zeroes its buffer, sets b_resid to 0
 * and reports success.  Neither is available here.  The port's rule for
 * the OS half is a warning plus recovery plus an errno, and more than that:
 * on Linux a folio marked uptodate is what every later reader of that file
 * offset gets, without asking this module again.  Zero-filling a folio
 * whose contents could not be decoded and calling it success is
 * indistinguishable, from userspace, from a file that really holds zeroes.
 * So every path that cannot produce the bytes returns an error and leaves
 * the folio not uptodate.
 *
 * LZ4 and ZLIB are written and measured against media that actually holds
 * each, `makefs` taking a CompressionType option.  Neither needed
 * vendoring: the kernel exports LZ4_decompress_safe() under the name
 * upstream already calls and zlib_inflate() beside it.
 */
static int
hammer2_strategy_read_completion(hammer2_xop_strategy_t *xop,
    hammer2_chain_t *focus, const char *data, unsigned int *filledp)
{
	struct folio *folio = xop->folio;
	hammer2_key_t base, pos;
	hammer2_off_t skip;
	const char *src;
	char *buf, *into = NULL;
	size_t dsize;
	size_t off = xop->lbase - folio_pos(folio);	/* Linux: a big folio's */
	unsigned int i;
	int error;

	/*
	 * Linux: a folio that holds the block takes a compressed one in place,
	 * with no copy from a scratch.  Nothing reads a folio that is locked
	 * and not up to date, so a decode that fails part way shows nowhere.
	 */
	if (folio_size(folio) >= HAMMER2_PBUFSIZE &&
	    !folio_test_highmem(folio) && xop->lbase == focus->bref.key)
		into = folio_address(folio) + off;
	error = hammer2_strategy_decode(focus, data, into, &base, &src, &dsize,
	    &buf);
	if (error)
		return (error);

	/*
	 * The chain covers a key range that begins at or below this folio,
	 * a logical block being up to HAMMER2_PBUFSIZE and a folio in a
	 * file mapping being one page under memory pressure.  So the bytes
	 * wanted start at an offset inside the block rather than at its
	 * base.  Upstream has no such offset because a DragonFly logical
	 * buffer is the block.  A file small enough to live in its inode
	 * has one block, at the file base.
	 */
	if (xop->lbase < base ||
	    (focus->bref.type == HAMMER2_BREF_TYPE_INODE && xop->lbase != 0)) {
		WARN_ONCE(1, "hammer2: chain key %llx above read at %llx\n",
		    (unsigned long long)base, (unsigned long long)xop->lbase);
		error = EIO;
		goto out;
	}
	skip = xop->lbase - base;
	if (src == into && into)
		hammer2_folio_zero(folio, off + dsize, HAMMER2_PBUFSIZE - dsize);
	else
		hammer2_strategy_read_copy(folio, off, min_t(size_t,
		    folio_size(folio), HAMMER2_PBUFSIZE), src, dsize, skip);

	/*
	 * Linux: the block's other folios, where a readahead window handed
	 * the block over as folios smaller than it.  Only a folio that
	 * begins inside this chain's block is filled from it and marked in
	 * *filledp; one outside it is left for a lookup of its own, as is
	 * every sibling of a file living in its inode.  The width is the
	 * constant and not a shift by keybits, which comes off the media
	 * unbounded: a data chain of any other width fills the one folio
	 * the lookup was made for and no more.
	 */
	if (xop->siblings && focus->bref.type == HAMMER2_BREF_TYPE_DATA &&
	    focus->bref.keybits == HAMMER2_PBUFRADIX) {
		for (i = 0; i < folio_batch_count(xop->siblings); i++) {
			pos = folio_pos(xop->siblings->folios[i]) - base;
			if (pos >= HAMMER2_PBUFSIZE)
				continue;
			hammer2_strategy_read_copy(xop->siblings->folios[i], 0,
			    folio_size(xop->siblings->folios[i]), src, dsize,
			    pos);
			*filledp |= 1U << i;
		}
	}
out:
	if (buf)
		hfree(buf, M_HAMMER2, HAMMER2_PBUFSIZE);
	return (error);
}

/*
 * Linux: end the read of one folio, or of the block at lbase of a big one,
 * uptodate only where no error was met.
 */
static void
hammer2_read_done(struct folio *folio, loff_t lbase, int error)
{
	bool big = hammer2_folio_big(folio);
	long out;

	/*
	 * Linux: the block is copied whole and a file's last block can
	 * carry bytes past its end, so zero from i_size to the end of the
	 * folio.  That is what nvextendbuf() does for upstream when a file
	 * grows, and what keeps a later extend from exposing them.
	 */
	if (error == 0) {
		loff_t isize = i_size_read(folio->mapping->host);
		loff_t end = lbase + (big ? HAMMER2_PBUFSIZE :
		    folio_size(folio));

		if (isize < end)
			folio_zero_segment(folio,
			    max(isize, lbase) - folio_pos(folio),
			    end - folio_pos(folio));
	}
	if (big) {
		if (error)
			atomic_long_or(HAMMER2_FOLIO_BAD,
			    hammer2_folio_out(folio));
		out = atomic_long_dec_return(hammer2_folio_out(folio));
		if (out & ~HAMMER2_FOLIO_BAD)
			return;
		folio->private = NULL;
		error = out != 0;
	}
	folio_end_read(folio, error == 0);
}

/*
 * Linux: a block in pieces (HAMMER2_VOL_OPT_SMALLBLOCKS).  Each is read from
 * the disk into its place in the folio, all of them at once, where nothing of
 * it is in this host's memory, and is copied from there where something is.
 */
#define HAMMER2_PIECES	(HAMMER2_PBUFSIZE >> HAMMER2_PARTRADIX)

struct hammer2_piece_rd {
	struct bio		bio;
	struct bio_vec		vec;
	struct hammer2_piece_rds *all;
	const void		*at;
	unsigned int		bytes;
	uint64_t		check;
};

struct hammer2_piece_rds {
	atomic_t		out;
	struct completion	done;
	unsigned int		n;
	struct hammer2_piece_rd	r[HAMMER2_PIECES];
};

static bool
hammer2_inode_small(const hammer2_inode_t *ip)
{
	const hammer2_dev_t *hmp = READ_ONCE(ip->pmp->pfs_hmps[0]);

	return (hmp && (hammer2_vol_opts(hmp) & HAMMER2_VOL_OPT_SMALLBLOCKS));
}

static bool
hammer2_chain_piece(const hammer2_chain_t *chain)
{
	return (chain->bref.type == HAMMER2_BREF_TYPE_DATA &&
	    chain->bref.keybits < HAMMER2_PBUFRADIX);
}

static void
hammer2_piece_end_io(struct bio *bio)
{
	struct hammer2_piece_rds *all =
	    container_of(bio, struct hammer2_piece_rd, bio)->all;

	if (atomic_dec_and_test(&all->out))
		complete(&all->done);
}

/* As hammer2_ra_direct() and hammer2_ra_direct_chain(), for one piece. */
static bool
hammer2_piece_direct(struct hammer2_piece_rds *all, hammer2_chain_t *chain,
    struct folio *folio, size_t off)
{
	hammer2_off_t pbase = chain->bref.data_off & ~HAMMER2_OFF_MASK_RADIX;
	struct hammer2_piece_rd *r;
	hammer2_volume_t *vol;
	struct folio *cached;

	if (chain->data || (chain->flags & (HAMMER2_CHAIN_MODIFIED |
	    HAMMER2_CHAIN_INITIAL)) || pbase == 0 ||
	    HAMMER2_DEC_COMP(chain->bref.methods) != HAMMER2_COMP_NONE ||
	    HAMMER2_DEC_CHECK(chain->bref.methods) != HAMMER2_CHECK_XXHASH64 ||
	    READ_ONCE(chain->hmp->iobuf_count) || hammer2_io_buf_only)
		return (false);
	vol = hammer2_get_volume(chain->hmp, pbase);
	if (vol == NULL || bdev_logical_block_size(file_bdev(
	    vol->dev->bdev_file)) > chain->bytes)
		return (false);
	cached = filemap_get_folio(vol->dev->bdev_file->f_mapping,
	    (pbase - vol->offset) >> PAGE_SHIFT);
	if (!IS_ERR(cached)) {
		folio_put(cached);
		return (false);
	}

	r = &all->r[all->n++];
	r->all = all;
	r->at = folio_address(folio) + off;
	r->bytes = chain->bytes;
	r->check = chain->bref.check.xxhash64.value;
	bio_init(&r->bio, file_bdev(vol->dev->bdev_file), &r->vec, 1,
	    REQ_OP_READ);
	r->bio.bi_iter.bi_sector = (pbase - vol->offset) >> SECTOR_SHIFT;
	r->bio.bi_end_io = hammer2_piece_end_io;
	bio_add_folio_nofail(&r->bio, folio, r->bytes, off);
	hammer2_inc_iostat(&chain->hmp->iostat_read, chain->bref.type,
	    r->bytes);
	atomic_inc(&all->out);
	submit_bio(&r->bio);
	return (true);
}

/* Each piece's own sum, once all are here. */
static bool
hammer2_pieces_wait(struct hammer2_piece_rds *all)
{
	struct hammer2_piece_rd *r;
	bool good = true;

	if (!atomic_dec_and_test(&all->out))
		wait_for_completion(&all->done);
	for (r = all->r; r < all->r + all->n; r++) {
		if (r->bio.bi_status || XXH64(r->at, r->bytes,
		    XXH_HAMMER2_SEED) != r->check)
			good = false;
		bio_uninit(&r->bio);
	}
	return (good);
}

/*
 * Linux: fill len bytes of folio, which are the file's at from, if the block
 * there is in pieces.  Otherwise false, with nothing done.
 */
static bool
hammer2_read_pieces(hammer2_inode_t *ip, struct folio *folio, loff_t from,
    size_t len, int *errorp)
{
	struct hammer2_piece_rds *all;
	hammer2_chain_t *parent, *chain;
	hammer2_key_t key_dummy, pos = from;
	struct blk_plug plug;
	size_t n, off, skip;
	bool found = false;
	int error = 0;

	all = kzalloc_obj(*all, GFP_NOFS);
again:
	if (all) {
		atomic_set(&all->out, 1);
		init_completion(&all->done);
	}
	parent = hammer2_inode_chain(ip, 0,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	blk_start_plug(&plug);
	while (parent && pos < from + len) {
		chain = hammer2_chain_lookup(&parent, &key_dummy, pos, pos,
		    &error, HAMMER2_LOOKUP_NODATA | HAMMER2_LOOKUP_SHARED);
		if (chain == NULL || error || !hammer2_chain_piece(chain)) {
			/* the pieces of a block leave no part of it out */
			if (found && error == 0)
				error = HAMMER2_ERROR_EIO;
			if (chain) {
				hammer2_chain_unlock(chain);
				hammer2_chain_drop(chain);
			}
			break;
		}
		found = true;
		skip = pos - chain->bref.key;
		n = min_t(size_t, ((size_t)1 << chain->bref.keybits) - skip,
		    from + len - pos);
		off = pos - folio_pos(folio);
		if (chain->error || chain->bytes != 1U << chain->bref.keybits) {
			error = chain->error ?: HAMMER2_ERROR_EIO;
		} else if (all == NULL || n != chain->bytes ||
		    !hammer2_piece_direct(all, chain, folio, off)) {
			hammer2_chain_lock(chain, HAMMER2_RESOLVE_ALWAYS |
			    HAMMER2_RESOLVE_SHARED | HAMMER2_RESOLVE_LOCKAGAIN);
			error = chain->error;
			if (error == 0)
				memcpy(folio_address(folio) + off,
				    chain->data->buf + skip, n);
			hammer2_chain_unlock(chain);
		}
		pos += n;
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		if (error)
			break;
	}
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	blk_finish_plug(&plug);
	if (all) {
		bool good = hammer2_pieces_wait(all);

		kfree(all);
		all = NULL;
		if (!good && error == 0) {
			/* through the chains, which try again and report */
			pos = from;
			goto again;
		}
	}
	*errorp = error;
	return (found);
}

/*
 * Read one folio of a regular file and, where siblings is not NULL, the
 * other folios of its block a readahead window holds, in one XOP.  lbase is
 * the folio's position, or that of the one block wanted of a big folio.
 *
 * A folio arrives locked and must leave unlocked on every path,
 * including every error: a folio released still locked leaves the next
 * reader in folio_wait_locked() forever, which is a hang and writes no
 * report.  folio_mark_uptodate() is what makes the contents authoritative
 * for every later reader without asking this module again, so it is set
 * only where the bytes are known to be right.
 *
 * Linux: the BSD ports run one strategy read per logical buffer, which
 * is the block.  The page cache hands a block over as up to sixteen
 * folios wherever it allocates at the mapping's minimum order, a page:
 * the first window of a read or a fault (page_cache_sync_ra() and
 * do_sync_mmap_readahead() start at order 0) and every forced one
 * (page_cache_ra_unbounded()).  A lookup for each of them is fifteen the
 * block does not need, so the one made for the first folio fills the
 * rest.  A sibling its chain does not cover is read by itself afterwards,
 * as every sibling is when the read fails.
 *
 * held is the block's chain where the window's lookup has a reference to it,
 * which spares this one building it again.  It goes ahead of the folios'
 * unlock, since they are what keeps the inode, and so the volume, here.
 */
static int
hammer2_read_block(struct folio *folio, loff_t lbase,
    struct folio_batch *siblings, hammer2_chain_t *held)
{
	hammer2_xop_strategy_t *xop;
	hammer2_inode_t *ip = VTOI(folio->mapping->host);
	hammer2_chain_t *focus;
	const char *data;
	bool guarded = false;	/* Linux: the rerun under the order */
	unsigned int filled, si;
	int cerror, error;

	if (hammer2_inode_small(ip)) {		/* Linux */
		bool pieces;

		hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
		pieces = hammer2_read_pieces(ip, folio, lbase,
		    min_t(size_t, folio_size(folio), HAMMER2_PBUFSIZE),
		    &cerror);
		hammer2_inode_unlock(ip);
		if (pieces) {
			filled = 0;
			error = hammer2_error_to_errno(cerror);
			goto done;
		}
	}
again:
	filled = 0;
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	if (guarded)
		down_read(&ip->xop_sem);	/* Linux */
	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_STRATEGY);
	xop->lbase = lbase;
	xop->folio = folio;
	xop->siblings = siblings;
	hammer2_xop_start(&xop->head, &hammer2_strategy_read_desc);

	cerror = hammer2_xop_collect(&xop->head, 0);
	error = hammer2_error_to_errno(cerror);
	if (error == 0) {
		focus = xop->head.cluster.focus;
		data = hammer2_xop_gdata(&xop->head)->buf;
		error = hammer2_strategy_read_completion(xop, focus, data,
		    &filled);
		hammer2_xop_pdata(&xop->head);
	} else if (error == ENOENT) {
		/*
		 * No chain covers this offset, which is a hole rather than
		 * a failure.  Upstream zeroes the buffer and reports
		 * success at the same place.  A block the masters disagree
		 * on is not one: the collect fails it, and it reads EIO.
		 */
		hammer2_folio_zero(folio, lbase - folio_pos(folio),
		    min_t(size_t, folio_size(folio), HAMMER2_PBUFSIZE));
		/*
		 * Linux: and the block's other folios with it.  A data
		 * chain is created a block wide (hammer2_assign_physical()),
		 * so none covers them either, which is what a block-sized
		 * folio zeroed here on a lookup of its first byte already
		 * takes on trust.
		 */
		for (si = 0; siblings && si < folio_batch_count(siblings);
		    si++) {
			hammer2_folio_zero(siblings->folios[si], 0,
			    folio_size(siblings->folios[si]));
			filled |= 1U << si;
		}
		error = 0;
	}
	/*
	 * A failed read names what each element fed, so a read that fails
	 * on a cluster can be told apart by element in the log.
	 */
	if (error && (hammer2_debug & 0x0100)) {
		hammer2_cluster_t *cl = &xop->head.cluster;
		int i;

		kprintf("H2 READ inum=%016llx lbase=%016llx collect=%08x "
		    "error=%d focus=%d\n", (unsigned long long)ip->meta.inum,
		    (unsigned long long)xop->lbase, cerror, error,
		    cl->focus ? cl->focus_index : -1);
		for (i = 0; i < cl->nchains; ++i) {
			hammer2_chain_t *ch = cl->array[i].chain;

			kprintf("H2 READ  elm %d type %d chain %s key=%016llx "
			    "tid=%016llx cerr=%08x err=%08x\n", i,
			    ip->pmp->pfs_types[i], ch ? "yes" : "no",
			    ch ? (unsigned long long)ch->bref.key : 0ULL,
			    ch ? (unsigned long long)ch->bref.modify_tid : 0ULL,
			    ch ? ch->error : 0, cl->array[i].error);
		}
	}
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	if (guarded)
		up_read(&ip->xop_sem);	/* Linux */
	hammer2_inode_unlock(ip);
	/*
	 * Linux: a write beside the read, not a disagreement on media, is
	 * waited out by running once more under the order's read side
	 * (hammer2.h); an EDEADLK under it is final.
	 */
	if (cerror == HAMMER2_ERROR_EDEADLK && !guarded) {
		guarded = true;
		HAMMER2_XOP_RERUN();
		goto again;
	}

done:
	if (held)
		hammer2_chain_drop(held);
	hammer2_read_done(folio, lbase, error);
	for (si = 0; siblings && si < folio_batch_count(siblings); si++) {
		folio = siblings->folios[si];
		if (error == 0 && (filled & (1U << si)))
			hammer2_read_done(folio, folio_pos(folio), 0);
		else
			hammer2_read_block(folio, folio_pos(folio), NULL, NULL);
	}

	/* The block is already named in dmesg by hammer2_chain_testcheck(). */
	return (hammer2_vfs_errno(error));	/* Linux: negative, EDOM is EIO */
}

/*
 * Linux: read the blocks of a readahead window, each on a worker.
 *
 * hammer2_read_folio() verifies the block's checksum and copies it in
 * the caller's context, one block at a time, and on a release kernel
 * that one reader is the ceiling of a sequential read: a third of its
 * profile is xxh64, a sixth the copy, and the device is idle while it
 * runs.  btrfs verifies in bio completion on every CPU.  This hands
 * each block of the window to an unbound workqueue and returns, so the
 * verify and the copy run on as many CPUs as there are blocks in
 * flight; the window is the superblock's bdi, 4 MiB, sixty-four
 * blocks.  readahead_folio() hands each folio locked with the page
 * cache's reference and no other, and hammer2_read_block() unlocks it
 * on every path, which is the whole contract: a locked folio cannot be
 * truncated or evicted from under the worker, so the inode outlives
 * the work.  Where the work item cannot be allocated the block is read
 * in place, which is what happened for every folio before this.
 */
struct hammer2_ra_work {
	struct work_struct work;
	struct list_head entry;
	struct folio *folio;
	loff_t lbase;			/* its position, or its block's */
	struct folio_batch siblings;	/* the rest of the folio's block */
	hammer2_chain_t *chain;		/* a reference, or NULL */
	struct block_device *bdev;	/* NULL if not read directly */
	sector_t sector;		/* where the block starts on it */
	uint64_t check;			/* the blockref's, of a direct read */
	u32 sum;			/* and its page's, where one is set */
	blk_status_t status;		/* its bio's */
	/*
	 * Direct reads side by side in a window are checked by one worker:
	 * the first holds the others and how many bios are still out.
	 */
	struct hammer2_ra_work *lead;
	struct hammer2_ra_work *peer[2 * HAMMER2_XXH_LANES];
	unsigned int npeer;
	atomic_t out;
	bool good;			/* its check code was found equal */
	bool one;			/* a page that has its own sum */
	bool			hole;		/* no block: zeroes */
	struct hammer2_ra_work *on;	/* whose bio reads it: w or a peer */
	struct bio bio;
	struct bio_vec bvecs[HAMMER2_PBUFSIZE >> PAGE_SHIFT];
};

struct workqueue_struct *hammer2_ra_wq;	/* Linux */
unsigned int hammer2_ra_lanes = 1;	/* Linux: blocks checked together */
static void hammer2_direct_work_fn(struct work_struct *);
static void hammer2_dedup_record(hammer2_chain_t *, hammer2_io_t *,
    const char *, u32);

/*
 * Linux: the sums of a block's pages, for a read of one page to check it
 * without the other fifteen.  Each is 28 bits of a CRC32C that starts from
 * the block's own check code, and the sixteen fill the 56 bytes of the check
 * field behind that code.  Nothing else writes or reads those bytes; 0 in all
 * of them is no sums.  Where a driver without them left an old block's beside
 * a new code they are wrong, and the read takes the whole block.
 */
#define HAMMER2_PAGE_SUMS	16
#define HAMMER2_PAGE_SUM_MASK	0x0fffffffU

static u32
hammer2_page_sum(u64 check, unsigned int i, const char *page)
{
	return (crc32c(lower_32_bits(check) + i, page, SZ_4K) &
	    HAMMER2_PAGE_SUM_MASK);
}

/* Two sums to seven bytes, little endian. */
static u32
hammer2_page_sum_get(const hammer2_blockref_t *bref, unsigned int i)
{
	__le64 two = 0;

	memcpy(&two, (const char *)bref->check.xxhash64.reserved + i / 2 * 7,
	    7);
	return ((le64_to_cpu(two) >> (i & 1 ? 28 : 0)) & HAMMER2_PAGE_SUM_MASK);
}

static bool
hammer2_page_sums_there(const hammer2_blockref_t *bref)
{
	return (PAGE_SIZE == SZ_4K && bref->type == HAMMER2_BREF_TYPE_DATA &&
	    HAMMER2_DEC_CHECK(bref->methods) == HAMMER2_CHECK_XXHASH64 &&
	    HAMMER2_DEC_COMP(bref->methods) == HAMMER2_COMP_NONE &&
	    (bref->data_off & HAMMER2_OFF_MASK_RADIX) == HAMMER2_PBUFRADIX &&
	    memchr_inv(bref->check.xxhash64.reserved, 0,
	    sizeof(bref->check.xxhash64.reserved)) != NULL);
}

/* data is what the block's check code was just made of. */
void
hammer2_page_sums(hammer2_chain_t *chain, const char *data)
{
	hammer2_blockref_t *bref = &chain->bref;
	char *out = (char *)bref->check.xxhash64.reserved;
	unsigned int i;
	__le64 two;

	if (bref->type != HAMMER2_BREF_TYPE_DATA)
		return;
	if (chain->hmp == NULL || (chain->hmp->hflags & HMNT2_PAGESUMS) == 0 ||
	    chain->bytes != HAMMER2_PBUFSIZE ||
	    HAMMER2_DEC_COMP(bref->methods) != HAMMER2_COMP_NONE) {
		memset(out, 0, sizeof(bref->check.xxhash64.reserved));
		return;
	}
	for (i = 0; i < HAMMER2_PAGE_SUMS; i += 2, out += 7) {
		two = cpu_to_le64(hammer2_page_sum(bref->check.xxhash64.value,
		    i, data + i * SZ_4K) |
		    (u64)hammer2_page_sum(bref->check.xxhash64.value, i + 1,
		    data + (i + 1) * SZ_4K) << 28);
		memcpy(out, &two, 7);
	}
}

/*
 * Linux: a block written to the device from the file's own folio.
 *
 * The ordinary write copies the block into the device mapping and writes it
 * from there, so the page cache holds it twice and moves it twice, as the
 * ordinary read did (hammer2_ra_direct()).  A whole block stored as it is
 * needs neither: the bio names the folio, which stays under writeback until
 * the device has it.
 *
 * The chain names the block, with its check code, before the block is on the
 * device.  Nothing may follow it there early.  A volume header waits for the
 * writes that were begun ahead of it (hammer2_direct_wait()).  A reader
 * through the file finds the folio, which cannot be evicted before the write
 * is done, and one through the device mapping is held off by the dio
 * (hammer2_io_direct()).
 */
struct hammer2_wr {
	struct llist_node node;
	hammer2_io_t *dio;
	struct folio *copy;	/* what is written, or NULL: the file's folio */
	struct hammer2_sent *sent;	/* the generation it joined */
#if defined(HAMMER2_LOCKDEBUG)
	struct delayed_work hold;	/* hammer2_direct_hold_ms */
#endif
	struct bio bio;
	struct bio_vec bvec;
};

void
hammer2_direct_init(hammer2_dev_t *hmp)
{
	spin_lock_init(&hmp->direct_spin);
	spin_lock_init(&hmp->rate_spin);
	init_waitqueue_head(&hmp->direct_wq);
	INIT_KFIFO(hmp->direct_fifo);
	INIT_KFIFO(hmp->sync_fifo);
	spin_lock_init(&hmp->direct_fifo_spin);
	init_waitqueue_head(&hmp->direct_out[0].wq);
	hmp->direct_out[0].hmp = hmp->direct_out[1].hmp = hmp;
	hmp->direct_out[2].hmp = hmp;
	init_waitqueue_head(&hmp->direct_out[2].wq);
	init_waitqueue_head(&hmp->direct_out[1].wq);
	init_waitqueue_head(&hmp->direct_room);
	hmp->fsync_last = jiffies - HAMMER2_SYNC_INTERVAL;
	mutex_init(&hmp->direct_lk);
	init_llist_head(&hmp->direct_done);
	INIT_WORK(&hmp->direct_work, hammer2_direct_work_fn);
}

/* Linux: one write more in the generation of now. */
struct hammer2_sent *
hammer2_sent_join(hammer2_dev_t *hmp)
{
	struct hammer2_sent *sent;

	spin_lock(&hmp->direct_spin);
	sent = &hmp->direct_out[hmp->direct_gen];
	atomic_inc(&sent->count);
	spin_unlock(&hmp->direct_spin);
	return (sent);
}

/*
 * Linux: n blocks of them are done.  The device may go once its generation is
 * empty; the grace period ahead of its free covers the wake.
 */
void
hammer2_sent_done(struct hammer2_sent *sent, int n)
{
	hammer2_dev_t *hmp = sent->hmp;

	rcu_read_lock();
	if (atomic_sub_and_test(n, &sent->count))
		wake_up_all(&sent->wq);
	/* the count's barrier pairs with the one of a sleeper's state */
	if (waitqueue_active(&hmp->direct_room) &&
	    hammer2_direct_under(hmp) <= READ_ONCE(hmp->direct_low))
		wake_up_all(&hmp->direct_room);
	rcu_read_unlock();
}

/*
 * Linux: wait for the writes begun so far, and for none begun later, since a
 * busy volume always has one out.  A write joins the generation of its time
 * under its chain's lock; a flush that names the chain has had that lock
 * since.  Closing a generation leaves the other empty: the wait before this
 * one emptied it.
 */
void
hammer2_direct_wait(hammer2_dev_t *hmp)
{
	int gen;

	if (hmp->rconn)
		return;
	mutex_lock(&hmp->direct_lk);
	spin_lock(&hmp->direct_spin);
	gen = hmp->direct_gen;
	hmp->direct_gen = gen ^ 1;
	spin_unlock(&hmp->direct_spin);
	wait_event(hmp->direct_out[gen].wq,
	    atomic_read(&hmp->direct_out[gen].count) == 0);
	mutex_unlock(&hmp->direct_lk);
}

/* Linux: the last unmount, past its last write. */
void
hammer2_direct_drain(hammer2_dev_t *hmp)
{
	hammer2_direct_wait(hmp);
	wait_event(hmp->direct_out[2].wq,
	    atomic_read(&hmp->direct_out[2].count) == 0);
	flush_work(&hmp->direct_work);
}

static void
hammer2_direct_free(hammer2_dev_t *hmp, struct hammer2_wr *wr)
{
	if (wr->copy) {
		folio_put(wr->copy);
		atomic_dec(&hmp->direct_copies);
	}
	bio_uninit(&wr->bio);
	kfree(wr);
}

static void
hammer2_direct_work_fn(struct work_struct *work)
{
	hammer2_dev_t *hmp = container_of(work, hammer2_dev_t, direct_work);
	struct hammer2_wr *wr, *next;

	llist_for_each_entry_safe(wr, next, llist_del_all(&hmp->direct_done),
	    node) {
		hammer2_io_direct_done(wr->dio);
		hammer2_direct_free(hmp, wr);
	}
}

/*
 * Linux: the block is let go here, in place of a worker woken for each write
 * of a small save, but for one the device mapping has a page of.  wr is the
 * worker's once it is on the list, and hmp may go once the generation is
 * empty (hammer2_sent_done()).
 */
static void
hammer2_direct_end_io(struct bio *bio)
{
	struct hammer2_wr *wr = container_of(bio, struct hammer2_wr, bio);
	struct folio_iter fi;
	struct folio *folio;
	hammer2_dev_t *hmp = wr->dio->hmp;
	struct hammer2_sent *sent = wr->sent;

	bio_first_folio(&fi, bio, 0);
	folio = fi.folio;
	if (bio->bi_status) {
		/* the volume flush reads the device's, fsync(2) the file's */
		mapping_set_error(wr->dio->bdev_file->f_mapping, -EIO);
		if (wr->copy == NULL)
			hammer2_page_lost(folio->mapping, -EIO);
	}
	if (wr->copy == NULL)
		hammer2_folio_write_done(folio, fi.offset);
	if (hammer2_io_direct_end(wr->dio))
		hammer2_direct_free(hmp, wr);
	else if (llist_add(&wr->node, &hmp->direct_done))
		queue_work(hammer2_ra_wq, &hmp->direct_work);
	hammer2_sent_done(sent, 1);
}

/*
 * Linux: has the file lately been changed inside its blocks, by a write of
 * less than a block or through a mapping?  Such a writer comes back to a
 * block it has just changed, and a folio written straight to the device is
 * closed to it until the device answers, where the copy into the device's
 * buffer opens it again at once: random 4 KiB overwrites took three times
 * as long.  Appending does not count, nor does a writeback somebody waits
 * for: the one who changed the block is likely the one who waits.
 *
 * Such a block goes from a copy of its own (hammer2_direct_copy()): in the
 * device's page cache it would be a second one of what the file's holds.
 */
static bool
hammer2_inode_pieces(const hammer2_inode_t *ip)
{
	unsigned long when = READ_ONCE(ip->pieces);

	return (when && time_before(jiffies, when + 30 * HZ));
}

/* Linux: a block that may go from its folio: its sum or 0, and its write. */
struct hammer2_direct {
	uint64_t		sum;
	struct hammer2_wr	*wr;
	u32			parts;	/* changed since the media's, or 0 */
	u32			mark;	/* hammer2_dedup_mark(), or 0 */
	bool			whole;	/* it may go so whole */
	struct hammer2_wcursor	*cur;	/* the writeback's, or NULL */
};

/*
 * Linux: the sums of n blocks, at most HAMMER2_XXH_LANES, side by side, for
 * the writes that will send them as they are.  A sum left 0 is taken by its
 * own write: all of them where the blocks compress or where they are few.
 * The blocks are under writeback, which holds every writer off their bytes
 * until each has been sent or copied.
 */
void
hammer2_write_sums(hammer2_inode_t *ip, const void **run, unsigned int n,
    uint64_t *sum)
{
	int comp_algo = HAMMER2_DEC_ALGO(READ_ONCE(ip->meta.comp_algo));

	memset(sum, 0, HAMMER2_XXH_LANES * sizeof(*sum));
	if (hammer2_ra_lanes == 1 || n < HAMMER2_XXH_LANES_MIN ||
	    ip->cluster.nchains != 1 ||
	    HAMMER2_DEC_ALGO(READ_ONCE(ip->meta.check_algo)) !=
	    HAMMER2_CHECK_XXHASH64)
		return;
	if (comp_algo != HAMMER2_COMP_NONE &&
	    comp_algo != HAMMER2_COMP_AUTOZERO &&
	    (ip->comp_heuristic < 8 || hammer2_always_compress))
		return;
	for (; n < HAMMER2_XXH_LANES; n++)
		run[n] = run[0];
	hammer2_xxh64_lanes(run, HAMMER2_PBUFSIZE, XXH_HAMMER2_SEED, sum);
}

/*
 * Linux: from the first changed part to the last.  One request, never more
 * bytes than the block: a request for each run would cost more than it saves.
 */
static size_t
hammer2_part_span(u32 parts, size_t *lenp)
{
	*lenp = (size_t)(fls(parts) - __ffs(parts)) << HAMMER2_PARTRADIX;
	return ((size_t)__ffs(parts) << HAMMER2_PARTRADIX);
}

/* Linux: the same where the device buffer holds the block. */
static bool
hammer2_write_parts(hammer2_chain_t *chain, const char *data, u32 parts)
{
	hammer2_off_t pbase = chain->bref.data_off & ~HAMMER2_OFF_MASK_RADIX;
	hammer2_io_t *dio;
	size_t off, len;

	if (hammer2_io_bread(chain->hmp, chain->bref.type, chain->bref.data_off,
	    chain->bytes, &dio)) {
		hammer2_io_brelse(&dio);
		return (false);
	}
	off = hammer2_part_span(parts, &len);
	memcpy(hammer2_io_data(dio, pbase + off), data + off, len);
	hammer2_io_setdirty(dio, pbase + off, len, true);
	hammer2_io_bawrite(&dio);
	return (true);
}

/*
 * Linux: memory for the copy of a block, or NULL where the device's buffer
 * has to do.  No limit on dirty memory counts a copy, so few may be out.
 */
#define HAMMER2_COPIES_MAX	256

static struct folio *
hammer2_direct_copy(hammer2_dev_t *hmp)
{
	struct folio *copy = NULL;

	if (atomic_inc_return(&hmp->direct_copies) <= HAMMER2_COPIES_MAX)
		copy = folio_alloc(GFP_NOFS | __GFP_NORETRY | __GFP_NOWARN |
		    __GFP_NOMEMALLOC, HAMMER2_PBUFRADIX - PAGE_SHIFT);
	if (copy == NULL)
		atomic_dec(&hmp->direct_copies);
	return (copy);
}

static void hammer2_copy_setcheck(hammer2_chain_t *, char *, const char *,
    const struct hammer2_direct *);

/*
 * Linux: prepare the write of chain's block from data, a folio that holds
 * all of it, and name the block in the chain.  False leaves the chain as it
 * was, for the write through the device buffer.
 *
 * Of a block without a check code that stays where it is, what changed goes.
 */
static bool
hammer2_write_direct(hammer2_chain_t *chain, char *data, int check_algo,
    struct hammer2_direct *wrp)
{
	hammer2_dev_t *hmp = chain->hmp;
	hammer2_off_t pbase = chain->bref.data_off & ~HAMMER2_OFF_MASK_RADIX;
	struct hammer2_wr *wr;
	hammer2_io_t *dio;
	size_t off, len;
	u32 parts;

	if (wrp == NULL || chain->bytes != HAMMER2_PBUFSIZE || chain->data ||
	    (HAMMER2_DEC_ALGO(check_algo) != HAMMER2_CHECK_XXHASH64 &&
	    HAMMER2_DEC_ALGO(check_algo) != HAMMER2_CHECK_NONE))
		return (false);
	wr = kzalloc_obj(*wr, GFP_NOFS);
	if (wr == NULL)
		return (false);
	if (!wrp->whole && wrp->parts == 0) {
		wr->copy = hammer2_direct_copy(hmp);
		if (wr->copy == NULL) {
			kfree(wr);
			return (false);
		}
	}
	dio = hammer2_io_direct(hmp, chain->bref.type, chain->bref.data_off);
	if (dio == NULL) {
		if (wr->copy) {
			folio_put(wr->copy);
			atomic_dec(&hmp->direct_copies);
		}
		kfree(wr);
		return (wrp->parts &&
		    hammer2_write_parts(chain, data, wrp->parts));
	}
	parts = wrp->parts;
	if (parts == 0 || bdev_logical_block_size(file_bdev(dio->bdev_file)) >
	    BIT(HAMMER2_PARTRADIX))
		parts = GENMASK(HAMMER2_DIO_PARTS - 1, 0);

	chain->bref.methods = HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
	    HAMMER2_ENC_CHECK(check_algo);
	if (wr->copy) {
		hammer2_copy_setcheck(chain, folio_address(wr->copy), data,
		    wrp);
	} else if (wrp->sum) {
#if defined(HAMMER2_LOCKDEBUG)
		WARN_ONCE(wrp->sum != XXH64(data, HAMMER2_PBUFSIZE,
		    XXH_HAMMER2_SEED), "hammer2: a block's sum is not its own\n");
#endif
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_NOTTESTED);
		chain->bref.check.xxhash64.value = wrp->sum;
		hammer2_page_sums(chain, data);
	} else {
		hammer2_chain_setcheck(chain, data);
	}
	atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
	hammer2_dedup_record(chain, dio, data, wrp->mark);
	if (wr->copy)
		data = folio_address(wr->copy);

	wr->dio = dio;
	bio_init(&wr->bio, file_bdev(dio->bdev_file), &wr->bvec, 1,
	    REQ_OP_WRITE);
	wr->bio.bi_end_io = hammer2_direct_end_io;
	off = hammer2_part_span(parts, &len);
	wr->bio.bi_iter.bi_sector = (pbase + off - dio->dbase) >> SECTOR_SHIFT;
	bio_add_folio_nofail(&wr->bio, virt_to_folio(data), len,
	    offset_in_folio(virt_to_folio(data), data + off));
	wr->sent = hammer2_sent_join(hmp);
	wrp->wr = wr;
	return (true);
}

#if defined(HAMMER2_LOCKDEBUG)
static void
hammer2_direct_hold_fn(struct work_struct *work)
{
	struct hammer2_wr *wr = container_of(to_delayed_work(work),
	    struct hammer2_wr, hold);

	submit_bio(&wr->bio);
}
#endif

/* Linux: the folio's writeback ends here, or with the write of it in wr. */
static void
hammer2_write_end(struct folio *folio, loff_t pos, struct hammer2_wr *wr)
{
	if (wr == NULL || wr->copy)
		hammer2_folio_write_done(folio, pos - folio_pos(folio));
	if (wr == NULL)
		return;
#if defined(HAMMER2_LOCKDEBUG)
	if (READ_ONCE(hammer2_direct_hold_ms)) {
		hprintf("direct write of %s%016llx held %u ms\n",
		    wr->copy ? "a copy at " : "", (long long)wr->dio->pbase,
		    READ_ONCE(hammer2_direct_hold_ms));
		INIT_DELAYED_WORK(&wr->hold, hammer2_direct_hold_fn);
		queue_delayed_work(hammer2_ra_wq, &wr->hold,
		    msecs_to_jiffies(READ_ONCE(hammer2_direct_hold_ms)));
		return;
	}
#endif
	submit_bio(&wr->bio);
}

/*
 * Linux: a block read from the device into the file's own folios.
 *
 * The ordinary read brings a block into the device mapping, checks it
 * there and copies it out, so the page cache holds it twice and every byte
 * is moved twice.  A whole block stored as it is needs neither: the bio
 * names the file's folios, and the check runs over them.  Nothing here
 * decides that a block is bad.  A failed bio or a check that does not
 * match goes to hammer2_read_block(), which reads the block again through
 * its chain and reports it as it always has.
 *
 * No chain lock is held while the bio is out.  The folios are locked, and
 * whatever would give the file's block other bytes, or free it, takes them
 * first: a write, a truncate and a hole punch, and the eviction of the
 * inode.  Only a PFS of one local element is read this way, so no pass
 * replaces the chain from another host's side.
 */
static const void *
hammer2_ra_block(const struct hammer2_ra_work *w)
{
	return (folio_address(w->folio) + (w->lbase - folio_pos(w->folio)));
}

static int
hammer2_ra_direct_good(struct hammer2_ra_work *w)
{
	struct xxh64_state st;
	unsigned int i;

	if (w->status)
		return (0);
	if (w->one)
		return (hammer2_page_sum(w->check, (w->lbase &
		    HAMMER2_PBUFMASK) >> PAGE_SHIFT,
		    folio_address(w->folio)) == w->sum);
	if (folio_size(w->folio) >= HAMMER2_PBUFSIZE)
		return (XXH64(hammer2_ra_block(w), HAMMER2_PBUFSIZE,
		    XXH_HAMMER2_SEED) == w->check);
	xxh64_reset(&st, XXH_HAMMER2_SEED);
	xxh64_update(&st, folio_address(w->folio), folio_size(w->folio));
	for (i = 0; i < folio_batch_count(&w->siblings); i++)
		xxh64_update(&st, folio_address(w->siblings.folios[i]),
		    folio_size(w->siblings.folios[i]));
	return (xxh64_digest(&st) == w->check);
}

/* Linux: the block's folios end their read here and w is gone. */
static void
hammer2_ra_finish(struct hammer2_ra_work *w)
{
	unsigned int i;

	if (w->hole) {
		hammer2_folio_zero(w->folio, w->lbase - folio_pos(w->folio),
		    min_t(size_t, folio_size(w->folio), HAMMER2_PBUFSIZE));
		for (i = 0; i < folio_batch_count(&w->siblings); i++)
			hammer2_folio_zero(w->siblings.folios[i], 0,
			    folio_size(w->siblings.folios[i]));
	}
	if (w->hole ||
	    (w->bdev && (w->good || hammer2_ra_direct_good(w)))) {
		hammer2_read_done(w->folio, w->lbase, 0);
		for (i = 0; i < folio_batch_count(&w->siblings); i++)
			hammer2_read_done(w->siblings.folios[i],
			    folio_pos(w->siblings.folios[i]), 0);
	} else {
		hammer2_read_block(w->folio, w->lbase, &w->siblings, w->chain);
	}
	if (w->bdev && w->on == w)
		bio_uninit(&w->bio);
	kfree(w);
}

/*
 * Linux: check n blocks side by side.  A lane left over reads the first
 * block again, which HAMMER2_XXH_LANES_MIN blocks pay for.  A block not
 * found good here is looked at alone by its finish.
 */
static void
hammer2_ra_direct_check(struct hammer2_ra_work **peer, unsigned int n)
{
	struct hammer2_ra_work *lane[HAMMER2_XXH_LANES];
	const void *run[HAMMER2_XXH_LANES];
	uint64_t check[HAMMER2_XXH_LANES];
	unsigned int i, nlane = 0;

	for (i = 0; i < n; i++)
		if (peer[i]->status == 0 &&
		    folio_size(peer[i]->folio) >= HAMMER2_PBUFSIZE)
			lane[nlane++] = peer[i];
	if (nlane < HAMMER2_XXH_LANES_MIN)
		return;
	for (i = 0; i < HAMMER2_XXH_LANES; i++)
		run[i] = hammer2_ra_block(lane[i < nlane ? i : 0]);
	hammer2_xxh64_lanes(run, HAMMER2_PBUFSIZE, XXH_HAMMER2_SEED, check);
	for (i = 0; i < nlane; i++) {
#if defined(HAMMER2_LOCKDEBUG)
		/* a wrong sum here would only make the read slow */
		WARN_ONCE(check[i] != XXH64(run[i], HAMMER2_PBUFSIZE,
		    XXH_HAMMER2_SEED), "hammer2: lane %u sums wrongly\n", i);
#endif
		lane[i]->good = check[i] == lane[i]->check;
	}
}

static void
hammer2_ra_work_fn(struct work_struct *work)
{
	struct hammer2_ra_work *w =
	    container_of(work, struct hammer2_ra_work, work);
	struct hammer2_ra_work *peer[2 * HAMMER2_XXH_LANES];
	unsigned int i, n = w->npeer;

	if (n == 0) {
		hammer2_ra_finish(w);
		return;
	}
	memcpy(peer, w->peer, sizeof(peer));	/* w goes with the first */
	/* Taken first: the bio of a block goes with the block it lies in. */
	for (i = 0; i < n; i++)
		peer[i]->status = peer[i]->on->bio.bi_status;
	for (i = 0; i < n; i++) {
		if (i % HAMMER2_XXH_LANES == 0)
			hammer2_ra_direct_check(peer + i,
			    min(n - i, HAMMER2_XXH_LANES));
		hammer2_ra_finish(peer[i]);
	}
}

static void
hammer2_ra_end_io(struct bio *bio)
{
	struct hammer2_ra_work *w =
	    container_of(bio, struct hammer2_ra_work, bio)->lead;

	if (atomic_dec_and_test(&w->out))
		queue_work(hammer2_ra_wq, &w->work);
}

/*
 * Linux: note where the block bref names lies, if that block can be read
 * straight into w's folios: whole, stored as it is, under the default check
 * code, flushed, and nowhere in this host's memory.  A block still in the
 * device mapping may be newer there than on the media, and one held in a
 * dio's own buffer is in no mapping at all.
 */
static void
hammer2_ra_direct(struct hammer2_ra_work *w, hammer2_dev_t *hmp,
    const hammer2_blockref_t *bref)
{
	hammer2_volume_t *vol;
	hammer2_off_t pbase = bref->data_off & ~HAMMER2_OFF_MASK_RADIX;
	loff_t skip = w->one ? w->lbase & HAMMER2_PBUFMASK : 0;
	struct address_space *mapping;
	struct folio *folio;
	unsigned int i;
	pgoff_t next;

	if (bref->type != HAMMER2_BREF_TYPE_DATA ||
	    bref->keybits != HAMMER2_PBUFRADIX ||
	    bref->key != (hammer2_key_t)(w->lbase & ~skip) || pbase == 0 ||
	    (w->one && !hammer2_page_sums_there(bref)) ||
	    (bref->data_off & HAMMER2_OFF_MASK_RADIX) != HAMMER2_PBUFRADIX ||
	    HAMMER2_DEC_COMP(bref->methods) != HAMMER2_COMP_NONE ||
	    HAMMER2_DEC_CHECK(bref->methods) != HAMMER2_CHECK_XXHASH64 ||
	    hmp->rconn || READ_ONCE(hmp->iobuf_count) || hammer2_io_buf_only)
		return;

	next = folio_next_index(w->folio);
	for (i = 0; i < folio_batch_count(&w->siblings); i++) {
		if (w->siblings.folios[i]->index != next)
			return;
		next = folio_next_index(w->siblings.folios[i]);
	}
	if (!w->one && next - w->folio->index < HAMMER2_PBUFSIZE >> PAGE_SHIFT)
		return;

	vol = hammer2_get_volume(hmp, pbase);
	if (vol == NULL || (w->one && bdev_logical_block_size(file_bdev(
	    vol->dev->bdev_file)) > PAGE_SIZE))
		return;
	mapping = vol->dev->bdev_file->f_mapping;
	folio = filemap_get_folio(mapping, (pbase - vol->offset) >> PAGE_SHIFT);
	if (!IS_ERR(folio)) {
		folio_put(folio);
		return;
	}

	w->check = bref->check.xxhash64.value;
	w->bdev = file_bdev(vol->dev->bdev_file);
	w->sector = (pbase - vol->offset + skip) >> SECTOR_SHIFT;
	if (w->one)
		w->sum = hammer2_page_sum_get(bref, skip >> PAGE_SHIFT);
	hammer2_inc_iostat(&hmp->iostat_read, bref->type,
	    w->one ? PAGE_SIZE : HAMMER2_PBUFSIZE);
}

/* Is w's block the next on the media after on's bio, with room for it there? */
static bool
hammer2_ra_follows(struct hammer2_ra_work *w, struct hammer2_ra_work *on)
{
	return (w->bdev == on->bdev && w->sector == bio_end_sector(&on->bio) &&
	    on->bio.bi_vcnt + 1 + folio_batch_count(&w->siblings) <=
	    ARRAY_SIZE(on->bvecs));
}

/* Put w's folios on the bio of on, which is made here when it is w's own. */
static void
hammer2_ra_fill(struct hammer2_ra_work *w, struct hammer2_ra_work *on)
{
	unsigned int i;

	w->on = on;
	if (on == w) {
		bio_init(&w->bio, w->bdev, w->bvecs, ARRAY_SIZE(w->bvecs),
		    REQ_OP_READ | REQ_RAHEAD);
		w->bio.bi_iter.bi_sector = w->sector;
	}
	bio_add_folio_nofail(&on->bio, w->folio, min_t(size_t,
	    folio_size(w->folio), HAMMER2_PBUFSIZE),
	    w->lbase - folio_pos(w->folio));
	for (i = 0; i < folio_batch_count(&w->siblings); i++)
		bio_add_folio_nofail(&on->bio, w->siblings.folios[i],
		    folio_size(w->siblings.folios[i]), 0);
}

/* Read the one block of w in this thread. */
static void
hammer2_ra_read(struct hammer2_ra_work *w)
{
	if (w->bdev) {
		hammer2_ra_fill(w, w);
		hammer2_bio_wait(&w->bio);
		w->status = w->bio.bi_status;
	}
	hammer2_ra_finish(w);
}

/* The same through the block's chain, locked: not what only memory holds. */
static void
hammer2_ra_direct_chain(struct hammer2_ra_work *w, hammer2_chain_t *chain)
{
	if (chain->error == 0 && chain->data == NULL &&
	    (chain->flags & (HAMMER2_CHAIN_MODIFIED |
	    HAMMER2_CHAIN_INITIAL)) == 0)
		hammer2_ra_direct(w, chain->hmp, &chain->bref);
}

/*
 * Linux: look the window's blocks up in one walk of the file's chains and
 * note those that can be read directly.  The inode lock is let
 * go before any block is read: hammer2_read_block() takes it again, and a
 * second shared hold would wait behind a writer queued on the first.
 */
static void
hammer2_ra_lookup(hammer2_inode_t *ip, struct list_head *blocks)
{
	struct hammer2_ra_work *w;
	hammer2_chain_t *parent, *chain;
	const hammer2_blockref_t *bref = NULL;
	hammer2_key_t key_dummy, lbase;
	loff_t whole;
	int error, n = 0;		/* slots to read from bref on */

	/*
	 * A file's last block is the power of two that holds its bytes, so one
	 * that starts at whole or past it is no whole buffer.  A small file
	 * has no other, and its one chain would be looked up here for nothing
	 * and again by the read.
	 */
	whole = i_size_read(ip->vp) - HAMMER2_PBUFSIZE / 2;
	w = list_first_entry(blocks, struct hammer2_ra_work, entry);
	if (w->lbase >= whole)
		return;

	/*
	 * A block folio's chain was found before the folio was in the cache.
	 * What a write did to the block since is in the chain, and one that
	 * was deleted is looked up again by the read.
	 */
	chain = w->chain;
	if (chain) {
		hammer2_chain_lock(chain,
		    HAMMER2_RESOLVE_NEVER | HAMMER2_RESOLVE_SHARED);
		if ((chain->flags & HAMMER2_CHAIN_DELETED) == 0)
			hammer2_ra_direct_chain(w, chain);
		hammer2_chain_unlock(chain);
		if (w->bdev) {
			w->chain = NULL;
			hammer2_chain_drop(chain);
		}
		return;
	}

	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	if (ip->cluster.nchains != 1)
		goto done;
	parent = hammer2_inode_chain(ip, 0,
	    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent == NULL)
		goto done;
	list_for_each_entry(w, blocks, entry) {
		if (w->lbase >= whole)
			break;
		lbase = w->lbase & ~(hammer2_key_t)HAMMER2_PBUFMASK;
		/* The block before it left parent at the table of both. */
		if (n > 1 && bref[1].key == lbase) {
			++bref;
			--n;
		} else {
			n = hammer2_chain_peek(parent, lbase, &bref);
		}
		if (n) {
			hammer2_ra_direct(w, parent->hmp, bref);
			if (w->bdev)
				continue;
			n = 0;		/* parent may move */
		}
		chain = hammer2_chain_lookup(&parent, &key_dummy, lbase, lbase,
		    &error, HAMMER2_LOOKUP_NODATA | HAMMER2_LOOKUP_SHARED);
		if (chain) {
			hammer2_ra_direct_chain(w, chain);
			hammer2_chain_unlock(chain);
			if (w->bdev)
				hammer2_chain_drop(chain);
			else
				w->chain = chain;
		}
		if (parent == NULL)
			goto done;
		/* As hammer2_read_block() takes ENOENT, and it has no more. */
		if (chain == NULL && error == 0)
			w->hole = true;
	}
	hammer2_chain_unlock(parent);
	hammer2_chain_drop(parent);
done:
	hammer2_inode_unlock(ip);
}

/* Linux: the read of folio, or of its block at lbase, joins the window. */
static void
hammer2_ra_add(struct list_head *blocks, struct hammer2_ra_work *w,
    struct folio *folio, loff_t lbase)
{
	INIT_WORK(&w->work, hammer2_ra_work_fn);
	w->folio = folio;
	w->lbase = lbase;
	w->bdev = NULL;
	w->chain = NULL;
	w->npeer = 0;
	w->good = false;
	w->hole = false;
	w->one = false;
	list_add_tail(&w->entry, blocks);
}

/*
 * What a search found of a block ahead of its folio's place in the cache: a
 * hole, its chain, unlocked and with a reference, or its entry with neither.
 * Nothing at all for a block that cannot be read, on a cluster of several.
 */
struct hammer2_ra_found {
	hammer2_chain_t		*chain;
	hammer2_blockref_t	bref;		/* type 0: not this */
	hammer2_dev_t		*hmp;
	int			gen;		/* data_gen ahead of the search */
	bool			hole;
	bool			one;		/* the page alone is read */
};

static void
hammer2_ra_find(hammer2_inode_t *ip, loff_t lbase,
    struct hammer2_ra_found *found)
{
	hammer2_chain_t *parent = NULL;
	int error = HAMMER2_ERROR_EIO;

	found->gen = atomic_read_acquire(&ip->pmp->data_gen);
	hammer2_inode_lock(ip, HAMMER2_RESOLVE_SHARED);
	if (ip->cluster.nchains == 1)
		parent = hammer2_inode_chain(ip, 0,
		    HAMMER2_RESOLVE_ALWAYS | HAMMER2_RESOLVE_SHARED);
	if (parent)
		found->chain = hammer2_chain_lookup_data(&parent, lbase,
		    &found->bref, &error);
	if (found->chain)
		hammer2_chain_unlock(found->chain);
	else if (found->bref.type == HAMMER2_BREF_TYPE_EMPTY)
		found->hole = error == 0;
	if (parent) {
		found->hmp = parent->hmp;
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	hammer2_inode_unlock(ip);
}

/*
 * Linux: the block's folio is in the cache and is the one read on the list.
 * Whoever gives the block another place from here on comes to that folio
 * first, and data_gen says whether somebody has since the search began: then
 * a hole or an entry is nothing, and the block is looked for again.
 */
static void
hammer2_ra_place(hammer2_inode_t *ip, struct list_head *blocks,
    const struct hammer2_ra_found *found)
{
	struct hammer2_ra_work *w;

	w = list_first_entry(blocks, struct hammer2_ra_work, entry);
	w->one = found->one;
	w->chain = found->chain;
	if (w->chain == NULL &&
	    atomic_read(&ip->pmp->data_gen) == found->gen) {
		w->hole = found->hole;
		if (!w->hole)
			hammer2_ra_direct(w, found->hmp, &found->bref);
	}
	if (!w->hole && w->bdev == NULL)
		hammer2_ra_lookup(ip, blocks);
}

/* Linux: has the block other pages cached than those from index up to end? */
static bool
hammer2_block_others(struct address_space *mapping, pgoff_t index, pgoff_t end)
{
	loff_t from = (loff_t)index << PAGE_SHIFT, to = (loff_t)end << PAGE_SHIFT;
	loff_t pos = from & ~(loff_t)HAMMER2_PBUFMASK;

	return ((from > pos && filemap_range_has_page(mapping, pos, from - 1)) ||
	    (to < pos + HAMMER2_PBUFSIZE && filemap_range_has_page(mapping, to,
	    pos + HAMMER2_PBUFSIZE - 1)));
}

/*
 * Linux: one folio for the block that a random read wants a part of.
 *
 * The media is read and checked a block at a time.  With a page or a few of
 * the file to fill, the block went into the device mapping and those pages
 * were copied out, and the next read in it copied again.  Pages nobody has
 * filled yet leave the cache here and the block's folio takes their place,
 * which hammer2_ra_direct() can read into.  Whoever waits for one of them
 * finds it without a mapping and looks again.
 *
 * This allocates it for the pages from index up to end.  NULL where they
 * are to stay: they are the whole block already or not all in one, or it may
 * be the short one at the end of the file.  The caller has seen that the
 * block has no others cached.  found->hole is set where a hole was found.
 * One page of a block that has a sum for each (hammer2_page_sums()) gets a
 * folio of a page, or have, which is its caller's in the cache: the next read
 * in that block takes the rest.  One that is known to be random does not, and
 * comes here with others.
 */
static struct folio *
hammer2_block_folio(struct address_space *mapping, pgoff_t index, pgoff_t end,
    bool others, struct folio *have, struct hammer2_ra_found *found)
{
	struct folio *folio;
	const unsigned int per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	pgoff_t first = index & ~(pgoff_t)(per - 1);
	loff_t pos = (loff_t)first << PAGE_SHIFT;

	found->chain = NULL;
	found->bref.type = HAMMER2_BREF_TYPE_EMPTY;
	found->hole = false;
	found->one = false;
	if (end - index >= per || end > first + per ||
	    mapping_max_folio_order(mapping) <
	    HAMMER2_PBUFRADIX - PAGE_SHIFT ||
	    pos + HAMMER2_PBUFSIZE / 2 >= i_size_read(mapping->host))
		return (NULL);
	hammer2_ra_find(VTOI(mapping->host), pos, found);
	if (found->chain == NULL &&
	    found->bref.type == HAMMER2_BREF_TYPE_EMPTY)
		return (NULL);
	found->one = end - index == 1 && hammer2_page_sums_there(&found->bref);
	if (found->one && !READ_ONCE(VTOI(mapping->host)->pmp->sums_seen))
		WRITE_ONCE(VTOI(mapping->host)->pmp->sums_seen, true);
	if (found->one && have && folio_nr_pages(have) == 1) {
		folio_get(have);
		return (have);
	}
	if (others && !found->one) {
		if (found->chain)
			hammer2_chain_drop(found->chain);
		return (NULL);
	}
	folio = filemap_alloc_folio(readahead_gfp_mask(mapping),
	    found->one ? 0 : HAMMER2_PBUFRADIX - PAGE_SHIFT, NULL);
	if (folio == NULL && found->chain) {
		hammer2_chain_drop(found->chain);
		found->chain = NULL;
	}
	return (folio);
}

/*
 * Linux: the block's folio for a window.  A sequential one keeps its pages,
 * since one carries the mark that starts the window after it.  NULL also
 * where the folio lost its place to another's, and the window is empty.
 */
static struct folio *
hammer2_ra_block_folio(struct readahead_control *rac,
    struct hammer2_ra_found *found)
{
	struct address_space *mapping = rac->mapping;
	pgoff_t index = readahead_index(rac);
	struct folio *folio, *page;

	if ((rac->ra && rac->ra->start == index) || hammer2_block_others(mapping,
	    index, index + readahead_count(rac)))
		return (NULL);
	folio = hammer2_block_folio(mapping, index,
	    index + readahead_count(rac), false, NULL,
	    found);	/* a hole: looks again */
	if (folio == NULL)
		return (NULL);

	while ((page = readahead_folio(rac)) != NULL) {
		folio_get(page);
		generic_error_remove_folio(mapping, page);
		folio_unlock(page);
		folio_put(page);
	}
	index = round_down(index, folio_nr_pages(folio));
	if (filemap_add_folio(mapping, folio, index,
	    readahead_gfp_mask(mapping))) {
		folio_put(folio);
		if (found->chain)
			hammer2_chain_drop(found->chain);
		found->chain = NULL;
		return (NULL);
	}
	folio_put(folio);	/* locked, the cache's reference holds it */
	return (folio);
}

/*
 * Linux: put block, or a page of one, in the cache at first and read it from
 * where it was found, or look for it where found is NULL.  The reference on
 * both ends here.
 */
static int
hammer2_block_read(struct address_space *mapping, struct folio *block,
    pgoff_t first, const struct hammer2_ra_found *found,
    struct hammer2_ra_work *w)
{
	LIST_HEAD(blocks);
	int error;

#if defined(HAMMER2_LOCKDEBUG)
	hammer2_debug_hold(xchg(&hammer2_place_hold_ms, 0), "read's place");
#endif
	error = block->mapping ? 0 : filemap_add_folio(mapping, block, first,
	    readahead_gfp_mask(mapping));
	if (error == 0) {
		folio_batch_init(&w->siblings);
		hammer2_ra_add(&blocks, w, block, folio_pos(block));
		if (found)
			hammer2_ra_place(VTOI(mapping->host), &blocks, found);
		else
			hammer2_ra_lookup(VTOI(mapping->host), &blocks);
		hammer2_ra_read(w);
	} else {
		if (found && found->chain)
			hammer2_chain_drop(found->chain);
		kfree(w);
	}
	folio_put(block);

	return (error);
}

/*
 * Linux: read size pages from start in folios of a block, the end of the file
 * in smaller ones as page_cache_ra_order() has it.  What is cached there is
 * passed over.  mark is the page whose folio starts the window after this one.
 * The mapping's invalidate lock is held.
 */
static void
hammer2_window_read(struct file *file, pgoff_t start, pgoff_t size,
    pgoff_t mark)
{
	struct address_space *mapping = file->f_mapping;
	const unsigned int order = HAMMER2_PBUFRADIX - PAGE_SHIFT;
	loff_t isize = i_size_read(mapping->host);
	pgoff_t limit = (isize - 1) >> PAGE_SHIFT;
	DEFINE_READAHEAD(rac, file, &file->f_ra, mapping, start);
	struct folio *folio;
	unsigned int o;
	int error = 0;

	if (isize == 0)
		return;
	if (limit < start + size)
		mark = ULONG_MAX;	/* it ends the file */
	limit = min(limit, start + size - 1);
	for (; start <= limit && error != -ENOMEM; start += 1UL << o) {
		o = start & ((1UL << order) - 1) ? __ffs(start) : order;
		while (start + (1UL << o) - 1 > limit)
			o--;
		folio = filemap_alloc_folio(readahead_gfp_mask(mapping), o,
		    NULL);
		if (folio == NULL)
			break;
		if (start == mark)
			folio_set_readahead(folio);
		error = filemap_add_folio(mapping, folio, start,
		    readahead_gfp_mask(mapping));
		if (error == 0) {
			rac._nr_pages += 1U << o;
			continue;
		}
		folio_put(folio);
		if (readahead_count(&rac))
			hammer2_readahead(&rac);
		rac._index = start + (1UL << o);
	}
	if (readahead_count(&rac))
		hammer2_readahead(&rac);
}

/*
 * Linux: the window of a read from index up to end, none of it cached.
 *
 * The kernel makes a stream's first window, and every read it takes for a
 * random one, of single pages (page_cache_sync_ra()).  A file of a few
 * hundred kilobytes has no other window.  The media is checked a block at a
 * time, so sixteen pages for each cost the check of a block in pieces and
 * their places in the cache.  Here a block has one folio, and whole blocks
 * are read.
 *
 * A stream reads on past end.  One that asks for less than a block may want
 * the head of the file alone: it gets one block and nothing beside it, and
 * its next miss four times that.  From there on the mark on a folio
 * has the kernel make the windows, each of larger folios than the last.
 */
static void
hammer2_read_window(struct file *file, pgoff_t index, pgoff_t end, bool stream)
{
	struct address_space *mapping = file->f_mapping;
	struct file_ra_state *ra = &file->f_ra;
	const pgoff_t per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	const pgoff_t max = round_down(ra->ra_pages, per);
	pgoff_t start = round_down(index, per), mark = ULONG_MAX, size;

	if (max == 0 || mapping_max_folio_order(mapping) <
	    HAMMER2_PBUFRADIX - PAGE_SHIFT)
		return;
	if (index > start && filemap_range_has_page(mapping,
	    (loff_t)start << PAGE_SHIFT, ((loff_t)index << PAGE_SHIFT) - 1))
		start = index;
	size = min(round_up(end, per) - start, max);
	if (stream) {
		if (start && start == ra->start + ra->size)
			size = max(size, (pgoff_t)ra->size * 4);
		else if (end - index >= per)
			size = roundup_pow_of_two(size) *
			    (size <= max / 32 ? 4 : 2);
		size = min(round_up(start + size, per) - start, max);
		ra->start = start;
		ra->size = size;
		ra->async_size = 0;
		ra->order = HAMMER2_PBUFRADIX - PAGE_SHIFT;
		if (size > per) {
			mark = min(round_up(end, per),
			    round_down(start + size / 2, per));
			ra->async_size = start + size - mark;
		}
	}
	hammer2_window_read(file, start, size, mark);
}

/*
 * Linux: the window of a fault that finds its page not cached.
 *
 * It is the one do_sync_mmap_readahead() would read, made of folios of a
 * block and not of single pages, for the reasons above.  The fault's lock is
 * let go for it as there: true says so, and the fault is to be retried, which
 * it is once.  A file that misses often is left to the kernel, which stops
 * reading around.
 */
bool
hammer2_fault_window(struct vm_fault *vmf)
{
	struct vm_area_struct *vma = vmf->vma;
	struct file *file = vma->vm_file;
	struct address_space *mapping = file->f_mapping;
	struct file_ra_state *ra = &file->f_ra;
	const pgoff_t per = HAMMER2_PBUFSIZE >> PAGE_SHIFT;
	pgoff_t index = vmf->pgoff, start = round_down(index, per), end, size;
	loff_t pos = (loff_t)index << PAGE_SHIFT;
	unsigned short miss = READ_ONCE(ra->mmap_miss);
	struct folio *folio;
	unsigned int nofs;

	/* Pages that keep missing are random ones: past 4 MiB a window is waste. */
	if (miss >= 4 && ra->ra_pages > SZ_4M >> PAGE_SHIFT)
		ra->ra_pages = SZ_4M >> PAGE_SHIFT;
	size = round_down(ra->ra_pages, per);
	if (!fault_flag_allow_retry_first(vmf->flags) ||
	    (vmf->flags & FAULT_FLAG_RETRY_NOWAIT) || size == 0 ||
	    (vma->vm_flags & (VM_RAND_READ | VM_HUGEPAGE)) ||
	    mapping_max_folio_order(mapping) < HAMMER2_PBUFRADIX - PAGE_SHIFT ||
	    pos >= i_size_read(mapping->host) ||
	    filemap_range_has_page(mapping, pos, pos))
		return (false);

	end = start + size;
	if ((vma->vm_flags & (VM_SEQ_READ | VM_EXEC)) == 0) {
		if (miss >= 100)	/* mm/filemap.c, MMAP_LOTSAMISS */
			return (false);
		WRITE_ONCE(ra->mmap_miss, miss + 1);
		start -= min(start, round_down(size / 2, per));
		end = start + size;
	} else if (vma->vm_flags & VM_EXEC) {
		end = min(end, round_up(vma_end_pgoff(vma), per));
	}
	ra->start = start;
	ra->size = end - start;
	ra->async_size = vma->vm_flags & VM_EXEC ? 0 :
	    round_up(size / 4, per);
	ra->order = HAMMER2_PBUFRADIX - PAGE_SHIFT;

	count_vm_event(PGMAJFAULT);	/* a memory group has no exported one */
	get_file(file);
	release_fault_lock(vmf);	/* vma is gone from here on */
	filemap_invalidate_lock_shared(mapping);
	nofs = memalloc_nofs_save();
	hammer2_window_read(file, start, end - start, ra->async_size ?
	    end - ra->async_size : ULONG_MAX);
	memalloc_nofs_restore(nofs);
	filemap_invalidate_unlock_shared(mapping);

	/* Waited for here, where no lock of the address space is held. */
	folio = filemap_get_folio(mapping, index);
	if (!IS_ERR(folio)) {
		folio_wait_locked_killable(folio);
		folio_put(folio);
	}
	fput(file);
	return (true);
}

/*
 * Linux: a read of count bytes at pos met a part of the file that is not
 * cached.  Where it is a random one within a block, the block's folio goes
 * into the cache here: the kernel would put pages there that
 * hammer2_ra_block_folio() takes out again.  A read of one page of a hole, or
 * beside cached ones, gets that page.  Any other gets a window.
 * Whatever does not come to a folio here is left to the kernel's way.
 *
 * The kernel takes a read behind cached pages for a stream where they are more
 * than it asks for.  Here one random read caches sixteen, so it takes the
 * blocks of two, or the file's first.
 */
void
hammer2_read_random(struct file *file, loff_t pos, size_t count)
{
	struct address_space *mapping = file->f_mapping;
	const pgoff_t mask = (HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1;
	pgoff_t index = pos >> PAGE_SHIFT;
	pgoff_t end = DIV_ROUND_UP(pos + count, PAGE_SIZE);
	struct hammer2_ra_work *w;
	struct hammer2_ra_found found;
	struct folio *block = NULL;
	unsigned int nofs;
	bool stream, others, looked;

	others = filemap_range_has_page(mapping,
	    pos & ~(loff_t)HAMMER2_PBUFMASK, pos | HAMMER2_PBUFMASK);
	/* It may have stopped at a folio's mark, which is the kernel's. */
	if ((others && filemap_range_has_page(mapping, pos, pos)) ||
	    pos >= i_size_read(mapping->host))
		return;
	stream = (file->f_mode & FMODE_RANDOM) == 0 && (index == 0 ||
	    end - index > file->f_ra.ra_pages ||
	    index - ((pgoff_t)file->f_ra.prev_pos >> PAGE_SHIFT) <= 1 ||
	    ((index & mask) == 0 && filemap_range_has_page(mapping,
	    pos - PAGE_SIZE, pos - PAGE_SIZE) && (index == mask + 1 ||
	    filemap_range_has_page(mapping, pos - HAMMER2_PBUFSIZE - PAGE_SIZE,
	    pos - HAMMER2_PBUFSIZE - PAGE_SIZE))));

	filemap_invalidate_lock_shared(mapping);
	nofs = memalloc_nofs_save();
	if (stream || end - index > mask || end > (index | mask) + 1) {
		hammer2_read_window(file, index, end, stream);
		goto done;
	}
	looked = !others || ((file->f_mode & FMODE_RANDOM) &&
	    READ_ONCE(VTOI(mapping->host)->pmp->sums_seen));
	if (looked)
		block = hammer2_block_folio(mapping, index, end, others, NULL,
		    &found);
	if (block)
		index = round_down(index, folio_nr_pages(block));
	else if (end - index == 1 && (others || found.hole)) {
		block = filemap_alloc_folio(readahead_gfp_mask(mapping), 0,
		    NULL);
		looked = looked && found.hole;
	}
	if (block && looked && found.hole) {
#if defined(HAMMER2_LOCKDEBUG)
		hammer2_debug_hold(xchg(&hammer2_place_hold_ms, 0),
		    "read's place");
#endif
		if (filemap_add_folio(mapping, block, index,
		    readahead_gfp_mask(mapping)) == 0) {
			if (atomic_read(&VTOI(mapping->host)->pmp->data_gen) ==
			    found.gen) {
				folio_zero_range(block, 0, folio_size(block));
				hammer2_read_done(block, folio_pos(block), 0);
			} else {
				folio_unlock(block);	/* read as a page */
			}
		}
		folio_put(block);
	} else if (block) {
		w = kmalloc_obj(*w, GFP_NOFS);
		if (w) {
			hammer2_block_read(mapping, block, index,
			    looked ? &found : NULL, w);
		} else {
			if (looked && found.chain)
				hammer2_chain_drop(found.chain);
			folio_put(block);
		}
	}
done:
	memalloc_nofs_restore(nofs);
	filemap_invalidate_unlock_shared(mapping);
}

/*
 * Linux: a big folio comes here only after its readahead failed, one bad
 * block being enough for that.  It is dropped and the caller looks again,
 * into a mapping that makes no more of them, so that the blocks around the
 * bad one are read and it alone fails.
 */
int
hammer2_read_folio(struct file *file, struct folio *folio)
{
	struct address_space *mapping = folio->mapping;
	pgoff_t first = folio->index, next = folio_next_index(folio);
	struct hammer2_ra_work *w;
	struct folio *block;
	struct hammer2_ra_found found;	/* a hole is read as a page */
	unsigned int nofs;
	bool others = hammer2_block_others(mapping, first, next);

	/*
	 * A fault under MADV_RANDOM comes here with its one page, and so does
	 * a write of a part of a page.  One holds the mapping's invalidate
	 * lock and the other the inode's, so no truncation passes between the
	 * page and the block's folio.  The caller looks again and finds the
	 * folio.  Where the cache had no memory for it the caller comes back
	 * with a new page: that one is read as a page, and so is every later
	 * one of this file, or the two would go on in turns.
	 */
	nofs = memalloc_nofs_save();
	block = others && (file == NULL ||
	    !READ_ONCE(VTOI(mapping->host)->pmp->sums_seen)) ? NULL :
	    hammer2_block_folio(mapping, first, next, others, folio, &found);
	w = block ? kmalloc_obj(*w, GFP_NOFS) : NULL;
	if (w && block == folio) {
		hammer2_block_read(mapping, block, first, &found, w);
		memalloc_nofs_restore(nofs);
		return (0);
	}
	if (w) {
		first = round_down(first, folio_nr_pages(block));
		generic_error_remove_folio(mapping, folio);
		folio_unlock(folio);
		if (hammer2_block_read(mapping, block, first, &found, w) ==
		    -ENOMEM)
			hammer2_mapping_lower_folios(mapping,
			    HAMMER2_PBUFRADIX - 1);
		memalloc_nofs_restore(nofs);
		return (AOP_TRUNCATED_PAGE);
	}
	if (block) {
		if (found.chain)
			hammer2_chain_drop(found.chain);
		folio_put(block);
	}
	memalloc_nofs_restore(nofs);
	if (hammer2_folio_big(folio)) {
		hammer2_mapping_lower_folios(mapping, HAMMER2_PBUFRADIX);
		folio_unlock(folio);
		invalidate_inode_pages2_range(mapping, first, next - 1);
		return (AOP_TRUNCATED_PAGE);
	}
	return (hammer2_read_block(folio, folio_pos(folio), NULL, NULL));
}

void
hammer2_readahead(struct readahead_control *rac)
{
	struct hammer2_ra_work *w, *tmp, *lead = NULL, *on = NULL;
	struct folio_batch here, *fb;
	struct folio *folio, *next;
	struct hammer2_ra_found found;	/* of the one block there is, if any */
	bool placed;
	struct blk_plug plug;
	LIST_HEAD(blocks);
	pgoff_t last;
	loff_t lbase, end;
	/*
	 * A window of one block or less is read here, as every folio was
	 * before the worker existed: a read's or a fault's caller waits on
	 * it anyway.  An advisory call's does not, so a window made while
	 * hammer2_fadvise() has one counted goes to the worker whatever its
	 * size.  Read first: readahead_folio() takes pages off the count.
	 */
	bool inline_read = readahead_length(rac) <= HAMMER2_PBUFSIZE &&
	    atomic_read(&VTOI(rac->mapping->host)->willneed) == 0;

	/*
	 * The kernel's plug around this call holds a request back until its
	 * submitter sleeps, and then gives it to a worker thread to send.
	 * What is read in this thread is waited for one request at a time,
	 * the blocks that say where the data is among them, so that plug
	 * ends here; a window's own requests get one below.
	 */
	if (current->plug)
		blk_finish_plug(current->plug);

	/*
	 * The window's folios arrive in index order.  Those of one block go
	 * to one read: a block is sixteen pages, so its siblings fit a
	 * batch, and a folio the batch has no room for starts a read of its
	 * own.  The batch is an array only: readahead_folio() has dropped
	 * its reference, so nothing here releases one.
	 */
	next = inline_read ? hammer2_ra_block_folio(rac, &found) : NULL;
	placed = next != NULL;
	if (next == NULL)
		next = readahead_folio(rac);
	while ((folio = next) != NULL) {
		if (hammer2_folio_big(folio)) {
			lbase = folio_pos(folio);
			end = lbase + folio_size(folio);
			atomic_long_set(hammer2_folio_out(folio),
			    folio_size(folio) >> HAMMER2_PBUFRADIX);
			for (; lbase < end; lbase += HAMMER2_PBUFSIZE) {
				w = kmalloc_obj(*w, GFP_NOFS);
				if (w == NULL) {
					hammer2_read_block(folio, lbase, NULL,
					    NULL);
					continue;
				}
				folio_batch_init(&w->siblings);
				hammer2_ra_add(&blocks, w, folio, lbase);
			}
			next = readahead_folio(rac);
			continue;
		}
		w = kmalloc_obj(*w, GFP_NOFS);
		fb = w ? &w->siblings : &here;
		folio_batch_init(fb);
		last = folio->index | ((HAMMER2_PBUFSIZE >> PAGE_SHIFT) - 1);
		while ((next = readahead_folio(rac)) != NULL &&
		    next->index <= last && folio_batch_space(fb))
			folio_batch_add(fb, next);
		if (w == NULL) {
			hammer2_read_block(folio, folio_pos(folio), fb,
			    placed ? found.chain : NULL);
			continue;
		}
		hammer2_ra_add(&blocks, w, folio, folio_pos(folio));
	}
	if (list_empty(&blocks))
		return;
	if (placed)
		hammer2_ra_place(VTOI(rac->mapping->host), &blocks, &found);
	else
		hammer2_ra_lookup(VTOI(rac->mapping->host), &blocks);

	/*
	 * A block that goes with another's bio leaves the list: it is freed
	 * with its group, which waits for the bios still on the list alone.
	 */
	list_for_each_entry_safe(w, tmp, &blocks, entry) {
		if (inline_read || w->bdev == NULL)
			continue;
		if (lead == NULL || lead->npeer == 2 * hammer2_ra_lanes) {
			lead = on = w;
			atomic_set(&lead->out, 1);
		} else if (hammer2_ra_follows(w, on)) {
			list_del(&w->entry);
		} else {
			on = w;
			atomic_inc(&lead->out);
		}
		hammer2_ra_fill(w, on);
		w->lead = lead;
		lead->peer[lead->npeer++] = w;
	}

	/* Past its submission or its queueing w is another CPU's. */
	if (!inline_read)
		blk_start_plug(&plug);
	list_for_each_entry_safe(w, tmp, &blocks, entry) {
		if (inline_read || w->hole) {
			hammer2_ra_read(w);
		} else if (w->bdev) {
			w->bio.bi_end_io = hammer2_ra_end_io;
			submit_bio(&w->bio);
		} else {
			queue_work(hammer2_ra_wq, &w->work);
		}
	}
	if (!inline_read)
		blk_finish_plug(&plug);
}

/*
 * Wait for pending I/O to complete.  Empty in the FreeBSD port too: the
 * DIO layer's writes complete synchronously.
 */
void
hammer2_bioq_sync(hammer2_pfs_t *pmp __maybe_unused)
{
}

/*
 * XXX Linux: FreeBSD orders these definitions so that only the two dedup
 * functions need prototypes; kbuild's -Wmissing-prototypes and the strict
 * ordering here want all of them declared, and this is where they are.
 */
static hammer2_chain_t *hammer2_assign_physical(hammer2_inode_t *,
    hammer2_chain_t **, hammer2_key_t, int, hammer2_tid_t, char **, int *,
    int, struct hammer2_direct *);
static void hammer2_write_file_core(char *, hammer2_inode_t *,
    hammer2_chain_t **, hammer2_key_t, int, int, hammer2_tid_t, int *,
    int, char *, int, struct hammer2_direct *);
static void hammer2_compress_and_write(char *, hammer2_inode_t *,
    hammer2_chain_t **, hammer2_key_t, int, int, hammer2_tid_t, int *, int,
    int, char *, int, struct hammer2_direct *);
static int hammer2_compress_block(hammer2_inode_t *, hammer2_key_t, char *,
    int, int, char **, u32, bool);
static void hammer2_zero_check_and_write(char *, hammer2_inode_t *,
    hammer2_chain_t **, hammer2_key_t, int, int, hammer2_tid_t, int *, int,
    struct hammer2_direct *);
static int test_block_zeros(const char *, size_t);
static void zero_write(char *, hammer2_inode_t *, hammer2_chain_t **,
    hammer2_key_t, hammer2_tid_t, int *);
static void hammer2_write_bp(hammer2_chain_t *, char *, int, int,
    hammer2_tid_t, int *, int, struct hammer2_direct *);
static hammer2_off_t hammer2_dedup_lookup(hammer2_dev_t *, char **, int,
    uint64_t *, u32 *);

/*
 * Linux: start the lookup at the index block the writeback's last block was
 * found in, where it covers this one and still is in the tree below the
 * file's chain, which *parentp is, locked.  The lock on it is the one next in
 * order.  An index block that was folded away is DELETED or has no parent.
 */
static void
hammer2_cursor_seek(struct hammer2_wcursor *cur, hammer2_chain_t **parentp,
    hammer2_key_t lbase)
{
	hammer2_chain_t *root = *parentp, *index = cur->index;

	cur->index = NULL;
	if (index && cur->root == root &&
	    (lbase ^ index->bref.key) >> index->bref.keybits == 0) {
		hammer2_chain_lock(index, HAMMER2_RESOLVE_ALWAYS);
		if (index->parent && index->error == 0 &&
		    (index->flags & HAMMER2_CHAIN_DELETED) == 0) {
			hammer2_chain_unlock(root);
			hammer2_chain_drop(root);
			*parentp = index;	/* with its reference */
			return;
		}
		hammer2_chain_unlock(index);
	}
	cur->root = root;
	if (index)
		hammer2_chain_drop(index);
}

/* Linux: keep the unlocked chain for the next block.  Takes the reference. */
static void
hammer2_cursor_set(struct hammer2_wcursor *cur, hammer2_chain_t *chain)
{
	if (chain->bref.type == HAMMER2_BREF_TYPE_INDIRECT)
		cur->index = chain;
	else
		hammer2_chain_drop(chain);
}

/*
 * Linux: the pieces from key up to end go.  *parentp is their parent, one for
 * all: an index block covers whole blocks.  What can fail is done first.
 */
static int
hammer2_pieces_delete(hammer2_chain_t **parentp, hammer2_key_t key,
    hammer2_key_t end, hammer2_tid_t mtid)
{
	hammer2_chain_t *chain;
	hammer2_key_t key_dummy;
	int error;

	error = hammer2_chain_modify(*parentp, mtid, 0, 0);
	while (error == 0 && key < end) {
		chain = hammer2_chain_lookup(parentp, &key_dummy, key, key,
		    &error, HAMMER2_LOOKUP_NODATA);
		if (chain == NULL) {
			key += (hammer2_key_t)1 << HAMMER2_PARTRADIX;
			continue;
		}
		key = chain->bref.key +
		    ((hammer2_key_t)1 << chain->bref.keybits);
		error = hammer2_chain_delete(*parentp, chain, mtid,
		    HAMMER2_DELETE_PERMANENT);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	return (error);
}

/*
 * Linux: a block that is in pieces is written whole again.  Its chain has its
 * place on the media before the pieces go, so that a full volume refuses the
 * write with every one of them still there.
 */
static hammer2_chain_t *
hammer2_pieces_join(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t lbase, int pblksize, int methods, hammer2_off_t dedup_off,
    hammer2_tid_t mtid, int *errorp)
{
	hammer2_chain_t *chain = NULL, *none = NULL;
	int error;

	error = hammer2_chain_create(&none, &chain, (*parentp)->hmp, ip->pmp,
	    methods, lbase, HAMMER2_PBUFRADIX, HAMMER2_BREF_TYPE_DATA,
	    pblksize, mtid, dedup_off, 0);
	if (chain == NULL) {
		*errorp = error ?: HAMMER2_ERROR_EIO;
		return (NULL);
	}
	hammer2_chain_lockdep_detached(&chain->lock);
	error = hammer2_pieces_delete(parentp, lbase, lbase + HAMMER2_PBUFSIZE,
	    mtid);
	if (error == 0) {
		hammer2_chain_lockdep_nest(&chain->lock, &(*parentp)->lock);
		error = hammer2_chain_create(parentp, &chain, NULL, ip->pmp,
		    methods, lbase, HAMMER2_PBUFRADIX, HAMMER2_BREF_TYPE_DATA,
		    pblksize, mtid, 0, 0);
		if (error)	/* the slots of the pieces are free */
			hpanic("block %016llx of inode %016llx not put in",
			    (long long)lbase, (long long)ip->meta.inum);
	}
	if (error) {
		if (chain->parent == NULL)
			hammer2_chain_delete(NULL, chain, mtid,
			    HAMMER2_DELETE_PERMANENT);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		chain = NULL;
	}
	*errorp = error;
	return (chain);
}

/*
 * Assign physical storage at (cparent, lbase), returning a suitable chain
 * and setting *errorp appropriately.
 *
 * If no error occurs, the returned chain will be in a modified state.
 *
 * If an error occurs, the returned chain may or may not be NULL.  If
 * not-null any chain->error (if not 0) will also be rolled up into *errorp.
 * So the caller only needs to test *errorp.
 *
 * cparent can wind up being anything.
 *
 * If datap is not NULL, *datap points to the real data we intend to write.
 * If we can dedup the storage location we set *datap to NULL to indicate
 * to the caller that a dedup occurred.
 *
 * NOTE: Special case for data embedded in inode.
 */
static hammer2_chain_t *
hammer2_assign_physical(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t lbase, int pblksize, hammer2_tid_t mtid, char **datap,
    int *errorp, int check_algo,
    struct hammer2_direct *wrp)	/* XXX Linux: check_algo, wrp */
{
	hammer2_chain_t *chain;
	hammer2_key_t key_dummy;
	hammer2_off_t dedup_off, old_off;	/* Linux: old_off */
	char *data = *datap;	/* XXX */
	/* Linux: the whole block's sum where it was taken, for the lookup */
	uint64_t crc = wrp && pblksize == HAMMER2_PBUFSIZE ? wrp->sum : 0;
	u32 mark = 0;	/* Linux: the lookup's sample, for the record */
	bool share;	/* Linux */
	bool same = false;	/* Linux: the media's block is the file's */
	int pradix;

	/*
	 * XXX Linux: a file without check codes is written in place, so it may
	 * hold no block that another file holds too.  The setting is the one
	 * the caller names the block by: read again here, a change of it
	 * between the two left a block shared and named as having no check
	 * code, which the next write to it then wrote over in place.
	 */
	HAMMER2_DEBUG_HOLD(hammer2_check_hold_ms, "block check");
	share = HAMMER2_DEC_ALGO(check_algo) != HAMMER2_CHECK_NONE;
	KKASSERT(pblksize >= HAMMER2_ALLOC_MIN);
	pradix = hammer2_getradix(pblksize);

	/*
	 * Locate the chain associated with lbase, return a locked chain.
	 * However, do not instantiate any data reference (which utilizes a
	 * device buffer) because we will be using direct IO via the
	 * logical buffer cache buffer.
	 */
	if (wrp && wrp->cur)
		hammer2_cursor_seek(wrp->cur, parentp, lbase);	/* Linux */
	chain = hammer2_chain_lookup(parentp, &key_dummy, lbase, lbase, errorp,
	    HAMMER2_LOOKUP_NODATA);
	/*
	 * The lookup code should not return a DELETED chain to us, unless
	 * its a short-file embedded in the inode.  Then it is possible for
	 * the lookup to return a deleted inode.
	 */
	if (chain && (chain->flags & HAMMER2_CHAIN_DELETED) &&
	    chain->bref.type != HAMMER2_BREF_TYPE_INODE) {
		hpanic("assign physical deleted %s chain %016llx/%d inum "
		    "%016llx lbase %016llx",
		    hammer2_breftype_to_str(chain->bref.type),
		    (long long)chain->bref.key, chain->bref.keybits,
		    (long long)ip->meta.inum, (long long)lbase);
		*errorp = HAMMER2_ERROR_EIO;	/* XXX Linux: hpanic returns */
		goto failed;
	}

	if (chain == NULL && *errorp)	/* XXX Linux: no hole, a failed read */
		goto failed;
	if (chain && hammer2_chain_piece(chain)) {	/* XXX Linux */
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		dedup_off = share ? hammer2_dedup_lookup((*parentp)->hmp,
		    datap, pblksize, &crc, &mark) : 0;
		chain = hammer2_pieces_join(ip, parentp, lbase, pblksize,
		    HAMMER2_ENC_CHECK(check_algo) |
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE), dedup_off, mtid,
		    errorp);
		if (chain == NULL)
			goto failed;
	} else if (chain == NULL) {
		/*
		 * We found a hole, create a new chain entry.
		 *
		 * NOTE: DATA chains are created without device backing
		 *	 store (nor do we want any).
		 */
		dedup_off = share ? hammer2_dedup_lookup((*parentp)->hmp,
		    datap, pblksize, &crc, &mark) : 0;
		*errorp |= hammer2_chain_create(parentp, &chain, NULL, ip->pmp,
		    HAMMER2_ENC_CHECK(check_algo) |	/* XXX Linux */
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE), lbase,
		    HAMMER2_PBUFRADIX, HAMMER2_BREF_TYPE_DATA, pblksize, mtid,
		    dedup_off, 0);
		if (chain == NULL)
			goto failed;
	} else if (chain->error == 0) {
		switch (chain->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			/*
			 * The data is embedded in the inode, which requires
			 * a bit more finess.
			 */
			*errorp |= hammer2_chain_modify_ip(ip, chain, mtid, 0);
			break;
		case HAMMER2_BREF_TYPE_DATA:
			old_off = chain->bref.data_off;	/* Linux */
			same = !share && chain->bytes == HAMMER2_PBUFSIZE &&
			    (chain->flags & HAMMER2_CHAIN_INITIAL) == 0 &&
			    chain->bref.methods ==
			    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
			    HAMMER2_ENC_CHECK(HAMMER2_CHECK_NONE);
			dedup_off = share ? hammer2_dedup_lookup(chain->hmp,
			    datap, pblksize, &crc, &mark) : 0;
			/*
			 * XXX Linux: a block to share is taken in one modify,
			 * which sets the size too.  Upstream resizes first,
			 * onto a block nobody writes, and the chain kept that
			 * one when the second mark failed.  A modify in place
			 * (emergency mode, a block without a check code) does
			 * not share, and the data then has to be written.
			 */
			if (dedup_off) {
				*errorp |= hammer2_chain_modify(chain, mtid,
				    dedup_off, HAMMER2_MODIFY_OPTDATA);
				if (*errorp || chain->bref.data_off == dedup_off)
					break;
				*datap = data;
				dedup_off = 0;
			}
			if (chain->bytes != (unsigned int)pblksize) {
				*errorp |= hammer2_chain_resize(chain, mtid,
				    dedup_off, pradix, HAMMER2_MODIFY_OPTDATA);
				if (*errorp)
					break;
			}
			/*
			 * DATA buffers must be marked modified whether the
			 * data is in a logical buffer or not.  We also have
			 * to make this call to fixup the chain data pointers
			 * after resizing in case this is an encrypted or
			 * compressed buffer.
			 */
			*errorp |= hammer2_chain_modify(chain, mtid, dedup_off,
			    HAMMER2_MODIFY_OPTDATA);
			/*
			 * Linux: a block that already had media and was
			 * given new media is a rewrite, and on a full
			 * volume each one is space the write entry's count
			 * of dirty pages never saw.
			 */
			if ((old_off & ~HAMMER2_OFF_MASK_RADIX) != 0 &&
			    (old_off & ~HAMMER2_OFF_MASK_RADIX) !=
			    (chain->bref.data_off & ~HAMMER2_OFF_MASK_RADIX)) {
				__atomic_fetch_add(&hammer2_data_rewrites, 1,
				    __ATOMIC_RELAXED);
				pr_debug("hammer2: block %llx rewritten, %d bytes\n",
				    (unsigned long long)lbase, pblksize);
			}
			same = same && chain->bref.data_off == old_off;
			break;
		default:
			hpanic("bad blockref type %d", chain->bref.type);
			*errorp |= HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			break;
		}
	} else {
		*errorp = chain->error;
	}
	if (wrp && !same)	/* Linux: the whole block, wherever it is */
		wrp->parts = 0;
	if (wrp)
		wrp->mark = mark;
	atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
	/*
	 * XXX Linux: the block has its place, so the file's chain is let go
	 * here and not after the copy and the check code, which need the
	 * block's own chain alone.
	 */
	if (*errorp == 0 && chain->bref.type == HAMMER2_BREF_TYPE_DATA) {
		if (*datap == NULL)	/* hammer2_shared_setcheck() */
			chain->bref.check.xxhash64.value = crc;
		hammer2_chain_unlock(*parentp);
		if (wrp && wrp->cur)
			hammer2_cursor_set(wrp->cur, *parentp);	/* Linux */
		else
			hammer2_chain_drop(*parentp);
		*parentp = NULL;
	}
failed:
	return (chain);
}

/*
 * XXX Linux: the check code of a block that shares another's place.  The
 * lookup hashed the same bytes with the same seed to find it, and
 * hammer2_assign_physical() left the result in the blockref.
 */
static void
hammer2_shared_setcheck(hammer2_chain_t *chain, char *data)
{
	if (HAMMER2_DEC_CHECK(chain->bref.methods) == HAMMER2_CHECK_XXHASH64) {
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_NOTTESTED);
		hammer2_page_sums(chain, data);
	} else {
		hammer2_chain_setcheck(chain, data);
	}
}

#if defined(HAMMER2_LOCKDEBUG)
/* What a cut names again is, by the file's page, what the block holds. */
static void
hammer2_piece_look(hammer2_chain_t *chain, const char *data, u32 parts)
{
	const size_t part = 1 << HAMMER2_PARTRADIX;
	hammer2_io_t *dio = NULL;
	const char *media;
	size_t at;

	if (hammer2_io_bread(chain->hmp, chain->bref.type, chain->bref.data_off,
	    chain->bytes, &dio) == 0) {
		media = hammer2_io_data(dio, chain->bref.data_off);
		for (at = 0; at < chain->bytes; at += part, parts >>= 1)
			WARN_ONCE((parts & 1) == 0 &&
			    memcmp(media + at, data + at, part),
			    "hammer2: block %016llx changed outside its noted parts\n",
			    (long long)(chain->bref.key + at));
	}
	hammer2_io_brelse(&dio);
}
#endif

/* Linux: one piece of a block: written where dedup_off is 0, else named. */
static int
hammer2_piece_make(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t key, int keybits, hammer2_off_t dedup_off, char *data,
    hammer2_tid_t mtid, int check_algo)
{
	hammer2_chain_t *chain;
	hammer2_key_t key_dummy;
	int error;

	chain = hammer2_chain_lookup(parentp, &key_dummy, key, key, &error,
	    HAMMER2_LOOKUP_NODATA);
	if (chain)			/* the block was taken out */
		error = HAMMER2_ERROR_EEXIST;
	else if (error == 0)
		error = hammer2_chain_create(parentp, &chain, NULL, ip->pmp,
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) |
		    HAMMER2_ENC_CHECK(check_algo), key, keybits,
		    HAMMER2_BREF_TYPE_DATA, (size_t)1 << keybits, mtid,
		    dedup_off, 0);
	if (error == 0 && dedup_off)
		hammer2_chain_setcheck(chain, data);
	else if (error == 0)
		hammer2_write_bp(chain, data, IO_ASYNC, 1 << keybits, mtid,
		    &error, check_algo, NULL);
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
	return (error);
}

/*
 * Linux: the changed 4 KiB of chain's block, a bit each in parts, leave it;
 * data has its bytes as the file has them.  Each goes to a place of its own,
 * and the rest is named where it lies, in the largest pieces that hold no
 * changed byte.  All of them at once: a piece named with a changed part in it
 * would have a check code that its bytes on the disk do not, should the cut of
 * that part then fail.  chain stays the caller's.  Where this fails, what it
 * made goes and chain is put back, for which the index block has the room.
 */
static int
hammer2_piece_cut(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_chain_t *chain, u32 parts, char *data, hammer2_tid_t mtid,
    int check_algo)
{
	const hammer2_off_t off = chain->bref.data_off &
	    ~HAMMER2_OFF_MASK_RADIX;
	const hammer2_key_t from = chain->bref.key;
	const int keybits = chain->bref.keybits;
	const unsigned int bytes = chain->bytes;
	unsigned int at, part, n;
	int error, undo, kb;

#if defined(HAMMER2_LOCKDEBUG)
	hammer2_piece_look(chain, data, parts);
#endif
	error = hammer2_chain_delete(*parentp, chain, mtid, 0);
	if (error)
		return (error);
	hammer2_chain_lockdep_detached(&chain->lock);

	for (at = 0; error == 0 && at < bytes; at += 1U << kb) {
		part = at >> HAMMER2_PARTRADIX;
		kb = at ? __ffs(at) : keybits - 1;
		for (;; kb--) {
			n = 1U << (kb - HAMMER2_PARTRADIX);
			if (n == 1 || (parts & GENMASK(part + n - 1, part)) == 0)
				break;
		}
		error = hammer2_piece_make(ip, parentp, from + at, kb,
		    (parts & BIT(part)) ? 0 : (off + at) | kb, data + at,
		    mtid, check_algo);
	}
#if defined(HAMMER2_LOCKDEBUG)
	if (error == 0 && READ_ONCE(hammer2_piece_fail) &&
	    xchg(&hammer2_piece_fail, 0))
		error = HAMMER2_ERROR_ENOSPC;
#endif
	if (error == 0)
		return (hammer2_chain_delete(*parentp, chain, mtid,
		    HAMMER2_DELETE_PERMANENT));

	undo = hammer2_pieces_delete(parentp, from,
	    from + ((hammer2_key_t)1 << keybits), mtid);
	if (undo == 0) {
		hammer2_chain_lockdep_nest(&chain->lock, &(*parentp)->lock);
		undo = hammer2_chain_create(parentp, &chain, NULL, ip->pmp,
		    chain->bref.methods, from, keybits, HAMMER2_BREF_TYPE_DATA,
		    chain->bytes, mtid, 0, 0);
	}
	if (undo)
		hpanic("block %016llx of inode %016llx not put back",
		    (long long)from, (long long)ip->meta.inum);
	return (error);
}

/*
 * Linux: the changed 4 KiB parts of a block that is stored as it is are
 * written alone.  False with no error: the block is none for this, or has
 * too many of them, and goes whole.  More than HAMMER2_PIECES_MAX at a time
 * sync little faster than the whole and make a read from end to end slower.
 */
#define HAMMER2_PIECES_MAX	4

static bool
hammer2_write_pieces(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t lbase, char *data, u32 parts, hammer2_tid_t mtid,
    int check_algo, int *errorp)
{
	hammer2_dev_t *hmp = (*parentp)->hmp;
	hammer2_chain_t *chain;
	hammer2_key_t key, key_dummy;
	unsigned int first;
	u32 in;
	bool good;

	/*
	 * After a failed write the page is newer than the media in parts that
	 * nothing names, and this takes the rest for the media's.
	 */
	if (!hmp->smallblocks || parts == 0 ||
	    hweight32(parts) > HAMMER2_PIECES_MAX ||
	    HAMMER2_DEC_ALGO(check_algo) != HAMMER2_CHECK_XXHASH64 ||
	    (hmp->hflags & HMNT2_EMERG) ||
	    (READ_ONCE(ip->flags) & HAMMER2_INODE_LOST) ||
	    test_block_zeros(data, HAMMER2_PBUFSIZE))	/* a hole */
		return (false);
	for (; parts; parts &= ~in) {
		in = parts & -parts;
		key = lbase + ((hammer2_key_t)__ffs(parts) <<
		    HAMMER2_PARTRADIX);
		chain = hammer2_chain_lookup(parentp, &key_dummy, key, key,
		    errorp, HAMMER2_LOOKUP_NODATA);
		good = chain && *errorp == 0 && chain->error == 0 &&
		    chain->bref.type == HAMMER2_BREF_TYPE_DATA &&
		    (chain->flags & HAMMER2_CHAIN_INITIAL) == 0 &&
		    chain->bref.methods ==
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
		    HAMMER2_ENC_CHECK(HAMMER2_CHECK_XXHASH64) &&
		    chain->bref.keybits >= HAMMER2_PARTRADIX &&
		    chain->bytes == 1U << chain->bref.keybits;
		if (good && chain->bref.keybits == HAMMER2_PARTRADIX) {
			*errorp = hammer2_chain_modify(chain, mtid, 0,
			    HAMMER2_MODIFY_OPTDATA);
			if (*errorp == 0)
				hammer2_write_bp(chain, data + (key - lbase),
				    IO_ASYNC, 1 << HAMMER2_PARTRADIX, mtid,
				    errorp, check_algo, NULL);
		} else if (good) {
			first = (chain->bref.key - lbase) >> HAMMER2_PARTRADIX;
			in = parts & GENMASK(first +
			    (chain->bytes >> HAMMER2_PARTRADIX) - 1, first);
			*errorp = hammer2_piece_cut(ip, parentp, chain,
			    in >> first, data + (chain->bref.key - lbase),
			    mtid, check_algo);
			__atomic_fetch_add(&hammer2_pieces_cut, 1,
			    __ATOMIC_RELAXED);
		}
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
		if (!good || *errorp)
			return (*errorp != 0);
		atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
	}
	return (true);
}

/*
 * The core write function which determines which path to take
 * depending on compression settings.  We also have to locate the
 * related chains so we can calculate and set the check data for
 * the blockref.
 */
static void
hammer2_write_file_core(char *data, hammer2_inode_t *ip,
    hammer2_chain_t **parentp, hammer2_key_t lbase, int ioflag, int pblksize,
    hammer2_tid_t mtid, int *errorp, int comp_algo, char *comp_buffer,
    int comp_size,
    struct hammer2_direct *wrp)	/* XXX Linux: wrp */
{
	hammer2_chain_t *chain;
	hammer2_inode_data_t *wipdata;
	char *bdata;
	int check_algo = READ_ONCE(ip->meta.check_algo);	/* XXX Linux: once */

	*errorp = 0;

	/*
	 * XXX Linux: an element that still holds the file in its inode, asked
	 * for more than an inode holds, leaves it first.  The caller's flag is
	 * the focus element's, and where another element had no room to leave,
	 * every block written since went into its inode over the bytes there.
	 */
	wipdata = &(*parentp)->data->ipdata;
	if ((wipdata->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA) &&
	    (lbase || ip->meta.size > HAMMER2_EMBEDDED_BYTES)) {
		*errorp = hammer2_chain_modify_ip(ip, *parentp, mtid, 0);
		if (*errorp)
			return;
		wipdata = &(*parentp)->data->ipdata;
		wipdata->meta.op_flags &= ~HAMMER2_OPFLAG_DIRECTDATA;
		*errorp = hammer2_strategy_leave_inode(ip, parentp,
		    wipdata->meta.size, mtid);
		if (*errorp) {
			(*parentp)->data->ipdata.meta.op_flags |=
			    HAMMER2_OPFLAG_DIRECTDATA;
			return;
		}
	}

	if (comp_size == 0 && wrp && pblksize == HAMMER2_PBUFSIZE &&
	    hammer2_write_pieces(ip, parentp, lbase, data, wrp->parts, mtid,
	    check_algo, errorp)) {	/* XXX Linux */
		/* it did not compress, as in hammer2_compress_and_write() */
		if (++ip->comp_heuristic > 128)
			ip->comp_heuristic = 8;
		return;
	}
	switch (HAMMER2_DEC_ALGO(comp_algo)) {
	case HAMMER2_COMP_NONE:
		/*
		 * We have to assign physical storage to the buffer
		 * we intend to dirty or write now to avoid deadlocks
		 * in the strategy code later.
		 *
		 * This can return NOOFFSET for inode-embedded data.
		 * The strategy code will take care of it in that case.
		 */
		bdata = data;
		chain = hammer2_assign_physical(ip, parentp, lbase, pblksize,
		    mtid, &bdata, errorp, check_algo, wrp);
		if (*errorp) {
			/* Skip modifications. */
		} else if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
			wipdata = &chain->data->ipdata;
			KKASSERT(wipdata->meta.op_flags &
			    HAMMER2_OPFLAG_DIRECTDATA);
			bcopy(data, wipdata->u.data, HAMMER2_EMBEDDED_BYTES);
		} else if (bdata == NULL) {
			/* Copy of data already present on-media. */
			chain->bref.methods =
			    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
			    HAMMER2_ENC_CHECK(check_algo);
			hammer2_shared_setcheck(chain, data);
			atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
		} else {
			hammer2_write_bp(chain, data, ioflag, pblksize, mtid,
			    errorp, check_algo, wrp);
		}
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
		break;
	case HAMMER2_COMP_AUTOZERO:
		/* Check for zero-fill only. */
		hammer2_zero_check_and_write(data, ip, parentp, lbase, ioflag,
		    pblksize, mtid, errorp, check_algo, wrp);
		break;
	case HAMMER2_COMP_LZ4:
	case HAMMER2_COMP_ZLIB:
	default:
		/* Check for zero-fill and attempt compression. */
		hammer2_compress_and_write(data, ip, parentp, lbase, ioflag,
		    pblksize, mtid, errorp, comp_algo, check_algo,
		    comp_buffer, comp_size, wrp);
		break;
	}
}

/*
 * XXX Linux: a file leaves its inode on this element.  The caller holds the
 * inode's chain locked and modified, with the flag already off in its data.
 * The bytes the inode held are written as the file's first block before the
 * caller says anything changed, and where that block has no room they go
 * back: the caller restores the flag and refuses.
 *
 * Upstream clears the block table and counts on the logical buffer, which a
 * failed write leaves dirty.  A page whose write failed is marked clean
 * (hammer2_xop_strategy_write()), the next sync committed the inode with an
 * empty table, and the bytes the file had held read back as zeros.
 *
 * The block is the smallest there is, and the page's own writeback resizes
 * it.  An inode that held nothing takes no block.
 */
int
hammer2_strategy_leave_inode(hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t size, hammer2_tid_t mtid)
{
	hammer2_inode_data_t *wipdata = &(*parentp)->data->ipdata;
	hammer2_chain_t *chain, *parent = *parentp;
	hammer2_key_t key_dummy;
	size_t bytes = size < HAMMER2_EMBEDDED_BYTES ? size :
	    HAMMER2_EMBEDDED_BYTES;
	char *data;
	int error = 0, derror = 0;

	if (bytes == 0) {
		bzero(&wipdata->u.blockset, sizeof(wipdata->u.blockset));
		return (0);
	}
	data = hmalloc(HAMMER2_ALLOC_MIN, M_HAMMER2, M_WAITOK | M_ZERO);
	bcopy(wipdata->u.data, data, bytes);
	bzero(&wipdata->u.blockset, sizeof(wipdata->u.blockset));
	/*
	 * The block's assignment lets its parent go once the block has its
	 * place (hammer2_assign_physical()).  The caller goes on with the
	 * inode's chain, so it is locked once more across the write, and
	 * that lock becomes the caller's where the first was let go.  The
	 * block is stored as it is: it is the smallest there is.
	 */
	hammer2_chain_ref(parent);
	hammer2_chain_lock(parent, HAMMER2_RESOLVE_ALWAYS);
	hammer2_write_file_core(data, ip, parentp, 0, 0, HAMMER2_ALLOC_MIN,
	    mtid, &error, ip->meta.comp_algo, NULL, 0, NULL);
	if (*parentp == NULL) {
		*parentp = parent;
	} else {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
	}
	if (error) {
		/* A block made and not written does not outlive the refusal. */
		chain = hammer2_chain_lookup(parentp, &key_dummy, 0, 0,
		    &derror, HAMMER2_LOOKUP_NODATA);
		if (chain) {
			hammer2_chain_delete(*parentp, chain, mtid,
			    HAMMER2_DELETE_PERMANENT);
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
		wipdata = &(*parentp)->data->ipdata;
		bzero(wipdata->u.data, HAMMER2_EMBEDDED_BYTES);
		bcopy(data, wipdata->u.data, bytes);
	}
	hfree(data, M_HAMMER2, HAMMER2_ALLOC_MIN);

	return (error);
}

/*
 * XXX Linux: the compression of hammer2_compress_and_write(), apart so that
 * hammer2_xop_strategy_write() makes it before it locks the file's chain.
 * Upstream compresses under that lock, which every other reader and writer
 * of the file's blocks waits for.  Returns the size to store, 0 for a block
 * kept as it is; *comp_bufferp is the caller's to free either way.  The
 * algorithm is the caller's one reading of the inode's, which can be changed
 * before the write below names it in the blockref.
 *
 * A block is stored compressed at half its size or less, so half is all the
 * buffer holds, and no less than the smallest block there is.  For a small
 * file that comes from a slab cache, and else from the page allocator's
 * per-CPU lists.
 */
#define HAMMER2_COMPBUFSIZE(pblksize)	max((pblksize) / 2, HAMMER2_ALLOC_MIN)

/*
 * Linux: whether LZ4 may halve a whole block, by a sample of it.  A try that
 * fails costs the most where the bytes are not random: half the block's size
 * is written out before there is no room left.  Of the blocks LZ4 halves, one
 * in a hundred has four pieces of 1 KiB that do not lose a quarter, and that
 * one is stored whole.  buf holds the sample and what becomes of it.
 */
static bool
hammer2_compress_probe(const char *data, char *buf, void *wrkmem)
{
	const int n = 4, piece = 1024;
	int i;

	for (i = 0; i < n; i++)
		memcpy(buf + i * piece, data + i * (HAMMER2_PBUFSIZE / n) +
		    HAMMER2_PBUFSIZE / n / 2, piece);
	return (LZ4_compress_default(buf, buf + n * piece, n * piece,
	    n * piece * 3 / 4, wrkmem) != 0);
}

#if IS_ENABLED(CONFIG_LZ4HC_COMPRESS)
static unsigned long hammer2_comp_again;	/* blocks a step smaller by it */
module_param_named(comp_again, hammer2_comp_again, ulong, 0444);

/*
 * Linux: a compressed block takes a power of two, so one that LZ4 leaves a
 * little above a step is stored at nearly twice its size.  LZ4 HC looks longer
 * for matches and writes the same format.  Tried within two fifths of the next
 * step down, or one where LZ4 did not halve the block: text gains by the wider
 * reach, programs hardly.  Only in writeback nobody waits for, since it takes
 * several times as long.  size is what LZ4 made of the block, or 0 where that
 * was more than half.  Returns the size to store, with those bytes in buf.
 */
static int
hammer2_compress_again(const char *data, char *buf, int pblksize, int size,
    void *wrkmem)
{
	const int want = (size ? (int)roundup_pow_of_two(size + sizeof(int)) :
	    pblksize) / 2;
	const int near = want + want * (size ? 2 : 1) / 5;
	char *ws, *room;
	int n;

	if (want < HAMMER2_ALLOC_MIN || size + (int)sizeof(int) > near)
		return (size);
	ws = hammer2_zlib_take(2);
	if (ws == NULL)
		return (size);
	room = ws + LZ4HC_MEM_COMPRESS;
	/* a miss above half did not say by how much */
	if (size || LZ4_compress_default(data, room, pblksize, near, wrkmem)) {
		n = LZ4_compress_HC(data, room, pblksize,
		    want - sizeof(int64_t), 4, ws);
		if (n) {
			memcpy(buf, room, n);
			size = n;
			/* a count to read by, which may miss one */
			data_race(++hammer2_comp_again);
		}
	}
	hammer2_zlib_give(2, ws);
	return (size);
}
#else
#define hammer2_compress_again(data, buf, pblksize, size, wrkmem)	(size)
#endif

/*
 * Linux: a log saved line by line has its last block compressed whole at each
 * save, which is most of the save's work.  So the last output of such a block
 * is kept with a copy of the bytes it stands for, and the next save compresses
 * from the first changed part on, with what stands ahead of it as dictionary.
 * The sequences kept and the new ones are one plain LZ4 block.  A log in its
 * first block has folios smaller than the block, which do not say what changed:
 * there the first difference from the copy is looked for.
 *
 * The bytes ahead of the change are compared with the copy, so a state is right
 * for whatever block it matches and wrong for none: no write has to drop it,
 * and the slot is a guess.  For that out[] is made from data[] and never from
 * the folio, which a device that reads into a mapping of it may still change.
 *
 * end[] has for each part of 4 KiB the last sequence that ends at or ahead of
 * it.  Parts past the bytes the state stands for have its last one, so a block
 * that grew by a power of two goes on as well.
 *
 * shortcut: a dictionary of 2 KiB, since hashing it is work of its own: a log's
 * last block is stored 3% larger than with 8.  Keep the stream's own table if
 * that counts.
 */
#define HAMMER2_LZ4_DICT	2048
struct hammer2_lz4_state {
	struct {
		u16	src;	/* bytes of data[] behind it */
		u16	out;	/* bytes of out[] behind it */
	} end[HAMMER2_DIO_PARTS];
	int	same;		/* where the last search found a change */
	char	out[HAMMER2_PBUFSIZE / 2];
	char	data[HAMMER2_PBUFSIZE];
};
static struct hammer2_lz4_state *hammer2_lz4_kept[8];
static unsigned long hammer2_comp_joined;	/* blocks gone on with */
module_param_named(comp_joined, hammer2_comp_joined, ulong, 0444);

static struct hammer2_lz4_state **
hammer2_lz4_slot(hammer2_inode_t *ip, hammer2_key_t lbase)
{
	return (&hammer2_lz4_kept[(ip->meta.inum + lbase / HAMMER2_PBUFSIZE) %
	    ARRAY_SIZE(hammer2_lz4_kept)]);
}

void
hammer2_lz4_exit(void)
{
	unsigned int i;

	for (i = 0; i < ARRAY_SIZE(hammer2_lz4_kept); i++)
		vfree(xchg(&hammer2_lz4_kept[i], NULL));
}

/* fill end[] behind part from the sequences of out[], which has size bytes */
static void
hammer2_lz4_index(struct hammer2_lz4_state *st, int part, int size)
{
	const u8 *out = (const u8 *)st->out;
	int src = st->end[part].src, i = st->end[part].out;
	int j, lit, match, x;

	for (++part; part < HAMMER2_DIO_PARTS; ) {
		j = i;
		match = out[j] & 15;
		lit = out[j++] >> 4;
		if (lit == 15)
			do {
				x = out[j++];
				lit += x;
			} while (x == 255);
		j += lit + 2;
		if (j >= size)		/* the last one is literals alone */
			x = HAMMER2_PBUFSIZE;
		else {
			if (match == 15)
				do {
					x = out[j++];
					match += x;
				} while (x == 255);
			x = src + lit + match + 4;
		}
		for (; part < HAMMER2_DIO_PARTS &&
		    part << HAMMER2_PARTRADIX < x; part++) {
			st->end[part].src = src;
			st->end[part].out = i;
		}
		src = x;
		i = j;
	}
}

/*
 * A block that was written before, for a save somebody waits for.  parts names
 * what of it has changed, or is ~0U where its folios are smaller than the block
 * and do not say: the first part that differs from the copy is looked for then,
 * from where the last one was if all before it is the same, as in a log.
 * Returns the size of its LZ4 form in buf or 0, as LZ4_compress_default().
 */
static int
hammer2_compress_join(hammer2_inode_t *ip, hammer2_key_t lbase,
    const char *data, int pblksize, char *buf, u32 parts, void *wrkmem)
{
	struct hammer2_lz4_state **slot = hammer2_lz4_slot(ip, lbase);
	struct hammer2_lz4_state *st = xchg(slot, NULL);
	const int room = pblksize / 2 - sizeof(int64_t);
	const int last = pblksize - (1 << HAMMER2_PARTRADIX);
	const bool search = parts == ~0U;
	int from = 0, src = 0, out = 0, part, same, dict, size = 0;

	if (st == NULL)
		st = __vmalloc(sizeof(*st), GFP_NOFS | __GFP_ZERO);
	if (st == NULL)
		return (LZ4_compress_default(data, buf, pblksize, room, wrkmem));

	if (search) {
		same = last > 0 ? min(st->same, last) : 0;
		if (!hammer2_same(data, st->data, same))
			same = 0;
		while (same <= last && bcmp(data + same, st->data + same,
		    1 << HAMMER2_PARTRADIX) == 0)
			same += 1 << HAMMER2_PARTRADIX;
		st->same = same;
		parts = BIT(same >> HAMMER2_PARTRADIX);
		if (pblksize == HAMMER2_PBUFSIZE && same <= last &&
		    bcmp(data + last, st->data + last, 1 << HAMMER2_PARTRADIX))
			parts |= BIT(HAMMER2_DIO_PARTS - 1);
	}
	part = __ffs(parts);
	same = part << HAMMER2_PARTRADIX;
	/* the block's last part ends it, and it is stored for good: whole */
	if (!(parts & BIT(HAMMER2_DIO_PARTS - 1)) && same < pblksize &&
	    st->end[part].src && st->end[part].out < room &&
	    (search || hammer2_same(data, st->data, same))) {
		from = part;
		src = st->end[part].src;
		out = st->end[part].out;
	}
	memcpy(st->data + src, data + src, pblksize - src);
	if (from) {
		dict = min(src, HAMMER2_LZ4_DICT);
		memset(wrkmem, 0, LZ4_MEM_COMPRESS);
		LZ4_loadDict(wrkmem, st->data + src - dict, dict);
		size = LZ4_compress_fast_continue(wrkmem, st->data + src,
		    buf + out, pblksize - src, room - out, 1);
	}
	if (size) {
		memcpy(buf, st->out, out);
		size += out;
		/* a count to read by, which may miss one */
		data_race(++hammer2_comp_joined);
#if defined(HAMMER2_LOCKDEBUG)
		char *back = hmalloc(HAMMER2_PBUFSIZE, M_HAMMER2, M_WAITOK);

		WARN_ONCE(LZ4_decompress_safe(buf, back, size, pblksize) !=
		    pblksize || memcmp(back, data, pblksize),
		    "hammer2: a block compressed in two goes reads back wrong\n");
		hfree(back, M_HAMMER2, HAMMER2_PBUFSIZE);
#endif
	} else {
		from = out = 0;
		size = LZ4_compress_default(st->data, buf, pblksize, room,
		    wrkmem);
	}
	if (size) {
		memcpy(st->out + out, buf + out, size - out);
		hammer2_lz4_index(st, from, size);
	} else {
		memset(st->end, 0, sizeof(st->end));
	}
	vfree(xchg(slot, st));
	return (size);
}

static int
hammer2_compress_block(hammer2_inode_t *ip, hammer2_key_t lbase, char *data,
    int pblksize, int comp_algo, char **comp_bufferp, u32 join, bool spare)
{
	z_stream strm_compress;
	char *lz4_wrkmem;	/* Linux */
	char *comp_buffer;
	int comp_size = 0, comp_level, ret;

	*comp_bufferp = NULL;
	if (pblksize == 0 || HAMMER2_DEC_ALGO(comp_algo) == HAMMER2_COMP_NONE ||
	    HAMMER2_DEC_ALGO(comp_algo) == HAMMER2_COMP_AUTOZERO)
		return (0);
	if (ip->meta.check_algo != HAMMER2_CHECK_NONE &&
	    test_block_zeros(data, pblksize))
		return (0);

	/*
	 * Compression requested.  Try to compress the block.  We store
	 * the data normally if we cannot sufficiently compress it.
	 *
	 * We have a heuristic to detect files which are mostly
	 * uncompressable and avoid the compression attempt in that
	 * case.  If the compression heuristic is turned off, we always
	 * try to compress.
	 */
	comp_buffer = NULL;

	if (ip->comp_heuristic < 8 || (ip->comp_heuristic & 7) == 0 ||
	    hammer2_always_compress) {
		switch (HAMMER2_DEC_ALGO(comp_algo)) {
		case HAMMER2_COMP_LZ4:
			/*
			 * We need to prefix with the size, LZ4
			 * doesn't do it for us.  Add the related
			 * overhead.
			 *
			 * NOTE: The LZ4 code seems to assume at least an
			 *	 8-byte buffer size granularity and may
			 *	 overrun the buffer if given a 4-byte
			 *	 granularity.
			 */
			comp_buffer = hmalloc(HAMMER2_COMPBUFSIZE(pblksize), M_HAMMER2, M_WAITOK); /* XXX Linux: was hammer2_zone_wbuf */
			lz4_wrkmem = uma_zalloc(hammer2_zone_lz4, M_WAITOK); /* Linux */
			/* Linux: a file whose last block did not is asked first. */
			if (join && !spare && ip->comp_heuristic == 0)
				comp_size = hammer2_compress_join(ip,
				    lbase, data, pblksize,
				    &comp_buffer[sizeof(int)], join,
				    lz4_wrkmem);
			else if (ip->comp_heuristic == 0 ||
			    pblksize != HAMMER2_PBUFSIZE ||
			    hammer2_always_compress ||
			    hammer2_compress_probe(data, comp_buffer, lz4_wrkmem)) {
				comp_size = LZ4_compress_default(data, /* XXX Linux: was LZ4_compress_limitedOutput */
				    &comp_buffer[sizeof(int)], pblksize,
				    pblksize / 2 - sizeof(int64_t), lz4_wrkmem);
				if (spare)
					comp_size = hammer2_compress_again(data,
					    &comp_buffer[sizeof(int)], pblksize,
					    comp_size, lz4_wrkmem);
			}
			uma_zfree(hammer2_zone_lz4, lz4_wrkmem); /* Linux */
			*(int *)comp_buffer = comp_size;
			if (comp_size)
				comp_size += sizeof(int);
			break;
		case HAMMER2_COMP_ZLIB:
			comp_level = HAMMER2_DEC_LEVEL(comp_algo);
			if (comp_level == 0)
				comp_level = 6; /* default zlib compression */
			else if (comp_level < 6)
				comp_level = 6;
			else if (comp_level > 9)
				comp_level = 9;
			bzero(&strm_compress, sizeof(strm_compress));
			/* XXX Linux: the kernel's zlib takes a caller-owned workspace */
			strm_compress.workspace = hammer2_zlib_take(1);
			ret = strm_compress.workspace ?
			    zlib_deflateInit(&strm_compress, comp_level) : Z_MEM_ERROR;
			if (ret != Z_OK)
				hprintf("fatal error on deflateInit\n");

			comp_buffer = hmalloc(HAMMER2_COMPBUFSIZE(pblksize), M_HAMMER2, M_WAITOK); /* XXX Linux: was hammer2_zone_wbuf */
			strm_compress.next_in = (Byte *)data;	/* XXX Linux: Bytef is unsigned */
			strm_compress.avail_in = pblksize;
			strm_compress.next_out = (Byte *)comp_buffer;	/* XXX Linux */
			strm_compress.avail_out = pblksize / 2;
			ret = ret == Z_OK ? zlib_deflate(&strm_compress, Z_FINISH) : ret; /* XXX Linux */
			if (ret == Z_STREAM_END)
				comp_size = pblksize / 2 -
				    strm_compress.avail_out;
			else
				comp_size = 0;
			ret = zlib_deflateEnd(&strm_compress); /* XXX Linux */
			hammer2_zlib_give(1, strm_compress.workspace); /* Linux */
			break;
		default:
			hprintf("unknown compression method %d\n", comp_algo);
			break;
		}
	}
	*comp_bufferp = comp_buffer;
	return (comp_size);
}

/*
 * Linux: compress blocks that are written together side by side.  One at a
 * time, a file is written no faster than one CPU compresses, some 50 MB/s with
 * zlib.  The caller takes blocks as the helpers do, and a helper that has not
 * begun by the time none is left is taken back, so the caller never waits for
 * a worker to be found, as a writeback that frees memory must not.
 */
struct hammer2_comp_task {
	struct work_struct	work;
	struct hammer2_comp_set	*cs;
};
struct hammer2_comp_set {
	hammer2_inode_t		*ip;
	const void		**run;
	struct hammer2_comp	*comp;
	unsigned int		n;
	unsigned int		helpers;
	int			algo;
	bool			spare;
	atomic_t		next;
	struct hammer2_comp_task task[HAMMER2_COMP_TASKS - 1];
};
static unsigned int hammer2_comp_tasks = HAMMER2_COMP_TASKS;
module_param_named(comp_tasks, hammer2_comp_tasks, uint, 0644);

static void
hammer2_compress_some(struct hammer2_comp_set *cs)
{
	struct hammer2_comp *c;
	unsigned int i;

	while ((i = atomic_fetch_inc(&cs->next)) < cs->n) {
		if (cs->run[i] == NULL)
			continue;
		c = &cs->comp[i];
		c->algo = cs->algo;
		c->size = hammer2_compress_block(cs->ip, 0,
		    (char *)cs->run[i], HAMMER2_PBUFSIZE, cs->algo, &c->buf,
		    0, cs->spare);
		c->done = true;
	}
}

static void
hammer2_compress_work_fn(struct work_struct *work)
{
	hammer2_compress_some(container_of(work, struct hammer2_comp_task,
	    work)->cs);
}

/* whether a file's blocks are compressed by helpers as well */
bool
hammer2_compress_helps(const hammer2_inode_t *ip)
{
	int algo = HAMMER2_DEC_ALGO(READ_ONCE(ip->meta.comp_algo));

	return ((algo == HAMMER2_COMP_LZ4 || algo == HAMMER2_COMP_ZLIB) &&
	    ip->comp_heuristic < 8 && ip->cluster.nchains == 1);
}

/*
 * The helpers begin on blocks that hammer2_compress_end() finishes.  comp[] is
 * cleared by the caller; a NULL in run[] is left to its write.  NULL where
 * nobody helps.
 */
struct hammer2_comp_set *
hammer2_compress_begin(hammer2_inode_t *ip, const void **run, unsigned int n,
    bool spare, struct hammer2_comp *comp)
{
	struct hammer2_comp_set *cs;
	unsigned int i, blocks = 0, helpers;
	int algo = READ_ONCE(ip->meta.comp_algo);

	if (!hammer2_compress_helps(ip))
		return (NULL);
	for (i = 0; i < n; i++)
		blocks += run[i] != NULL;
	helpers = min3(blocks, num_online_cpus(),
	    clamp(READ_ONCE(hammer2_comp_tasks), 1U, HAMMER2_COMP_TASKS));
	if (helpers < 2)
		return (NULL);
	cs = kmalloc_obj(*cs, GFP_NOFS | __GFP_NOWARN);
	if (cs == NULL)
		return (NULL);
	cs->ip = ip;
	cs->run = run;
	cs->comp = comp;
	cs->n = n;
	cs->algo = algo;
	cs->spare = spare;
	cs->helpers = helpers - 1;
	atomic_set(&cs->next, 0);
	for (i = 0; i < cs->helpers; i++) {
		cs->task[i].cs = cs;
		INIT_WORK(&cs->task[i].work, hammer2_compress_work_fn);
		queue_work(hammer2_ra_wq, &cs->task[i].work);
	}
	return (cs);
}

void
hammer2_compress_end(struct hammer2_comp_set *cs)
{
	unsigned int i;

	hammer2_compress_some(cs);
	for (i = 0; i < cs->helpers; i++)
		cancel_work_sync(&cs->task[i].work);
	kfree(cs);
}

/* what no write took */
void
hammer2_compress_drop(struct hammer2_comp *comp, unsigned int n)
{
	while (n--)
		if (comp[n].buf)
			hfree(comp[n].buf, M_HAMMER2,
			    HAMMER2_COMPBUFSIZE(HAMMER2_PBUFSIZE));
}

/*
 * XXX Linux: the copy of a block into its device buffer, and the check code
 * of the copy.  Upstream copies and then reads the copy to hash it.  A whole
 * device buffer with the default check code is copied and hashed in one pass,
 * which leaves it out of the cache; whoever wants its bytes next reads the
 * source.  Each word is hashed as it was stored, so the code is of the bytes
 * the media gets whatever happens to the source meanwhile.  A sum taken ahead
 * (hammer2_write_sums()) leaves the copy alone to do.
 */
static void
hammer2_copy_setcheck(hammer2_chain_t *chain, char *bdata, const char *data,
    const struct hammer2_direct *wrp)
{
	if (chain->bytes != HAMMER2_PBUFSIZE ||
	    HAMMER2_DEC_CHECK(chain->bref.methods) != HAMMER2_CHECK_XXHASH64) {
		bcopy(data, bdata, chain->bytes);
		hammer2_chain_setcheck(chain, bdata);
		return;
	}
	atomic_clear_int(&chain->flags, HAMMER2_CHAIN_NOTTESTED);
	if (wrp && wrp->sum) {
		memcpy(bdata, data, HAMMER2_PBUFSIZE);
		chain->bref.check.xxhash64.value = wrp->sum;
	} else {
		chain->bref.check.xxhash64.value = hammer2_xxh64_copy(bdata,
		    data, HAMMER2_PBUFSIZE, XXH_HAMMER2_SEED);
	}
	hammer2_page_sums(chain, bdata);
	KKASSERT(chain->bref.check.xxhash64.value ==
	    xxh64(bdata, HAMMER2_PBUFSIZE, XXH_HAMMER2_SEED));
}

/*
 * Generic function that will perform the compression in compression
 * write path. The compression algorithm is determined by the settings
 * obtained from inode.
 */
static void
hammer2_compress_and_write(char *data, hammer2_inode_t *ip,
    hammer2_chain_t **parentp, hammer2_key_t lbase, int ioflag, int pblksize,
    hammer2_tid_t mtid, int *errorp, int comp_algo, int check_algo,
    char *comp_buffer, int comp_size,
    struct hammer2_direct *wrp)	/* XXX Linux: wrp */
{
	hammer2_chain_t *chain;
	hammer2_inode_data_t *wipdata;
	hammer2_io_t *dio;
	char *bdata;
	int comp_block_size;

	KKASSERT(pblksize / 2 <= 32768);
	KKASSERT(pblksize / 2 <= HAMMER2_PBUFSIZE / 2);

	/*
	 * An all-zeros write creates a hole unless the check code
	 * is disabled.  When the check code is disabled all writes
	 * are done in-place, including any all-zeros writes.
	 *
	 * NOTE: A snapshot will still force a copy-on-write
	 *	 (see the HAMMER2_CHECK_NONE in hammer2_chain.c).
	 */
	if (check_algo != HAMMER2_CHECK_NONE &&
	    test_block_zeros(data, pblksize)) {
		zero_write(data, ip, parentp, lbase, mtid, errorp);
		return;
	}

	/*
	 * XXX Linux: the attempt is hammer2_compress_block(), made before the
	 * file's chain was locked.
	 */
	chain = NULL;	/* XXX Linux: the hpanic below leaves before assign */

	if (comp_size == 0) {
		/* Compression failed or turned off. */
		comp_block_size = pblksize; /* safety */
		if (++ip->comp_heuristic > 128)
			ip->comp_heuristic = 8;
	} else {
		/* Compression succeeded. */
		ip->comp_heuristic = 0;
		if (comp_size <= 1024) {
			comp_block_size = 1024;
		} else if (comp_size <= 2048) {
			comp_block_size = 2048;
		} else if (comp_size <= 4096) {
			comp_block_size = 4096;
		} else if (comp_size <= 8192) {
			comp_block_size = 8192;
		} else if (comp_size <= 16384) {
			comp_block_size = 16384;
		} else if (comp_size <= 32768) {
			comp_block_size = 32768;
		} else {
			hpanic("weird comp_size value");
			*errorp = HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			goto done;
		}
		/*
		 * Must zero the remainder or dedup (which operates on a
		 * physical block basis) will not find matches.
		 */
		if (comp_size < comp_block_size)
			bzero(comp_buffer + comp_size,
			    comp_block_size - comp_size);
	}

	/*
	 * Assign physical storage, bdata will be set to NULL if a live-dedup
	 * was successful.
	 */
	bdata = comp_size ? comp_buffer : data;
	chain = hammer2_assign_physical(ip, parentp, lbase, comp_block_size,
	    mtid, &bdata, errorp, check_algo, wrp);
	if (*errorp)
		goto done;
	if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
		*errorp = hammer2_chain_modify_ip(ip, chain, mtid, 0);
		if (*errorp == 0) {
			wipdata = &chain->data->ipdata;
			KKASSERT(wipdata->meta.op_flags &
			    HAMMER2_OPFLAG_DIRECTDATA);
			bcopy(data, wipdata->u.data, HAMMER2_EMBEDDED_BYTES);
		}
	} else if (bdata == NULL) {
		/*
		 * Live deduplication, a copy of the data is already present
		 * on the media.
		 */
		if (comp_size)
			chain->bref.methods =
			    HAMMER2_ENC_COMP(comp_algo) +
			    HAMMER2_ENC_CHECK(check_algo);
		else
			chain->bref.methods =
			    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
			    HAMMER2_ENC_CHECK(check_algo);
		bdata = comp_size ? comp_buffer : data;
		hammer2_shared_setcheck(chain, bdata);
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
	} else {
		KKASSERT(chain->flags & HAMMER2_CHAIN_MODIFIED);
		switch (chain->bref.type) {
		case HAMMER2_BREF_TYPE_INODE:
			hpanic("unexpected inode");
			*errorp = HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			break;
		case HAMMER2_BREF_TYPE_DATA:
			if (comp_size == 0 && hammer2_write_direct(chain, data,
			    check_algo, wrp))
				break;	/* XXX Linux */
			/* Optimize out the read-before-write if possible. */
			*errorp = hammer2_io_newnz(chain->hmp, chain->bref.type,
			    chain->bref.data_off, chain->bytes, &dio);
			if (*errorp) {
				hammer2_io_brelse(&dio);
				hprintf("getblk error %d\n", *errorp);
				break;
			}
			bdata = hammer2_io_data(dio, chain->bref.data_off);
			/*
			 * When loading the block make sure we don't
			 * leave garbage after the compressed data.
			 */
			if (comp_size) {
				chain->bref.methods =
				    HAMMER2_ENC_COMP(comp_algo) +
				    HAMMER2_ENC_CHECK(check_algo);
			} else {
				chain->bref.methods =
				    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
				    HAMMER2_ENC_CHECK(check_algo);
			}
			/*
			 * The flush code doesn't calculate check codes for
			 * file data (doing so can result in excessive I/O),
			 * so we do it here.
			 */
			hammer2_copy_setcheck(chain, bdata,
			    comp_size ? comp_buffer : data, wrp); /* XXX Linux */
			/*
			 * Device buffer is now valid, chain is no longer in
			 * the initial state.
			 *
			 * (No blockref table worries with file data)
			 */
			atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
			hammer2_dedup_record(chain, dio,
			    comp_size ? comp_buffer : data, /* XXX Linux */
			    wrp ? wrp->mark : 0);
			/* Now write the related dio. */
			if (ioflag & IO_SYNC)
				hammer2_io_bwrite(&dio);
			else if ((ioflag & IO_ASYNC) &&
			    chain->bytes == HAMMER2_PBUFSIZE) /* XXX Linux */
				hammer2_io_bawrite(&dio);
			else
				hammer2_io_bdwrite(&dio);
			break;
		default:
			hpanic("bad blockref type %d", chain->bref.type);
			*errorp = HAMMER2_ERROR_EIO; /* XXX Linux: hpanic returns */
			break;
		}
	}
done:
	if (chain) {
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Function that performs zero-checking and writing without compression,
 * it corresponds to default zero-checking path.
 */
static void
hammer2_zero_check_and_write(char *data, hammer2_inode_t *ip,
    hammer2_chain_t **parentp, hammer2_key_t lbase, int ioflag, int pblksize,
    hammer2_tid_t mtid, int *errorp, int check_algo,
    struct hammer2_direct *wrp)	/* XXX Linux: wrp */
{
	hammer2_chain_t *chain;
	char *bdata;

	if (check_algo != HAMMER2_CHECK_NONE &&
	    test_block_zeros(data, pblksize)) {
		/*
		 * An all-zeros write creates a hole unless the check code
		 * is disabled.  When the check code is disabled all writes
		 * are done in-place, including any all-zeros writes.
		 *
		 * NOTE: A snapshot will still force a copy-on-write
		 *	 (see the HAMMER2_CHECK_NONE in hammer2_chain.c).
		 */
		zero_write(data, ip, parentp, lbase, mtid, errorp);
	} else {
		/* Normal write (bdata set to NULL if de-duplicated). */
		bdata = data;
		chain = hammer2_assign_physical(ip, parentp, lbase, pblksize,
		    mtid, &bdata, errorp, check_algo, wrp);
		if (*errorp) {
			/* Do nothing. */
		} else if (bdata) {
			hammer2_write_bp(chain, data, ioflag, pblksize, mtid,
			    errorp, check_algo, wrp);
		} else {
			/* Dedup occurred. */
			chain->bref.methods =
			    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
			    HAMMER2_ENC_CHECK(check_algo);
			hammer2_shared_setcheck(chain, data);
			atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
		}
		if (chain) {
			hammer2_chain_unlock(chain);
			hammer2_chain_drop(chain);
		}
	}
}

/*
 * A function to test whether a block of data contains only zeros,
 * returns TRUE (non-zero) if the block is all zeros.
 */
static int
test_block_zeros(const char *buf, size_t bytes)
{
	size_t i;

	for (i = 0; i < bytes; i += sizeof(long)) {
		if (*(const long *)(buf + i) != 0)
			return (0);
	}
	return (1);
}

/*
 * Function to "write" a block that contains only zeros.
 */
static void
zero_write(char *data, hammer2_inode_t *ip, hammer2_chain_t **parentp,
    hammer2_key_t lbase, hammer2_tid_t mtid, int *errorp)
{
	hammer2_chain_t *chain;
	hammer2_inode_data_t *wipdata;
	hammer2_key_t key_dummy;

	chain = hammer2_chain_lookup(parentp, &key_dummy, lbase, lbase, errorp,
	    HAMMER2_LOOKUP_NODATA);
	if (chain && hammer2_chain_piece(chain)) {	/* XXX Linux */
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
		*errorp = hammer2_pieces_delete(parentp, lbase,
		    lbase + HAMMER2_PBUFSIZE, mtid);
		atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
		return;
	}
	if (chain) {
		if (chain->bref.type == HAMMER2_BREF_TYPE_INODE) {
			if (*errorp == 0)
				*errorp = hammer2_chain_modify_ip(ip, chain,
				    mtid, 0);
			if (*errorp == 0) {
				wipdata = &chain->data->ipdata;
				KKASSERT(wipdata->meta.op_flags &
				    HAMMER2_OPFLAG_DIRECTDATA);
				bzero(wipdata->u.data, HAMMER2_EMBEDDED_BYTES);
			}
		} else {
			/* chain->error ok for deletion */
			int error = hammer2_chain_delete(*parentp, chain, mtid,
			    HAMMER2_DELETE_PERMANENT);

			/* XXX Linux: the old bytes stay, so the write failed */
			if (*errorp == 0)
				*errorp = error;
		}
		atomic_set_int(&ip->flags, HAMMER2_INODE_DIRTYDATA);
		hammer2_chain_unlock(chain);
		hammer2_chain_drop(chain);
	}
}

/*
 * Function to write the data as it is, without performing any sort of
 * compression. This function is used in path without compression and
 * default zero-checking path.
 */
static void
hammer2_write_bp(hammer2_chain_t *chain, char *data, int ioflag, int pblksize,
    hammer2_tid_t mtid, int *errorp, int check_algo,
    struct hammer2_direct *wrp)	/* XXX Linux: wrp */
{
	hammer2_inode_data_t *wipdata;
	hammer2_io_t *dio;
	char *bdata;
	int error = 0;

	KKASSERT(chain->flags & HAMMER2_CHAIN_MODIFIED);

	switch (chain->bref.type) {
	case HAMMER2_BREF_TYPE_INODE:
		wipdata = &chain->data->ipdata;
		KKASSERT(wipdata->meta.op_flags & HAMMER2_OPFLAG_DIRECTDATA);
		bcopy(data, wipdata->u.data, HAMMER2_EMBEDDED_BYTES);
		error = 0;
		break;
	case HAMMER2_BREF_TYPE_DATA:
		if (hammer2_write_direct(chain, data, check_algo, wrp))
			break;	/* XXX Linux */
		error = hammer2_io_newnz(chain->hmp, chain->bref.type,
		    chain->bref.data_off, chain->bytes, &dio);
		if (error) {
			hammer2_io_bqrelse(&dio);
			hprintf("getblk error %d\n", error);
			break;
		}
		bdata = hammer2_io_data(dio, chain->bref.data_off);
		chain->bref.methods =
		    HAMMER2_ENC_COMP(HAMMER2_COMP_NONE) +
		    HAMMER2_ENC_CHECK(check_algo);
		/*
		 * The flush code doesn't calculate check codes for
		 * file data (doing so can result in excessive I/O),
		 * so we do it here.
		 */
		hammer2_copy_setcheck(chain, bdata, data, wrp);	/* XXX Linux */
		/*
		 * Device buffer is now valid, chain is no longer in
		 * the initial state.
		 *
		 * (No blockref table worries with file data)
		 */
		atomic_clear_int(&chain->flags, HAMMER2_CHAIN_INITIAL);
		hammer2_dedup_record(chain, dio, data,	/* XXX Linux */
		    wrp ? wrp->mark : 0);
		/* Now write the related dio. */
		if (ioflag & IO_SYNC)
			hammer2_io_bwrite(&dio);
		/*
		 * XXX Linux: only a block that is the whole device buffer.  A
		 * smaller one shares the buffer with the blocks written next,
		 * each of which would wait for the write the last one began
		 * and write the buffer again.
		 */
		else if ((ioflag & IO_ASYNC) &&
		    chain->bytes == HAMMER2_PBUFSIZE)
			hammer2_io_bawrite(&dio);
		else
			hammer2_io_bdwrite(&dio);
		break;
	default:
		hpanic("bad blockref type %d", chain->bref.type);
		error = HAMMER2_ERROR_EIO;	/* XXX Linux: hpanic returns */
		break;
	}
	*errorp = error;
}

/*
 * LIVE DEDUP HEURISTICS
 *
 * Record media and crc information for possible dedup operation.  Note
 * that the dedup mask bits must also be set in the related DIO for a dedup
 * to be fully validated (which is handled in the freemap allocation code).
 *
 * WARNING! This code is SMP safe but the heuristic allows SMP collisions.
 *	    All fields must be loaded into locals and validated.
 *
 * WARNING! Should only be used for file data and directory entries,
 *	    hammer2_chain_modify() only checks for the dedup case on data
 *	    chains.  Also, dedup data can only be recorded for committed
 *	    chains (so NOT strategy writes which can undergo further
 *	    modification after the fact!).
 */
/*
 * XXX Linux: a mark of 128 of a block's words, kept beside the heuristic
 * for each block recorded, so that hammer2_dedup_lookup() hashes a whole
 * block only when one that looks like it was recorded.  A mark lost to
 * another block costs a dedup and nothing else, as a lost entry does.
 *
 * The words of a 64 KB block are 512 bytes apart, so a program that writes
 * one page of a block does not leave the mark of the block it replaces.
 *
 * Returns the mark's place in heur_mark[] above the mark, which is never 0.
 */
static inline u32
hammer2_dedup_mark(const char *data, int bytes)
{
	uint64_t h = bytes;
	int i;

	for (i = 0; i < bytes; i += bytes >> 7)
		h = (h ^ *(const uint64_t *)(data + i)) * GOLDEN_RATIO_64;
	h ^= h >> 32;
	BUILD_BUG_ON(HAMMER2_DEDUP_HEUR_SIZE > 1U << 24);
	return ((h & HAMMER2_DEDUP_HEUR_MASK) << 8 | (h >> 24 & 0xff) | 1);
}

/*
 * Linux: the tables are 6 MiB, which a mount spent more time clearing than on
 * anything else it does, and a volume that is only read never looks at them.
 */
static bool
hammer2_dedup_make(hammer2_dev_t *hmp)
{
	hammer2_dedup_t *dedup;

	if (smp_load_acquire(&hmp->heur_mark))	/* with the release below */
		return (true);
	dedup = kvzalloc(HAMMER2_DEDUP_HEUR_SIZE * (sizeof(*dedup) + 1),
	    GFP_NOFS | __GFP_NOWARN);
	if (dedup == NULL)
		return (false);
	if (cmpxchg(&hmp->heur_dedup, NULL, dedup)) {
		kvfree(dedup);
		/* with the release below, the other task's */
		return (smp_load_acquire(&hmp->heur_mark) != NULL);
	}
	/* the cleared tables are seen before the pointer to their marks */
	smp_store_release(&hmp->heur_mark,
	    (uint8_t *)(dedup + HAMMER2_DEDUP_HEUR_SIZE));
	return (true);
}

static void
hammer2_dedup_record(hammer2_chain_t *chain, hammer2_io_t *dio,
    const char *data, u32 mark)	/* XXX Linux: mark, or 0 */
{
	hammer2_dev_t *hmp = chain->hmp;
	hammer2_dedup_t *dedup;
	uint64_t crc, mask;
	int i, dticks, best = 0;

	/*
	 * We can only record a dedup if we have media data to test against.
	 * If dedup is not enabled, return early, which allows a chain to
	 * remain marked MODIFIED (which might have benefits in special
	 * situations, though typically it does not).
	 */
	if (hammer2_dedup_enable == 0 || !hammer2_dedup_make(hmp))
		return;
	if (dio == NULL) {
		dio = chain->dio;
		if (dio == NULL)
			return;
	}
	hammer2_mtx_assert_unlocked(&dio->lock);

	switch (HAMMER2_DEC_CHECK(chain->bref.methods)) {
	case HAMMER2_CHECK_ISCSI32:
		/*
		 * XXX use the built-in crc (the dedup lookup sequencing
		 * needs to be fixed so the check code is already present
		 * when dedup_lookup is called)
		 */
		crc = XXH64(data, chain->bytes, XXH_HAMMER2_SEED);
		break;
	case HAMMER2_CHECK_XXHASH64:
		crc = chain->bref.check.xxhash64.value;
		break;
	case HAMMER2_CHECK_SHA192:
		/*
		 * XXX use the built-in crc (the dedup lookup sequencing
		 * needs to be fixed so the check code is already present
		 * when dedup_lookup is called)
		 */
		crc = XXH64(data, chain->bytes, XXH_HAMMER2_SEED);
		break;
	default:
		/*
		 * Cannot dedup without a check code.
		 *
		 * NOTE: In particular, CHECK_NONE allows a sector to be
		 *	 overwritten without copy-on-write, recording
		 *	 a dedup block for a CHECK_NONE object would be
		 *	 a disaster!
		 */
		return;
	}

	atomic_set_int(&chain->flags, HAMMER2_CHAIN_DEDUPABLE);

	dedup = &hmp->heur_dedup[crc & (HAMMER2_DEDUP_HEUR_MASK & ~3)];
	for (i = 0; i < 4; ++i) {
		if (dedup[i].data_crc == crc) {
			best = i;
			break;
		}
		dticks = (int)(dedup[i].ticks - dedup[best].ticks);
		if (dticks < 0 || dticks > hz * 60 * 30)
			best = i;
	}

	dedup += best;
	dedup->ticks = getticks();
	dedup->data_off = chain->bref.data_off;
	dedup->data_crc = crc;
	if (mark == 0)	/* Linux */
		mark = hammer2_dedup_mark(data, chain->bytes);
	WRITE_ONCE(hmp->heur_mark[mark >> 8], mark);

	/*
	 * Set the valid bits for the dedup only after we know the data
	 * buffer has been updated.  The alloc bits were set (and the valid
	 * bits cleared) when the media was allocated.
	 *
	 * This is done in two stages becuase the bulkfree code can race
	 * the gap between allocation and data population.  Both masks must
	 * be set before a bcmp/dedup operation is able to use the block.
	 */
	mask = hammer2_dedup_mask(dio, chain->bref.data_off, chain->bytes);
	hammer2_mtx_ex(&dio->lock);
	dio->dedup_valid |= mask; /* DragonFly uses atomic_set_64 */
	hammer2_mtx_unlock(&dio->lock);
}

static hammer2_off_t
hammer2_dedup_lookup(hammer2_dev_t *hmp, char **datap, int pblksize,
    uint64_t *crcp, u32 *markp)	/* XXX Linux: crcp, markp */
{
	hammer2_dedup_t *dedup;
	hammer2_io_t *dio;
	hammer2_off_t off;
	const uint8_t *marks = smp_load_acquire(&hmp->heur_mark); /* Linux */
	char *data, *dtmp;
	uint64_t crc, mask;
	int i;

	if (hammer2_dedup_enable == 0)
		return (0);
	data = *datap;
	if (data == NULL)
		return (0);
	*markp = hammer2_dedup_mark(data, pblksize);	/* Linux */
	if (marks == NULL || READ_ONCE(marks[*markp >> 8]) != (uint8_t)*markp)
		return (0);

	/*
	 * XXX use the built-in crc (the dedup lookup sequencing
	 * needs to be fixed so the check code is already present
	 * when dedup_lookup is called)
	 */
	crc = *crcp ? *crcp : XXH64(data, pblksize, XXH_HAMMER2_SEED);
	dedup = &hmp->heur_dedup[crc & (HAMMER2_DEDUP_HEUR_MASK & ~3)];

	for (i = 0; i < 4; ++i) {
		off = dedup[i].data_off;
		cpu_ccfence();
		if (dedup[i].data_crc != crc)
			continue;
		if ((1 << (int)(off & HAMMER2_OFF_MASK_RADIX)) != pblksize)
			continue;
		dio = hammer2_io_getquick(hmp, off, pblksize);
		if (dio) {
			dtmp = hammer2_io_data(dio, off),
			mask = hammer2_dedup_mask(dio, off, pblksize);
			hammer2_mtx_assert_unlocked(&dio->lock);
			hammer2_mtx_ex(&dio->lock);
			if ((dio->dedup_alloc & mask) == mask &&
			    (dio->dedup_valid & mask) == mask &&
			    hammer2_same(data, dtmp, pblksize)) {	/* Linux */
				hammer2_mtx_unlock(&dio->lock);
				hammer2_io_putblk(&dio);
				*datap = NULL;
				*crcp = crc;	/* Linux */
				dedup[i].ticks = getticks();
				return (off);
			}
			hammer2_mtx_unlock(&dio->lock);
			hammer2_io_putblk(&dio);
		}
	}
	return (0);
}

/*
 * Linux: the debug build's count of blocks filled for a sub-block write,
 * and of those that had to read the block through the quorum because the
 * page cache lacked a slot (script/cluster-sync.sh, cluster-quorum.sh).
 */
#if defined(HAMMER2_LOCKDEBUG)
static unsigned int hammer2_xop_fills, hammer2_xop_fill_reads;
module_param_named(xop_fills, hammer2_xop_fills, uint, 0444);
module_param_named(xop_fill_reads, hammer2_xop_fill_reads, uint, 0444);
#define HAMMER2_FILL_COUNT(v)	__atomic_fetch_add(&(v), 1, __ATOMIC_RELAXED)
#else
#define HAMMER2_FILL_COUNT(v)	((void)0)
#endif

/*
 * Linux: read the block at lbase through the quorum into buf, a hole as
 * zeros.  The fill's read, with the file's order held for write by the
 * caller, so no ordered XOP on the file runs beside it and an EDEADLK is
 * a disagreement on media.  No inode lock is taken: the caller holds the
 * order, which comes after ip->lock, and the strategy XOPs run without
 * one.  Returns a HAMMER2_ERROR_ code.
 */
static int
hammer2_strategy_fill_read(hammer2_inode_t *ip, hammer2_key_t lbase,
    char *buf)
{
	hammer2_xop_strategy_t *xop;
	hammer2_chain_t *focus;
	hammer2_key_t base;
	const char *src;
	char *tmp = NULL;
	size_t dsize, len;
	int error;

	xop = hammer2_xop_alloc(ip, HAMMER2_XOP_STRATEGY);
	xop->lbase = lbase;
	hammer2_xop_start(&xop->head, &hammer2_strategy_read_desc);
	error = hammer2_xop_collect(&xop->head, 0);
	if (error == HAMMER2_ERROR_ENOENT) {
		memset(buf, 0, HAMMER2_PBUFSIZE);
		error = 0;
	} else if (error == 0) {
		focus = xop->head.cluster.focus;
		if (hammer2_strategy_decode(focus,
		    hammer2_xop_gdata(&xop->head)->buf, buf, &base, &src,
		    &dsize, &tmp) != 0 || base != lbase) {
			error = HAMMER2_ERROR_EIO;
		} else {
			len = min_t(size_t, dsize, HAMMER2_PBUFSIZE);
			if (src != buf)
				memcpy(buf, src, len);
			memset(buf + len, 0, HAMMER2_PBUFSIZE - len);
		}
		hammer2_xop_pdata(&xop->head);
		if (tmp)
			hfree(tmp, M_HAMMER2, HAMMER2_PBUFSIZE);
	}
	hammer2_xop_retire(&xop->head, HAMMER2_XOPMASK_VOP);
	return (error);
}

/*
 * Linux: the block a write whose folio is smaller than the block sends,
 * built once in the frontend and handed to every element (xop->block),
 * as upstream's buffer is.  Each element once assembled its own from its
 * own chain, so a SLAVE behind its master kept its stale bytes under the
 * master's new tid, and a block cached before its masters came to
 * disagree went out as two contents under one tid.
 *
 * Every page slot of the block below i_size is taken from the page cache:
 * the folio and the siblings hammer2_writepages() gathered, under
 * writeback and stable, and any other uptodate folio, referenced without
 * its lock.  A folio under writeback is sampled around the copy, as the
 * assembly sampled the folio and its siblings: a change there is a writer
 * the stable wait missed.  A clean folio copied unlocked may change under
 * the copy, and that writer dirties it and writes it again, so it is not
 * counted.  When a slot below i_size has no uptodate folio the block is
 * read through the quorum first, so a block the masters disagree on fails
 * the writeback with EIO rather than taking one master's bytes; a block
 * the page cache holds whole is written as it is, which heals such a
 * block with the writer's bytes, as a whole-block folio does.  The rest
 * is zeros.  The caller holds the file's order for write across this and
 * the write XOP.
 * Returns a HAMMER2_ERROR_ code.
 */
int
hammer2_strategy_fill(hammer2_inode_t *ip, struct folio *folio,
    hammer2_key_t lbase, char *buf)
{
	struct address_space *mapping = folio->mapping;
	struct folio *slot[HAMMER2_PBUFSIZE >> PAGE_SHIFT];
	struct folio *f;
	loff_t isize = i_size_read(mapping->host);
	size_t end, off;
	uint64_t before = 0;
	int n = 0, i, error = 0;
	bool missing = false, wb;

	end = isize > (loff_t)lbase ?
	    min_t(loff_t, isize - lbase, HAMMER2_PBUFSIZE) : 0;
	for (off = 0; off < end; ) {
		f = filemap_get_folio(mapping, (lbase + off) >> PAGE_SHIFT);
		if (!IS_ERR(f) && folio_test_uptodate(f) &&
		    f->mapping == mapping && folio_pos(f) >= (loff_t)lbase &&
		    folio_pos(f) + folio_size(f) <= (loff_t)lbase +
		    HAMMER2_PBUFSIZE) {
			off = folio_pos(f) + folio_size(f) - lbase;
			slot[n++] = f;
			continue;
		}
		if (!IS_ERR(f))
			folio_put(f);
		missing = true;
		off += PAGE_SIZE;
	}
	HAMMER2_FILL_COUNT(hammer2_xop_fills);
	pr_debug("hammer2: block %llx filled around %zu bytes at %llx from %d cached folios%s\n",
	    (unsigned long long)lbase, folio_size(folio),
	    (unsigned long long)folio_pos(folio), n,
	    missing ? " and the quorum" : "");
	if (missing) {
		HAMMER2_FILL_COUNT(hammer2_xop_fill_reads);
		error = hammer2_strategy_fill_read(ip, lbase, buf);
	}
	for (i = 0; i < n; i++) {
		f = slot[i];
		if (error == 0) {
			wb = folio_test_writeback(f);
			if (wb)
				before = hammer2_folio_sample(folio_address(f),
				    folio_size(f));
			memcpy_from_folio(buf + (folio_pos(f) - lbase), f, 0,
			    folio_size(f));
			if (wb)
				hammer2_folio_sampled(before, folio_address(f),
				    folio_size(f));
		}
		folio_put(f);
	}
	/*
	 * Whatever lies past the end of the file, as read_folio zeroes it,
	 * from the smaller of the two sizes: a file that grew since the walk
	 * (an ftruncate up, an extending write) has slots between them that
	 * were neither copied nor zeroed and hold the media's bytes past the
	 * old end, which hammer2_zero_tail() says may be stale.
	 */
	isize = min_t(loff_t, isize, i_size_read(mapping->host));
	if (error == 0 && isize < (loff_t)lbase + HAMMER2_PBUFSIZE) {
		off = isize > (loff_t)lbase ? isize - lbase : 0;
		memset(buf + off, 0, HAMMER2_PBUFSIZE - off);
	}
	return (error);
}

/*
 * The write half of the strategy XOP, upstream's body with the buffer
 * replaced by a folio the way the read half was.  The caller is what the
 * BSD ports' hammer2_strategy_write() is: it marks the inode DIRTYDATA,
 * enters a BUFCACHE transaction, allocates a MODIFYING|STRATEGY xop with
 * the folio and its position, and starts this; the transaction is closed
 * here, as upstream closes it.
 *
 * XXX Linux: the core writes a whole logical block, and the folio is
 * usually one, the write entry allocating it at HAMMER2_PBUFRADIX order
 * with the mapping's retrying mask before the page cache is asked.
 * When that fails, or a read left a smaller folio in the block,
 * hammer2_writepages() fills the block once from the page cache, or
 * through the quorum where a slot is not cached, and every element
 * writes that (hammer2_strategy_fill()).  hammer2_writepages() starts
 * this one folio per XOP and reads back what it fed the mapping's
 * error.
 */
void
hammer2_xop_strategy_write(hammer2_xop_t *arg, void *scratch __maybe_unused,
    int clindex)
{
	hammer2_xop_strategy_t *xop = &arg->xop_strategy;
	hammer2_chain_t *parent;
	hammer2_inode_t *ip = xop->head.ip1; /* retained by ref */
	hammer2_key_t lbase = xop->lbase;
	struct folio *folio = xop->folio;	/* XXX Linux: was struct buf *bp */
	char *bio_data;
	unsigned int i;	/* Linux */
	int whole = 0;	/* Linux: the core is reading the folio itself */
	bool direct = false;	/* Linux: and may write it from there */
	struct hammer2_direct d = { .sum = xop->sum, .cur = xop->cur };	/* Linux */
	uint64_t before = 0;	/* Linux: the folio's hash around the read */
	int error, pblksize, comp_size;
	int comp_algo = READ_ONCE(ip->meta.comp_algo);	/* Linux: once */
	char *comp_buffer;

	hammer2_calc_logical(ip, lbase, &lbase, NULL);
	pblksize = xop->pblksize;
	if (xop->block) {	/* Linux */
		/*
		 * The block hammer2_writepages() filled once for every
		 * element (hammer2_strategy_fill()).
		 */
		bio_data = xop->block;
	} else {
		/*
		 * Linux: a folio that holds the whole block is handed to the
		 * core as it is.  The core reads the buffer and never
		 * writes it (the compressor, the check code, the dedup
		 * probe and the copy into the device buffer all take it
		 * as a source), the folio is under writeback and locked
		 * against truncation, and it is permanently mapped, so
		 * folio_address() is the pointer the BSD ports get from
		 * bp->b_data.  The copy into scratch was one of two full
		 * copies per block on the write path, a sixth of a sync's
		 * samples on the release kernel, and bought nothing.
		 */
		bio_data = folio_address(folio) +
		    (xop->lbase - folio_pos(folio));
		whole = 1;
		/* the only element, so the completion below is reached */
		direct = xop->head.chk_mask == 1U << clindex &&
		    folio_size(folio) >= HAMMER2_PBUFSIZE;
		d.whole = xop->waited || !hammer2_inode_pieces(ip);
		d.parts = xop->parts;
	}
	if (whole)
		before = hammer2_folio_sample(bio_data, pblksize);
	if (xop->comp && xop->comp->done && pblksize == HAMMER2_PBUFSIZE) {
		comp_algo = xop->comp->algo;	/* Linux */
		comp_size = xop->comp->size;
		comp_buffer = xop->comp->buf;
		xop->comp->buf = NULL;
	} else {
		comp_size = hammer2_compress_block(ip, lbase, bio_data,
		    pblksize, comp_algo, &comp_buffer,
		    !xop->waited ? 0 : xop->block ? ~0U : xop->parts,
		    xop->cur && xop->cur->spare);
	}
	parent = hammer2_inode_chain(ip, clindex, HAMMER2_RESOLVE_ALWAYS);
	if (parent == NULL) {
		/*
		 * Linux: the element left the cluster after
		 * hammer2_xop_start() chose it.  Its reply is an error, and
		 * the folio is still completed below by whichever element
		 * is last.
		 */
		hammer2_xop_feed(&xop->head, NULL, clindex, HAMMER2_ERROR_EIO);
		goto done;
	}
	if (parent->error) {	/* XXX Linux: unread, it has no data to follow */
		hammer2_xop_feed(&xop->head, NULL, clindex, parent->error);
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		goto done;
	}
	folio = NULL; /* safety, illegal to access after unlock */

	/*
	 * Linux: a folio handed to the core must not change while the core
	 * reads it.  The mapping's stable-writes flag is what holds writers
	 * off, but the flag only supplies the wait to the paths that call
	 * folio_wait_stable(), and one path that reaches a file folio did
	 * not.  Rather than trust that the set of paths is complete, the
	 * block is sampled before the core reads it and again after, and a
	 * difference is counted.  The counter is exported read-only, so a
	 * run reads whether the rule held instead of arguing that it must
	 * have.
	 *
	 * Two xxh64 per block, so this is for the debug kernel, which is
	 * where the gates that would read it already run
	 * (HAMMER2_FOLIO_SAMPLE).
	 */
#ifdef CONFIG_LOCKDEP
	/* Linux: see the tid drawn in hammer2_xop_start_except() */
	WARN_ONCE(xop->head.mtid < ip->order_tid,
	    "hammer2: inode %016llx ordered at %016llx takes a block at %016llx\n",
	    (unsigned long long)ip->meta.inum,
	    (unsigned long long)ip->order_tid,
	    (unsigned long long)xop->head.mtid);
#endif
	hammer2_write_file_core(bio_data, ip, &parent, lbase, IO_ASYNC,
	    pblksize, xop->head.mtid, &error, comp_algo, comp_buffer,
	    comp_size, direct ? &d : NULL);
	if (whole)
		hammer2_folio_sampled(before, bio_data, pblksize);
	if (parent) {
		hammer2_chain_unlock(parent);
		hammer2_chain_drop(parent);
		parent = NULL; /* safety */
	}
	hammer2_xop_feed(&xop->head, NULL, clindex, error);
done:
	if (comp_buffer)
		hfree(comp_buffer, M_HAMMER2,
		    HAMMER2_COMPBUFSIZE(pblksize));	/* Linux */
	/*
	 * XXX Linux: the folio is completed by the last cluster element with
	 * a chain, after every element has written it.  The completion below
	 * runs in the backend, once per element, and upstream lets the first
	 * element whose collect is not EINPROGRESS complete it and the others
	 * return unwritten behind its finished flag.  Upstream's elements run
	 * in parallel and the skip is a race they usually win; here they run
	 * in order on one thread and the skip is every time, and a skipped
	 * slave is not caught up later: the inode XOPs ran on it with the
	 * same transaction id, so its sync thread finds the inode current and
	 * never compares the data.  Holding writeback across all the elements
	 * keeps the folio stable for each of them.
	 */
	if (xop->head.chk_mask >> (clindex + 1))
		return;		/* hammer2_xop_start() runs a later element */
	error = hammer2_xop_collect(&xop->head, HAMMER2_XOP_COLLECT_NOWAIT);
	/*
	 * Every element has replied, so a quorum still in progress is one
	 * whose missing master is not in this cluster at all, and waiting
	 * would leave the folio under writeback for good.
	 */
	if (error == HAMMER2_ERROR_EINPROGRESS)
		error = HAMMER2_ERROR_EIO;

	if (d.wr && xop->cur)	/* Linux */
		d.wr->bio.bi_opf |= xop->cur->opf;
	folio = xop->folio; /* now owned by us */
	/*
	 * Linux: an fsync that waited for this folio alone stamps the inode
	 * past its block; the queueing waits for hammer2_writepages()'s end.
	 */
	atomic_set_int(&ip->flags, HAMMER2_INODE_MODIFIED);
	if (error == HAMMER2_ERROR_ENOENT || error == 0) {
		/*
		 * Linux: for hammer2_getattr().  After the block is in the
		 * tree, so a flush that takes the bytes back has written it,
		 * and ahead of the end of writeback, so a stat that no
		 * longer finds the folio tagged finds the bytes here.
		 */
		atomic64_add(pblksize, &ip->wb_bytes);
		hammer2_write_end(folio, xop->lbase, d.wr);	/* XXX Linux: bufdone(bp) */
	} else {
		hprintf("error %08x at lbase %016llx\n",
		    error, (long long)xop->lbase);
		/*
		 * XXX Linux: was BIO_ERROR with b_error = EIO.  The kernel
		 * keeps ENOSPC distinct from EIO in writeback errors, and
		 * fsync(2) on a volume that ran out of space during
		 * writeback reports it as ext4 and iomap do.
		 */
		hammer2_page_lost(folio->mapping,
		    hammer2_vfs_errno(hammer2_error_to_errno(error)));
		hammer2_write_end(folio, xop->lbase, d.wr);
	}
	for (i = 0; xop->siblings && i < folio_batch_count(xop->siblings); i++)
		folio_end_writeback(xop->siblings->folios[i]);	/* Linux */

	hammer2_trans_assert_strategy(ip->pmp);
	hammer2_trans_done(ip->pmp, HAMMER2_TRANS_BUFCACHE);
}
