/* SPDX-License-Identifier: MIT
 *
 * apu.c: checks ../apu.c, the sound part.  A processor that only waits, a DMA unit of a few lines and a cartridge with
 * a sound chip that gives what it is told stand in for the other parts.  Returns 1 if anything is wrong.
 * apu_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O1 -g -Wall -Wextra -fsanitize=address,undefined -o apu apu.c -lm && ./apu
 *
 * Written from: ../facts/apu.md; the numbers in brackets are its facts, "cpu" before one means ../facts/cpu.md.  The
 * expected values are typed from there or worked out by hand.  Clocks in which something is right on a console and
 * wrong one clock earlier or later come from the sources of blargg's tests and of AccuracyCoin (MIT), which are named.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open is marked "open": such a check only keeps it as the head of ../apu.c says.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "../apu.c"

nes_t nes;
cart_t cart;

/* the chip in the cartridge: each clock has its own level, so that a clock that is lost or done twice shows */
static int32_t (*chip)(uint32_t clock);
static uint32_t chip_clock;
int32_t cart_sound(unsigned clocks)
{
	int32_t sum = 0;

	while (clocks--)
		sum += chip(chip_clock++);
	return sum;
}

static unsigned checks, failed, before, failed_before;

static bool check(const char *what, long got, long want)
{
	checks++;
	if (got == want)
		return true;
	if (++failed <= 40)
		printf("  WRONG %s: %ld (0x%lx), expected %ld (0x%lx)\n", what, got, (unsigned long)got, want,
		       (unsigned long)want);
	return false;
}
static void near(const char *what, double got, double want, double off)
{
	checks++;
	if (fabs(got - want) <= off)
		return;
	if (++failed <= 40)
		printf("  WRONG %s: %.4f, expected %.4f within %.4f\n", what, got, want, off);
}
static void done(const char *what)
{
	printf("%-60s %6u checks, %u wrong\n", what, checks - before, failed - failed_before);
	before = checks;
	failed_before = failed;
}

/* ---- helpers: the clock goes on by itself ---- */
static int32_t clk;				/* the next access */
static uint32_t dice = 1;
static unsigned roll(unsigned n) { dice = dice * 1664525u + 1013904223u; return (dice >> 8) % n; }

static void start(unsigned region)
{
	memset(&nes, 0, sizeof(nes));
	memset(&cart, 0, sizeof(cart));
	nes.region = (uint8_t)region;
	apu_power();
	clk = 0;
	chip_clock = 0;
}
static void wait(int32_t clocks) { clk += clocks; apu_to(clk); nes_sounds = 0; }
static void w(unsigned a, unsigned v) { apu_write(a & 0x1f, (uint8_t)v, clk++); }
static unsigned r(void) { return apu_read(clk++); }
static unsigned peek(int32_t clock)		/* what a read in this clock would give; nothing is changed */
{
	nes_t old = nes;
	unsigned v = apu_read(clock);

	nes = old;
	return v;
}
static bool line(int32_t clock)			/* is the line of the frame counter active in this clock? */
{
	nes_t old = nes;
	bool v;

	apu_to(clock + 1);
	v = nes.apu.seq_irq;
	nes = old;
	return v;
}
static void halves(unsigned n) { while (n--) { w(0x4017, 0xc0); wait(6); } }	/* each is a quarter and a half */
static void get_next(void) { clk += clk & 1; apu_to(clk); }	/* the next access is in a "get" clock: odd is 0 here */
static void put_next(void) { clk += !(clk & 1); apu_to(clk); }

/* ---------------------------------------------------------------- lengths, 4015 */

static const unsigned length_table[32] = {	/* 6.1 */
	10, 254, 20, 2, 40, 4, 80, 6, 160, 8, 60, 10, 14, 12, 26, 14,
	12, 16, 24, 18, 48, 20, 96, 22, 192, 24, 72, 26, 16, 28, 32, 30 };

static void test_length(void)
{
	for (unsigned c = 0; c < 4; c++) {
		unsigned base = 0x4000 + 4 * c, bit = 1u << c, halt = c == 2 ? 0x80 : 0x20;

		for (unsigned i = 0; i < 32; i++) {
			unsigned n = 0;

			start(NTSC);
			w(0x4017, 0x40);
			w(0x4015, 0x0f);
			check("4015 before a length is loaded (11.3)", r(), 0);
			w(base + 3, i << 3 | 7);
			check("only its own bit (11.2)", r(), bit);
			while ((r() & bit) && n < 300) {
				halves(1);
				n++;
			}
			check("length (6.1)", n, length_table[i]);
		}
		start(NTSC);
		w(0x4017, 0x40);
		w(base + 3, 0);
		check("no length while the channel is off (6.6)", r(), 0);
		w(0x4015, bit);
		check("switching on loads nothing (6.7)", r(), 0);
		w(base + 3, 3 << 3);
		w(base, halt);
		halves(5);
		check("halted (6.3, 2.3)", r(), bit);
		w(base, (unsigned)~halt & 0xff);
		halves(1);
		check("goes on where it was (6.9)", r(), bit);
		halves(1);
		check("and ends", r(), 0);
		w(base + 3, 0);
		w(0x4015, (unsigned)~bit);
		check("switched off at once (6.7)", r() & bit, 0);
		w(0x4015, 0xff);
		check("and the rest is lost", r() & bit, 0);
	}
	start(NTSC);
	nes.cpu.bus = 0xff;
	check("bit 5 is open bus (11.4)", r(), 0x20);
	done("length counters and 4015");
}

/* ---------------------------------------------------------------- the frame counter */

/* W: the clock of the write to 4017.  In which clock does a read of 4015 see each signal first? */
static void test_frame_clocks(void)
{
	/* 10.3: clocks from Z.  Q: quarter, H: half */
	static const struct { int32_t q[2][4], h[2][2], turn[2], flag; } want[2] = {
		{ { { 7457, 14913, 22371, 29829 }, { 7457, 14913, 22371, 37281 } }, { { 14913, 29829 }, { 14913, 37281 } },
		  { 29830, 37282 }, 29828 },
		{ { { 8313, 16627, 24939, 33253 }, { 8313, 16627, 24939, 41565 } }, { { 16627, 33253 }, { 16627, 41565 } },
		  { 33254, 41566 }, 33252 } };

	for (unsigned region = 0; region < 3; region++)
	for (unsigned mode = 0; mode < 2; mode++)
	for (unsigned put = 0; put < 2; put++) {
		const unsigned p = region == PAL;
		int32_t z, c, turn = want[p].turn[mode];

		start(region);
		w(0x4015, 0x0f);
		w(0x4000, 0x30);			/* constant volume; the envelope goes on behind it */
		w(0x4004, 0x0f);
		w(0x4003, 1 << 3);			/* 254 */
		w(0x4007, 1 << 3);
		w(0x4008, 0xff);
		wait(30000);
		if (put) put_next(); else get_next();
		z = clk + (put ? 3 : 4);		/* 10.9, 10.10 */
		w(0x4017, mode ? 0x80 : 0x00);
		nes.apu.start[1] = 0;
		nes.apu.divider[1] = 200;		/* counts the quarters (5.2) */
		nes.apu.length[1] = 200;		/* the halves */
		r();					/* the flag of the time before */
		for (c = clk; c < z + 3 * turn; c++) {
			unsigned q = nes.apu.divider[1], h = nes.apu.length[1];
			int32_t t = c - z;
			bool is_q = false, is_h = false;

			apu_to(c);
			nes_sounds = 0;
			for (unsigned i = 0; i < 4; i++)
				is_q |= t > 0 && t % turn == want[p].q[mode][i];
			for (unsigned i = 0; i < 2; i++)
				is_h |= t > 0 && t % turn == want[p].h[mode][i];
			if (mode && t == 0)
				is_q = is_h = true;	/* 10.12; open: in which clock (Q7) */
			if (q - nes.apu.divider[1] != is_q || h - nes.apu.length[1] != is_h) {
				printf("  at Z %+d:\n", (int)t);
				check("quarter signal (10.3)", q - nes.apu.divider[1], is_q);
				check("half signal (10.3)", h - nes.apu.length[1], is_h);
			}
			/* the flag: only here, because peek() is slow */
			if (t > 29000 && (t % turn < 4 || labs(t % turn - want[p].flag) < 4)) {
				bool on = !mode && t >= want[p].flag;

				check("4015 bit 6 (10.17, 10.20)", peek(c) >> 6 & 1, on);
				check("the interrupt line in the same clock (10.21)", line(c), on);
			}
		}
		checks += 2;				/* for all the clocks in which nothing was wrong */
	}
	done("frame counter: each clock of three turns, all modes");
}

