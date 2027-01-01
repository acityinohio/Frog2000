/* SPDX-License-Identifier: MIT
 *
 * machine.c: everything around the processor but the picture chip, the sound chip and the cartridge: memory, the
 * registers, the timer, the serial port, the controller, the DMAs, double speed, interrupts, and the order in which
 * things go on.  The simple version: gb_cycle() moves all of it on by one M-cycle.
 *
 * Numbers in brackets are of facts/machine.md, with c in front of facts/cpu.md.
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include <string.h>
#include "gb.h"

gb_t gb __attribute__((aligned(0x1000)));
void (*gb_trace)(void);

#define CPU gb.cpu
#include "cpu.h"

/* ---------------------------------------------------------------- the timer */

/* the bit of gb.div whose way from 1 to 0 TIMA counts */
static unsigned tap(unsigned tac)
{
	static const uint16_t bit[4] = { 1 << 9, 1 << 3, 1 << 5, 1 << 7 };

	return tac & 4 ? bit[tac & 3] : 0;
}
static void tick(void)
{
	if (!++gb.tima)
		gb.reload = 1;
}

/* the serial port: the bit whose ways from 1 to 0 it counts, two of them for each bit that moves [5.4] */
static unsigned serial_tap(void) { return gb.sc & 2 ? 1 << 2 : 1 << 7; }
static void serial_fall(void)
{
	if (--gb.falls & 1)
		return;
	gb.sb = (uint8_t)(gb.sb << 1 | 1);	/* nobody is there: ones come in [5.8] */
	if (!gb.falls) {
		gb.sc &= 0x7f;
		gb.iflag |= INT_SERIAL;
	}
}

static unsigned sound_tap(void) { return gb.fast ? 0x2000 : 0x1000; }
static uint8_t speed_moves;			/* other_speed() tells the sound chip itself */

/* the counter goes from old to new: who hangs on a bit of it? */
static void div_moves(unsigned old, unsigned new)
{
	const unsigned fell = old & ~new;

	gb.div = (uint16_t)new;
	if (fell & tap(gb.tac))
		tick();
	if (fell & sound_tap() && !speed_moves)
		sound_step(gb.clock);
	if (gb.falls && fell & serial_tap())
		serial_fall();
}

/* ---------------------------------------------------------------- the controller */

static uint8_t pad_low(void)
{
	uint8_t v = 15;

	if (!(gb.p1 & 0x20))
		v &= (uint8_t)~(gb.pressed >> 4);
	if (!(gb.p1 & 0x10))
		v &= (uint8_t)~(gb.pressed & 15);
	return v & 15;
}
static void pad_look(void)
{
	const uint8_t now = pad_low();

	if (gb.p1_low == 15 && now != 15)	/* all four lines together [6.4] */
		gb.iflag |= INT_PAD;
	gb.p1_low = now;
}

/* ---------------------------------------------------------------- memory */

enum { STALE_DMA = 2 };
static uint8_t stale;				/* for machine_fast.c: what lies where is not as it was; 2: a DMA is over */

static uint8_t *wram(uint16_t a)
{
	return &gb.wram[a & 0x1000 ? (unsigned)(gb.svbk ? gb.svbk : 1) << 12 | (a & 0xfff) : a & 0xfffu];
}

/* who is on which bus: 1 the cartridge's, 2 that of the video memory, 3 (CGB) that of the work memory, 0 neither
 * [2.2] */
static unsigned bus(uint16_t a)
{
	if (a >= 0xfe00)
		return 0;
	if ((a & 0xe000) == 0x8000)
		return 2;
	return a >= 0xc000 && gb.cgb ? 3 : 1;
}

/* what a DMA reads; behind DFFF it is the work memory once more on the DMG, the cartridge's on the CGB [7.8, 7.9,
 * 8.5] */
static uint16_t dma_source(uint16_t a) { return a < 0xe000 ? a : (uint16_t)(a - (gb.cgb ? 0x4000 : 0x2000)); }
static uint8_t dma_read(uint16_t a)
{
	a = dma_source(a);
	return a >= 0xc000 ? *wram(a) : (a & 0xe000) == 0x8000 ? gb.vram[gb.lcd.vbk << 13 | (a & 0x1fff)] : cart_read(a);
}

