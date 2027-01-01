/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the fast version of apu.c.  First in C, for tests.
 */
#ifndef FAST_SOUND
#define FAST_SOUND
#endif
#include <stddef.h>
#include "apu.c"

int16_t nes_sound[SOUND_MOST][2];

#define OFTEN inline __attribute__((always_inline))
#define SELDOM __attribute__((noinline, cold))

static inline int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }

/* ================================================================ what a program can notice: at once */

enum { BYTE = 24, LIST = 128 };

static struct {
	int32_t next;
	uint32_t *end;
	int32_t flag;
	int32_t clear;
	int32_t take;
	int32_t bit;
	uint16_t period;
	uint8_t bits;
	uint8_t know;				/* ahead is right */
	const uint32_t *from;			/* ahead has done the list up to here */
	uint8_t reg[24];
	uint32_t list[LIST + 1];
} e;
static apu_t ahead;

static void finish(int32_t clock);
static void chip_to(int32_t clock);

static void plan(void)
{
	int32_t next = least(e.clear, e.flag);

	if (nes.apu.dmc_full)
		next = least(next, e.take);
	e.next = cart.sound ? -1 : next;
}

static int32_t turn_at(const apu_t *a)		/* the next clock in which turn() has something to do */
{
	int32_t at = a->seq_from + turns[nes.region == PAL][a->seq_mode != 0][a->seq_step].at;

	return least(later(at, a->now), a->seq_reset - 1);
}

static SELDOM void ahead_to(int32_t clock)
{
	apu_t *a = &ahead;
	uint8_t before[4];

	if (!e.know) {
		e.know = 1;
		e.from = e.list;
		memcpy(a, &nes.apu, offsetof(apu_t, dmc_at));
	}
	*e.end = ~0u;
	while (a->now < clock) {
		int32_t t = turn_at(a), w = (int32_t)(*e.from >> 13), n = least(t, w);

		if (n >= clock)
			break;
		memcpy(before, a->length, 4);
		if (t == n && (turn(a, n) & HALF))
			lengths_count(a);
		a->now = n + 1;
		for (; *e.from >> 13 == (uint32_t)n; e.from++) {
			unsigned reg = *e.from >> 8 & 31;

			if (reg < BYTE)
				written(a, reg, (uint8_t)*e.from, before[reg >> 2 & 3], n);
		}
	}
	a->now = clock;
}

static void take(void)
{
	apu_t *a = &nes.apu;
	int32_t n = e.take;

	a->dmc_full = 0;
	if (a->dmc_left)
		want(2, later(n + 1, a->dmc_until));
	else if (a->dmc_until == n + 2 && nes.region != PAL)
		want(3, n + 1);
	e.take += 8 * e.period;
}

static SELDOM void seen_to(int32_t clock)
{
	apu_t *a = &nes.apu;

	for (;;) {
		if (e.clear < clock && e.clear <= e.flag) {
			a->seq_clear = a->seq_irq = 0;
			e.clear = NEVER;
		} else if (e.flag < clock) {
			a->seq_irq = 1;
			ahead_to(e.flag + 1);
			e.flag = irq_at(&ahead);
		} else {
			break;
		}
	}
	if (a->dmc_full && e.take < clock)
		take();
	if (cart.sound)
		chip_to(clock);
	plan();
}

void apu_to(int32_t clock)
{
	if (clock > e.next)
		seen_to(clock);
}

int32_t apu_irq_at(void) { return e.flag; }

int32_t apu_dma_at(void)
{
	const apu_t *a = &nes.apu;

	if (a->dmc_want)
		return a->dmc_when;
	if (!a->dmc_full)
		return NEVER;
	if (a->dmc_left)
		return later(e.take + 1, a->dmc_until);
	return e.take + 2 == a->dmc_until && nes.region != PAL ? e.take + 1 : NEVER;
}

static void note(unsigned reg, uint8_t v, int32_t clock)
{
	*e.end++ = (uint32_t)clock << 13 | reg << 8 | v;
	if (e.end == e.list + LIST) {
		apu_to(clock + 1);
		finish(clock + 1);
	}
}

/* e.bit: the first clock not before this one in which the output unit has a step */
static void bits_to(int32_t clock)
{
	if (e.bit < clock) {
		int32_t n = (clock - e.bit + e.period - 1) / e.period;

		e.bit += n * e.period;
		e.bits = (uint8_t)(((e.bits - 1 - n) & 7) + 1);
	}
	e.take = e.bit + (e.bits - 1) * e.period;
}

