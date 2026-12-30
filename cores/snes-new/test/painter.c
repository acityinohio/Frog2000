/* SPDX-License-Identifier: MIT
 *
 * test/painter.c [PICTURES [SEED]]: the fast painter (painter.c) beside the simple one (ppu.c).
 *
 * Both draw pictures from the same random memory and registers, and what a program could do between the lines happens
 * by chance: registers, colours, picture memory while the picture is dark, sprites.  Every dot, the size of the picture
 * and the two flags of the sprites must be the same.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "snes.h"

static void fast_line(void) { ppu_line(); }
#define snes_blind ref_blind
#define snes_wide ref_wide
#define snes_alone ref_alone
#define ppu_line ref_line
#include "ppu.c"
#undef snes_blind
#undef snes_wide
#undef snes_alone
#undef ppu_line

uint8_t snes_sixth[16][32];
cart_t cart;
#ifndef CPU_ASM
snes_t sn;
#endif
unsigned snes_dot(void) { return 0; }

static uint32_t seed;
static uint32_t rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}
static uint32_t upto(uint32_t n) { return (rnd() >> 4) % n; }
static int one_in(uint32_t n) { return !upto(n); }

static uint8_t regs[240][64];			/* for the message: as they were at each line */
static uint16_t shown[SCREEN_ROWS * 512], room[SCREEN_ROWS * 512];
static unsigned show(unsigned lines, unsigned laced)	/* as libretro.c does it with ppu.c */
{
	unsigned wide = ref_wide ? 512 : 256, rows = laced ? lines * 2 : lines, step = 512 / wide;
	uint16_t *to = shown;

	for (unsigned y = 0; y < rows; y++) {
		unsigned row = laced ? y : snes_newest[y];
		const uint16_t *from = snes_picture[row] + step - 1;
		const uint8_t *s = snes_sixth[snes_bright[row]];

		for (unsigned x = 0; x < wide; x++, from += step)
			*to++ = (uint16_t)(s[*from & 31] >> 1 << 11 | s[*from >> 5 & 31] << 5 | s[*from >> 10 & 31] >> 1);
	}
	return wide * rows;
}

