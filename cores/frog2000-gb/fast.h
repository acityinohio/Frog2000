/* SPDX-License-Identifier: MIT
 *
 * fast.h: what the parts of the fast version ask of each other.  gb.h holds for it, too: the same state, the same
 * pictures, the same sound at the end of each run as in the simple version.
 *
 *   sm83_mips.py   the processor, in assembly: cpu_run()
 *   machine_fast.c everything around it, and the order of things: gb_frame(), registers, timer, DMAs, interrupts
 *   lcd_fast.c     the picture chip without drawing: what it shows when, by formulas instead of dot by dot
 *   painter.c      draws lines, many at once (painter_mips.S: its inner loops)
 *   sound_fast.c   the sound chip: takes the place of sound.c, with the same functions
 *
 * The idea.  The processor runs in assembly until something can happen for it; everything else is behind, and is
 * computed when somebody looks at it or changes it, or when the run is over.
 *
 * Time.  gb.clock is right whenever C code runs: whoever comes out of the assembly sets it first.  Inside, there is one
 * number: how many clocks of the processor (4 in each M-cycle, in both speeds) are left until the dot fast.until.
 *
 *     L = (fast.until - now) << gb.fast
 *
 * In an access to the bus, now is the clock that gb_cycle() would have brought: the end of its M-cycle.  Between two
 * instructions the processor already looks at the M-cycle of the next fetch (facts/cpu.md, 8.7), so there L is less by 4:
 * with n M-cycles an instruction takes 4 * n from L, its access in M-cycle k (the fetch is 1) sees L(before) - 4 * (k - 1),
 * and the processor comes out before an instruction exactly when L <= 0: then something has happened in the M-cycle of
 * its fetch, or before.
 */
#ifndef FAST_H
#define FAST_H
#include <stddef.h>
#include "gb.h"

typedef struct {
	int32_t left;			/* L.  The assembly has it in a register and writes it here for each call */
	uint32_t until;			/* the dot at which the processor has to come out: machine_fast.c */
	int32_t same;			/* fast_read() says something about the byte that it gives: see there */
	uint8_t stopped;		/* cpu_run() came back behind a STOP */
	uint8_t moved;			/* whoever changes a page below sets it to 1: the assembly looks at them behind a call */
	/* Pages of 4 KiB, by the upper four bits of an address: where byte 0 of the address space would lie, so that
	 * page[a >> 12] + a is the place of byte a.  0: no plain memory, ask fast_read(), fast_write().  Page 15 is always
	 * 0; FF80-FFFE is gb.high, always and for everybody, and the assembly knows it itself.
	 * wr: 0, or the same as rd; 0 below 8000.
	 * code: where instructions can be fetched, each 0 or the same as rd, and a multiple of 4096.  A program that gets to
	 * the end of the page without a jump goes on with what lies behind it in our memory.  So this is for pages where that
	 * is the next page, and for those whose end no program gets to.
	 * edge: looked at where code is 0: pages that can run, but their end is another than it seems to be.  A jump into
	 * one costs some 30 instructions of ours more, and nothing is wrong at the end: an instruction that begins in the last
	 * two bytes is left to C.  Any address, also one that is no multiple of 4096.
	 * Both 0: cpu_run() comes back before it, and machine_fast.c does it in C: fast_runs() */
	const uint8_t *rd[16];
	uint8_t *wr[16];
	const uint8_t *code[16];
	const uint8_t *edge[16];
	uint32_t own[8];		/* notes of the assembly about loops that wait, also of their bytes in the ROM.  All 0 when
					 * a game begins or its ROM is another: machine_fast.c.  Nothing else hangs on them */
} fast_t;
extern fast_t fast;
/* sm83_mips.py counts on these places */
_Static_assert(offsetof(fast_t, left) == 0 && offsetof(fast_t, same) == 8 && offsetof(fast_t, stopped) == 12 &&
	       offsetof(fast_t, rd) == 16 && offsetof(fast_t, own) == 16 + 64 * sizeof(void *), "sm83_mips.py");
_Static_assert(offsetof(gb_t, wram) == 0 && offsetof(gb_t, high) == 0xc000 && offsetof(gb_t, cpu) == 0xc1a0 &&
	       offsetof(sm83_t, sp) == 8 && offsetof(sm83_t, pc) == 10 && offsetof(sm83_t, ime) == 12, "sm83_mips.py");

/* does cpu_run() do the instruction at pc? */
static inline int fast_runs(uint16_t pc)
{
	return fast.code[pc >> 12] || (fast.edge[pc >> 12] && (pc & 0xfff) < 0xffe) || (pc >= 0xff80 && pc < 0xfffd);
}

/* ---------------------------------------------------------------- the processor (sm83_mips.py; in C: cpu_run.c)
 *
 * Runs instructions from gb.cpu on, and comes back with everything in gb.cpu and fast.left
 * - before an instruction, when L <= 0 (also at once);
 * - before an instruction that it does not do: fast_runs() (looked up at each jump, call and return, and when it begins);
 * - behind HALT (gb.cpu.halted = HALT_NEW), STOP (pc behind it, fast.stopped = 1), and behind an operation byte that does
 *   not exist (HALT_LOCKED);
 * - behind EI with gb.cpu.ei = 1, if L is over there.
 * When it begins, gb.cpu.halted and gb.cpu.ei are 0.  DI it does itself.
 */
