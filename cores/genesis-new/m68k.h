/* SPDX-License-Identifier: MIT
 *
 * m68k.h: a plain 68000, one bus cycle after the other, with its prefetch queue.  It is the processor of the simple
 * version, the yardstick for the fast one (cpu_mips.py), and does for that one what is rare.
 *
 * Written from: M68000 Family Programmer's Reference Manual, rev. 1 (PRM: formats, what each instruction does, flags);
 * M68000 8-/16-/32-Bit Microprocessors User's Manual (UM: section 6 exceptions, section 8 clocks); the tests of
 * github.com/SingleStepTests/m68000 and /680x0 (order of the bus cycles, idle clocks, the queue, flags that the manuals
 * leave undefined).  Both lists were made by programs, not measured at a chip: where they disagree with each other or
 * with a manual, the manual counts, and test/m68k.c names the place.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here ("unreadable": in the scan that this was written from):
 * - Flags that the PRM calls undefined (BCD, CHK, DIVU and DIVS with overflow) are those of the lists.
 * - Address error: UM 6.3.9.1 says only that the stacked PC is 2 to 10 bytes ahead.  It has the value of the list
 *   m68000, as have the registers and flags that are already changed; for BSR that is the odd target itself.  50
 *   clocks as in the list 680x0; m68000 has 58, UM table 8-14 is unreadable.
 * - An interrupt takes 44 clocks: from general knowledge, needs a source (table 8-14 again).  The low half of the PC
 *   goes to the stack before the acknowledge cycle (UM figure 5-11).  Where the idle clocks lie is not described: 6
 *   before the first write, 4 behind the acknowledge cycle.
 * - An interrupt whose vector is odd: no manual says which operation word the address error stacks.  Here it is 0, for
 *   no instruction is in work (facts/machine.md, O26).
 * - The interrupt level is looked at once, before each instruction.  UM figure 5-11 marks where it is sampled, beside
 *   the last bus cycle of the instruction before; the scan does not show the clock.
 * - DBcc whose counter runs out: no list has it and UM table 8-9 is unreadable.  It takes 14 clocks with 3 reads, the
 *   first at the branch target, which must be even: from general knowledge, needs a source.
 * - An odd stack pointer: no list has it.  BSR, JSR, PEA, LINK and the returns stack the address of their first access
 *   (UM 6.3.9.1) and a PC that is 2 to 6 bytes ahead; the stack pointer stays as it was.  An exception with an odd
 *   supervisor stack halts the processor: the frame of the address error cannot be written either.
 * - BTST Dn,#: 10 clocks as in both lists; UM tables 8-1 and 8-8 have 4 and 4.
 *
 * Whoever includes it defines before (a: address, 24 bits; fc: function code, UM table 6-1):
 *   BUS_R16(a, fc)  BUS_R8(a, fc)  BUS_W16(a, v, fc)  BUS_W8(a, v, fc)   one bus cycle; the bus counts its 4 clocks
 *   BUS_IDLE(n)            n clocks without the bus
 *   BUS_LEVEL()            the interrupt level that is asked for now, 0 to 7
 * (best as calls of functions: a name like "level" in a macro could mean a variable of this file) and if the default
 * does not fit:
 *   BUS_TAS_W(a, v, fc)    the write half of TAS (BUS_W8)
 *   BUS_ACK(level)         the interrupt is taken: gives its vector number (autovector 24 + level).  4 clocks
 *                          are counted here for the acknowledge cycle; a bus that takes longer adds the rest
 *   BUS_RESET()            the RESET instruction pulls the reset line (nothing)
 */
#include <setjmp.h>
#include <stdint.h>

#ifndef M68K_H
#define M68K_H
typedef struct {
	uint32_t d[8], a[8];	/* a[7] is the stack pointer in use */
	uint32_t other;		/* the stack pointer not in use */
	uint32_t pc;		/* the instruction that comes next: the address of the word in next[0] */
	uint16_t sr;
	uint16_t next[2];	/* prefetch queue; empty while stopped */
	uint16_t ir;		/* the operation word in work: an address error stacks it */
	uint8_t stopped, halted;
	uint8_t trace;		/* the last instruction began with T set: a trace exception comes next */
	uint8_t level;		/* the interrupt level at the last look: 7 interrupts when it is new */
	uint8_t busy;		/* within a step: M_NORMAL, M_GROUP1 or M_GROUP0; between steps M_NORMAL */
} m68k_t;
#endif

#if defined(BUS_R16) && !defined(M68K_CODE)	/* the code, once, for whoever has a bus */
#define M68K_CODE
#ifndef BUS_TAS_W
#define BUS_TAS_W(a, v, fc) BUS_W8(a, v, fc)
#endif
#ifndef BUS_ACK
#define BUS_ACK(level) (24 + (level))
#endif
#ifndef BUS_RESET
#define BUS_RESET() ((void)0)
#endif

enum { M_C = 1, M_V = 2, M_Z = 4, M_N = 8, M_X = 16, M_S = 0x2000, M_T = 0x8000, M_SR = 0xa71f };
enum { M_DATA = 1, M_PROGRAM = 2 };	/* address spaces: the function code without the supervisor bit */
enum { M_NORMAL, M_GROUP1, M_GROUP0 };	/* what is being worked on (UM 6.2.3); group 2 counts as M_NORMAL */

static jmp_buf m68k_out;		/* an address error leaves the instruction half done, from wherever it is */

/* ---- sizes and flags; a size is 1, 2 or 4 bytes ---- */

static inline uint32_t m_mask(int size)
{
	return size == 4 ? 0xffffffff : size == 2 ? 0xffff : 0xff;
}
static inline uint32_t m_top(int size)
{
	return size == 4 ? 0x80000000 : size == 2 ? 0x8000 : 0x80;
}
static inline uint32_t m_extend(uint32_t v, int size)
{
	return size == 4 ? v : size == 2 ? (uint32_t)(int16_t)v : (uint32_t)(int8_t)v;
}
static inline void m_flag(m68k_t *c, int f, uint32_t on)
{
	c->sr = (uint16_t)(on ? c->sr | f : c->sr & ~f);
}
/* N and Z from the result, V and C cleared, X stays: moves and logic */
static inline void m_logic(m68k_t *c, uint32_t v, int size)
{
	c->sr &= (uint16_t)~(M_N | M_Z | M_V | M_C);
	m_flag(c, M_Z, !(v & m_mask(size)));
	m_flag(c, M_N, v & m_top(size));
}
static inline void m_setd(m68k_t *c, int r, uint32_t v, int size)
{
	c->d[r] = (c->d[r] & ~m_mask(size)) | (v & m_mask(size));
}
/* everything that writes SR: the other stack pointer comes with the other mode */
static void m_setsr(m68k_t *c, uint32_t v)
{
	uint32_t t = c->a[7];

	if ((c->sr ^ v) & M_S) {
		c->a[7] = c->other;
		c->other = t;
	}
	c->sr = (uint16_t)(v & M_SR);
}

/* ---- the bus ---- */

