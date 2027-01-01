/* SPDX-License-Identifier: MIT
 *
 * cx4.c: the Cx4 of Mega Man X2 and X3, a processor (Hitachi HG51B169) that turns sprites and draws wire frames.
 *
 * Its programs are in the cartridge, so nothing of a game is here: only the processor, its memory and its ports.  A table
 * of 1,024 numbers is inside the chip.  Fullsnes has the formulas, and tables() works it out.
 *
 * Sources: Fullsnes, "SNES Cart Capcom CX4" with "I/O Ports", "Opcodes" and "Functions".  For the times, the two pages of
 * the program, the depth of the stack and the ports 7F4C-7F5F: the notes of somebody who measured a real chip, and what
 * others answered, in the NESdev forum ("Some tidbits about the Cx4", 2016-2018, topic 14647; facts only).
 * docs/snes-lessons.md, "Cx4".  cores/snes9x2005/test/cx4/hg51b.h, a small interpreter of this repository (MIT) that was
 * written for a test.  No source of an emulator was read for it.
 *
 * A program is done at once when it starts, up to a picture in advance.  The main processor sees that it runs until its
 * time is over, and gets FF from its memory until then, as on the chip.
 *
 * From those notes, where Fullsnes has a question mark: 7F48 reads the page of 7F4D/7F4E into place 0 or 1; 7F4C keeps
 * one of the two places, or both; a program that runs over the end of place 0 goes on in the next page, over the end of
 * place 1 it ends; 7F50 is 33 after power on; the memory gives FF while a program runs.
 *
 * What the descriptions leave open, and how it is done here:
 * - A product is there for the next instruction.  Fullsnes says to leave one between, and programs do.
 * - 7000-7BFF is the same memory as 6000-6BFF.
 * - Flags.  Results of sums, of logic, of shifts and of 5800 (sign) set N and Z, sums and comparisons C and V, too;
 *   nothing else sets any.  The programs of both games need no more than that.
 * - Only the lowest 5 bits of a shift count, and 25 to 31 leave the number as it is.  No program does it.
 * - The byte from outside is in "ext" as soon as 612E has asked for it.  Programs wait for it with 1C00.
 * - What the 16 registers give while a program runs: here what they had at the end.  What is written to the memory
 *   meanwhile goes there at once, so it comes after all that the program did.
 * - The lowest 9 bits of the base (7F49) do not count.
 * - An instruction that is not described ends the program: known().  So do 4400, F800 and the name 20, which only that
 *   small interpreter has.  Neither game needs one of them.
 * And what is not done:
 * - The chip takes the cartridge away from the main processor whenever it reads itself.  Here it never does.
 * - Its interrupt: both games switch it off (7F51).  And 7F53-7F5D, with which the chip can be stopped for a while.
 */
#include <math.h>
#include <stddef.h>
#include <string.h>
#include "chip.h"

typedef struct {
	/* the processor; its registers have 24 bits */
	uint32_t a, high, low, ext, rom, ram;	/* accumulator, product, what came from outside, from the table, from its memory */
	uint32_t from, base;		/* addresses: outside, and in its own memory */
	uint32_t r[16];
	uint32_t nz;			/* the last result: bit 23 is the flag N, 0 the flag Z */
	uint8_t carry, over;
	uint8_t pc, depth;		/* depth: how many calls, modulo 8 */
	uint16_t page, next;		/* 256 instructions each; next: for a far jump */
	uint32_t stack[8];		/* page << 8 | pc */
	uint16_t odd;			/* the first instruction that nobody has described: the program ended there */
	/* the two pages of the program that it holds, as addresses in the file; only their time counts */
	uint8_t now;			/* the one it is in */
	uint32_t held[2];
	/* the time.  A program runs ahead of the main processor; what it did counts as soon as it is over */
	uint8_t busy, open;		/* bit 6 of 7F5E; the program has not come to its end yet */
	uint32_t until;			/* sn.clock when that which it has done is over */
	uint32_t part;			/* and what is left of a clock */
	uint8_t port[0x40];		/* 7F40-7F7F as they were written */
	uint8_t mem[0xc00];
} cx4_t;
#define me (*(cx4_t *)(void *)sn.chip)
#define M24 0xffffffu
enum {	/* 7F40 + */
	SOURCE = 0x00, LENGTH = 0x03, TO = 0x05, COPY = 0x07, HOLD = 0x08, BASE = 0x09, LOCK = 0x0c, PAGE = 0x0d, START = 0x0f,
	WAIT = 0x10, IRQ = 0x11, STATUS = 0x1e, REGISTERS = 0x40
};
enum { SLICE = 330000 };	/* cycles, about a picture: so far at most it runs ahead */

