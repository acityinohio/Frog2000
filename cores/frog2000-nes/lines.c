/* SPDX-License-Identifier: MIT
 *
 * lines.c: the picture chip without drawing, by arithmetic.  ppu.c says what has to come out, dot by dot.
 *
 * The chip is in one of three phases:
 *
 * IDLE	It reads nothing for itself: the lines 240 to 260, and all lines as long as rendering is off.  Nothing happens there but
 *	what the program does, and the flag in line 241.  An access does at once all that it does (an address in v works two dots
 *	later, 2007 takes five: nobody can see it before the clock behind the next one).  Only if the very next clock brings another
 *	access to the chip (INC 2007) this is taken back, and the dots are done one by one: undo().
 * LINES	It draws.  Nothing is done until somebody asks or changes something.  The unit of this phase is what makes one line of
 *	the picture: dot 257 of the line before it to its dot 256 (UNIT, below).  A change closes the lines before it, as a run
 *	(lines.h), and then goes into the unit in which it comes: into all of it, if nothing of it was used there before, or it
 *	cuts the line into parts.
 * EXACT	The dots are done one by one by the code of ppu.c, which is taken in here as it is.  That is right for all that is not
 *	worth a short way, and slow.
 *
 * What is in nes.ppu is right only in the phase EXACT, and after ppu_rebase(): see idle_to() and replay().
 *
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "nes.h"
#include "lines.h"

static bool dots_shown;				/* what one_dot() draws is wanted */
static void stored(uint8_t *at, uint8_t v);
#define PICTURE(line, x, c, mask) \
	do { if (dots_shown) nes_picture[line][x] = nes_rgb[(c) | ((mask) & 0xe0) << 1]; } while (0)
#define STORE(at, v) stored(at, v)
#define ppu_to simple_to
#define ppu_nmi simple_nmi
#define ppu_read simple_read
#define ppu_write simple_write
#define ppu_power simple_power
#define ppu_reset simple_reset
#define ppu_rebase simple_rebase
#define ppu_loaded simple_loaded
#define ppu_nmi_at simple_nmi_at
#define ppu_over_at simple_over_at
#define ppu_flags_at simple_flags_at
#define ppu_irq_at simple_irq_at
#define ppu_sprites simple_sprites
#include "ppu.c"
#undef ppu_to
#undef ppu_nmi
#undef ppu_read
#undef ppu_write
#undef ppu_power
#undef ppu_reset
#undef ppu_rebase
#undef ppu_loaded
#undef ppu_nmi_at
#undef ppu_over_at
#undef ppu_flags_at
#undef ppu_irq_at
#undef ppu_sprites

#define COLD __attribute__((noinline, cold))
#define SELDOM(x) __builtin_expect(!!(x), 0)
#define OFTEN(x) __builtin_expect(!!(x), 1)
#define P (&nes.ppu)
typedef uint32_t __attribute__((may_alias)) word_t;

#ifdef LINES_COUNT				/* test/lines.c wants to know which ways were taken */
#include <stdio.h>
unsigned lines_ways[64];
const char *lines_way_names[64];
#define WAY(n, name) (lines_ways[n]++, lines_way_names[n] = name)
#else
#define WAY(n, name) (void)0
#endif

run_t lines_runs[RUNS];
unsigned lines_n;
banks_t lines_banks[BANK_SETS];
colours_t lines_colours[COLOUR_SETS];

/* ---------------------------------------------------------------- what this file knows beside nes.ppu */

/* UNIT: unit u makes line u.  Offset 0 is dot 257 of line u - 1, 84 is dot 0 of line u and 340 its dot 256.  Unit 0 begins in the
 * pre-render line, and the dots 1 to 256 there have the offsets -256 to -1; unit 240 is over with offset 83.
 *	0	v takes the column of t (unit 0: in 23 to 47 also the row)
 *	4 + 8s, 6 + 8s		both patterns of sprite s are read
 *	TILE(k), k = 0 to 33	tile k: its number, in +2 its colours, in +4 and +6 its pattern; v goes on behind +7
 *	85 + x	pixel x
 *	149 to 340	the sprites of the next line are looked for */
enum { UNIT = 341, O_SPRITE = 4, O_ZERO = 84, O_PIXEL = 85, O_SEARCH = 149 };
#define TILE(k) ((int)(k) < 2 ? 64 + 8 * (int)(k) : 69 + 8 * (int)(k))

enum { IDLE, LINES, EXACT };
typedef struct {				/* a piece of a line: tiles from number k on */
	uint16_t v;				/* as if tile 0 were also from this piece */
	uint8_t k, table, banks;
} tiles_t;
typedef struct { uint8_t x, fine, mask; } dots_t;	/* and dots from x on */
enum { PIECES = 16, LOGGED = 96 };
typedef struct { int32_t clock; uint16_t t; uint8_t reg, v, second, banks; } log_t;

static struct {
	/* accesses in the clocks from .. end - 1 have a short way */
	int32_t from, end;
	int32_t oam_end;			/* PAL: from here on the address of OAM runs (23.3), and 2003 and 2004 have none */
	int32_t still;				/* LINES: until this clock every read of 2002 gives what is in nes.ppu.flags */
	int32_t known;				/* nes.ppu.nmi is right up to this clock, and did not change behind it */
	uint8_t phase;
	uint8_t hot;				/* clock from - 1 follows an access to 2007: 1 a write, 2 a read */
	uint8_t was;				/* nes.ppu.ahead before this read, or the colour before this write */
	uint8_t irq_known;
	int32_t irq_at;
	uint8_t a12;				/* the board counts steps, and steps_to() does them */
	uint8_t slow;				/* this board needs the dots one by one */
	uint8_t every;				/* and it wants to see each address, also in the blank */
	uint8_t simple;				/* so do the places of patterns as they are now */
	uint8_t map_in_chr;			/* a map lies in the memory for patterns */
	uint8_t needs;				/* noted lines need the memory and the sprites as they are */
	uint8_t dirty;				/* a state was loaded: there may be something under way in a line, though none is drawn */
	uint8_t new_colours;			/* the colours have changed since the last set was made */
	uint8_t bank, banks_used, colour, colours_used;	/* sets: the last one that was made, and how many painter_draw() needs */
	/* lines with rendering off */
	int32_t fill_from;			/* the dot behind the last one that is noted */
	uint16_t fill;				/* its colour: backdrop() */
	uint16_t fill_store, fill_step;		/* hot: the colour behind the last access to 2007 from its dots + 2 on, and from + 4 on */
	/* the phase LINES */
	int32_t u0, over;			/* the dots of unit 0, offset 0 and of line 240, dot 0 */
	uint8_t skip;				/* dot 340 of the pre-render line is left out */
	int16_t first, unit;			/* the first line that is not noted; the unit of the last change: then first is the same */
	uint8_t nt, nd;
	uint8_t column, row;			/* v has got its column for unit first; its row: unit 0 */
	uint8_t sprites_read, sprite_ctrl, sprite_banks;	/* they were read for line first with these */
	int32_t asked;				/* the dot in which ppu_to() was called: banks change there */
	int32_t hit, ninth;			/* the dots before which the bits 6 and 5 of 2002 go up, as far as is known now */
	uint8_t hit_known, ninth_known;
	int16_t hit_from, ninth_from;		/* lines before these are done */
	int16_t step_u, step_o;			/* all accesses of the chip before this one have been seen by the board */
	uint16_t back_v;			/* of the last line that close_lines() closed */
	/* where replay() begins: the beginning of unit back_u in which nobody changed anything */
	int16_t back_u;				/* -1: dot 1 of the pre-render line, from back */
	uint8_t back_whole;			/* all of back is right, else only the registers */
	uint8_t back_bank;
	uint8_t logged;				/* changes since then */
	int16_t log_unit;			/* the unit of the last one */
	int16_t drawn;				/* EXACT: pixels of this line before this one are noted */
	tiles_t tiles[PIECES];
	dots_t dots[PIECES];
	log_t log[LOGGED];
	ppu_t back;
} L;

static uint8_t slots[241];			/* 8 x 16: bit s: place s of found[] is a sprite with patterns in the upper half, or empty */
static uint8_t slots_known, slots_all;		/* all: no place has one in the lower half */

static uint8_t nobody[0x400];			/* what a program reads where nobody answers: the address */

/* ---------------------------------------------------------------- where is a dot? */

static inline int place(int32_t dot, int *offset)	/* the answer is the unit */
{
	int32_t d = dot - L.u0;

	if (d >= 83 && L.skip)
		d++;
	if (d < 0) {
		*offset = d;
		return 0;
	}
	*offset = (int)((uint32_t)d % UNIT);
	return (int)((uint32_t)d / UNIT);
}
static inline int32_t dot_at(int unit, int offset)
{
	return L.u0 + unit * UNIT + offset - (L.skip && (unit || offset > 83));
}

/* ---------------------------------------------------------------- the line of the interrupt (6.2) */

static void nmi_to(int32_t clock)
{
	int32_t n = clock - L.known;
	unsigned on = (P->flags & P->ctrl) >> 7;

	if (n <= 0)
		return;
	P->nmi = (uint8_t)(n > 7 ? 0u - on : (unsigned)P->nmi << n | ((1u << n) - 1) * on);
	L.known = clock;
}

/* ---------------------------------------------------------------- what the painter needs */

static void draw(void)
{
	painter_draw();
	lines_n = L.needs = 0;
	L.banks_used = PIECES + 2;				/* that many may be in use by a line that is not noted */
	L.colours_used = 1;
}

static void stored(uint8_t *at, uint8_t v)
{
	if (*at == v)
		return;
	if (L.needs)
		draw();
	*at = v;
	if (cart.chr_ram && (uintptr_t)(at - cart.chr_ram) < cart.chr_ram_size) {
		tiles_changed(at);
		lines_maps_written |= L.map_in_chr;
	} else {
		lines_maps_written = 1;
	}
}

