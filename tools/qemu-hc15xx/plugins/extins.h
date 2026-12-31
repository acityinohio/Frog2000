/* SPDX-License-Identifier: MIT
 *
 * extins.h: what the SF2000's processor can do wrong right behind an ext or
 * ins, as far as it can be read from the two instructions.  The whole rule is
 * at the top of tools/extins.py, which has the same functions.  For mixup.c,
 * icoh.c and cores/gpsp_multicore/test/gbadrv.c.
 */
#ifndef HC15XX_EXTINS_H
#define HC15XX_EXTINS_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint32_t value;		/* registers that it calculates with, stores or jumps by: they can go wrong */
	uint32_t other;		/* its address, and what an ins puts its bits into: they do not */
	uint32_t keeps;		/* movz, movn, lwl, lwr keep some of it (not measured) */
} extins_regs;

static inline extins_regs extins_reads(uint32_t w)
{
	unsigned op = w >> 26, fn = w & 63;
	uint32_t s = 1u << (w >> 21 & 31), t = 1u << (w >> 16 & 31), d = 1u << (w >> 11 & 31);
	extins_regs r = { 0, 0, 0 };

	if (op == 0) {
		r.value = fn < 4 ? t : fn == 12 || fn == 13 || fn == 15 || fn == 16 || fn == 18 ? 0 :
			  fn == 8 || fn == 9 || fn == 17 || fn == 19 ? s : s | t;
		r.keeps = fn == 10 || fn == 11 ? d : 0;
	} else if (op == 0x1c) {
		r.value = fn == 0x20 || fn == 0x21 ? s : s | t;		/* clz, clo; mul and the like */
	} else if (op == 0x1f) {
		r.value = fn == 0 || fn == 4 ? s : fn == 0x20 ? t : 0;
		r.other = fn == 4 ? t : 0;
	} else if (op == 0x10) {
		r.value = (w >> 21 & 31) == 4 ? t : 0;			/* mtc0 */
	} else if (op == 4 || op == 5 || op == 20 || op == 21) {
		r.value = s | t;
	} else if (op == 1 || op == 6 || op == 7 || op == 22 || op == 23 || (op >= 8 && op < 15)) {
		r.value = s;
	} else if (op >= 0x20) {
		r.value = (op >= 0x28 && op < 0x2f) || op == 0x38 ? t : 0;
		r.other = s;
		r.keeps = op == 0x22 || op == 0x26 ? t : 0;
	}
	return r;
}

/* The register that the instruction behind w can get wrong; 0: none, or w is no ext and no ins. */
static inline unsigned extins_x(uint32_t w)
{
	unsigned t = w >> 16 & 31, x = (w >> 11 & 30) | (t & 1);

	return w >> 26 == 0x1f && ((w & 63) == 0 || (w & 63) == 4) && x != t ? x : 0;
}

/* Does it go wrong in next, if it was written just before w? */
static inline bool extins_hits(uint32_t w, uint32_t next)
{
	unsigned x = extins_x(w);
	extins_regs r = extins_reads(next);

	return x && ((r.value | r.keeps) >> x & 1) && !((r.value | r.other) >> (w >> 16 & 31) & 1);
}

/* The places that can run right behind the ext or ins at pc, if before stands in front of it: one or two; 0: anywhere.
 * Behind a delay slot that is pc + 4 as well: another jump can lead into the slot. */
static inline void extins_behind(uint32_t pc, uint32_t before, uint32_t to[2])
{
	unsigned op = before >> 26, fn = before & 63, rt = before >> 16 & 31;

	to[0] = to[1] = pc + 4;
	if (op == 2 || op == 3)
		to[0] = (pc & 0xf0000000u) | (before & 0x3ffffff) << 2;
	else if ((op == 1 && !(rt & 12)) || (op >= 4 && op < 8) || (op >= 20 && op < 24))
		to[1] = pc + (uint32_t)(int32_t)(int16_t)before * 4;
	else if (op == 0 && (fn == 8 || fn == 9))
		to[0] = to[1] = 0;
}

#endif
