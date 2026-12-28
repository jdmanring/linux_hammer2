/* SPDX-License-Identifier: BSD-3-Clause */
/*-
 * Copyright (c) 2026 James Manring <james_manring@yahoo.com>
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


#ifndef _FS_HAMMER2_XXHASH_H_
#define _FS_HAMMER2_XXHASH_H_

/*
 * The kernel's own xxHash, not the vendored copy the BSD ports carry.
 * H0's vendored-library audit found DragonFly's xxHash stock, so the
 * substitution is safe while both remain so, and test/xxh64-vectors.c is
 * what measures that: it checks the reference digests under HAMMER2's own
 * seed, which is "MattDlln" in ASCII.
 *
 * The BSD ports include "xxhash/xxhash.h" here and get XXH64 as a
 * function; Linux spells it xxh64 and takes the same three arguments in
 * the same order, so the core's call sites are unchanged.  They reach it
 * through hammer2_xxh64(), which has a second form for a whole block.
 */
/* Linux */
#include <linux/xxhash.h>
#ifdef CONFIG_X86_64
#include <asm/cpufeature.h>
#include <asm/fpu/api.h>
#include <linux/jump_label.h>
#endif

#define XXH_HAMMER2_SEED	0x4d617474446c6c6eLLU

#define XXH64(input, length, seed)	hammer2_xxh64((input), (length), (seed))

#define HAMMER2_XXH_P1	0x9e3779b185ebca87ULL
#define HAMMER2_XXH_P2	0xc2b2ae3d27d4eb4fULL
#define HAMMER2_XXH_P3	0x165667b19e3779f9ULL
#define HAMMER2_XXH_P4	0x85ebca77c2b2ae63ULL

static __always_inline uint64_t
hammer2_xxh64_round(uint64_t acc, uint64_t v)
{
	return (rol64(acc + v * HAMMER2_XXH_P2, 31) * HAMMER2_XXH_P1);
}

static __always_inline uint64_t
hammer2_xxh64_merge(uint64_t h, uint64_t v)
{
	return ((h ^ hammer2_xxh64_round(0, v)) * HAMMER2_XXH_P1 +
	    HAMMER2_XXH_P4);
}

static inline uint64_t
hammer2_xxh64_end(uint64_t v1, uint64_t v2, uint64_t v3, uint64_t v4,
    size_t bytes)
{
	uint64_t h;

	h = rol64(v1, 1) + rol64(v2, 7) + rol64(v3, 12) + rol64(v4, 18);
	h = hammer2_xxh64_merge(h, v1);
	h = hammer2_xxh64_merge(h, v2);
	h = hammer2_xxh64_merge(h, v3);
	h = hammer2_xxh64_merge(h, v4);
	h += bytes;
	h = (h ^ (h >> 33)) * HAMMER2_XXH_P2;
	h = (h ^ (h >> 29)) * HAMMER2_XXH_P3;
	return (h ^ (h >> 32));
}

/*
 * Linux: the four sums of XXH64 are independent and fit one 256-bit
 * register.  hammer2_xxh64_pick() times that form against the kernel's when
 * the module loads and sets the key where it is right and faster, since it
 * depends on how fast the processor multiplies 64-bit lanes.  A run shorter
 * than HAMMER2_XXH_VEC_MIN gains less than the vector registers cost to save.
 */
#define HAMMER2_XXH_VEC_MIN	16384

#ifdef CONFIG_X86_64
DECLARE_STATIC_KEY_FALSE(hammer2_xxh64_vec);
void hammer2_xxh64_pick(void);
uint64_t hammer2_xxh64_one(void *, const void *, size_t, uint64_t);

static __always_inline bool
hammer2_xxh64_usevec(size_t bytes)
{
	return (static_branch_likely(&hammer2_xxh64_vec) &&
	    bytes >= HAMMER2_XXH_VEC_MIN && (bytes & 127) == 0 &&
	    irq_fpu_usable());
}
#else
#define hammer2_xxh64_pick()			do { } while (0)
#define hammer2_xxh64_usevec(bytes)		false
#define hammer2_xxh64_one(dst, src, bytes, seed)	0
#endif

