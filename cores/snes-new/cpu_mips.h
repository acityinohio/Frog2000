/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.h: puts the fast 65816 (made by cpu_mips.py) into the machine.  machine.c includes it when CPU_ASM is set.
 *
 * The assembly only does what needs nothing but plain memory, and only while nothing happens that the processor could
 * notice (quiet()).  Everything else is done by the C version, cycle by cycle, so both give the same bytes.  The state
 * is in sn all the same: the registers are taken out of sn.cpu and put back.  Time is counted in one register and goes
 * into sn whenever C gets to see it (catch_up()): lines are drawn and sound is made later than in the C version, but
 * before anything could change what they are made from.
 *
 * One known difference: a program that runs on over the end of one memory into another one without a jump, at 1FFF,
 * 7FFF or FFFF.  The assembly reads on in the first one.
 *
 * No source of an emulator was read for it.
 */
#include <stdlib.h>
#include <sys/mman.h>
#include "cpu_mips_regs.h"	/* struct cpu_mips, made by cpu_mips.py */

#ifndef LONGEST
#define LONGEST 85		/* more clocks than any instruction of the assembly takes */
#endif
enum {
	CODE = 16		/* in the map: a program can run on to the end of this half of the bank */
};
extern char cpu_mips_tables[], cpu_mips_run[], cpu_mips_end[];
snes_t *snes_block;
static struct cpu_mips st;
static uint32_t *map;		/* 2048 pages to read, 2048 to write: place | CODE | clocks, or 0: ask C */
static uint8_t *none;		/* where the assembly finds what C read, and may write */
static uint32_t tables;
static int32_t left;		/* what st.cy was when sn was up to date */

/* ---------------------------------------------------------------- memory */

