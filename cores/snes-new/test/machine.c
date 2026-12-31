/* SPDX-License-Identifier: MIT
 *
 * test/machine.c: does the machine do what the descriptions say?  Each check names what it is about;
 * the numbers are those of Fullsnes and of the pages "Timing" and "DMA and HDMA" of the Super Famicom
 * Development Wiki, not what the program happened to give.
 */
#include <stdio.h>
#include <stdlib.h>
#include "../machine.c"

static uint8_t rom[0x180000];
static int bad, checks;
static uint8_t seen_v[1024];		/* what HDMA wrote to 2126 in each line */
static int seen_n[1024];

static void is(const char *what, long got, long want)
{
	checks++;
	if (got != want) {
		bad++;
		printf("  WRONG %s: %ld (%lx), should be %ld (%lx)\n", what, got, got, want, want);
	}
}
static unsigned battery = 3;			/* 1024 << battery bytes */
static void begin(unsigned mode, uint32_t size)
{
	uint32_t h = mode ? 0xffc0 : 0x7fc0;

	memset(rom, 0xea, sizeof(rom));		/* NOP */
	for (uint32_t i = 0; i < sizeof(rom); i += 0x8000)
		rom[i + 0x100] = (uint8_t)(i >> 15);
	memset(rom + h, ' ', 21);
	rom[h + 0x15] = (uint8_t)(0x20 | mode);
	rom[h + 0x16] = 2;
	rom[h + 0x17] = 9;
	rom[h + 0x18] = (uint8_t)battery;
	rom[h + 0x19] = 1;
	rom[h + 0x3c] = 0;
	rom[h + 0x3d] = 0x80;
	rom[mode ? 0x8000 : 0] = 0x78;
	if (cart_load(rom, size)) {
		printf("cart_load: no\n");
		exit(1);
	}
	snes_power();
}
static void to(int v, int h)		/* the processor waits until there */
{
	do {
		if (bus_wanted())
			others(6);
		cycle(6);
	} while (sn.v != v || sn.h < h);
}
static void w16(uint32_t a, unsigned v)
{
	bus_write(a, (uint8_t)v);
	bus_write(a + 1, (uint8_t)(v >> 8));
}

