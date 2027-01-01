/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.h: puts the fast 68000 (made by cpu_mips.py) into the machine.  machine.c includes it when CPU_ASM is set.
 *
 * The plan.  The assembly runs until something can happen that the 68000 would notice: cpu_stop() says when.  Until
 * then nobody has to bring up the picture chip or the Z80, but when the 68000 touches a chip: cpu_in() and cpu_out()
 * know the exact clock.  The starts of the lines, where the 68000 loses some clocks, are counted in the assembly.
 * When a write to a chip changes what the plan was made from, a new one is made on the spot (cpu_again()), or the
 * assembly comes back.
 *
 * What is rare is done by m68k.h: exceptions, most interrupts, odd addresses, seldom instructions.  Both keep the
 * registers in md.cpu, and md is the same after each instruction, whoever has done it, once vdp_to(md.clock) was
 * called.
 *
 * Waiting.  Many games wait most of the time, in loops of two or three instructions.
 * - Loops that look at the memory: at the start of a line the assembly looks if the program is still where it was a
 *   line ago, and cpu_wait() finds out if it is a loop that will do the same again until something happens: then all
 *   its rounds are over at once.
 * - Loops that look at a chip: when the same instruction asks a chip a second time, cpu_poll() looks if it is a loop
 *   of two or three instructions that it knows, and does its rounds here, or, if the chip will say the same for a
 *   while, only counts them.
 *
 * The code has to be independent of its place, and each address of a variable costs a load then.  So all here takes
 * its variables from p, the block that it shares with the assembly, and the machine from m.
 *
 * No source of an emulator was read for it.
 */
#include "cpu_mips_regs.h"

enum { CPU_STEP = 1, CPU_WAIT, CPU_DIV0 };	/* todo: what C has to do behind the assembly */
enum { WORK = 0xe00000, NEVER = 2, MARGIN = 512, LAST_FETCH = 4 * MCLK_68K };
#define NOWHERE 0xffffffff
typedef struct cpu_mips cpu_mips_t;
extern cpu_mips_t cpu_mips;
void cpu_mips_run(cpu_mips_t *);

#ifndef CPU_STOP
#define CPU_STOP(stop) (stop)		/* a test wants it to come back earlier */
#endif
#ifndef CPU_SEEN
#define CPU_SEEN(what) ((void)0)	/* a test counts the ways that were taken */
#endif
#define FAR static __attribute__((noinline))	/* not in the way of what is usual */
#define NEAR static inline __attribute__((always_inline))
#define HOST(p) ((uint32_t)(uintptr_t)(p))
#define PROGRAM(a) ((const uint16_t *)(uintptr_t)(a))

/* the compiler shall keep the address, not ask for it again */
NEAR cpu_mips_t *cpu_vars(void)
{
	cpu_mips_t *p = &cpu_mips;

	__asm__("" : "+r"(p));
	return p;
}
NEAR md_t *cpu_md(const cpu_mips_t *p) { return (md_t *)(uintptr_t)(p->regs - offsetof(md_t, cpu)); }

/* What runs some times in a picture is never in the cache of the processor: there small code is quick code */
#define SMALL _Pragma("GCC push_options") _Pragma("GCC optimize(\"Os\")")
#define QUICK _Pragma("GCC pop_options")
SMALL
/* ---------------------------------------------------------------- where the program is */

/* the pieces of 512 KiB in which only the program lies now */
FAR void cpu_map(cpu_mips_t *p)
{
	uint32_t hole = NOWHERE, end = cart.plain, h;

	for (unsigned i = 0; i < 20; i++) {
		const uint16_t *at = cart_piece(i << 19, &h);

		p->map[i] = at ? HOST(at) - (i << 19) : 0;
		if (h != NOWHERE)
			hole = h;
	}
	p->hole = hole;
	while (!(end & 0x7ffff) && p->map[end >> 19] == p->rom && hole >> 19 != end >> 19)
		end += 0x80000;
	p->plain = (end - 2) << 8;
}
/* do the banks of the cartridge lie where they did?  Behind all that can write to its ports */
FAR void cpu_banks(cpu_mips_t *p)
{
	uint32_t bank[2];

	memcpy(bank, cpu_md(p)->board.bank, sizeof(bank));
	if (p->bank0 != bank[0] || p->bank1 != bank[1]) {
		CPU_SEEN("banks");
		p->bank0 = bank[0];
		p->bank1 = bank[1];
		cpu_map(p);
		p->size = 0;			/* the program may lie somewhere else now */
	}
}
/* the program goes on at pc: the memory around it, if the assembly can run there */
FAR int cpu_region(cpu_mips_t *p, uint32_t pc)
{
	uint32_t a = pc & 0xffffff, from = 0, to = (p->plain >> 8) + 2, host = p->rom;

	if (pc & 1)
		return 0;
	if (a >= WORK) {
		from = a & 0xff0000;
		to = from + 0x10000;
		host = p->ram;
	} else if (a >= to) {
		from = a & ~0x7ffffu;
		to = from + 0x80000;
		host = p->map[a >> 19];
		if (!host)
			return 0;
		while (from >= 0x80000 && p->map[(from >> 19) - 1] == host)
			from -= 0x80000;
		while (p->map[to >> 19] == host)
			to += 0x80000;
		if (p->hole < a && p->hole >= from)
			from = p->hole + 2;
		else if (p->hole >= a && p->hole < to)
			to = p->hole;
		host += from;
	}
	if (a - from >= to - from - MARGIN)
		return 0;
	p->pcb = host - from + a - pc;
	p->base = host;
	p->size = to - from - MARGIN;
	p->in_ram = a >= WORK;
	p->m2 = a >= WORK || p->alone ? NEVER : WORK;
	return 1;
}

