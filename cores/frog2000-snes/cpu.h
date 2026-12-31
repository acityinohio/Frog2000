/* SPDX-License-Identifier: MIT
 *
 * cpu.h: a plain 65816, one bus access after the other.  It is the processor of the simple
 * core, and what the assembly loop of step1/ is checked against; it does the instructions that the
 * loop leaves to it.
 *
 * Written from: the instruction tables of the W65C816S data sheet (what each instruction does, its
 * addressing modes and its cycles), checked with every test of
 * github.com/SingleStepTests/65816 (state, memory and order of the bus accesses).
 * No source of an emulator was read for it.
 *
 * Whoever includes it defines before:
 *   BUS_R(address)  BUS_W(address, value)   one byte, and count what the access costs
 *   BUS_IDLE()                              one internal cycle
 */
#include <stdint.h>

#ifndef CPU_H
#define CPU_H
typedef struct {
	uint16_t a, x, y, s, d, pc;
	uint8_t db, pb, p, e;
	uint8_t stopped, waiting;
} ref_t;
#endif

#if defined(BUS_R) && !defined(CPU_CODE)	/* the code, once, for whoever has a bus */
#ifndef BUS_VECTOR
#define BUS_VECTOR(a) BUS_R(a)		/* of an interrupt */
#endif
#define CPU_CODE

enum { FC = 1, FZ = 2, FI = 4, FD = 8, FX = 16, FM = 32, FV = 64, FN = 128 };

#define M8 (c->p & FM)
#define X8 (c->p & FX)
#define PBA(o) ((uint32_t)c->pb << 16 | (uint16_t)(o))

static inline uint8_t rf8(ref_t *c)
{
	uint8_t v = BUS_R(PBA(c->pc));

	c->pc++;
	return v;
}
static inline uint16_t rf16(ref_t *c)
{
	uint16_t l = rf8(c);

	return (uint16_t)(l | rf8(c) << 8);
}
static inline void rflag(ref_t *c, int f, int on)
{
	c->p = (uint8_t)(on ? c->p | f : c->p & ~f);
}
static inline void rnz(ref_t *c, uint16_t v, int wide)
{
	rflag(c, FZ, !(wide ? v : v & 0xff));
	rflag(c, FN, v & (wide ? 0x8000 : 0x80));
}
/* after everything that writes P or E */
static inline void rfix(ref_t *c)
{
	if (c->e) {
		c->p |= FM | FX;
		c->s = (uint16_t)(0x100 | (c->s & 0xff));
	}
	if (X8) {
		c->x &= 0xff;
		c->y &= 0xff;
	}
}
/* the old stack instructions stay in page 1 in emulation mode, the new ones do not */
static inline void rpush(ref_t *c, uint8_t v)
{
	BUS_W(c->s, v);
	c->s--;
	if (c->e)
		c->s = (uint16_t)(0x100 | (c->s & 0xff));
}
static inline uint8_t rpull(ref_t *c)
{
	c->s++;
	if (c->e)
		c->s = (uint16_t)(0x100 | (c->s & 0xff));
	return BUS_R(c->s);
}
static inline void npush(ref_t *c, uint8_t v)
{
	BUS_W(c->s, v);
	c->s--;
}
static inline uint8_t npull(ref_t *c)
{
	c->s++;
	return BUS_R(c->s);
}

/* addressing: gives the address of the low byte; *bank0: the high byte stays in bank 0 */
enum { A_DP, A_DPX, A_DPY, A_DPI, A_DPIX, A_DPIY, A_DPL, A_DPLY, A_ABS, A_ABX, A_ABY, A_LNG, A_LNX, A_SR, A_SRY };

static inline uint32_t rdp(ref_t *c, unsigned o)	/* old modes */
{
	if (c->e && !(c->d & 0xff))
		return (c->d & 0xff00) | (o & 0xff);
	return (uint16_t)(c->d + o);
}

