/* SPDX-License-Identifier: MIT
 *
 * picture4.c: a line of the picture of the Master System and the Game Gear: "mode 4" with 192, 224 or 240 lines, and
 * the four modes of the TMS9918A, which the chip was made from.
 *
 * Written from: facts/sms.md, parts 5, 7, 8 and 9.  They come from Sega's manuals of the Mark III and the Game Gear,
 * Texas Instruments' data manual of the TMS9918A, and Charles MacDonald's documentation of the chip.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - A line is drawn as a whole, at its left edge.  What a program changes while the line is on its way shows from the
 *   next line on.  The console shows it from the dot where the beam is (Open 16).
 * - It is the later chip (Master System 2, Game Gear): it has 224 and 240 lines, doubles all sprites of a line in both
 *   directions, and the lower bits of registers 2, 5 and 6 do nothing.  One thing of the first chip is here because a
 *   game needs it, Y's of Japan: bit 0 of register 2 is a mask of the table of names (fact 7.14).  Japanese games get
 *   it: they were made for machines with that chip, so they cannot need the other behaviour.  cart.c says which.
 * - In mode 4 only dots inside the picture count for "two sprites touched", those under the hidden left column and
 *   under the background too.  Nobody says what overlaps beside the picture do there; in the old modes TMS says that
 *   they count.
 * - With the display off no sprite is looked at, so no flags come (seen by Kabuto on the Genesis only).
 * - The dots at the left that scrolling leaves free show the border colour (fact 7.12).  MacDonald saw dots of sprite 0
 *   there too and found no rule; they are not here.
 * - The old modes: the Master System has fixed colours for them, but no source says which.  They are those of the
 *   TMS9918A here, calculated from its table of brightness and colour differences.  If more than one of the bits M1,
 *   M2, M3 is set, text goes before multicolour before Graphics II.
 */
#include <string.h>
#include "md.h"

#define VRAM ((const uint8_t *)md.vram)

enum { BORDER = 16, FRONT = 0x80 };	/* in a dot of the background: the palette of the sprites; before the sprites */

/* A line on its way: for each dot which of the 32 colours the background has, and the colour of a sprite, 0: none */
typedef struct { uint8_t back[256], sprite[256]; } dots_t;

/* ---------------------------------------------------------------- mode 4 */

/* dot n of the four bytes of a line of a character: each byte has one bit of the colour (fact 7.2) */
static unsigned dot4(const uint8_t *p, unsigned n)
{
	unsigned at = 7 - n;

	return (p[0] >> at & 1) | (p[1] >> at & 1) << 1 | (p[2] >> at & 1) << 2 | (p[3] >> at & 1) << 3;
}

static void back4(unsigned y, dots_t *d)
{
	const uint8_t *reg = md.vdp.reg;
	unsigned high = md.vdp.lines != 192, border = BORDER | (reg[7] & 15);
	unsigned base = high ? (reg[2] & 0x0cu) << 10 | 0x700 : (reg[2] & 0x0eu) << 10;		/* facts 5.1, 5.6 */
	unsigned scroll = reg[0] & 0x40 && y < 16 ? 0 : md.vdp.scroll_x, fine = scroll & 7;	/* fact 7.8 */

	memset(d->back, (int)border, fine);		/* fact 7.12 */
	for (unsigned column = 0; column < 32; column++) {
		unsigned row = reg[0] & 0x80 && column >= 24 ? y : y + md.vdp.scroll_y;		/* fact 7.9 */
		unsigned at, name, from;

		row = high ? row & 255 : row % 224;
		at = base + (row >> 3) * 64 + ((column - (scroll >> 3)) & 31) * 2;
		if (cart.first_chip && !high && !(reg[2] & 1))
			at &= ~0x400u;			/* fact 7.14 */
		name = VRAM[at] | (unsigned)VRAM[at + 1] << 8;		/* ---p cvhn nnnn nnnn */
		from = (name & 0x1ff) * 32 + ((row & 7) ^ (name & 0x400 ? 7 : 0)) * 4;
		for (unsigned n = 0; n < 8 && fine + column * 8 + n < 256; n++) {
			unsigned colour = dot4(VRAM + from, name & 0x200 ? 7 - n : n);

			d->back[fine + column * 8 + n] = (uint8_t)(colour | (name >> 7 & 0x10) |
								   (name & 0x1000 && colour ? FRONT : 0));
		}
	}
	if (reg[0] & 0x20) {	/* fact 7.10: over the sprites, too */
		memset(d->back, (int)border, 8);
		memset(d->sprite, 0, 8);
	}
}

