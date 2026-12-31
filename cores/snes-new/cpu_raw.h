/* SPDX-License-Identifier: MIT
 *
 * cpu_raw.h: the registers of a 65816 as the assembly (cpu_mips.py) wants them, and back, and the shortest loops that wait.
 *
 * For each 65816 that the assembly runs, the one of the console and one in a cartridge: its block of registers (struct
 * cpu_mips) and its map of the memory.  The rest of such a block is set by its owner: callbacks, time, near, stop.
 * No source of an emulator was read for it.
 */
#ifndef CPU_RAW_H
#define CPU_RAW_H
#include "snes.h"
#include "cpu_mips_regs.h"	/* struct cpu_mips, made by cpu_mips.py */

#define RAW static inline __attribute__((always_inline))
/* A map has 2048 pages of 8 KiB to read and 2048 to write: place | CODE | clocks, or 0: ask C. */
enum {
	CODE = 16		/* a program can run on to the end of this half of the bank */
};

RAW uint8_t raw_flags(const struct cpu_mips *st)
{
	return (uint8_t)((st->t >> CPU_STRIDE & 3) << 4 | st->ifl | st->cf | st->nz >> 31 << 7 | st->vf >> 31 << 6 | (!st->nz || st->nz & 1) << 1);
}
RAW void raw_get(const struct cpu_mips *st, ref_t *c)
{
	c->p = raw_flags(st);
	c->a = (uint16_t)(c->p & FM ? st->a | st->b : st->a);
	c->x = (uint16_t)st->x;
	c->y = (uint16_t)st->y;
	c->s = (uint16_t)st->sp;
	c->d = (uint16_t)st->d;
	c->db = (uint8_t)(st->db >> 16);
	c->pb = (uint8_t)st->pb;
	c->pc = (uint16_t)(st->pc - st->pcb);
}
RAW void raw_speed(struct cpu_mips *st, uint32_t clocks)		/* of the memory that the program is in */
{
	st->spd = clocks;
	st->c2 = 2 * clocks;			/* 2 bytes, 3 bytes, a byte and an idle cycle */
	st->c3 = 3 * clocks;
	st->ci = clocks + 6;
	st->cd = st->c2 + st->pen + 8;		/* 2 bytes and 8 or 16 bits of the direct page */
	st->cw = st->cd + 8;
}
/* map: also for st->mr; low: where the first 8 KiB of bank 0 lie, tables: see cpu_tables() */
RAW void raw_put(struct cpu_mips *st, const ref_t *c, const uint32_t *map, uint32_t low, uint32_t tables)
{
	uint32_t e = map[((uint32_t)c->pb << 16 | c->pc) >> 13];

	st->pc = (e & ~8191u) | (c->pc & 8191);
	st->pcb = st->pc - c->pc;
	st->jb = c->pc & 0x8000 ? st->pcb : 0;
	st->pb = c->pb;
	st->a = c->p & FM ? c->a & 0xff : c->a;
	st->b = c->a & 0xff00;
	st->x = c->x;
	st->y = c->y;
	st->sp = low + c->s;
	st->d = c->d;
	st->dp = low + c->d;
	st->db = (uint32_t)c->db << 16;
	st->nz = (c->p & FN ? 1u << 31 : 0) | (c->p & FZ ? 1 : 2);
	st->vf = c->p & FV ? 1u << 31 : 0;
	st->cf = c->p & FC;
	st->ifl = c->p & FI;
	st->pen = c->d & 0xff ? 6 : 0;
	raw_speed(st, e & 15);
	st->mr = (uint32_t)(uintptr_t)map;
	st->t = tables + (((c->p >> 4 & 3) | (c->d >= CPU_SLOW_D ? 4u : 0)) << CPU_STRIDE);
}

/* The shortest loops that wait: LDA LDX LDY CMP CPX CPY BIT of a place; perhaps AND CMP BIT with a number behind LDA; and a
 * branch back to it.  op is its first instruction, which found v at a place where a byte takes so many clocks.  If the
 * registers are as such a round leaves them, all rounds are the same as long as v stays: gives the clocks of one, else 0 */