static inline uint64_t
hammer2_xxh64(const void *src, size_t bytes, uint64_t seed)
{
	if (hammer2_xxh64_usevec(bytes))
		return (hammer2_xxh64_one(NULL, src, bytes, seed));
	return (xxh64(src, bytes, seed));
}

/*
 * Linux: copy one word and hash it as it was stored.  On x86 the store goes
 * to memory past the cache, so the line it lands on is not read first; the
 * caller ends its run of them with wmb(), since such stores are not ordered
 * with the ones after them.
 */
static __always_inline uint64_t
hammer2_xxh64_word(uint64_t acc, uint64_t *dst, const uint64_t *src)
{
	uint64_t w = READ_ONCE(*src);

#ifdef CONFIG_X86_64
	asm volatile("movnti %1, %0" : "=m" (*dst) : "r" (w));
#else
	*dst = w;
#endif
	return (hammer2_xxh64_round(acc, le64_to_cpu((__force __le64)w)));
}

/*
 * Linux: copy bytes from src to dst and return XXH64() of what was copied,
 * in one pass over the source.  bytes is a multiple of 32 and not 0, which
 * leaves the algorithm no tail.  The kernel's library has the streaming form
 * xxh64_update(), which reads its input and copies nothing.
 */
static inline uint64_t
hammer2_xxh64_copy(void *dst, const void *src, size_t bytes, uint64_t seed)
{
	const uint64_t *s = src, *e = src + bytes;
	uint64_t *d = dst;
	uint64_t v1 = seed + HAMMER2_XXH_P1 + HAMMER2_XXH_P2;
	uint64_t v2 = seed + HAMMER2_XXH_P2;
	uint64_t v3 = seed;
	uint64_t v4 = seed - HAMMER2_XXH_P1;

	if (hammer2_xxh64_usevec(bytes))
		return (hammer2_xxh64_one(dst, src, bytes, seed));
	for (; s < e; s += 4, d += 4) {
		v1 = hammer2_xxh64_word(v1, &d[0], &s[0]);
		v2 = hammer2_xxh64_word(v2, &d[1], &s[1]);
		v3 = hammer2_xxh64_word(v3, &d[2], &s[2]);
		v4 = hammer2_xxh64_word(v4, &d[3], &s[3]);
	}
	wmb();	/* the stores of hammer2_xxh64_word() */

	return (hammer2_xxh64_end(v1, v2, v3, v4, bytes));
}

/*
 * Linux: XXH64() of HAMMER2_XXH_LANES runs of bytes side by side.  One run
 * is a chain of multiplications, each waiting for the one before, so one
 * core checks a block at the multiplier's latency and leaves most of it
 * idle.  A 512-bit register holds the four sums of two runs.  bytes is a
 * multiple of 64 and not 0.  In the manner of lib/raid6/avx512.c: the
 * kernel's own code uses no vector register, so none is named as changed.
 */
#define HAMMER2_XXH_LANES	8
#define HAMMER2_XXH_LANES_MIN	5	/* fewer runs cost less one by one */

static inline bool
hammer2_xxh64_wide(void)
{
#ifdef CONFIG_X86_64
	return (boot_cpu_has(X86_FEATURE_AVX512F) &&
	    boot_cpu_has(X86_FEATURE_AVX512DQ) &&
	    boot_cpu_has(X86_FEATURE_AVX512VL) &&
	    cpu_has_xfeatures(XFEATURE_MASK_FPSSE | XFEATURE_MASK_YMM |
	    XFEATURE_MASK_AVX512, NULL));
#else
	return (false);
#endif
}

#ifdef CONFIG_X86_64
/*
 * Linux: two runs' next 64 bytes into the register of their sums.  The load
 * is part of the multiplication, and the halves are paired after it: the
 * first 32 bytes of both runs in zmm7, the second in zmm4.
 */
