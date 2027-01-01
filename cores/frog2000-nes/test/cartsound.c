/* SPDX-License-Identifier: MIT
 *
 * cartsound.c: checks the sound chips of ../cartsound.c.
 * - VRC6, MMC5, Sunsoft 5B and Namco 163 against a slow version of each, which is written here anew from the facts and
 *   goes clock by clock: thousands of random writes with pieces of random length between them, each sum compared.
 * - VRC7 against sines in floating point: pitch, volume, one operator bending the other, all 15 instruments against the
 *   same numbers as an instrument of one's own, envelopes, tremolo, vibrato, feedback.
 * - Facts with a number: lengths of waves, duty, the shapes of the envelopes, steps of volume, loudness against a
 *   pulse of the console.
 * - One long call gives the same sum and the same state as many short ones; any bytes as a state do no harm.
 * Returns 1 if anything is wrong.  cartsound_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O1 -Wall -Wextra -o cartsound cartsound.c -lm && ./cartsound
 *
 * Written from facts/cartridges.md S0 - S5 and facts/apu.md.  No source of an emulator was read for it.
 */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../cartsound.c"

nes_t nes;
cart_t cart;
#define PI 3.14159265358979323846

static unsigned checks, wrong;
static void check(bool good, const char *what, double is, double should)
{
	checks++;
	if (!good && wrong++ < 40)
		printf("WRONG: %s: %g, should be %g\n", what, is, should);
}
static void equal(const char *what, int32_t is, int32_t should) { check(is == should, what, is, should); }
static void near(const char *what, double is, double should, double most)
{
	check(fabs(is - should) <= most, what, is, should);
}
static uint32_t seed = 1;
static uint32_t chance(uint32_t n)
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed % n;
}
static void power(void) { memset(&nes.board, 0, sizeof nes.board); }

/* ---- VRC6, slow: S1.2 - S1.6 ---- */
typedef struct { unsigned reg[12], divider[3], step[2], adds, sum; } slow6_t;
static slow6_t s6;
static void slow6_write(unsigned reg, unsigned v)
{
	s6.reg[reg] = v;
	for (unsigned i = 0; i < 2; i++)
		if (!(s6.reg[4 * i + 2] & 0x80))
			s6.step[i] = 15;
	if (!(s6.reg[10] & 0x80))
		s6.adds = s6.sum = 0;
}
static int32_t slow6_clock(void)
{
	unsigned level = s6.reg[10] & 0x80 ? s6.sum >> 3 : 0;

	for (unsigned i = 0; i < 2; i++) {
		unsigned r = s6.reg[4 * i];

		if (s6.reg[4 * i + 2] & 0x80 && (r & 0x80 || s6.step[i] <= (r >> 4 & 7)))
			level += r & 15;
	}
	for (unsigned i = 0; i < 3 && !(s6.reg[3] & 1); i++) {
		unsigned period = (s6.reg[4 * i + 2] & 15) << 8 | s6.reg[4 * i + 1];

		if (s6.divider[i]) {
			s6.divider[i]--;
			continue;
		}
		s6.divider[i] = s6.reg[3] & 4 ? period >> 8 : s6.reg[3] & 2 ? period >> 4 : period;
		if (!(s6.reg[4 * i + 2] & 0x80))
			continue;
		if (i < 2) {
			s6.step[i] = (s6.step[i] - 1) & 15;
		} else if (++s6.adds == 14) {
			s6.adds = s6.sum = 0;
		} else if (!(s6.adds & 1)) {
			s6.sum = (s6.sum + (s6.reg[8] & 63)) & 255;
		}
	}
	return -(int32_t)(level * 1000 / 15);
}
static void test_vrc6(void)
{
	static const int saw[14] = { 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6 };

	power();
	memset(&s6, 0, sizeof s6);
	s6.step[0] = s6.step[1] = 15;
	for (unsigned i = 0; i < 20000; i++) {
		unsigned reg = chance(11), v = chance(256), n = 1 + chance(chance(4) ? 60 : 2000);
		int32_t sum = 0;

		if (reg == 7 || (reg == 3 && chance(3)))
			v = 0;
		if ((reg & 3) == 2)
			v = (chance(4) ? 0x80 : 0) | (chance(4) ? 0 : v & 15);
		if (reg == 7)
			continue;
		vrc6_sound_write(reg, (uint8_t)v);
		slow6_write(reg, v);
		for (unsigned k = 0; k < n; k++)
			sum += slow6_clock();
		equal("VRC6 against the slow one", vrc6_sound(n), sum);
	}
	power();
	vrc6_sound_write(0, 0x2f);			/* duty 2: 3 of 16, volume 15 */
	vrc6_sound_write(1, 9);
	vrc6_sound_write(2, 0x80);
	vrc6_sound(1 + 12 * 10);			/* the divider is at 0 at first */
	equal("VRC6: silent for 13 steps", vrc6_sound(0), 0);
	equal("VRC6: then 3 of 16 as loud as a pulse of the console, upside down", vrc6_sound(30), -30000);
	equal("VRC6: a wave is 16 x (t + 1)", vrc6_sound(130), 0);
	power();
	vrc6_sound_write(8, 8);				/* the example of S1.4 */
	vrc6_sound_write(9, 99);
	vrc6_sound_write(10, 0x80);
	vrc6_sound(1);
	for (unsigned i = 1; i < 30; i++)
		equal("VRC6: the steps of the saw", vrc6_sound(100), -(saw[i % 14] * 1000 / 15) * 100);
}

