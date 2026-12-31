/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.h: puts the fast 68000 (made by cpu_mips.py) into the machine.  machine.c includes it when CPU_ASM is set.
 *
 * The assembly runs until something can happen that the 68000 would notice: vdp_stop() says when.  Until then nobody has to
 * bring up the picture chip or the Z80, but when the 68000 touches a chip: cpu_in() and cpu_out() know the exact clock.
 * The starts of the lines, where the 68000 loses some clocks, are counted in the assembly.  Everything that is rare is done
 * by m68k.h: exceptions, interrupts, odd addresses, seldom instructions.  Both keep the registers in md.cpu, and in md is
 * the same after each instruction, whoever has done it, once vdp_to(md.clock) was called.
 *
 * Many games wait most of the time, in loops of two or three instructions.  At the start of a line the assembly looks if the
 * program is still where it was a line ago, and cpu_wait() finds out if it is a loop that will do the same again until something
 * happens.  Then all its rounds are over at once.
 *
 * No source of an emulator was read for it.
 */
#include "cpu_mips_regs.h"

enum { CPU_STEP = 1, CPU_WAIT, CPU_DIV0 };	/* cpu_mips.todo: what C has to do behind the assembly */
enum { WORK = 0xe00000, NEVER = 2, MARGIN = 512 };
#define NOWHERE 0xffffffff
extern struct cpu_mips cpu_mips;
void cpu_mips_run(struct cpu_mips *);
#define cp cpu_mips

static struct {
	uint32_t *line_at;		/* the start of the last line that is done: genesis_frame()'s variable */
	uint32_t total;			/* so many lines were to begin; cp.lines are left of them */
	int in_ram;			/* the program is in the work memory */
	int alone;			/* a round of a loop is looked at: no new plan */
	int touched;			/* a chip was read or written */
	int stale;			/* the queue holds something else than the memory: these two words */
	uint16_t next[2];
	/* what the plan was made from */
	uint8_t reg0, reg1, reg10, reg12, near, late;
	uint16_t bank;
	uint32_t bus_end;
} run;

#ifndef CPU_ONE_BY_ONE
#define CPU_ONE_BY_ONE 0		/* a test wants it to come back after each instruction */
#endif
#ifndef CPU_SEEN
#define CPU_SEEN(what) ((void)0)	/* a test counts the ways that were taken */
#endif
#define HOST(p) ((uint32_t)(uintptr_t)(p))
#define PROGRAM(a) ((const uint16_t *)(uintptr_t)(a))

/* ---------------------------------------------------------------- where the program is */

/* the pieces of 512 KiB in which only the program lies now */
static void cpu_map(void)
{
	uint32_t hole = NOWHERE, end = cart.plain, h;

	for (unsigned i = 0; i < 20; i++) {
		const uint16_t *p = cart_piece(i << 19, &h);

		cp.map[i] = p ? HOST(p) - (i << 19) : 0;
		if (h != NOWHERE)
			hole = h;
	}
	cp.hole = hole;
	while (!(end & 0x7ffff) && cp.map[end >> 19] == cp.rom && hole >> 19 != end >> 19)
		end += 0x80000;
	cp.plain = (end - 2) << 8;
}
/* the program goes on at pc: the memory around it, if the assembly can run there */
static int cpu_region(uint32_t pc)
{
	uint32_t a = pc & 0xffffff, from = 0, to = (cp.plain >> 8) + 2, host = cp.rom;

	if (pc & 1)
		return 0;
	if (a >= WORK) {
		from = a & 0xff0000;
		to = from + 0x10000;
		host = cp.ram;
	} else if (a >= to) {
		from = a & ~0x7ffffu;
		to = from + 0x80000;
		host = cp.map[a >> 19];
		if (!host)
			return 0;
		while (from >= 0x80000 && cp.map[(from >> 19) - 1] == host)
			from -= 0x80000;
		while (cp.map[to >> 19] == host)
			to += 0x80000;
		if (cp.hole < a && cp.hole >= from)
			from = cp.hole + 2;
		else if (cp.hole >= a && cp.hole < to)
			to = cp.hole;
		host += from;
	}
	if (a - from >= to - from - MARGIN)
		return 0;
	cp.pcb = host - from + a - pc;
	cp.base = host;
	cp.size = to - from - MARGIN;
	run.in_ram = a >= WORK;
	cp.m2 = run.in_ram ? NEVER : WORK;
	return 1;
}

