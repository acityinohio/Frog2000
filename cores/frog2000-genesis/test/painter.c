/* SPDX-License-Identifier: MIT
 *
 * painter.c [STORIES [FIRST]]: ../painter.c beside ../picture.c.  A story is a machine with random settings and
 * memories, and some pictures of it, one after the other: between the lines and between the pictures some of it
 * changes, most stays as it is.  picture.c draws each line at once from a machine of its own (yard); the painter is
 * told of each line and, before it happens, of each change, as vdp.c does it.  When the picture is over both must show
 * the same, also where nothing was drawn now, and have found the same about the sprites, and nothing else of the
 * machine may have changed.  In some stories something changes in each line, always of the same kind or of all kinds in
 * turn, or the same changes come again in each picture, or all colours are the same one for a while.  Between the lines
 * somebody asks for the flags of the sprites, there are pictures that nobody sees, some have another width or something
 * else from a line on that goes up and down, states come in the middle of one, and some go on over the end of the
 * picture, as a long DMA does: the first lines of the next one are there before anybody asks for this one.  2,000
 * stories if not given, from number FIRST (1) on.
 * Returns 1 if anything is wrong.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -DFAST_PICTURE -o painter painter.c ../painter.c
 *
 * painter.sh does this with the compiler's checks, looks if each line of the painter ran, and runs the same with the
 * assembly in qemu.  painter_mutants.txt has mistakes that it must find.  No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../md.h"

static md_t yard;		/* the machine of the simple version, and what it needs under other names */
static uint16_t yard_picture[LINES_MOST][320];
void yard_line(unsigned y);
#pragma push_macro("md_picture")
#undef md_picture
#define md yard
#define md_picture yard_picture
#define picture_line yard_line
#include "../picture.c"
#undef picture_line
#undef md
#pragma pop_macro("md_picture")

md_t md;					/* in the core these are in machine.c, vdp.c and libretro.c */
uint16_t md_width, md_lines;
uint8_t md_blind;
uint16_t md_rgb[3][16];

static uint32_t seed = 1;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}
static unsigned below(unsigned n) { return (rnd() >> 7) % n; }
static unsigned word(void) { return rnd() >> 8 & 0xffff; }
static unsigned one_of(const uint8_t *from, unsigned n) { return from[below(n)]; }
#define ONE_OF(...) one_of((const uint8_t[]){ __VA_ARGS__ }, sizeof((const uint8_t[]){ __VA_ARGS__ }))

/* ---------------------------------------------------------------- changes, as vdp.c makes them, in both machines */

