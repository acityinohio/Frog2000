/* SPDX-License-Identifier: MIT
 *
 * picture.c: a line of the picture of the Genesis, from registers and memories as they are at that moment.
 *
 * Each layer is first drawn on a line of its own, cell by cell, a byte for each dot:
 *	bit 7 priority, bits 5-4 palette, bits 3-0 code; code 0 is transparent, but its priority still counts for shadow
 * Then the three lines are put together dot by dot, and the winner gets its colour.  The lines of the planes have 16
 * dots more at each side, so that scrolled cells need no clipping.  Without a picture (md_blind) only the line of the
 * sprites is drawn, because a game can read what happens there: too many sprites, two on one dot, no room left.
 *
 * Written from: facts/vdp.md, sections 4 and 8 to 12 (the numbers in the comments are its facts).  They rest on Sega's
 * manuals, on what Kabuto and Eke measured on consoles, and on the pages of Plutiedev.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - Everything counts as it is when the line is drawn; only the horizontal scroll is as vdp.c has read it some dots
 *   before, md.vdp.scroll (8.15).  The chip looks for the sprites two lines earlier and reads their X and pattern one
 *   line earlier (10.15, 10.16), so a change in the middle of a picture shows later there.
 * - The first line after the display goes on has no sprites (10.21).  Whether it was on is only looked at when a line
 *   is drawn.  A program that switches it off and on again between two lines loses some of the cells that are fetched
 *   there (Kabuto, disable display); here it loses none.  Mickey Mania hides sprites that way.
 * - Plane A right of a window at the left edge: up to 15 dots are wrong on the console (9.6, 9.9), how is not known.
 *   Here they are right.  Sega told programmers to hide them.
 * - Column -1 with vertical scroll by 2 cells is that of the Mega Drive 2 that Eke measured (8.14).  Others differ.
 * - Forbidden plane sizes (8.16): size bits 1 0 are 32 cells; a table with more than 8 KiB begins again after 8 KiB,
 *   because its base has no bits below that.
 * - The interlace bits count at once; on the console from the next picture on (12.7).  Interlace bits 1 0 are none.
 * - The window ends at the edge of the picture if its registers say more.  In H40 A11 of its table is ignored, as A9 of
 *   the sprite table is (10.14).
 * - Too many sprites: only the 17th or 21st sprite of a line sets the flag, as the manual says (5.1), too many dots do
 *   not.
 * - Two sprites on one dot: only dots inside the picture count, and only of sprites that are not hidden by X = 0, since
 *   the others never reach the line where they could meet (10.17 to 10.19).
 * - A link that leads out of the table ends the list (10.20).
 * - A sprite that is cut by the limit of the dots keeps the cells that are left on the screen, also if it is mirrored.
 * - Line 0 begins as if the line before had room left.  On the console that is so unless line 224 is full (10.22).
 * - The left column that register 0 can blank (11.9) shows the backdrop.
 * - Register 0 bit 2 = 0 leaves the lowest of the three bits of each colour part.  This is from general knowledge and
 *   needs a source; Sega says that the bit has to be 1.
 * - Mode 4 (register 1 bit 2 = 0) is not known here.  A Genesis game that chose it would get mode 5.
 */
#include <string.h>
#include "md.h"

enum { PRIORITY = 0x80, CODE = 0x0f };
enum { EDGE = 16 };			/* dots more at each side of the line of a plane */
enum { NORMAL, SHADOW, HIGHLIGHT };
enum { FULL = 1, DARK = 2 };		/* md.vdp.masked: the line before used all its cells, or was not shown */

/* what holds for the whole line */
static unsigned width;			/* 256 or 320 */
static unsigned tall;			/* a cell has 1 << tall rows: 3, in interlace mode 2 4 */
static unsigned row;			/* the line as it cuts the cells: in interlace mode 2 every second one */

static int h40(void) { return md.vdp.reg[12] & 1; }	/* the other of the two bits is for the clock (18.12) */

/* priority and palette of an entry, as they stand in a line */
static uint8_t look_of(uint16_t entry) { return (uint8_t)((entry >> 8 & PRIORITY) | (entry >> 9 & 0x30)); }

/* the 8 dots of row r of a pattern, the left one in the upper 4 bits (8.4, 12.5).  Behind the end of VRAM comes 0 */
static uint32_t dots_of(unsigned pattern, unsigned r, int mirrored)
{
	unsigned at = ((pattern << (tall + 2)) + 4 * r) >> 1 & 0x7ffe;
	uint32_t v = (uint32_t)md.vram[at] << 16 | md.vram[at + 1];

	if (mirrored) {
		v = v >> 16 | v << 16;
		v = (v >> 8 & 0x00ff00ff) | (v & 0x00ff00ff) << 8;
		v = (v >> 4 & 0x0f0f0f0f) | (v & 0x0f0f0f0f) << 4;
	}
	return v;
}

