/* SPDX-License-Identifier: MIT
 *
 * lines.h: what lines.c, the fast picture chip without drawing, tells painter.c, which draws and knows nothing of time.
 *
 * lines.c goes through the picture with the processor.  Lines that are over and that nobody disturbed are noted as runs: so many
 * lines one below the other that were made with the same registers, banks and colours, and whose address moves on by itself
 * from line to line.  Most pictures are one to three runs.  Before anything changes that a noted line still needs and that
 * a run does not hold itself (name tables, patterns in RAM, OAM), and when the picture is over, lines.c calls painter_draw().
 *
 * A line in which a program changed something that shows while it was drawn is either split into parts from dot to dot (from, to),
 * or drawn by the simple engine of ppu.c at once; then it is a run of the kind DRAWN, and the painter leaves it as it is.
 *
 * No source of an emulator was read for it.
 */
#ifndef LINES_H
#define LINES_H
#include "nes.h"

/* Only these lines of nes_picture are ever shown (libretro.c): the painter may leave the others out */
enum { SHOWN_FIRST = 8, SHOWN_END = 232 };

enum { RUN_TILES,		/* as it is described below */
	RUN_CELLS,		/* the same, but pattern and colours of each tile are in cells: boards with WATCH_TILES and WATCH_ALL */
	RUN_COLOUR,		/* rendering was off: all dots have the colour number in backdrop */
	RUN_DRAWN };		/* lines.c has drawn these lines itself, with nes_rgb[] */

typedef struct {
	const uint8_t *pattern;		/* the 16 bytes of the tile as tiles_of() gives them */
	uint8_t colours;		/* 0-3 */
	uint8_t spare[3];
} cell_t;

typedef struct {
	uint8_t first, end;		/* lines first to end - 1 */
	uint8_t kind;
	uint8_t fine;			/* x: 0-7 */
	uint16_t v;			/* where line first begins: bits 0-4 column, 5-9 row, 10-11 map, 12-14 line in the tile (facts/ppu.md 8).
					 * The dot 0 of the line is dot fine of this tile.  The next line of the run begins with the row below:
					 * 8.3; the column and bit 10 are the same in all lines of a run */
	uint8_t ctrl, mask;		/* 2000, 2001: bit 4 of ctrl is the table of the background; in mask those bits that counted */
	uint8_t banks;			/* lines_banks[banks]: for the background */
	uint8_t colours;		/* lines_colours[colours] */
	uint8_t sprite_ctrl;		/* bits 3 and 5 of 2000 as the sprites of these lines were fetched with, which is in the line before */
	uint8_t sprite_banks;
	uint8_t sprites;		/* 0: none were fetched for these lines, whatever mask says */
	uint8_t backdrop;		/* RUN_COLOUR: 0-63 */
	uint8_t from, to;		/* dots from to 255 - to: a whole line has 0 and 0.  The parts of one line stand one behind the other */
	const cell_t *cells;		/* RUN_CELLS: 33 (34 if fine is not 0) tiles from the left.  All lines of the run are in one row of tiles */
	const uint8_t *(*sprite_pattern)(unsigned sprite);	/* NULL, or who knows the pattern of a sprite: boards with WATCH_TILES */
} run_t;
enum { RUNS = 250 };
extern run_t lines_runs[RUNS];
extern unsigned lines_n;		/* the painter sets it to 0 when it has drawn them */

/* The eight pieces of 1 KiB of patterns at 0000-1FFF and the four maps, as they were: addresses in our memory, not biased.  A
 * pattern is where tiles_of() says */
typedef struct { const uint8_t *chr[8]; const uint8_t *map[4]; } banks_t;
typedef struct { uint8_t pal[32]; } colours_t;
enum { BANK_SETS = 64, COLOUR_SETS = 32 };
extern banks_t lines_banks[BANK_SETS];
extern colours_t lines_colours[COLOUR_SETS];

/* lines.c sets it to 1 when a byte changes that a map can show: nes.vram, exram of the MMC5, and chr_ram where a board uses it as a
 * map.  painter_draw() sets it to 0.  (Other addresses in map[] need nothing: the painter sees them) */
extern uint8_t lines_maps_written;

/* ---------------------------------------------------------------- painter.c */

/* Draws all runs into nes_picture, background and sprites of these lines (sprites from nes.ppu.oam, the first eight of a line),
 * as colours of the screen.  Nothing if nes_blind is set; the runs are gone all the same */
void painter_draw(void);
void painter_loaded(void);		/* another game, a reset or a state: nothing that it remembers is right */

/* Patterns with both planes of a line together: 16 bits for the 8 dots of a line, the order is the painter's choice.  A tile takes 16
 * bytes as in the cartridge, so the one at p has its dots at tiles_of(p).  For ROM all of them are made when the game is
 * loaded; for RAM each time a byte changes: */
const uint8_t *tiles_of(const uint8_t *p);	/* p: in cart.chr or cart.chr_ram */
void tiles_changed(const uint8_t *p);		/* this byte of cart.chr_ram has another value now (behind painter_draw(), if noted lines need it) */

#endif
