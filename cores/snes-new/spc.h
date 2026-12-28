/* SPDX-License-Identifier: MIT
 *
 * spc.h: a plain SPC700, the processor of the sound side, one bus access after the other.
 *
 * Written from: Fullsnes, "SNES APU SPC700 CPU" (what each instruction does, its flags and its time) and
 * "SPC700 Division Overflow/Result".  The order of the bus accesses inside an instruction is not in that
 * description; it was taken from what github.com/SingleStepTests/spc700 lists for each instruction.
 * No source of an emulator was read for it.
 *
 * Whoever includes it defines before:
 *   SPC_R(address)  SPC_W(address, value)   one byte, one cycle
 *   SPC_IDLE()                              one cycle without the bus
 *
 * An instruction works on the copy of the registers it is given and has no other effect than its bus
 * accesses.  apu.c needs that: it stops in the middle of an instruction and later begins it again.
 */
#include <stdint.h>

#ifndef SPC_H
#define SPC_H
typedef struct {
	uint16_t pc;
	uint8_t a, x, y, s, p;
	uint8_t stopped;
} spc_t;
#endif

#if defined(SPC_R) && !defined(SPC_CODE)	/* the code, once, for whoever has a bus */
#define SPC_CODE

enum { SC = 1, SZ = 2, SI = 4, SH = 8, SB = 16, SP = 32, SV = 64, SN = 128 };

static inline void sflag(spc_t *c, int f, int on)
{
	c->p = (uint8_t)(on ? c->p | f : c->p & ~f);
}
static inline uint8_t snz(spc_t *c, unsigned v)
{
	sflag(c, SN, v & 0x80);
	sflag(c, SZ, !(v & 0xff));
	return (uint8_t)v;
}
static inline uint8_t sfetch(spc_t *c)
{
	uint8_t v = SPC_R(c->pc);

	c->pc++;
	return v;
}
static inline uint16_t sfetchw(spc_t *c)
{
	unsigned v = sfetch(c);

	return (uint16_t)(v | (unsigned)sfetch(c) << 8);
}
static inline void sidle(int n)
{
	while (n--)
		SPC_IDLE();
}
static inline void sagain(spc_t *c) { (void)SPC_R(c->pc); }	/* a look at the next byte, for nothing */

/* the first page or the second, as flag P says; addresses stay inside it */
static inline uint16_t spage(spc_t *c, unsigned o) { return (uint16_t)((c->p & SP) << 3 | (o & 0xff)); }
static inline uint16_t sword(spc_t *c, unsigned o)
{
	unsigned v = SPC_R(spage(c, o));

	return (uint16_t)(v | (unsigned)SPC_R(spage(c, o + 1)) << 8);
}
static inline void spush(spc_t *c, uint8_t v)
{
	SPC_W((uint16_t)(0x100 | c->s), v);
	c->s--;
}
static inline uint8_t spull(spc_t *c)
{
	c->s++;
	return SPC_R((uint16_t)(0x100 | c->s));
}

/* the lower five bits of an instruction say where the operand lies: 04-07, 14-17 */
static uint16_t swhere(spc_t *c, int mode)
{
	uint16_t a;

	switch (mode) {
	case 0x04: return spage(c, sfetch(c));				/* aa */
	case 0x05: return sfetchw(c);					/* !aaaa */
	case 0x06: sagain(c); return spage(c, c->x);			/* (X) */
	case 0x07:							/* [aa+X] */
		a = sfetch(c);
		sidle(1);
		return sword(c, a + c->x);
	case 0x14: a = sfetch(c); sidle(1); return spage(c, a + c->x);	/* aa+X */
	case 0x15: a = sfetchw(c); sidle(1); return (uint16_t)(a + c->x);
	case 0x16: a = sfetchw(c); sidle(1); return (uint16_t)(a + c->y);
	default:							/* [aa]+Y, for a store */
		a = sfetch(c);
		return (uint16_t)(sword(c, a) + c->y);
	}
}
/* [aa]+Y waits once more: a load before it looks for the address, a store after it */
static uint8_t sload(spc_t *c, int mode)
{
	uint16_t a;

	if (mode != 0x17)
		return SPC_R(swhere(c, mode));
	a = sfetch(c);
	sidle(1);
	return SPC_R((uint16_t)(sword(c, a) + c->y));
}
static void sstore(spc_t *c, int mode, uint8_t v)
{
	uint16_t a = swhere(c, mode);

	if (mode == 0x17)
		SPC_IDLE();
	(void)SPC_R(a);		/* a store reads first */
	SPC_W(a, v);
}

