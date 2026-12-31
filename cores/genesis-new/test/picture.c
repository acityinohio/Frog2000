/* SPDX-License-Identifier: MIT
 *
 * picture.c [LINES | time]: checks ../picture.c.  First direct checks, fact by fact.  Then LINES (200000) lines with
 * random settings and memories against a second way to say the same: here each dot of the picture asks which cell it is
 * in and who wins, and nothing is drawn.  Returns 1 if anything is wrong.  picture_mutants.txt has mistakes that it
 * must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -o picture picture.c
 *   ./picture
 *   ./picture time	how long a full random picture takes on this computer
 *
 * Written from: facts/vdp.md; the numbers in the comments are its facts.  Expected values are worked out from them.
 * No source of an emulator was read for it.
 *
 * What the facts leave open is marked "open": such a check only keeps ../picture.c as its head says.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "../picture.c"

md_t md;					/* in the core these are in machine.c and vdp.c */
uint16_t md_picture[LINES_MOST][320];
uint16_t md_width, md_lines;
uint8_t md_blind;

static unsigned checks, failed, group_checks, group_failed;

static void check(const char *what, long got, long want)
{
	checks++;
	group_checks++;
	if (got == want)
		return;
	failed++;
	if (group_failed++ < 12)
		printf("  %s: %ld ($%lx), should be %ld ($%lx)\n", what, got, (unsigned long)got, want,
		       (unsigned long)want);
}
static void group(const char *name)
{
	printf("%-38s %7u checks, %u wrong\n", name, group_checks, group_failed);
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
static unsigned below(unsigned n) { return rnd() % n; }

/* ---------------------------------------------------------------- a small picture, made by hand */

enum { A = 0xc000, WINDOW = 0xb000, B = 0xe000, SPRITES = 0xbc00, SCROLL = 0xac00 };
enum { HIGH = 0x8000, UPSIDE = 0x1000, MIRROR = 0x0800 };
#define PAL(n) ((n) << 13)

static void put(uint32_t a, unsigned v) { md.vram[(a & 0xffff) >> 1] = (uint16_t)v; }
/* pattern n: all dots are code */
static void solid(unsigned n, unsigned code)
{
	for (unsigned i = 0; i < 16; i++)
		put(32 * n + 2 * i, code * 0x1111);
}
/* the dot in column c of row r of the rough patterns; the row may go on in the next pattern */
static unsigned rough_dot(unsigned n, unsigned r, unsigned c)
{
	return ((n + r / 8) * 7 + (r % 8) * 5 + c * 3 + (n + r / 8) * c + (r % 8) * c) % 15 + 1;
}
static void rough(unsigned n)
{
	for (unsigned r = 0; r < 8; r++)
		for (unsigned w = 0; w < 2; w++)
			put(32 * n + 4 * r + 2 * w, rough_dot(n, r, 4 * w) << 12 | rough_dot(n, r, 4 * w + 1) << 8 |
			    rough_dot(n, r, 4 * w + 2) << 4 | rough_dot(n, r, 4 * w + 3));
}
/* patterns 1-15 are full of their number, 0 is transparent; the colour of index i has red i & 7 and green i >> 3 */
static void start(void)
{
	static const uint8_t reg[24] = { 4, 0x44, A >> 10, WINDOW >> 10, B >> 13, SPRITES >> 9, 0, 0, 0, 0, 0, 0, 0x81,
					 SCROLL >> 10, 0, 2, 0x01 };

	memset(&md, 0, sizeof(md));
	memset(md_picture, 0xff, sizeof(md_picture));
	memcpy(md.vdp.reg, reg, sizeof(reg));
	md_width = 320;
	md_lines = 224;
	md_blind = 0;
	for (unsigned i = 0; i < 64; i++)
		md.vdp.cram[i] = (uint16_t)((i & 7) << 1 | (i >> 3) << 5);
	for (unsigned i = 1; i < 16; i++)
		solid(i, i);
}
static void h32(void) { md.vdp.reg[12] &= 0x7e; }
static void fill(uint32_t table, unsigned entry)
{
	for (unsigned i = 0; i < 0x800; i++)
		put(table + 2 * i, entry);
}
/* sprite i: also what the chip keeps for itself.  w, h in cells */
static void sprite(unsigned i, unsigned x, unsigned y, unsigned w, unsigned h, unsigned entry, unsigned link)
{
	md.vdp.sat[i][0] = (uint16_t)y;
	md.vdp.sat[i][1] = (uint16_t)((w - 1) << 10 | (h - 1) << 8 | link);
	put(SPRITES + 8 * i, y);
	put(SPRITES + 8 * i + 2, md.vdp.sat[i][1]);
	put(SPRITES + 8 * i + 4, entry);
	put(SPRITES + 8 * i + 6, x);
}
/* the line that was drawn last: what colour index is at x?  -1: none that has its normal brightness */
static unsigned drawn;
static void draw(unsigned y)
{
	drawn = y;
	picture_line(y);
}
static int at(unsigned x)
{
	unsigned c = md_picture[drawn][x];

	return c & 0xf11 ? -1 : (int)((c >> 1 & 7) | (c >> 5 & 7) << 3);
}
/* do the dots from x to end - 1 have this colour index? */
static int all(unsigned x, unsigned end, int index)
{
	for (; x < end; x++)
		if (at(x) != index)
			return 0;
	return 1;
}

/* ---------------------------------------------------------------- direct checks */

static void backdrop(void)
{
	start();
	md.vdp.reg[7] = 0x2a;
	draw(5);
	check("11.2 transparent everywhere: backdrop", all(0, 320, 0x2a), 1);
	check("only its own line is drawn, above", md_picture[4][319], 0xffff);
	check("only its own line is drawn, below", md_picture[6][0], 0xffff);
	draw(239);
	check("the last line of V30", all(0, 320, 0x2a), 1);
	md.vdp.reg[7] = 0xea;
	draw(5);
	check("4.2 bits 7, 6 of register 7 do not count", all(0, 320, 0x2a), 1);
	fill(A, 1);
	fill(B, 2);
	for (unsigned i = 0; i < 16; i++)
		solid(16 + i, 3);
	sprite(0, 128, 128, 4, 4, 16, 1);
	sprite(1, 128, 128, 4, 4, 16, 0);
	md.vdp.reg[1] = 0x04;
	draw(5);
	check("11.3 display off: backdrop", all(0, 320, 0x2a), 1);
	check("10.21 display off: no sprites meet", md.vdp.hit, 0);
	md.vdp.reg[12] |= 8;
	draw(5);
	check("11.8 display off: no shadow", all(0, 320, 0x2a), 1);
	md.vdp.reg[12] &= 0xf7;
	md.vdp.reg[1] = 0x44;
	draw(4);					/* 10.21: no sprites yet */
	draw(5);
	check("display on: sprite", all(0, 32, 3), 1);
	check("display on: plane A", all(32, 320, 1), 1);
	check("sprites meet", md.vdp.hit, 1);
	md.vdp.reg[0] |= 0x20;
	draw(5);
	check("11.9 left column: blanked", all(0, 8, 0x2a), 1);
	check("11.9 left column: 8 dots", all(8, 32, 3) && all(32, 320, 1), 1);
	md.vdp.reg[0] = 4;
	h32();
	draw(5);
	check("H32 in a wide picture", all(32, 256, 1), 1);
	check("H32 in a wide picture: backdrop behind it", all(256, 320, 0x2a), 1);
	memset(md_picture, 0xff, sizeof(md_picture));
	md_width = 256;
	draw(5);
	check("H32: 256 dots", all(32, 256, 1), 1);
	check("H32: not more", md_picture[5][256], 0xffff);
	md.vdp.reg[12] = 0x01;
	draw(5);
	check("H40 in a narrow picture", all(32, 256, 1) && md_picture[5][256] == 0xffff, 1);
	md_width = 320;
	draw(5);
	check("18.12 RS1 alone: 40 cells", all(32, 320, 1), 1);
	md.vdp.reg[12] = 0x80;
	draw(5);
	check("18.12 RS0 alone: 32 cells", all(32, 256, 1) && all(256, 320, 0x2a), 1);
	group("backdrop, width, display off");
}

static void colours(void)
{
	start();
	fill(A, HIGH);
	sprite(0, 128, 128, 1, 1, PAL(3) | 14, 0);	/* highlight on the first 8 dots of line 0 */
	for (unsigned part = 0; part < 3; part++)
		for (unsigned c = 0; c < 8; c++) {
			md.vdp.cram[0] = (uint16_t)(c << (4 * part + 1));
			md.vdp.reg[12] = 0x89;
			draw(0);
			check("11.7 highlight: c + 7", md_picture[0][0], (long)((c << 4 * part) + 0x777));
			check("11.7 normal: 2c", md_picture[0][8], (long)(2 * c << 4 * part));
			fill(A, 0);
			draw(8);
			check("11.7 shadow: c", md_picture[8][0], (long)(c << 4 * part));
			fill(A, HIGH);
			md.vdp.reg[12] = 0x81;
			draw(8);
			check("11.7 normal without S/TE: 2c", md_picture[8][0], (long)(2 * c << 4 * part));
		}
	md.vdp.cram[0] = 0xf111;
	draw(8);
	check("3.5 the other bits of CRAM do not count", md_picture[8][0], 0);
	md.vdp.reg[0] = 0;
	md.vdp.cram[0] = 0x0eee;
	draw(8);
	check("open: register 0 bit 2 = 0, all bits on", md_picture[8][0], 0x222);
	md.vdp.cram[0] = 0x0ccc;
	draw(8);
	check("open: register 0 bit 2 = 0, the lowest off", md_picture[8][0], 0);
	group("colours");
}

static void planes(void)
{
	static const struct { uint8_t reg; unsigned w, h; } size[] = {		/* 8.1 and 4.3 */
		{ 0x00, 32, 32 }, { 0x01, 64, 32 }, { 0x03, 128, 32 }, { 0x10, 32, 64 }, { 0x11, 64, 64 },
		{ 0x30, 32, 128 },
		{ 0x02, 32, 32 }, { 0x20, 32, 32 }, { 0x22, 32, 32 }, { 0x12, 32, 64 },
		{ 0x21, 64, 32 },	/* open */
	};

	for (unsigned i = 0; i < 8; i++) {
		start();
		md.vdp.reg[13] = 0x3f;
		for (unsigned k = 0; k < 8; k++) {
			solid(100 + k, k + 1);
			put(0x2000 * k + 2 * 32, 100 + k);	/* cell 32 of line 0: dots 256-263 */
		}
		md.vdp.reg[2] = (uint8_t)(i << 3 | 0xc7);
		md.vdp.reg[4] = (uint8_t)(~i & 7);
		draw(0);
		check("4.4 table of plane A", at(256), (int)i + 1);
		put(0x2000 * i + 2 * 32, 0);
		md.vdp.reg[4] |= 0xf8;
		draw(0);
		check("4.4 table of plane B", at(256), (int)(~i & 7) + 1);
	}
	for (unsigned i = 0; i < sizeof(size) / sizeof(*size); i++) {
		unsigned w = size[i].w, h = size[i].h;

		start();
		md.vdp.reg[16] = size[i].reg;
		md.vdp.reg[4] = A >> 13;			/* both from the same table */
		md.vdp.scroll[0] = 8;
		md.vdp.scroll[1] = 8;
		md.vdp.vsram[0] = md.vdp.vsram[1] = (uint16_t)(8 * h - 8);
		for (unsigned r = 0; r < h; r++)
			for (unsigned c = 0; c < w; c++)
				put(A + 2 * (r * w + c), (r == h - 1 ? 1 : r == 0 ? 3 : 5) + (c == w - 1) +
				    (c == 0 ? 8 : 0));
		for (unsigned plane = 0; plane < 2; plane++) {
			md.vdp.reg[17] = plane ? 0x80 : 0;	/* a window without a dot hides plane A */
			draw(7);
			check("8.1, 8.9 last row, last column", at(0), 2);
			check("8.1 last row, first column", at(8), 9);
			check("8.1 last row, second column", at(16), 1);
			draw(8);
			check("8.9 first row again, last column", at(0), 4);
			check("8.9 first row again, first column", at(8), 11);
		}
	}
	/* larger than 8 KiB: open */
	start();
	md.vdp.reg[16] = 0x11 | 0x30;				/* 64 x 128 */
	put(A, 1);
	md.vdp.vsram[0] = 64 * 8;
	draw(0);
	check("open: a table begins again after 8 KiB", at(0), 1);
	start();
	fill(A, 1);
	fill(B, 2);
	put(A + 2, 0);
	draw(0);
	check("8.10 A lies over B", at(0), 1);
	check("8.4 code 0 is transparent", all(8, 16, 2), 1);
	md.vdp.scroll[0] = 3;
	draw(0);
	check("8.6 larger moves right", all(11, 19, 2) && at(10) == 1 && at(19) == 1, 1);
	md.vdp.scroll[0] = 0xfffd;
	draw(0);
	check("8.6 minus 3 moves left; bits 15-10 do not count", all(5, 13, 2) && at(4) == 1 && at(13) == 1, 1);
	md.vdp.scroll[0] = 0;
	md.vdp.scroll[1] = 77;
	draw(0);
	check("8.5 the second word is for B", all(8, 16, 2) && at(7) == 1, 1);
	md.vdp.vsram[0] = 3;
	draw(4);
	check("8.8 larger moves up: line 4 is row 7", all(8, 16, 2), 1);
	draw(5);
	check("8.8 larger moves up: line 5 is row 8", all(8, 16, 1), 1);
	md.vdp.vsram[0] = 0xfc00;
	draw(0);
	check("8.7 bits 15-10 do not count", all(8, 16, 2), 1);
	md.vdp.vsram[0] = 0;
	md.vdp.vsram[1] = 8;
	put(B + 2 * 65, 7);
	draw(0);
	md.vdp.scroll[1] = 0;
	draw(0);
	check("8.7 word 1 is for B", all(8, 16, 7), 1);

	/* turned cells, palettes: 8.3 */
	start();
	rough(20);
	for (unsigned k = 0; k < 16; k++) {
		unsigned bad = 0;

		put(A + 2 * 3, 20 | k << 11);
		for (unsigned r = 0; r < 8; r++) {
			draw(r);
			for (unsigned c = 0; c < 8; c++)
				bad += at(24 + c) != (int)(rough_dot(20, k & 2 ? 7 - r : r, k & 1 ? 7 - c : c) +
							   16 * (k >> 2));
		}
		check("8.3 turned cells and palettes", bad, 0);
	}
	group("planes");
}

static void scrolling(void)
{
	/* column 0 of both planes is marked.  The table has other values: vdp.c has read it before */
	start();
	for (unsigned r = 0; r < 32; r++) {
		put(A + 128 * r, 1);
		put(B + 128 * r, 2);
	}
	for (unsigned k = 0; k < 512; k++)
		put(SCROLL + 2 * k, 100);
	for (unsigned k = 0; k < 256; k += k % 9 + 1) {
		md.vdp.reg[11] = k & 3;
		md.vdp.scroll[0] = (uint16_t)(0xa400 | (k + 5));
		md.vdp.scroll[1] = (uint16_t)(0x5800 | (k + 45));
		draw(k % 224);
		check("8.5, 8.15 scroll of A", all(k + 5, k + 13, 1) && at(k + 4) == 0 && at(k + 13) == 0, 1);
		check("8.5, 8.15 scroll of B", all(k + 45, k + 53, 2) && at(k + 44) == 0 && at(k + 53) == 0, 1);
	}

	/* vertical scroll by 2 cells: row r of A is full of r + 1, that of B of the same */
	for (unsigned wide = 0; wide < 2; wide++)
		for (unsigned plane = 0; plane < 2; plane++) {
			start();
			if (!wide)
				h32();
			md.vdp.reg[16] = 0x01;
			for (unsigned k = 0; k < 64 * 32; k++)
				put((plane ? B : A) + 2 * k, k / 64 % 15 + 1);
			md.vdp.reg[11] = 4;
			for (unsigned n = 0; n < 20; n++) {
				md.vdp.vsram[2 * n + plane] = (uint16_t)(8 * (n % 13) + 1);
				md.vdp.vsram[2 * n + !plane] = 8 * 14;
			}
			draw(0);
			for (unsigned n = 0; n < (wide ? 20 : 16); n++)
				check("8.7 pair n of cells", all(16 * n, 16 * n + 16, (int)(n % 13) + 1), 1);
			md.vdp.scroll[plane] = 0x40 + 5;
			md.vdp.vsram[38] = 8 * 7 | 0x400;	/* 0111000 */
			md.vdp.vsram[39] = 8 * 13;		/* 1101000: both 0101000 */
			draw(0);
			for (unsigned n = 0; n < (wide ? 19 : 16); n++)
				check("8.13 pair n of cells is pushed along",
				      all(16 * n + 5, 16 * n + 21 < (wide ? 320u : 256u) ?
				      16 * n + 21 : (wide ? 320 : 256), (int)(n % 13) + 1), 1);
			check("8.13 the last pair", at(319), !wide ? 0 : plane ? 14 : 8);
			check("8.14 column -1", all(0, 5, wide ? 6 : 1), 1);
			md.vdp.reg[11] = 0;
			md.vdp.vsram[plane] = 8 * 9;
			draw(0);
			check("8.7 whole plane, column -1 too", all(0, wide ? 320 : 256, 10), 1);
		}
	group("scrolling");
}

static void windows(void)
{
	static const struct { uint8_t across, down, y; uint16_t from, to; } row[] = {	/* 9.2 to 9.4, 9.7, in H40 */
		{ 0x00, 0x00, 0, 0, 0 }, { 0x02, 0x00, 0, 0, 32 }, { 0x82, 0x00, 0, 32, 320 },
		{ 0x13, 0x00, 0, 0, 304 },
		{ 0x93, 0x00, 223, 304, 320 }, { 0x14, 0x00, 0, 0, 320 }, { 0x94, 0x00, 0, 0, 0 },
		{ 0x80, 0x00, 0, 0, 320 },
		{ 0x00, 0x02, 0, 0, 320 }, { 0x00, 0x02, 15, 0, 320 }, { 0x00, 0x02, 16, 0, 0 },
		{ 0x00, 0x82, 0, 0, 0 }, { 0x00, 0x82, 15, 0, 0 }, { 0x00, 0x82, 16, 0, 320 },
		{ 0x00, 0x80, 0, 0, 320 },
		{ 0x03, 0x02, 15, 0, 320 }, { 0x03, 0x02, 16, 0, 48 }, { 0x83, 0x02, 15, 0, 320 },
		{ 0x83, 0x02, 16, 48, 320 },
		{ 0x03, 0x82, 15, 0, 48 }, { 0x03, 0x82, 16, 0, 320 }, { 0x83, 0x82, 15, 48, 320 },
		{ 0x83, 0x82, 16, 0, 320 },
		{ 0x00, 0x1e, 239, 0, 320 }, { 0x00, 0x9e, 239, 0, 0 }, { 0x62, 0x60, 0, 0, 32 },
		{ 0x1f, 0x00, 0, 0, 320 }, { 0x9f, 0x00, 0, 0, 0 },		/* wider than the picture: open */
	};

	for (unsigned i = 0; i < sizeof(row) / sizeof(*row); i++) {
		start();
		fill(A, 1);
		fill(WINDOW, 2);
		/* right of a window at the left: open */
		md.vdp.scroll[0] = 5;
		md.vdp.reg[17] = row[i].across;
		md.vdp.reg[18] = row[i].down;
		draw(row[i].y);
		check("9.2, 9.7 where the window is", all(row[i].from, row[i].to, 2), 1);
		check("9.2, 9.7 plane A left of it", all(0, row[i].from, 1), 1);
		check("9.2, 9.7 plane A right of it", all(row[i].to, 320, 1), 1);
	}
	start();
	h32();
	fill(A, 1);
	fill(WINDOW, 2);
	md.vdp.reg[17] = 0x8f;
	draw(0);
	check("9.2 H32", all(0, 240, 1) && all(240, 256, 2), 1);
	md.vdp.reg[17] = 0x1f;
	draw(0);
	check("open: H32, wider than the picture", all(0, 256, 2), 1);

	/* the table: 9.5 */
	for (unsigned wide = 0; wide < 2; wide++) {
		unsigned across = wide ? 64 : 32, last = wide ? 39 : 31;

		start();
		if (!wide)
			h32();
		put(WINDOW + 2 * (27 * across + last), 5);
		put(WINDOW + 2 * (1 * across), 6);
		md.vdp.scroll[0] = 3;
		md.vdp.vsram[0] = 5;
		md.vdp.reg[17] = 0x80;
		draw(223);
		check("9.5 last cell", all(8 * last, 8 * last + 8, 5) && at(8 * last - 1) == 0, 1);
		draw(8);
		check("9.5 second row; 9.1 does not scroll", all(0, 8, 6) && at(8) == 0, 1);
		draw(7);
		check("9.5 the line before", all(0, 8, 0), 1);
		md.vdp.reg[3] = 0xc1 | 0x2e;
		put(WINDOW + 0x800, 7);
		draw(0);
		check("4.4 A11 in H32; open: not in H40", at(0), wide ? 0 : 7);
		rough(21);
		put(WINDOW + 2 * 2, 21 | MIRROR | UPSIDE | PAL(1));
		put(WINDOW + 0x804, 21 | MIRROR | UPSIDE | PAL(1));
		draw(2);
		check("9.5 entries as in 8.3", at(17), (int)rough_dot(21, 5, 6) + 16);
	}
	/* 9.8 */
	start();
	fill(A, 1 | HIGH);
	fill(B, 2);
	md.vdp.reg[17] = 2;
	draw(0);
	check("9.8 through the window B is seen, not A", all(0, 32, 2) && all(32, 320, 1), 1);
	md.vdp.reg[12] |= 8;
	draw(0);
	check("9.8 its priority counts for shadow", md_picture[0][0], 2);
	fill(WINDOW, HIGH);
	draw(0);
	check("9.8 its priority counts for shadow", md_picture[0][0], 4);
	group("window");
}

/* ---- sprites ---- */

/* n sprites in line 0, each w cells wide, beside each other from the left edge; pattern 1 + number % 15 */
static void row_of(unsigned n, unsigned w)
{
	for (unsigned i = 0; i < n; i++)
		sprite(i, 128 + 8 * w * i, 128, w, 1, 0, i + 1 < n ? i + 1 : 0);
	for (unsigned i = 0; i < n; i++)
		put(SPRITES + 8 * i + 4, 16 + 4 * (i % 15));
	for (unsigned i = 0; i < 60; i++)
		solid(16 + i, i / 4 + 1);
}

static void sprites_alone(void)
{
	static const uint8_t links[][2] = { { 0, 2 }, { 2, 1 }, { 1, 10 }, { 10, 11 }, { 11, 13 }, { 13, 3 }, { 3, 4 },
					    { 4, 5 }, { 5, 15 }, { 15, 7 }, { 7, 0 } };	/* 10.5 */

	start();
	sprite(0, 128 + 10, 128 + 20, 1, 1, 1, 0);
	for (unsigned y = 18; y < 30; y++) {
		draw(y);
		check("10.2 place", at(10), y >= 20 && y < 28);
		check("10.2 place", at(9) == 0 && at(18) == 0 && at(17) == at(10), 1);
	}
	sprite(0, (128 + 10) | 0xfe00, (128 + 20) | 0xfe00, 1, 1, 1, 0);
	md.vdp.sat[0][1] |= 0xf080;
	draw(20);
	check("10.1, 10.13 the other bits do not count", all(10, 18, 1) && at(9) == 0 && at(18) == 0, 1);
	sprite(1, 128 + 30, 128 + 20, 1, 1, 2, 0);
	md.vdp.sat[0][1] = 0x0080 | 1;
	draw(20);
	check("10.1 bit 7 of the link does not count", all(30, 38, 2), 1);
	for (unsigned k = 0; k < 64; k++) {
		unsigned w = (k & 3) + 1, h = (k >> 2 & 3) + 1, bad = 0;

		start();
		for (unsigned i = 0; i < 16; i++)
			rough(100 + i);
		sprite(0, 128 + 30, 128 + 50, w, h, 100 | (k >> 4) << 11 | PAL(2), 0);
		for (unsigned y = 48; y < 84; y++) {
			draw(y);
			for (unsigned x = 28; x < 64; x++) {
				unsigned dx = x - 30, dy = y - 50, in = dx < 8 * w && dy < 8 * h;

				dx = k & 16 ? 8 * w - 1 - dx : dx;
				dy = k & 32 ? 8 * h - 1 - dy : dy;
				bad += at(x) != (!in ? 0 :
						 32 + (int)rough_dot(100 + dx / 8 * h + dy / 8, dy % 8, dx % 8));
			}
		}
		check("10.3, 10.11, 10.12 all sizes, turned", bad, 0);
	}
	/* the edges: 10.2 */
	start();
	sprite(0, 128 - 5, 128, 1, 1, 1, 1);
	sprite(1, 128 + 316, 128, 4, 1, 16, 2);
	sprite(2, 128 - 32, 128, 4, 1, 16, 3);
	sprite(3, 128 + 320, 128, 1, 1, 16, 4);
	sprite(4, 511, 128, 4, 1, 16, 0);
	solid(16, 2), solid(17, 3), solid(18, 4), solid(19, 5);
	draw(0);
	check("10.2, 10.13 cut at the edges", all(0, 3, 1) && all(3, 316, 0) && all(316, 320, 2), 1);
	h32();
	md_width = 256;
	sprite(1, 128 + 246, 128, 2, 1, 16, 2);
	md_picture[0][256] = 0xffff;
	draw(0);
	check("10.2 cut at the edge of H32", all(0, 3, 1) && all(3, 246, 0) && all(246, 254, 2) && all(254, 256, 3), 1);
	check("H32: nothing is drawn behind it", md_picture[0][256], 0xffff);

	/* order: each sprite covers the right half of the one before */
	start();
	for (unsigned i = 0; i < 80; i++)
		sprite(i, 128 + 200, 128, 1, 1, 15, 0);
	for (unsigned i = 0; i < 11; i++)
		sprite(links[i][0], 128 + 4 * i, 128, 1, 1, i + 1, links[i][1]);
	draw(0);
	check("10.5 the first", all(0, 4, 1), 1);
	for (unsigned i = 0; i < 11; i++)
		check("10.4, 10.5 order of the list", all(4 * i + 4, 4 * i + 8, (int)i + 1), 1);
	check("10.4 no link leads there", all(48, 320, 0), 1);

	/* 10.13 */
	start();
	solid(2047, 3);
	solid(0, 4);
	sprite(0, 128, 128, 1, 2, 2047, 0);
	draw(0);
	check("10.13 pattern 2047", at(0), 3);
	draw(8);
	check("10.13 and behind it 0", at(0), 4);

	/* 10.14: Y, size, link from the own copy; X and pattern from the table */
	start();
	solid(17, 7);
	sprite(0, 128, 128, 1, 1, 1, 0);
	put(SPRITES, 200);
	put(SPRITES + 2, 0x0f01);
	sprite(1, 128 + 100, 128, 1, 1, 5, 0);
	draw(0);
	check("10.14 Y and link are the chip's own", all(0, 8, 1) && all(8, 320, 0), 1);
	put(0x7800 + 4, 6);
	put(0x7800 + 6, 128 + 60);
	put(0x7a00 + 4, 7);
	put(0x7a00 + 6, 128 + 80);
	md.vdp.reg[5] = 0x80 | 0x3d;
	draw(0);
	check("10.14 H40: A9 of the table does not count", all(0, 60, 0) && all(60, 68, 6) && all(68, 320, 0), 1);
	h32();
	draw(0);
	check("10.14 H32: it does", all(0, 80, 0) && all(80, 88, 7) && all(88, 256, 0), 1);
	group("sprites one by one");
}

static void limits(void)
{
	/* 10.6: how many sprites */
	for (unsigned wide = 0; wide < 2; wide++) {
		unsigned most = wide ? 20 : 16;

		start();
		if (!wide)
			h32();
		row_of(most, 1);
		draw(0);
		check("10.6 as many as may be", at(8 * most - 1), (int)(most - 1) % 15 + 1);
		check("5.1 not too many", md.vdp.over, 0);
		row_of(most + 1, 1);
		draw(0);
		check("10.6 the last one that may be", at(8 * most - 1), (int)(most - 1) % 15 + 1);
		check("10.6 one too many", at(8 * most), 0);
		check("5.1 one too many", md.vdp.over, 1);
		draw(9);
		check("5.1 it stays", md.vdp.over, 1);
		/* 10.17: also those beside the picture, and those whose row is transparent */
		row_of(most + 1, 1);
		for (unsigned i = 0; i < most; i++)
			put(SPRITES + 8 * i + 6, i % 2 ? 1 : 500);
		draw(0);
		check("10.17 those beside the picture count", at(8 * most), 0);
		/* 10.6: the sprites that are looked at */
		start();
		if (!wide)
			h32();
		most = wide ? 80 : 64;
		for (unsigned i = 0; i < 80; i++)
			sprite(i, 128 + 8, 300, 1, 1, 1, i + 1);
		sprite(most - 1, 128 + 16, 128, 1, 1, 2, most);
		sprite(most == 80 ? 0 : most, 128 + 24, 128, 1, 1, 3, most == 80 ? 1 : 0);
		draw(0);
		check("10.15 the last sprite of the table", all(16, 24, 2), 1);
		check("10.15 none behind it", wide || at(24) == 0, 1);
		/* 10.20: by Nemesis' test 9 */
		sprite(0, 128, 128, 1, 1, 4, most);
		draw(0);
		check("10.20 a link that leads out ends the list", all(0, 8, 4) && all(8, 256, 0), 1);
		check("10.20 it does not begin again", md.vdp.hit, 0);
		/* 10.15: a list that goes in a circle ends after so many steps; the picture does not show it */
		sprite(0, 128, 128, 1, 1, 4, 1);
		sprite(1, 128 + 4, 128, 1, 1, 5, 2);
		sprite(2, 128 + 8, 128, 1, 1, 6, 1);
		draw(0);
		check("10.15 a circle", all(0, 8, 4) && all(8, 12, 5) && all(12, 16, 6) && all(16, 256, 0), 1);
	}
	/* 10.6, 10.7: how many dots */
	start();
	row_of(11, 4);
	for (unsigned i = 0; i < 9; i++)
		put(SPRITES + 8 * i + 6, 128 + 160 + 16 * i);	/* nine in the right half */
	put(SPRITES + 8 * 9 + 6, 128 + 128);
	put(SPRITES + 8 * 10 + 6, 128);
	draw(0);
	check("10.7 H40: 10 sprites of 4 cells", all(128, 160, 10), 1);
	check("10.7 H40: the 11th has no room", all(0, 128, 0), 1);
	check("open: too many dots do not count as too many sprites", md.vdp.over, 0);
	put(SPRITES + 8 * 3 + 2, 0x0804);
	md.vdp.sat[3][1] = 0x0804;				/* one has 3 cells */
	draw(0);
	check("10.17 H40: room for one cell", all(0, 8, 11) && all(8, 128, 0), 1);
	for (unsigned mirrored = 0; mirrored < 2; mirrored++) {
		start();
		h32();
		row_of(11, 3);
		put(SPRITES + 8 * 10 + 6, 128 + 100);
		for (unsigned i = 0; i < 10; i++)
			put(SPRITES + 8 * i + 6, i % 2 ? 0x1ff : 1);
		solid(200, 1), solid(201, 2), solid(202, 3);
		put(SPRITES + 8 * 10 + 4, 200 | (mirrored ? MIRROR : 0));
		draw(0);
		check(mirrored ? "open: H32: the left cells of a mirrored one" :
		      "10.7 H32: the 11th of 3 cells has 16 dots",
		      all(100, 108, mirrored ? 3 : 1) && all(108, 116, 2) && all(116, 256, 0), 1);
	}
	/* 10.17: cells of X = 0 count.  10 of 4 cells with X = 0 at the start of the list */
	start();
	row_of(11, 4);
	for (unsigned i = 0; i < 10; i++)
		put(SPRITES + 8 * i + 6, 0);
	put(SPRITES + 8 * 10 + 6, 128);
	draw(0);
	check("10.17 cells of X = 0 count", at(0), 0);
	md.vdp.sat[9][1] = 0x0800 | 10;
	draw(0);
	check("10.17 cells of X = 0 count: one left", all(0, 8, 11) && at(8) == 0, 1);
	group("limits of the sprites");
}

/* 10.19.  Line 1: n sprites with these X, each of 4 cells, the last of them w cells wide.  Then line 9 with others */
static void full_line(unsigned n, unsigned w, unsigned last_x, unsigned next)
{
	for (unsigned i = 0; i < n; i++)
		sprite(i, i + 1 < n ? 1 : last_x, 128, i + 1 < n ? 4 : w, 1, 0, i + 1 < n ? i + 1 : next);
}
static void masks(void)
{
	start();
	sprite(0, 128 + 10, 128, 1, 1, 1, 1);
	sprite(1, 0, 128, 1, 2, 2, 2);
	sprite(2, 128 + 30, 128, 1, 4, 3, 3);
	sprite(3, 128 + 50, 128, 1, 4, 4, 0);
	draw(0);
	check("10.19 what comes before stays", all(10, 18, 1), 1);
	check("10.19 what follows is hidden", all(18, 320, 0), 1);
	draw(8);
	check("10.19 only one sprite before it, and that is not in this line", all(30, 38, 4) && all(50, 58, 5), 1);
	draw(16);
	check("10.8 only in the lines that it covers", all(30, 38, 5) && all(50, 58, 6), 1);
	put(SPRITES + 8 + 6, 512);
	draw(0);
	check("10.13 X = 512 is as 0", all(18, 320, 0), 1);
	put(SPRITES + 8 + 6, 1);
	draw(0);
	check("10.13 X = 1 hides nothing", all(30, 38, 3), 1);
	put(SPRITES + 8 + 6, 513);
	draw(0);
	check("10.13 X = 513 neither", all(30, 38, 3), 1);
	/* one that lies beside the picture, or is transparent, is enough before it */
	put(SPRITES + 8 + 6, 0);
	put(SPRITES + 6, 1);
	draw(0);
	check("10.19 one before it beside the picture", all(0, 320, 0), 1);
	/* X = 0 twice at the start, then others, then 0 again */
	start();
	sprite(0, 0, 128, 1, 1, 1, 1);
	sprite(1, 0, 128, 1, 1, 1, 2);
	sprite(2, 128 + 30, 128, 1, 1, 3, 3);
	sprite(3, 0, 128, 1, 1, 1, 4);
	sprite(4, 128 + 50, 128, 1, 1, 4, 0);
	draw(0);
	check("10.19 two at the start hide nothing", all(30, 38, 3), 1);
	check("10.19 the third does", all(38, 320, 0), 1);

	/* the line before */
	for (unsigned k = 0; k < 9; k++) {
		static const struct { uint8_t n, w; uint16_t x; uint8_t hides, h32; const char *what; } row[9] = {
			{ 10, 4, 1, 1, 0, "10.19 the line before was full: hides" },
			{ 10, 3, 1, 0, 0, "10.19 a cell was left: hides nothing" },
			{ 10, 4, 0, 0, 0, "10.19 the last one had X = 0: hides nothing" },
			{ 12, 4, 1, 1, 0, "10.19 more than full: hides" },
			{ 11, 4, 0, 1, 0, "10.19 X = 0 came too late to be looked at: hides" },
			{ 8, 4, 1, 1, 1, "10.19 H32, full: hides" },
			{ 8, 3, 1, 0, 1, "10.19 H32, a cell was left" },
			{ 12, 4, 1, 1, 1, "10.19 H32, more than full" },
			{ 1, 1, 1, 0, 0, "10.19 one sprite: hides nothing" },
		};

		start();
		if (row[k].h32)
			h32();
		full_line(row[k].n, row[k].w, row[k].x, 30);
		sprite(30, 0, 128 + 8, 4, 1, 1, 31);
		sprite(31, 128 + 30, 128 + 8, 1, 2, 3, 0);
		draw(7);
		check("10.19 masked", md.vdp.masked, row[k].hides);
		draw(8);
		check(row[k].what, all(30, 38, row[k].hides ? 0 : 3), 1);
		check("10.19 the empty places behind count as X = 0", md.vdp.masked, 0);
		draw(16);
		check("10.19 the next line is free again", all(30, 38, 4), 1);
	}
	/* hidden cells are fetched and counted, and who is last counts for the next line */
	start();
	full_line(10, 4, 1, 30);
	put(SPRITES + 8 * 5 + 6, 0);
	draw(0);
	check("10.19 hidden sprites fill the line, too", md.vdp.masked, 1);
	sprite(0, 0, 128, 1, 1, 1, 1);
	sprite(1, 128 + 30, 128, 1, 1, 3, 0);
	draw(0);
	check("open: line 0 begins free", all(30, 38, 3), 1);
	check("10.19 masked", md.vdp.masked, 0);
	/* 10.17, test 3 of Nemesis: a mask takes its place among sprites and dots */
	start();
	row_of(12, 4);
	put(SPRITES + 8 * 2 + 6, 0);
	draw(0);
	check("10.19 all behind the mask are hidden", all(64, 320, 0), 1);
	check("10.19 and all cells were used", md.vdp.masked, 1);
	group("sprites with X = 0");
}

/* 10.21 */
static void display_off(void)
{
	start();
	fill(A, 1);
	sprite(0, 128 + 30, 128, 1, 4, 2, 1);
	sprite(1, 128 + 34, 128, 1, 4, 2, 0);
	for (unsigned blind = 0; blind < 2; blind++) {
		md_blind = (uint8_t)blind;
		md.vdp.hit = 0;
		md.vdp.reg[1] = 0x04;
		draw(9);
		draw(10);
		md.vdp.reg[1] = 0x44;
		draw(11);
		check("10.21 the first line that is shown again has no sprites", blind || all(0, 320, 1), 1);
		check("10.21 and none meet in it", md.vdp.hit, 0);
		draw(12);
		check("10.21 the second has them", blind || (all(0, 30, 1) && all(30, 42, 3) && all(42, 320, 1)), 1);
		check("10.21 and they meet", md.vdp.hit, 1);
	}
	md_blind = 0;
	md.vdp.reg[1] = 0x04;
	draw(223);
	md.vdp.reg[1] = 0x44;
	draw(0);
	check("10.22 the line before line 0 is a line, too", all(30, 42, 2), 1);
	/* 10.19 by the line before: a dark line in between, and the first one behind it, forget it */
	full_line(10, 4, 1, 30);
	sprite(30, 0, 128 + 11, 1, 1, 1, 31);
	sprite(31, 128 + 30, 128 + 11, 1, 1, 3, 0);
	draw(7);
	check("10.19 a full line", md.vdp.masked, 1);
	md.vdp.reg[1] = 0x04;
	draw(9);
	md.vdp.reg[1] = 0x44;
	draw(10);
	check("10.21 nothing is fetched for it", md.vdp.masked, 0);
	draw(11);
	check("10.21 a dark line, and nothing is hidden any more", all(30, 38, 3), 1);
	group("sprites after the display was off");
}

static void meeting(void)
{
	start();
	sprite(0, 128 + 10, 128, 1, 1, 1, 1);
	sprite(1, 128 + 18, 128, 1, 1, 2, 0);
	draw(0);
	check("5.1 C: beside each other", md.vdp.hit, 0);
	put(SPRITES + 8 + 6, 128 + 17);
	draw(0);
	check("5.1 C: one dot", md.vdp.hit, 1);
	draw(100);
	check("5.1 C: it stays", md.vdp.hit, 1);
	md.vdp.hit = 0;
	put(SPRITES + 8 + 4, 0);
	draw(0);
	check("5.1 C: code 0 does not count", md.vdp.hit, 0);
	put(SPRITES + 8 + 4, 2);
	fill(A, HIGH | 5);
	draw(0);
	check("5.1 C: also behind a plane", md.vdp.hit, 1);
	/* outside: open */
	for (unsigned k = 0; k < 4; k++) {
		static const uint16_t x[4] = { 128 - 9, 128 + 319, 128 - 8, 128 + 320 };

		md.vdp.hit = 0;
		put(SPRITES + 6, x[k]);
		put(SPRITES + 8 + 6, x[k] + (k & 1 ? 1 : -1));
		draw(0);
		check("open: C outside the picture", md.vdp.hit, 0);
		put(SPRITES + 8 + 6, x[k]);
		draw(0);
		check("5.1 C: at the edge", md.vdp.hit, k == 1);
	}
	h32();
	put(SPRITES + 6, 128 + 256);
	put(SPRITES + 8 + 6, 128 + 256);
	draw(0);
	check("open: C behind the edge of H32", md.vdp.hit, 0);
	put(SPRITES + 6, 128 + 255);
	put(SPRITES + 8 + 6, 128 + 255);
	draw(0);
	check("5.1 C: at the edge of H32", md.vdp.hit, 1);
	/* hidden ones: open */
	start();
	sprite(0, 1, 128, 1, 1, 1, 1);
	sprite(1, 0, 128, 1, 1, 1, 2);
	sprite(2, 128, 128, 1, 1, 1, 3);
	sprite(3, 128, 128, 1, 1, 1, 0);
	draw(0);
	check("open: C of hidden sprites", md.vdp.hit, 0);
	/* 10.10 */
	start();
	sprite(0, 128, 128, 1, 1, 1, 1);
	sprite(1, 128, 128, 1, 1, 2 | HIGH, 0);
	draw(0);
	check("10.10 the first wins, also with the lower priority", at(0), 1);
	fill(A, 3 | HIGH);
	draw(0);
	check("10.10 and then a plane hides both", at(0), 3);
	/* nobody looks */
	start();
	row_of(21, 2);
	put(SPRITES + 8 + 6, 128);
	memset(md_picture, 0xff, sizeof(md_picture));
	md_blind = 1;
	draw(0);
	check("blind: too many", md.vdp.over, 1);
	check("blind: C", md.vdp.hit, 1);
	check("blind: masked", md.vdp.masked, 1);
	check("blind: nothing is drawn",
	      all(0, 1, -1) && md_picture[0][0] == 0xffff && md_picture[0][319] == 0xffff, 1);
	md.vdp.reg[1] = 4;
	draw(0);
	check("blind: nothing is drawn, display off", md_picture[0][0] == 0xffff && md_picture[0][319] == 0xffff, 1);
	group("sprites that meet; nobody looks");
}

/* ---- who wins, and how bright ---- */

/* what one dot must look like.  -1 as code: nothing there.  Table of 11.6, order of 11.1 */
typedef struct { int index, light; } seen_t;	/* light: 0 shadow, 1 normal, 2 highlight */
static seen_t winner(unsigned s, unsigned s_high, unsigned a, unsigned a_high, unsigned b, unsigned b_high, int shading)
{
	unsigned back = md.vdp.reg[7] & 0x3f, both_low = !a_high && !b_high;
	seen_t r;
	int s_wins = s % 16 && (s_high || !((a % 16 && a_high) || (b % 16 && b_high)));

	/* what is seen without sprites: A high, B high, A low, B low */
	r.index = (int)(a % 16 && a_high ? a : b % 16 && b_high ? b : a % 16 ? a : b % 16 ? b : back);
	r.light = both_low ? 0 : 1;
	if (!shading) {
		if (s_wins)
			r.index = (int)s;
		r.light = 1;
	} else if (s_wins && s == 63)
		r.light = 0;
	else if (s_wins && s == 62)
		r.light = both_low ? 1 : 2;
	else if (s_wins) {
		r.index = (int)s;
		r.light = s % 16 == 14 || s_high || !both_low;
	}
	return r;
}
/* the fifteen steps of 11.7 */
static unsigned step(unsigned c, int light) { return light == 1 ? 2 * c : light ? c + 7 : c; }
static unsigned shown(seen_t w)
{
	unsigned c = md.vdp.cram[w.index], r = c >> 1 & 7, g = c >> 5 & 7, b = c >> 9 & 7;

	if (!(md.vdp.reg[0] & 4))
		r &= 1, g &= 1, b &= 1;
	return step(r, w.light) | step(g, w.light) << 4 | step(b, w.light) << 8;
}
static void layers(void)
{
	static const uint8_t code[] = { 0, 5, 14, 15, 30, 31, 46, 47, 48, 53, 61, 62, 63 };

	for (int shading = 0; shading < 2; shading++)
		for (unsigned i = 0; i < sizeof(code); i++)
			for (unsigned k = 0; k < 32; k++) {
				unsigned a = k & 1 ? 0x11 : 0x20, b = k & 2 ? 0x22 : 0x30;	/* or transparent */
				unsigned sh = k >> 2 & 1, ah = k >> 3 & 1, bh = k >> 4 & 1, s = code[i];

				start();
				md.vdp.reg[7] = 0x3b;
				md.vdp.reg[12] = (uint8_t)(0x81 | shading << 3);
				fill(A, a % 16 | PAL(a / 16) | ah << 15);
				fill(B, b % 16 | PAL(b / 16) | bh << 15);
				sprite(0, 128, 128, 1, 1, s % 16 | PAL(s / 16) | sh << 15, 0);
				draw(0);
				check(shading ? "11.6 shadow and highlight" : "11.1 who is in front", md_picture[0][3],
				      shown(winner(s, sh, a, ah, b, bh, shading)));
				check("beside the sprite", md_picture[0][8],
				      shown(winner(0, 0, a, ah, b, bh, shading)));
			}
	/* some of them written out */
	start();
	md.vdp.reg[12] |= 8;
	for (unsigned i = 0; i < 64; i++)
		md.vdp.cram[i] = i == 5 ? 0x222 : i == 0 ? 0x444 : 0xeee;	/* c = 1, 2, 7 */
	fill(A, 5);
	sprite(0, 128, 128, 1, 1, PAL(3) | 14, 1);
	sprite(1, 136, 128, 1, 1, PAL(3) | 15, 2);
	sprite(2, 144, 128, 1, 1, PAL(1) | 14, 3);
	sprite(3, 152, 128, 1, 1, PAL(1) | 13, 4);
	sprite(4, 160, 128, 1, 1, PAL(1) | 13 | HIGH, 0);
	draw(0);
	check("11.6 code 14 on shadow: normal", md_picture[0][0], 0x222);
	check("11.6 code 15 on shadow: shadow", md_picture[0][8], 0x111);
	check("11.6 14 of palette 1, all low: normal", md_picture[0][16], 0xeee);
	check("11.6 a sprite, all low: shadow", md_picture[0][24], 0x777);
	check("11.6 a sprite with priority: normal", md_picture[0][32], 0xeee);
	check("11.6 no sprite, all low: shadow", md_picture[0][40], 0x111);
	fill(A, 0);
	fill(B, HIGH);
	draw(0);
	check("11.6 code 14: the backdrop, too", md_picture[0][0], 0x999);
	check("11.6 code 15: the backdrop, too", md_picture[0][8], 0x222);
	check("11.6 a sprite, B transparent but high: normal", md_picture[0][24], 0xeee);
	fill(B, HIGH | 5);
	draw(0);
	check("11.6 hidden behind a plane, 14 does nothing", md_picture[0][0], 0x222);
	check("11.6 hidden behind a plane, 15 does nothing", md_picture[0][8], 0x222);
	/* the left column is border: no shadow (11.8, open) */
	fill(B, 5);
	md.vdp.reg[0] |= 0x20;
	draw(0);
	check("open: blanked left column with shadow on", md_picture[0][7], 0x444);
	check("beside it", md_picture[0][8], 0x111);
	group("who wins, shadow and highlight");
}

static void interlace(void)
{
	unsigned bad = 0;

	start();
	solid(1, 0);					/* cell 0 is patterns 0 and 1 */
	md.vdp.reg[12] = 0x81 | 6;
	for (unsigned i = 0; i < 40; i++)
		rough(40 + i);
	fill(A, 0);
	put(A + 2 * 3, 21);				/* cell of 8 x 16: patterns 42 and 43 */
	put(A + 2 * (2 * 64 + 3), 22 | UPSIDE | MIRROR);	/* 44 and 45 */
	put(A + 2 * (31 * 64 + 3), 23);
	for (unsigned y = 0; y < 8; y++)
		for (unsigned field = 0; field < 2; field++) {
			md.vdp.field = (uint8_t)field;
			draw(y);
			for (unsigned c = 0; c < 8; c++)
				bad += at(24 + c) != (int)rough_dot(42, 2 * y + field, c);
			draw(16 + y);
			for (unsigned c = 0; c < 8; c++)
				bad += at(24 + c) != (int)rough_dot(44, 15 - 2 * y - field, 7 - c);
		}
	check("12.2, 12.4, 12.5 cells of a plane", bad, 0);
	md.vdp.field = 1;
	md.vdp.vsram[0] = 31 * 16 + 4;
	draw(3);
	check("12.3 vertical scroll in double lines", at(24), (int)rough_dot(46, 11, 0));
	md.vdp.reg[16] = 0x11;
	put(A + 2 * (63 * 64 + 3), 24);
	md.vdp.vsram[0] = 0xf800 | (63 * 16);
	draw(3);
	check("8.7 11 bits of vertical scroll", at(24), (int)rough_dot(48, 7, 0));
	md.vdp.vsram[0] = 0;
	put(A + 2 * 3, 0x400 | 21);
	draw(3);
	check("12.5 the top bit of the number falls out", at(24), (int)rough_dot(42, 7, 0));

	/* sprites: Y from 256, 10 bits, twice as high */
	md.vdp.reg[2] = B >> 10;
	bad = 0;
	for (unsigned k = 0; k < 4; k++) {
		sprite(0, 128 + 50, 0xfc00 | (256 + 101), 2, 3, 21 | k << 11, 0);
		for (unsigned y = 48; y < 78; y++)
			for (unsigned field = 0; field < 2; field++) {
				md.vdp.field = (uint8_t)field;
				draw(y);
				for (unsigned dx = 0; dx < 16; dx++) {
					unsigned dy = 2 * y + field - 101, in = dy < 48;
					unsigned c = k & 1 ? 15 - dx : dx, r = k & 2 ? 47 - dy : dy;

					bad += at(50 + dx) != (!in ? 0 :
						(int)rough_dot(2 * (21 + c / 8 * 3 + r / 16), r % 16, c % 8));
				}
			}
	}
	check("10.2, 12.2, 12.3 sprites", bad, 0);
	sprite(0, 128 + 50, 256 + 512, 1, 1, 21, 0);
	draw(0);
	check("12.3 Y has 10 bits", at(50), 0);

	/* what goes by lines of the field */
	start();
	md.vdp.reg[12] = 0x81 | 6;
	md.vdp.reg[11] = 3;
	md.vdp.field = 1;
	for (unsigned r = 0; r < 32; r++)
		put(A + 128 * r, 1);			/* patterns 2 and 3 */
	md.vdp.scroll[0] = 9;
	draw(20);
	check("12.6 horizontal scroll in single dots", at(9), 3);
	md.vdp.scroll[0] = 0;
	md.vdp.reg[18] = 0x80 | 3;
	put(WINDOW + 128 * 3, 5);
	rough(10), rough(11);
	draw(23);
	check("12.6 the window begins at line 24", at(0), 3);
	draw(24);
	check("12.6 the window begins at line 24", at(2), (int)rough_dot(10, 1, 2));
	draw(26);
	check("12.6 the window: row 3, line 5 of 16", at(2), (int)rough_dot(10, 5, 2));

	/* 12.1, and bits 1 0: open */
	for (unsigned mode = 1; mode < 3; mode++) {
		start();
		rough(20);
		put(A, 20);
		md.vdp.reg[12] = (uint8_t)(0x81 | mode << 1);
		md.vdp.field = 1;
		draw(3);
		check(mode == 1 ? "12.1 mode 1: as without interlace" : "open: LSM 1 0: as without interlace", at(4),
		      (int)rough_dot(20, 3, 4));
	}
	group("interlace");
}

/* ---------------------------------------------------------------- the second formulation: each dot asks */

/* VRAM as bytes, as the 68000 counts them */
static unsigned byte_at(uint32_t a) { return md.vram[(a & 0xffff) / 2] >> (a & 1 ? 0 : 8) & 0xff; }
static unsigned word_at(uint32_t a) { return byte_at(a) << 8 | byte_at(a + 1); }
/* 8.4: two dots in a byte, the left one in the high half */
static unsigned dot_at(uint32_t pattern, unsigned r, unsigned c)
{
	return byte_at(pattern + 4 * r + c / 2) >> (c % 2 ? 0 : 4) & 15;
}
static int is_h40(void) { return md.vdp.reg[12] % 2; }
static int is_double(void) { return (md.vdp.reg[12] >> 1) % 4 == 3; }
static unsigned remainder_of(int a, int n) { return (unsigned)((a % n + n) % n); }

/* dots: palette * 16 + code; high: the priority */
typedef struct { unsigned dots, high; } layer_t;
static layer_t entry_dot(unsigned entry, unsigned r, unsigned c)
{
	unsigned h = is_double() ? 16 : 8;
	layer_t l = { 0, entry >> 15 };

	if (entry & UPSIDE)
		r = h - 1 - r;
	if (entry & MIRROR)
		c = 7 - c;
	l.dots = (entry >> 13) % 4 * 16 + dot_at((entry & 0x7ff) * 4 * h, r, c);
	return l;
}
static layer_t plane_dot(int is_b, int x, int line)
{
	static const int cells[4] = { 32, 64, 32, 128 };
	const uint8_t *reg = md.vdp.reg;
	int h = is_double() ? 16 : 8, l = is_double() ? 2 * line + md.vdp.field : line;
	int columns = cells[reg[16] % 4], rows = cells[(reg[16] >> 4) % 4];
	uint32_t table = is_b ? (uint32_t)(reg[4] % 8) * 0x2000 : (uint32_t)((reg[2] >> 3) % 8) * 0x2000;
	int sx = md.vdp.scroll[is_b] % 1024, sy;
	unsigned px, py;

	if (!(reg[11] & 4))
		sy = md.vdp.vsram[is_b];
	else if (x < sx % 16)					/* column -1 */
		sy = is_h40() ? md.vdp.vsram[38] & md.vdp.vsram[39] : 0;
	else
		sy = md.vdp.vsram[(x - sx % 16) / 16 * 2 + is_b];
	px = remainder_of(x - sx, 8 * columns);
	py = remainder_of(l + sy, h * rows);
	return entry_dot(word_at(table + 2 * (py / (unsigned)h * (unsigned)columns + px / 8) % 0x2000),
			 py % (unsigned)h, px % 8);
}
static layer_t a_or_window(int x, int line)
{
	const uint8_t *reg = md.vdp.reg;
	int across = reg[17] % 32 * 16, down = reg[18] % 32 * 8;
	int by_x = reg[17] & 0x80 ? x >= across : x < across, by_y = reg[18] & 0x80 ? line >= down : line < down;
	uint32_t table = (uint32_t)(reg[3] >> 1) % 32 * 0x800, cell;
	int l = is_double() ? 2 * line + md.vdp.field : line, h = is_double() ? 16 : 8;

	if (!by_x && !by_y)
		return plane_dot(0, x, line);
	if (is_h40())
		table = table / 0x1000 * 0x1000;
	cell = (uint32_t)(line / 8 * (is_h40() ? 64 : 32) + x / 8);
	return entry_dot(word_at(table + 2 * cell), (unsigned)(l % h), (unsigned)x % 8);
}

/* the sprites of a line, as the chip has them after its second step */
typedef struct { int x, w, h, cells, dy, hidden; unsigned entry; } found_t;
static found_t list[20];
static int listed;
static int ref_over, ref_hit, ref_masked;
enum { OVER, HIT, ALL_USED, HIDES, HIDES_BY_LINE_BEFORE, CUT, CUT_MIRRORED, CIRCLE, LINK_OUT, PART_OF_A, WINDOW_ALL,
	COLUMN, DOUBLE, SPECIAL, OFF, OTHER_WIDTH, FIRST, RARE };
static unsigned came[RARE];			/* how often the rare things came up */

static void find_sprites(int line)
{
	int many = is_h40() ? 80 : 64, places = is_h40() ? 20 : 16, room = is_h40() ? 40 : 32;
	int cell = is_double() ? 16 : 8, l = is_double() ? 2 * line + md.vdp.field + 256 : line + 128;
	uint32_t table = (uint32_t)(md.vdp.reg[5] % 128) * 0x200;
	int s = 0, last = -1, found[21], n = 0, steps;

	if (is_h40())
		table = table / 0x400 * 0x400;
	listed = 0;
	ref_over = 0;
	for (steps = 0; steps < many; steps++) {
		int y = md.vdp.sat[s][0] % (is_double() ? 1024 : 512), h = (md.vdp.sat[s][1] >> 8) % 4 + 1;

		if (y <= l && l < y + cell * h)
			found[n++] = s;
		if (n > places) {
			ref_over = 1;
			n--;
			break;
		}
		s = md.vdp.sat[s][1] % 128;
		if (s == 0 || s >= many) {
			came[LINK_OUT] += s != 0;
			break;
		}
	}
	came[CIRCLE] += steps == many;
	/* 10.17, 10.19 */
	for (int i = 0; i < n && room > 0; i++) {
		found_t *f = &list[listed++];

		s = found[i];
		f->w = (md.vdp.sat[s][1] >> 10) % 4 + 1;
		f->h = (md.vdp.sat[s][1] >> 8) % 4 + 1;
		f->dy = l - md.vdp.sat[s][0] % (is_double() ? 1024 : 512);
		f->entry = word_at(table + 8 * (uint32_t)s + 4);
		f->x = (int)word_at(table + 8 * (uint32_t)s + 6) % 512;
		f->cells = f->w < room ? f->w : room;
		room -= f->cells;
		came[CUT] += f->cells < f->w;
		came[CUT_MIRRORED] += f->cells < f->w && (f->entry & MIRROR);
		if (i && list[i - 1].hidden)
			f->hidden = 1;
		else if (f->x)
			f->hidden = 0;
		else {
			f->hidden = i ? list[i - 1].x != 0 : ref_masked;
			came[i ? HIDES : HIDES_BY_LINE_BEFORE] += f->hidden != 0;
		}
		last = f->x;
	}
	ref_masked = room == 0 && last > 0;
	came[ALL_USED] += ref_masked != 0;
	came[OVER] += ref_over != 0;
}
/* the first of them with a dot at x wins */
static layer_t sprite_dot(int x)
{
	layer_t l = { 0, 0 };

	for (int i = 0; i < listed; i++) {
		const found_t *f = &list[i];
		int cell = is_double() ? 16 : 8, dx = x + 128 - f->x, dy = f->dy;
		unsigned code, pattern;

		if (f->hidden || dx < 0 || dx >= 8 * f->cells)
			continue;
		if (f->entry & MIRROR)
			dx = 8 * f->w - 1 - dx;
		if (f->entry & UPSIDE)
			dy = cell * f->h - 1 - dy;
		pattern = f->entry % 2048 + (unsigned)(dx / 8 * f->h + dy / cell);
		code = dot_at(pattern * 4 * (unsigned)cell, (unsigned)(dy % cell), (unsigned)dx % 8);
		if (!code)
			continue;
		if (l.dots) {
			ref_hit = 1;
			break;
		}
		l.dots = (f->entry >> 13) % 4 * 16 + code;
		l.high = f->entry >> 15 & 1;
	}
	return l;
}
static unsigned dot_of_picture(int x, int line)
{
	seen_t back = { md.vdp.reg[7] % 64, 1 };
	layer_t s = sprite_dot(x), a, b;		/* first: sprites meet also under a blanked column */

	if (md.vdp.reg[0] & 0x20 && x < 8)
		return shown(back);
	a = a_or_window(x, line);
	b = plane_dot(1, x, line);
	came[SPECIAL] += (md.vdp.reg[12] & 8) && (s.dots == 62 || s.dots == 63);
	return shown(winner(s.dots, s.high, a.dots, a.high, b.dots, b.high, md.vdp.reg[12] & 8));
}

/* ---------------------------------------------------------------- random settings and memories */

static unsigned word(void) { return rnd() >> 8 & 0xffff; }
static void random_memory(int line)
{
	unsigned holes = below(4), n = 0, base;
	uint8_t *reg = md.vdp.reg;

	for (unsigned i = 0; i < 24; i++)
		reg[i] = (uint8_t)word();
	reg[0] = (uint8_t)(word() & ~0x24u) | (below(16) ? 4 : 0) | (below(8) ? 0 : 0x20);
	reg[1] = (uint8_t)(word() & ~0x40u) | (below(32) ? 0x40 : 0);
	reg[17] = below(2) ? 0 : (uint8_t)word();
	reg[18] = below(2) ? 0 : (uint8_t)word();
	if (below(4))
		reg[12] &= 0xf9;			/* most without interlace */
	md.vdp.field = (uint8_t)below(2);
	md.vdp.masked = (uint8_t)below(3);
	md_width = (reg[12] & 1) == (below(16) != 0) ? 320 : 256;
	for (unsigned i = 0; i < 0x8000; i++) {
		unsigned v = word();

		for (unsigned k = 0; k < holes; k++) {	/* transparent dots */
			unsigned m = word() & word();

			v &= ~((m & 0x1111) * 15);
		}
		md.vram[i] = (uint16_t)v;
	}
	for (unsigned i = 0; i < 64; i++) {
		md.vdp.cram[i] = (uint16_t)word();
		md.vdp.vsram[i] = (uint16_t)word();
	}
	/* sprites: most of them about here, some beside the picture, some at 0; some lists with a shape of their own */
	base = (reg[5] & (reg[12] & 1 ? 0x7eu : 0x7fu)) << 8;
	for (unsigned way = below(8), near = 8 + below(300), wide = below(3), zero = 1 + below(20); n < 80; n++) {
		int twice = (reg[12] & 6) == 6, y = twice ? 2 * line + 256 : line + 128;
		unsigned link = way == 7 ? word() : way == 6 && !below(12) ? word() : n + 1 == 80 ? 0 : n + 1,
			x = word();

		y -= (int)below(near) - (int)below(near / 4 + 1);
		md.vdp.sat[n][0] = (uint16_t)((word() & (twice ? 0xfc00 : 0xfe00)) |
					      ((unsigned)y & (twice ? 0x3ff : 0x1ff)));
		md.vdp.sat[n][1] = (uint16_t)((word() & 0xff80) | (link & 0x7f) | (wide == 2 ? 0x0c00 : 0));
		if (wide == 1)
			md.vdp.sat[n][1] &= 0xf3ff;
		if (below(4))
			x = (x & 0xfe00) | (128 + below(320));
		if (!below(zero))
			x &= 0xfe00;
		if (base + 4 * n + 3 > 0x7fff)
			continue;
		md.vram[base + 4 * n] = way == 5 ? (uint16_t)word() : md.vdp.sat[n][0];
		md.vram[base + 4 * n + 1] = way == 5 ? (uint16_t)word() : md.vdp.sat[n][1];
		md.vram[base + 4 * n + 3] = (uint16_t)x;
		if (!below(3))				/* those that shade */
			md.vram[base + 4 * n + 2] |= 0x6000;
	}
}
/* one line of both, dot for dot */
static int same_line(int line)
{
	static uint16_t old[320];
	static md_t before;
	uint16_t *now = md_picture[line];
	int was_dark, w = is_h40() ? 320 : 256, bad = 0, on = md.vdp.reg[1] >> 6 & 1;
	int blind = !below(8);

	if (!line)
		md.vdp.masked = 0;			/* open: line 0 begins free */
	was_dark = md.vdp.masked & 2;			/* 10.21: no sprites */
	ref_masked = md.vdp.masked & 1;
	ref_hit = 0;
	md_blind = (uint8_t)blind;
	if (below(8))					/* vdp.c reads them for each line */
		md.vdp.scroll[0] = (uint16_t)word(), md.vdp.scroll[1] = (uint16_t)word();
	for (int x = 0; x < 320; x++)
		now[x] = old[x] = (uint16_t)word();
	md.vdp.over = md.vdp.hit = 0;
	if (!below(64)) {
		memcpy(&before, &md, sizeof(md));
		picture_line((unsigned)line);
		before.vdp.over = md.vdp.over, before.vdp.hit = md.vdp.hit, before.vdp.masked = md.vdp.masked;
		bad += memcmp(&before, &md, sizeof(md)) != 0;	/* nothing else changes */
	} else
		picture_line((unsigned)line);
	listed = 0;
	ref_over = 0;
	if (!on)
		ref_masked = 2;
	else if (was_dark)
		ref_masked = 0;
	else
		find_sprites(line);
	came[FIRST] += on && was_dark;
	for (int x = 0; x < 320; x++) {
		seen_t back = { md.vdp.reg[7] % 64, 1 };
		unsigned want = x < w && on ? dot_of_picture(x, line) : shown(back);

		bad += now[x] != (blind || x >= md_width ? old[x] : want);
	}
	came[HIT] += ref_hit != 0;
	came[OFF] += !on;
	came[DOUBLE] += is_double();
	came[OTHER_WIDTH] += md_width != w;
	came[COLUMN] += (md.vdp.reg[11] & 4) != 0;
	came[WINDOW_ALL] += (md.vdp.reg[18] & 0x80 ? line >= md.vdp.reg[18] % 32 * 8 : line < md.vdp.reg[18] % 32 * 8);
	came[PART_OF_A] += md.vdp.reg[17] % 32 * 16 < w && md.vdp.reg[17] % 32;
	bad += md.vdp.over != ref_over || md.vdp.hit != ref_hit || md.vdp.masked != ref_masked;
	return bad;
}
static void random_lines(unsigned lines)
{
	static const char *const name[RARE] = { "too many sprites", "two on one dot", "all cells used", "X = 0 hides",
		"X = 0 hides, by the line before", "cut by the limit", "cut, mirrored", "80 or 64 looked at",
		"link out of the table",
		"window beside plane A", "window over the whole line", "vertical scroll by 2 cells", "interlace mode 2",
		"dots that shade", "display off", "width changed", "the first line after it" };
	unsigned wrong = 0;

	for (unsigned done = 0; done < lines; ) {
		uint32_t from = seed;
		int line = below(8) ? (int)below(240) : 0;

		random_memory(line);
		for (unsigned k = 0; k < 6 && done < lines && line < 240; k++, line++, done++) {
			int bad = same_line(line);

			if (bad && wrong++ < 6)
				printf("  seed %u line %d: %d dots differ; regs 0 1: %02x %02x, 11 12: %02x %02x, "
				       "16-18: %02x %02x %02x, over %d %d hit %d %d masked %d %d\n", from, line, bad,
				       md.vdp.reg[0], md.vdp.reg[1], md.vdp.reg[11], md.vdp.reg[12], md.vdp.reg[16],
				       md.vdp.reg[17], md.vdp.reg[18], md.vdp.over, ref_over, md.vdp.hit, ref_hit,
				       md.vdp.masked, ref_masked);
			if (!below(4))				/* something changes in the middle of the picture */
				md.vdp.reg[below(24)] ^= (uint8_t)(1 << below(8));
		}
	}
	md_blind = 0;
	check("random lines", wrong, 0);
	checks += lines - 1;
	failed += wrong ? wrong - 1 : 0;
	printf("%-38s %7u lines, %u wrong\n", "random lines, two ways", lines, wrong);
	group_checks = group_failed = 0;
	if (lines >= 20000)
		for (unsigned i = 0; i < RARE; i++) {
			check(name[i], came[i] >= 50, 1);
			printf("  %-34s %u\n", name[i], came[i]);
		}
	group("rare things that came up");
}

/* ---------------------------------------------------------------- how long it takes, to be told only */

static void how_long(void)
{
	static const struct { const char *name; uint8_t reg12, reg11, blind; } way[] = {
		{ "H40", 0x81, 3, 0 }, { "H40, shadow, 2 cells", 0x89, 7, 0 }, { "H32", 0x00, 3, 0 },
		{ "H40, blind", 0x81, 3, 1 },
	};

	for (unsigned k = 0; k < sizeof(way) / sizeof(*way); k++) {
		clock_t t;
		unsigned n = 500;

		seed = 12345;
		random_memory(100);
		md.vdp.reg[0] = 4;
		md.vdp.reg[1] = 0x44;
		md.vdp.reg[12] = way[k].reg12;
		md.vdp.reg[11] = way[k].reg11;
		md.vdp.reg[17] = 0x05;
		md.vdp.reg[18] = 0x04;
		for (unsigned i = 0; i < 80; i++) {		/* 80 sprites all over the picture */
			md.vdp.sat[i][0] = (uint16_t)(128 + below(224));
			md.vdp.sat[i][1] = (uint16_t)((word() & 0xf00) | (i + 1) % 80);
		}
		md_blind = way[k].blind;
		md_width = way[k].reg12 & 1 ? 320 : 256;
		t = clock();
		for (unsigned i = 0; i < n; i++)
			for (unsigned y = 0; y < 224; y++)
				picture_line(y);
		t = clock() - t;
		printf("%-24s %.3f ms a picture of 224 lines\n", way[k].name, 1000.0 * (double)t / CLOCKS_PER_SEC / n);
	}
}

int main(int n, char **v)
{
	if (n > 1 && !strcmp(v[1], "time")) {
		how_long();
		return 0;
	}
	backdrop();
	colours();
	planes();
	scrolling();
	windows();
	sprites_alone();
	limits();
	masks();
	display_off();
	meeting();
	layers();
	interlace();
	random_lines(n > 1 ? (unsigned)strtoul(v[1], NULL, 0) : 200000);
	printf("%u checks, %u wrong\n", checks, failed);
	return failed != 0;
}
