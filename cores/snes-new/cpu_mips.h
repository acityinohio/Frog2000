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
 * Many games wait most of the time, in loops of a few instructions.  When it is certain that the next rounds of a loop
 * will be the same as this one until something happens, they are over at once: spin() for a place in memory, waits()
 * for a port of the sound processor or the flag of the picture's end, idle_wai() for WAI.  In the same way math_ahead()
 * ends a multiplication or division whose result nobody asks for too early, and hdma_between() does HDMA in the middle
 * of a simple instruction without going through that one cycle by cycle.  test/programs.sh compares all of this.
 *
 * One known difference: a program that runs on over the end of one memory into another one without a jump, at 1FFF,
 * 7FFF or FFFF.  The assembly reads on in the first one.
 *
 * No source of an emulator was read for it.
 */
#include <stdlib.h>
#include <sys/mman.h>
#include "round.h"
#include "cpu_mips_regs.h"	/* struct cpu_mips, made by cpu_mips.py */

#ifndef LONGEST
#define LONGEST 85		/* more clocks than any instruction of the assembly takes */
#define NEAR LONGEST		/* so long before something happens it looks at each instruction */
#endif
enum {
	CODE = 16		/* in the map: a program can run on to the end of this half of the bank */
};
extern char cpu_mips_tables[], cpu_mips_run[], cpu_mips_end[];
snes_t *snes_block;
static struct cpu_mips st;
static uint32_t *map;		/* 2048 pages to read, 2048 to write: place | CODE | clocks, or 0: ask C.  One for each view */
static uint8_t *none;		/* where the assembly finds what C read, and may write */
static uint32_t tables;
static int32_t left;		/* what st.cy was when sn was up to date: LONGEST less than there is time */
static uint8_t longest_of[256];	/* clocks that an instruction can take */

/* ---------------------------------------------------------------- memory */

/* the assembly wants its tables, the map and WRAM at round addresses, and the system gives none */
static uint32_t cpu_in(uint32_t), cpu_in2(uint32_t), cpu_out(uint32_t, uint32_t), cpu_out2(uint32_t, uint32_t), cpu_down2(uint32_t, uint32_t);
static void cpu_c(void);
int snes_place(void)
{
	enum { ROUND = 0x40000, WRAM = 2 * ROUND, ALL = WRAM + sizeof(sn.wram) + sizeof(sn.sram) + sizeof(sn.chip) };
	size_t code = (size_t)(cpu_mips_end - cpu_mips_tables);
	uint8_t *p;

	_Static_assert(offsetof(snes_t, wram) % 4 == 0 && offsetof(snes_t, sram) == offsetof(snes_t, wram) + sizeof(sn.wram),
		       "the place of WRAM in the state");
	_Static_assert(offsetof(snes_t, wram) + VIEWS * 0x4000 + 0x4000 <= ROUND, "sn and the maps do not fit below WRAM");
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
	none = p + ROUND + VIEWS * 0x4000;
	snes_block = (snes_t *)(void *)(p + WRAM - offsetof(snes_t, wram));
	st.f_rd8 = (uint32_t)(uintptr_t)cpu_in;
	st.f_rd16 = (uint32_t)(uintptr_t)cpu_in2;
	st.f_wr8 = (uint32_t)(uintptr_t)cpu_out;
	st.f_wr16 = (uint32_t)(uintptr_t)cpu_out2;
	st.f_wd16 = (uint32_t)(uintptr_t)cpu_down2;
	st.f_out = (uint32_t)(uintptr_t)cpu_c;
	st.time = (uint32_t)(uintptr_t)longest_of;
	cpu_longest(longest_of);
	return 1;
}
static uint32_t place(const uint8_t *p, unsigned i)
{
	uint32_t a = (uint32_t)(uintptr_t)p;

	/* memory is told from the rest by the upper bit, which all addresses of the console have */
	return p && page_mask[i] == 0x1fff && !(a & 0x1fff) && a >> 31 ? a | page_clocks[i] : 0;
}
static uint8_t new_map;			/* the program may lie somewhere else now: st.pc must be made anew */
static void cpu_map(uint32_t first, uint32_t last)
{
	new_map = 1;
	first &= ~3u;
	last |= 3;
	for (unsigned i = first; i <= last; i++) {
		map[i] = place(rd_page[i], i);
		map[i + 2048] = place(wr_page[i], i);
	}
	for (unsigned i = first; i <= last; i += 4) {
		if (map[i] && map[i + 1] == map[i] + 0x2000 && map[i + 2] == map[i] + 0x4000 && map[i + 3] == map[i] + 0x6000)
			for (unsigned k = 0; k < 4; k++)
				map[i + k] |= CODE;
		else if (!(i & 0x204) && map[i])	/* the 8 KiB of WRAM in banks 00-3F and 80-BF */
			map[i] |= CODE;
	}
}

