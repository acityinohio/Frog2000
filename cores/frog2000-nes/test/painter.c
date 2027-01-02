/* SPDX-License-Identifier: MIT
 *
 * painter.c [CASES [FIRST]]: ../painter.c beside a plain painter that draws by the definition (../lines.h), dot by
 * dot.
 *
 * A case is a film: up to 40 pictures one after the other, as lines.c would note them, with changes between them as
 * games make them, and as they never would.  Each film has its own mixture: how often the picture scrolls, how far, in
 * how many pieces, how often maps, tiles, colours, banks and sprites change, how many sprites there are, which kinds of
 * runs.  A picture may come in several parts with changes between them, or be one that nobody sees.  After each picture
 * all dots that are shown must be the same.
 *
 * Every fourth case begins with another question: if only one thing changes from picture to picture, does the painter
 * write no more dots than it must?  (The time would not tell it here, and the dots are right all the same.)
 *
 * It prints what it did and returns 1 if a dot is wrong.  painter.sh runs it, on this computer and with the assembly in
 * qemu, and looks whether every line of painter.c and every instruction of painter_mips.S was used.
 *
 * No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include "../painter.c"

nes_t nes;
uint8_t nes_blind;
uint16_t nes_picture[240][256], nes_rgb[512];
cart_t cart;
run_t lines_runs[RUNS];
unsigned lines_n;
banks_t lines_banks[BANK_SETS];
colours_t lines_colours[COLOUR_SETS];

static bool say;			/* a third argument: each run */
static uint32_t seed = 1;
static uint32_t rnd(void) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed; }
static uint32_t below(uint32_t n) { return rnd() % n; }
static bool chance(unsigned percent) { return below(100) < percent; }

/* ------------------------------------------------ the definition.  Nothing of it is taken from painter.c */

static uint16_t plain_picture[240][256];
static uint16_t plain_rgb(unsigned c, unsigned mask)
{
	return nes_rgb[(mask & 1 ? c & 0x30 : c & 0x3f) + ((mask >> 5) << 6)];
}
static unsigned plain_bits(const uint8_t *tile, unsigned row, unsigned x)	/* x: 0 is the left dot */
{
	return (tile[row] >> (7 - x) & 1) + 2 * (tile[row + 8] >> (7 - x) & 1);
}
/* the dots from r->from to 255 - r->to of a line of this run; v: its own */
static void plain_line(const run_t *r, unsigned line, unsigned v, uint16_t *to)
{
	const uint8_t *pal = lines_colours[r->colours].pal;
	uint8_t sprite[256] = { 0 }, back[256] = { 0 };
	unsigned tall = r->sprite_ctrl & 0x20 ? 16 : 8, found = 0, end = 256u - r->to;

	if (r->kind == RUN_DRAWN) {
		for (unsigned x = r->from; x < end; x++)
			to[x] = nes_picture[line][x];
		return;
	}
	if (r->kind == RUN_COLOUR) {
		for (unsigned x = r->from; x < end; x++)
			to[x] = plain_rgb(r->backdrop, r->mask);
		return;
	}
	for (unsigned s = 0; s < 64 && found < 8 && r->sprites; s++) {		/* facts/ppu.md 10.5, 11.2 */
		const uint8_t *o = nes.ppu.oam + 4 * s, *tile;
		int row = (int)line - 1 - o[0];

		if (row < 0 || row >= (int)tall)
			continue;
		found++;
		if (o[2] & 0x80)
			row = (int)tall - 1 - row;
		if (r->sprite_pattern) {
			tile = r->sprite_pattern(s) + (row > 7 ? 16 : 0);
		} else {
			unsigned a = (r->sprite_ctrl & 8 ? 0x1000 : 0) + o[1] * 16u;

			if (tall == 16)
				a = (o[1] & 1u) * 0x1000 + (o[1] & 0xfeu) * 16 + (row > 7 ? 16 : 0);
			tile = lines_banks[r->sprite_banks].chr[a >> 10] + (a & 0x3ff);
		}
		for (unsigned x = 0; x < 8 && o[3] + x < 256; x++) {
			unsigned c = plain_bits(tile, (unsigned)row & 7, o[2] & 0x40 ? 7 - x : x);

			if (c && !sprite[o[3] + x]) {					/* 12.1 */
				sprite[o[3] + x] = (uint8_t)(16 + (o[2] & 3) * 4 + c);
				back[o[3] + x] = o[2] >> 5 & 1;
			}
		}
	}
	for (unsigned x = r->from; x < end; x++) {
		unsigned at = x + r->fine, k = at / 8, column = (v & 31) + k, which = v >> 10 & 3;
		unsigned y = v >> 5 & 31, row = v >> 12, c = 0;
		const uint8_t *tile;
		unsigned p, sp = sprite[x];

		if (column > 31) {
			column -= 32;
			which ^= 1;
		}
		if (r->mask & 8 && (x > 7 || r->mask & 2)) {
			if (r->kind == RUN_CELLS) {
				tile = r->cells[k].pattern;
				p = r->cells[k].colours;
			} else {
				const uint8_t *map = lines_banks[r->banks].map[which];
				unsigned a = (r->ctrl & 0x10 ? 0x1000 : 0) + map[32 * y + column] * 16u;

				tile = lines_banks[r->banks].chr[a >> 10] + (a & 0x3ff);
				p = map[0x3c0 + y / 4 * 8 + column / 4] >> ((y & 2 ? 4 : 0) + (column & 2 ? 2 : 0)) & 3;	/* 9.2 */
			}
			c = plain_bits(tile, row, at & 7);
			if (c)
				c += 4 * p;
		}
		if (!(r->mask & 16) || (x < 8 && !(r->mask & 4)))
			sp = 0;
		if (sp && !(c && back[x]))						/* 12.2 */
			c = sp;
		to[x] = plain_rgb(pal[c], r->mask);
	}
}
static unsigned plain_down(unsigned v)			/* 8.3 */
{
	unsigned y = v >> 5 & 31;

	if (v >> 12 < 7)
		return v + 0x1000;
	v &= 0xfff;
	if (y == 29)
		return (v & ~0x3e0u) ^ 0x800;
	return y == 31 ? v & ~0x3e0u : v + 32;
}
static void plain_draw(void)				/* all runs; leaves them as they are */
{
	for (unsigned i = 0; i < lines_n; i++) {
		const run_t *r = &lines_runs[i];
		unsigned v = r->v;

		for (unsigned l = r->first; l < r->end; l++, v = plain_down(v))
			plain_line(r, l, v, plain_picture[l]);
	}
}

/* ---------------------------------------------------------------- what the films are made of */

enum { ROM = 0x10000, RAM = 0x4000, REGIONS = 6 };
static uint8_t rom[ROM], ram[RAM];
static struct {						/* how often, in percent, and how much */
	unsigned scroll, down, far, jump, other_regions, split, map, maps_all, tile, tiles_many, colour, bank, sprite;
	unsigned sprites_all, sprites_n, tall, behind, cells, drawn, off, parts, calls, rest, blind, again, mask, still;
	unsigned only_sprites, function, edge, pieces, tile_kinds, crowd, riot, again_v, none, leave, swap, answer, pairs;
	unsigned turn, back, shake, one_go, rim, small, calm, even;
} f;
typedef struct {
	unsigned end, x, y;				/* y: 0-511, the lower map from 256 on */
	int dx, dy, shaken;
	unsigned kind, other_kind, mask, ctrl, sprite_ctrl;
	uint8_t chr[8], map[4];				/* numbers of pieces of 1 KiB */
	uint8_t sprite_chr[8];
	uint8_t pal[32];
	uint8_t backdrop, function;
	uint8_t turn;					/* of cells: 2 or 0, other tiles with the same maps and banks */
	bool parts;					/* all of its lines are in parts; f.small: the first one */
} region_t;
static region_t regions[REGIONS];
static unsigned regions_n;
static unsigned long n_pictures, n_blind, n_calls, n_runs, n_cells, n_drawn, n_parts, n_loaded, n_dots, n_thrifty;

