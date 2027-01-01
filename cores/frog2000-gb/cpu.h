/* SPDX-License-Identifier: MIT
 *
 * cpu.h: the processor of both machines, an SM83.  The simple version: one access to the bus after the other.
 *
 * Whoever includes it gives four things:
 *   uint8_t rd(uint16_t a)          an M-cycle that reads
 *   void wr(uint16_t a, uint8_t v)  an M-cycle that writes
 *   void idle(void)                 an M-cycle without an access
 *   void cpu_stop(void)             STOP was read, CPU.pc is behind it
 * and CPU, the sm83_t.  test/cpu.c puts a list of accesses there, machine.c the machine.
 *
 * Numbers in brackets are of facts/cpu.md.  No source of an emulator was read for it.
 */
#ifndef CPU_H
#define CPU_H
#include "gb.h"

enum { FZ = 0x80, FN = 0x40, FH = 0x20, FC = 0x10 };

static uint8_t rd(uint16_t a);
static void wr(uint16_t a, uint8_t v);
static void idle(void);
static void cpu_stop(void);

static uint8_t next8(void) { return rd(CPU.pc++); }
static uint16_t next16(void)
{
	const uint8_t low = next8();

	return (uint16_t)(low | next8() << 8);
}
static void push(uint16_t v)
{
	idle();
	wr(--CPU.sp, (uint8_t)(v >> 8));
	wr(--CPU.sp, (uint8_t)v);
}
static uint16_t pop(void)
{
	const uint8_t low = rd(CPU.sp++);

	return (uint16_t)(low | rd(CPU.sp++) << 8);
}

/* the eight operands of an operation byte: B C D E H L (HL) A */
static uint8_t get(unsigned n)
{
	switch (n & 7) {
	case 0: return CPU.b;
	case 1: return CPU.c;
	case 2: return CPU.d;
	case 3: return CPU.e;
	case 4: return CPU.h;
	case 5: return CPU.l;
	case 6: return rd(CPU.hl);
	default: return CPU.a;
	}
}
static void put(unsigned n, uint8_t v)
{
	switch (n & 7) {
	case 0: CPU.b = v; break;
	case 1: CPU.c = v; break;
	case 2: CPU.d = v; break;
	case 3: CPU.e = v; break;
	case 4: CPU.h = v; break;
	case 5: CPU.l = v; break;
	case 6: wr(CPU.hl, v); break;
	default: CPU.a = v; break;
	}
}
static uint16_t *pair(unsigned n)	/* BC DE HL SP */
{
	uint16_t *const p[4] = { &CPU.bc, &CPU.de, &CPU.hl, &CPU.sp };

	return p[n & 3];
}

/* ADD ADC SUB SBC AND XOR OR CP */
static void alu(unsigned what, uint8_t v)
{
	const unsigned a = CPU.a, carry = (what == 1 || what == 3) && CPU.f & FC;
	unsigned r, f = 0;

	switch (what) {
	case 0: case 1:
		r = a + v + carry;
		f = ((a & 15) + (v & 15) + carry > 15 ? FH : 0) | (r > 255 ? FC : 0);
		break;
	case 2: case 3: case 7:
		r = a - v - carry;
		f = FN | ((a & 15) < (v & 15) + carry ? FH : 0) | (a < v + carry ? FC : 0);
		break;
	case 4: r = a & v; f = FH; break;
	case 5: r = a ^ v; break;
	default: r = a | v; break;
	}
	CPU.f = (uint8_t)(f | ((uint8_t)r ? 0 : FZ));
	if (what != 7)
		CPU.a = (uint8_t)r;
}

/* RLC RRC RL RR SLA SRA SWAP SRL */
static uint8_t shift(unsigned what, uint8_t v)
{
	const unsigned carry = CPU.f & FC ? 1 : 0;
	unsigned r, out = what & 1 ? v & 1 : v >> 7;

	switch (what) {
	case 0: r = (unsigned)v << 1 | v >> 7; break;
	case 1: r = v >> 1 | (unsigned)v << 7; break;
	case 2: r = (unsigned)v << 1 | carry; break;
	case 3: r = v >> 1 | carry << 7; break;
	case 4: r = (unsigned)v << 1; break;
	case 5: r = v >> 1 | (v & 0x80); break;
	case 6: r = v >> 4 | (unsigned)v << 4; out = 0; break;
	default: r = v >> 1; break;
	}
	CPU.f = (uint8_t)((out ? FC : 0) | ((uint8_t)r ? 0 : FZ));
	return (uint8_t)r;
}

