/* SPDX-License-Identifier: MIT
 *
 * vdp.c [PROGRAMS]: checks ../vdp.c, the picture chip without its drawing.  Fact by fact first: counters, events of a
 * line and of a picture, interrupts, the two ports, the memories, the queue, and DMA with its times.  Then PROGRAMS
 * (400) short programs of random accesses, each run twice with other steps of time: both must end in the same state.
 * Returns 1 if anything is wrong.  vdp_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -o vdp vdp.c && ./vdp
 *
 * Written from: facts/vdp.md; the numbers in the comments are its facts.  Expected values are worked out from them,
 * where it can be done in another way than ../vdp.c does it.
 * No source of an emulator was read for it.
 *
 * What the facts leave open is marked "open": such a check only keeps ../vdp.c as its head says.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../md.h"
/* what vdp.c tells a fast painter (md.h) is looked at here, too: beside() */
#undef PICTURE
#define PICTURE(call) call
static void painter_register(unsigned r, uint8_t value);
static void painter_colour(unsigned i, uint16_t value);
static void painter_vscroll(unsigned i, uint16_t value);
static void painter_vram(unsigned at, unsigned n);
static void painter_flags(void);
static void painter_loaded(void);
#include "../vdp.c"

/* ---------------------------------------------------------------- stand-ins for the other parts */

md_t md;
cart_t cart;

static struct { unsigned line; uint16_t probe, scroll[2]; unsigned done; } drawn[2000];
static unsigned draws;
static uint16_t *probe = md.vram;		/* what a line looks at */
static unsigned beside_now;			/* the chip runs beside the slow one: beside() */
static void line_beside(unsigned y);
void picture_line(unsigned y)
{
	if (beside_now) {
		line_beside(y);
		return;
	}
	if (draws < 2000) {
		drawn[draws].line = y;
		drawn[draws].probe = *probe;
		memcpy(drawn[draws].scroll, md.vdp.scroll, sizeof(md.vdp.scroll));
		drawn[draws].done = 0;
		while (drawn[draws].done < 0x8000 && md.vram[drawn[draws].done])
			drawn[draws].done++;
	}
	draws++;
}

static uint32_t z80_calls[100];
static unsigned z80_n, z80_line_then;
static unsigned z80_waits;			/* so many clocks it lets the 68000 wait */
static unsigned z80_words;			/* and so many words it writes to the data port */
static uint32_t taken_from;
static void bus_beside(uint32_t from, uint32_t to);
static void z80_beside(unsigned slowly, uint32_t clock);
void bus_taken(uint32_t from, uint32_t to)
{
	taken_from = from;
	md.bus_end = to;
	if (beside_now)
		bus_beside(from, to);
}
void z80_to(uint32_t clock)
{
	if (beside_now) {
		z80_beside(0, clock);
		return;
	}
	if (z80_n < 100)
		z80_calls[z80_n] = clock;
	z80_n++;
	z80_line_then = md.z80_int;
	md.clock += z80_waits;
	for (; z80_words; z80_words--)
		vdp_write(0, (uint16_t)z80_words);
}

/* what a DMA finds: a number for each word of the 16 MB, never 0.  The work memory shows up again and again (md.h) */
static uint32_t asked[0x10000], asks;
static uint16_t word_at(uint32_t a)
{
	if (a >= 0xe00000)
		a |= 0xff0000;
	return (uint16_t)((a >> 1) * 0x9e35 ^ a >> 17) | 0x100;
}
uint16_t md_word(uint32_t a)
{
	asked[asks++ & 0xffff] = a;
	md.open_bus = 0xffff;				/* as machine.c leaves it */
	return word_at(a);
}

/* What a DMA may take as a run, as cart.c says it: 512 KiB with nothing but program.  Beside the slow one every second
 * piece below 400000 is one, and in one of them a word is something else: there the piece has a wrong one */
enum { HOLE = 0x112344 };
static unsigned pieces_there, from_pieces;
const uint16_t *cart_piece(uint32_t a, uint32_t *hole)
{
	static uint16_t piece[8][0x40000];
	static uint8_t made[8];
	const unsigned p = a >> 19;

	*hole = p == HOLE >> 19 ? HOLE : 0xffffffff;
	if (!pieces_there || p > 7 || p % 2)
		return NULL;
	for (unsigned i = 0; !made[p] && i < 0x40000; i++)
		piece[p][i] = word_at(p << 19 | i << 1);
	made[p] = 1;
	piece[HOLE >> 19][(HOLE & 0x7ffff) >> 1] = 0;
	from_pieces++;
	return piece[p];
}

/* ---------------------------------------------------------------- checks */

static unsigned checks, failed, group_checks, group_failed;

static void check(const char *what, long got, long want)
{
	checks++;
	group_checks++;
	if (got == want)
		return;
	failed++;
	if (group_failed++ < 8)
		printf("  %s: %ld ($%lx), should be %ld ($%lx)\n", what, got, (unsigned long)got, want,
		       (unsigned long)want);
}
static void group(const char *name)
{
	printf("%-44s %7u checks, %u wrong\n", name, group_checks, group_failed);
	group_checks = group_failed = 0;
}
static uint32_t seed = 1;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

/* ---------------------------------------------------------------- the 68000 */

enum { DATA = 0, CONTROL = 4, COUNTER = 8 };
/* 5.1; 2.4 and 2.5 */
enum { EMPT = 0x200, FULL = 0x100, F = 0x80, SOVR = 0x40, C = 0x20, ODD = 0x10, VB = 8, HB = 4, DMA = 2, PAL = 1 };
enum { VRAM = 1, CRAM = 3, VSRAM = 5, FROM_VRAM = 0, FROM_CRAM = 8, FROM_VSRAM = 4, START = 0x20 };

static void reg(unsigned r, unsigned value) { vdp_write(CONTROL, (uint16_t)(0x8000 | r << 8 | value)); }
static void command(unsigned code, unsigned a)		/* 2.2 */
{
	vdp_write(CONTROL, (uint16_t)((code & 3) << 14 | (a & 0x3fff)));
	vdp_write(CONTROL, (uint16_t)((code >> 2) << 4 | a >> 14));
}
static void data(unsigned w) { vdp_write(DATA, (uint16_t)w); }
static unsigned status_word(void) { return vdp_read(CONTROL); }

enum { NTSC = 0, IS_PAL = 1, H32 = 0, H40 = 1, OFF = 0, ON = 0x40 };
/* power on, mode 5, DMA allowed, address step 2.  The clock starts shortly before it runs over */
static void begin(unsigned pal, unsigned h40, unsigned shown)
{
	static uint16_t ram[0x8000];

	if (!ram[0])
		for (unsigned i = 0; i < 0x8000; i++)
			ram[i] = word_at(0xff0000 + 2 * i);
	memset(&md, 0, sizeof(md));
	memcpy(md.ram, ram, sizeof(ram));
	memset(&cart, 0, sizeof(cart));
	cart.pal = (uint8_t)pal;
	md.clock = 0u - 700 * 3420u;
	vdp_power();
	reg(1, 0x14 | shown);
	reg(12, h40 ? 0x81 : 0);
	reg(15, 2);
	draws = z80_n = asks = 0;
	probe = md.vram;
}
enum { SOON = 100 };		/* clocks until the 68000 has noticed that an interrupt was switched on, 7.15 */
/* lets time pass until that clock of that line */
static void go(unsigned line, unsigned at)
{
	unsigned lines = 0;

	do {
		md.clock = md.vdp.line_at + 3420;
		vdp_to(md.clock);
	} while (md.vdp.line != line && ++lines < 1000);
	if (md.vdp.line != line)
		check("the line comes", md.vdp.line, line);
	md.clock += at;
	vdp_to(md.clock);
}
static void pass(unsigned clocks)
{
	md.clock += clocks;
	vdp_to(md.clock);
}
static void dma_registers(uint32_t from, unsigned n)		/* 4.2, 14.1; from is an address of bytes */
{
	reg(19, n & 0xff);
	reg(20, n >> 8 & 0xff);
	reg(21, from >> 1 & 0xff);
	reg(22, from >> 9 & 0xff);
	reg(23, from >> 17 & 0x7f);
}

/* ---------------------------------------------------------------- the H counter: a list of half dots, 6.11 and 6.13 */

static uint16_t h_at[2][3420];			/* all 9 bits */
static uint16_t clock_at[2][512];		/* where each count begins */
static uint16_t dot_at[2][420];			/* and each dot */

static void half_dots(unsigned w, unsigned *at, unsigned *half, unsigned n, unsigned clocks)
{
	for (; n--; ++*half)
		for (unsigned i = 0; i < clocks; i++) {
			unsigned dot = *half / 2, h = w ? dot < 35 ? 0x14a + dot : 0x1c9 + dot - 35 :
							  dot < 30 ? 0x10a + dot : 0x1d2 + dot - 30;

			if (!i && !(*half & 1))
				dot_at[w][dot] = clock_at[w][h & 0x1ff] = (uint16_t)*at;
			h_at[w][(*at)++] = h & 0x1ff;
		}
}
static void counters_of_a_line(void)
{
	unsigned at = 0, half = 0;

	half_dots(0, &at, &half, 2 * 342, 5);
	check("clocks in a line of H32", at, 3420);
	at = half = 0;
	half_dots(1, &at, &half, 2 * 39, 4);			/* up to 1CC */
	check("H40: the sync begins", at, 312);
	for (unsigned i = 0; i < 3; i++) {			/* Nemesis' table of the sync */
		half_dots(1, &at, &half, 15, 5);
		half_dots(1, &at, &half, 2, 4);
	}
	half_dots(1, &at, &half, 13, 5);
	check("H40: the sync is 314 clocks long", at, 312 + 314);
	half_dots(1, &at, &half, 2, 5);
	half_dots(1, &at, &half, 2 * 420 - half, 4);
	check("clocks in a line of H40", at, 3420);
	for (unsigned w = 0; w < 2; w++) {
		begin(NTSC, w, ON);
		go(100, 0);
		for (at = 0; at < 3420; at++, pass(1))
			check("counter", vdp_read(COUNTER), (at < 3420 ? 100 : 101) << 8 | h_at[w][at] >> 1);
		check("a line later", vdp_read(COUNTER), 101 << 8 | (w ? 0xa5 : 0x85));	/* 6.12: V steps there */
	}
	/* 6.16: M3 */
	begin(NTSC, H40, ON);
	go(50, 1500);
	reg(0, 6);
	pass(9000);
	check("held", vdp_read(COUNTER), 50 << 8 | h_at[1][1500] >> 1);
	reg(0, 6);
	check("not taken again while it is held", vdp_read(COUNTER), 50 << 8 | h_at[1][1500] >> 1);
	reg(0, 4);
	check("let go", vdp_read(COUNTER) >> 8, 50 + (1500 + 9000) / 3420);
	check("other addresses", vdp_read(0xe), vdp_read(COUNTER));		/* open: 1.7 */
	group("H counter");
}

/* ---------------------------------------------------------------- lines, 6.14, 6.15 */

static void lines_of_a_picture(void)
{
	static const struct { unsigned pal, v30, lines, last, first; } kind[3] = {
		{ NTSC, 0, 262, 0x0ea, 0x1e5 }, { IS_PAL, 0, 313, 0x102, 0x1ca }, { IS_PAL, 8, 313, 0x10a, 0x1d2 },
	};

	for (unsigned k = 0; k < 3; k++)
		for (unsigned interlace = 0; interlace < 8; interlace += 2) {
			unsigned v = 0, height = kind[k].v30 ? 240 : 224;

			begin(kind[k].pal, H40, ON);
			reg(1, 0x14 | ON | kind[k].v30);
			reg(12, 0x81 | interlace);
			go(kind[k].lines - 1, 0);		/* what is set is taken over there */
			go(0, 0);
			for (unsigned i = 0; i < kind[k].lines; i++, v = v == kind[k].last ? kind[k].first : v + 1) {
				unsigned seen = v;

				if (interlace == 2)
					seen = (v & 0xfe) | v >> 8;
				if (interlace == 6)
					seen = (v << 1 & 0xfe) | (v >> 7 & 1);
				check("V", vdp_read(COUNTER) >> 8, seen & 0xff);
				check("VB", !!(status_word() & VB), v >= height && v < 0x1ff);		/* 5.5 */
				pass(3420);
			}
			check("V after the last", v, 0x200);
			check("line 0 again", vdp_read(COUNTER) >> 8, 0);
		}
	/* V30 with 60 pictures: open.  240 lines of 262 */
	begin(NTSC, H40, ON);
	reg(1, 0x1c | ON);
	go(261, 0);
	draws = 0;
	go(0, 0);
	go(261, 0);
	check("NTSC, V30: lines shown", draws, 240);
	check("height", md_lines, 240);
	/* 5.5 to the clock, and 5.6 */
	begin(NTSC, H40, ON);
	go(223, 3419);
	check("VB before", !!(status_word() & VB), 0);
	pass(1);
	check("VB from E0 on", !!(status_word() & VB), 1);
	go(260, 3419);
	check("VB in 1FE", !!(status_word() & VB), 1);
	pass(1);
	check("no VB in 1FF", !!(status_word() & VB), 0);
	reg(1, 0x14);
	check("VB with the picture off", !!(status_word() & VB), 1);
	go(100, 0);
	check("also in the picture", !!(status_word() & VB), 1);
	check("PAL bit", status_word() & PAL, 0);
	begin(IS_PAL, H32, ON);
	check("PAL bit", status_word() & PAL, 1);
	group("lines, V counter, VB");
}

