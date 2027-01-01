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
#ifdef SOUND_ASM
#include "sound_mips.h"
#endif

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
enum { FULL = 32, LONG = 32, ROOM = 72 };	/* windows: so many go to the filter in one go; a level that stands that long */
enum { SPLIT_PULSES = 1, NOISE_RUNS = 2, TRIANGLE_RUNS = 4, RUNS = NOISE_RUNS | TRIANGLE_RUNS };
enum { NOISE_RUNS_TO = 16, TRIANGLE_RUNS_TO = 27 };	/* periods */
#define FAR 0xffffffffu
enum { MOST_AT_ONCE = 38000 };			/* clocks from one shift() to the next: 32 bits hold no more with the longest wave */
enum { ERA = 1 << 20 };				/* clocks: so seldom everything is brought up to now */

static struct ears {
	/* the walk */
	uint32_t at[5];				/* when something happens to this channel, FAR: nothing */
	uint32_t end;				/* where the walk ends; else: now */
	uint32_t last;				/* of the window under way */
	uint32_t level, sum;			/* triangle, noise and samples with their weights: now; of the whole window if nothing else
						 * happens */
	uint32_t pulses, pulse_sum;		/* of both pulses; the sum only counts with SPLIT_PULSES */
	uint32_t flags;
	uint32_t clocks;			/* of this window */
	uint32_t rest;				/* those of them behind end */
	uint32_t share;				/* 2^32 / clocks */
	uint32_t gone;				/* those of them that are done for channels that run */
	int16_t *out, *limit;			/* where the next window goes, where the buffer is full */
	uint32_t rate, most;			/* of a window: parts of a clock, clocks */
	int32_t lesser;				/* a window has a clock less than most if the next one begins so late: window_begins() */
	uint32_t over[2];			/* 2^32 / most, 2^32 / (most - 1) */
	uint32_t windows;			/* 2^52 / rate */
	uint32_t jump[2], wait[2], both[2];	/* pulses: the next change, the time from then to the one after, a whole wave */
	uint32_t span[5];			/* a step; not for pulses */
	uint32_t triangle, slope;		/* where it is; what a step changes */
	uint32_t noise, noise_weight, tap;
	uint32_t stepped;			/* when the sample channel did its last step */
	uint8_t shift, bits, silent, full, buffer, volume, spare[2];	/* the sample channel */
	uint32_t less;				/* so much a window is shorter than most clocks */
	int32_t done[2];			/* triangle and noise if they run: clocks of this step; the period; 65536 / that */
	uint32_t runs[2], by[2];
	/* the filter */
	int32_t filter[2], later[9];
	int16_t *from, (*to)[2];		/* windows that it has not seen, the next sample */
	/* from event to event */
	apu_t *apu;				/* of nes: so assembly needs no gp */
	const uint32_t *list;			/* the next write */
	const void *turn, *turns;		/* the next turn of the frame counter, and all of this region */
	const uint8_t *lengths;
	uint32_t era;				/* clocks before the picture */
	uint32_t due[5];			/* when the timer begins anew for the first time behind now, with era; only if at[] does not say it */
	uint32_t period[5];			/* in clocks */
	uint32_t key[4];			/* what the walk was told about the channels */
	void (*flush)(void), (*still)(int32_t, uint32_t), (*over_c)(uint32_t), (*rare)(uint32_t), (*tell)(void);
	int16_t pulse_curve[32], other_curve[64];
	uint8_t ones[128];			/* bits that are 1 */
	/* not for assembly */
	unsigned even;				/* window_at of from */
	int16_t *start;				/* of the buffer in use */
	const int16_t *before;			/* the end of the one before it, or NULL: then all windows before start are */
	int16_t old;				/* like this one */
	int16_t *dry;				/* windows that do not have the chip yet */
	int16_t v[2][ROOM];
} h;