static uint8_t sadd(spc_t *c, unsigned a, unsigned b)
{
	unsigned r = a + b + (c->p & SC);

	sflag(c, SC, r > 0xff);
	sflag(c, SH, (a ^ b ^ r) & 0x10);
	sflag(c, SV, ~(a ^ b) & (a ^ r) & 0x80);
	return snz(c, r);
}
static void scmp(spc_t *c, unsigned a, unsigned b)
{
	sflag(c, SC, a >= b);
	snz(c, a - b);
}
/* OR AND EOR CMP ADC SBC; CMP gives back a */
static uint8_t salu(spc_t *c, int op, uint8_t a, uint8_t b)
{
	switch (op) {
	case 0: return snz(c, a | b);
	case 1: return snz(c, a & b);
	case 2: return snz(c, a ^ b);
	case 3: scmp(c, a, b); return a;
	case 4: return sadd(c, a, b);
	default: return sadd(c, a, (uint8_t)~b);
	}
}
/* ASL ROL LSR ROR DEC INC */
static uint8_t smod(spc_t *c, int op, uint8_t v)
{
	unsigned carry = c->p & SC;

	switch (op) {
	case 0: sflag(c, SC, v & 0x80); return snz(c, (unsigned)v << 1);
	case 1: sflag(c, SC, v & 0x80); return snz(c, (unsigned)v << 1 | carry);
	case 2: sflag(c, SC, v & 1); return snz(c, v >> 1);
	case 3: sflag(c, SC, v & 1); return snz(c, v >> 1 | carry << 7);
	case 4: return snz(c, v - 1u);
	default: return snz(c, v + 1u);
	}
}
static void sbranch(spc_t *c, int yes)
{
	int8_t to = (int8_t)sfetch(c);

	if (yes) {
		sidle(2);
		c->pc = (uint16_t)(c->pc + to);
	}
}
static void scall(spc_t *c, uint16_t to)
{
	spush(c, (uint8_t)(c->pc >> 8));
	spush(c, (uint8_t)c->pc);
	c->pc = to;
}
static void sdiv(spc_t *c)
{
	uint32_t t = (uint32_t)c->y << 8 | c->a, x = (uint32_t)c->x << 9;

	sflag(c, SH, (c->x & 15) <= (c->y & 15));
	for (int i = 0; i < 9; i++) {		/* a register of 17 bits that turns round */
		t = (t << 1 | t >> 16) & 0x1ffff;
		if (t >= x)
			t ^= 1;
		if (t & 1)
			t = (t - x) & 0x1ffff;
	}
	c->a = (uint8_t)t;
	c->y = (uint8_t)(t >> 9);
	sflag(c, SV, t & 0x100);
	snz(c, c->a);
}
/* one bit of memory and the carry; the upper three bits of the address say which bit */
static void sbit(spc_t *c, int op)
{
	unsigned at = sfetchw(c), bit = at >> 13;
	uint16_t a = at & 0x1fff;
	uint8_t v = SPC_R(a);
	int on = v >> bit & 1;

	switch (op >> 5) {
	case 0: SPC_IDLE(); if (on) c->p |= SC; break;			/* OR1 */
	case 1: SPC_IDLE(); if (!on) c->p |= SC; break;
	case 2: if (!on) c->p &= (uint8_t)~SC; break;			/* AND1 */
	case 3: if (on) c->p &= (uint8_t)~SC; break;
	case 4: SPC_IDLE(); c->p ^= (uint8_t)on; break;			/* EOR1 */
	case 5: sflag(c, SC, on); break;				/* MOV1 C,m */
	case 6:								/* MOV1 m,C */
		SPC_IDLE();
		SPC_W(a, (uint8_t)((v & ~(1u << bit)) | (unsigned)(c->p & SC) << bit));
		break;
	default: SPC_W(a, (uint8_t)(v ^ 1u << bit)); break;		/* NOT1 */
	}
}
/* INCW DECW CMPW ADDW SUBW MOVW: YA and two bytes of the page */
static void sya(spc_t *c, int op)
{
	unsigned o = sfetch(c), ya = (unsigned)c->y << 8 | c->a, v;
	uint16_t lo = spage(c, o), hi = spage(c, o + 1);

	if (op == 0x1a || op == 0x3a) {
		v = SPC_R(lo) + (op == 0x3a ? 1u : 0xffffu);
		SPC_W(lo, (uint8_t)v);
		v += (unsigned)SPC_R(hi) << 8;
		SPC_W(hi, (uint8_t)(v >> 8));
		sflag(c, SN, v & 0x8000);
		sflag(c, SZ, !(v & 0xffff));
		return;
	}
	v = SPC_R(lo);
	if (op == 0xda) {
		SPC_W(lo, c->a);
		SPC_W(hi, c->y);
		return;
	}
	if (op != 0x5a)
		SPC_IDLE();
	v |= (unsigned)SPC_R(hi) << 8;
	if (op == 0x5a) {
		sflag(c, SC, ya >= v);
		v = ya - v;
	} else if (op != 0xba) {	/* as two sums of a byte: H and V are those of the upper one */
		if (op == 0x9a)
			v ^= 0xffff;
		sflag(c, SC, op == 0x9a);
		ya = sadd(c, c->a, v & 0xff);
		v = ya | (unsigned)sadd(c, c->y, v >> 8) << 8;
	}
	sflag(c, SN, v & 0x8000);
	sflag(c, SZ, !(v & 0xffff));
	if (op != 0x5a) {
		c->a = (uint8_t)v;
		c->y = (uint8_t)(v >> 8);
	}
}