/* ---------------------------------------------------------------- time */

static uint32_t cpu_now(void) { return cp.due - cp.cy; }
/* the assembly comes back at the end of this instruction */
static void cpu_end(void)
{
	cp.due = cpu_now();
	run.total -= cp.lines;
	cp.lines = cp.cy = 0;
}
/* When does the assembly have to stop at the latest?  vdp_to(md.clock) was called */
static uint32_t cpu_stop(uint32_t line_at)
{
	const vdp_t *v = &md.vdp;
	const uint32_t next = line_at + MCLK_LINE;
	uint32_t stop = vdp_stop(), t;

	if (CPU_ONE_BY_ONE)
		return md.clock + 1;
	if ((!(v->reg[1] & 0x20) || v->vint) && v->line <= v->lines) {
		/* the frame interrupt is not for the 68000, but the Z80 comes up to it all the same */
		t = v->line < v->lines ? line_at + (uint32_t)(v->lines - v->line) * MCLK_LINE : v->next;
		stop = md_past(t, stop) ? stop : t;
	}
	run.late = !md_past(md.clock, v->switched_at) &&
		   ((v->vint && v->reg[1] & ~v->switches & 0x20) || (v->hint && v->reg[0] & ~v->switches & 0x10));
	if (run.late && !md_past(v->switched_at, stop))
		stop = v->switched_at;
	/* lines that genesis_frame() has to see itself */
	run.bank = md.z80_bank;
	run.bus_end = md.bus_end;
	run.near = (uint8_t)near_window();
	if ((run.near || !md_past(next, md.bus_end) || LOST + md.stolen > MCLK_LINE / 2) && !md_past(next, stop))
		stop = next;
	return stop;
}
/* it runs from md.clock on, up to the first end of an instruction at stop or later */
static void cpu_until(uint32_t stop)
{
	const uint32_t line_at = *run.line_at, lines = (stop - line_at - 1) / MCLK_LINE;

	run.total = cp.lines = lines;
	cp.stop = stop;
	cp.last = stop - (line_at + lines * MCLK_LINE) - (MCLK_LINE - cp.net);
	cp.due = lines ? line_at + MCLK_LINE : stop;
	cp.cy = cp.due - md.clock;
}
/* what the assembly may do from now on; 0: nothing.  level: of the interrupt that waits */
static int cpu_plan(unsigned level)
{
	const vdp_t *v = &md.vdp;
	uint32_t stop;

	if (*run.line_at != v->line_at)
		return 0;
	stop = cpu_stop(v->line_at);
	if (md_past(md.clock, stop))
		return 0;
	run.reg0 = v->reg[0];
	run.reg1 = v->reg[1];
	run.reg10 = v->reg[10];
	run.reg12 = v->reg[12];
	cp.pend = level << 8;
	cpu_until(stop);
	return 1;
}
/* registers that vdp_stop() and vdp_level() look at */
static int cpu_changed(void)
{
	const vdp_t *v = &md.vdp;

	return ((v->reg[1] ^ run.reg1) & 0x28) | ((v->reg[0] ^ run.reg0) & 0x10) | (v->reg[10] ^ run.reg10) | ((v->reg[12] ^ run.reg12) & 1) | run.late;
}
/* A write to the picture chip was the end of an instruction, and the plan is not right any more: a new one, as if the
 * assembly had come back */
static __attribute__((noinline)) void cpu_again(void)
{
	unsigned level;

	if (!CPU_ONE_BY_ONE && !run.alone && !run.in_ram) {
		CPU_SEEN("again");
		md.clock = cpu_now();
		*run.line_at += (run.total - cp.lines) * MCLK_LINE;
		run.total = cp.lines;
		genesis_lines(run.line_at);
		level = vdp_level();
		if (!md.vdp.frame_done && level <= (md.cpu.sr >> 8 & 7) && cpu_plan(level))
			return;
		cp.due = md.clock;
		cp.cy = 0;
	}
	cpu_end();
}
/* behind another access to a chip: is the plan still right? */
static void cpu_check(void)
{
	run.touched = 1;
	if ((int32_t)cp.cy < -1000 || cpu_changed() || md.bus_end != run.bus_end || (md.z80_bank != run.bank && near_window() != run.near))
		cpu_end();
}

