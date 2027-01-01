/* SPDX-License-Identifier: MIT
 *
 * test/sa1.c: does the SA-1 do what the descriptions say?  The numbers are those of Fullsnes ("SNES Cart SA-1"), of
 * SnesLab ("SA-1", "SA-1 Hardware Behavior"), not what the program happened to give.  No source of an emulator was read for it.
 *
 * The console's side is the bus of machine.c.  The chip's side is a small program for its 65816 that reads and writes
 * what it is told to, so everything goes the way of a game.
 */
#include <stdio.h>
#include <stdlib.h>
#include "../machine.c"

static uint8_t rom[0x400000];
static int bad, checks;

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}

/* The program of the chip, in bank 00.  Its direct page is 0700: 00 command (1 read, 2 write, 3 and 4 the same with 16
 * bits, 6 WAI), 01-02 value, 04-06 address.
 * An interrupt adds one to 0710 (IRQ) or 0711 (NMI) and takes back its flags; COP adds one to 0712. */
static const uint8_t program[] = {
	0x18, 0xfb,			/* 8200 clc, xce */
	0xc2, 0x30,			/* rep #30 */
	0xa9, 0x00, 0x07, 0x5b,		/* lda #0700, tcd */
	0xa9, 0xdf, 0x06, 0x1b,		/* lda #06df, tcs */
	0xe2, 0x30,			/* sep #30 */
	0xa9, 0xff, 0x8d, 0x2a, 0x22,	/* lda #ff, sta 222a */
	0x64, 0x00,			/* stz 00 */
	0xa5, 0x00, 0xf0, 0xfc,		/* 8215 lda 00, beq 8215 */
	0xc9, 0x01, 0xf0, 0x11,		/* cmp #1, beq 822e */
	0xc9, 0x02, 0xf0, 0x15,		/* cmp #2, beq 8236 */
	0xc9, 0x03, 0xf0, 0x19,		/* cmp #3, beq 823e */
	0xc9, 0x04, 0xf0, 0x21,		/* cmp #4, beq 824a */
	0xcb, 0x64, 0x00, 0x80, 0xe7,	/* any other: wai, stz 00, bra 8215 */
	0xa7, 0x04, 0x85, 0x01,		/* 822e lda [04], sta 01 */
	0x64, 0x00, 0x80, 0xdf,		/* stz 00, bra 8215 */
	0xa5, 0x01, 0x87, 0x04,		/* 8236 lda 01, sta [04] */
	0x64, 0x00, 0x80, 0xd7,		/* stz 00, bra 8215 */
	0xc2, 0x20, 0xa7, 0x04,		/* 823e rep #20, lda [04] */
	0x85, 0x01, 0xe2, 0x20,		/* sta 01, sep #20 */
	0x64, 0x00, 0x80, 0xcb,		/* stz 00, bra 8215 */
	0xc2, 0x20, 0xa5, 0x01,		/* 824a rep #20, lda 01 */
	0x87, 0x04, 0xe2, 0x20,		/* sta [04], sep #20 */
	0x64, 0x00, 0x80, 0xbf,		/* stz 00, bra 8215 */
};
static const uint8_t on_irq[] = {	/* 8300: what 2301 says to 0713, one more, and take back what is there */
	0x48, 0xad, 0x01, 0x23, 0x8d, 0x13, 0x07, 0x29, 0xe0, 0x8d, 0x0b, 0x22, 0xee, 0x10, 0x07, 0x68, 0x40
};
static const uint8_t on_nmi[] = { 0x48, 0xee, 0x11, 0x07, 0xa9, 0x10, 0x8d, 0x0b, 0x22, 0x68, 0x40 };	/* 8340 */
static const uint8_t loop_rom[] = { 0xe8, 0xd0, 0xfd, 0xe6, 0x20, 0x80, 0xf9 };	/* 8380: inx, bne, inc 20, bra */

static void wait_for(unsigned clocks)
{
	uint32_t from = sn.clock;

	while (sn.clock - from < clocks) {
		if (bus_wanted())
			others(6);		/* DMA and HDMA come between two instructions */
		cycle(6);
	}
}
static void begin_with(unsigned ram)
{
	const uint32_t h = 0x7fc0;

	memset(rom, 0xea, sizeof(rom));
	for (uint32_t i = 0; i < sizeof(rom); i += 0x8000)
		rom[i + 0x100] = (uint8_t)(i >> 15);
	memcpy(rom + 0x200, program, sizeof(program));
	memcpy(rom + 0x300, on_irq, sizeof(on_irq));
	memcpy(rom + 0x340, on_nmi, sizeof(on_nmi));
	memcpy(rom + 0x380, loop_rom, sizeof(loop_rom));
	memset(rom + h, ' ', 21);
	rom[h + 0x15] = 0x23;
	rom[h + 0x16] = 0x35;
	rom[h + 0x17] = 12;
	rom[h + 0x18] = (uint8_t)ram;
	rom[h + 0x19] = 1;
	rom[h + 0x3c] = 0;		/* reset: 8000 */
	rom[h + 0x3d] = 0x80;
	rom[h + 0x2a] = 0x11;		/* NMI and IRQ in ROM */
	rom[h + 0x2b] = 0x91;
	rom[h + 0x2e] = 0x22;
	rom[h + 0x2f] = 0x92;
	if (cart_load(rom, sizeof(rom)) || !chip) {
		printf("cart_load: no\n");
		exit(1);
	}
	snes_power();
}
static void w16(uint32_t a, unsigned v)
{
	bus_write(a, (uint8_t)v);
	bus_write(a + 1, (uint8_t)(v >> 8));
}
static unsigned r16(uint32_t a)
{
	unsigned v = bus_read(a);

	return v | (unsigned)bus_read(a + 1) << 8;
}
static void start_chip(void)
{
	bus_write(0x2229, 0xff);	/* the console may write to the internal memory */
	w16(0x2203, 0x8200);
	w16(0x2205, 0x8340);
	w16(0x2207, 0x8300);
	bus_write(0x3700, 1);
	bus_write(0x2200, 0);
	wait_for(2000);
	if (bus_read(0x3700))
		is("the chip runs", 0, 1);
}
static void begin(void)
{
	begin_with(7);			/* 128 KiB */
	start_chip();
}
/* the chip's side */
static unsigned chip_does(unsigned what, uint32_t a, unsigned v)
{
	w16(0x3701, v);
	w16(0x3704, a & 0xffff);
	bus_write(0x3706, (uint8_t)(a >> 16));
	bus_write(0x3700, (uint8_t)what);
	for (int i = 0; i < 200 && bus_read(0x3700); i++)
		wait_for(200);
	if (sn.mdr)
		is("the chip answers", sn.mdr, 0);
	return r16(0x3701);
}
static unsigned c8(uint32_t a) { return chip_does(1, a, 0) & 0xff; }
static unsigned c16(uint32_t a) { return chip_does(3, a, 0); }
static void cw8(uint32_t a, unsigned v) { chip_does(2, a, v); }
static void cw16(uint32_t a, unsigned v) { chip_does(4, a, v); }

static void test_rom(void)
{
	begin();
	is("ROM bank 05", bus_read(0x058100), 5);
	is("ROM bank 25", bus_read(0x258100), 0x25);
	is("ROM bank 85: the third megabyte", bus_read(0x858100), 0x45);
	is("ROM bank A5: the fourth", bus_read(0xa58100), 0x65);
	is("ROM bank C2", bus_read(0xc20100), 4);
	is("ROM bank F2, upper half", bus_read(0xf28100), 0x65);
	bus_write(0x2221, 2);
	is("2221: D0 moves", bus_read(0xd10100), 0x42);
	is("2221 without bit 7: 20 stays", bus_read(0x238100), 0x23);
	bus_write(0x2221, 0x80);
	is("2221 with bit 7: 20 moves, too", bus_read(0x238100), 3);
	is("and D0", bus_read(0xd10100), 2);
	bus_write(0x2222, 0x83);
	is("2222: 80", bus_read(0x818100), 0x61);
	bus_write(0x2223, 0x81);
	is("2223: A0", bus_read(0xa18100), 0x21);
	is("2220 stays", bus_read(0x018100), 1);
	is("the chip sees the same: 20", c8(0x238100), 3);
	is("the chip sees the same: 80", c8(0x818100), 0x61);
	is("the chip sees the same: D1", c8(0xd10100), 2);
	bus_write(0x2220, 0x04);
	is("a megabyte behind the end is there again", bus_read(0xc10100), 2);
	bus_write(0xc10100, 0x99);
	is("nobody writes to ROM", bus_read(0xc10100), 2);
}

static void test_iram(void)
{
	begin();
	for (unsigned k = 0; k < 4; k++) {
		static const uint8_t banks[] = { 0x00, 0x3f, 0x80, 0xbf };

		bus_write((uint32_t)banks[k] << 16 | 0x3123, 0x40 + k);
		is("internal memory at 3123", bus_read((uint32_t)banks[3 - k] << 16 | 0x3123), 0x40 + (int)k);
	}
	is("the chip sees it at 0123", c8(0x000123), 0x43);
	is("and at 3123", c8(0x853123), 0x43);
	cw8(0x3f0124, 0x5e);
	is("the chip writes at 0124", bus_read(0x003124), 0x5e);
	cw8(0x003125, 0x5f);
	is("the chip writes at 3125", bus_read(0x003125), 0x5f);
	is("the first 8 KiB of the console are its own", (bus_write(0x0123, 0x77), c8(0x000123)), 0x43);
	bus_write(0x003800, 0x11);
	is("nothing at 3800", bus_read(0x003000), 0);
	/* 2229 and 222A: a bit for each 256 bytes, 1: may be written */
	bus_write(0x2229, 0xfd);
	bus_write(0x3123, 0x66);
	bus_write(0x3023, 0x67);
	is("2229: not 3100-31FF", bus_read(0x3123), 0x43);
	is("2229: but the rest", bus_read(0x3023), 0x67);
	bus_write(0x222a, 0x00);
	cw8(0x000223, 0x68);
	is("222A is not the console's", bus_read(0x3223), 0x68);
	cw8(0x00222a, 0x80);		/* it still has to answer */
	cw8(0x000224, 0x69);
	bus_write(0x3700, 0);
	is("222A: not 0200", bus_read(0x3224), sn.chip[0x224]);
	is("222A: not 0200, really", sn.chip[0x224] == 0x69, 0);
	cw8(0x002229, 0xff);
	bus_write(0x3123, 0x6a);
	is("2229 is not the chip's", bus_read(0x3123), 0x43);
}

static void test_bwram(void)
{
	begin();
	/* after power on nobody may write to the first 8 MiB: 2228 is FF, 2226 and 2227 are 0 */
	bus_write(0x401234, 0x12);
	cw8(0x401235, 0x13);
	is("nobody may write before 2226", bus_read(0x401234), 0);
	is("nobody may write before 2227", bus_read(0x401235), 0);
	bus_write(0x2226, 0x80);
	bus_write(0x401234, 0x12);
	cw8(0x401235, 0x13);
	is("2226: the console may", bus_read(0x401234), 0x12);
	is("2226: the chip may not", bus_read(0x401235), 0);
	bus_write(0x2226, 0);
	cw8(0x2227, 0x80);
	bus_write(0x401234, 0x22);
	cw8(0x401235, 0x23);
	is("2227: the console may not", bus_read(0x401234), 0x12);
	is("2227: the chip may", bus_read(0x401235), 0x23);
	cw8(0x2227, 0);
	bus_write(0x2228, 0xf2);	/* 256 << 2 = 1 KiB, the upper bits do not count */
	bus_write(0x4003ff, 0x31);
	bus_write(0x400400, 0x32);
	cw8(0x4003fe, 0x33);
	cw8(0x400401, 0x34);
	is("2228: the last byte that is protected", bus_read(0x4003ff), 0);
	is("2228: the first one behind", bus_read(0x400400), 0x32);
	is("2228: the same for the chip", c16(0x4003fe), 0);
	is("2228: the first one behind, for the chip", bus_read(0x400401), 0x34);
	bus_write(0x2226, 0x80);
	cw8(0x2227, 0x80);
	bus_write(0x416789, 0x41);
	is("bank 41", bus_read(0x416789), 0x41);
	is("bank 45 is 41", bus_read(0x456789), 0x41);
	is("bank 4D is 41", bus_read(0x4d6789), 0x41);
	is("128 KiB: bank 43 is 41", bus_read(0x436789), 0x41);
	is("bank 41 for the chip", c8(0x416789), 0x41);
	/* 6000-7FFF: 8 KiB of it, each side its own */
	bus_write(0x2224, 0x0b);	/* 16000 */
	is("2224: 6789 is 416789", bus_read(0x006789), 0x41);
	is("2224: in bank BF, too", bus_read(0xbf6789), 0x41);
	bus_write(0x3f7000, 0x42);
	is("a write there", bus_read(0x417000), 0x42);
	bus_write(0x403789, 0x43);
	bus_write(0x400789, 0x44);
	is("2224 is not the chip's", c8(0x006789), 0x44);
	cw8(0x2225, 1);
	is("2225: 6789 is 402789", (bus_write(0x402789, 0x45), c8(0x006789)), 0x45);
	is("2225 is not the console's", bus_read(0x006789), 0x41);
	cw8(0x807788, 0x46);
	is("the chip writes there", bus_read(0x403788), 0x46);
	/* 60-6F: one pixel for each address */
	bus_write(0x400100, 0xe4);
	bus_write(0x400101, 0x5a);
	is("4 bits: 600200", c8(0x600200), 4);
	is("4 bits: 600201", c8(0x600201), 14);
	is("4 bits: 600202", c8(0x600202), 10);
	is("4 bits: 600203", c8(0x600203), 5);
	cw8(0x600201, 0xf3);
	is("4 bits: a write changes only its own", bus_read(0x400100), 0x34);
	cw8(0x223f, 0x80);
	bus_write(0x400100, 0xe4);
	for (unsigned i = 0; i < 4; i++)
		is("2 bits: 600400", c8(0x600400 + i), i);
	cw8(0x600402, 0xf1);
	is("2 bits: a write changes only its own", bus_read(0x400100), 0xd4);
	cw16(0x2225, 0x8000 | 0x82);	/* the window shows pixels: block 2 is 604000 */
	is("2225.7: pixels at 6000", (bus_write(0x401000, 0x1b), c8(0x006002)), 1);
	cw8(0x006001, 1);
	is("2225.7: written there", bus_read(0x401000), 0x17);
	begin_with(5);			/* 32 KiB, as Super Mario RPG */
	start_chip();
	bus_write(0x2226, 0x80);
	bus_write(0x401111, 0x51);
	is("32 KiB: again after them", bus_read(0x409111), 0x51);
	is("32 KiB: the same for the chip", c8(0x431111), 0x51);
	is("32 KiB: what 2224 = 4 shows", (bus_write(0x2224, 4), bus_read(0x007111)), 0x51);
	/* the far end of the window's choice */
	begin();
	bus_write(0x2226, 0x80);
	bus_write(0x412345, 0x5e);
	bus_write(0x419001, 0x97);
	cw8(0x2225, 9);
	is("2225: the tenth piece", c8(0x6345), 0x5e);
	cw8(0x223f, 0);
	cw8(0x2225, 0x99);
	is("2225: pixels, piece 25", c8(0x6002) | c8(0x6003) << 4, 0x97);
	cw8(0x2225, 0);
}

