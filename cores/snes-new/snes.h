/* SPDX-License-Identifier: MIT
 *
 * snes.h: the state of the machine and what its parts ask of each other.
 *
 * Everything that changes while a game runs is in one block (sn) without pointers: a save state is a
 * copy of it.  What can be computed from the block or from the cartridge (the memory map) lies outside.
 *
 * Sources: Fullsnes (problemkaputt.de/fullsnes.htm), the Super Famicom Development Wiki
 * (wiki.superfamicom.org).  No source of an emulator was read for it.
 */
#ifndef SNES_H
#define SNES_H
#include <stdint.h>
#include "cpu.h"

#define SRAM_MOST (128 * 1024)

typedef struct {
	uint8_t param, port;		/* 43x0, 43x1 */
	uint16_t a;			/* 43x2-3: address, or start of the HDMA table */
	uint8_t bank;			/* 43x4 */
	uint8_t ibank;			/* 43x7 */
	uint16_t count;			/* 43x5-6: bytes, or the indirect address */
	uint16_t table;			/* 43x8-9 */
	uint8_t lines, unused;		/* 43xA, 43xB */
	uint8_t ended, transfer;	/* HDMA: over for this picture; does something in this line */
} dma_t;

typedef struct {
	/* the processor and the time */
	ref_t cpu;
	uint32_t clock;			/* master clocks since power on; only differences and the low bits count */
	int32_t h, next;		/* clocks since the start of the line; when something happens next */
	int32_t refresh;		/* where the pause for the memory begins in this line */
	uint16_t v;			/* line */
	uint8_t field, length;		/* second picture of two; 0: 1364 clocks, 1: 1360, 2: 1368 */
	uint8_t mdr;			/* the last byte on the data bus */
	uint8_t nmi_flag, nmi_edge, nmi_seen;
	uint8_t irq_flag, irq_seen;
	uint8_t vblank, frame_done;
	uint8_t dma_wait, dma_on, hdma_due, hdma_init_due;	/* cycles until DMA begins; what waits for the bus */
	int16_t irq_h;			/* clock of the interrupt in a line; below 0: none */

	/* registers of the processor's chip */
	uint8_t nmitimen, wrio, hdmaen, memsel, wrmpya, joy_busy, joy_strobe, joy_known;
	uint16_t htime, vtime, dividend, quotient, product;
	uint8_t math_b, math_left, math_div;
	uint16_t math_a;
	uint16_t joy[4], joy_in[4], joy_shift[4];	/* 4218-F, what is pressed, shift registers */
	int32_t joy_end;		/* clocks until the automatic reading is over */
	uint32_t wmadd;
	dma_t dma[8];

	/* the picture chip: memory, ports */
	uint8_t reg[64];		/* what was last written to 2100-213F */
	uint16_t scroll[8];		/* BG1HOFS, BG1VOFS, ... BG4VOFS; the lower 10 bits count */
	int16_t m7[8];			/* A B C D X Y, HOFS, VOFS */
	uint8_t scroll_old, m7_old;
	uint16_t vram_addr, vram_ahead;
	uint16_t oam_reload, oam_addr;
	uint8_t oam_low, cg_low;
	uint16_t cg_addr;
	uint16_t hv_h, hv_v;
	uint8_t hv_flip, hv_latched, bus1, bus2, obj_over;

	uint8_t apu_in[4], apu_out[4];	/* 2140-3: from the 65816, to the 65816 */
	uint8_t apu_boot;

	uint8_t oam[544];
	uint8_t cgram[512];
	uint8_t vram[65536];
	uint8_t wram[131072];
	uint8_t sram[SRAM_MOST];
} snes_t;
extern snes_t sn;

/* the cartridge: does not change while a game runs */
typedef struct {
	const uint8_t *rom;
	uint32_t size, sram_size;
	enum { LOROM, HIROM, EXHIROM } map;
	uint8_t pal, battery, fast, chip;	/* chip: the upper digit of the chipset + 1, or 0 */
	char title[22];
} cart_t;
extern cart_t cart;

const char *cart_load(const uint8_t *file, uint32_t size);	/* NULL, or why not */
uint8_t *cart_place(uint32_t address, int write);		/* where a byte lies; NULL: nowhere */

void snes_power(void);
void snes_frame(void);			/* until the last line of the picture is drawn */
void snes_map(void);			/* after a state was loaded */
extern void (*snes_trace)(void);	/* called before each instruction, if set */

/* the picture chip */
void ppu_power(void);
void ppu_write(unsigned reg, uint8_t v);	/* 00-3F */
int ppu_read(unsigned reg);			/* 34-3F; -1: nobody answers */
void ppu_latch(void);
unsigned snes_dot(void);
void ppu_line(void);				/* a line of the picture begins */
void ppu_vblank(void);

/* the sound side */
uint8_t apu_read(unsigned port);
void apu_write(unsigned port, uint8_t v);
void apu_power(void);
#endif
