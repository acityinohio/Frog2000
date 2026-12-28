/* SPDX-License-Identifier: MIT
 *
 * ppu.c: draws a line of the picture: backgrounds, sprites, windows, colour math.
 *
 * Sources: Fullsnes, the pages "SNES PPU ..." (control, BG control, rotation/scaling, sprites, video memory,
 * palette, window, colour math, resolution, background priority chart); the Super Famicom Development Wiki,
 * "Backgrounds" (offset per tile, high resolution), "Sprites", "Windows" and "Rendering the Screen" (mosaic,
 * colour math in high resolution).  No source of an emulator was read for it.
 *
 * A line is drawn in one go, with the state at the moment when its first dot is sent.  Each pixel is worked out
 * for itself from the registers: that is slow and easy to check.
 */
#include <string.h>
#include "snes.h"

uint16_t snes_picture[SCREEN_ROWS][512];
uint16_t snes_newest[SCREEN_ROWS / 2];
uint8_t snes_bright[SCREEN_ROWS];
uint8_t snes_blind, snes_wide, snes_alone;

enum { OBJ = 4, BACKDROP = 5 };			/* layers: 0-3 are BG1-BG4 */

typedef struct {
	uint16_t colour;			/* 15 bits: 0bbbbbgggggrrrrr */
	uint8_t front;				/* place in the order, the highest is seen; 0: nothing here */
	uint8_t math;				/* sprites: may take part in colour math */
} dot_t;

/* [0]: what the second screen sees, [1]: what the main screen sees.  They differ only in modes 5 and 6, where a
 * background has two pixels in each dot. */
static dot_t bg[4][2][256], obj[256];

static uint16_t palette(unsigned i) { return (uint16_t)((sn.cgram[i * 2] | sn.cgram[i * 2 + 1] << 8) & 0x7fff); }
static uint16_t vword(unsigned a) { return (uint16_t)(sn.vram[(a & 0x7fff) * 2] | sn.vram[(a & 0x7fff) * 2 + 1] << 8); }
static uint16_t direct(unsigned c, unsigned p)		/* BBGGGRRR and three lower bits bgr */
{
	return (uint16_t)((c & 7) << 2 | (p & 1) << 1 | (c >> 3 & 7) << 7 | (p >> 1 & 1) << 6 | (c >> 6) << 13 | (p >> 2) << 12);
}

/* bits of a colour in each mode; 0: no such background */
static const uint8_t depth[8][4] = {
	{ 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 }, { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 }
};
/* the order from back to front; [priority of the tile] */
static const uint8_t order_01[4][2] = { { 8, 11 }, { 7, 10 }, { 2, 5 }, { 1, 4 } };
static const uint8_t order_27[2][2] = { { 5, 11 }, { 2, 8 } };
static const uint8_t order_obj[4] = { 3, 6, 9, 12 };

/* ---------------------------------------------------------------- backgrounds */

/* the entry of the map for a place in a background; w and h: size of its tiles */
static uint16_t map_entry(int n, unsigned x, unsigned y, unsigned w, unsigned h)
{
	unsigned sc = sn.reg[0x07 + n], a = (sc & 0xfc) << 8;

	x /= w;
	y /= h;
	a += (y & 31) << 5 | (x & 31);
	if (sc & 1 && x & 32)
		a += 0x400;
	if (sc & 2 && y & 32)
		a += sc & 1 ? 0x800 : 0x400;
	return vword(a);
}