/* a cell of a plane or the window (8.3), cut at row v of the plane */
static void plane_cell(uint8_t *to, uint16_t entry, unsigned v)
{
	unsigned last = (1u << tall) - 1, r = v & last;
	uint32_t dots = dots_of(entry & 0x7ff, entry & 0x1000 ? last - r : r, entry & 0x800);
	uint8_t look = look_of(entry);

	for (unsigned i = 0; i < 8; i++, dots <<= 4)
		to[i] = (uint8_t)(look | dots >> 28);
}

/* the vertical scroll of a plane for pair n of cells; -1 is the one that looks in at the left (8.7, 8.13, 8.14) */
static unsigned scroll_y(unsigned which, int n)
{
	const uint16_t *v = md.vdp.vsram;

	if (!(md.vdp.reg[11] & 4))
		return v[which];
	if (n < 0)
		return h40() ? v[38] & v[39] : 0;
	return v[2 * (unsigned)n + which];
}

/* plane A (0) or B (1).  It is fetched in pairs of cells; the lower 4 bits of the horizontal scroll, which vdp.c has
 * read before, push all of them to the right (8.13), the others choose the column that comes first */
static void plane(uint8_t *line, unsigned which)
{
	static const uint8_t cells[4] = { 32, 64, 32, 128 };	/* 2 is forbidden */
	unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;	/* in words */
	unsigned w = cells[md.vdp.reg[16] & 3], h = cells[md.vdp.reg[16] >> 4 & 3];
	unsigned x = md.vdp.scroll[which];
	int pairs = (int)width / 16;
	uint8_t *to = line + EDGE - 16 + (x & 15);

	for (int n = -1; n < pairs; n++) {
		unsigned v = (row + scroll_y(which, n)) & ((h << tall) - 1);
		unsigned column = 2 * ((unsigned)n - (x >> 4));

		for (unsigned i = 0; i < 2; i++, to += 8)
			plane_cell(to, md.vram[base + (((v >> tall) * w + ((column + i) & (w - 1))) & 0xfff)], v);
	}
}

/* the window: it lies over plane A and does not scroll (9.1, 9.2, 9.5, 9.7) */
static void window(uint8_t *line, unsigned y)
{
	unsigned across = md.vdp.reg[17], down = md.vdp.reg[18];
	unsigned edge = (across & 31) * 16, from = 0, to = width;
	unsigned table = h40() ? (md.vdp.reg[3] & 0x3cu) << 9 : (md.vdp.reg[3] & 0x3eu) << 9;

	if (edge > width)
		edge = width;
	if (down & 0x80 ? y < (down & 31) * 8 : y >= (down & 31) * 8) {	/* else it has the whole line */
		if (across & 0x80)
			from = edge;
		else
			to = edge;
	}
	table += (y >> 3) * (h40() ? 64 : 32);
	for (unsigned x = from; x < to; x += 8)
		plane_cell(line + EDGE + x, md.vram[table + x / 8], row);
}

/* a cell of a sprite at dot x of the picture.  What is there already stays (10.18) */
static void sprite_cell(uint8_t *line, int x, uint32_t dots, uint8_t look)
{
	for (unsigned i = 0; i < 8; i++, x++, dots <<= 4) {
		if (!(dots >> 28) || x < 0 || x >= (int)width)
			continue;
		if (line[x] & CODE)
			md.vdp.hit = 1;
		else
			line[x] = (uint8_t)(look | dots >> 28);
	}
}

