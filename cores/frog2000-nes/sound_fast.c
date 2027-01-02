/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the fast version of apu.c.  apu.c is the yardstick: the samples, what a program reads, the interrupts
 * and nes.apu are the same to the byte.  It is in here as a whole, because both take tables and small functions from
 * it.  With SOUND_ASM the part in which the time goes is in sound_mips.S; without it the same is done in C below, so
 * that it can be tested on any computer.  sound_mips.h has the places in struct ears for both.
 * No source of an emulator was read for it.  It follows from what apu.c says about the hardware.
 *
 * TWO HALVES.  While the picture runs only that is done which a program can notice at once; what is heard waits.
 *   EARLY (struct early): a write goes into a list, with its clock.  The interrupt of the frame counter is known long
 *     before, and so is the clock in which the sample channel takes its next byte.  What the processor asks for all
 *     the time lies ready in apu_soon (nes.h): apu_to() is one comparison until something happens, apu_irq_at() and
 *     apu_dma_at() are a load.  Nothing else of nes.apu is right in the meantime.  A byte of a sample comes up to 70
 *     times in a picture, and mostly finds the cache full of other code: in the usual case it only goes through
 *     apu_happens() and apu_dmc_byte(), which are short for that reason.  4015 wants to know the lengths: if nothing
 *     has been written since the picture began and the frame counter has not counted, they are right in nes.apu; else
 *     a copy of nes.apu gets the list as far as it is, and is kept for the next read (ahead_to()).
 *   LATE (sound_late()): at the end of the picture, or if the list is full, the whole list is done at once.
 * So the sound uses the caches once in a picture and not a hundred times.
 *
 * LATE, FROM EVENT TO EVENT.  An event is a turn of the frame counter or a write.  Before each of them walk() makes
 * all windows up to it; then the channels are told what has changed (X_set(): a "key" says if anything has).
 *   walk() goes from one change of a level to the next one.  at[] has for each channel when that is, in parts of a
 *   clock (WINDOWS of them are a clock; so a window has a whole number of them, clock_rate()).  A change adds its step
 *   to the sum of the window, times the clocks that are left of it.  A pulse only has its two edges, not its eight
 *   steps.  Windows in which nothing happens are all the same: they are counted and written in one go.
 *   A channel that is not heard is not in the walk.  due[] says when its timer begins anew; its steps are made up for
 *   by a division when somebody wants to know (timer_now()).
 *   Noise of the periods 4, 8 and 16 and a triangle of less than 28 clocks would have steps in every window.  They
 *   "run": their sum in a whole window comes from tables (noise_runs_for(), triangle_runs_for()).
 *   The two pulses share one sum, and so do triangle, noise and samples with their weights, for they share a curve of
 *   the converter: two sums and two curves a window.  If no pulse had an edge in it, one.
 *
 * FROM WINDOWS TO SAMPLES.  Windows are collected in a small buffer, v[], until FULL of them are there; then
 * sound_filter() makes half as many samples of them.  It goes the other way round than apu.c: each window adds its
 * share to ten sums, later[], so nothing has to be kept but these.  If a level stands still for LONG windows, all taps
 * see the same, and only the two slow filters move (sound_still()); if they are at rest, too, the samples are 0.
 *
 * CHIPS IN THE CARTRIDGE are asked by cart_sound() in the clock in which something of theirs is touched (chip_to()),
 * one sum for each window; the filter's input gets that before it is used.  A chip that will give 0 until the next
 * write says so (cart_sound_rests()) and costs nothing.
 *
 * STATES.  Behind a picture nes.apu does not have everything.  apu_saving() writes the rest into it and changes
 * nothing; apu_loaded() makes all of this from nes.apu.  Both may take their time.
 *
 * TIMES.  In the walk they have 32 bits and count from the beginning of the window under way, which is set back at the
 * end of each picture; of a longer one sound_late() does MOST_AT_ONCE clocks in one go.  nes_sound and chip.level have
 * room for about 78,000 clocks: a picture is never so long, it has 33,248 and what the last instruction takes.  due[]
 * counts from the last time that all was brought up to now; every ERA clocks that is done once more.
 *
 * Tests: test/sound_fast.c and .sh, test/sound_fast_mutants.txt.
 */
#ifndef FAST_SOUND
#define FAST_SOUND
#endif
#pragma GCC optimize ("Os")		/* what is in here is seldom or short: fewer lines of the cache win */
#include <stddef.h>
#include "apu.c"
#if defined(SOUND_ASM) && !defined(PLACES)
#include "sound_mips.h"
#endif

int16_t nes_sound[SOUND_MOST + 1400][2];

#define OFTEN inline __attribute__((always_inline))
#define SELDOM __attribute__((noinline, cold))

static inline int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }

