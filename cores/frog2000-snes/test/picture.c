/* SPDX-License-Identifier: MIT
 *
 * test/picture.c: is the picture what the descriptions say?  Each check builds a small scene in the video memory,
 * draws a line and looks at single dots.  The numbers are those of Fullsnes ("SNES PPU ...") and of the pages
 * "Backgrounds", "Sprites", "Windows" and "Rendering the Screen" of the Super Famicom Development Wiki, not what
 * the program happened to give.
 *
 * Most scenes use a palette in which colour number i is the value i, so a dot tells which entry it came from.
 */
#include <stdio.h>
#include <stdlib.h>
#include "../machine.c"

static uint8_t rom[0x8000];
static int bad, checks;

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}
static void isf(long got, long want, const char *form, int a, int b, int c)
{
	char t[120];

	snprintf(t, sizeof(t), form, a, b, c);
	is(t, got, want);
}
static void P(unsigned reg, unsigned v) { ppu_write(reg, (uint8_t)v); }
static void P2(unsigned reg, unsigned v) { P(reg, v); P(reg, v >> 8); }
static void vw(unsigned a, unsigned v)
{
	sn.vram[(a & 0x7fff) * 2] = (uint8_t)v;
	sn.vram[(a & 0x7fff) * 2 + 1] = (uint8_t)(v >> 8);
}
static void colour(unsigned i, unsigned v)
{
	sn.cgram[i * 2] = (uint8_t)v;
	sn.cgram[i * 2 + 1] = (uint8_t)(v >> 8);
}

/* an empty scene: nothing on the screens, full brightness, sprites below the picture */
static void scene(unsigned mode)
{
	memset(rom, 0xea, sizeof(rom));
	memset(rom + 0x7fc0, ' ', 21);
	rom[0] = 0x78;
	rom[0x7fd5] = 0x20;
	rom[0x7fd7] = 5;
	rom[0x7ffc] = 0;
	rom[0x7ffd] = 0x80;
	if (cart_load(rom, sizeof(rom))) {
		printf("cart_load: no\n");
		exit(1);
	}
	snes_power();
	memset(sn.vram, 0, sizeof(sn.vram));
	memset(sn.oam, 0, sizeof(sn.oam));
	for (unsigned i = 0; i < 128; i++)
		sn.oam[i * 4 + 1] = 224;
	for (unsigned i = 0; i < 256; i++)
		colour(i, i);
	for (unsigned r = 0; r < 0x34; r++)
		if (r != 4 && r != 0x18 && r != 0x19 && r != 0x22)
			P2(r, 0);
	P(0x32, 0xe0);
	sn.field = 0;
	P(0x00, 15);
	P(0x05, mode);
}
static void to(int v, int h)		/* the processor waits until there */
{
	do
		cycle(6);
	while (sn.v != v || sn.h < h);
}
static unsigned at_line;
static void line(unsigned v)
{
	sn.v = (int16_t)v;
	ppu_line();
	at_line = v;
}
static long dot(unsigned x) { return snes_picture[(at_line - 1) * 2][x * 2 + 1]; }
static long half(unsigned x) { return snes_picture[(at_line - 1) * 2][x]; }

/* a tile: colour c(x, y) for its 64 dots; base and tile as the chip counts them */
static void tile(unsigned base, unsigned n, unsigned bits, unsigned (*c)(unsigned x, unsigned y))
{
	for (unsigned y = 0; y < 8; y++)
		for (unsigned p = 0; p < bits; p += 2) {
			unsigned v = 0;

			for (unsigned x = 0; x < 8; x++) {
				unsigned q = c(x, y) >> p;

				v |= (q & 1) << (7 - x) | (q >> 1 & 1) << (15 - x);
			}
			vw(base + n * bits * 4 + p * 4 + y, v);
		}
}
static unsigned one;
static unsigned full(unsigned x, unsigned y) { (void)x; (void)y; return one; }
static unsigned columns(unsigned x, unsigned y) { (void)y; return x + 1; }
static unsigned rows(unsigned x, unsigned y) { (void)x; return y + 1; }
static void solid(unsigned base, unsigned n, unsigned bits, unsigned c) { one = c; tile(base, n, bits, full); }
static void map(unsigned a, unsigned words, unsigned v)
{
	for (unsigned i = 0; i < words; i++)
		vw(a + i, v);
}

/* ---------------------------------------------------------------- backgrounds */

static const uint8_t bits_of[8][4] = { { 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 }, { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 } };

static void test_modes(void)
{
	for (int mode = 0; mode < 7; mode++)
		for (int n = 0; n < 4; n++) {
			unsigned bits = bits_of[mode][n], want = 0;

			scene((unsigned)mode);
			P(0x07 + (unsigned)n, 0x70);			/* map at 7000, tiles at 2000 */
			P(0x0b, 0x22);
			P(0x0c, 0x22);
			P(0x2c, 1u << n);
			for (unsigned b = 2; b <= 8 && bits; b *= 2)
				if (b == bits)
					solid(0x2000, 1, b, (1u << b) - 1);
			map(0x7000, 0x400, 1 | 5 << 10);
			if (bits)
				want = bits == 8 ? 255 : bits == 4 ? 5 * 16 + 15 : 5 * 4 + 3 + (mode ? 0 : (unsigned)n * 32);
			line(10);
			isf(dot(96), want, "mode %d, BG%d: number of colours and place in the palette", mode, n + 1, 0);
		}
	/* each bit of a colour has its place */
	for (int i = 0; i < 8; i++) {
		scene(3);
		P(0x07, 0x70);
		P(0x2c, 1);
		map(0x7000, 0x400, 1);
		vw(32 + (unsigned)(i / 2) * 8 + 3, i & 1 ? 0x2000 : 0x0020);
		line(3);
		isf(dot(2), 1 << i, "bit %d of a dot", i, 0, 0);
		is("and the dots beside it", dot(1) | dot(3), 0);
		line(4);
		is("and below it", dot(2), 0);
	}
	scene(0);			/* the first line that is seen is row 1 of the background */
	P(0x07, 0x70);
	P(0x2c, 1);
	map(0x7000, 0x400, 1);
	for (unsigned x = 0; x < 8; x++)
		vw(8 + x, x == 1 ? 0xffff : x == 2 ? 0x00ff : 0);
	line(1);
	is("line 1 shows row 1", dot(0), 3);
	P(0x0e, 0xff);
	P(0x0e, 0x03);
	line(2);
	is("line 2 with a scroll of -1 too", dot(0), 3);

	scene(3);			/* colours without a palette */
	P(0x07, 0x70);
	P(0x2c, 1);
	P(0x30, 1);
	solid(0, 1, 8, 0xe5);		/* BB GGG RRR = 11 100 101 */
	map(0x7000, 0x400, 1 | 5 << 10);	/* bgr = 101 */
	line(1);
	is("direct colour: blue 11 1 00, green 100 0 0, red 101 1 0", dot(0), 0x1c << 10 | 0x10 << 5 | 0x16);
}

