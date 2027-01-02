/* SPDX-License-Identifier: MIT
 *
 * psg.c: checks ../psg.c, the small sound chip, and ../sound.c, which puts it together with the FM chip.  A stand-in
 * takes the place of the FM chip.  Returns 1 if anything is wrong.  psg_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -o psg psg.c -lm && ./psg
 *
 * Written from: ../facts/machine.md, section 10, and ../facts/fm.md.  The numbers in brackets are the facts of
 * machine.md; the expected values are typed from them or worked out from them by hand, not taken from what the
 * program printed.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open is marked "open" below: such a check only keeps it as the heads of the two files
 * say.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../psg.c"
#include "../sound.c"

md_t md;
cart_t cart;

/* ---- the FM chip: gives what it is told ---- */
static int32_t fm_gives[2];
static unsigned fm_samples, fm_powers;
static uint32_t fm_clock;
static uint32_t fm_asked, fm_when;
void fm_power(void) { fm_powers++; }
void fm_write(unsigned port, uint8_t v, uint32_t now) { fm_asked = port << 16 | v; fm_when = now; }
uint8_t fm_read(unsigned port, uint32_t now) { fm_when = now; return (uint8_t)(0x40 | port); }
uint32_t fm_same(uint32_t now) { return now + 5; }
void fm_sample(int32_t out[2])
{
	out[0] = fm_gives[0];
	out[1] = fm_gives[1];
	fm_samples++;
	fm_clock = md.sound_clock;
}

static unsigned checks, failed, before, failed_before;

static void check(const char *what, long got, long want)
{
	checks++;
	if (got == want)
		return;
	if (++failed <= 40)
		printf("  WRONG %s: %ld (0x%lx), expected %ld (0x%lx)\n", what, got, (unsigned long)got, want,
		       (unsigned long)want);
}
static void done(const char *what)
{
	printf("%-52s %5u checks, %u wrong\n", what, checks - before, failed - failed_before);
	before = checks;
	failed_before = failed;
}

/* ---- helpers ---- */
static void start(void)
{
	memset(&md, 0xa5, sizeof(md));
	psg_power();
}
/* the level of the next step, left */
static int32_t next(void)
{
	int32_t sum[2] = { 0, 0 };

	psg_steps(1, sum);
	return sum[0];
}
static void tone(unsigned c, unsigned n)
{
	psg_write((uint8_t)(0x80 | c << 5 | (n & 15)));
	psg_write((uint8_t)(n >> 4));
}
static void volume(unsigned c, unsigned v) { psg_write((uint8_t)(0x90 | c << 5 | v)); }

/* 4096 x 10 ^ (-v / 10), 15 is off, calculated with 50 digits (10.7, 10.8) */
static const uint16_t list[16] = {
	4096, 3254, 2584, 2053, 1631, 1295, 1029, 817, 649, 516, 410, 325, 258, 205, 163, 0
};

static void volumes(void)
{
	start();
	for (unsigned i = 0; i < 50; i++)
		check("silent at the start (10.23)", next(), 0);
	for (unsigned c = 0; c < 3; c++) {
		start();
		tone(c, 1);
		next();
		for (unsigned v = 0; v < 16; v++) {
			volume(c, v);
			check("2 dB", next(), list[v]);
		}
	}
	/* (10.24): all four together from the lowest to the highest are one FM channel, -8192 to 8160 (fm.md 129) */
	{
		int32_t low = 1 << 20, high = 0;

		start();
		for (unsigned c = 0; c < 4; c++)
			volume(c, 0);
		tone(0, 3);
		tone(1, 5);
		tone(2, 7);
		psg_write(0xe3);
		for (unsigned i = 0; i < 20000; i++) {
			int32_t v = next();

			low = v < low ? v : low;
			high = v > high ? v : high;
		}
		check("four channels, lowest", low, 0);
		check("four channels, highest: as one of the FM chip", abs(high - (8160 + 8192)) < 64, 1);
	}
	done("volume (10.7, 10.8, 10.23, 10.24)");
}