void apu_dmc_byte(uint8_t v, int32_t clock)
{
	apu_to(clock + 1);
	note(BYTE, v, clock);
	byte_came(v, clock, e.reg);
	bits_to(clock + 1);
	plan();
}

uint8_t apu_read(int32_t clock)
{
	uint8_t v;

	apu_to(clock);
	ahead_to(clock);
	v = status(&ahead, clock);
	nes.apu.seq_clear = 1;
	e.clear = get_clock(clock + 1) ? clock : clock + 1;
	plan();
	return v;
}

static SELDOM void noticed(unsigned reg, uint8_t v, int32_t clock)
{
	bool last;

	apu_to(clock + 1);
	switch (reg) {
	case 0x10:
		if (!(v & 0x80))
			nes.apu.dmc_irq = 0;
		bits_to(clock);
		last = e.bit == clock;
		bits_to(clock + 1);
		e.period = dmc_clocks[nes.region == PAL][v & 15];
		if (last)
			e.bit = clock + e.period;
		bits_to(clock + 1);
		break;
	case 0x15:
		samples_switched(v & 0x10, clock, e.reg);
		break;
	case 0x17:
		if (v & 0x40) {
			nes.apu.seq_irq = 0;
			e.flag = NEVER;
		} else {
			ahead_to(clock + 1);
			e.flag = irq_at(&ahead);
		}
		break;
	}
	plan();
}

void apu_write(unsigned reg, uint8_t v, int32_t clock)
{
	e.reg[reg] = v;
	note(reg, v, clock);
	if (reg == 0x10 || reg > 0x14)
		noticed(reg, v, clock);
}

/* ================================================================ what is heard: at the end of the picture */

/* Time is in parts of a clock here: WINDOWS of them are a clock, clock_rate() of them a window */
enum { PIECE = 1664, MOST = 64 };		/* clocks and windows made in one go */
#define FAR 0xffffffffu
#define PULSES 21				/* a level or a sum: those of the pulses from this bit on, those of the others below */
#define OTHERS ((1u << PULSES) - 1)
enum { RESTS, STEPS, RUNS };			/* how the walk sees triangle, noise: not at all; step by step; some steps in each window */

static struct {
	uint32_t at[5];				/* when something happens to this channel, FAR: nothing */
	uint32_t end;				/* and where the walk ends */
	uint32_t last;				/* of the window under way */
	uint32_t level, sum;			/* now; of this window if nothing else happens */
	uint32_t change;			/* of the level, since the walk ended */
	uint32_t rest;				/* clocks of this window behind the end of the walk */
	uint32_t left;				/* clocks of this window that are not done for channels that run */
	uint32_t clocks;			/* of this window */
	uint32_t next;				/* so far behind its beginning is the first clock of the next one */
	int16_t *out;
	struct { uint32_t delta, span, other; } p[2];
	uint32_t span[3];			/* triangle, noise, samples: a step */
	uint32_t weight;			/* of the noise */
	uint32_t triangle, noise;
	uint32_t runs;				/* bit 0: triangle, bit 1: noise */
	uint32_t done[2], period[2], by[2];	/* of channels that run: clocks of this step, of a step; 65536 / that */
	uint32_t rate, most, less, over[2];
	/* samples */
	uint8_t shift, bits, silent, full, buffer, volume;
	/* not for the walk */
	uint8_t how[2];
	uint32_t key[4], since[5];
	uint32_t period2[2];
	bool again[2];
	uint32_t x0;
	int32_t now, cut, piece;
	bool open;
	int32_t later[9];
	int16_t v[MOST + 4];
} h;

static uint8_t ones[128];			/* bits that are 0 */
static uint16_t sums[64];
static uint8_t levels[64];

static OFTEN uint32_t clocks_of(uint32_t x) { return (x >> 9) * 0x26e978d5u; }	/* x / WINDOWS, if nothing is left over */

/* ---------------------------------------------------------------- the walk */

static OFTEN int32_t steady(uint32_t level)
{
	return pulse_curve[level >> PULSES] + curve(other_curve, level & OTHERS);
}
static OFTEN int32_t mixed(uint32_t sum, uint32_t clocks)
{
	uint64_t by = h.over[h.most - clocks];

	return curve(pulse_curve, (uint32_t)(((sum >> PULSES) << 10) * by >> 32)) + curve(other_curve, (uint32_t)((sum & OTHERS) * by >> 32));
}