static inline int m_fc(const m68k_t *c, int space)
{
	return (c->sr & M_S ? 4 : 0) | space;
}
static inline uint32_t m_r16(m68k_t *c, uint32_t a, int space)
{
	return BUS_R16(a & 0xffffff, m_fc(c, space));
}
static inline void m_w16(m68k_t *c, uint32_t a, uint32_t v)
{
	BUS_W16(a & 0xffffff, (uint16_t)v, m_fc(c, M_DATA));
}
/* two words from the vector table or the stack */
static uint32_t m_r32(m68k_t *c, uint32_t a, int space)
{
	uint32_t high = m_r16(c, a, space);

	return high << 16 | m_r16(c, a + 2, space);
}
static void m_fault(m68k_t *c, uint32_t a, int read, int space, uint32_t pc);

/* before a word or a long word is read or written; pc is what an address error stacks */
static inline void m_even(m68k_t *c, uint32_t a, int read, int space, uint32_t pc)
{
	if (a & 1)
		m_fault(c, a, read, space, pc);
}

/* ---- the queue: next[0] is the instruction, next[1] the word behind it ----
 * While an instruction runs, c->pc is the address of the last word that was taken out of the queue. */

static uint16_t m_ext(m68k_t *c)	/* takes an extension word */
{
	uint16_t v = c->next[1];

	c->next[1] = (uint16_t)m_r16(c, c->pc + 4, M_PROGRAM);
	c->pc += 2;
	return v;
}
static void m_fetch(m68k_t *c)		/* the last fetch of an instruction: the next one moves up */
{
	c->next[0] = m_ext(c);
}
static uint32_t m_immediate(m68k_t *c, int size)
{
	uint32_t v = m_ext(c);

	return size == 4 ? v << 16 | m_ext(c) : v & m_mask(size);
}
/* fills the queue at another address, in two halves since JSR stacks in between */
static void m_jump1(m68k_t *c, uint32_t to, uint32_t pc)
{
	m_even(c, to, 1, M_PROGRAM, pc);
	c->next[0] = (uint16_t)m_r16(c, to, M_PROGRAM);
	c->pc = to;
}
static void m_jump2(m68k_t *c)
{
	c->next[1] = (uint16_t)m_r16(c, c->pc + 2, M_PROGRAM);
}
static void m_jump(m68k_t *c, uint32_t to, uint32_t pc)
{
	m_jump1(c, to, pc);
	m_jump2(c);
}
static void m_push32(m68k_t *c, uint32_t v, uint32_t pc)
{
	m_even(c, c->a[7] - 4, 0, M_DATA, pc);
	c->a[7] -= 4;
	m_w16(c, c->a[7], v >> 16);
	m_w16(c, c->a[7] + 2, v);
}

/* ---- exceptions ---- */

/* the last step of every exception: the vector, and the queue filled from there */
static void m_vector(m68k_t *c, uint32_t at)
{
	uint32_t to = m_r32(c, at, M_DATA);

	m_jump1(c, to, at);	/* UM 6.3.9.1: an error here stacks the address of the vector as the PC */
	BUS_IDLE(2);
	m_jump2(c);
	c->busy = M_NORMAL;
}
/* group 1 and 2: PC and SR on the supervisor stack, UM figure 6-5; level is not 0 for an interrupt */
static void m_exception(m68k_t *c, int vector, uint32_t pc, int level)
{
	uint16_t sr = c->sr;
	uint32_t sp;

	m_setsr(c, (sr | M_S) & ~M_T);
	m_even(c, c->a[7], 0, M_DATA, pc);
	sp = c->a[7] -= 6;
	m_w16(c, sp + 4, pc);
	if (level) {
		c->sr = (uint16_t)((c->sr & ~0x700) | level << 8);
		BUS_IDLE(4);		/* the acknowledge cycle */
		vector = BUS_ACK(level);
		BUS_IDLE(4);
	}
	m_w16(c, sp, sr);
	m_w16(c, sp + 2, pc >> 16);
	m_vector(c, 4 * (uint32_t)vector);
}
/* an instruction that is not executed: illegal, or privileged in user mode; no trace follows (UM 6.3.8) */
static void m_refuse(m68k_t *c, int vector)
{
	c->busy = M_GROUP1;
	c->trace = 0;
	BUS_IDLE(4);
	m_exception(c, vector, c->pc, 0);
}
/* address error, UM 6.3.10 and figure 6-7: 14 bytes.  One during a group 0 exception stops the processor for good. */
static void m_fault(m68k_t *c, uint32_t a, int read, int space, uint32_t pc)
{
	uint16_t sr = c->sr;
	int what = (c->ir & 0xffe0) | read << 4 | (c->busy ? 8 : 0) | m_fc(c, space);
	uint32_t sp;

	if (c->busy == M_GROUP0) {
		c->halted = 1;
		longjmp(m68k_out, 1);
	}
	c->busy = M_GROUP0;
	c->trace = 0;
	BUS_IDLE(4);
	m_setsr(c, (sr | M_S) & ~M_T);
	m_even(c, c->a[7], 0, M_DATA, pc);
	sp = c->a[7] -= 14;
	m_w16(c, sp + 12, pc);
	m_w16(c, sp + 8, sr);
	m_w16(c, sp + 10, pc >> 16);
	m_w16(c, sp + 6, c->ir);
	m_w16(c, sp + 4, a);
	m_w16(c, sp, (uint32_t)what);
	m_w16(c, sp + 2, a >> 16);
	m_vector(c, 4 * 3);
	longjmp(m68k_out, 1);
}

/* ---- operands: the six bits mode and register, PRM 2.2 ---- */

enum { M_DREG, M_AREG, M_IMMEDIATE, M_MEMORY };
typedef struct {
	uint8_t kind, reg, space;
	uint32_t a;		/* the address, or the immediate value */
} m_ea_t;