static void sprites(uint8_t *line)
{
	unsigned most = h40() ? 80 : 64;		/* looked at */
	unsigned places = h40() ? 20 : 16;		/* in a line */
	unsigned cells = h40() ? 40 : 32;		/* fetched for a line: 8 dots each */
	unsigned table = (md.vdp.reg[5] & (h40() ? 0x7eu : 0x7fu)) << 8;
	unsigned round = (128u << (tall - 1)) - 1;	/* Y has 9 bits, in interlace mode 2 10 */
	unsigned line_y = row + (16u << tall);		/* the picture begins at Y = 128 or 256 (10.2) */
	uint8_t found[20];
	unsigned n = 0;
	int before, hidden = 0;

	/* which sprites: by the chip's own copy of Y, size and link (10.14, 10.15) */
	for (unsigned i = 0, s = 0; i < most; i++) {
		const uint16_t *own = md.vdp.sat[s];

		if (((line_y - own[0]) & round) < ((own[1] >> 8 & 3) + 1u) << tall) {
			if (n == places) {
				md.vdp.over = 1;
				break;
			}
			found[n++] = (uint8_t)s;
		}
		s = own[1] & 0x7f;
		if (!s || s >= most)
			break;
	}
	/* their cells, until 40 or 32 are fetched, wherever they lie (10.17) */
	before = md.vdp.masked & FULL;			/* the last sprite had an X that is not 0 (10.19) */
	for (unsigned i = 0; i < n && cells; i++) {
		const uint16_t *own = md.vdp.sat[found[i]], *entry = &md.vram[table + 4 * found[i] + 2];
		unsigned w = (own[1] >> 10 & 3) + 1, h = (own[1] >> 8 & 3) + 1;
		unsigned x = entry[1] & 0x1ff, r = (line_y - own[0]) & round;

		if (!x && before)
			hidden = 1;
		before = x != 0;
		if (*entry & 0x1000)
			r = (h << tall) - 1 - r;	/* the whole sprite is turned, not each cell (10.12) */
		for (unsigned c = 0; c < w && cells; c++, cells--) {
			unsigned column = *entry & 0x800 ? w - 1 - c : c;
			unsigned pattern = (*entry & 0x7ffu) + column * h + (r >> tall);	/* 10.3 */

			if (!hidden)
				sprite_cell(line, (int)(x + 8 * c) - 128,
					    dots_of(pattern, r & ((1u << tall) - 1), *entry & 0x800), look_of(*entry));
		}
	}
	md.vdp.masked = !cells && before ? FULL : 0;	/* places that are left act as X = 0 */
}

/* a colour in 15 steps: normal 2c, shadow c, highlight c + 7 (11.7) */
static uint16_t colour(unsigned i, unsigned light)
{
	uint16_t c = md.vdp.cram[i] >> 1 & 0x777;

	if (!(md.vdp.reg[0] & 4))
		c &= 0x111;
	return (uint16_t)(light == NORMAL ? 2 * c : light == SHADOW ? c : c + 0x777);
}

/* who wins at each dot (11.1), and how bright it is (11.6) */
static void mix(uint16_t *to, unsigned end, const uint8_t *a, const uint8_t *b, const uint8_t *s)
{
	int shading = md.vdp.reg[12] & 8;
	uint16_t colours[3][64];

	for (unsigned light = 0; light < (shading ? 3 : 1); light++)
		for (unsigned i = 0; i < 64; i++)
			colours[light][i] = colour(i, light);
	for (unsigned x = 0; x < end; x++) {
		uint8_t top = md.vdp.reg[7] & 0x3f;
		unsigned light = shading && !((a[x] | b[x]) & PRIORITY) ? SHADOW : NORMAL;

		if (b[x] & CODE)
			top = b[x];
		if ((a[x] & CODE) && (a[x] & PRIORITY) >= (top & PRIORITY))
			top = a[x];
		if ((s[x] & CODE) && (s[x] & PRIORITY) >= (top & PRIORITY)) {
			if (shading && (s[x] & 0x3f) == 0x3e)
				light = light == SHADOW ? NORMAL : HIGHLIGHT;
			else if (shading && (s[x] & 0x3f) == 0x3f)
				light = SHADOW;
			else {
				top = s[x];
				if ((s[x] & PRIORITY) || (s[x] & CODE) == 14)
					light = NORMAL;
			}
		}
		to[x] = colours[light][top & 0x3f];
	}
}

void picture_line(unsigned y)
{
	uint8_t a[EDGE + 320 + EDGE], b[EDGE + 320 + EDGE], s[320];
	uint16_t *to = md_picture[y], backdrop = colour(md.vdp.reg[7] & 0x3f, NORMAL);
	unsigned x = 0;

	width = h40() ? 320 : 256;
	tall = (md.vdp.reg[12] & 6) == 6 ? 4 : 3;
	row = tall == 4 ? 2 * y + md.vdp.field : y;	/* 12.4 */
	if (!y)
		md.vdp.masked = 0;
	if (md.vdp.reg[1] & 0x40) {			/* else all is backdrop (11.8) */
		memset(s, 0, sizeof(s));
		if (md.vdp.masked & DARK)		/* nobody has looked for the sprites of this line (10.21) */
			md.vdp.masked = 0;
		else
			sprites(s);
		if (!md_blind) {
			plane(a, 0);
			window(a, y);
			plane(b, 1);
			x = width < md_width ? width : md_width;	/* the picture keeps its width */
			mix(to, x, a + EDGE, b + EDGE, s);
			if (md.vdp.reg[0] & 0x20)	/* 11.9 */
				for (unsigned i = 0; i < 8; i++)
					to[i] = backdrop;
		}
	} else
		md.vdp.masked = DARK;
	if (!md_blind)
		for (; x < md_width; x++)
			to[x] = backdrop;
}
