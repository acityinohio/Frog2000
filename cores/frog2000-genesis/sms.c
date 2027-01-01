/* SPDX-License-Identifier: MIT
 *
 * sms.c: the Master System and the Game Gear: their Z80 with its memory and ports, the buttons, and what the start
 * program leaves behind.  The picture chip is in vdp4.c, the cartridge in cart.c, the sound in psg.c and sound.c.
 *
 * Written from: facts/sms.md, parts 2, 3 and 10 to 12.  They come from Sega's manuals of the Mark III and the Game
 * Gear, Charles MacDonald's notes on the hardware, and pages of SMS Power.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - It is the later Master System ("2"): a port where nothing answers reads FF.
 * - A byte of a port changes hands at the end of the four clocks of its access.
 * - There is no start program (it is Sega's).  Its traces are set by hand: C000 has the value of port 3E, AB; interrupt
 *   mode 1; the registers of the picture chip (vdp4.c).  The stack pointer is DFF0, because Sega's manual starts the
 *   stack there; what the start program really leaves in it was not found.  Work memory is 0, the pads' pins are all
 *   inputs.
 * - Of port 3E only bit 2 does something: the pads are off, and on the Game Gear not even that (two pages of SMS Power
 *   do not agree there).  Nobody needs to switch the cartridge or the memory off.
 * - RESET of the Master System is only a bit in a port, and a game may never look at it.  The button of the player
 *   shall always work, so sms_reset() is power on for both, and the bit always says "not pressed".
 * - Not there: light gun, paddle, sports pad, 3-D glasses, the FM unit, a cable between two Game Gears.  Ports of the
 *   cable read as with nothing plugged in: pins 1, a byte is sent at once, none ever comes.
 */
#include <stddef.h>
#include <string.h>
#include "md.h"

/* md.ports */
enum { P_3E = 0, P_LINK = 1, P_DIRECTION = 2, P_SEND = 3, P_RECEIVED = 4, P_SERIAL = 5, P_3F = 7 };
enum { CART_RUNS = 0xab };	/* port 3E as the start program leaves it: only cartridge, memory and pads are on */

/* ---------------------------------------------------------------- controllers */

/* the pins of port 3F: what a pin says that nobody pulls down.  An output has its level, but on a Japanese machine 0:
 * that is how games find out where they are (fact 10.14) */
static unsigned pin(unsigned direction, unsigned level)
{
	unsigned v = md.ports[P_3F];

	return v >> direction & 1 ? 1 : cart.overseas ? v >> level & 1 : 0;
}
static unsigned th_a(void) { return pin(1, 5); }
static unsigned th_b(void) { return pin(3, 7); }

/* PAD_UP, DOWN, LEFT, RIGHT, B, C are the bits 0 to 5 as the ports have them, too; 0 is pressed */
static unsigned buttons(unsigned who)
{
	unsigned v = ~md.pressed[who] & 0x3fu;

	if (who == 1 && cart.machine == GAME_GEAR)	/* it would be another Game Gear on the cable */
		v = 0x3f;
	return who ? v & (0x1f | pin(2, 6) << 5) : v & (0x1f | pin(0, 4) << 5);		/* button 2 is TR */
}

static uint8_t pads(unsigned port)	/* 0: DC, 1: DD (part 10.1) */
{
	if (cart.machine == MASTER_SYSTEM && md.ports[P_3E] & 4)
		return 0xff;
	if (port == 0)
		return (uint8_t)(buttons(0) | buttons(1) << 6);
	return (uint8_t)(buttons(1) >> 2 | 0x30 | th_a() << 6 | th_b() << 7);
}

static void pins_written(uint8_t v)
{
	unsigned a = th_a(), b = th_b();

	md.ports[P_3F] = v;
	if (a != th_a() || b != th_b())
		vdp4_latch();		/* fact 6.22 */
}

/* ---------------------------------------------------------------- ports (facts 3.3 to 3.5) */

static uint8_t gear_read(unsigned port)
{
	uint8_t v = md.ports[port];

	switch (port) {
	case 0:			/* START, not Japan, 50 pictures a second */
		return (uint8_t)((md.pressed[0] & PAD_START ? 0 : 0x80) | (cart.overseas ? 0x40 : 0) |
				 (cart.pal ? 0x20 : 0));
	case P_LINK: return (v | md.ports[P_DIRECTION]) & 0x7f;		/* an input is 1 */
	case P_SERIAL: return v & 0xf8;		/* nothing came, no mistake in it, ready for the next one */
	default: return v;
	}
}