void cpu_run(void);

/* Interrupts are allowed from now on: called at the end of RETI (gb.cpu.ime = 1, ei = 0), or at the end of EI, if the
 * next instruction begins (gb.cpu.ei = 1).  fast.left holds L as the last M-cycle of it sees it.  Makes ime 1 and ei 0,
 * and may change what fast_write() may; but behind EI L has to last for one more instruction: above 4 */
void fast_ime(void);

/* An access that is not plain memory; the address can be any, also one of plain memory.  fast.left holds L as the access
 * sees it; gb.cpu is not right meanwhile (but ime).  They may change fast.left, fast.until and all pages (a new bank,
 * with fast.moved = 1): the assembly reads them again, also code.
 * fast.same: when fast_read() is called it is INT32_MAX, which says nothing.  fast_read() may set it to a number below
 * fast.left: as long as L is there or above, another read of this address gives the same byte, and nobody would notice
 * whether it was done; but not behind a write, or another access that changes fast.left or a page.  Then a loop that only
 * waits for this byte is not gone through again and again.  1 or less: until L is over.  Not if this read itself has
 * changed fast.left, fast.until or a page */
uint8_t fast_read(uint16_t a);
void fast_write(uint16_t a, uint8_t v);

/* ---------------------------------------------------------------- the picture chip (lcd_fast.c)
 *
 * lcd_power(), lcd_read(), lcd_write(), lcd_rgb() and gb_picture as in gb.h, at gb.clock; lcd_read() and lcd_write() bring
 * themselves up to it.  The chip has its own clock, up to which it is done: before lcd_write() of FF40-FF4B that is at most
 * the begin of this M-cycle, gb.clock - gb_dots().
 */
void lcd_to(uint32_t now);		/* gb.iflag, and line and dot of gb.lcd, are as in the simple version at now: any dot */
/* The registers in gb.lcd are always right; what else is there is right after lcd_done(), and not before: the mode comes
 * from lcd_read(0xff41).  (lcd_step(dots) is there, too, for machine.c's cycle(): on from the chip's own clock.)
 * gb_hblank() is called at its dot */

/* These three are asked when lcd_to(gb.clock) was done.  Each says: no earlier than this; it may be too early, never too
 * late.  far away: gb.clock + 0x8000.  They are asked again after each lcd_write() to a register, and after one to
 * FE00-FE9F while lines are shown; not after one to 8000-9FFF.  While a DMA for the sprites meets lines that are shown
 * they say nothing: that goes in steps */
uint32_t lcd_next(unsigned want);	/* a bit of gb.iflag is set that is in want: INT_VBLANK, INT_STAT */
uint32_t lcd_hblank(void);		/* gb_hblank() is called for an HBlank (not for a write to LCDC) */
/* Until when are reads and writes of 8000-9FFF plain memory, and nothing else hangs on them (what was to be drawn from
 * the old bytes is drawn)?  gb.clock: not now.  machine_fast.c opens the pages for so long */
uint32_t lcd_open(void);

/* What lcd_read(0xff41) and lcd_read(0xff44) give from the chip's own clock on until the clock until, where it can become
 * something else (it may be too early, never too late).  Always right, whoever changed something last.  Many games read
 * these thousands of times in a picture: fast_read() asks nobody then */
extern struct lcd_now { uint32_t until; uint8_t stat, ly; } lcd_now;

/* A DMA for the sprites writes to OAM, and hides it from the chip.  It is under way, or was just begun, and both were
 * brought up to gb.clock.  1: go on as ever, if only gb.oam is right when the DMA is over, or the instruction that was
 * under way then.  0: it meets a line in which objects are looked for or drawn: until it is over, each M-cycle goes with
 * lcd_step(), and then dma_goes(), as in machine.c; ask again when you like.  The same while the processor sleeps, as the
 * DMA stands still then.  What lcd_next() and lcd_hblank() said before does not hold any more: lines may be shorter now */
int lcd_dma(void);

void lcd_done(void);			/* the run is over: gb_picture is ready.  lcd_to(gb.clock) was before */
void lcd_loaded(void);			/* gb has come from a state, or from gb_power() */

/* ---------------------------------------------------------------- the painter (painter.c)
 *
 * Draws the lines first to last with gb.lcd, gb.vram and gb.oam as they are now: lines in which nothing changes while
 * they are drawn.  window: none of them (0) or each of them (1) shows the window from WX on; window_line: its line in the
 * first of them, one more in each that follows.  window 2, DMG: the window is off, and the dot too many is there that
 * facts/lcd.md has in 9.9(b) and 9.16: at WX - 7 one dot of colour 0, and the background goes on behind it.
 * Lines that would come out as they are already are not drawn again.  So whatever is new in the memories must be told
 * here; of the registers only LCDC bit 2 */
void paint(unsigned first, unsigned last, int window, unsigned window_line);
void paint_colours(unsigned first, unsigned n);	/* CGB: these bytes of bgp_ram (0-63) and obp_ram (64-127) are new */
void paint_objects(void);			/* something in gb.oam, or LCDC bit 2, is new since the last paint() */
void paint_memory(unsigned pages);		/* bit 0: 8000-8FFF, bit 1: 9000-9FFF: something there, in any bank, was written */
void paint_loaded(void);			/* everything is, also gb_picture */
void paint_lost(unsigned y);			/* somebody else has drawn in line y of gb_picture */
#endif
