/* SPDX-License-Identifier: MIT
 *
 * cpu.h: the processor, a 6502 without decimal mode, one access to the bus after the other.
 *
 * All functions are static: machine.c includes this file, and so does test/cpu.c, and each gives its own bus_read() and
 * bus_write() (nes.h).  Everything that an instruction does is in the order in which the chip does it, with each dummy
 * read and write (facts/cpu.md 7): one call of bus_read() or bus_write() is one clock of the processor.
 *
 * cpu_step() does one instruction, or the sequence of an interrupt in its place.  Registers are in nes.cpu.
 *
 * Interrupts.  Whoever makes the bus calls cpu_lines() once at the end of each clock, those of a DMA too, and says what
 * the lines were.  An instruction looks at them as they were in the clock before its last one (9.4): that is
 * cpu_look(), which is called behind the last access and takes what was there one clock earlier.  So it gives the old I
 * to CLI, SEI and PLP, which change it only then, and the new one to RTI (9.5).  What was found is in nes.cpu.take when
 * the instruction is over.  Nothing else is left behind but an NMI that it did not see: nes.cpu.nmi_late.
 *
 * Sources: facts/cpu.md sections 3 to 9; the lists nes6502/v1 of github.com/SingleStepTests/65x02 for ANE, LXA and JAM;
 * the texts in the source of AccuracyCoin (MIT, a test program for the console) for the odd stores.
 * No source of an emulator was read for it.
 *
 * What nobody knows, and how it is done here:
 * - ANE and LXA depend on a number K that differs from chip to chip (8.8).  LXA: K = FF, because instr_test-v5 wants it,
 *   and its sums come from a console; the lists have EE there, and test/cpu.c knows that.  ANE: K = EE, as the lists
 *   have it, since nobody else says anything.  No game is known that needs either.
 * - SHA and TAS have been seen to work in four ways on different consoles.  Here it is the one that the lists and most
 *   descriptions have: the high byte of the address is joined with A and X when a page is crossed (8.9).
 * - An interrupt that comes while a DMA holds the last clock of an instruction counts for this instruction (19.2).
 * - An NMI that comes in clocks 5 to 7 of a sequence is not lost (19.9).
 */
#ifndef CPU_H
#define CPU_H
#include "nes.h"

/* ---------------------------------------------------------------- the interrupt lines */

/* Only good within an instruction: cpu_step() makes them from nes.cpu */
static bool nmi_waits, nmi_waited;		/* an edge came, no answer yet: in the last clock, in the one before */
static bool irq_is, irq_was;			/* the level in the last clock, in the one before */

/* the end of a clock: did the line of the NMI fall in it (9.2), is that of the IRQ active (9.3)? */
static inline void cpu_lines(bool nmi_edge, bool irq)
{
	nmi_waited = nmi_waits;
	nmi_waits |= nmi_edge;
	irq_was = irq_is;
	irq_is = irq;
}

/* behind an access: what was there at the end of the clock before it?  A branch does this twice, and once is enough */
static inline void cpu_look(void)
{
	if (nmi_waited)
		nes.cpu.take = TAKE_NMI;	/* 9.9 */
	else if (irq_was && !(nes.cpu.p & FLAG_I))
		nes.cpu.take = TAKE_IRQ;
}

/* ---------------------------------------------------------------- flags and arithmetic (facts 5) */

#define A nes.cpu.a
#define X nes.cpu.x
#define Y nes.cpu.y
#define S nes.cpu.s
#define P nes.cpu.p
#define PC nes.cpu.pc

static inline void flag(unsigned which, bool on)
{
	P = (uint8_t)(on ? P | which : P & ~which);
}

static inline uint8_t zn(uint8_t v)
{
	flag(FLAG_Z, v == 0);
	flag(FLAG_N, v & 0x80);
	return v;
}

