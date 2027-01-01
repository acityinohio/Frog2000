/* SPDX-License-Identifier: MIT
 *
 * z80.h: a plain Z80, one bus access after the other.  It is the sound processor of the Genesis and the main processor
 * of the Master System and the Game Gear, the yardstick for the two in assembly (z80_mips.py, z80_small.py), and does
 * for these what is rare.
 *
 * Written from: Zilog, Z80 CPU User's Manual UM0080 ("UM": what each instruction does, its clocks, the interrupts);
 * Sean Young, The Undocumented Z80 Documented 0.4 ("Undoc": instructions, flags and interrupt details that are not in
 * the manual); and the lists of github.com/SingleStepTests/z80, folder v1 ("lists"), which it is checked with by
 * test/z80.c.  From the lists alone come WZ, Q, the flags of repeated block instructions, and where in an instruction
 * the clocks without the bus are; the lists were made by a program, not measured at a chip.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - The bus address while halted.  Undoc 5.4 says PC stays on the HALT, the lists have it behind the HALT.  Here PC is
 *   behind it and the empty fetches are done there.  The address an interrupt pushes is the same both ways.
 * - NMI directly after EI: UM keeps only "maskable interrupts" out there, so it is taken.  After DD and FD it waits, as
 *   Undoc 5.5 expects without having tried it.
 * - LD A,I and LD A,R with an interrupt right behind them give P = 0 (UM, both pages).  Done for the maskable
 *   interrupt.  An NMI leaves IFF2 alone, and here it leaves P alone too.
 * - Chips of other makers and later ones may differ in OUT (C),0, SCF, CCF and the point before (from general
 *   knowledge, needs a source).  The documents do not say which chip is in which console.
 * - Mode 0: the byte from the device is the operation byte.  The bytes after it come with "a normal memory read" (UM,
 *   "IM 0"), here from PC, which goes on behind them; UM does not say whether it does.  A prefix as that byte does
 *   nothing.
 * - WZ and Q after an interrupt: as after the RST and CALL that it looks like.  After reset: 0.
 * - Reset gives PC, I, R, IFF1, IFF2 and IM (UM) and AF and SP (Undoc 2.4).  The other registers stay as they are;
 *   whoever switches the machine on clears the whole struct first.
 *
 * Whoever includes it defines before:
 *   BUS_M1(address)				fetch of an operation byte with the refresh, 4 clocks
 *   BUS_R(address)  BUS_W(address, value)	one byte of memory, 3 clocks
 *   BUS_IN(port)  BUS_OUT(port, value)		one byte of a port, 4 clocks; port has all 16 address lines
 *   BUS_IDLE(n)				n clocks without the bus
 *   BUS_INT()	is an interrupt asked for now?  A level, looked at between two instructions if it counts there
 *   BUS_ACK()	the byte on the data bus when the interrupt is taken, called before its clocks; FF if not defined
 * The bus counts the clocks, and adds the waits.
 */
#include <stdint.h>

#ifndef Z80_H
#define Z80_H
#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "the pairs of z80_t need a little-endian processor"
#endif
/* A pair and its halves are the same two bytes of memory, low byte first.  So HL is one load as an address or for
 * 16-bit arithmetic, H and L are one load or store each, and nothing has to be shifted together or taken apart, neither
 * here nor in assembly with fixed offsets.  Everything this runs on is little-endian.  There are no holes: 38 bytes. */
typedef struct {
	union {
		struct { uint8_t c, b, e, d, l, h, f, a; };
		struct { uint16_t bc, de, hl, af; };
	};
	uint16_t ix, iy;
	uint16_t bc2, de2, hl2, af2;	/* the second set */
	uint16_t sp, pc;
	uint16_t wz;		/* the hidden address register; seen only in the flags 3 and 5 of BIT n,(HL) */
	uint8_t i, r;
	uint8_t iff1, iff2, im;
	uint8_t halted;
	uint8_t ei;		/* the last instruction was EI: no maskable interrupt yet */
	uint8_t ldair;		/* the last instruction was LD A,I or LD A,R: an interrupt now spoils its P */
	uint8_t q, lastq;	/* F if the instruction wrote flags, otherwise 0; and the same of the one before it */
	uint8_t nmi;		/* an edge came and was not taken yet */
	uint8_t prefix;		/* DD or FD, if the last step ended behind one */
} z80_t;
_Static_assert(sizeof(z80_t) == 38, "holes in z80_t");
#endif