static void writes(void)
{
	start();
	/* the table of SMS Power (10.19) */
	psg_write(0x80);
	psg_write(0x00);
	check("80 00", md.psg.tone[0], 0);
	psg_write(0x8f);
	check("8F: at once", md.psg.tone[0], 0x00f);
	psg_write(0x3f);
	check("3F", md.psg.tone[0], 0x3ff);
	psg_write(0x80);
	check("80: the upper six bits stay", md.psg.tone[0], 0x3f0);
	psg_write(0x41);
	check("41: bit 6 does not matter", md.psg.tone[0], 0x010);
	psg_write(0x02);
	check("a second one goes there, too", md.psg.tone[0], 0x020);
	psg_write(0xcb);
	psg_write(0x15);
	check("tone 3", md.psg.tone[2], 0x15b);
	psg_write(0xa7);
	check("tone 2", md.psg.tone[1], 7);
	check("tone 1 as before", md.psg.tone[0], 0x020);
	psg_write(0xdf);
	check("volume", md.psg.volume[2], 15);
	psg_write(0x00);
	check("DF 00: full (10.19)", md.psg.volume[2], 0);
	psg_write(0x3a);
	check("and the lower four bits of 3A", md.psg.volume[2], 10);
	check("not the tone", md.psg.tone[2], 0x15b);
	psg_write(0xb3);
	psg_write(0xf4);
	check("volume of tone 2", md.psg.volume[1], 3);
	check("volume of the noise", md.psg.volume[3], 4);
	psg_write(0xef);
	check("noise: three bits", md.psg.tone[3], 7);
	psg_write(0x3a);
	check("noise by a data byte", md.psg.tone[3], 2);
	check("volume of tone 1 as at the start", md.psg.volume[0], 15);
	done("registers (10.19)");
}

/* steps until the output changes */
static unsigned until_edge(void)
{
	int32_t v = next();
	unsigned n = 1;

	while (next() == v)
		if (++n > 5000)
			break;
	return n;
}

static void tones(void)
{
	static const unsigned some[] = { 2, 3, 15, 16, 17, 254, 512, 1023 };

	for (unsigned c = 0; c < 3; c++)
		for (unsigned i = 0; i < 8; i++) {
			start();
			volume(c, 0);
			tone(c, some[i]);
			until_edge();
			/* one step is in the count before the first edge is seen: count between two edges */
			{
				unsigned up = 0, edges = 0;
				int32_t last = next(), v;

				for (unsigned k = 0; k < some[i] * 20; k++) {
					v = next();
					edges += v != last;
					up += v > 0;
					last = v;
				}
				check("n steps up, n down (10.5): edges", edges, 20);
				check("half of the time up", up, some[i] * 10);
			}
		}
	/* 440.4 Hz (10.5): 254 x 2 steps of 240 master clocks */
	check("440.4 Hz", lround(53693175. / 240 / (254 * 2) * 10), 4404);
	/* the first load is at the first step, so the output is up for n, then down */
	start();
	volume(0, 0);
	tone(0, 4);
	for (unsigned i = 0; i < 24; i++)
		check("up first", next() > 0, i / 4 % 2 == 0);
	/* a new number waits for the counter (10.5) */
	start();
	volume(0, 0);
	tone(0, 10);
	for (unsigned i = 0; i < 3; i++)
		next();
	tone(0, 2);
	for (unsigned i = 3; i < 10; i++)
		check("the old one to its end", next() > 0, 1);
	for (unsigned i = 0; i < 8; i++)
		check("then the new one", next() > 0, i / 2 % 2);
	/* a new volume leaves the wave where it is: games write one in every picture */
	start();
	tone(0, 6);
	for (unsigned i = 0; i < 60; i++) {
		volume(0, i % 5);
		check("volume within a wave", next(), i / 6 % 2 ? 0 : list[i % 5]);
	}
	/* 0 and 1: up for good (10.20) */
	for (unsigned n = 0; n < 2; n++) {
		start();
		volume(1, 0);
		tone(1, 3);
		for (unsigned i = 0; i < 4; i++)
			next();		/* now it is down for the first of 3 steps */
		tone(1, n);
		check("the counter goes to its end (open)", next(), 0);
		check("the counter goes to its end (open)", next(), 0);
		for (unsigned i = 0; i < 100; i++)
			check("it stands up", next(), 4096);
	}
	done("tones (10.5, 10.20)");
}

