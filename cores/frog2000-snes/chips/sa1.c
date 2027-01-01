/* SPDX-License-Identifier: MIT
 *
 * chips/sa1.c: the SA-1, a second 65816 in the cartridge, with its own memory, arithmetic, timer and DMA.
 *
 * Sources: Fullsnes ("SNES Cart SA-1", problemkaputt.de/fullsnes.htm), SnesLab ("SA-1", "SA-1 Hardware Behavior"),
 * Super Famicom Development Wiki ("SA-1 Registers"); for speeds the photos of the SNES Speed Test on a real cartridge
 * (github.com/VitorVilela7/SnesSpeedTest, only its pictures and what it measures).  No source of an emulator was read
 * for it.
 *
 * Time.  The chip is behind the console and catches up when somebody asks.  What it does becomes visible only in steps
 * of 512 clocks: at each of them it has done all instructions that began before.  After the console has written to it, the
 * steps have 64 clocks for a while, 512 to 1024 clocks long: Super Mario RPG gives the chip a command and asks 18 cycles
 * later whether it is done, without a look whether the chip has begun.  The chip's interrupt for the console comes only
 * every 2048 clocks, a line and a half, or when the console writes to the chip.  So it does not matter when and how often
 * it is told to run, and a loop of the console that waits for it can be skipped from step to step.  The other way
 * round, it finds what the console wrote as it is at the end of a step: of two values for one place within 64 clocks, a
 * message in 2200 for example, it sees only the last.
 * A cycle of the chip is 2 clocks of the console.  It is counted as 7.5 units: the fast processor counts 8 for a byte
 * of the internal memory and 6 for an internal cycle, and in a usual program that is 7.5 in the middle.
 *
 * What the descriptions leave open, and how it is done here:
 * - Nothing of what the two processors do at the same time slows the chip down.  In truth it waits while the console uses
 *   the same memory.  The photos show, in MHz, for what the console and the chip use all the time: WRAM and ROM 10.07, ROM
 *   and ROM 5.04, both the internal memory 3.72 instead of 10.74, both the BW-RAM 2.69 instead of 5.37, DMA from ROM and
 *   ROM 5.08, HDMA from ROM and ROM 8.55.  How little that is in a game: README.md.
 * - The ROM costs as much as the internal memory.  In truth it is read in pieces of 16 bits, and jumps, odd addresses and
 *   single bytes cost a cycle more (SnesLab).  The usual loop of the Speed Test in the ROM shows 10.07 MHz here and in the
 *   photo; in the internal memory 10.07 here and 10.74 there; one of nothing but JMP in the ROM 10.07 here and 7.67 there.
 * - An interrupt that the timer or the DMA raises within an instruction comes one instruction late.
 * - A reset (2200.5) begins the processor anew and leaves the registers alone.  While it waits (2200.6) the timer and
 *   the DMA go on.
 * - 2212-2215 are compared with the counters.  With HEN alone there is an interrupt in each line, with VEN alone at
 *   the beginning of the line.  A dot is as long in the linear mode as in the other one.  No line is a dot shorter.
 * - The upper bits of a pixel in banks 60-7F are read as 0.
 * - 2226 and 2227 allow a side to write in the area of 2228.  Outside of it both sides always may.  A DMA always may.
 * - A DMA has copied its bytes as soon as it starts; the flag that it is over comes when the time has passed.  The
 *   processor does not lose any time, also not with a copy from ROM.  Length 0 copies nothing.
 * - Arithmetic and the reading of bits give the result at once.  A division leaves 0 in 2251-2 and in 230A, both
 *   operations leave 0 in 2253-4.  230B goes off when the sum is cleared.
 * - Automatic reading of bits goes on after a read of 230D.
 * - 3 in bits 0-1 of 2231 is "reserved": taken as 2, tiles with 4 colours.
 * - 0800-1FFF is empty.  What was last on the chip's bus is not in a state: only a program that runs where nothing answers
 *   could tell.
 */
#include <string.h>
#include "../chip.h"

#define FAR __attribute__((noinline))	/* rare: not in the middle of what is done often */

enum {
	STEP = 6,			/* log2 of the clocks of the console between two steps */
	STEP_UNITS = 240,		/* of the chip in that time: 32 cycles */
	SEEN = 8,			/* steps: only so often the console sees what the chip has done, but for a while after a write */
	DOT = 15,			/* units of a dot of the timer, 4 clocks */
	BYTE = 8, IDLE = 6, SLOW = 15,	/* units of an access: ROM, internal memory and registers; none; BW-RAM */
	LOOK = 32,			/* steps: how often the chip looks whether it asks for an interrupt */
	STRETCH = 16 * STEP_UNITS	/* so long the fast processor goes on without a look whether it only waits */
};
enum { STEPS = 0xffffffffu >> STEP };
typedef struct {
	uint8_t iram[2048];
	ref_t cpu;
	uint32_t step;			/* clock of the console >> STEP: so far it has run */
	uint32_t fresh;			/* until this one the console sees each step */
	int32_t left;			/* units until that step is over; below 0: the last instruction took longer */
	uint32_t timer;			/* units since the counters of the timer began at 0 */
	int32_t dma_left;		/* units until the DMA is over */
	uint8_t reg[0x60];		/* what was last written to 2200-225F */
	uint8_t to_snes, to_sa1;	/* the flags of 2300 and 2301 */
	uint8_t nmi;			/* waits for the end of the instruction */
	uint8_t over;			/* 230B */
	uint8_t sum_high;		/* 230A */
	uint8_t row;			/* conversion 2: the line that comes next, 0-15 */
	uint8_t converts;		/* conversion 1 is on */
	uint8_t seen;			/* the last look at the interrupts found one: it comes before the next instruction */
	uint32_t sum;			/* 2306-9 */
	uint32_t rom_bit;		/* the reader of bits: place in the ROM in bits */
	uint32_t tile;			/* conversion 1: the tile that was made last */
	uint16_t h, v;			/* 2302-5: read at the same time */
} sa1_t;
_Static_assert(sizeof(sa1_t) <= CHIP_MOST, "the state of the SA-1");
#ifdef CPU_ASM
#include "cpu_mips_regs.h"		/* struct cpu_mips */
#endif
/* What is worked with while the chip runs.  All of it follows from the state, or is void at the end of a picture.  It lies in
 * one piece because the compiler looks up the place of each variable of its own again in each function that uses it */
