/* SPDX-License-Identifier: MIT
 *
 * test/painter_plain.c: a painter that draws the runs of lines.h by their definition, dot by dot, and remembers nothing.  It is the
 * yardstick for what lines.c notes, and it can stand in the place of painter.c in a whole core.
 *
 * Only the lines that are shown are drawn.  With -DPLAIN_CHECKS it also stops the program if a run is not as lines.h says.
 *
 * No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lines.h"

uint8_t lines_maps_written;
#ifdef NES_PITCH					/* the picture that libretro.c hands out */
static uint16_t shown[240][NES_PITCH / 2];
const uint16_t *nes_shown = shown[SHOWN_FIRST];
#endif

static unsigned number;					/* the run that is looked at */
static void wish(bool right, const char *what)
{
#ifdef PLAIN_CHECKS
	if (!right) {
		fprintf(stderr, "painter_plain: run %u: %s\n", number, what);
		for (unsigned i = number > 3 ? number - 3 : 0; i < lines_n && i < number + 3; i++) {
			const run_t *r = &lines_runs[i];

			fprintf(stderr, "%3u: lines %d-%d dots %d-%d kind %d v %04x fine %d ctrl %02x mask %02x banks %d colours %d\n", i,
				r->first, r->end - 1, r->from, 255 - r->to, r->kind, r->v, r->fine, r->ctrl, r->mask, r->banks, r->colours);
		}
		abort();
	}
#else
	(void)right, (void)what, (void)number;
#endif
}

static uint16_t row_below(uint16_t v)			/* facts/ppu.md 8.3 */
{
	unsigned fine = v >> 12 & 7, row = v >> 5 & 31;

	if (fine < 7)
		return (uint16_t)(v + 0x1000);
	if (row == 29)
		v ^= 0x800, row = 0;
	else
		row = (row + 1) & 31;
	return (uint16_t)((v & 0xc1f) | row << 5);
}

static const uint8_t *in_cartridge(const uint8_t *p)
{
	wish((cart.chr && p >= cart.chr && p + 8 < cart.chr + cart.chr_size) ||
		(cart.chr_ram && p >= cart.chr_ram && p + 8 < cart.chr_ram + cart.chr_ram_size), "patterns from elsewhere");
	return p;
}

/* The number of the dot and, in bits 2 and 3, of its colours; 0 is clear */
static unsigned background(const run_t *r, uint16_t v, int x)
{
	int at = x + r->fine, tile = at >> 3, bit = 7 - (at & 7);
	const banks_t *b = &lines_banks[r->banks];
	const uint8_t *p, *map;
	unsigned colours, dot;

	if (r->kind == RUN_CELLS) {
		p = r->cells[tile].pattern + (v >> 12);
		colours = r->cells[tile].colours;
	} else {
		unsigned column = (v & 31) + (unsigned)tile, a;

		v = (uint16_t)(((v & ~0x1f) ^ (column & 32) << 5) | (column & 31));
		map = b->map[v >> 10 & 3];
		wish(map != NULL, "no map");
		a = (r->ctrl & 0x10u) << 8 | (unsigned)map[v & 0x3ff] << 4 | v >> 12;
		p = b->chr[a >> 10] + (a & 0x3ff);
		colours = map[0x3c0 | (v >> 4 & 0x38) | (v >> 2 & 7)] >> ((v >> 4 & 4) | (v & 2)) & 3;
	}
	in_cartridge(p);
	dot = (p[0] >> bit & 1) | (p[8] >> bit & 1) << 1;
	return dot ? dot | colours << 2 : 0;
}

/* The same of a sprite; bits 4 and 5: it is one, and it is behind the background.  16: none */
static unsigned sprite(const run_t *r, int line, int x)
{
	int tall = r->sprite_ctrl & 0x20 ? 16 : 8, found = 0;
	const banks_t *b = &lines_banks[r->sprite_banks];

	for (int i = 0; i < 64 && found < 8 && r->sprites; i++) {
		const uint8_t *o = nes.ppu.oam + 4 * i, *p;
		int row = line - 1 - o[0], bit = 7 - (x - o[3]);
		unsigned dot;

		if (row < 0 || row >= tall)
			continue;
		found++;
		if (bit < 0 || bit > 7)
			continue;
		if (o[2] & 0x80)
			row = tall - 1 - row;
		if (o[2] & 0x40)
			bit = 7 - bit;
		if (r->sprite_pattern) {
			p = r->sprite_pattern((unsigned)i) + 2 * (row & 8);
		} else {
			unsigned tile = tall == 8 ? o[1] + (r->sprite_ctrl & 8) * 32u :
				(o[1] & 0xfeu) + (o[1] & 1) * 256u + ((unsigned)row >> 3);

			p = b->chr[tile >> 6] + (tile & 63) * 16;
		}
		p = in_cartridge(p + (row & 7));
		dot = (p[0] >> bit & 1) | (p[8] >> bit & 1) << 1;
		if (dot)
			return 16 | (o[2] & 0x20) | (o[2] & 3) << 2 | dot;
	}
	return 16;
}

