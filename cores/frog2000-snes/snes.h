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
#include "spc.h"

#define SRAM_MOST (128 * 1024)
#define CHIP_MOST 8192			/* chip.h */

typedef struct {
	uint8_t param, port;		/* 43x0, 43x1 */
	uint16_t a;			/* 43x2-3: address, or start of the HDMA table */
	uint8_t bank;			/* 43x4 */
	uint8_t ibank;			/* 43x7 */
	uint16_t count;			/* 43x5-6: bytes, or the indirect address */
	uint16_t table;			/* 43x8-9 */
	uint8_t lines, unused;		/* 43xA, 43xB */
	uint8_t nothing, transfer;	/* HDMA: does something in this line */
} dma_t;

/* the sound side: its processor, timers and ports */
typedef struct {
	spc_t cpu;
	uint32_t seen, rest;		/* sn.clock when the two sides last met; what was left of a cycle */
	uint32_t clock;			/* cycles since power on, 32 for each sample */
	uint8_t cycle, got[16];		/* cycles of the present instruction that are over, and what they read */
	uint8_t in[4], out[4];		/* 2140-3: from the 65816, to the 65816 */
	uint8_t control, dsp_at, aux[2];	/* F1, F2, F8-9 */
	uint8_t div[3], count[3], timer[3];	/* FA-FC, how far, FD-FF */
	uint8_t ram[65536];
} apu_t;

typedef struct {
	uint16_t block;			/* where the 9 bytes begin */
	uint8_t part;			/* the four samples of them that are decoded next, 0-3 */
	uint8_t phase, start;		/* RELEASE...; samples until a voice that was just started is heard */
	uint16_t at;			/* place between the samples, 1000h each, below 4000h */
	int16_t s[8];			/* 15 bits; the oldest first */
	int16_t level, bent;		/* envelope; the same as it was before it was cut off */
	int16_t out;			/* 15 bits, after the envelope */
} voice_t;

typedef struct {
	uint8_t reg[128];
	voice_t v[8];
	uint8_t kon, half;		/* KON as it was written; every other sample */
	uint16_t tick;			/* what all rates are counted from */
	int16_t noise;
	int16_t half_out;		/* the left half of the sample that is given out a cycle later */
	uint8_t esa;			/* ESA, one sample later */
	uint16_t echo_at, echo_size;	/* in samples */
	int16_t fir[2][8];
	uint8_t fir_at;
	int32_t sum[2], echo[2], heard[2];	/* sums of the voices; what the filter gave */
} dsp_t;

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
	uint8_t irq_flag, irq_seen, chip_irq;	/* of the timer; the last look at both; of the cartridge */
	uint8_t chip_waits;		/* the chip in the cartridge wants to run at the clock chip_at */
	uint32_t chip_at;
	uint8_t vblank, frame_done;
	uint8_t hdma_over, dma_on, hdma_due, hdma_init_due;	/* a bit for each channel: over for this picture; what waits for the bus */
	int16_t irq_h;			/* clock of the interrupt in a line; below 0: none */

	/* registers of the processor's chip */
	uint8_t nmitimen, wrio, hdmaen, memsel, wrmpya, joy_busy, joy_strobe, joy_known;
	uint16_t htime, vtime, dividend, quotient, product;
	uint8_t math_b, math_left, math_div;
	uint16_t math_a;
	uint16_t joy[4], joy_in[2], joy_shift[2];	/* 4218-F, what is pressed, shift registers */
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
	uint16_t fixed;			/* 2132: 15 bits */
	uint16_t mosaic_from;		/* line where the present block of the mosaic began */
	uint8_t mosaic_size;
	uint8_t hv_flip, hv_latched, bus1, bus2, obj_over;

	apu_t apu;
	dsp_t dsp;

	uint8_t oam[544];
	uint8_t cgram[512];
	uint8_t vram[65536];
	uint8_t wram[131072];
	uint8_t sram[SRAM_MOST];
	uint8_t chip[CHIP_MOST];	/* a state holds only as much of these two as the cartridge has */
} snes_t;
#ifdef CPU_ASM				/* the fast processor wants WRAM at a round address: cpu_mips.h */
extern snes_t *snes_block;
#define sn (*snes_block)
int snes_place(void);			/* before anything else; 0: not enough memory */
#else
extern snes_t sn;
#endif