static run_t *new_run(unsigned kind, int first, int end)
{
	run_t *r;

	if (SELDOM(lines_n >= RUNS))
		draw();
	r = &lines_runs[lines_n++];
	memset(r, 0, sizeof(*r));
	r->kind = (uint8_t)kind;
	r->first = (uint8_t)first;
	r->end = (uint8_t)end;
	return r;
}

/* The colours as they are now get a number.  Behind it new_run() must not draw: first this, then the run */
static unsigned colours_now(void)
{
	if (L.new_colours) {
		const word_t *now = (const word_t *)P->pal, *last = (const word_t *)lines_colours[L.colour].pal;
		uint32_t other = 0;

		L.new_colours = 0;
		for (unsigned i = 0; i < 8; i++)
			other |= now[i] ^ last[i];
		if (other) {
			if (L.colours_used == COLOUR_SETS)
				draw();
			L.colours_used++;
			L.colour = (L.colour + 1) % COLOUR_SETS;
			memcpy(lines_colours[L.colour].pal, now, 32);
		}
	}
	return L.colour;
}

/* The same for the places of patterns and maps.  The answer is false if the painter cannot draw from there */
static bool banks_now(void)
{
	banks_t *b;

	nes_vrd_new = 0;
	if (L.banks_used == BANK_SETS)
		draw();
	L.banks_used++;
	L.bank = (L.bank + 1) % BANK_SETS;
	b = &lines_banks[L.bank];
	L.simple = 0;
	for (unsigned i = 0; i < 8; i++) {
		const uint8_t *p = (const uint8_t *)(nes_vrd[i] + (i << 10));

		b->chr[i] = p;
		if (!(cart.chr && (uintptr_t)(p - cart.chr) < cart.chr_size) &&
				!(cart.chr_ram && (uintptr_t)(p - cart.chr_ram) < cart.chr_ram_size))
			L.simple = 1;
	}
	L.map_in_chr = 0;
	for (unsigned i = 0; i < 4; i++) {
		b->map[i] = nes_vrd[8 + i] ? (const uint8_t *)(nes_vrd[8 + i] + ((8 + i) << 10)) : nobody;
		if (cart.chr_ram && (uintptr_t)(b->map[i] - cart.chr_ram) < cart.chr_ram_size)
			L.map_in_chr = 1;
	}
	return !L.simple;
}

/* nes_vrd_new is also set when somebody makes the tables anew and everything lies where it was */
static bool banks_as_they_were(void)
{
	const banks_t *b = &lines_banks[L.bank];
	uintptr_t other = 0;

	for (unsigned i = 0; i < 8; i++)
		other |= (nes_vrd[i] + (i << 10)) ^ (uintptr_t)b->chr[i];
	for (unsigned i = 0; i < 4; i++)
		other |= (nes_vrd[8 + i] ? nes_vrd[8 + i] + ((8 + i) << 10) : (uintptr_t)nobody) ^ (uintptr_t)b->map[i];
	return !other;
}

/* ---------------------------------------------------------------- rendering off: one colour */

static inline unsigned backdrop(void)				/* 16.6 */
{
	unsigned c = (P->v & 0x3f00) == 0x3f00 ? P->v & 31 : 0;

	return (P->pal[c] & (P->mask & 1 ? 0x30u : 0x3fu)) | (P->mask & 0xe0u) << 1;
}
static void note_fill(int line, int from, int end)		/* pixels */
{
	if (from < end && !nes_blind) {
		run_t *r = new_run(RUN_COLOUR, line, line + 1);

		r->from = (uint8_t)from;
		r->to = (uint8_t)(256 - end);
		r->backdrop = L.fill & 63;
		r->mask = (uint8_t)(L.fill >> 1 & 0xe0);
	}
}
/* All pixels before this dot have the colour L.fill; nes.ppu.dots and line are those of some dot in the picture */
static void fill_to(int32_t dot)
{
	int32_t zero = P->dots - P->line * UNIT - P->dot;	/* dot 0 of line 0 */
	int32_t a = L.fill_from - zero, b = dot - zero;
	int line = a < 0 ? 0 : (int)(a / UNIT), end = b < 0 ? 0 : (int)(b / UNIT);
	int from = a < 0 ? 0 : a % UNIT - 1, to = b < 0 ? 0 : b % UNIT - 1;

	L.fill_from = dot;
	from = from < 0 ? 0 : from > 256 ? 256 : from;
	to = to < 0 ? 0 : to > 256 ? 256 : to;
	if (end > 240)
		end = 240, to = 0;
	if (line < end && from) {
		note_fill(line++, from, 256);
		from = 0;
	}
	if (line < end && !nes_blind) {
		run_t *r = new_run(RUN_COLOUR, line, end);

		r->backdrop = L.fill & 63;
		r->mask = (uint8_t)(L.fill >> 1 & 0xe0);
	}
	if (end < 240)
		note_fill(end, from, to);
}
static void fill_is(unsigned colour, int32_t from)
{
	if (colour != L.fill) {
		fill_to(from);
		L.fill = (uint16_t)colour;
	}
}

/* ---------------------------------------------------------------- phases */

static void begin_lines(void);
static void begin_fill(void)
{
	L.fill_from = P->dots;
	L.fill = (uint16_t)backdrop();
}
static COLD void be_exact(void)
{
	WAY(0, "exact");
	nmi_to(ppu_clock_of(P->dots - 1));
	L.phase = EXACT;
	L.from = L.end = L.still = -NEVER;
	L.hot = L.irq_known = 0;
	L.drawn = P->line < 240 && P->dot > 1 && P->dot <= 256 ? (int16_t)(P->dot - 1) : 0;
	dots_shown = true;
}

/* The next access has a short way if nothing happens by itself until all that it does is over */
static void window(void)
{
	int32_t event;

	L.end = -NEVER;
	L.oam_end = NEVER;
	L.irq_known = 0;
	if (L.phase != IDLE || P->line < 240 || P->warm || (cart.watch && P->address != (P->v & 0x3fff)))
		return;
	event = P->line < flag_line() || (P->line == flag_line() && P->dot <= 1) ? flag_line() : last_line();
	L.end = clock_behind(P->dots + (event - P->line) * UNIT + 1 - P->dot - 4);
	if (nes.region == PAL)
		L.oam_end = clock_behind(P->dots + (265 - P->line) * UNIT - P->dot);
}

/* ---------------------------------------------------------------- IDLE */

static COLD void address_is(unsigned a, int32_t dot)		/* as idle_address() */
{
	if (a != P->address) {
		P->address = (uint16_t)a;
		cart_look((uint16_t)a, LOOK_IDLE, dot);
	}
}

static COLD void quiet_pal(int32_t n)				/* 23.3 */
{
	int32_t a = (P->line - 265) * UNIT + P->dot, b = a + n;

	for (a = a < 0 ? 0 : a; a < b && a < 46 * UNIT; a++)
		P->oam_at += a % UNIT && !(a % UNIT & 1);
}
static COLD void quiet_units(int32_t n)				/* the units of the sprites count, if they have something */
{
	int32_t b = P->line * UNIT + P->dot + n, pixels;
	int from = P->dot - 1, to = b % UNIT - 1;

	from = from < 0 ? 0 : from > 256 ? 256 : from;
	to = to < 0 ? 0 : to > 256 ? 256 : to;
	pixels = (b / UNIT - P->line) * 256 + to - from;
	if (!pixels)
		return;
	P->left_out = 0;
	for (unsigned s = 0; s < 8; s++) {
		if (P->begun >> s & 1)
			continue;
		if (P->sprite_x[s] < pixels) {
			P->begun |= (uint8_t)(1 << s);
			P->sprite_x[s] = 0;
		} else {
			P->sprite_x[s] = (uint8_t)(P->sprite_x[s] - pixels);
		}
	}
}
/* n dots in which nothing happens; the last one is in the same part of the picture: 240 ... , or 0 to 239 */
static void quiet(int32_t n)
{
	uint32_t at = (uint32_t)(P->dot + n);

	if (!n)
		return;
	idle_address(P, P->v & 0x3fff);
	P->on = 0;
	if (SELDOM(nes.region == PAL) && P->line + at / UNIT >= 265)
		quiet_pal(n);
	if (P->line < 240 && (P->begun != 0xff || P->left_out))
		quiet_units(n);
	P->dots += n;
	P->line = (int16_t)(P->line + at / UNIT);
	P->dot = (int16_t)(at % UNIT);
}

static COLD void fade(void)					/* 4.2, as in picture_done() */
{
	for (unsigned bit = 0; bit < 8; bit++)
		if (++P->faded[bit] >= (nes.region == NTSC ? 36 : 30)) {
			P->faded[bit] = 0;
			P->bus &= (uint8_t)~(1 << bit);
		}
}
/* line 240 begins, and what is under way in a line is 0 already */
static inline void picture_over(void)
{
	word_t *f = (word_t *)P->faded;

	P->over = 1;
	if ((((f[0] | f[1]) + 0x03030303) | f[0] | f[1]) & 0xe0e0e0e0)		/* one of them may be 29 or more */
		fade();
	else
		f[0] += 0x01010101, f[1] += 0x01010101;
}

/* To dot n, or until the phase is another one */
static void idle_to(int32_t n)
{
	while (L.phase == IDLE && P->dots < n) {
		int32_t here = P->line * UNIT + P->dot, all = n - P->dots;
		int32_t up = flag_line() * UNIT + 1, down = last_line() * UNIT + 1;

		if (here < 240 * UNIT) {
			int32_t rest = 240 * UNIT - here;

			quiet(all < rest ? all : rest);
			if (all >= rest) {
				fill_to(P->dots);
				picture_done(P);
				if (lines_n)
					draw();
			}
		} else if (here <= up) {
			if (all <= up - here) {
				quiet(all);
				return;
			}
			quiet(up + 1 - here);
			nmi_to(clock_behind(P->dots - 1) - 1);		/* the clocks before the flag */
			if (!P->no_flag)
				P->flags |= 0x80;
			P->no_flag = 0;
		} else if (here <= down) {
			if (all <= down - here) {
				quiet(all);
				return;
			}
			quiet(down - here);
			nmi_to(clock_behind(P->dots) - 1);
			P->flags = P->warm = 0;
			if (P->shown) {
				begin_lines();
				return;
			}
			quiet(1);
		} else {
			int32_t rest = (last_line() + 1) * UNIT - here;

			quiet(all < rest ? all : rest);
			if (all >= rest) {
				P->line = 0;
				P->odd ^= 1;
				begin_fill();
			}
		}
	}
}