static void test_nobody(void)
{
	begin();
	bus_write(0x7e0040, 0x3c);
	is("the console reads 2200", (bus_read(0x7e0040), bus_read(0x2200)), 0x3c);
	is("the console reads 2301", (bus_read(0x7e0040), bus_read(0x2301)), 0x3c);
	is("the console reads 2306", (bus_read(0x7e0040), bus_read(0x2306)), 0x3c);
	is("230E: no version, as on a real cartridge", (bus_read(0x7e0040), bus_read(0x230e)), 0x3c);
	is("nobody in bank 50", (bus_read(0x7e0040), bus_read(0x501234)), 0x3c);
	is("the chip has no 4210", c8(0x004210), 0);	/* the last byte of its bus: the bank */
	is("the chip cannot read 2300", c8(0x002300), 0);
	cw8(0x002224, 1);
	is("the chip cannot write 2224", (bus_write(0x2226, 0x80), bus_write(0x402000, 1), bus_write(0x400000, 2), bus_read(0x6000)), 2);
	bus_write(0x2209, 0x05);
	is("the console cannot write 2209", bus_read(0x2300), 0);
}

static void test_flags(void)
{
	begin();
	bus_write(0x2200, 0x0b);
	is("2200: a message", c8(0x2301), 0x0b);
	cw8(0x2209, 0x07);
	is("2209: a message", bus_read(0x2300), 0x07);
	is("no interrupt yet", sn.chip_irq, 0);
	cw8(0x2209, 0x86);
	wait_for(2000);
	is("2209.7: the flag", bus_read(0x2300), 0x86);
	is("2201 is 0: no interrupt", sn.chip_irq, 0);
	bus_write(0x2201, 0x80);
	is("2201.7", sn.chip_irq, 1);
	bus_write(0x2202, 0x20);
	is("2202: not this flag", bus_read(0x2300), 0x86);
	bus_write(0x2202, 0x80);
	is("2202: the flag is gone", bus_read(0x2300), 0x06);
	is("2202: and the interrupt", sn.chip_irq, 0);
	/* nobody asks the chip for anything: the interrupt comes by itself, soon */
	w16(0x3701, 0x80);
	w16(0x3704, 0x2209);
	bus_write(0x3706, 0);
	bus_write(0x3700, 2);
	wait_for(3000);
	is("the interrupt comes by itself", sn.chip_irq, 1);
	bus_write(0x2202, 0x80);

	/* to the chip */
	bus_write(0x3710, 0);
	bus_write(0x3711, 0);
	bus_write(0x2200, 0x80);
	wait_for(1000);
	is("2200.7: a flag", c8(0x2301), 0x80);
	is("220A is 0: no IRQ", bus_read(0x3710), 0);
	bus_write(0x3701, 0);		/* its P must allow it: the program leaves I set, so it goes over WAI */
	cw8(0x220a, 0x80);
	bus_write(0x3700, 6);		/* wai */
	wait_for(2000);
	is("I is set: WAI ends without an IRQ", bus_read(0x3710), 0);
	bus_write(0x2200, 0);
	cw8(0x220b, 0x80);
	is("220B: the flag is gone", c8(0x2301), 0);
	cw8(0x220a, 0x10);
	bus_write(0x2200, 0x13);
	wait_for(2000);
	is("2200.4: one NMI", bus_read(0x3711), 1);
	bus_write(0x2200, 0x10);
	wait_for(2000);
	is("2200.4: a second one", bus_read(0x3711), 2);
	bus_write(0x2200, 0x00);
	wait_for(2000);
	is("2200.4 is 0: none", bus_read(0x3711), 2);
	cw8(0x220a, 0);
	bus_write(0x2200, 0x10);
	wait_for(2000);
	is("220A.4 is 0: none", bus_read(0x3711), 2);
	cw8(0x220a, 0x10);
	wait_for(2000);
	is("allowed later: it comes", bus_read(0x3711), 3);
}

/* an own program for the chip, at 8400 */
static void begin_program(const uint8_t *code, unsigned n)
{
	begin_with(7);
	memcpy(rom + 0x400, code, n);
	bus_write(0x2229, 0xff);
	w16(0x2203, 0x8400);
	w16(0x2205, 0x8340);
	w16(0x2207, 0x8300);
}

static void test_irq(void)
{
	static const uint8_t code[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x10, 0x07, 0xa9, 0xa0, 0x8d, 0x0a, 0x22, 0x58, 0x80, 0xfe };
	/* 222a = ff, 0710 = 0, 220a = a0, cli, forever */

	begin_program(code, sizeof(code));
	bus_write(0x2200, 0);
	wait_for(2000);
	is("no IRQ", bus_read(0x3710), 0);
	bus_write(0x2200, 0x81);
	wait_for(2000);
	is("2200.7: an IRQ, once", bus_read(0x3710), 1);
	is("2301 in it", bus_read(0x3713), 0x81);
	bus_write(0x2200, 0x82);
	wait_for(2000);
	is("the next one", bus_read(0x3710), 2);
	bus_write(0x2200, 0x20);		/* reset */
	bus_write(0x3710, 0);
	wait_for(1000);
	bus_write(0x2200, 0x80);
	wait_for(2000);
	is("after a reset it begins anew", bus_read(0x3710), 1);
	{
		/* 222a, 0711 = 0, 220a = 90, cli, forever; NMI: one more in 0711, and only a message of 01 takes the flag back */
		static const uint8_t more[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x11, 0x07, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0x58, 0x80, 0xfe };
		static const uint8_t handler[] = { 0xee, 0x11, 0x07, 0xad, 0x01, 0x23, 0x4a, 0x90, 0x05, 0xa9, 0x10, 0x8d, 0x0b, 0x22, 0x40 };
		/* then an interrupt and COP: its handler is in ROM, also when one of the others came before */
		static const uint8_t cop[] = { 0x18, 0xfb, 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x12, 0x07, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0x58, 0xcb, 0x02, 0x00, 0x80, 0xfb };
		static const uint8_t on_cop[] = { 0xee, 0x12, 0x07, 0x40 };

		begin_program(more, sizeof(more));
		memcpy(rom + 0x500, handler, sizeof(handler));
		w16(0x2205, 0x8500);
		bus_write(0x2200, 0);
		wait_for(2000);
		bus_write(0x2200, 0x10);
		wait_for(2000);
		is("2200.4: an NMI", bus_read(0x3711), 1);
		bus_write(0x2200, 0x10);
		wait_for(2000);
		is("not again while its flag is there", bus_read(0x3711), 1);
		bus_write(0x2200, 0x01);
		cycle(6);
		begin_program(cop, sizeof(cop));
		memcpy(rom + 0x500, on_cop, sizeof(on_cop));
		rom[0x7fe4] = 0x00;
		rom[0x7fe5] = 0x85;
		bus_write(0x2200, 0);
		wait_for(2000);
		is("no COP yet", bus_read(0x3712), 0);
		bus_write(0x2200, 0x80);
		wait_for(3000);
		is("a COP after an interrupt", bus_read(0x3712), 1);
	}
}

/* The processor looks for an interrupt before the last cycle of each instruction ("Timing" in the Super Famicom Development
 * Wiki), as machine.c does it for the console's: behind CLI, REP and PLP one instruction more is done, and SEI comes too late */
static void test_last_look(void)
{
	/* 222a, 0719 = 0, 220a = 80, sei; wait for 0719; then what is tried, and nop */
	static const uint8_t code[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x19, 0x07, 0xa9, 0x80, 0x8d, 0x0a, 0x22, 0x78, 0xad, 0x19, 0x07, 0xf0, 0xfb };
	/* 0717: P of the program, 0718: the lowest byte of its place, one more in 0710 */
	static const uint8_t handler[] = { 0xa3, 0x01, 0x8d, 0x17, 0x07, 0xa3, 0x02, 0x8d, 0x18, 0x07, 0xa9, 0x80, 0x8d, 0x0b, 0x22, 0xee, 0x10, 0x07, 0x40 };
	static const struct { const char *what; uint8_t code[5], n, i, later; } tries[] = {
		{ "cli, nop", { 0x58, 0xea }, 2, 0, 0 },
		{ "cli, wai", { 0x58, 0xcb }, 2, 0, 0 },
		{ "cli, sei", { 0x58, 0x78 }, 2, 4, 0 },
		{ "cli, sep", { 0x58, 0xe2, 0x04 }, 3, 4, 0 },
		{ "rep, nop", { 0xc2, 0x04, 0xea }, 3, 0, 0 },
		{ "pha, plp, nop", { 0xa9, 0x30, 0x48, 0x28, 0xea }, 5, 0, 0 },
		{ "php, cli, plp", { 0x08, 0x58, 0x28 }, 3, 4, 0 },
		{ "wai with I, then cli, nop", { 0xcb, 0x58, 0xea }, 3, 0, 0 },
		{ "cli, wai, and only then the interrupt", { 0x58, 0xcb }, 2, 0, 1 },
	};
	/* 222a, 0710, 0714, 0715 = 0, 220a = 80
	 * 1: sei, as long as 0716 says; 0715 is 0: cli, wai, 1; else 0715 = 0, one more in 0714, cli, 1 */
	static const uint8_t sleeper[] = {
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x14, 0x07, 0x9c, 0x15, 0x07, 0xa9, 0x80, 0x8d, 0x0a, 0x22,
		0x78, 0xae, 0x16, 0x07, 0xca, 0xd0, 0xfd, 0xad, 0x15, 0x07, 0xd0, 0x04, 0x58, 0xcb, 0x80, 0xf0,
		0x9c, 0x15, 0x07, 0xee, 0x14, 0x07, 0x58, 0x80, 0xe7
	};
	static const uint8_t order[] = { 0x48, 0xa9, 0x80, 0x8d, 0x0b, 0x22, 0xee, 0x15, 0x07, 0x68, 0x40 };
	unsigned sleeps = 0;

	for (unsigned k = 0; k < sizeof(tries) / sizeof(*tries); k++) {
		begin_program(code, sizeof(code));
		memcpy(rom + 0x400 + sizeof(code), tries[k].code, tries[k].n);
		rom[0x401 + sizeof(code) + tries[k].n] = 0x80;		/* a nop, then forever */
		rom[0x402 + sizeof(code) + tries[k].n] = 0xfe;
		memcpy(rom + 0x500, handler, sizeof(handler));
		w16(0x2207, 0x8500);
		bus_write(0x2200, 0);
		wait_for(2000);
		bus_write(0x3710, 0);
		bus_write(0x2200, tries[k].later ? 0 : 0x80);
		wait_for(2000);
		is("sei: no interrupt", bus_read(0x3710), 0);
		bus_write(0x3719, 1);
		wait_for(2000);
		if (tries[k].later) {
			bus_write(0x2200, 0x80);
			wait_for(2000);
		}
		is(tries[k].what, bus_read(0x3710), 1);
		is("where it came", bus_read(0x3718), (long)sizeof(code) + tries[k].n);
		is("I there", bus_read(0x3717) & 4, tries[k].i);
	}
	begin_program(sleeper, sizeof(sleeper));
	memcpy(rom + 0x500, order, sizeof(order));
	w16(0x2207, 0x8500);
	bus_write(0x3716, 1);
	bus_write(0x2200, 0);
	wait_for(2000);
	for (unsigned k = 0; k < 600; k++) {
		bus_write(0x3716, (uint8_t)(1 + k * 7 % 100));
		bus_write(0x2200, 0x80);
		wait_for(500 + k * 3);
		bus_write(0x2200, 0x80);
		wait_for(6000);
		sleeps += bus_read(0x3715) != 0;
	}
	is("sei, look, cli, wai never sleeps with an order", sleeps, 0);
}

/* the vectors of the console: 220C and 220E instead of ROM if 2209 says so */
static void one(void)
{
	step();
	step();
}
static void test_vectors(void)
{
	begin();
	sn.wram[0x100] = 0xea;
	for (int k = 0; k < 4; k++) {
		static const uint16_t to[] = { 0x9222, 0x7001, 0x9111, 0x6002 };
		ref_t *c = &sn.cpu;

		cw16(0x220e, 0x7001);
		cw16(0x220c, 0x6002);
		cw8(0x2209, (k & 1 ? 0x50 : 0) | 0x80);
		bus_write(0x2201, k < 2 ? 0x80 : 0);
		wait_for(1200);
		c->e = 0;
		c->p = 0x30;
		c->pb = 0x7e;
		c->pc = 0x100;
		if (k >= 2)
			sn.nmi_edge = 1;
		one();
		is(k < 2 ? "IRQ of the console" : "NMI of the console", c->pc, to[k]);
		c->p = 0x34;
		bus_write(0x2202, 0x80);
	}
	sn.cpu.pb = 0;
	sn.cpu.pc = 0x8000;
	is("and they still read as ROM", bus_read(0x00ffea), 0x11);
	is("2300 says which", bus_read(0x2300) & 0x50, 0x50);
}