#ifdef SOUND_ASM
#define PLACE(name, n) _Static_assert(offsetof(struct ears, name) == (n), "sound_mips.h is wrong")
PLACE(at, E_AT); PLACE(end, E_END); PLACE(last, E_LAST); PLACE(level, E_LEVEL); PLACE(sum, E_SUM);
PLACE(pulses, E_PULSES); PLACE(pulse_sum, E_PULSE_SUM); PLACE(flags, E_FLAGS); PLACE(clocks, E_CLOCKS);
PLACE(rest, E_REST); PLACE(share, E_SHARE); PLACE(gone, E_GONE); PLACE(out, E_OUT); PLACE(limit, E_LIMIT);
PLACE(rate, E_RATE); PLACE(most, E_MOST); PLACE(lesser, E_LESSER); PLACE(over, E_OVER); PLACE(windows, E_WINDOWS);
PLACE(jump, E_JUMP); PLACE(wait, E_WAIT); PLACE(both, E_BOTH); PLACE(span, E_SPAN); PLACE(triangle, E_TRIANGLE);
PLACE(slope, E_SLOPE); PLACE(noise, E_NOISE); PLACE(noise_weight, E_NOISE_WEIGHT); PLACE(tap, E_TAP);
PLACE(stepped, E_STEPPED); PLACE(shift, E_SHIFT); PLACE(bits, E_BITS); PLACE(silent, E_SILENT); PLACE(full, E_FULL);
PLACE(buffer, E_BUFFER); PLACE(volume, E_VOLUME); PLACE(less, E_LESS); PLACE(done, E_DONE); PLACE(runs, E_RUNS);
PLACE(by, E_BY); PLACE(filter, E_FILTER); PLACE(later, E_LATER); PLACE(from, E_FROM); PLACE(to, E_TO);
PLACE(apu, E_APU); PLACE(list, E_LIST); PLACE(turn, E_TURN); PLACE(turns, E_TURNS); PLACE(lengths, E_LENGTHS);
PLACE(era, E_ERA); PLACE(due, E_DUE); PLACE(period, E_PERIOD); PLACE(key, E_KEY); PLACE(flush, E_FLUSH);
PLACE(still, E_STILL); PLACE(over_c, E_OVER_C); PLACE(rare, E_RARE); PLACE(tell, E_TELL);
PLACE(pulse_curve, E_PULSE_CURVE); PLACE(other_curve, E_OTHER_CURVE); PLACE(ones, E_ONES);
#undef PLACE
#define PLACE(name, n) _Static_assert(offsetof(apu_t, name) == (n), "sound_mips.h is wrong")
PLACE(now, A_NOW); PLACE(period, A_PERIOD); PLACE(step, A_STEP); PLACE(length, A_LENGTH); PLACE(volume, A_VOLUME);
PLACE(divider, A_DIVIDER); PLACE(start, A_START); PLACE(sweep, A_SWEEP); PLACE(sweep_new, A_SWEEP_NEW);
PLACE(seq_from, A_SEQ_FROM); PLACE(seq_step, A_SEQ_STEP); PLACE(seq_mode, A_SEQ_MODE); PLACE(seq_reset, A_SEQ_RESET);
PLACE(seq_again, A_SEQ_AGAIN);
#undef PLACE
_Static_assert(E_LONG == LONG && E_CLOCK == WINDOWS && E_LEVEL_SAMPLES == LEVEL_SAMPLES && E_LEVEL_NOISE == LEVEL_NOISE &&
	       E_LOUD == LOUD && E_FADE == FADE && E_BASS == BASS && E_SPLIT_PULSES == SPLIT_PULSES &&
	       E_NOISE_RUNS == NOISE_RUNS && E_TRIANGLE_RUNS == TRIANGLE_RUNS && E_TRIANGLE_RUNS_TO == TRIANGLE_RUNS_TO &&
	       E_BYTE == BYTE && E_QUARTER == QUARTER && E_HALF == HALF && E_END_OF_TURN == END && E_NEVER == NEVER,
	       "sound_mips.h is wrong");
#endif
static uint16_t sums[64];			/* of the first levels of a triangle */
static uint8_t levels[64];

/* x / WINDOWS, if nothing is left over; below 0, too */
static OFTEN uint32_t clocks_of(uint32_t x) { return (uint32_t)((int32_t)x >> 9) * 0x26e978d5u; }
static uint32_t clock_now(void) { return h.era + (uint32_t)nes.apu.now; }

/* ---------------------------------------------------------------- a chip in the cartridge */

static struct {
	int32_t now, sum;
	uint32_t phase;
	unsigned windows, at;
	bool heard;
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
			int32_t v = (int32_t)((2u * (uint32_t)chip.sum + lift * length) / length) - (int32_t)lift;

			chip.level[chip.windows++] = v;
			chip.heard |= v != 0;
			chip.sum = 0;
			chip.phase -= h.rate;
		}
	}
}
static SELDOM void chip_mixed(void)
{
	for (; h.dry < h.out; h.dry++) {
		int32_t s = *h.dry + chip.level[chip.at++];

		*h.dry = (int16_t)(s > 32767 ? 32767 : s < -32768 ? -32768 : s);
	}
}

/* ---------------------------------------------------------------- from windows to samples */

