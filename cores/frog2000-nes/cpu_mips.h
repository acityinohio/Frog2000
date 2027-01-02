/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.h: puts the fast 6502 (made by cpu_mips.py) into the machine.  machine.c includes it when CPU_ASM is set, in
 * place of its part that goes clock by clock.
 *
 * The assembly does instructions that need nothing but plain memory, and calls C for single accesses to everything else
 * (cpu_in, cpu_out).  It never looks for interrupts: before it runs, plan_...() ask every part when something can happen
 * next if nobody touches anything, and after an access that can change that they ask again.  So there is one clock,
 * until, at which the assembly has to stop: with the first instruction that ends there or later.  Then cpu_c() works out
 * what the processor saw (settle()), does by cpu.h what the assembly cannot do (cpu_step()), and lets it go on.
 *
 * In these words, with e the clock in which the next instruction begins (nes.clk), facts/cpu.md 9:
 *	nmi_e, irq_e	the clock at whose end the line is active for the first time.  The instruction saw it if that is at
 *			most e - 2; a taken branch within its page if it is at most e - 3
 *	dma_e		the clock in which the unit of the samples first wants to stop the processor: what the instruction does in
 *			that clock counts, so cpu.h does all instructions that can last until then
 *	over_e		the picture is over with the first e that is not less
 *
 * Loops that only wait.  learn() looks at the place where the assembly was when its time was over: is it a loop of a few
 * instructions that reads memory and changes nothing?  Then it remembers its head, and from then on the assembly calls
 * cpu_wait() when it goes back to this head.  If the round before was a whole one, all rounds that end before until are
 * over at once.  Loops that wait for a bit of 2002 are found when they read it: poll().
 *
 * Known differences to cpu.h: a program that runs over the end of a bank into the next one without a jump, where the two do
 * not lie one behind the other in the file: the assembly reads on in the file.  A JSR that writes over its own last byte.
 *
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include "cpu_mips_regs.h"

extern char cpu_mips_tables[];
void cpu_mips_run(nes_t *);

/* The maps and the block of registers lie in front of the work RAM, which is the beginning of nes: one register reaches all */
enum { CPU_ROOM = CPU_BEFORE - 2 * 257 * 4 - sizeof(struct cpu_mips) };
static struct { uint32_t rd[257], wr[257]; struct cpu_mips st; uint8_t room[CPU_ROOM]; nes_t n; } cpu_block __attribute__((aligned(4096), used));
_Static_assert(offsetof(__typeof__(cpu_block), n) == CPU_BEFORE && CPU_BEFORE == 2304 && offsetof(nes_t, ram) == 0, "cpu_mips.py knows these places");
__asm__(".globl nes\n\t.type nes, @object\n\t.set nes, cpu_block + 2304");
#define st cpu_block.st

static int32_t until;				/* st.cy is until - the clock */
static int32_t nmi_e, irq_e, dma_e, over_e;
static int32_t irq_apu, irq_cart;		/* irq_e is the earlier one */
static bool nobody_knows;			/* the interrupt of the cartridge cannot be told in advance: cpu.h does everything */
static bool saw_nmi, saw_irq;			/* something has changed since then, but the instruction under way saw it */

static inline int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }

/* ---------------------------------------------------------------- plans */

/* The interrupt of the lines counter in an MMC5 goes off by itself when the picture is over.  As long as I is set nobody
 * needs to know; whoever does not leave it alone asks again */
static inline bool goes_off(void) { return cart.mapper == 5; }

