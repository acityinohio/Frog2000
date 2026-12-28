/* SPDX-License-Identifier: MIT */
/* lopt.c: I-cache (16 KiB, 2-way, 16 B lines, LRU: the SF2000 L1 I-cache as
 * fitted to device timings, see ../../README.md) layout optimiser over TB traces.
 * lopt UNITS OUTOFFS ITERS SEED TRACE:WEIGHT:STRIDE...  (at most 16 traces)
 *   UNITS: "idx addrhex sizehex align movable pattern" (address order, units.py)
 *   TRACE: tbtrace.so output of the binary UNITS describes (60 frames);
 *   WEIGHT: the game's weight in the objective; STRIDE: the search uses the
 *   first 1/STRIDE of the trace, the final report all of it.
 * The objective is the weighted sum of simulated I-misses per frame.  A unit's
 * offset is its address mod 8192 (the set index of a 2-way 16 KiB cache);
 * the simulator gives unit u the virtual base (u+1)<<20, so units never share
 * a line (adjacent small functions do on the device: a slight overcount).
 * Hill climbing: pick a movable unit with misses (weight sqrt(misses)), move it
 * to a random offset (a multiple of its alignment), keep the move if the
 * objective drops.  Environment: OFFIN=file (start offsets), FULL0=1 (report
 * the full-trace misses of the start layout).  Writes "idx offhex" lines. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#define SETS 512
#define WAYS 2
typedef struct { uint32_t a, s, al, mov; } Un;
static Un *U; static int NU;
static uint32_t *off;
typedef struct { uint32_t *tb; long n; long nsub; double w; } Tr; /* tb: (u<<16|idx), n4 pairs: we store 2 words */
static Tr T[16];	/* at most 16 traces */ static int NT;
static int ufind(uint32_t pc)
{
	int lo = 0, hi = NU - 1;
	while (lo <= hi) { int m = (lo + hi) / 2; if (U[m].a <= pc) lo = m + 1; else hi = m - 1; }
	return (hi >= 0 && pc < U[hi].a + U[hi].s) ? hi : -1;
}
static uint32_t tag[SETS * WAYS];
static double *umiss;
static uint64_t sim(Tr *t, long n, int attrib)
{
	memset(tag, 0xff, sizeof tag);
	uint64_t miss = 0;
	for (long i = 0; i < n; i++) {
		uint32_t w0 = t->tb[2 * i], k = t->tb[2 * i + 1];
		uint32_t u = w0 >> 16, idx = w0 & 0xffff;
		uint32_t base = ((u + 1) << 20) + off[u] + 4 * idx;
		uint32_t l0 = base >> 4, l1 = (base + 4 * k - 4) >> 4;
		for (uint32_t L = l0; L <= l1; L++) {
			uint32_t *s = tag + (L & (SETS - 1)) * WAYS;
			if (s[0] == L) continue;
			if (s[1] == L) { s[1] = s[0]; s[0] = L; continue; }
			s[1] = s[0]; s[0] = L; miss++;
			if (attrib) umiss[u] += t->w;
		}
	}
	return miss;
}
static double cost(int sub, int attrib)
{
	double c = 0;
	if (attrib) memset(umiss, 0, NU * sizeof *umiss);
	for (int g = 0; g < NT; g++) c += T[g].w * (double) sim(&T[g], sub ? T[g].nsub : T[g].n, attrib) * ((double) T[g].n / (sub ? T[g].nsub : T[g].n)) / 60.0;
	return c;
}
int main(int argc, char **argv)
{
	FILE *f = fopen(argv[1], "r"); char line[512]; int cap = 4096; U = malloc(cap * sizeof *U);
	while (fgets(line, sizeof line, f)) { int i; unsigned a, s, al, mv; char pat[400];
		if (sscanf(line, "%d %x %x %u %u %s", &i, &a, &s, &al, &mv, pat) < 5) continue;
		U[NU].a = a; U[NU].s = s; U[NU].al = al; U[NU].mov = mv; NU++; }
	fclose(f);
	off = malloc(NU * 4); umiss = calloc(NU, sizeof *umiss);
	for (int u = 0; u < NU; u++) off[u] = U[u].a & 8191;
	if (getenv("OFFIN")) { FILE *fi = fopen(getenv("OFFIN"), "r"); int i; unsigned o; while (fscanf(fi, "%d %x", &i, &o) == 2) if (i < NU) off[i] = o; fclose(fi); }
	long iters = atol(argv[3]); srand(atoi(argv[4]));
	for (int a = 5; a < argc; a++) {
		char *p = strdup(argv[a]); char *c1 = strchr(p, ':'); *c1++ = 0; char *c2 = strchr(c1, ':'); *c2++ = 0;
		FILE *tf = fopen(p, "rb"); fseek(tf, 0, SEEK_END); long sz = ftell(tf); rewind(tf);
		uint32_t *raw = malloc(sz); if (fread(raw, 1, sz, tf) != (size_t) sz) return 1; fclose(tf);
		long n = sz / 8, m = 0; Tr *t = &T[NT++]; t->w = atof(c1);
		t->tb = malloc(n * 8);
		uint32_t lastpc = 0, lastk = 0;
		for (long i = 0; i < n; i++) {
			uint32_t pc = raw[2 * i], k = raw[2 * i + 1];
			if (pc == lastpc && k == lastk) continue; lastpc = pc; lastk = k;
			int u = ufind(pc); if (u < 0) continue;
			t->tb[2 * m] = ((uint32_t) u << 16) | ((pc - U[u].a) >> 2); t->tb[2 * m + 1] = k; m++;
		}
		free(raw); t->n = m; t->nsub = m / atol(c2);
		fprintf(stderr, "%s: %ld TBs, %ld kept, sub %ld\n", p, n, m, t->nsub);
	}
	if (getenv("FULL0")) { for (int g = 0; g < NT; g++) fprintf(stderr, "full0 game %d misses/frame %.0f\n", g, (double) sim(&T[g], T[g].n, 0) / 60.0); }
	double c0 = cost(1, 1), best = c0;
	fprintf(stderr, "initial sub cost %.0f\n", c0);
	/* candidates: movable units with misses */
	int *cand = malloc(NU * sizeof(int)); int nc = 0; double tot = 0;
	for (int u = 0; u < NU; u++) if (U[u].mov && umiss[u] > 0) { cand[nc++] = u; tot += umiss[u]; }
	fprintf(stderr, "%d candidate units\n", nc);
	double *cw = malloc(nc * sizeof(double));
	for (long it = 0; it < iters; it++) {
		if (it % 50 == 0) { cost(1, 1); double s = 0; for (int i = 0; i < nc; i++) { s += sqrt(umiss[cand[i]]) + 1e-9; cw[i] = s; } tot = s; }
		double r = (double) rand() / RAND_MAX * tot; int lo = 0, hi = nc - 1;
		while (lo < hi) { int m = (lo + hi) / 2; if (cw[m] < r) lo = m + 1; else hi = m; }
		int u = cand[lo]; uint32_t old = off[u], al = U[u].al;
		uint32_t nw = ((uint32_t) rand() % (8192 / al)) * al;
		off[u] = nw;
		double c = cost(1, 0);
		if (c < best) { best = c; if (it % 10 == 0 || 1) fprintf(stderr, "it %ld u %d off %x -> %x cost %.0f\n", it, u, old, nw, c); }
		else off[u] = old;
	}
	if (iters > 0) for (int g = 0; g < NT; g++) fprintf(stderr, "full game %d misses/frame %.0f\n", g, (double) sim(&T[g], T[g].n, 0) / 60.0);
	FILE *o = fopen(argv[2], "w");
	for (int u = 0; u < NU; u++) fprintf(o, "%d %x\n", u, off[u]);
	fclose(o);
	return 0;
}