static uint32_t ring(uint32_t x, unsigned k, unsigned tap)	/* k steps of the noise: at most 14, or 9 if tap is 6 */
{
	return x >> k | ((x ^ x >> tap) & ((1u << k) - 1)) << (15 - k);
}
static unsigned tap(void) { return R[0x0e] & 0x80 ? 6 : 1; }

static uint32_t running(uint32_t n)
{
	uint32_t sum = 0;

	if (h.runs & 1) {
		uint32_t at = h.done[0] + n, k = at * h.by[0] >> 16, s = h.triangle;

		at -= k * h.period[0];
		sum += LEVEL_TRIANGLE * ((uint32_t)(sums[s + k] - sums[s]) * h.period[0] - h.done[0] * levels[s] + at * levels[s + k]);
		h.done[0] = at;
		h.triangle = (s + k) & 31;
	}
	if (h.runs & 2) {
		uint32_t at = h.done[1] + n, k = at * h.by[1] >> 16, s = h.noise, c;

		c = (ones[s & ((1u << k) - 1)] + k - 7) * h.period[1];
		at -= k * h.period[1];
		c -= s & 1 ? 0 : h.done[1];
		s = ring(s, k, tap());
		c += s & 1 ? 0 : at;
		h.done[1] = at;
		h.noise = s;
		sum += c * h.weight;
	}
	return sum;
}

static uint32_t edge(unsigned i)
{
	uint32_t d = 0, t;

	switch (i) {
	case PULSE1: case PULSE2:
		d = h.p[i].delta;
		h.p[i].delta = -d;
		t = h.p[i].span;
		h.at[i] += t;
		h.p[i].span = h.p[i].other;
		h.p[i].other = t;
		break;
	case TRIANGLE:
		h.at[i] += h.span[0];
		t = h.triangle = (h.triangle + 1) & 31;
		d = t & 15 ? t & 16 ? LEVEL_TRIANGLE : -LEVEL_TRIANGLE : 0;
		break;
	case NOISE:
		h.at[i] += h.span[1];
		t = h.noise;
		h.noise = ring(t, 1, tap());
		if ((t ^ h.noise) & 1)
			d = t & 1 ? h.weight : -h.weight;
		break;
	case SAMPLES:
		if (!h.silent) {
			if (h.shift & 1) {
				if (h.volume < 126)
					h.volume += 2, d = 2 * LEVEL_SAMPLES;
			} else if (h.volume > 1) {
				h.volume -= 2, d = -2 * LEVEL_SAMPLES;
			}
		}
		h.shift >>= 1;
		if (!--h.bits) {
			h.bits = 8;
			h.silent = !h.full;
			if (h.full)
				h.shift = h.buffer;
			h.full = 0;
		}
		h.since[SAMPLES] = h.at[i];
		h.at[i] += h.span[2];
		if (h.silent && !h.full) {
			h.at[i] = FAR;
			nes.apu.dmc_timer = (uint16_t)(h.span[2] / WINDOWS);
		}
		break;
	}
	return d;
}

static void walk(void)
{
	uint32_t last = h.last, level = h.level + h.change, sum = h.sum + h.change * h.rest, r, n = h.clocks, next = h.next;
	int16_t *out = h.out;

	h.change = 0;
	for (;;) {
		uint32_t x = h.end, d;
		unsigned which = 5;

		for (unsigned i = 0; i < 5; i++)
			if (h.at[i] <= x)
				x = h.at[i], which = i;
		if (x > last) {
			if (h.runs)
				sum += running(h.left);
			*out++ = (int16_t)mixed(sum, n);
			last += h.rate;
			if (h.runs) {
				for (; x > last; last += h.rate) {
					n = h.most;
					next += h.less;
					if (next >= WINDOWS)
						next -= WINDOWS, n--;
					*out++ = (int16_t)mixed(level * n + running(n), n);
				}
			} else if (x > last) {
				int32_t v = steady(level);

				do {
					*out++ = (int16_t)v;
					last += h.rate;
				} while (x > last);
			}
			r = (last - x) / WINDOWS + 1;
			next = r * WINDOWS - (last - x + 1);
			n = h.most - (next < h.less);
			sum = level * n;
			h.left = n;
		} else {
			r = (last - x) / WINDOWS + 1;
			next = r * WINDOWS - (last - x + 1);
		}
		if (which == 5)
			break;
		d = edge(which);
		level += d;
		sum += d * r;
	}
	if (h.runs)
		sum += running(h.left - r);
	h.left = h.rest = r;
	h.clocks = n;
	h.next = next;
	h.last = last;
	h.level = level;
	h.sum = sum;
	h.out = out;
}

