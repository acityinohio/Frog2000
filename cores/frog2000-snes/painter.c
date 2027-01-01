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
 * - The picture is cut into blocks of up to 8 lines, as the rows of tiles lie.  In a block no register changes but those that a
 *   line may have for itself (own_t: scrolling, windows, some colours), and those that nobody asks for at the moment.
 * - A block that is what it was in the last picture is not drawn again, and of one where only sprites moved only the columns
 *   where they are: as_before().  Every block notes what it was made from.
 * - All else goes in two steps, so that the code of each comes into the cache once for a picture, and not once for a block:
 *   plan() finds out for one block after the other what there is to draw and writes it down as a list of pieces from back to
 *   front; draw() then draws them, block by block.
 * - A row of tiles of a layer becomes cells, a word for each tile: cells_of().  What is not to be seen is a matter of bits, one for
 *   each column of 8 dots: the tiles that are empty, those that lie behind full ones of another layer, those that a window
 *   hides.  Lines that are scrolled in another way or have another window share the cells and have other bits.  A piece is a row
 *   of cells and such a word of bits.  Where a window cuts a tile, that tile is a piece for itself.
 * - Tiles are kept unpacked: one word for the 8 dots of a row, 4 bits each.  "Empty" and "no hole in it" are known for
 *   each tile, so empty tiles cost nothing and full ones are drawn without a test.
 * - Colours in the palettes are finished: brightness, and colour math with the fixed colour.  Only math between two
 *   screens, or where a window decides about it, needs a pass over the dots: both screens are drawn into buffers that
 *   stay in the cache, and only the sum goes into the picture.  Columns in which nothing takes part in it are only copied.
 *   Where only the colour behind all takes part, the second screen lies behind the main one instead: plan_behind().
 * - What is seldom (the borders of mode 7, too many sprites, some mosaics) is worked out line by line: each layer into a line of numbers
 *   of colours, and those are drawn one over the other.  For a mosaic of 4 or 16 colours new tiles are made: make_blocks().
 * - What is needed for each block has places in memory where it does not push itself out of the cache: struct painter.
 */
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include "snes.h"

/* numbers of what can change between two lines: 00-33 like the register, but with the value it has in sn */
enum { SCROLL = 0x0d, MATRIX = 0x1b, WINDOW = 0x26, FIXED = 0x32, SCROLL7 = 0x34, FIRST = 0x36, VALUES = 0x37, COLOUR = 0x100 };
/* Colours that are mixed later lie as the console wants them, red 11-15, green 6-10, blue 0-4.  Bit 5 is free: */
#define MARK 0x20u			/* takes part in the math; of the second screen: may be halved */
#define THERE 0x8000u			/* of a number of a colour: there is a dot here */
#define LOG 8192
#define CROWDED (1u << 31)		/* in kept_t, beside the colours of the sprites */
enum { PARTS = 3, NONE = 31 };		/* of a picture with other sprites in each; and an unknown one */
#define MIXED 4				/* lines that are drawn at once when two screens are mixed, else 8 */
#define EDGE 8				/* so many dots more at each side of a line that is drawn: tiles go over the edges */
#define PITCH (256 + 2 * EDGE)

/* What the map says about a place.  The number of the tile is at bit 20, in steps of 32 bytes, the palette at bit 10.  Below that: */
enum { C_FULL = 1, C_HFLIP = 2, C_VFLIP = 4, C_ALIKE = 8, C_THERE = 16 };	/* no hole; all dots have one colour; not empty */
/* a tile: no dot at all, to be unpacked, some dots, all, all of one colour */
enum { EMPTY = -1, UNKNOWN, HOLES = C_THERE, SOLID = C_THERE | C_FULL, ALIKE = C_THERE | C_FULL | C_ALIKE };

/* The cells of a row of tiles of a layer.  They stay from picture to picture, while nothing changes that they were made from.  Only
 * those are made that somebody wants.  There is room for more columns than a line has: mostly a layer moves a little sideways from
 * picture to picture, and sometimes the lines of a block by different ways. */
#define MOST 64
typedef struct {
	uint32_t row, gen, col;			/* which one; layer_gen when it was right; the column of the first cell, 0-127 */
	uint32_t turn;				/* when it was used last: see W.turn */
	uint32_t made_for;			/* registers, see registers_of() */
	const uint16_t *map[2];			/* the two halves of its row of the map */
	uint32_t *cells;
	uint32_t have[2];			/* a bit for each cell: it was made; and of those: */
	uint32_t there[2], full[2], front[2];	/* it is not empty; it has no hole; it has priority 1 */
	uint32_t low[2];			/* it was not made, because it has priority 0 and lay behind something */
	uint32_t single, pairs;			/* the palettes of those with holes, and of those without */
	uint32_t tiles, fine, maps, rows;	/* where they were read, see kept_t */
} row_t;
/* lines of a block that show the same row of tiles, scrolled the same way */
typedef struct {
	const uint32_t *cells;		/* the one at the left edge, and to the right of it */
	uint32_t tiles[2];		/* which of the first 32 are drawn, for each priority */
	uint8_t last;			/* the 33rd is, too: bit 0 or 1 for its priority */
	uint8_t left;			/* so many dots of the first one are beyond the edge */
	uint8_t at, rows, from;		/* its first line in the block, how many, its first line in the row of tiles */
} strip_t;
/* What a window leaves of a line: the dots at[0]..at[1]-1, at[2]..at[3]-1 and at[4]..at[5]-1 */
typedef struct {
	uint32_t win, table;		/* it was made for these: own_t, see table_of() */
	uint32_t some, full;		/* the columns of 8 dots of which something is left, and all */
	uint32_t n;			/* how many of at[] count */
	uint16_t at[6];
} cut_t;
/* What is drawn in one go: some of up to 33 cells side by side, or something else, see draw_other() */
typedef struct {
	const void *what;		/* the cells */
	uint32_t mask;			/* which of the first 32 */
	uint32_t dots;			/* and in each of them only these dots, 4 bits each */
	int16_t x;			/* where the first one begins */
	uint8_t at, rows, from;		/* the first line in the block, how many, the first row of the tiles */
	uint8_t look;			/* where tiles and colours lie: a number for look[], and SECOND */
	uint8_t last;			/* the 33rd cell, too */
	uint8_t pri;
} piece_t;
enum { TWO, FOUR = 4, SPRITES, HALF2, HALF4, EIGHT, DIRECT, LOOKS, NUMBERS = LOOKS, MODE7, KIND = 15, SECOND = 16 };	/* SECOND: takes part in the math */
typedef struct { uint32_t tiles, pairs, pal; } look_t;		/* addresses */
/* what draw_tiles() needs: which lines of a block are drawn, the looks without and with the math, and how many bytes the lines are apart.
 * Only tiles with holes can go anywhere, the others need the PITCH of the buffers. */
typedef struct { int at, rows; const look_t *look[2]; uint32_t pitch; } lines_t;
/* see columns_now().  place: for the first two layers with the scroll values in of, where a column begins: 8 dots from the left edge in the
 * high half, and the line, 0 to 1023 */
typedef struct { uint32_t gen, bg3x, bg3y, maps, rows, bent, of[2], place[2][34]; uint16_t x[33], y[33]; } columns_t;
/* For make_blocks().  The tiles of a column by priority (bit 0) and palette, and in each so many lines of the mosaic: */
typedef struct { uint32_t n, look[16 + 1], dots[16][8]; } place_t;
/* what the mosaic does in a column: where blocks begin, 4 bits for each dot; the first bit of the last one of them; and with what its dot
 * is multiplied to fill what the block has in the next two columns; */
typedef struct { uint32_t begin, last, over[2]; } grid_t;
/* and what was made: how many strips, their palettes as in row_t, the columns without a hole, and where each strip has tiles of each priority */
typedef struct { uint32_t strips, single, pairs, full, there[16][2]; } blocks_t;

typedef struct { int16_t x, y; uint8_t w, h, pri, pal, flip; uint16_t tile; } sprite_t;	/* tile: in all of the picture memory */

/* The colours are kept in 4 sets: 0 finished, 1 finished with the math of the fixed colour, 2 to be mixed, with MARK, 3
 * without.  Only those are made that a tile uses (made[]: bits 0-15 for the 16 parts of pal, 16-23 for those of two, 24-31 for
 * the 8 tables of pairs). */
enum { PLAIN, MATH, WITH, WITHOUT, SETS };
typedef struct {
	uint32_t pair[8][256];		/* two dots of 4 bits -> their two colours, for the 8 palettes of the backgrounds */
	uint32_t pair2[32][256];	/* the same for the 32 palettes of 4 colours: only 16 of the 256 are used */
	uint16_t direct[8 * 256];
	uint16_t pal[256];
	uint16_t two[32 * 16];		/* the palettes of 4 colours, each with room for 16 */
} __attribute__((aligned(1024))) set_t;

/* what may be another one in each line of a block; R has those of the first line.  win: 2126-2129, the first one lowest */
typedef struct { uint32_t win; uint16_t scroll[8], m7[8], back, fixed; } own_t;	/* m7: the matrix, its centre, its scroll registers */

/* What the screen that is looked at shows in the lines of a block.  A layer and a priority together are the number
 * layer * 4 + priority; layer 4 are the sprites. */
#define END 20
typedef struct {
	uint32_t some;			/* what there is, a bit for each of these numbers */
	uint32_t has[5];		/* the columns of 8 dots in which there is something */
	uint32_t open;			/* those in which the colour behind all may be seen */
	uint32_t seen;			/* the others are of no interest */
	uint32_t covers;		/* layers without a hole: a bit for the lowest number they have */
	uint32_t uses[4];		/* the colours of a layer, as in made[] */
	uint32_t hidden[2][8];		/* for each line the columns in which nothing further back is seen; [1]: of priority 1 of layers 3 and 4 */
	strip_t *strip[4];
	uint16_t strips[4], spans[4];	/* how many; the second ones lie in W.spans */
	uint8_t high;			/* mode 1 with priority 1 of the third layer in front of all */
	strip_t few[4][8];		/* room for them, see W.many, too */
} screen_t;

/* A block that is to be drawn, or some columns of it */
enum { BLACK, PLAINLY, BOTH_SCREENS, WIDE };
typedef struct {
	uint16_t *to;			/* its first line in the picture */
	const cut_t **cuts;		/* for each line where there is no math, and for each where it is black; NULL: neither */
	uint32_t next;			/* address of the next one */
	uint32_t from[2], end[2];	/* and of the pieces of the main screen and of the second one */
	uint32_t uses[2][2];		/* their colours, as in made[], without and with the math */
	uint32_t columns;		/* only these columns of 8 dots are drawn */
	uint32_t blank;			/* and these are black, whatever would be there */
	uint32_t open[2];		/* those in which the colour behind all is seen */
	uint32_t need;			/* those in which two screens are mixed */
	struct { uint16_t back, fixed; } of[8];	/* for each line; side by side, because they go to the slow memory */
	uint8_t line, rows, copies;	/* copies: so many lines after these look like the first one */
	uint8_t how, bright, with, op, cgw;	/* with: what takes part in the math, bit 5 is the colour behind all; op, cgw: 2131, 2130 */
	uint8_t two;			/* there is something on the second screen: PLAINLY it lies behind the main one */
	uint8_t alone;			/* only mode 7 and sprites that do not go over the edge: it needs no buffer */
} plan_t;

/* The registers and colours of a picture.  Those of the last one are gone through once more beside those of this one, to find
 * out where they are the same: see as_before(). */
typedef struct {
	uint32_t regs[VALUES];		/* at the first line; those of the last picture then go along with the lines, as cg does */
	uint16_t cg[256];
	uint16_t mark[241];		/* how much of the list counts for a line */
	uint32_t log[LOG];		/* what changes between the lines: register or colour << 16 | value */
	int parts;			/* a program can change the sprites on the way down: so often, with the beginning */
	struct { uint8_t line, seen; } part[PARTS];	/* from this line on they were as W.seen has them */
} story_t;
/* the memory of the sprites as it was for some lines */
typedef struct { uint8_t oam[544] __attribute__((aligned(4))); uint32_t is_for; } seen_t;	/* is_for: see find_sprites() */
/* What a block of lines was drawn with.  It may say too much, but never too little. */
typedef struct {
	uint32_t tiles, fine;		/* the tiles: 2 KiB of the picture memory for a bit; 512 bytes, the same bit for all 16 KiB apart */
	uint32_t maps, rows;		/* the maps: 2 KiB for a bit; which of the 32 rows in there, of 64 bytes each */
	uint32_t colours;		/* a bit for each 16, without those of the sprites */
	uint32_t tiles_s, fine_s, colours_s;	/* the tiles and colours of the sprites */
} kept_t;
#define DARK 255			/* in W.kept: this line is dark, and no block */

/* Line l, from 0, lies in zone (l + phase) >> 3.  They begin where the rows of tiles of the first layer do, so that a block
 * has whole tiles of it and no sprite comes or goes in between. */
#define ZONES 31

/* The blocks that wait, with all that belongs to them: plans and pieces from the front, cells and the like from the back.  Mostly
 * that is 5 to 20 KiB for a picture.  RESERVE is more than one block can need: 99 rows of tiles of 256 bytes in each layer whose columns
 * have offsets, 34 tiles of sprites and 6 edges of windows in each layer in each line, and that on both screens. */
#define ROOM 327680
#define RESERVE 262144
#define TILES 4096			/* room for those that look_half() and make_blocks() make: a cell has 12 bits for the number */

/* What is needed for each block has to stay in the cache of the data.  That has 16 KiB, and only two places for lines whose
 * addresses are the same modulo 8 KiB.  So all of it lies at a round address, and what is always needed in the first 8 KiB. */
static struct painter {
	/* what is being drawn, 8 lines, or 4 of each screen.  It stays in the cache; the picture does not */
	uint16_t lines[8 * PITCH + 2 * EDGE];

	/* what draw() needs */
	uint8_t bright;
	uint32_t made[SETS], direct_ok;	/* see set_t */
	uint16_t behind[2][8];		/* the colour behind all of a screen, for each line */
	look_t look[SETS][LOOKS];
	uint16_t steps[2][3][32];	/* what becomes of the 32 steps of red, green and blue in the sets 0 and 1 */
	uint32_t waiting, applied;	/* changes of colours that were planned, and how many of them are in cg_drawn */

	/* what plan() needs */
	uint8_t own_of[8];		/* line of the block -> its own values */
	int owns;			/* how many there are */
	int recoloured;			/* a colour changes between two lines of the block */
	int own_old;			/* a value changed since the first of them was made */
	uint32_t layer_gen, gen;
	uint32_t numbered;		/* layers that are drawn from numbers of colours */
	/* layers with a mosaic that are not, and of these: those whose tiles are made already, and those that are on both screens */
	uint32_t blocks, blocks_made, blocks_twice;
	int whole7;			/* mode 7: there is nothing behind the first layer but the colour behind all */
	int beyond;			/* a sprite of this block goes over the edge of the picture */
	uint32_t blank;			/* columns of this block that get black in the end: a window of a layer need not cut anything there */
	int usual;			/* the first 224 lines are where they are without interlace and 512 dots: in W.picture[0] */
	int nspr, phase, sorted_zone;
	uint32_t zone_has[2];		/* columns of 8 dots with sprites, without and with the palettes that take part in the math */
	uint8_t sorted_from[5];		/* see sorted */
	int any_oddly, any_over;	/* there are such lines */
	int sprites_to;			/* all that is known of the sprites is right for the lines before this one */
	uint8_t *low, *high;		/* what is free of room */
	uint32_t n_new;			/* so many of new_tiles are in use */
	uint32_t regs[VALUES];		/* the values at the line that is planned */
	uint32_t cut_table[7], cut_win[7];	/* the windows of the layers, of what has no math, and of what is black: table_of() */
	own_t own[8];
	uint32_t made_for[4], made_for_gen;	/* see registers_of() */
	/* Counts how often all plans were drawn.  A row of tiles whose cells are part of a plan has the present number: it must not
	 * become another one before that.  from: the number when this picture and the last one began */
	uint32_t turn, turn_from[2];
	row_t spare[4];			/* for such a case; its cells lie in room */
	screen_t screen;
	uint8_t nzone[ZONES], sorted[256];	/* the sprites of one zone, from back to front, for each priority */
	cut_t cut[8][7];		/* for each of own */

	story_t *is, *was;		/* this picture, and the last one that was drawn */
	int upto;			/* all lines before this one are drawn, or as they were */
	uint32_t other[2];		/* a bit for each register that is not what it was here in the last picture; 37h: colour 0 */
	uint32_t matters[2];		/* the registers that are of interest, with what is on now */
	uint32_t ends[2], varies[2];	/* those at which a block ends, and those that lines have for themselves */
	int matters_old;
	uint32_t other_colours;		/* the same for the colours, a bit for each 16 */
	uint8_t others[16];		/* how many of them */
	kept_t uses;			/* what the block needs that is planned; colours as in made[] */
	/* What is not what it was when the last picture was drawn, and, in _next, what the next picture will find so: that is what
	 * changes while a picture is drawn already, or while nobody looks. */
	uint32_t parts_new, parts_next;	/* the picture memory, 2 KiB for a bit */
	uint32_t rows_new[32], rows_next[32];	/* and in these, 64 bytes for a bit */
	uint32_t cols_new[30];		/* for 8 lines each: the columns of 8 dots in which a sprite came or went, see sprites_differ() */
	int cols_old;			/* that is not right for the next line */
	int part;			/* the part of the last picture in which the next line lies */
	int now_seen;			/* which of `seen' the sprites are now; -1: none yet */
	int part_new;			/* this picture has no part with them yet */
	int passed;			/* there are blocks of this picture already */
	int whole;			/* all lines of the picture until now are drawn, or as they were */
	uint32_t sprites_for;		/* the registers with which they were found */
	uint32_t cols;			/* only these columns of the block are drawn */
	uint8_t kept[256];		/* a block begins with this line, has so many, and could stay as it is; or DARK */
	uint32_t now[VALUES];		/* the values at the end of the list */
	columns_t columns;
	uint16_t cg[256];		/* the colours at the line that is planned */

	uint16_t cg_drawn[256];		/* and at the one that is drawn */
	uint8_t mosaic_line[241];	/* where the block of the mosaic begins, if mosaics is set; else each line is one */
	const uint16_t *where[SCREEN_ROWS];	/* for each row of the picture; bit 0: it has 512 dots */
	uint16_t newest[SCREEN_ROWS / 2];
	uint8_t doubled[SCREEN_ROWS / 2];	/* a line of 256 dots, of which wide[0] has each one twice: see painter_show() */
	seen_t seen[2 * PARTS];		/* those of this picture and of the last one */
	sprite_t spr[2 * 128];		/* one that goes over the lower edge of the 256 lines comes twice */
	uint8_t oddly[240];		/* this line has to be drawn dot by dot */
	uint8_t over[240];		/* the two flags of 213E */
	uint8_t crowd[241];		/* how many are on a line */
	/* a palette that gives the number of the colour instead, | THERE; 0 is nothing.  m7_line() wants a palette at such an address */
	uint16_t numbers[256] __attribute__((aligned(512)));

