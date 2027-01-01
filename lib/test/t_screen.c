/* SPDX-License-Identifier: MIT
 *
 * t_screen.c: host tests of the screen code's arithmetic (docs/design.md 6.11):
 * Count calibration, the guard's tick ratios, the scan-line fit (synthetic
 * and against the six surveys the console logged,
 * t_gscan_dev.inc), and what a card with the files of an earlier round
 * does.  Built and run by test/display-host.sh, which compiles the
 * sources with FROG_HOST and FROG_SD in a private directory.  It proves the
 * arithmetic, not the device.
 */
#define _GNU_SOURCE
#include "frog_panel.h"
#include "frog_gscan.h"
#include "frog_screen.h"
#include "frog_snd.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int fails, checks;

#define CHECK(c, ...)                                                         \
	do {                                                                  \
		checks++;                                                     \
		if (!(c)) {                                                   \
			fails++;                                              \
			printf("FAIL %s:%d: ", __FILE__, __LINE__);           \
			printf(__VA_ARGS__);                                  \
			printf("\n");                                         \
		}                                                             \
	} while (0)

static uint64_t rng = 88172645463325252ull;

static uint32_t xr(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 7;
	rng ^= rng << 17;
	return (uint32_t)rng;
}

static double ur(void)
{
	return (xr() & 0xffffff) / 16777216.0;
}

/* ---- calibration ---- */

/* Samples of a Count at `rate` ticks per us starting at c_start (wraps),
 * clock calls of `call_ns` (+ jitter), one in `pre` preempted by 2 ms. */
static void sample(struct frog_calib_sample *s, unsigned n, double rate, uint64_t *t_ns,
		   uint32_t c_start, double call_ns, unsigned pre)
{
	unsigned i;

	for (i = 0; i < n; i++) {
		double d = call_ns * (0.5 + ur());

		if (pre && xr() % pre == 0)
			d += 2000000.0;
		s[i].c0 = c_start + (uint32_t)((double)*t_ns * rate / 1000.0);
		s[i].t_ns = *t_ns + (uint64_t)(d * ur());
		*t_ns += (uint64_t)d;
		s[i].c1 = c_start + (uint32_t)((double)*t_ns * rate / 1000.0);
		*t_ns += 300;
	}
}

static void t_calib(void)
{
	static const double rates[] = { 459.0, 456.3, 100.0, 459.0 };
	struct frog_calib_sample a[8], b[8];
	unsigned k;

	for (k = 0; k < 4; k++) {
		int rep;

		for (rep = 0; rep < 200; rep++) {
			uint64_t t = 1000000000ull;
			uint32_t wa, wb, q;
			double got;

			sample(a, 8, rates[k], &t, k == 3 ? 0xfff00000u : 0x1234u, 8000.0, 4);
			t += 50000000ull;
			sample(b, 8, rates[k], &t, k == 3 ? 0xfff00000u : 0x1234u, 8000.0, 4);
			q = frog_panel_calib_rate(a, 8, b, 8, &wa, &wb);
			got = q / 65536.0;
			CHECK(q && (got - rates[k]) / rates[k] < 3e-4 && (rates[k] - got) / rates[k] < 3e-4,
			      "calib rate %.4f got %.4f (wa %u wb %u)", rates[k], got, wa, wb);
		}
	}
	/* implausible rates and a reversed clock give 0 */
	{
		uint64_t t = 0;

		sample(a, 8, 5.0, &t, 0, 1000.0, 0);
		t += 50000000ull;
		sample(b, 8, 5.0, &t, 0, 1000.0, 0);
		CHECK(frog_panel_calib_rate(a, 8, b, 8, NULL, NULL) == 0, "5 ticks/us refused");
		CHECK(frog_panel_calib_rate(b, 8, a, 8, NULL, NULL) == 0, "reversed refused");
	}
}

/* ---- guard ---- */