/* ---------------------------------------------------------------- instructions that begin again */

/* what an operand takes, without its access: clocks and words */
static void operand(unsigned ea, unsigned size, int *clocks, int *words)
{
	static const uint8_t time[12] = { 0, 0, 0, 0, 2, 4, 6, 4, 8, 4, 6, 4 }, more[12] = { 0, 0, 0, 0, 0, 1, 1, 1, 2, 1, 1, 1 };
	unsigned mode = ea >> 3 & 7, r = ea & 7, step = size == 1 && r == 7 ? 2 : size;

	if (mode == 7)
		mode += r;
	*clocks += time[mode];
	*words += more[mode];
	if (mode == 11 && size == 4) {
		*clocks += 4;
		++*words;
	}
	if (mode == 3)
		md.cpu.a[r] -= step;
	if (mode == 4)
		md.cpu.a[r] += step;
}
enum { READING, WRITING, OTHER };
/* Takes back what the assembly has done of an instruction, and m68k.h does all of it.  READING: until its first operand was to be read,
 * that is the only one but for MOVE.  WRITING: MOVE, until it was to write */
static void cpu_undo_to(int when)
{
	unsigned op = cp.op >> 2, ea = op & 63, group = op >> 12, to = (op >> 3 & 0x38) | (op >> 9 & 7);
	unsigned size = group == 1 ? 1 : group == 3 ? 2 : group == 2 ? 4 : 1u << (op >> 6 & 3);
	int clocks = 0, words = 0;
	uint32_t before = told.at;

	told.at = 0;
	if (when == WRITING) {
		operand(to, size, &clocks, &words);
		clocks += (size == 4 ? 8 : 4) - (to >> 3 == 4 ? 2 : 0);
		if (before == cpu_now() - (uint32_t)(clocks + 4) * MCLK_68K)	/* its first half was at a chip */
			for (told.n = 0; told.n < told.had; told.n++)
				cp.cy += told.wait[told.n];
	}
	if (when == OTHER && group == 6) {				/* BSR */
		clocks = 18;
	} else if (when == OTHER && (op & 0xff80) == 0x4e80) {		/* JSR JMP */
		static const uint8_t time[11] = { 0, 0, 8, 0, 0, 10, 14, 10, 12, 10, 14 };
		int none = 0;

		clocks = time[ea >> 3 == 7 ? 7 + (ea & 7) : ea >> 3] + (op & 0x40 ? 0 : 8);
		operand(ea, 2, &none, &words);
	} else if (when == OTHER && (op & 0xffc0) == 0x4840) {		/* PEA */
		operand(ea, 2, &clocks, &words);
		clocks += ea >> 3 == 6 || ea == 0x3b ? 14 : 12;
	} else if (when == OTHER && (op & 0xfb80) == 0x4880) {		/* MOVEM */
		words = 1;
		operand(ea >> 3 == 3 ? 0x10 : ea, 2, &clocks, &words);
		clocks += 4;
	} else if (when == OTHER && group == 0) {			/* ANDI and the like to SR */
		clocks = 12;
		words = 1;
	} else {
		if (!group && !(op & 0x100)) {				/* # comes before the operand */
			words += (op & 0xf00) != 0x800 && size == 4 ? 2 : 1;
			clocks += 4 * words;
		}
		if (group && group < 4) {
			;						/* MOVE: size is right */
		} else if (!group && (op & 0x100 || (op & 0xf00) == 0x800)) {
			size = 1;					/* bits */
		} else if (group == 5 && size == 8) {
			size = 1;					/* Scc */
		} else if (group == 4 && size == 8) {
			size = 2;					/* MOVE from and to SR, CCR */
		} else if ((group == 9 || group == 11 || group == 13) && size == 8) {
			size = op & 0x100 ? 4 : 2;
		} else if (size == 8) {
			size = 2;					/* MULU and the like */
		}
		operand(ea, size, &clocks, &words);
		if (ea >> 3 > 1 && ea != 0x3c)
			clocks += size == 4 ? 8 : 4;
		clocks += 4;						/* the last fetch */
	}
	cp.cy += (uint32_t)clocks * MCLK_68K;
	cp.pc -= 2 * ((uint32_t)words + 1);
	cp.todo = CPU_STEP;
}
static uint32_t cpu_undo(void)
{
	cpu_undo_to(OTHER);
	return 0;
}