/* what programs saw on consoles around these clocks */
static void sync(int32_t *w0, unsigned put, unsigned v)	/* as sync_apu of blargg's tests: 4017 is written in clock w0 */
{
	if (put) put_next(); else get_next();
	*w0 = clk;
	w(0x4017, v);
}
static bool lasts(unsigned index, unsigned first, unsigned mode, int32_t at)	/* is pulse 1 on, at clocks behind W? */
{
	int32_t w0;

	start(NTSC);
	w(0x4015, 1);
	wait(20);
	w(0x4003, index << 3);
	if (first)
		w(0x4017, 0xc0);
	wait(1);
	sync(&w0, 1, mode);
	clk = w0 + at;
	return r() & 1;
}
static bool flag(unsigned put, unsigned v, int32_t at1, int32_t at2)	/* 4015 bit 6 at at2, after a read at at1 */
{
	int32_t w0;

	start(NTSC);
	wait(100);
	w(0x4017, 0x40);
	wait(10);
	sync(&w0, put, v);
	if (at1) {
		clk = w0 + at1;
		r();
	}
	clk = w0 + at2;
	return r() >> 6 & 1;
}
static unsigned count_length(void)		/* as in blargg's 11.len_reload_timing */
{
	unsigned n = 0;

	while (r() & 1) {
		halves(1);
		n++;
	}
	return n;
}
static void test_frame_edges(void)
{
	int32_t w0;

	/* apu_test/source/5-len_timing.s */
	check("first length of mode 0, too soon", lasts(3, 1, 0, 14915), 1);
	check("first length of mode 0, too late", lasts(3, 1, 0, 14916), 0);
	check("second length of mode 0, too soon", lasts(3, 0, 0, 29831), 1);
	check("second length of mode 0, too late", lasts(3, 0, 0, 29832), 0);
	check("third length of mode 0, too soon", lasts(5, 1, 0, 44745), 1);
	check("third length of mode 0, too late", lasts(5, 1, 0, 44746), 0);
	check("first length of mode 1, too soon", lasts(3, 0, 0x80, 14915), 1);
	check("first length of mode 1, too late", lasts(3, 0, 0x80, 14916), 0);
	check("second length of mode 1, too soon", lasts(5, 1, 0x80, 37283), 1);
	check("second length of mode 1, too late", lasts(5, 1, 0x80, 37284), 0);
	check("third length of mode 1, too soon", lasts(5, 0, 0x80, 52197), 1);
	check("third length of mode 1, too late", lasts(5, 0, 0x80, 52198), 0);
	/* 6-irq_flag_timing.s, and "Frame Counter IRQ" A to H of AccuracyCoin */
	check("flag at W + 29830, put", flag(1, 0, 0, 29830), 0);
	check("flag at W + 29831, put", flag(1, 0, 0, 29831), 1);
	check("flag at W + 29831, get", flag(0, 0, 0, 29831), 0);
	check("flag at W + 29832, get", flag(0, 0, 0, 29832), 1);
	for (unsigned put = 0; put < 2; put++) {
		int32_t d = put ? 1 : 0;

		check("read the clock before it comes", flag(put, 0, 29831 - d, 29835 - d), 1);
		check("read in its first clock", flag(put, 0, 29832 - d, 29836 - d), 1);
		check("read in its second clock", flag(put, 0, 29833 - d, 29837 - d), 1);
		check("read in its third clock", flag(put, 0, 29834 - d, 29838 - d), 0);
		/* I to L: bit 6 of 4017 is set, and the flag can be read for two clocks all the same */
		check("forbidden, before", flag(put, 0x40, 0, 29831 - d), 0);
		check("forbidden, first clock", flag(put, 0x40, 0, 29832 - d), 1);
		check("forbidden, second clock", flag(put, 0x40, 0, 29833 - d), 1);
		check("forbidden, third clock", flag(put, 0x40, 0, 29834 - d), 0);
		start(NTSC);				/* M: and no interrupt comes of it */
		sync(&w0, put, 0x40);
		for (clk = w0 + 29825; clk < w0 + 29840; clk++) {
			apu_to(clk);
			check("forbidden, the line", nes.apu.seq_irq, 0);
		}
	}
	/* 6 and 7: the read clears the flag with the next "get" clock */
	for (unsigned put = 0; put < 2; put++) {
		start(NTSC);
		wait(29900);
		if (put) put_next(); else get_next();
		check("first of two reads in neighbouring clocks", r(), 0x40);
		check("second", r(), put ? 0 : 0x40);
		check("third", r(), 0);
	}
	start(NTSC);
	wait(29900);
	w(0x4017, 0x80);
	check("4017 with bit 6 = 0 leaves the flag (10.18)", r(), 0x40);
	start(NTSC);
	wait(29900);
	w(0x4017, 0x40);
	check("4017 with bit 6 = 1 clears it", r(), 0);
	start(NTSC);
	wait(29900);
	w(0x4015, 0);
	check("4015 does not (11.1)", r(), 0x40);

	/* blargg's 10.len_halt_timing: H is between W + 14915 and W + 14916.  W is "put" */
	for (unsigned late = 0; late < 2; late++)
	for (unsigned to = 0; to < 2; to++) {
		start(NTSC);
		w(0x4015, 1);
		w(0x4003, 3 << 3);
		sync(&w0, 1, 0xc0);			/* one is left */
		wait(10);
		w(0x4000, to ? 0x10 : 0x30);
		clk = w0 + 14914 + (int32_t)late;
		w(0x4000, to ? 0x30 : 0x10);
		wait(5);
		check("halt bit beside a half signal (13.4)", r(), to != late);
	}
	/* 11.len_reload_timing */
	for (unsigned at = 14914; at <= 14916; at++) {
		start(NTSC);
		w(0x4015, 1);
		w(0x4003, 7 << 3);			/* 6 */
		sync(&w0, 1, 0x40);
		clk = w0 + (int32_t)at;
		w(0x4003, 3 << 3);			/* 2 */
		check("length loaded beside a half signal (13.4)", count_length(), at == 14914 ? 1 : at == 14915 ? 5 : 2);
	}
	start(NTSC);
	w(0x4015, 1);
	sync(&w0, 1, 0x40);
	clk = w0 + 14915;
	w(0x4003, 3 << 3);
	check("the same with the counter at 0", count_length(), 2);
	start(NTSC);
	w(0x4015, 1);
	w(0x4000, 0x20);
	w(0x4003, 7 << 3);
	sync(&w0, 1, 0x40);
	clk = w0 + 14915;
	w(0x4003, 3 << 3);
	check("open: the same with the counter halted", nes.apu.length[0], 2);

	/* open, Q12: in the clock of a signal the signal goes by the old values */
	start(NTSC);
	w(0x4008, 0x05);
	w(0x400b, 0);
	sync(&w0, 1, 0x40);
	clk = w0 + 7459;
	w(0x4008, 0x09);
	check("open: linear counter beside a quarter signal", nes.apu.volume[2], 5);
	start(NTSC);
	sync(&w0, 1, 0x40);
	clk = w0 + 7459;
	w(0x4003, 0);
	check("open: start flag beside a quarter signal", nes.apu.volume[0], 0);
	wait(7458);
	check("open: and it works with the next", nes.apu.volume[0], 15);

	/* INC 4017, 13.5: two writes in neighbouring clocks */
	for (unsigned put = 0; put < 2; put++) {
		start(NTSC);
		w(0x4015, 1);
		w(0x4003, 1 << 3);
		if (put) put_next(); else get_next();
		w0 = clk;
		w(0x4017, 0x80);
		w(0x4017, 0x81);
		wait(10);
		check("open: half signals of two writes (Q8)", nes.apu.length[0], put ? 252 : 253);
		check("where the turn begins", nes.apu.seq_from, w0 + (put ? 5 : 4));
	}
	/* 10.14: the old turn goes on for 3 or 4 clocks, with its signals */
	for (int32_t at = 14908; at < 14918; at++) {
		int32_t z;

		start(NTSC);
		w(0x4015, 1);
		w(0x4003, 1 << 3);
		sync(&w0, 1, 0x40);
		clk = w0 + at;
		z = clk + (clk & 1 ? 3 : 4);
		w(0x4017, 0x00);
		wait(10);
		check("open: the half signal of a turn that is broken off", nes.apu.length[0], z > w0 + 14916 ? 253 : 254);
	}
	done("frame counter: single clocks that were tried on consoles");
}

/* ---------------------------------------------------------------- envelopes, sweeps */