#if defined(BUS_M1) && !defined(Z80_CODE)	/* the code, once, for whoever has a bus */
#ifndef BUS_ACK
#define BUS_ACK() 0xff
#endif
#define Z80_CODE

/* the flags; X and Y are the bits 3 and 5, which UM calls "not used" */
enum { Z_C = 1, Z_N = 2, Z_P = 4, Z_X = 8, Z_H = 16, Z_Y = 32, Z_Z = 64, Z_S = 128, Z_XY = Z_X | Z_Y };

static inline uint8_t z_fetch(z80_t *c)
{
	uint8_t v = BUS_M1(c->pc);

	c->pc++;
	c->r = (uint8_t)((c->r & 0x80) | ((c->r + 1) & 0x7f));
	return v;
}
static inline uint8_t z_byte(z80_t *c)
{
	uint8_t v = BUS_R(c->pc);

	c->pc++;
	return v;
}
static inline uint16_t z_read16(uint16_t a)
{
	uint16_t l = BUS_R(a);

	return (uint16_t)(l | BUS_R((uint16_t)(a + 1)) << 8);
}
static inline uint16_t z_word(z80_t *c)
{
	uint16_t v = z_read16(c->pc);

	c->pc = (uint16_t)(c->pc + 2);
	return v;
}
static inline void z_push(z80_t *c, uint16_t v)
{
	c->sp--;
	BUS_W(c->sp, (uint8_t)(v >> 8));
	c->sp--;
	BUS_W(c->sp, (uint8_t)v);
}
static inline uint16_t z_pop(z80_t *c)
{
	uint16_t v = z_read16(c->sp);

	c->sp = (uint16_t)(c->sp + 2);
	return v;
}
static inline void z_jump(z80_t *c, uint16_t to)
{
	c->pc = c->wz = to;
}
static inline void z_call(z80_t *c, uint16_t to)
{
	z_push(c, c->pc);
	z_jump(c, to);
}
static inline void z_swap(uint16_t *a, uint16_t *b)
{
	uint16_t t = *a;

	*a = *b;
	*b = t;
}

/* every instruction that works out flags ends here; EX AF,AF' and POP AF do not count for Q */
static inline void z_flags(z80_t *c, unsigned f)
{
	c->f = c->q = (uint8_t)f;
}
static inline unsigned z_parity(unsigned v)	/* P is set if the number of ones is even */
{
	v ^= v >> 4;
	v ^= v >> 2;
	v ^= v >> 1;
	return v & 1 ? 0 : Z_P;
}
static inline unsigned z_sz(unsigned v)	/* S, Z and the bits 3 and 5 of a result */
{
	return (v & (Z_S | Z_XY)) | (v & 0xff ? 0 : Z_Z);
}

/* The registers by their numbers in the operation byte.  hl is what stands for HL in this instruction: &c->hl, or after
 * a prefix &c->ix or &c->iy, whose halves then stand for H and L. */
static uint8_t *z_reg(z80_t *c, unsigned n, uint16_t *hl)
{
	switch (n) {
	case 0: return &c->b;
	case 1: return &c->c;
	case 2: return &c->d;
	case 3: return &c->e;
	case 4: return (uint8_t *)hl + 1;
	case 5: return (uint8_t *)hl;
	default: return &c->a;	/* 7; 6 is (HL), which nobody asks for here */
	}
}
static uint16_t *z_pair(z80_t *c, unsigned n, uint16_t *hl)
{
	return n == 0 ? &c->bc : n == 1 ? &c->de : n == 2 ? hl : &c->sp;
}
/* the address meant by (HL): with a prefix (IX+d), whose sum takes five clocks after d was read */
static uint16_t z_at(z80_t *c, uint16_t *hl)
{
	if (hl == &c->hl)
		return c->hl;
	c->wz = (uint16_t)(*hl + (int8_t)z_byte(c));
	BUS_IDLE(5);
	return c->wz;
}
/* the value of a source operand: register or (HL) */
static uint8_t z_source(z80_t *c, unsigned n, uint16_t *hl)
{
	uint16_t a;

	if (n != 6)
		return *z_reg(c, n, hl);
	a = z_at(c, hl);
	return BUS_R(a);
}
/* NZ Z NC C PO PE P M */
static int z_true(z80_t *c, unsigned cc)
{
	static const uint8_t flag[4] = { Z_Z, Z_C, Z_P, Z_S };

	return !(c->f & flag[cc >> 1]) == !(cc & 1);
}