static void test_maps(void)
{
	/* which of the four parts is seen at (0,0), (256,0), (0,256), (256,256) */
	static const uint8_t part[4][4] = { { 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 0, 1, 1 }, { 0, 1, 2, 3 } };

	for (int size = 0; size < 4; size++)
		for (int at = 0; at < 4; at++) {
			scene(1);
			P(0x07, 0x40 | (unsigned)size);
			P(0x2c, 1);
			for (unsigned i = 0; i < 4; i++) {
				solid(0, i + 1, 4, i + 1);
				map(0x4000 + i * 0x400, 0x400, i + 1);
			}
			P2(0x0d, at & 1 ? 256 : 0);
			P2(0x0e, at & 2 ? 256 : 0);
			line(1);
			isf(dot(0), part[size][at] + 1, "map of size %d, part %d", size, at, 0);
			isf(dot(255), part[size][at] + 1, "map of size %d, part %d, last dot", size, at, 0);
		}
	scene(1);			/* the end of the background comes round again */
	P(0x07, 0x40);
	P(0x2c, 1);
	solid(0, 1, 4, 7);
	vw(0x4000 + 31, 1);
	P2(0x0d, 0x3fd);
	line(1);
	is("scroll 3FD: three dots of the last tile", dot(2), 7);
	is("and then the first", dot(3), 0);

	scene(1);			/* 16 x 16 */
	P(0x05, 0x11);
	P(0x07, 0x40);
	P(0x2c, 1);
	solid(0, 0x25, 4, 1); solid(0, 0x26, 4, 2); solid(0, 0x35, 4, 3); solid(0, 0x36, 4, 4);
	vw(0x4000, 0x25);
	vw(0x4001, 0x4025);
	vw(0x4002, 0x8025);
	for (int y = 0; y < 2; y++) {
		line(y ? 9 : 1);
		is("big tile, left", dot(0), y ? 3 : 1);
		is("big tile, right", dot(8), y ? 4 : 2);
		is("turned from left to right", dot(16), y ? 4 : 2);
		is("turned upside down", dot(32), y ? 1 : 3);
	}
	scene(1);			/* 8 x 8, both ways */
	P(0x07, 0x40);
	P(0x2c, 1);
	tile(0, 1, 4, columns);
	tile(0, 2, 4, rows);
	vw(0x4000, 1); vw(0x4001, 0x4001); vw(0x4002, 2); vw(0x4003, 0x8002);
	line(2);
	is("dot 2 of a tile", dot(2), 3);
	is("turned: dot 2 is the sixth", dot(10), 6);
	is("row 2 of a tile", dot(16), 3);
	is("turned: row 2 is the sixth", dot(24), 6);
}

#define OBJ_LAYER 4
/* the chart "Background Priority" of Fullsnes, from the front to the back: layer (4: sprites) and priority */
static const char *chart[9] = {
	"S3 11 21 S2 10 20 S1 31 41 S0 30 40",
	"S3 11 21 S2 10 20 S1 31 S0 30",
	"S3 11 S2 21 S1 10 S0 20",
	"S3 11 S2 21 S1 10 S0 20",
	"S3 11 S2 21 S1 10 S0 20",
	"S3 11 S2 21 S1 10 S0 20",
	"S3 11 S2 S1 10 S0",
	"S3 S2 21 S1 10 S0 20",
	"31 S3 11 21 S2 10 20 S1 S0 30",		/* mode 1 with bit 3 of 2105 */
};
static void sprite(unsigned k, int x, unsigned y, unsigned n, unsigned at, unsigned more)
{
	sn.oam[k * 4] = (uint8_t)x;
	sn.oam[k * 4 + 1] = (uint8_t)y;
	sn.oam[k * 4 + 2] = (uint8_t)n;
	sn.oam[k * 4 + 3] = (uint8_t)at;
	sn.oam[512 + k / 4] &= (uint8_t)~(3 << (k & 3) * 2);
	sn.oam[512 + k / 4] |= (uint8_t)(((x < 0 || x > 255) | more << 1) << (k & 3) * 2);
}
static long layer_colour(unsigned mode, int layer, int prio)
{
	if (layer == OBJ_LAYER)
		return 128 + 9;
	if (mode == 7)
		return layer == 0 ? 2 | (prio ? 128 : 0) : 2;
	return mode ? layer + 1 : layer * 32 + layer % 3 + 1;
}
static void put_layer(unsigned mode, int layer, int prio)
{
	if (layer == OBJ_LAYER)
		sprite(0, 0, 0, 1, (unsigned)prio << 4, 0);
	else if (mode != 7)
		map(0x4000 + (unsigned)layer * 0x400, 0x400, 1u | (unsigned)prio << 13);
}
static void test_order(void)
{
	for (int c = 0; c < 9; c++) {
		unsigned mode = c == 8 ? 1 : (unsigned)c;

		for (const char *a = chart[c]; *a; a += a[2] ? 3 : 2)
			for (const char *b = a; *b; b += b[2] ? 3 : 2) {
				int la = *a == 'S' ? OBJ_LAYER : *a - '1', lb = *b == 'S' ? OBJ_LAYER : *b - '1';

				if (la == lb)
					continue;
				scene(mode);
				if (c == 8)
					P(0x05, 0x09);
				for (unsigned n = 0; n < 4; n++) {
					P(0x07 + n, 0x40 + n * 4);
					if (mode != 7 && bits_of[mode][n])
						solid(n * 0x1000, 1, bits_of[mode][n], mode ? n + 1 : n % 3 + 1);
				}
				P(0x0b, 0x10);
				P(0x0c, 0x32);
				P(0x01, 3);		/* sprites: 8 x 8, at 6000 */
				solid(0x6000, 1, 4, 9);
				if (mode == 7) {	/* all of the map is tile 0; the highest bit is the priority for BG2 */
					int second = la == 1 ? a[1] - '0' : lb == 1 ? b[1] - '0' : 0;

					P2(0x1b, 0x100);
					P2(0x1e, 0x100);
					P(0x33, 0x40);
					for (unsigned i = 0; i < 64; i++)
						vw(i, (2u | (unsigned)second << 7) << 8);
				}
				put_layer(mode, la, a[1] - '0');
				put_layer(mode, lb, b[1] - '0');
				P(0x2c, 1u << la | 1u << lb);
				line(1);
				isf(dot(0), layer_colour(mode, la, mode == 7 && lb == 1 ? b[1] - '0' : 0),
				    "chart %d: %c%c is in front of what follows it", c, a[0], a[1]);
			}
	}
}