/* ---------------------------------------------------------------- events, 6.12, 5.4, 7.13, 12.8 */

static void events(void)
{
	static const unsigned hb[2][2] = { { 280, 860 }, { 224, 868 } }, f[2] = { 770, 788 }, edge[2] = { 1000, 988 };

	for (unsigned w = 0; w < 2; w++) {
		uint32_t zero, f_at;

		check("HB set at", clock_at[w][w ? 0x166 : 0x126], hb[w][0]);
		check("HB cleared at", clock_at[w][w ? 0x00b : 0x00a], hb[w][1]);
		check("F at", clock_at[w][1], f[w]);
		check("left edge at", clock_at[w][w ? 0x01a : 0x018], edge[w]);
		for (unsigned line = 10; line < 240; line += 220) {		/* 5.5: also in blanking */
			begin(NTSC, w, ON);
			go(line, 0);
			for (unsigned i = 0; i < 3420; i++, pass(1))
				check("HB", !!(status_word() & HB), i >= hb[w][0] && i < hb[w][1]);
		}
		begin(NTSC, w, ON);
		reg(10, 255);
		go(0, 0);
		zero = md.clock;
		md.vdp.vint = md.z80_int = 0;
		go(224, f[w] - 1);
		check("no F yet", status_word() & F, 0);
		check("nothing for the Z80", md.z80_int, 0);
		z80_n = 0;
		pass(1);
		f_at = md.clock;
		check("F", !!(status_word() & F), 1);
		check("F stays when it is read", !!(status_word() & F), 1);	/* 5.4 */
		check("time to F", f_at - zero, 224 * 3420 + f[w]);
		check("the Z80 is asked", md.z80_int, 1);
		check("for a line", md.z80_int_end - f_at, 3420);
		check("it was brought up to that clock", z80_calls[0] - f_at, 0);
		check("once", z80_n, 1);
		check("before its line changed", z80_line_then, 0);
		check("level", vdp_level(), 0);
		reg(1, 0x34 | ON);
		pass(SOON);
		check("level when it is switched on", vdp_level(), 6);			/* 7.14 */
		reg(1, 0x14 | ON);
		check("off again", vdp_level(), 0);
		go(224, f[w] - 1 - SOON);
		check("F stays for a picture", !!(status_word() & F), 1);	/* 5.4 */
		reg(1, 0x34 | ON);
		pass(SOON);
		check("time between two", md.clock + 1 - f_at, 262 * 3420);
		vdp_taken(6);
		check("taken", status_word() & F, 0);
		check("next one comes at once", (pass(1), !!(status_word() & F)), 1);
		begin(IS_PAL, w, ON);
		reg(1, 0x1c | ON);
		go(312, 0);
		md.vdp.vint = 0;
		go(224, 3000);
		check("V30: no F in 224", status_word() & F, 0);
		go(240, f[w] - 1);
		check("V30: none yet in 240", status_word() & F, 0);
		pass(1);
		check("V30: F in 240", !!(status_word() & F), 1);
	}
	/* 14.68 us from the last line interrupt to F: 7.5 has 14.7 */
	check("line interrupt to F, 1/100 us", (long)(788 / 53.693175 * 100 + 0.5), 1468);
	/* 12.8 */
	begin(NTSC, H40, ON);
	go(230, 0);
	check("no ODD without interlace", status_word() & ODD, 0);
	reg(12, 0x83);
	go(224, 787);
	check("ODD in the first", !!(status_word() & ODD), 0);
	pass(1);
	check("then", !!(status_word() & ODD), 1);
	go(224, 787);
	check("and stays", !!(status_word() & ODD), 1);
	pass(1);
	check("and goes", !!(status_word() & ODD), 0);
	go(224, 1000);
	reg(12, 0x81);
	go(224, 1000);
	check("and is off without interlace", !!(status_word() & ODD), 0);
	group("events of a line, F, ODD");
}

/* each shown line once, in its order, at its left edge, with the memory of that moment */
static void drawing(void)
{
	for (unsigned w = 0; w < 2; w++)
		for (unsigned pal = 0; pal < 2; pal++) {
			unsigned height = pal ? 240 : 224, all = pal ? 313 : 262;

			begin(pal, w, ON);
			if (pal)
				reg(1, 0x1c | ON);
			go(all - 1, 0);
			go(0, 0);
			draws = 0;
			md.vdp.frame_done = 0;
			for (unsigned y = 0; y < height; y++) {
				if (y)
					go(y, 0);
				pass(w ? 987 : 999);					/* 6.12 */
				check("lines before the edge", draws, y);
				check("not done", md.vdp.frame_done, 0);
				pass(1);
				check("lines behind it", draws, y + 1);
				check("line", drawn[y].line, y);
			}
			check("done", md.vdp.frame_done, 1);
			check("width", md_width, w ? 320 : 256);
			check("height", md_lines, height);
			md.vdp.frame_done = 0;
			go(all - 1, 3419);
			check("none in blanking", draws, height);
			check("done once", md.vdp.frame_done, 0);
		}
	/* a word that is there before the edge counts for that line */
	begin(NTSC, H40, ON);
	command(VRAM, 0x100);
	probe = md.vram + 0x80;
	go(20, 987);
	draws = 0;
	data(0x1234);
	go(21, 988);
	command(VRAM, 0x100);
	data(0x5678);
	go(22, 1000);
	check("before the edge", drawn[0].probe, 0x1234);
	check("behind the edge", drawn[1].probe, 0x1234);
	check("next line", drawn[2].probe, 0x5678);
	/* a width that changes in the picture: open.  Lines above get black beside them */
	begin(NTSC, H32, ON);
	go(261, 0);
	md_picture[4][300] = md_picture[4][255] = md_picture[60][300] = 0x777;
	go(50, 0);
	check("narrow", md_width, 256);
	reg(12, 0x81);
	go(60, 0);
	check("wide from then on", md_width, 320);
	check("black beside the narrow lines", md_picture[4][300], 0);
	check("but not in them", md_picture[4][255], 0x777);
	check("nor below", md_picture[60][300], 0x777);
	group("which lines are drawn, and when");
}

/* ---------------------------------------------------------------- the horizontal scroll, 8.15 */

/* Each word of the table has a number of its own; once it must be read already, all get lost.  So the numbers that
 * picture.c gets show which entry was read, and when */
static void number_table(unsigned table, unsigned more)
{
	for (unsigned i = 0; i < 512; i++)
		md.vram[table / 2 + i] = (uint16_t)(0x1000 + more + i);
}
static void scroll(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned read = clock_at[w][w ? 0x1eb : 0x1e9];			/* 47 dots before 01A or 018 */

		for (unsigned mode = 0; mode < 4; mode++)			/* 8.5, 8.11 */
			for (unsigned y = 0; y < 224; y += y % 13 + 1) {
				unsigned entry = mode == 3 ? y : mode == 2 ? y / 8 * 8 : mode == 1 ? y % 8 : 0;
				unsigned table = y & 2 ? 0xb000 : 0xb400;

				begin(NTSC, w, ON);
				reg(13, table >> 10 | (y & 1 ? 0xc0 : 0));	/* 4.4 */
				reg(11, mode);
				if (y % 3 == 1)
					reg(12, w ? 0x87 : 6);			/* 12.6: the lines of a field count */
				number_table(table, 0x300);
				go(y ? y - 1 : 261, 3000);
				number_table(table, 0);
				go(y, y & 1 ? read : 900);
				number_table(table, 0x600);
				draws = 0;
				go(y, 1000);
				check("scroll of A", drawn[0].scroll[0], 0x1000 + 2 * entry);
				check("scroll of B", drawn[0].scroll[1], 0x1001 + 2 * entry);
			}
		/* to the clock */
		for (unsigned late = 0; late < 2; late++) {
			begin(NTSC, w, ON);
			reg(13, 0x2c);
			go(70, read - 1 + late);
			md.vram[0x5800] = 0x77;
			draws = 0;
			go(72, 0);
			check("the clock of the read", drawn[0].scroll[0], late ? 0 : 0x77);
			check("the next line", drawn[1].scroll[0], 0x77);
		}
		/* DISP = 0 at that moment: the value of the line before stays */
		begin(NTSC, w, ON);
		reg(13, 0x2c);
		md.vram[0x5800] = 0x11;
		go(80, 0);
		md.vram[0x5800] = 0x22;
		reg(1, 0x14);
		go(80, 900);
		reg(1, 0x14 | ON);
		draws = 0;
		go(82, 0);
		check("read with DISP = 0", drawn[0].scroll[0], 0x11);
		check("then again", drawn[1].scroll[0], 0x22);
		/* what waits in the queue is not there yet.  A word has left it, one or two are behind each other */
		for (unsigned plane = 0; plane < 2; plane++)
			for (unsigned gone = 0; gone < 2; gone++)
				for (unsigned n = 1; n <= 4; n++) {
					begin(NTSC, w, ON);
					reg(13, 0x2c);
					reg(15, 0);
					md.vram[0x5800 + plane] = 0x33;
					md.vram[0x5801 - plane] = 0x34;
					go(90, 1100);
					command(VRAM, 0xb000 + 2 * plane);
					if (gone)
						data(0x44);
					go(91, read - 200);
					for (unsigned i = 0; i < n; i++)
						data(0x55 + i);
					draws = 0;
					go(94, 0);
					check("waits", drawn[0].scroll[plane], gone ? 0x44 : 0x33);
					check("the other plane", drawn[1].scroll[!plane], 0x34);
					check("is there", drawn[2].scroll[plane], 0x54 + n);
				}
		/* the same with words that a DMA has left there */
		begin(NTSC, w, ON);
		reg(13, 0x2c);
		md.vram[0x5801] = 0x33;
		dma_registers(0x2000, 2);
		go(91, read - 200);
		command(VRAM | START, 0xb000);
		check("the DMA is over before", md.clock - md.vdp.line_at < read, 1);
		draws = 0;
		go(93, 0);
		check("the DMA waits", drawn[0].scroll[1], 0x33);
		check("is there", drawn[1].scroll[1], word_at(0x2002));
	}
	group("horizontal scroll");
}

/* ---------------------------------------------------------------- the line interrupt, 7.4, 7.12 */

static void line_interrupt(void)
{
	static const unsigned n[] = { 0, 1, 2, 10, 94, 111, 112, 223, 224, 225, 255 };

	for (unsigned v30 = 0; v30 < 2; v30++)
		for (unsigned k = 0; k < sizeof(n) / sizeof(*n); k++) {
			unsigned last = v30 ? 240 : 224, count = 0;

			begin(IS_PAL, H40, k & 1 ? ON : OFF);			/* 7.14: the picture may be off */
			reg(1, 0x14 | (v30 ? 8 : 0));
			reg(10, n[k]);
			go(311, 0);
			go(312, 0);
			md.vdp.hint = 0;
			for (unsigned line = 0; line < 313; line++) {
				/* when V steps to N, 2N + 1, ... as long as they are not below 224 (240) */
				int want = line <= last && (line + 1) % (n[k] + 1) == 0;

				pass(3419);
				check("not before the line is over", md.vdp.hint, 0);
				pass(1);
				check("line interrupt", md.vdp.hint, want);
				count += md.vdp.hint;
				md.vdp.hint = 0;
			}
			check("how many", count, (last + 1) / (n[k] + 1));
		}
	{	/* the example of G p.24-25: after which lines they come,
		and what the routine writes to register 10 then */
		static const struct { uint8_t after; int next; } example[7] = {
			{ 10, 0 }, { 22, -1 }, { 23, -1 }, { 24, 92 }, { 25, 0 }, { 118, -1 }, { 119, -1 } };
		unsigned seen = 0;

		begin(NTSC, H40, ON);
		reg(10, 11);
		go(260, 0);
		go(261, 0);
		md.vdp.hint = 0;
		for (unsigned line = 0; line < 121; line++) {
			pass(3420);
			if (!md.vdp.hint)
				continue;
			md.vdp.hint = 0;
			if (seen < 7) {
				check("example", line - 1, example[seen].after);
				if (example[seen].next >= 0)
					reg(10, (unsigned)example[seen].next);
			}
			seen++;
		}
		check("all of them", seen, 7);
	}
	/* a new N counts from the next interrupt on (7.4) */
	begin(NTSC, H40, ON);
	reg(10, 9);
	go(0, 0);
	go(5, 0);
	reg(10, 3);
	md.vdp.hint = 0;
	go(8, 3419);
	check("the old one still counts", md.vdp.hint, 0);
	pass(1);
	check("at line 9", md.vdp.hint, 1);
	md.vdp.hint = 0;
	go(12, 3419);
	check("then the new one", md.vdp.hint, 0);
	pass(1);
	check("at line 13", md.vdp.hint, 1);
	group("line interrupt");
}