/* The DMA for the sprites has a bus. Does the processor want the same one? And when the cartridge is the source on
 * the CGB, bit 12 of its address goes to the work memory, too [7.11] */
static int dma_runs(void) { return gb.dma_at <= 160; }
static int dma_has(uint16_t *a)
{
	const uint16_t from = dma_source((uint16_t)(gb.dma_from << 8));

	if (!dma_runs() || !bus(*a))
		return 0;
	if (bus(*a) == bus(from))
		return 1;
	if (bus(*a) == 3 && bus(from) == 1)
		*a = (uint16_t)((*a & ~0x1000) | (from & 0x1000));
	return 0;
}

static uint8_t io_read(uint16_t a)
{
	const int c = gb.cgb;

	if (a >= 0xff10 && a < 0xff40)
		return sound_read(a, gb.clock);
	if (a >= 0xff40 && a < 0xff4c && a != 0xff46)
		return lcd_read(a);
	switch (a & 0xff) {
	case 0x00: return 0xc0 | gb.p1 | pad_low();
	case 0x01: return gb.sb;
	case 0x02: return gb.sc | (c ? 0x7c : 0x7e);
	case 0x04: return (uint8_t)(gb.div >> 8);
	case 0x05: return gb.tima;
	case 0x06: return gb.tma;
	case 0x07: return gb.tac | 0xf8;
	case 0x0f: return gb.iflag | 0xe0;
	case 0x46: return gb.dma;
	case 0x4d: return c ? (uint8_t)(gb.fast << 7 | 0x7e | gb.speed_asked) : 0xff;
	case 0x4f: case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: return c ? lcd_read(a) : 0xff;
	case 0x55: return c ? (uint8_t)((gb.hdma_on ? 0 : 0x80) | gb.hdma_left) : 0xff;
	case 0x56: return c ? gb.rp | 0x3e : 0xff;
	case 0x70: return c ? gb.svbk | 0xf8 : 0xff;
	case 0x72: case 0x73: case 0x74: return c ? gb.odd[(a & 0xff) - 0x72] : 0xff;
	case 0x75: return c ? gb.odd[3] | 0x8f : 0xff;
	case 0x76: case 0x77: return c ? sound_read(a, gb.clock) : 0xff;
	case 0xff: return gb.ie;
	default: return 0xff;
	}
}

uint8_t gb_read(uint16_t a)
{
	if (dma_has(&a))
		return gb.dma_bus;
	if (a < 0xfe00)
		return a >= 0xc000 ? *wram(a) : (a & 0xe000) == 0x8000 ? lcd_read(a) : cart_read(a);
	if (a >= 0xff80 && a < 0xffff)
		return gb.high[a & 0xff];
	if (a >= 0xff00)
		return io_read(a);
	return dma_runs() ? 0xff : lcd_read(a);
}

static void hdma_block(void);

