/* SPDX-License-Identifier: MIT
 *
 * test/machine.c: small programs for the machine, one or more for each fact that a game could notice.  They run in the
 * simple machine and in the fast one, and have to leave the same numbers.  What is expected stands here as a number or
 * a small formula from facts/machine.md, or facts/cpu.md with c in front.
 *
 *   gcc -std=gnu11 -I. -o t test/machine.c machine.c lcd.c lcd_rgb.c sound.c cart.c
 *   gcc -std=gnu11 -I. -o t test/machine.c machine_fast.c cpu_run.c test/lcd_slow.c lcd_rgb.c sound.c cart.c
 *
 * The states made by chance are worth more with -fsanitize=address,undefined, and more of them: t 50.
 *
 * A program is a row of bytes from 0150 on.  It writes what it finds to FF90 and up, and A5 to FFFE when it is ready.
 * M0 is the M-cycle in which the program writes DIV; M1, M2 ... are those behind it, as in facts/machine.md.
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../fast.h"

extern fast_t fast __attribute__((weak));		/* there is none in the simple machine */

static unsigned long looks, wrong, group_looks, group_wrong;
static const char *kind;				/* which machine, for messages */

static void is(int line, const char *what, long got, long want)
{
	looks++;
	if (got == want)
		return;
	if (++wrong <= 40)
		printf("line %d, %s: %s is %ld (%lx), not %ld (%lx)\n", line, kind, what, got, got, want, want);
	if (getenv("FIRST"))					/* for test/mutants.sh */
		exit(1);
}
#define IS(got, ...) is(__LINE__, #got, (long)(got), (long)(__VA_ARGS__))
static void group(const char *name)
{
	printf("%-12s %6lu tests, %lu wrong\n", name, looks - group_looks, wrong - group_wrong);
	group_looks = looks;
	group_wrong = wrong;
}

/* ---------------------------------------------------------------- programs */

static uint8_t file[0x10000], room[0x10000] __attribute__((aligned(0x1000)));
static unsigned at, out;				/* where the next byte of the program goes, and the next result */
static int no_logo;
static int m;						/* 0 DMG, 1 CGB, 2 CGB in double speed */
#define EACH_MACHINE for (m = 0; m < 3; m++)
#define HIGH(a) (gb.high[(a) & 0xff])
#define R(i) HIGH(0x90 + (i))				/* result i */

static void put(const uint8_t *p, unsigned n)
{
	memcpy(file + at, p, n);
	at += n;
}
#define P(...) put((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

/* LD A; LDH (reg),A: 5 M, writes in the last */
static void io(unsigned reg, unsigned v) { P(0x3e, (uint8_t)v, 0xe0, (uint8_t)reg); }
static void nops(unsigned n) { while (n--) P(0x00); }
/* n M-cycles; B and the flags are lost if it is more than 8 */
static void waits(unsigned n)
{
	while (n > 8) {					/* LD B,k; DEC B; JR NZ: 4 * k + 1 */
		const unsigned k = (n - 1) / 4 > 256 ? 256 : (n - 1) / 4;

		P(0x06, (uint8_t)k, 0x05, 0x20, 0xfd);
		n -= 4 * k + 1;
	}
	nops(n);
}
static void keep(void) { P(0xe0, (uint8_t)out++); }			/* A is the next result: 3 M */
static void look(unsigned reg) { P(0xf0, (uint8_t)reg); keep(); }	/* LDH A,(reg): it reads in the third M */
static void far_look(unsigned a) { P(0xfa, (uint8_t)a, (uint8_t)(a >> 8)); keep(); }	/* in the fourth */
static void store(unsigned a, unsigned v) { P(0x3e, (uint8_t)v, 0xea, (uint8_t)a, (uint8_t)(a >> 8)); }	/* 6 M */
static void end(void) { P(0xf3, 0x3e, 0xa5, 0xe0, 0xfe, 0x18, 0xfe); }
static void div_0(void) { P(0xe0, 0x04); }				/* its last M-cycle is M0 */
/* the program goes on at another place */
static void jump(unsigned a) { P(0xc3, (uint8_t)a, (uint8_t)(a >> 8)); at = a; }
/* what is at an interrupt's address; the program goes on where it was */
static void vector(unsigned a, const uint8_t *p, unsigned n)
{
	const unsigned was = at;

	at = a;
	put(p, n);
	at = was;
}
#define VECTOR(a, ...) vector(a, (const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

static void twice(void)					/* the other speed [c11.3] */
{
	P(0xf3, 0xaf, 0xe0, 0xff, 0xe0, 0x0f);
	io(0x00, 0x30);
	io(0x4d, 1);
	P(0x10, 0x00);
}
/* a cartridge with MBC1 and 8 KiB of RAM; each 256 bytes of the program from 1000 on begin with their number */
static void fresh_plain(void)
{
	static const char logo[] = "\xce\xed\x66\x66\xcc\x0d\x00\x0b\x03\x73\x00\x83\x00\x0c\x00\x0d\x00\x08\x11\x1f\x88\x89"
		"\x00\x0e\xdc\xcc\x6e\xe6\xdd\xdd\xd9\x99\xbb\xbb\x67\x63\x6e\x0e\xec\xcc\xdd\xdc\x99\x9f\xbb\xb9\x33\x3e";

	memset(file, 0, sizeof(file));
	if (!no_logo)					/* then nothing is in the video memory */
		memcpy(file + 0x104, logo, 48);
	file[0x143] = m ? 0xc0 : 0;
	file[0x147] = 3;
	file[0x149] = 2;
	file[0x14d] = 1;
	for (unsigned a = 0x40; a <= 0x60; a += 8)
		file[a] = 0xd9;
	at = 0x100;
	out = 0x90;
	jump(0x150);
}
static void fresh(void)
{
	fresh_plain();
	if (m == 2)
		twice();
	P(0xaf, 0xe0, 0x40, 0xe0, 0x0f);			/* the LCD is off, and nothing waits */
}
static uint8_t held;					/* buttons */
static uint8_t cart_type;
static const char *put_in(void)
{
	const char *no;

	if (cart_type)
		file[0x147] = cart_type;
	no = cart_load(file, sizeof(file), room);
	if (no)
		return no;
	cart_first();
	gb_power();
	return 0;
}
/* A run; the state must be one that fits, and nothing that counts may be outside of it: it goes out and comes back.
 * And the run must end where the comment at gb_frame() in gb.h says */
static int line_of_run;
static void a_run(void)
{
	static uint8_t state[sizeof(gb_t)];
	const uint32_t end = gb.run_end;
	const int still = gb.cpu.halted == HALT_STOP;

	gb.pressed = held;
	gb_frame();
	cart_run();
	gb_sounds = 0;
	looks++;
	if (!gb_fits(&gb))
		is(line_of_run, "a state fits", 0, 1);
	if (!still && gb.cpu.halted != HALT_STOP) {
		const int32_t late = (int32_t)(gb.clock - gb.lcd.dot - end), half = DOTS_FRAME / 2;
		const int line = gb.lcd.line, most = gb.cgb ? 4200 : 30;	/* an instruction with a GDMA is a long one */

		/* LCD off: perhaps it was on when the time was over, and then the run went on to find a vertical blank */
		if (!(gb.lcd.lcdc & 0x80) ? late < 0 || late > half + most :
		    line == 144 ? late < -half || late > half + DOTS_LINE + most :
		    late < -DOTS_LINE || late > most + 2 * DOTS_LINE || (line < 144 && (144 - line) * DOTS_LINE <= half))
			is(line_of_run, "the end of a run: line", line, late);
	}
	memcpy(state, &gb, sizeof(gb));
	gb_power();
	memcpy(&gb, state, sizeof(gb));
	/* the pages may be of another game: nobody may use them any more.  (No instruction begins in 8000-9FFF, ever) */
	for (unsigned n = 0; &fast && n < 15 && HIGH(0xfe) != 0xa5; n++) {
		static uint8_t other[0x1000] __attribute__((aligned(0x1000)));

		fast.rd[n] = fast.wr[n] = (uint8_t *)((uintptr_t)other - (n << 12));
		if ((n & 14) != 8)
			fast.code[n] = fast.edge[n] = fast.rd[n];
	}
	gb_loaded();
}
static void runs(unsigned n)				/* for programs that do not come to their end */
{
	put_in();
	while (n--)
		a_run();
}
static uint32_t run_length = 3000;			/* short ones: most programs are */
static void run_(int line)
{
	unsigned n = 0;

	line_of_run = line;
	end();
	put_in();
	while (HIGH(0xfe) != 0xa5 && n++ < 600) {
		gb.run_end = gb.clock + run_length;
		a_run();
	}
	if (n > 600)
		is(line, "the program comes to its end", 0, 1);
}
#define RUN() run_(__LINE__)

/* How many M-cycles does code take?  TIMA counts every fourth; with 0, 1, 2 and 3 NOPs before it is read the sum of the
 * four numbers is the M-cycle of the read, if it began with 0 in M0.  BEFORE: done before M0.  Up to 1000 M-cycles */
#define TOOK_(line, want, BEFORE, CODE) do { \
	long sum_ = 0; \
	for (unsigned n_ = 0; n_ < 4; n_++) { \
		fresh(); BEFORE; io(0x07, 5); P(0xaf); div_0(); P(0xe0, 0x05); CODE; nops(n_); look(0x05); RUN(); \
		sum_ += gb.high[(out - 1) & 0xff]; \
	} \
	is(line, "the time of " #CODE, sum_ - 6, want); \
} while (0)
#define TOOK(want, BEFORE, CODE) TOOK_(__LINE__, want, BEFORE, CODE)

/* ---------------------------------------------------------------- what the boot program leaves, and the registers */