/* ---- MMC5, slow: S4, facts/apu.md 3, 5, 6 ---- */
static const uint8_t lengths5[32] = { 10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
	12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30 };
typedef struct {
	unsigned reg[8], on, wait[2], step[2], length[2], start[2], level[2], divider[2], mode, flag, dac, time;
} slow5_t;
static slow5_t s5;
static void slow5_dac(unsigned v)
{
	if (v)
		s5.dac = v;
	else
		s5.flag = 1;
}
static void slow5_write(unsigned reg, unsigned v)
{
	if (reg < 8)
		s5.reg[reg] = v;
	if (reg == 3 || reg == 7) {
		if (s5.on >> (reg >> 2) & 1)
			s5.length[reg >> 2] = lengths5[v >> 3];
		s5.start[reg >> 2] = 1;
		s5.step[reg >> 2] = 0;
	}
	if (reg == 0x10)
		s5.mode = v;
	if (reg == 0x11 && !(s5.mode & 1))
		slow5_dac(v);
	if (reg == 0x15)
		s5.on = v;
	for (unsigned i = 0; i < 2; i++)
		if (!(s5.on >> i & 1))
			s5.length[i] = 0;
}
static int32_t slow5_clock(void)
{
	static const char *const duty[4] = { "01000000", "01100000", "01111000", "10011111" };
	int32_t level = (int32_t)s5.dac * 30;

	for (unsigned i = 0; i < 2; i++) {
		unsigned r = s5.reg[4 * i], period = (s5.reg[4 * i + 3] & 7) << 8 | s5.reg[4 * i + 2];

		if (s5.length[i] && duty[r >> 6][s5.step[i]] == '1')
			level += (int32_t)(r & 16 ? r & 15 : s5.level[i]) * 1000 / 15;
		if (s5.wait[i]) {
			s5.wait[i]--;
		} else {
			s5.wait[i] = (period + 1) * 2 - 1;
			s5.step[i] = (s5.step[i] + 1) % 8;
		}
	}
	if (++s5.time == 7424) {
		s5.time = 0;
		for (unsigned i = 0; i < 2; i++) {
			unsigned r = s5.reg[4 * i];

			if (s5.start[i]) {
				s5.start[i] = 0;
				s5.level[i] = 15;
				s5.divider[i] = r & 15;
			} else if (s5.divider[i]) {
				s5.divider[i]--;
			} else {
				s5.divider[i] = r & 15;
				if (s5.level[i])
					s5.level[i]--;
				else if (r & 32)
					s5.level[i] = 15;
			}
			if (s5.length[i] && !(r & 32))
				s5.length[i]--;
		}
	}
	return -level;
}
static void test_mmc5(void)
{
	unsigned resting = 0;
	bool rests;

	power();
	memset(&s5, 0, sizeof s5);
	mmc5_sound_write(0x15, 3);
	slow5_write(0x15, 3);
	for (unsigned i = 0; i < 6000; i++) {
		static const uint8_t regs[16] = { 0, 1, 2, 3, 4, 5, 6, 7, 0, 2, 3, 4, 6, 7, 0x10, 0x11 };
		unsigned reg = chance(50) ? regs[chance(16)] : 0x15, v = chance(256);
		unsigned n = 1 + chance(chance(4) ? 100 : 30000);
		int32_t sum = 0;

		if (reg == 0x15 && chance(3))
			v |= 3;
		mmc5_sound_write(reg, (uint8_t)v);
		slow5_write(reg, v);
		if (chance(8) == 0) {
			v = chance(3) ? chance(256) : 0;
			mmc5_sound_seen((uint8_t)v);
			if (s5.mode & 1)
				slow5_dac(v);
		}
		if (chance(60) == 0) {				/* as most games leave it: the converter never comes back to 0 */
			power();
			memset(&s5, 0, sizeof s5);
		}
		rests = mmc5_sound_rests();
		equal("MMC5: does it rest?", rests, !s5.length[0] && !s5.length[1] && !s5.dac);
		resting += rests;
		for (unsigned k = 0; k < n; k++)
			sum += slow5_clock();
		equal("MMC5 against the slow one", mmc5_sound(n), sum);
		equal("MMC5: 5015", mmc5_sound_read(0x15), (s5.length[0] ? 1 : 0) + (s5.length[1] ? 2 : 0));
		equal("MMC5: its interrupt", mmc5_sound_irq(), s5.flag && s5.mode & 0x80);
		if (chance(4) == 0) {
			equal("MMC5: 5010", mmc5_sound_read(0x10), s5.flag ? 0x80 : 0);
			s5.flag = 0;
			equal("MMC5: reading withdraws", mmc5_sound_irq(), 0);
		}
	}
	equal("MMC5: it rested often enough to say so", resting > 100, 1);
	nes.cpu.bus = 0x77;
	equal("MMC5: nobody answers at 5011", mmc5_sound_read(0x11), 0x77);
	power();
	mmc5_sound_write(0x15, 1);
	mmc5_sound_write(0, 0xbf);			/* a square wave, volume 15 */
	mmc5_sound_write(2, 4);				/* S4.2: below 8, and it can be heard */
	mmc5_sound_write(3, 0);
	equal("MMC5: half of the time as loud as a pulse of the console, upside down", mmc5_sound(8000), -4000000);
	for (unsigned i = 0; i < 32; i++) {			/* S4.3: each length, in steps of S4.2 */
		unsigned n = 0;

		power();
		mmc5_sound_write(0x15, 2);
		mmc5_sound_write(7, (uint8_t)(i << 3));
		for (; mmc5_sound_read(0x15) && n < 300; n++)
			mmc5_sound(7424);
		equal("MMC5: a length", (int32_t)n, lengths5[i]);
	}
	/* S4.2: an envelope that repeats: 15, 15 to 0, 15 to 0 */
	power();
	mmc5_sound_write(0x15, 1);
	mmc5_sound_write(0, 0xa0);
	mmc5_sound_write(2, 15);				/* 2 x 16 x 8 clocks are a wave, and 29 of them 7424 */
	mmc5_sound_write(3, 0);
	for (unsigned n = 0; n < 50; n++)
		equal("MMC5: the envelope", mmc5_sound(7424),
			n ? -(int32_t)((16 - n % 16) % 16 * 1000 / 15 * 3712) : 0);
	power();
	mmc5_sound_write(0x11, 127);
	near("MMC5: its converter against that of the console (facts/apu.md 15)", mmc5_sound(1), -3840, 40);
}