static inline void lda(uint8_t m) { A = zn(m); }
static inline void ldx(uint8_t m) { X = zn(m); }
static inline void ldy(uint8_t m) { Y = zn(m); }
static inline void lax(uint8_t m) { A = X = zn(m); }			/* 8.5 */
static inline void ora(uint8_t m) { A = zn(A | m); }
static inline void and(uint8_t m) { A = zn(A & m); }
static inline void eor(uint8_t m) { A = zn(A ^ m); }

static inline void adc(uint8_t m)					/* 5.2, and without decimal mode: 3.5 */
{
	unsigned sum = A + m + (P & FLAG_C);

	flag(FLAG_C, sum > 0xff);
	flag(FLAG_V, ~(A ^ m) & (A ^ sum) & 0x80);
	A = zn((uint8_t)sum);
}
static inline void sbc(uint8_t m) { adc((uint8_t)~m); }

static inline void compare(uint8_t r, uint8_t m)
{
	flag(FLAG_C, r >= m);
	zn((uint8_t)(r - m));
}
static inline void cmp(uint8_t m) { compare(A, m); }

static inline void bit(uint8_t m)
{
	flag(FLAG_Z, !(A & m));
	flag(FLAG_N, m & 0x80);
	flag(FLAG_V, m & 0x40);
}

static inline uint8_t asl(uint8_t m)					/* 5.3 */
{
	flag(FLAG_C, m & 0x80);
	return zn((uint8_t)(m << 1));
}
static inline uint8_t lsr(uint8_t m)
{
	flag(FLAG_C, m & 1);
	return zn(m >> 1);
}
static inline uint8_t rol(uint8_t m)
{
	unsigned in = P & FLAG_C;

	flag(FLAG_C, m & 0x80);
	return zn((uint8_t)(m << 1 | in));
}
static inline uint8_t ror(uint8_t m)
{
	unsigned in = P & FLAG_C;

	flag(FLAG_C, m & 1);
	return zn((uint8_t)(m >> 1 | in << 7));
}
static inline uint8_t inc(uint8_t m) { return zn((uint8_t)(m + 1)); }
static inline uint8_t dec(uint8_t m) { return zn((uint8_t)(m - 1)); }

static inline void nop(uint8_t m) { (void)m; }				/* 8.3: the read is done all the same */
static inline void las(uint8_t m) { A = X = S = zn(m & S); }		/* 8.10 */
static inline void anc(uint8_t m)					/* 8.6 from here on */
{
	and(m);
	flag(FLAG_C, A & 0x80);
}
static inline void alr(uint8_t m) { A = lsr(A & m); }
static inline void arr(uint8_t m)					/* 8.7 */
{
	A = zn((uint8_t)((A & m) >> 1 | (P & FLAG_C) << 7));
	flag(FLAG_C, A & 0x40);
	flag(FLAG_V, (A >> 6 ^ A >> 5) & 1);
}
static inline void axs(uint8_t m)
{
	uint8_t both = A & X;

	compare(both, m);
	X = (uint8_t)(both - m);
}
#define ANE_K 0xee							/* 8.8, 19.6: see above */
#define LXA_K 0xff
static inline void ane(uint8_t m) { A = zn((A | ANE_K) & X & m); }
static inline void lxa(uint8_t m) { lax((A | LXA_K) & m); }

/* ---------------------------------------------------------------- addresses (facts 6.1, 7.3) */

/* Each does all accesses of its mode up to the one that the instruction is there for, and gives the address of that */
static inline uint8_t operand(void) { return bus_read(PC++); }		/* clock 2, or 3: the byte behind */
static inline void idle(void) { bus_read(PC); }				/* clock 2 of an instruction of one byte: 7.2 */
static inline uint16_t imm(void) { return PC++; }
static inline uint16_t zp(void) { return operand(); }
static uint16_t zpi(uint8_t index)
{
	uint8_t d = operand();

	bus_read(d);
	return (uint8_t)(d + index);
}
static uint16_t absolute(void)
{
	uint8_t low = operand();

	return (uint16_t)(low | operand() << 8);
}

/* base + index.  The low byte is ready one clock before the high one: what is read at first has the old high byte.  A
 * read that crosses no page is done with that; everything else reads once more, or writes, at the right address */
