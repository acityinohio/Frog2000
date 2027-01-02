/* SPDX-License-Identifier: MIT
 *
 * nes.h: the state of the machine and what its parts ask of each other.
 *
 * Everything that changes while a game runs is in one block (nes) without pointers, and in the memory of the cartridge
 * (nes_more): a save state is a copy of both.  What can be computed from them or from the file lies outside.
 *
 * Time.  The unit is the clock of the processor: one access to the bus.  nes.clk is the number of the next access; it
 * counts from the start of the picture, and the picture begins where the last line that is shown is over, at line 240 of
 * the picture chip.  So what was drawn is on the screen at once, and the vertical blank, in which a game reads the
 * buttons, comes at the beginning.  A picture ends with the first instruction that ends at or behind that moment; then
 * every part is brought up to nes.clk, and takes this clock off all the times that it keeps (X_rebase()), so that
 * nes.clk is 0 again.  A time that is kept is an int32_t in clocks of the running picture, or NEVER.
 *
 * Who runs when.  The processor leads.  The picture chip, the sound and the cartridge are behind and are brought up to a
 * clock when they are touched, or when something can happen: ppu_to(), apu_to(), cart_to().  X_to(c) does all that
 * happens before the access of clock c takes effect.  The simple version calls them for every clock, a fast one seldom:
 * the results are the same to the byte.
 *
 * Interrupts.  An instruction that ends with clock e - 1 looks at the lines as they were in the clock before, e - 2
 * (facts/cpu.md).  Whatever the answer is, it is in nes.take when the instruction is over, and nothing else is left
 * behind but an NMI that came in clock e - 1 (nes.nmi_late).
 *
 * Sources: facts/cpu.md, facts/ppu.md, facts/apu.md, facts/cartridges.md, which name theirs.
 * No source of an emulator was read for it.
 */
#ifndef NES_H
#define NES_H
#include <stdbool.h>
#include <stdint.h>

#define NEVER 0x3fffffff

enum { NTSC, PAL, DENDY };
enum { CPU_HZ_NTSC = 1789773, CPU_HZ_PAL = 1662607, CPU_HZ_DENDY = 1773448 };

/* ---------------------------------------------------------------- the state */

enum { FLAG_C = 1, FLAG_Z = 2, FLAG_I = 4, FLAG_D = 8, FLAG_B = 16, FLAG_U = 32, FLAG_V = 64, FLAG_N = 128 };
enum { TAKE_NOTHING, TAKE_IRQ, TAKE_NMI, TAKE_RESET };

typedef struct {
	uint16_t pc;
	uint8_t a, x, y, s;
	uint8_t p;				/* bits 4 and 5 are always 0 here; they are made when P is pushed */
	uint8_t take;				/* what comes in place of the next instruction: TAKE_... */
	uint8_t nmi_late;			/* an NMI came too late for the last instruction to see it */
	uint8_t jammed;				/* one of the instructions that stop the processor until a reset */
	uint8_t bus;				/* what was on the data bus last: an address where nobody answers gives this */
	uint8_t inner;				/* the same inside the chip, which does not see the bytes of samples but sees what
						 * 4015 gives: bit 5 of 4015 */
	uint8_t odd;				/* clock c is a "put" clock of the DMA units if (c + odd) & 1, else a "get" clock */
	uint8_t sprite_dma;			/* $4014 was written: 256 bytes wait to be copied */
	uint8_t sprite_page;
	uint8_t strobe;				/* $4016 bit 0 */
	uint8_t strobe_line;			/* what the pads see of it: the line follows at the end of a get clock */
	uint8_t pressed[2];			/* the pads in this picture: PAD_... */
	uint8_t shift[2];			/* their shift registers */
	uint8_t spare[1];
} cpu_t;
enum { PAD_A = 1, PAD_B = 2, PAD_SELECT = 4, PAD_START = 8, PAD_UP = 16, PAD_DOWN = 32, PAD_LEFT = 64, PAD_RIGHT = 128 };