static void draw_line(const run_t *r, int line, uint16_t v)
{
	for (int x = r->from; x < 256 - r->to; x++) {
		unsigned c, s;

		if (r->kind == RUN_COLOUR) {
			c = r->backdrop;
		} else {
			c = r->mask & 8 && (x > 7 || r->mask & 2) ? background(r, v, x) : 0;
			s = r->mask & 16 && (x > 7 || r->mask & 4) ? sprite(r, line, x) : 16;
			if (s & 3 && !(c && s & 32))
				c = s & 31;
			c = lines_colours[r->colours].pal[c];
		}
		nes_picture[line][x] = nes_rgb[(c & (r->mask & 1 ? 0x30 : 0x3f)) | (r->mask & 0xe0) << 1];
	}
}

#ifdef PLAIN_CHECKS
/* What the maps and the tiles were behind the last painter_draw(), and which tiles lines.c has named since.  exram is a
 * map only at times: what it was when it was one the last time */
static uint8_t vram_was[sizeof(nes.vram)], exram_was[0x400], chr_was[0x8000], named[0x800];
static bool remembers;
static void remember(void)
{
	bool is_map = !remembers || lines_maps_written;

	for (unsigned i = 0; i < lines_n; i++)
		for (unsigned k = 0; k < 4 && lines_runs[i].kind == RUN_TILES; k++)
			is_map |= lines_banks[lines_runs[i].banks].map[k] == nes.board.exram;
	if (is_map)
		memcpy(exram_was, nes.board.exram, sizeof(exram_was));
	remembers = true;
	memcpy(vram_was, nes.vram, sizeof(vram_was));
	if (cart.chr_ram_size <= sizeof(chr_was))
		memcpy(chr_was, cart.chr_ram, cart.chr_ram_size);
	memset(named, 0, sizeof(named));
}
static void was_told(void)
{
	wish(lines_maps_written || !memcmp(vram_was, nes.vram, sizeof(vram_was)), "a map has changed, and nobody said so");
	for (unsigned i = 0; i < lines_n; i++)
		for (unsigned k = 0; k < 4 && lines_runs[i].kind == RUN_TILES && !lines_maps_written; k++) {
			const uint8_t *map = lines_banks[lines_runs[i].banks].map[k];

			wish(map != nes.board.exram || !memcmp(exram_was, map, 0x400), "exram has changed, and nobody said so");
			wish(!cart.chr_ram || (size_t)(map - cart.chr_ram) >= sizeof(chr_was) ||
				!memcmp(chr_was + (map - cart.chr_ram), map, 0x400), "a map in chr_ram has changed, and nobody said so");
		}
	if (cart.chr_ram_size <= sizeof(chr_was) && memcmp(chr_was, cart.chr_ram, cart.chr_ram_size))
		for (uint32_t i = 0; i < cart.chr_ram_size; i++)
			wish(named[i >> 4] || chr_was[i] == cart.chr_ram[i], "a tile has changed, and nobody said so");
}
#endif

static int next, part;				/* everything before this line, and before this dot in it, was there; -1: nobody knows */
void painter_draw(void)
{
#ifdef PLAIN_CHECKS
	if (remembers)						/* else it will look at everything anyhow */
		was_told();
	remember();
#endif
	for (unsigned i = 0; i < lines_n && !nes_blind; i++) {
		const run_t *r = &lines_runs[i];
		uint16_t v = r->v;

		number = i;
		wish(r->first < r->end && r->end <= 240 && r->from + r->to < 256, "a run without lines or dots");
		wish(r->end == r->first + 1 || (!r->from && !r->to), "a part of many lines");
		if (next < 0) {
			next = r->from ? r->first + 1 : r->first;
			part = r->from;
		}
		if (r->first < next && !(r->first == next - 1 && part))
			next = part = 0;			/* another picture */
		wish(r->from == (r->first == next - 1 ? part : 0) && (part == 0 || r->first == next - 1), "a hole in a line");
		part = r->to ? 256 - r->to : 0;
		next = r->end;
		wish(r->kind == RUN_COLOUR || r->kind == RUN_DRAWN || (r->colours < COLOUR_SETS && r->banks < BANK_SETS &&
			r->sprite_banks < BANK_SETS && r->fine < 8), "numbers that are too big");
		for (int line = r->first; line < r->end; line++, v = row_below(v))
			if (r->kind != RUN_DRAWN && line >= SHOWN_FIRST && line < SHOWN_END)
				draw_line(r, line, v);
#ifdef NES_PITCH
		for (int line = r->first; line < r->end; line++)
			for (int x = 0; x < 256; x++)
				shown[line][x] = nes_picture[line][x];
#endif
	}
	lines_n = 0;
	lines_maps_written = 0;
}
void painter_loaded(void)
{
	next = -1;
#ifdef PLAIN_CHECKS
	remembers = false;
#endif
}
const uint8_t *tiles_of(const uint8_t *p) { return p; }
void tiles_changed(const uint8_t *p)
{
	wish(cart.chr_ram && p >= cart.chr_ram && p < cart.chr_ram + cart.chr_ram_size, "not a tile");
#ifdef PLAIN_CHECKS
	if ((size_t)(p - cart.chr_ram) < sizeof(chr_was))
		named[(p - cart.chr_ram) >> 4] = 1;
#endif
}
