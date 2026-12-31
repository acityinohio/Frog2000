/* SPDX-License-Identifier: MIT
 *
 * t_follow.c: Follow (frog_follow.h, frog_screen.c) on the host: the real
 * entry and the real per-frame hooks against a simulated clock, stream and
 * panel, and the glass it gives, pixel by pixel (test/follow-host.sh).
 *
 * The panel as the console showed it: 344 lines, 49.06 to
 * 49.22 us a line, slower as it warms up, the scan-line counter at 1 for
 * about 25 lines round the blanking, 13 at the first visible line.
 * Reads work beside the 9 MHz stream, half a line off (seen on the console).
 * The same session's wakes came 150 to 400 us late, which made the build of
 * that day start its schedule again at every check: wake_lo, wake_hi.
 * ASSUMED: the drawing engine's time for the strips.
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "frog_hw.h"
#include "frog_sys.h"

static double T;                /* ticks, 459 a us */
static uint32_t regs[2][0x500 / 4];
static int restarted;           /* a start sequence: a new frame begins */
static volatile uint32_t *sim_reg(uint32_t a)
{
	if (a == 0xb8808234u)
		restarted = 1;
	return &regs[a >= 0xb8808000u && a < 0xb8808500u][(a & 0xfffu) % 0x500u / 4u];
}
static int wake_lo = 20, wake_hi = 80; /* us, how late a sleep ends */
static int sim_sleep(clockid_t c, int f, const struct timespec *ts, struct timespec *r)
{
	const double t = ((double)ts->tv_sec * 1e9 + ts->tv_nsec - 1e9) * 0.459;

	(void)c; (void)r;
	if (!f)
		T += t + 1e9 * 0.459;
	else if (t > T)
		T = t;
	T += 459. * (wake_lo + rand() % (wake_hi - wake_lo));
	return 0;
}
static int sim_time(clockid_t c, struct timespec *ts)
{
	const double ns = T / 0.459 + 1e9;

	(void)c;
	ts->tv_sec = (time_t)(ns / 1e9);
	ts->tv_nsec = (long)fmod(ns, 1e9);
	return 0;
}
#define clock_nanosleep sim_sleep
#define clock_gettime sim_time
#define frog_reg sim_reg
#ifndef FOLLOW_SRC              /* follow-host.sh: another tree's frog_screen.c, to compare */
#define FOLLOW_SRC "../src/frog_screen.c"
#else
#define FOLLOW_OLD
#endif
#include FOLLOW_SRC
#include "../../player/sf2000_pacer.c"
#undef clock_gettime
#undef clock_nanosleep

#define OFF 0xf0000000u         /* Count wraps early in the run */
#define US 459.
#define NW 60000
#define NS 60000

/* ---- the stream ---- */
static double wE[NW], wtw[NW];  /* L08 fall and line time of write n */
static int nw;                  /* writes begun */
static double cur_len;          /* of write nw - 1 */
static uint32_t geo_now;        /* 0x00c in force */
/* The stream leaves the reckoning, as the console's did: from
 * slip_ms on, slip_n frames are slip_lines lines longer each (- shorter). */
static double slip_lines, slip_t;
static int slip_ms, slip_n, slip_left;

