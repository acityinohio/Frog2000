/* SPDX-License-Identifier: MIT
 *
 * lcd_fast.c: the picture chip of the fast version, without drawing: fast.h says what it owes to whom.  It gives what
 * lcd.c gives, but goes there in one step: where in the line the chip is follows from the clock, and everything else
 * from that.
 *
 * What happens by itself is little: an interrupt, an HBlank for the HDMA, the begin of the vertical blank and that of
 * the picture.  c.wake says when the next of these comes, and lcd_to() has nothing to do before but to count lines and
 * dots; go() does them.  All else is found out when somebody asks for it, or changes something on which it depends:
 *
 * - tell(): LY, the mode and the rest of STAT, and how long that stays so.
 * - settle(): which lines are over, and in which of them the window was.
 * - draw_due(): lines that are over go to the painter, as many at once as there are since the last time.
 * - length(): how long mode 3 lasts, x dots above 172.
 *
 * And there is a slow way: dot by dot with lcd.c's own code, which is in this file, too (c.slow).  It is for a line in
 * which something is written while it is drawn, or a DMA for the sprites begins or ends: slow_begin() draws it from its
 * begin once more, up to where the chip is.  When its last pixel has left, the lazy way goes on.  No game is known that
 * needs it for more than one or two lines of a picture.
 *
 * Numbers in brackets are of facts/lcd.md, with m in front of facts/machine.md.
 * No source of an emulator was read for it.
 */
#ifndef LCD
#define LCD "lcd.c"
#endif
#define RARE __attribute__((cold, noinline))
#define OFTEN __attribute__((noinline))

/* not among what is used all the time, but not small instead of fast, as what is RARE */
#define APART __attribute__((noinline, section(".text.unlikely")))

static void APART dot(void);
static void APART draw(void);
static void RARE change_lcdc(unsigned char, unsigned);
#define lcd_step simple_step
#define lcd_read simple_read
#define lcd_write simple_write
#include LCD
#undef lcd_step
#undef lcd_read
#undef lcd_write
#include "fast.h"

enum { FAR = 0x8000, PICTURE = DOTS_FRAME, VBLANK_AT = LINES_SHOWN * DOTS_LINE + 4, TOP_AT = PICTURE - VBLANK_AT };
/* Mode 3 lasts up to x = 7 + 7 + 10 * 11 dots longer than 172, and 2 more in line 0*: behind this dot it is over */
enum { LONGEST = 256 + 7 + 7 + 110 + 2 };

struct lcd_now lcd_now;

static struct {
	uint32_t at;			/* the clock up to which the chip is done */
	uint32_t wake;			/* lcd_to() has more to do than to count when this comes: the next of those below */
	uint32_t edge;			/* dot 4 of line 144, or dot 0 of line 0, whatever comes next */
	uint32_t rise;			/* the line to the STAT interrupt goes up.  Only if gb.lcd.stat is not 0 */
	uint32_t again;			/* while rise is before this, the next one is a line later, and nothing else comes */
	uint32_t hblank;		/* gb_hblank() is due.  Only if hdma is not 0 */
	uint32_t line_at;		/* dot 0 of the line under way */
	uint32_t moves;			/* all bits: the LCD is on; else 0 */
	uint32_t vblank;		/* the next dot 4 of line 144 */
	uint32_t due;			/* before this no line is over that the painter does not know */
	uint32_t wy_at;			/* in this dot WY was written: it is compared from the next one on */
	uint32_t off_at;		/* when the LCD was switched off */
	uint32_t switched;		/* in this dot the speed was, and rise is right, whatever else is new */
	uint16_t clear;			/* if the line under way is among those in done: its first dot of mode 0; 0: long ago */
	uint8_t unsure;			/* nothing happens at rise, but perhaps behind it: look again then */
	uint8_t early;			/* the same for hblank */
	uint8_t behind;			/* mode0() gave a clock that is before the one that it was asked for */
	uint8_t hdma;			/* gb.hdma_on, as wake knows it */
	uint8_t fast;			/* gb.fast, when rise was found */
	uint8_t slow;			/* dot by dot */
	uint8_t done;			/* so many lines of this picture are over: their last pixel has left */
	uint8_t drawn;			/* so many are in gb_picture, or will not be seen */
	uint8_t look;			/* the first line that this WY was compared with, or will be */
	uint8_t window_from;		/* if L.window_on: since this line */
	uint8_t x, x_from, x_to;	/* x of the lines x_from to x_to - 1 */
	uint8_t slow_line;		/* the last one that went dot by dot in this picture, or 255 */
	/* A DMA for the sprites runs while lines are shown.  The search finds no object then [6.8] */
	uint8_t bare_to;		/* the lines from drawn to this - 1 have no objects: it met all of their search */
	uint8_t bare_next;		/* the same for the picture to come */
	uint8_t hides;			/* line + 1: it has met the whole search so far */
	uint8_t calm;			/* line + 1: whatever it does, it means nothing to this line any more */
} c;

static int busy(void) { return gb.dma_wait || gb.dma_at <= 160; }		/* a DMA for the sprites */
static unsigned late(void) { return L.first && !L.line ? 2 : 0; }		/* in line 0* [4.4] */
static uint32_t sooner(uint32_t a, uint32_t b) { return gb_past(a, b) ? b : a; }

