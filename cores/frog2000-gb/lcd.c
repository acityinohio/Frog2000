/* SPDX-License-Identifier: MIT
 *
 * lcd.c: the picture chip, dot by dot.  The simple version: it is the judge of the fast one.
 *
 * How it works.  dot() does one dot of the line under way, from the list of events in [3.9]: LY, mode, what LYC is
 * compared with, the search for objects, and then the drawing, draw().  Behind each dot look() works out the line to
 * the STAT interrupt.  Nothing knows beforehand when mode 3 will end: that comes from the drawing.
 *
 * Dots are counted so that LY has the new number from dot 2 of its line on [2.2]; the dots of M-cycle c of a line are
 * 4c to 4c + 3.  The line after the LCD was switched on is different and is called line 0* [4.4].
 *
 * What is where.  In gb.lcd is all that is alive when a run of gb_frame() ends: in the vertical blank, before dot 80 of
 * a line, or with the LCD off.  Its fields and when they change:
 *   lcdc ... wx, vbk, opri, the palettes   when written
 *   line, dot      with each dot: the one just done.  LCD off: 0
 *   ly             dot 2; 0 from dot 4 of line 153 on (CGB: 8, in double speed 7)
 *   mode           dot 4: 2 or, in line 144, 1; dot 84: 3 (0*: 86); behind the last pixel: 0; DMG: dot 2 of line 0: 0
 *   same           LY = LYC: looked at behind each dot and each write to LYC.  LCD off: as it was
 *   level          the same, and each write to STAT
 *   first          1 from switching on to dot 4 of line 144
 *   window_on      0 from dot 0 of line 0 on, 1 from the first dot of a line 0-143 on in which it is WY
 *   window_line    0 from dot 0 of line 0 on, one more at each start of the window
 *   objects, object_...   what the search has found in this line.  Filled from dot 5 to 83, one object in two dots; all
 *                  0 from the last pixel to the next search
 * In "now" is what is alive only while a line is drawn.  It is made at dot 81 from gb alone.  So whoever has set gb.lcd
 * himself to any dot below 80 of a line (or to a line of the vertical blank) calls lcd_fresh(), and lcd_step() goes on
 * from there.  lcd_write() works in the same way then: one call for an M-cycle.
 *
 * Left out on purpose: the damage that a DMG does to OAM when its processor touches it in mode 2 [14]; what STOP does
 * to a picture under way [6.9]; that the screen shows the first picture of a program that switches the LCD off and on
 * all the time [13.3].
 *
 * A DMG game on a CGB is nothing that this core does.  But most test programs for the drawing of the CGB are such
 * games, so old_game() is here: shades go through BGP and OBP, there are no attributes, and the boot program's colours
 * are set.
 *
 * Numbers in brackets are of facts/lcd.md, with m in front of facts/machine.md.
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "gb.h"

struct gb_shown gb_shown;
uint8_t gb_new, gb_blind;

#define L gb.lcd
/* LCDC */
enum { BACK = 1, OBJECTS = 2, TALL = 4, MAP = 8, TILES = 0x10, WINDOW = 0x20, WINDOW_MAP = 0x40, ON = 0x80 };
/* attributes of an object, or of a tile on the CGB [10.4, 12.4] */
enum { BEHIND = 0x80, FLIP_Y = 0x40, FLIP_X = 0x20, OBP1 = 0x10, BANK = 8, PALETTE = 7 };

static int old_game(void) { return gb.cgb && !(cart.rom[0x143] & 0x80); }
/* line 0*.  It begins with dot 5, 6 or 7: what comes in dot 2 or 4 of a line does not come in it [2.4, 2.5] */
static int first_line(void) { return L.first && !L.line; }

static struct {
	uint8_t on;			/* the line is being drawn: from dot 81 to its last pixel */
	uint8_t rest;			/* 1: the dot of the last pixel, 2, 3: the first two of mode 0, 4: later */

	/* X: pixels that have left the FIFO.  The first 8 lie left of the screen [8.7] */
	uint8_t x;
	uint8_t x_was, x_was_before;	/* at the begin of this dot, and of the one before */
	uint8_t thrown;			/* pixels thrown away for the lower bits of SCX [8.6] */
	uint8_t scrolled;		/* they are enough */

