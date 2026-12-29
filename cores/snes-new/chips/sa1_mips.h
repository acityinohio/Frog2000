/* SPDX-License-Identifier: MIT
 *
 * chips/sa1_mips.h: the SA-1 on the fast 65816 (cpu_mips.py), the same code that the console's own processor runs on.
 * sa1.c includes it when CPU_ASM is set.  What the assembly knows hangs on one block of registers, so the chip has its
 * own block, its own map of the memory and its own functions for what is no plain memory.  It does the same as cpu.h with
 * the bus of sa1.c, unit by unit.
 *
 * The internal memory lies at a round address outside of the state while the chip runs, because the assembly finds
 * the direct page and the stack by adding.  So the rest of its 8 KiB, 0800-1FFF, is memory here, which sa1.c and a console do
 * not have: a program that writes there and reads it again finds it.  It is in no state, and is 0 after one.
 *
 * No source of an emulator was read for it.
 */
#include <stdlib.h>
#include "../cpu_raw.h"

extern char cpu_mips_tables[], cpu_mips_run[];
static struct cpu_mips st;
static uint32_t *map;		/* 2048 pages to read, 2048 to write: place | CODE | units, or 0: ask C */
static uint8_t *none;		/* where the assembly finds what C read, and may write */

static uint32_t fast_in(uint32_t), fast_in2(uint32_t), fast_out(uint32_t, uint32_t), fast_out2(uint32_t, uint32_t), fast_down2(uint32_t, uint32_t);
static void fast_leave(void) { }