static void registers(void)
{
	static const struct { uint8_t reg, dmg, cgb; } begin[] = {		/* [3.2]; DIV, STAT, LY: below */
		{ 0x00, 0xcf, 0xcf }, { 0x01, 0x00, 0x00 }, { 0x02, 0x7e, 0x7f }, { 0x03, 0xff, 0xff }, { 0x05, 0x00, 0x00 },
		{ 0x06, 0x00, 0x00 }, { 0x07, 0xf8, 0xf8 }, { 0x08, 0xff, 0xff }, { 0x0e, 0xff, 0xff }, { 0x0f, 0xe1, 0xe1 },
		{ 0x10, 0x80, 0x80 }, { 0x11, 0xbf, 0xbf }, { 0x12, 0xf3, 0xf3 }, { 0x13, 0xff, 0xff }, { 0x14, 0xbf, 0xbf },
		{ 0x15, 0xff, 0xff }, { 0x16, 0x3f, 0x3f }, { 0x17, 0x00, 0x00 }, { 0x18, 0xff, 0xff }, { 0x19, 0xbf, 0xbf },
		{ 0x1a, 0x7f, 0x7f }, { 0x1b, 0xff, 0xff }, { 0x1c, 0x9f, 0x9f }, { 0x1e, 0xbf, 0xbf }, { 0x1f, 0xff, 0xff },
		{ 0x20, 0xff, 0xff }, { 0x21, 0x00, 0x00 }, { 0x22, 0x00, 0x00 }, { 0x23, 0xbf, 0xbf }, { 0x24, 0x77, 0x77 },
		{ 0x25, 0xf3, 0xf3 }, { 0x26, 0xf1, 0xf1 }, { 0x27, 0xff, 0xff }, { 0x2f, 0xff, 0xff }, { 0x40, 0x91, 0x91 },
		{ 0x42, 0x00, 0x00 }, { 0x43, 0x00, 0x00 }, { 0x45, 0x00, 0x00 }, { 0x46, 0xff, 0x00 }, { 0x47, 0xfc, 0xfc },
		{ 0x48, 0xff, 0x00 }, { 0x49, 0xff, 0x00 }, { 0x4a, 0x00, 0x00 }, { 0x4b, 0x00, 0x00 }, { 0x4c, 0xff, 0xff },
		{ 0x4d, 0xff, 0x7e }, { 0x4e, 0xff, 0xff }, { 0x4f, 0xff, 0xfe }, { 0x50, 0xff, 0xff }, { 0x51, 0xff, 0xff },
		{ 0x54, 0xff, 0xff }, { 0x55, 0xff, 0xff }, { 0x56, 0xff, 0x3e }, { 0x57, 0xff, 0xff }, { 0x67, 0xff, 0xff },
		{ 0x68, 0xff, 0xc8 }, { 0x6a, 0xff, 0xd0 }, { 0x6c, 0xff, 0xfe }, { 0x6d, 0xff, 0xff }, { 0x6f, 0xff, 0xff },
		{ 0x70, 0xff, 0xf8 }, { 0x71, 0xff, 0xff }, { 0x72, 0xff, 0x00 }, { 0x73, 0xff, 0x00 }, { 0x74, 0xff, 0x00 },
		{ 0x75, 0xff, 0x8f }, { 0x76, 0xff, 0x00 }, { 0x77, 0xff, 0x00 }, { 0x78, 0xff, 0xff }, { 0x7f, 0xff, 0xff },
		{ 0xff, 0x00, 0x00 },
	};
	static const struct { uint8_t reg, v, dmg, cgb; } rw[] = {		/* written, then read at once [3.1, 3.2] */
		{ 0x00, 0x00, 0xcf, 0xcf }, { 0x00, 0xff, 0xff, 0xff }, { 0x00, 0x10, 0xdf, 0xdf }, { 0x01, 0xa5, 0xa5, 0xa5 },
		{ 0x01, 0x5a, 0x5a, 0x5a }, { 0x02, 0x00, 0x7e, 0x7c }, { 0x02, 0xff, 0xff, 0xff }, { 0x02, 0x02, 0x7e, 0x7e },
		{ 0x02, 0x01, 0x7f, 0x7d }, { 0x02, 0x80, 0xfe, 0xfc }, { 0x03, 0x00, 0xff, 0xff }, { 0x04, 0xff, 0x00, 0x00 },
		{ 0x05, 0xa5, 0xa5, 0xa5 }, { 0x06, 0x5a, 0x5a, 0x5a }, { 0x07, 0x00, 0xf8, 0xf8 }, { 0x07, 0x03, 0xfb, 0xfb },
		{ 0x07, 0xfc, 0xfc, 0xfc }, { 0x08, 0x00, 0xff, 0xff }, { 0x0e, 0x00, 0xff, 0xff }, { 0x0f, 0x00, 0xe0, 0xe0 },
		{ 0x0f, 0xff, 0xff, 0xff }, { 0x0f, 0xea, 0xea, 0xea }, { 0x4c, 0x00, 0xff, 0xff }, { 0x4d, 0xff, 0xff, 0x7f },
		{ 0x4d, 0xfe, 0xff, 0x7e }, { 0x4e, 0x00, 0xff, 0xff }, { 0x4f, 0x01, 0xff, 0xff }, { 0x4f, 0xfe, 0xff, 0xfe },
		{ 0x50, 0x00, 0xff, 0xff }, { 0x51, 0x00, 0xff, 0xff }, { 0x52, 0x00, 0xff, 0xff }, { 0x53, 0x00, 0xff, 0xff },
		{ 0x54, 0x00, 0xff, 0xff }, { 0x56, 0xff, 0xff, 0xff }, { 0x56, 0x00, 0xff, 0x3e }, { 0x56, 0x81, 0xff, 0xbf },
		{ 0x56, 0x40, 0xff, 0x7e }, { 0x57, 0x00, 0xff, 0xff }, { 0x6c, 0xff, 0xff, 0xff }, { 0x6c, 0x00, 0xff, 0xfe },
		{ 0x6d, 0x00, 0xff, 0xff }, { 0x70, 0xff, 0xff, 0xff }, { 0x70, 0x00, 0xff, 0xf8 }, { 0x70, 0x05, 0xff, 0xfd },
		{ 0x71, 0x00, 0xff, 0xff }, { 0x72, 0xa5, 0xff, 0xa5 }, { 0x73, 0x5a, 0xff, 0x5a }, { 0x74, 0xa6, 0xff, 0xa6 },
		{ 0x75, 0xff, 0xff, 0xff }, { 0x75, 0x00, 0xff, 0x8f }, { 0x75, 0x5f, 0xff, 0xdf }, { 0x76, 0xff, 0xff, 0x00 },
		{ 0x78, 0x00, 0xff, 0xff }, { 0x7f, 0x00, 0xff, 0xff }, { 0xff, 0xff, 0xff, 0xff }, { 0xff, 0x00, 0x00, 0x00 },
		{ 0xff, 0xe5, 0xe5, 0xe5 }, { 0x80, 0x77, 0x77, 0x77 },
	};
	static const uint8_t first[2][10] = {					/* AF BC DE HL SP at 0100 [c12.1] */
		{ 0x01, 0xb0, 0x00, 0x13, 0x00, 0xd8, 0x01, 0x4d, 0xff, 0xfe },
		{ 0x11, 0x80, 0x00, 0x00, 0xff, 0x56, 0x00, 0x0d, 0xff, 0xfe },
	};

	for (m = 0; m < 2; m++) {
		kind = m ? "CGB" : "DMG";
		for (unsigned i = 0; i < sizeof(begin) / sizeof(*begin); i++) {
			fresh_plain();
			look(begin[i].reg);
			RUN();
			is(__LINE__, "a register at the start", begin[i].reg << 8 | R(0),
			   begin[i].reg << 8 | (m ? begin[i].cgb : begin[i].dmg));
		}
		for (unsigned i = 0; i < sizeof(rw) / sizeof(*rw); i++) {
			fresh();
			io(rw[i].reg, rw[i].v);
			look(rw[i].reg);
			RUN();
			is(__LINE__, "a register written", rw[i].reg << 8 | R(0), rw[i].reg << 8 | (m ? rw[i].cgb : rw[i].dmg));
		}
		/* the processor's: LD (C000),SP; LD SP,C00A; PUSH all */
		fresh_plain();
		P(0x08, 0x00, 0xc0, 0x31, 0x0a, 0xc0, 0xe5, 0xd5, 0xc5, 0xf5);
		RUN();
		IS(gb.wram[1], first[m][8]);
		IS(gb.wram[0], first[m][9]);
		for (unsigned i = 0; i < 8; i++)
			is(__LINE__, "a register of the processor", i << 8 | gb.wram[2 + (i ^ 1)], i << 8 | first[m][i]);
		if (!m) {					/* no sum in the head, no H and C [c12.2] */
			fresh_plain();
			file[0x14d] = 0;
			P(0xf5, 0xc1, 0x79);
			keep();
			RUN();
			IS(R(0), 0x80);
		}
		/* the counter: a read 13 M-cycles behind the fetch at 0100 is the first to find AC, on the CGB 24 and 1F
		 * [1.5, 1.6] */
		for (unsigned k = 0; k < 2; k++) {
			fresh_plain();
			nops((m ? 24 : 13) - 2 - 4 - 1 + k);	/* JP; then LDH reads in its third */
			look(0x04);
			RUN();
			IS(R(0), (m ? 0x1e : 0xab) + k);
		}
		/* the logo in the video memory [9.4] */
		fresh_plain();
		P(0xaf, 0xe0, 0x40);
		far_look(0x8010); far_look(0x8012); far_look(0x8011); far_look(0x8014); far_look(0x8018);	/* CE: F0 FC */
		far_look(0x8190); far_look(0x8194); far_look(0x9904); far_look(0x9910); far_look(0x992f);
		RUN();
		IS(R(0), 0xf0); IS(R(1), 0xf0); IS(R(2), 0); IS(R(3), 0xfc); IS(R(4), 0xfc);
		IS(R(5), 0x3c); IS(R(6), 0xb9); IS(R(7), m ? 0 : 1); IS(R(8), m ? 0 : 0x19); IS(R(9), m ? 0 : 0x18);
	}
	group("registers");
}

/* bytes of an instruction [c, chapter 4] */
static unsigned length(unsigned op)
{
	static const uint8_t two[] = { 0x06, 0x0e, 0x10, 0x16, 0x18, 0x1e, 0x20, 0x26, 0x28, 0x2e, 0x30, 0x36, 0x38, 0x3e,
		0xc6, 0xcb, 0xce, 0xd6, 0xde, 0xe0, 0xe6, 0xe8, 0xee, 0xf0, 0xf6, 0xf8, 0xfe };
	static const uint8_t three[] = { 0x01, 0x08, 0x11, 0x21, 0x31, 0xc2, 0xc3, 0xc4, 0xca, 0xcc, 0xcd, 0xd2, 0xd4, 0xda,
		0xdc, 0xea, 0xfa };

	return memchr(two, (int)op, sizeof(two)) ? 2 : memchr(three, (int)op, sizeof(three)) ? 3 : 1;
}

static void memory(void)
{
	for (m = 0; m < 2; m++) {
		kind = m ? "CGB" : "DMG";
		/* The cartridge's: its RAM off and on, banks, and instructions that begin in one place and end in another: LD A,n
		 * with n in the next bank, or in the video memory */
		fresh(); store(0x0000, 0x0a); store(0xa000, 0x77); far_look(0xa000);
		waits(1000);						/* a new run: all pages are looked up */
		store(0x0000, 0x00); far_look(0xa000); store(0xa000, 0x55);
		store(0x0000, 0x0a); far_look(0xa000);
		store(0x8000, 0x66); store(0x8001, 0xc9);
		file[0x3fff] = 0x3e;
		for (unsigned n = 1; n < 4; n++) {
			file[n * 0x4000] = (uint8_t)(0x10 + n); file[n * 0x4000 + 1] = 0xc9; file[n * 0x4000 + 0x3fff] = 0x3e;
			store(0x2000, n); far_look(0x4000);
			P(0xcd, 0xff, 0x3f); keep();
			P(0xcd, 0xfd, 0x3f); keep();
			P(0xcd, 0xff, 0x7f); keep();
		}
		RUN();
		IS(R(0), 0x77); IS(R(1), 0xff); IS(R(2), 0x77);
		for (unsigned n = 1; n < 4; n++) {
			IS(R(4 * n - 1), 0x10 + n); IS(R(4 * n), 0x10 + n); IS(R(4 * n + 1), 0x10 + n); IS(R(4 * n + 2), 0x66);
		}
		/* cpu_run() in assembly reads on over the end of a page, and this one in C does not: so the promise of fast.h is
		 * looked at.  Bank 3 lies behind 3FFF now, the video memory behind 7FFF */
		if (&fast) {
			IS(fast.code[3] != 0, 0); IS(fast.edge[3] == fast.rd[3], 1);
			IS(fast.code[7] != 0, 0); IS(fast.edge[7] == fast.rd[7], 1);
			IS(fast.code[2] == fast.rd[2], 1); IS(fast.code[4] == fast.rd[4], 1); IS(fast.code[6] == fast.rd[4], 1);
			fresh(); file[0x3fff] = 0x3e; store(0x2000, 3); store(0x2000, 1);
			RUN();
			/* bank 1 is behind it; the other ends with 00 */
			IS(fast.code[3] == fast.rd[3], 1); IS(fast.code[7] == fast.rd[7], 1);
			/* whatever stands before a RET at the end: can a program run over it, in any way to read the bytes? */
			for (unsigned i = 0; i < 1024 && !m; i++) {
				const unsigned op = i & 255, n = i >> 8;	/* the third last byte, the last but one, the last */
				const unsigned l = length(op);

				if (n == 3)
					continue;
				fresh(); memset(file + 0x3ffd, 0xc9, 3); file[0x3ffd + n] = (uint8_t)op; store(0x2000, 2);
				RUN();
				is(__LINE__, "a program can run over the end", (long)i << 1 | !fast.code[3], (long)i << 1 |
				   (n == 2 ? op != 0xc9 && op != 0xd9 && op != 0xe9 && (op & 0xc7) != 0xc7 :
				    n == 1 ? (l == 2 && op != 0x18) || l == 3 : l == 3 && op != 0xc3));
			}
		}
		fresh();
		store(0xc123, 0x11); store(0xd123, 0x22);
		far_look(0xe123); far_look(0xf123);			/* [2.5] */
		store(0xfdff, 0x33); store(0xefff, 0x44);
		far_look(0xddff); far_look(0xcfff);
		store(0xfea5, 0x55);					/* [2.8, 2.10] */
		far_look(0xfea5); far_look(0xfeff); far_look(0xfeb0);
		store(0xfe9f, 0x66); far_look(0xfe9f); far_look(0xfe9e);
		RUN();
		IS(R(0), 0x11); IS(R(1), 0x22); IS(R(2), 0x33); IS(R(3), 0x44);
		IS(R(4), m ? 0xaa : 0); IS(R(5), m ? 0xff : 0); IS(R(6), m ? 0xbb : 0); IS(R(7), 0x66); IS(R(8), 0);
		/* the banks of the work memory, and their echo [2.5, 3.6] */
		fresh();
		for (unsigned i = 0; i < 8; i++) {
			io(0x70, 7 - i);
			store(0xd000, 0x80 + 7 - i);
			store(0xc000, 0x70 + i);
		}
		for (unsigned i = 0; i < 8; i++) {
			io(0x70, i);
			far_look(0xd000);
			far_look(0xf000);
			far_look(0xe000);
		}
		RUN();
		for (unsigned i = 0; i < 8; i++) {			/* 0 is bank 1, and was written last */
			IS(R(3 * i), m && i > 1 ? 0x80 + i : 0x80);
			IS(R(3 * i + 1), m && i > 1 ? 0x80 + i : 0x80);
			IS(R(3 * i + 2), 0x77);
		}
		/* the pages change at once, also for a program in D000: LDH (70),A; the next byte is of the other bank */
		if (m) {
			fresh();
			io(0x70, 2);
			store(0xd012, 0x3c);				/* INC A there */
			store(0xd013, 0xc9);
			io(0x70, 3);
			store(0xd010, 0xe0);
			store(0xd011, 0x70);
			store(0xd012, 0x3d);				/* DEC A here */
			store(0xd013, 0xc9);
			P(0x3e, 2, 0xcd, 0x10, 0xd0);
			keep();
			RUN();
			IS(R(0), 3);
		}
		/* a program runs on from one page into the next, and from bank 0 into the one that is switched in */
		for (unsigned i = 1; i < 4; i++) {
			fresh();
			file[0x3ffe] = 0x0e;				/* LD C,n; INC C; then bank i has INC C, i times, RET */
			file[0x3fff] = 0x05;
			for (unsigned k = 1; k < 4; k++) {
				memset(file + 0x4000 * k, 0x0c, k);
				file[0x4000 * k + k] = 0xc9;
			}
			store(0x2000, i);
			P(0xcd, 0xfe, 0x3f, 0x79);
			keep();
			store(0xcffe, 0x0e); store(0xcfff, 0x20);	/* and CFFF, D000 */
			store(0xd000, 0x0c); store(0xd001, 0xc9);
			P(0xcd, 0xfe, 0xcf, 0x79);
			keep();
			store(0xdfff, 0x0e);				/* DFFF, E000 = C000 */
			store(0xc000, 0x41); store(0xc001, 0xc9);
			P(0xcd, 0xff, 0xdf, 0x79);
			keep();
			file[0x4000 * i + 0x3fff] = 0x0e;		/* 7FFF, 8000 */
			store(0x8000, 0x30 + i); store(0x8001, 0xc9);
			P(0xcd, 0xff, 0x7f, 0x79);
			keep();
			RUN();
			IS(R(0), 5 + i); IS(R(1), 0x21); IS(R(2), 0x41); IS(R(3), 0x30 + i);
		}
	}
	group("memory");
}

/* ---------------------------------------------------------------- the timer */

static const unsigned period[4] = { 256, 4, 16, 64 };		/* M-cycles of TIMA's ticks [4.1] */

/* DIV is 0 in M0, TIMA = tima in M3.  The program goes on in M4 */
static void timer_begins(unsigned tac, unsigned tima)
{
	io(0x07, tac);
	P(0x3e, (uint8_t)tima);
	div_0();
	P(0xe0, 0x05);
}
/* LD A,v; LDH (reg),A with its write in this M-cycle, if the program is now at that one */
static void write_at(unsigned now, unsigned when, unsigned reg, unsigned v)
{
	waits(when - now - 4);
	io(reg, v);
}
static void read_at(unsigned now, unsigned when, unsigned reg)
{
	waits(when - now - 2);
	look(reg);
}