static struct {
	sa1_t *is;			/* the state */
	int32_t due;			/* units of the present stretch that are left */
	int32_t spent;			/* what is over of them, but not yet counted in the state */
	uint32_t untold;		/* units that the timer does not know of yet */
	uint8_t again;			/* something was written that can change how long nothing happens */
	uint8_t live;			/* the registers of the processor are where the fast one has them, not in the state: home() */
	uint8_t bus;			/* the last byte: what an empty address gives */
	/* A loop that only waits, found by the fast processor: units of a round and of its first instruction, where that and the
	 * branch are, and the bytes that it waits for.  round 0: there is none.  Void as soon as something is written that it may see */
	struct {
		int32_t round, first;
		uint32_t at, branch;
		const uint8_t *place;	/* what it waits for: size bytes; NULL: anything can end it */
		uint32_t size;
	} idle;
	/* While the console only asks for a few bytes, the processor goes on from one step that the console sees to the next as
	 * long as they stay the same.  The fast one does not even leave its loop for that: go_further() */
	struct {
		uint32_t steps;		/* so many may still be added, as long as the program does nothing that sets "again" */
		unsigned n;
		uint32_t a[4];		/* where the console asks, and what it gets */
		uint8_t is[4];
		const uint8_t *place[4];	/* NULL: no memory.  It changes only with a write to a register, and that ends each stretch */
	} far;
	/* The console only asked for the bytes of far, again and again, and the chip has gone on without it until one of them
	 * became another, or until its interrupt: silent().  Before the console is there, it gets the old ones */
	struct { uint8_t on, irq; } ahead;
#ifdef CPU_ASM
	uint8_t lost;			/* st.pc is not where the program is any more */
	uint32_t no_wait;		/* st.pc where a look has shown that it does not wait: the next one there is left out */
	uint32_t *map;			/* 2048 pages to read, 2048 to write: place | CODE | units, or 0: ask C */
	uint8_t *none;			/* where the assembly finds what C read, and may write */
	uint8_t *iram;			/* the fast processor wants the internal memory at a round address */
	struct cpu_mips st;
#endif
} now;
#define s1 (*now.is)
#define REG(r) (s1.reg[(r) - 0x2200])
static unsigned reg16(unsigned r) { return REG(r) | (unsigned)REG(r + 1) << 8; }
static uint32_t reg24(unsigned r) { return reg16(r) | (uint32_t)REG(r + 2) << 16; }

static void run(uint32_t until);
#ifdef CPU_ASM
#define IRAM now.iram
static void fast_map(uint32_t first, uint32_t last);
static void fast_window(void);
#else
#define IRAM s1.iram
static void fast_map(uint32_t first, uint32_t last) { (void)first; (void)last; }
static void fast_window(void) { }
#endif

enum {
	STOP_RESET = 0x20, STOP_WAIT = 0x40,			/* 2200 */
	SNES_IRQ = 0x80, SNES_TILES = 0x20,			/* 2300, 2201, 2202 */
	SA1_IRQ = 0x80, SA1_TIMER = 0x40, SA1_DMA = 0x20, SA1_NMI = 0x10,	/* 2301, 220A, 220B */
};

/* ---------------------------------------------------------------- memory */

/* 2220-2223 choose a megabyte each for banks C0, D0, E0 and F0 on, and if bit 7 is set for 00, 20, 80 and A0 on, too */
static uint32_t rom_at(uint32_t a)
{
	uint32_t bank = a >> 16 & 0xff, r;

	if (bank >= 0xc0)
		return (uint32_t)(REG(0x2220 + (bank >> 4 & 3)) & 7) << 20 | (a & 0xfffff);
	r = REG(0x2220 + (bank >> 6 & 2) + (bank >> 5 & 1));
	return (r & 0x80 ? r & 7 : (bank >> 6 & 2) + (bank >> 5 & 1)) << 20 | (bank & 31) << 15 | (a & 0x7fff);
}
static uint8_t rom_byte(uint32_t at) { return *cart_rom(at & 0x7fffff); }

/* where the reader of bits and the DMA find an address: what is no ROM shows bank 00 */
static uint32_t rom_place(uint32_t a)
{
	uint32_t bank = a >> 16 & 0xff;

	return rom_at(bank >= 0xc0 || (!(bank & 0x40) && a & 0x8000) ? a : (a & 0x7fff) | 0x8000);
}

static uint8_t *bwram(uint32_t at) { return cart.sram_size ? sn.sram + (at & (cart.sram_size - 1)) : NULL; }
static uint8_t bw_read(uint32_t at, uint8_t open)
{
	const uint8_t *p = bwram(at);

	return p ? *p : open;
}
static int bw_may(uint32_t at, int may) { return may & 0x80 || (at & 0x3ffff) >= 256u << (REG(0x2228) & 15); }	/* may: 2226 or 2227 */
static void bw_write(uint32_t at, uint8_t v, int may)
{
	uint8_t *p = bwram(at);

	if (p && bw_may(at, may))
		*p = v;
}
static void iram_write(unsigned o, uint8_t v, int may)	/* may: 2229 or 222A */
{
	o &= 0x7ff;
	if (may >> (o >> 8) & 1)
		IRAM[o] = v;
}
/* banks 60-7F: one pixel for each address, 2 or 4 bits of the BW-RAM, the lowest ones first */
static uint8_t pixel_read(uint32_t at)
{
	return REG(0x223f) & 0x80 ? bw_read(at >> 2, 0) >> 2 * (at & 3) & 3 : bw_read(at >> 1, 0) >> 4 * (at & 1) & 15;
}
static void pixel_write(uint32_t at, uint8_t v)
{
	unsigned two = REG(0x223f) & 0x80, shift = two ? 2 * (at & 3) : 4 * (at & 1), mask = (two ? 3u : 15u) << shift;
	uint32_t to = two ? at >> 2 : at >> 1;

	bw_write(to, (uint8_t)((bw_read(to, 0) & ~mask) | ((unsigned)v << shift & mask)), REG(0x2227));
}

