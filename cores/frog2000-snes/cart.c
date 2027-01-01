/* SPDX-License-Identifier: MIT
 *
 * cart.c: what kind of cartridge a file is, and where its memory lies.
 *
 * Sources: Fullsnes, "SNES Cartridge ROM Header", "LoROM Mapping", "HiROM Mapping", "SNES Memory Map".
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "chip.h"

cart_t cart;
const chip_t *chip;

/* The chips that there are.  build.sh names those in chips/, so that the linker takes them out of the archive; without
 * that, those that are linked are found, and the others are NULL */
#ifdef CHIPS
#define CHIP(NAME) extern const chip_t chip_##NAME;
#else
#define CHIPS CHIP(dsp1) CHIP(fx) CHIP(obc1) CHIP(sa1) CHIP(sdd1) CHIP(srtc) CHIP(spc7110) CHIP(cx4) CHIP(test)
#define CHIP(NAME) extern const chip_t chip_##NAME __attribute__((weak));
#endif
CHIPS
#undef CHIP
static const chip_t *named(const char *name)
{
#define CHIP(NAME) { #NAME, &chip_##NAME },
	static const struct { const char *name; const chip_t *is; } all[] = { CHIPS { "", NULL } };
#undef CHIP

	for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++)
		if (!strcmp(all[i].name, name))
			return all[i].is;
	return NULL;
}
/* Fullsnes, "SNES Cartridge ROM Header": the upper digit of FFD6, and FFBF if that is F */
static const chip_t *find_chip(const uint8_t *h)
{
#ifdef CHIP_TEST
	return named("test");
#endif
	switch (h[0x16] >> 4) {
	case 0x0: return named("dsp1");
	case 0x1: return named("fx");
	case 0x2: return named("obc1");
	case 0x3: return named("sa1");
	case 0x4: return named("sdd1");
	case 0x5: return named("srtc");
	case 0xf: return h[-1] == 0x00 ? named("spc7110") : h[-1] == 0x10 ? named("cx4") : NULL;
	default: return NULL;
	}
}

static unsigned word(const uint8_t *p) { return p[0] | p[1] << 8; }

/* how much the 64 bytes at p look like a header that belongs to this map mode */
static int score(const uint8_t *rom, uint32_t size, uint32_t at, unsigned mode)
{
	const uint8_t *h;
	unsigned reset, op;
	int s = 0;

	if (size < at + 64)
		return -100;
	h = rom + at;
	reset = word(h + 0x3c);
	if (reset < 0x8000)		/* there is no program: the reset vector must point into the cartridge */
		return -50;
	op = rom[(at & ~0x7fffu) | (reset & 0x7fff)];
	if (op == 0x00 || op == 0xff || op == 0x02 || op == 0xdb || op == 0x42)
		s -= 6;			/* BRK, SBC long, COP, STP, WDM: nobody starts like that */
	if (op == 0x78 || op == 0x18 || op == 0x38 || op == 0x5c || op == 0x4c || op == 0xc2 || op == 0xe2 || op == 0x9c)
		s += 4;			/* SEI, CLC, SEC, JML, JMP, REP, SEP, STZ: the usual ones */
	if ((word(h + 0x1c) ^ word(h + 0x1e)) == 0xffff && word(h + 0x1e) != 0 && word(h + 0x1e) != 0xffff)
		s += 5;
	if ((h[0x15] & 0xe0) == 0x20) {
		s += 1;
		if ((h[0x15] & 15) == mode)
			s += 3;
		else if (mode == 0 && ((h[0x15] & 15) == 2 || (h[0x15] & 15) == 3))
			s += 3;
		else if (mode == 1 && (h[0x15] & 15) == 10)
			s += 3;
	}
	if (h[0x17] >= 7 && h[0x17] <= 13)
		s += 1;
	if (h[0x18] <= 8)
		s += 1;
	if (h[0x19] <= 0x14)
		s += 1;
	for (int i = 0; i < 21; i++)
		if (h[i] < 0x20 && h[i] != 0) {
			s -= 2;
			break;
		}
	return s;
}

