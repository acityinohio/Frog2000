/* SPDX-License-Identifier: MIT
 *
 * place.c: looks for places of the core's functions in memory where they push each other out of the cache least.
 *
 *   place SECTIONS SECONDS SEED OUT TRACE...
 *   BEGIN=FILE place ...		begins with these places instead of those of the linker; SECONDS 0: only counts all
 *   PART=N place ...		looks only at every Nth piece of the traces: that many times as many tries.  A trace
 *				that misses more than the others with the places of BEGIN counts more: it is a slow game
 *
 * SECTIONS: a line "ADDRESS SIZE NAME" (hex) for each function as it was linked; what is called other:... stays there.
 * TRACE: what lines.c wrote.  OUT: lines "NAME PLACE", the number of the first 16 bytes modulo 512.
 *
 * The cache is that of the console: 16 KiB in 2 ways, lines of 16 bytes, the oldest one goes.  So only a place modulo
 * 8 KiB counts, and each of the 512 sets can be counted alone.  The search is simulated annealing: one function goes
 * somewhere else, and only the sets that it left or came to are counted again.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SETS 512
#define MOST 65536
#define PER_SET 1024

typedef struct { uint32_t at, size, place; int moves, n, *line; char name[80]; } fn_t;
typedef struct { int fn; uint32_t off; int n, room, *when; } line_t;	/* fn -1: it stays; off: its line */

static fn_t fn[8192];
static line_t line[MOST];
static int fns, lines, hot[8192], hots, moments, traces;
static uint32_t key[1 << 17];
static int of_key[1 << 17];

static int in_set[SETS][PER_SET], n_set[SETS];
static long misses[SETS], total;

static void *grow(void *p, size_t n)
{
	if (!(p = realloc(p, n))) {
		fprintf(stderr, "place: no memory\n");
		exit(2);
	}
	return p;
}
static int line_of(uint32_t l)
{
	uint32_t h = l * 2654435761u >> 15;
	int lo = 0, hi = fns;

	while (key[h] && key[h] != l)
		h = (h + 1) & 0x1ffff;
	if (key[h])
		return of_key[h];
	if (lines == MOST) {
		fprintf(stderr, "place: too many lines\n");
		exit(2);
	}
	key[h] = l;
	of_key[h] = lines;
	while (lo < hi) {			/* the last function that begins in this line or before */
		int m = (lo + hi) / 2;

		if (fn[m].at <= l * 16 + 15) lo = m + 1; else hi = m;
	}
	line[lines].fn = -1;
	line[lines].off = l;
	if (lo && fn[lo - 1].moves && l * 16 < fn[lo - 1].at + fn[lo - 1].size) {
		fn_t *f = fn + lo - 1;

		line[lines].fn = lo - 1;
		line[lines].off = l - f->at / 16;
		f->line = grow(f->line, (size_t)(f->n + 1) * sizeof(int));
		if (!f->n)
			hot[hots++] = lo - 1;
		f->line[f->n++] = lines;
	}
	return lines++;
}
static void needed(int l, int when)
{
	line_t *t = line + l;

	if (t->n == t->room)
		t->when = grow(t->when, (size_t)(t->room = t->room ? t->room * 2 : 16) * sizeof(int));
	t->when[t->n++] = when;
}
enum { PIECE = 16384 };
static int part_of = 1;
static int set_of(int l) { return (int)((line[l].fn < 0 ? line[l].off : fn[line[l].fn].place + line[l].off) % SETS); }
static long trace_misses(const char *name)	/* of all of it, where the functions are now */
{
	static int way[SETS][2];
	FILE *f = fopen(name, "rb");
	uint32_t v;
	long n = 0;

	if (!f)
		return 0;
	memset(way, -1, sizeof(way));
	while (fread(&v, 4, 1, f) == 1) {
		int l, *w;

		if (v == 0xffffffff)
			continue;
		l = line_of(v);
		w = way[set_of(l)];
		if (w[0] != l) {
			n += w[1] != l;
			w[1] = w[0];
			w[0] = l;
		}
	}
	fclose(f);
	return n;
}
static void read_trace(const char *name, int often)
{
	FILE *f = fopen(name, "rb");
	int a = -1;
	uint32_t v;
	long n = 0;

	if (!f)
		return;
	traces++;
	while (fread(&v, 4, 1, f) == 1) {
		int l;

		if (v == 0xffffffff)
			continue;
		if ((n++ / PIECE + part_of - traces % part_of) * often % part_of >= often)
			continue;
		l = line_of(v);
		if (l == a)
			continue;
		moments++;
		needed(l, moments);
		a = l;
	}
	fclose(f);
}