/* The program's half, as it is at the clock of the last call.  The lengths, the frame counter and what it drives are
 * not in here: nes.apu has them as they were when the list was empty */
enum { BYTE = 24, LIST = 128 };			/* BYTE is no register: a byte for the sample channel came */
struct early {
	uint32_t *end, *full;			/* the next place in the list, and its last one */
	int32_t clear;				/* when the flag of the frame counter goes off: 4015 was read; or NEVER */
	int32_t take;				/* when the output unit takes the next byte; if it is over: nobody knows */
	int32_t bit;				/* a step of the output unit, */
	uint16_t period;			/* from there to the next one, */
	uint8_t bits;				/* and dmc_bits before it */
	bool chip;				/* cart.sound */
	bool frame_right, ahead_right;		/* frame_to(), ahead_to() */
	uint8_t reg[20];			/* 4010, 4012 and 4013 as they were written */
	const uint32_t *ahead_from;
	uint32_t list[LIST + 1];		/* clock << 13 | register << 8 | byte; ~0 behind the last */
};
/* Time is in parts of a clock here: WINDOWS of them are a clock, clock_rate() of them a window */
enum { FULL = 64, LONG = 32, ROOM = FULL + 2 + 20 };	/* windows: for the filter; for sound_still(); in v[] */
enum { SPLIT_PULSES = 1, NOISE_RUNS = 2, TRIANGLE_RUNS = 4, RUNS = NOISE_RUNS | TRIANGLE_RUNS };
enum { NOISE_RUNS_TO = 16, TRIANGLE_RUNS_TO = 27 };	/* periods */
#define FAR 0xffffffffu
enum { MOST_AT_ONCE = 38000 };			/* clocks from one shift() to the next: with the longest wave, 32,768,
						 * and one window it has to be less than 2^32 / WINDOWS */
enum { ERA = 1 << 20 };				/* clocks: so seldom everything is brought up to now */

static struct ears {
	/* the walk */
	uint32_t at[5];				/* when something happens to this channel, FAR: nothing */
	uint32_t end;				/* where the walk ends; else: now */
	uint32_t last;				/* of the window under way */
	uint32_t level, sum;			/* triangle, noise, samples with their weights: now; in the whole window if
						 * nothing else happens in it */
	uint32_t pulses, pulse_sum;		/* of both pulses; the sum only counts with SPLIT_PULSES */
	uint32_t flags;
	uint32_t clocks;			/* of this window */
	uint32_t rest;				/* those of them behind end */
	uint32_t share;				/* 2^32 / clocks */
	uint32_t gone;				/* those of them that are done for channels that run */
	int16_t *out, *limit;			/* where the next window goes, where the buffer is full */
	uint32_t rate, most;			/* of a window: parts of a clock, clocks */
	int32_t lesser;				/* what window_begins() compares with */
	uint32_t over[2];			/* 2^32 / most, 2^32 / (most - 1) */
	uint32_t windows;			/* 2^52 / rate */
	uint32_t jump[2], wait[2], both[2];	/* pulses: the next edge, the time from then to the next, a wave */
	uint32_t span[5];			/* a step; not for pulses */
	uint32_t triangle, slope;		/* where it is; what a step changes */
	uint32_t noise, noise_weight, tap;
	uint32_t stepped;			/* when the sample channel did its last step */
	uint8_t shift, bits, silent, full, buffer, volume, spare[2];	/* the sample channel */
	uint32_t less;				/* so much a window is shorter than most clocks */
	int32_t done[2];			/* triangle and noise if they run: clocks of this step that are over */
	uint32_t triangle_by, noise_log;	/* 65536 / period; the period is 2 to this */
	/* the filter */
	int32_t filter[2], later[9];
	int16_t *from, (*to)[2];		/* windows that it has not seen, the next sample */
	/* from event to event */
	apu_t *apu;				/* of nes: so assembly needs no gp */
	const uint32_t *list;			/* the next write */
	const void *turn, *turns;		/* the next turn of the frame counter, and all of this region */
	const uint8_t *lengths;
	const uint16_t *noise_clocks;		/* of this region */
	uint32_t era;				/* clocks before the picture */
	uint32_t due[5];			/* when the timer begins anew for the first time behind now, with era; but
						 * not while at[] says it, or the channel runs */
	uint32_t period[5];			/* in clocks */
	uint32_t key[4];			/* what the walk was told about the channels */
	void (*mixed)(void), (*over_c)(uint32_t), (*rare)(uint32_t), (*tell)(void);	/* what C does for assembly */
	unsigned *sounds;			/* nes_sounds, nes_sound */
	struct apu_soon *soon;			/* apu_soon */
	int16_t (*first)[2];
	uint32_t even;				/* window_at of from, times 2; only the last 6 bits count */
	int16_t *start;				/* of the buffer */
	const int16_t *before;			/* the end of those that were in it before, or NULL: then all were */
	int16_t *dry;				/* windows that do not have the chip yet */
	int16_t old;				/* like this one */
	uint8_t heard;				/* a chip in the cartridge gave something but 0 */
	uint8_t spare3;
	int16_t pulse_curve[32], other_curve[64];
	uint8_t ones[128];			/* bits that are 1 */
	struct early e;
	/* not for assembly */
	int16_t v[ROOM];			/* the buffer */
} h;