static void test_column_offsets(void)
{
	static const uint8_t modes[3] = { 2, 4, 6 };

	for (int i = 0; i < 3; i++) {
		unsigned mode = modes[i], w = mode == 6 ? 2 : 1;

		scene(mode);
		P(0x07, 0x40);
		P(0x08, 0x40);
		P(0x09, 0x50);
		P(0x2c, 1);
		P(0x0b, 0x00);
		/* each column of the map its own colour, 1-15; each row of tiles too */
		for (unsigned c = 1; c < 16; c++)
			solid(0, c, mode == 4 ? 8 : 4, c);
		if (mode == 6)			/* tiles of 16 half dots: two numbers each */
			for (unsigned c = 1; c < 8; c++) {
				solid(0, 0x20 + c * 2, 4, c);
				solid(0, 0x21 + c * 2, 4, c);
			}
		for (unsigned y = 0; y < 32; y++)
			for (unsigned x = 0; x < 32; x++)
				vw(0x4000 + y * 32 + x, w == 2 ? 0x20 + (1 + (x + y * 3) % 7) * 2 : 1 + (x + y * 3) % 7);
#define PLACE(x, y) (1 + ((x) / 8 + (y) / 8 * 3) % 7)
		vw(0x5000 + 2, 0x2000 | 40);		/* for the fourth column: sideways by 40 */
		line(1);
		isf(dot(23), PLACE(23, 1), "mode %d: the column before", (int)mode, 0, 0);
		isf(dot(24), PLACE(24 + 40, 1), "mode %d: one column goes sideways", (int)mode, 0, 0);
		isf(dot(31), PLACE(31 + 40, 1), "mode %d: all of it", (int)mode, 0, 0);
		isf(dot(32), PLACE(32, 1), "mode %d: the next one does not", (int)mode, 0, 0);
		vw(0x5000 + 2, 0x4000 | 40);
		line(1);
		isf(dot(24), PLACE(24, 1), "mode %d: an entry for BG2 leaves BG1 alone", (int)mode, 0, 0);
		vw(0x5000 + 2, 0);
		vw(0x5000 + 0, 0x2000 | 40);
		vw(0x5000 + 31, 0x2000 | 40);
		line(1);
		isf(dot(0), PLACE(0, 1), "mode %d: the first column has no entry", (int)mode, 0, 0);
		isf(dot(8), PLACE(8 + 40, 1), "mode %d: the first entry is for the second column", (int)mode, 0, 0);
		vw(0x5000 + 0, 0);
		vw(0x5000 + (mode == 4 ? 0 : 32) + 4, (mode == 4 ? 0xa000 : 0x2000) | 24);
		line(1);
		isf(dot(40), PLACE(40, 1 + 24), "mode %d: one column goes down", (int)mode, 0, 0);
		/* the value takes the place of the scroll register, but its lowest three bits stay */
		memset(sn.vram + 0xa000, 0, 0x800);
		P2(0x0d, 8 + 3);
		P2(0x0e, 16);
		vw(0x5000 + 2, 0x2000 | 47);
		line(1);
		isf(dot(20), PLACE(20 + 11, 17), "mode %d: scrolled, the column before", (int)mode, 0, 0);
		isf(dot(21), PLACE(24 + 40, 17), "mode %d: scrolled by 3 dots, 47 counts as 40", (int)mode, 0, 0);
		isf(dot(28), PLACE(31 + 40, 17), "mode %d: and its last dot", (int)mode, 0, 0);
		isf(dot(29), PLACE(29 + 11, 17), "mode %d: and the next column", (int)mode, 0, 0);
		vw(0x5000 + 2, 0);
		vw(0x5000 + (mode == 4 ? 0 : 32) + 2, (mode == 4 ? 0xa000 : 0x2000) | 40);
		line(1);
		isf(dot(21), PLACE(21 + 11, 41), "mode %d: down by 40, not by 40 more than the register", (int)mode, 0, 0);
	}
	scene(2);			/* BG2 and the scroll of BG3 itself */
	P(0x08, 0x40);
	P(0x09, 0x50);
	P(0x2c, 2);
	for (unsigned c = 1; c < 16; c++)
		solid(0, c, 4, c);
	for (unsigned y = 0; y < 32; y++)
		for (unsigned x = 0; x < 32; x++)
			vw(0x4000 + y * 32 + x, 1 + (x + y * 3) % 7);
	vw(0x5000 + 5, 0x4000 | 40);
	P2(0x11, 24);
	line(1);
	is("mode 2, BG2, BG3 scrolled by three columns", dot(24), PLACE(24 + 40, 1));
	is("and its neighbour", dot(32), PLACE(32, 1));
	P2(0x11, 0);
	P2(0x12, 8);
	vw(0x5000 + 5, 0);
	vw(0x5000 + 32 + 2, 0x4000 | 40);
	line(1);
	is("mode 2, BG3 scrolled down by a row", dot(24), PLACE(24 + 40, 1));
}