/* the misses of a set: its lines in the order in which they are needed; a heap finds the next one */
static long count(int s)
{
	static int when[PER_SET], who[PER_SET], at[PER_SET];
	int n = 0, first = -1, second = -1;
	long m = 0;

	if (n_set[s] <= 2)
		return n_set[s];
	for (int i = 0; i < n_set[s]; i++) {
		int t = line[in_set[s][i]].when[0], j = n++;

		at[i] = 0;
		for (; j && when[(j - 1) / 2] > t; j = (j - 1) / 2) {
			when[j] = when[(j - 1) / 2];
			who[j] = who[(j - 1) / 2];
		}
		when[j] = t;
		who[j] = i;
	}
	while (n) {
		int i = who[0], p = at[i] + 1, t, j = 0;
		const line_t *l = line + in_set[s][i];
		int others = n > 2 && when[2] < when[1] ? when[2] : n > 1 ? when[1] : 0x7fffffff;

		if (i != first) {
			m += i != second;
			second = first;
			first = i;
		}
		if (p < l->n && l->when[p] < others) {		/* all until another one comes */
			int step = 1;

			for (; p + step < l->n && l->when[p + step] < others; step *= 2)
				p += step;
			for (; step; step /= 2)
				if (p + step < l->n && l->when[p + step] < others)
					p += step;
			p++;
		}
		at[i] = p;
		if (p < l->n)
			t = l->when[p];
		else {
			if (!--n)
				break;
			t = when[n];
			i = who[n];
		}
		for (;;) {
			int c = 2 * j + 1;

			if (c >= n)
				break;
			c += c + 1 < n && when[c + 1] < when[c];
			if (when[c] >= t)
				break;
			when[j] = when[c];
			who[j] = who[c];
			j = c;
		}
		when[j] = t;
		who[j] = i;
	}
	return m;
}
static void put(int l)
{
	int s = set_of(l);

	if (n_set[s] == PER_SET) {
		fprintf(stderr, "place: too many lines in a set\n");
		exit(2);
	}
	in_set[s][n_set[s]++] = l;
}
static void count_all(void)
{
	memset(n_set, 0, sizeof(n_set));
	for (int i = 0; i < lines; i++)
		if (line[i].n)
			put(i);
	total = 0;
	for (int s = 0; s < SETS; s++)
		total += misses[s] = count(s);
}