/* c: the access of this clock is done, or it is the clock before the picture */
static void plan_apu(int32_t c)
{
	apu_to(c + 1);
	/* a flag that 4015 has read goes off within two clocks: no instruction behind this one sees it */
	if ((nes.apu.seq_irq && !nes.apu.seq_clear) || nes.apu.dmc_irq)
		irq_apu = least(irq_apu, c);
	else
		irq_apu = apu_irq_at();
	dma_e = apu_dma_at();
	irq_e = least(irq_apu, irq_cart);
}
static void plan_cart(int32_t c)
{
	nobody_knows = false;
	if (cart.counts)
		cart_to(c + 1);
	if (nes.board.irq) {
		irq_cart = least(irq_cart, c);
	} else {
		irq_cart = cart.counts ? cart_irq_at() : NEVER;
		if (cart.watch) {
			int32_t at = ppu_irq_at();

			nobody_knows = !at;
			irq_cart = at ? least(irq_cart, at) : NEVER;
		}
	}
	irq_e = least(irq_apu, irq_cart);
}
static void plan_ppu(int32_t from)
{
	nmi_e = ppu_nmi_at(from);
	over_e = ppu_over_at();
}
static int32_t deadline(bool off)		/* off: interrupts are not allowed */
{
	int32_t t = least(over_e, least(nmi_e + 2, dma_e - 6));

	return nobody_knows ? 0 : off ? t : least(t, irq_e + 2);
}

/* ---------------------------------------------------------------- the map */

static inline void pages_are(uint32_t *p, unsigned i, uint32_t less)
{
	uint32_t at = less ? less + (i << 11) : 0, more = less ? 256 : 0;

	if (*p == at && i != 8)
		return;
	for (unsigned k = 0; k < 8; k++, at += more)
		p[k] = at;
	if (i == 8)					/* 4000-40FF: registers, what stands behind them goes to C, too */
		p[0] = 0;
}
static void remap(void)				/* what the board has changed, 8 KiB at once: cart.c says where */
{
	unsigned which = nes_rd_new;

	nes_rd_new = 0;
	for (unsigned i = 0; which; which >>= 1, i += 4)
		if (which & 1)
			for (unsigned k = i; k < i + 4; k++) {
				pages_are(cpu_block.rd + 8 * k, k, nes_rd[k]);
				pages_are(cpu_block.wr + 8 * k, k, nes_wr[k]);
			}
}
/* the program lies somewhere else now: what to add to its place */
static uint32_t moved(uint32_t pc)
{
	uint32_t at = pc - st.pcb, page = cpu_block.rd[at >> 8 & 255], more;

	if (!page) {				/* nowhere: the instruction is over, and cpu.h goes on */
		until = 0;
		return 0;
	}
	more = page - (at & 0xff00) - st.pcb;
	st.pcb += more;
	return more;
}

/* ---------------------------------------------------------------- what an access can change: machine.c calls it behind each */

static bool maps_moved;				/* the program may lie somewhere else now */
static void touched(uint16_t a, uint16_t held, bool write, int32_t c)
{
	if (a >= 0x2000 && a < 0x4000) {
		switch (a & 7) {
		case 0:
			if (write)
				plan_ppu(c);
			break;
		case 1:
			if (write) {
				plan_ppu(c);
				if (cart.watch)
					plan_cart(c);
			}
			return;
		case 2:
			if (!write && c + 3 >= nmi_e)
				plan_ppu(c);
			return;
		case 3:
			return;
		}
		if (cart.watch)
			plan_cart(c);
	} else if (a >= 0x4020) {
		if (nes_rd_new) {		/* there is a board that changes them when it is read */
			remap();
			maps_moved = true;
		}
		if (cart.counts | cart.watch)
			plan_cart(c);
	}
	if ((held & 0xffe0) == 0x4000) {
		unsigned r = a & 0x1f;

		if (r == 0x15 || (write && (r == 0x10 || r == 0x17)))
			plan_apu(c);
		if (write && r == 0x14)
			over_e = 0;			/* the next instruction is a long one, and one for cpu.h: go_on() asks again before */
	}
}

/* ---------------------------------------------------------------- the pads, seldom brought up */