/* ---------------------------------------------------------------- what the walk has to know of the channels */

/* x: now.  X_now() brings nes.apu up to it */
static uint32_t steps_since(unsigned i, uint32_t x, uint32_t period)
{
	uint32_t t = clocks_of(x - h.since[i]), *timer, k;

	(void)timer;
	h.since[i] = x;
	if (t < nes.apu.timer[i]) {
		nes.apu.timer[i] -= t;
		return 0;
	}
	t -= nes.apu.timer[i];
	k = t / period;
	nes.apu.timer[i] = (uint16_t)(period - (t - k * period));
	return k + 1;
}
static void pulse_now(unsigned i, uint32_t x)
{
	nes.apu.step[i] = (nes.apu.step[i] + steps_since(i, x, h.period2[i])) & 7;
}
static void pulse_set(unsigned i, uint32_t x, bool begins)
{
	const apu_t *a = &nes.apu;
	uint32_t v = a->length[i] && !too_high_or_low(i) ? volume(i) : 0, key, duty = R[4 * i] >> 6, wave, run, old;
	static const uint8_t high[4] = { 1, 2, 4, 6 };

	key = v | duty << 4 | (uint32_t)a->period[i] << 8;
	if (key == h.key[i] && !begins)
		return;
	h.key[i] = key;
	pulse_now(i, x);
	if (begins)
		nes.apu.step[i] = 0;
	h.period2[i] = 2 * (a->period[i] + 1u);
	old = (int32_t)h.p[i].delta < 0 ? -h.p[i].delta : 0;
	h.change -= old;
	h.at[i] = FAR;
	h.p[i].delta = 0;
	if (!v)
		return;
	wave = waves[duty] * 0x101u >> a->step[i];
	v <<= PULSES;
	old = h.period2[i] * WINDOWS;
	h.p[i].delta = v;
	h.p[i].span = high[duty] * old;
	h.p[i].other = (8 - high[duty]) * old;
	if (wave & 1) {
		h.change += v;
		h.p[i].delta = -v;
		h.p[i].other = h.p[i].span;
		h.p[i].span = (8 - high[duty]) * old;
		wave = ~wave;
	}
	run = __builtin_ctz(wave);
	h.at[i] = x + a->timer[i] * WINDOWS + (run - 1) * old;
}

static uint32_t hears_triangle(void)
{
	return h.how[0] == RUNS ? 0 : LEVEL_TRIANGLE * (h.key[2] == (1u | 1 << 12) ? 7 : levels[h.triangle]);
}
static void triangle_now(uint32_t x)
{
	apu_t *a = &nes.apu;
	uint32_t k, period = h.key[2] & 0xfff;

	if (h.how[0] == STEPS) {
		a->timer[2] = (uint16_t)clocks_of(h.at[2] - x);
	} else if (h.how[0] == RUNS) {
		a->timer[2] = (uint16_t)(period - h.done[0]);
	} else if (h.key[2] != FAR) {
		k = steps_since(2, x, period);
		if (h.key[2] >> 12)
			h.triangle = (h.triangle + k) & 31;
	}
	h.since[2] = x;
	a->step[2] = (uint8_t)h.triangle;
}
static void triangle_set(uint32_t x)
{
	apu_t *a = &nes.apu;
	uint32_t period = triangle_period() + 1, key = period | (uint32_t)triangle_runs() << 12;

	if (key == h.key[2] && !h.again[0])
		return;
	if (h.key[2] != FAR) {
		triangle_now(x);
		h.change -= hears_triangle();
	}
	h.key[2] = key;
	h.again[0] = 0;
	h.how[0] = RESTS;
	h.runs &= ~1u;
	h.at[2] = FAR;
	if (key >> 12 && period > 1) {
		h.how[0] = STEPS;
		h.at[2] = x + a->timer[2] * WINDOWS;
		h.span[0] = period * WINDOWS;
		if (period < 28) {
			if (a->timer[2] > period) {
				h.again[0] = 1;
			} else {
				h.how[0] = RUNS;
				h.runs |= 1;
				h.at[2] = FAR;
				h.done[0] = period - a->timer[2];
				h.period[0] = period;
				h.by[0] = 65536 / period + 1;
			}
		}
	}
	h.change += hears_triangle();
}