#ifdef SOUND_ASM			/* sound_mips.h is right?  With PLACES: the numbers for sound_mips.py, which writes it */
#ifdef PLACES
#define SAME(name, what) const int name = (int)(what)
#else
#define SAME(name, what) _Static_assert((name) == (int)(what), "sound_mips.h is wrong: see sound_mips.py")
#endif
#define PLACE(what, name) SAME(name, offsetof(struct ears, what))
PLACE(at, E_AT); PLACE(end, E_END); PLACE(last, E_LAST); PLACE(level, E_LEVEL); PLACE(sum, E_SUM);
PLACE(pulses, E_PULSES); PLACE(pulse_sum, E_PULSE_SUM); PLACE(flags, E_FLAGS); PLACE(clocks, E_CLOCKS);
PLACE(rest, E_REST); PLACE(share, E_SHARE); PLACE(gone, E_GONE); PLACE(out, E_OUT); PLACE(limit, E_LIMIT);
PLACE(rate, E_RATE); PLACE(most, E_MOST); PLACE(lesser, E_LESSER); PLACE(over, E_OVER); PLACE(windows, E_WINDOWS);
PLACE(jump, E_JUMP); PLACE(wait, E_WAIT); PLACE(both, E_BOTH); PLACE(span, E_SPAN); PLACE(triangle, E_TRIANGLE);
PLACE(slope, E_SLOPE); PLACE(noise, E_NOISE); PLACE(noise_weight, E_NOISE_WEIGHT); PLACE(tap, E_TAP);
PLACE(stepped, E_STEPPED); PLACE(shift, E_SHIFT); PLACE(bits, E_BITS); PLACE(silent, E_SILENT); PLACE(full, E_FULL);
PLACE(buffer, E_BUFFER); PLACE(volume, E_VOLUME); PLACE(less, E_LESS); PLACE(done, E_DONE); PLACE(filter, E_FILTER);
PLACE(later, E_LATER); PLACE(from, E_FROM); PLACE(to, E_TO); PLACE(apu, E_APU); PLACE(list, E_LIST);
PLACE(turn, E_TURN); PLACE(turns, E_TURNS); PLACE(lengths, E_LENGTHS); PLACE(era, E_ERA); PLACE(due, E_DUE);
PLACE(period, E_PERIOD); PLACE(key, E_KEY); PLACE(mixed, E_MIXED); PLACE(over_c, E_OVER_C); PLACE(rare, E_RARE);
PLACE(tell, E_TELL); PLACE(sounds, E_SOUNDS); PLACE(first, E_FIRST); PLACE(even, E_EVEN); PLACE(start, E_START);
PLACE(before, E_BEFORE); PLACE(old, E_OLD); PLACE(heard, E_HEARD); PLACE(dry, E_DRY); PLACE(noise_log, E_NOISE_LOG);
PLACE(noise_clocks, E_NOISE_CLOCKS); PLACE(soon, E_SOON); PLACE(e.clear, E_CLEAR);
PLACE(e.take, E_TAKE); PLACE(e.bit, E_BIT); PLACE(e.list, E_THE_LIST); PLACE(e.end, E_LIST_END);
PLACE(e.frame_right, E_RIGHT); PLACE(pulse_curve, E_PULSE_CURVE); PLACE(other_curve, E_OTHER_CURVE);
PLACE(ones, E_ONES);
#undef PLACE
#define PLACE(what, name) SAME(name, offsetof(apu_t, what))
PLACE(now, A_NOW); PLACE(period, A_PERIOD); PLACE(step, A_STEP); PLACE(length, A_LENGTH); PLACE(volume, A_VOLUME);
PLACE(divider, A_DIVIDER); PLACE(start, A_START); PLACE(sweep, A_SWEEP); PLACE(sweep_new, A_SWEEP_NEW);
PLACE(seq_from, A_SEQ_FROM); PLACE(seq_step, A_SEQ_STEP); PLACE(seq_mode, A_SEQ_MODE); PLACE(seq_reset, A_SEQ_RESET);
PLACE(seq_again, A_SEQ_AGAIN); PLACE(dmc_when, A_DMC_WHEN); PLACE(dmc_until, A_DMC_UNTIL);
#undef PLACE
SAME(A_ODD, (int)offsetof(nes_t, cpu.odd) - (int)offsetof(nes_t, apu));
SAME(E_LONG, LONG); SAME(E_FULL_WINDOWS, FULL); SAME(E_SOUND_MOST, SOUND_MOST); SAME(E_CLOCK, WINDOWS);
SAME(E_LEVEL_SAMPLES, LEVEL_SAMPLES); SAME(E_LEVEL_NOISE, LEVEL_NOISE); SAME(E_LEVEL_TRIANGLE, LEVEL_TRIANGLE);
SAME(E_NOISE_RUNS_TO, NOISE_RUNS_TO); SAME(E_TRIANGLE_RUNS_TO, TRIANGLE_RUNS_TO); SAME(E_LOUD, LOUD);
SAME(E_FADE, FADE); SAME(E_BASS, BASS); SAME(E_SPLIT_PULSES, SPLIT_PULSES); SAME(E_NOISE_RUNS, NOISE_RUNS);
SAME(E_TRIANGLE_RUNS, TRIANGLE_RUNS); SAME(E_BYTE, BYTE); SAME(E_QUARTER, QUARTER); SAME(E_HALF, HALF);
SAME(E_END_OF_TURN, END); SAME(E_NEVER, NEVER);
_Static_assert(offsetof(struct ears, e.ahead_right) == offsetof(struct ears, e.frame_right) + 1 &&
	       offsetof(struct ears, e.frame_right) % 2 == 0, "assembly has one sh for both");