const char *cart_load(const uint8_t *file, uint32_t size)
{
	static const struct { uint32_t at; unsigned mode; } try[3] = { { 0x7fc0, 0 }, { 0xffc0, 1 }, { 0x40ffc0, 5 } };
	const uint8_t *h;
	int best = -1000, k = 0;

	if ((size & 0x3ff) == 0x200) {	/* the header of a copier */
		file += 512;
		size -= 512;
	}
	if (size < 0x8000)
		return "the file is too small for a cartridge";
	if (size > 0x800000)
		return "the file is larger than the machine can address";
	for (int i = 0; i < 3; i++) {
		int s = score(file, size, try[i].at, try[i].mode);

		if (s > best) {
			best = s;
			k = i;
		}
	}
	if (best <= -50)
		return "no start address in the file";
	h = file + try[k].at;
#ifdef CPU_ASM
	if (!snes_place())
		return "not enough memory";
#endif
#ifdef PAINTER
	if (!painter_place())
		return "not enough memory";
#endif
	memset(&cart, 0, sizeof(cart));
	cart.rom = file;
	cart.size = size;
	cart.map = k == 0 ? LOROM : k == 1 ? HIROM : EXHIROM;
	memcpy(cart.title, h, 21);
	cart.fast = h[0x15] >> 4 & 1;
	cart.header = h;
	if ((h[0x16] & 15) >= 3 || h[0x16] >> 4)	/* one game with an SA-1 has 32 */
		cart.chip = (uint8_t)((h[0x16] >> 4) + 1);
	cart.battery = (h[0x16] & 15) == 2 || (h[0x16] & 15) == 5 || (h[0x16] & 15) == 6 || (h[0x16] & 15) >= 9;
	/* only this byte counts, whatever the one for the kind of cartridge says: better a memory that nobody needs than a
	 * save that is lost.  Its size is that of snes9x2005 for every header, so that the saves of older cards fit */
	if (h[0x18])
		cart.sram_size = h[0x18] < 7 ? 1024u << h[0x18] : SRAM_MOST;
	cart.pal = (h[0x19] >= 0x02 && h[0x19] <= 0x0c) || h[0x19] == 0x11;
	chip = cart.chip ? find_chip(h) : NULL;
	if (chip && !chip->begin())
		return "the chip in this cartridge cannot run";
	return NULL;
}

/*
 * A cartridge whose size is no power of two has a large and a small chip: the small one repeats behind
 * the large one until the next power of two is full.
 */
static uint32_t mirror(uint32_t a, uint32_t size)
{
	uint32_t at = 0, part = 0x800000;

	if (!size)
		return 0;
	a &= 0x7fffff;
	while (a >= size) {
		while (!(a & part))
			part >>= 1;
		a -= part;
		if (size > part) {	/* the part before it is full: we are in the rest */
			at += part;
			size -= part;
		}
		part >>= 1;
	}
	return at + a;
}

const uint8_t *cart_rom(uint32_t offset) { return cart.rom + mirror(offset, cart.size); }

uint8_t *cart_place(uint32_t a, int write)
{
	uint32_t bank = a >> 16, o = a & 0xffff, r;

	if (chip && chip->place) {
		uint8_t *p = chip->place(a, write);

		if (p != AS_USUAL)
			return p;
	}

	if (bank == 0x7e || bank == 0x7f)
		return sn.wram + (a & 0x1ffff);
	if (!(bank & 0x40)) {
		if (o < 0x2000)
			return sn.wram + o;
		/* 20-3F and A0-BF; on the ExHiROM board all of 80-BF, and nothing below */
		if (cart.map != LOROM && cart.sram_size && bank & (cart.map == HIROM ? 0x20 : 0x80) && o >= 0x6000 && o < 0x8000)
			return sn.sram + (((bank & 31) << 13 | (o & 0x1fff)) & (cart.sram_size - 1));
		if (o < 0x8000)
			return NULL;
	}
	if (cart.map == LOROM && cart.sram_size && (bank & 0x7f) >= 0x70 && o < 0x8000)
		return sn.sram + (((bank & 15) << 15 | o) & (cart.sram_size - 1));
	if (write)
		return NULL;
	switch (cart.map) {
	case LOROM: r = (bank & 0x7f) << 15 | (o & 0x7fff); break;
	case HIROM: r = (bank & 0x3f) << 16 | o; break;
	default: r = (bank & 0x3f) << 16 | o | (bank & 0x80 ? 0 : 0x400000); break;
	}
	return (uint8_t *)(uintptr_t)cart_rom(r);
}