enum { READS, CHANGES };
static uint16_t indexed(uint16_t base, uint8_t index, unsigned kind)
{
	uint16_t to = (uint16_t)(base + index), early = (uint16_t)((base & 0xff00) | (to & 0xff));

	if (kind == CHANGES || early != to)
		bus_read(early);
	return to;
}

static uint16_t pointer(uint8_t d)					/* two bytes of page 0, around its end */
{
	uint8_t low = bus_read(d);

	return (uint16_t)(low | bus_read((uint8_t)(d + 1)) << 8);
}
static uint16_t izx(void)
{
	uint8_t d = operand();

	bus_read(d);
	return pointer((uint8_t)(d + X));
}
static uint16_t izy(unsigned kind)
{
	uint16_t base = pointer(operand());

	return indexed(base, Y, kind);
}
static uint16_t abx(unsigned kind) { uint16_t base = absolute(); return indexed(base, X, kind); }
static uint16_t aby(unsigned kind) { uint16_t base = absolute(); return indexed(base, Y, kind); }

/* the three last clocks of a change of memory: read, write the same back, write the new byte (7.4) */
static uint8_t change(uint16_t a, uint8_t (*how)(uint8_t))
{
	uint8_t m = bus_read(a);

	bus_write(a, m);
	m = how(m);
	bus_write(a, m);
	return m;
}

/* The odd stores (8.9): what is written is v AND the high byte of the base + 1, and when the index crosses a page this
 * also becomes the high byte of the address.  If a DMA stops the processor in the dummy read, the byte is v alone */
static void store_high(uint16_t base, uint8_t index, uint8_t v)
{
	uint8_t high = (uint8_t)(v & ((base >> 8) + 1));
	uint16_t to = (uint16_t)(base + index);
	int32_t before = nes.clk;

	bus_read((uint16_t)((base & 0xff00) | (to & 0xff)));
	if ((to ^ base) & 0xff00)
		to = (uint16_t)(high << 8 | (to & 0xff));
	bus_write(to, nes.clk - before > 1 ? v : high);
}

/* ---------------------------------------------------------------- the stack, jumps (facts 7.5 to 7.8) */

static inline void push(uint8_t v) { bus_write(0x100 | S--, v); }
static inline uint8_t pull(void) { return bus_read(0x100 | ++S); }

static void jsr(void)
{
	uint8_t low = operand();

	bus_read(0x100 | S);
	push((uint8_t)(PC >> 8));					/* the address of the last byte of JSR: 7.6 */
	push((uint8_t)PC);
	PC = (uint16_t)(low | bus_read(PC) << 8);
}

static void rts(void)
{
	idle();
	bus_read(0x100 | S);
	PC = pull();
	PC = (uint16_t)(PC | pull() << 8);
	bus_read(PC++);
}

static void rti(void)
{
	idle();
	bus_read(0x100 | S);
	P = pull() & ~(FLAG_B | FLAG_U);				/* 3.4 */
	PC = pull();
	PC = (uint16_t)(PC | pull() << 8);
}

static void jump_indirect(void)					/* the high byte comes from the same page: 7.7 */
{
	uint16_t a = absolute();
	uint8_t low = bus_read(a);

	PC = (uint16_t)(low | bus_read((uint16_t)((a & 0xff00) | ((a + 1) & 0xff))) << 8);
}

/* A branch looks at the lines behind its second clock, whether it is taken or not, and again behind the fourth, but not
 * behind the third (9.5) */
static void branch(bool taken)
{
	uint8_t by = operand();
	uint16_t to = (uint16_t)(PC + (int8_t)by);

	cpu_look();
	if (!taken)
		return;
	bus_read(PC);
	if ((to ^ PC) & 0xff00) {
		bus_read((uint16_t)((PC & 0xff00) | (to & 0xff)));
		cpu_look();
	}
	PC = to;
}

/* ---------------------------------------------------------------- BRK, interrupts, reset (facts 9.7, 9.8, 4.2) */