#undef SAME
#endif
static uint16_t sums[64];			/* of the first levels of a triangle */
static uint8_t levels[64];

/* ================================================================ what a program can notice: at once */

static SELDOM void no_more_room(int32_t clock);

struct apu_soon apu_soon;

static SELDOM void plan(void)			/* all of apu_soon but for irq */
{
	const apu_t *a = &nes.apu;
	int32_t next = least(h.e.clear, apu_soon.irq);

	apu_soon.dma = NEVER;
	if (a->dmc_full) {
		next = least(next, h.e.take);
		if (a->dmc_left)
			apu_soon.dma = later(h.e.take + 1, a->dmc_until);
		else if (h.e.take + 2 == a->dmc_until && nes.region != PAL)
			apu_soon.dma = h.e.take + 1;
	}
	apu_soon.next = next;
}

/* ---------------------------------------------------------------- the frame counter, for its interrupt */

static apu_t frame;				/* only what irq_at() wants to know */

static void frame_turns(int32_t clock)		/* without what the counter drives a whole turn of it is an addition */
{
	apu_t *a = &frame;
	int32_t length;

	while (a->seq_reset <= clock)
		turn(a, a->seq_reset - 1);
	length = turns[nes.region == PAL][a->seq_mode != 0][4].at + 1;
	while (clock - a->seq_from >= length)
		a->seq_from += length;
	a->now = clock;
}

/* irq_at() for this clock.  If nobody has asked since the list was empty, or if 4017 was written: from there on */
static SELDOM int32_t flag_from(int32_t clock)
{
	apu_t *a = &frame;

	if (!h.e.frame_right) {
		h.e.frame_right = true;
		a->reg[0x17] = R[0x17];
		a->now = nes.apu.now;
		a->seq_from = nes.apu.seq_from;
		a->seq_mode = nes.apu.seq_mode;
		a->seq_reset = nes.apu.seq_reset;
		a->seq_again = nes.apu.seq_again;
		for (const uint32_t *what = h.e.list; what < h.e.end; what++)
			if ((*what >> 8 & 31) == 0x17) {
				frame_turns((int32_t)(*what >> 13) + 1);
				a->reg[0x17] = (uint8_t)*what;
				counter_written(a, (int32_t)(*what >> 13));
			}
	}
	frame_turns(clock);
	return irq_at(a);
}

/* ---------------------------------------------------------------- the lengths, if 4015 is read */

static apu_t ahead;

static int32_t turn_at(const apu_t *a)		/* the next clock in which turn() has something to do */
{
	int32_t at = a->seq_from + turns[nes.region == PAL][a->seq_mode != 0][a->seq_step].at;

	return least(later(at, a->now), a->seq_reset - 1);
}