static const uint8_t *large[8];			/* NULL, or where the first banks are */
static const uint8_t *chr_at(unsigned k)
{
	return k < 8 && large[k] ? large[k] : k < ROM / 1024 ? rom + 1024 * k : ram + 1024 * (k - ROM / 1024);
}
/* maps: in vram, in memory for patterns, in ROM */
static uint8_t *map_at(unsigned k)
{
	return k < 4 ? nes.vram + 1024 * k : k < 8 ? ram + 1024 * (k - 4) : rom + 1024 * (k - 8);
}
static unsigned answer;					/* the board can change its mind */
static const uint8_t *function_a(unsigned i)
{
	return rom + 16 * (i * 7 % 64 * 2 + nes.ppu.oam[4 * i + 1] * 2 + answer);
}
static const uint8_t *function_b(unsigned i) { return ram + 16 * (i * 5 % 64 + nes.ppu.oam[4 * i + 1] + answer); }

static void a_tile(uint8_t *t)
{
	unsigned k = below(f.tile_kinds);

	for (unsigned i = 0; i < 16; i++)
		switch (k) {
		case 0: t[i] = 0; break;
		case 1: t[i] = i < 8 ? 0xff : 0; break;
		case 2: t[i] = i & 7 ? t[i - 1] : (uint8_t)rnd(); break;
		case 3: t[i] = chance(50) ? 0 : (uint8_t)rnd(); break;
		case 4: t[i] = 0xff; break;
		case 5: t[i] = i > 7 ? 0xff : 0; break;
		case 6: t[i] = (i & 7) < 4 ? 0 : (uint8_t)(rnd() & rnd()); break;
		default: t[i] = (uint8_t)rnd(); break;
		}
}
static bool map_in_ram;					/* since the game was loaded there was a map */
static void write_tile(unsigned at, uint8_t v)		/* as lines.c does it */
{
	if (ram[at] == v)
		return;
	ram[at] = v;
	tiles_changed(ram + at);
	lines_maps_written |= map_in_ram;
}
static void write_map(unsigned at, uint8_t v)
{
	if (nes.vram[at] != v)
		lines_maps_written = 1;
	nes.vram[at] = v;
}
static void new_sprite(unsigned i)
{
	uint8_t *o = nes.ppu.oam + 4 * i;

	o[0] = (uint8_t)(i < f.sprites_n ? chance(f.crowd) ? 90 + below(12) : rnd() : 240 + below(16));
	if (chance(f.rim))
		o[0] = (uint8_t)(chance(50) ? below(12) : 216 + below(20));
	o[1] = (uint8_t)(chance(50) ? rnd() : below(8));
	o[2] = (uint8_t)(rnd() & 0xc3);
	if (chance(f.behind))
		o[2] |= 0x20;
	o[3] = (uint8_t)(chance(20) ? below(12) : chance(20) ? 244 + below(12) : chance(f.crowd) ? 100 + below(20) : rnd());
}
static void new_mask(region_t *r)
{
	r->mask = chance(70) ? 0x1e : rnd() & 0xff;
	if (chance(f.edge))
		r->mask &= ~2u;
	if (chance(f.edge))
		r->mask &= ~4u;
	if (chance(80))
		r->mask |= 0x18;
}
static void new_banks(region_t *r)
{
	unsigned pieces = f.function ? ROM / 1024 : (ROM + RAM) / 1024;

	for (unsigned i = 0; i < 8; i++) {
		r->chr[i] = (uint8_t)below(pieces);
		r->sprite_chr[i] = chance(70) ? r->chr[i] : (uint8_t)below(pieces);
	}
	for (unsigned i = 0; i < 4; i++)
		r->map[i] = (uint8_t)(chance(85) ? below(4) : chance(50) ? 4 + below(4) : 8 + below(4));
	if (chance(50))
		r->map[0] = r->map[1], r->map[2] = r->map[3];
}
static void new_region(region_t *r)
{
	memset(r, 0, sizeof(*r));
	r->x = below(512);
	r->y = chance(90) ? below(240) + (chance(30) ? 256 : 0) : below(512);
	r->dx = chance(f.scroll) ? (int)below(2 * f.far + 1) - (int)f.far : 0;
	r->dy = chance(f.down) ? (int)below(2 * f.far + 1) - (int)f.far : 0;
	r->kind = chance(f.cells) ? RUN_CELLS : chance(f.drawn) ? RUN_DRAWN : chance(f.off) ? RUN_COLOUR : RUN_TILES;
	r->other_kind = RUN_DRAWN;
	r->ctrl = rnd() & 0x10;
	r->sprite_ctrl = (rnd() & 8) | (chance(f.tall) ? 0x20 : 0);
	r->backdrop = rnd() & 63;
	r->function = chance(f.function);
	new_mask(r);
	new_banks(r);
	for (unsigned i = 0; i < 32; i++)
		r->pal[i] = rnd() & 63;
	r->pal[16] = r->pal[0];				/* 9.4: the same byte; lines.h does not say so of the others */
	if (r - regions && chance(70)) {		/* like the one above, but for a few things */
		memcpy(r->pal, regions->pal, 32);
		memcpy(r->chr, regions->chr, 8);
		memcpy(r->sprite_chr, regions->sprite_chr, 8);
		memcpy(r->map, regions->map, 4);
		r->mask = regions->mask;
		r->sprite_ctrl = regions->sprite_ctrl;
		r->function = regions->function;
	}
}
static void new_regions(void)
{
	unsigned line = 0;

	regions_n = 1;
	while (regions_n < REGIONS && chance(f.split))
		regions_n++;
	for (unsigned i = 0; i < regions_n; i++) {
		new_region(&regions[i]);
		line += 1 + below(480 / regions_n);
		if (chance(10))
			line = (line & ~7u) + 8;
		regions[i].end = line > 240 - regions_n + i ? 240 - regions_n + i + 1 : line;
	}
	regions[regions_n - 1].end = 240;
}
static void step_y(region_t *r, int dy)
{
	int y = (int)(r->y & 255), low = r->y & 256;

	if (y >= 240) {
		r->y = (r->y + (unsigned)dy) & 511;
		return;
	}
	y += dy;
	while (y >= 240)
		y -= 240, low ^= 256;
	while (y < 0)
		y += 240, low ^= 256;
	r->y = (unsigned)(y | low);
}

static void some_sprites(void)
{
	if (chance(f.sprite))
		for (unsigned k = 1 + below(5); k; k--) {
			uint8_t *o = nes.ppu.oam + 4 * (chance(50) ? below(64) : below(f.sprites_n + 1) & 63);

			if (chance(50))
				new_sprite((unsigned)(o - nes.ppu.oam) / 4);
			else
				o[below(2) * 3] += (uint8_t)(below(5) - 2);
		}
}