static uint32_t rea(ref_t *c, int mode, int write, int *bank0)
{
	uint32_t o = 0, l, h, b, db = (uint32_t)c->db << 16;

	*bank0 = 0;
	if (mode <= A_DPLY) {
		o = rf8(c);
		if (c->d & 0xff)
			BUS_IDLE();
	}
	switch (mode) {
	case A_DP:
		*bank0 = 1;
		return (uint16_t)(c->d + o);
	case A_DPX:
	case A_DPY:
		BUS_IDLE();
		*bank0 = 1;
		return rdp(c, o + (mode == A_DPX ? c->x : c->y));
	case A_DPI:
		l = BUS_R(rdp(c, o));
		h = BUS_R(rdp(c, o + 1));
		return db + (l | h << 8);
	case A_DPIX:
		BUS_IDLE();
		b = rdp(c, o + c->x);
		l = BUS_R(b);
		h = BUS_R(c->e && !(c->d & 0xff) ? (b & 0xff00) | ((b + 1) & 0xff) : (uint16_t)(b + 1));
		return db + (l | h << 8);
	case A_DPIY:
		l = BUS_R(rdp(c, o));
		h = BUS_R(rdp(c, o + 1));
		l |= h << 8;
		if (write || !X8 || (l & 0xff) + c->y > 0xff)
			BUS_IDLE();
		return (db + l + c->y) & 0xffffff;
	case A_DPL:
	case A_DPLY:
		l = BUS_R((uint16_t)(c->d + o));
		h = BUS_R((uint16_t)(c->d + o + 1));
		b = BUS_R((uint16_t)(c->d + o + 2));
		return ((l | h << 8 | b << 16) + (mode == A_DPLY ? c->y : 0)) & 0xffffff;
	case A_ABS:
		return db + rf16(c);
	case A_ABX:
	case A_ABY:
		l = rf16(c);
		o = mode == A_ABX ? c->x : c->y;
		if (write || !X8 || (l & 0xff) + o > 0xff)
			BUS_IDLE();
		return (db + l + o) & 0xffffff;
	case A_LNG:
	case A_LNX:
		l = rf16(c);
		l |= (uint32_t)rf8(c) << 16;
		return (l + (mode == A_LNX ? c->x : 0)) & 0xffffff;
	case A_SR:
		o = rf8(c);
		BUS_IDLE();
		*bank0 = 1;
		return (uint16_t)(c->s + o);
	default:	/* A_SRY */
		o = rf8(c);
		BUS_IDLE();
		l = BUS_R((uint16_t)(c->s + o));
		h = BUS_R((uint16_t)(c->s + o + 1));
		BUS_IDLE();
		return (db + (l | h << 8) + c->y) & 0xffffff;
	}
}
static inline uint32_t rnext(uint32_t a, int bank0)
{
	return bank0 ? (uint16_t)(a + 1) : (a + 1) & 0xffffff;
}
static uint16_t rload(ref_t *c, int mode, int wide)
{
	int b0;
	uint32_t a = rea(c, mode, 0, &b0);
	uint16_t v = BUS_R(a);

	if (wide)
		v |= (uint16_t)(BUS_R(rnext(a, b0)) << 8);
	return v;
}
static void rstore(ref_t *c, int mode, int wide, uint16_t v)
{
	int b0;
	uint32_t a = rea(c, mode, 1, &b0);

	BUS_W(a, (uint8_t)v);
	if (wide)
		BUS_W(rnext(a, b0), (uint8_t)(v >> 8));
}