/* which of the 12 modes an instruction allows: bit 0 to 6 the modes, then (xxx).W (xxx).L d(PC) d(PC,Xn) # */
enum {
	M_ANY = 0xfff, M_VALUE = 0xffd,			/* PRM "data": all but An */
	M_ALTERABLE = 0x1ff, M_DATA_ALTERABLE = 0x1fd, M_MEMORY_ALTERABLE = 0x1fc,
	M_CONTROL = 0x7e4
};
static inline int m_is(int op, int modes)
{
	int mode = op >> 3 & 7;

	if (mode == 7)
		mode += op & 7;
	return mode < 12 && modes >> mode & 1;
}
/* brief extension word: a register, all of it or its low word, and 8 bits */
static uint32_t m_index(const m68k_t *c, uint32_t base, uint16_t ext)
{
	uint32_t x = ext & 0x8000 ? c->a[ext >> 12 & 7] : c->d[ext >> 12 & 7];

	return base + (ext & 0x800 ? x : m_extend(x, 2)) + m_extend(ext, 1);
}
/* the address of a control mode, all extension words taken */
static uint32_t m_address(m68k_t *c, int ea)
{
	uint32_t base = ea >> 3 == 7 ? c->pc + 2 : c->a[ea & 7];

	if (ea >> 3 == 7 && (ea & 7) < 2)
		return (ea & 7) ? m_immediate(c, 4) : m_extend(m_ext(c), 2);
	if (ea >> 3 == 2)
		return base;
	if (ea >> 3 == 5 || ea == 0x3a)
		return base + m_extend(m_ext(c), 2);
	BUS_IDLE(2);
	return m_index(c, base, m_ext(c));
}
static inline uint32_t m_step(int r, int size)	/* the stack pointer stays even */
{
	return size == 1 && r == 7 ? 2 : (uint32_t)size;
}
/* any operand that is read next (writing comes after reading in all but MOVE, which does its own) */
static m_ea_t m_ea(m68k_t *c, int ea, int size)
{
	int mode = ea >> 3 & 7, r = ea & 7;
	m_ea_t e = { M_MEMORY, (uint8_t)r, M_DATA, 0 };
	uint32_t pc;		/* for an address error: as the list m68000 has it */

	if (mode < 2) {
		e.kind = mode ? M_AREG : M_DREG;
		return e;
	}
	if (mode == 7 && r == 4) {
		e.kind = M_IMMEDIATE;
		e.a = m_immediate(c, size);
		return e;
	}
	if (mode == 7 && r > 1)
		e.space = M_PROGRAM;
	if (mode == 3) {
		e.a = c->a[r];
		if (size < 4)
			c->a[r] += m_step(r, size);
	} else if (mode == 4) {
		BUS_IDLE(2);
		e.a = c->a[r] -= m_step(r, size);
	} else
		e.a = m_address(c, ea & 63);
	if (size > 1) {
		pc = c->pc + 2;
		if (mode == 4 && size == 2)
			pc += 2;
		else if (mode == 5 || mode == 6 || e.space == M_PROGRAM)
			pc -= 2;
		m_even(c, e.a, 1, e.space, pc);
	}
	if (mode == 3 && size == 4)
		c->a[r] += 4;
	return e;
}
static uint32_t m_load(m68k_t *c, const m_ea_t *e, int size)
{
	switch (e->kind) {
	case M_DREG:
		return c->d[e->reg] & m_mask(size);
	case M_AREG:
		return c->a[e->reg] & m_mask(size);
	case M_IMMEDIATE:
		return e->a;
	}
	return size == 4 ? m_r32(c, e->a, e->space) : size == 2 ? m_r16(c, e->a, e->space) :
	       BUS_R8(e->a & 0xffffff, m_fc(c, e->space));
}
/* the result goes back to where the operand came from; the low word of a long one first */
static void m_store(m68k_t *c, const m_ea_t *e, uint32_t v, int size)
{
	if (e->kind == M_DREG)
		m_setd(c, e->reg, v, size);
	else if (size == 1)
		BUS_W8(e->a & 0xffffff, (uint8_t)v, m_fc(c, M_DATA));
	else {
		if (size == 4)
			m_w16(c, e->a + 2, v);
		m_w16(c, e->a, size == 4 ? v >> 16 : v);
	}
}

/* ---- arithmetic ---- */

enum { M_OR, M_AND, M_SUB, M_ADD, M_CMP, M_EOR, M_SUBX, M_ADDX };

/* d op s with all flags, by the formulas of PRM table 3-18 */
static uint32_t m_alu(m68k_t *c, int op, uint32_t d, uint32_t s, int size)
{
	uint32_t r, carry, over, top = m_top(size), z = c->sr & M_Z, x = op >= M_SUBX && c->sr & M_X;

	if (op == M_OR || op == M_AND || op == M_EOR) {
		r = op == M_OR ? d | s : op == M_AND ? d & s : d ^ s;
		m_logic(c, r, size);
		return r & m_mask(size);
	}
	if (op == M_ADD || op == M_ADDX) {
		r = d + s + x;
		carry = (s & d) | (~r & d) | (s & ~r);
		over = (s & d & ~r) | (~s & ~d & r);
	} else {
		r = d - s - x;
		carry = (s & ~d) | (r & ~d) | (s & r);
		over = (~s & d & ~r) | (s & ~d & r);
	}
	m_logic(c, r, size);
	m_flag(c, M_V, over & top);
	m_flag(c, M_C, carry & top);
	if (op != M_CMP)
		m_flag(c, M_X, carry & top);
	if (op >= M_SUBX && !z)		/* a long number of many words is 0 only if all words are */
		m_flag(c, M_Z, 0);
	return r & m_mask(size);
}
/* two digits, plus or minus (PRM ABCD, SBCD, NBCD).  The PRM leaves N, V and digits above 9 undefined.  Both lists have
 * what comes out of adding in binary and then correcting by 6 and 60: V is a sign that the correction turned over. */
static uint32_t m_bcd(m68k_t *c, int plus, int d, int s)
{
	int x = c->sr >> 4 & 1, z = c->sr & M_Z, bin, r, carry, over;

	if (plus) {
		bin = d + s + x;
		r = bin + ((d & 15) + (s & 15) + x > 9 ? 6 : 0) + (bin > 0x99 ? 0x60 : 0);
		carry = r > 0xff;
		over = ~bin & r;
	} else {
		bin = d - s - x;
		r = bin - ((d & 15) - (s & 15) - x < 0 ? 6 : 0) - (bin < 0 ? 0x60 : 0);
		carry = r < 0;
		over = bin & ~r;
	}
	r &= 0xff;
	m_logic(c, (uint32_t)r, 1);
	m_flag(c, M_Z, z && !r);
	m_flag(c, M_V, over & 0x80);
	m_flag(c, M_C | M_X, carry);
	return (uint32_t)r;
}
enum { M_AS, M_LS, M_ROX, M_RO };
/* shifts and rotates, one bit at a time (PRM ASL, LSL, ROXL, ROL and their partners) */
static uint32_t m_shift(m68k_t *c, int kind, int left, uint32_t v, int count, int size)
{
	uint32_t top = m_top(size), out = 0, in, x = c->sr & M_X, turned = 0;

	for (int i = 0; i < count; i++) {
		out = v & (left ? top : 1);
		in = kind == M_RO ? out : kind == M_ROX ? x : kind == M_AS && !left ? v & top : 0;
		if (kind != M_RO)
			x = out;
		if (left) {
			turned |= (v ^ v << 1) & top;
			v = v << 1 | (in ? 1 : 0);
		} else
			v = (v & m_mask(size)) >> 1 | (in ? top : 0);
	}
	m_logic(c, v, size);
	m_flag(c, M_X, x);
	m_flag(c, M_C, kind == M_ROX ? x : out);
	m_flag(c, M_V, kind == M_AS && turned);
	return v & m_mask(size);
}
/* conditions, PRM table 3-19 */
static int m_true(const m68k_t *c, int cond)
{
	int f = c->sr, cy = f & M_C, v = !!(f & M_V), z = f & M_Z, n = !!(f & M_N), r;

	switch (cond >> 1 & 7) {
	case 0: r = 1; break;			/* T, F */
	case 1: r = !cy && !z; break;		/* HI, LS */
	case 2: r = !cy; break;			/* CC, CS */
	case 3: r = !z; break;			/* NE, EQ */
	case 4: r = !v; break;			/* VC, VS */
	case 5: r = !n; break;			/* PL, MI */
	case 6: r = n == v; break;		/* GE, LT */
	default: r = !z && n == v; break;	/* GT, LE */
	}
	return r ^ (cond & 1);
}