static SELDOM void ahead_to(int32_t clock)
{
	apu_t *a = &ahead;
	const uint32_t *what = h.e.ahead_from;
	uint8_t before[4];

	if (!h.e.ahead_right) {
		h.e.ahead_right = true;
		what = h.e.list;
		memcpy(a, &nes.apu, offsetof(apu_t, dmc_at));
	}
	*h.e.end = ~0u;
	for (;;) {
		int32_t n = least(turn_at(a), (int32_t)(*what >> 13));

		if (n >= clock)
			break;
		memcpy(before, a->length, 4);
		if (turn(a, n) & HALF)
			lengths_count(a);
		a->now = n + 1;
		for (; *what >> 13 == (uint32_t)n; what++) {
			unsigned reg = *what >> 8 & 31;
			uint8_t v = (uint8_t)*what;

			if (reg == BYTE)
				continue;
			a->reg[reg] = v;
			if (reg == 0x17)
				counter_written(a, n);
			else if (reg == 0x15)
				lengths_off(a, v);
			else if ((reg & 3) == 3 && reg < 0x10)
				length_loaded(a, reg >> 2, v, before[reg >> 2]);
		}
	}
	a->now = clock;
	h.e.ahead_from = what;
}

/* ---------------------------------------------------------------- the sample channel: when it takes a byte */

static SELDOM void bits_to(int32_t clock)		/* bit: the first step not before this clock */
{
	if (h.e.bit < clock) {
		int32_t n = (clock - h.e.bit + h.e.period - 1) / h.e.period;

		h.e.bit += n * h.e.period;
		h.e.bits = (uint8_t)(((h.e.bits - 1 - n) & 7) + 1);
	}
	h.e.take = h.e.bit + (h.e.bits - 1) * h.e.period;
}

/* ---------------------------------------------------------------- what the processor asks, reads and writes */

static SELDOM void seen_to(int32_t clock)
{
	apu_t *a = &nes.apu;

	for (;;) {
		if (h.e.clear < clock && h.e.clear <= apu_soon.irq) {
			a->seq_clear = a->seq_irq = 0;
			h.e.clear = NEVER;
		} else if (apu_soon.irq < clock) {
			a->seq_irq = 1;
			apu_soon.irq = flag_from(apu_soon.irq + 1);
		} else {
			break;
		}
	}
	if (a->dmc_full && h.e.take < clock) {
		a->dmc_full = 0;
		if (apu_soon.dma != NEVER)
			want(a->dmc_left ? 2 : 3, apu_soon.dma);
		h.e.take += 8 * h.e.period;
	}
	plan();
}

/* Samples bring this often, and each time the code has to come into the cache: so the usual case has a short way */
void apu_happens(int32_t clock)
{
	apu_t *a = &nes.apu;
	int32_t next = least(h.e.clear, apu_soon.irq);

	if (clock > next || !a->dmc_left) {
		seen_to(clock);
		return;
	}
	a->dmc_full = 0;					/* the output unit takes the byte, and the next one is wanted */
	a->dmc_want = 2;
	a->dmc_when = apu_soon.dma;
	apu_soon.dma = NEVER;
	apu_soon.next = next;
	h.e.take += 8 * h.e.period;
}

/* the answer: this was the last place in the list */
static OFTEN bool note(unsigned reg, uint8_t v, int32_t clock)
{
	uint32_t *to = h.e.end;

	*to = (uint32_t)clock << 13 | reg << 8 | v;
	h.e.end = to + 1;
	return to == h.e.full;
}

static SELDOM void noticed(unsigned reg, uint8_t v, int32_t clock)	/* 4010 and up */
{
	bool last;

	if (reg != 0x11)
		apu_to(clock + 1);		/* before it is in the list: flag_from() takes all that is there */
	if (note(reg, v, clock))
		no_more_room(clock + 1);
	if (reg == 0x11)
		return;
	if (reg < 0x14)
		h.e.reg[reg] = v;
	switch (reg) {
	case 0x10:
		if (!(v & 0x80))
			nes.apu.dmc_irq = 0;
		bits_to(clock);
		last = h.e.bit == clock;		/* a timer that begins anew in this clock has the new period */
		bits_to(clock + 1);
		h.e.period = dmc_clocks[nes.region == PAL][v & 15];
		if (last)
			h.e.bit = clock + h.e.period;
		bits_to(clock + 1);
		break;
	case 0x15:
		samples_switched(v & 0x10, clock, h.e.reg);
		break;
	case 0x17:
		h.e.frame_right = false;
		apu_soon.irq = NEVER;
		if (v & 0x40)
			nes.apu.seq_irq = 0;
		else
			apu_soon.irq = flag_from(clock + 1);
		break;
	}
	plan();
}

void apu_write(unsigned reg, uint8_t v, int32_t clock)
{
	if (reg > 0x0f)
		noticed(reg, v, clock);
	else if (note(reg, v, clock))
		no_more_room(clock + 1);
}