/* ---------------------------------------------------------------- the plan */

NEAR uint32_t cpu_now(const cpu_mips_t *p) { return p->due - p->cy; }

/* the assembly comes back at the end of this instruction */
static void cpu_end(cpu_mips_t *p)
{
	p->due = cpu_now(p);
	p->total -= p->lines;
	p->lines = p->cy = 0;
}
/* When does it have to stop at the latest?  vdp_to(md.clock) was called */
static uint32_t cpu_stop(cpu_mips_t *p, const md_t *m)
{
	const vdp_t *v = &m->vdp;
	const uint32_t next = p->line_at + MCLK_LINE;
	uint32_t stop = vdp_stop();

	/* an interrupt that waits was switched on, and does not count yet: another write can change when it does */
	p->late = !md_past(m->clock, v->switched_at) &&
		  ((v->vint && v->reg[1] & ~v->switches & 0x20) || (v->hint && v->reg[0] & ~v->switches & 0x10));
	/* lines that genesis_lines() has to see */
	p->bank = m->z80_bank;
	p->near = (uint32_t)near_window();
	if ((p->near || !md_past(next, m->bus_end) || (int32_t)p->net < MCLK_LINE / 2) && !md_past(next, stop))
		stop = next;
	return CPU_STOP(stop);
}
/* it runs from md.clock on, up to the first end of an instruction at stop or later */
static void cpu_until(cpu_mips_t *p, const md_t *m, uint32_t stop)
{
	const uint32_t next = p->line_at + MCLK_LINE, left = stop - p->line_at - 1;
	uint32_t lines = 0, due = stop;

	if (left >= MCLK_LINE) {
		lines = left / MCLK_LINE;
		due = next;
		p->last = left - lines * MCLK_LINE + 1 - (MCLK_LINE - p->net);
	}
	p->total = p->lines = lines;
	p->stop = stop;
	p->due = due;
	p->cy = due - m->clock;
}
/* what the assembly may do from now on; 0: nothing.  level: of the interrupt that waits */
FAR int cpu_plan(cpu_mips_t *p, unsigned level)
{
	const md_t *m = cpu_md(p);
	const vdp_t *v = &m->vdp;
	uint32_t stop;

	/* the picture can be over before it has begun: the Z80 has started a very long DMA at the end of
	 * the last one */
	if (p->line_at != v->line_at || v->frame_done)
		return 0;
	stop = cpu_stop(p, m);
	if (md_past(m->clock, stop))
		return 0;
	p->reg0 = v->reg[0];
	p->reg1 = v->reg[1];
	p->reg10 = v->reg[10];
	p->reg12 = v->reg[12];
	p->pend = level << 8;
	cpu_until(p, m, stop);
	return 1;
}
/* was something written that vdp_stop() and vdp_level() look at? */
NEAR int cpu_changed(const cpu_mips_t *p, const md_t *m)
{
	const vdp_t *v = &m->vdp;

	return ((v->reg[1] ^ p->reg1) & 0x28) | ((v->reg[0] ^ p->reg0) & 0x10) | (v->reg[10] ^ p->reg10) |
	       ((v->reg[12] ^ p->reg12) & 1) | p->late;
}
/* A write to the picture chip was the end of an instruction, and the plan is not right any more: a new one, as if the
 * assembly had come back */
FAR void cpu_again(cpu_mips_t *p)
{
	md_t *m = cpu_md(p);
	unsigned level;

	if (!p->alone && !p->in_ram) {
		CPU_SEEN("again");
		m->clock = cpu_now(p);
		p->line_at += (p->total - p->lines) * MCLK_LINE;
		p->total = p->lines;
		genesis_lines(&p->line_at);
		level = vdp_level();
		if (!m->vdp.frame_done && level <= (m->cpu.sr >> 8 & 7) && cpu_plan(p, level))
			return;
		p->looked = 1;
		p->due = m->clock;
		p->cy = 0;
	}
	cpu_end(p);
}
QUICK
/* Behind another access to a chip: is the plan still right?  A line that begins while DMA has the bus takes no clocks
 * from the 68000, and the assembly does not know that */
static void cpu_check(cpu_mips_t *p, const md_t *m)
{
	p->touched = 1;
	if ((int32_t)p->cy < -1000 || cpu_changed(p, m) || !md_past(p->due, m->bus_end) ||
	    (m->z80_bank != p->bank && (uint32_t)near_window() != p->near))
		cpu_end(p);
}

/* ---------------------------------------------------------------- instructions that begin again */