enum { Z_ADD, Z_ADC, Z_SUB, Z_SBC, Z_AND, Z_XOR, Z_OR, Z_CP };
static void z_alu(z80_t *c, unsigned op, uint8_t v)
{
	unsigned a = c->a, r, carry = (op == Z_ADC || op == Z_SBC) && c->f & Z_C, f;

	switch (op) {
	case Z_ADD:
	case Z_ADC:
		r = a + v + carry;
		f = z_sz(r) | (r >> 8 & Z_C) | ((a ^ v ^ r) & Z_H) | (((a ^ r) & (v ^ r)) >> 5 & Z_P);
		break;
	case Z_AND: r = a & v; f = z_sz(r) | z_parity(r) | Z_H; break;
	case Z_XOR: r = a ^ v; f = z_sz(r) | z_parity(r); break;
	case Z_OR: r = a | v; f = z_sz(r) | z_parity(r); break;
	default:	/* SUB, SBC, CP */
		r = a - v - carry;
		f = z_sz(r) | (r >> 8 & Z_C) | ((a ^ v ^ r) & Z_H) | (((a ^ v) & (a ^ r)) >> 5 & Z_P) | Z_N;
		if (op == Z_CP) {	/* throws the result away, and has the bits 3 and 5 of the operand */
			z_flags(c, (f & ~(unsigned)Z_XY) | (v & Z_XY));
			return;
		}
	}
	c->a = (uint8_t)r;
	z_flags(c, f);
}
static uint8_t z_inc(z80_t *c, uint8_t v)
{
	uint8_t r = (uint8_t)(v + 1);

	z_flags(c, (c->f & Z_C) | z_sz(r) | (r & 15 ? 0 : Z_H) | (v == 0x7f ? Z_P : 0));
	return r;
}
static uint8_t z_dec(z80_t *c, uint8_t v)
{
	uint8_t r = (uint8_t)(v - 1);

	z_flags(c, (c->f & Z_C) | z_sz(r) | (v & 15 ? 0 : Z_H) | (v == 0x80 ? Z_P : 0) | Z_N);
	return r;
}
/* 16 bits are added in two halves, and the flags are those of the high one (Undoc 4.6) */
static void z_add16(z80_t *c, uint16_t *to, uint16_t v)
{
	unsigned a = *to, r = a + v;

	c->wz = (uint16_t)(a + 1);
	BUS_IDLE(7);
	z_flags(c, (c->f & (Z_S | Z_Z | Z_P)) | (r >> 8 & Z_XY) | ((a ^ v ^ r) >> 8 & Z_H) | (r >> 16 & Z_C));
	*to = (uint16_t)r;
}
static void z_adcsbc16(z80_t *c, uint16_t v, int sub)
{
	unsigned a = c->hl, carry = c->f & Z_C, r = sub ? a - v - carry : a + v + carry;
	unsigned over = sub ? (a ^ v) & (a ^ r) : (a ^ r) & (v ^ r);

	c->wz = (uint16_t)(a + 1);
	BUS_IDLE(7);
	z_flags(c, (r >> 8 & (Z_S | Z_XY)) | (r & 0xffff ? 0 : Z_Z) | ((a ^ v ^ r) >> 8 & Z_H) | (over >> 13 & Z_P) |
		   (sub ? Z_N : 0) | (r >> 16 & Z_C));
	c->hl = (uint16_t)r;
}
/* RLC RRC RL RR SLA SRA SLL SRL; SLL is SLA with a one coming in (Undoc 3.1) */
static uint8_t z_shift(z80_t *c, unsigned op, uint8_t v)
{
	unsigned r, in, out = op & 1 ? v & 1 : v >> 7;

	switch (op) {
	case 0: case 1: in = out; break;
	case 2: case 3: in = c->f & Z_C; break;
	case 5: in = v >> 7; break;
	case 6: in = 1; break;
	default: in = 0;
	}
	r = op & 1 ? (unsigned)v >> 1 | in << 7 : (v << 1 | in) & 0xff;
	z_flags(c, z_sz(r) | z_parity(r) | out);
	return (uint8_t)r;
}
/* BIT is an AND without a result (Undoc 4.1).  xy: where the bits 3 and 5 come from: the operand if it is a register,
 * and the high byte of WZ if it is in memory */
