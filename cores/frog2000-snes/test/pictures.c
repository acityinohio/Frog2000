/* SPDX-License-Identifier: MIT
 *
 * test/pictures.c [PICTURES [SEED]]: the fast painter (painter.c) beside the simple one (ppu.c), as test/painter.c, but as games do
 * it: a program sets the ports before the picture and at some lines, the same in each picture, and from picture to picture
 * one or two small things change: a sprite moves, a number of the program is another one, a tile.  So most of a picture is as it
 * was, and what painter.c leaves out has to be right.  Some programs do what the heavy scenes of games do: ports get values in every
 * line or every few lines, while the layers go on moving from picture to picture and their maps are written at the edges.  Pictures
 * are left out, states loaded, and at times a long DMA goes on into the next picture.
 */
#define main painter_main
#include "test/painter.c"
#undef main

static unsigned byte(void) { return rnd() >> 9 & 255; }
static void bright(void) /* as libretro.c makes the table */
{
	for (unsigned b = 1; b < 16; b++)
		for (unsigned c = 0; c < 32; c++)
			snes_sixth[b][c] = (uint8_t)((c << 3 | c >> 2) * (b + 1) / 16 >> 2);
}
typedef struct {
	uint8_t port, v;
} wr_t;
typedef struct {
	uint8_t line, n;
	wr_t w[12];
} ev_t;
#define EV 2400
static ev_t ev[EV];
static int evs; /* sorted by line; line 0: before the picture */
static uint8_t oam[544];
static uint8_t cg[512];
static unsigned start_math; /* 2131 of a program with colour math */

static void some_tiles(unsigned from, unsigned words)
{
	unsigned kind = 0, last = 0, col = 0;
	for (unsigned i = 0; i < words; i++) {
		unsigned v = byte() | byte() << 8;
		if (!(i & 15)) {
			kind = upto(9);
			col = byte();
		}
		switch (kind) {
		case 0:
		case 1:
			v = 0;
			break;
		case 2:
			v = (col & 1 ? 255 : 0) | (col & 2 ? 0xff00 : 0);
			break; /* one colour */
		case 3:
			if (i & 7)
				v = last;
			else
				last = v;
			break;
		case 4:
			v |= ~(v >> 8) & 255;
			break;
		case 5:
			v = 0xffff;
			break;
		case 6:
			v &= byte() | byte() << 8;
			break;
		default:
			break;
		}
		word(from + i, v);
	}
}
static void some_map(unsigned from, unsigned words, unsigned attr)
{
	unsigned base = byte() * 4, few = one_in(2) ? 15 : 0xff;
	for (unsigned i = 0; i < words; i++)
		word(from + i, ((base & ~few) | (byte() & few) | (byte() << 8 & 0xfc00)) & attr);
}
static ev_t *add(unsigned line)
{
	int i = evs;
	if (evs == EV)
		return NULL;
	while (i > 0 && ev[i - 1].line > line) {
		ev[i] = ev[i - 1];
		i--;
	}
	evs++;
	memset(&ev[i], 0, sizeof(ev[i]));
	ev[i].line = (uint8_t)line;
	return &ev[i];
}
static void put(ev_t *e, unsigned port, unsigned v)
{
	if (e && e->n < 12)
		e->w[e->n++] = (wr_t){ (uint8_t)port, (uint8_t)v };
}
static int modes = -1;
static enum {
	ANY,
	GAME,
	TALL,
	MOVING,
	LINES
} kind_of; /* what a program does: anything, what games do, 239 lines with changes near line 224, sprites that move over colour math,
	      other values in many lines */
static int game, moving, lined;
static int speed[8]; /* how far each scroll register goes from picture to picture */
static void one_event(ev_t *e)
{
	unsigned r, v;
	switch (upto(16)) {
	case 0:
	case 1:
		r = 0x0d + upto(8);
		v = one_in(3) ? upto(1024) : upto(24);
		put(e, r, v);
		put(e, r, v >> 8);
		break;
	case 2:
		r = 0x1b + upto(6);
		put(e, r, byte());
		put(e, r, upto(3));
		break;
	case 3:
		put(e, 0x32, byte());
		break;
	case 4:
		put(e, 0x21, one_in(3) ? 0 : byte());
		put(e, 0x22, byte());
		put(e, 0x22, byte());
		break;
	case 5:
		put(e, 0x26 + upto(4), byte());
		break;
	case 6:
		put(e, 0x00, one_in(3) ? 0x80 | byte() : one_in(2) ? 15 : upto(16));
		break;
	case 7:
		put(e, 0x2c + upto(2), byte() | (one_in(2) ? 0x11 : 0));
		break;
	case 8:
		put(e, 0x30, byte());
		break;
	case 9:
		put(e, 0x31, byte());
		break;
	case 10:
		if (one_in(4)) {
			put(e, 0x06, one_in(2) ? byte() : byte() & 0x3f);
		} else
			put(e, 0x23 + upto(3), byte());
		break;
	case 11:
		put(e, 0x07 + upto(6), byte());
		break;
	case 12:
		if (one_in(3))
			put(e, 0x05, modes < 0 || one_in(8) ? byte() : (byte() & 0xf8) | (unsigned)modes);
		else
			put(e, 0x2a + upto(6), byte());
		break;
	case 13:
		if (one_in(3))
			put(e, 0x33, one_in(3) ? byte() & 0x4f : one_in(2) ? 4 : byte() & 0x48);
		break;
	case 14: /* sprites: the address, a word or two */
		put(e, 0x02, byte());
		put(e, 0x03, (one_in(3) ? 0x80 : 0) | one_in(8));
		if (one_in(2)) {
			put(e, 0x04, byte());
			put(e, 0x04, byte());
			if (one_in(2))
				put(e, 0x04, byte());
		}
		if (one_in(4))
			put(e, 0x01, one_in(2) ? 0 : byte());
		break;
	default: /* dark, picture memory, light */
		put(e, 0x00, 0x8f);
		put(e, 0x15, 0x80);
		put(e, 0x16, byte());
		put(e, 0x17, byte());
		put(e, 0x18, byte());
		put(e, 0x19, byte());
		put(e, 0x18, byte());
		put(e, 0x19, byte());
		if (!one_in(3))
			put(e, 0x00, one_in(4) ? byte() & 15 : 15);
		break;
	}
}
/* What HDMA does: up to five tables at once, each with a value for every line or every few lines.  Mostly it is the same one again, and
 * some go to ports that change nothing. */