/* An older guard: whole ticks per us from a 2 ms loop, Stock period in us
 * within 5 per mille of 20451.  With the device's true Stock period
 * (20450.9 us at 459 ticks/us) and the calibrations the device logged:
 * 457 passes, 456 refuses [DEV numbers, MODEL arithmetic]. */
static int head_guard_ok(unsigned k)
{
	uint32_t ticks = (uint32_t)(20450.9 * 459.0), us = ticks / k;
	uint32_t want = 20451u, tol = want * 5u / 1000u;

	return us + tol >= want && us <= want + tol;
}

static void t_guard(void)
{
	uint32_t ps = (uint32_t)(20450.9 * 459.0); /* the device's Stock period in ticks */
	unsigned v = frog_screen_vtotal(FROG_SCREEN_SMOOTH, 59.923); /* Mega Drive: 338 */
	uint32_t want = frog_screen_expect_ticks(ps, FROG_SCREEN_SMOOTH, 444, v);
	double nominal = 444.0 * v / 9e6 * 459e6;
	int32_t e;

	CHECK(head_guard_ok(457) && !head_guard_ok(456),
	      "HEAD guard: 457 passes, 456 refuses (the device's lottery)");
	CHECK(v == 338, "Mega Drive v_total %u", v);
	CHECK(want > nominal * 0.9999 && want < nominal * 1.0001, "expect %u nominal %.0f", want,
	      nominal);
	/* the ratio does not depend on the calibration: any rate passes */
	e = frog_screen_ppm((uint32_t)nominal, want);
	CHECK(e > -FROG_SCREEN_RATIO_PPM && e < FROG_SCREEN_RATIO_PPM, "exact ratio %d ppm", (int)e);
	/* the 9 MHz clock off by -0.93 % .. +0.3 % (the device bound): passes */
	e = frog_screen_ppm((uint32_t)(nominal / (1 - 0.0093)), want);
	CHECK(e < FROG_SCREEN_RATIO_PPM, "9 MHz -0.93 %%: %d ppm passes", (int)e);
	CHECK(e > 2000, "9 MHz -0.93 %%: a 0.2 %% tolerance would refuse it (%d ppm)", (int)e);
	e = frog_screen_ppm((uint32_t)(nominal / 1.003), want);
	CHECK(-e < FROG_SCREEN_RATIO_PPM, "9 MHz +0.3 %%: %d ppm passes", (int)e);
	/* a wrong clock select (6.6 MHz: +36 %) and a wrong v_total (10 %) fail */
	e = frog_screen_ppm((uint32_t)(nominal * 9.0 / 6.6), want);
	CHECK(e > FROG_SCREEN_RATIO_PPM, "6.6 MHz select refused (%d ppm)", (int)e);
	e = frog_screen_ppm((uint32_t)(nominal * 1.1), want);
	CHECK(e > FROG_SCREEN_RATIO_PPM, "v_total 10 %% off refused (%d ppm)", (int)e);
	e = frog_screen_ppm((uint32_t)(nominal * 0.95), want);
	CHECK(-e > FROG_SCREEN_RATIO_PPM, "period 5 %% short refused (%d ppm)", (int)e);
	/* Stock to Stock is 1 */
	CHECK(frog_screen_expect_ticks(ps, FROG_SCREEN_STOCK, 444, 304) == ps, "Stock ratio 1");
	CHECK(frog_screen_ppm(1, 0) == INT32_MAX, "ppm of 0");

	/* the go/no-go itself (frog_screen_period_verdict, what check_timing
	 * decides with), both directions round */
	{
		static const struct {
			double f;      /* measured / nominal */
			int pass;
		} c[] = { { 1.0, 1 }, { 1.009, 1 }, { 0.991, 1 }, { 1.0 / 0.9907, 1 }, { 1.0 / 1.003, 1 },
			  { 1.011, 0 }, { 0.989, 0 }, { 1.05, 0 }, { 0.95, 0 }, { 0.94, 0 }, { 1.06, 0 },
			  { 9.0 / 6.6, 0 }, { 6.6 / 9.0, 0 } };
		uint64_t span = 8u * frog_screen_period_ns(FROG_SCREEN_STOCK, 304);
		int32_t r, a;
		const char *why;
		unsigned i;

		for (i = 0; i < sizeof(c) / sizeof(c[0]); i++) {
			r = a = 12345;
			why = frog_screen_period_verdict(FROG_SCREEN_SMOOTH, 444, v, ps,
							 (uint32_t)(nominal * c[i].f), span, &r, &a);
			CHECK(c[i].pass ? why == NULL : why && !strcmp(why, "period"),
			      "Smooth period x%.4f: %s (%d ppm)", c[i].f, why ? why : "pass", (int)r);
			CHECK(a == 12345, "Smooth verdict leaves abs_ppm alone");
			/* Stock against Ps, same tolerance both ways */
			why = frog_screen_period_verdict(FROG_SCREEN_STOCK, 444, 304, ps,
							 (uint32_t)(ps * c[i].f), span, &r, &a);
			CHECK(c[i].pass ? why == NULL : why && !strcmp(why, "period"),
			      "Stock vs Ps x%.4f: %s (%d ppm)", c[i].f, why ? why : "pass", (int)r);
		}
		why = frog_screen_period_verdict(FROG_SCREEN_SMOOTH, 444, v, 0, (uint32_t)nominal, span, &r,
						 NULL);
		CHECK(why && !strcmp(why, "period"), "Smooth without a Stock period refused");
		/* the guard's own Stock check: absolute span, 5 % both ways */
		for (i = 0; i < 6; i++) {
			static const double f[6] = { 1.0, 1.045, 0.955, 1.06, 0.94, 1.36 };
			int pass = i < 3;

			why = frog_screen_period_verdict(FROG_SCREEN_STOCK, 444, 304, 0, ps,
							 (uint64_t)(span * f[i]), &r, &a);
			CHECK(pass ? why == NULL : why && !strcmp(why, "clock"),
			      "Stock span x%.3f: %s (abs %d ppm)", f[i], why ? why : "pass", (int)a);
		}
	}
}

