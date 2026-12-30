/* SPDX-License-Identifier: MIT
 *
 * test/pictures.c [PICTURES [SEED]]: the fast painter (painter.c) beside the simple one (ppu.c), as test/painter.c, but as games do
 * it: a program sets the ports before the picture and at some lines, the same in each picture, and from picture to picture
 * one or two small things change: a sprite moves, a number of the program is another one, a tile.  So most of a picture is as it
 * was, and what painter.c leaves out has to be right.  Pictures are left out, states loaded, and at times a long DMA goes on
 * into the next picture.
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
#define EV 600
static ev_t ev[EV];
static int evs; /* sorted by line; line 0: before the picture */
static uint8_t oam[544];
static uint8_t cg[512];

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
	MOVING
} kind_of; /* what a program does: anything, what games do, 239 lines with changes near line 224, sprites that move over colour math */
static int game, moving;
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
static void new_program(void)
{
	static const uint8_t mode[] = { 1, 1, 1, 1, 0, 3, 7, 7, 2, 4, 5, 6 };
	ev_t *e;
	evs = 0;
	modes = mode[upto(12)];
	kind_of = upto(6);
	game = kind_of != ANY;
	if (kind_of > MOVING)
		kind_of = GAME;
	moving = kind_of == MOVING;
	if (game) {
		static const uint8_t m[] = { 0, 1, 1, 1, 3 };
		modes = m[upto(5)];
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
	if (one_in(game ? 6 : 2)) { /* HDMA: something in each line, or in every second */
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
static void change_program(void)
{
	int i;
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
static uint16_t s_scroll[8];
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
static unsigned one_picture(const char *what, int at, unsigned v)	/* 2133 gets v at a line */
{
	unsigned lines, laced, n;
	const uint16_t *o;

	sn.vblank = 0;
	sn.field ^= 1;
	flags = 0;
	for (sn.v = 1; sn.v <= (sn.reg[0x33] & 4 ? 239 : 224); sn.v++) {
		if (sn.v == at)
			poke(0x33, v);
		line();
	}
	ppu_finish();
	sn.vblank = 1;
	snes_alone = ref_alone = 0;
	lines = sn.reg[0x33] & 4 ? 239 : 224;
	laced = sn.reg[0x33] & 1;
	n = show(lines, laced);
	o = painter_show(lines, laced, room);
	if (!memcmp(o, shown, n * 2))
		return 0;
	printf("WRONG %s\n", what);
	return 1;
}
static void sprite(unsigned x)
{
	poke(0x02, 0);
	poke(0x03, 0);
	poke(0x04, x);
	poke(0x04, 100);
	poke(0x04, 1);
	poke(0x04, 0x20);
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
			sprite(160 + i / 2);		/* 160, the same, 161, the same */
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
static void again(void)
{
	ppu_power();
	painter_new();
	sn.vblank = 1;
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
	for (unsigned p = 0; p < pictures; p++) {
		unsigned lines, laced, n;
		int from = next_from, bad = -1;
		const uint16_t *o;
		if (from == 1) {
			sn.vblank = 1;
			if (!in_program || one_in(moving ? 12 : 25)) {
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
				for (unsigned i = one_in(moving ? 8 : 3) ? 0 : 1 + upto(2); i; i--)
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