/* a pixel of background n; in modes 5 and 6 x counts half dots */
static dot_t bg_pixel(int n, unsigned x, unsigned y)
{
	unsigned mode = sn.reg[0x05] & 7, bits = depth[mode][n], big = sn.reg[0x05] >> (4 + n) & 1;
	unsigned w = big || mode >= 5 ? 16 : 8, h = big ? 16 : 8;
	unsigned e = map_entry(n, x, y, w, h), tile = e & 0x3ff, pal = e >> 10 & 7, c = 0, a;
	dot_t d = { 0, 0, 0 };

	x &= w - 1;
	y &= h - 1;
	if (e & 0x4000)
		x ^= w - 1;
	if (e & 0x8000)
		y ^= h - 1;
	tile = (tile + (x >> 3) + (y >> 3) * 16) & 0x3ff;
	a = ((sn.reg[0x0b + n / 2] >> 4 * (n & 1) & 15u) << 12) + tile * bits * 4 + (y & 7);
	for (unsigned i = 0; i < bits; i += 2) {
		unsigned two = vword(a + i * 4) >> (7 - (x & 7));

		c |= ((two & 1) | (two >> 7 & 2)) << i;
	}
	if (!c)
		return d;
	if (bits == 8 && sn.reg[0x30] & 1)
		d.colour = direct(c, pal);
	else
		d.colour = palette(bits == 8 ? c : bits == 4 ? pal * 16 + c : pal * 4 + c + (mode ? 0 : (unsigned)n * 32));
	d.front = mode < 2 ? order_01[n][e >> 13 & 1] : order_27[n][e >> 13 & 1];
	if (mode == 1 && n == 2 && e & 0x2000 && sn.reg[0x05] & 8)
		d.front = 13;
	return d;
}

/* modes 2, 4 and 6: BG3 holds other scroll values for each column of 8 dots but the first */
static void column_offset(int n, unsigned x, unsigned y, unsigned *at_x, unsigned *at_y)
{
	unsigned mode = sn.reg[0x05] & 7, fine = sn.scroll[n * 2] & 7, column = (x + fine) >> 3, valid = 0x2000u << n;
	unsigned size = sn.reg[0x05] & 0x40 ? 16 : 8, bx, by = sn.scroll[5], ex, ey;

	if (!column)
		return;
	bx = (column - 1) * 8 + (sn.scroll[4] & ~7u);
	ex = map_entry(2, bx, by, size, size);
	ey = map_entry(2, bx, by + 8, size, size);
	if (mode == 4) {			/* one value; its highest bit says for which direction */
		ey = ex & 0x8000 ? ex : 0;
		ex = ex & 0x8000 ? 0 : ex;
	}
	if (ex & valid)
		*at_x = column * 8 + (ex & 0x3f8) + ((x + fine) & 7);
	if (ey & valid)
		*at_y = y + (ey & 0x3ff);
}

static void bg_line(int n)
{
	unsigned mode = sn.reg[0x05] & 7, size = (sn.reg[0x06] >> 4) + 1u, mosaic = sn.reg[0x06] >> n & 1;
	unsigned hires = mode == 5 || mode == 6, laced = hires && sn.reg[0x33] & 1;
	unsigned line = mosaic ? sn.mosaic_from : sn.v;

	for (unsigned i = 0; i < 256; i++) {
		unsigned x = mosaic ? i - i % size : i, y = line, at_x = x + sn.scroll[n * 2], at_y;

		if (laced)			/* the two pictures show every other line */
			y = y * 2 + (mosaic ? 0u : sn.field);
		at_y = y + sn.scroll[n * 2 + 1];
		if (mode == 2 || mode == 4 || mode == 6)
			column_offset(n, x, y, &at_x, &at_y);
		if (hires) {
			bg[n][0][i] = bg_pixel(n, at_x * 2, at_y);
			bg[n][1][i] = mosaic ? bg[n][0][i] : bg_pixel(n, at_x * 2 + 1, at_y);
		} else
			bg[n][0][i] = bg[n][1][i] = bg_pixel(n, at_x, at_y);
	}
}

/* ---------------------------------------------------------------- mode 7 */

static int cut13(int v)			/* a difference of two places, as the chip holds it: bits 10-12 are the sign */
{
	return v < 0 ? v | 0x1c00 : v & ~0x1c00;
}
#ifdef GATE		/* test/games.py: as the present core does it, so that everything else can be compared */
static int no_fraction(int v) { return v; }
#else
static int no_fraction(int v) { return v & ~63; }
#endif