static uint32_t table[1024];
static const uint32_t constant[16] = {
	0x000000, 0xffffff, 0x00ff00, 0xff0000, 0x00ffff, 0xffff00, 0x800000, 0x7fffff,
	0x008000, 0x007fff, 0xff7fff, 0xffff7f, 0x010000, 0xfeffff, 0x000100, 0x00feff
};

static void tables(void)	/* everything is cut off, not rounded; the little bit more is for the tangent of 45 degrees */
{
	const double degree = 3.14159265358979323846 / 256;	/* 512 of them are a circle */

	for (int i = 0; i < 256; i++) {
		table[i] = i ? 0x800000u / (unsigned)i : M24;
		table[0x100 + i] = (uint32_t)(sqrt(i) * 0x100000 + 1e-6);
	}
	for (int i = 0; i < 128; i++) {
		table[0x200 + i] = (uint32_t)(sin(i * degree) * 0x1000000 + 1e-6);
		table[0x280 + i] = (uint32_t)(asin(i / 128.0) / (128 * degree) * 0x800000 + 1e-6);
		table[0x300 + i] = (uint32_t)(tan(i * degree) * 0x10000 + 1e-6);
		table[0x380 + i] = i ? (uint32_t)(cos(i * degree) * 0x1000000 + 1e-6) : M24;
	}
}

/* ---------------------------------------------------------------- the cartridge */

/* The program counts in one row through the file, the busses in halves of banks */
static uint32_t in_file(uint32_t a) { return (a >> 16 & 0x7f) << 15 | (a & 0x7fff); }
static int in_rom(uint32_t a) { return a & 0x8000 && !(a & 0x400000); }
static uint8_t outside(uint32_t a) { return in_rom(a) ? *cart_rom(in_file(a)) : 0; }	/* there is no RAM at 70-77 */

static unsigned number(unsigned at, unsigned n)		/* n bytes of the ports, the lowest first */
{
	unsigned v = 0;

	while (n--)
		v = v << 8 | me.port[at + n];
	return v;
}
static unsigned byte_cycles(void) { return 1 + (me.port[WAIT] >> 4 & 7); }

/* ---------------------------------------------------------------- the processor */

static uint32_t sext(uint32_t v, unsigned bits) { return (v ^ 1u << (bits - 1)) - (1u << (bits - 1)); }

static uint32_t get(unsigned o)
{
	if (o >= 0x60 && o < 0x70)
		return me.r[o - 0x60];
	if (o >= 0x50 && o < 0x60)
		return constant[o - 0x50];
	switch (o) {
	case 0x00: return me.a;
	case 0x01: return me.high;
	case 0x02: return me.low;
	case 0x03: return me.ext;
	case 0x08: return me.rom;
	case 0x0c: return me.ram;
	case 0x13: return me.from;
	case 0x1c: return me.base;
	case 0x28: return me.next;
	case 0x2e: return outside(me.from);
	}
	return 0;
}
static void put(unsigned o, uint32_t v)
{
	if (o >= 0x60 && o < 0x70) {
		me.r[o - 0x60] = v;
		return;
	}
	switch (o) {
	case 0x00: me.a = v; return;
	case 0x01: me.high = v; return;
	case 0x02: me.low = v; return;
	case 0x03: me.ext = v; return;
	case 0x08: me.rom = v; return;
	case 0x0c: me.ram = v; return;
	case 0x13: me.from = v; return;
	case 0x1c: me.base = v; return;
	case 0x28: me.next = v & 0x7fff; return;
	}
}
/* the names that instructions can read (1) and write (2) */
static int named(unsigned o)
{
	if (o >= 0x50 && o < 0x70)
		return o < 0x60 ? 1 : 3;
	switch (o) {
	case 0x00: case 0x01: case 0x02: case 0x03: case 0x08: case 0x0c: case 0x13: case 0x1c: case 0x28: return 3;
	}
	return 0;
}
/* Is this instruction described, and does this file do it?  The rest ends a program: better a game without a picture than one
 * that hangs */
