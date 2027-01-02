/* SPDX-License-Identifier: MIT
 *
 * apu.c: the sound part of the 2A03: two pulses, triangle, noise, the sample channel, and 32,000 samples a second made
 * of them.  The simple version: clock by clock.
 *
 * Two halves that know little of each other.  THE PROGRAM'S HALF has all that a program can notice: registers, length
 * counters, the frame counter with its interrupt, the requests of the sample channel, and what the frame counter drives
 * (envelopes, sweeps, the linear counter).  THE LISTENER'S HALF has the timers that step through the waves, the levels,
 * and the way from levels to samples.  It reads the first half and changes nothing in it.
 *
 * Written from: facts/apu.md; the numbers in brackets are its facts, "cpu" before one means facts/cpu.md.  What the
 * sheet leaves open was settled, where possible, with the texts and sources of test programs that people ran on
 * consoles: readme.txt of nes-test-roms/blargg_apu_2005.07.30, apu_test and apu_reset, and AccuracyCoin (MIT).
 * No source of an emulator was read for it.
 *
 * WHAT HAPPENS IN WHICH CLOCK.  The processor's access of clock n comes first, then clock n of everything in here:
 *   1. the levels as they are now are added up;
 *   2. the timers count, and may step their channel;
 *   3. the frame counter and the sample channel do what they have in this clock.
 * So a read of 4015 in clock n sees what was done up to clock n - 1.  A write in clock n does clock n first and sets
 * its value then: in the clock of a signal the signal goes by the old values (13.4), and a write is heard from n + 1
 * on.  It is the same with a byte for the sample channel.
 * In these words a signal that the sheet has at Z + 7457 (10.3) is made in clock Z + 7456.
 *
 * HOW SAMPLES ARE MADE
 *   1. Time is cut into windows, 64,000 a second, each 27 or 28 clocks long (PAL 25 or 26).  In a window the level of
 *      each channel is added up over its clocks.  That is an exact mean, and it takes most of what lies above half of
 *      the sample rate away.
 *   2. The two converters of the chip are not linear (14.2).  Here they get the means of the window, not the levels of
 *      each clock: a choice, because a mix for each clock would cost a fast version too much.  Two channels on one pin
 *      that are both loud within one window come out a little wrong; for a level that stands still it is exact.  The
 *      two curves are tables with straight lines in between, at most 0.0003 of the whole range off.
 *   3. Two windows make one sample: a filter of 19 taps, symmetrical, every second one 0, sum 1.  Calculated: flat to
 *      12 kHz within 0.04 dB, -6 dB at 16 kHz, at least -45.9 dB from 20 kHz on.
 *   4. The filters of the console: low pass 14 kHz, high pass 90 Hz (15.1).  The low pass is set so that the windows,
 *      the filter of step 3 and itself together give the curve of the console: within 0.12 dB from 20 Hz to 12 kHz,
 *      -0.2 at 13, -1.1 at 14, -5.3 at 16.  Both move by whole numbers until nothing is left, so a level that stands
 *      still gives samples of exactly 0 after about half a second.
 *      The high pass of 440 Hz that older texts have is not in the console: volume_tests/recordings/nes-001.ogg, the
 *      pulse of 999 Hz of half width, fits 90 Hz and 14 kHz within 5 %, with 440 Hz besides it is 40 % off.
 *   5. Loudness: LOUD, below.  It is that of the core before this one, measured with 13 games, 30 seconds each: the
 *      root of the mean square was 1.75 to 1.86 times what LOUD = 256 gives.  So the whole range of the console is
 *      48,326 of the 65,536 steps of 16 bits.  The high pass puts the mean at 0, and a jump counts from there: the
 *      sample channel from nothing to full, or the four others together, still fits.  Only all five at once can be cut
 *      off, and a cartridge with sound can; in those games nothing was.  Up to LOUD = 279 the console never could be.
 *
 * WHAT A FAST VERSION MAY BUILD ON
 *   - It can keep the program's half as it is, call it for whole spans of time, and replace the listener's half.
 *     Nothing in nes.apu depends on how apu_to() was cut into pieces.
 *   - Of a window only the sums count, not the order in it.  A level changes only in three ways: a step of the
 *     channel's timer, a signal of the frame counter, a write.  Between the last two every channel is a wave with a
 *     fixed step, and its sum is found by counting.
 *   - The signals of the frame counter are known long before (turns[]), and so is the next clock in which the sample
 *     channel does something (dmc_timer).
 *   - A level that stands still gives the same number for windows of both lengths.  While all levels stand still and
 *     the filters are at rest, samples are 0 and only phase, window_at and the timers go on.
 *   - Each division by the length of a window is exact as a multiplication with 2^32 / length, rounded up, of which the
 *     upper 32 bits are taken.
 *
 * WHAT NOBODY KNOWS, AND HOW IT IS DONE HERE
 *   - Pulses and noise count in "put" clocks, the sample channel in "get" clocks (Q2; for the latter the tests agree).
 *   - The extra signals of mode 1 after a write to 4017 come when the counter is set to 0, not at the write (Q7).
 *   - A new length is lost only if the counter really counts in the clock of the write; if it is halted, it is loaded.
 *   - A new period for a pulse, the triangle or the noise in the clock in which the timer starts anew comes too late
 *     for it.  For the sample channel it is in time: AccuracyCoin tests that.
 *   - The triangle with the period 0 has 55,930 Hz (7.8).  Nobody hears that, but what the windows leave of it would be
 *     a tone of 8 kHz.  Its level is 7 as long as it runs so, near its mean of 7.5.
 *   - Power on (Q1, Q15, Q17, Q20): clock 0 is a "get" clock and the one in which the frame counter begins.  That is as
 *     if 4017 had been written 10 or 11 clocks before the first instruction; consoles give 9 to 12.  The triangle
 *     stands at 15, and the filters are at rest with that, so that there is no knock.
 *   - Reset (16.1): as a write of 0 to 4015 and of the last value to 4017; the triangle goes back to its first step,
 *     bit 0 of the sample channel's level stays and its buffer is empty (Q16), all else goes on.
 */