static double tick_px(void)
{
	return (regs[0][0x3c8 / 4] >> 16 & 7u) ? 51. : 459. / 6.6;
}
static void stream(void)
{
	const uint32_t w = regs[1][0x00c / 4];

	if (!nw) {
		geo_now = w;
		wE[0] = 0;
		nw = 1;
	}
	if (restarted) {
		restarted = 0;
		geo_now = w;
		if (T > wE[nw - 1])
			wE[nw++] = T;
	}
	if ((w & 0xffffu) != (geo_now & 0xffffu))
		geo_now = w; /* a start sequence takes hold at once here */
	for (;;) {
		cur_len = (geo_now & 0xffffu) / 2. * (geo_now >> 16) * tick_px();
		wtw[nw - 1] = (geo_now & 0xffffu) / 2. * tick_px();
		if (slip_left && wE[nw - 1] > slip_ms * 1000. * US)
			cur_len += slip_lines * wtw[nw - 1];
		if (T < wE[nw - 1] + cur_len)
			return;
		wE[nw] = wE[nw - 1] + cur_len;
		if (slip_left && wE[nw - 1] > slip_ms * 1000. * US) {
			slip_left--;
			slip_t = wE[nw];
		}
		nw++;
		geo_now = w;
	}
}
/* ---- the panel ---- */
static double sm[NS];           /* the start of refresh k */
static int irq_pct;             /* per 1000 looks at L08 while polling */
static int nsm, badpct, bad_from_ms, mute_from_ms;
static double line_at(double t)
{
	int lo = 0, hi = nsm - 1;

	while (lo < hi) {
		const int m = (lo + hi + 1) / 2;

		if (sm[m] <= t)
			lo = m;
		else
			hi = m - 1;
	}
	return (t - sm[lo]) / ((sm[lo + 1] - sm[lo]) / 344.);
}
static unsigned gscan(double t)
{
	const int l = (int)line_at(t);

	if (mute_from_ms && T > mute_from_ms * 1000. * US)
		return 0;
	if (badpct && T >= bad_from_ms * 1000. * US && rand() % 100 < badpct)
		return (unsigned)rand() & 0xffffu;
	return l < 14 || l > 332 ? 1u : (unsigned)l;
}
/* ---- frog_panel.c, frog_hw.c stand-ins ---- */
uint32_t frog_panel_count(void) { T += 15; stream(); return (uint32_t)(int64_t)T + OFF; }
uint32_t frog_panel_rate_q16(void) { return 459u << 16; }
uint32_t frog_panel_inv_q32(void) { return (uint32_t)((1ull << 48) / (459ull << 16)); }
int frog_panel_init(void) { return 0; }
void frog_panel_calib_widths(uint32_t *a, uint32_t *b) { *a = *b = 1; }
static int l08_dead_ms;
int frog_panel_l08(void) { T += 30; stream(); return (l08_dead_ms && T > l08_dead_ms * 1000. * US) || T >= wE[nw - 1] + 36 * wtw[nw - 1]; }
int frog_panel_wait_level(int l, uint32_t max) { double t0 = T; while (frog_panel_l08() != l) if (T - t0 > max * US) return -110; return 0; }
int frog_panel_wait_fall(uint32_t max, uint32_t *e)
{
	double t0 = T, n;

	stream();
	n = wE[nw - 1] + cur_len;
	if (n - t0 > max * US) { T = t0 + max * US; stream(); return -110; }
	T = n + rand() % 60;
	stream();
	if (e) *e = (uint32_t)(int64_t)T + OFF;
	return 0;
}
int frog_panel_poll_fall(uint32_t max, uint32_t *e, uint32_t *b)
{
	const double t0 = T;
	double h = T;
	int seen = 0;

	for (;;) {
		if (irq_pct && rand() % 1000 < irq_pct)
			T += (5 + rand() % 60) * US; /* an interrupt */
		if (!frog_panel_l08()) {
			*e = (uint32_t)(int64_t)(seen ? (h + T) / 2 : T) + OFF; *b = (uint32_t)((T - h) / 2);
			return !seen;
		}
		seen = 1; h = T - 30;
		if (T - t0 >= max) { *e = (uint32_t)(int64_t)h + OFF; return -110; }
	}
}
uint32_t frog_panel_irq_save(void) { return 0; }
void frog_panel_irq_restore(uint32_t s) { (void)s; }
void frog_panel_pads_gpio(void) {}
void frog_panel_pads_prgb(void) {}
void frog_panel_cmd(uint8_t c) { (void)c; }
void frog_panel_data(uint8_t d) { (void)d; }
void frog_panel_window_ramwr(unsigned w, unsigned h) { (void)w; (void)h; T += 10 * US; }
void frog_panel_read(uint8_t cmd, uint8_t *d, unsigned n) { unsigned v = gscan(T + 3 * US); (void)cmd; (void)n; d[0] = 0; d[1] = (uint8_t)(v >> 8); d[2] = (uint8_t)v; T += 9 * US; }
int frog_panel_txn_short(int m, unsigned w, unsigned h, uint32_t b, int *late) { (void)m; (void)w; (void)h; (void)b; *late = 0; if (frog_panel_l08()) return -11; T += 22 * US; return 22; }
static int txn_reads;
int frog_panel_txn_gscan(unsigned w, unsigned h, uint32_t b, uint16_t ab[2], uint32_t *rc, int *late)
{
	(void)w; (void)h; (void)b; *late = 0;
	if (frog_panel_l08()) return -11;
	txn_reads++;
	*rc = (uint32_t)(int64_t)(T + 9 * US) + OFF;
	ab[0] = (uint16_t)gscan(T + 9 * US); ab[1] = (uint16_t)gscan(T + 18 * US);
	T += 42 * US;
	return 42;
}
int frog_flip_active(void) { return 1; }
int frog_flip_relatch(int i, uint32_t m) { (void)i; (void)m; return 0; }
int frog_scanout_home_relatch(uint32_t m) { (void)m; return 0; }
void frog_mark(const char *f, ...) { (void)f; }
uint64_t frog_now_us(void) { return (uint64_t)(T / US) + 1000000u; }

/* ---- a player ---- */
static struct frog_follow_page pg[NW], pend, onpage; /* onpage: what the engine made of pend */
static int page_of[NW], npg, pend_on, last_tgt, follow;
static double ge_done, ge_us;
static uint32_t kept_n[3]; static int kept_ok[3], bad_read; /* what the copies really hold */

/* The drawing engine: the page's lists as the player sends them (frog_follow_list()
 * and the words of frog_follow_nodes()), with the faults that a stretch and
 * copies in one list could meet (theories: the console has shown none).  What
 * is on the page afterwards goes to o, in the order in which it landed. */