static uint16_t sp_plus(uint8_t e)	/* ADD SP,e and LD HL,SP+e: the flags are those of the lower bytes */
{
	CPU.f = (uint8_t)(((CPU.sp & 15) + (e & 15) > 15 ? FH : 0) | ((CPU.sp & 255) + e > 255 ? FC : 0));
	return (uint16_t)(CPU.sp + (int8_t)e);
}

static void daa(void)
{
	unsigned add = 0, carry = CPU.f & FC;

	if (CPU.f & FH || (!(CPU.f & FN) && (CPU.a & 15) > 9))
		add = 6;
	if (carry || (!(CPU.f & FN) && CPU.a > 0x99)) {
		add |= 0x60;
		carry = FC;
	}
	CPU.a = (uint8_t)(CPU.f & FN ? CPU.a - add : CPU.a + add);
	CPU.f = (uint8_t)((CPU.f & FN) | carry | (CPU.a ? 0 : FZ));
}

static int when(unsigned op)		/* NZ Z NC C in bits 3 and 4 */
{
	const unsigned set = CPU.f & (op & 0x10 ? FC : FZ) ? 1 : 0;

	return set == (op >> 3 & 1);
}

static void prefixed(void)
{
	const uint8_t op = next8(), v = get(op), bit = (uint8_t)(1u << (op >> 3 & 7));

	switch (op >> 6) {
	case 0: put(op, shift(op >> 3 & 7, v)); break;
	case 1: CPU.f = (uint8_t)((CPU.f & FC) | FH | (v & bit ? 0 : FZ)); break;
	case 2: put(op, v & (uint8_t)~bit); break;
	default: put(op, v | bit); break;
	}
}