static void z_bit(z80_t *c, unsigned n, uint8_t v, unsigned xy)
{
	unsigned r = v & 1u << n;

	z_flags(c, (c->f & Z_C) | Z_H | (r & Z_S) | (r ? 0 : Z_Z | Z_P) | (xy & Z_XY));
}
/* The table of UM, "DAA", as a rule: 6 for a low digit above 9 or a carry out of it, 60 for more than 99 or a carry.
 * Its last rows (FA, A0, 9A) are the same numbers taken away.  H is the carry into bit 4 of that sum (lists). */
static void z_daa(z80_t *c)
{
	unsigned a = c->a, by = 0, carry = c->f & Z_C, r;

	if (c->f & Z_H || (a & 15) > 9)
		by = 6;
	if (carry || a > 0x99) {
		by |= 0x60;
		carry = Z_C;
	}
	r = (c->f & Z_N ? a - by : a + by) & 0xff;
	z_flags(c, z_sz(r) | z_parity(r) | ((a ^ r) & Z_H) | (c->f & Z_N) | carry);
	c->a = (uint8_t)r;
}
/* RLCA RRCA RLA RRA DAA CPL SCF CCF */
static void z_accumulator(z80_t *c, unsigned y)
{
	unsigned keep = c->f & (Z_S | Z_Z | Z_P);

	switch (y) {
	case 0: case 1: case 2: case 3:	/* the shifts of CB, but S, Z and P stay */
		c->a = z_shift(c, y, c->a);
		z_flags(c, keep | (c->a & Z_XY) | (c->f & Z_C));
		break;
	case 4: z_daa(c); break;
	case 5:
		c->a = (uint8_t)~c->a;
		z_flags(c, keep | (c->f & Z_C) | Z_H | Z_N | (c->a & Z_XY));
		break;
	default:	/* bits 3 and 5 of A, and of F too if the instruction before did not write it (lists) */
		keep |= ((c->lastq ^ c->f) | c->a) & Z_XY;
		z_flags(c, keep | (y == 6 ? Z_C : c->f & Z_C ? Z_H : Z_C));
	}
}

/* CB: shifts, BIT, RES, SET */
static uint8_t z_cbdo(z80_t *c, unsigned op, uint8_t v)	/* all but BIT */
{
	unsigned y = op >> 3 & 7;

	return op < 0x40 ? z_shift(c, y, v) : (uint8_t)(op < 0xc0 ? v & ~(1u << y) : v | 1u << y);
}
static void z_cb(z80_t *c, uint16_t *hl)
{
	unsigned op, n;
	uint16_t a;
	uint8_t v, *r;

	if (hl == &c->hl) {
		op = z_fetch(c);
		n = op & 7;
		a = c->hl;
	} else {	/* DD CB d op: the last byte is read like a number, without a refresh */
		a = c->wz = (uint16_t)(*hl + (int8_t)z_byte(c));
		op = z_byte(c);
		BUS_IDLE(2);
		n = 6;
	}
	if (n != 6) {
		r = z_reg(c, n, hl);
		if (op >> 6 == 1)
			z_bit(c, op >> 3 & 7, *r, *r);
		else
			*r = z_cbdo(c, op, *r);
		return;
	}
	v = BUS_R(a);
	BUS_IDLE(1);
	if (op >> 6 == 1) {
		z_bit(c, op >> 3 & 7, v, c->wz >> 8);
		return;
	}
	v = z_cbdo(c, op, v);
	BUS_W(a, v);
	if ((op & 7) != 6)	/* DD CB: a copy into a register; H and L are the real ones (Undoc 3.5) */
		*z_reg(c, op & 7, &c->hl) = v;
}