/* machine.c does the same clock by clock: pads_end_of_clock() */
static int32_t strobe_at;			/* the clock of the last write to 4016: its effect comes at the end of the next get clock */
static void pads_to(int32_t clock)
{
	if (strobe_at == NEVER || (is_get(strobe_at) ? strobe_at : strobe_at + 1) >= clock)
		return;
	if (nes.cpu.strobe_line | nes.cpu.strobe)
		memcpy(nes.cpu.shift, nes.cpu.pressed, 2);
	nes.cpu.strobe_line = nes.cpu.strobe;
	strobe_at = NEVER;
}
static void pads_strobe(uint8_t v, int32_t clock)
{
	pads_to(clock);
	nes.cpu.strobe = v;
	strobe_at = clock;
}
static int32_t pad_at[2];			/* the clock of the last read */
static uint8_t pad_read(unsigned port, int32_t clock)
{
	pads_to(clock);
	if (pad_at[port] != clock - 1) {
		if (nes.cpu.strobe_line) {
			pad_bit[port] = nes.cpu.pressed[port] & 1;
		} else {
			pad_bit[port] = nes.cpu.shift[port] & 1;
			nes.cpu.shift[port] = (uint8_t)(nes.cpu.shift[port] >> 1 | 0x80);
		}
	}
	pad_at[port] = clock;
	return pad_bit[port];
}

/* ---------------------------------------------------------------- cpu.h and its bus */

#include "cpu.h"

static void end_of_clock(void)
{
	int32_t clock = nes.clk++;

	if (nobody_knows || (irq_cart <= clock && goes_off())) {		/* as in the simple version */
		ppu_to(clock + 1);
		plan_cart(clock);
	}
	if (nes.apu.seq_clear) {
		apu_to(clock + 1);		/* 4015 was read, and its flag goes off within two clocks */
		irq_apu = nes.apu.seq_irq | nes.apu.dmc_irq ? least(irq_apu, clock) : apu_irq_at();
		irq_e = least(irq_apu, irq_cart);
	}
	if (clock + 1 >= dma_e)
		apu_to(clock + 1);
	cpu_lines(clock == nmi_e, clock >= irq_e);
}

/* 256 bytes of plain memory go to the sprites, and no other unit comes in between: machine.c, dma() */
static bool sprites_at_once(uint16_t a)
{
	int32_t first = nes.clk + 1, end;
	uint32_t from = cpu_block.rd[nes.cpu.sprite_page];

	first += !is_get(first);
	end = first + 512;
	if (!from || !is_memory(a) || dma_e < end + 4 || nobody_knows || nes.apu.seq_clear)
		return false;
	nes.cpu.sprite_dma = 0;
	ppu_sprites((const uint8_t *)(uintptr_t)from, first + 1);
	nmi_waits |= nmi_e >= nes.clk && nmi_e < end;
	nes.clk = end;
	if (cart.watch) {			/* other sprites, other patterns: another clock for its interrupt */
		ppu_to(end);
		plan_cart(end - 1);
	}
	return true;
}

uint8_t bus_read(uint16_t a)
{
	uint8_t v;

	if (nes.clk >= dma_e)
		apu_to(nes.clk);
	if (dma_wants(nes.clk) && !(nes.cpu.sprite_dma && sprites_at_once(a)))
		dma(a);
	v = read_at(a, a, BY_PROCESSOR, nes.clk);
	end_of_clock();
	return v;
}
void bus_write(uint16_t a, uint8_t v)
{
	if (nes.clk >= dma_e) {
		apu_to(nes.clk);
		if (nes.apu.dmc_want == 3 && samples_want(nes.clk)) {
			nes.apu.dmc_want = 0;
			nes.apu.dmc_when = NEVER;
			plan_apu(nes.clk - 1);
		}
	}
	write_at(a, v, nes.clk);
	end_of_clock();
}

/* ---------------------------------------------------------------- loops that wait */

/* The instructions that may stand in such a loop: how long they are, how many clocks they take.  None of them changes
 * memory, and the bytes that they read have to be memory.  0: another one.  Bits 0-1: bytes, 2-4: clocks */