static OFTEN int32_t cut(int32_t s) { return s > 32767 ? 32767 : s < -32768 ? -32768 : s; }

#ifndef SOUND_ASM
static void sound_filter(struct ears *e, const int16_t *end)
{
	int32_t *l = e->later, *f = e->filter;
	const int16_t *v = e->from;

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
		f[0] += ((s >> 14) - (f[0] >> 13)) * FADE;
		s = (f[0] >> 13) - (f[1] >> 14);
		f[1] += s * BASS;
		s = cut((s * LOUD + 128) >> 8);
		(*e->to)[0] = (*e->to)[1] = (int16_t)s;
		e->to++;
	}
	e->from = (int16_t *)end;
}
#else
void sound_filter(struct ears *e, const int16_t *end);
#endif

static void pairs(void)				/* all windows that are there, but for one without a partner */
{
	if (chip.heard)
		chip_mixed();
	sound_filter(&h, h.out - ((h.out - h.from) & 1));
}

/* the walk calls it when the buffer is full */
void sound_flush(void)
{
	pairs();
	h.before = h.from;
	h.start = h.start == h.v[0] ? h.v[1] : h.v[0];
	h.start[0] = *h.from;
	h.out = h.dry = h.start + (h.out - h.from);
	h.from = h.start;
	h.limit = h.start + FULL;
}

/* and here if the next k windows are all v, LONG of them or more */
void sound_still(int32_t v, uint32_t k)
{
	int32_t f0, f1, s, c = 2 * v;
	int16_t (*to)[2], (*end)[2];
	uint32_t n;

	if (chip.heard) {
		for (; k; k -= n) {
			n = k < FULL ? k : FULL;
			for (unsigned i = 0; i < n; i++)
				*h.out++ = (int16_t)v;
			if (h.out >= h.limit)
				sound_flush();
		}
		return;
	}
	n = 19 + (~(h.out - h.from) & 1);
	for (unsigned i = 0; i < n; i++)		/* then it is the same for the filter as if all had been v */
		h.out[i] = (int16_t)v;
	h.out += n;
	k -= n;
	pairs();
	to = h.to;
	h.to = end = to + k / 2;
	f0 = h.filter[0];
	f1 = h.filter[1];
	for (; to < end; to++) {
		s = c - (f0 >> 13);
		f0 += s * FADE;
		if (!s && (uint32_t)(c - (f1 >> 14) + 16384) < 32768)
			break;
		s = (f0 >> 13) - (f1 >> 14);
		f1 += s * BASS;
		to[0][0] = to[0][1] = (int16_t)cut((s * LOUD + 128) >> 8);
	}
	for (; to < end; to++) {			/* now only the high pass moves, and it only comes nearer */
		s = c - (f1 >> 14);
		if (!s)
			break;
		f1 += s * BASS;
		to[0][0] = to[0][1] = (int16_t)((s * LOUD + 128) >> 8);
	}
	for (; to < end; to++)
		*(uint32_t *)to = 0;
	h.filter[0] = f0;
	h.filter[1] = f1;
	h.before = NULL;
	h.old = (int16_t)v;
	h.out = h.from = h.dry = h.start;
	if (k & 1)
		*h.out++ = (int16_t)v;
}

/* ---------------------------------------------------------------- the walk */

static uint32_t ring(uint32_t x, unsigned k, unsigned tap)	/* k steps of the noise: at most 14, or 9 if tap is 6 */
{
	return x >> k | ((x ^ x >> tap) & ((1u << k) - 1)) << (15 - k);
}

/* the sum of a channel that runs in the next n clocks.  done: how much of its step is over; below 0 if the timer still
 * counts a longer period */
static uint32_t triangle_runs_for(int32_t n)
{
	int32_t at = h.done[0] + n, k = at < 0 ? 0 : (int32_t)((uint32_t)at * h.by[0] >> 16), s = (int32_t)h.triangle, sum;

	at -= k * (int32_t)h.runs[0];
	sum = (sums[s + k] - sums[s]) * (int32_t)h.runs[0] - h.done[0] * levels[s] + at * levels[s + k];
	h.done[0] = at;
	h.triangle = (s + k) & 31;
	return (uint32_t)sum;
}
static uint32_t noise_runs_for(int32_t n)
{
	int32_t at = h.done[1] + n, k = at < 0 ? 0 : (int32_t)((uint32_t)at * h.by[1] >> 16), sum;
	uint32_t s = h.noise;

	sum = (k - h.ones[s & ((1u << k) - 1)]) * (int32_t)h.runs[1];
	at -= k * (int32_t)h.runs[1];
	sum -= s & 1 ? 0 : h.done[1];
	s = ring(s, (unsigned)k, h.tap);
	sum += s & 1 ? 0 : at;
	h.done[1] = at;
	h.noise = s;
	return (uint32_t)sum;
}
static uint32_t running(uint32_t n)
{
	uint32_t sum = 0;

	if (h.flags & TRIANGLE_RUNS)
		sum += triangle_runs_for((int32_t)n) * LEVEL_TRIANGLE;
	if (h.flags & NOISE_RUNS)
		sum += noise_runs_for((int32_t)n) * h.noise_weight;
	return sum;
}