static int window_runs(void) { return L.lcdc & WINDOW && L.wx < 166u + gb.cgb; }	/* if L.window_on [7.2, 9.8] */
/* A DMG that had the window in this picture, and then switched it off: one dot too many where it would begin [9.16] */
static int one_more(void)
{
	return !gb.cgb && !(L.lcdc & WINDOW) && L.window_line && L.wx < 167 && !((L.wx + 1 + L.scx) & 7);
}

/* The clock moves on, but not behind c.edge */
static inline void move(uint32_t t)
{
	unsigned d = (t - c.line_at) & c.moves;

	c.at = t;
	if (__builtin_expect(d >= DOTS_LINE, 0)) {
		const unsigned k = d / DOTS_LINE, n = L.line + k;

		c.line_at += k * DOTS_LINE;
		d -= k * DOTS_LINE;
		L.line = n == LINES ? 0 : (uint8_t)n;
	}
	L.dot = (uint16_t)d;
}

/* ---------------------------------------------------------------- the length of mode 3 [7] */

/* x of line n: that under way, or a later one of this picture, if nothing is written until then */
static OFTEN unsigned measure(unsigned n)
{
	const unsigned s = L.scx & 7, wx = L.wx, height = L.lcdc & TALL ? 16 : 8;
	unsigned x = s, to = LINES_SHOWN, seen = 0, k = 0, before = ~0u;
	int on = L.window_on, split = 0;
	uint8_t at[10];

	if (!on) {
		if (L.wy >= c.look && L.wy <= n)
			on = 1;
		else if (L.wy > n && L.wy < to)
			to = L.wy;
	}
	if (on && window_runs()) {
		x += 6 + (!wx && s);
		split = 1;
	} else if (on && one_more())
		split = 2;
	c.x_from = (uint8_t)n;
	c.x_to = (uint8_t)to;
	c.x = (uint8_t)x;
	if ((L.first && !n) || n < c.bare_to) {					/* [4.6] */
		c.x_to = (uint8_t)(n + 1);
		return x;
	}
	if (!(gb.cgb || L.lcdc & OBJECTS))					/* [7.6] */
		return x;
	for (unsigned i = 0; i < 160; i += 4) {
		const unsigned row = n + 16 - gb.oam[i];

		if (row < height) {
			const unsigned ox = gb.oam[i + 1];
			unsigned j = k;

			if (to > n + height - row)
				to = n + height - row;
			if (ox < 168) {
				for (; j && at[j - 1] > ox; j--)
					at[j] = at[j - 1];
				at[j] = (uint8_t)ox;
				k++;
			}
			if (++seen == 10)
				break;
		} else if ((int)row < 0 && to > n - row)
			to = n - row;						/* it begins there */
	}
	c.x_to = (uint8_t)to;
	for (unsigned i = 0; i < k; i++) {					/* [7.3 to 7.5] */
		unsigned t = at[i] + s;

		if (split && at[i] > wx) {
			t = at[i] - wx - 1;
			if (split == 2)
				t = t < 9 ? (t < 5 ? t : 5) : t - 1;
			else if (!wx)
				t += s;
			t += 0x400;
		}
		if (t >> 3 == before)
			x += 6;
		else
			x += 11 - ((t & 7) < 5 && at[i] ? t & 7 : at[i] ? 5 : 0);
		before = t >> 3;
	}
	c.x = (uint8_t)x;
	return x;
}
static inline unsigned length(unsigned n) { return n >= c.x_from && n < c.x_to ? c.x : measure(n); }

/* The first dot of mode 0 in the line under way, which is one that is shown */
static unsigned clear(void)
{
	return c.done > L.line ? c.clear : 256 + late() + length(L.line);
}

/* what c.wake hangs on has changed: go() has to look */
static void look_again(void)
{
	c.wake = c.again = c.hblank = c.at;
	c.early = 1;
	if (c.at != c.switched) {
		c.rise = c.at;
		c.unsure = 1;
	}
}
/* Something has changed that x hangs on.  A line that is over keeps its own */
static void x_changes(void)
{
	c.x_to = 0;
	lcd_now.until = c.at;
	if (L.stat & 8 || c.hdma)
		look_again();
}

/* The first clock behind c.at in which the chip is at dot 256 + off + x of a line that is shown; or, if that is not
 * known yet, one before it (c.behind) */
static OFTEN uint32_t mode0(unsigned off)
{
	unsigned n = L.line;
	uint32_t at = c.line_at + 256 + off;

	c.behind = 0;
	if (n < LINES_SHOWN && L.dot < LONGEST) {
		const int over = c.slow && now.rest;			/* only a DMA keeps lcd.c's code at work */

		if (!over && (c.slow || (busy() && c.done <= n && c.bare_to <= n))) {
			c.behind = 1;
			return c.slow && now.on ? c.at + (8 + GB_WIDTH - now.x) + off : L.dot < 255 ? at - 1 : c.at + 1;
		}
		const uint32_t t = over ? c.at + 2 - now.rest + off : c.line_at + clear() + off;

		if (!gb_past(c.at, t))
			return t;
	}
	if (++n < LINES_SHOWN && (!busy() || n < c.bare_to))
		return at + DOTS_LINE + length(n);
	c.behind = 1;			/* OAM will be another one */
	return at - 1 + (n < LINES_SHOWN ? 1 : LINES + 1 - n) * DOTS_LINE;
}

/* ---------------------------------------------------------------- the STAT interrupt [5] */