/* ---- scan-line fit ---- */

#define SN 128u
/* The survey's sampling: pairs of reads 640..1080 us apart; N is the
 * panel's line, floor(), the second read of a pair a few us later. */
static unsigned mk(struct frog_gscan_sample *s, unsigned L, double tp_ns, double n0, int mode)
{
	unsigned i, off = 0;

	for (i = 0; i < SN; i++) {
		double t = off * 1000.0 + 3000.0 * ur();
		double n = n0 + t / tp_ns, nb = n + 8000.0 / tp_ns;
		unsigned a = (unsigned)n % L, b = (unsigned)nb % L;

		if (mode == 1) { /* garbage */
			a = xr() % 400;
			b = xr() % 400;
		} else if (mode == 2) { /* stuck */
			a = b = 117;
		} else if (mode == 3 && i % 3 == 0) { /* torn pairs, a third of them */
			b = (a + 40) % L;
		} else if (mode == 4 && i % 20 == 5) { /* rare one-line outliers */
			a = b = (a + 1) % L;
		} else if (mode == 5) { /* a counter that wanders by a line */
			unsigned j = xr() % 3u;

			a = b = (a + L + j - 1u) % L;
		} else if (mode == 6) { /* the console's panel: 1 round the blanking */
			if (a >= 333 || a <= 12)
				a = 1;
			if (b >= 333 || b <= 12)
				b = 1;
		}
		s[i].t_ns = (uint32_t)t;
		s[i].a = (uint16_t)a;
		s[i].b = (uint16_t)b;
		off += 640u + (i * 7u % 12u) * 40u;
	}
	return SN;
}