static void test_mosaic(void)
{
	scene(1);
	P(0x07, 0x40);
	P(0x08, 0x40);
	P(0x2c, 1);
	for (unsigned y = 0; y < 8; y++)	/* a dot is 1 + (x + 2 y) mod 8 */
		for (unsigned p = 0; p < 4; p += 2) {
			unsigned v = 0;

			for (unsigned x = 0; x < 8; x++) {
				unsigned q = (1 + (x + 2 * y) % 8) >> p;

				v |= (q & 1) << (7 - x) | (q >> 1 & 1) << (15 - x);
			}
			vw(16 + p * 4 + y, v);
		}
#define DOT(x, y) (1 + ((x) + 2 * (y)) % 8)
	map(0x4000, 0x400, 1);
	P(0x06, 0x21);				/* blocks of 3 x 3 on BG1 */
	for (unsigned v = 1; v < 8; v++) {
		line(v);
		isf(dot(7), DOT(6, 1 + (v - 1) / 3 * 3), "blocks of 3 dots, line %d", (int)v, 0, 0);
	}
	line(1);
	is("the last block has one dot", dot(255), DOT(255, 1));
	is("one before it", dot(254), DOT(252, 1));
	P2(0x0d, 1);
	line(1);
	is("scrolling moves what is seen, not the blocks", dot(5), DOT(3 + 1, 1));
	P2(0x0d, 0);
	P(0x06, 0x22);
	line(1);
	line(2);
	is("only for the background that asks for it", dot(7), DOT(7, 2));
	P(0x06, 0x31);				/* a new size in the middle of a block */
	line(1);
	line(2);
	P(0x06, 0x11);
	line(3);
	is("a new size waits for the end of the block", dot(1), DOT(0, 1));
	line(4);
	line(5);
	is("then it counts", dot(1), DOT(0, 5));
	line(6);
	is("with two lines", dot(1), DOT(0, 5));
	line(7);
	is("and two more", dot(1), DOT(0, 7));
}

static void test_fine(void)		/* 512 dots in a line, 448 lines */
{
	scene(5);
	P(0x07, 0x40);
	P(0x2c, 1);
	P(0x2d, 1);
	tile(0, 0x10, 4, columns);
	solid(0, 0x11, 4, 12);
	map(0x4000, 0x400, 0x10);
	line(1);
	for (unsigned x = 0; x < 8; x++)
		isf(half(x), x + 1, "mode 5: half dot %d", (int)x, 0, 0);
	is("mode 5: the second half of a tile is the next number", half(8), 12);
	is("mode 5: and then the next tile", half(16), 1);
	P2(0x0d, 1);
	line(1);
	is("mode 5: scrolling goes by whole dots", half(0), 3);
	P2(0x0d, 0);
	P(0x2d, 0);
	line(1);
	is("mode 5: the even half dots are the second screen", half(2), 0);
	is("mode 5: the odd ones the main screen", half(3), 4);
	P(0x2d, 1);
	P(0x06, 0x01);
	line(1);
	is("mode 5: the smallest mosaic is one whole dot", half(3), 3);
	P(0x06, 0x11);
	line(1);
	is("mode 5: the next one two", half(7), 5);
	P(0x06, 0);
	map(0x4000, 0x400, 0x4010);
	line(1);
	is("mode 5: turned", half(0), 12);
	is("mode 5: turned, the other half", half(15), 1);

	scene(5);				/* interlace: the pictures show every other row */
	P(0x07, 0x40);
	P(0x2c, 1);
	P(0x2d, 1);
	P(0x33, 1);
	tile(0, 0x10, 4, rows);
	map(0x4000, 0x400, 0x10);
	memset(snes_picture, 0xff, sizeof(snes_picture));
	line(1);
	is("interlace: the first picture has the even rows", snes_picture[0][0], 3);
	is("interlace: and leaves the others", snes_picture[1][0], 0xffff);
	sn.field = 1;
	line(1);
	is("interlace: the second one has the odd rows", snes_picture[1][0], 4);
	P2(0x0e, 1);
	line(1);
	is("interlace: scrolling goes by half lines", snes_picture[1][0], 5);
	P2(0x0e, 0);
	P(0x06, 0x01);
	line(2);
	is("interlace: the smallest mosaic is two rows", snes_picture[3][0], 5);
	scene(1);
	P(0x07, 0x40);
	P(0x2c, 1);
	P(0x33, 1);
	tile(0, 1, 4, rows);
	map(0x4000, 0x400, 1);
	sn.field = 1;
	line(2);
	is("interlace in mode 1: both pictures show the same", snes_picture[3][0], 3);

	scene(1);				/* two screens beside each other in any mode */
	P(0x07, 0x40);
	P(0x08, 0x44);
	P(0x2c, 1);
	P(0x2d, 2);
	solid(0, 1, 4, 1);
	solid(0, 2, 4, 2);
	map(0x4000, 0x400, 1);
	map(0x4400, 0x400, 2);
	P(0x33, 8);
	line(1);
	is("2133.3: the second screen", half(100), 2);
	is("2133.3: the main screen", half(101), 1);
	P(0x2d, 0);
	colour(0, 0x1234);
	P(0x32, 0xff);
	line(1);
	is("2133.3: behind the second screen is colour 0, not the fixed one", half(100), 0x1234);
}