static void cpu_view(unsigned n)
{
	map = (uint32_t *)(void *)(uintptr_t)(tables + 0x40000 + n * 0x4000);
	st.mr = (uint32_t)(uintptr_t)map;
	new_map = 1;
}
static void cpu_clocks(void)			/* only they have changed */
{
	for (unsigned i = 1024; i < 2048; i++) {
		if (map[i])
			map[i] = (map[i] & ~15u) | page_clocks[i];
		if (map[i + 2048])
			map[i + 2048] = (map[i + 2048] & ~15u) | page_clocks[i];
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
		if (sn.hdmaen && hdma_active())
			n = least(n, until(sn.v + (sn.h >= H_HDMA), H_HDMA));
	} else {
		if (sn.v == end && sn.h <= (sn.nmitimen & 1 ? H_JOY : H_NMI))
			return 0;
		n = until(0, 0);
		if (sn.v < end)			/* 2133.2 was set since: it begins once more */
			n = least(n, until(end, 0));
	}
	if (sn.chip_waits) {
		int32_t in = (int32_t)(sn.chip_at - sn.clock), at = sn.h + in;

		if (in < 8)
			return 0;
		n = least(n, in - 8 - 40 * ((at >= 532 ? (at - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh)));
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
	if (sn.hdma_due && !hdma_active())	/* as the next cycle would find out */
		sn.hdma_due = 0;
}

/* ---------------------------------------------------------------- the registers, here and there */

static int nothing_waits_but_math(void)
{
	return !(sn.dma_on | sn.dma_wait | sn.hdma_due | sn.hdma_init_due | sn.nmi_edge | sn.nmi_seen | sn.irq_seen) &&
	       !(irq_waits() && !(sn.cpu.p & FI));
}
static int nothing_waits(void) { return !sn.math_left && nothing_waits_but_math(); }
static int may_run(void)
{
	const ref_t *c = &sn.cpu;
	uint32_t at = (uint32_t)c->pb << 16 | c->pc;

	if (c->e | c->waiting | c->stopped | (c->p & FD) || c->s < 0x20 || c->s > 0x1fff || !(map[at >> 13] & CODE) ||
	    !nothing_waits())
		return 0;
	left = quiet(!(c->p & FI)) - LONGEST;
	return left + NEAR >= longest_of[rd_page[at >> 13][at & 8191]];
}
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
	st.near = NEAR;
	new_map = 0;
}

/* ---------------------------------------------------------------- loops that only wait */

static struct {
	uint32_t pc, got;		/* the last instruction that asked a port, and what it got */
	int32_t cy;			/* st.cy after it */
	unsigned again, not_now;	/* how often this was at the same place or before the last one; rounds without a try */
} asked;
static uint32_t wai_at;			/* the last WAI that the assembly has left to C */

static struct dry_chip chip_said;	/* the place in the chip that was asked last, if it can say for how long it is silent */
enum { SOUND = 1, THE_CHIP = 2 };
/* for so many clocks, those of the pauses for the memory among them, these say nothing new */
static int32_t silence(int whose, int32_t clocks)
{
	int32_t n = whose & SOUND ? (int32_t)apu_silent((uint32_t)clocks) : clocks;

	for (unsigned i = 0; whose & THE_CHIP && i < chip_said.n; i++)
		n = least(n, (int32_t)chip->silent(chip_said.a + i, (uint32_t)n) - 1);
	return n;
}
/* a round takes so many clocks: how many rounds, in clocks, until something can be different?  whose: whom it asks */
static int32_t rounds(int32_t round, int whose)
{
	int32_t most = (int32_t)st.cy;

	if (most >= round && whose) {		/* that is time with the pauses for the memory; they are at clock 532 or later */
		int32_t n = silence(whose, most), end = sn.h + n;

		most = least(most, n - 40 * ((end >= 532 ? (end - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh)));
	}
	return most < round ? 0 : most - most % round;
}
/* ORA AND LDA CMP BIT LDX LDY CPX CPY with an address of 16 bits, ORA AND LDA CMP with 24: they give the same again */
static int asks(unsigned op)		/* its length, or 0 */
{
	unsigned k = op >> 5;

	if ((op & 0x1d) == 0x0d)		/* 0d 0f */
		return 0x63 >> k & 1 ? 3 + (op >> 1 & 1) : 0;
	return op == 0x2c || op == 0xac || op == 0xcc || op == 0xec || op == 0xae ? 3 : 0;
}
/* cpu_round(), and the ports of the sound processor are what they are now, not at the last question */
static int32_t round_now(const ref_t *c)
{
	const struct pages pages = { rd_page, wr_page, page_mask, page_clocks };

	apu_read(0);
	return cpu_round(c, &pages, &chip_said);
}
/* The instruction at st.pc has asked the port at a, or the chip, and got this.  before: st.cy without the access.  If the program
 * does nothing but ask again and again, many rounds are over at once. */
static void waits(uint32_t a, unsigned n, const uint8_t *got, int32_t before)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	int sound = (a & 0xffc0) == 0x2140, length = asks(op[0]);
	uint32_t both = got[0] | (n == 2 ? (uint32_t)got[1] << 8 : 0);

	if (sound && got[0] != sn.apu.out[a & 3])
		asked.pc = 0;				/* it will be another value the next time */
	else if (length && op[length + 1] == (uint8_t)(-2 - length) && (op[length] & 0x1f) == 0x10) {
		/* it asks and jumps back, nothing else: the time since the last one says that nothing was in between */
		if (st.pc == asked.pc && both == asked.got && asked.cy - before == (int32_t)(st.spd * (unsigned)(length + 2)) + 6)
			st.cy -= (uint32_t)rounds(asked.cy - before + (int32_t)(n * clocks(a)), chip_said.n ? THE_CHIP : sound);
	} else if (st.pc > asked.pc)
		;
	else if (asked.not_now)
		asked.not_now--;
	else if (++asked.again >= 4) {
		ref_t c = { 0 };
		int32_t round;

		from_raw(&c);
		round = round_now(&c);
		if (round)
			st.cy -= (uint32_t)rounds(round, SOUND | THE_CHIP);
		else
			asked.not_now = 60;
		asked.again = 0;
	}
	asked.pc = st.pc;
	asked.got = both;
	asked.cy = (int32_t)st.cy;
}

/* instructions in C, at least one, until the assembly can go on or the picture is over */
static void c_steps(void)
{
	do {
		if (sn.cpu.waiting && !irq_waits() && nothing_waits()) {	/* WAI: many cycles at once */
			int32_t n = quiet(1) - 1;

			if (n >= 6)
				catch_up(n - n % 6);
		}
		step();
		if (sn.hdma_due && !hdma_active())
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
/* WAI, and an interrupt is there that is not allowed: it goes on at once, and perhaps does so all the time */
static int idle_wai(void)
{
	uint32_t at = (uint32_t)sn.cpu.pb << 16 | sn.cpu.pc, was = wai_at;
	int32_t round;

	wai_at = at;
	chip_said.n = 0;
	if (at != was || !irq_waits() || !rd_page[at >> 13] || rd_page[at >> 13][at & 8191] != 0xcb || !(round = round_now(&sn.cpu)))
		return 0;
	st.cy = (uint32_t)left;
	catch_up(rounds(round, SOUND));
	return 1;
}
/* A loop of two instructions that only waits for a place in memory: LDA LDX LDY CMP CPX CPY BIT, and a branch back to it.
 * Nobody can write there before something happens.  If the registers are as such a round leaves them, all rounds until
 * then are over at once: their clocks are taken from st.cy. */
static void spin(void)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = op[0], length, wide, r, clocks = st.c2 + 6 + st.pen, flags = (st.nz >> 31) << 1 | (!st.nz || st.nz & 1);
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
	clocks += (e & 15) << wide;
	if (length > 2)
		clocks += (length - 2) * st.spd - st.pen;
	clocks += st.c2;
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
	if ((o >> 6 == 0 ? st.nz >> 31 : o >> 6 == 1 ? st.vf >> 31 : o >> 6 == 2 ? st.cf : flags & 1) == (o >> 5 & 1) && (int32_t)st.cy > (int32_t)clocks)
		st.cy -= (uint32_t)((int32_t)st.cy - (int32_t)st.cy % (int32_t)clocks);
}

/* The length of each cycle of the instruction at op, if it is a simple one that writes nothing and only reads plain
 * memory; else 0.  modes: the number of its table.  Gives how many cycles. */
static int cycles(const uint8_t *op, unsigned modes, uint8_t *n)
{
	unsigned s = st.spd, wide, o = op[0], k = 0, clocks;

	n[k++] = (uint8_t)s;
	if ((o & 0x1f) == 0x10 || o == 0x80) {			/* branches */
		int yes = o >> 6 == 0 ? st.nz >> 31 : o >> 6 == 1 ? st.vf >> 31 : o >> 6 == 2 ? st.cf : !st.nz || st.nz & 1;

		n[k++] = (uint8_t)s;
		if (o == 0x80 || yes == (int)(o >> 5 & 1))
			n[k++] = 6;
		return (int)k;
	}
	switch (o) {
	case 0x18: case 0x38: case 0xb8: case 0xea: case 0xaa: case 0xa8: case 0x8a: case 0x98: case 0xe8: case 0xc8: case 0xca: case 0x88:
	case 0x0a: case 0x4a: case 0x1a: case 0x3a:
		n[k++] = 6;
		return (int)k;
	case 0xeb:
		n[k++] = 6;
		n[k++] = 6;
		return (int)k;
	case 0xa2: case 0xa0: case 0xe0: case 0xc0: case 0xa6: case 0xa4: case 0xe4: case 0xc4: case 0xae: case 0xac: case 0xec: case 0xcc:
		wide = !(modes & 1);
		break;
	case 0x09: case 0x29: case 0x49: case 0x69: case 0x89: case 0xa9: case 0xc9: case 0xe9:
	case 0x05: case 0x25: case 0x45: case 0x65: case 0xa5: case 0xc5: case 0xe5: case 0x24:
	case 0x0d: case 0x2d: case 0x4d: case 0x6d: case 0xad: case 0xcd: case 0xed: case 0x2c:
		wide = !(modes & 2);
		break;
	default:
		return 0;
	}
	n[k++] = (uint8_t)s;
	if ((o & 0x1f) == 9 || (o & 0x1f) == 0 || (o & 0x1f) == 2) {	/* # */
		if (wide)
			n[k++] = (uint8_t)s;
		return (int)k;
	}
	if (o & 8) {						/* 16 bits of address */
		uint32_t a = st.db + op[1] + ((uint32_t)op[2] << 8), e = map[a >> 13 & 2047];

		if (!e || (a & 0x1fff) == 0x1fff)
			return 0;
		n[k++] = (uint8_t)s;
		clocks = e & 15;
	} else {						/* the direct page */
		if (modes & 4)
			return 0;
		if (st.pen)
			n[k++] = 6;
		clocks = 8;
	}
	n[k++] = (uint8_t)clocks;
	if (wide)
		n[k++] = (uint8_t)clocks;
	return (int)k;
}
/* HDMA comes within the next instruction, and nothing else happens in this line and the next.  If the instruction is a
 * simple one, only the clock at which one of its cycles ends is wanted: HDMA is done here, and the assembly does the
 * instruction afterwards as if nothing had been, with what is over already added to its time. */
static int hdma_between(void)
{
	uint8_t n[8];
	int count, i = 0, over = 0, to = H_HDMA - sn.h;
	unsigned on;

	if (to <= 0 || to > LONGEST || sn.vblank || sn.v + 2 >= (int)vblank_line() || !st.pcb || st.ifl & FD || !nothing_waits() ||
	    (sn.nmitimen & 0x30 && !(sn.nmitimen & 0x20 && (sn.vtime + 1 < sn.v || sn.vtime > sn.v + 2))) || (sn.chip_waits && (int32_t)(sn.chip_at - sn.clock) < 2 * 1364) || !(on = hdma_active()) || !(count = cycles((const uint8_t *)(uintptr_t)st.pc, st.t >> CPU_STRIDE, n)))
		return 0;
	for (unsigned k = 0; on; on >>= 1, k++)
		if (on & 1) {			/* from plain memory to a port; what else there is wants to know the last byte */
			const dma_t *d = &sn.dma[k];

			if (d->param & 0x80 || (uint8_t)(d->port + 3) - 0x80u < 7 || !rd_page[((uint32_t)d->bank << 16 | d->table) >> 13] || !rd_page[((uint32_t)d->bank << 16 | (uint16_t)(d->table + 8)) >> 13] ||
			    (d->param & 0x40 && (!rd_page[((uint32_t)d->ibank << 16 | d->count) >> 13] || !rd_page[((uint32_t)d->ibank << 16 | (uint16_t)(d->count + 4)) >> 13])))
				return 0;
		}
	while (i < count && over < to)
		over += n[i++];
	if (over < to)
		over = 0;			/* it ends before */
	else {
		pass(over);
		bus_free(i < count ? n[i] : st.spd);
	}
	left = quiet(!(st.ifl & FI)) - LONGEST;
	st.cy = (uint32_t)(left + over);
	spin();
	return 1;
}

/* ---------------------------------------------------------------- what the assembly calls */

/* something happens soon, or the next instruction is rare */
static void cpu_c(void)
{
	int moved = 0;

	catch_up(left - (int32_t)st.cy);
	asked.pc = 0;
	if (!new_map && hdma_between())
		return;
	from_raw(&sn.cpu);
	while (may_run() && block_move())
		moved = 1;
	if (!moved && left >= 0)
		idle_wai();
	if (!moved || !may_run())
		c_steps();
	st.stop = sn.frame_done;
	if (!st.stop) {
		to_raw();
		spin();
	}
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
	if (changed | chip_asked)	/* perhaps something will happen earlier now, or waits already */
		left = (nothing_waits() && !new_map ? quiet(!(st.ifl & FI)) : 0) - LONGEST;
	else
		for (; n--; a++)
			left -= (int32_t)(rd_page[a >> 13 & 2047] || wr_page[a >> 13 & 2047] ? page_clocks[a >> 13 & 2047] : clocks(a & 0xffffff));
	chip_asked = 0;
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
	int32_t cy = (int32_t)st.cy;

	before();
	sn.mdr = last_byte(a);
	a &= 0xffffff;
	none[to] = bus_read(a);
	if (n == 2)
		none[to + 1] = bus_read(second(a));
	after(a, n, touches(a & 0xffff, n, 0x4210, 0x4211));
	chip_said.n = 0;
	if (chip && chip->silent && !new_map && !rd_page[a >> 13] && (a & 0x400000 || !((a & 0xff00) == 0x2100 || (a & 0xfc00) == 0x4000))) {
		chip_said.a = a;
		chip_said.n = n;
		memcpy(chip_said.got, none + to, 2);
	}
	if (chip_said.n || (!(a & 0x400000) && ((a & 0xffc0) == 0x2140 || (a & 0xffff) == 0x4210)))
		waits(a, n, none + to, cy);
	return (uint32_t)(uintptr_t)none;	/* and no clocks: they are counted already */
}
/* The instruction at st.pc has begun a multiplication or a division, which goes on by one bit in each cycle.  If only
 * simple instructions follow until it is over, and nothing happens in that time, nobody sees that it is over at once. */
static void math_ahead(void)
{
	static const uint8_t bytes[16] = { 1, 0, 2, 0, 2, 2, 2, 0, 1, 2, 1, 1, 3, 3, 3, 0 };	/* of what cycles() knows */
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = op[0], modes = st.t >> CPU_STRIDE;
	int count = 0, time = 0;

	if (((o & 0xfc) != 0x8c && o != 0x9c) || (st.pc & 0x1fff) >= 0x1fc0)	/* STY STA STX STZ with 16 bits, STA with 24 */
		return;
	op += o == 0x8f ? 4 : 3;
	while (count < sn.math_left) {
		uint8_t n[8];
		int k;

		o = op[0];
		if (o == 0xc2 || o == 0xe2) {		/* REP SEP */
			if (op[1] & 0x0c)
				return;
			modes = o == 0xe2 ? modes | (op[1] >> 4 & 3) : modes & ~(op[1] >> 4 & 3u);
			count += 3;
			time += (int)st.c2 + 6;
			op += 2;
		} else if ((o & 0x1f) == 0x10 || o == 0x80)
			return;
		else if ((k = cycles(op, modes, n))) {
			count += k;
			while (k)
				time += n[--k];
			op += (o & 0x1f) == 9 || o == 0xa2 || o == 0xa0 || o == 0xe0 || o == 0xc0 ?
				3 - (modes >> ((o & 0x1f) == 9) & 1) : bytes[o & 15];
		} else {				/* perhaps the one that asks: its fourth cycle does that */
			if ((o & 0x1c) != 0x0c || (o & 3) == 3 || o == 0x4c || o == 0x6c || count + 4 < sn.math_left)
				return;
			break;
		}
	}
	if (nothing_waits_but_math() && quiet(1) > time + LONGEST)
		while (sn.math_left)
			math_cycle();
}
static uint32_t out(uint32_t a, uint32_t v, unsigned n, int down)
{
	a &= 0xffffff;
	asked.pc = 0;
	before();
	if (down)
		bus_write(second(a), (uint8_t)(v >> 8));
	bus_write(a, (uint8_t)v);
	if (n == 2 && !down)
		bus_write(second(a), (uint8_t)(v >> 8));
	if (sn.math_left)
		math_ahead();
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
	asked.pc = 0;
	st.stop = 0;
	to_raw();
	spin();
	((void (*)(struct cpu_mips *))(uintptr_t)(tables + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
}