/* ---------------------------------------------------------------- what the assembly calls */

static int is_chip(uint32_t a) { return a >= 0xa00000 && a < WORK; }
/* one word.  If it comes from a chip, it is kept for the case that the instruction has to begin again */
static uint32_t cpu_word(uint32_t a)
{
	uint32_t at = md.clock + 4 * MCLK_68K;
	uint16_t v = cpu_read(a, 0);

	if (is_chip(a)) {
		told.v[told.had] = v;
		told.wait[told.had++] = md.clock - at;
	}
	return v;
}
/* Reads size bytes at ea.  The clocks of the access are off cp.cy already, and 4 for the last fetch */
static __attribute__((noinline)) uint32_t cpu_in_far(uint32_t a, unsigned size)
{
	const unsigned op = cp.op >> 2;
	const int chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	uint32_t at = cpu_now() - 4 * MCLK_68K, v;

	/* MOVE to SR can fail behind the read.  A Z80 that runs can write over a program in the work memory */
	if ((size > 1 && a & 1) || (chip && (run.in_ram || (op & 0xffc0) == 0x46c0))) {
		cpu_undo_to(READING);
		return 0;
	}
	CPU_SEEN(chip ? "chip read" : a < WORK ? "cartridge read" : "work memory read");
	md.cpu.next[1] = *PROGRAM(cp.pc);
	md.clock = at - size / 4 * 4 * MCLK_68K - 4 * MCLK_68K;
	told.had = 0;
	if (size == 1) {
		v = (uint32_t)(int8_t)cpu_read8(a, 0);
	} else {
		v = cpu_word(a);
		v = size == 4 ? v << 16 | cpu_word((a + 2) & 0xffffff) : (uint32_t)(int16_t)v;
	}
	cp.cy -= md.clock - at;
	if (chip) {
		cpu_check();
		told.at = md.clock;
	}
	return v;
}
static uint32_t cpu_in(uint32_t ea, unsigned size)
{
	const unsigned op = cp.op >> 2;
	const uint32_t a = ea & 0xffffff;
	uint32_t at, v;

	/* The ports and the counters of the picture chip, but not MOVE.W to memory, which can begin again, and MOVE to SR.  In the work
	 * memory only if the Z80 cannot come up to an interrupt here */
	if ((a & 0xfffff0) != 0xc00000 || size == 4 || (size == 2 && a & 1) || ((op & 0xf000) == 0x3000 && (op & 0x1c0) >= 0x80) ||
	    (op & 0xffc0) == 0x46c0 || (run.in_ram && (a < 0xc00004 || (int32_t)cp.cy <= 0)))
		return cpu_in_far(a, size);
	CPU_SEEN("port read");
	md.clock = at = cpu_now() - 4 * MCLK_68K;
	md.open_bus = *PROGRAM(cp.pc);
	v = vdp_read(a & 0xe);
	run.touched = 1;
	if (md.clock != at) {
		cp.cy -= md.clock - at;
		if ((int32_t)cp.cy < -1000)
			cpu_end();
	}
	return size == 2 ? (uint32_t)(int16_t)v : (uint32_t)(int8_t)(a & 1 ? v : v >> 8);
}
/* Writes v, and gives it back: the assembly makes the flags from it.  The clocks of the whole instruction are off cp.cy already, those of
 * late words, which are fetched behind the write, too */
