/* SPDX-License-Identifier: MIT
 *
 * glue.h: between the assembly loop (made by gen65816.py) and C: the memory map, the reference
 * for rare instructions, and the way from one form of the registers to the other.
 *
 * A machine that includes it defines
 *   int  io_read(uint32_t address, unsigned *clocks)
 *   void io_write(uint32_t address, uint8_t value, unsigned *clocks)
 *   void machine_event(void)    called when st.cy is below 0 or an interrupt may be due
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "cpu65816.h"

static struct cpu65816 st;
static uint32_t *map;		/* 2048 words to read, 2048 to write; 32 KiB with room, aligned: host page | clocks, or < 32: a register */
static uint8_t *wram, *dummy;	/* 128 KiB aligned to itself; 8 KiB aligned */
static uint32_t tables;		/* where the assembly lies */
static int io_read(uint32_t a, unsigned *clocks);
static void io_write(uint32_t a, uint8_t v, unsigned *clocks);
static void machine_event(void);

static inline uint8_t bus_r(uint32_t a)
{
	uint32_t e = map[a >> 13];
	unsigned k;
	uint8_t v;

	if ((int32_t)e < 0) {
		v = ((uint8_t *)(e & ~8191u))[a & 8191];
		st.cy -= e & 15;
		return v;
	}
	v = (uint8_t)io_read(a, &k);
	st.cy -= k;
	return v;
}
static inline void bus_w(uint32_t a, uint8_t v)
{
	uint32_t e = map[2048 + (a >> 13)];
	unsigned k;

	if ((int32_t)e < 0) {
		((uint8_t *)(e & ~8191u))[a & 8191] = v;
		st.cy -= e & 15;
		return;
	}
	io_write(a, v, &k);
	st.cy -= k;
}
#define BUS_R(a) bus_r(a)
#define BUS_W(a, v) bus_w(a, v)
#define BUS_IDLE() (void)(st.cy -= 6)
#include "ref65816.h"

static ref_t rc;		/* the registers while all goes through the reference */

/* registers of the assembly -> ref_t */
static void from_raw(void)
{
	unsigned m = st.t >> CPU_STRIDE & 31;

	if (m >= 16)
		return;		/* rc is the truth already */
	rc.e = 0;
	rc.p = (uint8_t)((m & 3) << 4 | (m & 4) << 1 | st.ifl | st.cf | st.nz >> 31 << 7 | st.vf >> 31 << 6 | (!st.nz || st.nz & 1) << 1);
	rc.a = (uint16_t)(m & 2 ? st.a | st.b : st.a);
	rc.x = (uint16_t)st.x;
	rc.y = (uint16_t)st.y;
	rc.s = (uint16_t)st.sp;
	rc.d = (uint16_t)st.d;
	rc.db = (uint8_t)(st.db >> 16);
	rc.pb = (uint8_t)st.pb;
	rc.pc = (uint16_t)(st.pc - st.pcb);
}
static void to_raw(void)
{
	uint32_t e = map[((uint32_t)rc.pb << 16 | rc.pc) >> 13], spd = e & 15, m = rc.p >> 4 & 3;

	if ((int32_t)e >= 0) {
		st.stop = 2;
		return;
	}
	st.pc = (e & ~8191u) | (rc.pc & 8191);
	st.pcb = st.pc - rc.pc;
	st.jb = rc.pc & 0x8000 ? st.pcb : 0;
	st.pb = rc.pb;
	if (rc.e || rc.s < 0x20 || rc.s > 0x1fff) {
		st.t = tables + (16u << CPU_STRIDE);
		return;
	}
	st.a = rc.p & FM ? rc.a & 0xff : rc.a;
	st.b = rc.a & 0xff00;
	st.x = rc.x;
	st.y = rc.y;
	st.sp = (uint32_t)(uintptr_t)wram + rc.s;
	st.d = rc.d;
	st.dp = (uint32_t)(uintptr_t)wram + rc.d;
	st.db = (uint32_t)rc.db << 16;
	st.nz = (rc.p & FN ? 1u << 31 : 0) | (rc.p & FZ ? 1 : 2);
	st.vf = rc.p & FV ? 1u << 31 : 0;
	st.cf = rc.p & FC;
	st.ifl = rc.p & FI;
	st.pen = rc.d & 0xff ? 6 : 0;
	st.spd = spd;
	st.c2 = 2 * spd;
	st.c3 = 3 * spd;
	st.ci = spd + 6;
	st.cd = st.c2 + st.pen + 8;
	st.cw = st.cd + 8;
	st.mr = (uint32_t)(uintptr_t)map;
	st.t = tables + ((m | (rc.p & FD) >> 1 | (rc.d > 0x1f00 ? 8u : 0)) << CPU_STRIDE);
}

