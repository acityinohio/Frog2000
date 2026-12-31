/* SPDX-License-Identifier: MIT
 *
 * frog_resample.c: stereo-to-mono linear resampler (frog_resample.h).
 */
#include "frog_resample.h"

#include <string.h>

static uint32_t step_for(uint32_t in_rate, uint32_t out_rate)
{
	return (uint32_t)((((uint64_t)in_rate << 16) + out_rate / 2u) / out_rate);
}

int frog_rs_init(struct frog_rs *r, unsigned in_rate, unsigned out_rate)
{
	if (!r || !in_rate || !out_rate)
		return -1;
	r->in_rate = in_rate;
	r->out_rate = out_rate;
	r->step = step_for(in_rate, out_rate);
	if (!r->step)
		r->step = 1;
	r->phase = 0;
	r->prev = 0;
	r->primed = 0;
	r->dc = 0;
	r->dc_x1 = 0;
	r->dc_acc = 0;
	r->tone = NULL;
	return 0;
}

void frog_rs_set_tone(struct frog_rs *r, const int16_t (*tone)[8])
{
	if (!r)
		return;
	r->tone = tone;
	r->at = 0;
	memset(r->last, 0, sizeof(r->last));
}

void frog_rs_set_dc(struct frog_rs *r, int on)
{
	if (r)
		r->dc = on != 0;
}

/*
 * The folded input frame, through the DC blocker when it is on: the same
 * arithmetic as frog_rs_dc_step, on the caller's local copy of the state
 * (kept in registers across the loop; the lib is built with
 * -fno-strict-aliasing, so state in *r would be reloaded after every
 * output store).
 */
static inline int32_t fold(int dc, int32_t *x1, int32_t *acc, const int16_t *st)
{
	int32_t x = ((int32_t)st[0] + (int32_t)st[1]) >> 1, a, y;

	if (!dc)
		return x;
	a = *acc + (x - *x1) * 256;
	a -= (a + (a > 0 ? 511 : 0)) >> 9;
	*x1 = x;
	*acc = a;
	y = (a + 128) >> 8;
	/* one compare on the common path */
	if ((uint32_t)(y + 32768) > 65535u)
		y = y < 0 ? -32768 : 32767;
	return y;
}

int frog_rs_set_out(struct frog_rs *r, unsigned out_rate)
{
	if (!r || !out_rate || !r->in_rate)
		return -1;
	r->out_rate = out_rate;
	r->step = step_for(r->in_rate, out_rate);
	if (!r->step)
		r->step = 1;
	return 0;
}

size_t frog_rs_max_out(const struct frog_rs *r, size_t frames)
{
	return (size_t)((((uint64_t)frames << 16) + r->step - 1u) / r->step) + 2u;
}

/* the same as below with a table of weights */
static size_t rs_tone(struct frog_rs *r, const int16_t *stereo, size_t frames, int16_t *out, size_t cap, size_t *used)
{
	const uint32_t step = r->step;
	uint32_t phase = r->phase;
	size_t i, n = 0;

	if (!r->primed && frames) {
		r->dc_x1 = ((int32_t)stereo[0] + (int32_t)stereo[1]) >> 1; /* starts at exact zero */
		r->primed = 1;
	}
	for (i = 0; i < frames; i++) {
		const int16_t *h;
		uint32_t p = phase;

		/* a frame whose outputs do not all fit is left whole for the next call */
		if (p < 0x10000u && n + (0x10000u - p + step - 1u) / step > cap)
			break;
		r->last[r->at] = r->last[r->at + 8] = (int16_t)fold(r->dc, &r->dc_x1, &r->dc_acc, stereo + i * 2);
		r->at = (r->at + 1u) & 7u;
		h = r->last + r->at; /* the oldest of the eight */
		for (; p < 0x10000u; p += step) {
			const int16_t *w = r->tone[p >> 9];
			int32_t t = 8192 + h[0] * w[0] + h[1] * w[1] + h[2] * w[2] + h[3] * w[3] +
				    h[4] * w[4] + h[5] * w[5] + h[6] * w[6] + h[7] * w[7];

			t >>= 14;
			out[n++] = (int16_t)(t > 32767 ? 32767 : t < -32768 ? -32768 : t);
		}
		phase = p - 0x10000u;
	}
	r->phase = phase;
	if (used)
		*used = i;
	return n;
}

