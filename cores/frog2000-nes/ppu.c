/* SPDX-License-Identifier: MIT
 *
 * ppu.c: the picture chip, a 2C02G (NTSC), a 2C07 (PAL) or the one of the Dendy, dot by dot.
 *
 * This is the version that is easy to read and right, not the fast one.  It has four parts that know little of each
 * other: the clocks (where a dot and an access meet), the registers (what an access does at once, and what it only
 * begins), the dots (one_dot() does one from wherever the chip is, and run_to() as many as are wanted), and what the
 * machine asks for.  All that changes is in nes.ppu; it does not matter into which pieces ppu_to() cuts the time.
 *
 * THE CLOCKS OF BOTH CHIPS.  nes.ppu.dots counts the dots that are done since clock 0 of the running picture, and it is
 * also the number of the dot that comes next.  When the access of clock c begins (M2 rises), D(c) dots are done:
 *
 *	NTSC, Dendy	D(c) = 3c
 *	PAL		D(c) = (16c + phase) / 5, rounded down, phase 0-4
 *
 * On a console it is chance which of the dots of a clock that is (5.6).  Here the program begins 30 dots behind the
 * first dot of the picture (18.2), and with 3 dots in a clock that is all there is to choose.  Inside an access, with N
 * as the number of the next dot when it begins:
 *
 *	before N	writes take effect.  Bit 7 of 2002 is taken and then cleared.  What 2000 and 2002 do to the
 *			interrupt line is seen in this same clock:
 *	behind N	the processor looks at that line.  The rest of a read is taken: bits 6 and 5 of 2002, 2004,
 *			the colours and the buffer of 2007
 *	N + 2		v is what was written to 2006, and the bits 3 and 4 that were written to 2001 count (2.5, 3.5)
 *	N + 2 ... N + 4	2007 reaches the memory: in N + 2 the low half of the address goes to the latch, and a byte
 *			that is written to the memory; in N + 4 a byte is read; behind N + 4 v moves on
 *
 * That a read lasts longer than a dot, the steps of 2007 and that bits 3 and 4 come late is from measurements by others
 * (AccuracyCoin); where exactly the dots lie is chosen so that all test programs pass at once.  A byte is written half
 * a dot to a dot before it is on a console: at N + 3 the next access begins, which may bring the next byte.
 *
 * WHAT EACH PART OF A LINE USES, and from when on a write in the middle of a line works.  "a": an access begins in this
 * dot, and the bytes of the cartridge (patterns, maps) are those that are there when it begins; it ends in the next
 * one.  The low half of its address is fixed in the first dot.  The upper half (the map in v, the table of 2000) is
 * taken again in the second: if it is another one by then, the byte comes from there.  "N" is the dot from above.
 *
 *	dots 1-256 (lines 0-239 and pre-render, with rendering on)
 *	  background	8k+1 a: map byte at v.  8k+3 a: attributes at v.  8k+5 a, 8k+7 a: patterns; row: v, table: bit 4
 *			of 2000.  At the end of 8k+8: what was read goes into the shift registers, and v goes one
 *			column on; in 256 also one row
 *	  a pixel	x = dot - 1, lines 0-239: shift registers, fine, mask, colours, v if rendering is off; all as
 *			they are in this dot.  So: 2001 (bits 1, 2) and 2005 (x) from pixel N - 1 on, 2001 (bits 3, 4)
 *			and a colour from pixel N + 1 on; 2000 (table) for the accesses from dot N on, 2006 for those
 *			from N + 2 on, both to be seen 8 to 16 pixels later.  2000 (map) and 2005 (X, Y) only change t.
 *			Grey and emphasis (2001, bits 0, 5-7) come when the pixel leaves the chip, in dot x + 3 (up to
 *			dot 258): from pixel N - 3 on.  PAL: in dot x + 1, from pixel N - 1 on
 *	  sprites	1-64: found[] becomes FF.  65-256: oam[] is read, and compared with the line and bit 5 of 2000;
 *			what is in range goes to found[].  2003 and 2004 move the address of the search.  Not in the
 *			pre-render line
 *	dots 257-320	the same lines.  257: bits 10 and 4-0 of v = t: 2000, 2005 and 2006 until N = 257.  Pre-render,
 *			280-304: the other bits of v = t, in each dot.  8s+257 a, 8s+259 a: map bytes that nobody needs.
 *			8s+261 a, 8s+263 a: patterns of sprite s: found[], bits 3 and 5 of 2000, the number of the line.
 *			oam_at = 0 in every dot
 *	dots 321-340	321-336: the first two tiles of the next line, as in dots 1-16.  337 a, 339 a: a map byte, twice
 *			the same
 *	dot 0		nobody reads, but the address of the pattern that dot 5 will read goes out (v, table, the tile
 *			of 339 a): only boards that look at the addresses see it.  Pre-render, picture with an odd
 *			number: dot 340 is left out if rendering is on when it begins (2001: N up to 338); the access of
 *			339 then ends in dot 0
 *	line 261	(PAL, Dendy: 311) dot 1: the flags of 2002 go down.  Then as above without pixels and search
 *	lines 240-260	(310) no access but those of 2007; the address lines show v.  Line 241 (Dendy: 291), dot 1: the
 *			flag goes up.  PAL: from line 265 on the address of OAM runs (23.3)
 *	With rendering off the lines of the picture are like those, but they have pixels: colour 0 or the one at v.
 *
 * AT THE BEGINNING OF LINE 240 everything that is under way in a line is set to 0.  Nobody can see the difference if
 * rendering is on in the pre-render line: it loads all of it anew.  If it is not, a console shows leftovers in the
 * first line with rendering, if they have not faded in the meantime (9.6: the cells lose their charge); here they have.
 * What stays: found[], found_zero, found_at, found_full, which the pre-render line uses without making them (7.6),
 * oam_at, address and latched, which are the lines on the board, and the accesses of 2007 that are under way.
 *
 * Sources: facts/ppu.md, whose numbers stand in the code; the texts in the source of AccuracyCoin (MIT, a test program
 * for the console) for OAM2, 2004 while rendering, the damage to OAM, the output units of the sprites, 2007 while
 * rendering and everything that happens when rendering goes on or off in the middle.  No source of an emulator was read
 * for it.
 *
 * What nobody knows, or what is different in each console, and how it is done here:
 * - Writes to 2000, 2005, 2006 that meet the copy from t to v (2.11), to 2005 that meet a pixel (2.12), and v = t in
 *   the dot of a step (3.6): on some consoles, in some relations of the clocks, a wrong value is used for one dot.
 *   Never here.
 * - 2007 while rendering: the address of the chip's own access wins.  A read whose last dot is the first dot of such an
 *   access spoils that access, as measured; the other kind, where bytes change from one console to the next, does
 *   nothing.  A write stores nothing (15.7).
 * - From which pixel on grey counts is from nmi_sync/demo_ntsc and demo_pal: they draw a line with it, and only so does
 *   it begin where the marks made of sprites are.  That emphasis comes together with grey is a guess, and that a Dendy
 *   is like NTSC.
 * - Two accesses to 2007 in neighbouring clocks count as two (15.9).
 * - Damage to OAM by a write to 2003 (14.8) and to colours (16.8), and that OAM fades (14.10): left out.
 * - 2004 in the pre-render line, dots 1-256: oam[oam_at].
 * - Bits of the latch between the chips fade after 36 pictures, 30 with 50 pictures in a second (4.2).
 * - Power on and reset: an NES with the flap does not listen to 2000, 2001, 2005 and 2006 for the first picture.  Some
 *   old programs (scroll.nes, RasterDemo, snow, SNDTEST in nes-test-roms, and a game or two that people made) write
 *   there at once and never again, and show something only on a Famicom or a top loader, which listen (18.4).  Nothing
 *   is known that needs the deafness, so ours listens: DEAF_AT_FIRST.
 * - Memory at power on: colours are black, OAM has FF, so that no sprite is to be seen before the program makes some.
 * - PAL: the border is black and covers line 0 and two pixels at each side (22.3).  It is left out: the picture has all
 *   pixels that the chip makes.
 */