/* what an operand takes, without its access: clocks and words */
static void operand(m68k_t *c, unsigned ea, unsigned size, int *clocks, int *words)
{
	static const uint8_t time[12] = { 0, 0, 0, 0, 2, 4, 6, 4, 8, 4, 6, 4 },
	more[12] = { 0, 0, 0, 0, 0, 1, 1, 1, 2, 1, 1, 1 };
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
		c->a[r] -= step;
	if (mode == 4)
		c->a[r] += step;
}
enum { READING, WRITING, OTHER };
/* Takes back what the assembly has done of an instruction, and m68k.h does all of it.  READING: until its first
 * operand was to be read, that is the only one but for MOVE.  WRITING: MOVE, until it was to write */
FAR void cpu_undo_to(cpu_mips_t *p, int when)
{
	unsigned op = p->op >> 2, ea = op & 63, group = op >> 12, to = (op >> 3 & 0x38) | (op >> 9 & 7);
	unsigned size = group == 1 ? 1 : group == 3 ? 2 : group == 2 ? 4 : 1u << (op >> 6 & 3);
	m68k_t *c = &md.cpu;
	int clocks = 0, words = 0;

	if (when == WRITING) {
		operand(c, to, size, &clocks, &words);
		clocks += (size == 4 ? 8 : 4) - (to >> 3 == 4 ? 2 : 0);
		if (told.at == cpu_now(p) - (uint32_t)(clocks + 4) * MCLK_68K)	/* its first half was at a chip */
			for (told.n = 0, CPU_SEEN("told again"); told.n < told.had; told.n++)
				p->cy += told.wait[told.n];
	}
	if (when == OTHER && group == 6) {				/* BSR */
		clocks = 18;
	} else if (when == OTHER && (op & 0xff80) == 0x4e80) {		/* JSR JMP */
		static const uint8_t time[11] = { 0, 0, 8, 0, 0, 10, 14, 10, 12, 10, 14 };
		int none = 0;

		clocks = time[ea >> 3 == 7 ? 7 + (ea & 7) : ea >> 3] + (op & 0x40 ? 0 : 8);
		operand(c, ea, 2, &none, &words);
	} else if (when == OTHER && (op & 0xffc0) == 0x4840) {		/* PEA */
		operand(c, ea, 2, &clocks, &words);
		clocks += ea >> 3 == 6 || ea == 0x3b ? 14 : 12;
	} else if (when == OTHER && (op & 0xfb80) == 0x4880) {		/* MOVEM */
		words = 1;
		operand(c, ea >> 3 == 3 ? 0x10 : ea, 2, &clocks, &words);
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
		operand(c, ea, size, &clocks, &words);
		if (ea >> 3 > 1 && ea != 0x3c)
			clocks += size == 4 ? 8 : 4;
		clocks += 4;						/* the last fetch */
	}
	p->cy += (uint32_t)clocks * MCLK_68K;
	p->pc -= 2 * ((uint32_t)words + 1);
	p->todo = CPU_STEP;
}
static uint32_t cpu_undo(void)
{
	cpu_undo_to(cpu_vars(), OTHER);
	return 0;
}

/* ---------------------------------------------------------------- loops that ask a chip */

typedef struct {
	uint32_t round;			/* the clocks of one round */
	/* it goes on while these bits are all 0 (zero), or while they are not; 0: it compares */
	uint16_t mask;
	uint8_t zero;
	uint8_t condition;		/* the jump behind CMP.W */
	uint16_t d;			/* what is compared */
} ask_t;

/* The instruction in work reads size bytes from a chip.  Does it begin a loop that asks until the answer changes?
 * These are known, with an address in a register, with or without a distance, or an absolute one, and a short jump:
 *   BTST #,<ea>    TST <ea>    MOVE <ea>,D    MOVE <ea>,D and BTST or ANDI for this D    CMP.W <ea>,D */