size_t frog_rs_stereo(struct frog_rs *r, const int16_t *stereo, size_t frames, int16_t *out,
		      size_t cap, size_t *used)
{
	uint32_t phase = r->phase, step = r->step;
	int32_t prev = r->prev;
	size_t i = 0, n = 0;
	const int dc = r->dc;
	int32_t x1 = r->dc_x1, acc = r->dc_acc;
	/* the most outputs one input frame can emit (phase 0) */
	const size_t per = step ? (0x10000u + step - 1u) / step : 0;

	if (r->tone)
		return rs_tone(r, stereo, frames, out, cap, used);
	if (!r->primed && frames) {
		/* the first frame starts the stream at position 0; the
		 * outputs from there on are emitted with frame 1 */
		if (r->dc) {
			/* seeded: a stream that starts on a DC level starts
			 * at exact zero */
			x1 = ((int32_t)stereo[0] + (int32_t)stereo[1]) >> 1;
			acc = 0;
		}
		prev = fold(dc, &x1, &acc, stereo);
		r->primed = 1;
		i = 1;
		phase = 0;
	}
	if (step == 0x10000u && phase == 0) {
		/* equal rates: each input emits the previous one (what the
		 * loop below does for step 1.0, phase 0) */
		size_t k = frames - i;

		if (k > cap - n)
			k = cap - n;
		for (; k; k--, i++) {
			int32_t cur = fold(dc, &x1, &acc, stereo + i * 2);

			out[n++] = (int16_t)prev;
			prev = cur;
		}
	} else {
		for (; i < frames; i++) {
			int32_t cur, d;
			uint32_t p = phase;
			size_t m = n;

			/* a frame whose outputs do not all fit is left whole
			 * (not folded: the blocker's state stays) for the
			 * next call, as before */
			if (p < 0x10000u && m + per > cap &&
			    m + (0x10000u - p + step - 1u) / step > cap)
				goto full;
			cur = fold(dc, &x1, &acc, stereo + i * 2);
			d = cur - prev;

			/* outputs at offsets p, p + step, ... below 1.0 */
			while (p < 0x10000u) {
				out[m++] = (int16_t)(prev + ((d * (int32_t)(p >> 1)) >> 15));
				p += step;
			}
			n = m;
			phase = p - 0x10000u;
			prev = cur;
		}
	}
full:
	r->phase = phase;
	r->prev = prev;
	r->dc_x1 = x1;
	r->dc_acc = acc;
	if (used)
		*used = i;
	return n;
}

/* ---- rate control ---- */

void frog_lim_init(struct frog_lim *l)
{
	l->g = 32768;
	l->hold = 0;
	l->gmin = 32768;
	l->peak = 0;
	l->frames = 0;
}

static int32_t chunk_need(const int16_t *b, size_t n, int32_t *peak)
{
	int32_t pk, hi = 0, lo = 0;
	size_t i;

	/* the largest magnitude, as max(hi, -lo): two compares a sample,
	 * no abs */
	for (i = 0; i < n; i++) {
		int32_t v = b[i];

		if (v > hi)
			hi = v;
		if (v < lo)
			lo = v;
	}
	pk = hi > -lo ? hi : -lo;
	if (pk > *peak)
		*peak = pk;
	/* T << 15 = 2^29 fits 32 bits: no 64-bit division (a libgcc call) */
	return pk > FROG_LIM_T ? (int32_t)(((uint32_t)FROG_LIM_T << 15) / (uint32_t)pk) : 32768;
}