/* what lcd.c's look() finds at this dot, as bits of STAT; but for mode 0 from its begin on */
static RARE unsigned sources(unsigned n, unsigned d)
{
	unsigned a = 0;
	int with = (int)n;

	if (d < 12) {
		if (d < 4) {
			with = !n ? 0 : d < 2 || gb.cgb ? (int)n - 1 : -1;
			if (n && n <= LINES_SHOWN)
				a = 8;
		} else if (n == LINES - 1 && d >= 8 && !gb.cgb)
			with = -1;
		if (d < 6 && d >= (n ? 2 : 4) && n <= LINES_SHOWN)
			a |= 0x20;
	} else if (n == LINES - 1)
		with = 0;
	if (d >= 4 ? n >= LINES_SHOWN : !n || n > LINES_SHOWN)
		a |= 0x10;
	return with == L.lyc ? a | 0x40 : a;
}

/* find_rise() for all that is not simple: several sources, and one can hide the begin of another [5.6] */
static void tell(void);
static RARE void find_rise_of_many(void)
{
	const unsigned s = L.stat;
	uint32_t top = c.line_at - L.line * DOTS_LINE, from = c.at;	/* top: dot 0 of line 0 */
	unsigned n = L.line, d = L.dot;

	tell();							/* for L.level */
	for (;;) {
		uint32_t t = top + PICTURE;			/* look again then */

		c.unsure = 1;
		if (s & 0x40 && L.lyc < LINES) {
			const uint32_t at = top + (L.lyc ? L.lyc * DOTS_LINE + 4u : (LINES - 1) * DOTS_LINE + 12u);

			if (!gb_past(from, at))
				t = at, c.unsure = 0;
		}
		if (s & 0x10 && !gb_past(from, top + VBLANK_AT) && gb_past(t, top + VBLANK_AT))
			t = top + VBLANK_AT, c.unsure = 0;
		if (s & 0x20) {
			const unsigned k = n + (d >= (n ? 2 : 4));
			const uint32_t at = top + (k <= LINES_SHOWN ? k * DOTS_LINE + (k ? 2u : 4u) : PICTURE + 4u);

			if (gb_past(t, at))
				t = at, c.unsure = 0;
		}
		if (s & 8) {
			const unsigned k = n + (d >= 256);	/* a later line, if from is not c.at */
			uint32_t at;

			if (from == c.at)
				at = mode0(!gb.fast);
			else {
				c.behind = k >= LINES_SHOWN || busy();
				at = top + (k < LINES_SHOWN ? k * DOTS_LINE : PICTURE) + 255u;
				if (!c.behind)
					at += 1 + !gb.fast + length(k);
			}
			if (!gb_past(at, t))
				t = at, c.unsure = c.behind;
		}
		c.rise = t;
		if (c.unsure)
			return;
		from = t;
		if (gb_past(t, top + PICTURE))
			top += PICTURE;
		n = (t - top) / DOTS_LINE;
		d = (t - top) % DOTS_LINE;
		if (t - 1 == c.at ? !L.level : !(sources(n, d - 1) & s))
			return;
	}
}

/* When does the line rise next, behind c.at?  gb.lcd.stat is not 0 */
static OFTEN void find_rise(void)
{
	c.fast = gb.fast;
	c.unsure = 0;
	if (L.stat == 8) {
		c.rise = mode0(!gb.fast);
		c.unsure = c.behind;
	} else if (L.stat == 0x40 && L.lyc < LINES) {
		c.rise = c.line_at - L.line * DOTS_LINE;
		c.rise += L.lyc ? L.lyc * DOTS_LINE + 4u : (LINES - 1) * DOTS_LINE + 12u;
		if (gb_past(c.at, c.rise))
			c.rise += PICTURE;
	} else
		find_rise_of_many();
}

/* ---------------------------------------------------------------- lines that are over, and their drawing */

/* the lines from - to-1 go to the painter, with what is there now */
static void stretch(unsigned from, unsigned to)
{
	int kind = 0;

	if (L.window_on) {
		kind = window_runs() ? 1 : one_more() ? 2 : 0;
		if (kind && from < c.window_from) {
			const unsigned part = c.window_from < to ? c.window_from : to;

			paint(from, part - 1, 0, 0);
			from = part;
		}
	}
	if (from < to)
		paint(from, to - 1, kind, L.window_line + from - c.done);
}
static RARE unsigned bare(unsigned from, unsigned to)
{
	const uint8_t lcdc = L.lcdc;

	if (to > c.bare_to)
		to = c.bare_to;
	L.lcdc &= (uint8_t)~OBJECTS;
	stretch(from, to);
	L.lcdc = lcdc;
	return to;
}
static OFTEN void flush(unsigned to)
{
	unsigned from = c.drawn;

	c.drawn = (uint8_t)to;
	if (from >= to || L.first || gb_blind)
		return;
	white = 0;
	if (from < c.bare_to)
		from = bare(from, to);
	if (from < to)
		stretch(from, to);
}

/* so many lines are over */
static void over(unsigned done, unsigned clear)
{
	c.clear = (uint16_t)clear;
	if (L.window_on && window_runs()) {
		const unsigned from = c.done > c.window_from ? c.done : c.window_from;

		if (done > from)
			L.window_line = (uint8_t)(L.window_line + done - from);
	}
	c.done = (uint8_t)done;
}