static void noises(void)
{
	/* the output is the lowest bit; the register starts with the top bit alone, so 15 times 0, then 1 (10.21,
	 * 10.22).  What goes in at the top comes out 16 shifts later: o[k + 16] = o[k] ^ o[k + 3] for white noise,
	 * o[k] for the other */
	static uint8_t o[1000];

	for (unsigned kind = 0; kind < 2; kind++)
		for (unsigned speed = 0; speed < 4; speed++) {
			/* steps for one shift: N / 512, N / 1024, N / 2048 (10.10); a wave of tone 3 */
			unsigned wide = speed < 3 ? 32u << speed : 2 * 25, wrong = 0;

			for (unsigned k = 0; k < 1000; k++)
				o[k] = k < 16 ? k == 15 : kind ? o[k - 16] ^ o[k - 13] : o[k - 16];
			start();
			tone(2, 25);
			volume(3, 0);
			psg_write((uint8_t)(0xe0 | kind << 2 | speed));
			/* the first edge up is at the first step: the counter is 0 after power on.  It shifts then */
			for (unsigned k = 1; k < 1000; k++)
				for (unsigned i = 0; i < wide; i++)
					wrong += (next() > 0) != o[k];
			check("noise (10.10, 10.12, 10.21)", wrong, 0);
		}
	/* tone 3 as its clock with n = 1 and 0 (10.20) */
	for (unsigned n = 0; n < 2; n++) {
		unsigned up = 0;

		start();
		tone(2, n);
		volume(3, 0);
		psg_write(0xe3);
		for (unsigned i = 0; i < 3200; i++)
			up += next() > 0;
		check("the fastest: 1 of 16 shifts, 2 steps each", up, 200);
	}
	/* every write of the register starts it again (10.22) */
	for (unsigned byte = 0; byte < 2; byte++) {
		unsigned n = 0;

		start();
		volume(3, 0);
		psg_write(0xe4);
		for (unsigned i = 0; i < 32 * 100; i++)
			next();
		psg_write(byte ? 0x04 : 0xe4);
		check("the register", md.psg.shift, 0x8000);
		while (next() == 0 && n < 5000)
			n++;
		check("again: 15 shifts to the first 1", n, 14 * 32);
	}
	psg_write(0xf0);
	check("the volume does not", md.psg.shift != 0x8000, 1);
	/* but its square wave goes on: the first shift comes when that goes up, 32 steps after the last (open) */
	start();
	volume(3, 0);
	psg_write(0xe4);
	for (unsigned i = 0; i < 32 * 100 + 10; i++)
		next();
	psg_write(0xe4);
	{
		unsigned n = 0;

		while (next() == 0 && n < 5000)
			n++;
		check("again, in the middle of a wave", n, 15 * 32 - 10);
	}
	done("noise (10.9-10.13, 10.21, 10.22)");
}

static void sides(void)
{
	for (unsigned c = 0; c < 4; c++)
		for (unsigned s = 0; s < 256; s += 5) {
			int32_t sum[2] = { 0, 0 };

			start();
			md.psg.stereo = (uint8_t)s;
			for (unsigned i = 0; i < 3; i++)
				tone(i, 1);
			md.psg.shift = 0xffff;
			volume(c, 0);
			psg_steps(3, sum);
			/* (10.25): bits 7-4 are noise, tone 3, 2, 1 left, bits 3-0 the same right */
			check("left", sum[0], s >> 4 >> c & 1 ? 3 * 4096 : 0);
			check("right", sum[1], s >> c & 1 ? 3 * 4096 : 0);
		}
	start();
	check("both sides at the start", md.psg.stereo, 0xff);
	done("left and right (10.25)");
}

/* ---- sound.c ---- */
static void begin(unsigned machine, uint32_t clock)
{
	memset(&md, 0xa5, sizeof(md));
	memset(md_sound, 0x5a, sizeof(md_sound));
	md_sounds = 0;
	cart.machine = (uint8_t)machine;
	fm_gives[0] = fm_gives[1] = 0;
	md.clock = clock;
	sound_power();
}