static void t_fit(void)
{
	static const unsigned Ls[] = { 344, 345, 346, 340, 350 };
	struct frog_gscan_sample s[SN];
	struct frog_gscan_fit f;
	unsigned k, min_ratio = 1000, max_w = 0, n_ok = 0, n_all = 0;
	int rep;

	for (k = 0; k < 5; k++)
		for (rep = 0; rep < 60; rep++) {
			/* the panel's frame 16.95 ms (58.99 Hz) whatever L is, +-1 % */
			double frame = 16952000.0 * (0.99 + 0.02 * ur());
			double tp = frame / Ls[k];

			mk(s, Ls[k], tp, ur() * Ls[k], rep % 5 == 4 ? 4 : rep % 5 == 3 ? 6 : 0);
			CHECK(frog_screen_gscan_fit(s, SN, &f) == 0, "fit runs");
			CHECK(!f.ok || f.lines == Ls[k], "L %u fitted %u (why %s rms %u L2 %u rms2 %u)",
			      Ls[k], f.lines, f.why, f.rms_x100, f.lines2, f.rms2_x100);
			n_ok += f.ok;
			n_all++;
			CHECK(!f.ok || (f.tp_ps > tp * 1000.0 * 0.999 && f.tp_ps < tp * 1000.0 * 1.001),
			      "tp %.0f ps fitted %u", tp * 1000.0, f.tp_ps);
			if (f.w90b_x100 - f.w90_x100 < min_ratio)
				min_ratio = f.w90b_x100 - f.w90_x100;
			if (f.w90_x100 > max_w)
				max_w = f.w90_x100;
		}
	CHECK(n_ok * 100u >= n_all * 95u, "fit ok in %u of %u runs (95 %% wanted)", n_ok, n_all);
	printf("t_fit: ok in %u of %u runs (every ok fit has the right line count); ", n_ok, n_all);
	printf("t_fit: w90 largest %u/100 line; second-best L wider by at least %u/100\n", max_w,
	       min_ratio);
	mk(s, 344, 49279.0, 10.0, 1);
	CHECK(frog_screen_gscan_fit(s, SN, &f) < 0 || !f.ok, "garbage refused (%s)", f.why);
	mk(s, 344, 49279.0, 10.0, 2);
	CHECK(frog_screen_gscan_fit(s, SN, &f) < 0 || !f.ok, "stuck refused (%s)", f.why);
	mk(s, 344, 49279.0, 10.0, 3);
	(void)frog_screen_gscan_fit(s, SN, &f);
	CHECK(!f.ok && !strcmp(f.why, "pairs"), "torn pairs refused (%s, %u %%)", f.why,
	      f.pairs_ok_pct);
	/* N at or above the fitted count: a read of 360 in a pair that
	 * disagrees (dropped from the fit, still a line the panel reported) */
	mk(s, 344, 49279.0, 10.0, 0);
	s[10].a = 360;
	s[10].b = 12;
	(void)frog_screen_gscan_fit(s, SN, &f);
	CHECK(!f.ok && !strcmp(f.why, "nmax") && f.nmax == 360, "N >= L refused (%s, nmax %u)",
	      f.why, f.nmax);
	/* and the same read in the fit */
	mk(s, 344, 49279.0, 10.0, 0);
	s[10].a = s[10].b = 360;
	(void)frog_screen_gscan_fit(s, SN, &f);
	CHECK(!f.ok, "N >= L in the fit refused (%s)", f.why);
	/* a panel at 30 Hz (tp outside 46.1..52.0 us) */
	mk(s, 344, 98000.0, 10.0, 0);
	(void)frog_screen_gscan_fit(s, SN, &f);
	CHECK(!f.ok, "tp 98 us refused (%s, %u)", f.why, f.tp_ps);
	CHECK(frog_screen_gscan_fit(s, 4, &f) < 0, "too few samples");
	/* A counter that wanders by a line either way: the next line count
	 * fits within 8 % of the best, so the line count is not known
	 * ("ambig"), never an ok fit (whichever L won) */
	{
		unsigned amb = 0, okn = 0, n = 0;

		for (rep = 0; rep < 40; rep++) {
			mk(s, 344, 49279.0, ur() * 344, 5);
			(void)frog_screen_gscan_fit(s, SN, &f);
			n++;
			okn += f.ok;
			amb += !strcmp(f.why, "ambig");
			if (getenv("T_SCREEN_VERBOSE"))
				printf("  wander: why=%s L=%u rms=%u L2=%u rms2=%u\n", f.why, f.lines,
				       f.rms_x100, f.lines2, f.rms2_x100);
		}
		CHECK(okn == 0, "wandering counter: no ok fit (%u of %u)", okn, n);
		CHECK(amb * 10u >= n * 9u, "wandering counter: ambig in %u of %u runs", amb, n);
	}
}