#include <string.h>
#include "nes.h"

uint16_t nes_picture[240][256];
uint8_t nes_blind;

/* A pixel leaves: c, the number of its colour, and what mask says of emphasis, is all that this file gives away.
 * lines.c takes this file in and has its own two */
#ifndef PICTURE
#define PICTURE(line, x, c, mask) (nes_picture[line][x] = (uint16_t)((c) | ((mask) & 0xe0) << 1))
#define STORE(at, v) (*(at) = (v))				/* 2007 writes into plain memory */
#endif

enum { RENDERING = 0x18, BACKGROUND = 8, SPRITES = 16 };	/* 2001 */
enum { LATE_2001 = 2, LATE_2006 = 2, LATE_2007 = 4 };		/* dots from N on */
enum { DEAF_AT_FIRST = 0 };		/* 18.3, 18.4: 1 an NES with the flap, 0 a Famicom or a top loader */

/* ---------------------------------------------------------------- lines and regions (5.2) */

static inline int last_line(void) { return nes.region == NTSC ? 261 : 311; }	/* the pre-render line */
static inline int flag_line(void) { return nes.region == DENDY ? 291 : 241; }

/* ---------------------------------------------------------------- the clocks of both chips */

static inline int32_t divided(int32_t a, int32_t b)	/* rounded down, also below 0 */
{
	return a >= 0 ? a / b : -((b - 1 - a) / b);
}

static int32_t dot_of(int32_t clock)			/* D(c) */
{
	return nes.region == PAL ? divided(16 * clock + nes.ppu.phase, 5) : 3 * clock;
}

int32_t ppu_clock_of(int32_t dot)
{
	return nes.region == PAL ? divided(5 * dot + 4 - nes.ppu.phase, 16) : divided(dot, 3);
}