	/* the FIFO of the background: left pixels from at on.  Place 0 is for the one pixel too many [9.9] */
	uint8_t back[9], back_flags[9], at, left;
	/* that of the objects: pixel X in place X % 8 */
	uint8_t front[8], front_flags[8], front_from[8];

	/* the fetcher */
	uint8_t step;			/* f in the sheet [8.1]; 6: the tile is ready; 7: a dot before 0 */
	uint8_t tile, tile_flags, row, plane[2];
	int8_t glitch;			/* CGB: LCDC bit 4 has become 1 (1) or 0 (-1) in this very dot [11.8] */

	uint8_t window;			/* it runs */
	uint8_t window_row, window_column;
	uint8_t met;			/* X was where it starts, in the dot before */
	uint8_t met_at;			/* X when that counted last, or 255 */

	uint8_t done[10];		/* objects that have been fetched */
	uint8_t object;			/* the one being fetched, and 1; 0: none */
	uint8_t object_step;		/* 1-6 [10.6] */
	uint8_t object_plane[2];
	uint8_t objects_on;		/* LCDC bit 1 as the fetch of objects sees it [11.1] */

	uint8_t bgp_old;		/* DMG: BGP before the write, in the one dot where both count [11.3] */
	uint8_t edge;			/* DMG: the pixel at the left edge is still on its way [11.4] */
	uint8_t edge_back, edge_bgp;	/* from the dot in which it left the FIFO; the rest counts a dot later */
} now;
/* CGB: the last byte that the drawing has read from 8000-8FFF [11.9].  On a console it goes on from line to line.  Here
 * that is so only behind a line in which LCDC bit 4 was written while it was drawn, else a line begins with 0: then
 * lcd_fast.c does not have to know it of lines that nobody has disturbed.  It is not in gb: only colours hang on it, a
 * run never ends while a line is drawn, and a picture begins with 0 */
static uint8_t last, last_goes_on;

/* ---------------------------------------------------------------- the screen */

static uint16_t white;			/* all of gb_picture has this colour; 0: not */
static void whiten(void)		/* [13.1, 13.2] */
{
	if (gb_blind || (white && gb_picture[0][0] == white))	/* machine.c makes it black in STOP mode */
		return;
	white = gb.cgb ? lcd_rgb(0x7fff) : lcd_grey[0];
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		for (unsigned x = 0; x < GB_WIDTH; x++)
			gb_picture[y][x] = white;
	gb_new = 1;
}

/* CGB: the palettes of background and objects as colours of our screen.  They cannot change while a line is drawn */
static uint16_t colour[2][32];
static void make_colours(void)
{
	static uint8_t from[2][64];
	static uint8_t made;

	if (made && !memcmp(from[0], L.bgp_ram, 64) && !memcmp(from[1], L.obp_ram, 64))
		return;
	made = 1;
	memcpy(from[0], L.bgp_ram, 64);
	memcpy(from[1], L.obp_ram, 64);
	for (unsigned k = 0; k < 2; k++)
		for (unsigned i = 0; i < 32; i++)
			colour[k][i] = lcd_rgb((from[k][2 * i] | (unsigned)from[k][2 * i + 1] << 8) & 0x7fff);
}

/* A pixel leaves for the screen: who is in front, and what colour is it?  back, front: numbers 0-3 [12] */
static void show(unsigned x, unsigned back, unsigned back_flags, unsigned front, unsigned front_flags, unsigned bgp)
{
	const int shades = !gb.cgb || old_game();
	const unsigned p = front_flags & OBP1 ? 1 : 0;
	unsigned n;

	if (gb_blind || L.first)
		return;
	if (shades && !(L.lcdc & BACK))
		back = 0;
	if (!(L.lcdc & OBJECTS) || (back && L.lcdc & BACK && (back_flags | front_flags) & BEHIND))
		front = 0;
	if (shades)
		n = (front ? (unsigned)L.obp[p] >> 2 * front : bgp >> 2 * back) & 3;
	else
		n = front ? front : back;
	if (gb.cgb)
		gb_picture[L.line][x] = front ? colour[1][4 * (shades ? p : front_flags & PALETTE) + n] :
			colour[0][4 * (back_flags & PALETTE) + n];
	else
		gb_picture[L.line][x] = lcd_grey[n];
}

/* ---------------------------------------------------------------- the STAT interrupt [5] */

