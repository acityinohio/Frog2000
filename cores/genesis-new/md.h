/* SPDX-License-Identifier: MIT
 *
 * md.h: the state of the machine and what its parts ask of each other.
 *
 * One core for three machines: Genesis (Mega Drive), Master System and Game Gear.  The Genesis has the processor, the
 * sound chip and most of the picture chip of the other two inside.
 *
 * Everything that changes while a game runs is in one block (md) without pointers: a save state is a copy of it.  What
 * can be computed from the block or from the cartridge lies outside.
 *
 * Memory.  The 68000 keeps the upper byte of a word first, our processor the lower one, and it has no instruction that
 * turns bytes round.  So program, work memory and picture memory of the Genesis are kept as words in OUR order: a word
 * is read as it is, the byte with the address a lies at a ^ 1, a long word is two words.  DMA is a plain copy this way.
 * What belongs to the Z80 (its memory, all memory of the two small machines) is kept as plain bytes.
 *
 * Time.  There is one clock, the master clock: 53,693,175 Hz with 60 pictures a second, 53,203,424 with 50.  md.clock
 * counts it since power on and runs over; only differences count (md_past()).  The 68000 has 7 of it for a clock, the
 * Z80 15.  A clock that is kept for later (md.vdp.busy, md.bus_end, md.pad[].since, ...) must not get older than some
 * seconds, or it looks as if it lay ahead: who keeps one moves it on once in each picture when it has passed.
 *
 * Who runs when.  The first processor leads, md.clock is where it is.  Everything else is behind and is brought up to
 * that clock when it is touched, or when something can happen: vdp_to(), sound_to(), and for the Z80 of the Genesis
 * z80_to().  The machine brings the Z80 up before the 68000 reads something of its side (A00000-A0FFFF), before it
 * writes to the registers of the cartridge (A13000-A130FF), and when the picture is over.  What it writes to that side,
 * to the bus request, the reset or the sound chip in the picture chip waits in a list with its clock, and the Z80 finds
 * it at that clock.  So the Z80 runs in slices of up to a picture, and a fast version can reach the same result
 * exactly.  Once the Z80 has reached anything but plain program and the PSG over the bus of the 68000 (md.z80_near),
 * writes bring it up, too, and while its window shows something else than plain program, it comes up at the start of
 * each line.  md_fine brings it up behind each instruction of the 68000.  That is an aid for tests: if something
 * comes out differently with it, a place is missing in the list above.
 *
 * Sources: facts/machine.md, facts/vdp.md, facts/sms.md, facts/fm.md, which name theirs.
 * No source of an emulator was read for it.
 */
#ifndef MD_H
#define MD_H
#include <stdint.h>
#include "m68k.h"
#include "z80.h"

enum { MCLK_NTSC = 53693175, MCLK_PAL = 53203424 };
enum { MCLK_68K = 7, MCLK_Z80 = 15, MCLK_LINE = 3420, MCLK_PSG = 15 * 16, MCLK_FM = 7 * 6 * 24 };

#define SRAM_MOST 0x10000
#define LINES_MOST 240

/* ---------------------------------------------------------------- the state */

typedef struct {
	uint16_t data;
	uint16_t at, old;		/* for VRAM: the word it goes to (address / 2), and what was there */
	uint8_t places;			/* accesses that it takes: 2 for VRAM, else 1 */
	uint8_t pad;
} fifo_t;

