/* SPDX-License-Identifier: MIT
 *
 * painter.c: draws lines of the picture, many at once: paint() of fast.h.
 *
 * Two dots at a time.  A row of a tile is two bytes, the lower and the upper bit of eight dots.  Read as one number of
 * 16 bits, two dots that are beside each other have their bits 8 apart: & 0c0c leaves 4 * lower + 1024 * upper.  That
 * is where now.pairs has both as the screen wants them, in one word.  So there is no table to spread bits, a palette is
 * four lines of the cache, and a new one costs 16 words.  A shift brings the other pairs there.  When the picture is
 * scrolled by an odd number of dots each tile begins in the middle of a word: then the pairs lie one dot further, and
 * the one across has a bit of both tiles.
 *
 * Background and window.  Lines that show the same row of the map are a strip (8 or less).  Its cells are made into a
 * list of runs: cells beside each other that are alike.  Half of the cells are like the one before, and for these only
 * four stores are left.  The loops go through the list line by line and store all words of a line in their order: this
 * processor puts stores that follow each other into one line of the cache together, and others cost it some 40 clocks
 * each.  Cells at the edge of the picture are drawn as a whole: gb_shown has room for that.  Tiles that are mirrored go
 * into the list as a copy.
 *
 * What is there already is not drawn again: four of five pictures have the same background as the one before.  spans[]
 * says for each paint() from what its lines were made, owner[] for each line which of them it was.  If all that is
 * still so, paint() has nothing to do.  If only objects have moved, those that have gone are wiped off with the cells
 * of the background under them, and then all are drawn.  If video memory was written, the rows of the map and the
 * tiles that were used are held against a copy of them, noted: many games write the same bytes again and again.  Then
 * only rows that have changed are drawn anew; for a tile that has changed, and for a picture that moves, all is.  The
 * tiles of the objects are held against a copy in the same way, once no object moves.
 *
 * Objects.  order[] has those that can be seen, the one in front of all others first; it is made once for a picture.
 * They are drawn from the last to the first over the background, each as a whole.  If one is behind the background, or
 * cells in front of it are near, its rows are made anew without the dots that are hidden; and as it hides the objects
 * that lie behind itself even there, the background is drawn once more in these dots.
 *
 * What runs for nearly each picture is small, as a miss of the instruction cache costs as much as 100 instructions:
 * painter_dmg(), painter_cgb(), painter_wipe_...() and painter_objects() are in painter_mips.S for the console, and
 * here in C for other computers (PAINTER_C: for it, too), as plain as can be.
 * test/painter.sh holds both against a plain painter and lcd.c.  No source of an emulator was read for it.
 */
#include <stddef.h>
#include <string.h>
#include "fast.h"

#if defined(__mips__) && !defined(PAINTER_C)
#define PAINTER_ASM
#endif
#define RARE __attribute__((cold, noinline))
#define ALONE __attribute__((noinline))
#define HOT __attribute__((noinline, section(".text.painter")))
typedef uint16_t __attribute__((may_alias)) half_t;
typedef uint32_t __attribute__((may_alias)) word_t;

enum { PITCH = sizeof(gb_shown.dots[0]) };
enum { TURNED = 0x20, UPSIDE_DOWN = 0x40, FRONT = 0x80 };	/* bits of a cell or an object; there: it is behind */
enum { TILES = 1, MAPS = 2 };		/* what paint_memory() gets: 8000-8FFF, 9000-9FFF */

/* What the lines of one paint() were made from: now.spans[first] */
typedef struct {
	uint32_t lines;			/* last + 1, windows, window_line, a byte each; 0: nothing is known */
	uint32_t registers;		/* SCY, SCX, WX, LCDC */
	uint32_t colours;		/* DMG: BGP; CGB: now.colours */
	uint32_t memory;		/* now.memory */
	uint32_t list, look;		/* now.list, or 0: no objects are there; now.look */
	uint32_t over;			/* now.over */
	uint32_t noted;			/* noted.set, if everything that it was made from is there */
} span_t;

/* Where the background or the window lies, for lines that follow each other */
typedef struct {
	const uint8_t *map;		/* 9800 or 9C00.  All dots have colour 0: an empty row */
	uint32_t mask;			/* 3e0, or 0: there is only this row */
	const uint8_t *tiles;		/* the tile with the number 0, and */
	uint32_t other;			/* 80 if it has number 80, and is in the middle */
	uint32_t row;			/* the line of the map that the first line shows, modulo 256 */
	uint32_t col;			/* the cell, and */
	int32_t x;			/* at which dot it begins (-7 to 159) */
	uint32_t cells;			/* so many are seen, also in part */
	uint8_t *to;			/* where it goes in the first line: the word with its first dot */
} plane_t;

/* All that is hot.  painter_mips.S knows these places, too: see the end of it */
static struct {
	struct {
		uint32_t back[8][4];	/* two dots of the background; behind 1024, 2048 and 3072 bytes the others */
		uint16_t object[8][2];	/* one dot: not seen, colour 1; behind 512 bytes colours 2 and 3 */
		uint32_t gap[120];
		uint16_t object2[8][2];
		uint32_t gap2[88];
		struct { uint32_t back[8][4], gap[224]; } more[3];
	} pairs;