static void test_envelope(void)
{
	static const unsigned regs[3] = { 0x4000, 0x4004, 0x400c }, chan[3] = { 0, 1, 3 };

	for (unsigned k = 0; k < 3; k++)
	for (unsigned v = 0; v < 16; v++)
	for (unsigned loop = 0; loop < 2; loop++) {
		unsigned i = chan[k], q = 0;

		start(NTSC);
		w(0x4017, 0x40);
		w(regs[k], loop << 5 | v);
		w(regs[k] + 3, 0);
		check("before the first quarter signal (5.9)", volume(i), 0);
		halves(1);
		for (; q < 40 * (v + 1); q++) {		/* 5.8 */
			unsigned at = q / (v + 1), want = loop ? 15 - at % 16 : at < 15 ? 15 - at : 0;

			if (!check("decay (5.2, 5.3, 5.8)", volume(i), want))
				break;
			halves(1);
		}
		w(regs[k], 0x10 | 7);
		check("constant (5.5)", volume(i), 7);
		w(regs[k], v | 0x20);
		check("the decay level goes on behind it (5.6)", volume(i), nes.apu.volume[i]);
	}
	/* a new V is used when the divider is loaded the next time (5.7, 12.1) */
	start(NTSC);
	w(0x4017, 0x40);
	w(0x4000, 3);
	w(0x4003, 0);
	halves(2);
	w(0x4000, 0);
	halves(2);
	check("V changed on the way: still 15", volume(0), 15);
	halves(1);
	check("then 14", volume(0), 14);
	halves(1);
	check("then one with each signal", volume(0), 13);
	done("envelopes");
}

static void pulse_set(unsigned i, unsigned t, unsigned sweep)
{
	w(0x4000 + 4 * i, 0xbf);
	w(0x4001 + 4 * i, sweep);
	w(0x4002 + 4 * i, t & 0xff);
	w(0x4003 + 4 * i, 1 << 3 | t >> 8);
	nes.apu.step[i] = 1;			/* where the wave is 1 (3.3) */
}
static void test_sweep(void)
{
	static const unsigned highest[8] = { 0x3ff, 0x555, 0x666, 0x71c, 0x787, 0x7c1, 0x7e0, 0x7f0 };	/* 4.6 */
	static const struct { unsigned t, s, neg, to[2]; } want[] = {					/* 4.3 */
		{ 1000, 3, 0, { 1125, 1125 } }, { 1000, 3, 1, { 874, 875 } }, { 100, 7, 1, { 99, 100 } },
		{ 9, 1, 1, { 4, 5 } }, { 20, 0, 1, { 0, 0 } }, { 1023, 0, 0, { 2046, 2046 } }, { 1024, 0, 0, { 2048, 2048 } } };

	start(NTSC);
	w(0x4017, 0x40);
	w(0x4015, 3);
	for (unsigned i = 0; i < 2; i++) {
		for (unsigned k = 0; k < 7; k++) {
			pulse_set(i, want[k].t, want[k].neg << 3 | want[k].s);
			check("target (4.3)", target(i), want[k].to[i]);
		}
		for (unsigned s = 0; s < 8; s++) {
			pulse_set(i, highest[s], s);
			check("heard (4.6)", pulse(i), 15);
			pulse_set(i, highest[s] + 1, s);
			check("silent (4.6)", pulse(i), 0);
			pulse_set(i, highest[s] + 1, 0x80 | s);
			halves(1);
			check("and then it does not move (4.7)", nes.apu.period[i], highest[s] + 1);
			pulse_set(i, 0x7ff, 8 | s);
			check("heard with negate (4.6)", pulse(i), 15);
		}
		pulse_set(i, 8, 8);
		check("t = 8 is heard (3.7)", pulse(i), 15);
		pulse_set(i, 7, 8);
		check("t = 7 is not", pulse(i), 0);
		pulse_set(i, 7, 0x81);
		halves(3);
		check("and does not move", nes.apu.period[i], 7);
		pulse_set(i, 500, 0x80);
		halves(3);
		check("S = 0 does not move (4.7)", nes.apu.period[i], 500);
		pulse_set(i, 500, 0x01);
		halves(3);
		check("switched off it does not move", nes.apu.period[i], 500);
	}
	/* how often (4.8, 4.9): P + 1 half signals.  The first write finds the divider at 0 */
	for (unsigned p = 0; p < 8; p++) {
		unsigned t = 200, n = 0;

		start(NTSC);
		w(0x4017, 0x40);
		pulse_set(1, t, 0x80 | p << 4 | 4);
		halves(1);
		check("changed with the first half signal, the divider was 0", nes.apu.period[1], t += t >> 4);
		for (unsigned k = 0; k < 4; k++) {
			for (n = 0; nes.apu.period[1] == t && n < 20; n++)
				halves(1);
			check("half signals from change to change (4.8)", n, p + 1);
			check("the new period", nes.apu.period[1], t += t >> 4);
		}
		w(0x4005, 0x80 | 7 << 4 | 4);		/* the divider holds P, not 0 */
		halves(1);
		check("a write loads the divider with the next half signal", nes.apu.sweep[1], 7);
		if (p)
			check("and that one changes nothing (4.9)", nes.apu.period[1], t);
	}
	/* the lower half of the period alone keeps what the sweep made of the upper one (4.12) */
	start(NTSC);
	w(0x4017, 0x40);
	pulse_set(0, 0x1ff, 0x81);
	halves(1);
	check("1FF and its half", nes.apu.period[0], 0x2fe);
	w(0x4002, 0x12);
	check("4002 (4.12)", nes.apu.period[0], 0x212);
	/* 4.14 */
	pulse_set(0, 100, 0x8f);
	pulse_set(1, 100, 0x8f);
	halves(10);
	check("S = 7 downwards, pulse 1", nes.apu.period[0], 90);
	check("S = 7 downwards, pulse 2", nes.apu.period[1], 100);
	done("sweeps");
}

/* ---------------------------------------------------------------- the waves */

static void test_pulse(void)
{
	static const char *const wave[4] = { "01000000", "01100000", "01111000", "10011111" };	/* 3.3 */
	static const unsigned periods[] = { 8, 9, 100, 253, 0x3ff, 0x7ff };

	for (unsigned i = 0; i < 2; i++)
	for (unsigned d = 0; d < 4; d++)
	for (unsigned k = 0; k < 6; k++) {
		unsigned t = periods[k], wrong = 0;
		int32_t from;

		start(k & 1 ? PAL : NTSC);
		w(0x4017, 0x40);
		w(0x4015, 3);
		w(0x4000 + 4 * i, d << 6 | 0x3a);
		w(0x4001 + 4 * i, 8);
		w(0x4002 + 4 * i, t & 0xff);
		w(0x4003 + 4 * i, t >> 8);
		wait(5000);
		w(0x4003 + 4 * i, t >> 8);		/* phase: step 0 for the rest of the step (3.5) */
		for (from = 0; nes.apu.step[i] == 0; from++) {
			wrong += pulse(i) != (wave[d][0] == '1' ? 10 : 0);
			wait(1);
		}
		check("the first step is no longer than the others (3.5)", from <= (int32_t)(2 * (t + 1)), 1);
		for (unsigned c = 0; c < 3 * 16 * (t + 1); c++) {	/* 3.2: 16 (t + 1) clocks are one wave */
			wrong += pulse(i) != (wave[d][(1 + c / (2 * (t + 1))) & 7] == '1' ? 10 : 0);
			wait(1);
		}
		check("clocks with the wrong level (3.2, 3.3)", wrong, 0);
	}
	/* a new period waits for the end of the step (1.7); a new duty does not (3.6) */
	start(NTSC);
	w(0x4015, 1);
	w(0x4000, 0xbf);
	w(0x4001, 8);
	w(0x4002, 0xff);
	w(0x4003, 0);
	wait(100);
	while (nes.apu.timer[0] != 512)
		wait(1);
	w(0x4002, 0x0f);
	check("period changed in a step: it ends as it was", nes.apu.timer[0], 511);
	wait(511);
	check("the next one is new", nes.apu.timer[0], 32);
	check("open: pulses step in \"put\" clocks (Q2)", clk & 1, 0);
	nes.apu.step[0] = 3;
	w(0x4000, 0x7f);
	check("the duty at once", pulse(0), 0);
	done("pulses");
}

