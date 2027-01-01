/* SPDX-License-Identifier: MIT
 *
 * fm.c: the FM sound chip of the Genesis, YM2612, one sample after the other.  The simple version: right and easy to
 * read; it is the yardstick for a fast one.
 *
 * Written from: facts/fm.md, which names the sources: Yamaha's manuals, the measurements of Nemesis and others in the
 * forum SpritesMind, what Sauraen read from photographs of the chip, Plutiedev, and Niemitalo's formulas for the two
 * tables in Yamaha's chips.  The numbers in brackets are the facts of that sheet.
 * No source of an emulator was read for it.
 *
 * Which chip: the later one, that is the FM part (a YM3438) of the chip that the Mega Drive 2 and late first consoles
 * have.  Two things differ from the YM2612 of the first consoles.  The busy flag can be read at all four addresses
 * (99); there it is only at $4000, and some games that read it elsewhere lost notes.  And the way out has no jump at
 * zero: the YM2612 has one of about three steps of the 9 bits, which makes quiet sounds louder and rougher (130).
 *
 * How the channels hang together, for whoever wants to calculate one channel for many samples and then the next: a
 * channel needs from outside only the LFO (one step for all), the counter of the envelopes (one for all, moves in
 * every third sample), and channel 3 the key of CSM, which comes from timer A.  None of these depends on a channel.
 * So between two writes all of them are known beforehand, and channels never see each other.  Every write takes
 * effect at the start of the sample in which it comes.
 *
 * What the descriptions leave open, and how it is done here:
 * - The shape of the pitch change of the LFO.  Its largest values are Yamaha's, and it has eight values in a quarter
 *   of a turn (125); here these are a sine from 0 to the largest value, rounded.
 * - With the LFO off its counter stands at 0.  There the volume change is at its largest, so operators with "AM on"
 *   are quieter as long as the channel has AMS (124).  Sega says that AMS does nothing then.
 * - Detune for the highest notes, KC 29 to 31: as KC 28 (O20).
 * - $A4 to $A6 wait in one place for all six channels, $AC to $AE in a second one (O7).
 * - Timers: a load bit that goes from 0 to 1 sets the counter to its start; the sixteenth of timer B goes on always
 *   (O12).  Timer A gives the key of CSM whether its flag is enabled or not, to all four operators (O17).
 * - A write while busy works like any other (O11).  $28 for channel 3 or 7 and registers that do not exist do nothing
 *   (O19), and so do the test registers (O22).
 * - SSG-EG: if a run ends while the volume is not turned over and the shape repeats, the attack starts from where the
 *   envelope is, not from silence (O18).  It matters only with an attack that Yamaha forbids there.
 * - Key on: the attack starts from the level that is there, not from silence (O6).
 * - After a reset all registers are 0, only L and R are on, the sample is in the middle, and all is silent (O13).
 * - The sum of the operators is limited once, at the end (O4).
 */
#include <math.h>
#include <string.h>
#include "md.h"

#define FM md.fm
enum { SILENT = 0x3ff, SSG_END = 0x200, BUSY = 32 * 6 * MCLK_68K };	/* (61), (120), (99) */
enum { SSG_HOLD = 1, SSG_ALTERNATE = 2, SSG_ATTACK = 4, SSG_ON = 8 };	/* (69) */

/* ---------------------------------------------------------------- tables */

static uint16_t log_sine[256];		/* a quarter of a turn: how far it is under the top, 256 are a half (103) */
static uint16_t power[256];		/* and back: 1024 are to be added */
static uint8_t detune[4][32];		/* by DT and key code (46) */
static uint8_t vibrato[8][8];		/* by PMS and place in a quarter of a turn: change of F for its bit 9 (125) */

