/* SPDX-License-Identifier: MIT
 *
 * dsp.c: the chip that makes the sound: eight voices of packed samples or noise, envelopes, echo.
 *
 * Source: Fullsnes, the pages "SNES APU DSP ..." (block diagram, BRR samples, pitch, envelope, volume, control
 * and echo registers) and "Low Level Timings".  No source of an emulator was read for it.
 *
 * The chip spreads its work over the 32 cycles of a sample.  Here a voice is done in one go when its volume
 * is read (voice n in cycle 3n), the echo at the cycles where its memory is read and written, and KON and KOFF
 * in the last cycle of every other sample.
 */
#include <math.h>
#include <string.h>
#include "snes.h"

enum { RELEASE, ATTACK, DECAY, SUSTAIN };
enum { VOLL, VOLR, PITCHL, PITCHH, SRCN, ADSR1, ADSR2, GAIN, ENVX, OUTX };	/* of a voice */
enum { MVOLL = 0x0c, EVOLL = 0x2c, KON = 0x4c, KOFF = 0x5c, FLG = 0x6c, ENDX = 0x7c,
       EFB = 0x0d, PMON = 0x2d, NON = 0x3d, EON = 0x4d, DIR = 0x5d, ESA = 0x6d, EDL = 0x7d, FIR = 0x0f };

static int clamp16(int v) { return v > 32767 ? 32767 : v < -32768 ? -32768 : v; }
static int sext15(int v) { return (int16_t)(uint16_t)((unsigned)v << 1) >> 1; }

/* The chip mixes four samples by 512 numbers it holds.  The description prints them; here they are made by a
 * sum of cosines of our own that gives each of them exactly (found by linear programming). */
static int16_t weight[512];
static void make_weights(void)
{
	static const double k[12] = { 511.9989, 648.0048, 140.2209, 4.6244, -0.0049, -0.1663,
				      0.0626, -0.0627, -0.0109, -0.0214, 0.0110, -0.0150 };

	for (int i = 0; i < 512; i++) {
		double t = 0.5;

		for (int j = 0; j < 12; j++)
			t += k[j] * cos(3.14159265358979323846 * j * (511.5 - i) / 512);
		weight[i] = (int16_t)floor(t);
	}
}

/* rates: "1, 3 or 5 shifted"; how many samples from one step to the next */
static const uint16_t every[32] = {
	0, 2048, 1536, 1280, 1024, 768, 640, 512, 384, 320, 256, 192, 160, 128, 96, 80,
	64, 48, 40, 32, 24, 20, 16, 12, 10, 8, 6, 5, 4, 3, 2, 1
};
static int due(int rate, unsigned tick) { return rate && tick % every[rate] == 0; }

static unsigned word(unsigned a)
{
	return sn.apu.ram[a & 0xffff] | (unsigned)sn.apu.ram[(a + 1) & 0xffff] << 8;
}

#ifndef SAMPLE				/* a byte of a sample, or of the echo; sound.c may have to look further */
#define SAMPLE(A) sn.apu.ram[(A) & 0xffff]
#endif
/* where a sample begins (0) or goes on when it is over (2) */
static uint16_t begins_at(int n, unsigned which)
{
	unsigned a = sn.dsp.reg[DIR] * 256u + sn.dsp.reg[n * 16 + SRCN] * 4u + which;

	return (uint16_t)(SAMPLE(a) | SAMPLE(a + 1) << 8);
}

/* ---------------------------------------------------------------- a voice */

/* the next four samples */
static void decode(voice_t *v, int n)
{
	int head = SAMPLE(v->block), shift = head >> 4;
	unsigned two;

	if (!v->part && head & 1) {			/* the last block of the sample begins */
		sn.dsp.reg[ENDX] |= (uint8_t)(1 << n);
		if (!(head & 2)) {
			v->phase = RELEASE;
			v->level = 0;
		}
	}
	two = (unsigned)SAMPLE(v->block + 1 + v->part * 2) << 8 | SAMPLE(v->block + 2 + v->part * 2);
	memmove(v->s, v->s + 4, 4 * sizeof(v->s[0]));
	for (int i = 0; i < 4; i++) {
		int old = v->s[3 + i], older = v->s[2 + i];
		int s = (int)(two >> (12 - 4 * i) & 15);

		s = (s ^ 8) - 8;
		s = shift > 12 ? (s >> 3) * 2048 : s * (1 << shift) >> 1;
		switch (head >> 2 & 3) {
		case 1: s += old + (-old >> 4); break;
		case 2: s += old * 2 + (old * -3 >> 5) - older + (older >> 4); break;
		case 3: s += old * 2 + (old * -13 >> 6) - older + (older * 3 >> 4); break;
		}
		v->s[4 + i] = (int16_t)sext15(clamp16(s));
	}
	if (++v->part == 4) {
		v->part = 0;
		v->block = (uint16_t)(v->block + 9);
		if (head & 1)
			v->block = begins_at(n, 2);
	}
}