static void io_write(uint16_t a, uint8_t v)
{
	const int c = gb.cgb;
	unsigned old;

	if (a >= 0xff10 && a < 0xff40) {
		sound_write(a, v, gb.clock);
		return;
	}
	switch (a & 0xff) {				/* those of the picture chip: cycle() */
	case 0x00:
		gb.p1 = v & 0x30;
		gb.p1_wait = pad_low() == gb.p1_low ? 0 : 2;	/* [6.5] */
		break;
	case 0x01: gb.sb = v; break;
	case 0x02:
		old = gb.falls ? gb.div & serial_tap() : 0;
		gb.sc = v & (c ? 0x83 : 0x81);
		gb.falls = (v & 0x81) == 0x81 ? 16 : 0;
		if (old && gb.falls && !(gb.div & serial_tap()))	/* [5.7] */
			serial_fall();
		break;
	case 0x04: div_moves(gb.div, 0); break;
	case 0x05:
		if (gb.reload != 2)
			gb.tima = v;
		if (gb.reload == 1)
			gb.reload = 0;
		break;
	case 0x06:
		gb.tma = v;
		if (gb.reload == 2)
			gb.tima = v;
		break;
	case 0x07:					/* [4.9] */
		old = gb.div & tap(gb.tac);
		gb.tac = v & 7;
		if (old && !(gb.div & tap(gb.tac)))
			tick();
		break;
	case 0x0f: gb.iflag = v & 0x1f; break;
	case 0x46:
		gb.dma = v;
		gb.dma_wait = 2;
		stale = 1;
		break;
	case 0x4d: if (c) gb.speed_asked = v & 1; break;
	case 0x4f: stale = 1; /* fall through */
	case 0x68: case 0x69: case 0x6a: case 0x6b: case 0x6c: if (c) lcd_write(a, v); break;
	case 0x51: gb.hdma_from = (uint16_t)((gb.hdma_from & 0xff) | v << 8); break;
	case 0x52: gb.hdma_from = (uint16_t)((gb.hdma_from & 0xff00) | (v & 0xf0)); break;
	case 0x53: gb.hdma_to = (uint16_t)((gb.hdma_to & 0xff) | v << 8); break;
	case 0x54: gb.hdma_to = (uint16_t)((gb.hdma_to & 0xff00) | (v & 0xf0)); break;
	case 0x55:
		if (!c)
			break;
		gb.hdma_left = v & 0x7f;
		if (v & 0x80) {
			if (!gb.hdma_on && !(lcd_read(0xff41) & 3))	/* an HBlank, or the LCD is off [8.14] */
				gb.hdma_due = 1;
			gb.hdma_on = 1;
		} else if (gb.hdma_on)				/* stops the one for the HBlanks [8.20] */
			gb.hdma_on = gb.hdma_due = 0;
		else {
			gb_cycle();				/* [8.9] */
			do
				hdma_block();
			while (gb.hdma_left != 0x7f);
		}
		break;
	case 0x56: if (c) gb.rp = v & 0xc1; break;
	case 0x70: if (c) gb.svbk = v & 7; stale = 1; break;
	case 0x72: case 0x73: case 0x74: if (c) gb.odd[(a & 0xff) - 0x72] = v; break;
	case 0x75: if (c) gb.odd[3] = v & 0x70; break;
	case 0xff: gb.ie = v; break;
	default: break;
	}
}

void gb_write(uint16_t a, uint8_t v)
{
	if (dma_has(&a))
		return;
	if (a >= 0xff80 && a < 0xffff)
		gb.high[a & 0xff] = v;
	else if (a >= 0xff00)
		io_write(a, v);
	else if (a >= 0xfe00) {
		if (!dma_runs())
			lcd_write(a, v);
	} else if (a >= 0xc000)
		*wram(a) = v;
	else if ((a & 0xe000) == 0x8000)
		lcd_write(a, v);
	else {
		cart_write(a, v);
		stale = 1;
	}
}

/* ---------------------------------------------------------------- time */

static int early;			/* an interrupt waited when half of the M-cycle was over [c9.10] */
static unsigned waiting(void) { return gb.iflag & gb.ie & 0x1f; }

static void dma_goes(void)			/* [7.3]: 0, 1: nothing, then a byte in each M-cycle */
{
	if (gb.dma_at <= 160 && ++gb.dma_at > 160 && !stale)
		stale = STALE_DMA;
	if (gb.dma_wait && !--gb.dma_wait) {
		gb.dma_from = gb.dma;
		gb.dma_at = 1;
	}
	if (gb.dma_at <= 160)
		gb.oam[gb.dma_at - 1] = gb.dma_bus = dma_read((uint16_t)(gb.dma_from << 8 | (gb.dma_at - 1)));
}

/* an HBlank, or the LCD is off.  Not from gb.lcd.mode: the fast chip finds that out only when it is asked */
static int lcd_rests(void) { return !(lcd_read(0xff41) & 3); }

/* An M-cycle of so many dots, in the order of [1.1].  A write to a register of the picture chip (a, v; a: 0: there is
 * none) goes before the rest, because there it counts from a dot within the M-cycle */
static int lcd_register(uint16_t a) { return a >= 0xff40 && a < 0xff4c && a != 0xff46; }
static void cycle(unsigned dots, uint16_t a, uint8_t v)
{
	gb.clock += dots;
	if (a)
		lcd_write(a, v);
	else {
		lcd_step(dots / 2);
		early = waiting() != 0;
		lcd_step(dots - dots / 2);
	}
	if (gb.reload == 1) {			/* [4.6] */
		gb.tima = gb.tma;
		gb.iflag |= INT_TIMER;
		gb.reload = 2;
	} else
		gb.reload = 0;
	div_moves(gb.div, (uint16_t)(gb.div + 4));
	if (gb.p1_wait && !--gb.p1_wait)
		pad_look();
	if (CPU.halted <= HALT_NEW)		/* it sleeps, too [7.14, c9.16] */
		dma_goes();
}
void gb_cycle(void) { cycle(gb_dots(), 0, 0); }