/* what a game does between two pictures, or in the middle of one */
static void small_changes(bool middle);
static void changes(bool middle)
{
	if (f.small) {
		small_changes(middle);
		return;
	}
	if (chance(f.still)) {
		if (chance(f.only_sprites))
			some_sprites();
		return;
	}
	for (unsigned i = 0; i < regions_n; i++) {
		region_t *r = &regions[i];

		if (!middle) {
			r->x = (r->x + (unsigned)r->dx) & 511;
			step_y(r, r->dy);
			if (chance(f.jump)) {
				if (chance(50))
					r->x = below(512);
				else
					r->y = below(512);
			}
			if (chance(10)) {
				r->dx = chance(f.scroll) ? (int)below(2 * f.far + 1) - (int)f.far : 0;
				r->dy = chance(f.down) ? (int)below(2 * f.far + 1) - (int)f.far : 0;
			}
		}
		if (chance(f.mask))
			new_mask(r);
		if (chance(f.colour))
			for (unsigned k = 1 + below(4); k; k--) {
				unsigned p = chance(80) ? below(32) : 0;

				r->pal[p] = rnd() & 63;
				r->pal[16] = r->pal[0];
			}
		if (chance(f.bank)) {
			region_t other;

			new_banks(&other);
			if (chance(50))
				r->chr[below(8)] = other.chr[0];
			else if (chance(40))
				memcpy(r->sprite_chr, other.sprite_chr, 8);
			else if (chance(50))
				memcpy(r->chr, other.chr, 8), memcpy(r->sprite_chr, other.sprite_chr, 8);
			else
				memcpy(r->map, other.map, 4);
		}
		if (chance(f.bank) && chance(20))
			r->sprite_ctrl = (rnd() & 8) | (chance(f.tall) ? 0x20 : 0);
		if (chance(f.turn))
			r->turn ^= 2;
		if (chance(f.swap)) {
			unsigned kind = r->kind;

			r->kind = r->other_kind;
			r->other_kind = kind;
		}
	}
	if (chance(f.colour) && chance(20))		/* all with the same colours */
		for (unsigned i = 1; i < regions_n; i++)
			memcpy(regions[i].pal, regions->pal, 32);
	if (chance(f.answer))
		answer = below(500);
	if (!middle && chance(f.other_regions))
		new_regions();
	if (chance(f.map))
		for (unsigned k = 1 + below(40); k; k--)
			write_map(below(sizeof(nes.vram)), (uint8_t)(chance(50) ? rnd() : below(4)));
	if (chance(f.maps_all))
		for (unsigned i = 0, all = rnd() & 255; i < sizeof(nes.vram); i++)
			write_map(i, (uint8_t)(chance(50) ? all : below(8)));
	if (chance(f.tile))
		for (unsigned k = 1 + below(chance(f.tiles_many) ? 300 : 4); k; k--) {
			uint8_t t[16];
			unsigned at = below(RAM / 16) * 16;

			a_tile(t);
			for (unsigned i = 0; i < 16; i++)
				if (chance(90))
					write_tile(at + i, t[i]);
		}
	some_sprites();
	if (chance(f.sprites_all))
		for (unsigned i = 0; i < 64; i++)
			new_sprite(i);
}

/* A game goes back to what it had: a menu that is opened and closed, two states that take turns, a screen that shakes */
static void goes_back(bool first)
{
	static struct { region_t regions[REGIONS]; unsigned n; uint8_t oam[256]; } then[3];
	static int step;
	unsigned k = below(3);

	if (first)
		step = 0, then[0].n = then[1].n = then[2].n = 0;
	if (!f.back && !f.shake)
		return;
	if (chance(f.shake)) {
		step = step ? 0 : (int)below(31) - 15;
		for (unsigned i = 0; i < regions_n; i++)
			step_y(&regions[i], step ? step : -regions[i].shaken);
		for (unsigned i = 0; i < regions_n; i++)
			regions[i].shaken = step;
	}
	if (then[k].n && chance(f.back)) {
		if (chance(60)) {
			memcpy(regions, then[k].regions, sizeof(regions));
			regions_n = then[k].n;
		} else if (chance(50)) {			/* only what kind of lines they are */
			for (unsigned i = 0; i < regions_n && i < then[k].n; i++)
				regions[i].kind = then[k].regions[i].kind;
		} else {
			for (unsigned i = 0; i < regions_n && i < then[k].n; i++)
				memcpy(regions[i].pal, then[k].regions[i].pal, 32);
		}
		if (chance(50))
			memcpy(nes.ppu.oam, then[k].oam, 256);
	}
	if (chance(25)) {
		k = below(3);
		memcpy(then[k].regions, regions, sizeof(regions));
		then[k].n = regions_n;
		memcpy(then[k].oam, nes.ppu.oam, 256);
	}
}

/* A small world: few colours, banks, places and sprites, a step or two from picture to picture, and very often back to
 * what was there some pictures ago.  So what is remembered of them meets what others have left behind */
typedef struct { region_t regions[REGIONS]; unsigned n, calls, rest, blind; uint8_t oam[256]; } world_t;
static world_t world[4];
static uint8_t world_pal[4][32], world_chr[3][8], world_map[3][4];
static void keep_world(world_t *w)
{
	memcpy(w->regions, regions, sizeof(regions));
	memcpy(w->oam, nes.ppu.oam, 256);
	w->n = regions_n, w->calls = f.calls, w->rest = f.rest, w->blind = f.blind;
}
static void split_world(void)
{
	static const uint8_t ends[] = { 9, 15, 16, 24, 100, 120, 121, 128, 224, 230, 231 };
	unsigned line = 0;

	regions_n = 1 + below(4);
	for (unsigned i = 0; i < regions_n; i++) {
		line += 1 + below(regions_n == 1 ? 1 : 120);
		for (unsigned k = 0; k < sizeof(ends); k++)
			if (ends[k] >= line) {
				line = ends[k];
				break;
			}
		regions[i].end = line < 232 + i ? line : 232 + i;
	}
	regions[regions_n - 1].end = 240;
}
static void new_world(void)
{
	for (unsigned i = 0; i < 4; i++)
		for (unsigned k = 0; k < 32; k++)
			world_pal[i][k] = i && chance(80) ? world_pal[0][k] : rnd() & 63;
	for (unsigned i = 0; i < 3; i++) {
		for (unsigned k = 0; k < 8; k++)
			world_chr[i][k] = i && chance(70) ? world_chr[0][k] : (uint8_t)below((ROM + RAM) / 1024);
		for (unsigned k = 0; k < 4; k++)
			world_map[i][k] = (uint8_t)below(chance(80) ? 4 : 12);
	}
	f.sprites_n = f.rim = f.function = f.turn = f.none = 0;
	f.parts = f.back = f.shake = f.riot = f.again_v = f.pieces = f.again = 0;
	f.tile_kinds = 8 + below(5);
	split_world();
	for (unsigned i = 0; i < REGIONS; i++) {
		region_t *r = &regions[i];

		r->kind = RUN_TILES, r->other_kind = 1 + below(3), r->mask = 0x1e, r->parts = false;
		r->sprite_ctrl = regions->sprite_ctrl, r->function = 0, r->x = regions->x;
		memcpy(r->pal, world_pal[0], 32);
		memcpy(r->chr, world_chr[0], 8);
		memcpy(r->sprite_chr, world_chr[0], 8);
		memcpy(r->map, world_map[0], 4);
	}
	memset(nes.ppu.oam, 255, 256);
	for (unsigned i = 0; i < 4; i++)
		keep_world(&world[i]);
}
static void small_step(void)
{
	region_t *r = &regions[below(regions_n)];
	uint8_t *o = nes.ppu.oam + 4 * below(12);
	static const uint8_t places[] = { 0, 2, 5, 7, 100, 104, 218, 223, 226, 229, 255 };
	int far = (int)below(21) - 10;

	switch (below(20)) {
	case 0: { unsigned k = r->kind; r->kind = r->other_kind, r->other_kind = k; break; }
	case 1: memcpy(r->pal, world_pal[below(4)], 32); break;
	case 2: r->pal[below(32)] = rnd() & 63; r->pal[16] = r->pal[0]; break;
	case 3: memcpy(r->chr, world_chr[below(3)], 8); break;
	case 4: memcpy(r->sprite_chr, world_chr[below(3)], 8); break;
	case 5: memcpy(r->map, world_map[below(3)], 4); break;
	case 6: r->mask ^= 1u << below(8); break;
	case 7: r->sprite_ctrl ^= chance(50) ? 8 : 0x20; break;
	case 8: r->ctrl ^= 0x10; break;
	case 9: case 10: for (r = regions; r < regions + REGIONS; r++) step_y(r, far); break;
	case 11: for (r = regions; r < regions + REGIONS; r++) r->x = (r->x + (unsigned)far) & 511; break;
	case 12: r->x = (r->x + (unsigned)far) & 511; break;
	case 13: split_world(); break;
	case 14: case 15: case 16:
		o[0] = places[below(sizeof(places))], o[1] = (uint8_t)rnd(), o[2] = (uint8_t)rnd();
		o[3] = (uint8_t)(chance(40) ? below(10) : chance(30) ? 247 + below(9) : 100 + below(12));
		break;
	case 17: f.calls = f.calls ? 0 : 50 + below(51), f.rest = f.calls; break;
	case 18: r->parts ^= 1; break;
	default: f.blind = f.blind ? 0 : 50; break;
	}
	for (r = regions; r < regions + REGIONS; r++)	/* lines.h says it of every run */
		if (r->parts && r->kind == RUN_DRAWN)
			r->parts = false;
}
static void small_changes(bool middle)
{
	if (!middle && chance(40)) {
		const world_t *w = &world[below(4)];

		memcpy(regions, w->regions, sizeof(regions));
		memcpy(nes.ppu.oam, w->oam, 256);
		regions_n = w->n, f.calls = w->calls, f.rest = w->rest, f.blind = w->blind;
	}
	for (unsigned k = below(4); k && !middle; k--)
		small_step();
	if (chance(middle ? 20 : 5))
		write_map(below(sizeof(nes.vram)), (uint8_t)rnd());
	if (chance(middle ? 20 : 5))
		write_tile(below(RAM), (uint8_t)rnd());
	if (middle && chance(20)) {
		uint8_t *o = nes.ppu.oam + 4 * below(12);

		o[0] = chance(50) ? 255 : (uint8_t)rnd();
	}
	if (!middle) {
		memmove(world + 1, world, 3 * sizeof(*world));
		keep_world(world);
	}
}

