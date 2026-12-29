/* SPDX-License-Identifier: MIT */
/* dopt.c: at which offsets (address / 16 mod 512: one way of the 16 KiB,
 * 2-way, 16-byte-line LRU cache) should the sections of a core's data lie, so
 * that the misses of all traces cost the least?
 *   dopt LINES UNITS OUT SWEEPS TRACE:WEIGHT...   (OMP_NUM_THREADS threads)
 *     LINES  "address/16 (hex) unit line-in-unit": the lines that ran
 *     UNITS  "unit offset step": the unit can lie at offset + a multiple of step
 *            (its alignment); 0: it does not move
 *     OUT    "unit offset"
 *     TRACE  what dtrace.c wrote
 * One pass over a trace gives the cost of one unit at each of the 512 offsets,
 * its own misses and those it makes for others, exactly (a unit longer than a
 * way can meet itself; such a move is tried first).  So the units take turns:
 * each goes to its best offset, until a sweep over all gains less than 0.05 %.
 * What is in no unit (the stack, the heap, the GOT) lies somewhere else on the
 * device: every trace has it at another distance, so that the result does not
 * hang on one of them.
 * Cost in cycles: 181 for a load that misses, 63.7 for a store
 * (docs/hardware.md, the 4-term model). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SETS 512
#define ROWS 1000	/* lines of a movable unit that ran, at most */
#define UNITS 2048
#define LOAD 181.0
#define STORE 63.7

typedef struct { uint32_t line; int unit, k, row; } Line;	/* row: number among the unit's lines */
typedef struct { uint32_t *ev, *line; size_t n, ids; int *at; int shift; double weight; } Trace;	/* ev: id << 1 | store */
typedef double Cost[SETS];

static Line *L; static size_t nl;
static int nu, off[UNITS], step[UNITS], rows[UNITS], (*k_of)[ROWS];
static Trace *T; static int nt;

static int cmp(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return x < y ? -1 : x > y;
}

/* The cost of trace t without unit u; cost[row][set] gets what each line of u
 * costs there.  u -1: the cost of everything as it lies now. */
static double pass(const Trace *t, int u, Cost *cost)
{
	static __thread uint32_t ld[ROWS][SETS], st[ROWS][SETS];
	int32_t used[ROWS], id1[SETS], id2[SETS], t1[SETS], t2[SETS];	/* of each set: the last two lines, and when */
	int n = u < 0 ? 0 : rows[u];
	uint64_t loads = 0, stores = 0;

	memset(ld, 0, n * sizeof(ld[0])); memset(st, 0, n * sizeof(st[0]));
	memset(used, -1, sizeof(used)); memset(id1, -1, sizeof(id1)); memset(id2, -1, sizeof(id2));
	memset(t1, -1, sizeof(t1)); memset(t2, -1, sizeof(t2));
	for (size_t i = 0; i < t->n; i++) {
		int32_t now = i, id = t->ev[i] >> 1;
		int store = t->ev[i] & 1, a = t->at[id], s;

		if (a >= 0 && L[a].unit == u) {	/* misses where two others came since the last time */
			int r = L[a].row, was = used[r];
			uint32_t *x = store ? st[r] : ld[r];
			for (s = 0; s < SETS; s++) x[s] += was < 0 || t2[s] > was;
			used[r] = now;
			continue;
		}
		s = (a >= 0 ? off[L[a].unit] + L[a].k : (int)t->line[id] + t->shift) & (SETS - 1);
		if (id1[s] == id) { t1[s] = now; continue; }
		if (id2[s] == id) {		/* hits, but not with a line of u in between */
			uint32_t (*x)[SETS] = store ? st : ld;
			for (int r = 0; r < n; r++) x[r][s] += used[r] > t2[s];
		} else if (store) stores++; else loads++;
		id2[s] = id1[s]; t2[s] = t1[s]; id1[s] = id; t1[s] = now;
	}
	for (int r = 0; r < n; r++)
		for (int s = 0; s < SETS; s++) cost[r][s] += t->weight * (LOAD * ld[r][s] + STORE * st[r][s]);
	return t->weight * (LOAD * loads + STORE * stores);
}

static double total(void)
{
	double c = 0;
#pragma omp parallel for schedule(dynamic) reduction(+:c)
	for (int i = 0; i < nt; i++) c += pass(&T[i], -1, NULL);
	return c;
}