FAR int cpu_loop(const cpu_mips_t *p, unsigned size, ask_t *q)
{
	const unsigned op = p->op >> 2, ea = op & 63, n = op >> 9 & 7, all = size == 2 ? 0xffff : 0xff;
	const uint32_t *d = cpu_md(p)->cpu.d;
	const uint16_t *w = PROGRAM(p->pc);
	unsigned clocks = 4 + 4 + 10, words = 1, bit = 32, condition;	/* the access, the last fetch, the jump */
	unsigned top = size == 2 ? 0x8000 : 0x80;			/* the sign; 0: nobody asks for it */

	if (ea >> 3 == 5 || ea == 0x38) {
		clocks += 4;
		words++;
	} else if (ea == 0x39) {
		clocks += 8;
		words += 2;
	} else if (ea >> 3 != 2) {
		return 0;
	}
	q->mask = (uint16_t)all;
	if ((op & 0xffc0) == 0x0800) {					/* BTST #,<ea> */
		q->mask = (uint16_t)(1u << (w[-(int)words] & 7));
		clocks += 4;
		words++;
		top = 0;
	} else if ((op & 0xf1c0) == 0xb040) {				/* CMP.W <ea>,D */
		q->mask = 0;
		q->d = (uint16_t)d[n];
	} else if ((op & 0xf1c0) == (size == 2 ? 0x3000 : 0x1000)) {	/* MOVE <ea>,D */
		if ((w[0] & 0xf1f8) == 0x0100 && (w[0] & 7) == n && w[0] >> 9 != n) {
			bit = d[w[0] >> 9] & 31;			/* BTST D,D */
			clocks += 6;
			w++;
		} else if (w[0] == (0x0800 | n)) {
			bit = w[1] & 31;				/* BTST #,D */
			clocks += 10;
			w += 2;
		} else if (w[0] == ((size == 2 ? 0x0240 : 0x0200) | n)) {
			q->mask &= w[1];				/* ANDI #,D */
			clocks += 8;
			w += 2;
			top = 0;
			if (!q->mask)
				return 0;
		}
		if (bit < 32) {
			if (!(1u << bit & all))
				return 0;
			q->mask = (uint16_t)(1u << bit);
			top = 0;
		}
	} else if ((op & 0xffc0) != (size == 2 ? 0x4a40 : 0x4a00)) {	/* TST <ea> */
		return 0;
	}
	if ((w[0] & 0xf001) != 0x6000 || !(w[0] & 0xff) || HOST(w + 1) + (uint32_t)(int8_t)w[0] != p->pc - 2 * words)
		return 0;
	condition = w[0] >> 8 & 15;
	q->condition = (uint8_t)condition;
	q->zero = condition & 1;					/* BEQ and BMI, but BPL is even */
	q->round = clocks * MCLK_68K;
	if (!q->mask)
		return (condition > 1 && condition < 8) || condition > 11;
	if (condition >> 1 == 5 && top) {	/* BPL, BMI */
		q->mask = (uint16_t)top;
		q->zero ^= 1;
		return 1;
	}
	return condition >> 1 == 3;					/* BNE, BEQ */
}
/* another round, when v was the answer? */
static int cpu_asks_on(const ask_t *q, uint16_t v)
{
	if (q->mask)
		return (v & q->mask ? 0 : 1) == q->zero;
	switch (q->condition) {
	case 2: return q->d > v;
	case 3: return q->d <= v;
	case 4: return q->d >= v;
	case 5: return q->d < v;
	case 6: return q->d != v;
	case 7: return q->d == v;
	case 12: return (int16_t)q->d >= (int16_t)v;
	case 13: return (int16_t)q->d < (int16_t)v;
	case 14: return (int16_t)q->d > (int16_t)v;
	default: return (int16_t)q->d <= (int16_t)v;
	}
}
/* The same instruction as last time has read v at a chip.  If it is such a loop, all rounds are done here but the last
 * one, and those that would go over the end of the line.  Returns what the last one reads, a byte in both halves.  The
 * clocks are right for it.  The ports of the picture chip but its data, or the FM chip */
FAR uint16_t cpu_poll(cpu_mips_t *p, uint32_t a, unsigned size, uint16_t v)
{
	md_t *m = cpu_md(p);
	ask_t q;
	uint32_t same, n;

	if (!cpu_loop(p, size, &q)) {
		p->dull = p->pc;
		return v;
	}
	CPU_SEEN("loop that asks");
	while ((int32_t)(p->cy - q.round) > 0 && cpu_asks_on(&q, size == 2 ? v : v & 0xff)) {
		n = 1;
		if (q.mask && (a < 0xc00000 || !(a & 8))) {
			/* The chip says the same for a while.  But the picture chip forgets some bits when it was
			 * asked, so that the last two rounds have to ask */
			same = a < 0xc00000 ? sound_fm_same(m->clock) :
			vdp_same(size == 1 && !(a & 1) ? q.mask << 8 : q.mask);
			if (!md_past(m->clock + 4 * q.round, same)) {
				n = (same - m->clock - 1) / q.round;
				if (n > (p->cy - 1) / q.round)
					n = (p->cy - 1) / q.round;
				if (n > 1) {
					CPU_SEEN("asks: rounds");
					n--;
				}
			}
		}
		p->cy -= n * q.round;
		m->clock += n * q.round;
		if (a < 0xc00000) {
			v = chips_read(a);
		} else {
			v = vdp_read(a & 0xe);
			if (size == 1)
				v = (uint16_t)((a & 1 ? v & 0xff : v >> 8) * 0x101);
		}
	}
	return v;
}

/* ---------------------------------------------------------------- what the assembly calls */