/* ---- Sunsoft 5B, slow: S3 ---- */
typedef struct { unsigned reg[16], at, clock, tone[3], high[3], noise, noise_time, step, time; } slow5b_t;
static slow5b_t sb;
static const char *const shapes[16] = { "\\00", "\\00", "\\00", "\\00", "/00", "/00", "/00", "/00",	/* S3.5 */
	"\\\\\\", "\\00", "\\/\\", "\\11", "///", "/11", "/\\/", "/00" };
static unsigned slow_ramp(unsigned shape, unsigned step)	/* step: since the last write to register 13 */
{
	char c = shapes[shape][step < 64 ? step / 32 : 1 + (step / 32 + 1) % 2];

	return c == '0' ? 0 : c == '1' ? 31 : c == '/' ? step % 32 : 31 - step % 32;
}
static double slow_level(unsigned n)
{
	return n < 2 ? 0 : floor(2435 * pow(10, -1.505149978 * (31 - (double)n) / 20) + 0.5);
}
static void slow5b_write(unsigned reg, unsigned v)
{
	if (!reg)
		sb.at = v;
	else if (sb.at < 16)
		sb.reg[sb.at] = v;
	if (reg && sb.at == 13)
		sb.step = sb.time = 0;
}
static int32_t slow5b_clock(void)
{
	double level = 0;

	for (unsigned i = 0; i < 3; i++) {
		unsigned v = sb.reg[8 + i], off = sb.reg[7] >> i;

		if ((sb.high[i] || off & 1) && (sb.noise & 1 || off & 8))
			level += slow_level(v & 16 ? slow_ramp(sb.reg[13] & 15, sb.step) : 2 * (v & 15) + 1);
	}
	if (++sb.clock % 16 == 0) {
		for (unsigned i = 0; i < 3; i++) {
			unsigned period = (sb.reg[2 * i + 1] & 15) << 8 | sb.reg[2 * i];

			if (++sb.tone[i] >= (period ? period : 1))
				sb.tone[i] = 0, sb.high[i] ^= 1;
		}
		if (sb.clock % 32 == 0 && ++sb.noise_time >= (sb.reg[6] & 31 ? sb.reg[6] & 31 : 1)) {
			sb.noise_time = 0;
			sb.noise = (sb.noise << 1 & 0x1ffff) | ((sb.noise >> 16 ^ sb.noise >> 13) & 1);
		}
		if (++sb.time >= (sb.reg[12] << 8 | sb.reg[11] ? sb.reg[12] << 8 | sb.reg[11] : 1)) {
			sb.time = 0;
			if (++sb.step == 128)
				sb.step = 64;
		}
	}
	return (int32_t)level;
}
static void test_5b(void)
{
	unsigned long n = 0;
	uint32_t first;

	power();
	memset(&sb, 0, sizeof sb);
	sb.noise = 0x1ffff;
	for (unsigned i = 0; i < 12000; i++) {
		unsigned reg = chance(3) ? 1 : 0, v = reg ? chance(256) : chance(14);
		unsigned k = 1 + chance(chance(4) ? 200 : 5000);
		int32_t sum = 0;

		if (reg && (sb.at == 1 || sb.at == 3 || sb.at == 5 || sb.at == 12) && chance(8))
			v = 0;
		if (!reg && !chance(20))
			v |= 16 << chance(4);
		sunsoft5b_write(reg, (uint8_t)v);
		slow5b_write(reg, v);
		while (k--)
			sum += slow5b_clock(), n++;
		equal("5B against the slow one", sunsoft5b_sound((unsigned)n), sum);
		n = 0;
	}
	power();
	equal("5B: all at 0 is silence", sunsoft5b_sound(1000), 0);
	power();
	sunsoft5b_write(0, 7);
	sunsoft5b_write(1, 0x3e);			/* only tone A */
	sunsoft5b_write(0, 8);
	sunsoft5b_write(1, 12);
	sunsoft5b_write(0, 0);
	sunsoft5b_write(1, 5);
	sunsoft5b_sound(80);				/* S3.3: 16 x period */
	near("5B: volume 12 against a pulse of the console", 20 * log10(sunsoft5b_sound(80) / 80.0 / 1000), -1.3, 0.02);
	equal("5B: the other half of the wave", sunsoft5b_sound(80), 0);
	first = ((sunsoft5b_t *)nes.board.sound)->noise;
	sunsoft5b_write(0, 6);
	sunsoft5b_write(1, 0);
	do
		sunsoft5b_sound(32), n++;
	while (((sunsoft5b_t *)nes.board.sound)->noise != first && n < 200000);
	equal("5B: the noise is 2^17 - 1 steps long", (int32_t)n, 131071);
}