/* 7.15: what is switched on and waits is not seen in the bus cycle after the write, but an instruction later */
static void switching_on(void)
{
	begin(NTSC, H40, ON);
	reg(10, 0);
	go(230, 0);
	for (unsigned both = 0; both < 2; both++)
		for (unsigned line = 0; line < 2; line++) {
			/* with both, the other one is on already */
			reg(0, both && !line ? 0x14 : 4);
			reg(1, ON | (both && line ? 0x34 : 0x14));
			pass(SOON);
			check("before", vdp_level(), both ? line ? 6 : 4 : 0);
			reg(!line, line ? 0x14 : 0x34 | ON);
			for (unsigned i = 0; i <= 4; i++, pass(7))
				check("not yet", vdp_level(), both ? line ? 6 : 4 : 0);
			pass(4 * 7);
			check("then", vdp_level(), both || !line ? 6 : 4);
			reg(!line, line ? 4 : 0x14 | ON);
			check("off at once", vdp_level(), both ? line ? 6 : 4 : 0);
		}
	/* one after the other with one move.l: the first one is seen, and the chip then forgets the frame (7.11) */
	reg(0, 4);
	reg(1, 0x14 | ON);
	pass(SOON);
	reg(0, 0x14);
	pass(4 * 7);
	reg(1, 0x34 | ON);
	check("the first is seen", vdp_level(), 4);
	pass(SOON);
	vdp_taken(4);
	check("the frame is forgotten", status_word() & F, 0);
	check("the line still waits", vdp_level(), 4);
	group("interrupts that are switched on late");
}

static void interrupts(void)
{
	/* 7.14: waits until it is switched on, and until it is taken */
	begin(NTSC, H40, ON);
	reg(10, 0);
	go(0, 0);
	go(100, 0);
	md.vdp.vint = 0;
	check("line, off", vdp_level(), 0);
	reg(0, 0x14);
	pass(SOON);
	check("line, on", vdp_level(), 4);
	status_word();
	check("reading does not take it", vdp_level(), 4);
	vdp_taken(4);
	check("taken", vdp_level(), 0);
	/* 7.11, 7.8: both wait */
	go(224, 0);
	reg(1, 0x34 | ON);
	check("No. 224", vdp_level(), 4);
	pass(787);
	check("still that one", vdp_level(), 4);
	pass(1);
	check("now the frame", vdp_level(), 6);
	vdp_taken(4);						/* the 68000 had decided for 4 */
	check("the frame interrupt is lost", !!(status_word() & F), 0);
	check("the line comes again", vdp_level(), 4);
	vdp_taken(4);
	check("nothing left", vdp_level(), 0);
	/* the frame interrupt comes while the 68000 is taking the other one: the chip is not brought up yet */
	go(224, 700);
	check("line", vdp_level(), 4);
	md.clock += 100;
	vdp_taken(4);
	check("lost as well", md.vdp.vint, 0);
	check("line again", md.vdp.hint, 1);
	/* 7.11: only what is switched on is asked for */
	go(224, 800);
	reg(1, 0x14 | ON);
	check("only the line is on", vdp_level(), 4);
	vdp_taken(4);
	check("the line is taken", md.vdp.hint, 0);
	check("the frame still waits", !!(status_word() & F), 1);
	vdp_taken(6);
	check("nobody asks, nothing is taken", !!(status_word() & F), 1);
	/* 7.14 */
	go(261, 0);
	check("over the next picture", !!(status_word() & F), 1);
	group("interrupts");
}

/* ---------------------------------------------------------------- the control port, 2.1 to 2.13 */

static void control_port(void)
{
	static const uint8_t codes[6] = { VRAM, CRAM, VSRAM, FROM_VRAM, FROM_CRAM, FROM_VSRAM };

	/* 4.2: before bit 2 of register 1 is set there are only registers 0 to 10 */
	memset(&md, 0, sizeof(md));
	vdp_power();
	for (unsigned r = 0; r < 24; r++)
		reg(r, 0xa0 | r);
	for (unsigned r = 0; r < 24; r++)
		check("power on", md.vdp.reg[r], r < 11 ? 0xa0 | r : 0);
	reg(1, 4);
	for (unsigned r = 0; r < 32; r++)
		if (r != 1)
			reg(r, 0x40 | r);
	for (unsigned r = 0; r < 24; r++)
		check("register", md.vdp.reg[r], r == 1 ? 4 : 0x40 | r);
	check("behind the registers", md.vdp.addr, 0x1f5f);			/* 2.9 */

	/* 2.2, 2.13 */
	for (unsigned i = 0; i < 6; i++)
		for (unsigned a = 0; a < 0x10000; a += 0x1357) {
			begin(NTSC, H40, OFF);
			reg(15, 0);
			command(codes[i], a);
			check("address", md.vdp.addr, a);
			check("code", md.vdp.code, codes[i]);
		}
	begin(NTSC, H40, OFF);
	reg(15, 0x81);
	command(VRAM, 0xfff0);
	for (unsigned i = 0, a = 0xfff0; i < 5; i++, a = (a + 0x81) & 0xffff) {
		check("address goes on", md.vdp.addr, a);
		data(0);
	}
	/* 2.9: the first half counts at once; the second changes only the upper half */
	begin(NTSC, H40, OFF);
	command(VRAM, 0xc123);
	vdp_write(CONTROL, 0xc456);
	check("lower half", md.vdp.addr, 0xc456);
	check("lower code", md.vdp.code & 3, 3);
	/* 2.11: the next word is the second half, also if it looks like a register */
	vdp_write(CONTROL, 0x8f13);
	check("upper half", md.vdp.addr, 0xc456);
	check("register 15 stays", md.vdp.reg[15], 2);
	check("upper code", md.vdp.code, 0x07);
	/* and then it is a first one again */
	reg(15, 4);
	check("register", md.vdp.reg[15], 4);
	/* reading the status or the data, or writing data, ends the waiting; the counter does not */
	for (unsigned how = 0; how < 4; how++) {
		begin(NTSC, H40, OFF);
		vdp_write(CONTROL, 0x4010);
		if (how == 0) status_word();
		if (how == 1) data(1);
		if (how == 2) vdp_read(DATA);
		if (how == 3) vdp_read(COUNTER);
		vdp_write(CONTROL, 0x8f44);
		check("first or second", md.vdp.reg[15], how == 3 ? 2 : 0x44);
	}
	/* 2.9, 2.10: a register takes the address along: a word after it goes nowhere */
	begin(NTSC, H40, OFF);
	command(VRAM, 0x8100);
	reg(7, 0x21);
	check("address after a register", md.vdp.addr, 0x8721);
	data(0xffff);
	for (unsigned i = 0, n = 0; i < 0x8000; i++)
		if (md.vram[i] || ++n == 0x8000)
			check("nothing is written", n, 0x8000);
	check("but the address goes on", md.vdp.addr, 0x8723);
	/* 1.2: the other addresses of both ports */
	command(VRAM, 0x200);
	vdp_write(2, 0xabcd);
	check("data at C00002", md.vram[0x100], 0xabcd);
	vdp_write(6, 0x8f08);
	check("control at C00006", md.vdp.reg[15], 8);
	check("status at C00006", vdp_read(6) & EMPT, status_word() & EMPT);
	group("control port and registers");
}

/* ---------------------------------------------------------------- the memories, section 3 */

static unsigned byte_at(unsigned a) { return a & 1 ? md.vram[a >> 1] & 0xff : md.vram[a >> 1] >> 8; }
static void byte_to(unsigned a, unsigned b)
{
	a &= 0xffff;
	md.vram[a >> 1] = (uint16_t)(a & 1 ? (md.vram[a >> 1] & 0xff00) | b : (md.vram[a >> 1] & 0xff) | b << 8);
}

static void memories(void)
{
	static const struct { unsigned at, step, want[4]; } manual[4] = {	/* 3.3: W1 = 1112, W2 = 2122, ... */
		{ 0, 2, { 0x11, 0x12, 0x21, 0x22 } }, { 0, 1, { 0x22, 0x21, 0x42, 0x41 } },
		{ 1, 2, { 0x12, 0x11, 0x22, 0x21 } }, { 1, 1, { 0x12, 0x11, 0x32, 0x31 } },
	};

	for (unsigned i = 0; i < 4; i++) {
		begin(NTSC, H40, OFF);
		reg(15, manual[i].step);
		command(VRAM, manual[i].at);
		for (unsigned w = 0x1112; w < 0x5000; w += 0x1010)
			data(w);
		for (unsigned a = 0; a < 4; a++)
			check("words in VRAM", byte_at(a), manual[i].want[a]);
	}
	begin(NTSC, H40, OFF);
	command(VRAM, 0xfffe);
	data(0x1234);
	data(0x5678);
	check("last word of VRAM", md.vram[0x7fff], 0x1234);
	check("goes round", md.vram[0], 0x5678);
	/* 3.4: reading */
	for (unsigned odd = 0; odd < 2; odd++) {
		command(FROM_VRAM, 0xfffe + odd);
		check("read", vdp_read(DATA), 0x1234);
		check("read on", vdp_read(DATA), 0x5678);
	}
	/* 3.5, 3.7, 3.13: the bits that are there, and no swap */
	for (unsigned i = 0; i < 64; i++) {
		begin(NTSC, H40, OFF);
		command(CRAM, 2 * i + (i & 1));
		data(0xffff);
		command(VSRAM, 2 * i + (i & 1));
		data(0xffff);
		for (unsigned k = 0; k < 64; k++) {
			check("CRAM", md.vdp.cram[k], k == i ? 0x0eee : 0);
			check("VSRAM", md.vdp.vsram[k], k == i ? 0x07ff : 0);
		}
		command(CRAM, 2 * i + 1);
		data(0x1248);
		check("CRAM is not swapped", md.vdp.cram[i], 0x0248);
	}
	/* 3.14: the bits that are not there come from the word four words back */
	begin(NTSC, H40, OFF);
	command(CRAM, 0);
	data(0);
	data(0);
	command(VRAM, 0x100);
	data(0xffff);
	data(0x1111);
	data(0x2222);
	data(0x3333);
	command(FROM_CRAM, 0);
	check("CRAM, four words back", vdp_read(DATA), 0xf111);
	command(VRAM, 0x100);
	data(0x4444);
	command(FROM_VSRAM, 0);
	check("VSRAM, four words back", vdp_read(DATA), 0x1000);
	/* 13.9: the word is fetched when the command comes */
	begin(NTSC, H40, OFF);
	md.vram[0x100] = 0x1111;
	md.vram[0x101] = 0x2222;
	command(FROM_VRAM, 0x200);
	check("one is fetched", md.vdp.addr, 0x202);
	md.vram[0x100] = 0x7777;
	check("the old one", vdp_read(DATA), 0x1111);
	check("the next", vdp_read(DATA), 0x2222);
	/* 13.10, open: a read after a write command changes nothing */
	command(VRAM, 0x300);
	vdp_read(DATA);
	data(0x4321);
	check("read after a write command", md.vram[0x180], 0x4321);
	/* open: a write after a read command goes nowhere, but the address goes on */
	command(FROM_VRAM, 0x300);
	data(0x9999);
	check("write after a read command", md.vram[0x181], 0);
	check("its address", md.vdp.addr, 0x304);
	group("memories");
}

