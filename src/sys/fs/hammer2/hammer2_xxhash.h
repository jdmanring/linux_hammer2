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
 * the same order, so the core's call sites are unchanged.
 */
/* Linux */
#include <linux/xxhash.h>

#define XXH_HAMMER2_SEED	0x4d617474446c6c6eLLU

#define XXH64(input, length, seed)	xxh64((input), (length), (seed))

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
	uint64_t h;

	for (; s < e; s += 4, d += 4) {
		v1 = hammer2_xxh64_word(v1, &d[0], &s[0]);
		v2 = hammer2_xxh64_word(v2, &d[1], &s[1]);
		v3 = hammer2_xxh64_word(v3, &d[2], &s[2]);
		v4 = hammer2_xxh64_word(v4, &d[3], &s[3]);
	}
	wmb();	/* the stores of hammer2_xxh64_word() */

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

#endif /* !_FS_HAMMER2_XXHASH_H_ */