static void test_reset(void)
{
	begin();
	bus_write(0x3720, 0);
	w16(0x2203, 0x8380);			/* a loop that counts at D + 20, D = 0 */
	bus_write(0x2200, 0x20);
	bus_write(0x3020, 0);
	wait_for(20000);
	is("a reset holds it", bus_read(0x3020), 0);
	bus_write(0x222a, 0xff);
	bus_write(0x2200, 0x00);
	wait_for(20000);
	is("it runs", bus_read(0x3020) != 0, 1);
	bus_write(0x2200, 0x40);
	{
		unsigned was = bus_read(0x3020);

		wait_for(20000);
		is("2200.6 stops it", bus_read(0x3020), (long)was);
		bus_write(0x2200, 0x00);
		wait_for(20000);
		is("and it goes on", bus_read(0x3020) != was, 1);
	}
}

/* inx, bne: 2 + 3 cycles of 2 clocks, 256 times, and then inc 20, bra: 5 + 3, less the 1 of the last bne */
static void test_speed(void)
{
	unsigned was, now;

	begin();
	w16(0x2203, 0x8380);
	bus_write(0x2200, 0x20);
	bus_write(0x3020, 0);
	bus_write(0x2200, 0);
	wait_for(10000);
	was = bus_read(0x3020);
	wait_for(100 * 2 * (256 * 5 + 7));
	now = bus_read(0x3020);
	is("100 rounds in ROM, within 7 in 100", abs((int)((now - was) & 255) - 100) <= 7, 1);
	/* the same in BW-RAM: 2 + 3 bytes of 2 cycles for inx, bne, and 2 internal ones: 12 - and once 4 bytes and 5 */
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < sizeof(loop_rom); i++)
		bus_write(0x006380 + i, loop_rom[i]);
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x6380);
	bus_write(0x3020, 0);
	bus_write(0x2200, 0);
	wait_for(10000);
	was = bus_read(0x3020);
	wait_for(100 * 2 * (256 * 8 + 10));
	now = bus_read(0x3020);
	is("100 rounds in BW-RAM, within 7 in 100", abs((int)((now - was) & 255) - 100) <= 7, 1);
	/* three bytes and an internal cycle in each instruction, as in a usual program: then it is exact.  200 times lda 0,x,
	 * and inc 20, jmp: 808 cycles */
	for (unsigned i = 0; i < 400; i += 2) {
		rom[0x400 + i] = 0xb5;
		rom[0x401 + i] = 0;
	}
	memcpy(rom + 0x400 + 400, (const uint8_t[]){ 0xe6, 0x20, 0x4c, 0x00, 0x84 }, 5);
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x8400);
	bus_write(0x3020, 0);
	bus_write(0x2200, 0);
	wait_for(10000);
	was = bus_read(0x3020);
	wait_for(200 * 2 * 808);
	now = bus_read(0x3020);
	is("10.74 MHz in ROM, 200 rounds", abs((int)((now - was) & 255) - 200) <= 1, 1);
}

static void test_math(void)
{
	/* SnesLab, "Validation tests": measured on a real cartridge.  7FF8 / 0: the table there says 7F08 for what is left, the
	 * text above it 7FF8; the text is taken */
	static const uint16_t div[][4] = {
		{ 0x87f8, 0xfffb, 0x0000, 0x7808 }, { 0x87f8, 0x0000, 0x0001, 0x7808 }, { 0x80f8, 0x0000, 0x0001, 0x7f08 },
		{ 0x7ff8, 0x0000, 0xffff, 0x7ff8 }, { 0x8000, 0x0000, 0x0001, 0x8000 }, { 0x8000, 0x8000, 0xffff, 0x0000 },
		{ 0x8000, 0x492a, 0xffff, 0x36d6 }, { 0x8000, 0x0101, 0xff81, 0x0081 }, { 0x53fe, 0x0037, 0x0186, 0x0034 },
	};
	static const int32_t mul[][2] = { { 3, 5 }, { -3, 5 }, { 3, -5 }, { -32768, -32768 }, { 32767, -32768 }, { 0, 7 } };

	begin();
	for (unsigned i = 0; i < sizeof(div) / sizeof(div[0]); i++) {
		cw8(0x2250, 1);
		cw16(0x2251, div[i][0]);
		cw16(0x2253, div[i][1]);
		is("a division", c16(0x2306), div[i][2]);
		is("its rest", c16(0x2308), div[i][3]);
	}
	for (unsigned i = 0; i < sizeof(mul) / sizeof(mul[0]); i++) {
		cw8(0x2250, 0);
		cw16(0x2251, (uint16_t)mul[i][0]);
		cw16(0x2253, (uint16_t)mul[i][1]);
		is("a product", (int32_t)(c16(0x2306) | c16(0x2308) << 16), mul[i][0] * mul[i][1]);
	}
	/* the first factor stays */
	cw16(0x2251, 0xfffe);
	cw16(0x2253, 7);
	cw16(0x2253, 9);
	is("the first factor stays", c16(0x2306), 0x10000 - 18);
	is("and its sign", c16(0x2308), 0xffff);
	/* the sum, 40 bits */
	cw8(0x2250, 2);
	is("2250.1 clears the sum", c16(0x2306) | c16(0x2308) | c8(0x230a), 0);
	cw16(0x2251, 1000);
	cw16(0x2253, 1000);
	cw16(0x2253, (uint16_t)-300);
	is("a sum", (int32_t)(c16(0x2306) | c16(0x2308) << 16), 700000);
	cw16(0x2251, (uint16_t)-1000);
	cw16(0x2253, 1000);
	is("a sum below 0", (int32_t)(c16(0x2306) | c16(0x2308) << 16), -300000);
	is("its upper 8 bits", c8(0x230a), 0xff);
	is("nothing is over", c8(0x230b) & 0x80, 0);
	cw8(0x2250, 3);			/* the sum also with bit 0 */
	cw16(0x2251, 0x8000);
	for (int i = 0; i < 4; i++)
		cw16(0x2253, 0x8000);
	is("2250.0 does not matter for a sum", c8(0x230a), 1);
	for (int i = 4; i < 511; i++)
		cw16(0x2253, 0x8000);
	is("511 of the largest: not over yet", c8(0x230b) & 0x80, 0);
	cw16(0x2253, 0x8000);
	is("512 of the largest are too many", c8(0x230b) & 0x80, 0x80);
	is("and wrap around", c8(0x230a), 0x80);
	cw16(0x2251, 1);
	cw16(0x2253, 1);
	is("230b stays", c8(0x230b) & 0x80, 0x80);
	cw8(0x2250, 2);
	is("until the sum is cleared", c8(0x230b) & 0x80, 0);
	/* the second number is gone after a calculation */
	cw8(0x2250, 0);
	cw16(0x2251, 3);
	cw16(0x2253, 5);
	cw8(0x2254, 1);
	is("2253 is 0 again after a product", c16(0x2306), 3 * 256);
}

static void test_bits(void)
{
	static const uint8_t data[] = { 0xb1, 0x5c, 0xe3, 0x7a, 0x96, 0x0f, 0xc8, 0x2d };
	uint64_t all = 0;
	unsigned at;

	begin();
	memcpy(rom + 0x3500, data, sizeof(data));
	memcpy(rom + 0x183500, data, sizeof(data));
	rom[0x183500] = 0xa2;
	for (unsigned i = 0; i < 8; i++)
		all |= (uint64_t)data[i] << 8 * i;
	cw16(0x2259, 0xb500);
	cw8(0x225b, 0x00);
	is("16 bits from ROM", c16(0x230c), 0x5cb1);
	is("and again: nothing moves by itself", c16(0x230c), 0x5cb1);
	at = 0;
	for (unsigned n = 1; n < 12; n += 3) {
		cw8(0x2258, n);
		at += n;
		is("fixed: a write of 2258 goes on", c16(0x230c), (long)(all >> at & 0xffff));
	}
	cw8(0x2258, 0);
	at += 16;
	is("a length of 0 is 16", c16(0x230c), (long)(all >> at & 0xffff));
	cw16(0x2259, 0xb501);
	cw8(0x225b, 0x00);
	is("the lowest bit of the address does not count", c16(0x230c), 0x5cb1);
	cw8(0x2258, 0x85);
	at = 5;
	for (int i = 0; i < 6; i++, at += 5)
		is("by itself: a read goes on", c16(0x230c), (long)(all >> at & 0xffff));
	cw16(0x2259, 0x3500);
	cw8(0x225b, 0xd8);
	is("bank D8", c16(0x230c), 0x5ca2);
	cw8(0x225b, 0x41);
	is("bank 41 is bank 00", c16(0x230c), 0x5cb1);
	rom[0x383500] = 0xc3;
	rom[0x383501] = 0x11;
	bus_write(0x2221, 0x83);
	cw16(0x2259, 0xb500);
	cw8(0x225b, 0x30);
	is("the banks of 2221 count", c16(0x230c), 0x11c3);
}

static void test_timer(void)
{
	static const uint8_t code[] = {		/* 222a = ff, 0710 = 0, 220a = 40, cli, 2211, forever */
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x10, 0x07, 0xa9, 0x40, 0x8d, 0x0a, 0x22, 0x58, 0xcb, 0x80, 0xfd
	};
	unsigned v, h;

	begin();
	cw8(0x2210, 0);
	cw8(0x2211, 0);
	wait_for(1364 * 10);
	h = c16(0x2302);
	v = c16(0x2304);
	is("the timer after 10 lines: line", v >= 10 && v <= 12, 1);
	is("a dot is below 341", h < 341, 1);
	wait_for(1364 * 262 - 2000);
	c16(0x2302);
	is("262 lines in a picture", c16(0x2304) <= 14, 1);
	cw8(0x2210, 0x80);
	cw8(0x2211, 0);
	wait_for(4 * 512 * 5);
	c16(0x2302);
	v = c16(0x2304);
	is("one after the other: the upper bits count 512 dots", v >= 5 && v <= 7, 1);

	for (int k = 0; k < 4; k++) {
		static const uint8_t want[4] = { 0, 20, 2, 2 };

		begin_program(code, sizeof(code));
		bus_write(0x2200, 0);
		wait_for(1000);
		sn.chip[0x710] = 0;
		/* the registers are the chip's: another program puts them there */
		{
			uint8_t set[64], n = 0;
			static const uint16_t r[5] = { 0x2212, 0x2213, 0x2214, 0x2215, 0x2210 };
			const uint8_t to[5] = { 100, 0, 50, 0, (uint8_t)k };

			for (unsigned i = 0; i < 5; i++) {
				set[n++] = 0xa9;
				set[n++] = to[i];
				set[n++] = 0x8d;
				set[n++] = (uint8_t)r[i];
				set[n++] = (uint8_t)(r[i] >> 8);
			}
			set[n++] = 0x8d;		/* 2211 */
			set[n++] = 0x11;
			set[n++] = 0x22;
			set[n++] = 0x4c;
			set[n++] = 0x00;
			set[n++] = 0x84;
			memcpy(rom + 0x500, set, n);
		}
		bus_write(0x2200, 0x20);
		w16(0x2203, 0x8500);
		bus_write(0x2200, 0);
		wait_for(k < 2 ? 1364 * 20 : 1364 * (262 + 60));
		is(k == 0 ? "timer off" : k == 1 ? "HEN: in each line" : k == 2 ? "VEN: once a picture" : "both: once a picture", bus_read(0x3710), want[k]);
	}
}

/* the chip counts the time that has passed for its timer now and then only: what is not counted yet belongs to the time before
   2211, and before a state that is loaded */