static void test_triangle(void)
{
	static const unsigned char wave[32] = { 15, 14, 13, 12, 11, 10, 9, 8, 7, 6, 5, 4, 3, 2, 1, 0,	/* 7.3 */
		0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 };
	static const unsigned periods[] = { 1, 2, 77, 0x7ff };

	for (unsigned k = 0; k < 4; k++) {
		unsigned t = periods[k], wrong = 0;

		start(NTSC);
		w(0x4017, 0x40);
		w(0x4015, 4);
		check("at power on (16.1)", triangle(), 15);
		w(0x4008, 0xff);
		w(0x400a, t & 0xff);
		w(0x400b, t >> 8);
		wait(5000);
		check("stands still until the quarter signal (7.14)", triangle(), 15);
		halves(1);
		while (nes.apu.step[2] != 1)
			wait(1);
		for (unsigned c = 0; c < 3 * 32 * (t + 1); c++) {
			wrong += triangle() != wave[(1 + c / (t + 1)) & 31];
			wait(1);
		}
		check("clocks with the wrong level (7.2, 7.3)", wrong, 0);
		wait((int32_t)(5 * (t + 1)));
		w(0x4015, 0);				/* 7.5 */
		wait(1);
		check("stops where it is", triangle(), 9);
		wait(9999);
		check("and stays there", triangle(), 9);
		w(0x4015, 4);
		w(0x400b, t >> 8);			/* 7.6: the linear counter is still up */
		wait((int32_t)t + 1);
		check("and goes on from there", triangle(), 8);
	}
	start(NTSC);					/* 7.8 */
	w(0x4015, 4);
	w(0x4008, 0xff);
	w(0x400a, 0);
	w(0x400b, 0);
	halves(1);
	for (unsigned c = 0; c < 64; c++) {
		check("period 0: near the mean", triangle(), 7);
		wait(1);
	}
	nes.apu.step[2] = 30;
	wait(3);
	check("one step in each clock (7.2)", nes.apu.step[2], 1);
	/* the linear counter */
	start(NTSC);
	w(0x4017, 0x40);
	w(0x4015, 4);
	w(0x4008, 5);
	w(0x400b, 1 << 3);
	check("the counter waits for the quarter signal (7.9)", nes.apu.volume[2], 0);
	for (unsigned q = 0; q < 8; q++) {
		halves(1);
		check("linear counter (7.10, 7.12)", nes.apu.volume[2], q < 5 ? 5 - q : 0);
	}
	w(0x4008, 0x55);
	w(0x400b, 1 << 3);
	halves(1);
	check("it has 7 bits", nes.apu.volume[2], 0x55);
	halves(85);
	check("and is at 0 again", nes.apu.volume[2], 0);
	w(0x4008, 0x80 | 9);
	halves(3);
	check("the control bit alone loads nothing (7.11)", nes.apu.volume[2], 0);
	w(0x400b, 1 << 3);
	halves(3);
	check("with it the counter is loaded again and again (7.11)", nes.apu.volume[2], 9);
	w(0x4008, 9);
	halves(1);
	check("once more when it is off", nes.apu.volume[2], 9);
	halves(1);
	check("then it counts", nes.apu.volume[2], 8);
	w(0x4008, 0x80);
	w(0x400b, 0);
	halves(1);
	check("80 stops the channel (7.15)", triangle_runs(), 0);
	done("triangle and linear counter");
}

static void test_noise(void)
{
	static const unsigned period[2][16] = {		/* 8.2 */
		{ 4, 8, 16, 32, 64, 96, 128, 160, 202, 254, 380, 508, 762, 1016, 2034, 4068 },
		{ 4, 8, 14, 30, 60, 88, 118, 148, 188, 236, 354, 472, 708, 944, 1890, 3778 } };
	static const unsigned first[2][20] = {		/* 8.8 */
		{ 0x0001, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x0020, 0x0010, 0x0008,
		  0x0004, 0x0002, 0x4001, 0x6000, 0x3000, 0x1800, 0x0c00 },
		{ 0x0001, 0x4000, 0x2000, 0x1000, 0x0800, 0x0400, 0x0200, 0x0100, 0x0080, 0x0040, 0x4020, 0x2010, 0x1008,
		  0x0804, 0x0402, 0x0201, 0x4100, 0x2080, 0x1040, 0x4820 } };

	for (unsigned region = 0; region < 3; region++)
	for (unsigned k = 0; k < 16; k++) {
		unsigned was, n;

		start(region);
		w(0x400e, k);
		wait(9000);
		for (was = nes.apu.noise; nes.apu.noise == was;) wait(1);
		check("open: steps in \"put\" clocks (Q2)", clk & 1, 0);
		for (was = nes.apu.noise, n = 0; nes.apu.noise == was; n++) wait(1);
		check("clocks for a step (8.2)", n, period[region == PAL][k]);
	}
	for (unsigned s = 0; s < 2; s++) {
		unsigned n = 0;

		start(NTSC);
		nes.apu.reg[14] = (uint8_t)(s << 7);
		for (; n < 20; n++) {
			check("the register (8.4, 8.8)", nes.apu.noise, first[s][n]);
			wait(4);
		}
		start(NTSC);
		nes.apu.reg[14] = (uint8_t)(s << 7);
		for (n = 1, wait(4); nes.apu.noise != 1 && n < 40000; n++) wait(4);
		check("length of the ring (8.6)", n, s ? 93 : 32767);
	}
	start(NTSC);
	nes.apu.noise = 0x0737;
	nes.apu.reg[14] = 0x80;
	unsigned n = 1;
	for (wait(4); nes.apu.noise != 0x0737 && n < 40000; n++) wait(4);
	check("the short ring (8.6)", n, 31);
	w(0x4015, 8);
	w(0x400c, 0x1c);
	w(0x400f, 8);
	nes.apu.noise = 0x7ffe;
	check("bit 0 = 0 is heard (8.5)", noise(), 12);
	nes.apu.noise = 1;
	check("bit 0 = 1 is silent", noise(), 0);
	nes.apu.noise = 0x7ffe;
	w(0x4015, 0);
	check("so is length 0", noise(), 0);
	done("noise");
}

/* ---------------------------------------------------------------- the sample channel */

/* A processor that reads in every clock but those of writes[], and the DMA unit of facts/cpu.md 12: how many clocks it
 * takes, and when it read */
static int32_t writes[2];			/* clocks in which the processor writes */
static uint8_t (*rom)(unsigned a);
static int32_t taken, read_at, halt_at;		/* clocks that DMAs took; of the last one: its read, its first clock */
static unsigned read_from;

static uint8_t rom_of_zeros(unsigned a) { (void)a; return 0; }
static uint8_t rom_of_addresses(unsigned a) { return (uint8_t)(a ^ a >> 8); }

static bool wants(void) { apu_to(clk); nes_sounds = 0; return nes.apu.dmc_want && clk >= nes.apu.dmc_when; }
static void dma_clock(void)			/* one clock of the processor, and what a DMA takes in front of it */
{
	bool write = clk == writes[0] || clk == writes[1];
	int32_t from = clk;

	if (wants() && !write) {
		halt_at = clk;
		if (nes.apu.dmc_want == 3) {
			want(0, NEVER);
			clk++;
		} else {
			clk += 2;			/* halt, and one for nothing */
			clk += clk & 1;			/* reads only in "get" clocks */
			read_at = clk;
			read_from = 0x8000u | nes.apu.dmc_at;
			apu_dmc_byte(rom(read_from), clk++);
		}
		taken += clk - from;
	} else if (write && nes.apu.dmc_want == 3 && clk >= nes.apu.dmc_when) {
		want(0, NEVER);
	}
}
static void run(int32_t clocks) { while (clocks--) { dma_clock(); clk++; } apu_to(clk); }
static void run_w(unsigned a, unsigned v) { writes[0] = clk; w(a, v); }

static void sample_start(unsigned region, unsigned mode, unsigned length)
{
	start(region);
	writes[0] = writes[1] = -1;
	w(0x4017, 0x40);
	w(0x4010, mode);
	w(0x4012, 0);
	w(0x4013, length);
	wait(5000);
	taken = 0;
}

/* The next time that the output unit takes a byte: the clock in which it does.  The sample plays and loops */
static int32_t next_take(void)
{
	return nes.apu.now + nes.apu.dmc_timer - 1 + (nes.apu.dmc_bits - 1) * 54;
}