static void timer(void)
{
	EACH_MACHINE {
		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		for (unsigned k = 0; k < 2; k++) {			/* [1.3] */
			fresh();
			div_0();
			read_at(1, 63 + k, 0x04);
			RUN();
			IS(R(0), k);
		}
		for (unsigned t = 0; t < 4; t++) {
			const unsigned p = period[t];

			for (unsigned k = 0; k < 2; k++) {		/* the first ticks, and the next ones [4.3] */
				fresh();
				timer_begins(4 | t, 0);
				read_at(4, 2 * p - 1 + k, 0x05);
				RUN();
				IS(R(0), 1 + k);
				fresh();				/* a write to DIV when the bit is 1 [4.4] */
				timer_begins(4 | t, 0x10);
				waits(3 * p / 2 - 1 + k - 4 - 2 + (t == 1));	/* LDH alone: 3 M */
				div_0();
				look(0x05);
				RUN();
				IS(R(0), t == 1 ? 0x12 : 0x11 + k);		/* (t 1: the bit is 1 in M6 and in M7) */
			}
			fresh();					/* off: no tick, also not by DIV */
			timer_begins(t, 0x10);
			waits(p / 2);
			div_0();
			waits(p);
			look(0x05);
			RUN();
			IS(R(0), 0x10);
		}
		/* phase for phase [the table of 4.6, mi: timer_tima_phase] */
		for (unsigned n = 0; n < 10; n++) {
			static const uint8_t want[10] = { 0xfe, 0xff, 0xff, 0xff, 0xff, 0x00, 0x80, 0x80, 0x80, 0x81 };

			fresh();
			io(0x06, 0x80);
			timer_begins(5, 0xfd);
			nops(1 + n);
			look(0x05);
			RUN();
			IS(R(0), want[n]);
		}
		/* writes around an overflow: TAC 6, it runs over in A = M32; TMA 42 [the other table of 4.6] */
		for (unsigned k = 0; k < 4; k++) {			/* in M31 ... M34 */
			static const uint8_t tima[4] = { 0x11, 0x10, 0x42, 0x10 }, tma[4] = { 0x77, 0x77, 0x77, 0x42 };
			static const uint8_t flag[4] = { 0xe0, 0xe0, 0xe4, 0xe4 };

			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe); write_at(4, 31 + k, 0x05, 0x10);
			look(0x05); look(0x0f);
			RUN();
			IS(R(0), tima[k]); IS(R(1), flag[k]);
			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe); write_at(4, 31 + k, 0x06, 0x77);
			look(0x05); look(0x0f);
			RUN();
			IS(R(0), tma[k]); IS(R(1), 0xe4);
			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe); write_at(4, 31 + k, 0x0f, 0x00);
			look(0x05); look(0x0f);
			RUN();
			IS(R(0), 0x42); IS(R(1), k < 2 ? 0xe4 : 0xe0);
			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe);	/* DIV or TAC do not stop it [4.8] */
			waits(31 + k - 4 - 2); div_0();
			look(0x05); look(0x0f);
			RUN();
			IS(R(0), 0x42); IS(R(1), 0xe4);			/* (in M31 the bit is 1: it runs over by the write) */
			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe); write_at(4, 31 + k, 0x07, 0x00);
			look(0x05); look(0x0f);
			RUN();
			IS(R(0), 0x42); IS(R(1), 0xe4);
			fresh(); io(0x06, 0x42); timer_begins(6, 0xfe);	/* what is read there */
			read_at(4, 31 + k, 0x05);
			RUN();
			IS(R(0), (const uint8_t[]){ 0xff, 0x00, 0x42, 0x42 }[k]);
		}
		fresh();						/* FF is set to 0 by hand [4.7] */
		timer_begins(4, 0xff);
		P(0xaf, 0xe0, 0x05);
		look(0x0f); look(0x05);
		RUN();
		IS(R(0), 0xe0); IS(R(1), 0);
		/* a write to TAC: one tick if the old bit is 1 and the new one 0, or the timer off. From off: none [4.9,
		 * 4.11, O8] */
		for (unsigned old = 0; old < 8; old++)
			for (unsigned new = 0; new < 8; new++)
				for (unsigned i = 0; i < 6; i++) {
					static const uint16_t phase[6] = { 9, 10, 25, 44, 131, 174 };
					const unsigned k = phase[i], bit = k % period[old & 3] >= period[old & 3] / 2;
					const unsigned nbit = new & 4 && k % period[new & 3] >= period[new & 3] / 2;

					fresh();
					timer_begins(old, 0);
					write_at(4, k, 0x07, new);
					P(0xf0, 0x05);			/* it reads in k + 3 */
					keep();
					RUN();
					IS(R(0), (old & 4 ? k / period[old & 3] + (bit && !nbit) : 0) +
						(new & 4 ? (k + 3) / period[new & 3] - k / period[new & 3] : 0));
				}
		/* each M-cycle around an overflow, with each source of ticks, as an interrupt: when is the handler there?
		 * IF is set in the M-cycle behind, and its fetch is thrown away [1.2, c8.7]: the INC Bs before that one */
		for (unsigned n = 0; n < 4; n++) {
			fresh();
			VECTOR(0x50, 0x78, 0xe0, 0x90, 0xd9);		/* LD A,B; LDH (90),A */
			io(0xff, 4);
			P(0x06, 0x00, 0x3e, 0x05, 0xe0, 0x07, 0x3e, 0xfd, 0xe0, 0x04, 0xfb, 0xe0, 0x05);	/* TIMA = FD in M4 */
			nops(n);
			for (unsigned i = 0; i < 20; i++)
				P(0x04);
			RUN();
			IS(R(0), 17 - 5 - n);				/* ticks in M8, M12, M16 */
		}
	}
	/* The sound chip hangs on the counter, too [4.13].  Switched on while bit 12 (fast: 13) is 1, the first event does
	 * nothing, and length counts once at once; switched on while it is 0, none of that [sound.md 4.4, 5.5] */
	EACH_MACHINE {
		const unsigned f = m == 2 ? 2 : 1;			/* an event comes every 2048 * f M-cycles */

		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		for (unsigned k = 0; k < 2; k++) {
			fresh(); io(0x26, 0); P(0xaf); div_0(); waits((k ? 1100 : 900) * f); io(0x26, 0x80);
			io(0x16, 0x3e); io(0x17, 0xf0); io(0x19, 0xc0);	/* two to go */
			waits((k ? 1000 : 1200) * f); look(0x26); waits(2048 * f); look(0x26); waits(2048 * f); look(0x26);
			RUN();
			IS(R(0) & 2, 2); IS(R(1) & 2, k ? 0 : 2); IS(R(2) & 2, 0);
		}
	}
	group("timer");
}

/* ---------------------------------------------------------------- the serial port */

static void serial(void)
{
	EACH_MACHINE {
		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		for (unsigned i = 0; i < 4; i++) {			/* SC written in Mk: the end is in M(64 * (k / 64 + 16)) [5.6] */
			static const uint16_t start[4] = { 10, 63, 64, 100 };
			const unsigned k = start[i], e = 64 * (k / 64 + 16);

			for (unsigned j = 0; j < 2; j++) {
				fresh(); P(0xaf); div_0(); write_at(1, k, 0x02, 0x81); read_at(k + 1, e - 1 + j, 0x02); look(0x01); look(0x0f);
				RUN();
				IS(R(0) & 0x81, j ? 0x01 : 0x81); IS(R(1), 0xff); IS(R(2), 0xe8);	/* [5.8] */
				fresh(); P(0xaf); div_0(); write_at(1, k, 0x02, 0x81); read_at(k + 1, e - 1 + j, 0x0f);
				RUN();
				IS(R(0), j ? 0xe8 : 0xe0);
			}
			fresh(); P(0xaf); div_0(); write_at(1, k, 0x02, 0x80); waits(e + 300); look(0x02); look(0x0f);	/* [5.9] */
			RUN();
			IS(R(0) & 0x81, 0x80); IS(R(1), 0xe0);
		}
		for (unsigned j = 0; j < 4; j++) {			/* ones come in, one in every second fall [5.1, 5.4] */
			static const uint16_t when[4] = { 127, 128, 255, 256 };

			fresh(); io(0x01, 0x40); div_0(); write_at(1, 10, 0x02, 0x81); read_at(11, when[j], 0x01);
			RUN();
			IS(R(0), (const uint8_t[]){ 0x40, 0x81, 0x81, 0x03 }[j]);
		}
		for (unsigned j = 0; j < 2; j++) {			/* begun again: everything counts from there [5.5] */
			fresh(); P(0xaf); div_0(); write_at(1, 10, 0x02, 0x81); write_at(11, 330, 0x02, 0x81);
			read_at(331, 64 * (5 + 16) - 1 + j, 0x02);
			RUN();
			IS(R(0) >> 7, !j);
			fresh(); P(0xaf); div_0(); write_at(1, 10, 0x02, 0x81); write_at(11, 330, 0x02, 0x01);	/* given up [O14] */
			waits(1100); look(0x02); look(0x0f);
			RUN();
			IS(R(0) & 0x81, 1); IS(R(1), 0xe0);
			/* a write to DIV is a fall if bit 7 is 1 [O9]: in M31 it is not, in M32 it is, then 15 more of 64 each */
			fresh(); P(0xaf); div_0(); write_at(1, 10, 0x02, 0x81); waits(31 + j - 11 - 2); div_0();
			read_at(1, 64 * (16 - j) - 1, 0x02); look(0x02);
			RUN();
			IS(R(0) >> 7, 1); IS(R(1) >> 7, 0);
		}
		for (unsigned i = 0; i < 2 + 2 * (m > 0); i++) {	/* its interrupt: that M-cycle's fetch is thrown away [c8.7] */
			static const uint16_t start[4] = { 10, 100, 10, 11 };
			const unsigned k = start[i], e = i > 1 ? 2 * (k / 2 + 16) : 64 * (k / 64 + 16);

			fresh(); io(0xff, 8); VECTOR(0x58, 0x78, 0xe0, 0x90, 0xd9);
			P(0xaf); div_0(); write_at(1, k, 0x02, i > 1 ? 0x83 : 0x81); P(0x06, 0x00, 0xfb);
			memset(file + at, 0x04, 1100);			/* INC B, from M(k + 4) on */
			at += 1100;
			RUN();
			IS(R(0), (e - k - 4) & 0xff);
		}
		if (!m)
			continue;
		for (unsigned k = 10; k < 14; k++)			/* fast: in M(2 * (k / 2 + 16)) [5.6] */
			for (unsigned j = 0; j < 2; j++) {
				fresh(); P(0xaf); div_0(); write_at(1, k, 0x02, 0x83); read_at(k + 1, 2 * (k / 2 + 16) - 1 + j, 0x02);
				RUN();
				IS(R(0) >> 7, !j);
			}
		for (unsigned i = 0; i < 4; i++) {			/* from one clock to the other: a fall more [5.7] */
			static const struct { uint16_t k; uint8_t to; uint16_t e; } t[4] = {
				{ 101, 0x83, 2 * (50 + 16) - 2 },	/* bit 7 is 1, bit 2 is 1 in M101: no... see below */
				{ 102, 0x83, 2 * (51 + 15) },		/* bit 7 is 1, bit 2 is 0: one fall less to come */
				{ 130, 0x83, 2 * (65 + 16) },		/* both are 0 */
				{ 129, 0x83, 2 * (64 + 16) },		/* 0, and 1 */
			};
			const unsigned e = i ? t[i].e : 2 * (50 + 16);

			for (unsigned j = 0; j < 2; j++) {
				fresh(); P(0xaf); div_0(); write_at(1, 10, 0x02, 0x81); write_at(11, t[i].k, 0x02, t[i].to);
				read_at(t[i].k + 1, e - 1 + j, 0x02);
				RUN();
				IS(R(0) >> 7, !j);
			}
		}
	}
	group("serial");
}

/* ---------------------------------------------------------------- the controller */

static void pad(void)
{
	for (m = 0; m < 2; m++) {
		kind = m ? "CGB" : "DMG";
		for (unsigned i = 0; i < 9; i++) {			/* [6.1, 6.2] */
			static const uint8_t button[9] = { PAD_RIGHT, PAD_LEFT, PAD_UP, PAD_DOWN, PAD_A, PAD_B, PAD_SELECT, PAD_START,
				PAD_A | PAD_DOWN };

			held = button[i];
			fresh();
			look(0x0f);					/* nothing was chosen that goes down */
			io(0x00, 0x20); look(0x00);
			io(0x00, 0x10); look(0x00);
			io(0x00, 0x00); look(0x00);
			io(0x00, 0x30); look(0x00);
			RUN();
			IS(R(1), 0xe0 | (~(i == 8 ? 8 : i < 4 ? 1 << i : 0) & 15));
			IS(R(2), 0xd0 | (~(i == 8 ? 1 : i >= 4 ? 1 << (i - 4) : 0) & 15));
			IS(R(3), 0xc0 | (~(i == 8 ? 9 : 1 << i % 4) & 15));
			IS(R(4), 0xff);
		}
		/* the interrupt: two M-cycles behind the write that chooses a button [6.3, 6.5, O15].  LD (FF00),SP: P1 is written
		 * in M0.  In M3 LDH can read IF for the first time; and a write of 0 in M1, M2 or M3: is it still there? */
		for (unsigned k = 0; k < 3; k++) {
			held = PAD_LEFT;
			fresh();
			io(0x00, 0x30); waits(4); P(0xaf, 0xe0, 0x0f);
			io(0x00, k == 2 ? 0x10 : 0x20);			/* k 2: it is not in this group */
			if (k == 1)
				P(0xea, 0x0f, 0xff);			/* LD (FF0F),A in M4: too late for the event */
			else
				P(0xf0, 0x0f);
			keep();
			waits(4);
			look(0x0f);
			RUN();
			if (k != 1)
				IS(R(0), k == 2 ? 0xe0 : 0xf0);
			IS(R(1), k == 2 || k == 1 ? 0xe0 : 0xf0);
			/* INC (HL) at FF00 writes there, and with LD HL,FF0F; LD A,(HL) nobody is earlier: the handler counts.
			 * EI; LDH (00),A; INC B ...: the event in M2 throws the fetch of M2 away: one INC B */
			fresh();
			VECTOR(0x60, 0x78, 0xe0, 0x90, 0xd9);
			io(0xff, 0x10); io(0x00, 0x30); waits(4);
			P(0xaf, 0x47, 0xe0, 0x0f, 0x3e, k == 2 ? 0x10 : 0x20, 0xfb, 0xe0, 0x00, 0x04, 0x04, 0x04, 0x04);
			RUN();
			IS(R(0), k == 2 ? 0 : 1);
		}
		/* buttons between runs: one of the chosen group gives an interrupt, a second one none, and not if it goes up [6.4] */
		held = 0;
		fresh();
		io(0x00, 0x20);
		waits(4);
		P(0xaf, 0xe0, 0x0f, 0xf0, 0x0f, 0xe0, 0x90, 0x18, 0xfa);	/* LDH A,(0F); LDH (90),A; JR */
		put_in();
		a_run();
		IS(R(0), 0xe0);
		held = PAD_START; a_run(); a_run(); IS(R(0), 0xe0);
		held = PAD_UP; a_run(); a_run(); IS(R(0), 0xf0);
		gb.iflag = 0; a_run(); IS(R(0), 0xe0);
		held = PAD_UP | PAD_RIGHT; a_run(); a_run(); IS(R(0), 0xe0);
		held = 0; a_run(); a_run(); IS(R(0), 0xe0);
		held = PAD_RIGHT; a_run(); a_run(); IS(R(0), 0xf0);
		held = 0;
	}
	group("pad");
}