static uint32_t hears_noise(void)
{
	return h.how[1] == RUNS || h.noise & 1 ? 0 : h.weight;
}
static void noise_now(uint32_t x)
{
	apu_t *a = &nes.apu;
	uint32_t k, period = h.key[3] & 0xffff, s = h.noise, t = h.key[3] >> 31 ? 6 : 1;

	if (h.how[1] == STEPS) {
		a->timer[3] = (uint16_t)clocks_of(h.at[3] - x);
	} else if (h.how[1] == RUNS) {
		a->timer[3] = (uint16_t)(period - h.done[1]);
	} else if (h.key[3] != FAR) {
		k = steps_since(3, x, period);
		if (t == 6)
			k %= 93;
		else
			for (; k >= 120; k -= 120)
				s ^= ring(s, 8, 1);
		for (; k > 9; k -= 9)
			s = ring(s, 9, t);
		s = ring(s, k, t);
	}
	h.since[3] = x;
	h.noise = s;
	a->noise = (uint16_t)s;
}
static void noise_set(uint32_t x)
{
	apu_t *a = &nes.apu;
	uint32_t v = a->length[NOISE] ? volume(NOISE) : 0, period = noise_clocks[nes.region == PAL][R[0x0e] & 15];
	uint32_t key = period | v << 16 | (R[0x0e] & 0x80u) << 24;

	if (key == h.key[3] && !h.again[1])
		return;
	if (h.key[3] != FAR) {
		noise_now(x);
		h.change -= hears_noise();
	}
	h.key[3] = key;
	h.again[1] = 0;
	h.how[1] = RESTS;
	h.runs &= ~2u;
	h.at[3] = FAR;
	h.weight = v * LEVEL_NOISE;
	if (v) {
		h.how[1] = STEPS;
		h.at[3] = x + a->timer[3] * WINDOWS;
		h.span[1] = period * WINDOWS;
		if (period <= 32) {
			if (a->timer[3] > period) {
				h.again[1] = 1;
			} else {
				h.how[1] = RUNS;
				h.runs |= 2;
				h.at[3] = FAR;
				h.done[1] = period - a->timer[3];
				h.period[1] = period;
				h.by[1] = 65536 / period + 1;
			}
		}
	}
	h.change += hears_noise();
}

static void samples_now(uint32_t x)
{
	apu_t *a = &nes.apu;
	uint32_t t, k, period = h.span[2] / WINDOWS;

	if (h.at[4] != FAR) {
		a->dmc_timer = (uint16_t)clocks_of(h.at[4] - x);
	} else {
		t = clocks_of(x - h.since[4]);
		if (t < a->dmc_timer) {
			a->dmc_timer -= t;
		} else {
			t -= a->dmc_timer;
			k = t / period;
			a->dmc_timer = (uint16_t)(period - (t - k * period));
			k++;
			h.bits = (uint8_t)(((h.bits - 1 - k) & 7) + 1);
			h.shift = k > 7 ? 0 : h.shift >> k;
		}
	}
	h.since[4] = x;
	a->dmc_bits = h.bits;
	a->dmc_shift = h.shift;
	a->dmc_silent = h.silent;
	a->dmc_level = h.volume;
}
static void samples_go(uint32_t x)
{
	h.at[4] = h.silent && !h.full ? FAR : x + nes.apu.dmc_timer * WINDOWS;
}

static uint32_t x_of(int32_t clock) { return h.x0 + (uint32_t)clock * WINDOWS; }