static void test_samples(void)
{
	static const unsigned period[2][16] = {		/* 9.3 */
		{ 428, 380, 340, 320, 286, 254, 226, 214, 190, 160, 142, 128, 106, 84, 72, 54 },
		{ 398, 354, 316, 298, 276, 236, 210, 198, 176, 148, 132, 118, 98, 78, 66, 50 } };
	unsigned level;

	for (unsigned region = 0; region < 3; region++)
	for (unsigned k = 0; k < 16; k++) {
		int32_t last;

		rom = rom_of_zeros;
		sample_start(region, 0x40 | k, 0);
		run_w(0x4015, 0x10);
		run(20000);
		for (last = halt_at; halt_at == last;) run(1);
		for (last = halt_at; halt_at == last;) run(1);
		check("clocks for a byte (9.3, 9.26)", halt_at - last, 8 * period[region == PAL][k]);
		check("a reload tries first in a \"put\" clock (cpu 12.1)", halt_at & 1, 1);
		check("and takes 4 clocks (cpu 12.3)", read_at - halt_at, 3);
	}
	/* levels: the lowest bit first, 2 up or down, no further than 0 and 127 (9.8, 9.10, 9.11) */
	rom = rom_of_addresses;
	sample_start(NTSC, 0x0f, 255);
	w(0x4011, 0xff);
	check("4011 (9.5)", nes.apu.dmc_level, 127);
	level = 127;
	run_w(0x4012, 0x21);
	run_w(0x4015, 0x10);
	while (nes.apu.dmc_silent)
		run(1);
	for (unsigned n = 0; n < 2000; n++) {		/* the byte is in the shift register, its first bit still to come */
		unsigned a = 0xc000 + 0x40 * 0x21 + n, byte = (uint8_t)(a ^ a >> 8);

		for (unsigned k = 0; k < 8; k++) {
			for (int32_t t = nes.apu.dmc_timer; t--;) run(1);
			if (taken)			/* clocks of DMAs are in it, too */
				taken = 0;
			if (byte >> k & 1)
				level += level < 126 ? 2 : 0;
			else
				level -= level > 1 ? 2 : 0;
			if (n == 1000 && k == 7)
				w(0x4011, level = 64);
			if (!check("the level (9.8)", nes.apu.dmc_level, level))
				n = 2000;
		}
	}
	w(0x4011, 1);
	check("4011 does not ask whether a sample plays", nes.apu.dmc_level, 1);
	w(0x4015, 0);
	run(2000);
	level = nes.apu.dmc_level;
	run(2000);
	check("silence keeps the level (9.9)", nes.apu.dmc_level, level);

	/* addresses and lengths (9.6, 9.16) */
	sample_start(NTSC, 0x8f, 4);			/* 65 bytes */
	w(0x4012, 0xff);
	run_w(0x4015, 0x10);
	for (unsigned n = 0; n < 65; n++) {
		int32_t last = read_at;

		check("4015 bit 4 while bytes are to come (9.24)", r(), 0x10);
		while (read_at == last) run(1);
		check("address (9.16: 8000 comes behind FFFF)", read_from, n < 64 ? 0xffc0 + n : 0x8000);
	}
	check("4015 behind the last byte (9.18)", r(), 0x80);
	check("reading leaves it (9.23)", r(), 0x80);
	check("the line", nes.apu.dmc_irq, 1);
	run(5000);
	check("no further byte", nes.apu.dmc_want, 0);
	w(0x4010, 0x8f);
	check("4010 with bit 7 leaves it", r(), 0x80);
	w(0x4010, 0x0f);
	check("4010 without bit 7 clears it (9.2)", r(), 0);
	w(0x4010, 0x8f);
	check("and bit 7 alone does not bring it back (9.2)", r(), 0);
	w(0x4013, 0);
	run_w(0x4015, 0x10);
	run(10);
	check("one byte: over at once (9.19)", r(), 0x80);
	w(0x4015, 0x00);
	check("4015 clears it (9.22)", r(), 0);
	w(0x4010, 0x0f);
	run(2000);
	run_w(0x4015, 0x10);
	run(10);
	check("forbidden: none (9.1)", r(), 0);
	/* loops (9.16, 9.17) */
	sample_start(NTSC, 0xcf, 1);
	run_w(0x4015, 0x10);
	w(0x4013, 2);					/* counts from the next turn on (9.6) */
	for (unsigned n = 0; n < 17 + 33 + 5; n++) {
		int32_t last = read_at;

		while (read_at == last) run(1);
		check("address in a loop", read_from, 0xc000 + (n < 17 ? n : (n - 17) % 33));
	}
	check("a loop has no interrupt, and is always on", r(), 0x10);
	w(0x4010, 0x8f);
	run(40 * 432);
	check("without the bit it ends with an interrupt", r(), 0x80);
	/* switched on again while it plays (9.21), switched off (9.20) */
	sample_start(NTSC, 0x0f, 1);
	run_w(0x4015, 0x10);
	run(3000);
	level = nes.apu.dmc_left;
	w(0x4015, 0x1f);
	check("not started again", nes.apu.dmc_left, level);
	w(0x4015, 0x0f);
	check("switched off at once", r(), 0);
	check("what waits in the buffer is still played", nes.apu.dmc_full, 1);
	run(5000);
	check("then silence", nes.apu.dmc_silent, 1);
	done("sample channel");
}

/* When the DMA unit tries, and how long it takes: the answers of AccuracyCoin */
static void test_requests(void)
{
	int32_t t, d, w0;

	rom = rom_of_zeros;
	/* "DMA Landing on Write" 7 and 8: after a write to 4015 */
	for (unsigned put = 0; put < 2; put++) {
		sample_start(NTSC, 0x4f, 0);
		if (put) put_next(); else get_next();
		w0 = clk;
		run_w(0x4015, 0x10);
		run(20);
		check("load: first try (cpu 12.2)", halt_at - w0, put ? 3 : 4);
		check("load: the read", read_at - w0, put ? 5 : 6);
		check("load: 3 clocks", taken, 3);
	}
	/* 9 and A: a write in the clock of the try puts it off, and then it takes 4 */
	sample_start(NTSC, 0x4f, 0);
	get_next();
	w0 = clk;
	writes[1] = clk + 4;
	run_w(0x4015, 0x10);
	run(20);
	check("load, put off by a write", halt_at - w0, 5);
	check("and then it takes 4 clocks (cpu 12.4)", taken, 4);

	/* "Explicit DMA Abort": a sample plays and loops; it is switched off at clocks around the next request.  D: the clock
	 * of its first try.  Only then does the write fall into the clock D itself if the processor writes there */
	for (int32_t at = -8; at <= 0; at++) {
		static const int want[9] = { 0, 0, 0, 0, 0, 1, 1, 4, 3 };	/* D - 8 ... D */

		sample_start(NTSC, 0x4f, 0);
		run_w(0x4015, 0x10);
		run(3000);
		d = next_take() + 1;
		check("D is a \"put\" clock", d & 1, 1);
		run(d + at - clk);
		taken = 0;
		run_w(0x4015, 0);
		run(40);
		check("switched off beside a request: clocks of the DMA", taken, want[at + 8]);
		run(3000);
		check("and nothing more", taken, want[at + 8]);
		check("4015", r(), 0);
	}
	/* "Implicit DMA Abort": a sample of one byte is started while the buffer is empty, so that its only byte comes just
	 * before or behind the clock in which the output unit takes one.  Once it is the last one, once the sample loops */
	for (unsigned loops = 0; loops < 2; loops++)
	for (int32_t at = -14; at <= 1; at++) {
		/* the clocks of the DMAs in the time around D, behind the first one, which brings the byte.  In a loop: if the
		 * byte is taken at once, the next one is fetched.  A byte that comes in the same clock is not taken (at -7, -6) */
		unsigned want = loops ? (at <= -8 ? 4 : 0) : at == -8 || at == -9;

		sample_start(NTSC, loops ? 0x4f : 0x0f, 0);
		d = next_take() + 1;
		run(d + at - clk);
		taken = 0;
		run_w(0x4015, 0x10);
		run(40);
		check("one byte beside a request: clocks of the second DMA (cpu 12.6)", taken - 3, want);
		if (loops)
			continue;
		run(3000);
		check("and nothing more", taken - 3, want);
	}
	/* the same, and the processor writes in the clock of the try: nothing at all */
	sample_start(NTSC, 0x0f, 0);
	d = next_take() + 1;
	run(d - 9 - clk);
	taken = 0;
	writes[1] = d;
	run_w(0x4015, 0x10);
	run(40);
	check("the DMA of one clock does not wait", taken, 3);
	/* PAL: open (cpu 19.5) */
	sample_start(PAL, 0x0f, 0);
	d = nes.apu.now + nes.apu.dmc_timer + (nes.apu.dmc_bits - 1) * 50;
	run(d - 9 - clk);
	taken = 0;
	run_w(0x4015, 0x10);
	run(40);
	check("open: not on PAL", taken, 3);

	/* "Delta Modulation Channel" L, M, N: switched on as the output unit takes the last byte, in clock T: the request
	 * waits until the unit has noticed.  Afterwards bytes come as if nothing had happened */
	for (int32_t at = -3; at <= 2; at++) {
		sample_start(NTSC, 0x4f, 0);
		run_w(0x4015, 0x10);
		run(3000);
		w(0x4015, 0);
		t = next_take();
		run(t + at - clk);
		taken = 0;
		w0 = clk;
		run_w(0x4015, 0x10);
		run(20);
		if (at == -3) {				/* in time: as if it had never been off */
			check("switched on 3 clocks before T: a reload", halt_at - t, 1);
			check("its clocks", taken, 4);
		} else {
			check("switched on beside T: first try", halt_at - w0, w0 & 1 ? 3 : 4);
			check("its clocks", taken, 3);
		}
		run(t + 430 - clk);
		taken = 0;
		run(10);
		check("the next one comes where it would have", halt_at - t, 433);
	}
	/* "DMC Reload Timing": 4010 is written beside the clock in which the timer starts anew */
	for (int32_t at = -2; at <= 2; at++) {
		start(NTSC);
		w(0x4010, 0x0f);
		wait(2000);
		t = nes.apu.now + nes.apu.dmc_timer - 1;
		clk = t + at;
		w(0x4010, 0x00);
		clk = t + 10;
		apu_to(clk);
		check("the new rate counts at once up to this clock", nes.apu.dmc_timer, (at <= 0 ? 428 : 54) - 9);
	}
	start(NTSC);					/* and the timer passing the number of the old rate is not that clock */
	w(0x4010, 0x00);
	wait(2000);
	while (nes.apu.dmc_timer != 428)
		wait(1);
	w(0x4010, 0x0f);
	while (nes.apu.dmc_timer != 54)
		wait(1);
	w(0x4010, 0x00);
	check("the count under way goes on", nes.apu.dmc_timer, 53);

	/* switched off and on again before the unit noticed anything (INC 4015) */
	for (unsigned put = 0; put < 2; put++) {
		sample_start(NTSC, 0x4f, 0);
		if (put) put_next(); else get_next();
		w(0x4015, 0x10);
		w(0x4015, 0x00);
		check("open: taken back before the first try", nes.apu.dmc_want, put);
		run(100);
		check("open: clocks for it", taken, put ? 3 : 0);
		check("and nothing is to come", nes.apu.dmc_want, 0);
	}
	done("requests of the sample channel, clock by clock");
}