typedef struct {
	uint16_t v, t;				/* 15 bits: the address, and the one it is set to from */
	uint8_t fine;				/* x: dots to the right, 0-7 */
	uint8_t second;				/* w: the next write to 2005 or 2006 is the second */
	uint8_t ctrl, mask;			/* 2000, 2001 */
	uint8_t flags;				/* 2002, bits 7-5 */
	uint8_t ahead;				/* what 2007 read in advance */
	uint8_t oam_at;				/* 2003 */
	uint8_t bus;				/* the chip's own data bus: bits that nobody drives */
	uint8_t faded[8];			/* in how many pictures each of its bits has not been refreshed */
	uint8_t pal[32];			/* 6 bits each; 10, 14, 18, 1C are the same as 00, 04, 08, 0C and are kept twice */
	uint8_t oam[256];
	int16_t line, dot;			/* the dot that comes next: line 0-261 (PAL, Dendy: 311), dot 0-340 */
	int32_t dots;				/* how many dots are done since this picture began: see ppu.c */
	uint8_t odd;				/* this is a picture that is one dot shorter when it is drawn */
	uint8_t nmi;				/* its interrupt line is active */
	uint8_t over;				/* line 240 has begun since ppu_rebase() */
	uint8_t no_flag;			/* 2002 was read just before bit 7 came, which then does not come */
	uint8_t warm;				/* power on or reset: 1 until the chip listens to 2000, 2001, 2005, 2006 */
	uint8_t lazy;				/* a fast version: what stands below is not kept up to date (lines.c) */
	uint8_t phase;				/* PAL: how the clocks of both chips lie to each other, 0-4 */
	uint8_t on;				/* the chip made the accesses of a line in the last dot */
	uint8_t shown;				/* bits 3 and 4 of 2001 as they work: later than in mask */
	/* what an access has begun and the chip does some dots later; bit n: n dots after the next one */
	uint8_t shown_in;			/* shown takes what is in mask */
	uint8_t v_in;				/* v takes what is in t */
	uint8_t read_in, write_in;		/* 2007 reaches the memory */
	uint8_t store;				/* the byte that is written */
	uint8_t flags_in;			/* bits 5 and 6 of 2002 that can be read one dot later */
	/* what is under way in a line */
	uint8_t latched, fetched;		/* the low 8 bits of the address, in a latch on the board; the byte from there */
	uint16_t address;			/* what is on the address lines */
	uint16_t low, high;			/* the shift registers of the background */
	uint8_t attr_low, attr_high;		/* those of its colours: 8 bits */
	uint8_t attr_next;			/* what comes in behind them: 2 bits */
	uint8_t tile, attr, pattern_low, pattern_high;	/* what was read for the next 8 dots */
	uint8_t oam_byte;			/* the last byte from oam[] or found[]: what 2004 gives meanwhile */
	uint8_t looking;			/* the search for sprites has begun and is not at the end of oam[] */
	uint8_t left;				/* bytes of a sprite that it still has to copy */
	uint8_t found_zero, zero;		/* the first in found[] counts as sprite 0; in the line that is drawn */
	uint8_t found_at, found_full;		/* the place in found[]; it went from the last one back to the first */
	uint8_t found[32];			/* the sprites of the next line (secondary OAM, OAM2) */
	uint8_t sprite_y, sprite_tile;		/* of the one whose patterns are fetched */
	uint8_t sprite_low[8], sprite_high[8], sprite_attr[8], sprite_x[8];	/* the units that put out sprites */
	uint8_t begun;				/* which of them have come to their X */
	uint8_t left_out;			/* the last dot of the line before was left out */
	uint8_t waiting[2];			/* the colours of two pixels that have not left the chip yet */
	uint8_t spare[7];
} ppu_t;