/* the cartridge: does not change while a game runs */
typedef struct {
	const uint8_t *rom;
	uint32_t size, sram_size;
	enum { LOROM, HIROM, EXHIROM } map;
	uint8_t pal, battery, fast, no_clock;
	uint8_t chip;			/* it has one: the upper digit of the chipset + 1, or 0 */
	const uint8_t *header;		/* its 64 bytes; those before them are there, too */
	char title[22];
} cart_t;
extern cart_t cart;

const char *cart_load(const uint8_t *file, uint32_t size);	/* NULL, or why not */
uint8_t *cart_place(uint32_t address, int write);		/* where a byte lies; NULL: nowhere */

void snes_power(void);
void snes_reset(void);
void snes_frame(void);			/* until the last line of the picture is drawn */
void snes_map(void);			/* after a state was loaded */
int snes_fits(const void *state, const void *chip_state);	/* may these bytes be copied to sn and to sn.chip? */
extern void (*snes_trace)(void);	/* called before each instruction, if set */

/* the picture chip */
void ppu_power(void);
unsigned ppu_bytes(unsigned port, const uint8_t *from, unsigned n);	/* the same for n bytes for 2104 or 2122 */
unsigned ppu_words(const uint8_t *from, unsigned n);	/* n bytes for 2118 and 2119 in turn, if that is simple; how many are done */
void ppu_write(unsigned reg, uint8_t v);	/* 00-3F */
int ppu_read(unsigned reg);			/* 34-3F; -1: nobody answers */
void ppu_latch(void);
unsigned snes_dot(void);
void ppu_line(void);				/* draws the line sn.v */
#define SCREEN_ROWS 478
extern uint16_t snes_picture[SCREEN_ROWS][512];	/* two rows for a line, two pixels for a dot: 0bbbbbgggggrrrrr */
extern uint16_t snes_newest[SCREEN_ROWS / 2];	/* for each line the row that is from this picture */
extern uint8_t snes_bright[SCREEN_ROWS];	/* brightness of each row, 0-15; 0 is black */
extern uint8_t snes_blind;			/* set it, and nothing is drawn; the machine does not notice */
extern uint8_t snes_alone;			/* the picture before was not drawn: with interlace fill its rows, too */
extern uint8_t snes_wide;			/* a line of this picture had 512 different dots */
void ppu_vblank(void);
extern uint8_t snes_sixth[16][32];		/* brightness, colour: 6 bits */
#ifdef PAINTER				/* the fast painter: painter.c instead of ppu.c */
int painter_place(void);		/* before anything else; 0: not enough memory */
void painter_new(void);			/* after the memories changed, but not through the ports */
extern uint8_t painter_waits;		/* lines are noted, but not drawn */
extern uint8_t painter_sees;		/* and one of them shows something: ppu_finish() before one of the two memories changes */
extern uint32_t painter_touched[2];	/* a bit for each register that is another one since the last line; 04: oam_addr */
extern uint32_t painter_dirty[32];	/* a bit for each 64 bytes of the picture memory: they changed */
extern uint8_t painter_sprites;		/* the memory of the sprites changed */
void painter_colour(unsigned i, uint16_t c);	/* a colour changes */
const uint16_t *painter_show(unsigned lines, unsigned laced, uint16_t *room);	/* the picture, 256 or 512 (snes_wide) wide */
void ppu_finish(void);			/* before anybody looks at sn.obj_over or the picture */
#else
#define ppu_finish() ((void)0)
#endif

/* the sound side */
uint8_t apu_read(unsigned port);
void apu_write(unsigned port, uint8_t v);
void apu_power(void);
void apu_run(void);				/* up to now */
void apu_finish(void);				/* the picture is over, and all its sound is there */
#ifdef FAST_SOUND				/* sound.c instead of apu.c and dsp.c */
void apu_state(void);				/* after this the state is complete */
void apu_new(void);				/* after a state was loaded */
uint32_t apu_silent(uint32_t clocks);		/* so long the ports stay as they are, if nobody writes to them */
uint32_t snes_left(void);			/* the picture is not over before so many clocks have passed */
#else
#define apu_state() ((void)0)
#define apu_new() ((void)0)
#define apu_silent(clocks) ((void)(clocks), 0u)
#endif
#define SOUND_MOST 2048				/* samples; what does not fit is lost */
extern int16_t snes_sound[SOUND_MOST][2];	/* left and right, 32,000 a second */
extern unsigned snes_sounds;			/* whoever takes them sets it to 0 */

void dsp_power(void);
void dsp_cycle(void);				/* one of the 32 cycles of a sample is over: sn.apu.clock */
uint8_t dsp_read(unsigned reg);
void dsp_write(unsigned reg, uint8_t v);
#endif