/* ---------------------------------------------------------------- power on, reset */

static void test_power(void)
{
	int32_t c;

	start(NTSC);
	check("4015 (16.1)", peek(0), 0);
	check("noise (16.1)", nes.apu.noise, 1);
	check("level of the samples", nes.apu.dmc_level, 0);
	/* blargg's 09.reset_timing: the first instruction begins in clock 7; reads 29818, 29824 and 29828 clocks later */
	check("flag at 29818", r() | (clk = 7 + 29818, r()), 0);
	clk = 7 + 29824;
	check("flag at 29824", r(), 0x40);
	clk = 7 + 29828;
	check("flag at 29828", r(), 0);
	/* 4017_timing counts 9 to 12 clocks on consoles and lets 6 to 12 pass: here it is 10 */
	start(NTSC);
	for (c = 0; c < 40000 && !(peek(c) & 0x40); c++)
		apu_to(c);
	check("the flag comes first in clock", c, 29828);

	for (unsigned odd = 0; odd < 2; odd++)
	for (unsigned mode = 0; mode < 4; mode++) {
		start(NTSC);
		w(0x4015, 0x1f);
		w(0x4010, 0x8f);
		w(0x4011, 0x55);
		w(0x4000, 0x25);
		w(0x4003, 8);
		w(0x4017, mode << 6);
		w(0x4015, 0x1f);
		wait(40000);
		nes.apu.dmc_irq = 1;
		nes.apu.step[2] = 9;
		nes.apu.noise = 0x1234;
		nes.cpu.odd = (uint8_t)odd;
		apu_reset();
		check("4015 after a reset (16.1)", peek(clk), 0);
		check("no interrupt", nes.apu.seq_irq | nes.apu.dmc_irq, 0);
		check("no request", nes.apu.dmc_want, 0);
		check("bit 0 of 4011 stays (Q16)", nes.apu.dmc_level, 1);
		check("no byte waits (Q16)", nes.apu.dmc_full | !nes.apu.dmc_silent, 0);
		check("the triangle begins anew (Q17)", nes.apu.step[2], 0);
		check("the noise does not", nes.apu.noise, 0x1234);
		check("registers stay", nes.apu.reg[0], 0x25);
		check("the mode of 4017 stays (Q15)", nes.apu.seq_mode, mode & 2 ? 0x80 : 0);
		for (c = clk; c < clk + 29900 && !(peek(c) & 0x40); c += 1)
			if (c == clk + 20) c += 29700;
		if (mode == 0)
			check("the flag", c - clk, 29828 + (int32_t)((clk + (int32_t)odd) & 1));
		if (mode == 2)
			check("no flag in mode 1", c - clk, 29900);
	}
	done("power on and reset");
}

/* ---------------------------------------------------------------- however it is cut */

static int32_t chip_dice(uint32_t clock) { return (int32_t)((clock * 2654435761u >> 20) % 1900) - 100; }

typedef struct { int32_t at; uint8_t reg, v; } write_t;
static write_t plan[6000];
enum { PICTURES = 16 };
static int16_t heard[2][PICTURES * 1000];
static nes_t ends[2][PICTURES];

static void random_plan(unsigned n, int32_t picture)
{
	for (unsigned i = 0; i < n; i++) {
		static const uint8_t often[] = { 0, 1, 2, 3, 4, 5, 6, 7, 8, 10, 11, 12, 14, 15, 16, 17, 18, 19, 21, 21, 21, 23, 23 };

		plan[i].reg = often[roll(sizeof(often))];
		plan[i].v = (uint8_t)roll(256);
		if (plan[i].reg == 21 && roll(4))
			plan[i].v |= 0x1f;
		if (plan[i].reg == 19)
			plan[i].v &= 3;
		plan[i].at = (int32_t)((i + 1) * (uint64_t)PICTURES * (unsigned)picture / (n + 2)) + (int32_t)roll(9);
		if (i && plan[i].at <= plan[i - 1].at)
			plan[i].at = plan[i - 1].at + 1;
	}
}

/* some pictures with the writes of the plan; bytes of samples come 3 clocks behind the request.  how: 0 clock by clock,
 * 1 in random pieces, 2 only where something has to be done.  whole: times are never taken back */
static unsigned play(unsigned how, unsigned n, int32_t picture, unsigned region, int16_t *out, nes_t *end, bool whole)
{
	unsigned k = 0, got = 0;
	int32_t base = 0;

	start(region);
	chip = chip_dice;
	cart.sound = 1;
	for (unsigned f = 0; f < PICTURES; f++) {
		for (clk = whole ? (int32_t)f * picture : 0; clk < picture + (whole ? (int32_t)f * picture : 0); clk++) {
			int32_t now = whole ? clk : clk + base;
			bool mine = k < n && plan[k].at == now;

			if (how == 0 || (how == 1 && roll(50) == 0))
				apu_to(clk);
			if (how ? apu_dma_at() <= clk : nes.apu.dmc_want != 0) {
				apu_to(clk);
				if (nes.apu.dmc_want == 3)
					want(0, NEVER);
				else if (nes.apu.dmc_want && clk >= nes.apu.dmc_when + 3)
					apu_dmc_byte((uint8_t)(nes.apu.dmc_at * 37), clk);
			}
			if (mine) {
				if (plan[k].v == 0x40 && plan[k].reg == 23)
					apu_read(clk);
				else
					apu_write(plan[k].reg, plan[k].v, clk);
				k++;
			}
		}
		apu_to(clk);
		check("apu_fits()", whole || (nes.apu.now == clk && (apu_rebase(clk), apu_fits(&nes.apu))), 1);
		if (!whole) {
			base += clk;
			nes.cpu.odd = (uint8_t)((nes.cpu.odd + clk) & 1);
		}
		if (end)
			end[f] = nes;
		memcpy(out + got, nes_sound, nes_sounds * sizeof(*nes_sound));
		got += nes_sounds;
		nes_sounds = 0;
	}
	return got;
}