static double place(int u, double now)	/* moves u to its best offset */
{
	Cost *cost = calloc(rows[u], sizeof(Cost));
	double rest = 0, best = 1e300;
	int o = off[u], old = o;

#pragma omp parallel reduction(+:rest)
	{
		Cost *mine = calloc(rows[u], sizeof(Cost));
#pragma omp for schedule(dynamic)
		for (int i = 0; i < nt; i++) rest += pass(&T[i], u, mine);
#pragma omp critical
		for (int r = 0; r < rows[u]; r++) for (int s = 0; s < SETS; s++) cost[r][s] += mine[r][s];
		free(mine);
	}
	for (int d = 0; d < SETS; d += step[u]) {	/* from where it is, so that it stays when nothing is better */
		double c = 0;
		for (int r = 0; r < rows[u]; r++) c += cost[r][(old + d + k_of[u][r]) & (SETS - 1)];
		if (c < best - 0.5) { best = c; o = (old + d) & (SETS - 1); }
	}
	free(cost);
	if (o == old) return now;
	off[u] = o; best = total();
	if (best >= now) { off[u] = old; return now; }
	return best;
}

static void die(const char *what) { fprintf(stderr, "dopt: %s\n", what); exit(2); }

static void read_trace(Trace *t, char *arg, int number)
{
	char *w = strrchr(arg, ':');
	if (!w) die(arg);
	*w++ = 0; t->weight = atof(w); t->shift = number * 37 % SETS;
	FILE *f = fopen(arg, "rb");
	if (!f) die(arg);
	fseek(f, 0, SEEK_END); size_t n = ftell(f) / 4; rewind(f);
	uint32_t *e = malloc(4 * n + 4), *s = malloc(4 * n + 4);
	if (fread(e, 4, n, f) != n) die(arg);
	fclose(f);
	for (size_t i = 0; i < n; i++) if (e[i] != ~0u) { e[t->n] = e[i]; s[t->n++] = e[i] >> 1; }
	if (!t->n || t->n > INT32_MAX) die(arg);
	qsort(s, t->n, 4, cmp);
	for (size_t i = 0; i < t->n; i++) if (!i || s[t->ids - 1] != s[i]) s[t->ids++] = s[i];
	t->at = malloc(sizeof(int) * t->ids);
	for (size_t i = 0; i < t->ids; i++) { Line *l = bsearch(&s[i], L, nl, sizeof(*L), cmp); t->at[i] = l ? l - L : -1; }
	for (size_t i = 0; i < t->n; i++) {
		uint32_t x = e[i] >> 1;
		e[i] = (uint32_t)((uint32_t *)bsearch(&x, s, t->ids, 4, cmp) - s) << 1 | (e[i] & 1);
	}
	t->ev = e; t->line = s;
}

int main(int argc, char **argv)
{
	int u, o, m, k; unsigned x;
	FILE *f;

	if (argc < 6) die("LINES UNITS OUT SWEEPS TRACE:WEIGHT...");
	if (!(f = fopen(argv[1], "r"))) die(argv[1]);
	L = malloc(sizeof(*L) << 21); k_of = calloc(UNITS, sizeof(*k_of));
	while (nl < 1 << 21 && fscanf(f, "%x %d %d", &x, &u, &k) == 3) {
		if (u < 0 || u >= UNITS) die("too many units");
		if (rows[u] < ROWS) k_of[u][rows[u]] = k;
		L[nl++] = (Line){ x, u, k, rows[u]++ };
	}
	fclose(f);
	qsort(L, nl, sizeof(*L), cmp);
	if (!(f = fopen(argv[2], "r"))) die(argv[2]);
	while (fscanf(f, "%d %d %d", &u, &o, &m) == 3) {
		if (u < 0 || u >= UNITS) die("too many units");
		off[u] = o & (SETS - 1); step[u] = rows[u] && rows[u] <= ROWS ? m : 0; if (u >= nu) nu = u + 1;
	}
	fclose(f);
	nt = argc - 5; T = calloc(nt, sizeof(*T));
#pragma omp parallel for schedule(dynamic)
	for (int i = 0; i < nt; i++) read_trace(&T[i], argv[5 + i], i);

	double now = total(), was;
	printf("start cost %.0f\n", now); fflush(stdout);
	for (int sweep = 0; sweep < atoi(argv[4]); sweep++) {
		was = now;
		for (u = 0; u < nu; u++) if (step[u]) now = place(u, now);
		if (now > was * 0.9995) break;
	}
	printf("final cost %.0f\n", now);
	if (!(f = fopen(argv[3], "w"))) die(argv[3]);
	for (u = 0; u < nu; u++) fprintf(f, "%d %d\n", u, off[u]);
	return fclose(f) != 0;
}