static void tables(void)
{
	for (unsigned n = 1 + upto(5); n; n--) {
		unsigned from = one_in(2) ? 1 : 1 + upto(200), to = one_in(2) ? 224 : from + upto(225 - from), step = one_in(2) ? 1 : 1 + upto(12);
		unsigned what = upto(12), k = upto(what < 3 ? 6 : 8), again = upto(4), v = byte(), one = byte();
		int up = one_in(3) ? 1 : (int)upto(7) - 3, jumps = one_in(4);

		for (unsigned l = from; l <= to; l += step) {
			ev_t *e = add(l);

			if (!again || one_in(again + 1))
				v = jumps ? byte() : v + (unsigned)up;
			switch (what) {
			case 0: case 1: case 2: case 3: /* scrolling */
				put(e, 0x0d + k, v);
				put(e, 0x0d + k, one >> 7);
				break;
			case 4: case 5: /* the edges of a window */
				put(e, 0x26 + (k & 2), v < 128 ? v : 255 - v);
				put(e, 0x27 + (k & 2), v < 128 ? 255 - v : v);
				break;
			case 6: case 7: /* the fixed colour */
				put(e, 0x32, 0x20u << k % 3 | (v & 31));
				if (k & 1)
					put(e, 0x32, 0x80 | (v >> 2 & 31));
				break;
			case 8: /* the colour behind all, or another one */
				put(e, 0x21, k & 1 ? 0 : one);
				put(e, 0x22, v);
				put(e, 0x22, v >> 3 & 127);
				break;
			case 9: /* the matrix, or what a layer has it for: nothing */
				put(e, 0x1b + k % 6, v);
				put(e, 0x1b + k % 6, one & 1);
				break;
			case 10: /* brighter or darker, or the math goes on and off */
				put(e, k & 1 ? 0x00 : 0x31, k & 1 ? (v >> 4 & 15) : v & 16 ? start_math : 0);
				break;
			default: /* a layer comes and goes, or its map */
				put(e, k & 4 ? 0x07 + (k & 3) : 0x2c + (k & 1), k & 4 ? 0x60 | (v >> 1 & 0x1c) : v & 32 ? 0x17 : one & 0x1f);
				break;
			}
		}
	}
}
/* A program with such tables */
static void many_lines(void)
{
	unsigned math = 0x20 | (byte() & 0x1f) | (one_in(3) ? byte() & 0xc0 : 0);

	if (one_in(2)) { /* the main screen shows little, and the second one shines through it */
		poke(0x2c, one_in(2) ? 0x10 | 1u << upto(3) : 0x10);
		poke(0x2d, one_in(2) ? 1u << upto(3) : byte() & 7);
		poke(0x30, one_in(4) ? byte() : 2);
		poke(0x31, math);
		if (one_in(2))
			cg[0] = cg[1] = 0;
	}
	start_math = sn.reg[0x31] ? sn.reg[0x31] : math;
	for (unsigned i = 0; i < 8; i++)
		speed[i] = one_in(2) ? 0 : (int)upto(9) - 4;
	speed[upto(8)] *= 40; /* a map goes by in some pictures */
	tables();
	if (one_in(3)) { /* dark above and below, and then the program writes to the picture memory */
		unsigned a = 1 + upto(30), b = 224 - upto(30);

		for (int i = 0; i < 2; i++) {
			unsigned dark = i ? b : 1, light = i ? 225 : a, n = 3 + upto(6);
			ev_t *e;

			for (put(add(dark), 0x00, 0x80); n && dark + 1 < light; n--) {
				e = add(dark + 1 + upto(light - dark - 1));
				put(e, 0x15, one_in(2) ? 0x80 : 0x81);
				put(e, 0x16, byte());
				put(e, 0x17, byte());
				for (int k = 0; k < 6; k++)
					put(e, 0x18 + (k & 1), byte());
			}
			put(add(light), 0x00, 15);
		}
	}
}
static void new_program(void)
{
	static const uint8_t mode[] = { 1, 1, 1, 1, 0, 3, 7, 7, 2, 4, 5, 6 };
	ev_t *e;
	evs = 0;
	modes = mode[upto(12)];
	kind_of = upto(8);
	game = kind_of != ANY;
	if (kind_of > LINES)
		kind_of = kind_of == LINES + 1 ? LINES : GAME;
	moving = kind_of == MOVING;
	lined = kind_of == LINES;
	if (game) {
		static const uint8_t m[] = { 0, 1, 1, 1, 3, 1, 7, 2, 4 };
		modes = m[upto(lined ? 9 : 5)];
	}
	poke(0x05, (unsigned)modes | (byte() & (one_in(3) ? 0xf8 : 8)));
	poke(0x00, one_in(4) ? byte() & 15 : 15);
	poke(0x06, one_in(10) ? byte() & (one_in(2) ? 15 : 255) : 0);
	for (unsigned r = 0x23; r <= 0x2b; r++)
		poke(r, one_in(3) ? byte() : 0);
	poke(0x2c, one_in(4) ? byte() : 0x1f);
	poke(0x2d, one_in(2) ? byte() : 0);
	poke(0x2e, one_in(3) ? byte() : 0);
	poke(0x2f, one_in(3) ? byte() : 0);
	poke(0x30, one_in(3) ? byte() : one_in(2) ? 2 : 0);
	poke(0x31, one_in(2) ? byte() : 0);
	poke(0x32, 0xe0);
	if (one_in(2))
		poke(0x32, byte());
	if (game) {
		poke(0x06, 0);
		poke(0x33, one_in(6) ? 4 : 0);
		if (!one_in(moving ? 4 : 2)) {
			poke(0x2d, byte());
			poke(0x30, one_in(moving ? 4 : 2) ? 2 : moving && one_in(2) ? 0xc0 | (byte() & 0x33) : byte());
			poke(0x31, byte());
			if (moving && one_in(3))
				for (int c = 0; c < 3; c++)
					poke(0x32, 0x20u << c);
		}
	} else
		poke(0x33, (one_in(4) ? 4 : 0) | (one_in(12) ? 8 : 0) | (one_in(12) ? 1 : 0) | (one_in(12) ? 2 : 0) | (one_in(3) ? 0x40 : 0));
	poke(0x1a, one_in(2) ? 0 : byte());
	for (unsigned i = 0, much = one_in(3) ? 0x2000 : 0x300, turns = one_in(2); i < 4; i++) {
		unsigned v = i == 0 || i == 3 ? 0x40 + upto(much) : !turns || one_in(4) ? 0 : upto(0x200) - 0x100;
		poke(0x1b + i, v & 255);
		poke(0x1b + i, v >> 8 & 255);
	}
	poke(0x01, one_in(2) ? 0x02 : byte());
	poke(0x07, 0x60 | upto(4));
	poke(0x08, 0x68 | upto(4));
	poke(0x09, 0x70 | upto(4));
	poke(0x0a, 0x78 | upto(4));
	poke(0x0b, byte() & 0x33);
	poke(0x0c, byte() & 0x33);
	for (unsigned r = 0x0d; r < 0x15; r++) {
		poke(r, byte());
		poke(r, upto(4));
	}
	/* the sprites: sane, or many in a few places */
	{
		unsigned kind = upto(4), n = moving ? 1 + upto(8) : game ? upto(24) : one_in(3) ? 128 : upto(60), x0 = byte(), y0 = byte();
		for (unsigned i = 0; i < 128; i++) {
			oam[i * 4] = (uint8_t)(kind == 0 ? x0 + upto(60) : byte());
			oam[i * 4 + 1] = (uint8_t)(i >= n ? 240 : kind == 1 ? y0 + upto(30) : byte());
			oam[i * 4 + 2] = (uint8_t)byte();
			oam[i * 4 + 3] = (uint8_t)(byte() & (kind == 2 ? 0xcf : 0xff));
		}
		for (unsigned i = 512; i < 544; i++)
			oam[i] = (uint8_t)(one_in(2) ? 0 : kind == 3 ? byte() : byte() & 0xaa);
	}
	if (lined)
		many_lines();
	else if (one_in(game ? 6 : 2)) { /* HDMA: something in each line, or in every second */
		unsigned from = 1 + upto(100), to = from + upto(224 - from), step = 1 + upto(2), what = upto(8), k = byte();
		for (unsigned l = from; l <= to; l += step) {
			unsigned v = l * (1 + (k & 3)) + k;
			e = add(l);
			switch (what) {
			case 0:
				put(e, 0x32, 0xe0 | (v >> 3 & 31));
				break;
			case 1:
				put(e, 0x21, 0);
				put(e, 0x22, v);
				put(e, 0x22, v >> 1);
				break;
			case 2:
				put(e, 0x26, 100 - (v & 63));
				put(e, 0x27, 100 + (v & 63));
				break;
			case 3:
				put(e, 0x0d, v & 15);
				put(e, 0x0d, 0);
				break;
			case 4:
				put(e, 0x0f, v & 63);
				put(e, 0x0f, 0);
				break;
			case 5:
				put(e, 0x1b, v);
				put(e, 0x1b, 1);
				put(e, 0x1e, v);
				put(e, 0x1e, 1);
				break;
			case 6:
				put(e, 0x0e, v & 7);
				put(e, 0x0e, 0);
				break;
			default:
				put(e, 0x21, k);
				put(e, 0x22, v);
				put(e, 0x22, v >> 1);
				break;
			}
		}
	}
	if (kind_of == TALL) {
		static const uint8_t t[] = { 5, 12, 4, 4, 0, 1, 8 }; /* 512 dots, interlace */

		poke(0x33, 4 | (one_in(6) ? 1 : 0) | (one_in(6) ? 8 : 0));
		for (int i = upto(3); i; i--)
			put(add(214 + upto(16)), 0x33, t[upto(7)]);
	}
	for (unsigned i = one_in(moving ? 2 : 3) ? 0 : upto(moving ? 4 : one_in(3) && !game ? 40 : 6); i; i--)
		one_event(add(one_in(3) ? 1 + upto(239) : one_in(2) ? 215 + upto(24) : 8 * upto(28) + 1 + upto(3)));
}
static uint16_t s_scroll[8];
static void change_program(void)
{
	int i;
	if (lined) {
		for (i = 0; i < 8; i++)
			s_scroll[i] = (uint16_t)((s_scroll[i] + speed[i]) & 1023);
		if (one_in(3)) { /* what comes into view is written: a column or a row of a map, or the tiles have changed */
			unsigned from = byte() << 7 | (byte() & 127), by = one_in(2) ? 1 : 32;

			if (one_in(3))
				some_tiles(from & 0x7ff0 & (0x5fff >> upto(3)), 16u << upto(5));
			else for (unsigned n = 32; n; n--, from += by)
				word(0x6000 | (from & 0x1fff), byte() | (byte() & (one_in(2) ? 0xff : 0x1c)) << 8);
		}
		if (one_in(2))
			return;
	}
	if (game && !one_in(moving ? 6 : 2)) { /* sprites move */
		for (unsigned k = 1 + upto(3); k; k--) {
			i = (int)upto(moving ? 8 : 24) * 4;
			switch (upto(6)) {
			case 0:
			case 1:
			case 2:
				oam[i] = (uint8_t)(oam[i] + upto(9) - 4);
				oam[i + 1] = (uint8_t)(oam[i + 1] + upto(9) - 4);
				break;
			case 3:
				oam[i + 3] = (uint8_t)byte();
				break;
			case 4:
				oam[i + 2] = (uint8_t)byte();
				break;
			default:
				oam[512 + i / 16] ^= (uint8_t)(1u << upto(8));
				break;
			}
		}
		return;
	}
	switch (upto(evs ? 14 : 7)) {
	case 0:
		i = (int)upto(128) * 4;
		oam[i] = (uint8_t)(oam[i] + upto(9) - 4);
		break;
	case 1:
		i = (int)upto(128) * 4 + 1;
		oam[i] = (uint8_t)(oam[i] + upto(9) - 4);
		break;
	case 2:
		i = (int)upto(544);
		oam[i] = (uint8_t)byte();
		break;
	case 3:
	case 4: {
		unsigned a = byte() | (byte() & 0x7f) << 8;
		for (unsigned n = 1 + upto(3); n; n--)
			word(a + upto(16), one_in(3) ? 0 : byte() | byte() << 8);
		break;
	}
	case 5:
		cg[upto(512)] = (uint8_t)byte();
		break;
	case 6:
		one_event(add(one_in(2) ? 0 : 1 + upto(239)));
		break;
	case 7:
	case 8:
		i = (int)upto((uint32_t)evs);
		if (ev[i].n)
			ev[i].w[upto(ev[i].n)].v = (uint8_t)byte();
		break;
	case 9:
		i = (int)upto((uint32_t)evs);
		if (ev[i].n)
			ev[i].w[upto(ev[i].n)].v ^= (uint8_t)(1u << upto(8));
		break;
	case 10:
	case 11:
		i = (int)upto((uint32_t)evs);
		if (ev[i].line > 1 && (i == 0 || ev[i - 1].line < ev[i].line))
			ev[i].line--;
		break;
	case 12:
		i = (int)upto((uint32_t)evs);
		if (ev[i].line && ev[i].line < 239 && (i == evs - 1 || ev[i + 1].line > ev[i].line))
			ev[i].line++;
		break;
	default:
		i = (int)upto((uint32_t)evs);
		memmove(ev + i, ev + i + 1, (size_t)(evs - 1 - i) * sizeof(*ev));
		evs--;
		break;
	}
}
static uint8_t flags;
static uint8_t rega[240][64];
static int bad_line;
static void line(void)
{
	uint8_t late = sn.obj_over;
	uint16_t from = sn.mosaic_from, from2;
	uint8_t size = sn.mosaic_size, size2;
	memcpy(rega[sn.v], sn.reg, 64);
	sn.obj_over = flags;
	ref_line();
	flags = sn.obj_over;
	sn.obj_over = late;
	from2 = sn.mosaic_from;
	size2 = sn.mosaic_size;
	sn.mosaic_from = from;
	sn.mosaic_size = size;
	fast_line();
	if (sn.mosaic_from != from2 || sn.mosaic_size != size2 || snes_wide != ref_wide)
		bad_line = sn.v;
}
static uint8_t start[64];
static int16_t s_m7[8];
static uint16_t s_fixed;
/* the ports as they were at the start of the picture, then the memories: as a game does it while nothing is drawn */
static void before(void)
{
	sn.vblank = 1;
	for (unsigned r = 0; r < 0x34; r++)
		if (r < 2 || (r >= 5 && r < 0x0d) || r == 0x1a || (r >= 0x23 && r != 0x32))
			poke(r, start[r]);
	for (unsigned i = 0; i < 8; i++) {
		poke(0x0d + i, s_scroll[i]);
		poke(0x0d + i, s_scroll[i] >> 8);
	}
	for (unsigned i = 0; i < 6; i++) {
		poke(0x1b + i, (uint16_t)s_m7[i] & 255);
		poke(0x1b + i, (uint16_t)s_m7[i] >> 8);
	}
	/* mode 7 has a scroll register of its own, shared ports */
	for (int i = 0; i < 3; i++)
		poke(0x32, 0x20u << i | (s_fixed >> 5 * i & 31));
	poke(0x02, 0);
	poke(0x03, 0);
	for (unsigned i = 0; i < 544; i++)
		poke(0x04, oam[i]);
	poke(0x02, start[2]);
	poke(0x03, start[3]);
	poke(0x21, 0);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, cg[i]);
}
static void save_start(void)
{
	memcpy(start, sn.reg, 64);
	memcpy(s_scroll, sn.scroll, 16);
	memcpy(s_m7, sn.m7, 16);
	s_fixed = sn.fixed;
}
static int at_event;
static void events(int l)
{
	while (at_event < evs && ev[at_event].line <= l) {
		for (int i = 0; i < ev[at_event].n; i++)
			poke(ev[at_event].w[i].port, ev[at_event].w[i].v);
		at_event++;
	}
}
/* ---------------------------------------------------------------- two that went wrong once */
static void sprite(unsigned x, unsigned y)
{
	poke(0x02, 0);
	poke(0x03, 0);
	poke(0x04, x);
	poke(0x04, y);
	poke(0x04, 1);
	poke(0x04, 0x20);
}
static int parts = -1; /* a bit for each of five parts of the picture: where the only sprite goes there */
static unsigned stays;	/* and for each part in which it stays where it was in the one above */
static unsigned at_port = 0x33;
static int at_again;	/* the port gets another value at this line */
static unsigned again_v;
static void (*at_each)(unsigned line);	/* what a program does at each line */
static unsigned one_picture(const char *what, int at, unsigned v)	/* a port, 2133 mostly, gets v at a line */
{
	unsigned lines, laced, n;
	const uint16_t *o;

	sn.vblank = 0;
	sn.field ^= 1;
	sn.obj_over = flags = 0;
	for (sn.v = 1; sn.v <= (sn.reg[0x33] & 4 ? 239 : 224); sn.v++) {
		if (sn.v == at)
			poke(at_port, v);
		if (at_again && sn.v == at_again)
			poke(at_port, again_v);
		if (at_each)
			at_each(sn.v);
		if (parts >= 0 && sn.v % 40 == 20 && !(stays >> sn.v / 40 & 1))
			sprite(parts >> sn.v / 40 & 1 ? 40 : 160, sn.v + 4u);
		line();
	}
	ppu_finish();
	sn.vblank = 1;
	snes_alone = ref_alone = 0;
	lines = sn.reg[0x33] & 4 ? 239 : 224;
	laced = sn.reg[0x33] & 1;
	n = show(lines, laced);
	o = painter_show(lines, laced, room);
	if (!memcmp(o, shown, n * 2) && sn.obj_over == flags)
		return 0;
	printf("WRONG %s\n", what);
	return 1;
}
/* the first screen is black everywhere and gets a colour only where BG1 is; a sprite moves somewhere else */
static unsigned sprite_beside_black(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	for (unsigned y = 0; y < 32; y++)
		for (unsigned x = 0; x < 32; x++)
			word(0x1000 + y * 32 + x, x < 10);
	poke(0x02, 0);
	poke(0x03, 0);
	for (unsigned i = 0; i < 544; i++)
		poke(0x04, i < 512 ? 240 : 0);
	poke(0x2c, 0x11);
	poke(0x30, 0xc0);
	poke(0x31, 0x01);
	poke(0x32, 0x9f);
	poke(0x21, 1);
	poke(0x22, 0x1f);
	poke(0x22, 0);
	for (unsigned i = 0; i < 4; i++) {
		if (i != 1)
			sprite(160 + i / 2, 100);	/* 160, the same, 161, the same */
		wrong += one_picture("a sprite beside a black screen", 0, 0);
	}
	return wrong;
}
/* 239 lines; from line 222 on there are 512 dots, or interlace, and in the next pictures not */
static unsigned across_line_224(void)
{
	static const uint16_t colour[] = { 0x001f, 0x001f, 0x001f, 0x03e0, 0x7c00, 0x7c1f, 0x7fff, 0x03e0, 0x7c1f, 0x7fff };
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x2c, 0);
	poke(0x30, 0);
	poke(0x31, 0);
	for (unsigned i = 0; i < 10; i++) {
		poke(0x21, 0);
		poke(0x22, colour[i] & 255);
		poke(0x22, colour[i] >> 8);
		poke(0x0e, i < 3 ? 0 : i == 3 || i == 7 ? 2 : 7);
		poke(0x0e, 0);
		poke(0x33, 4);
		wrong += one_picture("512 dots or interlace from line 222 on, and the pictures behind it", i == 3 || i == 7 ? 222 : 0, i == 3 ? 12 : 5);
	}
	return wrong;
}
/* the sprite is somewhere else in each part, more of them than the painter keeps, and goes from side to side in some of them */
static unsigned sprites_in_parts(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	poke(0x02, 0);
	poke(0x03, 0);
	for (unsigned i = 0; i < 544; i++)
		poke(0x04, i < 512 ? 240 : 0);
	poke(0x2c, 0x10);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	for (unsigned i = 0; i < 100; i++) {
		parts = (int)((i * 7 ^ i >> 2) & 31);
		stays = i < 40 ? 0 : (i * 13 ^ i >> 3) & 30;
		wrong += one_picture(stays ? "a sprite that stays in some parts of the picture, others than in the last one" :
				     "a sprite that is somewhere else in each part of the picture", 0, 0);
	}
	parts = -1;
	stays = 0;
	return wrong;
}
/* 33 sprites on the same lines: the last one is only seen while another one, far from it, is away.  In the end that one is at -256,
 * where nobody sees it, but it counts */