/* ---- what the assembly calls ---- */
static uint32_t c_rd(struct cpu65816 *s, uint32_t a, int n)
{
	unsigned k = 6;

	(void)s;
	dummy[a & 8191] = (uint8_t)io_read(a, &k);
	if (n == 2) {
		uint32_t save = st.cy;

		st.cy -= k;
		dummy[(a & 8191) + 1] = (uint8_t)io_read((a + 1) & 0xffffff, &k);
		if (st.cy == save - k)
			st.cy = save;
		else
			st.cy += k;
	}
	return (uint32_t)(uintptr_t)dummy | k;
}
static uint32_t c_wr(struct cpu65816 *s, uint32_t a, uint32_t v, int n)
{
	unsigned k = 6;

	(void)s;
	io_write(a, (uint8_t)v, &k);
	if (n == 2) {
		st.cy -= k;
		io_write((a + 1) & 0xffffff, (uint8_t)(v >> 8), &k);
		st.cy += k;
	}
	return (uint32_t)(uintptr_t)dummy | k;
}
/* the assembly has the address in $4 and the value in $5; st is found without help */
static uint32_t c_rd8(uint32_t a) { return c_rd(&st, a & 0xffffff, 1); }
static uint32_t c_rd16(uint32_t a) { return c_rd(&st, a & 0xffffff, 2); }
static uint32_t c_wr8(uint32_t a, uint32_t v) { return c_wr(&st, a & 0xffffff, v, 1); }
static uint32_t c_wr16(uint32_t a, uint32_t v) { return c_wr(&st, a & 0xffffff, v, 2); }

static unsigned long nrare[256];
static void c_step(void)
{
	from_raw();
	nrare[*(uint8_t *)(uintptr_t)st.pc]++;
	ref_step(&rc);
	if ((int32_t)st.cy < 0 || rc.waiting || rc.stopped || !(rc.p & FI))
		machine_event();
	to_raw();
}
static void c_event(void)
{
	from_raw();
	machine_event();
	to_raw();
}

static void *aligned(size_t n, size_t al)
{
	uintptr_t p = (uintptr_t)malloc(n + al);

	if (sizeof(p) == 4 && (int32_t)p >= 0)
		abort();	/* the map tells memory from registers by the top bit, which every address of the console has */
	return (void *)((p + al - 1) & ~(al - 1));
}
static void glue_init(void)
{
	map = aligned(32768, 16384);
	memset(map, 0, 32768);
	dummy = aligned(8192 + 16, 8192);
#ifdef __mips__
	extern char cpu65816_tables[], cpu65816_end[];
	size_t n = (size_t)(cpu65816_end - cpu65816_tables);
	char *t = aligned(n, 1u << (CPU_STRIDE + 5));

	mprotect(t, (n + 4095) & ~4095u, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that */
	memcpy(t, cpu65816_tables, n);
	__builtin___clear_cache(t, t + n);
	tables = (uint32_t)(uintptr_t)t;
	st.f_rd8 = (uint32_t)(uintptr_t)c_rd8;
	st.f_rd16 = (uint32_t)(uintptr_t)c_rd16;
	st.f_wr8 = (uint32_t)(uintptr_t)c_wr8;
	st.f_wr16 = (uint32_t)(uintptr_t)c_wr16;
	st.f_step = (uint32_t)(uintptr_t)c_step;
	st.f_event = (uint32_t)(uintptr_t)c_event;
#endif
}
#ifdef __mips__
extern char cpu65816_run[];
static void run_asm(void)
{
	extern char cpu65816_tables[];

	st.stop = 0;
	to_raw();
	((void (*)(struct cpu65816 *))(uintptr_t)(tables + (uint32_t)(cpu65816_run - cpu65816_tables)))(&st);
	from_raw();
}
#endif