#define HAMMER2_XXH_SUM(z, x)						\
	    "vpaddq %%zmm" #x ", %%zmm" #z ", %%zmm" #z "\n\t"		\
	    "vprolq $31, %%zmm" #z ", %%zmm" #z "\n\t"			\
	    "vpmullq %%zmm5, %%zmm" #z ", %%zmm" #z "\n\t"
#define HAMMER2_XXH_ROUND(z, a, b)					\
	asm volatile("vpmullq %0, %%zmm6, %%zmm4\n\t"			\
	    "vpmullq %1, %%zmm6, %%zmm8\n\t"				\
	    "vinserti64x4 $1, %%ymm8, %%zmm4, %%zmm7\n\t"		\
	    "vshufi64x2 $0xee, %%zmm8, %%zmm4, %%zmm4\n\t"		\
	    HAMMER2_XXH_SUM(z, 7) HAMMER2_XXH_SUM(z, 4)			\
	    : : "m" (*(const uint8_t (*)[64])(a)),			\
	    "m" (*(const uint8_t (*)[64])(b)))

/*
 * Linux: the same for a processor with AVX2 alone, four runs at a time, each
 * in a register of its own.  AVX2 has no 64-bit multiplication: it is made of
 * three of 32 bits (ymm12 and ymm13 hold the primes, ymm14 and ymm15 their
 * upper halves).  More instructions than one run after the other, and less
 * than half the time, since four chains overlap.
 */
#define HAMMER2_XXH_MUL2(x, lo, hi)					\
	    "vpsrlq $32, %%ymm" #x ", %%ymm9\n\t"			\
	    "vpmuludq %%ymm" #lo ", %%ymm9, %%ymm9\n\t"			\
	    "vpmuludq %%ymm" #hi ", %%ymm" #x ", %%ymm10\n\t"		\
	    "vpmuludq %%ymm" #lo ", %%ymm" #x ", %%ymm" #x "\n\t"	\
	    "vpaddq %%ymm10, %%ymm9, %%ymm9\n\t"			\
	    "vpsllq $32, %%ymm9, %%ymm9\n\t"				\
	    "vpaddq %%ymm9, %%ymm" #x ", %%ymm" #x "\n\t"
#define HAMMER2_XXH_ROUND2(z, a)					\
	asm volatile("vmovdqu %0, %%ymm8\n\t"				\
	    HAMMER2_XXH_MUL2(8, 13, 15)					\
	    "vpaddq %%ymm8, %%ymm" #z ", %%ymm" #z "\n\t"		\
	    "vpsrlq $33, %%ymm" #z ", %%ymm9\n\t"			\
	    "vpsllq $31, %%ymm" #z ", %%ymm" #z "\n\t"			\
	    "vpor %%ymm9, %%ymm" #z ", %%ymm" #z "\n\t"			\
	    HAMMER2_XXH_MUL2(z, 12, 14)					\
	    : : "m" (*(const uint8_t (*)[32])(a)))