/* an instruction whose first byte was read already */
static void cpu_do(uint8_t op)
{
	uint16_t *const p = pair(op >> 4);
	uint16_t a;
	uint8_t v;

	if (op >= 0x40 && op < 0x80 && op != 0x76) {		/* LD r,r */
		put(op >> 3, get(op));
		return;
	}
	if (op >= 0x80 && op < 0xc0) {
		alu(op >> 3 & 7, get(op));
		return;
	}
	switch (op) {
	case 0x00: break;
	case 0x01: case 0x11: case 0x21: case 0x31: *p = next16(); break;
	case 0x02: case 0x12: wr(*p, CPU.a); break;
	case 0x22: wr(CPU.hl++, CPU.a); break;
	case 0x32: wr(CPU.hl--, CPU.a); break;
	case 0x0a: case 0x1a: CPU.a = rd(*p); break;
	case 0x2a: CPU.a = rd(CPU.hl++); break;
	case 0x3a: CPU.a = rd(CPU.hl--); break;
	case 0x03: case 0x13: case 0x23: case 0x33: idle(); ++*p; break;
	case 0x0b: case 0x1b: case 0x2b: case 0x3b: idle(); --*p; break;
	case 0x04: case 0x0c: case 0x14: case 0x1c: case 0x24: case 0x2c: case 0x34: case 0x3c:
		v = get(op >> 3) + 1;
		CPU.f = (uint8_t)((CPU.f & FC) | (v & 15 ? 0 : FH) | (v ? 0 : FZ));
		put(op >> 3, v);
		break;
	case 0x05: case 0x0d: case 0x15: case 0x1d: case 0x25: case 0x2d: case 0x35: case 0x3d:
		v = get(op >> 3) - 1;
		CPU.f = (uint8_t)((CPU.f & FC) | FN | ((v & 15) == 15 ? FH : 0) | (v ? 0 : FZ));
		put(op >> 3, v);
		break;
	case 0x06: case 0x0e: case 0x16: case 0x1e: case 0x26: case 0x2e: case 0x36: case 0x3e:
		put(op >> 3, next8());
		break;
	case 0x07: case 0x0f: case 0x17: case 0x1f:
		CPU.a = shift(op >> 3, CPU.a);
		CPU.f &= FC;
		break;
	case 0x08:
		a = next16();
		wr(a, (uint8_t)CPU.sp);
		wr((uint16_t)(a + 1), (uint8_t)(CPU.sp >> 8));
		break;
	case 0x09: case 0x19: case 0x29: case 0x39: {
		const unsigned hl = CPU.hl, n = *p;

		idle();
		CPU.f = (uint8_t)((CPU.f & FZ) | ((hl & 0xfff) + (n & 0xfff) > 0xfff ? FH : 0) |
			(hl + n > 0xffff ? FC : 0));
		CPU.hl = (uint16_t)(hl + n);
		break;
	}
	case 0x10: cpu_stop(); break;
	case 0x18: case 0x20: case 0x28: case 0x30: case 0x38:
		v = next8();
		if (op == 0x18 || when(op)) {
			idle();
			CPU.pc = (uint16_t)(CPU.pc + (int8_t)v);
		}
		break;
	case 0x27: daa(); break;
	case 0x2f: CPU.a = (uint8_t)~CPU.a; CPU.f |= FN | FH; break;
	case 0x37: CPU.f = (uint8_t)((CPU.f & FZ) | FC); break;
	case 0x3f: CPU.f = (uint8_t)((CPU.f & (FZ | FC)) ^ FC); break;
	case 0x76: CPU.halted = HALT_NEW; break;
	case 0xc0: case 0xc8: case 0xd0: case 0xd8:
		idle();
		if (!when(op))
			break;
		a = pop();
		idle();
		CPU.pc = a;
		break;
	case 0xc9: case 0xd9:
		a = pop();
		idle();
		CPU.pc = a;
		if (op == 0xd9)
			CPU.ime = 1;
		break;
	case 0xc1: case 0xd1: case 0xe1: *p = pop(); break;
	case 0xf1: CPU.af = pop() & 0xfff0; break;
	case 0xc5: case 0xd5: case 0xe5: push(*p); break;
	case 0xf5: push(CPU.af); break;
	case 0xc2: case 0xca: case 0xd2: case 0xda: case 0xc3:
		a = next16();
		if (op == 0xc3 || when(op)) {
			idle();
			CPU.pc = a;
		}
		break;
	case 0xc4: case 0xcc: case 0xd4: case 0xdc: case 0xcd:
		a = next16();
		if (op == 0xcd || when(op)) {
			push(CPU.pc);
			CPU.pc = a;
		}
		break;
	case 0xc6: case 0xce: case 0xd6: case 0xde: case 0xe6: case 0xee: case 0xf6: case 0xfe:
		alu(op >> 3 & 7, next8());
		break;
	case 0xc7: case 0xcf: case 0xd7: case 0xdf: case 0xe7: case 0xef: case 0xf7: case 0xff:
		push(CPU.pc);
		CPU.pc = op & 0x38;
		break;
	case 0xcb: prefixed(); break;
	case 0xe0: wr((uint16_t)(0xff00 | next8()), CPU.a); break;
	case 0xf0: CPU.a = rd((uint16_t)(0xff00 | next8())); break;
	case 0xe2: wr((uint16_t)(0xff00 | CPU.c), CPU.a); break;
	case 0xf2: CPU.a = rd((uint16_t)(0xff00 | CPU.c)); break;
	case 0xea: wr(next16(), CPU.a); break;
	case 0xfa: CPU.a = rd(next16()); break;
	case 0xe8:
		v = next8();
		idle();
		idle();
		CPU.sp = sp_plus(v);
		break;
	case 0xf8:
		v = next8();
		idle();
		CPU.hl = sp_plus(v);
		break;
	case 0xe9: CPU.pc = CPU.hl; break;
	case 0xf9: idle(); CPU.sp = CPU.hl; break;
	case 0xf3: CPU.ime = 0; break;
	case 0xfb: CPU.ei = 1; break;
	default: CPU.halted = HALT_LOCKED; break;		/* D3 DB DD E3 E4 EB EC ED F4 FC FD */
	}
}
#endif
