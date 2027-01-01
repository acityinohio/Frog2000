/* SPDX-License-Identifier: MIT
 *
 * cartsound.c: the sound chips in cartridges: VRC6, MMC5, Sunsoft 5B, Namco 163, VRC7.
 *
 * X_write() is a register as the board decodes it, X_sound(clocks) goes on by so many clocks of the processor and
 * gives the sum of the level in each of them.  Every level is a whole number, so two short calls give the same as one
 * long call, and a fast version can go on by other pieces.  One pulse channel of the console at full volume is 1000.
 * Nothing goes clock by clock: a level that stays for n clocks is counted n times at once.
 *
 * State: each chip has its own view of nes.board.sound; Namco 163 has its 128 bytes of memory in nes.board.exram, and
 * the VRC7 has everything there.  All 0 is the state after power on.  Any bytes are a state that cannot do harm.
 *
 * Loudness, against one pulse of the console at full volume (facts/cartridges.md S0.2, S2.11): VRC6 and MMC5 pulses
 * the same; Sunsoft 5B at volume 12: -1.3 dB; VRC7 with an instrument that is nearly a square wave: +11 dB; Namco
 * 163, a square wave in one channel: +12, +16.5 or +18.6 dB by submapper.  VRC6 and MMC5 are upside down against the
 * console.
 *
 * Sources: facts/cartridges.md, S1 to S5, and facts/apu.md 3, 5, 6 for the pulses of the MMC5.  VRC7: also the
 * measurements of the YM2413, its sister, "YM2413 Reverse Engineering Notes" 2015-2017 on smspower.org, and the page
 * "VRC7 audio" of the NESdev wiki, which has the instruments as they were read out of the chip in its test mode.
 * No source of an emulator was read for it.
 *
 * What nobody knows, and how it is here:
 * - The amplifiers of 5B and VRC7 bend loud sums.  Here they are straight.
 * - Namco 163 without a submapper: 15.3 dB, the middle between the two kinds of games.
 * - VRC7: whether the first operator goes through the damping before a new note like the second (here: yes, and the
 *   second says when both begin), and the phase of the tremolo at power on.  Its clock is a part of its own, 3.58
 *   MHz; here a sample takes 36 clocks of the processor, which is exact on NTSC.  Waiting times between two writes do
 *   not matter.
 * - The value of the converter of the MMC5 at power on: $EF or $FF were seen; here 0, which makes no difference after
 *   the first sample.
 */
#include "boards.h"

#define VIEW __attribute__((may_alias))
#define HOLDS(type, place) _Static_assert(sizeof(type) <= sizeof(nes.board.place), "the state of a chip is too large")
#define PULSE(v) ((v) * 1000 / 15)		/* the level of a volume from 0 to 15, if the converter is straight */

static inline unsigned least(unsigned a, unsigned b) { return a < b ? a : b; }

/* ---------------------------------------------------------------- VRC6: S1 */

typedef struct VIEW {
	uint8_t reg[12];			/* 0-2, 4-6: pulses, 8-10: saw: volume or rate, period; 3: $9003 */
	uint16_t timer[3];			/* clocks until the next step, less 1 */
	uint8_t step[3];			/* pulses: 15 less the step of S1.2: 0 is the beginning; saw: 0-13 */
	uint8_t sum;				/* the accumulator of the saw */
} vrc6_t;
HOLDS(vrc6_t, sound);
#define C ((vrc6_t *)nes.board.sound)

void vrc6_sound_write(unsigned reg, uint8_t v)
{
	C->reg[reg % 12] = v;
	if ((reg & 3) != 2 || v & 0x80) return;
	C->step[reg / 4 % 3] = 0;		/* S1.3, S1.5 */
	if (reg == 10) C->sum = 0;
}

static unsigned vrc6_level(unsigned i)
{
	const uint8_t *r = C->reg + 4 * i;

	if (!(r[2] & 0x80)) return 0;
	if (i == 2) return C->sum >> 3;
	return r[0] & 0x80 || 15 - (C->step[i] & 15) <= (r[0] >> 4) ? r[0] & 15 : 0;
}