static void test_timer_late(void)
{
	static const uint8_t code[] = {		/* 222a = ff, 2210 = 0, wait for 30 lines, 2211, 0710 = line, 0711 = 5a, forever */
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x10, 0x22, 0xa0, 0x10, 0xca, 0xd0, 0xfd, 0x88, 0xd0, 0xfa, 0x9c, 0x11, 0x22,
		0xad, 0x02, 0x23, 0xad, 0x04, 0x23, 0x8d, 0x10, 0x07, 0xa9, 0x5a, 0x8d, 0x11, 0x07, 0x80, 0xfe
	};
	static uint8_t was[CHIP_MOST];
	unsigned line;

	begin_program(code, sizeof(code));
	bus_write(0x2200, 0);
	sn.clock += 1364 * 40;			/* the console looks at nothing until then */
	line = bus_read(0x3710);
	is("2211 after 30 lines: they are over", bus_read(0x3711), 0x5a);
	is("2211 after 30 lines: the timer begins with line 0", line, 0);

	begin();
	cw8(0x2210, 0);
	cw8(0x2211, 0);
	chip->run(sn.clock);
	memcpy(was, sn.chip, sizeof(was));
	sn.clock += 1364 * 30;
	bus_read(0x3710);
	memcpy(sn.chip, was, sizeof(was));
	sn.clock -= 1364 * 30;
	chip->loaded();
	c16(0x2302);
	is("a state: the timer does not count the lines after it", c16(0x2304) <= 2, 1);
}
/* clocks from the beginning of the timer to its first interrupt, and from there to the nth one after it */
static uint32_t first, later;
static int pal;
static void timed(unsigned how, unsigned h, unsigned v, unsigned n)
{
	const uint8_t code[] = {
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x10, 0x07, 0xa9, 0x40, 0x8d, 0x0a, 0x22, 0x58,	/* 222a, 0710, 220a, cli */
		0xa9, (uint8_t)h, 0x8d, 0x12, 0x22, 0xa9, (uint8_t)(h >> 8), 0x8d, 0x13, 0x22,
		0xa9, (uint8_t)v, 0x8d, 0x14, 0x22, 0xa9, (uint8_t)(v >> 8), 0x8d, 0x15, 0x22,
		0xa9, (uint8_t)how, 0x8d, 0x10, 0x22, 0x8d, 0x11, 0x22, 0x80, 0xfe		/* 2210, 2211, forever */
	};
	uint32_t from;

	begin_program(code, sizeof(code));
	cart.pal = pal;
	bus_write(0x2200, 0);
	from = sn.clock;
	while (chip->run(sn.clock), sn.chip[0x710] == 0 && sn.clock - from < 3000000)
		cycle(6);
	first = sn.clock - from;
	while (chip->run(sn.clock), sn.chip[0x710] < 1 + n && sn.clock - from < 6000000)
		cycle(6);
	later = sn.clock - from - first;
}
static int near(uint32_t a, uint32_t b) { return a - b + 560 <= 1120; }	/* what the chip does is seen every 512 clocks */
static void test_periods(void)
{
	uint32_t alone;

	timed(1, 100, 0, 10);
	is("HEN: each line", near(later, 10 * 1364), 1);
	timed(0x81, 100, 0, 10);
	is("HEN, one after the other: every 512 dots", near(later, 10 * 2048), 1);
	timed(3, 100, 261, 1);
	is("both: 262 lines", near(later, 262 * 1364), 1);
	is("and line 261 is the last one", near(first, 261 * 1364 + 400), 1);
	timed(0x83, 500, 300, 1);
	is("both, one after the other: 512 times 512 dots", near(later, 512 * 512 * 4), 1);
	is("300 * 512 + 500 dots", near(first, (300 * 512 + 500) * 4), 1);
	pal = 1;
	timed(3, 100, 311, 1);
	pal = 0;
	is("50 Hz: 312 lines", near(later, 312 * 1364), 1);
	timed(2, 0, 50, 1);
	alone = first;
	is("VEN: 262 lines", near(later, 262 * 1364), 1);
	timed(2, 340, 50, 1);
	is("VEN alone: at the beginning of the line", first, (long)alone);
	timed(3, 340, 50, 1);
	is("with HEN: later", first >= alone + 1024, 1);
	/* 2303-2305 show what was there when 2302 was read */
	begin();
	cw8(0x2210, 0);
	cw8(0x2211, 0);
	wait_for(1364 * 40);
	alone = c8(0x2302);
	{
		unsigned h = c8(0x2303), v = c8(0x2304);

		wait_for(1364 * 7 + 300);
		is("the line stays as it was", c8(0x2304), (long)v);
		is("the upper bit of the dot, too", c8(0x2303), (long)h);
		is("until 2302 is read", (c8(0x2302), c8(0x2304)) >= v + 7, 1);
	}
}

static void test_dma(void)
{
	static const struct { uint8_t control; uint32_t from, to; int bw; } way[] = {
		{ 0x80, 0x01b500, 0x000100, 0 }, { 0x84, 0xd83500, 0x010123, 1 }, { 0x81, 0x012345, 0x000200, 0 }, { 0x86, 0x000300, 0x003456, 1 },
	};

	begin();
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < 600; i++) {
		rom[0xb500 + i] = (uint8_t)(i * 7);
		rom[0x183500 + i] = (uint8_t)(i * 5 + 1);
		bus_write(0x412345 + i, (uint8_t)(i * 3 + 2));
		if (i < 256)
			bus_write(0x3300 + i, (uint8_t)(i * 11 + 3));
	}
	for (unsigned k = 0; k < 4; k++) {
		unsigned wrong = 0, n = 200;
		uint32_t to = way[k].bw ? 0x400000 | way[k].to : 0x3000 | way[k].to;

		cw8(0x220b, 0x20);
		cw8(0x2230, way[k].control);
		cw16(0x2232, way[k].from & 0xffff);
		cw8(0x2234, way[k].from >> 16);
		cw16(0x2238, n);
		cw16(0x2235, way[k].to & 0xffff);
		if (way[k].bw) {
			is("to BW-RAM: not before 2237", bus_read(to + 1), sn.sram[way[k].to + 1]);
			is("to BW-RAM: not over before it began", c8(0x2301) & 0x20, 0);
			cw8(0x2237, way[k].to >> 16);
		}
		wait_for(3000);
		is("the DMA is over", c8(0x2301) & 0x20, 0x20);
		for (unsigned i = 0; i < n; i++) {
			static const uint8_t f[4][2] = { { 7, 0 }, { 5, 1 }, { 3, 2 }, { 11, 3 } };

			wrong += bus_read(to + i) != (uint8_t)(i * f[k][0] + f[k][1]);
		}
		is("bytes of a DMA", wrong, 0);
	}
	/* how long: 40,000 bytes from ROM to BW-RAM are 80,000 cycles; the other ways: test_dma_time() */
	cw8(0x220b, 0x20);
	cw8(0x2230, 0x84);
	cw16(0x2232, 0);
	cw8(0x2234, 0);
	cw16(0x2238, 40000);
	cw16(0x2235, 0);
	cw8(0x2237, 1);
	wait_for(150000);
	is("5.37 MHz: not over yet", c8(0x2301) & 0x20, 0);
	wait_for(12000);
	is("5.37 MHz: over now", c8(0x2301) & 0x20, 0x20);
	/* from a memory to itself: nothing */
	for (int to = 0; to < 2; to++) {
		bus_write(to ? 0x410120 : 0x3120, 0x44);
		cw8(0x220b, 0x20);
		cw8(0x2230, to ? 0x85 : 0x82);
		cw16(0x2232, 0x200);
		cw16(0x2238, 200);
		cw16(0x2235, 0x100);
		cw8(0x2237, 1);
		wait_for(3000);
		is("a memory to itself: nothing", bus_read(to ? 0x410120 : 0x3120), 0x44);
		is("and no flag", c8(0x2301) & 0x20, 0);
	}
	/* nothing with 2230.7 off */
	cw8(0x220b, 0x20);
	cw8(0x2230, 0x00);
	bus_write(0x3150, 0x99);
	cw16(0x2238, 200);
	cw16(0x2235, 0x100);
	wait_for(3000);
	is("2230.7 is 0: nothing", bus_read(0x3150), 0x99);
	is("2230.7 is 0: no flag", c8(0x2301) & 0x20, 0);
	/* the console may begin one, too */
	cw8(0x2230, 0x80);
	w16(0x2232, 0xb500);
	bus_write(0x2234, 1);
	w16(0x2235, 0x100);
	is("the console begins a DMA", bus_read(0x3101), 7);
}

/* the bytes of a tile from 64 pixels, as the picture chip wants them */
static void tile(const uint8_t *pixel, unsigned bits, uint8_t *to)
{
	memset(to, 0, 8 * bits);
	for (unsigned y = 0; y < 8; y++)
		for (unsigned x = 0; x < 8; x++)
			for (unsigned p = 0; p < bits; p++)
				if (pixel[8 * y + x] >> p & 1)
					to[p / 2 * 16 + 2 * y + p % 2] |= (uint8_t)(0x80 >> x);
}
static void test_tiles(void)
{
	for (unsigned mode = 0; mode < 3; mode++) {
		unsigned bits = 8u >> mode, size = 8 * bits, wrong = 0, wide = 4, tiles = 12;
		static uint8_t pixels[32][64];

		begin();
		srand(mode);
		bus_write(0x2226, 0x80);
		for (unsigned t = 0; t < tiles; t++)
			for (unsigned i = 0; i < 64; i++) {
				unsigned x = t % wide * 8 + i % 8, y = t / wide * 8 + i / 8;
				uint32_t a = 0x404000 + (y * wide * 8 + x) * bits / 8;
				unsigned shift = x * bits % 8;

				pixels[t][i] = (uint8_t)(rand() & ((1 << bits) - 1));
				bus_write(a, (uint8_t)((bus_read(a) & ~(((1 << bits) - 1) << shift)) | pixels[t][i] << shift));
			}
		/* the first way: the console copies, and the chip makes tiles of a picture in BW-RAM */
		cw8(0x2230, 0xb0);
		bus_write(0x2231, (uint8_t)(mode | 2 << 2));
		w16(0x2232, 0x4000);
		bus_write(0x2234, 0);
		is("no tile yet", bus_read(0x2300) & 0x20, 0);
		bus_write(0x2201, 0x20);
		w16(0x2235, 0x500);
		wait_for(1000);
		is("the first tile is ready", bus_read(0x2300) & 0x20, 0x20);
		is("and an interrupt", sn.chip_irq, 1);
		bus_write(0x2202, 0x20);
		is("2202.5", bus_read(0x2300) & 0x20, 0);
		is("2202.5: no interrupt", sn.chip_irq, 0);
		bus_write(0x2100, 0x80);
		bus_write(0x2115, 0x80);
		w16(0x2116, 0x1000);
		sn.dma[1].param = 1;
		sn.dma[1].port = 0x18;
		sn.dma[1].a = 0x4000;
		sn.dma[1].bank = 0x40;
		sn.dma[1].count = (uint16_t)(tiles * size);
		bus_write(0x420b, 2);
		wait_for(100);
		for (unsigned t = 0; t < tiles; t++) {
			uint8_t want[64];

			tile(pixels[t], bits, want);
			for (unsigned i = 0; i < size; i++)
				wrong += sn.vram[0x2000 + t * size + i] != want[i];
		}
		is("tiles of a picture", wrong, 0);
		is("while it lasts the buffer holds the last two", bus_read(0x3500 + size), sn.vram[0x2000 + 11 * size]);
		bus_write(0x2231, 0x80);
		is("2231.7: BW-RAM is itself again", bus_read(0x404001), sn.sram[0x4001]);
		/* the second way: the chip writes pixels, two lines of 8 */
		cw8(0x2231, mode);
		cw8(0x2230, 0xa0);
		cw16(0x2235, 0x400);
		wrong = 0;
		for (unsigned t = 0; t < 4; t++) {
			uint8_t want[64];

			for (unsigned i = 0; i < 64; i += 2)
				cw16(0x2240 + (i & 15), pixels[t][i] | (unsigned)pixels[t][i + 1] << 8);
			tile(pixels[t], bits, want);
			for (unsigned i = 0; i < size; i++)
				wrong += bus_read(0x3400 + (t & 1) * size + i) != want[i];
		}
		is("tiles of single pixels", wrong, 0);
		cw8(0x2230, 0);
		sn.chip[0x400] = 0x5a;
		for (unsigned i = 0; i < 8; i += 2)
			cw16(0x2240 + i, 0xffff);
		is("2230.7 is 0: no tiles", bus_read(0x3400), 0x5a);
	}
}

/* 3 in bits 0-1 of 2231 is reserved; whatever it does, the buffer never goes past the internal memory */
static void test_reserved(void)
{
	static uint8_t was[CHIP_MOST];

	begin();
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < 64; i++)
		bus_write(0x400000 + i, 0xff);
	cw8(0x2230, 0xb0);
	bus_write(0x2231, 3);
	w16(0x2232, 0);
	bus_write(0x2234, 0);
	w16(0x2235, 0x7ff);
	wait_for(1000);
	bus_read(0x2300);			/* it is up to date */
	memcpy(was, sn.chip, sizeof(was));
	chip->read(0x400008);
	chip->read(0x400018);
	is("the processor is as before", memcmp(was + 2048, sn.chip + 2048, sizeof(ref_t)), 0);
}
/* a state with a counter that the timer cannot have would never end */
static void test_foreign(void)
{
	static uint8_t other[CHIP_MOST];
	unsigned at = 0, was;

	begin();
	for (unsigned i = 0; i < 16; i++)
		cw8(0x2240 + i, 0xa0 + i);
	cw8(0x2210, 0x83);
	cw8(0x2211, 0);
	wait_for(600000);
	bus_read(0x2300);
	while (at < CHIP_MOST - 16 && !(sn.chip[at] == 0xa0 && sn.chip[at + 1] == 0xa1 && sn.chip[at + 15] == 0xaf))
		at++;
	memcpy(other, sn.chip, sizeof(other));
	is("150,000 dots, one after the other: a state fits", chip->fits(other), 1);
	other[at - 0x30] = 3;			/* 2210 */
	is("in lines: it does not", chip->fits(other), 0);
	/* nor may its time be far away */
	bus_read(0x2300);
	sn.clock += 1200000u << 9;
	chip->loaded();
	was = bus_read(0x3700);
	for (at = 0; at < CHIP_MOST; at++)
		other[at] = sn.chip[at];
	chip->run(sn.clock + 5000);
	is("a state from far away: it only goes on", was == 0 && chip->fits(sn.chip) && memcmp(other, sn.chip, sizeof(other)) != 0, 1);
	sn.clock -= 1200000u << 9;
	chip->loaded();
	chip->run(sn.clock + 5000);
	is("or from the future", chip->fits(sn.chip), 1);
}