/* ---------------------------------------------------------------- a picture as lines.c notes it */

static cell_t pool[RUNS][34];
static unsigned banks_n_, colours_n_;

static unsigned note_banks(const uint8_t *chr, const uint8_t *map)
{
	banks_t b;

	for (unsigned i = 0; i < 8; i++)
		b.chr[i] = chr_at(chr[i]);
	for (unsigned i = 0; i < 4; i++) {
		b.map[i] = map_at(map[i]);
		map_in_ram |= map[i] - 4u < 4;
	}
	for (unsigned i = 0; i < banks_n_; i++)
		if (!memcmp(&lines_banks[i], &b, sizeof(b)))
			return i;
	lines_banks[banks_n_] = b;
	return banks_n_++;
}
static unsigned note_colours(const uint8_t *pal)
{
	for (unsigned i = 0; i < colours_n_; i++)
		if (!memcmp(lines_colours[i].pal, pal, 32))
			return i;
	memcpy(lines_colours[colours_n_].pal, pal, 32);
	return colours_n_++;
}
static void fill_cells(run_t *r, const region_t *g)
{
	cell_t *c = pool[lines_n];
	const banks_t *b = &lines_banks[r->banks];

	r->cells = c;
	for (unsigned k = 0; k < (r->fine ? 34 : 33); k++) {	/* as the maps say, but each with its banks, or anything */
		unsigned column = (r->v & 31) + k, y = r->v >> 5 & 31, t;
		const uint8_t *map = b->map[(r->v >> 10 & 3) ^ (column >> 5 & 1)];

		column &= 31;
		t = map[32 * y + column];
		c[k].pattern = b->chr[((r->ctrl >> 2 & 4) | t >> 6) ^ (t & 1 ? g->function : 0) ^ g->turn] + (t & 63) * 16;
		c[k].colours = (uint8_t)(t >> 3 & 3);
	}
}
static bool draw(void)						/* what is noted */
{
	bool blind = nes_blind;

	n_calls++;
	n_runs += lines_n;
	for (unsigned i = 0; say && i < lines_n; i++) {
		const run_t *r = &lines_runs[i];

		printf("picture %lu, lines %3u-%3u dots %u-%u kind %u v %04x fine %u ctrl %02x mask %02x banks %u colours %u",
			n_pictures, r->first, r->end - 1, r->from, 255 - r->to, r->kind, r->v, r->fine, r->ctrl, r->mask,
			r->banks, r->colours);
		printf(" sprites %u %02x %u%s%s\n", r->sprites, r->sprite_ctrl, r->sprite_banks,
			r->sprite_pattern ? " function" : "", blind ? " blind" : "");
	}
	if (!blind)
		plain_draw();
	painter_draw();
	banks_n_ = colours_n_ = 0;
	if (lines_n) {
		puts("the runs are still there");
		return false;
	}
	return true;
}
static bool unseen;			/* thrifty() looks itself */
static bool picture(void)
{
	bool one_go = chance(f.one_go);
	unsigned line = 0, calls = one_go ? 0 : f.calls, rest = one_go ? 0 : f.rest;
	bool good = true;

	nes_blind = chance(f.blind);
	for (unsigned i = 0; i < regions_n; i++) {
		unsigned v = 0, fine = 0;

		for (unsigned first = line; line < regions[i].end; ) {
			const region_t *g = &regions[i];	/* changes() may have been here */
			run_t *r = &lines_runs[lines_n];
			unsigned end = regions[i].end;

			if (line == first || chance(f.again_v)) {
				v = (g->x >> 3 & 31) | (g->y << 2 & 0x3e0) | (g->x & 256) << 2 | (g->y & 256) << 3 | (g->y & 7) << 12;
				fine = g->x & 7;
			}
			if (chance(f.pieces))
				end = line + 1 + below(f.riot && end - line > 12 ? 12 : end - line);
			memset(r, 0, sizeof(*r));
			r->kind = (uint8_t)g->kind;
			if (chance(f.riot)) {			/* other colours and banks than in the line before */
				unsigned pieces = f.function ? ROM / 1024 : (ROM + RAM) / 1024;

				regions[i].pal[f.pairs ? 1 + below(15) : below(32)] = rnd() & 63;
				regions[i].pal[16] = regions[i].pal[0];
				if (!f.pairs)			/* else the sprites stay as they are, and wait */
					regions[i].chr[below(8)] = (uint8_t)below(pieces),
					regions[i].sprite_chr[below(8)] = (uint8_t)below(pieces);
			}
			if (r->kind != RUN_DRAWN && ((g->parts && (!f.small || line == first)) || chance(f.parts))) {	/* a line in several parts */
				bool plain = r->kind == RUN_COLOUR, odd = chance(20);	/* plain: of one colour, if not odd */
				bool calm = chance(f.calm);		/* only the scroll is another one, as games do it */
				unsigned from = 0;

				while (from < 256) {
					unsigned to = chance(40) ? 256 : from + 1 + below(256 - from);

					if (calm && to - from == 256)
						to = 128;
					r = &lines_runs[lines_n];
					memset(r, 0, sizeof(*r));
					r->kind = (uint8_t)(chance(calm ? 100 : 70) ? g->kind :
						chance(plain ? 0 : 50) ? RUN_COLOUR : RUN_DRAWN);
					r->from = (uint8_t)from;
					r->to = (uint8_t)(256 - to);
					r->first = (uint8_t)line;
					r->end = (uint8_t)(line + 1);
					r->v = (uint16_t)v;
					r->fine = (uint8_t)(chance(50) ? fine : below(8));
					r->mask = (uint8_t)(chance(calm ? 100 : 50) || plain ? g->mask : rnd());
					r->ctrl = (uint8_t)g->ctrl;
					r->banks = (uint8_t)note_banks(g->chr, g->map);
					r->colours = (uint8_t)note_colours(g->pal);
					r->sprite_ctrl = (uint8_t)g->sprite_ctrl;
					r->sprite_banks = (uint8_t)note_banks(g->sprite_chr, g->map);
					r->sprites = line > 0 && !plain;
					r->backdrop = (uint8_t)(odd && chance(30) ? rnd() & 63 : g->backdrop);
					if (g->function)
						r->sprite_pattern = function_a;
					if (r->kind == RUN_CELLS)
						fill_cells(r, g);
					if (r->kind == RUN_DRAWN)
						for (unsigned x = from; x < to; x++)
							nes_picture[line][x] = plain && !(odd && chance(5)) ?
								plain_rgb(g->backdrop, g->mask) : !odd ? plain_rgb(g->pal[0], g->mask) :
								nes_rgb[rnd() & 511];
					lines_n++;
					from = to;
					if (from < 256 && chance(rest))	/* the rest comes with the next call */
						good &= draw();
				}
				n_parts++;
				line++;
				v = plain_down(v);
				if (lines_n > RUNS - 20 || banks_n_ > BANK_SETS - 4 || colours_n_ > COLOUR_SETS - 2)
					good &= draw();
				continue;
			}
			if (r->kind == RUN_CELLS) {		/* within a row of tiles */
				unsigned most = line + 8 - (v >> 12);

				if (end > most)
					end = most;
				n_cells++;
			}
			r->first = (uint8_t)line;
			r->end = (uint8_t)end;
			r->v = (uint16_t)v;
			r->fine = (uint8_t)fine;
			r->mask = (uint8_t)g->mask;
			r->ctrl = (uint8_t)g->ctrl;
			r->banks = (uint8_t)note_banks(g->chr, g->map);
			r->colours = (uint8_t)note_colours(g->pal);
			r->sprite_ctrl = (uint8_t)g->sprite_ctrl;
			r->sprite_banks = (uint8_t)note_banks(g->sprite_chr, g->map);
			r->sprites = !chance(f.none);		/* there are none in line 0, but that is not to be seen */
			r->backdrop = g->backdrop;
			if (g->function)
				r->sprite_pattern = f.function > 50 ? function_a : function_b;
			if (r->kind == RUN_COLOUR) {
				r->sprites = 0;
				r->mask &= 0xe7;
			} else if (r->kind == RUN_DRAWN) {
				r->sprites = 0;
				n_drawn++;
				for (unsigned l = line; l < end; l++)
					for (unsigned x = 0, c = chance(50); x < 256; x++)
						nes_picture[l][x] = nes_rgb[c ? rnd() & 511 : line];
			} else if (r->kind == RUN_CELLS) {
				fill_cells(r, g);
			}
			lines_n++;
			for (; line < end; line++)
				v = plain_down(v);
			if (lines_n > RUNS - 20 || banks_n_ > BANK_SETS - 4 || colours_n_ > COLOUR_SETS - 2 || chance(calls)) {
				good &= draw();
				if (chance(f.leave))		/* all sprites go, below the lines where they were */
					memset(nes.ppu.oam, 255, 256);
				if (chance(70))
					changes(true);
			}
		}
	}
	if (lines_n)
		good &= draw();
	n_pictures++;
	if (unseen)
		return good;
	if (nes_blind) {
		n_blind++;
		return good;
	}
	for (unsigned y = SHOWN_FIRST; y < SHOWN_END; y++) {
		const uint16_t *got = (const uint16_t *)(const void *)((const char *)nes_shown + (y - SHOWN_FIRST) * NES_PITCH);

		for (unsigned x = 0; x < 256; x++)
			if (got[x] != plain_picture[y][x]) {
				if (!n_dots++)
					printf("line %u dot %u: %04x, not %04x\n", y, x, got[x], plain_picture[y][x]);
				good = false;
			}
	}
	return good;
}