/* the picture chip */
typedef struct {
	uint32_t line_at;		/* md.clock when the present line began (Genesis: when the V counter stepped) */
	uint32_t next;			/* when something happens next */
	uint32_t busy;			/* the clock at which the fill or copy under way ends */
	uint16_t line;			/* since the top of the picture: 0 is the first one shown */
	uint8_t event;			/* what happens at next */
	uint8_t frame_done;		/* the last line of the picture is drawn */
	uint8_t reg[24];
	uint16_t addr;			/* where the ports read and write */
	uint8_t code;			/* CD4-0 */
	uint8_t half;			/* the first word of a command is there */
	uint8_t hint, vint;		/* interrupts that wait */
	uint8_t lines_left;		/* the counter of the line interrupt */
	uint8_t field;			/* interlace: 1 in the second picture of two */
	uint8_t over, hit;		/* sprites: too many, two on one dot; until the status is read */
	uint8_t fifo_at, fifo_n;	/* where the next word goes, how many still wait */
	uint16_t ahead;			/* the word that was read in advance */
	uint32_t ahead_at;		/* md.clock when that word is there */
	uint32_t fifo_next;		/* md.clock when the oldest word that waits is written; 0 if none does */
	uint32_t switched_at;		/* md.clock when the 68000 notices that an interrupt was switched on */
	uint8_t fill;			/* a fill waits for its value */
	uint8_t switches;		/* until then: which were on before: 0x20 frame, 0x10 line */
	uint8_t masked;			/* sprites: the line before used all its cells (1), or was not shown (2) */
	uint16_t hv;			/* the counters, as long as register 0 holds them */
	uint16_t scroll[2];		/* horizontal scroll of A and B, as it was read for the present line */
	fifo_t fifo[4];
	uint16_t cram[64];		/* 0000bbb0ggg0rrr0; Master System: 00bbggrr, Game Gear: 0000bbbbggggrrrr */
	uint16_t vsram[64];		/* 40 are shown */
	uint16_t sat[80][2];		/* the chip's own copy of the first two words of each sprite */
	uint8_t scroll_y;		/* Master System: register 9 as it was at the top of the picture */
	uint8_t latch;			/* Master System: the lower half of a colour of the Game Gear */
	uint8_t scroll_x;		/* Master System: register 8 as it was when the line began */
	uint8_t lines;			/* height of the picture under way: 224, 240, Master System also 192 */
	uint8_t flags;			/* Master System: the sprites of the line under way, as bits of the status */
	uint8_t pad[3];
} vdp_t;

/* the small sound chip */
typedef struct {
	uint16_t tone[4];		/* 10 bits; [3]: the lower three bits are the noise */
	uint16_t count[4];
	uint16_t shift;			/* of the noise */
	uint8_t volume[4];		/* 0 loud ... 15 off */
	uint8_t high;			/* a bit for each output that is up */
	uint8_t chosen;			/* the register that the next data byte goes to */
	uint8_t stereo;			/* Game Gear port 06 */
	uint8_t pad[3];
	int32_t now;			/* sound.c: what the last step gave, left and right together */
	int32_t steady;			/* sound.c: the part of the whole sound that does not move, times 1024 */
} psg_t;

/* the FM chip: fm.c alone knows what is in it, and defines it in fm.h */
#include "fm.h"

/* a controller port */
typedef struct {
	uint8_t data, control;		/* as they were written */
	uint8_t send, serial;		/* the serial registers: only kept */
	uint8_t steps;			/* six buttons: how often TH went down, 0 to 3 and from 0 again */
	uint8_t pad[3];
	uint32_t since;			/* md.clock when TH changed last */
} pad_t;

/* what the cartridge can change */
typedef struct {
	uint8_t bank[8];		/* Genesis: A130F1, F3, ... FF; else [0] is FFFC, [1] the 4000 of Codemasters */
	uint16_t page[6];		/* small machines: which 8 KiB of the program lie at 0000, 2000, ... A000 */
	uint8_t mirrored;		/* Janggun: bit 0 for 4000-7FFF, 1 for 8000-BFFF: bits in reverse order */
	/* the EEPROM */
	uint8_t sda, scl;		/* its two wires, as the program drives them */
	uint8_t out;			/* 0: the chip pulls SDA down */
	uint8_t stage;			/* what it waits for: cart.c */
	uint8_t bits;			/* clocks since the byte began */
	uint8_t shift;
	uint8_t pad;
	uint16_t at;			/* its address counter */
	uint8_t spare[2];
} board_t;