static int known(unsigned op)
{
	unsigned k = op >> 8 & 3, reads = named(op & 0xff) & 1;

	switch (op >> 10) {
	case 0x00: case 0x07: case 0x0f: case 0x10: case 0x3f: return 1;			/* nop, wait, ret, inc, stop */
	case 0x02: case 0x03: case 0x04: case 0x05: case 0x06: return !(op & 0x100);		/* jumps; 06, 0e: V, as skips have it */
	case 0x0a: case 0x0b: case 0x0c: case 0x0d: case 0x0e: return !(op & 0x100);
	case 0x09: return !(op & 0xfe);
	case 0x12: case 0x14: case 0x20: case 0x22: case 0x24: case 0x28: case 0x2a: case 0x2c: case 0x2e: return (int)reads;
	case 0x13: case 0x15: case 0x21: case 0x23: case 0x25: case 0x29: case 0x2b: case 0x2d: case 0x2f: return 1;
	case 0x16: return k == 1 || k == 2;
	case 0x18: return reads || op == 0x612e;
	case 0x19: return 1;
	case 0x1a: case 0x3a: return k < 3 && reads;
	case 0x1b: case 0x3b: return k < 3;
	case 0x1c: return !k && reads;
	case 0x1d: return 1;
	case 0x1e: return k < 2 && reads;
	case 0x1f: return k < 2;
	case 0x26: case 0x30: case 0x32: case 0x34: case 0x36: return !k && reads;
	case 0x27: case 0x31: case 0x33: case 0x35: case 0x37: return !k;
	case 0x38: return k < 2 && named(op & 0xff) & 2;
	case 0x3c: return !k && named(op & 0xff) == 3;
	}
	return 0;
}

static uint32_t result(uint32_t v) { return me.nz = v & M24; }
static uint32_t add(uint32_t x, uint32_t y)
{
	uint32_t sum = x + y;

	me.carry = (uint8_t)(sum >> 24);
	me.over = (uint8_t)(((x ^ sum) & (y ^ sum)) >> 23 & 1);
	return result(sum);
}
static uint32_t sub(uint32_t x, uint32_t y)
{
	me.carry = x >= y;		/* off if something was borrowed */
	me.over = (uint8_t)(((x ^ y) & (x ^ (x - y))) >> 23 & 1);
	return result(x - y);
}
static unsigned shift(uint32_t by) { return (by & 31) > 24 ? 0 : by & 31; }
static uint8_t *memory(uint32_t a)	/* 12 bits; nothing is at C00-FFF */
{
	static uint8_t none;

	none = 0;
	a &= 0xfff;
	return a < sizeof(me.mem) ? me.mem + a : &none;
}

/* The page of the program at this place in the file is wanted.  It is one of the two that the chip holds, or is read into
 * this one of them (0 or 1), or into the other if this one is locked.  Gives the cycles.  If both are, the program ends */
static uint32_t turn(uint32_t file, unsigned into)
{
	if (me.held[me.now] == file)
		return 0;
	if (me.held[me.now ^ 1] == file) {
		me.now ^= 1;
		return 0;
	}
	if (me.port[LOCK] >> into & 1)
		into ^= 1;
	if (me.port[LOCK] >> into & 1) {
		me.open = 0;
		return 0;
	}
	me.held[into] = file;
	me.now = (uint8_t)into;
	return 512 * byte_cycles();
}
/* Where it begins in the file.  The lowest 9 bits of the base are left out: then no page lies over the end of the file */
static uint32_t begins(unsigned page) { return (in_file(number(BASE, 3)) & ~511u) + page * 512; }