static unsigned often(unsigned most) { return chance(30) ? 0 : below(most + 1); }
static void new_film(void)
{
	static const uint8_t far[] = { 1, 2, 3, 4, 8, 9, 17, 60, 255 };

	memset(&f, 0, sizeof(f));
	f.scroll = often(100), f.down = f.scroll / 3, f.far = far[below(sizeof(far))], f.jump = chance(20) ? often(30) : 0;
	f.other_regions = often(15), f.split = often(70), f.pieces = often(20);
	f.map = often(80), f.maps_all = often(10), f.tile = often(50), f.tiles_many = often(50);
	f.colour = often(30), f.bank = often(20), f.mask = often(20), f.edge = often(60);
	f.sprite = often(100), f.sprites_all = often(30), f.sprites_n = often(64), f.tall = often(100);
	f.behind = often(100), f.crowd = often(60), f.none = 1;
	f.cells = chance(20) ? often(100) : 0, f.turn = often(30), f.drawn = often(20), f.off = often(20);
	f.parts = chance(30) ? often(30) : 0, f.calls = f.rest = chance(30) ? often(40) : 0;
	f.blind = often(20), f.again = often(5), f.again_v = 5, f.still = often(80), f.only_sprites = often(100);
	f.function = chance(15) ? 1 + below(100) : 0, f.tile_kinds = 1 + below(12);
	f.back = chance(30) ? 60 : 0, f.shake = chance(25) ? below(101) : 0, f.one_go = often(100);
	f.rim = chance(20) ? often(100) : 0;
	f.calm = often(100), f.even = chance(40) ? often(100) : 0;
	if (chance(5)) {				/* more colours and banks than the painter has numbers */
		f.riot = 10 + below(91), f.pieces = 30 + below(71), f.calls = chance(50) ? 0 : below(60);
		f.tile = below(101);
		f.still = f.cells = f.again = 0, f.pairs = chance(50);
	} else if (chance(4)) {				/* other tiles after every few lines */
		f.calls = f.tile = 100, f.pieces = 80, f.riot = 1;
		f.still = f.cells = f.again = f.bank = f.jump = f.scroll = 0;
	} else if (chance(6)) {				/* sprites change below their lines, and the next picture goes up or down */
		f.calls = f.rest = f.pieces = 50, f.sprite = 100, f.sprites_n = 1 + below(9), f.scroll = f.down = 100;
		f.far = 1 + below(20), f.split = below(50);
		f.jump = f.again = f.crowd = f.sprites_all = 0, f.leave = below(20);
	} else if (chance(12)) {			/* only one thing changes, now and then */
		unsigned *one[] = { &f.tile, &f.colour, &f.bank, &f.map, &f.sprite, &f.mask, &f.answer, &f.swap,
			&f.turn };

		f.scroll = f.down = f.jump = f.other_regions = f.map = f.maps_all = f.tile = f.colour = f.bank = 0;
		f.mask = f.sprite = f.sprites_all = f.still = f.blind = f.again = f.again_v = f.none = f.pieces = 0;
		f.calls = f.rest = f.parts = f.turn = 0, f.cells = chance(30) ? 30 : 0;
		f.function = chance(40) ? 1 + below(100) : 0;
		*one[below(sizeof(one) / sizeof(*one))] = 40;
	}
}
/* The room for the tiles ends where memory ends: whoever goes further is stopped */
static void a_game(unsigned chr, unsigned chr_ram)
{
	enum { NOTHING = 0x100000 };
	static uint8_t *room;
	static size_t size;
	unsigned need = (chr + chr_ram) / 16 * 17, whole = (need + 0xffff) & ~0xffffu;

	if (room)
		munmap(room, size);
	size = whole + NOTHING;
	room = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (room == MAP_FAILED || mprotect(room + whole, NOTHING, PROT_NONE))
		exit(2);
	cart.tiles = room + whole - need;
	cart.tiles_made = 0;
	cart.chr = rom;
	cart.chr_size = chr;
	cart.chr_ram = chr_ram ? ram : NULL;
	cart.chr_ram_size = chr_ram;
}
static void new_memory(bool game)
{
	map_in_ram = false;
	if (game) {
		a_game(ROM, RAM);
		for (unsigned i = 0; i < ROM; i += 16)
			a_tile(rom + i);
	}
	for (unsigned i = 0; i < RAM; i += 16)
		a_tile(ram + i);
	for (unsigned k = 0; f.even && k < (game ? ROM + RAM : RAM) / 1024; k++) {	/* four tiles with even rows */
		uint8_t *t = game ? k < ROM / 1024 ? rom + 1024 * k : ram + 1024 * k - ROM : ram + 1024 * k;

		for (unsigned i = 0; i < 64; i++)
			t[i] = i < 16 ? 0 : i < 32 ? i > 23 ? 0 : 0xff : i < 48 ? 0xff : chance(50) ? 0 : 0xff;
	}
	for (unsigned i = 0, same = chance(50) ? 90 : 0, t = below(256); i < sizeof(nes.vram); i++)
		nes.vram[i] = (uint8_t)(chance(same) ? t : rnd());
	for (unsigned i = 0; i < 4 * 30; i++)			/* and rows in the maps that have only one of them */
		if (chance(f.even)) {
			memset(nes.vram + i / 30 * 1024 + i % 30 * 32, chance(50) ? 0 : (int)(below(4) << 6 | below(4)), 32);
			memset(nes.vram + i / 30 * 1024 + 0x3c0 + i % 30 / 4 * 8, chance(70) ? 0x55 : (int)rnd(), 8);
		}
	for (unsigned i = 0; i < 64; i++)
		new_sprite(i);
}