/* ---------------------------------------------------------------- time */

static int irq_line(void) { return s1.to_sa1 & REG(0x220a) & (SA1_IRQ | SA1_TIMER | SA1_DMA); }
static uint32_t timer_line(void) { return DOT * (REG(0x2210) & 0x80 ? 512u : 341u); }
static uint32_t timer_all(void) { return timer_line() * (REG(0x2210) & 0x80 ? 512u : cart.pal ? 312u : 262u); }
static void timer_now(void)
{
	s1.timer = (s1.timer + now.untold) % timer_all();
	now.untold = 0;
}
/* units until the timer raises its flag */
static int32_t timer_next(void)
{
	uint32_t line, all, h, v, at, n;

	if (!(REG(0x2210) & 3))
		return INT32_MAX;
	timer_now();
	line = timer_line();
	all = timer_all();
	h = DOT * (reg16(0x2212) & 511);
	v = reg16(0x2214) & 511;
	if (!(REG(0x2210) & 1))
		h = 0;
	if (h >= line)
		return INT32_MAX;
	if (REG(0x2210) & 2) {
		at = v * line + h;
		if (at >= all)
			return INT32_MAX;
		n = at + all - s1.timer;
		return (int32_t)(n > all ? n - all : n);
	}
	n = h + line - s1.timer % line;
	return (int32_t)(n > line ? n - line : n);
}
static FAR void timer_and_dma(int32_t n)
{
	if (timer_next() <= n) {
		s1.to_sa1 |= SA1_TIMER;
		now.idle.round = 0;
	}
	if (s1.dma_left && (s1.dma_left -= n) <= 0) {
		s1.dma_left = 0;
		s1.to_sa1 |= SA1_DMA;
		now.idle.round = 0;
	}
}
/* the time that was spent has passed for the timer and the DMA, too */
static void settle(void)
{
	int32_t n = now.spent;

	now.spent = 0;
	now.due -= n;
	s1.left -= n;
	if (n && (REG(0x2210) & 3 || s1.dma_left))
		timer_and_dma(n);
	now.untold += (uint32_t)n;
}

/* ---------------------------------------------------------------- conversions: pixels to tiles */

/* 8 pixels, the left one in the lowest bits of the first byte, become the bytes of one line of a tile at to */
static void tile_line(uint8_t *to, const uint8_t *pixels, unsigned bits)
{
	for (unsigned plane = 0; plane < bits; plane++) {
		unsigned v = 0;

		for (unsigned x = 0; x < 8; x++)
			v = v << 1 | (pixels[x] >> plane & 1);
		to[(plane & 1) + 8 * (plane & 6)] = (uint8_t)v;
	}
}
static unsigned tile_bits(void) { return (REG(0x2231) & 3) == 3 ? 2 : 8u >> (REG(0x2231) & 3); }	/* for each pixel; the same as bytes in a line */
/* the buffer has room for two tiles */
static uint8_t *tile_room(unsigned half)
{
	unsigned size = 8 * tile_bits();

	return IRAM + ((reg16(0x2235) & 0x7ff & ~(2 * size - 1)) + half * size);
}
static void look(int always);
/* conversion 1: tile n of a picture in the BW-RAM, whose lines are so many tiles wide */
static void tile_make(uint32_t n)
{
	unsigned bits = tile_bits(), wide = 1u << (REG(0x2231) >> 2 & 7);
	uint32_t at = reg24(0x2232) + (n / wide) * wide * 8 * bits + n % wide * bits;
	uint8_t *to = tile_room(n & 1), pixels[8];

	if (now.idle.round) {
		now.idle.round = 0;
		look(0);
	}
	for (unsigned y = 0; y < 8; y++, at += wide * bits) {
		for (unsigned x = 0; x < 8; x++)
			pixels[x] = (uint8_t)(bw_read(at + x * bits / 8, 0) >> (x * bits & 7) & ((1u << bits) - 1));
		tile_line(to + 2 * y, pixels, bits);
	}
	s1.tile = n;
}
/* the console reads the tiles in banks 40-4F, one after the other */
static uint8_t tile_read(uint32_t a)
{
	uint32_t o = (a - reg24(0x2232)) & 0x3ffff, size = 8 * tile_bits();

	if (o / size != s1.tile) {
		run(sn.clock);				/* a chip that only waits may not be there yet, and it can see the new tile */
		tile_make(o / size);
	}
	return tile_room(o / size & 1)[o % size];
}

/* ---------------------------------------------------------------- DMA */