static OFTEN int32_t mean(const int16_t *curve_, uint32_t sum, uint32_t by)
{
	return curve(curve_, (uint32_t)((uint64_t)sum * by >> 32));
}

/* x lies behind the window under way: that one is over, and perhaps others */
void sound_over(uint32_t x)
{
	uint32_t next = (x - h.last - 1) % WINDOWS, n;	/* so far behind this window the first clock of the next one begins */
	int32_t v;

	if (h.flags & RUNS)
		h.sum += running(h.clocks - h.gone);
	h.gone = 0;
	*h.out++ = (int16_t)(mean(h.other_curve, h.sum, h.share) +
		(h.flags & SPLIT_PULSES ? mean(h.pulse_curve, h.pulse_sum * 1024, h.share) : h.pulse_curve[h.pulses]));
	h.last += h.rate;
	h.flags &= ~(uint32_t)SPLIT_PULSES;
	if (x > h.last && h.flags & RUNS) {
		for (; x > h.last; h.last += h.rate) {
			if (h.out >= h.limit)
				sound_flush();
			n = h.most;
			next += h.less;
			if (next >= WINDOWS)
				next -= WINDOWS, n--;
			*h.out++ = (int16_t)(mean(h.other_curve, h.level * n + running(n), h.over[h.most - n]) +
				h.pulse_curve[h.pulses]);
		}
	} else if (x > h.last) {
		uint32_t k = (x - h.last - 1) / h.rate + 1;

		h.last += k * h.rate;
		v = curve(h.other_curve, h.level) + h.pulse_curve[h.pulses];
		if (k >= LONG)
			sound_still(v, k);
		else while (k--)
			*h.out++ = (int16_t)v;
	}
	if (h.out >= h.limit)
		sound_flush();
}

/* a window that x lies in: its clocks.  The next one begins with the first clock behind last; the later that is, the fewer
 * are in this one */
static OFTEN void window_begins(uint32_t x)
{
	bool less = (int32_t)((h.rest - 1) * WINDOWS - (h.last - x)) < h.lesser;

	h.clocks = h.most - less;
	h.share = h.over[less];
	h.sum = h.level * h.clocks;
}

#ifndef SOUND_ASM
static void edge(unsigned i, uint32_t rest)	/* what happens to channel i, with so many clocks left in the window */
{
	uint32_t d = 0;

	switch (i) {
	case PULSE1: case PULSE2:
		if (!(h.flags & SPLIT_PULSES)) {
			h.flags |= SPLIT_PULSES;
			h.pulse_sum = h.pulses * h.clocks;
		}
		d = h.jump[i];
		h.jump[i] = -d;
		h.at[i] += h.wait[i];
		h.wait[i] = h.both[i] - h.wait[i];
		h.pulses += d;
		h.pulse_sum += d * rest;
		return;
	case TRIANGLE:
		h.at[i] += h.span[i];
		h.triangle = (h.triangle + 1) & 31;
		if (h.triangle & 15)
			d = h.slope;
		else					/* two steps of the same height, and then the other way */
			h.slope = -h.slope;
		break;
	case NOISE:
		h.at[i] += h.span[i];
		if ((h.noise ^ h.noise >> 1) & 1)
			d = h.noise & 1 ? h.noise_weight : -h.noise_weight;
		h.noise = ring(h.noise, 1, h.tap);
		break;
	case SAMPLES:
		h.stepped = h.at[i];
		h.at[i] += h.span[i];
		if (!h.silent && !(h.shift & 1 ? h.volume > 125 : h.volume < 2)) {
			d = h.shift & 1 ? 2 : -2u;
			h.volume = (uint8_t)(h.volume + d);
			d *= LEVEL_SAMPLES;
		}
		h.shift >>= 1;
		if (--h.bits)
			break;
		h.bits = 8;
		h.silent = !h.full;
		if (h.full) {
			h.shift = h.buffer;
		} else {
			h.due[i] = clock_now() + clocks_of(h.at[i] - h.end);
			h.at[i] = FAR;
		}
		h.full = 0;
		break;
	}
	h.level += d;
	h.sum += d * rest;
}