/* n is 0 for BG1 and 1 for the second layer (EXTBG), which takes the highest bit of a pixel as its priority */
static void mode7_line(int n)
{
	const int16_t *m = sn.m7;
	unsigned size = (sn.reg[0x06] >> 4) + 1u, flip = sn.reg[0x1a];
	unsigned mosaic_y = sn.reg[0x06] & 1, mosaic_x = sn.reg[0x06] >> n & 1;	/* BG2 asks both bits */
	int ox = cut13(m[6] - m[4]), oy = cut13(m[7] - m[5]);
	int y = mosaic_y ? sn.mosaic_from : sn.v;
	int x0, y0;

	if (flip & 2)
		y ^= 255;
	x0 = no_fraction(m[0] * ox) + no_fraction(m[1] * oy) + no_fraction(m[1] * y) + m[4] * 256;
	y0 = no_fraction(m[2] * ox) + no_fraction(m[3] * oy) + no_fraction(m[3] * y) + m[5] * 256;
	for (unsigned i = 0; i < 256; i++) {
		int x = (int)(mosaic_x ? i - i % size : i), px, py;
		unsigned tile, c = 0;
		dot_t d = { 0, 0, 0 };

		if (flip & 1)
			x ^= 255;
		px = (x0 + m[0] * x) >> 8;
		py = (y0 + m[2] * x) >> 8;
		tile = sn.vram[((unsigned)(py >> 3 & 127) * 128 + (unsigned)(px >> 3 & 127)) * 2];
		if ((px | py) & ~1023 && flip & 0x80) {
			if (flip & 0x40)
				tile = 0;
			else
				tile = 256;	/* nothing outside */
		}
		if (tile < 256)
			c = sn.vram[(tile * 64 + (unsigned)(py & 7) * 8 + (unsigned)(px & 7)) * 2 + 1];
		if (n) {
			d.front = order_27[1][c >> 7];
			c &= 127;
			d.colour = palette(c);
		} else {
			d.front = order_27[0][0];
			d.colour = sn.reg[0x30] & 1 ? direct(c, 0) : palette(c);
		}
		if (!c)
			d.front = 0;
		bg[n][0][i] = bg[n][1][i] = d;
	}
}

/* ---------------------------------------------------------------- sprites */

