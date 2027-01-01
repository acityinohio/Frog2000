/* SPDX-License-Identifier: MIT
 *
 * machine.c: the Genesis around its processors: who is reached at which address, the bus and the reset of the Z80,
 * whose turn it is, power on and the reset button.
 *
 * Written from: facts/machine.md (Sega's manuals and bulletins, Plutiedev, Kabuto's hardware notes, posts on
 * SpritesMind) and the heads of m68k.h and z80.h.  The numbers in brackets are the numbers of the facts.
 * No source of an emulator was read for it.
 *
 * Time.  An access takes 4 clocks of the 68000, or 3 or 4 of the Z80; they are counted first, and the access happens at
 * their end.  If a chip lets the 68000 wait, or does DMA, it moves md.clock on itself.
 *
 * Who runs when.  The 68000 leads by an instruction at a time.  Behind each one the picture chip is brought up to
 * it.  The Z80 is brought up before the 68000 reads something that the Z80 can change or exchanges pieces of the
 * cartridge, and when the picture is over (md.h).  What the 68000 writes to its side waits in a list until then:
 * z80_later().  It ends the instruction that it has begun, so it can be a few clocks ahead of the 68000 afterwards.
 * While its window shows anything else than plain program, it comes up at the start of each line, too: near_window();
 * and once it has reached anything else there, nothing waits any more: md.z80_near.
 * With CPU_ASM the 68000 leads by as many instructions as nobody has to look at (cpu_mips.h), and all comes out the
 * same.
 *
 * What the descriptions leave open, and how it is done here:
 * - The bus of the Z80 is granted at once (4.15: 0 or 1 instructions later), and between two instructions (4.21).  It
 *   is granted in reset, too, and its memory can be reached then: 4.6 says so and 4.16 the contrary, but a game that
 *   would notice does not run on a console.
 * - While the Z80 is in reset, writes to the FM chip arrive (O2).
 * - Addresses that nobody answers: a console may stand for ever (2.7, 2.8).  Here a read gives the open bus, a write
 *   does nothing, and time goes on.  So does reading the PSG.
 * - The open bus is the word that the 68000 fetched last (2.12), md.cpu.next[1].  A DMA from such an address gets FFFF.
 * - A100xx: the byte of a register is on both halves of the word (O11, from general knowledge, needs a source).  A10020
 *   and up are A10000 again (2.9).  A111xx and A112xx are the same register 128 times.
 * - The Z80's side repeats: its memory at 2000, the FM chip every 4 bytes, the bank register up to 60FF (O6, from
 *   general knowledge, needs a source).  The 68000 reaches the same up to 7EFF; behind that it reads FF and writes
 *   nothing.  From A08000 on all this comes again (3.23).
 * - The window of the Z80 reaches the cartridge, the work memory for writing, and the picture chip with the PSG.
 *   Elsewhere it reads FF and writes nothing.  Its ports have no device.
 * - 3.16: for each access of the Z80 to the bus of the 68000 the Z80 pays 3.3 of its clocks and the 68000 11 of its
 *   own, always the average.  The 68000 has run already when the Z80 is brought up, so it pays in the next picture, in
 *   each line the same part of it (md.stolen).  On a console the time goes at each access; a driver that plays samples
 *   does about as many of them in each picture.
 * - While the 68000 waits at the picture chip without a DMA, the Z80 could not use the other bus either (3.17).  It
 *   does.
 * - 1.9: the 68000 loses 8 clocks at the start of each line, all in one piece, instead of 2 in every 128 and what the
 *   work memory costs.  Not in a line that began while a DMA had the bus.
 * - No waits on the Z80's side and at the FM chip (O17); 4 clocks for the acknowledge of an interrupt.
 * - The RESET instruction reaches nobody.  The button gives the Z80's bus back and leaves its bank register (O20).
 * - A11000 and the TMSS at A14000 and A14101 take writes, and nothing happens (2.14, O21).
 * - Z80 and DMA at the same moment spoil nothing (3.20).
 */
#include <stddef.h>
#include <string.h>
#include "md.h"

enum {
	LOST = 8 * MCLK_68K,		/* what the 68000 loses in a line (1.9) */
	DETOUR = 50,			/* 3.3 clocks of the Z80, for the way over the other bus (3.16) */
	STOLEN = 11 * MCLK_68K,		/* and what the 68000 loses by it */
	DMAS = 32,			/* see bus_taken() */
	SECOND = 0x4000000		/* a bit more than one, of the master clock */
};