static unsigned one_sprite_too_many(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	poke(0x2c, 0x10);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	for (unsigned i = 0; i < 11; i++) {
		int left = i > 6;

		poke(0x02, 0);
		poke(0x03, 0);
		for (unsigned k = 0; k < 136; k++) {
			poke(0x04, k < 128 ? k == 32 ? 200 : k == 5 && left ? 0 : k * 4 : 0);
			poke(0x04, k < 128 ? k < 33 && !(k == 5 && i & 1) ? 104 : 240 : k == 128 && left ? 4 : 0);
			poke(0x04, k < 128);
			poke(0x04, k < 128 ? 0x20 : 0);
		}
		wrong += one_picture("one sprite too many on a line", 0, 0);
	}
	poke(0x00, 0x80);		/* nobody looks for sprites, so none is too many */
	return wrong + one_picture("one sprite too many in the dark", 0, 0);
}
/* 512 dots: only the left or only the right half of the tiles changes */
static unsigned a_tile_of_512_dots(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 5);
	poke(0x07, 0x10);
	poke(0x0b, 0);
	poke(0x2c, 1);
	poke(0x2d, 1);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 15);			/* and 16, which lies 512 bytes behind the beginning of the tiles */
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	for (unsigned i = 0; i < 8; i++) {
		word((15 + (i >> 1 & 1)) * 16 + i, 0x5500 | i);
		wrong += one_picture("a tile of 512 dots", 0, 0);
	}
	for (unsigned i = 0; i < 8; i++)
		word(15 * 16 + i, 0xffffu >> i);
	poke(0x33, 1);
	for (unsigned i = 0; i < 2; i++)
		wrong += one_picture("a tile of 512 dots with interlace", 0, 0);
	poke(0x33, 0);
	poke(0x05, 0x15);
	return wrong + one_picture("a tile of 512 dots that is 16 lines high", 0, 0);
}
/* What a line shows is not what it showed in the last picture, because then something had changed further up, or because it does now */
static unsigned changes_further_up(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ffu >> i);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 1);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	at_port = 0x2c;
	for (unsigned i = 0; i < 4; i++) {		/* BG1 is seen above line 50; and in the next picture from line 100 on, too */
		poke(0x2c, 1);
		at_again = i & 1 ? 100 : 0;
		again_v = 1;
		wrong += one_picture("a register that changed further up", 50, i & 1 ? 2 : 0);
	}
	at_again = 0;
	at_port = 0x22;
	poke(0x2c, 1);
	for (unsigned i = 0; i < 4; i++) {		/* colour 1, of which one half is written before the picture */
		poke(0x21, 1);
		poke(0x22, 0x1f);
		if (!(i & 1))
			poke(0x22, 0);
		wrong += one_picture("a colour that changed further up", i & 1 ? 100 : 0, 0x7c);
	}
	at_port = 0x33;
	return wrong;
}
/* BG1 comes to lie over a part of BG2 that is known already, and the other part of BG2 lies in front of BG1 */
static unsigned between_two_priorities(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	poke(0x08, 0x14);
	poke(0x2c, 3);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1400 + i, i & 16 ? 0x2401 : 1);
	for (unsigned v = 0; v < 2; v++) {
		for (unsigned i = 0; i < 0x400; i++)
			word(0x1000 + i, i & 16 ? 0 : v * 0x801);
		wrong += one_picture("a layer between the two priorities of another one", 0, 0);
	}
	return wrong;
}
/* a window begins inside of tiles without a hole, and nothing else has their colours, which change */
static unsigned a_cut_tile(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	poke(0x23, 2);
	poke(0x26, 20);
	poke(0x27, 99);
	poke(0x2c, 1);
	poke(0x2e, 1);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 0x401);
	for (unsigned i = 0; i < 3; i++) {
		poke(0x21, 17);
		poke(0x22, 0x1f << i);
		poke(0x22, 0);
		wrong += one_picture("a tile that a window cuts", 0, 0);
	}
	return wrong;
}
/* the main screen shows nothing, and half of the second one is added to black */
static unsigned half_behind(void)
{
	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	poke(0x2c, 0);
	poke(0x2d, 1);
	poke(0x30, 2);
	poke(0x31, 0x60);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 1);
	poke(0x21, 0);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i < 2 ? 0 : i < 256 ? 0x77 : 0x33);
	unsigned wrong = one_picture("half of the second screen on black", 0, 0);

	/* and a sprite that takes part in it: nothing of BG1 but the first tile lies behind it */
	for (unsigned i = 0; i < 544; i++)
		poke(0x04, i == 0 ? 80 : i == 1 ? 90 : i == 2 ? 1 : i == 3 ? 0x28 : i < 512 ? 240 : 0);
	poke(0x2c, 0x10);
	poke(0x31, 0x70);
	wrong += one_picture("half of the second screen on a sprite", 0, 0);
	/* there each sprite takes part, whatever its palette is */
	sprite(80, 90);
	poke(0x2c, 0);
	poke(0x2d, 0x11);
	wrong += one_picture("half of a sprite on black", 0, 0);
	/* with a mosaic, and BG2 in the left half, which takes part too: two ways to draw in a line that is copied then */
	poke(0x06, 0x33);
	poke(0x08, 0x14);
	poke(0x2c, 2);
	poke(0x2d, 1);
	poke(0x31, 0x62);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1400 + i, i & 16 ? 0 : 0x401);
	return wrong + one_picture("a mosaic and the second screen", 0, 0);
}
/* a mosaic of 4 lines is made smaller on its third line, and the next time there was none above */
static unsigned end_of_a_mosaic(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	poke(0x2c, 1);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ffu >> i);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 1);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	at_port = 0x06;
	for (unsigned i = 0; i < 4; i++) {
		poke(0x06, i & 1 ? 0 : 0x3f);
		wrong += one_picture("the end of a mosaic", 51, 0x0f);
	}
	at_port = 0x33;
	return wrong;
}
/* mosaics of all sizes in all modes, with windows, both priorities and here and there a sprite */
static unsigned mosaics(void)
{
	static const uint8_t modes[] = { 1, 7, 0, 6, 3, 1, 2, 5 };
	unsigned wrong = 0;

	poke(0x07, 0x10);
	poke(0x08, 0x14);
	poke(0x09, 0x18);
	poke(0x0a, 0x1c);
	poke(0x0b, 0x22);
	poke(0x0c, 0x22);
	for (unsigned i = 0; i < 0x4000; i++) {
		unsigned v = rnd() >> 8;

		word(i, i >= 0x1000 && i < 0x2000 ? v & 0xfc3f : v & 3 ? v & v >> 7 : 0);
	}
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, byte());
	for (unsigned i = 0; i < 96; i++) {
		poke(0x00, 15);
		poke(0x05, modes[i & 7]);
		poke(0x06, (byte() & 0xf0) | (i & 16 ? 15 : byte() & 15));
		poke(0x33, i & 8 ? 0x40 : 0);
		for (unsigned r = 0x0d; r < 0x15; r++) {
			poke(r, i & 32 ? 0 : byte());
			poke(r, 0);
		}
		poke(0x1a, byte() & 0xc3);
		for (unsigned r = 0x1b; r < 0x21; r++) {
			poke(r, byte());
			poke(r, r == 0x1b || r == 0x1e);
		}
		for (unsigned r = 0x23; r < 0x2c; r++)
			poke(r, i & 1 ? byte() : 0);
		poke(0x2c, i & 2 ? 0x1f : byte() & 0x1f);
		poke(0x2d, i & 64 ? 0x1f : 0);
		poke(0x2e, byte() & 0x1f);
		poke(0x30, i & 64 ? 2 : 0);
		poke(0x31, i & 64 ? byte() : 0);
		for (unsigned k = 0; k < 544; k++)
			poke(0x04, k < 512 ? (k & 3) == 1 && k > 8 ? 240 : byte() : 0);
		wrong += one_picture("a mosaic", 0, 0);
	}
	return wrong;
}
/* the second layer of mode 7: sprites of each priority before and behind it, windows, which mostly cut both layers in the same way,
 * both screens, math */