void frog_lim_run(struct frog_lim *l, int16_t *buf, size_t n)
{
	size_t off = 0;
	int32_t need, next;

	if (!n)
		return;
	need = chunk_need(buf, n < FROG_LIM_CHUNK ? n : FROG_LIM_CHUNK, &l->peak);
	while (off < n) {
		size_t len = n - off < FROG_LIM_CHUNK ? n - off : FROG_LIM_CHUNK;
		int32_t tgt, g0 = l->g, g;
		size_t i;

		next = off + len < n ? chunk_need(buf + off + len, n - off - len < FROG_LIM_CHUNK ?
						  n - off - len : FROG_LIM_CHUNK, &l->peak) : 32768;
		tgt = need < next ? need : next;
		if (tgt < g0) {
			/* attack: linear over FROG_LIM_ATTACK samples */
			for (i = 0; i < len; i++) {
				int32_t v;

				g = i < FROG_LIM_ATTACK ?
					g0 + (tgt - g0) * (int32_t)(i + 1) / FROG_LIM_ATTACK : tgt;
				/* 0 < g <= 32768: |v| <= |x|, no clamp */
				v = ((int32_t)buf[off + i] * g + 16384) >> 15;
				buf[off + i] = (int16_t)v;
			}
			l->g = tgt;
			l->hold = FROG_LIM_HOLD;
		} else if (g0 < 32768) {
			for (i = 0; i < len; i++)
				buf[off + i] = (int16_t)(((int32_t)buf[off + i] * g0 + 16384) >> 15);
			if (l->hold) {
				l->hold--;
			} else {
				/* release; the gain never goes above what this
				 * chunk's target allows */
				g = g0 + ((32768 - g0) >> FROG_LIM_REL_SHIFT) + 1;
				if (g >= 32768 - FROG_LIM_SNAP)
					g = 32768;
				l->g = g < tgt ? g : tgt;
			}
		}
		if (l->g < 32768 || g0 < 32768)
			l->frames += len;
		if (l->g < l->gmin)
			l->gmin = l->g;
		off += len;
		need = next;
	}
}

int frog_lim_db10(int32_t g)
{
	/* 10^(0.1/20) = 1.011579, Q16 66295 */
	int64_t v = g;
	int db10 = 0;

	if (g <= 0)
		return 999;
	while (v < 32768 && db10 < 999) {
		v = (v * 66295) >> 16;
		db10++;
	}
	return db10;
}

static void set_slow(struct frog_ratectl *c, int on)
{
	c->slow = on;
	c->wide_hi = on ? c->slow_hi : c->refill_lim;
	c->at_cap = 0;
}

void frog_ratectl_init(struct frog_ratectl *c, unsigned nominal, unsigned interval, double fps)
{
	int n = (int)nominal;

	c->nominal = n;
	c->target = n * FROG_RC_TARGET_MS / 1000;
	c->band = n * FROG_RC_BAND_MS / 1000;
	c->lo = n * FROG_RC_LO_MS / 1000;
	c->hi = n * FROG_RC_HI_MS / 1000;
	c->narrow = n / 200;
	c->wide_hi = n / 100;
	c->wide_lo = n / 100;
	c->refill_lim = n / 100;
	c->slow_hi = n / 20;
	c->interval = interval ? interval : 1u;
	/* 0.1 % of nominal per second, per update */
	c->slew = (int)((double)n / 1000.0 * (double)c->interval / (fps > 1.0 ? fps : 60.0) + 0.5);
	if (c->slew < 1)
		c->slew = 1;
	c->settle_n = (unsigned)(4.0 * (fps > 1.0 ? fps : 60.0) / c->interval + 0.5);
	c->slow_n = (unsigned)((double)FROG_RC_SLOW_S * (fps > 1.0 ? fps : 60.0) / c->interval + 0.5);
	c->cap_n = (unsigned)(2.0 * (fps > 1.0 ? fps : 60.0) / c->interval + 0.5);
	/* output frames per update at the nominal rate */
	c->per_update = (int)((double)n * (double)c->interval / (fps > 1.0 ? fps : 60.0) + 0.5);
	if (c->per_update < 1)
		c->per_update = 1;
	frog_ratectl_reset(c, 0);
}