/* ---- multiplication and division ---- */

/* 38 + 2n clocks with the fetch (UM 8.3): MULU n = the ones in the source; MULS n = the places where two
 * neighbours differ in the source with a 0 put behind it */
static void m_multiply(m68k_t *c, uint16_t op)
{
	m_ea_t e = m_ea(c, op, 2);
	uint32_t s = m_load(c, &e, 2), *d = &c->d[op >> 9 & 7];

	m_fetch(c);
	if (op & 0x100) {
		BUS_IDLE(34 + 2 * __builtin_popcount((s ^ s << 1) & 0xffff));
		*d = (uint32_t)((int16_t)*d * (int16_t)s);
	} else {
		BUS_IDLE(34 + 2 * __builtin_popcount(s));
		*d = (*d & 0xffff) * s;
	}
	m_logic(c, *d, 4);
}
/* The clocks of DIVU.  UM 8.3 says only that the shortest and the longest time differ by less than 10%, which is not
 * what the lists have.  Every test of both lists fits this: the quotient is made bit by bit, by shifting the dividend
 * left and taking the divisor off when it goes in.  Each of the first 15 bits costs
 *   0 when a 1 was shifted out at the top (it goes in for sure), 2 when it goes in, 4 when it does not,
 * and there are 72 clocks besides, then the fetch. */
static int m_divu_clocks(uint32_t n, uint32_t s)
{
	int clocks = 72;

	for (int i = 0; i < 15; i++) {
		int out = n >> 31;

		n <<= 1;
		if (out || n >> 16 >= s)
			n -= s << 16;
		else
			clocks += 2;
		clocks += out ? 0 : 2;
	}
	return clocks;
}
/* The clocks of DIVS, by the lists as well: the numbers are made positive, then each of the first 15 bits of the
 * quotient costs 2 more when it is 0; besides 116 clocks, 2 for one negative operand that needs its sign turned at
 * the end, 4 for a negative dividend and 2 more if its divisor is positive. Both divisions give up after a few clocks
 * when the quotient cannot fit into 16 bits. */
static void m_divide(m68k_t *c, uint16_t op)
{
	m_ea_t e = m_ea(c, op, 2);
	uint32_t s = m_load(c, &e, 2), *d = &c->d[op >> 9 & 7], n = *d, q, r;
	int is_signed = op >> 8 & 1, nn = is_signed && n >> 31, sn = is_signed && s >> 15, over;

	c->sr &= (uint16_t)~(M_N | M_Z | M_V | M_C);
	if (!s) {
		BUS_IDLE(8);
		m_exception(c, 5, c->pc + 2, 0);
		return;
	}
	if (nn)
		n = 0 - n;
	if (sn)
		s = 0x10000 - s;
	over = n >> 16 >= s;
	if (over)
		BUS_IDLE(is_signed ? nn ? 14 : 12 : 6);
	else {
		q = n / s;
		r = n % s;
		if (is_signed) {
			BUS_IDLE(116 + 2 * __builtin_popcount(~q & 0xfffe) + (nn ? sn ? 4 : 6 : sn ? 2 : 0));
			over = q > (nn != sn ? 0x8000u : 0x7fffu);
			q = nn != sn ? 0 - q : q;
			r = nn ? 0 - r : r;
		} else
			BUS_IDLE(m_divu_clocks(n, s));
	}
	if (over)		/* the operand stays; N and Z are undefined by the PRM */
		c->sr |= M_V | M_N;
	else {
		*d = r << 16 | (q & 0xffff);
		m_logic(c, q, 2);
	}
	m_fetch(c);
}

/* ---- the groups of instructions, by bits 12-15 of the operation word; 0: there is no such instruction ---- */

/* a long result in a register needs time: 4 clocks, 2 of them saved when the operand came from memory */
static inline void m_long(const m_ea_t *e)
{
	BUS_IDLE(e->kind == M_MEMORY ? 2 : 4);
}
/* BTST BCHG BCLR BSET: 32 bits in a register, a byte in memory */
static void m_bit(m68k_t *c, uint16_t op, uint32_t n)
{
	int kind = op >> 6 & 3, size = op & 0x38 ? 1 : 4;
	m_ea_t e = m_ea(c, op, size);
	uint32_t v = m_load(c, &e, size), bit = 1u << (n & (size == 4 ? 31 : 7));

	m_flag(c, M_Z, !(v & bit));
	m_fetch(c);
	if (e.kind != M_MEMORY)		/* the upper half takes 2 clocks more, and clearing 2 */
		BUS_IDLE(kind == 0 ? 2 : (n & 16 ? 4 : 2) + (kind == 2 ? 2 : 0));
	if (kind)
		m_store(c, &e, kind == 1 ? v ^ bit : kind == 2 ? v & ~bit : v | bit, size);
}
/* MOVEP: the bytes of a register at every other address */
static void m_movep(m68k_t *c, uint16_t op)
{
	uint32_t a = c->a[op & 7] + m_extend(m_ext(c), 2), *d = &c->d[op >> 9 & 7], v = 0;
	int size = op & 0x40 ? 4 : 2;

	for (int i = size - 1; i >= 0; i--, a += 2) {
		if (op & 0x80)
			BUS_W8(a & 0xffffff, (uint8_t)(*d >> 8 * i), m_fc(c, M_DATA));
		else
			v = v << 8 | BUS_R8(a & 0xffffff, m_fc(c, M_DATA));
	}
	if (!(op & 0x80))
		m_setd(c, op >> 9 & 7, v, size);
	m_fetch(c);
}
/* 0: bits, MOVEP and # to memory or a data register */
static int m_group0(m68k_t *c, uint16_t op)
{
	static const uint8_t alu[8] = { M_OR, M_AND, M_SUB, M_ADD, 0, M_EOR, M_CMP, 0 };
	int which = op >> 9 & 7, size = 1 << (op >> 6 & 3), btst = !(op & 0xc0);
	uint32_t v, r;
	m_ea_t e;

	if (op & 0x100) {
		if ((op & 0x38) == 8)
			m_movep(c, op);
		else if (m_is(op, btst ? M_VALUE : M_DATA_ALTERABLE))
			m_bit(c, op, c->d[which]);
		else
			return 0;
		return 1;
	}
	if (which == 4) {
		if (!m_is(op, btst ? M_VALUE & ~0x800 : M_DATA_ALTERABLE))
			return 0;
		m_bit(c, op, m_ext(c));
		return 1;
	}
	if ((op & 0xbf) == 0x3c && (which < 2 || which == 5)) {		/* to CCR, or to SR */
		int all = op & 0x40 ? 0xffff : 0xff;

		if (size == 2 && !(c->sr & M_S)) {
			m_refuse(c, 8);
			return 1;
		}
		v = m_ext(c) & all;
		BUS_IDLE(8);
		m_setsr(c, which == 0 ? c->sr | v : which == 1 ? c->sr & (v | ~all) : c->sr ^ v);
		m_jump(c, c->pc + 2, 0);	/* the word behind is read again: the mode may be another */
		return 1;
	}
	if (which == 7 || size == 8 || !m_is(op, M_DATA_ALTERABLE))
		return 0;
	v = m_immediate(c, size);
	e = m_ea(c, op, size);
	r = m_alu(c, alu[which], m_load(c, &e, size), v, size);
	m_fetch(c);
	if (size == 4 && e.kind == M_DREG)
		BUS_IDLE(which == 6 ? 2 : 4);
	if (which != 6)
		m_store(c, &e, r, size);
	return 1;
}
/* The flags of MOVE.L when its write is an address error: not all of them are made yet (list m68000; the UM is silent).
 * They come from the low word alone, or are still those from before, or only N and Z are new. */