static SELDOM void last_byte(uint8_t v, int32_t clock)	/* or anything else that is not as usual */
{
	apu_to(clock + 1);
	if (note(BYTE, v, clock))
		no_more_room(clock + 1);
	byte_came(v, clock, h.e.reg);
	bits_to(clock + 1);
	plan();
}
void apu_dmc_byte(uint8_t v, int32_t clock)	/* here, too */
{
	apu_t *a = &nes.apu;
	unsigned left = a->dmc_left - 1u;
	int32_t take = h.e.take;

	if (clock >= apu_soon.next || clock >= take || (int)left <= 0 || h.e.end == h.e.full) {
		last_byte(v, clock);
		return;
	}
	*h.e.end++ = (uint32_t)clock << 13 | BYTE << 8 | v;
	a->dmc_want = 0;
	a->dmc_when = NEVER;
	a->dmc_buffer = v;
	a->dmc_full = 1;
	a->dmc_at = (uint16_t)((a->dmc_at + 1) | 0x8000);
	a->dmc_left = (uint16_t)left;
	apu_soon.dma = later(take + 1, a->dmc_until);
	apu_soon.next = least(apu_soon.next, take);
}
bool apu_dmc_soon(const uint8_t *from, int32_t clock)		/* both in one, from where the byte is not yet taken, too */
{
	apu_t *a = &nes.apu;
	int32_t next = least(h.e.clear, apu_soon.irq), take = h.e.take + (a->dmc_full ? 8 * h.e.period : 0);
	unsigned left = a->dmc_left - 1u;

	if (clock >= next || clock >= take || (int)left <= 0 || h.e.end == h.e.full || (!a->dmc_full && a->dmc_want != 2))
		return false;
	*h.e.end++ = (uint32_t)clock << 13 | BYTE << 8 | (a->dmc_buffer = *from);
	a->dmc_want = 0;
	a->dmc_when = NEVER;
	a->dmc_full = 1;
	a->dmc_at = (uint16_t)((a->dmc_at + 1) | 0x8000);
	a->dmc_left = (uint16_t)left;
	h.e.take = take;
	apu_soon.dma = later(take + 1, a->dmc_until);
	apu_soon.next = least(next, take);
	return true;
}

uint8_t apu_read(int32_t clock)
{
	const apu_t *a = &nes.apu;
	uint8_t v;

	apu_to(clock);
	if (h.e.end != h.e.list || clock > turn_at(a)) {	/* else nothing has happened since the picture began */
		ahead_to(clock);
		a = &ahead;
	}
	v = status(a, clock);
	nes.apu.seq_clear = 1;
	h.e.clear = get_clock(clock + 1) ? clock : clock + 1;
	plan();
	return v;
}

/* ================================================================ what is heard: at the end of the picture */

/* x / WINDOWS, if nothing is left over; below 0, too */
static OFTEN uint32_t clocks_of(uint32_t x) { return (uint32_t)((int32_t)x >> 9) * 0x26e978d5u; }
static uint32_t clock_now(void) { return h.era + (uint32_t)nes.apu.now; }
/* ---------------------------------------------------------------- a chip in the cartridge */

static struct {
	int32_t now, sum;
	uint32_t phase;
	unsigned windows, at;
	int32_t level[2 * SOUND_MOST + 64];	/* of each window since the list was empty; 0 behind the last */
} chip;

void chip_to(int32_t clock)
{
	if (!chip.sum && clock - chip.now > 100 && clock - chip.now < 60000 && cart_sound_rests()) {
		cart_sound((unsigned)(clock - chip.now));
		chip.phase += (uint32_t)(clock - chip.now) * WINDOWS;
		chip.windows += chip.phase / h.rate;
		chip.phase %= h.rate;
		chip.now = clock;
	}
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
			h.heard |= v != 0;
			chip.sum = 0;
			chip.phase -= h.rate;
		}
	}
}
static SELDOM void chip_mixed(void)		/* before the filter, if the chip gave anything */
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
	if (h.heard)
		chip_mixed();
	sound_filter(&h, h.out - ((h.out - h.from) & 1));
}

static void sound_flush(void)			/* the buffer is full */
{
	pairs();
	h.before = h.from;
	h.start[0] = *h.from;
	h.out = h.dry = h.start + (h.out - h.from);
	h.from = h.start;
}