#include <string.h>
#include "nes.h"

#ifndef FAST_SOUND		/* sound_fast.c has this file in it, and takes what the two versions share */
int16_t nes_sound[SOUND_MOST];
#endif
unsigned nes_sounds;

enum { PULSE1, PULSE2, TRIANGLE, NOISE, SAMPLES };			/* in length[], timer[] and so on */
enum { SUM_PULSES, SUM_OTHERS, SUM_CARTRIDGE = 5 };			/* in sum[]: what shares a curve is one sum */

/* the registers by their last two digits */
#define R nes.apu.reg
#define HALTED(i) (a->reg[4 * (i)] & ((i) == TRIANGLE ? 0x80 : 0x20))	/* 2.3: and the envelope loops */

static inline bool get_clock(int32_t n) { return !((n + nes.cpu.odd) & 1); }
static inline int32_t next_get(int32_t n) { return get_clock(n) ? n : n + 1; }
static inline int32_t later(int32_t a, int32_t b) { return a > b ? a : b; }

/* ================================================================ the program's half */

static const uint8_t lengths[32] = {					/* 6.1 */
	10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
	12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30 };

static const uint16_t dmc_clocks[2][16] = {				/* 9.3: NTSC and Dendy (17.3), PAL */
	{ 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 },
	{ 398, 354, 316, 298, 276, 236, 210, 198, 176, 148, 132, 118, 98, 78, 66, 50 } };
static unsigned dmc_period(void) { return dmc_clocks[nes.region == PAL][R[0x10] & 15]; }

/* ---------------------------------------------------------------- what the frame counter drives */

static void envelope(unsigned i)					/* 5.2, 5.3 */
{
	apu_t *a = &nes.apu;

	if (a->start[i]) {
		a->start[i] = 0;
		a->volume[i] = 15;
		a->divider[i] = R[4 * i] & 15;
	} else if (a->divider[i]) {
		a->divider[i]--;
	} else {
		a->divider[i] = R[4 * i] & 15;
		if (a->volume[i])
			a->volume[i]--;
		else if (HALTED(i))
			a->volume[i] = 15;
	}
}

static __attribute__((unused)) void quarter(void)		/* sound_mips.S has it, too; then this one is unused */
{
	apu_t *a = &nes.apu;

	envelope(PULSE1);
	envelope(PULSE2);
	envelope(NOISE);
	if (a->start[TRIANGLE])						/* 7.10: the linear counter */
		a->volume[TRIANGLE] = R[8] & 0x7f;
	else if (a->volume[TRIANGLE])
		a->volume[TRIANGLE]--;
	if (!(R[8] & 0x80))
		a->start[TRIANGLE] = 0;
}

/* where the sweep unit of a pulse would go, 4.1 and 4.2.  Above 7FF the channel is silent (4.5) */
static unsigned target(unsigned i)
{
	unsigned t = nes.apu.period[i], sweep = R[4 * i + 1], change = t >> (sweep & 7);

	if (!(sweep & 8))
		return t + change;
	change += i == PULSE1;
	return t > change ? t - change : 0;
}
static bool too_high_or_low(unsigned i) { return nes.apu.period[i] < 8 || target(i) > 0x7ff; }		/* 3.7 */

