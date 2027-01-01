/* SPDX-License-Identifier: MIT
 *
 * gb.h: the state of the machine and what its parts ask of each other.
 *
 * One core for two machines: the Game Boy (DMG) for games that do not ask for more, and the Game Boy Color (CGB) for
 * games whose head has the flag for it.  They share the processor, the sound chip and most of the picture chip.
 *
 * Everything that changes while a game runs is in one block (gb) without pointers: a save state is a copy of it.  What
 * can be computed from the block or from the cartridge lies outside.
 *
 * Time.  There is one clock: gb.clock counts dots, 4,194,304 a second, since power on and runs over; only differences
 * count (gb_past()).  The picture chip has 456 of them for a line and 70,224 for a picture, the sound chip always the
 * same number, too.  The processor does one access to the bus in each M-cycle, which is 4 dots, or 2 when the Game Boy
 * Color runs at double speed (gb.fast).  What hangs on the processor's own clock (DIV, the timer, the serial port, the
 * DMA for sprites) counts M-cycles and so goes twice as fast then.
 *
 * An M-cycle is: gb_cycle() moves everything on by its dots, and behind that the access happens.  So a read finds
 * the machine as it is at the end of its M-cycle, and a write counts from there on.  The sheets count in the same way
 * where they say nothing else.
 *
 * Two versions.  The simple one goes forward M-cycle by M-cycle and draws dot by dot; it is meant to be right and easy
 * to read, and is the judge.  The fast one computes the same lazily: same pictures, same sound, same state at the end
 * of each run, byte for byte.  So whatever a part keeps in gb has one meaning that does not hang on how it was
 * reached; what is only alive in the middle of a line of the picture stays out of gb, because no run ends there.
 *
 * Sources: facts/cpu.md, facts/machine.md, facts/lcd.md, facts/sound.md, facts/cartridges.md, which name theirs.
 * No source of an emulator was read for it.
 */
#ifndef GB_H
#define GB_H
#include <stdint.h>

enum { GB_HZ = 4194304, DOTS_LINE = 456, LINES_SHOWN = 144, LINES = 154, DOTS_FRAME = DOTS_LINE * LINES };
enum { GB_WIDTH = 160, GB_HEIGHT = 144 };
#define SRAM_MOST 0x20000

/* ---------------------------------------------------------------- the state */

/* the processor.  A pair and its halves are the same two bytes of memory, low byte first */
typedef struct {
	union {
		struct { uint8_t f, a, c, b, e, d, l, h; };
		struct { uint16_t af, bc, de, hl; };
	};
	uint16_t sp, pc;
	uint8_t ime;		/* interrupts are allowed */
	uint8_t ei;		/* the last instruction was EI: they are, from the end of the next one on */
	uint8_t halted;		/* HALT_... */
	uint8_t spare;
	uint16_t wait;		/* SPEED, WAKE: M-cycles to go */
} sm83_t;
/* What the processor does when it does not go from one instruction to the next (facts/cpu.md, 9 to 11):
 * NEW: HALT was done, and in the next M-cycle it will look whether an interrupt waits; YES: it sleeps; SPEED: it waits
 * for the other speed; STOP: everything stands still; WAKE: it comes back from there; LOCKED: an operation byte that
 * does not exist, for good */
enum { HALT_NO, HALT_NEW, HALT_YES, HALT_SPEED, HALT_STOP, HALT_WAKE, HALT_LOCKED };

/* interrupts, as bits of FF0F and FFFF */
enum { INT_VBLANK = 1, INT_STAT = 2, INT_TIMER = 4, INT_SERIAL = 8, INT_PAD = 16 };

