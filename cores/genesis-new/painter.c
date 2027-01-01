/* SPDX-License-Identifier: MIT
 *
 * painter.c: the picture of the Genesis in one go, in place of picture.c, which is the yardstick: both show the same
 * dots and find the same about the sprites.  What a dot shows, and why, is in picture.c and facts/vdp.md; the numbers
 * in brackets are facts of that sheet.
 *
 * When.  picture_line() only notes that a line is due, with its horizontal scroll.  vdp.c says what changes before it
 * does.  While lines wait this goes into a log: the line, what it is, what it was.  When the picture is over paint()
 * goes back in time to its first line, by swapping what is in the log with the machine, and comes forward again.  On
 * the way back it finds out in which lines something changes that is not VRAM.  All lines between two of these are
 * painted at once: segment().  Mostly this is the whole picture.
 *
 * VRAM that changes while lines wait is mostly for another picture, or for lines further below.  early() asks planes
 * and sprites from which line on they need each 32 bytes of it, and lets all changes happen at once that come before
 * somebody needs what was there.  The cells that do change while they are seen are left to slow().
 *
 * Lines without a display show one colour, and so do all if the 64 colours are the same, as when a game loads or is
 * about to fade in.  What changes in VRAM meanwhile does not even go into the log.
 *
 * What the sprites do to each other, md.vdp.over, hit and masked, somebody may ask for at any time.  scan() goes
 * through the list once for all lines to come: it counts sprites and cells.  Only lines with too many, or with one that
 * has X = 0, are looked at one by one, limits(), and only those in which the boxes of two meet dot by dot, hit().  If
 * the list changes while lines wait, what was found for later lines is taken back.
 *
 * Planes are cut into strips(): up to 8 lines that show the same row of cells at the same place.  A strip knows which
 * of its cells are not empty, have no hole, are of one colour, have priority: one bit for each cell, for the whole
 * width at once.  look_at() finds this out for each 32 names of the tables, and see() lets it look again only if they
 * or a pattern of them have changed.  The bits then say what has to be painted: B without what A and the window hide
 * for sure, then A and the window without what B hides, then the sprites from the last to the first.  Cells of B with
 * priority over cells of A without it are painted once more, and so are cells with priority over sprites without it.
 *
 * With shadow and highlight (11.6) p.bright and p.dark say for each line and 8 dots if they lie in the shadow.  Cells
 * are drawn with one of two tables, or in two parts.  So are sprites where all is alike; else put_column() finds out
 * what is below them, or slow() if nearly each line has a scroll of its own.
 *
 * Pairs of cells with a vertical scroll of their own (8.7) go another way, paint_all_pairs(): plane over plane, without
 * a look at what is hidden.  What is too rare or too mixed for all this slow() paints at the end, line by line and 8
 * dots at a time, from what lies over each other there.
 *
 * What was shown last is not painted again.  p.need has a bit for each 8 dots of each line.  They are painted if the
 * line has another scroll or other registers than it had in the last picture, if a cell in them has another name,
 * another pattern or a palette with another colour, or if a sprite comes, goes or changes there.  Who paints more than
 * was asked for sets the bits for those who come after it.
 *
 * The inner loops are in painter_mips.S for the console, and here in C for other computers.
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "md.h"

typedef uint64_t cells_t;		/* a bit for each cell or 8 dots of a line, the left one on top */
#define BIT(n) (1ull << (63 - (n)))
#define FROM(n) (~0ull >> (n))		/* this one and all behind it */
#define ALL (~0ull)

enum { WIDE = sizeof(*md_picture) / 2 };
enum { CHECKS = 256, CHANGES = 1024, WORDS = 2048, ITEMS = 512, STRIPS = LINES_MOST + 32, STATES = 40 };
enum { NORMAL, SHADOW, HIGHLIGHT, SPRITE_SHADOW, LIGHTS };	/* SPRITE_SHADOW: colour 14 does not become dark */
enum { USED_UP = 1, DARK = 2 };		/* md.vdp.masked */

/* ---------------------------------------------------------------- what is noted */

/* Something that changed while lines wait, from this line on: up to 16 words behind each other, if of VRAM then in the
 * same 32 bytes.  Who goes back and forth in time swaps them */
typedef struct {
	uint8_t line, next;		/* VRAM: next is the next line at which these 32 bytes change, or NEVER */
	uint8_t n, early;		/* so many words; VRAM has them already, before their line */
	uint16_t what, at;		/* the first one, and where its value is in p.word[] */
} change_t;
enum { NEVER = 255 };
#ifndef TURNS
#define TURNS 0xf0000000u		/* p.turn begins anew after so many, which takes weeks.  The test does not wait */
#endif
enum { REG = 0x8000, CRAM = 0x8100, VSRAM = 0x8200, NOTHING = 0x8300 };	/* below: a word of VRAM */

/* a sprite of the list, in some lines */
typedef struct {
	cells_t groups;			/* where it is on the screen, by 8 dots */
	uint32_t uses;			/* a bit for each 2 KiB of patterns that it is from */
	int16_t x, top;			/* on the screen */
	uint8_t y, end;			/* only the lines y <= line < end */
	uint8_t w, h;			/* cells */
	uint16_t entry;
	uint8_t odd;			/* interlace mode 2: its first row is not seen in this field */
	uint8_t tall;			/* interlace mode 2 */
} item_t;

/* A line of the sprites.  Bits 0 to 9 count the cells and 10 to 17 the sprites, from numbers on with which the bits 9
 * and 17 say that there are more than the chip draws */
enum {
	A_SPRITE = 0x400, TOO_WIDE = 0x200, OVER = 0x20000, AT_0 = 0x40000, MAY_HIT = 0x80000,
	IS_DARK = 0x100000,		/* the display is off */
	IS_H40 = 0x200000,
	COUNTED = 0x400000, USED = 0x800000	/* limits() has looked, and says USED if all cells are */
};
#define NO_SPRITES(cells, sprites) ((TOO_WIDE - 1 - (cells)) | (OVER / A_SPRITE - 1 - (sprites)) * A_SPRITE)

enum { LEFT_PAIR = 1, ALL_PAIRS };	/* p.columns */

/* The vertical scroll of A, and above it that of B, in the lines before end, from where the one before this ends.  The
 * last one has no end */
typedef struct { uint32_t scroll, end; } down_t;

typedef struct {
	uint8_t y, rows, row, f;	/* so many lines from y on: the cells from their row on, f dots to the right */
	uint16_t names, odd;		/* their names: a line of the table; interlace mode 2: 0x400 for the odd rows */
	uint8_t column, wrap;		/* the column of cell 0; columns - 1 */
	uint8_t which, part;		/* 0 A, 1 B, 2 the window; what of the screen it has: p.part[] */
	uint8_t spare[4];
	cells_t some, full, flat, high;	/* not empty; without a hole; all dots alike, or empty; with priority */
} __attribute__((aligned(16))) strip_t;
enum { BESIDE_WINDOW, WINDOW_PART, ALL_PARTS };	/* p.part[] */

/* 32 names of a table: as in strip_t */
typedef struct { uint32_t some, full, flat, high; } look_t;

/* what a line was painted with, beside its scroll, its cells and its sprites */
typedef struct {
	uint16_t y, end;
	uint8_t reg[12];		/* the last two as the names below say */
	uint16_t cram[64], vsram[64];
} __attribute__((aligned(4))) state_t;
enum { STATE_BACK = 5, STATE_COLUMNS = 10, STATE_FIELD };

static struct {
	uint16_t first;			/* the first line of this picture that was noted */
	uint16_t sprites_to;		/* the lines before it have their sprites */
	uint16_t scan_from;		/* those from this one on have them from the last look at the list */
	uint16_t ahead;			/* so many lines to come scan() looks at: few, if the list changes in between */
	uint16_t dark_to;		/* the lines from the first one that waits to this one show nothing of VRAM */
	uint16_t same_from;		/* more than dark_to: it is too late to find out if it is more lines */
	uint8_t unseen;			/* it is known that so nothing of VRAM is seen */
	uint32_t goes_on;		/* the line << 16 | the word of VRAM that the last change goes on with, or 0 */
	uint16_t changes, words;	/* so many are noted */
	uint16_t gone;			/* go_on() has done the changes before this one */
	uint16_t items, last_items;	/* and those that the last look at the list found */
	uint16_t width;			/* of the picture at the first line noted */
	uint8_t masked, field;		/* md.vdp.masked before the first line; md.vdp.field */
	uint8_t tall, scan_tall;	/* interlace mode 2: the patterns are made for that; it is on for the sprites */
	uint8_t all_changed;		/* nothing that is known of VRAM counts */
	uint8_t any_cut, shown_any_cut;	/* cut[] says something */
	uint8_t any_slow;		/* slow[] is in use */
	uint8_t many_slow;		/* so much that what lies below should not be painted in vain */
	uint8_t near;			/* sprites_of_line() knows those of these 8 lines */
	uint8_t any_other_colour;	/* other_colour[] is in use */
	uint8_t breaks;			/* all of break_at[] */
	uint16_t checks;
	/* for the lines that are painted */
	uint8_t shading;
	uint8_t whole;			/* all of them are painted from side to side */
	uint8_t empty;			/* they show nothing of VRAM, but one colour */
	uint8_t h40;
	uint8_t columns;		/* do pairs of cells have their own vertical scroll?  LEFT_PAIR or ALL_PAIRS */
	uint8_t a_from, a_to;		/* ALL_PAIRS: plane A is in the lines from <= y < to, dots left <= x < right */
	uint16_t a_left, a_right;
	uint8_t some_high[3];		/* a strip has cells with priority */
	uint8_t edge, edge_left;	/* the cell of A that the window covers in part, or 0; A is at the left of it */
	uint8_t looking;		/* planes() only finds out what is needed: early() */
	uint8_t last_lines;		/* only slow() needs what changes now: changed() hears of it a picture later */
	uint16_t names_mask;		/* of a name: what chooses the pattern */
	uint32_t picture, turn;		/* the pictures, and the times that the memories were another, are counted */
	uint32_t news, news_planes;	/* as uses[]: patterns that changed since the last picture; names have them */
	uint32_t valid_turn;		/* since then no pattern that names have became one of another kind */
	uint32_t planes_turn;		/* as it was after the last picture: what was looked at before is not known */
	uint32_t waiting;		/* as uses[]: patterns that change in one of these lines */
	uint32_t old_colours;		/* a bit for each palette and light whose tables may be of other colours */
	uint32_t any_line;		/* all of line[] */
	cells_t cells, groups;		/* a line has these */
	cells_t part[3];		/* and a strip these of the groups */
	unsigned strips[3];
	/* what the lines of the last picture were painted with, 0 <= y < shown_to */
	uint16_t shown_to, shown_count, shown_width, states;
	uint8_t shown_state;		/* which half of state[] */
	uint8_t break_at[LINES_MOST];	/* not 0: something else than VRAM changes at this line */
	uint32_t line[LINES_MOST + 1];	/* the sprites of a line */
	uint16_t cut[LINES_MOST];	/* the first one that is not all there, times 8, plus how much of it is */
	uint16_t shown_cut[LINES_MOST];
	cells_t need[LINES_MOST];	/* what has to be painted, by 8 dots */
	uint8_t other_colour[LINES_MOST];	/* a bit for each palette that is another than in the last picture */
	cells_t slow[LINES_MOST];	/* what has to be painted dot by dot, if there is something */
	cells_t high[LINES_MOST / 8 + 1];	/* by 8 lines: where there are cells with priority */
	cells_t touched[LINES_MOST / 8 + 1];	/* where there are sprites under them */
	cells_t next[LINES_MOST / 8 + 1];	/* and where cells of a plane were painted again over these */
	cells_t bright[LINES_MOST];	/* shading: groups of 8 dots that are not in the shadow */
	cells_t dark[LINES_MOST];	/* and those that are */
	strip_t strip[3][STRIPS];
	const strip_t *last[3];		/* where cells_at() has looked */
	const down_t *down;		/* the vertical scroll of the lines that are painted begins with this one */
	uint8_t under[ITEMS];		/* a sprite without priority under cells with it */
	state_t state[2][STATES];
	uint32_t other[64];		/* a bit for each pattern that names have and that became one of another kind */
	uint32_t new_part[64];		/* a bit for each 32 bytes of VRAM that changed.  Both since the last picture */
	uint8_t wait[0x800];		/* the next line at which these 32 bytes change, or NEVER */
	uint8_t wait_after[0x800];	/* and the one after it */
	uint8_t need_from[0x800];	/* early(): the first line that needs these 32 bytes, or NEVER */
	uint32_t named[64];		/* a bit for each that are names */
	uint32_t moves[32];		/* and for each 32 names if they or their patterns change */
	change_t change[CHANGES];
	uint16_t word[WORDS];
	uint16_t check[CHECKS];		/* patterns that names have, and that have changed */
} p;

static item_t item_room[2][ITEMS];
static item_t *items = item_room[0], *shown_items = item_room[1];	/* now, and in the last picture */

/* Those of this picture, and of the last one.  If pairs of cells have their own scroll (8.7) p.state[] has all */
static struct { down_t *first, room[LINES_MOST + 1]; } downs[2];
#define DOWN downs[!p.shown_state]

static inline uint32_t both_down(void) { return md.vdp.vsram[0] | (uint32_t)md.vdp.vsram[1] << 16; }

struct painter_due painter_due;
struct md_shown md_shown __attribute__((aligned(16)));
/* two dots for each byte of a pattern, for each palette.  HIGHLIGHT has none */
static uint32_t pairs[LIGHTS][4][256] __attribute__((aligned(1024)));
static uint16_t colours[LIGHTS * 64];	/* 64 for each light */
static uint16_t colours_from[LIGHTS][64];	/* the words of CRAM that they are from, or 0 */
static uint8_t kind[0x2000];		/* of a pattern: see make() */
static uint32_t made[0x2000][8] __attribute__((aligned(16)));	/* patterns that are turned */
static look_t looks[0x400] __attribute__((aligned(16)));
static uint32_t looked[0x400];		/* the turn of the look_t, or 0: its names have changed */
static uint32_t uses[0x400];		/* a bit for each 2 KiB of patterns that its names are from */
static struct { uint32_t high, low; } palettes[0x400];	/* the two bits of the palettes of these names */
static uint8_t palettes_known[0x400];	/* they are as the names are now */

#define scroll_of painter_due.scroll
#define FROM_LINE painter_due.from	/* the lines from <= y < to are noted, and not painted */
#define TO painter_due.to

static inline uint16_t *dot(unsigned y, int x) { return md_shown.before + 8 + (int)(y * WIDE) + x; }

/* bits for lines */

/* those of the lines from y on that are in the same word, but before end */
static inline uint32_t lines_of(unsigned y, unsigned end)
{
	return ~0u << (y & 31) & (end > (y | 31) ? ~0u : ~(~0u << (end & 31)));
}
static inline void mark(uint32_t *bits, unsigned y, unsigned end)
{
	for (; y < end; y = (y | 31) + 1)
		bits[y >> 5] |= lines_of(y, end);
}
static int some_stay(const uint32_t *bits, unsigned y, unsigned end)	/* is there one without its bit? */
{
	for (; y < end; y = (y | 31) + 1)
		if (~bits[y >> 5] & lines_of(y, end))
			return 1;
	return 0;
}

/* ---------------------------------------------------------------- patterns
 *
 * A pattern is known by the bits of its name: 0-10 the number, 11 mirrored, 12 upside down.  In interlace mode 2 the
 * number has 10 bits, and bit 10 is set for the odd rows of its 16.  The plain ones lie in VRAM, the others are made
 * when somebody wants them.
 */
enum {
	FILLED = 0x80,			/* FILLED | n: all dots are n */
	PART = 1, FULL = 2,		/* else: it has holes, or none.  None of the three is set: it is not known */
	HAS_14 = 4,			/* there are dots 14 or 15 */
	IN_USE = 0x40,			/* names have it */
	TO_CHECK = 0x20			/* it is in p.check[] */
};

