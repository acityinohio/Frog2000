/* SPDX-License-Identifier: MIT
 *
 * chips/sa1_mips.h: the SA-1 on the fast 65816 (cpu_mips.py), the same code that the console's own processor runs on.
 * sa1.c includes it when CPU_ASM is set.  What the assembly knows hangs on one block of registers, so the chip has its
 * own block, its own map of the memory and its own functions for what is no plain memory.  It does the same as cpu.h with
 * the bus of sa1.c, unit by unit.
 *
 * The internal memory lies at a round address outside of the state while the chip runs, because the assembly finds
 * the direct page and the stack by adding.  It must stand alone in its 8 KiB: what a program writes to 0800-1FFF goes there
 * and is not looked at, except by a program with its direct page or its stack there, which has no memory on a console.
 *
 * No source of an emulator was read for it.
 */
#include <stdlib.h>
#include "cpu_mips_regs.h"

enum { CODE = 16 };		/* in the map: a program can run on to the end of this half of the bank */
extern char cpu_mips_tables[], cpu_mips_run[];
static struct cpu_mips st;
static uint32_t *map;		/* 2048 pages to read, 2048 to write: place | CODE | units, or 0: ask C */
static uint8_t *none;		/* where the assembly finds what C read, and may write */

static uint32_t fast_in(uint32_t), fast_in2(uint32_t), fast_out(uint32_t, uint32_t), fast_out2(uint32_t, uint32_t), fast_down2(uint32_t, uint32_t);
static void fast_leave(void) { }
static uint32_t tables(void) { return (uint32_t)(uintptr_t)sn.wram - 0x80000; }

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

/* ---------------------------------------------------------------- the registers, here and there */

static void from_raw(ref_t *c)
{
	unsigned m = st.t >> CPU_STRIDE & 3;

	c->p = (uint8_t)(m << 4 | st.ifl | st.cf | st.nz >> 31 << 7 | st.vf >> 31 << 6 | (!st.nz || st.nz & 1) << 1);
	c->a = (uint16_t)(m & 2 ? st.a | st.b : st.a);
	c->x = (uint16_t)st.x;
	c->y = (uint16_t)st.y;
	c->s = (uint16_t)st.sp;
	c->d = (uint16_t)st.d;
	c->db = (uint8_t)(st.db >> 16);
	c->pb = (uint8_t)st.pb;
	c->pc = (uint16_t)(st.pc - st.pcb);
}
static void to_raw(const ref_t *c)
{
	uint32_t e = map[((uint32_t)c->pb << 16 | c->pc) >> 13], units = e & 15, low = (uint32_t)(uintptr_t)IRAM;

	st.pc = (e & ~8191u) | (c->pc & 8191);
	st.pcb = st.pc - c->pc;
	st.jb = c->pc & 0x8000 ? st.pcb : 0;
	st.pb = c->pb;
	st.a = c->p & FM ? c->a & 0xff : c->a;
	st.b = c->a & 0xff00;
	st.x = c->x;
	st.y = c->y;
	st.sp = low + c->s;
	st.d = c->d;
	st.dp = low + c->d;
	st.db = (uint32_t)c->db << 16;
	st.nz = (c->p & FN ? 1u << 31 : 0) | (c->p & FZ ? 1 : 2);
	st.vf = c->p & FV ? 1u << 31 : 0;
	st.cf = c->p & FC;
	st.ifl = c->p & FI;
	st.pen = c->d & 0xff ? 6 : 0;
	st.spd = units;
	st.c2 = 2 * units;
	st.c3 = 3 * units;
	st.ci = units + 6;
	st.cd = st.c2 + st.pen + 8;
	st.cw = st.cd + 8;
	st.mr = (uint32_t)(uintptr_t)map;
	st.t = tables() + (((c->p >> 4 & 3) | (c->d >= CPU_SLOW_D ? 4u : 0)) << CPU_STRIDE);
}

/* A loop of two instructions that only waits for a place in memory: LDA LDX LDY CMP CPX CPY BIT, and a branch back to it.
 * Nobody writes there before this stretch is over.  If the registers are as such a round leaves them, all rounds until
 * then are over at once.  The same as spin() in cpu_mips.h */
