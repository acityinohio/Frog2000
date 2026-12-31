/* SPDX-License-Identifier: MIT
 *
 * test/chip.c: a chip that no cartridge ever had, for the tests of chip.h.  It does in a small way what the real ones do:
 *
 *   00-3F,80-BF:6000-7FFF   its own: 6000 busy (7) and interrupt (6), 6001 a number that changes every 12 clocks, 6007 is 27, 6002 the same
 *                           as 6000 and takes the interrupt back, 6004 the lower half of a byte, 6800-6FFF memory of its own, 7000-73FF a table for HDMA,
 *                           7400-7BFF nobody
 *                writes:    6001 a task for so many times 97 clocks, or until the end of a line, 6002 takes the interrupt back, 6003 what it does
 *                           (0 interrupt at the end of a task, 1 a vector of its own, 2 other bytes for DMA, 3 it takes the
 *                           memory of the cartridge, 4 it takes the program at 08, 5 6001 in banks 40-41, 6 how it says so when 3 or 4 change, 7 it does
 *                           not ask for time, so a task is only over when somebody looks), 6004 which 32 KiB
 *                           lie at 08, 6005 and 6006 where the result of a task goes
 *   00-3F,80-BF:3000-37FF   the memory of its own once more; it does not matter when something is written there, if it is not
 *                           busy.  A lower byte waits for the upper one, as in the registers of a real chip
 *   04,84:6000-7FFF         the memory of the cartridge; 05,85: to write, the chip is asked
 *   08,88:8000-FFFF         32 KiB of the program
 */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "../chip.h"

typedef struct {
	uint32_t at, ends;		/* it is there; the task ends then */
	uint32_t bytes;			/* given to DMA */
	uint16_t number, where;
	uint8_t busy, does, bank, asked, clock[4];
	uint8_t ram[2048], low;
} test_t;
#define T ((test_t *)(void *)sn.chip)
static uint32_t ahead;			/* silent() has said that nobody asks for something else before this clock */
static chip_byte_t said[4];		/* than for these */
static unsigned many;
unsigned chip_test_runs, chip_test_loaded, chip_test_wrong;	/* the last: run() came before the moment, or that still waits */
int chip_test_cannot;

