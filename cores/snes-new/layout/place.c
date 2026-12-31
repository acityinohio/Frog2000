/* SPDX-License-Identifier: MIT
 *
 * place.c: looks for places of the core's functions in memory where they push each other out of the cache least.
 *
 *   place SECTIONS SECONDS SEED OUT TRACE...
 *   BEGIN=FILE place ...		begins with these places instead of those of the linker; SECONDS 0: only counts all
 *   PART=N place ...		looks only at every Nth piece of the traces (8).  A trace that misses more than the
 *				others with the places of BEGIN counts more: it is a slow game
 *   THREADS=N place ...		so many processors (1)
 *   HEAT=N place ...		how much worse a place may be at the beginning (2): more for a long search, up to 6
 *
 * SECTIONS: a line "ADDRESS SIZE NAME" (hex) for each function as it was linked; what is called other:... stays there.
 * TRACE: what lines.c wrote.  OUT: lines "NAME PLACE", the number of the first 16 bytes modulo 512.
 *
 * The cache is that of the console: 16 KiB in 2 ways, lines of 16 bytes, the oldest one goes.  So only a place modulo
 * 8 KiB counts, and each of the 512 sets can be counted alone.
 *
 * The search takes out one function after the other and asks for each of its lines and each set: how many more misses
 * would there be with this line in this set?  The sums of that along the function say what each of its 512 places costs,
 * and it goes to the best one, or, as long as there is heat, to one that is a little worse.  To know the number for one
 * line and one set takes little: from a moment at which the line is needed one only has to follow the set until its two
 * ways hold what they would hold without the line, and that is soon.
 *
 * Not every place is free: order.py keeps the pieces of one object within 120 KiB, which is 15 times 8 KiB, and
 * cpu_mips.py has three times 8 KiB behind each table.  A piece too many at one place would lie anywhere, often in the
 * way of the busiest ones, and nobody would tell.  So only some pieces of an object can have the same place.
 */
#include <math.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define SETS 512
#define MOST 65535
#define NOBODY 65535

typedef struct { uint32_t at, size, place; int moves, n, *line, many, crowd; char name[80]; } fn_t;	/* many: so many lines long */
typedef struct { uint32_t t, w; } need_t;		/* at this moment, and it counts as so many */
typedef struct { int fn; uint32_t off; int n, room; need_t *when; } line_t;	/* fn -1: it stays; off: its line */
typedef struct { uint32_t t; uint16_t line, w; } event_t;
typedef struct { uint16_t new, old; } ways_t;
typedef struct { event_t *e; ways_t *before; int n, room; long misses; } set_t;	/* before: what the two ways hold then */

static fn_t fn[8192];
/* The objects, and each table of the 65816 with its pieces: how many pieces lie at each place.  With a few less than there is room
 * for, the ones that are laid out one after the other still find a gap that is long enough. */
enum { TABLE = 32768, OBJECTS = 12, TABLES = 2 };
static struct { char name[24]; int most, there[SETS]; } crowd[64];
static int crowds;
static line_t line[MOST];
static set_t set[SETS];
static int fns, lines;
static uint32_t key[1 << 17], moments;
static int of_key[1 << 17];
static long events;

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
		f->line[f->n++] = lines;
	}
	return lines++;
}
static int set_of(int l) { return (int)((line[l].fn < 0 ? line[l].off : fn[line[l].fn].place + line[l].off) % SETS); }
/* the numbers of the lines of a trace; what does not run is left out */
static int *whole(const char *name, long *n)
{
	FILE *f = fopen(name, "rb");
	int *t = NULL;
	long room = 0;
	uint32_t v;

	for (*n = 0; f && fread(&v, 4, 1, f) == 1; ) {
		if (v == 0xffffffff)
			continue;
		if (*n == room)
			t = grow(t, (size_t)(room = room ? room * 2 : 1 << 16) * sizeof(*t));
		t[(*n)++] = line_of(v);
	}
	if (f)
		fclose(f);
	return t;
}
static long trace_misses(const char *name)	/* of all of it, where the functions are now */
{
	static int way[SETS][2];
	long n, misses = 0;
	int *t = whole(name, &n);

	memset(way, -1, sizeof(way));
	for (long i = 0; i < n; i++) {
		int *w = way[set_of(t[i])];

		if (w[0] != t[i]) {
			misses += w[1] != t[i];
			w[1] = w[0];
			w[0] = t[i];
		}
	}
	free(t);
	return misses;
}
static double chance(void) { return drand48() * .999999 + 5e-7; }	/* never 0 or 1 */
enum { PIECE = 8192 };
/* The pieces of a trace that count, each for `weight' of them.  A loop is there two times, and the second time counts for all that
 * follow: they miss as often as that one. */