/* ---- Namco 163, slow: S2 ---- */
static uint8_t ram[128];
static unsigned n_at, n_time, n_turn;
static int32_t n_level;
static void slow163_clock(int32_t *sum, int weight)
{
	*sum += n_level * weight;
	if (++n_time == 15) {				/* the next channel: 8 first, then down */
		unsigned channels = (ram[127] >> 4 & 7) + 1;
		uint8_t *r;
		uint64_t phase;
		unsigned sample;

		n_time = 0;
		n_turn = n_turn + 1 >= channels ? 0 : n_turn + 1;
		r = ram + 0x40 + 8 * (7 - n_turn);
		phase = r[1] + r[3] * 256u + r[5] * 65536u;
		phase += r[0] + r[2] * 256u + (r[4] & 3) * 65536u;
		phase %= (256 - 4 * (r[4] >> 2)) * 65536u;
		r[1] = (uint8_t)phase;
		r[3] = (uint8_t)(phase / 256);
		r[5] = (uint8_t)(phase / 65536);
		sample = (unsigned)(phase / 65536 + r[6]) % 256;
		n_level = ((sample % 2 ? ram[sample / 2] >> 4 : ram[sample / 2] & 15) - 8) * (r[7] & 15);
	}
}
static void test_n163(void)
{
	static const int weight[6] = { 26, 26, 0, 18, 30, 38 };
	/* S2.11 */
	static const double loud[6][2] = { { 11, 19.5 }, { 11, 19.5 }, { 0, 0 }, { 11, 13 }, { 16, 17 }, { 18, 19.5 } };

	for (unsigned submapper = 0; submapper < 6; submapper++) {
		cart.submapper = (uint8_t)submapper;
		power();
		memset(ram, 0, sizeof ram);
		n_at = n_time = n_turn = 0;
		n_level = 0;
		for (unsigned i = 0; i < 4000; i++) {
			unsigned v = chance(256), n = 1 + chance(chance(4) ? 100 : 3000);
			int32_t sum = 0;

			switch (chance(4)) {
			case 0:
				if (chance(2))
					v |= 0xc0;
				namco163_write(0, (uint8_t)v);
				n_at = v;
				break;
			case 1:
				equal("163: a read", namco163_read(), ram[n_at & 127]);
				if (n_at & 128 && n_at != 255)
					n_at++;
				break;
			default:
				namco163_write(1, (uint8_t)v);
				ram[n_at & 127] = (uint8_t)v;
				if (n_at & 128 && n_at != 255)
					n_at++;
			}
			for (unsigned k = 0; k < n; k++)
				slow163_clock(&sum, weight[submapper]);
			equal("163 against the slow one", namco163_sound(n), sum);
			check(!memcmp(ram, nes.board.exram, 128), "163: its memory", 0, 0);
		}
		power();
		for (unsigned i = 0; i < 4; i++)	/* a square wave of 8 samples, one channel */
			nes.board.exram[i] = i < 2 ? 0xff : 0;
		nes.board.exram[0x78] = 0;
		nes.board.exram[0x7a] = 0x80;
		nes.board.exram[0x7c] = 256 - 8;
		nes.board.exram[0x7f] = 15;
		namco163_sound(15);
		if (submapper != 2) {
			double high = namco163_sound(15), low;

			namco163_sound(15 * 7);
			low = namco163_sound(15);
			near("163: loudness", 20 * log10((high - low) / 15 / 1000),
				(loud[submapper][0] + loud[submapper][1]) / 2,
				(loud[submapper][1] - loud[submapper][0]) / 2);
		}
		equal("163: 16 updates are a wave of 8 samples with F = 0.5", nes.board.exram[0x7d],
			submapper == 2 ? 0 : 5);
	}
	cart.submapper = 0;
}

