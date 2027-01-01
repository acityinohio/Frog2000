/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the fast version of apu.c.  First in C, for tests.
 */
#ifndef FAST_SOUND
#define FAST_SOUND
#endif
#pragma GCC optimize ("Os")
#include <stddef.h>
#include "apu.c"

int16_t nes_sound[SOUND_MOST + 1400][2];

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

static struct ears {
	uint32_t at[5];				/* when something happens to this channel, FAR: nothing */
	uint32_t end;				/* and where the walk ends */
	uint32_t part[5];			/* what the channel gives to the level */
	uint32_t weight[2];			/* of a pulse when it is high */
	uint32_t low[2], high[2];		/* how long it is so */
	uint32_t last;				/* of the window under way */
	uint32_t level, sum;			/* now; of this window if nothing else happens */
	uint32_t change;			/* of the level, since the walk ended */
	uint32_t rest;				/* clocks of this window behind the end of the walk */
	uint32_t left;				/* clocks of this window that are not done for channels that run */
	uint32_t clocks;			/* of this window */
	uint32_t next;				/* so far behind its beginning is the first clock of the next one */
	int16_t *out;
	uint32_t span[5];			/* a step */
	uint32_t noise_weight;
	uint32_t triangle, noise;
	uint32_t runs;				/* bit 0: triangle, bit 1: noise */
	int32_t done[2];
	uint32_t period[2], by[2];		/* of channels that run: clocks of this step, of a step; 65536 / that */
	uint32_t rate, most, less, over[2];
	uint8_t shift, bits, silent, full, buffer, volume;		/* samples */
	/* not for the walk */
	uint32_t step[5];			/* when the timer begins anew, where the walk does not count */
	uint32_t key[4];
	uint32_t stepped;			/* when the sample channel did its last step */
	uint32_t x0, x;
	int32_t now, cut, stop;
	int32_t later[9];
	int16_t v[MOST + 4];
} h;

static uint8_t ones[128];			/* bits that are 0 */
static uint16_t sums[64];
static uint8_t levels[64];

static OFTEN uint32_t clocks_of(uint32_t x) { return (x >> 9) * 0x26e978d5u; }	/* x / WINDOWS, if nothing is left over */
static uint32_t x_of(int32_t clock) { return h.x0 + (uint32_t)clock * WINDOWS; }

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

static uint32_t triangle_runs_for(int32_t n)
{
	int32_t at = h.done[0] + n, k = at < 0 ? 0 : (int32_t)((uint32_t)at * h.by[0] >> 16), s = (int32_t)h.triangle, sum;

	at -= k * (int32_t)h.period[0];
	sum = (sums[s + k] - sums[s]) * (int32_t)h.period[0] - h.done[0] * levels[s] + at * levels[s + k];
	h.done[0] = at;
	h.triangle = (s + k) & 31;
	return (uint32_t)sum;
}
static uint32_t noise_runs_for(int32_t n)
{
	int32_t at = h.done[1] + n, k = at < 0 ? 0 : (int32_t)((uint32_t)at * h.by[1] >> 16), sum;
	uint32_t s = h.noise;

	sum = (ones[s & ((1u << k) - 1)] + k - 7) * (int32_t)h.period[1];
	at -= k * (int32_t)h.period[1];
	sum -= s & 1 ? 0 : h.done[1];
	s = ring(s, k, tap());
	sum += s & 1 ? 0 : at;
	h.done[1] = at;
	h.noise = s;
	return (uint32_t)sum;
}
static uint32_t running(uint32_t n)
{
	uint32_t sum = 0;

	if (h.runs & 1)
		sum += triangle_runs_for((int32_t)n) * LEVEL_TRIANGLE;
	if (h.runs & 2)
		sum += noise_runs_for((int32_t)n) * h.noise_weight;
	return sum;
}