static int touched[SETS], n_touched, stamp, stamps[SETS];
static long before[SETS];
static void touch(int s)
{
	if (stamps[s] == stamp)
		return;
	stamps[s] = stamp;
	touched[n_touched++] = s;
	before[s] = misses[s];
}
static void take_out(const fn_t *f)
{
	for (int i = 0; i < f->n; i++) {
		int s = set_of(f->line[i]), k = 0;

		touch(s);
		while (in_set[s][k] != f->line[i])
			k++;
		in_set[s][k] = in_set[s][--n_set[s]];
	}
}
static void put_in(const fn_t *f)
{
	for (int i = 0; i < f->n; i++) {
		touch(set_of(f->line[i]));
		put(f->line[i]);
	}
}
static double seconds(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
int main(int n, char **v)
{
	static uint32_t best_places[8192];
	static long all[4096];
	static int all_hot[8192], all_hots;
	double sum = 0, squares = 0, most = n > 2 ? atof(v[2]) : 0, from = seconds(), part = 0, warm;
	const char *begin = getenv("BEGIN");
	char name[80];
	long best, tries = 0;
	unsigned a, b;
	FILE *f;

	if (n < 6 || n > 4096 || !(f = fopen(v[1], "r"))) {
		fprintf(stderr, "place SECTIONS SECONDS SEED OUT TRACE...\n");
		return 2;
	}
	while (fns < 8192 && fscanf(f, "%x %x %79s", &a, &b, name) == 3) {
		fn[fns].at = a;
		fn[fns].size = b;
		fn[fns].place = a / 16 % SETS;
		fn[fns].moves = strncmp(name, "other:", 6) != 0;
		strcpy(fn[fns++].name, name);
	}
	fclose(f);
	srand48(atol(v[3]));
	if (getenv("PART") && atoi(getenv("PART")) > 1)
		part_of = atoi(getenv("PART"));
	if (begin && (f = fopen(begin, "r"))) {
		while (fscanf(f, "%79s %u", name, &a) == 2)
			for (int i = 0; i < fns; i++)
				if (!strcmp(fn[i].name, name))
					fn[i].place = a;
		fclose(f);
	}
	for (int i = 5; i < n; i++) {
		double m = (double)(all[i] = trace_misses(v[i]));

		sum += m;
		squares += m * m;
	}
	if (!hots) {
		fprintf(stderr, "place: nothing in the traces\n");
		return 2;
	}
	sum /= n - 5;
	fprintf(stderr, "%d traces, %d functions, misses a trace: %.0f, root of the mean square: %.0f\n", n - 5, hots, sum, sqrt(squares / (n - 5)));
	if (most <= 0)
		return 0;
	for (int i = 5; i < n; i++) {
		int often = (int)((double)all[i] / sum * 2 + .5);

		read_trace(v[i], part_of < 16 || often < 1 ? 1 : often > 8 ? 8 : often);
	}
	all_hots = hots;
	memcpy(all_hot, hot, sizeof(hot));
	hots = 0;
	for (int i = 0; i < all_hots; i++) {		/* only what is in these pieces moves */
		fn_t *x = fn + all_hot[i];
		int k = 0;

		for (int j = 0; j < x->n; j++)
			if (line[x->line[j]].n)
				x->line[k++] = x->line[j];
		if ((x->n = k))
			hot[hots++] = all_hot[i];
	}
	count_all();
	fprintf(stderr, "of these pieces: %.0f\n", (double)total / traces);
	best = total;
	for (int i = 0; i < fns; i++)
		best_places[i] = fn[i].place;
	for (warm = (double)total * 0.002; most > 0; tries++) {
		fn_t *x = fn + hot[lrand48() % hots];
		uint32_t was = x->place;
		long now = total;

		if (!(tries & 15) && (part = (seconds() - from) / most) >= 1)
			break;
		stamp++;
		n_touched = 0;
		take_out(x);
		x->place = (uint32_t)(drand48() < .3 ? was + SETS + (uint32_t)(lrand48() % 17) - 8 : (uint32_t)lrand48()) % SETS;
		put_in(x);
		for (int i = 0; i < n_touched; i++) {
			int s = touched[i];

			now -= misses[s];
			now += misses[s] = count(s);
		}
		if (now <= total || drand48() < exp((double)(total - now) / (warm * pow(0.002, part)))) {
			total = now;
			if (total < best) {
				best = total;
				for (int i = 0; i < hots; i++)
					best_places[hot[i]] = fn[hot[i]].place;
			}
		} else {
			take_out(x);
			x->place = was;
			put_in(x);
			for (int i = 0; i < n_touched; i++)
				misses[touched[i]] = before[touched[i]];
		}
	}
	fprintf(stderr, "%ld tries: %.0f\n", tries, (double)best / traces);
	if (!(f = fopen(v[4], "w")))
		return 2;
	for (int i = 0; i < all_hots; i++)
		fprintf(f, "%s %u\n", fn[all_hot[i]].name, best_places[all_hot[i]]);
	return fclose(f) != 0;
}