/* ---- VRC7: S5 ---- */
#define FM ((vrc7_t *)nes.board.exram)
static void fm(unsigned reg, unsigned v) { vrc7_sound_write(0, (uint8_t)reg); vrc7_sound_write(1, (uint8_t)v); }
static double fm_sample(void) { return vrc7_sound(36) / 36.0; }	/* the one before is heard while the next is made */
static void fm_own(const uint8_t *tone) { for (unsigned i = 0; i < 8; i++) fm(i, tone[i]); }
static void fm_on(unsigned i, unsigned f, unsigned octave, unsigned tone, unsigned volume)
{
	fm(0x10 + i, f & 255);
	fm(0x30 + i, tone << 4 | volume);
	fm(0x20 + i, 0x10 | octave << 1 | f >> 8);
}
static unsigned until_loud(unsigned i)				/* samples until the envelope is at the top */
{
	unsigned n = 0;

	while ((FM->op[i][1].level || FM->op[i][1].state < V_DECAY) && n < 100000)
		vrc7_sound(36), n++;
	return n;
}
static double wave(double place) { return sin(2 * PI * (floor(place) + 0.5) / 1024); }
static double highest(unsigned n)
{
	double most = 0;

	while (n--)
		most = fmax(most, fabs(fm_sample()));
	return most;
}

static const uint8_t tones7[15][8] = {			/* S5.4, as they were read out of the chip */
	{ 0x03, 0x21, 0x05, 0x06, 0xe8, 0x81, 0x42, 0x27 }, { 0x13, 0x41, 0x14, 0x0d, 0xd8, 0xf6, 0x23, 0x12 },
	{ 0x11, 0x11, 0x08, 0x08, 0xfa, 0xb2, 0x20, 0x12 }, { 0x31, 0x61, 0x0c, 0x07, 0xa8, 0x64, 0x61, 0x27 },
	{ 0x32, 0x21, 0x1e, 0x06, 0xe1, 0x76, 0x01, 0x28 }, { 0x02, 0x01, 0x06, 0x00, 0xa3, 0xe2, 0xf4, 0xf4 },
	{ 0x21, 0x61, 0x1d, 0x07, 0x82, 0x81, 0x11, 0x07 }, { 0x23, 0x21, 0x22, 0x17, 0xa2, 0x72, 0x01, 0x17 },
	{ 0x35, 0x11, 0x25, 0x00, 0x40, 0x73, 0x72, 0x01 }, { 0xb5, 0x01, 0x0f, 0x0f, 0xa8, 0xa5, 0x51, 0x02 },
	{ 0x17, 0xc1, 0x24, 0x07, 0xf8, 0xf8, 0x22, 0x12 }, { 0x71, 0x23, 0x11, 0x06, 0x65, 0x74, 0x18, 0x16 },
	{ 0x01, 0x02, 0xd3, 0x05, 0xc9, 0x95, 0x03, 0x02 }, { 0x61, 0x63, 0x0c, 0x00, 0x94, 0xc0, 0x33, 0xf6 },
	{ 0x21, 0x72, 0x0d, 0x00, 0xc1, 0xd5, 0x56, 0x06 } };
/* the first operator never starts */
static const uint8_t pure[8] = { 0x21, 0x21, 0x3f, 0x00, 0x00, 0xf0, 0x0f, 0x0f };
static const double full = 255.25 * 61 / 8;		/* the top of one channel */

