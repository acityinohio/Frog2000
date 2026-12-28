/* SPDX-License-Identifier: MIT */
/* lopt2.c: I-cache layout optimiser, incremental (round 5).
 * Same model, unit list, offsets and traces as lopt.c (16 KiB, 2-way, 16 B
 * lines, LRU; a unit's offset is its address mod 8192), but:
 *  - a move re-simulates only the cache sets the unit leaves and enters (sets
 *    are independent), so the search can look at the WHOLE of every trace.
 *    lopt.c searches the first 1/STRIDE of each trace only;
 *  - the objective is sum(weight * misses/frame) plus a penalty for every
 *    trace above its cap, so that a light game cannot be traded away.
 * lopt2 UNITS OUTOFFS SECONDS SEED TRACE:FRAMES:WEIGHT:CAP...  (at most 128)
 *   UNITS: units.py's "idx addrhex sizehex align movable pattern"
 *   TRACE: tbtrace.so output, FRAMES frames; CAP: misses per frame above which
 *   the excess costs CAPW (env, default 200) times more (0 = no cap).
 * Environment: OFFIN=file start offsets ("idx offhex"); T0 = start temperature
 * in weighted misses/frame (default 0: hill climbing), falling to 0 at 70 % of
 * the time.  A unit keeps its offset modulo 16 (its line split); units of
 * alignment > 16 move in steps of their alignment.
 * Built with -fopenmp it uses OMP_NUM_THREADS threads (same moves, more of them).
 * Every ~60 s the best layout so far is written to OUTOFFS.   Units
 * are picked by the square root of their weighted misses.  A plain simulation
 * of all traces checks the incremental totals every 2 minutes and at the end. */
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#define SETS 512
#define MAXG 128
typedef struct { uint32_t a, s, al, mov, off; int l0, nl; } Un;	/* l0: first line id, nl: lines spanned */
static Un *U; static int NU;
typedef struct { uint32_t *t; uint32_t n; int u, k; } Ln;	/* k: line number in the unit */
static Ln *L; static int NL;
static uint32_t *ev; static uint64_t ne, cap;	/* the events: line ids, all traces one after the other */
static uint32_t gend[MAXG]; static int NG; static double gw[MAXG], gcap[MAXG], gfr[MAXG]; static char *gname[MAXG];
typedef struct { int *l, n, cap; } Set;
static Set S[SETS];
static uint32_t sm[SETS][MAXG]; static int64_t tot[MAXG];
static double capw = 200;