#ifdef CPU_ASM			/* the core with its fast parts: they are for the console's processor only */
#include "cx4_mips.h"
#endif

/* The program goes on for so many cycles, or a little more: it stops behind a jump to a smaller address, behind a return, or
 * when another page begins.  Gives how many cycles it were */
static uint32_t go(uint32_t cycles)
{
	const uint8_t *code = cart_rom(me.held[me.now]);
	uint32_t n = 0, ready = 0;	/* ready: the cycle in which the byte from outside is there */
	int look = 1;			/* the program has jumped to here, or begins */

	while (me.open) {
		unsigned op, kind, k, o, pc, page = me.page, jump = 0, call = 0;
		uint32_t x, y;

#ifdef CPU_ASM
		const uint32_t *fast = n < ready ? NULL : compiled(look);

		if (fast) {
			uint64_t end = enter(fast, (int32_t)(cycles - n), &me);
			unsigned why = (unsigned)(end >> 32);

			n = cycles - (uint32_t)end;
			ready = 0;
			look = why != RARE;
			if (why == PAUSE)
				break;
			if (why == END)
				me.open = 0;
			if (why == FAR_AWAY) {
				n += turn(begins(me.page), me.now ^ 1u);
				if (n >= cycles)
					break;
			}
			code = cart_rom(me.held[me.now]);
			if (why != RARE)
				continue;
			page = me.page;
		}
#endif
		op = code[me.pc * 2] | (unsigned)code[me.pc * 2 + 1] << 8;
		kind = op >> 10;
		k = op >> 8 & 3;
		o = op & 0xff;
		pc = me.pc + 1u;
		x = me.a << (k == 3 ? 16 : k == 2 ? 8 : k) & M24;
		y = kind & 1 ? o : get(o);
		look = 0;
		n++;
		if (!known(op)) {
			me.odd = (uint16_t)op;
			me.open = 0;
			break;
		}
		switch (kind) {
		case 0x02: jump = 1; break;
		case 0x03: jump = !me.nz; break;
		case 0x04: jump = me.carry; break;
		case 0x05: jump = me.nz >> 23; break;
		case 0x06: jump = me.over; break;
		case 0x07: n = n > ready ? n : ready; break;
		case 0x09:
			if ((k == 0 ? me.over : k == 1 ? me.carry : k == 2 ? !me.nz : me.nz >> 23) == (o & 1)) {
				pc++;
				n++;
			}
			break;
		case 0x0a: jump = call = 1; break;
		case 0x0b: jump = call = !me.nz; break;
		case 0x0c: jump = call = me.carry; break;
		case 0x0d: jump = call = me.nz >> 23; break;
		case 0x0e: jump = call = me.over; break;
		case 0x0f:
			me.depth = (me.depth - 1) & 7;
			page = me.stack[me.depth] >> 8 & 0x7fff;
			pc = me.stack[me.depth] & 0xff;
			n += 2;
			look = 2;
			break;
		case 0x10: me.from = (me.from + 1) & M24; break;
		case 0x12: case 0x13: sub(y, x); break;
		case 0x14: case 0x15: sub(x, y); break;
		case 0x16: me.a = result(sext(me.a & (k == 1 ? 0xff : 0xffff), k * 8)); break;
		case 0x18: case 0x19:
			if (k == 0)
				me.a = y;
			else if (k == 1)
				me.ext = y;
			else if (k == 2)
				me.from = y;
			else
				me.next = y & 0x7fff;
			if (op == 0x612e) {
				me.ext = outside(me.from);
				ready = n - 1 + byte_cycles();
#ifdef CPU_ASM
				saw(me.from);
#endif
			}
			break;
		case 0x1a: case 0x1b:
			me.ram = (me.ram & ~(0xffu << k * 8)) | (uint32_t)*memory(kind & 1 ? me.base + o : y) << k * 8;
			break;
		case 0x1c: me.rom = table[y & 0x3ff]; break;
		case 0x1d: me.rom = table[op & 0x3ff]; break;
		case 0x1e: case 0x1f:
			me.next = (uint16_t)(k ? (me.next & 0xff) | (y & 0x7f) << 8 : (me.next & 0x7f00) | (y & 0xff));
			break;
		case 0x20: case 0x21: me.a = add(x, y); break;
		case 0x22: case 0x23: me.a = sub(y, x); break;
		case 0x24: case 0x25: me.a = sub(x, y); break;
		case 0x26: case 0x27: {
			int64_t p = (int64_t)(int32_t)sext(me.a, 24) * (int32_t)sext(y, 24);

			me.low = (uint32_t)p & M24;
			me.high = (uint32_t)(p >> 24) & M24;
			break;
		}
		case 0x28: case 0x29: me.a = result(~(x ^ y)); break;
		case 0x2a: case 0x2b: me.a = result(x ^ y); break;
		case 0x2c: case 0x2d: me.a = result(x & y); break;
		case 0x2e: case 0x2f: me.a = result(x | y); break;
		case 0x30: case 0x31: me.a = result(x >> shift(y)); break;
		case 0x32: case 0x33: me.a = result((uint32_t)((int32_t)sext(x, 24) >> shift(y))); break;
		case 0x34: case 0x35: me.a = result(x >> shift(y) | x << (24 - shift(y))); break;
		case 0x36: case 0x37: me.a = result(x << shift(y)); break;
		case 0x38: put(o, k ? me.ext : me.a); break;
		case 0x3a: case 0x3b: *memory(kind & 1 ? me.base + o : y) = (uint8_t)(me.ram >> k * 8); break;
		case 0x3c: put(o, me.a); me.a = y; break;
		case 0x3f: me.open = 0; break;
		}
		if (jump) {
			if (call) {
				me.stack[me.depth] = ((uint32_t)page << 8) + pc;
				me.depth = (me.depth + 1) & 7;
			}
			if (op & 0x200)
				page = me.next;
			look = op & 0x200 || o < pc ? 2 : 1;
			pc = o;
			n += 2;
		} else if (pc > 0xff) {		/* on into the next page; behind the second one of the two it ends */
			page = (page + 1) & 0x7fff;
			if (me.now)
				me.open = 0;
			look = 2;
		}
		me.pc = (uint8_t)pc;
		if (page != me.page && me.open) {
			n += turn(begins(page), me.now ^ 1u);
			me.page = (uint16_t)page;
			code = cart_rom(me.held[me.now]);
		}
		if (look == 2 && n >= cycles)
			break;
	}
	return n;
}