NEAR int is_chip(uint32_t a) { return a >= 0xa00000 && a < WORK; }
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
/* Reads size bytes at a.  The clocks of the access are off p->cy already, and those of the last fetch */
FAR uint32_t cpu_in_far(uint32_t a, unsigned size, cpu_mips_t *p)
{
	const unsigned op = p->op >> 2;
	const int chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	const uint32_t at = cpu_now(p) - LAST_FETCH;
	md_t *m = cpu_md(p);
	uint32_t v;

	/* MOVE to SR can fail behind the read.  A Z80 that runs can write over a program in the work memory */
	if ((size > 1 && a & 1) || (chip && (p->in_ram || (op & 0xffc0) == 0x46c0))) {
		cpu_undo_to(p, READING);
		return 0;
	}
	CPU_SEEN(chip ? "chip read" : a < WORK ? "cartridge read" : "work memory read");
	m->cpu.next[1] = *PROGRAM(p->pc);
	m->clock = at - size / 4 * 4 * MCLK_68K - 4 * MCLK_68K;
	told.had = 0;
	if (size == 1) {
		v = cpu_read8(a, 0);
	} else {
		v = cpu_word(a);
		v = size == 4 ? v << 16 | cpu_word((a + 2) & 0xffffff) : (uint32_t)(int16_t)v;
	}
	p->cy -= m->clock - at;
	if (chip) {
		cpu_check(p, m);
		told.at = m->clock;
		if (a >> 13 == 0xa04000 >> 13 && size == 1 && m->z80_bus) {	/* the FM chip */
			if (p->poll == p->pc && p->dull != p->pc)
				v = cpu_poll(p, a, 1, (uint16_t)v);
			p->poll = p->pc;
		}
	}
	return size == 1 ? (uint32_t)(int8_t)v : v;
}
static uint32_t cpu_in(uint32_t ea, unsigned size, uint32_t unused, cpu_mips_t *p)
{
	const unsigned op = p->op >> 2;
	const uint32_t a = ea & 0xffffff, pc = p->pc, at = cpu_now(p) - LAST_FETCH;
	md_t *m = cpu_md(p);
	uint32_t v;

	(void)unused;
	/* The ports and the counters of the picture chip, but not MOVE.W to memory, which can begin again, and MOVE to
	 * SR.  In the work memory only if the Z80 cannot come up to an interrupt here */
	if ((a & 0xfffff0) != 0xc00000 || size == 4 || (size == 2 && a & 1) || (op & 0xffc0) == 0x46c0 ||
	    ((op & 0xf000) == 0x3000 && (op & 0x1c0) >= 0x80) ||
	    (p->in_ram && (a < 0xc00004 || (int32_t)p->cy <= 0)))
		return cpu_in_far(a, size, p);
	CPU_SEEN("port read");
	m->clock = at;
	m->open_bus = *PROGRAM(pc);
	p->touched = 1;
	v = vdp_read(a & 0xe);
	if (m->clock != at) {
		p->cy -= m->clock - at;
		if ((int32_t)p->cy < -1000)
			cpu_end(p);
	}
	if (size == 1)
		v = a & 1 ? v & 0xff : v >> 8;
	if (p->poll == pc && p->dull != pc && a & 12)
		v = cpu_poll(p, a, size, (uint16_t)v);
	p->poll = pc;
	return size == 2 ? (uint32_t)(int16_t)v : (uint32_t)(int8_t)v;
}
/* Writes v, and gives it back: the assembly makes the flags from it.  The clocks of the whole instruction are off
 * p->cy already, those of late words, which are fetched behind the write, too */
FAR uint32_t cpu_out_far(uint32_t a, unsigned size, uint32_t v, cpu_mips_t *p, unsigned late)
{
	const uint16_t *pc = PROGRAM(p->pc);
	const uint16_t was[2] = { pc[0], pc[1] };
	const int chip = is_chip(a) || (size == 4 && a == 0x9ffffe);
	const uint32_t at = cpu_now(p) - late * 4 * MCLK_68K;
	md_t *m = cpu_md(p);
	uint16_t *next;

	if (size > 1 && a & 1) {
		cpu_undo_to(p, WRITING);
		return v;
	}
	CPU_SEEN(chip ? "chip write" : a < WORK ? "cartridge write" : "work memory write");
	m->clock = at - size / 4 * 4 * MCLK_68K - 4 * MCLK_68K;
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
	p->cy -= m->clock - at;
	if (chip)
		cpu_check(p, m);
	else
		p->wrote++;
	next = (uint16_t *)&p->next;
	if (a >> 8 == 0xa130) {
		cpu_banks(p);
		cpu_end(p);
	}
	if (a >> 8 == 0xa130 && !p->in_ram) {	/* the next words may be other ones now */
		const uint32_t at_pc = p->pc - p->pcb;

		p->stale = 1;
		next[0] = late < 2 ? was[0] : cart_read(at_pc & 0xffffff);
		next[1] = late < 1 ? was[1] : cart_read((at_pc + 2) & 0xffffff);
	} else if (p->in_ram && ((late < 2 && pc[0] != was[0]) || (!late && pc[1] != was[1]))) {
		CPU_SEEN("written over");
		cpu_end(p);
		p->stale = 1;
		next[0] = late < 2 ? was[0] : pc[0];
		next[1] = late < 1 ? was[1] : pc[1];
	}
	return v;
}
/* a write to the ports of the picture chip.  late: the clocks of the late words.  0: a new plan was made */
NEAR int cpu_port(cpu_mips_t *p, md_t *m, uint32_t a, unsigned size, uint32_t v, uint32_t late)
{
	const uint32_t at = cpu_now(p) - late, control = (a | (a + size - 1)) & 4;	/* one of its two halves */

	CPU_SEEN("port write");
	m->clock = at;
	if (size == 4) {
		m->clock = at - 4 * MCLK_68K;
		vdp_write(late ? a : a + 2, (uint16_t)(late ? v >> 16 : v));
		m->clock += 4 * MCLK_68K;
		a = late ? a + 2 : a;
		v = late ? v : v >> 16;
	} else if (size == 1) {
		v = (v & 0xff) * 0x101;
	}
	vdp_write(a, (uint16_t)v);
	p->cy -= m->clock - at;
	if (control ? (int32_t)p->cy > 0 && !cpu_changed(p, m) : (int32_t)p->cy >= -1000)
		return 1;
	cpu_again(p);
	return 0;
}
/* The next instruction is the same word again, MOVE to (An), which is a port.  All of them, if the operand is easy to
 * have */