/* the line that LYC is compared with at this dot, or -1: none [3.1 to 3.3] */
static int compared(void)
{
	const int d = L.dot, n = L.line;

	if (n == 153 && d >= 12)
		return 0;
	if (n == 153 && d >= 8 && !gb.cgb)
		return -1;
	if (!n || d >= 4)
		return n;
	return gb.cgb || d < 2 ? n - 1 : -1;
}

/* One line leads to the interrupt: one of four sources, if its bit in STAT is set.  It asks when it goes from 0 to 1 */
static void look(void)
{
	const unsigned d = L.dot, n = L.line;
	unsigned sources = 0;

	if (L.lcdc & ON) {
		L.same = compared() == L.lyc;
		if (d >= 4 ? now.rest >= (gb.fast ? 2 : 3) : n >= 1 && n <= 144)	/* mode 0, to dot 4 [5.8] */
			sources |= 8;
		if (d >= 4 ? n >= 144 : !n || n > 144)					/* mode 1 [5.7] */
			sources |= 0x10;
		if (d < 6 && d >= (n ? 2 : 4) && n <= 144 && !first_line())		/* mode 2: a pulse [5.3] */
			sources |= 0x20;
	}
	if (L.same)
		sources |= 0x40;
	if (sources & L.stat) {
		if (!L.level)
			gb.iflag |= INT_STAT;
		L.level = 1;
	} else
		L.level = 0;
}

/* ---------------------------------------------------------------- objects: the search in mode 2 */

/* The DMA has OAM for itself in this M-cycle: it copies a byte at its end */
static int dma_has_oam(void) { return gb.dma_at < 160 || gb.dma_wait == 1; }

static void search(unsigned i)		/* object i [10.1, 10.2, 6.8] */
{
	const uint8_t *o = gb.oam + 4 * i;

	if (L.objects == 10 || dma_has_oam() || L.line + 16u - o[0] >= (L.lcdc & TALL ? 16 : 8))
		return;
	L.object_n[L.objects] = (uint8_t)i;
	L.object_y[L.objects] = o[0];
	L.object_x[L.objects++] = o[1];
}
static void forget(void)
{
	L.objects = 0;
	memset(L.object_n, 0, 10);
	memset(L.object_y, 0, 10);
	memset(L.object_x, 0, 10);
}

/* ---------------------------------------------------------------- the drawing */

static void begin(void)
{
	memset(&now, 0, sizeof(now));
	now.on = 1;
	now.met_at = 255;
	now.objects_on = L.lcdc & OBJECTS;
	if (!last_goes_on)
		last = 0;
	last_goes_on = 0;
	if (!gb_blind && !L.first)
		white = 0;
}

static uint8_t video(unsigned bank, unsigned a) { return gb.vram[bank << 13 | (a & 0x1fff)]; }

/* the line of the map or of the window that is under way */
static uint8_t map_row(void) { return now.window ? now.window_row : (uint8_t)(L.line + L.scy); }

static void fetch_number(void)
{
	unsigned a, column;

	if (now.window && !(L.lcdc & WINDOW))		/* it goes on until here [9.10] */
		now.window = 0;
	/* [8.8]: the CGB puts it together one dot earlier [8.9] */
	column = now.window ? now.window_column : (unsigned)((gb.cgb ? now.x_was_before : now.x_was) + L.scx) >> 3;
	now.row = map_row();
	a = (L.lcdc & (now.window ? WINDOW_MAP : MAP) ? 0x1c00u : 0x1800u) + (now.row >> 3) * 32u + (column & 31);
	now.tile = video(0, a);
	now.tile_flags = gb.cgb && !old_game() ? video(1, a) : 0;
}

static void fetch_plane(unsigned p)
{
	const unsigned bank = now.tile_flags & BANK ? 1 : 0;
	unsigned in = gb.cgb ? now.row : map_row(), low;	/* the DMG adds SCY anew [11.6] */

	in = 2 * ((now.tile_flags & FLIP_Y ? ~in : in) & 7) + p;
	low = now.tile * 16u + in;				/* of the tiles at 8000 */
	now.plane[p] = video(bank, L.lcdc & TILES || now.tile >= 0x80 ? low : low + 0x1000);	/* [1.3] */
	if (!gb.cgb)
		return;
	if (now.glitch > 0)					/* [11.9] */
		now.plane[p] = last;
	if (now.glitch < 0)					/* [11.10] */
		now.plane[p] = now.tile;
	if (L.lcdc & TILES || now.glitch < 0)
		last = video(bank, low);
}