/* the next k windows are all v, LONG of them or more, and there is no chip */
static void sound_still(int32_t v, uint32_t k)
{
	int32_t f0, f1, s, c = 2 * v;
	int16_t (*to)[2], (*end)[2];
	uint32_t n;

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
	int32_t at = h.done[0] + n, k = at < 0 ? 0 : (int32_t)((uint32_t)at * h.triangle_by >> 16);
	int32_t s = (int32_t)h.triangle, sum;

	at -= k * (int32_t)h.period[TRIANGLE];
	sum = (sums[s + k] - sums[s]) * (int32_t)h.period[TRIANGLE] - h.done[0] * levels[s] + at * levels[s + k];
	h.done[0] = at;
	h.triangle = (s + k) & 31;
	return (uint32_t)sum;
}
static uint32_t noise_runs_for(int32_t n)
{
	int32_t at = h.done[1] + n, k = at < 0 ? 0 : at >> h.noise_log, sum;
	uint32_t s = h.noise;

	sum = (k - h.ones[s & ((1u << k) - 1)]) * (int32_t)h.period[NOISE];
	at -= k * (int32_t)h.period[NOISE];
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
	uint32_t next = (x - h.last - 1) % WINDOWS, n;	/* so far behind this window its next clock begins */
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
		if (k >= LONG && !h.heard)
			sound_still(v, k);
		else for (; k; k--) {
			if (h.out >= h.limit)
				sound_flush();
			*h.out++ = (int16_t)v;
		}
	}
	if (h.out >= h.limit)
		sound_flush();
}

/* a window that x lies in: its clocks.  The next one begins with the first clock behind last; the later that is, the
 * fewer are in this one */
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
		h.due[TRIANGLE] = clock_now() + h.period[TRIANGLE] - (uint32_t)h.done[0];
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
		h.due[NOISE] = clock_now() + h.period[NOISE] - (uint32_t)h.done[1];
		return;
	}
	k = timer_now(NOISE);
	if (h.tap == 6) {
		k %= 93;
	} else if (k >= 120) {
		k %= 32767;
		/* x after 15 steps is x ^ x after one.  Done with itself three times: after 120 it is x ^ x after 8.  Eight
		 * times: after 3840 it is x ^ x after 256, and that is x after one ^ x after four */
		for (; k >= 3840; k -= 3840)
			s ^= ring(s, 1, 1) ^ ring(s, 4, 1);
		for (; k >= 120; k -= 120)
			s ^= ring(s, 8, 1);
	}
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
			h.done[0] = (int32_t)(period - to);
			h.triangle_by = 65536 / period + 1;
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
	uint32_t v = a->length[NOISE] ? volume(NOISE) : 0, period = h.noise_clocks[R[0x0e] & 15], was;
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

		if (period <= NOISE_RUNS_TO && !(period & (period - 1))) {
			h.flags |= NOISE_RUNS;
			h.done[1] = (int32_t)(period - to);
			h.noise_log = (uint32_t)__builtin_ctz(period);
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
	if (h.stepped == h.end)				/* a timer that begins anew just now has the new one: 9.4 */
		h.due[SAMPLES] = clock_now() + h.period[SAMPLES];
	if (!rests)
		h.at[SAMPLES] = h.end + (h.due[SAMPLES] - clock_now()) * WINDOWS;
}
static void samples_level(uint8_t v)		/* 4011 */
{
	others_get(v * LEVEL_SAMPLES, h.volume * LEVEL_SAMPLES);
	h.volume = v;
}