static void walk(void)
{
	for (;;) {
		uint32_t x = h.end;
		unsigned which = 5;
		bool over;

		for (unsigned i = 0; i < 5; i++)
			if (h.at[i] <= x)
				x = h.at[i], which = i;
		over = x > h.last;
		if (over)
			sound_over(x);
		h.rest = (h.last - x) / WINDOWS + 1;
		if (over)
			window_begins(x);
		if (which == 5)
			break;
		edge(which, h.rest);
	}
}
#endif

/* ---------------------------------------------------------------- what the walk has to know of the channels */

static void others_get(uint32_t level, uint32_t before)		/* louder or softer from now on */
{
	h.level += level - before;
	h.sum += (level - before) * h.rest;
}

/* Brings channel i up to now.  The answer: how often its timer began anew, if nobody counted it meanwhile */
static uint32_t timer_now(unsigned i)
{
	uint32_t clock = clock_now(), k = 0;

	if (i >= TRIANGLE && h.at[i] != FAR) {
		h.due[i] = clock + clocks_of(h.at[i] - h.end);
	} else if ((int32_t)(clock - h.due[i]) >= 0) {
		k = (clock - h.due[i]) / h.period[i] + 1;
		h.due[i] += k * h.period[i];
	}
	return k;
}
static void runs_now(void)
{
	if (h.flags & RUNS)
		h.sum += running(h.clocks - h.rest - h.gone);
	h.gone = h.clocks - h.rest;
}

static void pulse_now(unsigned i)
{
	nes.apu.step[i] = (nes.apu.step[i] + timer_now(i)) & 7;
}
static void triangle_now(void)
{
	uint32_t k;

	runs_now();
	if (h.flags & TRIANGLE_RUNS) {
		h.due[TRIANGLE] = clock_now() + h.runs[0] - (uint32_t)h.done[0];
		return;
	}
	k = timer_now(TRIANGLE);
	if (h.key[TRIANGLE] >> 12)			/* it goes on, with the period 0 */
		h.triangle = (h.triangle + k) & 31;
}
static void noise_now(void)
{
	uint32_t k, s = h.noise;

	runs_now();
	if (h.flags & NOISE_RUNS) {
		h.due[NOISE] = clock_now() + h.runs[1] - (uint32_t)h.done[1];
		return;
	}
	k = timer_now(NOISE);
	if (h.tap == 6)
		k %= 93;
	else
		for (; k >= 120; k -= 120)
			s ^= ring(s, 8, 1);
	for (; k > 9; k -= 9)
		s = ring(s, 9, h.tap);
	h.noise = ring(s, k, h.tap);
}
static void samples_now(void)
{
	uint32_t k = timer_now(SAMPLES);

	if (k) {
		h.bits = (uint8_t)(((h.bits - 1 - k) & 7) + 1);
		h.shift = k > 7 ? 0 : h.shift >> k;
		if (h.due[SAMPLES] - h.period[SAMPLES] == clock_now())
			h.stepped = h.end;
	}
}

static void pulse_set(unsigned i)
{
	static const uint8_t high[4] = { 1, 2, 4, 6 };
	const apu_t *a = &nes.apu;
	uint32_t v = a->length[i] && !too_high_or_low(i) ? volume(i) : 0, duty = R[4 * i] >> 6, was, span, wave;
	uint32_t key = v | duty << 4 | (uint32_t)a->period[i] << 8;

	if (key == h.key[i])
		return;
	h.key[i] = key;
	pulse_now(i);
	h.period[i] = 2 * (a->period[i] + 1u);
	was = (int32_t)h.jump[i] < 0 ? -h.jump[i] : 0;
	h.jump[i] = 0;
	h.at[i] = FAR;
	if (v) {
		span = h.period[i] * WINDOWS;
		h.both[i] = 8 * span;
		h.wait[i] = high[duty] * span;
		h.jump[i] = v;
		wave = waves[duty] * 0x101u >> a->step[i];
		if (wave & 1) {
			wave = ~wave;
			h.wait[i] = h.both[i] - h.wait[i];
			h.jump[i] = -v;
			was -= v;
		}
		h.at[i] = h.end + (h.due[i] - clock_now()) * WINDOWS + (uint32_t)(__builtin_ctz(wave) - 1) * span;
	}
	if (!was)
		return;
	if (!(h.flags & SPLIT_PULSES)) {
		h.flags |= SPLIT_PULSES;
		h.pulse_sum = h.pulses * h.clocks;
	}
	h.pulses -= was;
	h.pulse_sum -= was * h.rest;
}