static uint64_t rs;
static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 16); }
static double rnd1(void) { return rnd() / 4294967296.0; }
static int ufind(uint32_t pc)
{
	int lo = 0, hi = NU - 1;
	while (lo <= hi) { int m = (lo + hi) / 2; if (U[m].a <= pc) lo = m + 1; else hi = m - 1; }
	return (hi >= 0 && pc < U[hi].a + U[hi].s) ? hi : -1;
}
static double obj(const int64_t *m)
{
	double c = 0;
	for (int g = 0; g < NG; g++) {
		double x = (double) m[g] / gfr[g];
		c += gw[g] * x;
		if (gcap[g] > 0 && x > gcap[g]) c += capw * (x - gcap[g]);
	}
	return c;
}
/* misses per trace of one set holding the lines l[0..n-1] */
static void simset(const int *l, int n, uint32_t *out)
{
	static _Thread_local uint32_t *hp[8192], *he[8192]; uint32_t ht[8192]; int h[8192], c = 0;
	memset(out, 0, NG * sizeof *out);
	for (int i = 0; i < n; i++) if (L[l[i]].n) {
		hp[i] = L[l[i]].t; he[i] = hp[i] + L[l[i]].n; ht[i] = *hp[i];
		int p = c++;
		while (p > 0 && ht[h[(p - 1) / 2]] > ht[i]) { h[p] = h[(p - 1) / 2]; p = (p - 1) / 2; }
		h[p] = i;
	}
	int w0 = -1, w1 = -1, g = 0;
	while (c > 0) {
		int a = h[0];
		while (ht[a] >= gend[g]) g++;
		if (a != w0) { if (a != w1) out[g]++; w1 = w0; w0 = a; }
		uint32_t nx = 0xffffffffu;
		if (c > 1) { nx = ht[h[1]]; if (c > 2 && ht[h[2]] < nx) nx = ht[h[2]]; }
		uint32_t *p = hp[a], *e = he[a];
		if (e - p > 8 && p[8] < nx) {	/* a long run of one line: gallop */
			ptrdiff_t st = 8;
			while (e - p > 2 * st && p[2 * st] < nx) st *= 2;
			p += st;	/* *p < nx; the first event >= nx is within the next st + 1 */
			ptrdiff_t lo = 0, hi = e - p < st + 1 ? e - p : st + 1;	/* p[lo] < nx; p[hi] >= nx or the end */
			while (hi - lo > 1) { ptrdiff_t m = (lo + hi) / 2; if (p[m] < nx) lo = m; else hi = m; }
			p += hi;
		} else
			do p++; while (p < e && *p < nx);
		if (p >= e) { a = h[--c]; if (!c) break; } else { hp[a] = p; ht[a] = *p; }
		int i = 0;
		for (;;) {
			int j = 2 * i + 1;
			if (j >= c) break;
			if (j + 1 < c && ht[h[j + 1]] < ht[h[j]]) j++;
			if (ht[h[j]] >= ht[a]) break;
			h[i] = h[j]; i = j;
		}
		h[i] = a;
	}
}
static void sadd(int s, int l) { if (S[s].n == S[s].cap) S[s].l = realloc(S[s].l, (S[s].cap = S[s].cap * 2 + 8) * sizeof(int)); S[s].l[S[s].n++] = l; }
static void sdel(int s, int l) { for (int i = 0; i < S[s].n; i++) if (S[s].l[i] == l) { S[s].l[i] = S[s].l[--S[s].n]; return; } abort(); }
static int lset(int l, uint32_t off) { return (int) (((off >> 4) + (uint32_t) L[l].k) & (SETS - 1)); }
static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec + 1e-9 * t.tv_nsec; }
static void save(const char *fn) { FILE *o = fopen(fn, "w"); for (int u = 0; u < NU; u++) fprintf(o, "%d %x\n", u, U[u].off); fclose(o); }
static void report(const char *w) { fprintf(stderr, "%s cost %.0f :", w, obj(tot)); for (int g = 0; g < NG; g++) fprintf(stderr, " %s=%.0f%s", gname[g], tot[g] / gfr[g], gcap[g] > 0 && tot[g] / gfr[g] > gcap[g] ? "!" : ""); fprintf(stderr, "\n"); }

/* plain simulation of all events: misses per trace into tot, weighted misses per unit into um (if not NULL) */
static void plain(double *um)
{
	static uint32_t tag[SETS][2]; int g = 0;
	memset(tag, 0xff, sizeof tag); memset(tot, 0, sizeof tot);
	if (um) memset(um, 0, NU * sizeof *um);
	for (uint64_t i = 0; i < ne; i++) {
		while (i >= gend[g]) g++;
		uint32_t l = ev[i], *s = tag[lset((int) l, U[L[l].u].off)];
		if (s[0] == l) continue;
		if (s[1] != l) { tot[g]++; if (um) um[L[l].u] += gw[g] / gfr[g]; }
		s[1] = s[0]; s[0] = l;
	}
}