	uint8_t known;			/* 0: nothing below is right */
	uint8_t stale;			/* gb.oam may be other than seen[] */
	uint8_t pages;			/* written since noted was held against gb.vram */
	uint8_t suspect;		/* bit 0: 8000-8FFF was written since the tiles of the objects were looked at */
	uint8_t bgp, obp[2];		/* DMG: pairs is made from them */
	uint8_t by_x;			/* order[]: the smallest X is in front */
	uint32_t palettes;		/* CGB: these are new, a bit for each: 0-7 background, 8-15 objects */
	/* These only count.  What is drawn with another number is not up to date */
	uint32_t colours, look;		/* CGB: palettes of the background; tiles and palettes of the objects */
	uint32_t memory;		/* video memory was written, perhaps with what was there already */
	uint32_t list;			/* order[] */
	uint32_t where;			/* a bit for each 8 lines: objects are there.  Bit 0: 16 lines above the picture */
	uint32_t copied;		/* the list whose tiles are in tiles[] */
	uint8_t n, n_gone;		/* so many are in order[], in gone[] */
	uint8_t height, height_gone;	/* of the objects there, 8 or 16 */
	uint8_t dropped, dropped_before;	/* without[] says something; it did for the order[] before */
	uint8_t two;			/* background and window are seen, and behind is the background */

	/* during a paint() */
	uint32_t first, lines;
	uint8_t *line;			/* the first one in gb_picture, but 8 dots to the left */
	const uint8_t *vram;
	uint32_t care;			/* bit 31: painter_rows() has to look at each object */
	uint32_t over;			/* a bit for each row of the map modulo 32 that is drawn and has cells with FRONT */
	plane_t at;			/* what is drawn */
	int32_t too_many;		/* DMG: a dot of colour 0 stands here and nothing else; or -100 */

	uint32_t order[41];		/* objects that can be seen, the one in front of all others first: see sort() */
	uint32_t gone[40];		/* not there any more, unlike in the order[] before, as they were in gb.oam */
	uint32_t runs[3 * 24];		/* painter_mips.S: the list */
	uint32_t turned[22][4];		/* the same: tiles that are mirrored */
	uint16_t rows[16];		/* painter_rows() */
	uint16_t without[40];		/* of each in order: a bit for each of its lines that has ten others already */
	uint32_t seen[40];		/* gb.oam when order[] was made */
	plane_t behind;
	uint32_t tiles[40][8];
	uint8_t owner[GB_HEIGHT];	/* of each line: the first one of its span, if that one has not been made anew */
	span_t spans[GB_HEIGHT];
} now __attribute__((aligned(16)));
#ifdef PAINTER_ASM
#define PLACE(what, at) _Static_assert(offsetof(__typeof__(now), what) == (at), "painter_mips.S counts on it")
PLACE(pairs.object, 128);
PLACE(pairs.object2, 128 + 512);
PLACE(pairs.more, 1024);
PLACE(n, 4132);
PLACE(height, 4134);
PLACE(first, 4140);
PLACE(lines, 4144);
PLACE(line, 4148);
PLACE(vram, 4152);
PLACE(care, 4156);
PLACE(over, 4160);
PLACE(at, 4164);
PLACE(at.to, 4196);
PLACE(order, 4204);
PLACE(runs, 4528);
PLACE(turned, 4816);
_Static_assert(PITCH == 336, "painter_mips.S counts on it");
#endif

/* copies of video memory as it was when it was drawn */
static struct {
	uint32_t set;			/* counts.  What is noted in another one is gone */
	uint32_t memory;		/* now.memory when this was held against gb.vram */
	uint32_t newest;		/* the last one in changed[] */
	uint32_t n;
	struct {			/* a bit for each of what is there */
		uint32_t rows[2];	/* of each map: of these rows something is */
		uint32_t tiles[32];
		uint32_t cells[2][2][32];	/* LCDC bit 4, map, row: cells, and their tiles */
	} has;
	uint32_t changed[2][32];	/* of each map, for each row: now.memory when it was found to be other than before */
	uint16_t at[256];		/* the tiles that are there: number in gb.vram */
	uint32_t tile[256][4];
	uint32_t map[2][0x200];		/* 9800-9FFF of both banks */
} noted;

static uint16_t raw[16][4], colour[16][4];	/* CGB: the palettes, and what they are on the screen */
static const uint32_t nothing[8] __attribute__((aligned(16)));	/* an empty tile; and a row of cells */

/* ---------------------------------------------------------------- what is drawn
 *
 * These get what they draw from now.  C and assembly do the same.
 *
 * painter_dmg(), painter_cgb(): cells a to a + cells - 1 of now.at in the lines from, from + 1, ...; lines and cells
 * are not 0.  Lines count from now.first.
 * painter_wipe_...(): the cells under n objects that were here (n is not 0), as far as they are in now.lines.
 * painter_objects(): those of order[], the last one first.
 */