/* ---------------------------------------------------------------- EXACT */

static bool found_is_regular(void);
static void resume_lines(void);

static COLD void note_drawn(int line, int from, int end)	/* pixels */
{
	run_t *r = lines_n ? &lines_runs[lines_n - 1] : NULL;

	if (nes_blind || from >= end)
		return;
	if (r && r->kind == RUN_DRAWN && r->end == line && !r->from && !r->to && !from && end == 256) {
		r->end++;
		return;
	}
	r = new_run(RUN_DRAWN, line, line + 1);
	r->from = (uint8_t)from;
	r->to = (uint8_t)(256 - end);
}

static COLD void leave_exact(void)
{
	bool lines = P->line < 240 || P->line == last_line();

	if (P->v_in | P->shown_in | P->read_in | P->write_in | P->flags_in)
		return;
	if (!P->shown || !lines || (P->line == last_line() && !P->dot)) {
		if (P->on)
			return;					/* one dot more */
		if (P->line < 240 && P->dot > 1 && P->dot <= 256)
			note_drawn(P->line, L.drawn, P->dot - 1);
		L.phase = IDLE;
		if (P->line < 240)
			begin_fill();
	} else if (P->dot == 257 && P->on && P->line != 239 && !L.simple && !L.slow && !P->warm && found_is_regular()) {
		resume_lines();
	} else {
		return;
	}
	L.known = ppu_clock_of(P->dots - 1);
	window();
}
static COLD void dot_done(int line, int dot)
{
	if (line < 240 && dot == 256) {
		note_drawn(line, L.drawn, 256);
		L.drawn = 0;
	}
	if (line == 239 && dot == 340 && lines_n)
		draw();
	leave_exact();
}
static COLD void exact_to(int32_t n)
{
	while (L.phase == EXACT && P->dots < n) {
		int line = P->line, dot = P->dot;

		if (!P->on && (P->shown | P->shown_in)) {	/* rendering begins: that may change sprites (14.9) */
			slots_known = 0;
			if (L.needs)
				draw();
		}
		next_dot();
		dot_done(line, dot);
	}
}

/* ---------------------------------------------------------------- the sprites of a line (section 10) */

/* What the search of a line that nobody disturbed leaves in found[], with the sprites and the bit 5 of 2000 as they are now.  The
 * answer is the dot in which it finds the ninth one (or takes something else for it: 10.10), 0: none */
static int search_all(int line, uint8_t *found, uint8_t *zero)
{
	int tall = P->ctrl & 0x20 ? 16 : 8, n = 0, dot = 66;
	unsigned at;

	memset(found, 0xff, 32);
	*zero = (unsigned)(line - P->oam[0]) < (unsigned)tall;
	for (at = 0; at < 256; at += 4) {
		uint8_t y = P->oam[at];

		if ((unsigned)(line - y) < (unsigned)tall) {
			memcpy(found + n, P->oam + at, 4);
			dot += 8;
			if ((n += 4) == 32)
				break;
		} else {
			dot += 2;
		}
	}
	if (n < 32) {
		if ((unsigned)(line - P->oam[252]) >= (unsigned)tall)
			found[n] = P->oam[252];				/* each one that does not fit was there */
		return 0;
	}
	for (at += 4; at < 256; dot += 2) {
		if ((unsigned)(line - P->oam[at]) < (unsigned)tall)
			return dot;
		at = ((at + 4) & ~3u) | ((at + 1) & 3);
	}
	return 0;
}
static int found_on_line(int line, unsigned ctrl)		/* how many */
{
	int tall = ctrl & 0x20 ? 16 : 8, n = 0;

	for (unsigned at = 0; at < 256; at += 4)
		n += (unsigned)(line - P->oam[at]) < (unsigned)tall;
	return n > 8 ? 8 : n;
}

/* In the pre-render line found[] has what the search left there that came last, and the row of a sprite counts from that line (11.5).  Is
 * nothing of it to be seen? */
static bool nothing_in_line_0(void)
{
	int line = last_line() & 255, tall = P->ctrl & 0x20 ? 16 : 8;

	for (unsigned i = 0; i < 32; i += 4)
		if ((unsigned)(line - P->found[i]) < (unsigned)tall)
			return false;
	return true;
}
/* Dot 257 comes next.  Did the search of this line leave what it leaves if nobody disturbs it? */
static COLD bool found_is_regular(void)
{
	uint8_t found[32], zero;

	if (P->found_at | P->found_full)
		return false;
	if (P->line == last_line())
		return nothing_in_line_0();
	search_all(P->line, found, &zero);
	return zero == P->found_zero && !memcmp(found, P->found, 32);
}

/* ---------------------------------------------------------------- v, many lines and columns at once (section 8) */

static uint16_t rows_on(uint16_t v, int n)			/* n: 0 to 240 */
{
	int y = (v >> 2 & 0xf8) | v >> 12, from = y;

	y += n;
	if (from >= 240 && y >= 256)
		y -= 256;
	if (y >= 240 && (from < 240 || y < from)) {
		y -= 240;
		v ^= 0x800;
	}
	return (uint16_t)((v & 0xc1f) | (y & 0xf8) << 2 | (y & 7) << 12);
}
static uint16_t columns_on(uint16_t v, int n)			/* n: -34 to 34 */
{
	int x = (v & 31) + n;

	return (uint16_t)((v & ~0x1f) ^ (x & 32) << 5) | (x & 31);
}
static inline uint16_t with_column(uint16_t v, uint16_t t) { return (v & ~0x41f) | (t & 0x41f); }

/* ---------------------------------------------------------------- what boards see: A12 (7.9) */

/* A12 goes up when a pattern in the upper half is read, and down when the next byte of a map is.  Between two patterns in a row it
 * is 0 for 4 dots, which no board counts; so the rises that count are few.  A walk goes through the units and finds them */
typedef struct {
	int u, o;				/* the accesses before this place are done */
	int32_t fell;				/* as nes.board.when[0] */
	unsigned most, n;			/* it stops behind this step (0: nowhere); steps that were done */
	int32_t last;				/* the dot of the last one */
} walk_t;

static COLD void find_slots(void)
{
	static uint8_t used[241];

	slots_known = slots_all = 1;
	slots[0] = 0;
	for (unsigned i = 0; i < 8; i++)
		slots[0] |= (uint8_t)((P->found[4 * i + 1] & 1) << i);
	for (unsigned i = 0; i < 256; i += 4)
		if (P->oam[i] < 240 && !(P->oam[i + 1] & 1))
			slots_all = 0;
	if (slots_all)
		return;
	memset(slots + 1, 0xff, sizeof(slots) - 1);
	memset(used, 0, sizeof(used));
	for (unsigned i = 0; i < 256; i += 4)
		for (int u = P->oam[i] + 1; u <= P->oam[i] + 16 && u <= 240; u++)
			if (used[u] < 8)
				slots[u] &= (uint8_t)~((~P->oam[i + 1] & 1) << used[u]++);
}
static inline unsigned slots_of(int u)
{
	if (!(P->ctrl & 0x20))
		return P->ctrl & 8 ? 0xff : 0;
	return slots_all && u ? 0xff : slots[u];
}

/* the line is at this level from this place on.  True: that was the last step that is wanted */
static inline bool level(walk_t *w, unsigned high, int u, int o)
{
	int32_t dot, clock;

	if ((w->fell == NEVER) == high)
		return false;
	dot = dot_at(u, o);
	clock = ppu_clock_of(dot);
	if (!high) {
		w->fell = clock;
		return false;
	}
	if (clock - w->fell < 3) {
		w->fell = NEVER;
		return false;
	}
	w->fell = NEVER;
	w->last = dot;
	return ++w->n == w->most;
}

/* a part of a unit: what comes before end */
static COLD bool walk_part(walk_t *w, int end)
{
	unsigned m = slots_of(w->u), b = P->ctrl >> 4 & 1;
	int u = w->u;

#define AT(offset, high) do { int o_ = (offset); \
	if (o_ >= w->o) { \
		if (o_ >= end) { w->o = end; return false; } \
		if (level(w, high, u, o_)) { w->o = o_ + 1; return true; } \
	} } while (0)
	for (int o = (w->o < 0 ? w->o & ~7 : 0); o < 0; o += 8) {	/* the pre-render line */
		AT(o, 0);
		AT(o + 4, b);
		if (b && o + 8 < ((end < 0 ? end - 1 : -1) & ~7))	/* to the last one before end: between them are 4 dots */
			o = ((end < 0 ? end - 1 : -1) & ~7) - 8;
	}
	AT(0, 0);
	if (w->o <= 64)
		for (int s = 0; s < 8; s++) {
			AT(O_SPRITE + 8 * s, m >> s & 1);
			AT(8 + 8 * s, 0);
		}
	AT(68, b);
	AT(72, 0);
	AT(76, b);
	AT(80, 0);
	if (u || !L.skip)
		AT(O_ZERO, b);
	for (int k = w->o < 85 ? 2 : (w->o - 69) / 8; k < 34; k++) {
		AT(TILE(k), 0);
		AT(TILE(k) + 4, b);
		if (!b)
			break;
		if (k < (end - 85) / 8)
			k = (end - 85) / 8;		/* to the last one before end */
	}
#undef AT
	w->o = end;
	return false;
}