/* the machine as it is now; the chip may have put off some of its own time, but run() settles that */
static void keep(uint8_t *to)
{
	chip->run(sn.clock);
	memcpy(to, &sn, sizeof(sn));
}
/* it must make no difference how often it is told to run, and a state must hold everything */
static void test_often(void)
{
	static uint8_t before[sizeof(sn)], once[CHIP_MOST];
	uint32_t until;

	begin();
	cw16(0x2212, 77);
	cw8(0x2210, 1);
	cw16(0x2238, 5000);
	cw8(0x2230, 0x84);
	cw16(0x2235, 0);
	cw8(0x220a, 0x60);
	cw8(0x2237, 0);
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x8380);
	bus_write(0x2200, 0);
	keep(before);
	until = sn.clock + 300000;
	chip->run(until);
	memcpy(once, sn.chip, sizeof(once));
	for (unsigned by = 6; by < 5000; by = by * 3 + 1) {
		memcpy(&sn, before, sizeof(sn));
		if (chip->loaded)
			chip->loaded();
		for (uint32_t at = sn.clock; (int32_t)(until - at) > 0; at += by)
			chip->run(at);
		chip->run(until);
		is("the same, however often it is told to run", memcmp(once, sn.chip, sizeof(once)), 0);
	}
	is("a state fits", chip->fits(sn.chip), 1);
	memset(before, 0xff, sizeof(before));
	is("nonsense does not", chip->fits(before), 0);
	is("the state", chip->state <= CHIP_MOST, 1);
}
/* DMA and HDMA may take many bytes of the BW-RAM at once: the same ones that are there to read one by one */
static void test_pieces(void)
{
	begin();
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < 0x2000; i += 7) {
		bus_write(0x400000 + i, (uint8_t)(i * 5));
		bus_write(0x403ff0 + i, (uint8_t)(i * 3));
	}
	bus_write(0x2224, 2);
	for (unsigned k = 0; k < 9; k++) {
		static const struct { uint32_t a; uint16_t n; uint8_t param, there; } t[] = {
			{ 0x400000, 2000, 1, 1 }, { 0x403ff0, 300, 0, 1 }, { 0x006000, 512, 1, 1 }, { 0x3f7ff0, 16, 1, 1 },
			{ 0x3f7ff0, 17, 1, 0 }, { 0x400010, 4, 0x11, 0 }, { 0x400010, 4, 0x09, 0 }, { 0x003000, 4, 1, 0 }, { 0x500000, 4, 1, 0 },
		};
		const uint8_t *p;
		unsigned wrong = 0;

		sn.dma[3].param = t[k].param;
		sn.dma_on = 8;
		p = chip->dma(3, t[k].a, t[k].n);
		sn.dma_on = 0;
		is("a piece for DMA", p != NULL, t[k].there);
		for (unsigned i = 0; p && i < t[k].n; i++)
			wrong += p[i] != bus_read(t[k].a + i);
		is("its bytes", wrong, 0);
	}
}

/* When the console only waits for the chip, silent() says how long that goes on.  It must be the time at which somebody
 * who asks in every cycle finds the change, and nothing else may differ */
static const uint8_t slowly[] = {	/* 8400: it counts and writes, then says so in 0730 or with an interrupt, and goes on */
	0xa9, 0xff, 0x8d, 0x2a, 0x22,	/* lda #ff, sta 222a */
	0xa2, 0x00,			/* ldx #0 */
	0xee, 0x20, 0x07,		/* 8407 inc 0720 */
	0xfe, 0x01, 0x06,		/* inc 0601,x */
	0xe8, 0xe0, 0x7f, 0xd0, 0x02,	/* inx, cpx #7f, bne +2 */
	0xa2, 0x00,			/* ldx #0 */
	0xce, 0x22, 0x07,		/* dec 0722 */
	0xd0, 0xee,			/* bne 8407 */
	0xce, 0x23, 0x07,		/* dec 0723 */
	0xd0, 0xe9,			/* bne 8407 */
	0xad, 0x24, 0x07,		/* lda 0724 */
	0x8d, 0x30, 0x07,		/* sta 0730 */
	0xad, 0x25, 0x07,		/* lda 0725 */
	0x8d, 0x09, 0x22,		/* sta 2209 */
	0x80, 0xd9,			/* bra 8407 */
};
static uint32_t seen;			/* what HDMA wrote, each time */
static unsigned longer, broken;	/* answers that were more than what was asked; and it was over before that */
static void one_cycle(void)
{
	cycle(6);
	while (bus_wanted())		/* HDMA comes between two instructions */
		others(6);
}
static void watched_cycle(void)
{
	one_cycle();
	sn.frame_done = 0;		/* as if the next picture began */
	seen = seen * 31 + sn.reg[0x26];
}
static uint32_t lesser(uint32_t a, uint32_t b) { return a < b ? a : b; }
/* so long nothing but the chip does something: until HDMA, the blank, or the end of the picture */
static uint32_t nothing_else(void)
{
	int end = sn.vblank ? 262 : 225, line = (end - sn.v) * 1364 - sn.h, h = H_HDMA - sn.h;

	if (sn.hdma_due || sn.hdma_init_due || (!sn.v && sn.h <= H_HDMA_INIT))
		return 0;
	if (sn.hdmaen && !sn.vblank)
		line = h > 0 ? h : h + 1364;
	return line > 16 ? (uint32_t)line - 16 : 0;
}
/* waits until one of these bytes is another one (2), the interrupt comes (1), or for so long (0) */
static int waited(uint32_t clocks, unsigned by, const chip_byte_t *these, unsigned n)
{
	uint32_t until = sn.clock + clocks, end = 0;
	int said = 0;

	while ((int32_t)(until - sn.clock) > 0) {
		uint32_t from = sn.clock, most = lesser(lesser(by, until - from), nothing_else()), left = 0;

		if (most) {
			left = chip->silent(these, n, most);
			if (left > most) {		/* not before that, if nothing else happens */
				longer++;
				broken += said && (int32_t)(from + left - end) < 0;
				said = 1;
				end = from + left;
				left = most;
			}
		}
		do {
			watched_cycle();
			if (sn.chip_irq) {
				broken += said && (int32_t)(sn.clock - end) < 0;
				return 1;
			}
		} while (sn.clock - from < left);
		for (unsigned i = 0; i < n; i++)
			if (chip->read(these[i].a) != these[i].is) {
				broken += said && (int32_t)(sn.clock - end) < 0;
				return 2;
			}
	}
	return 0;
}
static void test_silent(void)
{
	static uint8_t before[sizeof(sn)], once[sizeof(sn)];
	unsigned ends[3] = { 0, 0, 0 };

	for (unsigned k = 0; k < 96; k++) {
		static const uint16_t line[] = { 20, 217, 222, 230 };
		static const unsigned by[] = { 700, 1364, 9338, 100000 };
		chip_byte_t these[2] = { { 0x3730, 0 }, { 0x3731, 0x55 } };
		int how = 0, got;
		uint32_t at = 0, what = 0;

		begin_program(slowly, sizeof(slowly));
		for (unsigned i = 0; i < 0x80; i++)
			bus_write(0x3600 + i, (uint8_t)(i ? i : 0xff));	/* an HDMA table: 127 lines, a byte for each */
		for (unsigned i = 0; i < 240; i++) {			/* another: each line the byte at 3720 */
			sn.wram[0x1000 + 3 * i] = 1;
			sn.wram[0x1001 + 3 * i] = 0x20;
			sn.wram[0x1002 + 3 * i] = 0x37;
		}
		bus_write(0x3731, 0x55);
		bus_write(0x3722, (uint8_t)(k * 37));
		bus_write(0x3723, (uint8_t)(1 + k % 5 * 2));
		bus_write(0x3724, k & 4 ? 0 : 1);			/* it writes something else, or only an interrupt comes */
		bus_write(0x3725, 0x80);
		bus_write(0x2201, k & 8 ? 0x80 : 0);
		if (k >= 32) {						/* HDMA from the chip's memory in two ways */
			sn.dma[2].param = k >= 64 ? 0x40 : 0;
			sn.dma[2].port = 0x26;
			sn.dma[2].a = k >= 64 ? 0x1000 : 0x3600;
			sn.dma[2].bank = k >= 64 ? 0x7e : 0;
			sn.dma[2].ibank = 0;
			bus_write(0x420c, 4);
		}
		while (sn.v != line[k & 3])
			one_cycle();
		bus_write(0x2200, 0);
		sn.frame_done = 0;
		keep(before);
		for (unsigned i = 0; i < 5; i++) {
			memcpy(&sn, before, sizeof(sn));
			if (chip->loaded)
				chip->loaded();
			seen = 0;
			got = waited(150000, i ? by[i - 1] : 0, these, 2);
			if (!i) {
				how = got;
				at = sn.clock;
				ends[got]++;
			}
			is("the end of a wait: why", got, how);
			is("the end of a wait: when", sn.clock, at);
			while (!got && sn.v != 230)		/* a program that goes on waits until the blank at least */
				watched_cycle();
			bus_write(0x3740, 0x77);
			for (unsigned j = 0; j < 900; j++)
				watched_cycle();
			sn.frame_done = 1;		/* so that a state could be saved */
			chip->run(sn.clock);
			if (!i) {
				what = seen;
				memcpy(once, &sn, sizeof(sn));
			} else {
				is("what HDMA found in a wait", seen, what);
				is("everything after a wait", memcmp(once, &sn, sizeof(sn)), 0);
			}
		}
	}
	is("answers for longer than was asked", longer != 0, 1);
	is("and it was over before", broken, 0);
	is("waits that go on, that end with an interrupt, or with a byte", ends[0] && ends[1] && ends[2], 1);
	/* HDMA that changes what else a program looks at: the chip may not go further than it was asked for */
	for (unsigned k = 0; k < 4; k++) {
		static const uint8_t port[] = { 0x26, 0x80, 0x40, 0x26 };
		chip_byte_t at = { 0x3730, 0 };
		uint32_t until;

		begin_program(slowly, sizeof(slowly));
		bus_write(0x3723, 200);
		bus_write(0x2200, 0);
		sn.dma[2].param = k == 3 ? 0x80 : 0;
		sn.dma[2].port = port[k];
		sn.dma[2].a = 0x1000;
		sn.dma[2].bank = 0x7e;
		while (sn.v != 20)
			cycle(6);
		bus_write(0x420c, 4);
		sn.frame_done = 0;
		until = sn.clock + 3000;
		keep(before);
		chip->run(until);
		memcpy(once, sn.chip, CHIP_MOST);
		memcpy(&sn, before, sizeof(sn));
		chip->loaded();
		is("an answer", chip->silent(&at, 1, 3000), 3000);
		chip->run(sn.clock);
		is(k ? "not further than asked for" : "further than asked for", memcmp(once, sn.chip, CHIP_MOST) != 0, !k);
	}
	begin();
	is("another byte than it said", chip->silent(&(chip_byte_t){ 0x3701, (uint8_t)~bus_read(0x3701) }, 1, 1000), 0);
}

/* the console's line follows the flag of the chip every 2048 clocks, and at once when the console writes to the chip */
static void test_line(void)
{
	for (unsigned k = 0; k < 24; k++) {
		begin();
		bus_write(0x2202, 0x80);
		bus_write(0x2201, 0x80);
		wait_for(k * 90);
		w16(0x3701, 0x80);
		w16(0x3704, 0x2209);
		bus_write(0x3706, 0);
		bus_write(0x3700, 2);
		is("not at once", sn.chip_irq, 0);
		for (int i = 0; i < 2000 && !sn.chip_irq; i++)
			cycle(6);
		is("the interrupt comes", sn.chip_irq, 1);
		is("at a multiple of 2048 clocks", sn.clock % 2048 < 8 + 40, 1);
		bus_write(0x2202, 0x80);
		is("2202 ends it at once", sn.chip_irq, 0);
		bus_write(0x2201, 0);
		cw8(0x2209, 0x80);
		wait_for(5000);
		is("not allowed, no interrupt", sn.chip_irq, 0);
		bus_write(0x2202, 0);
		is("nor with another write", sn.chip_irq, 0);
		is("but the flag is there", bus_read(0x2300) >> 7, 1);
		bus_write(0x2201, 0x80);
		is("2201 allows it: at once", sn.chip_irq, 1);
	}
}
/* A command and a look at the answer 18 cycles later, as Super Mario RPG does it: the old answer must be gone by then.  And how
 * often the console sees what the chip does: every 64 clocks behind a write, later every 512 */
static void test_answer(void)
{
	static const uint8_t answers[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xad, 0x40, 0x37, 0xf0, 0xfb, 0x9c, 0x41, 0x37, 0x80, 0xfe };
	/* 222a = ff, l: lda 3740, beq l, stz 3741, forever */
	static const uint8_t counts[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xee, 0x41, 0x37, 0x80, 0xfb };	/* inc 3741 again and again */
	unsigned old = 0;

	for (unsigned k = 0; k < 256; k++) {
		begin_program(answers, sizeof(answers));
		bus_write(0x3740, 0);
		bus_write(0x3741, 1);
		bus_write(0x2200, 0);
		wait_for(1500 + 2 * k);
		old += bus_read(0x3741) != 1;
		wait_for(k % 7 * 100);
		bus_write(0x3740, 0x12);
		wait_for(130);
		old += bus_read(0x3741);
	}
	is("the old answer 18 cycles after a command", old, 0);
	begin_program(counts, sizeof(counts));
	bus_write(0x2200, 0);
	wait_for(5000);
	for (unsigned k = 0; k < 40; k++) {
		unsigned soon = 0, late = 0;
		uint8_t was = 0, is_now;

		wait_for(24);
		bus_write(0x3700, 0);
		for (unsigned i = 0; i < 64; i++, was = is_now)
			soon += (is_now = bus_read(0x3741)) != was;
		wait_for(600);
		for (unsigned i = 0; i < 512; i++, was = is_now)
			late += (is_now = bus_read(0x3741)) != was;
		is("behind a write it is seen every 64 clocks", soon >= 6 && soon <= 10, 1);
		is("later every 512", late >= 6 && late <= 10, 1);
	}
}
/* ---------------------------------------------------------------- more of the same, at the edges */