md_t md;
uint8_t md_fine;
void (*md_trace)(void);
void (*md_trace_z80)(void);

/* ---------------------------------------------------------------- what both processors reach */

/* the Z80's side below 7F00 (behind that nothing); now is the clock of the one that asks */
static uint8_t side_read(unsigned a, uint32_t now)
{
	if (a < 0x4000)
		return md.zram[a & 0x1fff];
	if (a < 0x6000)
		return sound_fm_read(a & 3, now);
	return 0xff;
}
static void side_write(unsigned a, uint8_t v, uint32_t now)
{
	if (a < 0x4000) {
		md.zram[a & 0x1fff] = v;
	} else if (a < 0x6000) {
		sound_fm(a & 3, v, now);
	} else if (a < 0x6100) {		/* nine writes, A15 first (3.2) */
		md.z80_bank = (uint16_t)(md.z80_bank >> 1 | (v & 1) << 8);
	}
}

/* C00000-DFFFFF, every 32 bytes: the picture chip, and with bit 4 and without bit 3 the PSG in it (2.8).  lanes: 1
 * lower byte, 2 upper, 3 both.  The picture chip is where the 68000 is, also when the Z80 asks */
static uint16_t picture_read(unsigned a)
{
	vdp_to(md.clock);
	return (a & 0x18) == 0x10 ? md.open_bus : vdp_read(a & 0x1e);
}
static void picture_write(unsigned a, uint16_t v, unsigned lanes, uint32_t now)
{
	if ((a & 0x18) != 0x10) {
		vdp_to(md.clock);
		vdp_write(a & 0x1e, v);
	} else if (lanes & 1) {
		sound_psg((uint8_t)v, now);
	}
}

/* ---------------------------------------------------------------- the Z80 */

/* When DMA has the bus of the 68000, since the Z80 was brought up last.  Not in a state: see dma_left() */
static struct { uint32_t from, to; } dma[DMAS];
static unsigned dmas;
static void dma_over(void);

void bus_taken(uint32_t from, uint32_t to)
{
	if (dmas == DMAS) {
		z80_to(from);
		dma_over();
	}
	dmas -= dmas == DMAS;			/* the Z80 itself asked for it, and cannot be brought up */
	dma[dmas].from = from;
	dma[dmas++].to = to;
	md.bus_end = to;
}

/* the time of an access.  From 7F00 on it goes over the bus of the 68000 (3.16, 3.17, 3.19) */
static void z80_takes(uint16_t a, unsigned clocks)
{
	if (a >= 0x7f00) {
		for (unsigned i = 0; i < dmas; i++)
			if (md_past(md.z80_clock, dma[i].from) && !md_past(md.z80_clock, dma[i].to))
				md.z80_clock = dma[i].to;
		md.z80_clock += DETOUR;
		md.detours++;
	}
	md.z80_clock += clocks * MCLK_Z80;
}
/* where an address from 7F00 on is for the 68000 (3.1) */
static uint32_t z80_window(uint16_t a)
{
	if (a >= 0x8000)
		return (uint32_t)md.z80_bank << 15 | (a & 0x7fff);
	return a < 0x7f20 ? 0xc00000u | (a & 0x1f) : 0xb00000;	/* nobody */
}
static uint8_t z80_read(uint16_t a, unsigned clocks)
{
	uint32_t at, before = md.clock;
	uint16_t v = 0xffff;			/* also for the work memory (3.18) */

	z80_takes(a, clocks);
	if (a < 0x7f00)
		return side_read(a, md.z80_clock);
	at = z80_window(a);
	md.open_bus = 0xffff;
	if (at < 0xa00000) {
		md.z80_near |= at >= cart.plain;
		v = cart_read(at & ~1u);
	} else if (at >= 0xc00000 && at < 0xe00000) {
		md.z80_near = 1;
		v = picture_read(at & 0x1f);
		md.z80_clock += md.clock - before;	/* the picture chip lets both wait */
	}
	return (uint8_t)(at & 1 ? v : v >> 8);
}
static void z80_write(uint16_t a, uint8_t v)
{
	uint32_t at, before = md.clock;
	uint16_t both = (uint16_t)(v * 0x101);
	unsigned lanes;

	z80_takes(a, 3);
	if (a < 0x7f00) {
		side_write(a, v, md.z80_clock);
		return;
	}
	at = z80_window(a);
	lanes = at & 1 ? 1 : 2;
	md.z80_near |= (at & 0xe00019) != 0xc00011;	/* the PSG */
	if (at < 0xa00000) {
		cart_write(at & ~1u, both, lanes);
	} else if (at >= 0xe00000) {
		((uint8_t *)md.ram)[(at & 0xffff) ^ 1] = v;
	} else if (at >= 0xc00000) {
		picture_write(at & 0x1f, both, lanes, md.z80_clock);
		md.z80_clock += md.clock - before;
	}
}
/* the interrupt line at the clock of the Z80, which may be a line behind the picture chip (4.12, 4.22) */
static int z80_asked(void)
{
	return md.z80_int && !md_past(md.z80_clock, md.z80_int_end) &&
	       md_past(md.z80_clock, md.z80_int_end - MCLK_LINE);
}