/* ---------------------------------------------------------------- the DMA for the sprites */

/* In FF80 and up runs what CODE gives; it was copied there, and the results go to FFC0 and up */
static uint8_t high_code[64];
static unsigned high_n;
#define HIGH_CODE(...) \
	(high_n = sizeof((const uint8_t[]){ __VA_ARGS__ }), memcpy(high_code, (const uint8_t[]){ __VA_ARGS__ }, high_n))
static void to_high(void)
{
	memcpy(file + 0x1800, high_code, high_n);
	P(0x21, 0x80, 0xff, 0x11, 0x00, 0x18, 0x06, (uint8_t)high_n, 0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa);
}
/* fills 256 bytes from a on with v + 3 * their number */
static void fill(unsigned a, unsigned v)
{
	P(0x21, (uint8_t)a, (uint8_t)(a >> 8), 0x3e, (uint8_t)v, 0x22, 0xc6, 0x03, 0x2c, 0x2d, 0x20, 0xf9);
}

static void dma(void)
{
	EACH_MACHINE {
		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		/* closed from M2 to M161, open again in M162 [7.3].  The source is the video memory: so the program can stay
		 * where it is [7.10] */
		for (unsigned i = 0; i < 4; i++) {
			static const uint16_t when[4] = { 2, 50, 161, 162 };

			fresh(); fill(0x8100, 7); store(0xfe05, 0x99);
			P(0x21, 0x05, 0xfe, 0x3e, 0x81, 0xe0, 0x46);
			waits(when[i] - 2);
			P(0x7e);				/* LD A,(HL) reads in its second */
			keep();
			waits(200);
			look(0x46);				/* [7.2] */
			RUN();
			IS(R(0), i < 3 ? 0xff : 7 + 15); IS(R(1), 0x81);
			for (unsigned k = 0; k < 160; k++)
				if (gb.oam[k] != (uint8_t)(7 + 3 * k))
					IS(k, -1);
		}
		/* A program in OAM: LDH (46),A; INC C is fetched in M1, and all behind it is FF: RST 38 */
		fresh(); fill(0x8100, 7);
		VECTOR(0x38, 0x79, 0xe0, 0x90, 0x31, 0xfe, 0xff, 0xc3, 0x00, 0x10);
		store(0xfe00, 0xe0); store(0xfe01, 0x46); store(0xfe02, 0x0c); store(0xfe03, 0x0c); store(0xfe04, 0x0c);
		P(0x0e, 0x00, 0x3e, 0x81, 0xc3, 0x00, 0xfe);
		at = 0x1000;
		RUN();
		IS(R(0), 1);

		/* begun again: the first one goes on in M0 and M1, the new one has its byte 0 in M2 [7.4] */
		for (unsigned i = 0; i < 2; i++) {
			fresh(); fill(0x8100, 7); fill(0x8200, 0x40);
			P(0x21, 0x46, 0xff, 0x36, 0x81);	/* M0 */
			waits(10 - 3);
			P(0x36, 0x82);				/* in M10; now that is M0 */
			waits(161 + i - 4);
			P(0xfa, 0x00, 0xfe);			/* in M161 or M162 */
			keep();
			RUN();
			IS(R(0), i ? 0x40 : 0xff);
			for (unsigned k = 0; k < 160; k++)
				if (gb.oam[k] != (uint8_t)(0x40 + 3 * k))
					IS(k, -1);
		}
		/* begun again after 20 M-cycles and then put to sleep for good: the bytes that lie there are of both [7.4, c9.16] */
		fresh(); fill(0x8100, 7); fill(0x8200, 0x40);
		P(0x21, 0x46, 0xff, 0xaf, 0xe0, 0xff, 0x36, 0x81);
		waits(20 - 3);
		P(0x36, 0x82);					/* M20: byte 18 of the first one, M21: 19 */
		P(0x76, 0x00, 0x18, 0xfe);			/* HALT is M21, then bytes 0 and 1 of the second in M22, M23 */
		runs(3);
		for (unsigned k = 0; k < 24; k++)
			IS(gb.oam[k], k < 2 ? (uint8_t)(0x40 + 3 * k) : k < 20 ? (uint8_t)(7 + 3 * k) : 0);

		/* sources [7.1, 7.8, 7.9]; E0 and up: the work memory on the DMG, RAM of the cartridge on the CGB */
		for (unsigned i = 0; i < 12; i++) {
			static const struct { uint8_t page, dmg, cgb; } t[12] = {
				{ 0x15, 0x15, 0x15 }, { 0x52, 0x52, 0x52 }, { 0x81, 0x81, 0x81 }, { 0xa3, 0xa3, 0xa3 }, { 0xc4, 0xc4, 0xc4 },
				{ 0xd5, 0xd5, 0xd5 }, { 0xe4, 0xc4, 0xa4 }, { 0xf5, 0xd5, 0xb5 }, { 0xfd, 0xdd, 0xbd }, { 0xfe, 0xde, 0xbe },
				{ 0xff, 0xdf, 0xbf }, { 0x9f, 0x9f, 0x9f },
			};

			fresh();
			store(0x0000, 0x0a);
			for (unsigned a = 0x1500; a < 0x8000; a += 0x3d00)
				for (unsigned k = 0; k < 256; k++)
					file[a + k] = (uint8_t)((a >> 8) + 3 * k);
			for (unsigned k = 0; k < 12; k++)
				if (t[k].dmg >= 0x80) {
					fill(t[k].dmg << 8, t[k].dmg);
					fill(t[k].cgb << 8, t[k].cgb);
				}
			/* LDH (46),A; LD A,28; DEC A; JR NZ; RET */
			HIGH_CODE(0xe0, 0x46, 0x3e, 0x28, 0x3d, 0x20, 0xfd, 0xc9);
			to_high();
			P(0x31, 0xfe, 0xff, 0x3e, t[i].page, 0xcd, 0x80, 0xff);
			far_look(0xfe00); far_look(0xfe01); far_look(0xfe9f);
			RUN();
			IS(R(0), m ? t[i].cgb : t[i].dmg);
			IS(R(1), (uint8_t)((m ? t[i].cgb : t[i].dmg) + 3));
			IS(R(2), (uint8_t)((m ? t[i].cgb : t[i].dmg) + 3 * 159));
		}

		/* What the processor gets meanwhile: the table in chapter 7.  Byte 20 is copied in M22, the read is there */
		for (unsigned s = 0; s < 5; s++)
			for (unsigned i = 0; i < 9; i++) {
				static const uint16_t source[5] = { 0x1500, 0x8100, 0xa300, 0xc400, 0xe400 };
				static const uint16_t place[9] = { 0x1507, 0x5207, 0x8107, 0xa307, 0xc407, 0xd507, 0xe407, 0xfe07, 0xff88 };
				/* which of them give the DMA's byte: a bit for each place */
				static const uint16_t dmg[5] = { 0x7b, 0x04, 0x7b, 0x7b, 0x7b }, cgb[5] = { 0x0b, 0x04, 0x0b, 0x70, 0x0b };
				const unsigned a = place[i], src = m ? s == 4 ? 0xa4 : source[s] >> 8 : s == 4 ? 0xc4 : source[s] >> 8;
				unsigned want = (a >> 8) + 21;

				fresh();
				store(0x0000, 0x0a);
				for (unsigned p = 0x1500; p < 0x8000; p += 0x3d00)
					for (unsigned k = 0; k < 256; k++)
						file[p + k] = (uint8_t)((p >> 8) + 3 * k);
				fill(0x8100, 0x81); fill(0xa300, 0xa3); fill(0xa400, 0xa4); fill(0xc400, 0xc4); fill(0xd500, 0xd5);
				fill(0xc500, 0xc5); fill(0xd400, 0xd4);
				/* LD (HL),B in M0; NOPs to M20; LD A,(DE) reads in M22; then it waits until the DMA is over */
				memset(high_code, 0, sizeof(high_code));
				high_code[0] = 0x70;
				high_code[21] = 0x1a;			/* M21, M22 */
				high_code[22] = 0xe0; high_code[23] = 0xc0;
				high_code[24] = 0x3e; high_code[25] = 0x28;
				high_code[26] = 0x3d; high_code[27] = 0x20; high_code[28] = 0xfd;
				high_code[29] = 0xc9;
				high_n = 30;
				to_high();
				if ((s + i) & 1) {			/* one from another bus was before */
					io(0x46, 0x81);
					waits(170);
				}
				P(0x21, 0x46, 0xff, 0x06, (uint8_t)(source[s] >> 8), 0x11, (uint8_t)a, (uint8_t)(a >> 8), 0xcd, 0x80, 0xff);
				RUN();
				if ((m ? cgb : dmg)[s] >> i & 1)
					want = src + 3 * 20;
				else if (a == 0xfe07)
					want = 0xff;
				else if (a == 0xff88)
					want = 0;
				else if (a == 0xe407)
					want = 0xc4 + 21;
				/* the bus of the cartridge has the address' bit 12 for the work memory, too [7.11] */
				if (m && (s == 0 || s == 2 || s == 4) && a >= 0xc000 && a < 0xfe00)
					want = ((a & 0xfff) >> 8 | (src & 0x10 ? 0xd0 : 0xc0)) + 21;
				is(__LINE__, "a read while a DMA runs", s << 12 | i << 8 | HIGH(0xc0), s << 12 | i << 8 | (want & 0xff));
			}
		/* A program in the ROM that is the source, too: from M2 on it is the bytes of the DMA that are done.  They begin
		 * another one, from the video memory; in its M1 the bus is still the old one's [7.4, 7.10]: INC B, not INC C */
		fresh();
		VECTOR(0x1500, 0x81, 0xe0, 0x46, 0x00, 0x04, 0x00);
		P(0x01, 0x00, 0x00, 0x3e, 0x15, 0xe0, 0x46, 0x3e, 0x00, 0x00, 0x00, 0x0c, 0x78); keep(); P(0x79); keep();
		RUN();
		IS(R(0), 1); IS(R(1), 0);
		/* writes: lost on that bus, and right on another one [7.12, O10]: C407 and A307, from C400 */
		for (unsigned i = 0; i < 2; i++) {
			fresh(); store(0x0000, 0x0a); store(0xc407, 0x11); store(0xa307, 0x22); store(0x8107, 0x33);
			HIGH_CODE(0x70, 0, 0, 0, 0, 0, 0, 0, 0x12, 0x3e, 0x28, 0x3d, 0x20, 0xfd, 0xc9);
			to_high();
			P(0x21, 0x46, 0xff, 0x06, 0xc4, 0x3e, 0x77, 0x11, 0x07, i ? 0xa3 : 0xc4, 0xcd, 0x80, 0xff);
			far_look(i ? 0xa307 : 0xc407);
			RUN();
			IS(R(0), !i ? 0x11 : m ? 0x77 : 0x22);
		}
		/* The last byte is copied in M161.  INC (HL) at 2000, where 1 is, is fetched in M154 + k: it reads from the ROM
		 * from k = 7 on, before that what the DMA copies, and writes from k = 6 on [7.10, 7.12].  So the bank is new in
		 * the instruction in which the DMA has come to its end */
		for (unsigned k = 0; k < 12; k++) {
			fresh(); file[0x2000] = 1; file[0x159f] = 2;
			for (unsigned n = 1; n < 4; n++)
				file[n * 0x4000] = (uint8_t)(0x10 + n);
			/* LDH (46),A; LD A,26; DEC A; JR NZ: M153; NOPs; INC (HL); RET */
			HIGH_CODE(0xe0, 0x46, 0x3e, 0x26, 0x3d, 0x20, 0xfd, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xc9);
			high_code[7 + k] = 0x34;
			to_high();
			P(0x31, 0xfe, 0xff, 0x21, 0x00, 0x20, 0x3e, 0x15, 0xcd, 0x80, 0xff);
			far_look(0x4000);
			RUN();
			IS(R(0), k < 6 ? 0x11 : k == 6 ? 0x13 : 0x12);
		}
		/* The chip finds no objects while a DMA runs, also if the LCD goes on behind its begin [7.7].  Ten in line 1: there
		 * mode 3 goes on at dot 280.  A DMA from M0 to M161, the LCD in M20, line 1 from M133 on: it ends at dot 255 */
		for (unsigned k = 0; k < 2 && m < 2; k++) {
			fresh();
			for (unsigned i = 0; i < 10; i++) {
				file[0x1500 + 4 * i] = 17;
				file[0x1501 + 4 * i] = (uint8_t)(8 + 8 * i);
			}
			P(0x11, 0x00, 0x15, 0x21, 0x00, 0x8a, 0x06, 40, 0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa);
			io(0x46, 0x8a); waits(170);
			io(k ? 0x46 : 0x01, 0x8a); waits(20 - 5); io(0x40, 0x83); waits(133 + 70 - 20 - 3); look(0x41);
			RUN();
			IS(R(0) & 3, k ? 0 : 3);
		}
		/* The same where the DMA ends while objects are looked for in line 1, and only the last four are there: how long
		 * mode 3 is hangs on the M-cycle of the end, and not on the instruction that is under way then: CALL and RET, or
		 * ten NOPs, from M159 on.  The last byte is written in M161 */
		for (unsigned k = 0, last = 0; k < 30 && m < 2; k++) {
			uint8_t mode[2];

			for (unsigned call = 0; call < 2; call++) {
				fresh(); file[0x200] = 0xc9; jump(0x300);
				for (unsigned i = 36; i < 40; i++) {
					file[0x1500 + 4 * i] = 17;
					file[0x1501 + 4 * i] = (uint8_t)(8 + 8 * (i - 36));
				}
				P(0x11, 0x00, 0x15, 0x21, 0x00, 0x8a, 0x06, 160, 0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa);
				io(0x46, 0x8a); waits(170);
				io(0x46, 0x8a); waits(20 + k - 5); io(0x40, 0x83); waits(158 - 20 - k);
				if (call)
					P(0xcd, 0x00, 0x02);
				else
					nops(10);
				waits(133 + k + 66 - 168 - 3); look(0x41);
				RUN();
				mode[call] = R(0) & 3;
			}
			is(__LINE__, "mode 3 behind a DMA", k << 4 | mode[1], k << 4 | mode[0]);
			if (k == 0 || k == 29)				/* over in mode 3; before the first of the four */
				IS(mode[0], k ? 3 : 0);
			if (last)
				IS(mode[0], 3);				/* from one k on, for good */
			last = mode[0];
		}
		/* And the interrupt of mode 0 comes earlier in a line that has lost its ten objects.  They are looked at in its
		 * first 6 M-cycles.  The DMA begins k M-cycles behind the begin of line 20; from there on INC B counts M-cycles,
		 * and each interrupt writes B down */
		for (unsigned k = 0; k < 113 && m < 2; k += k == 88 ? 11 : 1) {
			uint8_t b[2][3];

			for (unsigned dma = 0; dma < 2; dma++) {
				fresh(); VECTOR(0x48, 0x78, 0xe2, 0x0c, 0xd9);	/* LD A,B; LDH (C),A; INC C; RETI */
				for (unsigned i = 0; i < 10; i++) {
					file[0x1500 + 4 * i] = 16 + 18;
					file[0x1501 + 4 * i] = (uint8_t)(8 + 8 * i);
				}
				P(0x11, 0x00, 0x15, 0x21, 0x00, 0x80, 0x06, 160, 0x1a, 0x22, 0x13, 0x05, 0x20, 0xfa);
				io(0x46, 0x80); waits(170); io(0xff, 2); io(0x41, 8);
				io(0x40, 0x83); waits(113 + 19 * 114 + k - 13); io(0x0f, 0); P(0x01, 0x90, 0x00, 0xfb);
				io(dma ? 0x46 : 0x01, 0x80);
				for (unsigned i = 0; i < 250; i++)
					P(0x04);
				RUN();
				for (unsigned i = 0; i < 3; i++)
					b[dma][i] = R(i);
			}
			if (k > 88) {				/* line 20 is over: 21 and 22 */
				IS((b[0][0] - b[1][0]) / 2, 13);
				IS((b[0][1] - b[1][1]) / 2, 13);
				continue;
			}
			/* line 20 if the DMA begins early enough, 21 always, 22 if it lasts for long enough; that one comes
			 * only for k > 40 */
			IS(b[0][0] - b[1][0], k > 4 ? 0 : b[0][0] - b[1][0] > 0 || k > 2 ? b[0][0] - b[1][0] : 1);
			IS((b[0][1] - b[1][1]) / 2, 13);
			if (k > 40 && (k < 67 || k > 71))
				IS((b[0][2] - b[1][2]) / 2, k < 67 ? 0 : 13);
		}
		/* asleep: one byte in h + 2, and one in the M-cycle behind the one it wakes in [c9.16]; that one is w + 1.  TIMA
		 * runs over in M64 and wakes in M66 [c9.11, c9.12] */
		fresh(); fill(0x8100, 7);
		io(0xff, 4); P(0x21, 0x46, 0xff); timer_begins(5, 0xf0);
		P(0x36, 0x81);					/* M6 */
		waits(3);
		P(0x76, 0x00);					/* h = M10: bytes 2, 3, 4 in M10, M11, M12 */
		P(0xf3);					/* M66 (the NOP), M67: byte 5 */
		waits(221 - 68 - 3);				/* byte 159 is copied in M221: open again in M222 */
		P(0xfa, 0x00, 0xfe);
		keep();
		far_look(0xfe9f);
		RUN();
		IS(R(0), 0xff);
		IS(R(1), (uint8_t)(7 + 3 * 159));
		fresh(); fill(0x8100, 7);
		io(0xff, 4); P(0x21, 0x46, 0xff); timer_begins(5, 0xf0);
		P(0x36, 0x81); waits(3); P(0x76, 0x00, 0xf3);
		waits(222 - 68 - 3);
		P(0xfa, 0x00, 0xfe);
		keep();
		RUN();
		IS(R(0), 7);
	}
	group("dma");
}