typedef struct {
	uint8_t reg[24];			/* 4000-4017 as they were written */
	/* all times in clocks of the processor */
	int32_t now;				/* done up to this clock */
	uint16_t timer[4];			/* of both pulses, the triangle and the noise: clocks until the next step */
	uint16_t period[2];			/* the 11 bits of both pulses, which the sweep changes */
	uint8_t step[3];			/* place in the sequence: pulse 0-7, triangle 0-31 */
	uint8_t length[4];
	uint8_t volume[4], divider[4];		/* envelopes; [2] of volume: the linear counter of the triangle */
	uint8_t start[4];			/* the envelope begins anew with the next quarter; [2]: the linear counter */
	uint8_t sweep[2], sweep_new[2];
	uint16_t noise;				/* 15 bits */
	/* the frame counter */
	int32_t seq_from;			/* the clock at which its sequence began */
	uint8_t seq_step;			/* what comes next in it */
	uint8_t seq_mode;			/* 80: the one of five steps.  A write to 4017 changes it at seq_reset */
	uint8_t seq_irq;			/* the interrupt line of the frame counter; 4015 bit 6: apu_read() */
	uint8_t dmc_irq;			/* 4015 bit 7 */
	int32_t seq_reset;			/* the clock at which a write to 4017 takes effect, or NEVER */
	uint8_t seq_again;			/* and once more two clocks later: INC 4017 writes twice */
	uint8_t seq_clear;			/* 4015 was read: seq_irq goes away with the next "get" clock */
	uint8_t spare[2];
	/* the sample channel */
	uint16_t dmc_at, dmc_left;		/* address and bytes that are still to come */
	uint16_t dmc_timer;
	uint8_t dmc_level, dmc_shift, dmc_bits;	/* 0-127; the byte that is played, bits of it that are left */
	uint8_t dmc_silent;
	uint8_t dmc_buffer, dmc_full;		/* the byte that waits */
	uint8_t dmc_want;			/* 0; the DMA unit is to bring a byte: 1 after a write to 4015, 2 when the buffer ran empty;
						 * 3: a DMA that is given up (facts/cpu.md 12.6): at dmc_when it takes one clock and brings
						 * nothing, and if the processor writes in that clock it is forgotten.  machine.c then sets
						 * dmc_want = 0 and dmc_when = NEVER by itself */
	uint8_t spare2[3];
	int32_t dmc_when;			/* the first clock at which it tries to stop the processor, or NEVER */
	int32_t dmc_until;			/* the clock at which the DMA unit learns that the channel was switched on or off */
	/* making samples: apu.c */
	int32_t phase;				/* towards the end of the window under way, in 1/clock rate */
	int32_t sum[6];				/* of the levels in it: [0] both pulses, [1] triangle, noise and sample channel,
						 * each with its weight in the curve (apu.c), [5] cartridge; the others are 0 */
	int32_t filter[2];			/* low pass, high pass */
	int16_t window[32];			/* the last windows, for the filter that makes one sample of two */
	uint8_t window_at;			/* where the next one goes; an even one ends a sample */
	uint8_t spare3[3];
} apu_t;

/* what the cartridge can change.  cart.c and boards.c: each kind of board says what it keeps where */
typedef struct {
	uint8_t reg[64];
	uint16_t bank[24];			/* banks of the program and of the patterns, where the registers alone do not say it */
	int32_t now;				/* its counters are done up to this clock */
	int32_t count, latch;			/* of its interrupt */
	int32_t when[4];			/* clocks that are kept, or NEVER: cart_rebase() */
	uint8_t irq_on, irq;			/* irq: its line is active */
	uint8_t mirror;				/* MIRROR_... */
	uint8_t ram_used;			/* MMC3: something was written to 6000-7FFF, see cart_write() */
	uint8_t eeprom[8];
	uint8_t sound[128];			/* registers and counters of the sound chips in it: cartsound.c */
	uint8_t exram[1024];			/* MMC5; Namco 163: the first 128 bytes */
} board_t;