/* ---- the console's own surveys ---- */

struct dev_survey {
	const char *name;
	unsigned n;
	struct {
		uint32_t us;
		uint16_t a, b;
	} r[128];
};

static const struct dev_survey dev[] = {
#include "t_gscan_dev.inc"
};

static void t_fit_dev(void)
{
	unsigned k, i;

	for (k = 0; k < sizeof(dev) / sizeof(dev[0]); k++) {
		struct frog_gscan_sample s[128];
		struct frog_gscan_fit f;
		unsigned long uhz;

		for (i = 0; i < dev[k].n; i++) {
			s[i].t_ns = dev[k].r[i].us * 1000u;
			s[i].a = dev[k].r[i].a;
			s[i].b = dev[k].r[i].b;
		}
		CHECK(frog_screen_gscan_fit(s, dev[k].n, &f) == 0, "%s: fit runs", dev[k].name);
		uhz = f.lines && f.tp_ps ? (unsigned long)(1e18 / ((double)f.lines * f.tp_ps)) : 0;
		printf("t_fit_dev: %s: n=%u %s L=%u tp_ps=%u hz=%lu.%03lu rms=%u/100 L2=%u rms2=%u/100 "
		       "maxres=%u/100 w90=%u/100 wraps=%u used=%u blank=%u nmax=%u n0=%u/100\n",
		       dev[k].name, dev[k].n, f.ok ? "ok" : f.why, f.lines, f.tp_ps, uhz / 1000000,
		       uhz / 1000 % 1000, f.rms_x100, f.lines2, f.rms2_x100, f.maxres_x100, f.w90_x100,
		       f.wraps, f.used, f.blank, f.nmax, f.n0_x100);
		CHECK(f.ok, "%s: refused (%s)", dev[k].name, f.why);
		CHECK(f.lines == 344, "%s: %u lines", dev[k].name, f.lines);
		CHECK(f.tp_ps >= 49050000u && f.tp_ps <= 49230000u, "%s: tp %u ps", dev[k].name, f.tp_ps);
		CHECK(uhz >= 59050000ul && uhz <= 59260000ul, "%s: %lu uHz", dev[k].name, uhz);
		CHECK(f.rms_x100 <= 30 && f.maxres_x100 <= 60, "%s: rms %u max %u", dev[k].name,
		      f.rms_x100, f.maxres_x100);
		CHECK(f.pairs_ok_pct == 100 && f.blank >= 5 && f.blank <= 14 && f.nmax <= 332,
		      "%s: pairs %u blank %u nmax %u", dev[k].name, f.pairs_ok_pct, f.blank, f.nmax);
	}
}

/* ---- the card ---- */

static void put(const char *rel, const char *text)
{
	char p[600];
	int fd;

	snprintf(p, sizeof(p), "%s%s", FROG_SD, rel);
	fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	CHECK(fd >= 0 && write(fd, text, strlen(text)) == (ssize_t)strlen(text), "%s written", rel);
	if (fd >= 0)
		close(fd);
}

static int there(const char *rel)
{
	char p[600];

	snprintf(p, sizeof(p), "%s%s", FROG_SD, rel);
	return access(p, F_OK) == 0;
}

/* A card with an old version's state (Smooth banned, a pending mark, slow games)
 * forces nothing: nothing reads the files, and the launcher deletes them. */
