/* SPDX-License-Identifier: MIT
 *
 * frog_gscan.c: the panel's own rate and phase from its scan-line counter
 * (frog_gscan.h).  Pure: no hardware, no libm (the launcher links this
 * archive too).  Host-tested by lib/test/t_screen.c, with the six surveys
 * the console logged.
 */
#include "frog_gscan.h"

#include <stdlib.h>
#include <string.h>

#define FIT_LMIN 336u
#define FIT_LMAX 352u
#define FIT_TPMIN_PS 46100000u
#define FIT_TPMAX_PS 52000000u

/* no libm: the launcher links this file too */
static long rnd(double x)
{
	return (long)(x >= 0 ? x + 0.5 : x - 0.5);
}

static double absd(double x)
{
	return x < 0 ? -x : x;
}

static double sqrtd(double x)
{
	double r = x > 1 ? x : 1;
	int i;

	if (x <= 0)
		return 0;
	for (i = 0; i < 60; i++)
		r = 0.5 * (r + x / r);
	return r;
}

struct fitres {
	double n0, inv_tp, rms, maxres, w90;
	unsigned wraps;
};

static int cmp_d(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return x < y ? -1 : x > y;
}

/* Unwrap against the prediction (n0, inv_tp, lines per ns), then the least
 * squares line through the unwrapped values. */
static int fit_one(const double *t, const double *y, unsigned n, unsigned L, double n0,
		   double inv_tp, struct fitres *r, double *res)
{
	double st = 0, sy = 0, stt = 0, sty = 0, d, a, b, ss = 0, mx = 0;
	long kprev = 0;
	unsigned i, wraps = 0;
	int pass;

	for (pass = 0; pass < 2; pass++) {
		st = sy = stt = sty = 0;
		wraps = 0;
		for (i = 0; i < n; i++) {
			double pred = n0 + t[i] * inv_tp;
			long k = rnd((pred - y[i]) / L);
			double u = y[i] + (double)k * L;

			if (i && k != kprev)
				wraps++;
			kprev = k;
			st += t[i];
			sy += u;
			stt += t[i] * t[i];
			sty += t[i] * u;
		}
		d = n * stt - st * st;
		if (d <= 0)
			return -1;
		b = (n * sty - st * sy) / d;
		a = (sy - b * st) / n;
		n0 = a;
		inv_tp = b;
	}
	for (i = 0; i < n; i++) {
		double pred = n0 + t[i] * inv_tp;
		long k = rnd((pred - y[i]) / L);
		double e = y[i] + (double)k * L - pred;

		ss += e * e;
		if (absd(e) > mx)
			mx = absd(e);
		res[i] = e;
	}
	/* The reads are whole lines (floor): with the right line count every
	 * residual falls in one window one line wide; a count one off adds a
	 * one-line sawtooth (two lines wide).  w90: the narrowest window that
	 * holds 90 % of the residuals. */
	qsort(res, n, sizeof(res[0]), cmp_d);
	{
		unsigned k90 = (n * 9u + 9u) / 10u - 1u, j;

		r->w90 = 1e9;
		for (j = 0; j + k90 < n; j++)
			if (res[j + k90] - res[j] < r->w90)
				r->w90 = res[j + k90] - res[j];
	}
	r->n0 = n0;
	r->inv_tp = inv_tp;
	r->rms = sqrtd(ss / n);
	r->maxres = mx;
	r->wraps = wraps;
	return 0;
}

#define FIT_MAX 128u

int frog_screen_gscan_fit(const struct frog_gscan_sample *s, unsigned n, struct frog_gscan_fit *o)
{
	return frog_screen_gscan_fit_range(s, n, FIT_LMIN, FIT_LMAX, o);
}