FAR uint32_t cpu_ports(cpu_mips_t *p, md_t *m, uint32_t a, unsigned size, uint32_t v)
{
	const unsigned op = p->op >> 2, r = op & 7, mode = op >> 3 & 7;

	while (*PROGRAM(p->pc) == op && (int32_t)p->cy > 0) {
		uint32_t from = m->cpu.a[r];
		const uint16_t *at;

		if (mode == 5)
			from += (uint32_t)(int16_t)PROGRAM(p->pc)[1];
		else if (mode != 3 || r == (op >> 9 & 7))
			break;
		if ((from & 0xe00001) == WORK && (from & 0xffff) <= 0x10000 - size)
			at = &m->ram[(from & 0xffff) >> 1];
		else if (!(from & 1) && from << 8 < p->plain)
			at = PROGRAM(p->rom + (from & 0xffffff));
		else
			break;
		CPU_SEEN("ports in a row");
		if (mode == 3)
			m->cpu.a[r] = from + size;
		v = size == 4 ? (uint32_t)at[0] << 16 | at[1] : (uint32_t)(int16_t)at[0];
		p->pc += mode == 5 ? 4 : 2;
		p->cy -= ((size == 4 ? 20u : 12u) + (mode == 5 ? 4u : 0u)) * MCLK_68K;
		if (!cpu_port(p, m, a, size, v, LAST_FETCH))
			break;
	}
	return v;
}
/* not the picture chip.  A program for the Z80 would take 2 to 4 ms the long way */
FAR uint32_t cpu_out_else(uint32_t a, unsigned size, uint32_t v, cpu_mips_t *p, unsigned late)
{
	if (size != 1 || !z80_open(a))
		return cpu_out_far(a, size, v, p, late);
	CPU_SEEN("the Z80's memory");
	p->touched = 1;
	cpu_md(p)->zram[a & 0x1fff] = (uint8_t)v;
	return v;
}
static uint32_t cpu_out(uint32_t ea, unsigned size, uint32_t v, cpu_mips_t *p)
{
	const unsigned op = p->op >> 2, a = ea & 0xffffff;
	md_t *m;
	unsigned late = 0;

	if (op - 0x1000 < 0x3000 && (op & 0x1c0) != 0x100)		/* MOVE, but not to -(An) */
		late = (op & 0xfc0) == 0x3c0 && (op >> 9 & 7) == 1 && (op & 0x3f) > 15 && (op & 0x3f) != 0x3c ? 2 : 1;
	if ((a & 0xfffff8) != 0xc00000 || (size > 1 && a & 1) || p->in_ram)
		return cpu_out_else(a, size, v, p, late);
	m = cpu_md(p);
	p->touched = 1;
	if (cpu_port(p, m, a, size, v, late * LAST_FETCH) &&
	    *PROGRAM(p->pc) == op && size > 1 && late && (op & 0x1c0) == 0x80)
		return cpu_ports(p, m, a, size, v);
	return v;
}
/* the program goes on at ea, which is even and not in the present piece: may it? */
static uint32_t cpu_where(uint32_t ea, unsigned size, uint32_t v, cpu_mips_t *p)
{
	(void)size;
	(void)v;
	CPU_SEEN("where");
	/* a call whose return address goes over the first words of the routine */
	if ((ea & 0xffffff) >= WORK && ((cpu_md(p)->cpu.a[7] - ea + 8) & 0xffff) < 16)
		return 0;
	return (uint32_t)cpu_region(p, ea);
}

SMALL
/* ---------------------------------------------------------------- one stretch, and loops that wait */