/* Which lines are over, and had they the window?  Gives a clock before which there will be no more */
static OFTEN uint32_t settle(void)
{
	const unsigned n = L.line, d = L.dot;
	uint32_t due = c.line_at + 256;
	unsigned done = n;

	if (!c.moves)
		return c.at + FAR;
	if (!L.window_on && L.wy >= c.look && L.wy <= n && L.wy < LINES_SHOWN && c.at != c.wy_at) {	/* [9.1] */
		L.window_on = 1;
		c.window_from = L.wy > c.done ? L.wy : c.done;
	}
	if (n >= LINES_SHOWN) {
		done = c.look = LINES_SHOWN;				/* a WY written from now on counts in no line */
		due += (LINES - n) * DOTS_LINE;
	}
	if (done > c.done)
		over(done, 0);
	if (d >= 256 && n < LINES_SHOWN) {
		if (c.done == n) {
			const unsigned clear = d >= LONGEST ? 0 : 256 + late() + length(n);

			if (d < clear)
				return due;
			over(n + 1, clear);
		}
		due += DOTS_LINE;
	}
	return due;
}

/* something is going to change on which lines depend that are over */
static OFTEN void draw_now(void)
{
	c.due = settle();
	if (c.drawn < c.done)
		flush(c.done);
}
static inline void draw_due(void)
{
	if (gb_past(c.at, c.due))
		draw_now();
}

/* ---------------------------------------------------------------- what it shows */

static void now_is(unsigned ly, unsigned mode, int same, unsigned level, uint32_t until)
{
	L.mode = (uint8_t)mode;
	L.ly = lcd_now.ly = (uint8_t)ly;
	L.same = (uint8_t)same;
	L.level = (L.stat & level) != 0;
	lcd_now.stat = (uint8_t)(0x80 | L.stat | same << 2 | mode);
	lcd_now.until = until;
}

/* the first dots of a line [3.9], the line 0*, and the LCD off */
static RARE void tell_rare(void)
{
	const unsigned n = L.line, d = L.dot, now_from = sources(n, d), zero = gb.fast ? 7 : gb.cgb ? 8 : 4;
	unsigned ly = n, mode;

	if (!c.moves) {
		now_is(0, 0, L.same, L.same << 6, c.at + FAR);
		return;
	}
	if (d >= 12) {
		now_is(0, 0, !L.lyc, now_from, c.line_at + 86);
		return;
	}
	if (d < 2)
		ly = n ? n - 1 : 0;
	else if (n == LINES - 1 && d >= zero)
		ly = 0;
	mode = n > LINES_SHOWN || (n == LINES_SHOWN && d >= 4) || (!n && d < (gb.cgb ? 4 : 2)) ? 1 :
		d >= 4 && n < LINES_SHOWN && !late() ? 2 : 0;
	now_is(ly, mode, now_from >> 6 & 1, now_from, c.at + 1);
	if (gb.cgb && n && d == (gb.fast ? 1 : 2))			/* in the middle of its change [2.8] */
		lcd_now.ly = (uint8_t)(n & (n - 1));
}

/* LY and STAT at this dot, and how long they stay */
static OFTEN void tell(void)
{
	const unsigned n = L.line, d = L.dot;
	unsigned ly = n, mode = 2, until = 84, level = 0, same;

	if (c.slow)				/* lcd.c's code has said it */
		return;
	if (d == 3 && n - 1 < LINES_SHOWN && c.moves) {		/* in normal speed the only one before the 6th */
		same = gb.cgb && n - 1 == L.lyc;
		now_is(n, 0, same, 0x28 | same << 6, c.at + 1);
		return;
	}
	if ((d < 12 && (d < 6 || n == LINES - 1)) || (L.first && d < 86 && !n) || !c.moves) {
		tell_rare();
		return;
	}
	if (n >= LINES_SHOWN) {
		mode = 1;
		level = 0x10;
		until = DOTS_LINE;
		if (n == LINES - 1)
			ly = 0;
	} else if (d >= 84) {
		mode = 3;
		until = d < 256 ? 256 : clear();
		if (d >= until) {
			mode = 0;
			level = 8;
			if (d == until && !gb.fast)
				level = 0;			/* [5.8] */
			until = d == until ? d + 1 : DOTS_LINE;
		}
	}
	same = ly == L.lyc;
	now_is(ly, mode, same, level | same << 6, c.line_at + until);
}
static inline void told(void)
{
	if (gb_past(c.at, lcd_now.until))
		tell();
}

/* ---------------------------------------------------------------- dot by dot */

static void slow_shows(void)
{
	c.line_at = c.at - L.dot;
	c.look = (uint8_t)(L.line + (L.dot == DOTS_LINE - 1));
	c.x_to = 0;
	c.due = c.at + FAR;
	lcd_now.until = c.at;
	lcd_now.stat = simple_read(0xff41);
	lcd_now.ly = simple_read(0xff44);
	look_again();
}

/* the clocks of the edges, and what is over, from L */
static RARE void find_place(void)
{
	const unsigned n = L.line, d = L.dot;

	c.moves = L.lcdc & ON ? ~0u : 0;
	c.line_at = c.at - d;
	c.vblank = c.line_at - n * DOTS_LINE + VBLANK_AT;
	c.edge = c.vblank;
	if (n > LINES_SHOWN || (n == LINES_SHOWN && d >= 4)) {
		c.edge += TOP_AT;
		c.vblank += PICTURE;
	}
	c.done = c.drawn = c.window_from = n < LINES_SHOWN ? (uint8_t)n : LINES_SHOWN;
	c.look = d == DOTS_LINE - 1 ? c.done + 1 : c.done;
	c.wy_at = c.due = lcd_now.until = c.at;
	c.switched = c.at - 1;
	c.x_to = c.hides = c.calm = 0;
	look_again();
}