void painter_dmg(void *now, unsigned from, unsigned lines, unsigned a, unsigned cells);
void painter_cgb(void *now, unsigned from, unsigned lines, unsigned a, unsigned cells);
void painter_wipe_dmg(void *now, const uint32_t *o, unsigned n, unsigned height);
void painter_wipe_cgb(void *now, const uint32_t *o, unsigned n, unsigned height);
void painter_objects(void *now);
/* What is seen of n rows of order[k], from row on, that lie in the line y and behind it */
const uint16_t *painter_rows(unsigned k, unsigned y, unsigned row, unsigned n);

/* a row of a tile, or two: mirrored */
static uint32_t turn(uint32_t w)
{
	w = (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
	w = (w >> 2 & 0x33333333) | (w & 0x33333333) << 2;
	return (w >> 1 & 0x55555555) | (w & 0x55555555) << 1;
}

/* A cell of a plane: where the bits of its tile are, and its attribute */
typedef struct {
	const half_t *tile;
	unsigned attribute;
} cell_t;
static void look_at(cell_t *c, const plane_t *p, unsigned row, unsigned col)
{
	const uint8_t *const at = p->map + (row << 2 & p->mask) + (col & 31);

	c->attribute = gb.cgb ? at[0x2000] : 0;
	c->tile = (const half_t *)(p->tiles + ((at[0] ^ p->other) << 4) + (c->attribute << 10 & 0x2000));
}
/* its row 0 to 7: the bits as they are seen from left to right */
static unsigned bits_of(const cell_t *c, unsigned row)
{
	const unsigned bits = c->tile[c->attribute & UPSIDE_DOWN ? 7 - row : row];

	return c->attribute & TURNED ? turn(bits) : bits;
}
/* dot k of these in the colours of a palette */
static uint16_t one_dot(const void *palette, unsigned bits, unsigned k)
{
	return *(const half_t *)((const uint8_t *)palette + (bits << k >> 4 & 8) + (bits << k >> 4 & 0x800));
}

#ifndef PAINTER_ASM
void painter_cgb(void *painter, unsigned from, unsigned lines, unsigned a, unsigned cells)
{
	const plane_t *const p = &now.at;

	(void)painter;
	for (unsigned y = from; y < from + lines; y++)
		for (unsigned i = a; i < a + cells; i++) {
			half_t *const to = (half_t *)(p->to + y * PITCH) + (p->x & 1) + 8 * i;
			cell_t c;

			look_at(&c, p, p->row + y, p->col + i);
			if (c.attribute & FRONT)
				now.over |= 1u << ((p->row + y) >> 3 & 31);
			for (unsigned k = 0; k < 8; k++)
				to[k] = one_dot(now.pairs.back[c.attribute & 7], bits_of(&c, (p->row + y) & 7), k);
		}
}
void painter_dmg(void *painter, unsigned from, unsigned lines, unsigned a, unsigned cells)
{
	painter_cgb(painter, from, lines, a, cells);
}

void painter_wipe_cgb(void *painter, const uint32_t *o, unsigned n, unsigned height)
{
	for (; n; n--, o++) {
		int from = (int)(*o & 255) - 16 - (int)now.first, to = from + (int)height;
		const int x = (int)(*o >> 8 & 255) - 8 - now.at.x;
		const unsigned a = x < 0 ? 0 : (unsigned)x >> 3;
		unsigned b = (unsigned)(x + 15) >> 3;

		if (from < 0)
			from = 0;
		if (to > (int)now.lines)
			to = (int)now.lines;
		if (b > now.at.cells)
			b = now.at.cells;
		if (from < to)
			painter_cgb(painter, (unsigned)from, (unsigned)(to - from), a, b - a);
	}
}
void painter_wipe_dmg(void *painter, const uint32_t *o, unsigned n, unsigned height)
{
	painter_wipe_cgb(painter, o, n, height);
}

void painter_objects(void *painter)
{
	(void)painter;
	for (unsigned k = now.n; k--;) {
		const uint32_t o = now.order[k];
		const int top = (int)(o & 255) - 16 - (int)now.first;
		const unsigned y = top < 0 ? 0 : (unsigned)top;
		int end = top + now.height;

		if (end > (int)now.lines)
			end = (int)now.lines;
		if ((int)y >= end)
			continue;
		const uint8_t *const table = (const uint8_t *)now.pairs.object[o >> 24 & 7];
		half_t *to = (half_t *)(now.line + y * PITCH) + (o >> 8 & 255);
		const half_t *from = (const half_t *)(now.vram + (o >> 12 & 0xff0) + (o >> 14 & 0x2000)) + (int)y - top;
		const int hides = (o | now.care) >> 31, turned = !hides && o >> 24 & TURNED;
		int step = 1;

		if (hides)
			from = painter_rows(k, now.first + y, (unsigned)((int)y - top), (unsigned)end - y);
		else if (o >> 24 & UPSIDE_DOWN)
			from += now.height - 1 - 2 * ((int)y - top), step = -1;
		for (int n = end - (int)y; n; n--, from += step, to += PITCH / 2) {
			const uint32_t bits = (turned ? turn(*from) : *from) << 1;

			for (unsigned i = 0; i < 8; i++) {
				const unsigned dot = bits >> (7 - i) & 0x202;

				if (dot)
					to[i] = *(const half_t *)(table + dot);
			}
		}
	}
}
#endif

static inline void draw_cells(unsigned from, unsigned lines, unsigned a, unsigned cells)
{
	(gb.cgb ? painter_cgb : painter_dmg)(&now, from, lines, a, cells);
}
static inline void wipe(const uint32_t *o, unsigned n, unsigned height)
{
	if (n)
		(gb.cgb ? painter_wipe_cgb : painter_wipe_dmg)(&now, o, n, height);
}

/* ---------------------------------------------------------------- colours */

static ALONE void make_back(unsigned p, const uint16_t *c)
{
	for (unsigned i = 0; i < 16; i++)	/* i: both lower bits, both upper bits, the left dot the higher one of two */
		*(word_t *)((uint8_t *)now.pairs.back[p] + 4 * (i & 3) + 1024 * (i >> 2)) =
			c[(i >> 1 & 1) | (i >> 2 & 2)] | (uint32_t)c[(i & 1) | (i >> 1 & 2)] << 16;
}
static void make_object(unsigned p, const uint16_t *c)
{
	now.pairs.object[p][1] = c[1];
	now.pairs.object2[p][0] = c[2];
	now.pairs.object2[p][1] = c[3];
}

static void shades(uint16_t *c, unsigned palette)
{
	for (unsigned i = 0; i < 4; i++)
		c[i] = lcd_grey[palette >> 2 * i & 3];
}
static RARE void colours_dmg(void)
{
	uint16_t c[4];

	if (now.bgp != gb.lcd.bgp) {
		now.bgp = gb.lcd.bgp;
		shades(c, now.bgp);
		make_back(0, c);
	}
	for (unsigned i = 0; i < 2; i++) {
		now.obp[i] = gb.lcd.obp[i];
		shades(c, now.obp[i]);
		make_object(i, c);
	}
}
static ALONE void colours_cgb(void)
{
	for (unsigned p = 0; now.palettes; p++, now.palettes >>= 1) {
		const half_t *const from = (const half_t *)(gb.lcd.bgp_ram + 8 * p);
		unsigned changed = 0;

		if (!(now.palettes & 1))
			continue;
		for (unsigned i = 0; i < 4; i++)
			if (from[i] != raw[p][i]) {
				raw[p][i] = from[i];
				colour[p][i] = lcd_rgb(from[i] & 0x7fff);
				changed = 1;
			}
		if (!changed)
			continue;
		if (p < 8) {
			make_back(p, colour[p]);
			now.colours++;
		} else {
			make_object(p - 8, colour[p]);
			now.look++;
		}
	}
}

void paint_colours(unsigned first, unsigned n)
{
	now.palettes |= (2u << ((first + n - 1) >> 3)) - (1u << (first >> 3));
}
HOT void paint_objects(void) { now.stale = 1; }
HOT void paint_memory(unsigned pages)
{
	now.pages |= (uint8_t)pages;
	now.suspect |= (uint8_t)pages;
	now.memory++;
}
void paint_loaded(void) { now.known = 0; }
void paint_lost(unsigned y) { now.spans[now.owner[y]].lines = 0; }

/* ---------------------------------------------------------------- what is there already */

/* memset() is so long that most of its time goes into getting it into the cache */
static ALONE void zero(word_t *to, unsigned n)
{
	for (; n; n--) {
		*to++ = 0;
		__asm__("");			/* else the compiler takes memset() again */
	}
}
static ALONE void forget(void)
{
	noted.set++;
	noted.n = 0;
	zero((word_t *)&noted.has, sizeof(noted.has) / 4);
}

/* Is a row of the map other than in the copy? */
static inline uint32_t other_row(unsigned bank, unsigned which, unsigned row)
{
	const word_t *const a = (const word_t *)(gb.vram + 0x2000 * bank + 0x1800 + 0x400 * which + 32 * row);
	const uint32_t *const b = noted.map[bank] + 0x100 * which + 8 * row;
	uint32_t other = 0;

	for (unsigned i = 0; i < 8; i++)
		other |= a[i] ^ b[i];
	return other;
}
/* Video memory was written: is it other than in the copies?  Rows that are have to be noted anew; for a tile all has */
static ALONE void compare(void)
{
	const unsigned pages = now.pages;

	now.pages = 0;
	noted.memory = now.memory;
	if (pages & MAPS)
		for (unsigned which = 0; which < 2; which++)
			for (uint32_t left = noted.has.rows[which]; left; left &= left - 1) {
				const unsigned row = 31 - (unsigned)__builtin_clz(left & -left);

				if (other_row(0, which, row) || (gb.cgb && other_row(1, which, row))) {
					noted.changed[which][row] = noted.newest = now.memory;
					noted.has.rows[which] &= ~(1u << row);
					noted.has.cells[0][which][row] = noted.has.cells[1][which][row] = 0;
				}
			}
	for (unsigned i = 0; i < noted.n; i++) {
		const unsigned t = noted.at[i];			/* 0-255, 512-767: 8000-8FFF */
		const word_t *const a = (const word_t *)(gb.vram + 16 * t);
		const uint32_t *const b = noted.tile[i];

		if (!(pages >> (t >> 8 & 1) & 1))
			continue;
		if ((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3])) {
			forget();
			break;
		}
	}
}