static void dma(void)
{
	unsigned control = REG(0x2230), from = control & 3, n = reg16(0x2238), to_bwram = control >> 2 & 1;
	uint32_t src = reg24(0x2232), dst = reg24(0x2235);

	if (from == 3 || from == (to_bwram ? 1 : 2))
		return;
	if (from == 0)
		src = rom_place(src);
	for (unsigned i = 0; i < n; i++, src++, dst++) {
		uint8_t v = from == 0 ? rom_byte(src) : from == 1 ? bw_read(src, 0) : IRAM[src & 0x7ff];

		if (!to_bwram)
			IRAM[dst & 0x7ff] = v;
		else if (bwram(dst))
			*bwram(dst) = v;
	}
	/* a cycle for each byte from ROM to the internal memory, else two */
	s1.dma_left = (int32_t)(n * (from == 0 && !to_bwram ? 1 : 2) * STEP_UNITS / 32) + 1;
	now.again = 1;
}
/* 2236 or 2237 was written */
static void dma_start(unsigned r)
{
	unsigned control = REG(0x2230);

	if (control & 0x20) {
		if (r != 0x2236)
			return;
		s1.row = 0;
		if (control & 0x10) {
			s1.converts = 1;
			tile_make(0);
			s1.to_snes |= SNES_TILES;
			now.again = 1;
		}
	} else if (control & 0x80 && r == (control & 4 ? 0x2237 : 0x2236))
		dma();
}

/* ---------------------------------------------------------------- arithmetic, bits */

static void calculate(void)
{
	int32_t a = (int16_t)reg16(0x2251), b = (int16_t)reg16(0x2253);

	if (REG(0x2250) & 2) {
		int64_t sum = (int64_t)((uint64_t)(int8_t)s1.sum_high << 32 | s1.sum) + (int64_t)a * b;

		s1.over = sum != (int64_t)((uint64_t)sum << 24) >> 24 ? 0x80 : s1.over;
		s1.sum = (uint32_t)sum;
		s1.sum_high = (uint8_t)(sum >> 32);
	} else if (REG(0x2250) & 1) {
		uint32_t amount = (uint32_t)(a < 0 ? -a : a), by = (uint16_t)b;
		uint32_t q = by ? amount / by : 0xffff, r = by ? amount % by : amount;

		s1.sum = (uint16_t)(a < 0 ? 0u - q : q) | r << 16;
		s1.sum_high = 0;
		REG(0x2251) = REG(0x2252) = 0;
	} else {
		s1.sum = (uint32_t)(a * b);
		s1.sum_high = (uint8_t)(a * b < 0 ? 0xff : 0);
	}
	REG(0x2253) = REG(0x2254) = 0;
}
static unsigned bits_read(void)
{
	uint32_t at = s1.rom_bit >> 4 << 1;
	uint32_t v = rom_byte(at) | (uint32_t)rom_byte(at + 1) << 8 | (uint32_t)rom_byte(at + 2) << 16 | (uint32_t)rom_byte(at + 3) << 24;

	return v >> (s1.rom_bit & 15) & 0xffff;
}
static void bits_go_on(void) { s1.rom_bit = (s1.rom_bit + ((REG(0x2258) - 1u) & 15) + 1) & 0x3ffffff; }

/* ---------------------------------------------------------------- the registers */

/* both sides */
static void dma_write(unsigned r, uint8_t v)
{
	REG(r) = v;
	if (r == 0x2231 && v & 0x80)
		s1.converts = 0;
	if (r == 0x2236 || r == 0x2237)
		dma_start(r);
}
/* the chip's side.  The time that is spent must be settled */
static uint8_t own_read(unsigned r, uint8_t open)
{
	uint8_t v;

	switch (r) {
	case 0x2301: return (uint8_t)(s1.to_sa1 | (REG(0x2200) & 15));
	case 0x2302:
		timer_now();
		s1.h = (uint16_t)(s1.timer % timer_line() / DOT);
		s1.v = (uint16_t)(s1.timer / timer_line());
		return (uint8_t)s1.h;
	case 0x2303: return (uint8_t)(s1.h >> 8);
	case 0x2304: return (uint8_t)s1.v;
	case 0x2305: return (uint8_t)(s1.v >> 8);
	case 0x2306: return (uint8_t)s1.sum;
	case 0x2307: return (uint8_t)(s1.sum >> 8);
	case 0x2308: return (uint8_t)(s1.sum >> 16);
	case 0x2309: return (uint8_t)(s1.sum >> 24);
	case 0x230a: return s1.sum_high;
	case 0x230b: return s1.over;
	case 0x230c: return (uint8_t)bits_read();
	case 0x230d:
		v = (uint8_t)(bits_read() >> 8);
		if (REG(0x2258) & 0x80)
			bits_go_on();
		return v;
	}
	return open;
}
static void own_write(unsigned r, uint8_t v)
{
	int was = s1.to_sa1 & REG(0x220a) & SA1_NMI;

	if (r >= 0x2231 && r <= 0x2237) {
		dma_write(r, v);
		return;
	}
	if (r < 0x2209 || (r >= 0x2216 && r < 0x2225) || r == 0x2226 || r == 0x2228 || r == 0x2229 || r >= 0x2260)
		return;
	if ((r & ~7u) == 0x2210)
		timer_now();
	REG(r) = v;
	switch (r) {
	case 0x2209:
		s1.to_snes |= v & SNES_IRQ;
		now.again = 1;
		break;
	case 0x220a:
		if (!was && s1.to_sa1 & v & SA1_NMI)
			s1.nmi = 1;
		now.again = 1;
		break;
	case 0x220b: s1.to_sa1 &= (uint8_t)~v; break;
	case 0x2225: fast_window(); break;
	case 0x2227: case 0x222a: fast_map(0, 0x5fffff); fast_map(0x800000, 0xbfffff); now.again = 1; break;
	case 0x2211: s1.timer = 0; /* fall through */
	case 0x2210: case 0x2212: case 0x2213: case 0x2214: case 0x2215:
		s1.timer %= timer_all();
		now.again = 1;
		break;
	case 0x2230:
		s1.row = 0;
		if ((v & 0x30) != 0x30)
			s1.converts = 0;
		break;
	case 0x2247: case 0x224f:		/* conversion 2: a line of 8 pixels is there */
		if ((REG(0x2230) & 0xb0) == 0xa0) {
			tile_line(tile_room(s1.row >> 3) + 2 * (s1.row & 7), &REG(r - 7), tile_bits());
			s1.row = (s1.row + 1) & 15;
		}
		break;
	case 0x2250:
		if (v & 2) {
			s1.sum = 0;
			s1.sum_high = s1.over = 0;
		}
		break;
	case 0x2254: calculate(); break;
	case 0x2258: bits_go_on(); break;
	case 0x225b:
		s1.rom_bit = rom_place(reg24(0x2259)) << 3;
		s1.rom_bit &= ~15u;
		REG(0x2258) = 0;
		break;
	}
}