int32_t vrc6_sound(unsigned clocks)
{
	unsigned level[3], shift = C->reg[3] & 4 ? 8 : C->reg[3] & 2 ? 4 : 0;
	int32_t sum = 0;

	for (unsigned i = 0; i < 3; i++) level[i] = vrc6_level(i);
	while (clocks) {
		unsigned n = clocks;		/* so long does everything stay as it is */

		if (!(C->reg[3] & 1))
			for (unsigned i = 0; i < 3; i++) n = least(n, C->timer[i] + 1u);
		sum -= (int32_t)(n * PULSE(level[0] + level[1] + level[2]));
		clocks -= n;
		if (C->reg[3] & 1) break;
		for (unsigned i = 0; i < 3; i++) {
			if (C->timer[i] + 1u > n) { C->timer[i] -= n; continue; }
			C->timer[i] = ((C->reg[4 * i + 2] & 15) << 8 | C->reg[4 * i + 1]) >> shift;
			if (!(C->reg[4 * i + 2] & 0x80)) continue;
			if (i < 2) C->step[i] = (C->step[i] + 1) & 15;
			else if (C->step[2] >= 13) C->step[2] = C->sum = 0;	/* S1.4 */
			else if (!(++C->step[2] & 1)) C->sum += C->reg[8] & 63;
			level[i] = vrc6_level(i);
		}
	}
	return sum;
}
#undef C

/* ---------------------------------------------------------------- MMC5: S4 */

typedef struct VIEW {
	uint8_t reg[8];				/* $5000-$5007 */
	uint16_t timer[2];			/* clocks until the next step, less 1 */
	uint8_t step[2], length[2], start[2], divider[2], decay[2];
	uint8_t on;				/* $5015 */
	uint8_t mode;				/* $5010 */
	uint8_t flag;				/* of its interrupt */
	uint8_t dac;
	uint16_t quarter;			/* clocks since the last step of envelopes and lengths */
} mmc5_t;
HOLDS(mmc5_t, sound);
#define C ((mmc5_t *)nes.board.sound)
enum { MMC5_QUARTER = 7424 };			/* S4.2 */
#define MMC5_DAC 30				/* 1 in the converter: S4.6, with facts/apu.md 15: 127 is 3.84 pulses */

static void mmc5_dac(uint8_t v)			/* S4.5 */
{
	if (v) C->dac = v;
	else C->flag = 1;
}

void mmc5_sound_write(unsigned reg, uint8_t v)
{
	static const uint8_t lengths[32] = {	/* S4.3 */
		0x0a, 0xfe, 0x14, 0x02, 0x28, 0x04, 0x50, 0x06, 0xa0, 0x08, 0x3c, 0x0a, 0x0e, 0x0c, 0x1a, 0x0e,
		0x0c, 0x10, 0x18, 0x12, 0x30, 0x14, 0x60, 0x16, 0xc0, 0x18, 0x48, 0x1a, 0x10, 0x1c, 0x20, 0x1e };
	unsigned i = reg >> 2 & 1;

	if (reg < 8) {
		C->reg[reg] = v;
		if ((reg & 3) == 3) {
			if (C->on >> i & 1) C->length[i] = lengths[v >> 3];
			C->start[i] = 1, C->step[i] = 0;
		}
	} else if (reg == 0x10) C->mode = v;
	else if (reg == 0x11 && !(C->mode & 1)) mmc5_dac(v);
	else if (reg == 0x15) {
		C->on = v & 3;
		for (i = 0; i < 2; i++) if (!(v >> i & 1)) C->length[i] = 0;
	}
}

void mmc5_sound_seen(uint8_t v) { if (C->mode & 1) mmc5_dac(v); }
bool mmc5_sound_irq(void) { return C->flag && C->mode & 0x80; }

uint8_t mmc5_sound_read(unsigned reg)
{
	uint8_t v;

	if (reg == 0x15) return (C->length[0] ? 1 : 0) | (C->length[1] ? 2 : 0);
	if (reg != 0x10) return nes.cpu.bus;
	v = C->flag ? 0x80 : 0;			/* bit 0: 0 for the MMC5, 1 for the MMC5A */
	C->flag = 0;
	return v;
}

static unsigned mmc5_level(unsigned i)
{
	static const uint8_t waves[4] = { 0x02, 0x06, 0x1e, 0xf9 };	/* facts/apu.md 3.3: bit n is step n */
	unsigned r = C->reg[4 * i];

	if (!C->length[i] || !(waves[r >> 6] >> (C->step[i] & 7) & 1)) return 0;
	return r & 0x10 ? r & 15 : C->decay[i] & 15;
}