/* The lines of a plane are drawn: the rows of the map, the cells that are seen and the tiles in them go into noted.
 * 0: no more room, and nothing is noted any more */
static ALONE int note(const plane_t *p)
{
	const unsigned mode = gb.lcd.lcdc >> 4 & 1, which = p->map == gb.vram + 0x1c00, end = p->row + now.lines;
	const uint32_t seen = (1u << p->cells) - 1, want = seen << p->col | seen >> 1 >> (31 - p->col);

	if (!p->mask || !p->cells)
		return 1;
	for (unsigned row = p->row & ~7u; row < end; row += 8) {
		const unsigned k = row >> 3 & 31;
		const uint8_t *from = p->map + 32 * k;
		uint32_t left = want & ~noted.has.cells[mode][which][k];

		if (!left)
			continue;
		noted.has.cells[mode][which][k] |= left;
		if (!(noted.has.rows[which] >> k & 1)) {
			noted.has.rows[which] |= 1u << k;
			for (unsigned bank = 0; bank <= gb.cgb; bank++)
				for (unsigned i = 0; i < 8; i++)
					noted.map[bank][0x100 * which + 8 * k + i] = ((const word_t *)(from + 0x2000 * bank))[i];
		}
		for (; left; left >>= 1, from++) {
			const unsigned t = (from[0] ^ p->other) + p->other + (gb.cgb ? from[0x2000] << 6 & 0x200 : 0);
			uint32_t *const to = noted.tile[noted.n];

			if (!(left & 1) || noted.has.tiles[t >> 5] >> (t & 31) & 1)
				continue;
			if (noted.n == 256) {
				forget();
				return 0;
			}
			noted.has.tiles[t >> 5] |= 1u << (t & 31);
			noted.at[noted.n++] = (uint16_t)t;
			for (unsigned i = 0; i < 4; i++)
				to[i] = ((const word_t *)(gb.vram + 16 * t))[i];
		}
	}
	return 1;
}