/* ---------------------------------------------------------------- memory (section 1) */

static uint8_t memory(uint16_t a, unsigned kind, int32_t dot)
{
	uintptr_t there;

	if (cart.watch)
		return cart_look(a, kind, dot);
	there = nes_vrd[a >> 10];
	return there ? *(const uint8_t *)(there + a) : (uint8_t)a;		/* 1.8 */
}

static void store(uint16_t a, uint8_t v)
{
	uintptr_t there;

	if (a >= 0x3f00) {							/* 16.1 */
		nes.ppu.pal[a & 31] = v & 0x3f;
		if (!(a & 3))
			nes.ppu.pal[(a & 31) ^ 16] = v & 0x3f;
	} else if ((there = nes_vwr[a >> 10])) {
		STORE((uint8_t *)(there + a), v);
	} else if (cart.watch) {
		cart_look_write(a, v, nes.ppu.dots);
	}
}

/* An access by the chip takes two dots (1.6).  In the first the address goes out, and its low half into a latch on the
 * board.  The byte is taken already now, so that a program that changes banks between two dots does so between two
 * accesses */
static void address_out(ppu_t *p, uint16_t a, unsigned kind)
{
	if (p->read_in & 1)		/* 2007 reads in this dot: the low pins have the last byte, not an address */
		a = (a & 0x3f00) | p->fetched;
	p->address = a;
	p->latched = (uint8_t)a;
	p->fetched = memory(a, kind, p->dots);
}

/* In the second only the upper half is still the chip's, as it is now: a.  If it is not what it was, or if rendering
 * was off in the first dot, another byte is read */
static uint8_t byte_in(ppu_t *p, uint16_t a, unsigned kind)
{
	a = (a & 0x3f00) | p->latched;
	if (a != p->address || !p->on) {
		p->address = a;
		p->fetched = memory(a, kind, p->dots);
	}
	return p->fetched;
}

/* An address goes out and nobody reads */
static void idle_address(ppu_t *p, uint16_t a)
{
	if (a == p->address)
		return;
	p->address = a;
	if (cart.watch)
		cart_look(a, LOOK_IDLE, p->dots);
}

/* ---------------------------------------------------------------- v (section 8) */

static uint16_t column_on(uint16_t v) { return (v & 31) == 31 ? (v ^ 31) ^ 0x400 : v + 1; }	/* 8.2 */

static uint16_t row_on(uint16_t v)						/* 8.3 */
{
	if ((v & 0x7000) != 0x7000)
		return v + 0x1000;
	v &= 0xfff;
	if ((v & 0x3e0) == 29 * 32)
		return (v & ~0x3e0) ^ 0x800;
	return (v & 0x3e0) == 31 * 32 ? v & ~0x3e0 : v + 32;
}

/* ---------------------------------------------------------------- the background (sections 7, 9) */

static uint16_t map_at(uint16_t v) { return 0x2000 | (v & 0xfff); }
static uint16_t colours_at(uint16_t v) { return 0x23c0 | (v & 0xc00) | (v >> 4 & 0x38) | (v >> 2 & 7); }
static uint16_t pattern_at(const ppu_t *p, unsigned plane)
{
	return (uint16_t)((p->ctrl & 0x10) << 8 | p->tile << 4 | plane << 3 | p->v >> 12);
}

/* step: 0-7, dots 8k + 1 to 8k + 8 */
static void fetch_background(ppu_t *p, unsigned step)
{
	switch (step) {
	case 0: address_out(p, map_at(p->v), LOOK_TILE); break;
	case 1: p->tile = byte_in(p, map_at(p->v), LOOK_TILE); break;
	case 2: address_out(p, colours_at(p->v), LOOK_ATTR); break;
	case 3:
		p->attr = byte_in(p, colours_at(p->v), LOOK_ATTR) >> ((p->v >> 4 & 4) | (p->v & 2)) & 3; /* 9.2 */
		break;
	case 4: address_out(p, pattern_at(p, 0), LOOK_LOW); break;
	case 5: p->pattern_low = byte_in(p, pattern_at(p, 0), LOOK_LOW); break;
	case 6: address_out(p, pattern_at(p, 1), LOOK_HIGH); break;
	case 7: p->pattern_high = byte_in(p, pattern_at(p, 1), LOOK_HIGH); break;
	}
}

/* 9.1, 9.3: at the end of dots 1-256 and 321-336.  A 0 comes in behind the low plane, a 1 behind the high one; they are
 * to be seen only if rendering was off when a tile should have come in ("BG Serial In" in AccuracyCoin) */
static void shift_background(ppu_t *p, int dot)
{
	p->low = (uint16_t)(p->low << 1);
	p->high = (uint16_t)(p->high << 1 | 1);
	p->attr_low = (uint8_t)(p->attr_low << 1 | (p->attr_next & 1));
	p->attr_high = (uint8_t)(p->attr_high << 1 | p->attr_next >> 1);
	if (!(dot & 7)) {
		p->low = (p->low & 0xff00) | p->pattern_low;
		p->high = (p->high & 0xff00) | p->pattern_high;
		p->attr_next = p->attr;
	}
}