static void mmc5_quarter(void)			/* facts/apu.md 5.2, 5.3, 6.3 */
{
	for (unsigned i = 0; i < 2; i++) {
		unsigned r = C->reg[4 * i];

		if (C->start[i]) C->start[i] = 0, C->decay[i] = 15, C->divider[i] = r & 15;
		else if (C->divider[i]) C->divider[i]--;
		else {
			C->divider[i] = r & 15;
			if (C->decay[i]) C->decay[i]--;
			else if (r & 0x20) C->decay[i] = 15;
		}
		if (C->length[i] && !(r & 0x20)) C->length[i]--;
	}
}

/* Most games with this chip do not use its sound.  A channel without a length has the level 0, and only quarters count
 * lengths: then no step of its timer has to be looked at, and if both are so and the converter has 0, all is 0 */
bool mmc5_sound_rests(void) { return !(C->length[0] | C->length[1] | C->dac); }

int32_t mmc5_sound(unsigned clocks)
{
	int32_t sum = 0;

	while (clocks) {
		unsigned n = least(clocks, MMC5_QUARTER - C->quarter % MMC5_QUARTER);

		sum -= (int32_t)n * C->dac * MMC5_DAC;
		for (unsigned i = 0; i < 2; i++) {
			unsigned period = 2 * ((C->reg[4 * i + 3] & 7) << 8 | C->reg[4 * i + 2]) + 2;	/* facts/apu.md 3.2 */

			if (!C->length[i]) {
				unsigned over = n + period - 1 - C->timer[i];	/* clocks since it began anew before these n */

				if (n <= C->timer[i]) C->timer[i] -= n;
				else {
					C->timer[i] = period - 1 - over % period;
					C->step[i] += over / period;
				}
				continue;
			}
			for (unsigned left = n, run; left; left -= run) {
				run = least(left, C->timer[i] + 1u);
				sum -= (int32_t)(run * PULSE(mmc5_level(i)));
				if (C->timer[i] + 1u > run) C->timer[i] -= run;
				else C->timer[i] = period - 1, C->step[i]++;
			}
		}
		clocks -= n;
		C->quarter = C->quarter % MMC5_QUARTER + n;
		if (C->quarter == MMC5_QUARTER) C->quarter = 0, mmc5_quarter();
	}
	return sum;
}
#undef C

/* ---------------------------------------------------------------- Sunsoft 5B: S3 */

typedef struct VIEW {
	uint8_t reg[16];
	uint8_t at;				/* $C000 */
	uint8_t done;				/* clocks since the last tick, 0-15: all happens every 16 clocks */
	uint8_t half;				/* the noise counts every second tick */
	uint8_t high;				/* bits 0-2: the outputs of the three tones */
	uint16_t count[3], noise_count, envelope_count;
	uint32_t noise;				/* 17 bits, upside down, so that all 0 is a beginning */
	uint8_t place, up, held;		/* of the envelope: in the ramp, 0-31; upwards; at its end */
} sunsoft5b_t;
HOLDS(sunsoft5b_t, sound);
#define C ((sunsoft5b_t *)nes.board.sound)

void sunsoft5b_write(unsigned reg, uint8_t v)
{
	if (!reg) { C->at = v; return; }
	if (C->at > 15) return;			/* S3.2 */
	C->reg[C->at] = v;
	if (C->at == 13) C->place = C->held = C->envelope_count = 0, C->up = v >> 2 & 1;
}

static int32_t sunsoft5b_level(void)		/* S3.4 */
{
	/* 2435 x 2^((n - 31) / 4): 1.5 dB each, and 25, which is volume 12, is 1.3 dB below 1000 */
#define L(n) (int16_t)(2435 * __builtin_exp2(((n) - 31) / 4.0) + 0.5)
	static const int16_t levels[32] = {
		0, 0, L(2), L(3), L(4), L(5), L(6), L(7), L(8), L(9), L(10), L(11), L(12), L(13), L(14), L(15),
		L(16), L(17), L(18), L(19), L(20), L(21), L(22), L(23),
		L(24), L(25), L(26), L(27), L(28), L(29), L(30), L(31) };
#undef L
	unsigned ramp = (C->held ? 31 : C->place & 31) ^ (C->up ? 0 : 31), off = C->reg[7];
	int32_t sum = 0;

	for (unsigned i = 0; i < 3; i++) {
		unsigned v = C->reg[8 + i];

		if ((C->high | off) >> i & 1 && (~C->noise | off >> (3 + i)) & 1)
			sum += levels[v & 16 ? ramp : (v & 15) * 2 + 1];
	}
	return sum;
}