/* noted.set, or 0 */
static ALONE uint32_t note_all(void)
{
	if (noted.memory != now.memory)
		compare();
	return (!now.two || note(&now.behind)) && note(&now.at) ? noted.set : 0;
}

/* 8000-8FFF was written.  Are the tiles of the objects in these lines other than in tiles[]?  Then all objects count as
 * new ones, and also if tiles[] had those of another list */
static ALONE void object_tiles(unsigned first, unsigned last)
{
	const int there = now.copied == now.list;
	int other = !there, rest = 0;

	for (unsigned k = 0; k < now.n; k++) {
		const uint32_t o = now.order[k];
		const word_t *from = (const word_t *)(now.vram + (o >> 12 & 0xff0) + (o >> 14 & 0x2000));
		uint32_t *to = now.tiles[k];

		if (there && (o & 255) - (first + 17 - now.height) >= last - first + now.height) {
			rest = 1;
			continue;
		}
		for (unsigned i = now.height / 2u; i; i--, from++, to++)
			if (*to != *from) {
				*to = *from;
				other = 1;
			}
	}
	now.copied = now.list;
	if (!rest)
		now.suspect = 0;
	if (other)
		now.look++;
}

/* ---------------------------------------------------------------- objects */

static RARE void sort_crowded(unsigned height, int by_x);

/* as it is drawn: the palette where the CGB has it, no bank on the DMG; an even number, if it has two tiles */
static inline uint32_t to_draw(uint32_t o, unsigned height)
{
	if (height == 16)
		o &= ~0x10000u;
	return gb.cgb ? o : (o & 0xe0ffffff) | (o >> 4 & 0x01000000);
}

/* Ten of them are shown on a line, those that come first in gb.oam; X does not count for that, only for what is seen */
static HOT void sort(unsigned by_x, unsigned height)
{
	const word_t *const oam = (const word_t *)gb.oam;
	const unsigned least = 17 - height;	/* Y of one that is just seen */
	const int all = height != now.height || now.by_x != by_x;
	unsigned n = 0, lines = 0, g = 0, i = 0;

	now.stale = 0;
	if (!all) {
		while (oam[i] == now.seen[i])
			if (++i == 40)
				return;
	}
	now.where = 0;
	for (i = 0; i < 40; i++) {
		const uint32_t o = oam[i], was = now.seen[i];
		const unsigned x = o >> 8 & 255;
		unsigned k = n;

		if (o != was || all) {
			now.seen[i] = o;
			if ((was & 255) - 1 < 159 && (was >> 8 & 255) - 1 < 167)
				now.gone[g++] = was;
		}
		if ((o & 255) - least > 159 - least)
			continue;
		lines++;
		if (x - 1 > 166)
			continue;
		now.where |= (height == 16 ? 7u : 3u) << ((o & 255) >> 3);
		if (by_x)
			for (; k && (now.order[k - 1] >> 8 & 255) > x; k--)
				now.order[k] = now.order[k - 1];
		now.order[k] = to_draw(o, height);
		n++;
	}
	now.list++;
	now.n = (uint8_t)n;
	now.n_gone = (uint8_t)g;
	now.height_gone = now.height;
	now.height = (uint8_t)height;
	now.by_x = (uint8_t)by_x;
	now.dropped_before = now.dropped;
	now.dropped = 0;
	if (lines > 10)
		sort_crowded(height, (int)by_x);
}