/* 10.14: the chip's own copy of Y, size and link */
static void sprite_copy(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned count = w ? 80 : 64, table = 0xbe00;	/* H40: A9 does not count */

		begin(NTSC, w, OFF);
		reg(5, table >> 9);
		if (w)
			table = 0xbc00;
		command(VRAM, 0xb800);
		for (unsigned i = 0; i < 0x600; i++)
			data(0x1000 + i);
		for (unsigned i = 0; i < 80; i++) {
			unsigned at = (table - 0xb800) / 2 + 4 * i;

			check("Y", md.vdp.sat[i][0], i < count ? 0x1000 + at : 0);
			check("size, link", md.vdp.sat[i][1], i < count ? 0x1001 + at : 0);
		}
		reg(5, 0x10);
		check("a new place of the table changes nothing", md.vdp.sat[3][0], 0x1000 + (table - 0xb800) / 2 + 12);
		command(VRAM, table + 24);
		data(0x5555);
		check("the old place does not count", md.vdp.sat[3][0], 0x1000 + (table - 0xb800) / 2 + 12);
		command(VRAM, 0x2000 + 24 + 1);
		data(0x5556);
		check("the new one does", md.vdp.sat[3][0], 0x5655);
		/* bytes of a fill only change their half */
		md.vdp.sat[4][1] = 0xabcd;
		md.vram[0x2022 / 2] = 0x1234;
		reg(15, 1);
		reg(19, 1);
		reg(20, 0);
		reg(23, 0x80);
		command(VRAM | START, 0x2021);
		data(0xee99);
		check("the word", md.vram[0x2020 / 2], 0x99ee);
		check("a byte of the copy", md.vdp.sat[4][1], 0xabee);
		check("the same in VRAM", md.vram[0x2022 / 2], 0x12ee);
	}
	group("the chip's copy of the sprites");
}

/* ---------------------------------------------------------------- places, 13.6, 13.7 */

/* when the 68000 gets a place, as dots of the picture: written down from the row of 13.6 */
static unsigned expected_places(unsigned w, unsigned *to)
{
	unsigned n = 0;
	int dot[20];

	for (int group = 0; group < (w ? 5 : 4); group++)
		for (int i = 0; i < 3; i++)
			dot[n++] = -19 + 64 * group + 16 * i;
	dot[n++] = w ? 299 : 235;
	dot[n++] = w ? 301 : 237;
	dot[n++] = w ? 349 : 265;
	if (!w)
		dot[n++] = 293;
	for (unsigned i = 0; i < n; i++) {	/* as counts, 6.12: the left edge is 01A or 018.  Then as clocks */
		int h = dot[i] + (w ? 0x1a : 0x18);

		if (h >= (w ? 0x16d : 0x128))
			h += w ? 0x1c9 - 0x16d : 0x1d2 - 0x128;
		to[i] = clock_at[w][h & 0x1ff];
	}
	for (unsigned i = 0; i < n; i++)
		for (unsigned k = i + 1; k < n; k++)
			if (to[k] < to[i]) {
				unsigned t = to[i];

				to[i] = to[k];
				to[k] = t;
			}
	return n;
}

static void queue(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned at[20], n = expected_places(w, at), seen = 0;

		check("places in a line of the picture", n, w ? 18 : 16);	/* 13.1 */
		/* words for CRAM: each leaves at the next place.  When, is seen by the bits EMPT and FULL */
		begin(NTSC, w, ON);
		go(100, 0);
		command(CRAM, 0);
		for (unsigned i = 0, clock = 0; i < n; i++) {
			unsigned from = clock;

			data(0xeee);
			while (!(status_word() & EMPT) && clock < 4000) {
				clock++;
				pass(1);
			}
			/* it needs 4 dots until it can be written: 13.8 */
			while (seen < n && at[seen] <= from + (w ? 32 : 40))
				seen++;
			if (seen == n)
				break;
			check("a word leaves", clock, at[seen]);
			seen++;
		}
		check("all places were looked at", seen, n);
		/* a word for VRAM takes two; behind each other they take each place */
		begin(NTSC, w, ON);
		go(100, 0);
		command(VRAM, 0);
		check("EMPT", status_word() & (EMPT | FULL), EMPT);
		for (unsigned i = 0; i < 4; i++) {
			data(i);
			check("EMPT, FULL", status_word() & (EMPT | FULL), i == 3 ? FULL : 0);
			pass(1);
		}
		pass(at[1] - 5);
		check("still full", status_word() & FULL, FULL);
		pass(1);
		check("the first is gone", status_word() & (EMPT | FULL), 0);
		pass(at[7] - at[1] - 1);
		check("the last still waits", status_word() & EMPT, 0);
		pass(1);
		check("8 places for 4 words", status_word() & EMPT, EMPT);
		/* the 68000 waits only with a full queue, and goes on with one of its clocks */
		begin(NTSC, w, ON);
		go(100, 3);
		command(VRAM, 0);
		for (unsigned i = 0; i < 4; i++) {
			data(i);
			check("no wait", md.clock - md.vdp.line_at, 3);
		}
		data(5);
		check("waits for the first", md.clock - md.vdp.line_at, 3 + (at[1] - 3 + 6) / 7 * 7);
		data(6);
		check("then for the second", md.clock - md.vdp.line_at, 3 + (at[3] - 3 + 6) / 7 * 7);
		command(VRAM, 0x100);					/* 13.8: the control port never waits */
		check("not at the control port", md.clock - md.vdp.line_at, 3 + (at[3] - 3 + 6) / 7 * 7);
		/* the next lines: 13.2, 8 or 9 words in each */
		for (unsigned i = 0; i < 9 * 20; i++)
			data(i);
		check("words in a line", md.vdp.line, 100 + (6 + 9 * 20 - 4) * 2 / n);
		/* 13.1: a line without a picture */
		for (unsigned how = 0; how < 2; how++) {
			uint32_t t;

			begin(NTSC, w, how ? OFF : ON);
			go(how ? 100 : 230, 0);
			t = md.vdp.line_at;
			for (unsigned i = 1; i <= 500; i++) {
				t = place(t, 1, 0);
				check("place in blanking", (t - md.vdp.line_at) / 3420, (i - 1) / (w ? 205 : 167));
				check("one and many", place(md.vdp.line_at, i, 0), t);
			}
		}
		/* from blanking into the picture: the last line has no picture, but the places of one (13.7, 6.14) */
		begin(NTSC, w, ON);
		go(260, 0);
		check("the last places of line 1FE", (place(md.clock, w ? 205 : 167, 0) - md.vdp.line_at) / 3420, 0);
		for (unsigned i = 0; i < 2 * n; i++)
			check("the first ones of 1FF and 0", place(md.clock, (w ? 206 : 168) + i, 0) - md.clock,
			      3420 * (1 + i / n) + at[i % n]);
		go(223, 0);
		check("and out of it", place(md.clock, n + 1, 0) - md.clock, 3420 + (w ? 8 : 10));
	}
	/* 13.8: 2 to 3 accesses on the way, also in blanking, then two for the word: 4 accesses, or 8 dots of H40 */
	begin(NTSC, H40, OFF);
	go(100, 1500);
	command(VRAM, 0);
	data(1);
	pass(3 * 16 - 1);
	check("on its way", status_word() & EMPT, 0);
	pass(1 * 16 + 1);
	check("written", status_word() & EMPT, EMPT);
	/* 13.3: in blanking the 68000 never waits: move.w (a0)+,(a1) takes 12 clocks, move.l 10 for a word */
	go(100, 0);
	for (unsigned i = 0; i < 400; i++) {
		uint32_t t = md.clock;

		data(i);
		check("no wait in blanking", md.clock - t, 0);
		pass(10 * 7);
	}
	/* the 68000 waits for room, and the Z80 fills the queue again meanwhile, as it has just seen its interrupt: the
	 * 68000 waits as long as if all the words were its own.  From 760 on places are 16 clocks away from each
	 * other */
	for (unsigned more = 1; more < 6; more++) {
		uint32_t t[2], next[2];

		for (unsigned z80 = 0; z80 < 2; z80++) {
			begin(NTSC, H40, ON);
			go(224, 760);
			command(VRAM, 0);
			z80_words = z80 ? more : 0;
			for (unsigned i = 0; i < (z80 ? 5 : 5 + more); i++)
				data(i);
			check("the Z80 wrote", z80_n, 1);
			t[z80] = md.clock;
			next[z80] = md.vdp.fifo_next;
			check("the queue is full", md.vdp.fifo_n, 4);
			check("each word is there", md.vram[4 + more], z80 ? 4 : 4 + more);
		}
		check("the 68000 waits for the words of the Z80", t[1] - t[0], 0);
		check("the next word of them", next[1] - next[0], 0);
	}
	/* in a line without a picture there is a shorter way than place(): it comes to the same.  Behind line 260 comes
	 * one with the places of the picture */
	for (unsigned way = 0; way < 8; way++) {
		begin(NTSC, way & 1, ON);
		go(way & 2 ? 260 : 240, 0);
		command(way & 4 ? CRAM : VRAM, 0);
		for (unsigned at = 0; at < 3420; at++) {
			md.clock = md.vdp.line_at + at;
			md.vdp.fifo_n = 0;
			data(at);
			check("the short way to its place", md.vdp.fifo_next - md.vdp.line_at,
			      place(way_in(md.clock), way & 4 ? 1 : 2, 0) - md.vdp.line_at);
		}
	}
	/* a clock before the last word is written it still waits, wherever in a line the first one came */
	for (unsigned w = 0; w < 2; w++)
		for (unsigned at = 0; at < 3420 - 200; at += 7) {
			begin(NTSC, w, ON);
			go(240, at);
			command(VRAM, 0);
			for (unsigned i = 0; i < 2 + at % 3; i++)
				data(i);
			md.clock = queue_end() - 1;
			reg(15, 2);
			check("the last word waits", md.vdp.fifo_n, 1);
			md.clock++;
			reg(15, 2);
			check("and is written", md.vdp.fifo_n, 0);
		}
	/* DISP switched off: the places are there at once */
	begin(NTSC, H40, ON);
	go(100, 0);
	reg(1, 0x14);
	command(CRAM, 0);
	data(0);
	pass(6 * 8 + 1);
	check("places when DISP goes off", status_word() & EMPT, EMPT);
	group("the queue and its places");
}

/* 13.9: the 68000 waits for what it reads */
static void waiting_reads(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned at[20];

		expected_places(w, at);
		begin(NTSC, w, ON);
		go(100, 0);
		command(FROM_VRAM, 0);
		vdp_read(DATA);
		check("VRAM: two places", md.clock - md.vdp.line_at, (at[1] + 6) / 7 * 7);
		vdp_read(DATA);
		check("and two more", md.clock - md.vdp.line_at, (at[3] + 6) / 7 * 7);
		pass(3000);
		{
			uint32_t t = md.clock;

			vdp_read(DATA);
			check("no wait if it is there", md.clock - t, 0);
		}
		begin(NTSC, w, ON);
		go(100, 0);
		command(FROM_CRAM, 0);
		vdp_read(DATA);
		check("CRAM: one place", md.clock - md.vdp.line_at, (at[0] + 6) / 7 * 7);
		begin(NTSC, w, ON);
		go(100, 0);
		command(VRAM, 0x400);
		data(1);
		data(2);
		command(FROM_VRAM, 0x400);
		check("what was written", vdp_read(DATA), 1);
		check("behind what waits", md.clock - md.vdp.line_at, (at[5] + 6) / 7 * 7);
	}
	group("reads that wait");
}

/* ---------------------------------------------------------------- DMA from the memory of the 68000 */

/* word after word, from 13.8 and 14.16: fetched as fast as it goes, waits for room, leaves when its places have come */
static uint32_t end_word_by_word(uint32_t start, unsigned n, unsigned each)
{
	uint32_t left[4] = { 0 }, in = 0, out = 0, t = start + 6 * 7;

	for (unsigned i = 0; i < n; i++) {
		t = place(t, 1, 1);
		in = t;
		if (i >= 4 && !md_past(in, left[i & 3]))
			in = left[i & 3];
		if (md_past(in, t))
			t = in;
		out = i && md_past(out, in + (wide() ? 32 : 40)) ? out : in + (wide() ? 32 : 40);
		out = left[i & 3] = place(out, each, 0);
	}
	return in;
}

