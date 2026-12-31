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
static uint32_t fast_in(uint32_t), fast_in2(uint32_t), fast_out(uint32_t, uint32_t), fast_out2(uint32_t, uint32_t), fast_down2(uint32_t, uint32_t);
static void fast_leave(void);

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
	now.map = (uint32_t *)(void *)(p + MAP);
	now.none = p + NONE;
	now.st.f_rd8 = (uint32_t)(uintptr_t)fast_in;
	now.st.f_rd16 = (uint32_t)(uintptr_t)fast_in2;
	now.st.f_wr8 = (uint32_t)(uintptr_t)fast_out;
	now.st.f_wr16 = (uint32_t)(uintptr_t)fast_out2;
	now.st.f_wd16 = (uint32_t)(uintptr_t)fast_down2;
	now.st.f_out = (uint32_t)(uintptr_t)fast_leave;
	now.st.time = (uint32_t)(uintptr_t)no_time;
	return 1;
}

/* ---------------------------------------------------------------- the map */

static void home(void)
{
	if (now.live) {
		raw_get(&now.st, &s1.cpu);
		now.idle.round = 0;
	}
	now.live = 0;
}
static void woken(void) { now.no_wait = now.st.pc; }
static int no_irq(void) { return (now.live ? (int)now.st.ifl : s1.cpu.p) & FI; }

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
/* 6000-7FFF, the same in banks 00-3F and 80-BF */
static void fast_window(void)
{
	uint32_t rd = fast_page(0x6000, 0), wr = fast_page(0x6000, 1);

	if (now.map[3] == rd && now.map[3 + 2048] == wr)
		return;
	home();
	if ((uintptr_t)now.st.pc - (uintptr_t)sn.sram < sizeof(sn.sram))	/* the program itself may be somewhere else now */
		now.again = now.lost = 1;
	for (uint32_t *p = now.map + 3; p < now.map + 3 + 512; p += 8) {
		p[0] = p[1024] = rd;
		p[2048] = p[3072] = wr;
	}
}
static void fast_map(uint32_t first, uint32_t last)
{
	home();
	for (uint32_t i = first >> 13; i <= last >> 13; i++) {
		now.map[i] = fast_page(i << 13, 0);
		now.map[i + 2048] = fast_page(i << 13, 1);
	}
	for (uint32_t i = first >> 13; i <= last >> 13; i += 4)
		if (now.map[i] && now.map[i + 1] == now.map[i] + 0x2000 && now.map[i + 2] == now.map[i] + 0x4000 && now.map[i + 3] == now.map[i] + 0x6000)
			for (unsigned k = 0; k < 4; k++)
				now.map[i + k] |= CODE;
		else if (!(i & 0x204) && now.map[i])	/* the internal memory */
			now.map[i] |= CODE;
}

/* ---------------------------------------------------------------- waiting */

/* could that be a loop of two instructions that waits? */
static int looks(const uint8_t *op)
{
	unsigned o = op[0];

	return ((o & 0x1f) == 0x10 && op[1] >= 0xfa && op[1] <= 0xfc) || ((o & 0x1c) == 0x04 && op[3] == 0xfc) ||
	       ((o & 0x1c) == 0x0c && (op[4] == 0xfb || op[5] == 0xfa));
}
/* A loop of two instructions that only waits for a place in memory: LDA LDX LDY CMP CPX CPY BIT, and a branch back to it.
 * If the registers are as such a round leaves them, all rounds are the same until somebody writes to the chip or an
 * interrupt comes.  Then only the time goes on: idle_for().  Finds such a loop at st.pc */
static FAR int waits(void)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)now.st.pc, *p;
	unsigned length, wide;
	uint32_t a, e;

	if ((op[0] & 0x1f) == 0x10 && op[1] >= 0xfa && op[1] <= 0xfc) {	/* it is at the branch */
		if (254u - op[1] > (now.st.pc & 8191))
			return 0;
		op -= 254u - op[1];
	}
	length = (op[0] & 0x1c) == 0x04 ? 2 : (op[0] & 0x1f) == 0x0f ? 4 : (op[0] & 0x1c) == 0x0c ? 3 : 0;
	if (!length || op[length + 1] != 254 - length || (op[length] & 0x1f) != 0x10)
		return 0;
	wide = !(now.st.t >> CPU_STRIDE & (op[0] & 1 || (op[0] & 0xf7) == 0x24 ? 2 : 1));
	a = length == 2 ? (uint16_t)(now.st.d + op[1]) : op[1] | (uint32_t)op[2] << 8 | (length == 3 ? now.st.db : (uint32_t)op[3] << 16);
	e = now.map[a >> 13];
	if (!e || (a & 0x1fff) == 0x1fff)
		return 0;
	p = (const uint8_t *)(uintptr_t)(e & ~8191u) + (a & 0x1fff);
	now.idle.round = (int32_t)raw_round(&now.st, op, p[0] | (wide ? (uint32_t)p[1] << 8 : 0), e & 15);
	now.idle.first = now.idle.round - (int32_t)now.st.c2 - IDLE;
	now.idle.at = (uint32_t)(uintptr_t)op;
	now.idle.branch = now.idle.at + length;
	/* its own instructions are in the ROM, or somebody could change them */
	now.idle.place = (uintptr_t)(op - IRAM) < 0x2000 || (uintptr_t)(op - sn.sram) < sizeof(sn.sram) ? NULL : p;
	now.idle.size = 1 + wide;
	return now.idle.round != 0;
}
/* such a loop for at least n units: gives how many, until the end of an instruction */
static int32_t idle_for(int32_t n)
{
	int32_t before = now.st.pc == now.idle.at ? 0 : now.idle.first, all;

	n += before;
	all = (int32_t)((uint32_t)(n - 1) / (uint32_t)now.idle.round) * now.idle.round;
	if (n - all <= now.idle.first) {
		now.st.pc = now.idle.branch;
		return all + now.idle.first - before;
	}
	now.st.pc = now.idle.at;
	return all + now.idle.round - before;
}