static void tables(void)
{
	static const uint8_t most[8] = { 0, 1, 2, 3, 4, 6, 12, 24 };	/* (77) */
	const double turn = 2 * 3.14159265358979323846;

	for (unsigned i = 0; i < 256; i++) {
		log_sine[i] = (uint16_t)lround(-log2(sin((i + 0.5) * turn / 1024)) * 256);
		power[i] = (uint16_t)lround((exp2(i / 256.0) - 1) * 1024);
	}
	for (int i = 0; i < 32; i++) {
		int k = i < 28 ? i : 28;

		/* the whole part (46); some are whole numbers, and shall not be a little less */
		detune[1][i] = (uint8_t)(exp2((k - 4) / 8.0) + 1e-6);
		detune[2][i] = (uint8_t)(exp2((k + 4) / 8.0) + 1e-6);
		detune[3][i] = (uint8_t)(exp2((k + 8) / 8.0) + 1e-6);
	}
	for (unsigned n = 0; n < 8; n++)
		for (unsigned i = 0; i < 8; i++)
			vibrato[n][i] = (uint8_t)lround(most[n] * sin(i / 7.0 * turn / 4));
}

/* ---------------------------------------------------------------- pitch */

/* block and F as they were written give the five bits KC (43) */
static unsigned key_code(unsigned pitch)
{
	unsigned f = pitch >> 7 & 15;		/* the upper four bits of F */

	return pitch >> 11 << 2 | (f >= 8) << 1 | (f > 8 || f == 7);
}

/* what the LFO adds to F now, in halves; each bit of F from 4 to 10 gives its part, cut by itself (125) */
static int bend(unsigned f, unsigned pms)
{
	unsigned at = FM.lfo_step >> 2, most = vibrato[pms][(at & 8 ? 7 - at : at) & 7], sum = 0;

	for (unsigned bit = 4; bit <= 10; bit++)
		if (f >> bit & 1)
			sum += most * 4 >> (10 - bit);
	return at & 16 ? -(int)sum : (int)sum;
}

/* how far the phase goes in one sample (106) */
static uint32_t phase_step(const fm_op_t *o, unsigned pitch, unsigned pms)
{
	unsigned f = pitch & 0x7ff, dt = o->reg[FM_MUL] >> 4, mul = o->reg[FM_MUL] & 15;
	uint32_t step = (((f * 2 + (unsigned)bend(f, pms)) & 0xfff) << (pitch >> 11)) >> 2;
	unsigned by = detune[dt & 3][key_code(pitch)];

	step = (dt & 4 ? step - by : step + by) & 0x1ffff;
	return (mul ? step * mul : step >> 1) & 0xfffff;
}

/* ---------------------------------------------------------------- envelope */

/* the speed of the phase that the envelope is in, 0 to 63 (62, 63); of the release only the upper four of five bits
 * can be set */
static unsigned rate(const fm_op_t *o, unsigned kc)
{
	unsigned r = o->state == FM_RELEASE ? (o->reg[FM_RR] & 15) * 2 + 1 : o->reg[FM_AR + o->state] & 31;

	r = r ? r * 2 + (kc >> (3 - (o->reg[FM_AR] >> 6))) : 0;
	return r < 63 ? r : 63;
}

/* how many steps a rate makes at this tick (113, 114) */
static unsigned steps(unsigned rate)
{
	static const uint8_t from[4] = { 4, 2, 3, 1 };
	unsigned speed = rate >> 2, more = rate & 3, shift = speed < 11 ? 11 - speed : 0, turn;

	if (rate < 2 || FM.ticks & ((1u << shift) - 1))
		return 0;
	turn = FM.ticks >> shift & 7;
	if (rate >= 60)
		return 8;
	if (rate >= 48)		/* one, two or three of four turns are twice as large */
		return 1u << (speed - 12 + (more >= from[turn & 3]));
	if (rate < 8)
		more = rate < 6 ? 0 : 2;
	/* every second turn makes a step; of the four between them one, two or three do */
	return turn & 1 || (turn == 4 ? more & 1 : turn && more & 2);
}

/* on to the next phase, if this one is through (117) */
static void settle(fm_op_t *o)
{
	unsigned sl = o->reg[FM_RR] >> 4;

	if (o->state == FM_ATTACK && !o->level)
		o->state = FM_DECAY;
	if (o->state == FM_DECAY && o->level >= (sl < 15 ? sl : 31) * 32)
		o->state = FM_SUSTAIN;
}