static inline void
hammer2_xxh64_lanes2(const uint8_t *const *p, size_t bytes, uint64_t seed,
    uint64_t *out)
{
	const uint64_t init[4] = { seed + HAMMER2_XXH_P1 + HAMMER2_XXH_P2,
	    seed + HAMMER2_XXH_P2, seed, seed - HAMMER2_XXH_P1 };
	const uint64_t p1 = HAMMER2_XXH_P1, p2 = HAMMER2_XXH_P2;
	uint64_t v[4][4];
	size_t o;
	int i;

	kernel_fpu_begin();
	asm volatile("vpbroadcastq %0, %%ymm12\n\t"
	    "vpbroadcastq %1, %%ymm13\n\t"
	    "vpsrlq $32, %%ymm12, %%ymm14\n\t"
	    "vpsrlq $32, %%ymm13, %%ymm15\n\t"
	    "vmovdqu %2, %%ymm0\n\t"
	    "vmovdqa %%ymm0, %%ymm1\n\t"
	    "vmovdqa %%ymm0, %%ymm2\n\t"
	    "vmovdqa %%ymm0, %%ymm3"
	    : : "m" (p1), "m" (p2), "m" (init));
	for (o = 0; o < bytes; o += 32) {
		HAMMER2_XXH_ROUND2(0, p[0] + o);
		HAMMER2_XXH_ROUND2(1, p[1] + o);
		HAMMER2_XXH_ROUND2(2, p[2] + o);
		HAMMER2_XXH_ROUND2(3, p[3] + o);
	}
	asm volatile("vmovdqu %%ymm0, 0(%1)\n\t"
	    "vmovdqu %%ymm1, 32(%1)\n\t"
	    "vmovdqu %%ymm2, 64(%1)\n\t"
	    "vmovdqu %%ymm3, 96(%1)"
	    : "=m" (v) : "r" (v));
	kernel_fpu_end();
	for (i = 0; i < 4; i++)
		out[i] = hammer2_xxh64_end(v[i][0], v[i][1], v[i][2],
		    v[i][3], bytes);
}

static inline void
hammer2_xxh64_lanes(const void *const *run, size_t bytes, uint64_t seed,
    uint64_t *out)
{
	const uint8_t *const *p = (const uint8_t *const *)run;
	const uint64_t init[4] = { seed + HAMMER2_XXH_P1 + HAMMER2_XXH_P2,
	    seed + HAMMER2_XXH_P2, seed, seed - HAMMER2_XXH_P1 };
	const uint64_t p1 = HAMMER2_XXH_P1, p2 = HAMMER2_XXH_P2;
	uint64_t v[HAMMER2_XXH_LANES][4];
	size_t o;
	int i;

	if (!hammer2_xxh64_wide()) {
		hammer2_xxh64_lanes2(p, bytes, seed, out);
		hammer2_xxh64_lanes2(p + 4, bytes, seed, out + 4);
		return;
	}
	kernel_fpu_begin();
	asm volatile("vpbroadcastq %0, %%zmm5\n\t"
	    "vpbroadcastq %1, %%zmm6\n\t"
	    "vbroadcasti64x4 %2, %%zmm0\n\t"
	    "vmovdqa64 %%zmm0, %%zmm1\n\t"
	    "vmovdqa64 %%zmm0, %%zmm2\n\t"
	    "vmovdqa64 %%zmm0, %%zmm3"
	    : : "m" (p1), "m" (p2), "m" (init));
	for (o = 0; o < bytes; o += 64) {
		HAMMER2_XXH_ROUND(0, p[0] + o, p[1] + o);
		HAMMER2_XXH_ROUND(1, p[2] + o, p[3] + o);
		HAMMER2_XXH_ROUND(2, p[4] + o, p[5] + o);
		HAMMER2_XXH_ROUND(3, p[6] + o, p[7] + o);
	}
	asm volatile("vmovdqu64 %%zmm0, 0(%1)\n\t"
	    "vmovdqu64 %%zmm1, 64(%1)\n\t"
	    "vmovdqu64 %%zmm2, 128(%1)\n\t"
	    "vmovdqu64 %%zmm3, 192(%1)"
	    : "=m" (v) : "r" (v));
	kernel_fpu_end();
	for (i = 0; i < HAMMER2_XXH_LANES; i++)
		out[i] = hammer2_xxh64_end(v[i][0], v[i][1], v[i][2],
		    v[i][3], bytes);
}
#else
static inline void
hammer2_xxh64_lanes(const void *const *run, size_t bytes, uint64_t seed,
    uint64_t *out)
{
	int i;

	for (i = 0; i < HAMMER2_XXH_LANES; i++)
		out[i] = XXH64(run[i], bytes, seed);
}
#endif

#endif /* !_FS_HAMMER2_XXHASH_H_ */