/* ---------------------------------------------------------------- mode 7 */

static void m7_dot(unsigned n, unsigned x, unsigned y, unsigned c) { sn.vram[(n * 64 + y * 8 + x) * 2 + 1] = (uint8_t)c; }
static void m7_map(unsigned x, unsigned y, unsigned n) { sn.vram[(y * 128 + x) * 2] = (uint8_t)n; }
static void scene7(void)		/* one to one; tile 0 shows its columns, 1 its rows, 2 is colour 99 */
{
	scene(7);
	P2(0x1b, 0x100);
	P2(0x1e, 0x100);
	P(0x2c, 1);
	for (unsigned y = 0; y < 8; y++)
		for (unsigned x = 0; x < 8; x++) {
			m7_dot(0, x, y, x + 1);
			m7_dot(1, x, y, y + 1);
			m7_dot(2, x, y, 99);
		}
}
static void test_mode7(void)
{
	scene7();
	m7_map(3, 1, 1);
	m7_map(127, 127, 2);
	line(10);
	is("mode 7: tile 0", dot(5), 6);
	is("mode 7: tile 1 in line 10", dot(24), 3);
	P2(0x0d, 0x1ff8);			/* HOFS and VOFS are -8 */
	P2(0x0e, 0x1ff8);
	line(1);
	is("mode 7: the map comes round again", dot(0), 99);
	P(0x1a, 0x80);
	line(1);
	is("mode 7: outside nothing", dot(0), 0);
	is("mode 7: and also above", dot(8), 0);
	line(8);
	is("mode 7: inside begins at line 8", dot(8), 1);
	m7_dot(0, 0, 0, 77);
	P(0x1a, 0xc0);
	line(0 + 8);
	is("mode 7: outside tile 0", dot(1), 2);
	line(9);
	is("mode 7: outside tile 0, too", dot(7), 8);
	scene7();
	m7_map(31, 0, 1);
	P(0x1a, 1);
	line(1);
	is("mode 7: turned from left to right", dot(0), 2);
	is("mode 7: turned, the last dot", dot(255), 1);
	P(0x1a, 2);
	m7_map(0, 31, 1);
	line(1);
	is("mode 7: turned upside down: line 1 is row 254", dot(0), 7);
	scene7();
	P2(0x1b, 0x80);				/* twice as large */
	line(1);
	is("mode 7: A = 1/2", dot(3), 2);
	P2(0x1b, 0x100);
	P2(0x1c, 0x200);
	line(3);
	is("mode 7: B moves a line to the side", dot(0), 7);
	scene7();
	m7_map(0, 0, 1);
	P2(0x1d, 0x100);			/* C: a slope */
	line(1);
	is("mode 7: C", dot(4), 6);
	scene7();				/* the centre stays where it is */
	P2(0x1b, 0x200);
	P2(0x1f, 4);
	line(1);
	is("mode 7: the centre", dot(4), 5);
	is("mode 7: beside the centre", dot(5), 7);
	scene7();				/* 0121h * 5 = 5A5h, 2Ah * 3 = 7Eh: together 623h, without the lowest 6 bits 5C0h */
	P2(0x1b, 0x121);
	P2(0x1c, 0x2a);
	P2(0x0d, 5);
	line(3);
	is("mode 7: the lowest 6 bits do not count", dot(0), 6);
	scene7();				/* HOFS - X = 1000 - (-600) = 1600 = 640h: bit 10 goes away, 240h stays */
	P2(0x0d, 1000);
	P2(0x1f, 0x1fff & -600);
	P2(0x1b, 0x80);				/* 240h / 2 - 600 = -312, and 1024 further 712 */
	m7_map(712 / 8, 0, 2);
	line(1);
	is("mode 7: the difference keeps 10 bits and the sign", dot(0), 99);
	scene7();
	P(0x30, 1);
	m7_dot(0, 0, 1, 0xe5);
	line(1);
	is("mode 7: direct colour", dot(0), 0x18 << 10 | 0x10 << 5 | 0x14);
	scene7();				/* the same dots again as a second layer */
	P(0x33, 0x40);
	P(0x2c, 2);
	m7_dot(0, 3, 1, 0x85);
	line(1);
	is("2133.6: colour of seven bits", dot(3), 5);
	is("2133.6: priority 0", dot(2), 3);
	P(0x06, 0x11);
	m7_dot(0, 3, 2, 0x46);
	line(1);
	line(2);
	is("mosaic of BG2 in mode 7: bit 0 is for the lines", dot(3), 5);
	P(0x06, 0x12);
	line(1);
	is("mosaic of BG2 in mode 7: bit 1 is for the dots", dot(3), 3);
	line(2);
	is("and not for the lines", dot(3), 3);
	P(0x06, 0x11);
	P(0x2c, 1);
	line(1);
	line(2);
	is("mosaic of BG1 in mode 7", dot(3), 3);
	is("mosaic of BG1 in mode 7, line 2 shows line 1", dot(2), 3);
}

/* ---------------------------------------------------------------- sprites */