static void attack(fm_op_t *o, unsigned kc)
{
	o->state = FM_ATTACK;
	if (rate(o, kc) >= 62)		/* (116) */
		o->level = 0;
	settle(o);
}

/* SSG-EG: is the volume upside down now? (121) */
static int is_turned(const fm_op_t *o)
{
	unsigned r = o->reg[FM_SSG];

	return r & SSG_ON && o->state != FM_RELEASE && o->turned != !!(r & SSG_ATTACK);
}

static void key(fm_op_t *o, unsigned on, unsigned kc)
{
	if (o->on == on)
		return;
	o->on = (uint8_t)on;
	if (on) {
		o->phase = 0;		/* (118) */
		o->turned = 0;
		attack(o, kc);
	} else {
		if (is_turned(o))	/* go on from what is heard (123) */
			o->level = (SSG_END - o->level) & SILENT;
		o->state = FM_RELEASE;
	}
}

/* SSG-EG, in every sample: what happens at the end of a run (122) */
static void ssg(fm_op_t *o, unsigned kc)
{
	unsigned r = o->reg[FM_SSG];

	if (!(r & SSG_ON) || o->level < SSG_END)
		return;
	if (r & SSG_ALTERNATE && !(r & SSG_HOLD && o->turned))
		o->turned ^= 1;
	if (!(r & (SSG_ALTERNATE | SSG_HOLD)))
		o->phase = 0;
	if (!(r & SSG_HOLD) && (o->state == FM_DECAY || o->state == FM_SUSTAIN))
		attack(o, kc);
	else if (o->state != FM_ATTACK && !is_turned(o))
		o->level = SILENT;
}

static void envelope(fm_op_t *o, unsigned kc)
{
	unsigned r = rate(o, kc), n = steps(r), level = o->level;

	if (o->state == FM_ATTACK) {
		if (r < 62)		/* (115); a rate that becomes 62 on the way stops it (116) */
			level = (unsigned)((int)level + (~(int)level * (int)n >> 4));
	} else if (!(o->reg[FM_SSG] & SSG_ON))
		level += n;
	else if (level < SSG_END)
		level += n * 4;		/* (120) */
	o->level = (uint16_t)(level < SILENT ? level : SILENT);
	settle(o);
}

/* ---------------------------------------------------------------- sound */

/* the attenuation of an operator, all counted in, in steps of 0.09375 dB (60, 79, 121) */
static unsigned attenuation(const fm_op_t *o, unsigned am)
{
	unsigned a = is_turned(o) ? (SSG_END - o->level) & SILENT : o->level;

	a += (o->reg[FM_TL] & 127) * 8u;
	if (o->reg[FM_DR] & 0x80)
		a += am;
	return a < SILENT ? a : SILENT;
}

/* the sine at a phase (1024 are a turn), made smaller: 14 bits with the sign (103) */
static int wave(unsigned phase, unsigned attenuation)
{
	unsigned at = phase & 0x100 ? ~phase & 0xff : phase & 0xff;
	unsigned loss = log_sine[at] + attenuation * 4;
	int v = (int)((1024u + power[~loss & 0xff]) * 4 >> (loss >> 8));

	return phase & 0x200 ? -v : v;
}

/* what changes the phase of S2, S3 and S4, and what is heard (29); bit 0 is S1 */
static const uint8_t wires[8][4] = {
	{ 1, 2, 4, 8 }, { 0, 3, 4, 8 }, { 0, 2, 5, 8 }, { 1, 0, 6, 8 },
	{ 1, 0, 4, 10 }, { 1, 1, 1, 14 }, { 1, 0, 0, 14 }, { 0, 0, 0, 15 }
};

/* the sum of some operators; cut: how many bits each one loses before */
static int sum(const fm_channel_t *c, unsigned which, unsigned cut)
{
	int s = 0;

	for (unsigned i = 0; i < 4; i++)
		if (which >> i & 1)
			s += c->op[i].out >> cut;
	return s;
}