/* the picture chip: lcd.c */
typedef struct {
	uint8_t lcdc, stat, scy, scx, ly, lyc, bgp, obp[2], wy, wx;	/* FF40-FF4B as read; stat: bits 3-6 only */
	uint8_t vbk;			/* CGB: the bank of 8000-9FFF, 0 or 1 */
	uint8_t bgpi, obpi;		/* CGB: where the palettes are read and written, with bit 7 */
	uint8_t opri;			/* CGB: 1: sprites by their place on the line, as on the DMG */
	uint8_t mode;			/* as STAT shows it */
	uint8_t same;			/* LY = LYC, as STAT shows it */
	uint8_t level;			/* the line to the STAT interrupt: it asks when this becomes 1 */
	uint8_t line;			/* the line under way, 0-153 (ly is 0 in most of line 153) */
	uint8_t first;			/* the first picture since the LCD was switched on: the screen stays white */
	uint8_t window_on;		/* WY was reached in this picture */
	uint8_t window_line;		/* the line of the window that comes next */
	uint8_t objects;		/* what the search has found in this line so far: how many, and number in OAM, Y, X of */
	uint8_t object_n[10], object_y[10], object_x[10];	/* each.  All 0 from its last pixel to the next search */
	uint8_t spare;
	uint16_t dot;			/* of the line under way.  LCD off: line, dot and mode are 0 */
	uint8_t bgp_ram[64], obp_ram[64];	/* CGB: the palettes, 8 of 4 colours, the lower byte first */
} lcd_t;

/* a channel of the sound chip, and the chip: sound.c alone knows what is in it */
#include "sound.h"

/* what the cartridge can change: cart.c alone knows what is in it */
#include "cart.h"

typedef struct {
	/* memory first: when the block lies at a round address, these do, too */
	uint8_t wram[0x8000];		/* C000-CFFF is the first 4 KiB, D000-DFFF bank gb.svbk (DMG: 1) */
	uint8_t vram[0x4000];		/* two banks; DMG: the first */
	uint8_t high[0x100];		/* FF80-FFFE at the same place; the rest is not used and 0 */
	uint8_t oam[0xa0];		/* FE00-FE9F */

	sm83_t cpu;
	uint32_t clock;			/* how far the processor is, and with it everything that is not behind */
	uint32_t run_end;		/* when the present run should end: see gb_frame() */
	uint8_t cgb;			/* this is a CGB */
	uint8_t fast;			/* CGB: double speed */
	uint8_t speed_asked;		/* CGB: bit 0 of FF4D */
	uint8_t svbk;			/* CGB: FF70 as written, 0-7.  0 means bank 1 */
	uint8_t iflag, ie;		/* FF0F (5 bits), FFFF (8 bits) */

	/* the counter that DIV is the upper half of, and the timer */
	uint16_t div;			/* goes up by 4 in each M-cycle */
	uint8_t tima, tma, tac;
	uint8_t reload;			/* TIMA ran over: 1 in the M-cycle in which it is 0, 2 in the one that loads it */

	/* the serial port: nobody is at the other end */
	uint8_t sb, sc;
	uint8_t falls;			/* of bit 7 of div (fast clock: bit 2), two for each bit, still to come; 0: none */

	/* the controller */
	uint8_t pressed;		/* PAD_... of the run under way */
	uint8_t p1;			/* bits 4 and 5 of FF00 as written */
	uint8_t p1_low;			/* its lower four bits as the interrupt saw them last */
	uint8_t p1_wait;		/* M-cycles until it sees them again after a write to FF00; 0: not waiting */

	/* DMA for the sprites (FF46) */
	uint8_t dma;			/* FF46 as written */
	uint8_t dma_from;		/* FF46 of the one that runs or ran last */
	uint8_t dma_at;			/* the byte it copied in the M-cycle just done, 1-160; 161: none runs */
	uint8_t dma_wait;		/* M-cycles until a new one copies its first byte; 0: none waits */
	uint8_t dma_bus;		/* the byte copied last, which the processor finds on that bus */

	/* CGB: HDMA and GDMA (FF51-FF55) */
	uint8_t hdma_on;		/* a block goes in each HBlank */
	uint8_t hdma_left;		/* FF55: blocks still to go, less one; or what was written to stop it */
	uint8_t hdma_due;		/* the next block: 1: now, 2: behind one more M-cycle of the processor, 0: not yet */
	uint16_t hdma_from, hdma_to;	/* the next addresses */

	uint8_t rp;			/* CGB: FF56 */
	uint8_t odd[4];			/* CGB: FF72-FF75 */
	uint8_t spare[2];

	lcd_t lcd;
	snd_t snd;
	board_t board;

	uint8_t sram[SRAM_MOST];	/* a state holds only as much as the cartridge has */
} gb_t;
extern gb_t gb;