static void m_half_done(m68k_t *c, int to, int from_memory, uint32_t v, uint16_t before)
{
	if (from_memory) {
		if (to < 0x20 || to == 0x39)
			m_logic(c, v, 2);
	} else if (to < 0x20)
		c->sr = before;
	else if (to < 0x38)
		c->sr = (uint16_t)((c->sr & ~(M_V | M_C)) | (before & (M_V | M_C)));
}
/* 1 to 3: MOVE and MOVEA.  The write comes before the fetch, for -(An) after it. */
static int m_move(m68k_t *c, uint16_t op)
{
	uint16_t before = c->sr;
	int size = op >> 12 == 1 ? 1 : op >> 12 == 3 ? 2 : 4, mode = op >> 6 & 7, r = op >> 9 & 7, to = mode << 3 | r;
	uint32_t v, a;
	m_ea_t e;

	if (!m_is(op, size == 1 ? M_VALUE : M_ANY) || !m_is(to, size == 1 ? M_DATA_ALTERABLE : M_ALTERABLE))
		return 0;
	e = m_ea(c, op, size);
	v = m_load(c, &e, size);
	if (mode == 1) {
		c->a[r] = m_extend(v, size);
		m_fetch(c);
		return 1;
	}
	m_logic(c, v, size);
	if (mode == 0) {
		m_setd(c, r, v, size);
		m_fetch(c);
		return 1;
	}
	if (mode == 4) {
		a = c->a[r] - m_step(r, size);
		m_fetch(c);
		if (size == 4)
			m_even(c, a + 2, 0, M_DATA, c->pc + 2);
		c->a[r] = a;
		if (size == 2)
			m_even(c, a, 0, M_DATA, c->pc + 2);
		m_store(c, &(m_ea_t){ M_MEMORY, 0, M_DATA, a }, v, size);
		return 1;
	}
	if (mode < 4)
		a = c->a[r];
	else if (to == 0x39 && e.kind == M_MEMORY)	/* the write does not wait for the queue */
		a = (uint32_t)m_ext(c) << 16 | c->next[1];
	else
		a = m_address(c, to);
	if (size == 1)
		BUS_W8(a & 0xffffff, (uint8_t)v, m_fc(c, M_DATA));
	else {
		if (size == 4 && a & 1)
			m_half_done(c, to, e.kind == M_MEMORY, v, before);
		m_even(c, a, 0, M_DATA, c->pc + (mode < 4 ? 4 : 2));
		if (size == 4)
			m_w16(c, a, v >> 16);
		m_w16(c, size == 4 ? a + 2 : a, v);
	}
	if (mode == 3)
		c->a[r] += m_step(r, size);
	if (to == 0x39 && e.kind == M_MEMORY)
		m_ext(c);
	m_fetch(c);
	return 1;
}
/* MOVEM: the mask counts from D0 up, for -(An) from A7 down */
static void m_movem(m68k_t *c, uint16_t op)
{
	int size = op & 0x40 ? 4 : 2, load = op & 0x400, mode = op >> 3 & 7, r = op & 7;
	int space = mode == 7 && r > 1 ? M_PROGRAM : M_DATA;
	uint32_t mask = m_ext(c), a = mode == 3 || mode == 4 ? c->a[r] : m_address(c, op & 63), *reg;

	if (mask || load)
		m_even(c, mode == 4 ? a - 2 : a, !!load, space, c->pc + 4);
	for (int i = 0; i < 16; i++) {
		if (!(mask >> i & 1))
			continue;
		reg = mode == 4 ? i < 8 ? &c->a[7 - i] : &c->d[15 - i] : i < 8 ? &c->d[i] : &c->a[i - 8];
		if (mode == 4) {
			m_w16(c, a -= 2, *reg);
			if (size == 4)
				m_w16(c, a -= 2, *reg >> 16);
			continue;
		}
		if (load)
			*reg = size == 4 ? m_r32(c, a, space) : m_extend(m_r16(c, a, space), 2);
		else {
			if (size == 4)
				m_w16(c, a, *reg >> 16);
			m_w16(c, a + (uint32_t)size - 2, *reg);
		}
		a += (uint32_t)size;
	}
	if (load)
		m_r16(c, a, space);	/* one word too many is read */
	if (mode == 3 || mode == 4)
		c->a[r] = a;
	m_fetch(c);
}
/* JMP and JSR: the last extension word is used without filling the queue behind it */
static void m_jmp(m68k_t *c, uint16_t op)
{
	int mode = op >> 3 & 7, r = op & 7, call = !(op & 0x40);
	uint32_t start = c->pc, base = mode == 7 ? c->pc + 2 : c->a[r], to, back;

	if (mode == 2)
		to = base;
	else if (mode == 6 || (op & 63) == 0x3b) {
		BUS_IDLE(6);
		to = m_index(c, base, c->next[1]);
	} else if ((op & 63) == 0x39)
		to = (uint32_t)m_ext(c) << 16 | c->next[1];
	else {
		BUS_IDLE(2);
		to = m_extend(c->next[1], 2) + ((op & 63) == 0x38 ? 0 : base);
	}
	back = c->pc + (mode == 2 ? 2 : 4);
	m_jump1(c, to, call ? back : start + 2);
	if (call)
		m_push32(c, back, back);
	m_jump2(c);
}
/* CHK.  Z, V, C are undefined by the PRM.  By the lists the upper bound is looked at first, with the sign and the
 * overflow of bound - value: that finds some negative values as well, and those trap 2 clocks earlier. */
