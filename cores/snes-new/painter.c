/* SPDX-License-Identifier: MIT
 *
 * painter.c: the fast painter, in place of ppu.c when PAINTER is set.  It gives the same picture, dot by dot.
 *
 * ppu.c is the description of what is right: this file was written from it and from the test piece step1/painter.h,
 * and test/painter.c compares the two.  No source of an emulator was read for it.
 *
 * How it works:
 * - ppu_line() only notes that a line is due.  What a program changes between the lines goes on a list, and the picture
 *   is drawn in one go when it is over, or before something changes that is not on the list: the picture memory and the
 *   memory of the sprites (ppu_finish()).  The machine notices nothing of it.
 * - The picture is cut into bands in which no register changes but those that a line may have for itself (is_own()), and those
 *   into blocks of up to 8 lines, as the rows of tiles lie.  One block is finished, all layers from back to front, before the
 *   next begins.
 * - A block that is what it was in the last picture is not drawn again, and of one where only sprites moved only the columns
 *   where they are: as_before().  Every block notes what it was made from.
 * - For a block it is decided once what there is to draw, and in which order: block(), prepare(), in_order().  A layer that lies
 *   behind a full one is left out, and so are tiles behind full tiles.
 * - Tiles are kept unpacked: one word for the 8 dots of a row, 4 bits each.  "Empty" and "no hole in it" are known for
 *   each tile, so empty tiles cost nothing and full ones are drawn without a test.
 * - The map of a layer is read once for a row of tiles, not once for a line.  It gives a list of items, one for each tile; a
 *   short loop (draw_items) draws them.  Sprites give items too.
 * - Windows and the edges of the screen are a mask of 4 bits a dot, ANDed to the row of the tile.
 * - Colours in the palettes are finished: brightness, and colour math with the fixed colour.  Only math between two
 *   screens, or where a window decides about it, needs a pass over the dots: both screens are drawn into buffers that
 *   stay in the cache, and only the sum goes into the picture.  Columns in which nothing takes part in it are only copied.
 * - What is seldom (mosaic, 512 dots, offset per tile, the borders of mode 7, too many sprites) is drawn line by line:
 *   each layer into a line of numbers of colours, and those one over the other.
 * - What is needed for each block has places in memory where it does not push itself out of the cache: struct painter.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "snes.h"

/* numbers of what can change between two lines: 00-33 like the register, but with the value it has in sn */
enum { SCROLL = 0x0d, MATRIX = 0x1b, FIXED = 0x32, SCROLL7 = 0x34, FIRST = 0x36, VALUES = 0x37, COLOUR = 0x100 };
/* Colours that are mixed later lie as the console wants them, red 11-15, green 6-10, blue 0-4.  Bit 5 is free: */
#define MARK 0x20u			/* takes part in the math; of the second screen: may be halved */
#define THERE 0x8000u			/* of a number of a colour: there is a dot here */
#define LOG 8192
#define MIXED 4				/* lines in a block when two screens are mixed, else 8 */
#define PITCH 256

/* src: the top row of the tile on the screen; dst: in bytes, is added to where the block lies; pal: address | flags */
typedef struct { uint32_t src; int32_t dst; uint32_t pal, mask; } item_t;
enum { I_FULL = 1, I_HFLIP = 2, I_VFLIP = 4, I_ALIKE = 8 };	/* no hole; all dots have one colour */
enum { EMPTY = -1, UNKNOWN, HOLES, SOLID, ALIKE };	/* a tile: no dot at all, to be unpacked, some dots, all, all of one colour */

/* The items of one row of tiles of a layer, for both priorities.  They stay while nothing of the layer changes.  A list has
 * the 32 columns of a line, or 33 if the tiles do not begin at its left edge, or more if the lines of a block are scrolled
 * sideways by different ways. */
#define MOST 40
typedef struct {
	uint32_t row, col, many, gen, vis_gen;	/* what it was made for */
	uint32_t hofs;			/* n, first and edge are right for this scroll value */
	uint32_t uses;			/* which colours of a set, see set_t */
	uint32_t holes[2], empty[2];	/* a bit for each column: its tile is not solid; it is empty */
	uint32_t hidden, out;		/* columns whose tiles of priority 0, or of both, were left out */
	uint32_t tiles, fine, maps, rows;	/* where they are read, see kept_t */
	uint32_t k;			/* the set in which the palettes lie */
	int n[2], all[2];		/* items that are on the screen, and all of them */
	item_t *first[2];
	item_t *edge[2];		/* the tiles at the left and the right edge, if they have items */
	item_t it[MOST];		/* those of priority 0 from the front, those of priority 1 from the back */
} rowlist_t;
/* the same for layers with bent columns or 512 dots: see draw_bent() */
typedef struct { uint8_t from, rows, at; uint8_t n[2]; } part_t;
typedef struct {
	uint32_t block;			/* made for this one */
	int parts;
	part_t part[33 * 2];
	item_t it[2][33 * 4];
	uint32_t half[33][MIXED];	/* mode 5: 8 dots for each column and line */
} bent_t;
typedef struct { uint32_t gen; uint32_t *w; uint8_t all, none; } vis_t;	/* w[1..32]: where to draw; everywhere, nowhere */
typedef struct { int16_t x, y; uint8_t w, h, pri, pal, flip; uint16_t tile; } sprite_t;	/* tile: in all of the picture memory */

/* The colours are kept in 4 sets: 0 finished, 1 finished with the math of the fixed colour, 2 to be mixed, with MARK, 3
 * without.  Only those are made that a tile uses (made[]: bits 0-15 for the 16 parts of pal, 16-23 for those of two, 24-31 for
 * the 8 tables of pairs).  The sets lie behind each other, so a list of items changes to another set by adding a number. */
enum { PLAIN, MATH, WITH, WITHOUT, SETS };
typedef struct {
	uint32_t pair[8][256];		/* two dots of 4 bits -> their two colours, for the 8 palettes of the backgrounds */
	uint32_t pair2[32][256];	/* the same for the 32 palettes of 4 colours: only 16 of the 256 are used */
	uint16_t direct[8 * 256];
	uint16_t pal[256];
	uint16_t two[32 * 16];		/* the palettes of 4 colours, each with room for 16 */
} __attribute__((aligned(1024))) set_t;

/* what may be another one in each line of a block; R has those of the first line */
typedef struct { uint16_t scroll[8], m7[6], scroll7[2], back, fixed; } own_t;
/* lines of a block that show the same row of tiles, scrolled the same way */
typedef struct {
	rowlist_t *li;
	uint16_t row, hofs;
	uint8_t at, rows, from;		/* its first line in the block, how many, its first line in the row of tiles */
	uint32_t holes;			/* columns of the screen in which not all is covered */
	uint32_t hidden, out;		/* tiles that need no item, see rowlist_t */
} strip_t;
/* What a screen shows in the lines of a block.  A layer and a priority together are the number layer * 4 + priority; layer 4
 * are the sprites. */
#define END 20
typedef struct {
	uint32_t some;			/* what there is, a bit for each of these numbers */
	uint32_t has[5];		/* the columns of 8 dots in which there is something */
	uint32_t open;			/* those in which the colour behind all may be seen */
	uint32_t seen;			/* the others are of no interest */
	uint32_t covers;		/* layers without a hole: a bit for the lowest number they have */
	uint8_t todo[END + 1];		/* what is to be drawn, from back to front, and END */
	uint8_t fills;			/* before that, the colour behind all */
	uint8_t first[4], strips[4];	/* where the strips of a layer are, and how many */
	uint8_t stay[4];		/* no list is made for two strips in turn */
	uint32_t used;
	strip_t strip[4 * 8];
} screen_t;
/* The colour math of a block.  does and dark have bit 0 for dots outside of the window and bit 1 for those inside.  with: the
 * layers that take part, and bit 5 for the colour behind all; need: the columns in which something of them is */
typedef struct {
	uint32_t hires, with, two, need, minus, half, op, cgw, does, dark, win[32];
} math_t;

/* The registers and colours of a picture.  Those of the last one are gone through once more beside those of this one, to find
 * out where they are the same: see as_before(). */
typedef struct {
	uint32_t regs[VALUES];		/* at the first line; those of the last picture then go along with the lines, as cg does */
	uint16_t cg[256];
	uint16_t mark[241];		/* how much of the list counts for a line */
	uint32_t log[LOG];		/* what changes between the lines: register or colour << 16 | value */
} story_t;
/* What a block of lines was drawn with.  It may say too much, but never too little. */
typedef struct {
	uint32_t tiles, fine;		/* the tiles: 2 KiB of the picture memory for a bit; 512 bytes, the same bit for all 16 KiB apart */
	uint32_t maps, rows;		/* the maps: 2 KiB for a bit; which of the 32 rows in there, of 64 bytes each */
	uint32_t colours;		/* a bit for each 16 */
	uint32_t tiles_s, fine_s;	/* the tiles of the sprites */
} kept_t;
#define BLACK 255			/* in W.kept: this line is dark, and no block */

/* Line l, from 0, lies in zone (l + phase) >> 3.  They begin where the rows of tiles of the first layer do, so that a block
 * has whole tiles of it and no sprite comes or goes in between. */
#define ZONES 31

/* What is needed for each block has to stay in the cache of the data.  That has 16 KiB, and only two places for lines whose
 * addresses are the same modulo 8 KiB.  So all of it lies at a round address, and in each 8 KiB only what is seldom needed lies
 * where the lines are that are drawn: in the first half. */
static struct painter {
	uint16_t lines[8 * 256];	/* what is being drawn.  It stays in the cache; the picture does not */

	/* 1000h: the items of a block that has whole rows of tiles, and what is looked at for each block */
	rowlist_t lists[4];		/* see list_of() */
	uint8_t own_of[8];		/* line of the block -> its own values */
	int owns;			/* how many there are */
	int own_old;			/* a value changed since the first of them was made */
	uint32_t blocks;
	uint32_t layer_gen, win_gen, gen;
	uint32_t numbered;		/* layers that are drawn from number[] */
	int whole7;			/* mode 7: there is nothing behind the first layer but the colour behind all */
	int usual;			/* the first 224 lines are where they are without interlace and 512 dots: in W.picture[0] */
	uint32_t made[SETS], direct_ok;	/* see set_t */
	uint32_t vis_for[2];
	uint8_t last_set[2][4];		/* in which a layer was drawn: likely the next list is wanted there, too */
	uint16_t behind[2][8];		/* the colour behind all of a screen, for each of own */
	int nspr, phase, sorted_zone;
	uint32_t zone_has[2];		/* columns of 8 dots with sprites, without and with the palettes that take part in the math */
	uint8_t sorted_from[5];		/* see sorted */
	int any_oddly, any_over;	/* there are such lines */
	int sprites_to;			/* all that is known of the sprites is right for the lines before this one */
	uint32_t regs[VALUES];		/* the values while it draws */
	math_t math;
	vis_t vis[2][5];
	own_t own[8];
	screen_t screens[2];
	uint8_t nzone[ZONES], sorted[256];	/* the sprites of one zone, from back to front, for each priority */

	story_t *is, *was;		/* this picture, and the last one that was drawn */
	int upto;			/* all lines before this one are drawn, or as they were */
	uint32_t other[2];		/* a bit for each register that is not what it was here in the last picture; 37h: colour 0 */
	uint32_t matters[2];		/* the registers that are of interest, with what is on now */
	int matters_old;
	uint32_t other_colours;		/* the same for the colours, a bit for each 16 */
	uint8_t others[16];		/* how many of them */
	kept_t uses;			/* what the block that is being drawn needs; colours as in made[] */
	/* What is not what it was when the last picture was drawn, and, in _next, what the next picture will find so: that is what
	 * changes while a picture is drawn already, or while nobody looks. */
	uint32_t parts_new, parts_next;	/* the picture memory, 2 KiB for a bit */
	uint32_t rows_new[32], rows_next[32];	/* and in these, 64 bytes for a bit */
	uint32_t cols_new[30], cols_next[30];	/* for 8 lines each: the columns of 8 dots in which a sprite came or went */
	int passed;			/* there are blocks of this picture already */
	uint32_t sprites_for;		/* the registers with which they were found */
	int from, to;			/* only these columns of the block are drawn */
	uint8_t kept[256];		/* a block begins with this line, has so many, and could stay as it is; or BLACK */

	/* 3000h: the same for the second screen */
	rowlist_t lists2[4] __attribute__((aligned(4096)));
	uint32_t shown[2][5][34];	/* see vis_t */
	uint16_t steps[2][3][32];	/* what becomes of the 32 steps of red, green and blue in the sets 0 and 1 */
	uint16_t cg[256];
	uint32_t now[VALUES];		/* the values at the end of the list */
	uint8_t mosaic_line[241];	/* where the block of the mosaic begins, if mosaics is set; else each line is one */
	const uint16_t *where[SCREEN_ROWS];	/* for each row of the picture; bit 0: it has 512 dots */
	uint16_t newest[SCREEN_ROWS / 2];
	uint8_t oam[544] __attribute__((aligned(4)));	/* as find_sprites() saw it */

	/* 5400h: rows of tiles that go on in the next block */
	rowlist_t odd_lists[4] __attribute__((aligned(1024)));
	sprite_t spr[2 * 128];		/* one that goes over the lower edge of the 256 lines comes twice */
	uint8_t oddly[240];		/* this line has to be drawn dot by dot */
	uint8_t over[240];		/* the two flags of 213E */
	uint8_t crowd[241];		/* how many are on a line */
	/* a palette that gives the number of the colour instead, | THERE; 0 is nothing.  m7_line() wants a palette at such an address */
	uint16_t numbers[256] __attribute__((aligned(512)));

	/* 7400h, and the same for the second screen */
	rowlist_t odd_lists2[4] __attribute__((aligned(1024)));
	uint32_t spread[256], spread8l[256], spread8h[256];
	set_t set[SETS];
	/* brightness for mixed colours: red and green together, and at 1024 blue */
	uint16_t dim[2048] __attribute__((aligned(4096)));
	uint8_t zone[ZONES][256];	/* the sprites in it, the first in front */
	kept_t kept_of[241];		/* what the blocks in kept were made from */
	/* the map and the dots of mode 7, separated.  m7_line_flat() puts the number of a column into the low bits of an address */
	uint8_t m7map[16384] __attribute__((aligned(128))), m7pix[16384];
	uint32_t t2[4096 * 8], t4[2048 * 8], t8[1024 * 16];
	int8_t s2[4096], s4[2048], s8[1024];
	uint16_t picture[2][239][256], wide[2][239][512];
	bent_t bent[2][2];
	story_t story[2];
} *painter;
#define W (*painter)
#define R W.regs
#ifdef PAINTER_ASM
_Static_assert(offsetof(struct painter, lists) == 0x1000 && offsetof(struct painter, lists2) == 0x3000 &&
	       offsetof(struct painter, odd_lists) == 0x5400 && offsetof(struct painter, odd_lists2) == 0x7400, "see above");
#endif

/* addresses in 32 bits: on a computer with 64 they are counted from where W lies */
#if UINTPTR_MAX > 0xffffffffu
#define BASE ((uintptr_t)painter)
#else
#define BASE 0u
#endif
#define adr(p) ((uint32_t)((uintptr_t)(p) - BASE))
#define at(type, a) ((const type *)(BASE + (a)))

uint8_t snes_blind, snes_wide, snes_alone;
uint8_t painter_waits;			/* lines are noted and not drawn */
uint32_t painter_touched[2];
uint32_t painter_dirty[32];		/* a bit for each 64 bytes of the picture memory: it changed */
uint8_t painter_sprites;		/* the memory of the sprites changed */

static uint32_t logged, done;		/* how many entries the list has, and how many are in R and W.cg */
static uint32_t compared;		/* how many of the list of the last picture are in W.was->regs and ->cg */
static int marked;			/* mark is right up to this line */
static int nowhere = 1;			/* W.is is not the whole of a picture that was drawn */
static int forget = 1;			/* the last picture is of no use */
static int mosaics;
static int first_line, last_line, blind, field, alone;
static uint32_t m7old[16];		/* like painter_dirty, for the half that mode 7 uses */
static uint8_t colours_new;
static uint32_t from_line(int line) { return mosaics ? W.mosaic_line[line] : (uint32_t)line; }

static const uint8_t *vram(uint32_t a) { return sn.vram + (a & 0xffff); }
static uint32_t vword(uint32_t a) { return *(const uint16_t *)(const void *)(sn.vram + (a & 0x7fff) * 2); }

/* ---------------------------------------------------------------- the inner loops, simple; painter_mips.S has fast ones */