/* ---------------------------------------------------------------- OAM: the search for sprites (section 10) */

/* 10.5.  Only 8 bits of the line are compared: the pre-render line counts as 5 */
static bool in_range(const ppu_t *p, uint8_t y)
{
	int row = (p->line & 255) - y;

	return row >= 0 && row < (p->ctrl & 0x20 ? 16 : 8);
}

static void oam_on(ppu_t *p, unsigned next)	/* the address of OAM moves on; its end is the end of the search */
{
	if (next > 255)
		p->looking = 0;
	p->oam_at = (uint8_t)next;
}

static void found_on(ppu_t *p)				/* that of OAM2 stops when it has been everywhere */
{
	if (!p->found_full && (p->found_at = (p->found_at + 1) & 31) == 0)
		p->found_full = 1;
}
static void found_back(ppu_t *p) { p->found_at = p->found_full = 0; }

/* Dots 65-256.  In the odd ones a byte comes out of OAM; in the even ones it is compared, and goes to OAM2 as long as
 * there is space.  The fourth byte of a sprite is compared like the first: nobody notices as long as the address began
 * with a multiple of 4 */
static void search(ppu_t *p, int dot)
{
	bool in, space = p->looking && !p->found_full;
	uint8_t at = p->oam_at;

	if (dot & 1) {
		p->oam_byte = p->oam[at];
		return;
	}
	in = in_range(p, p->oam_byte);
	if (dot == 66)
		p->found_zero = in;						/* 13.4 */
	if (space)
		p->found[p->found_at] = p->oam_byte;
	else
		p->oam_byte = p->found[p->found_at];				/* 14.6 */
	if (p->left) {
		p->left--;
		oam_on(p, p->left || in ? at + 1 : (at + 1) & ~3);
		if (space)
			found_on(p);
		else if (!p->left)
			p->looking = 0;						/* 10.4: "over" becomes "done" */
	} else if (p->looking && in) {
		p->left = 3;
		oam_on(p, at + 1);
		if (space)
			found_on(p);
		else
			p->flags_in |= 0x20;					/* 10.9 */
	} else if (p->looking && !space) {
		oam_on(p, ((at + 4) & ~3) | ((at + 1) & 3));			/* 10.10: the fault */
	} else {
		oam_on(p, (at + 4) & ~3);
	}
}

/* ---------------------------------------------------------------- dots 257-320 (section 11) */

static uint16_t sprite_at(const ppu_t *p, unsigned s, unsigned plane)		/* 7.2, 11.2, 11.4 */
{
	unsigned row = (unsigned)(p->line - p->sprite_y), tile = p->sprite_tile, table = p->ctrl >> 3 & 1;

	if (p->sprite_attr[s] & 0x80)
		row = ~row;
	if (p->ctrl & 0x20) {
		table = tile & 1;
		tile = (tile & 0xfe) | (row >> 3 & 1);
	}
	return (uint16_t)(table << 12 | tile << 4 | plane << 3 | (row & 7));
}

static uint8_t sprite_byte(const ppu_t *p, unsigned s, uint8_t v)		/* bit 7 is the left pixel (11.3) */
{
	if (!in_range(p, p->sprite_y))
		return 0;
	if (p->sprite_attr[s] & 0x40) {
		v = (uint8_t)(v << 4 | v >> 4);
		v = (uint8_t)((v & 0x33) << 2 | (v >> 2 & 0x33));
		v = (uint8_t)((v & 0x55) << 1 | (v >> 1 & 0x55));
	}
	return v;
}

/* old: v before dot 257, whose low half is still on the address lines in that dot (7.5) */
static void fetch_sprites(ppu_t *p, int dot, uint16_t old)
{
	unsigned s = (unsigned)(dot - 257) >> 3, step = (dot - 257) & 7;

	p->oam_at = 0;								/* 14.1 */
	p->oam_byte = p->found[p->found_at];
	switch (step) {
	case 0:
		p->sprite_y = p->oam_byte;
		address_out(p, (map_at(p->v) & 0x3f00) | (old & 0xff), LOOK_SPRITE_TILE);
		break;
	case 1:
		p->sprite_tile = p->oam_byte;
		byte_in(p, map_at(p->v), LOOK_SPRITE_TILE);
		break;
	case 2:
		p->sprite_attr[s] = p->oam_byte;
		address_out(p, map_at(p->v), LOOK_SPRITE_ATTR);
		break;
	case 3:
		p->sprite_x[s] = p->oam_byte;
		byte_in(p, map_at(p->v), LOOK_SPRITE_ATTR);
		break;
	case 4: address_out(p, sprite_at(p, s, 0), LOOK_SPRITE_LOW); break;
	case 5: p->sprite_low[s] = sprite_byte(p, s, byte_in(p, sprite_at(p, s, 0), LOOK_SPRITE_LOW)); break;
	case 6: address_out(p, sprite_at(p, s, 1), LOOK_SPRITE_HIGH); break;
	case 7: p->sprite_high[s] = sprite_byte(p, s, byte_in(p, sprite_at(p, s, 1), LOOK_SPRITE_HIGH)); break;
	}
	if (step < 3 || step == 7)
		found_on(p);
}