/* addresses where nothing is, and those next to them */
static void test_empty(void)
{
	begin();
	bus_write(0x3000, 0x21);
	bus_write(0x3800, 0x11);
	is("3800 is not 3000 for the console: written", bus_read(0x3000), 0x21);
	bus_write(0x7e0040, 0x3c);
	is("nothing at 3800: the last byte on the bus", (bus_read(0x7e0040), bus_read(0x3800)), 0x3c);
	cw8(0x003800, 0x12);
	is("3800 is not 3000 for the chip: written", bus_read(0x3000), 0x21);
	is("3800 is not 3000 for the chip: read", c8(0x003800), 0);
	is("0800 is not 0000 for the chip", c8(0x000800), 0);
	cw8(0x2209, 5);
	is("2300 is not for the chip", c8(0x2300), 0);
	bus_write(0x2226, 0x80);
	bus_write(0x401234, 5);
	bus_write(0x501234, 6);
	is("bank 50 is not bank 40", bus_read(0x401234), 5);
}
/* each register belongs to one side */
static void test_sides(void)
{
	begin();
	cw8(0x2201, 0x80);
	cw8(0x2209, 0x80);
	for (int i = 0; i < 5; i++)
		wait_for(1000), bus_read(0x2300);
	is("2201 is not for the chip", sn.chip_irq, 0);
	cw8(0x2222, 0);
	is("2222 is not for the chip", c8(0xe10100), 0x42);
	cw8(0x2226, 0x80);
	bus_write(0x401000, 7);
	is("2226 is not for the chip", bus_read(0x401000), 0);
	cw8(0x2228, 0);
	bus_write(0x401000, 7);
	is("2228 is not for the chip", bus_read(0x401000), 0);
	bus_write(0x2227, 0x80);
	cw8(0x401000, 8);
	is("2227 is not for the console", bus_read(0x401000), 0);
	bus_write(0x2226, 0x80);
	bus_write(0x402000, 0x44);
	bus_write(0x400000, 0x45);
	bus_write(0x2225, 1);
	is("2225 is not for the console", c8(0x6000), 0x45);
	bus_write(0x2230, 0x80);
	bus_write(0x3100, 0x99);
	cw16(0x2238, 4);
	w16(0x2232, 0x8000); bus_write(0x2234, 1);
	w16(0x2235, 0x100);
	is("2230 is not for the console", bus_read(0x3100), 0x99);
	cw8(0x2230, 0x80);
	bus_write(0x2238, 0);
	w16(0x2235, 0x100);
	is("2238 is not for the console", bus_read(0x3100), rom[0x8000]);
	bus_write(0x220a, 0x10);
	bus_write(0x3711, 0);
	bus_write(0x2200, 0x10);
	wait_for(2000);
	is("220A is not for the console", bus_read(0x3711), 0);
}
/* flags stay until they are taken back, and are there also when nobody allows an interrupt */
static void test_flags_stay(void)
{
	begin();
	cw8(0x2209, 0x80);
	cw8(0x2209, 0x05);
	is("a later message leaves the flag of 2300", bus_read(0x2300), 0x85);
	bus_write(0x2200, 0x80);
	bus_write(0x2200, 0x04);
	is("a later message leaves the flag of 2301", c8(0x2301), 0x84);
	bus_write(0x2200, 0x10);
	cw8(0x220b, 0x10);
	is("220B clears only what it names", c8(0x2301), 0x80);
	cw8(0x2212, 0); cw8(0x2213, 0);
	cw8(0x2210, 1);
	wait_for(3000);
	is("the flag of the timer, without 220A", c8(0x2301) & 0x40, 0x40);
	cw8(0x2230, 0xb0);
	bus_write(0x2231, 0);
	w16(0x2232, 0);
	bus_write(0x2234, 0);
	w16(0x2235, 0x100);
	is("the flag of the first tile, without 2201", bus_read(0x2300) & 0x20, 0x20);
	/* no second NMI from another write of 220A */
	begin();
	{
		static const uint8_t code[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x11, 0x07, 0x9c, 0x10, 0x07, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0x58, 0xcb, 0xee, 0x15, 0x07, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0xea, 0x80, 0xfe };
		static const uint8_t h[] = { 0xee, 0x11, 0x07, 0x40 };	/* leaves the flag */

		begin_program(code, sizeof(code));
		memcpy(rom + 0x500, h, sizeof(h));
		w16(0x2205, 0x8500);
		bus_write(0x3715, 0);
		bus_write(0x2200, 0);
		wait_for(2000);
		bus_write(0x2200, 0x10);
		wait_for(3000);
		is("NMI ends WAI", bus_read(0x3715), 1);
		is("220A written again: no second NMI", bus_read(0x3711), 1);
		is("the flag of the NMI is no IRQ", bus_read(0x3710), 0);
	}
}
/* sums below 0, and what a division leaves */
static void test_math_more(void)
{
	begin();
	cw8(0x2250, 2);
	cw16(0x2251, 0xffff);
	cw16(0x2253, 5);
	cw16(0x2253, 5);
	cw16(0x2253, 5);
	is("a sum below 0 is not over", c8(0x230b) & 0x80, 0);
	is("3 times -1 * 5", c16(0x2306), 0xfff1);
	cw8(0x2250, 2);
	cw16(0x2251, 0x8000);
	for (int i = 0; i < 513; i++)
		cw16(0x2253, 0x7fff);
	is("below -2^39: over", c8(0x230b) & 0x80, 0x80);
	cw8(0x2250, 0);
	cw16(0x2253, 1);
	is("a product does not take that away", c8(0x230b) & 0x80, 0x80);
	cw8(0x2250, 1);
	cw16(0x2251, 100);
	cw16(0x2253, 7);
	is("100 / 7", c16(0x2306), 14);
	cw16(0x2253, 7);
	is("a division leaves 0 to divide", c16(0x2306), 0);
}
/* the reader of bits, with another address */
static void test_bits_again(void)
{
	begin();
	rom[0x3500] = 0x5a; rom[0x3501] = 0xa5;
	cw16(0x2259, 0xb500);
	cw8(0x225b, 0);
	cw8(0x2258, 0x84);
	c16(0x230c);
	cw16(0x2259, 0xb500);
	cw8(0x225b, 0);
	c16(0x230c);
	is("225B: no more bits are taken", c16(0x230c), 0xa55a);
	cw16(0x2259, 0x3500);
	cw8(0x225b, 5);
	is("05:3500 shows 00:B500", c16(0x230c), 0xa55a);
}
/* 2302-2305 go up to the end, and a dot or line that there is not never comes */
static void test_counters(void)
{
	unsigned v;

	begin();
	cw8(0x2210, 0);
	/* the dots go on with 4 clocks each, up to 340 */
	{
		unsigned most = 0;

		for (int i = 0; i < 60; i++) {
			unsigned l = c8(0x2302), g = c8(0x2303);

			most = most > (l | g << 8) ? most : (l | g << 8);
			wait_for(200);
		}
		is("the dot goes up to 340", most > 300 && most < 341, 1);
	}
	cw8(0x2210, 0x80);
	cw8(0x2211, 0);
	wait_for(2048 * 300);
	v = (c16(0x2302), c16(0x2304));
	is("line 300 of the linear mode", v >= 299 && v <= 303, 1);
	/* a dot or line that never comes */
	cw8(0x2210, 0); cw8(0x2211, 0);
	cw16(0x2212, 400); cw16(0x2214, 3);
	cw8(0x220b, 0x40);
	cw8(0x2210, 3);
	wait_for(1364 * 300);
	is("dot 400 never comes, with a line", c8(0x2301) & 0x40, 0);
	cw8(0x2210, 1);
	wait_for(1364 * 3);
	is("dot 400 never comes", c8(0x2301) & 0x40, 0);
	cw8(0x2210, 0);
	cw16(0x2212, 4); cw16(0x2214, 262);
	cw8(0x2210, 3);
	wait_for(1364 * 600);
	is("line 262 never comes", c8(0x2301) & 0x40, 0);
}
/* from the linear mode, whose circle is longer, to lines */
static void test_timer_alone(void)
{
	begin();
	cw8(0x2210, 0);
	cw16(0x2214, 20);
	cw8(0x2210, 2);
	cw8(0x2211, 0);
	cw8(0x220b, 0x40);
	bus_write(0x2200, 0x40);
	wait_for(1364 * 30);
	bus_write(0x2200, 0);
	is("the timer goes on while 2200.6 is 1", c8(0x2301) & 0x40, 0x40);
}
/* clocks for a round of 64 times this instruction (4 bytes of ROM), inc 20, jmp: within 7 in 100 */
static void time_of(const char *what, const uint8_t *op, unsigned cycles)
{
	unsigned was, now;

	begin();
	bus_write(0x2226, 0x80);
	cw8(0x2227, 0x80);
	for (unsigned i = 0; i < 256; i++)
		rom[0x400 + i] = op[i & 3];
	memcpy(rom + 0x500, (const uint8_t[]){ 0xe6, 0x20, 0x4c, 0x00, 0x84 }, 5);
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x8400);
	bus_write(0x3020, 0);
	bus_write(0x2200, 0);
	wait_for(10000);
	was = bus_read(0x3020);
	wait_for(100 * 2 * (64 * cycles + 8));
	now = bus_read(0x3020);
	is(what, abs((int)((now - was) & 255) - 100) <= 7, 1);
}
static void test_speed_more(void)
{
	time_of("a byte from bank 40: two cycles", (const uint8_t[]){ 0xaf, 0x00, 0x01, 0x40 }, 6);
	time_of("a byte to bank 40: two cycles", (const uint8_t[]){ 0x8f, 0x00, 0x01, 0x40 }, 6);
	time_of("a byte from 6000: two cycles", (const uint8_t[]){ 0xaf, 0x00, 0x61, 0x00 }, 6);
	time_of("a byte to 6000: two cycles", (const uint8_t[]){ 0x8f, 0x00, 0x61, 0x00 }, 6);
	time_of("a byte of the internal memory: one", (const uint8_t[]){ 0xaf, 0x00, 0x31, 0x00 }, 5);
	time_of("a byte of the ROM: one", (const uint8_t[]){ 0xaf, 0x00, 0x91, 0x00 }, 5);
}
/* a cartridge without BW-RAM: nobody writes over anything */
static void test_no_bwram(void)
{
	begin_with(0);
	start_chip();
	is("without BW-RAM: the chip reads", (c8(0x400100), c8(0x006100), c8(0x620100), 1), 1);
	cw8(0x400100, 1); cw8(0x6100, 1); cw8(0x620100, 1);
	bus_write(0x400100, 1); bus_write(0x6100, 1);
	bus_read(0x400100); bus_read(0x6100);
	for (unsigned to = 0; to < 8; to += 4) {
		cw8(0x2230, 0x80 | to | (to ? 2 : 1));
		cw16(0x2232, 0x100); cw8(0x2234, 0); cw16(0x2238, 64);
		cw16(0x2235, 0x100); cw8(0x2237, 0x40);
	}
	is("without BW-RAM: a copy from there", bus_read(0x3110), 0);
	is("without BW-RAM: it goes on", (cw8(0x3123, 0x5b), bus_read(0x3123)), 0x5b);
}
/* a state from just behind the message: the NMI still comes */
static void test_state_with_an_nmi(void)
{
	begin();
	cw8(0x220a, 0x10);
	bus_write(0x3711, 0);
	bus_write(0x2200, 0x10);
	chip->loaded();
	bus_write(0x2200, 0);
	wait_for(2000);
	is("the NMI comes from a state, too", bus_read(0x3711), 1);
}
static void test_linear(void)
{
	begin();
	cw8(0x2210, 0x83);
	cw16(0x2212, 100); cw16(0x2214, 511);
	cw8(0x2211, 0);
	wait_for(800000);
	cw16(0x2214, 1);
	cw8(0x220b, 0x40);
	cw8(0x2210, 3);
	is("from the linear mode to lines: no interrupt", c8(0x2301) & 0x40, 0);
	c16(0x2302);
	is("from the linear mode to lines: a line that there is", c16(0x2304) < 262, 1);
	is("from the linear mode to lines: a right state", chip->fits(sn.chip), 1);
}
/* a DMA of so many bytes is not over after the smaller number of clocks, but after the larger one */
static unsigned took(unsigned control, unsigned n, unsigned least_, unsigned most_)
{
	unsigned a, b;

	cw8(0x220b, 0x20);
	cw8(0x2230, control);
	cw16(0x2232, 0);
	cw8(0x2234, control & 3 ? 0 : 0xc1);
	cw16(0x2238, n);
	cw16(0x2235, 0);
	if (control & 4)
		cw8(0x2237, 1);
	wait_for(least_);
	a = c8(0x2301) & 0x20;
	wait_for(most_ - least_);
	b = c8(0x2301) & 0x20;
	return !a && b;
}
/* how long a DMA takes, how much it copies, and its interrupt */
static void test_dma_time(void)
{
	static const uint8_t code[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x10, 0x07, 0xa9, 0x20, 0x8d, 0x0a, 0x22, 0x58, 0x80, 0xfe };

	begin();
	is("40,000 bytes from ROM to the internal memory: 10.74 MHz", took(0x80, 40000, 72000, 88000), 1);
	is("from ROM to BW-RAM: 5.37", took(0x84, 40000, 150000, 168000), 1);
	is("from BW-RAM to the internal memory: 5.37", took(0x81, 40000, 150000, 168000), 1);
	is("from the internal memory to BW-RAM: 5.37", took(0x86, 40000, 150000, 168000), 1);
	for (unsigned k = 0; k < 4; k++) {
		static const uint8_t how[] = { 0x80, 0x84, 0x81, 0x86 };

		begin();
		bus_write(0x2226, 0x80);
		for (unsigned i = 0; i < 16; i++) {
			rom[0xb500 + i] = (uint8_t)(i + 1);
			bus_write(0x400200 + i, (uint8_t)(i + 1));
			bus_write(0x3300 + i, (uint8_t)(i + 1));
			bus_write(0x3100 + i, 0xaa);
			bus_write(0x410100 + i, 0xaa);
		}
		cw8(0x2230, how[k]);
		cw16(0x2232, how[k] & 3 ? (how[k] & 1 ? 0x200 : 0x300) : 0xb500);
		cw8(0x2234, how[k] & 3 ? 0 : 1);
		cw16(0x2238, 5);
		cw16(0x2235, 0x100);
		if (how[k] & 4)
			cw8(0x2237, 1);
		is("5 bytes: the last", bus_read(how[k] & 4 ? 0x410104 : 0x3104), 5);
		is("5 bytes: not a sixth", bus_read(how[k] & 4 ? 0x410105 : 0x3105), 0xaa);
	}
	/* IRAM comes round */
	begin();
	bus_write(0x37f0, 0);
	cw8(0x2230, 0x80); cw16(0x2232, 0xb400); cw8(0x2234, 1); cw16(0x2238, 32);
	memset(rom + 0xb400, 0x77, 32);
	w16(0x2235, 0x7f8);
	is("after 07FF comes 0000", bus_read(0x3000 + 23), 0x77);
	begin();
	cw8(0x2230, 0x80); cw16(0x2232, 0xb400); cw8(0x2234, 1); cw16(0x2238, 32);
	memset(rom + 0xb400, 0x77, 32);
	w16(0x2235, 0x500);
	is("a DMA to 0500", bus_read(0x3500), 0x77);
	/* the interrupt after a DMA */
	begin_program(code, sizeof(code));
	bus_write(0x2200, 0);
	wait_for(2000);
	/* the DMA is started by a second program, which goes on with the first */
	{
		static const uint8_t more[] = { 0xa9, 0x80, 0x8d, 0x30, 0x22, 0xa9, 0x10, 0x8d, 0x38, 0x22, 0x9c, 0x39, 0x22, 0x9c, 0x35, 0x22, 0xa9, 0x01, 0x8d, 0x36, 0x22, 0x4c, 0x00, 0x84 };

		memcpy(rom + 0x600, more, sizeof(more));
		bus_write(0x2200, 0x20);
		w16(0x2203, 0x8600);
		bus_write(0x2200, 0);
		wait_for(3000);
		is("the interrupt after a DMA", bus_read(0x3710), 1);
	}
}
/* conversion 1 with a whole screen, over the end of a bank */
static void test_large_picture(void)
{
	uint8_t want[64], pixel[64];
	unsigned wrong = 0, bits = 4, size = 32, wide = 32;

	begin();
	bus_write(0x2226, 0x80);
	srand(5);
	for (unsigned i = 0; i < 0x4000; i++)
		bus_write(0x40e000 + i, (uint8_t)rand());
	cw8(0x2230, 0xb0);
	bus_write(0x2231, 1 | 5 << 2);
	w16(0x2232, 0xe000);
	bus_write(0x2234, 0);
	w16(0x2235, 0x500);
	for (unsigned t = 0; t < 32 * 14; t++) {
		uint32_t at = 0xe000 + t / wide * wide * size + t % wide * bits;

		for (unsigned i = 0; i < 64; i++) {
			unsigned b = sn.sram[at + i / 8 * wide * bits + i % 8 / 2];

			pixel[i] = i & 1 ? b >> 4 : b & 15;
		}
		tile(pixel, bits, want);
		for (unsigned i = 0; i < size; i++)
			wrong += chip->read(0x40e000 + t * size + i) != want[i];
	}
	is("a picture 32 tiles wide, over the end of a bank", wrong, 0);
	bus_write(0x2231, 0x81);
	is("2231 = 81 ends it, too", bus_read(0x40e001), sn.sram[0xe001]);
	begin();
	cw8(0x2230, 0x20);
	cw16(0x2235, 0x400);
	bus_write(0x3400, 0x5a);
	for (unsigned i = 0; i < 8; i += 2)
		cw16(0x2240 + i, 0xffff);
	is("2230.7 is 0 and the rest is right: no tiles", bus_read(0x3400), 0x5a);
	cw8(0x2230, 0xa0);
	cw8(0x2231, 1);
	bus_write(0x3402, 0x5a);
	for (unsigned k = 0; k < 2; k++) {
		cw16(0x2235, 0x400);
		for (unsigned i = 0; i < 8; i += 2)
			cw16(0x2240 + i, 0x0101);
	}
	is("eight pixels are a line", bus_read(0x3400), 0xff);
	is("a new address: the first line again", bus_read(0x3402), 0x5a);
}
/* the clock of the console begins at 0 again after 200 seconds */
static void test_clock_round(void)
{
	unsigned was;

	begin();
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x8380);
	bus_write(0x2200, 0);
	sn.clock = 0u - 1000000;
	chip->loaded();
	chip->run(sn.clock + 50000);
	was = sn.chip[0x20];
	chip->run(sn.clock + 60000);
	is("it runs before the clock comes round", sn.chip[0x20] != was, 1);
	was = sn.chip[0x20];
	chip->run(sn.clock + 1000000 + 60000);
	is("it runs after the clock has come round", sn.chip[0x20] != was, 1);
}
static uint8_t rom8[0x800000];
/* 2220-2223 have a third bit */
static void test_8_megabytes(void)
{
	begin();
	memcpy(rom8, rom, sizeof(rom));
	memcpy(rom8 + 0x400000, rom, sizeof(rom));
	for (uint32_t i = 0; i < 0x800000; i += 0x8000)
		rom8[i + 0x100] = (uint8_t)(i >> 15);
	rom8[0x7fd7] = 13;
	if (cart_load(rom8, sizeof(rom8)) || !chip)
		is("8 MB load", 1, 0);
	snes_power();
	bus_write(0x2221, 0x05);
	is("2221 = 5: the sixth megabyte", bus_read(0xd00100), 0xa0);
	bus_write(0x2221, 0x85);
	is("2221 = 85: the sixth megabyte in bank 20", bus_read(0x208100), 0xa0);
}
/* dma(): memory that is given away in one piece */
static void test_pieces_more(void)
{
	const uint8_t *p;
	static const uint8_t fill[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xa9, 0x80, 0x8d, 0x27, 0x22, 0x1a, 0x8f, 0x00, 0x01, 0x40, 0x80, 0xf9 };

	begin();
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < 16; i++) {
		bus_write(0x41fff0 + i, (uint8_t)(i + 1));
		bus_write(0x400000 + i, (uint8_t)(i + 17));
	}
	p = chip->dma(3, 0x41fff0, 32);
	is("128 KiB: a piece over the end", p == NULL || p[20] == 21, 1);
	begin_with(5);
	start_chip();
	bus_write(0x2226, 0x80);
	for (unsigned i = 0; i < 16; i++) {
		bus_write(0x407ff0 + i, (uint8_t)(i + 1));
		bus_write(0x400000 + i, (uint8_t)(i + 17));
	}
	p = chip->dma(3, 0x407ff0, 32);
	is("32 KiB: a piece over the end", p == NULL || p[20] == 21, 1);
	begin();
	bus_write(0x2226, 0x80);
	bus_write(0x416789, 0x41);
	bus_write(0x2224, 0x0b);
	p = chip->dma(3, 0x006789, 1);
	is("a piece of the 12th part at 6000", p && *p == 0x41, 1);
	begin_program(fill, sizeof(fill));
	bus_write(0x2200, 0);
	{
		unsigned same_ = 0;

		for (unsigned i = 0; i < 20; i++) {
			unsigned a, b;

			wait_for(3000);
			p = chip->dma(3, 0x400100, 4);
			a = p ? *p : 0;
			b = bus_read(0x400100);
			same_ += a == b;
		}
		is("a piece has what the chip wrote last", same_ >= 17, 1);
	}
}
/* silent(): when the chip may not go on further than it was asked for */
static void test_not_further(void)
{
	static uint8_t before[sizeof(sn)], once[sizeof(sn)];

	for (unsigned k = 0; k < 8; k++) {
		static const struct { const char *what; uint8_t bank, param, ibank, nmitimen; uint16_t a; } t[] = {
			{ "not further: the console has an interrupt at a dot", 0x7e, 0, 0, 0x10, 0x1000 },
			{ "not further: the console has an interrupt in a line", 0x7e, 0, 0, 0x20, 0x1000 },
			{ "not further: a table of HDMA in bank 40", 0x40, 0, 0, 0, 0x1000 },
			{ "not further: a table at 6100", 0x00, 0, 0, 0, 0x6100 },
			{ "not further: indirect from bank 40", 0x7e, 0x40, 0x40, 0, 0x1000 },
			{ "not further: a table that ends in 6000-7FFF", 0x80, 0, 0, 0, 0x7ff0 },
			{ "further: indirect from bank 7E", 0x7e, 0x40, 0x7e, 0, 0x1000 },
			{ "further: a table in bank 7E", 0x7e, 0, 0, 0, 0x1000 },
		};
		chip_byte_t at = { 0x3730, 0 };
		uint32_t until, got;

		begin_program(slowly, sizeof(slowly));
		bus_write(0x3723, 200);
		bus_write(0x2200, 0);
		sn.dma[2].param = t[k].param;
		sn.dma[2].port = 0x26;
		sn.dma[2].a = t[k].a;
		sn.dma[2].table = t[k].a;
		sn.dma[2].bank = t[k].bank;
		sn.dma[2].ibank = t[k].ibank;
		while (sn.v != 20)
			cycle(6);
		sn.nmitimen = t[k].nmitimen;
		sn.hdmaen = 4;
		sn.frame_done = 0;
		until = sn.clock + 3000;
		keep(before);
		chip->run(until);
		memcpy(once, sn.chip, CHIP_MOST);
		memcpy(&sn, before, sizeof(sn));
		chip->loaded();
		got = chip->silent(&at, 1, 3000);
		is("nothing changes for so long", got, 3000);
		chip->run(sn.clock);
		is(t[k].what, memcmp(once, sn.chip, CHIP_MOST) != 0, k >= 6);
		sn.hdmaen = 0;
	}
	/* asked for more than the rest of the picture, from line 215 on: the byte becomes another one sooner or later */
	for (unsigned k = 0; k < 40; k++) {
		chip_byte_t at = { 0x3730, 0 };
		uint32_t from, got;

		begin_program(slowly, sizeof(slowly));
		bus_write(0x3722, (uint8_t)(1 + 6 * k));
		bus_write(0x3723, 1);
		bus_write(0x3724, 1);
		while (sn.v != 215)
			cycle(6);
		bus_write(0x2200, 0);
		sn.frame_done = 0;
		keep(before);
		got = chip->silent(&at, 1, 20000);
		memcpy(&sn, before, sizeof(sn));
		chip->loaded();
		for (from = sn.clock; !chip->read(at.a) && sn.clock - from < 20000; )
			cycle(2);
		is("not silent any more when it has changed", sn.clock - from >= got && sn.clock - from < got + 48, 1);
	}
	/* where the tables lead: channel 2 is in line 20 and has 5 lines of its entry before it; from 0200 on, or 1FD0 */
	for (unsigned k = 0; k < 13; k++) {
		static const struct { const char *what; int further; uint8_t param, lines, more[26]; uint16_t from; } t[] = {
			{ "not further: a later entry from 3700", 0, 0x40, 5, { 100, 0, 2, 50, 0, 0x37 }, 0x200 },
			{ "further: one from 3700 below the picture", 1, 0x40, 5, { 127, 0, 2, 100, 0, 2, 5, 0, 0x37 }, 0x200 },
			{ "further: one behind the end of the table", 1, 0x40, 5, { 100, 0, 2, 0, 0, 0x37, 5, 0, 0x37 }, 0x200 },
			{ "not further: this entry goes on in 2000", 0, 0x40, 0xe4, { 0 }, 0x1fd0 },
			{ "further: this one takes nothing more", 1, 0x40, 100, { 0 }, 0x1fd0 },
			{ "not further: a later one goes on in 2000", 0, 0x40, 5, { 0xe4, 0xd0, 0x1f }, 0x200 },
			{ "further: a later one takes one byte", 1, 0x40, 5, { 100, 0xd0, 0x1f }, 0x200 },
			{ "not further: a table that goes on in 2000", 0, 0, 5, { 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0, 2, 0 }, 0 },
			{ "further: one that is over before", 1, 0, 5, { 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1, 0 }, 0 },
			{ "further: one that has the whole picture in it", 1, 0, 5, { 100, 1, 100, 1, 100, 1, 2, 1, 2, 1, 2, 1, 2, 1, 2, 1 }, 0 },
			{ "not further: a counter of 0 is 128 lines", 0, 0, 0, { 0 }, 0 },
			{ "not further: an indirect table that goes on in 2000", 0, 0x40, 5, { 5, 0, 2, 5, 0, 2, 5, 0, 2, 5, 0, 2, 5, 0, 2, 5 }, 0 },
			{ "not further: four bytes in each entry", 0, 4, 5, { 5, 1, 1, 1, 1, 5, 1, 1, 1, 1, 5, 1, 1, 1, 0, 5 }, 0 },
		};
		chip_byte_t at = { 0x3730, 0 };
		uint32_t until;
		dma_t *d = &sn.dma[2];

		begin_program(slowly, sizeof(slowly));
		bus_write(0x3723, 200);
		bus_write(0x2200, 0);
		while (sn.v != 20)
			cycle(6);
		d->param = t[k].param;
		d->port = 0x26;
		d->bank = t[k].from ? 0x7e : 0;
		d->table = t[k].from ? 0x1000 : 0x1ff0;
		d->ibank = 0;
		d->count = t[k].from;
		d->lines = t[k].lines;
		d->transfer = t[k].lines >> 7;
		sn.hdma_over = 0;
		memset(sn.wram + 0x1000, 0, 0x1000);
		memcpy(sn.wram + d->table, t[k].more, t[k].from ? 26 : 16);
		sn.hdmaen = 4;
		sn.frame_done = 0;
		until = sn.clock + 3000;
		keep(before);
		chip->run(until);
		memcpy(once, sn.chip, CHIP_MOST);
		memcpy(&sn, before, sizeof(sn));
		chip->loaded();
		is("nothing changes for 3000 clocks", chip->silent(&at, 1, 3000), 3000);
		chip->run(sn.clock);
		is(t[k].what, memcmp(once, sn.chip, CHIP_MOST) != 0, t[k].further);
		sn.hdmaen = 0;
	}
	/* it has gone ahead for two bytes, and then the program asks for one of them, or for both the other way round */
	for (unsigned k = 0; k < 6; k++) {
		static const struct { const char *what; unsigned n; int may; chip_byte_t these[2]; } t[] = {
			{ "ahead for the same", 2, 1, { { 0x3730, 0 }, { 0x3731, 0x55 } } },
			{ "ahead for the same the other way round", 2, 1, { { 0x3731, 0x55 }, { 0x3730, 0 } } },
			{ "ahead for the second of them", 1, 1, { { 0x3731, 0x55 } } },
			{ "ahead, but not for another byte", 1, 0, { { 0x3732, 0 } } },
			{ "ahead, but not for another byte beside it", 2, 0, { { 0x3730, 0 }, { 0x3732, 0 } } },
			{ "ahead, but it has found something else", 1, 0, { { 0x3731, 0x54 } } },
		};

		begin_program(slowly, sizeof(slowly));
		bus_write(0x3731, 0x55);
		bus_write(0x3732, 0);
		bus_write(0x3723, 200);
		bus_write(0x2200, 0);
		while (sn.v != 20)
			cycle(6);
		sn.frame_done = 0;
		is("two bytes that stay", chip->silent(t[0].these, 2, 3000), 3000);
		is(t[k].what, chip->silent(t[k].these, t[k].n, 2000) >= 2000, t[k].may);
	}
	begin();
	cw8(0x2230, 0xb0);
	bus_write(0x2231, 0);
	w16(0x2232, 0);
	bus_write(0x2234, 0);
	w16(0x2235, 0x100);
	is("no wait while tiles are made", chip->silent(&(chip_byte_t){ 0x400000, 0 }, 1, 1000), 0);
}
/* fits(): one wrong field each time.  The state is searched for the registers */
static void test_fields(void)
{
	static uint8_t s[CHIP_MOST];
	unsigned at = 0, i;

	begin();
	for (i = 0; i < 16; i++)
		cw8(0x2240 + i, 0xa0 + i);
	bus_read(0x2300);
	while (at < CHIP_MOST - 16 && !(sn.chip[at] == 0xa0 && sn.chip[at + 1] == 0xa1 && sn.chip[at + 15] == 0xaf))
		at++;
	at -= 0x40;			/* reg */
	memcpy(s, sn.chip, sizeof(s));
	is("a right state", chip->fits(s), 1);
	s[at + 0x60 + 5] = 16;
	is("a line of a tile that there is not", chip->fits(s), 0);
	memcpy(s, sn.chip, sizeof(s));
	s[at - 4 + 3] = 0x40;
	is("a DMA without an end", chip->fits(s), 0);
	memcpy(s, sn.chip, sizeof(s));
	s[at - 12 + 3] = 0x40;
	is("a step without an end", chip->fits(s), 0);
}
/* the reset button of the console */
static void test_reset_button(void)
{
	begin();
	bus_write(0x2226, 0x80);
	bus_write(0x2222, 0);
	bus_write(0x3020, 0);
	bus_write(0x3456, 0x78);
	bus_write(0x2200, 0x20);
	w16(0x2203, 0x8380);
	bus_write(0x2200, 0);
	wait_for(10000);
	snes_reset();
	{
		unsigned was = bus_read(0x3020);

		wait_for(20000);
		is("the reset button stops the chip", bus_read(0x3020), was);
		is("the reset button leaves the internal memory", bus_read(0x3456), 0x78);
		is("the reset button: 2222", bus_read(0xe10100), 0x42);
		bus_write(0x401000, 9);
		is("the reset button: 2226", bus_read(0x401000), 0);
	}
}
/* the first mode; pixels and protection at the edges */
static void test_pixels_more(void)
{
	static const uint8_t e[] = { 0x18, 0xfb, 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xa9, 0x00, 0x2a, 0x8d, 0x10, 0x07, 0x80, 0xfe };

	begin_program(e, sizeof(e));
	bus_write(0x2200, 0);
	wait_for(2000);
	is("it begins as a 6502", bus_read(0x3710), 1);
	begin();
	bus_write(0x2226, 0x80);
	bus_write(0x410100, 0xe4);
	is("pixels behind the first 64 KiB", c8(0x620200) | c8(0x620201) << 4, 0xe4);
	cw8(0x2227, 0x80);
	cw8(0x620200, 9);
	is("pixels behind the first 64 KiB: written", bus_read(0x410100), 0xe9);
	bus_write(0x410100, 0xe4);
	cw8(0x2227, 0);
	cw8(0x620200, 9);
	is("a protected pixel", bus_read(0x410100), 0xe4);
	bus_write(0x2228, 0);
	cw8(0x2227, 0);
	bus_write(0x400010, 0x55);
	cw8(0x440010, 0x66);
	is("protected in a mirror", bus_read(0x400010), 0x55);
	bus_write(0x400900, 0x55);
	bus_write(0x2228, 9);
	cw8(0x400900, 0x66);
	is("2228 = 9: 128 KiB", bus_read(0x400900), 0x55);
	cw8(0x2227, 0x80);
	cw8(0x2225, 0x80);
	cw8(0x223f, 0);
	bus_write(0x400000, 0);
	cw8(0x6001, 7);
	is("a pixel at 6000 with 4 bits: written", bus_read(0x400000), 0x70);
}
/* 220C and 220E, one without the other, and without a look at the chip before */
static void test_one_vector(void)
{
	static const uint8_t set[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xa9, 0x10, 0x8d, 0x09, 0x22, 0xa9, 0x02, 0x8d, 0x0c, 0x22, 0xa9, 0x60, 0x8d, 0x0d, 0x22, 0x80, 0xfe };
	ref_t *c = &sn.cpu;

	for (int k = 0; k < 4; k++) {
		begin();
		sn.wram[0x100] = 0xea;
		cw16(0x220e, 0x7001);
		cw16(0x220c, 0x6002);
		cw8(0x2209, (k & 1 ? 0x40 : 0x10) | 0x80);
		bus_write(0x2201, k < 2 ? 0x80 : 0);
		wait_for(1200);
		c->e = 0; c->p = 0x30; c->pb = 0x7e; c->pc = 0x100;
		if (k >= 2)
			sn.nmi_edge = 1;
		one();
		is("only one of the two vectors is replaced", c->pc, k < 2 ? (k & 1 ? 0x7001 : 0x9222) : (k & 1 ? 0x9111 : 0x6002));
		c->p = 0x34; c->pb = 0;
	}
	begin_program(set, sizeof(set));
	sn.wram[0x100] = 0xea;
	bus_write(0x2200, 0);
	wait_for(3000);
	c->e = 0; c->p = 0x30; c->pb = 0x7e; c->pc = 0x100;
	sn.nmi_edge = 1;
	one();
	is("a vector that the chip has just named", c->pc, 0x6002);
	c->p = 0x34; c->pb = 0;
}
/* a reset while an interrupt was found and not yet taken: the new program, with I set, never sees it */
static void test_reset_forgets(void)
{
	/* 222a, 0719 = 0, 220a = 90; 1: sei, wait for 0719, 0719 = 0, as long as 0716 says; cli, lda abs, 1 */
	static const uint8_t code[] = {
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x19, 0x07, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0x78, 0xad, 0x19, 0x07, 0xf0, 0xfb,
		0x9c, 0x19, 0x07, 0xae, 0x16, 0x07, 0xca, 0xd0, 0xfd, 0x58, 0xad, 0x20, 0x07, 0x80, 0xeb
	};
	static const uint8_t next[] = { 0xee, 0x20, 0x07, 0x80, 0xfb };		/* inc 0720, for ever; it never allows one */
	unsigned came = 0, nmi = 0, ran = 0;

	for (unsigned k = 0; k < 400; k++) {
		if (k == 0) {
			begin_program(code, sizeof(code));
			memcpy(rom + 0x500, next, sizeof(next));
		}
		bus_write(0x2200, 0x20);
		w16(0x2203, 0x8400);
		bus_write(0x2200, 0);
		wait_for(2000);
		while (sn.clock & 511)
			cycle(2);
		bus_write(0x3716, (uint8_t)(1 + k % 50));
		bus_write(0x2200, 0x80);
		bus_write(0x3719, 1);
		wait_for(150 + k / 50 * 38);
		if (k & 1)
			bus_write(0x2200, 0x10);
		bus_write(0x2200, 0x20);
		w16(0x2203, 0x8500);
		bus_write(0x3710, 0);
		bus_write(0x3711, 0);
		bus_write(0x3720, 0);
		bus_write(0x2200, 0);
		wait_for(2000);
		came += bus_read(0x3710);
		nmi += bus_read(0x3711);
		ran += bus_read(0x3720) != 0;
	}
	is("after a reset: interrupts that nobody allowed", came, 0);
	is("after a reset: an NMI from before", nmi, 0);
	is("after a reset: the new program runs", ran, 400);
}
/* RTI gives the flags back before its last cycle: if the interrupt is still there, it comes again at once.  And an NMI that
 * comes together with an interrupt goes first, and is not interrupted itself */
