/* SPDX-License-Identifier: MIT
 *
 * Test of vdp.c and painter.c together: does vdp.c tell the painter everything in time?  Beside them the same vdp.c
 * runs with picture.c, which looks at everything when a line is drawn.  Both get the same random work, made for what a
 * picture can show: sprites, their table that moves, DMA, colours, scroll, registers, pictures that nobody sees, loaded
 * states.  At the end of each picture both must show the same and be in the same state.  vdp_painter.sh builds it.
 * No source of an emulator was read for it.
 *
 * vdp_painter [ROUNDS [SEED]]: a round is 12 pictures.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "md.h"

/* the other one: vdp_painter.sh gives its names this beginning */
extern md_t plain_md;
extern uint16_t plain_md_picture[LINES_MOST][320], plain_md_width, plain_md_lines;
extern uint8_t plain_md_blind;
void plain_vdp_power(void), plain_vdp_to(uint32_t), plain_vdp_write(unsigned, uint16_t), plain_vdp_taken(unsigned);
void plain_vdp_loaded(void);
uint16_t plain_vdp_read(unsigned);
uint32_t plain_vdp_stop(void);

md_t md, plain_md;
cart_t cart;
uint16_t md_rgb[3][16];

static uint32_t seed;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static unsigned below(unsigned n) { return rnd() % n; }

/* ---------------------------------------------------------------- the rest of the console */
static uint16_t rom[0x80000];
static uint32_t bank;				/* 0x80000: two pieces of the program have changed places */
static uint16_t word_of(md_t *m, uint32_t a)
{
	m->open_bus = 0xffff;
	return a < cart.plain ? rom[a >> 1] : a < 0xa00000 ? rom[(a ^ bank) >> 1 & 0x7ffff] :
	       a >= 0xe00000 ? m->ram[(a & 0xffff) >> 1] : 0xffff;
}
uint16_t md_word(uint32_t a) { return word_of(&md, a); }
uint16_t plain_md_word(uint32_t a) { return word_of(&plain_md, a); }
const uint16_t *cart_piece(uint32_t a, uint32_t *hole)
{
	*hole = 0xffffffff;
	return a < 0x300000 ? rom + ((a ^ bank) >> 1 & 0x40000) : NULL;
}
void z80_to(uint32_t clock) { (void)clock; }
void plain_z80_to(uint32_t clock) { (void)clock; }
void bus_taken(uint32_t from, uint32_t to) { (void)from, md.bus_end = to; }
void plain_bus_taken(uint32_t from, uint32_t to) { (void)from, plain_md.bus_end = to; }

/* ---------------------------------------------------------------- the same for both */
static const char *wrong;

static void both_to(void) { vdp_to(md.clock); plain_vdp_to(plain_md.clock); }
static void put(unsigned port, unsigned w)
{
	vdp_write(port, (uint16_t)w);
	plain_vdp_write(port, (uint16_t)w);
	if (md.clock != plain_md.clock)
		wrong = "the clock";
}
static void reg(unsigned r, unsigned x) { put(4, 0x8000 | r << 8 | (x & 0xff)); }
static void command(unsigned code, unsigned a)
{
	put(4, (code & 3) << 14 | (a & 0x3fff));
	put(4, (code >> 2) << 4 | (a >> 14 & 3));
}
static void pass(unsigned clocks)		/* but not over the end of a picture */
{
	while (clocks) {
		uint32_t t;

		plain_vdp_to(plain_md.clock);
		if (plain_md.vdp.frame_done)
			return;
		t = plain_vdp_stop() - plain_md.clock;
		if (t > clocks)
			t = clocks;
		md.clock += t, plain_md.clock += t, clocks -= t;
	}
}
static void both_ram(unsigned at, unsigned w) { md.ram[at] = plain_md.ram[at] = (uint16_t)w; }