static uint32_t triangle_level(void)		/* without what the walk counts otherwise */
{
	uint32_t key = h.key[TRIANGLE];

	return h.flags & TRIANGLE_RUNS ? 0 : (key == (1 << 12 | 1) ? 7u : levels[h.triangle]) * LEVEL_TRIANGLE;
}
static void triangle_set(void)
{
	uint32_t period = triangle_period() + 1, key = period | (uint32_t)triangle_runs() << 12, was;

	if (key == h.key[TRIANGLE])
		return;
	triangle_now();
	was = triangle_level();
	h.key[TRIANGLE] = key;
	h.period[TRIANGLE] = period;
	h.flags &= ~(uint32_t)TRIANGLE_RUNS;
	h.at[TRIANGLE] = FAR;
	if (key >> 12 && period > 1) {
		uint32_t to = h.due[TRIANGLE] - clock_now();

		if (period <= TRIANGLE_RUNS_TO) {
			h.flags |= TRIANGLE_RUNS;
			h.runs[0] = period;
			h.done[0] = (int32_t)(period - to);
			h.by[0] = 65536 / period + 1;
		} else {
			h.span[TRIANGLE] = period * WINDOWS;
			h.slope = h.triangle < 16 ? -(uint32_t)LEVEL_TRIANGLE : LEVEL_TRIANGLE;
			h.at[TRIANGLE] = h.end + to * WINDOWS;
		}
	}
	others_get(triangle_level(), was);
}

static uint32_t noise_level(void) { return h.flags & NOISE_RUNS || h.noise & 1 ? 0 : h.noise_weight; }
static void noise_set(void)
{
	apu_t *a = &nes.apu;
	uint32_t v = a->length[NOISE] ? volume(NOISE) : 0, period = noise_clocks[nes.region == PAL][R[0x0e] & 15], was;
	uint32_t key = v | (R[0x0e] & 0x8fu) << 4;

	if (key == h.key[NOISE])
		return;
	noise_now();
	was = noise_level();
	h.key[NOISE] = key;
	h.period[NOISE] = period;
	h.flags &= ~(uint32_t)NOISE_RUNS;
	h.at[NOISE] = FAR;
	h.tap = R[0x0e] & 0x80 ? 6 : 1;
	h.noise_weight = v * LEVEL_NOISE;
	if (v) {
		uint32_t to = h.due[NOISE] - clock_now();

		if (period <= NOISE_RUNS_TO) {
			h.flags |= NOISE_RUNS;
			h.runs[1] = period;
			h.done[1] = (int32_t)(period - to);
			h.by[1] = 65536 / period + 1;
		} else {
			h.span[NOISE] = period * WINDOWS;
			h.at[NOISE] = h.end + to * WINDOWS;
		}
	}
	others_get(noise_level(), was);
}

static void samples_go(void)			/* the sample channel has something to do */
{
	if (h.at[SAMPLES] == FAR) {
		samples_now();
		h.at[SAMPLES] = h.end + (h.due[SAMPLES] - clock_now()) * WINDOWS;
	}
}
static void samples_period(void)		/* 4010 was written */
{
	bool rests = h.at[SAMPLES] == FAR;

	samples_now();
	h.period[SAMPLES] = dmc_period();
	h.span[SAMPLES] = h.period[SAMPLES] * WINDOWS;
	if (h.stepped == h.end)				/* the timer that has just begun anew does so with the new one: 9.4 */
		h.due[SAMPLES] = clock_now() + h.period[SAMPLES];
	if (!rests)
		h.at[SAMPLES] = h.end + (h.due[SAMPLES] - clock_now()) * WINDOWS;
}
static void samples_level(uint8_t v)		/* 4011 */
{
	others_get(v * LEVEL_SAMPLES, h.volume * LEVEL_SAMPLES);
	h.volume = v;
}

static void tell(void)
{
	pulse_set(PULSE1);
	pulse_set(PULSE2);
	triangle_set();
	noise_set();
}

/* ---------------------------------------------------------------- through the picture */