static void lengths_count(apu_t *a)
{
	for (unsigned i = 0; i < 4; i++)				/* 6.3 */
		if (a->length[i] && !HALTED(i))
			a->length[i]--;
}

static __attribute__((unused)) void half(void)			/* this one, too */
{
	apu_t *a = &nes.apu;

	lengths_count(a);
	for (unsigned i = PULSE1; i <= PULSE2; i++) {			/* 4.7 */
		unsigned sweep = R[4 * i + 1];

		if (!a->sweep[i] && (sweep & 0x80) && (sweep & 7) && !too_high_or_low(i))
			a->period[i] = (uint16_t)target(i);
		if (!a->sweep[i] || a->sweep_new[i]) {
			a->sweep[i] = sweep >> 4 & 7;
			a->sweep_new[i] = 0;
		} else {
			a->sweep[i]--;
		}
	}
}

/* ---------------------------------------------------------------- the frame counter */

/* 10.3.  at: in clocks from Z, the clock in which the counter is 0; one less than in the sheet but for the flag, see
 * the head.  The flag comes in three clocks there.  Here it is the line to the processor, active from the first of them
 * on; the third needs nothing, because a read takes the flag away only behind it (apu_read) */
enum { QUARTER = 1, HALF = 2, FLAG = 4, END = 8 };
static const struct { uint16_t at, what; } turns[2][2][5] = {
	{ { { 7456, QUARTER }, { 14912, QUARTER | HALF }, { 22370, QUARTER },
	    { 29828, QUARTER | HALF | FLAG }, { 29829, FLAG | END } },
	  { { 7456, QUARTER }, { 14912, QUARTER | HALF }, { 22370, QUARTER },
	    { 37280, QUARTER | HALF }, { 37281, END } } },
	{ { { 8312, QUARTER }, { 16626, QUARTER | HALF }, { 24938, QUARTER },	/* PAL */
	    { 33252, QUARTER | HALF | FLAG }, { 33253, FLAG | END } },
	  { { 8312, QUARTER }, { 16626, QUARTER | HALF }, { 24938, QUARTER },
	    { 41564, QUARTER | HALF }, { 41565, END } } } };
enum { AT_FLAG = 3 };

/* what the counter does in clock n.  The caller does what is in the answer: first QUARTER, then HALF, then FLAG */
static unsigned turn(apu_t *a, int32_t n)
{
	unsigned what;

	if (n + 1 == a->seq_reset) {					/* a write to 4017 begins to work: 10.9 */
		a->seq_from = a->seq_reset;
		a->seq_step = 0;
		a->seq_mode = a->reg[0x17] & 0x80;
		a->seq_reset = a->seq_again ? a->seq_reset + 2 : NEVER;
		a->seq_again = 0;
		return a->seq_mode ? QUARTER | HALF : 0;		/* 10.12 */
	}
	if (n - a->seq_from < turns[nes.region == PAL][a->seq_mode != 0][a->seq_step].at)
		return 0;
	what = turns[nes.region == PAL][a->seq_mode != 0][a->seq_step].what;
	a->seq_step++;
	if (what & END) {						/* the next turn begins with the next clock */
		a->seq_from = n + 1;
		a->seq_step = 0;
	}
	return what;
}

/* ---------------------------------------------------------------- the sample channel */

/* Bytes come through the DMA unit of machine.c (facts/cpu.md 12).  dmc_want and dmc_when tell it what to do.  The unit
 * learns with a delay that the program switched the channel on or off, or that the sample is over: in the first "get"
 * clock that is at least 3 clocks later, dmc_until.  This one rule gives all lengths that AccuracyCoin expects
 * ("Explicit DMA Abort", "Implicit DMA Abort", "Delta Modulation Channel" L to N, "DMA Landing on Write"):
 *   switched on with an empty buffer: it tries first at dmc_until;
 *   switched on while the last byte waits in the buffer: a request that comes before dmc_until waits for it;
 *   switched off: a request that comes in the clock before dmc_until is made and then given up (cpu 12.6) */

/* reg, here and below: the registers as the program has written them.  In the fast version those of nes.apu are behind */
static void sample_begins(const uint8_t *reg)				/* 9.6, 9.14 */
{
	nes.apu.dmc_at = (uint16_t)(0xc000 | reg[0x12] << 6);
	nes.apu.dmc_left = (uint16_t)(reg[0x13] << 4 | 1);
}