/* So many whole units, in which bit s of m says what place s of found[] asks for.  None begins with A12 = 0 since less than
 * 3 clocks before its first rise, except for the 4 dots of two patterns in a row */
static bool walk_units(walk_t *w, int units, unsigned m)
{
	unsigned b = P->ctrl >> 4 & 1, groups = m & ~(m << 1), each, left;

	if (b)
		groups &= ~1u;				/* only 4 dots behind the last tile */
	each = b && !(m & 0x80);
	for (unsigned g = groups; g; g &= g - 1)
		each++;
	if (each) {
		left = w->most ? w->most - w->n : ~0u;
		if (left <= each * (unsigned)units) {	/* it is one of these */
			w->u += (int)((left - 1) / each);
			w->n = w->most;
			left = (left - 1) % each;
			while (left-- && groups)
				groups &= groups - 1;
			w->o = groups ? O_SPRITE + 8 * __builtin_ctz(groups) : 68;
			w->last = dot_at(w->u, w->o++);
			w->fell = NEVER;
			return true;
		}
		w->n += each * (unsigned)units;
		w->last = dot_at(w->u + units - 1, b && !(m & 0x80) ? 68 : O_SPRITE + 8 * (31 - __builtin_clz(groups)));
	}
	w->u += units;
	if (b)
		w->fell = NEVER;
	else if (m)
		w->fell = ppu_clock_of(dot_at(w->u - 1, 8 + 8 * (31 - __builtin_clz(m))));
	return false;
}

/* All accesses before offset o of unit u.  False: it has stopped */
static bool walk(walk_t *w, int u, int o)
{
	unsigned b = P->ctrl >> 4 & 1;

	while (w->u < u) {
		int units = u - w->u;

		/* the first rise of a whole unit comes 4 to 64 dots behind its beginning */
		if (w->o || (!w->u && L.skip) || (w->fell != NEVER && ppu_clock_of(dot_at(w->u, O_SPRITE)) - w->fell < 3) ||
				(w->fell == NEVER) != b) {
			if (walk_part(w, UNIT))
				return false;
			w->u++;
			w->o = 0;
			continue;
		}
		if (P->ctrl & 0x20 && !slots_all)
			units = 1;
		if (walk_units(w, units, slots_of(w->u)))
			return false;
	}
	return o <= w->o || !walk_part(w, o);
}

static void steps_to(int u, int o)
{
	walk_t w = { L.step_u, L.step_o, nes.board.when[0], 0, 0, 0 };
	bool on;

	if (!slots_known && P->ctrl & 0x20)
		find_slots();
	do {
		w.most = cart_steps_left();
		w.n = 0;
		on = !walk(&w, u, o);
		if (w.n)
			cart_steps(w.n, w.last);
	} while (on);
	L.step_u = (int16_t)w.u;
	L.step_o = (int16_t)w.o;
	nes.board.when[0] = w.fell;
}

/* ---------------------------------------------------------------- LINES: the flags of sprites */

/* Does the background have a dot that is not clear in this tile?  Bit 7 is the left one */
static inline unsigned solid(uint16_t v, const banks_t *b, unsigned table)
{
	unsigned a = table << 8 | (unsigned)b->map[v >> 10 & 3][v & 0x3ff] << 4 | v >> 12;
	const uint8_t *p = b->chr[a >> 10] + (a & 0x3ff);

	return p[0] | p[8];
}
static COLD bool solid_dot(int x)				/* in line L.first, which has parts; also: are both shown there? */
{
	const dots_t *d = L.dots + L.nd - 1;
	const tiles_t *t = L.tiles + L.nt - 1;
	int at;

	while (d->x > x)
		d--;
	at = x + d->fine;
	while (t->k > at >> 3)
		t--;
	return (d->mask & 0x18) == 0x18 && (x > 7 || (d->mask & 6) == 6) &&
		solid(columns_on(t->v, at >> 3), &lines_banks[t->banks], t->table) >> (7 - (at & 7)) & 1;
}

/* 13: the dot before which bit 6 goes up, or NEVER.  Lines before hit_from have been looked at */
static COLD int32_t find_hit(void)
{
	int y = P->oam[0], tall = P->ctrl & 0x20 ? 16 : 8, x = P->oam[3];
	int line = y + 1, end = y + tall < 239 ? y + tall : 239;
	uint16_t next;

	if (line < L.hit_from)
		line = L.hit_from;
	if (line < 1)
		line = 1;
	if (line > end || (P->shown != RENDERING && (L.first > end || L.first < line || L.nd == 1)))
		return NEVER;
	next = L.tiles[L.nt - 1].v;
	if (!L.row)
		next = (next & 0x41f) | (P->t & ~0x41f);
	next = rows_on(next, line > L.first ? line - L.first : 1);	/* of line, or of the one behind first */
	for (; line <= end; line++) {
		bool first = line == L.first;
		const banks_t *b = &lines_banks[first && L.sprites_read ? L.sprite_banks : L.tiles[L.nt - 1].banks];
		unsigned table = (first && L.sprites_read ? L.sprite_ctrl : P->ctrl) >> 3 & 1, tile = P->oam[1], row = (unsigned)(line - 1 - y);
		unsigned attr = P->oam[2], bits;
		const uint8_t *p;

		if (attr & 0x80)
			row = ~row;
		if (tall == 16) {
			table = tile & 1;
			tile = (tile & 0xfe) | (row >> 3 & 1);
		}
		p = b->chr[table << 2 | tile >> 6] + (tile & 63) * 16 + (row & 7);
		bits = p[0] | p[8];
		if (attr & 0x40) {
			bits = (bits << 4 | bits >> 4) & 0xff;
			bits = (bits & 0x33) << 2 | (bits >> 2 & 0x33);
			bits = (bits & 0x55) << 1 | (bits >> 1 & 0x55);
		}
		if (x > 247)
			bits &= 0xff << (x - 247);		/* 255 gives none, and what is behind it does not exist */
		if (first && (L.nt > 1 || L.nd > 1)) {
			for (int i = 0; i < 8; i++)
				if (!(bits & 0x80 >> i) || !solid_dot(x + i))
					bits &= ~(0x80u >> i);
		} else if (bits) {
			uint16_t v = first ? L.tiles[0].v : next;
			unsigned fine = first ? L.dots[0].fine : P->fine, mask = first ? L.dots[0].mask : P->mask, at = (unsigned)x + fine, both;

			if (!first || !L.column)
				v = with_column(v, P->t);
			if (first && !L.row)
				v = (v & 0x41f) | (P->t & ~0x41f);
			b = &lines_banks[L.tiles[0].banks];
			if (!first)
				b = &lines_banks[L.tiles[L.nt - 1].banks];
			table = first ? L.tiles[0].table : P->ctrl & 0x10;
			v = columns_on(v, (int)(at >> 3));
			both = solid(v, b, table) << 8;
			if (at & 7)
				both |= solid(columns_on(v, 1), b, table);
			bits &= both >> (8 - (at & 7));
			if ((mask & 6) != 6 && x < 8)
				bits &= (1u << x) - 1;
			if ((mask & RENDERING) != RENDERING)
				bits = 0;
		}
		if (bits)
			return dot_at(line, O_PIXEL + x + __builtin_clz(bits) - 24 + 1);
		if (!first)
			next = rows_on(next, 1);
	}
	return NEVER;
}
static inline int32_t hit_at(void)
{
	if (!L.hit_known) {
		L.hit_known = 1;
		L.hit = P->flags & 0x40 ? NEVER : find_hit();
	}
	return L.hit;
}

/* 10.9, 10.10: the dot before which bit 5 goes up */
static COLD int32_t find_ninth(void)
{
	static uint8_t many[32 + 2];				/* sprites that begin in 8 lines */
	int parts = P->ctrl & 0x20 ? 3 : 2;
	uint8_t found[32], zero;

	memset(many, 0, sizeof(many));
	for (unsigned i = 0; i < 256; i += 4)
		many[P->oam[i] >> 3]++;
	for (int part = 0, sum = many[0]; part < 30; sum += many[++part]) {
		int line = 8 * part, dot;

		/* the sprites of the lines in this part begin in it or in the one or two before */
		if (sum >= 8)
			for (; line < 8 * part + 8; line++)
				if (line >= L.ninth_from && found_on_line(line, P->ctrl) == 8 && (dot = search_all(line, found, &zero)))
					return dot_at(line, O_ZERO + dot + 1);
		if (part + 1 >= parts)
			sum -= many[part + 1 - parts];
	}
	return NEVER;
}
static inline int32_t ninth_at(void)
{
	if (!L.ninth_known) {
		L.ninth_known = 1;
		L.ninth = P->flags & 0x20 ? NEVER : find_ninth();
	}
	return L.ninth;
}

/* Something changes in dot n, which is in unit u.  What was foreseen until then has come */
static void flags_to(int32_t n, int u)
{
	if (!L.hit_known && !(P->flags & 0x40) && u > P->oam[0] + 1)
		hit_at();
	if (L.hit_known && L.hit <= n)
		P->flags |= 0x40;
	L.hit_known = 0;
	if (L.hit_from < u)
		L.hit_from = (int16_t)u;
}

/* ---------------------------------------------------------------- LINES: runs */