static void sprites(unsigned size)
{
	scene(1);
	P(0x01, size << 5 | 3);
	P(0x2c, 0x10);
	for (unsigned i = 0; i < 512; i++)
		solid(0x6000, i, 4, 9);
}
static void test_sprites(void)
{
	static const uint8_t sizes[8][4] = {	/* width and height of the small and the large ones */
		{ 8, 8, 16, 16 }, { 8, 8, 32, 32 }, { 8, 8, 64, 64 }, { 16, 16, 32, 32 }, { 16, 16, 64, 64 },
		{ 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 }
	};
	int w, h;

	for (unsigned s = 0; s < 16; s++) {
		sprites(s / 2);
		sprite(0, 100, 20, 0, 0, s & 1);
		line(21);
		for (w = 0; dot(100 + (unsigned)w) == 137; w++)
			;
		is("nothing before a sprite", dot(99), 0);
		for (h = 0; line(21 + (unsigned)h), dot(100) == 137; h++)
			;
		line(20);
		is("nothing above a sprite", dot(100), 0);
		isf(w, sizes[s / 2][(s & 1) * 2], "width, size %d, %d", (int)s / 2, s & 1, 0);
		isf(h, sizes[s / 2][(s & 1) * 2 + 1], "height, size %d, %d", (int)s / 2, s & 1, 0);
	}
	sprites(0);
	tile(0x6000, 5, 4, columns);
	tile(0x6000, 6, 4, rows);
	sprite(0, 0, 0, 5, 0x0e, 0);
	sprite(1, 8, 0, 5, 0x40, 0);
	sprite(2, 16, 0, 6, 0, 0);
	sprite(3, 24, 0, 6, 0x80, 0);
	line(1);
	is("sprites in line 1 are those at 0; palette 7", dot(2), 128 + 7 * 16 + 3);
	is("a sprite turned from left to right", dot(8 + 2), 128 + 6);
	is("the first row", dot(16), 128 + 1);
	is("a sprite turned upside down", dot(24), 128 + 8);
	sprite(0, -3, 0, 5, 0, 0);
	line(1);
	is("three dots further left than the picture", dot(0), 128 + 4);
	sprite(0, 0, 250, 6, 0, 0);
	line(1);
	is("a sprite that begins at 250 goes on at the top", dot(0), 128 + 7);

	sprites(0);				/* numbers in a large one: 16 in a row, and no carry */
	solid(0x6000, 0x1f, 4, 1); solid(0x6000, 0x10, 4, 2); solid(0x6000, 0x2f, 4, 3); solid(0x6000, 0x20, 4, 4);
	sprite(0, 0, 0, 0x1f, 0, 1);
	line(1);
	is("large: the first tile", dot(0), 129);
	is("large: beside 1F is 10", dot(8), 130);
	line(9);
	is("large: under 1F is 2F", dot(0), 131);
	is("large: and beside it 20", dot(8), 132);
	sprite(0, 0, 0, 0x1f, 0x40, 1);
	line(1);
	is("large, turned from left to right", dot(0), 130);
	sprite(0, 0, 0, 0x1f, 0x80, 1);
	line(1);
	is("large, turned upside down", dot(0), 131);
	sprites(6);				/* 16 x 32: each half turns for itself */
	for (unsigned i = 0; i < 4; i++)
		solid(0x6000, i * 16, 4, i + 1);
	sprite(0, 0, 0, 0, 0x80, 0);
	line(1);
	is("16 x 32 upside down: the second tile comes first", dot(0), 130);
	line(17);
	is("16 x 32 upside down: then the fourth", dot(0), 132);

	sprites(0);				/* the second table */
	solid(0x0000, 7, 4, 3);
	P(0x01, 3 << 3 | 2);			/* 4000 and, 4000h further, 8000 = 0 */
	sprite(0, 0, 0, 7, 1, 0);
	line(1);
	is("tiles 100-1FF are where 2101 says", dot(0), 131);

	sprites(0);				/* which is in front */
	for (unsigned i = 0; i < 4; i++)
		solid(0x6000, i, 4, i + 1);
	sprite(3, 0, 0, 1, 0x30, 0);
	sprite(5, 0, 0, 2, 0x30, 0);
	line(1);
	is("the lower number is in front", dot(0), 130);
	P(0x02, 5 << 1);
	P(0x03, 0x80);
	line(1);
	is("2103.7: the one that 2102 names is first", dot(0), 131);
	P(0x03, 0);
	line(1);
	is("without 2103.7 it is number 0", dot(0), 130);
	P(0x07, 0x40);
	P(0x2c, 0x11);
	solid(0, 1, 4, 5);
	map(0x4000, 0x400, 0x2001);
	sprite(3, 0, 0, 1, 0x00, 0);
	line(1);
	is("a sprite behind the background hides the one after it", dot(0), 5);

	sprites(0);				/* 32 of them, 34 tiles */
	for (unsigned i = 0; i < 32; i++)
		sprite(i, (int)i * 8, 0, 0, 0, 0);
	line(1);
	is("32 sprites: no flag", ppu_read(0x3e) & 0xc0, 0);
	is("32 sprites: all seen", (dot(0) == 137) + (dot(255) == 137), 2);
	sprite(40, 100, 0, 0, 0x0e, 0);
	line(1);
	is("33 sprites: flag 6", ppu_read(0x3e) & 0xc0, 0x40);
	sprites(0);
	for (unsigned i = 0; i < 17; i++)
		sprite(i, (int)i * 14, 0, 0, 0, 1);
	line(1);
	is("34 tiles: no flag", ppu_read(0x3e) & 0xc0, 0);
	is("34 tiles: the first sprite is there", dot(0), 137);
	sprite(20, 238, 0, 0, 0, 0);
	line(1);
	is("35 tiles: flag 7", ppu_read(0x3e) & 0xc0, 0x80);
	is("35 tiles: the first sprite lacks one", dot(8), 0);
	is("35 tiles: the last sprite is complete", dot(245), 137);
	sprites(1);
	for (unsigned i = 0; i < 9; i++)
		sprite(i, i ? (int)i * 20 : -24, 0, 0, 0, 1);
	line(1);
	is("tiles outside the picture do not count: 33", ppu_read(0x3e) & 0xc0, 0);
	for (unsigned i = 1; i < 9; i++)
		sprite(i, -256, 0, 0, 0, 1);
	sprite(9, -256, 0, 0, 0, 1);
	line(1);
	is("but at -256 all of them count", ppu_read(0x3e) & 0xc0, 0x80);
	sprites(0);
	for (unsigned i = 0; i < 40; i++)
		sprite(i, -8, 0, 0, 0, 0);
	line(1);
	is("sprites outside the picture do not count", ppu_read(0x3e) & 0xc0, 0);

	sprites(0);				/* half as high */
	tile(0x6000, 6, 4, rows);
	sprite(0, 0, 0, 6, 0, 0);
	P(0x33, 2);
	line(2);
	is("2133.1: every other row", dot(0), 128 + 3);
	sn.field = 1;
	line(2);
	is("2133.1: the other rows in the second picture", dot(0), 128 + 4);
	line(5);
	is("2133.1: four lines are all", dot(0), 0);
}