static int begin(void)
{
	cart.sram_size = 8192;
	cart.no_clock = chip_test_cannot < 0;
	return chip_test_cannot <= 0;
}
static void power(int reset)
{
	memset(T, 0, sizeof(*T));
	T->number = reset ? 0x1234 : 0x4321;
	T->bank = 2;
}
static void to(uint32_t until)		/* a number for each 12 clocks */
{
	for (; (int32_t)(until - T->at) >= 12; T->at += 12)
		T->number = (uint16_t)(T->number >> 1 ^ (T->number & 1 ? 0xb400 : 0));
}
static void moment(uint32_t from)	/* the end of the task, or with 64 every 4096 clocks, without a reason */
{
	if (!(T->does & 128) && T->busy)
		snes_chip_at(T->ends);
	else if (!(T->does & 128) && T->does & 64)
		snes_chip_at((from | 4095) + 1);
	else
		snes_chip_never();
}
static void run(uint32_t until)
{
	chip_test_runs++;
	/* a real chip has gone there already.  A round and two pauses for the memory may be missing */
	if (ahead && (int32_t)(ahead - 1000 - until) > 0)
		fputs("  WRONG somebody asks the chip before the time silent() was asked for\n", stderr);
	ahead = 0;
	if (T->busy && !(T->does & 128))
		chip_test_wrong += sn.chip_waits == ((int32_t)(until - sn.chip_at) >= 0);
	if (T->busy && (int32_t)(until - T->ends) >= 0) {
		to(T->ends);
		T->busy = 0;
		sn.sram[T->where & 0x1fff] = (uint8_t)T->number;
		sn.sram[(T->where + 1) & 0x1fff]++;
		if (T->does & 1)
			sn.chip_irq = 1;
	}
	to(until);
	moment(until);
}
static uint8_t *place(uint32_t a, int write)
{
	uint32_t bank = a >> 16 & 0x7f, o = a & 0xffff;

	if (bank < 0x40 && o >= 0x6000 && o < 0x8000)
		return bank == 4 || (bank == 5 && !write) ? T->does & 8 ? NULL : sn.sram : NULL;
	if (bank == 8 && o >= 0x8000)
		return write || T->does & 16 ? NULL : (uint8_t *)(uintptr_t)cart_rom(T->bank * 0x8000u + o - 0x8000);
	return a >= 0x400000 && a < 0x420000 && T->does & 32 ? NULL : AS_USUAL;
}
static int read(uint32_t a)
{
	uint32_t bank = a >> 16 & 0x7f, o = a & 0xffff, kept = 0;

	for (unsigned i = 0; i < many && ahead; i++)	/* the loop still turns: that is allowed */
		if (said[i].a == a) {
			kept = ahead;
			ahead = 0;
		}
	run(sn.clock);
	ahead = kept;
	/* it counts what silent() does not promise */
	if (!(T->busy && (a & 0x40f807) == 0x006000) && (a & 0x40f807) != 0x006007 && (a & 0x40f800) != 0x006800)
		T->asked++;
	if (bank == 0x40 || bank == 0x41)
		return a & 1 ? T->number >> 8 : T->number & 0xff;
	if (o >= 0x8000)
		return bank == 8 ? cart_rom(T->bank * 0x8000u + o - 0x8000)[0] : -1;
	if (bank < 0x40 && o >= 0x3000 && o < 0x3800)
		return T->ram[o & 0x7ff];
	if (bank == 4 || bank == 5 || bank > 0x3f || o < 0x6000)
		return -1;
	if (o >= 0x6800 && o < 0x7000)
		return T->ram[o & 0x7ff];
	if (o >= 0x7000 && o < 0x7400)		/* 11 for 3 lines, then 22 01 02 03 04 */
		return (uint8_t)"\x03\x11\x85\x22\x01\x02\x03\x04"[o & 7];
	if ((a & 0x40f807) == 0x006007)
		return 0x27;
	if (o >= 0x7000 || (o & 7) > 4)
		return -1;
	if ((o & 7) == 4)			/* only the lower half is its own, as with a clock */
		return (sn.mdr & 0xf0) | 4;
	o = (o & 7) == 1 ? T->number & 0xff : (uint32_t)(T->busy << 7 | sn.chip_irq << 6) | (o & 7);
	if ((a & 0xffff) == 0x6002)
		sn.chip_irq = 0;
	return (int)o;
}
static void half(uint32_t a, uint8_t v)		/* 3000-37FF */
{
	if (a & 1) {
		T->ram[(a & 0x7ff) - 1] = T->low;
		T->ram[a & 0x7ff] = v;
	} else
		T->low = v;
}
static void write(uint32_t a, uint8_t v)
{
	uint32_t bank = a >> 16 & 0x7f, o = a & 0xffff;

	run(sn.clock);
	if (bank == 5 && o >= 0x6000 && o < 0x8000)
		sn.sram[o & 0x1fff] = v ^ 0x55;
	if (bank < 0x40 && o >= 0x3000 && o < 0x3800)
		half(o, v);
	if (bank == 4 || bank == 5 || bank > 0x3f || o < 0x6000 || o >= 0x7000)
		return;
	if (o >= 0x6800)
		T->ram[o & 0x7ff] = v;
	else switch (o & 7) {
	case 1:
		T->busy = 1;
		T->ends = sn.clock + v * 97u;
		if (v && !(v & 7))			/* at the very clock at which a line ends */
			T->ends = sn.clock + (uint32_t)(1364 - sn.h) + v / 8u * 1364;
		moment(sn.clock);
		break;
	case 2: sn.chip_irq = 0; break;
	case 3:
		o = v ^ T->does;
		T->does = v;
		moment(sn.clock);
		if (v & 64) {
			snes_map_view(v >> 3 & 3);
			o &= 32;
		}
		if (o & 8)
			for (uint32_t b = 0; b < 0x1000000; b += 0x800000)
				snes_map_part(b | 0x046000, b | 0x057fff);
		if (o & 16)
			for (uint32_t b = 0; b < 0x1000000; b += 0x800000)
				snes_map_part(b | 0x088000, b | 0x08ffff);
		if (o & 32)
			snes_map_part(0x400000, 0x41ffff);
		break;
	case 4:
		T->bank = v & 7 ? v & 7 : 1;		/* 0 is the program itself: at 8100 it would go on in the middle of something */
		snes_map_part(0x088000, 0x08ffff);
		snes_map_part(0x888000, 0x88ffff);
		break;
	case 5: T->where = (uint16_t)((T->where & 0xff00) | v); break;
	case 6: T->where = (uint16_t)((T->where & 0xff) | v << 8); break;
	}
}
static int at_rest(uint32_t a, uint32_t v, unsigned n)
{
	if (T->busy || (a & 0xffff) + n > 0x3800)
		return 0;
	for (; n--; v >>= 8)
		half(a++, (uint8_t)v);
	return 1;
}
/* the place for it stands at 00FFE0 of the cartridge, where the 65816 has no vector */
static int vector(uint32_t a) { return T->does & 2 && (a & ~1u) == 0xffee ? cart_rom(0x7fe0)[a & 1] : -1; }
static const uint8_t *dma(unsigned channel, uint32_t a, unsigned n)
{
	static uint8_t made[0x10000];

	if (!(T->does & 4) || (a >> 22 & 1) != (channel & 1) || (a & 0xfe0000) == 0x7e0000 || !(a & 0x40e000))	/* not the work RAM */
		return NULL;
	for (unsigned i = 0; i < n; i++)
		made[i] = (uint8_t)(T->bytes++ * 7 + channel + (sn.dma_on >> channel & 1 ? 0 : 64));	/* and HDMA is known */
	return made;
}
/* 6000 while it is busy; its own memory does not change by itself */
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	unsigned asked = n;

	memcpy(said, these, n * sizeof(*these));
	for (; n--; these++) {
		uint32_t left = 0;

		if ((these->a & 0x40f807) == 0x006000 && T->busy && these->is == (128 | sn.chip_irq << 6))
			left = (int32_t)(T->ends - sn.clock) > 0 ? T->ends - sn.clock : 0;
		else if ((these->a & 0x40f800) == 0x006800 && these->is == T->ram[these->a & 0x7ff])
			left = clocks;
		else if ((these->a & 0x40f807) == 0x006007)
			left = clocks;
		clocks = left < clocks ? left : clocks;
	}
	many = 0;
	if (clocks) {
		many = asked;
		moment(sn.clock + clocks);
		ahead = sn.clock + clocks;
	}
	return clocks;
}
/* only its own memory, and not while a task is at work: then it could change that */
static const uint8_t *still(uint32_t a, unsigned n)
{
	uint32_t bank = a >> 16 & 0x7f;

	if (T->does & 4)			/* dma() gives others */
		return NULL;
	return !T->busy && bank < 0x40 && bank != 4 && bank != 5 && (a & 0xf800) == 0x6800 && (a & 0x7ff) + n <= sizeof(T->ram) ? T->ram + (a & 0x7ff) : NULL;
}
static int fits(const void *state) { return ((const test_t *)state)->bank < 8; }
static void loaded(void) { chip_test_loaded++; }

const chip_t chip_test = {
	.name = "test", .state = sizeof(test_t), .clock_at = offsetof(test_t, clock), .clock_size = 4, .begin = begin, .power = power,
	.read = read, .write = write, .run = run, .place = place, .at_rest = at_rest, .vector = vector, .dma = dma, .silent = silent, .still = still,
	.fits = fits, .loaded = loaded,
};