/* is it clock t already, or later? */
static inline int gb_past(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }
/* dots of an M-cycle */
static inline unsigned gb_dots(void) { return gb.fast ? 2 : 4; }

/* ---------------------------------------------------------------- the machine (machine.c) */

void gb_power(void);			/* as the boot program leaves the machine; cart_load() was before */
void gb_reset(void);			/* the same, but the battery memory and the clock of the cartridge stay */
/* One run: what is shown as one picture and heard as one piece of sound.  Runs follow each other every DOTS_FRAME dots
 * on average (gb.run_end is moved on by so much each time), so that the sound neither runs dry nor piles up, but each
 * one ends at the begin of the vertical blank if there is one less than half a picture away from there:
 * - LCD on: behind the instruction in which the vertical blank began, if gb.clock is at run_end - DOTS_FRAME / 2 or
 *   later;
 * - LCD on, and gb.clock at run_end or later: behind an instruction in which a new line began, if the next vertical
 *   blank is more than half a picture away, and not behind dot 80 of a line that is shown;
 * - LCD off: behind the first instruction that ends at run_end or later;
 * - in STOP mode, where the time stands still: at once, or when the line under way is over, if it is at dot 80 or later.
 * An M-cycle of HALT and the way into an interrupt count as instructions.  So with the LCD on all the time every run is
 * exactly one picture.  No run ends in the middle of a picture that will be shown: only in the first one after the LCD
 * was switched on, which the screen does not show, and there at the begin of a line */
void gb_frame(void);
int gb_fits(const void *state);		/* may these bytes be copied to gb?  Nothing in it may lead outside of a table */
void gb_loaded(void);			/* they were: what is outside of it has to be made anew */
extern void (*gb_trace)(void);		/* called before each instruction, if set */

/* machine.c, for the simple version: an M-cycle of everything but the processor; an access without its time */
void gb_cycle(void);
uint8_t gb_read(uint16_t a);
void gb_write(uint16_t a, uint8_t v);
/* lcd.c tells the machine, for HDMA: mode 0 of a line that is shown has lasted for one dot; or: the LCD was switched off */
void gb_hblank(void);

enum { PAD_RIGHT = 1, PAD_LEFT = 2, PAD_UP = 4, PAD_DOWN = 8, PAD_A = 16, PAD_B = 32, PAD_SELECT = 64,
       PAD_START = 128 };

/* ---------------------------------------------------------------- the cartridge (cart.c), in both versions */

typedef struct {
	uint8_t *rom;			/* the program, filled up to whole banks of 16 KiB, a power of two of them */
	uint32_t size, mask;		/* bytes of that, and size - 1 */
	uint32_t sram_size;		/* bytes of gb.sram that the cartridge has, 0: none */
	uint8_t battery;		/* they are kept: offered as a save file */
	uint8_t clock;			/* it has a clock that is kept (RTC_BYTES) */
	uint8_t cgb;			/* the game is for the CGB */
	uint8_t board;			/* BOARD_...: cart.c */
	char title[17];
} cart_t;
extern cart_t cart;

/* file: the plain file, size bytes; room: CART_ROOM(size) bytes, taken by the caller at a round address, where the
 * program goes.  NULL, or why it cannot be played */
static inline uint32_t cart_room(uint32_t size)
{
	uint32_t n = 0x8000;

	while (n < size && n < 0x1000000)
		n *= 2;
	return n;
}
#define CART_ROOM(size) cart_room((uint32_t)(size))
const char *cart_load(const uint8_t *file, uint32_t size, uint8_t *room);
void cart_power(void);			/* the registers of the board; not the battery memory, not the clock */
void cart_first(void);			/* battery memory and clock as in a new cartridge */
uint8_t cart_read(uint16_t a);		/* 0000-7FFF and A000-BFFF */
void cart_write(uint16_t a, uint8_t v);	/* the same addresses */
/* For a fast version.  Where the 4 KiB from a on (0000, 1000, ... 7000, A000, B000) lie now, if each byte can be read
 * there as it is, else NULL; and the same for A000 and B000 if bytes can also be written there as they are.  Only
 * cart_write() changes these */