/* lcd.c's code goes on for so many dots, or for an M-cycle in which v is written to register r.  What it is to know of a
 * DMA: the state at, wait.  But if that meets the whole search of this line, it is so, whatever stands in gb by now */
static RARE void slow_dots(unsigned dots, unsigned r, uint8_t v, uint8_t at, uint8_t wait)
{
	const uint8_t dma_at = gb.dma_at, dma_wait = gb.dma_wait;

	gb.dma_at = c.bare_to > L.line ? 1 : at;
	gb.dma_wait = c.bare_to > L.line ? 0 : wait;
	if (dots)
		simple_step(dots);
	else
		simple_write((uint16_t)(0xff40 | r), v);
	gb.dma_at = dma_at;
	gb.dma_wait = dma_wait;
}

/* The line under way is not over, and something happens to it that only lcd.c knows: it is drawn from its begin on with
 * what was there so far */
static RARE void slow_begin(void)
{
	const unsigned d = L.dot;
	const uint8_t iflag = gb.iflag;

	tell();
	draw_now();
	paint_lost(L.line);
	lcd_fresh();
	c.slow = 1;
	if (c.slow_line + 1 != L.line)
		last_goes_on = 0;
	if (d > 4) {
		L.dot = 4;
		slow_dots(d - 4, 0, 0, c.hides > L.line ? 1 : 161, 0);
		gb.iflag = iflag;
	}
	c.hides = 0;
	slow_shows();
}

/* 1: now is reached; 0: the lazy way goes on from c.at */
static RARE int slow_to(uint32_t to)
{
	while (old_game() || (!now.rest && (L.dot != 4 || L.objects) && L.line < LINES_SHOWN) ||
	       (busy() && L.line < LINES_SHOWN)) {
		/* so many dots at once: the last pixel is no nearer than the pixels that are left */
		unsigned n = now.on ? 8 + GB_WIDTH - now.x : L.dot < 80 ? 80 - L.dot : 1;

		if (c.at == to) {
			slow_shows();
			return 1;
		}
		if (n > to - c.at)
			n = to - c.at;
		slow_dots(n, 0, 0, gb.dma_at, gb.dma_wait);
		c.at += n;
		if (L.dot == 80 && L.line < LINES_SHOWN)
			paint_lost(L.line);
	}
	c.slow = 0;
	c.slow_line = L.line;
	find_place();
	paint_objects();				/* the DMA, or LCDC bit 2 */
	if (L.line < LINES_SHOWN && now.rest) {
		c.clear = now.rest == 4 ? 0 : (uint16_t)(L.dot + 2 - now.rest);	/* 1: it is the next dot */
		c.done = c.drawn = c.window_from = L.line + 1;
	}
	return 0;
}

/* ---------------------------------------------------------------- time goes on */

/* lcd.c's code writes to gb_picture */
static RARE void all_white(void)
{
	whiten();
	paint_loaded();
}

/* the vertical blank begins, or the picture */
static OFTEN void edge(void)
{
	lcd_now.until = c.at;			/* so that it does not become new again when the clock has run over */
	if (L.line) {
		gb.iflag |= INT_VBLANK;
		c.edge = c.at + TOP_AT;
		c.vblank = c.at + PICTURE;
		draw_now();
		if (L.first) {					/* [13.6] */
			L.first = 0;
			all_white();
		} else if (!gb_blind)
			gb_new = 1;
		return;
	}
	c.edge = c.vblank;
	c.due = c.at + 256;
	c.wy_at = c.switched = c.at - 1;
	c.done = c.drawn = c.look = c.x_to = c.window_from = c.hides = c.calm = 0;
	c.bare_to = c.bare_next;
	c.bare_next = 0;
	c.slow_line = 255;
	L.window_on = L.window_line = 0;
	paint_objects();					/* nobody has said whether a DMA was there */
}

/* A DMA for the sprites had OAM in the whole search so far (c.hides), and will not in the rest; or there is no rest */
static RARE void search_goes_on(void)
{
	const unsigned n = L.line, d = L.dot;
	unsigned i = d < 3 ? 0 : d < 83 ? (d - 3) / 2 : 40;		/* the first object that is still to come */

	while (i < 40 && !gb.dma_wait && n + 16u - gb.oam[4 * i] >= (L.lcdc & TALL ? 16 : 8))
		i++;
	if (i < 40)
		slow_begin();
	else {								/* none of the rest is in this line */
		c.bare_to = c.calm = (uint8_t)(n + 1);
		c.hides = 0;
		x_changes();
	}
}

/* x of the next line is that of this one, too.  (Behind x_changes() it never is) */
static int as_before(void) { return L.line >= c.x_from && L.line + 1 < c.x_to; }

