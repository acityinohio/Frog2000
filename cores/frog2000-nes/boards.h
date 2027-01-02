/* SPDX-License-Identifier: MIT
 *
 * boards.h: what a kind of cartridge board gives to cart.c, and what cart.c has for it.
 *
 * cart.c reads the file, chooses a board by its mapper number and answers what nes.h asks of the cartridge.  The common
 * boards are in cart.c, all others in boards.c, the sound chips in cartsound.c.  A board keeps everything that changes in
 * nes.board, and each says at its top what it keeps where.
 *
 * Source: facts/cartridges.md, which names its own.  No source of an emulator was read for it.
 */
#ifndef BOARDS_H
#define BOARDS_H
#include "nes.h"

typedef struct {
	uint16_t mapper;
	void (*power)(void);			/* nes.board is all 0 before, when[] is NEVER, mirror as in the file; or NULL */
	void (*maps)(void);			/* sets where program and patterns lie, from nes.board.  Before it, cart.c has set the
						 * memory at 6000 (all of it, for reading and writing), the work memory and the name
						 * tables of nes.board.mirror */
	void (*write)(uint16_t a, uint8_t v, int32_t clock);	/* 4020-FFFF but for plain memory */
	uint8_t (*read)(uint16_t a, int32_t clock);		/* 4020-FFFF but for plain memory; or NULL */
	void (*to)(int32_t clock);		/* counters of clocks (cart_to()); or NULL */
	int32_t (*irq_at)(void);		/* with to() */
	uint8_t (*look)(uint16_t a, unsigned kind, int32_t dot);	/* with watch; the answer is the byte */
	void (*steps)(unsigned n, int32_t dot);	/* WATCH_A12, if nothing but a12_rises() matters to it: cart_steps() and */
	unsigned (*left)(void);			/* cart_steps_left() of nes.h; or NULL */
	bool (*sets)(unsigned which, const uint8_t *chr[8]);	/* cart_sets() of nes.h: MMC2, MMC4, MMC5 */
	uint8_t late;				/* so many clocks later the interrupt is active */
	int32_t (*sound)(unsigned clocks);	/* or NULL */
	bool (*sound_rests)(void);		/* cart_sound_rests(); or NULL: it never says so */
	uint8_t watch;				/* WATCH_... */
	uint16_t calm, calm_end;		/* cart.calm, cart.calm_end */
	uint8_t conflicts;			/* cart.conflicts, if the file (NES 2.0 submapper) does not say it */
	uint32_t prg_ram;			/* how much of it there is if the file does not say it (old files): 0 for 8 KiB.
						 * Less than 2 KiB: a memory in a chip; it is not put at 6000 by cart.c */
	uint32_t chr_ram;			/* the same, 0 for 8 KiB if there are no patterns in the file */
	void (*reset)(void);			/* the button, for the few boards that notice it (2.3); or NULL */
} board_kind_t;

extern const board_kind_t cart_common[], board_rare[];	/* each ends with one that has no power, maps and write */

/* Banks count from the front; numbers that are too large begin again at the front: upper bits without a wire do not count
 * (2.6), and if the size is no power of two the last part that is one repeats (O11).  Negative ones count from the
 * end: -1 is the last.  The places: 8 KiB each at 8000, A000, C000, E000 are 0-3; 1 KiB each of the patterns 0-7 */