enum { SOUND, ORDER, MATRIX, POSITION };
static int engine_fault, engine_way = 2;
static void engine(const struct frog_follow_page *p, uint32_t g, struct frog_follow_page *o)
{
#ifdef FOLLOW_OLD
	*o = *p; (void)g;
#else
	static uint32_t w[FROG_FOLLOW_NODES_MAX];
	static const uint32_t src[3] = { 0x1000000, 0x2000000, 0x3000000 };
	struct frog_follow_list l;
	unsigned i, k, n, lists, copies = 0;
	int stretches = 0;

	*o = *p; o->rects = 0;
	for (lists = 0; frog_follow_list(p, g, engine_way, lists, &l); lists++) {
		int matrix = l.base, late = l.base && engine_fault == ORDER;

		stretches += l.base + 100 * l.keep;
		if (l.base && !late) { o->r[o->rects] = p->r[0]; o->r[o->rects++].frame = g; }
		n = frog_follow_nodes(p, &l, engine_way, 0x500000, src, w);
		for (i = 0; i < n; ) {
			if (w[i] == 0x81005402u && !w[i + 1] && !w[i + 2]) { matrix = 0; i += 3; continue; }
			k = (w[i + 4] >> 24) - 1u;
			if (w[i] != 0x02000307u || w[i + 2] != 0x500000 || k > 2u ||
			    ((w[i + 4] & 0xffffffu) / 2 + (w[i + 8] >> 16) * 320 + (w[i + 8] & 0xffffu)) !=
			    (w[i + 6] >> 16) * 320 + (w[i + 6] & 0xffffu))
				bad_read++;
			copies++;
			if (!(matrix && engine_fault == MATRIX) && !(w[i + 8] && engine_fault == POSITION)) {
				__typeof__(o->r[0]) *r = &o->r[o->rects++];

				r->x = w[i + 6] & 0xffffu; r->y = w[i + 6] >> 16;
				r->w = w[i + 7] & 0xffffu; r->h = w[i + 7] >> 16;
				r->frame = kept_n[k];
			}
			i += 9;
		}
		if (late) { o->r[o->rects] = p->r[0]; o->r[o->rects++].frame = g; }
	}
	/* everything once, whatever the way */
	if (lists != (engine_way == 1 ? 1u : 2u) || stretches != 100 + (p->r[0].frame == g) ||
	    copies != (unsigned)p->rects - (p->r[0].frame == g))
		bad_read++;
#endif
}

static double latch(int n) { return wE[n] + 36 * wtw[n] + 281 * US; }
static void settle(int wait)
{
	int n;

	stream();
	if (!pend_on || (last_tgt >= 0 && (last_tgt >= nw || T < latch(last_tgt))))
		return;
	if (T < ge_done) {
		if (!wait)
			return;
		T = ge_done;
		stream();
	}
	n = T < latch(nw - 1) ? nw - 1 : nw;
	if (n <= last_tgt)
		n = last_tgt + 1;
	pg[npg] = onpage;
	page_of[n] = npg++;
	last_tgt = n;
	pend_on = 0;
	frog_screen_frame();
	if (frog_screen_follow_pages())
		frog_screen_follow_commit(&pend);
}
/* us of game work a frame: 0 even; 2 Star Fox play, 3 its power-on run run (the
 * console's quantiles, in random order; of the first Super NES core, which said
 * 59.9227 pictures a second: the one of today is faster and says 60.0988) */