static void read_trace(const char *name, int part_of, double weight)
{
	static int last[MOST], in[PIECE], times[PIECE];
	long n;
	int *t = whole(name, &n), which = (int)(lrand48() % part_of);

	for (long from = which * (long)PIECE; from < n; from += part_of * (long)PIECE) {
		long end = from + PIECE < n ? from + PIECE : n;
		int m = 0;

		memset(last, -1, sizeof(last));
		for (long i = from; i < end; ) {
			int before = last[t[i]], round = m - before;

			if (before >= 0 && m >= 2 * round && i + round <= end && !memcmp(in + m - round, t + i, (size_t)round * sizeof(int)) &&
					!memcmp(in + m - 2 * round, t + i, (size_t)round * sizeof(int))) {
				for (int j = m - round; j < m; j++)
					times[j]++;
				i += round;
				continue;
			}
			last[t[i]] = m;
			in[m] = t[i++];
			times[m++] = 1;
		}
		for (int i = 0; i < m; i++) {
			line_t *l = line + in[i];
			double w = floor(times[i] * weight + chance());

			if (l->n == l->room)
				l->when = grow(l->when, (size_t)(l->room = l->room ? l->room * 2 : 16) * sizeof(*l->when));
			l->when[l->n++] = (need_t){ ++moments, w > 65535 ? 65535 : (uint32_t)w };
			events++;
		}
	}
	free(t);
}

/* ---------------------------------------------------------------- one set */

static ways_t then(ways_t w, uint16_t l) { return l == w.new ? w : (ways_t){ l, w.new }; }
static int there(ways_t w, uint16_t l) { return l == w.new || l == w.old; }
static void play(set_t *s)		/* from the beginning: what the ways hold at each moment, and the misses */
{
	ways_t w = { NOBODY, NOBODY };

	s->misses = 0;
	for (int i = 0; i < s->n; i++) {
		s->before[i] = w;
		s->misses += there(w, s->e[i].line) ? 0 : s->e[i].w;
		w = then(w, s->e[i].line);
	}
	s->before[s->n] = w;
}
static void take_out(set_t *s, int l)
{
	int k = 0;

	for (int i = 0; i < s->n; i++)
		if (s->e[i].line != l)
			s->e[k++] = s->e[i];
	s->n = k;
}
static void put_in(set_t *s, int l)
{
	const need_t *when = line[l].when;
	int i = s->n - 1, j = line[l].n - 1, k = i + j + 1;

	s->n = k + 1;
	if (s->n >= s->room) {
		s->room = s->n + s->n / 4 + 64;
		s->e = grow(s->e, (size_t)s->room * sizeof(*s->e));
		s->before = grow(s->before, (size_t)s->room * sizeof(*s->before));
	}
	for (; j >= 0; k--)
		if (i >= 0 && s->e[i].t > when[j].t)
			s->e[k] = s->e[i--];
		else {
			s->e[k] = (event_t){ when[j].t, (uint16_t)l, (uint16_t)when[j].w };
			j--;
		}
}
/* the first event from i on that comes after moment t: steps that grow, and back in smaller ones */
static int after(const set_t *s, int i, uint32_t t)
{
	int step = 1;

	if (i >= s->n || s->e[i].t > t)
		return i;
	for (; i + step < s->n && s->e[i + step].t < t; step *= 2)
		i += step;
	for (; step; step /= 2)
		if (i + step < s->n && s->e[i + step].t < t)
			i += step;
	return i + 1;
}
/* how many more misses there would be with this line in this set */
static long more_with(const set_t *s, int l)
{
	const need_t *when = line[l].when, *end = when + line[l].n;
	long more = 0;

	for (int i = 0; when < end; ) {
		ways_t w;

		i = after(s, i, when->t);
		w = s->before[i];
		for (int same = 0; !same; ) {		/* w: what the ways hold with this line */
			uint32_t next;

			if (!there(w, (uint16_t)l))
				more += when->w;
			w = then(w, (uint16_t)l);
			next = ++when < end ? when->t : 0xffffffff;
			for (; i < s->n && s->e[i].t < next; i++) {
				const event_t *e = s->e + i;

				if ((same = w.new == s->before[i].new && w.old == s->before[i].old))
					break;
				more += ((long)!there(w, e->line) - !there(s->before[i], e->line)) * e->w;
				w = then(w, e->line);
			}
			if (when == end)
				return more;
		}
	}
	return more;
}