void prg8(unsigned place, int bank);
void prg16(unsigned place, int bank);		/* 0: 8000, 1: C000 */
void prg32(int bank);
void prg8_ram(unsigned place, int bank, int writable);	/* memory in place of the program, 8 KiB of cart.prg_ram */
void ram6000(int bank, int readable, int writable);	/* 8 KiB of cart.prg_ram at 6000; nothing there if it is not readable */
void rom6000(int bank);				/* 8 KiB of the program at 6000 */
void chr1(unsigned place, int bank);
void chr2(unsigned place, int bank);		/* place 0-3 */
void chr4(unsigned place, int bank);		/* 0, 1 */
void chr8(int bank);
void chr1_ram(unsigned place, int bank);	/* memory, where the cartridge has patterns and memory for them */
void chr1_as_names(unsigned table, int bank);	/* a name table (0-3: 2000, 2400, 2800, 2C00) that lies in the patterns */
void names(unsigned table, unsigned which);	/* a name table shows nes.vram + which * 400 */
void mirror(unsigned how);			/* keeps MIRROR_... in nes.board.mirror and sets the four tables */
/* chr1() ... chr8() choose memory if the cartridge has no patterns, and only then it can be written */
/* cart.c also has 155 (an MMC1) and 158 (a RAMBO-1), because they differ in one thing only */

/* What a board of boards.c can borrow from cart.c.
 * An MMC3 inside of a larger board: it keeps nes.board.reg[0-15], count, latch, irq_on, irq and when[0].  The bank numbers
 * become (number & and) | or, in 8 KiB of the program and 1 KiB of the patterns.  Give mmc3_power, mmc3_write, mmc3_look,
 * mmc3_to and mmc3_irq_at in the table (watch: WATCH_A12) and a maps() of your own that calls mmc3_maps_in(); mmc3_write()
 * calls your maps() by way of cart_maps().  when[1] is the clock in which its interrupt line gets active */
void mmc3_power(void);
void mmc3_write(uint16_t a, uint8_t v, int32_t clock);	/* 8000-FFFF; others are ignored */
void mmc3_maps_in(unsigned prg_and, unsigned prg_or, unsigned chr_and, unsigned chr_or);
uint8_t mmc3_look(uint16_t a, unsigned kind, int32_t dot);
void mmc3_steps(unsigned n, int32_t dot);
unsigned mmc3_left(void);
void mmc3_to(int32_t clock);
int32_t mmc3_irq_at(void);
int mmc3_prg(unsigned place);			/* the number the MMC3 has for 8000, A000, C000, E000: -2 and -1 for the last two */
unsigned mmc3_chr(unsigned place);		/* and for 1 KiB of the patterns, place 0-7 */
bool mmc3_ram_writable(void);			/* A001: on, and not protected */
bool a12_rises(uint16_t a, int32_t dot);	/* a rising edge of A12 that an MMC3 would see (M4.7).  Keeps nes.board.when[0] */
uint8_t cart_byte(uint16_t a);			/* what nes_vrd has for the picture chip at a; nobody answers: the low byte of a */

/* the EEPROMs of Bandai and a few others (boards.c) and the sound chips (cartsound.c); what they keep is in
 * nes.board.eeprom, nes.board.sound and nes.board.exram */
void vrc6_sound_write(unsigned reg, uint8_t v);	/* 0-2: first pulse, 4-6 second, 8-10 saw, 3: 9003 */
int32_t vrc6_sound(unsigned clocks);
void mmc5_sound_write(unsigned reg, uint8_t v);	/* 5000 + reg, 0-21 */
uint8_t mmc5_sound_read(unsigned reg);
int32_t mmc5_sound(unsigned clocks);
bool mmc5_sound_rests(void);
void mmc5_sound_seen(uint8_t v);		/* the processor has read v from 8000-BFFF; called if 5010 bit 0 is set (S4) */
bool mmc5_sound_irq(void);			/* is its /IRQ low?  cart.c joins it with that of the lines, in nes.board.irq */
void sunsoft5b_write(unsigned reg, uint8_t v);	/* 0: C000, 1: E000 */
int32_t sunsoft5b_sound(unsigned clocks);
void namco163_write(unsigned reg, uint8_t v);	/* 0: F800 address, 1: 4800 data */
uint8_t namco163_read(void);			/* 4800 */
int32_t namco163_sound(unsigned clocks);
void vrc7_sound_write(unsigned reg, uint8_t v);	/* 0: 9010 address, 1: 9030 data, 2: E000, bit 6 is silence */
int32_t vrc7_sound(unsigned clocks);

#endif