static inline bool sprites_as_now(void)
{
	return !L.sprites_read || (L.sprite_ctrl == (P->ctrl & 0x28) && L.sprite_banks == L.tiles[L.nt - 1].banks);
}
static void note_lines(int first, int n)
{
	unsigned colours, sprite_ctrl = P->ctrl & 0x28, sprite_banks = L.tiles[L.nt - 1].banks, t = 0, d = 0;
	int x = 0;

	if (nes_blind || first >= SHOWN_END || first + n <= SHOWN_FIRST)
		return;
	if (L.sprites_read)
		sprite_ctrl = L.sprite_ctrl, sprite_banks = L.sprite_banks;
	colours = colours_now();
	if (L.nt + L.nd > 2 && lines_n + PIECES * 2 > RUNS)
		draw();
	do {
		const tiles_t *tile = L.tiles + t;
		const dots_t *dot = L.dots + d;
		int end_d = d + 1u < L.nd ? dot[1].x : 256, end = t + 1u < L.nt ? 8 * tile[1].k - dot->fine : 256;
		run_t *r;

		if (end <= x) {
			t++;
			continue;
		}
		if (end_d <= x) {
			d++;
			t = 0;					/* fine may take it back to the tile before */
			continue;
		}
		if (end > end_d)
			end = end_d;
		r = new_run(RUN_TILES, first, first + n);
		L.needs = 1;
		r->v = tile->v;
		r->ctrl = tile->table;
		r->banks = tile->banks;
		r->fine = dot->fine;
		r->mask = dot->mask;
		r->colours = (uint8_t)colours;
		r->sprite_ctrl = (uint8_t)sprite_ctrl;
		r->sprite_banks = (uint8_t)sprite_banks;
		r->sprites = 1;
		r->from = (uint8_t)x;
		r->to = (uint8_t)(256 - end);
		x = end;
	} while (x < 256);
}

/* Lines before line u are over */
static void close_lines(int u)
{
	while (L.first < u) {
		tiles_t *t = L.tiles;
		int n = u - L.first;

		if (!L.column)
			t->v = with_column(t->v, P->t);
		if (!L.row)
			t->v = (t->v & 0x41f) | (P->t & ~0x41f);
		if (L.nt > 1 || L.nd > 1 || ((t->v ^ P->t) & 0x41f) || !sprites_as_now())
			n = 1;					/* the next ones are others */
		note_lines(L.first, n);
		t += L.nt - 1;
		L.back_v = rows_on(t->v, n - 1);
		L.tiles[0] = (tiles_t){ rows_on(L.back_v, 1), 0, P->ctrl & 0x10, t->banks };
		L.dots[0] = (dots_t){ 0, P->fine, P->mask };
		L.nt = L.nd = L.row = 1;
		L.column = L.sprites_read = 0;
		L.first = (int16_t)(L.first + n);
	}
	L.unit = (int16_t)u;
}

/* Something changes before dot n: offset o of unit u.  What comes before it in this unit takes what it takes */
static void open_unit(int32_t n, int u, int o)
{
	flags_to(n, u);
	if (u != L.first)
		close_lines(u);
	L.unit = (int16_t)u;
	if (!L.column && o > 0) {
		L.tiles[0].v = with_column(L.tiles[0].v, P->t);
		L.column = 1;
	}
	if (!L.row && o > 47) {
		L.tiles[0].v = (L.tiles[0].v & 0x41f) | (P->t & ~0x41f);
		L.row = 1;
	}
	if (!L.sprites_read && o > O_SPRITE) {
		L.sprites_read = 1;
		L.sprite_ctrl = P->ctrl & 0x28;
		L.sprite_banks = L.tiles[L.nt - 1].banks;
	}
}

/* ---------------------------------------------------------------- LINES: where a change cuts a line */

enum { CUT_V, CUT_TABLE, CUT_BANKS };

/* From offset o of unit L.first on tiles are read with n.  False: a tile is half old and half new, and can be seen */
static bool cut_tiles(int o, tiles_t n, unsigned what)
{
	const tiles_t *last = L.tiles + L.nt - 1;
	int k = o <= 64 ? 0 : o <= 72 ? 1 : o <= 85 ? 2 : 2 + (o - 85 + 7) / 8, in;

	in = k ? o - TILE(k - 1) : 8;			/* 1 to 7: tile k - 1 is being read */
	if (in < 8) {
		const banks_t *a = &lines_banks[last->banks], *b = &lines_banks[n.banks];
		int clean;

		if (what == CUT_V) {
			clean = in >= 4 && ((last->v ^ n.v) & 0x7000) == 0;
			n.v = columns_on(n.v, 1);
		} else if (what == CUT_TABLE) {
			if (in <= 5)
				k--;
			clean = in <= 5;
		} else {
			clean = in <= 4 && a->map[0] == b->map[0] && a->map[1] == b->map[1] && a->map[2] == b->map[2] &&
				a->map[3] == b->map[3];
			k -= clean;
		}
		if (!clean && in < 7)
			return false;
		if (what == CUT_TABLE && in > 5)
			return false;
	}
	if (what == CUT_V)
		n.v = columns_on(n.v, -k);
	else
		n.v = last->v;
	n.k = (uint8_t)k;
	if (k < last->k)
		return false;
	if (k > last->k) {
		if (L.nt == PIECES)
			return false;
		L.nt++;
	}
	L.tiles[L.nt - 1] = n;
	return true;
}
/* From this offset on dots are made with these */
static bool cut_dots(int o, unsigned fine, unsigned mask)
{
	int x = o <= O_PIXEL ? 0 : o - O_PIXEL;
	const dots_t *last = L.dots + L.nd - 1;

	if (last->fine == fine && last->mask == mask)
		return true;
	if (x > L.dots[L.nd - 1].x) {
		if (L.nd == PIECES)
			return false;
		L.nd++;
	}
	L.dots[L.nd - 1] = (dots_t){ (uint8_t)x, (uint8_t)fine, (uint8_t)mask };
	return true;
}

/* ---------------------------------------------------------------- LINES: back to the dots */

/* Keeps an access of the processor for replay().  If nobody has changed anything in the unit before, that one is the new beginning */
static bool keep(int32_t clock, int u, unsigned reg, uint8_t v)
{
	log_t *l;

	if (u > L.log_unit + 1) {
		ppu_t *b = &L.back;

		L.back_u = (int16_t)(u - 1);
		L.back_whole = 0;
		L.back_bank = L.tiles[0].banks;
		L.logged = 0;
		b->v = L.back_v;
		b->t = P->t;
		b->ctrl = P->ctrl;
		b->mask = P->mask;
		b->shown = P->shown;
		b->fine = P->fine;
	}
	L.log_unit = (int16_t)u;
	if (L.logged == LOGGED || ((L.bank - L.back_bank) & (BANK_SETS - 1)) > BANK_SETS / 2)
		return false;
	l = &L.log[L.logged++];
	l->clock = clock;
	l->reg = (uint8_t)reg;
	l->v = v;
	l->t = P->t;
	l->second = P->second;
	l->banks = L.bank;
	return true;
}
enum { LOG_BANKS = 8 };
static void maps_are(const banks_t *b)
{
	for (unsigned i = 0; i < 8; i++)
		nes_vrd[i] = (uintptr_t)b->chr[i] - (i << 10);
	for (unsigned i = 8; i < 16; i++)
		nes_vrd[i] = b->map[i & 3] == nobody ? 0 : (uintptr_t)b->map[i & 3] - (i << 10);
}
static void zero_line(void)					/* what is under way in a line: as picture_done() */
{
	P->fetched = 0;
	P->low = P->high = 0;
	P->attr_low = P->attr_high = P->attr_next = 0;
	P->tile = P->attr = P->pattern_low = P->pattern_high = 0;
	P->oam_byte = P->looking = P->left = P->zero = P->begun = P->sprite_y = P->sprite_tile = P->left_out = 0;
	memset(P->sprite_low, 0, 32);
}

/* The phase EXACT begins before dot n.  The chip is put back to a unit in which nobody changed anything: it makes all that is under
 * way in a line anew, so that only the registers, v and found[] have to be known at its beginning.  From there the dots are done
 * again, with what the program has changed since.  What is outside of the chip has seen them already */
static COLD void replay(int32_t n)
{
	int o, u = place(n, &o);
	ppu_t now;
	uintptr_t maps[16];
	uint8_t watch = cart.watch;
	const ppu_t *b = &L.back;

	WAY(1, "replay");
	flags_to(n, u);
	if (u != L.first)
		close_lines(u);
	if (!L.ninth_known || L.ninth != NEVER)
		if (ninth_at() <= n)
			P->flags |= 0x20;
	if (L.a12)
		steps_to(u, o);
	if (u > L.log_unit + 1) {				/* nobody has changed anything in the unit before */
		keep(0, u, 0, 0);
		L.logged = 0;
	}
	now = *P;
	memcpy(maps, nes_vrd, sizeof(maps));
	if (L.a12)
		cart.watch = 0;
	maps_are(&lines_banks[L.back_bank]);

	if (L.back_whole) {
		uint8_t oam[256];

		memcpy(oam, P->oam, 256);
		*P = *b;
		memcpy(P->oam, oam, 256);
	} else {
		zero_line();
		P->v = b->v;
		P->t = b->t;
		P->ctrl = b->ctrl;
		P->mask = b->mask;
		P->shown = b->shown;
		P->fine = b->fine;
		P->v_in = P->shown_in = P->read_in = P->write_in = P->flags_in = 0;
		if (L.back_u < 0) {
			P->line = (int16_t)last_line();
			P->dot = 1;
			P->dots = L.u0 - 256;
			P->on = 0;
			P->odd = b->odd;
		} else {
			P->line = (int16_t)(L.back_u ? L.back_u - 1 : last_line());
			P->dot = 257;
			P->dots = dot_at(L.back_u, 0);
			P->on = 1;
			if (L.back_u)
				search_all(L.back_u - 1, P->found, &P->found_zero);
			else
				P->odd = b->odd;
			P->found_at = P->found_full = 0;
		}
	}
	P->flags = 0;
	for (unsigned i = 0; i <= L.logged; i++) {
		const log_t *l = &L.log[i];
		int32_t to = i < L.logged ? dot_of(l->clock) : n, line = dot_at(u, O_ZERO);

		dots_shown = false;
		if (line > to)
			line = to;
		while (P->dots < line)
			one_dot();
		dots_shown = true;
		while (P->dots < to)
			one_dot();
		if (i == L.logged)
			break;
		if (l->reg == LOG_BANKS) {
			maps_are(&lines_banks[l->banks]);
		} else {
			P->second = l->second;
			P->t = l->t;
			simple_write(l->reg, l->v, l->clock);
		}
	}
	P->flags |= now.flags;
	P->nmi = now.nmi;
	P->bus = now.bus;
	memcpy(P->faded, now.faded, 8);
	P->second = now.second;
	P->t = now.t;
	memcpy(nes_vrd, maps, sizeof(maps));
	cart.watch = watch;
	be_exact();
	L.drawn = 0;
}