static OFTEN void go_far(uint32_t to)
{
	if (c.hides && !busy())
		search_goes_on();
	if (c.slow && slow_to(to))
		return;
	if (!c.moves) {
		c.at = c.line_at = to;
		c.wake = to + FAR;
		c.hdma = gb.hdma_on;
		return;
	}
	if (c.hdma != gb.hdma_on) {
		c.hdma = gb.hdma_on;
		c.wake = c.hblank = c.at;
		c.early = 1;
	}
	while (gb_past(to, c.wake)) {
		const uint32_t t = c.wake;
		uint32_t wake;

		move(t);
		if (t == c.edge)
			edge();
		wake = c.edge;
		if (c.hdma) {					/* [m8.13] */
			if (gb_past(t, c.hblank)) {
				if (!c.early)
					gb_hblank();
				if (!c.early && as_before())
					c.hblank += DOTS_LINE;
				else {
					c.hblank = mode0(1);
					c.early = c.behind;
				}
			}
			wake = sooner(wake, c.hblank);
		}
		if (L.stat) {
			if (gb_past(t, c.rise)) {
				if (!c.unsure)
					gb.iflag |= INT_STAT;
				if (!c.unsure && L.stat == 8 && as_before() && t - 1 != c.switched)
					c.rise += DOTS_LINE;
				else
					find_rise();
			}
			wake = sooner(wake, c.rise);
		}
		c.wake = gb_past(t, wake) ? t + 1 : wake;
	}
	move(to);
	c.again = c.rise;
	if (c.hides)					/* it comes here again when the DMA may be over */
		c.wake = to;
	else if (L.stat == 8 && !c.unsure && !c.hdma && L.line < c.x_to && c.rise - 1 != c.switched &&
		 c.x_from <= L.line + gb_past(c.rise, c.line_at + DOTS_LINE))
		c.again = c.line_at + (c.x_to - 1 - L.line) * DOTS_LINE;
}

/* to to, which is not before c.wake.  Games with an interrupt in each HBlank come here in each line */
static OFTEN void go(uint32_t to)
{
	if (!gb_past(c.rise, c.again) && !gb.hdma_on) {
		gb.iflag |= INT_STAT;
		c.wake = c.rise += DOTS_LINE;
		if (!gb_past(to, c.wake)) {
			move(to);
			return;
		}
	}
	go_far(to);
}

void lcd_to(uint32_t to)
{
	if (gb_past(to, c.wake) || gb.hdma_on != c.hdma)
		go(to);
	else
		move(to);
}

/* A DMA for the sprites is under way in the dots that come now: it writes to OAM, and hides it from the search.  A line
 * whose whole search it meets has no objects, and needs no slow way: many games begin it so late in the vertical blank
 * that it is there in the first lines */
static RARE void oam_moves(void)
{
	const unsigned n = L.line, d = L.dot;

	if (!c.moves || n >= LINES_SHOWN || c.slow)
		return;
	if (c.hides == n + 1) {
		if (d >= 83 || !dma_has_oam())
			search_goes_on();
		return;
	}
	if (c.calm == n + 1 && !gb.dma_wait)
		return;
	x_changes();
	if (c.bare_to < n || (c.bare_to == n && d > 4))
		draw_now();
	paint_objects();
	if (c.bare_to > n)
		return;
	if (d <= 4 && dma_has_oam()) {
		c.hides = (uint8_t)(n + 1);
		c.wake = c.at;
	} else if (c.done > n)
		c.calm = (uint8_t)(n + 1);
	else if (d > 4 || (gb.dma_wait && d + gb_dots() > 4))
		slow_begin();
}
/* The same for the whole rest of it at once: 1, and nobody has to go in steps.  But not if the search of a line would
 * meet it only in part, nor if it is there while a line with objects is drawn */
RARE int lcd_dma(void)
{
	const unsigned n = L.line;
	unsigned e = L.dot + (gb.dma_wait ? gb.dma_wait + 159u : 160u - gb.dma_at) * gb_dots(), to = n;

	if (!c.moves)
		return 1;
	if (c.slow || c.fast != gb.fast)
		return 0;
	for (; e >= DOTS_LINE; e -= DOTS_LINE)				/* it is over at dot e of line to */
		to++;
	if (n >= LINES_SHOWN && to < LINES - 1)
		return 1;
	if (e > DOTS_LINE - 24)						/* in gb.oam it may be 6 M-cycles later */
		return 0;
	if (n >= LINES_SHOWN) {
		if (to >= LINES && e >= 83)
			c.bare_next = (uint8_t)(to - LINES + 1);
		return to < LINES || e >= 83;
	}
	if ((to < LINES_SHOWN && e < 83) || (L.dot < 256 && c.bare_to <= n))
		return 0;
	if (c.bare_to <= n) {
		draw_now();
		if (c.done <= n)
			return 0;
	}
	x_changes();
	paint_objects();
	c.bare_to = (uint8_t)(to < LINES_SHOWN ? to + 1 : LINES_SHOWN);
	return 1;
}

/* The speed was switched in this dot: then mode 0 is a source from its first dot on, or from its second one [5.8] */
static RARE void speed_changes(void)
{
	c.fast = gb.fast;
	lcd_now.until = c.at;
	if (!c.moves)
		return;
	if (busy()) {							/* lcd_dma() was wrong about its end */
		c.bare_next = 0;
		if (c.bare_to > L.line) {
			c.bare_to = L.line + 1;
			if (L.dot < 83) {
				c.hides = c.slow ? 0 : c.bare_to;
				c.bare_to--;
				c.wake = c.at;
			}
		}
		x_changes();
	}
	if (c.slow || !L.stat)
		return;
	look_again();
	if (!(L.stat & 8) || L.line >= LINES_SHOWN || L.dot != clear())
		return;
	c.switched = c.at;
	if (gb.fast && !(L.stat & 0x40 && L.line == L.lyc)) {
		c.rise = c.at + 1;
		c.unsure = 0;
		return;
	}
	c.at++;								/* not in the next dot: it has just done so */
	L.dot++;
	find_rise();
	L.dot--;
	c.at--;
}
static RARE void step_rarely(unsigned dots)
{
	if (c.fast != gb.fast)
		speed_changes();
	while (busy()) {						/* HALT: the DMA stands still for many dots */
		const unsigned n = (L.dot < 84 ? 84 : DOTS_LINE) - L.dot;

		oam_moves();
		if (dots <= n)
			break;
		lcd_to(c.at + n);
		dots -= n;
	}
	lcd_to(c.at + dots);
}
void lcd_step(unsigned dots)
{
	if (busy() || c.fast != gb.fast)
		step_rarely(dots);
	else
		lcd_to(c.at + dots);
}