static uint32_t edge(unsigned i)		/* the answer: how much louder it gets */
{
	uint32_t old = h.part[i], new = old, t;

	switch (i) {
	case PULSE1: case PULSE2:
		new = old ^ h.weight[i];
		h.at[i] += new ? h.high[i] : h.low[i];
		break;
	case TRIANGLE:
		h.at[i] += h.span[i];
		h.triangle = (h.triangle + 1) & 31;
		new = levels[h.triangle] * LEVEL_TRIANGLE;
		break;
	case NOISE:
		h.at[i] += h.span[i];
		h.noise = ring(h.noise, 1, tap());
		new = h.noise & 1 ? 0 : h.noise_weight;
		break;
	case SAMPLES:
		h.stepped = h.at[i];
		h.at[i] += h.span[i];
		if (!h.silent) {
			t = h.volume + (h.shift & 1 ? 2 : -2u);
			if (t < 128)
				h.volume = (uint8_t)t;
			new = h.volume * LEVEL_SAMPLES;
		}
		h.shift >>= 1;
		if (!--h.bits) {
			h.bits = 8;
			h.silent = !h.full;
			if (h.full)
				h.shift = h.buffer;
			else
				h.step[i] = h.at[i], h.at[i] = FAR;
			h.full = 0;
		}
		break;
	}
	h.part[i] = new;
	return new - old;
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

/* The last window is not complete.  nes.apu.sum wants to have each channel for itself */
static void last_window(uint32_t x, uint32_t end)
{
	static const uint32_t apart[5] = { 1, 1, 0xe52c3c81u, 0x00d95dd3u, 0x451ab30bu };	/* 1 / the weight */
	uint32_t clocks = clocks_of(end - x);

	for (unsigned i = 0; i < 5; i++) {
		uint32_t from = x, sum = 0;

		while (h.at[i] <= end) {
			sum += h.part[i] * clocks_of(h.at[i] - from);
			from = h.at[i];
			edge(i);
		}
		sum += h.part[i] * clocks_of(end - from);
		if (i < 2)
			sum >>= PULSES;
		else if (i == SAMPLES)
			sum = (sum >> 1) * apart[i];
		else
			sum *= apart[i];
		nes.apu.sum[i] += (int32_t)sum;
	}
	if (h.runs & 1)
		nes.apu.sum[TRIANGLE] += (int32_t)triangle_runs_for((int32_t)clocks);
	if (h.runs & 2)
		nes.apu.sum[NOISE] += (int32_t)(noise_runs_for((int32_t)clocks) * h.noise_weight * apart[NOISE]);
}

/* ---------------------------------------------------------------- what the walk has to know of the channels */

static uint32_t advance(unsigned i, uint32_t x)	/* where the walk does not count: how often did the timer begin anew? */
{
	uint32_t k;

	if (x < h.step[i])
		return 0;
	k = (x - h.step[i]) / h.span[i] + 1;
	h.step[i] += k * h.span[i];
	return k;
}
static void now(unsigned i, uint32_t x)		/* the channel i as it is at x */
{
	apu_t *a = &nes.apu;
	uint32_t k, t, s;

	if (h.at[i] != FAR && i > 1) {
		h.step[i] = h.at[i];
		return;
	}
	if (i - 2 < 2 && h.runs >> (i - 2) & 1) {
		h.step[i] = x + (uint32_t)((int32_t)h.period[i - 2] - h.done[i - 2]) * WINDOWS;
		return;
	}
	k = advance(i, x);
	switch (i) {
	case PULSE1: case PULSE2:
		a->step[i] = (a->step[i] + k) & 7;
		break;
	case TRIANGLE:
		if (h.key[2] >> 12)				/* it runs, with the period 0 */
			h.triangle = (h.triangle + k) & 31;
		break;
	case NOISE:
		s = h.noise;
		t = h.key[3] >> 31 ? 6 : 1;
		if (t == 6)
			k %= 93;
		else
			for (; k >= 120; k -= 120)
				s ^= ring(s, 8, 1);
		for (; k > 9; k -= 9)
			s = ring(s, 9, t);
		h.noise = ring(s, k, t);
		break;
	case SAMPLES:
		if (k) {
			h.bits = (uint8_t)(((h.bits - 1 - k) & 7) + 1);
			h.shift = k > 7 ? 0 : h.shift >> k;
			h.stepped = h.step[i] - h.span[i];
		}
		break;
	}
}
static void gives(unsigned i, uint32_t part)
{
	h.change += part - h.part[i];
	h.part[i] = part;
}

static void pulse_set(unsigned i)
{
	const apu_t *a = &nes.apu;
	uint32_t v = a->length[i] && !too_high_or_low(i) ? volume(i) : 0, key, duty = R[4 * i] >> 6, wave;
	static const uint8_t high[4] = { 1, 2, 4, 6 };

	key = v | duty << 4 | (uint32_t)a->period[i] << 8;
	if (key == h.key[i])
		return;
	h.key[i] = key;
	now(i, h.x);
	h.span[i] = 2 * (a->period[i] + 1u) * WINDOWS;
	h.at[i] = FAR;
	if (v) {
		v <<= PULSES;
		h.weight[i] = v;
		h.high[i] = high[duty] * h.span[i];
		h.low[i] = (8 - high[duty]) * h.span[i];
		wave = waves[duty] * 0x101u >> a->step[i];
		if (wave & 1)
			wave = ~wave;
		else
			v = 0;
		h.at[i] = h.step[i] + (uint32_t)(__builtin_ctz(wave) - 1) * h.span[i];
	}
	gives(i, v);
}
static void triangle_set(void)
{
	uint32_t period = triangle_period() + 1, key = period | (uint32_t)triangle_runs() << 12;

	if (key == h.key[2])
		return;
	now(TRIANGLE, h.x);
	h.key[2] = key;
	h.runs &= ~1u;
	h.at[2] = FAR;
	h.span[2] = period * WINDOWS;
	gives(TRIANGLE, LEVEL_TRIANGLE * levels[h.triangle]);
	if (!(key >> 12))
		return;
	if (period == 1) {
		gives(TRIANGLE, LEVEL_TRIANGLE * 7);
	} else if (period < 28) {
		gives(TRIANGLE, 0);
		h.runs |= 1;
		h.period[0] = period;
		h.done[0] = (int32_t)(period - clocks_of(h.step[2] - h.x));
		h.by[0] = 65536 / period + 1;
	} else {
		h.at[2] = h.step[2];
	}
}
static void noise_set(void)
{
	apu_t *a = &nes.apu;
	uint32_t v = a->length[NOISE] ? volume(NOISE) : 0, period = noise_clocks[nes.region == PAL][R[0x0e] & 15];
	uint32_t key = period | v << 16 | (R[0x0e] & 0x80u) << 24;

	if (key == h.key[3])
		return;
	now(NOISE, h.x);
	h.key[3] = key;
	h.runs &= ~2u;
	h.at[3] = FAR;
	h.span[3] = period * WINDOWS;
	h.noise_weight = v * LEVEL_NOISE;
	if (v && period <= 32) {
		gives(NOISE, 0);
		h.runs |= 2;
		h.period[1] = period;
		h.done[1] = (int32_t)(period - clocks_of(h.step[3] - h.x));
		h.by[1] = 65536 / period + 1;
		return;
	}
	if (v)
		h.at[3] = h.step[3];
	gives(NOISE, h.noise & 1 ? 0 : h.noise_weight);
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
	unsigned windows, at;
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
	apu_t *a = &nes.apu;
	int16_t *v = h.v + (a->window_at & 1), *end = h.out;

	a->window_at = (uint8_t)((a->window_at + (end - v)) & 31);
	if (cart.sound)
		for (; v < end; v++) {
			int32_t s = *v + chip.level[chip.at++];

			*v = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
		}
	v = end - (a->window_at & 1);
	filter(h.v, v, nes_sound + nes_sounds);
	nes_sounds += (unsigned)(v - h.v) / 2;
	if (h.stop == h.cut) {
		for (unsigned i = 1; i <= 32 && end - i >= h.v; i++)
			a->window[(a->window_at - i) & 31] = end[-(int)i];
		h.stop = NEVER;
	} else {
		h.stop += PIECE;
	}
	h.v[0] = *v;
	h.out = h.v + (a->window_at & 1);
}

static void hear(int32_t clock)
{
	while (h.now < clock) {
		int32_t t = least(clock, h.stop);
		uint32_t from = h.x;

		h.x = h.end = x_of(t);
		if (h.now < h.cut)
			walk();
		else
			last_window(from, h.x);
		h.now = t;
		if (t == h.stop)
			piece_ends();
	}
}

static void tune(void)
{
	pulse_set(0);
	pulse_set(1);
	triangle_set();
	noise_set();
}

static const uint32_t *stretch(const uint32_t *p, int32_t clock)
{
	apu_t *a = &nes.apu;
	uint8_t before[4];
	uint32_t x = x_of(clock), base = x / h.rate * h.rate;

	h.now = a->now;
	h.cut = clock - (int32_t)((x - base) / WINDOWS);
	h.stop = h.cut > h.now ? h.cut - (h.cut - h.now - 1) / PIECE * PIECE : NEVER;
	for (;;) {
		int32_t t = turn_at(a), w = (int32_t)(*p >> 13), n = least(t, w);
		unsigned what = 0, reg;

		if (n >= clock)
			break;
		hear(n + 1);
		a->now = n + 1;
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
				h.full = 1;
				h.buffer = v;
				if (h.at[4] == FAR) {
					now(SAMPLES, h.x);
					h.at[4] = h.step[4];
				}
				continue;
			}
			if (reg == 3 || reg == 7) {
				now(reg >> 2, h.x);
				h.key[reg >> 2] = FAR;
			}
			written(a, reg, v, before[reg >> 2 & 3], n);
			if (reg == 0x10) {
				/* the timer that has just begun anew does so with the new period: 9.4 */
				now(SAMPLES, h.x);
				if (h.stepped == h.x)
					h.step[4] = h.x + dmc_period() * WINDOWS;
				h.span[4] = dmc_period() * WINDOWS;
				if (h.at[4] != FAR)
					h.at[4] = h.step[4];
			}
			if (reg == 0x11) {
				h.volume = a->dmc_level = v & 0x7f;
				gives(SAMPLES, h.volume * LEVEL_SAMPLES);
			}
		}
		tune();
	}
	hear(clock);
	a->now = clock;
	return p;
}