static void dma_memory(void)
{
	static const uint8_t code[3] = { VRAM, CRAM, VSRAM };
	unsigned same = 0;

	/* what arrives where, 14.3, 14.6, 14.15 */
	for (unsigned i = 0; i < 40; i++) {
		uint32_t from = (rnd() & 0xffffff & ~1u), n = 1 + rnd() % 60;
		unsigned to = rnd() & 0xffff, step = i & 1 ? 2 : rnd() & 0xff, kind = rnd() % 3;
		uint16_t vram[0x8000] = { 0 }, cram[64] = { 0 }, vsram[64] = { 0 };

		if (i < 4)
			from = 0x20000 * i + 0x1fff0;			/* over the end of 128 KB */
		begin(NTSC, i & 2 ? H40 : H32, OFF);
		reg(15, step);
		dma_registers(from, n);
		command(code[kind] | START, to);
		check("words fetched", asks, from >= 0xe00000 ? 0 : n);	/* the work memory is copied */
		for (unsigned k = 0; k < n; k++) {
			uint32_t a = (from & 0xfe0000) | ((from + 2 * k) & 0x1ffff);
			unsigned at = (to + k * step) & 0xffff, w = word_at(a);

			if (from < 0xe00000)
				check("fetched from", asked[k], a);
			if (kind == 0)
				vram[at >> 1] = (uint16_t)(at & 1 ? (w & 0xff) << 8 | w >> 8 : w);
			if (kind == 1)
				cram[at >> 1 & 63] = w & 0xeee;
			if (kind == 2)
				vsram[at >> 1 & 63] = w & 0x7ff;
		}
		check("VRAM", memcmp(vram, md.vram, sizeof(vram)), 0);
		check("CRAM", memcmp(cram, md.vdp.cram, sizeof(cram)), 0);
		check("VSRAM", memcmp(vsram, md.vdp.vsram, sizeof(vsram)), 0);
		check("address afterwards", md.vdp.addr, (to + n * step) & 0xffff);
		check("length afterwards", md.vdp.reg[19] | md.vdp.reg[20] << 8, 0);
		check("source afterwards", md.vdp.reg[21] | md.vdp.reg[22] << 8, ((from >> 1) + n) & 0xffff);
		check("its upper bits", md.vdp.reg[23], from >> 17);
		check("does not run on", status_word() & DMA, 0);
	}
	/* length 0 */
	begin(NTSC, H40, OFF);
	dma_registers(0x40000, 0);
	command(VRAM | START, 0);
	check("length 0", asks, 0x10000);
	/* M1 = 0: only the address, 14.15 */
	begin(NTSC, H40, OFF);
	reg(1, 0x04);
	dma_registers(0x1000, 5);
	command(VRAM | START, 0x4444);
	check("not allowed", asks, 0);
	data(0x1357);
	check("but the address is set", md.vram[0x2222], 0x1357);

	/* how long, 14.16.  First the measurement: mean over all positions, H40, in blanking, clocks of the 68000 */
	for (unsigned kind = 0; kind < 2; kind++)
		for (unsigned n = 1; n <= 40; n++) {
			double sum = 0, fast = 2.443 * n + 5.6, slow = 4.766 * n - 6;

			for (unsigned i = 0; i < 68; i++) {
				uint32_t t;

				begin(NTSC, H40, OFF);
				go(100, i * 50 + 1);
				dma_registers(0, n);
				t = md.clock;
				command(code[kind] | START, 0);
				check("whole clocks", (md.clock - t) % 7, 0);
				check("the bus until then", md.clock - md.bus_end < 7, 1);
				check("from the command on", taken_from - t, 0);
				sum += (md.clock - t) / 7.0;
			}
			if (!kind && slow > fast)
				fast = slow;
			check("Kabuto's clocks, within 1.2", sum / 68 > fast - 1.2 && sum / 68 < fast + 1.2, 1);
		}
	/* then word after word, everywhere */
	for (unsigned i = 0; i < 300; i++) {
		unsigned w = rnd() & 1, shown = rnd() & 1 ? ON : OFF, kind = rnd() & 1, line = rnd() % 262;
		unsigned n = 1 + rnd() % (i & 1 ? 12 : 1500);
		uint32_t t, end;

		if (kind && shown)		/* only VRAM keeps the queue full where the kind of line changes */
			n = 1 + rnd() % 200, line = 20 + rnd() % 180;
		begin(NTSC, w, shown);
		go(line, rnd() % 3420);
		dma_registers(0, n);
		t = md.clock;
		end = end_word_by_word(t, n, kind ? 1 : 2);
		command(code[kind] | START, 0);
		/* a refresh between the first words can make a gap of one place, which ../vdp.c leaves out.  In a line
		 * of the picture the next place is some 200 clocks away */
		check("as word after word", md.clock - end < 7 || (md_past(end, md.clock) && md_past(place(md.clock, 1, 0), end)), 1);
		same += md.clock - t == (end - t + 6) / 7 * 7;
	}
	check("mostly without that gap", same > 290, 1);
	/* 14.8: bytes in a line */
	for (unsigned w = 0; w < 2; w++)
		for (unsigned shown = 0; shown < 2; shown++) {
			unsigned line = shown ? (w ? 18 : 16) : (w ? 205 : 167), bytes;
			uint32_t t;

			begin(NTSC, w, shown ? ON : OFF);
			go(2, 0);
			dma_registers(0, line * 50);			/* 100 lines */
			t = md.clock;
			command(VRAM | START, 0);
			bytes = (unsigned)((md.clock - t + 1710) / 3420);
			check("lines for 100 lines of bytes", bytes, 100);
		}
	/* words that wait go first */
	begin(NTSC, H40, ON);
	go(100, 0);
	command(VRAM, 0x1000);
	data(0x1111);
	data(0x2222);
	dma_registers(0, 2);
	command(VRAM | START, 0x2000);
	{		/* the fourth place is at 1092; then 6 clocks of the 68000 and two words */
		int more = (int)(md.clock - md.vdp.line_at) - (1092 + 42);

		check("behind the queue", more >= 16 && more < 3 * 16, 1);
	}
	/* what is left in the queue: the last 4 words */
	begin(NTSC, H40, ON);
	go(100, 0);
	dma_registers(0, 9);
	command(VRAM | START, 0);
	check("full at the end", status_word() & (FULL | EMPT), FULL);
	for (unsigned i = 0; i < 9; i++)
		pass(8);
	check("and slowly empty", status_word() & (FULL | EMPT), FULL);
	pass(3420);
	check("empty", status_word() & (FULL | EMPT), EMPT);
	begin(NTSC, H40, ON);
	go(100, 0);
	dma_registers(0, 2);
	command(VRAM | START, 0);
	check("two words wait", md.vdp.fifo_n, 2);
	check("until", md.vdp.fifo_next - md.vdp.line_at, 372 > md.clock - md.vdp.line_at ? clock_at[1][7] : 0);
	group("DMA from the memory of the 68000");
}

/* the lines and interrupts on the way of a long DMA */
static void dma_on_the_way(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned at[20], n = expected_places(w, at), each = n / 2;
		uint32_t f_at;

		begin(NTSC, w, ON);
		go(20, 1200);
		draws = 0;
		dma_registers(0, 60);
		command(VRAM | START, 0);
		check("lines on the way", draws >= 5, 1);
		for (unsigned i = 0; i + 1 < draws; i++) {
			check("which", drawn[i].line, 21 + i);
			if (i)
				check("a line of words more", drawn[i].done - drawn[i - 1].done, each);
		}
		{		/* by hand: the places from there to the left edge of line 21 */
			unsigned from = 1200 + 42 + 16 + (w ? 32 : 40), to = 3420 + (w ? 988 : 1000), count = 0;

			for (unsigned i = 0; i < 2 * n; i++) {
				unsigned t = i / n * 3420 + at[i % n];

				count += t > from && t <= to;
			}
			check("words in the first one", drawn[0].done, count / 2);
		}
		/* the frame interrupt */
		begin(NTSC, w, ON);
		go(222, 0);
		f_at = md.clock + 2 * 3420 + (w ? 788 : 770);
		draws = 0;
		md.vdp.frame_done = 0;
		dma_registers(0, 1000);
		command(VRAM | START, 0);
		check("the last two lines", draws, 2);
		check("the picture is done", md.vdp.frame_done, 1);
		check("F", !!(status_word() & F), 1);
		check("Z80: only the interrupt", z80_n, 1);
		check("its clock", z80_calls[0] - f_at, 0);
		check("its end", md.z80_int_end - f_at, 3420);
		check("all words", md.vram[999], word_at(1998));
	}
	/* words of CRAM, one a place */
	begin(NTSC, H40, ON);
	go(20, 1200);
	draws = 0;
	probe = &md.vdp.cram[40];
	dma_registers(0, 60);
	command(CRAM | START, 0);
	check("CRAM not yet", drawn[1].probe, 0);
	check("CRAM then", drawn[2].probe, word_at(80) & 0xeee);
	group("what happens during a DMA");
}

/* ---------------------------------------------------------------- fill, 14.18, 14.19, and copy, 14.20 */

static void fill_registers(unsigned n)
{
	reg(19, n & 0xff);
	reg(20, n >> 8 & 0xff);
	reg(23, 0x80);
}
static void fill_and_copy(void)
{
	static const uint8_t grum[8] = { 0xff, 0xff, 0, 0xff, 0, 0xff, 0, 0xff };

	/* Miquel: E800, length 800, step 1 */
	begin(NTSC, H40, OFF);
	reg(15, 1);
	fill_registers(0x800);
	command(VRAM | START, 0xe800);
	check("nothing yet", md.vram[0x7400], 0);
	check("but the bit DMA", status_word() & DMA, DMA);		/* 14.17 */
	data(0x5566);
	check("the word", byte_at(0xe800), 0x55);
	check("its lower half stays", byte_at(0xe801), 0x66);		/* E801 turned over is E800 */
	for (unsigned a = 0xe802; a < 0xf000; a++)
		check("filled", byte_at(a), 0x55);
	check("before", md.vram[0x73ff], 0);
	check("F000 stays", byte_at(0xf000), 0);
	check("F001 does not", byte_at(0xf001), 0x55);
	check("F002 stays", byte_at(0xf002), 0);
	/* Matt Grum: step 2 */
	begin(NTSC, H40, OFF);
	fill_registers(3);
	command(VRAM | START, 0);
	data(0xffff);
	for (unsigned a = 0; a < 8; a++)
		check("step 2", byte_at(a), grum[a]);
	check("no more", md.vram[4], 0);
	/* the halves of the word: the lower one is only in the first word */
	begin(NTSC, H40, OFF);
	fill_registers(2);
	command(VRAM | START, 0x100);
	data(0xab12);
	check("the word as always", md.vram[0x80], 0xab12);
	check("then the upper half", md.vram[0x81], 0x00ab);
	check("address", md.vdp.addr, 0x106);
	check("length", md.vdp.reg[19] | md.vdp.reg[20], 0);
	check("over", (pass(3420), status_word() & DMA), 0);
	data(0x7777);
	check("the next word is one word", md.vram[0x83], 0x7777);
	check("not a fill", md.vram[0x84], 0);
	/* Mask of Destiny: from address 1 the word goes to 1 and 0, the fill goes on at 2 */
	begin(NTSC, H40, OFF);
	reg(15, 1);
	fill_registers(2);
	command(VRAM | START, 1);
	data(0xab12);
	check("odd: the word", md.vram[0], 0x12ab);
	check("odd: then 3 and 2", md.vram[1], 0xabab);
	/* Graz: step 8 gives two bytes and then one in eight */
	begin(NTSC, H40, OFF);
	reg(15, 8);
	fill_registers(3);
	command(VRAM | START, 0x40);
	data(0xcccc);
	for (unsigned a = 0x40; a < 0x68; a++)
		check("step 8", byte_at(a), a < 0x42 || a == 0x49 || a == 0x51 || a == 0x59 ? 0xcc : 0);
	/* length 0 */
	begin(NTSC, H40, OFF);
	reg(15, 1);
	fill_registers(0);
	command(VRAM | START, 0);
	data(0x9900);
	check("all of it", md.vram[0x5000], 0x9999);
	/* 14.19: CRAM and VSRAM get the word four words back in the queue */
	begin(NTSC, H40, OFF);
	command(VRAM, 0x800);
	data(0x1111);
	data(0x0246);
	data(0x3333);
	data(0x4444);
	fill_registers(3);
	command(CRAM | START, 4);
	data(0x0888);
	check("CRAM: the word", md.vdp.cram[2], 0x888);
	for (unsigned i = 3; i < 6; i++)
		check("CRAM: then the old one", md.vdp.cram[i], 0x246);
	check("CRAM: no more", md.vdp.cram[6], 0);
	fill_registers(2);
	command(VSRAM | START, 0);
	data(0x0123);
	check("VSRAM: the word", md.vdp.vsram[0], 0x123);
	check("VSRAM: then the old one", md.vdp.vsram[1], 0x333);
	/* 14.15: a new command ends the waiting, if M1 is 1 */
	for (unsigned m1 = 0; m1 < 2; m1++) {
		begin(NTSC, H40, OFF);
		fill_registers(4);
		command(VRAM | START, 0);
		reg(1, m1 ? 0x14 : 0x04);
		command(VRAM, 0x100);
		data(0x1212);
		check("waits still", md.vram[0x82], m1 ? 0 : 0x12);
	}
	/* 14.8, 14.17: how long the bit DMA stays.  One place for each byte */
	for (unsigned w = 0; w < 2; w++)
		for (unsigned copy = 0; copy < 2; copy++) {
			unsigned places = w ? 205 : 167, n = 10 * places / (copy ? 2 : 1);

			begin(NTSC, w, OFF);
			go(100, 0);
			fill_registers(n);
			if (copy) {
				reg(23, 0xc0);
				command(0x30, 0x1000);
			} else {
				command(VRAM | START, 0);
				data(0);
			}
			{		/* ten lines; a fill waits for its word first */
				int more = (int)(md.vdp.busy - md.vdp.line_at) - 34200;

				check("whole time", copy ? more <= 0 && more > -60 : more > 48 && more < 120, 1);
			}
			md.clock = md.vdp.busy - 1;
			check("runs", status_word() & DMA, DMA);
			pass(1);
			check("done", status_word() & DMA, 0);
		}
	/* copy: 14.13, 14.20 */
	for (unsigned i = 0; i < 40; i++) {
		static uint16_t want[0x8000];
		unsigned from = rnd() & 0xffff, to = rnd() & 0xffff, n = 1 + rnd() % 300;
		unsigned step = i & 1 ? 1 : rnd() & 0xff;

		begin(NTSC, H40, OFF);
		if (i < 8)
			to = from + 5;					/* they overlap */
		for (unsigned a = 0; a < 0x8000; a++)
			md.vram[a] = (uint16_t)rnd();
		memcpy(want, md.vram, sizeof(want));
		reg(15, step);
		fill_registers(n);
		reg(21, from & 0xff);
		reg(22, from >> 8);
		reg(23, 0xc0);
		command(0x30, to & 0xffff);
		{
			static uint16_t have[0x8000];

			memcpy(have, md.vram, sizeof(have));
			memcpy(md.vram, want, sizeof(want));
			for (unsigned k = 0; k < n; k++)
				byte_to((to + k * step) ^ 1, byte_at(((from + k) & 0xffff) ^ 1));
			check("copy", memcmp(md.vram, have, sizeof(have)), 0);
		}
		check("source afterwards", md.vdp.reg[21] | md.vdp.reg[22] << 8, (from + n) & 0xffff);
		check("address afterwards", md.vdp.addr, (to + n * step) & 0xffff);
		check("runs", status_word() & DMA, DMA);
	}
	group("fill and copy");
}