static __attribute__((noinline)) uint32_t cpu_out_far(uint32_t a, unsigned size, uint32_t v, unsigned late)
{
	const uint16_t *pc = PROGRAM(cp.pc);
	const uint16_t was[2] = { pc[0], pc[1] };
	const int chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	const uint32_t at = cpu_now() - late * 4 * MCLK_68K;

	if (size > 1 && a & 1) {
		cpu_undo_to(WRITING);
		return v;
	}
	CPU_SEEN(chip ? "chip write" : a < WORK ? "cartridge write" : "work memory write");
	md.clock = at - size / 4 * 4 * MCLK_68K - 4 * MCLK_68K;
	if (size == 1) {
		cpu_write8(a, (uint8_t)v, 0);
	} else if (size == 2) {
		cpu_write(a, (uint16_t)v, 3, 0);
	} else if (late) {
		cpu_write(a, (uint16_t)(v >> 16), 3, 0);
		cpu_write((a + 2) & 0xffffff, (uint16_t)v, 3, 0);
	} else {
		cpu_write((a + 2) & 0xffffff, (uint16_t)v, 3, 0);
		cpu_write(a, (uint16_t)(v >> 16), 3, 0);
	}
	cp.cy -= md.clock - at;
	if (chip)
		cpu_check();
	else
		cp.wrote++;
	if (a >> 8 == 0xa130) {			/* the program may lie somewhere else now */
		uint32_t next = cp.pc - cp.pcb;

		cpu_map();
		cpu_end();
		run.stale = 1;
		run.next[0] = late < 2 ? was[0] : cart_read(next & 0xffffff);
		run.next[1] = late < 1 ? was[1] : cart_read((next + 2) & 0xffffff);
	} else if (run.in_ram && ((late < 2 && pc[0] != was[0]) || (!late && pc[1] != was[1]))) {
		cpu_end();
		run.stale = 1;
		run.next[0] = late < 2 ? was[0] : pc[0];
		run.next[1] = late < 1 ? was[1] : pc[1];
	}
	return v;
}
static uint32_t cpu_out(uint32_t ea, unsigned size, uint32_t v)
{
	const unsigned op = cp.op >> 2, a = ea & 0xffffff;
	unsigned late = 0;
	uint32_t at;

	if (op - 0x1000 < 0x3000 && (op & 0x1c0) != 0x100)		/* MOVE, but not to -(An) */
		late = (op & 0xfc0) == 0x3c0 && (op >> 9 & 7) == 1 && (op & 0x3f) > 15 && (op & 0x3f) != 0x3c ? 2 : 1;
	if ((a & 0xfffff8) != 0xc00000 || (size > 1 && a & 1) || run.in_ram)
		return cpu_out_far(a, size, v, late);
	/* the ports of the picture chip */
	CPU_SEEN("port write");
	at = cpu_now() - late * 4 * MCLK_68K;
	if (size == 4) {
		md.clock = at - 4 * MCLK_68K;
		vdp_write(late ? a : a + 2, (uint16_t)(late ? v >> 16 : v));
		md.clock += 4 * MCLK_68K;
		vdp_write(late ? a + 2 : a, (uint16_t)(late ? v : v >> 16));
	} else {
		md.clock = at;
		vdp_write(a, (uint16_t)(size == 2 ? v : (v & 0xff) * 0x101));
	}
	cp.cy -= md.clock - at;
	run.touched = 1;
	if (a & 4 ? (int32_t)cp.cy <= 0 || cpu_changed() : (int32_t)cp.cy < -1000)
		cpu_again();
	return v;
}
/* the program goes on at ea, which is even and not in the present piece: may it? */
static uint32_t cpu_where(uint32_t ea)
{
	CPU_SEEN("where");
	/* a call whose return address goes over the first words of the routine */
	if ((ea & 0xffffff) >= WORK && ((md.cpu.a[7] - ea + 8) & 0xffff) < 16)
		return 0;
	return (uint32_t)cpu_region(ea);
}

/* ---------------------------------------------------------------- one stretch */

/* the assembly runs as cpu_until() has said.  Returns what is to be done now: CPU_... */
static unsigned cpu_run(void)
{
	m68k_t *c = &md.cpu;

	run.stale = 0;
	cp.todo = 0;
	cpu_mips_run(&cp);
	md.clock = cpu_now();
	*run.line_at += (run.total - cp.lines) * MCLK_LINE;
	if (run.stale)
		memcpy(c->next, run.next, sizeof(c->next));
	return cp.todo;
}
static int cpu_same_queue(void)
{
	const uint16_t *p = PROGRAM(md.cpu.pc + cp.pcb);

	return p[0] == md.cpu.next[0] && p[1] == md.cpu.next[1];
}