static double work(int kind)
{
	static const double q[] = { 0, .1, .5, .9, .99, 1 };
	static const double w2[] = { 7500, 8600, 11000, 16050, 19170, 23430 };
	static const double w3[] = { 5000, 6000, 9270, 19810, 27760, 46640 };
	const double *w = kind == 3 ? w3 : w2, x = (rand() % 100000) / 1e5;
	int i;

	if (!kind)
		return 9500 + rand() % 2500;
	if (kind == 9)
		return 3600 + rand() % 500;
	for (i = 0; x > q[i + 1]; i++)
		;
	return w[i] + (w[i + 1] - w[i]) * (x - q[i]) / (q[i + 1] - q[i]) - 900;
}
static int fails, trim;
static int geo_off;             /* the picture starts so many half lines later */
static int page_late;           /* pages come to the glass a stream frame later */
static double jit;              /* the panel's refreshes wander: lines, rms, each */
static unsigned seed = 1;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("  FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

struct res { double after, back; double wrong, big, dist, hitch, rep, skips, late, lat, rskip, late1, gap; int follow, frames; };
static double waited; static long waits; /* for the base of the page, us */
static int stall_ms;            /* the engine stops once, after 8 s, for so long */
static long copies, copies_max, bytes, bytes_max, composed;

/* fps, seconds, line time (us), drift (ppm/s), work, all pixels of a refresh or one in 35 */
static struct res run(double fps, int secs, double tp0, double ppm_s, int kind, int full, int want, int flip)
{
	struct res o = { 0 };
	double t, walk = 0, t0, last_end = 0;
	struct sf2000_pacer pacer;
	struct timespec now, wake;
	const int sx = full ? 1 : 5, sy = full ? 1 : 7;
	uint32_t g = 0;
	int late = 0, stalled = 0, rest = 0;
	int n, k, x, y, cur_p = -1, skip = 0, w0;
	long tot = 0, bad = 0, refr = 0, big = 0, hitch = 0, rep = 0, lates = 0;
	int64_t was = -1;
	static double born[NW];
	double lat = 0, after = 0;
	int n_after = 0;

	srand(seed);
	memset(regs, 0, sizeof(regs)); memset(page_of, -1, sizeof(page_of)); memset(kept_ok, 0, sizeof(kept_ok));
	memset(&fo, 0, sizeof(fo)); memset(&fs, 0, sizeof(fs)); memset(failed, 0, sizeof(failed));
	memset(&fw, 0, sizeof(fw)); fw.why = "-"; copies = copies_max = bytes = bytes_max = composed = 0; guard_state = 0; cur = 0; cur_v = 304; cur_h = 444; fo_run = 0; fo_no = 0;
	regs[1][0x00c / 4] = 304u << 16 | 888u; regs[1][0x010 / 4] = 0x00040378u;
	slip_left = slip_ms ? slip_n : 0; slip_t = 0;
	nw = npg = pend_on = nsm = bad_read = restarted = 0; last_tgt = -1; T = 5000; txn_reads = 0;
	t = -40000. * US;
	for (t += rand() % 17000 * US; nsm < NS - 2 && t < (secs + 3) * 1e6 * US; nsm++) {
		sm[nsm] = t;
		walk = walk * .995 + ((rand() % 2001) / 1000. - 1) * 40e-6;
		t += 344 * tp0 * US * (1 + ppm_s * 1e-6 * (t > 0 ? t : 0) / (1e6 * US) + walk) +
		     jit * tp0 * US * ((rand() % 2001) / 1000. - 1) * 1.7320508;
	}
	stream();
	frog_screen_follow_want(want, flip);
#ifndef FOLLOW_OLD
	frog_screen_follow_trim(trim);
#endif
	n = frog_screen_enter(FROG_SCREEN_SMOOTH, fps);
	CHECK(n == 0, "enter r=%d code=%s", n, frog_screen_code());
	follow = o.follow = frog_screen_follow_on();
	stream();
	w0 = nw + 60; t0 = T;
	(void)sim_time(CLOCK_MONOTONIC, &now); sf2000_pacer_init(&pacer, (int64_t)(1e9 / fps), &now);
	while (T < secs * 1e6 * US && npg < NW - 8 && nw < NW - 8) {
		double w = work(kind), b = T;
		int keep = 1, i;

		if (skip)
			w *= .6;        /* audio only: no picture */
		T += w * US; stream();
		if (!skip) {
			g++; born[g] = b;
			settle(1);      /* flip_prepare, after the staging sync */
			o.skips += pend_on;
			if (frog_screen_follow_pages()) {
				keep = frog_screen_follow_compose(g, &pend);
				for (i = 0; i < pend.rects; i++)
					if (pend.r[i].frame != g && !(kept_ok[pend.r[i].frame % 3] && kept_n[pend.r[i].frame % 3] == pend.r[i].frame))
						bad_read++;
				if (keep) engine(&pend, g, &onpage); else onpage = pend;
				kept_ok[g % 3] = keep; kept_n[g % 3] = g;
				frog_screen_follow_kept(g, keep);
				ge_us = keep && engine_way == 1 ? 1600 : 800;
				rest = keep && engine_way > 1;
				i = 88 + 36 * (pend.rects - 1) + (keep ? 88 : 0); /* the engine's nodes */
				composed++; copies += pend.rects - 1; bytes += i;
				if (pend.rects - 1 > copies_max) copies_max = pend.rects - 1;
				if (i > bytes_max) bytes_max = i;
			} else {
				memset(&pend, 0, 16); pend.rects = 1; pend.r[0].x = pend.r[0].y = 0; pend.r[0].w = 320; pend.r[0].h = 240; pend.r[0].frame = g; onpage = pend;
				ge_us = 800;
			}
			pend_on = 1; ge_done = T + ge_us * US;
		}
		T += 600 * US; stream();        /* audio, bookkeeping */
		if (rest) {     /* the second list: follow_finish() */
			rest = 0;
			waited += T < ge_done ? (ge_done - T) / US : 0; waits++;
			if (T < ge_done) T = ge_done;
			T += 30 * US; ge_done = T + 800 * US; stream();
		}
		if (stall_ms && !stalled && T > 8e6 * US) {
			/* the player's ge_fault(): one short wait, then plain pages */
			stalled = 1; pend_on = 0; T += stall_ms * 1000 * US; stream();
			frog_screen_follow_fail("engine");
		}
		(void)sim_time(CLOCK_MONOTONIC, &now);
		if (last_end && (T - last_end) / US / 1000 > o.gap) o.gap = (T - last_end) / US / 1000;
		last_end = T;
		if (frog_screen_follow_on()) { /* player.c, follow_step() */
			const int64_t ns = frog_screen_follow_align((int64_t)now.tv_sec * 1000000000 + now.tv_nsec,
				(int64_t)pacer.deadline.tv_sec * 1000000000 + pacer.deadline.tv_nsec) +
				(int64_t)pacer.deadline.tv_sec * 1000000000 + pacer.deadline.tv_nsec;

			pacer.deadline.tv_sec = ns / 1000000000; pacer.deadline.tv_nsec = ns % 1000000000;
			late = !sf2000_pacer_step(&pacer, &now, &wake);
			if (!late) {
				settle(1);
#ifndef FOLLOW_OLD
				{
					int64_t w1;

					(void)sim_time(CLOCK_MONOTONIC, &now);
					w1 = frog_screen_follow_lead((int64_t)now.tv_sec * 1000000000 + now.tv_nsec,
						(int64_t)pacer.deadline.tv_sec * 1000000000 + pacer.deadline.tv_nsec);
					wake.tv_sec = w1 / 1000000000; wake.tv_nsec = w1 % 1000000000;
				}
#endif
				(void)sim_sleep(0, 1, &wake, NULL); stream();
			}
			else if (frog_screen_follow_settle_now()) settle(1);
			if (frog_screen_follow_on()) {
				if (frog_screen_follow_wake(late, pend_on)) pend_on = 0;
				if (!late) settle(1);
			}
		} else {
			late = !sf2000_pacer_step(&pacer, &now, &wake);
			if (!late) { settle(1); (void)sim_sleep(0, 1, &wake, NULL); stream(); settle(1); }
			(void)frog_screen_poll();
		}
		{ const uint64_t l = sf2000_pacer_last_late_ns(&pacer) / 1000;
		lates += l > 0;
		skip = l > 1e6 / fps / 4 && !skip;
		o.rskip += skip;
		o.late1 += l > 1000; }
		o.frames++;
	}
	for (n = 0; n < nw; n++) {
		if (page_of[n] >= 0) cur_p = page_of[n];
		else if (n > w0 && n < nw - 2) rep++;
		page_of[n] = cur_p;
	}
	for (k = 0; k < nsm - 1 && sm[k + 1] < wE[nw - 2]; k++) {
		const double lt = (sm[k + 1] - sm[k]) / 344.;
		static uint32_t f[240][320];
		uint32_t lo = ~0u, hi = 0;
		int c0 = 0, m = 0, w = 0;
		uint32_t main_f;

		if (sm[k] < wE[w0]) continue;
		if (full && k % 7) continue;
		for (y = 0; y < 240; y += sy)
			for (x = 0; x < 320; x += sx) {
				const double ts = sm[k] + (13.5 + (flip ? x : 319 - x)) * lt;
				uint32_t v; const struct frog_follow_page *p; int i;

				while (w < nw - 1 && wE[w + 1] + (46 + geo_off / 2. + y) * wtw[w + 1] + x * 51. <= ts) w++;
				while (w > 0 && wE[w] + (46 + geo_off / 2. + y) * wtw[w] + x * 51. > ts) w--;
				i = page_of[w > page_late ? w - page_late : w];
				p = &pg[i < 0 ? 0 : i];
				v = p->rects ? p->r[0].frame : 0;
				for (i = p->rects - 1; i > 0; i--)
					if (x >= p->r[i].x && x < p->r[i].x + p->r[i].w && y >= p->r[i].y && y < p->r[i].y + p->r[i].h) { v = p->r[i].frame; break; }
				f[y][x] = v; m++;
				if (v < lo) lo = v;
				if (v > hi) hi = v;
			}
		/* the frame most of the refresh shows (slivers of both neighbours can
		 * be in one refresh) */
		main_f = lo;
		for (; lo <= hi; lo++) {
			int c1 = 0;

			for (y = 0; y < 240; y += sy) for (x = 0; x < 320; x += sx) c1 += f[y][x] == lo;
			if (c1 > c0) { c0 = c1; main_f = lo; }
		}
		c0 = 0;
		for (y = 0; y < 240; y += sy) for (x = 0; x < 320; x += sx) c0 += f[y][x] != main_f;
		if (slip_t && sm[k] > slip_t && sm[k] < slip_t + 2e6 * US) {
			const double q = 100. * c0 / m;

			if (q > 2.5) o.back = (sm[k] - slip_t) / (1e6 / 59.2 * US) + 1; /* refreshes until it is good again */
			if (sm[k] > slip_t + 12e6 / 59.2 * US) { after += q; n_after++; }
		}
		refr++; tot += m; bad += c0; big += c0 * 50 > m; /* > 2 % */
		if (full && c0 && (double)c0 / 240 > o.dist) o.dist = (double)c0 / 240; /* mean width of the sliver, pixels */
		if (was >= 0 && !full && (int64_t)main_f - was != 1) hitch++;
		was = main_f;
		lat += (sm[k] + (13 + 160) * lt - born[main_f]) / US / 1000;
	}
	o.after = n_after ? after / n_after : 0;
	o.wrong = 100. * bad / tot; o.big = 100. * big / refr; o.hitch = hitch * 60. / (T - t0) * 1e6 * US; o.rep = rep * 60. / (T - t0) * 1e6 * US;
	o.late = 100. * lates / o.frames; o.late1 *= 100. / o.frames; o.rskip *= 60. / (T - t0) * 1e6 * US; o.lat = lat / refr; o.skips = o.skips * 60. / (T - t0) * 1e6 * US;
	CHECK(!bad_read, "a page read a copy that was not there, %d times", bad_read);
	return o;
}
static void show(const char *nm, struct res r)
{
	char b[1000];

	frog_screen_follow_summary(b, sizeof(b));
	printf("%-34s follow=%d wrong %.3f%% (>2%%: %.1f%%) sliver %.2f px hitch %.1f/min repeat %.1f/min replaced %.1f/min late %.1f%% (>1 ms %.1f%%) not drawn %.1f/min delay %.1f ms gap %.0f ms copies %ld/%ld bytes %ld/%ld\n    %s\n",
	       nm, r.follow, r.wrong, r.big, r.dist, r.hitch, r.rep, r.skips, r.late, r.late1, r.rskip, r.lat, r.gap, composed ? copies / composed : 0, copies_max, composed ? bytes / composed : 0, bytes_max, b);
}
/* The stream slips in the middle of a game: how long until the refreshes are
 * whole again, and how much is wrong from the 12th refresh to 2 s after. */
static void slips(void)
{
	static const double L[] = { 3, 12, 30, 100, 170, -3, -12, -30, -100 };
	static const struct { double fps; int kind; const char *nm; } G[] = {
		{ 59.9227, 0, "SNES" }, { 60.0, 9, "NES, light" }, { 59.9227, 2, "Star Fox" } };
	unsigned i, g;

	wake_lo = 330; wake_hi = 430;   /* the console's */
	for (g = 0; g < 3; g++)
		for (i = 0; i < sizeof(L) / sizeof(L[0]); i++) {
			double back = 0, after = 0;
			int off = 0;
			struct res r;

			for (seed = 1; seed <= 6; seed++) {
				slip_ms = 5000 + (int)seed * 13; slip_n = 1; slip_lines = L[i];
				r = run(G[g].fps, 9, 49.14, 17, G[g].kind, 0, 1, 0);
				if (r.back > back) back = r.back;
				after += r.after / 6;
				off += fw.off;
			}
			printf("%-10s slip %+4.0f lines: over 2.5 %% wrong for %3.0f refreshes at most, then %5.2f %% wrong; Follow off %d of 6\n",
			       G[g].nm, L[i], back, after, off);
#ifndef FOLLOW_OLD
			CHECK(!off && after < (G[g].kind == 2 ? 2.5 : .5) && (G[g].kind == 2 || back <= (fabs(L[i]) < 40 ? 12 : 30)), "slip");
#endif
		}
	/* two and three frames in a row that slip: the second slip comes while the
	 * search for the first is on, and what that has struck out is no longer true */
	for (g = 0; g < 4; g++) {
		static const double M[] = { 6, 12, 24, 30, 48, -6, -12, -24, -30, -48 };
		double back = 0;
		int off = 0, n = 0;

		wake_lo = g & 1 ? 330 : 8; wake_hi = g & 1 ? 430 : 12; /* the console's, the simulated one's */
		for (i = 0; i < sizeof(M) / sizeof(M[0]); i++)
			for (seed = 1; seed <= 12; seed++, n++) {
				struct res r;

				slip_ms = 2000 + (int)seed * 13; slip_n = 2 + (int)g / 2; slip_lines = M[i];
				r = run(G[~g & 1].fps, 5, 49.14, 17, G[~g & 1].kind, 0, 1, 0);
				if (r.back > back) back = r.back;
				off += fw.off;
			}
		printf("%-10s %d slips in a row, wakes %d us late: over 2.5 %% wrong for %3.0f refreshes at most; Follow off %d of %d\n",
		       G[~g & 1].nm, slip_n, wake_lo, back, off, n);
#ifndef FOLLOW_OLD
		CHECK(!off && back <= 20, "slips in a row");
#endif
	}
	wake_lo = 330; wake_hi = 430;
	seed = 1; slip_ms = 3000;
	/* a stream that is a little slow (0.03 lines a frame, 90 ppm), and one
	 * that slips 2 lines a frame for a second */
	slip_n = 100000; slip_lines = .03; { struct res r = run(59.9227, 20, 49.14, 17, 0, 0, 1, 0); show("the stream 90 ppm slow", r); CHECK(!fw.off && r.wrong < .5, "slow"); }
	slip_n = 60; slip_lines = 2; { struct res r = run(59.9227, 20, 49.14, 17, 0, 0, 1, 0); show("60 slips of 2 lines", r); CHECK(!fw.off && r.wrong < 1.5, "60 slips"); }
	slip_ms = 0;
	irq_pct = 5; { struct res r = run(59.9227, 20, 49.14, 17, 0, 0, 1, 0); show("interrupts while polling", r); CHECK(!fw.off && !fs.slips && r.wrong < .5, "irq"); } irq_pct = 0;
	l08_dead_ms = 5000; { struct res r = run(59.9227, 20, 49.14, 17, 0, 0, 1, 0); show("L08 stays high after 5 s", r); CHECK(fw.off && !strcmp(fw.why, "edge") && r.gap < 30, "no edge"); } l08_dead_ms = 0;
	wake_lo = 20; wake_hi = 80;
}
int main(int argc, char **argv)
{
	/* the native sizes only set the rate: every page is 320 x 240 */
	static const struct { const char *nm; double fps; } S[] = {
		{ "GB 160x144", 59.7275 }, { "GBA 240x160", 59.7275 }, { "SNES 256x224", 60.0988 }, { "MD 320x224", 59.9227 }, { "NES 256x240", 60.0988 },
		{ "PCE 256x240", 59.82 } };
	/* its core rounds the PC Engine's rate: 21.477 MHz, 1365 x 263 */
	const double pce = 315e6 / 88 * 6 / (1365 * 263);
	unsigned i, d;
	struct res r;

	if (argc > 1 && !strcmp(argv[1], "slips")) { slips(); return printf("%s\n", fails ? "FAILED" : "ok"), fails != 0; }
	/* t_follow trim [the panel's wander [pages late]]: the trim swept */
	if (argc > 1 && !strcmp(argv[1], "trim")) {
		wake_lo = 330; wake_hi = 430;
		jit = argc > 2 ? atof(argv[2]) : 0;
		page_late = argc > 3;
		for (i = 1; i < 5; i++)
			for (trim = -16; trim <= 16; trim += 2) {
				r = run(S[i].fps, 12, 49.14, 17, 0, 1, 1, 0);
				(void)frog_screen_follow_summary((char[1200]){0}, 1200);
				printf("%-12s trim %+3d: %.3f %% wrong, sliver %.2f px, read error %.2f lines rms\n", S[i].nm, trim, r.wrong, r.dist, sqrt(fs.e_n ? fs.e_sq / 256. / fs.e_n : 0));
			}
		return 0;
	}
	/* t_follow ways: one engine list a page against two, the console's wakes */
	if (argc > 1 && !strcmp(argv[1], "ways")) {
		static const struct { const char *nm; double fps; int kind; } K[] = {
			{ "SNES", 59.9227, 0 }, { "NES, light", 60.0988, 9 }, { "Star Fox play", 59.9227, 2 }, { "Star Fox power-on run", 59.9227, 3 } };

		wake_lo = 330; wake_hi = 430;
		for (i = 0; i < 4; i++)
			for (engine_way = 1; engine_way <= 2; engine_way++) {
				waited = 0; waits = 0;
				r = run(K[i].fps, 60, 49.14, 17, K[i].kind, 0, 1, 0);
				printf("%-14s lists %d: wait for the base %3.0f us, late %.2f%% (>1 ms %.2f%%), not drawn %.1f/min, hitch %.1f/min, repeat %.1f/min, wrong %.2f%%, delay %.1f ms, whole %u\n",
				       K[i].nm, engine_way, waits ? waited / waits : 0, r.late, r.late1, r.rskip, r.hitch, r.rep, r.wrong, r.lat, fs.whole + fo.st.plain);
			}
		return 0;
	}
	if (argc > 1 && strcmp(argv[1], "rates")) goto fox;
	for (i = 0; i < sizeof(S) / sizeof(S[0]); i++) {
		const int own = i != 5;
		unsigned h, v;

		CHECK(frog_screen_follow_total(S[i].fps, &h, &v) == 0 && h >= 444 && v >= 304 &&
		      fabs(9e6 / (h * v * (own ? S[i].fps : pce)) - 1) < (own ? 20e-6 : 41e-6), "%s: no total", S[i].nm);
	}
	{
		unsigned h, v;

		CHECK(frog_screen_follow_total(60.0, &h, &v) == 0, "60 Hz");
		CHECK(frog_screen_follow_total(50.0, &h, &v) < 0, "50 Hz matched");
		/* between two rows: no game gets another machine's rate */
		CHECK(frog_screen_follow_total(59.85, &h, &v) < 0 && frog_screen_follow_total(59.96, &h, &v) < 0, "a rate of nobody matched");
	}
	if (argc > 1 && !strcmp(argv[1], "rates")) return printf("%s\n", fails ? "FAILED" : "ok"), fails != 0;
	/* every pixel of every 7th refresh, the panel drifting either way */
	for (i = 0; i < sizeof(S) / sizeof(S[0]); i++)
		for (d = 0; d < 2; d++) {
			seed = 1 + i * 2 + d;
			r = run(S[i].fps, 12, d ? 49.227 : 49.063, d ? -40 : 40, 0, 1, 1, 0);
			show(S[i].nm, r);
			CHECK(r.follow && r.wrong < .7 && r.dist < 7, "%s", S[i].nm);
		}
	seed = 1;
	r = run(59.9227, 8, 49.14, 17, 0, 1, 1, 1); show("the other scan direction (flip)", r); CHECK(r.wrong < 1, "flip");
#ifndef FOLLOW_OLD
	/* an engine whose stretch lands late or spoils the copies after it in
	 * its list, or that wants a copy's place in the address */
	for (engine_fault = ORDER; engine_fault <= POSITION; engine_fault++)
		for (engine_way = 1; engine_way <= 3; engine_way++) {
			static const char *const F[] = { "", "stretch lands last", "copies after a stretch lost", "copies with a position lost" };
			const int good = engine_fault == POSITION ? engine_way == 3 : engine_way > 1;

			r = run(59.9227, 8, 49.14, 17, 0, 0, 1, 0);
			printf("%-28s way %d: %.2f%% wrong\n", F[engine_fault], engine_way, r.wrong);
			CHECK(good ? r.wrong < 1 : r.wrong > 10, "%s, way %d", F[engine_fault], engine_way);
		}
	engine_fault = SOUND; engine_way = 2;
#endif
	r = run(59.9227, 60, 49.063, 17, 0, 0, 0, 0); show("plain Smooth", r); CHECK(!r.follow && r.wrong > 20, "plain");
	r = run(59.9227, 180, 49.063, 17, 0, 0, 1, 0); show("3 min of warming up", r); CHECK(r.wrong < 1 && r.big < 4 && r.hitch < 60, "long");
	/* late wakes cost a read here and there, and nothing else */
	{
		static const int W[][2] = { { 100, 300 }, { 150, 400 }, { 150, 3000 }, { 900, 3000 } };

		for (i = 0; i < 4; i++) {
			char nm[40];

			wake_lo = W[i][0]; wake_hi = W[i][1];
			r = run(59.9227, 45, 49.063, 17, 0, 0, 1, 0);
			snprintf(nm, sizeof(nm), "wakes %d to %d us late", wake_lo, wake_hi); show(nm, r);
			CHECK(r.follow && !fw.off && !fs.losts && !fs.snaps && fs.ok * 100 > fs.frames * 95 && r.wrong < 1.5 && r.hitch < 60, "%s", nm);
		}
		wake_lo = 20; wake_hi = 80;
	}
	/* entries at every phase of the panel (the first reads can meet its
	 * blanking) and at every panel rate */
	{
		unsigned bad = 0, off = 0;

		for (seed = 1; seed <= 200; seed++) {
			r = run(59.9227, 6, 49.06 + seed % 41 * .004, 5, 0, 0, 1, 0);
			off += !r.follow || fw.off;
			bad += r.wrong > 4;
		}
		printf("200 entries: %u with a tear, %u without Follow\n", bad, off);
		CHECK(!bad && !off, "entries");
	}
	slips();
	seed = 1;
	/* what the trim is for: the picture starts 4 lines later or earlier */
	for (geo_off = -8; geo_off <= 8; geo_off += 16) {
		double w0;

		trim = 0; w0 = run(59.9227, 6, 49.14, 17, 0, 1, 1, 0).wrong;
		trim = geo_off; r = run(59.9227, 6, 49.14, 17, 0, 1, 1, 0);
		printf("the picture %+d half lines off: %.2f %% wrong, with the trim %.2f %%\n", geo_off, w0, r.wrong);
		CHECK(w0 > .3 && r.wrong < .2, "trim");
	}
	geo_off = trim = 0;
	badpct = 2; bad_from_ms = 1500;
	r = run(59.9227, 60, 49.14, 17, 0, 0, 1, 0); show("2 % of the reads wrong", r); CHECK(r.follow && !fw.off && r.wrong < 1.5, "bad 2");
	badpct = 100; bad_from_ms = 0;
	r = run(59.9227, 30, 49.14, 17, 0, 0, 1, 0); show("all reads wrong", r); CHECK(!r.follow && cur_h == 444, "bad 100"); badpct = 0;
	/* whole frames in the same stream: no worse than plain Smooth */
	mute_from_ms = 10000; r = run(59.9227, 90, 49.14, 17, 0, 0, 1, 0); show("reads stop after 10 s", r); CHECK(r.follow && r.hitch < 60 && r.wrong < 35 && fw.off, "mute"); mute_from_ms = 0;
	stall_ms = 45; r = run(59.9227, 40, 49.14, 17, 0, 0, 1, 0); show("the engine stops once", r); CHECK(fw.off && !strcmp(fw.why, "engine") && r.gap < 100 && r.rep < 10 && r.wrong < 35, "stall"); stall_ms = 0;
fox:
	/* a game that often has no time to spare: not more late frames */
	for (d = 2; d < 4; d++) {
		struct res p = run(59.9227, 120, 49.14, 5, (int)d, 0, 0, 0);

		show(d == 2 ? "Star Fox play, plain Smooth" : "Star Fox power-on run, plain Smooth", p);
		r = run(59.9227, 120, 49.14, 5, (int)d, 0, 1, 0);
		show(d == 2 ? "Star Fox play, Follow" : "Star Fox power-on run, Follow", r);
		/* a late frame waits for the base of its page */
		CHECK(r.follow && r.late <= p.late + 1.5 && r.rep <= p.rep + 5 && r.wrong < p.wrong, "Star Fox %u", d);
	}
	return printf("%s\n", fails ? "FAILED" : "ok"), fails != 0;
}
