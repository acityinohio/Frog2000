/* SPDX-License-Identifier: MIT
 *
 * painter4.c: the picture of the Master System and the Game Gear in one go, in place of picture4.c, which is the
 * yardstick: both show the same dots and find the same about the sprites.  What a dot shows, and why, is in picture4.c
 * and facts/sms.md; the numbers in brackets are facts of that sheet.
 *
 * When.  picture4_line() only notes that a line is due, with its horizontal scroll.  vdp4.c says what changes before it
 * does, and only if it becomes another: then the lines that wait are painted first.  Most games change nothing while
 * the picture is on its way, or only scroll, and it is painted as a whole when it is over.  Colours that change are
 * written down with their line, too, as some games change one on each line.
 *
 * Patterns.  A pattern has 4 bytes for each row, one for each bit of the colour.  made[] has them turned into 4 bits
 * for each dot, the left one lowest, and once more mirrored: that is as much memory as before, and a row is one word.
 * It is made when somebody wants it, and forgotten when VRAM changes.  pairs[] has two dots of the screen for each byte
 * of it.
 *
 * Background.  Up to 8 lines that show the same row of cells at the same place are a strip.  Cells that are alike and
 * beside each other are a run.  The list of runs is made once for a strip; then painter4_cells() goes line by line, as
 * stores are quickest one behind the other.  The 8 columns at the right that may stand still (7.9) are strips of
 * their own.
 *
 * Sprites.  scan() goes through the list once for all lines: which rows of each one are seen (not more than 8 or 4 on a
 * line), and which lines have too many.  meetings() finds those that touch, when somebody wants to know it of a line.
 * Only if the boxes of two meet their dots are looked at.
 * What it found is kept until the list, or a pattern of those that meet, changes.  They are painted over the background
 * from the last to the first.  Where a cell with priority (7.1) is under one it goes dot by dot.
 *
 * What the sprites do to each other, md.vdp.flags, hit and over, somebody may ask for at any time: painter4_flags().
 *
 * What was shown last is not painted again.  For each strip kept[] says what it showed: the same row of cells at the
 * same place, in colours that are still the same, is on the screen already.  Then only those of its cells are painted
 * that lay under a sprite in the last picture, or whose pattern has changed since.  The sprites are painted each time.
 * Strips of less than LEAST lines are painted as a whole: to look costs more there than it saves.
 *
 * The inner loops are in painter4_mips.S for the console, and here in C for other computers.
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "md.h"

#define VRAM ((const uint8_t *)md.vram)
#define scroll_of painter4_due.scroll
#define FROM_LINE painter4_due.from		/* the lines from <= y < to are noted, and not painted */
#define TO painter4_due.to
#define part painter4_due.part

enum { WIDE = sizeof(*md_picture) / 2 };
enum { TEXT = 0x10, MULTICOLOUR = 0x08, GRAPHICS2 = 0x02 };	/* M1, M2 in register 1, M3 in register 0 */
enum { TURNED = 0x200, UPSIDE_DOWN = 0x400, OTHER_PALETTE = 0x800, HIGH = 0x1000 };	/* bits of a name (7.1) */
enum { BORDER = 16, LEAST = 4 };
#ifndef TURNS
#define TURNS 0xf0000000u		/* then last.turn begins anew, after days at the least.  The test does not wait */
#endif

typedef struct {
	const uint32_t *pattern;	/* its rows; upside down: the address has 28 more */
	const uint32_t *two;		/* one half of pairs[] */
	uint32_t bytes;			/* of the screen in a line: 16 for each cell */
} run_t;

/* a sprite on the lines y <= line < end */
typedef struct {
	uint32_t rows;			/* a bit for each of these lines on which it is seen, the first one lowest */
	int16_t x;
	uint16_t at;			/* mode 4: its pattern; else the address of its first row */
	uint8_t y, end;
	uint8_t row;			/* of the sprite, on line y: not 0 if it comes in from above */
	uint8_t colour;			/* old modes */
} item_t;

struct painter4_due painter4_due;
static uint32_t made[1024][8] __attribute__((aligned(32)));	/* bit 9 of a name mirrors */
static uint32_t pairs[2][256] __attribute__((aligned(1024)));
static uint16_t colours[32];			/* of the screen */
static uint16_t old_colours[16];
static uint16_t shown[32];			/* md.vdp.cram as it was when line FROM_LINE came */
static uint32_t new_colours;			/* a bit for each that is another than in colours[] and pairs[] */
static struct { uint8_t y, i; uint16_t value; } later[256];	/* colours that change in front of line y, which waits */
static unsigned laters;
static uint32_t spread[256];			/* the 8 bits of a byte, 4 bits apart, bit 7 lowest */
static uint32_t high[LINES_MOST];		/* a bit for each column with a cell with priority, 0 lowest */

static struct {
	uint8_t valid;				/* it is as the list is now */
	uint8_t lines;
	uint8_t any;				/* flags[] says something */
	uint8_t w, h;				/* of a sprite, in dots */
	uint8_t zoom;
	uint8_t n;
	uint8_t marks;				/* there are parts with SEEN */
	uint8_t met, met_to;			/* flags[] has those that touch for the lines met <= y < met_to */
	item_t item[2 * 64];			/* one that leaves at the bottom can come in at the top, too */
	uint8_t count[LINES_MOST];
	uint8_t flags[LINES_MOST];		/* for md.vdp.flags */
} sprites;

/* those of sprites.item that are seen on 8 lines, for who paints only few lines at a time */
static struct {
	uint8_t group, n;			/* lines 8 * group and up; 255: of none */
	item_t item[2 * 64];
} at_hand;