int main(int argc, char **argv)
{
	if (argc < 6) { fprintf(stderr, "usage: lopt2 UNITS OUTOFFS SECONDS SEED TRACE:FRAMES:WEIGHT:CAP...\n"); return 2; }
	FILE *f = fopen(argv[1], "r"); char line[512]; int ucap = 4096; U = calloc(ucap, sizeof *U);
	while (fgets(line, sizeof line, f)) {
		int i; unsigned a, s, al, mv; char pat[400];
		if (sscanf(line, "%d %x %x %u %u %s", &i, &a, &s, &al, &mv, pat) < 5) continue;
		if (NU == ucap) { U = realloc(U, 2 * ucap * sizeof *U); memset(U + ucap, 0, ucap * sizeof *U); ucap *= 2; }
		U[NU].a = a; U[NU].s = s; U[NU].al = al; U[NU].mov = mv; U[NU].off = a & 8191; NU++;
	}
	fclose(f);
	if (getenv("OFFIN")) { FILE *fi = fopen(getenv("OFFIN"), "r"); int i; unsigned o; while (fscanf(fi, "%d %x", &i, &o) == 2) if (i < NU) U[i].off = o & 8191; fclose(fi); }
	for (int u = 0; u < NU; u++) if (U[u].mov && U[u].al > 16 && (U[u].off & (U[u].al - 1))) {	/* no link can put it there */
		fprintf(stderr, "unit %d: start offset %x snapped to its alignment %u\n", u, U[u].off, U[u].al);
		U[u].off &= ~(U[u].al - 1);
	}
	if (getenv("CAPW")) capw = atof(getenv("CAPW"));
	double secs = atof(argv[3]); rs = 88172645463325252ull ^ (uint64_t) atoi(argv[4]) * 0x9E3779B97F4A7C15ull;
	for (int u = 0; u < NU; u++) { U[u].l0 = NL; U[u].nl = (int) (((U[u].off & 15) + U[u].s + 15) >> 4); NL += U[u].nl; }
	L = calloc(NL, sizeof *L);
	for (int u = 0; u < NU; u++) for (int k = 0; k < U[u].nl; k++) { L[U[u].l0 + k].u = u; L[U[u].l0 + k].k = k; }
	if (argc - 5 > MAXG) { fprintf(stderr, "lopt2: %d traces, at most %d\n", argc - 5, MAXG); return 2; }
	for (int a = 5; a < argc; a++) {
		char *p = strdup(argv[a]), *c1 = strchr(p, ':'); *c1++ = 0; char *c2 = strchr(c1, ':'); *c2++ = 0; char *c3 = strchr(c2, ':'); *c3++ = 0;
		FILE *tf = fopen(p, "rb"); if (!tf) { perror(p); return 1; }
		uint32_t b[8192], lpc = 0, lk = 0; size_t n; uint64_t e0 = ne; char *sl = strrchr(p, '/');
		gname[NG] = sl ? sl + 1 : p; if (strrchr(gname[NG], '.')) *strrchr(gname[NG], '.') = 0;
		gfr[NG] = atof(c1); gw[NG] = atof(c2); gcap[NG] = atof(c3);
		uint32_t last = 0xffffffffu;
		while ((n = fread(b, 8, 4096, tf)) > 0) for (size_t i = 0; i < n; i++) {
			uint32_t pc = b[2 * i], k = b[2 * i + 1];
			if (pc == lpc && k == lk) continue;
			lpc = pc; lk = k;
			int u = ufind(pc); if (u < 0) continue;
			uint32_t o = (U[u].off & 15) + pc - U[u].a, x0 = o >> 4, x1 = (o + 4 * k - 4) >> 4;
			for (uint32_t x = x0; x <= x1 && x < (uint32_t) U[u].nl; x++) {
				uint32_t id = (uint32_t) U[u].l0 + x;
				if (id == last) continue;
				last = id;
				if (ne == cap) ev = realloc(ev, (cap = cap * 2 + (1 << 22)) * sizeof *ev);
				ev[ne++] = id; L[id].n++;
			}
		}
		fclose(tf); gend[NG++] = (uint32_t) ne;
		fprintf(stderr, "%s: %.0f frames, %llu line events, weight %g, cap %.0f\n", gname[NG - 1], gfr[NG - 1], (unsigned long long) (ne - e0), gw[NG - 1], gcap[NG - 1]);
	}
	uint32_t *pool = malloc((ne + 1) * sizeof *pool), *q = pool;
	for (int l = 0; l < NL; l++) { L[l].t = q; q += L[l].n; L[l].n = 0; }
	for (uint64_t i = 0; i < ne; i++) L[ev[i]].t[L[ev[i]].n++] = (uint32_t) i;
	int hot = 0; for (int l = 0; l < NL; l++) if (L[l].n) { hot++; sadd(lset(l, U[L[l].u].off), l); }
	for (int s = 0; s < SETS; s++) { simset(S[s].l, S[s].n, sm[s]); for (int g = 0; g < NG; g++) tot[g] += sm[s][g]; }
	fprintf(stderr, "%d units, %d executed lines, %llu events\n", NU, hot, (unsigned long long) ne);
	report("start");
	int *cand = malloc(NU * sizeof(int)), nc = 0; double *cw = malloc(NU * sizeof(double)), cwt = 0;
	for (int u = 0; u < NU; u++) if (U[u].mov) { uint64_t e = 0; for (int k = 0; k < U[u].nl; k++) e += L[U[u].l0 + k].n; if (e) cand[nc++] = u; }
	double t0 = now(), ts = t0, tr = t0, T0 = getenv("T0") ? atof(getenv("T0")) : 0, cur = obj(tot), best = cur;
	uint32_t *bo = malloc(NU * 4); for (int u = 0; u < NU; u++) bo[u] = U[u].off;
	long it = 0, acc = 0; double tw = -1e9, *um = malloc(NU * sizeof *um);
	static uint32_t nm[SETS][MAXG]; static uint8_t mark[SETS];
	while (nc && now() - t0 < secs) {
		if (now() - tw > 120) {	/* pick units by sqrt(their weighted misses), refreshed every 2 minutes */
			int64_t old[MAXG]; memcpy(old, tot, sizeof old);
			plain(um); tw = now(); cwt = 0;
			if (memcmp(old, tot, sizeof old)) { fprintf(stderr, "incremental totals differ from the plain simulation\n"); return 1; }
			for (int i = 0; i < nc; i++) { cwt += sqrt(um[cand[i]]) + 0.05; cw[i] = cwt; }
		}
		it++;
		double fr = (now() - t0) / secs, T = fr < 0.7 ? T0 * (1 - fr / 0.7) : 0, r = rnd1() * cwt;
		int lo = 0, hi = nc - 1; while (lo < hi) { int m = (lo + hi) / 2; if (cw[m] < r) lo = m + 1; else hi = m; }
		int u = cand[lo]; Un *x = &U[u]; uint32_t al = x->al < 16 ? 16 : x->al, old = x->off, nw;
		if (rnd() & 1) nw = (old + ((rnd() % 32) - 16) * al) & 8191;	/* near */
		else nw = ((rnd() % (8192 / al)) * al + (old & (al - 1))) & 8191;
		if (nw == old) continue;
		int ch[2 * SETS], nch = 0;
		for (int k = 0; k < x->nl; k++) if (L[x->l0 + k].n) { int a = lset(x->l0 + k, old), b = lset(x->l0 + k, nw); if (!mark[a]) { mark[a] = 1; ch[nch++] = a; } if (!mark[b]) { mark[b] = 1; ch[nch++] = b; } sdel(a, x->l0 + k); sadd(b, x->l0 + k); }
		int64_t nt[MAXG]; memcpy(nt, tot, sizeof nt);
		#pragma omp parallel for schedule(dynamic, 8)
		for (int i = 0; i < nch; i++) simset(S[ch[i]].l, S[ch[i]].n, nm[ch[i]]);
		for (int i = 0; i < nch; i++) { int s = ch[i]; mark[s] = 0; for (int g = 0; g < NG; g++) nt[g] += (int64_t) nm[s][g] - sm[s][g]; }
		double c = obj(nt);
		if (c <= cur || (T > 0 && rnd1() < exp((cur - c) / T))) {
			x->off = nw; cur = c; memcpy(tot, nt, sizeof nt); acc++;
			for (int i = 0; i < nch; i++) memcpy(sm[ch[i]], nm[ch[i]], sizeof sm[0]);
			if (cur < best - 1e-6) { best = cur; for (int v = 0; v < NU; v++) bo[v] = U[v].off; }
		} else for (int k = 0; k < x->nl; k++) if (L[x->l0 + k].n) { sdel(lset(x->l0 + k, nw), x->l0 + k); sadd(lset(x->l0 + k, old), x->l0 + k); }
		double t = now();
		if (t - ts > 60) { ts = t; uint32_t *co = malloc(NU * 4); for (int v = 0; v < NU; v++) { co[v] = U[v].off; U[v].off = bo[v]; } save(argv[2]); for (int v = 0; v < NU; v++) U[v].off = co[v]; free(co); }
		if (t - tr > 300) { tr = t; char w[96]; snprintf(w, sizeof w, "%.0f s it %ld acc %ld T %.1f best %.0f", t - t0, it, acc, T, best); report(w); }
	}
	for (int u = 0; u < NU; u++) U[u].off = bo[u];
	save(argv[2]);
	plain(NULL);	/* check of the best layout: one plain pass over all events */
	fprintf(stderr, "%ld moves tried, %ld accepted; best %.1f, check %.1f %s\n", it, acc, best, obj(tot), fabs(best - obj(tot)) < 1e-3 * (1 + best) ? "ok" : "MISMATCH");
	report("final");
	return 0;
}