static void test_cuts(void)
{
	for (unsigned round = 0; round < 12; round++) {
		int32_t picture = round & 1 ? 29781 : 33247;
		unsigned n = round < 2 ? 0 : 6000 >> (round & 3), region = round % 3, a, b;

		random_plan(n, picture);
		a = play(0, n, picture, region, heard[0], ends[0], false);
		for (unsigned how = 1; how < 3; how++) {
			b = play(how, n, picture, region, heard[1], ends[1], false);
			check("as many samples", b, a);
			check("the same samples, cut in another way", memcmp(heard[0], heard[1], 2 * a), 0);
			for (unsigned f = 0; f < PICTURES; f++)
				if (!check("the same nes.apu", memcmp(&ends[0][f].apu, &ends[1][f].apu, sizeof(apu_t)), 0))
					break;
		}
		b = play(0, n, picture, region, heard[1], NULL, true);
		check("the same samples if no clock is ever taken off", a == b && !memcmp(heard[0], heard[1], 2 * a), 1);
		near("samples in a second", a * (double)(region == PAL ? 1662607 : region == DENDY ? 1773448 : 1789773) /
		     ((double)PICTURES * picture), 32000, 32000. / a);
	}
	/* when will it be?  apu_irq_at() and apu_dma_at() against what happens */
	for (unsigned round = 0; round < 150; round++) {
		int32_t irq, dma, is_irq = NEVER, is_dma = NEVER;

		start(roll(3));
		nes.cpu.odd = (uint8_t)roll(2);
		wait((int32_t)roll(70000));
		w(0x4010, roll(256));
		w(0x4013, 0);
		w(0x4015, roll(2) << 4);
		if (roll(3))
			wait((int32_t)roll(3) ? (int32_t)roll(12) : (int32_t)roll(40000));
		if (nes.apu.dmc_want)
			apu_dmc_byte(0x55, clk);
		if (roll(2))
			w(0x4015, roll(2) << 4);
		if (roll(2))
			w(0x4017, roll(256));
		if (roll(3) == 0)
			w(0x4017, roll(256));
		r();
		clk += 2;
		apu_to(clk);
		if (nes.apu.seq_irq)
			continue;
		irq = apu_irq_at();
		dma = apu_dma_at();
		for (; clk < 200000 && (is_irq == NEVER || is_dma == NEVER); clk++) {
			nes_sounds = 0;
			apu_to(clk + 1);
			if (is_irq == NEVER && nes.apu.seq_irq)
				is_irq = clk;
			if (is_dma == NEVER && nes.apu.dmc_want)
				is_dma = nes.apu.dmc_when;
		}
		check("apu_irq_at()", irq, is_irq);
		check("apu_dma_at()", dma, is_dma);
	}
	for (int32_t at = 29824; at < 29834; at++) {	/* the interrupt is allowed just as the flag would come */
		int32_t irq;

		start(NTSC);
		w(0x4017, 0x40);
		wait(10);
		clk = nes.apu.seq_from + at;
		w(0x4017, 0);
		if (nes.apu.seq_irq)
			continue;
		irq = apu_irq_at();
		while (!nes.apu.seq_irq && clk < 200000)
			wait(1);
		check("apu_irq_at() beside the flag", irq, clk - 1);
	}
	/* states that cannot be */
	start(NTSC);
	check("apu_fits() at power on", apu_fits(&nes.apu), 1);
#define NOT(what) do { apu_t a = nes.apu; a.what; check("apu_fits(" #what ")", apu_fits(&a), 0); } while (0)
	NOT(now = 5); NOT(phase = -1); NOT(phase = 1789773); NOT(window_at = 32); NOT(step[1] = 8); NOT(step[2] = 32);
	NOT(period[1] = 0x800); NOT(volume[3] = 16); NOT(noise = 0); NOT(dmc_level = 128); NOT(dmc_bits = 0);
	NOT(dmc_timer = 0); NOT(timer[3] = 0); NOT(sum[SUM_PULSES] = 1); NOT(sum[SUM_OTHERS] = -1); NOT(sum[4] = 1);
	NOT(filter[1] = 0x7fffffff); NOT(dmc_silent = 2);
	cart.sound = 0;
	NOT(sum[SUM_CARTRIDGE] = 1);
	cart.sound = 1;
	NOT(sum[SUM_CARTRIDGE] = 1 << 24);
	check("apu_fits() with a chip in the cartridge", (nes.apu.sum[SUM_CARTRIDGE] = 1, apu_fits(&nes.apu)), 1);
	cart.sound = 0;
	/* timers longer than any period, and a frame counter that is not where it says */
	NOT(timer[0] = 4097); NOT(timer[1] = 4097); NOT(timer[2] = 2049); NOT(timer[3] = 4069); NOT(dmc_timer = 430);
	NOT(seq_from = -7458); NOT(seq_step = 1);
	NOT(seq_step = 5); NOT(seq_mode = 1); NOT(dmc_want = 4); NOT(dmc_when = 3); NOT(seq_reset = 0);
	done("nothing depends on how the time is cut");
}

/* ---------------------------------------------------------------- the samples, against a calculation in double */

enum { LONG = 60000 };
static double window[2 * LONG + 64];
static int16_t rec[LONG];

/* what the filters do to windows in units of 1 = the whole range: a slow double of everything behind the mixer */
static double fir[19];
static void fir_make(void)
{
	static const double odd[5] = { 10249, -3016, 1353, -637, 243 };

	memset(fir, 0, sizeof(fir));
	fir[9] = 0.5;
	for (int k = 0; k < 5; k++)
		fir[9 + 2 * k + 1] = fir[9 - 2 * k - 1] = odd[k] / 32768;
}
static void exact(const double *win, unsigned samples, double *out)	/* win[-18] and so on must be there */
{
	double low = win[-18], high = win[-18];	/* at rest */

	for (unsigned n = 0; n < samples; n++) {
		double v = 0;

		for (int k = 0; k < 19; k++)
			v += fir[k] * win[(int)(2 * n) + 1 - k];
		low += (v - low) * FADE / 8192;
		out[n] = low - high;
		high += (low - high) * BASS / 16384;
	}
}

static double formula(const double m[5])	/* 14.2 */
{
	double p = m[0] + m[1], x = m[2] / 8227 + m[3] / 12241 + m[4] / 22638;

	return (p > 0 ? 95.88 / (8128 / p + 100) : 0) + (x > 0 ? 159.79 / (1 / x + 100) : 0);
}

/* five channels, in the order of their registers, as the sums of a window hold them */
static void sums_of(const int32_t *five, int32_t *sum)
{
	sum[SUM_PULSES] = five[0] + five[1];
	sum[SUM_OTHERS] = five[2] * LEVEL_TRIANGLE + five[3] * LEVEL_NOISE + five[4] * LEVEL_SAMPLES;
}

#define RANGE 48326.			/* of the samples for the whole range of the console, as the head of ../apu.c says */

static void test_exact(void)
{
	static double out[LONG];
	double worst = 0, sum = 0, worst_mix = 0;

	fir_make();
	/* the curves alone: all combinations of levels that stand still, and means in between */
	for (unsigned n = 0; n < 200000; n++) {
		int32_t s[5], shared[6] = { 0 }, c = 25 + (int32_t)roll(4), v;
		double m[5];

		for (unsigned i = 0; i < 5; i++) {
			int32_t top = i == 4 ? 127 : 15;

			s[i] = n & 1 ? c * (int32_t)roll((unsigned)top + 1) : (int32_t)roll((unsigned)(top * c) + 1);
			if (roll(4) == 0) s[i] = roll(2) ? top * c : 0;
			m[i] = s[i] / (double)c;
		}
		sums_of(s, shared);
		v = mix(shared, c);
		worst_mix = fmax(worst_mix, fabs(v / 13388.958 - formula(m)));
		if (n & 1)				/* the same for every length */
			for (int32_t k = 25; k < 29; k++) {
				int32_t z[5];

				for (unsigned i = 0; i < 5; i++) z[i] = s[i] / c * k;
				sums_of(z, shared);
				check("a level that stands still, windows of all lengths", mix(shared, k), v);
			}
	}
	printf("  the curves of the converters: at most %.6f of the whole range off\n", worst_mix);
	check("the curves of the converters", worst_mix < 0.0003, 1);

	for (unsigned region = 0; region < 3; region++) {
		const double hz = region == PAL ? 1662607 : region == DENDY ? 1773448 : 1789773;
		unsigned windows = 0, samples = 0, in = 0;
		double m[6] = { 0 };

		start(region);
		cart.sound = 1;
		chip = chip_dice;
		for (unsigned i = 0; i < 18; i++)
			window[i] = (nes.apu.window[i]) / 13388.958;
		near("power on: the triangle stands at 15 (14.4)", window[0], 0.24641, 1e-4);
		for (clk = 0; samples < LONG;) {
			static const uint8_t often[] = { 0, 2, 3, 4, 6, 7, 8, 10, 11, 12, 14, 15, 17, 17 };
			unsigned reg = often[roll(sizeof(often))];

			/* the levels of this clock; a write in it is heard from the next one on */
			m[0] += pulse(0); m[1] += pulse(1); m[2] += triangle(); m[3] += noise();
			m[4] += nes.apu.dmc_level;
			m[5] += chip_dice((uint32_t)clk);
			in++;
			if (clk < 2)
				w(clk ? 0x4008 : 0x4015, clk ? 0xff : 0x0f);
			else if (roll(900) == 0)
				w(reg, reg == 3 || reg == 7 || reg == 11 ? roll(8) | 8 : roll(256));
			else
				apu_to(++clk);
			/* windows end where a multiple of hz / 64000 is passed */
			if (clk * 64000. >= (windows + 1) * hz) {
				for (unsigned i = 0; i < 6; i++) m[i] /= in;
				window[18 + windows++] = formula(m) + m[5] * 0.149377 / 1000;
				memset(m, 0, sizeof(m));
				in = 0;
			}
			if (nes_sounds) {
				rec[samples++] = nes_sound[0];
				check("one sample for two windows", windows, 2 * samples);
				nes_sounds = 0;
			}
		}
		exact(window + 18, LONG, out);
		for (unsigned i = 0; i < LONG; i++) {
			double off = fabs(out[i] * RANGE - rec[i]);

			worst = fmax(worst, off);
			sum += off * off;
		}
	}
	printf("  180,000 samples: at most %.2f off, %.2f on the average (root of squares)\n", worst, sqrt(sum / (3 * LONG)));
	check("samples against the exact calculation: 1/4000 of the range", worst < RANGE / 4000, 1);
	check("the average: 1/20000", sqrt(sum / (3 * LONG)) < RANGE / 20000, 1);
	done("samples against a calculation in double");
}

/* ---------------------------------------------------------------- tones, silence, loudness */

static double tone_hz;
static int32_t chip_tone(uint32_t clock)	/* 1000: as loud as a pulse */
{
	return (int32_t)lrint(4000 + 3000 * sin(2 * M_PI * tone_hz * clock / 1789773));
}