/* 16 bytes to the video memory in 32 dots [8.9] */
#ifdef FAST
static int blocks_at_once(void);		/* machine_fast.c has done it, or even more of them */
#else
static int blocks_at_once(void) { return 0; }
#endif
static void hdma_block(void)
{
	if (blocks_at_once())
		return;
	for (unsigned i = 0; i < 16; i++) {
		if (gb.fast || !(i & 1))
			gb_cycle();
		lcd_write((uint16_t)(0x8000 | (gb.hdma_to & 0x1fff)),
			(gb.hdma_from & 0xe000) == 0x8000 ? 0xff : dma_read(gb.hdma_from));	/* [8.6] */
		gb.hdma_from++;
		gb.hdma_to++;
	}
	/* it ends also where the pointer runs over, at FFFF [8.7, O12] */
	gb.hdma_left = gb.hdma_to ? (gb.hdma_left - 1) & 0x7f : 0x7f;
}
void gb_hblank(void)				/* [8.13, 8.16, 8.17] */
{
	if (gb.hdma_on && !gb.hdma_due)
		gb.hdma_due = gb.lcd.lcdc & 0x80 ? 2 : 1;
}

/* ---------------------------------------------------------------- the processor in the machine */

enum { SPEED_WAIT = 0x8003 };		/* M-cycles from STOP to the next fetch [10.4] */

static void hblank_block(void)
{
	gb_cycle();
	hdma_block();
	gb.hdma_due = 0;
	if (gb.hdma_left == 0x7f)
		gb.hdma_on = 0;
}
static void turn(uint16_t a, uint8_t v)		/* an M-cycle of the processor; a, v: as in cycle() */
{
	if (gb.hdma_due && CPU.halted <= HALT_NEW && !--gb.hdma_due)	/* between any two M-cycles [8.12] */
		hblank_block();
	cycle(gb_dots(), a, v);
}
static void idle(void) { turn(0, 0); }
static uint8_t rd(uint16_t a)
{
	turn(0, 0);
	return gb_read(a);
}
static void wr(uint16_t a, uint8_t v)
{
	if (lcd_register(a))
		turn(a, v);
	else {
		turn(0, 0);
		gb_write(a, v);
	}
}

/* The M-cycle behind the one that reads the second byte of STOP: the first one of the new length, and the counter is
 * 0 in it [10.4]. From the fetch of STOP to the next one it is 65,547 dots to double speed, 131,078 back [c11.10,
 * lcd.md 2.7]. Bits 5, 7 and 9 of the counter count for the timer only if they were 1 before it already [10.5]. For
 * the sound chip it is the bit of the old speed that counts, also as it was before [sound.md 4.8]; and it has to hear
 * of each switch [4.9 there] */
static void other_speed(void)
{
	const unsigned was = gb.div, event = was & sound_tap();

	gb.fast ^= 1;
	speed_moves = 1;
	cycle(gb.fast ? 3 : 2, 0, 0);
	div_moves(gb.div & (was | 15), 0);
	speed_moves = 0;
	if (event)
		sound_step(gb.clock);
	sound_to(gb.clock);
}
static void cpu_stop(void)			/* [c10.3] */
{
	const int w = waiting() != 0;

	CPU.pc += !w;
	if (pad_low() != 15)
		CPU.halted = w ? HALT_NO : HALT_YES;
	else if (gb.cgb && gb.speed_asked) {
		gb.speed_asked = 0;
		CPU.pc += w;
		CPU.halted = HALT_SPEED;
		CPU.wait = SPEED_WAIT;
	} else {
		div_moves(gb.div, 0);
		CPU.halted = HALT_STOP;
	}
	for (unsigned i = CPU.halted ? 2 : 0; i; i--)	/* the bytes of the next two M-cycles, as with HALT [c9.16] */
		dma_goes();
}