static void obj_line(void)
{
	static const uint8_t wide[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
	static const uint8_t high[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 32, 64 }, { 32, 32 } };
	unsigned sel = sn.reg[0x01], first = sn.reg[0x03] & 0x80 ? sn.oam_addr >> 2 & 127u : 0;
	unsigned small = sn.reg[0x33] & 2;		/* half as high, twice as fine */
	uint8_t range[32];
	int in = 0, tiles = 0;

	memset(obj, 0, sizeof(obj));
	for (unsigned i = 0; i < 128; i++) {
		unsigned k = (first + i) & 127, more = sn.oam[512 + k / 4] >> (k & 3) * 2;
		int x = sn.oam[k * 4] - (more & 1 ? 256 : 0), w = wide[sel >> 5][more >> 1 & 1], h = high[sel >> 5][more >> 1 & 1];
		unsigned row = (sn.v - 1u - sn.oam[k * 4 + 1]) & 255;

		if (row >= (unsigned)h >> (small ? 1 : 0) || (x != -256 && x <= -w))
			continue;
		if (in == 32) {
			sn.obj_over |= 0x40;
			break;
		}
		range[in++] = (uint8_t)k;
	}
	/* the last of them first: each one covers those before it, and when there are too many tiles, the first of
	 * them are the ones that are missing */
	while (in--) {
		unsigned k = range[in], more = sn.oam[512 + k / 4] >> (k & 3) * 2, at = sn.oam[k * 4 + 3];
		int x = sn.oam[k * 4] - (more & 1 ? 256 : 0), w = wide[sel >> 5][more >> 1 & 1];
		unsigned row = (sn.v - 1u - sn.oam[k * 4 + 1]) & 255, tile = sn.oam[k * 4 + 2];

		if (small)
			row = row * 2 + sn.field;
		if (at & 0x80)				/* one that is higher than wide turns each half for itself */
			row ^= (unsigned)w - 1;
		for (int t = 0; t < w; t += 8) {
			int left = x + t;
			unsigned col = (unsigned)(at & 0x40 ? w - 8 - t : t) >> 3, a, low, high_;

			if (x != -256 && (left <= -8 || left >= 256))
				continue;
			if (tiles++ == 34) {
				sn.obj_over |= 0x80;
				return;
			}
			a = ((tile + (row >> 3) * 16) & 0xf0) | ((tile + col) & 15);
			a = ((sel & 7u) << 13) + a * 16 + (at & 1 ? ((sel >> 3 & 3u) + 1) << 12 : 0) + (row & 7);
			low = vword(a);
			high_ = vword(a + 8);
			for (int p = 0; p < 8; p++) {
				int s = at & 0x40 ? p : 7 - p;
				unsigned c = (low >> s & 1) | (low >> (s + 8) & 1) << 1 | (high_ >> s & 1) << 2 | (high_ >> (s + 8) & 1) << 3;

				if (!c || left + p < 0 || left + p > 255)
					continue;
				obj[left + p].colour = palette(128 + (at >> 1 & 7u) * 16 + c);
				obj[left + p].front = order_obj[at >> 4 & 3];
				obj[left + p].math = (at & 8) != 0;
			}
		}
	}
}

/* ---------------------------------------------------------------- windows, both screens, colour math */

/* select: 4 bits of 2123-5, logic: 2 bits of 212A-B */
static int in_window(unsigned select, unsigned logic, unsigned x)
{
	int one = (x >= sn.reg[0x26] && x <= sn.reg[0x27]) ^ (int)(select & 1);
	int two = (x >= sn.reg[0x28] && x <= sn.reg[0x29]) ^ (int)(select >> 2 & 1);

	if (!(select & 8))
		return select & 2 ? one : 0;
	if (!(select & 2))
		return two;
	switch (logic & 3) {
	case 0: return one | two;
	case 1: return one & two;
	case 2: return one ^ two;
	default: return !(one ^ two);
	}
}

/* what is in front on one of the screens (which: 0 second, 1 main); the layer, or BACKDROP */
static int front(int which, unsigned x, unsigned hidden, dot_t *d)
{
	unsigned on = sn.reg[which ? 0x2c : 0x2d] & ~(sn.reg[which ? 0x2e : 0x2f] & hidden);
	int layer = BACKDROP;

	d->front = 0;
	for (int n = 0; n < 5; n++) {
		const dot_t *o = n == OBJ ? &obj[x] : &bg[n][which][x];

		if (on >> n & 1 && o->front > d->front) {
			*d = *o;
			layer = n;
		}
	}
	return layer;
}

static uint16_t math(unsigned a, unsigned b, int half)
{
	unsigned r = 0;

	for (int s = 0; s < 15; s += 5) {
		int p = (int)(a >> s & 31), q = (int)(b >> s & 31);

		p = sn.reg[0x31] & 0x80 ? p - q : p + q;
		if (half)
			p >>= 1;
		r |= (unsigned)(p < 0 ? 0 : p > 31 ? 31 : p) << s;
	}
	return (uint16_t)r;
}
static int region(unsigned v, int inside) { return v == 3 || (v == 1 && !inside) || (v == 2 && inside); }