static unsigned harmless(uint8_t code)
{
	switch (code) {
	case 0xa9: case 0xa2: case 0xa0: case 0x29: case 0x09: case 0xc9: case 0xe0: case 0xc0:
		return 2 | 2 << 2;
	case 0xa5: case 0xa6: case 0xa4: case 0x25: case 0x05: case 0xc5: case 0xe4: case 0xc4: case 0x24:
		return 2 | 3 << 2;
	case 0xad: case 0xae: case 0xac: case 0x2d: case 0x0d: case 0xcd: case 0xec: case 0xcc: case 0x2c:
		return 3 | 4 << 2;
	case 0xea: case 0x18: case 0x38: case 0xb8:
		return 1 | 2 << 2;
	}
	return 0;
}
enum { LOOP_BYTES = 18 };				/* six instructions */
/* does the program go on behind these bytes as it lies in our memory? */
static inline bool in_one_piece(uint32_t pc)
{
	uint32_t at = (pc - st.pcb + LOOP_BYTES) & 0xffff;

	return cpu_block.rd[at >> 8] == st.pcb + (at & 0xff00);
}
/* Is there a loop that begins at p?  Gives the clocks of a round, and where its last instruction is.  Branches in it are
 * those that are not taken as long as it waits: same_again() */
static unsigned loop_at(const uint8_t *p, const uint8_t **last)
{
	unsigned clocks = 0;
	const uint8_t *head = p;

	for (unsigned n = 0; n < LOOP_BYTES / 3; n++) {
		uint8_t code = *p;
		unsigned h = harmless(code);

		if (h) {
			if ((h & 3) == 3 && !cpu_block.rd[p[2]])
				return 0;
			p += h & 3;
			clocks += h >> 2;
		} else if ((code & 0x1f) == 0x10) {
			if (p + 2 + (int8_t)p[1] == head) {
				*last = p;
				return clocks + 3 + ((((uintptr_t)p + 2) ^ (uintptr_t)head) >> 8 & 255 ? 1 : 0);
			}
			p += 2;
			clocks += 2;
		} else if (code == 0x4c) {
			*last = p;
			return p[1] == (((uintptr_t)head - st.pcb) & 255) && p[2] == (((uintptr_t)head - st.pcb) >> 8 & 255) ? clocks + 3 : 0;
		} else {
			return 0;
		}
	}
	return 0;
}
static void learn(void)				/* the time was over at st.pc: was the program in such a loop? */
{
	const uint8_t *here = (const uint8_t *)(uintptr_t)st.pc, *last;

	if (!in_one_piece(st.pc))
		return;
	for (unsigned back = 0; back < 10; back++) {
		if (((st.pc & 255) < back) || !loop_at(here - back, &last) || last < here)
			continue;
		if (*last == 0x4c)
			st.waitj = st.pc - back;
		else
			(&st.wait0)[*last >> 5] = st.pc - back;
		return;
	}
}
/* The program is at the head p of such a loop, with the registers in st.  Does it go once round the straight way, and has it the
 * same registers then?  If nobody changes memory, it does so for ever */