/* a strip that is on the screen */
typedef struct {
	uint32_t key;			/* which cells, where, and how: back4() */
	uint32_t turn;			/* when it was painted, or found to be still there.  Bit 0: in both palettes */
	uint32_t high;			/* as in high[] */
	uint32_t uses;			/* a bit for each 16 patterns that are in it, or more of them */
} strip_t;
static strip_t kept[2][LINES_MOST];	/* by its first line; [1]: of the columns at the right that stand still */
static struct {
	uint32_t turn;			/* goes up by 2 with each picture, and when a colour becomes another */
	uint32_t first;			/* the one with which this picture began */
	uint32_t good[2];		/* strips from this turn on are still there; [1]: those in both palettes */
	uint32_t news[16];		/* a bit for each 32 bytes of VRAM: changed since the oldest strip was painted */
	uint32_t later[16];		/* changed in the middle of this picture: that counts for the next one, too */
	uint32_t any_news, any_later;	/* a bit for each 16 of theirs: not all are 0 */
	uint32_t under[2][LINES_MOST / 8];	/* a bit for each 8 by 8 dots with a sprite: this picture, and the last */
	uint16_t to;			/* the line behind those that were painted last */
	uint8_t now;			/* which of under[] is this picture's */
	uint8_t ready;			/* news[] is right for the lines that are painted now */
	uint8_t looks;			/* and these, which have the same colours, are compared and noted */
} last;

static inline uint16_t *dot(unsigned y, int x) { return md_shown.before + 8 + (int)(y * WIDE) + x; }

/* ---------------------------------------------------------------- the inner loops */

#ifdef PAINTER_ASM
/* rows: how many, and 256 times the first one */
void painter4_cells(uint16_t *to, const run_t *run, const run_t *end, unsigned rows);
void painter4_sprite(uint16_t *to, const uint32_t *row, const uint32_t *two, unsigned rows);
#else
/* beside each other at to and in the lines below: these cells */
static void painter4_cells(uint16_t *to, const run_t *run, const run_t *end, unsigned rows)
{
	for (unsigned r = rows >> 8, last = r + (rows & 255); r < last; r++, to += WIDE) {
		uint8_t *at = (uint8_t *)to;

		for (const run_t *c = run; c < end; c++) {
			const uint32_t row = *(const uint32_t *)((uintptr_t)c->pattern ^ 4 * r);
			uint32_t eight[4];

			for (unsigned k = 0; k < 4; k++)
				eight[k] = c->two[row >> 8 * k & 255];
			for (unsigned n = 0; n < c->bytes; n += 16, at += 16)
				memcpy(at, eight, 16);
		}
	}
}
/* so many rows of a sprite; colour 0 is a hole */
static void painter4_sprite(uint16_t *to, const uint32_t *row, const uint32_t *two, unsigned rows)
{
	for (; rows--; row++, to += WIDE)
		for (unsigned n = 0; n < 8; n++)
			if (*row >> 4 * n & 15)
				to[n] = (uint16_t)two[*row >> 4 * n & 15];
}
#endif

/* the first n dots of a line */
static void fill(unsigned y, unsigned n, unsigned colour)
{
	uint16_t *to = dot(y, 0);

	colour |= colour << 16;
	for (; n >= 2; n -= 2, to += 2)
		*(uint32_t *)(void *)to = colour;
	if (n)
		*to = (uint16_t)colour;
}

/* ---------------------------------------------------------------- colours and patterns */

static void take_colour(unsigned i)
{
	const unsigned c = shown[i], n = i & 15;
	uint16_t *two = (uint16_t *)pairs[i >> 4], v;

	if (cart.machine == GAME_GEAR)
		v = (uint16_t)(md_rgb[0][c & 15] + md_rgb[1][c >> 4 & 15] + md_rgb[2][c >> 8 & 15]);
	else
		v = (uint16_t)(md_rgb[0][(c & 3) * 5] + md_rgb[1][(c >> 2 & 3) * 5] + md_rgb[2][(c >> 4 & 3) * 5]);
	colours[i] = v;
	for (unsigned k = 0; k < 16; k++) {
		two[2 * (k << 4 | n)] = v;
		two[2 * (n << 4 | k) + 1] = v;
	}
}
/* what is on the screen is not good any more: all, or only what has colours of the sprites */
static void other_colours(int all)
{
	last.turn += 2;
	last.good[1] = last.turn;
	if (all)
		last.good[0] = last.turn;
}
static __attribute__((noinline)) void take_colours(void)
{
	other_colours((new_colours & (0xffff | 1u << (BORDER | (md.vdp.reg[7] & 15)))) != 0);
	for (unsigned i = 0; new_colours; i++, new_colours >>= 1)
		if (new_colours & 1)
			take_colour(i);
}