/* clocks 3 to 7.  The vector is chosen between clock 4 and 5, whoever began: an NMI that is there by then has it */
static void sequence(uint8_t b)
{
	uint16_t vector = 0xfffe;

	push((uint8_t)(PC >> 8));
	push((uint8_t)PC);
	if (nmi_waits) {
		vector = 0xfffa;
		nmi_waits = false;
	}
	push(P | FLAG_U | b);
	P |= FLAG_I;
	PC = bus_read(vector);
	PC = (uint16_t)(PC | bus_read(vector + 1) << 8);
}

static void brk(void)
{
	operand();
	sequence(FLAG_B);
}

static void interrupt(void)
{
	idle();
	idle();
	sequence(0);
}

/* the same with reads in place of the writes, and nothing that waited before is left */
static void reset(void)
{
	idle();
	idle();
	for (unsigned k = 0; k < 3; k++)
		bus_read(0x100 | S--);
	nmi_waits = false;
	P |= FLAG_I;
	PC = bus_read(0xfffc);
	PC = (uint16_t)(PC | bus_read(0xfffd) << 8);
}

/* stops for ever: FFFF, FFFE twice, and then FFFF in each clock (19.12, and the lists) */
static void jam(void)
{
	idle();
	bus_read(0xffff);
	bus_read(0xfffe);
	bus_read(0xfffe);
	nes.cpu.jammed = 1;
}

/* ---------------------------------------------------------------- the 256 codes (facts 6.6, 8) */

#define READ(mode) bus_read(mode)
/* the eight columns of the arithmetic, without the immediate one */
#define COLUMNS(code, what) \
	case (code) + 0x01: what(READ(izx())); break; \
	case (code) + 0x05: what(READ(zp())); break; \
	case (code) + 0x0d: what(READ(absolute())); break; \
	case (code) + 0x11: what(READ(izy(READS))); break; \
	case (code) + 0x15: what(READ(zpi(X))); break; \
	case (code) + 0x19: what(READ(aby(READS))); break; \
	case (code) + 0x1d: what(READ(abx(READS))); break;
#define ARITHMETIC(code, what) COLUMNS(code, what) case (code) + 0x09: what(READ(imm())); break;
/* what changes memory */
#define CHANGE(code, how) \
	case (code) + 0x06: change(zp(), how); break; \
	case (code) + 0x0e: change(absolute(), how); break; \
	case (code) + 0x16: change(zpi(X), how); break; \
	case (code) + 0x1e: change(abx(CHANGES), how); break;
/* the same and then arithmetic with the new byte: unofficial, 8.4 */
#define CHANGE_AND(code, how, what) \
	case (code) + 0x03: what(change(izx(), how)); break; \
	case (code) + 0x07: what(change(zp(), how)); break; \
	case (code) + 0x0f: what(change(absolute(), how)); break; \
	case (code) + 0x13: what(change(izy(CHANGES), how)); break; \
	case (code) + 0x17: what(change(zpi(X), how)); break; \
	case (code) + 0x1b: what(change(aby(CHANGES), how)); break; \
	case (code) + 0x1f: what(change(abx(CHANGES), how)); break;