static void tell_others(void)			/* assembly does the pulses itself */
{
	triangle_set();
	noise_set();
}
static void tell(void)
{
	pulse_set(PULSE1);
	pulse_set(PULSE2);
	tell_others();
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
static void rare(uint32_t what)			/* assembly does the others, and has done the clock of this one, too */
{
	late_write(what, nes.apu.length, nes.apu.now - 1);
}
uint32_t sound_late(struct ears *, int32_t clock, int32_t off);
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

static int32_t nearer(int32_t t, int32_t off) { return (uint32_t)t >> 28 ? t : t - off; }	/* not NEVER, and not -1 */

/* All that is in the list, and the sound up to this clock; then all times count from the clock off on.  Gives era */
static uint32_t sound_late(struct ears *unused, int32_t clock, int32_t off)
{
	apu_t *a = &nes.apu;
	int16_t (*begin)[2] = nes_sound + nes_sounds;
	uint8_t before[4];

	(void)unused;
	h.to = begin;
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
	pairs();
	h.even += (uint32_t)((char *)h.to - (char *)begin);
	nes_sounds = (unsigned)(h.to - nes_sound);
	if (nes_sounds > SOUND_MOST)			/* nobody took them: what does not fit any more is lost */
		nes_sounds = SOUND_MOST;
	rebase(off);
	apu_soon.next = nearer(apu_soon.next, off);
	h.e.clear = nearer(h.e.clear, off);
	apu_soon.irq = nearer(apu_soon.irq, off);
	apu_soon.dma = nearer(apu_soon.dma, off);
	h.e.bit -= off;
	h.e.take -= off;
	h.list = h.e.end = h.e.list;
	h.e.frame_right = h.e.ahead_right = false;
	return h.era += (uint32_t)off;
}
#endif

static SELDOM uint32_t finish_otherwise(int32_t clock, int32_t off)
{
	const uint32_t *list = h.list;
	uint32_t era;

	if (h.e.chip) {
		chip_to(clock);
		chip.now -= off;
		h.dry = h.out;
	}
	while (clock - nes.apu.now > MOST_AT_ONCE) {
		sound_late(&h, nes.apu.now + MOST_AT_ONCE, 0);
		while ((int32_t)(*list >> 13) < nes.apu.now)
			list++;
		h.list = list;
	}
	era = sound_late(&h, clock, off);
	if (h.heard)
		memset(chip.level, 0, chip.windows * sizeof(*chip.level));
	chip.windows = chip.at = 0;
	h.heard = false;
	return era;
}

static OFTEN uint32_t finish(int32_t clock, int32_t off)
{
	*h.e.end = ~0u;
	if (h.e.chip || clock > MOST_AT_ONCE)
		return finish_otherwise(clock, off);
	return sound_late(&h, clock, off);
}

static SELDOM void no_more_room(int32_t clock)	/* in the list */
{
	apu_to(clock);
	finish(clock, 0);
}

static SELDOM void era_ends(void);

void apu_rebase(int32_t clocks)
{
	apu_to(clocks);
	if (finish(clocks, clocks) > ERA)
		era_ends();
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

static SELDOM void era_ends(void)		/* so that no time grows without an end */
{
	all_now();
	for (unsigned i = 0; i < 5; i++)
		h.due[i] -= h.era;
	h.era = 0;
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
	if (!(h.flags & SPLIT_PULSES))
		h.pulse_sum = h.pulses * h.clocks;
	a->sum[SUM_PULSES] = (int32_t)(h.pulse_sum - h.pulses * h.rest);
	a->sum[SUM_OTHERS] = (int32_t)(h.sum - h.level * h.rest);
	a->sum[SUM_CARTRIDGE] = chip.sum;
	memcpy(a->filter, h.filter, sizeof(a->filter));
	a->window_at = (h.even / 2 + (unsigned)(h.out - h.from)) & 31;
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
	h.noise_clocks = noise_clocks[nes.region == PAL];
#ifdef SOUND_ASM
	h.rare = rare;
	h.tell = tell_others;
#endif
	for (unsigned i = 0; i < 128; i++)
		h.ones[i] = (uint8_t)__builtin_popcount(i);
	memcpy(h.pulse_curve, pulse_curve, sizeof(pulse_curve));
	memcpy(h.other_curve, other_curve, sizeof(other_curve));
	h.mixed = chip_mixed;
	h.over_c = sound_over;
	h.sounds = &nes_sounds;
	h.soon = &apu_soon;
	h.first = nes_sound;
	h.rate = (uint32_t)clock_rate();
	h.most = h.rate / WINDOWS + 1;
	h.less = h.most * WINDOWS - h.rate;
	h.lesser = (int32_t)h.less - (WINDOWS - 1);
	h.over[0] = (uint32_t)(0x100000000ull / h.most + 1);
	h.over[1] = (uint32_t)(0x100000000ull / (h.most - 1) + 1);
	h.windows = (uint32_t)((1ull << 52) / h.rate + 1);
	h.last = h.rate - 1;
	/* the last windows, and the filter once more over those that it still needs */
	h.start = h.v;
	h.limit = h.start + FULL;
	h.out = h.dry = h.limit;
	for (unsigned i = 1; i <= 32; i++)
		h.out[-(int)i] = a->window[(a->window_at - i) & 31];
	h.from = h.out - odd - 18;
	h.to = nowhere;
	sound_filter(&h, h.out - odd);
	sound_flush();
	memcpy(h.filter, a->filter, sizeof(h.filter));
	h.end = x = (uint32_t)a->phase;
	h.rest = (h.last - x) / WINDOWS + 1;
	window_begins(x);
	h.gone = h.clocks - h.rest;
	h.stepped = FAR;
	h.even = 2 * (a->window_at - odd);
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
	h.silent = a->dmc_silent;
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

	memcpy(h.e.reg, a->reg, sizeof(h.e.reg));
	h.list = h.e.end = h.e.list;
	h.e.full = h.e.list + LIST - 1;
	h.e.period = dmc_clocks[nes.region == PAL][a->reg[0x10] & 15];
	h.e.bit = a->now + a->dmc_timer - 1;
	h.e.bits = a->dmc_bits;
	bits_to(a->now);
	h.e.clear = !a->seq_clear ? NEVER : get_clock(a->now + 1) ? a->now : a->now + 1;
	apu_soon.irq = irq_at(a);
	h.e.chip = cart.sound;
	chip.now = a->now;
	chip.sum = a->sum[SUM_CARTRIDGE];
	chip.phase = (uint32_t)a->phase;
	chip.windows = chip.at = 0;
	memset(chip.level, 0, sizeof(chip.level));
	plan();
}