static void m_chk(m68k_t *c, int value, int bound)
{
	int room = bound - value;

	c->sr &= (uint16_t)~(M_N | M_Z | M_V | M_C);
	m_flag(c, M_N, value < 0);
	if (value < 0 || value > bound) {
		BUS_IDLE((int16_t)room < 0 || room != (int16_t)room ? 8 : 10);
		m_exception(c, 6, c->pc + 2, 0);
	} else {
		BUS_IDLE(6);
		m_fetch(c);
	}
}
/* 4: whatever has one operand or none */
static int m_group4(m68k_t *c, uint16_t op)
{
	static const uint8_t privileged[8] = { 1, 0, 1, 1, 0, 0, 0, 0 };	/* RESET NOP STOP RTE - RTS TRAPV RTR */
	int which = op >> 9 & 7, size = 1 << (op >> 6 & 3), r = op & 7, kind = op >> 3 & 7;
	uint32_t v, a;
	m_ea_t e;

	if ((op & 0x1c0) == 0x1c0) {					/* LEA */
		if (!m_is(op, M_CONTROL))
			return 0;
		a = m_address(c, op & 63);
		if (kind == 6 || (op & 63) == 0x3b)
			BUS_IDLE(2);
		c->a[which] = a;
		m_fetch(c);
		return 1;
	}
	if ((op & 0x1c0) == 0x180) {					/* CHK */
		if (!m_is(op, M_VALUE))
			return 0;
		e = m_ea(c, op, 2);
		v = m_load(c, &e, 2);
		m_chk(c, (int16_t)c->d[which], (int16_t)v);
		return 1;
	}
	if (op & 0x100)
		return 0;
	if (which < 4 && size < 8) {					/* NEGX CLR NEG NOT */
		if (!m_is(op, M_DATA_ALTERABLE))
			return 0;
		e = m_ea(c, op, size);
		v = m_load(c, &e, size);		/* CLR reads as well */
		if (which == 1)
			m_logic(c, v = 0, size);
		else if (which == 3)
			m_logic(c, v = ~v, size);
		else
			v = m_alu(c, which ? M_SUB : M_SUBX, 0, v, size);
		m_fetch(c);
		if (size == 4 && e.kind == M_DREG)
			BUS_IDLE(2);
		m_store(c, &e, v, size);
		return 1;
	}
	if (which == 0) {						/* MOVE from SR */
		if (!m_is(op, M_DATA_ALTERABLE))
			return 0;
		e = m_ea(c, op, 2);
		m_load(c, &e, 2);
		m_fetch(c);
		if (e.kind == M_DREG)
			BUS_IDLE(2);
		m_store(c, &e, c->sr, 2);
		return 1;
	}
	if (which == 1)							/* MOVE from CCR: only from the 68010 on */
		return 0;
	if (which == 2 || which == 3) {					/* MOVE to CCR, MOVE to SR */
		if (!m_is(op, M_VALUE))
			return 0;
		if (which == 3 && !(c->sr & M_S)) {
			m_refuse(c, 8);
			return 1;
		}
		e = m_ea(c, op, 2);
		v = m_load(c, &e, 2);
		BUS_IDLE(4);
		m_setsr(c, which == 3 ? v : (c->sr & 0xff00) | (v & 0xff));
		m_jump(c, c->pc + 2, 0);
		return 1;
	}
	if (which == 4) {
		if (size == 1) {					/* NBCD */
			if (!m_is(op, M_DATA_ALTERABLE))
				return 0;
			e = m_ea(c, op, 1);
			v = m_bcd(c, 0, 0, (int)m_load(c, &e, 1));
			m_fetch(c);
			if (e.kind == M_DREG)
				BUS_IDLE(2);
			m_store(c, &e, v, 1);
		} else if (size == 2 && kind == 0) {			/* SWAP */
			c->d[r] = c->d[r] >> 16 | c->d[r] << 16;
			m_logic(c, c->d[r], 4);
			m_fetch(c);
		} else if (size == 2) {					/* PEA */
			if (!m_is(op, M_CONTROL))
				return 0;
			if (op == 0x4878)		/* the absolute modes write before the last fetch */
				a = m_extend(m_ext(c), 2);
			else if (op == 0x4879)
				a = m_immediate(c, 4);
			else {
				a = m_address(c, op & 63);
				if (kind == 6 || (op & 63) == 0x3b)
					BUS_IDLE(2);
				m_fetch(c);
			}
			m_push32(c, a, c->pc + 2);
			if (op == 0x4878 || op == 0x4879)
				m_fetch(c);
		} else if (kind == 0) {					/* EXT */
			v = m_extend(c->d[r], size / 4);
			m_setd(c, r, v, size / 2);
			m_logic(c, v, size / 2);
			m_fetch(c);
		} else {
			if (!m_is(op, (M_CONTROL & M_ALTERABLE) | 0x10))
				return 0;
			m_movem(c, op);
		}
		return 1;
	}
	if (which == 5) {
		if (!m_is(op, M_DATA_ALTERABLE))
			return 0;
		e = m_ea(c, op, size == 8 ? 1 : size);
		v = m_load(c, &e, size == 8 ? 1 : size);
		m_logic(c, v, size == 8 ? 1 : size);
		if (size == 8 && e.kind == M_DREG)			/* TAS */
			m_setd(c, r, v | 0x80, 1);
		else if (size == 8) {
			BUS_IDLE(2);
			BUS_TAS_W(e.a & 0xffffff, (uint8_t)(v | 0x80), m_fc(c, M_DATA));
		}
		m_fetch(c);						/* TST */
		return 1;
	}
	if (which == 6) {
		if (size < 4 || !m_is(op, M_CONTROL | 8))
			return 0;
		m_movem(c, op);
		return 1;
	}
	if (size == 4 || size == 8) {
		if (!m_is(op, M_CONTROL))
			return 0;
		m_jmp(c, op);
		return 1;
	}
	if (size == 1)
		return 0;
	if (kind == 4 || kind == 5 || (kind == 6 && privileged[r])) {	/* these need the supervisor */
		if (!(c->sr & M_S)) {
			m_refuse(c, 8);
			return 1;
		}
	}
	switch (kind) {
	case 0: case 1:							/* TRAP */
		BUS_IDLE(4);
		m_exception(c, 32 + (op & 15), c->pc + 2, 0);
		return 1;
	case 2:								/* LINK */
		a = c->a[r];
		v = m_extend(m_ext(c), 2);
		m_push32(c, r == 7 ? a - 4 : a, c->pc + 2);
		c->a[r] = c->a[7];
		c->a[7] += v;
		break;
	case 3:								/* UNLK */
		a = c->a[r];
		m_even(c, a, 1, M_DATA, c->pc + 4);
		v = m_r32(c, a, M_DATA);
		c->a[7] = a + 4;
		c->a[r] = v;
		break;
	case 4:								/* MOVE to USP */
		c->other = c->a[r];
		break;
	case 5:								/* MOVE from USP */
		c->a[r] = c->other;
		break;
	case 7:
		return 0;
	default:
		a = c->a[7];
		if (r == 0) {						/* RESET: the line is low for 124 clocks */
			BUS_IDLE(4);
			BUS_RESET();
			BUS_IDLE(124);
		} else if (r == 2) {					/* STOP */
			m_setsr(c, c->next[1]);
			c->pc += 4;
			c->stopped = 1;
			BUS_IDLE(4);
			return 1;
		} else if (r == 4)
			return 0;
		else if (r == 5) {					/* RTS */
			m_even(c, a, 1, M_DATA, c->pc + 2);
			v = m_r32(c, a, M_DATA);
			c->a[7] += 4;
			m_jump(c, v, c->pc + 2);
			return 1;
		} else if (r == 3 || r == 7) {				/* RTE, RTR */
			m_even(c, a, 1, M_DATA, c->pc + 2);
			which = m_r16(c, a, M_DATA);
			v = m_r32(c, a + 2, M_DATA);
			c->a[7] += 6;
			m_setsr(c, r == 3 ? which : (c->sr & 0xff00) | (which & 0xff));
			m_jump(c, v, c->pc + 2);
			return 1;
		} else if (r == 6) {					/* TRAPV */
			m_fetch(c);
			if (c->sr & M_V)
				m_exception(c, 7, c->pc, 0);
			return 1;
		}
	}
	m_fetch(c);
	return 1;
}
/* 5: ADDQ, SUBQ, Scc, DBcc */
static int m_group5(m68k_t *c, uint16_t op)
{
	int size = 1 << (op >> 6 & 3), r = op & 7, yes;
	uint32_t v = op >> 9 & 7 ? op >> 9 & 7 : 8, start = c->pc;
	m_ea_t e;

	if (size == 8 && (op & 0x38) == 8) {				/* DBcc */
		if (m_true(c, op >> 8)) {
			BUS_IDLE(4);
			m_ext(c);
			m_fetch(c);
			return 1;
		}
		BUS_IDLE(2);
		v = start + 2 + m_extend(c->next[1], 2);
		m_even(c, v, 1, M_PROGRAM, start + 4);
		if (c->d[r] & 0xffff) {
			m_setd(c, r, c->d[r] - 1, 2);
			m_jump(c, v, 0);
		} else {
			m_setd(c, r, 0xffff, 2);
			m_r16(c, v, M_PROGRAM);
			m_ext(c);
			m_fetch(c);
		}
		return 1;
	}
	if (size == 8) {						/* Scc */
		if (!m_is(op, M_DATA_ALTERABLE))
			return 0;
		yes = m_true(c, op >> 8);
		e = m_ea(c, op, 1);
		m_load(c, &e, 1);
		m_fetch(c);
		if (e.kind == M_DREG && yes)
			BUS_IDLE(2);
		m_store(c, &e, yes ? 0xff : 0, 1);
		return 1;
	}
	if (!m_is(op, size == 1 ? M_DATA_ALTERABLE : M_ALTERABLE))
		return 0;
	if ((op & 0x38) == 8) {						/* An: all 32 bits, no flags */
		m_fetch(c);
		BUS_IDLE(4);
		c->a[r] += op & 0x100 ? 0 - v : v;
		return 1;
	}
	e = m_ea(c, op, size);
	v = m_alu(c, op & 0x100 ? M_SUB : M_ADD, m_load(c, &e, size), v, size);
	m_fetch(c);
	if (size == 4 && e.kind == M_DREG)
		BUS_IDLE(4);
	m_store(c, &e, v, size);
	return 1;
}
/* 6: Bcc, BRA, BSR */
static int m_branch(m68k_t *c, uint16_t op)
{
	int cond = op >> 8 & 15, wide = !(op & 0xff);
	uint32_t start = c->pc, to = start + 2 + (wide ? m_extend(c->next[1], 2) : m_extend(op, 1));

	if (cond == 1) {
		BUS_IDLE(2);
		m_push32(c, start + (wide ? 4 : 2), start + 2);
		m_jump(c, to, to);
	} else if (m_true(c, cond)) {
		BUS_IDLE(2);
		m_jump(c, to, start + 2);
	} else {
		BUS_IDLE(4);
		if (wide)
			m_ext(c);
		m_fetch(c);
	}
	return 1;
}
/* 7: MOVEQ */
static int m_moveq(m68k_t *c, uint16_t op)
{
	if (op & 0x100)
		return 0;
	c->d[op >> 9 & 7] = m_extend(op, 1);
	m_logic(c, op, 1);
	m_fetch(c);
	return 1;
}
/* ABCD SBCD ADDX SUBX: two registers, or two operands -(Ay),-(Ax) from the end of long numbers */
static void m_multi(m68k_t *c, uint16_t op, int bcd, int plus, int size)
{
	int x = op >> 9 & 7, y = op & 7;
	uint32_t s, d, sa, da = 0;

	if (op & 8) {
		m_ea_t es = { M_MEMORY, 0, M_DATA, 0 }, ed = es;

		BUS_IDLE(2);
		sa = c->a[y] - m_step(y, size);
		if (size == 4) {
			m_even(c, sa + 2, 1, M_DATA, c->pc + 4);
			s = m_r16(c, sa + 2, M_DATA);
			s |= m_r16(c, sa, M_DATA) << 16;
			c->a[y] = sa;
			da = c->a[x] - 4;
			m_even(c, da + 2, 1, M_DATA, c->pc + 4);
			d = m_r16(c, da + 2, M_DATA);
			d |= m_r16(c, da, M_DATA) << 16;
			c->a[x] = da;
		} else {
			es.a = c->a[y] = sa;
			if (size == 2)
				m_even(c, es.a, 1, M_DATA, c->pc + 4);
			s = m_load(c, &es, size);
			ed.a = da = c->a[x] -= m_step(x, size);
			if (size == 2)
				m_even(c, ed.a, 1, M_DATA, c->pc + 4);
			d = m_load(c, &ed, size);
		}
	} else {
		s = c->d[y] & m_mask(size);
		d = c->d[x] & m_mask(size);
	}
	d = bcd ? m_bcd(c, plus, (int)d, (int)s) : m_alu(c, plus ? M_ADDX : M_SUBX, d, s, size);
	if (!(op & 8)) {
		m_fetch(c);
		if (bcd)
			BUS_IDLE(2);
		else if (size == 4)
			BUS_IDLE(4);
		m_setd(c, x, d, size);
	} else if (size == 4) {			/* the low word goes out before the fetch */
		m_w16(c, da + 2, d);
		m_fetch(c);
		m_w16(c, da, d >> 16);
	} else {
		m_fetch(c);
		m_store(c, &(m_ea_t){ M_MEMORY, 0, M_DATA, da }, d, size);
	}
}
/* 8 9 B C D: OR SUB CMP/EOR AND ADD, and what hides behind the modes that these cannot use */
static int m_groupalu(m68k_t *c, uint16_t op)
{
	static const uint8_t alu[8] = { M_OR, M_SUB, 0, M_CMP, M_AND, M_ADD, 0, 0 };	/* by bits 12-14 */
	int group = op >> 12, kind = alu[group & 7], x = op >> 9 & 7, y = op & 7, size = 1 << (op >> 6 & 3);
	int to_ea = op & 0x100, registers = (op & 0x38) < 0x10;
	uint32_t s, d;
	m_ea_t e;

	if (size == 8 && (group == 8 || group == 0xc)) {		/* DIVU DIVS MULU MULS */
		if (!m_is(op, M_VALUE))
			return 0;
		if (group == 8)
			m_divide(c, op);
		else
			m_multiply(c, op);
		return 1;
	}
	if (size == 8) {						/* SUBA CMPA ADDA: a word is extended */
		size = to_ea ? 4 : 2;
		if (!m_is(op, M_ANY))
			return 0;
		e = m_ea(c, op, size);
		s = m_extend(m_load(c, &e, size), size);
		m_fetch(c);
		if (kind == M_CMP) {
			BUS_IDLE(2);
			m_alu(c, M_CMP, c->a[x], s, 4);
			return 1;
		}
		if (size == 2)
			BUS_IDLE(4);
		else
			m_long(&e);
		c->a[x] += kind == M_ADD ? s : 0 - s;
		return 1;
	}
	if (to_ea && registers && group != 0xb) {
		if (group == 9 || group == 0xd)
			m_multi(c, op, 0, group == 0xd, size);
		else if (size == 1)
			m_multi(c, op, 1, group == 0xc, 1);
		else if (group == 0xc && (op & 0xf8) != 0x80) {		/* EXG */
			uint32_t *p = op & 0x80 || !(op & 8) ? &c->d[x] : &c->a[x];
			uint32_t *q = op & 8 ? &c->a[y] : &c->d[y], t = *p;

			*p = *q;
			*q = t;
			m_fetch(c);
			BUS_IDLE(2);
		} else
			return 0;
		return 1;
	}
	if (to_ea && group == 0xb && (op & 0x38) == 8) {		/* CMPM (Ay)+,(Ax)+ */
		m_ea_t es = { M_MEMORY, 0, M_DATA, c->a[y] }, ed;

		if (size > 1 && es.a & 1) {
			c->a[y] += 2;
			m_fault(c, es.a, 1, M_DATA, c->pc + 4);
		}
		s = m_load(c, &es, size);
		c->a[y] += m_step(y, size);
		ed = es;
		ed.a = c->a[x];
		if (size > 1)
			m_even(c, ed.a, 1, M_DATA, c->pc + 4);
		d = m_load(c, &ed, size);
		c->a[x] += m_step(x, size);
		m_alu(c, M_CMP, d, s, size);
		m_fetch(c);
		return 1;
	}
	if (to_ea) {							/* Dn to memory; EOR also to a register */
		if (!m_is(op, group == 0xb ? M_DATA_ALTERABLE : M_MEMORY_ALTERABLE))
			return 0;
		e = m_ea(c, op, size);
		d = m_alu(c, group == 0xb ? M_EOR : kind, m_load(c, &e, size), c->d[x] & m_mask(size), size);
		m_fetch(c);
		if (size == 4 && e.kind == M_DREG)
			BUS_IDLE(4);
		m_store(c, &e, d, size);
		return 1;
	}
	if (!m_is(op, size == 1 || group == 8 || group == 0xc ? M_VALUE : M_ANY))
		return 0;
	e = m_ea(c, op, size);
	d = m_alu(c, kind, c->d[x] & m_mask(size), m_load(c, &e, size), size);
	m_fetch(c);
	if (size == 4 && kind == M_CMP)
		BUS_IDLE(2);
	else if (size == 4)
		m_long(&e);
	if (kind != M_CMP)
		m_setd(c, x, d, size);
	return 1;
}
/* E: shifts and rotates, a register by a count, or a word in memory by one bit */
static int m_groupshift(m68k_t *c, uint16_t op)
{
	int size = 1 << (op >> 6 & 3), left = op >> 8 & 1, count = op >> 9 & 7;
	uint32_t v;
	m_ea_t e;

	if (size == 8) {
		if (op & 0x800 || !m_is(op, M_MEMORY_ALTERABLE))
			return 0;
		e = m_ea(c, op, 2);
		v = m_shift(c, op >> 9 & 3, left, m_load(c, &e, 2), 1, 2);
		m_fetch(c);
		m_store(c, &e, v, 2);
		return 1;
	}
	count = op & 0x20 ? (int)(c->d[count] & 63) : count ? count : 8;
	v = m_shift(c, op >> 3 & 3, left, c->d[op & 7] & m_mask(size), count, size);
	m_fetch(c);
	BUS_IDLE((size == 4 ? 4 : 2) + 2 * count);
	m_setd(c, op & 7, v, size);
	return 1;
}