typedef struct {
	/* memory first: when the block lies at a round address, these do, too */
	uint16_t ram[0x8000];		/* Genesis: FF0000 */
	uint16_t vram[0x8000];		/* Genesis: words.  Master System: ((uint8_t *)md.vram)[address], 16 KiB */
	uint8_t zram[0x2000];		/* Genesis: the memory of the Z80.  Master System, Game Gear: C000-DFFF */

	m68k_t cpu;
	z80_t z80;
	uint32_t clock;			/* how far the first processor is (Genesis: 68000, else: Z80) */
	uint32_t z80_clock;		/* Genesis: how far the Z80 is */
	uint32_t sound_clock;		/* how far the sound is: always a multiple of MCLK_FM since power on */
	uint32_t psg_clock;		/* and the PSG, a multiple of MCLK_PSG */
	uint16_t detours;		/* how often the Z80 went over the bus of the 68000 in this picture */
	uint16_t stolen;		/* what the 68000 loses in each line for those in the picture before, in md.clock */

	uint8_t z80_bus;		/* A11100: the 68000 has the bus of the Z80 */
	uint8_t z80_reset;		/* A11200: the Z80 is held in reset */
	uint8_t z80_int;		/* its interrupt line: vdp.c sets it and z80_int_end with the frame interrupt */
					/* and it counts for the MCLK_LINE clocks before z80_int_end */
	uint8_t z80_near;		/* the Z80 has reached more than plain program and the PSG over that bus: machine.c */
	uint16_t z80_bank;		/* the upper 9 bits of the window */
	uint16_t open_bus;		/* bits that nobody drives: machine.c sets it before vdp_read(), cart_read() */
	uint32_t z80_int_end;
	uint32_t bus_end;		/* when the last DMA gives the bus of the 68000 back */
	pad_t pad[3];
	uint16_t pressed[2];		/* PAD_... of the picture under way */
	uint8_t ports[8];		/* [0] 3E, [7] 3F; Game Gear: [1]-[6] are 01-06 */
	uint8_t pause;			/* Master System: the button was down */
	uint8_t spare[3];

	board_t board;
	vdp_t vdp;
	psg_t psg;
	fm_t fm;

	uint8_t sram[SRAM_MOST];	/* a state holds only as much as the cartridge has; plain bytes */
} md_t;
extern md_t md;