static bool same_again(const uint8_t *p, const uint8_t *last)
{
	uint32_t a = st.a, x = st.x, y = st.y, nz = st.nz, cf = st.cf, vf = st.vf & 128;

	for (;;) {
		uint8_t code = *p;
		unsigned bytes = harmless(code) & 3, v = p[1];

		if (code == 0x4c)
			break;
		if (!bytes) {				/* a branch: bits 6-7 say which flag, bit 5 what it has to be */
			bool is = code < 0x40 ? nz >> 31 : code < 0x80 ? vf : code < 0xc0 ? cf : !nz;

			if ((is == (code >> 5 & 1)) != (p == last))
				return false;
			if (p == last)
				break;
			p += 2;
			continue;
		}
		if (bytes == 3)
			v = *(const uint8_t *)(uintptr_t)(cpu_block.rd[p[2]] + v);
		else if (code & 4)
			v = nes.ram[v];
		p += bytes;
		switch (code & (bytes == 1 ? 0xff : 0xe3)) {	/* the columns differ only in where the byte comes from */
		case 0xa1: a = v; nz = a << 24; break;			/* LDA */
		case 0x21: a &= v; nz = a << 24; break;			/* AND */
		case 0x01: a |= v; nz = a << 24; break;			/* ORA */
		case 0xa2: x = v; nz = x << 24; break;
		case 0xa0: y = v; nz = y << 24; break;
		case 0xc1: cf = a >= v; nz = (a - v) << 24; break;	/* CMP, CPX, CPY */
		case 0xe0: cf = x >= v; nz = (x - v) << 24; break;
		case 0xc0: cf = y >= v; nz = (y - v) << 24; break;
		case 0x20:						/* BIT */
			vf = v << 1 & 128;
			nz = v << 24;
			if (!(a & v)) {
				if (nz >> 31)
					return false;			/* N and Z at once: the assembly does not know that */
				nz = 0;
			}
			break;
		case 0x18: cf = 0; break;
		case 0x38: cf = 1; break;
		case 0xb8: vf = 0; break;
		}
	}
	return a == st.a && x == st.x && y == st.y && cf == st.cf && vf == (st.vf & 128) && nz >> 31 == st.nz >> 31 && !nz == !st.nz;
}
/* The program goes back to the head of such a loop at pc, and st.cy clocks are left.  How many of them pass in rounds that
 * change nothing?  The last ones are done by the assembly.  The first rounds may still change a flag or a register */
static uint32_t wait_pc;			/* a head where it was not so, */
static unsigned wait_n;				/* and how often */
static uint32_t cpu_wait(uint32_t pc)
{
	const uint8_t *last;
	int32_t cy = (int32_t)st.cy, round = (int32_t)loop_at((const uint8_t *)(uintptr_t)pc, &last);

	if (round && cy > round && in_one_piece(pc) && same_again((const uint8_t *)(uintptr_t)pc, last))
		return (uint32_t)((cy - 1) / round * round);
	if (cy > 40) {
		wait_n = pc == wait_pc ? wait_n + 1 : 0;
		wait_pc = pc;
		if (wait_n > 8)
			for (unsigned i = 0; i < 9; i++)		/* it does something in between: nothing to gain here */
				if ((&st.wait0)[i] == pc)
					(&st.wait0)[i] = 0;
	}
	return 0;
}

/* The program reads 2002 at clock c, and v is the answer.  If it stands in a loop that asks again and again until a bit
 * changes: in so many clocks it will have asked for the last time before something changes, and is there again */
static int32_t poll(uint32_t pc, uint8_t v, int32_t c)
{
	const uint8_t *p = (const uint8_t *)(uintptr_t)pc;
	unsigned flags, round = 4, k = 3;
	int32_t left;

	if ((v & 0x80) || (p[0] != 0xad && p[0] != 0x2c))	/* bit 7 goes off by the reading */
		return 0;
	flags = v;					/* LDA: N from bit 7; BIT: V from bit 6, too */
	if (p[0] == 0xad && p[3] == 0x29) {
		flags &= p[4];
		round += 2;
		k = 5;
	}
	if (p[k + 1] != (uint8_t)-(k + 2))
		return 0;
	switch (p[k]) {
	case 0x10: break;				/* BPL: N is 0 */
	case 0x50: if (p[0] != 0x2c || (v & 0x40)) return 0; break;
	case 0x70: if (p[0] != 0x2c || !(v & 0x40)) return 0; break;
	case 0xf0: if (p[0] != 0xad || flags) return 0; break;
	case 0xd0: if (p[0] != 0xad || !flags) return 0; break;
	default: return 0;
	}
	round += 3 + ((pc ^ (pc + k + 2)) >> 8 & 255 ? 1 : 0);
	left = least(until - c - 1, ppu_flags_at(c) - c) - 1;	/* the last reading at most there */
	return left < (int32_t)round ? 0 : left / (int32_t)round * (int32_t)round;
}

/* ---------------------------------------------------------------- the assembly asks for one access */