/* how large is a tone of f Hz in rec[]? */
static double size_of(const int16_t *s, unsigned n, double f)
{
	double a = 0, b = 0, all = 0;

	for (unsigned i = 0; i < n; i++) {
		double v = 0.5 - 0.5 * cos(2 * M_PI * i / n);

		a += v * s[i] * cos(2 * M_PI * f * i / 32000);
		b += v * s[i] * sin(2 * M_PI * f * i / 32000);
		all += v;
	}
	return 2 * sqrt(a * a + b * b) / all;
}
static void record(unsigned n)			/* rec[] gets so many samples */
{
	for (unsigned i = 0; i < n;) {
		apu_to(clk += 500);
		for (unsigned k = 0; k < nes_sounds && i < n; k++)
			rec[i++] = nes_sound[k];
		nes_sounds = 0;
	}
}
static double response(double f, double at)	/* in dB */
{
	start(NTSC);
	cart.sound = 1;
	chip = chip_tone;
	tone_hz = f;
	wait(200000);
	record(16000);
	return 20 * log10(size_of(rec, 16000, at) / (3000 * 0.149377 / 1000 * RANGE) + 1e-9);
}
static void test_tones(void)
{
	static const double tone[] = { 20, 30, 60, 90, 200, 440, 1000, 2000, 4000, 6000, 8000, 10000, 11000, 12000 };
	double worst = 0, least = 999;

	for (unsigned i = 0; i < sizeof(tone) / sizeof(*tone); i++) {
		double f = tone[i], x = f / 90, got = response(f, f);
		double want = 20 * log10(x / sqrt(1 + x * x) / sqrt(1 + f * f / 14000 / 14000));	/* 15.1, 15.3 */

		near("a tone (15.3)", got, want, 0.13);
		worst = fmax(worst, fabs(got - want));
	}
	printf("  tones of 20 Hz to 12 kHz: within %.3f dB of high pass 90 Hz and low pass 14 kHz\n", worst);
	near("14 kHz", response(14000, 14000), -4.1, 0.15);
	for (double f = 20000; f < 32000; f += 750)	/* they come out at 32000 - f */
		least = fmin(least, -response(f, 32000 - f));
	printf("  tones of 20 kHz to 32 kHz: what comes out below 12 kHz is at least %.1f dB down\n", least);
	check("what the samples cannot hold (at least 45 dB)", least >= 45, 1);

	/* above 32 kHz only the windows help; what the chip itself makes up there */
	static const struct { const char *what; unsigned t; double f, at; } up[] = {
		{ "triangle, period 0 (55,930 Hz)", 0, 55930.4, 8069.6 }, { "triangle, period 1 (27,965 Hz)", 1, 27965.2, 4034.8 } };
	for (unsigned i = 0; i < 2; i++) {
		start(NTSC);
		w(0x4015, 4);
		w(0x4008, 0xff);
		w(0x400a, up[i].t);
		w(0x400b, 0);
		halves(1);
		wait(1000000);
		record(16000);
		double size = size_of(rec, 16000, up[i].at);
		printf("  %s: leaves %.1f at %.0f Hz\n", up[i].what, size, up[i].at);
		check("a triangle that nobody hears", size < (i ? 30 : 0.01), 1);
	}
	done("the response of the filters");
}

static void test_silence(void)
{
	for (unsigned region = 0; region < 3; region++)
	for (unsigned k = 0; k < 24; k++) {
		unsigned last = 0, n = 0;

		start(region);
		w(0x4015, 0x0f);
		w(0x4000, 0xbf);
		w(0x4001, 8);
		w(0x4002, 0xfd);
		w(0x4003, 8);
		w(0x4008, 0xff);
		w(0x400a, k * 10 + 50);
		w(0x400b, 8);
		w(0x400c, 0x3f);
		w(0x400e, 3);
		w(0x400f, 8);
		w(0x4011, k * 5);
		halves(1);
		check("before the first sample: nothing", nes.apu.filter[0] >> 13 == nes.apu.filter[1] >> 14 || n, 1);
		wait(100000 + (int32_t)k * 777);
		if (k & 1)
			w(0x4015, 0);			/* all stand still, the triangle where it is */
		else {
			w(0x4000, 0x30);
			w(0x400c, 0x30);
			w(0x400a, 0);			/* its period 0: the way of some games to stop it */
			w(0x400b, 8);
		}
		record(40000);
		for (unsigned i = 0; i < 40000; i++)
			if (rec[i])
				last = i;
		check("silence is 0 after a second at most", last < 32000, 1);
		n = last;
	}
	start(NTSC);
	record(2000);
	for (unsigned i = 0; i < 2000; i++)
		check("no knock at power on", rec[i], 0);
	done("silence");
}

static void test_loudness(void)
{
	double peak = 0, all = 0, m[5] = { 15, 15, 15, 15, 127 };
	static double in[2 * 4000 + 64], out[4000], g[2 * 4000];

	near("the whole range is 1 (14.4)", formula(m), 1.0, 1e-5);
	/* The worst that windows between nothing and everything can do: what one window gives to each later sample, and all
	 * of those that have the same sign together */
	fir_make();
	for (unsigned phase = 0; phase < 2; phase++) {
		memset(in, 0, sizeof(in));
		in[18 + 200 + phase] = 1;
		exact(in + 18, 4000, out);
		for (unsigned i = 0; i < 4000; i++)
			g[2 * i + phase] = out[i];
	}
	for (unsigned i = 0; i < 8000; i++)
		all += fabs(g[i]) / 2;
	printf("  the whole range: %.0f; the most that the worst sound would reach: %.0f\n", RANGE, all * RANGE);
	check("the range fits into 16 bits", RANGE < 65535, 1);
	/* from nothing to full and back: the sample channel; the four others; all, which is cut off and does not turn over.
	 * formula() says how large the jump is, and the filter of 19 taps goes beyond it by less than 1/10 */
	for (unsigned who = 1; who < 4; who++) {
		static const char *const name[] = { "", "sample channel", "the four others", "all five" };
		double v[5];
		int top = 0, low = 0;

		start(NTSC);
		for (unsigned i = 0; i < 2 * 64000; i++) {
			int32_t five[5];

			for (unsigned k = 0; k < 5; k++)
				five[k] = i >= 32000 && i < 96000 && (who & (k == 4 ? 1 : 2)) ? (int32_t)m[k] * 28 : 0;
			sums_of(five, nes.apu.sum);
			nes.apu.phase = 28 * 64000;
			window_ends();
			if (nes_sounds && i >= 31000) {
				top = nes_sound[0] > top ? nes_sound[0] : top;
				low = nes_sound[0] < low ? nes_sound[0] : low;
			}
			nes_sounds = 0;
		}
		for (unsigned k = 0; k < 5; k++)
			v[k] = who & (k == 4 ? 1 : 2) ? m[k] : 0;
		printf("  %s from nothing to full and back: %d and %d\n", name[who], top, low);
		if (who < 3) {
			check("it fits", top < 32767 && low > -32768, 1);
			check("and is as large as the formula says", top > formula(v) * RANGE * 0.9 && top < formula(v) * RANGE * 1.1, 1);
			check("up as far as down", abs(top + low) < 20, 1);
		} else {
			check("it is cut off", top, 32767);
			check("and does not turn over", low, -32768);
		}
	}
	/* a pulse at full volume in the middle of everything */
	start(NTSC);
	w(0x4015, 1);
	w(0x4000, 0xbf);
	w(0x4001, 8);
	w(0x4002, 0x6f);				/* 998.8 Hz */
	w(0x4003, 8);
	wait(500000);
	record(16000);
	for (unsigned i = 0; i < 16000; i++)
		peak += rec[i] * (double)rec[i] / 16000;
	printf("  one pulse of 999 Hz at full volume: %.0f (root of squares)\n", sqrt(peak));
	near("its fundamental: 2 / pi of 0.14938 of the range", size_of(rec, 16000, 998.76), 2 / M_PI * 0.14938 * RANGE, 25);
	/* a cartridge that is far too loud is cut off and does not turn over */
	start(NTSC);
	cart.sound = 1;
	chip = chip_tone;
	tone_hz = 300;
	for (unsigned k = 0; k < 200; k++) {
		int32_t s[6] = { 0, 0, 0, 0, 0, (int32_t)(roll(2) ? 1 : -1) * (int32_t)roll(1 << 24) };
		int32_t v = mix(s, 28);

		check("a chip that is too loud", v == 32767 || v == -32768 || labs(v - (long)(2. * s[5] / 28)) <= 1, 1);
	}
	done("loudness");
}

int main(void)
{
	test_length();
	test_frame_clocks();
	test_frame_edges();
	test_envelope();
	test_sweep();
	test_pulse();
	test_triangle();
	test_noise();
	test_samples();
	test_requests();
	test_power();
	if (failed) {			/* what follows takes longer, and would only say it once more */
		printf("apu: %u checks, %u wrong; cuts, samples and loudness not looked at\n", checks, failed);
		return 1;
	}
	test_cuts();
	test_exact();
	test_tones();
	test_silence();
	test_loudness();
	printf("apu: %u checks, %u wrong\n", checks, failed);
	return failed != 0;
}