static void fetch(void)						/* [8.1] */
{
	switch (now.step) {
	case 1: fetch_number(); break;
	case 3: fetch_plane(0); break;
	case 5: fetch_plane(1); break;
	case 7: now.step = 0; return;
	default: break;
	}
	if (now.step < 6)
		now.step++;
}

static void push(void)						/* [8.2] */
{
	for (unsigned i = 0; i < 8; i++) {
		const unsigned bit = now.tile_flags & FLIP_X ? i : 7 - i;

		now.back[1 + i] = (uint8_t)((now.plane[0] >> bit & 1) | (now.plane[1] >> bit & 1) << 1);
		now.back_flags[1 + i] = now.tile_flags;
	}
	now.at = 1;
	now.left = 8;
	now.step = 0;
	now.window_column++;
}

/* Does the window start here?  [9] */
static void window(void)
{
	/* WX 0: the pixels that SCX throws away count, too [9.7].  DMG: never with WX 166 [9.8] */
	const int here = now.x + (L.wx ? 0 : now.thrown) == L.wx + 1 && (gb.cgb || L.wx != 166);
	const int late = now.met && !now.window && !gb.cgb;	/* it is remembered for one dot [9.12] */
	const int can = L.window_on && now.left && !now.object;

	now.met = here && can;
	if (!now.left || now.x == now.met_at)
		return;
	if ((now.met || late) && !now.window && L.lcdc & WINDOW) {	/* [9.3] */
		now.window = 1;
		now.window_row = L.window_line++;
		now.window_column = 0;
		now.left = 0;
		/* WX 0 and SCX: the pixel that was thrown away counts as one of the window's, its dot is lost [9.7] */
		now.step = !L.wx && now.thrown ? 7 : 0;
		now.met_at = now.x;
		return;
	}
	/* One pixel too many: the window runs already, or, DMG, it is switched off but was seen in a line above [9.9,
	 * 9.15, 9.16].  That it must have been seen, and WX 0 is no exception: windesync-validate's picture of a Super
	 * Game Boy together with age's stat-mode-sprites, where it was not [O25] */
	if (can && now.x == L.wx + 1 && !now.step &&
	    (now.window || (!gb.cgb && L.window_line && !(L.lcdc & WINDOW)))) {
		now.back[--now.at] = 0;
		now.back_flags[now.at] = 0;
		now.left++;
		now.met_at = now.x;
	}
}

/* ---- an object is fetched [10.6].  Its tile and attributes: in a DMA it is the word that is being written [6.8] */
static const uint8_t *object_word(unsigned i)
{
	return gb.oam + (dma_has_oam() ? (gb.dma_wait == 1 ? 0 : gb.dma_at & 0xfe) : 4 * L.object_n[i] + 2);
}
static uint8_t object_plane(unsigned i, unsigned p)		/* [10.3, 10.15] */
{
	const uint8_t *w = object_word(i);
	const unsigned tall = L.lcdc & TALL, row = L.line + 16u - L.object_y[i];

	return video(gb.cgb && !old_game() && w[1] & BANK ? 1 : 0,
		(w[0] & (tall ? 0xfeu : 0xffu)) * 16 + 2 * ((w[1] & FLIP_Y ? ~row : row) & (tall ? 15 : 7)) + p);
}
static void object_mix(unsigned i)				/* [10.9, 10.10] */
{
	const uint8_t flags = object_word(i)[1], n = L.object_n[i];

	for (unsigned k = 0; k < 8; k++) {
		const unsigned bit = flags & FLIP_X ? k : 7 - k, to = (now.x + k) & 7;
		const unsigned c = (now.object_plane[0] >> bit & 1) | (now.object_plane[1] >> bit & 1) << 1;

		if (c && (!now.front[to] || (gb.cgb && !L.opri && n < now.front_from[to]))) {
			now.front[to] = (uint8_t)c;
			now.front_flags[to] = flags;
			now.front_from[to] = n;
		}
	}
}
static int object(void)						/* 1: it holds the pixels up in this dot */
{
	unsigned i = now.object - 1u;

	if (!now.object) {
		if (!now.left || !(gb.cgb || now.objects_on))	/* the CGB fetches them anyway [10.12, O13] */
			return 0;
		for (i = 0; i < L.objects && (now.done[i] || L.object_x[i] != now.x); i++)
			;
		if (i == L.objects)
			return 0;
		now.object = (uint8_t)(i + 1);
		now.object_step = 1;
	}
	if (now.object_step == 1) {
		if (now.step < 5)				/* first the fetcher gets that far */
			return 1;
		if (!gb.cgb && !now.objects_on) {		/* [10.13] */
			now.object = 0;
			return 0;
		}
	}
	if (now.object_step == 3)
		now.object_plane[0] = object_plane(i, 0);
	if (now.object_step == 5)
		last = now.object_plane[1] = object_plane(i, 1);
	if (now.object_step++ == 6) {
		object_mix(i);
		now.done[i] = 1;
		now.object = 0;
	}
	return 1;
}