/* ---------------------------------------------------------------- the processor */

static uint8_t own_bus_read(uint32_t a)
{
	uint32_t bank = a >> 16 & 0xff, o = a & 0xffff;

	if (bank & 0x40 && bank < 0xc0) {
		now.spent += SLOW;
		return now.bus = bank & 0x20 ? pixel_read(a & 0xfffff) : bw_read(a & 0xfffff, now.bus);
	}
	if (bank < 0xc0 && o >= 0x6000 && o < 0x8000) {
		uint32_t at = (uint32_t)(REG(0x2225) & 0x7f) << 13 | (o & 0x1fff);

		now.spent += SLOW;
		return now.bus = REG(0x2225) & 0x80 ? pixel_read(at) : bw_read(at & 0x3ffff, now.bus);
	}
	if (bank < 0xc0 && o >= 0x2200 && o < 0x2400) {
		settle();
		now.bus = own_read(o, now.bus);
	} else if (bank >= 0xc0 || o >= 0x8000)
		now.bus = rom_byte(rom_at(a));
	else if (o < 0x800 || (o >= 0x3000 && o < 0x3800))
		now.bus = IRAM[o & 0x7ff];
	now.spent += BYTE;
	return now.bus;
}
static void own_bus_write(uint32_t a, uint8_t v)
{
	uint32_t bank = a >> 16 & 0xff, o = a & 0xffff;

	now.bus = v;
	if (bank & 0x40 && bank < 0xc0) {
		if (bank & 0x20)
			pixel_write(a & 0xfffff, v);
		else
			bw_write(a & 0xfffff, v, REG(0x2227));
		now.spent += SLOW;
		return;
	}
	if (bank < 0xc0 && o >= 0x6000 && o < 0x8000) {
		uint32_t at = (uint32_t)(REG(0x2225) & 0x7f) << 13 | (o & 0x1fff);

		if (REG(0x2225) & 0x80)
			pixel_write(at, v);
		else
			bw_write(at & 0x3ffff, v, REG(0x2227));
		now.spent += SLOW;
		return;
	}
	if (bank < 0xc0 && o >= 0x2200 && o < 0x2300) {
		settle();
		own_write(o, v);
	} else if (bank < 0xc0 && (o < 0x800 || (o >= 0x3000 && o < 0x3800)))
		iram_write(o, v, REG(0x222a));
	now.spent += BYTE;
}
/* those of its interrupts are never in ROM; BRK and COP are not interrupts */
static uint8_t vector_from;	/* 2205 or 2207 */
static uint8_t own_vector(uint32_t a)
{
	uint8_t v = own_bus_read(a);

	return vector_from ? now.bus = s1.reg[vector_from + (a & 1)] : v;
}
#define BUS_R(a) own_bus_read(a)
#define BUS_VECTOR(a) own_vector(a)
#define BUS_W(a, v) own_bus_write(a, v)
#define BUS_IDLE() ((void)(now.spent += IDLE))
#include "../cpu.h"

/* so many steps to the next one that the console sees */
static uint32_t next_seen(void) { return ((s1.fresh - s1.step - 1) & STEPS) < 2 * SEEN ? 1 : SEEN; }
/* The time of the stretch is over.  Gives the units until the next step that the console sees, or 0 if it has to look */
static int32_t go_further(void)
{
	uint32_t steps;

	if (!now.far.steps)
		return 0;
	for (unsigned i = 0; i < now.far.n; i++)
		if (now.far.place[i] && *now.far.place[i] != now.far.is[i])
			return 0;
	steps = next_seen();
	now.far.steps -= steps;
	s1.step = (s1.step + steps) & STEPS;
	steps *= STEP_UNITS;
	s1.left += (int32_t)steps;
	now.due += (int32_t)steps;
	return (int32_t)steps;
}

#ifdef CPU_ASM
#include "sa1_mips.h"
#else
static int fast(void) { return 0; }
static void home(void) { }
static void woken(void) { }
static int no_irq(void) { return s1.cpu.p & FI; }
static int32_t idle_for(int32_t n) { return n; }
static int quick(int32_t units) { (void)units; return 0; }
#endif

static int sleeps(void)
{
	return REG(0x2200) & (STOP_RESET | STOP_WAIT) || s1.cpu.stopped || (s1.cpu.waiting && !s1.nmi && !irq_line());
}
static void interrupt(int nmi)
{
	vector_from = nmi ? 5 : 7;
	ref_interrupt(&s1.cpu, nmi);
	vector_from = 0;
}
static uint8_t next_op(void)		/* the instruction that comes next; 0 if a look at it could change something */
{
	uint32_t a = (uint32_t)s1.cpu.pb << 16 | s1.cpu.pc;
	int32_t was = now.spent;
	uint8_t on = now.bus, op = 0;

	if (a & 0x400000 || (a & 0xffff) < 0x2200 || (a & 0xffff) >= 0x2400) {
		op = own_bus_read(a);
		now.spent = was;
		now.bus = on;
	}
	return op;
}
/* The processor looks at the interrupts before the last cycle of each instruction.  So one more is done after the line has
 * gone up, or CLI, REP or PLP have allowed it: a WAI behind a CLI still finds the interrupt.  When that one is SEI, SEP or
 * PLP, it comes too late to forbid it.  RTI has the flags back long before its last cycle: behind it there is no one more */