/* weight of a clock of each channel in sum[] */
static const uint32_t weights[5] = { 1 << PULSES, 1 << PULSES, LEVEL_TRIANGLE, LEVEL_NOISE, LEVEL_SAMPLES };

static void window_goes_on(uint32_t x)		/* from nes.apu.sum and the channels: what the walk has to know at x */
{
	uint32_t sum = 0, level = 0;

	h.rest = h.left = (h.last - x) / WINDOWS + 1;
	h.next = h.rest * WINDOWS - (h.last - x + 1);
	h.clocks = h.most - (h.next < h.less);
	for (unsigned i = 0; i < 5; i++) {
		sum += (uint32_t)nes.apu.sum[i] * weights[i];
		level += h.part[i];
	}
	h.level = level;
	h.sum = sum + level * h.rest;
	h.change = 0;
}

static void finish(int32_t clock)
{
	apu_t *a = &nes.apu;
	const uint32_t *p = e.list;
	uint32_t base;

	*e.end = ~0u;
	if (cart.sound)
		chip_to(clock);
	while (a->now < clock) {
		int32_t from = a->now, to = least(clock, from + 40000);

		h.x0 = h.x - (uint32_t)from * WINDOWS;
		if (h.x + (uint32_t)(to - from) * WINDOWS >= h.rate)
			memset(a->sum, 0, sizeof(a->sum));	/* the window under way will be over: what was in it is in h.sum */
		p = stretch(p, to);
		/* nes.apu as it is now, and times from the beginning of this window on */
		base = h.x - h.x % h.rate;
		for (unsigned i = 0; i < 5; i++) {
			now(i, h.x);
			if (i < 4)
				a->timer[i] = (uint16_t)clocks_of(h.step[i] - h.x);
			h.step[i] -= base;
			if (h.at[i] != FAR)
				h.at[i] -= base;
		}
		h.x -= base;
		h.stepped = FAR;
		h.last = h.rate - 1;
		a->phase = (int32_t)h.x;
		a->step[2] = (uint8_t)h.triangle;
		a->noise = (uint16_t)h.noise;
		a->dmc_timer = (uint16_t)clocks_of(h.step[4] - h.x);
		a->dmc_bits = h.bits;
		a->dmc_shift = h.shift;
		a->dmc_silent = h.silent;
		a->dmc_level = h.volume;
		window_goes_on(h.x);
	}
	if (nes_sounds > SOUND_MOST)				/* nobody took them: what does not fit any more is lost */
		nes_sounds = SOUND_MOST;
	a->sum[CARTRIDGE] = chip.sum;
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
	h.last = h.rate - 1;
	for (unsigned i = 0; i < 18; i++)
		old[i] = a->window[(at + i - 18) & 31];
	memset(h.later, 0, sizeof(h.later));
	filter(old, old + 18, NULL);
	h.v[0] = a->window[(a->window_at - 1) & 31];
	h.out = h.v + (a->window_at & 1);
	h.x = (uint32_t)a->phase;
	h.stepped = FAR;
	h.triangle = a->step[2];
	h.noise = a->noise;
	h.runs = 0;
	for (unsigned i = 0; i < 5; i++) {
		h.at[i] = FAR;
		h.part[i] = 0;
		h.step[i] = h.x + (i < 4 ? a->timer[i] : a->dmc_timer) * WINDOWS;
		if (i < 4)
			h.key[i] = FAR;
	}
	h.span[4] = dmc_period() * WINDOWS;
	h.shift = a->dmc_shift;
	h.bits = a->dmc_bits;
	h.silent = a->dmc_silent != 0;
	h.volume = a->dmc_level;
	h.full = a->dmc_full;
	h.buffer = a->dmc_buffer;
	if (!h.silent || h.full)
		h.at[4] = h.step[4];
	h.part[4] = h.volume * LEVEL_SAMPLES;
	tune();
	window_goes_on(h.x);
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