static unsigned two_layers_of_mode_7(void)
{
	unsigned wrong = 0;

	poke(0x05, 7);
	poke(0x33, 0x40);
	for (unsigned i = 0; i < 0x4000; i++)
		word(i, (byte() & 31) | (i & 64 ? byte() << 8 : (byte() & 0x8f) << 8));
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, byte());
	for (unsigned i = 0; i < 96; i++) {
		unsigned window = byte() & 15, screens = i & 1 ? 3 : byte() & 3;

		for (unsigned k = 0; i == 90 && k < 0x4000; k++)	/* at last the second layer has no dot of its own */
			word(k, sn.vram[2 * k] | (sn.vram[2 * k + 1] & 0x7fu) << 8);

		poke(0x00, 15);
		poke(0x1a, byte() & 0xc3);
		for (unsigned r = 0x0d; r < 0x21; r++)
			if (r < 0x0f || r > 0x1a) {
				poke(r, byte());
				poke(r, r == 0x1b || r == 0x1e);
			}
		poke(0x23, i & 2 ? window * 17 : i & 4 ? byte() : 0);
		poke(0x25, byte());
		for (unsigned r = 0x26; r < 0x2c; r++)
			poke(r, byte());
		poke(0x2a, i & 8 ? 0 : byte());
		poke(0x2c, 0x10 | screens);
		poke(0x2d, i & 16 ? 0x10 | screens : byte() & 0x13);
		poke(0x2e, i & 2 ? 3 : byte());
		poke(0x2f, i & 2 ? 3 : byte());
		poke(0x30, i & 32 ? byte() & 0xf2 : 0);
		poke(0x31, i & 32 ? (byte() & 0xfc) | (i & 1 ? 3 : byte() & 3) : 0);
		poke(0x01, 0);
		poke(0x02, 0);
		poke(0x03, 0);
		for (unsigned k = 0; k < 544; k++)	/* some have only one priority, 1 to 3 */
			poke(0x04, k >= 512 ? 0 : (k & 3) == 1 && k > 160 ? 240 : (k & 3) != 3 ? byte() : i & 64 ? byte() & 0xfe :
			     (byte() & 0xce) | (1 + i / 2 % 3) << 4);
		wrong += one_picture("the second layer of mode 7", 0, 0);
	}
	/* all dots have the same colour, 21 in the second layer, which lies in front, and only this one changes */
	for (unsigned i = 0; i < 0x4000; i++)
		word(i, 0x9500);
	for (unsigned r = 0x1b; r < 0x21; r++) {
		poke(r, 0);
		poke(r, r == 0x1b || r == 0x1e);
	}
	poke(0x1a, 0);
	poke(0x2c, 3);
	for (unsigned r = 0x2d; r < 0x32; r++)
		poke(r, 0);
	for (unsigned i = 0; i < 6; i++) {
		poke(0x21, 0x15);
		poke(0x22, i * 40);
		poke(0x22, i & 1 ? 0x7c : 3);
		wrong += one_picture("a colour of the second layer of mode 7", 0, 0);
	}
	return wrong;
}
/* columns with offsets, while the layers move from line to line: in the way of a wave, or BG1 a few dots to and fro */
static unsigned wave_kind;
static void a_wave(unsigned line)
{
	unsigned v = wave_kind & 7, at = line * 5 & 63;

	at = at < 32 ? at : 63 - at;
	if (v == 7 && line % 24)		/* now and then */
		return;
	if (v == 0 || v == 6 || v == 7) {
		poke(0x0d, wave_kind >> 3 & 1 ? line & 1 ? 6 : 0 : at);
		poke(0x0d, 0);
	}
	if (v == 1) {
		poke(0x0e, at >> 2);
		poke(0x0e, 0);
	}
	if (v == 2 || v == 6 || v == 7) {
		poke(0x0f, at);
		poke(0x0f, 1);
		poke(0x10, line & 32 ? at >> 1 : at);
		poke(0x10, 0);
	}
	if (v == 3 || (v == 7 && line & 16)) {	/* the offsets themselves */
		poke(0x11, line & 0x78);
		poke(0x11, 0);
		poke(0x12, line >> 4 << 3);
		poke(0x12, 0);
	}
	if (v == 4)
		poke(0x26 + (line & 3), at * 4);
	if (v == 5)
		poke(0x32, 0xe0 | at);
}
static unsigned waves(void)
{
	unsigned wrong = 0;

	poke(0x07, 0x40);
	poke(0x08, 0x44);
	poke(0x09, 0x48);
	poke(0x0b, 0x20);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, byte());
	some_tiles(0, 0x4000);
	at_each = a_wave;
	for (unsigned i = 0; i < 128; i++) {
		wave_kind = i;
		if (!(i & 15)) {
			some_map(0x4000, 0x800, i & 16 ? 0xffff : 0x3fff);
			for (unsigned k = 0; k < 0x400; k++)	/* across and down; BG1, BG2, both or none of them */
				word(0x4800 + k, i & 32 && k & 32 ? 0 : (i & 64 ? k * 6 & 0x3ff : byte()) | (byte() & 0x60) << 8);
		}
		poke(0x00, 15);
		poke(0x05, (i & 8 ? 4 : 2) | (i % 11 ? 0 : byte() & 0x70));
		poke(0x06, i % 13 ? 0 : 0x11 + (byte() & 2));
		poke(0x33, i % 17 ? 0 : 8);
		for (unsigned r = 0x0d; r < 0x13; r++) {
			poke(r, byte());
			poke(r, 0);
		}
		for (unsigned r = 0x23; r < 0x2c; r++)
			poke(r, i % 3 ? 0 : byte());
		poke(0x2c, i & 4 ? 0x13 : 1 + byte() % 3);
		poke(0x2d, i & 2 ? 0x13 : 0);
		poke(0x2e, byte() & 0x13);
		poke(0x30, i & 2 ? 2 : 0);
		poke(0x31, i & 2 ? byte() : 0);
		poke(0x02, 0);
		poke(0x03, 0);
		for (unsigned k = 0; k < 544; k++)
			poke(0x04, k < 512 ? (k & 3) == 1 && k > 40 ? 240 : byte() : 0);
		wrong += one_picture("a wave", 0, 0);
	}
	at_each = NULL;
	return wrong;
}
/* the same with a mosaic, in modes 0 to 4: each line of its blocks can lie a few dots beside the one before, or show other rows or columns */
static unsigned a_mosaic_that_sways(void)
{
	unsigned wrong = 0;

	poke(0x07, 0x41);
	poke(0x08, 0x46);
	poke(0x09, 0x48);
	poke(0x0a, 0x4c);
	poke(0x0b, 0x20);
	poke(0x0c, 0);
	some_map(0x4000, 0x1000, 0xffff);
	poke(0x30, 0);
	poke(0x31, 0);
	poke(0x33, 0);
	at_each = a_wave;
	for (unsigned i = 0; i < 160; i++) {
		unsigned mode = i % 5;

		wave_kind = i / 5;
		if (!(i & 7))				/* offsets for some columns, and for some of them only in one direction */
			for (unsigned k = 0; k < 0x400; k++)
				word(0x4800 + k, byte() & 1 ? 0 : byte() | (byte() & 0xe3) << 8);
		poke(0x00, 15);
		poke(0x05, mode | (i % 3 ? 0 : byte() & 0xf0) | (byte() & 8));
		poke(0x06, (i < 80 ? 1 + i / 20 : byte() & 15) << 4 | (i & 1 ? 15 : byte() & 15));
		for (unsigned r = 0x0d; r < 0x15; r++) {
			poke(r, byte());
			poke(r, byte() & 3);
		}
		for (unsigned r = 0x23; r < 0x2c; r++)
			poke(r, i & 8 ? byte() : 0);
		poke(0x2c, i & 2 ? 0x1f : byte() & 0x1f);
		poke(0x2d, i & 4 ? byte() & 0x1f : 0);
		poke(0x2e, byte() & 0x1f);
		poke(0x30, i & 4 ? 2 : 0);
		poke(0x31, i & 4 ? byte() : 0);
		wrong += one_picture("a mosaic that sways", 0, 0);
	}
	at_each = NULL;
	poke(0x06, 0);
	return wrong;
}
/* a mosaic of 4 lines, and in the middle of one block of it BG3 scrolls, which says how far each column is off */
static unsigned a_mosaic_and_offsets(void)
{
	poke(0x00, 15);
	poke(0x05, 2);
	poke(0x06, 0x31);
	poke(0x07, 0x10);
	poke(0x09, 0x20);
	poke(0x2c, 1);
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ffu >> i);
	for (unsigned i = 0; i < 0x400; i++) {
		word(0x1000 + i, i % 3);
		word(0x2000 + i, 0x2000u | (i & 31) * 8);
	}
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	poke(0x11, 0x40);	/* half of the next value of the same port */
	poke(0x11, 0);
	poke(0x11, 0x40);
	at_port = 0x11;
	unsigned wrong = one_picture("a mosaic and offsets", 51, 0);
	at_port = 0x33;
	return wrong;
}
/* A mosaic over tiles without holes, on one screen or on both.  On the left the first layer hides the second one, which has the other priority there,
 * or a window hides both: then a block can begin in a column that is not seen, two before the first one that is */