static bool sunsoft5b_count(uint16_t *count, unsigned period)	/* a period of 0 is one of 1 */
{
	if (++*count < period) return false;
	*count = 0;
	return true;
}

static void sunsoft5b_tick(void)		/* S3.3 */
{
	const uint8_t *r = C->reg;
	unsigned shape = r[13];

	for (unsigned i = 0; i < 3; i++)
		if (sunsoft5b_count(&C->count[i], (r[2 * i + 1] & 15) << 8 | r[2 * i])) C->high ^= 1 << i;
	C->half ^= 1;
	if (!(C->half & 1) && sunsoft5b_count(&C->noise_count, r[6] & 31))
		C->noise = (C->noise << 1 | (~(C->noise >> 16 ^ C->noise >> 13) & 1)) & 0x1ffff;
	if (!sunsoft5b_count(&C->envelope_count, r[12] << 8 | r[11]) || C->held) return;
	if (++C->place < 32) return;
	C->place = 0;				/* S3.5 */
	if (!(shape & 8)) C->held = 1, C->up = 0;
	else {
		C->held = shape & 1;
		if (shape & 2) C->up ^= 1;
	}
}

int32_t sunsoft5b_sound(unsigned clocks)
{
	int32_t sum = 0, level = sunsoft5b_level();

	while (clocks) {
		unsigned n = least(clocks, 16 - (C->done & 15));

		sum += (int32_t)n * level;
		clocks -= n;
		C->done = (C->done + n) & 15;
		if (!C->done) sunsoft5b_tick(), level = sunsoft5b_level();
	}
	return sum;
}
#undef C

/* ---------------------------------------------------------------- Namco 163: S2 */

typedef struct VIEW {
	uint8_t at;				/* $F800 */
	uint8_t done;				/* clocks since the last update, 0-14 */
	uint8_t channel;			/* updated last: 0 for channel 8, 1 for channel 7 ... */
	int8_t level;				/* its output, -120 to 105 */
} namco163_t;
HOLDS(namco163_t, sound);
#define C ((namco163_t *)nes.board.sound)
#define RAM nes.board.exram

void namco163_write(unsigned reg, uint8_t v)
{
	if (!reg) { C->at = v; return; }
	RAM[C->at & 0x7f] = v;
	if (C->at & 0x80 && C->at != 0xff) C->at++;		/* S2.1 */
}

uint8_t namco163_read(void)
{
	uint8_t v = RAM[C->at & 0x7f];

	if (C->at & 0x80 && C->at != 0xff) C->at++;
	return v;
}

static void namco163_update(void)		/* S2.4 - S2.6: one channel */
{
	uint8_t *r;
	uint32_t phase, length;
	unsigned at;

	C->channel = C->channel >= (RAM[0x7f] >> 4 & 7) ? 0 : C->channel + 1;
	r = RAM + 0x78 - 8 * C->channel;
	length = (256u - (r[4] & 0xfc)) << 16;
	phase = ((uint32_t)r[5] << 16 | r[3] << 8 | r[1]) + ((uint32_t)(r[4] & 3) << 16 | r[2] << 8 | r[0]);
	phase %= length;
	r[1] = phase, r[3] = phase >> 8, r[5] = phase >> 16;
	at = (phase >> 16) + r[6];
	C->level = ((RAM[at >> 1 & 0x7f] >> (at & 1) * 4 & 15) - 8) * (r[7] & 15);
}