static void t_card(void)
{
	const char *f;
	int i;

	put("/system/frogos-screen-state",
	    "rev=5 cap=smooth sdead=2 sban=9/10 pend=entry strike=1 ban=39/40 late=1/0a1b2c3d:7\n");
	put("/system/frogos-screen-choice", "mode=stock rev=1\n");
	f = frog_screen_forced();
	CHECK(f == NULL, "old state forces nothing (%s)", f ? f : "-");
	CHECK(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 60.0988) == 337 &&
	      frog_screen_vtotal(FROG_SCREEN_SMOOTH, 59.7275) == 339, "NES 337, GB 339 lines");
	CHECK(frog_screen_vtotal(FROG_SCREEN_SMOOTH, 50.0) == 0, "PAL games stay in Stock");
	i = frog_snd_retire();
	CHECK(i == 2 && !there("/system/frogos-screen-state") && !there("/system/frogos-screen-choice"),
	      "the launcher deletes both (%d)", i);
	/* L+R: Stock for this power-on, nothing on the card */
	frog_screen_safe();
	f = frog_screen_forced();
	CHECK(f && !strcmp(f, "safe") && !there("/system/frogos-screen-state"), "safe forces Stock");
	unlink(FROG_SD "/.run-frog2000-safe");
	CHECK(frog_screen_forced() == NULL, "the next power-on: Smooth again");
}

/* /system/frog2000-tear-trim: one small number, or the built-in trim */
static void t_trim(void)
{
	static const struct { const char *s; int v; } t[] = {
		{ "5", 5 }, { "-7\n", -7 }, { "+12\r\n", 12 }, { "  -48  \n\n", -48 }, { "48", 48 }, { "0", 0 },
		{ "-0", 0 }, { "007", 7 },
		{ "", FROG_SCREEN_TRIM }, { "\n", FROG_SCREEN_TRIM }, { "-", FROG_SCREEN_TRIM },
		{ "49", FROG_SCREEN_TRIM }, { "-49", FROG_SCREEN_TRIM }, { "4294967300", FROG_SCREEN_TRIM },
		{ "3.5", FROG_SCREEN_TRIM }, { "7 lines", FROG_SCREEN_TRIM }, { "--3", FROG_SCREEN_TRIM },
		{ "+-3", FROG_SCREEN_TRIM }, { "- 3", FROG_SCREEN_TRIM }, { "3 4", FROG_SCREEN_TRIM },
		{ "0x10", FROG_SCREEN_TRIM }, { "\xef\xbb\xbf" "5", FROG_SCREEN_TRIM },
	};
	unsigned i;

	for (i = 0; i < sizeof(t) / sizeof(t[0]); i++) {
		const int v = frog_screen_trim_of(t[i].s, (unsigned)strlen(t[i].s));

		CHECK(v == t[i].v, "trim \"%s\": %d", t[i].s, v);
	}
	CHECK(frog_screen_trim_of("5\0", 2) == FROG_SCREEN_TRIM, "a zero byte");
	unlink(FROG_SD "/system/frog2000-tear-trim");
	CHECK(frog_screen_trim_file() == FROG_SCREEN_TRIM, "no file");
	put("/system/frog2000-tear-trim", "-9\r\n");
	CHECK(frog_screen_trim_file() == -9, "the file");
	put("/system/frog2000-tear-trim", "-9                                                       ");
	CHECK(frog_screen_trim_file() == FROG_SCREEN_TRIM, "a long file");
	unlink(FROG_SD "/system/frog2000-tear-trim");
}

int main(void)
{
	if (getenv("T_SCREEN_SEED"))
		rng += strtoull(getenv("T_SCREEN_SEED"), NULL, 10) * 0x9e3779b97f4a7c15ull;
	t_calib();
	t_guard();
	t_fit();
	t_fit_dev();
	t_card();
	t_trim();
	printf("t_screen: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