/* between four samples: 15 bits */
static int between(const voice_t *v)
{
	const int16_t *s = &v->s[v->at >> 12];
	int i = v->at >> 4 & 255, t;

	t = (weight[255 - i] * s[0] >> 10) + (weight[511 - i] * s[1] >> 10) + (weight[256 + i] * s[2] >> 10);
	t = (int16_t)t;					/* here it can turn over, at the last one not */
	return clamp16(t + (weight[i] * s[3] >> 10)) >> 1;
}

static void envelope(voice_t *v, const uint8_t *r, unsigned tick)
{
	int level = v->level, rate, step, gain = r[GAIN], slow = -(((level - 1) >> 8) + 1);

	if (v->phase == RELEASE) {
		v->level = (int16_t)(level > 8 ? level - 8 : 0);
		return;
	}
	if (r[ADSR1] & 0x80) {
		switch (v->phase) {
		case ATTACK:
			rate = (r[ADSR1] & 15) * 2 + 1;
			step = rate == 31 ? 1024 : 32;
			break;
		case DECAY: rate = (r[ADSR1] >> 4 & 7) * 2 + 16; step = slow; break;
		default: rate = r[ADSR2] & 31; step = slow; break;
		}
	} else if (gain & 0x80) {
		rate = gain & 31;
		switch (gain >> 5 & 3) {
		case 0: step = -32; break;
		case 1: step = slow; break;
		case 2: step = 32; break;
		default: step = v->bent < 0x600 ? 32 : 8; break;
		}
	} else {
		rate = 31;
		step = gain * 16 - level;
	}
	if (due(rate, tick)) {
		level += step;
		v->bent = (int16_t)(level & 0x7ff);
		level = level < 0 ? 0 : level > 0x7ff ? 0x7ff : level;
	}
	/* the phases go on while GAIN rules, but then the border is read from the wrong register */
	if (v->phase == ATTACK && level >= 0x7e0)
		v->phase = DECAY;
	else if (v->phase == DECAY && level <= (((r[ADSR1] & 0x80 ? r[ADSR2] : gain) >> 5) + 1) * 0x100)
		v->phase = SUSTAIN;
	v->level = (int16_t)level;
}

static void voice(int n)
{
	voice_t *v = &sn.dsp.v[n];
	uint8_t *r = &sn.dsp.reg[n * 16], bit = (uint8_t)(1 << n);
	int out = 0, step;

	if (sn.dsp.reg[FLG] & 0x80) {
		v->phase = RELEASE;
		v->level = 0;
	}
	if (v->start) {					/* five samples without sound */
		v->start--;
		if (v->start == 4) {
			v->block = begins_at(n, 0);
			v->part = 0;
			v->at = 0;
		} else if (v->start < 2)
			decode(v, n);
		v->out = 0;
	} else {
		out = sn.dsp.reg[NON] & bit ? sn.dsp.noise : between(v);
		out = out * v->level >> 11;
		v->out = (int16_t)out;
		envelope(v, r, sn.dsp.tick);
		step = (r[PITCHH] & 0x3f) << 8 | r[PITCHL];
		if (n && sn.dsp.reg[PMON] & bit)
			step = step * ((sn.dsp.v[n - 1].out >> 4) + 0x400) >> 10;
		if (step > 0x3fff)			/* four samples are the most */
			step = 0x3fff;
		step += v->at;
		if (step >= 0x4000)
			decode(v, n);
		v->at = step & 0x3fff;
	}
	r[ENVX] = (uint8_t)(v->level >> 4);
	r[OUTX] = (uint8_t)(out >> 7);
	for (int k = 0; k < 2; k++) {
		int t = out * (int8_t)r[VOLL + k] >> 6;

		sn.dsp.sum[k] = clamp16(sn.dsp.sum[k] + t);
		if (sn.dsp.reg[EON] & bit)
			sn.dsp.echo[k] = clamp16(sn.dsp.echo[k] + t);
	}
}

/* ---------------------------------------------------------------- all voices together */

static unsigned echo_place(int k) { return sn.dsp.esa * 256u + sn.dsp.echo_at * 4u + (unsigned)k * 2; }