/* what was written in the clock n.  before: the lengths before this clock */
static void late_write(uint32_t what, const uint8_t *before, int32_t n)
{
	unsigned reg = what >> 8 & 31;
	uint8_t v = (uint8_t)what;

	if (reg == BYTE) {
		h.full = 1;
		h.buffer = v;
		samples_go();
		return;
	}
	if (reg == 3 || reg == 7) {
		pulse_now(reg >> 2);
		h.key[reg >> 2] = FAR;
	}
	written(&nes.apu, reg, v, before[reg >> 2 & 3], n);
	if (reg == 0x10)
		samples_period();
	else if (reg == 0x11)
		samples_level(v & 0x7f);
}

#ifdef SOUND_ASM
static void rare(uint32_t what)			/* assembly does the others, and has done all up to the clock behind this one */
{
	late_write(what, nes.apu.length, nes.apu.now - 1);
}
void sound_late(struct ears *, int32_t clock);
#else
static void shift(void)				/* times count from the beginning of the window under way again */
{
	uint32_t base = h.last + 1 - h.rate;

	for (unsigned i = 0; i < 5; i++)
		if (h.at[i] != FAR)
			h.at[i] -= base;
	h.end -= base;
	h.last -= base;
	h.stepped = FAR;
}

static void sound_late(struct ears *unused, int32_t clock)
{
	apu_t *a = &nes.apu;
	uint8_t before[4];

	(void)unused;
	for (;;) {
		int32_t t = turn_at(a), n = least(least(t, (int32_t)(*h.list >> 13)), clock - 1);

		h.end += (uint32_t)(n + 1 - a->now) * WINDOWS;
		a->now = n + 1;
		walk();
		if (n == clock - 1 && t != n && (int32_t)(*h.list >> 13) != n)
			break;
		memcpy(before, a->length, 4);
		if (t == n) {
			unsigned what = turn(a, n);

			if (what & QUARTER)
				quarter();
			if (what & HALF)
				half();
		}
		for (; *h.list >> 13 == (uint32_t)n; h.list++)
			late_write(*h.list, before, n);
		tell();
	}
	shift();
}
#endif

static void finish(int32_t clock)
{
	*e.end = ~0u;
	h.list = e.list;
	h.to = nes_sound + nes_sounds;
	if (cart.sound) {
		chip_to(clock);
		h.dry = h.out;
	}
	for (; clock - nes.apu.now > MOST_AT_ONCE; )
		sound_late(&h, nes.apu.now + MOST_AT_ONCE);
	sound_late(&h, clock);
	pairs();
	h.even += 2 * ((unsigned)(h.to - nes_sound) - nes_sounds);
	nes_sounds = (unsigned)(h.to - nes_sound);
	if (nes_sounds > SOUND_MOST)			/* nobody took them: what does not fit any more is lost */
		nes_sounds = SOUND_MOST;
	e.end = e.list;
	e.know = 0;
	if (cart.sound) {
		chip.windows = chip.at = 0;
		chip.heard = false;
	}
}

/* ---------------------------------------------------------------- states */

static SELDOM void all_now(void)
{
	pulse_now(PULSE1);
	pulse_now(PULSE2);
	triangle_now();
	noise_now();
	samples_now();
	bits_to(nes.apu.now);
}

/* Between two pictures: nes.apu as the simple version has it.  The sound goes on behind it as if nothing had been */
void apu_saving(void)
{
	apu_t *a = &nes.apu;
	uint32_t clock = clock_now();
	int32_t m;

	all_now();
	for (unsigned i = 0; i < 4; i++)
		a->timer[i] = (uint16_t)(h.due[i] - clock);
	a->dmc_timer = (uint16_t)(h.due[SAMPLES] - clock);
	a->step[TRIANGLE] = (uint8_t)h.triangle;
	a->noise = (uint16_t)h.noise;
	a->dmc_bits = h.bits;
	a->dmc_shift = h.shift;
	a->dmc_silent = h.silent;
	a->dmc_level = h.volume;
	a->phase = (int32_t)(h.end - (h.last + 1 - h.rate));
	a->sum[SUM_PULSES] = (int32_t)((h.flags & SPLIT_PULSES ? h.pulse_sum : h.pulses * h.clocks) - h.pulses * h.rest);
	a->sum[SUM_OTHERS] = (int32_t)(h.sum - h.level * h.rest);
	a->sum[SUM_CARTRIDGE] = chip.sum;
	memcpy(a->filter, h.filter, sizeof(a->filter));
	a->window_at = (h.even + (unsigned)(h.out - h.from)) & 31;
	for (m = 1; m <= 32; m++) {
		int32_t here = (int32_t)(h.out - h.start);

		a->window[(a->window_at - m) & 31] = m <= here ? h.out[-m] : h.before ? h.before[here - m] : h.old;
	}
}

