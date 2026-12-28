/* SPDX-License-Identifier: MIT
 *
 * frog_stb.h (private): the one stb_image configuration used by libfrog.
 * PNG and JPEG only, no stdio, no HDR, no thread-local state (a static-PIE
 * TLS access would need rdhwr, which traps on the HC15xx), no SIMD (the
 * host and the device decode bit for bit the same), no asserts.
 * The implementation is compiled once, in frog_stb.c.
 */
#ifndef FROG_STB_H
#define FROG_STB_H

#include <stddef.h>

#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_SIMD
#define STBI_ASSERT(x) ((void)0)

/* Every stb_image allocation goes through a counting allocator, so that
 * frog_image can bound a decode on the NOMMU kernel (where each malloc is
 * one physically contiguous block): while a budget is armed, a request
 * larger than max_block, or one that would take the bytes live above
 * max_live, is refused (stb then fails cleanly) and remembered.  This also
 * bounds what the PNG zlib stream may grow its buffer to, 16-bit PNGs and
 * progressive JPEG coefficient planes, which stbi_info() cannot see. */
void *frog_stb_malloc(size_t n);
void *frog_stb_realloc(void *p, size_t n);
void frog_stb_free(void *p);
#define STBI_MALLOC(sz) frog_stb_malloc(sz)
#define STBI_REALLOC(p, newsz) frog_stb_realloc((p), (newsz))
#define STBI_FREE(p) frog_stb_free(p)

/* Arm the budget for one decode.  base: bytes the caller already holds for
 * this decode (the file buffer), counted against max_live. */
void frog_stb_budget_arm(size_t max_block, size_t max_live, size_t base);
/* Disarm; returns nonzero if any request was refused while armed. */
int frog_stb_budget_disarm(void);
/* Highest base + stb bytes live (headers included) since the last arm. */
size_t frog_stb_budget_peak(void);

#include "stb_image.h"

/* Raw deflate (zip method 8) into a fixed buffer.  Returns the number of
 * bytes produced, or -1 on corrupt data or when out_len is too small. */
int frog_inflate_raw(const void *in, size_t in_len, void *out, size_t out_len);

#endif