/* ---------------------------------------------------------------- a dot of a line, with rendering on */

/* Rendering has just begun.  The row of 8 bytes of OAM that was open, with its byte of OAM2, is written over the row
 * that OAM2 wants now: 14.9, and "OAM Corruption" in AccuracyCoin.  In the usual case both are the first one */
static void damage(ppu_t *p, int dot)
{
	unsigned from = p->oam_at >> 3, to = p->found_at;

	if (nes.region == PAL || from == to || (dot > 64 && dot <= 256 && (dot & 1)))
		return;
	memcpy(p->oam + 8 * to, p->oam + 8 * from, 8);
	p->found[to] = p->found[from];
}

static void line_dot(ppu_t *p, int line, int dot, bool left_out)
{
	bool pre = line > 240;
	uint16_t old = p->v;

	if (dot == 257)
		p->v = (p->v & ~0x41f) | (p->t & 0x41f);			/* 8.1 */
	if (pre && dot >= 280 && dot <= 304)
		p->v = (p->v & 0x41f) | (p->t & ~0x41f);

	if (dot == 0) {
		p->oam_byte = p->found[p->found_at];
		if (left_out)					/* 5.4: the second half of an access, as in dot 340 */
			p->tile = byte_in(p, map_at(p->v), LOOK_END);
		else
			idle_address(p, pattern_at(p, 0));	/* 7.3: the address of dot 5, but nobody reads */
	} else if (dot <= 256) {
		fetch_background(p, (dot - 1) & 7);
		shift_background(p, dot);
		if (dot <= 64) {						/* 10.3 */
			p->oam_byte = 0xff;
			if (!(dot & 1)) {
				if (!pre)
					p->found[p->found_at] = 0xff;
				found_on(p);
			}
		} else if (!pre) {
			search(p, dot);
		}
		if (pre)
			p->oam_byte = p->oam[p->oam_at];
		if (dot == 64) {
			found_back(p);
			p->looking = !pre;
			p->left = 0;
		}
		if (dot == 256)
			found_back(p);
	} else if (dot <= 320) {
		if (dot == 257)
			p->zero = p->found_zero;				/* 13.4 */
		fetch_sprites(p, dot, old);
	} else {
		p->oam_byte = p->found[p->found_at];
		if (dot <= 336) {
			fetch_background(p, (dot - 1) & 7);
			shift_background(p, dot);
		} else if (dot & 1) {
			address_out(p, map_at(p->v), LOOK_END);
		} else {
			p->tile = byte_in(p, map_at(p->v), LOOK_END);
		}
		if (dot == 339) {
			found_back(p);
			p->begun = 0;
		}
	}
	if (p->read_in & 1)				/* 2007: the byte that the chip reads for itself */
		p->ahead = p->fetched;
	/* 8.1, 15.6.  If 2007 wants a step that is made anyway, it is made once */
	if ((p->read_in | p->write_in) & 1)
		p->v = row_on(column_on(p->v));
	else if (dot && !(dot & 7) && (dot <= 256 || dot == 328 || dot == 336))
		p->v = dot == 256 ? row_on(column_on(p->v)) : column_on(p->v);
}

/* ---------------------------------------------------------------- any other dot */

static void idle_dot(ppu_t *p, int line, int dot)
{
	uint16_t a = p->v & 0x3fff;
	uint8_t pulse = p->read_in | p->write_in;

	idle_address(p, a);				/* 1.7: v is on the address lines */
	if (pulse & 4)					/* 2007, two dots before the end */
		p->latched = (uint8_t)a;
	if (p->write_in & 4)
		store(a, p->store);
	if (p->read_in & 1) {
		p->ahead = memory((a & 0x3f00) | p->latched, LOOK_2007, p->dots - 1);
		if (p->warm)						/* 18.3 */
			p->ahead = 0;
	}
	if (pulse & 1)
		p->v = (p->v + (p->ctrl & 4 ? 32 : 1)) & 0x7fff;		/* 15.1 */
	if (nes.region == PAL && line >= 265 && line < 311 && dot && !(dot & 1))
		p->oam_at++;							/* 23.3 */
}

/* ---------------------------------------------------------------- a pixel (sections 9, 12, 13, 16) */