void frog_ratectl_reset(struct frog_ratectl *c, int keep_trim)
{
	if (!keep_trim) {
		c->trim_q8 = 0;
		c->applied = 0;
		c->wide = 0;
		c->settle = 0;
		c->slow = 0;
		c->wide_hi = c->refill_lim;
		c->since_starved = 0xffffu;
		c->at_cap = 0;
	}
	c->good_trim_q8 = c->trim_q8;
	c->good_applied = c->applied;
	c->good_wide = c->wide;
	c->good_slow = c->slow;
	c->good_age = 0;
	c->quiet = keep_trim ? c->quiet : 0;
	c->avg_q4 = c->target * 16;
	c->count = 0;
	c->skip = 2; /* the queue primes */
	c->catchup = 0;
}

void frog_ratectl_reseed(struct frog_ratectl *c)
{
	/* What the controller did while the driver's stream was stuck (the
	 * queue rose because the pointer stood still, or fell because it ran
	 * on zeros) was not about the game's speed: go back to the state of
	 * the last settled update (see frog_ratectl_update), if that is
	 * recent (the fault plus the up to 1 s until the player sees the
	 * repair: 4 s).  Otherwise the recovery regime would dip the pitch -3.1 % and charge
	 * its integrator while the catch-up also removes the excess, and the
	 * queue would undershoot into a repeat block. */
	if (c->good_age <= c->settle_n) {
		c->trim_q8 = c->good_trim_q8;
		c->applied = c->good_applied;
		c->wide = c->good_wide;
		set_slow(c, c->good_slow);
		c->settle = 0;
	}
	c->catchup = 1;
}