#ifndef PAINTER_ASM
/* rows lines of n tiles; from: the first row of the tile, counted on the screen */
static void draw_items(const item_t *it, int n, int rows, uint16_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = at(uint32_t, it->src);
		const uint16_t *pal = at(uint16_t, it->pal & (it->pal & I_FULL ? ~1023u : ~31u));
		uint16_t *d = to + it->dst / 2;
		int step = it->pal & I_VFLIP ? -1 : 1, twice = it->pal & I_FULL ? 2 : 1;

		s += step * from;
		for (int r = 0; r < rows; r++, s += step, d += PITCH) {
			uint32_t w = *s & it->mask;

			for (int k = 0; w; k++, w >>= 4)
				if (w & 15)	/* in the table of pairs: the left dot of the pair w, 0 */
					d[it->pal & I_HFLIP ? 7 - k : k] = pal[(w & 15) * (unsigned)twice];
		}
	}
}
static void draw_items8(const item_t *it, int n, int rows, uint16_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = at(uint32_t, it->src);
		const uint16_t *pal = at(uint16_t, it->pal & ~31u);
		uint16_t *d = to + it->dst / 2;
		int step = it->pal & I_VFLIP ? -2 : 2;

		s += step * from;
		for (int r = 0; r < rows; r++, s += step, d += PITCH)
			for (int k = 0; k < 8; k++) {
				uint32_t c = s[k >> 2] >> 8 * (k & 3) & 255;

				if (c && it->mask >> 4 * k & 1)
					d[it->pal & I_HFLIP ? 7 - k : k] = pal[c];
			}
	}
}
/* dots of mode 7.  x, y: 10 bits before the point, at the top of the word; k: step of x, step of y, map, dots, palette, how
 * many, a multiple of 4 and not 0 */