/* ---------------------------------------------------------------- the time and the ports */

/* what it has just begun lasts so many of its cycles, 20 million a second */
static void lasts(uint32_t cycles)
{
	uint64_t n = (uint64_t)cycles * (cart.pal ? 2128137 : 2147727) + me.part;

	me.until += (uint32_t)(n / 2000000);
	me.part = (uint32_t)(n % 2000000);
}
static void run(uint32_t clock)
{
	while (me.busy && (int32_t)(clock - me.until) >= 0) {
		if (me.open)
			lasts(go(SLICE));
		else
			me.busy = 0;
	}
}
static void begin(uint32_t cycles)
{
	me.busy = 1;
	me.until = sn.clock;
	me.part = 0;
	lasts(cycles);
}
static void copy(void)			/* from the cartridge to its memory; what else the ports could mean is not done */
{
	uint32_t from = number(SOURCE, 3), n = number(LENGTH, 2), to = number(TO, 2);

	begin(n * byte_cycles());
	while (n) {
		uint32_t part = 0x8000 - (from & 0x7fff);	/* lies in one piece in the cartridge */

		if (part > n)
			part = n;
		if (!(cart.size & 0x7fff) && (to & 0xf000) == 0x6000 && (to & 0xfff) + part <= sizeof(me.mem) && in_rom(from))
			memcpy(me.mem + (to & 0xfff), cart_rom(in_file(from)), part);
		else
			for (uint32_t i = 0; i < part; i++)
				if (((to + i) & 0xe000) == 0x6000)
					*memory(to + i) = outside(from + i);
		n -= part;
		from += part;
		to += part;
	}
}