/* ---------------------------------------------------------------- loops that wait */

/* n rounds of r clocks each, all of which end before stop; the lines that begin meanwhile cost their part */
static void cpu_skip(uint32_t n, uint32_t r)
{
	const uint32_t t = md.clock + n * r, line = *run.line_at;
	uint32_t k = 0;

	if (md_past(t, line + MCLK_LINE))
		k = (t - line - MCLK_LINE) / cp.net + 1;
	md.clock = t + k * (MCLK_LINE - cp.net);
	*run.line_at = line + k * MCLK_LINE;
}
/* so many of them */
static uint32_t cpu_rounds(uint32_t r, uint32_t stop)
{
	const uint32_t lines = (stop - *run.line_at - 1) / MCLK_LINE;
	const int32_t room = (int32_t)(stop - md.clock - 1 - lines * (MCLK_LINE - cp.net));

	return room > 0 ? (uint32_t)room / r : 0;
}
/* The program was here a line ago.  Runs one round; if nothing is another then but the time, all rounds until stop are the same, and they
 * are over.  0: something has happened, make a new plan */
static int cpu_wait(uint32_t stop)
{
	enum { MOST = 12 };
	static uint32_t round;			/* what one round of the loop at cp.known takes */
	m68k_t *c = &md.cpu, was = *c;
	const uint32_t from = md.clock, wrote = cp.wrote, here = cp.pcb + c->pc, m2 = cp.m2, line = *run.line_at + MCLK_LINE;
	const uint32_t first = md_past(line, stop) ? stop : line;
	uint32_t n = 1;
	unsigned todo = 0;
	int i;

	if (here == cp.known && !md_past(from + round, first))
		n = round;				/* all of it at once: no instruction of it ends behind first */
	run.touched = 0;
	run.alone = 1;
	cp.m2 = NEVER;
	for (i = 0; i < MOST; i++) {
		cpu_until(md.clock + n);
		todo = cpu_run();
		n = 1;
		if (md_past(md.clock, first) || todo || cp.wrote != wrote || run.touched || c->pc == was.pc)
			break;
	}
	cp.m2 = m2;
	run.alone = 0;
	if (md_past(md.clock, first))			/* no room; at another time */
		return 0;
	if (!todo && cp.wrote == wrote && !run.touched && i < MOST && !memcmp(c->d, was.d, sizeof(was.d) + sizeof(was.a)) && c->sr == was.sr) {
		cp.known = here;
		round = md.clock - from;
		cpu_skip(cpu_rounds(round, stop), round);
		return 1;
	}
	cp.known = 1;
	cp.bad[here >> 4 & 31] = here >> 4;
	return !todo && !run.touched;
}

/* ---------------------------------------------------------------- what genesis_frame() calls */

