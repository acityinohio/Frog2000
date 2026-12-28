/* SPDX-License-Identifier: MIT
 * nommusim.c: qemu-user stand-in for the device's allocator, so the cache
 * model sees the device's address bits.  On the SF2000 every malloc/calloc/
 * realloc/new is an anonymous mmap (frog2k-linux-frontend nommu_new.cpp),
 * which NOMMU Linux backs with alloc_pages_exact(): the block is aligned to
 * the power of two (in pages) that holds size+16, and the 16-byte header
 * puts the user pointer at base+16.  Here: mmap twice the size, align, and
 * return base+16, so (address mod any power of two <= block size) matches
 * the device.  Link with -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,
 * --wrap=free (and the C++ operators below). */
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <errno.h>

struct hdr { size_t map_bytes; size_t req; void *map; size_t pad; };

static void *nalloc(size_t bytes)
{
	size_t total = bytes + 16, pages = (total + 4095) >> 12, blk = 4096;
	unsigned char *m, *b;
	struct hdr *h;
	while (blk < pages * 4096) blk <<= 1;
	m = mmap(NULL, blk * 2, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (m == MAP_FAILED) { errno = ENOMEM; return NULL; }
	b = (unsigned char *)(((uintptr_t)m + blk - 1) & ~(uintptr_t)(blk - 1));
	/* keep the bookkeeping out of the 16-byte device header slot: store it
	 * just below the aligned base when there is room, else after the block */
	h = (struct hdr *)(b + 16) - 1;   /* = b (16 bytes): map/len packed below */
	(void)h;
	{
		size_t *meta = (size_t *)b;   /* device header is 16 bytes: we use it */
		meta[0] = blk * 2; meta[1] = bytes; meta[2] = (size_t)m; meta[3] = 0;
	}
	return b + 16;
}
static void nfree(void *p)
{
	size_t *meta;
	if (!p) return;
	meta = (size_t *)((unsigned char *)p - 16);
	munmap((void *)meta[2], meta[0]);
}
void *__wrap_malloc(size_t n) { return nalloc(n ? n : 1); }
void __wrap_free(void *p) { nfree(p); }
void *__wrap_calloc(size_t c, size_t n)
{
	void *p;
	if (n && c > (size_t)-1 / n) { errno = ENOMEM; return NULL; }
	p = nalloc(c * n ? c * n : 1);
	if (p) memset(p, 0, c * n);
	return p;
}
void *__wrap_realloc(void *p, size_t n)
{
	size_t *meta; void *q; size_t old;
	if (!p) return nalloc(n ? n : 1);
	if (!n) { nfree(p); return NULL; }
	meta = (size_t *)((unsigned char *)p - 16);
	old = meta[1];
	q = nalloc(n);
	if (!q) return NULL;
	memcpy(q, p, old < n ? old : n);
	nfree(p);
	return q;
}