/* the assembly runs as cpu_until() has said.  Returns what is to be done now: CPU_... */
static unsigned cpu_run(cpu_mips_t *p, md_t *m)
{
	p->stale = 0;
	p->todo = 0;
	p->looked = 0;
	cpu_mips_run(p);
	m->clock = cpu_now(p);
	p->line_at += (p->total - p->lines) * MCLK_LINE;
	if (p->stale)
		memcpy(m->cpu.next, &p->next, sizeof(m->cpu.next));
	return p->todo;
}
/* n rounds of r clocks each, all of which end before stop; the lines that begin meanwhile cost their part */
static void cpu_skip(cpu_mips_t *p, md_t *m, uint32_t n, uint32_t r)
{
	const uint32_t t = m->clock + n * r, over = t - p->line_at - MCLK_LINE;
	uint32_t k = 0;

	if ((int32_t)over >= 0)
		k = over / p->net + 1;
	m->clock = t + k * (MCLK_LINE - p->net);
	p->line_at += k * MCLK_LINE;
}
/* so many of them */
static uint32_t cpu_rounds(const cpu_mips_t *p, const md_t *m, uint32_t r, uint32_t stop)
{
	const uint32_t lines = (stop - p->line_at - 1) / MCLK_LINE;
	const int32_t room = (int32_t)(stop - m->clock - 1 - lines * (MCLK_LINE - p->net));

	return room > 0 ? (uint32_t)room / r : 0;
}
FAR void cpu_step(m68k_t *c)			/* an instruction before which no interrupt was there */
{
	if (!setjmp(m68k_out))
		m_execute(c);
}
/* a division by 0, in the middle of the instruction */
FAR void cpu_div0(const cpu_mips_t *p)
{
	m68k_t *c = &md.cpu;

	c->sr &= (uint16_t)~(M_N | M_Z | M_V | M_C);
	c->pc -= 2;				/* as m68k.h has it in the middle of an instruction */
	c->next[1] = c->next[0];
	c->next[0] = c->ir = (uint16_t)(p->op >> 2);
	if (setjmp(m68k_out))
		return;
	BUS_IDLE(8 - 4);			/* the last fetch does not come */
	m_exception(c, 5, c->pc + 2, 0);
}
/* what the assembly has left to do.  A write to the ports of the cartridge can be in it */
FAR void cpu_finish(cpu_mips_t *p, unsigned todo)
{
	CPU_SEEN(todo == CPU_STEP ? "step" : "divided by 0");
	if (todo == CPU_STEP)
		cpu_step(&md.cpu);
	else
		cpu_div0(p);
	cpu_banks(p);
}
/* A loop that works does not wait: it is not asked about again, for some time, when that was so two times.  Once is not
 * enough, for the program can just have left one that waits */
NEAR void cpu_bad(cpu_mips_t *p, uint32_t here)
{
	uint32_t *bad = &p->bad[here >> 4 & 127];

	if (here - p->known + 16 > 32)
		*bad = *bad == ~(here >> 4) ? here >> 4 : ~(here >> 4);
}
/* The program was here a line ago.  Runs one round; if nothing is another then but the time, all rounds until stop are
 * the same, and they are over.  0: something has happened, make a new plan */
FAR int cpu_wait(cpu_mips_t *p, md_t *m, uint32_t stop)
{
	enum { MOST = 12 };
	m68k_t *c = &m->cpu;
	uint32_t d[8], a[8];
	const uint32_t from = m->clock, wrote = p->wrote, pc = c->pc, here = p->pcb + pc;
	const uint32_t line = p->line_at + MCLK_LINE, first = md_past(line, stop) ? stop : line;
	const uint16_t sr = c->sr;
	uint32_t n = 1;
	unsigned todo = 0;
	int i;

	CPU_SEEN("wait");
	if (here - p->known + 16 <= 32 && !md_past(from + p->round, first)) {
		CPU_SEEN("wait: a known round");
		/* a whole round of the loop that was here: no instruction of it ends behind first */
		n = p->round;
	}
	for (i = 0; i < 8; i++) {
		d[i] = c->d[i];
		a[i] = c->a[i];
	}
	p->touched = 0;
	p->alone = 1;
	p->m2 = NEVER;
	for (i = 0; i < MOST; i++) {
		cpu_until(p, m, m->clock + n);
		todo = cpu_run(p, m);
		n = 1;
		if (md_past(m->clock, first) || todo || p->wrote != wrote || p->touched || c->pc == pc ||
		    (c->sr & 0x700u) < p->pend)
			break;
	}
	p->m2 = p->in_ram ? NEVER : WORK;
	p->alone = 0;
	if (todo) {
		cpu_bad(p, here);
		cpu_finish(p, todo);
		return 0;
	}
	/* no room: at another time.  Or an interrupt may come now, or the next words are not the ones in the memory */
	if (md_past(m->clock, first) || (c->sr & 0x700u) < p->pend || p->stale)
		return 0;
	if (p->wrote == wrote && !p->touched && i < MOST && c->sr == sr) {
		for (i = 0; i < 8 && d[i] == c->d[i] && a[i] == c->a[i]; i++)
			;
		if (i == 8) {
			CPU_SEEN("wait: rounds");
			p->known = here;
			p->bad[here >> 4 & 127] = 0;
			p->round = m->clock - from;
			cpu_skip(p, m, cpu_rounds(p, m, p->round, stop), p->round);
			return 1;
		}
	}
	cpu_bad(p, here);
	return !p->touched;
}

/* ---------------------------------------------------------------- what genesis_frame() calls */