static void want(unsigned why, int32_t when)
{
	nes.apu.dmc_want = (uint8_t)why;
	nes.apu.dmc_when = when;
}

static void byte_came(uint8_t v, int32_t clock, const uint8_t *reg)	/* 9.16 */
{
	apu_t *a = &nes.apu;

	want(0, NEVER);
	a->dmc_buffer = v;
	a->dmc_full = 1;
	if (!a->dmc_left)						/* switched off while the byte was under way */
		return;
	a->dmc_at = (uint16_t)((a->dmc_at + 1) | 0x8000);
	if (--a->dmc_left)
		return;
	if (reg[0x10] & 0x40) {
		sample_begins(reg);
	} else {
		if (reg[0x10] & 0x80)
			a->dmc_irq = 1;
		a->dmc_until = next_get(clock + 3);
	}
}

/* a write to 4015 in this clock, as far as the sample channel goes: 11.1 */
static void samples_switched(bool on, int32_t clock, const uint8_t *reg)
{
	apu_t *a = &nes.apu;
	int32_t z = next_get(clock + 3);

	a->dmc_irq = 0;
	if (!on) {							/* 9.20 */
		a->dmc_left = 0;
		a->dmc_until = z;
		if (a->dmc_want && a->dmc_when >= z)
			want(0, NEVER);
	} else if (!a->dmc_left) {					/* 9.21 */
		sample_begins(reg);
		a->dmc_until = z;
		if (!a->dmc_full)
			want(1, z);
	}
}

/* ---------------------------------------------------------------- what the processor reads and writes */

/* 4015.  a: where the lengths and the frame counter are right for this clock */
static uint8_t status(const apu_t *a, int32_t clock)			/* 11.2 */
{
	unsigned v = nes.cpu.bus & 0x20;
	int32_t flag;

	for (unsigned i = 0; i < 4; i++)
		v |= a->length[i] ? 1u << i : 0;
	v |= nes.apu.dmc_left ? 0x10 : 0;
	/* In the first two clocks of the flag it can be read whatever bit 6 of 4017 says, but only if that is 0 it stays and
	 * goes to the processor (AccuracyCoin, "Frame Counter IRQ" I to M; 10.17) */
	flag = a->seq_from + turns[nes.region == PAL][0][AT_FLAG].at;
	v |= nes.apu.seq_irq || (!a->seq_mode && (clock == flag || clock == flag + 1)) ? 0x40 : 0;
	v |= nes.apu.dmc_irq ? 0x80 : 0;
	return (uint8_t)v;
}

/* 6.6.  13.4: if the counter has just counted, the new length is lost.  before: its length before this clock */
static void length_loaded(apu_t *a, unsigned i, uint8_t v, unsigned before)
{
	if ((a->reg[0x15] >> i & 1) && a->length[i] == before)
		a->length[i] = lengths[v >> 3];
}

static void lengths_off(apu_t *a, uint8_t v)				/* 11.1: 4015 */
{
	for (unsigned i = 0; i < 4; i++)
		if (!(v >> i & 1))
			a->length[i] = 0;
}

static void counter_written(apu_t *a, int32_t clock)			/* 10.9: 4017 */
{
	int32_t z = next_get(clock + 3);				/* 10.10 */

	if (a->seq_reset == NEVER)
		a->seq_reset = z;
	else if (a->seq_reset != z)
		a->seq_again = 1;
}

/* What a write does to a, but for the sample channel and the interrupts.  before: the length of its channel before this
 * clock */
static void written(apu_t *a, unsigned reg, uint8_t v, unsigned before, int32_t clock)		/* 12.1 */
{
	unsigned i = reg >> 2;

	a->reg[reg] = v;
	switch (reg) {
	case 0x01: case 0x05:						/* 4.9 */
		a->sweep_new[i] = 1;
		break;
	case 0x02: case 0x06:
		a->period[i] = (uint16_t)((a->period[i] & 0x700) | v);
		break;
	case 0x03: case 0x07:
		a->period[i] = (uint16_t)((v & 7) << 8 | (a->period[i] & 0xff));
		a->step[i] = 0;						/* 3.5 */
		/* fall through */
	case 0x0b: case 0x0f:
		a->start[i] = 1;					/* 5.4, 7.9 */
		length_loaded(a, i, v, before);
		break;
	case 0x15:
		lengths_off(a, v);
		break;
	case 0x17:
		counter_written(a, clock);
		break;
	}
}