static void clocks(void)
{
	fm_powers = 0;
	begin(GENESIS, 0xfffffff0);
	check("both are switched on", fm_powers == 1 && md.psg.volume[3] == 15, 1);
	check("from here", md.sound_clock == 0xfffffff0 && md.psg_clock == 0xfffffff0, 1);
	fm_samples = 0;
	sound_to(0xfffffff0 + 1007);
	check("1007 clocks", md_sounds, 0);
	sound_to(0xfffffff0 + 1008);
	check("1008 clocks, over the end of the clock", md_sounds, 1);
	check("the FM chip sees the start of the sample", fm_clock, (long)0xfffffff0);
	check("silence", md_sound[0][0] || md_sound[0][1], 0);
	sound_to(0xfffffff0);
	sound_to(500);
	sound_to(0x90000000);
	check("an earlier clock does nothing", md_sounds, 1);
	check("nor to the clocks", md.sound_clock, (long)(uint32_t)(0xfffffff0 + 1008));
	sound_to(md.sound_clock + 1008 * 20 + 5);
	check("20 more", md_sounds, 21);
	check("FM: as many", fm_samples, 21);
	check("the clock is a multiple of samples", (long)(uint32_t)(md.sound_clock - 0xfffffff0), 21 * 1008);
	/* 21 samples are 88.2 steps: 89 have begun */
	check("the PSG is where its last step ends", (long)(uint32_t)(md.psg_clock - 0xfffffff0), 89 * 240);
	/* who writes or reads finds the sound brought up to his clock */
	begin(GENESIS, 1000);
	sound_fm(1, 0x33, 1000 + 1008 * 3 + 7);
	check("the FM chip is written at its clock", md_sounds == 3 && fm_asked == (1u << 16 | 0x33) && fm_when == 1000 + 1008 * 3 + 7, 1);
	check("and read", sound_fm_read(2, 1000 + 1008 * 5) == 0x42 && md_sounds == 5 && fm_when == 1000 + 1008 * 5, 1);
	sound_psg(0x9c, 1000 + 1008 * 6);
	check("and the PSG", md_sounds == 6 && md.psg.volume[0] == 12, 1);
	fm_powers = 0;
	sound_fm_reset(1000 + 1008 * 8);
	check("and the reset", md_sounds == 8 && fm_powers == 1, 1);
	/* full (SOUND_MOST): the clocks go on, nothing is written behind the end */
	begin(GENESIS, 0);
	fm_gives[0] = 1000;
	sound_to(1008 * (SOUND_MOST + 300));
	check("full", md_sounds, SOUND_MOST);
	check("full: the clock goes on", md.sound_clock, 1008 * (SOUND_MOST + 300));
	md_sounds = 0;
	sound_to(1008 * (SOUND_MOST + 301));
	check("after it was taken", md_sounds, 1);
	done("clocks and the buffer");
}

/* the average: a step is 5, a sample 21 units of 48 clocks */
static void average(void)
{
	static int32_t level[6000][2];
	static const unsigned n[] = { 2, 3, 4, 5, 7, 9, 21, 40 };

	/* the second time in the Game Gear: tone 1 left, tone 2 right (10.25), all twice as loud (head of sound.c) */
	for (unsigned k = 0; k < 16; k++) {
		unsigned wrong = 0, gear = k / 8;

		for (unsigned again = 0; again < 2; again++) {
			begin(gear ? GAME_GEAR : GENESIS, 0);
			md.psg.stereo = gear ? 0x12 : 0xff;
			volume(0, 0);
			tone(0, n[k % 8]);
			volume(1, 3);
			tone(1, n[k % 8] + 1);
			for (unsigned i = 0; i < 6000 && !again; i++) {
				level[i][0] = level[i][1] = 0;
				psg_steps(1, level[i]);
			}
		}
		for (unsigned i = 0; i < 1000; i++) {
			long sum[2] = { 0, 0 };

			for (unsigned u = 0; u < 42; u++)
				sum[u % 2] += level[(i * 21 + u / 2) / 5][u % 2];
			md.psg.steady = 0;	/* without the capacitor */
			sound_to((i + 1) * 1008);
			for (unsigned s = 0; s < 2; s++)
				wrong += md_sound[i][s] != (sum[0] + sum[1]) / 21 * (gear ? 2 : 1) >> 1;
		}
		check("average by time", wrong, 0);
	}
	done("the PSG's steps in a sample");
}

