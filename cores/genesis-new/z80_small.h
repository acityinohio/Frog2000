/* SPDX-License-Identifier: MIT
 *
 * z80_small.h: what stands between the Z80 in assembly of the small machines (z80_small.py) and sms.c, which includes
 * it once, behind z80.h and the ports.
 *
 * z80_small_run() is a turn: the Z80 up to the next clock at which it can notice something without asking
 * (vdp4_stop).  The assembly does nearly all of it.  In front of an instruction that it does not know it returns 1, and
 * z80_step() of z80.h does that one.  The functions small_... are the accesses that need the machine.
 *
 * What is in "small" is there for speed only: it is in no state, and the Z80 does the same whatever is in it.  Who
 * changes md from outside does it between two pictures, and each picture begins with a look at what the Z80 sees.
 * No source of an emulator was read for it.
 */
#include "z80_small_regs.h"

enum { PIECES = 64 };				/* of 1 KiB */
static struct small {
#define X(name) uint32_t name;
	SMALL_FIELDS(X)				/* z80_small.py: FAST */
#undef X
	uint32_t log[SMALL_LOGS];
	uint32_t map[PIECES + 2];		/* where the address 0 would lie if all were as in this piece */
	uint32_t code[PIECES];			/* the same if the next two pieces go on behind this one, else 0 */
	/* only for C: what map was made from */
	uint16_t page[6];
	uint8_t mirrored, ram, there;
	uint32_t asked;				/* when the status was read last */
} small __attribute__((aligned(16))) = { .wait = SMALL_WAIT_LEAST };
SMALL_OFFSETS
#ifdef FAST_PICTURE				/* the assembly tells the painter itself when it writes to the video memory */
_Static_assert(offsetof(struct painter4_due, from) == SMALL_FROM && offsetof(struct painter4_due, to) == SMALL_TO &&
	       offsetof(struct painter4_due, part) == SMALL_PART && SEEN == SMALL_SEEN && CHANGED == SMALL_CHANGED,
	       "z80_small.py");
#define small_painter painter4_due
#else
static uint32_t small_painter[SMALL_PART / 4 + 128];	/* nobody */
#endif

int z80_small(uint32_t clock, struct small *);	/* 0: it is there; 1: the next step is for z80_step() */

/* ---------------------------------------------------------------- the memory */

/* Does the Z80 see other pages than map says?  Then map is made anew: 1, or 2 if only z80.h can read them, as their
 * bits are in reverse order */
static __attribute__((noinline)) int small_look(void)
{
	const board_t *b = &md.board;
	const uint8_t ram = (uint8_t)((b->bank[0] & 0x0c) | (b->bank[1] & 0x80));
	int news = 0;

	for (unsigned w = 0; w < 6; w++) {
		const uint8_t *at;
		uint32_t to;			/* in reverse order: nobody reads there, but a fetch can begin */

		if (small.there && small.page[w] == b->page[w] && (w < 4 || small.ram == ram) && small.mirrored == b->mirrored)
			continue;
		news = 1;
		small.page[w] = b->page[w];
		at = cart_sms_window(w);
		to = (uint32_t)(uintptr_t)(at ? at : md.zram) - w * 0x2000;
		for (unsigned k = w * 8; k < w * 8 + 8; k++)
			small.map[k] = to;
	}
	if (!news)
		return 0;
	small.ram = ram;
	small.mirrored = b->mirrored;
	small.there = 1;
	small.map[0] = (uint32_t)(uintptr_t)cart_sms_first();
	for (unsigned k = 48; k < PIECES; k++)
		small.map[k] = (uint32_t)(uintptr_t)md.zram - (k < 56 ? 0xc000 : 0xe000);
	for (unsigned k = 0; k < PIECES; k++)
		small.code[k] = small.map[k] == small.map[k + 1] && small.map[k] == small.map[k + 2] ? small.map[k] : 0;
	return b->mirrored ? 2 : 1;
}