/* ---------------------------------------------------------------- what the assembly calls */

/* the byte that was on the bus before: the last one of the instruction, or of the pointer */
static uint8_t last_byte(uint32_t a)
{
	const uint8_t *pc = (const uint8_t *)(uintptr_t)now.st.pc;

	switch (pc[0] & 31) {
	case 0x0c: case 0x0d: case 0x0e: case 0x19: case 0x1c: case 0x1d: case 0x1e: return pc[2];
	case 0x0f: case 0x1f: return pc[3];
	case 0x04: case 0x05: case 0x06: case 0x14: case 0x15: case 0x16: return pc[1];
	case 0x07: return (uint8_t)(a >> 16);
	case 0x17: return (uint8_t)((a - now.st.y) >> 16);
	case 0x11: case 0x13: return (uint8_t)((a - now.st.db - now.st.y) >> 8);
	default: return (uint8_t)((a - now.st.db) >> 8);	/* 01 12 */
	}
}
/* st.cy: the units that are left, less one.  When it falls below 0, the assembly leaves after the instruction */
static uint32_t in(uint32_t a, unsigned n)
{
	uint32_t to = a & 0x1fff;

	if ((a & 0x40ffff) - 0x2306 <= 4 - n) {		/* a result of the arithmetic, at any time */
		uint32_t v = s1.sum >> 8 * ((a & 0xffff) - 0x2306);

		now.none[to] = (uint8_t)v;
		now.none[to + 1] = (uint8_t)(v >> 8);
		return (uint32_t)(uintptr_t)now.none | BYTE;
	}
	if ((a & 0x40f800) == 0x3000 && (a & 0x7ff) + n <= 0x800) {	/* the internal memory, where the console finds it */
		now.none[to] = IRAM[a & 0x7ff];
		now.none[to + 1] = IRAM[(a & 0x7ff) + 1];
		return (uint32_t)(uintptr_t)now.none | BYTE;
	}
	now.spent = now.due - 1 - (int32_t)now.st.cy;
	now.bus = last_byte(a);
	now.none[to] = own_bus_read(a & 0xffffff);
	if (n == 2)
		now.none[to + 1] = own_bus_read((a + 1) & 0xffffff);
	now.st.cy = (uint32_t)(now.due - 1 - now.spent);
	return (uint32_t)(uintptr_t)now.none;		/* and no units: they are counted already */
}
static uint32_t out(uint32_t a, uint32_t v, unsigned n, int down)
{
	if (n == 2 && !down && (a & 0x40fffd) == 0x2251) {		/* its numbers */
		REG(a & 0xffff) = (uint8_t)v;
		REG((a & 0xffff) + 1) = (uint8_t)(v >> 8);
		if (a & 2)
			calculate();
		return (uint32_t)(uintptr_t)now.none | BYTE;
	}
	if ((a & 0x40f800) == 0x3000 && (a & 0x7ff) + n <= 0x800) {	/* 222A allows it, or the assembly would not run */
		IRAM[a & 0x7ff] = (uint8_t)v;
		if (n == 2)
			IRAM[(a & 0x7ff) + 1] = (uint8_t)(v >> 8);
		return (uint32_t)(uintptr_t)now.none | BYTE;
	}
	now.spent = now.due - 1 - (int32_t)now.st.cy;
	if (down)
		own_bus_write((a + 1) & 0xffffff, (uint8_t)(v >> 8));
	own_bus_write(a & 0xffffff, (uint8_t)v);
	if (n == 2 && !down)
		own_bus_write((a + 1) & 0xffffff, (uint8_t)(v >> 8));
	if (now.again) {
		now.due = now.spent;
		now.far.steps = 0;
	}
	now.st.cy = (uint32_t)(now.due - 1 - now.spent);
	return (uint32_t)(uintptr_t)now.none;
}
static uint32_t fast_in(uint32_t a) { return in(a, 1); }
static uint32_t fast_in2(uint32_t a) { return in(a, 2); }
static uint32_t fast_out(uint32_t a, uint32_t v) { return out(a, v, 1, 0); }
static uint32_t fast_out2(uint32_t a, uint32_t v) { return out(a, v, 2, 0); }
static uint32_t fast_down2(uint32_t a, uint32_t v) { return out(a, v, 2, 1); }

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }
/* MVN and MVP between plain memory: as many bytes as there is time for.  0: it is something else */
static FAR int move(void)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)now.st.pc, *from;
	uint32_t src, dst, n, units, m = now.st.t >> CPU_STRIDE & 3, a = m & 2 ? now.st.a | now.st.b : now.st.a;
	uint8_t *to;
	int up = op[0] == 0x54;

	if ((!up && op[0] != 0x44) || m & 1 || (now.st.pc & 8191) > 8189)
		return 0;
	src = now.map[(uint32_t)op[2] << 3 | now.st.x >> 13];
	dst = now.map[2048 + ((uint32_t)op[1] << 3 | now.st.y >> 13)];
	if (!src || !dst || !((dst ^ now.st.pc) >> 13))
		return 0;
	units = 3 * now.st.spd + (src & 15) + (dst & 15) + 12;		/* of a byte */
	n = least(now.st.cy / units, a) + 1;
	n = least(n, up ? 8192u - (now.st.x & 8191) : (now.st.x & 8191) + 1u);
	n = least(n, up ? 8192u - (now.st.y & 8191) : (now.st.y & 8191) + 1u);
	now.st.cy -= n * units;
	from = (const uint8_t *)(uintptr_t)(src & ~8191u) + (now.st.x & 8191);
	to = (uint8_t *)(uintptr_t)(dst & ~8191u) + (now.st.y & 8191);
	now.st.db = (uint32_t)op[1] << 16;
	now.st.x = (uint16_t)(up ? now.st.x + n : now.st.x - n);
	now.st.y = (uint16_t)(up ? now.st.y + n : now.st.y - n);
	a = (a - n) & 0xffff;
	now.st.a = m & 2 ? a & 0xff : a;
	now.st.b = a & 0xff00;
	if (a == 0xffff)
		now.st.pc += 3;
	if (up)
		while (n--)
			*to++ = *from++;
	else
		while (n--)
			*to-- = *from--;
	return 1;
}
/* The time is over, or the next instruction is not in the assembly */
static void fast_leave(void)
{
	now.st.stop = 1;
	if (!now.st.pcb || now.st.ifl & FD)
		return;
	for (;;) {
		const uint8_t *op = (const uint8_t *)(uintptr_t)now.st.pc;

		if ((int32_t)now.st.cy < 0) {
			now.st.stop = 1;
			if (looks(op)) {
				if (now.st.pc != now.no_wait)
					return;
				now.no_wait = 0;
			}
			now.st.cy += (uint32_t)go_further();
			if ((int32_t)now.st.cy < 0)
				return;
			now.st.stop = 0;
		}
		if ((op[0] & 0xef) != 0x44 || !move())
			return;
		now.st.stop = 0;
	}
}
/* The registers go to where the fast processor has them, if it can go on there */
static FAR int leaves_home(void)
{
	ref_t *c = &s1.cpu;

	home();
	if (c->e | (c->p & FD) || c->s < 0x20 || c->s > 0x7ff || (c->d > 0x700 && c->d < CPU_SLOW_D) || REG(0x222a) != 0xff ||
	    !(now.map[((uint32_t)c->pb << 16 | c->pc) >> 13] & CODE))
		return 0;
	raw_put(&now.st, c, now.map, (uint32_t)(uintptr_t)IRAM, cpu_tables());
	now.live = 1;
	return 1;
}
/* Goes on until the time is over or an instruction comes that is not in the assembly.  0: this one is not */
static int fast(void)
{
	/* pcb 0: it is where no program can run on */
	if ((!now.live || !now.st.pcb || now.st.ifl & FD || REG(0x222a) != 0xff) && !leaves_home())
		return 0;
	if (looks((const uint8_t *)(uintptr_t)now.st.pc)) {
		if (now.st.pc != now.no_wait && waits()) {
			now.spent += idle_for(now.due - now.spent);
			return 1;
		}
		now.no_wait = now.no_wait ? 0 : now.st.pc;
	}
	now.st.cy = (uint32_t)(now.due - 1 - now.spent);
	now.live = 0;				/* now they are in registers */
	((void (*)(struct cpu_mips *))(uintptr_t)(cpu_tables() + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&now.st);
	now.live = 1;
	now.spent = now.due - 1 - (int32_t)now.st.cy;
	if (now.lost) {
		home();
		now.lost = 0;
	}
	return 1;
}
/* The usual case of go_on(): nothing but the program.  0: it is not, or this instruction is not in the assembly */
static int quick(int32_t units)
{
	if (!now.live || s1.nmi | s1.dma_left | (REG(0x2210) & 3) | (REG(0x2200) & (STOP_RESET | STOP_WAIT)) || irq_line())
		return 0;
	now.again = 0;
	now.due = units;
	return fast() && now.spent;
}
