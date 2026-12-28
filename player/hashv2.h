/* SPDX-License-Identifier: MIT
 *
 * hashv2.h: the frogbench output oracle (frogbench.c hash_v2), shared by
 * the player's bench mode and its FROG_HOST per-frame hash log.  Two
 * independent 32-bit multiply-xor lanes over 32-bit words, trailing bytes
 * folded in one at a time.  Must stay bit-identical to frogbench.c.
 */
#ifndef FROG_HASHV2_H
#define FROG_HASHV2_H

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define FROG_HASHV2_BASIS 1469598103934665603ULL

static inline uint64_t frog_hash_v2(uint64_t h, const void *p, size_t n)
{
	uint32_t a = (uint32_t)(h >> 32), b = (uint32_t)h;
	const uint8_t *q = p;

	for (; n >= 4; n -= 4, q += 4) {
		uint32_t w;

		memcpy(&w, q, 4);
		a = (a ^ w) * 0x01000193u;
		b = (b ^ w) * 0x5bd1e995u;
	}
	while (n--) {
		a = (a ^ *q) * 0x01000193u;
		b = (b ^ *q++) * 0x5bd1e995u;
	}
	return ((uint64_t)a << 32) | b;
}

#endif