/* ED A0 to BB: LD, CP, IN, OUT with the step up or down, and again while there is something left.  One round is one
 * instruction; to do it again PC goes back to it (Undoc 4.5), so interrupts come in between. */
static void z_block(z80_t *c, unsigned y, unsigned z)
{
	int step = y & 1 ? -1 : 1, again;
	unsigned v, r, h, f;

	if (z == 0) {
		v = BUS_R(c->hl);
		BUS_W(c->de, (uint8_t)v);
		BUS_IDLE(2);
		c->hl = (uint16_t)(c->hl + step);
		c->de = (uint16_t)(c->de + step);
		again = --c->bc != 0;
		r = v + c->a;		/* its bits 3 and 1 become the flags 3 and 5 (Undoc 4.2) */
		f = (c->f & (Z_S | Z_Z | Z_C)) | (r & Z_X) | (r << 4 & Z_Y) | (again ? Z_P : 0);
	} else if (z == 1) {
		v = BUS_R(c->hl);
		BUS_IDLE(5);
		c->hl = (uint16_t)(c->hl + step);
		c->wz = (uint16_t)(c->wz + step);
		c->bc--;
		r = (c->a - v) & 0xff;
		h = (c->a ^ v ^ r) & Z_H;
		f = (c->f & Z_C) | (z_sz(r) & (Z_S | Z_Z)) | h | (c->bc ? Z_P : 0) | Z_N;
		again = c->bc && r;
		r -= h >> 4;
		f |= (r & Z_X) | (r << 4 & Z_Y);
	} else {
		BUS_IDLE(1);
		if (z == 2) {
			v = BUS_IN(c->bc);
			c->wz = (uint16_t)(c->bc + step);
			c->b--;
			BUS_W(c->hl, (uint8_t)v);
			c->hl = (uint16_t)(c->hl + step);
			r = v + ((c->c + step) & 0xff);
		} else {
			v = BUS_R(c->hl);
			c->b--;		/* first, so the port has the new B */
			c->wz = (uint16_t)(c->bc + step);
			BUS_OUT(c->bc, (uint8_t)v);
			c->hl = (uint16_t)(c->hl + step);
			r = v + c->l;
		}
		/* Undoc 4.3, which leaves P open: it is the parity of the low three bits of that sum and B (lists) */
		again = c->b != 0;
		f = z_sz(c->b) | z_parity((r & 7) ^ c->b) | (v >> 6 & Z_N) | (r > 0xff ? Z_H | Z_C : 0);
	}
	if (y & 2 && again) {
		BUS_IDLE(5);
		c->pc = (uint16_t)(c->pc - 2);
		c->wz = (uint16_t)(c->pc + 1);
		f = (f & ~(unsigned)Z_XY) | (c->pc >> 8 & Z_XY);
		if (z >= 2) {
			/* Found in the lists (ED B2, B3, BA, BB): with the carry set B goes through the adder once
			 * more, plus 1 or, with N, minus 1.  H is the half carry of that, and the low three bits of the
			 * sum turn P over if the number of ones in them is odd. */
			r = !(f & Z_C) ? c->b : f & Z_N ? c->b - 1u : c->b + 1u;
			f = (f & ~(unsigned)Z_H) | ((r ^ c->b) & Z_H);
			f ^= z_parity(r & 7) ^ Z_P;
		}
	}
	z_flags(c, f);
}