static void instruction(void)
{
	switch (bus_read(PC++)) {
	ARITHMETIC(0x00, ora)
	ARITHMETIC(0x20, and)
	ARITHMETIC(0x40, eor)
	ARITHMETIC(0x60, adc)
	ARITHMETIC(0xa0, lda)
	ARITHMETIC(0xc0, cmp)
	ARITHMETIC(0xe0, sbc)
	CHANGE(0x00, asl)
	CHANGE(0x20, rol)
	CHANGE(0x40, lsr)
	CHANGE(0x60, ror)
	CHANGE(0xc0, dec)
	CHANGE(0xe0, inc)
	CHANGE_AND(0x00, asl, ora)					/* SLO */
	CHANGE_AND(0x20, rol, and)					/* RLA */
	CHANGE_AND(0x40, lsr, eor)					/* SRE */
	CHANGE_AND(0x60, ror, adc)					/* RRA */
	CHANGE_AND(0xc0, dec, cmp)					/* DCP */
	CHANGE_AND(0xe0, inc, sbc)					/* ISC */

	case 0x0a: idle(); A = asl(A); break;
	case 0x2a: idle(); A = rol(A); break;
	case 0x4a: idle(); A = lsr(A); break;
	case 0x6a: idle(); A = ror(A); break;

	case 0x81: bus_write(izx(), A); break;				/* STA */
	case 0x85: bus_write(zp(), A); break;
	case 0x8d: bus_write(absolute(), A); break;
	case 0x91: bus_write(izy(CHANGES), A); break;
	case 0x95: bus_write(zpi(X), A); break;
	case 0x99: bus_write(aby(CHANGES), A); break;
	case 0x9d: bus_write(abx(CHANGES), A); break;
	case 0x86: bus_write(zp(), X); break;				/* STX */
	case 0x8e: bus_write(absolute(), X); break;
	case 0x96: bus_write(zpi(Y), X); break;
	case 0x84: bus_write(zp(), Y); break;				/* STY */
	case 0x8c: bus_write(absolute(), Y); break;
	case 0x94: bus_write(zpi(X), Y); break;
	case 0x83: bus_write(izx(), A & X); break;			/* SAX */
	case 0x87: bus_write(zp(), A & X); break;
	case 0x8f: bus_write(absolute(), A & X); break;
	case 0x97: bus_write(zpi(Y), A & X); break;

	case 0xa2: ldx(READ(imm())); break;
	case 0xa6: ldx(READ(zp())); break;
	case 0xae: ldx(READ(absolute())); break;
	case 0xb6: ldx(READ(zpi(Y))); break;
	case 0xbe: ldx(READ(aby(READS))); break;
	case 0xa0: ldy(READ(imm())); break;
	case 0xa4: ldy(READ(zp())); break;
	case 0xac: ldy(READ(absolute())); break;
	case 0xb4: ldy(READ(zpi(X))); break;
	case 0xbc: ldy(READ(abx(READS))); break;
	case 0xa3: lax(READ(izx())); break;
	case 0xa7: lax(READ(zp())); break;
	case 0xaf: lax(READ(absolute())); break;
	case 0xb3: lax(READ(izy(READS))); break;
	case 0xb7: lax(READ(zpi(Y))); break;
	case 0xbf: lax(READ(aby(READS))); break;

	case 0xe0: compare(X, READ(imm())); break;
	case 0xe4: compare(X, READ(zp())); break;
	case 0xec: compare(X, READ(absolute())); break;
	case 0xc0: compare(Y, READ(imm())); break;
	case 0xc4: compare(Y, READ(zp())); break;
	case 0xcc: compare(Y, READ(absolute())); break;
	case 0x24: bit(READ(zp())); break;
	case 0x2c: bit(READ(absolute())); break;

	case 0xaa: idle(); X = zn(A); break;				/* TAX and its like */
	case 0xa8: idle(); Y = zn(A); break;
	case 0x8a: idle(); A = zn(X); break;
	case 0x98: idle(); A = zn(Y); break;
	case 0xba: idle(); X = zn(S); break;
	case 0x9a: idle(); S = X; break;				/* TXS, the only one without flags */
	case 0xe8: idle(); X = inc(X); break;
	case 0xc8: idle(); Y = inc(Y); break;
	case 0xca: idle(); X = dec(X); break;
	case 0x88: idle(); Y = dec(Y); break;

	case 0x18: idle(); flag(FLAG_C, false); break;
	case 0x38: idle(); flag(FLAG_C, true); break;
	case 0xd8: idle(); flag(FLAG_D, false); break;
	case 0xf8: idle(); flag(FLAG_D, true); break;
	case 0xb8: idle(); flag(FLAG_V, false); break;
	case 0x58: idle(); cpu_look(); flag(FLAG_I, false); return;	/* CLI, SEI, PLP look with the old I: 9.5 */
	case 0x78: idle(); cpu_look(); flag(FLAG_I, true); return;
	case 0x28: {
		uint8_t p;

		idle();
		bus_read(0x100 | S);
		p = pull();
		cpu_look();
		P = p & ~(FLAG_B | FLAG_U);
		return;
	}
	case 0x08: idle(); push(P | FLAG_B | FLAG_U); break;		/* PHP, PHA, PLA */
	case 0x48: idle(); push(A); break;
	case 0x68: idle(); bus_read(0x100 | S); A = zn(pull()); break;

	case 0x4c: PC = absolute(); break;
	case 0x6c: jump_indirect(); break;
	case 0x20: jsr(); break;
	case 0x60: rts(); break;
	case 0x40: rti(); break;
	case 0x10: branch(!(P & FLAG_N)); return;
	case 0x30: branch(P & FLAG_N); return;
	case 0x50: branch(!(P & FLAG_V)); return;
	case 0x70: branch(P & FLAG_V); return;
	case 0x90: branch(!(P & FLAG_C)); return;
	case 0xb0: branch(P & FLAG_C); return;
	case 0xd0: branch(!(P & FLAG_Z)); return;
	case 0xf0: branch(P & FLAG_Z); return;
	case 0x00: brk(); return;					/* does not look: 9.5 */

	case 0xea: case 0x1a: case 0x3a: case 0x5a: case 0x7a: case 0xda: case 0xfa: idle(); break;
	case 0x80: case 0x82: case 0x89: case 0xc2: case 0xe2: nop(READ(imm())); break;
	case 0x04: case 0x44: case 0x64: nop(READ(zp())); break;
	case 0x14: case 0x34: case 0x54: case 0x74: case 0xd4: case 0xf4: nop(READ(zpi(X))); break;
	case 0x0c: nop(READ(absolute())); break;
	case 0x1c: case 0x3c: case 0x5c: case 0x7c: case 0xdc: case 0xfc: nop(READ(abx(READS))); break;

	case 0x0b: case 0x2b: anc(READ(imm())); break;
	case 0x4b: alr(READ(imm())); break;
	case 0x6b: arr(READ(imm())); break;
	case 0xcb: axs(READ(imm())); break;
	case 0xeb: sbc(READ(imm())); break;
	case 0x8b: ane(READ(imm())); break;
	case 0xab: lxa(READ(imm())); break;
	case 0xbb: las(READ(aby(READS))); break;
	case 0x9c: store_high(absolute(), X, Y); break;			/* SHY */
	case 0x9e: store_high(absolute(), Y, X); break;			/* SHX */
	case 0x9f: store_high(absolute(), Y, A & X); break;		/* SHA */
	case 0x93: store_high(pointer(operand()), Y, A & X); break;
	case 0x9b: {							/* TAS */
		uint16_t base = absolute();

		S = A & X;
		store_high(base, Y, S);
		break;
	}
	case 0x02: case 0x12: case 0x22: case 0x32: case 0x42: case 0x52: case 0x62: case 0x72: case 0x92: case 0xb2:
	case 0xd2: case 0xf2: jam(); return;
	}
	cpu_look();
}

/* One instruction, or what nes.cpu.take says in its place.  A processor that has stopped does one clock */
static void cpu_step(void)
{
	uint8_t take = nes.cpu.take;

	nes.cpu.take = TAKE_NOTHING;
	if (take == TAKE_RESET)
		nes.cpu.jammed = 0;
	if (nes.cpu.jammed) {
		bus_read(0xffff);
		return;
	}
	nmi_waits = take == TAKE_NMI || nes.cpu.nmi_late;
	if (take == TAKE_RESET)
		reset();
	else if (take)
		interrupt();
	else
		instruction();
	nes.cpu.nmi_late = nmi_waits && nes.cpu.take != TAKE_NMI;
}

#undef A
#undef X
#undef Y
#undef S
#undef P
#undef PC
#undef READ
#undef COLUMNS
#undef ARITHMETIC
#undef CHANGE
#undef CHANGE_AND
#endif