void apu_loaded(void)
{
	apu_t *a = &nes.apu;
	unsigned odd = a->window_at & 1;
	int16_t nowhere[16][2];
	uint32_t x;

	for (unsigned i = 0; i < 64; i++) {
		levels[i] = (uint8_t)(i & 16 ? i & 15 : 15 - (i & 15));
		sums[i] = (uint16_t)(i ? sums[i - 1] + levels[i - 1] : 0);
	}
	memset(&h, 0, sizeof(h));
	h.apu = a;
	h.turns = turns[nes.region == PAL];
	h.turn = &turns[nes.region == PAL][a->seq_mode != 0][a->seq_step];
	h.lengths = lengths;
#ifdef SOUND_ASM
	h.rare = rare;
	h.tell = tell;
#endif
	for (unsigned i = 0; i < 128; i++)
		h.ones[i] = (uint8_t)__builtin_popcount(i);
	memcpy(h.pulse_curve, pulse_curve, sizeof(pulse_curve));
	memcpy(h.other_curve, other_curve, sizeof(other_curve));
	h.flush = sound_flush;
	h.still = sound_still;
	h.over_c = sound_over;
	h.rate = (uint32_t)clock_rate();
	h.most = h.rate / WINDOWS + 1;
	h.less = h.most * WINDOWS - h.rate;
	h.lesser = (int32_t)h.less - (WINDOWS - 1);
	h.over[0] = (uint32_t)(0x100000000ull / h.most + 1);
	h.over[1] = (uint32_t)(0x100000000ull / (h.most - 1) + 1);
	h.windows = (uint32_t)((1ull << 52) / h.rate + 1);
	h.last = h.rate - 1;
	/* the last windows, and the filter once more over those that it still needs */
	h.start = h.v[0];
	h.out = h.dry = h.start + 32;
	h.limit = h.start + FULL;
	for (unsigned i = 1; i <= 32; i++)
		h.out[-(int)i] = a->window[(a->window_at - i) & 31];
	h.from = h.out - odd - 18;
	h.to = nowhere;
	sound_filter(&h, h.out - odd);
	memcpy(h.filter, a->filter, sizeof(h.filter));
	h.end = x = (uint32_t)a->phase;
	h.rest = (h.last - x) / WINDOWS + 1;
	window_begins(x);
	h.gone = h.clocks - h.rest;
	h.stepped = FAR;
	h.even = a->window_at - odd;
	nes.apu.now = a->now;
	for (unsigned i = 0; i < 5; i++) {
		h.at[i] = FAR;
		h.due[i] = (uint32_t)a->now + (i < 4 ? a->timer[i] : a->dmc_timer);
		h.period[i] = 1;
	}
	h.key[PULSE1] = h.key[PULSE2] = h.key[NOISE] = FAR;
	h.tap = 1;
	h.triangle = a->step[TRIANGLE];
	h.noise = a->noise;
	h.shift = a->dmc_shift;
	h.bits = a->dmc_bits;
	h.silent = a->dmc_silent != 0;
	h.volume = a->dmc_level;
	h.full = a->dmc_full;
	h.buffer = a->dmc_buffer;
	h.period[SAMPLES] = dmc_period();
	h.span[SAMPLES] = h.period[SAMPLES] * WINDOWS;
	if (!h.silent || h.full)
		samples_go();
	h.pulse_sum = (uint32_t)a->sum[SUM_PULSES];
	h.flags = SPLIT_PULSES;
	h.sum = (uint32_t)a->sum[SUM_OTHERS];
	others_get((levels[h.triangle]) * LEVEL_TRIANGLE + h.volume * LEVEL_SAMPLES, 0);
	tell();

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
	chip.sum = a->sum[SUM_CARTRIDGE];
	chip.phase = (uint32_t)a->phase;
	chip.windows = chip.at = 0;
	chip.heard = false;
	plan();
}

void apu_rebase(int32_t clocks)
{
	apu_to(clocks);
	finish(clocks);
	rebase(clocks);
	if (e.clear != NEVER)
		e.clear -= clocks;
	if (e.flag != NEVER)
		e.flag -= clocks;
	e.bit -= clocks;
	e.take -= clocks;
	chip.now -= clocks;
	h.era += (uint32_t)clocks;
	if (h.era > ERA) {					/* so that no time grows without an end */
		all_now();
		for (unsigned i = 0; i < 5; i++)
			h.due[i] -= h.era;
		h.era = 0;
	}
	plan();
}