static void m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k)
{
	const uint8_t *map = at(uint8_t, k[2]), *pix = at(uint8_t, k[3]);
	const uint16_t *pal = at(uint16_t, k[4]);

	for (uint32_t i = 0; i < k[5]; i++, x += k[0], y += k[1])
		*to++ = pal[pix[(uint32_t)map[y >> 25 << 7 | x >> 25] << 6 | (y >> 22 & 7) << 3 | (x >> 22 & 7)]];
}
static void m7_over(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k)	/* what is there stays where the dot is 0 */
{
	const uint8_t *map = at(uint8_t, k[2]), *pix = at(uint8_t, k[3]);
	const uint16_t *pal = at(uint16_t, k[4]);

	for (uint32_t i = 0; i < k[5]; i++, x += k[0], y += k[1], to++) {
		uint32_t c = pix[(uint32_t)map[y >> 25 << 7 | x >> 25] << 6 | (y >> 22 & 7) << 3 | (x >> 22 & 7)];

		if (c)
			*to = pal[c];
	}
}
#define m7_line_flat m7_line
#define m7_over_flat m7_over
#else
extern void draw_items(const item_t *it, int n, int rows, uint16_t *to, int from);
extern void draw_items8(const item_t *it, int n, int rows, uint16_t *to, int from);
extern void m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
extern void m7_line_flat(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);	/* the same if k[1] is 0 */
extern void m7_over(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
extern void m7_over_flat(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
#endif

/* ---------------------------------------------------------------- tiles */

static __attribute__((noinline)) int unpack(uint32_t t, unsigned bits)
{
	const uint8_t *v = vram(t * bits * 8);
	uint32_t *o = bits == 2 ? W.t2 + t * 8 : bits == 4 ? W.t4 + t * 8 : W.t8 + t * 16, all = 0, every = ~0u, hole = 0;
	int state;

	for (int r = 0; r < 8; r++, v += 2) {
		uint32_t w = 0;

		if (bits == 8) {
			uint32_t b = 0;

			for (unsigned p = 0; p < 8; p++) {
				w |= W.spread8l[v[(p >> 1) * 16 + (p & 1)]] << p;
				b |= W.spread8h[v[(p >> 1) * 16 + (p & 1)]] << p;
			}
			*o++ = w;
			*o++ = b;
			all |= w | b;
			hole |= ((w - 0x01010101) & ~w & 0x80808080) | ((b - 0x01010101) & ~b & 0x80808080);
			continue;
		}
		w = W.spread[v[0]] | W.spread[v[1]] << 1;
		if (bits == 4)
			w |= W.spread[v[16]] << 2 | W.spread[v[17]] << 3;
		*o++ = w;
		all |= w;
		every &= w;
		hole |= (w - 0x11111111) & ~w & 0x88888888;
	}
	state = !all ? EMPTY : hole ? HOLES : bits != 8 && all == every && all == (all & 15) * 0x11111111 ? ALIKE : SOLID;
	(bits == 2 ? W.s2 : bits == 4 ? W.s4 : W.s8)[t] = (int8_t)state;
	return state;
}

/* ---------------------------------------------------------------- colours */

static uint32_t math15(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)
{
	uint32_t r = 0;

	for (int s = 0; s < 15; s += 5) {
		int x = (int)(a >> s & 31), y = (int)(b >> s & 31);

		x = minus ? x - y : x + y;
		if (half)
			x >>= 1;
		r |= (uint32_t)(x < 0 ? 0 : x > 31 ? 31 : x) << s;
	}
	return r;
}
static uint16_t finish(uint32_t c)	/* brightness, and the order of the console */
{
	const uint8_t *s = snes_sixth[R[0] & 15];

	return (uint16_t)(s[c & 31] >> 1 << 11 | s[c >> 5 & 31] << 5 | s[c >> 10 & 31] >> 1);
}
static uint16_t to_mix(uint32_t c)	/* without brightness */
{
	return (uint16_t)((c & 31) << 11 | (c & 0x3e0) << 1 | (c >> 10 & 31));
}
/* n colours as set k has them */
static __attribute__((noinline)) void in_set(int k, const uint16_t *from, uint16_t *to, int n)
{
	const uint16_t *red = W.steps[k & 1][0], *green = W.steps[k & 1][1], *blue = W.steps[k & 1][2], *end = from + n;

	do {
		uint32_t c = *from++;

		*to++ = k < WITH ? red[c & 31] | green[c >> 5 & 31] | blue[c >> 10] :
			(uint16_t)(k == WITH ? to_mix(c) | MARK : to_mix(c));
	} while (from != end);
}
/* Before set 0 or 1 is used.  The three colours of the fixed colour often change one by one. */
static __attribute__((noinline)) void need_set(int k, uint32_t fix, uint32_t minus, uint32_t half)
{
	static uint32_t was[2][3], all[2];
	const uint8_t *s = snes_sixth[R[0] & 15];
	uint32_t is = ((R[0] & 15) << 17 | minus << 16 | half << 15 | (k == PLAIN ? 0 : fix)) + 1;
	int changed = 0;

	if (all[k] == is)			/* mostly */
		return;
	all[k] = is;

	for (int c = 0; c < 3; c++, fix >>= 5) {
		int f = k == PLAIN ? 0 : minus ? -(int)(fix & 31) : (int)(fix & 31);
		uint32_t key = ((R[0] & 15) << 7 | (uint32_t)(f + 31) << 1 | half) + 1;

		if (was[k][c] == key)
			continue;
		was[k][c] = key;
		changed = 1;
		for (int i = 0; i < 32; i++) {
			int x = i + f;
			uint32_t v = s[x < 0 ? 0 : x >> half > 31 ? 31 : x >> half];

			W.steps[k][c][i] = (uint16_t)(c == 0 ? v >> 1 << 11 : c == 1 ? v << 5 : v >> 1);
		}
	}
	if (changed) {
		W.made[k] = 0;
		W.direct_ok &= ~(0x101u << k);
	}
}
static void make_pairs(int k, uint32_t p)
{
	const uint16_t *c = W.set[k].pal + p * 16;
	uint32_t *o = W.set[k].pair[p];

	for (uint32_t i = 0; i < 16; i++, o += 16) {
		uint32_t hi = (uint32_t)c[i] << 16;

		for (uint32_t j = 0; j < 16; j += 4) {
			o[j] = hi | c[j]; o[j + 1] = hi | c[j + 1]; o[j + 2] = hi | c[j + 2]; o[j + 3] = hi | c[j + 3];
		}
	}
}
static void make_pairs2(int k, uint32_t p)
{
	const uint16_t *c = W.set[k].two + p * 16;
	uint32_t *o = W.set[k].pair2[p], c0 = c[0], c1 = c[1], c2 = c[2], c3 = c[3];

	for (uint32_t i = 0; i < 4; i++, o += 16) {
		uint32_t hi = (uint32_t)c[i] << 16;

		o[0] = hi | c0; o[1] = hi | c1; o[2] = hi | c2; o[3] = hi | c3;
	}
}
/* the colours of set k that are missing: bits as in made[] */
static __attribute__((noinline)) void make_colours(int k, uint32_t miss)
{
	set_t *s = &W.set[k];
	uint32_t two = miss >> 16 & 255, pairs = miss >> 24, pal = ((miss & 0xffff) | two | pairs) & ~W.made[k];

	W.made[k] |= miss | pal;
	for (uint32_t i = 0; pal; pal >>= 1, i += 16)
		if (pal & 1)
			in_set(k, W.cg + i, s->pal + i, 16);
	for (uint32_t i = 0; two; two >>= 1, i += 16) {
		if (!(two & 1))
			continue;
		for (uint32_t j = i; j < i + 16; j++)
			s->two[(j & ~3u) * 4 + (j & 3)] = s->pal[j];
		for (uint32_t p = i >> 2; p < (i >> 2) + 4; p++)
			make_pairs2(k, p);
	}
	for (uint32_t p = 0; pairs; pairs >>= 1, p++)
		if (pairs & 1)
			make_pairs(k, p);
}
static void need_colours(int k, uint32_t uses)
{
	uint32_t miss = uses & ~W.made[k];

	W.uses.colours |= uses;
	if (miss)
		make_colours(k, miss);
}
/* The table of pairs for palette q of a layer with 4 or 16 colours.  Only modes 2 and 4 to 6 come here: in mode 0 each layer
 * would have palettes of its own, see palettes(). */
static uint32_t pairs(unsigned depth, int k, uint32_t q)
{
	if (depth == 4) {
		need_colours(k, 1u << (24 + q));
		return adr(W.set[k].pair[q]) | I_FULL;
	}
	need_colours(k, 1u << (16 + (q >> 2)));
	return adr(W.set[k].pair2[q]) | I_FULL;
}
static uint32_t direct(uint32_t c, uint32_t p)	/* BBGGGRRR and three lower bits bgr */
{
	return (c & 7) << 2 | (p & 1) << 1 | (c >> 3 & 7) << 7 | (p >> 1 & 1) << 6 | (c >> 6) << 13 | (p >> 2) << 12;
}
static void need_direct(int k)
{
	uint32_t whole = (R[5] & 7) != 7;	/* mode 7 has only the first of the 8 palettes */

	if (W.direct_ok >> (k + 8 * (int)whole) & 1)
		return;
	for (uint32_t i = 0; i < (whole ? 8 * 256 : 256); i++) {
		uint16_t c = (uint16_t)direct(i & 255, i >> 8);

		in_set(k, &c, &W.set[k].direct[i], 1);
	}
	W.direct_ok |= (whole ? 0x101u : 1u) << k;
}
/* colour i of one of the two pictures changes; one: how much more or less of its 16 are not the same in both */
static void colours_differ(uint32_t i, int one)
{
	uint32_t n = W.others[i >> 4] = (uint8_t)(W.others[i >> 4] + one), bit = 1u << (i >> 4);

	W.other_colours = n ? W.other_colours | bit : W.other_colours & ~bit;
}
static void differs(uint32_t i, int does)
{
	W.other[i >> 5] = (W.other[i >> 5] & ~(1u << (i & 31))) | (uint32_t)does << (i & 31);
}
static void new_colour(uint32_t i, uint32_t c)
{
	uint32_t was = W.was->cg[i];

	if (!i) {
		W.cg[0] = (uint16_t)c;
		W.own_old = 1;
		differs(VALUES, c != was);
		return;			/* the colour behind all; no tile uses it */
	}
	colours_differ(i, (c != was) - (W.cg[i] != was));
	W.cg[i] = (uint16_t)c;
	for (int k = 0; k < SETS; k++) {
		uint32_t *o = W.set[k].pair[0] + (i & ~15u) * 16;

		if (!(W.made[k] >> (i >> 4) & 1))
			continue;
		in_set(k, W.cg + i, W.set[k].pal + i, 1);
		c = W.set[k].pal[i];
		if (i >= 128)
			continue;
		if (W.made[k] >> (16 + (i >> 4)) & 1) {
			W.set[k].two[(i & ~3u) * 4 + (i & 3)] = (uint16_t)c;
			make_pairs2(k, i >> 2);
		}
		if (!(W.made[k] >> (24 + (i >> 4)) & 1))
			continue;
		for (uint32_t j = 0; j < 16; j++) {
			o[j * 16 + (i & 15)] = (o[j * 16 + (i & 15)] & 0xffff0000) | c;
			o[(i & 15) * 16 + j] = (o[(i & 15) * 16 + j] & 0xffff) | c << 16;
		}
	}
}

/* ---------------------------------------------------------------- windows: 4 bits for each dot, 32 words */

static void range(uint32_t *m, uint32_t l, uint32_t r)	/* sets l..r */
{
	for (uint32_t x = l & ~7u; x <= r; x += 8) {
		uint32_t w = ~0u;

		if (x < l)
			w &= ~0u << 4 * (l - x);
		if (x + 7 > r)
			w &= ~0u >> 4 * (x + 7 - r);
		m[x >> 3] |= w;
	}
}
/* select: 4 bits of 2123-5, logic: 2 bits of 212A-B; m: where the window is; 0: nowhere */
static int window(uint32_t *m, uint32_t select, uint32_t logic)
{
	static uint32_t a[32], b[32];

	if (!(select & 10))
		return 0;
	memset(a, 0, sizeof(a));
	memset(b, 0, sizeof(b));
	if (select & 2)
		range(a, R[0x26], R[0x27]);
	if (select & 8)
		range(b, R[0x28], R[0x29]);
	for (int i = 0; i < 32; i++) {
		uint32_t x = select & 1 ? ~a[i] : a[i], y = select & 4 ? ~b[i] : b[i];

		m[i] = !(select & 8) ? x : !(select & 2) ? y : logic == 0 ? x | y : logic == 1 ? x & y : logic == 2 ? x ^ y : ~(x ^ y);
	}
	return 1;
}
static void visible(int sub)
{
	if (W.vis_for[sub] == W.win_gen)
		return;
	W.vis_for[sub] = W.win_gen;
	for (int l = 0; l < 5; l++) {
		static uint32_t m[32];
		vis_t *v = &W.vis[sub][l];
		uint32_t any = 0, all = ~0u, other = 0;
		int cut = R[sub ? 0x2f : 0x2e] >> l & 1 &&
			  window(m, R[0x23 + (l >> 1)] >> (l & 1) * 4 & 15, (l < 4 ? R[0x2a] >> 2 * l : R[0x2b]) & 3);

		if (!cut && v->all)
			continue;
		for (int i = 0; i < 32; i++) {
			uint32_t w = cut ? ~m[i] : ~0u;

			other |= w ^ v->w[i + 1];
			v->w[i + 1] = w;
			any |= w;
			all &= w;
		}
		v->all = all == ~0u;
		v->none = !any;
		if (other)			/* else lists of items may stay as they are */
			v->gen = ++W.gen;
	}
}
static uint32_t mask_at(const vis_t *v, int x)		/* for 8 dots from x on, x may be -7..255 */
{
	uint32_t i = (uint32_t)(x + 8) >> 3, s = 4 * ((uint32_t)x & 7);

	return s ? v->w[i] >> s | v->w[i + 1] << (32 - s) : v->w[i];
}
static uint32_t turned(uint32_t w)			/* dot 0 <-> dot 7 */
{
	w = w >> 16 | w << 16;
	w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
	return (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
}

/* ---------------------------------------------------------------- backgrounds of tiles */

static const uint8_t depths[8][4] = {
	{ 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 }, { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 }
};

static const uint8_t layers[8] = { 15, 7, 3, 3, 3, 3, 1, 1 };		/* a bit for each */

/* where the palettes of a layer lie in set k; there are 32 bytes from one to the next, with direct colour 512 */
static const uint16_t *palettes(int layer, unsigned depth, int k)
{
	if (depth == 2)
		return W.set[k].two + (R[5] & 7 ? 0 : layer * 8 * 16);
	return depth == 8 && R[0x30] & 1 ? W.set[k].direct : W.set[k].pal;
}
/* the colours for that; uses: only these */
static void need_palettes(unsigned depth, int k, uint32_t uses)
{
	if (depth == 8 && R[0x30] & 1)
		need_direct(k);
	else
		need_colours(k, uses);
}
/* map: the map of layer n, with (x, y) in it */
static uint32_t map_entry(int n, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	uint32_t sc = R[7 + n], a = (sc & 0xfc) << 8;

	x /= w;
	y /= h;
	a += (y & 31) << 5 | (x & 31);
	if (sc & 1 && x & 32)
		a += 0x400;
	if (sc & 2 && y & 32)
		a += sc & 1 ? 0x800 : 0x400;
	W.uses.maps |= 1u << (a >> 10 & 31);
	W.uses.rows |= 1u << (a >> 5 & 31);
	return vword(a);
}
/* Tiles of 16 dots: two entries for each one of the map, from an even column on.  map: the row of the map, other: what is added
 * for its right half */
static __attribute__((noinline)) const uint16_t *halves(uint32_t map, uint32_t other, uint32_t col, uint32_t many, uint32_t lower)
{
	static uint16_t half[MOST + 2];

	for (uint32_t k = 0, c = col >> 1; k < many + 1; k += 2, c++) {
		uint32_t e = *(const uint16_t *)(const void *)vram(map + (c & 32 ? other : 0) + (c & 31) * 2);
		uint32_t t = e + ((lower ^ e >> 15) & 1) * 16, turn = e >> 14 & 1;

		half[k] = (uint16_t)((e & 0xfc00) | ((t + turn) & 1023));
		half[k + 1] = (uint16_t)((e & 0xfc00) | ((t + (turn ^ 1)) & 1023));
	}
	return half + (col & 1);
}
/* the items of the row of tiles that has line bgy of the layer, for the columns that li says */
static __attribute__((noinline)) void bg_items(rowlist_t *li, int layer, unsigned depth, uint32_t bgy)
{
	uint32_t sc = R[7 + layer], big = R[5] >> (4 + layer) & 1, row = bgy >> (3 + big), other = sc & 1 ? 0x800 : 0;
	uint32_t map = ((sc & 0xfc) << 9) + (row & 31) * 64 + (sc & 2 && row & 32 ? other + 0x800 : 0);
	uint32_t half = depth >> 2, last = (4096u >> half) - 1, size = depth == 8 ? 6 : 5;	/* half: 0, 1, 2 for 4, 16, 256 colours */
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (512u >> half);
	const int8_t *state = depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8;
	uint32_t tiles = depth == 2 ? adr(W.t2) : depth == 4 ? adr(W.t4) : adr(W.t8);
	/* the colours are at pal + (bits 10-12 of the entry of the map) >> shift, and for solid tiles at pal1; so, too, uses */
	uint32_t pal = adr(palettes(layer, depth, (int)li->k)), shift = 5, pal1 = pal, shift1 = shift, uses = 0, uses1 = 0;
	uint32_t col = li->col, end = li->many * 16, hidden = li->hidden, x = 0, holes = 0, empty = 0;
	uint32_t parts = 0, fine = 0, part = 7 - half;	/* a part of 2 KiB has 2^part tiles */
	item_t *i0 = li->it, *i1 = li->it + li->many;
	const uint16_t *at = big ? halves(map, other, col, li->many, bgy >> 3) : NULL;

	if (depth != 8) {			/* two dots at a time, from tables that lie 400h bytes apart */
		pal1 = adr(depth == 4 ? W.set[li->k].pair[0] : W.set[li->k].pair2[R[5] & 7 ? 0 : layer * 8]) | I_FULL;
		shift1 = 0;
	} else {
		shift = shift1 = R[0x30] & 1 ? 1 : 31;		/* there are 8 palettes only for direct colour */
		pal1 |= I_FULL;
	}
	while (x != end) {		/* columns that are side by side in the map, in one word of holes, and are all hidden or not */
		uint32_t c = x >> 4, stop = c < 32 ? 32 : end >> 4;

		if (c == 32) {
			li->holes[0] = holes | empty;
			li->empty[0] = empty;
			holes = empty = 0;
		}
		if (!big) {
			uint32_t n = col + c;

			at = (const uint16_t *)(const void *)vram(map + (n & 32 ? other : 0) + (n & 31) * 2);
			n = c + 32 - (n & 31);
			if (stop > n)
				stop = n;
		}
		if (hidden && c < 32) {		/* only the front of the map can be seen there */
			uint32_t h = hidden >> c;

			if (h & 1 && (li->out >> c & 1 || !(*at & 0x2000))) {
				at++;
				x += 16;
				empty |= 1u << c;
				continue;
			} else if (h & 1)
				stop = c + 1;
			else if (h && stop > c + (uint32_t)__builtin_ctz(h))
				stop = c + (uint32_t)__builtin_ctz(h);
		}
		if (stop > end >> 4)
			stop = end >> 4;
		stop *= 16;
		do {
			uint32_t e = *at++, t = (first + (e & 1023)) & last, flags = e >> 13 & (I_HFLIP | I_VFLIP), p;
			int s = state[t];
			item_t *i;

			parts |= 1u << (t >> part);
			fine |= 1u << (t >> (part - 2) & 31);
			if (__builtin_expect(s <= 0, 0) && (s || (s = unpack(t, depth)) < 0)) {
				empty |= 1u << (x >> 4 & 31);
				continue;
			}
			i = e & 0x2000 ? --i1 : i0++;
			i->dst = (int32_t)x;
			t = tiles + (t << size);
			if (__builtin_expect(flags & I_VFLIP, 0))
				t += 7u << (size - 3);
			i->src = t;
			i->mask = ~0u;
			p = e & 0x1c00;
			e = 1u << (p >> 10);
			if (s >= SOLID) {
				i->pal = pal1 + (p >> shift1) + flags + ((uint32_t)(s - SOLID) * I_ALIKE);
				uses1 |= e;
			} else {
				i->pal = pal + (p >> shift) + flags;
				uses |= e;
				holes |= 1u << (x >> 4 & 31);
			}
		} while ((x += 16) != stop);
	}
	li->holes[1] = li->empty[1] = 0;
	li->holes[end > 512] = holes | empty;
	li->empty[end > 512] = empty;
	li->all[0] = (int)(i0 - li->it);
	li->all[1] = (int)(li->it + li->many - i1);
	if (depth == 4)
		uses |= uses1 << 24;
	else if (depth == 2) {
		uses |= uses1;
		uses = ((uses & 15 ? 1 : 0) | (uses & 0xf0 ? 2 : 0)) << (16 + (R[5] & 7 ? 0 : 2 * layer));
	} else
		uses = 0xffff;
	li->uses = uses;
	li->tiles = parts;
	li->fine = fine;
	li->maps = 1u << (map >> 11 & 31) | 1u << ((map + other) >> 11 & 31);
	li->rows = 1u << (map >> 6 & 31);
	li->edge[0] = li->edge[1] = NULL;
}
/* only the dots of m of an item are drawn, counted from its left side on the screen */
static void cut_item(rowlist_t *li, item_t *i, uint32_t m)
{
	if (i->pal & I_FULL && li->uses >> 16) {	/* it needs its single colours */
		const set_t *s = &W.set[li->k];
		uint32_t four = li->uses >> 24, p = (i->pal - (four ? adr(s->pair) : adr(s->pair2))) >> 10;

		i->pal = (adr(four ? s->pal : s->two) + p * 32) | (i->pal & (I_HFLIP | I_VFLIP));
		if (four)
			li->uses |= 1u << p;
	}
	i->pal &= ~(uint32_t)I_FULL;
	i->mask = i->pal & I_HFLIP ? turned(m) : m;
}
/* The part of a list that is on the screen when the layer is scrolled to hofs.  A layer that moves sideways, line by line,
 * keeps its items; only the tiles at the edges change. */
static __attribute__((noinline)) void bg_edges(rowlist_t *li, uint32_t hofs, const vis_t *v)
{
	uint32_t fine = hofs & 7, away = (hofs >> 3) - li->col;
	int32_t from = (int32_t)(away & 127) * 16;

	li->hofs = hofs;
	for (int e = 0; e < 2; e++)
		if (li->edge[e])
			li->edge[e]->mask = ~0u;
	li->edge[0] = li->edge[1] = NULL;
	for (int p = 0; p < 2; p++) {
		item_t *a = p ? li->it + li->many - 1 : li->it, *b;	/* from left to right: upwards, or downwards for priority 1 */
		int d = p ? -1 : 1, n = li->all[p];

		if (!v->all) {				/* there is a window; what is hidden by it is left out */
			item_t *to = a;

			for (item_t *i = a; n > 0; n--, i += d) {
				uint32_t m = mask_at(v, i->dst / 2 - (int)fine);

				if (!m)
					continue;
				*to = *i;
				if (~m)
					cut_item(li, to, m);
				to += d;
			}
			n = (int)(to - a) * d;
		} else {
			for (; n && a->dst < from; a += d)
				n--;
			for (b = a + (n - 1) * d; n && b->dst >= from + 512 + (fine ? 16 : 0); b -= d)
				n--;
			if (n && fine && a->dst == from)
				cut_item(li, li->edge[0] = a, ~0u << 4 * fine);
			if (n && fine && b->dst == from + 512)
				cut_item(li, li->edge[1] = b, ~(~0u << 4 * fine));
		}
		li->n[p] = n;
		li->first[p] = p ? a - n + 1 : a;
	}
}

/* A row of tiles that lies in two blocks keeps its list for the second one, beside that of the next row.  One that is drawn as a
 * whole always gets the same: so that stays in the cache. */
static rowlist_t *list_of(const strip_t *p, int sub)
{
	if (p->rows < 8 && p->row & 1)
		return sub ? W.odd_lists2 : W.odd_lists;
	return sub ? W.lists2 : W.lists;
}
/* the items of a strip; many: how many columns are worth having, from col on */
static __attribute__((noinline)) rowlist_t *items_of(const strip_t *p, int sub, int layer, unsigned depth, uint32_t col,
						     uint32_t many)
{
	rowlist_t *li = list_of(p, sub) + layer;
	const vis_t *v = &W.vis[sub][layer];

	if (li->row != p->row || li->gen != W.layer_gen || li->vis_gen != v->gen ||
	    ((((uint32_t)p->hofs >> 3) - li->col) & 127) + 32 + (p->hofs & 7 ? 1u : 0) > li->many ||
	    ((!v->all || li->hidden) && li->hofs != p->hofs) || li->hidden & ~p->hidden || li->out & ~p->out) {
		li->hidden = p->hidden;
		li->out = p->out;
		li->row = p->row;
		li->gen = W.layer_gen;
		li->vis_gen = v->gen;
		li->col = col;
		li->many = many;
		li->k = W.last_set[sub][layer];
		bg_items(li, layer, depth, (uint32_t)p->row << 3);
		bg_edges(li, p->hofs, v);
	} else if (li->hofs != p->hofs)
		bg_edges(li, p->hofs, v);
	return li;
}
/* the columns of a strip in which nothing of priority 0 is seen, because a layer in front has only solid tiles there */
static uint32_t hidden_by(const screen_t *s, int layer, const strip_t *p)
{
	uint32_t all = ~s->seen;

	for (int l = 0; l < layer; l++) {
		uint32_t holes = s->strips[l] ? 0 : ~0u;

		for (const strip_t *q = s->strip + s->first[l], *end = q + s->strips[l]; q < end; q++)
			if (q->at < p->at + p->rows && q->at + q->rows > p->at)
				holes |= q->holes;
		all |= ~holes;
	}
	return p->hofs & 7 ? all & (all << 1 | 1) : all;	/* a tile that lies in two columns */
}
/* which tiles a layer shows in the lines of a block */
static void look(int sub, int layer, unsigned depth, int line, int rows)
{
	screen_t *s = &W.screens[sub];
	strip_t *first = s->strip + s->used, *p = first, *end;
	const vis_t *v = &W.vis[sub][layer];
	uint32_t has = 0, holes = 0, some = 0, bits;

	for (int r = 0, n; r < rows; r += n, p++) {	/* one or two rows of tiles, or more if the layer moves between the lines */
		const uint16_t *at = W.own[W.own_of[r]].scroll + 2 * layer;
		uint32_t bgy = (at[1] + (uint32_t)(line + r)) & 1023;

		n = 8 - (int)(bgy & 7);
		if (n > rows - r)
			n = rows - r;
		for (int i = 1; W.owns > 1 && i < n; i++) {
			const uint16_t *next = W.own[W.own_of[r + i]].scroll + 2 * layer;

			if (next[0] != at[0] || next[1] != at[1])
				n = i;
		}
		p->row = (uint16_t)(bgy >> 3);
		p->hofs = at[0] & 1023;
		p->at = (uint8_t)r;
		p->rows = (uint8_t)n;
		p->from = bgy & 7;
	}
	s->first[layer] = (uint8_t)s->used;
	s->strips[layer] = (uint8_t)(p - first);
	s->used += (uint32_t)(p - first);
	for (end = p, p = first; p < end; p++) {
		uint32_t col = p->hofs >> 3, fine = p->hofs & 7, away, h, e;
		int less = 0, more = 0;
		rowlist_t *li;

		if (v->all && W.owns > 1)
			for (const strip_t *q = p + 1; q < end; q++) {	/* others can use the same list, if it is wide enough */
				int d = (int)(((q->hofs >> 3) - col + 64) & 127) - 64, l = d < less ? d : less, m = d > more ? d : more;

				if (q->row == p->row && m - l <= MOST - 33) {
					less = l;
					more = m;
				}
			}
		p->hidden = p->out = 0;
		if (W.owns == 1) {			/* else the strips share a list, and each has other columns */
			p->out = fine ? ~s->seen & (~s->seen << 1 | 1) : ~s->seen;
			p->hidden = layer ? hidden_by(s, layer, p) : p->out;
		}
		p->li = li = items_of(p, sub, layer, depth, (col + (uint32_t)less) & 127,
				      (uint32_t)(32 + (fine | (uint32_t)more | (uint32_t)less ? 1 : 0) + more - less));
		W.uses.tiles |= li->tiles;
		W.uses.fine |= li->fine;
		W.uses.maps |= li->maps;
		W.uses.rows |= li->rows;
		away = (col - li->col) & 127;
		h = li->holes[0];
		e = li->empty[0];
		if (away) {
			h = h >> away | li->holes[1] << (32 - away);
			e = e >> away | li->empty[1] << (32 - away);
		}
		if (fine) {				/* each tile lies in two columns of the screen */
			h |= h >> 1 | (li->holes[1] >> away & 1) << 31;
			e &= e >> 1 | (li->empty[1] >> away & 1) << 31;
		}
		p->holes = v->all ? h : ~0u;
		has |= ~e;
		holes |= p->holes;
		some |= (uint32_t)(li->n[0] != 0) | (uint32_t)(li->n[1] != 0) << 1;
	}
	bits = some << 4 * layer;
	s->some |= bits;
	s->has[layer] = has;
	s->open &= holes;
	if (!(holes & s->seen))
		s->covers |= bits & -bits;
	s->stay[layer] = 1;
	for (p = first; p < end; p++)
		if (p->li->row != p->row || p->li->hofs != p->hofs)
			s->stay[layer] = 0;
}
/* the rows from at on, of a block */
static void draw_bg(uint16_t *dst, int at, int rows, int layer, unsigned depth, int pri, int sub, int k)
{
	const screen_t *s = &W.screens[sub];

	for (const strip_t *p = s->strip + s->first[layer], *end = p + s->strips[layer]; p < end; p++) {
		int from = p->at < at ? at : p->at, n = (p->at + p->rows > at + rows ? at + rows : p->at + p->rows) - from;
		rowlist_t *li = p->li;

		if (n <= 0)
			continue;
		if (!s->stay[layer])
			li = items_of(p, sub, layer, depth, p->hofs >> 3, p->hofs & 7 ? 33 : 32);
		if (!li->n[pri])
			continue;
		if ((int)li->k != k) {
			uint32_t d = ((uint32_t)k - li->k) * (uint32_t)sizeof(set_t);

			for (int i = 0; i < li->all[0]; i++)
				li->it[i].pal += d;
			for (int i = (int)li->many - li->all[1]; i < (int)li->many; i++)
				li->it[i].pal += d;
			li->k = W.last_set[sub][layer] = (uint8_t)k;
		}
		need_palettes(depth, k, li->uses);
		(depth == 8 ? draw_items8 : draw_items)(li->first[pri], li->n[pri], n,
			dst + (from - at) * PITCH - (p->hofs & 7) - (int)(((p->hofs >> 3) - li->col) & 127) * 8, p->from + from - p->at);
	}
}

/* Modes 2 and 4: BG3 holds other scroll values for each column of 8 dots but the first.  Lines with the same scroll
 * registers have the same columns, so these are drawn as items, too: columns side by side that have the same line of the
 * layer in one go, 8 lines at most. */
typedef struct { uint32_t bg3x, bg3y, gen, maps, rows; uint16_t x[33], y[33]; } columns_t;	/* the first column has 0 */
static void columns_now(columns_t *w, const uint16_t *scroll)
{
	uint32_t small = R[5] & 0x40 ? 16 : 8, one = (R[5] & 7) == 4, by = scroll[5];

	if (w->gen == W.layer_gen && w->bg3x == scroll[4] && w->bg3y == by) {
		W.uses.maps |= w->maps;
		W.uses.rows |= w->rows;
		return;
	}
	w->gen = W.layer_gen;
	w->bg3x = scroll[4];
	w->bg3y = by;
	for (uint32_t c = 1; c <= 32; c++) {
		uint32_t bx = (c - 1) * 8 + (scroll[4] & ~7u), ex = map_entry(2, bx, by, small, small), ey;

		if (!one)
			ey = map_entry(2, bx, by + 8, small, small);
		else {				/* one value; its highest bit says for which direction */
			ey = ex & 0x8000 ? ex : 0;
			ex = ex & 0x8000 ? 0 : ex;
		}
		w->x[c] = (uint16_t)ex;
		w->y[c] = (uint16_t)ey;
	}
	w->maps = W.uses.maps;			/* what the layers before needed is in it, too, and does no harm */
	w->rows = W.uses.rows;
}
static void bent_items(bent_t *li, int layer, unsigned depth, uint32_t line, uint32_t rows, const uint16_t *scroll, int k, const uint16_t *pal,
		       const vis_t *v)
{
	static columns_t columns;
	uint32_t big = R[5] >> (4 + layer) & 1, size = 8u << big, hofs = scroll[2 * layer], valid = 0x2000u << layer;
	const uint32_t *tiles = depth == 2 ? W.t2 : depth == 4 ? W.t4 : W.t8;
	const int8_t *state = depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8;
	uint32_t first = (R[0x0b] >> layer * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t palstep = depth != 8 ? 32 : R[0x30] & 1 ? 512 : 0, words = depth == 8 ? 2 : 1;
	item_t *i[2] = { li->it[0], li->it[1] };
	part_t *p = li->part;

	columns_now(&columns, scroll);
	for (uint32_t c = 0, end; c <= 32; c = end) {
		uint32_t bgy = columns.y[c] & valid ? columns.y[c] : scroll[2 * layer + 1];

		bgy = (bgy + line) & 1023;
		for (end = c + 1; end <= 32; end++)
			if (((columns.y[end] & valid ? columns.y[end] : scroll[2 * layer + 1]) + line - bgy) & 1023)
				break;
		for (uint32_t at = 0, n; at < rows; at += n, bgy = (bgy + n) & 1023, p++) {
			item_t *was[2] = { i[0], i[1] };

			n = 8 - (bgy & 7);
			n = n > rows - at ? rows - at : n;
			for (uint32_t x = c; x < end; x++) {
				uint32_t bgx = x * 8 + (columns.x[x] & valid ? columns.x[x] : hofs & ~7u);
				uint32_t e = map_entry(layer, bgx, bgy, size, size), t = e & 1023, m;
				int s;
				item_t *o;

				if (big)
					t = (t + ((bgx >> 3 ^ e >> 14) & 1) + (((bgy >> 3 ^ e >> 15) & 1) << 4)) & 1023;
				t = (first + t) & many;
				W.uses.tiles |= 1u << (t * depth >> 8);
				W.uses.fine |= 1u << (t * depth >> 6 & 31);
				s = state[t];
				if (!s)
					s = unpack(t, depth);
				if (s == EMPTY)
					continue;
				o = i[e >> 13 & 1]++;
				o->mask = ~0u;
				if ((!v->all || !(x & 31)) && ~(m = mask_at(v, (int)(x * 8) - (int)(hofs & 7)))) {
					s = HOLES;
					o->mask = e & 0x4000 ? turned(m) : m;
				}
				o->src = adr(tiles + t * 8 * words + (e & 0x8000 ? 7 * words : 0));
				o->dst = (int32_t)(x * 16);
				if (s >= SOLID && depth != 8)
					o->pal = pairs(depth, k, e >> 10 & 7) | (e >> 13 & 6) | (uint32_t)(s - SOLID) * I_ALIKE;
				else
					o->pal = (adr(pal) + (e >> 10 & 7) * palstep) | (depth == 8 && s == SOLID) | (e >> 13 & 6);
			}
			*p = (part_t){ (uint8_t)(bgy & 7), (uint8_t)n, (uint8_t)at, { (uint8_t)(i[0] - was[0]), (uint8_t)(i[1] - was[1]) } };
		}
	}
	li->parts = (int)(p - li->part);
}
/* Mode 5: each column has 16 dots of half the width, and the main screen shows every second one of them, the other
 * screen those between.  Here the 8 dots of a column that a screen shows are put side by side, so they are like a tile. */
static uint32_t every_second(uint32_t a, uint32_t b, uint32_t odd)
{
	a = a >> odd & 0x0f0f0f0f;
	b = b >> odd & 0x0f0f0f0f;
	a = (a | a >> 4) & 0x00ff00ff;
	b = (b | b >> 4) & 0x00ff00ff;
	return ((a | a >> 8) & 0xffff) | (b | b >> 8) << 16;
}
static void half_items(bent_t *li, int layer, unsigned depth, uint32_t line, uint32_t rows, const uint16_t *scroll, int sub, int k,
		       const uint16_t *pal, const vis_t *v)
{
	uint32_t h = R[5] >> (4 + layer) & 1 ? 16 : 8, laced = R[0x33] & 1, hofs = scroll[2 * layer], vofs = scroll[2 * layer + 1];
	const uint32_t *tiles = depth == 2 ? W.t2 : W.t4;
	const int8_t *state = depth == 2 ? W.s2 : W.s4;
	uint32_t first = (R[0x0b] >> layer * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	item_t *i[2] = { li->it[0], li->it[1] };
	part_t *p = li->part;

	for (uint32_t at = 0, n; at < rows; at += n, p++) {
		uint32_t y = line + (at << laced) + vofs;	/* with interlace line counts the rows of both pictures */
		item_t *was[2] = { i[0], i[1] };

		for (n = 1; at + n < rows && (y + (n << laced)) >> 3 == y >> 3; )
			n++;
		for (uint32_t c = 0; c <= 32; c++) {
			uint32_t e = map_entry(layer, (c * 8 + (hofs & ~7u)) * 2, y, 16, h), row = y & (h - 1), t, t1, m, odd, step = 1;
			int s, s1;
			item_t *o;

			if (e & 0x8000) {
				row ^= h - 1;
				step = ~0u;
			}
			t = e + (row >> 3) * 16;
			t1 = (first + ((t + 1) & 1023)) & many;
			t = (first + (t & 1023)) & many;
			s = state[t] ? state[t] : unpack(t, depth);
			s1 = state[t1] ? state[t1] : unpack(t1, depth);
			if (s == EMPTY && s1 == EMPTY)
				continue;
			odd = (e >> 14 & 1) ^ !sub ? 4 : 0;
			for (uint32_t q = 0, z = row & 7; q < n; q++, z += step << laced)
				li->half[c][at + q] = every_second(tiles[t * 8 + z], tiles[t1 * 8 + z], odd);
			o = i[e >> 13 & 1]++;
			o->mask = ~0u;
			s = s >= SOLID && s1 >= SOLID;
			if ((!v->all || !(c & 31)) && ~(m = mask_at(v, (int)(c * 8) - (int)(hofs & 7)))) {
				s = 0;
				o->mask = e & 0x4000 ? turned(m) : m;
			}
			o->src = adr(&li->half[c][at]);
			o->dst = (int32_t)(c * 16);
			if (s)
				o->pal = pairs(depth, k, e >> 10 & 7) | (e >> 13 & 2);
			else
				o->pal = (adr(pal) + (e >> 10 & 7) * 32) | (e >> 13 & 2);
		}
		*p = (part_t){ 0, (uint8_t)n, (uint8_t)at, { (uint8_t)(i[0] - was[0]), (uint8_t)(i[1] - was[1]) } };
	}
	li->parts = (int)(p - li->part);
}
static __attribute__((noinline)) void draw_bent(uint16_t *dst, int line, int rows, int layer, unsigned depth, int pri, int sub, int k)
{
	const uint16_t *pal = palettes(layer, depth, k), *scroll = W.own[W.own_of[0]].scroll;
	bent_t *li = &W.bent[sub][layer];
	const item_t *it;

	if ((R[5] & 7) == 5 && R[0x33] & 1)
		line = line * 2 + field;
	if (li->block != W.blocks) {			/* else it was for the other priority */
		li->block = W.blocks;
		need_palettes(depth, k, depth == 2 ? 3u << 16 : depth == 4 ? 0xff : 0xffff);
		if ((R[5] & 7) == 5)
			half_items(li, layer, depth, (uint32_t)line, (uint32_t)rows, scroll, sub, k, pal, &W.vis[sub][layer]);
		else
			bent_items(li, layer, depth, (uint32_t)line, (uint32_t)rows, scroll, k, pal, &W.vis[sub][layer]);
	}
	it = li->it[pri];
	for (int i = 0; i < li->parts; i++) {
		const part_t *p = &li->part[i];

		if (p->n[pri])
			(depth == 8 ? draw_items8 : draw_items)(it, p->n[pri], p->rows, dst + p->at * PITCH - (scroll[2 * layer] & 7), p->from);
		it += p->n[pri];
	}
}

/* ---------------------------------------------------------------- sprites */

static int tiles_of(int x, int w)	/* those that count; at -256 all of them do, though none is seen */
{
	return x == -256 ? w >> 3 : x < 0 ? (w + x + 7) >> 3 : x + w > 256 ? (256 - x + 7) >> 3 : w >> 3;
}
/* A sprite is new or gone where it was.  a: its first four bytes, hi: the ninth bit of x, the size; end: so many lines are of
 * interest */
static void sprite_new(uint32_t a, uint32_t hi, const uint8_t *wide, const uint8_t *high, int small, int end)
{
	int x = (int)(a & 255) - (hi & 1 ? 256 : 0), h = high[hi >> 1 & 1] >> small, w = wide[hi >> 1 & 1];
	uint32_t columns = 1;			/* at -256 it is not seen, but counts */

	if (x > -w)
		columns = ~0u << (x < 0 ? 0 : x >> 3) & ~0u >> (x + w > 256 ? 0 : 31 - ((x + w - 1) >> 3));
	else if (x != -256)
		return;
	for (int y = (int)(a >> 8 & 255); y > -h; y -= 256)
		for (int l = y < 0 ? 0 : y >> 3; l * 8 < y + h && l * 8 < end; l++) {
			W.cols_new[l] |= columns;
			if (W.passed | blind)
				W.cols_next[l] |= columns;
		}
}
static __attribute__((noinline)) void find_sprites(int end)
{
	static const uint8_t wide[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
	static const uint8_t high[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 32, 64 }, { 32, 32 } };
	static uint32_t changes[241];		/* how many more sprites a line has, and tiles * 65536.  0 between two calls */
	const uint8_t *wd = wide[R[1] >> 5], *hg = high[R[1] >> 5], *oam = sn.oam;
	uint32_t sum = 0, names = (R[1] & 7) << 9, more = ((R[1] >> 3 & 3) + 1) << 8;	/* where the tiles of the sprites are */
	int least = 4, small = R[0x33] >> 1 & 1;
	uint32_t is_for = R[1] | (uint32_t)small << 8 | R[FIRST] << 9 | (uint32_t)end << 16;

	if (is_for != W.sprites_for) {
		W.sprites_for = is_for;
		memset(W.cols_new, 255, sizeof(W.cols_new));
		if (W.passed | blind)
			memset(W.cols_next, 255, sizeof(W.cols_next));
	}
	for (uint32_t i = 0; i < 512; i += 4) {		/* where are those that changed? */
		uint32_t a, b, hi = oam[512 + (i >> 4)] >> (i >> 1 & 6), old = W.oam[512 + (i >> 4)] >> (i >> 1 & 6);

		memcpy(&a, __builtin_assume_aligned(oam + i, 4), 4);
		memcpy(&b, __builtin_assume_aligned(W.oam + i, 4), 4);
		if (a == b && !((hi ^ old) & 3))
			continue;
		memcpy(__builtin_assume_aligned(W.oam + i, 4), &a, 4);
		sprite_new(a, hi, wd, hg, small, end);
		sprite_new(b, old, wd, hg, small, end);
	}
	memcpy(W.oam + 512, __builtin_assume_aligned(oam + 512, 4), 32);
	W.sprites_to = end;
	W.phase = (int)(R[SCROLL + 1] + 1) & 7;
	W.nspr = 0;
	W.sorted_zone = -1;
	memset(W.nzone, 0, sizeof(W.nzone));
	if (W.any_oddly | small)
		memset(W.oddly, small, sizeof(W.oddly));
	if (W.any_over)
		memset(W.over, 0, sizeof(W.over));
	W.any_oddly = small;
	W.any_over = 0;
	for (uint32_t j = 0; j < 128; j++) {
		uint32_t i = (R[FIRST] + j) & 127, hi = oam[512 + (i >> 2)] >> 2 * (i & 3);
		const uint8_t *o = oam + 4 * i;
		int y = o[1], h = hg[hi >> 1 & 1] >> small, x, w, n;

		if (y >= end) {				/* most of those that are not used wait below the picture */
			y -= 256;
			if (y <= -h)
				continue;
		}
		x = o[0] - (hi & 1 ? 256 : 0);
		w = wd[hi >> 1 & 1];
		if (x != -256 && x <= -w)
			continue;
		n = tiles_of(x, w);
		for (; y > -h; y -= 256) {
			sprite_t *s = &W.spr[W.nspr];
			int from = y < 0 ? 0 : y, to = y + h > end ? end : y + h;

			changes[from] += (uint32_t)n << 16 | 1;
			changes[to] -= (uint32_t)n << 16 | 1;
			s->x = (int16_t)x;
			s->y = (int16_t)y;
			s->w = (uint8_t)w;
			s->h = (uint8_t)h;
			s->tile = (uint16_t)(((names + (o[3] & 1 ? more : 0)) & 0x7ff) | o[2]);
			s->pal = o[3] >> 1 & 7;
			s->pri = o[3] >> 4 & 3;
			s->flip = o[3] >> 6;
			for (int z = (from + W.phase) >> 3; z <= (to - 1 + W.phase) >> 3; z++)
				W.zone[z][W.nzone[z]++] = (uint8_t)W.nspr;
			/* A sprite hides those behind it even where a layer then hides itself.  Seldom two of different priority
			 * lie over each other that way */
			if (s->pri > least)
				for (const sprite_t *f = W.spr; f < s; f++)
					if (f->pri < s->pri && f->x < x + w && x < f->x + f->w)
						for (int l = f->y > from ? f->y : from; l < to && l < f->y + f->h; l++)
							W.any_oddly = W.oddly[l] = 1;
			if (s->pri < least)
				least = s->pri;
			W.nspr++;
		}
	}
	changes[end] = 0;
	for (int l = 0; l < end; l++) {
		sum += changes[l];
		changes[l] = 0;
		W.crowd[l] = (uint8_t)sum;
		if (!((sum + ((0x7fffu - 34) << 16 | (0x7fff - 32))) & 0x80008000u))
			continue;			/* 32 sprites and 34 tiles at most */
		W.any_oddly = W.oddly[l] = 1;
		W.any_over = 1;
		W.over[l] = 0x80;
		if ((sum & 255) > 32) {
			int n = 0;

			W.over[l] = 0x40;
			for (int j = 0, t = 0; n < 32; j++) {	/* only the tiles of the first 32 count */
				const sprite_t *s = &W.spr[W.zone[(l + W.phase) >> 3][j]];

				if (l < s->y || l >= s->y + s->h)
					continue;
				n++;
				t += tiles_of(s->x, s->w);
				if (t > 34)
					W.over[l] = 0xc0;
			}
		}
	}
	painter_sprites = 0;
}
/* the tile in this row of dots and column of tiles: both parts of the number go round for themselves */
static uint32_t sprite_tile(uint32_t tile, uint32_t row, uint32_t col)
{
	return (tile & 0x700) | ((tile + (row >> 3 << 4)) & 0xf0) | ((tile + col) & 15);
}
static void sort_zone(int z)
{
	const uint8_t *in = W.zone[z];
	uint32_t there = 0;
	int n = 0;

	if (W.sorted_zone == z)
		return;
	W.sorted_zone = z;
	W.zone_has[0] = W.zone_has[1] = 0;
	for (int j = 0; j < W.nzone[z]; j++) {
		const sprite_t *s = &W.spr[in[j]];
		int from = s->x < 0 ? 0 : s->x >> 3, to = s->x + s->w > 256 ? 31 : (s->x + s->w - 1) >> 3;

		there |= 1u << s->pri;
		if (to >= 0)
			W.zone_has[s->pal >> 2] |= ~0u << from & ~0u >> (31 - to);
	}
	for (int pri = 0; pri < 4; pri++) {
		W.sorted_from[pri] = (uint8_t)n;
		for (int j = there >> pri & 1 ? W.nzone[z] : 0; --j >= 0; )
			if (W.spr[in[j]].pri == pri)
				W.sorted[n++] = in[j];
	}
	W.sorted_from[4] = (uint8_t)n;
}
static void draw_sprites(uint16_t *dst, int line, int rows, int pri, int plain, int math, const vis_t *v)
{
	int y0 = line - 1, left = W.from * 8 - 8, right = W.to * 8;	/* a block with sprites never crosses the border of a zone */

	for (int j = W.sorted_from[pri]; j < W.sorted_from[pri + 1]; j++) {
		const sprite_t *s = &W.spr[W.sorted[j]];
		int y, end, k;

		if (s->y >= y0 + rows || s->y + s->h <= y0 || s->x >= right || s->x + s->w <= left)
			continue;
		y = s->y > y0 ? s->y : y0;
		end = s->y + s->h < y0 + rows ? s->y + s->h : y0 + rows;
		k = s->pal >= 4 ? math : plain;
		need_colours(k, 0x100u << s->pal);
		while (y < end) {
			uint32_t in = (uint32_t)(y - s->y), n = 8 - (in & 7), flip = (uint32_t)s->flip << 1;
			uint32_t pal = adr(W.set[k].pal + 128 + s->pal * 16) | flip, row, first;
			static item_t it[8];		/* not on the stack: that is small */
			item_t *i = it;

			if (n > (uint32_t)(end - y))
				n = (uint32_t)(end - y);
			if (flip & I_VFLIP)		/* one that is higher than wide turns each half for itself */
				in ^= s->w - 1u;
			row = sprite_tile(s->tile, in, 0);
			W.uses.tiles_s |= 1u << (row >> 6);
			W.uses.fine_s |= 1u << (row >> 4 & 31);
			first = row & 15;
			row &= ~15u;
			for (int c = 0; c < s->w; c += 8) {
				int x = s->x + c, state;
				uint32_t q, m = ~0u;

				if (x <= left || x >= right)
					continue;
				q = row | ((first + ((uint32_t)(flip & I_HFLIP ? s->w - 8 - c : c) >> 3)) & 15);
				state = W.s4[q];
				if (!state)
					state = unpack(q, 4);
				if (state == EMPTY)
					continue;
				if (!v->all || (uint32_t)x > 248) {
					m = mask_at(v, x);
					if (!m)
						continue;
					if (flip & I_HFLIP)
						m = turned(m);
				}
				i->src = adr(W.t4 + q * 8 + (in & 7));
				i->dst = ((y - y0) * PITCH + x) * 2;
				i->pal = pal;
				i++->mask = m;
			}
			if (i != it)
				draw_items(it, (int)(i - it), (int)n, dst, 0);
			y += (int)n;
		}
	}
}

/* ---------------------------------------------------------------- line by line: numbers of colours
 * THERE | priority << 13 | number, or 0: nothing here */

static uint16_t number[5][2][256];
static const uint16_t *seen[5][2];	/* [layer][what the second screen sees, the main screen]: in number, or in room */
static uint16_t room[4][16 + 512 + 16];
static struct { uint32_t y, hofs, vofs, gen, bg3x, bg3y, mosaic, tiles, fine; } same[4];	/* what they were made from */

static __attribute__((noinline)) void number_sprites(int line)	/* as ppu.c does it */
{
	uint16_t *o = number[4][0];
	int l = line - 1, in = 0, tiles = 0;
	const sprite_t *list[32];
	const uint8_t *z = W.zone[(l + W.phase) >> 3];

	seen[4][0] = seen[4][1] = o;
	memset(o, 0, 512);
	for (int j = 0; j < W.nzone[(l + W.phase) >> 3] && in < 32; j++) {
		const sprite_t *s = &W.spr[z[j]];

		if (l >= s->y && l < s->y + s->h)
			list[in++] = s;
	}
	while (in--) {
		const sprite_t *s = list[in];
		uint32_t row = (uint32_t)(l - s->y);

		if (R[0x33] & 2)
			row = row * 2 + (uint32_t)field;
		if (s->flip & 2)
			row ^= s->w - 1u;
		for (int c = 0; c < s->w; c += 8) {
			int x = s->x + c;
			uint32_t q, w, k;

			if (s->x != -256 && (x <= -8 || x > 255))
				continue;
			if (tiles++ == 34)
				return;
			if (x <= -8)
				continue;
			q = sprite_tile(s->tile, row, (uint32_t)(s->flip & 1 ? s->w - 8 - c : c) >> 3);
			W.uses.tiles_s |= 1u << (q >> 6);
			W.uses.fine_s |= 1u << (q >> 4 & 31);
			if (!W.s4[q])
				unpack(q, 4);
			w = W.t4[q * 8 + (row & 7)];
			if (s->flip & 1)
				w = turned(w);
			k = THERE | (uint32_t)s->pri << 13 | (128u + s->pal * 16u);
			for (int p = x; w; w >>= 4, p++)
				if (w & 15 && p >= 0 && p < 256)
					o[p] = (uint16_t)(k | (w & 15));
		}
	}
}
static __attribute__((noinline)) void number_bg(int layer, unsigned depth, int line)
{
	uint32_t mode = R[5] & 7, hires = mode == 5 || mode == 6, mosaic = R[6] >> layer & 1, size = (R[6] >> 4) + 1;
	uint32_t w = hires || R[5] >> (4 + layer) & 1 ? 16 : 8, h = R[5] >> (4 + layer) & 1 ? 16 : 8;
	uint32_t y = mosaic ? from_line(line) : (uint32_t)line, hofs = R[SCROLL + 2 * layer], vofs = R[SCROLL + 1 + 2 * layer];
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t small = R[5] & 0x40 ? 16 : 8, is_direct = depth == 8 && R[0x30] & 1;
	uint32_t tiles = 0, fine = 0;
	uint16_t *o = room[layer] + 16 - (hofs & 7) * (1 + hires);

	if (hires && R[0x33] & 1)		/* the two pictures show every other line */
		y = y * 2 + (mosaic ? 0u : (uint32_t)field);
	if (same[layer].y == y && same[layer].hofs == hofs && same[layer].vofs == vofs && same[layer].gen == W.layer_gen &&
	    same[layer].bg3x == R[SCROLL + 4] && same[layer].bg3y == R[SCROLL + 5] && same[layer].mosaic == R[6]) {
		W.uses.tiles |= same[layer].tiles;
		W.uses.fine |= same[layer].fine;
		W.uses.maps = W.uses.rows = ~0u;
		return;				/* the same block of the mosaic */
	}
	same[layer].y = y;
	same[layer].hofs = hofs;
	same[layer].vofs = vofs;
	same[layer].gen = W.layer_gen;
	same[layer].bg3x = R[SCROLL + 4];
	same[layer].bg3y = R[SCROLL + 5];
	same[layer].mosaic = R[6];
	memset(room[layer], 0, sizeof(room[layer]));
	for (uint32_t c = 0; c <= 32; c++) {
		uint32_t x = c * 8 + (hofs & ~7u), ay = y + vofs, e, row, k;

		if (c && mode && !(mode & 1)) {	/* 2, 4 and 6: BG3 holds other scroll values for each column but the first */
			uint32_t bx = (c - 1) * 8 + (R[SCROLL + 4] & ~7u), by = R[SCROLL + 5], valid = 0x2000u << layer;
			uint32_t ex = map_entry(2, bx, by, small, small), ey = mode == 4 ? 0 : map_entry(2, bx, by + 8, small, small);

			if (mode == 4 && ex & 0x8000) {	/* one value; its highest bit says for which direction */
				ey = ex;
				ex = 0;
			}
			if (ex & valid)
				x = c * 8 + (ex & 0x3f8);
			if (ey & valid)
				ay = y + (ey & 0x3ff);
		}
		x <<= hires;
		e = map_entry(layer, x, ay, w, h);
		row = ay & (h - 1);
		if (e & 0x8000)
			row ^= h - 1;
		k = e >> 10 & 7;
		k = THERE | (e & 0x2000) | (is_direct ? k << 8 : depth == 8 ? 0 : depth == 4 ? k << 4 : k * 4 + (mode ? 0 : (uint32_t)layer * 32));
		for (uint32_t part = 0; part <= hires; part++, x += 8, o += 8) {
			uint32_t col = (x & (w - 1)) >> 3, t, a, b = 0;

			if (e & 0x4000)
				col ^= (w - 1) >> 3;
			t = (first + ((e + col + (row >> 3) * 16) & 0x3ff)) & many;
			tiles |= 1u << (t * depth >> 8);
			fine |= 1u << (t * depth >> 6 & 31);
			if (!(depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8)[t])
				unpack(t, depth);
			if (depth == 8) {
				a = W.t8[t * 16 + (row & 7) * 2];
				b = W.t8[t * 16 + (row & 7) * 2 + 1];
				for (int i = 0; i < 8; i++) {
					uint32_t p = (i < 4 ? a : b) >> 8 * (i & 3) & 255;

					if (p)
						o[e & 0x4000 ? 7 - i : i] = (uint16_t)(k | p);
				}
				continue;
			}
			a = (depth == 2 ? W.t2 : W.t4)[t * 8 + (row & 7)];
			if (e & 0x4000)
				a = turned(a);
			for (int i = 0; a; i++, a >>= 4)
				if (a & 15)
					o[i] = (uint16_t)(k | (a & 15));
		}
	}
	same[layer].tiles = tiles;
	same[layer].fine = fine;
	W.uses.tiles |= tiles;
	W.uses.fine |= fine;
	o = room[layer] + 16;
	seen[layer][0] = seen[layer][1] = o;
	if (mosaic) {
		uint16_t *to = number[layer][0];

		seen[layer][0] = seen[layer][1] = to;
		for (uint32_t i = 0; i < 256; ) {
			uint16_t v = o[i << hires];

			for (uint32_t end = i + size < 256 ? i + size : 256; i < end; )
				to[i++] = v;
		}
	} else if (hires) {
		seen[layer][0] = number[layer][0];
		seen[layer][1] = number[layer][1];
		for (uint32_t i = 0; i < 256; i++) {
			number[layer][0][i] = o[i * 2];
			number[layer][1][i] = o[i * 2 + 1];
		}
	}
}

/* one line of numbers over what is there already */
static void put_numbers(uint16_t *to, const uint16_t *from, uint32_t pri, const vis_t *v, const uint16_t *plain, const uint16_t *math)
{
	for (int i = 1; i <= 32; i++, to += 8, from += 8) {
		uint32_t m = v->w[i];

		if (!m || !(from[0] | from[1] | from[2] | from[3] | from[4] | from[5] | from[6] | from[7]))
			continue;
		for (int x = 0; x < 8; x++, m >>= 4)
			if ((uint32_t)from[x] >> 13 == (4 | pri) && m & 1)
				to[x] = ((from[x] & 0xc0) == 0xc0 ? math : plain)[from[x] & 0x7ff];
	}
}

/* ---------------------------------------------------------------- mode 7 */

#ifdef GATE		/* see ppu.c */
#define no_fraction(v) (v)
#else
#define no_fraction(v) ((v) & ~63)
#endif
static int cut13(int v) { return v < 0 ? v | 0x1c00 : v & ~0x1c00; }

static void mode7_memory(void)
{
	for (uint32_t i = 0; i < 512; i++) {
		const uint8_t *v = sn.vram + i * 64;

		if (!m7old[i >> 5]) {
			i |= 31;
			continue;
		}
		if (!(m7old[i >> 5] >> (i & 31) & 1))
			continue;
		m7old[i >> 5] &= ~(1u << (i & 31));
		for (uint32_t j = i * 32; j < i * 32 + 32; j += 4, v += 8) {	/* a store of a byte costs as much as one of a word */
			uint32_t a, b, map, pix;

			memcpy(&a, __builtin_assume_aligned(v, 4), 4);
			memcpy(&b, __builtin_assume_aligned(v + 4, 4), 4);
			map = (a & 0xff) | (a >> 8 & 0xff00) | (b & 0xff) << 16 | (b & 0xff0000) << 8;
			pix = (a >> 8 & 0xff) | (a >> 16 & 0xff00) | (b & 0xff00) << 8 | (b & 0xff000000);
			memcpy(__builtin_assume_aligned(W.m7map + j, 4), &map, 4);
			memcpy(__builtin_assume_aligned(W.m7pix + j, 4), &pix, 4);
		}
	}
}
typedef struct { int x, y, dx, dy; } turn_t;
static turn_t mode7_start(int y, const own_t *w)
{
	int a = (int16_t)w->m7[0], b = (int16_t)w->m7[1], c = (int16_t)w->m7[2], d = (int16_t)w->m7[3];
	int cx = (int16_t)w->m7[4], cy = (int16_t)w->m7[5];
	int ox = cut13((int16_t)w->scroll7[0] - cx), oy = cut13((int16_t)w->scroll7[1] - cy);
	turn_t t = { 0, 0, a, c };

	if (R[0x1a] & 2)
		y ^= 255;
	t.x = no_fraction(a * ox) + no_fraction(b * oy) + no_fraction(b * y) + cx * 256;
	t.y = no_fraction(c * ox) + no_fraction(d * oy) + no_fraction(d * y) + cy * 256;
	if (R[0x1a] & 1) {
		t.x += a * 255;
		t.y += c * 255;
		t.dx = -a;
		t.dy = -c;
	}
	return t;
}
/* does the line stay inside of the 1024 x 1024 dots?  If both ends do */
static int mode7_inside(turn_t t)
{
	return !((t.x | t.y | (t.x + 255 * t.dx) | (t.y + 255 * t.dy)) >> 8 & ~1023);
}
/* which of the dots from..to-1 lie in 0..1023 in one direction */
static void mode7_span(int at, int step, int *from, int *to)
{
	int first = 0, end;

	if (step < 0) {				/* seen from the other side */
		at = 0x3ffff - at;
		step = -step;
	}
	if (!step)
		end = at >= 0 && at < 0x40000 ? 256 : 0;
	else {
		end = at < 0x40000 ? (0x40000 - at + step - 1) / step : 0;
		if (at < 0)
			first = (step - 1 - at) / step;
	}
	if (first > *from)
		*from = first;
	if (end < *to)
		*to = end;
}
/* the dots from..to-1 one by one, without the map: tile 0, or nothing */
static void mode7_outside(uint16_t *o, turn_t t, const uint16_t *pal, int over, int from, int to)
{
	for (int i = from; i < to; i++) {
		uint32_t c = R[0x1a] & 0x40 ? W.m7pix[((t.y + i * t.dy) >> 8 & 7) * 8 + ((t.x + i * t.dx) >> 8 & 7)] : 0;

		if (c || !over)
			o[i] = pal[c];
	}
}
/* over: dots 0 leave what is there; else pal[0] is drawn for them */
static void mode7_draw(uint16_t *o, turn_t t, const uint16_t *pal, int over)
{
	uint32_t k[6] = { (uint32_t)t.dx << 14, (uint32_t)t.dy << 14, adr(W.m7map), adr(W.m7pix), adr(pal), 0 };
	int from = 0, to = 256;

	if (R[0x1a] & 0x80 && !mode7_inside(t)) {
		mode7_span(t.x, t.dx, &from, &to);
		mode7_span(t.y, t.dy, &from, &to);
		if (from >= to)
			from = to = 256;
		if (!over || R[0x1a] & 0x40) {
			mode7_outside(o, t, pal, over, 0, from);
			mode7_outside(o, t, pal, over, to, 256);
		}
	}
	for (; from < to && (to - from) & 3; from++) {	/* the loops do 4 at a time */
		uint32_t x = (uint32_t)(t.x + from * t.dx) >> 8, y = (uint32_t)(t.y + from * t.dy) >> 8;
		uint32_t c = W.m7pix[W.m7map[(y >> 3 & 127) * 128 + (x >> 3 & 127)] * 64 + (y & 7) * 8 + (x & 7)];

		if (c || !over)
			o[from] = pal[c];
	}
	if (from == to)
		return;
	k[5] = (uint32_t)(to - from);
	(t.dy ? over ? m7_over : m7_line : over ? m7_over_flat : m7_line_flat)
		(o + from, (uint32_t)(t.x + from * t.dx) << 14, (uint32_t)(t.y + from * t.dy) << 14, k);
}
/* layer 1 takes the highest bit of a dot as its priority */
static __attribute__((noinline)) void number_mode7(int layer, int line)
{
	uint32_t size = (R[6] >> 4) + 1;
	uint16_t *o = number[layer][1];
	turn_t t = mode7_start(R[6] & 1 ? (int)from_line(line) : line, W.own);

	same[layer].gen = 0;

	mode7_draw(o, t, W.numbers, 0);
	if (layer)
		for (int i = 0; i < 256; i++)
			o[i] = (uint16_t)(o[i] & 127 ? THERE | (o[i] & 128) << 6 | (o[i] & 127) : 0);
	if (R[6] >> layer & 1)
		for (uint32_t i = 0, left = 0, last = 0; i < 256; i++) {
			if (!left--) {
				last = o[i];
				left = size - 1;
			}
			o[i] = (uint16_t)last;
		}
	seen[layer][0] = seen[layer][1] = o;
}

/* ---------------------------------------------------------------- one block of one screen */

/* the order of what lies over each other: numbers as in screen_t */
static const uint8_t order_0[] = { 12, 8, 16, 13, 9, 17, 4, 0, 18, 5, 1, 19, END };
static const uint8_t order_1[] = { 8, 16, 9, 17, 4, 0, 18, 5, 1, 19, END };
static const uint8_t order_1h[] = { 8, 16, 17, 4, 0, 18, 5, 1, 19, 9, END };
static const uint8_t order_2[] = { 4, 16, 0, 17, 5, 18, 1, 19, END };

static void fill(uint16_t *to, int n, uint32_t c)	/* n: a multiple of 8 dots */
{
	uint32_t *d = (uint32_t *)(void *)to, *end = d + n / 2;

	c |= c << 16;
	if (n & 8) {
		d[0] = d[1] = d[2] = d[3] = c;
		d += 4;
	}
	for (; d != end; d += 8)
		d[0] = d[1] = d[2] = d[3] = d[4] = d[5] = d[6] = d[7] = c;
}
static void fill_behind(uint16_t *to, int at, int rows, const uint16_t *c)
{
	const uint8_t *o = W.own_of + at;

	for (int r = 0, n; r < rows; r += n) {
		for (n = W.owns > 1 ? 1 : rows; r + n < rows && c[o[r + n]] == c[o[r]]; )
			n++;
		if (W.to - W.from == 32)
			fill(to + r * PITCH, n * PITCH, c[o[r]]);
		else for (int i = r; i < r + n; i++)
			fill(to + i * PITCH + W.from * 8, (W.to - W.from) * 8, c[o[r]]);
	}
}
/* what the layers of a screen show in the lines of a block, before something is drawn; seen: only these columns count */
static void prepare(int sub, uint32_t on, uint32_t mode, int line, int rows, uint32_t seen)
{
	screen_t *s = &W.screens[sub];

	visible(sub);
	s->some = s->covers = s->used = 0;
	s->open = ~0u;
	s->seen = seen;
	for (int l = 0; l < 5; l++) {
		s->has[l] = 0;
		if (l < 4)
			s->strips[l] = 0;
		if (!(on >> l & 1) || W.vis[sub][l].none)
			continue;
		if (l == 4 && !(W.numbered & 16)) {
			for (int pri = 0; pri < 4; pri++)
				s->some |= (uint32_t)(W.sorted_from[pri] != W.sorted_from[pri + 1]) << (16 + pri);
			s->has[4] = W.zone_has[0] | W.zone_has[1];
		} else if (l == 4 || mode == 2 || mode > 3 || W.numbered >> l & 1) {
			s->some |= 15u << 4 * l;
			s->has[l] = ~0u;
		} else
			look(sub, l, depths[mode][l], line, rows);
	}
}
/* what has to be drawn of it, and in which order; need: only these columns are of interest */
static void in_order(screen_t *s, uint32_t mode, uint32_t need)
{
	const uint8_t *o = mode == 0 ? order_0 : mode == 1 ? R[5] & 8 ? order_1h : order_1 : order_2;
	uint8_t *to = s->todo;
	uint32_t some = s->some;

	s->fills = s->open & need && !(W.whole7 && some & 1);	/* mode 7 draws it with its own dots */
	for (int l = 0; l < 5; l++)
		if (!(s->has[l] & need))
			some &= ~(15u << 4 * l);
	for (; *o != END; o++) {
		if (s->covers >> *o & 1)	/* what is behind such a layer is not seen */
			to = s->todo;
		if (some >> *o & 1)
			*to++ = *o;
	}
	*to = END;
}
/* rows of a block, from its row at on; plain, math: the sets for layers without and with colour math */
static void paint(uint16_t *dst, int line, int at, int rows, int sub, int plain, int math, uint32_t with)
{
	const screen_t *s = &W.screens[sub];
	uint32_t mode = R[5] & 7;

	if (s->fills)
		fill_behind(dst, at, rows, W.behind[sub]);
	for (const uint8_t *o = s->todo; *o != END; o++) {
		int l = *o >> 2, pri = *o & 3, k = with >> l & 1 ? math : plain;

		if (l == 4) {
			if (W.numbered & 16) {
				need_colours(plain, 0xff00);
				need_colours(k, 0xff00);
				put_numbers(dst, seen[4][0], pri, &W.vis[sub][4], W.set[plain].pal, W.set[k].pal);
			} else
				draw_sprites(dst, line + at, rows, pri, plain, k, &W.vis[sub][4]);
		} else if (W.numbered >> l & 1) {
			unsigned depth = l ? 4 : depths[mode][0];

			need_palettes(depth, k, 0xffff);
			put_numbers(dst, seen[l][!sub], pri, &W.vis[sub][l], depth == 8 ? palettes(0, 8, k) : W.set[k].pal,
				depth == 8 ? palettes(0, 8, k) : W.set[k].pal);
		} else if (mode == 2 || mode == 4 || mode == 5)
			draw_bent(dst, line + at, rows, l, depths[mode][l], pri, sub, k);
		else if (mode != 7)
			draw_bg(dst, at, rows, l, depths[mode][l], pri, sub, k);
		else if (!pri) {
			uint16_t *pal = (uint16_t *)(uintptr_t)palettes(0, 8, k), was;

			need_palettes(8, k, 0xffff);
			was = pal[0];
			for (int r = 0; r < rows; r++) {
				uint16_t *d = dst + r * PITCH;

				pal[0] = W.behind[sub][W.own_of[at + r]];	/* no tile uses this one */
				mode7_draw(d, mode7_start(line + at + r, W.own + W.own_of[at + r]), pal, !W.whole7);
				for (int i = 1; !W.vis[sub][0].all && i <= 32; i++, d += 8)
					for (uint32_t x = 0, m = ~W.vis[sub][0].w[i]; m; x++, m >>= 4)
						if (m & 1)
							d[x] = pal[0];
			}
			pal[0] = was;
		}
	}
}

/* ---------------------------------------------------------------- math between two screens */

#define BOTH(c) ((c) | (c) << 16)
static uint32_t dim_for;
/* what the loops want to know: how many dots; 0 a + b, 1 half of it, 2 a - b, 3 half of it, 4 only a; dim, or 0 if the
 * brightness is full */
typedef struct { uint32_t n, op, dim; } mix_t;

#ifndef PAINTER_ASM
/* two dots at a time: a and b (or a - b), with 5 bits a colour; more than 31 is 31 */
static uint32_t sum(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)
{
	uint32_t x, m, top;

	a &= BOTH(0xffdfu);
	b &= BOTH(0xffdfu);
	if (minus)			/* 31 - (31 - a + b) */
		a ^= BOTH(0xffdfu);
	x = a ^ b;
	m = (a & b) + (x >> 1 & BOTH(0x7bcfu));		/* half of the sum */
	if (half && !minus)
		return m;
	top = m & BOTH(0x8410u);
	m = (m ^ top) << 1 | (x & BOTH(0x0841u)) | top | (top - (top >> 4));
	if (!minus)
		return m;
	m ^= BOTH(0xffdfu);
	return half ? m >> 1 & BOTH(0x7bcfu) : m;
}
static uint32_t with_brightness(uint32_t c, const uint16_t *d)	/* two dots; the marks are left out */
{
	if (!d)
		return (c & BOTH(0xffdfu)) | (c >> 5 & BOTH(0x20u));
	return d[c >> 6 & 1023] | d[1024 + (c & 31)] | (uint32_t)(d[c >> 22] | d[1024 + (c >> 16 & 31)]) << 16;
}
/* main and second screen -> the picture.  second has marks only if something is halved */
static void mix_dots(const uint16_t *main, const uint16_t *second, uint16_t *to, const mix_t *k)
{
	const uint32_t *x = (const uint32_t *)(const void *)main, *y = (const uint32_t *)(const void *)second;
	const uint16_t *d = k->dim ? at(uint16_t, k->dim) : NULL;
	uint32_t *t = (uint32_t *)(void *)to, minus = k->op >> 1, half = k->op & 1;

	for (uint32_t i = 0; i < k->n; i += 2, y++) {
		uint32_t p = *x++, f = k->op == 4 ? 0 : p >> 5 & BOTH(1u), q, h, r;

		if (f) {
			q = *y;
			h = half ? q >> 5 & BOTH(1u) : 0;
			h = (h << 16) - h;			/* FFFF where it is halved */
			f = (f << 16) - f;
			r = (sum(p, q, minus, 1) & h) | (sum(p, q, minus, 0) & ~h);
			p = (r & f) | (p & ~f);
		}
		*t++ = with_brightness(p, d);
	}
}
#else
extern void mix_dots(const uint16_t *main, const uint16_t *second, uint16_t *to, const mix_t *k);
#endif
#ifdef GATE
#define BRIGHTEST 0			/* there the full brightness is another one */
#else
#define BRIGHTEST ((R[0] & 15) == 15)
#endif
/* less than 3 columns of 8 dots without math are not worth a part of their own */
static uint32_t with_gaps(uint32_t need)
{
	uint32_t few = ~need;

	few &= few >> 1 & few >> 2;
	return ~(few | few << 1 | few << 2);
}
/* need: the columns in which something is mixed; the others only get their brightness */
static void mix_screens(const uint16_t *main, const uint16_t *second, uint16_t *to, int n, uint32_t op, uint32_t need)
{
	static mix_t k[16];			/* parts of a line */
	uint32_t dim = BRIGHTEST ? 0 : adr(W.dim), left = (uint32_t)W.from, right = (uint32_t)W.to;
	int parts = 0;

	if (dim && dim_for != (R[0] & 15) + 1) {
		dim_for = (R[0] & 15) + 1;
		need_set(PLAIN, 0, 0, 0);
		for (uint32_t i = 0; i < 1024; i++)
			W.dim[i] = W.steps[PLAIN][0][i >> 5] | W.steps[PLAIN][1][i & 31];
		memcpy(W.dim + 1024, W.steps[PLAIN][2], 64);
	}
	need = with_gaps(need);
	if ((!need || need == ~0u) && right - left == 32) {
		k[0] = (mix_t){ (uint32_t)n, need ? op : 4, dim };
		mix_dots(main, second, to, k);
		return;
	}
	for (uint32_t from = left, m = need, end; from < right; from = end, parts++) {
		m = need >> from & 1 ? ~need : need;	/* where the next part begins */
		m &= ~0u << from;
		end = m ? (uint32_t)__builtin_ctz(m) : 32;
		if (end > right)
			end = right;
		k[parts] = (mix_t){ (end - from) * 8, need >> from & 1 ? op : 4, dim };
	}
	left *= 8;
	right = PITCH - right * 8;
	for (; n > 0; n -= PITCH) {
		main += left;
		second += left;
		to += left;
		for (int i = 0; i < parts; i++) {
			mix_dots(main, second, to, &k[i]);
			main += k[i].n;
			second += k[i].n;
			to += k[i].n;
		}
		main += right;
		second += right;
		to += right;
	}
}

static uint32_t math16(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)	/* with colours as they are mixed */
{
	uint32_t r = math15((a & 31) | (a >> 1 & 0x7fe0), (b & 31) | (b >> 1 & 0x7fe0), minus, half);

	return (r & 31) | (r & 0x7fe0) << 1;
}
/* 512 dots: the second screen shows its dots left of those of the main screen, and is treated like the main dot before */
static void mix_wide(uint16_t *to, const uint16_t *main, const uint16_t *second, const uint32_t *win, uint32_t dark, uint32_t does, uint32_t fix)
{
	uint32_t op = R[0x31], minus = op >> 7 & 1, two = R[0x30] & 2;
	uint32_t did = 0, black = 0, halved = 0, fixed = 0, before = 0;

	for (int x = 0; x < 256; x++) {
		uint32_t in = win[x >> 3] >> 4 * (x & 7) & 1, c = black ? 0 : second[x] & 0xffdfu, front = second[x] & MARK;

		to[x * 2] = (uint16_t)(did ? math16(c, fixed ? fix : before, minus, halved) : c);
		before = main[x] & 0xffdfu;
		black = dark >> in & 1;
		did = main[x] >> 5 & does >> in & 1;
		fixed = !two || !front;
		halved = op & 0x40 && !black && !(two && !front);
		c = black ? 0 : before;
		to[x * 2 + 1] = (uint16_t)(did ? math16(c, fixed ? fix : second[x] & 0xffdfu, minus, halved) : c);
	}
}

static void side_by_side(uint32_t *to, const uint32_t *main, const uint32_t *second)	/* the same without math */
{
	for (int i = 0; i < 128; i++, to += 2) {
		uint32_t a = second[i] & BOTH(0xffdfu), b = main[i] & BOTH(0xffdfu);

		to[0] = (a & 0xffff) | b << 16;
		to[1] = a >> 16 | (b & 0xffff0000);
	}
}

/* ---------------------------------------------------------------- one block */

/* where the lines go.  With interlace each line has a row from this picture and one from the picture before */
static uint16_t *rows_of(int line, int rows, int is_wide)
{
	int laced = R[0x33] & 1, f = laced ? field : 0, size = is_wide ? 512 : 256;
	uint16_t *to = is_wide ? W.wide[f][line - 1] : W.picture[f][line - 1];

	if (W.usual && line <= 224) {
		if (laced || is_wide) {
			memset(W.kept, 0, sizeof(W.kept));	/* what follows is not where they were */
			W.usual = 0;
		} else if (line - 1 + rows <= 224)
			return to;
	}
	for (int r = 0; r < rows; r++) {
		int row = (line - 1 + r) * 2;
		uint16_t *t = to + r * size;
		const uint16_t *is = (const uint16_t *)((uintptr_t)t | (uintptr_t)is_wide);

		W.newest[line - 1 + r] = (uint16_t)(row + f);
		if (!laced || alone) {
			W.where[row] = W.where[row + 1] = is;
			continue;
		}
		if (W.where[row + !f] == is) {		/* the older half lies where the new one goes */
			uint16_t *o = is_wide ? W.wide[!f][line - 1 + r] : W.picture[!f][line - 1 + r];

			memcpy(o, t, (size_t)size * 2);
			W.where[row + !f] = (const uint16_t *)((uintptr_t)o | (uintptr_t)is_wide);
		}
		W.where[row + f] = is;
	}
	return to;
}
static void copy_dots(uint16_t *to, const uint16_t *from, int n)	/* a multiple of 8 */
{
	const uint32_t *f = (const uint32_t *)(const void *)from, *end = f + n / 2;
	uint32_t *t = (uint32_t *)(void *)to, a, b, c, d;

	if (n & 8) {
		a = f[0]; b = f[1]; c = f[2]; d = f[3];
		t[0] = a; t[1] = b; t[2] = c; t[3] = d;
		f += 4;
		t += 4;
	}
	for (; f != end; f += 8, t += 8) {
		a = f[0]; b = f[1]; c = f[2]; d = f[3];
		t[0] = a; t[1] = b; t[2] = c; t[3] = d;
		a = f[4]; b = f[5]; c = f[6]; d = f[7];
		t[4] = a; t[5] = b; t[6] = c; t[7] = d;
	}
}
/* Lines of a block for which the colours can be finished before they are drawn, from its row at on, rows of them or fewer.
 * Gives back how many. */
static int plain_lines(int line, int at, int rows)
{
	const uint8_t *o = W.own_of + at;
	uint32_t with = W.math.with & 31;
	uint16_t *dst;

	for (int r = 1; with && r < rows; r++)		/* they are made for one fixed colour */
		if (W.own[o[r]].fixed != W.own[o[0]].fixed)
			rows = r;
	dst = rows_of(line + at, rows, 0);
	if (W.math.dark) {
		for (int r = 0; r < rows; r++)
			fill(dst + r * PITCH + W.from * 8, (W.to - W.from) * 8, 0);
		return rows;
	}
	if (with)
		need_set(MATH, W.own[o[0]].fixed, W.math.minus, W.math.half);
	W.blocks++;
	paint(W.whole7 ? dst : W.lines, line, at, rows, 0, PLAIN, MATH, with);
	if (W.to - W.from == 32) {
		if (!W.whole7)
			copy_dots(dst, W.lines, rows * PITCH);
	} else for (int r = 0; r < rows; r++)
		copy_dots(dst + r * PITCH + W.from * 8, W.lines + r * PITCH + W.from * 8, (W.to - W.from) * 8);
	return rows;
}
/* Lines where dots are mixed, or where a window decides.  There are 4 at most: so both screens fit into the cache. */
static void mixed_lines(int line, int at, int rows)
{
	uint32_t need = W.math.need, dark = W.math.dark, does = W.math.does;
	uint16_t *dst, *mainb = W.lines, *subb = W.lines + MIXED * PITCH;
	int half = W.math.hires || W.math.op & 0x40 ? WITH : WITHOUT;

	W.blocks++;
	paint(mainb, line, at, rows, 0, WITHOUT, WITH, W.math.with);
	if (W.math.two)
		paint(subb, line, at, rows, 1, half, half, 0);
	else if (need)
		fill_behind(subb, at, rows, W.behind[1]);
	if (W.math.hires) {
		dst = rows_of(line, rows, 1);
		for (int r = 0; r < rows; r++) {
			static uint32_t room[256];
			uint16_t *mix = (uint16_t *)(void *)room, *m = mainb + r * 256, *s = subb + r * 256;

			if (W.math.with | dark)
				mix_wide(mix, m, s, W.math.win, dark, does, to_mix(W.own[0].fixed));
			else
				side_by_side(room, (const uint32_t *)(const void *)m, (const uint32_t *)(const void *)s);
			mix_screens(mix, mix, dst + r * 512, 512, 4, ~0u);
		}
		return;
	}
	if (does != 3 || dark)
		for (int i = 0; i < 32; i++) {		/* 8 dots at a time */
			uint32_t in = W.math.win[i], black = (dark & 1 ? ~in : 0) | (dark & 2 ? in : 0);
			uint32_t none = (does & 1 ? 0 : ~in) | (does & 2 ? 0 : in);
			uint32_t *m = (uint32_t *)(void *)mainb + i * 4, *s = (uint32_t *)(void *)subb + i * 4;

			if (!(black | none))
				continue;
			if (none == ~0u)
				need &= ~(1u << i);
			for (int k = 0; k < 4; k++, m++, s++, black >>= 8, none >>= 8) {
				uint32_t b = (black & 1) * 0xffdf | (black >> 4 & 1) * 0xffdf0000;
				uint32_t f = (none & 1) << 5 | (none >> 4 & 1) << 21, h = (black & 1) << 5 | (black >> 4 & 1) << 21;

				for (int r = 0; r < rows; r++) {
					m[r * 128] &= ~(b | f);
					s[r * 128] &= ~h;	/* black is not halved */
				}
			}
		}
	mix_screens(mainb, subb, rows_of(line + at, rows, 0), rows * PITCH, W.math.op >> 6 & 3, need);
}
/* the colours behind all for both screens, and the sets that every block needs */
static void backs(int mixed)
{
	uint32_t with = W.math.with & 32;

	need_set(PLAIN, 0, 0, 0);
	for (int i = 0; i < W.owns; i++) {
		uint32_t back = W.own[i].back, fixed = W.own[i].fixed;

		if (!mixed)
			W.behind[0][i] = finish(with ? math15(back, fixed, W.math.minus, W.math.half) : back);
		else {
			W.behind[0][i] = (uint16_t)(to_mix(back) | (with ? MARK : 0));
			W.behind[1][i] = W.math.hires ? to_mix(back) : (uint16_t)(to_mix(fixed) | (W.math.cgw & 2 || !(W.math.op & 0x40) ? 0 : MARK));
		}
	}
}
static __attribute__((noinline)) int block(int line, int most)	/* gives back how many lines are done */
{
	uint32_t mode = R[5] & 7, here = layers[mode] | 16 | (mode == 7 && R[0x33] & 0x40 ? 2 : 0);
	uint32_t on = R[0x2c] & here, on2 = R[0x2d] & here, cgw = R[0x30], op = R[0x31], any = 0, in = 0, out = 0;
	uint32_t hires = mode == 5 || mode == 6 || R[0x33] & 8, does = 3, dark = 0, with, two, fixed = 0, half, need = 0, columns;
	int mixed, uniform = 1, n = most, y = line - 1, z = (y + W.phase) >> 3, whole = 8 - ((y + W.phase) & 7);

	W.numbered = 0;
	if (hires && n > MIXED)
		n = MIXED;
	if ((on | on2) & 16) {
		any = W.nzone[z];
		if (n > whole && (any || W.nzone[z < ZONES - 1 ? z + 1 : z]))
			n = whole;
		for (int i = 0; W.any_oddly && i < n; i++) {
			if (W.oddly[y + i] && W.crowd[y + i]) {
				if (i)
					n = i;
				else {
					n = 1;
					W.numbered |= 16;
				}
				break;
			}
		}
		if (any)
			sort_zone(z);
		else {
			on &= ~16u;
			on2 &= ~16u;
		}
	}
	/* without sprites in the way: cut where the rows of tiles of the first layer do */
	if (!((on | on2) & 16) && n > 8 - (int)((W.own[0].scroll[1] + (uint32_t)line) & 7))
		n = 8 - (int)((W.own[0].scroll[1] + (uint32_t)line) & 7);
	/* what has to be drawn line by line? */
	if (mode >= 6)
		W.numbered |= here & (mode == 7 ? 2 : 15);
	if (R[6] & 15 && !(R[6] < 16 && from_line(line) == (uint32_t)line && mode != 5))	/* 1 dot is 2 of mode 5 */
		W.numbered |= R[6] & 15;
	W.numbered &= on | on2;
	if (hires || mode == 2 || mode == 4) {	/* see draw_bent() and mix_wide() */
		int same = 1;

		while (same < n && same < 8 && W.own_of[same] == W.own_of[0])
			same++;
		n = same;
	}
	W.whole7 = 0;
	W.uses = (kept_t){ mode == 7 ? 0xffff : 0, mode == 7 ? ~0u : 0, 0, 0, 0, 0, 0 };
	if (W.numbered || hires || mode == 2 || mode == 4 || mode == 7) {	/* these always draw whole lines */
		W.from = 0;
		W.to = 32;
	}
	columns = ~0u << W.from & ~0u >> (32 - W.to);
	if (mode == 7) {
		mode7_memory();
		if ((on | on2) & 1 && !(W.numbered & 1)) {
			visible(0);
			visible(1);
			W.whole7 = !((on | on2) & 2) && !(W.numbered & 16);
			for (int i = 0; W.whole7 && any && i < W.nzone[z]; i++)
				W.whole7 = W.spr[W.zone[z][i]].pri != 0;
			/* a window cuts only what lies over one colour */
			if (!W.whole7 && !((W.vis[0][0].all || !(on & 1)) && (W.vis[1][0].all || !(on2 & 1))))
				W.numbered |= 1;
		}
	}
	if (W.numbered) {
		n = 1;
		for (int l = 0; l < 4; l++)
			if (W.numbered >> l & 1) {
				if (mode == 7)
					number_mode7(l, line);
				else
					number_bg(l, depths[mode][l], line);
			}
		if (W.numbered & 16)
			number_sprites(line);
	}

	for (int i = 0; i < W.owns; i++)
		fixed |= W.own[i].fixed;
	half = op >> 6 & 1 & ~(cgw >> 1);	/* the fixed colour in place of a missing dot is not halved */
	with = op & 63 & (on | 32);
	two = cgw & 2 && on2;
	if (!two && !fixed && !half)
		with = 0;			/* adding nothing */
	switch (cgw >> 4 & 3) {
	case 1: does = 2; break;
	case 2: does = 1; break;
	case 3: with = 0; break;
	}
	switch (cgw >> 6) {
	case 1: dark = 1; break;
	case 2: dark = 2; break;
	case 3: dark = 3; break;
	}
	memset(W.math.win, 0, sizeof(W.math.win));
	if (((with && does != 3) || (dark && dark != 3)) && window(W.math.win, R[0x25] >> 4, R[0x2b] >> 2 & 3)) {
		for (int i = 0; i < 32; i++) {
			in |= W.math.win[i];
			out |= ~W.math.win[i];
		}
		if (in && out)
			uniform = (!with || does == 3) && (dark == 0 || dark == 3);
		else if (in) {
			does = does >> 1 ? 3 : 0;
			dark = dark >> 1 ? 3 : 0;
		}
	}
	if (uniform && !in) {
		does = does & 1 ? 3 : 0;
		dark = dark & 1 ? 3 : 0;
	}
	if (!does)
		with = 0;
	prepare(0, on, mode, line, n, columns);

	/* Where does the math change something?  Often there is nothing that takes part in it, or nothing on the second screen */
	if (with & 32)
		need = W.screens[0].open;
	for (int l = 0; l < 4; l++)
		if (with >> l & 1)
			need |= W.screens[0].has[l];
	if (with & 16)
		need |= W.numbered & 16 ? W.screens[0].has[4] : W.zone_has[1] & W.screens[0].has[4];
	need &= columns;
	if (!need)
		with = 0;
	if (hires || (two && with)) {
		const uint32_t *has = W.screens[1].has;

		prepare(1, on2, mode, line, n, hires ? ~0u : need);
		if (!hires) {
			uint32_t there = need & (has[0] | has[1] | has[2] | has[3] | has[4]);

			two = there != 0;
			if (!fixed)
				need = there;
			if (!need)
				with = 0;
		}
	}
	mixed = hires || !(uniform || (!with && (dark == 0 || dark == 3))) || (with && (two || dark));
	need = with ? with_gaps(need) : 0;
	two = hires || (two && need);
	W.math.hires = hires;
	W.math.with = with;
	W.math.two = two;
	W.math.need = need;
	W.math.minus = op >> 7;
	W.math.half = half;
	W.math.op = op;
	W.math.cgw = cgw;
	W.math.does = does;
	W.math.dark = dark;
	backs(mixed);
	in_order(&W.screens[0], mode, columns);
	if (!mixed)
		for (int at = 0; at < n; )
			at += plain_lines(line, at, n - at);
	else {
		if (two)
			in_order(&W.screens[1], mode, hires ? ~0u : need);
		for (int at = 0; at < n; at += MIXED)
			mixed_lines(line, at, n - at < MIXED ? n - at : MIXED);
	}
	return n;
}

/* with a mosaic on all layers and without sprites the lines of a block of the mosaic are the same */
static int same_lines(int line, int most)
{
	uint32_t on = (R[0x2c] | R[0x2d]) & layers[R[5] & 7];
	int n = 1, sprites = (R[0x2c] | R[0x2d]) & 16;

	if (R[6] < 16 || !on || on & ~R[6] || (R[5] & 7) == 7 || (sprites && W.crowd[line - 1]))
		return 1;
	while (n < most && !(sprites && W.crowd[line - 1 + n]) && W.own_of[n] == W.own_of[0] && from_line(line + n) == from_line(line))
		n++;
	return n;
}

/* ---------------------------------------------------------------- what changes */

static uint32_t value(unsigned i)	/* what counts of a register now */
{
	/* where it lies behind sn.reg; 255: nothing that is seen */
#define PLACE(m) (uint8_t)(offsetof(snes_t, m) - offsetof(snes_t, reg))
	static const uint8_t place[VALUES] = {
		0x00, 0x01, 255, 255, 255, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, PLACE(scroll[0]), PLACE(scroll[1]), PLACE(scroll[2]),
		PLACE(scroll[3]), PLACE(scroll[4]), PLACE(scroll[5]), PLACE(scroll[6]), PLACE(scroll[7]), 255, 255, 255, 255, 255, 0x1a,
		PLACE(m7[0]), PLACE(m7[1]), PLACE(m7[2]), PLACE(m7[3]), PLACE(m7[4]), PLACE(m7[5]), 255, 255, 0x23, 0x24, 0x25, 0x26, 0x27,
		0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, PLACE(fixed), 0x33, PLACE(m7[6]), PLACE(m7[7]), 255
	};
#undef PLACE
	uint32_t at = place[i];

	if (at < 64)
		return sn.reg[at];
	if (at != 255)
		return *(const uint16_t *)(const void *)(sn.reg + at);
	return i == FIRST && sn.reg[0x03] & 0x80 ? sn.oam_addr >> 2 & 127u : 0;
}
static void change(unsigned i, uint32_t v)
{
	uint32_t old;

	if (i >= COLOUR) {
		new_colour(i - COLOUR, v);
		return;
	}
	W.own_old = 1;
	old = R[i];
	R[i] = v;
	differs(i, v != W.was->regs[i]);
	if (i == 0x05 || (i >= 0x2c && i <= 0x31))
		W.matters_old = 1;
	if (i == 0x01 || i == FIRST || (i == 0x33 && (old ^ v) & 2))
		painter_sprites = 1;
	if (i == 0x05 || (i >= 0x07 && i <= 0x0c) || (i == 0x30 && (old ^ v) & 1))
		W.layer_gen = ++W.gen;
	if ((i >= 0x23 && i <= 0x2b) || i == 0x2e || i == 0x2f)
		W.win_gen = ++W.gen;
}
/* these may change between the lines of a block */
static int is_own(uint32_t i)
{
	return (i >= SCROLL && i < SCROLL + 8) || (i >= MATRIX && i < MATRIX + 6) || (i >= FIXED && i <= SCROLL7 + 1 && i != 0x33) || i == COLOUR;
}
static void change_own(own_t *w, uint32_t i, uint32_t v)
{
	if (i < SCROLL + 8)
		w->scroll[i - SCROLL] = (uint16_t)v;
	else if (i < MATRIX + 6)
		w->m7[i - MATRIX] = (uint16_t)v;
	else if (i == FIXED)
		w->fixed = (uint16_t)v;
	else if (i < COLOUR)
		w->scroll7[i - SCROLL7] = (uint16_t)v;
	else
		w->back = (uint16_t)v;
}
static __attribute__((noinline)) void note(unsigned i, uint32_t v)
{
	story_t *s = W.is;

	while (marked < last_line)
		s->mark[++marked] = (uint16_t)logged;
	s->log[logged++] = (uint32_t)i << 16 | v;
	if (logged == LOG)
		ppu_finish();
}
void painter_colour(unsigned i, uint16_t c)	/* one that changes */
{
	if (painter_waits)
		note(COLOUR + i, c);
	else
		colours_new = 1;
}
void painter_new(void)			/* everything may be new */
{
	painter_waits = 0;
	memset(painter_dirty, 255, sizeof(painter_dirty));
	colours_new = painter_sprites = 1;
	logged = done;				/* the values in sn count, not what was noted */
	forget = 1;
}

/* A value is not what it was, and no line waits.  Within a picture it goes on the list like all others, so that the next picture
 * can be compared with this one. */
static void change_now(int within, unsigned i, uint32_t v)
{
	if (within)
		W.is->log[logged++] = (uint32_t)i << 16 | v;
	else
		change(i, v);
}
/* A new picture begins, and R and W.cg are right for its first line: notes them, and what was not so in the last one */
static void compare(void)
{
	story_t *is = W.is, *was = W.was;

	W.other[0] = W.other[1] = W.other_colours = 0;
	memset(W.others, 0, sizeof(W.others));
	for (uint32_t i = 0; i < VALUES; i++) {
		is->regs[i] = R[i];
		if (R[i] != was->regs[i])
			differs(i, 1);
	}
	memcpy(is->cg, W.cg, sizeof(is->cg));
	differs(VALUES, W.cg[0] != was->cg[0]);
	for (uint32_t i = 1; i < 256; i++)
		if (W.cg[i] != was->cg[i])
			colours_differ(i, 1);
}
static void begin(unsigned v)		/* line v is the first that waits */
{
	uint32_t parts = 0;
	int within = v != 1, again;

	if (forget || (within && logged > LOG - 512)) {	/* what follows would not fit on the list */
		forget = 0;
		nowhere = 1;
		memset(W.kept, 0, sizeof(W.kept));
		logged = done = 0;
	}
	if (!within) {
		if (!nowhere) {			/* what was this picture is the last one now */
			story_t *s = W.is;

			W.is = W.was;
			W.was = s;
			if (W.upto <= 224)
				memset(W.kept, 0, sizeof(W.kept));
		}
		nowhere = blind;
		logged = done = compared = 0;
		W.upto = 1;
		W.passed = 0;
		if (!blind) {
			W.parts_new = W.parts_next;
			memcpy(W.rows_new, W.rows_next, sizeof(W.rows_new));
			memset(W.rows_next, 0, sizeof(W.rows_next));
			W.parts_next = 0;
			memcpy(W.cols_new, W.cols_next, sizeof(W.cols_new));
			memset(W.cols_next, 0, sizeof(W.cols_next));
		}
	}
	again = W.passed | blind;		/* some blocks of this picture were drawn before this: that counts for the next picture */
	for (uint32_t i = 0; i < 32; i++) {
		uint32_t d = painter_dirty[i];

		if (!d)
			continue;
		parts |= 1u << i;
		W.rows_new[i] |= d;
		if (again)
			W.rows_next[i] |= d;
		painter_dirty[i] = 0;
		if (i < 16)
			m7old[i] |= d;
		for (uint32_t c = i * 32; d; c++, d >>= 1)
			if (d & 1) {
				memset(W.s2 + c * 4, 0, 4);
				W.s4[c * 2] = W.s4[c * 2 + 1] = 0;
				W.s8[c] = 0;
			}
	}
	W.parts_new |= parts;
	if (again)
		W.parts_next |= parts;
	if (parts)
		W.layer_gen = ++W.gen;
	if (colours_new) {
		colours_new = 0;
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = (sn.cgram[i * 2] | (uint32_t)sn.cgram[i * 2 + 1] << 8) & 0x7fff;

			if (c != W.cg[i])
				change_now(within, COLOUR + i, c);
		}
	}
	for (unsigned i = 0; i < VALUES; i++) {
		uint32_t w = value(i);

		W.now[i] = w;
		if (w != R[i])
			change_now(within, i, w);
	}
	if (!within && !blind)
		compare();
	field = sn.field;
	alone = snes_alone;
	painter_touched[0] = painter_touched[1] = 0;
	painter_waits = 1;
}
/* the values of their own of n lines from line l on */
static void find_own(int l, int n, uint32_t done)
{
	own_t *w = W.own;
	const uint16_t *mark = W.is->mark;
	const uint32_t *log = W.is->log;

	if (!W.own_old && done == mark[l + n - 1]) {	/* mostly */
		if (W.owns > 1) {
			W.owns = 1;
			memset(W.own_of, 0, sizeof(W.own_of));
		}
		return;
	}
	W.own_old = 0;
	memset(W.own_of, 0, sizeof(W.own_of));
	for (int i = 0; i < 8; i++)
		w->scroll[i] = (uint16_t)R[SCROLL + i];
	if ((R[5] & 7) == 7) {
		for (int i = 0; i < 6; i++)
			w->m7[i] = (uint16_t)R[MATRIX + i];
		w->scroll7[0] = (uint16_t)R[SCROLL7];
		w->scroll7[1] = (uint16_t)R[SCROLL7 + 1];
	}
	w->back = W.cg[0];
	w->fixed = (uint16_t)R[FIXED];
	for (int r = 1; r < n; r++) {
		if (done != mark[l + r]) {
			w[1] = w[0];
			w++;
			for (; done < mark[l + r]; done++)
				change_own(w, log[done] >> 16, log[done] & 0xffff);
		}
		W.own_of[r] = (uint8_t)(w - W.own);
	}
	W.owns = (int)(w - W.own) + 1;
}
/* which registers count for a picture with these layers, windows and this math */
static __attribute__((noinline)) void find_matters(void)
{
#define BIT(i) (1u << ((i) & 31))
	uint32_t mode = R[5] & 7, on = (R[0x2c] | R[0x2d]) & layers[mode] & 15, lo = BIT(0x00) | BIT(0x05) | BIT(0x06);
	uint32_t hi = BIT(0x2c) | BIT(0x2d) | BIT(0x2e) | BIT(0x2f) | BIT(0x30) | BIT(0x31) | BIT(0x33) | BIT(VALUES);

	W.matters_old = 0;
	if (mode == 7) {
		lo |= BIT(0x1a) | 31u * BIT(MATRIX);
		hi |= BIT(MATRIX + 5) | 3u * BIT(SCROLL7);
	} else {
		if (mode && !(mode & 1))	/* the third holds the scroll values of the others */
			on |= 4;
		for (unsigned l = 0; l < 4; l++)
			if (on >> l & 1)
				lo |= BIT(0x07 + l) | BIT(0x0b + (l >> 1)) | 3u * BIT(SCROLL + 2 * l);
	}
	if ((R[0x2e] | R[0x2f]) & 31 || R[0x30] & 0xf0)
		hi |= 0x1ffu * BIT(0x23);
	if (R[0x31] & 63 && (R[0x30] & 0x30) != 0x30)
		hi |= BIT(FIXED);
	W.matters[0] = lo;
	W.matters[1] = hi;
#undef BIT
}
static uint32_t is_new(uint32_t tiles, uint32_t fine)	/* something in these parts of the picture memory, see kept_t */
{
	for (uint32_t m = tiles & W.parts_new; m; m &= m - 1) {
		uint32_t i = (uint32_t)__builtin_ctz(m), f = fine >> (i & 7) * 4;

		f = (f & 1) * 0xff | (f & 2) * 0x7f80 | (f & 4) * 0x3fc000 | (f & 8) * 0x1fe00000;	/* 8 bits for each */
		if (W.rows_new[i] & f)
			return 1;
	}
	return 0;
}
/* Is the block that began with this line in the last picture still what is wanted?  Often nothing moves in a part of the
 * picture.  All that a block depends on is asked: the picture memory where it was read, the registers and colours at its first
 * line and what happens to them until its last one, the sprites.  Gives back how many lines it has, or 0.  If only sprites are
 * not the same, W.from and W.to say which columns have to be drawn; else there is nothing between them. */
static int as_before(int line, int most)
{
	story_t *is = W.is, *was = W.was;
	const kept_t *k = &W.kept_of[line];
	uint32_t from = is->mark[line], from0 = was->mark[line];
	int n = W.kept[line], y = line - 1;
	uint32_t columns = 0;

	if (!n || n > most || is_new(k->tiles, k->fine))
		return 0;
	for (uint32_t m = k->maps & W.parts_new; m; m &= m - 1)
		if (W.rows_new[__builtin_ctz(m)] & k->rows)
			return 0;
	for (; compared < from0; compared++) {
		uint32_t i = was->log[compared] >> 16, v = was->log[compared] & 0xffff;

		if (i > COLOUR) {
			i -= COLOUR;
			colours_differ(i, (W.cg[i] != v) - (W.cg[i] != was->cg[i]));
			was->cg[i] = (uint16_t)v;
		} else if (i == COLOUR) {
			was->cg[0] = (uint16_t)v;
			differs(VALUES, W.cg[0] != v);
		} else {
			was->regs[i] = v;
			differs(i, R[i] != v);
		}
	}
	if (W.matters_old)
		find_matters();
	if ((W.other[0] & W.matters[0]) | (W.other[1] & W.matters[1]) | (W.other_colours & k->colours))
		return 0;
	if (is->mark[line + n - 1] - from != was->mark[line + n - 1] - from0)
		return 0;
	for (int r = 1; is->mark[line + n - 1] != from && r < n; r++)
		if (is->mark[line + r] - from != was->mark[line + r] - from0)
			return 0;
	for (uint32_t i = is->mark[line + n - 1] - from; i-- > 0; )
		if (is->log[from + i] != was->log[from0 + i])
			return 0;
	if ((R[0x2c] | R[0x2d]) & 16) {
		columns = W.cols_new[y >> 3] | W.cols_new[(y + n - 1) >> 3];
		if (is_new(k->tiles_s, k->fine_s))
			for (int z = (y + W.phase) >> 3; z <= (y + n - 1 + W.phase) >> 3; z++) {
				sort_zone(z);
				columns |= W.zone_has[0] | W.zone_has[1];
			}
	}
	W.from = W.to = 0;
	if (columns) {
		/* A small one would stay small.  And a line with too many sprites is a block for itself: there one can come or go
		 * because of another one in other columns.  Modes 2 and 4 to 7 draw whole lines */
		if (n < MIXED || R[5] & 4 || (R[5] & 3) == 2)
			return 0;
		W.from = __builtin_ctz(columns);
		W.to = 32 - __builtin_clz(columns);
	}
	return n;
}
/* the lines of a block are drawn: may it stay in the next picture? */
static void keep(int line, int n)
{
	uint32_t c = W.uses.colours;
	kept_t was = W.kept_of[line];

	memset(W.kept + line, 0, (size_t)n);
	if (!W.usual || mosaics || R[0x33] & 3 || line - 1 + n > 224)
		return;
	W.kept[line] = (uint8_t)n;
	W.uses.colours = (c & 0xffff) | (c >> 16 & 255) | c >> 24;
	W.kept_of[line] = W.uses;
	if (W.to - W.from == 32)
		return;
	W.kept_of[line].tiles |= was.tiles;	/* the other columns are as they were */
	W.kept_of[line].fine |= was.fine;
	W.kept_of[line].maps |= was.maps;
	W.kept_of[line].rows |= was.rows;
	W.kept_of[line].colours |= was.colours;
	W.kept_of[line].tiles_s |= was.tiles_s;
	W.kept_of[line].fine_s |= was.fine_s;
}
void ppu_finish(void)			/* draws the lines that wait */
{
	uint32_t seen = done;
	const uint16_t *mark;
	const uint32_t *log;
	int whole;				/* all lines of the picture until now are drawn, or as they were */

	if (!painter_waits)
		return;
	painter_waits = 0;
	mark = W.is->mark;
	log = W.is->log;
	while (marked < last_line)
		W.is->mark[++marked] = (uint16_t)logged;
	whole = !nowhere && first_line == W.upto;
	if (whole && !blind)
		W.upto = last_line + 1;
	else if (!blind)
		memset(W.kept, 0, sizeof(W.kept));
	/* The program ran, and its data lie where W.lines was in the cache.  A store does not bring a line back, only a load does:
	 * without this the first layers of the first block go to the slow memory, and come back from there. */
	if (last_line - first_line > 8)
		for (const volatile uint16_t *p = W.lines; p < W.lines + 8 * 256; p += 32) {
			(void)p[0]; (void)p[8]; (void)p[16]; (void)p[24];
		}
	for (int l = first_line, to; l <= last_line; l = to + 1) {
		for (; done < mark[l]; done++)
			change(log[done] >> 16, log[done] & 0xffff);
		if (seen < done)
			seen = done;
		if (seen == mark[last_line])
			to = last_line;
		else for (to = l; to < last_line; to++) {	/* lines that differ in their own values only */
			while (seen < mark[to + 1] && is_own(log[seen] >> 16))
				seen++;
			if (seen < mark[to + 1])
				break;
		}
		if (R[0] & 0x80) {
			for (int i = l; !blind && i <= to; i++) {
				if (W.kept[i] == BLACK)
					continue;
				fill(rows_of(i, 1, 0), 256, 0);
				W.kept[i] = W.usual && i <= 224 ? BLACK : 0;
			}
			continue;
		}
		if (painter_sprites || to > W.sprites_to)
			find_sprites(to > 224 || R[0x33] & 4 ? 239 : 224);
		for (int i = l; W.any_over && i <= to; i++)
			sn.obj_over |= W.over[i - 1];
		for (int i = l; !blind && i <= to; ) {
			int n, most = to + 1 - i < 8 ? to + 1 - i : 8;

			for (; done < mark[i]; done++)
				change(log[done] >> 16, log[done] & 0xffff);
			W.passed = 1;
			n = whole && !mosaics ? as_before(i, most) : 0;
			if (!n) {
				W.from = 0;
				W.to = 32;
			} else if (W.from == W.to) {
				i += n;
				continue;
			} else
				most = n;
			find_own(i, most, done);
			n = block(i, most);
			if (whole)
				keep(i, n);
			if (n == 1 && (n = same_lines(i, most)) > 1) {
				const uint16_t *is = W.where[W.newest[i - 1]];
				int is_wide = (int)((uintptr_t)is & 1);

				memset(W.kept + i, 0, (size_t)n);
				is = (const uint16_t *)((uintptr_t)is & ~(uintptr_t)1);
				for (int r = 1; r < n; r++)
					memcpy(rows_of(i + r, 1, is_wide), is, is_wide ? 1024 : 512);
			}
			i += n;
		}
	}
	for (; done < logged; done++)		/* those behind the last line */
		change(log[done] >> 16, log[done] & 0xffff);
}
/* the first line of a picture, or something else that is new */
static void begin_at(unsigned v, int is_blind)
{
	ppu_finish();
	if (v == 1) {
		snes_wide = 0;
		sn.mosaic_size = 0;		/* a block begins */
		if (!W.usual) {
			int y = 0;

			while (y < 224 && W.newest[y] == y * 2 && W.where[y * 2] == W.picture[0][y] && W.where[y * 2 + 1] == W.picture[0][y])
				y++;
			W.usual = y == 224;
		}
	}
	blind = is_blind;
	begin(v);
	first_line = (int)v;
	last_line = marked = (int)v - 1;
	mosaics = 0;
}
/* registers were written since the line before */
static void look_at_ports(void)
{
	for (unsigned k = 0; k < 2; k++)
		for (uint32_t t; painter_waits && (t = painter_touched[k]) != 0; painter_touched[k] = t & (t - 1)) {
			unsigned r = k * 32 + (unsigned)__builtin_ctz(t);
			uint32_t w = value(r);

			if (w != W.now[r])
				note(r, W.now[r] = w);
			if (r > SCROLL + 1 || !painter_waits)
				continue;
			if (r >= SCROLL)		/* mode 7 has its own */
				r += SCROLL7 - SCROLL;
			else if (r == 0x04)
				r = FIRST;
			else
				continue;
			if ((w = value(r)) != W.now[r])
				note(r, W.now[r] = w);
		}
}
/* a line that is not like the one before; or there is a mosaic */
static __attribute__((noinline)) void line_is_new(unsigned v)
{
	int is_blind = snes_blind && !sn.frame_done;	/* see ppu.c */
	unsigned mode;

	look_at_ports();
	if (!painter_waits || (int)v != last_line + 1 || is_blind != blind)
		begin_at(v, is_blind);
	mode = sn.reg[0x05] & 7;
	if ((mode == 5 || mode == 6 || sn.reg[0x33] & 8) && !(sn.reg[0x00] & 0x80) && !is_blind)
		snes_wide = 1;
	last_line = (int)v;
	if (v - sn.mosaic_from >= sn.mosaic_size) {
		sn.mosaic_from = (uint16_t)v;
		sn.mosaic_size = (uint8_t)((sn.reg[0x06] >> 4) + 1);
	} else if (sn.mosaic_from != v) {
		if (!mosaics)
			for (int i = 0; i < 241; i++)
				W.mosaic_line[i] = (uint8_t)i;
		mosaics = 1;
		W.mosaic_line[v] = (uint8_t)sn.mosaic_from;
	}
}
void ppu_line(void)			/* small and without a stack frame, because it comes between two lines of the program */
{
	unsigned v = sn.v;

	if (painter_touched[0] | painter_touched[1] | (v - 1 - (unsigned)last_line) | (painter_waits ^ 1u) | snes_blind | (unsigned)blind |
	    (sn.mosaic_size ^ 1u) | sn.reg[0x06] >> 4) {
		line_is_new(v);
		return;
	}
	last_line = (int)v;
	sn.mosaic_from = (uint16_t)v;
}

/* the picture as the player wants it; room is as large as the largest one */
const uint16_t *painter_show(unsigned lines, unsigned laced, uint16_t *room)
{
	unsigned rows = laced ? lines * 2 : lines, y = 0;
	uint16_t *to = room;

	if (W.usual && rows <= 224 && !snes_wide)
		return W.picture[0][0];
	if (!laced) {			/* often it is there already */
		const uint16_t *is = snes_wide ? W.wide[0][0] : W.picture[0][0];

		while (y < rows && W.where[W.newest[y]] == (const uint16_t *)((uintptr_t)(is + y * (snes_wide ? 512 : 256)) | snes_wide))
			y++;
		if (y == rows)
			return is;
	}
	for (y = 0; y < rows; y++) {
		uintptr_t w = (uintptr_t)W.where[laced ? y : W.newest[y]];
		const uint16_t *from = (const uint16_t *)(w & ~(uintptr_t)1);

		for (unsigned x = 0; x < 256; x++) {
			unsigned a = w & 1 ? from[x * 2] : from[x], b = w & 1 ? from[x * 2 + 1] : a;

			if (snes_wide)
				*to++ = (uint16_t)a;
			*to++ = (uint16_t)b;
		}
	}
	return room;
}

/* room for all of it, at a round address: some loops put numbers into the low bits of an address */
int painter_place(void)
{
	enum { ROUND = 8192 };
	uint8_t *p;

	if (painter)
		return 1;
	if (!(p = calloc(1, sizeof(W) + ROUND)))
		return 0;
	painter = (struct painter *)(void *)(((uintptr_t)p + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	for (uint32_t i = 0; i < 256; i++)
		for (uint32_t b = 0; b < 8; b++)
			if (i & 0x80 >> b) {
				W.spread[i] |= 1u << 4 * b;
				if (b < 4)
					W.spread8l[i] |= 1u << 8 * b;
				else
					W.spread8h[i] |= 1u << 8 * (b - 4);
			}
	for (uint32_t i = 1; i < 256; i++)
		W.numbers[i] = (uint16_t)(THERE | i);
	for (int i = 0; i < SCREEN_ROWS; i++)
		W.where[i] = W.picture[0][i / 2];
	for (int i = 0; i < 2 * 5; i++)
		W.vis[i / 5][i % 5].w = W.shown[i / 5][i % 5];
	W.gen = W.layer_gen = W.win_gen = 1;
	W.is = &W.story[0];
	W.was = &W.story[1];
	W.matters_old = 1;
	return 1;
}