static unsigned a_mosaic_of_full_tiles(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x40);
	poke(0x08, 0x44);
	poke(0x0b, 0x11);
	poke(0x2c, 3);
	poke(0x30, 2);
	for (unsigned i = 0; i < 64; i++)
		word(0x1000 + i, i < 16 ? 0 : i & 8 ? byte() | byte() << 8 : 0xffff);	/* the first two bits make a dot of each */
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, byte());
	for (unsigned i = 0; i < 64; i++) {
		unsigned left = byte() & 31, size = i & 32 ? 8 + (byte() & 7) : byte() & 15, front = byte() << 5 & 0x2000, by = byte() & (i & 32 ? 1 : 7);

		for (unsigned k = 0; k < 0x400; k++) {
			unsigned is_left = (k & 31) <= left;

			word(0x4000 + k, (is_left ? 1 + k % 3 : 0) | front);
			word(0x4400 + k, (1 + (k * 7 >> 2) % 3) | (is_left ? 0 : 0x2000) | 0x400);
		}
		poke(0x06, (size ? size : 1) << 4 | 3);
		for (unsigned r = 0x0d; r < 0x11; r++) {
			poke(r, r & 1 ? by : byte() & 7);
			poke(r, 0);
		}
		poke(0x23, i & 1 ? 0x22 : 0);
		poke(0x26, 0);
		poke(0x27, i & 32 ? byte() | 7 : byte());
		poke(0x2e, 3);
		poke(0x2f, 3);
		poke(0x2d, i & 2 ? 3 : 0);
		poke(0x31, i & 2 ? 0x03 : 0);
		wrong += one_picture("a mosaic of full tiles", 0, 0);
	}
	return wrong;
}
/* 512 dots and a mosaic of one dot: that is two of these */
static unsigned a_mosaic_of_one_dot(void)
{
	poke(0x00, 15);
	poke(0x05, 5);
	poke(0x06, 0x01);
	poke(0x07, 0x10);
	poke(0x2c, 1);
	poke(0x2d, 1);
	for (unsigned i = 0; i < 24; i++)
		word(16 + i, i & 8 ? 0 : 0x0f55);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, 1);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i);
	return one_picture("a mosaic of one dot", 0, 0);
}
/* a mosaic that begins with the last line of the picture, so it has only this one; the tiles change, and the map */
static void at_the_end(unsigned line) { poke(0x06, line == 224 ? 0x31 : 0); }
static unsigned a_mosaic_in_the_last_line(void)
{
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 1);
	poke(0x07, 0x10);
	poke(0x0b, 0);
	poke(0x0d, 0);
	poke(0x0d, 0);
	poke(0x0e, 0);
	poke(0x0e, 0);
	poke(0x2c, 1);
	for (unsigned i = 0; i < 0x400; i++)
		word(0x1000 + i, i & 1);
	for (unsigned i = 0; i < 512; i++)
		poke(0x22, i * 37);
	at_each = at_the_end;
	for (unsigned i = 0; i < 8; i++) {
		word(i & 1 ? 0x10 : 0, i * 0x0101u + 0x8080u);	/* the line of a tile that is seen there */
		if (i > 4)
			word(0x1000 + 28 * 32 + i, i & 3);
		wrong += one_picture("a mosaic in the last line", 0, 0);
	}
	at_each = NULL;
	return wrong;
}
/* mode 7: one dot of all has a colour that nothing else has, and only this colour changes; in the end a window makes one edge black */
static unsigned a_colour_of_mode_7(void)
{
	const unsigned tile = 200 * 64;
	unsigned wrong = 0;

	poke(0x00, 15);
	poke(0x05, 7);
	poke(0x1a, 0);
	for (unsigned r = 0x1b; r < 0x21; r++) {
		poke(r, 0);
		poke(r, r == 0x1b || r == 0x1e);
	}
	for (unsigned i = 0; i < 0x4000; i++)
		word(i, (i == 10 * 128 + 10 ? 200 : 0) | (i >= tile && i < tile + 64 ? 0x1101 : 0));
	poke(0x2c, 1);
	for (unsigned i = 0; i < 128; i++) {
		if (!(i & 1)) {
			word(tile + i / 2, 0x2a01);
			if (i)
				word(tile + i / 2 - 1, 0x1101);
		}
		poke(0x21, 0x2a);
		poke(0x22, i * 40);
		poke(0x22, i & 1 ? 0x7c : 3);
		wrong += one_picture("the colour of one dot in mode 7", 0, 0);
	}
	poke(0x21, 0);
	poke(0x22, 0x1f);
	poke(0x22, 0);
	poke(0x25, 0x20);
	poke(0x26, 0);
	poke(0x27, 23);
	poke(0x30, 0x80);
	wrong += one_picture("mode 7 with a black edge", 0, 0);
	/* the map ends at dot 124, and a sprite moves there: only the columns with it are drawn */
	poke(0x30, 0);
	poke(0x1a, 0x80);
	poke(0x0d, 900 & 255);
	poke(0x0d, 900 >> 8);
	poke(0x02, 0);
	poke(0x03, 0);
	for (unsigned i = 0; i < 544; i++)
		poke(0x04, i < 512 ? 240 : 0);
	poke(0x2c, 0x11);
	for (unsigned i = 0; i < 4; i++) {
		sprite(118 + i, 100);
		wrong += one_picture("a sprite over the end of the map of mode 7", 0, 0);
	}
	/* mode 7 is drawn anew everywhere, and a sprite goes over the right edge of the picture */
	for (unsigned i = 0; i < 8; i++)
		word(16 + i, 0x00ff);
	poke(0x21, 129);
	poke(0x22, 0xff);
	poke(0x22, 0x7f);
	poke(0x1a, 0);
	sprite(252, 100);
	wrong += one_picture("a sprite over the edge in mode 7", 0, 0);
	/* it takes no part in the math, but in a window that cuts it on the main screen half of the second one is added to black */
	poke(0x0d, 0);
	poke(0x0d, 0);
	poke(0x2c, 1);
	poke(0x2d, 1);
	poke(0x30, 2);
	poke(0x31, 0x60);
	poke(0x23, 2);
	poke(0x26, 20);
	poke(0x27, 99);
	poke(0x2e, 1);
	wrong += one_picture("mode 7 on both screens", 0, 0);
	poke(0x23, 0);
	poke(0x2e, 0);
	poke(0x30, 0);
	poke(0x31, 0);
	/* the map begins exactly at dot 100, with a tile that one sees */
	word(5 * 128, 200);
	poke(0x2c, 1);
	poke(0x1a, 0x80);
	poke(0x0d, -100 & 255);
	poke(0x0d, -100 >> 8 & 31);
	wrong += one_picture("the beginning of the map of mode 7", 0, 0);
	/* it is on the second screen, of which nothing is seen: only the colour behind all is */
	for (unsigned i = 0; i < 2; i++) {
		poke(0x2c, 0x10);
		poke(0x2d, 1);
		poke(0x21, 0);
		poke(0x22, 0x1f << i);
		poke(0x22, 0);
		wrong += one_picture("mode 7 on the second screen", 0, 0);
	}
	return wrong;
}
static void again(void)
{
	ppu_power();
	painter_new();
	sn.vblank = 1;
	for (unsigned r = 0x05; r < 0x34; r++)		/* some keep what they had */
		if (r < 0x0d || r > 0x22)
			poke(r, r == 0x32 ? 0xe0 : 0);
	snes_alone = ref_alone = 1;
}
int main(int argc, char **argv)
{
	unsigned pictures = argc > 1 ? (unsigned)atoi(argv[1]) : 300, wrong = 0, wides = 0, laces = 0, tall = 0, blinds = 0, tails = 0;
	int next_from = 1, in_program = 0;
	seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) * 2654435761u | 1 : 1;
