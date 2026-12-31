/* SPDX-License-Identifier: MIT
 *
 * z80_mips.h: what stands between the Z80 in assembly (z80_mips.py) and machine.c, which includes it once,
 * behind z80.h.
 *
 * z80_run() is what z80_to() asks for: the Z80 up to a clock.  The assembly does nearly all of it.  In front of an
 * instruction that it does not know it returns 1, and z80_step() of z80.h does that one.  The z80_far_ functions are
 * the accesses that need the machine.
 *
 * What is in z80_fast is there for speed only: it is in no state, and the Z80 does the same whatever is in it.
 * No source of an emulator was read for it.
 */
#include "z80_mips_regs.h"

struct {
#define X(name) uint32_t name;
	FAST_FIELDS(X)			/* z80_mips.py: FAST */
#undef X
	uint32_t log[FAST_LOGS];
} z80_fast __attribute__((aligned(16))) = { .wait = FAST_WAIT_LEAST };

int z80_mips(uint32_t clock);		/* 0: it is there; 1: the next step is for z80_step() */

/* The times at which DMA has the bus: the assembly asks only whether it is before all of them or behind.  z80_to()
 * calls it if there are any */
static __attribute__((noinline)) void z80_tell(void)
{
	z80_fast.dma = dmas;
	z80_fast.from = dma[0].from;
	z80_fast.to = dma[0].to;
	for (unsigned i = 1; i < dmas; i++) {
		if (!md_past(dma[i].from, z80_fast.from))
			z80_fast.from = dma[i].from;
		if (md_past(dma[i].to, z80_fast.to))
			z80_fast.to = dma[i].to;
	}
}

/* md.z80_clock is set before, and is where the access ended afterwards */
unsigned z80_far_read(unsigned a), z80_far_read16(unsigned a);
void z80_far_write(unsigned a, unsigned v), z80_far_write16(unsigned a, unsigned v);
void z80_far_push(unsigned a, unsigned v);

unsigned z80_far_read(unsigned a)
{
	uint8_t v = z80_read((uint16_t)a, 3);

	z80_tell();
	return v;
}
unsigned z80_far_read16(unsigned a)
{
	uint16_t v = z_read16((uint16_t)a);

	z80_tell();
	return v;
}
void z80_far_write(unsigned a, unsigned v)
{
	z80_write((uint16_t)a, (uint8_t)v);
	z80_tell();
}
void z80_far_write16(unsigned a, unsigned v)
{
	z80_write((uint16_t)a, (uint8_t)v);
	z80_write((uint16_t)(a + 1), (uint8_t)(v >> 8));
	z80_tell();
}
void z80_far_push(unsigned a, unsigned v)	/* the upper byte first */
{
	z80_write((uint16_t)(a + 1), (uint8_t)(v >> 8));
	z80_write((uint16_t)a, (uint8_t)v);
	z80_tell();
}
/* What md.h says of it.  Some games ask 260 times a picture in assembly, and a sound side that knows all of it can say
 * it at once.  z80_mips.py: STACK has fm_ask_t */
__attribute__((weak)) uint8_t sound_fm_ask(unsigned port, uint32_t now, fm_ask_t *k)
{
	uint8_t v = sound_fm_read(port & 3, now);
	uint32_t until = sound_fm_same(now);

	k->busy = now;
	if (v & 0x80) {
		k->busy = until;
		if (!(port & 4))
			until = sound_fm_same(until);
	}
	k->until = md_past(until, k->most) ? k->most : until;
	k->flags = v & 0x7f;
	return v;
}

/* HALT: only the clock and R go on until the next interrupt.  But it still fetches, and that does something behind
 * the memory */
static void z80_sleep(uint32_t clock)
{
	uint32_t until = clock, n;

	z80_step(&md.z80);			/* takes the interrupt if there is one */
	if (!md.z80.halted || md.z80.nmi || md.z80.prefix || md.z80.pc >= 0x4000)
		return;
	if (md.z80_int && md.z80.iff1 && !md_past(md.z80_clock, md.z80_int_end)) {
		if (md_past(md.z80_clock, md.z80_int_end - MCLK_LINE))
			return;
		if (md_past(until, md.z80_int_end - MCLK_LINE))
			until = md.z80_int_end - MCLK_LINE;
	}
	if (md_past(md.z80_clock, until))
		return;
	n = (until - md.z80_clock + 4 * MCLK_Z80 - 1) / (4 * MCLK_Z80);
	md.z80_clock += n * 4 * MCLK_Z80;
	md.z80.q = 0;
	md.z80.r = (uint8_t)((md.z80.r & 0x80) | ((md.z80.r + n) & 0x7f));
}

/* what the assembly leaves to z80.h.  Is there more to do? */
static __attribute__((noinline)) int z80_odd(uint32_t clock)
{
	if (md_trace_z80)
		md_trace_z80();
	if (md.z80.halted && !md_trace_z80)
		z80_sleep(clock);
	else
		z80_step(&md.z80);
	return !md_past(md.z80_clock, clock);
}
static void z80_run(uint32_t clock)
{
	while ((md_trace_z80 || z80_mips(clock)) && z80_odd(clock))
		;
}