static void pixel(ppu_t *p, unsigned x, bool on)
{
	unsigned background = 0, sprite = 0, place = 0, colour = 0, s;

	/* The units count to their X whether the chip draws or not; only what it draws moves their bits.  Behind a dot
	 * that was left out all of them give a pixel at once, without having counted */
	for (s = 0; s < 8; s++) {
		bool gives = p->left_out;

		if (p->sprite_x[s] == 0)
			p->begun |= (uint8_t)(1 << s);
		if (p->begun >> s & 1)
			gives = true;
		else
			p->sprite_x[s]--;
		if (!on || !gives)
			continue;
		if (!sprite) {							/* 12.1 */
			sprite = p->sprite_low[s] >> 7 | (p->sprite_high[s] >> 7) << 1;
			place = s;
		}
		p->sprite_low[s] = (uint8_t)(p->sprite_low[s] << 1);
		p->sprite_high[s] = (uint8_t)(p->sprite_high[s] << 1);
	}
	p->left_out = 0;

	if (on) {
		if (!(p->shown & SPRITES) || (x < 8 && !(p->mask & 4)))		/* 12.5, 12.6 */
			sprite = 0;
		if ((p->shown & BACKGROUND) && (x >= 8 || (p->mask & 2))) {
			background = (p->low >> (15 - p->fine) & 1) | (p->high >> (15 - p->fine) & 1) << 1;
			if (background)
				background |= (p->attr_low >> (7 - p->fine) & 1) << 2 |
					(p->attr_high >> (7 - p->fine) & 1) << 3;
		}
		if (p->zero && !place && sprite && background && x != 255)	/* 13.1, 13.3 */
			p->flags_in |= 0x40;
		colour = background;
		if (sprite && !(background && (p->sprite_attr[place] & 0x20)))	/* 12.2 */
			colour = 16 | (p->sprite_attr[place] & 3) << 2 | sprite;
	} else if ((p->v & 0x3f00) == 0x3f00) {					/* 16.6 */
		colour = p->v & 31;
	}
	p->waiting[x & 1] = p->pal[colour];
}

/* 9.5: between the choice of a colour and the end of its way through the chip 2001 can still make it grey */
static void leaves(const ppu_t *p, int line, int x)
{
	if (x >= 0 && x < 256 && !nes_blind)
		PICTURE(line, x, p->waiting[x & 1] & (p->mask & 1 ? 0x30 : 0x3f), p->mask);
}

/* ---------------------------------------------------------------- dots and lines */

/* line 240 begins: see the head of the file */
static void picture_done(ppu_t *p)
{
	unsigned bit;

	p->over = 1;
	for (bit = 0; bit < 8; bit++)						/* 4.2 */
		if (++p->faded[bit] >= (nes.region == NTSC ? 36 : 30)) {
			p->faded[bit] = 0;
			p->bus &= (uint8_t)~(1 << bit);
		}
	p->fetched = p->waiting[0] = p->waiting[1] = 0;
	p->low = p->high = 0;
	p->attr_low = p->attr_high = p->attr_next = 0;
	p->tile = p->attr = p->pattern_low = p->pattern_high = 0;
	p->oam_byte = p->looking = p->left = p->zero = p->begun = p->sprite_y = p->sprite_tile = 0;
	memset(p->sprite_low, 0, 8);
	memset(p->sprite_high, 0, 8);
	memset(p->sprite_attr, 0, 8);
	memset(p->sprite_x, 0, 8);
}

static void next_line(ppu_t *p)
{
	p->dot = 0;
	if (p->line == last_line()) {
		p->line = 0;
		p->odd ^= 1;							/* 5.4 */
	} else if (++p->line == 240) {
		picture_done(p);
	}
}

static void one_dot(void)
{
	ppu_t *const p = &nes.ppu;
	int line, dot;
	bool on, left_out = false;

	if (p->v_in & 1)
		p->v = p->t;
	if (p->shown_in & 1)
		p->shown = p->mask & RENDERING;
	p->flags |= p->flags_in;
	p->flags_in = 0;
	if (p->dot == 340 && p->line == 261 && nes.region == NTSC && p->odd && p->shown) {	/* 5.4 */
		next_line(p);
		p->left_out = left_out = true;
	}
	line = p->line;
	dot = p->dot;
	on = p->shown && (line < 240 || (line == last_line() && dot));
	if (on && !p->on)
		damage(p, dot);
	if (!on)
		idle_dot(p, line, dot);
	if (line < 240 && dot && dot <= 258) {
		if (nes.region != PAL)
			leaves(p, line, dot - 3);		/* its place is taken by the next one but one */
		if (dot <= 256)
			pixel(p, (unsigned)dot - 1, on);
		if (nes.region == PAL)
			leaves(p, line, dot - 1);
	}
	if (on)
		line_dot(p, line, dot, left_out);
	p->on = on;
	if (dot == 1 && line == flag_line()) {					/* 6.1, 6.4 */
		if (!p->no_flag)
			p->flags |= 0x80;
		p->no_flag = 0;
	}
	if (dot == 1 && line == last_line())					/* 2.7, 18.3 */
		p->flags = p->warm = 0;

	p->v_in >>= 1;
	p->shown_in >>= 1;
	p->read_in >>= 1;
	p->write_in >>= 1;
	p->dots++;
	if (++p->dot == 341)
		next_line(p);
}