/* ED: the prefixes DD and FD do not matter here.  What is not in the tables does nothing (Undoc 3.4) */
static void z_ed(z80_t *c)
{
	static const uint8_t mode[4] = { 0, 0, 1, 2 };
	unsigned op = z_fetch(c), y = op >> 3 & 7, z = op & 7, v;
	uint16_t a, *pair = z_pair(c, y >> 1, &c->hl);

	if (op >= 0xa0 && op < 0xc0 && z < 4) {
		z_block(c, y, z);
		return;
	}
	if (op >> 6 != 1)
		return;
	switch (z) {
	case 0:		/* IN r,(C); number 6 has only the flags */
		c->wz = (uint16_t)(c->bc + 1);
		v = BUS_IN(c->bc);
		z_flags(c, (c->f & Z_C) | z_sz(v) | z_parity(v));
		if (y != 6)
			*z_reg(c, y, &c->hl) = (uint8_t)v;
		break;
	case 1:		/* OUT (C),r; number 6 is a zero */
		c->wz = (uint16_t)(c->bc + 1);
		BUS_OUT(c->bc, y == 6 ? 0 : *z_reg(c, y, &c->hl));
		break;
	case 2: z_adcsbc16(c, *pair, !(y & 1)); break;
	case 3:		/* LD (nn),pair and LD pair,(nn) */
		a = z_word(c);
		c->wz = (uint16_t)(a + 1);
		if (y & 1) {
			*pair = z_read16(a);
		} else {
			BUS_W(a, (uint8_t)*pair);
			BUS_W(c->wz, (uint8_t)(*pair >> 8));
		}
		break;
	case 4:		/* NEG */
		v = c->a;
		c->a = 0;
		z_alu(c, Z_SUB, (uint8_t)v);
		break;
	case 5:		/* RETN, and RETI does the same (Undoc 3.4) */
		c->iff1 = c->iff2;
		z_jump(c, z_pop(c));
		break;
	case 6: c->im = mode[y & 3]; break;
	default:
		switch (y) {
		case 0: BUS_IDLE(1); c->i = c->a; break;
		case 1: BUS_IDLE(1); c->r = c->a; break;
		case 2:
		case 3:		/* LD A,I and LD A,R */
			BUS_IDLE(1);
			c->a = y == 2 ? c->i : c->r;
			z_flags(c, (c->f & Z_C) | z_sz(c->a) | (c->iff2 ? Z_P : 0));
			c->ldair = 1;
			break;
		case 4:
		case 5:		/* RRD and RLD: three digits go round, the low one of A and the two in memory */
			v = BUS_R(c->hl);
			BUS_IDLE(4);
			c->wz = (uint16_t)(c->hl + 1);
			BUS_W(c->hl, (uint8_t)(y == 4 ? v >> 4 | c->a << 4 : v << 4 | (c->a & 15)));
			c->a = (uint8_t)((c->a & 0xf0) | (y == 4 ? v & 15 : v >> 4));
			z_flags(c, (c->f & Z_C) | z_sz(c->a) | z_parity(c->a));
			break;
		}
	}
}

/* An operation byte without a prefix is three digits in octal: the group x, y (often a register, a condition or the
 * kind of arithmetic; or a pair p and a bit q) and z.  The labels are x and z, written x0z.  hl: see z_reg(). */