/* ---------------------------------------------------------------- is nothing drawn without need? */

/* The next picture: how many dots of the whole area did it write?  Every dot is another one before */
static uint16_t mark = 0x5a5a;
static unsigned long written(void)
{
	static uint16_t before[sizeof(area) / sizeof(*area)];
	unsigned long n = 0;

	memcpy(before, area, sizeof(area));
	for (unsigned i = 0; i < sizeof(area) / sizeof(*area); i++)
		area[i] ^= mark;
	unseen = true;
	picture();
	unseen = false;
	for (unsigned i = 0; i < sizeof(area) / sizeof(*area); i++) {
		n += area[i] != (before[i] ^ mark);
		if (area[i] == (before[i] ^ mark))
			area[i] = before[i];
	}
	return n;
}
static bool at_most(unsigned long most, const char *what)
{
	unsigned long n = written();

	n_thrifty++;
	if (n <= most && picture())		/* the same once more: right, and nothing was left out */
		return true;
	printf("%s: %lu dots were drawn, %lu would do\n", what, n, most);
	return false;
}
/* A film with one change at a time, and what may be drawn for it */
static bool thrifty(void)
{
	region_t *r = regions;
	unsigned split = 9 + below(200), low = split / 8 * 8 + 8, before;
	bool good = true;

	memset(&f, 0, sizeof(f));
	f.tile_kinds = 8;
	f.split = 100;
	new_memory(true);
	for (unsigned i = 0; i < ROM; i += 16)
		memset(rom + i + 8, 0, 8);				/* no tile has dots of the colours 2 and 3 */
	for (unsigned i = 0; i < 64; i++)
		nes.ppu.oam[4 * i] = 255;
	regions_n = 1;
	new_region(r);
	r->end = 240;
	r->kind = chance(20) ? RUN_CELLS : RUN_TILES;
	r->mask = 0x1e;
	r->sprite_ctrl = 0;
	r->y = below(240);
	for (unsigned i = 0; i < 8; i++)
		r->chr[i] = (uint8_t)below(ROM / 1024);
	for (unsigned i = 0; i < 4; i++)
		r->map[i] = (uint8_t)(i & 1);
	for (unsigned i = 0; i < 32; i++)
		r->pal[i] = (uint8_t)(i & 3 ? i : 15);
	P.line0 = NULL;					/* in the middle of the area: there is room for all steps */
	painter_loaded();
	for (unsigned i = 0; i < 3; i++)
		good &= picture();
	before = P.picture;
	good &= at_most(0, "the same picture");
	if (P.picture != before && r->kind == RUN_TILES) {
		puts("nobody saw that it is the same picture");		/* it costs time, but no dot tells it */
		good = false;
	}
	r->pal[2] = 40, r->pal[15] = 41;
	good &= at_most(0, "a colour that no tile has");
	r->pal[5] = 42;
	good &= at_most(264 * 240, "a colour");
	good &= at_most(0, "the same picture again");
	write_map(below(960), (uint8_t)rnd());
	good &= at_most(4 * 64, "another tile");			/* two maps may show it */
	nes.ppu.oam[0] = (uint8_t)(10 + below(200)), nes.ppu.oam[3] = (uint8_t)below(248);
	good &= at_most(4 * 64, "a sprite comes");
	nes.ppu.oam[3] += 3;
	good &= at_most(6 * 64, "it moves");
	good &= at_most(0, "it stands");
	nes.ppu.oam[0] = 255;
	good &= at_most(4 * 64, "it goes");
	for (unsigned i = 0; i < 6; i++) {
		unsigned far = 1 + below(20);

		r->x += chance(50) ? far : 0u - far;
		good &= at_most((far + 16) * 232, "a step to the side");
	}
	for (unsigned i = 0; i < 6 && good; i++) {
		int far = (int)below(25) - 12;

		step_y(r, far);
		good &= at_most(264 * (16 + (unsigned)abs(far)), "a step up or down");
	}
	/* one line in the middle that is drawn already comes and goes, in lines that else stay the same */
	regions[2] = regions[0];
	regions[1] = regions[0];
	regions[1].kind = RUN_DRAWN;
	regions[0].end = split;
	regions[1].end = split + 1;
	step_y(&regions[2], (int)split + 1);
	regions_n = 3;
	good &= at_most(264 * 8, "a line that is drawn already");
	good &= at_most(264, "the same line");
	regions_n = 1;
	regions[0].end = 240;
	good &= at_most(264 * 8, "it is gone");
	/* the same in lines that stay while others below go on, so that nobody looks at them */
	split = 9 + below(150);
	regions_n = 2;
	regions[1] = regions[0];
	regions[0].end = 168;
	step_y(&regions[1], 168);
	for (unsigned i = 0; i < 3; i++) {
		regions[1].x += 8;
		good &= picture();
	}
	regions[3] = regions[1];
	regions[1] = regions[2] = regions[0];
	regions[0].end = split;
	regions[1].end = split + 1;
	regions[1].kind = RUN_DRAWN;
	step_y(&regions[2], (int)split + 1);
	regions_n = 4;
	good &= at_most(264 * 8, "a line that is drawn already among lines that stay");
	regions_n = 1;
	regions[0].end = 240;
	good &= picture();
	/* two parts with the same colours get others, each some of its own, which were there before */
	regions_n = 2;
	regions[1] = regions[0];
	regions[0].end = 120;
	step_y(&regions[1], 120);
	for (unsigned i = 0; i < 5; i++) {
		regions[0].pal[1] = regions[0].pal[5] = regions[1].pal[1] = regions[1].pal[5] = 20;
		if (i & 1)
			regions[0].pal[1] = regions[1].pal[5] = 30;
		good &= picture();
	}
	/* cells in the last lines get another colour, and nothing else changes */
	regions_n = 2;
	regions[1] = regions[0];
	regions[0].kind = RUN_TILES;
	regions[0].end = 200;
	regions[1].kind = RUN_CELLS;
	step_y(&regions[1], 200);
	good &= picture() && picture();
	for (unsigned i = 1; i < 16; i += 4)
		regions[1].pal[i] ^= 1;
	good &= picture();
	regions_n = 1;
	regions[0].end = 240;
	good &= picture();
	/* a sprite goes below its lines, and the next picture goes up or down */
	for (unsigned i = 0; i < 4; i++) {
		regions_n = 2;
		regions[1] = regions[0];
		regions[0].end = 60;
		step_y(&regions[1], 60);
		nes.ppu.oam[0] = (uint8_t)(24 + below(20)), nes.ppu.oam[3] = (uint8_t)below(248);
		f.calls = f.leave = 100;
		good &= picture();
		f.calls = f.leave = 0;
		regions_n = 1;
		regions[0].end = 240;
		step_y(regions, (int)below(61) - 30);
		good &= picture();
	}
	/* the last lines are drawn already, and then they come with calls of their own */
	regions_n = 2;
	regions[1] = regions[0];
	regions[0].end = split;
	regions[1].end = 240;
	regions[1].kind = RUN_DRAWN;
	good &= picture() && picture();
	f.calls = f.pieces = 100;
	good &= picture() && picture();
	/* now they are not, go another way, and come with a call of their own */
	f.calls = f.pieces = 0;
	good &= picture() && picture();
	regions[1].kind = RUN_TILES;
	regions[1].x += 1 + below(7);
	f.calls = 100;
	good &= picture();
	f.calls = 0;
	/* the last line that is to be seen is in parts, and then one of them comes with a call of its own */
	regions[1] = regions[0];
	regions[0].end = SHOWN_END - 1;
	regions[1].end = 240;
	step_y(&regions[1], SHOWN_END - 1);
	regions[1].parts = true;
	good &= picture() && picture();
	f.rest = 100;
	good &= picture() && picture();
	f.rest = 0;
	good &= at_most(264 * 8, "the last line in parts");
	regions_n = 1;
	regions[0].end = 240;
	good &= picture();
	/* one line in parts, of tiles without a dot */
	for (unsigned i = 0; i < ROM; i += 1024)
		memset(rom + i, 0, 16);
	memset(nes.vram, 0, 960);
	memset(nes.vram + 1024, 0, 960);
	regions[3] = regions[0];
	regions[0].end = split;
	regions[1] = regions[2] = regions[0];
	regions[1].end = split + 1;
	step_y(&regions[1], (int)split);
	regions[1].parts = true;
	regions[2].end = 240;
	step_y(&regions[2], (int)split + 1);
	regions_n = 3;
	f.calm = 100;
	cart.tiles_made = 0;
	painter_loaded();
	good &= picture() && picture();
	good &= at_most(0, "a line in parts that are the same");
	nes.ppu.oam[0] = (uint8_t)(split - 3), nes.ppu.oam[3] = (uint8_t)below(248);
	good &= at_most(6 * 64, "a sprite comes over it");
	nes.ppu.oam[0] = 255;
	/* and of tiles that are full of dots */
	for (unsigned i = 0; i < 6; i++) {
		static const uint8_t masks[] = { 0x1e, 0x1e, 0x1c, 0x16 }, palettes[] = { 0, 0x50, 0x05, 0x55 };
		unsigned mask = masks[below(4)];

		for (unsigned k = 0; k < ROM; k += 1024)
			memset(rom + k, k >> 10 & 1 ? 0 : 255, 8), memset(rom + k + 8, i & 1 ? 255 : 0, 8);
		for (unsigned k = 0; k < 4; k++)
			memset(nes.vram + 1024 * (k >> 1) + 0x3c0 + 32 * (k & 1), palettes[below(4)], 32);
		for (unsigned k = 0; k < 3; k++)
			regions[k].mask = mask;
		lines_maps_written = 1;
		cart.tiles_made = 0;
		painter_loaded();
		good &= picture() && picture();
	}
	/* and of tiles in RAM, which get dots before the next picture and lose them again */
	for (unsigned k = 0; k < 3; k++)
		memset(regions[k].chr, ROM / 1024, 8), regions[k].mask = 0x1e;
	for (unsigned i = 0; i < 6; i++) {
		for (unsigned k = 0; k < 16; k++)
			write_tile(k, i & 1 ? (uint8_t)(1 + below(254)) : 0);
		good &= picture() && picture();
	}
	/* one region without tiles and sprites, and then it gets another colour */
	regions[2].mask = 2;
	regions[1] = regions[2];
	regions[0].mask = 0x1e;
	for (unsigned i = 0; i < 4; i++) {
		if (i > 1)
			regions[1].pal[0] = regions[1].pal[16] ^= 1, regions[2] = regions[1];
		good &= picture();
	}
	regions_n = 1;
	regions[0] = regions[3];
	f.calm = 0;
	P.line0 = NULL;					/* in the middle again */
	painter_loaded();
	good &= picture() && picture();
	/* lines below go another way than those above */
	regions_n = 2;
	regions[0].end = low;
	regions[1] = regions[0];
	regions[1].end = 240;
	step_y(&regions[1], (int)low);
	regions[1].x += 1 + below(7);
	good &= at_most(264 * (232 - low + 24), "the lower part goes another way");
	regions[1].x += 8;
	good &= at_most(264 * (232 - low + 8), "the lower part goes on");
	good &= at_most(0, "both stand still");
	return good;
}