/* ---------------------------------------------------------------- windows */

/* BG1 (colour 1) and BG2 (2) on the main screen, BG3 (3) on the second; nothing joined yet */
static void layers(void)
{
	scene(1);
	P(0x07, 0x40);
	P(0x08, 0x44);
	P(0x09, 0x48);
	P(0x0c, 0x03);
	solid(0, 1, 4, 1);
	solid(0, 2, 4, 2);
	solid(0x3000, 3, 2, 3);
	map(0x4000, 0x400, 1);
	map(0x4400, 0x400, 2);
	map(0x4800, 0x400, 3);
	P(0x2c, 3);
}
static void test_windows(void)
{
	/* window 1 is 20-59, window 2 40-79: what is hidden at 10, 30, 50, 70 */
	static const struct { uint8_t select, logic; const char *hidden; } t[] = {
		{ 0, 0, "...." }, { 1, 0, "...." }, { 2, 0, ".XX." }, { 3, 0, "X..X" }, { 8, 0, "..XX" }, { 12, 0, "XX.." },
		{ 10, 0, ".XXX" }, { 10, 1, "..X." }, { 10, 2, ".X.X" }, { 10, 3, "X.X." }, { 11, 1, "...X" }, { 14, 1, ".X.." },
		{ 15, 0, "XX.X" }, { 2, 3, ".XX." },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(t[0]); i++)
		for (unsigned n = 0; n < 5; n++) {
			layers();
			P(0x26, 20); P(0x27, 59); P(0x28, 40); P(0x29, 79);
			if (n == 4) {
				P(0x01, 3);
				solid(0x6000, 0, 4, 9);
				for (unsigned k = 0; k < 32; k++)
					sprite(k, (int)k * 8, 0, 0, 0, 0);
			} else if (n == 3) {
				P(0x05, 0);
				P(0x0a, 0x48);
				P(0x0c, 0x30);
			} else if (n == 2)
				P(0x09, 0x48);
			P(0x2c, 1u << n);
			P(0x23 + n / 2, (unsigned)t[i].select << (n & 1) * 4);
			P(0x2a + n / 4, (unsigned)t[i].logic << (n & 3) * 2);
			P(0x2e, 1u << n);
			line(1);
			for (unsigned k = 0; k < 4; k++)
				isf(!dot(10 + 20 * k), t[i].hidden[k] == 'X', "window of layer %d, case %d, place %d", (int)n + 1, (int)i, (int)k);
			P(0x2e, 0);
			line(1);
			is("no window without 212E", !dot(30) | !dot(50), 0);
		}
	layers();
	P(0x23, 2);
	P(0x2e, 1);
	P(0x26, 20); P(0x27, 59);
	line(1);
	is("BG1 hidden: BG2 is seen", dot(20), 2);
	is("the dot before the window", dot(19), 1);
	is("the last dot of the window", dot(59), 2);
	is("the dot after it", dot(60), 1);
	P(0x27, 19);
	line(1);
	is("left is greater than right: empty", dot(19) + dot(20), 2);
	P(0x27, 20);
	line(1);
	is("a window of one dot", dot(20) * 10 + dot(21), 21);
	P(0x23, 8);
	P(0x28, 40); P(0x29, 79);
	line(1);
	is("window 2: the dot before", dot(39), 1);
	is("window 2: its first dot", dot(40), 2);
	is("window 2: its last dot", dot(79), 2);
	is("window 2: the dot after", dot(80), 1);
	P(0x23, 0x20);				/* the second screen has its own register */
	P(0x2e, 0);
	P(0x2f, 2);
	P(0x2c, 0);
	P(0x2d, 2);
	P(0x30, 2);
	P(0x31, 0x20);
	P(0x27, 59);
	line(1);
	is("212F: BG2 on the second screen, hidden", dot(30), 0);
	is("212F: outside", dot(60), 2);
}

/* ---------------------------------------------------------------- colour math */

