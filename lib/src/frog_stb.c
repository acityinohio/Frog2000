/* SPDX-License-Identifier: MIT
 *
 * frog_stb.c: compiles the vendored stb_image (third_party/stb, public
 * domain / MIT, Sean Barrett) with the libfrog configuration of
 * frog_stb.h.  The diagnostics silenced here are stb's own.
 */
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-but-set-variable"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wtype-limits"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STB_IMAGE_IMPLEMENTATION
#include "frog_stb.h"
#pragma GCC diagnostic pop

/* The counting allocator (frog_stb.h).  A 16-byte header in front of each
 * block holds its size and keeps the caller's malloc alignment. */
#define STB_HDR 16u

static size_t stb_live;      /* stb bytes live, headers included */
static size_t stb_base;      /* bytes the armed caller holds besides */
static size_t stb_peak;
static size_t stb_max_block = (size_t)-1;
static size_t stb_max_live = (size_t)-1;
static int stb_refused;

static int stb_admit(size_t n)
{
	size_t want;

	if (n > stb_max_block || n > (size_t)-1 - STB_HDR) {
		stb_refused = 1;
		return 0;
	}
	want = stb_base + stb_live + n + STB_HDR;
	if (want < stb_live || want > stb_max_live) {
		stb_refused = 1;
		return 0;
	}
	if (want > stb_peak)
		stb_peak = want;
	return 1;
}

void *frog_stb_malloc(size_t n)
{
	unsigned char *p;

	if (!stb_admit(n))
		return NULL;
	p = malloc(n + STB_HDR);
	if (!p)
		return NULL;
	memcpy(p, &n, sizeof(n));
	stb_live += n + STB_HDR;
	return p + STB_HDR;
}

void *frog_stb_realloc(void *ptr, size_t n)
{
	unsigned char *p, *q;
	size_t old;

	if (!ptr)
		return frog_stb_malloc(n);
	p = (unsigned char *)ptr - STB_HDR;
	memcpy(&old, p, sizeof(old));
	/* Counted as a new block next to the old one: the NOMMU allocator
	 * (nommu_new) moves every growing block. */
	if (!stb_admit(n))
		return NULL;
	q = realloc(p, n + STB_HDR);
	if (!q)
		return NULL;
	memcpy(q, &n, sizeof(n));
	stb_live = stb_live - old + n;
	return q + STB_HDR;
}

void frog_stb_free(void *ptr)
{
	unsigned char *p;
	size_t n;

	if (!ptr)
		return;
	p = (unsigned char *)ptr - STB_HDR;
	memcpy(&n, p, sizeof(n));
	stb_live -= n + STB_HDR;
	free(p);
}

void frog_stb_budget_arm(size_t max_block, size_t max_live, size_t base)
{
	stb_max_block = max_block;
	stb_max_live = max_live;
	stb_base = base;
	stb_peak = base + stb_live;
	stb_refused = 0;
}

int frog_stb_budget_disarm(void)
{
	int r = stb_refused;

	stb_max_block = (size_t)-1;
	stb_max_live = (size_t)-1;
	stb_base = 0;
	stb_refused = 0;
	return r;
}

size_t frog_stb_budget_peak(void)
{
	return stb_peak;
}

int frog_inflate_raw(const void *in, size_t in_len, void *out, size_t out_len)
{
	if (in_len > (size_t)INT_MAX || out_len > (size_t)INT_MAX)
		return -1;
	return stbi_zlib_decode_noheader_buffer((char *)out, (int)out_len, (const char *)in,
						(int)in_len);
}