/* ---------------------------------------------------------------- the rest of the status, addresses */

static void small_things(void)
{
	begin(NTSC, H40, ON);
	go(50, 1500);
	md.vdp.over = 1;
	check("SOVR", status_word() & (SOVR | C), SOVR);
	check("is gone", status_word() & (SOVR | C), 0);		/* 10.23 */
	md.vdp.hit = 1;
	check("C", status_word() & (SOVR | C), C);
	check("is gone", status_word() & (SOVR | C), 0);
	md.open_bus = 0xffff;
	check("bits 15-10 are those of the bus", status_word(), 0xfe00);	/* 5.7 */
	md.open_bus = 0x4e71;
	check("bits 15-10 are those of the bus", status_word(), 0x4e00);
	check("test registers", vdp_read(0x1c), 0x4e71);		/* 1.7 */
	for (unsigned port = 4; port <= 8; port += 4) {
		unsigned answer;

		begin(NTSC, H40, ON);
		go(224, 700);
		md.clock += 200;		/* behind the interrupt of the picture (788), which wakes the Z80 */
		z80_waits = 210 * 7;
		answer = vdp_read(port);
		z80_waits = 0;
		check("the Z80 took time: it was asked", z80_n, 1);
		check("the Z80 took time: what is read is that of now", answer, vdp_read(port));
	}
	for (unsigned port = 8; port < 0x20; port += 2) {
		md_t before;

		memcpy(&before, &md, sizeof(md));
		vdp_write(port, (uint16_t)(0x1200 | port));
		check("counters, test registers: nothing changes", memcmp(&before, &md, sizeof(md)), 0);
	}
	/* a line that has to be drawn first can set SOVR and C */
	begin(NTSC, H40, ON);
	for (unsigned at = 0; at < 3420; at += 100) {
		go(50, 1500);
		go(51, at);
		status_word();
		draws = 0;
		md.clock += 3420;
		status_word();
		check("the line before is drawn", draws, 1);
	}
	group("status, other addresses");
}

/* ---------------------------------------------------------------- the same result whatever the steps of time */

static void one_access(uint32_t a, uint32_t b)
{
	static const uint8_t code[8] = { VRAM, CRAM, VSRAM, FROM_VRAM, FROM_CRAM, FROM_VSRAM, VRAM, 0x1e };
	static const uint8_t length[8] = { 1, 2, 3, 5, 8, 40, 100, 200 };

	switch (a & 15) {
	case 0: case 1: command(code[b & 7], b >> 8 & 0xffff); break;
	case 2: vdp_write(CONTROL, (uint16_t)b); break;
	case 3: reg(b % 19, b >> 8 & (b % 19 == 1 ? 0x7f : 0xff)); break;
	case 4: reg(1, 0x14 | (b & 0x68)); break;
	case 5: reg(12, (b & 1 ? 0x81 : 0) | (b >> 4 & 6)); break;
	case 6: vdp_read(DATA); break;
	case 7: status_word(); break;
	case 8:
		vdp_to(md.clock);			/* as the machine does before it asks */
		if (vdp_level())
			vdp_taken(vdp_level());
		break;
	case 9: vdp_read(COUNTER); break;
	case 10:
		dma_registers(b & 0xfffffe, length[b >> 24 & 7]);
		if (b >> 27 & 3)
			reg(23, 0x80 | (b >> 27 & 1) << 6);
		command(code[b & 3] | START, b >> 8 & 0xffff);
		break;
	default:
		for (unsigned i = 0; i <= (b & 7); i++)
			data(b >> (8 + i));
	}
}
static uint32_t sum_of(const void *p, size_t n, uint32_t h)
{
	for (const uint8_t *b = p; n--; b++)
		h = (h ^ *b) * 16777619u;		/* FNV-1a */
	return h;
}
static void programs(unsigned many)
{
	static md_t first;
	unsigned lines[2];
	uint32_t seen[2];

	for (unsigned i = 0; i < many; i++) {
		uint32_t start = rnd();

		for (unsigned way = 0; way < 2; way++) {
			uint32_t steps = 77 + i, h = 1;

			seed = start | 1;
			begin(rnd() & 1, rnd() & 1, rnd() & 1 ? ON : OFF);
			for (unsigned k = 0; k < 300; k++) {
				uint32_t a = rnd(), b = rnd(), wait = 7 * (rnd() % (a & 0x100 ? 20 : 2000));

				md.clock += wait;
				if (way) {			/* brought up on the way, and saved and loaded */
					uint32_t end = md.clock, t = end - wait;

					while (t != end) {
						uint32_t more = (steps = steps * 69069 + 1) >> 20;

						t = end - t > more ? t + more : end;
						md.clock = t;
						vdp_to(t);
					}
					vdp_loaded();
				}
				one_access(a, b);
				h = sum_of(&md.vdp.addr, 2, sum_of(&md.clock, 4, h));
			}
			vdp_to(md.clock);
			seen[way] = h;
			lines[way] = draws;
			if (!way)
				memcpy(&first, &md, sizeof(md));
		}
		check("the same state", memcmp(&first, &md, sizeof(md)), 0);
		check("the same way", seen[0] == seen[1], 1);
		check("the same lines", lines[1], lines[0]);
	}
	/* a state that is damaged must not lead out of anything */
	for (unsigned i = 0; i < many; i++) {
		uint8_t *p = (uint8_t *)&md.vdp;

		begin(rnd() & 1, 0, ON);
		for (unsigned k = 0; k < sizeof(md.vdp); k++)
			p[k] = (uint8_t)rnd();
		md.vdp.line_at = md.clock - (rnd() & 0x7fff);
		md.vdp.fifo_next = md.vdp.ahead_at = md.clock + (rnd() & 0xffff);
		vdp_loaded();
		vdp_to(md.clock);
		for (unsigned k = 0; k < 20; k++) {
			uint32_t a = rnd(), b = rnd();

			one_access(a, b);
			pass(rnd() & 0xfff);
		}
		check("still in the picture", md.vdp.line < 313 && md.vdp.fifo_n <= 4, 1);
	}
	/* a line that has begun some seconds ago */
	begin(NTSC, H40, ON);
	md.vdp.line_at -= 1 << 26;
	md.vdp.next -= 1 << 26;
	vdp_loaded();
	check("a line of now", md.clock - md.vdp.line_at <= 1 << 24, 1);
	/* in the middle of a picture the last one can have had another width */
	for (unsigned way = 0; way < 2; way++) {
		begin(NTSC, way ? H40 : H32, ON);
		go(100, 0);
		md_width = way ? 256 : 320;
		vdp_loaded();
		check("the width of this picture", md_width, way ? 320 : 256);
	}
	/* clocks for which the 68000 would wait half a minute; a line that is not in the picture */
	for (unsigned way = 0; way < 2; way++) {
		uint32_t t;

		begin(NTSC, H40, ON);
		command(way ? FROM_VRAM : VRAM, 0);
		data(1);
		if (way)
			md.vdp.ahead_at = md.clock + 0x7ffffff0;
		else
			md.vdp.fifo_next = md.clock + 0x7ffffff0, md.vdp.fifo_n = 4;
		vdp_loaded();
		t = md.clock;
		if (way)
			vdp_read(DATA);
		else
			data(2);
		check("no long wait", md.clock - t < 20 * 3420, 1);
		go(230, 0);
		draws = z80_n = 0;
		md.vdp.event = way ? LEFT_EDGE : SCROLL;
		t = md.clock;
		vdp_loaded();
		vdp_to(t + 3420);
		check("the next line below", md.vdp.line, 231);
		check("nothing is drawn below", draws, 0);
		check("no second interrupt of the picture", z80_n, 0);
	}
	for (unsigned i = 0; i < sizeof(md.vdp); i++) {	/* and one byte of a good state */
		begin(i & 1, 0, ON);
		pass(rnd() % 2000000);
		((uint8_t *)&md.vdp)[i] ^= (uint8_t)(1 + rnd() % 255);
		vdp_loaded();
		check("a line of this picture", md.vdp.line < (i & 1 ? 313 : 262), 1);
		check("a time of this line", md.clock - md.vdp.line_at <= 1 << 24 &&
		      md.vdp.next - md.vdp.line_at <= 3420, 1);
		check("a queue of four", md.vdp.fifo_at < 4 && md.vdp.fifo_n <= 4, 1);
		check("an event that there is", md.vdp.event <= FRAME, 1);
		pass(5000);
	}
	group("random programs");
}

/* ---------------------------------------------------------------- beside the slow one */

#include "vdp_slow.h"

/* What the chip tells the others, with a sum of what they can find then.  A line is made of the registers, the colours,
 * the scroll and the chip's copy of the sprites, and of VRAM, which is only looked at now and then: it is long */
enum { TOLD_MOST = 400000 };
static struct { uint32_t what, a, b; uint64_t sum; } told[2][TOLD_MOST];
static unsigned tells[2], z80_writes, whole_picture, drawn_since;
static uint16_t vram_before[0x8000], announced[0x8000];		/* each word of VRAM, as it was when it was announced */
static uint8_t is_announced[0x8000];
static unsigned announced_n;
static const char *wrong_told;