static void mix(void)
{
	static const int32_t fm[5] = { 1000, 49152, 30000, -49152, -30000 };

	for (unsigned machine = GENESIS; machine <= GAME_GEAR; machine++)
		for (unsigned i = 0; i < 5; i++) {
			long want = machine == GENESIS ? (fm[i] + fm[(i + 1) % 5]) / 2 + 4096 : 2 * 4096;

			begin(machine, 0);
			volume(0, 0);
			tone(0, 1);
			fm_samples = 0;
			fm_gives[0] = fm[i];
			fm_gives[1] = fm[(i + 1) % 5];
			sound_to(1008);
			want = want > 32767 ? 32767 : want < -32768 ? -32768 : want;
			check("sum of both sides, limited: left", md_sound[0][0], want);
			check("the same on the right", md_sound[0][1], want);
			check("FM only in the Genesis", fm_samples, machine == GENESIS);
		}
	/* a small machine at its loudest just fits */
	begin(MASTER_SYSTEM, 0);
	for (unsigned c = 0; c < 4; c++)
		volume(c, 0);
	for (unsigned c = 0; c < 3; c++)
		tone(c, 1);
	md.psg.shift = 0xffff;
	sound_to(1008);
	check("the loudest Master System", md_sound[0][0], 32767);
	done("together");
}

static void steady_part(void)
{
	/* what stands still goes: after 1024 samples to 1/e, at the end to exactly 0; then a silence stays a silence */
	for (int sign = -1; sign < 2; sign += 2) {
		begin(GENESIS, 0);
		fm_gives[0] = 40000 * sign;
		sound_to(1008);
		check("at first all", md_sound[0][0], 20000 * sign);
		md_sounds = 0;
		sound_to(1008 * 1025);
		check("1/e", abs(md_sound[1023][0] * sign - 7354) < 20, 1);	/* 20000 x (1 - 1/1024) ^ 1024 = 7354 */
		sound_to(1008 * 20000);
		md_sounds = 0;
		sound_to(1008 * 20001);
		check("nothing is left", abs(md_sound[0][0]) <= 1, 1);
		fm_gives[0] = 0;
		sound_to(1008 * 50000);
		md_sounds = 0;
		sound_to(1008 * 50001);
		check("silence is 0", md_sound[0][0], 0);
	}
	/* the largest that can come does not run over: 6 FM channels and all of the PSG, for a long time */
	begin(GENESIS, 0);
	fm_gives[0] = 6 * 8160;
	fm_gives[1] = -6 * 8192;
	for (unsigned c = 0; c < 4; c++)
		volume(c, 0);
	for (unsigned c = 0; c < 3; c++)
		tone(c, 1);
	for (unsigned i = 1; i < 30; i++) {
		md_sounds = 0;
		sound_to(1008 * 1000 * i);
	}
	check("the largest: it goes, too", abs(md_sound[999][0]) < 5000 && abs(md_sound[999][1]) < 5000, 1);
	/* a tone of 100 Hz is not touched: its average is 0, and its height as before */
	{
		int low = 0, high = 0;
		long sum = 0;

		begin(MASTER_SYSTEM, 0);
		volume(0, 0);
		tone(0, 1000);
		sound_to(1008 * 8000);
		md_sounds = 0;
		sound_to(1008 * 9000);
		for (unsigned i = 0; i < 952; i++) {		/* two waves of 476.2 samples */
			low = md_sound[i][0] < low ? md_sound[i][0] : low;
			high = md_sound[i][0] > high ? md_sound[i][0] : high;
			sum += md_sound[i][0];
		}
		check("a tone lies around 0", labs(sum / 952) < 40, 1);
		check("a tone as high as before", high - low >= 8192 && high - low < 8192 * 5 / 4, 1);
	}
	done("the steady part");
}

int main(void)
{
	volumes();
	writes();
	tones();
	noises();
	sides();
	clocks();
	average();
	mix();
	steady_part();
	printf("%u checks, %u wrong\n", checks, failed);
	return failed != 0;
}