/* ---------------------------------------------------------------- work */
static unsigned table(void) { return (md.vdp.reg[5] & (md.vdp.reg[12] & 1 ? 0x7eu : 0x7fu)) << 9; }
static unsigned size(void) { return md.vdp.reg[12] & 1 ? 640 : 512; }
static unsigned some_word(unsigned a)		/* for the word at an address */
{
	unsigned in = a - table(), sprites = in < size(), kind = below(6);

	if (!kind)				/* it is there already */
		return md.vram[a >> 1 & 0x7fff];
	if (kind == 1 && sprites && !(in & 4))	/* or the chip's own copy of the sprites has it */
		return md.vdp.sat[in >> 3][in >> 1 & 1];
	if (kind > 2 || !sprites)
		return rnd();
	switch (in & 6) {
	case 0: return 128 + below(240);
	case 2: return below(16) << 8 | (below(4) ? ((in >> 3) + 1) % 80 : below(82));
	case 4: return rnd();
	default: return below(20) ? 100 + below(350) : 0;
	}
}
static unsigned some_place(void)
{
	switch (below(8)) {
	case 0: case 1: case 2: case 3: return (table() + below(size())) & 0xfffe;
	case 4: return (table() + below(8) * 8 + below(8)) & 0xffff;
	case 5: return (md.vdp.reg[2] & 0x38u) << 10 | below(0x1000);
	case 6: return (md.vdp.reg[4] & 7u) << 13 | below(0x1000);
	default: return below(0x10000);
	}
}
static void dma(uint32_t from, unsigned n, unsigned code, unsigned a, unsigned kind)
{
	reg(19, n), reg(20, n >> 8), reg(21, from), reg(22, from >> 8);
	reg(23, kind < 2 ? from >> 16 & 0x7f : kind << 6);
	command(code | 0x20, a);
	if (kind == 2)
		put(0, rnd());
}
static void new_sprites(void)
{
	unsigned n = 1 + below(80), at = 0x4000;

	for (unsigned i = 1; i <= n; i++) {
		both_ram(at++, 100 + below(280));
		both_ram(at++, below(16) << 8 | (i < n ? i : 0));
		both_ram(at++, rnd());
		both_ram(at++, below(30) ? 100 + below(360) : 0);
	}
	dma(0x7f4000, 4 * n, 1, table(), 0);
}
static void some_work(void)
{
	static const uint8_t code[] = { 1, 1, 1, 1, 3, 3, 5, 5 }, shown[] = { 0, 2, 3, 4, 7, 11, 13, 16, 17, 18 };
	unsigned kind = below(24), a = some_place(), n = 1 + below(5), r;

	switch (kind) {
	case 0: case 1: case 2: case 3:
		command(1, a);
		for (; n--; a += md.vdp.reg[15]) {
			put(0, some_word(a & 0xffff));
			pass(7 * below(60));
		}
		break;
	case 4: case 5:
		command(kind == 4 ? 3 : 5, 2 * below(64));
		while (n--)
			put(0, rnd());
		break;
	case 6: reg(5, below(3) ? 0x5c | below(4) : rnd()); break;		/* tables that lie near each other */
	case 7: reg(12, (below(4) ? 0x81 : 0) | (below(3) ? 0 : below(16) & 0xe)); break;
	case 8: reg(1, 0x14 | (below(5) ? 0x40 : 0) | (below(60) ? 0 : 8)); break;
	case 9:
		r = shown[below(sizeof(shown))];
		reg(r, !r ? 4 | (below(8) ? 0 : below(64)) : r == 13 ? 0x3f : rnd());
		break;
	case 10: dma(0x7f0000 | below(0x2000), 1 + below(300), 1, a, 0); break;
	case 11: dma(below(0x200000), 1 + below(60), code[below(8)], a, 0); break;
	case 12: new_sprites(); break;
	case 13: reg(15, 1), dma(0, 1 + below(400), 1, a, 2), reg(15, 2); break;
	case 14: reg(15, 1), dma(below(2) ? below(0x10000) : a, 1 + below(400), 0x10, a, 3), reg(15, 2); break;
	case 15: case 16:
		md.open_bus = plain_md.open_bus = 0;
		if (vdp_read(4) != plain_vdp_read(4))
			wrong = "the status";
		break;
	case 17: reg(15, below(3) ? 2 : rnd()); break;
	case 18: vdp_taken(6), plain_vdp_taken(6); break;
	default: break;
	}
}

/* ---------------------------------------------------------------- pictures */
static unsigned pictures, unseen, loads;