static void one_more(void)
{
	uint8_t op = next_op();

	now.idle.round = 0;
	ref_step(&s1.cpu);
	s1.seen = irq_line() && (!(s1.cpu.p & FI) || op == 0x78 || op == 0xe2 || op == 0x28);
}
/* the processor goes on until so many units are spent, or something has changed */
static void work(int32_t units)
{
	int slow = 0;			/* this instruction is not for the fast one */

	now.again = 0;
	now.due = units;
	while (now.spent < now.due && !now.again && !sleeps()) {
		if (s1.nmi) {
			s1.nmi = s1.seen = 0;
			home();
			interrupt(1);
		} else if (irq_line() && (s1.seen || !no_irq())) {
			home();
			if (s1.seen || s1.cpu.waiting) {
				s1.seen = 0;
				interrupt(0);
			} else
				one_more();
		} else {
			s1.cpu.waiting = 0;
			now.idle.round = 0;
			if (!slow && fast()) {
				slow = 1;
				continue;
			}
			home();
			int rti = irq_line() && next_op() == 0x40;

			ref_step(&s1.cpu);
			s1.seen = rti && !(s1.cpu.p & FI);
		}
		slow = 0;
	}
}
/* it waits, and only the console can change that */
static int waits_on(void) { return now.idle.round && !s1.dma_left && !(REG(0x2210) & 3); }
/* Would it be another wait if the console wrote here? */
static int waits_for(const uint8_t *p) { return !now.idle.place || (uintptr_t)(p - now.idle.place) < now.idle.size; }

/* the last step that the console sees at this clock */
static uint32_t visible(uint32_t clock)
{
	uint32_t step = clock >> STEP;

	return ((s1.fresh - step - 1) & STEPS) < 2 * SEEN ? step : step & ~(SEEN - 1u);
}
/* with interrupts, the timer, a DMA, or an instruction that is not for the fast processor */
static FAR void go_slowly(void)
{
	int32_t n = s1.left, t = timer_next();

	now.far.steps = 0;			/* it is not only the program any more */
	if (now.idle.round && !s1.dma_left && n < t - now.idle.round) {
		now.spent = idle_for(n);
		return;
	}
	if (t < n)
		n = t;
	if (s1.dma_left && s1.dma_left < n)
		n = s1.dma_left;
	if (n > STRETCH)
		n = STRETCH;
	if (sleeps())
		now.spent = n;
	else
		work(n);
}
/* so many steps more */
static void go_on(uint32_t steps)
{
	s1.step = (s1.step + steps) & STEPS;
	s1.left += (int32_t)steps * STEP_UNITS;
	while (s1.left > 0) {
		if (waits_on())
			now.spent = idle_for(s1.left);
		else if (!quick(s1.left))
			go_slowly();
		settle();
	}
}
/* The interrupt for the console.  Once it is allowed, the line follows the flag only every LOOK steps (and when the console
 * writes to the chip), so that it does not depend on how often somebody asks something */
static int asks(void) { return s1.to_snes & REG(0x2201) & (SNES_IRQ | SNES_TILES) ? 1 : 0; }
static int may_ask(void) { return !sn.chip_irq && REG(0x2201) & (SNES_IRQ | SNES_TILES); }
static void look(int always)
{
	uint32_t at = (s1.step / LOOK + 1) * LOOK << STEP;
	int may = may_ask() && (always || asks() || !waits_on());

	if ((may || always) && !(sn.chip_waits && sn.chip_at == at))
		snes_chip_at(at);
	if (!may && sn.chip_waits)
		snes_chip_never();
}
static void ask(void)
{
	sn.chip_irq = (uint8_t)asks();
	look(0);
}
static void run(uint32_t until)
{
	uint32_t steps = (visible(until) - s1.step) & STEPS;

	if (steps > STEPS / 2)				/* the chip is ahead */
		return;
	if (now.ahead.on) {
		now.ahead.on = 0;
		if (now.ahead.irq)
			ask();
	}
	while (steps) {
		uint32_t n = steps;

		if (may_ask() && (asks() || !waits_on())) {
			n = LOOK - s1.step % LOOK;
			if (n > steps)
				n = steps;
		}
		go_on(n);
		steps -= n;
		if (s1.step % LOOK == 0 && may_ask())
			ask();
	}
}
/* A moment that it has asked for, or the end of the picture: then a state may be saved */
static void moment(uint32_t until)
{
	run(until);
	timer_now();
	if (!sn.frame_done)
		return;
	look(1);
#ifdef CPU_ASM
	if (now.live)
		raw_get(&now.st, &s1.cpu);
	memcpy(s1.iram, IRAM, sizeof(s1.iram));
#endif
}
/* The chip waits, so nothing that the console could look at changes, and it makes no difference that the chip is behind:
 * it catches up when something ends the wait, or at the end of the picture */
static int rests(void) { return waits_on() && !now.ahead.on; }
static void meet(void)		/* before the console looks */
{
	if (!rests())
		run(sn.clock);
}
static void wake(void)		/* the end of a reset */
{
	ref_t *c = &s1.cpu;

	memset(c, 0, sizeof(*c));
	c->e = 1;
	c->p = FM | FX | FI;
	c->s = 0x1fc;
	c->pc = (uint16_t)reg16(0x2203);
	s1.nmi = s1.seen = 0;
}

/* ---------------------------------------------------------------- the console's side */