int32_t namco163_sound(unsigned clocks)
{
	/* the level of 1: a square wave from 0 to 15 at volume 15 is 225 high.  S2.11 */
	static const uint8_t levels[6] = { 26, 26, 0, 18, 30, 38 };
	int32_t sum = 0;

	while (clocks) {
		unsigned n = least(clocks, 15 - C->done % 15);

		sum += (int32_t)n * C->level;
		clocks -= n;
		C->done = C->done % 15 + n;
		if (C->done == 15) C->done = 0, namco163_update();
	}
	return sum * levels[cart.submapper < 6 ? cart.submapper : 0];
}
#undef RAM
#undef C

/* ---------------------------------------------------------------- VRC7: S5 */

enum { V_OFF, V_DAMP, V_ATTACK, V_DECAY, V_HOLD, V_RELEASE };
typedef struct VIEW {
	uint32_t phase;				/* 19 bits, 2^19 is one wave */
	uint8_t level;				/* of the envelope: 0 loudest, 127 silent, 0.375 dB each */
	uint8_t state;				/* V_... */
	int16_t back[2];			/* the first operator: its last two outputs, halved */
} operator_t;
typedef struct VIEW {
	operator_t op[6][2];			/* first (modulator) and second (carrier) of each channel */
	int16_t sum;				/* of the channels in this sample */
	uint16_t spare;
	uint16_t count;				/* samples; envelopes and vibrato look at its bits */
	uint16_t tremolo;			/* samples in a wave of the tremolo, 0-13439 */
	uint8_t done;				/* clocks since the last sample, 0-35 */
	uint8_t at;				/* $9010 */
	uint8_t off;				/* $E000 bit 6 */
	uint8_t reg[0x40];
} vrc7_t;
HOLDS(vrc7_t, exram);
#define C ((vrc7_t *)nes.board.exram)
#define VRC7(v) ((v) * 61 / 8)			/* the level of an output: S5.11 */

static unsigned vrc7_rate(unsigned r, unsigned scale) { return r ? least(4 * r + scale, 63) : 0; }	/* S5.8 */

void vrc7_sound_write(unsigned reg, uint8_t v)
{
	unsigned i = C->at & 7, was;

	if (reg == 2) {				/* $E000 */
		C->off = v & 0x40;
		if (!C->off) return;
		for (unsigned r = 0; r < sizeof C->reg; r++) C->reg[r] = 0;
		for (i = 0; i < 12; i++) C->op[i / 2][i % 2] = (operator_t){ .state = V_OFF };
		C->tremolo = 0, C->sum = 0;
	}
	if (C->off) return;
	if (!reg) { C->at = v; return; }
	if (C->at >= sizeof C->reg) return;
	was = C->reg[C->at], C->reg[C->at] = v;
	if (C->at >> 4 != 2 || i > 5 || C->at & 8 || !((was ^ v) & 0x10)) return;
	if (v & 0x10)				/* key on: first everything is damped */
		for (unsigned k = 0; k < 2; k++) {
			operator_t *o = &C->op[i][k];
			if (o->state == V_OFF) o->level = 127;
			o->state = V_DAMP;
		}
	else if (C->op[i][1].state != V_OFF) C->op[i][1].state = V_RELEASE;	/* only the second knows of key off */
}

/* The four rhythms in which an envelope moves: bit n belongs to the n-th of 8 places */
static const uint8_t vrc7_steps[4] = { 0xaa, 0xba, 0xee, 0xfe };

static unsigned vrc7_falls(unsigned rate)	/* so much does the sound get softer in this sample */
{
	unsigned c = C->count, row = vrc7_steps[rate & 3], shift = 13 - rate / 4;

	if (rate < 4) return 0;
	if (rate >= 60) return 2;
	if (rate >= 56) return 1 + (row >> (c >> 1 & 6) & 1);
	if (rate >= 52) return row >> ((c >> 1 & 6) | (c & 1)) & 1;
	return c & ((1u << shift) - 1) ? 0 : row >> (c >> shift & 7) & 1;
}

static uint8_t vrc7_rises(unsigned level, unsigned rate)	/* the next level in an attack */
{
	unsigned c = C->count, row = vrc7_steps[rate & 3], shift = 13 - rate / 4, m = 4;

	if (rate < 4 || rate >= 60) return level;
	if (rate >= 48) m = 16 - rate / 4 - (row >> (c >> 1 & 6) & 1);
	else if (c & ((1u << shift) - 1) & ~3u || !(row >> (c >> shift & 7) & 1)) return level;
	m = (level >> m) + 1;
	return level > m ? level - m : 0;
}