	uint32_t spread[256], spread8l[256], spread8h[256];
	set_t set[SETS];
	/* brightness for mixed colours: red and green together, and at 1024 blue */
	uint16_t dim[2048] __attribute__((aligned(4096)));
	uint8_t zone[ZONES][256];	/* the sprites in it, the first in front */
	kept_t kept_of[241];		/* what the blocks in kept were made from */
	/* the map and the dots of mode 7, separated.  m7_line_flat() puts the number of a column into the low bits of an address */
	uint8_t m7map[16384] __attribute__((aligned(128))), m7pix[16384];
	uint16_t m7has[512], m7colours;	/* which colours half a tile uses, a bit for each 16, and all tiles together */
	uint32_t t2[4096 * 8], t4[2048 * 8], t8[1024 * 16], new_tiles[TILES * 8];
	int8_t s2[4096], s4[2048], s8[1024];
	row_t row[4][32];		/* the rows of tiles of the layers: row number r is in place r & 31 */
	uint32_t cells[4][32][MOST];
	uint16_t picture[2][239][256], wide[2][239][512];
	uint8_t room[ROOM] __attribute__((aligned(32)));
	uint32_t waits[LOG + 256];	/* changes of colours: line << 24 | number << 16 | colour */
	story_t story[2];
	uint16_t for_both[256] __attribute__((aligned(512)));		/* the colours if the first layer of mode 7 shows the dots of the second one, too: see mode7_t */
	strip_t many[4][33 * 8];	/* room for those of bent columns, and for the tiles that are made here */
	piece_t spans[2][32 * 8];	/* see spans_of() */
	place_t place[4];		/* those of 4 columns side by side */
	grid_t grid[4];
	blocks_t blocks_of[4];
} *painter;
#define W (*painter)
#define R W.regs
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
uint8_t painter_sees;			/* and not all of them are dark */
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
static uint8_t plain_line;		/* the line before this one was seen, and there is no mosaic: only what was written since then counts */
static uint32_t from_line(int line) { return mosaics ? W.mosaic_line[line] : (uint32_t)line; }

static const uint8_t *vram(uint32_t a) { return sn.vram + (a & 0xffff); }
static uint32_t vword(uint32_t a) { return *(const uint16_t *)(const void *)(sn.vram + (a & 0x7fff) * 2); }

/* ---------------------------------------------------------------- the inner loops, simple; painter_mips.S has fast ones */