static int vector(uint32_t a)
{
	run(sn.clock);
	if ((a & ~1u) == 0xffea && REG(0x2209) & 0x10)
		return REG(0x220c + (a & 1));
	if ((a & ~1u) == 0xffee && REG(0x2209) & 0x40)
		return REG(0x220e + (a & 1));
	return -1;
}
/* the ROM is plain memory for the console.  The BW-RAM is not: the chip must have caught up before each access */
static uint8_t *place(uint32_t a, int write)
{
	uint32_t bank = a >> 16;

	if (bank == 0x7e || bank == 0x7f || (!(bank & 0x40) && (a & 0xffff) < 0x2000))
		return AS_USUAL;
	if (write || (bank < 0xc0 && (bank & 0x40 || !(a & 0x8000))))
		return NULL;
	return (uint8_t *)(uintptr_t)cart_rom(rom_at(a));
}
static int value(uint32_t a)
{
	uint32_t o = a & 0xffff;

	if ((a & 0x40f800) == 0x3000)
		return IRAM[o & 0x7ff];
	if (a & 0x800000 && a & 0x400000)
		return -1;
	if (a & 0x400000)
		return a >= 0x500000 ? -1 : s1.converts ? tile_read(a) : cart.sram_size ? bw_read(a & 0x3ffff, 0) : -1;
	if (o >= 0x8000)
		return -1;
	if (o >= 0x6000)
		return cart.sram_size ? bw_read((uint32_t)(REG(0x2224) & 31) << 13 | (o & 0x1fff), 0) : -1;
	if (o == 0x2300)
		return s1.to_snes | (REG(0x2209) & 0x5f);
	return -1;
}
/* a byte that the console finds */
static int seen(uint32_t a)
{
	if (now.ahead.on)
		for (unsigned i = 0; i < now.far.n; i++)
			if (now.far.a[i] == a)
				return now.far.is[i];
	return value(a);
}
static int read(uint32_t a)
{
	meet();
	return seen(a);
}
/* are these some of them? */
static int known(const chip_byte_t *these, unsigned n)
{
	while (n--) {
		unsigned i = 0;

		while (i < now.far.n && (now.far.a[i] != these[n].a || now.far.is[i] != these[n].is))
			i++;
		if (i == now.far.n)
			return 0;
	}
	return 1;
}
/* so many bytes of the BW-RAM from a on, or NULL if they are not in one piece there */
static const uint8_t *bw_piece(uint32_t a, unsigned n)
{
	uint32_t o = a & 0xffff, size = 0x10000 - o;

	if ((a & 0xf00000) == 0x400000)
		a &= 0x3ffff;
	else if (!(a & 0x400000) && (a & 0xe000) == 0x6000) {
		a = (uint32_t)(REG(0x2224) & 31) << 13 | (o & 0x1fff);
		size = 0x8000 - o;
	} else
		return NULL;
	if (s1.converts || n > size || !cart.sram_size || (a & (cart.sram_size - 1)) + n > cart.sram_size)
		return NULL;
	return bwram(a);
}
/* while the chip waits */
static const uint8_t *still(uint32_t a, unsigned n)
{
	meet();
	if (!rests())
		return NULL;
	return (a & 0x40f800) == 0x3000 && (a & 0x7ff) + n <= 0x800 ? IRAM + (a & 0x7ff) : bw_piece(a, n);
}
/* DMA and HDMA find the BW-RAM as it is when they begin with a piece, at most a line long.  The internal memory they find
 * as it is at each byte, so there is a piece of it only while the chip waits */