static void test_map(void)
{
	begin(0, 0x180000);		/* 12 Mbit: 8 and 4, and the 4 twice */
	is("LoROM bank 05", bus_read(0x058100), 5);
	is("LoROM bank 85", bus_read(0x858100), 5);
	is("LoROM 40-7D, lower half: ROM again", bus_read(0x450100), 5);
	is("LoROM 1.5 MB: bank 2F", bus_read(0x2f8100), 0x2f);
	is("LoROM 1.5 MB: bank 30 is 20 again", bus_read(0x308100), 0x20);
	bus_write(0x7e1234, 0x5a);
	is("the first 8 KiB of WRAM in bank 80", bus_read(0x801234), 0x5a);
	bus_write(0x700123, 0x77);
	is("LoROM battery memory, every 8 KiB again", bus_read(0xf02123), 0x77);
	begin(1, 0x100000);
	is("HiROM bank C3", bus_read(0xc38100), 7);
	is("HiROM bank 03, upper half", bus_read(0x038100), 7);
	is("HiROM bank 43", bus_read(0x430100), 6);
	bus_write(0x206123, 0x78);
	is("HiROM battery memory", bus_read(0xa06123), 0x78);
	cart.map = EXHIROM;			/* SHVC-LJ3M-01: all of 80-BF, and nothing below */
	snes_map();
	bus_write(0x806124, 0x79);
	is("ExHiROM battery memory", sn.sram[0x124], 0x79);
	is("every 8 KiB again", bus_read(0x916124), 0x79);
	bus_read(0x7e1234);
	is("and nobody in 00-3F", bus_read(0x306124), sn.wram[0x1234]);
	for (battery = 1; battery < 3; battery++) {	/* some games look for this repetition, as a copy has more memory */
		begin(1, 0x100000);
		bus_write(0x306001 + (1024u << battery), 0x5b);
		is("HiROM battery memory of 2 or 4 KiB, written behind its end", bus_read(0x306001), 0x5b);
		bus_write(0x307ffe, 0x5c);
		is("the last byte but one", sn.sram[(1024u << battery) - 2], 0x5c);
		bus_write(0x7e0040, 0x5d);		/* by DMA, too */
		sn.dma[0].param = 0x80;
		sn.dma[0].port = 0x80;
		sn.dma[0].a = 0x7002;
		sn.dma[0].bank = 0x30;
		sn.dma[0].count = 1;
		w16(0x2181, 0x40);
		bus_write(0x2183, 0);
		bus_write(0x420b, 1);
		for (int i = 0; i < 40; i++)
			step();
		is("and by DMA", bus_read(0x306002), 0x5d);
		begin(0, 0x100000);
		bus_write(0x700001 + (1024u << battery), 0x5e);
		is("LoROM battery memory of 2 or 4 KiB", bus_read(0x700001), 0x5e);
	}
	battery = 3;
}
static long cost(uint32_t a)
{
	uint32_t t = sn.clock;

	bus_read(a);
	return (long)(sn.clock - t);
}
static void test_speed(void)
{
	begin(0, 0x100000);
	to(0, 20);
	is("clocks: ROM", cost(0x008000), 8);
	is("clocks: WRAM", cost(0x000000), 8);
	is("clocks: 21xx", cost(0x002144), 6);
	is("clocks: 4016", cost(0x004016), 12);
	is("clocks: 42xx", cost(0x004212), 6);
	is("clocks: 6000", cost(0x006000), 8);
	is("clocks: bank 80, slow", cost(0x808000), 8);
	bus_write(0x420d, 1);
	is("clocks: bank 80, fast", cost(0x808000), 6);
	is("clocks: bank 00 stays slow", cost(0x008000), 8);
	is("clocks: WRAM stays slow", cost(0x7e0000), 8);
}
static void test_frame(void)
{
	uint32_t t;

	begin(0, 0x100000);
	to(0, 0);
	to(1, 0);
	t = sn.clock - (uint32_t)sn.h;
	is("a line has 1364 clocks", (to(2, 0), (long)(sn.clock - (uint32_t)sn.h - t)), 1364);
	to(224, 0);
	t = sn.clock - (uint32_t)sn.h;
	is("no blank in line 224", bus_read(0x4212) >> 7, 0);
	to(225, 0);
	is("blank from line 225", bus_read(0x4212) >> 7, 1);
	to(0, 0);
	to(224, 0);
	is("a picture has 262 lines", (long)(sn.clock - (uint32_t)sn.h - t), 262 * 1364);
	t = sn.clock - (uint32_t)sn.h;
	to(0, 0);
	to(224, 0);
	is("every other one is 4 clocks shorter", (long)(sn.clock - (uint32_t)sn.h - t), 262 * 1364 - 4);
	to(100, 1000);
	is("no H blank at 1000", bus_read(0x4212) >> 6 & 1, 0);
	to(100, 1096);
	is("H blank from dot 274", bus_read(0x4212) >> 6 & 1, 1);
	bus_write(0x2133, 4);
	to(239, 0);
	is("239 lines: no blank in line 239", bus_read(0x4212) >> 7, 0);
	to(240, 0);
	is("239 lines: blank from line 240", bus_read(0x4212) >> 7, 1);
}
static void test_nmi(void)
{
	begin(0, 0x100000);
	to(225, 10);
	is("the flag comes without permission", bus_read(0x4210) >> 7, 1);
	is("reading takes it away", bus_read(0x4210) >> 7, 0);
	is("no interrupt without permission", sn.nmi_edge, 0);
	to(0, 0);
	to(225, 10);
	bus_write(0x4200, 0x80);
	is("permission while the flag is up", sn.nmi_edge, 1);
	sn.nmi_edge = 0;
	bus_write(0x4200, 0x00);
	bus_write(0x4200, 0x80);
	is("once more, because nobody read 4210", sn.nmi_edge, 1);
	sn.nmi_edge = 0;
	to(0, 10);
	is("the flag goes with the blank", sn.nmi_flag, 0);
	to(224, 1300);
	is("not before line 225", sn.nmi_edge, 0);
	to(225, 10);
	is("line 225", sn.nmi_edge, 1);
}
static void test_irq(void)
{
	int h;

	begin(0, 0x100000);
	w16(0x4207, 100);
	w16(0x4209, 50);
	bus_write(0x4200, 0x30);
	to(0, 0);
	while (!sn.irq_flag)
		cycle(2);
	is("H and V: line", sn.v, 50);
	is("H and V: 14 + 4 * H clocks", sn.h, 414);
	is("4211 shows it", bus_read(0x4211) >> 7, 1);
	is("and forgets it", bus_read(0x4211) >> 7, 0);
	bus_write(0x4200, 0x20);
	to(49, 1300);
	is("V: not yet", sn.irq_flag, 0);
	while (!sn.irq_flag)
		cycle(2);
	is("V: line", sn.v, 50);
	is("V: 10 clocks", sn.h, 10);
	bus_write(0x4200, 0x00);
	is("switching off acknowledges", sn.irq_flag, 0);
	w16(0x4207, 339);
	bus_write(0x4200, 0x30);
	while (!sn.irq_flag)
		cycle(2);
	is("H 339: the next line", sn.v, 51);
	is("H 339: clock", sn.h, 14 + 4 * 339 - 1364);
	bus_read(0x4211);
	for (int i = 340; i < 512; i += i == 340 ? 1 : i == 341 ? 58 : 111) {	/* 340, 341, 399, 510 */
		w16(0x4207, i);
		h = 0;
		for (int k = 0; k < 2 * 262 * 1364 / 8; k++) {
			cycle(8);
			h |= sn.irq_flag;
		}
		is("above it never", h, 0);
	}
	w16(0x4207, 100);
	bus_write(0x4200, 0x00);
	to(55, 0);
	bus_write(0x4200, 0x10);
	to(60, 0);
	sn.irq_flag = 0;
	while (!sn.irq_flag)
		cycle(2);
	h = sn.v;
	sn.irq_flag = 0;
	to(h + 1, 0);
	while (!sn.irq_flag)
		cycle(2);
	is("H: the next line again", sn.v, h + 1);
	/* an interrupt that is not allowed only ends the waiting of WAI */
	sn.cpu.p |= FI;
	sn.cpu.waiting = 1;
	step();
	is("WAI ends without permission", sn.cpu.waiting, 0);
	is("and goes on with the next instruction", sn.cpu.p & FI, FI);
}
static void test_math(void)
{
	begin(0, 0x100000);
	bus_write(0x4202, 200);
	bus_write(0x4203, 123);
	for (int i = 0; i < 7; i++)
		bus_idle();
	bus_idle();
	is("200 * 123 after 8 cycles", sn.product, 200 * 123);
	is("4203 is in 4214 then", bus_read(0x4214) | bus_read(0x4215) << 8, 123);
	w16(0x4204, 54321);
	bus_write(0x4206, 100);
	for (int i = 0; i < 16; i++)
		bus_idle();
	is("54321 / 100 after 16 cycles", bus_read(0x4214) | bus_read(0x4215) << 8, 543);
	is("and the rest", bus_read(0x4216) | bus_read(0x4217) << 8, 21);
	bus_write(0x4206, 0);
	for (int i = 0; i < 16; i++)
		bus_idle();
	is("by zero: FFFF", bus_read(0x4214) | bus_read(0x4215) << 8, 0xffff);
	is("by zero: the rest is the number", bus_read(0x4216) | bus_read(0x4217) << 8, 54321);
	bus_write(0x211b, 0x34);
	bus_write(0x211b, 0xf2);
	bus_write(0x211c, 0x85);
	is("the picture chip's multiplication, signed", (bus_read(0x2134) | bus_read(0x2135) << 8 | bus_read(0x2136) << 16),
	   (-(0x10000 - 0xf234) * -(0x100 - 0x85)) & 0xffffff);
}
static void test_dma(void)
{
	static const int want[4] = { 48, 48, 48, 54 };

	/* the example of the page "Timing": STA $420B, a cycle of 6 clocks, three bytes.  How long it takes depends on how many
	 * clocks are missing to the next multiple of 8: 2, 4, 6 or 8 */
	for (int k = 0; k < 4; k++) {
		uint32_t t;

		begin(0, 0x100000);
		to(10, 100);
		bus_write(0x4300, 8);
		bus_write(0x4301, 0x80);
		w16(0x4302, 0x8000);
		bus_write(0x4304, 0);
		w16(0x4305, 3);
		while ((sn.clock + 6 + 2 + 2 * (unsigned)k) % 8)	/* the write takes 6 */
			pass(2);
		bus_write(0x420b, 1);
		t = sn.clock;
		others(6);
		is("DMA: 3 bytes, clocks", (long)(sn.clock - t), want[k]);
		is("DMA: 3 bytes, all gone", sn.dma[0].count, 0);
		is("DMA: the address stays when fixed", sn.dma[0].a, 0x8000);
	}
	begin(0, 0x100000);
	for (int i = 0; i < 16; i++)
		sn.wram[0x100 + i] = (uint8_t)(0xa0 + i);
	bus_write(0x2115, 0x80);
	w16(0x2116, 0x1000);
	bus_write(0x4310, 1);
	bus_write(0x4311, 0x18);
	w16(0x4312, 0x0100);
	bus_write(0x4314, 0x7e);
	w16(0x4315, 5);
	bus_write(0x420b, 2);
	is("DMA does not come in the middle of an instruction", (bus_idle(), sn.dma[1].count), 5);
	others(6);
	is("DMA mode 1 to VRAM", sn.vram[0x2000] | sn.vram[0x2001] << 8, 0xa1a0);
	is("DMA mode 1, second word", sn.vram[0x2002] | sn.vram[0x2003] << 8, 0xa3a2);
	is("DMA mode 1, five bytes end in the middle", sn.vram[0x2004], 0xa4);
	is("DMA: the address behind", sn.dma[1].a, 0x105);
	/* from VRAM to WRAM, downwards */
	w16(0x2116, 0x1000);
	bus_write(0x4310, 0x91);
	bus_write(0x4311, 0x39);
	w16(0x4312, 0x0203);
	w16(0x4315, 4);
	bus_write(0x420b, 2);
	others(6);
	is("DMA backwards: the first word comes twice", sn.wram[0x203] << 8 | sn.wram[0x202], 0xa0a1);
	is("DMA backwards: once more", sn.wram[0x201] << 8 | sn.wram[0x200], 0xa0a1);
	/* WRAM to WRAM is not possible */
	sn.wram[0x3000] = 0x11;
	w16(0x2181, 0x3000);
	bus_write(0x4310, 0);
	bus_write(0x4311, 0x80);
	w16(0x4312, 0x0100);
	w16(0x4315, 1);
	bus_write(0x420b, 2);
	others(6);
	is("DMA from WRAM to WRAM writes nothing", sn.wram[0x3000], 0x11);
}
/* the place in a line where HDMA begins means nothing to a DMA when no channel has HDMA, or all are over */
static void test_dma_there(void)
{
	uint32_t t, took[4], at = 0;

	for (int k = 0; k < 4; k++) {
		begin(0, 0x80000);
		sn.dma[0].param = 0x08;
		sn.dma[0].port = 0x18;
		sn.dma[0].a = 0x8000;
		sn.dma[0].count = 3;
		to(19, 0);
		if (k > 1) {
			bus_write(0x420c, 2);
			sn.hdma_over = 2;
		}
		if (!(k & 1)) {
			to(20, H_HDMA - 40);
			while (sn.h < H_HDMA - 4)
				pass(2);
			at = sn.clock & 7;
		} else {
			to(20, 700);
			while ((sn.clock & 7) != at)
				pass(2);
		}
		t = sn.clock;
		bus_write(0x420b, 1);		/* the place is passed in this cycle, or is far away */
		others(6);
		took[k] = sn.clock - t;
	}
	is("DMA: where HDMA would begin, clocks", (long)took[0], (long)took[1]);
	is("DMA: where HDMA would begin if it were not over, clocks", (long)took[2], (long)took[3]);
}
static void test_lines_below(void)
{
	begin(0, 0x80000);
	bus_write(0x2133, 4);
	to(230, 200);
	bus_write(0x2133, 0);			/* too late for the end at line 225 */
	to(245, 200);
	is("the last line that is drawn", sn.mosaic_from, 239);
}