/* ---------------------------------------------------------------- the DMA to the video memory (CGB) */

static void hdma_set(unsigned from, unsigned to)
{
	io(0x51, from >> 8); io(0x52, from); io(0x53, to >> 8); io(0x54, to);
}
/* waits for a line, with the LCD on; the program then is in its first 9 M-cycles */
static void wait_line(unsigned line) { P(0xf0, 0x44, 0xfe, (uint8_t)line, 0x20, 0xfa); }

/* A block goes between any two M-cycles of an instruction [8.12].  It copies C0F7, where EE lies, to 8007.  Each of
 * these instructions writes to C0F7 or reads 8007 in its M-cycle n (0: the fetch); it is fetched 1 M-cycle later each
 * time, and where the result changes, there is the block: with all of them in the same M-cycle.  later: in the next
 * line; it is the second block, and has been waited for during a whole line */
static int block_in(unsigned i, int later)
{
	static const struct { uint8_t code[3], len, n, reads; uint16_t hl, sp; } t[] = {
		{ { 0x77, 0, 0 }, 1, 1, 0, 0xc0f7, 0 }, { { 0x36, 0x5a, 0 }, 2, 2, 0, 0xc0f7, 0 },
		{ { 0x34, 0, 0 }, 1, 2, 0, 0xc0f7, 0 },
		{ { 0xcb, 0xc6, 0 }, 2, 3, 0, 0xc0f7, 0 }, { { 0xea, 0xf7, 0xc0 }, 3, 3, 0, 0, 0 },
		{ { 0x08, 0xf7, 0xc0 }, 3, 3, 0, 0, 0xc0f8 },
		{ { 0x08, 0xf6, 0xc0 }, 3, 4, 0, 0, 0xc0f8 }, { { 0xc5, 0, 0 }, 1, 2, 0, 0, 0xc0f8 },
		{ { 0xc5, 0, 0 }, 1, 3, 0, 0, 0xc0f9 },
		{ { 0xcd, 0x00, 0x02 }, 3, 4, 0, 0, 0xc0f8 }, { { 0xcd, 0x00, 0x02 }, 3, 5, 0, 0, 0xc0f9 },
		{ { 0x7e, 0, 0 }, 1, 1, 1, 0x8007, 0 }, { { 0xfa, 0x07, 0x80 }, 3, 3, 1, 0, 0 },
		{ { 0xf1, 0, 0 }, 1, 2, 1, 0, 0x8006 },
		{ { 0x76, 0, 0 }, 1, 1, 1, 0, 0 },			/* asleep behind the M-cycle that looks: then none [8.17] */
	};
	const unsigned f = m == 2 ? 2 : 1;
	int found = -1, was = -1;

	for (unsigned k = 0; k < 16 * f; k++) {
		int new;

		fresh(); file[0x200] = 0xc9; jump(0x300);
		store(0xc0f7, 0xee); store(0x8007, 0x33); hdma_set(later ? 0xc0e0 : 0xc0f0, later ? 0x9ff0 : 0x8000);
		P(0x21, (uint8_t)t[i].hl, (uint8_t)(t[i].hl >> 8), 0x31, (uint8_t)t[i].sp, (uint8_t)(t[i].sp >> 8));
		io(0x40, 0x81); waits(30 * f); io(0x55, 0x80 + later);	/* in mode 3 of the first line */
		waits((m == 2 ? 40 : 10) + later * 113 * f - 9 * f * later + k); P(0x01, 0x5a, 0x5a, 0x3e, 0x5a);
		put(t[i].code, t[i].len);
		keep(); waits(40 * f); P(0xaf, 0xe0, 0x40);
		if (t[i].code[0] == 0x76)
			runs(2);
		else
			RUN();
		new = t[i].code[0] == 0x76 ? gb.vram[7] == 0xee : t[i].reads ? R(0) == 0xee : gb.vram[7] != 0xee;
		if (was >= 0 && new != was) {
			IS(found, -1);					/* once */
			IS(new, t[i].reads);
			found = (int)(k + t[i].n);
		}
		was = new;
	}
	return found;
}