typedef struct {
	/* memory first: when the block lies at a round address, these do, too */
	uint8_t ram[0x800];
	uint8_t vram[0x1000];			/* name tables; only cartridges with four of them use more than 800 */
	int32_t clk;				/* the number of the next access */
	cpu_t cpu;
	ppu_t ppu;
	apu_t apu;
	board_t board;
	uint8_t region;				/* NTSC, PAL, DENDY: as the file says, never changes */
	uint8_t spare[3];
} nes_t;
extern nes_t nes;

/* The memory in the cartridge: first that of the program (6000-7FFF and more, battery memory in front), then that of the
 * patterns.  cart_load() gets it once, a state has all of it */
extern uint8_t *nes_more;
extern uint32_t nes_more_size;

/* ---------------------------------------------------------------- where things lie: outside of the state */

/* The address space of the processor in pieces of 2 KiB, that of the picture chip (0000-3FFF) in pieces of 1 KiB.  An
 * entry is the address in our memory LESS the address in theirs, so that *(uint8_t *)(nes_rd[a >> 11] + a) is the byte;
 * 0: there is no plain memory, somebody has to be asked.  cart_maps() makes all of them anew from nes.board; cart.c
 * changes some when a bank changes */
extern uintptr_t nes_rd[32], nes_wr[32];
extern uint8_t nes_map_new;			/* bit n: one of them for an address from 2000 * n to 2000 * n + 1FFF has changed: cpu_mips.h */
extern uintptr_t nes_vrd[16], nes_vwr[16];	/* 3000-3FFF is the same as 2000-2FFF here; the colours are in nes.ppu.pal */
extern uint8_t nes_vrd_new;			/* set to 1 when one of nes_vrd[] changes: lines.c */
extern uint8_t nes_exram_seen;			/* lines.c: lines that are not drawn yet may have exram as a map, though it is none now */

/* ---------------------------------------------------------------- the cartridge (cart.c, boards.c) */

enum { MIRROR_DOWN, MIRROR_ACROSS, MIRROR_LOW, MIRROR_HIGH, MIRROR_FOUR, MIRROR_OWN };
	/* DOWN: A B over A B, games that scroll to the side ("vertical mirroring").  ACROSS: A A over B B.  LOW, HIGH: one
	 * table four times.  OWN: the board sets nes_vrd[8-15] by itself */
enum { WATCH_A12 = 1, WATCH_TILES = 2, WATCH_ALL = 4 };
	/* boards that look at the address lines of the picture chip: what for, to know what a fast version may leave out.
	 * A12: the lines counter of the MMC3 and its like.  TILES: MMC2 and MMC4 exchange banks behind tiles FD and FE.  ALL:
	 * MMC5, which has other patterns for sprites, other colours for each tile and counts lines by itself */
typedef struct {
	uint8_t *prg, *chr;			/* in our own copy, at round addresses: 8 KiB; chr: NULL if it has memory there */
	uint32_t prg_size, chr_size;		/* whole banks */
	uint8_t *prg_ram, *chr_ram;		/* in nes_more */
	uint32_t prg_ram_size, chr_ram_size;
	uint32_t battery_size;			/* so many bytes of prg_ram from the front are offered as a save file */
	uint32_t crc;				/* of everything behind the header */
	uint16_t mapper;
	uint8_t submapper;
	uint8_t region;
	uint8_t mirror;				/* as the file says: DOWN, ACROSS or FOUR */
	uint8_t watch;				/* WATCH_...: cart_look() is called for each access of the picture chip */
	uint8_t counts;				/* its interrupt counts clocks of the processor: cart_to() */
	uint16_t calm, calm_end;		/* writes from calm on and before calm_end never change when its interrupt comes */
	uint8_t steps;				/* WATCH_A12: cart_steps() can do many steps at once */
	uint8_t sound;				/* it has a sound chip: cart_sound() */
	uint8_t conflicts;			/* a write to the program is joined with what lies there (AND) */
	uint8_t torn;				/* an MMC1 in which A12 of the picture chip switches more than patterns: cart.c */
	uint8_t *tiles;				/* FAST_PICTURE: room for the patterns of chr and behind them those of chr_ram, as the
						 * painter wants them, and a byte more for each of them: painter_loaded() */
	uint8_t tiles_made;
	uint8_t wires;				/* byte 6 of the file, bits 3 and 0, for boards that have another use for them: 30,
						 * 70, 78, 218 */
} cart_t;
extern cart_t cart;