/* the instruction under way ends with the clock c.  Something may be another from now on: what did it see before? */
static inline void before(int32_t c)
{
	if (nmi_e < c)
		saw_nmi = true;
	if (irq_e < c && !(st.di & FLAG_I))
		saw_irq = true;
}
static inline void behind(int32_t c)
{
	until = saw_nmi | saw_irq ? 0 : deadline(st.di & FLAG_I);
	st.cy = (uint32_t)(until - c - 1);
}

#ifdef CPU_LOG			/* test/cpu_log.py compares it with run -t */
#include <stdio.h>
static int pictures_;
#define LOG(what, clock, pc) fprintf(stderr, "L %d %d %04x %s\n", pictures_, (int)(clock), (unsigned)(pc) & 0xffff, what)
#else
#define LOG(what, clock, pc) (void)0
#endif

static uint32_t cpu_in(uint32_t a, uint32_t pc)
{
	int32_t c = until - (int32_t)st.cy - 1;
	uint8_t v;

	LOG("in", c, pc - st.pcb);

	if ((a & 0xe007) == 0x2002) {
		if (c + 3 < nmi_e) {				/* nothing of it can change what comes next */
			int32_t n;

			v = ppu_read(2, c);
			n = poll(pc, v, c);
			if (n) {
				v = ppu_read(2, c + n);
				st.cy -= (uint32_t)n;
			}
			return v;
		}
	} else if ((a & 0xfffe) == 0x4016) {
		return (a >> 8 & 0xe0) | pad_read(a & 1, c);
	}
	nes.cpu.bus = nes.cpu.inner = (uint8_t)(a >> 8);	/* what was on the bus last: the upper byte of the address */
	before(c);
	maps_moved = false;
	v = read_at((uint16_t)a, (uint16_t)a, BY_PROCESSOR, c);
	behind(c);
	if (maps_moved) {
		until = 0;				/* go_on() finds the program again */
		st.cy = (uint32_t)(until - c - 1);
	}
	return v;
}

static uint32_t cpu_out(uint32_t a, uint32_t v, uint32_t pc)
{
	int32_t c = until - (int32_t)st.cy - 1;

	a &= 0xffff;
	LOG("out", c, pc - st.pcb);
	if ((a & 0xe000) == 0x2000 && !cart.watch && (a & 7) > 1) {
		ppu_write(a & 7, (uint8_t)v, c);
		return 0;
	}
	before(c);
	maps_moved = false;
	write_at((uint16_t)a, (uint8_t)v, c);
	behind(c);
	if (!maps_moved)
		return 0;
	pc = moved(pc);
	if (!until)
		st.cy = (uint32_t)(until - c - 1);
	return pc;
}

/* ---------------------------------------------------------------- from one to the other */

static void from_asm(unsigned why)
{
	cpu_t *c = &nes.cpu;

	c->pc = (uint16_t)(st.pc - st.pcb);
	c->a = (uint8_t)st.a;
	c->x = (uint8_t)st.x;
	c->y = (uint8_t)st.y;
	c->s = (uint8_t)st.s;
	c->p = (uint8_t)(st.di | st.cf | (st.vf >> 1 & FLAG_V) | st.nz >> 31 << 7 | (!st.nz || why == 3 ? FLAG_Z : 0));
	nes.clk = until - (int32_t)st.cy;
}
static bool fits(void)
{
	return (nes.cpu.p & (FLAG_N | FLAG_Z)) != (FLAG_N | FLAG_Z) && !nes.cpu.jammed && !nes.cpu.sprite_dma && cpu_block.rd[nes.cpu.pc >> 8];
}
static void to_asm(void)
{
	const cpu_t *c = &nes.cpu;

	st.pc = cpu_block.rd[c->pc >> 8] + (c->pc & 255);
	st.pcb = st.pc - c->pc;
	st.a = c->a;
	st.x = c->x;
	st.y = c->y;
	st.s = c->s;
	st.nz = (uint32_t)(c->p & FLAG_N) << 24 | (c->p & FLAG_Z ? 0 : 1);
	st.cf = c->p & FLAG_C;
	st.vf = (uint32_t)(c->p & FLAG_V) << 1;
	st.di = c->p & (FLAG_D | FLAG_I);
	st.cy = (uint32_t)(until - nes.clk);
}