int frog_screen_gscan_fit_range(const struct frog_gscan_sample *s, unsigned n, unsigned lmin,
				unsigned lmax, struct frog_gscan_fit *o)
{
	double t[FIT_MAX], y[FIT_MAX], res[FIT_MAX], num = 0, den = 0, inv0;
	struct fitres best, second, r;
	unsigned i, m = 0, ok = 0, blank = 0, L, nmax = 0;

	memset(o, 0, sizeof(*o));
	o->why = "few";
	if (n > FIT_MAX)
		n = FIT_MAX;
	for (i = 0; i < n; i++) {
		unsigned d = s[i].a > s[i].b ? s[i].a - s[i].b : s[i].b - s[i].a;

		if (s[i].a > nmax)
			nmax = s[i].a;
		if (s[i].b > nmax)
			nmax = s[i].b;
		if (s[i].a <= FROG_GSCAN_BLANK || s[i].b <= FROG_GSCAN_BLANK) {
			blank++; /* in the blanking: no line number */
			continue;
		}
		if (d > 1u)
			continue; /* the pair disagrees: both dropped */
		ok++;
		t[m] = (double)s[i].t_ns;
		y[m] = s[i].a; /* whole lines: see w90 below */
		m++;
	}
	o->used = m;
	o->nmax = nmax;
	o->blank = blank;
	o->pairs_ok_pct = n > blank ? ok * 100u / (n - blank) : 0;
	if (m < 8u)
		return -1;
	/* first estimate of the line rate: consecutive samples without a wrap */
	for (i = 1; i < m; i++) {
		double dy = y[i] - y[i - 1], dt = t[i] - t[i - 1];

		if (dy > 0 && dt > 0 && dy * FIT_TPMIN_PS / 1000.0 < dt * 1.05 &&
		    dy * FIT_TPMAX_PS / 1000.0 > dt * 0.95) {
			num += dy;
			den += dt;
		}
	}
	if (den <= 0)
		return -1;
	inv0 = num / den;
	best.rms = second.rms = best.w90 = second.w90 = 1e9;
	o->lines = o->lines2 = 0;
	for (L = lmin; L <= lmax; L++) {
		if (fit_one(t, y, m, L, y[0], inv0, &r, res) < 0)
			continue;
		if (r.rms < best.rms) {
			second = best;
			o->lines2 = o->lines;
			best = r;
			o->lines = L;
		} else if (r.rms < second.rms) {
			second = r;
			o->lines2 = L;
		}
	}
	if (!o->lines)
		return -1;
	o->tp_ps = best.inv_tp > 1e-6 ? (uint32_t)rnd(1000.0 / best.inv_tp) : 0;
	{
		double n0 = best.n0;

		while (n0 < 0)
			n0 += o->lines;
		while (n0 >= o->lines)
			n0 -= o->lines;
		o->n0_x100 = (uint32_t)rnd(n0 * 100.0);
	}
	o->rms_x100 = (uint32_t)rnd(best.rms * 100.0);
	o->rms2_x100 = second.rms < 1e8 ? (uint32_t)rnd(second.rms * 100.0) : 0;
	o->w90_x100 = (uint32_t)rnd(best.w90 * 100.0);
	o->w90b_x100 = second.w90 < 1e8 ? (uint32_t)rnd(second.w90 * 100.0) : 0;
	o->maxres_x100 = (uint32_t)rnd(best.maxres * 100.0);
	o->wraps = best.wraps;
	if (o->pairs_ok_pct < 90u)
		o->why = "pairs";
	else if (o->wraps < 2u)
		o->why = "wraps";
	else if (best.rms >= 1.0)
		o->why = "rms";
	else if (second.rms < best.rms * 1.08)
		o->why = "ambig"; /* a line count one off fits almost as well */
	else if (nmax >= o->lines)
		o->why = "nmax";
	else if (o->tp_ps < FIT_TPMIN_PS || o->tp_ps > FIT_TPMAX_PS)
		o->why = "tp";
	else {
		o->why = "-";
		o->ok = 1;
	}
	return 0;
}