#define RGB(r, g, b) ((r) | (g) << 5 | (b) << 10)
static void fixed(unsigned r, unsigned g, unsigned b) { P(0x32, 0x20 | r); P(0x32, 0x40 | g); P(0x32, 0x80 | b); }
static void test_math_colours(void)
{
	static const uint8_t used[4][2] = { { 1, 1 }, { 0, 1 }, { 1, 0 }, { 0, 0 } };		/* outside, inside */

	layers();
	colour(1, RGB(20, 10, 3));
	colour(3, RGB(16, 4, 8));
	P(0x2c, 1);
	P(0x2d, 4);
	P(0x30, 2);
	P(0x31, 0x01);
	line(1);
	is("add, not more than 31", dot(0), RGB(31, 14, 11));
	P(0x31, 0x41);
	line(1);
	is("add, half: the sum is halved before it is cut", dot(0), RGB(18, 7, 5));
	P(0x31, 0x81);
	line(1);
	is("subtract, not less than 0", dot(0), RGB(4, 6, 0));
	P(0x31, 0xc1);
	line(1);
	is("subtract, half", dot(0), RGB(2, 3, 0));
	P(0x31, 0x3e);
	line(1);
	is("only the layers that 2131 names", dot(0), RGB(20, 10, 3));
	P(0x31, 0x01);
	P(0x30, 0);
	fixed(1, 2, 3);
	line(1);
	is("the fixed colour", dot(0), RGB(21, 12, 6));
	P(0x32, 0xc0 | 7);
	line(1);
	is("2132: two parts at once", dot(0), RGB(21, 17, 10));
	P(0x31, 0x41);
	line(1);
	is("the fixed colour, half", dot(0), RGB(10, 8, 5));
	P(0x30, 2);
	P(0x2d, 0);
	line(1);
	is("nothing on the second screen: the fixed colour, not halved", dot(0), RGB(21, 17, 10));
	P(0x2c, 0);
	colour(0, RGB(5, 5, 5));
	P(0x31, 0x20);
	line(1);
	is("the colour behind everything takes part, too", dot(0), RGB(6, 12, 12));

	/* where: 2130 and the window for colours, 20-59 */
	for (unsigned k = 0; k < 4; k++) {
		layers();
		colour(1, RGB(20, 10, 3));
		fixed(1, 1, 1);
		P(0x25, 0x20);
		P(0x26, 20); P(0x27, 59);
		P(0x2c, 1);
		P(0x31, 1);
		P(0x30, k << 4);
		line(1);
		isf(dot(10), used[k][0] ? RGB(21, 11, 4) : RGB(20, 10, 3), "2130.4-5 = %d, outside", (int)k, 0, 0);
		isf(dot(30), used[k][1] ? RGB(21, 11, 4) : RGB(20, 10, 3), "2130.4-5 = %d, inside", (int)k, 0, 0);
		P(0x30, k << 6);
		P(0x31, 0x41);
		line(1);
		/* black: never, outside, inside, always; and then nothing is halved */
		isf(dot(10), k == 1 || k == 3 ? RGB(1, 1, 1) : RGB(10, 5, 2), "2130.6-7 = %d, outside", (int)k, 0, 0);
		isf(dot(30), k == 2 || k == 3 ? RGB(1, 1, 1) : RGB(10, 5, 2), "2130.6-7 = %d, inside", (int)k, 0, 0);
	}
	/* sprites: only palettes 4-7 */
	sprites(0);
	colour(128 + 9, RGB(1, 1, 1));
	colour(192 + 9, RGB(2, 2, 2));
	fixed(8, 8, 8);
	P(0x31, 0x10);
	sprite(0, 0, 0, 0, 3 << 1, 0);
	sprite(1, 8, 0, 0, 4 << 1, 0);
	colour(176 + 9, RGB(1, 1, 1));
	line(1);
	is("a sprite with palette 3", dot(0), RGB(1, 1, 1));
	is("a sprite with palette 4", dot(8), RGB(10, 10, 10));

	/* 512 dots: the second screen is added to the main dot on its left, and treated like it */
	layers();
	colour(1, RGB(10, 0, 0));
	colour(3, RGB(0, 8, 0));
	P(0x2c, 1);
	P(0x2d, 4);
	P(0x30, 2);
	P(0x31, 1);
	P(0x33, 8);
	line(1);
	is("fine: main dot and second screen", half(101), RGB(10, 8, 0));
	is("fine: second screen and the main dot before", half(102), RGB(10, 8, 0));
	P(0x31, 2);
	line(1);
	is("fine: the main dot takes no part, the next one neither", half(102), RGB(0, 8, 0));
}

/* ---------------------------------------------------------------- when */

static void test_time(void)
{
	layers();
	P(0x2c, 1);
	to(50, 0);
	bus_write(0x2100, 7);
	to(60, 40);
	bus_write(0x2100, 9);
	to(70, 400);
	bus_write(0x2100, 0x8a);
	to(75, 0);
	bus_write(0x2100, 11);
	to(80, 200);
	bus_write(0x212c, 2);
	to(82, 0);
	is("brightness of a line that was drawn before", snes_bright[48 * 2], 15);
	is("brightness from line 50 on", snes_bright[49 * 2], 7);
	is("both rows", snes_bright[49 * 2 + 1], 7);
	is("brightness written before dot 22", snes_bright[59 * 2], 9);
	is("line 70: it was too late", snes_bright[69 * 2], 9);
	is("line 71: dark", snes_bright[70 * 2] + snes_picture[70 * 2][9], 0);
	is("line 75", snes_picture[74 * 2][9], 1);
	is("a layer changed in line 80 is seen in line 81", snes_picture[79 * 2][9] * 10 + snes_picture[80 * 2][9], 12);

	layers();				/* 224 or 239 lines */
	P(0x2c, 1);
	memset(snes_picture, 0xff, sizeof(snes_picture));
	to(230, 0);
	is("224 lines", snes_picture[223 * 2 + 1][9], 1);
	is("and no more", snes_picture[224 * 2][9], 0xffff);
	layers();
	P(0x2c, 1);
	P(0x33, 4);
	to(241, 0);
	is("239 lines", snes_picture[238 * 2 + 1][9], 1);

	sprites(0);				/* the flags stay until the next picture */
	for (unsigned i = 0; i < 40; i++)
		sprite(i, (int)i * 4, 30, 0, 0, 0);
	to(31, 0);
	is("no flag before the line", bus_read(0x213e) & 0x40, 0);
	to(200, 0);
	is("the flag stays", bus_read(0x213e) & 0x40, 0x40);
	to(0, 0);
	is("until the next picture begins", bus_read(0x213e) & 0x40, 0);
}

int main(void)
{
	test_modes();
	test_maps();
	test_order();
	test_column_offsets();
	test_mosaic();
	test_fine();
	test_mode7();
	test_sprites();
	test_windows();
	test_math_colours();
	test_time();
	printf("picture: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