#define BUS_M1(a) z80_read(a, 4)
#define BUS_R(a) z80_read(a, 3)
#define BUS_W(a, v) z80_write(a, v)
#define BUS_IN(a) ((void)(a), md.z80_clock += 4 * MCLK_Z80, (uint8_t)0xff)
#define BUS_OUT(a, v) ((void)(a), (void)(v), md.z80_clock += 4 * MCLK_Z80)
#define BUS_IDLE(n) (md.z80_clock += (uint32_t)(n) * MCLK_Z80)
#define BUS_INT() z80_asked()
#include "z80.h"

#ifdef Z80_ASM
#include "z80_mips.h"			/* z80_run() in assembly */
#else
static void z80_tell(void) {}
static void z80_run(uint32_t clock)
{
	while (!md_past(md.z80_clock, clock)) {
		if (md_trace_z80)
			md_trace_z80();
		z80_step(&md.z80);
	}
}
#endif

/* is the Z80 behind the last DMA?  Then it needs to know nothing of them */
static __attribute__((noinline)) void dma_over(void)
{
	if (dmas && md_past(md.z80_clock, dma[dmas - 1].to))
		dmas = 0;
	z80_tell();
}
/* Between two pictures only one can be left that the Z80 is not behind: one that it has begun itself when it was brought
 * up at the end of the picture.  It waits until its end, which is in md, so behind a loaded state it is the same */
static __attribute__((noinline)) void dma_left(void)
{
	dmas = !md_past(md.z80_clock, md.bus_end);
	dma[0].from = md.z80_clock;
	dma[0].to = md.bus_end;
	z80_tell();
}

/* What the 68000 writes to the side of the Z80 waits here with its clock, so that the Z80 does not have to be brought
 * up for each write.  z80_to() does it at its time.  When a state is taken the list is empty */
enum { LATER = 64, LATER_BUS = 0x8000, LATER_RESET, LATER_PSG };	/* below LATER_BUS: an address of the Z80 */
typedef struct {
	uint32_t clock;
	uint16_t to;
	uint8_t v;
	uint8_t held;			/* before it: 1: the 68000 has the bus, 2: the Z80 is held in reset */
} later_t;
static struct {
	unsigned n;
	unsigned inside;		/* z80_to() runs.  A write of the Z80 to the picture chip may come back there */
	later_t at[LATER + 1];
} later;

static __attribute__((noinline)) void z80_now(const later_t *w)
{
	if (w->to < LATER_BUS) {
		side_write(w->to, w->v, w->clock);
	} else if (w->to == LATER_PSG) {
		sound_psg(w->v, w->clock);
	} else if (w->v && !(w->held & 2)) {	/* the reset (4.7, 4.8) */
		z80_reset(&md.z80);
		sound_fm_reset(w->clock);
	}
}
static void z80_wait(later_t *w, unsigned to, uint8_t v, uint32_t clock)
{
	w->clock = clock;
	w->to = (uint16_t)to;
	w->v = v;
	w->held = (uint8_t)(md.z80_bus | md.z80_reset << 1);
}
/* the Z80 up to a clock */
void z80_to(uint32_t clock)
{
	later_t *w = later.at, *end = w + later.n;

	if (later.inside)
		return;
	if (__builtin_expect(dmas != 0, 0))
		dma_over();
	later.inside = 1;
	z80_wait(end, LATER_BUS, 0, clock);	/* where the list ends nothing is to do */
	for (;; w++) {
		if (!md_past(md.z80_clock, w->clock)) {
			if (w->held)		/* only the clock goes on */
				md.z80_clock = w->clock;
			else
				z80_run(w->clock);
		}
		if (w == end)
			break;
		if (w->to != LATER_BUS)
			z80_now(w);
	}
	later.n = later.inside = 0;
	md.z80.lastq = 0;			/* each step begins with a new one, or with 0 behind a prefix */
	if (md.z80_int && md_past(md.z80_clock, md.z80_int_end))
		md.z80_int = 0;
}
/* The Z80 up to the 68000.  The picture chip first: its interrupt has to be there when the Z80 comes to that clock */
static void z80_up(void)
{
	vdp_to(md.clock);
	z80_to(md.clock);
}
/* before md.z80_bus and md.z80_reset change */
static void z80_later(unsigned to, uint8_t v)
{
	z80_wait(&later.at[later.n++], to, v, md.clock);
	if (later.n == LATER || md.z80_near)
		z80_up();
}
/* A program for the Z80 comes byte by byte, up to 8 KB of it at once.  The Z80 stands while the 68000 has the bus: once
 * nothing waits any more, a byte for its memory need not wait either */