static void poke(unsigned r, unsigned v) { ppu_write(r, (uint8_t)v); }
static void word(unsigned a, unsigned v)		/* picture memory; dark, or between two pictures */
{
	sn.reg[0x15] = 0x80;
	sn.vram_addr = (uint16_t)a;
	poke(0x18, v & 255);
	poke(0x19, v >> 8);
}
static void tiles(unsigned from, unsigned words)	/* empty ones, full ones, and all between */
{
	unsigned kind = 0, much = 0;
	uint16_t before[8] = { 0 };

	for (unsigned i = 0; i < words; i++) {
		unsigned v = rnd() >> 8;

		if (!(i & 15)) {
			kind = upto(10);
			much = rnd() >> 8;
		}
		if (kind > 7) {			/* many colours and no hole, with 4 or 8 bits */
			v &= 0xffff;
			if (i & 8)
				v |= ~before[i & 7] & ~(before[i & 7] >> 8) & 0xff;
			else
				before[i & 7] = (uint16_t)v;
			word(from + i, v);
			continue;
		}
		word(from + i, kind < 2 ? 0 : kind < 4 ? (i & 8 ? v : v | ~much) & 0xffff : kind == 4 ? 0xffff : kind == 5 ? v & rnd() & 0xffff : v & 0xffff);
	}
}
static void map(unsigned from, unsigned words)
{
	unsigned base = rnd() >> 8, few = one_in(2) ? 15 : one_in(2) ? 0xff : 0x3ff, attr = one_in(3) ? 0xffff : one_in(2) ? 0x3fff : 0x1fff;

	for (unsigned i = 0; i < words; i++)
		word(from + i, ((base & ~few) | (rnd() >> 8 & few) | (rnd() >> 8 & 0xfc00)) & attr);
}
static void colours(unsigned n)
{
	while (n--) {
		poke(0x21, rnd() >> 8);
		poke(0x22, rnd() >> 8);
		poke(0x22, rnd() >> 8);
	}
}
static void sprites(unsigned n)
{
	unsigned near_ = rnd() >> 8, far_ = one_in(3), same = rnd() >> 8, alike = one_in(2), high = one_in(4) ? 12 : 40;

	while (n--) {
		unsigned i = upto(128), at = i * 2 + (one_in(2) ? 0 : 1);

		if (one_in(6)) {			/* the ninth bit of x, the size */
			at = 256 + upto(16);
			poke(0x02, at & 255);
			poke(0x03, at >> 8);
			poke(0x04, one_in(3) ? 0x55 : rnd() >> 8);
			poke(0x04, rnd() >> 8 & rnd() >> 8);
			continue;
		}
		poke(0x02, at & 255);
		poke(0x03, 0);
		poke(0x04, at & 1 ? rnd() >> 8 : one_in(12) ? 0 : rnd() >> 8);
		poke(0x04, at & 1 ? (alike ? (rnd() >> 8 & 0xcf) | (same & 0x30) : rnd() >> 8) : far_ ? rnd() >> 8 : near_ + upto(high));
	}
}
static void crowd(void)					/* all of them small, on a few lines */
{
	unsigned y = rnd() >> 8, high = 8 + upto(40), attr = rnd() >> 8;

	poke(0x01, 0x02);
	poke(0x02, 0);
	poke(0x03, 0);
	for (unsigned i = 0; i < 128; i++) {
		poke(0x04, rnd() >> 8);
		poke(0x04, y + upto(high));
		poke(0x04, rnd() >> 8);
		poke(0x04, one_in(20) ? rnd() >> 8 : attr);
	}
	for (unsigned i = 0; i < 32; i++)
		poke(0x04, 0);
}
/* anything that a program can write to change what is seen */
static void anything(void)
{
	static const uint8_t some[] = { 0x00, 0x01, 0x05, 0x06, 0x07, 0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x1a, 0x23, 0x24, 0x25, 0x26, 0x27,
		0x28, 0x29, 0x2a, 0x2b, 0x2c, 0x2d, 0x2e, 0x2f, 0x30, 0x31, 0x33, 0x03 };
	unsigned r, v = rnd() >> 8;

	switch (upto(8)) {
	case 0: case 1:
		r = 0x0d + upto(8);
		poke(r, v);
		poke(r, upto(4));
		break;
	case 2:
		r = 0x1b + upto(6);
		poke(r, v);
		poke(r, r == 0x1b || r == 0x1e ? upto(3) : one_in(2) ? 0 : one_in(2) ? 0xff : rnd() >> 8);
		break;
	case 3: poke(0x32, v); break;
	case 4: colours(1 + upto(3)); break;
	case 5: poke(0x26 + upto(4), v); break;
	default:
		r = some[upto(sizeof(some))];
		if (r == 0x00)
			v = one_in(6) ? 0x80 : one_in(2) ? 15 : v & 15;
		if (r == 0x05 && !one_in(4))
			v = (v & 0xf8) | (sn.reg[0x05] & 7);
		if (r == 0x06 && !one_in(3))
			v = 0;
		if (r == 0x33)
			v = one_in(3) ? v & 0x4f : v & 0x44;
		if (r == 0x03)
			v = one_in(3) ? 0x80 : 0;
		if (r == 0x2c && one_in(2))
			v |= 0x13;
		poke(r, v);
	}
}
/* what a sane game sets: one thing at a time is odd */
static void plain(void)
{
	static const uint8_t mode[] = { 1, 1, 1, 0, 3, 7, 7, 2, 4, 5, 6, 1 };

	poke(0x05, mode[upto(12)] | (rnd() >> 8 & (one_in(3) ? 0xf8 : 8)));
	poke(0x00, one_in(4) ? rnd() >> 8 & 15 : 15);
	poke(0x06, one_in(8) ? rnd() >> 8 & (one_in(2) ? 15 : 255) : 0);	/* blocks of one dot, too */
	for (unsigned r = 0x23; r <= 0x2b; r++)
		poke(r, one_in(3) ? rnd() >> 8 : 0);
	poke(0x2c, one_in(4) ? rnd() >> 8 : 0x1f);
	poke(0x2d, one_in(2) ? rnd() >> 8 : 0);
	poke(0x2e, one_in(3) ? rnd() >> 8 : 0);
	poke(0x2f, one_in(3) ? rnd() >> 8 : 0);
	poke(0x30, one_in(3) ? rnd() >> 8 : one_in(2) ? 2 : 0);
	poke(0x31, one_in(2) ? rnd() >> 8 : 0);
	poke(0x32, one_in(2) ? 0xe0 : rnd() >> 8);
	poke(0x33, one_in(8) ? rnd() >> 8 & 0x4f : one_in(3) ? 0x40 : 0);
	poke(0x1a, one_in(2) ? 0 : rnd() >> 8);
	for (unsigned i = 0; i < 4; i++) {			/* a matrix that turns and stretches a little, or not at all */
		unsigned v = i == 0 || i == 3 ? 0x40 + upto(0x300) : one_in(2) ? 0 : upto(0x200) - 0x100;

		poke(0x1b + i, v & 255);
		poke(0x1b + i, v >> 8 & 255);
	}
	poke(0x01, one_in(2) ? 0x02 : rnd() >> 8);
	if (one_in(8)) {			/* mode 7 alone, and its map has an end */
		poke(0x05, 7);
		poke(0x1a, 0x80 | (rnd() >> 8 & 0x43));
		poke(0x33, 0);
		poke(0x2c, 1);
	}
}

int main(int argc, char **argv)
{
	unsigned pictures = argc > 1 ? (unsigned)atoi(argv[1]) : 300, dark = 0, wides = 0, laces = 0, wrong = 0;
	uint8_t flags = 0;

	seed = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 0) * 2654435761u + 1 : 1;
#ifdef CPU_ASM
	if (!snes_place())
		return 2;