/* 6000-7FFF in the banks 00-3F and 80-BF, and where another cartridge has RAM */
static int is_its_own(uint32_t a) { return (a & 0x40e000) == 0x6000; }
static int is_no_ram(uint32_t a) { return (a & 0x788000) == 0x700000; }

static int from_bus(uint32_t a)
{
	unsigned o = a & 0x1fff;

	if (!is_its_own(a))
		return is_no_ram(a) ? 0 : -1;
	run(sn.clock);
	if (o < 0x1f40)
		return me.busy ? 0xff : (o & 0xfff) < sizeof(me.mem) ? me.mem[o & 0xfff] : -1;
	o -= 0x1f40;
	if (o >= 0x13 && o < 0x20)
		return me.busy << 6;
	if (o < REGISTERS)
		return me.port[o];
	o &= 0x3f;
	return o < 48 ? (uint8_t)(me.r[o / 3] >> o % 3 * 8) : 0;
}
static void to_bus(uint32_t a, uint8_t v)
{
	unsigned o = a & 0x1fff;

	if (!is_its_own(a))
		return;
	run(sn.clock);
	if (o < 0x1f40) {
		*memory(o) = v;
		return;
	}
	o -= 0x1f40;
	if (o >= REGISTERS) {
		o &= 0x3f;
		if (o < 48) {
			uint32_t *r = &me.r[o / 3];

			*r = (*r & ~(0xffu << o % 3 * 8)) | (uint32_t)v << o % 3 * 8;
		}
		return;
	}
	me.port[o] = v;
	if (me.busy)			/* it does not listen */
		return;
	if (o == COPY)
		copy();
	else if (o == HOLD) {
		me.held[v & 1] = begins(number(PAGE, 2) & 0x7fff);
		begin(512 * byte_cycles());
	} else if (o == START) {
		me.page = number(PAGE, 2) & 0x7fff;
		me.pc = v;
		me.open = 1;
		begin(turn(begins(me.page), 0));
		lasts(go(SLICE));
	}
}

/* nothing that can be read changes before the program or the copy is over */
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	while (n--)
		if (from_bus(these[n].a) != these[n].is)
			return 0;
	return me.busy && me.until - sn.clock < clocks ? me.until - sn.clock : clocks;
}
static uint8_t *place(uint32_t a, int write)
{
	(void)write;
	return is_its_own(a) || is_no_ram(a) ? NULL : AS_USUAL;
}
/* Bytes of its memory, as read() would give them one by one.  Nothing changes there before the program or the copy is over */
static const uint8_t *still(uint32_t a, unsigned n)
{
	unsigned o = a & 0xfff;

	if (!is_its_own(a) || (a & 0x1fff) >= 0x1f40 || o + n > sizeof(me.mem))
		return NULL;
	run(sn.clock);
	return me.busy ? NULL : me.mem + o;
}
static const uint8_t *dma(unsigned channel, uint32_t a, unsigned n)	/* only upwards */
{
	return sn.dma[channel].param & 0x18 ? NULL : still(a, n);
}
static int vector(uint32_t a)
{
	run(sn.clock);
	return me.busy ? me.port[0x20 + (a & 0x1f)] : -1;
}

static int ready(void)
{
	cart.sram_size = 0;
	cart.battery = 0;
	tables();
#ifdef CPU_ASM
	make_room();
#endif
	return 1;
}
static void power(int reset)			/* the memory keeps what it had */
{
	(void)reset;
	memset(&me, 0, offsetof(cx4_t, mem));
	me.nz = 1;
	me.held[0] = me.held[1] = ~0u;
	me.port[WAIT] = 0x33;		/* 3 wait states for the cartridge and for RAM */
}
static int fits(const void *state)
{
	const cx4_t *c = state;

	return c->depth < 8 && c->now < 2 && !(c->page >> 15) && c->part < 2000000 && !(c->open && c->held[c->now] & 511);
}

const chip_t chip_cx4 = {
	.name = "Cx4", .state = sizeof(cx4_t), .begin = ready, .power = power, .read = from_bus, .write = to_bus, .run = run,
	.place = place, .vector = vector, .dma = dma, .as_placed = 1, .whole = 1, .still = still, .silent = silent, .fits = fits
};