/* one sample of a channel, 9 bits with the sign; tick: the envelopes move */
static int channel_sample(unsigned n, int tick)
{
	static const uint8_t depth[4] = { 7, 3, 1, 0 };		/* of the volume change, by AMS (76) */
	fm_channel_t *c = &FM.channel[n];
	unsigned lfo = FM.lfo_step;
	unsigned am = (lfo < 64 ? 63 - lfo : lfo - 64) * 2 >> depth[c->sides >> 4 & 3];		/* (124) */
	unsigned feedback = c->connect >> 3 & 7;
	const uint8_t *wire = wires[c->connect & 7];
	uint32_t step[4];
	int v;

	for (unsigned i = 0; i < 4; i++) {
		fm_op_t *o = &c->op[i];
		/* in the modes of channel 3 S4 alone has the pitch of the channel (109) */
		unsigned pitch = n == 2 && FM.mode >> 6 && i < 3 ? FM.pitch3[(i + 1) % 3] : c->pitch;
		unsigned kc = key_code(pitch);

		key(o, o->key | (n == 2 && FM.csm && FM.mode >> 6 == 2), kc);	/* (111, 118) */
		ssg(o, kc);
		if (tick)
			envelope(o, kc);
		step[i] = phase_step(o, pitch, c->sides & 7);
	}

	/* The chip calculates S1, S3, S2, S4, and what comes out of one can be used two places later (105).  So S3
	 * takes what S1 and S2 gave in the sample before, S4 takes the same of S2, all others are of this sample.  In
	 * the order S3, S1, S4, S2 each finds the right one in "out". */
	for (unsigned k = 0; k < 4; k++) {
		static const uint8_t order[4] = { 2, 0, 3, 1 };
		unsigned i = order[k];
		fm_op_t *o = &c->op[i];
		int by = i ? sum(c, wire[i - 1], 0) >> 1 :
			feedback ? (o->out + c->before) >> (10 - feedback) : 0;		/* (104) */

		if (!i)
			c->before = o->out;
		o->out = (int16_t)wave((o->phase >> 10) + (unsigned)by, attenuation(o, am));
	}
	for (unsigned i = 0; i < 4; i++)
		c->op[i].phase = (c->op[i].phase + step[i]) & 0xfffff;

	v = sum(c, wire[3], 5);		/* cut to 9 bits, added, limited (129) */
	return v < -256 ? -256 : v > 255 ? 255 : v;
}

/* what goes on behind the channels: the LFO and the timers */
static void lfo(void)
{
	static const uint8_t samples[8] = { 109, 78, 72, 68, 63, 45, 9, 6 };	/* for one of 128 steps (72) */

	if (!(FM.lfo & 8))
		FM.lfo_count = FM.lfo_step = 0;
	else if (++FM.lfo_count >= samples[FM.lfo & 7]) {
		FM.lfo_count = 0;
		FM.lfo_step = (FM.lfo_step + 1) & 127;
	}
}

static void timers(void)
{
	FM.csm = 0;
	if (FM.mode & 1 && ++FM.a_count > 0x3ff) {		/* (127) */
		FM.a_count = FM.a;
		FM.csm = 1;
		if (FM.mode & 4)
			FM.flags |= 1;
	}
	FM.sixteenth = (FM.sixteenth + 1) & 15;
	if (FM.mode & 2 && !FM.sixteenth && ++FM.b_count > 0xff) {
		FM.b_count = FM.b;
		if (FM.mode & 8)
			FM.flags |= 2;
	}
}

void fm_sample(int32_t out[2])
{
	int tick = FM.third == 0;

	out[0] = out[1] = 0;
	for (unsigned n = 0; n < 6; n++) {
		int v = channel_sample(n, tick);

		if (n == 5 && FM.dac_on & 0x80)
			v = (FM.dac - 0x80) * 2;	/* (126) */
		v *= 32;				/* 9 bits to the 14 that md.h asks for */
		if (FM.channel[n].sides & 0x80)
			out[0] += v;
		if (FM.channel[n].sides & 0x40)
			out[1] += v;
	}
	lfo();
	timers();
	if (++FM.third == 3) {		/* (112) */
		FM.third = 0;
		FM.ticks++;
	}
	if (md_past(md.sound_clock, FM.busy))
		FM.busy = md.sound_clock;	/* so that it never gets old: md.h */
}

/* ---------------------------------------------------------------- registers */