static inline __attribute__((always_inline)) int z80_open(uint32_t a)
{
	return (a & 0xffc000) == 0xa00000 && md.z80_bus && !later.n;
}
/* does the window show something that the 68000 can change, or that can change something for it? */
static int near_window(void)
{
	uint32_t a = (uint32_t)md.z80_bank << 15, hole;

	return a >= cart.plain && (!cart_piece(a, &hole) || hole >> 15 == a >> 15);
}

/* ---------------------------------------------------------------- the 68000 */

#ifdef CPU_ASM
/* cpu_mips.h: what a chip gave to an instruction that has to be done again, how long it took, and n: so many of the
 * words that it had have to be told once more */
static struct { uint32_t at, wait[2]; uint16_t v[2]; unsigned had, n; } told;
#endif
/* the registers between the memories.  a is odd for a byte at an odd address; the word around it is returned */
static uint16_t chips_read(uint32_t a)
{
	uint16_t open = md.open_bus;

#ifdef CPU_ASM
	if (told.n) {
		md.clock += told.wait[told.had - told.n];
		return told.v[told.had - told.n--];
	}
#endif
	if (a >= 0xc00000)
		return picture_read(a & 0x1f);
	if (a < 0xa10000) {			/* a word is the byte of the even address twice (3.14) */
		if (!md.z80_bus)
			return open;
		if (later.n)			/* else it stands since it was brought up last */
			z80_up();
		return (uint16_t)(side_read(a & 0x7fff, md.clock) * 0x101);
	}
	switch (a >> 8) {
	case 0xa100: return (uint16_t)(pads_read(a >> 1 & 15) * 0x101);
	case 0xa111: return (uint16_t)((open & ~0x100) | (md.z80_bus ? 0 : 0x100));	/* 4.1, 4.17 */
	case 0xa112: return (uint16_t)((open & ~0x100) | (md.z80_reset ? 0 : 0x100));	/* 4.18 */
	default: return open;
	}
}
/* v has a byte on both halves (2.5) */
static void chips_write(uint32_t a, uint16_t v, unsigned lanes)
{
	if (a >= 0xc00000) {
		if ((a & 0x18) != 0x10)
			picture_write(a & 0x1f, v, lanes, md.clock);
		else if (lanes & 1)		/* the Z80 can have something to say to the PSG before */
			z80_later(LATER_PSG, (uint8_t)v);
		return;
	}
	if (a < 0xa10000) {			/* of a word only the upper byte arrives (3.13) */
		if (z80_open(a))
			md.zram[a & 0x1fff] = (uint8_t)(v >> 8);
		else if (md.z80_bus)
			z80_later(a & 0x7fff, (uint8_t)(v >> 8));
		return;
	}
	switch (a >> 8) {
	case 0xa100:				/* 6.1 */
		if (lanes & 1)
			pads_write(a >> 1 & 15, (uint8_t)v);
		break;
	case 0xa111:				/* 4.19 */
		if (lanes & 2) {
			z80_later(LATER_BUS, v >> 8 & 1);
			md.z80_bus = v >> 8 & 1;
		}
		break;
	case 0xa112:
		if (lanes & 2) {
			z80_later(LATER_RESET, !(v & 0x100));
			md.z80_reset = !(v & 0x100);
		}
		break;
	case 0xa130:				/* the Z80 may still have to read what was there */
		z80_up();
		cart_port(lanes == 3 ? a | 1 : a, (uint8_t)v);
		break;
	}
}