static int fast_place(void)
{
	enum { ROUND = 0x20000, MAP = 0x2000, NONE = 0x6000, ALL = NONE + 0x2002 };
	static const uint8_t no_time[256];
	uint8_t *p;

	if (IRAM)
		return 1;
	if (!(p = calloc(1, ALL + ROUND)))
		return 0;
	IRAM = p = (uint8_t *)(((uintptr_t)p + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	map = (uint32_t *)(void *)(p + MAP);
	none = p + NONE;
	st.f_rd8 = (uint32_t)(uintptr_t)fast_in;
	st.f_rd16 = (uint32_t)(uintptr_t)fast_in2;
	st.f_wr8 = (uint32_t)(uintptr_t)fast_out;
	st.f_wr16 = (uint32_t)(uintptr_t)fast_out2;
	st.f_wd16 = (uint32_t)(uintptr_t)fast_down2;
	st.f_out = (uint32_t)(uintptr_t)fast_leave;
	st.time = (uint32_t)(uintptr_t)no_time;
	st.stop = 1;
	return 1;
}

/* ---------------------------------------------------------------- the map */

static void home(void)
{
	if (live)
		raw_get(&st, &s1.cpu);
	live = 0;
}
static int no_irq(void) { return (live ? (int)st.ifl : s1.cpu.p) & FI; }

static uint32_t plain(const uint8_t *p, unsigned units)
{
	uint32_t a = (uint32_t)(uintptr_t)p;

	return p && !(a & 0x1fff) && a >> 31 ? a | units : 0;
}
static uint32_t fast_bwram(uint32_t at, int write)	/* 8 KiB */
{
	if (cart.sram_size < 0x2000 || (write && !(REG(0x2227) & 0x80) && (at & 0x3ffff) < 256u << (REG(0x2228) & 15)))
		return 0;
	return plain(bwram(at), SLOW);
}
static uint32_t fast_page(uint32_t a, int write)
{
	uint32_t bank = a >> 16, o = a & 0xffff;

	if (bank >= 0xc0 || (!(bank & 0x40) && o >= 0x8000))
		return write ? 0 : plain(cart_rom(rom_at(a)), BYTE);
	if (bank & 0x40)
		return bank & 0x20 ? 0 : fast_bwram(a & 0xfffff, write);
	if (!o)
		return write && REG(0x222a) != 0xff ? 0 : plain(IRAM, BYTE);
	return o == 0x6000 && !(REG(0x2225) & 0x80) ? fast_bwram((uint32_t)(REG(0x2225) & 31) << 13, write) : 0;
}
static void fast_map(uint32_t first, uint32_t last)
{
	int window = first == 0x006000;		/* only 6000-7FFF of each bank */

	home();

	for (uint32_t i = first >> 13; i <= last >> 13; i += window ? 8 : 1) {
		if (window && i & 0x200)
			continue;
		map[i] = fast_page(i << 13, 0);
		map[i + 2048] = fast_page(i << 13, 1);
	}
	if (window)
		return;
	for (uint32_t i = first >> 13; i <= last >> 13; i += 4)
		if (map[i] && map[i + 1] == map[i] + 0x2000 && map[i + 2] == map[i] + 0x4000 && map[i + 3] == map[i] + 0x6000)
			for (unsigned k = 0; k < 4; k++)
				map[i + k] |= CODE;
		else if (!(i & 0x204) && map[i])	/* the internal memory */
			map[i] |= CODE;
}

/* ---------------------------------------------------------------- waiting */

/* A loop of two instructions that only waits for a place in memory: LDA LDX LDY CMP CPX CPY BIT, and a branch back to it.
 * If the registers are as such a round leaves them, all rounds are the same until somebody writes to the chip or an
 * interrupt comes.  Then only the time goes on: idle_for().  Finds such a loop at the program counter */
static int waits(void)
{
	const ref_t *c = &s1.cpu;
	uint32_t e = map[((uint32_t)c->pb << 16 | c->pc) >> 13], a, v, r, sign, units = e & 15;
	const uint8_t *op = (const uint8_t *)(uintptr_t)(e & ~8191u) + (c->pc & 8191);
	unsigned o = op[0], length, back = 0, acc, p;

	if ((o & 0x1f) == 0x10 && op[1] >= 0xfa && op[1] <= 0xfc) {	/* it is at the branch */
		back = 254u - op[1];
		if (back > (c->pc & 8191u))
			return 0;
		op -= back;
		o = op[0];
	}
	switch (o) {
	case 0xa5: case 0xc5: case 0x24: case 0xa6: case 0xa4: case 0xe4: case 0xc4: length = 2; break;
	case 0xad: case 0xcd: case 0x2c: case 0xae: case 0xac: case 0xec: case 0xcc: length = 3; break;
	case 0xaf: case 0xcf: length = 4; break;
	default: return 0;
	}
	if (op[length + 1] != 254 - length || (op[length] & 0x1f) != 0x10 || (back && back != length))
		return 0;
	acc = o & 1 || (o & 0xf7) == 0x24;
	if (length == 2)
		a = (uint16_t)(c->d + op[1]);
	else
		a = op[1] | (uint32_t)op[2] << 8 | (uint32_t)(length == 3 ? c->db : op[3]) << 16;
	e = map[a >> 13];
	if (!e || (a & 0x1fff) == 0x1fff)
		return 0;
	v = ((const uint8_t *)(uintptr_t)(e & ~8191u))[a & 0x1fff];
	idle.first = (int32_t)(length * units + (e & 15) + (length == 2 && c->d & 0xff ? IDLE : 0));
	r = acc ? c->a : (o & 0xf) == 6 || (o & 0xf) == 0xe || o == 0xe4 || o == 0xec ? c->x : c->y;
	sign = 0x80;
	if (!(c->p & (acc ? FM : FX))) {
		v |= (uint32_t)((const uint8_t *)(uintptr_t)(e & ~8191u))[(a & 0x1fff) + 1] << 8;
		idle.first += (int32_t)(e & 15);
		sign = 0x8000;
	} else
		r &= 0xff;
	if ((o & 0xf7) == 0x24)
		p = (v & sign ? FN : 0) | (v & sign >> 1 ? FV : 0) | (v & r ? 0 : FZ) | (c->p & FC);
	else if (o >= 0xc0)
		p = ((r - v) & sign ? FN : 0) | (r == v ? FZ : 0) | (r >= v ? FC : 0) | (c->p & FV);
	else if (r == v)
		p = (v & sign ? FN : 0) | (v ? 0 : FZ) | (c->p & (FC | FV));
	else
		return 0;
	o = op[length];
	if (p != (c->p & (FN | FV | FZ | FC)) ||
	    !(p & (o >> 6 == 0 ? FN : o >> 6 == 1 ? FV : o >> 6 == 2 ? FC : FZ)) != !(o >> 5 & 1))
		return 0;
	idle.at = (uint16_t)(c->pc - back);
	idle.branch = (uint16_t)(idle.at + length);
	idle.round = idle.first + (int32_t)(2 * units) + IDLE;
	return 1;
}

/* ---------------------------------------------------------------- what the assembly calls */

/* the byte that was on the bus before: the last one of the instruction, or of the pointer */
static uint8_t last_byte(uint32_t a)
{
	const uint8_t *pc = (const uint8_t *)(uintptr_t)st.pc;

	switch (pc[0] & 31) {
	case 0x0c: case 0x0d: case 0x0e: case 0x19: case 0x1c: case 0x1d: case 0x1e: return pc[2];
	case 0x0f: case 0x1f: return pc[3];
	case 0x04: case 0x05: case 0x06: case 0x14: case 0x15: case 0x16: return pc[1];	/* 15 16: not asked yet */
	case 0x07: return (uint8_t)(a >> 16);
	case 0x17: return (uint8_t)((a - st.y) >> 16);
	case 0x11: case 0x13: return (uint8_t)((a - st.db - st.y) >> 8);
	default: return (uint8_t)((a - st.db) >> 8);	/* 01 12 */
	}
}
/* st.cy: the units that are left, less one.  When it falls below 0, the assembly leaves after the instruction */
static uint32_t in(uint32_t a, unsigned n)
{
	uint32_t to = a & 0x1fff;

	if (n == 2 && (a & 0x40ffff) == 0x2306) {	/* 2306: a result of the arithmetic, at any time */
		none[to] = (uint8_t)s1.sum;
		none[to + 1] = (uint8_t)(s1.sum >> 8);
		return (uint32_t)(uintptr_t)none | BYTE;
	}
	spent = due - 1 - (int32_t)st.cy;
	bus = last_byte(a);
	none[to] = own_bus_read(a & 0xffffff);
	if (n == 2)
		none[to + 1] = own_bus_read((a + 1) & 0xffffff);
	st.cy = (uint32_t)(due - 1 - spent);
	return (uint32_t)(uintptr_t)none;		/* and no units: they are counted already */
}
static uint32_t out(uint32_t a, uint32_t v, unsigned n, int down)
{
	if (n == 2 && !down && (a & 0x40fffd) == 0x2251) {		/* its numbers */
		REG(a & 0xffff) = (uint8_t)v;
		REG((a & 0xffff) + 1) = (uint8_t)(v >> 8);
		if (a & 2)
			calculate();
		return (uint32_t)(uintptr_t)none | BYTE;
	}
	spent = due - 1 - (int32_t)st.cy;
	if (down)
		own_bus_write((a + 1) & 0xffffff, (uint8_t)(v >> 8));
	own_bus_write(a & 0xffffff, (uint8_t)v);
	if (n == 2 && !down)
		own_bus_write((a + 1) & 0xffffff, (uint8_t)(v >> 8));
	if (again)
		due = spent;
	st.cy = (uint32_t)(due - 1 - spent);
	return (uint32_t)(uintptr_t)none;
}
static uint32_t fast_in(uint32_t a) { return in(a, 1); }
static uint32_t fast_in2(uint32_t a) { return in(a, 2); }
static uint32_t fast_out(uint32_t a, uint32_t v) { return out(a, v, 1, 0); }
static uint32_t fast_out2(uint32_t a, uint32_t v) { return out(a, v, 2, 0); }
static uint32_t fast_down2(uint32_t a, uint32_t v) { return out(a, v, 2, 1); }

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
/* MVN and MVP between plain memory: as many bytes as there is time for.  0: it is something else */
static int move(void)
{
	ref_t *c = &s1.cpu;
	uint32_t code = map[((uint32_t)c->pb << 16 | c->pc) >> 13], src, dst, n, units;
	const uint8_t *op = (const uint8_t *)(uintptr_t)(code & ~8191u) + (c->pc & 8191), *from;
	uint8_t *to;
	int up;

	if (!(code & CODE) || c->p & FX || (c->pc & 8191) > 8189 || (op[0] != 0x54 && op[0] != 0x44))
		return 0;
	up = op[0] == 0x54;
	src = map[(uint32_t)op[2] << 3 | c->x >> 13];
	dst = map[2048 + ((uint32_t)op[1] << 3 | c->y >> 13)];
	if (!src || !dst || !((dst ^ code) >> 13))
		return 0;
	units = 3 * (code & 15) + (src & 15) + (dst & 15) + 12;		/* of a byte */
	n = least(((uint32_t)(due - spent) + units - 1) / units, c->a + 1u);
	n = least(n, up ? 8192u - (c->x & 8191) : (c->x & 8191) + 1u);
	n = least(n, up ? 8192u - (c->y & 8191) : (c->y & 8191) + 1u);
	spent += (int32_t)(n * units);
	from = (const uint8_t *)(uintptr_t)(src & ~8191u) + (c->x & 8191);
	to = (uint8_t *)(uintptr_t)(dst & ~8191u) + (c->y & 8191);
	c->db = op[1];
	c->x = (uint16_t)(up ? c->x + n : c->x - n);
	c->y = (uint16_t)(up ? c->y + n : c->y - n);
	c->a = (uint16_t)(c->a - n);
	if (c->a == 0xffff)
		c->pc = (uint16_t)(c->pc + 3);
	if (up)
		while (n--)
			*to++ = *from++;
	else
		while (n--)
			*to-- = *from--;
	return 1;
}
/* could that be such a loop? */
static int looks(const uint8_t *op)
{
	unsigned o = op[0];

	return ((o & 0x1f) == 0x10 && op[1] >= 0xfa && op[1] <= 0xfc) || ((o & 0x1c) == 0x04 && op[3] == 0xfc) ||
	       ((o & 0x1c) == 0x0c && (op[4] == 0xfb || op[5] == 0xfa));
}
/* Goes on until the time is over or an instruction comes that is not in the assembly.  0: this one is not */
static int fast(void)
{
	ref_t *c = &s1.cpu;

	/* pcb 0: it is where no program can run on */
	if (!live || !st.pcb || st.ifl & FD || REG(0x222a) != 0xff || looks((const uint8_t *)(uintptr_t)st.pc)) {
		home();
		if (c->e | (c->p & FD) || c->s < 0x20 || c->s > 0x7ff || (c->d > 0x700 && c->d < CPU_SLOW_D) || REG(0x222a) != 0xff ||
		    !(map[((uint32_t)c->pb << 16 | c->pc) >> 13] & CODE))
			return 0;
		if (waits()) {
			spent += idle_for(due - spent);
			return 1;
		}
		raw_put(&st, c, map, (uint32_t)(uintptr_t)IRAM, cpu_tables());
	}
	st.cy = (uint32_t)(due - 1 - spent);
	live = 0;				/* now they are in registers */
	((void (*)(struct cpu_mips *))(uintptr_t)(cpu_tables() + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
	live = 1;
	spent = due - 1 - (int32_t)st.cy;
	return 1;
}