static void z_main(z80_t *c, unsigned op, uint16_t *hl)
{
	unsigned y = op >> 3 & 7, z = op & 7, p = y >> 1, q = y & 1;
	uint16_t a, *pair;
	uint8_t v;

	switch (op & 0307) {
	case 0000:	/* NOP, EX AF,AF', DJNZ, JR, JR cc */
		if (y == 0)
			break;
		if (y == 1) {
			z_swap(&c->af, &c->af2);
			break;
		}
		if (y == 2)
			BUS_IDLE(1);
		v = z_byte(c);
		if (y == 2 ? --c->b != 0 : y == 3 || z_true(c, y - 4)) {
			BUS_IDLE(5);
			z_jump(c, (uint16_t)(c->pc + (int8_t)v));
		}
		break;
	case 0001:	/* LD pair,nn  ADD HL,pair */
		if (q)
			z_add16(c, hl, *z_pair(c, p, hl));
		else
			*z_pair(c, p, hl) = z_word(c);
		break;
	case 0002:	/* LD (BC),A  LD A,(BC)  LD (DE),A  LD A,(DE)  LD (nn),HL  LD HL,(nn)  LD (nn),A  LD A,(nn) */
		a = p == 0 ? c->bc : p == 1 ? c->de : z_word(c);
		c->wz = (uint16_t)(a + 1);
		if (p == 2) {
			if (q) {
				*hl = z_read16(a);
			} else {
				BUS_W(a, (uint8_t)*hl);
				BUS_W(c->wz, (uint8_t)(*hl >> 8));
			}
		} else if (q) {
			c->a = BUS_R(a);
		} else {
			BUS_W(a, c->a);
			c->wz = (uint16_t)((c->wz & 0xff) | c->a << 8);
		}
		break;
	case 0003:	/* INC pair  DEC pair */
		BUS_IDLE(2);
		pair = z_pair(c, p, hl);
		*pair = (uint16_t)(q ? *pair - 1 : *pair + 1);
		break;
	case 0004:	/* INC r  DEC r */
	case 0005:
		if (y == 6) {
			a = z_at(c, hl);
			v = BUS_R(a);
			BUS_IDLE(1);
			BUS_W(a, z == 4 ? z_inc(c, v) : z_dec(c, v));
		} else {
			uint8_t *r = z_reg(c, y, hl);

			*r = z == 4 ? z_inc(c, *r) : z_dec(c, *r);
		}
		break;
	case 0006:	/* LD r,n */
		if (y != 6) {
			*z_reg(c, y, hl) = z_byte(c);
			break;
		}
		a = c->hl;
		if (hl != &c->hl)	/* here n is read while the address is added up */
			a = c->wz = (uint16_t)(*hl + (int8_t)z_byte(c));
		v = z_byte(c);
		if (hl != &c->hl)
			BUS_IDLE(2);
		BUS_W(a, v);
		break;
	case 0007: z_accumulator(c, y); break;

	case 0100: case 0101: case 0102: case 0103: case 0104: case 0105: case 0106: case 0107:
		if (op == 0x76) {
			c->halted = 1;
		} else if (y == 6) {	/* next to (IX+d), H and L are the real ones (Undoc 3.2) */
			a = z_at(c, hl);
			BUS_W(a, *z_reg(c, z, &c->hl));
		} else if (z == 6) {
			*z_reg(c, y, &c->hl) = z_source(c, 6, hl);
		} else {
			*z_reg(c, y, hl) = *z_reg(c, z, hl);
		}
		break;

	case 0200: case 0201: case 0202: case 0203: case 0204: case 0205: case 0206: case 0207:
		z_alu(c, y, z_source(c, z, hl));
		break;

	case 0300:	/* RET cc */
		BUS_IDLE(1);
		if (z_true(c, y))
			z_jump(c, z_pop(c));
		break;
	case 0301:	/* POP pair  RET  EXX  JP (HL)  LD SP,HL */
		if (!q) {
			*(p == 3 ? &c->af : z_pair(c, p, hl)) = z_pop(c);
		} else if (p == 0) {
			z_jump(c, z_pop(c));
		} else if (p == 1) {
			z_swap(&c->bc, &c->bc2);
			z_swap(&c->de, &c->de2);
			z_swap(&c->hl, &c->hl2);
		} else if (p == 2) {
			c->pc = *hl;
		} else {
			BUS_IDLE(2);
			c->sp = *hl;
		}
		break;
	case 0302:	/* JP cc,nn: WZ gets the address in any case */
		c->wz = z_word(c);
		if (z_true(c, y))
			c->pc = c->wz;
		break;
	case 0303:
		switch (y) {
		case 0: z_jump(c, z_word(c)); break;
		case 1: z_cb(c, hl); break;
		case 2:		/* OUT (n),A */
			v = z_byte(c);
			BUS_OUT((uint16_t)(c->a << 8 | v), c->a);
			c->wz = (uint16_t)(c->a << 8 | ((v + 1) & 0xff));
			break;
		case 3:		/* IN A,(n) */
			a = (uint16_t)(c->a << 8 | z_byte(c));
			c->wz = (uint16_t)(a + 1);
			c->a = BUS_IN(a);
			break;
		case 4:		/* EX (SP),HL */
			c->wz = z_read16(c->sp);
			BUS_IDLE(1);
			BUS_W((uint16_t)(c->sp + 1), (uint8_t)(*hl >> 8));
			BUS_W(c->sp, (uint8_t)*hl);
			BUS_IDLE(2);
			*hl = c->wz;
			break;
		case 5: z_swap(&c->de, &c->hl); break;	/* never IX or IY (Undoc 3.2) */
		case 6: c->iff1 = c->iff2 = 0; break;
		default: c->iff1 = c->iff2 = c->ei = 1;
		}
		break;
	case 0304:	/* CALL cc,nn */
		c->wz = z_word(c);
		if (z_true(c, y)) {
			BUS_IDLE(1);
			z_call(c, c->wz);
		}
		break;
	case 0305:	/* PUSH pair  CALL nn  ED; DD and FD are done in z80_step() */
		if (!q) {
			BUS_IDLE(1);
			z_push(c, p == 3 ? c->af : *z_pair(c, p, hl));
		} else if (p == 0) {
			a = z_word(c);
			BUS_IDLE(1);
			z_call(c, a);
		} else if (p == 2) {
			z_ed(c);
		}
		break;
	case 0306: z_alu(c, y, z_byte(c)); break;
	default:	/* RST */
		BUS_IDLE(1);
		z_call(c, (uint16_t)(y << 3));
	}
}