static void cpu_begin(void)			/* before each picture: the state can be another */
{
	cpu_mips_t *p = cpu_vars();

	_Static_assert(offsetof(m68k_t, sr) == CPU_MIPS_SR && offsetof(m68k_t, next) == CPU_MIPS_NEXT &&
		       offsetof(m68k_t, pc) == CPU_MIPS_PC && !offsetof(m68k_t, d) && offsetof(m68k_t, a) == 32,
		       "cpu_mips.py knows other places");
	_Static_assert(sizeof(md.board.bank) == 8, "two words");
	if (!p->regs) {				/* genesis_power(): the cartridge can be another */
		memcpy(&p->bank0, md.board.bank, 4);
		p->bank0 = ~p->bank0;		/* so cpu_banks() makes a new map */
		p->f_in = HOST(cpu_in);
		p->f_out = HOST(cpu_out);
		p->f_where = HOST(cpu_where);
		p->f_undo = HOST(cpu_undo);
		p->regs = HOST(&md.cpu);
		p->ram = HOST(md.ram);
		p->rom = HOST(cart.rom);
		p->age = 0xffffffff;		/* and nothing is known of its loops */
	}
	cpu_banks(p);
	p->seen = p->poll = p->dull = 1;
	told.had = 0;				/* the clock can go back with a state */
	p->size = 0;				/* cpu_go() looks where the program is */
	p->net = MCLK_LINE - LOST - md.stolen;
	if (!(++p->age & 255))			/* loops can change what they do */
		memset(p->bad, 0, sizeof(p->bad));
}
/* An interrupt, as m_exception() does it, for the usual case */
static int cpu_interrupt(cpu_mips_t *p, md_t *m, unsigned level)
{
	m68k_t *c = &m->cpu;
	uint32_t sp = c->a[7] - 6, to, vector = 4 * (24 + level);
	uint16_t *at = &m->ram[(sp & 0xffff) >> 1];
	const uint16_t *rom = PROGRAM(p->rom);

	if ((sp & 0xe00001) != WORK || (sp & 0xffff) > 0xfff8 || (c->sr & (M_S | M_T)) != M_S || c->trace || p->in_ram)
		return 0;
	to = (uint32_t)rom[vector / 2] << 16 | rom[vector / 2 + 1];
	if (!cpu_region(p, to))
		return 0;
	c->stopped = 0;
	c->busy = M_NORMAL;			/* as it is behind each exception, whatever a state had there */
	at[2] = (uint16_t)c->pc;
	m->clock += (6 + 4 + 4) * MCLK_68K;
	cpu_takes((int)level);
	m->clock += (4 + 8 + 8 + 4 + 2 + 4) * MCLK_68K;
	at[0] = c->sr;
	at[1] = (uint16_t)(c->pc >> 16);
	c->a[7] = sp;
	c->sr = (uint16_t)((c->sr & 0xff) | M_S | level << 8);
	c->pc = to;
	memcpy(c->next, PROGRAM(to + p->pcb), sizeof(c->next));
	return 1;
}
/* what is not usual */
FAR void cpu_seldom(cpu_mips_t *p, md_t *m, unsigned level)
{
	m68k_t *c = &m->cpu;
	uint32_t n;

	if (level > (c->sr >> 8 & 7) && !c->halted) {
		CPU_SEEN("interrupt");
		if (cpu_interrupt(p, m, level))
			return;
	} else if ((c->halted || c->stopped) && !(c->trace && !c->halted) && cpu_plan(p, level)) {
		CPU_SEEN("stopped");
		n = cpu_rounds(p, m, 4 * MCLK_68K, p->stop);
		if (n) {
			cpu_skip(p, m, n, 4 * MCLK_68K);
			return;
		}
	}
	m68k_step(c);
	cpu_banks(p);
}
/* The next instruction, or as many as nobody has to look at.  *line_at: the start of the last line that is done.  1:
 * genesis_lines() was called behind the last one.  A second time can be too much: if the Z80 has started a DMA there,
 * another line has begun, and that counts only behind the next instruction */
static int cpu_go(uint32_t *line_at)
{
	cpu_mips_t *p = cpu_vars();
	md_t *m = cpu_md(p);
	m68k_t *c = &m->cpu;
	const uint32_t first = !p->size, level = vdp_level();		/* of the picture */
	const uint16_t *next;
	uint32_t stop;
	unsigned todo;

	p->line_at = *line_at;
	p->looked = 0;
	if (level > (c->sr >> 8 & 7u) || c->halted | c->stopped | c->trace | (c->sr & M_T)) {
		cpu_seldom(p, m, level);
		goto out;
	}
	if (!cpu_plan(p, level) || c->pc & 1 || (c->pc + p->pcb - p->base >= p->size && !cpu_region(p, c->pc)))
		goto step;
	next = PROGRAM(c->pc + p->pcb);
	if (next[0] != c->next[0] || next[1] != c->next[1])		/* it was written over */
		goto step;
	/* the assembly looks for loops only at the start of a line */
	todo = (first || !p->lines) && p->pcb + c->pc - p->known + 16 < 33 ? CPU_WAIT : cpu_run(p, m);
	while (todo == CPU_WAIT) {
		stop = p->stop;
		if (!cpu_wait(p, m, stop) || md_past(m->clock, stop))
			goto out;
		cpu_until(p, m, stop);
		todo = cpu_run(p, m);
	}
	if (todo)
		cpu_finish(p, todo);
	goto out;
step:
	CPU_SEEN("not possible");
	m68k_step(c);
	cpu_banks(p);
out:
	*line_at = p->line_at;
	return (int)p->looked;
}
QUICK