/* ---------------------------------------------------------------- the same clock by clock */

#ifndef FAST_SOUND
static void frame_counter(int32_t n)
{
	apu_t *a = &nes.apu;
	unsigned what;

	if (a->seq_clear && get_clock(n + 1))				/* 4015 was read: AccuracyCoin, "Frame Counter IRQ" */
		a->seq_clear = a->seq_irq = 0;
	what = turn(a, n);
	if (what & QUARTER)
		quarter();
	if (what & HALF)
		half();
	if ((what & FLAG) && !(R[0x17] & 0x40))				/* 10.17 */
		a->seq_irq = 1;
}

static void sample_channel(int32_t n)
{
	apu_t *a = &nes.apu;

	if (--a->dmc_timer)
		return;
	a->dmc_timer = (uint16_t)dmc_period();
	if (!a->dmc_silent) {						/* 9.8 */
		if (!(a->dmc_shift & 1))
			a->dmc_level -= a->dmc_level > 1 ? 2 : 0;
		else
			a->dmc_level += a->dmc_level < 126 ? 2 : 0;
	}
	a->dmc_shift >>= 1;
	if (--a->dmc_bits)
		return;
	a->dmc_bits = 8;						/* 9.9: the next byte */
	a->dmc_silent = !a->dmc_full;
	if (!a->dmc_full)
		return;
	a->dmc_shift = a->dmc_buffer;
	a->dmc_full = 0;
	if (a->dmc_left)
		want(2, later(n + 1, a->dmc_until));
	else if (a->dmc_until == n + 2 && nes.region != PAL)		/* cpu 19.5: PAL does not have it */
		want(3, n + 1);
}

uint8_t apu_read(int32_t clock)
{
	uint8_t v;

	apu_to(clock);
	v = status(&nes.apu, clock);
	nes.apu.seq_clear = 1;
	return v;
}

/* If the output unit wants a byte in this very clock, this one is too late: "Implicit DMA Abort" 4 */
void apu_dmc_byte(uint8_t v, int32_t clock)
{
	apu_to(clock + 1);
	byte_came(v, clock, R);
}

void apu_write(unsigned reg, uint8_t v, int32_t clock)
{
	apu_t *a = &nes.apu;
	unsigned length, last;

	apu_to(clock);
	length = a->length[reg >> 2 & 3];
	last = a->dmc_timer == 1;					/* the timer starts anew in this clock */
	apu_to(clock + 1);
	written(a, reg, v, length, clock);
	switch (reg) {
	case 0x10:							/* 9.2 */
		if (!(v & 0x80))
			a->dmc_irq = 0;
		if (last)
			a->dmc_timer = (uint16_t)dmc_period();
		break;
	case 0x11:
		a->dmc_level = v & 0x7f;
		break;
	case 0x15:
		samples_switched(v & 0x10, clock, R);
		break;
	case 0x17:							/* 10.18 */
		if (v & 0x40)
			a->seq_irq = 0;
		break;
	}
}
#endif

/* ================================================================ the listener's half */

static const uint16_t noise_clocks[2][16] = {				/* 8.2 */
	{ 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 },
	{ 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 } };

static const uint8_t waves[4] = { 0x02, 0x06, 0x1e, 0xf9 };		/* 3.3: bit n is step n */

/* The curves of the two converters, 14.2, in units of a window: 13,389 is the whole range, and one pulse at full volume
 * 2000, twice what cart_sound() calls 1000.  Entry i is for the means of 1024 i; curve() draws straight lines.
 * Pulses: 1024 for each level, so entry i is p1 + p2 = i.  The others: 897 tr + 603 no + 326 dm, the three parts of the
 * formula as whole numbers, within 0.02 % */
static const int16_t pulse_curve[32] = {
	0, 156, 308, 457, 602, 744, 882, 1018, 1150, 1280, 1406, 1530, 1651, 1770, 1886, 2000,
	2111, 2221, 2327, 2432, 2535, 2636, 2735, 2831, 2926, 3020, 3111, 3201, 3289, 3376, 3461, 3544 };
static const int16_t other_curve[64] = {
	0, 293, 578, 855, 1125, 1388, 1644, 1894, 2138, 2375, 2607, 2833, 3054, 3269, 3480, 3686,
	3887, 4083, 4276, 4463, 4647, 4827, 5003, 5176, 5345, 5510, 5672, 5831, 5986, 6139, 6288, 6435,
	6578, 6719, 6858, 6994, 7127, 7258, 7386, 7512, 7636, 7758, 7877, 7995, 8110, 8224, 8335, 8445,
	8553, 8659, 8763, 8866, 8967, 9066, 9164, 9260, 9355, 9448, 9540, 9630, 9719, 9807, 9894, 9979 };