/* ---------------------------------------------------------------- what the processor finds */

/* lcd.c asks it for OAM */
static void rests(void)
{
	if (c.slow)
		return;
	now.rest = 0;
	if (L.line < LINES_SHOWN && L.mode == 0 && L.dot >= 256)
		now.rest = L.dot == clear() ? 2 : 4;
}

uint8_t lcd_read(uint16_t a)
{
	lcd_to(gb.clock);
	told();
	if (a == 0xff41)
		return lcd_now.stat;
	if (a == 0xff44)
		return lcd_now.ly;
	rests();
	return simple_read(a);
}

/* ---- FF40-FF4B: each write is an M-cycle of its own, and the new value counts from a certain dot in it [11.1] */

static RARE void slow_write(unsigned r, uint8_t v)
{
	slow_dots(0, r, v, gb.dma_at, gb.dma_wait);
	c.at = gb.clock;
	slow_shows();
}

/* the LCD is switched on or off */
static RARE void power(uint8_t v)
{
	const unsigned n = gb_dots();

	lcd_to(gb.clock - n + (gb.cgb ? n : 2));
	tell();
	if (c.moves && !c.slow) {				/* a CGB shows it if the run ends with this M-cycle */
		draw_now();
		if (L.line < LINES_SHOWN && c.done <= L.line && L.dot > 80)
			slow_begin();
	}
	if (L.first)
		all_white();						/* it was, up to now */
	change_lcdc(v, 0);
	c.at = c.off_at = gb.clock;
	c.bare_to = c.bare_next = 0;
	find_place();
	c.slow = c.moves && old_game();
	if (!L.first) {
		if (!gb.cgb)
			c.off_at--;
		return;
	}
	paint_objects();
	if (!gb.cgb)
		c.wy_at--;						/* WY = 0 counts at once */
}

/* STAT, LYC: they count behind the M-cycle */
static RARE void write_sources(unsigned r, uint8_t v)
{
	uint8_t level;

	lcd_to(gb.clock);
	tell();
	if (r == 5)
		L.lyc = v;
	else {
		if (!gb.cgb && !L.level) {				/* as if FF were written first [5.11] */
			L.stat = 0x78;
			tell();
			if (L.level)
				gb.iflag |= INT_STAT;
		}
		L.stat = v & 0x78;
	}
	level = L.level;
	tell();
	if (L.level && !level)
		gb.iflag |= INT_STAT;
	look_again();
}

static RARE void write_wy(uint8_t v)
{
	lcd_to(gb.clock - gb_dots() + 2);
	if (L.line < LINES_SHOWN) {
		settle();
		if (!L.window_on) {
			c.look = (uint8_t)(L.line + (L.dot == DOTS_LINE - 1));
			c.wy_at = c.at;
			x_changes();
		}
	}
	L.wy = v;
	lcd_to(gb.clock);
}

/* In a line that is shown, and with a new value, or when lcd.c's code is at work.  1: it is done */
static RARE int write_in_line(unsigned r, uint8_t v)
{
	/* the value is used from this dot of the M-cycle on, counted from 1 */
	static const uint8_t first[12] = { 1, 5, 3, 3, 5, 5, 5, 2, 2, 2, 3, 3 };
	const unsigned d = L.dot;

	if (!c.slow) {
		draw_due();
		if (c.done > L.line || (d + 5 <= 82 && !(!r && (L.lcdc ^ v) & TALL && d + gb_dots() > 4)))
			return 0;
		if (r == 10 ? L.window_on || v != L.line || !(L.lcdc & WINDOW || !gb.cgb) :
		    d >= 256 - 8 && d + first[r] > 255 + late() + length(L.line)) {	/* too late for this line */
			if (r != 10) {
				over(L.line + 1u, clear());
				draw_now();
			}
			return 0;
		}
		slow_begin();
	}
	slow_write(r, v);
	return 1;
}

static void write_lcd(unsigned r, uint8_t v)
{
	uint8_t *const reg = &L.lcdc + r - (r > 6);

	lcd_step(gb.clock - gb_dots() - c.at);
	if (busy())
		oam_moves();
	if (r == 4 || (*reg == v && r != 1)) {
		lcd_to(gb.clock);
		return;
	}
	if (!r && (L.lcdc ^ v) & ON) {
		power(v);
		return;
	}
	if (!c.slow) {
		if (r == 1 || r == 5) {
			write_sources(r, v);
			return;
		}
		if (gb.cgb && r >= 7 && r <= 9) {
			lcd_to(gb.clock);
			*reg = v;
			return;
		}
	}
	if (((L.line < LINES_SHOWN && c.moves) || c.slow) && write_in_line(r, v))
		return;
	if (r == 10) {
		write_wy(v);
		return;
	}
	lcd_to(gb.clock);
	draw_due();
	if (!r && (L.lcdc ^ v) & TALL)
		paint_objects();
	*reg = v;
	if (L.line < LINES_SHOWN && (!r || r == 3 || r == 11))
		x_changes();
}