/* more than ten: perhaps too many for one line */
static RARE void sort_crowded(unsigned height, int by_x)
{
	const word_t *const oam = (const word_t *)gb.oam;
	const unsigned least = 17 - height;
	static uint32_t count[44];			/* for each Y, a byte */
	uint32_t many = 0;
	unsigned n = 0;

	zero(count, 44);
	for (unsigned i = 0; i < 40; i++) {
		const unsigned y = oam[i] & 255, shift = 8 * (y & 3);
		uint32_t *c = count + (y >> 2);

		if (y - least > 159 - least)
			continue;
		*c++ += 0x01010101u << shift;
		*c++ += 0x01010101u;
		if (height == 16) {
			*c++ += 0x01010101u;
			*c++ += 0x01010101u;
		}
		*c += 0x01010101u >> 1 >> (31 - shift);
	}
	for (unsigned i = 4; i < 40; i++)
		many |= count[i] + 0x75757575;
	if (!(many & 0x80808080))
		return;
	zero(count, 44);
	for (unsigned i = 0; i < 40; i++) {
		const uint32_t o = oam[i];
		const unsigned x = o >> 8 & 255;
		unsigned k = n, no = 0;

		if ((o & 255) - least > 159 - least)
			continue;
		for (unsigned line = 0; line < height; line++)
			if (((uint8_t *)count)[(o & 255) + line]++ >= 10)
				no |= 1u << line;
		if (x - 1 > 166)
			continue;
		if (by_x)
			for (; k && (now.order[k - 1] >> 8 & 255) > x; k--) {
				now.order[k] = now.order[k - 1];
				now.without[k] = now.without[k - 1];
			}
		now.order[k] = to_draw(o, height);
		now.without[k] = (uint16_t)no;
		n++;
	}
	now.dropped = 1;
}

/* Is there an object behind order[k] that was drawn in some of the same dots? */
static int over_another(unsigned k)
{
	const uint32_t o = now.order[k];

	while (++k < now.n)
		if ((now.order[k] >> 8 & 255) - (o >> 8 & 255) + 7 < 15 && (now.order[k] & 255) - (o & 255) + 15 < 31)
			return 1;
	return 0;
}

/* now.rows has n rows of an object that lie in the line y and behind it, from the dot x on.  What is left of them, if
 * the cells of a plane are in front where they have another colour than 0?  behind is 0: only those with FRONT are.
 * dots: those where this plane is seen.  again: where the object is hidden the background is drawn once more */
static RARE void hide(const plane_t *p, unsigned dots, int x, unsigned y, unsigned n, int behind, int again)
{
	const unsigned s = (unsigned)(x - p->x) & 7, col = p->col + (unsigned)((x - p->x) >> 3);
	const unsigned left = (0xff << s & 0xff) * 0x101, right = (0xff >> (8 - s)) * 0x101;

	for (unsigned to, i = 0; i < n; i = to) {
		const unsigned row = p->row + y - now.first + i;	/* these show the same row of the map */
		cell_t a, b;

		to = i + 8 - (row & 7);
		if (to > n)
			to = n;
		look_at(&a, p, row, col);
		look_at(&b, p, row, col + 1);
		if (!(behind | ((a.attribute | b.attribute) & FRONT)))
			continue;
		for (unsigned k = i, r = row & 7; k < to; k++, r++) {
			const unsigned of_a = behind | (a.attribute & FRONT) ? bits_of(&a, r) << s & left : 0;
			const unsigned of_b = behind | (b.attribute & FRONT) ? bits_of(&b, r) >> (8 - s) & right : 0;
			const unsigned bits = of_a | of_b, w = now.rows[k], hidden = (bits | bits >> 8) & (w | w >> 8) & dots;

			now.rows[k] = (uint16_t)(w & ~(hidden * 0x101));
			if (!again)
				continue;
			for (unsigned d = 0; d < 8; d++)
				if (hidden << d & 0x80)
					(gb_picture[y + k] + x)[d] = one_dot(now.pairs.back[(d < 8 - s ? a : b).attribute & 7], bits, d);
		}
	}
}