/* ---------------------------------------------------------------- the search */

static int threads = 1, next_set, over;
static pthread_barrier_t begins, ends;
static const fn_t *asked;			/* this function was taken out */
static long (*costs)[SETS];			/* [line of it][set] */

static void ask(void)
{
	for (int s; (s = __atomic_fetch_add(&next_set, 4, __ATOMIC_RELAXED)) < SETS; )
		for (int i = 0; i < asked->n * 4; i++)
			costs[i / 4][s + i % 4] = more_with(set + s + i % 4, asked->line[i / 4]);
}
static void *helper(void *nothing)
{
	for (;;) {
		pthread_barrier_wait(&begins);
		if (over)
			return nothing;
		ask();
		pthread_barrier_wait(&ends);
	}
}
static int crowd_of(const char *name, uint32_t at)
{
	char text[24];
	int tables = !strncmp(name, "cpu_mips:", 9), n = (int)strcspn(name, ":"), i = 0;

	if (tables)
		snprintf(text, sizeof(text), "table %u", at / TABLE);
	else
		snprintf(text, sizeof(text), "%.*s", n, name);
	while (i < crowds && strcmp(crowd[i].name, text))
		i++;
	if (i == crowds) {
		if (crowds == 64) {
			fprintf(stderr, "place: too many objects\n");
			exit(2);
		}
		strcpy(crowd[crowds].name, text);
		crowd[crowds++].most = tables ? TABLES : OBJECTS;
	}
	return i;
}
static void lie(const fn_t *f, int one)
{
	for (int i = 0; i < f->many; i++)
		crowd[f->crowd].there[(f->place + (uint32_t)i) % SETS] += one;
}
static int fits(const fn_t *f, uint32_t p, int one)	/* is there room for so many more? */
{
	for (int i = 0; i < f->many; i++)
		if (crowd[f->crowd].there[(p + (uint32_t)i) % SETS] + one > crowd[f->crowd].most)
			return 0;
	return 1;
}
/* Finds a new place for a function.  With heat a random number is taken off from each cost, so that a place is chosen the less often
 * the worse it is (that is the distribution of simulated annealing).  Gives back how many misses there are more or less. */
static long move(fn_t *f, double heat)
{
	double least = HUGE_VAL;
	long more = 0;

	lie(f, -1);
	for (int i = 0; i < f->n; i++) {
		set_t *s = set + set_of(f->line[i]);

		more -= s->misses;
		take_out(s, f->line[i]);
		play(s);
		more += s->misses;
	}
	asked = f;
	next_set = 0;
	pthread_barrier_wait(&begins);
	ask();
	pthread_barrier_wait(&ends);
	for (uint32_t p = 0; p < SETS; p++) {
		double c = heat > 0 ? heat * log(-log(chance())) : 0;

		if (!fits(f, p, 1))
			continue;		/* if none is free it stays where it was */
		for (int i = 0; i < f->n; i++)
			c += (double)costs[i][(p + line[f->line[i]].off) % SETS];
		if (c < least) {
			least = c;
			f->place = p;
		}
	}
	lie(f, 1);
	for (int i = 0; i < f->n; i++) {
		set_t *s = set + set_of(f->line[i]);

		more -= s->misses;
		put_in(s, f->line[i]);
		play(s);
		more += s->misses;
	}
	return more;
}
static double seconds(void)
{
	struct timespec t;

	clock_gettime(CLOCK_MONOTONIC, &t);
	return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}