static const uint8_t *copied(unsigned channel, uint32_t a, unsigned n)
{
	if (a & 0x800000 || (sn.dma_on >> channel & 1 && sn.dma[channel].param & 0x18))
		return NULL;
	if ((a & 0xf00000) == 0x400000 || (a & 0xc0e000) == 0x6000) {
		meet();
		return bw_piece(a, n);
	}
	return still(a, n);
}
/* do all the places of far hold their bytes? */
static int same(void)
{
	for (unsigned i = 0; i < now.far.n; i++)
		if ((now.far.place[i] ? *now.far.place[i] : value(now.far.a[i])) != now.far.is[i])
			return 0;
	return 1;
}
/* where the console finds this byte, if it is memory */
static const uint8_t *whereabouts(uint32_t a)
{
	if ((a & 0x40f800) == 0x3000)
		return IRAM + (a & 0x7ff);
	if (a & 0x400000)
		return a < 0x500000 ? bwram(a & 0x3ffff) : NULL;
	return (a & 0xe000) == 0x6000 ? bwram((uint32_t)(REG(0x2224) & 31) << 13 | (a & 0x1fff)) : NULL;
}
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	uint32_t until, most;

	if (!rests()) {
		run(sn.clock);
		if (now.ahead.on) {				/* that is known already */
			return known(these, n) ? (s1.step << STEP) - sn.clock : 0;
		}
	}
	if (n > 4 || s1.converts)
		return 0;
	for (unsigned i = 0; i < n; i++) {
		now.far.a[i] = these[i].a;
		now.far.is[i] = these[i].is;
		now.far.place[i] = whereabouts(these[i].a);
	}
	now.far.n = n;
	if (!same())
		return 0;
	if (rests())				/* and as long as that, the chip has nothing to do */
		return clocks;
	most = (uint32_t)((224 - (int)sn.v) * 1364 - (int)sn.h);
	if (!sn.v || sn.v >= 224 || sn.nmitimen & 0x30 || most < clocks || !snes_hdma_apart(224 - (int)sn.v))
		most = clocks;
	until = visible(sn.clock + most);
	while (((until - s1.step - 1) & STEPS) < STEPS / 2 && !waits_on()) {
		uint32_t next = next_seen(), more = (until - s1.step) & STEPS;

		/* many of them at once, if no timer, no DMA and no interrupt can come between */
		if (may_ask() && asks() && more > LOOK - s1.step % LOOK)
			more = LOOK - s1.step % LOOK;
		if (!(REG(0x2210) & 3 || s1.dma_left || s1.nmi || irq_line()))
			now.far.steps = more - next;
		go_on(next);
		now.far.steps = 0;
		now.ahead.irq = s1.step % LOOK == 0 && may_ask() && asks();
		if (now.ahead.irq || s1.converts || !same()) {
			now.ahead.on = 1;
			look(0);
			if (now.ahead.irq)
				snes_chip_at(s1.step << STEP);
			return (s1.step << STEP) - sn.clock;
		}
	}
	if (most > clocks && s1.step != visible(sn.clock)) {
		now.ahead.on = 1;
		now.ahead.irq = 0;
	}
	look(0);
	return clocks;
}
static void bank_moved(unsigned k)
{
	snes_map_part(0xc00000 + (k << 20), 0xcfffff + (k << 20));
	fast_map(0xc00000 + (k << 20), 0xcfffff + (k << 20));
	k = (k >> 1) * 0x800000 + (k & 1) * 0x200000;
	snes_map_part(k, k + 0x1fffff);
	fast_map(k, k + 0x1fffff);
}
static void write(uint32_t a, uint8_t v)
{
	uint32_t o = a & 0xffff, at = 0;
	uint8_t *p = NULL, old;
	int memory = 1, allowed = 0;

	s1.fresh = (((sn.clock >> STEP) & ~(SEEN - 1u)) + 2 * SEEN) & STEPS;
	if (a & 0x400000 ? a < 0x500000 : o >= 0x6000 && o < 0x8000) {
		at = a & 0x400000 ? a & 0x3ffff : (uint32_t)(REG(0x2224) & 31) << 13 | (o & 0x1fff);
		p = bwram(at);
		allowed = p && bw_may(at, REG(0x2226));
	} else if ((a & 0x40f800) == 0x3000) {
		p = IRAM + (o & 0x7ff);
		allowed = REG(0x2229) >> (o >> 8 & 7) & 1;
	} else
		memory = 0;
	if (!memory || !rests() || waits_for(p))
		run(sn.clock);
	if (now.idle.round && (!memory || !rests() || waits_for(p))) {	/* else the chip does not notice */
		now.idle.round = 0;
		woken();
		look(0);
	}
	if (memory) {
		if (allowed)
			*p = v;
		return;
	}
	if (a & 0x400000)
		return;
	if (o >= 0x2231 && o <= 0x2237) {
		dma_write(o, v);
		ask();
		return;
	}
	if (o < 0x2200 || (o > 0x2208 && o < 0x2220) || o == 0x2225 || o == 0x2227 || o > 0x2229)
		return;
	old = REG(o);
	REG(o) = v;
	switch (o) {
	case 0x2200:
		home();
		if (old & STOP_RESET && !(v & STOP_RESET))
			wake();
		if (v & SA1_NMI && !(s1.to_sa1 & SA1_NMI) && REG(0x220a) & SA1_NMI)
			s1.nmi = 1;
		s1.to_sa1 |= v & (SA1_IRQ | SA1_NMI);
		break;
	case 0x2202: s1.to_snes &= (uint8_t)~v; break;
	case 0x2228: fast_window(); fast_map(0x400000, 0x5fffff); break;
	case 0x2220: case 0x2221: case 0x2222: case 0x2223:
		if (v != old)
			bank_moved(o & 3);
		break;
	}
	ask();
}
static void power(int reset)
{
	if (!reset)
		memset(IRAM, 0, sizeof(s1.iram));
	memset((uint8_t *)&s1 + sizeof(s1.iram), 0, sizeof(s1) - sizeof(s1.iram));
	REG(0x2200) = STOP_RESET;
	REG(0x2228) = 0xff;
	for (unsigned i = 0; i < 4; i++)
		REG(0x2220 + i) = (uint8_t)i;
	s1.step = s1.fresh = (sn.clock >> STEP) & ~(SEEN - 1u);
	s1.cpu.stopped = 1;
	now.live = 0;
	now.idle.round = now.ahead.on = 0;
	now.untold = 0;
#ifdef CPU_ASM
	memset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));
#endif
	fast_map(0, 0xffffff);
}
static void loaded(void)
{
	uint32_t behind = ((sn.clock >> STEP) - s1.step) & STEPS;

	if (behind > 8000 && behind < STEPS - 8000)	/* no state of ours: more than a picture away */
		s1.step = s1.fresh = (sn.clock >> STEP) & ~(SEEN - 1u);
	now.live = 0;
	now.idle.round = now.ahead.on = 0;
	now.untold = 0;
#ifdef CPU_ASM
	memset(IRAM + sizeof(s1.iram), 0, 0x2000 - sizeof(s1.iram));
	memcpy(IRAM, s1.iram, sizeof(s1.iram));
	fast_map(0, 0xffffff);
#endif
}
#ifdef CPU_ASM
static int begin(void)
{
	now.is = (sa1_t *)(void *)sn.chip;
	return fast_place();
}
#else
static int begin(void)
{
	now.is = (sa1_t *)(void *)sn.chip;
	return 1;
}
#endif
static int fits(const void *state)
{
	sa1_t s;

	memcpy(&s, state, sizeof(s));
	return s.left <= 0 && s.left > -1000 && s.dma_left >= 0 && s.dma_left <= 2 * 65536 * 8 &&
	       s.timer < DOT * (s.reg[0x10] & 0x80 ? 512u * 512 : 341u * (cart.pal ? 312 : 262)) && s.row < 16 && s.rom_bit < 1u << 26 && s.tile < 1u << 18;
}

const chip_t chip_sa1 = {
	.name = "SA-1", .state = sizeof(sa1_t), .begin = begin, .power = power, .read = read, .write = write, .run = moment,
	.place = place, .vector = vector, .fits = fits, .loaded = loaded, .asks = may_ask, .silent = silent, .dma = copied, .as_placed = 1, .whole = 1, .still = still,
};