static uint16_t cpu_read(uint32_t a, int fc)
{
	(void)fc;
	md.clock += 4 * MCLK_68K;
	md.open_bus = md.cpu.next[1];		/* 2.12 */
	if (a < 0xa00000)
		return cart_read(a & ~1u);
	return a < 0xe00000 ? chips_read(a) : md.ram[(a & 0xffff) >> 1];
}
static uint8_t cpu_read8(uint32_t a, int fc)
{
	uint16_t v = cpu_read(a, fc);

	return (uint8_t)(a & 1 ? v : v >> 8);
}
static void cpu_write(uint32_t a, uint16_t v, unsigned lanes, int fc)
{
	static const uint16_t bits[4] = { 0, 0x00ff, 0xff00, 0xffff };
	uint16_t *p;

	(void)fc;
	md.clock += 4 * MCLK_68K;
	if (a < 0xa00000) {
		cart_write(a & ~1u, v, lanes);
	} else if (a < 0xe00000) {
		chips_write(a, v, lanes);
	} else {
		p = &md.ram[(a & 0xffff) >> 1];
		*p = (uint16_t)((*p & ~bits[lanes]) | (v & bits[lanes]));
	}
}
static void cpu_write8(uint32_t a, uint8_t v, int fc)
{
	cpu_write(a, (uint16_t)(v * 0x101), a & 1 ? 1 : 2, fc);
}
/* The picture chip hears only that an interrupt is taken, and forgets the highest one that it asks for at this moment.
 * That is another one than the 68000 takes if it came since the 68000 decided (12.2, 12.7). */
static int cpu_takes(int level)
{
	vdp_to(md.clock);
	vdp_taken(vdp_level());
	return 24 + level;
}

#undef BUS_IDLE
#undef BUS_ACK
#define BUS_R16(a, fc) cpu_read(a, fc)
#define BUS_R8(a, fc) cpu_read8(a, fc)
#define BUS_W16(a, v, fc) cpu_write(a, v, 3, fc)
#define BUS_W8(a, v, fc) cpu_write8(a, v, fc)
#define BUS_TAS_W(a, v, fc) ((void)(a), (void)(v), (void)(fc), md.clock += 4 * MCLK_68K)	/* 2.13 */
#define BUS_IDLE(n) (md.clock += (uint32_t)(n) * MCLK_68K)
#define BUS_LEVEL() ((int)vdp_level())
#define BUS_ACK(level) cpu_takes(level)
#include "m68k.h"

/* the picture chip up to the end of an instruction, and what a line that has begun means for the processors */
static void genesis_lines(uint32_t *line_at)
{
	vdp_to(md.clock);
	if (md.vdp.line_at == *line_at)
		return;
	*line_at = md.vdp.line_at;
	if (md_past(*line_at, md.bus_end)) {	/* no DMA had the bus then */
		md.clock += LOST + md.stolen;
		vdp_to(md.clock);
	}
	if (near_window())
		z80_to(md.clock);
}
#ifdef CPU_ASM
#include "cpu_mips.h"
#endif

/* ---------------------------------------------------------------- the machine */

uint16_t md_word(uint32_t a)
{
	md.open_bus = 0xffff;
	if (a < 0xa00000)
		return cart_read(a & ~1u);
	return a >= 0xe00000 ? md.ram[(a & 0xffff) >> 1] : 0xffff;
}

void genesis_power(void)
{
	memset(&md, 0, offsetof(md_t, sram));	/* the battery memory is the cartridge's own */
	md.z80_reset = 1;			/* 4.6 */
	dmas = later.n = 0;
	z80_reset(&md.z80);
	cart_power();
	vdp_power();
	sound_power();
	pads_power();
	m68k_reset(&md.cpu);
#ifdef CPU_ASM
	cpu_mips.regs = 0;			/* cpu_begin() has to begin anew */
#endif
}
/* the button resets both processors and the FM chip, and nothing else (11.4, 11.5, 11.8, 6.20) */
void genesis_reset(void)
{
	z80_to(md.clock);
	md.z80_bus = 0;
	md.z80_reset = 1;
	z80_reset(&md.z80);
	sound_fm_reset(md.clock);
	m68k_reset(&md.cpu);
}
/* An instruction of the 68000, or as many as nobody has to look at, and what comes behind.  *line_at: the start of the
 * last line for that this was done */