RARE const uint16_t *painter_rows(unsigned k, unsigned y, unsigned row, unsigned n)
{
	const uint32_t o = now.order[k];
	const int x = (int)(o >> 8 & 255) - 8, behind = (int32_t)o < 0;
	const half_t *from = (const half_t *)(now.vram + (o >> 12 & 0xff0) + (o >> 14 & 0x2000)) + row;
	int step = 1, seen = behind;

	if (o >> 24 & UPSIDE_DOWN) {
		from += now.height - 1 - 2 * (int)row;
		step = -1;
	}
	for (unsigned i = 0; i < n; i++, from += step)
		now.rows[i] = now.dropped && now.without[k] >> (row + i) & 1 ? 0 :
			(uint16_t)(o >> 24 & TURNED ? turn(*from) : *from);
	for (unsigned i = 0; i < n + 7; i += 8)
		seen |= now.over >> ((now.at.row + y - now.first + i) >> 3 & 31) & 1;
	if (gb.lcd.lcdc & 1 && (seen || (now.two && now.over))) {
		const int again = over_another(k), before = now.at.x - x;	/* dots that are left of the second plane */
		const int others = now.too_many < 0 ? before : before - 1;

		if (now.two && others > 0)
			hide(&now.behind, others > 7 ? 255 : 255 & ~(255 >> others), x, y, n, behind, again);
		if (before < 8)
			hide(&now.at, before > 0 ? 255 >> before : 255, x, y, n, behind, again);
	}
	return now.rows;
}

/* ---------------------------------------------------------------- lines */

/* gb.lcd.  They are far behind the begin of gb, and the compiler shall not go that way again for each of them */
static inline const lcd_t *registers_now(void)
{
	const lcd_t *l = &gb.lcd;

	__asm__("" : "+r"(l));
	return l;
}
/* this is a CGB: from there */
static inline int is_cgb(const lcd_t *l) { return *((const uint8_t *)l - offsetof(gb_t, lcd) + offsetof(gb_t, cgb)); }

/* The plane that is drawn.  x: where its cell col begins */
static inline void take(const uint8_t *map, unsigned row, unsigned col, int x)
{
	now.at.map = map;
	now.at.row = row;
	now.at.col = col;
	now.at.x = x;
	now.at.cells = (unsigned)(GB_WIDTH + 7 - x) >> 3;
	now.at.to = now.line + 16 + 2 * (x & ~1);
}
/* Background and window are both seen, or there is a dot too many */
static RARE void both(int windows, unsigned window_line)
{
	const lcd_t *const l = registers_now();
	const unsigned fine = l->scx & 7;
	const int x = l->wx - 7;

	now.behind = now.at;
	if (windows == 1)
		take(now.vram + (l->lcdc & 0x40 ? 0x1c00 : 0x1800), window_line, 0, x);
	else {					/* [9.9]: one dot, and the background goes on behind it */
		now.too_many = x;
		take(now.at.map, now.at.row, (now.at.col + ((unsigned)(x + (int)fine) >> 3)) & 31, x + 1);
	}
	now.behind.cells = (unsigned)(now.at.x - now.behind.x + 7) >> 3;
	now.two = now.at.x > 0;
}
/* where the planes lie */
static inline void planes(const lcd_t *l, int windows, unsigned window_line)
{
	const unsigned lcdc = l->lcdc, other = lcdc & 0x10 ? 0 : 0x80;	/* 8800-97FF: 128 comes first */

	now.two = 0;
	now.too_many = -100;
	now.at.mask = 0x3e0;
	now.at.other = other;
	now.at.tiles = now.vram + (other << 4);
	if (windows == 1 && l->wx <= 7 && (is_cgb(l) || lcdc & 1)) {
		const unsigned out = l->wx ? 7 - l->wx : 7 + (l->scx & 7);		/* [9.7] */

		take(now.vram + (lcdc & 0x40 ? 0x1c00 : 0x1800), window_line, out >> 3, -(int)(out & 7));
		return;
	}
	take(now.vram + (lcdc & 8 ? 0x1c00 : 0x1800), now.first + l->scy, l->scx >> 3, -(l->scx & 7));
	if (!is_cgb(l) && !(lcdc & 1)) {
		now.at.map = now.at.tiles = (const uint8_t *)nothing;
		now.at.mask = now.at.other = 0;
	} else if (windows && l->wx < GB_WIDTH + 7) {
		both(windows, window_line);
	}
}

static RARE void begin(void)
{
	forget();
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		now.spans[y].lines = 0;
	for (unsigned p = 0; p < 16; p++)
		for (unsigned i = 0; i < 4; i++)	/* none is right */
			raw[p][i] = (uint16_t)~((const half_t *)(gb.lcd.bgp_ram + 8 * p))[i];
	now.palettes = 0xffff;
	now.bgp = (uint8_t)~gb.lcd.bgp;
	now.vram = gb.vram;
	now.height = 0;
	now.list += 2;
	now.copied = 0;
	now.look++;
	now.stale = 1;
	now.known = 1;
}