static void compare(void)
{
	pictures++;
	both_to();
	painter_finish();
	if (!md_blind && !wrong) {
		if (md_width != plain_md_width || md_lines != plain_md_lines)
			wrong = "the size of the picture";
		for (unsigned y = 0; y < plain_md_lines && !wrong; y++)
			if (memcmp(md_picture[y], plain_md_picture[y], 2u * plain_md_width)) {
				printf("line %u\n", y);
				wrong = "the picture";
			}
	}
	if (!wrong && memcmp(&md, &plain_md, offsetof(md_t, sram)))
		wrong = "the state";
	md.vdp.frame_done = plain_md.vdp.frame_done = 0;
}
static void first_picture(void)
{
	unsigned empty = below(3);

	memset(&md, 0, sizeof(md));
	memset(&cart, 0, sizeof(cart));
	cart.pal = below(2);
	cart.rom = rom;
	cart.plain = below(3) ? sizeof(rom) : below(4) * 0x2a732;
	bank = below(2) * 0x80000;
	md.clock = rnd();
	for (unsigned i = 0; i < 0x8000; i++)
		md.ram[i] = (uint16_t)rnd();
	memcpy(&plain_md, &md, sizeof(md));
	vdp_power();
	plain_vdp_power();
	for (unsigned i = 0; i < 0x8000; i++)
		md.vram[i] = below(4) < empty ? 0 : (uint16_t)(rnd() & (empty == 2 ? rnd() : 0xffff));
	for (unsigned i = 0; i < 64; i++) {
		md.vdp.cram[i] = rnd() & 0xeee;
		md.vdp.vsram[i] = below(3) ? 0 : rnd() & 0x7ff;
	}
	memcpy(&plain_md, &md, sizeof(md));
	vdp_loaded();
	plain_vdp_loaded();
	md_blind = plain_md_blind = 0;
	reg(1, 0x54), reg(2, 0x30), reg(4, 7), reg(5, 0x5c | below(4)), reg(11, below(8)), reg(12, below(4) ? 0x81 : 0);
	reg(13, 0x3f), reg(15, 2), reg(16, below(2) ? 0x01 : 0x11);
	new_sprites();
}
static void twelve_pictures(void)
{
	first_picture();
	for (unsigned p = 0; p < 12 && !wrong; p++) {
		static const unsigned most[] = { 120000, 20000, 3000, 3000 };
		unsigned pause = most[below(4)];

		while (!plain_md.vdp.frame_done && !wrong) {
			pass(7 * below(pause));
			if (below(3))
				some_work();
			if (md.vdp.frame_done != plain_md.vdp.frame_done || below(3) == 0)
				both_to();
		}
		compare();
		both_to();
		if (below(2)) {					/* below the picture */
			pass(3 * 3420);
			for (unsigned n = below(6); n--; )
				some_work();
		}
		if (plain_md.vdp.frame_done)
			compare();
		if (!below(6))
			vdp_loaded(), plain_vdp_loaded(), loads++;
		if (plain_md.vdp.line >= plain_md.vdp.lines)
			md_blind = plain_md_blind = !below(5), unseen += md_blind;
	}
}
int main(int n, char **v)
{
	unsigned rounds = n > 1 ? (unsigned)atoi(v[1]) : 200, first = n > 2 ? (unsigned)atoi(v[2]) : 1, bad = 0;

	for (unsigned i = 0; i < 16; i++)
		md_rgb[0][i] = (uint16_t)i, md_rgb[1][i] = (uint16_t)(i << 4), md_rgb[2][i] = (uint16_t)(i << 8);
	seed = 1;
	for (unsigned i = 0; i < 0x80000; i++)
		rom[i] = (uint16_t)rnd();
	for (unsigned i = 0; i < rounds && bad < 5; i++) {
		seed = (first + i) * 0x9e3779b1u | 1;
		for (unsigned k = 0; k < 5; k++)
			rnd();
		wrong = NULL;
		twelve_pictures();
		if (wrong) {
			printf("round %u: %s, line %u\n", first + i, wrong, md.vdp.line);
			bad++;
		}
	}
	printf("%u pictures, %u of them unseen, %u states loaded, %u wrong\n", pictures, unseen, loads, bad);
	return bad != 0;
}