const char *cart_load(const uint8_t *file, uint32_t size);	/* NULL, or why it cannot be played */
void cart_unload(void);
void cart_power(void);				/* nes.board as after power on; the battery memory stays */
void cart_reset(void);
void cart_maps(void);				/* nes_rd ... nes_vwr from nes.board, also after a state was loaded */
uint8_t cart_read(uint16_t a, int32_t clock);	/* 4020-FFFF where nes_rd has nothing; nobody answers: nes.cpu.bus */
void cart_write(uint16_t a, uint8_t v, int32_t clock);	/* 4020-FFFF where nes_wr has nothing */
	/* A board that changes patterns, name tables or how lines are counted brings the picture chip up first:
	 * ppu_to(clock), and cart_to(clock) if its own counters are touched, chip_to(clock) if its sound is */
void cart_to(int32_t clock);			/* counters that count clocks: nes.board.irq is right for the access before this
						 * clock.  Nothing to do if !cart.counts */
int32_t cart_irq_at(void);			/* for a fast version, behind cart_to(): the clock in which nes.board.irq becomes
						 * active if nobody touches anything, or NEVER.  Not for boards with WATCH_... */
/* For lines.c, if cart.steps is set: a step is a rise of A12 that the board counts (a12_rises()).  nes.board.when[0] is the clock in
 * which A12 fell, NEVER while it is 1; lines.c keeps it */
unsigned cart_steps_left(void);			/* with which of the next steps comes the interrupt?  1: the next one, 0: none */
void cart_steps(unsigned n, int32_t dot);	/* n steps, the last one in this dot; not more than are left, if any are */
int32_t cart_step_seen(int32_t dot);		/* the clock in which the interrupt is active if its step is in this dot */
/* For lines.c: boards that have more patterns for the picture chip than nes_vrd[] can say.  MMC5: set 0 is for sprites, set 1 for the
 * background if sprites have 8 x 16 dots.  MMC2, MMC4: bit 0 is the latch of 0000-0FFF, bit 1 that of 1000-1FFF.  The eight pieces of
 * 1 KiB; the answer is false if the board gives each tile its own.  nes_vrd_new says when they are others */
bool cart_sets(unsigned which, const uint8_t *chr[8]);
unsigned cart_latches(void);			/* the bits as they are */
void cart_latches_are(unsigned latches);
/* And the lines counter of the MMC5; a step for cart_steps_left() is dot 3 of a line here.  They are told where they are made */
bool cart_lines_begin(int32_t dot);
bool cart_lines_on(void);			/* it has not seen yet that the picture is over, and in the next one an interrupt can come */
unsigned cart_line_tiles(void);
void cart_lines(int from, int to, int32_t dot);
void cart_line_is(unsigned tiles, uint16_t a, unsigned same, int32_t dot);
void cart_rebase(int32_t clocks);
bool cart_fits(const board_t *b);		/* may these bytes become nes.board? */
/* The picture chip has the address a on its lines; kind says what for.  Called for every access if cart.watch is set,
 * before the byte is read: the answer is the byte.  dot is nes.ppu.dots at the first of the two dots that an access
 * takes.  LOOK_IDLE: nobody reads, a program has set the address (2006, or 2007 has moved it), or it is dot 0 of a
 * line: the chip shows the address of the pattern of dot 5 */
enum { LOOK_TILE, LOOK_ATTR, LOOK_LOW, LOOK_HIGH,	/* background */
	LOOK_SPRITE_TILE, LOOK_SPRITE_ATTR,		/* the two reads between sprites that nobody needs */
	LOOK_SPRITE_LOW, LOOK_SPRITE_HIGH,
	LOOK_END,					/* the two reads at the end of a line */
	LOOK_2007, LOOK_IDLE };