static uint64_t mixed(const void *p, size_t n, uint64_t h)
{
	const uint8_t *b = p;

	for (uint64_t x; n >= sizeof(x); n -= sizeof(x), b += sizeof(x)) {
		memcpy(&x, b, sizeof(x));
		h = (h ^ x) * 0x9e3779b97f4a7c15u;
		h ^= h >> 29;
	}
	return sum_of(b, n, (uint32_t)h) ^ h;
}
static uint64_t sum_beside(const md_t *m, unsigned what, unsigned a)
{
	const vdp_t *p = &m->vdp;
	uint64_t h = what == A_LINE ? a % 16 == 0 : what == THE_Z80 ? a % 3 == 0 : 0;

	if (h)
		h = mixed(m->vram, sizeof(m->vram), h);
	if (what == THE_Z80 || what == THE_BUS)
		return mixed(&m->clock, 4, mixed(p, sizeof(*p), h));
	h = mixed(p->reg, sizeof(p->reg), h);
	h = mixed(p->scroll, sizeof(p->scroll), h);
	h = mixed(p->cram, sizeof(p->cram), h);
	h = mixed(p->vsram, sizeof(p->vsram), h);
	h = mixed(p->sat, sizeof(p->sat), h);
	return h ^ p->over ^ p->hit << 8 ^ p->masked << 16 ^ (uint32_t)p->field << 24;
}
static void say(unsigned slowly, unsigned what, uint32_t a, uint32_t b)
{
	md_t *m = slowly ? &slow : &md;
	unsigned n = tells[slowly];

	if (what == SOME_VRAM && n && told[slowly][n - 1].what == what &&
	    told[slowly][n - 1].a + told[slowly][n - 1].b == a) {
		told[slowly][n - 1].b += b;
		return;
	}
	if (n == TOLD_MOST) {
		wrong_told = "it tells too much";
		return;
	}
	told[slowly][n].what = what;
	told[slowly][n].a = a;
	told[slowly][n].b = b;
	told[slowly][n].sum = sum_beside(m, what, a);
	tells[slowly]++;
	if (what == A_LINE) {			/* flags as if something was drawn, the same for the same picture */
		m->vdp.over |= (a * 7 + m->vdp.scroll[0]) % 11 == 0;
		m->vdp.hit |= (a * 5 + m->vdp.scroll[1]) % 13 == 0;
		m->vdp.masked = a & 3;
	}
}
static void line_beside(unsigned y)
{
	whole_picture |= !y;
	say(0, A_LINE, y, 0);
}
static void bus_beside(uint32_t from, uint32_t to) { say(0, THE_BUS, from, to); }
static uint16_t rom_beside[0x80000];
static uint16_t word_beside(uint32_t a)
{
	return a < cart.plain ? rom_beside[a >> 1] : a >= 0xe00000 ? slow.ram[(a & 0xffff) >> 1] : word_at(a);
}

/* what the Z80 writes and reads through its window follows from the clock alone.  It can also start a DMA, in the
 * middle of another one */
static void z80_beside(unsigned slowly, uint32_t clock)
{
	static unsigned inside[2];
	void (*const to)(uint32_t) = slowly ? slow_to : vdp_to;
	void (*const out)(unsigned, uint16_t) = slowly ? slow_write : vdp_write;
	uint16_t (*const in)(unsigned) = slowly ? slow_read : vdp_read;
	md_t *const m = slowly ? &slow : &md;
	uint32_t r = clock * 0x9e3779b1u;

	r = (r ^ r >> 15) * 0x85ebca77u;
	r ^= r >> 13;
	say(slowly, THE_Z80, clock, 0);
	if (inside[slowly] || !z80_writes || r % 3)
		return;
	inside[slowly] = 1;
	if (z80_writes == 2) {				/* a long one: some lines */
		out(CONTROL, (uint16_t)(0x9300 | (r >> 8 & 0xff)));
		out(CONTROL, (uint16_t)(0x9400 | (r >> 16 & 7)));
		out(CONTROL, (uint16_t)(0x9700 | (r >> 19 & 7)));
		out(CONTROL, 0x4000 | (r >> 4 & 0x3ffe));
		out(CONTROL, 0x80 | (r >> 20 & 3));
		inside[slowly] = 0;
		return;
	}
	for (unsigned i = 0; i <= (r >> 8) % 6; i++) {
		uint32_t x = r * (i * 2 + 3);

		x ^= x >> 11;
		m->open_bus = 0xffff;
		to(m->clock);
		switch (x >> 20 & 7) {
		case 0: say(slowly, THE_Z80, in(CONTROL), 1); break;
		case 1: say(slowly, THE_Z80, in(DATA), 2); break;
		case 2: out(CONTROL, (uint16_t)(0x8000 | (x & 0x1fff))); break;
		case 3: out(CONTROL, 0x4000 | (x & 0x3fff)); out(CONTROL, x >> 5 & 3); break;
		case 4:
			if (x & 0x3000) {
				out(CONTROL, (uint16_t)(0x9300 | (x & 63)));
				break;
			}
			out(CONTROL, 0x4000 | (x & 0x3fff));
			out(CONTROL, 0x80 | (x & 3));
			break;
		case 5: say(slowly, THE_Z80, in(COUNTER), 3); break;
		default: out(DATA, (uint16_t)x);
		}
	}
	inside[slowly] = 0;
}

/* what a fast painter hears: before something changes, and only if it can be seen */
static void painter_register(unsigned r, uint8_t value) { if (beside_now) say(0, A_REGISTER, r, value); }
static void painter_colour(unsigned i, uint16_t value) { if (beside_now) say(0, A_COLOUR, i, value); }
static void painter_vscroll(unsigned i, uint16_t value) { if (beside_now) say(0, A_VSCROLL, i, value); }
static void painter_flags(void) { if (beside_now) say(0, THE_FLAGS, 0, 0); }
static void painter_loaded(void) { if (beside_now) say(0, ALL_NEW, 0, 0); }
static void painter_vram(unsigned at, unsigned n)
{
	if (!beside_now)
		return;
	say(0, SOME_VRAM, at, n);
	if (!n || at + n > 0x8000) {
		wrong_told = "words that are not in VRAM";
		return;
	}
	for (; n; n--, at++)
		if (!is_announced[at]) {
			if (md.vram[at] != vram_before[at])
				wrong_told = "a word of VRAM changed before it was told";
			is_announced[at] = 1;
			announced[announced_n++] = (uint16_t)at;
		}
}
/* between the same two of the other calls the slow one names each word of VRAM that changes; the fast one can name
 * more */
static const char *compare_told(void)
{
	static uint32_t named[2][0x400];
	unsigned i[2] = { 0, 0 }, kept = 0;

	for (; announced_n; is_announced[announced[announced_n]] = 0)
		announced_n--, vram_before[announced[announced_n]] = md.vram[announced[announced_n]];
	if (memcmp(vram_before, md.vram, sizeof(vram_before)))
		return "VRAM changed, and nobody was told";
	for (unsigned k = 0; k < tells[1]; k++) {	/* the flags are only asked for behind a new line */
		if (told[1][k].what == A_LINE)
			drawn_since = 1;
		if (told[1][k].what == THE_FLAGS && !drawn_since)
			continue;
		if (told[1][k].what == THE_FLAGS)
			drawn_since = 0;
		told[1][kept++] = told[1][k];
	}
	tells[1] = kept;
	for (;;) {
		unsigned any = 0;

		for (unsigned k = 0; k < 2; k++)
			for (; i[k] < tells[k] && told[k][i[k]].what == SOME_VRAM; i[k]++)
				for (unsigned at = told[k][i[k]].a, n = told[k][i[k]].b; n; n--, at++, any = 1)
					named[k][at >> 5 & 0x3ff] |= 1u << (at & 31);
		if (any) {
			for (unsigned k = 0; k < 0x400; k++)
				if (named[1][k] & ~named[0][k])
					return "a word of VRAM was not told in time";
			memset(named, 0, sizeof(named));
		}
		if (i[0] == tells[0] || i[1] == tells[1])
			break;
		if (memcmp(&told[0][i[0]], &told[1][i[1]], sizeof(**told)))
			return "another call, or at another moment";
		i[0]++, i[1]++;
	}
	return i[0] < tells[0] || i[1] < tells[1] ? "another number of calls" : wrong_told;
}