#endif
	if (!painter_place())
		return 2;
	for (unsigned b = 1; b < 16; b++)
		for (unsigned c = 0; c < 32; c++)
			snes_sixth[b][c] = (uint8_t)((c << 3 | c >> 2) * (b + 1) / 16 >> 2);
	ppu_power();
	sn.vblank = 1;
	tiles(0, 0x8000);
	map(0x7000, 0x1000);
	colours(1000);
	sprites(500);
	snes_alone = ref_alone = 1;
	for (unsigned p = 0; p < pictures; p++) {
		unsigned busy = one_in(3) ? 0 : 1 + upto(one_in(2) ? 100 : 8), lines, laced, n, storm = one_in(100), calm;
		int bad = -1;

		sn.vblank = 1;
		calm = one_in(3);
		if (calm || one_in(4))
			plain();
		for (unsigned i = calm ? 0 : upto(12); i; i--)
			anything();
		if (one_in(4))
			tiles(upto(0x8000) & 0x7ff0, 16 + upto(4000));
		if (one_in(4))
			map(upto(32) << 10, 0x400 + upto(0x1000));
		if (one_in(2))
			colours(upto(300));
		if (one_in(3))
			sprites(upto(200));
		if (one_in(12))
			crowd();
		sn.vblank = 0;
		sn.field ^= 1;
		sn.obj_over = flags = 0;
		snes_blind = ref_blind = one_in(8);
		sn.frame_done = one_in(12);			/* the lines count although nobody looks */
		lines = 0;
		for (sn.v = 1; sn.v < 240; sn.v++) {
			uint16_t from = sn.mosaic_from, from2;
			uint8_t size = sn.mosaic_size, size2, late = sn.obj_over;

			if (sn.v > (sn.reg[0x33] & 4 ? 239 : 224))
				break;
			if (busy && one_in(busy)) {
				for (unsigned i = 1 + upto(3); i; i--)
					if (!calm)
						anything();
					else if (one_in(3))	/* what games do: colours, windows, scrolling a little */
						colours(1);
					else if (one_in(2)) {
						unsigned k = upto(8), to = sn.scroll[k] ^ upto(8);

						poke(0x0d + k, to & 255);
						poke(0x0d + k, to >> 8);
					} else
						poke(one_in(2) ? 0x26 + upto(4) : 0x32, rnd() >> 8);
			}
			if (one_in(300))
				sprites(1 + upto(5));
			if (one_in(300))
				poke(0x00, one_in(3) ? 15 : 0x80 | sn.reg[0x00]);
			if (storm)			/* more changes than the list of the fast painter can hold */
				colours(40);
			if (sn.reg[0x00] & 0x80 && one_in(8)) {
				tiles(upto(0x8000), upto(200));
				if (one_in(3))
					map(upto(0x8000), upto(200));
				poke(0x00, 15);
			}
			memcpy(regs[sn.v], sn.reg, 64);
			late = sn.obj_over;
			sn.obj_over = flags;
			ref_line();
			flags = sn.obj_over;
			from2 = sn.mosaic_from;
			size2 = sn.mosaic_size;
			sn.obj_over = late;
			sn.mosaic_from = from;
			sn.mosaic_size = size;
			fast_line();
			if (sn.mosaic_from != from2 || sn.mosaic_size != size2 || snes_wide != ref_wide)
				bad = 1000000 + sn.v;
			lines = sn.v;
			if (one_in(400) && ppu_read(0x3e) >> 6 != flags >> 6)
				bad = 2000000 + sn.v;
		}
		ppu_finish();
		if (sn.obj_over != flags)
			bad = 3000000;
		laced = sn.reg[0x33] & 1;
		lines = sn.reg[0x33] & 4 ? 239 : 224;
		n = show(lines, laced);
		if (bad < 0 && memcmp(painter_show(lines, laced, room), shown, n * 2)) {
			const uint16_t *o = painter_show(lines, laced, room);

			for (bad = 0; o[bad] == shown[bad]; bad++)
				;
		}
		if (bad >= 0) {
			unsigned w = ref_wide ? 512 : 256, line = bad < 1000000 ? (unsigned)bad / w / (laced ? 2 : 1) + 1 : 1;

			printf("WRONG picture %u at %d: line %u, dot %u of %u%s, 2100-2133 there:", p, bad, line, (unsigned)bad % w, w, laced ? ", interlace" : "");
			for (unsigned i = 0; i < 0x34; i++)
				printf(i == 5 || i == 0x1a || i == 0x23 || i == 0x2c || i == 0x30 ? "  %02x:%02x" : " %02x", i == 5 || i == 0x1a || i == 0x23 || i == 0x2c || i == 0x30 ? i : regs[line][i], regs[line][i]);
			printf("\n");
			if (++wrong == 5)
				return 1;
		}
		dark += ref_blind;
		wides += ref_wide;
		laces += laced;
		snes_alone = ref_alone = ref_blind;
	}
	printf("%u pictures, %u of them with 512 dots, %u with interlace, %u that nobody sees: %s\n", pictures, wides, laces, dark,
	       wrong ? "WRONG" : "all the same");
	return wrong != 0;
}