/* the way into an interrupt: its first M-cycle is over, the fetch that was thrown away [c8.11] */
static void dispatch(void)
{
	unsigned n;

	CPU.ime = CPU.ei = 0;			/* also behind an EI with IME set: that has changed nothing [c8.14, c8.16] */
	idle();
	idle();
	wr(--CPU.sp, (uint8_t)(CPU.pc >> 8));
	n = waiting();				/* that byte may have gone to FFFF or FF0F [c8.12] */
	n &= 0u - n;				/* the lowest bit goes first */
	gb.iflag &= (uint8_t)~n;
	wr(--CPU.sp, (uint8_t)CPU.pc);
	CPU.pc = n ? (uint16_t)(0x40 + 8 * (unsigned)__builtin_ctz(n)) : 0;
}

/* an instruction, or the way into an interrupt, or an M-cycle of waiting */
static void cpu_step(void)
{
	const int before = waiting() != 0, sleeps = CPU.halted > HALT_NEW;

	if (CPU.halted == HALT_SPEED && CPU.wait == SPEED_WAIT - 1) {
		CPU.wait--;
		other_speed();
		if (!before)
			return;
		CPU.pc--;			/* an interrupt was there: no wait, and the second byte is not skipped [c11.9] */
		CPU.halted = HALT_NO;
	} else
		idle();				/* the fetch: what it reads comes later [c8.7] */
	switch (CPU.halted) {
	case HALT_NO:
		break;
	case HALT_NEW:				/* [c9.4] */
		if (!waiting()) {
			CPU.halted = HALT_YES;
			dma_goes();		/* the byte of the next M-cycle; then it sleeps, too [c9.16] */
			return;
		}
		CPU.halted = HALT_NO;
		if (!CPU.ime) {			/* the next byte is fetched, but PC does not move */
			cpu_do(gb_read(CPU.pc));
			return;
		}
		CPU.pc--;
		break;
	case HALT_YES:				/* it looks earlier than one that runs; on the CGB even more [c9.10, c9.12] */
		if (!(gb.cgb ? before : early))
			return;
		CPU.halted = HALT_NO;
		break;
	case HALT_SPEED:
		if (--CPU.wait && (!before || CPU.wait == SPEED_WAIT - 1))
			return;
		CPU.halted = HALT_NO;
		break;
	case HALT_WAKE:
		if (--CPU.wait)
			return;
		CPU.halted = HALT_NO;
		break;
	default:
		return;
	}
	if (sleeps && gb.hdma_due)		/* an HBlank began meanwhile.  Is it still there? [8.17, O18] */
		gb.hdma_due = (uint8_t)lcd_rests();
	if (CPU.ime && waiting()) {
		dispatch();
		return;
	}
	if (CPU.ei) {
		CPU.ei = 0;
		CPU.ime = 1;
	}
	if (gb_trace)
		gb_trace();
	cpu_do(gb_read(CPU.pc++));
}

/* may the run end here?  was: the line of the picture before the last instruction */
static int over(unsigned was)
{
	const unsigned line = gb.lcd.line;

	if (!(gb.lcd.lcdc & 0x80))
		return gb_past(gb.clock, gb.run_end);
	if (was < LINES_SHOWN && line >= LINES_SHOWN)
		return gb_past(gb.clock, gb.run_end - DOTS_FRAME / 2);
	return was != line && gb_past(gb.clock, gb.run_end) &&
		(line >= LINES_SHOWN || ((LINES_SHOWN - line) * DOTS_LINE > DOTS_FRAME / 2 && gb.lcd.dot < 80));
}

static void run_begins(void)
{
	pad_look();
	if (CPU.halted == HALT_STOP && pad_low() != 15) {	/* [c10.5, c10.6] */
		CPU.halted = HALT_WAKE;
		CPU.wait = 0x8000;
	}
}
/* STOP mode: the time stands still, too, and there is no picture [c10.7, c10.8]. Only the picture chip comes to the
 * end of its line before that: what is alive in the middle of one is not in gb */
static int stands_still(void)
{
	if (CPU.halted != HALT_STOP)
		return 0;
	if (gb.lcd.line < LINES_SHOWN && gb.lcd.dot >= 80) {
		const unsigned rest = DOTS_LINE - gb.lcd.dot;

		gb.clock += rest;
		lcd_step(rest);
	}
	gb.run_end = gb.clock;
	if (gb_blind)
		return 1;
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		for (unsigned x = 0; x < GB_WIDTH; x++)
			gb_picture[y][x] = gb.cgb ? 0 : lcd_grey[0];
	gb_new = 1;
	return 1;
}
static void run_ends(void)
{
	gb.run_end += DOTS_FRAME;
	sound_to(gb.clock);
}