/* one access or wait of both.  0 if something is not the same */
enum { TIME, WRITE, READ, TAKE };
static int together(unsigned what, unsigned port, unsigned value)
{
	static unsigned waits, level;
	static uint32_t stop;
	unsigned answer[2] = { 0, 0 };
	const char *wrong = NULL;

	if (!waits)
		tells[0] = tells[1] = 0;
	waits = 0;
	switch (what) {
	case TIME: vdp_to(md.clock); slow_to(slow.clock); break;
	case WRITE: vdp_write(port, (uint16_t)value); slow_write(port, (uint16_t)value); break;
	case READ: answer[0] = vdp_read(port); answer[1] = slow_read(port); break;
	case TAKE: vdp_taken(value); slow_taken(); break;
	}
	if (answer[0] != answer[1])
		wrong = "what is read";
	if (what == READ && !wrong && rnd() & 1) {	/* what nobody has to see can wait until something is done */
		waits = 1;
		return 1;
	}
	vdp_to(md.clock);
	slow_to(slow.clock);
	if (!wrong)
		wrong = compare_told();
	if (!wrong && memcmp(&md, &slow, offsetof(md_t, sram)))
		wrong = "the state";
	if (!wrong && whole_picture &&
	    (md_width != slow_width || (md.vdp.line >= md.vdp.lines && md.vdp.frame_done &&
					md.vdp.line + 1u < slow_lines() && md_lines != md.vdp.lines)))
		wrong = "the size of the picture";
	/* as long as there are no news the answers from before count, until that stop */
	if (!wrong && !vdp_news && !md_past(md.clock, stop) && (level != slow_level() || stop != slow_stop()))
		wrong = "no news of another level or stop";
	level = slow_level();
	stop = slow_stop();
	if (!wrong && (vdp_level() != level || vdp_stop() != stop))
		wrong = "level or stop";
	check("the same as the slow one", !wrong, 1);
	if (wrong && group_failed < 8) {
		const uint8_t *a = (const uint8_t *)&md, *b = (const uint8_t *)&slow;
		size_t k = 0;

		while (k < offsetof(md_t, sram) && a[k] == b[k])
			k++;
		printf("    %s; access %u, port %x, value %x; line %u, md.clock %x\n", wrong, what, port, value,
		       slow.vdp.line, md.clock);
		printf("    md differs at %zu (vdp %+ld): %x, %x\n", k, (long)k - (long)offsetof(md_t, vdp),
		       a[k], b[k]);
	}
	wrong_told = NULL;
	return !wrong;
}
static void both_wait(uint32_t clocks) { md.clock += clocks; slow.clock += clocks; }
static int together_reg(unsigned r, unsigned value)
{
	return together(WRITE, CONTROL, 0x8000 | r << 8 | (value & 0xff));
}
static int together_command(unsigned code, unsigned a)
{
	int same = together(WRITE, CONTROL + (rnd() & 2), (code & 3) << 14 | (a & 0x3fff));

	if (rnd() % 4 == 0)
		both_wait(7 * (rnd() % 30));
	return same & together(WRITE, CONTROL, (code >> 2) << 4 | (a >> 14 & 3));
}
static uint32_t some_time(void)
{
	uint32_t t;

	switch (rnd() % 17) {
	case 0: case 1: case 2: case 3: case 4: return 7 * (1 + rnd() % 24);
	case 5: case 6: case 7: return 7 * (rnd() % 100);
	case 8: case 9: return 7 * (rnd() % 1500);
	case 10: return rnd() % 4000;
	case 11: return 3420 * (rnd() % 100) + rnd() % 3420;
	/* just before, at or behind a clock at which something happens */
	case 12: t = slow_stop() - slow.clock; break;
	case 13: t = slow.vdp.next - slow.clock; break;
	case 14: t = slow.vdp.fifo_next - slow.clock; break;
	/* so that some words are still waiting then */
	case 15:
		t = (rnd() & 1 ? slow_stop() : slow.vdp.next) - slow.clock - 7 * (rnd() % 60);
		return t < 3000000 ? t : 0;
	default: return 0;
	}
	return t && t < 3000000 ? t + 1 - rnd() % 3 : 0;
}
static unsigned some_length(void)
{
	switch (rnd() % 16) {
	case 0: case 1: case 2: case 3: return 1 + rnd() % 12;
	case 4: case 5: case 6: case 7: return 1 + rnd() % 100;
	case 8: case 9: case 10: return 320;
	case 11: case 12: case 13: return rnd() % 1500;
	case 14: return rnd() % 8 ? rnd() % 4000 : rnd() & 0xffff;
	default: return rnd() % 16 ? 64 : 0;
	}
}
/* an address near the table of the sprites, one in the table of the scroll for one of the next lines, or any */
static unsigned some_place(void)
{
	unsigned a = rnd(), kind = rnd() % 8;

	if (kind < 2)
		a = ((slow.vdp.reg[5] & 0x7fu) << 9) + rnd() % 1500 - 600;
	else if (kind == 2)
		a = ((slow.vdp.reg[13] & 0x3fu) << 10) + 4 * ((slow.vdp.line + rnd() % 3) % (cart.pal ? 313 : 262)) + rnd() % 4;
	return a & (rnd() % 4 ? 0xfffe : 0xffff);
}
static int some_dma(unsigned kind)		/* 0 and 1 from the 68000, 2 fill, 3 copy */
{
	static const uint8_t code[8] = { VRAM, CRAM, VSRAM, FROM_VRAM, FROM_CRAM, 7, VRAM, 0x1e };
	unsigned n = some_length(), from, to = some_place(), same = 1;

	switch (rnd() % 10) {
	case 0: case 1: case 2: from = rnd() % 0x80000; break;
	case 3: from = rnd() & 0x7fffff; break;
	case 8: from = rnd() & 0x1fffff; break;				/* a bank */
	case 9: from = HOLE / 2 - rnd() % 700; break;
	case 4: from = (rnd() & 0x7f0000) | (0x10000 - rnd() % 700); break;	/* over the end of 128 KB */
	case 5: from = cart.plain / 2 - rnd() % 700; break;		/* and of what is plain */
	default: from = 0x7f0000 | (rnd() & 0xffff);
	}
	if (rnd() % 8 == 0)
		same &= together_reg(5, rnd());
	if (rnd() % 4)
		same &= together_reg(15, rnd() % 4 ? kind < 2 ? 2 : 1 : rnd());
	same &= together_reg(1, slow.vdp.reg[1] | 0x14);
	same &= together_reg(19, n) & together_reg(20, n >> 8);
	if (kind != 2)
		same &= together_reg(21, from) & together_reg(22, from >> 8);
	if (kind == 3 && rnd() % 3 == 0)
		to = from + rnd() % 9 - 4;			/* a copy into itself */
	same &= together_reg(23, kind < 2 ? from >> 16 & 0x7f : kind << 6 | (rnd() & 0x3f));
	same &= together_command((kind == 3 ? 0x10 : code[rnd() % 8 < 5 ? 0 : rnd() & 7]) | START, to);
	both_wait(7 * (rnd() % 100));
	if (kind == 2 && rnd() % 8)
		same &= together(WRITE, DATA, rnd());
	return same;
}
static int some_access(void)
{
	static const uint8_t code[8] = { VRAM, CRAM, VSRAM, FROM_VRAM, FROM_CRAM, FROM_VSRAM, VRAM, 0x1e };
	unsigned n, pause;
	int same = 1;

	md.open_bus = slow.open_bus = (uint16_t)rnd();
	switch (n = rnd() % 24) {
	case 0: case 1: return together_command(code[rnd() & 7], some_place());
	case 2: return together(WRITE, rnd() & 30, rnd());
	case 3: return together_reg(rnd() % 25, rnd());
	case 4: return together_reg(1, (rnd() % 32 ? 0x14 : 0) | (rnd() & 0x28) | (rnd() % 8 ? 0x40 : 0));
	case 5: return together_reg(12, rnd() % 6 ? 0x81 | (rnd() % 4 ? 0 : rnd() & 0xe) : rnd() & 0x8e);
	case 6:
		return together_reg(0, 4 | (rnd() & 0x10) | (rnd() % 16 ? 0 : 2)) &
		       together_reg(10, rnd() & (rnd() & 1 ? 15 : 255));
	case 7: return together(READ, rnd() & 30, 0);
	case 8: return together(READ, DATA, 0);
	case 9: case 10: return together(READ, CONTROL, 0);
	case 11: return together(READ, COUNTER, 0);
	case 12: return together(TAKE, 0, 6);
	case 13: case 14: case 15: case 16: case 17: return some_dma(n - 14 < 4 ? n - 14 : 0);
	default:
		pause = rnd() & 1;
		for (n = 1 + rnd() % 12; n && same; n--) {
			same = together(WRITE, rnd() & 2, rnd() % 4 ? rnd() : slow.vram[slow.vdp.addr >> 1]);
			if (pause)
				both_wait(7 * (8 + rnd() % 8));
		}
		return same;
	}
}
/* words for the scroll of the line that is next, just before it is read, often of line 0 */
static int words_for_the_scroll(void)
{
	unsigned all = cart.pal ? 313 : 262, wait, y;
	int same = together_reg(15, 2) & (rnd() & 1 ? 1 : together_reg(11, 3)) & together(TIME, 0, 0);

	wait = 3420 - (slow.clock - slow.vdp.line_at) + 3420 * (rnd() % 3 ? rnd() % 3 : all - 1 - slow.vdp.line % all);
	wait -= rnd() % 400;
	if (wait < 3420 * 314)
		both_wait(wait);
	same &= together(TIME, 0, 0);
	y = slow.vdp.line + 1;
	same &= together_command(VRAM, ((slow.vdp.reg[13] & 0x3fu) << 10) + 4 * (y < all ? y : 0) - rnd() % 4 * 2);
	for (unsigned n = 2 + rnd() % 5; n && same; n--)
		same = together(WRITE, DATA, rnd());
	both_wait(rnd() % 9000);
	return same & together(TIME, 0, 0);
}
static void beside(unsigned many)
{
	slow_tables();
	for (unsigned a = 0; a < sizeof(rom_beside); a += 2)
		rom_beside[a >> 1] = word_at(a) ^ 0x5555;		/* what is behind cart.plain is not from here */
	for (unsigned i = 0; i < many && group_failed < 4; i++) {
		int same = 1;

		begin(rnd() & 1, rnd() % 4 ? H40 : H32, rnd() % 4 ? ON : OFF);
		reg(5, rnd() & 0xff);
		reg(11, rnd() & 7);
		reg(13, rnd() & 0xff);
		cart.rom = rom_beside;
		cart.plain = rnd() % 3 ? rnd() % 0x80000 * 2 : sizeof(rom_beside);
		z80_writes = rnd() % 3 ? 0 : 1 + rnd() % 2;
		pass(rnd() % 1000000);
		status_word();
		memcpy(&slow, &md, sizeof(md));
		memcpy(vram_before, md.vram, sizeof(vram_before));
		whole_picture = drawn_since = 0;
		beside_now = pieces_there = 1;
		if (!i)					/* each bit of the registers by itself */
			for (unsigned k = 0; k < 19 * 8; k++)
				same &= together_reg(1, slow.vdp.reg[1] | 4) &
					together_reg(k / 8, slow.vdp.reg[k / 8] ^ 1u << k % 8);
		for (unsigned k = 0; k < 300 && same; k++) {
			both_wait(some_time());
			if (rnd() % 3 == 0) {
				same &= together(TIME, 0, 0);
				md.vdp.frame_done = slow.vdp.frame_done = 0;
			}
			same &= rnd() % 32 ? some_access() : words_for_the_scroll();
			if (rnd() % 100)
				continue;
			/* a state from a damaged file.  It comes with other memories */
			same &= together(TIME, 0, 0);
			if (rnd() & 1) {
				((uint8_t *)&md.vdp)[rnd() % sizeof(md.vdp)] ^= (uint8_t)(1 + rnd() % 255);
			} else if (rnd() & 1) {
				for (unsigned at = 0; at < sizeof(md.vdp); at++)
					((uint8_t *)&md.vdp)[at] = (uint8_t)rnd();
				md.vdp.line_at = md.clock - (rnd() & 0x7fff);
				md.vdp.fifo_next = md.vdp.ahead_at = md.clock + (rnd() & 0xffff);
			}
			vdp_loaded();
			memcpy(&slow, &md, sizeof(md));
			whole_picture = drawn_since = 0;
			same &= together(TIME, 0, 0);
		}
		if (same)
			together(TIME, 0, 0);
		beside_now = pieces_there = 0;
	}
	check("runs from a bank", from_pieces > 0 || many < 10, 1);
	group("beside the slow one");
}

/* vdp_stop(): nothing that the 68000 or the Z80 can notice comes before it, and something does come then */
static void reg_with_news(unsigned r, unsigned value)
{
	unsigned level = vdp_level();
	uint32_t stop = vdp_stop();

	reg(r, value);
	if (!vdp_news)
		check("no news, so the answers stay", vdp_level() == level && next_stop() == stop, 1);
}
static void stops(void)
{
	for (unsigned i = 0; i < 20000; i++) {
		unsigned pal = rnd() & 1, all = pal ? 313 : 262, level;
		uint32_t stop;

		begin(pal, rnd() & 1 ? H40 : H32, rnd() & 1 ? ON : OFF);
		reg(1, 0x14 | (rnd() & 0x68));
		reg(0, 4 | (rnd() & 0x10));
		reg(10, rnd() & 1 ? rnd() & 15 : rnd() & 255);
		go(rnd() % all, 1 + rnd() % 3419);
		if (rnd() & 1) {			/* both were taken */
			md.vdp.hint = md.vdp.vint = 0;
			vdp_news = 1;
		}
		if (rnd() & 1)
			reg_with_news(1, 0x14 | (rnd() & 0x68));
		if (rnd() & 1)
			reg_with_news(0, 4 | (rnd() & 0x10));
		if (rnd() & 1)
			reg_with_news(10, rnd() & 1 ? rnd() & 15 : rnd() & 255);
		pass(SOON + rnd() % 3000);
		if (rnd() & 1)
			vdp_taken(0);
		md.vdp.frame_done = 0;
		for (unsigned k = 0; k < 5; k++) {
			unsigned hint = md.vdp.hint, vint = md.vdp.vint, asked_z80 = z80_n;

			level = vdp_level();
			stop = vdp_stop();
			check("it is still to come", stop - md.clock - 1 < 2 * 313 * 3420, 1);
			md.clock = stop - 1;
			vdp_to(md.clock);
			check("nothing before it", vdp_level() == level && !md.vdp.frame_done && z80_n == asked_z80, 1);
			md.clock = stop;
			vdp_to(md.clock);
			check("and something then", vdp_level() != level || md.vdp.frame_done || z80_n != asked_z80 ||
			      (vint && level == 6 && md.vdp.hint != hint), 1);
			check("which is news", vdp_news, 1);
			md.vdp.frame_done = 0;
			if (rnd() & 1)
				vdp_taken(0);
		}
	}
	group("when the 68000 has to look again");
}

/* the bits of the status that vdp_same() names stay until then */
static void same_status(void)
{
	static const uint8_t some[] = { HB, VB, F, HB | VB, HB | F, VB | F, HB | VB | F };
	vdp_t before;

	for (unsigned i = 0; i < 6000; i++) {
		unsigned pal = rnd() & 1, bits = some[rnd() % sizeof(some)], w = rnd() & 1, y, at;
		uint32_t now_is, same;
		uint16_t is;

		begin(pal, w ? H40 : H32, rnd() % 8 ? ON : OFF);
		if (pal && rnd() & 1)
			reg(1, md.vdp.reg[1] | 8);
		go(rnd() % 3 ? rnd() % (pal ? 313 : 262) : rnd() & 1 ? md.vdp.lines : pal ? 312 : 261,
		   rnd() % (rnd() & 1 ? 1000 : 3420));
		if (rnd() & 1)
			md.vdp.vint = 0;
		if (rnd() & 1)
			status_word();
		md.clock += rnd() % 3420;		/* the next line can be due, and need not be seen */
		is = status_word();
		now_is = md.clock;
		same = vdp_same(bits);
		check("not now", same - now_is - 1 < 313 * 3420, 1);
		before = md.vdp;
		for (unsigned k = 0; k < 10; k++) {
			md.vdp = before;
			follow();
			md.clock = k ? now_is + rnd() % (same - now_is) : same - 1;
			check("the same until then", (status_word() ^ is) & bits, 0);
		}
		/* and it does not stop too early: at an edge of HB, and where the picture ends */
		md.vdp = before;
		follow();
		md.clock = same;
		vdp_to(md.clock);
		y = md.vdp.line;
		at = md.clock - md.vdp.line_at;
		if (bits & HB)
			check("until HB, F or the line", at == 0 || at == (w ? 788 : 770) ||
			      ((status_word() ^ is) & HB) != 0, 1);
		else
			check("until a line with another VB, or F", y == 0 || y == md.vdp.lines ||
			      y == (pal ? 312 : 261), 1);
	}
	check("nothing of other bits", vdp_same(HB | EMPT) - md.clock, 0);
	check("nothing of other bits", vdp_same(C) - md.clock, 0);
	group("how long the status stays the same");
}

int main(int n, char **v)
{
	counters_of_a_line();
	lines_of_a_picture();
	events();
	drawing();
	scroll();
	line_interrupt();
	interrupts();
	switching_on();
	control_port();
	memories();
	sprite_copy();
	queue();
	waiting_reads();
	dma_memory();
	dma_on_the_way();
	fill_and_copy();
	small_things();
	same_status();
	if (!failed) {			/* the long ones only if the short ones have found nothing */
		beside(n > 1 ? (unsigned)atoi(v[1]) / 8 : 50);
		programs(n > 1 ? (unsigned)atoi(v[1]) : 400);
		stops();
	}
	printf("%u checks, %u wrong\n", checks, failed);
	return failed != 0;
}