static void open_ears(void)
{
	apu_t *a = &nes.apu;
	uint32_t x = (uint32_t)a->phase;

	h.last = h.rate - 1;
	h.rest = (h.last - x) / WINDOWS + 1;
	h.left = h.rest;
	h.next = h.rest * WINDOWS - (h.last - x + 1);
	h.clocks = h.most - (h.next < h.less);
	h.level = h.change = 0;
	h.sum = (uint32_t)(a->sum[0] + a->sum[1]) << PULSES;
	h.sum += (uint32_t)(a->sum[2] * LEVEL_TRIANGLE + a->sum[3] * LEVEL_NOISE + a->sum[4] * LEVEL_SAMPLES);
	h.out = h.v;
	if (a->window_at & 1)
		*h.out++ = a->window[(a->window_at - 1) & 31];
	for (unsigned i = 0; i < 5; i++)
		h.since[i] = x;
	h.runs = 0;
	h.triangle = a->step[2];
	h.noise = a->noise;
	h.key[2] = h.key[3] = FAR;
	h.how[0] = h.how[1] = RESTS;
	for (unsigned i = 0; i < 2; i++) {
		h.p[i].delta = 0;
		h.period2[i] = 2 * (a->period[i] + 1u);
		h.key[i] = FAR;
		pulse_set(i, x, false);
	}
	triangle_set(x);
	noise_set(x);
	h.shift = a->dmc_shift;
	h.bits = a->dmc_bits;
	h.silent = a->dmc_silent != 0;
	h.volume = a->dmc_level;
	h.span[2] = dmc_period() * WINDOWS;
	h.at[4] = h.silent && !h.full ? FAR : x + a->dmc_timer * WINDOWS;
	h.change += h.volume * LEVEL_SAMPLES;
	h.open = true;
}

/* ---------------------------------------------------------------- from windows to samples */

static void filter(const int16_t *v, const int16_t *end, int16_t (*to)[2])
{
	int32_t *l = h.later, *f = nes.apu.filter;

	for (; v < end; v += 2) {
		int32_t x = v[1], s, a = x * 243, b = x * -637, c = x * 1353, d = x * -3016, g = x * 10249;

		s = l[0] + a;
		l[0] = l[1] + b;
		l[1] = l[2] + c;
		l[2] = l[3] + d;
		l[3] = l[4] + g + v[0] * 16384;
		l[4] = l[5] + g;
		l[5] = l[6] + d;
		l[6] = l[7] + c;
		l[7] = l[8] + b;
		l[8] = a;
		if (!to)
			continue;
		f[0] += ((s >> 14) - (f[0] >> 13)) * FADE;
		s = (f[0] >> 13) - (f[1] >> 14);
		f[1] += s * BASS;
		s = (s * LOUD + 128) >> 8;
		(*to)[0] = (*to)[1] = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
		to++;
	}
}

static struct {
	int32_t now, sum;
	uint32_t phase;
	unsigned windows, first, at;
	int32_t level[2 * SOUND_MOST + 64];
} chip;

static void chip_to(int32_t clock)
{
	while (chip.now < clock) {
		uint32_t n = (h.rate - chip.phase + WINDOWS - 1) / WINDOWS;

		if (n > (uint32_t)(clock - chip.now))
			n = (uint32_t)(clock - chip.now);
		chip.sum += cart_sound(n);
		chip.now += (int32_t)n;
		chip.phase += n * WINDOWS;
		if (chip.phase >= h.rate) {
			uint32_t length = chip.phase / WINDOWS, lift = 1 << 20;

			chip.level[chip.windows++] = (int32_t)((2u * (uint32_t)chip.sum + lift * length) / length) - (int32_t)lift;
			chip.sum = 0;
			chip.phase -= h.rate;
		}
	}
}

static void piece_ends(void)
{
	unsigned n = (unsigned)(h.out - h.v) / 2, room;
	static int16_t nowhere[MOST][2];
	int16_t *from = h.v + (nes.apu.window_at & 1);

	if (cart.sound)
		for (int16_t *v = from; v < h.out; v++) {
			int32_t s = *v + chip.level[chip.at++];

			*v = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
		}
	nes.apu.window_at = (uint8_t)((nes.apu.window_at + (h.out - from)) & 31);
	room = SOUND_MOST - nes_sounds;
	filter(h.v, h.v + 2 * n, room < n ? nowhere : nes_sound + nes_sounds);
	if (room < n) {						/* nobody took them: what does not fit any more is lost */
		n = room;
		memcpy(nes_sound + nes_sounds, nowhere, n * sizeof(*nowhere));
	}
	nes_sounds += n;
}