static void sprites4(unsigned y, dots_t *d)
{
	const uint8_t *reg = md.vdp.reg, *table = VRAM + ((reg[5] & 0x7eu) << 7);
	unsigned zoom = reg[1] & 1, tall = reg[1] & 2 ? 16 : 8, found = 0;

	for (unsigned i = 0; i < 64; i++) {
		unsigned row = (y - table[i] - 1) & 255, name = table[0x81 + 2 * i];
		int x = table[0x80 + 2 * i] - (reg[0] & 8);
		const uint8_t *from;

		if (table[i] == 0xd0 && md.vdp.lines == 192)	/* facts 8.4, 8.15 */
			break;
		if (row >= tall << zoom)
			continue;
		if (found++ == 8) {
			md.vdp.flags |= 0x40;
			break;
		}
		if (tall == 16)
			name &= 0xfe;
		from = VRAM + ((reg[6] & 4u) << 11) + name * 32 + (row >> zoom) * 4;
		for (int n = 0; n < 8 << zoom; n++) {
			unsigned colour = dot4(from, (unsigned)n >> zoom);

			if (!colour || x + n < 0 || x + n > 255)
				continue;
			if (d->sprite[x + n])
				md.vdp.flags |= 0x20;
			else
				d->sprite[x + n] = (uint8_t)colour;
		}
	}
}

/* ---------------------------------------------------------------- the modes of the TMS9918A (part 9) */

enum { TEXT = 0x10, MULTICOLOUR = 0x08, GRAPHICS2 = 0x02 };	/* M1, M2 in register 1, M3 in register 0 */

static void back_old(unsigned y, dots_t *d)
{
	const uint8_t *reg = md.vdp.reg, *names = VRAM + ((reg[2] & 15u) << 10);
	const uint8_t *patterns = VRAM + ((reg[4] & 7u) << 11);
	unsigned row = y >> 3, line = y & 7, border = reg[7] & 15;

	if (reg[1] & TEXT) {		/* 40 characters of 6 dots, from dot 6 on */
		memset(d->back, (int)(BORDER | border), sizeof(d->back));
		for (unsigned n = 0; n < 240; n++) {
			unsigned bits = patterns[names[row * 40 + n / 6] * 8 + line];
			unsigned colour = bits << (n % 6) & 0x80 ? reg[7] >> 4 : border;

			d->back[6 + n] = (uint8_t)(BORDER | (colour ? colour : border));
		}
		return;
	}
	for (unsigned column = 0; column < 32; column++) {
		unsigned name = names[row * 32 + column], bits, colours;

		if (reg[1] & MULTICOLOUR) {	/* two squares, and always the same bits */
			bits = 0xf0;
			colours = patterns[name * 8 + (row & 3) * 2 + (line >> 2)];
		} else if (reg[0] & GRAPHICS2) {	/* each third of the picture has its own 256 characters */
			unsigned at = (row >> 3) * 0x800 + name * 8 + line;

			bits = VRAM[((reg[4] & 4u) << 11) + at];
			colours = VRAM[((reg[3] & 0x80u) << 6) + at];
		} else {
			bits = patterns[name * 8 + line];
			colours = VRAM[((unsigned)reg[3] << 6) + name / 8];
		}
		for (unsigned n = 0; n < 8; n++) {
			unsigned colour = bits << n & 0x80 ? colours >> 4 : colours & 15;

			d->back[column * 8 + n] = (uint8_t)(BORDER | (colour ? colour : border));
		}
	}
}

static void sprites_old(unsigned y, dots_t *d)
{
	enum { BESIDE = 40 };		/* x goes from -40 to 255 + 31 */
	const uint8_t *reg = md.vdp.reg, *s = VRAM + ((reg[5] & 0x7fu) << 7);
	unsigned zoom = reg[1] & 1, size = reg[1] & 2 ? 16 : 8, found = 0;
	uint8_t taken[BESIDE + 256 + 32] = { 0 };

	if (reg[1] & TEXT)
		return;
	for (unsigned i = 0; i < 32; i++, s += 4) {
		unsigned row = (y - s[0] - 1) & 255;
		int x = s[1] - (s[3] & 0x80 ? 32 : 0) - (reg[0] & 8);
		const uint8_t *from;

		if (s[0] == 0xd0)
			break;
		if (row >= size << zoom)
			continue;
		if (found++ == 4) {	/* the status has its number, too (fact 9.9) */
			md.vdp.flags |= (uint8_t)(0x40 | i);
			break;
		}
		from = VRAM + ((reg[6] & 7u) << 11) + (size == 16 ? s[2] & 0xfcu : s[2]) * 8 + (row >> zoom);
		for (int n = 0; n < (int)size << zoom; n++) {
			unsigned at = (unsigned)n >> zoom;	/* the right half lies 16 bytes on (fact 9.8) */

			if (!(from[at & 8 ? 16 : 0] << (at & 7) & 0x80))
				continue;
			if (taken[BESIDE + x + n])	/* also if it cannot be seen (fact 9.10) */
				md.vdp.flags |= 0x20;
			taken[BESIDE + x + n] = 1;
			if (x + n >= 0 && x + n < 256 && !d->sprite[x + n])
				d->sprite[x + n] = s[3] & 15;
		}
	}
}