enum { LEVEL_TRIANGLE = 897, LEVEL_NOISE = 603, LEVEL_SAMPLES = 326 };

static int32_t curve(const int16_t *t, uint32_t x)
{
	return t[x >> 10] + ((t[(x >> 10) + 1] - t[x >> 10]) * (int32_t)(x & 1023) >> 10);
}

/* LOUD / 256 of a sample leaves the last filter.  FADE: of the low pass, in 1/8192; BASS: of the high pass, in 1/16384.
 * Both for each sample */
enum { LOUD = 462, FADE = 7215, BASS = 287 };

/* ---------------------------------------------------------------- the levels */

static unsigned volume(unsigned i)					/* 5.5 */
{
	return R[4 * i] & 0x10 ? R[4 * i] & 15 : nes.apu.volume[i];
}

static unsigned triangle_period(void) { return (R[0x0b] & 7u) << 8 | R[0x0a]; }
static bool triangle_runs(void) { return nes.apu.length[TRIANGLE] && nes.apu.volume[TRIANGLE]; }	/* 7.4 */
static unsigned triangle(void)						/* 7.3 */
{
	unsigned step = nes.apu.step[TRIANGLE];

	if (triangle_runs() && triangle_period() == 0)
		return 7;						/* see the head */
	return step < 16 ? 15 - step : step - 16;
}

/* ---------------------------------------------------------------- from windows to samples */

/* the sums of a window of so many clocks, as one number */
static int32_t mix(const int32_t *sum, int32_t clocks)
{
	uint32_t pulses = (uint32_t)sum[SUM_PULSES] * 1024, others = (uint32_t)sum[SUM_OTHERS];
	uint32_t length = (uint32_t)clocks, lift = 1 << 20;	/* lift: a chip may go below 0, and is rounded down then, too */
	int32_t v = curve(pulse_curve, pulses / length) + curve(other_curve, others / length);

	v += (int32_t)((2u * (uint32_t)sum[SUM_CARTRIDGE] + lift * length) / length) - (int32_t)lift;
	return v > 32767 ? 32767 : v < -32768 ? -32768 : v;
}

static int32_t clock_rate(void)						/* 1.2, 17.3 */
{
	return nes.region == PAL ? CPU_HZ_PAL : nes.region == DENDY ? CPU_HZ_DENDY : CPU_HZ_NTSC;
}
enum { WINDOWS = 2 * SOUND_RATE };					/* in a second */

#ifndef FAST_SOUND
static unsigned pulse(unsigned i)					/* 3.7 */
{
	const apu_t *a = &nes.apu;

	if (!a->length[i] || too_high_or_low(i) || !(waves[R[4 * i] >> 6] >> a->step[i] & 1))
		return 0;
	return volume(i);
}

static unsigned noise(void)						/* 8.5 */
{
	return nes.apu.length[NOISE] && !(nes.apu.noise & 1) ? volume(NOISE) : 0;
}

/* The last 19 windows, twice as large as they are.  W(0) is the newest; all odd ones but the one in the middle have the
 * weight 0 */
static int32_t halved(void)
{
	const int16_t *w = nes.apu.window;
	unsigned at = nes.apu.window_at;
#define W(k) w[(at - 1 - (k)) & 31]
	int32_t sum = W(9) * 16384;

	sum += (W(8) + W(10)) * 10249;
	sum -= (W(6) + W(12)) * 3016;
	sum += (W(4) + W(14)) * 1353;
	sum -= (W(2) + W(16)) * 637;
	sum += (W(0) + W(18)) * 243;
#undef W
	return sum >> 14;
}