static void hdma(void)
{
	no_logo = 1;
	for (m = 1; m < 3; m++) {
		const unsigned each = m == 2 ? 16 : 8;			/* M-cycles of a block [8.9] */

		kind = m == 2 ? "CGB fast" : "CGB";
		/* the time: a GDMA of n blocks takes 1 + 8n M-cycles behind its write [8.9] */
		for (unsigned n = 1; n < 30; n = n * 3 - 1)
			TOOK(4 + 1 + each * n, hdma_set(0x1000, 0x8000); P(0x0e, (uint8_t)(n - 1)), P(0x79, 0xe0, 0x55));
		/* the addresses: lower bits do not count, the target is in 8000-9FFF [8.1]; they run on [8.2] */
		for (unsigned i = 0; i < 5; i++) {
			static const struct { uint16_t from, to, real_from, real_to; } t[5] = {
				{ 0x1000, 0x8000, 0x1000, 0x8000 }, { 0x100f, 0x0015, 0x1000, 0x8010 }, { 0x1010, 0xc0ff, 0x1010, 0x80f0 },
				{ 0x4101, 0xa120, 0x4100, 0x8120 }, { 0x12f0, 0x7fd0, 0x12f0, 0x9fd0 },
			};

			fresh();
			for (unsigned k = 0; k < 0x8000 - 0x1000; k++)
				file[0x1000 + k] = (uint8_t)(k * 7 + (k >> 8));
			hdma_set(t[i].from, t[i].to);
			io(0x55, 1);
			look(0x55);					/* [8.19] */
			io(0x55, 0);					/* and one more */
			RUN();
			IS(R(0), 0xff);
			for (unsigned k = 0; k < 64; k++)		/* past 9FFF it goes on at 8000 [8.7] */
				if (t[i].real_to + k < 0xa000)
					IS(gb.vram[(t[i].real_to + k) & 0x1fff], k < 48 ? file[t[i].real_from + k] : 0);
		}
		/* only the byte that is written changes [8.2] */
		fresh(); fill(0xc100, 1); fill(0xc300, 0x55);
		hdma_set(0xc110, 0x8000); io(0x55, 0);
		io(0x51, 0xc3); io(0x55, 0);				/* C320 to 8010 */
		io(0x54, 0x80); io(0x55, 0);				/* C330 to 8080 */
		RUN();
		IS(gb.vram[0], 1 + 3 * 0x10); IS(gb.vram[0x10], (uint8_t)(0x55 + 3 * 0x20));
		IS(gb.vram[0x80], (uint8_t)(0x55 + 3 * 0x30));
		IS(gb.vram[0x20], 0);
		/* sources [8.5, 8.6]: RAM of the cartridge, of the machine with its bank, E000 and up, the video memory itself */
		for (unsigned i = 0; i < 6; i++) {
			static const struct { uint16_t from; uint8_t want; } t[6] = {
				{ 0xa100, 0xa1 }, { 0xc200, 0xc2 }, { 0xd100, 0xd4 }, { 0xe100, 0xa1 }, { 0xfe00, 0xbe }, { 0x8100, 0xff } };

			fresh(); store(0x0000, 0x0a);
			fill(0xa100, 0xa1); fill(0xbe00, 0xbe); fill(0xc200, 0xc2); fill(0xd100, 0xd1); fill(0x8100, 0x81);
			fill(0xc100, 0xc1);
			io(0x70, 4); fill(0xd100, 0xd4);
			hdma_set(t[i].from, 0x8800);
			io(0x55, 0);
			RUN();
			IS(gb.vram[0x800], t[i].want); IS(gb.vram[0x80f], t[i].from == 0x8100 ? 0xff : (uint8_t)(t[i].want + 45));
		}
		/* also if it runs into the video memory, or out of it */
		fresh(); store(0x0000, 0x0a); fill(0xa000, 0xa0); VECTOR(0x7ff0, 0x70); VECTOR(0x7fff, 0x7f);
		hdma_set(0x7ff0, 0x8800); io(0x55, 1); hdma_set(0x9ff0, 0x8900); io(0x55, 1);
		RUN();
		IS(gb.vram[0x800], 0x70); IS(gb.vram[0x80f], 0x7f); IS(gb.vram[0x810], 0xff); IS(gb.vram[0x900], 0xff);
		IS(gb.vram[0x910], 0xa0);
		/* the bank is that of the moment [8.4] */
		fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000); io(0x4f, 1); io(0x55, 0); io(0x4f, 0); io(0x55, 0);
		RUN();
		IS(gb.vram[0], 0); IS(gb.vram[0x2000], 0x31); IS(gb.vram[0x10], 0x61); IS(gb.vram[0x2010], 0);
		/* it stops where the pointer runs over [8.7, O12] */
		fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0xffe0); io(0x55, 7); look(0x55);
		RUN();
		IS(R(0), 0xff); IS(gb.vram[0x1fe0], 0x31); IS(gb.vram[0x1fff], 0x31 + 93); IS(gb.vram[0], 0);
		/* the timer goes on meanwhile, and its interrupt waits [8.11]: TIMA F0 runs over in M64, IF in M65 */
		fresh(); hdma_set(0x1000, 0x8000); VECTOR(0x50, 0xf0, 0x05, 0xe0, 0x90, 0xd9);
		io(0xff, 4); P(0x0e, 0x55); timer_begins(5, 0xf0); P(0xfb, 0x3e, 0x0f, 0xe2);	/* the write is M8 */
		P(0x04, 0x04);
		RUN();
		IS(R(0), (8 + 1 + 16 * each + 1 + 5 + 2) / 4 - 16);	/* the next fetch is thrown away, then 5, then LDH reads */

		/* with the LCD off one block goes at once, and the rest waits for it [8.14]; what FF55 says [8.19] */
		fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000); io(0x55, 0x83); look(0x55); waits(3000); look(0x55);
		P(0xfa, 0x10, 0x80); keep();
		RUN();
		IS(R(0), 2); IS(R(1), 2); IS(R(2), 0);
		IS(gb.vram[0], 0x31); IS(gb.vram[0x0f], 0x31 + 45);
		/* A run whose time is over within a GDMA of 9 lines ends behind it [gb.h, gb_frame()].  4 M to 0150, fresh(), 5 to
		 * the LCD, 573 and 5 to the write in line 5; then 1 + 128 * 8, to dot 35 or so of line 14 */
		for (unsigned k = 0; m == 1 && k < 40; k++) {
			uint32_t over;

			fresh_plain(); P(0xaf, 0xe0, 0x40, 0xe0, 0x0f); io(0x40, 0x81); waits(573); io(0x55, 0x7f); waits(800); end();
			put_in();
			over = gb.clock + 4 * (4 + 7 + 5 + 573 + 5 + 1 + 128 * 8);
			gb.run_end = over - 100 * k;
			a_run();
			IS(gb.clock, over); IS(gb.lcd.line, 14);
		}
		for (int later = 0, first = 0; later < 2; later++)
			for (unsigned i = 0; i < 15; i++) {
				const int b = block_in(i, later);

				if (!i)
					first = b;
				is(__LINE__, "the block in the middle of an instruction", i << 8 | b, i << 8 | first);
				IS(b > 0, 1);
			}
		/* An interrupt that is made by hand comes before the next instruction [c8.4], also near to a block.  INC B
		 * counts what was done before it */
		for (unsigned k = 0; k < 24u * m; k++) {
			fresh(); VECTOR(0x50, 0x78, 0xe0, 0x90, 0xd9); hdma_set(0xc0f0, 0x8000); io(0xff, 4);
			P(0x21, 0x0f, 0xff, 0x01, 0x04, 0x00, 0xfb);
			io(0x40, 0x81); waits(30 * m); io(0x55, 0x80); waits((m == 2 ? 48 : 12) + k);
			P(0x71, 0x04, 0x04, 0x04, 0x04, 0x04, 0x04); waits(40 * m); P(0xaf, 0xe0, 0x40);
			RUN();
			IS(R(0), 0); IS(gb.vram[0x07], 0);
		}
		/* as with the LCD off: in the first 77 dots or so after it was switched on, where STAT says 0. One that
		 * is not over by then finds the video memory closed for its last bytes [lcd.md 4.5] */
		for (int k = 0; k < 20 * m; k++) {
			const int late = k - (m == 2 ? 17 : 5), lost = m == 2 ? late : 2 * late;	/* bytes */
			int n = 0;

			fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000);
			io(0x40, 0x81); nops((unsigned)k); io(0x55, 0x80); waits(200); P(0xaf, 0xe0, 0x40);
			RUN();
			while (n < 16 && gb.vram[n] == (uint8_t)(0x31 + 3 * n))
				n++;
			/* FF55 is written in M5 + k, and from M20 (M40) on mode 3 is there: then it waits for its end */
			IS(n, lost < 0 || k >= (m == 2 ? 35 : 15) ? 16 : lost > 16 ? 0 : 16 - lost);
		}
		/* PUSH with SP = FF56: FF55 is written, then the block goes [8.13], and then FF54 is written for the next one */
		fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000); P(0x01, 0x40, 0x81, 0x31, 0x56, 0xff, 0xc5);
		P(0x31, 0xfe, 0xff); P(0xaf, 0xe0, 0x55); io(0x55, 0x00);
		RUN();
		IS(gb.vram[0], 0x31); IS(gb.vram[0x40], 0x61); IS(gb.vram[0x10], 0); IS(gb.vram[0x50], 0);
		/* stopped: 80 and what was written, and nothing is copied [8.20]; length made new, pointers go on [8.22] */
		fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000);
		io(0x55, 0x83); io(0x55, 0x05); look(0x55); waits(1000); look(0x55);
		io(0x55, 0x80); look(0x55);
		RUN();
		IS(R(0), 0x85); IS(R(1), 0x85); IS(R(2), 0xff); IS(gb.vram[0x10], 0x61); IS(gb.vram[0x20], 0);
		fresh(); hdma_set(0xc100, 0x8000); io(0x55, 0x83); io(0x55, 0x9f); look(0x55); io(0x55, 0x00); look(0x55);
		RUN();
		IS(R(0), 0x1f); IS(R(1), 0x80);
		/* LCD on: one block in each HBlank of the lines 0 to 143, none in the others [8.3, 8.15].  LYC tells the line */
		for (unsigned i = 0; i < 3; i++) {
			static const uint8_t from[3] = { 20, 142, 150 }, to[3] = { 25, 152, 3 }, left[3] = { 0x0f - 5, 0x0f - 2, 0x0f - 3 };

			fresh(); fill(0xc100, 0x31); fill(0xc200, 0x77); hdma_set(0xc100, 0x8000);
			io(0x40, 0x81); wait_line(from[i]); io(0x55, 0x8f); wait_line(to[i]); look(0x55); P(0xaf, 0xe0, 0x55);
			RUN();
			IS(R(0), left[i]);
			for (unsigned k = 0; k < 7; k++)
				IS(gb.vram[16 * k], k < 0x0fu - left[i] ? (uint8_t)(0x31 + 0x30 * k) : 0);
		}
		/* Exactly: HBlank has lasted for a dot in k, the processor still has k + 1, then it stands; and STAT shows mode 0
		 * from its first dot on [8.13].  So a read of FF55 finds the block not yet done in the M-cycle behind the one in
		 * which STAT shows 0 first; and one longer if that was its first dot: then with SCX one higher STAT is later.
		 * Each step of SCX is a dot */
		{
			unsigned stat[9], left[8], late = 0;

			for (unsigned scx = 0; scx < 9; scx++)
				for (unsigned k = 0; k < 2; k++) {
					unsigned n = m == 2 ? 84 : 36;

					for (; n < 150; n++) {
						fresh(); hdma_set(0xc100, 0x8000); io(0x4b, 200);
						io(0x43, scx); io(0x40, 0x81); wait_line(40);
						P(0x3e, 0x80, 0xea, k ? 0x55 : 0x57, 0xff);
						nops(n); look(k ? 0x55 : 0x41);
						RUN();
						if (k ? R(0) == 0xff : !(R(0) & 3))
							break;
					}
					if (!k)
						stat[scx] = n;
					else if (scx < 8)
						left[scx] = n;		/* the first n where it is done */
				}
			for (unsigned scx = 0; scx < 8; scx++) {
				const int first = stat[(scx & 7) + 1] > stat[scx] && scx != 7;

				if (scx != 7)				/* (8 is 0 again) */
					IS(left[scx] - stat[scx], 2 + first);
				late += first;
			}
			IS(late > 0, 1);
		}
		/* the time of one: a whole line with a block takes 9 (17) M-cycles from the program [8.10].  INC B ... from line
		 * 50 to line 52, with and without */
		for (unsigned i = 0; i < 2; i++) {
			unsigned long count[2];

			for (unsigned k = 0; k < 2; k++) {
				fresh(); hdma_set(0xc100, 0x8000);
				io(0x40, 0x81); wait_line(i ? 145 : 50); io(k ? 0x55 : 0x57, 0x9f); wait_line(i ? 146 : 51);
				P(0x01, 0x00, 0x00, 0x21, 0x44, 0xff, 0x16, i ? 150 : 61);
				P(0x03, 0x7e, 0xba, 0x20, 0xfb, 0x78);	/* INC BC; LD A,(HL); CP D; JR NZ: 8 M each */
				keep();
				P(0x79);
				keep();
				P(0xaf, 0xe0, 0x55);
				RUN();
				count[k] = R(0) * 256ul + R(1);
			}
			if (i)						/* no blocks there */
				IS(count[0], count[1]);
			else						/* ten of them */
				IS(labs((long)(count[0] - count[1]) * 8 - 10 * (1 + (long)each)) <= 16, 1);
		}
		/* HALT: no block in its HBlanks, and they are not made up for [8.17]: asleep from line 20 to line 30 */
		fresh(); hdma_set(0xc100, 0x8000); fill(0xc100, 0x31);
		io(0x45, 30); io(0x41, 0x40); io(0x40, 0x81); wait_line(20); io(0x55, 0x9f); P(0xaf, 0xe0, 0x0f); io(0xff, 2);
		P(0x76, 0x00); look(0x55); wait_line(32); look(0x55); P(0xaf, 0xe0, 0x55);
		RUN();
		IS(R(0), 0x1f); IS(R(1), 0x1f - 2);
		/* woken by mode 0 itself: the block goes [O18] */
		fresh(); hdma_set(0xc100, 0x8000);
		io(0x41, 0x08); io(0x40, 0x81); wait_line(20); io(0x55, 0x9f); P(0xaf, 0xe0, 0x0f); io(0xff, 2);
		P(0x76, 0x00, 0x00); look(0x55); P(0xaf, 0xe0, 0x55);
		RUN();
		IS(R(0), 0x1e);
		/* the LCD goes off while one waits: a block [8.16], and then it waits for the LCD.  In line 150, and in line 20 */
		for (unsigned i = 0; i < 2; i++) {
			fresh(); hdma_set(0xc100, 0x8000); io(0x40, 0x81); wait_line(i ? 150 : 20); io(0x55, 0x91);
			look(0x55); P(0xaf, 0xe0, 0x40, 0x00, 0x00); look(0x55); waits(2000); look(0x55);
			io(0x40, 0x81); wait_line(3); look(0x55); P(0xaf, 0xe0, 0x55);
			RUN();
			IS(R(0), 0x11); IS(R(1), 0x10); IS(R(2), 0x10); IS(R(3), 0x10 - 3);
		}
		/* in mode 3 a GDMA copies nothing [8.8], in HBlank it does */
		for (unsigned i = 0; i < 2; i++) {
			fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000); io(0x40, 0x81); wait_line(5); P(0x0e, 0x55);
			P(0xf0, 0x41, 0xe6, 0x03, 0xfe, i ? 0x00 : 0x03, 0x20, 0xf8, 0xaf, 0xe2);
			RUN();
			IS(gb.vram[0], i ? 0x31 : 0);
		}
	}
	m = 0;								/* the DMG has none [8.23] */
	kind = "DMG";
	fresh(); fill(0xc100, 0x31); hdma_set(0xc100, 0x8000); io(0x55, 0); look(0x55); io(0x55, 0x80); look(0x55);
	RUN();
	IS(R(0), 0xff); IS(R(1), 0xff); IS(gb.vram[0], 0);
	no_logo = 0;
	group("hdma");
}

/* ---------------------------------------------------------------- double speed, STOP */

static void speed(void)
{
	m = 1;
	kind = "CGB";
	fresh();							/* [c11.1, c11.2] */
	look(0x4d); io(0x4d, 1); look(0x4d); twice(); look(0x4d); io(0x4d, 0); look(0x4d); twice(); look(0x4d);
	RUN();
	IS(R(0), 0x7e); IS(R(1), 0x7f); IS(R(2), 0xfe); IS(R(3), 0xfe); IS(R(4), 0x7e);
	/* the counter: 4 in the fetch behind STOP [c11.8]: DIV is 01 in the M-cycle 63 behind it */
	for (unsigned way = 0; way < 2; way++)
		for (unsigned k = 0; k < 2; k++) {
			fresh();
			if (way)
				twice();
			twice();
			waits(63 - 2 - 1 + k);
			look(0x04);
			RUN();
			IS(R(0), k);
		}
	/* The timer runs on all the time: 32,768 M-cycles at the new speed [c11.8].  And the reset in h + 2 counts it up if
	 * the bit that TAC chooses is 1 there, for the bits 5, 7 and 9 only if it was 1 in h + 1, too [c11.11, 10.5] */
	for (unsigned way = 0; way < 2; way++)
		for (unsigned k = 0; k < 8; k++)
			for (unsigned t = 0; t < 4; t++) {
				const unsigned p = period[t], h = p / 2 - 4 + k + (t == 1 ? 8 : t == 2 ? 16 : 0), c = h + 2;
				const int before = (c - 1) % p >= p / 2, now = c % p >= p / 2;

				fresh();
				if (way)
					twice();
				P(0xf3, 0xaf, 0xe0, 0xff, 0xe0, 0x0f); io(0x00, 0x30); io(0x4d, 1);
				timer_begins(4 | t, 0x10);
				waits(h - 4);
				P(0x10, 0x00);
				look(0x05);
				RUN();
				IS(R(0), (uint8_t)(0x10 + c / p + (t == 1 ? now : before && now) + 0x8000 / p));
			}
	/* an interrupt that comes in the wait ends it [c11.5]: 32 ticks of 1024 clocks, so DIV is 80 */
	for (unsigned ime = 0; ime < 2; ime++) {
		fresh();
		VECTOR(0x50, 0x3e, 0x77, 0xe0, 0x90, 0xd9);
		P(0xf3, 0xaf, 0xe0, 0xff, 0xe0, 0x0f); io(0x00, 0x30); io(0x4d, 1); io(0xff, 4);
		timer_begins(4, 0xe0);
		P(ime ? 0xfb : 0x00, 0x00, 0x10, 0x3c);
		out = 0x91;
		look(0x04); look(0x4d);
		RUN();
		IS(R(0), ime ? 0x77 : 0); IS(R(1), 0x80); IS(R(2), 0xfe);
	}
	/* One that waited before, and IME is 1: no wait, the second byte is not skipped [c10.3, c11.9].  The way into the
	 * interrupt begins in h + 2, where the counter is 0: that is M0 here */
	for (unsigned k = 0; k < 2; k++) {
		fresh();
		VECTOR(0x50, 0xc3, 0x00, 0x06);
		io(0x00, 0x30); io(0x4d, 1); io(0xff, 4);
		jump(0x200);
		io(0x0f, 4); P(0xfb, 0x10, 0x3c);			/* STOP is at 0205 */
		at = 0x600;						/* M5 to M8: JP */
		P(0xc1); waits(63 - 2 - 12 + k); look(0x04); P(0x79); keep(); look(0x4d);
		RUN();
		IS(R(0), k); IS(R(1), 0x06); IS(R(2), 0xfe);
	}
	held = 0;
	for (m = 0; m < 2; m++) {
		kind = m ? "CGB" : "DMG";
		/* a button is held and chosen [c10.3, c11.5, 10.12].  Nothing waits: HALT; the second byte is skipped; the counter
		 * goes on, the speed stays.  TIMA 10 before the end, 256 clocks each */
		held = PAD_A;
		fresh();
		io(0x00, 0x10); io(0x4d, 1); io(0xff, 4); P(0xaf, 0xe0, 0x0f); timer_begins(7, 0xe0);
		P(0x3e, 0x20, 0x10, 0x3c); keep(); look(0x04); look(0x4d);
		RUN();
		IS(R(0), 0x20); IS(R(1), 0x20); IS(R(2), m ? 0x7f : 0xff);
		/* something waits: like NOP, one byte */
		fresh();
		io(0x00, 0x10); io(0x4d, 1); io(0xff, 4); io(0x0f, 4);
		P(0x3e, 0x20, 0x10, 0x3c); keep(); look(0x4d);
		RUN();
		IS(R(0), 0x21); IS(R(1), m ? 0x7f : 0xff);
		/* no button, no switch: STOP mode.  The time stands still until a chosen button goes down [c10.4, c10.5]; then 2^17
		 * clocks [c10.6].  Two bytes, or one if something waits */
		for (unsigned k = 0; k < 2; k++) {
			uint32_t stood;

			held = 0;
			fresh();
			io(0x00, 0x10); io(0xff, 4); io(0x0f, k ? 4 : 0);
			P(0x3e, 0x20, 0x10, 0x3c); keep(); end();
			put_in();
			a_run();
			stood = gb.clock;
			a_run(); a_run();
			held = PAD_DOWN | PAD_LEFT;			/* not chosen */
			a_run();
			IS(gb.clock, stood); IS(R(0), 0); IS(gb.div, 0);
			gb_blind = gb_new = 0;				/* and the picture is white, on the CGB black [c10.7] */
			gb_picture[70][80] = 0x1234;
			gb_frame();
			IS(gb_new, 1); IS(gb_picture[70][80], m ? 0 : lcd_grey[0]);
			gb_blind = 1;
			IS(gb.clock, stood);
			held = PAD_B;
			a_run();
			IS(R(0), 0);
			a_run();
			IS(R(0), 0x20 + k);
			IS(gb_past(gb.clock, stood + 131072), 1);
		}
		/* STOP in line 100.  The vertical blank that comes first is too soon for the end of a run [gb.h, gb_frame()] */
		for (unsigned k = 0; k < 2; k++) {
			uint32_t stood;

			held = 0;
			fresh();
			io(0x00, 0x10); io(0x40, 0x81); wait_line(100); nops(20 * k); P(0x10, 0x00); end();
			put_in();
			a_run();
			stood = gb.clock;
			IS(gb.lcd.line, 100 + k);
			held = PAD_B;
			a_run();
			IS(gb.lcd.line, 144); IS(gb_past(gb.clock, stood + DOTS_FRAME), 1);
		}
		held = 0;
	}
	group("speed");
}