static void radd(ref_t *c, uint16_t v, int wide, int sub)
{
	unsigned a = wide ? c->a : c->a & 0xff, n = wide ? 4 : 2, sign = wide ? 0x8000 : 0x80, all = wide ? 0xffff : 0xff;
	unsigned r, carry = c->p & FC;

	if (sub)
		v = (uint16_t)(~v & all);
	if (!(c->p & FD)) {
		r = a + v + carry;
		rflag(c, FV, ~(a ^ v) & (a ^ r) & sign);
		carry = r > all;
	} else {	/* digit by digit; V comes from the sum before the last digit is corrected */
		r = 0;
		for (unsigned i = 0; i < n; i++) {
			unsigned s = 4 * i, t = (a >> s & 15) + (v >> s & 15) + carry;

			if (i == n - 1)
				rflag(c, FV, ~(a ^ v) & (a ^ (r | t << s)) & sign);
			if (sub) {
				carry = t > 15;
				if (!carry)
					t -= 6;
			} else {
				carry = t > 9;
				if (carry)
					t += 6;
			}
			r |= (t & 15) << s;
		}
	}
	rflag(c, FC, (int)carry);
	r &= all;
	c->a = (uint16_t)(wide ? r : (c->a & 0xff00) | r);
	rnz(c, (uint16_t)r, wide);
}
static void rcmp(ref_t *c, uint16_t r, uint16_t v, int wide)
{
	if (!wide) {
		r &= 0xff;
		v &= 0xff;
	}
	rflag(c, FC, r >= v);
	rnz(c, (uint16_t)(r - v), wide);
}
enum { O_ORA, O_AND, O_EOR, O_ADC, O_STA, O_LDA, O_CMP, O_SBC };
static void ralu(ref_t *c, int op, uint16_t v)
{
	int w = !M8;
	uint16_t keep = w ? 0 : c->a & 0xff00, r;

	switch (op) {
	case O_ORA: r = c->a | v; break;
	case O_AND: r = c->a & v; break;
	case O_EOR: r = c->a ^ v; break;
	case O_LDA: r = v; break;
	case O_CMP: rcmp(c, c->a, v, w); return;
	case O_SBC: radd(c, v, w, 1); return;
	default: radd(c, v, w, 0); return;
	}
	if (!w)
		r &= 0xff;
	c->a = r | keep;
	rnz(c, r, w);
}
enum { R_ASL, R_ROL, R_LSR, R_ROR, R_DEC, R_INC, R_TSB, R_TRB };
static uint16_t rmod(ref_t *c, int op, uint16_t v, int w)
{
	unsigned top = w ? 0x8000 : 0x80, all = w ? 0xffff : 0xff, cy = c->p & FC, r;

	v &= all;
	switch (op) {
	case R_ASL: r = v << 1; rflag(c, FC, v & top); break;
	case R_ROL: r = v << 1 | cy; rflag(c, FC, v & top); break;
	case R_LSR: r = v >> 1; rflag(c, FC, v & 1); break;
	case R_ROR: r = v >> 1 | (cy ? top : 0); rflag(c, FC, v & 1); break;
	case R_DEC: r = v - 1u; break;
	case R_INC: r = v + 1u; break;
	case R_TSB: rflag(c, FZ, !(v & c->a & all)); return (uint16_t)((v | c->a) & all);
	default: rflag(c, FZ, !(v & c->a & all)); return (uint16_t)(v & ~c->a & all);
	}
	r &= all;
	rnz(c, (uint16_t)r, w);
	return (uint16_t)r;
}
static void rrmw(ref_t *c, int op, int mode)
{
	int b0, w = !M8;
	uint32_t a = rea(c, mode, 1, &b0), h = rnext(a, b0);
	uint16_t v = BUS_R(a);

	if (w)
		v |= (uint16_t)(BUS_R(h) << 8);
	BUS_IDLE();
	v = rmod(c, op, v, w);
	if (w)
		BUS_W(h, (uint8_t)(v >> 8));
	BUS_W(a, (uint8_t)v);
}
static void rbra(ref_t *c, int yes)
{
	int8_t o = (int8_t)rf8(c);
	uint16_t to = (uint16_t)(c->pc + o);

	if (!yes)
		return;
	BUS_IDLE();
	if (c->e && (to ^ c->pc) & 0xff00)
		BUS_IDLE();
	c->pc = to;
}
/* kind: 0 IRQ, 1 NMI, 2 BRK, 3 COP */
static void rtake(ref_t *c, int kind)
{
	static const uint16_t native[] = { 0xffee, 0xffea, 0xffe6, 0xffe4 }, old[] = { 0xfffe, 0xfffa, 0xfffe, 0xfff4 };
	uint16_t v = c->e ? old[kind] : native[kind];

	if (!c->e)
		rpush(c, c->pb);
	rpush(c, (uint8_t)(c->pc >> 8));
	rpush(c, (uint8_t)c->pc);
	rpush(c, (uint8_t)(c->e && kind < 2 ? c->p & ~FX : c->p));
	c->p = (uint8_t)((c->p | FI) & ~FD);
	c->pb = 0;
	c->pc = BUS_VECTOR(v);
	c->pc |= (uint16_t)(BUS_VECTOR(v + 1u) << 8);
}
static inline void ref_interrupt(ref_t *c, int kind)
{
	c->waiting = 0;
	(void)BUS_R(PBA(c->pc));
	BUS_IDLE();
	rtake(c, kind);
}
static inline void rpushw(ref_t *c, uint16_t v)
{
	npush(c, (uint8_t)(v >> 8));
	npush(c, (uint8_t)v);
	rfix(c);
}

