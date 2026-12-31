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
	uint32_t first;			/* the start of the first line that the assembly may handle */
	uint32_t total;			/* so many lines; cp.lines are left of them */
	uint32_t stop;			/* behind the last of them CY counts down to here */
	int in_ram;			/* the program is in the work memory */
	int touched;			/* a chip was read or written */
	int stale;			/* the queue holds something else than the memory: these two words */
	uint16_t next[2];
	uint8_t regs[4], near;		/* what the plan was made from */
	uint32_t bus_end;
	uint32_t known;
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

static uint32_t cpu_now(void)
{
	return (cp.lines ? run.first + (run.total - cp.lines) * MCLK_LINE : run.stop) - cp.cy;
}
/* the assembly comes back at the end of this instruction */
static void cpu_end(void)
{
	run.stop = cpu_now();
	run.total -= cp.lines;
	cp.lines = cp.cy = 0;
}
/* behind an access to a chip: is the plan still right? */
static void cpu_check(void)
{
	run.touched = 1;
	if (md.vdp.reg[0] != run.regs[0] || md.vdp.reg[1] != run.regs[1] || md.vdp.reg[10] != run.regs[2] ||
	    md.vdp.reg[12] != run.regs[3] || md.bus_end != run.bus_end || near_window() != run.near || (int32_t)cp.cy < -1000)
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

/* The picture chip without its PSG, and not in one of the cases that need more care: the usual way */
static int is_picture(uint32_t a, unsigned size)
{
	return a >= 0xc00000 && a < WORK && !run.in_ram && (size == 1 || !(a & 1)) && (size == 4 ? (a & 0x1f) < 8 : (a & 0x18) != 0x10);
}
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
/* reads size bytes at ea.  The clocks of the access are off cp.cy already, and 4 for the last fetch */
static uint32_t cpu_in(uint32_t ea, unsigned size)
{
	uint32_t a = ea & 0xffffff, at = cpu_now() - 4 * MCLK_68K, v;
	unsigned op = cp.op >> 2;
	int chip;

	/* MOVE.W to memory can begin again, and MOVE to SR */
	if (size < 4 && is_picture(a, size) && ((op & 0xf000) != 0x3000 || (op & 0x1c0) < 0x80) && (op & 0xffc0) != 0x46c0) {
		CPU_SEEN("chip read");
		md.clock = at;
		md.open_bus = *PROGRAM(cp.pc);
		v = vdp_read(a & 0x1e);
		run.touched = 1;
		if (md.clock != at) {
			cp.cy -= md.clock - at;
			cpu_check();
		}
		return size == 2 ? (uint32_t)(int16_t)v : (uint32_t)(int8_t)(a & 1 ? v : v >> 8);
	}
	chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	/* MOVE to SR can fail behind the read.  A Z80 that runs can write over a program in the work memory */
	if ((size > 1 && a & 1) || (chip && (run.in_ram || (op & 0xffc0) == 0x46c0))) {
		cpu_undo_to(READING);
		return 0;
	}
	md.cpu.next[1] = *PROGRAM(cp.pc);
	md.clock = at - size / 4 * 4 * MCLK_68K - 4 * MCLK_68K;
	CPU_SEEN(chip ? "chip read" : a < WORK ? "cartridge read" : "work memory read");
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
/* writes v, and gives it back: the assembly makes the flags from it.  The clocks of the whole instruction are off cp.cy already */
static uint32_t cpu_out(uint32_t ea, unsigned size, uint32_t v)
{
	const uint16_t *pc;
	uint16_t was[2];
	unsigned op = cp.op >> 2, to = op >> 6 & 7, late = 0;		/* late: so many words are fetched behind the write */
	uint32_t a = ea & 0xffffff, at = cpu_now(), end;
	int chip;

	if (op - 0x1000 < 0x3000 && to != 4)
		late = (op & 0xfc0) == 0x3c0 && (op >> 9 & 7) == 1 && (op & 0x3f) > 15 && (op & 0x3f) != 0x3c ? 2 : 1;
	if (is_picture(a, size)) {
		CPU_SEEN("chip write");
		at -= late * 4 * MCLK_68K;
		md.clock = at;
		if (size == 4) {
			md.clock -= 4 * MCLK_68K;
			vdp_write(late ? a & 0x1e : (a + 2) & 0x1e, (uint16_t)(late ? v >> 16 : v));
			md.clock += 4 * MCLK_68K;
			vdp_write(late ? (a + 2) & 0x1e : a & 0x1e, (uint16_t)(late ? v : v >> 16));
		} else {
			vdp_write(a & 0x1e, size == 2 ? (uint16_t)v : (uint16_t)((v & 0xff) * 0x101));
		}
		cp.cy -= md.clock - at;
		cpu_check();
		return v;
	}
	pc = PROGRAM(cp.pc);
	was[0] = pc[0];
	was[1] = pc[1];
	chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	if ((size > 1 && a & 1) || (chip && run.in_ram)) {
		cpu_undo_to(WRITING);
		return v;
	}
	CPU_SEEN(chip ? "chip write" : a < WORK ? "cartridge write" : "work memory write");
	at -= late * 4 * MCLK_68K;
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
	end = md.clock;
	cp.cy -= end - at;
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

/* lets the assembly run up to a clock, with the starts of so many lines before it; *line_at is the last one that is done */
static unsigned cpu_stretch(uint32_t *line_at, unsigned lines, uint32_t stop)
{
	const uint32_t lost = LOST + md.stolen;
	m68k_t *c = &md.cpu;

	run.first = *line_at + MCLK_LINE;
	run.total = cp.lines = lines;
	run.stop = stop;
	run.stale = 0;
	cp.net = MCLK_LINE - lost;
	cp.last = stop - (*line_at + lines * MCLK_LINE) - lost;
	cp.cy = (lines ? run.first : stop) - md.clock;
	cp.todo = 0;
	cpu_mips_run(&cp);
	md.clock = cpu_now();
	*line_at += (run.total - cp.lines) * MCLK_LINE;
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

/* n rounds of r clocks each, all of which end before stop; the lines that begin meanwhile cost their part.  Returns their number */
static unsigned cpu_skip(uint32_t *line_at, uint32_t n, uint32_t r)
{
	const uint32_t lost = LOST + md.stolen;
	uint32_t t = md.clock + n * r, k = 0;

	if (md_past(t, *line_at + MCLK_LINE))
		k = (t - *line_at - MCLK_LINE) / (MCLK_LINE - lost) + 1;
	md.clock = t + k * lost;
	*line_at += k * MCLK_LINE;
	return k;
}
static uint32_t cpu_rounds(uint32_t r, unsigned lines, uint32_t stop)
{
	int32_t room = (int32_t)(stop - md.clock - 1 - lines * (LOST + md.stolen));

	return room > 0 ? (uint32_t)room / r : 0;
}
/* The program was here a line ago.  Runs one round; if nothing is another then but the time, all rounds until stop are the same, and they
 * are over.  Returns how many lines are left before stop, or -1 if something has happened */
static int cpu_wait(uint32_t *line_at, unsigned lines, uint32_t stop)
{
	enum { MOST = 12 };
	static uint32_t round;			/* what one round of the loop at cp.known takes */
	m68k_t *c = &md.cpu, was = *c;
	const uint32_t from = md.clock, wrote = cp.wrote, here = cp.pcb + c->pc, m2 = cp.m2;
	uint32_t first = lines ? *line_at + MCLK_LINE : stop, n = 1;
	unsigned todo;

	if (here == cp.known && !md_past(from + round, first))
		n = round;				/* all of it at once: no instruction of it ends behind first */

	run.touched = 0;
	for (int i = 0; i < MOST; i++) {
		cp.m2 = NEVER;
		todo = cpu_stretch(line_at, 0, md.clock + n);
		cp.m2 = m2;
		if (md_past(md.clock, first))
			return -1;			/* no room; at another time */
		if (todo || cp.wrote != wrote || run.touched)
			break;
		if (c->pc != was.pc) {
			n = 1;
			continue;
		}
		if (memcmp(c->d, was.d, sizeof(was.d) + sizeof(was.a)) || c->sr != was.sr)
			break;
		cp.known = here;
		round = md.clock - from;
		return (int)(lines - cpu_skip(line_at, cpu_rounds(round, lines, stop), round));
	}
	cp.known = 1;
	cp.bad[here >> 4 & 31] = here >> 4;
	return todo || run.touched ? -1 : (int)lines;
}

/* ---------------------------------------------------------------- what genesis_frame() calls */

static void cpu_begin(void)			/* before each picture: the cartridge or the state can be another */
{
	static unsigned age;

	_Static_assert(offsetof(m68k_t, sr) == CPU_MIPS_SR && offsetof(m68k_t, next) == CPU_MIPS_NEXT && offsetof(m68k_t, pc) == CPU_MIPS_PC && !offsetof(m68k_t, d) &&
		       offsetof(m68k_t, a) == 32, "cpu_mips.py knows other places");
	if (!cp.f_in) {
		cp.f_in = HOST(cpu_in);
		cp.f_out = HOST(cpu_out);
		cp.f_where = HOST(cpu_where);
		cp.f_undo = HOST(cpu_undo);
		cp.regs = HOST(&md.cpu);
		cp.ram = HOST(md.ram);
	}
	cp.rom = HOST(cart.rom);
	cp.seen = 1;
	cp.size = 0;				/* cpu_go() looks where the program is */
	if (!(++age & 63))			/* loops can change what they do */
		memset(cp.bad, 0, sizeof(cp.bad));
	cpu_map();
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
/* When does the assembly have to stop at the latest?  vdp_to(md.clock) was called */
static uint32_t cpu_stop(uint32_t line_at)
{
	uint32_t stop = vdp_stop(), next = line_at + MCLK_LINE, t;

	if (CPU_ONE_BY_ONE)
		return md.clock + 1;
	if ((!(md.vdp.reg[1] & 0x20) || md.vdp.vint) && md.vdp.line <= md.vdp.lines) {
		/* the frame interrupt is not for the 68000, but the Z80 comes up to it all the same */
		t = md.vdp.line < md.vdp.lines ? line_at + (uint32_t)(md.vdp.lines - md.vdp.line) * MCLK_LINE : md.vdp.next;
		stop = md_past(t, stop) ? stop : t;
	}
	if (!md_past(md.clock, md.vdp.switched_at) && !md_past(md.vdp.switched_at, stop))
		stop = md.vdp.switched_at;
	/* lines that genesis_frame() has to see itself */
	if ((near_window() || !md_past(next, md.bus_end) || LOST + md.stolen > MCLK_LINE / 2) && !md_past(next, stop))
		stop = next;
	return stop;
}
static unsigned cpu_lines(uint32_t line_at, uint32_t stop)		/* that begin before stop */
{
	return md_past(line_at + MCLK_LINE, stop) ? 0 : (stop - line_at - 1) / MCLK_LINE;
}
/* The next instruction, or as many as nobody has to look at.  *line_at: the start of the last line that is done */
static void cpu_go(uint32_t *line_at)
{
	m68k_t *c = &md.cpu;
	uint32_t stop, level = vdp_level();
	unsigned todo;
	int lines;

	if (level > (c->sr >> 8 & 7) && !c->halted) {
		CPU_SEEN("interrupt");
		if (!cpu_interrupt(level))
			m68k_step(c);
		return;
	}
	if (((c->trace || c->sr & M_T) && !c->halted) || *line_at != md.vdp.line_at) {
		CPU_SEEN("trace or line");
		m68k_step(c);
		return;
	}
	stop = cpu_stop(*line_at);
	lines = (int)cpu_lines(*line_at, stop);
	if (c->halted || c->stopped) {
		uint32_t n = cpu_rounds(4 * MCLK_68K, (unsigned)lines, stop);

		CPU_SEEN("stopped");
		if (n)
			cpu_skip(line_at, n, 4 * MCLK_68K);
		else
			m68k_step(c);
		return;
	}
	run.regs[0] = md.vdp.reg[0];
	run.regs[1] = md.vdp.reg[1];
	run.regs[2] = md.vdp.reg[10];
	run.regs[3] = md.vdp.reg[12];
	run.bus_end = md.bus_end;
	run.near = (uint8_t)near_window();
	cp.pend = level << 8;
	do {
		if (md_past(md.clock, stop) || c->pc & 1 || (c->pc + cp.pcb - cp.base >= cp.size && !cpu_region(c->pc)) || !cpu_same_queue()) {
			CPU_SEEN("not possible");
			m68k_step(c);
			return;
		}
		if (!lines && cp.pcb + c->pc - cp.known + 16 < 33) {	/* the assembly looks for loops only at the start of a line */
			CPU_SEEN("wait at once");
			cpu_wait(line_at, 0, stop);
			return;
		}
		CPU_SEEN("stretch");
		todo = cpu_stretch(line_at, (unsigned)lines, stop);
		if (todo == CPU_WAIT) {
			CPU_SEEN("wait");
			lines = cpu_wait(line_at, cp.lines, stop);
		}
	} while (todo == CPU_WAIT && lines >= 0);
	CPU_SEEN(todo == CPU_STEP ? "step" : todo ? "other" : cp.lines || run.stop != stop ? "back early" : "back");
	if (todo == CPU_DIV0)
		cpu_div0();
	else if (todo == CPU_STEP && !setjmp(m68k_out))
		m_execute(c);				/* no interrupt was there when it began */
}
#undef cp