/* ---------------------------------------------------------------- HALT */

static void halt(void)
{
	EACH_MACHINE {
		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		/* the HALT bug: IME is 0 and something waits: the next byte is read twice [c9.4, c9.6] */
		fresh(); io(0xff, 4); io(0x0f, 4);
		P(0x3e, 0x10, 0x76, 0x3c); keep();					/* INC A, twice */
		P(0x16, 0x20, 0x76, 0x3e, 0x14, 0xea, 0xc0, 0xff, 0x7a); keep();	/* LD A,3E; INC D */
		P(0x3e, 0x91, 0xea, 0xf0, 0xff, 0x26, 0x00, 0x37, 0x3f);		/* FFF0 = 91, H = 0, no carry */
		P(0x76, 0xf0, 0x8c); keep();						/* LDH A,(F0); ADC A,H */
		look(0x0f);
		RUN();
		IS(R(0), 0x12); IS(HIGH(0xc0), 0x3e); IS(R(1), 0x21); IS(R(2), 0x91); IS(R(3), 0xe4);
		fresh(); io(0xff, 4); io(0x0f, 4);					/* RST comes back to itself */
		VECTOR(0x28, 0xc1, 0x79, 0xe0, 0x90, 0xc3, 0x00, 0x05);
		jump(0x300); P(0x76, 0xef);
		at = 0x500;
		RUN();
		IS(R(0), 0x01);
		/* nothing waits: it sleeps, and goes on behind it.  IF stays as it is [c9.4]; the timer wakes it in the M-cycle
		 * behind the one that sets IF [c9.11, c9.12]: TIMA F0 runs over in M64, IF in M65; M66 fetches the next */
		for (unsigned k = 0; k < 4; k++) {
			fresh(); io(0xff, 4); timer_begins(5, 0xf0); P(0x76, 0x3c); nops(k); look(0x05); look(0x0f);
			RUN();
			IS(R(0), (66 + 1 + 2 + k) / 4 - 16); IS(R(1), 0xe4);
			/* the same with IME: M66 is the first of the five into the interrupt [c9.9]; PC is behind HALT [c9.4] */
			fresh(); io(0xff, 4); jump(0x400); timer_begins(5, 0xf0); P(0xfb, 0x00, 0x76);	/* HALT is at 040C */
			VECTOR(0x50, 0xc3, 0x00, 0x06);
			at = 0x600; nops(k); look(0x05); P(0xc1, 0x79); keep();
			RUN();
			IS(R(0), (66 + 5 + 4 + 2 + k) / 4 - 16); IS(R(1), 0x0d);
		}
		/* TIMA FE: IF comes in M9.  IME is 0: if that is the M-cycle behind the fetch of HALT or before, it is the HALT bug,
		 * else it sleeps [c9.4] */
		for (unsigned k = 0; k < 4; k++) {
			fresh(); io(0xff, 4); timer_begins(5, 0xfe); P(0x3e, 0x10); nops(k); P(0x76, 0x3c); keep();	/* M6 + k */
			RUN();
			IS(R(0), k < 2 ? 0x11 : 0x12);
		}
		/* EI, HALT, and something waits: the handler comes back to the HALT [c9.8]; the timer's sees HALT + 1 */
		fresh(); io(0xff, 5); io(0x0f, 1); jump(0x700); timer_begins(5, 0x80); P(0xfb, 0x76, 0x00);	/* HALT: 070B */
		VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9);
		VECTOR(0x50, 0xc3, 0x00, 0x08);
		at = 0x800; P(0xc1, 0x79, 0xe0, 0x91);
		RUN();
		IS(R(0), 0x0b); IS(R(1), 0x0c);
		/* what IE does not allow does not wake [c9.1] */
		fresh(); io(0xff, 4); io(0x0f, 0x1b); timer_begins(4, 0xf8); P(0x76, 0x00); look(0x0f); look(0x05);
		RUN();
		IS(R(0), 0xff); IS(R(1), 0);
		/* nothing can wake it [c9.14]: the runs go on, 70,224 dots each */
		fresh(); P(0xaf, 0xe0, 0xff, 0x76, 0x00); end();
		runs(10);
		IS(HIGH(0xfe), 0);
		IS(gb.clock - 10 * DOTS_FRAME < 8, 1);
		/* LY = LYC wakes, on the DMG in the M-cycle that sets IF, on the CGB in the next [c9.11, c9.12] */
		{
			unsigned w, sum = 0;

			for (w = m == 2 ? 190 : 80; w < 240; w++) {		/* when can LDH read IF there? */
				fresh(); io(0x45, 7); io(0x41, 0x40); io(0x40, 0x81); wait_line(6); P(0xaf, 0xe0, 0x0f); div_0();
				waits(w); look(0x0f);
				RUN();
				if (R(0) & 2)
					break;
			}
			for (unsigned k = 0; k < 4; k++) {
				fresh(); io(0x45, 7); io(0x41, 0x40); io(0xff, 2); io(0x07, 5); io(0x40, 0x81); wait_line(6);
				P(0xaf, 0xe0, 0x0f); div_0(); P(0xe0, 0x05, 0x76, 0x00); nops(k); look(0x05);
				RUN();
				sum += R(0);
			}
			IS(sum - 3, w + 3 + (m != 0));		/* NOP, and LDH reads in its third */
		}
	}
	group("halt");
}

/* ---------------------------------------------------------------- interrupts */

static void interrupts(void)
{
	EACH_MACHINE {
		kind = (const char *[]){ "DMG", "CGB", "CGB fast" }[m];
		/* the time: 5 M-cycles, and RETI 4 [c8.11]; EI 1, NOP 1.  By hand: at once [c8.8]; a write to IE does it, too */
		TOOK(1 + 1 + 5 + 4, io(0xff, 1); io(0x0f, 1), P(0xfb, 0x00));
		TOOK(3 + 5 + 4, io(0xff, 1); P(0x0e, 0x0f, 0x16, 0x01, 0xfb), P(0x7a, 0xe2));
		TOOK(3 + 5 + 4, io(0x0f, 1); P(0x0e, 0xff, 0x16, 0x01, 0xfb), P(0x7a, 0xe2));
		/* IE, P1 or TAC are written when nothing could come for a long time, and then something does.  INC B counts the
		 * M-cycles.  TIMA runs over in M257: what is fetched in M256 is done, and B began in M11 */
		fresh(); VECTOR(0x50, 0x78, 0xe0, 0x90, 0xd9); P(0xfb);
		timer_begins(5, 0xc0); io(0x0f, 0); io(0xff, 4); P(0x06, 0x00);
		for (unsigned i = 0; i < 250; i++)
			P(0x04);
		RUN();
		IS(R(0), 256 - 15);
		held = PAD_LEFT;					/* in M2 behind the write [6.5] */
		fresh(); VECTOR(0x60, 0x78, 0xe0, 0x90, 0xd9); io(0x00, 0x30); io(0xff, 0x10); P(0x06, 0x00, 0xfb);
		io(0x0f, 0); io(0x00, 0x20); P(0x04, 0x04, 0x04, 0x04, 0x04);
		RUN();
		IS(R(0), 1);
		held = 0;
		/* LD (HL),C; LDH A,(05); LDH (91),A; LDH A,(04); LDH (92),A; RET does the same in the work memory and in the video
		 * memory, and the interrupt comes at the same time */
		for (unsigned k = 0; k < 2; k++) {
			static const uint8_t code[] = { 0x71, 0xf0, 0x05, 0xe0, 0x91, 0xf0, 0x04, 0xe0, 0x92, 0xc9 };
			static uint8_t first[3];

			fresh(); VECTOR(0x50, 0x78, 0xe0, 0x90, 0xd9);
			for (unsigned i = 0; i < sizeof(code); i++)
				store((k ? 0x8000 : 0xc800) + i, code[i]);
			io(0xff, 4); P(0xfb); div_0(); io(0x05, 0xe0); io(0x0f, 0); P(0x21, 0x07, 0xff, 0x01, 0x05, 0x00);
			waits(700); P(0xcd, 0x00, k ? 0x80 : 0xc8);
			for (unsigned i = 0; i < 250; i++)
				P(0x04);
			RUN();
			if (!k)
				memcpy(first, &R(0), 3);
			for (unsigned i = 0; i < 3; i++)
				IS(R(i), first[i]);
			IS(R(0) > 100, 1); IS(R(1), 0xe0); IS(R(2), 733 / 64);	/* DIV is read in M733 */
		}
		/* the order, and each clears its own bit [c8.3]: IF and the number */
		fresh(); io(0xff, 0x1f); io(0x0f, 0x1f);
		for (unsigned i = 0; i < 5; i++)
			VECTOR(0x40 + 8 * i, 0xf0, 0x0f, 0x22, 0x36, (uint8_t)i, 0x23, 0xd9);
		P(0x21, 0xc0, 0xff, 0xfb, 0x00, 0x00);
		RUN();
		for (unsigned i = 0; i < 5; i++) {
			IS(HIGH(0xc0 + 2 * i), 0xe0 | (0x1f & (0x1e << i))); IS(HIGH(0xc1 + 2 * i), i);
		}
		/* bits that are not there [c8.2] */
		fresh(); io(0x0f, 0xe0); io(0xff, 0xe0); P(0xfb, 0x00, 0x76); end();
		runs(3);
		IS(gb.cpu.halted, HALT_YES); IS(gb.cpu.pc, at - 7);
		/* when it is looked at [c8.7]: IF comes in c = M9.  LD A,(HL) fetched in c - 3 ... c, and then DI.  The handler
		 * leaves A as it was */
		for (unsigned k = 0; k < 4; k++) {
			fresh(); io(0xff, 4); P(0x21, 0x0f, 0xff, 0x0e, 0x90, 0xfb);
			VECTOR(0x50, 0x57, 0x3e, 0x01, 0xe0, 0x91, 0x7a, 0xd9);
			timer_begins(5, 0xfe); nops(2 + k); P(0x7e, 0xf3, 0xe2);
			RUN();
			IS(R(0) & 4, k == 2 ? 4 : 0); IS(R(1), k > 0);
		}
		/* DI fetched in c is not done, in c - 1 it is [c8.18] */
		for (unsigned k = 0; k < 2; k++) {
			fresh(); io(0xff, 4); P(0xfb); VECTOR(0x50, 0x3e, 0x01, 0xe0, 0x90, 0xd9);
			timer_begins(5, 0xfe); nops(4 + k); P(0xf3, 0x00, 0x00);
			RUN();
			IS(R(0), k);
		}
		/* the upper byte of PC goes to FFFF: now IE is 02 [c8.12, c8.14].  0000: 10; 0040: 40; 0048: 48 */
		for (unsigned k = 0; k < 3; k++) {
			fresh();
			VECTOR(0x00, 0x3e, 0x10, 0xc3, 0x00, 0x09); VECTOR(0x40, 0x3e, 0x40, 0xc3, 0x00, 0x09);
			VECTOR(0x48, 0x3e, 0x48, 0xc3, 0x00, 0x09);
			P(0x31, k == 2, 0x00);
			io(0xff, 1); io(0x0f, k == 1 ? 3 : 1);
			jump(0x200); P(0xfb, 0x00);			/* PC is 0202 */
			at = 0x900; keep(); look(0x0f); look(0xff);
			P(0x31, 0xfd, 0xff); VECTOR(0x60, 0x3e, 0x99, 0xe0, 0x93, 0xc9);
			io(0xff, 0x10); io(0x0f, 0x10); P(0x00, 0x00);	/* IME is 0 */
			RUN();
			IS(R(0), (const uint8_t[]){ 0x10, 0x48, 0x40 }[k]); IS(R(1), k == 2 ? 0xe0 : 0xe1); IS(R(2), 0x02);
			IS(R(3), 0);
		}
		/* One that goes first comes while another one is on its way [c8.13].  The timer's: in M13.  The serial port's by
		 * hand in Mw: the upper byte of PC goes to memory in w + 4 */
		for (unsigned w = 7; w < 15; w++) {
			fresh(); io(0xff, 0x0c); P(0x0e, 0x0f, 0xfb);
			VECTOR(0x50, 0x3e, 0x50, 0xc3, 0x00, 0x09); VECTOR(0x58, 0x3e, 0x58, 0xc3, 0x00, 0x09);
			timer_begins(5, 0xfd); P(0x3e, 0x08); nops(w - 7); P(0xe2);
			at = 0x900; keep(); look(0x0f);
			RUN();
			/* in M13 the written byte counts, and the timer's is lost [3.8, c8.5]; in M14 it has begun already */
			IS(R(0), w < 9 || w == 13 ? 0x58 : 0x50);
			IS(R(1), w < 9 ? 0xe4 : w == 13 || w == 14 ? 0xe0 : 0xe8);
		}
		/* EI: one more instruction [c8.15]; EI, EI, EI: behind the second [c8.16]; EI, DI: none, EI, NOP, DI: one [c8.17] */
		fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0x78, 0xe0, 0x90, 0xd9);
		P(0x06, 0x00, 0xfb, 0x04, 0x04, 0x04);
		RUN();
		IS(R(0), 1);
		fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9);
		jump(0x200); P(0xfb, 0xfb, 0xfb, 0xfb, 0x00);
		RUN();
		IS(R(0), 2);
		for (unsigned k = 0; k < 2; k++) {
			fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0x3e, 0x77, 0xe0, 0x90, 0xd9);
			P(0xfb); nops(k); P(0xf3, 0x00, 0x00); out++; look(0x0f);
			RUN();
			IS(R(0), k ? 0x77 : 0); IS(R(1), k ? 0xe0 : 0xe1);
		}
		/* writes to LYC and STAT in a program that runs on: the interrupt is that of the new value */
		for (unsigned k = 0; k < 2; k++) {
			fresh(); io(0xff, 2); io(0x45, k ? 7 : 90); io(0x41, k ? 0 : 0x40); io(0x40, 0x81);
			VECTOR(0x48, 0xf0, 0x44, 0xe0, 0x90, 0xaf, 0xe0, 0xff, 0xd9);
			wait_line(5); P(0xaf, 0xe0, 0x0f, 0xfb); io(k ? 0x41 : 0x45, k ? 0x40 : 7); waits(1000); P(0xaf, 0xe0, 0x40);
			run_length = DOTS_FRAME;
			RUN();
			run_length = 3000;
			IS(R(0), 7);
		}
		/* RETI: at once, with the same address once more [c8.19] */
		fresh(); io(0xff, 3); io(0x0f, 3);
		VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9); VECTOR(0x48, 0xc1, 0xc5, 0x79, 0xe0, 0x91, 0xd9);
		jump(0x200); P(0xfb, 0x00, 0x00, 0x00);
		RUN();
		IS(R(0), 2); IS(R(1), 2);
		/* EI, RET: behind the RET [c8.20]. RET out of a handler leaves IME 0, RETI makes it 1, whatever was
		 * before [c8.21] */
		fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9); VECTOR(0x18, 0xfb, 0xc9);
		jump(0x200); P(0xcd, 0x18, 0x00, 0x00, 0x00);
		RUN();
		IS(R(0), 3);
		/* the same where the instruction behind EI is at the end of the high memory, or of a bank */
		fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9);
		P(0x31, 0xf0, 0xdf); io(0xfc, 0xfb); io(0xfd, 0xc9);
		jump(0x200); P(0xcd, 0xfc, 0xff, 0x00, 0x00);
		RUN();
		IS(R(0), 3);
		fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0xc1, 0xc5, 0x79, 0xe0, 0x90, 0xd9);
		VECTOR(0x3ffd, 0xfb, 0x00, 0x3e, 0xc9, 0xc9);		/* LD A,C9 goes over the end, so it is one */
		jump(0x200); P(0xcd, 0xfd, 0x3f, 0x00, 0x00);
		RUN();
		IS(R(0), 0xff);
		for (unsigned k = 0; k < 2; k++) {
			fresh(); io(0xff, 1); io(0x0f, 1); VECTOR(0x40, 0x14, 0xf3, k ? 0xd9 : 0xc9);	/* INC D; DI */
			P(0x16, 0x00, 0xfb, 0x00); io(0x0f, 1); P(0x00, 0x00, 0x7a); keep();
			RUN();
			IS(R(0), 1 + k);
		}
		/* EI when IME is 1 already changes nothing [c8.16]: in the handler IME is 0 [c8.14], also if the interrupt came in
		 * the fetch behind that EI.  The handler makes VBlank wait, and looks whether D was counted up at once */
		for (unsigned k = 0; k < 8; k++) {
			fresh(); io(0xff, 5); P(0x16, 0x00, 0xfb); VECTOR(0x40, 0x14, 0xd9);
			VECTOR(0x50, 0x3e, 0x01, 0xe0, 0x0f, 0xc3, 0x00, 0x09);
			timer_begins(5, 0xfd); nops(k); P(0xfb, 0xfb, 0xfb, 0xfb, 0x00, 0xfb, 0x00, 0xfb, 0x00); at = 0x900;
			P(0x00, 0x00, 0x7a); keep(); P(0xfb, 0x00, 0x00, 0x7a); keep();
			RUN();
			IS(R(0), 0); IS(R(1), 1);
		}
		/* LD (FF0E),SP: FF0F is the second of its writes; INC (HL) on IF, and PUSH to it */
		fresh(); io(0xff, 1); P(0xfb); VECTOR(0x40, 0x3e, 0x01, 0xe0, 0x90, 0xc3, 0x00, 0x09);
		P(0x31, 0x00, 0x01, 0x08, 0x0e, 0xff);
		jump(0x900); P(0x31, 0xfd, 0xff); out++; look(0x0f);
		RUN();
		IS(R(0), 1); IS(R(1), 0xe0);
		fresh(); io(0xff, 3); P(0xfb, 0x21, 0x0f, 0xff, 0x16, 0x00);
		VECTOR(0x48, 0x14, 0xd9); VECTOR(0x40, 0x7a, 0xe0, 0x91, 0xd9);
		io(0x0f, 0x00); P(0x34, 0x7a); keep();			/* 0 to 1: VBlank, at once */
		RUN();
		IS(R(0), 0); IS(R(1), 0);
	}
	group("interrupts");
}