static void spc_step(spc_t *c)
{
	static const uint8_t flag[4] = { SN, SV, SC, SZ };
	int op, hi, lo;
	uint8_t v, w;
	uint16_t a;

	if (c->stopped) {
		sagain(c);
		SPC_IDLE();
		return;
	}
	op = sfetch(c);
	hi = op >> 5;
	lo = op & 0x1f;

	/* what follows a pattern */
	switch (lo) {
	case 0x01: case 0x11:						/* TCALL */
		sagain(c);
		sidle(1);
		a = (uint16_t)(0xffde - (op >> 4) * 2);
		scall(c, 0);
		sidle(1);
		c->pc = SPC_R(a);
		c->pc |= (uint16_t)(SPC_R((uint16_t)(a + 1)) << 8);
		return;
	case 0x02: case 0x12:						/* SET1 CLR1 */
		a = spage(c, sfetch(c));
		v = SPC_R(a);
		SPC_W(a, (uint8_t)(lo == 2 ? v | 1u << hi : v & ~(1u << hi)));
		return;
	case 0x03: case 0x13:						/* BBS BBC */
		v = SPC_R(spage(c, sfetch(c)));
		sidle(1);
		sbranch(c, (v >> hi & 1) == (lo == 3));
		return;
	case 0x10:							/* BPL BMI BVC BVS BCC BCS BNE BEQ */
		sbranch(c, !(c->p & flag[hi >> 1]) == !(hi & 1));
		return;
	case 0x04: case 0x05: case 0x06: case 0x07: case 0x14: case 0x15: case 0x16: case 0x17:
		if (hi < 6)
			c->a = salu(c, hi, c->a, sload(c, lo));
		else if (hi == 6)
			sstore(c, lo, c->a);
		else
			c->a = snz(c, sload(c, lo));
		return;
	case 0x08:
		if (hi < 6)
			c->a = salu(c, hi, c->a, sfetch(c));
		else if (hi == 6)
			scmp(c, c->x, sfetch(c));
		else
			c->a = snz(c, sfetch(c));
		return;
	case 0x09:
		if (hi < 6) {						/* bb to aa */
			v = SPC_R(spage(c, sfetch(c)));
			a = spage(c, sfetch(c));
			w = SPC_R(a);
			w = salu(c, hi, w, v);
			if (hi == 3)
				SPC_IDLE();
			else
				SPC_W(a, w);
		} else if (hi == 6)
			sstore(c, 0x05, c->x);
		else
			c->x = snz(c, sload(c, 0x05));
		return;
	case 0x18:
		if (hi < 6) {						/* a number to aa */
			v = sfetch(c);
			a = spage(c, sfetch(c));
			w = SPC_R(a);
			w = salu(c, hi, w, v);
			if (hi == 3)
				SPC_IDLE();
			else
				SPC_W(a, w);
		} else if (hi == 6)
			sstore(c, 0x04, c->x);
		else
			c->x = snz(c, sload(c, 0x04));
		return;
	case 0x19:
		if (hi < 6) {						/* (Y) to (X) */
			sagain(c);
			v = SPC_R(spage(c, c->y));
			a = spage(c, c->x);
			w = SPC_R(a);
			w = salu(c, hi, w, v);
			if (hi == 3)
				SPC_IDLE();
			else
				SPC_W(a, w);
		} else {						/* MOV aa+Y,X and MOV X,aa+Y */
			a = sfetch(c);
			sidle(1);
			a = spage(c, a + c->y);
			v = SPC_R(a);
			if (hi == 6)
				SPC_W(a, c->x);
			else
				c->x = snz(c, v);
		}
		return;
	case 0x0a:
		sbit(c, op);
		return;
	case 0x0b: case 0x0c: case 0x1b:				/* ASL ... INC in memory; MOV with Y */
		lo = lo == 0x0b ? 0x04 : lo == 0x0c ? 0x05 : 0x14;
		if (hi < 6) {
			a = swhere(c, lo);
			v = SPC_R(a);
			SPC_W(a, smod(c, hi, v));
		} else if (hi == 6)
			sstore(c, lo, c->y);
		else
			c->y = snz(c, sload(c, lo));
		return;
	case 0x1a:
		if (op != 0xfa) {
			sya(c, op);
			return;
		}
		v = SPC_R(spage(c, sfetch(c)));				/* MOV aa,bb: the only store there that does not read */
		SPC_W(spage(c, sfetch(c)), v);
		return;
	case 0x1c:
		sagain(c);
		if (hi < 6)
			c->a = smod(c, hi, c->a);
		else if (hi == 6)
			c->y = smod(c, 4, c->y);
		else
			c->y = smod(c, 5, c->y);
		return;
	}

	/* the others, one by one */
	switch (op) {
	case 0x1d: sagain(c); c->x = smod(c, 4, c->x); return;
	case 0x3d: sagain(c); c->x = smod(c, 5, c->x); return;
	case 0x5d: sagain(c); c->x = snz(c, c->a); return;
	case 0x7d: sagain(c); c->a = snz(c, c->x); return;
	case 0x9d: sagain(c); c->x = snz(c, c->s); return;
	case 0xbd: sagain(c); c->s = c->x; return;
	case 0xdd: sagain(c); c->a = snz(c, c->y); return;
	case 0xfd: sagain(c); c->y = snz(c, c->a); return;
	case 0x8d: c->y = snz(c, sfetch(c)); return;
	case 0xcd: c->x = snz(c, sfetch(c)); return;
	case 0xad: scmp(c, c->y, sfetch(c)); return;
	case 0x1e: scmp(c, c->x, sload(c, 0x05)); return;
	case 0x3e: scmp(c, c->x, sload(c, 0x04)); return;
	case 0x5e: scmp(c, c->y, sload(c, 0x05)); return;
	case 0x7e: scmp(c, c->y, sload(c, 0x04)); return;

	case 0x00: sagain(c); return;					/* NOP */
	case 0x20: sagain(c); sflag(c, SP, 0); return;
	case 0x40: sagain(c); sflag(c, SP, 1); return;
	case 0x60: sagain(c); sflag(c, SC, 0); return;
	case 0x80: sagain(c); sflag(c, SC, 1); return;
	case 0xa0: sagain(c); sidle(1); sflag(c, SI, 1); return;
	case 0xc0: sagain(c); sidle(1); sflag(c, SI, 0); return;
	case 0xe0: sagain(c); c->p &= (uint8_t)~(SV | SH); return;
	case 0xed: sagain(c); sidle(1); c->p ^= SC; return;

	case 0x0d: sagain(c); spush(c, c->p); sidle(1); return;
	case 0x2d: sagain(c); spush(c, c->a); sidle(1); return;
	case 0x4d: sagain(c); spush(c, c->x); sidle(1); return;
	case 0x6d: sagain(c); spush(c, c->y); sidle(1); return;
	case 0x8e: sagain(c); sidle(1); c->p = spull(c); return;
	case 0xae: sagain(c); sidle(1); c->a = spull(c); return;
	case 0xce: sagain(c); sidle(1); c->x = spull(c); return;
	case 0xee: sagain(c); sidle(1); c->y = spull(c); return;

	case 0x0e: case 0x4e:						/* TSET1 TCLR1: flags as for CMP A, but C stays */
		a = sfetchw(c);
		v = SPC_R(a);
		(void)SPC_R(a);
		snz(c, (unsigned)c->a - v);
		SPC_W(a, (uint8_t)(op == 0x0e ? v | c->a : v & ~c->a));
		return;
	case 0x0f:							/* BRK */
		sagain(c);
		scall(c, c->pc);
		spush(c, c->p);
		sidle(1);
		c->p = (uint8_t)((c->p | SB) & ~SI);
		c->pc = SPC_R(0xffde);
		c->pc |= (uint16_t)(SPC_R(0xffdf) << 8);
		return;
	case 0x1f:
		a = (uint16_t)(sfetchw(c) + c->x);
		sidle(1);
		c->pc = SPC_R(a);
		c->pc |= (uint16_t)(SPC_R((uint16_t)(a + 1)) << 8);
		return;
	case 0x5f: c->pc = sfetchw(c); return;
	case 0x3f: a = sfetchw(c); sidle(1); scall(c, a); sidle(2); return;
	case 0x4f: a = sfetch(c); sidle(1); scall(c, (uint16_t)(0xff00 | a)); sidle(1); return;
	case 0x6f: case 0x7f:						/* RET RETI */
		sagain(c);
		sidle(1);
		if (op == 0x7f)
			c->p = spull(c);
		a = spull(c);
		c->pc = (uint16_t)(a | spull(c) << 8);
		return;
	case 0x2f: sbranch(c, 1); return;
	case 0x2e: case 0xde:						/* CBNE */
		a = sfetch(c);
		if (op == 0xde)
			sidle(1);
		v = SPC_R(spage(c, a + (op == 0xde ? c->x : 0u)));
		sidle(1);
		sbranch(c, v != c->a);
		return;
	case 0x6e:							/* DBNZ aa */
		a = spage(c, sfetch(c));
		v = (uint8_t)(SPC_R(a) - 1);
		SPC_W(a, v);
		sbranch(c, v);
		return;
	case 0xfe: sagain(c); sidle(1); c->y--; sbranch(c, c->y); return;

	case 0x8f:							/* MOV aa,number */
		v = sfetch(c);
		a = spage(c, sfetch(c));
		(void)SPC_R(a);
		SPC_W(a, v);
		return;
	case 0xaf: sagain(c); sidle(1); SPC_W(spage(c, c->x), c->a); c->x++; return;
	case 0xbf: sagain(c); c->a = snz(c, SPC_R(spage(c, c->x))); sidle(1); c->x++; return;

	case 0x9e: sagain(c); sidle(10); sdiv(c); return;
	case 0xcf:							/* MUL: the flags look at Y only */
		sagain(c);
		sidle(7);
		a = (uint16_t)(c->y * c->a);
		c->a = (uint8_t)a;
		c->y = snz(c, a >> 8);
		return;
	case 0x9f: sagain(c); sidle(3); c->a = snz(c, (unsigned)c->a << 4 | c->a >> 4); return;
	case 0xdf:							/* DAA */
		sagain(c);
		sidle(1);
		if (c->p & SC || c->a > 0x99) {
			c->a = (uint8_t)(c->a + 0x60);
			c->p |= SC;
		}
		if (c->p & SH || (c->a & 15) > 9)
			c->a = (uint8_t)(c->a + 6);
		snz(c, c->a);
		return;
	case 0xbe:							/* DAS */
		sagain(c);
		sidle(1);
		if (!(c->p & SC) || c->a > 0x99) {
			c->a = (uint8_t)(c->a - 0x60);
			c->p &= (uint8_t)~SC;
		}
		if (!(c->p & SH) || (c->a & 15) > 9)
			c->a = (uint8_t)(c->a - 6);
		snz(c, c->a);
		return;
	default:							/* SLEEP STOP: nothing here ever wakes it */
		sagain(c);
		sidle(1);
		c->stopped = 1;
		return;
	}
}
#endif