/* Runs until so many dots are done since clock 0.  Behind the first dot of each clock the processor looks at the
 * interrupt line.  nmi keeps what it saw: bit 0 in the last clock, bit 1 in the one before, and so on */
static void next_dot(void)
{
	int32_t dot = nes.ppu.dots;

	one_dot();
	if (dot_of(ppu_clock_of(dot)) == dot)					/* 6.2 */
		nes.ppu.nmi = (uint8_t)(nes.ppu.nmi << 1 | (nes.ppu.flags & nes.ppu.ctrl) >> 7);
}
static void run_to(int32_t dots)
{
	while (nes.ppu.dots < dots)
		next_dot();
}

void ppu_to(int32_t clock) { run_to(dot_of(clock)); }
void ppu_maps(int32_t clock) { ppu_to(clock); }
unsigned ppu_address(int32_t clock) { ppu_to(clock); return nes.ppu.address; }

bool ppu_nmi(int32_t clock)
{
	run_to(dot_of(clock) + 1);			/* for who asks before anybody has let the next clock begin */
	return nes.ppu.nmi >> (ppu_clock_of(nes.ppu.dots - 1) - clock) & 1;
}

/* ---------------------------------------------------------------- the registers (sections 2, 3, 4, 14, 15) */

/* the chip makes the accesses of a line, as far as an access of the processor is concerned that begins now */
static bool rendering(const ppu_t *p)
{
	return p->shown && (p->line < 240 || p->line == last_line());
}

/* A read: these bits of v come from the chip and refresh the latch, the others come out of it (4.1) */
static uint8_t from_latch(ppu_t *p, uint8_t v, uint8_t driven)
{
	unsigned bit;

	p->bus = (p->bus & (uint8_t)~driven) | (v & driven);
	for (bit = 0; bit < 8; bit++)
		if (driven >> bit & 1)
			p->faded[bit] = 0;
	return p->bus;
}

uint8_t ppu_read(unsigned reg, int32_t clock)
{
	ppu_t *const p = &nes.ppu;
	uint8_t v;

	ppu_to(clock);
	switch (reg) {
	case 2:
		v = p->flags & 0x80;
		if (p->dot == 1 && p->line == flag_line())
			p->no_flag = 1;						/* 6.4 */
		p->flags &= 0x7f;
		p->second = 0;
		run_to(dot_of(clock) + 1);
		return from_latch(p, v | (p->flags & 0x60), 0xe0);
	case 4:
		run_to(dot_of(clock) + 1);
		return from_latch(p, p->on ? p->oam_byte : p->oam[p->oam_at], 0xff);	/* 14.3, 14.6 */
	case 7:
		p->read_in |= 1 << LATE_2007;
		run_to(dot_of(clock) + 1);
		if ((p->v & 0x3f00) == 0x3f00)					/* 15.2, 15.4 */
			return from_latch(p, p->pal[p->v & 31] & (p->mask & 1 ? 0x30 : 0x3f), 0x3f);
		return from_latch(p, p->ahead, 0xff);
	}
	return p->bus;
}

void ppu_write(unsigned reg, uint8_t v, int32_t clock)
{
	ppu_t *const p = &nes.ppu;

	ppu_to(clock);
	from_latch(p, v, 0xff);
	switch (reg) {
	case 0:
		if (p->warm)
			break;
		p->ctrl = v;
		p->t = (p->t & ~0xc00) | (v & 3) << 10;
		break;
	case 1:
		if (p->warm)
			break;
		p->mask = v;
		p->shown_in |= 1 << LATE_2001;
		break;
	case 3:
		p->oam_at = v;
		break;
	case 4:
		if (rendering(p) || (nes.region == PAL && p->line >= 265 && p->line < 311)) {
			p->oam_at = (p->oam_at + 4) & 0xfc;			/* 14.5, 23.3 */
		} else {
			p->oam[p->oam_at] = (p->oam_at & 3) == 2 ? v & 0xe3 : v;	/* 14.2 */
			p->oam_at++;
		}
		break;
	case 5:
		if (p->warm)
			break;
		if (!p->second) {
			p->t = (p->t & ~0x1f) | v >> 3;
			p->fine = v & 7;
		} else {
			p->t = (uint16_t)((p->t & 0xc1f) | (v & 7) << 12 | (v & 0xf8) << 2);
		}
		p->second ^= 1;
		break;
	case 6:
		if (p->warm)
			break;
		if (!p->second) {
			p->t = (uint16_t)((p->t & 0xff) | (v & 0x3f) << 8);
		} else {
			p->t = (p->t & 0x7f00) | v;
			p->v_in |= 1 << LATE_2006;
		}
		p->second ^= 1;
		break;
	case 7:
		p->store = v;
		p->write_in |= 1 << LATE_2007;
		break;
	}
}