#ifndef FAST
void gb_frame(void)
{
	unsigned line;

	run_begins();
	do {
		if (stands_still())
			break;
		line = gb.lcd.line;
		cpu_step();
	} while (!over(line));
	run_ends();
}
#endif

/* ---------------------------------------------------------------- power on */

void gb_reset(void) { gb_power(); }

/* What the boot program leaves in the video memory: the logo from the head of the cartridge, twice as large. Some
 * games go on with it [9.4] */
static void logo(void)
{
	static const uint8_t r[8] = { 0x3c, 0x42, 0xb9, 0xa5, 0xb9, 0xa5, 0x42, 0x3c };
	uint8_t *to = gb.vram + 0x10;

	for (unsigned i = 0; i < 48; i++)
		for (unsigned half = 0; half < 2; half++) {
			const unsigned four = half ? cart.rom[0x104 + i] & 15 : cart.rom[0x104 + i] >> 4;
			unsigned wide = 0;

			for (unsigned x = 0; x < 4; x++)
				wide |= four >> x & 1 ? 3u << 2 * x : 0;
			to[0] = to[2] = (uint8_t)wide;
			to += 4;
		}
	for (unsigned i = 0; i < 8; i++)
		to[2 * i] = r[i];
	if (gb.cgb)
		return;
	for (unsigned x = 0; x < 12; x++) {
		gb.vram[0x1904 + x] = (uint8_t)(1 + x);
		gb.vram[0x1924 + x] = (uint8_t)(13 + x);
	}
	gb.vram[0x1910] = 0x19;
}

void gb_power(void)
{
	const board_t board = gb.board;			/* the clock of the cartridge goes on; cart_power() sets the rest */

	memset(&gb, 0, offsetof(gb_t, sram));
	gb.board = board;
	gb.cgb = cart.cgb;
	gb.run_end = DOTS_FRAME;
	gb.dma = gb.cgb ? 0 : 0xff;			/* this and the following: [3.2] */
	gb.dma_at = 161;
	gb.hdma_left = 0x7f;
	gb.sc = gb.cgb ? 3 : 0;
	gb.iflag = INT_VBLANK;
	gb.p1_low = 15;
	gb.div = gb.cgb ? 0x1e9c : 0xabc8;		/* [1.5, 1.6]: 4 more in the M-cycle of the first fetch */
	logo();
	CPU.pc = 0x100;
	CPU.sp = 0xfffe;
	if (gb.cgb) {
		CPU.af = 0x1180;
		CPU.bc = 0x0000;
		CPU.de = 0xff56;
		CPU.hl = 0x000d;
	} else {
		CPU.af = cart.rom[0x14d] ? 0x01b0 : 0x0180;	/* [c12.2] */
		CPU.bc = 0x0013;
		CPU.de = 0x00d8;
		CPU.hl = 0x014d;
	}
	cart_power();
	lcd_power();
	sound_power();
}

int gb_fits(const void *state)
{
	const gb_t *s = state;
	const sm83_t *c = &s->cpu;
	const lcd_t *l = &s->lcd;

	for (unsigned i = 0; i < 10; i++)		/* what the search has not found is 0 */
		if (l->object_n[i] >= 40 || (i >= l->objects && l->object_n[i] | l->object_y[i] | l->object_x[i]))
			return 0;
	if (!(l->lcdc & 0x80) ? l->line || l->dot || l->mode : l->line < LINES_SHOWN && l->dot >= 80)
		return 0;				/* no run ends there */
	return s->cgb == cart.cgb && s->fast <= s->cgb && s->svbk < 8 && !(c->f & 15) && c->ime < 2 && c->ei < 2 &&
		c->halted <= HALT_LOCKED && s->run_end - s->clock <= 2 * DOTS_FRAME && s->reload < 3 && s->falls <= 16 &&
		s->p1_wait < 3 && s->dma_wait < 3 && s->dma_at <= 161 && s->hdma_due < 3 && s->hdma_left < 128 &&
		l->line < LINES && l->dot < DOTS_LINE && l->mode < 4 && l->vbk < 2 && l->objects <= 10 &&
		sound_fits(&s->snd, s->clock);
}
void gb_loaded(void)
{
#ifndef FAST
	lcd_fresh();
#endif
	sound_loaded();
}