/* Banks have numbers, and these begin again at some time */
static bool numbers_run_out(void)
{
	region_t *up = &regions[0], *low = &regions[1];
	bool good = true;

	memset(&f, 0, sizeof(f));
	f.tile_kinds = 8;
	new_memory(true);
	regions_n = 2;
	new_region(up);
	new_region(low);
	up->end = 100;
	low->end = 240;
	up->mask = low->mask = 0x1e;
	painter_loaded();
	/* the lower part stays until then, and when it gets a number that is its old one, it has changed, too */
	for (unsigned i = 0; i < 40; i++) {
		up->chr[0] = up->chr[4] = (uint8_t)(i + 1);
		for (unsigned k = 0; P.banks_n == BANKS && k < 8; k++)
			low->chr[k] ^= 1;
		good &= picture();
	}
	/* One part now.  After a second picture with bank 0 it goes to bank 1, and what is known of that is wrong when
	 * these are others.  Else the whole picture is another one, so that nobody asks what has changed */
	regions_n = 1;
	up->end = 240;
	painter_loaded();
	for (unsigned i = 0; i < 40; i++) {
		bool first = P.banks_n == 1;

		if (first) {				/* with another colour, so that it is not the same picture again */
			up->pal[0] = up->pal[16] ^= 1;
			good &= picture();
		} else
			up->x ^= 256;
		for (unsigned k = 0; k < 8; k++)
			if (!first || k % 4 != (i > 1))
				up->chr[k] = (uint8_t)below(64);
		good &= picture();
	}
	if (!good)
		puts("numbers begin again, and something is taken for what had them before");
	return good;
}

/* Nothing changes but what the board makes of the same maps, banks and sprites: a few rows of cells below tiles, and
 * then the patterns of sprites */
static bool other_answers(void)
{
	bool good = true;

	memset(&f, 0, sizeof(f));
	f.tile_kinds = 8;
	f.sprites_n = 40;
	new_memory(true);
	regions_n = 2;
	new_region(&regions[0]);
	new_region(&regions[1]);
	regions[0].end = 200;
	regions[1].end = 240;
	regions[1].kind = RUN_CELLS;
	regions[1].mask = 0x1e;
	painter_loaded();
	for (unsigned i = 0; i < 6; i++) {
		good &= picture();
		regions[1].turn = i & 2;
	}
	regions_n = 1;
	regions[0].end = 240;
	regions[0].function = 1;
	regions[0].mask = 0x1e;
	for (unsigned i = 0; i < 9; i++) {
		good &= picture();
		answer = 10 + (i & 2);
		if (i < 5)
			continue;
		regions[0].kind = RUN_TILES;
		regions[0].parts = true;			/* and sprites of 16 lines everywhere */
		regions[0].sprite_ctrl = 0x20;
		f.sprites_n = 0;
		for (unsigned k = 0; k < 64; k++)
			new_sprite(k), nes.ppu.oam[4 * k] = (uint8_t)(k * 4);
	}
	if (!good)
		puts("the board says something else, and it is taken for the same picture");
	return good;
}

/* What a picture leaves behind for the one after the next: what was there goes away for a picture or two, and comes
 * back.  A few pictures each, which films by chance meet too seldom */