static void set_register(unsigned r, unsigned value)
{
	painter_register(r, (uint8_t)value);
	md.vdp.reg[r] = yard.vdp.reg[r] = (uint8_t)value;
}
static void set_colour(unsigned i, unsigned value)
{
	value &= 0x0eee;
	painter_colour(i, (uint16_t)value);
	md.vdp.cram[i] = yard.vdp.cram[i] = (uint16_t)value;
}
static void set_vscroll(unsigned i, unsigned value)
{
	value &= 0x07ff;
	painter_vscroll(i, (uint16_t)value);
	md.vdp.vsram[i] = yard.vdp.vsram[i] = (uint16_t)value;
}
static void vram_word(unsigned at, unsigned value)
{
	const unsigned h40 = md.vdp.reg[12] & 1;
	unsigned in = at - ((md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8);

	md.vram[at] = yard.vram[at] = (uint16_t)value;
	if (in < (h40 ? 80 * 4 : 64 * 4) && !(in & 2))
		md.vdp.sat[in >> 2][in & 1] = yard.vdp.sat[in >> 2][in & 1] = (uint16_t)value;
}
static void set_word(unsigned at, unsigned value)
{
	painter_vram(at & 0x7fff, 1);
	vram_word(at & 0x7fff, value);
}
/* all of them at once */
static void set_words(unsigned at, unsigned n, const uint16_t *from)
{
	painter_vram(at & 0x7fff, n);
	for (unsigned i = 0; i < n; i++)
		vram_word((at + i) & 0x7fff, from[i]);
}

/* ---------------------------------------------------------------- what a story is made of */

static struct {
	unsigned patterns;			/* the names choose among the first so many */
	unsigned high;				/* so many of 8 names have priority */
	unsigned plain;				/* names: neither turned nor in another palette */
	unsigned scroll_x[2];
	/* 0: all lines alike, 1: 8 lines, 2: each line another, 3: anything, 4: as waves, nearly as in the last
	 * picture */
	unsigned scroll_way;
	uint16_t wave[32];
	unsigned lines;
	unsigned near, line;			/* where the sprites are */
	unsigned changes;			/* so many lines of a picture, about, come after one */
	unsigned colour;			/* not 0: this one is another in each line */
	unsigned moving;			/* in each line sprites are moved to the next ones */
	unsigned narrow;			/* some pictures begin with 32 cells and go on with 40 */
	unsigned split;				/* not 0: from this line on something is another, in each picture */
	unsigned split_what, split_to[2];
	unsigned still;				/* next to nothing happens between two pictures: 2: only to sprites */
	unsigned each;				/* not 0: something of this kind changes in each line */
	unsigned dma;				/* a DMA that goes on in each line has come so far */
	unsigned one_colour;			/* in some pictures all colours are the same one, */
	unsigned one_from, one_to;		/* from a line on, up to another one; 2: with one that comes and goes */
	unsigned named;				/* the last name that change_each() has set */
	uint32_t again;				/* not 0: in each picture the same changes come in the same lines */
} is;

static unsigned pattern_word(unsigned way)
{
	unsigned v = word(), n = below(16);

	switch (way) {
	case 0: return 0;
	case 1: return n * 0x1111;				/* one colour in this half of a row */
	case 2: return v | ((v & 0x1111) | 0x1111) | 0x1111;	/* no hole */
	case 3: return v & (word() | 0x0fff) & (word() | 0xf0ff);
	case 4: return !below(3) ? v & 0x0ff0 : 0;
	case 5: return below(2) ? 0xeeee : 0xffff;
	case 6: return v | 0xe0e0;
	default: return v;
	}
}
static void random_pattern(uint16_t *to)
{
	unsigned way = below(10), all = word() % 16 * 0x1111;

	if (way > 7)				/* the whole pattern has one colour, or none */
		for (unsigned i = 0; i < 16; i++)
			to[i] = (uint16_t)(way == 9 ? 0 : all);
	else
		for (unsigned i = 0; i < 16; i++)
			to[i] = (uint16_t)pattern_word(way);
}
static unsigned random_name(void)
{
	unsigned e = below(is.patterns) | (below(8) < is.high ? 0x8000 : 0);

	if (!is.plain || !below(8))
		e |= word() & 0x7800;
	return e;
}
static unsigned table_of(unsigned which)	/* words: A, B, window */
{
	switch (which) {
	case 0: return (md.vdp.reg[2] & 0x38u) << 9;
	case 1: return (md.vdp.reg[4] & 7u) << 12;
	default: return (md.vdp.reg[3] & 0x3eu) << 9;
	}
}
static unsigned sprites_at(void) { return (md.vdp.reg[5] & (md.vdp.reg[12] & 1 ? 0x7eu : 0x7fu)) << 8; }

static void random_sprite(unsigned n, unsigned link)
{
	const int twice = (md.vdp.reg[12] & 6) == 6;
	unsigned y = is.line + below(is.near), v[4];

	y = twice ? 2 * y + 256 - 32 + below(2) : y + 128 - 16;
	v[0] = (y & (twice ? 0x3ff : 0x1ff)) | (below(8) ? 0 : word() & 0xfc00);
	v[1] = below(16) << 8 | (link & 0x7f) | (below(8) ? 0 : word() & 0x8080);
	v[2] = random_name() ^ (below(4) ? 0 : 0x8000);
	if (below(4))
		v[2] |= word() & 0x7800;
	if (!below(4))
		v[2] |= 0x6000;				/* those that shade */
	v[3] = below(4) ? 128 - 8 + below(336) : below(3) ? word() : word() & 0xfe00;
	if (sprites_at() + 4 * n + 3 < 0x8000)
		for (unsigned i = 0; i < 4; i++)
			set_word(sprites_at() + 4 * n + i, v[i]);
}

static void random_story(void)
{
	static uint16_t some[0x8000];
	unsigned wild = !below(8);			/* anything anywhere */

	is.patterns = below(3) ? 4u << below(8) : 2048;
	is.high = below(3) ? below(3) : below(9);
	is.plain = below(3);
	is.scroll_way = below(5);
	is.changes = below(3) ? 0 : below(3) ? below(6) : below(6) ? below(100) : 1000;
	is.colour = below(12) ? 0 : 1 + below(63);
	is.moving = !below(16);
	is.still = below(3) ? 0 : 1 + below(2);
	if (is.still)
		is.scroll_way = ONE_OF(0, 1, 2, 4), is.changes = below(3) ? 0 : 1 + below(3);
	is.each = below(5) ? 0 : 1 + below(10);
	is.dma = word();
	is.one_colour = below(8) ? 0 : 1 + below(2);
	is.again = below(5) ? 0 : rnd();
	is.narrow = !below(12);
	is.split = below(5) ? 0 : 1 + below(220);
	is.split_what = below(8);
	is.split_to[0] = word(), is.split_to[1] = word();
	is.near = is.still == 2 ? 20 + below(40) : below(3) ? 260 : 20 + below(100);
	is.line = is.near > 200 ? 0 : below(200);
	is.lines = below(8) ? 224 : 240;
	/* helps the painter, and must not count */
	md.vdp.lines = yard.vdp.lines = below(16) ? (uint8_t)is.lines : below(2) ? 0 : 224;
	for (unsigned i = 0; i < 2; i++)
		is.scroll_x[i] = below(2) ? 8 * word() : word();
	for (unsigned i = 0, much = below(3) ? 1 + below(40) : 0x10000; i < 32; i++)
		is.wave[i] = (uint16_t)below(much);
	for (unsigned i = 0; i < 24; i++)
		set_register(i, wild ? word() : 0);
	set_register(0, (below(16) ? 4 : 0) | (below(8) ? 0 : 0x20));
	set_register(1, below(32) ? 0x44 : 4);
	set_register(12, (below(4) ? 0x81 : 0) | (below(4) ? 0 : 8) | (below(5) ? 0 : 6));
	set_register(7, word());
	set_register(11, below(5) ? word() & 3 : 7);
	set_register(16, below(2) ? ONE_OF(0, 1, 3, 0x10, 0x11, 0x30) : word());
	if (!wild) {
		set_register(2, ONE_OF(0x30, 0x38, 0x28));
		set_register(3, ONE_OF(0x34, 0x2c, 0x30, 0x3c, 0x2e));
		set_register(4, ONE_OF(7, 6, 5));
		set_register(5, ONE_OF(0x5c, 0x78, 0x6c, 0x5f));
	}
	if (below(2))
		set_register(17, word());
	if (below(2))
		set_register(18, word());
	md.vdp.field = yard.vdp.field = (uint8_t)below(2);
	for (unsigned i = 0; i < 64; i++) {
		set_colour(i, word());
		set_vscroll(i, below(2) ? word() : 8 * word());
	}
	if (below(3))					/* all pairs of cells alike, or the planes, too */
		for (unsigned i = 1, k = below(4) ? 1 : 0; i < 64; i++)
			set_vscroll(i, md.vdp.vsram[i & k]);
	for (unsigned i = 0; i < 0x8000; i += 16)
		random_pattern(&some[i]);
	if (!below(16))
		for (unsigned i = 0; i < 0x8000; i++)
			some[i] = (uint16_t)word();
	set_words(0, 0x8000, some);
	if (!wild)
		for (unsigned k = 0; k < 3; k++) {
			unsigned n = k == 2 ? 0x800 : 0x1000, e = random_name();

			for (unsigned i = 0; i < n; i++) {
				if (!below(3))			/* some of the same beside each other */
					e = random_name();
				some[i] = (uint16_t)e;
			}
			set_words(table_of(k) & 0x7fff, n, some);
		}
	for (unsigned n = 0, last = below(4) ? 20 + below(60) : below(80), way = below(8); n < 80; n++)
		random_sprite(n, way == 7 ? word() : n == last ? 0 : n + 1);
}

static uint16_t scrolled[LINES_MOST][2];	/* the last scroll of each line */

/* the place of a name that plane which shows near line y, or behind the picture anywhere in it, often at one side;
 * exact for planes of the usual sizes */
static unsigned place_shown(unsigned which, unsigned y)
{
	const uint16_t *v = md.vdp.vsram;
	const unsigned side = below(3), dot = !side ? below(24) : side == 1 ? md_width - 1 - below(24) : below(320);
	const unsigned at = y < is.lines ? y : below(is.lines), x = scrolled[at][which], size = md.vdp.reg[16];
	const unsigned wide = 32 * ((size & 3) + 1), high = 32 * ((size >> 4 & 3) + 1);
	unsigned down = v[which];

	if ((md.vdp.reg[11] & 4) && dot < (x & 15))	/* part of a pair of cells */
		down = md.vdp.reg[12] & 1 ? v[38] & v[39] : 0;
	else if (md.vdp.reg[11] & 4)
		down = v[((dot - (x & 15)) >> 4) * 2 + which];
	down += at + below(8) - 4;
	return table_of(which) + (down >> 3 & (high - 1)) * wide + ((dot - x) >> 3 & (wide - 1));
}

/* something small, before a line or between two pictures */
static void change(unsigned y)
{
	static uint16_t some[3000];
	unsigned n, at;

	switch (is.still == 2 ? 14 : below(20)) {
	case 0:
		n = below(24);
		if (n == 1)
			set_register(1, md.vdp.reg[1] ^ 0x40);
		else if (n != 12)
			set_register(n, md.vdp.reg[n] ^ 1u << below(8));
		break;
	case 1: if (!below(3)) set_register(12, md.vdp.reg[12] ^ (below(2) ? 8 : below(2) ? 6 : 1)); break;
	case 2: set_register(1, md.vdp.reg[1] ^ (below(4) ? 0 : 0x40)); break;
	case 3: set_register(17 + below(2), word()); break;
	case 4: set_register(ONE_OF(2, 3, 4, 5, 7), word()); break;
	case 5:
		n = below(100) ? 1 + below(8) : 3000;		/* so many that the painter's log is full */
		for (at = below(64); n--; at++)
			set_colour(at & 63, below(2) ? word() : md.vdp.cram[at & 63]);
		break;
	case 6: set_vscroll(below(3) ? below(2) : below(64), word()); break;
	case 7: set_vscroll(below(3) ? below(2) : below(40), md.vdp.vsram[below(2)] + 1u); break;
	case 8:							/* some names */
		for (at = table_of(below(3)) + below(4096), n = 1 + below(40); n--; at++)
			set_word(at, random_name());
		break;
	case 9:
		n = below(20) ? 256 : sizeof(some) / sizeof(*some);	/* more than the painter's log has room for */
		for (unsigned i = 0; i < n; i++)
			some[i] = (uint16_t)random_name();
		set_words(table_of(below(3)) + below(4096), 1 + below(n), some);
		break;
	case 10: case 11:					/* a pattern, or a word of it */
		at = 16 * below(is.patterns);
		if (below(2)) {
			random_pattern(some);
			set_words(at, 16, some);
		} else
			set_word(at + below(16), word());
		break;
	case 12: case 13:
		n = below(80);
		random_sprite(n, below(4) ? md.vdp.sat[n][1] : word());
		break;
	case 14:						/* a sprite moves, or becomes another size */
		at = sprites_at() + 4 * below(80);
		n = ONE_OF(0, 1, 3);
		if (at < 0x7ffc)
			set_word(at + n, n == 1 ? md.vram[at + 1] ^ 0x100u << below(4) : md.vram[at + n] + 1u);
		break;
	case 15: case 16: case 17: case 18:			/* a name that is seen, or its pattern */
		at = place_shown(below(2), y) & 0x7fff;
		if (below(2))
			set_word(at, random_name());
		else
			set_word(((md.vram[at] & 0x7ffu) << 4) + below(16), word());
		break;
	default:
		if (y < is.lines)
			set_word(word(), word());
		else
			is.scroll_x[below(2)] = word();
	}
}

/* as a game that shows water: above the line (0) and below it (1) */
static void split(unsigned part)
{
	const unsigned to = is.split_to[part], i = is.split_to[0];

	switch (is.split_what) {
	case 0: set_vscroll(below(2), to); break;
	case 1: set_register(ONE_OF(2, 4, 7), to); break;
	case 2: set_register(17 + (i & 1), to >> 8); break;
	default:						/* colours of two palettes */
		for (unsigned k = 0; k < 4; k++)
			set_colour((i + 11 * k) & 63, to << k);
	}
}

/* Something in each line.  What it touches is shown a little above, in this line or below it, or in all lines */
static void change_each(unsigned y)
{
	const unsigned way = is.each < 9 ? is.each : 1 + below(8), near = y + below(40), which = below(2);
	unsigned n = 1 + below(4), at = place_shown(which, near > 15 ? near - 15 : 0) & 0x7fff;
	uint16_t to[40];

	switch (way) {
	case 1: set_word((((below(3) ? md.vram[at] : is.named) & 0x7ffu) << 4) + below(16), word()); break;
	case 2: set_word(at, is.named = below(2) ? random_name() : md.vram[at] ^ 1u); break;
	case 3: set_vscroll(below(8) ? which : below(40), below(3) ? md.vdp.vsram[which] + 1u : word()); break;
	case 4:							/* a pattern of a sprite */
		at = sprites_at() + 4 * below(80) + 2;
		set_word(((md.vram[at & 0x7fff] & 0x7ffu) << 4) + below(256), word());
		break;
	case 5:
		for (at = word(); n--; at++)
			set_colour(at & 63, word());
		break;
	case 6: set_register(ONE_OF(0, 2, 3, 4, 5, 7, 16, 17), is.split_to[y & 1]); break;
	case 7:							/* a DMA, often of what is there */
		n = below(4) ? 9 : 1 + below(40);
		for (unsigned i = 0; i < n; i++)
			to[i] = (uint16_t)(below(2) ? md.vram[(is.dma + i) & 0x7fff] :
					   is.each == 7 ? random_name() : word());
		if (below(2))
			set_words(is.dma, n, to);
		else
			for (unsigned i = 0; i < n; i++)
				set_word(is.dma + i, to[i]);
		is.dma += n;
		if (!below(100))
			is.dma = below(3) ? table_of(below(3)) + 64 * (y >> 3) : word();
		break;
	case 8: random_sprite(below(80), word()); break;
	}
}
/* all colours are the same one, as far as register 0 lets their bits count */
static void set_one_colour(void)
{
	const unsigned c = below(2) ? 0 : word(), more = md.vdp.reg[0] & 4 ? 0 : 0xccc;

	for (unsigned i = 0; i < 64; i++)
		set_colour(i, c ^ (word() & more));
}

static uint16_t drawn[LINES_MOST];	/* of each line: so many dots are the same in both pictures */

/* what vdp.c does at the left edge of a line */
static void line(unsigned y)
{
	const unsigned width = md.vdp.reg[12] & 1 ? 320 : 256;

	for (unsigned i = 0; i < 2; i++) {
		unsigned x = is.scroll_x[i];

		switch (is.scroll_way) {
		case 1: x += (y >> 3) * (y >> 3) * (3 + i); break;
		case 2: x += y * (1 + i) >> 1; break;
		case 3: x = below(3) ? md.vdp.scroll[i] : word(); break;
		case 4: x += is.wave[(y >> i) & 31]; break;
		}
		if (md.vdp.reg[1] & 0x40)
			md.vdp.scroll[i] = yard.vdp.scroll[i] = (uint16_t)x;
		scrolled[y][i] = md.vdp.scroll[i];
	}
	if (!y) {
		md_width = (uint16_t)width;
		md_lines = (uint16_t)is.lines;
	} else if (width > md_width) {
		for (unsigned i = 0; i < y; i++) {
			memset(&md_picture[i][md_width], 0, (width - md_width) * sizeof(**md_picture));
			memset(&yard_picture[i][md_width], 0, (width - md_width) * sizeof(**yard_picture));
			drawn[i] = (uint16_t)width;
		}
		md_width = (uint16_t)width;
	}
	picture_line(y);
	yard_line(y);
	if (!md_blind)
		drawn[y] = md_width;
}

static uint16_t on_the_screen(uint16_t c)
{
	return (uint16_t)(md_rgb[0][c & 15] + md_rgb[1][c >> 4 & 15] + md_rgb[2][c >> 8]);
}

/* in all lines, also in those that this picture did not draw.  x, y: the first one */
static int wrong_dots(unsigned *x, unsigned *y)
{
	int n = 0;

	for (unsigned i = 0; i < is.lines; i++)
		for (unsigned k = 0; k < md_width && k < drawn[i]; k++)
			if (md_picture[i][k] != on_the_screen(yard_picture[i][k]) && !n++)
				*x = k, *y = i;
	return n;
}

/* the layers of a dot, to find out what went wrong */
static void explain(unsigned x, unsigned y)
{
	uint8_t a[EDGE + 320 + EDGE], b[EDGE + 320 + EDGE], w[EDGE + 320 + EDGE], s[320] = { 0 };

	width = yard.vdp.reg[12] & 1 ? 320 : 256;
	tall = (yard.vdp.reg[12] & 6) == 6 ? 4 : 3;
	row = tall == 4 ? 2 * y + yard.vdp.field : y;
	sprites(s);
	plane(a, 0);
	memcpy(w, a, sizeof(w));
	window(w, y);
	plane(b, 1);
	printf("  if nothing has changed since: A %02x, with window %02x, B %02x, sprites %02x\n",
	       a[EDGE + x], w[EDGE + x], b[EDGE + x], x < 320 ? s[x] : 0);
}

/* a state comes, in the middle of a picture.  Gives back the first line of it that is drawn */
static unsigned new_state(void)
{
	static md_t state;

	for (unsigned y = 0, end = below(40); y < end; y++)
		line(y);
	memcpy(&state, &yard, sizeof(md));
	random_story();
	line(0);
	painter_finish();			/* now the painter knows another game */
	memcpy(&md, &state, sizeof(md));
	memcpy(&yard, &state, sizeof(md));
	painter_loaded();
	md.vdp.masked = yard.vdp.masked = (uint8_t)below(3);
	return below(3) ? 0 : below(is.lines);
}
/* The lines from <= y < end, in front of line wide with 32 cells.  Gives back if the flags were wrong in between */
static int some_lines(uint32_t number, unsigned n, unsigned from, unsigned end, unsigned wide, unsigned changes)
{
	for (unsigned y = from; y < end; y++) {
		if (is.split && (!y || y == is.split))
			split(y != 0);
		if (wide && y == wide)
			set_register(12, md.vdp.reg[12] | 1);
		if (is.colour)
			set_colour(is.colour, y << 4);
		if (is.one_colour && y == is.one_from)
			set_one_colour();
		if (is.one_colour == 2 && y > is.one_from && y < is.one_to && !below(16)) {
			if (below(3))
				set_colour(below(2) ? below(64) : below(4) + 60, word());
			else
				set_one_colour();
			set_word(word(), word());
		}
		if (is.one_colour && y == is.one_to)
			for (unsigned k = below(2) ? 1 : 16, i = word(); k--; i++)
				set_colour(i & 63, word());
		if (is.each)
			change_each(y);
		if (is.moving && y) {
			is.line = y, is.near = 60;
			random_sprite(y % 80, y % 80 + 1);
		}
		if (changes && y && below(is.lines) < changes) {
			unsigned k = below(4) ? 1 : below(12);

			while (k--)
				change(y);
		}
		line(y);
		if (!below(is.changes ? 40 : 400)) {
			painter_flags();
			if (md.vdp.over != yard.vdp.over || md.vdp.hit != yard.vdp.hit) {
				printf("story %u, picture %u: flags at line %u: %d %d, should be %d %d\n",
				       number, n, y, md.vdp.over, md.vdp.hit, yard.vdp.over, yard.vdp.hit);
				return 1;
			}
			if (below(4))
				md.vdp.over = md.vdp.hit = yard.vdp.over = yard.vdp.hit = 0;
		}
	}
	return 0;
}
static int is_wrong(uint32_t number, unsigned n, unsigned from, unsigned end)
{
	unsigned x = 0, y = 0;
	int bad = wrong_dots(&x, &y);

	if (bad)
		printf("story %u, picture %u: %d dots differ, first %u in line %u: %04x, should be %04x\n",
		       number, n, bad, x, y, md_picture[y][x], on_the_screen(yard_picture[y][x]));
	if (memcmp(&md, &yard, sizeof(md))) {
		unsigned at = 0;

		while (((uint8_t *)&md)[at] == ((uint8_t *)&yard)[at])
			at++;
		printf("story %u, picture %u: the machine differs at %x: over %d %d hit %d %d masked %d %d\n",
		       number, n, at, md.vdp.over, yard.vdp.over, md.vdp.hit, yard.vdp.hit, md.vdp.masked,
		       yard.vdp.masked);
		bad++;
	}
	if (bad) {
		printf("  regs 0 1: %02x %02x, 11 12: %02x %02x, 16-18: %02x %02x %02x, lines %u-%u, seen %d\n",
		       md.vdp.reg[0], md.vdp.reg[1], md.vdp.reg[11], md.vdp.reg[12], md.vdp.reg[16],
		       md.vdp.reg[17], md.vdp.reg[18], from, end, !md_blind);
		explain(x, y);
	}
	return bad;
}
static void between_two_pictures(void)
{
	if (!below(6))
		random_sprite(below(80), below(80));
	if (!below(3))
		set_colour(below(4) ? below(64) : md.vdp.reg[7] & 0x3f, word());
	for (unsigned k = !below(3) ? 0 : is.still ? 1 : below(4) ? below(6) : below(60); k--; )
		change(is.lines);
	if (is.split && !below(3))
		is.split = 1 + (is.split + below(7) - 3) % 220;
	if (md.vdp.reg[12] & 2)
		md.vdp.field = yard.vdp.field = (uint8_t)!md.vdp.field;
	if (!is.still && below(4))		/* most things go on */
		is.scroll_x[0] += below(3), is.scroll_x[1] += below(3);
	for (unsigned k = is.scroll_way != 4 || below(3) ? 0 : 1 + below(6); k--; )
		is.wave[below(32)] += (uint16_t)(1 + below(300));
}

static int story(uint32_t number)
{
	unsigned pictures, plain, there = 0;	/* there: so many lines of the next picture came with the one before */

	seed = number * 2654435761u | 1;
	for (unsigned i = 0; i < 8; i++)
		rnd();
	plain = below(4);
	for (unsigned i = 0; i < 16; i++) {
		md_rgb[0][i] = (uint16_t)(plain ? i : (i * 31 + 7) / 15 << 11);
		md_rgb[1][i] = (uint16_t)(plain ? i << 4 : (i * 63 + 7) / 15 << 5);
		md_rgb[2][i] = (uint16_t)(plain ? i << 8 : (i * 31 + 7) / 15);
	}
	memset(&md, 0, sizeof(md));
	memset(&yard, 0, sizeof(yard));
	memset(&md_shown, 0, sizeof(md_shown));
	memset(yard_picture, 0, sizeof(yard_picture));
	for (unsigned y = 0; y < LINES_MOST; y++)
		drawn[y] = 320;
	painter_loaded();
	random_story();
	pictures = 1 + below(is.still ? 20 : 6);
	for (unsigned n = 0; n < pictures; n++) {
		unsigned from = there, end = is.lines, wide = 0, changes = below(3) ? is.changes : 0;
		uint32_t own;

		is.one_from = below(4) ? 0 : below(400);
		is.one_to = is.one_from + below(400);
		there = 0;
		if (!from && !below(16))
			from = new_state();
		md_blind = !below(6);
		if (!below(8))				/* a picture may end before all its lines are there */
			end = from + below(is.lines - from) + 1;
		if (is.narrow && !from) {
			wide = below(3) ? 0 : 1 + below(100);
			set_register(12, wide ? md.vdp.reg[12] & ~1u : md.vdp.reg[12] | 1u);
		}
		if (!from)
			md_width = md.vdp.reg[12] & 1 ? 320 : 256;
		own = seed;
		if (is.again)
			seed = is.again;
		if (some_lines(number, n, from, end, wide, changes))
			return 1;
		if (is.again)
			seed = own;
		if (!below(8))				/* a DMA may go on before anybody looks */
			for (unsigned k = below(20); k--; )
				change(is.lines);
		if (!below(10) && end == is.lines) {	/* and even longer */
			between_two_pictures();
			there = 1 + below(below(2) ? 8 : 200);
			if (some_lines(number, n, 0, there, 0, changes))
				return 1;
		}
		painter_finish();
		if (is_wrong(number, n, from, end))
			return 1;
		if (!there) {
			between_two_pictures();
			if (!below(16)) {
				is.lines = is.lines == 224 ? 240 : 224;
				if (md.vdp.lines)
					md.vdp.lines = yard.vdp.lines = (uint8_t)is.lines;
			}
		}
		if (!below(16))
			painter_flags();
		md.vdp.over = yard.vdp.over;
		md.vdp.hit = yard.vdp.hit;
	}
	return 0;
}

int main(int n, char **v)
{
	unsigned stories = n > 1 ? (unsigned)strtoul(v[1], NULL, 0) : 2000, wrong = 0;
	uint32_t from = n > 2 ? (uint32_t)strtoul(v[2], NULL, 0) : 1;

	for (unsigned i = 0; i < stories && wrong < 10; i++)
		wrong += (unsigned)story(from + i);
	printf("%u stories, %u wrong\n", stories, wrong);
	return wrong != 0;
}