/* A write anywhere; what comes out is as from small_look() */
static inline int lies_still(unsigned a) { return a >= 0xc000 && a < 0xfffc; }
static unsigned small_write(unsigned a, unsigned v)
{
	if (a >= 0xc000)
		md.zram[a & 0x1fff] = (uint8_t)v;
	cart_sms_write((uint16_t)a, (uint8_t)v);
	return lies_still(a) ? 0 : (unsigned)small_look();
}
static unsigned small_write16(unsigned a, unsigned v)
{
	unsigned news = small_write(a, v & 0xff);

	return small_write((a + 1) & 0xffff, v >> 8 & 0xff) | news;
}
static unsigned small_push(unsigned a, unsigned v)	/* the upper byte first */
{
	unsigned news = small_write((a + 1) & 0xffff, v >> 8 & 0xff);

	return small_write(a, v & 0xff) | news;
}

/* ---------------------------------------------------------------- the ports; md.clock is set */

static unsigned small_in(unsigned port)
{
	const uint8_t v = port_read(port & 0xff);

	if ((port & 0xc1) == 0x81) {		/* the status: no interrupt waits any more */
		md.z80_int = 0;
		/* who asks again so soon waits for something */
		small.known = md.clock - small.asked < 100 * MCLK_Z80 ? vdp4_quiet() : md.clock;
		small.asked = md.clock;
	} else if ((port & 0xc1) == 0x40) {
		small.line = md.vdp.line_at + MCLK_LINE;
		small.line_v = v;
	}
	return v;
}
/* 1: the next interrupt comes at another time than before, or now */
static unsigned small_out(unsigned port, unsigned v)
{
	const unsigned command = (port & 0xc1) == 0x81 && md.vdp.half ? v & 0xff : 0;

	port_write(port & 0xff, (uint8_t)v);
	if ((port & 0xc0) == 0x80) {
		small.known = md.clock;
		if (md_past(md.clock, small.draws))
			small.draws = vdp4_draws();
	}
	if (command >> 6 != 2 || (command & 15) > 1)	/* registers 0 and 1 have the switches */
		return 0;
	md.z80_int = (uint8_t)vdp4_interrupt();
	return 1;
}

/* ---------------------------------------------------------------- a turn */

/* HALT: only the clock and R go on until something happens */
static void small_sleep(uint32_t until)
{
	uint32_t n;

	if (!md.z80.halted || md.z80.nmi || md.z80.prefix || md_past(md.clock, until) || (md.z80.iff1 && md.z80_int))
		return;
	n = (until - md.clock + 4 * MCLK_Z80 - 1) / (4 * MCLK_Z80);
	md.clock += n * 4 * MCLK_Z80;
	md.z80.q = 0;
	md.z80.r = (uint8_t)((md.z80.r & 0x80) | ((md.z80.r + n) & 0x7f));
}
/* what the assembly leaves to z80.h: one instruction */
static __attribute__((noinline)) void small_odd(uint32_t until)
{
	if (md_trace)
		md_trace();
	z80_step(&md.z80);
	if (!md_trace)
		small_sleep(until);
	small_look();
	small.known = md.clock;
}
static void z80_small_begin(void)
{
	static const struct {
		unsigned (*in)(unsigned), (*out)(unsigned, unsigned), (*write)(unsigned, unsigned),
			(*write16)(unsigned, unsigned), (*push)(unsigned, unsigned);
	} f = { small_in, small_out, small_write, small_write16, small_push };

	small.in = (uint32_t)(uintptr_t)f.in;
	small.out = (uint32_t)(uintptr_t)f.out;
	small.write = (uint32_t)(uintptr_t)f.write;
	small.write16 = (uint32_t)(uintptr_t)f.write16;
	small.push = (uint32_t)(uintptr_t)f.push;
	small.memory = (uint32_t)(uintptr_t)md.zram;
	small.due = (uint32_t)(uintptr_t)&small_painter;
	small.known = small.line = small.draws = md.clock;
	small_look();
}
/* behind vdp4_to(md.clock) */
static void z80_small_run(void)
{
	const uint32_t until = vdp4_stop();

	md.z80_int = (uint8_t)vdp4_interrupt();
	if (md_trace || md.board.mirrored || z80_small(until, &small))
		small_odd(until);
}