static void pixel(void)						/* one leaves both FIFOs [8.13] */
{
	const unsigned k = now.x & 7, back = now.back[now.at], flags = now.back_flags[now.at];

	if (now.x == 8 && !gb.cgb) {
		now.edge = 1;
		now.edge_back = (uint8_t)back;
		now.edge_bgp = L.bgp;
	} else {
		if (now.x >= 8)
			show(now.x - 8u, back, flags, now.front[k], now.front_flags[k], L.bgp | now.bgp_old);
		now.front[k] = 0;
	}
	now.x++;
}

static void draw(void)						/* a dot of it, in the order of [8.3] */
{
	now.x_was_before = now.x_was;
	now.x_was = now.x;
	if (now.edge) {
		now.edge = 0;
		show(0, now.edge_back, 0, now.front[0], now.front_flags[0], now.edge_bgp);
		now.front[0] = 0;
	}
	if (!now.left && now.step == 6)
		push();
	window();
	if (!object() && now.left) {
		if (now.thrown == (L.scx & 7))
			now.scrolled = 1;
		if (now.scrolled)
			pixel();
		else
			now.thrown = (now.thrown + 1) & 7;
		now.at++;
		now.left--;
		if (now.x == 8 + GB_WIDTH) {
			now.on = 0;
			now.rest = 1;
			forget();
			return;
		}
	}
	fetch();
}

/* ---------------------------------------------------------------- a dot [3.9] */

void lcd_fresh(void)
{
	now.on = now.rest = 0;
}

static void shown_line(unsigned n, unsigned d)
{
	const unsigned mode3 = first_line() ? 86 : 84;			/* [4.4] */

	if (L.wy == n)							/* [9.1, O11] */
		L.window_on = 1;
	if (d == 2 && !n && !gb.cgb)
		L.mode = 0;
	if (d == 4)
		L.mode = 2;
	if (d & 1 && d >= 5 && d <= 83 && !first_line())		/* [10.1, 14.1, 4.6] */
		search((d - 5) / 2);
	if (d == mode3) {
		L.mode = 3;
		if (gb.cgb && !gb_blind)	/* from here on they are closed for the processor [6.2] */
			make_colours();
	}
	if (now.rest && now.rest < 4)
		now.rest++;
	if (now.rest == 2)
		L.mode = 0;
	if (now.rest == 3)
		gb_hblank();						/* [m8.13] */
	if (now.on)
		draw();
	else if (d == mode3 - 3)
		begin();
}

static void dot(void)
{
	unsigned n, d;

	if (++L.dot == DOTS_LINE) {
		L.dot = 0;
		if (++L.line == LINES)
			L.line = L.window_on = L.window_line = last = 0;	/* [9.1, 9.4] */
		lcd_fresh();
	}
	n = L.line;
	d = L.dot;
	if (d == 2)
		L.ly = (uint8_t)n;
	if (n == 153 && d == (gb.fast ? 7 : gb.cgb ? 8 : 4))
		L.ly = 0;
	if (n < LINES_SHOWN)
		shown_line(n, d);
	else if (n == LINES_SHOWN && d == 4) {
		L.mode = 1;
		gb.iflag |= INT_VBLANK;					/* [5.2] */
		if (L.first) {						/* the picture is ready [13.6] */
			whiten();
			L.first = 0;
		} else if (!gb_blind)
			gb_new = 1;
	}
	look();
}