#ifndef PAINTER_ASM
/* The pieces from p on, up to end or to the first one that is not made of cells with 4 bits a dot, which it gives back */
static const piece_t *draw_tiles(const piece_t *p, const piece_t *end, uint16_t *to, const lines_t *k)
{
	for (; p < end && (p->look & KIND) < EIGHT; p++) {
		const look_t *l = &k->look[p->look / SECOND][p->look & KIND];
		int first = p->at < k->at ? k->at : p->at, last = p->at + p->rows < k->at + k->rows ? p->at + p->rows : k->at + k->rows;

		for (int i = 0; i < 33; i++) {
			uint32_t c = (i < 32 ? p->mask >> i & 1 : p->last) ? ((const uint32_t *)p->what)[i] : 0, colours = c & 0x7c00;
			const uint32_t *tile = at(uint32_t, l->tiles + (c >> 15)), *pairs = at(uint32_t, l->pairs + colours);
			const uint16_t *pal = at(uint16_t, l->pal + (colours >> 5));

			for (int y = first; c && y < last; y++) {
				uint32_t r = (uint32_t)(p->from + y - p->at), w = tile[c & C_VFLIP ? 7 - r : r] & p->dots;
				uint16_t *d = to + (y - k->at) * (int)k->pitch / 2 + p->x + i * 8;

				for (int x = 0; w; x++, w >>= 4)
					if (w & 15)	/* in the table of pairs: the left dot of the pair w, 0 */
						d[c & C_HFLIP ? 7 - x : x] = c & C_FULL ? (uint16_t)pairs[w & 15] : pal[w & 15];
			}
		}
	}
	return p;
}
/* rows lines of up to 33 cells with 8 bits a dot; from: the first row of the tiles, counted on the screen; dots: only these of each cell */
static void draw_cells8(const uint32_t *cells, uint32_t mask, int rows, uint16_t *to, int from, const look_t *l, uint32_t dots, int last)
{
	for (int k = 0; k < 33; k++, to += 8) {
		uint32_t c = k < 32 ? mask >> k & 1 ? cells[k] : 0 : last ? cells[k] : 0;
		const uint8_t *s = at(uint8_t, l->tiles + (c >> 15));
		const uint16_t *pal = at(uint16_t, l->pal + ((c & 0x1c00) >> 1));
		uint16_t *d = to;

		if (!c)
			continue;
		for (int r = from; r < from + rows; r++, d += PITCH)
			for (int i = 0; i < 8; i++) {
				uint32_t w = s[(c & C_VFLIP ? 7 - r : r) * 8 + i];

				if (w && dots >> 4 * i & 1)
					d[c & C_HFLIP ? 7 - i : i] = pal[w];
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
extern const piece_t *draw_tiles(const piece_t *p, const piece_t *end, uint16_t *to, const lines_t *k);
_Static_assert(offsetof(piece_t, mask) == 4 && offsetof(piece_t, dots) == 8 && offsetof(piece_t, x) == 12 && offsetof(piece_t, at) == 14 &&
	       offsetof(piece_t, rows) == 15 && offsetof(piece_t, from) == 16 && offsetof(piece_t, look) == 17 && offsetof(piece_t, last) == 18 &&
	       sizeof(piece_t) == 20 && EIGHT == 8 && SECOND == 16, "painter_mips.S has these numbers");
extern void draw_cells8(const uint32_t *cells, uint32_t mask, int rows, uint16_t *to, int from, const look_t *l, uint32_t dots, int last);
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
	const uint8_t *s = snes_sixth[W.bright];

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
	const uint8_t *s = snes_sixth[W.bright];
	uint32_t is = ((uint32_t)W.bright << 17 | minus << 16 | half << 15 | (k == PLAIN ? 0 : fix)) + 1;
	int changed = 0;

	if (all[k] == is)			/* mostly */
		return;
	all[k] = is;

	for (int c = 0; c < 3; c++, fix >>= 5) {
		int f = k == PLAIN ? 0 : minus ? -(int)(fix & 31) : (int)(fix & 31);
		uint32_t key = ((uint32_t)W.bright << 7 | (uint32_t)(f + 31) << 1 | half) + 1;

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
			in_set(k, W.cg_drawn + i, s->pal + i, 16);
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

	if (miss)
		make_colours(k, miss);
}
static uint32_t direct(uint32_t c, uint32_t p)	/* BBGGGRRR and three lower bits bgr */
{
	return (c & 7) << 2 | (p & 1) << 1 | (c >> 3 & 7) << 7 | (p >> 1 & 1) << 6 | (c >> 6) << 13 | (p >> 2) << 12;
}
static __attribute__((noinline)) void need_direct(int k, uint32_t whole)	/* mode 7 has only the first of the 8 palettes */
{
	if (W.direct_ok >> ((uint32_t)k + 8 * whole) & 1)
		return;
	for (uint32_t i = 0; i < (whole ? 8 * 256 : 256); i++) {
		uint16_t c = (uint16_t)direct(i & 255, i >> 8);

		in_set(k, &c, &W.set[k].direct[i], 1);
	}
	W.direct_ok |= (whole ? 0x101u : 1u) << k;
}
/* colour i, not 0, is another one in the sets from now on */
static __attribute__((noinline)) void new_in_sets(uint32_t i, uint32_t c)
{
	W.cg_drawn[i] = (uint16_t)c;
	for (int k = 0; k < SETS; k++) {
		uint32_t *o = W.set[k].pair[0] + (i & ~15u) * 16;

		if (!(W.made[k] >> (i >> 4) & 1))
			continue;
		in_set(k, W.cg_drawn + i, W.set[k].pal + i, 1);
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

/* ---------------------------------------------------------------- windows */

/* What the two windows say together: a bit for dots in neither of them, in the first one only, in the second one only, in both.
 * It is set where they are "inside".  select: 4 bits of 2123-5, logic: 2 bits of 212A-B */
static uint32_t table_of(uint32_t select, uint32_t logic)
{
	static const uint8_t both[4] = { 14, 8, 6, 9 };		/* or, and, not the same, the same */
	uint32_t t = !(select & 10) ? 0 : !(select & 8) ? 10 : !(select & 2) ? 12 : both[logic];

	if (select & 1)				/* the other side of a window */
		t = (t & 5) << 1 | (t >> 1 & 5);
	if (select & 4)
		t = (t & 3) << 2 | t >> 2;
	return t;
}
/* slot n of cut[]: dots are left where the table has a bit */
static void cut_for(int n, uint32_t table, uint32_t select)
{
	W.cut_table[n] = table;
	W.cut_win[n] = (select & 2 ? 0xffff : 0) | (select & 8 ? 0xffff0000 : 0);
}
static __attribute__((noinline)) void make_cut(cut_t *c, uint32_t win, uint32_t table)
{
	uint32_t l1 = win & 255, r1 = win >> 8 & 255, l2 = win >> 16 & 255, r2 = win >> 24, n = 0, some = 0, full = 0;

	c->win = win;
	c->table = table;
	for (uint32_t x = 0, end; x < 256; x = end) {	/* from one edge to the next */
		uint32_t in = (x >= l1 && x <= r1) | (uint32_t)(x >= l2 && x <= r2) << 1;

		end = 256;
		if (l1 > x)
			end = l1;
		if (l2 > x && l2 < end)
			end = l2;
		if (r1 >= x && r1 < end)
			end = r1 + 1;
		if (r2 >= x && r2 < end)
			end = r2 + 1;
		if (!(table >> in & 1))
			continue;
		if (n && c->at[n - 1] == x)
			n--;
		else
			c->at[n++] = (uint16_t)x;
		c->at[n++] = (uint16_t)end;
	}
	c->n = n;
	for (uint32_t i = 0; i < n; i += 2) {
		uint32_t a = c->at[i], b = c->at[i + 1];

		some |= ~0u << (a >> 3) & ~0u >> (31 - ((b - 1) >> 3));
		a = (a + 7) >> 3;
		b >>= 3;
		if (a < b)
			full |= ~0u << a & ~0u >> (32 - b);
	}
	c->some = some;
	c->full = full;
}
/* what is left of a line with the values own[o] */
static const cut_t *cut_of(int slot, int o)
{
	cut_t *c = &W.cut[o][slot];
	uint32_t win = W.own[o].win & W.cut_win[slot];

	if (c->win != win || c->table != W.cut_table[slot])
		make_cut(c, win, W.cut_table[slot]);
	return c;
}
/* the columns of 8 dots of which something is left in one of these lines of the block; full: those that are whole in all */
static uint32_t cut_columns(int slot, int at, int rows, uint32_t *full)
{
	uint32_t some = 0;

	*full = ~0u;
	if (W.cut_table[slot] == 15)
		return ~0u;
	for (int o = W.own_of[at]; o <= W.own_of[at + rows - 1]; o++) {
		const cut_t *c = cut_of(slot, o);

		some |= c->some;
		*full &= c->full;
	}
	return some;
}
/* 4 bits for each of the 8 dots from x on, x from -7 to 255: which are left */
static __attribute__((noinline)) uint32_t dots_of(const cut_t *c, int x)
{
	uint32_t m = 0;

	for (uint32_t i = 0; i < c->n; i += 2) {
		int a = (int)c->at[i] - x, b = (int)c->at[i + 1] - x;

		if (a < 8 && b > 0)
			m |= ~0u << 4 * (a > 0 ? a : 0) & ~0u >> 4 * (8 - (b < 8 ? b : 8));
	}
	return m;
}
/* the layers of a screen */
static void visible(int sub)
{
	for (int l = 0; l < 5; l++) {
		uint32_t select = R[sub ? 0x2f : 0x2e] >> l & 1 ? R[0x23 + (l >> 1)] >> (l & 1) * 4 & 15 : 0;

		cut_for(l, ~table_of(select, (l < 4 ? R[0x2a] >> 2 * l : R[0x2b]) & 3) & 15, select);
	}
}
static uint32_t turned(uint32_t w)			/* dot 0 <-> dot 7 */
{
	w = w >> 16 | w << 16;
	w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
	return (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
}

/* ---------------------------------------------------------------- pieces */

static void *behind(size_t size)			/* room for what belongs to the pieces */
{
	return W.high -= size;
}
static void put(const void *what, uint32_t mask, int last, int x, int at, int rows, int from, int look, uint32_t dots)
{
	piece_t *p = (piece_t *)(void *)W.low;

	p->what = what;
	p->mask = mask;
	p->dots = dots;
	p->x = (int16_t)x;
	p->at = (uint8_t)at;
	p->rows = (uint8_t)rows;
	p->from = (uint8_t)from;
	p->look = (uint8_t)look;
	p->last = (uint8_t)last;
	W.low = (uint8_t *)(p + 1);
}
static uint32_t shifted(uint32_t v, int s)		/* v from bit s on; beyond its ends all are 1 */
{
	return s < 0 ? v << -s | ~(~0u << -s) : s < 32 ? v >> s | ~(~0u >> s) : ~0u;
}
/* the cells that a window leaves whole; the first one begins at dot x */
static uint32_t whole(const cut_t *c, int x)
{
	uint32_t full = c->full | W.blank, f = shifted(full, x >> 3);

	return x & 7 ? f & shifted(full, (x >> 3) + 1) : f;	/* they lie in two columns */
}
/* The pieces for some of a row of cells, in all of these lines of the block; slot: the window of the layer.  uses: gets the
 * single colours that a cut tile needs */
static void put_cells(const uint32_t *cells, uint32_t mask, int last, int x, int at, int rows, int from, int look, int slot, uint32_t *uses)
{
	if (W.cut_table[slot] == 15) {
		put(cells, mask, last, x, at, rows, from, look, ~0u);
		return;
	}
	for (;; cells += 32, x += 256, mask = 1, last = 0) {
		uint32_t in_all = mask;

		for (int o = W.own_of[at]; in_all && o <= W.own_of[at + rows - 1]; o++)
			in_all &= whole(cut_of(slot, o), x);
		if (in_all)
			put(cells, in_all, 0, x, at, rows, from, look, ~0u);
		for (int r = at, n; mask != in_all && r < at + rows; r += n) {	/* lines with the same window */
			const cut_t *c = cut_of(slot, W.own_of[r]);
			uint32_t m = mask & ~in_all, w = m & whole(c, x);

			for (n = 1; r + n < at + rows && (W.own_of[r + n] == W.own_of[r + n - 1] || cut_of(slot, W.own_of[r + n])->win == c->win); )
				n++;
			if (w)
				put(cells, w, 0, x, r, n, from + r - at, look, ~0u);
			for (m &= ~w; m; m &= m - 1) {
				int k = __builtin_ctz(m);
				uint32_t dots = dots_of(c, x + 8 * k), *one;

				if (!dots)
					continue;
				one = behind(4);
				*one = cells[k] & ~(uint32_t)(C_FULL | C_ALIKE);
				if ((look & KIND) == FOUR || (look & KIND) == HALF4)
					*uses |= 1u << (*one >> 10 & 7);
				put(one, 1, 0, x + 8 * k, r, n, from + r - at, look, *one & C_HFLIP ? turned(dots) : dots);
			}
		}
		if (!last)
			return;
	}
}

/* ---------------------------------------------------------------- backgrounds of tiles */

static const uint8_t depths[8][4] = {
	{ 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 }, { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 }
};
static const uint8_t layers[8] = { 15, 7, 3, 3, 3, 3, 1, 1 };		/* a bit for each */

/* the colours that tiles of these palettes need: bits as in made[] */
static uint32_t uses_of(int layer, unsigned depth, uint32_t single, uint32_t pairs)
{
	if (depth == 4)
		return single | pairs << 24;
	if (depth == 8)
		return R[0x30] & 1 ? 0 : 0xffff;
	single |= pairs;
	return ((single & 15 ? 1u : 0) | (single & 0xf0 ? 2u : 0)) << (16 + (R[5] & 7 ? 0 : 2 * layer));
}
static int look_of(int layer, unsigned depth)
{
	return depth == 4 ? FOUR : depth == 8 ? R[0x30] & 1 ? DIRECT : EIGHT : R[5] & 7 ? TWO : TWO + layer;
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
/* Makes those cells of a row that want says, of 32 from word * 32 on; but where hidden has a bit, only one of priority 1 */
static __attribute__((noinline)) void make_cells(row_t *r, int layer, unsigned depth, int word, uint32_t want, uint32_t hidden)
{
	uint32_t half = depth >> 2, last = (4096u >> half) - 1, part = 7 - half, big = R[5] >> (4 + layer) & 1;	/* half: 0, 1, 2 for 4, 16, 256 colours */
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (512u >> half), shift = depth == 8 ? 21 : 20;
	uint32_t palettes = depth == 8 && !(R[0x30] & 1) ? 0 : 0x1c00;	/* there are 8 with 256 colours only for direct colour */
	const int8_t *state = depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8;
	uint32_t x = r->col + (uint32_t)word * 32, bit = 1, there = 0, full = 0, front = 0, tiles = r->tiles, fine = r->fine;	/* a part of 2 KiB has 2^part tiles */
	uint32_t *cell = r->cells + word * 32;

	r->have[word] |= want;
	for (; want; want >>= 1, bit <<= 1, x++, cell++) {
		uint32_t e, t;
		int s;

		if (!(want & 1))
			continue;
		t = x >> big;
		e = r->map[t >> 5 & 1][t & 31];
		if (hidden & bit && !(e & 0x2000)) {
			r->have[word] &= ~bit;
			r->low[word] |= bit;
			continue;
		}
		t = e & 1023;
		if (big)
			t = (t + ((x ^ e >> 14) & 1) + ((r->row ^ e >> 15) & 1) * 16) & 1023;
		t = (first + t) & last;
		tiles |= 1u << (t >> part);
		fine |= 1u << (t >> (part - 2) & 31);
		s = state[t];
		if (s <= 0 && (s || (s = unpack(t, depth)) < 0))
			continue;
		there |= bit;
		if (e & 0x2000)
			front |= bit;
		*cell = t << shift | (e & palettes) | (e >> 13 & 6) | (uint32_t)s;
		if (s & C_FULL) {
			full |= bit;
			r->pairs |= 1u << (e >> 10 & 7);
		} else
			r->single |= 1u << (e >> 10 & 7);
	}
	r->there[word] |= there;
	r->full[word] |= full;
	r->front[word] |= front;
	r->tiles = tiles;
	r->fine = fine;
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
static uint32_t map_is_new(uint32_t maps, uint32_t rows)
{
	for (uint32_t m = maps & W.parts_new; m; m &= m - 1)
		if (W.rows_new[__builtin_ctz(m)] & rows)
			return 1;
	return 0;
}
/* what the cells of a layer are made with */
static uint32_t registers_of(int layer)
{
	if (W.made_for_gen != W.layer_gen) {
		W.made_for_gen = W.layer_gen;
		for (int l = 0; l < 4; l++)
			W.made_for[l] = (R[5] & 7) | (R[5] >> (4 + l) & 1) << 3 | (R[0x0b + (l >> 1)] >> (l & 1) * 4 & 7) << 4 |
				(R[0x30] & 1) << 7 | R[7 + l] << 8;
	}
	return W.made_for[layer];
}
/* Something changed since this row was right.  What is new since the last picture is known, but not what was new before. */
static __attribute__((noinline)) int still_right(row_t *r, int layer)
{
	if ((int32_t)(r->turn - W.turn_from[1]) < 0 || r->made_for != registers_of(layer) || map_is_new(r->maps, r->rows) || is_new(r->tiles, r->fine))
		return 0;
	r->gen = W.layer_gen;
	return 1;
}
/* the row of tiles with this number, with room for the columns from col on.  After round + 1 columns the map begins again */
static row_t *row_of(int layer, uint32_t row, uint32_t col, uint32_t round)
{
	row_t *r = &W.row[layer][row & 31];
	uint32_t sc, other, map, big, *cells = W.cells[layer][row & 31];

	if (r->row == row && ((col - r->col) & round) <= MOST - 33 && (r->gen == W.layer_gen || still_right(r, layer))) {
		r->turn = W.turn;
		return r;
	}
	if (r->turn == W.turn) {			/* somebody still needs it as it is */
		r = &W.spare[layer];
		if (r->row == row && r->gen == W.layer_gen && r->turn == W.turn && ((col - r->col) & round) <= MOST - 33)
			return r;
		cells = behind(MOST * 4);
	}
	big = R[5] >> (4 + layer) & 1;
	sc = R[7 + layer];
	other = sc & 1 ? 0x800 : 0;
	map = ((sc & 0xfc) << 9) + (row >> big & 31) * 64 + (sc & 2 && row >> big & 32 ? other + 0x800 : 0);
	*r = (row_t){ .row = row, .gen = W.layer_gen, .col = (col - (MOST - 33) / 2) & 127, .turn = W.turn, .made_for = registers_of(layer),
		.cells = cells, .map = { (const uint16_t *)(const void *)vram(map), (const uint16_t *)(const void *)vram(map + other) },
		.maps = 1u << (map >> 11 & 31) | 1u << ((map + other) >> 11 & 31), .rows = 1u << (map >> 6 & 31) };
	return r;
}
/* bits of the 32 cells from a on, and that of the 33rd */
static uint32_t bits_from(const uint32_t *m, uint32_t a, uint32_t *last)
{
	*last = m[1] >> a & 1;
	return a ? m[0] >> a | m[1] << (32 - a) : m[0];
}
/* Which tiles a layer shows in some lines of a block, scrolled to x and with line y of the layer in the first of them; tiles, last: only
 * these of the 33.  full33 and what it gives back: those that have no hole */
static __attribute__((noinline)) uint32_t strip_of(strip_t *p, int layer, unsigned depth, uint32_t x, uint32_t y, int at, int rows,
						   uint32_t tiles, uint32_t last, uint32_t *full33)
{
	screen_t *s = &W.screen;
	uint32_t h0 = ~0u, h1 = ~0u, last0 = 1, last1 = 1, fine = x & 7, round, seen, all, a, h, m, there, full, front, there33, front33;
	row_t *w;

	/* the columns in which nothing of priority 0 is to be seen, and nothing at all */
	for (int i = at; i < at + rows; i++) {
		h0 &= s->hidden[0][i];
		h1 &= s->hidden[1][i];
	}
	if (layer < 2)
		h1 = ~s->seen;
	seen = cut_columns(layer, at, rows, &all);
	h0 |= ~seen;
	h1 |= ~seen;
	if (fine) {					/* each tile lies in two columns */
		last0 = h0 >> 31;
		last1 = h1 >> 31;
		h0 &= h0 << 1 | 1;
		h1 &= h1 << 1 | 1;
	}
	h0 |= ~tiles;
	h1 |= ~tiles;
	last0 |= last ^ 1;
	last1 |= last ^ 1;

	x >>= 3;
	round = (32u << (R[5] >> (4 + layer) & 1) << (R[7 + layer] & 1)) - 1;
	w = row_of(layer, y >> 3, x, round);
	a = (x - w->col) & round;
	m = ~h1 << a & ~w->have[0] & ~(w->low[0] & h0 << a);
	if (m)
		make_cells(w, layer, depth, 0, m, h0 << a);
	h = (a ? h0 >> (32 - a) : 0) | last0 << a;
	m = ((a ? ~h1 >> (32 - a) : 0) | (last1 ^ 1) << a) & ~w->have[1] & ~(w->low[1] & h);
	if (m)
		make_cells(w, layer, depth, 1, m, h);
	s->uses[layer] |= uses_of(layer, depth, w->single, w->pairs);
	W.uses.tiles |= w->tiles;
	W.uses.fine |= w->fine;
	W.uses.maps |= w->maps;
	W.uses.rows |= w->rows;

	there = bits_from(w->there, a, &there33);
	full = bits_from(w->full, a, full33);
	front = bits_from(w->front, a, &front33);
	p->cells = w->cells + a;
	p->tiles[0] = m = there & ~front & ~h0;
	p->tiles[1] = there & front & ~h1;
	p->last = (uint8_t)(!there33 ? 0 : front33 ? (last1 ^ 1) << 1 : last0 ^ 1);
	p->left = (uint8_t)fine;
	p->at = (uint8_t)at;
	p->rows = (uint8_t)rows;
	p->from = y & 7;
	s->some |= ((uint32_t)(m != 0) | (uint32_t)(p->tiles[1] != 0) << 1 | p->last) << 4 * layer;
	m |= p->tiles[1];
	full &= m;					/* only what is drawn counts: the cells may know more */
	*full33 &= p->last != 0;
	if (fine)
		m |= m >> 1 | (uint32_t)(p->last != 0) << 31;
	s->has[layer] |= m & seen;
	return full;
}
/* these columns of a line are full: what lies behind is not seen */
static void hide(int layer, int at, uint32_t full)
{
	screen_t *s = &W.screen;

	s->hidden[0][at] |= full;
	if (layer < 2 && !s->high)
		s->hidden[1][at] |= full;
}
/* the tiles of a layer in the lines of a block */
static void look_at(int layer, unsigned depth, int line, int rows)
{
	screen_t *s = &W.screen;
	strip_t *p = s->few[layer];
	uint32_t covers = ~0u;

	s->strip[layer] = p;
	for (int r = 0, n; r < rows; r += n, p++) {	/* one or two rows of tiles, or more if the layer moves between the lines */
		const uint16_t *at = W.own[W.own_of[r]].scroll + 2 * layer;
		uint32_t y = (at[1] + (uint32_t)(line + r)) & 1023, full, full33;

		n = 8 - (int)(y & 7);
		if (n > rows - r)
			n = rows - r;
		for (int i = 1; W.owns > 1 && i < n; i++) {
			const uint16_t *next = W.own[W.own_of[r + i]].scroll + 2 * layer;

			if (next[0] != at[0] || next[1] != at[1])
				n = i;
		}
		full = strip_of(p, layer, depth, at[0] & 1023, y, r, n, ~0u, 1, &full33);
		if (at[0] & 7)
			full &= full >> 1 | full33 << 31;
		if (full && W.cut_table[layer] != 15) {
			uint32_t all;

			cut_columns(layer, r, n, &all);
			full &= all;
		}
		covers &= full;
		for (int i = r; full && i < r + n; i++)
			hide(layer, i, full);
	}
	s->strips[layer] = (uint16_t)(p - s->few[layer]);
	if (!(~covers & s->seen)) {
		uint32_t some = s->some & 15u << 4 * layer;

		s->covers |= some & -some;
	}
}

/* Modes 2, 4 and 6: BG3 holds other scroll values for each column of 8 dots but the first.  Lines with the same scroll registers have
 * the same columns. */
static columns_t *columns_now(void)
{
	columns_t *w = &W.columns;
	const uint16_t *scroll = W.own[0].scroll;
	uint32_t small = R[5] & 0x40 ? 16 : 8, by = scroll[5], any = 0;
	kept_t before = W.uses;

	if (w->gen != W.layer_gen || w->bg3x != scroll[4] || w->bg3y != by) {
		w->gen = W.layer_gen;
		w->bg3x = scroll[4];
		w->bg3y = by;
		W.uses.maps = W.uses.rows = 0;
		for (uint32_t c = 1; c <= 32; c++) {
			uint32_t bx = (c - 1) * 8 + (scroll[4] & ~7u), ex = map_entry(2, bx, by, small, small), ey;

			if ((R[5] & 7) != 4)
				ey = map_entry(2, bx, by + 8, small, small);
			else {				/* one value; its highest bit says for which direction */
				ey = ex & 0x8000 ? ex : 0;
				ex = ex & 0x8000 ? 0 : ex;
			}
			any |= ex | ey;
			w->x[c] = (uint16_t)ex;
			w->y[c] = (uint16_t)ey;
		}
		w->bent = any >> 13;			/* a bit for each layer that has some */
		w->of[0] = w->of[1] = ~0u;		/* none is that: the lowest 3 bits of the horizontal value are 0 */
		w->maps = W.uses.maps;
		w->rows = W.uses.rows;
	}
	W.uses.maps = before.maps | w->maps;
	W.uses.rows = before.rows | w->rows;
	return w;
}
/* Columns side by side that have the same line of the layer are a span.  Where a layer sways there can be 32 of them, with parts of two
 * tiles each in a block: so they have a way of their own, spans_of().  It does what strip_of() does, but for some tiles in one word of
 * the cells, and what is the same for all spans is done before.  It makes the pieces, for each priority, and put_all() only copies them. */
typedef struct { uint32_t hides, full, full33; } part_t;	/* tiles of which only priority 1 is seen, those without a hole, and the 33rd */
typedef struct {
	const uint32_t *place;			/* of the columns, see columns_t */
	uint32_t line, rows, round, fine, depth;
	uint32_t nobody;			/* tiles that are not seen */
	piece_t *piece;				/* the next one */
	strip_t *strip;
	uint32_t has[2], single, pairs;		/* see screen_t and row_t; has: for each priority */
	const row_t *known[2];			/* what these were made from was noted already, in the upper and the lower part of the block */
	uint32_t mixed;				/* the lines do not all have the same lowest 3 bits: */
	uint8_t left[8];
	part_t part[2][9];			/* in the first n lines, and from line n on */
} bent_t;
/* so many lines from this one on have the same lowest 3 bits */
static int same_left(const bent_t *b, int at, int rows)
{
	int n = 1;

	while (n < rows && b->left[at + n] == b->left[at])
		n++;
	return n;
}
/* The same for the 33rd column, for windows, and for tiles in two words: n lines from line at on in the columns from c to before end */
static __attribute__((noinline)) void strip_from(bent_t *b, int layer, uint32_t c, uint32_t end, uint32_t at, uint32_t n)
{
	uint32_t l, tiles = c < 32 ? ~0u << c & (end < 32 ? ~(~0u << end) : ~0u) : 0;
	strip_t *p = b->strip;

	b->part[at != 0][at ? at : n].full |= strip_of(p, layer, b->depth, b->place[c] >> 16 << 3 | b->fine, ((b->place[c] & 1023) + b->line + at) & 1023,
						       (int)at, (int)n, tiles, end == 33, &l) & tiles;
	if (end == 33)
		b->part[at != 0][at ? at : n].full33 |= l;
	if (!(p->tiles[0] | p->tiles[1] | p->last))
		return;
	for (int i = (int)at, k; b->mixed; i += k, p++) {
		k = same_left(b, i, (int)(at + n) - i);
		p->left = b->left[i];
		p->rows = (uint8_t)k;
		if (i + k == (int)(at + n))
			break;
		p[1] = *p;
		p[1].at = (uint8_t)(i + k);
		p[1].from = (uint8_t)(p->from + k);
	}
	b->strip = p + 1;
}
/* a piece for each group of lines with the same lowest 3 bits, made from this one */
static __attribute__((noinline)) piece_t *by_left(const bent_t *b, piece_t *p)
{
	for (int i = p->at, end = i + p->rows, x = p->x + 7, k; ; i += k, p++) {
		k = same_left(b, i, end - i);
		p->x = (int16_t)(x - b->left[i]);
		p->rows = (uint8_t)k;
		if (i + k == end)
			return p;
		p[1] = *p;
		p[1].at = (uint8_t)(i + k);
		p[1].from = (uint8_t)(p->from + k);
	}
}
/* the spans of the first 32 columns */
static __attribute__((noinline)) void spans_of(bent_t *b, int layer)
{
	const uint32_t gen = W.layer_gen, round = b->round;
	row_t *all = W.row[layer];
	piece_t *p = b->piece;

	for (uint32_t c = 0, end; c < 32; c = end) {
		const uint32_t *place = b->place + c;
		uint32_t is = *place, y = (is & 1023) + b->line, at = 0, n = 8 - (y & 7), seen;

		for (end = c + 1; *++place == is; )
			end++;
		end = end > 32 ? 32 : end;
		seen = ~(~1u << (end - c - 1)) & ~(b->nobody >> c);	/* bit 0 is column c, here and below */
		if (!seen)
			continue;
		if (n > b->rows)
			n = b->rows;
		for (; at < b->rows; at += n, y += n, n = b->rows - at) {
			uint32_t number = y >> 3 & 127, x = is >> 16, a, s, back, want, front, tiles, *word;
			part_t *part = at ? &b->part[1][at] : &b->part[0][n];
			const row_t **known = &b->known[at != 0];
			row_t *t = &all[number & 31];

			if (t->row != number || t->gen != gen || ((x - t->col) & round) > MOST - 33)
				t = row_of(layer, number, x, round);
			a = ((x - t->col) & round) + c;
			s = a & 31;
			if (s + end - c > 32) {
				strip_from(b, layer, c, end, at, n);
				continue;
			}
			word = &t->have[a >> 5];
			back = part->hides >> c & seen;
			want = seen & ~(word[0] >> s);
			if (want && (want &= ~(t->low[a >> 5] >> s & back)) != 0) {
				make_cells(t, layer, b->depth, (int)(a >> 5), want << s, back << s);
				*known = NULL;
			}
			if (*known != t) {
				*known = t;
				t->turn = W.turn;
				b->single |= t->single;
				b->pairs |= t->pairs;
				W.uses.tiles |= t->tiles;
				W.uses.fine |= t->fine;
				W.uses.maps |= t->maps;
				W.uses.rows |= t->rows;
			}
			tiles = t->there[a >> 5] >> s & seen;
			front = t->front[a >> 5] >> s & tiles;
			tiles &= ~(front | back);
			part->full |= (t->full[a >> 5] >> s & seen) << c;
			for (uint32_t pri = 0; tiles | front; tiles = front, front = 0, pri = 1) {
				if (!tiles)
					continue;
				b->has[pri] |= tiles << c;
				p->what = t->cells + a;
				p->mask = tiles;
				p->dots = ~0u;
				p->x = (int16_t)(c * 8 - b->fine);
				p->at = (uint8_t)at;
				p->rows = (uint8_t)n;
				p->from = y & 7;
				p->last = 0;
				p->pri = (uint8_t)pri;
				if (b->mixed)
					p = by_left(b, p);
				p++;
			}
		}
	}
	b->piece = p;
}
/* The lines of a block have the same scroll values but for the lowest 3 bits of the horizontal one: see bent_moves().  Then they share
 * the cells, and each has a piece for itself. */
static __attribute__((noinline)) void look_bent(columns_t *w, int layer, unsigned depth, int line, int rows)
{
	screen_t *s = &W.screen;
	const uint16_t *scroll = W.own[0].scroll + 2 * layer;
	uint32_t valid = 0x2000u << layer, fine = scroll[0] & 7, of = (scroll[0] & ~7u) << 16 | scroll[1], *place = w->place[layer], has;
	bent_t b;

	memset(b.has, 0, sizeof(b) - offsetof(bent_t, has));
	b.piece = W.spans[layer];
	b.strip = s->strip[layer] = W.many[layer];
	b.line = (uint32_t)line;
	b.rows = (uint32_t)rows;
	b.depth = depth;
	b.round = (32u << (R[5] >> (4 + layer) & 1) << (R[7 + layer] & 1)) - 1;
	for (int i = 0; i < rows; i++) {
		b.left[i] = W.own[W.own_of[i]].scroll[2 * layer] & 7;
		b.mixed |= b.left[i] ^ fine;
	}
	if (b.mixed)
		fine = 7;			/* each tile lies in two columns in some of the lines */
	b.fine = fine;
	b.nobody = ~s->seen;
	b.part[0][0].hides = b.part[1][rows].hides = ~0u;
	for (int i = 0, j = rows; i < rows; i++) {
		b.part[0][i + 1].hides = b.part[0][i].hides & s->hidden[0][i];
		j--;
		b.part[1][j].hides = b.part[1][j + 1].hides & s->hidden[0][j];
	}
	if (fine) {
		b.nobody &= b.nobody << 1 | 1;
		for (int i = 1; i <= rows; i++) {
			b.part[0][i].hides &= b.part[0][i].hides << 1 | 1;
			b.part[1][i].hides &= b.part[1][i].hides << 1 | 1;
		}
	}
	if (w->of[layer] != of) {		/* mostly all of the picture has the same */
		w->of[layer] = of;
		for (int c = 0; c <= 32; c++)
			place[c] = (w->x[c] & valid ? w->x[c] >> 3 & 127u : scroll[0] >> 3 & 127u) << 16 | ((w->y[c] & valid ? w->y[c] : scroll[1]) & 1023u);
		place[33] = ~0u;		/* the end */
	}
	b.place = place;
	if (W.cut_table[layer] == 15)
		spans_of(&b, layer);
	for (uint32_t c = W.cut_table[layer] == 15 ? 32 : 0, end; c < 32 + (fine != 0); c = end) {
		for (end = c + 1; place[end] == place[c]; )
			end++;
		for (uint32_t at = 0, n = 8 - ((place[c] + b.line) & 7); at < b.rows; at += n, n = 8) {
			if (n > b.rows - at)
				n = b.rows - at;
			strip_from(&b, layer, c, end, at, n);
		}
	}
	s->strips[layer] = (uint16_t)(b.strip - W.many[layer]);
	s->spans[layer] = (uint16_t)(b.piece - W.spans[layer]);
	s->some |= ((uint32_t)(b.has[0] != 0) | (uint32_t)(b.has[1] != 0) << 1) << 4 * layer;
	has = b.has[0] | b.has[1];
	s->has[layer] |= fine ? has | has >> 1 : has;
	s->uses[layer] |= uses_of(layer, depth, b.single, b.pairs);
	if (W.cut_table[layer] != 15)
		return;
	for (int i = 1; i < rows; i++) {
		b.part[0][rows - i].full |= b.part[0][rows - i + 1].full;
		b.part[0][rows - i].full33 |= b.part[0][rows - i + 1].full33;
		b.part[1][i].full |= b.part[1][i - 1].full;
		b.part[1][i].full33 |= b.part[1][i - 1].full33;
	}
	for (int i = 0; i < rows; i++) {
		uint32_t f = b.part[0][i + 1].full | b.part[1][i].full, l = b.part[0][i + 1].full33 | b.part[1][i].full33;

		hide(layer, i, b.left[i] ? f & (f >> 1 | l << 31) : f);
	}
}
/* Mode 5: each column has 16 dots of half the width, and the main screen shows every second one of them, the other
 * screen those between.  Here the 8 dots of a column that a screen shows are put side by side, so they are a tile. */
static uint32_t every_second(uint32_t a, uint32_t b, uint32_t odd)
{
	a = a >> odd & 0x0f0f0f0f;
	b = b >> odd & 0x0f0f0f0f;
	a = (a | a >> 4) & 0x00ff00ff;
	b = (b | b >> 4) & 0x00ff00ff;
	return ((a | a >> 8) & 0xffff) | (b | b >> 8) << 16;
}
static __attribute__((noinline)) void look_half(int layer, unsigned depth, uint32_t line, uint32_t rows, int sub)
{
	screen_t *s = &W.screen;
	const uint16_t *scroll = W.own[0].scroll + 2 * layer;
	uint32_t h = R[5] >> (4 + layer) & 1 ? 16 : 8, laced = R[0x33] & 1, hofs = scroll[0], single = 0, pairs = 0;
	const uint32_t *tiles = depth == 2 ? W.t2 : W.t4;
	const int8_t *state = depth == 2 ? W.s2 : W.s4;
	uint32_t first = (R[0x0b] >> layer * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	strip_t *p = W.many[layer];

	if (laced)				/* line counts the rows of both pictures */
		line = line * 2 + (uint32_t)field;
	s->strip[layer] = p;
	for (uint32_t at = 0, n; at < rows; at += n, p++) {
		uint32_t y = line + (at << laced) + scroll[1], *cells = behind(33 * 4), *made = W.new_tiles + W.n_new * 8;

		for (n = 1; at + n < rows && (y + (n << laced)) >> 3 == y >> 3; )
			n++;
		*p = (strip_t){ .cells = cells, .left = hofs & 7, .at = (uint8_t)at, .rows = (uint8_t)n };
		for (uint32_t c = 0; c <= 32; c++) {
			uint32_t e = map_entry(layer, (c * 8 + (hofs & ~7u)) * 2, y, 16, h), row = y & (h - 1), t, t1, odd, step = 1;
			uint32_t bit = 1u << (e >> 10 & 7), pri = e >> 13 & 1;
			int s0, s1;

			if (e & 0x8000) {
				row ^= h - 1;
				step = ~0u;
			}
			t = e + (row >> 3) * 16;
			t1 = (first + ((t + 1) & 1023)) & many;
			t = (first + (t & 1023)) & many;
			W.uses.tiles |= 1u << (t * depth >> 8) | 1u << (t1 * depth >> 8);
			W.uses.fine |= 1u << (t * depth >> 6 & 31) | 1u << (t1 * depth >> 6 & 31);
			s0 = state[t] ? state[t] : unpack(t, depth);
			s1 = state[t1] ? state[t1] : unpack(t1, depth);
			if (s0 == EMPTY && s1 == EMPTY)
				continue;
			odd = (e >> 14 & 1) ^ !sub ? 4 : 0;
			for (uint32_t q = 0, z = row & 7; q < n; q++, z += step << laced)
				made[c * 8 + q] = every_second(tiles[t * 8 + z], tiles[t1 * 8 + z], odd);
			s0 = s0 > 0 && s1 > 0 ? s0 & s1 & C_FULL : 0;
			*(s0 ? &pairs : &single) |= bit;
			cells[c] = (W.n_new + c) << 20 | (e & 0x1c00) | (e >> 13 & C_HFLIP) | C_THERE | (uint32_t)s0;
			if (c < 32)
				p->tiles[pri] |= 1u << c;
			else
				p->last = (uint8_t)(1u << pri);
		}
		W.n_new += 33;
	}
	s->strips[layer] = (uint16_t)(p - W.many[layer]);
	s->uses[layer] = uses_of(layer, depth, single, pairs);
	s->some |= 3u << 4 * layer;
	s->has[layer] = ~0u;
}
/* A layer of 4 or 16 colours with a mosaic.  Of each block of the mosaic only the first dot is seen, and it is as large as the block.  The
 * blocks begin at the left edge, and not where the tiles of the layer do.  So new tiles are made for the 32 columns of the screen, and it
 * does not matter that the layer may lie somewhere else in each line.  Where dots with other colours or another priority come together in
 * a column, they get tiles for themselves, in another strip.  There can be 16 in a column: 8 palettes, 2 priorities. */

/* The dots of the tile with this priority and palette in a column, a word for each line */
static __attribute__((noinline)) uint32_t *dots_with(place_t *p, uint32_t look, uint32_t lines)
{
	uint32_t i = 0;

	p->look[p->n] = look;			/* so the search has an end */
	while (p->look[i] != look)
		i++;
	if (i == p->n) {
		p->n++;
		for (uint32_t k = 0; k < lines; k++)
			p->dots[i][k] = 0;
	}
	return p->dots[i];
}
/* Makes these tiles, but not those of priority 0 in the columns of h0, and none in those of h1.  w: see columns_now() */
static __attribute__((noinline)) void make_blocks(int layer, unsigned depth, int line, int rows, const columns_t *w, uint32_t h0, uint32_t h1)
{
	blocks_t *b = &W.blocks_of[layer];
	strip_t *p = W.many[layer];
	uint32_t size = (R[6] >> 4) + 1, ones = 0x11111111u >> (size < 8 ? 32 - 4 * size : 0), lines = 0, k = 0;
	uint32_t big = R[5] >> (4 + layer) & 1, sc = R[7 + layer], other = sc & 1 ? 0x800 : 0, valid = 0x2000u << layer;
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t palettes = R[5] & 7 ? 0 : (uint32_t)layer << 13;	/* in mode 0 each layer has 8 of its own */
	uint32_t want = ~h1 | ~h1 << 1 | ~h1 >> 1 | (size > 8 ? ~h1 >> 2 : 0);	/* these tiles of the layer have a part in what is made */
	const int8_t *state = depth == 2 ? W.s2 : W.s4;
	const uint32_t *tiles = depth == 2 ? W.t2 : W.t4;
	struct { uint32_t y, x, down; } at[8];	/* the lines that are not like the one before: line of the picture, scroll values */
	uint8_t from[9];

	b->strips = b->single = b->pairs = b->full = 0;
	for (int r = 0; r < rows; r++) {
		const uint16_t *scroll = W.own[W.own_of[r]].scroll + 2 * layer;
		uint32_t y = from_line(line + r);

		if (lines && y == at[lines - 1].y && scroll[0] == at[lines - 1].x && scroll[1] == at[lines - 1].down)
			continue;
		at[lines].y = y;
		at[lines].x = scroll[0];
		at[lines].down = scroll[1];
		from[lines++] = (uint8_t)r;
	}
	from[lines] = (uint8_t)rows;
	W.place[0].n = W.place[1].n = W.place[2].n = W.place[3].n = 0;
	W.grid[3].begin = 0;
	for (uint32_t c = 0; c <= 32; c++) {		/* the tiles of the layer: each has dots in column c - 1 and in column c */
		place_t *done = &W.place[(c - 1) & 3];
		const grid_t *before = &W.grid[(c - 1) & 3];
		grid_t *now = &W.grid[c & 3];

		now->begin = now->over[0] = now->over[1] = 0;
		if (c < 32 && k < 8) {			/* k: where the next block begins */
			for (; k < 8; k += size) {
				now->begin |= 15u << 4 * k;
				now->last = 4 * k;
			}
			now->over[0] = k > 15 ? 0x11111111u : 0x1111111u >> (60 - 4 * k);
			now->over[1] = k > 16 ? 0x1111111u >> (92 - 4 * k) : 0;
		}
		k -= 8;
		if (c == 32 ? ~h1 >> 31 : want >> c & 1) {
			uint32_t was = ~0u, look = 0, flip = 0, turn = 0, other_x = w && c ? w->x[c] & valid : 0, other_y = w && c ? w->y[c] & valid : 0;
			uint32_t *to[4] = { NULL, NULL, NULL, NULL };	/* dots in column c - 1, in this one, and in the next two */
			const uint32_t *tile = NULL;

			for (uint32_t i = 0; i < lines; i++) {
				uint32_t x = (((other_x ? w->x[c] : at[i].x) >> 3) + c) & 127, y = (at[i].y + (other_y ? w->y[c] : at[i].down)) & 1023;
				uint32_t is = y >> 3 << 7 | x, fine = (at[i].x & 7) * 4, v;

				if (is != was) {	/* another tile than in the line before */
					uint32_t row = y >> (3 + big), e, t, mx = x >> big;

					was = is;
					e = *(const uint16_t *)(const void *)vram(((sc & 0xfc) << 9) + (row & 31) * 64 + (mx & 31) * 2 +
						(sc & 2 && row & 32 ? other + 0x800 : 0) + (mx & 32 ? other : 0));
					t = e & 1023;
					if (big)
						t = (t + ((x ^ e >> 14) & 1) + ((y >> 3 ^ e >> 15) & 1) * 16) & 1023;
					t = (first + t) & many;
					tile = (state[t] ? state[t] : unpack(t, depth)) == EMPTY ? NULL : tiles + t * 8;
					flip = e & 0x8000 ? 7 : 0;
					turn = e & 0x4000;
					look = (e & 0x1c00) | palettes | (e >> 13 & 1);
					to[0] = to[1] = to[2] = to[3] = NULL;
				}
				if (!tile || !(v = tile[(y & 7) ^ flip]))
					continue;
				if (turn)
					v = turned(v);
				is = v << (28 - fine) << 4 & before->begin;	/* the dots that are seen of those in column c - 1 */
				if (is) {
					uint32_t dot = is >> before->last;

					if (!to[0])
						to[0] = dots_with(done, look, lines);
					to[0][i] |= is * ones;
					if (before->over[0] && dot) {
						if (!to[1])
							to[1] = dots_with(&W.place[c & 3], look, lines);
						to[1][i] |= dot * before->over[0];
						if (before->over[1]) {
							if (!to[2])
								to[2] = dots_with(&W.place[(c + 1) & 3], look, lines);
							to[2][i] |= dot * before->over[1];
						}
					}
				}
				is = v >> fine & now->begin;			/* and in column c */
				if (is) {
					uint32_t dot = is >> now->last;

					if (!to[1])
						to[1] = dots_with(&W.place[c & 3], look, lines);
					to[1][i] |= is * ones;
					if (now->over[0] && dot) {
						if (!to[2])
							to[2] = dots_with(&W.place[(c + 1) & 3], look, lines);
						to[2][i] |= dot * now->over[0];
						if (now->over[1]) {
							if (!to[3])
								to[3] = dots_with(&W.place[(c + 2) & 3], look, lines);
							to[3][i] |= dot * now->over[1];
						}
					}
				}
			}
		}
		for (uint32_t i = 0; i < done->n; i++) {	/* column c - 1 is complete */
			uint32_t pri = done->look[i] & 1, bit = 1u << (c - 1), whole = ~0u, differ = 0, one = done->dots[i][0], cell, *to;

			if ((pri ? h1 : h0) & bit)
				continue;
			for (; b->strips <= i; b->strips++) {
				p[b->strips] = (strip_t){ .cells = behind(32 * 4), .rows = (uint8_t)rows };
				b->there[b->strips][0] = b->there[b->strips][1] = 0;
			}
			to = W.new_tiles + W.n_new * 8;
			cell = W.n_new++ << 20 | (done->look[i] & ~1u) | C_THERE;
			for (uint32_t j = 0; j < lines; j++) {
				uint32_t v = done->dots[i][j];

				whole &= v | v >> 1 | v >> 2 | v >> 3;
				differ |= v ^ one;
				for (uint32_t r = from[j]; r < from[j + 1]; r++)
					*to++ = v;
			}
			if ((whole & 0x11111111) == 0x11111111) {
				cell |= C_FULL | (!differ && one == (one & 15) * 0x11111111u ? C_ALIKE : 0);
				b->pairs |= 1u << (done->look[i] >> 10 & 7);
				b->full |= bit;
			} else
				b->single |= 1u << (done->look[i] >> 10 & 7);
			((uint32_t *)(uintptr_t)p[i].cells)[c - 1] = cell;
			b->there[i][pri] |= bit;
		}
		done->n = 0;
	}
}
static __attribute__((noinline)) void look_blocks(int layer, unsigned depth, int line, int rows, const columns_t *w)
{
	screen_t *s = &W.screen;
	blocks_t *b = &W.blocks_of[layer];
	strip_t *p = s->strip[layer] = W.many[layer];
	uint32_t h0 = ~0u, h1 = ~0u, seen, all, full;

	for (int r = 0; r < rows; r++) {
		h0 &= s->hidden[0][r];
		h1 &= s->hidden[1][r];
	}
	if (layer < 2)
		h1 = ~s->seen;
	seen = cut_columns(layer, 0, rows, &all);
	h0 |= ~seen;					/* as in strip_of() */
	h1 |= ~seen;
	if (!(W.blocks_made >> layer & 1)) {		/* of one that is on both screens more may be seen on the second one */
		W.blocks_made |= 1u << layer;
		make_blocks(layer, depth, line, rows, w, W.blocks_twice >> layer & 1 ? ~s->seen : h0, W.blocks_twice >> layer & 1 ? ~s->seen : h1);
	}
	s->strips[layer] = (uint16_t)b->strips;
	s->uses[layer] = uses_of(layer, depth, b->single, b->pairs);
	for (uint32_t i = 0; i < b->strips; i++, p++) {
		p->tiles[0] = b->there[i][0] & ~h0;
		p->tiles[1] = b->there[i][1] & ~h1;
		s->some |= ((uint32_t)(p->tiles[0] != 0) | (uint32_t)(p->tiles[1] != 0) << 1) << 4 * layer;
		s->has[layer] |= p->tiles[0] | p->tiles[1];
	}
	full = b->full & all & s->has[layer];
	for (int r = 0; full && r < rows; r++)
		hide(layer, r, full);
	if (!(~full & s->seen)) {
		uint32_t some = s->some & 15u << 4 * layer;

		s->covers |= some & -some;
	}
	W.uses.tiles = W.uses.fine = W.uses.maps = W.uses.rows = ~0u;	/* hardly ever is a picture with a mosaic kept for the next one: see keep() */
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
		for (int l = y < 0 ? 0 : y >> 3; l * 8 < y + h && l * 8 < end; l++)
			W.cols_new[l] |= columns;
}
static const uint8_t wide[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
static const uint8_t high[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 32, 64 }, { 32, 32 } };
/* Notes that the sprites are as they are now from this line on */
static __attribute__((noinline)) void note_sprites(int line)
{
	story_t *s = W.is;
	uint32_t used = 0;

	W.part_new = 0;
	W.cols_old = 1;
	if (s->parts == PARTS) {			/* too often: nobody knows what they were from here on */
		s->part[PARTS - 1].seen = NONE;
		return;
	}
	if (W.now_seen < 0) {
		seen_t *to;

		for (int k = 0; k < PARTS; k++)
			used |= (k < s->parts ? 1u << s->part[k].seen : 0) | (k < W.was->parts ? 1u << W.was->part[k].seen : 0);
		W.now_seen = __builtin_ctz(~used);
		to = &W.seen[W.now_seen];
		memcpy(to->oam, __builtin_assume_aligned(sn.oam, 4), sizeof(to->oam));
		to->is_for = W.sprites_for;
	}
	s->part[s->parts].line = (uint8_t)line;
	s->part[s->parts++].seen = (uint8_t)W.now_seen;
}
/* In which columns are the sprites not what they were when this line was drawn in the last picture? */
static __attribute__((noinline)) void sprites_differ(void)
{
	int then = W.was->part[W.part].seen;
	uint32_t is_for = W.sprites_for;
	int all = then == NONE || (then != W.now_seen && W.seen[then].is_for != is_for);
	const uint8_t *was;

	W.cols_old = 0;
	memset(W.cols_new, all ? 255 : 0, sizeof(W.cols_new));
	if (all || then == W.now_seen)
		return;
	was = W.seen[then].oam;
	for (uint32_t i = 0; i < 512; i += 4) {
		uint32_t a, b, hi = sn.oam[512 + (i >> 4)] >> (i >> 1 & 6), old = was[512 + (i >> 4)] >> (i >> 1 & 6);
		const uint8_t *w = wide[is_for >> 5 & 7], *h = high[is_for >> 5 & 7];

		memcpy(&a, __builtin_assume_aligned(sn.oam + i, 4), 4);
		memcpy(&b, __builtin_assume_aligned(was + i, 4), 4);
		if (a == b && !((hi ^ old) & 3))
			continue;
		sprite_new(a, hi, w, h, is_for >> 8 & 1, (int)(is_for >> 16));
		sprite_new(b, old, w, h, is_for >> 8 & 1, (int)(is_for >> 16));
	}
}
static __attribute__((noinline)) void find_sprites(int end)
{
	static uint32_t changes[241];		/* how many more sprites a line has, and tiles * 65536.  0 between two calls */
	const uint8_t *wd = wide[R[1] >> 5], *hg = high[R[1] >> 5], *oam = sn.oam;
	uint32_t sum = 0, names = (R[1] & 7) << 9, more = ((R[1] >> 3 & 3) + 1) << 8;	/* where the tiles of the sprites are */
	int least = 4, small = R[0x33] >> 1 & 1;

	W.sprites_for = R[1] | (uint32_t)small << 8 | R[FIRST] << 9 | (uint32_t)end << 16;
	W.now_seen = -1;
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
/* ---------------------------------------------------------------- line by line: numbers of colours
 * THERE | priority << 13 | number, or 0: nothing here */

/* dots: what the second screen sees, and the main screen.  in: in which columns of 8 dots it has some of this priority */
typedef struct { const uint16_t *dots[2]; uint32_t in[2]; } numbers_t;
static numbers_t seen[8][4];		/* [line of the block][layer] */
/* The sprites: a block can have up to 8 such lines.  has: the columns of 8 dots in which there may be one of each priority */
static struct { const uint16_t *dots; uint32_t has[4]; } sprites_seen[8];
static struct { uint32_t y, hofs, vofs, gen, bent, mosaic, tiles, fine; numbers_t is; } same[4];	/* the last line of each layer, and what it was made from */
static uint16_t *a_line(void) { return behind(256 * 2); }

static __attribute__((noinline)) void number_sprites(int line, int row_of_block)	/* as ppu.c does it */
{
	uint16_t *o = a_line();
	uint32_t *has = sprites_seen[row_of_block].has;
	int l = line + row_of_block - 1, in = 0, tiles = 0;
	const sprite_t *list[32];
	const uint8_t *z = W.zone[(l + W.phase) >> 3];

	sprites_seen[row_of_block].dots = o;
	memset(o, 0, 512);
	has[0] = has[1] = has[2] = has[3] = 0;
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
			has[s->pri] |= x < 0 ? 1u : (x & 7 ? 3u : 1u) << (x >> 3);
			for (int p = x; w; w >>= 4, p++)
				if (w & 15 && p >= 0 && p < 256)
					o[p] = (uint16_t)(k | (w & 15));
		}
	}
}
/* same[layer] gets a line with these scroll values, if it has not got it yet.  Only mode 6, and a mosaic of 256 colours or of 512 dots, go this
 * way: see make_blocks() */
static __attribute__((noinline)) void number_bg(int layer, unsigned depth, int line, const uint16_t *scroll)
{
	uint32_t mode = R[5] & 7, hires = mode == 5 || mode == 6, mosaic = R[6] >> layer & 1, size = (R[6] >> 4) + 1;
	uint32_t w = hires || R[5] >> (4 + layer) & 1 ? 16 : 8, h = R[5] >> (4 + layer) & 1 ? 16 : 8;
	uint32_t y = mosaic ? from_line(line) : (uint32_t)line, hofs = scroll[2 * layer], vofs = scroll[1 + 2 * layer];
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t small = R[5] & 0x40 ? 16 : 8, is_direct = depth == 8 && R[0x30] & 1;
	uint32_t tiles = 0, fine = 0, *in = same[layer].is.in;
	uint32_t dot = 0;			/* of a mosaic: the next one that is seen */
	uint32_t bent = mode && !(mode & 1) ? scroll[4] | (uint32_t)scroll[5] << 16 : 0;	/* the third layer holds other scroll values */
	uint16_t *dots, *o;

	if (hires && R[0x33] & 1)		/* the two pictures show every other line */
		y = y * 2 + (mosaic ? 0u : (uint32_t)field);
	if (same[layer].y == y && same[layer].hofs == hofs && same[layer].vofs == vofs && same[layer].gen == W.layer_gen &&
	    same[layer].bent == bent && same[layer].mosaic == R[6]) {
		W.uses.tiles |= same[layer].tiles;
		W.uses.fine |= same[layer].fine;
		W.uses.maps = W.uses.rows = ~0u;
		return;				/* the same block of the mosaic */
	}
	same[layer].y = y;
	same[layer].hofs = hofs;
	same[layer].vofs = vofs;
	same[layer].gen = W.layer_gen;
	same[layer].bent = bent;
	same[layer].mosaic = R[6];
	if (mosaic)
		dots = behind((256 + 16) * 2);		/* the last block may go over the edge */
	else {
		dots = behind((16 + 512 + 16) * 2);
		memset(dots, 0, (16 + 512 + 16) * 2);
		dots += 16;
	}
	same[layer].is.dots[0] = same[layer].is.dots[1] = dots;
	in[0] = in[1] = 0;
	o = dots - (hofs & 7) * (1 + hires);
	for (uint32_t c = 0; c <= 32; c++) {
		uint32_t x = c * 8 + (hofs & ~7u), ay = y + vofs, e, row, k;

		if (mosaic && (dot >= c * 8 + 8 - (hofs & 7) || dot > 255))
			continue;		/* no block of the mosaic begins in this column */
		if (c && !(mode & 1)) {		/* 4 and 6: BG3 holds other scroll values for each column but the first */
			uint32_t bx = (c - 1) * 8 + (scroll[4] & ~7u), by = scroll[5], valid = 0x2000u << layer;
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
		if (!mosaic)
			in[e >> 13 & 1] |= (c < 32 ? 1u << c : 0) | (c && hofs & 7 ? 1u << (c - 1) : 0);
		k = e >> 10 & 7;
		k = THERE | (e & 0x2000) | (is_direct ? k << 8 : depth == 8 ? 0 : depth == 4 ? k << 4 : k * 4);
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
			} else {
				a = (depth == 2 ? W.t2 : W.t4)[t * 8 + (row & 7)];
				if (e & 0x4000)
					a = turned(a);
			}
			if (mosaic) {			/* only the first dot of each block is seen, and it is as wide as the block */
				uint32_t begin = dot, turn = depth == 8 && e & 0x4000 ? 7 : 0;

				for (uint32_t i = (dot - (c * 8 + part * 4 - (hofs & 7))) << hires; i < 8 && dot < 256; i += size << hires) {
					uint32_t v = depth == 8 ? ((i ^ turn) < 4 ? a : b) >> 8 * ((i ^ turn) & 3) & 255 : a >> 4 * i & 15;

					if (v)
						v |= k;
					if (size & 1)
						for (uint32_t n = size; n; n--)
							dots[dot++] = (uint16_t)v;
					else
						for (uint32_t n = size; n; n -= 2, dot += 2)
							*(uint32_t *)(void *)(dots + dot) = v * 0x10001u;
				}
				if (dot != begin && (a | b))
					in[e >> 13 & 1] |= ~0u << (begin >> 3) & ~0u >> (31 - ((dot > 256 ? 255 : dot - 1) >> 3));
				continue;
			}
			for (int i = 0; a; i++, a >>= 4)	/* never 256 colours: only mode 6 has layers of numbers without a mosaic */
				if (a & 15)
					o[i] = (uint16_t)(k | (a & 15));
		}
	}
	same[layer].tiles = tiles;
	same[layer].fine = fine;
	W.uses.tiles |= tiles;
	W.uses.fine |= fine;
	if (!mosaic) {				/* mode 6: a screen gets every other dot */
		uint16_t *left = a_line(), *right = a_line();

		same[layer].is.dots[0] = left;
		same[layer].is.dots[1] = right;
		for (uint32_t i = 0; i < 256; i++) {
			left[i] = dots[i * 2];
			right[i] = dots[i * 2 + 1];
		}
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
	uint32_t all = 0;

	for (uint32_t i = 0; i < 16; i++)
		all |= m7old[i];
	if (!all)
		return;
	for (uint32_t i = 0; i < 512; i++) {
		const uint8_t *v = sn.vram + i * 64;
		uint32_t has = 0, before = 0;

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
			if (pix != before)
				has |= 1u << (pix >> 4 & 15) | 1u << (pix >> 12 & 15) | 1u << (pix >> 20 & 15) | 1u << (pix >> 28);
			before = pix;
		}
		W.m7has[i] = (uint16_t)has;	/* colour 0 is none, so it does not matter that a tile may begin with it */
	}
	all = 0;
	for (uint32_t i = 0; i < 512; i++)
		all |= W.m7has[i];
	W.m7colours = (uint16_t)all;
}
typedef struct { int x, y, dx, dy; } turn_t;
static turn_t mode7_start(int y, const uint16_t *m, uint32_t select)
{
	int a = (int16_t)m[0], b = (int16_t)m[1], c = (int16_t)m[2], d = (int16_t)m[3];
	int cx = (int16_t)m[4], cy = (int16_t)m[5];
	int ox = cut13((int16_t)m[6] - cx), oy = cut13((int16_t)m[7] - cy);
	turn_t t = { 0, 0, a, c };

	if (select & 2)
		y ^= 255;
	t.x = no_fraction(a * ox) + no_fraction(b * oy) + no_fraction(b * y) + cx * 256;
	t.y = no_fraction(c * ox) + no_fraction(d * oy) + no_fraction(d * y) + cy * 256;
	if (select & 1) {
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
static void mode7_outside(uint16_t *o, turn_t t, const uint16_t *pal, int over, uint32_t select, int from, int to)
{
	uint32_t c = pal[0] * 0x10001u;

	for (; !(select & 0x40) && from < to; ) {	/* nothing: one colour, and often much of a picture */
		uint32_t *d = (uint32_t *)(void *)(o + from);

		if ((from & 3) || to - from < 4)
			o[from++] = (uint16_t)c;
		else {
			d[0] = d[1] = c;
			from += 4;
		}
	}
	for (int i = from; i < to; i++) {
		c = W.m7pix[((t.y + i * t.dy) >> 8 & 7) * 8 + ((t.x + i * t.dx) >> 8 & 7)];
		if (c || !over)
			o[i] = pal[c];
	}
}
/* The dots from..to-1.  over: dots 0 leave what is there; else pal[0] is drawn for them.  select: 211A */
static void mode7_draw(uint16_t *o, turn_t t, const uint16_t *pal, int over, uint32_t select, int from, int to)
{
	uint32_t k[6] = { (uint32_t)t.dx << 14, (uint32_t)t.dy << 14, adr(W.m7map), adr(W.m7pix), adr(pal), 0 };

	if (select & 0x80 && !mode7_inside(t)) {
		int first = from, end = to;

		mode7_span(t.x, t.dx, &from, &to);
		mode7_span(t.y, t.dy, &from, &to);
		if (from >= to)
			from = to = end;
		if (!over || select & 0x40) {
			mode7_outside(o, t, pal, over, select, first, from);
			mode7_outside(o, t, pal, over, select, to, end);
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
	uint16_t *o = a_line();
	turn_t t = mode7_start(R[6] & 1 ? (int)from_line(line) : line, W.own[0].m7, R[0x1a]);

	same[layer].gen = 0;
	same[layer].is.in[0] = ~0u;
	same[layer].is.in[1] = layer ? ~0u : 0;
	mode7_draw(o, t, W.numbers, 0, R[0x1a], 0, 256);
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
	same[layer].is.dots[0] = same[layer].is.dots[1] = o;
}

/* ---------------------------------------------------------------- one block: what there is to draw */

/* less than 3 columns of 8 dots without math are not worth a part of their own */
static uint32_t with_gaps(uint32_t need)
{
	uint32_t few = ~need;

	few &= few >> 1 & few >> 2;
	return ~(few | few << 1 | few << 2);
}

/* the order of what lies over each other: numbers as in screen_t */
static const uint8_t order_0[] = { 12, 8, 16, 13, 9, 17, 4, 0, 18, 5, 1, 19, END };
static const uint8_t order_1[] = { 8, 16, 9, 17, 4, 0, 18, 5, 1, 19, END };
static const uint8_t order_1h[] = { 8, 16, 17, 4, 0, 18, 5, 1, 19, 9, END };
static const uint8_t order_2[] = { 4, 16, 0, 17, 5, 18, 1, 19, END };

/* What the layers of a screen show in the lines of a block, from front to back; seen: only these columns count */
static void look(int sub, uint32_t on, uint32_t mode, int line, int rows, uint32_t seen)
{
	screen_t *s = &W.screen;

	visible(sub);
	s->some = s->covers = s->open = 0;
	s->seen = seen;
	s->high = mode == 1 && R[5] & 8;
	for (int r = 0; r < 8; r++)
		s->hidden[0][r] = s->hidden[1][r] = ~seen;
	for (int l = 0; l < 5; l++) {
		columns_t *bent;

		s->has[l] = 0;
		if (l < 4)
			s->uses[l] = s->spans[l] = 0;
		if (!(on >> l & 1))
			continue;
		if (l == 4 && !(W.numbered & 16)) {
			for (int pri = 0; pri < 4; pri++)
				s->some |= (uint32_t)(W.sorted_from[pri] != W.sorted_from[pri + 1]) << (16 + pri);
			s->has[4] = W.zone_has[0] | W.zone_has[1];
		} else if (l == 4) {
			for (int i = 0; i < rows * 4; i++) {
				uint32_t has = sprites_seen[i >> 2].has[i & 3];

				s->some |= (uint32_t)(has != 0) << (16 + (i & 3));
				s->has[4] |= has;
			}
		} else if (W.numbered >> l & 1 || mode == 7) {
			if (!(W.numbered >> l & 1) && l && !(W.m7colours >> 8))
				continue;		/* the second layer of mode 7 without a dot of priority 1: see mode7_t */
			s->some |= (W.numbered >> l & 1 ? 15u : 1u + (uint32_t)l) << 4 * l;
			s->has[l] = ~0u;
		} else if (W.blocks >> l & 1)
			look_blocks(l, depths[mode][l], line, rows, mode == 2 || mode == 4 ? columns_now() : NULL);
		else if (mode == 5)
			look_half(l, depths[mode][l], (uint32_t)line, (uint32_t)rows, sub);
		else if ((mode == 2 || mode == 4) && (bent = columns_now())->bent >> l & 1)
			look_bent(bent, l, depths[mode][l], line, rows);
		else
			look_at(l, depths[mode][l], line, rows);
	}
	for (int r = 0; r < rows; r++)
		s->open |= ~s->hidden[0][r];
}
#define ALL_SPRITES 64			/* of what takes part in the math: those of the first 4 palettes, too */
/* The sprites of a priority.  A block with sprites never crosses the border of a zone. */
static void put_sprites(int line, int rows, int pri, uint32_t with, uint32_t need, uint32_t *uses)
{
	uint32_t near = need | need >> 1;	/* where the left end of a tile is that lies in two columns */
	int y0 = line - 1;

	for (int j = W.sorted_from[pri]; j < W.sorted_from[pri + 1]; j++) {
		const sprite_t *s = &W.spr[W.sorted[j]];
		uint32_t math = with & 16 && (s->pal >= 4 || with & ALL_SPRITES), flip = (uint32_t)s->flip << 1;
		int y, end;

		if (s->y >= y0 + rows || s->y + s->h <= y0 || s->x + s->w <= 0)
			continue;
		if (!(need & ~0u << (s->x < 0 ? 0 : s->x >> 3) & ~0u >> (s->x + s->w > 256 ? 0 : 31 - ((s->x + s->w - 1) >> 3))))
			continue;
		W.beyond |= s->x < 0 || s->x + s->w > 256;
		y = s->y > y0 ? s->y : y0;
		end = s->y + s->h < y0 + rows ? s->y + s->h : y0 + rows;
		uses[math] |= 0x100u << s->pal;
		W.uses.colours_s |= 0x100u << s->pal;
		for (int n; y < end; y += n) {
			uint32_t in = (uint32_t)(y - s->y), from = in & 7, row, first, mask = 0, *cells = behind(s->w >> 1);

			n = 8 - (int)from;
			if (n > end - y)
				n = end - y;
			if (flip & C_VFLIP)		/* one that is higher than wide turns each half for itself */
				in ^= s->w - 1u;
			row = sprite_tile(s->tile, in, 0);
			W.uses.tiles_s |= 1u << (row >> 6);
			W.uses.fine_s |= 1u << (row >> 4 & 31);
			first = row & 15;
			row &= ~15u;
			for (int c = 0; c < s->w >> 3; c++) {
				int x = s->x + c * 8, state;
				uint32_t t;

				if (x <= -8 || x >= 256 || !(x < 0 ? need & 1 : (x & 7 ? near : need) >> (x >> 3) & 1))
					continue;
				t = row | ((first + (uint32_t)(flip & C_HFLIP ? (s->w >> 3) - 1 - c : c)) & 15);
				state = W.s4[t];
				if (state <= 0 && (state || (state = unpack(t, 4)) < 0))
					continue;
				cells[c] = t << 20 | (uint32_t)s->pal << 10 | flip | C_THERE;	/* there are no pairs for them */
				mask |= 1u << c;
			}
			if (mask)
				put_cells(cells, mask, 0, s->x, y - y0, n, (int)from, SPRITES | (math ? SECOND : 0), 4, uses);
		}
	}
}
/* Mode 7 in the lines of a block, which begins with this one.  cut: what a window leaves of each, or NULL.
 * Mode 7 can have a second layer: the same dots once more, with colour 1 to 127 and a priority, their highest bit.  With priority 0 it lies
 * right behind the first layer, which has the same dot there, so nobody sees it.  With priority 1 only the sprites with priority 1 lie
 * between the two.  So the first layer gets the colours of the second one for these dots (both), and they are drawn once more only in
 * the columns with such sprites (front).  That is right if both layers are on, with the same windows and the same math: see alike(). */
typedef struct { const cut_t **cut; uint8_t select, alone, both, front; int line; uint8_t of[8]; uint16_t own[8][8]; } mode7_t;
static int alike(uint32_t on, uint32_t on2)
{
	if (R[0x30] & 1 || (on & 2 && (R[0x31] >> 1 ^ R[0x31]) & 1))
		return 0;
	for (int sub = 0; sub < 2; sub++) {
		uint32_t is = sub ? on2 : on;

		if (!(is & 2))
			continue;
		visible(sub);
		if (!(is & 1) || W.cut_table[0] != W.cut_table[1])	/* the table says, too, which windows count */
			return 0;
	}
	return 1;
}
/* the columns with sprites that lie between the two: those of priority 1 */
static uint32_t between(int line, int rows)
{
	uint32_t in = 0;

	if (W.numbered & 16) {
		for (int r = 0; r < rows; r++)
			in |= sprites_seen[r].has[1];
		return in;
	}
	for (int j = W.sorted_from[1]; j < W.sorted_from[2]; j++) {
		const sprite_t *s = &W.spr[W.sorted[j]];

		if (s->y < line - 1 + rows && s->y + s->h > line - 1 && s->x + s->w > 0)
			in |= ~0u << (s->x < 0 ? 0 : s->x >> 3) & ~0u >> (s->x + s->w > 256 ? 0 : 31 - ((s->x + s->w - 1) >> 3));
	}
	return in;
}
/* a copy of a window that stays when the next block is planned; NULL: it does nothing */
static const cut_t *cut_to_stay(int slot, int row, uint32_t nothing)
{
	const cut_t *c = cut_of(slot, W.own_of[row]);
	cut_t *to;

	if ((nothing ? c->full : c->some) == nothing)
		return NULL;
	to = behind(sizeof(*to) + ((uintptr_t)W.high & 7));
	*to = *c;
	return to;
}
/* the piece for the dots of one priority in a line that was made from numbers of colours, in the columns of has.  rows: so many lines
 * look like it */
static void put_numbers(const uint16_t *dots, uint32_t has, int row, int rows, int pri, int last, int slot, int look)
{
	uint32_t left = 0;

	if (W.cut_table[slot] != 15) {
		const cut_t *c = cut_of(slot, W.own_of[row]);

		has &= c->some;
		if (has & ~c->full) {			/* what is left of each of these columns, 4 bits for a dot */
			uint32_t *some = behind(32 * 4);

			for (uint32_t m = has; m; m &= m - 1) {
				int i = __builtin_ctz(m);

				some[i] = c->full >> i & 1 ? ~0u : dots_of(c, i * 8);
			}
			left = adr(some);
		}
	}
	if (!has)
		return;
	put(dots, has, last, 0, row, rows, 0, look, left);
	((piece_t *)(void *)W.low)[-1].pri = (uint8_t)pri;
}
/* the pieces of the screen that was looked at, from back to front; with: the layers with colour math; need: only these columns are of
 * interest */
static void put_all(plan_t *p, int sub, uint32_t mode, int line, int rows, uint32_t with, uint32_t need)
{
	const screen_t *s = &W.screen;
	const uint8_t *o = mode == 0 ? order_0 : mode == 1 ? s->high ? order_1h : order_1 : order_2;
	uint8_t *first = W.low;		/* without those that a layer hides */
	uint32_t some = s->some, columns, *uses = p->uses[sub];

	uses[0] = uses[1] = 0;
	p->from[sub] = adr(first);
	p->open[sub] = W.whole7 && some & 1 ? 0 : s->open & need;	/* mode 7 draws it with its own dots */
	for (int l = 0; l < 5; l++) {
		if (!(s->has[l] & need))
			some &= ~(15u << 4 * l);
		else if (l < 4) {
			uses[with >> l & 1] |= s->uses[l];
			W.uses.colours |= s->uses[l];
		}
	}
	for (; some && *o != END; o++) {
		int l = *o >> 2, pri = *o & 3, set = with >> l & 1 ? SECOND : 0;

		if (s->covers >> *o & 1)		/* what is behind such a layer is not seen */
			W.low = first;
		if (!(some >> *o & 1))
			continue;
		if (W.numbered >> l & 1) {
			uint32_t is_direct = l == 0 && depths[mode][0] == 8 && R[0x30] & 1;

			uses[set != 0] |= l == 4 ? 0xff00 : is_direct ? 0 : 0xffff;
			if (l == 4)
				uses[0] |= 0xff00;
			W.uses.colours |= 0xffff;
			for (int r = 0, k; r < rows; r += k) {
				k = 1;
				while (l < 4 && r + k < rows && seen[r + k][l].dots[!sub] == seen[r][l].dots[!sub] &&
				       (W.cut_table[l] == 15 || W.own[W.own_of[r + k]].win == W.own[W.own_of[r]].win))
					k++;
				put_numbers(l == 4 ? sprites_seen[r].dots : seen[r][l].dots[!sub], need & (l == 4 ? sprites_seen[r].has[pri] : seen[r][l].in[pri]), r, k, pri,
					l == 4 && !(with & ALL_SPRITES) ? 2 : (int)is_direct, l, NUMBERS | set);
			}
		} else if (l == 4)
			put_sprites(line, rows, pri, with, need, uses);
		else if (mode == 7 && (columns = l ? need & between(line, rows) : need) != 0) {
			mode7_t *m = behind(offsetof(mode7_t, own) + (size_t)W.owns * 16 + ((uintptr_t)W.high & 7));
			uint32_t colours = R[0x30] & 1 ? 0 : W.m7colours;

			memcpy(m->of, W.own_of, 8);
			for (int i = 0; i < W.owns; i++)
				memcpy(m->own[i], W.own[i].m7, 16);
			m->cut = NULL;
			if (W.cut_table[0] != 15) {
				m->cut = behind(8 * sizeof(*m->cut));
				for (int r = 0; r < rows; r++)
					m->cut[r] = cut_to_stay(0, r, ~0u);
			}
			m->line = line;
			m->select = (uint8_t)R[0x1a];
			m->alone = (uint8_t)W.whole7;
			m->both = !(W.numbered & 2) && s->has[1];
			m->front = (uint8_t)l;
			colours |= m->both ? colours >> 8 : 0;
			uses[set != 0] |= colours;
			W.uses.colours |= colours;
			put(m, columns, R[0x30] & 1, 0, 0, rows, 0, MODE7 | set, 0);
		} else if (mode != 7) {
			int look = set | (mode != 5 && !(W.blocks >> l & 1) ? look_of(l, depths[mode][l]) : depths[mode][l] == 2 ? HALF2 : HALF4);

			for (const strip_t *t = s->strip[l], *end = t + s->strips[l]; t < end; t++) {
				uint32_t tiles = t->tiles[pri] & (t->left ? need | need << 1 : need);
				int last = t->last >> pri & 1 && need >> 31;

				if (tiles || last)
					put_cells(t->cells, tiles, last, -t->left, t->at, t->rows, t->from, look, l, &uses[set != 0]);
			}
			for (const piece_t *t = W.spans[l & 1], *end = t + s->spans[l]; t < end; t++) {	/* there can be hundreds in a picture */
				uint32_t tiles = t->mask;

				if (t->pri != pri || (need != ~0u && !(tiles &= (t->x & 7 ? need | need << 1 : need) >> ((t->x + 7) >> 3))))
					continue;
				put(t->what, tiles, 0, t->x, t->at, t->rows, t->from, look, ~0u);
			}
		}
	}
	p->end[sub] = adr(W.low);
}

/* where the lines go.  With interlace each line has a row from this picture and one from the picture before */
static uint16_t *rows_of(int line, int rows, int is_wide)
{
	int laced = R[0x33] & 1, f = laced ? field : 0, size = is_wide ? 512 : 256;
	uint16_t *to = is_wide ? W.wide[f][line - 1] : W.picture[f][line - 1];

	if (W.usual && line <= 224) {
		if (laced | is_wide) {
			memset(W.doubled, 0, sizeof(W.doubled));
			W.usual = 0;
		} else if (line - 1 + rows <= 224)
			return to;
	}
	for (int r = 0; r < rows; r++) {
		int row = (line - 1 + r) * 2;
		uint16_t *t = to + r * size;
		const uint16_t *is = (const uint16_t *)((uintptr_t)t | (uintptr_t)is_wide);

		W.newest[line - 1 + r] = (uint16_t)(row + f);
		W.doubled[line - 1 + r] = 0;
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
static void draw_all(void);
static void keep(int line, int n, int copies);
/* With a mosaic on all layers and without sprites the lines of a block of the mosaic are the same */
static int same_lines(int line, int most)
{
	uint32_t mode = R[5] & 7, on = (R[0x2c] | R[0x2d]) & layers[mode];
	int n = 1, sprites = (R[0x2c] | R[0x2d]) & 16;

	/* in mode 7 the bit of the first layer says it for both */
	if (R[6] < 16 || !on || (mode == 7 ? ~R[6] & 1 : on & ~R[6]) || (sprites && W.crowd[line - 1]))
		return 1;
	while (n < most && !(sprites && W.crowd[line - 1 + n]) && W.is->mark[line + n] == W.is->mark[line] && from_line(line + n) == from_line(line))
		n++;
	return n;
}
/* Does one of these layers move between the first line of the block and line r? */
static uint32_t moves(int r, uint32_t of)
{
	const uint16_t *a = W.own[0].scroll, *b = W.own[W.own_of[r]].scroll;
	uint32_t is = 0;

	for (; a != b && of; of >>= 1, a += 2, b += 2)
		if (of & 1)
			is |= (uint32_t)((a[0] ^ b[0]) | (a[1] ^ b[1]));
	return is;
}
/* The same for layers whose columns have offsets: may line r not be in one block with the first one?  See look_bent(). */
static uint32_t bent_moves(int r, uint32_t bent)
{
	const uint16_t *a = W.own[0].scroll, *b = W.own[W.own_of[r]].scroll;
	uint32_t is = (uint32_t)((a[4] ^ b[4]) | (a[5] ^ b[5]));

	for (int l = 0; l < 2; l++)
		if (bent >> l & 1)
			is |= (uint32_t)(((a[2 * l] ^ b[2 * l]) & ~7) | (a[2 * l + 1] ^ b[2 * l + 1]));
	return is;
}
/* So many of the n lines of a block can be drawn at once if layers are drawn from numbers: mostly all, because each line has numbers of its
 * own, or those of the line before.  In mode 7 they all have those of the first one: with a mosaic, as long as it does not turn.  All other
 * things can change from line to line: often there are windows with text in front, and sprites. */
static int lines_of_numbers(int line, int n, uint32_t mode)
{
	int r = 1;

	if ((mode == 7 && !(R[6] & 1)) || same_lines(line, n) > 1)	/* or one line, and copies of it */
		return 1;
	while (r < n && (mode != 7 || (from_line(line + r) == from_line(line) && !memcmp(W.own[0].m7, W.own[W.own_of[r]].m7, sizeof(W.own[0].m7)))))
		r++;
	return r;
}
/* What does not go the usual way: mosaic, mode 7, 512 dots, columns with an offset.  n: so many lines the block could have, on: what is
 * on one of the screens.  Gives back how many it has, and says which layers are drawn from numbers of colours. */
static __attribute__((noinline)) int plan_seldom(int line, int n, uint32_t mode, uint32_t here, uint32_t on, uint32_t on2, uint32_t hires)
{
	int z = (line - 1 + W.phase) >> 3;

	if (mode == 6)
		W.numbered |= here & 15;
	if (R[6] & 15 && !(R[6] < 16 && from_line(line) == (uint32_t)line && mode != 5)) {	/* 1 dot is 2 of mode 5 */
		W.blocks = R[6] & (on | on2) & (mode < 3 ? 15 : mode < 5 ? 2 : 0);
		W.blocks_twice = on & on2;
		W.blocks_made = 0;
		W.numbered |= R[6] & 15 & ~W.blocks;
	}
	if (mode == 7 && (W.numbered & 3 || !alike(on, on2)))
		W.numbered |= here & 2;
	W.numbered &= on | on2;
	if (hires || mode == 2 || mode == 4) {		/* see columns_now() and look_half() */
		uint32_t bent = hires ? 0 : columns_now()->bent & (on | on2);
		int same = 1;

		while (same < n && !(hires ? moves(same, mode == 5 ? 3 : 7) : bent_moves(same, bent)))
			same++;
		n = same;
	}
	if (mode == 7) {
		W.uses.tiles = 0xffff;
		W.uses.fine = ~0u;
		mode7_memory();
		if ((on | on2) & 1 && !(W.numbered & 1)) {
			W.whole7 = !(W.numbered & (2 | 16));
			for (int i = 0; W.whole7 && (on | on2) & 16 && i < W.nzone[z]; i++)
				W.whole7 = W.spr[W.zone[z][i]].pri != 0;
			for (int sub = 0; !W.whole7 && sub < 2; sub++) {	/* a window cuts only what lies over one colour */
				uint32_t full;

				visible(sub);
				cut_columns(0, 0, n, &full);
				if ((sub ? on2 : on) & 1 && full != ~0u)
					W.numbered |= 1 | (here & (on | on2) & 2);
			}
		}
	}
	if (W.numbered || W.blocks || hires || mode == 2 || mode == 4)	/* these always draw whole lines */
		W.cols = ~0u;
	if (W.numbered) {
		if (W.numbered & 15)
			n = lines_of_numbers(line, n, mode);
		for (int r = 0; r < n; r++)
			for (int l = 0; l < 4; l++)
				if (W.numbered >> l & 1) {
					if (mode != 7)
						number_bg(l, depths[mode][l], line + r, W.own[W.own_of[r]].scroll);
					else if (!r)
						number_mode7(l, line);
					seen[r][l] = same[l].is;
				}
		for (int r = 0; W.numbered & 16 && r < n; r++)
			number_sprites(line, r);
	}
	return n;
}
/* A plan for the columns of p in which only the colour behind all takes part in the math: q, which may be p itself.  What is on the
 * second screen is drawn with that colour in its own, and the main screen over it.  The pieces are to follow. */
static void plan_behind(plan_t *q, const plan_t *p, int n, uint32_t columns)
{
	uint32_t back = 0;

	if (q != p)
		*q = *p;
	W.low = (uint8_t *)(q + 1);
	q->columns = columns;
	for (int r = 0; r < n; r++) {
		back |= q->of[r].back;
		q->of[r].back = (uint16_t)math15(p->of[r].back, p->of[r].fixed, 0, 0);
		q->of[r].fixed = W.own[W.own_of[r]].back;		/* what is added to the dots of the second screen */
	}
	q->how = PLAINLY;
	q->with = back || q->op & 0x40 ? 31 | ALL_SPRITES : 0;
	q->op &= 0x40;
	q->cgw = q->need = q->alone = 0;
	q->two = 1;
	q->cuts = NULL;
}
/* Plans the block that begins with this line, and gives back how many lines it has */
static __attribute__((noinline)) int plan(int line, int most)
{
	uint32_t mode = R[5] & 7, here = layers[mode] | 16 | (mode == 7 && R[0x33] & 0x40 ? 2 : 0);
	uint32_t on = R[0x2c] & here, on2 = R[0x2d] & here, cgw = R[0x30], op = R[0x31];
	uint32_t hires = mode == 5 || mode == 6 || R[0x33] & 8, fixed = 0, half = op >> 6 & 1 & ~(cgw >> 1), need = 0, columns;
	uint32_t with, two, inside, off, off_all, black, black_some, black_all, over = 0;
	int n = most, y = line - 1, z = (y + W.phase) >> 3, to_zone = 8 - ((y + W.phase) & 7), copies;
	plan_t *p, *q = NULL;

	if (W.high - W.low < RESERVE || W.n_new > TILES - 4 * 32 * 16)	/* so many can 4 layers need in make_blocks() */
		draw_all();
	W.numbered = W.blocks = 0;
	W.whole7 = W.beyond = 0;
	W.uses = (kept_t){ 0, 0, 0, 0, 0, 0, 0, 0 };
	if ((on | on2) & 16) {
		uint32_t any = W.nzone[z];

		if (n > to_zone && (any || W.nzone[z < ZONES - 1 ? z + 1 : z]))
			n = to_zone;
		if (W.any_oddly) {			/* a block has only such lines or none */
			int odd = W.oddly[y] && W.crowd[y], i = 1;

			while (i < n && (W.oddly[y + i] && W.crowd[y + i]) == odd)
				i++;
			n = i;
			if (odd) {
				W.numbered = 16;
				W.uses.colours_s = CROWDED;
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
	if (!((on | on2) & 16)) {
		int whole_row = 8 - (int)((W.own[0].scroll[1] + (uint32_t)line) & 7);

		if (n > whole_row)
			n = whole_row;
	}
	if (hires || mode == 2 || mode > 3 || R[6] & 15 || W.numbered)
		n = plan_seldom(line, n, mode, here, on, on2, hires);
	columns = W.cols;

	p = (plan_t *)(void *)W.low;
	W.low = (uint8_t *)(p + 1);
	copies = n == 1 ? same_lines(line, most) - 1 : 0;
	p->to = rows_of(line, n + copies, hires != 0);
	p->copies = (uint8_t)copies;
	p->line = (uint8_t)line;
	p->rows = (uint8_t)n;
	p->bright = R[0] & 15;
	p->op = (uint8_t)op;
	p->cgw = (uint8_t)cgw;
	p->uses[1][0] = p->uses[1][1] = 0;
	for (int r = 0; r < n; r++) {
		const own_t *o = W.own + W.own_of[r];

		p->of[r].back = o->back;
		p->of[r].fixed = o->fixed;
		fixed |= o->fixed;
	}

	/* What the math does, and where: 2130 says it for the dots inside of a window and for those outside. */
	with = op & 63 & (on | 32);
	two = cgw & 2 && on2;
	if (!two && !fixed && !half)		/* the fixed colour in place of a missing dot is not halved */
		with = 0;			/* adding nothing */
	inside = cgw & 0xf0 ? table_of(R[0x25] >> 4, R[0x2b] >> 2 & 3) : 0;
	off = (cgw & 0x10 ? ~inside & 15 : 0) | (cgw & 0x20 ? inside : 0);
	black = (cgw & 0x40 ? ~inside & 15 : 0) | (cgw & 0x80 ? inside : 0);
	cut_for(5, off, R[0x25] >> 4);
	cut_for(6, black, R[0x25] >> 4);
	off_all = black_all = black_some = 0;
	if (off && with) {
		off = cut_columns(5, 0, n, &off_all);		/* now the columns */
		if (off_all == ~0u)
			with = off = 0;
	} else
		off = 0;
	if (black)
		black_some = cut_columns(6, 0, n, &black_all);
	/* Many games have black edges.  Without math nothing has to be drawn there */
	W.blank = with || hires || black_all == ~0u ? 0 : black_all;
	black_some &= ~W.blank;
	p->blank = W.blank & columns;
	columns &= ~W.blank;

	look(0, on, mode, line, n, columns);
	/* Where does the math change something?  Often there is nothing that takes part in it, or nothing on the second screen */
	if (with & 32)
		need = W.screen.open;
	for (int l = 0; l < 4; l++)
		if (with >> l & 1)
			need |= W.screen.has[l];
	if (with & 16)
		need |= W.numbered & 16 ? W.screen.has[4] : W.zone_has[1] & W.screen.has[4];
	need &= columns & ~off_all;
	if (!need)
		with = 0;
	/* Where nothing of the main screen takes part in the math but the colour behind all, nothing has to be mixed: see plan_behind().
	 * Games that shine a landscape on a sky of a single colour have much of that. */
	if (two && with & 32 && !hires && !off && !black_some && !(op & 0x80)) {
		uint32_t all = 0;

		over = need;
		for (int l = 0; l < 5; l++) {
			if ((mode == 7 ? on : on & with) >> l & 1)
				over &= ~(l == 4 && !(W.numbered & 16) ? W.zone_has[1] & W.screen.has[4] : W.screen.has[l]);
			all |= W.screen.has[l];
		}
		over = ~with_gaps(~over);
		if (need & ~over)		/* both ways in a block are worth it only where the main screen shows nothing at all */
			over = ~with_gaps(~(over & ~all));
		/* the first of two plans is drawn to its end, with all colours that come in between, before the other one begins */
		if (over != columns && (W.recoloured || copies))
			over = 0;
		need &= ~over;
	}
	if (!over || over != columns)			/* columns: 0 if all that is new lies in the black edges */
		put_all(p, 0, mode, line, n, with, columns & ~over);
	p->from[1] = p->end[1] = p->end[0];
	if (over) {
		q = over == columns ? p : (plan_t *)(void *)W.low;
		plan_behind(q, p, n, over);
		put_all(q, 0, mode, line, n, 0, over);
	}
	if (hires || (two && with)) {
		const uint32_t *has = W.screen.has;

		look(1, on2, mode, line, n, hires ? ~0u : need | over);
		if (q != p)
			put_all(p, 1, mode, line, n, 0, hires ? ~0u : need);
		if (q) {
			put_all(q, 1, mode, line, n, q->with, over);
			q->open[0] &= q->open[1];
		}
		if (!hires) {
			uint32_t there = need & (has[0] | has[1] | has[2] | has[3] | has[4]);

			two = there != 0;
			if (!fixed)
				need = there;
			if (!need)
				with = 0;
		}
	}
	if (q != p) {
		if (!with)
			off = 0;
		p->with = (uint8_t)with;
		p->need = with ? need : 0;
		p->two = hires || (two && with);
		p->alone = W.whole7 && on & 1 && !W.beyond && W.cols == ~0u;
		p->cuts = NULL;
		p->how = hires ? WIDE : with && (two || off || black_some) ? BOTH_SCREENS : black_all == ~0u ? BLACK : PLAINLY;
		if (off || (black_some && p->how != BLACK)) {
			p->cuts = behind(2 * 8 * sizeof(*p->cuts) + ((uintptr_t)W.high & 7));
			for (int r = 0; r < n; r++) {
				p->cuts[r] = off ? cut_to_stay(5, r, 0) : NULL;
				p->cuts[8 + r] = black_some ? cut_to_stay(6, r, 0) : NULL;
			}
		}
		p->columns = columns & ~over;
		if (q)
			p->next = adr(q);
	}
	(q ? q : p)->next = adr(W.low);
	keep(line, n, copies);
	return n + copies;
}
/* ---------------------------------------------------------------- and drawing it */

#define BOTH(c) ((c) | (c) << 16)
static uint32_t dim_for;
/* What the loops want to know: dots in a row; 0 a + b, 1 half of it, 2 a - b, 3 half of it, 4 only a; the tables for the brightness,
 * or 0 if it is full; how many rows.  They are PITCH apart in the buffers and 256 in the picture. */
typedef struct { uint32_t n, op, dim, rows; } mix_t;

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
	const uint16_t *d = k->dim ? at(uint16_t, k->dim) : NULL;
	uint32_t minus = k->op >> 1, half = k->op & 1;

	for (uint32_t r = 0; r < k->rows; r++, main += PITCH, second += PITCH, to += 256) {
		const uint32_t *x = (const uint32_t *)(const void *)main, *y = (const uint32_t *)(const void *)second;
		uint32_t *t = (uint32_t *)(void *)to;

		for (uint32_t i = 0; i < k->n; i += 2, y++) {
			uint32_t p = *x++, f = k->op == 4 ? 0 : p >> 5 & BOTH(1u), q, h, s;

			if (f) {
				q = *y;
				h = half ? q >> 5 & BOTH(1u) : 0;
				h = (h << 16) - h;			/* FFFF where it is halved */
				f = (f << 16) - f;
				s = (sum(p, q, minus, 1) & h) | (sum(p, q, minus, 0) & ~h);
				p = (s & f) | (p & ~f);
			}
			*t++ = with_brightness(p, d);
		}
	}
}
#else
extern void mix_dots(const uint16_t *main, const uint16_t *second, uint16_t *to, const mix_t *k);
#endif
#ifdef GATE
#define BRIGHTEST 0			/* there the full brightness is another one */
#else
#define BRIGHTEST (W.bright == 15)
#endif
/* the first of these columns, and how many follow each other there; they are taken out */
static int first_run(uint32_t *columns, uint32_t *n)
{
	uint32_t c = *columns, from = (uint32_t)__builtin_ctz(c), others = ~(c >> from);

	*n = others ? (uint32_t)__builtin_ctz(others) : 32;
	*columns = from + *n < 32 ? c & ~0u << (from + *n) : 0;
	return (int)from;
}
/* need: those of the columns in which something is mixed; the others only get their brightness */
static void mix_screens(const uint16_t *main, const uint16_t *second, uint16_t *to, uint32_t columns, int rows, uint32_t op, uint32_t need)
{
	mix_t k = { 0, 0, BRIGHTEST ? 0 : adr(W.dim), (uint32_t)rows };

	if (k.dim && dim_for != W.bright + 1u) {
		dim_for = W.bright + 1u;
		need_set(PLAIN, 0, 0, 0);
		for (uint32_t i = 0; i < 1024; i++)
			W.dim[i] = W.steps[PLAIN][0][i >> 5] | W.steps[PLAIN][1][i & 31];
		memcpy(W.dim + 1024, W.steps[PLAIN][2], 64);
	}
	while (columns) {
		uint32_t mixed = need >> __builtin_ctz(columns) & 1, part = columns & (mixed ? need : ~need);
		int from = first_run(&part, &k.n), end = from + (int)k.n;

		columns &= end < 32 ? ~0u << end : 0;
		k.n *= 8;
		k.op = mixed ? op : 4;
		mix_dots(main + from * 8, second + from * 8, to + from * 8, &k);
	}
}

static uint32_t math16(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)	/* with colours as they are mixed */
{
	uint32_t r = math15((a & 31) | (a >> 1 & 0x7fe0), (b & 31) | (b >> 1 & 0x7fe0), minus, half);

	return (r & 31) | (r & 0x7fe0) << 1;
}
/* 512 dots: the second screen shows its dots left of those of the main screen, and is treated like the main dot before */
static void mix_wide(uint16_t *to, const uint16_t *main, const uint16_t *second, const plan_t *p, int row)
{
	uint32_t minus = p->op >> 7, two = p->cgw & 2, fix = to_mix(p->of[row].fixed);
	uint32_t did = 0, black = 0, halved = 0, fixed = 0, before = 0, off_dots = 0, black_dots = 0;

	for (int x = 0; x < 256; x++, off_dots >>= 4, black_dots >>= 4) {
		uint32_t c = black ? 0 : second[x] & 0xffdfu, front = second[x] & MARK;

		if (!(x & 7) && p->cuts) {
			off_dots = p->cuts[row] ? dots_of(p->cuts[row], x) : 0;
			black_dots = p->cuts[8 + row] ? dots_of(p->cuts[8 + row], x) : 0;
		}
		to[x * 2] = (uint16_t)(did ? math16(c, fixed ? fix : before, minus, halved) : c);
		before = main[x] & 0xffdfu;
		black = black_dots & 1;
		did = main[x] >> 5 & ~off_dots & 1;
		fixed = !two || !front;
		halved = p->op & 0x40 && !black && !(two && !front);
		c = black ? 0 : before;
		to[x * 2 + 1] = (uint16_t)(did ? math16(c, fixed ? fix : second[x] & 0xffdfu, minus, halved) : c);
	}
}

/* the same where nothing is mixed and all colours are finished */
static void side_by_side(uint16_t *to, const uint16_t *main, const uint16_t *second)
{
	const uint32_t *m = (const uint32_t *)(const void *)main, *s = (const uint32_t *)(const void *)second;

	for (uint32_t *t = (uint32_t *)(void *)to, *end = t + 256; t != end; t += 2) {
		uint32_t a = *s++, b = *m++;

		t[0] = (a & 0xffff) | b << 16;
		t[1] = a >> 16 | (b & 0xffff0000);
	}
}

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
/* the colour behind all in these columns */
static void fill_columns(uint16_t *to, const uint16_t *c, int rows, uint32_t columns)
{
	if (columns == ~0u)				/* the edges, too: so rows of one colour are one piece */
		for (int r = 0, n; r < rows; r += n) {
			for (n = 1; r + n < rows && c[r + n] == c[r]; )
				n++;
			fill(to + r * PITCH - EDGE, n * PITCH, c[r]);
		}
	else while (columns) {
		uint32_t n;
		int from = first_run(&columns, &n) * 8;

		for (int r = 0; r < rows; r++)
			fill(to + r * PITCH + from, (int)n * 8, c[r]);
	}
}
static void black_columns(uint16_t *to, int rows, uint32_t columns)	/* of the picture */
{
	while (columns) {
		uint32_t n;
		int x = first_run(&columns, &n) * 8;

		for (int r = 0; r < rows; r++)
			fill(to + r * 256 + x, (int)n * 8, 0);
	}
}
static void copy_columns(uint16_t *to, const uint16_t *from, int rows, uint32_t columns)	/* into the picture */
{
	while (columns) {
		uint32_t n;
		int x = first_run(&columns, &n) * 8;

		for (int r = 0; r < rows; r++)
			copy_dots(to + r * 256 + x, from + r * PITCH + x, (int)n * 8);
	}
}
/* The dots of a line that c has: of two of them only the bits keep stay */
static void wipe(uint16_t *line, const cut_t *c, uint32_t columns, uint32_t keep)
{
	for (uint32_t m = c ? c->some & columns : 0; m; m &= m - 1) {
		int i = __builtin_ctz(m);
		uint32_t dots = c->full >> i & 1 ? ~0u : dots_of(c, i * 8), *d = (uint32_t *)(void *)line + i * 4;

		for (int k = 0; k < 4; k++, dots >>= 8)
			d[k] &= keep | ~((dots & 1) * 0xffff | (dots >> 4 & 1) * 0xffff0000);
	}
}

/* the dots of the second layer of mode 7 with priority 1, where sprites can lie behind them */
static void draw_front(uint16_t *to, turn_t t, const uint16_t *pal, uint32_t select, uint32_t mask, const cut_t *cut)
{
	uint16_t dots[256] __attribute__((aligned(4)));		/* it is written by words */

	for (uint32_t c = mask, n; c; ) {
		int x = first_run(&c, &n) * 8, end = x + (int)n * 8;

		mode7_draw(dots, t, W.numbers, 0, select, x, end);
		for (uint32_t left = ~0u; x < end; x++, left >>= 4) {
			if (cut && !(x & 7))
				left = dots_of(cut, x);
			if ((dots[x] & 255) > 128 && (!cut || left & 1))
				to[x] = pal[dots[x] & 127];
		}
	}
}

/* what is not a row of cells: a line of numbers of colours, or mode 7.  set: the colours for what takes no part in the math,
 * and for this one */
static __attribute__((noinline)) void draw_other(const piece_t *p, uint16_t *to, int pitch, int from, int rows, int plain, int set, const uint16_t *back)
{
	if ((p->look & KIND) == NUMBERS) {
		const uint16_t *f = p->what, *pal = W.set[plain].pal, *pal2 = W.set[set].pal;

		if (p->last == 1)
			need_direct(set, 1);
		if (p->last != 2)
			pal = pal2 = p->last ? W.set[set].direct : pal2;
		uint32_t which = 4u | p->pri, last = 1, both = 0, there = 0;	/* 1 is no pair of dots */
		const uint16_t *end_of = to + (rows - 1) * pitch + 256;		/* of the last line */

		for (uint32_t m = p->mask; m; m &= m - 1) {
			int x = __builtin_ctz(m) * 8, end = x + 8;
			uint32_t left = p->dots ? at(uint32_t, p->dots)[x >> 3] : ~0u;

			if (left == ~0u && rows == 1) {		/* mostly.  The same as below */
				const uint32_t *four = (const uint32_t *)(const void *)(f + x);
				uint32_t *t = (uint32_t *)(void *)(to + x);

				for (; x < end && (*four == last || (*four & 0xffff) == *four >> 16); x += 2, four++, t++) {
					if (*four != last) {
						uint32_t c = *four & 0xffff;

						last = *four;
						there = c >> 13 == which;
						both = there ? ((c & 0xc0) == 0xc0 ? pal2 : pal)[c & 0x7ff] * 0x10001u : 0;
					}
					if (there)
						*t = both;
				}
			}
			for (; x < end; x += 2, left >>= 8) {	/* most of these layers have a mosaic: the next two dots are the same again */
				uint32_t two = *(const uint32_t *)(const void *)(f + x), c = two & 0xffff;

				if (two != last && c == two >> 16) {
					last = two;
					there = c >> 13 == which;
					both = there ? ((c & 0xc0) == 0xc0 ? pal2 : pal)[c & 0x7ff] * 0x10001u : 0;
				}
				if (two == last && (left & 0x11) == 0x11) {
					for (uint16_t *t = to + x; there && t < end_of; t += pitch)
						*(uint32_t *)(void *)t = both;
					continue;
				}
				for (int i = 0; i < 2; i++, c = two >> 16)
					if (c >> 13 == which && left >> 4 * i & 1) {
						uint16_t dot = ((c & 0xc0) == 0xc0 ? pal2 : pal)[c & 0x7ff];

						for (uint16_t *t = to + x + i; t < end_of; t += pitch)
							*t = dot;
					}
			}
		}
	} else {
		const mode7_t *m = p->what;
		uint16_t *pal = p->last ? W.set[set].direct : W.set[set].pal, was;

		if (p->last)
			need_direct(set, 0);
		if (m->front) {
			for (int r = from; r < from + rows; r++, to += pitch)
				draw_front(to, mode7_start(m->line + r, m->own[m->of[r]], m->select), pal, m->select, p->mask, m->cut ? m->cut[r] : NULL);
			return;
		}
		if (m->both) {
			memcpy(W.for_both, pal, 129 * 2);
			memcpy(W.for_both + 129, pal + 1, 127 * 2);
			pal = W.for_both;
		}
		was = pal[0];
		for (int r = from; r < from + rows; r++, to += pitch) {
			turn_t t = mode7_start(m->line + r, m->own[m->of[r]], m->select);

			pal[0] = back[r - from];		/* no tile uses this one */
			for (uint32_t c = with_gaps(p->mask), n; c; ) {
				int x = first_run(&c, &n) * 8;

				mode7_draw(to, t, pal, !m->alone, m->select, x, x + (int)n * 8);
			}
			for (int x = 0; m->cut && m->cut[r] && x < 256; x += 8) {
				uint32_t gone = ~dots_of(m->cut[r], x);

				for (int i = 0; gone; i++, gone >>= 4)
					if (gone & 1)
						to[x + i] = pal[0];
			}
		}
		pal[0] = was;
	}
}
/* these rows of the pieces p..end-1, at `to' */
static void draw_pieces(const piece_t *p, const piece_t *end, uint16_t *to, int pitch, int at, int rows, int plain, int math, const uint16_t *back)
{
	lines_t k = { at, rows, { W.look[plain], W.look[math] }, (uint32_t)pitch * 2 };

	while ((p = draw_tiles(p, end, to, &k)) != end) {
		int from = p->at < at ? at : p->at, n = (p->at + p->rows > at + rows ? at + rows : p->at + p->rows) - from;
		int set = p->look & SECOND ? math : plain, kind = p->look & KIND;
		uint16_t *d = to + (from - at) * pitch;

		if (n > 0 && kind >= LOOKS)
			draw_other(p, d, pitch, from, n, plain, set, back + (from - at));
		else if (n > 0) {
			if (kind == DIRECT)
				need_direct(set, 1);
			draw_cells8(p->what, p->mask, n, d + p->x, p->from + from - p->at, &W.look[set][kind], p->dots, p->last);
		}
		p++;
	}
}
/* the changes of colours that come before a line */
static void colours_until(uint32_t line)
{
	for (; W.applied < W.waiting && W.waits[W.applied] >> 24 <= line; W.applied++)
		new_in_sets(W.waits[W.applied] >> 16 & 255, W.waits[W.applied] & 0x7fff);
}
static __attribute__((noinline)) void draw(const plan_t *p)
{
	const piece_t *first = at(piece_t, p->from[0]), *last = at(piece_t, p->end[0]), *first2 = at(piece_t, p->from[1]), *last2 = at(piece_t, p->end[1]);
	uint32_t minus = p->op >> 7, half = p->op >> 6 & 1, columns = p->columns, uses, uses1, need = 0;

	W.bright = p->bright;
	uses = p->uses[0][0] | p->uses[0][1] | p->uses[1][0] | p->uses[1][1];
	uses = (uses | uses >> 16 | uses >> 24) & 0xffff;		/* a bit for 16 colours, or too many */
	if (p->with)
		need = with_gaps(p->need) & columns;
	for (int at = 0, rows; at < p->rows; at += rows) {
		uint16_t *main = W.lines + EDGE, *sub = main + MIXED * PITCH, *to = p->to + at * 256, *b = W.behind[0], *b2 = W.behind[1];

		colours_until((uint32_t)(p->line + at));
		rows = p->rows - at;
		if (p->how >= BOTH_SCREENS && rows > MIXED)
			rows = MIXED;
		if (p->how == PLAINLY && p->with & 31)		/* the colours are made for one fixed colour */
			for (int r = 1; r < rows; r++)
				if (p->of[at + r].fixed != p->of[at].fixed)
					rows = r;
		for (uint32_t i = W.applied; i < W.waiting; i++) {	/* and a new one may come */
			int l = (int)(W.waits[i] >> 24) - p->line - at;

			if (l >= rows)
				break;
			if (uses >> (W.waits[i] >> 20 & 15) & 1)
				rows = l;
		}
		if (p->how == BLACK) {
			memset(b, 0, sizeof(W.behind[0]));
			fill_columns(main, b, rows, columns);
			copy_columns(to, main, rows, columns);
			continue;
		}
		if (p->how == PLAINLY || (p->how == WIDE && !p->with && !p->cuts)) {
			uint32_t f = p->of[at].fixed, h = half & ~((uint32_t)p->cgw >> 1);

			need_set(PLAIN, 0, 0, 0);
			uses1 = p->uses[0][1] | p->uses[1][1];
			need_colours(PLAIN, p->uses[0][0] | p->uses[1][0] | (p->with ? 0 : uses1));
			if (p->with) {
				need_set(MATH, f, minus, h);
				need_colours(MATH, uses1);
			}
			for (int r = 0; r < rows; r++) {
				uint32_t c = p->of[at + r].back, f1 = p->of[at + r].fixed;

				if (r && c == p->of[at + r - 1].back && f1 == p->of[at + r - 1].fixed)
					b[r] = b[r - 1];	/* mostly */
				else
					b[r] = finish(p->with & 32 ? math15(c, f1, minus, h) : c);
			}
			if (p->alone && !p->cuts && p->how != WIDE) {	/* mode 7 draws all dots, and what is over it are sprites */
				draw_pieces(first, last, to, 256, at, rows, PLAIN, p->with ? MATH : PLAIN, b);
				black_columns(to, rows, p->blank);
				continue;
			}
			fill_columns(main, b, rows, p->open[0]);
			if (p->how == WIDE) {
				fill_columns(sub, b, rows, p->open[1]);
				draw_pieces(first, last, main, PITCH, at, rows, PLAIN, PLAIN, b);
				draw_pieces(first2, last2, sub, PITCH, at, rows, PLAIN, PLAIN, b);
				for (int r = 0; r < rows; r++)
					side_by_side(p->to + (at + r) * 512, main + r * PITCH, sub + r * PITCH);
				continue;
			}
			if (p->two)
				draw_pieces(first2, last2, main, PITCH, at, rows, PLAIN, p->with ? MATH : PLAIN, b);
			draw_pieces(first, last, main, PITCH, at, rows, PLAIN, p->with ? MATH : PLAIN, b);
			for (int r = 0; r < rows && p->cuts; r++)
				wipe(main + r * PITCH, p->cuts[8 + at + r], columns, 0);
			copy_columns(to, main, rows, columns);
			black_columns(to, rows, p->blank);
			continue;
		}
		need_colours(WITHOUT, p->uses[0][0]);
		need_colours(WITH, p->uses[0][1]);
		half = p->how == WIDE || p->op & 0x40 ? WITH : WITHOUT;
		need_colours((int)half, p->uses[1][0] | p->uses[1][1]);
		for (int r = 0; r < rows; r++) {
			b[r] = (uint16_t)(to_mix(p->of[at + r].back) | (p->with & 32 ? MARK : 0));
			b2[r] = (uint16_t)(p->how == WIDE ? to_mix(p->of[at + r].back) :
				to_mix(p->of[at + r].fixed) | (p->cgw & 2 || !(p->op & 0x40) ? 0 : MARK));
		}
		fill_columns(main, b, rows, p->open[0]);
		draw_pieces(first, last, main, PITCH, at, rows, WITHOUT, WITH, b);
		fill_columns(sub, b2, rows, p->two ? p->open[1] : p->need);
		if (p->two)
			draw_pieces(first2, last2, sub, PITCH, at, rows, (int)half, (int)half, b2);
		if (p->how == WIDE) {
			for (int r = 0; r < rows; r++) {
				static uint32_t room[256];
				uint16_t *both = (uint16_t *)(void *)room;

				mix_wide(both, main + r * PITCH, sub + r * PITCH, p, at + r);
				mix_screens(both, both, p->to + (at + r) * 512, ~0u, 1, 4, 0);
				mix_screens(both + 256, both + 256, p->to + (at + r) * 512 + 256, ~0u, 1, 4, 0);
			}
			continue;
		}
		for (int r = 0; r < rows && p->cuts; r++) {
			wipe(main + r * PITCH, p->cuts[at + r], need, ~BOTH(MARK));
			wipe(main + r * PITCH, p->cuts[8 + at + r], columns, BOTH(MARK));
			wipe(sub + r * PITCH, p->cuts[8 + at + r], need, ~BOTH(MARK));	/* black is not halved */
		}
		mix_screens(main, sub, to, columns, rows, p->op >> 6, need);
	}
	for (int r = 1; r <= p->copies; r++)
		memcpy(p->to + r * (p->how == WIDE ? 512 : 256), p->to, p->how == WIDE ? 1024 : 512);
}
/* all blocks that were planned */
static __attribute__((noinline)) void draw_all(void)
{
	const uint8_t *p = W.room;

	/* The program ran, and its data lie where W.lines was in the cache.  A store does not bring a line back, only a load does:
	 * without this the first layers of the first block go to the slow memory, and come back from there.  Mode 7 often does not need it */
	if (p != W.low && !((const plan_t *)(const void *)p)->alone)
		for (const volatile uint16_t *l = W.lines, *end = l + 8 * PITCH; l < end; l += 32) {
			(void)l[0]; (void)l[8]; (void)l[16]; (void)l[24];
		}
	for (; p != W.low; p = at(uint8_t, ((const plan_t *)(const void *)p)->next))
		draw((const plan_t *)(const void *)p);
	colours_until(255);
	W.applied = W.waiting = 0;
	W.low = W.room;
	W.high = W.room + ROOM;
	W.n_new = 0;
	W.turn++;
	for (int l = 0; l < 4; l++)			/* what lay in there is gone */
		same[l].gen = 0;
}
/* ---------------------------------------------------------------- what changes */

static void colours_differ(uint32_t i, int one)
{
	uint32_t n = W.others[i >> 4] = (uint8_t)(W.others[i >> 4] + one), bit = 1u << (i >> 4);

	W.other_colours = n ? W.other_colours | bit : W.other_colours & ~bit;
}
static void differs(uint32_t i, int does)
{
	W.other[i >> 5] = (W.other[i >> 5] & ~(1u << (i & 31))) | (uint32_t)does << (i & 31);
}
/* where what counts of a register lies behind sn.reg; 255: nothing that is seen */
#define PLACE(m) (uint8_t)(offsetof(snes_t, m) - offsetof(snes_t, reg))
static const uint8_t place[VALUES] = {
	0x00, 0x01, 255, 255, 255, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, PLACE(scroll[0]), PLACE(scroll[1]), PLACE(scroll[2]),
	PLACE(scroll[3]), PLACE(scroll[4]), PLACE(scroll[5]), PLACE(scroll[6]), PLACE(scroll[7]), 255, 255, 255, 255, 255, 0x1a,
	PLACE(m7[0]), PLACE(m7[1]), PLACE(m7[2]), PLACE(m7[3]), PLACE(m7[4]), PLACE(m7[5]), 255, 255, 0x23, 0x24, 0x25, 0x26, 0x27,
	0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, PLACE(fixed), 0x33, PLACE(m7[6]), PLACE(m7[7]), 255
};
#undef PLACE
static uint32_t value(unsigned i)	/* what counts of a register now */
{
	uint32_t at = place[i];

	if (at < 64)
		return sn.reg[at];
	if (at != 255)
		return *(const uint16_t *)(const void *)(sn.reg + at);
	return i == FIRST && sn.reg[0x03] & 0x80 ? sn.oam_addr >> 2 & 127u : 0;
}
/* an entry of the list comes into force at this line */
static void change(uint32_t i, uint32_t v, int line)
{
	uint32_t old;

	if (i >= COLOUR) {
		i -= COLOUR;
		old = W.cg[i];
		W.cg[i] = (uint16_t)v;
		if (i) {
			colours_differ(i, (v != W.was->cg[i]) - (old != W.was->cg[i]));
			W.waits[W.waiting++] = (uint32_t)line << 24 | i << 16 | v;	/* blocks before this line are not drawn yet */
		} else {			/* the colour behind all; no tile uses it */
			W.own_old = 1;
			differs(VALUES, v != W.was->cg[0]);
		}
		return;
	}
	W.own_old = 1;
	old = R[i];
	R[i] = v;
	differs(i, v != W.was->regs[i]);
	if (i == 0x05 || (i >= 0x23 && i <= 0x25) || (i >= 0x2c && i <= 0x31))
		W.matters_old = 1;
	if (i == 0x01 || i == FIRST || (i == 0x33 && (old ^ v) & 2))
		painter_sprites = 1;
	if (i == 0x05 || (i >= 0x07 && i <= 0x0c) || (i == 0x30 && (old ^ v) & 1))
		W.layer_gen = ++W.gen;
}
static void change_own(own_t *w, uint32_t i, uint32_t v)
{
	if (i < SCROLL + 8)
		w->scroll[i - SCROLL] = (uint16_t)v;
	else if (i < MATRIX + 6)
		w->m7[i - MATRIX] = (uint16_t)v;
	else if (i < WINDOW + 4)
		w->win = (w->win & ~(255u << (i - WINDOW) * 8)) | v << (i - WINDOW) * 8;
	else if (i == FIXED)
		w->fixed = (uint16_t)v;
	else if (i < COLOUR)
		w->m7[6 + i - SCROLL7] = (uint16_t)v;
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
	painter_waits = painter_sees = plain_line = 0;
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
		change(i, v, 0);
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
/* Takes over what changed in the picture memory, before lines are drawn */
static __attribute__((noinline)) void memory_is_new(void)
{
	uint32_t parts = 0;
	int again = W.passed | blind;	/* some blocks of this picture were drawn before this: that counts for the next picture */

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
	if (!parts)
		return;
	W.parts_new |= parts;
	if (again)
		W.parts_next |= parts;
	W.layer_gen = ++W.gen;
}
static void begin(unsigned v)		/* line v is the first that waits */
{
	int within = v != 1;

	if (W.waiting)				/* of a picture that somebody threw away */
		draw_all();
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
		W.is->parts = W.part = 0;
		W.part_new = 1;
		if (!blind) {
			W.turn_from[1] = W.turn_from[0];
			W.turn_from[0] = W.turn;
			W.parts_new = W.parts_next;
			memcpy(W.rows_new, W.rows_next, sizeof(W.rows_new));
			memset(W.rows_next, 0, sizeof(W.rows_next));
			W.parts_next = 0;
		}
	}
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
static void find_own(int l, int n)
{
	own_t *w = W.own;
	const uint16_t *mark = W.is->mark;
	const uint32_t *log = W.is->log;
	uint32_t next = done;

	W.recoloured = 0;
	if (!W.own_old && next == mark[l + n - 1]) {	/* mostly */
		if (W.owns > 1) {
			W.owns = 1;
			memset(W.own_of, 0, sizeof(W.own_of));
		}
		return;
	}
	W.own_old = 0;
	memset(W.own_of, 0, sizeof(W.own_of));
	w->win = R[WINDOW] | R[WINDOW + 1] << 8 | R[WINDOW + 2] << 16 | R[WINDOW + 3] << 24;
	for (int i = 0; i < 8; i++)
		w->scroll[i] = (uint16_t)R[SCROLL + i];
	if ((R[5] & 7) == 7) {
		for (int i = 0; i < 6; i++)
			w->m7[i] = (uint16_t)R[MATRIX + i];
		w->m7[6] = (uint16_t)R[SCROLL7];
		w->m7[7] = (uint16_t)R[SCROLL7 + 1];
	}
	w->back = W.cg[0];
	w->fixed = (uint16_t)R[FIXED];
	for (int r = 1; r < n; r++) {
		int same_as = 1;

		for (; next < mark[l + r]; next++) {
			uint32_t i = log[next] >> 16;

			if (i > COLOUR)
				W.recoloured = 1;
			if (i > COLOUR || (i < COLOUR && !(W.varies[i >> 5] >> (i & 31) & 1)))
				continue;
			if (same_as) {
				w[1] = w[0];
				w++;
				same_as = 0;
			}
			change_own(w, i, log[next] & 0xffff);
		}
		W.own_of[r] = (uint8_t)(w - W.own);
	}
	W.owns = (int)(w - W.own) + 1;
}
/* which registers count for a picture with these layers, windows and this math */
static __attribute__((noinline)) void find_matters(void)
{
#define BIT(i) (1u << ((i) & 31))
	uint32_t mode = R[5] & 7, on = (R[0x2c] | R[0x2d]) & layers[mode] & 15, selects = 0;
	uint32_t ends0 = BIT(0x00) | BIT(0x05) | BIT(0x06), varies0 = 0, varies1 = BIT(VALUES);
	uint32_t ends1 = BIT(0x2c) | BIT(0x2d) | BIT(0x2e) | BIT(0x2f) | BIT(0x30) | BIT(0x31) | BIT(0x33);

	W.matters_old = 0;
	if (mode == 7) {
		ends0 |= BIT(0x1a);
		varies0 |= 31u * BIT(MATRIX);
		varies1 |= BIT(MATRIX + 5) | 3u * BIT(SCROLL7);
	} else {
		if (mode && !(mode & 1))	/* the third holds the scroll values of the others */
			on |= 4;
		for (unsigned l = 0; l < 4; l++)
			if (on >> l & 1) {
				ends0 |= BIT(0x07 + l) | BIT(0x0b + (l >> 1));
				varies0 |= 3u * BIT(SCROLL + 2 * l);
			}
	}
	for (unsigned l = 0; l < 6; l++) {		/* 5: of the math */
		uint32_t select = R[0x23 + (l >> 1)] >> (l & 1) * 4 & 15;

		if (!(l < 5 ? ((R[0x2c] & R[0x2e]) | (R[0x2d] & R[0x2f])) >> l & 1 : R[0x30] & 0xf0))
			continue;
		ends1 |= BIT(0x23 + (l >> 1));
		selects |= select;
		if ((select & 10) == 10)
			ends1 |= BIT(0x2a + (l >> 2));
	}
	if (selects & 2)
		varies1 |= 3u * BIT(WINDOW);
	if (selects & 8)
		varies1 |= 3u * BIT(WINDOW + 2);
	if (R[0x31] & 63 && (R[0x30] & 0x30) != 0x30)
		varies1 |= BIT(FIXED);
	W.matters[0] = ends0 | varies0;
	W.matters[1] = ends1 | varies1;
	W.varies[0] = varies0;
	W.varies[1] = varies1;
	W.ends[0] = ends0 | BIT(0x01);			/* those of the sprites always end a block */
	W.ends[1] = ends1 | BIT(FIRST);
#undef BIT
}
/* the next change on the list, from i on, that a block with these colours can show */
static uint32_t that_counts(const uint32_t *log, uint32_t i, uint32_t end, uint32_t colours)
{
	for (; i < end; i++) {
		uint32_t v = log[i] >> 16;

		if (v > COLOUR ? colours >> ((v - COLOUR) >> 4) & 1 : v == COLOUR || W.matters[v >> 5] >> (v & 31) & 1)
			break;
	}
	return i;
}
/* Did the same happen between the lines of this block in both pictures?  A program often moves windows line by line for a
 * layer that does not look at them, or for colours that nothing mixes: that is not asked. */
static __attribute__((noinline)) int same_changes(int line, int n, uint32_t colours)
{
	const story_t *is = W.is, *was = W.was;
	uint32_t i = is->mark[line], i0 = was->mark[line];

	for (int r = 1; r < n; r++)
		for (;; i++, i0++) {
			uint32_t end = is->mark[line + r], end0 = was->mark[line + r];

			i = that_counts(is->log, i, end, colours);
			i0 = that_counts(was->log, i0, end0, colours);
			if (i == end && i0 == end0)
				break;
			if (i == end || i0 == end0 || is->log[i] != was->log[i0])
				return 0;
		}
	return 1;
}
/* Is the block that began with this line in the last picture still what is wanted?  Often nothing moves in a part of the
 * picture.  All that a block depends on is asked: the picture memory where it was read, the registers and colours at its first
 * line and what happens to them until its last one, the sprites.  Gives back how many lines it has, or 0.  W.cols: the columns
 * that have to be drawn, because sprites are not the same there. */
static int as_before(int line, int most)
{
	story_t *is = W.is, *was = W.was;
	const kept_t *k = &W.kept_of[line];
	uint32_t from = is->mark[line], from0 = was->mark[line];
	int n = W.kept[line], y = line - 1;
	uint32_t columns = 0, mode = R[5] & 7;

	if (!n || n > most || is_new(k->tiles, k->fine) || map_is_new(k->maps, k->rows))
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
	if ((W.other[0] & W.matters[0]) | (W.other[1] & W.matters[1]) | (W.other_colours & k->colours))
		return 0;
	if ((is->mark[line + n - 1] != from || was->mark[line + n - 1] != from0) && !same_changes(line, n, k->colours | k->colours_s))
		return 0;
	if ((R[0x2c] | R[0x2d]) & 16) {
		for (; W.part + 1 < was->parts && was->part[W.part + 1].line <= line; W.part++)
			W.cols_old = 1;
		if (W.cols_old)
			sprites_differ();
		columns = W.cols_new[y >> 3] | W.cols_new[(y + n - 1) >> 3];
		if (W.other_colours & k->colours_s || is_new(k->tiles_s, k->fine_s))
			for (int z = (y + W.phase) >> 3; z <= (y + n - 1 + W.phase) >> 3; z++) {
				sort_zone(z);
				columns |= W.zone_has[0] | W.zone_has[1];
			}
	}
	W.cols = columns;
	/* A small one would stay small.  Where there were too many sprites, one can come or go because of another one in other
	 * columns.  Modes 2 and 4 to 6 draw whole lines */
	return columns && (n < MIXED || k->colours_s & CROWDED || mode == 2 || (mode >= 4 && mode < 7)) ? 0 : n;
}
/* the lines of a block are planned: may it stay in the next picture? */
static void keep(int line, int n, int copies)
{
	uint32_t c = W.uses.colours;
	kept_t *k = &W.kept_of[line], was = *k;

	memset(W.kept + line, 0, (size_t)(n + copies));
	if (!W.whole || mosaics || R[0x33] & 3 || line - 1 + n > 224)
		return;
	W.kept[line] = (uint8_t)n;
	*k = W.uses;
	k->colours = (c & 0xffff) | (c >> 16 & 255) | c >> 24;
	if (W.cols == ~0u)
		return;
	k->tiles |= was.tiles;			/* the other columns are as they were */
	k->fine |= was.fine;
	k->maps |= was.maps;
	k->rows |= was.rows;
	k->colours |= was.colours;
	k->tiles_s |= was.tiles_s;
	k->fine_s |= was.fine_s;
	k->colours_s |= was.colours_s;
}
void ppu_finish(void)			/* draws the lines that wait */
{
	const uint16_t *mark;
	const uint32_t *log;
	int now;				/* what is on the list comes into force line by line, up to the block that is looked at */

	if (!painter_waits)
		return;
	painter_waits = painter_sees = plain_line = 0;
	memory_is_new();
	mark = W.is->mark;
	log = W.is->log;
	while (marked < last_line)
		W.is->mark[++marked] = (uint16_t)logged;
	W.whole = !nowhere && first_line == W.upto;
	if (W.whole && !blind)
		W.upto = last_line + 1;
	else if (!blind)
		memset(W.kept, 0, sizeof(W.kept));
	now = first_line;
	for (int l = first_line, n; l <= last_line; l += n) {
		uint32_t next;
		int most = last_line - l < 8 ? last_line - l + 1 : 8;

		for (; now <= l; now++)
			for (; done < mark[now]; done++)
				change(log[done] >> 16, log[done] & 0xffff, now);
		if (W.matters_old)
			find_matters();
		next = done;
		for (n = 1; n < most; n++) {	/* lines that differ in their own values and in colours only */
			for (; next < mark[l + n]; next++) {
				uint32_t i = log[next] >> 16;

				if (i < VALUES && W.ends[i >> 5] >> (i & 31) & 1)
					break;
			}
			if (next < mark[l + n])
				break;
		}
		if (R[0] & 0x80) {
			for (int i = l; !blind && i < l + n; i++) {
				if (W.kept[i] == DARK && !(R[0x33] & 1))
					continue;
				memset(rows_of(i, 1, 0), 0, 512);
				W.kept[i] = !(R[0x33] & 1) && i <= 224 ? DARK : 0;
			}
			continue;
		}
		if (painter_sprites || l + n - 1 > W.sprites_to)
			find_sprites(l + n - 1 > 224 || R[0x33] & 4 ? 239 : 224);
		for (int i = l; W.any_over && i < l + n; i++)
			sn.obj_over |= W.over[i - 1];
		if (blind)
			continue;
		most = n;
		W.passed = 1;
		if (W.part_new | (W.now_seen < 0))
			note_sprites(l);
		n = W.whole && !mosaics ? as_before(l, most) : 0;
		if (n && !W.cols)
			continue;
		if (n)
			most = n;
		else
			W.cols = ~0u;
		find_own(l, most);
		n = plan(l, most);
	}
	for (; now <= last_line + 1; now++)		/* and those behind the last line */
		for (; done < (now <= last_line ? mark[now] : logged); done++)
			change(log[done] >> 16, log[done] & 0xffff, now);
	draw_all();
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
	if (!(sn.reg[0x00] & 0x80)) {
		painter_sees = 1;
		if ((mode == 5 || mode == 6 || sn.reg[0x33] & 8) && !is_blind)
			snes_wide = 1;
	}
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
	plain_line = painter_waits && !blind && sn.mosaic_size == 1 && sn.reg[0x06] < 16;
}
/* The same if only registers changed that are no more than a value: that comes in hundreds of lines, each time between two pieces of the
 * program, and so all of this code comes from the slow memory each time. */
static __attribute__((noinline)) void values_are_new(unsigned v)
{
	const uint32_t others0 = 1u << 0x00 | 1u << 0x04 | 1u << 0x05 | 1u << 0x06, others1 = 1u << 0x13;
	uint32_t t = painter_touched[1], first = 32, n = logged;
	story_t *s = W.is;

	if ((painter_touched[0] & others0) | (t & others1) | (n >= LOG - 64)) {
		line_is_new(v);
		return;
	}
	while (marked < last_line)
		s->mark[++marked] = (uint16_t)n;
	last_line = (int)v;
	sn.mosaic_from = (uint16_t)v;
	for (;;) {
		for (; t; t &= t - 1) {
			uint32_t r = first + (uint32_t)__builtin_ctz(t), at, w;

			do {
				if ((at = place[r]) == 255)
					break;
				w = at < 64 ? sn.reg[at] : *(const uint16_t *)(const void *)(sn.reg + at);
				if (w != W.now[r]) {
					W.now[r] = w;
					s->log[n++] = r << 16 | w;
				}
				r += SCROLL7 - SCROLL;		/* mode 7 has its own */
			} while (r - SCROLL7 < 2);
		}
		if (!first)
			break;
		first = 0;
		t = painter_touched[0];
	}
	painter_touched[0] = painter_touched[1] = 0;
	logged = n;
}
void ppu_line(void)			/* small and without a stack frame, because it comes between two lines of the program */
{
	unsigned v = sn.v;

	if ((v - 1 - (unsigned)last_line) | snes_blind | !plain_line) {
		line_is_new(v);
		return;
	}
	if (painter_touched[0] | painter_touched[1]) {
		values_are_new(v);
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
	if (!laced) {			/* often it is there already, or most of it: a line with 256 dots does not change in each picture */
		const uint16_t *is = snes_wide ? W.wide[0][0] : W.picture[0][0];

		if (W.usual)			/* then rows_of() did not say what is new, and 512 dots are only behind line 224 */
			memset(W.doubled, 0, sizeof(W.doubled));
		for (; y < rows; y++) {
			const uint16_t *w = W.where[W.newest[y]];

			if (w == (const uint16_t *)((uintptr_t)(is + y * (snes_wide ? 512 : 256)) | snes_wide))
				continue;
			if (!snes_wide || w != W.picture[0][y] || W.where[y * 2] != W.where[y * 2 + 1])
				break;			/* somebody else may need what lies in wide[0] */
			if (!W.doubled[y])
				for (uint32_t x = 0, *t = (uint32_t *)(void *)W.wide[0][y]; x < 256; x++)
					t[x] = w[x] * 0x10001u;
			W.doubled[y] = 1;
		}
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
	for (int k = 0; k < SETS; k++) {
		const set_t *s = &W.set[k];
		look_t *l = W.look[k];

		for (int i = TWO; i < FOUR; i++)	/* mode 0 has 8 palettes for each layer */
			l[i] = (look_t){ adr(W.t2), adr(s->pair2[i * 8]), adr(s->two + i * 128) };
		l[FOUR] = (look_t){ adr(W.t4), adr(s->pair), adr(s->pal) };
		l[SPRITES] = (look_t){ adr(W.t4), adr(s->pair), adr(s->pal + 128) };
		l[EIGHT] = (look_t){ adr(W.t8), 0, adr(s->pal) };
		l[DIRECT] = (look_t){ adr(W.t8), 0, adr(s->direct) };
		l[HALF2] = (look_t){ adr(W.new_tiles), l[TWO].pairs, l[TWO].pal };
		l[HALF4] = (look_t){ adr(W.new_tiles), l[FOUR].pairs, l[FOUR].pal };
	}
	W.low = W.room;
	W.high = W.room + ROOM;
	W.gen = W.layer_gen = 1;
	W.turn_from[0] = W.turn_from[1] = 1;
	W.turn = 2;
	W.is = &W.story[0];
	W.was = &W.story[1];
	W.matters_old = 1;
	return 1;
}