const uint8_t *cart_plain(uint16_t a);
uint8_t *cart_plain_ram(uint16_t a);
/* What a write to a (0000-7FFF) can have moved of it.  Each of the three is in one piece, so its first 4 KiB say where
 * the others are; only if CART_PIECES is set each 4 KiB has to be asked for.  One game writes there 700 times a picture */
enum { CART_LOW = 1, CART_HIGH = 2, CART_RAM = 4, CART_PIECES = 8 };	/* 0000-3FFF, 4000-7FFF, A000-BFFF */
unsigned cart_moves(uint16_t a);
/* The clock goes with gb.clock.  The save file holds what the core before this one wrote: see cart.c */
enum { RTC_BYTES = 8 };
void cart_clock_out(uint8_t file[RTC_BYTES], int64_t now);	/* now: seconds of the player's clock */
void cart_clock_in(const uint8_t file[RTC_BYTES], int64_t now);
void cart_run(void);			/* once behind each run: so that no clock that is kept gets too old */
extern uint8_t cart_changed;		/* the battery memory has changed.  Only for a cartridge with a clock: cart.c then
					 * gives no cart_plain_ram(), so that each byte comes by */

/* ---------------------------------------------------------------- the picture chip */

void lcd_power(void);
uint16_t lcd_rgb(unsigned colour);	/* a colour of the CGB, 15 bits, as RGB565 on our screen (lcd_rgb.c) */
extern const uint16_t lcd_grey[4];	/* the four of the DMG */
/* The simple version, lcd.c: */
void lcd_step(unsigned dots);		/* goes on by so many dots */
uint8_t lcd_read(uint16_t a);		/* FF40-FF4B but FF46, FF4F, FF68-FF6C, and 8000-9FFF and FE00-FEFF */
void lcd_write(uint16_t a, uint8_t v);	/* as the processor finds them at this dot: they can be closed */
/* But: lcd_write() of FF40-FF4B is called instead of lcd_step() for this M-cycle: it goes on by its gb_dots() dots, and
 * the new value counts from that dot among them from which it does in the chip (gb.clock is the end of the M-cycle) */
/* gb.lcd was set from outside to a dot below 80 of a line that is shown, or to any other line: lcd_step() goes on there.
 * So the fast version can have a line drawn dot by dot.  Nobody else needs it */
void lcd_fresh(void);
/* gb_picture: RGB565.  It has the last picture that the screen showed: what lcd.c draws meanwhile is behind it.  The
 * painter may write over the 8 dots in front of each line and behind it; those between two lines are the same */
extern struct __attribute__((aligned(16))) gb_shown { uint16_t before[8], dots[GB_HEIGHT][GB_WIDTH + 8]; } gb_shown;
#define gb_picture (gb_shown.dots)
extern uint8_t gb_new;			/* gb_picture has changed in this run; whoever shows it sets it to 0 */
extern uint8_t gb_blind;		/* set it before a run, and its picture is not drawn; the machine does not notice */

/* ---------------------------------------------------------------- the sound */

/* 32,000 samples a second: 125 for each 16,384 dots, in one channel (half of left and right together).  The sound
 * chip is behind, and brought up to a clock when somebody touches it.  now: gb.clock */
#define SOUND_MOST 1024
extern int16_t gb_sound[SOUND_MOST];
extern unsigned gb_sounds;		/* whoever takes them sets it to 0 */
void sound_power(void);
uint8_t sound_read(uint16_t a, uint32_t now);	/* FF10-FF3F; CGB also FF76, FF77 */
void sound_write(uint16_t a, uint8_t v, uint32_t now);
void sound_step(uint32_t now);		/* the bit of DIV that the sequencer hangs on went from 1 to 0 */
void sound_to(uint32_t clock);		/* everything up to there is done, and its samples are in gb_sound */
void sound_loaded(void);
#endif