/* Dot 257 comes next, and the unit that begins has all that it needs */
static COLD void resume_lines(void)
{
	int unit = P->line == last_line() ? 0 : P->line + 1;

	WAY(2, "resume");
	if (nes_vrd_new && !banks_now())
		return;
	L.phase = LINES;
	L.u0 = P->dots - unit * UNIT;
	L.skip = !unit && nes.region == NTSC && P->odd;
	L.back = *P;
	L.back_whole = 1;
	L.back_u = (int16_t)unit;
	L.back_bank = L.bank;
	L.logged = 0;
	L.log_unit = (int16_t)(unit - 1);
	if (!unit)
		P->odd ^= 1;
	L.over = dot_at(240, O_ZERO);
	zero_line();
	L.first = L.unit = L.hit_from = L.ninth_from = (int16_t)unit;
	L.nt = L.nd = 1;
	L.column = L.sprites_read = 0;
	L.row = unit != 0;
	L.tiles[0] = (tiles_t){ P->v, 0, P->ctrl & 0x10, L.bank };
	L.dots[0] = (dots_t){ 0, P->fine, P->mask };
	L.hit_known = L.ninth_known = 0;
	L.step_u = (int16_t)unit;
	L.step_o = 0;
}

/* ---------------------------------------------------------------- LINES: from the beginning to the end */

/* Dot 1 of the pre-render line comes next, and rendering is on */
static void begin_lines(void)
{
	if (nes_vrd_new || L.simple)
		banks_now();
	if (L.simple || L.slow || !nothing_in_line_0()) {
		be_exact();
		return;
	}
	if (P->oam_at >> 3 != P->found_at) {
		damage(P, 1);
		slots_known = 0;
	}
	if (L.dirty)
		zero_line();
	L.dirty = 0;
	L.phase = LINES;
	L.end = -NEVER;
	L.u0 = P->dots + 256;
	L.skip = nes.region == NTSC && P->odd;
	L.back.v = P->v;
	L.back.t = P->t;
	L.back.ctrl = P->ctrl;
	L.back.mask = P->mask;
	L.back.shown = P->shown;
	L.back.fine = P->fine;
	L.back.odd = P->odd;
	L.back_whole = 0;
	L.back_u = L.log_unit = -1;
	L.back_bank = L.bank;
	L.logged = 0;
	P->odd ^= 1;
	L.over = dot_at(240, O_ZERO);
	L.first = L.unit = L.hit_from = L.ninth_from = 0;
	L.nt = L.nd = 1;
	L.column = L.row = L.sprites_read = 0;
	L.tiles[0] = (tiles_t){ P->t, 0, P->ctrl & 0x10, L.bank };
	L.dots[0] = (dots_t){ 0, P->fine, P->mask };
	L.hit_known = L.ninth_known = 0;
	L.step_u = 0;
	L.step_o = -256;
}

static void end_lines(int32_t n)				/* line 240, dot 0 comes next, and dot n is wanted */
{
	uint16_t v;

	open_unit(L.over, 240, O_ZERO);
	if (ninth_at() <= L.over)
		P->flags |= 0x20;
	if (L.a12)
		steps_to(240, O_ZERO);
	v = columns_on(L.tiles[L.nt - 1].v, 2);
	P->v = v;
	P->address = map_at(v);
	P->latched = (uint8_t)v;
	P->on = 1;
	P->oam_at = 0;
	P->found_at = P->found_full = 0;
	search_all(239, P->found, &P->found_zero);
	slots_known = 0;
	P->dots = L.over;
	P->line = 240;
	P->dot = 0;
	picture_over();
	if (cart.watch && n > L.over)
		address_is(v & 0x3fff, L.over);
	L.phase = IDLE;
	if (lines_n)
		draw();
	window();
}

/* Everything before dot n is done, or can be */
static COLD void banks_changed(void);
static void upto(int32_t n)
{
	for (;;) {
		if (L.phase == LINES) {
			if (nes_vrd_new) {
				banks_changed();
				continue;
			}
			if (n < L.over)
				return;
			end_lines(n);
		}
		if (P->dots >= n)
			return;
		if (L.phase == EXACT)
			exact_to(n);
		else
			idle_to(n);
		if (L.phase == IDLE)
			window();
	}
}

/* ---------------------------------------------------------------- LINES: what the program does there */

/* What places s of found[] get is changed from offset o of unit u on.  False: one of them is half old */
static bool sprites_change(int u, int o)
{
	int n;

	if (o <= O_SPRITE || o > 67 || !u)
		return true;
	n = found_on_line(u - 1, P->ctrl);
	return !n || o > 8 * n;
}

static unsigned other_patterns(const banks_t *a, const banks_t *b)	/* bit i: piece i */
{
	unsigned other = 0;

	for (unsigned i = 0; i < 8; i++)
		other |= (unsigned)(a->chr[i] != b->chr[i]) << i;
	return other;
}

/* ppu_to() was called for dot L.asked, and behind it the banks have changed */
static COLD void banks_changed(void)
{
	int o, u = place(L.asked, &o);
	unsigned parts, maps = 0;
	const banks_t *a, *b;
	tiles_t n;

	if (banks_as_they_were()) {
		nes_vrd_new = 0;
		return;
	}
	if (L.asked >= L.over) {				/* line 240 comes before it */
		end_lines(L.asked);
		return;
	}
	open_unit(L.asked, u, o);
	if (!keep(ppu_clock_of(L.asked), u, LOG_BANKS, 0)) {
		replay(L.asked);
		return;
	}
	a = &lines_banks[L.tiles[L.nt - 1].banks];
	if (!banks_now()) {
		L.logged--;
		replay(L.asked);
		return;
	}
	L.log[L.logged - 1].banks = L.bank;
	b = &lines_banks[L.bank];
	for (unsigned i = 0; i < 4; i++)
		maps |= (unsigned)(a->map[i] != b->map[i]) << i;
	if (L.sprites_read) {
		parts = L.sprite_ctrl & 0x20 ? 0xff : L.sprite_ctrl & 8 ? 0xf0 : 0x0f;
		if (!(other_patterns(&lines_banks[L.sprite_banks], b) & parts)) {
			L.sprite_banks = L.bank;
		} else if (!sprites_change(u, o)) {
			WAY(9, "banks of half the sprites");
			L.logged--;
			replay(L.asked);
			return;
		}
	}
	n = L.tiles[L.nt - 1];
	n.banks = L.bank;
	parts = n.table ? 0xf0 : 0x0f;
	if (!(other_patterns(a, b) & parts) && !maps) {
		L.tiles[L.nt - 1].banks = L.bank;
	} else if (!cut_tiles(o, n, CUT_BANKS)) {
		WAY(10, "half a tile, banks");
		L.logged--;
		replay(L.asked);
	}
}

static COLD void exact_write(unsigned reg, uint8_t v, int32_t clock, int32_t n)
{
	if (L.phase == LINES)
		replay(n);
	else if (L.phase == IDLE) {
		if (P->line < 240)
			fill_to(P->dots);
		be_exact();
	}
	if (reg == 4 && L.needs)
		draw();
	simple_write(reg, v, clock);
	if (reg == 3 || reg == 4)
		slots_known = 0;
	if (reg == 7)
		L.new_colours = 1;
}