/* ---------------------------------------------------------------- power, reset, states (section 18) */

/* The chip begins at the top of the picture, 30 dots before the program does: its first access is clock 7 */
static void begin(ppu_t *p)
{
	p->line = p->dot = 0;
	p->phase = 0;
	p->dots = dot_of(nes.clk) - 9;
	p->ctrl = p->mask = p->shown = p->on = 0;
	p->t = 0;
	p->fine = p->second = p->ahead = p->odd = p->nmi = 0;
	p->shown_in = p->v_in = p->read_in = p->write_in = p->no_flag = p->over = p->left_out = 0;
	p->warm = DEAF_AT_FIRST;
}

void ppu_power(void)
{
	ppu_t *const p = &nes.ppu;

	memset(p, 0, sizeof(*p));
	memset(p->pal, 0x0f, sizeof(p->pal));
	memset(p->oam, 0xff, sizeof(p->oam));
	memset(p->found, 0xff, sizeof(p->found));
	for (unsigned i = 2; i < 256; i += 4)
		p->oam[i] &= 0xe3;
	begin(p);
}

void ppu_reset(void) { begin(&nes.ppu); }		/* 18.1: v, memory, flags and the address of OAM stay */

void ppu_rebase(int32_t clocks)
{
	ppu_t *const p = &nes.ppu;
	int32_t dots = dot_of(clocks);

	if (nes.region == PAL)
		p->phase = (uint8_t)(16 * clocks + p->phase - 5 * dots);
	p->dots -= dots;
	p->over = 0;
}

void ppu_store(uint8_t *at, uint8_t v) { *at = v; }
void ppu_loaded(void) { }				/* everything is in nes */

bool ppu_fits(const ppu_t *p)
{
	unsigned i, colours = 0, twins = 0;

	for (i = 0; i < 32; i++)
		colours |= p->pal[i];
	for (i = 0; i < 16; i += 4)				/* 16.1: they are one and the same */
		twins |= p->pal[i] ^ p->pal[i + 16];
	colours |= p->waiting[0] | p->waiting[1];
	return p->line >= 0 && p->line <= last_line() && p->dot >= 0 && p->dot <= 340 && p->dots >= -9 &&
		p->dots <= 1 && !((p->v | p->t) & 0x8000) && p->fine < 8 && p->second < 2 && p->odd < 2 &&
		colours < 64 && !twins && p->phase < 5 && !(p->phase && nes.region != PAL) && p->over < 2 && p->warm < 2 &&
		p->no_flag < 2 && p->on < 2 && !(p->shown & ~RENDERING) && !(p->address & 0xc000) && p->attr < 4 &&
		p->attr_next < 4 && p->looking < 2 && p->left < 4 && p->found_at < 32 && p->found_full < 2 &&
		p->found_zero < 2 && p->zero < 2 && p->left_out < 2 && (p->shown_in || p->shown == (p->mask & RENDERING));
}

/* ---------------------------------------------------------------- for a fast processor: when will something happen? */

/* How many dots will be done when line 240 begins again, if rendering stays as it is */
static int32_t dots_until_over(void)
{
	const ppu_t *p = &nes.ppu;
	int32_t dots = p->dots + (240 - p->line) * 341 - p->dot;
	bool shown = (p->shown_in ? p->mask : p->shown) & RENDERING;

	if (p->line < 240)
		return dots;
	return dots + (last_line() + 1) * 341 - (nes.region == NTSC && p->odd && shown);	/* 5.4 */
}
static int32_t clock_behind(int32_t dot)	/* the first clock whose access comes behind so many dots */
{
	int32_t c = ppu_clock_of(dot);

	return dot_of(c) == dot ? c : c + 1;
}

int32_t ppu_nmi_at(int32_t from)
{
	const ppu_t *p = &nes.ppu;
	int32_t last = ppu_clock_of(p->dots - 1);			/* p->nmi knows the clocks until then */
	bool on = (p->flags & p->ctrl) >> 7;

	for (int32_t c = from; c <= last; c++)
		if ((p->nmi >> (last - c) & 3) == 1)
			return c;
	if (on)
		return p->nmi & 1 ? NEVER : last + 1;
	if (!(p->ctrl & 0x80) || p->line > flag_line() || (p->line == flag_line() && (p->dot > 1 || p->no_flag)))
		return NEVER;
	return clock_behind(p->dots + (flag_line() - p->line) * 341 + 1 - p->dot);
}

int32_t ppu_over_at(void)
{
	return nes.ppu.over ? 0 : clock_behind(dots_until_over());
}

int32_t ppu_flags_at(int32_t clock) { return clock + 1; }		/* nobody knows */
int32_t ppu_irq_at(void) { return 0; }

void ppu_sprites(const uint8_t *from, int32_t clock)
{
	for (unsigned i = 0; i < 256; i++)
		ppu_write(4, from[i], clock + 2 * (int32_t)i);
}