void lcd_step(unsigned dots)
{
	if (!(L.lcdc & ON) || L.first)
		whiten();
	if (L.lcdc & ON)
		while (dots--)
			dot();
}

/* ---------------------------------------------------------------- what the processor finds [6] */

static int shown(void) { return L.lcdc & ON && L.line < LINES_SHOWN; }

static int video_open(int write)
{
	if (L.mode == 3)
		return gb.cgb && !write && !gb.fast && first_line() && L.dot < 88;	/* [6.3] */
	return gb.cgb || write || !shown() || first_line() || L.dot < 80 || L.dot >= 84;	/* [6.1] */
}
static int oam_open(int write)
{
	const unsigned d = L.dot;

	if (!shown())
		return 1;
	if (now.rest >= 2)
		return !(now.rest == 2 && gb.cgb && !gb.fast && !write);		/* [6.5] */
	if (first_line())
		return write ? d < 84 : L.mode != 3;					/* [6.3] */
	return d < 2 || (write && !gb.cgb && (d < 4 || (d >= 80 && d < 84)));		/* [6.1, 6.2] */
}

uint8_t lcd_read(uint16_t a)
{
	if (a < 0xa000)
		return video_open(0) ? video(L.vbk, a) : 0xff;
	if (a < 0xff00) {
		if (!oam_open(0))
			return 0xff;
		if (a < 0xfea0)
			return gb.oam[a & 0xff];
		return gb.cgb ? (uint8_t)((a >> 4 & 15) * 0x11) : 0;	/* [m2.8, m2.10] */
	}
	switch (a & 0xff) {
	case 0x40: return L.lcdc;
	case 0x41: return (uint8_t)(0x80 | L.stat | L.same << 2 | L.mode);
	case 0x42: return L.scy;
	case 0x43: return L.scx;
	case 0x44:
		if (gb.cgb && L.line && L.dot == (gb.fast ? 1 : 2))	/* in the middle of its change [2.8] */
			return L.line & (L.line - 1);
		return L.ly;
	case 0x45: return L.lyc;
	case 0x47: return L.bgp;
	case 0x48: case 0x49: return L.obp[a & 1];
	case 0x4a: return L.wy;
	case 0x4b: return L.wx;
	case 0x4f: return L.vbk | 0xfe;
	case 0x68: return L.bgpi | 0x40;
	case 0x69: return L.mode == 3 ? 0xff : L.bgp_ram[L.bgpi & 63];	/* [6.2, O17] */
	case 0x6a: return L.obpi | 0x40;
	case 0x6b: return L.mode == 3 ? 0xff : L.obp_ram[L.obpi & 63];
	case 0x6c: return L.opri | 0xfe;
	default: return 0xff;
	}
}

static void write_palette(uint8_t *index, uint8_t *ram, uint8_t v)	/* [1.6] */
{
	if (old_game())
		return;
	if (L.mode != 3)
		ram[*index & 63] = v;
	if (*index & 0x80)
		*index = (uint8_t)(0x80 | ((*index + 1) & 63));
}

/* ---- FF40-FF4B: each write is an M-cycle of its own, and the new value counts from a certain dot in it [11.1] */

/* LCDC, some of its bits.  left: dots of this M-cycle that are still to come */
static void change_lcdc(uint8_t v, unsigned left)
{
	const uint8_t was = L.lcdc;

	L.lcdc = v;
	if (!((was ^ v) & ON))
		return;
	L.line = L.window_on = L.window_line = L.mode = L.ly = 0;
	lcd_fresh();
	forget();
	L.first = v & ON ? 1 : 0;
	L.dot = (uint16_t)(!L.first ? 0 : (gb.fast ? 6 : 7) - left);		/* [2.4, 2.5] */
	look();								/* [4.2, 4.3] */
	if (!L.first)
		gb_hblank();						/* [m8.16] */
}
static void write_lcdc(uint8_t v)
{
	/* so many dots of the M-cycle have gone when these bits change */
	static const uint8_t bits[2][4] = { { TALL, 0, 0xff, 0 }, { 0, 0, 0, WINDOW | TILES | TALL | OBJECTS | BACK } };
	const unsigned n = gb_dots();

	for (unsigned i = 0; i <= n; i++) {
		const unsigned m = i < n ? bits[gb.cgb][i] : 0xff;	/* double speed: all at the end [11.11] */

		/* The DMG's fetch of objects sees the new one a dot before the pixels do [11.1].  Each time, not only
		 * behind the first dot: begin() in the middle of this M-cycle takes it from L.lcdc, and that is old */
		if (i)
			now.objects_on = v & OBJECTS;
		now.glitch = !gb.cgb || i == n || !((v ^ L.lcdc) & m & TILES) ? 0 : v & TILES ? 1 : -1;
		if (now.glitch && now.on)
			last_goes_on = 1;
		if (m)
			change_lcdc((uint8_t)((L.lcdc & ~m) | (v & m)), n - i);
		if (i < n)
			lcd_step(1);
	}
}