/* ---- what the machine calls ---- */

static __attribute__((noinline)) void m_execute(m68k_t *c)	/* its variables stay away from setjmp */
{
	uint16_t op = c->ir = c->next[0];
	int done;

	c->trace = !!(c->sr & M_T);
	switch (op >> 12) {
	case 0: done = m_group0(c, op); break;
	case 1: case 2: case 3: done = m_move(c, op); break;
	case 4: done = m_group4(c, op); break;
	case 5: done = m_group5(c, op); break;
	case 6: done = m_branch(c, op); break;
	case 7: done = m_moveq(c, op); break;
	case 0xa: m_refuse(c, 10); return;
	case 0xe: done = m_groupshift(c, op); break;
	case 0xf: m_refuse(c, 11); return;
	default: done = m_groupalu(c, op); break;
	}
	if (!done)
		m_refuse(c, 4);
}
/* one instruction, or the start of one exception or interrupt, or 4 clocks of waiting (UM 6.2.3: trace comes first,
 * then an interrupt, then the instruction); a processor that is halted waits too, until m68k_reset() */
static void m68k_step(m68k_t *c)
{
	int level, fresh;

	if (c->halted) {
		BUS_IDLE(4);
		return;
	}
	if (setjmp(m68k_out))
		return;
	if (c->trace) {
		c->busy = M_GROUP1;
		c->stopped = c->trace = 0;
		BUS_IDLE(4);
		m_exception(c, 9, c->pc, 0);
		return;
	}
	level = BUS_LEVEL();
	fresh = level == 7 && c->level != 7;		/* UM 6.3.2: this one is not masked */
	c->level = (uint8_t)level;
	if (level > (c->sr >> 8 & 7) || fresh) {
		c->busy = M_GROUP1;
		c->stopped = 0;
		c->ir = 0;
		BUS_IDLE(6);
		m_exception(c, 0, c->pc, level);
		return;
	}
	if (c->stopped)
		BUS_IDLE(4);
	else
		m_execute(c);
}
/* what the processor does when the reset line goes up (UM 6.3.1): 40 clocks, 6 reads; the other registers stay */
static void m68k_reset(m68k_t *c)
{
	uint32_t pc;

	c->halted = c->stopped = c->trace = c->level = 0;
	c->busy = M_GROUP0;
	m_setsr(c, M_S | 0x700);
	if (setjmp(m68k_out))
		return;
	BUS_IDLE(14);
	c->a[7] = m_r32(c, 0, M_PROGRAM);
	pc = m_r32(c, 4, M_PROGRAM);
	m_jump1(c, pc, 4);
	BUS_IDLE(2);
	m_jump2(c);
	c->busy = M_NORMAL;
}
#endif