#ifdef CPU_ASM
	if (!snes_place())
		return 2;
#endif
	if (!painter_place())
		return 2;
	bright();
	again();
	wrong = sprite_beside_black();
	again();
	wrong += across_line_224();
	again();
	wrong += sprites_in_parts();
	again();
	wrong += one_sprite_too_many();
	again();
	wrong += a_tile_of_512_dots();
	again();
	wrong += changes_further_up();
	again();
	wrong += between_two_priorities();
	again();
	wrong += a_cut_tile();
	again();
	wrong += half_behind();
	again();
	wrong += end_of_a_mosaic();
	again();
	wrong += a_mosaic_and_offsets();
	again();
	wrong += mosaics();
	again();
	wrong += a_mosaic_of_full_tiles();
	again();
	wrong += a_mosaic_of_one_dot();
	again();
	wrong += a_mosaic_in_the_last_line();
	again();
	wrong += two_layers_of_mode_7();
	again();
	wrong += waves();
	again();
	wrong += a_mosaic_that_sways();
	again();
	wrong += a_colour_of_mode_7();
	again();
	for (unsigned p = 0; p < pictures; p++) {
		unsigned lines, laced, n;
		int from = next_from, bad = -1;
		const uint16_t *o;
		if (from == 1) {
			sn.vblank = 1;
			if (!in_program || one_in(moving || lined ? 12 : 25)) {
				if (one_in(3) || !p) {
					some_tiles(0, 0x6000);
					some_map(0x6000, 0x2000, one_in(3) ? 0xffff : one_in(2) ? 0x3fff : 0x1fff);
				}
				if (one_in(3) || !p)
					for (unsigned i = 0; i < 512; i++)
						cg[i] = (uint8_t)byte();
				new_program();
				start[2] = (uint8_t)byte();
				start[3] = one_in(3) ? 0x80 : 0;
				sn.reg[2] = start[2];
				sn.reg[3] = start[3];
				save_start();
				in_program = 1;
			} else
				for (unsigned i = one_in(moving || lined ? 8 : 3) ? 0 : 1 + upto(2); i; i--)
					change_program();
			before();
			at_event = 0;
			events(0);
			if (one_in(80)) { /* a state is loaded */
				for (unsigned i = upto(300); i; i--)
					sn.vram[upto(65536)] = (uint8_t)byte();
				sn.scroll[upto(8)] ^= (uint16_t)upto(1024);
				painter_new();
				snes_alone = ref_alone = 1;
			}
			sn.field ^= 1;
			sn.obj_over = flags = 0;
			sn.vblank = 0;
		}
		snes_blind = ref_blind = one_in(moving ? 20 : 8);
		sn.frame_done = 0;
		bad_line = 0;
		for (sn.v = (uint16_t)from; sn.v < 240; sn.v++) {
			events(sn.v);
			if (sn.v > (sn.reg[0x33] & 4 ? 239 : 224))
				break;
			line();
			if (one_in(3000)) {
				ppu_read(0x3e);
				if (sn.obj_over >> 6 != flags >> 6)
					bad_line = sn.v;
			}
		}
		next_from = 1;
		ppu_finish();
		if (sn.obj_over != flags)
			bad_line = 1000;
		if (one_in(30)) { /* the picture is over, but a long DMA goes on into the next one */
			int to = one_in(10) ? 225 : 1 + (int)upto(one_in(2) ? 10 : 223);
			sn.frame_done = 1;
			sn.vblank = 1;
			for (unsigned i = upto(3); i; i--)
				change_program();
			before();
			at_event = 0;
			events(0);
			sn.field ^= 1;
			sn.obj_over = flags = 0;
			sn.vblank = 0;
			for (sn.v = 1; sn.v < to; sn.v++) {
				events(sn.v);
				if (sn.v > (sn.reg[0x33] & 4 ? 239 : 224))
					break;
				line();
			}
			ppu_finish();
			next_from = sn.v;
			tails++;
			if (next_from > (sn.reg[0x33] & 4 ? 239 : 224))
				next_from = 1;
		}
		laced = sn.reg[0x33] & 1;
		lines = sn.reg[0x33] & 4 ? 239 : 224;
		wides += ref_wide;
		laces += laced;
		tall += lines == 239;
		blinds += ref_blind;
		if (!ref_blind) {
			n = show(lines, laced);
			o = painter_show(lines, laced, room);
			if (memcmp(o, shown, n * 2))
				for (bad = 0; o[bad] == shown[bad]; bad++)
					;
		}
		if (bad >= 0 || bad_line) {
			unsigned w = ref_wide ? 512 : 256, row = bad >= 0 ? (unsigned)bad / w : 0, l = bad >= 0 ? row / (laced ? 2 : 1) + 1 : 1,
				 c = 0;
			if (bad >= 0)
				for (unsigned i = 0; i < w * lines * (laced ? 2 : 1); i++)
					c += painter_show(lines, laced, room)[i] != shown[i];
			printf("WRONG picture %u (from %d): line %u dot %u of %u%s, %u dots, bad_line %d, blind %d tail %d:", p, from, l,
			       bad >= 0 ? (unsigned)bad % w : 0, w, laced ? " interlace" : "", c, bad_line, ref_blind, next_from);
			for (unsigned i = 0; i < 0x34; i++)
				printf(i == 5 || i == 0x1a || i == 0x23 || i == 0x2c || i == 0x30 ? "  %02x:%02x" : " %02x",
				       i == 5 || i == 0x1a || i == 0x23 || i == 0x2c || i == 0x30 ? i : rega[l][i], rega[l][i]);
			printf("\n");
			if (++wrong >= 4 || getenv("FIRST"))
				return 1;
			in_program = 0;
			painter_new();
		}
		snes_alone = ref_alone = ref_blind;
	}
	printf("%u pictures, wide %u, laced %u, 239 lines %u, blind %u, tails %u: %s\n", pictures, wides, laces, tall, blinds, tails,
	       wrong ? "WRONG" : "all the same");
	return wrong != 0;
}