static void lines_write(unsigned reg, uint8_t v, int32_t clock, int32_t n)
{
	int o, u = place(n, &o), o2, u2;
	uint16_t t = P->t;
	unsigned d;
	tiles_t tile;

	if (reg < 2 || reg == 5 || reg == 6) {
		if (reg == 0 ? v == P->ctrl && ((t >> 10 ^ v) & 3) == 0 : reg == 1 && v == P->mask)
			return;
		if (reg == 1 && !(v & RENDERING)) {
			WAY(3, "off");
			exact_write(reg, v, clock, n);
			return;
		}
		open_unit(n, u, o);
	}
	switch (reg) {
	case 0:
		d = P->ctrl ^ v;
		if ((d & 0x28 && !sprites_change(u, o)) || (d & 0x20 && (o > O_SEARCH || (o <= 67 &&
				(L.a12 || (u && found_on_line(u - 1, P->ctrl) + found_on_line(u - 1, v))))))) {
			WAY(4, "sprites change");
			exact_write(reg, v, clock, n);
			return;
		}
		if (d & 0x10) {
			tile = L.tiles[L.nt - 1];
			tile.table = v & 0x10;
			if (!cut_tiles(o, tile, CUT_TABLE)) {
				WAY(5, "half a tile, 2000");
				exact_write(reg, v, clock, n);
				return;
			}
		}
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (L.a12 && d & 0x38)
			steps_to(u, o);
		if (d & 0x20) {					/* other sprites are found */
			if (ninth_at() <= n)
				P->flags |= 0x20;
			L.ninth_known = 0;
			L.ninth_from = (int16_t)u;
			slots_known = 0;
		}
		P->ctrl = v;
		P->t = (t & ~0xc00) | (v & 3) << 10;
		if (L.a12 && d & 0x18) {			/* between the first dot of a pattern and the last one of the next */
			walk_t w = { u, o, nes.board.when[0], 1, 0, 0 };
			bool sprite = o >= 0 && o < 64;
			int step = (o < 80 ? o : o - 85) & 7;

			if (step > 4 && (o < 80 || o > O_ZERO)) {
				level(&w, sprite ? slots_of(u) >> (o >> 3) & 1 : v >> 4 & 1, u, o);
				if (w.n)
					cart_steps(1, w.last);
				nes.board.when[0] = w.fell;
			}
		}
		break;
	case 1:
		if (L.nd + 2 > PIECES || n + LATE_2001 >= L.over || !keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		P->mask = (v & ~RENDERING) | P->shown;
		cut_dots(o, P->fine, P->mask);
		if ((v ^ P->shown) & RENDERING) {
			u2 = place(n + LATE_2001, &o2);
			P->mask = v;
			P->shown = v & RENDERING;
			if (u2 != u)
				open_unit(n + LATE_2001, u2, o2);
			cut_dots(o2, P->fine, v);
		}
		break;
	case 5:
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (!P->second) {
			P->t = (t & ~0x1f) | v >> 3;
			if (P->fine != (v & 7)) {
				if (!cut_dots(o, v & 7, P->mask)) {
					P->t = t;
					L.logged--;
					exact_write(reg, v, clock, n);
					return;
				}
				P->fine = v & 7;
			}
		} else {
			P->t = (uint16_t)((t & 0xc1f) | (v & 7) << 12 | (v & 0xf8) << 2);
		}
		P->second ^= 1;
		break;
	case 6:
		if (P->second && n + LATE_2006 >= L.over - 1) {	/* the last address of the line lies in the latch */
			exact_write(reg, v, clock, n);
			return;
		}
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (!P->second) {
			P->t = (uint16_t)((t & 0xff) | (v & 0x3f) << 8);
		} else {
			P->t = (t & 0x7f00) | v;
			u2 = place(n + LATE_2006, &o2);
			if (u2 != u)
				open_unit(n + LATE_2006, u2, o2);
			if (o2 > 0)
				L.column = 1;
			if (o2 > 47)
				L.row = 1;
			tile = L.tiles[L.nt - 1];
			tile.v = P->t;
			if (!cut_tiles(o2, tile, CUT_V)) {
				WAY(6, "half a tile, 2006");
				P->t = t;
				L.logged--;
				exact_write(reg, v, clock, n);
				return;
			}
		}
		P->second ^= 1;
		break;
	case 3:
	case 4:
		if (o >= 0 && o < 64)				/* the address of OAM is set to 0 in each of these dots */
			break;
		WAY(7, "OAM");
		exact_write(reg, v, clock, n);
		break;
	case 7:
		WAY(8, "2007");
		exact_write(reg, v, clock, n);
		break;
	}
}

/* ---------------------------------------------------------------- the short ways of an access while the chip is idle */

static inline void refresh(uint8_t v)				/* 4.1: all bits of the latch */
{
	word_t *f = (word_t *)P->faded;

	P->bus = v;
	f[0] = f[1] = 0;
}

/* 2007 moves v.  False: the board would do something when it sees that */
static inline bool goes_on(uint16_t next)
{
	return !cart.watch || !(L.every || (P->v ^ next) & 0x1000);
}
static inline uint16_t next_v(void) { return (uint16_t)((P->v + (P->ctrl & 4 ? 32 : 1)) & 0x7fff); }

static inline void colour_is(unsigned a, uint8_t v)
{
	if (P->pal[a & 31] != v) {
		P->pal[a & 31] = v;
		if (!(a & 3))
			P->pal[(a & 31) ^ 16] = v;
		L.new_colours = 1;
	}
}

/* All that the write of this clock does, at once.  False: no, it has to be done dot by dot */
static inline bool idle_write(unsigned reg, uint8_t v, int32_t clock, bool shown)
{
	refresh(v);
	if (reg == 7) {
		unsigned a = P->v & 0x3fff;
		uint16_t next = next_v();
		uintptr_t there;

		if (SELDOM(!goes_on(next)))
			return false;
		if (a >= 0x3f00) {
			L.was = P->pal[a & 31];
			colour_is(a, v & 0x3f);
		} else if ((there = nes_vwr[a >> 10])) {
			uint8_t *at = (uint8_t *)(there + a);

			if (a >= 0x2000 && !shown)
				*at = v;
			else
				stored(at, v);
		}
		P->store = v;
		P->latched = (uint8_t)a;
		P->v = next;
		L.hot = 1;
		L.from = clock + 2;
	} else if (reg == 6) {
		if (!P->second) {
			P->t = (uint16_t)((P->t & 0xff) | (v & 0x3f) << 8);
		} else {
			P->t = (P->t & 0x7f00) | v;
			if (cart.watch) {
				address_is(P->v & 0x3fff, P->dots);
				L.irq_known &= !((P->v ^ P->t) & 0x1000);
				address_is(P->t & 0x3fff, dot_of(clock) + LATE_2006);
			}
			P->v = P->t;
		}
		P->second ^= 1;
	} else if (reg == 5) {
		if (!P->second) {
			P->t = (P->t & ~0x1f) | v >> 3;
			P->fine = v & 7;
		} else {
			P->t = (uint16_t)((P->t & 0xc1f) | (v & 7) << 12 | (v & 0xf8) << 2);
		}
		P->second ^= 1;
	} else if (reg == 0) {
		if (P->flags & (P->ctrl ^ v) & 0x80)
			nmi_to(clock - 1);
		P->ctrl = v;
		P->t = (P->t & ~0xc00) | (v & 3) << 10;
		L.irq_known = 0;
	} else if (reg == 1) {
		P->mask = v;
		P->shown = v & RENDERING;
		L.irq_known = 0;
	} else if (clock >= L.oam_end) {
		return false;
	} else if (reg == 3) {
		P->oam_at = v;
		L.irq_known = 0;
	} else if (reg == 4) {
		if (SELDOM(L.needs))
			draw();
		P->oam[P->oam_at] = (P->oam_at & 3) == 2 ? v & 0xe3 : v;		/* 14.2 */
		P->oam_at++;
		slots_known = L.irq_known = 0;
	}
	return true;
}

static inline uint8_t from_some_bits(uint8_t v, unsigned driven)	/* 4.1 */
{
	word_t *f = (word_t *)P->faded;

	if (driven == 0xe0) {
		f[1] &= 0x000000ff;
	} else {
		f[0] = 0;
		f[1] &= 0xffff0000;
	}
	return P->bus = (uint8_t)((P->bus & ~driven) | (v & driven));
}
static inline uint8_t read_flags(int32_t clock)
{
	uint8_t v = P->flags;

	P->second = 0;
	if (v & 0x80) {
		nmi_to(clock - 1);
		P->flags = v & 0x7f;
	}
	return from_some_bits(v, 0xe0);
}
/* The same for a read; *v is the answer */
static inline bool idle_read(unsigned reg, int32_t clock, uint8_t *v)
{
	if (reg == 2) {
		*v = read_flags(clock);
	} else if (reg == 7) {
		unsigned a = P->v & 0x3fff;
		uint16_t next = next_v();
		uintptr_t there = nes_vrd[a >> 10];

		if ((cart.watch & ~WATCH_A12) || !goes_on(next))
			return false;
		L.was = P->ahead;
		if (a >= 0x3f00)
			*v = from_some_bits(P->pal[a & 31] & (P->mask & 1 ? 0x30 : 0x3f), 0x3f);
		else
			refresh(*v = P->ahead);
		P->ahead = there ? *(const uint8_t *)(there + a) : (uint8_t)a;
		P->latched = (uint8_t)a;
		P->v = next;
		L.hot = 2;
		L.from = clock + 2;
	} else if (reg == 4) {
		if (clock >= L.oam_end)
			return false;
		refresh(*v = P->oam[P->oam_at]);
	} else {
		*v = P->bus;
	}
	return true;
}

/* The access of clock L.from - 2 was one to 2007, and something wants to see the chip before the end of it */
static COLD void undo(void)
{
	int32_t dot = dot_of(L.from - 2);

	WAY(11, "undo");
	P->v = (uint16_t)((P->v - (P->ctrl & 4 ? 32 : 1)) & 0x7fff);
	idle_to(dot);
	if (L.hot == 2) {
		P->ahead = L.was;
		P->read_in |= 1 << LATE_2007;
	} else {
		if ((P->v & 0x3f00) == 0x3f00)
			colour_is(P->v, L.was);
		P->write_in |= 1 << LATE_2007;
	}
	if (P->line < 240)
		fill_to(dot);
	be_exact();
}
/* The chip is seen or touched in this clock; the answer is its dot */
static inline int32_t now_is(int32_t clock)
{
	int32_t n = dot_of(clock);

	if (L.hot) {
		if (clock < L.from) {
			undo();
		} else if (P->line < 240 && L.phase == IDLE) {
			fill_is(L.fill_store, dot_of(L.from - 2) + 2);
			fill_is(L.fill_step, dot_of(L.from - 2) + LATE_2007);
		}
		L.hot = 0;
	}
	if (L.phase != IDLE)
		L.from = L.still = -NEVER;
	upto(n);
	return n;
}

/* ---------------------------------------------------------------- what nes.h asks */

static COLD void far_write(unsigned reg, uint8_t v, int32_t clock)
{
	int32_t n = now_is(clock), event;

	if (L.phase == LINES) {
		refresh(v);
		lines_write(reg, v, clock, n);
		return;
	}
	if (L.phase == IDLE && !P->warm) {
		event = P->line < 240 ? 240 * UNIT : P->line * UNIT + P->dot <= flag_line() * UNIT + 1 ? flag_line() * UNIT + 1 :
			last_line() * UNIT + 1;
		if (P->line * UNIT + P->dot + 5 <= event && (P->line >= 240 || reg != 1 || !(v & RENDERING))) {
			if (P->line >= 240) {
				if (idle_write(reg, v, clock, true))
					return;
			} else {
				uint16_t old = P->v, next;

				if (idle_write(reg, v, clock, true)) {
					if (reg == 7) {				/* first the colour, then v */
						next = P->v;
						P->v = old;
						L.fill_store = (uint16_t)backdrop();
						P->v = next;
						L.fill_step = (uint16_t)backdrop();
					} else {
						fill_is(backdrop(), n + (reg == 6 ? LATE_2006 : 0));
					}
					return;
				}
			}
		}
	}
	exact_write(reg, v, clock, n);
}
void ppu_write(unsigned reg, uint8_t v, int32_t clock)
{
	if (OFTEN(clock >= L.from && clock < L.end) && OFTEN(idle_write(reg, v, clock, false)))
		return;
	far_write(reg, v, clock);
}

static COLD uint8_t far_read(unsigned reg, int32_t clock)
{
	int32_t n = now_is(clock);
	uint8_t v;

	if (L.phase == LINES) {
		if (reg == 2) {
			if (!(P->flags & 0x40) && hit_at() <= n)
				P->flags |= 0x40;
			if (!(P->flags & 0x20) && ninth_at() <= n)
				P->flags |= 0x20;
			upto(n + 1);				/* before the answer is on the bus: the picture may be over with it */
			v = read_flags(clock);
			L.still = ppu_flags_at(clock);
			return v;
		}
		if (reg != 4 && reg != 7)
			return P->bus;
		WAY(12, "read");
		replay(n);
	} else if (L.phase == IDLE) {
		if (reg == 2) {
			v = P->flags & 0x80;
			if (P->dot == 1 && P->line == flag_line())
				P->no_flag = 1;					/* 6.4 */
			if (v)
				nmi_to(clock - 1);
			P->flags &= 0x7f;
			P->second = 0;
			upto(n + 1);
			return from_some_bits(v | (P->flags & 0x60), 0xe0);
		}
		if (reg != 7 && reg != 4)
			return P->bus;
		if (P->line < 240 && reg == 4) {
			upto(n + 1);
			refresh(v = P->oam[P->oam_at]);
			return v;
		}
		if (P->line >= 240 && P->line * UNIT + P->dot + 5 <= (P->line * UNIT + P->dot <= flag_line() * UNIT + 1 ?
				flag_line() : last_line()) * UNIT + 1 && !P->warm && idle_read(reg, clock, &v))
			return v;
		if (P->line < 240)
			fill_to(n);
		be_exact();
	}
	n = P->line * UNIT + P->dot;
	v = simple_read(reg, clock);
	dot_done(n / UNIT, n % UNIT);				/* it has done one */
	return v;
}
uint8_t ppu_read(unsigned reg, int32_t clock)
{
	uint8_t v;

	if (reg == 2 && clock < L.still) {
		P->second = 0;
		return from_some_bits(P->flags, 0xe0);
	}
	if (OFTEN(clock >= L.from && clock < L.end) && OFTEN(idle_read(reg, clock, &v)))
		return v;
	return far_read(reg, clock);
}

static COLD void far_to(int32_t clock)
{
	int32_t n = now_is(clock);

	if (L.phase == LINES) {
		L.asked = n;
		L.irq_known = 0;
		if (L.a12) {
			int o, u = place(n, &o);

			steps_to(u, o);
		}
	}
}
void ppu_to(int32_t clock)
{
	L.irq_known = 0;
	if (SELDOM(clock < L.from || clock >= L.end))
		far_to(clock);
}

/* One clock: what the simple processor asks for in each of them */
bool ppu_nmi(int32_t clock)
{
	if (clock < L.from || clock >= L.end) {
		int32_t n = dot_of(clock) + 1;

		if (L.hot && clock < L.from)
			now_is(clock);
		if (P->dots < n && L.phase != LINES)
			upto(n);
		if (L.phase == EXACT)
			return P->nmi >> (ppu_clock_of(P->dots - 1) - clock) & 1;
	}
	return clock > L.known ? (P->flags & P->ctrl) >> 7 : P->nmi >> (L.known - clock) & 1;
}

void ppu_rebase(int32_t clocks)
{
	int32_t dots = dot_of(clocks);

	now_is(clocks);
	if (L.phase == LINES)					/* never: the picture is over */
		replay(dots);
	if (L.phase == IDLE)
		nmi_to(ppu_clock_of(P->dots - 1));
	simple_rebase(clocks);
	L.known -= clocks;
	L.fill_from -= dots;
	L.from = L.still = -NEVER;
	window();
}

#ifdef LINES_COUNT
void lines_settle(int32_t clock);
void lines_settle(int32_t clock)			/* for the test: everything in nes.ppu is right now */
{
	int32_t n = now_is(clock);

	if (L.phase == LINES)
		replay(n);
	if (L.phase == IDLE)
		nmi_to(ppu_clock_of(P->dots - 1));
}
#endif

static COLD void find_phase(void)
{
	L.hot = 0;
	L.dirty = 1;
	L.a12 = cart.watch == WATCH_A12 && cart.steps;
	L.slow = cart.watch && !L.a12;
	L.every = cart.watch == WATCH_ALL && cart.mapper != 5;
	lines_n = L.needs = 0;
	L.banks_used = PIECES + 2;
	L.colours_used = 1;
	L.new_colours = nes_vrd_new = 1;
	slots_known = 0;
	for (unsigned i = 0; i < sizeof(nobody); i++)
		nobody[i] = (uint8_t)i;
	L.fill_from = P->dots;
	L.known = ppu_clock_of(P->dots - 1);
	banks_now();
	nes_vrd_new = 1;
	be_exact();
	leave_exact();
	painter_loaded();
}
void ppu_power(void)
{
	simple_power();
	find_phase();
}
void ppu_reset(void)
{
	simple_reset();
	find_phase();
}
void ppu_loaded(void) { find_phase(); }

int32_t ppu_nmi_at(int32_t from)
{
	int32_t last = L.phase == EXACT ? ppu_clock_of(P->dots - 1) : L.known;
	int32_t here = P->line * UNIT + P->dot;

	for (int32_t c = from > last - 7 ? from : last - 7; c <= last; c++)
		if ((P->nmi >> (last - c) & 3) == 1 && c >= from)
			return c;
	if (P->flags & P->ctrl & 0x80)
		return P->nmi & 1 || last + 1 < from ? NEVER : last + 1;
	if (L.phase == LINES || !(P->ctrl & 0x80) || here < 240 * UNIT || here > flag_line() * UNIT + 1 || (P->dot == 1 && P->no_flag &&
			P->line == flag_line()))
		return NEVER;
	return clock_behind(P->dots + flag_line() * UNIT + 1 - here);
}

int32_t ppu_over_at(void)
{
	if (P->over)
		return 0;
	return clock_behind(L.phase == LINES ? L.over : dots_until_over());
}

int32_t ppu_flags_at(int32_t clock)
{
	int32_t here, dot;

	if (L.phase == LINES) {
		dot = P->flags & 0x40 ? NEVER : hit_at();
		if (!(P->flags & 0x20) && ninth_at() < dot)
			dot = L.ninth;
		if (dot > L.over - 1)
			dot = L.over - 1;			/* a read in that dot has to know that the picture is over: far_read() */
	} else if (L.phase == IDLE) {
		here = P->line * UNIT + P->dot;
		dot = P->dots - here + (here < 240 * UNIT ? 240 * UNIT : here <= flag_line() * UNIT + 1 ? flag_line() * UNIT + 1 :
			last_line() * UNIT + 1);
	} else {
		return clock + 1;
	}
	dot = clock_behind(dot);
	return dot > clock ? dot : clock + 1;
}

int32_t ppu_irq_at(void)
{
	walk_t w = { 0, -256, nes.board.when[0], 0, 0, 0 };
	uint16_t v;

	if (L.irq_known)
		return L.irq_at;
	if (!L.a12 || L.phase == EXACT || L.simple)
		return 0;
	if (L.phase == LINES && nes_vrd_new) {
		banks_changed();
		if (L.phase != LINES)
			return ppu_irq_at();
	}
	L.irq_known = 1;
	L.irq_at = NEVER;
	w.most = cart_steps_left();
	if (!w.most)
		return NEVER;
	if (L.phase == LINES) {
		w.u = L.step_u;
		w.o = L.step_o;
		v = L.tiles[L.nt - 1].v;
		if (!L.row)
			v = P->t;
		v = rows_on(v, 240 - L.first);
	} else {
		if (!P->shown || P->line < 240)
			return NEVER;
		if (P->ctrl & 0x20 && P->oam_at >> 3 != P->found_at) {
			L.irq_known = 0;
			return 0;					/* the sprites will be others then */
		}
		if (!nothing_in_line_0()) {
			L.irq_known = 0;
			return 0;
		}
		L.u0 = P->dots + (last_line() - P->line) * UNIT + 257 - P->dot;
		L.skip = nes.region == NTSC && P->odd;
		L.over = dot_at(240, O_ZERO);
		v = P->t;
	}
	if (!slots_known && P->ctrl & 0x20)
		find_slots();
	if (walk(&w, 240, O_ZERO)) {
		w.most = 1;
		w.n = 0;
		if (!level(&w, v >> 12 & 1, 240, O_ZERO) || cart_steps_left() != 1)
			return NEVER;
	}
	return L.irq_at = cart_step_seen(w.last);
}

void ppu_sprites(const uint8_t *from, int32_t clock)
{
	int32_t last = clock + 2 * 255;

	if (clock < L.from || last >= L.end || last >= L.oam_end || P->oam_at || (uintptr_t)from & 3) {
		for (unsigned i = 0; i < 256; i++)
			ppu_write(4, from[i], clock + 2 * (int32_t)i);
		return;
	}
	for (unsigned i = 0; i < 64; i += 4) {
		const word_t *a = (const word_t *)from + i;
		word_t *b = (word_t *)P->oam + i;
		uint32_t w = a[0], x = a[1], y = a[2], z = a[3];

		b[0] = w & 0xffe3ffff;					/* 14.2 */
		b[1] = x & 0xffe3ffff;
		b[2] = y & 0xffe3ffff;
		b[3] = z & 0xffe3ffff;
	}
	refresh(from[255]);
	slots_known = L.irq_known = 0;
}