static void ref_step(ref_t *c)
{
	static const uint8_t col[32] = {	/* the addressing mode of the arithmetic group, by the low 5 bits */
		[0x01] = A_DPIX, [0x03] = A_SR, [0x05] = A_DP, [0x07] = A_DPL, [0x0d] = A_ABS, [0x0f] = A_LNG,
		[0x11] = A_DPIY, [0x12] = A_DPI, [0x13] = A_SRY, [0x15] = A_DPX, [0x17] = A_DPLY, [0x19] = A_ABY,
		[0x1d] = A_ABX, [0x1f] = A_LNX
	};
	unsigned op = rf8(c), t, u;
	uint16_t v;

	/* the arithmetic group: ORA AND EOR ADC STA LDA CMP SBC */
	if ((op & 3) == 3 ? (op & 0x0f) != 0x0b : (op & 3) == 1 || (op & 0x1f) == 0x12) {
		int k = op >> 5;

		if ((op & 0x1f) == 0x09) {
			if (op == 0x89) {	/* BIT # */
				v = M8 ? rf8(c) : rf16(c);
				rflag(c, FZ, !(v & c->a & (M8 ? 0xff : 0xffff)));
				return;
			}
			ralu(c, k, M8 ? rf8(c) : rf16(c));
		} else if (k == O_STA)
			rstore(c, col[op & 31], !M8, c->a);
		else
			ralu(c, k, rload(c, col[op & 31], !M8));
		return;
	}
	switch (op) {
	/* shifts, INC, DEC, TSB, TRB in memory */
#define RMW(o, k) \
	case o + 0x06: rrmw(c, k, A_DP); break; \
	case o + 0x0e: rrmw(c, k, A_ABS); break; \
	case o + 0x16: rrmw(c, k, A_DPX); break; \
	case o + 0x1e: rrmw(c, k, A_ABX); break;
	RMW(0x00, R_ASL) RMW(0x20, R_ROL) RMW(0x40, R_LSR) RMW(0x60, R_ROR) RMW(0xc0, R_DEC) RMW(0xe0, R_INC)
	case 0x04: rrmw(c, R_TSB, A_DP); break;
	case 0x0c: rrmw(c, R_TSB, A_ABS); break;
	case 0x14: rrmw(c, R_TRB, A_DP); break;
	case 0x1c: rrmw(c, R_TRB, A_ABS); break;
#define RA(o, k) case o: BUS_IDLE(); v = rmod(c, k, c->a, !M8); c->a = M8 ? (uint16_t)((c->a & 0xff00) | v) : v; break;
	RA(0x0a, R_ASL) RA(0x2a, R_ROL) RA(0x4a, R_LSR) RA(0x6a, R_ROR) RA(0x3a, R_DEC) RA(0x1a, R_INC)
#define RI(o, r, k) case o: BUS_IDLE(); c->r = rmod(c, k, c->r, !X8); break;
	RI(0xca, x, R_DEC) RI(0x88, y, R_DEC) RI(0xe8, x, R_INC) RI(0xc8, y, R_INC)
	/* index registers */
#define LD(o, r, how) case o: c->r = how; rnz(c, c->r, !X8); break;
#define IMMX (X8 ? rf8(c) : rf16(c))
	LD(0xa2, x, IMMX) LD(0xa0, y, IMMX)
	LD(0xa6, x, rload(c, A_DP, !X8)) LD(0xa4, y, rload(c, A_DP, !X8))
	LD(0xae, x, rload(c, A_ABS, !X8)) LD(0xac, y, rload(c, A_ABS, !X8))
	LD(0xb6, x, rload(c, A_DPY, !X8)) LD(0xb4, y, rload(c, A_DPX, !X8))
	LD(0xbe, x, rload(c, A_ABY, !X8)) LD(0xbc, y, rload(c, A_ABX, !X8))
	case 0x86: rstore(c, A_DP, !X8, c->x); break;
	case 0x84: rstore(c, A_DP, !X8, c->y); break;
	case 0x8e: rstore(c, A_ABS, !X8, c->x); break;
	case 0x8c: rstore(c, A_ABS, !X8, c->y); break;
	case 0x96: rstore(c, A_DPY, !X8, c->x); break;
	case 0x94: rstore(c, A_DPX, !X8, c->y); break;
	case 0x64: rstore(c, A_DP, !M8, 0); break;
	case 0x74: rstore(c, A_DPX, !M8, 0); break;
	case 0x9c: rstore(c, A_ABS, !M8, 0); break;
	case 0x9e: rstore(c, A_ABX, !M8, 0); break;
	case 0xe0: rcmp(c, c->x, IMMX, !X8); break;
	case 0xc0: rcmp(c, c->y, IMMX, !X8); break;
	case 0xe4: rcmp(c, c->x, rload(c, A_DP, !X8), !X8); break;
	case 0xc4: rcmp(c, c->y, rload(c, A_DP, !X8), !X8); break;
	case 0xec: rcmp(c, c->x, rload(c, A_ABS, !X8), !X8); break;
	case 0xcc: rcmp(c, c->y, rload(c, A_ABS, !X8), !X8); break;
	case 0x24: case 0x2c: case 0x34: case 0x3c:
		v = rload(c, op == 0x24 ? A_DP : op == 0x2c ? A_ABS : op == 0x34 ? A_DPX : A_ABX, !M8);
		rflag(c, FZ, !(v & c->a & (M8 ? 0xff : 0xffff)));
		if (!M8)
			v >>= 8;
		rflag(c, FN, v & 0x80);
		rflag(c, FV, v & 0x40);
		break;
	/* transfers */
#define TR(o, to, from, w) case o: BUS_IDLE(); c->to = (w) ? c->from : c->from & 0xff; rnz(c, c->to, w); break;
	TR(0xaa, x, a, !X8) TR(0xa8, y, a, !X8) TR(0xba, x, s, !X8) TR(0x9b, y, x, !X8) TR(0xbb, x, y, !X8)
	TR(0x5b, d, a, 1) TR(0x7b, a, d, 1) TR(0x3b, a, s, 1)
	case 0x8a: case 0x98:
		BUS_IDLE();
		v = op == 0x8a ? c->x : c->y;
		c->a = M8 ? (uint16_t)((c->a & 0xff00) | (v & 0xff)) : v;
		rnz(c, v, !M8);
		break;
	case 0x1b: BUS_IDLE(); c->s = c->a; rfix(c); break;
	case 0x9a: BUS_IDLE(); c->s = c->x; rfix(c); break;
	case 0xeb: BUS_IDLE(); BUS_IDLE(); c->a = (uint16_t)(c->a << 8 | c->a >> 8); rnz(c, c->a, 0); break;
	/* branches */
	case 0x10: rbra(c, !(c->p & FN)); break;
	case 0x30: rbra(c, c->p & FN); break;
	case 0x50: rbra(c, !(c->p & FV)); break;
	case 0x70: rbra(c, c->p & FV); break;
	case 0x80: rbra(c, 1); break;
	case 0x90: rbra(c, !(c->p & FC)); break;
	case 0xb0: rbra(c, c->p & FC); break;
	case 0xd0: rbra(c, !(c->p & FZ)); break;
	case 0xf0: rbra(c, c->p & FZ); break;
	case 0x82: v = rf16(c); BUS_IDLE(); c->pc = (uint16_t)(c->pc + v); break;
	/* jumps */
	case 0x4c: c->pc = rf16(c); break;
	case 0x5c: v = rf16(c); c->pb = rf8(c); c->pc = v; break;
	case 0x6c: v = rf16(c); t = BUS_R(v); c->pc = (uint16_t)(t | BUS_R((uint16_t)(v + 1)) << 8); break;
	case 0x7c:
		v = (uint16_t)(rf16(c) + c->x);
		BUS_IDLE();
		t = BUS_R(PBA(v));
		c->pc = (uint16_t)(t | BUS_R(PBA(v + 1)) << 8);
		break;
	case 0xdc:
		v = rf16(c);
		t = BUS_R(v);
		t |= (unsigned)BUS_R((uint16_t)(v + 1)) << 8;
		c->pb = BUS_R((uint16_t)(v + 2));
		c->pc = (uint16_t)t;
		break;
	case 0x20:
		v = rf16(c);
		BUS_IDLE();
		c->pc--;
		rpush(c, (uint8_t)(c->pc >> 8));
		rpush(c, (uint8_t)c->pc);
		c->pc = v;
		break;
	case 0x22:
		v = rf16(c);
		npush(c, c->pb);
		BUS_IDLE();
		t = rf8(c);
		c->pc--;
		npush(c, (uint8_t)(c->pc >> 8));
		npush(c, (uint8_t)c->pc);
		c->pb = (uint8_t)t;
		c->pc = v;
		rfix(c);
		break;
	case 0xfc:
		t = rf8(c);
		npush(c, (uint8_t)(c->pc >> 8));
		npush(c, (uint8_t)c->pc);
		t |= (unsigned)rf8(c) << 8;
		BUS_IDLE();
		v = (uint16_t)(t + c->x);
		t = BUS_R(PBA(v));
		c->pc = (uint16_t)(t | BUS_R(PBA(v + 1)) << 8);
		rfix(c);
		break;
	case 0x60:
		BUS_IDLE();
		BUS_IDLE();
		t = rpull(c);
		t |= (unsigned)rpull(c) << 8;
		BUS_IDLE();
		c->pc = (uint16_t)(t + 1);
		break;
	case 0x6b:
		BUS_IDLE();
		BUS_IDLE();
		t = npull(c);
		t |= (unsigned)npull(c) << 8;
		c->pb = npull(c);
		c->pc = (uint16_t)(t + 1);
		rfix(c);
		break;
	case 0x40:
		BUS_IDLE();
		BUS_IDLE();
		c->p = rpull(c);
		t = rpull(c);
		t |= (unsigned)rpull(c) << 8;
		if (!c->e)
			c->pb = rpull(c);
		c->pc = (uint16_t)t;
		rfix(c);
		break;
	case 0x00: case 0x02: rf8(c); rtake(c, op ? 3 : 2); break;
	/* stack */
	case 0x48: BUS_IDLE(); if (!M8) rpush(c, (uint8_t)(c->a >> 8)); rpush(c, (uint8_t)c->a); break;
	case 0xda: BUS_IDLE(); if (!X8) rpush(c, (uint8_t)(c->x >> 8)); rpush(c, (uint8_t)c->x); break;
	case 0x5a: BUS_IDLE(); if (!X8) rpush(c, (uint8_t)(c->y >> 8)); rpush(c, (uint8_t)c->y); break;
	case 0x08: BUS_IDLE(); rpush(c, c->p); break;
	case 0x8b: BUS_IDLE(); rpush(c, c->db); break;
	case 0x4b: BUS_IDLE(); rpush(c, c->pb); break;
	case 0x0b: BUS_IDLE(); rpushw(c, c->d); break;
	case 0x68: case 0xfa: case 0x7a: {
		int w = op == 0x68 ? !M8 : !X8;

		BUS_IDLE();
		BUS_IDLE();
		v = rpull(c);
		if (w)
			v |= (uint16_t)(rpull(c) << 8);
		rnz(c, v, w);
		if (op == 0x68)
			c->a = w ? v : (uint16_t)((c->a & 0xff00) | v);
		else if (op == 0xfa)
			c->x = v;
		else
			c->y = v;
		break;
	}
	case 0x28: BUS_IDLE(); BUS_IDLE(); c->p = rpull(c); rfix(c); break;
	case 0xab: BUS_IDLE(); BUS_IDLE(); c->db = npull(c); rnz(c, c->db, 0); rfix(c); break;
	case 0x2b:
		BUS_IDLE();
		BUS_IDLE();
		t = npull(c);
		c->d = (uint16_t)(t | npull(c) << 8);
		rnz(c, c->d, 1);
		rfix(c);
		break;
	case 0xf4: rpushw(c, rf16(c)); break;
	case 0x62: v = rf16(c); BUS_IDLE(); rpushw(c, (uint16_t)(c->pc + v)); break;
	case 0xd4:
		t = rf8(c);
		if (c->d & 0xff)
			BUS_IDLE();
		u = BUS_R((uint16_t)(c->d + t));
		u |= (unsigned)BUS_R((uint16_t)(c->d + t + 1)) << 8;
		rpushw(c, (uint16_t)u);
		break;
	/* flags */
	case 0x18: BUS_IDLE(); c->p &= (uint8_t)~FC; break;
	case 0x38: BUS_IDLE(); c->p |= FC; break;
	case 0x58: BUS_IDLE(); c->p &= (uint8_t)~FI; break;
	case 0x78: BUS_IDLE(); c->p |= FI; break;
	case 0xb8: BUS_IDLE(); c->p &= (uint8_t)~FV; break;
	case 0xd8: BUS_IDLE(); c->p &= (uint8_t)~FD; break;
	case 0xf8: BUS_IDLE(); c->p |= FD; break;
	case 0xc2: t = rf8(c); BUS_IDLE(); c->p &= (uint8_t)~t; rfix(c); break;
	case 0xe2: t = rf8(c); BUS_IDLE(); c->p |= (uint8_t)t; rfix(c); break;
	case 0xfb: BUS_IDLE(); t = c->e; c->e = c->p & FC; rflag(c, FC, (int)t); rfix(c); break;
	/* the rest */
	case 0xea: BUS_IDLE(); break;
	case 0x42: c->pc++; BUS_IDLE(); break;
	case 0x44: case 0x54:
		t = rf8(c);
		u = rf8(c);
		c->db = (uint8_t)t;
		v = BUS_R((uint32_t)u << 16 | c->x);
		BUS_W((uint32_t)t << 16 | c->y, (uint8_t)v);
		BUS_IDLE();
		BUS_IDLE();
		if (op == 0x54) {
			c->x++;
			c->y++;
		} else {
			c->x--;
			c->y--;
		}
		rfix(c);
		if (c->a--)
			c->pc = (uint16_t)(c->pc - 3);
		break;
	case 0xcb: BUS_IDLE(); BUS_IDLE(); c->waiting = 1; break;
	case 0xdb: BUS_IDLE(); BUS_IDLE(); c->stopped = 1; break;
	}
}
#endif
