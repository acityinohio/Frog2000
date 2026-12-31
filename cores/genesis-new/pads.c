/* SPDX-License-Identifier: MIT
 *
 * pads.c: the ports of the Genesis at A10000-A1001F, and the pads with three and six buttons.
 *
 * Written from: facts/machine.md, sections 5 and 6 (Sega's manual, the bulletins TB 27 and Add 1, and measurements of
 * r57shell, Chilly Willy and others).  The numbers in brackets are those of the facts.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - After how long without a change of TH the pad with six buttons begins again: 1.5 ms.  Measured were numbers that
 *   mean 2.2 ms for Sega's pad and 1.45 ms for one of another maker, if their unit is the clock of the 68000, which
 *   nobody says (6.14).  A game must be right with both, so any value from 1.45 to 2.2 will do.
 * - What comes after step 9: the pad counts rounds of TH 0 and 1, and the fifth is the first again (6.17, concluded).
 *   If the time is over while TH is 0, it goes on with step 2 (6.16, a belief).
 * - The values at power on: all 0, but the send registers FF (from general knowledge, needs a source: O15).
 * - The serial port: nothing is ever plugged in there.  The registers keep what is written, every byte is sent at once,
 *   none comes.  SIN and SOUT do not change the pins.
 * - The pad answers at once, a console needs 4 clocks (6.19).  An input that was an output does not keep its value
 *   for a moment (6.22).
 * - The interrupt of TH (12.8) needs a light gun or a modem.  It is left out.
 * - Up and down together, or left and right, do not reach the game: a pad cannot press them (6.8).
 */
#include "md.h"

#define PAD_REST 80540		/* 1.5 ms */
enum { TH = 0x40 };

/* what is on the line TH: an input is pulled up (6.13) */
static unsigned th_is_high(const pad_t *p) { return !(p->control & TH) || p->data & TH; }

/* if TH stood still for long enough, the pad is at step 1 or 2 again */
static void rest(pad_t *p)
{
	if (md.clock - p->since < PAD_REST)
		return;
	p->steps = !th_is_high(p);
	p->since = md.clock - PAD_REST;
}

/* the pins of port i as the pad drives them, bits 6-0 (tables behind 6.5 and 6.8): 0 is pressed */
static unsigned pins(unsigned i)
{
	unsigned down, round, b;

	if (i > 1)
		return 0x7f;			/* nothing plugged in (6.4) */
	b = md.pressed[i];
	if ((b & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN))
		b &= ~(unsigned)(PAD_UP | PAD_DOWN);
	if ((b & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT))
		b &= ~(unsigned)(PAD_LEFT | PAD_RIGHT);
	round = cart.six_buttons ? md.pad[i].steps : 1;
	if (th_is_high(&md.pad[i])) {		/* C B right left down up; in step 7 C B mode X Y Z */
		down = (b & (PAD_C | PAD_B)) | (round == 3 ? b >> 8 & 15 : b & 15);
		return (~down & 0x3f) | TH;
	}
	down = b >> 2 & 0x30;			/* start A 0 0 down up; step 6: 0000, step 8: 1111 */
	if (round)
		down |= round == 3 ? 15 : 12 | (b & (PAD_UP | PAD_DOWN));
	return ~down & 0x3f;
}

/* a: 0 the version, 1-3 data, 4-6 control, then for each port send, receive, serial control */
uint8_t pads_read(unsigned a)
{
	pad_t *p = &md.pad[a < 7 ? (a + 2) % 3 : (a - 7) / 3];

	if (!a)					/* no disk drive, version 0: no TMSS (5.2, 5.3) */
		return (uint8_t)((cart.overseas ? 0x80 : 0) | (cart.pal ? 0x40 : 0) | 0x20);
	if (a < 4) {				/* outputs read back, and so does bit 7 (6.12) */
		rest(p);
		return (uint8_t)((p->data & (p->control | 0x80)) | (pins(a - 1) & ~p->control & 0x7f));
	}
	if (a < 7)
		return p->control;
	switch ((a - 7) % 3) {
	case 0: return p->send;
	case 1: return 0;
	default: return p->serial & 0xf8;	/* bits 2-0: no fault, nothing there, all sent */
	}
}

void pads_write(unsigned a, uint8_t v)
{
	pad_t *p = &md.pad[a < 7 ? (a + 2) % 3 : (a - 7) / 3];
	unsigned before;

	if (a >= 7) {
		if ((a - 7) % 3 == 0)
			p->send = v;
		else if ((a - 7) % 3 == 2)
			p->serial = v;
		return;
	}
	if (!a)
		return;
	rest(p);
	before = th_is_high(p);
	if (a < 4)
		p->data = v;
	else
		p->control = v;
	if (th_is_high(p) == before)
		return;
	if (before)
		p->steps = (p->steps + 1) & 3;
	p->since = md.clock;
}

void pads_power(void)
{
	for (unsigned i = 0; i < 3; i++)
		md.pad[i] = (pad_t){ .send = 0xff, .since = md.clock };
}

void pads_frame(void)
{
	for (unsigned i = 0; i < 3; i++)
		rest(&md.pad[i]);
}