static void test_fm_waves(void)
{
	static const double times[16] = { 0.5, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 10, 12, 12, 15, 15 };
	uint8_t tone[8];

	/* a sine: S5.2, volume in steps of 3 dB (half an octave), half a sine */
	for (unsigned t = 0; t < 40; t++) {
		unsigned f = 1 + chance(511), octave = chance(8), volume = chance(13), i = chance(6);
		unsigned many = chance(16), half = chance(2);
		double start, loud = full * pow(2, -0.5 * volume);

		power();
		memcpy(tone, pure, 8);
		tone[1] = (uint8_t)(0x20 | many);
		tone[3] = (uint8_t)(half << 4);
		fm_own(tone);
		fm_on(i, f, octave, 0, volume);
		until_loud(i);
		start = FM->op[i][1].phase;
		fm_sample();
		for (unsigned n = 0; n < 500; n++) {
			double turn = start + n * floor(f * times[many] * pow(2, octave)), v = wave(turn / 512) * loud;

			/* whole numbers, rounded down */
			near("VRC7: a sine", fm_sample(), half && v < 0 ? 0 : v, 12);
		}
	}
	/* one operator bends the other, which hears it one sample late */
	for (unsigned t = 0; t < 40; t++) {
		unsigned f = 100 + chance(412), octave = chance(6), level = chance(64);
		unsigned half = chance(2), many = 1 + chance(4);
		double c, m, bend = 4085 / pow(2, level / 8.), before;

		power();
		memcpy(tone, pure, 8);
		tone[0] = (uint8_t)(0x20 | many);
		tone[2] = (uint8_t)level;
		tone[3] = (uint8_t)(half << 3);
		tone[4] = 0xf0;
		fm_own(tone);
		fm_on(0, f, octave, 0, 0);
		until_loud(0);
		c = FM->op[0][1].phase, m = FM->op[0][0].phase;
		fm_sample();
		before = wave((m - f * times[many] * pow(2, octave)) / 512);
		for (unsigned n = 0; n < 300; n++) {
			double place = floor((c + n * f * pow(2, octave)) / 512);
			double v = half && before < 0 ? 0 : before * bend;

			/* the bend is exact to 1/256 octave, 1 in 369, and 1 of 1024 places is a level of up to 12 */
			near("VRC7: FM", fm_sample(), wave(place + v) * full, 45 + bend / 40);
			before = wave((m + n * f * times[many] * pow(2, octave)) / 512);
		}
	}
	for (unsigned i = 0; i < 15; i++) {			/* S5.4 */
		static int32_t is[3000];

		for (unsigned own = 0; own < 2; own++) {
			power();
			fm_own(tones7[i]);
			if (!own)
				fm_own(tones7[(i + 1) % 15]);
			fm_on(2, 300, 4, own ? 0 : i + 1, 1);
			for (unsigned n = 0; n < 3000; n++) {
				int32_t v = vrc7_sound(36);

				if (n == 2500)
					fm(0x22, 0x09);
				if (own)
					equal("VRC7: an instrument of the chip", is[n], v);
				is[n] = v;
			}
		}
	}
}