static bool two_parts(void)			/* lines 0-119 and 120-239, of other colours */
{
	memset(&f, 0, sizeof(f));
	f.tile_kinds = 8;
	new_memory(true);
	regions_n = 2;
	for (unsigned i = 0; i < 2; i++) {
		new_region(&regions[i]);
		regions[i].kind = RUN_TILES;
		regions[i].mask = 0x1e;
		regions[i].sprite_ctrl = regions[i].function = 0;
		regions[i].pal[1] = (uint8_t)(1 + i);
		regions[i].end = 120 + 120 * i;
	}
	for (unsigned i = 0; i < 64; i++)
		nes.ppu.oam[4 * i] = 255;
	painter_loaded();
	return picture();
}
static bool one_part(void)
{
	bool good = two_parts();

	regions_n = 1;
	regions[0].end = 240;
	return good && picture();
}
static bool comes_back(void)
{
	enum { most = 0x400000 };
	region_t *up = &regions[0], *low = &regions[1], was;
	bool good = true;

	/* a picture in two calls; then the upper part is drawn already, and all comes in one call; then it is tiles again */
	good &= two_parts();
	for (unsigned i = 0; i < 2; i++) {
		f.calls = 100;
		good &= picture();
		f.calls = 0;
		up->kind = RUN_DRAWN;
		if (i)					/* and the lower part has the colours of the upper one */
			memcpy(low->pal, up->pal, 32);
		good &= picture();
		up->kind = RUN_TILES;
		good &= picture();
		low->pal[1] ^= 1;
	}
	if (!good)
		puts("lines that were drawn by themselves for one picture");

	/* The lower part always has new colours, new banks or new sprites, so that at some time it takes the place of those
	 * of the upper part, in the same picture.  The upper part then has what the lower one has */
	for (unsigned what = 0; what < 3 && good; what++) {
		good &= two_parts();
		low->ctrl = up->ctrl;
		memcpy(low->pal, up->pal, 32);
		memcpy(low->chr, up->chr, 8);
		memcpy(low->sprite_chr, up->sprite_chr, 8);
		memcpy(low->map, up->map, 4);
		for (unsigned i = 0; i < 64; i++)
			new_sprite(i), nes.ppu.oam[4 * i] = (uint8_t)(i * 4);
		for (unsigned i = 0; i < 40 && good; i++) {
			was = *up;
			if (what == 0)
				low->pal[1 + i % 3] = (uint8_t)(rnd() & 63);
			else if (what == 1)
				low->chr[0] = low->chr[4] = (uint8_t)((low->chr[0] + 1) & 63);
			else
				low->pal[17 + i % 3] = (uint8_t)(rnd() & 63);
			good &= picture();
			memcpy(up->pal, low->pal, 32);
			memcpy(up->chr, low->chr, 8);
			memcpy(up->sprite_chr, low->sprite_chr, 8);
			good &= picture();
			*up = was;
			good &= picture();
		}
		if (!good)
			printf("colours, banks or sprites (%u) that went in the picture that used them\n", what);
	}

	/* the lower part goes on where the upper one ends, but one thing is another */
	for (unsigned what = 0; what < 6 && good; what++) {
		good &= two_parts();
		*low = *up;
		low->end = 240;
		step_y(low, 120);
		for (unsigned i = 0; i < 64; i++)
			new_sprite(i), nes.ppu.oam[4 * i] = (uint8_t)(i * 4);
		for (unsigned i = 0; i < 8; i++)
			if (what == 0)
				low->chr[i] ^= 1;
			else if (what == 1)
				low->sprite_chr[i] ^= 1;
			else if (what == 2)
				low->map[i & 3] = up->map[i & 3] ^ 1;
			else if (what < 5)
				low->pal[1 + i % 3 + (what == 4 ? 16 : 0)] ^= 1 + i / 3;
		if (what == 5)
			low->x = (low->x + 8) & 511;
		good &= picture() && picture();
		if (!good)
			printf("a part that goes on with another thing (%u)\n", what);
	}

	/* the picture goes down and up again, or the other way, and the sprite is not there any more */
	for (unsigned i = 0; i < 64 && good; i++) {
		int far = 1 + (int)(i & 15);

		good &= one_part();
		if (i & 16)
			far = -far;
		nes.ppu.oam[0] = (uint8_t)(i & 16 ? SHOWN_END - 2 - below(8) : below(8) + 1);
		nes.ppu.oam[2] = 0;
		good &= picture();
		step_y(up, far);
		nes.ppu.oam[0] = 255;
		good &= picture();
		if (i & 32) {				/* another picture where only sprites change */
			nes.ppu.oam[4] = 100;
			good &= picture();
		}
		step_y(up, -far);
		good &= picture();
		if (!good)
			printf("a sprite that stays at the %s when the picture goes %d lines and back\n", i & 16 ? "bottom" : "top",
				far);
	}

	/* A large game with cells, and then a small one: behind its tiles there is nothing */
	memset(&f, 0, sizeof(f));
	f.tile_kinds = 8;
	new_memory(true);
	regions_n = 1;
	new_region(up);
	up->end = 240;
	up->kind = RUN_CELLS;
	up->mask = 0x1e;
	painter_loaded();
	for (unsigned i = 0; i < 20; i++) {
		up->x += 64;
		good &= picture();
	}
	a_game(0x2000, 0);
	for (unsigned i = 0; i < 8; i++)
		up->chr[i] = up->sprite_chr[i] = (uint8_t)i;
	up->map[0] = up->map[1] = up->map[2] = up->map[3] = 0;
	painter_loaded();
	for (unsigned i = 0; i < 3; i++) {
		up->pal[5] ^= 1;
		good &= picture();
	}
	if (!good)
		puts("a small game behind a large one");

	/* as much memory for patterns as the head of a file can ask for; its last tiles are in use */
	a_game(0, 0);
	cart.chr = NULL;
	cart.chr_ram = calloc(1, most);
	cart.chr_ram_size = most;
	cart.tiles = malloc(most / 16 * 17);
	if (!cart.chr_ram || !cart.tiles)
		exit(2);
	painter_loaded();
	for (unsigned i = 0; i < 8; i++)
		large[i] = cart.chr_ram + most - 0x2000 + 1024 * i;
	regions[0].ctrl = regions[0].sprite_ctrl = 0;
	for (unsigned i = 0; i < 20; i++) {
		unsigned at = most - 1 - below(0x1000);

		up->kind = i < 10 ? RUN_TILES : RUN_CELLS;
		cart.chr_ram[at] = (uint8_t)rnd();
		tiles_changed(cart.chr_ram + at);
		good &= picture();
	}
	for (unsigned i = 0; i < 8; i++)
		large[i] = NULL;
	free(cart.chr_ram);
	free(cart.tiles);
	a_game(ROM, RAM);
	if (!good)
		puts("a game with very much memory for patterns");
	return good;
}

int main(int argc, char **argv)
{
	unsigned cases = argc > 1 ? (unsigned)atoi(argv[1]) : 1000, from = argc > 2 ? (unsigned)atoi(argv[2]) : 0;
	unsigned wrong = 0;
	unsigned most = getenv("LIMIT") ? 1 : 5;		/* test/mutants.sh: one is enough */

	say = argc > 3;
	setvbuf(stdout, NULL, _IOLBF, 0);
	for (unsigned i = 0; i < 512; i++)
		nes_rgb[i] = (uint16_t)(i * 40503u >> 3 ^ i);
	for (unsigned i = 0; i < 512 * 512; i++)		/* no colour may become another one by it */
		if ((nes_rgb[i & 511] ^ nes_rgb[i >> 9]) == mark)
			mark++, i = 0;
	for (unsigned n = from; n < from + cases && wrong < most; n++) {
		unsigned pictures, p;

		seed = (n + 1) * 2654435761u | 1;
		for (unsigned i = 0; i < 4; i++)
			rnd();
		if (n == from && cases > 1)
			wrong += !numbers_run_out() + !other_answers() + !comes_back();
		if (n % 4 == 0 && !thrifty()) {
			printf("case %u: too much is drawn\n", n);
			wrong++;
		}
		new_film();
		f.small = n % 2;
		pictures = f.riot > 1 || f.small ? 60 + below(60) : 2 + below(39);
		new_memory(true);
		new_regions();
		if (f.small)
			new_world();
		for (unsigned i = 0; f.pairs && !f.small && i < 64; i += 2) {	/* one in front of the other, but behind the background */
			uint8_t *o = nes.ppu.oam + 4 * i;

			o[2] |= 0x20;
			o[4] = o[0], o[6] = o[2] & 0xdf, o[7] = (uint8_t)(o[3] + below(4));
		}
		lines_maps_written = chance(50);
		painter_loaded();
		for (p = 0; p < pictures; p++) {
			if (p)
				changes(false), goes_back(p == 1);
			if (chance(f.again)) {			/* a reset, a state */
				new_memory(chance(10));
				painter_loaded();
				n_loaded++;
			}
			n_dots = 0;
			if (!picture()) {
				printf("case %u, picture %u of %u: %lu dots are wrong\n", n, p, pictures, n_dots);
				wrong++;
				break;
			}
		}
	}
	printf("%u films, %lu pictures (%lu not seen), %lu calls, %lu runs (%lu of cells, %lu drawn already), ",
		cases, n_pictures, n_blind, n_calls, n_runs, n_cells, n_drawn);
	printf("%lu lines in parts, %lu times loaded, %lu times only what was needed\n", n_parts, n_loaded, n_thrifty);
	if (wrong)
		printf("%u FILMS ARE WRONG\n", wrong);
	else
		puts("all dots are right");
	return wrong != 0;
}