static int clampi(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

int frog_ratectl_excess(struct frog_ratectl *c, long delay)
{
	int ex;

	if (!c->catchup)
		return 0;
	/* one decision per reseed */
	c->catchup = 0;
	if (delay <= c->target + c->band)
		return 0;
	ex = delay > 0x100000 ? 0x100000 - c->target : (int)(delay - c->target);
	/* The caller leaves ex frames of game audio out, over the next
	 * ex / per_update updates: hold the controller (rate unchanged)
	 * until the queue is back, then re-seed its smoothed delay from
	 * what it reads then (the skip branch of frog_ratectl_update). */
	c->count = 0;
	c->skip = (unsigned)(ex / c->per_update) + 2u;
	c->avg_q4 = c->target * 16;
	return ex;
}


void frog_ratectl_starved(struct frog_ratectl *c)
{
	/* the second within FROG_RC_SLOW_S: the core is slower than +1 %
	 * can follow */
	if (c->since_starved <= c->slow_n && !c->slow)
		set_slow(c, 1);
	c->since_starved = 0;
	c->wide = 1;
	c->settle = 0;
	c->quiet = 0;
}

unsigned frog_ratectl_update(struct frog_ratectl *c, long delay)
{
	int error, p, u, outside, in_band, was_wide;

	if (!c->nominal)
		return 0;
	if (++c->count < c->interval)
		return (unsigned)(c->nominal + c->applied);
	c->count = 0;
	if (delay > 0x100000)
		delay = 0x100000;
	if (delay < 0)
		delay = 0;
	if (c->since_starved < 0xffffu)
		c->since_starved++;
	if (c->skip) {
		c->skip--;
		c->avg_q4 = (int)delay * 16;
		return (unsigned)(c->nominal + c->applied);
	}
	/* the state before this update, kept while the smoothed delay is in
	 * lo..hi and nothing has happened for 2 s (no repeat block, no exit
	 * from lo..hi): a settled state, in either regime.  frog_ratectl_reseed
	 * goes back to it.  A fault (a stuck pointer, a pointer jump and the
	 * repeat block it forces) moves the controller before the player sees
	 * the repair, up to 1 s later. */
	if (c->avg_q4 >= c->lo * 16 && c->avg_q4 <= c->hi * 16 && c->quiet >= c->settle_n / 2) {
		c->good_trim_q8 = c->trim_q8;
		c->good_applied = c->applied;
		c->good_wide = c->wide;
		c->good_slow = c->slow;
		c->good_age = 0;
	} else if (c->good_age < 0x10000u) {
		c->good_age++;
	}
	c->prev_avg_q4 = c->avg_q4;
	c->avg_q4 += ((int)delay * 16 - c->avg_q4) / 4;
	/* error in frames * 16 */
	error = c->target * 16 - c->avg_q4;
	outside = c->avg_q4 < c->lo * 16 || c->avg_q4 > c->hi * 16;
	if (outside)
		c->quiet = 0;
	else if (c->quiet < 0x10000u)
		c->quiet++;
	in_band = error < c->band * 16 && error > -c->band * 16;
	was_wide = c->wide;
	/* recovery ends after 4 s in the band with the trim inside +-0.1 %
	 * (the fast controller has unwound what it integrated by then: the
	 * slow regime would take minutes to unwind more, holding the queue
	 * off its target meanwhile) */
	if (outside) {
		c->wide = 1;
		c->settle = 0;
	} else if (c->wide && in_band && c->trim_q8 <= c->nominal / 4 &&
		   c->trim_q8 >= -(c->nominal / 4)) {
		if (++c->settle >= c->settle_n) {
			c->wide = 0;
			set_slow(c, 0);
		}
	} else {
		c->settle = 0;
	}
	if (c->wide) {
		/* recovery: Kp 0.8/s, Ki 0.15/s^2 (critically damped, about
		 * 2.6 s), within +-1 % (+5 % / -1 % for a slow core), no
		 * wind-up against the limits */
		/* a slow core that is no longer slow (the queue more than
		 * the band over its target): its stretch goes at once */
		if (c->slow && error < -c->band * 16) {
			set_slow(c, 0);
			c->trim_q8 = 0;
			c->quiet = 0; /* not a settled state for a reseed */
		}
		p = error / 20;
		u = c->trim_q8 / 256 + p;
		if (!(u >= c->wide_hi && error > 0) && !(u <= -c->wide_lo && error < 0)) {
			c->trim_q8 += error * 5 / 16;
			c->trim_q8 = clampi(c->trim_q8, -c->wide_lo * 256, c->wide_hi * 256);
			u = c->trim_q8 / 256 + p;
		}
		/* applied at once, as in rounds 3-4 (a slew made the return
		 * from a slow core overfill the queue) */
		c->applied = clampi(u, -c->wide_lo, c->wide_hi);
		/* 2 s at the +1 % cap with the queue short and still falling:
		 * a slow core */
		if (!c->slow && c->applied >= c->refill_lim && error > 0 &&
		    c->avg_q4 <= c->prev_avg_q4) {
			if (++c->at_cap >= c->cap_n) {
				set_slow(c, 1);
				/* the integrator starts from the stretch held */
				c->trim_q8 = c->applied * 256;
			}
		} else if (!c->slow) {
			c->at_cap = 0;
		}
		return (unsigned)(c->nominal + c->applied);
	}
	/* normal: dead band, then Kp 0.05/s, Ki 0.000625/s^2 (critically
	 * damped, about 40 s) on the error beyond the band, within +-0.5 % */
	if (in_band)
		error = 0;
	else
		error += error > 0 ? -c->band * 16 : c->band * 16;
	c->trim_q8 += error / 750;
	c->trim_q8 = clampi(c->trim_q8, -c->narrow * 256, c->narrow * 256);
	u = clampi(c->trim_q8 / 256 + error / 320, -c->narrow, c->narrow);
	if (in_band && u < c->nominal / 1024 && u > -(c->nominal / 1024)) {
		/* exact pitch at full speed; what is left of a transient decays */
		u = 0;
		c->trim_q8 -= c->trim_q8 / 64;
	}
	if (was_wide)
		c->applied = u;
	else
		c->applied += clampi(u - c->applied, -c->slew, c->slew);
	return (unsigned)(c->nominal + c->applied);
}