static void cpu_begin(void)			/* before each picture: the cartridge or the state can be another */
{
	static unsigned age;
	static cart_t of;
	static uint8_t bank[sizeof(md.board.bank)];

	_Static_assert(offsetof(m68k_t, sr) == CPU_MIPS_SR && offsetof(m68k_t, next) == CPU_MIPS_NEXT && offsetof(m68k_t, pc) == CPU_MIPS_PC && !offsetof(m68k_t, d) &&
		       offsetof(m68k_t, a) == 32, "cpu_mips.py knows other places");
	if (!cp.f_in || memcmp(&of, &cart, sizeof(cart)) || memcmp(bank, md.board.bank, sizeof(bank))) {
		memcpy(&of, &cart, sizeof(cart));
		memcpy(bank, md.board.bank, sizeof(bank));
		cp.f_in = HOST(cpu_in);
		cp.f_out = HOST(cpu_out);
		cp.f_where = HOST(cpu_where);
		cp.f_undo = HOST(cpu_undo);
		cp.regs = HOST(&md.cpu);
		cp.ram = HOST(md.ram);
		cp.rom = HOST(cart.rom);
		cpu_map();
	}
	cp.seen = 1;
	cp.size = 0;				/* cpu_go() looks where the program is */
	cp.net = MCLK_LINE - LOST - md.stolen;
	if (!(++age & 63))			/* loops can change what they do */
		memset(cp.bad, 0, sizeof(cp.bad));
}
static void cpu_div0(void)
{
	m68k_t *c = &md.cpu;

	c->sr &= (uint16_t)~(M_N | M_Z | M_V | M_C);
	c->pc -= 2;				/* as m68k.h has it in the middle of an instruction */
	c->next[1] = c->next[0];
	c->next[0] = c->ir = (uint16_t)(cp.op >> 2);
	if (setjmp(m68k_out))
		return;
	BUS_IDLE(8 - 4);			/* the last fetch does not come */
	m_exception(c, 5, c->pc + 2, 0);
}
/* An interrupt, as m_exception() does it, for the usual case */
static int cpu_interrupt(unsigned level)
{
	m68k_t *c = &md.cpu;
	uint32_t sp = c->a[7] - 6, to, vector = 4 * (24 + level);
	uint16_t *p = &md.ram[(sp & 0xffff) >> 1];

	if ((sp & 0xe00001) != WORK || (sp & 0xffff) > 0xfff8 || (c->sr & (M_S | M_T)) != M_S || c->trace || run.in_ram)
		return 0;
	to = (uint32_t)cart.rom[vector / 2] << 16 | cart.rom[vector / 2 + 1];
	if (!cpu_region(to))
		return 0;
	c->stopped = 0;
	p[2] = (uint16_t)c->pc;
	md.clock += (6 + 4 + 4) * MCLK_68K;
	cpu_takes((int)level);
	md.clock += (4 + 8 + 8 + 4 + 2 + 4) * MCLK_68K;
	p[0] = c->sr;
	p[1] = (uint16_t)(c->pc >> 16);
	c->a[7] = sp;
	c->sr = (uint16_t)((c->sr & 0xff) | M_S | level << 8);
	c->pc = to;
	memcpy(c->next, PROGRAM(to + cp.pcb), sizeof(c->next));
	return 1;
}
/* what is not usual */
static __attribute__((noinline)) void cpu_seldom(unsigned level)
{
	m68k_t *c = &md.cpu;
	uint32_t n;

	if (level > (c->sr >> 8 & 7) && !c->halted) {
		CPU_SEEN("interrupt");
		if (cpu_interrupt(level))
			return;
	} else if ((c->halted || c->stopped) && !(c->trace && !c->halted) && cpu_plan(level)) {
		CPU_SEEN("stopped");
		n = cpu_rounds(4 * MCLK_68K, cp.stop);
		if (n) {
			cpu_skip(n, 4 * MCLK_68K);
			return;
		}
	}
	m68k_step(c);
}
/* The next instruction, or as many as nobody has to look at.  *line_at: the start of the last line that is done */
static void cpu_go(uint32_t *line_at)
{
	m68k_t *c = &md.cpu;
	const unsigned level = vdp_level();
	unsigned todo;
	int first = !cp.size;				/* of the picture */

	run.line_at = line_at;
	if (level > (c->sr >> 8 & 7) || c->halted | c->stopped | c->trace | (c->sr & M_T)) {
		cpu_seldom(level);
		return;
	}
	if (!cpu_plan(level) || c->pc & 1 || (c->pc + cp.pcb - cp.base >= cp.size && !cpu_region(c->pc)) || !cpu_same_queue()) {
		CPU_SEEN("not possible");
		m68k_step(c);
		return;
	}
	/* the assembly looks for loops only at the start of a line */
	todo = (first || !cp.lines) && cp.pcb + c->pc - cp.known + 16 < 33 ? CPU_WAIT : cpu_run();
	while (todo == CPU_WAIT) {
		const uint32_t stop = cp.stop;

		CPU_SEEN("wait");
		if (!cpu_wait(stop) || md_past(md.clock, stop))
			return;
		cpu_until(stop);
		todo = cpu_run();
	}
	CPU_SEEN(todo == CPU_STEP ? "step" : todo ? "other" : cp.stop != md.clock ? "back early" : "back");
	if (todo == CPU_DIV0)
		cpu_div0();
	else if (todo == CPU_STEP && !setjmp(m68k_out))
		m_execute(c);				/* no interrupt was there when it began */
}
#undef cp