/* So many samples does the envelope of operator k need from level from to level to */
static unsigned how_long(unsigned k, unsigned from, unsigned to)
{
	unsigned n = 0;

	while (FM->op[0][k].level < from)
		vrc7_sound(36);
	while (FM->op[0][k].level < to && n < 3000000)
		vrc7_sound(36), n++;
	return n;
}
static void test_fm_envelopes(void)
{
	uint8_t tone[8];
	double loud, soft, quick = 0, slow;

	/* S5.8: each rate is twice as fast, four parts in between */
	for (unsigned rate = 1; rate < 16; rate++) {
		for (unsigned scale = 0; scale < 4; scale++) {
			unsigned r = rate * 4 + scale;
			double n, steps = pow(2, 13 - (double)rate) * 8 / (4 + scale);	/* of 8 places so many count */

			power();
			memcpy(tone, pure, 8);
			tone[1] = 0x01;
			tone[5] = (uint8_t)(0xf0 | rate);
			tone[7] = 0xff;
			fm_own(tone);
			fm_on(0, 100, 2 * scale, 0, 0);	/* without bit 4 a quarter of 4 x scale counts */
			until_loud(0);
			n = how_long(1, 8, 104) / 96.0;
			near("VRC7: a decay", n, r >= 60 ? 0.5 : steps,
				r >= 60 ? 0.02 : pow(2, 13 - (double)rate) / 24 + 0.02);
		}
	}
	power();						/* S5.9: with bit 5 it stays where bits 7-4 of 7 say */
	memcpy(tone, pure, 8);
	tone[5] = 0xfc, tone[7] = 0x5e;
	fm_own(tone);
	fm_on(0, 200, 4, 0, 0);
	until_loud(0);
	highest(5000);
	near("VRC7: sustain level, 3 dB a step", 20 * log10(highest(2000) / full), -15, 0.1);
	fm(0x20, 0x08);
	check(how_long(1, 41, 124) < 300, "VRC7: release by bits 3-0 of 7", 0, 0);
	equal("VRC7: silence behind it", (int32_t)highest(100), 0);
	fm(0x20, 0x18);						/* sustain on: slow */
	until_loud(0);
	highest(5000);
	fm(0x20, 0x28);
	near("VRC7: release with sustain on: 4 x 5 + 2", how_long(1, 50, 100), 50 * 256 * 8 / 6., 300);
	/* without bit 5: it goes on falling, and 7 at the end */
	tone[1] = 0x01, tone[7] = 0x54;
	power();
	fm_own(tone);
	fm_on(0, 200, 0, 0, 0);
	until_loud(0);
	near("VRC7: a percussive tone falls on while the key is down", how_long(1, 50, 80), 30 * 1024, 600);
	fm(0x20, 0x00);
	near("VRC7: and with rate 7 behind it", how_long(1, 85, 117), 32 * 128, 100);

	power();						/* S5.9: the first operator does not hear of key off */
	memcpy(tone, pure, 8);
	tone[2] = 20, tone[4] = 0xf0, tone[6] = 0x0f, tone[7] = 0x01;
	fm_own(tone);
	fm_on(0, 200, 4, 0, 0);
	until_loud(0);
	fm(0x20, 0x08);
	highest(20000);
	check(FM->op[0][0].level == 0 && FM->op[0][1].level > 0, "VRC7: key off and the first operator",
		FM->op[0][0].level, 0);

	/* attack: quicker with each rate, and never down in between */
	for (unsigned rate = 2; rate < 16; rate++) {
		static unsigned before;
		unsigned n = 0, last = 127;

		power();
		memcpy(tone, pure, 8);
		tone[1] = 0x21, tone[5] = (uint8_t)(rate << 4);
		fm_own(tone);
		fm_on(0, 100, 0, 0, 0);
		while (FM->op[0][1].state == V_DAMP)
			vrc7_sound(36);
		for (; FM->op[0][1].level; n++) {
			vrc7_sound(36);
			check(FM->op[0][1].level <= last, "VRC7: an attack only gets louder", FM->op[0][1].level, last);
			last = FM->op[0][1].level;
		}
		check(rate == 2 || (rate == 15 ? n == 0 : n > before * 0.4 && n < before * 0.65),
			"VRC7: the time of an attack", n, before / 2.);
		if (rate == 4)					/* S5.8: the table of the manual of the YM2413 */
			near("VRC7: an attack at rate 4, ms", n * 1000. / 49716, 216.27, 1);
		before = n;
	}

	/* a new note while the old one sounds: damped first, then from 0 */
	power();
	fm_own(pure);
	fm_on(0, 300, 4, 0, 0);
	until_loud(0);
	highest(1000);
	fm(0x20, 0x08 | 1);
	fm(0x20, 0x18 | 1);
	check(FM->op[0][1].state == V_DAMP && FM->op[0][1].level < 8, "VRC7: no jump", 0, 0);
	for (unsigned n = 0; FM->op[0][1].state == V_DAMP && n < 1000; n++)
		vrc7_sound(36), quick = n;
	near("VRC7: damping takes 2 ms or so", quick, 124 * 2 / 1.0, 130);
	equal("VRC7: the wave begins at its start, one sample ago", (int32_t)FM->op[0][1].phase, 300 << 4);

	for (unsigned key = 1; key < 4; key++) {		/* S5.10: 1.5, 3, 6 dB for an octave */
		power();
		memcpy(tone, pure, 8);
		tone[3] = (uint8_t)(key << 6);
		fm_own(tone);
		fm_on(0, 0x1f0, 7, 0, 0);
		until_loud(0);
		loud = highest(500);
		fm(0x20, 0x10 | 6 << 1 | 1);
		soft = highest(500);
		near("VRC7: higher tones are softer", 20 * log10(soft / loud), 1.5 * (1 << (key - 1)), 0.2);
		near("VRC7: the highest ones", 20 * log10(loud / full), -10.5 * (1 << (key - 1)), 0.3);
		fm(0x20, 0x10 | 0 << 1 | 1);
		near("VRC7: the lowest are not louder", highest(5000), full, 9);
	}

	for (unsigned i = 0; i < 16; i++) {			/* S5.10: each of the 16 parts of an octave */
		static const uint8_t high[16] = {
			0, 48, 64, 74, 80, 86, 90, 94, 96, 100, 102, 104, 106, 108, 110, 112 };

		power();
		memcpy(tone, pure, 8);
		tone[3] = 0xc0;
		fm_own(tone);
		fm_on(0, i << 5 | 31, 7, 0, 0);
		until_loud(0);
		near("VRC7: key scaling", highest(1000) / full, pow(2, -high[i] / 16.), 0.004);
	}

	/* S5.3: tremolo 4.8 dB, 3.7 Hz; vibrato 14 cent, 6.1 Hz */
	power();
	memcpy(tone, pure, 8);
	tone[1] = 0xa1;
	fm_own(tone);
	fm_on(0, 400, 7, 0, 0);
	until_loud(0);
	loud = 0, soft = 1e9;
	for (unsigned i = 0; i < 210; i++) {
		double v = highest(64);

		loud = fmax(loud, v), soft = fmin(soft, v);
	}
	near("VRC7: tremolo", 20 * log10(loud / soft), 4.875, 0.1);
	near("VRC7: without it at the top", loud, full, 9);
	quick = FM->tremolo;
	highest(13440);
	equal("VRC7: a wave of the tremolo is 13440 samples", FM->tremolo, (int32_t)quick);

	power();
	tone[1] = 0x61;
	fm_own(tone);
	fm_on(0, 448, 1, 0, 0);
	until_loud(0);
	while (FM->count & 1023)
		vrc7_sound(36);
	quick = 0, slow = 1e9, loud = 0;
	for (unsigned i = 0; i < 8; i++) {
		double from = FM->op[0][1].phase, far = 0;

		for (unsigned n = 0; n < 1024; n++) {
			vrc7_sound(36);
			far += fmod(FM->op[0][1].phase - from + 524288, 524288);
			from = FM->op[0][1].phase;
		}
		quick = fmax(quick, far), slow = fmin(slow, far), loud += far;
	}
	near("VRC7: vibrato up", 1200 * log2(quick / (loud / 8)), 13.5, 1.5);
	near("VRC7: vibrato down", 1200 * log2(slow / (loud / 8)), -13.5, 1.5);
	near("VRC7: 8 places, and the tone is right on average", loud / 8192, 448 * 2, 1);
}