/* the assembly wants its tables, the map and WRAM at round addresses, and the system gives none */
static uint32_t cpu_in(uint32_t), cpu_in2(uint32_t), cpu_out(uint32_t, uint32_t), cpu_out2(uint32_t, uint32_t), cpu_down2(uint32_t, uint32_t);
static void cpu_c(void);
int snes_place(void)
{
	enum { ROUND = 0x40000, WRAM = 2 * ROUND, ALL = WRAM + sizeof(sn.wram) + sizeof(sn.sram) };
	size_t code = (size_t)(cpu_mips_end - cpu_mips_tables);
	uint8_t *p;

	_Static_assert(offsetof(snes_t, wram) % 4 == 0 && offsetof(snes_t, sram) == offsetof(snes_t, wram) + sizeof(sn.wram),
		       "the place of WRAM in the state");
	_Static_assert(offsetof(snes_t, wram) + 0x8000 <= ROUND, "sn and the map do not fit below WRAM");
	if (snes_block)
		return 1;
	if (code > ROUND || !(p = malloc(ALL + ROUND)))
		return 0;
	p = (uint8_t *)(((uintptr_t)p + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	mprotect(p, ROUND, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that; the console has no such thing */
	memcpy(p, cpu_mips_tables, code);
	__builtin___clear_cache((char *)p, (char *)p + code);
	tables = (uint32_t)(uintptr_t)p;
	map = (uint32_t *)(void *)(p + ROUND);
	none = p + ROUND + 0x4000;
	snes_block = (snes_t *)(void *)(p + WRAM - offsetof(snes_t, wram));
	st.f_rd8 = (uint32_t)(uintptr_t)cpu_in;
	st.f_rd16 = (uint32_t)(uintptr_t)cpu_in2;
	st.f_wr8 = (uint32_t)(uintptr_t)cpu_out;
	st.f_wr16 = (uint32_t)(uintptr_t)cpu_out2;
	st.f_wd16 = (uint32_t)(uintptr_t)cpu_down2;
	st.f_out = (uint32_t)(uintptr_t)cpu_c;
	return 1;
}
static uint32_t place(const uint8_t *p, unsigned i)
{
	uint32_t a = (uint32_t)(uintptr_t)p;

	/* memory is told from the rest by the upper bit, which all addresses of the console have */
	return p && page_mask[i] == 0x1fff && !(a & 0x1fff) && a >> 31 ? a | page_clocks[i] : 0;
}
static void cpu_map(void)
{
	for (unsigned i = 0; i < 2048; i++) {
		map[i] = place(rd_page[i], i);
		map[i + 2048] = place(wr_page[i], i);
	}
	for (unsigned i = 0; i < 2048; i += 4) {
		if (map[i] && map[i + 1] == map[i] + 0x2000 && map[i + 2] == map[i] + 0x4000 && map[i + 3] == map[i] + 0x6000)
			for (unsigned k = 0; k < 4; k++)
				map[i + k] |= CODE;
		else if (!(i & 0x204) && map[i])	/* the 8 KiB of WRAM in banks 00-3F and 80-BF */
			map[i] |= CODE;
	}
}

/* ---------------------------------------------------------------- time */

/* clocks for the processor (without the pause for the memory) until line v, clock h; rather some too few */
static int32_t until(int v, int h)
{
	int lines = v - sn.v;

	if (lines < 0 || (!lines && h <= sn.h))
		lines += (int)last_line() + 1;
	return lines * 1364 + h - sn.h - 40 * (lines + (h >= 532) - (sn.h >= sn.refresh)) - 8;
}
static int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }

/* how long nothing happens that the processor could notice without asking a register */
static int32_t quiet(int irq)
{
	int end = (int)vblank_line();
	int32_t n;

	if (!sn.vblank) {
		if (!sn.v && sn.h <= H_HDMA_INIT)
			return 0;
		n = sn.v < end ? until(end, 0) : until(sn.v + 1, 0);
		if (sn.hdmaen && hdma_active(0))
			n = least(n, until(sn.v + (sn.h >= H_HDMA), H_HDMA));
	} else {
		if (sn.v == end && sn.h <= (sn.nmitimen & 1 ? H_JOY : H_NMI))
			return 0;
		n = until(0, 0);
		if (sn.v < end)			/* 2133.2 was set since: it begins once more */
			n = least(n, until(end, 0));
	}
	if (irq && sn.irq_h >= 0 && !sn.irq_flag) {
		int h = sn.irq_h, late = h > 1364, v = sn.v;

		if (h > 1350 && h < 1400)
			return 0;
		if (late)			/* a clock that the line does not have: in the next one */
			h -= 1368;
		if (sn.nmitimen & 0x20)
			v = sn.vtime + late;
		else if (sn.h >= h + 8)
			v++;
		if (v == sn.v && sn.h < h + 8 && sn.h >= h - 8)
			return 0;
		n = least(n, until(v, h));
	}
	return n;
}
static void catch_up(int32_t n)
{
	for (; n > 0; n -= 1200)
		pass(least(n, 1200));
	if (sn.hdma_due && !hdma_active(0))	/* as the next cycle would find out */
		sn.hdma_due = 0;
}

/* ---------------------------------------------------------------- the registers, here and there */

static int nothing_waits(void)
{
	return !(sn.dma_on | sn.dma_wait | sn.hdma_due | sn.hdma_init_due | sn.math_left | sn.nmi_edge | sn.nmi_seen | sn.irq_seen) &&
	       !(sn.irq_flag && !(sn.cpu.p & FI));
}
static int may_run(void)
{
	const ref_t *c = &sn.cpu;

	if (c->e | c->waiting | c->stopped | (c->p & FD) || c->s < 0x20 || c->s > 0x1fff || !(map[((uint32_t)c->pb << 16 | c->pc) >> 13] & CODE) ||
	    !nothing_waits())
		return 0;
	left = quiet(!(c->p & FI)) - LONGEST;
	return left >= 0;
}
static void from_raw(void)
{
	ref_t *c = &sn.cpu;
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
static void speed(uint32_t clocks)		/* of the memory that the program is in */
{
	st.spd = clocks;
	st.c2 = 2 * clocks;			/* 2 bytes, 3 bytes, a byte and an idle cycle */
	st.c3 = 3 * clocks;
	st.ci = clocks + 6;
	st.cd = st.c2 + st.pen + 8;		/* 2 bytes and 8 or 16 bits of the direct page */
	st.cw = st.cd + 8;
}
static void to_raw(void)
{
	const ref_t *c = &sn.cpu;
	uint32_t e = map[((uint32_t)c->pb << 16 | c->pc) >> 13], wram = (uint32_t)(uintptr_t)sn.wram;

	st.pc = (e & ~8191u) | (c->pc & 8191);
	st.pcb = st.pc - c->pc;
	st.jb = c->pc & 0x8000 ? st.pcb : 0;
	st.pb = c->pb;
	st.a = c->p & FM ? c->a & 0xff : c->a;
	st.b = c->a & 0xff00;
	st.x = c->x;
	st.y = c->y;
	st.sp = wram + c->s;
	st.d = c->d;
	st.dp = wram + c->d;
	st.db = (uint32_t)c->db << 16;
	st.nz = (c->p & FN ? 1u << 31 : 0) | (c->p & FZ ? 1 : 2);
	st.vf = c->p & FV ? 1u << 31 : 0;
	st.cf = c->p & FC;
	st.ifl = c->p & FI;
	st.pen = c->d & 0xff ? 6 : 0;
	speed(e & 15);
	st.mr = (uint32_t)(uintptr_t)map;
	st.t = tables + (((c->p >> 4 & 3) | (c->d >= CPU_SLOW_D ? 4u : 0)) << CPU_STRIDE);
	st.cy = (uint32_t)left;
}

/* ---------------------------------------------------------------- what the assembly calls */

/* instructions in C, at least one, until the assembly can go on or the picture is over */
static void c_steps(void)
{
	do {
		if (sn.cpu.waiting && !sn.irq_flag && nothing_waits()) {	/* WAI: many cycles at once */
			int32_t n = quiet(1) - 1;

			if (n >= 6)
				catch_up(n - n % 6);
		}
		step();
		if (sn.hdma_due && !hdma_active(0))
			sn.hdma_due = 0;
	} while (!sn.frame_done && !may_run());
}
/* MVN and MVP between plain memory: many bytes at once.  Gives 0 if there is nothing to do for it */
static int block_move(void)
{
	ref_t *c = &sn.cpu;
	uint32_t at = (uint32_t)c->pb << 16 | c->pc, code = map[at >> 13] & ~8191u, src, dst, n;
	const uint8_t *op = (const uint8_t *)(uintptr_t)(code + (at & 8191)), *from;
	uint8_t *to;
	int up = op[0] == 0x54, clocks;

	if ((!up && op[0] != 0x44) || c->p & FX || (at & 8191) > 8189)
		return 0;
	src = map[(uint32_t)op[2] << 3 | c->x >> 13];
	dst = map[2048 + ((uint32_t)op[1] << 3 | c->y >> 13)];
	if (!src || !dst || (dst & ~8191u) == code)
		return 0;
	clocks = (int)(3 * (map[at >> 13] & 15) + (src & 15) + (dst & 15) + 12);
	n = (uint32_t)least(c->a + 1, left / clocks);
	n = (uint32_t)least((int32_t)n, up ? 8192 - (c->x & 8191) : (c->x & 8191) + 1);
	n = (uint32_t)least((int32_t)n, up ? 8192 - (c->y & 8191) : (c->y & 8191) + 1);
	if (!n)
		return 0;
	from = (const uint8_t *)(uintptr_t)(src & ~8191u) + (c->x & 8191);
	to = (uint8_t *)(uintptr_t)(dst & ~8191u) + (c->y & 8191);
	catch_up((int32_t)n * clocks);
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
static void cpu_c(void)
{
	int moved = 0;

	catch_up(left - (int32_t)st.cy);
	from_raw();
	while (may_run() && block_move())
		moved = 1;
	if (!moved || !may_run())
		c_steps();
	st.stop = sn.frame_done;
	if (!st.stop)
		to_raw();
}
/* an access to something that is no plain memory, or 16 bits in two pages */
static void before(void)
{
	catch_up(left - (int32_t)st.cy);
	sn.cpu.p = (uint8_t)((sn.cpu.p & ~FI) | (st.ifl & FI));
}
static int touches(uint32_t o, unsigned n, unsigned from, unsigned to) { return o <= to && o + n > from; }
static void after(uint32_t a, unsigned n, int changed)
{
	left = (int32_t)st.cy;
	if (changed)			/* perhaps something will happen earlier now, or waits already */
		left = nothing_waits() ? quiet(!(st.ifl & FI)) - LONGEST : -1;
	else
		for (; n--; a++)
			left -= (int32_t)(rd_page[a >> 13 & 2047] || wr_page[a >> 13 & 2047] ? page_clocks[a >> 13 & 2047] : clocks(a & 0xffffff));
	st.cy = (uint32_t)left;
}
/* in the direct page 16 bits stay in bank 0; the assembly goes on into bank 1, where the same WRAM is */
static uint32_t second(uint32_t a) { return (a + 1) & 0xffffff; }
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
static uint32_t in(uint32_t a, unsigned n)
{
	uint32_t to = a & 0x1fff;

	before();
	sn.mdr = last_byte(a);
	a &= 0xffffff;
	none[to] = bus_read(a);
	if (n == 2)
		none[to + 1] = bus_read(second(a));
	after(a, n, touches(a & 0xffff, n, 0x4210, 0x4211));
	return (uint32_t)(uintptr_t)none;	/* and no clocks: they are counted already */
}
static uint32_t out(uint32_t a, uint32_t v, unsigned n, int down)
{
	a &= 0xffffff;
	before();
	if (down)
		bus_write(second(a), (uint8_t)(v >> 8));
	bus_write(a, (uint8_t)v);
	if (n == 2 && !down)
		bus_write(second(a), (uint8_t)(v >> 8));
	after(a, n, touches(a & 0xffff, n, 0x4200, 0x4200) || touches(a & 0xffff, n, 0x4203, 0x4203) || touches(a & 0xffff, n, 0x4206, 0x420c) ||
		    touches(a & 0xffff, n, 0x2133, 0x2133));
	if (touches(a & 0xffff, n, 0x420d, 0x420d))
		speed(page_clocks[(st.pb << 16 | ((st.pc - st.pcb) & 0xffff)) >> 13]);
	return (uint32_t)(uintptr_t)none;
}
static uint32_t cpu_in(uint32_t a) { return in(a, 1); }
static uint32_t cpu_in2(uint32_t a) { return in(a, 2); }
static uint32_t cpu_out(uint32_t a, uint32_t v) { return out(a, v, 1, 0); }
static uint32_t cpu_out2(uint32_t a, uint32_t v) { return out(a, v, 2, 0); }
static uint32_t cpu_down2(uint32_t a, uint32_t v) { return out(a, v, 2, 1); }

static void cpu_frame(void)
{
	if (!may_run())
		c_steps();
	if (sn.frame_done)
		return;
	st.stop = 0;
	to_raw();
	((void (*)(struct cpu_mips *))(uintptr_t)(tables + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
}