static __attribute__((noinline)) void make(unsigned id)
{
	const uint8_t *from = VRAM + (id & 511) * 32;
	uint32_t *to = made[id];

	for (unsigned i = 0; i < 8; i++, from += 4) {
		uint32_t w = spread[from[0]] | spread[from[1]] << 1 | spread[from[2]] << 2 | spread[from[3]] << 3;

		if (id & TURNED) {
			w = w >> 16 | w << 16;
			w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
			w = (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
		}
		to[i] = w;
	}
	part[id & 511] |= id & TURNED ? MADE_TURNED : MADE;
}
static inline const uint32_t *rows_of(unsigned id)
{
	if (!(part[id & 511] & (id & TURNED ? MADE_TURNED : MADE)))
		make(id);
	return made[id];
}

/* ---------------------------------------------------------------- sprites: who is on which line */

/* what was found counts no more */
static __attribute__((noinline)) void forget(void)
{
	sprites.valid = 0;
	if (!sprites.marks)
		return;
	sprites.marks = 0;
	for (unsigned i = 0; i < 512; i += 4)
		*(uint32_t *)(void *)(part + i) &= ~(SEEN * 0x01010101u);
}

/* entry i of the list: the lines from <= y < end of it, and row is its row on the first of them */
static inline void add(unsigned i, int x, unsigned at, unsigned colour, unsigned from, unsigned end, unsigned row,
		       unsigned limit)
{
	item_t *t = &sprites.item[sprites.n];
	uint32_t bit = 1, rows = 0;

	for (unsigned y = from; y < end; y++, bit <<= 1) {
		if (sprites.count[y] < limit) {
			sprites.count[y]++;
			rows |= bit;
		} else if (!sprites.flags[y]) {		/* the first one that is not seen */
			sprites.flags[y] = (uint8_t)(0x40 | i);
			sprites.any = 1;
		}
	}
	if (!rows)
		return;
	t->rows = rows;
	t->x = (int16_t)x;
	t->at = (uint16_t)at;
	t->y = (uint8_t)from;
	t->end = (uint8_t)end;
	t->row = (uint8_t)row;
	t->colour = (uint8_t)colour;
	sprites.n++;
}
/* it begins on line top, 255 is followed by 0 (8.3, 8.5) */
static inline void place(unsigned i, int x, unsigned at, unsigned colour, unsigned top, unsigned limit)
{
	const unsigned lines = sprites.lines, end = top + sprites.h;

	if (top < lines)
		add(i, x, at, colour, top, end < lines ? end : lines, 0, limit);
	if (end > 256)
		add(i, x, at, colour, 0, end - 256, 256 - top, limit);
}

/* the dots of a row of a sprite, the left one on top */
static uint32_t dots_of(const item_t *t, unsigned row)
{
	uint32_t m, wide = 0;

	row >>= sprites.zoom;
	if (md.vdp.reg[0] & 4) {
		const uint8_t *p = VRAM + t->at * 32 + 4 * row;

		m = (uint32_t)(p[0] | p[1] | p[2] | p[3]) << 24;
	} else {				/* the right half lies 16 bytes on (9.8) */
		const uint8_t *p = VRAM + t->at + row;

		m = (uint32_t)p[0] << 24;
		if (md.vdp.reg[1] & 2)
			m |= (uint32_t)p[16] << 16;
	}
	if (!sprites.zoom)
		return m;
	for (unsigned n = 0; n < 16; n++)
		if (m >> (31 - n) & 1)
			wide |= 3u << (30 - 2 * n);
	return wide;
}
/* the boxes of these two meet: on which of the lines from <= y < end do their dots? */
static __attribute__((noinline)) void touch(const item_t *a, const item_t *b, unsigned from, unsigned end)
{
	uint32_t inside = ~0u;

	from = a->y > from ? a->y : from;
	from = b->y > from ? b->y : from;
	end = a->end < end ? a->end : end;
	end = b->end < end ? b->end : end;

	if (a->x > b->x) {
		const item_t *c = a;

		a = b;
		b = c;
	}
	if (md.vdp.reg[0] & 4) {		/* only dots in the picture count (8.12); the old modes take all (9.10) */
		if (b->x < 0)
			inside >>= -b->x;
		if (b->x > 256 - 32)
			inside &= ~0u << (b->x - (256 - 32));
	}
	for (unsigned y = from; y < end; y++)
		if (!(sprites.flags[y] & 0x20) && a->rows >> (y - a->y) & b->rows >> (y - b->y) & 1 &&
		    dots_of(a, y - a->y + a->row) << (b->x - a->x) & dots_of(b, y - b->y + b->row) & inside) {
			sprites.flags[y] |= 0x20;
			sprites.any = 1;
		}
	for (unsigned k = 0; k < 2; k++, a = b) {
		const unsigned first = md.vdp.reg[0] & 4 ? a->at : a->at >> 5;

		part[first] |= SEEN;
		part[(first + 1) & 511] |= SEEN;	/* 16 rows, or the right half */
	}
}
/* Which ones touch on the lines from <= y < end?  Some games write the list while the picture is on its way, and then
 * only few lines count before it is another.  Most sprites do not come near another one: that is found out with 8 by 8
 * dots at a time.  from < end, or nothing new is asked */
static __attribute__((noinline)) void meetings(unsigned from, unsigned end)
{
	uint32_t there[LINES_MOST / 8];
	const int w = sprites.w;

	if (from >= sprites.met && from <= sprites.met_to) {
		const unsigned more = sprites.met_to + 2u * (sprites.met_to - sprites.met);

		from = sprites.met_to;		/* the others are known */
		if (from >= end)
			return;
		if (end < more)			/* who asks again and again: more and more in advance */
			end = more < sprites.lines ? more : sprites.lines;
	} else {
		sprites.met = (uint8_t)from;
	}
	sprites.met_to = (uint8_t)end;
	for (unsigned i = from >> 3; i <= (end - 1) >> 3; i++)
		there[i] = 0;
	for (const item_t *t = sprites.item, *last = t + sprites.n; t < last; t++) {
		const unsigned left = (unsigned)(t->x + 40) >> 3, right = (unsigned)(t->x + 39 + w) >> 3;	/* 0 to 41 */
		const uint32_t groups = (right < 32 ? ~(~0u << 1 << right) : ~0u) & (left < 32 ? ~0u << left : 0u);
		const uint32_t all = left < 32 ? groups : 1u << 31;
		const unsigned first = t->y > from ? t->y : from, behind = t->end < end ? t->end : end;
		unsigned near = 0;

		if (first >= behind)
			continue;
		for (unsigned i = first >> 3; i <= (behind - 1) >> 3; i++) {
			near |= there[i] & all;
			there[i] |= all;
		}
		if (!near)
			continue;
		for (const item_t *o = sprites.item; o < t; o++)
			if (o->x < t->x + w && t->x < o->x + w && o->y < behind && first < o->end)
				touch(o, t, from, end);
	}
}

static __attribute__((noinline)) void scan(void)
{
	const uint8_t *reg = md.vdp.reg, *s;

	forget();
	sprites.valid = 1;
	at_hand.group = 255;
	sprites.lines = md.vdp.lines;
	sprites.any = sprites.n = sprites.met = sprites.met_to = 0;
	sprites.zoom = reg[1] & 1;
	sprites.w = sprites.h = (uint8_t)((reg[1] & 2 ? 16 : 8) << sprites.zoom);
	memset(sprites.count, 0, sprites.lines);
	memset(sprites.flags, 0, sprites.lines);
	sprites.marks = 1;
	if (reg[0] & 4) {
		const unsigned first = (reg[5] & 0x7eu) << 7, patterns = (reg[6] & 4u) << 6, tall = reg[1] & 2;

		sprites.w = (uint8_t)(8 << sprites.zoom);
		part[first >> 5] |= SEEN;		/* not the 64 bytes in between */
		part[(first >> 5) + 1] |= SEEN;
		for (unsigned i = 4; i < 8; i++)
			part[(first >> 5) + i] |= SEEN;
		s = VRAM + first;
		for (unsigned i = 0; i < 64; i++) {
			const unsigned top = (s[i] + 1u) & 255;

			if (top == 0xd1 && sprites.lines == 192)	/* facts 8.4, 8.15 */
				break;
			if (top >= sprites.lines && top + sprites.h <= 256)
				continue;
			place(0, s[0x80 + 2 * i] - (reg[0] & 8),
			      patterns | (tall ? s[0x81 + 2 * i] & 0xfe : s[0x81 + 2 * i]), 0, top, 8);
		}
	} else if (!(reg[1] & TEXT)) {
		const unsigned first = (reg[5] & 0x7fu) << 7;

		for (unsigned i = 0; i < 4; i++)
			part[(first >> 5) + i] |= SEEN;
		s = VRAM + first;
		for (unsigned i = 0; i < 32; i++, s += 4) {
			if (s[0] == 0xd0)
				break;
			place(i, s[1] - (s[3] & 0x80 ? 32 : 0) - (reg[0] & 8),
			      ((reg[6] & 7u) << 11) + (reg[1] & 2 ? s[2] & 0xfcu : s[2]) * 8, s[3] & 15,
			      (s[0] + 1u) & 255, 4);
		}
	}
}
/* the sprites for the lines from <= y < end, and maybe others: *n of them */
static const item_t *sprites_of(unsigned from, unsigned end, unsigned *n)
{
	const unsigned group = from >> 3, first = group << 3;

	if (end - from >= LEAST || (end - 1) >> 3 != group) {
		*n = sprites.n;
		return sprites.item;
	}
	if (at_hand.group != group) {
		at_hand.group = (uint8_t)group;
		at_hand.n = 0;
		for (const item_t *t = sprites.item, *last = t + sprites.n; t < last; t++)
			if (t->y < first + 8 && t->end > first)
				at_hand.item[at_hand.n++] = *t;
	}
	*n = at_hand.n;
	return at_hand.item;
}
static inline void look_at_sprites(void)
{
	if (!sprites.valid || sprites.lines != md.vdp.lines)
		scan();
}

/* the lines so far, as vdp4.c would have taken their flags over one by one (6.20) */
void painter4_flags_to(void)
{
	vdp_t *v = &md.vdp;
	unsigned y = painter4_due.flags_to;

	painter4_due.flags_to = TO;
	if (!(v->reg[1] & 0x40))
		return;
	look_at_sprites();
	meetings(y, TO);
	if (!sprites.any)
		return;
	for (; y < TO; y++) {
		const uint8_t flags = sprites.flags[y];

		if (y == v->line) {		/* it is still on its way */
			v->flags = flags;
			return;
		}
		v->hit |= flags & 0x20;
		if (!v->vint && !v->over)
			v->over = flags & 0x5f;
	}
}

unsigned painter4_next(unsigned y)
{
	if (!(md.vdp.reg[1] & 0x40))
		return md.vdp.lines;
	look_at_sprites();
	meetings(y, md.vdp.lines);
	if (!sprites.any)
		return md.vdp.lines;
	while (y < md.vdp.lines && !sprites.flags[y])
		y++;
	return y;
}

/* ---------------------------------------------------------------- mode 4 */

/* the scroll sideways of a line (7.8) */
static inline unsigned scroll_at(unsigned y) { return md.vdp.reg[0] & 0x40 && y < 16 ? 0 : scroll_of[y]; }

/* the names of the row of cells that line y shows; columns that stand still show it as if nothing scrolled.  *row: the
 * row in the cells */
static inline const uint16_t *names_at(unsigned y, unsigned still, unsigned *row)
{
	const unsigned tall = md.vdp.lines != 192, reg2 = md.vdp.reg[2];
	unsigned at = tall ? (reg2 & 0x0cu) << 10 | 0x700 : (reg2 & 0x0eu) << 10;	/* facts 5.1, 5.6 */
	unsigned r = still ? y : y + md.vdp.scroll_y;

	r = tall ? r & 255 : r % 224;
	*row = r & 7;
	at += (r >> 3) * 64;
	if (cart.first_chip && !tall && !(reg2 & 1))
		at &= ~0x400u;			/* fact 7.14 */
	return (const uint16_t *)(const void *)(VRAM + at);
}

/* the cell with this name, behind the run *r if it is not the same */
static inline run_t *put_cell(run_t *r, unsigned name)
{
	(++r)->pattern = (const uint32_t *)((uintptr_t)rows_of(name & 0x3ff) | (name & UPSIDE_DOWN ? 28 : 0));
	r->two = pairs[name & OTHER_PALETTE ? 1 : 0];
	r->bytes = 0;
	return r;
}

/* If each line has its own scroll, the same row of cells is there up to 8 times, each time from another cell on.  Here
 * it is as runs, twice, one behind the other: then each of these lines is a part of it */
static struct {
	const uint16_t *names;			/* of which row; NULL: of none */
	uint32_t high;				/* a bit for each cell that has priority */
	uint32_t all;				/* the bits of all names */
	uint8_t run_of[64];			/* the run in which a cell is */
	uint8_t first[1 + 64 + 1];		/* the first cell of a run */
	run_t run[1 + 64];
} whole;
static __attribute__((noinline)) void take_row(const uint16_t *names)
{
	run_t *r = whole.run;
	unsigned before = ~0u;

	whole.names = names;
	whole.high = whole.all = 0;
	for (unsigned c = 0; c < 64; c++) {
		const unsigned name = names[c & 31];

		if (name != before) {
			before = name;
			whole.all |= name;
			r = put_cell(r, name);
			whole.first[r - whole.run] = (uint8_t)c;
		}
		r->bytes += 16;
		whole.run_of[c] = (uint8_t)(r - whole.run);
		if (name & HIGH)
			whole.high |= 1u << (c & 31);
	}
	whole.first[r + 1 - whole.run] = 64;
}
/* so many cells from this one on */
static void part_of_row(uint16_t *to, unsigned cell, unsigned cells, unsigned rows)
{
	run_t *a = &whole.run[whole.run_of[cell]], *b = &whole.run[whole.run_of[cell + cells - 1]];
	const uint32_t first = a->bytes, last = b->bytes;

	b->bytes = 16 * (cell + cells - whole.first[b - whole.run]);
	a->bytes = a == b ? 16 * cells : 16 * (whole.first[a + 1 - whole.run] - cell);
	painter4_cells(to, a, b + 1, rows);
	b->bytes = last;
	a->bytes = first;
}

static run_t some[1 + 32];			/* runs for one strip */
static uint32_t all_names;			/* the bits of all names in it */

/* n lines from y on, which show the same cells in the same place: their columns first <= c < end.  more: other lines of
 * them follow.  Returns a bit for each one that has priority */
static uint32_t strip(const uint16_t *names, unsigned row, unsigned n, unsigned first, unsigned end, unsigned shift,
		      uint16_t *to, unsigned more)
{
	run_t *r = some;
	unsigned before = ~0u;
	uint32_t above = 0, all = 0;

	if (names == whole.names || (n < 8 - row && more)) {
		if (names != whole.names)
			take_row(names);
		part_of_row(to, (first - shift) & 31, end - first, row << 8 | n);
		all_names = whole.all;
		above = whole.high << shift | (shift ? whole.high >> (32 - shift) : 0);
		return above & ~0u << first & ~(~0u << 1 << (end - 1));
	}
	for (unsigned c = first; c < end; c++) {
		const unsigned name = names[(c - shift) & 31];

		if (name != before) {
			before = name;
			all |= name;
			r = put_cell(r, name);
		}
		r->bytes += 16;
		if (name & HIGH)
			above |= 1u << c;
	}
	painter4_cells(to, some + 1, r + 1, row << 8 | n);
	all_names = all;
	return above;
}
/* only the columns in need; to: where column 0 is */
static __attribute__((noinline)) void some_cells(const uint16_t *names, unsigned row, unsigned n, uint32_t need,
						 unsigned shift, uint16_t *to)
{
	while (need) {
		const unsigned first = (unsigned)__builtin_ctz(need);
		unsigned c = first, before = ~0u;
		run_t *r = some;

		do {
			const unsigned name = names[(c - shift) & 31];

			if (name != before) {
				before = name;
				r = put_cell(r, name);
			}
			r->bytes += 16;
			need &= ~(1u << c);
		} while (++c < 32 && need >> c & 1);
		painter4_cells(to + 8 * first, some + 1, r + 1, row << 8 | n);
	}
}

/* The strip k of n lines from y on is there.  Which of its columns first <= c < end have to be painted all the same? */
static uint32_t what_is_new(strip_t *k, unsigned y, unsigned n, const uint16_t *names, unsigned scroll, unsigned first,
			    unsigned end)
{
	const uint32_t *under = last.under[!last.now];
	const unsigned at = (unsigned)((const uint8_t *)names - VRAM) >> 5, shift = scroll >> 3;
	uint32_t need = under[y >> 3] | under[(y + n - 1) >> 3], uses = 0;

	if (scroll & 7)				/* then a cell lies over two of these */
		need |= need >> 1;
	if (!last.any_news)
		return need;
	if (last.news[at >> 5] >> (at & 31) & 3)	/* other names */
		return ~0u;
	if (!(k->uses & last.any_news))
		return need;
	for (unsigned c = first; c < end; c++) {
		const unsigned id = names[(c - shift) & 31] & 511;

		uses |= 1u << (id >> 4);
		if (last.news[id >> 5] >> (id & 31) & 1)
			need |= 1u << c;
	}
	k->uses = uses;
	return need;
}

/* The lines from <= y < end: their columns first <= c < behind.  top, left: the corner of the screen.  *edge: a bit for
 * each 8 lines where column 0 was painted */
static uint32_t back4(unsigned from, unsigned end, unsigned first, unsigned behind, unsigned still, unsigned top,
		      int left, uint32_t *edge)
{
	const uint8_t *reg = md.vdp.reg;
	const unsigned looks = last.looks, stands = reg[0] & 0x80;
	/* what names_at() and scroll_at() take, and what paint4() does at the left.  The scroll and the lines follow */
	const uint32_t how = (still ? 0u : (uint32_t)md.vdp.scroll_y << 8) | (uint32_t)reg[2] << 16 |
			     (md.vdp.lines & 0x30u) << 23 | (reg[0] & 0x20u) << 24 | stands << 23;
	uint32_t any = 0;

	for (unsigned y = from, n; y < end; y += n) {
		const unsigned scroll = scroll_at(y), fine = scroll & 7;
		unsigned row, a = first, b = behind;
		const uint16_t *names = names_at(y, still, &row);
		uint32_t above, cells, need = ~0u, key;
		strip_t *k = NULL;
		uint16_t *to;

		for (n = 1; n < 8 - row && y + n < end && scroll_at(y + n) == scroll; n++)
			;
		if (left) {		/* what can be seen: dots 48 to 207 */
			const unsigned l = (48 - fine) >> 3, r = ((207 - fine) >> 3) + 1;

			a = a < l ? l : a;
			b = b > r ? r : b;
		}
		cells = ~0u << a & ~(~0u << 1 << (b - 1));
		key = how | scroll | (n - 1) << 24;
		if (looks && n >= LEAST) {
			k = &kept[first != 0][y];
			if (k->key == key && k->turn >= last.good[k->turn & 1])
				need = what_is_new(k, y, n, names, scroll, a, b);
		}
		need &= cells;
		to = dot(y - top, (int)fine - left);
		if (need == cells) {
			above = strip(names, row, n, a, b, scroll >> 3, to + 8 * a, y + n < TO);
			if (k)
				*k = (strip_t){ key, last.turn | ((all_names & OTHER_PALETTE) != 0), above, ~0u };
		} else {
			some_cells(names, row, n, need | (need << 1 & need >> 1 & cells), scroll >> 3, to);
			above = k->high;
			k->turn = last.turn | (k->turn & 1);
		}
		any |= above;
		if (need == cells || stands)
			for (unsigned i = y; i < y + n; i++)
				high[i] = first ? high[i] | above : above;
		if (!first && !left && need & 1) {
			*edge |= 1u << (y >> 3) | 1u << ((y + n - 1) >> 3);
			for (unsigned i = y; fine && i < y + n; i++)
				fill(i - top, fine, colours[BORDER | (reg[7] & 15)]);	/* fact 7.12 */
		}
	}
	return any;
}

/* Which of the 8 dots from x on show a cell with priority?  15 in the 4 bits of each, as in made[] */
static uint32_t hidden(unsigned y, int x)
{
	const unsigned scroll = scroll_at(y), fine = scroll & 7;
	const int at = x - (int)fine, c = at >> 3;	/* the dot lies in this column, and the last ones in the next */
	uint32_t out = 0;

	if (c < -1 || c > 31 || !((c < 0 ? high[y] << 1 : high[y] >> c) & 3))
		return 0;
	for (int k = c; k <= c + 1; k++) {
		const uint16_t *names;
		unsigned row, name, shift;
		uint32_t w;

		if (k < 0 || k > 31 || !(high[y] >> k & 1))
			continue;
		names = names_at(y, md.vdp.reg[0] & 0x80 && k >= 24, &row);
		name = names[((unsigned)k - (scroll >> 3)) & 31];
		w = rows_of(name & 0x3ff)[name & UPSIDE_DOWN ? 7 - row : row];
		w = (w | w >> 1 | w >> 2 | w >> 3) & 0x11111111;
		w *= 15;
		shift = 4 * (unsigned)(at & 7);
		out |= k == c ? w >> shift : shift ? w << (32 - shift) : 0;
	}
	return out;
}

/* a line of a sprite, dot by dot */
static void carefully(const item_t *t, unsigned y, unsigned top, int left)
{
	const unsigned row = (y - t->y + t->row) >> sprites.zoom;
	uint32_t w = rows_of(t->at + (row >> 3))[row & 7];
	uint16_t *to = dot(y - top, t->x - left);

	if (!sprites.zoom) {
		w &= ~hidden(y, t->x);
		painter4_sprite(to, &w, pairs[1], 1);
		return;
	}
	for (unsigned half = t->x + 8 <= left; half < 2; half++) {	/* there is no room for a half beside the picture */
		uint32_t v = 0;

		for (unsigned n = 0; n < 8; n++)
			v |= (w >> (4 * (4 * half + n / 2)) & 15) << 4 * n;
		v &= ~hidden(y, t->x + 8 * (int)half);
		painter4_sprite(to + 8 * half, &v, pairs[1], 1);
	}
}
/* there is a sprite on the lines from <= y < end: the next picture has to know it */
static inline void cover(int x, unsigned from, unsigned end)
{
	const unsigned l = x < 0 ? 0 : (unsigned)x >> 3, r = (unsigned)(x + sprites.w - 1) >> 3;
	const uint32_t bits = ~0u << l & (r < 31 ? ~(~0u << 1 << r) : ~0u);

	for (unsigned i = from >> 3; i <= (end - 1) >> 3; i++)
		last.under[last.now][i] |= bits;
}
/* is there a cell with priority where this sprite can be, on the lines from <= y < end? */
static inline uint32_t is_hidden(const item_t *t, unsigned from, unsigned end)
{
	const int l = (t->x - 7) >> 3, r = (t->x + sprites.w - 1) >> 3;	/* the scroll moves them by 7 dots at most */
	uint32_t any = 0;

	for (unsigned y = from; y < end; y++)
		any |= high[y];
	return any & ~0u << (l < 0 ? 0 : l) & (r < 31 ? ~(~0u << 1 << r) : ~0u);
}
static void sprites4(unsigned from, unsigned end, uint32_t any_high, unsigned top, int left)
{
	unsigned n;
	const item_t *first = sprites_of(from, end, &n);

	for (const item_t *t = first + n; t-- > first; ) {
		const unsigned y = t->y > from ? t->y : from, behind = t->end < end ? t->end : end;

		if (y >= behind || t->x + sprites.w <= left || t->x >= 256 - left)
			continue;
		if (last.looks)
			cover(t->x, y, behind);
		if (!sprites.zoom && !(~t->rows & ~(~0u << 1 << (t->end - t->y - 1))) &&
		    !(any_high && is_hidden(t, y, behind))) {
			const unsigned row = y - t->y + t->row;
			const uint32_t *rows = rows_of(t->at);

			if (sprites.h == 16)
				rows_of(t->at + 1);
			painter4_sprite(dot(y - top, t->x - left), rows + row, pairs[1], behind - y);
			continue;
		}
		for (unsigned i = y; i < behind; i++)
			if (t->rows >> (i - t->y) & 1)
				carefully(t, i, top, left);
	}
}

static void paint4(unsigned from, unsigned end, unsigned top, int left)
{
	const uint8_t *reg = md.vdp.reg;
	const unsigned still = reg[0] & 0x80;
	uint32_t edge, any;

	last.looks = last.ready && end - from >= LEAST;
	edge = last.looks ? 0 : ~0u;
	any = back4(from, end, 0, still ? 24 : 32, 0, top, left, &edge);
	if (still)				/* fact 7.9 */
		any |= back4(from, end, 24, 32, 1, top, left, &edge);
	sprites4(from, end, any, top, left);
	if (reg[0] & 0x20 && !left)		/* fact 7.10: over the sprites, too */
		for (unsigned y = from; y < end; y++)
			if ((edge >> (y >> 3) | last.under[last.now][y >> 3]) & 1)
				fill(y - top, 8, colours[BORDER | (reg[7] & 15)]);
}

/* ---------------------------------------------------------------- the modes of the TMS9918A (part 9) */

static const uint16_t *old_palette(void)	/* fact 9.12 */
{
	return cart.machine == GAME_GEAR ? colours + BORDER : old_colours;
}
/* 8 dots: the bits, the left one on top, choose between two colours */
static inline void eight(uint16_t *to, unsigned bits, const uint32_t two[4])
{
	uint32_t *at = (uint32_t *)(void *)to;

	at[0] = two[bits >> 6 & 3];
	at[1] = two[bits >> 4 & 3];
	at[2] = two[bits >> 2 & 3];
	at[3] = two[bits & 3];
}
static inline void two_of(uint32_t two[4], unsigned back, unsigned front)
{
	two[0] = back | back << 16;
	two[1] = back | front << 16;
	two[2] = front | back << 16;
	two[3] = front | front << 16;
}
/* to: where the line begins on the screen, with dot left */
static void back_old(unsigned y, uint16_t *to, int left)
{
	const uint8_t *reg = md.vdp.reg, *names = VRAM + ((reg[2] & 15u) << 10);
	const uint8_t *patterns = VRAM + ((reg[4] & 7u) << 11);
	const uint16_t *colour = old_palette();
	const unsigned row = y >> 3, line = y & 7, border = colour[reg[7] & 15];
	const unsigned first = (unsigned)left >> 3, end = 32 - first;
	unsigned before = 256;
	uint32_t two[4];

	if (reg[1] & TEXT) {		/* 40 characters of 6 dots, from dot 6 on */
		two_of(two, border, reg[7] >> 4 ? colour[reg[7] >> 4] : border);
		for (unsigned x = 0; !first && x < 3; x++)
			((uint32_t *)(void *)to)[x] = two[0];
		for (unsigned n = first ? 7 : 0; n < (first ? 34 : 40); n++) {	/* Game Gear: from dot 48 on */
			const unsigned bits = patterns[names[row * 40 + n] * 8 + line];
			uint32_t *at = (uint32_t *)(void *)(to + 6 + 6 * (int)n - left);

			at[0] = two[bits >> 6 & 3];
			at[1] = two[bits >> 4 & 3];
			at[2] = two[bits >> 2 & 3];
		}
		for (unsigned x = 123; !first && x < 128; x++)
			((uint32_t *)(void *)to)[x] = two[0];
		return;
	}
	names += row * 32;
	for (unsigned column = first; column < end; column++) {
		unsigned name = names[column], bits, both;

		if (reg[1] & MULTICOLOUR) {	/* two squares, and always the same bits */
			bits = 0xf0;
			both = patterns[name * 8 + (row & 3) * 2 + (line >> 2)];
		} else if (reg[0] & GRAPHICS2) {	/* each third of the picture has its own 256 characters */
			const unsigned at = (row >> 3) * 0x800 + name * 8 + line;

			bits = VRAM[((reg[4] & 4u) << 11) + at];
			both = VRAM[((reg[3] & 0x80u) << 6) + at];
		} else {
			bits = patterns[name * 8 + line];
			both = VRAM[((unsigned)reg[3] << 6) + name / 8];
		}
		if (both != before) {
			before = both;
			two_of(two, both & 15 ? colour[both & 15] : border, both >> 4 ? colour[both >> 4] : border);
		}
		eight(to + 8 * (column - first), bits, two);
	}
}
static void paint_old(unsigned from, unsigned end, unsigned top, int left)
{
	const item_t *first;
	unsigned n;

	for (unsigned y = from; y < end; y++)
		back_old(y, dot(y - top, 0), left);
	first = sprites_of(from, end, &n);
	for (const item_t *t = first + n; t-- > first; ) {
		const unsigned y = t->y > from ? t->y : from, last = t->end < end ? t->end : end;
		const uint16_t colour = old_palette()[t->colour];

		if (!t->colour)
			continue;
		for (unsigned i = y; i < last; i++) {
			uint32_t m = t->rows >> (i - t->y) & 1 ? dots_of(t, i - t->y + t->row) : 0;
			uint16_t *to = dot(i - top, 0);

			for (int x = t->x; m; x++, m <<= 1)
				if (m >> 31 && x >= left && x < 256 - left)
					to[x - left] = colour;
		}
	}
}

/* ---------------------------------------------------------------- when */

/* the lines from <= y < end, which have the same colours */
static __attribute__((noinline)) void paint_lines(unsigned y, unsigned end)
{
	unsigned top = 0;
	int left = 0;

	if (cart.machine == GAME_GEAR) {	/* the middle of the picture (fact 12.1) */
		left = 48;
		top = (md.vdp.lines - 144u) / 2;
		y = y < top ? top : y;
		end = end > top + 144 ? top + 144 : end;
	}
	if (y >= end)
		return;
	if (new_colours)
		take_colours();
	if (!(md.vdp.reg[1] & 0x40)) {
		const unsigned border = md.vdp.reg[7] & 15;

		for (; y < end; y++)
			fill(y - top, 256 - 2 * (unsigned)left,
			     md.vdp.reg[0] & 4 ? colours[BORDER | border] : old_palette()[border]);
		return;
	}
	look_at_sprites();
	if (md.vdp.reg[0] & 4)
		paint4(y, end, top, left);
	else
		paint_old(y, end, top, left);
}
/* line 0 comes: what was this picture is now the last one */
static void new_picture(void)
{
	if (last.turn >= TURNS) {
		memset(kept, 0, sizeof(kept));
		last.turn = last.first = last.good[0] = last.good[1] = 2;
	}
	for (unsigned k = 0; k < 2; k++)
		if (last.good[k] < last.first)
			last.good[k] = last.first;
	last.turn += 2;
	last.first = last.turn;
	last.now ^= 1;
	memset(last.under[last.now], 0, sizeof(last.under[0]));
	if (last.any_news | last.any_later) {
		memcpy(last.news, last.later, sizeof(last.news));
		memset(last.later, 0, sizeof(last.later));
		last.any_news = last.any_later;
		last.any_later = 0;
	}
}
/* what has been written to VRAM since the last time */
static void take_news(unsigned first)
{
	const uint32_t all = CHANGED * 0x01010101u;
	uint32_t *w = (uint32_t *)(void *)part;

	for (unsigned i = 0; i < 32; i++, w += 4) {
		uint32_t bits = 0;

		if (!((w[0] | w[1] | w[2] | w[3]) & all))
			continue;
		for (unsigned k = 0; k < 4; k++) {	/* the 4 marks of a word side by side */
			bits |= (w[k] / CHANGED & 0x01010101) * 0x10204080 >> 28 << 4 * k;
			w[k] &= ~all;
		}
		bits <<= 16 * (i & 1);
		last.news[i >> 1] |= bits;
		last.any_news |= 1u << i;
		if (first)
			continue;
		last.later[i >> 1] |= bits;
		last.any_later |= 1u << i;
	}
}
static __attribute__((noinline)) void paint(void)
{
	whole.names = NULL;
	if (FROM_LINE != TO && !md_blind) {
		const unsigned first = FROM_LINE == 0;

		if (first)
			new_picture();
		else if (FROM_LINE != last.to)	/* nobody wanted to see the lines in front of it */
			other_colours(1);
		last.to = TO;
		last.ready = TO - FROM_LINE >= LEAST && md.vdp.reg[0] & 4 && md.vdp.reg[1] & 0x40;
		if (last.ready)
			take_news(first);
	}
	for (unsigned k = 0; k <= laters; k++) {
		const unsigned end = k < laters ? later[k].y : TO;

		if (end != FROM_LINE && !md_blind)
			paint_lines(FROM_LINE, end);
		FROM_LINE = (uint16_t)end;
		if (k < laters) {
			shown[later[k].i] = later[k].value;
			new_colours |= 1u << later[k].i;
		}
	}
	laters = 0;
}

/* the picture goes on with line y, but not where it ended */
void painter4_begin(unsigned y)
{
	if (laters) {			/* nobody wanted to see these lines, but the colours stay */
		FROM_LINE = TO = later[laters - 1].y;
		for (unsigned k = 0; k < laters; k++)
			later[k].y = (uint8_t)TO;
		paint();
	}
	FROM_LINE = TO = painter4_due.flags_to = (uint16_t)y;
}
void painter4_finish(void)
{
	painter4_flags();
	if (FROM_LINE != TO)
		paint();
}
void painter4_vram_waits(unsigned at)
{
	painter4_finish();
	if (part[at >> 5] & SEEN)		/* that may have come now */
		forget();
}
void painter4_colour(unsigned i, uint16_t value)
{
	if (FROM_LINE != TO && laters == sizeof(later) / sizeof(*later))
		painter4_finish();
	if (FROM_LINE != TO) {
		later[laters].y = (uint8_t)TO;
		later[laters].i = (uint8_t)i;
		later[laters++].value = value;
		return;
	}
	shown[i] = value;
	new_colours |= 1u << i;
}
void painter4_register(unsigned r, uint8_t value)
{
	/* the bits that are for the picture, and those for the sprites.  8 and 9 are kept for a line or a picture */
	static const uint8_t counts[11] = { 0xee, 0x5b, 0xff, 0xff, 0xff, 0x7f, 0x07, 0xff };
	static const uint8_t moves[11] = { 0x0c, 0x13, 0, 0, 0, 0x7f, 0x07 };
	const unsigned other = md.vdp.reg[r] ^ value;

	if (!(other & counts[r]))
		return;
	painter4_finish();
	if (r == 7)			/* as if the colour of the border became another */
		new_colours |= 1u << (BORDER | (value & 15));
	if (other & moves[r])
		forget();
}

void painter4_loaded(void)
{
	/* the fixed colours, 0000bbbbggggrrrr, as picture4.c calculates them */
	static const uint16_t fixed[16] = { 0x000, 0x000, 0x4c2, 0x7d6, 0xe55, 0xf77, 0x55c, 0xee4, 0x55f, 0x77f, 0x5bc,
		0x8ce, 0x3a2, 0xb5c, 0xccc, 0xfff };

	for (unsigned i = 0; i < 256; i++) {
		uint32_t w = 0;

		for (unsigned n = 0; n < 8; n++)
			w |= (i >> (7 - n) & 1u) << 4 * n;
		spread[i] = w;
	}
	for (unsigned i = 0; i < 16; i++)
		old_colours[i] = (uint16_t)(md_rgb[0][fixed[i] & 15] + md_rgb[1][fixed[i] >> 4 & 15] +
					    md_rgb[2][fixed[i] >> 8 & 15]);
	memcpy(shown, md.vdp.cram, sizeof(shown));
	new_colours = ~0u;			/* with them nothing that was shown counts any more */
	laters = 0;
	memset(part, 0, sizeof(part));
	sprites.valid = sprites.marks = 0;
	painter4_begin(LINES_MOST + 1);		/* whatever the next line is, it is a new beginning */
}