static void vrc7_envelope(unsigned i, unsigned k, const uint8_t *tone, unsigned scale)
{
	operator_t *o = &C->op[i][k];
	unsigned flags = tone[k], own = scale, fall = 0;

	if (!(flags & 0x10)) scale >>= 2;
	switch (o->state) {
	case V_DAMP:
		fall = vrc7_falls(vrc7_rate(12, scale));
		break;
	case V_ATTACK:
		o->level = vrc7_rises(o->level, vrc7_rate(tone[4 + k] >> 4, scale));
		if (!o->level) o->state = V_DECAY;
		break;
	case V_DECAY:
		if (o->level >> 3 == tone[6 + k] >> 4) o->state = V_HOLD;
		else fall = vrc7_falls(vrc7_rate(tone[4 + k] & 15, scale));
		break;
	case V_HOLD:
		if (!(flags & 0x20)) fall = vrc7_falls(vrc7_rate(tone[6 + k] & 15, scale));
		break;
	case V_RELEASE:
		fall = C->reg[0x20 + i] & 0x20 ? 5 : flags & 0x20 ? tone[6 + k] & 15 : 7;
		fall = vrc7_falls(vrc7_rate(fall, scale));
		break;
	}
	o->level = least(o->level + fall, 127);
	if (k && o->state == V_DAMP && o->level >= 124)
		for (unsigned j = 0; j < 2; j++) {	/* both begin */
			o = &C->op[i][j];
			o->phase = 0;
			o->state = V_ATTACK;
			if (vrc7_rate(tone[4 + j] >> 4, tone[j] & 0x10 ? own : own >> 2) >= 60)
				o->level = 0, o->state = V_DECAY;
		}
}

/* One operator: a sine at a place (1024 is a wave), attenuated by level x 0.375 dB: -4085 to 4084 */
static int vrc7_operator(unsigned place, unsigned level, bool half)
{
#define FOUR(f, n) f(n), f((n) + 1), f((n) + 2), f((n) + 3)
#define MANY(f, n) FOUR(f, n), FOUR(f, (n) + 4), FOUR(f, (n) + 8), FOUR(f, (n) + 12), \
	FOUR(f, (n) + 16), FOUR(f, (n) + 20), FOUR(f, (n) + 24), FOUR(f, (n) + 28)
#define ALL(f) { \
	MANY(f, 0), MANY(f, 32), MANY(f, 64), MANY(f, 96), MANY(f, 128), MANY(f, 160), MANY(f, 192), MANY(f, 224) }
#define SINE(n) (uint16_t)(-256 * __builtin_log2(__builtin_sin(((n) + 0.5) * 3.14159265358979323846 / 512)) + 0.5)
#define POWER(n) (uint16_t)(1024 * __builtin_exp2((n) / 256.0) + 0.5)
	/* logarithm of a quarter of a sine; and back */
	static const uint16_t sine[256] = ALL(SINE), power[256] = ALL(POWER);
	unsigned x = sine[place & 0x100 ? ~place & 0xff : place & 0xff] + 16 * least(level, 127);
	int v = power[~x & 0xff] * 2 >> (x >> 8);

	if (!(place & 0x200)) return v;
	return half ? ~0 : ~v;			/* there is a zero below zero */
}