RAW unsigned raw_round(const struct cpu_mips *st, const uint8_t *op, uint32_t v, unsigned clocks)
{
	unsigned o = op[0], length, on_a = o & 1 || (o & 0xf7) == 0x24, wide = !((st->t >> CPU_STRIDE) & (on_a ? 2 : 1));
	unsigned top = wide ? 15 : 7, flags = (st->nz >> 31) << 1 | (!st->nz || st->nz & 1);
	uint32_t is = flags | st->cf << 2, r;

	switch (o) {
	case 0xa5: case 0xc5: case 0x24: case 0xa6: case 0xa4: case 0xe4: case 0xc4: length = 2; break;
	case 0xad: case 0xcd: case 0x2c: case 0xae: case 0xac: case 0xec: case 0xcc: length = 3; break;
	case 0xaf: case 0xcf: length = 4; break;
	default: return 0;
	}
	clocks = (clocks << wide) + (length == 2 ? st->pen : 0) + 6;
	r = on_a ? st->a : (o & 0xf) == 6 || (o & 0xf) == 0xe || o == 0xe4 || o == 0xec ? st->x : st->y;
	if ((o & 0xf7) == 0x24) {			/* BIT */
		if ((v >> top & 1) != st->nz >> 31 || (v >> (top - 1) & 1) != st->vf >> 31 || (!(v & r)) != (flags & 1))
			return 0;
	} else if (o >= 0xc0) {				/* a comparison */
		uint32_t d = r - v;

		if (((d >> top & 1) << 1 | !(d & (wide ? 0xffff : 0xff)) | (r >= v) << 2) != is)
			return 0;
	} else if (on_a && (op[length] == 0x29 || op[length] == 0xc9 || op[length] == 0x89)) {
		uint32_t n = op[length + 1] | (wide ? (uint32_t)op[length + 2] << 8 : 0), d = v - n, m = v & n;

		if (op[length] == 0xc9 ? r != v || ((d >> top & 1) << 1 | !d | (v >= n) << 2) != is :
		    op[length] == 0x29 ? r != m || ((m >> top & 1) << 1 | !m) != flags : r != v || ((v >> top & 1) << 1 | !m) != flags)
			return 0;
		length += 2 + wide;
	} else if (r != v || ((v >> top & 1) << 1 | !v) != flags)
		return 0;
	o = op[length];
	if (op[length + 1] != 254 - length || (o & 0x1f) != 0x10 ||
	    (o >> 6 == 0 ? st->nz >> 31 : o >> 6 == 1 ? st->vf >> 31 : o >> 6 == 2 ? st->cf : flags & 1) != (o >> 5 & 1))
		return 0;
	return clocks + (length + 2) * st->spd;
}
/* Such a loop on a place in memory.  Nobody can write there before something happens, so all rounds until then are over at
 * once: their clocks are taken from st->cy. */
RAW void raw_spin(struct cpu_mips *st, const uint32_t *map)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)st->pc;
	unsigned o = op[0], length, wide, clocks;
	uint32_t v, e, a;

	if (((o & 0x1f) == 0x10 || o == 0x80) && op[1] >= 0xf7 && op[1] <= 0xfc) {	/* it is at the branch */
		op += (int)op[1] - 254;
		o = op[0];
	}
	if ((o & 0x1c) != 0x04 && (o & 0x1c) != 0x0c)
		return;
	length = (o & 0x1c) == 0x04 ? 2 : (o & 0x1f) == 0x0f ? 4 : 3;
	wide = !((st->t >> CPU_STRIDE) & (o & 1 || (o & 0xf7) == 0x24 ? 2 : 1));
	a = length == 2 ? st->d + op[1] : op[1] | (uint32_t)op[2] << 8 | (length == 3 ? st->db : (uint32_t)op[3] << 16);
	e = map[a >> 13 & 2047];
	if (!e || (a & 0x1fff) == 0x1fff)
		return;
	v = *(const uint8_t *)(uintptr_t)((e & ~8191u) + (a & 0x1fff));
	if (wide)
		v |= (uint32_t)*(const uint8_t *)(uintptr_t)((e & ~8191u) + (a & 0x1fff) + 1) << 8;
	clocks = raw_round(st, op, v, e & 15);
	if (clocks && (int32_t)st->cy > (int32_t)clocks)
		st->cy -= (uint32_t)((int32_t)st->cy - (int32_t)st->cy % (int32_t)clocks);
}
/* where the assembly has its tables, and behind them its code at the distance cpu_mips_run - cpu_mips_tables */
uint32_t cpu_tables(void);
#endif