static unsigned make(unsigned id)
{
	uint32_t *to = made[id], first = 0, holes = 0, alike = 1, special = 0;
	const uint16_t *from = &md.vram[(id & (p.tall ? 0x3ff : 0x7ff)) << (p.tall ? 5 : 4)];
	const int plain = !p.tall && !(id & 0x1800);	/* it stays where it is */
	unsigned k;

	if (plain) {
		const uint32_t __attribute__((may_alias)) *w = (const void *)from;

		first = *w;
		for (unsigned i = 0; i < 8; i++, w++) {
			alike &= *w == first;
			holes |= (*w - 0x11111111) & ~*w & 0x88888888;
			special |= *w & *w << 1 & *w << 2 & 0x88888888;
		}
	} else for (unsigned i = 0; i < 8; i++) {
		unsigned r = p.tall ? 2 * i + (id >> 10 & 1) : i;
		uint32_t w;

		if (id & 0x1000)
			r = (p.tall ? 15 : 7) - r;
		w = from[2 * r] | (uint32_t)from[2 * r + 1] << 16;
		if (id & 0x800) {
			w = w >> 16 | w << 16;
			w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
			w = (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
		}
		to[i] = w;
		if (!i)
			first = w;
		alike &= w == first;
		holes |= (w - 0x11111111) & ~w & 0x88888888;
		special |= w & w << 1 & w << 2 & 0x88888888;
	}
	if (alike && first == (first & 15) * 0x11111111)
		k = FILLED | (first & 15);
	else
		k = (holes ? PART : FULL) | (special ? HAS_14 : 0);
	return kind[id] = (uint8_t)k;
}
static inline unsigned kind_of(unsigned id) { return kind[id] ? kind[id] : make(id); }
/* its rows.  Its kind has to be known */
static inline const uint32_t *rows_of(unsigned id)
{
	return p.tall || (id & 0x1800) ? made[id] : (const uint32_t *)(const void *)&md.vram[id << 4];
}

/* a pattern that names have is another now: who changes something begins a new turn */
static void other_kind(unsigned id)
{
	const unsigned n = id & (p.tall ? 0x3ff : 0x7ff);

	p.other[n >> 5] |= 1u << (n & 31);
	p.news_planes |= 1u << (n << p.tall >> 6);
	p.valid_turn = p.turn + 1;
}
/* These 32 bytes of VRAM have changed, and a new turn will begin.  Who asks for a kind says checked() before */
static void changed(unsigned part)
{
	const unsigned step = p.tall ? 0x400 : 0x800;

	looked[part >> 1] = 0;
	palettes_known[part >> 1] = 0;
	for (unsigned k = p.tall ? part >> 1 : part; k < 0x2000; k += step)
		if (!(kind[k] & IN_USE))
			kind[k] = 0;
		else if (!(kind[k] & TO_CHECK)) {
			if (p.checks < CHECKS) {
				p.check[p.checks++] = (uint16_t)k;
				kind[k] |= TO_CHECK;
			} else {
				kind[k] = 0;
				other_kind(k);
			}
		}
	p.new_part[part >> 5] |= 1u << (part & 31);
	p.news |= 1u << (part >> 6);
}
/* names have these patterns: only if one is of another kind now, the names have to be looked at */
static void checked(void)
{
	if (!p.checks)
		return;
	while (p.checks) {
		const unsigned k = p.check[--p.checks], before = kind[k] & ~(unsigned)TO_CHECK;

		if ((make(k) | IN_USE) != before)
			other_kind(k);
		else
			kind[k] = (uint8_t)before;
	}
	p.turn++;
}
static inline unsigned is_new(unsigned part) { return p.new_part[part >> 5] >> (part & 31) & 1; }
/* the patterns and names are as VRAM is now */
static void take_written(void)
{
	const unsigned tall = (md.vdp.reg[12] & 6) == 6;

	if (p.all_changed || p.tall != tall) {
		p.tall = (uint8_t)tall;
		memset(kind, 0, sizeof(kind));
		memset(looked, 0, sizeof(looked));
		memset(palettes_known, 0, sizeof(palettes_known));
		p.all_changed = p.checks = 0;
		p.shown_to = 0;
		p.turn++;
	}
	if (!painter_due.any_written)
		return;
	painter_due.any_written = 0;
	for (unsigned i = 0; i < 64; i++) {
		uint32_t w = painter_due.written[i];

		if (!w)
			continue;
		painter_due.written[i] = 0;
		for (unsigned k = 32 * i; w; k++, w >>= 1)
			if (w & 1)
				changed(k);
	}
	if (++p.turn >= TURNS) {
		memset(looked, 0, sizeof(looked));
		p.valid_turn = p.planes_turn = 0;
		p.turn = 1;
	}
}

/* ---------------------------------------------------------------- sprites: who is in which line */

static unsigned masked_after(unsigned y)
{
	const uint32_t l = p.line[y];

	if (l & IS_DARK)
		return DARK;
	return l & COUNTED ? l & USED ? USED_UP : 0 : (l & 0x3ff) >= TOO_WIDE - 1 ? USED_UP : 0;
}
/* in this line the sprite is not all there, but so many cells of it, and none behind it */
static void cut(unsigned y, unsigned item, unsigned cells)
{
	if (!p.any_cut) {
		p.any_cut = 1;
		memset(p.cut, 0xff, sizeof(p.cut));
	}
	if (p.cut[y] == 0xffff)
		p.cut[y] = (uint16_t)(item << 3 | cells);
}

static inline int boxes_meet(const item_t *a, const item_t *b)
{
	return a->x < b->x + 8 * b->w && b->x < a->x + 8 * a->w && a->y < b->end && b->y < a->end;
}
/* does the box of this new one touch one before it?  Most do not come near one.  meet: a bit for each line in which
 * two do */
static void find_meeting(cells_t *there, uint32_t *meet, const item_t *t, unsigned n)
{
	const cells_t g = t->groups;
	unsigned near = 0;

	for (unsigned i = t->y >> 3; i <= (t->end - 1u) >> 3; i++) {
		near |= (there[i] & g) != 0;
		there[i] |= g;
	}
	if (!near)
		return;
	for (unsigned k = p.last_items; k < n; k++) {
		const item_t *o = &items[k];

		if (boxes_meet(t, o))
			mark(meet, t->y > o->y ? t->y : o->y, t->end < o->end ? t->end : o->end);
	}
}

/* entry s of the list, as far as it is in the lines from <= y < end */
typedef struct { int top, a, b; unsigned x, w, h, seen; } place_of_t;
static inline int place_of(place_of_t *q, unsigned s, int from, int end)
{
	const uint16_t *own = md.vdp.sat[s];
	const unsigned h40 = md.vdp.reg[12] & 1;

	q->h = (own[1] >> 8 & 3) + 1;
	q->top = p.scan_tall ? (int)((own[0] & 0x3ff) + 1u - p.field) / 2 - 128 : (int)(own[0] & 0x1ff) - 128;
	q->a = q->top < from ? from : q->top;
	q->b = q->top + 8 * (int)q->h > end ? end : q->top + 8 * (int)q->h;
	if (q->a >= q->b)
		return 0;
	q->w = (own[1] >> 10 & 3) + 1;
	q->x = md.vram[((md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8) + 4 * s + 3] & 0x1ff;
	q->seen = q->x + 8 * q->w > 128 && q->x < (h40 ? 448 : 384);
	return 1;
}
static inline unsigned next_of(unsigned s)
{
	s = md.vdp.sat[s][1] & 0x7f;
	return s < (md.vdp.reg[12] & 1 ? 80 : 64) ? s : 0;
}
/* Lines with too many sprites or cells, or with one that has X = 0: what is left out.  n: the number of their first
 * item */
static void limits(unsigned from, unsigned end, unsigned n, unsigned before)
{
	enum { CELLS = 0x3f, ONE = 0x40, ROOM = 0x7c0, BEFORE = 0x800, FIRST_AT_0 = 0x1000 };
	const unsigned h40 = md.vdp.reg[12] & 1, all = h40 ? 40 | 20 * ONE : 32 | 16 * ONE;
	static uint16_t left[LINES_MOST];
	place_of_t q;

	for (unsigned y = from; y < end; y++)
		left[y] = (uint16_t)all;
	for (unsigned i = h40 ? 80 : 64, s = 0; i; i--) {
		if (place_of(&q, s, (int)from, (int)end)) {
			for (unsigned y = (unsigned)q.a; y < (unsigned)q.b; y++) {
				unsigned l = left[y];

				if (!(p.line[y] & (TOO_WIDE | OVER | AT_0)))
					continue;
				if (!(l & CELLS) || !(l & ROOM)) {
					cut(y, n, 0);
					continue;
				}
				if (!q.x) {				/* it hides those behind it (10.19) */
					if (l & BEFORE)
						cut(y, n, 0);
					if ((l & ROOM) == (all & ROOM))
						l |= FIRST_AT_0;
					l &= ~(unsigned)BEFORE;
				} else
					l |= BEFORE;
				if ((l & CELLS) < q.w) {
					cut(y, n, q.seen ? l & CELLS : 0);
					l &= ~(unsigned)CELLS;
				} else
					l -= q.w;
				left[y] = (uint16_t)(l - ONE);
			}
			n += q.seen;
		}
		s = next_of(s);
		if (!s)
			break;
	}
	for (unsigned y = from; y < end; y++) {
		if (p.line[y] & (TOO_WIDE | OVER | AT_0)) {
			/* one with X = 0 comes first, and the line before used all its cells (10.19) */
			if ((left[y] & FIRST_AT_0) && (before & USED_UP))
				cut(y, 0, 0), p.cut[y] = 0;
			p.line[y] |= COUNTED | (!(left[y] & CELLS) && (left[y] & BEFORE) ? USED : 0);
		}
		before = masked_after(y);
	}
}
/* the sprites of the lines from <= y < end by the list as it is now */
static void scan(unsigned from, unsigned end)
{
	const unsigned h40 = md.vdp.reg[12] & 1;
	const uint32_t empty = h40 ? IS_H40 | NO_SPRITES(40, 20) : NO_SPRITES(32, 16);
	unsigned before = !from ? 0 : from == p.first ? p.masked : masked_after(from - 1), n = p.items;
	static cells_t there[LINES_MOST / 8 + 1];	/* where there is a sprite already, by 8 lines */
	static uint32_t meet[LINES_MOST / 32 + 1], at_0[LINES_MOST / 32 + 1];	/* a bit for each line */
	uint32_t any = 0, all = empty;
	place_of_t q;

	p.last_items = p.items;
	p.scan_from = (uint16_t)from;
	p.sprites_to = (uint16_t)end;
	if (!(md.vdp.reg[1] & 0x40)) {
		for (unsigned y = from; y < end; y++)
			p.line[y] = IS_DARK;
		return;
	}
	memset(there, 0, sizeof(there));
	memset(meet, 0, sizeof(meet));
	memset(at_0, 0, sizeof(at_0));
	/* first what is more or less than in the line before */
	memset(&p.line[from], 0, (end + 1 - from) * sizeof(*p.line));
	if (p.any_cut)
		memset(&p.cut[from], 0xff, (end - from) * sizeof(*p.cut));
	if (before & DARK) {				/* nobody has looked for the sprites of this line (10.21) */
		p.line[from++] = empty;
		before = 0;
	}
	p.scan_tall = (md.vdp.reg[12] & 6) == 6;
	for (unsigned i = h40 ? 80 : 64, s = 0; i; i--) {
		if (place_of(&q, s, (int)from, (int)end)) {
			const uint32_t more = A_SPRITE + q.w;

			p.line[q.a] += more;
			p.line[q.b] -= more;
			if (!q.x)
				mark(at_0, (unsigned)q.a, (unsigned)q.b);
			if (q.seen) {
				const int left = (int)q.x - 128;
				const int first = left >> 3, last = (left + 8 * (int)q.w + 7) >> 3;
				const unsigned e = md.vram[((md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8) + 4 * s + 2];
				const unsigned part = (e & (p.scan_tall ? 0x3ff : 0x7ff)) << p.scan_tall;
				item_t *t = &items[n];

				t->groups = FROM(first < 0 ? 0 : first) & ~FROM(last);
				t->uses = 1u << (part >> 6) | 1u << ((part + (q.w * q.h << p.scan_tall) - 1) >> 6 & 31);
				t->x = (int16_t)left, t->top = (int16_t)q.top;
				t->y = (uint8_t)q.a, t->end = (uint8_t)q.b, t->w = (uint8_t)q.w, t->h = (uint8_t)q.h;
				t->entry = (uint16_t)e;
				t->odd = p.scan_tall && ((md.vdp.sat[s][0] ^ p.field) & 1);
				t->tall = p.scan_tall;
				find_meeting(there, meet, t, n);
				n++;
			}
		}
		s = next_of(s);
		if (!s)
			break;
	}
	p.items = (uint16_t)n;
	for (unsigned y = from; y < end; y++) {
		p.line[y] = all += p.line[y];
		any |= all;
	}
	for (unsigned i = 0; i < LINES_MOST / 32 + 1; i++)
		if (meet[i] | at_0[i])
			for (unsigned y = 32 * i, m = meet[i], z = at_0[i]; m | z; y++, m >>= 1, z >>= 1) {
				const uint32_t l = (m & 1 ? MAY_HIT : 0) | (z & 1 ? AT_0 : 0);

				if (l)
					p.line[y] |= l, any |= l;
			}
	p.any_line |= any;
	if (any & (TOO_WIDE | OVER | AT_0))
		limits(from, end, p.last_items, before);
}

/* the cell c of a sprite: its pattern, in the row of cells with the line y */
static inline unsigned item_id(const item_t *t, unsigned c, unsigned y)
{
	unsigned row = (unsigned)((int)y - t->top) >> 3, e = t->entry, n;

	if (e & 0x1000)
		row = t->h - 1u - row;
	if (e & 0x800)
		c = t->w - 1u - c;
	n = e + c * t->h + row;
	return t->tall ? (n & 0x3ff) | (t->odd ? 0x400u : 0) | (e & 0x1800) : (n & 0x7ff) | (e & 0x1800);
}
static inline unsigned cut_of(unsigned y) { return p.any_cut ? p.cut[y] : 0xffff; }
/* where the dots of a pattern's row are not 0: the lowest of the 4 bits of each */
#define EACH_DOT 0x11111111u
static inline uint32_t set_dots(uint32_t w)
{
	w |= w >> 1;
	return (w | w >> 2) & EACH_DOT;
}
/* do two sprites of a line have a dot at the same place? */
static int hit(unsigned y, unsigned width)
{
	const unsigned cut = cut_of(y), most = cut >> 3;
	static uint32_t there[42];		/* the dots by 8, one more at each side */

	memset(there, 0, sizeof(there));
	for (unsigned k = y < p.scan_from ? 0 : p.last_items; k < p.items && k <= most; k++) {
		const item_t *t = &items[k];
		const unsigned w = k == most ? cut & 7 : t->w, right = 4 * (t->x & 7);

		if (y < t->y || y >= t->end)
			continue;
		for (unsigned c = 0; c < w; c++) {
			const int g = (t->x >> 3) + (int)c;
			uint32_t v, dots;
			unsigned id;

			if (g < -1 || g >= (int)width / 8)
				continue;
			id = item_id(t, c, y);
			if ((kind_of(id) & ~(unsigned)IN_USE) == FILLED)
				continue;
			v = rows_of(id)[((unsigned)((int)y - t->top)) & 7];
			v = set_dots(v >> 16 | v << 16);	/* the left one on top */
			dots = v >> right;
			if (g >= 0 && (there[g + 1] & dots))
				return 1;
			there[g + 1] |= dots;
			dots = v << 1 << (31 - right);
			if (g + 1 < (int)width / 8 && (there[g + 2] & dots))
				return 1;
			there[g + 2] |= dots;
		}
	}
	return 0;
}
/* md.vdp.over and hit for all lines that are noted.  The patterns are still as they were for them */
void painter_flags_to(void)
{
	const unsigned to = TO;

	if (p.sprites_to < to) {		/* at once for the lines to come: most often the list stays as it is */
		const unsigned room = p.items <= ITEMS - 160;	/* not only for this look at the list */
		const unsigned last = room && md.vdp.lines >= to ? md.vdp.lines : LINES_MOST;

		scan(p.sprites_to, room && to + p.ahead < last ? to + p.ahead : last);
		p.ahead *= 2;
	}
	if (p.any_line & (OVER | MAY_HIT))
		for (unsigned y = painter_due.flags_to, taken = 0; y < to; y++) {
			const uint32_t l = p.line[y];

			if (l & OVER)
				md.vdp.over = 1;
			if ((l & MAY_HIT) && !md.vdp.hit) {
				if (!taken) {
					take_written();
					checked();
				}
				taken = 1;
				if (hit(y, l & IS_H40 ? 320 : 256))
					md.vdp.hit = 1;
			}
		}
	painter_due.flags_to = (uint16_t)to;
}

/* ---------------------------------------------------------------- colours */

/* 11.7: normal 2c, shadow c, highlight c + 7.  all: all bits of CRAM count */
static uint16_t colour(unsigned c, unsigned light, unsigned all)
{
	unsigned r, g, b;

	c = c >> 1 & (all ? 0x777 : 0x111);
	r = c & 7, g = c >> 4 & 7, b = c >> 8;
	if (light == NORMAL)
		r *= 2, g *= 2, b *= 2;
	else if (light == HIGHLIGHT)
		r += 7, g += 7, b += 7;
	return (uint16_t)(md_rgb[0][r] + md_rgb[1][g] + md_rgb[2][b]);
}
/* Nothing of VRAM is seen: the display is off, or all colours are the same one.  So it is in many games while they load
 * and before they fade in */
static int nothing_seen(void)
{
	const uint16_t *c = md.vdp.cram;
	const unsigned bits = md.vdp.reg[0] & 4 ? 0xeee : 0x222;
	unsigned i = md.vdp.reg[1] & 0x40 ? 63 : 0;

	while (i && !((c[i] ^ c[0]) & bits))
		i--;
	return !i && !(md.vdp.reg[1] & 0x40 && md.vdp.reg[12] & 8);
}
/* words of this palette are others: which tables have to be looked at.  The backdrop is in all */
static void old_palette(unsigned i)
{
	p.old_colours |= (i ^ md.vdp.reg[7]) & 0x30 ? 0x01010101u << (i >> 4) : ~0u;
}
/* brings the tables to the colours of this moment.  Dot 0 shows the backdrop */
static void set_colours(unsigned light)
{
	enum { ALL_BITS = 0x1000, KNOWN = 0x2000 };	/* beside the word of CRAM: register 0 lets all bits count */
	const unsigned more = md.vdp.reg[0] & 4 ? ALL_BITS | KNOWN : KNOWN, back = md.vdp.cram[md.vdp.reg[7] & 0x3f];
	unsigned old = p.old_colours >> 8 * light & 15;

	p.old_colours &= ~(15u << 8 * light);
	for (unsigned k = 0; old; k += 16, old >>= 1) {
		uint16_t *have = &colours[64 * light + k];
		uint32_t *to = pairs[light][k >> 4], right[16];
		unsigned other = 0;

		for (unsigned i = 0; (old & 1) && i < 16; i++) {
			const unsigned w = (i ? md.vdp.cram[k + i] : back) | more;

			if (colours_from[light][k + i] == w)
				continue;
			colours_from[light][k + i] = (uint16_t)w;
			have[i] = colour(w, light != SPRITE_SHADOW ? light : i == 14 ? NORMAL : SHADOW, w & ALL_BITS);
			other = 1;
		}
		if (!other || light == HIGHLIGHT)
			continue;
		for (unsigned i = 0; i < 16; i++)
			right[i] = (uint32_t)have[i] << 16;
		for (unsigned i = 0; i < 16; i++)
			for (unsigned j = 0; j < 16; j += 4, to += 4) {
				to[0] = have[i] | right[j];
				to[1] = have[i] | right[j + 1];
				to[2] = have[i] | right[j + 2];
				to[3] = have[i] | right[j + 3];
			}
	}
}

/* cells and groups of 8 dots on the screen: cell n has the groups n - 1 and n, or without a scroll only the first */
static inline cells_t of_groups(cells_t g, unsigned f) { return g >> 1 | (f ? g : 0); }
static inline cells_t to_groups(cells_t c, unsigned f) { return (c << 1 | (f ? c : 0)) & p.groups; }
static inline void add(cells_t *to, unsigned y, unsigned rows, cells_t groups)
{
	while (rows--)
		to[y++] |= groups;
}

/* where the 8 dots from x on are */
static inline cells_t two_groups(int x)
{
	const int g = x >> 3;

	return (g >= 0 ? BIT(g) : 0) | ((x & 7) && g >= -1 ? BIT(g + 1) : 0);
}

/* slow() has to paint these at the end */
static void add_slow(unsigned y, unsigned rows, cells_t groups)
{
	if (!p.any_slow)
		memset(p.slow, 0, sizeof(p.slow));
	p.any_slow = 1;
	add(p.slow, y, rows, groups);
}

/* ---------------------------------------------------------------- planes, cut into strips */

/* kinds: not empty; without a hole */
static inline unsigned has_some(unsigned k) { return !(k & FILLED) || (k & 15); }
static inline unsigned has_all(unsigned k) { return k & FILLED ? (k & 15) != 0 : k >> 1 & 1; }

static void look_at(unsigned c)
{
	const uint16_t *names = &md.vram[c << 5];
	const unsigned mask = p.tall ? 0x3ff : 0x7ff;
	uint32_t some = 0, full = 0, flat = 0, high = 0, all = 0;

	for (unsigned i = 0; i < 32; i++) {
		unsigned e = names[i], id = e & p.names_mask, k = kind[id];

		if (!(k & IN_USE)) {
			if (!k)
				k = make(id);
			kind[id] = (uint8_t)(k | IN_USE);
		}
		some = some << 1 | has_some(k);
		full = full << 1 | has_all(k);
		flat = flat << 1 | k >> 7;
		high = high << 1 | e >> 15;
		all |= 1u << (((e & mask) << p.tall) >> 6);
		if (p.tall) {				/* both halves of its rows */
			k = kind_of(id | 0x400);
			kind[id | 0x400] = (uint8_t)(k | IN_USE);
			some |= has_some(k);
			full &= ~1u | has_all(k);
			flat &= ~1u;
		}
	}
	looks[c] = (look_t){ some, full, flat, high };
	uses[c] = all;
}
/* those of them that are of these palettes: a bit for each */
static uint32_t of_palettes(unsigned c, unsigned which)
{
	uint32_t high = palettes[c].high, low = palettes[c].low, m = 0;

	if (!palettes_known[c]) {
		const uint16_t *names = &md.vram[c << 5];

		for (unsigned i = 0; i < 32; i++) {
			high = high << 1 | (names[i] >> 14 & 1);
			low = low << 1 | (names[i] >> 13 & 1);
		}
		palettes[c].high = high, palettes[c].low = low;
		palettes_known[c] = 1;
	}
	if (which & 1)
		m = ~(high | low);
	if (which & 2)
		m |= low & ~high;
	if (which & 4)
		m |= high & ~low;
	return which & 8 ? m | (high & low) : m;
}
/* those of them that look other than in the last picture: what is new in VRAM, and the palettes with other colours */
static uint32_t fresh(unsigned c, unsigned other)
{
	const uint16_t *names = &md.vram[c << 5];
	uint32_t m = 0;

	if (p.news) {
		m = (is_new(2 * c) ? 0xffff0000 : 0) | (is_new(2 * c + 1) ? 0xffff : 0);
		if (uses[c] & p.news) {
			const uint32_t *bits = p.new_part;
			uint32_t own = 0;

			for (const uint16_t *n = names; n < names + 32 && !p.tall; n++)
				own = own << 1 | (bits[(*n & 0x7ff) >> 5] >> (*n & 31) & 1);
			for (const uint16_t *n = names; n < names + 32 && p.tall; n++)
				own = own << 1 | (bits[(*n & 0x3ff) >> 4] >> (2 * *n & 30) & 3 ? 1 : 0);
			m |= own;
		}
	}
	return other ? m | (of_palettes(c, other) & looks[c].some) : m;
}
static inline cells_t view(uint32_t a, uint32_t b, uint32_t c, unsigned left)
{
	uint32_t hi = a << left | b >> 1 >> (31 - left), lo = b << left | c >> 1 >> (31 - left);

	return (cells_t)hi << 32 | lo;
}
/* the next line at which the pattern of a name changes, or NEVER */
static inline unsigned wait_of(unsigned e)
{
	const unsigned n = p.tall ? (e & 0x3ff) << 1 : e & 0x7ff, at = p.wait[n];

	return p.tall && p.wait[n + 1] < at ? p.wait[n + 1] : at;
}
/* and one of 32 names or of their patterns */
static unsigned wait_of_names(unsigned c)
{
	const uint16_t *names = &md.vram[c << 5];
	unsigned first = p.wait[2 * c] < p.wait[2 * c + 1] ? p.wait[2 * c] : p.wait[2 * c + 1];

	if (uses[c] & p.waiting)
		for (unsigned i = 0; i < 32; i++) {
			const unsigned at = wait_of(names[i]);

			if (at < first)
				first = at;
		}
	return first;
}
/* those of them that change before the line end */
static uint32_t changing(unsigned c, unsigned end)
{
	const uint16_t *names = &md.vram[c << 5];
	uint32_t m = (p.wait[2 * c] < end ? 0xffff0000 : 0) | (p.wait[2 * c + 1] < end ? 0xffff : 0);

	if (uses[c] & p.waiting)
		for (unsigned i = 0; i < 32; i++)
			if (wait_of(names[i]) < end)
				m |= 0x80000000u >> i;
	return m;
}
/* early(): these 32 bytes, or the pattern of a name, are needed from line y on */
static inline void need_part(unsigned k, unsigned y)
{
	if (y < p.need_from[k])
		p.need_from[k] = (uint8_t)y;
}
static inline void need_pattern(unsigned e, unsigned y)
{
	const unsigned n = p.tall ? (e & 0x3ff) << 1 : e & 0x7ff;

	need_part(n, y);
	if (p.tall)
		need_part(n + 1, y);
}
/* and 32 names with their patterns, if something of them changes */
static inline void need_names(unsigned c, unsigned y)
{
	const uint16_t *names = &md.vram[c << 5];
	const uint8_t *wait = p.wait;
	unsigned first = p.wait[2 * c] & p.wait[2 * c + 1];

	if (first == NEVER && !(uses[c] & p.waiting))
		return;
	need_part(2 * c, y);
	need_part(2 * c + 1, y);
	p.named[c >> 4] |= 3u << (2 * c & 31);
	for (const uint16_t *n = names; n < names + 32; n++)
		if (p.tall ? wait_of(*n) != NEVER : wait[*n & 0x7ff] != NEVER) {
			need_pattern(*n, y);
			first = 0;
		}
	if (first != NEVER)
		p.moves[c >> 5] |= 1u << (c & 31);
}
static unsigned has_other(unsigned c)
{
	const uint16_t *names = &md.vram[c << 5];
	const unsigned mask = p.tall ? 0x3ff : 0x7ff;
	unsigned some = 0;

	for (unsigned i = 0; i < 32; i++)
		some |= p.other[(names[i] & mask) >> 5] >> (names[i] & 31);
	return some & 1;
}
static inline void see(unsigned c)
{
	const uint32_t t = looked[c];

	if (t >= p.valid_turn && t)
		return;
	if (!t || t < p.planes_turn || ((uses[c] & p.news_planes) && has_other(c)))
		look_at(c);
	looked[c] = p.turn;
}
/* where they have priority it is bright (11.6) */
static void shade(const strip_t *s, unsigned n)
{
	for (; n--; s++) {
		const cells_t its = p.part[s->part], g = s->high << 1, bright = (s->f ? g & s->high : g) & its;
		const cells_t dark = ~((s->f ? g | s->high : g) & its);

		for (unsigned y = s->y; y < s->y + s->rows; y++)
			p.bright[y] |= bright, p.dark[y] &= dark;
	}
}

static unsigned seen[3];	/* which 32 names a strip shows.  Not on the stack: it has little room */

/* the next line at which something in them changes, or NEVER */
static __attribute__((noinline)) unsigned wait_of_seen(unsigned third)
{
	unsigned at = NEVER;

	for (unsigned l = 0; l < 2 + third; l++)
		if (p.moves[seen[l] >> 5] >> (seen[l] & 31) & 1) {
			const unsigned first = wait_of_names(seen[l]);

			at = first < at ? first : at;
		}
	return at;
}
/* Something that a strip shows changes at line at, before it ends.  slow() paints these cells when it is there */
static __attribute__((noinline)) void mend(const strip_t *s, unsigned at, unsigned third)
{
	const unsigned end = s->y + s->rows, left = s->column & 31;
	const uint32_t a = changing(seen[0], end), b = changing(seen[1], end), c = third ? changing(seen[2], end) : 0;

	if (at < s->y)
		at = s->y;
	add_slow(at, end - at, to_groups(view(a, b, c, left) & of_groups(p.part[s->part], s->f), s->f));
}

static const uint8_t sizes[4] = { 32, 64, 32, 128 };	/* of a plane.  2 is forbidden (8.16) */

/* the vertical scroll of a plane for pair n of cells; -1 is the one that looks in at the left (8.7, 8.13, 8.14) */
static unsigned scroll_y(unsigned which, int n)
{
	const uint16_t *v = md.vdp.vsram;

	if (!(md.vdp.reg[11] & 4))
		return v[which];
	return n >= 0 ? v[2 * (unsigned)n + which] : p.h40 ? v[38] & v[39] : 0;
}
/* so many lines, up to n, have the same scroll as this one.  which: the bits of it that count */
static inline unsigned alike(const uint32_t *scroll, unsigned y, unsigned n, uint32_t which)
{
	const uint32_t first = scroll[y];
	unsigned k = 1;

	while (k < n && !((scroll[y + k] ^ first) & which))
		k++;
	return k;
}
/* where the names of plane A (0), B (1) or the window (2) are, in words, how many dots it is high, less 1, and how it
 * moves: which bits of a scroll are its own, and the vertical one of the next lines */
typedef struct { unsigned base, w, mask, shift; uint32_t moves; const down_t *down; } plane_t;
static inline plane_t plane_of(unsigned which)
{
	const uint8_t *r = md.vdp.reg;

	if (which == 2)				/* it does not move */
		return (plane_t){ (r[3] & (p.h40 ? 0x3cu : 0x3eu)) << 9, p.h40 ? 64 : 32,
				  (32u << (3 + p.tall)) - 1, 0, 0, p.down };
	return (plane_t){ which ? (r[4] & 7u) << 12 : (r[2] & 0x38u) << 9, sizes[r[16] & 3],
			  ((unsigned)sizes[r[16] >> 4 & 3] << (3 + p.tall)) - 1, which ? 16 : 0,
			  which ? 0xffff0000 : 0xffff, p.down };
}
/* The row of a plane that is seen in line y.  In the next ones, up to *k of them, there are the rows below it in the
 * same cells: *k becomes how many.  Who asks goes from the top to the bottom */
static inline unsigned row_of(plane_t *q, unsigned y, unsigned *k)
{
	const down_t *d = q->down;
	unsigned v;

	while (d->end <= y || (d->end < y + *k && !((d[0].scroll ^ d[1].scroll) & q->moves)))
		d++;
	q->down = d;
	v = ((y << p.tall) + ((d->scroll & q->moves) >> q->shift) + (p.tall ? p.field : 0)) & q->mask;
	if (*k > d->end - y)
		*k = d->end - y;
	if (*k > 8 - (v >> p.tall & 7))
		*k = 8 - (v >> p.tall & 7);
	return v;
}
/* early(): all names that it may show in some lines, by whole rows of the table */
static void need_rows(unsigned which, unsigned y, unsigned end)
{
	plane_t q = plane_of(which);
	unsigned before = ~0u;

	for (unsigned v, k; y < end; y += k) {
		k = 8;
		v = row_of(&q, y, &k) >> (3 + p.tall);
		for (unsigned c = 0; v != before && c < q.w / 32; c++) {
			const unsigned these = (q.base + (v * q.w & 0xfff)) / 32 + c;

			see(these);
			need_names(these, y);
		}
		before = v;
	}
}
/* The strips of a plane or the window in some lines, and what is new in them */
static void strips(unsigned which, unsigned y, unsigned end, unsigned part)
{
	plane_t q = plane_of(which);
	const unsigned m = (q.w - 1) >> 5;
	const uint32_t always = (q.w - 1) << 8 | which << 16 | part << 24;	/* in strip_t */
	const unsigned news = !p.whole && (p.news | p.any_other_colour);
	const cells_t groups = p.part[part];
	const look_t *a = looks, *b = looks, *c = looks;
	unsigned key = ~0u;		/* the names that a, b and c are of */
	unsigned at = NEVER;		/* something in them changes at this line */
	unsigned fresh_for = ~0u;	/* fa, fb and fc are what is new in them, with these other palettes */
	static uint32_t fa, fb, fc;
	cells_t any = 0;
	strip_t *s = &p.strip[which][p.strips[which]];

	while (y < end) {
		const unsigned x = (scroll_of[y] & q.moves) >> q.shift, f = x & 7;
		const unsigned column = (0u - 1 - (x >> 3)) & (q.w - 1), left = column & 31, i = column >> 5;
		const cells_t cells = of_groups(groups, f);
		unsigned v, row, names, k = end - y < 8 ? end - y : 8;
		cells_t some, high;
		volatile cells_t __attribute__((may_alias)) *cell;
		volatile uint32_t __attribute__((may_alias)) *to;

		v = row_of(&q, y, &k), row = v >> p.tall & 7;
		names = q.base + ((v >> (3 + p.tall)) * q.w & 0xfff);
		k = alike(scroll_of, y, k, q.moves);
		/* lines that are scrolled one by one have the same names as the one before */
		if (key >> 1 != (names << 2 | i) || (left > 23 && !(key & 1))) {
			const unsigned first = (names >> 5) + i, second = (names >> 5) + ((i + 1) & m);
			const unsigned third = (names >> 5) + ((i + 2) & m);

			key = names << 3 | i << 1 | (left > 23);
			a = &looks[first], b = &looks[second], c = &looks[third];
			see(first);
			see(second);
			if (key & 1)
				see(third);
			if (p.waiting) {
				seen[0] = first, seen[1] = second, seen[2] = third;
				at = wait_of_seen(key & 1);
			}
			fresh_for = ~0u;
		}
		some = view(a->some, b->some, c->some, left) & cells;
		high = view(a->high, b->high, c->high, left) & cells;
		any |= some & high;
		to = (volatile void *)s, cell = &s->some;	/* front to back: no line of the cache twice */
		to[0] = y | k << 8 | row << 16 | f << 24;
		to[1] = names | (p.tall && (v & 1) ? 0x4000000 : 0);
		to[2] = column | always;
		cell[0] = some;
		cell[1] = view(a->full, b->full, c->full, left) & cells;
		cell[2] = view(a->flat, b->flat, c->flat, left);
		cell[3] = high;
		s++;
		if (at < y + k)
			mend(s - 1, at, key & 1);
		if (news && (k > 1 || p.need[y] != ALL)) {
			unsigned other = 0;

			if (p.any_other_colour)
				for (unsigned l = y; l < y + k; l++)
					other |= p.other_colour[l];
			if (other != fresh_for) {
				fresh_for = other;
				fa = fresh((unsigned)(a - looks), other), fb = fresh((unsigned)(b - looks), other);
				fc = key & 1 ? fresh((unsigned)(c - looks), other) : 0;
			}
			if (fa | fb | fc)
				add(p.need, y, k, to_groups(view(fa, fb, fc, left) & cells, f));
		}
		y += k;
	}
	p.some_high[which] |= any != 0;
	p.strips[which] = (unsigned)(s - p.strip[which]);
}

/* cells of one plane against those of another one, which lie g and f dots to the right.  All cells beside the picture
 * count as covered */
static inline cells_t covered(cells_t c, unsigned g, unsigned f)
{
	c |= ~p.cells | (g ? 0 : BIT(0));
	return g == f ? c : g < f ? c & (c << 1 | 1) : c & (c >> 1 | BIT(0));
}
static inline cells_t touching(cells_t c, unsigned g, unsigned f)
{
	return g == f ? c : g < f ? c | c << 1 : c | c >> 1;
}
/* all cells of a strip, and those that have to be painted */
static inline cells_t cells_of(const strip_t *s) { return of_groups(p.part[s->part], s->f); }
static cells_t needed(const strip_t *s)
{
	cells_t g = 0;

	if (p.whole)
		return cells_of(s);
	for (unsigned y = s->y; y < s->y + s->rows; y++)
		g |= p.need[y];
	return of_groups(g & p.part[s->part], s->f);
}
static inline void painted(cells_t c, unsigned f, unsigned y, unsigned rows)
{
	if (!p.whole)
		add(p.need, y, rows, to_groups(c, f));
}

/* ---------------------------------------------------------------- cells: the inner loops
 *
 * They are in painter_mips.S for the console, and here for other computers
 */

/* some cells of a strip.  painter_mips.S knows the places of these */
typedef struct {
	uint16_t *to;			/* where cell 0 goes: a round address */
	const uint16_t *names;
	uint32_t column, wrap;		/* of cell 0; columns - 1 */
	uint32_t mask, odd;		/* what of a name chooses the pattern, and what is set in it */
	const uint32_t *plain, *turned;	/* the patterns, from their first row that is drawn */
	const uint32_t *two;		/* the tables of the four palettes */
	uint32_t rows;
} job_t;
/* a cell of a row that is drawn line by line */
typedef struct {
	uintptr_t from;			/* its pattern, and SPECIAL if it has holes to leave out; or ONE_COLOUR */
	uintptr_t two;			/* its table, or two dots of its colour */
} place_t;
#define SPECIAL (~(~(uintptr_t)0 >> 1))	/* the topmost bit */
#define WITHOUT(a) ((uintptr_t)(a) & ~SPECIAL)	/* an address without it: on the console every address has it */
#define ONE_COLOUR SPECIAL
#define ROWS(first, n) ((first) << 8 | (n))

#ifdef PAINTER_ASM
void painter_cells(const job_t *j, uint32_t left, uint32_t right);
void painter_filled(const job_t *j, uint32_t left, uint32_t right);
void painter_row(uint16_t *to, const place_t *place, unsigned n, unsigned rows);
#else
static void eight(uint16_t *to, const uint32_t *from, const uint32_t *two)
{
	uint32_t w = *from >> 8 & 0x00ff00ff, v = *from & 0x00ff00ff, d[4];

	d[0] = two[w & 255], d[1] = two[v & 255], d[2] = two[w >> 16], d[3] = two[v >> 16];
	memcpy(to, d, 16);
}
/* cells without holes that begin at a round address; left, right: a bit for each one */
static void painter_cells(const job_t *j, uint32_t left, uint32_t right)
{
	cells_t c = (cells_t)left << 32 | right;

	for (unsigned n = 0; c; n++, c <<= 1)
		if (c >> 63) {
			unsigned e = j->names[(j->column + n) & j->wrap], id = (e & j->mask) | j->odd;
			const uint32_t *from = (e & 0x1800 ? j->turned : j->plain) + 8 * id;

			for (unsigned r = 0; r < j->rows; r++)
				eight(j->to + 8 * n + r * WIDE, from + r, j->two + 256 * (e >> 13 & 3));
		}
}
/* the same if all their dots are alike */
static void painter_filled(const job_t *j, uint32_t left, uint32_t right) { painter_cells(j, left, right); }
/* n cells beside each other, line by line, anywhere.  rows: ROWS() */
static void painter_row(uint16_t *to, const place_t *place, unsigned n, unsigned rows)
{
	for (unsigned r = rows >> 8, end = r + (rows & 15); r < end; r++, to += WIDE)
		for (unsigned i = 0; i < n; i++) {
			const uint32_t *from = place[i].from == ONE_COLOUR ? NULL : (const uint32_t *)
				((place[i].from & ~SPECIAL) | ((uintptr_t)made & SPECIAL));
			const uint32_t *two = (const uint32_t *)place[i].two;
			uint32_t w;

			if (!(place[i].from & SPECIAL)) {
				eight(to + 8 * i, from + r, two);
				continue;
			}
			w = from ? from[r] >> 16 | from[r] << 16 : 0;
			for (unsigned k = 0; k < 8; k++, w <<= 4)
				if (!from)
					to[8 * i + k] = (uint16_t)place[i].two;
				else if (w >> 28)
					to[8 * i + k] = (uint16_t)(two[w >> 28] >> 16);
		}
}
#endif

/* a cell without holes, d << 8 | rows: the first d dots by the table a, the others by b */
static void painter_split(uint16_t *to, const uint32_t *from, const uint32_t *a, const uint32_t *b, unsigned d_rows)
{
	const unsigned d = d_rows >> 8;
	const uint32_t *const t0 = d > 1 ? a : b, *const t1 = d > 3 ? a : b, *const t2 = d > 5 ? a : b;

	for (unsigned rows = d_rows & 15; rows--; from++, to += WIDE) {
		const uint32_t w = *from, last = d == 1 ? w >> 8 : d == 3 ? w : d == 5 ? w >> 24 : w >> 16;
		const uint32_t dots[4] = { t0[w >> 8 & 255], t1[w & 255], t2[w >> 24], b[w >> 16 & 255] };

		memcpy(to, dots, 16);
		if (d & 1)
			to[d - 1] = (uint16_t)a[last & 255];
	}
}

static inline unsigned name_of(const strip_t *s, unsigned n) { return md.vram[s->names + ((s->column + n) & s->wrap)]; }
#define EACH(n, c) for (unsigned n; (c) && ((n) = (unsigned)__builtin_clzll(c), 1); (c) &= ~BIT(n))

/* Lines of names as places: a line of the table is drawn many times if it is scrolled line by line.  One for each
 * light and for A, B, the window and B as it is painted at the bottom, where a hole shows the backdrop */
enum { BOTTOM = 3, LISTS = 8 };
static struct list {
	uint32_t key;			/* which line, or 0 */
	unsigned from, to;		/* the columns that are made, going on behind the last one of the table */
	place_t place[128 + 41];
} lists[LISTS];

static void forget_lists(void)
{
	for (unsigned i = 0; i < LISTS; i++)
		lists[i].key = 0;
}
/* the columns from <= a < b, those behind the last one are the first ones again */
static void make_places(place_t *to, const strip_t *s, unsigned a, unsigned b, unsigned light, int bottom)
{
	const uint16_t *names = &md.vram[s->names];
	const uint32_t *tables = pairs[light][0], *turned = made[0];
	const uint32_t *plain = p.tall ? turned : (const uint32_t *)(const void *)md.vram;
	const unsigned wrap = s->wrap, mask = p.names_mask, odd = s->odd;

	while (a < b) {
		const unsigned n = a - s->column, end = b - a > 32 ? a + 32 : b;
		uint32_t flat = (uint32_t)(s->flat << n >> 32), holes = bottom ? 0 : ~(uint32_t)(s->full << n >> 32);

		for (; a < end; a++, to++, flat <<= 1, holes <<= 1) {
			const unsigned e = names[a & wrap];
			const uint32_t *two = tables + 256 * (e >> 13 & 3);
			const uint32_t *rows = (e & 0x1800 ? turned : plain) + 8 * ((e & mask) | odd);

			if ((int32_t)flat < 0) {
				to->from = ONE_COLOUR;
				to->two = two[*rows & 255];
			} else {
				to->from = WITHOUT(rows) | ((int32_t)holes < 0 ? SPECIAL : 0);
				to->two = (uintptr_t)two;
			}
		}
	}
}
/* the cells from <= n < to of a strip */
static const place_t *places_of(const strip_t *s, unsigned from, unsigned to, unsigned light, int bottom)
{
	struct list *l = &lists[2 * (bottom ? BOTTOM : s->which) + light];
	const uint32_t key = 0x80000000 | (uint32_t)s->odd << 16 | s->names;
	const unsigned first = s->column + from, last = s->column + to;
	unsigned a = l->to, b = last;		/* what is still to be made */

	if (l->key != key || first > l->to || last < l->from) {
		l->key = key;
		a = l->from = first;
		l->to = last;
	} else if (first < l->from) {
		a = first;
		if (last <= l->to)
			b = l->from;
		else
			l->to = last;
		l->from = first;
	} else if (last > l->to)
		l->to = last;
	if (a < b)
		make_places(&l->place[a], s, a, b, light, bottom);
	return &l->place[first];
}
/* cells of a strip in some lines, all with the same light */
static void draw(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light, int bottom)
{
	const unsigned row = s->row + y - s->y;
	uint16_t *to = dot(y, (int)s->f - 8);

	if (!s->f) {					/* those that begin at a round address, cell by cell */
		cells_t all = bottom ? c : c & s->full;
		const cells_t flat = all & s->flat;
		const uint32_t *plain = p.tall ? made[0] : (const uint32_t *)(const void *)md.vram;
		const job_t j = { to, &md.vram[s->names], s->column, s->wrap, p.names_mask, s->odd,
				  plain + row, made[0] + row, pairs[light][0], rows };

		c &= ~all;
		all &= ~flat;
		if (all)
			painter_cells(&j, (uint32_t)(all >> 32), (uint32_t)all);
		if (flat)
			painter_filled(&j, (uint32_t)(flat >> 32), (uint32_t)flat);
	}
	while (c) {
		const unsigned from = (unsigned)__builtin_clzll(c), n = (unsigned)__builtin_clzll(~(c << from));

		painter_row(to + 8 * from, places_of(s, from, from + n, light, bottom), n, ROWS(row, rows));
		c &= FROM(from + n);
	}
}

/* ---------------------------------------------------------------- the passes */

static inline strip_t *last_of(unsigned k) { return &p.strip[k][p.strips[k]]; }	/* the one behind it */
/* the strips that share lines with these */
#define WITH(o, k, at, line, count) for (strip_t *o = at; o < last_of(k) && o->y < (line) + (count); o++) \
		if (o->y + o->rows > (line))

/* Cells that are bright in one part and in the shadow in the other: the first d dots are bright, or if not left the
 * others. bottom: their holes show the backdrop */
static void draw_split(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned d, cells_t left, int bottom)
{
	const unsigned row = s->row + y - s->y;
	const uint32_t behind = ~0u >> 4 * d, mask = behind >> 16 | behind << 16;

	EACH(n, c) {
		const unsigned e = name_of(s, n), light = left & BIT(n) ? NORMAL : SHADOW;
		const uint32_t *from = rows_of((e & p.names_mask) | s->odd) + row;
		const uint32_t *a = pairs[light][e >> 13 & 3], *b = pairs[light ^ NORMAL ^ SHADOW][e >> 13 & 3];
		uint16_t *to = dot(y, (int)(s->f + 8 * n) - 8);

		if (bottom)
			painter_split(to, from, a, b, d << 8 | rows);
		else {
			static uint32_t some[2][8];
			const place_t place[2] = { { (uintptr_t)some[0] | SPECIAL, (uintptr_t)a },
						   { (uintptr_t)some[1] | SPECIAL, (uintptr_t)b } };

			for (unsigned i = 0; i < rows; i++)
				some[0][i] = from[i] & ~mask, some[1][i] = from[i] & mask;
			painter_row(to, &place[0], 1, rows);
			painter_row(to, &place[1], 1, rows);
		}
	}
}
/* Cells without priority: normal where another plane has priority, else in the shadow (11.6).  o .. end: the strips of
 * that other one, from the first that shares lines with s.  Only cells that lie in its part of the screen from side to
 * side */
static void draw_shaded(const strip_t *s, cells_t c, const strip_t *o, const strip_t *end, int bottom)
{
	const unsigned y = s->y, last = y + s->rows;

	for (; o < end && o->y < last; o++) {
		const unsigned from = o->y > y ? o->y : y, to = o->y + o->rows < last ? o->y + o->rows : last;
		const cells_t its = p.part[o->part] | ~p.groups;
		cells_t here = c & (its >> 1 | BIT(0)), left = o->high, right = left, both;

		if (s->f)
			here &= its;
		if (o->f > s->f)			/* the two of its cells that a cell of s lies on */
			left = left >> 1;
		else if (o->f < s->f)
			right = right << 1;
		both = here & left & right;
		if (both)
			draw(s, both, from, to - from, NORMAL, bottom);
		both = here & ~(left | right);
		if (both)
			draw(s, both, from, to - from, SHADOW, bottom);
		here &= left ^ right;
		if (here)
			draw_split(s, here, from, to - from, (unsigned)(o->f - s->f) & 7, left, bottom);
	}
}

/* at the bottom B, all of it but what is hidden by the others */
static void paint_b(void)
{
	strip_t *a = p.strip[0], *w = p.strip[2];

	for (strip_t *b = p.strip[1]; b < last_of(1); b++) {
		cells_t c = needed(b), all = ~0ull, high = ~0ull;

		if (!c)
			continue;
		while (a < last_of(0) && a->y + a->rows <= b->y)
			a++;
		while (w < last_of(2) && w->y + w->rows <= b->y)
			w++;
		WITH(s, 0, a, b->y, b->rows) {
			const cells_t beside = ~cells_of(s);

			all &= covered(s->full | beside, s->f, b->f);
			high &= covered((s->full & s->high) | beside, s->f, b->f);
		}
		WITH(s, 2, w, b->y, b->rows) {
			const cells_t beside = ~cells_of(s);

			all &= covered(s->full | beside, s->f, b->f);
			high &= covered((s->full & s->high) | beside, s->f, b->f);
		}
		c &= ~(high | (all & ~b->high));
		if (!c)
			continue;
		if (p.shading) {
			if (c & b->high)
				draw(b, c & b->high, b->y, b->rows, NORMAL, 1);
			if (c & ~b->high) {
				draw_shaded(b, c & ~b->high, a, last_of(0), 1);
				draw_shaded(b, c & ~b->high, w, last_of(2), 1);
				/* under the edge of the window */
				if (p.edge && b->f && (c & ~b->high & BIT(p.edge)))
					add_slow(b->y, b->rows, to_groups(BIT(p.edge), b->f));
			}
		} else
			draw(b, c, b->y, b->rows, NORMAL, 1);
		painted(c, b->f, b->y, b->rows);
	}
}

/* a cell of A that reaches under the window: only the dots beside it */
static void draw_edge(const strip_t *s, unsigned n, unsigned left)
{
	static uint32_t dots[8];
	unsigned e = name_of(s, n);
	const uint32_t *from = rows_of((e & p.names_mask) | s->odd);
	uint32_t keep = ~0u << 4 * s->f;		/* the first 8 - f dots, the left one on top */

	if (!left)
		keep = ~keep;
	keep = keep >> 16 | keep << 16;
	for (unsigned i = 0; i < 8; i++)
		dots[i] = from[i] & keep;
	const place_t place = { (uintptr_t)dots | SPECIAL, (uintptr_t)pairs[NORMAL][e >> 13 & 3] };

	painter_row(dot(s->y, (int)(8 * n + s->f) - 8), &place, 1, ROWS(s->row, s->rows));
}

/* A or the window over it.  edge: a cell that is not all there, 0 if there is none */
static void paint_a(unsigned which, unsigned edge, unsigned left)
{
	strip_t *first = p.strip[1];

	for (strip_t *a = p.strip[which]; a < last_of(which); a++) {
		cells_t c = needed(a) & a->some, over = 0, hidden = p.some_high[1] ? ALL : 0, low;

		if (!c)
			continue;
		while (first < last_of(1) && first->y + first->rows <= a->y)
			first++;
		if (p.some_high[1]) WITH(b, 1, first, a->y, a->rows) {
			over |= touching(b->high & b->some, b->f, a->f);
			hidden &= covered(b->high & b->full, b->f, a->f);
		}
		c &= ~(hidden & ~a->high);
		if (edge && a->f && (c & BIT(edge))) {
			c &= ~BIT(edge);
			draw_edge(a, edge, left);
			painted(BIT(edge), a->f, a->y, a->rows);
			/* B in front, or perhaps in the shadow: this is rare */
			if ((over | (p.shading ? ~a->high : 0)) & BIT(edge))
				add_slow(a->y, a->rows, to_groups(BIT(edge), a->f));
		}
		low = c & ~a->high;
		painted(c, a->f, a->y, a->rows);
		if (!(over & low)) {
			if (p.shading) {
				if (c & a->high)
					draw(a, c & a->high, a->y, a->rows, NORMAL, 0);
				if (low)
					draw_shaded(a, low, first, last_of(1), 0);
			} else
				draw(a, c, a->y, a->rows, NORMAL, 0);
			continue;
		}
		if (p.shading)
			draw_shaded(a, low, first, last_of(1), 0);
		else
			draw(a, low, a->y, a->rows, NORMAL, 0);
		WITH(b, 1, first, a->y, a->rows) {
			cells_t again = b->high & b->some & touching(low, a->f, b->f);
			unsigned y = a->y > b->y ? a->y : b->y;
			unsigned end = a->y + a->rows < b->y + b->rows ? a->y + a->rows : b->y + b->rows;

			draw(b, again, y, end - y, NORMAL, 0);
			painted(again, b->f, y, end - y);
			if (p.edge && b->f && (again & BIT(p.edge)))	/* it reaches over the edge of the window */
				add_slow(y, end - y, to_groups(BIT(p.edge), b->f));
		}
		c = needed(a) & a->some & a->high;
		if (edge && a->f && (c & over & BIT(edge)))	/* perhaps it did not have to be painted until now */
			add_slow(a->y, a->rows, to_groups(BIT(edge), a->f));
		if (edge && a->f)
			c &= ~BIT(edge);
		draw(a, c, a->y, a->rows, NORMAL, 0);
		painted(c, a->f, a->y, a->rows);
	}
}

/* ---------------------------------------------------------------- 8 dots of the screen, layer over layer
 *
 * What is too rare or too mixed for whole cells.  A layer has 4 bits for each dot, the left one on top, and 4 more that
 * say how it looks.  Masks have the lowest bit of the 4, or all.
 */
typedef struct {
	const uint16_t *names;		/* a line of the table */
	unsigned column, wrap, f;	/* as in strip_t */
	unsigned row;			/* of the patterns: in interlace mode 2 they have 16 */
	/* and of a plane whose pairs of cells have their own scroll */
	unsigned pairs;			/* do they have? */
	int pair, half;			/* the pair that names and row are of now; 1: x is half a pair more */
	unsigned which, base, down, mask;	/* the table; the line without the scroll; the height - 1 */
} line_t;
typedef struct { uint32_t dots, look; } layer_t;	/* look: 1 and 2 are the palette, 4: without priority */

static inline uint32_t wide(uint32_t mask) { return (mask << 4) - mask; }
/* a row of a pattern as it lies in VRAM */
static inline uint32_t in_order(uint32_t w, unsigned mirrored)
{
	if (!mirrored)
		return w >> 16 | w << 16;
	w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
	return (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
}
/* the same by the name, straight from VRAM: nobody has to know what kind of pattern it is */
static inline uint32_t row_in_order(unsigned e, unsigned row)
{
	const uint16_t *from = &md.vram[p.tall ? (e & 0x3ff) << 5 : (e & 0x7ff) << 4];

	if (e & 0x1000)
		row = (p.tall ? 15 : 7) - row;
	return in_order(*(const uint32_t *)(const void *)&from[2 * row], e & 0x800);
}
static inline uint32_t look_of(unsigned e) { return (e >> 13 ^ 4) * EACH_DOT; }

static void turn_to(line_t *l, int pair)
{
	const unsigned v = (l->down + scroll_y(l->which, pair)) & l->mask;

	l->pair = pair;
	l->names = &md.vram[l->base + ((v >> (3 + p.tall)) * (l->wrap + 1) & 0xfff)];
	l->row = v & (p.tall ? 15 : 7);
}
/* plane A (0) or B (1) in a line */
static void line_of(line_t *l, unsigned which, unsigned y)
{
	const unsigned x = scroll_of[y] >> (which ? 16 : 0) & 0xffff;

	l->wrap = sizes[md.vdp.reg[16] & 3] - 1u;
	l->column = (0u - 1 - (x >> 3)) & l->wrap;
	l->f = x & 7;
	l->half = x >> 3 & 1;
	l->pairs = md.vdp.reg[11] & 4;
	l->which = which;
	l->base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;
	l->down = p.tall ? 2 * y + p.field : y;
	l->mask = ((unsigned)sizes[md.vdp.reg[16] >> 4 & 3] << (3 + p.tall)) - 1;
	turn_to(l, 0);
}
static void window_line(line_t *l, unsigned y)
{
	l->names = &md.vram[((md.vdp.reg[3] & (p.h40 ? 0x3cu : 0x3eu)) << 9) + (y >> 3) * (p.h40 ? 64 : 32)];
	l->row = p.tall ? 2 * (y & 7) + p.field : y & 7;
	l->wrap = p.h40 ? 63 : 31;
	l->column = l->wrap;
	l->f = 0;
	l->pairs = 0;
}
/* n groups of a plane or the window from g on: each is from the cells g and g + 1 */
static void layers_of(layer_t *to, line_t *l, unsigned g, unsigned n)
{
	const unsigned f = 4 * l->f, mask = p.tall ? 0x3ff : 0x7ff, size = p.tall ? 6 : 5, last = p.tall ? 15 : 7;
	const unsigned column = l->column, wrap = l->wrap;
	uint32_t dots = 0, look = 0;			/* what of the cell before reaches into the next group */

	for (unsigned c = f ? g : g + 1, end; c <= g + n; c = end) {
		const int pair = ((int)c - 1 - l->half) >> 1;		/* see paint_columns() */
		const uint8_t *rows, *upside;
		const uint16_t *names;

		end = g + n + 1;
		if (l->pairs) {
			if (pair != l->pair)
				turn_to(l, pair);
			if ((unsigned)(2 * pair + 3 + l->half) < end)
				end = (unsigned)(2 * pair + 3 + l->half);
		}
		rows = (const uint8_t *)md.vram + 4 * l->row;
		upside = (const uint8_t *)md.vram + 4 * (last - l->row);
		names = l->names;
		for (unsigned k = c; k < end; k++) {
			const unsigned e = names[(column + k) & wrap];
			const uint8_t *from = (e & 0x1000 ? upside : rows) + ((e & mask) << size);
			const uint32_t w = in_order(*(const uint32_t *)(const void *)from, e & 0x800), its = look_of(e);

			if (k > g) {
				to->dots = dots | w >> f;
				to->look = look | its >> f;
				to++;
			}
			dots = w << 1 << (31 - f);
			look = its << 1 << (31 - f);
		}
	}
}
/* What A or the window and B give for a group.  The look is then that of what is seen, but 4 is the shadow, and sprites
 * without priority are not seen where high says so */
static inline layer_t ground_of(layer_t a, layer_t b, uint32_t *high)
{
	const uint32_t b_high = set_dots(b.dots) & ~(b.look >> 2);
	const uint32_t a_wins = set_dots(a.dots) & (~(a.look >> 2) | ~b_high), m = wide(a_wins);

	*high = b_high | (a_wins & ~(a.look >> 2));
	return (layer_t){ b.dots ^ ((b.dots ^ a.dots) & m), ((b.look ^ ((b.look ^ a.look) & m)) & 3 * EACH_DOT) |
							    (p.shading ? a.look & b.look & 4 * EACH_DOT : 0) };
}
/* and with sprites */
static inline void put_sprites(layer_t *to, uint32_t high, uint32_t dots, uint32_t look)
{
	uint32_t wins = set_dots(dots) & ~(look >> 2 & high), l = to->look, m;

	if (p.shading) {
		const uint32_t from_14 = dots >> 3 & dots >> 2 & dots >> 1 & wins, is_14 = from_14 & ~dots;
		const uint32_t works = from_14 & look & look >> 1;
		const uint32_t lights = works & is_14;

		l |= (lights & ~(l >> 2)) << 3;		/* what was not in the shadow is brighter */
		l = (l & ~(lights << 2)) | (works & ~is_14) << 2;
		wins &= ~works;
		l &= ~((wins & (~(look >> 2) | is_14)) << 2);
	}
	m = wide(wins);
	to->dots ^= (to->dots ^ dots) & m;
	to->look = l ^ ((l ^ look) & m & 3 * EACH_DOT);
}

/* what of a cell of a sprite is in one group, if nothing is there yet */
static inline void put_dots(layer_t *to, uint32_t w, uint32_t look)
{
	uint32_t m = ~0u;

	if (to->dots)
		m = wide(set_dots(w) & ~set_dots(to->dots));
	to->dots |= w & m;
	to->look ^= (to->look ^ look) & m;
}
/* The sprites of a line.  to: a place for each group, and one more at each side */
static void sprites_of_line(layer_t *to, unsigned y, cells_t groups)
{
	const unsigned cut = cut_of(y), most = cut >> 3, size = p.tall ? 6 : 5;
	static uint16_t near[ITEMS];			/* the sprites that count in some of 8 lines */
	static unsigned n;

	if (p.near != y >> 3) {
		cells_t g = 0;

		p.near = (uint8_t)(y >> 3);
		for (unsigned i = y & ~7u; i <= (y | 7); i++)
			g |= p.slow[i];
		n = 0;
		for (unsigned k = 0; k < p.items; k++)
			if ((items[k].groups & g) && items[k].y <= (y | 7) && items[k].end > (y & ~7u))
				near[n++] = (uint16_t)k;
	}
	for (unsigned i = 0; i < n && near[i] <= most; i++) {
		const item_t *t = &items[near[i]];
		const unsigned w = near[i] == most ? cut & 7 : t->w, right = 4 * (t->x & 7), e = t->entry;
		unsigned row, at, step;			/* its patterns lie in VRAM column behind column */

		if (y < t->y || y >= t->end || !(t->groups & groups))
			continue;
		row = (unsigned)((int)y - t->top);
		if (p.tall)
			row = 2 * row + t->odd;
		step = (unsigned)t->h << size;
		if (e & 0x1000)
			row = step / 4 - 1 - row;
		at = ((e & (p.tall ? 0x3ff : 0x7ff)) << size) + 4 * row;
		if (e & 0x800)
			at += (t->w - 1u) * step, step = 0u - step;
		for (unsigned c = 0, g = (unsigned)(t->x >> 3) + 1; c < w; c++, g++, at += step) {
			const uint8_t *from = (const uint8_t *)md.vram + (at & 0xffff);
			uint32_t v;

			if (!(groups >> (59 - (t->x >> 3)) & ((right ? 24 : 16) >> c)))
				continue;
			v = in_order(*(const uint32_t *)(const void *)from, e & 0x800);
			if (!v)
				continue;
			put_dots(&to[g], v >> right, look_of(e));
			if (right)
				put_dots(&to[g + 1], v << (32 - right), look_of(e));
		}
	}
}
static void slow(unsigned y, cells_t groups)
{
	const unsigned with_sprites = (p.line[y] & 0x3fc00) != (NO_SPRITES(0, p.h40 ? 20 : 16) & 0x3fc00);
	const unsigned across = md.vdp.reg[17], down = md.vdp.reg[18], edge = (across & 31) * 2;
	const unsigned window = down & 0x80 ? y >= (down & 31) * 8 : y < (down & 31) * 8;	/* from side to side */
	const unsigned from = window || !(across & 0x80) ? 0 : edge, to = window || across & 0x80 ? 40 : edge;
	static line_t a, b, w;			/* not on the stack: they are large */
	static layer_t of_a[40], of_b[40], sprites[42];

	if (with_sprites) {
		memset(sprites, 0, sizeof(sprites));
		sprites_of_line(sprites, y, groups);
	}
	line_of(&a, 0, y);
	line_of(&b, 1, y);
	window_line(&w, y);
	while (groups) {				/* those that lie beside each other */
		const unsigned first = (unsigned)__builtin_clzll(groups);
		const unsigned end = first + (unsigned)__builtin_clzll(~(groups << first));
		uint16_t *d = dot(y, 8 * (int)first);

		groups &= FROM(end);
		layers_of(of_b, &b, first, end - first);
		for (unsigned g = first, next; g < end; g = next) {	/* A and the window, which has one part */
			next = g < from ? from : g < to ? to : end;
			if (next > end)
				next = end;
			layers_of(&of_a[g - first], g >= from && g < to ? &w : &a, g, next - g);
		}
		for (unsigned g = first; g < end; g++, d += 8) {
			uint32_t high, even, odd;
			layer_t all = ground_of(of_a[g - first], of_b[g - first], &high);

			if (with_sprites && sprites[g + 1].dots)
				put_sprites(&all, high, sprites[g + 1].dots, sprites[g + 1].look);
			even = (all.look & 0xf0f0f0f0) | (all.dots >> 4 & 0x0f0f0f0f);
			odd = (all.look << 4 & 0xf0f0f0f0) | (all.dots & 0x0f0f0f0f);
			d[0] = colours[even >> 24], d[1] = colours[odd >> 24];
			d[2] = colours[even >> 16 & 255], d[3] = colours[odd >> 16 & 255];
			d[4] = colours[even >> 8 & 255], d[5] = colours[odd >> 8 & 255];
			d[6] = colours[even & 255], d[7] = colours[odd & 255];
		}
	}
}

/* ---------------------------------------------------------------- sprites */

/* 8 dots of a plane or the window in some lines: they are from two cells.  Add 4 bytes for each line of the picture */
typedef struct {
	const uint8_t *left, *right;	/* the patterns */
	uint32_t look;
	unsigned f, end;		/* the right one goes f / 4 dots to the right; the first line that is another */
} two_cells_t;

static void cells_at(two_cells_t *to, unsigned which, unsigned y, unsigned g)
{
	const strip_t *s = p.last[which];

	while (s->y > y)
		s--;
	while (s->y + s->rows <= y)
		s++;
	p.last[which] = s;
	const unsigned e = name_of(s, g + 1);

	to->end = s->y + s->rows;
	to->f = 4 * s->f;
	to->right = (const uint8_t *)(rows_of((e & p.names_mask) | s->odd) + s->row - s->y);
	to->left = to->right;
	to->look = look_of(e);
	if (s->f) {
		const unsigned before = name_of(s, g);

		to->left = (const uint8_t *)(rows_of((before & p.names_mask) | s->odd) + s->row - s->y);
		to->look = to->look >> to->f | look_of(before) << (32 - to->f);
	}
}
static inline uint32_t dots_at(const uint8_t *left, const uint8_t *right, unsigned f, unsigned at)
{
	const uint32_t l = *(const uint32_t *)(const void *)(left + at);
	const uint32_t r = *(const uint32_t *)(const void *)(right + at);

	return (l >> 16 | l << 16) << 1 << (31 - f) | (r >> 16 | r << 16) >> f;
}
/* A sprite with shading in the group g, where it or what is below it is mixed.  lines: a bit for each one from y on;
 * left, right: the patterns of its two cells there, from line y on; f: as above */
static __attribute__((noinline)) void put_column(unsigned g, unsigned y, unsigned lines, const uint32_t *left,
						 const uint32_t *right, unsigned f, uint32_t look)
{
	const unsigned end = (md.vdp.reg[18] & 31) * 8, across = md.vdp.reg[17], down = md.vdp.reg[18] >> 7;
	const unsigned beside = across & 0x80 ? g >= (across & 31) * 2 : g < (across & 31) * 2;
	const uint8_t *l = (const uint8_t *)(left - y), *r = (const uint8_t *)(right - y);
	const uint32_t may_work = look & look >> 1 & EACH_DOT;	/* it has palette 3 */
	uint16_t *to = dot(y, 8 * (int)g);
	two_cells_t a, b;

	a.end = b.end = 0;
	for (; lines; lines >>= 1, y++, to += WIDE) {
		uint32_t s, set, ad, bd, wins, dots, in, m, from_14, works, even, odd;

		if (!(lines & 1))
			continue;
		s = dots_at(l, r, f, 4 * y);
		if (!s)
			continue;
		if (y >= a.end)
			cells_at(&a, beside || (y >= end) == down ? 2 : 0, y, g);
		if (y >= b.end)
			cells_at(&b, 1, y, g);
		ad = dots_at(a.left, a.right, a.f, 4 * y);
		bd = dots_at(b.left, b.right, b.f, 4 * y);
		m = wide(set_dots(ad) & (~(a.look >> 2) | ~(set_dots(bd) & ~(b.look >> 2))));	/* where A is seen */
		dots = bd ^ ((bd ^ ad) & m);
		in = ((b.look ^ ((b.look ^ a.look) & m)) & 3 * EACH_DOT) | (a.look & b.look & 4 * EACH_DOT);
		/* the sprite, as in put_sprites().  Cells that hide it will be painted once more: see find_under() */
		set = wins = set_dots(s);
		from_14 = s >> 3 & s >> 2 & s >> 1 & set;
		works = from_14 & may_work;
		if (works) {
			m = works & ~s;
			in |= (m & ~(in >> 2)) << 3;
			in = (in & ~(m << 2)) | (works & s) << 2;
			wins ^= works;
		}
		in &= ~((wins & (~(look >> 2) | (from_14 & ~s))) << 2);
		m = wide(wins);
		dots ^= (dots ^ s) & m;
		in ^= (in ^ look) & m & 3 * EACH_DOT;
		if (set == EACH_DOT && !((in ^ in << 4) >> 4) && !(in & 8)) {	/* all eight look alike */
			const uint32_t *two = pairs[in >> 2 & 1][in & 3];
			uint32_t *d = (uint32_t *)(void *)to;

			d[0] = two[dots >> 24], d[1] = two[dots >> 16 & 255];
			d[2] = two[dots >> 8 & 255], d[3] = two[dots & 255];
			continue;
		}
		even = (in & 0xf0f0f0f0) | (dots >> 4 & 0x0f0f0f0f);
		odd = (in << 4 & 0xf0f0f0f0) | (dots & 0x0f0f0f0f);
		set <<= 3;
#define PUT(n, of) if ((int32_t)(set << 4 * (n)) < 0) \
			to[n] = colours[of >> (24 - (n) / 2 * 8) & 255]
		PUT(0, even);
		PUT(1, odd);
		PUT(2, even);
		PUT(3, odd);
		PUT(4, even);
		PUT(5, odd);
		PUT(6, even);
		PUT(7, odd);
#undef PUT
	}
}
/* cells of a sprite, some of them empty: from is 0 */
static void put_places(uint16_t *to, const place_t *place, unsigned w, unsigned rows)
{
	for (unsigned c = 0, n; c < w; c = n) {
		n = c + 1;
		if (!place[c].from)
			continue;
		while (n < w && place[n].from)
			n++;
		painter_row(to + 8 * c, &place[c], n - c, rows);
	}
}
/* Up to 8 lines of a sprite that show the same row of cells, with shading: colours 14 and 15 of palette 3 are no
 * colours but make what is below them bright or dark (11.6) */
static void draw_shaded_row(const item_t *t, unsigned y, unsigned rows, unsigned w)
{
	const unsigned pal = t->entry >> 13 & 3, row = (unsigned)((int)y - t->top) & 7;
	const unsigned shift = (unsigned)(59 - (t->x >> 3));	/* brings the 5 groups that it can reach to the end */
	const unsigned seen = (unsigned)(p.groups >> shift) & 31;	/* those of them that are on the screen */
	const int width = p.h40 ? 320 : 256;
	const uint32_t *from[4];
	uint8_t dark[8];		/* for each line: a bit for each cell in the shadow, 16 is the left one */
	unsigned some = 0;			/* the same: it is not empty */
	unsigned rest = 0;			/* a bit for each line that needs put_column() */

	for (unsigned c = 0; c < w; c++) {
		const int x = t->x + 8 * (int)c;
		const unsigned id = item_id(t, c, y);
		const unsigned k = x > -8 && x < width ? kind_of(id) & ~(unsigned)IN_USE : FILLED;

		from[c] = 0;
		if (k == FILLED)
			continue;
		from[c] = rows_of(id) + row;
		some |= 16 >> c;
		if (pal == 3 && (k & FILLED ? (k & 15) >= 14 : k & HAS_14))
			for (unsigned i = 0; i < rows; i++)
				if (from[c][i] & from[c][i] << 1 & from[c][i] << 2 & 0x88888888)
					rest |= 1u << i;
	}
	for (unsigned i = 0; i < rows; i++) {
		unsigned not_bright, not_dark;

		dark[i] = 0;
		if (t->entry & 0x8000)
			continue;
		not_bright = ~(unsigned)(p.bright[y + i] >> shift) & seen;
		not_dark = ~(unsigned)(p.dark[y + i] >> shift) & seen;
		if (t->x & 7)			/* a cell lies in two of them */
			not_bright |= not_bright << 1, not_dark |= not_dark << 1;
		dark[i] = (uint8_t)(not_bright & some);
		if (dark[i] & not_dark)
			rest |= 1u << i;
	}
	for (unsigned i = 0, n; i < rows; i = n) {
		place_t place[4];

		n = i + 1;
		if (rest >> i & 1)
			continue;
		while (n < rows && !(rest >> n & 1) && dark[n] == dark[i])
			n++;
		for (unsigned c = 0; c < w; c++) {
			place[c].from = from[c] ? (uintptr_t)from[c] | SPECIAL : 0;
			place[c].two = (uintptr_t)pairs[dark[i] & 16 >> c ? SPRITE_SHADOW : NORMAL][pal];
		}
		put_places(dot(y + i, t->x), place, w, ROWS(i, n - i));
	}
	if (!rest)
		return;
	for (unsigned c = 0; c <= w; c++) {
		static const uint32_t nothing[8];
		const uint32_t *left = c && from[c - 1] ? from[c - 1] : nothing;
		const uint32_t *right = c < w && from[c] ? from[c] : nothing;
		const unsigned g = (unsigned)((t->x >> 3) + (int)c);

		if (left != right && (c < w || (t->x & 7)) && g < 40 && (p.groups & BIT(g)))
			put_column(g, y, rest, left, right, 4 * (t->x & 7), look_of(t->entry));
	}
}
/* The groups where sprites work on what is below them are left to slow(), before that is painted in vain.  Else
 * put_column() does them, for which each strip is a new beginning */
static void working_items(unsigned y, unsigned end)
{
	for (const item_t *t = items; t < &items[p.items]; t++) {
		const unsigned last = t->end < end ? t->end : end;

		if ((t->entry & 0x6000) != 0x6000)
			continue;
		for (unsigned i = t->y > y ? t->y : y, next; i < last; i = next) {		/* by 8 lines */
			const unsigned row = (unsigned)((int)i - t->top) & 7;

			next = i + 8 - row < last ? i + 8 - row : last;
			for (unsigned c = 0; c < t->w; c++) {
				const unsigned id = item_id(t, c, i), k = kind_of(id);
				const uint32_t *from = rows_of(id) + row;
				const cells_t g = two_groups(t->x + 8 * (int)c);

				if (!(k & FILLED ? (k & 15) >= 14 : k & HAS_14))
					continue;
				add_slow(i, 0, 0);
				p.many_slow = 1;
				for (unsigned l = i; l < next; l++, from++)
					if (*from & *from << 1 & *from << 2 & 0x88888888)
						p.slow[l] |= g;
			}
		}
	}
}
/* some lines of a sprite, w cells of it */
static void draw_item(const item_t *t, unsigned y, unsigned end, unsigned w)
{
	const uint32_t *two = pairs[NORMAL][t->entry >> 13 & 3];
	const int width = p.h40 ? 320 : 256;

	for (unsigned rows; y < end; y += rows) {
		const unsigned row = (unsigned)((int)y - t->top) & 7;
		place_t place[4];

		rows = 8 - row;
		if (rows > end - y)
			rows = end - y;
		if (p.shading) {
			draw_shaded_row(t, y, rows, w);
			continue;
		}
		for (unsigned c = 0; c < w; c++) {
			const int x = t->x + 8 * (int)c;
			const unsigned id = item_id(t, c, y);
			const unsigned k = x > -8 && x < width ? kind_of(id) & ~(unsigned)IN_USE : FILLED;

			place[c].two = (uintptr_t)two;
			place[c].from = k == FILLED ? 0 : WITHOUT(rows_of(id)) | (k & (FILLED | FULL) ? 0 : SPECIAL);
		}
		put_places(dot(y, t->x), place, w, ROWS(row, rows));
	}
}
static void paint_items(unsigned y, unsigned end, unsigned under)
{
	for (unsigned k = p.items; k--; ) {
		const item_t *t = &items[k];
		unsigned from = t->y > y ? t->y : y, to = t->end < end ? t->end : end, n;
		cells_t g;

		if (from >= to || p.under[k] != under)
			continue;
		g = t->groups;
		for (; from < to; from = n) {
			unsigned w = t->w;

			n = to;
			if (p.any_cut) {
				const unsigned cut = p.cut[from], most = cut >> 3;

				w = k < most ? w : k == most ? cut & 7 : 0;
				for (n = from + 1; n < to && p.cut[n] == cut; n++)
					;
			}
			if (!w)
				continue;
			if (!p.whole) {
				unsigned last = n;

				while (from < n && !(p.need[from] & g))
					from++;
				while (from < last && !(p.need[last - 1] & g))
					last--;
				if (from == last)
					continue;
				add(p.need, from, last - from, g);
				draw_item(t, from, last, w);
			} else
				draw_item(t, from, n, w);
		}
	}
}
/* Sprites without priority under cells with it.  Those cells are painted again.  Gives back if there are any */
static int find_under(unsigned y, unsigned end)
{
	unsigned some = 0;

	if (!(p.some_high[0] | p.some_high[1] | p.some_high[2]) || !p.items) {
		memset(p.under, 0, p.items);
		return 0;
	}
	memset(p.high, p.columns == ALL_PAIRS ? 0xff : 0, sizeof(p.high));	/* there are no strips to look at */
	memset(p.touched, 0, sizeof(p.touched));
	for (unsigned j = 0; j < 3; j++)
		if (p.some_high[j])
			for (const strip_t *s = p.strip[j]; s < last_of(j); s++) {
				const cells_t g = to_groups(s->some & s->high, s->f);

				p.high[s->y >> 3] |= g;
				p.high[(s->y + s->rows - 1u) >> 3] |= g;
			}
	for (unsigned k = 0; k < p.items; k++) {
		const item_t *t = &items[k];
		const unsigned from = t->y > y ? t->y : y, to = t->end < end ? t->end : end;
		cells_t near = 0;

		p.under[k] = 0;
		if (from >= to)
			continue;
		if (t->entry & 0x8000) {	/* priority behind one without: the first counts (10.10) */
			for (unsigned i = from >> 3; i <= (to - 1) >> 3; i++)
				near |= p.touched[i];
			for (unsigned i = 0; (near & t->groups) && i < k; i++) {
				const item_t *o = &items[i];

				if (p.under[i] && boxes_meet(t, o)) {
					const unsigned a = from > o->y ? from : o->y, b = to < o->end ? to : o->end;

					if (a < b)
						add_slow(a, b - a, t->groups & o->groups);
				}
			}
			continue;
		}
		for (unsigned i = from >> 3; i <= (to - 1) >> 3; i++)	/* behind one of them it is one, too */
			near |= p.high[i] | p.touched[i];
		if (near & t->groups) {
			p.under[k] = 1;
			some = 1;
			for (unsigned i = from >> 3; i <= (to - 1) >> 3; i++)
				p.touched[i] |= t->groups;
		}
	}
	return (int)some;
}
static void paint_sprites(unsigned y, unsigned end)
{
	if (find_under(y, end)) {
		paint_items(y, end, 1);
		for (unsigned j = 1; j < 4; j++) {		/* B, A, window */
			if (!p.some_high[j % 3])
				continue;
			memcpy(p.next, p.touched, sizeof(p.next));
			for (const strip_t *s = p.strip[j % 3]; s < last_of(j % 3); s++) {
				const unsigned first = s->y >> 3, last = (s->y + s->rows - 1u) >> 3;
				cells_t c = of_groups(p.touched[first] | p.touched[last], s->f) & s->some & s->high, g;

				if (c)
					c &= needed(s);
				if (p.edge && s->f && (c & BIT(p.edge))) {	/* it reaches over the window's edge */
					add_slow(s->y, s->rows, to_groups(BIT(p.edge), s->f));
					if (j == 3)
						c &= ~BIT(p.edge);
				}
				if (!c)
					continue;
				draw(s, c, s->y, s->rows, NORMAL, 0);
				painted(c, s->f, s->y, s->rows);
				g = to_groups(c, s->f);
				p.next[first] |= g;
				p.next[last] |= g;
			}
			memcpy(p.touched, p.next, sizeof(p.next));
		}
	}
	paint_items(y, end, 0);
}

/* ---------------------------------------------------------------- pairs of cells with their own vertical scroll */

/* do they differ in what is seen? */
static unsigned columns(void)
{
	const int most = p.h40 ? 20 : 16;

	if (!(md.vdp.reg[11] & 4))
		return 0;
	for (int n = 1; n < most; n++)
		if (scroll_y(0, n) != scroll_y(0, 0) || scroll_y(1, n) != scroll_y(1, 0))
			return ALL_PAIRS;
	if (scroll_y(0, -1) == scroll_y(0, 0) && scroll_y(1, -1) == scroll_y(1, 0))
		return 0;
	return LEFT_PAIR;
}
/* Only the pair that looks in at the left is another: slow() paints it, that are up to two groups in a line */
static void left_pair(unsigned y, unsigned end)
{
	for (; y < end; y++) {
		const unsigned a = scroll_of[y] & 15, b = scroll_of[y] >> 16 & 15, most = a > b ? a : b;
		const cells_t g = most > 8 ? BIT(0) | BIT(1) : most ? BIT(0) : 0;

		if (!g)
			continue;
		for (unsigned which = 0; p.looking && which < 2; which++) {	/* early(): what it will need */
			line_t l;

			line_of(&l, which, y);
			turn_to(&l, -1);
			for (unsigned c = 0; c < 2; c++) {
				const uint16_t *name = &l.names[(l.column + c) & l.wrap];
				const unsigned k = (unsigned)(name - md.vram) >> 4;

				need_part(k, y);
				p.named[k >> 5] |= 1u << (k & 31);
				need_pattern(*name, y);
			}
		}
		if (p.looking)
			continue;
		if (p.news | p.any_other_colour)
			p.need[y] |= g;
		add_slow(y, 1, g);
	}
}
/* Those of plane A (0) or B (1) in some lines, as far as they lie in the dots left <= x < right: all cells, those
 * without priority or those with it.  What changes in these lines is left to slow().  Or no cells: then it only says
 * what is needed, for early().  Pair n lies at 16 * n + (x & 15) (8.7).  Gives back if there are cells with priority */
enum { ALL_CELLS, LOW_CELLS, HIGH_CELLS, NO_CELLS };
static unsigned paint_columns(unsigned which, unsigned y, unsigned end, int left, int right, unsigned these)
{
	const unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;
	const unsigned w = sizes[md.vdp.reg[16] & 3], h = sizes[md.vdp.reg[16] >> 4 & 3], shift = which ? 16 : 0;
	const int most = p.h40 ? 20 : 16;
	static uint8_t same[LINES_MOST];	/* so many lines from this one on have the same scroll, up to 8 */
	unsigned high = 0;

	same[end - 1] = 1;
	for (unsigned i = end - 1; i-- > y; )
		same[i] = (scroll_of[i] ^ scroll_of[i + 1]) >> shift & 0xffff ? 1 :
			  same[i + 1] < 8 ? same[i + 1] + 1 : 8;
	for (int n = -1; n < most; n++) {
		const unsigned scroll = scroll_y(which, n);

		for (unsigned i = y, rows; i < end; i += rows) {
			const unsigned x = scroll_of[i] >> shift & 0xffff;
			const unsigned v = ((p.tall ? 2 * i + p.field : i) + scroll) & ((h << (3 + p.tall)) - 1);
			const unsigned row = p.tall ? v >> 1 & 7 : v & 7, odd = p.tall && (v & 1) ? 0x400 : 0;
			const uint16_t *name = &md.vram[base + ((v >> (3 + p.tall)) * w & 0xfff)];
			const int at = 16 * n + (int)(x & 15);
			place_t place[2];

			rows = 8 - row < same[i] ? 8 - row : same[i];
			name += 2 * ((unsigned)n - (x >> 4)) & (w - 1);
			for (int c = 0; c < 2; c++) {
				const int from = at + 8 * c;
				const unsigned e = name[c], id = (e & p.names_mask) | odd;
				const uint32_t *two = pairs[NORMAL][e >> 13 & 3];
				unsigned k;

				place[c].from = 0;
				if (from <= left - 8 || from >= right)
					continue;
				if (p.waiting) {
					const unsigned l = (unsigned)(&name[c] - md.vram) >> 4;
					unsigned first = wait_of(e);

					if (these == NO_CELLS) {
						need_part(l, i);
						p.named[l >> 5] |= 1u << (l & 31);
						need_pattern(e, i);
						continue;
					}
					if (p.wait[l] < first)
						first = p.wait[l];
					if (first < i)
						first = i;
					if (first < i + rows)
						add_slow(first, i + rows - first, two_groups(from));
				}
				k = kind_of(id) & ~(unsigned)IN_USE;
				if (k == FILLED && these != ALL_CELLS)
					continue;
				if (e & 0x8000) {
					high |= k != FILLED;
					if (these == LOW_CELLS)
						continue;
				} else if (these == HIGH_CELLS)
					continue;
				if (k & FILLED) {
					place[c].from = ONE_COLOUR;
					place[c].two = two[(k & 15) * 0x11];
				} else {
					place[c].from = WITHOUT(rows_of(id)) |
							(k & FULL || these == ALL_CELLS ? 0 : SPECIAL);
					place[c].two = (uintptr_t)two;
				}
				/* it reaches over the edge of the window */
				if ((from < left && left) || (from > right - 8 && right < 16 * most))
					add_slow(i, rows, two_groups(from));
			}
			put_places(dot(i, at), place, 2, ROWS(row, rows));
		}
	}
	return high;
}
/* all of these lines, from the bottom to the top */
static void paint_all_pairs(unsigned y, unsigned end)
{
	const int width = p.h40 ? 320 : 256;

	p.some_high[1] = (uint8_t)paint_columns(1, y, end, 0, width, ALL_CELLS);
	if (p.a_from < p.a_to)
		p.some_high[0] = (uint8_t)paint_columns(0, p.a_from, p.a_to, p.a_left, p.a_right, LOW_CELLS);
	for (const strip_t *s = p.strip[2]; s < last_of(2); s++)
		draw(s, s->some & ~s->high, s->y, s->rows, NORMAL, 0);
	if (find_under(y, end))
		paint_items(y, end, 1);
	if (p.some_high[1])
		paint_columns(1, y, end, 0, width, HIGH_CELLS);
	if (p.some_high[0])
		paint_columns(0, p.a_from, p.a_to, p.a_left, p.a_right, HIGH_CELLS);
	for (const strip_t *s = p.strip[2]; s < last_of(2); s++)
		draw(s, s->some & s->high, s->y, s->rows, NORMAL, 0);
	paint_items(y, end, 0);
}

/* ---------------------------------------------------------------- what is as it was in the last picture */

/* the pattern i of a sprite: which 32 bytes of VRAM */
static inline unsigned pattern_of(const item_t *t, unsigned i)
{
	return (((t->entry & (t->tall ? 0x3ffu : 0x7ffu)) << t->tall) + i) & 0x7ff;
}
static int item_is_new(const item_t *t)
{
	if (t->uses & p.news)
		for (unsigned i = 0, n = (unsigned)(t->w * t->h) << t->tall; i < n; i++)
			if (is_new(pattern_of(t, i)))
				return 1;
	return 0;
}
static inline int same_words(const void *a, const void *b, unsigned n)
{
	const uint32_t __attribute__((may_alias)) *x = a, *y = b;

	while (n && *x == *y)
		x++, y++, n--;
	return !n;
}
/* where sprites come, go or change: that is what has to be painted in lines that are else as they were */
static void compare_items(unsigned to)
{
	const unsigned n = p.items, old = p.shown_count;

	memset(p.need, 0, to * sizeof(*p.need));
	for (unsigned k = 0; k < n || k < old; k++) {
		item_t *t = &items[k], *o = &shown_items[k];

		if (k < n && k < old && same_words(t, o, sizeof(*t) / 4) && !item_is_new(t))
			continue;
		if (k < old && o->y < to)
			add(p.need, o->y, (o->end < to ? o->end : to) - o->y, o->groups);
		if (k < n && t->y < to)
			add(p.need, t->y, (t->end < to ? t->end : to) - t->y, t->groups);
	}
	if (p.any_cut || p.shown_any_cut) {	/* a list ends at another place: all sprites from there on */
		static uint16_t from[LINES_MOST];
		unsigned any = 0;

		for (unsigned y = 0; y < to; y++) {
			const unsigned now = cut_of(y), before = p.shown_any_cut ? p.shown_cut[y] : 0xffff;

			from[y] = ITEMS;
			if (now != before)
				from[y] = (uint16_t)((now < before ? now : before) >> 3), any = 1;
		}
		for (unsigned k = 0; any && k < 2; k++) {
			const item_t *t = k ? shown_items : items;

			for (unsigned i = 0; i < (k ? old : n); i++, t++)
				for (unsigned y = t->y; y < t->end && y < to; y++)
					if (i >= from[y])
						p.need[y] |= t->groups;
		}
	}
}
/* the bits of the registers that count for the picture */
static const uint8_t counts[24] = {
	0x24, 0x40, 0x38, 0x3e, 0x07, 0x7f, 0, 0x3f, 0, 0, 0, 0x04, 0x0f, 0, 0, 0, 0x33, 0x9f, 0x9f
};

/* what differs: a bit for each palette that has another colour, or ALL_OTHER */
enum { ALL_OTHER = 16 };
static unsigned other_state(const state_t *a, const state_t *b)
{
	const unsigned back = a->reg[STATE_BACK] & 0x3f;
	unsigned other = 0;

	if (!same_words(a->reg, b->reg, 3) || a->cram[back] != b->cram[back] ||
	    ((a->reg[STATE_COLUMNS] & 4) && !same_words(a->vsram, b->vsram, 32)))
		return ALL_OTHER;
	for (unsigned k = 0; k < 4; k++)
		if (!same_words(&a->cram[16 * k], &b->cram[16 * k], 8))
			other |= 1u << k;
	return other;
}
/* p.need for these lines, from what is known before their cells are looked at */
static void begin_need(unsigned y, unsigned end)
{
	static const uint8_t kept[] = { 0, 1, 2, 3, 4, 7, 12, 16, 17, 18, 11 };
	state_t *now = &p.state[!p.shown_state][p.states];
	uint32_t all[LINES_MOST / 32 + 1];	/* a bit for each line that has to be painted from side to side */
	unsigned i = 0;

	p.any_other_colour = 0;
	if (p.states == STATES) {		/* no more are kept: the next picture does not know what comes now */
		p.whole = 1;
		return;
	}
	now->y = (uint16_t)y;
	for (unsigned k = 0; k < sizeof(kept); k++)
		now->reg[k] = md.vdp.reg[kept[k]] & counts[kept[k]];
	now->reg[STATE_FIELD] = p.tall ? p.field : 0;
	memcpy(now->cram, md.vdp.cram, sizeof(now->cram));
	if (md.vdp.reg[11] & 4)
		memcpy(now->vsram, md.vdp.vsram, sizeof(now->vsram));
	if (p.states && !other_state(now - 1, now))
		now--;
	else
		p.states++;
	memcpy(all, painter_due.moved, sizeof(all));
	for (unsigned from = y, n; from < end; from = n) {	/* the lines from <= y < n had one state */
		const state_t *old = &p.state[p.shown_state][i];
		unsigned other = ALL_OTHER;

		n = end;
		if (from < p.shown_to) {
			while (old->end <= from)
				old++, i++;
			if (n > old->end)
				n = old->end;
			other = other_state(now, old);
			if (!other)
				continue;
		}
		if (other & ALL_OTHER) {
			mark(all, from, n);
			continue;
		}
		if (!p.any_other_colour)
			memset(p.other_colour, 0, sizeof(p.other_colour));
		p.any_other_colour = 1;
		memset(&p.other_colour[from], (int)other, n - from);
	}
	p.whole = !some_stay(all, y, end);
	if (!p.whole)
		for (unsigned k = y; k < end; k++)
			if (all[k >> 5] >> (k & 31) & 1)
				p.need[k] = ALL;
	if (!p.whole && p.any_other_colour)
		for (const item_t *t = items; t < &items[p.items]; t++)
			for (unsigned k = t->y > y ? t->y : y; k < t->end && k < end; k++)
				if (p.other_colour[k] >> (t->entry >> 13 & 3) & 1)
					p.need[k] |= t->groups;
}

/* ---------------------------------------------------------------- the picture */

static void fill(unsigned y, unsigned end, unsigned x, unsigned to, uint16_t c)
{
	const uint32_t two = c * 0x10001u;

	for (; y < end; y++) {
		if (!p.whole && !p.need[y])
			continue;
		for (unsigned i = x; i < to; i += 2)
			memcpy(dot(y, (int)i), &two, 4);
	}
}

static void plane(unsigned which, unsigned y, unsigned end, unsigned part)
{
	if (p.looking)
		need_rows(which, y, end);
	else
		strips(which, y, end, part);
}
/* the strips of some lines, or what they need: early() */
static void planes(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;
	const int width = p.h40 ? 320 : 256;
	int edge = (r[17] & 31) * 16;
	unsigned from, to;
	cells_t beside, under;

	if (p.columns != ALL_PAIRS)
		plane(1, y, end, ALL_PARTS);
	/* the lines that the window has for itself (9.4), and beside it */
	from = (r[18] & 31) * 8u;
	from = from < y ? y : from > end ? end : from;
	if (edge > width)
		edge = width;
	beside = r[17] & 0x80 ? FROM(edge / 8) & p.groups : p.groups & ~FROM(edge / 8);	/* the window's part */
	under = p.groups & ~beside;
	p.part[BESIDE_WINDOW] = under, p.part[WINDOW_PART] = beside;
	p.edge = under && beside ? (uint8_t)(edge / 8) : 0;
	p.edge_left = r[17] >> 7;			/* A is at the left */
	if (r[18] & 0x80)
		to = from, from = y;
	else {
		to = end;
		plane(2, y, from, ALL_PARTS);
	}
	if (p.columns == ALL_PAIRS) {
		p.a_from = (uint8_t)from, p.a_to = (uint8_t)(under ? to : from);
		p.a_left = (uint16_t)(p.edge_left || !beside ? 0 : edge);
		p.a_right = (uint16_t)(p.edge_left ? edge : width);
		if (p.looking) {
			paint_columns(1, y, end, 0, width, NO_CELLS);
			if (p.a_from < p.a_to)
				paint_columns(0, p.a_from, p.a_to, p.a_left, p.a_right, NO_CELLS);
		}
	} else if (under)
		plane(0, from, to, BESIDE_WINDOW);
	if (beside)
		plane(2, from, to, WINDOW_PART);
	if (r[18] & 0x80)
		plane(2, to, end, ALL_PARTS);
}
/* The same for sprites: early() asks from which line on it needs each of their patterns.  Else those that change before
 * their last line are left to slow() */
static void changing_items(unsigned y, unsigned end)
{
	for (const item_t *t = items; t < &items[p.items]; t++) {
		const unsigned to = t->end < end ? t->end : end;

		if (!(t->uses & p.waiting))
			continue;
		for (unsigned i = t->y > y ? t->y : y, next; i < to; i = next) {	/* by 8 lines */
			next = i + 8 - ((unsigned)((int)i - t->top) & 7);
			if (next > to)
				next = to;
			for (unsigned c = 0; c < t->w; c++) {
				const unsigned id = item_id(t, c, i);
				unsigned at;

				if (p.looking) {
					need_pattern(id, i);
					continue;
				}
				at = wait_of(id);
				if (at < i)
					at = i;
				if (at < next)
					add_slow(at, next - at, two_groups(t->x + 8 * (int)c));
			}
		}
	}
}

/* so many words behind a change, and the other way round.  part: the 32 bytes of VRAM that changed() was told of the
 * last time.  Gives back the same for the next one */
static unsigned swap(const change_t *c, unsigned part)
{
	const unsigned i = c->what & 0xff;
	uint16_t *v = &p.word[c->at], *to;

	if (c->what >= REG && c->what < CRAM) {
		for (unsigned k = i; k < i + c->n; k++, v++) {
			const uint8_t was = md.vdp.reg[k];

			md.vdp.reg[k] = (uint8_t)*v;
			*v = was;
		}
		p.old_colours = ~0u;
		return part;
	}
	to = c->what < REG ? &md.vram[c->what] : c->what < VSRAM ? &md.vdp.cram[i] : &md.vdp.vsram[i];
	for (unsigned n = c->n; n; n--, v++, to++) {
		const uint16_t was = *to;

		*to = *v;
		*v = was;
	}
	if (c->what < REG) {
		if (part != c->what >> 4u && !p.last_lines)
			changed(c->what >> 4);
		return c->what >> 4;
	}
	if (c->what < VSRAM)
		old_palette(i);
	return part;
}
/* Words of VRAM that change between these lines change now, if no line before needs what was there.  Those are nearly
 * all: most games write what they show in another picture, or further below.  The others are left to slow(), which
 * comes last and goes line by line: it finds each as it was then.  So nobody has to stop for VRAM */
static __attribute__((noinline)) void early(unsigned y, unsigned end)
{
	change_t *const first = &p.change[p.gone], *last = first, *c;
	unsigned part = ~0u;

	for (; last < &p.change[p.changes] && last->line < end; last++)
		if (last->what < REG) {
			p.need_from[last->what >> 4] = NEVER;
			p.waiting |= 1u << (last->what >> 10);
		}
	if (!p.waiting)
		return;
	memset(p.named, 0, sizeof(p.named));
	memset(p.moves, 0, sizeof(p.moves));
	p.looking = 1;
	if (p.columns == LEFT_PAIR)
		left_pair(y, end);
	planes(y, end);
	changing_items(y, end);
	p.looking = 0;
	for (c = first; c < last; c++) {	/* names that are new need their patterns from then on */
		const unsigned k = c->what >> 4;

		if (c->what < REG && p.need_from[k] != NEVER && p.named[k >> 5] >> (k & 31) & 1)
			for (unsigned i = 0; i < c->n; i++)
				need_pattern(p.word[c->at + i], p.need_from[k] > c->line ? p.need_from[k] : c->line);
	}
	p.waiting = 0;
	for (c = first; c < last; c++) {
		const unsigned k = c->what >> 4;

		if (c->what >= REG)
			continue;
		if (c->line <= p.need_from[k]) {
			part = swap(c, part);
			p.wait[k] = c->next;
			c->early = 1;
		} else
			p.waiting |= 1u << (k >> 6);
	}
	p.turn++;
}
/* the strips of some lines, and what has to be painted in them */
static void prepare(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;

	p.strips[0] = p.strips[1] = p.strips[2] = 0;
	p.some_high[0] = p.some_high[1] = p.some_high[2] = 0;
	p.edge = 0;
	p.any_slow = p.many_slow = 0;
	p.near = NEVER;
	p.shading = 0;
	p.waiting = 0;
	if (p.empty)
		return;
	if (r[12] & 8) {
		p.shading = 1;
		for (unsigned i = y; p.items && i < end; i++)
			p.bright[i] = 0, p.dark[i] = ALL;
	}
	p.groups = p.part[ALL_PARTS] = p.h40 ? ~FROM(40) : ~FROM(32);
	p.cells = p.h40 ? ~FROM(41) : ~FROM(33);
	p.names_mask = p.tall ? 0x1bff : 0x1fff;
	if (p.columns == ALL_PAIRS && p.shading) {	/* nobody has asked for a quick way yet */
		add_slow(y, end - y, ALL);
		return;
	}
	for (unsigned k = 0; k < 3; k++)
		p.last[k] = p.strip[k];
	if (p.gone < p.changes && p.change[p.gone].line < end)
		early(y, end);
	checked();
	if (p.columns == LEFT_PAIR)
		left_pair(y, end);
	planes(y, end);
	if (p.waiting)
		changing_items(y, end);
	for (unsigned k = 0; k < 3 && p.shading && p.items; k++)
		shade(p.strip[k], p.strips[k]);
	if (p.shading && p.strips[0] + p.strips[1] > end - y)	/* nearly all lines have a scroll of their own */
		working_items(y, end);
}

/* forward in time: the changes that come before or at line y, but for those that are there already */
static void go_on(unsigned y)
{
	unsigned part = ~0u;

	if (p.gone == p.changes || p.change[p.gone].line > y)
		return;
	for (; p.gone < p.changes && p.change[p.gone].line <= y; p.gone++) {
		const change_t *c = &p.change[p.gone];

		if (c->early)
			continue;
		part = swap(c, part);
		if (c->what < REG)
			p.wait[c->what >> 4] = c->next;
	}
	p.turn++;
}
/* lines in which nothing changes but the scroll, and VRAM */
static __attribute__((noinline)) void segment(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;
	const unsigned width = r[12] & 1 ? 320 : 256;
	static cells_t sure[LINES_MOST];		/* what is left to slow(), and nobody else has to paint it */
	cells_t some = p.whole;
	unsigned taken = p.any_slow;			/* something is */

	for (unsigned i = y; i < end && !some; i++)
		some = p.need[i];
	if (!some)
		return;
	if (p.shading)
		for (unsigned light = SHADOW; light < LIGHTS; light++)
			set_colours(light);
	set_colours(NORMAL);
	if (p.empty) {
		fill(y, end, 0, p.width, colours[0]);
		return;
	}
	forget_lists();
	if (p.whole && !p.many_slow)
		taken = 0;
	for (unsigned i = y; i < end && taken; i++) {
		const cells_t n = p.whole ? ALL : p.need[i];

		sure[i] = n & p.slow[i];
		p.need[i] = n & ~p.slow[i];
	}
	if (taken)
		p.whole = 0;
	if (p.columns != ALL_PAIRS) {
		paint_b();
		paint_a(0, p.edge, p.edge_left);
		paint_a(2, 0, 0);
		paint_sprites(y, end);
	} else if (!p.shading)
		paint_all_pairs(y, end);
	if (p.any_slow)
		for (unsigned i = y; i < end; i++) {
			cells_t g;

			if (taken)
				p.need[i] |= sure[i];
			g = p.slow[i] & p.groups & (p.whole ? ALL : p.need[i]);
			if (g) {
				go_on(i);
				slow(i, g);
			}
		}
	if (r[0] & 0x20)						/* 11.9 */
		fill(y, end, 0, 8, colours[0]);
	if (width < p.width)
		fill(y, end, width, p.width, colours[0]);
}

/* the words of VRAM behind a change are others than those before it.  Games often write again what is there */
static inline int differs(const change_t *c)
{
	const uint16_t *a = &md.vram[c->what], *b = &p.word[c->at];
	unsigned n = c->n;

	while (n && *a == *b)
		a++, b++, n--;
	return n != 0;
}
/* back to the first line that waits, and what is found out on the way: when something changes */
static void go_back(void)
{
	down_t *d = DOWN.first;
	unsigned part = ~0u, below = TO;		/* the lines from there on have their vertical scroll */

	memset(p.break_at, 0, sizeof(p.break_at));
	for (unsigned i = p.changes; i--; ) {
		change_t *c = &p.change[i];
		const unsigned k = c->what >> 4, y = c->line;

		if (c->what >= REG) {
			if ((c->what & ~1u) == VSRAM && y < below) {
				d->scroll = both_down();
				(--d)->end = below = y;
			}
			if (y < TO && (c->what < VSRAM || (md.vdp.reg[11] & 4)))
				p.break_at[y] = p.breaks |= 2;
			part = swap(c, part);
			continue;
		}
		if (!differs(c)) {
			c->what = NOTHING, c->n = 0;
			continue;
		}
		part = swap(c, part);
		p.breaks |= 1;
		if (y >= TO) {				/* it does not count for these lines */
			c->next = NEVER;
			continue;
		}
		if (p.wait[k] != y) {
			p.wait_after[k] = p.wait[k];
			p.wait[k] = (uint8_t)y;
		}
		c->next = p.wait_after[k];
	}
	DOWN.first = d;
	p.gone = 0;
}
/* lines whose vertical scroll is another than in the last picture, as if it were the horizontal one */
static void compare_down(unsigned to)
{
	const down_t *now = DOWN.first, *old = downs[p.shown_state].first;

	for (unsigned y = 0, end; y < to; y = end) {
		end = now->end < old->end ? now->end : old->end;
		if (now->scroll != old->scroll)
			mark(painter_due.moved, y, end < to ? end : to);
		now += now->end == end, old += old->end == end;
	}
}

/* all noted lines are painted */
static void nothing_waits(void)
{
	FROM_LINE = p.sprites_to = p.dark_to = p.same_from = TO;
	p.changes = p.gone = p.words = p.items = p.last_items = p.any_cut = 0;
	p.any_line = p.goes_on = p.unseen = 0;
}
/* all noted lines */
static void paint(void)
{
	const unsigned from = FROM_LINE, to = TO;
	unsigned y = from;

	if (from == to)
		return;
	painter_flags();
	if (md_blind) {
		if (p.width != md_width) {		/* vdp.c made the lines above black at the right */
			p.width = md_width;
			p.shown_to = 0;
		}
		nothing_waits();
		return;
	}
	take_written();
	p.breaks = 0;
	DOWN.first = &DOWN.room[LINES_MOST];
	DOWN.first->end = ~0u;
	if (p.changes) {
		go_back();
		p.turn++;
		take_written();				/* interlace may have been another */
	}
	if (from || p.width != p.shown_width)
		p.shown_to = 0;
	p.shown_width = p.width;
	DOWN.first->scroll = both_down();
	p.down = DOWN.first;
	if (p.shown_to)
		compare_down(to);
	if (p.shown_to && some_stay(painter_due.moved, 0, to))
		compare_items(to);
	p.states = 0;
	while (y < to) {
		unsigned end = to;

		go_on(y);
		if (p.breaks & 2) {
			take_written();				/* interlace may be another */
			for (end = y + 1; end < to && !p.break_at[end]; end++)
				;
		}
		if ((md.vdp.reg[12] & 1) && p.width == 256) {	/* vdp.c made the lines above black at the right */
			for (unsigned k = from; k < y; k++)
				memset(dot(k, 256), 0, 64 * sizeof(uint16_t));
			p.width = 320;
			p.shown_to = 0;
		}
		begin_need(y, end);
		p.h40 = md.vdp.reg[12] & 1;
		p.empty = (uint8_t)nothing_seen();
		if (p.empty && p.any_other_colour && (md.vdp.reg[1] & 0x40))
			p.whole = 1;			/* nobody looks which cells had it */
		p.columns = p.empty ? 0 : (uint8_t)columns();
		while (p.down->end <= y)
			p.down++;
		if (p.columns == ALL_PAIRS) {			/* all is painted */
			for (; !(p.whole | p.news | p.any_other_colour) && y < end && !p.need[y]; y++)
				;
			p.whole = 1;
			if (y == end) {
				p.state[!p.shown_state][p.states - 1].end = (uint16_t)end;
				continue;
			}
		}
		prepare(y, end);
		p.last_lines = end == to;
		p.state[!p.shown_state][p.states - 1].end = (uint16_t)end;
		segment(y, end);
		y = end;
	}
	go_on(NEVER);
	p.last_lines = 0;
	/* for the next one */
	p.shown_to = from || p.width != p.shown_width || p.states == STATES ? 0 : (uint16_t)to;
	if (p.shown_to) {
		p.shown_state = !p.shown_state;
		p.shown_count = p.items;
		p.shown_any_cut = p.any_cut;
		shown_items = items;
		items = item_room[items == item_room[0]];
		memset(painter_due.moved, 0, sizeof(painter_due.moved));
		if (p.any_cut)
			memcpy(p.shown_cut, p.cut, sizeof(p.cut));
	}
	p.picture++;
	p.turn++;
	if (p.news)
		memset(p.new_part, 0, sizeof(p.new_part));
	if (p.news_planes) {
		memset(p.other, 0, sizeof(p.other));
		p.planes_turn = p.valid_turn;
	}
	p.news = p.news_planes = 0;
	if (p.breaks & 1) {			/* what was another at the top is new for it */
		painter_due.any_written = 1;
		for (unsigned i = 0; i < p.changes; i++)
			if (p.change[i].what < REG)
				painter_due.written[p.change[i].what >> 9] |= 1u << (p.change[i].what >> 4 & 31);
	}
	nothing_waits();
}

/* ---------------------------------------------------------------- what vdp.c says */

/* the line y, but not the one behind the last one */
void painter_begin(unsigned y)
{
	paint();
	TO = (uint16_t)y;
	nothing_waits();
	p.first = painter_due.flags_to = (uint16_t)y;
	p.masked = y ? md.vdp.masked : 0;
	p.field = md.vdp.field;
	p.width = md_width;
	p.ahead = LINES_MOST;
}

/* n words from this one on are about to change: no more than up to the next one whose number is a multiple of 16 */
static void note(unsigned what, const uint16_t *was, unsigned n)
{
	const uint32_t here = (uint32_t)TO << 16 | what;
	unsigned to = p.words;

	if (p.goes_on == here)
		p.change[p.changes - 1].n = (uint8_t)(p.change[p.changes - 1].n + n);
	else if (p.changes < CHANGES && to <= WORDS - 16)
		p.change[p.changes++] = (change_t){ (uint8_t)TO, NEVER, (uint8_t)n, 0, (uint16_t)what, (uint16_t)to };
	else {
		paint();
		return;
	}
	p.goes_on = (what + n) & 15 ? here + n : 0;
	while (n--)
		p.word[to++] = *was++;
	p.words = (uint16_t)to;
}
/* before something changes that decides about the sprites of the lines to come: we have looked too far ahead */
static void before_sprites(void)
{
	static uint16_t is_now[81];		/* the new numbers of those that the last look at the list found */
	unsigned n = p.last_items;

	p.ahead = 4;
	if (p.items > ITEMS - 80)		/* no room for another look at the list */
		paint();
	if (p.sprites_to <= TO)
		return;
	for (unsigned k = n; k < p.items; k++) {
		is_now[k - p.last_items] = (uint16_t)n;
		if (items[k].y >= TO)
			continue;
		items[n] = items[k];
		if (items[n].end > TO)
			items[n].end = (uint8_t)TO;
		n++;
	}
	is_now[p.items - p.last_items] = (uint16_t)n;
	p.items = (uint16_t)n;
	for (unsigned y = p.scan_from; p.any_cut && y < TO; y++)
		if (p.cut[y] != 0xffff && p.cut[y] >> 3 > p.last_items)
			p.cut[y] = (uint16_t)(is_now[(p.cut[y] >> 3) - p.last_items] << 3 | (p.cut[y] & 7));
	p.sprites_to = TO;
}

/* how far the noted lines show nothing of VRAM */
static void look_for_dark(void)
{
	if (p.unseen || nothing_seen()) {
		p.unseen = 1;
		p.dark_to = TO;
	} else
		p.same_from = NEVER;
}
/* All of these ask first if lines wait */
void painter_register(unsigned r, uint8_t value)
{
	const unsigned other = (value ^ md.vdp.reg[r]) & counts[r];
	const uint16_t was = md.vdp.reg[r];

	if (!other)
		return;
	if (FROM_LINE != TO) {
		painter_flags();
		if (r == 5 || (r == 1 && (other & 0x40)) || (r == 12 && (other & 7)))
			before_sprites();
	}
	if (FROM_LINE != TO) {
		if (p.dark_to >= p.same_from)
			look_for_dark();
		p.unseen = 0;
		note(REG | r, &was, 1);
	}
	p.old_colours = ~0u;
}
void painter_colour(unsigned i, uint16_t value)
{
	if (value == md.vdp.cram[i])
		return;
	old_palette(i);
	if (FROM_LINE == TO)
		return;
	if (md.vdp.reg[1] & 0x40) {
		p.same_from = TO;
		p.unseen = 0;
	}
	note(CRAM | i, &md.vdp.cram[i], 1);
}
void painter_vscroll(unsigned i, uint16_t value)
{
	if (FROM_LINE != TO && value != md.vdp.vsram[i])
		note(VSRAM | i, &md.vdp.vsram[i], 1);
}
void painter_vram_waits(unsigned at, unsigned n)
{
	const unsigned h40 = md.vdp.reg[12] & 1, table = (md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8;
	const unsigned line = (unsigned)TO << 16;

	if (p.dark_to == TO && !(md.vdp.reg[1] & 0x40))
		return;
	if (p.goes_on == (line | at) && n == 1) {	/* most often, if the 68000 writes */
		p.change[p.changes - 1].n++;
		p.word[p.words++] = md.vram[at];
		p.goes_on = (at + 1) & 15 ? p.goes_on + 1 : 0;
		return;
	}
	painter_flags();
	if (at + n > 0x8000 || (at < table + (h40 ? 80 * 4 : 64 * 4) && at + n > table))
		before_sprites();
	if (p.dark_to >= p.same_from)
		look_for_dark();
	if (p.dark_to == TO || md_blind)
		return;
	for (unsigned part; n && FROM_LINE != TO; at += part, n -= part) {
		part = 16 - (at & 15);
		if (part > n)
			part = n;
		note(at & 0x7fff, &md.vram[at & 0x7fff], part);
	}
}
void painter_finish(void)
{
	paint();
	if (p.first != TO)
		md.vdp.masked = (uint8_t)masked_after(TO - 1u);
}
void painter_loaded(void)
{
	TO = 0xffff;					/* no line is noted */
	nothing_waits();
	p.first = painter_due.flags_to = TO;
	p.all_changed = 1;
	memset(p.wait, NEVER, sizeof(p.wait));
	memset(colours_from, 0, sizeof(colours_from));
	p.old_colours = ~0u;
}