static int number(const char *name, int usual)
{
	const char *v = getenv(name);

	return v && atoi(v) > 0 ? atoi(v) : usual;
}
int main(int n, char **v)
{
	static uint32_t best_places[8192];
	static long all[4096];
	static int hot[8192];
	double sum = 0, squares = 0, most = n > 2 ? atof(v[2]) : 0, from, heat, part;
	const char *begin = getenv("BEGIN");
	int part_of = number("PART", 8), used = 0, hots = 0, widest = 0, tries = 0, gone = 0;
	char name[80], text[200];
	long total = 0, best;
	unsigned a, b;
	pthread_t thread;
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
		fn[fns].many = (int)(b + 15) / 16;
		strcpy(fn[fns].name, name);
		fn[fns++].crowd = crowd_of(name, a);
	}
	fclose(f);
	srand48(atol(v[3]));
	if (begin && (f = fopen(begin, "r"))) {
		while (fgets(text, sizeof(text), f))
			for (int i = 0; *text != '#' && sscanf(text, "%79s %u", name, &a) == 2 && i < fns; i++)
				if (!strcmp(fn[i].name, name))
					fn[i].place = a % SETS;
		fclose(f);
	}
	for (int i = 5; i < n; i++) {
		double m = (double)(all[i] = trace_misses(v[i]));

		sum += m;
		squares += m * m;
	}
	for (int i = 0; i < fns; i++)
		used += fn[i].n > 0;
	if (!used) {
		fprintf(stderr, "place: nothing in the traces\n");
		return 2;
	}
	sum /= n - 5;
	fprintf(stderr, "%d traces, %d functions, misses a trace: %.0f, root of the mean square: %.0f\n", n - 5, used, sum, sqrt(squares / (n - 5)));
	if (most <= 0)
		return 0;

	from = seconds();
	for (int i = 5; i < n; i++)
		read_trace(v[i], part_of, part_of * sqrt((double)all[i] / sum));
	for (int i = 0; i < SETS; i++)			/* also one without a line has a moment before its end */
		set[i].before = grow(NULL, (size_t)(set[i].room = 1) * sizeof(*set[i].before));
	for (int i = 0; i < lines; i++)
		if (line[i].n)
			put_in(set + set_of(i), i);
	for (int i = 0; i < SETS; i++) {
		play(set + i);
		total += set[i].misses;
	}
	for (int i = 0; i < fns; i++) {			/* only what is in these pieces moves */
		int k = 0;

		for (int j = 0; j < fn[i].n; j++)
			if (line[fn[i].line[j]].n)
				fn[i].line[k++] = fn[i].line[j];
		if ((fn[i].n = k))
			hot[hots++] = i;
		widest = k > widest ? k : widest;
	}
	costs = grow(NULL, (size_t)(widest + 1) * sizeof(*costs));
	threads = number("THREADS", 1);
	pthread_barrier_init(&begins, NULL, (unsigned)threads);
	pthread_barrier_init(&ends, NULL, (unsigned)threads);
	for (int i = 1; i < threads; i++)
		if (pthread_create(&thread, NULL, helper, NULL))
			return 2;
	fprintf(stderr, "%ld times a line is needed in the pieces that count: %.0f\n", events, (double)total / (n - 5));

	/* Where too many lie to begin with, some have to go: first those that these pieces of the traces do not show, by chance */
	for (int i = 0; i < fns; i++)
		if (fn[i].line)
			lie(fn + i, 1);
	for (int seen = 0; seen < 2; seen++)
		for (int i = 0; i < fns; i++)
			if (fn[i].line && (fn[i].n > 0) == seen && !fits(fn + i, fn[i].place, 0)) {
				total += move(fn + i, seen ? 0 : 1);
				gone++;
			}
	for (int i = 0; i < fns; i++)
		best_places[i] = fn[i].place;
	fprintf(stderr, "%d were too many at their places: %.0f\n", gone, (double)total / (n - 5));

	best = total;
	heat = (double)total * 1e-5 * number("HEAT", 2);
	/* it cools down to a hundredth, and at the end there is no chance any more */
	for (; (part = (seconds() - from) / most) < 1; tries++) {
		int i = tries % hots, j = i + (int)(lrand48() % (hots - i)), h = hot[j];	/* all of them, each time in another order */

		hot[j] = hot[i];
		hot[i] = h;
		total += move(fn + h, part < .9 ? heat * pow(.01, part / .9) : 0);
		if (total < best) {
			best = total;
			for (int k = 0; k < fns; k++)
				best_places[k] = fn[k].place;
		}
	}
	over = 1;
	pthread_barrier_wait(&begins);
	fprintf(stderr, "%.1f times all functions: %.0f\n", (double)tries / hots, (double)best / (n - 5));
	if (!(f = fopen(v[4], "w")))
		return 2;
	for (int i = 0; i < fns; i++)
		if (fn[i].line)
			fprintf(f, "%s %u\n", fn[i].name, best_places[i]);
	return fclose(f) != 0;
}