static void spin(void)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = op[0], length, wide, r, units = st.c2 + 6 + st.pen, flags = (st.nz >> 31) << 1 | (!st.nz || st.nz & 1);
	uint32_t v, e, is = flags | st.cf << 2, a;

	if (((o & 0x1f) == 0x10 || o == 0x80) && op[1] >= 0xfa && op[1] <= 0xfc) {	/* it is at the branch */
		op += (int)op[1] - 254;
		o = op[0];
	}
	switch (o) {
	case 0xa5: case 0xc5: case 0x24: case 0xa6: case 0xa4: case 0xe4: case 0xc4: length = 2; break;
	case 0xad: case 0xcd: case 0x2c: case 0xae: case 0xac: case 0xec: case 0xcc: length = 3; break;
	case 0xaf: case 0xcf: length = 4; break;
	default: return;
	}
	if (op[length + 1] != 254 - length || (op[length] & 0x1f) != 0x10)
		return;
	wide = !((st.t >> CPU_STRIDE) & (o & 1 || (o & 0xf7) == 0x24 ? 2 : 1));
	a = length == 2 ? st.d + op[1] : op[1] | (uint32_t)op[2] << 8 | (length == 3 ? st.db : (uint32_t)op[3] << 16);
	e = map[a >> 13 & 2047];
	if (!e || (a & 0x1fff) == 0x1fff)
		return;
	v = *(const uint8_t *)(uintptr_t)((e & ~8191u) + (a & 0x1fff));
	if (wide)
		v |= (uint32_t)*(const uint8_t *)(uintptr_t)((e & ~8191u) + (a & 0x1fff) + 1) << 8;
	units += (e & 15) << wide;
	if (length > 2)
		units += (length - 2) * st.spd - st.pen;
	units += st.c2;
	r = o & 1 || (o & 0xf7) == 0x24 ? st.a : (o & 0xf) == 6 || (o & 0xf) == 0xe || o == 0xe4 || o == 0xec ? st.x : st.y;
	if ((o & 0xf7) == 0x24) {			/* BIT */
		if ((v >> (wide ? 15 : 7) & 1) != st.nz >> 31 || (v >> (wide ? 14 : 6) & 1) != st.vf >> 31 || (!(v & r)) != (flags & 1))
			return;
	} else if (o >= 0xc0) {				/* a comparison */
		uint32_t d = r - v;

		if (((d >> (wide ? 15 : 7) & 1) << 1 | !(d & (wide ? 0xffff : 0xff)) | (r >= v) << 2) != is)
			return;
	} else if (r != v || ((v >> (wide ? 15 : 7) & 1) << 1 | !v) != flags)
		return;
	o = op[length];
	if ((o >> 6 == 0 ? st.nz >> 31 : o >> 6 == 1 ? st.vf >> 31 : o >> 6 == 2 ? st.cf : flags & 1) == (o >> 5 & 1) && (int32_t)st.cy > (int32_t)units)
		st.cy -= (uint32_t)((int32_t)st.cy - (int32_t)st.cy % (int32_t)units);
}

/* ---------------------------------------------------------------- what the assembly calls */

/* the byte that was on the bus before: the last one of the instruction, or of the pointer */
static uint8_t last_byte(uint32_t a)
{
	const uint8_t *pc = (const uint8_t *)(uintptr_t)st.pc;

	switch (pc[0] & 31) {
	case 0x0c: case 0x0d: case 0x0e: case 0x19: case 0x1c: case 0x1d: case 0x1e: return pc[2];
	case 0x0f: case 0x1f: return pc[3];
	case 0x04: case 0x05: case 0x06: case 0x14: return pc[1];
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

/* Goes on until the time is over or an instruction comes that is not in the assembly.  0: this one is not */
static int fast(void)
{
	ref_t *c = &s1.cpu;

	if (c->e | (c->p & FD) || c->s < 0x20 || c->s > 0x7ff || (c->d > 0x700 && c->d < CPU_SLOW_D) || REG(0x222a) != 0xff ||
	    !(map[((uint32_t)c->pb << 16 | c->pc) >> 13] & CODE))
		return 0;
	to_raw(c);
	st.cy = (uint32_t)(due - 1 - spent);
	spin();
	((void (*)(struct cpu_mips *))(uintptr_t)(tables() + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
	from_raw(c);
	spent = due - 1 - (int32_t)st.cy;
	return 1;
}