static void write_register(uint16_t a, uint8_t v)
{
	/*				LCDC STAT SCY SCX LY LYC DMA BGP OBP0 OBP1 WY WX */
	static const uint8_t from[2][12] = {
		{ 0, 4, 2, 2, 4, 4, 4, 1, 1, 1, 2, 3 }, { 0, 4, 4, 4, 4, 4, 4, 1, 1, 1, 2, 4 } };
	unsigned left = gb_dots(), at = from[gb.cgb][a - 0xff40];

	if (a == 0xff40) {
		write_lcdc(v);
		return;
	}
	if (at > left)
		at = left;
	lcd_step(at);
	left -= at;
	switch (a & 0xff) {
	case 0x41:
		if (!gb.cgb) {						/* as if FF were written first [5.11] */
			L.stat = 0x78;
			look();
		}
		L.stat = v & 0x78;
		look();
		break;
	case 0x42: L.scy = v; break;
	case 0x43: L.scx = v; break;
	case 0x45:
		L.lyc = v;
		look();
		break;
	case 0x47:
		now.bgp_old = gb.cgb ? 0 : L.bgp;
		L.bgp = v;
		lcd_step(1);
		left--;
		now.bgp_old = 0;
		break;
	case 0x48: case 0x49: L.obp[a & 1] = v; break;
	case 0x4a: L.wy = v; break;
	case 0x4b: L.wx = v; break;
	default: break;
	}
	lcd_step(left);
}

void lcd_write(uint16_t a, uint8_t v)
{
	if (a < 0xa000) {
		if (video_open(1))
			gb.vram[L.vbk << 13 | (a & 0x1fff)] = v;
	} else if (a < 0xff00) {
		if (a < 0xfea0 && oam_open(1))
			gb.oam[a & 0xff] = v;
	} else if (a < 0xff4c)
		write_register(a, v);
	else
		switch (a & 0xff) {
		case 0x4f: L.vbk = v & 1; break;
		case 0x68: L.bgpi = v & 0xbf; break;
		case 0x69: write_palette(&L.bgpi, L.bgp_ram, v); break;
		case 0x6a: L.obpi = v & 0xbf; break;
		case 0x6b: write_palette(&L.obpi, L.obp_ram, v); break;
		case 0x6c: L.opri = v & 1; break;
		default: break;
		}
}

/* ---------------------------------------------------------------- power on */

void lcd_power(void)				/* as the boot program leaves it [1.7, 1.8, m3.2, m9.7] */
{
	memset(&L, 0, sizeof(L));
	lcd_fresh();
	white = 0;
	L.lcdc = ON | TILES | BACK;
	L.bgp = 0xfc;
	L.obp[0] = L.obp[1] = gb.cgb && !old_game() ? 0 : 0xff;
	L.line = 153;
	L.dot = 399;
	L.mode = 1;
	L.same = 1;
	if (!gb.cgb)
		return;
	L.bgpi = 0x88;
	L.obpi = 0x90;
	memset(L.bgp_ram, 0xff, 64);
	for (unsigned i = 1; i < 64; i += 2)
		L.bgp_ram[i] = 0x7f;
	if (old_game()) {
		static const uint16_t set[2][4] = { { 0x7fff, 0x1bef, 0x6180, 0 }, { 0x7fff, 0x421f, 0x1cf2, 0 } };

		for (unsigned i = 0; i < 4; i++)
			for (unsigned k = 0; k < 2; k++) {
				L.bgp_ram[2 * i + k] = (uint8_t)(set[0][i] >> 8 * k);
				L.obp_ram[2 * i + k] = L.obp_ram[2 * i + 8 + k] = (uint8_t)(set[1][i] >> 8 * k);
			}
		L.opri = 1;
	}
}