static void sample(void)
{
	int32_t *f = nes.apu.filter, v;

	f[0] += (halved() - (f[0] >> 13)) * FADE;
	v = (f[0] >> 13) - (f[1] >> 14);
	f[1] += v * BASS;
	v = (v * LOUD + 128) >> 8;
	if (nes_sounds < SOUND_MOST)					/* else nobody took them, and the new ones are lost */
		nes_sound[nes_sounds++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

static void window_ends(void)
{
	apu_t *a = &nes.apu;

	a->window[a->window_at] = (int16_t)mix(a->sum, a->phase / WINDOWS);
	a->window_at = (a->window_at + 1) & 31;
	memset(a->sum, 0, sizeof(a->sum));
	a->phase -= clock_rate();
	if (!(a->window_at & 1))
		sample();
}

/* ---------------------------------------------------------------- one clock */

static bool step(unsigned i, unsigned clocks)				/* the timer i: is it time for the next step? */
{
	if (--nes.apu.timer[i])
		return false;
	nes.apu.timer[i] = (uint16_t)clocks;
	return true;
}

static void listen(void)
{
	apu_t *a = &nes.apu;

	for (unsigned i = PULSE1; i <= PULSE2; i++) {
		a->sum[SUM_PULSES] += (int32_t)pulse(i);
		if (step(i, 2 * (a->period[i] + 1u)))			/* 3.2 */
			a->step[i] = (a->step[i] + 1) & 7;
	}
	a->sum[SUM_OTHERS] += (int32_t)triangle() * LEVEL_TRIANGLE;
	if (step(TRIANGLE, triangle_period() + 1) && triangle_runs())	/* 7.2, 7.4 */
		a->step[TRIANGLE] = (a->step[TRIANGLE] + 1) & 31;
	a->sum[SUM_OTHERS] += (int32_t)noise() * LEVEL_NOISE;
	if (step(NOISE, noise_clocks[nes.region == PAL][R[0x0e] & 15]))	/* 8.4 */
		a->noise = (uint16_t)(a->noise >> 1 |
				      ((a->noise ^ a->noise >> (R[0x0e] & 0x80 ? 6 : 1)) & 1) << 14);
	a->sum[SUM_OTHERS] += a->dmc_level * LEVEL_SAMPLES;
}

void apu_to(int32_t clock)
{
	apu_t *a = &nes.apu;
	unsigned cartridge = 0;			/* clocks that its chip has not done yet: it does them in one piece */

	for (; a->now < clock; a->now++) {
		listen();
		cartridge++;
		a->phase += WINDOWS;
		if (a->phase >= clock_rate()) {
			if (cart.sound)
				a->sum[SUM_CARTRIDGE] += cart_sound(cartridge);
			cartridge = 0;
			window_ends();
		}
		frame_counter(a->now);
		sample_channel(a->now);
	}
	if (cart.sound && cartridge)
		a->sum[SUM_CARTRIDGE] += cart_sound(cartridge);
}
#endif

/* ================================================================ for everybody else */

/* the next clock in which the frame counter makes the line active; that of the samples only comes with apu_dmc_byte() */
static int32_t irq_at(const apu_t *a)
{
	int32_t flag = turns[nes.region == PAL][0][AT_FLAG].at, at = NEVER;

	if (a->reg[0x17] & 0x40)
		return NEVER;
	if (!a->seq_mode) {
		at = a->seq_from + flag;
		at += at < a->now;					/* the second of its two clocks */
	}
	if (a->seq_reset != NEVER && at >= a->seq_reset - 1)		/* this turn is broken off before */
		at = a->reg[0x17] & 0x80 ? NEVER : a->seq_reset + (a->seq_again ? 2 : 0) + flag;
	return at;
}

static __attribute__((unused)) void rebase(int32_t clocks)	/* this one, too */
{
	apu_t *a = &nes.apu;

	a->now -= clocks;
	a->seq_from -= clocks;
	a->seq_reset = a->seq_reset == NEVER ? NEVER : a->seq_reset - clocks;
	a->dmc_when = a->dmc_when == NEVER ? NEVER : later(a->dmc_when - clocks, 0);	/* what is over is over */
	a->dmc_until = later(a->dmc_until - clocks, 0);
}

#ifndef FAST_SOUND
int32_t apu_irq_at(void) { return irq_at(&nes.apu); }

int32_t apu_dma_at(void)
{
	const apu_t *a = &nes.apu;
	int32_t next = a->now + a->dmc_timer + (a->dmc_bits - 1) * (int32_t)dmc_period();	/* behind the last bit */

	if (a->dmc_want)
		return a->dmc_when;
	if (!a->dmc_full)
		return NEVER;
	if (a->dmc_left)
		return later(next, a->dmc_until);
	return next + 1 == a->dmc_until && nes.region != PAL ? next : NEVER;
}

void apu_rebase(int32_t clocks) { rebase(clocks); }
#endif

static void begin_turn(void)						/* of the frame counter, with the next clock */
{
	nes.apu.seq_from = next_get(nes.apu.now);
	nes.apu.seq_step = 0;
	nes.apu.seq_reset = NEVER;
	nes.apu.seq_mode = R[0x17] & 0x80;
	nes.apu.seq_again = nes.apu.seq_clear = nes.apu.seq_irq = 0;
}

void apu_power(void)
{
	apu_t *a = &nes.apu;
	int32_t sum[6] = { 0 }, v;

	memset(a, 0, sizeof(*a));
	begin_turn();
	a->timer[PULSE1] = a->timer[PULSE2] = 2;			/* even ones end in a "put" clock, odd ones in a "get" clock */
	a->timer[TRIANGLE] = 1;
	a->timer[NOISE] = noise_clocks[nes.region == PAL][0];
	a->noise = 1;							/* 16.1 */
	a->dmc_timer = (uint16_t)(dmc_period() + 1);
	a->dmc_bits = 8;
	a->dmc_silent = 1;
	a->dmc_when = NEVER;
	sum[SUM_OTHERS] = (int32_t)triangle() * LEVEL_TRIANGLE;
	v = mix(sum, 1);
	for (unsigned i = 0; i < 32; i++)
		a->window[i] = (int16_t)v;
	a->filter[0] = 2 * v << 13;
	a->filter[1] = 2 * v << 14;
	nes_sounds = 0;
	apu_loaded();
}

void apu_reset(void)
{
	apu_t *a = &nes.apu;

	apu_saving();
	memset(a->length, 0, sizeof(a->length));			/* as 0 in 4015 */
	R[0x15] = 0;
	a->dmc_left = 0;
	a->dmc_irq = 0;
	a->dmc_until = 0;
	a->dmc_full = 0;						/* Q16 */
	a->dmc_silent = 1;
	want(0, NEVER);
	begin_turn();
	a->step[TRIANGLE] = 0;
	a->dmc_level &= 1;
	apu_loaded();
}

bool apu_fits(const apu_t *a)
{
	int32_t clocks = a->phase / WINDOWS;
	const uint8_t *v = a->volume;
	bool fits = a->now == 0 && a->phase >= 0 && a->phase < clock_rate() && a->window_at < 32;

	fits = fits && a->step[0] < 8 && a->step[1] < 8 && a->step[2] < 32 && a->period[0] < 0x800 && a->period[1] < 0x800;
	fits = fits && v[0] < 16 && v[1] < 16 && v[2] < 128 && v[3] < 16 && a->noise && a->noise < 0x8000;
	fits = fits && a->dmc_level < 128 && a->dmc_bits >= 1 && a->dmc_bits <= 8 && a->dmc_timer && a->dmc_timer <= 429;
	fits = fits && a->dmc_want < 4 && a->dmc_until >= 0 && a->dmc_until < 8 &&
	       (a->dmc_want ? a->dmc_when >= 0 && a->dmc_when < 8 : a->dmc_when == NEVER);
	fits = fits && (a->seq_mode & 0x7f) == 0 && a->seq_step < 5 && a->seq_from > -50000 && a->seq_from < 8 &&
	       (a->seq_reset == NEVER || (a->seq_reset > 0 && a->seq_reset < 8));
	/* its last turn is over, and the next one is not */
	fits = fits && -a->seq_from <= turns[nes.region == PAL][a->seq_mode != 0][a->seq_step].at &&
	       (!a->seq_step || -a->seq_from > turns[nes.region == PAL][a->seq_mode != 0][a->seq_step - 1].at);
	/* no timer counts longer than its longest period; power on gives the one of the samples a clock more */
	for (unsigned i = 0; i < 4; i++)
		fits = fits && a->timer[i] && a->timer[i] <= (i < 2 ? 2 * 0x800 : i == TRIANGLE ? 0x800 : 4068);
	fits = fits && a->sum[SUM_PULSES] >= 0 && a->sum[SUM_PULSES] <= 2 * 15 * clocks && a->sum[SUM_OTHERS] >= 0 &&
	       a->sum[SUM_OTHERS] <= (15 * LEVEL_TRIANGLE + 15 * LEVEL_NOISE + 127 * LEVEL_SAMPLES) * clocks;
	/* the fast version has no place for a sum of a chip that is not there, nor for a third way to be silent */
	fits = fits && !a->sum[2] && !a->sum[3] && !a->sum[4] && (cart.sound || !a->sum[SUM_CARTRIDGE]) && a->dmc_silent < 2;
	fits = fits && a->sum[SUM_CARTRIDGE] > -(1 << 24) && a->sum[SUM_CARTRIDGE] < 1 << 24;
	for (unsigned i = 0; i < 2; i++)			/* no window can bring them further, see halved() */
		fits = fits && a->filter[i] >> (13 + i) >= -95000 && a->filter[i] >> (13 + i) <= 95000;
	return fits;
}