static void test_again_at_once(void)
{
	/* 222a, 0714, 0720 = 0, 220a = 80, cli; 1: inc 0720, 1 */
	static const uint8_t code[] = {
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x9c, 0x14, 0x07, 0x9c, 0x20, 0x07, 0xa9, 0x80, 0x8d, 0x0a, 0x22, 0x58, 0xee, 0x20, 0x07, 0x80, 0xfb
	};
	/* one more in 0714; at the 100th time 0721 = 0720 and the flag is taken back */
	static const uint8_t handler[] = {
		0x48, 0xee, 0x14, 0x07, 0xad, 0x14, 0x07, 0xc9, 0x64, 0xd0, 0x0b, 0xad, 0x20, 0x07, 0x8d, 0x21, 0x07, 0xa9, 0x80, 0x8d, 0x0b, 0x22,
		0x68, 0x40
	};
	/* 222a = ff, 220a = 80, sei; wait for 0719; lda #90, cli, sta 220a, forever */
	static const uint8_t both[] = {
		0xa9, 0xff, 0x8d, 0x2a, 0x22, 0xa9, 0x80, 0x8d, 0x0a, 0x22, 0x78, 0xad, 0x19, 0x07, 0xf0, 0xfb, 0xa9, 0x90, 0x58, 0x8d, 0x0a, 0x22,
		0x80, 0xfe
	};
	/* 222a = ff, sei, 220a = 90; inc 0720, for ever */
	static const uint8_t shut[] = { 0xa9, 0xff, 0x8d, 0x2a, 0x22, 0x78, 0xa9, 0x90, 0x8d, 0x0a, 0x22, 0xee, 0x20, 0x07, 0x80, 0xfb };
	/* the NMI: some nops, 0714 = 0710, one more in 0711, 220b = 10 */
	static const uint8_t first[] = { 0xea, 0xea, 0xea, 0xad, 0x10, 0x07, 0x8d, 0x14, 0x07, 0xee, 0x11, 0x07, 0xa9, 0x10, 0x8d, 0x0b, 0x22, 0x40 };

	begin_program(code, sizeof(code));
	memcpy(rom + 0x500, handler, sizeof(handler));
	w16(0x2207, 0x8500);
	bus_write(0x2200, 0);
	bus_write(0x2200, 0x80);
	wait_for(20000);
	is("the interrupt came 100 times", bus_read(0x3714), 100);
	is("and nothing else was done between", bus_read(0x3721), 1);
	begin_program(both, sizeof(both));
	memcpy(rom + 0x500, first, sizeof(first));
	w16(0x2205, 0x8500);
	for (unsigned a = 0x3710; a < 0x371a; a++)
		bus_write(a, 0);
	bus_write(0x3714, 0xff);
	bus_write(0x2200, 0);
	bus_write(0x2200, 0x90);
	wait_for(2000);
	bus_write(0x3719, 1);
	wait_for(3000);
	is("NMI and interrupt at once: the NMI came", bus_read(0x3711), 1);
	is("and was not interrupted", bus_read(0x3714), 0);
	is("then the interrupt came", bus_read(0x3710), 1);
	/* the NMI breaks into a program that allows no interrupt, and returns there: none comes */
	begin_program(shut, sizeof(shut));
	bus_write(0x3710, 0);
	bus_write(0x3711, 0);
	bus_write(0x3720, 0);
	bus_write(0x2200, 0);
	bus_write(0x2200, 0x90);
	wait_for(3000);
	is("a program without interrupts: the NMI", bus_read(0x3711), 1);
	is("a program without interrupts: none after its RTI", bus_read(0x3710), 0);
	is("a program without interrupts: it goes on", bus_read(0x3720) != 0, 1);
}

int main(void)
{
	test_rom();
	test_iram();
	test_bwram();
	test_nobody();
	test_flags();
	test_irq();
	test_last_look();
	test_vectors();
	test_reset();
	test_speed();
	test_math();
	test_bits();
	test_timer();
	test_timer_late();
	test_periods();
	test_dma();
	test_tiles();
	test_reserved();
	test_foreign();
	test_often();
	test_pieces();
	test_silent();
	test_line();
	test_answer();
	test_empty();
	test_sides();
	test_flags_stay();
	test_math_more();
	test_bits_again();
	test_counters();
	test_linear();
	test_dma_time();
	test_large_picture();
	test_clock_round();
	test_8_megabytes();
	test_pieces_more();
	test_not_further();
	test_fields();
	test_reset_button();
	test_pixels_more();
	test_one_vector();
	test_reset_forgets();
	test_again_at_once();
	test_timer_alone();
	test_speed_more();
	test_no_bwram();
	test_state_with_an_nmi();
	printf("SA-1: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