static void genesis_turn(uint32_t *line_at)
{
	if (md_trace)
		md_trace();
#ifdef CPU_ASM
	if (!md_trace && !md_fine) {
		if (!cpu_go(line_at))
			genesis_lines(line_at);
		return;
	}
#endif
	m68k_step(&md.cpu);
	genesis_lines(line_at);
	if (md_fine)
		z80_to(md.clock);
}
void genesis_frame(void)
{
	uint32_t line_at = md.vdp.line_at, lines;

	if (md_past(md.z80_clock, md.bus_end))	/* md.h: a clock that has passed must not get too old */
		md.bus_end = md.z80_clock;
	pads_frame();
#ifdef CPU_ASM
	cpu_begin();
#endif
	do
		genesis_turn(&line_at);
	while (!md.vdp.frame_done);
	z80_to(md.clock);
	md.vdp.frame_done = 0;			/* now: the Z80 can have done DMA for longer than another picture */
	if (dmas)
		dma_left();
	sound_to(md.clock);
	PICTURE(painter_finish());
	/* what the Z80 took from the 68000 (3.16), a part for each line of the next picture */
	lines = cart.pal ? 313 : 262;
	md.stolen = (uint16_t)((md.detours * STOLEN + lines / 2) / lines);
	md.detours = 0;
	/* what nobody asks for again: each instruction begins with new ones */
	md.open_bus = md.cpu.ir = md.cpu.level = 0;
}

void md_power(void) { cart.machine == GENESIS ? genesis_power() : sms_power(); }
void md_reset(void) { cart.machine == GENESIS ? genesis_reset() : sms_reset(); }
void md_frame(void) { cart.machine == GENESIS ? genesis_frame() : sms_frame(); }

/* ---------------------------------------------------------------- states */

/* is clock a within a second of clock b? */
static int near(uint32_t a, uint32_t b) { return a - b + SECOND < 2u * SECOND; }

/* n bytes of a state.  It may lie anywhere, and the whole of it is too large for the stack */
static __attribute__((noinline)) uint32_t of_state(const uint8_t *from, size_t n)
{
	uint32_t v = 0;

	memcpy(&v, from, n);			/* the lower bytes come first */
	return v;
}

/* May these bytes be copied to md?  Whatever is an index into memory or a table, and does not get its bounds where it
 * is used, is looked at here, and the clocks that somebody would run up to for minutes.  The bytes may lie at any
 * address and end where md.sram begins. */
int md_fits(const void *state)
{
#define HAS(field) of_state((const uint8_t *)state + offsetof(md_t, field), sizeof(md.field))
	const uint32_t clock = HAS(clock), sound_clock = HAS(sound_clock);

	if (HAS(z80_bank) > 0x1ff)		/* more than 24 bits of address */
		return 0;
	if (HAS(vdp.line) >= 313 || HAS(vdp.lines) > LINES_MOST || HAS(vdp.fifo_at) > 3 || HAS(vdp.fifo_n) > 4)
		return 0;
	if (HAS(psg.chosen) > 7)
		return 0;
	for (unsigned i = 0; i < 4; i++)
		if (HAS(psg.volume[i]) > 15)
			return 0;
	/* sound.c calculates with them, and could run over.  Both have a sign */
	if (HAS(psg.now) > 0xffff || HAS(psg.steady) + (1u << 28) > 1u << 29)
		return 0;
	/* fm.c: pitch and lfo_step lead into its tables, state to the register with the speed */
	for (unsigned i = 0; i < 6; i++) {
		if (HAS(fm.channel[i].pitch) > 0x3fff)
			return 0;
		for (unsigned k = 0; k < 4; k++)
			if (HAS(fm.channel[i].op[k].state) > FM_RELEASE || HAS(fm.channel[i].op[k].level) > 0x3ff)
				return 0;
	}
	for (unsigned i = 0; i < 3; i++)
		if (HAS(fm.pitch3[i]) > 0x3fff)
			return 0;
	if (HAS(fm.lfo_step) > 127 || HAS(fm.address) > 0x1ff)
		return 0;
	/* sound_fast.c: it divides by the turns of the timers */
	if (HAS(fm.a) > 0x3ff || HAS(fm.b) > 0xff)
		return 0;
	if (cart.machine == GENESIS && !(near(HAS(z80_clock), clock) && near(HAS(bus_end), clock)))
		return 0;
	/* sound.c: the PSG is less than a step ahead of the sound */
	return near(sound_clock, clock) && HAS(psg_clock) - sound_clock < MCLK_PSG && near(HAS(vdp.line_at), clock);
#undef HAS
}

void md_loaded(void)
{
	if (cart.machine == GENESIS) {
		dma_left();
		vdp_loaded();
	} else {
		vdp4_loaded();
	}
}