uint8_t cart_look(uint16_t a, unsigned kind, int32_t dot);
void cart_look_write(uint16_t a, uint8_t v, int32_t dot);	/* 2007 writes, if cart.watch is set and nes_vwr has nothing there */
/* Its sound chip runs for so many clocks; the answer is the sum of its level in each of them.  One pulse channel of the
 * console at full volume has the level 1000, see apu.c */
int32_t cart_sound(unsigned clocks);
bool cart_sound_rests(void);			/* it will give 0 until the next write, for any number of clocks at once and quickly */

/* ---------------------------------------------------------------- the picture chip (ppu.c) */

void ppu_power(void), ppu_reset(void);
void ppu_to(int32_t clock);			/* does all dots before the access of this clock */
unsigned ppu_address(int32_t clock);		/* the same, and what its address lines carry then: if cart.torn is set */
void ppu_maps(int32_t clock);			/* the same for a board that changes only places of patterns and maps: its counter of
						 * steps (cart_steps()) may stay behind */
uint8_t ppu_read(unsigned reg, int32_t clock);	/* 0-7; calls ppu_to() by itself, and so does ppu_write() */
void ppu_write(unsigned reg, uint8_t v, int32_t clock);
bool ppu_nmi(int32_t clock);			/* is its interrupt line active when the processor looks at it in this clock?
						 * Behind ppu_to(clock), and before ppu_to(clock + 2) */
void ppu_rebase(int32_t clocks);		/* the picture is over, nes.ppu.over goes back to 0 */
int32_t ppu_clock_of(int32_t dot);		/* the clock of the last access that comes before this dot (nes.ppu.dots, as
						 * cart_look() gets it).  A board that keeps times does it in clocks: a rebase
						 * takes a whole number of clocks away, and on PAL no whole number of dots belongs
						 * to it.  cart_look() may also be called with a dot a little behind nes.clk */
void ppu_store(uint8_t *at, uint8_t v);		/* a board changes a byte that the chip can read: *at = v, behind ppu_to() */
void ppu_loaded(void);				/* a state was loaded: what is outside of nes has to be made anew */
/* For a fast processor, behind ppu_to() or an access: what will happen if nobody touches anything? */
int32_t ppu_nmi_at(int32_t from);		/* the line of its interrupt becomes active in this clock, not before from: ppu_nmi() */
int32_t ppu_over_at(void);			/* the first clock c for which ppu_to(c) ends the picture */
int32_t ppu_irq_at(void);			/* boards with WATCH_...: the interrupt of the cartridge becomes active in this clock;
						 * 0: this version cannot say */
int32_t ppu_flags_at(int32_t clock);		/* 2002 was read in this clock.  Until when would every read give the same bits 5-7? */
void ppu_sprites(const uint8_t *from, int32_t clock);	/* 256 writes to 2004, in this clock and each second one behind it */
/* a program in a state that cannot be: for states from files that are damaged */
bool ppu_fits(const ppu_t *p);

/* The picture: 256 x 240.  Simple version: the number of the colour (bits 0-5) and the three bits of 2001 that make it
 * stronger (bits 6-8: red, green, blue as they are in bits 5-7 of 2001).  Fast version: the colour of the screen */
extern uint16_t nes_picture[240][256];
#ifdef FAST_PICTURE
/* What is shown: the first dot of line 8, and how many bytes one line lies behind the other (painter.c).  nes_picture then has only
 * the lines that lines.c draws itself */
extern const uint16_t *nes_shown;
#define NES_PITCH 528
#endif
extern uint16_t nes_rgb[512];			/* colours.c: RGB565 for each of these numbers */
void colours_make(void);
extern uint8_t nes_blind;			/* nobody will see this picture: it need not be drawn; the machine does not notice */

/* ---------------------------------------------------------------- the sound (apu.c) */