static RARE void write_rare(uint16_t a, uint8_t v)
{
	told();
	if (a < 0xff00) {					/* OAM */
		rests();
		if (a >= 0xfea0 || !oam_open(1))
			return;
		if (c.moves && !c.slow) {
			draw_now();
			if (L.line < LINES_SHOWN && c.done <= L.line && L.dot > 4)
				slow_begin();
		}
		gb.oam[a & 0xff] = v;
		paint_objects();
		x_changes();
		return;
	}
	if (a == 0xff6c && L.opri != (v & 1) && c.moves && !c.slow) {
		draw_now();
		if (L.line < LINES_SHOWN && c.done <= L.line && L.dot > 4)
			slow_begin();
	}
	simple_write(a, v);
}

void lcd_write(uint16_t a, uint8_t v)
{
	if (a >= 0xff40 && a < 0xff4c) {
		write_lcd(a & 15, v);
		return;
	}
	lcd_to(gb.clock);
	if (a < 0xa000) {
		uint8_t *p = gb.vram + (L.vbk << 13 | (a & 0x1fff));

		if (*p == v)
			return;
		told();
		if (L.mode != 3) {
			draw_due();
			*p = v;
			paint_memory(a & 0x1000 ? 2 : 1);
		}
	} else if ((a == 0xff69 || a == 0xff6b) && !old_game()) {
		uint8_t *index = a == 0xff69 ? &L.bgpi : &L.obpi, *ram = a == 0xff69 ? L.bgp_ram : L.obp_ram;
		const unsigned i = *index & 63;

		told();
		if (L.mode != 3 && ram[i] != v) {
			draw_due();
			ram[i] = v;
			paint_colours(i + (a == 0xff6b ? 64 : 0), 1);
		}
		if (*index & 0x80)
			*index = (uint8_t)(0x80 | ((i + 1) & 63));
	} else
		write_rare(a, v);
}

/* ---------------------------------------------------------------- what comes next */

static RARE uint32_t next_rarely(unsigned want)
{
	uint32_t t = c.at + FAR;

	if (!c.moves)
		return t;
	if (c.slow && old_game())
		return c.at + 1;
	if (want & INT_VBLANK)
		t = sooner(t, c.vblank);
	if (want & INT_STAT && L.stat) {
		if (c.fast != gb.fast)
			speed_changes();
		if (gb_past(c.at, c.rise))
			find_rise();
		t = sooner(t, c.rise);
	}
	return t;
}
uint32_t lcd_next(unsigned want)
{
	uint32_t t = c.at + FAR;

	if (c.slow || !c.moves)
		return next_rarely(want);
	if (want & INT_VBLANK)
		t = sooner(t, c.vblank);
	if (want & INT_STAT && L.stat) {
		if (c.fast != gb.fast || gb_past(c.at, c.rise))	/* something has changed */
			return next_rarely(want);
		t = sooner(t, c.rise);
	}
	return t;
}
uint32_t lcd_hblank(void)
{
	if (c.hdma && !c.slow && !gb_past(c.at, c.hblank))
		return c.hblank;
	return !c.moves ? c.at + FAR : c.slow && old_game() ? c.at + 1 : mode0(1);
}

uint32_t lcd_open(void)
{
	const unsigned n = L.line, d = L.dot;
	uint32_t t = c.line_at + 80;

	if (!c.moves)
		t = c.at + FAR;
	else if (c.slow)
		return c.at;
	else if (n >= LINES_SHOWN)
		t += (LINES - n) * DOTS_LINE;
	else if (d >= 256 && d >= clear())
		t += n == LINES_SHOWN - 1 ? (LINES - n) * DOTS_LINE : DOTS_LINE;
	else if (d >= 40)
		return c.at;
	draw_due();
	paint_memory(3);
	return t;
}

/* ---------------------------------------------------------------- begin and end */

void lcd_done(void)
{
	const uint8_t blind = gb_blind;
	const int off = c.moves ? L.first : c.at != c.off_at;

	if (gb.cpu.halted == HALT_STOP) {		/* gb_picture has been filled with one colour meanwhile */
		if (!c.slow)
			settle();
		if (off && !blind)
			white = gb.cgb ? lcd_rgb(0x7fff) : lcd_grey[0];		/* it was that before */
		else if (c.drawn < c.done && !L.first && !blind)
			white = 0;
		gb_blind = 1;
		paint_loaded();
	}
	if (!c.slow) {
		tell();
		draw_now();
		if (c.moves && L.line < LINES_SHOWN && c.done <= L.line && L.dot > 4 && c.at != c.off_at)
			slow_begin();			/* so that all of gb.lcd is right */
	}
	if (off)
		all_white();
	gb_blind = blind;
}

void lcd_loaded(void)
{
	c.at = c.off_at = gb.clock;
	c.fast = gb.fast;
	lcd_fresh();
	paint_loaded();
	c.bare_to = c.bare_next = 0;
	find_place();
	c.slow = c.moves && (old_game() || (L.line < LINES_SHOWN && L.dot > 4));
	if (c.slow)
		slow_shows();
}