static void echo_read(int k)
{
	unsigned a = echo_place(k);
	int t = 0;

	sn.dsp.fir[k][sn.dsp.fir_at] = (int16_t)((int16_t)(SAMPLE(a) | SAMPLE(a + 1) << 8) >> 1);
	for (int i = 0; i < 8; i++) {			/* the oldest first */
		int p = sn.dsp.fir[k][(sn.dsp.fir_at + 1 + i) & 7] * (int8_t)sn.dsp.reg[FIR + 16 * i] >> 6;

		t = i < 7 ? (int16_t)(t + p) : clamp16(t + p);
	}
	sn.dsp.heard[k] = t & ~1;
}
static void echo_write(int k)
{
	unsigned a = echo_place(k);
	int t = clamp16(sn.dsp.echo[k] + (int16_t)(sn.dsp.heard[k] * (int8_t)sn.dsp.reg[EFB] >> 7)) & ~1;

	if (!(sn.dsp.reg[FLG] & 0x20)) {
		sn.apu.ram[a & 0xffff] = (uint8_t)t;
		sn.apu.ram[(a + 1) & 0xffff] = (uint8_t)(t >> 8);
	}
	sn.dsp.echo[k] = 0;
}
static void mix(int k)
{
	int t = (int16_t)(sn.dsp.sum[k] * (int8_t)sn.dsp.reg[MVOLL + 16 * k] >> 7);

	t = clamp16(t + (int16_t)(sn.dsp.heard[k] * (int8_t)sn.dsp.reg[EVOLL + 16 * k] >> 7));
	if (sn.dsp.reg[FLG] & 0x40)
		t = 0;
	sn.dsp.sum[k] = 0;
	if (!k)					/* a picture can end here, and a state be saved */
		sn.dsp.half_out = (int16_t)t;
	else if (snes_sounds < SOUND_MOST) {
		snes_sound[snes_sounds][0] = sn.dsp.half_out;
		snes_sound[snes_sounds++][1] = (int16_t)t;
	}
}
/* KON and KOFF are looked at in every other sample */
static void keys(void)
{
	for (int i = 0; i < 8; i++) {
		voice_t *v = &sn.dsp.v[i];

		if (sn.dsp.reg[KOFF] & 1 << i)
			v->phase = RELEASE;
		if (sn.dsp.kon & 1 << i) {
			v->start = 5;
			v->phase = ATTACK;
			v->level = v->bent = 0;
			sn.dsp.reg[ENDX] &= (uint8_t)~(1 << i);
		}
	}
	sn.dsp.kon = 0;
}
static int next_noise(int noise) { return sext15((noise >> 1 & 0x3fff) | ((noise ^ noise >> 1) & 1) << 14); }
static void last_cycle(void)
{
	if (sn.dsp.half ^= 1)
		keys();
	sn.dsp.tick = (uint16_t)((sn.dsp.tick + 1) % 30720);	/* all the rates fit into it */
	if (due(sn.dsp.reg[FLG] & 31, sn.dsp.tick))
		sn.dsp.noise = (int16_t)next_noise(sn.dsp.noise);
}
static void echo_next(void)
{
	if (!sn.dsp.echo_at)			/* a new length waits until the buffer begins again */
		sn.dsp.echo_size = (uint16_t)((sn.dsp.reg[EDL] & 15) << 9);
	if (++sn.dsp.echo_at >= sn.dsp.echo_size)
		sn.dsp.echo_at = 0;
	sn.dsp.esa = sn.dsp.reg[ESA];
}

/* one of the 32 cycles of a sample */
static void dsp_at(unsigned t)
{
	if (t < 24 && t % 3 == 0)
		voice((int)(t / 3));
	else
		switch (t) {
		case 23: echo_read(0); break;
		case 25: echo_read(1); break;
		case 28: mix(0); break;
		case 29: mix(1); break;
		case 30: echo_write(0); break;
		case 31:
			echo_write(1);
			echo_next();
			sn.dsp.fir_at = (sn.dsp.fir_at + 1) & 7;
			last_cycle();
			break;
		}
}
void dsp_cycle(void) { dsp_at(sn.apu.clock & 31); }

uint8_t dsp_read(unsigned reg) { return sn.dsp.reg[reg]; }
void dsp_write(unsigned reg, uint8_t v)
{
	if (reg == ENDX)
		v = 0;
	if (reg == KON)
		sn.dsp.kon = v;
	sn.dsp.reg[reg] = v;
}
void dsp_power(void)
{
	memset(&sn.dsp, 0, sizeof(sn.dsp));
	if (!weight[511])
		make_weights();
	sn.dsp.reg[FLG] = 0xe0;
	sn.dsp.reg[ENDX] = 0xff;
	sn.dsp.noise = -0x4000;
}