void apu_power(void), apu_reset(void);
#ifndef FAST_SOUND
void apu_to(int32_t clock);			/* does all clocks before this one */
static inline void chip_to(int32_t clock) { apu_to(clock); }	/* the same for the sound chip of the cartridge: somebody reads or
						 * writes something of it */
#else
void chip_to(int32_t clock);
#endif
uint8_t apu_read(int32_t clock);		/* 4015 */
void apu_write(unsigned reg, uint8_t v, int32_t clock);	/* 0-23: 4000-4013, 4015, 4017 */
/* nes.apu.seq_irq and dmc_irq are its interrupt lines, right for the access before the clock of apu_to().
 * When nes.apu.dmc_want is not 0, the DMA unit brings the byte at 8000 | nes.apu.dmc_at: */
void apu_dmc_byte(uint8_t v, int32_t clock);	/* here it is; clock: of the access that read it */
#ifndef FAST_SOUND
int32_t apu_irq_at(void);			/* for a fast version, behind apu_to(): the clock in which seq_irq becomes active if
						 * nobody writes, or NEVER.  dmc_irq becomes so only in apu_dmc_byte() */
int32_t apu_dma_at(void);			/* the same: the clock in which dmc_when will be, for the next byte, or NEVER */
static inline bool apu_dmc_soon(const uint8_t *from, int32_t clock) { (void)from, (void)clock; return false; }	/* below */
#else
/* Asked very often, and mostly nothing is to be done: so the answers lie ready.  next: up to this clock nothing happens
 * that the program could notice.  irq: apu_irq_at().  dma: apu_dma_at() while dmc_want is 0 */
extern struct apu_soon { int32_t next, irq, dma; } apu_soon;
void apu_happens(int32_t clock);
static inline void apu_to(int32_t clock) { if (clock > apu_soon.next) apu_happens(clock); }
static inline int32_t apu_irq_at(void) { return apu_soon.irq; }
static inline int32_t apu_dma_at(void) { return nes.apu.dmc_want ? nes.apu.dmc_when : apu_soon.dma; }
/* apu_to(), and apu_dmc_byte() for the byte at from, at once: for a processor that knows early in which clock it will read it, and
 * does not touch the sound until then.  False: something is not as usual, and nothing was done */
bool apu_dmc_soon(const uint8_t *from, int32_t clock);
#endif
void apu_rebase(int32_t clocks);
bool apu_fits(const apu_t *a);			/* may these bytes become nes.apu?  Behind nes.region, which says how long a window is */
#define SOUND_RATE 32000
#define SOUND_MOST 1400
#ifdef FAST_SOUND					/* there both sides are in it, and they come with apu_rebase() */
extern int16_t nes_sound[][2];
void apu_loaded(void);				/* a state was loaded: what is outside of nes has to be made anew */
void apu_saving(void);				/* nes.apu is wanted as it is between two pictures: until then the fast version
						 * keeps outside of it what only the listener can notice */
#else
extern int16_t nes_sound[SOUND_MOST];		/* the samples of the picture */
static inline void apu_loaded(void) { }		/* the simple version has nothing outside of nes */
static inline void apu_saving(void) { }
#endif
extern unsigned nes_sounds;			/* whoever takes them sets it to 0 */

/* ---------------------------------------------------------------- the machine (machine.c) */

void nes_power(void);
void nes_reset(void);				/* the button */
void nes_frame(void);				/* one picture */
void nes_loaded(void);				/* a state was loaded: everything outside of it is made anew */
void nes_saving(void);				/* before nes and nes_more are copied or compared, between two pictures: fast
						 * parts may keep something outside of them until then */
bool nes_fits(const nes_t *n);			/* may these bytes become nes? */
extern void (*nes_trace)(void);			/* called before each instruction, if set */
/* one access to the bus: takes one clock, and the clocks of a DMA that comes in front of it */
uint8_t bus_read(uint16_t a);
void bus_write(uint16_t a, uint8_t v);
uint8_t nes_peek(uint16_t a);			/* for tests: what lies there, without a clock or any effect; registers: 0 */

#endif