/* what did the last instruction of the assembly see of the interrupt lines?  last: the clock whose end it looked at */
static void settle(int32_t last)
{
	bool nmi = saw_nmi || nmi_e <= last;

	nes.cpu.take = nmi ? TAKE_NMI : saw_irq || (irq_e <= last && !(nes.cpu.p & FLAG_I)) ? TAKE_IRQ : TAKE_NOTHING;
	nes.cpu.nmi_late = !nmi && nmi_e < nes.clk;
	saw_nmi = saw_irq = false;
}

/* by cpu.h, until the assembly can go on: true, or until the picture is over */
static bool go_on(void)
{
	for (;;) {
		if (nmi_e < nes.clk) {				/* it was seen: the next one */
			ppu_to(nes.clk);
			plan_ppu(nes.clk);
		}
		if (nes.clk >= over_e) {
			ppu_to(nes.clk);
			plan_ppu(nes.clk);				/* a line that is shorter by a dot */
			if (nes.ppu.over)
				return false;
		}
		if (!nes.cpu.take && !nes.cpu.nmi_late && fits()) {
			until = deadline(nes.cpu.p & FLAG_I);
			if (until > nes.clk) {
#ifdef CPU_ONE
				until = nes.clk + 1;
#endif
				return true;
			}
		}
		LOG("step", nes.clk, nes.cpu.pc);
		cpu_step();
	}
}

static void cpu_c(unsigned why)
{
	from_asm(why);
	LOG(why == 0 ? "time" : why == 1 ? "rare" : why == 2 ? "branch" : "nz", nes.clk, nes.cpu.pc);
	if (why == 1) {
		nes.cpu.nmi_late = nmi_e < nes.clk;	/* in the last clock of the instruction before: this one sees it */
		if (irq_cart < nes.clk && goes_off())
			plan_cart(nes.clk - 1);		/* CLI, PLP, RTI: is it still there? */
		cpu_step();
	} else {
		if (why != 3 && !saw_nmi && !saw_irq)
			learn();
		settle(nes.clk - (why == 2 ? 3 : 2));
	}
	wait_pc = 0;
	st.stop = !go_on();
	if (!st.stop)
		to_asm();
}

static void all_plans(void)
{
	irq_apu = irq_cart = NEVER;
	ppu_to(nes.clk);
	plan_ppu(nes.clk);
	plan_apu(nes.clk - 1);
	plan_cart(nes.clk - 1);
}

void nes_frame(void)
{
	pad_at[0] = pad_at[1] = -2;
	strobe_at = nes.cpu.strobe_line == nes.cpu.strobe && !nes.cpu.strobe ? NEVER : -1;
	remap();
	all_plans();
	wait_pc = 0;
	if (go_on()) {
		to_asm();
		cpu_mips_run(&nes);
	}
	pads_to(nes.clk);
	ppu_to(nes.clk);
	apu_to(nes.clk);
	cart_to(nes.clk);
#ifdef CPU_LOG
	pictures_++;
#endif
	picture_over();
}

static void cpu_ready(void)			/* after power on, and when a state was loaded */
{
	st.tab = (uint32_t)(uintptr_t)cpu_mips_tables;
	st.f_in = (uint32_t)(uintptr_t)cpu_in;
	st.f_out = (uint32_t)(uintptr_t)cpu_out;
	st.f_c = (uint32_t)(uintptr_t)cpu_c;
	st.f_wait = (uint32_t)(uintptr_t)cpu_wait;
	/* With an index the processor reads before it writes.  Who notices that?  2000-5FFF; and the board 234 everywhere */
	st.odd = cart.mapper == 234 ? 0x10000 >> 6 : 0x6000 >> 6;
	memset(&st.wait0, 0, 9 * sizeof(st.wait0));
	nes_rd_new = 0xff;
}
#undef st