/* two planes, one beside the other */
static RARE void draw_both(unsigned from, unsigned lines)
{
	const plane_t right = now.at;

	now.at = now.behind;
	draw_cells(from, lines, 0, now.at.cells);
	now.at = right;
	if (now.at.cells)
		draw_cells(from, lines, 0, now.at.cells);
	if (now.too_many >= 0)
		for (unsigned y = from; y < from + lines; y++)
			gb_picture[now.first + y][now.too_many] = *(const half_t *)now.pairs.back[0];
}
/* wipe() for two planes: whole lines, where so many objects of gone[] were; all: where those of order[] are, too */
static RARE void wipe_both(unsigned gone, int all)
{
	uint32_t where = all ? now.where : 0;

	for (unsigned k = 0; k < gone; k++)
		where |= (now.height_gone == 16 ? 7u : 3u) << ((now.gone[k] & 255) >> 3);
	for (unsigned to, from = 0; from < now.lines; from = to) {
		to = ((now.first + from) | 7) + 1 - now.first;
		if (to > now.lines)
			to = now.lines;
		if (where >> ((now.first + from + 16) >> 3) & 1)
			draw_both(from, to - from);
	}
}
/* Another span had these lines */
static ALONE void own(unsigned first, unsigned last)
{
	for (unsigned y = first; y <= last; y++) {
		now.spans[now.owner[y]].lines = 0;
		now.owner[y] = (uint8_t)first;
	}
}
/* Rows of the map are other than they were: in the lines of this span */
static RARE int draw_rows(const span_t *s)
{
	const unsigned row = now.at.row & 7;
	const uint32_t *const changed = noted.changed[now.at.map == now.vram + 0x1c00];
	int any = 0;

	if (!now.at.mask)
		return 0;
	for (unsigned to, from = 0; from < now.lines; from = to) {
		to = ((row + from) | 7) + 1 - row;
		if (to > now.lines)
			to = now.lines;
		if (changed[(now.at.row + from) >> 3 & 31] > s->memory) {
			draw_cells(from, to - from, 0, now.at.cells);
			any = 1;
		}
	}
	return any;
}

HOT void paint(unsigned first, unsigned last, int windows, unsigned window_line)
{
	const lcd_t *const l = registers_now();
	const unsigned lcdc = l->lcdc;
	const int cgb = is_cgb(l);
	span_t *const s = now.spans + first;
	uint32_t key, registers, colours, list = 0;
	unsigned same, old, whole;

	if (!now.known)
		begin();
	if (cgb) {
		if (now.palettes)
			colours_cgb();
		colours = now.colours;
	} else {
		if ((l->obp[0] ^ now.obp[0]) | (l->obp[1] ^ now.obp[1]))
			now.look++;
		colours = l->bgp;
	}
	if (lcdc & 2) {
		const unsigned by_x = !cgb || l->opri;

		if (now.stale || by_x != now.by_x)
			sort(by_x, lcdc & 4 ? 16 : 8);
		list = now.list;
	}
	key = (last + 1) | (windows ? (unsigned)windows << 8 | window_line << 16 : 0);
	registers = *(const half_t *)&l->scy | (windows ? (uint32_t)l->wx << 16 : 0) | (lcdc & 0x59) << 24;
	same = s->lines == key && s->registers == registers;
	old = s->memory != now.memory;		/* and perhaps only the same bytes were written */
	if (same && old && s->noted == noted.set) {
		if (noted.memory != now.memory)
			compare();
		old = s->noted != noted.set || noted.newest > s->memory;
	}
	whole = !same || s->colours != colours || (old && s->noted != noted.set);
	list = list && now.where >> ((first + 16) >> 3) & ((2u << ((last >> 3) - (first >> 3))) - 1) ? list : 0;
	if (list && now.suspect & TILES) {
		if (!whole && s->list == list) {
			object_tiles(first, last);
		} else {
			now.look++;
			now.copied = now.suspect = 0;
		}
	}
	if (!whole && !old && s->list == list && (!list || s->look == now.look)) {
		s->memory = now.memory;
		return;
	}

	if (!cgb && ((l->bgp ^ now.bgp) | (l->obp[0] ^ now.obp[0]) | (l->obp[1] ^ now.obp[1])))
		colours_dmg();
	now.first = first;
	now.lines = last - first + 1;
	now.line = (uint8_t *)gb_picture[first] - 16;
	planes(l, windows, window_line);
	if (whole || (old && now.two) || (s->list && s->list + 1 < now.list)) {
		if ((s->lines & 255) != last + 1)	/* else these lines are its own already */
			own(first, last);
		now.over = 0;
		if (now.two)
			draw_both(0, now.lines);
		else
			draw_cells(0, now.lines, 0, now.at.cells);
		/* A picture that does not move is noted when memory was written once; but not at once again when that has
		 * failed.  When it begins to move, what was noted is of no use */
		if (!same) {
			if (s->noted == noted.set)
				forget();
			s->noted = 0;
		} else if (old) {
			s->noted = s->noted || now.lines < 16 ? 0 : note_all();
		}
	} else {
		now.over = s->over;
		if (old && draw_rows(s))
			s->noted = note_all();
		if (s->list) {
			const int all = !list || s->look != now.look || now.dropped || now.dropped_before;
			const unsigned gone = s->list == now.list ? 0 : now.n_gone;

			if (now.two) {
				wipe_both(gone, all);
			} else {
				wipe(now.gone, gone, now.height_gone);
				if (all)
					wipe(now.order, now.n, now.height);
			}
		}
	}
	s->lines = key;
	s->registers = registers;
	s->colours = colours;
	s->list = list;
	s->look = now.look;
	s->memory = now.memory;
	s->over = now.over;
	if (list) {
		now.care = now.dropped || (now.over && lcdc & 1) ? 1u << 31 : 0;
		painter_objects(&now);
	}
}
