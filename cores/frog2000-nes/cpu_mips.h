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
 * What comes often has a short way that gives the same as cpu.h: the copy of the sprites (sprites_at_once()), a byte for the
 * samples between instructions that need only memory (sample_soon()), the beginning and the end of an interrupt
 * (sequence_at_once()).  Each of them first looks whether anything else is near.
 *
 * Loops that only wait.  learn() looks at the place where the assembly was when its time was over: is it a loop of a few
 * instructions that reads memory and changes nothing?  Then it remembers its head, and from then on the assembly calls
 * cpu_wait() when it goes back to this head.  If one more round would leave all registers as they are, all rounds that end
 * before until are over at once.  Loops that wait for a bit of 2002 are found when they read it: poll().
 *
 * A known difference to cpu.h: a program that runs over the end of a bank into the next one without a jump, where the two do
 * not lie one behind the other in the file: the assembly reads on in the file.  None of 65 games did it once in 900 pictures.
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

static inline void pages_are(uint32_t *p, unsigned i, uint32_t less)	/* nothing stands at 4000: registers go to C */
{
	uint32_t at = less ? less + (i << 11) : 0, more = less ? 256 : 0;

	if (*p != at)
		for (unsigned k = 0; k < 8; k++, at += more)
			p[k] = at;
}
static void remap(void)				/* what the board has changed, 8 KiB at once: cart.c says where */
{
	unsigned which = nes_map_new;

	nes_map_new = 0;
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
		case 3:					/* sprites that are spoilt when rendering begins have other patterns */
			if (!write)
				return;
		}
		if (cart.watch)
			plan_cart(c);
	} else if (a >= 0x4020) {
		if (nes_map_new) {		/* there is a board that changes them when it is read */
			remap();
			maps_moved = true;
		}
		if (cart.counts | cart.watch && !(write && a >= cart.calm && a < cart.calm_end))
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
	if ((is_get(strobe_at) ? strobe_at : strobe_at + 1) >= clock)
		return;
	if (nes.cpu.strobe_line | nes.cpu.strobe)
		memcpy(nes.cpu.shift, nes.cpu.pressed, 2);
	nes.cpu.strobe_line = nes.cpu.strobe;
	strobe_at = NEVER;
}
static void pads_strobe(uint8_t v, int32_t clock)
{
	if (strobe_at != NEVER)
		pads_to(clock);
	nes.cpu.strobe = v;
	strobe_at = clock;
}
static int32_t pad_at[2];			/* the clock of the last read */
static uint8_t pad_read(unsigned port, int32_t clock)
{
	if (strobe_at != NEVER)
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

/* 256 bytes of plain memory go to the sprites: machine.c, dma().  A byte for the samples takes the place of one of the reads, so
 * that the rest comes two clocks later.  Nobody can tell that from all of them at once if the chip does not draw: in the blank
 * at the beginning of a picture */
enum { SURELY_BLANK = 2380 };
static bool sprites_at_once(uint16_t a)
{
	int32_t first = nes.clk + 1, end;
	uint32_t from = cpu_block.rd[nes.cpu.sprite_page];

	first += !is_get(first);
	end = first + 512;
	if (!from || !is_memory(a) || nobody_knows || nes.apu.seq_clear)
		return false;
	if (dma_e <= end && (end > SURELY_BLANK - 8 || nes.apu.dmc_left < 4 || nes.apu.dmc_want == 3 ||
			!is_memory(0x8000 | nes.apu.dmc_at) || !is_memory(0x8000 | (nes.apu.dmc_at + 3))))
		return false;
	while (dma_e <= end) {
		int32_t get = (dma_e > nes.clk ? dma_e : nes.clk) + 2;

		get += !is_get(get);
		apu_to(get);
		apu_dmc_byte(read_at(0x8000 | nes.apu.dmc_at, a, BY_SAMPLES, get), get);
		plan_apu(get);
		end = get < end ? end + 2 : get + 1;
	}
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
static uint32_t known, known_last;		/* the loop that it found last */
static void learn(void)				/* the time was over at st.pc: was the program in such a loop? */
{
	const uint8_t *here = (const uint8_t *)(uintptr_t)st.pc, *last;

	if ((st.pc >= known && st.pc <= known_last) || !in_one_piece(st.pc))
		return;
	for (unsigned back = 0; back < 10; back++) {
		if (((st.pc & 255) < back) || !loop_at(here - back, &last) || last < here)
			continue;
		known = st.pc - back;
		known_last = (uint32_t)(uintptr_t)last;
		if (*last == 0x4c)
			st.waitj = known;
		else
			(&st.wait0)[*last >> 5] = known;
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
	int32_t cy = (int32_t)st.cy, round = in_one_piece(pc) ? (int32_t)loop_at((const uint8_t *)(uintptr_t)pc, &last) : 0;

	if (round && cy > round && same_again((const uint8_t *)(uintptr_t)pc, last))
		return (uint32_t)((cy - 1) / round * round);
	if (cy > 40) {
		wait_n = pc == wait_pc ? wait_n + 1 : 0;
		wait_pc = pc;
		if (wait_n > 8)
			for (unsigned i = 0; i < 9; i++)		/* it does something in between: nothing to gain here */
				if ((&st.wait0)[i] == pc)
					(&st.wait0)[i] = known_last = 0;
	}
	return 0;
}

/* The program reads 2002 at clock c, and v is the answer.  If it stands in a loop that asks again and again until a bit
 * changes: in so many clocks it will have asked for the last time before something changes, and is there again */
static int32_t poll(uint32_t pc, uint8_t v, int32_t c)
{
	const uint8_t *p = (const uint8_t *)(uintptr_t)pc;
	unsigned n = v, z = v, round = 4, k = 3;	/* what N and Z come from */
	int32_t left;
	bool bit = p[0] == 0x2c, again;

	if ((v & 0x80) || !(bit || p[0] == 0xad))	/* bit 7 goes off by the reading */
		return 0;
	if (bit)
		z = v & st.a;				/* BIT: V from bit 6, too */
	else if (p[3] == 0x29)
		n = z = v & p[4], round = 6, k = 5;
	else if (p[3] == 0x0a)				/* ASL: N from bit 6 */
		n = z = v << 1 & 255, round = 6, k = 4;
	if (p[k + 1] != (uint8_t)-(k + 2))
		return 0;
	switch (p[k]) {
	case 0x10: again = !(n & 0x80); break;
	case 0x30: again = n & 0x80; break;
	case 0x50: again = bit && !(v & 0x40); break;
	case 0x70: again = bit && v & 0x40; break;
	case 0x90: again = k == 4; break;		/* C from bit 7 */
	case 0xf0: again = !z; break;
	case 0xd0: again = z; break;
	default: return 0;
	}
	if (!again)
		return 0;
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

static uint32_t calm, calm_n;			/* n addresses from calm on: a write there never changes when something happens */
static uint32_t cpu_out(uint32_t a, uint32_t v, uint32_t pc)
{
	int32_t c = until - (int32_t)st.cy - 1;

	a &= 0xffff;
	LOG("out", c, pc - st.pcb);
	if (a - calm < calm_n) {
		nes.cpu.bus = nes.cpu.inner = (uint8_t)v;
		cart_write((uint16_t)a, (uint8_t)v, c);
		if (!nes_map_new)
			return 0;
		remap();
	} else if ((a & 0xe000) == 0x2000 && !cart.watch && (a & 7) > 1) {
		ppu_write(a & 7, (uint8_t)v, c);
		return 0;
	} else {
		before(c);
		maps_moved = false;
		write_at((uint16_t)a, (uint8_t)v, c);
		behind(c);
		if (!maps_moved)
			return 0;
	}
	pc = moved(pc);
	if (!until)
		st.cy = (uint32_t)(until - c - 1);
	return pc;
}

/* ---------------------------------------------------------------- a byte for the sample channel */

/* Up to 70 times in a picture the unit of the samples stops the processor for three or four clocks.  If the instructions around
 * that clock need nothing but plain memory and nothing else is near, then nobody can tell whether the processor stood still in
 * the middle of one of them or before the next one: so the byte comes now, and the clock moves on by as much.
 *
 * What an instruction is like that may stand there; 0: another one.  Bits 0-2 its clocks, 3-4 its bytes, 5-6 how many clocks
 * at its end write (in those it cannot be stopped), 7-: what else has to be known */
enum { IN, AT, BY_X, BY_Y, BY_ZY, BRANCH, JUMP, CALL, BACK };	/* IN: nothing.  AT: whether there is memory at its address; BY_...: the
						 * same, and a register.  CALL writes in its clocks 3 and 4 */
#define K(clocks, bytes, what, writes) (uint16_t)((clocks) | (bytes) << 3 | (writes) << 5 | (what) << 7)
#define READS(c) [c + 4] = K(3, 2, IN, 0), [c + 8] = K(2, 2, IN, 0), [c + 0xc] = K(4, 3, AT, 0), [c + 0x10] = K(5, 2, BY_ZY, 0), \
	[c + 0x14] = K(4, 2, IN, 0), [c + 0x18] = K(4, 3, BY_Y, 0), [c + 0x1c] = K(4, 3, BY_X, 0)
#define CHANGES(c) [c] = K(5, 2, IN, 2), [c + 8] = K(6, 3, AT, 2), [c + 0x10] = K(6, 2, IN, 2), [c + 0x18] = K(7, 3, BY_X, 2)
#define BRANCHES(c) [c] = K(2, 2, BRANCH, 0), [c + 0x20] = K(2, 2, BRANCH, 0), [c + 0x40] = K(2, 2, BRANCH, 0), [c + 0x60] = K(2, 2, BRANCH, 0)
enum { ONE = K(2, 1, IN, 0), TWO = K(2, 2, IN, 0), ZERO = K(3, 2, IN, 0), ZERO_BY = K(4, 2, IN, 0), FAR_ = K(4, 3, AT, 0),
	PUTS = K(3, 2, IN, 1), PUTS_BY = K(4, 2, IN, 1), PUTS_FAR = K(4, 3, AT, 1) };
static const uint16_t kinds[256] = {
	READS(0x01), READS(0x21), READS(0x41), READS(0x61), READS(0xa1), READS(0xc1), READS(0xe1),
	CHANGES(0x06), CHANGES(0x26), CHANGES(0x46), CHANGES(0x66), CHANGES(0xc6), CHANGES(0xe6), BRANCHES(0x10), BRANCHES(0x90),
	[0xa0] = TWO, [0xa2] = TWO, [0xc0] = TWO, [0xe0] = TWO, [0x24] = ZERO, [0xa4] = ZERO, [0xa6] = ZERO, [0xc4] = ZERO, [0xe4] = ZERO,
	[0xb4] = ZERO_BY, [0xb6] = ZERO_BY, [0x2c] = FAR_, [0xac] = FAR_, [0xae] = FAR_, [0xcc] = FAR_, [0xec] = FAR_,
	[0xbc] = K(4, 3, BY_X, 0), [0xbe] = K(4, 3, BY_Y, 0),
	[0x84] = PUTS, [0x85] = PUTS, [0x86] = PUTS, [0x94] = PUTS_BY, [0x95] = PUTS_BY, [0x96] = PUTS_BY, [0x8c] = PUTS_FAR,
	[0x8d] = PUTS_FAR, [0x8e] = PUTS_FAR, [0x9d] = K(5, 3, BY_X, 1), [0x99] = K(5, 3, BY_Y, 1), [0x91] = K(6, 2, BY_ZY, 1),
	[0x0a] = ONE, [0x2a] = ONE, [0x4a] = ONE, [0x6a] = ONE, [0x18] = ONE, [0x38] = ONE, [0x88] = ONE, [0x8a] = ONE, [0x98] = ONE,
	[0x9a] = ONE, [0xa8] = ONE, [0xaa] = ONE, [0xb8] = ONE, [0xba] = ONE, [0xc8] = ONE, [0xca] = ONE, [0xd8] = ONE, [0xe8] = ONE,
	[0xea] = ONE, [0xf8] = ONE, [0x48] = K(3, 1, IN, 1), [0x68] = K(4, 1, IN, 0),
	[0x20] = K(6, 3, CALL, 0), [0x4c] = K(3, 3, JUMP, 0), [0x60] = K(6, 1, BACK, 0),
};
/* The assembly has stopped at st.pc because of dma_e.  True: it can go on, with st.cy.  False: cpu.h has to do it */
static bool sample_soon(void)
{
	int32_t clock = until - (int32_t)st.cy, e = clock, wants = dma_e, stop, get;
	uint32_t pc = st.pc - st.pcb, near = (uint32_t)clock + 30;
	bool wrote = false;

	if (saw_nmi | saw_irq | nobody_knows | nes.apu.seq_clear || nmi_e < (int32_t)near || over_e < (int32_t)near ||
			(irq_e < (int32_t)near && (!(st.di & FLAG_I) || irq_e >= clock - 1)))
		return false;
	for (;; e = stop) {
		const uint8_t *p = (const uint8_t *)(uintptr_t)(cpu_block.rd[pc >> 8 & 255] + (pc & 255));
		unsigned kind, writes, what, page;
		uint32_t a;
		bool in_memory = cpu_block.wr[pc >> 8 & 255];	/* an instruction before this one, or a CALL, may write into it */

		if ((uintptr_t)p < 256 || (pc & 255) > 253 || (wrote && in_memory))
			break;
		if (!(kind = kinds[*p]))
			break;
		stop = e + (kind & 7);
		writes = kind >> 5 & 3;
		what = kind >> 7;
		if (what == CALL && in_memory)
			break;
		wrote |= writes || what == CALL;
		a = p[1] | p[2] << 8;
		page = a >> 8;
		pc += kind >> 3 & 3;
		if (what > AT && what != JUMP && what != CALL && e != clock)
			break;				/* registers are known only for the first one */
		switch (what) {
		case BY_ZY:
			a = nes.ram[p[1]] | nes.ram[(p[1] + 1) & 255] << 8;
			page = a >> 8;
			/* fall through */
		case BY_Y:
		case BY_X:
			a += what == BY_X ? st.x : st.y;
			stop += !writes && page != a >> 8;
			/* fall through */
		case AT:
			if (!cpu_block.rd[a >> 8 & 255] || !cpu_block.rd[page] || (writes && !cpu_block.wr[a >> 8 & 255]))
				goto enough;
			break;
		case BRANCH:
			a = *p >> 6;
			a = a == 0 ? st.nz >> 31 : a == 1 ? st.vf >> 7 & 1 : a == 2 ? st.cf & 1 : !st.nz;
			if (a == (*p >> 5 & 1)) {
				a = pc + (uint32_t)(int8_t)p[1];
				stop += 1 + ((a ^ pc) >> 8 & 1);
				pc = a;
			}
			break;
		case JUMP:
		case CALL:
			pc = a;
			break;
		case BACK:
			if (stop <= wants) {		/* where to?  The assembly will know */
				until = stop;
				st.cy = (uint32_t)(stop - clock);
				return true;
			}
			break;
		}
		if (stop <= wants)
			continue;
		/* it is stopped in the first clock from wants on in which it reads */
		get = wants > e ? wants : e;
		if (what == CALL && (get == e + 3 || get == e + 4))
			get = e + 5;
		if (get >= stop - (int32_t)writes) {
			get = stop;
			if (!cpu_block.rd[pc >> 8 & 255])
				return false;
		}
		a = nes.apu.dmc_at | 0x8000;
		if (!cpu_block.rd[a >> 8] || cpu_block.wr[a >> 8])
			return false;
		e = get;
		get += 2;
		get += !is_get(get);
		if (!apu_dmc_soon((const uint8_t *)(uintptr_t)(cpu_block.rd[a >> 8] + (a & 255)), get))
			return false;
		dma_e = apu_dma_at();
		clock += get + 1 - e;
		until = deadline(st.di & FLAG_I);
		st.cy = (uint32_t)(until - clock);
		return until > clock;
	}
enough:							/* up to this one the assembly can go on */
	if (e == clock)
		return false;
	until = e;
	st.cy = (uint32_t)(e - clock);
	return true;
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

/* An interrupt begins, or it is over, or is allowed or forbidden: that comes in every picture, and nothing of it touches more than
 * the stack and the program.  If nothing else is near it is done at once, and not clock by clock.  False: not done */
static bool sequence_at_once(void)
{
	cpu_t *c = &nes.cpu;
	int32_t near = nes.clk + 10;
	uint8_t *stack = nes.ram + 0x100, p;
	uint16_t to;
	const uint8_t *from;
	uint32_t at = cpu_block.rd[c->pc >> 8];
	bool irq = irq_e < near;

	if (nmi_e < near || dma_e < near || over_e < near || !at || !cpu_block.rd[(c->pc + 1) >> 8] || nobody_knows | nes.apu.seq_clear | c->nmi_late | c->sprite_dma | c->jammed)
		return false;
	if (c->take) {
		if (c->take == TAKE_RESET || !cpu_block.rd[0xff])
			return false;
		from = (const uint8_t *)(uintptr_t)(cpu_block.rd[0xff] + (c->take == TAKE_NMI ? 0xfa : 0xfe));
		stack[c->s--] = (uint8_t)(c->pc >> 8);
		stack[c->s--] = (uint8_t)c->pc;
		stack[c->s--] = c->p | FLAG_U;
		c->p |= FLAG_I;
		c->pc = (uint16_t)(from[0] | from[1] << 8);
		c->bus = c->inner = from[1];			/* and where it goes there may be no memory */
		c->take = TAKE_NOTHING;
		nes.clk += 7;
		return true;
	}
	switch (*(const uint8_t *)(uintptr_t)(at + (c->pc & 255))) {
	case 0x40:					/* RTI */
		p = stack[(c->s + 1) & 255] & (uint8_t)~(FLAG_B | FLAG_U);
		if (irq && !(p & FLAG_I))
			return false;
		c->s += 3;
		c->p = p;
		c->pc = (uint16_t)(stack[(c->s - 1) & 255] | stack[c->s] << 8);
		c->bus = c->inner = stack[c->s];
		nes.clk += 6;
		return true;
	case 0x60:					/* RTS to the first byte of a page: the assembly leaves it to C */
		to = (uint16_t)(stack[(c->s + 1) & 255] | stack[(c->s + 2) & 255] << 8);
		if ((irq && !(c->p & FLAG_I)) || !cpu_block.rd[to >> 8])
			return false;
		c->bus = c->inner = *(const uint8_t *)(uintptr_t)(cpu_block.rd[to >> 8] + (to & 255));
		c->s += 2;
		c->pc = to + 1;
		nes.clk += 6;
		return true;
	case 0x28:					/* PLP, CLI, SEI look for an interrupt before they change the flag */
		if (irq)
			return false;
		c->p = stack[++c->s] & (uint8_t)~(FLAG_B | FLAG_U);
		nes.clk += 4;
		break;
	case 0x58:
		if (irq && !(c->p & FLAG_I))
			return false;
		c->p &= (uint8_t)~FLAG_I;
		nes.clk += 2;
		break;
	case 0x78:
		if (irq && !(c->p & FLAG_I))
			return false;
		c->p |= FLAG_I;
		nes.clk += 2;
		break;
	default:
		return false;
	}
	c->pc++;
	return true;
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
		if (nes.cpu.sprite_dma && !nes.cpu.take && !nes.cpu.nmi_late && !nes.cpu.jammed && least(nmi_e, over_e) > nes.clk + 520 &&
				sprites_at_once(nes.cpu.pc))
			continue;			/* otherwise it belongs to the next instruction */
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
		if (!sequence_at_once())
			cpu_step();
	}
}

static void cpu_c(unsigned why)
{
	if (!(why & 1) && until - (int32_t)st.cy + 6 >= dma_e && sample_soon())
		return;
	from_asm(why);
	LOG(why == 0 ? "time" : why == 1 ? "rare" : why == 2 ? "branch" : "nz", nes.clk, nes.cpu.pc);
	if (why == 1) {
		nes.cpu.nmi_late = nmi_e < nes.clk;	/* in the last clock of the instruction before: this one sees it */
		if (irq_cart < nes.clk && goes_off())
			plan_cart(nes.clk - 1);		/* CLI, PLP, RTI: is it still there? */
		if (!sequence_at_once())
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
		st.stop = 0;
		cpu_mips_run(&nes);
	}
	if (strobe_at != NEVER)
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
	calm = cart.counts | cart.watch ? cart.calm : 0x4100;		/* all but the registers, if it has no interrupt */
	calm_n = cart.counts | cart.watch ? cart.calm_end - cart.calm : 0xbf00;
	memset(&st.wait0, 0, 9 * sizeof(st.wait0));
	known_last = 0;
}
#undef st