/* ---------------------------------------------------------------- colours */

/* The 15 colours of the TMS9918A as 0000bbbbggggrrrr, from its data manual, table 2-3: brightness Y and the differences
 * R-Y and B-Y, in hundredths; 47 is no difference.  R and B follow at once, and G from Y = 0.30 R + 0.59 G + 0.11 B,
 * which is how brightness is shared out in colour television. */
static uint16_t old_colour(unsigned n)
{
	static const uint8_t table[16][3] = { { 0, 47, 47 }, { 0, 47, 47 }, { 53, 7, 20 }, { 67, 17, 27 },
		{ 40, 40, 100 }, { 53, 43, 93 }, { 47, 83, 30 }, { 73, 0, 70 }, { 53, 93, 27 }, { 67, 93, 27 },
		{ 73, 57, 7 }, { 80, 57, 17 }, { 47, 13, 23 }, { 53, 73, 67 }, { 80, 47, 47 }, { 100, 47, 47 } };
	int y = table[n][0], part[3];
	unsigned out = 0;

	part[0] = y + table[n][1] - 47;
	part[2] = y + table[n][2] - 47;
	part[1] = (100 * y - 30 * part[0] - 11 * part[2]) / 59;
	for (unsigned i = 0; i < 3; i++) {
		int v = part[i] < 0 ? 0 : part[i] > 100 ? 100 : part[i];

		out |= (unsigned)(v * 15 + 50) / 100 << 4 * i;
	}
	return (uint16_t)out;
}

static void palette(uint16_t to[32], unsigned mode4)
{
	for (unsigned i = 0; i < 32; i++) {
		unsigned c = md.vdp.cram[i];

		if (cart.machine == GAME_GEAR)		/* in the old modes it takes the colours 16 to 31 (fact 9.12) */
			to[i] = c & 0xfff;
		else if (mode4)				/* two bits each: 0, 5, 10, 15 */
			to[i] = (uint16_t)((c & 3) * 5 | (c >> 2 & 3) * 5 << 4 | (c >> 4 & 3) * 5 << 8);
		else
			to[i] = old_colour(i & 15);
	}
}

/* The colours of a line, as md_picture has them.  With FAST_PICTURE those are the colours of the screen, by md_rgb, which
 * is the same for all games of these machines: nobody has to go over all dots once more.  They are only made again if
 * something is another than in the line before */
static const uint16_t *colours_now(unsigned mode4)
{
	static uint16_t colours[32];
#ifdef FAST_PICTURE
	static struct { uint16_t cram[32]; uint8_t machine, mode; } of = { .mode = 0xff };

	if (of.mode == mode4 && of.machine == cart.machine && !memcmp(of.cram, md.vdp.cram, sizeof(of.cram)))
		return colours;
	memcpy(of.cram, md.vdp.cram, sizeof(of.cram));
	of.machine = (uint8_t)cart.machine;
	of.mode = (uint8_t)mode4;
	palette(colours, mode4);
	for (unsigned i = 0; i < 32; i++) {
		unsigned c = colours[i];

		colours[i] = (uint16_t)(md_rgb[0][c & 15] + md_rgb[1][c >> 4 & 15] + md_rgb[2][c >> 8 & 15]);
	}
#else
	palette(colours, mode4);
#endif
	return colours;
}

void picture4_line(unsigned y)
{
	const uint8_t *reg = md.vdp.reg;
	unsigned mode4 = reg[0] & 4, left = 0, top = 0;
	const uint16_t *colours;
	uint16_t *to;
	dots_t d;

	md.vdp.flags = 0;
	memset(d.sprite, 0, sizeof(d.sprite));
	if (reg[1] & 0x40)
		mode4 ? sprites4(y, &d) : sprites_old(y, &d);
	if (cart.machine == GAME_GEAR) {	/* the middle of the picture (fact 12.1) */
		left = 48;
		top = (md.vdp.lines - 144u) / 2;
	}
	if (md_blind || y - top >= md.vdp.lines - 2 * top)
		return;
	if (reg[1] & 0x40)
		mode4 ? back4(y, &d) : back_old(y, &d);
	else
		memset(d.back, BORDER | (reg[7] & 15), sizeof(d.back));
	colours = colours_now(mode4);
	to = md_picture[y - top];
	for (unsigned x = left; x < 256 - left; x++) {	/* fact 8.13 */
		unsigned back = d.back[x], sprite = d.sprite[x];

		*to++ = colours[sprite && !(back & FRONT) ? BORDER | sprite : back & 31];
	}
}
