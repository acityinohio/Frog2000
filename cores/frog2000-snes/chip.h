/* SPDX-License-Identifier: MIT
 *
 * chip.h: how a special chip in the cartridge is connected to the machine.
 *
 * A chip is one file, chips/NAME.c, that describes itself in a chip_t, on a line that begins "const chip_t chip_NAME = {"
 * (NAME: dsp1 fx obc1 sa1 sdd1 srtc spc7110 cx4; more files are allowed beside it).  build.sh takes all files of that
 * folder, and cart.c finds the one that a cartridge names; no other file has to know it.  A program without the files in
 * chips/ still links: its machine has no chips.
 *
 * What a chip has to keep to:
 *
 * - Memory.  All that changes while a game runs lies in one struct at sn.chip, up to CHIP_MOST bytes and without pointers:
 *   "state" bytes of it go into a save state.  The memory of the cartridge that the chip shares, or that has a battery, is
 *   sn.sram, up to SRAM_MOST; it goes into states and into the save file by itself.  Tables that never change, and
 *   memory for what is worked out in advance, belong to the chip's own file: static, or allocated in begin().
 * - Time.  sn.clock counts master clocks, 21,477,272 a second, and wraps around: only differences count.  A chip keeps in
 *   its state how far it is, and run(until) brings it there.  It must make no difference how often run() is called:
 *   run(a); run(b); and run(b); alone leave the same behind.  So what an instruction of the chip takes too long is
 *   remembered.  The machine calls run() at the end of the picture and at the clock that the chip has asked for with
 *   snes_chip_at(): when it raises an interrupt, when it gives memory back, or simply a line later.  read() and write() are
 *   called with the time in sn.clock, and call run(sn.clock) themselves if they need it.
 *   run() should be called seldom and do much at once: the console has room for 16 KiB of code.
 * - An interrupt for the 65816: sn.chip_irq, 1 as long as the chip asks for it.  It is set in run(), read() or write() only,
 *   and is seen at the next cycle of the 65816 after the call.
 * - The files of the emulators stay closed (issue 37).  Each file names the descriptions it was written from.
 */
#ifndef CHIP_H
#define CHIP_H
#include "snes.h"

#define AS_USUAL ((uint8_t *)1)		/* place(): what is there without a chip */

typedef struct {
	uint32_t a;
	uint8_t is;
} chip_byte_t;