/* is it clock t already, or later? */
static inline int md_past(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

/* ---------------------------------------------------------------- the cartridge (cart.c) */

enum { GENESIS, MASTER_SYSTEM, GAME_GEAR };
typedef struct {
	uint16_t *rom;			/* Genesis: words in our order; else plain bytes behind the same pointer */
	uint32_t size, mask;		/* bytes, whole chips; mask: the next power of two less one */
	uint32_t plain;			/* Genesis: below this address there is only the program, rom[address >> 1] */
	uint32_t sram_from, sram_to;	/* Genesis: addresses of the battery memory, both inclusive */
	uint32_t sram_size;		/* bytes in md.sram that are used, 0: none */
	uint8_t machine;
	uint8_t pal, overseas;		/* 50 pictures a second; not Japan */
	uint8_t first_chip;		/* Master System: made for the first picture chip (sms.md 7.14) */
	uint8_t battery;		/* the memory is offered as a save file: always, if there is some */
	uint8_t sram_lanes;		/* 1: odd bytes only, 2: even bytes only, 3: both */
	uint8_t switched;		/* Genesis: A130F1 chooses between battery memory and program */
	uint8_t board;			/* how the program is reached: cart.c */
	uint8_t eeprom, wires;		/* Genesis: which serial memory (0: none), and how it is connected: cart.c */
	uint8_t jcart;			/* Genesis: two more sockets for pads at 380000 */
	uint8_t six_buttons;		/* a pad with six buttons */
} cart_t;
extern cart_t cart;

/* file: the plain file, size bytes; room: at least size + 512 KiB, taken by the caller at a round address, where the
 * program goes; machine: what the name of the file says.  NULL, or why it cannot be played */
const char *cart_load(const uint8_t *file, uint32_t size, uint16_t *room, unsigned machine);
void cart_power(void);
uint16_t cart_read(uint32_t a);			/* Genesis, 000000-9FFFFF, a word */
void cart_write(uint32_t a, uint16_t v, unsigned lanes);	/* lanes: 1 lower byte (odd address), 2 upper, 3 both */
void cart_port(uint32_t a, uint8_t v);		/* A13000-A130FF */
/* Genesis: the 512 KiB around an address, if there is only the program now (cart_port() can change it), else NULL.
 * One word can be something else all the same: *hole is its address, or FFFFFFFF */
const uint16_t *cart_piece(uint32_t a, uint32_t *hole);
uint8_t cart_sms_read(uint16_t a);		/* Master System and Game Gear, 0000-BFFF */
void cart_sms_write(uint16_t a, uint8_t v);	/* 0000-FFFF: the registers lie in the work memory, too */
/* For a fast version: where the 8 KiB from window * 0x2000 on lie now, if they can be read as they are, else NULL.  The
 * first 1 KiB can be something else, and has its own.  Only cart_sms_write() changes these */
const uint8_t *cart_sms_window(unsigned window);
const uint8_t *cart_sms_first(void);

/* ---------------------------------------------------------------- the machines */

/* machine.c: the Genesis.  sms.c: the two small ones.  Both run until md.vdp.frame_done */
void md_power(void);				/* chooses by cart.machine */
void md_reset(void);				/* the button, or for the Game Gear power on */
void md_frame(void);				/* until the last line of the picture is drawn: md.vdp.frame_done */
extern uint8_t md_fine;				/* an aid for tests, 0 as it comes: see the head of this file */
int md_fits(const void *state);			/* may these bytes be copied to md? */
void md_loaded(void);				/* they were: what is outside of it has to be made anew */
extern void (*md_trace)(void);			/* called before each instruction of the first processor, if set */
extern void (*md_trace_z80)(void);

void genesis_power(void), genesis_reset(void), genesis_frame(void);
void sms_power(void), sms_reset(void), sms_frame(void);

uint16_t md_word(uint32_t a);			/* Genesis: what a DMA finds at an address, without time */
void z80_to(uint32_t clock);			/* Genesis: the Z80 up to this clock, unless it is stopped */
void bus_taken(uint32_t from, uint32_t to);	/* vdp.c: DMA has the bus of the 68000: the Z80 waits at its window */

/* ---------------------------------------------------------------- the picture chip (vdp.c: Genesis) */

void vdp_power(void);
void vdp_to(uint32_t clock);			/* does all that happens up to this clock */
uint16_t vdp_read(unsigned port);		/* Genesis: 0-1E, words */
void vdp_write(unsigned port, uint16_t v);	/* moves md.clock on when the 68000 has to wait; not for the PSG */
unsigned vdp_level(void);			/* the interrupt for the 68000: 0, 4, 6 */
void vdp_taken(unsigned level);
uint32_t vdp_stop(void);			/* for a fast version: when the 68000 can next notice something */
uint32_t vdp_same(unsigned bits);		/* behind vdp_read() of the status: until when these bits stay */
void vdp_loaded(void);				/* after a state was loaded: only md_loaded() calls it, and tests */
/* vdp_stop(), behind vdp_to(md.clock), is the next clock at which the 68000 or the Z80 can notice something without
 * asking.  Until then nobody has to call vdp_to(): vdp_read(), vdp_write() and vdp_taken() do it themselves if they
 * have to, and the frame interrupt is among those clocks, so z80_to() does not need it before.  (An access of an
 * instruction that is over that clock already does: the Z80 has to find its interrupt.)  Both answers, that and the one
 * of vdp_level(), stay until the clock has come, as long as vdp_news is 0; vdp_stop() sets it back.  When an interrupt
 * has come or the picture is over it is not 0 either, so behind a word that the 68000 waited for it is enough to look
 * there */
extern uint8_t vdp_news;
/* What vdp.c tells the one who draws (below), in the order in which it happens:
 * - picture_line() for each line once, but for many lines at once if nothing has changed between them: md.vdp.line,
 *   line_at, next, event and lines_left can be those of another line meanwhile, and md_lines is right with the last
 *   line;
 * - a register if a bit changes that is for the picture (vdp.c: counts), a colour, a word of VSRAM or a single word of
 *   VRAM if it becomes another one, words that come behind each other in one call, also those that stay the same.  A
 *   word of VRAM is also told if only the chip's own copy of the sprites becomes another one with it (md.vdp.sat);
 * - painter_flags() if a line was drawn since the last time.  md.vdp.over and hit are only looked at behind it */

/* the same chip in the small machines (vdp4.c); it uses the same block, md.vdp */
void vdp4_power(void);
void vdp4_to(uint32_t clock);
uint8_t vdp4_read(unsigned port);		/* 0 data, 1 control, 2 V counter, 3 H counter */
void vdp4_write(unsigned port, uint8_t v);	/* 0 data, 1 control */
int vdp4_interrupt(void);
void vdp4_latch(void);				/* the H counter is held (light gun, port 3F) */
void vdp4_loaded(void);
/* For a fast version, behind vdp4_to(md.clock): the next clock at which the Z80 can notice something without asking, an
 * interrupt that is allowed or the end of the picture.  Nobody has to call vdp4_to() before, as long as registers 0 and
 * 1 stay: vdp4_read() and vdp4_write() do it themselves */
uint32_t vdp4_stop(void);
/* behind vdp4_read(1): until this clock another one reads 1F, and does nothing, if nobody writes */
uint32_t vdp4_quiet(void);
/* also behind vdp4_to(md.clock): the clock at which the next line is drawn.  Before it somebody else can write a byte
 * to the video memory as vdp4_write() does, if it says so as painter4_vram() does */
uint32_t vdp4_draws(void);

/* a line of the picture (picture.c for the Genesis, picture4.c for the small ones; vdp.c and vdp4.c call them): draws
 * line y as it is now, and sets md.vdp.over, hit, masked (picture4.c: flags), also when nobody looks (md_blind) */
#ifndef FAST_PICTURE
void picture_line(unsigned y);
void picture4_line(unsigned y);
#endif
/* md_picture: 0000bbbbggggrrrr, Genesis: 15 steps (shadow, normal, highlight).  The painter's lines are 16 dots longer:
 * there and in front of the first line is room for cells that stick out.  They are never shown */
#ifdef FAST_PICTURE
extern struct md_shown { uint16_t before[8], dots[LINES_MOST][336]; } md_shown;
#define md_picture (md_shown.dots)
#else
extern uint16_t md_picture[LINES_MOST][320];
#endif
extern uint16_t md_width, md_lines;		/* of the picture that is done */
extern uint8_t md_blind;			/* set it, and nothing is drawn; the machine does not notice */
extern uint16_t md_rgb[3][16];			/* what the steps of red, green and blue are on the screen: whoever shows it */
/* With FAST_PICTURE painter.c takes the place of picture.c, and md_picture has the colours of the screen:
 * the sum of its md_rgb[0][red], [1][green] and [2][blue].  Set these before the first picture, and call
 * painter_loaded() if they change later.  Then picture_line() only notes that a line is due, and vdp.c says what
 * changes, before it does: the picture is drawn when it is over.  md_blind may only become another while no line
 * waits: behind painter_finish(), or if no line has come since */
#ifdef FAST_PICTURE
#define PICTURE(call) call
void painter_register(unsigned r, uint8_t value);
void painter_colour(unsigned i, uint16_t value);	/* a word of CRAM */
void painter_vscroll(unsigned i, uint16_t value);	/* a word of VSRAM */
void painter_finish(void);			/* md_picture has all lines so far, and md.vdp.over, hit, masked are right */
void painter_loaded(void);			/* all may be another: power on, or a state was loaded */
/* what is only for painter.c, but quicker from here */
extern struct painter_due {
	uint32_t scroll[LINES_MOST];		/* md.vdp.scroll of each line */
	uint32_t moved[LINES_MOST / 32 + 1];	/* a bit for each line that has another one than in the last picture */
	uint32_t written[64];			/* a bit for each 32 bytes of VRAM: written since the painter looked */
	uint16_t from, to;			/* the lines from <= y < to wait */
	uint16_t flags_to;			/* the lines before this one are in md.vdp.over and hit */
	uint8_t any_written;			/* written[] says something */
} painter_due;
void painter_begin(unsigned y);
void painter_flags_to(void);
void painter_vram_waits(unsigned at, unsigned n);
static inline void picture_line(unsigned y)
{
	const uint32_t scroll = md.vdp.scroll[0] | (uint32_t)md.vdp.scroll[1] << 16;

	if (y != painter_due.to)
		painter_begin(y);
	if (painter_due.scroll[y] != scroll) {
		painter_due.scroll[y] = scroll;
		painter_due.moved[y >> 5] |= 1u << (y & 31);
	}
	painter_due.to = (uint16_t)(y + 1);
}
/* md.vdp.over and hit are asked for: they have to be right for all lines so far */
static inline void painter_flags(void)
{
	if (painter_due.flags_to != painter_due.to)
		painter_flags_to();
}
/* n words of VRAM from this one on, over the end of the memory if they reach it */
static inline void painter_vram(unsigned at, unsigned n)
{
	if (painter_due.from != painter_due.to)
		painter_vram_waits(at, n);
	painter_due.any_written = 1;
	for (unsigned i = at >> 4; i <= (at + n - 1) >> 4; i++)
		painter_due.written[i >> 5 & 63] |= 1u << (i & 31);
}
/* painter4.c takes the place of picture4.c in the same way.  vdp4.c says what becomes another, before it does.  Nobody
 * else may write to md_picture: what the last picture showed is not painted again */
void painter4_register(unsigned r, uint8_t value);
void painter4_colour(unsigned i, uint16_t value);	/* a word of CRAM */
void painter4_finish(void);			/* md_picture has all lines so far, and md.vdp.flags, over, hit are right */
void painter4_loaded(void);			/* all may be another: power on, or a state was loaded */
unsigned painter4_next(unsigned y);		/* the first line from y on whose sprites set a flag, or md.vdp.lines */
extern struct painter4_due {
	uint16_t from, to;			/* the lines from <= y < to are not painted */
	uint16_t flags_to;			/* the lines before this one are in md.vdp.flags, over and hit */
	uint8_t scroll[LINES_MOST];		/* md.vdp.scroll_x of each line */
	uint8_t part[512] __attribute__((aligned(4)));	/* for each 32 bytes of VRAM: */
} painter4_due;
enum { MADE = 1, MADE_TURNED = 2,		/* the painter has the pattern in its own form, and mirrored */
	SEEN = 4,				/* what it knows about the sprites is from here */
	CHANGED = 8 };				/* they were written since the painter looked last */
void painter4_begin(unsigned y);
void painter4_flags_to(void);
void painter4_vram_waits(unsigned at);
static inline void picture4_line(unsigned y)
{
	if (y != painter4_due.to)
		painter4_begin(y);
	painter4_due.scroll[y] = md.vdp.scroll_x;
	painter4_due.to = (uint16_t)(y + 1);
}
/* the same for n lines from y on */
static inline void painter4_lines(unsigned y, unsigned n)
{
	if (y != painter4_due.to)
		painter4_begin(y);
	painter4_due.to = (uint16_t)(y + n);
	for (; n--; y++)
		painter4_due.scroll[y] = md.vdp.scroll_x;
}
/* md.vdp.over and hit are asked for: they have to be right for all lines so far */
static inline void painter4_flags(void)
{
	if (painter4_due.flags_to != painter4_due.to)
		painter4_flags_to();
}
static inline void painter4_vram(unsigned at)	/* a byte of VRAM */
{
	if (painter4_due.from != painter4_due.to || painter4_due.part[at >> 5] & SEEN)
		painter4_vram_waits(at);
	painter4_due.part[at >> 5] = CHANGED;
}
#else
#define PICTURE(call) ((void)0)
#endif

/* ---------------------------------------------------------------- the sound */

/* What the machine uses.  now is the clock of the processor that asks.  The Z80 ends its instruction before the 68000
 * goes on, so it can be some clocks earlier than the one before */
void sound_power(void);
void sound_fm(unsigned port, uint8_t v, uint32_t now);	/* the FM chip: 0 address, 1 data, 2 address of the upper half, 3 data */
uint8_t sound_fm_read(unsigned port, uint32_t now);
uint32_t sound_fm_same(uint32_t now);		/* reads give the same as now until this clock (which is not one of them), if
						 * nobody writes; behind sound_fm_read(..., now).  With the clock that came out it
						 * can be asked once more: if that was only the end of "busy", it says until when
						 * the flags of the timers stay, else the same again */
/* Both at once, for the Z80 in assembly, which keeps what comes out.  A sound side can leave it out: z80_mips.h has
 * one that asks the two above.  What it builds on: a write of data makes the chip busy for 32 * 6 clocks of the 68000
 * from its own clock on, and leaves the flags alone if it is not to $24-$27; a write of an address does nothing to
 * the status */
typedef struct {
	uint32_t most;				/* the caller sets it: "until" is not to be later */
	uint32_t until;				/* so long the flags stay; with 4 added to port also "busy" */
	uint32_t busy;				/* the chip is busy before this clock */
	uint32_t flags;				/* the status without "busy" */
} fm_ask_t;
uint8_t sound_fm_ask(unsigned port, uint32_t now, fm_ask_t *k);	/* the status */
void sound_psg(uint8_t v, uint32_t now);
void sound_fm_reset(uint32_t now);
void sound_to(uint32_t clock);			/* md_sound is there up to a clock */
/* What is behind it.  sound.c calls these, one sample after the other */
void psg_power(void);
void psg_write(uint8_t v);
void psg_steps(unsigned n, int32_t sum[2]);	/* n steps of MCLK_PSG; adds what they give, left and right */
void fm_power(void);
/* the FM chip counts samples; now is the exact clock (busy).  Before both sound_to(now) was called */
void fm_write(unsigned port, uint8_t v, uint32_t now);
uint8_t fm_read(unsigned port, uint32_t now);
uint32_t fm_same(uint32_t now);
void fm_sample(int32_t out[2]);			/* one sample: MCLK_FM.  Full: one channel gives -8192 to 8191 */
#define SOUND_MOST 1200
extern int16_t md_sound[SOUND_MOST][2];		/* the sum of left and right, twice; one for each MCLK_FM */
extern unsigned md_sounds;			/* whoever takes them sets it to 0 */

/* ---------------------------------------------------------------- the controllers (pads.c) */

enum { PAD_UP = 1, PAD_DOWN = 2, PAD_LEFT = 4, PAD_RIGHT = 8, PAD_B = 16, PAD_C = 32, PAD_A = 64, PAD_START = 128,
	PAD_Z = 256, PAD_Y = 512, PAD_X = 1024, PAD_MODE = 2048 };
uint8_t pads_read(unsigned a);			/* A10000-A1001F, the odd bytes: 0-15 */
void pads_write(unsigned a, uint8_t v);
void pads_power(void);
void pads_frame(void);				/* once a picture: md.pad[].since must not get too old */
#endif