static void write_mode(unsigned v)
{
	if (v & 1 && !(FM.mode & 1))
		FM.a_count = FM.a;
	if (v & 2 && !(FM.mode & 2))
		FM.b_count = FM.b;
	FM.flags &= (uint8_t)~(v >> 4 & 3);		/* (87) */
	FM.mode = (uint8_t)v;
}

/* $21 to $2C, in the lower half only */
static void write_global(unsigned r, uint8_t v)
{
	switch (r) {
	case 0x22:
		FM.lfo = v;
		break;
	case 0x24:
		FM.a = (uint16_t)((FM.a & 3) | v << 2);
		break;
	case 0x25:
		FM.a = (uint16_t)((FM.a & 0x3fc) | (v & 3));
		break;
	case 0x26:
		FM.b = v;
		break;
	case 0x27:
		write_mode(v);
		break;
	case 0x28:
		if ((v & 3) != 3)
			for (unsigned i = 0; i < 4; i++)
				FM.channel[(v & 4 ? 3 : 0) + (v & 3)].op[i].key = v >> (4 + i) & 1;
		break;
	case 0x2a:
		FM.dac = v;
		break;
	case 0x2b:
		FM.dac_on = v;
		break;
	}
}

static void write_register(unsigned r, uint8_t v)
{
	static const uint8_t column[4] = { 0, 2, 1, 3 };	/* S1, S3, S2, S4 (101) */
	unsigned half = r >> 8, n = r & 3;
	fm_channel_t *c = &FM.channel[half * 3 + n];

	r &= 0xff;
	if (r < 0x30) {
		if (!half)
			write_global(r, v);
		return;
	}
	if (n == 3)
		return;
	if (r < 0xa0) {
		c->op[column[r >> 2 & 3]].reg[(r >> 4) - 3] = v;
		return;
	}
	switch (r & 0xfc) {
	case 0xa0:			/* (108) */
		c->pitch = (uint16_t)((FM.held & 0x3f) << 8 | v);
		break;
	case 0xa4:
		FM.held = v;
		break;
	case 0xa8:
		if (!half)
			FM.pitch3[n] = (uint16_t)((FM.held3 & 0x3f) << 8 | v);
		break;
	case 0xac:
		if (!half)
			FM.held3 = v;
		break;
	case 0xb0:
		c->connect = v;
		break;
	case 0xb4:
		c->sides = v;
		break;
	}
}

void fm_write(unsigned port, uint8_t v, uint32_t now)
{
	if (!(port & 1)) {
		FM.address = (uint16_t)((port & 2) << 7 | v);
		return;
	}
	write_register(FM.address, v);		/* both data ports are the same (98) */
	FM.busy = now + BUSY;
}

uint8_t fm_read(unsigned port, uint32_t now)
{
	(void)port;
	return FM.flags | (md_past(now, FM.busy) ? 0 : 0x80);
}

/* until when it stays so: a flag comes with the sample in which its timer runs over, "busy" goes in between */
uint32_t fm_same(uint32_t now)
{
	unsigned n = 0x8000, k;			/* samples; about half a second is far enough */
	uint32_t until;

	if ((FM.mode & 5) == 5 && !(FM.flags & 1))
		n = 0x400u - FM.a_count;
	k = 16u - FM.sixteenth + 16 * (0xffu - FM.b_count);
	if ((FM.mode & 10) == 10 && !(FM.flags & 2) && k < n)
		n = k;
	until = md.sound_clock + n * MCLK_FM;
	return !md_past(now, FM.busy) && md_past(until, FM.busy) ? FM.busy : until;
}

void fm_power(void)
{
	if (!power[1])
		tables();
	memset(&FM, 0, sizeof(FM));
	FM.dac = 0x80;			/* the middle: no click when a game switches the samples on (O13) */
	FM.busy = md.sound_clock;
	for (unsigned n = 0; n < 6; n++) {
		FM.channel[n].sides = 0xc0;
		for (unsigned i = 0; i < 4; i++) {
			FM.channel[n].op[i].state = FM_RELEASE;
			FM.channel[n].op[i].level = SILENT;
		}
	}
}
