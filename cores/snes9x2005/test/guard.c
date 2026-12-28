/* SPDX-License-Identifier: MIT
 *
 * test/guard.c (test/guard.sh): linked with --wrap=malloc,calloc,free.  Every
 * heap block of 4 KiB or more gets G bytes of the value GB on both sides, and
 * malloc'ed blocks are filled with FB.  At exit guard bytes that changed are
 * reported (a write outside a block); a read outside a block, or of bytes
 * nobody wrote, shows as a hash that depends on GB or FB. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define G 589824	/* more than a picture buffer: 0x80 + 478 * 1024 + offsets */
void *__real_malloc(size_t);
void __real_free(void *);
static struct { unsigned char *p; size_t n; } T[256];
static int nt, gb = -1, fb;

static void *mk(size_t n, int zero)
{
	if (gb < 0) {
		const char *e = getenv("GB");
		gb = e ? atoi(e) & 255 : 0;
		e = getenv("FB");
		fb = e ? atoi(e) & 255 : 0;
	}
	if (n < 4096) {
		void *p = __real_malloc(n);
		if (p)
			memset(p, zero ? 0 : fb, n);
		return p;
	}
	if (nt == 256) {
		fprintf(stderr, "guard: more than 256 blocks\n");
		abort();
	}
	unsigned char *b = __real_malloc(n + 2 * G);
	if (!b)
		return NULL;
	memset(b, gb, n + 2 * G);
	memset(b + G, zero ? 0 : fb, n);
	T[nt].p = b + G;
	T[nt++].n = n;
	return b + G;
}
void *__wrap_malloc(size_t n) { return mk(n, 0); }
void *__wrap_calloc(size_t a, size_t n) { return mk(a * n, 1); }
void __wrap_free(void *p)
{
	for (int i = 0; i < nt; i++)
		if (T[i].p == p)
			return;		/* kept: the check at exit covers it */
	__real_free(p);
}
static void __attribute__((destructor)) check(void)
{
	int bad = 0;
	for (int i = 0; i < nt; i++) {
		long lo = 0, hi = 0;
		for (long k = 0; k < G; k++) {
			lo += T[i].p[-1 - k] != gb;
			hi += T[i].p[T[i].n + k] != gb;
		}
		if (lo | hi) {
			printf("guard: block %d (%lu bytes): %ld bytes changed below, %ld above\n",
			       i, (unsigned long)T[i].n, lo, hi);
			bad = 1;
		}
	}
	printf("guard: %d blocks %s\n", nt, bad ? "WRITTEN OUTSIDE" : "clean");
}