static void test_fm_rest(void)
{
	/* S5.11: "pseudo-square" */
	static const uint8_t square[8] = { 0x22, 0x21, 0x20, 0x07, 0xf0, 0xf0, 0x0f, 0x0f };
	double sum = 0, squares = 0;
	unsigned n = 49716;

	power();
	fm_own(square);
	fm_on(0, 290, 4, 0, 0);
	until_loud(0);
	for (unsigned i = 0; i < n; i++) {
		double v = fm_sample();

		sum += v, squares += v * v;
	}
	near("VRC7: loudness of something like a square wave, against the same of the console",
		20 * log10(sqrt(squares / n - sum / n * sum / n) / 500), 11, 0.05);

	power();						/* six channels at once are six times one */
	fm_own(pure);
	for (unsigned i = 0; i < 6; i++)
		fm_on(i, 256, 4, 0, 0);
	until_loud(5);
	near("VRC7: six channels", highest(400), 6 * full, 50);
	vrc7_sound_write(2, 0x40);				/* S5.1 */
	equal("VRC7: E000 bit 6 is silence", (int32_t)highest(100), 0);
	fm(0x20, 0x18);
	vrc7_sound_write(2, 0);
	equal("VRC7: and nothing was heard meanwhile", (int32_t)highest(3000), 0);
	for (unsigned i = 0; i < 0x40; i++)
		equal("VRC7: its registers are 0 then", FM->reg[i], 0);
	fm(0x50, 1);
	fm(0x28, 0x10);
	fm(0x26, 0x10);
	equal("VRC7: numbers without a register", (int32_t)highest(1000), 0);
}

/* ---- all of them: pieces and wild states ---- */
static int32_t (*const sounds[5])(unsigned) = { vrc6_sound, mmc5_sound, sunsoft5b_sound, namco163_sound, vrc7_sound };
static void (*const writes[5])(unsigned, uint8_t) = {
	vrc6_sound_write, mmc5_sound_write, sunsoft5b_write, namco163_write, vrc7_sound_write };
static void test_all(void)
{
	static const double most[5] = { 1000 * 61 / 15., 2000 + 255 * 30, 3 * 2435, 120 * 38, 6 * 256 * 61 / 8. };
	board_t before, one;

	for (unsigned t = 0; t < 4000; t++) {
		unsigned chip = t % 5, n = 1 + chance(chance(5) ? 2000 : 30000);
		uint8_t *bytes = (uint8_t *)&nes.board;
		int32_t sum = 0, all;

		cart.submapper = (uint8_t)chance(8);
		for (unsigned i = 0; i < sizeof nes.board; i++)
			bytes[i] = t < 1000 && chance(2) ? 0 : (uint8_t)chance(256);
		for (unsigned i = 0; i < 30; i++) {
			writes[chip](chip == 0 ? chance(11) : chip == 1 ? chance(22) :
				chip == 4 && !chance(20) ? 2 : chance(2),
				(uint8_t)chance(chance(3) ? 256 : 64));
			sounds[chip](chance(50));
			if (chip == 1)
				mmc5_sound_seen((uint8_t)chance(256)), mmc5_sound_read(chance(22));
			if (chip == 3)
				namco163_read();
		}
		before = nes.board;
		all = sounds[chip](n);
		one = nes.board;
		nes.board = before;
		for (unsigned left = n; left;) {
			unsigned piece = 1 + chance(left < 100 ? left : 100);

			sum += sounds[chip](piece);
			left -= piece;
		}
		equal("many short calls and a long one", sum, all);
		check(!memcmp(&one, &nes.board, sizeof one), "the state behind them", chip, 0);
		check(fabs(all / (double)n) <= most[chip] + 1, "louder than the chip can be",
			all / (double)n, most[chip]);
	}
}

int main(void)
{
	test_vrc6();
	test_mmc5();
	test_5b();
	test_n163();
	test_fm_waves();
	test_fm_envelopes();
	test_fm_rest();
	test_all();
	printf("cartsound: %u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