static uint8_t port_read(unsigned port)
{
	unsigned odd = port & 1;

	switch (port >> 6) {
	case 0: return cart.machine == GAME_GEAR && port < 6 ? gear_read(port) : 0xff;	/* 06 is only written */
	case 1: return vdp4_read(2 + odd);
	case 2: return vdp4_read(odd);
	default:
		if (cart.machine == GAME_GEAR && port >> 1 != 0xc0 >> 1 && port >> 1 != 0xdc >> 1)	/* fact 3.5 */
			return 0xff;
		return pads(odd);
	}
}

static void port_write(unsigned port, uint8_t v)
{
	switch (port >> 6) {
	case 0:
		if (cart.machine == GAME_GEAR && port < 7) {
			if (port == 6) {
				sound_to(md.clock);
				md.psg.stereo = v;
			} else if (port != 0 && port != P_RECEIVED) {
				md.ports[port] = v;
			}
		} else if (port & 1) {
			pins_written(v);
		} else {
			md.ports[P_3E] = v;
		}
		break;
	case 1:
		sound_psg(v, md.clock);
		break;
	case 2: vdp4_write(port & 1, v); break;
	}
}

/* ---------------------------------------------------------------- the bus of the Z80 */

static uint8_t bus_read(uint16_t a, unsigned clocks)
{
	md.clock += clocks * MCLK_Z80;
	return a < 0xc000 ? cart_sms_read(a) : md.zram[a & 0x1fff];
}
static void bus_write(uint16_t a, uint8_t v)
{
	md.clock += 3 * MCLK_Z80;
	if (a >= 0xc000)
		md.zram[a & 0x1fff] = v;
	cart_sms_write(a, v);		/* its registers lie at the end of the same memory (fact 2.2) */
}
static uint8_t bus_in(uint16_t port)
{
	md.clock += 4 * MCLK_Z80;
	return port_read(port & 0xff);	/* the upper half does not matter (fact 3.2) */
}
static void bus_out(uint16_t port, uint8_t v)
{
	md.clock += 4 * MCLK_Z80;
	port_write(port & 0xff, v);
}
#define BUS_M1(a) bus_read(a, 4)
#define BUS_R(a) bus_read(a, 3)
#define BUS_W(a, v) bus_write(a, v)
#define BUS_IN(p) bus_in(p)
#define BUS_OUT(p, v) bus_out(p, v)
#define BUS_IDLE(n) (md.clock += (n) * MCLK_Z80)
#define BUS_INT() vdp4_interrupt()
#define BUS_ACK() 0xff		/* fact 6.27 */
#include "z80.h"
#ifdef Z80_ASM
#include "z80_small.h"
#endif

/* ---------------------------------------------------------------- the machine */

void sms_power(void)
{
	memset(&md, 0, offsetof(md_t, sram));		/* the battery memory stays */
	cart_power();
	vdp4_power();
	sound_power();
	md.psg.stereo = 0xff;
	z80_reset(&md.z80);
#ifdef Z80_ASM
	small.there = 0;			/* it can be another cartridge */
#endif
	/* what the start program leaves (part 2.4) */
	md.z80.im = 1;
	md.z80.sp = 0xdff0;
	md.ports[P_3F] = 0xff;
	if (cart.machine == GAME_GEAR) {
		static const uint8_t start[6] = { 0, 0x7f, 0xff, 0x00, 0xff, 0x00 };	/* fact 12.8 */

		memcpy(md.ports, start, sizeof(start));
	} else {
		md.ports[P_3E] = md.zram[0] = CART_RUNS;
	}
}

void sms_reset(void) { sms_power(); }

void sms_frame(void)
{
	uint8_t pause = cart.machine == MASTER_SYSTEM && md.pressed[0] & PAD_START;

	if (pause && !md.pause)			/* only the edge counts (fact 10.3) */
		z80_nmi(&md.z80);
	md.pause = pause;
	md.vdp.frame_done = 0;
#ifdef Z80_ASM
	z80_small_begin();
#endif
	while (!md.vdp.frame_done) {
#ifdef Z80_ASM
		z80_small_run();
#else
		if (md_trace)
			md_trace();
		z80_step(&md.z80);
#endif
		vdp4_to(md.clock);
	}
	md.z80_int = 0;			/* only the fast Z80 uses it here */
	md.z80.lastq = 0;		/* the next step sets it before it looks; the fast one does not keep it */
	sound_to(md.clock);
	PICTURE(painter4_finish());
}