static void few(int32_t clock)
{
	apu_t *a = &nes.apu;

	while (a->now < clock) {
		int32_t n = least(clock - a->now, a->dmc_timer);

		for (unsigned i = 0; i < 4; i++)
			n = least(n, a->timer[i]);
		a->sum[PULSE1] += n * (int32_t)pulse(PULSE1);
		a->sum[PULSE2] += n * (int32_t)pulse(PULSE2);
		a->sum[TRIANGLE] += n * (int32_t)triangle();
		a->sum[NOISE] += n * (int32_t)noise();
		a->sum[SAMPLES] += n * a->dmc_level;
		a->now += n;
		a->phase += n * WINDOWS;
		for (unsigned i = PULSE1; i <= PULSE2; i++)
			if (!(a->timer[i] -= n)) {
				a->timer[i] = (uint16_t)(2 * (a->period[i] + 1u));
				a->step[i] = (a->step[i] + 1) & 7;
			}
		if (!(a->timer[2] -= n)) {
			a->timer[2] = (uint16_t)(triangle_period() + 1);
			if (triangle_runs())
				a->step[2] = (a->step[2] + 1) & 31;
		}
		if (!(a->timer[3] -= n)) {
			a->timer[3] = noise_clocks[nes.region == PAL][R[0x0e] & 15];
			a->noise = (uint16_t)ring(a->noise, 1, tap());
		}
		if (!(a->dmc_timer -= n)) {
			a->dmc_timer = (uint16_t)dmc_period();
			if (!a->dmc_silent) {
				if (!(a->dmc_shift & 1))
					a->dmc_level -= a->dmc_level > 1 ? 2 : 0;
				else
					a->dmc_level += a->dmc_level < 126 ? 2 : 0;
			}
			a->dmc_shift >>= 1;
			if (!--a->dmc_bits) {
				a->dmc_bits = 8;
				a->dmc_silent = !h.full;
				if (h.full)
					a->dmc_shift = h.buffer;
				h.full = 0;
			}
		}
	}
}

static void close_ears(void)
{
	apu_t *a = &nes.apu;
	uint32_t x = x_of(h.cut);

	pulse_now(0, x);
	pulse_now(1, x);
	triangle_now(x);
	noise_now(x);
	samples_now(x);
	piece_ends();
	for (unsigned i = 1; i <= 32 && h.out - i >= h.v; i++)
		a->window[(a->window_at - i) & 31] = h.out[-(int)i];
	memset(a->sum, 0, sizeof(a->sum));
	a->phase = (int32_t)(x - (h.last - h.rate + 1));
	a->now = h.cut;
	h.open = false;
}

static void hear(int32_t clock)
{
	if (h.open) {
		int32_t to = least(clock, h.cut);

		while (h.now < to) {
			int32_t t = least(to, h.piece);

			for (unsigned i = 0; i < 2; i++)	/* the first step of a channel that will run then */
				if (h.again[i])
					t = least(t, (int32_t)clocks_of(h.at[2 + i] - h.x0));
			h.end = x_of(t);
			walk();
			h.now = t;
			if (h.again[0] && h.at[2] == h.end + h.span[0])
				triangle_set(h.end);
			if (h.again[1] && h.at[3] == h.end + h.span[1])
				noise_set(h.end);
			if (t == h.piece && t < h.cut) {
				piece_ends();
				if ((h.out - h.v) & 1)
					h.v[0] = h.out[-1];
				h.out = h.v + ((h.out - h.v) & 1);
				h.piece += PIECE;
			}
		}
		if (clock < h.cut)
			return;
		close_ears();
	}
	few(clock);
}