typedef struct {
	const char *name;
	uint32_t state;			/* bytes at sn.chip that are used */
	uint32_t clock_at, clock_size;	/* a part of the state that belongs into the save file: a clock with a battery */

	/* The cartridge is known (cart), nothing else.  May set cart.sram_size (0, or a power of two up to SRAM_MOST) and
	 * cart.battery, cart.no_clock if this one has none although others have, and make tables.  0: this cartridge cannot run.  May be called again with another cartridge. */
	int (*begin)(void);
	/* The state after power on (reset 0; sn.chip is all 0) or after the reset button (1). */
	void (*power)(int reset);

	/* A byte that is no plain memory, for the 65816, DMA and HDMA: a page where place() gave NULL, but not 2100-21FF,
	 * 4000-43FF and WRAM.  All 24 bits of the address.  read(): the byte, or -1: nobody answers; in sn.mdr is
	 * the one that was on the bus before.  write(): what is not the chip's is left alone. */
	int (*read)(uint32_t a);
	void (*write)(uint32_t a, uint8_t v);

	/* The rest may be NULL. */

	/* Up to this clock, which is also in sn.clock.  May give memory back that place() did not show, but take none away */
	void (*run)(uint32_t until);
	/* What the 65816 finds at the 8 KiB from a on (a multiple of 2000h): memory that holds them in one piece, NULL for
	 * read() and write(), or AS_USUAL.  cart_rom() and sn.sram give such places.  Memory that is given here is read and
	 * written without asking the chip.  When an answer changes: snes_map_part(). */
	uint8_t *(*place)(uint32_t a, int write);
	/* n bytes (1 or 2, the lowest first) for 3000-3FFF, from a on.  If it makes no difference for anybody at which clock they
	 * come: as write(), and 1.  Else 0, and nothing was done.  sn is not up to date here.  Only the fast processor asks: it
	 * has much less to do then. */
	int (*at_rest)(uint32_t a, uint32_t v, unsigned n);
	/* The byte of an interrupt vector (00FFE4-00FFFF), or -1: that of the cartridge. */
	int (*vector)(uint32_t a);
	/* Can the next run(), at the clock that the chip has asked for, set sn.chip_irq?  0: no, as long as nobody writes to the chip.
	 * Then the fast processor need not be there at that clock; run() still comes with it, but when sn.clock is asked for the next time */
	int (*asks)(void);
	/* DMA or HDMA of this channel (0-7) is about to copy the next n bytes from a on to the picture chip or another port.
	 * The bytes to copy instead, or NULL: what is there.  They count as copied when they were given.  sn.dma[channel] is as
	 * it was before them: with DMA (its bit is set in sn.dma_on), these are the last ones if n is its count (0: 65536).
	 * A picture never ends within a DMA, so no state is saved there.  Also asked where place() gave NULL: NULL means there
	 * that read() gives them one by one.  For the work RAM the answer has to be NULL, and for HDMA from there the fast core does
	 * not ask. */
	const uint8_t *(*dma)(unsigned channel, uint32_t a, unsigned n);
	/* 1: where place() gave memory, and that is so for the work RAM, dma() gives nothing else, and does not care that it is asked.
	 * Then DMA from there, mostly from the ROM, does not ask it */
	int as_placed;
	/* 1: it makes no difference how often dma() is asked for the same bytes, and what it gives stays where it is until sn.clock
	 * goes on.  Then a line of HDMA that takes bytes from the chip comes at once, too, with the bytes of the clock at which it begins */
	int whole;
	/* The next n bytes from a on, where read() would find them now, or NULL: not known.  Until the 65816 writes something,
	 * nothing changes them, and it makes no difference whether read() is asked.  sn.clock may be behind.  Only the fast
	 * processor and its DMA ask.  That asks here and not dma() while the controllers are read, so the answer has to be NULL
	 * where dma() would give other bytes. */
	const uint8_t *(*still)(uint32_t a, unsigned n);
	/* The 65816 does nothing but read these 1 to 4 places again and again, where read() gave these bytes the last time
	 * (a round ago or a little more: is it still so?), and nothing else happens in so many clocks but HDMA, which takes
	 * nothing from the chip or the RAM of the cartridge.  For how many of them, from sn.clock on, will it surely get the same
	 * bytes, and will it make no difference whether it asks?  0: not at all, or not known.  Those reads are then left out.
	 * Before that is over the loop may still ask for these bytes, but for nothing else.  Only the fast processor asks.
	 * An answer above "clocks" is for as long as nothing else happens; mostly the wait is over then.
	 * What this chip has asked for with snes_chip_at() is not looked at for "clocks".  If it stays before the end of the
	 * answer, the 65816 stops there all the same; the chip may put it off, but not name an earlier one.  But that moment
	 * is in a state, too, and the simple processor never asks: so run() at the end of a picture sets it to what it would be
	 * without all this */
	uint32_t (*silent)(const chip_byte_t *these, unsigned n, uint32_t clocks);
	/* 1: silent() never puts off its moment.  Then nobody has to ask it when that is too near for a round to be left out */
	int firm;
	/* May these bytes be copied to sn.chip?  Only what would lead outside of a table or into a loop without an end. */
	int (*fits)(const void *state);
	/* A state was loaded; what was worked out from the old one is void. */
	void (*loaded)(void);
} chip_t;

extern const chip_t *chip;		/* the one in this cartridge, or NULL */

/* so many bytes into the program of the cartridge, as the 65816 would find it there: small ones repeat */
const uint8_t *cart_rom(uint32_t offset);
/* place() answers differently now for the addresses from first to last (24 bits).  Costs time for each 8 KiB */
void snes_map_part(uint32_t first, uint32_t last);
/* The same for a chip that takes a large part away and gives it back many times in a picture.  n (0-3) stands for one
 * state of place(): which one, is up to the chip.  The map for it is made when it is used first, for all addresses; from
 * then on, going there is only another pointer.  snes_map_part(), a state and a reset make all four void */
void snes_map_view(unsigned n);
/* Call run() at this clock.  Only one can wait: a new one takes the place of the old one, and when it comes, it is over.  One
 * that has passed comes at once.  A reset forgets it, and sn.clock begins at 0 again, before power() is called */
void snes_chip_at(uint32_t clock);
void snes_chip_never(void);
/* For silent(): does HDMA in the next so many lines (of this picture, after the start of line 0) only take from the ROM and
 * from the work RAM, and only give to the picture chip, but not to 2133?  Then it makes no difference who is ahead */
int snes_hdma_apart(int lines);
#endif