/* takes an NMI or a maskable interrupt, if there is one; says whether */
static int z_interrupt(z80_t *c)
{
	uint8_t v;

	if (c->nmi) {	/* 11 clocks: a fetch whose byte is ignored, and a restart at 66h.  IFF2 stays (Undoc 5.3) */
		c->nmi = c->halted = c->ei = c->ldair = c->iff1 = c->q = 0;
		(void)z_fetch(c);
		c->pc--;
		BUS_IDLE(1);
		z_call(c, 0x66);
		return 1;
	}
	if (!c->iff1 || c->ei || !BUS_INT())
		return 0;
	if (c->ldair)
		c->f &= (uint8_t)~Z_P;
	c->halted = c->ldair = c->iff1 = c->iff2 = c->q = 0;
	v = BUS_ACK();		/* instead of the fetch, with two waits; it counts for R too */
	BUS_IDLE(6);
	c->r = (uint8_t)((c->r & 0x80) | ((c->r + 1) & 0x7f));
	if (c->im == 2) {	/* 19 clocks: CALL to the address in the table at I */
		BUS_IDLE(1);
		z_push(c, c->pc);
		z_jump(c, z_read16((uint16_t)(c->i << 8 | v)));
	} else {		/* mode 1 is RST 38h whatever is on the bus: 13 clocks */
		z_main(c, c->im ? 0xff : v, &c->hl);
	}
	return 1;
}

/* The three functions for the machine.  z80_nmi: the line went low.  z80_step: one instruction with its prefix, or
 * the start of an interrupt, or 4 clocks of HALT.  Where a second DD or FD follows the first, the step ends behind it
 * and the next one goes on from there: a memory full of them must not hold the machine for ever.  No interrupt comes
 * between such steps, so nothing else shows it. */
static inline void z80_nmi(z80_t *c)
{
	c->nmi = 1;
}
static inline void z80_reset(z80_t *c)
{
	c->pc = c->wz = 0;
	c->i = c->r = c->iff1 = c->iff2 = c->im = 0;
	c->halted = c->ei = c->ldair = c->q = c->lastq = c->nmi = c->prefix = 0;
	c->af = c->sp = 0xffff;
}
static void z80_step(z80_t *c)
{
	unsigned op;

	if (!c->prefix) {
		if (z_interrupt(c))
			return;
		c->ei = c->ldair = 0;
		c->lastq = c->q;
		c->q = 0;
		if (c->halted) {
			(void)z_fetch(c);
			c->pc--;
			return;
		}
	}
	op = z_fetch(c);
	if (!c->prefix && (op == 0xdd || op == 0xfd)) {
		c->prefix = (uint8_t)op;
		c->lastq = 0;		/* for SCF and CCF it is an instruction without flags (lists) */
		op = z_fetch(c);
	}
	if (op == 0xdd || op == 0xfd) {		/* the last one counts */
		c->prefix = (uint8_t)op;
		return;
	}
	z_main(c, op, !c->prefix ? &c->hl : c->prefix == 0xdd ? &c->ix : &c->iy);
	c->prefix = 0;
}
#endif