static const uint32_t *stretch(const uint32_t *p, int32_t clock)
{
	apu_t *a = &nes.apu;
	uint8_t before[4];
	uint32_t x;

	h.x0 = (uint32_t)a->phase - (uint32_t)a->now * WINDOWS;
	x = x_of(clock);
	h.cut = clock - (int32_t)(x % h.rate / WINDOWS);
	h.now = a->now;
	if (x >= h.rate) {
		h.piece = h.cut - (h.cut - a->now - 1) / PIECE * PIECE;
		open_ears();
	}
	for (;;) {
		int32_t t = turn_at(a), w = (int32_t)(*p >> 13), n = least(t, w);
		unsigned what = 0, reg, begins = 0;
		bool last = false;
		uint32_t old = 0;

		if (n >= clock)
			break;
		if (w == n && (*p >> 8 & 31) == 0x10) {
			hear(n);
			if (h.open)
				samples_now(x_of(n));
			last = a->dmc_timer == 1;
		}
		hear(n + 1);
		if (h.open)
			a->now = n + 1;
		x = x_of(n + 1);
		memcpy(before, a->length, 4);
		if (t == n) {
			what = turn(a, n);
			if (what & QUARTER)
				quarter();
			if (what & HALF)
				half();
		}
		for (; *p >> 13 == (uint32_t)n; p++) {
			uint8_t v = (uint8_t)*p;

			reg = *p >> 8 & 31;
			if (reg == BYTE) {
				if (h.open && !h.full && h.silent)
					samples_now(x);
				h.full = 1;
				h.buffer = v;
				if (h.open && h.at[4] == FAR)
					samples_go(x);
				continue;
			}
			written(a, reg, v, before[reg >> 2 & 3], n);
			if (reg == 3 || reg == 7)
				begins |= 1u << (reg >> 2);
			if (reg == 0x10) {
				if (h.open)
					samples_now(x);
				if (last)
					a->dmc_timer = (uint16_t)dmc_period();
				if (h.open) {
					h.span[2] = dmc_period() * WINDOWS;
					samples_go(x);
				}
			}
			if (reg == 0x11) {
				old = h.volume;
				h.volume = a->dmc_level = v & 0x7f;
				h.change += (h.volume - old) * LEVEL_SAMPLES;
			}
		}
		if (h.open) {
			/* written() has put the step back to 0 before the steps up to now were counted: pulse_set() knows */
			pulse_set(0, x, begins & 1);
			pulse_set(1, x, begins & 2);
			triangle_set(x);
			noise_set(x);
		}
	}
	hear(clock);
	return p;
}

static void finish(int32_t clock)
{
	const uint32_t *p = e.list;

	*e.end = ~0u;
	if (cart.sound)
		chip_to(clock);
	while (nes.apu.now < clock)
		p = stretch(p, least(clock, nes.apu.now + 40000));
	nes.apu.sum[CARTRIDGE] = chip.sum;
	chip.windows = chip.at = 0;
	e.end = e.list;
	e.know = 0;
}

void apu_loaded(void)
{
	apu_t *a = &nes.apu;
	unsigned at = a->window_at & ~1u;
	int16_t old[18];

	for (unsigned i = 0; i < 128; i++)
		ones[i] = (uint8_t)(7 - __builtin_popcount(i));
	for (unsigned i = 0; i < 64; i++) {
		levels[i] = (uint8_t)(i & 16 ? i & 15 : 15 - (i & 15));
		sums[i] = (uint16_t)(i ? sums[i - 1] + levels[i - 1] : 0);
	}
	h.rate = (uint32_t)clock_rate();
	h.most = h.rate / WINDOWS + 1;
	h.less = h.most * WINDOWS - h.rate;
	h.over[0] = (uint32_t)(0x100000000ull / h.most + 1);
	h.over[1] = (uint32_t)(0x100000000ull / (h.most - 1) + 1);
	for (unsigned i = 0; i < 18; i++)
		old[i] = a->window[(at + i - 18) & 31];
	memset(h.later, 0, sizeof(h.later));
	filter(old, old + 18, NULL);
	h.full = a->dmc_full;
	h.buffer = a->dmc_buffer;
	memcpy(e.reg, a->reg, sizeof(e.reg));
	e.end = e.list;
	e.know = 0;
	e.period = dmc_clocks[nes.region == PAL][e.reg[0x10] & 15];
	e.bit = a->now + a->dmc_timer - 1;
	e.bits = a->dmc_bits;
	e.take = e.bit + (e.bits - 1) * e.period;
	e.clear = !a->seq_clear ? NEVER : get_clock(a->now + 1) ? a->now : a->now + 1;
	e.flag = irq_at(a);
	chip.now = a->now;
	chip.sum = a->sum[CARTRIDGE];
	chip.phase = (uint32_t)a->phase;
	chip.windows = chip.at = 0;
	plan();
}

void apu_rebase(int32_t clocks)
{
	apu_to(clocks);
	finish(clocks);
	rebase(clocks);
	e.clear -= e.clear == NEVER ? 0 : clocks;
	e.flag = irq_at(&nes.apu);
	e.bit = nes.apu.dmc_timer - 1;
	e.bits = nes.apu.dmc_bits;
	e.take = e.bit + (e.bits - 1) * e.period;
	chip.now -= clocks;
	plan();
}