/* ---------------------------------------------------------------- where a run ends, and states */

static void ends(void)
{
	/* a_run() looks at each end of a run of all tests.  Here: LCD on at any place of the run [gb.h, gb_frame()] */
	for (m = 0; m < 2; m++) {
		unsigned at_144 = 0, before = 0, later = 0;

		kind = m ? "CGB" : "DMG";
		fresh_plain(); end();
		put_in();
		for (unsigned n = 1; n < 6; n++) {			/* LCD on: line 144 each time, DOTS_FRAME apart */
			a_run();
			IS(gb.lcd.line, 144);
			IS(gb.clock - ((n - 1) * DOTS_FRAME + 144 * DOTS_LINE + 56) < 24, 1);
		}
		for (unsigned k = 0; k < 154; k += 1 + 2 * m) {
			fresh(); waits(114 * k + k % 7); io(0x40, 0x81); end();
			put_in();
			for (unsigned n = 0; n < 4; n++) {
				const int on = n && gb.lcd.lcdc & 0x80;	/* and it stays on; the program begins with it off */

				a_run();
				if (on)
					IS(gb.lcd.line, 144);
				if (gb.lcd.line == 144) at_144++; else if (gb.lcd.line < 144) before++; else later++;
			}
		}
		fresh(); end();						/* off: the first instruction that ends there or later */
		runs(5);
		IS(gb.clock - 5 * DOTS_FRAME < 12, 1);
		IS(at_144 > 100, 1); IS(before > 10, 1); IS(later < 60, 1);
		/* runs end while it sleeps; then the way into the interrupt needs the stack, in bank 3 on the CGB */
		fresh(); io(0x70, 3); P(0x31, 0xf0, 0xdf); store(0xdfee, 0x11); store(0xdfef, 0x22); io(0xff, 4);
		VECTOR(0x50, 0xd9); io(0x05, 0xf0); io(0x07, 4); P(0xfb, 0x76, 0x00);
		at_144 = at;
		far_look(0xdfee); far_look(0xdfef);
		RUN();
		IS(R(0) | R(1) << 8, at_144 - 1);
		/* off and on again all the time, at many distances */
		for (unsigned k = 0; k < 20; k++) {
			fresh();
			for (unsigned i = 0; i < 9; i++) {
				waits(700 * ((k * 7 + i * 5) % 13) + k); io(0x40, 0x81);
				waits(900 * ((k * 3 + i * 11) % 17) + i); P(0xaf, 0xe0, 0x40);
			}
			RUN();
		}
	}
	group("runs");
}

static uint32_t seed = 1;
static unsigned chance(unsigned n)
{
	seed = seed * 1103515245 + 12345;
	return (seed >> 8) % n;
}
/* A program that does everything, from any state; what is wrong is wrong if the sanitizers say so, or if it hangs */
static void busy(void)
{
	static const uint8_t code[] = {
		0x21, 0x00, 0xc0, 0x31, 0xf0, 0xdf,
		0x3e, 0xe7, 0xe0, 0x40, 0x3e, 0x78, 0xe0, 0x41, 0x3e, 0x1f, 0xe0, 0xff, 0x3e, 0x05, 0xe0, 0x07, 0xfb,
		0xf0, 0x44, 0xe0, 0x43, 0xe0, 0x45, 0xe0, 0x11, 0xe0, 0x1d, 0x3e, 0x87, 0xe0, 0x14, 0xe0, 0x1e, 0xe0, 0x23,
		0x3e, 0x81, 0xe0, 0x02, 0xe0, 0x46, 0x3e, 0x85, 0xe0, 0x55, 0x2a, 0xea, 0x00, 0xa0, 0xea, 0x00, 0x20,
		0xea, 0x00, 0x40,
		0xfa, 0x00, 0xa1, 0xea, 0x00, 0x98, 0xe0, 0x69, 0xe0, 0x70, 0xe0, 0x4f, 0xcb, 0xa4, 0x76, 0x00, 0x18, 0xcb,
	};

	fresh_plain();
	put(code, sizeof(code));
}
static void states(unsigned times)
{
	static const uint8_t type[] = { 0x00, 0x03, 0x06, 0x0d, 0x10, 0x13, 0x1b, 0x1e, 0x20, 0x22, 0xfc, 0xfd, 0xfe, 0xff };
	static uint8_t good[sizeof(gb_t)], bad[sizeof(gb_t)];
	unsigned fit = 0, not = 0, boards = 0;

	for (unsigned t = 0; t < 2 * sizeof(type); t++) {
		m = t & 1;
		kind = m ? "CGB" : "DMG";
		cart_type = type[t >> 1];
		busy();
		if (put_in())
			continue;					/* a chip that is not built */
		boards++;
		for (unsigned i = 0; i < 6; i++)
			a_run();
		memcpy(good, &gb, sizeof(gb));
		for (unsigned i = 0; i < 90 * times; i++) {
			const unsigned from = offsetof(gb_t, high), n = offsetof(gb_t, sram) - from;

			memcpy(bad, good, sizeof(gb));
			switch (i % 3) {
			case 0:						/* a few bytes, anywhere but in the big memories */
				for (unsigned k = 1 + chance(4); k; k--)
					bad[from + chance(n)] = (uint8_t)(i % 2 ? chance(256) : chance(4) * 85);
				break;
			case 1:						/* the board's */
				for (unsigned k = 0; k < sizeof(board_t); k++)
					if (i % 2 || !chance(4))
						bad[offsetof(gb_t, board) + k] = (uint8_t)chance(256);
				break;
			default:					/* one struct, from some byte on */
				for (unsigned k = chance(n), e = k + 1 + chance(40); k < e && k < n; k++)
					bad[from + k] = (uint8_t)chance(256);
				break;
			}
			if (!gb_fits(bad)) {
				not++;
				continue;
			}
			fit++;
			memcpy(&gb, bad, sizeof(gb));
			gb_loaded();
			for (unsigned k = 0; k < 3; k++) {
				const uint32_t was = gb.clock;

				if (gb.run_end - gb.clock > 12000)
					gb.run_end = gb.clock + 12000;	/* a third of a run is enough */
				gb_frame();
				cart_run();
				gb_sounds = 0;
				if (gb.clock - was > 3 * DOTS_FRAME)
					IS(gb.clock - was, DOTS_FRAME);
			}
		}
	}
	/* what no state can be */
	static gb_t s;
#define NOT(what, v) do { memcpy(&s, good, sizeof(s)); IS(gb_fits(&s), 1); s.what = (v); IS(gb_fits(&s), 0); } while (0)
	NOT(run_end, s.clock + 3 * DOTS_FRAME); NOT(run_end, s.clock - 5); NOT(cgb, 1 - s.cgb); NOT(svbk, 8); NOT(reload, 3);
	NOT(falls, 17); NOT(p1_wait, 3); NOT(dma_at, 162); NOT(dma_wait, 3); NOT(hdma_due, 3); NOT(hdma_left, 128);
	NOT(cpu.ime, 2); NOT(cpu.ei, 2); NOT(cpu.halted, HALT_LOCKED + 1); NOT(cpu.af, 0x1201); NOT(fast, 2);
	NOT(lcd.line, 154); NOT(lcd.dot, 456); NOT(lcd.mode, 4); NOT(lcd.vbk, 2); NOT(lcd.objects, 11);
	NOT(lcd.object_n[9], 40);
	cart_type = 0;
	IS(boards >= 20, 1); IS(fit > 1000, 1); IS(not > 100, 1);
	group("states");
}

int main(int argc, char **argv)
{
	gb_blind = 1;
	if (argc > 1) {						/* t N [SEED]: only states, N times as many */
		seed = argc > 2 ? (uint32_t)atoi(argv[2]) : 1;
		states((unsigned)atoi(argv[1]));
		return wrong != 0;
	}
	registers();
	memory();
	timer();
	serial();
	pad();
	dma();
	hdma();
	speed();
	halt();
	interrupts();
	ends();
	states(1);
	printf("machine: %lu tests, %lu wrong\n", looks, wrong);
	return wrong != 0;
}