static void vrc7_sample(void)
{
	static const uint8_t tones[15][8] = {	/* S5.4 */
		{ 0x03, 0x21, 0x05, 0x06, 0xe8, 0x81, 0x42, 0x27 }, { 0x13, 0x41, 0x14, 0x0d, 0xd8, 0xf6, 0x23, 0x12 },
		{ 0x11, 0x11, 0x08, 0x08, 0xfa, 0xb2, 0x20, 0x12 }, { 0x31, 0x61, 0x0c, 0x07, 0xa8, 0x64, 0x61, 0x27 },
		{ 0x32, 0x21, 0x1e, 0x06, 0xe1, 0x76, 0x01, 0x28 }, { 0x02, 0x01, 0x06, 0x00, 0xa3, 0xe2, 0xf4, 0xf4 },
		{ 0x21, 0x61, 0x1d, 0x07, 0x82, 0x81, 0x11, 0x07 }, { 0x23, 0x21, 0x22, 0x17, 0xa2, 0x72, 0x01, 0x17 },
		{ 0x35, 0x11, 0x25, 0x00, 0x40, 0x73, 0x72, 0x01 }, { 0xb5, 0x01, 0x0f, 0x0f, 0xa8, 0xa5, 0x51, 0x02 },
		{ 0x17, 0xc1, 0x24, 0x07, 0xf8, 0xf8, 0x22, 0x12 }, { 0x71, 0x23, 0x11, 0x06, 0x65, 0x74, 0x18, 0x16 },
		{ 0x01, 0x02, 0xd3, 0x05, 0xc9, 0x95, 0x03, 0x02 }, { 0x61, 0x63, 0x0c, 0x00, 0x94, 0xc0, 0x33, 0xf6 },
		{ 0x21, 0x72, 0x0d, 0x00, 0xc1, 0xd5, 0x56, 0x06 } };
	/* twice the multiplier */
	static const uint8_t times[16] = { 1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30 };
	static const uint8_t high[16] = { 0, 48, 64, 74, 80, 86, 90, 94, 96, 100, 102, 104, 106, 108, 110, 112 };
	unsigned tremolo = C->tremolo >> 6, vibrato;

	/* 210 places of 64 samples: 0 to 26 and back, 4 places each, but 7 for the 0 and 3 for the 26; then halved */
	tremolo = tremolo < 7 ? 0 : tremolo < 107 ? (tremolo - 3) / 4 : tremolo < 110 ? 26 : 25 - (tremolo - 110) / 4;
	tremolo /= 2;
	C->sum = 0;
	for (unsigned i = 0; i < 6; i++) {
		unsigned r = C->reg[0x20 + i], f = C->reg[0x10 + i] | (r & 1) << 8, octave = r >> 1 & 7;
		const uint8_t *tone = C->reg[0x30 + i] >> 4 ? tones[(C->reg[0x30 + i] >> 4) - 1] : C->reg;
		operator_t *first = &C->op[i][0], *second = &C->op[i][1];
		int far = high[f >> 5] - 16 * (7 - (int)octave), bend, back;
		unsigned loss[2] = { (tone[2] & 63) * 2, (C->reg[0x30 + i] & 15) * 8 }, place;

		if (second->state == V_OFF) continue;
		vibrato = C->count >> 10 & 3;
		bend = vibrato == 2 ? f >> 6 : vibrato ? f >> 7 : 0;
		if (C->count & 0x1000) bend = -bend;
		for (unsigned k = 0; k < 2; k++) {
			operator_t *o = &C->op[i][k];

			vrc7_envelope(i, k, tone, 2 * octave + (f >> 8));
			if (tone[2 + k] >> 6 && far > 0) loss[k] += far >> (3 - (tone[2 + k] >> 6));
			if (tone[k] & 0x80) loss[k] += tremolo;
			loss[k] += o->level;
		}
		/* the second hears the first as it was one sample before */
		place = (second->phase >> 9) + 2 * first->back[0];
		if (second->level < 124)
			C->sum += vrc7_operator(place, loss[1], tone[3] & 0x10) >> 4;
		back = tone[3] & 7 ? (first->back[0] + first->back[1]) >> (8 - (tone[3] & 7)) : 0;
		first->back[1] = first->back[0];
		place = (first->phase >> 9) + back;
		first->back[0] = first->level < 124 ? vrc7_operator(place, loss[0], tone[3] & 8) >> 1 : 0;
		for (unsigned k = 0; k < 2; k++) {
			unsigned step = (2 * f + (tone[k] & 0x40 ? bend : 0)) * times[tone[k] & 15] << octave >> 2;
			C->op[i][k].phase = (C->op[i][k].phase + step) & 0x7ffff;
		}
	}
	C->count++;
	C->tremolo = C->tremolo >= 210 * 64 - 1 ? 0 : C->tremolo + 1;
}

int32_t vrc7_sound(unsigned clocks)
{
	int32_t sum = 0;

	while (clocks) {
		unsigned n = least(clocks, 36 - C->done % 36);

		sum += (int32_t)n * VRC7(C->sum);
		clocks -= n;
		C->done = C->done % 36 + n;
		if (C->done == 36) C->done = 0, vrc7_sample();
	}
	return sum;
}
#undef C