/* what register 26 holds in each line; it is set to 0 before each line's HDMA */
static void watch(void)
{
	to(0, 0);
	memset(seen_n, 0, sizeof(seen_n));
	for (int v = 0; v < 225; v++) {
		to(v, 1000);
		sn.reg[0x26] = 0;
		to(v, 1340);
		seen_v[v] = sn.reg[0x26];
		seen_n[v] = sn.reg[0x26] != 0;
	}
}
static void test_hdma(void)
{
	static const uint8_t table[] = { 3, 0x11, 0x82, 0x22, 0x33, 1, 0x44, 0, 0x55 };
	static const uint8_t indirect[] = { 0x83, 0x00, 0x05, 2, 0x10, 0x05, 0 };
	static const uint8_t want[8] = { 0x11, 0, 0, 0x22, 0x33, 0x44, 0, 0 };
	static const uint8_t want_i[8] = { 0x61, 0x62, 0x63, 0x71, 0, 0, 0, 0 };
	uint32_t t, t0, was;

	begin(0, 0x100000);
	memcpy(sn.wram + 0x400, table, sizeof(table));
	bus_write(0x4320, 0);
	bus_write(0x4321, 0x26);
	w16(0x4322, 0x0400);
	bus_write(0x4324, 0x7e);
	to(230, 0);
	bus_write(0x420c, 4);
	watch();
	for (int i = 0; i < 8; i++)
		is("HDMA direct: line", seen_v[i], want[i]);
	for (int i = 8; i < 225; i++)
		is("HDMA direct: over", seen_n[i], 0);
	is("HDMA: the start of the table stays", sn.dma[2].a, 0x400);
	is("HDMA: how far it read", sn.dma[2].table, 0x408);

	memcpy(sn.wram + 0x400, indirect, sizeof(indirect));
	for (int i = 0; i < 16; i++) {
		sn.wram[0x500 + i] = (uint8_t)(0x61 + i);
		sn.wram[0x510 + i] = (uint8_t)(0x71 + i);
	}
	bus_write(0x4320, 0x40);
	bus_write(0x4327, 0x7e);
	to(230, 0);
	watch();
	for (int i = 0; i < 8; i++)
		is("HDMA indirect: line", seen_v[i], want_i[i]);
	is("HDMA indirect: the last channel reads one byte less at the end", sn.dma[2].table, 0x408);

	/* a table that would go on for 254 lines: nothing comes after the last line of the picture */
	sn.wram[0x400] = 0xff;
	memset(sn.wram + 0x401, 0x5a, 127);
	sn.wram[0x480] = 0xff;
	memset(sn.wram + 0x481, 0x5b, 128);
	bus_write(0x4320, 0);
	to(230, 0);
	watch();
	is("HDMA: line 126", seen_v[126], 0x5a);
	is("HDMA: line 127", seen_v[127], 0x5b);
	is("HDMA: line 224", seen_v[224], 0x5b);
	sn.reg[0x26] = 0;
	to(261, 1300);
	is("HDMA: nothing in the blank", sn.reg[0x26], 0);
	is("HDMA: 225 lines were read", sn.dma[2].table, 0x400 + 225 + 2);

	/* how long the processor waits: about 18 clocks, 8 for the channel, 8 for the byte */
	to(230, 0);
	sn.wram[0x400] = 0xff;
	bus_write(0x4320, 0);
	to(1, 1000);
	while (sn.h < H_HDMA)
		bus_idle();
	t0 = sn.clock;
	others(6);
	t = sn.clock - t0;
	checks++;
	if (t < 28 || t > 42) {
		bad++;
		printf("  WRONG HDMA of one byte takes %u clocks\n", t);
	}
	/* HDMA takes a channel away from DMA */
	to(230, 0);
	bus_write(0x420c, 0);
	to(20, 0);
	bus_write(0x4330, 8);
	bus_write(0x4331, 0x22);
	w16(0x4332, 0x8000);
	w16(0x4335, 1000);
	bus_write(0x420b, 8);
	others(6);
	is("DMA over several lines", sn.dma[3].count, 0);
	is("DMA of 1000 bytes: 6 lines later", sn.v, 26);
	/* and in each of these lines HDMA of another channel comes in between */
	bus_write(0x2100, 0x80);
	bus_write(0x2115, 0);
	for (int i = 0; i < 127; i++)
		sn.wram[0x401 + i] = (uint8_t)(i + 1);
	bus_write(0x4321, 0x18);
	to(230, 0);
	bus_write(0x420c, 4);
	to(20, 0);
	w16(0x2116, 0x2000);
	was = sn.dma[2].table;
	w16(0x4335, 1000);
	bus_write(0x420b, 8);
	others(6);
	is("HDMA goes on while DMA is on: lines", sn.dma[2].table - was, sn.v - 20);
	is("DMA of 1000 bytes with HDMA: 6 lines later", sn.v, 26);
	for (int i = 0; i < 6; i++)
		is("HDMA goes on while DMA is on: a byte for each line", sn.vram[0x4000 + 2 * i], was - 0x400 + i);
}
static void test_ports(void)
{
	begin(0, 0x100000);
	bus_write(0x2115, 0);
	w16(0x2116, 0x0123);
	bus_write(0x2118, 0x42);
	is("2115 = 0: a step after the low byte", sn.vram_addr, 0x124);
	bus_write(0x2115, 0x84);
	w16(0x2116, 0x00e1);	/* YYY = 7, xxxxx = 1: goes to xxxxxYYY = 0f */
	w16(0x2118, 0xbeef);
	is("translation of 8 bits", sn.vram[0x1e] | sn.vram[0x1f] << 8, 0xbeef);
	bus_write(0x2115, 0x80);
	sn.vram[0x40] = 1; sn.vram[0x42] = 2; sn.vram[0x44] = 3;
	w16(0x2116, 0x20);
	is("VRAM: read", bus_read(0x2139), 1);
	bus_read(0x213a);
	is("VRAM: the first word twice", bus_read(0x2139), 1);
	bus_read(0x213a);
	is("VRAM: then the next", bus_read(0x2139), 2);
	bus_write(0x2100, 0x0f);
	to(100, 0);
	bus_write(0x2115, 0);
	w16(0x2116, 0x20);
	bus_write(0x2118, 0x99);
	is("VRAM is closed while a line is drawn", sn.vram[0x40], 1);
	is("but the address goes on", sn.vram_addr, 0x21);
	to(230, 0);
	w16(0x2116, 0x20);
	bus_write(0x2118, 0x99);
	is("VRAM is open in the blank", sn.vram[0x40], 0x99);

	w16(0x2102, 0x0010);
	bus_write(0x2104, 0xaa);
	is("sprites: the first byte waits", sn.oam[0x20], 0);
	bus_write(0x2104, 0xbb);
	is("sprites: both come together", sn.oam[0x20] | sn.oam[0x21] << 8, 0xbbaa);
	w16(0x2102, 0x0100);
	bus_write(0x2104, 0xcc);
	is("sprites: the upper table takes single bytes", sn.oam[0x200], 0xcc);
	to(225, 100);
	is("sprites: the address comes back with the blank", sn.oam_addr, 0x200);

	bus_write(0x2121, 5);
	bus_write(0x2122, 0x34);
	is("colours: the first byte waits", sn.cgram[10], 0);
	bus_write(0x2122, 0xff);
	is("colours: 15 bits", sn.cgram[10] | sn.cgram[11] << 8, 0x7f34);

	w16(0x2181, 0xffff);
	bus_write(0x2183, 1);
	bus_write(0x2180, 0x12);
	is("2180 writes", sn.wram[0x1ffff], 0x12);
	is("and goes round", (long)sn.wmadd, 0);

	to(77, 400);
	bus_read(0x2137);
	is("213D: line", bus_read(0x213d), 77);
	is("213F says that something was kept", bus_read(0x213f) >> 6 & 1, 1);
	is("213C: dot", labs(bus_read(0x213c) - 101L) <= 1, 1);
	to(225, 0);
	sn.joy_in[0] = 0x9040;
	bus_write(0x4200, 1);
	to(225, 400);
	is("the controllers are being read", bus_read(0x4212) & 1, 1);
	to(229, 0);
	is("and done after 4224 clocks", bus_read(0x4212) & 1, 0);
	{
		uint32_t from;

		to(225, 200);
		from = sn.clock + 298 - (uint32_t)sn.h;
		pass(900);			/* in one go over dot 74.5, and over the pause for the memory */
		is("the reading counts from dot 74.5, however long the step is", sn.joy_end, 4224 - (long)(sn.clock - from));
		to(229, 0);
	}
	is("4218", bus_read(0x4218) | bus_read(0x4219) << 8, 0x9040);
	bus_write(0x4016, 1);
	bus_write(0x4016, 0);
	is("4016: B", bus_read(0x4016) & 3, 1);
	is("4016: Y", bus_read(0x4016) & 3, 0);
	for (int i = 0; i < 14; i++)
		bus_read(0x4016);
	is("4016: ones after the 16th, but not on the second wire", bus_read(0x4016) & 3, 1);
	is("4017: the same", (bus_read(0x4017), bus_read(0x4017) & 3), 0);
	bus_write(0x4016, 1);
	is("4016: the second wire while the buttons are taken", bus_read(0x4016) & 3, 1);
	bus_write(0x4016, 0);
	is("4017: three bits are always 1", bus_read(0x4017) & 0x1c, 0x1c);
	bus_read(0x7e0000);
	is("nobody at 5000: the last byte of the bus", (sn.wram[0] = 0x3c, bus_read(0x7e0000), bus_read(0x005000)), 0x3c);
}
int main(void)
{
	test_map();
	test_speed();
	test_frame();
	test_nmi();
	test_irq();
	test_math();
	test_dma();
	test_dma_there();
	test_lines_below();
	test_hdma();
	test_ports();
	printf("machine: %d checks, %d wrong\n", checks, bad);
	return bad != 0;
}