static void mix_line(uint16_t *to)
{
	unsigned mode = sn.reg[0x05] & 7, w = sn.reg[0x30], add = sn.reg[0x31];
	int hires = mode == 5 || mode == 6 || sn.reg[0x33] & 8;
	/* how the main dot before was treated: the second screen follows it in high resolution */
	int did = 0, black = 0, halved = 0, fixed = 0;
	uint16_t before = 0;

	for (unsigned x = 0; x < 256; x++) {
		unsigned hidden = 0;
		int layer, inside;
		dot_t m, s;

		for (unsigned n = 0; n < 4; n++)
			hidden |= (unsigned)in_window(sn.reg[0x23 + n / 2] >> (n & 1) * 4, sn.reg[0x2a] >> n * 2, x) << n;
		hidden |= (unsigned)in_window(sn.reg[0x25], sn.reg[0x2b], x) << OBJ;
		inside = in_window(sn.reg[0x25] >> 4, sn.reg[0x2b] >> 2, x);
		layer = front(1, x, hidden, &m);
		if (layer == BACKDROP)
			m.colour = palette(0);
		if (front(0, x, hidden, &s) == BACKDROP)
			s.colour = hires ? palette(0) : sn.fixed;

		if (hires) {
			uint16_t c = black ? 0 : s.colour;

			to[x * 2] = did ? math(c, fixed ? sn.fixed : before, halved) : c;
		}
		before = m.colour;
		black = region(w >> 6, inside);
		if (black)
			m.colour = 0;
		/* 2130, bits 4-5: always, inside, outside, never */
		did = add >> layer & 1 && !(layer == OBJ && !m.math) &&
		      ((w >> 4 & 3) == 0 || ((w >> 4 & 3) == 1 && inside) || ((w >> 4 & 3) == 2 && !inside));
		fixed = !(w & 2) || !s.front;
		halved = add & 0x40 && !black && !(w & 2 && !s.front);
		to[x * 2 + 1] = did ? math(m.colour, fixed ? sn.fixed : s.colour, halved) : m.colour;
		if (!hires)
			to[x * 2] = to[x * 2 + 1];
	}
}

/* ---------------------------------------------------------------- a line */

#ifdef NO_PICTURE	/* for tests that only look at the processors: many times faster */
void ppu_line(void) { }
#else
void ppu_line(void)
{
	unsigned mode = sn.reg[0x05] & 7, row = (sn.v - 1u) * 2, laced = sn.reg[0x33] & 1;
	uint16_t line[512];
	/* one long DMA can end after the first lines of the next picture; somebody may want to see that one */
	int blind = snes_blind && !sn.frame_done;

	if (sn.v == 1)
		snes_wide = 0;
	/* a new size of the mosaic waits until the present block is over */
	if (sn.v == 1 || sn.v - sn.mosaic_from >= sn.mosaic_size) {
		sn.mosaic_from = sn.v;
		sn.mosaic_size = (uint8_t)((sn.reg[0x06] >> 4) + 1);
	}
	if (sn.reg[0x00] & 0x80)
		memset(line, 0, sizeof(line));
	else if (blind)
		obj_line();			/* a program can ask for its two flags */
	else {
		snes_wide |= mode == 5 || mode == 6 || sn.reg[0x33] & 8;
		memset(bg, 0, sizeof(bg));
		if (mode == 7) {
			mode7_line(0);
			if (sn.reg[0x33] & 0x40)
				mode7_line(1);
		} else
			for (int n = 0; n < 4; n++)
				if (depth[mode][n])
					bg_line(n);
		obj_line();
		mix_line(line);
	}
	if (blind)
		return;
	/* two rows for each line; with interlace one of them is from the picture before, if there was one */
	snes_newest[sn.v - 1] = (uint16_t)(row + (laced && sn.field));
	for (unsigned i = 0; i < 2; i++)
		if (!laced || snes_alone || i == sn.field) {
			memcpy(snes_picture[row + i], line, sizeof(line));
			snes_bright[row + i] = sn.reg[0x00] & 0x80 ? 0 : sn.reg[0x00] & 15;
		}
}
#endif
