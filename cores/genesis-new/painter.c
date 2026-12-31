/* SPDX-License-Identifier: MIT
 *
 * painter.c: the picture of the Genesis in one go, in place of picture.c.  (head to be written)
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "md.h"

typedef uint64_t cells_t;		/* a bit for each cell or 8 dots of a line, the left one on top */
#define BIT(n) (1ull << (63 - (n)))
#define FROM(n) (~0ull >> (n))		/* this one and all behind it */

enum { WIDE = sizeof(*md_picture) / 2 };
enum { CHANGES = 1024, RANGES = 128, ITEMS = 512, STRIPS = 2 * LINES_MOST };
enum { NORMAL, SHADOW, HIGHLIGHT };
enum { USED_UP = 1, DARK = 2 };		/* md.vdp.masked */

/* ---------------------------------------------------------------- what is noted */

/* something that changed while lines wait to be painted: from this line on.  Who goes back and forth in time swaps it */
typedef struct { uint16_t line, what, value; } change_t;
enum { REG = 0x8000, CRAM = 0x8100, VSRAM = 0x8200 };	/* below: a word of VRAM */

/* a sprite of the list, in some lines */
typedef struct {
	int16_t x, top;			/* on the screen */
	uint8_t y, end;			/* only the lines y <= line < end */
	uint8_t w, h;			/* cells */
	uint16_t entry;
	uint8_t odd;			/* interlace mode 2: its first row is not seen in this field */
	uint8_t flags;
} item_t;
enum { MEETS = 1, UNDER = 2, TALL = 4 };

/* a line of the sprites: cells and sprites that are found, so that the upper bit of 8 says that there are enough */
enum { CELLS_FULL = 0x80, ONE_MORE = 0x100, PLACES_FULL = 0x8000, BEFORE = 0x10000, OVER = 0x20000, AT_0 = 0x40000,
	MAY_HIT = 0x80000, IS_DARK = 0x100000, IS_H40 = 0x200000 };

typedef struct {
	uint8_t y, rows, row, f;	/* so many lines from y on show the cells from this row on, f dots to the right */
	uint16_t names, column, wrap;	/* their names: a line of the table, the column of cell 0, columns - 1 */
	uint16_t odd;			/* interlace mode 2: 0x400 for the odd rows */
	cells_t cells;			/* those that belong to it */
	cells_t some, full, high;	/* not empty; without a hole; with priority */
} strip_t;

/* 32 names of a table: as in strip_t */
typedef struct { uint32_t some, full, high, stale; } look_t;

static struct {
	uint16_t from, to;		/* the lines from <= y < to are noted, and not painted */
	uint16_t first;			/* the first line of this picture that was noted */
	uint16_t sprites_to, flags_to;	/* the lines before it have their sprites; and are in md.vdp.over and hit */
	uint16_t changes, ranges;
	uint16_t items, last_items;	/* and those that the last look at the list found */
	uint16_t width;			/* md_width of the noted lines */
	uint16_t narrow;		/* the lines before this one are only 256 wide, the picture is not */
	uint8_t blind, masked, field;	/* md_blind; md.vdp.masked before the first line; md.vdp.field */
	uint8_t tall;			/* interlace mode 2: the patterns are made for that */
	uint8_t all_changed;		/* VRAM: more than fits into the list */
	/* for the lines that are painted */
	uint8_t all;			/* everything has to be painted */
	uint8_t h40;
	uint16_t names_mask;		/* of a name: what chooses the pattern */
	cells_t cells, groups;		/* a line has these */
	uint32_t scroll[LINES_MOST];	/* md.vdp.scroll */
	uint32_t line[LINES_MOST];	/* the sprites of a line */
	uint16_t cut[LINES_MOST];	/* the first one that is not all there, times 8, and how many of its cells are */
	cells_t need[LINES_MOST];	/* what has to be painted, by 8 dots */
	cells_t slow[LINES_MOST];	/* what has to be painted dot by dot */
	cells_t touched[LINES_MOST];
	strip_t strip[3][STRIPS / 2];
	unsigned strips[3];
	item_t item[ITEMS];
	struct { uint16_t at, end; } range[RANGES];	/* words of VRAM that were written */
	change_t change[CHANGES];
} p;

struct md_shown md_shown __attribute__((aligned(16)));
static uint32_t pairs[3][4][256] __attribute__((aligned(1024)));	/* two dots for each byte of a pattern */
static uint16_t colours[3][64];
static uint8_t kind[0x2000];		/* of a pattern: see make() */
static uint32_t made[0x2000][8];	/* patterns that are turned */
static look_t looks[0x400];

static inline uint16_t *dot(unsigned y, int x) { return md_shown.before + 8 + (int)(y * WIDE) + x; }

/* ---------------------------------------------------------------- patterns
 *
 * A pattern is known by the bits of its name: 0-10 the number, 11 mirrored, 12 upside down.  In interlace mode 2 the number has
 * 10 bits, and bit 10 is set for the odd rows of its 16.  The plain ones lie in VRAM, the others are made when somebody wants them.
 */
enum { FILLED = 0x80, IN_USE = 0x40, HAS_14 = 4, PART = 1, FULL = 2 };	/* FILLED | n: all dots are n; 0: not known */

static unsigned make(unsigned id)
{
	uint32_t *to = made[id], first = 0, holes = 0, alike = 1, special = 0;
	const uint16_t *from = &md.vram[(id & (p.tall ? 0x3ff : 0x7ff)) << (p.tall ? 5 : 4)];
	unsigned k;

	for (unsigned i = 0; i < 8; i++) {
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
static inline const uint32_t *pattern(unsigned id)
{
	if (!kind[id])
		make(id);
	return made[id];
}

/* these words of VRAM have changed, or will */
static void changed(unsigned at, unsigned end)
{
	for (unsigned i = at >> 5; i <= (end - 1) >> 5; i++)
		looks[i].stale = 1;
	for (unsigned i = at >> 4; i <= (end - 1) >> 4; i++) {
		if (p.tall) {
			for (unsigned k = i >> 1; k < 0x2000; k += 0x400) {
				if (kind[k] & IN_USE)
					for (unsigned j = 0; j < 0x400; j++)
						looks[j].stale = 1;
				kind[k] = 0;
			}
			continue;
		}
		for (unsigned k = i; k < 0x2000; k += 0x800) {
			if (kind[k] & IN_USE)
				for (unsigned j = 0; j < 0x400; j++)
					looks[j].stale = 1;
			kind[k] = 0;
		}
	}
}
static void all_changed(void)
{
	memset(kind, 0, sizeof(kind));
	for (unsigned j = 0; j < 0x400; j++)
		looks[j].stale = 1;
	p.ranges = p.all_changed = 0;
}
static void take_ranges(void)
{
	unsigned tall = (md.vdp.reg[12] & 6) == 6;

	if (p.all_changed || p.tall != tall) {
		p.tall = (uint8_t)tall;
		all_changed();
	}
	for (unsigned i = 0; i < p.ranges; i++)
		changed(p.range[i].at, p.range[i].end);
	p.ranges = 0;
}

/* ---------------------------------------------------------------- sprites: who is in which line */

static unsigned masked_after(unsigned y)
{
	uint32_t l = p.line[y];

	return l & IS_DARK ? DARK : (l & CELLS_FULL) && (l & BEFORE) ? USED_UP : 0;
}

static inline void cut(unsigned y, unsigned item, unsigned cells)
{
	if (p.cut[y] == 0xffff)
		p.cut[y] = (uint16_t)(item << 3 | cells);
}

/* the sprites of the lines from <= y < end by the list as it is now */
static void scan(unsigned from, unsigned end)
{
	const unsigned h40 = md.vdp.reg[12] & 1, tall = (md.vdp.reg[12] & 6) == 6;
	const unsigned most = h40 ? 80 : 64, width = h40 ? 320 : 256;
	const uint32_t empty = h40 ? IS_H40 | (128 - 20) << 8 | (128 - 40) : (128 - 16) << 8 | (128 - 32);
	const uint16_t *entry = &md.vram[(md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8];
	unsigned before = !from ? 0 : from == p.first ? p.masked : masked_after(from - 1);
	unsigned y, at_0 = 0, n = p.items;

	p.last_items = p.items;
	p.sprites_to = (uint16_t)end;
	if (!(md.vdp.reg[1] & 0x40)) {
		for (y = from; y < end; y++)
			p.line[y] = IS_DARK, p.cut[y] = 0;
		return;
	}
	for (y = from; y < end; y++)
		p.line[y] = empty, p.cut[y] = 0xffff;
	if (before & DARK) {				/* nobody has looked for the sprites of this line (10.21) */
		p.cut[from++] = 0;
		before = 0;
	}
	for (unsigned i = 0, s = 0; i < most; i++) {
		const uint16_t *own = md.vdp.sat[s];
		unsigned w = (own[1] >> 10 & 3) + 1, h = (own[1] >> 8 & 3) + 1;
		int top = tall ? (int)((own[0] & 0x3ff) + 1 - p.field) / 2 - 128 : (int)(own[0] & 0x1ff) - 128;
		int a = top < (int)from ? (int)from : top, b = top + 8 * (int)h > (int)end ? (int)end : top + 8 * (int)h;

		if (a < b) {
			unsigned x = entry[4 * s + 3] & 0x1ff, seen = x + 8 * w > 128 && x < 128 + width;

			for (y = (unsigned)a; y < (unsigned)b; y++) {
				uint32_t l = p.line[y];

				if (l & PLACES_FULL) {
					p.line[y] = l | OVER;
					cut(y, n, 0);
					continue;
				}
				if (l & CELLS_FULL) {
					p.line[y] = l + ONE_MORE;
					cut(y, n, 0);
					continue;
				}
				if (!x) {
					if (l & BEFORE)
						cut(y, n, 0);
					if ((l & 0xff00) == (empty & 0xff00))
						l |= AT_0, at_0 = 1;
					l &= ~(uint32_t)BEFORE;
				} else
					l |= BEFORE;
				l += ONE_MORE + w;
				if ((l & 0xff) > 0x80) {
					cut(y, n, seen ? w - (l & 0x7f) : 0);
					l &= ~(uint32_t)0x7f;
				}
				p.line[y] = l;
			}
			if (seen) {
				item_t *t = &p.item[n];

				*t = (item_t){ (int16_t)((int)x - 128), (int16_t)top, (uint8_t)a, (uint8_t)b, (uint8_t)w, (uint8_t)h,
					       entry[4 * s + 2], (uint8_t)(tall && ((own[0] ^ p.field) & 1)), tall ? TALL : 0 };
				/* does its box touch one before it? */
				for (unsigned k = p.items; k < n; k++) {
					const item_t *o = &p.item[k];

					if (t->x < o->x + 8 * o->w && o->x < t->x + 8 * t->w && t->y < o->end && o->y < t->end) {
						t->flags |= MEETS;
						for (y = t->y > o->y ? t->y : o->y; y < t->end && y < o->end; y++)
							p.line[y] |= MAY_HIT;
					}
				}
				n++;
			}
		}
		s = own[1] & 0x7f;
		if (!s || s >= most)
			break;
	}
	p.items = (uint16_t)n;
	if (at_0)			/* one with X = 0 comes first, and the line before used all its cells (10.19) */
		for (y = from; y < end; y++) {
			if ((p.line[y] & AT_0) && (before & USED_UP))
				p.cut[y] = 0;
			before = masked_after(y);
		}
}
static void sprites_to(unsigned to, unsigned end)
{
	if (p.sprites_to < to)
		scan(p.sprites_to, end);
}

/* a word of VRAM as it was when this line was drawn */
static uint16_t word_at(unsigned at, unsigned line)
{
	for (unsigned i = 0; i < p.changes; i++)
		if (p.change[i].line > line && p.change[i].what == at)
			return p.change[i].value;
	return md.vram[at];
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
	return t->flags & TALL ? (n & 0x3ff) | (t->odd ? 0x400u : 0) | (e & 0x1800) : (n & 0x7ff) | (e & 0x1800);
}
/* 8 dots of it.  The changes that wait are looked through, so this is for few */
static uint32_t item_dots(const item_t *t, unsigned c, unsigned y)
{
	unsigned id = item_id(t, c, y), r = (unsigned)((int)y - t->top) & 7, at;
	const unsigned tall = t->flags & TALL;
	uint32_t w;

	if (!p.changes)
		return pattern(id)[r];
	if (tall)
		r = 2 * r + (id >> 10 & 1);
	if (id & 0x1000)
		r = (tall ? 15 : 7) - r;
	at = ((id & (tall ? 0x3ff : 0x7ff)) << (tall ? 5 : 4)) + 2 * r;
	w = word_at(at, y) | (uint32_t)word_at(at + 1, y) << 16;
	if (id & 0x800) {
		w = w >> 16 | w << 16;
		w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
		w = (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
	}
	return w;
}
/* do two sprites of a line have a dot at the same place? */
static int hit(unsigned y, unsigned width)
{
	uint32_t there[(16 + 512 + 32) / 32 + 1] = { 0 };
	unsigned most = p.cut[y] >> 3;

	for (unsigned k = 0; k < p.items && k <= most; k++) {
		const item_t *t = &p.item[k];
		unsigned w = k == most ? p.cut[y] & 7 : t->w;

		if (y < t->y || y >= t->end)
			continue;
		for (unsigned c = 0; c < w; c++) {
			int x = t->x + 8 * (int)c;
			uint32_t v = item_dots(t, c, y), dots, *to;

			if (x <= -8 || x >= (int)width || !v)
				continue;
			v = v >> 16 | v << 16;			/* the left one on top */
			dots = 0;
			for (unsigned i = 0; i < 8; i++, v <<= 4)
				if (v >> 28 && x + (int)i >= 0 && x + (int)i < (int)width)
					dots |= 0x80u >> i;
			to = &there[(x + 32) >> 5];
			dots = dots << 24;
			if ((to[0] & dots >> ((x + 32) & 31)) | (to[1] & dots << 1 << (31 - ((x + 32) & 31))))
				return 1;
			to[0] |= dots >> ((x + 32) & 31);
			to[1] |= dots << 1 << (31 - ((x + 32) & 31));
		}
	}
	return 0;
}
static void flags_to(unsigned to)
{
	for (; p.flags_to < to; p.flags_to++) {
		uint32_t l = p.line[p.flags_to];

		if (l & OVER)
			md.vdp.over = 1;
		if ((l & MAY_HIT) && !md.vdp.hit) {
			take_ranges();
			if (hit(p.flags_to, l & IS_H40 ? 320 : 256))
				md.vdp.hit = 1;
		}
	}
}

/* ---------------------------------------------------------------- colours */

static uint16_t colour(unsigned c, unsigned light)		/* 11.7: normal 2c, shadow c, highlight c + 7 */
{
	unsigned r, g, b;

	c = c >> 1 & (md.vdp.reg[0] & 4 ? 0x777 : 0x111);
	r = c & 7, g = c >> 4 & 7, b = c >> 8;
	if (light == NORMAL)
		r *= 2, g *= 2, b *= 2;
	else if (light == HIGHLIGHT)
		r += 7, g += 7, b += 7;
	return (uint16_t)(md_rgb[0][r] + md_rgb[1][g] + md_rgb[2][b]);
}
/* brings the tables to the colours of this moment.  Dot 0 shows the backdrop */
static void set_colours(unsigned light)
{
	const uint16_t back = colour(md.vdp.cram[md.vdp.reg[7] & 0x3f], light);

	for (unsigned k = 0; k < 4; k++) {
		uint16_t *have = &colours[light][16 * k];
		unsigned other = 0;

		for (unsigned i = 0; i < 16; i++) {
			uint16_t c = i ? colour(md.vdp.cram[16 * k + i], light) : back;

			other |= have[i] ^ c;
			have[i] = c;
		}
		if (!other)
			continue;
		for (unsigned i = 0; i < 256; i++)
			pairs[light][k][i] = have[i >> 4] | (uint32_t)have[i & 15] << 16;
	}
}

/* ---------------------------------------------------------------- planes: strips of up to 8 lines that cut the same row of cells */

/* kinds: not empty; without a hole */
static inline unsigned has_some(unsigned k) { return !(k & FILLED) || (k & 15); }
static inline unsigned has_all(unsigned k) { return k & FILLED ? (k & 15) != 0 : k >> 1 & 1; }

static void look_at(look_t *l)
{
	unsigned at = (unsigned)(l - looks) << 5;
	uint32_t some = 0, full = 0, high = 0;

	for (unsigned i = 0; i < 32; i++) {
		unsigned e = md.vram[at + i], id = e & p.names_mask, k = kind[id];

		if (!k)
			k = make(id);
		kind[id] = (uint8_t)(k | IN_USE);
		some = some << 1 | has_some(k);
		full = full << 1 | has_all(k);
		if (p.tall) {				/* both halves of its rows */
			id |= 0x400;
			k = kind[id];
			if (!k)
				k = make(id);
			kind[id] = (uint8_t)(k | IN_USE);
			some |= has_some(k);
			full &= ~1u | has_all(k);
		}
		high = high << 1 | e >> 15;
	}
	*l = (look_t){ some, full, high, 0 };
}
static inline cells_t view(uint32_t a, uint32_t b, uint32_t c, unsigned left)
{
	uint32_t hi = a << left | b >> 1 >> (31 - left), lo = b << left | c >> 1 >> (31 - left);

	return (cells_t)hi << 32 | lo;
}
static void look(strip_t *s)
{
	const unsigned first = s->names >> 5, m = s->wrap >> 5, i = s->column >> 5, left = s->column & 31;
	look_t *a = &looks[first + (i & m)], *b = &looks[first + ((i + 1) & m)], *c = &looks[first + ((i + 2) & m)];

	if (a->stale)
		look_at(a);
	if (b->stale)
		look_at(b);
	if (left > 23 && c->stale)
		look_at(c);
	s->some = view(a->some, b->some, c->some, left) & s->cells;
	s->full = view(a->full, b->full, c->full, left) & s->cells;
	s->high = view(a->high, b->high, c->high, left) & s->cells;
}

/* cells and groups of 8 dots on the screen: cell n has the groups n - 1 and n, or without a scroll only the first */
static inline cells_t of_groups(cells_t g, unsigned f) { return g >> 1 | (f ? g : 0); }
static inline cells_t to_groups(cells_t c, unsigned f) { return (c << 1 | (f ? c : 0)) & p.groups; }

/* the strips of plane A (0) or B (1) in some lines */
static void strips(unsigned which, unsigned y, unsigned end, unsigned scroll, cells_t groups)
{
	static const uint8_t sizes[4] = { 32, 64, 32, 128 };	/* 2 is forbidden (8.16) */
	const unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;	/* in words */
	const unsigned w = sizes[md.vdp.reg[16] & 3], h = sizes[md.vdp.reg[16] >> 4 & 3];
	strip_t *s = &p.strip[which][p.strips[which]];

	while (y < end) {
		unsigned v = ((p.tall ? 2 * y + p.field : y) + scroll) & ((h << (3 + p.tall)) - 1), n, k;
		unsigned x = p.scroll[y] >> (which ? 16 : 0) & 0xffff;

		s->y = (uint8_t)y;
		s->row = p.tall ? v >> 1 & 7 : v & 7;
		s->odd = p.tall && (v & 1) ? 0x400 : 0;
		n = 8u - s->row;
		if (n > end - y)
			n = end - y;
		for (k = 1; k < n && (p.scroll[y + k] >> (which ? 16 : 0) & 0xffff) == x; k++)
			;
		s->rows = (uint8_t)k;
		s->f = x & 7;
		s->names = (uint16_t)(base + ((v >> (3 + p.tall)) * w & 0xfff));
		s->wrap = (uint16_t)(w - 1);
		s->column = (uint16_t)((0u - 1 - (x >> 3)) & (w - 1));
		s->cells = of_groups(groups, s->f);
		look(s);
		y += k;
		s++;
	}
	p.strips[which] = (unsigned)(s - p.strip[which]);
}
static void window_strips(unsigned y, unsigned end, cells_t groups)
{
	const unsigned table = p.h40 ? (md.vdp.reg[3] & 0x3cu) << 9 : (md.vdp.reg[3] & 0x3eu) << 9;
	strip_t *s = &p.strip[2][p.strips[2]];

	while (y < end) {
		unsigned n = 8u - (y & 7);

		if (n > end - y)
			n = end - y;
		*s = (strip_t){ .y = (uint8_t)y, .rows = (uint8_t)n, .row = y & 7, .f = 0, .odd = p.tall && p.field ? 0x400 : 0,
				.names = (uint16_t)(table + (y >> 3) * (p.h40 ? 64 : 32)), .wrap = p.h40 ? 63 : 31,
				.column = p.h40 ? 63 : 31, .cells = groups >> 1 };
		look(s);
		y += n;
		s++;
	}
	p.strips[2] = (unsigned)(s - p.strip[2]);
}

/* cells of one plane against those of another one, which lie g and f dots to the right.  All cells beside the picture count as covered */
static inline cells_t covered(cells_t c, unsigned g, unsigned f)
{
	c |= ~p.cells | (g ? 0 : BIT(0));
	return g == f ? c : g < f ? c & (c << 1 | 1) : c & (c >> 1 | BIT(0));
}
static inline cells_t touching(cells_t c, unsigned g, unsigned f)
{
	return g == f ? c : g < f ? c | c << 1 : c | c >> 1;
}
/* the cells of a strip that have to be painted; and they were */
static cells_t needed(const strip_t *s)
{
	cells_t g = 0;

	if (p.all)
		return s->cells;
	for (unsigned y = s->y; y < s->y + s->rows; y++)
		g |= p.need[y];
	return of_groups(g, s->f) & s->cells;
}
static void add(cells_t *to, unsigned y, unsigned rows, cells_t groups)
{
	while (rows--)
		to[y++] |= groups;
}

/* ---------------------------------------------------------------- cells: the inner loops */

/* cells without holes, or those at the bottom, where a hole shows the backdrop */
static void draw_full(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light)
{
	unsigned row = s->row + y - s->y;

	for (unsigned n = 0; c; n++, c <<= 1) {
		if (!(c >> 63))
			continue;
		unsigned e = md.vram[s->names + ((s->column + n) & s->wrap)];
		const uint32_t *from = pattern((e & p.names_mask) | s->odd) + row, *two = pairs[light][e >> 13 & 3];

		for (unsigned r = 0; r < rows; r++) {
			uint16_t *to = dot(y + r, (int)(8 * n + s->f) - 8);
			uint32_t w = from[r] >> 8 & 0x00ff00ff, v = from[r] & 0x00ff00ff, d[4];

			d[0] = two[w & 255], d[1] = two[v & 255], d[2] = two[w >> 16], d[3] = two[v >> 16];
			memcpy(to, d, 16);
		}
	}
}
static void draw_dots(uint16_t *to, const uint32_t *from, unsigned rows, const uint32_t *two)
{
	for (; rows--; from++, to += WIDE) {
		uint32_t w = *from >> 16 | *from << 16;

		for (unsigned i = 0; i < 8; i++, w <<= 4)
			if (w >> 28)
				to[i] = (uint16_t)(two[w >> 28] >> 16);
	}
}
/* cells with holes */
static void draw_part(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light)
{
	unsigned row = s->row + y - s->y;

	for (unsigned n = 0; c; n++, c <<= 1) {
		if (!(c >> 63))
			continue;
		unsigned e = md.vram[s->names + ((s->column + n) & s->wrap)];

		draw_dots(dot(y, (int)(8 * n + s->f) - 8), pattern((e & p.names_mask) | s->odd) + row, rows,
			  pairs[light][e >> 13 & 3]);
	}
}

/* ---------------------------------------------------------------- the passes */

/* the strips that share lines with these */
#define WITH(o, k, at, line, count) for (strip_t *o = at; o < &p.strip[k][p.strips[k]] && o->y < (line) + (count); o++) \
		if (o->y + o->rows > (line))

static void draw(const strip_t *s, cells_t c, unsigned y, unsigned rows)
{
	if (c & s->full)
		draw_full(s, c & s->full, y, rows, NORMAL);
	if (c & ~s->full)
		draw_part(s, c & ~s->full, y, rows, NORMAL);
	if (!p.all)
		add(p.need, y, rows, to_groups(c, s->f));
}

/* at the bottom B, all of it but what is hidden by the others */
static void paint_b(void)
{
	strip_t *a = p.strip[0], *w = p.strip[2];

	for (strip_t *b = p.strip[1]; b < &p.strip[1][p.strips[1]]; b++) {
		cells_t c = needed(b), all = ~0ull, high = ~0ull;

		if (!c)
			continue;
		while (a < &p.strip[0][p.strips[0]] && a->y + a->rows <= b->y)
			a++;
		while (w < &p.strip[2][p.strips[2]] && w->y + w->rows <= b->y)
			w++;
		WITH(s, 0, a, b->y, b->rows) {
			all &= covered(s->full | ~s->cells, s->f, b->f);
			high &= covered((s->full & s->high) | ~s->cells, s->f, b->f);
		}
		WITH(s, 2, w, b->y, b->rows) {
			all &= covered(s->full | ~s->cells, s->f, b->f);
			high &= covered((s->full & s->high) | ~s->cells, s->f, b->f);
		}
		c &= ~(high | (all & ~b->high));
		if (!c)
			continue;
		draw_full(b, c, b->y, b->rows, NORMAL);
		if (!p.all)
			add(p.need, b->y, b->rows, to_groups(c, b->f));
	}
}

/* a cell of A that reaches under the window: only the dots beside it */
static void draw_edge(const strip_t *s, unsigned n, unsigned left)
{
	static uint32_t dots[8];
	unsigned e = md.vram[s->names + ((s->column + n) & s->wrap)];
	const uint32_t *from = pattern((e & p.names_mask) | s->odd);
	uint32_t keep = ~0u << 4 * s->f;		/* the first 8 - f dots, the left one on top */

	if (!left)
		keep = ~keep;
	keep = keep >> 16 | keep << 16;
	for (unsigned i = 0; i < 8; i++)
		dots[i] = from[i] & keep;
	draw_dots(dot(s->y, (int)(8 * n + s->f) - 8), dots + s->row, s->rows, pairs[NORMAL][e >> 13 & 3]);
}

/* A or the window over it.  edge: a cell that is not all there, 0 if there is none */
static void paint_a(unsigned which, unsigned edge, unsigned left)
{
	strip_t *first = p.strip[1];

	for (strip_t *a = p.strip[which]; a < &p.strip[which][p.strips[which]]; a++) {
		cells_t c = needed(a) & a->some, over = 0, hidden = ~0ull, low;

		if (!c)
			continue;
		while (first < &p.strip[1][p.strips[1]] && first->y + first->rows <= a->y)
			first++;
		WITH(b, 1, first, a->y, a->rows) {
			over |= touching(b->high & b->some, b->f, a->f);
			hidden &= covered(b->high & b->full, b->f, a->f);
		}
		c &= ~(hidden & ~a->high);
		if (edge && a->f && (c & BIT(edge))) {
			c &= ~BIT(edge);
			draw_edge(a, edge, left);
			if (!p.all)
				add(p.need, a->y, a->rows, to_groups(BIT(edge), a->f));
			if (over & BIT(edge))		/* B in front: this is rare */
				add(p.slow, a->y, a->rows, to_groups(BIT(edge), a->f));
		}
		low = c & ~a->high;
		if (!(over & low)) {
			draw(a, c, a->y, a->rows);
			continue;
		}
		draw(a, low, a->y, a->rows);
		WITH(b, 1, first, a->y, a->rows) {
			cells_t again = b->high & b->some & touching(low, a->f, b->f);
			unsigned y = a->y > b->y ? a->y : b->y;
			unsigned end = a->y + a->rows < b->y + b->rows ? a->y + a->rows : b->y + b->rows;

			draw(b, again, y, end - y);
			if (~a->cells & p.cells)	/* it may reach over the edge of the window */
				add(p.slow, y, end - y, to_groups(again, b->f));
		}
		c = needed(a) & a->some & a->high & ~(edge && a->f ? BIT(edge) : 0);
		draw(a, c, a->y, a->rows);
	}
}

/* ---------------------------------------------------------------- sprites */

static cells_t item_groups(const item_t *t)
{
	int from = t->x >> 3, end = (t->x + 8 * t->w + 7) >> 3;

	if (from < 0)
		from = 0;
	return FROM(from) & ~(end > 63 ? 0 : FROM(end)) & p.groups;
}
/* some lines of a sprite, w cells of it */
static void draw_item(const item_t *t, unsigned y, unsigned end, unsigned w)
{
	const uint32_t *two = pairs[NORMAL][t->entry >> 13 & 3];
	const int width = p.h40 ? 320 : 256;

	while (y < end) {
		unsigned row = (unsigned)((int)y - t->top) & 7, rows = 8 - row;

		if (rows > end - y)
			rows = end - y;
		for (unsigned c = 0; c < w; c++) {
			int x = t->x + 8 * (int)c;

			if (x > -8 && x < width)
				draw_dots(dot(y, x), pattern(item_id(t, c, y)) + row, rows, two);
		}
		y += rows;
	}
}
static void paint_items(unsigned y, unsigned end, unsigned under)
{
	for (unsigned k = p.items; k--; ) {
		const item_t *t = &p.item[k];
		unsigned from = t->y > y ? t->y : y, to = t->end < end ? t->end : end, n;
		cells_t g;

		if (from >= to || (t->flags & UNDER) != under)
			continue;
		g = item_groups(t);
		for (; from < to; from = n) {
			unsigned most = p.cut[from] >> 3, w = k < most ? t->w : k == most ? p.cut[from] & 7 : 0;

			for (n = from + 1; n < to && p.cut[n] == p.cut[from]; n++)
				;
			if (!p.all) {
				while (from < n && !(p.need[from] & g))
					from++;
				while (from < n && !(p.need[n - 1] & g))
					n--;
			}
			if (w && from < n) {
				draw_item(t, from, n, w);
				if (!p.all)
					add(p.need, from, n - from, g);
				if (under)
					add(p.touched, from, n - from, g);
			} 
			if (from == n)
				n++;
		}
	}
}
/* Sprites without priority under cells with it.  Those cells are painted again.  Gives back if there are any */
static int find_under(unsigned y, unsigned end)
{
	int some = 0;

	for (unsigned k = 0; k < p.items; k++) {
		item_t *t = &p.item[k];
		cells_t g;

		t->flags &= (uint8_t)~UNDER;
		if (t->end <= y || t->y >= end || (t->entry & 0x8000))
			continue;
		g = item_groups(t);
		for (unsigned j = 0; j < 3; j++)
			for (strip_t *s = p.strip[j]; s < &p.strip[j][p.strips[j]] && s->y < t->end; s++)
				if (s->y + s->rows > t->y && (to_groups(s->some & s->high, s->f) & g))
					t->flags |= UNDER;
		for (unsigned i = 0; i < k && !(t->flags & UNDER); i++) {
			const item_t *o = &p.item[i];

			if ((o->flags & UNDER) && t->x < o->x + 8 * o->w && o->x < t->x + 8 * t->w && t->y < o->end &&
			    o->y < t->end)
				t->flags |= UNDER;
		}
		some |= t->flags & UNDER;
	}
	if (some)			/* one with priority behind one without: the first counts (10.10) */
		for (unsigned k = 1; k < p.items; k++) {
			const item_t *t = &p.item[k];

			if (!(t->flags & UNDER))
				for (unsigned i = 0; i < k; i++) {
					const item_t *o = &p.item[i];
					unsigned from = t->y > o->y ? t->y : o->y, to = t->end < o->end ? t->end : o->end;

					if (from < y)
						from = y;
					if (to > end)
						to = end;
					if ((o->flags & UNDER) && from < to && t->x < o->x + 8 * o->w && o->x < t->x + 8 * t->w)
						add(p.slow, from, to - from, item_groups(t) & item_groups(o));
				}
		}
	return some;
}
static void paint_sprites(unsigned y, unsigned end)
{
	if (find_under(y, end)) {
		memset(&p.touched[y], 0, (end - y) * sizeof(*p.touched));
		paint_items(y, end, UNDER);
		for (unsigned j = 1; j < 4; j++)		/* B, A, window */
			for (strip_t *s = p.strip[j % 3]; s < &p.strip[j % 3][p.strips[j % 3]]; s++) {
				cells_t g = 0, c;

				for (unsigned i = s->y; i < s->y + s->rows; i++)
					g |= p.touched[i];
				c = of_groups(g, s->f) & s->some & s->high;
				if (!c)
					continue;
				draw(s, c, s->y, s->rows);
				g = to_groups(c, s->f);
				add(p.touched, s->y, s->rows, g);
				if (~s->cells & p.cells)
					add(p.slow, s->y, s->rows, g);
			}
	}
	paint_items(y, end, 0);
}

/* ---------------------------------------------------------------- dot by dot: what is too rare for a way of its own
 *
 * The three layers of some dots as bytes: bit 7 priority, bits 5-4 palette, bits 3-0 code
 */
static void slow_cell(uint8_t *to, unsigned e, unsigned odd, unsigned row)
{
	uint32_t w = pattern((e & p.names_mask) | odd)[row];
	uint8_t look = (uint8_t)((e >> 8 & 0x80) | (e >> 9 & 0x30));

	w = w >> 16 | w << 16;
	for (unsigned i = 0; i < 8; i++, w <<= 4)
		to[i] = (uint8_t)(look | w >> 28);
}
static void slow_plane(uint8_t *line, unsigned which, unsigned y)
{
	static const uint8_t sizes[4] = { 32, 64, 32, 128 };
	const unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;
	const unsigned w = sizes[md.vdp.reg[16] & 3], h = sizes[md.vdp.reg[16] >> 4 & 3];
	const unsigned x = p.scroll[y] >> (which ? 16 : 0) & 0xffff;
	const uint16_t *vs = md.vdp.vsram;

	for (int n = -1; n < (p.h40 ? 20 : 16); n++) {		/* pairs of cells (8.13, 8.14) */
		unsigned v = !(md.vdp.reg[11] & 4) ? vs[which] : n < 0 ? p.h40 ? vs[38] & vs[39] : 0 : vs[2 * n + (int)which];
		unsigned column = 2 * ((unsigned)n - (x >> 4));

		v = (v + (p.tall ? 2 * y + p.field : y)) & ((h << (3 + p.tall)) - 1);
		for (unsigned i = 0; i < 2; i++)
			slow_cell(line + 16 * (n + 1) + (x & 15) + 8 * i,
				  md.vram[base + (((v >> (3 + p.tall)) * w + ((column + i) & (w - 1))) & 0xfff)],
				  p.tall && (v & 1) ? 0x400 : 0, p.tall ? v >> 1 & 7 : v & 7);
	}
}
static void slow(unsigned y, cells_t groups)
{
	uint8_t a[16 + 320 + 32], b[16 + 320 + 32], s[8 + 320 + 32];
	const unsigned width = p.h40 ? 320 : 256, most = p.cut[y] >> 3, shading = md.vdp.reg[12] & 8;
	unsigned across = md.vdp.reg[17], down = md.vdp.reg[18], edge = (across & 31) * 16, from = 0, to = width;

	slow_plane(a, 0, y);
	slow_plane(b, 1, y);
	if (edge > width)
		edge = width;
	if (down & 0x80 ? y < (down & 31) * 8 : y >= (down & 31) * 8) {
		if (across & 0x80)
			from = edge;
		else
			to = edge;
	}
	for (unsigned x = from; x < to; x += 8)
		slow_cell(a + 16 + x, md.vram[(p.h40 ? (md.vdp.reg[3] & 0x3cu) << 9 : (md.vdp.reg[3] & 0x3eu) << 9) +
				  (y >> 3) * (p.h40 ? 64 : 32) + x / 8], p.tall && p.field ? 0x400 : 0, y & 7);
	memset(s, 0, sizeof(s));
	for (unsigned k = 0; k < p.items && k <= most; k++) {
		const item_t *t = &p.item[k];
		unsigned w = k == most ? p.cut[y] & 7 : t->w;

		if (y < t->y || y >= t->end)
			continue;
		for (unsigned c = 0; c < w; c++) {
			int x = t->x + 8 * (int)c;
			uint8_t cell[8];

			if (x <= -8 || x >= (int)width)
				continue;
			slow_cell(cell, (t->entry & 0xe000u) | item_id(t, c, y), item_id(t, c, y) & 0x400,
				  (unsigned)((int)y - t->top) & 7);
			for (unsigned i = 0; i < 8; i++)
				if ((cell[i] & 15) && !(s[8 + x + (int)i] & 15))
					s[8 + x + (int)i] = cell[i];
		}
	}
	for (unsigned x = 0; x < width; x++) {
		uint8_t da = a[16 + x], db = b[16 + x], ds = s[8 + x], top = 0;
		unsigned light = shading && !((da | db) & 0x80) ? SHADOW : NORMAL;

		if (!(groups << x / 8 >> 63))
			continue;
		if (db & 15)
			top = db;
		if ((da & 15) && (da & 0x80) >= (top & 0x80))
			top = da;
		if ((ds & 15) && (ds & 0x80) >= (top & 0x80)) {
			if (shading && (ds & 0x3f) == 0x3e)
				light = light == SHADOW ? NORMAL : HIGHLIGHT;
			else if (shading && (ds & 0x3f) == 0x3f)
				light = SHADOW;
			else {
				top = ds;
				if ((ds & 0x80) || (ds & 15) == 14)
					light = NORMAL;
			}
		}
		*dot(y, (int)x) = colours[light][top & 15 ? top & 0x3f : 0];
	}
}

/* ---------------------------------------------------------------- the picture */

static void fill(unsigned y, unsigned end, unsigned x, unsigned to, uint16_t c)
{
	for (; y < end; y++)
		for (unsigned i = x; i < to; i++)
			*dot(y, (int)i) = c;
}

/* lines in which nothing changes but the horizontal scroll */
static void segment(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;
	const unsigned width = r[12] & 1 ? 320 : 256;
	unsigned edge = (r[17] & 31) * 16, from, to;
	cells_t beside, under;

	set_colours(NORMAL);
	if (!(r[1] & 0x40)) {
		fill(y, end, 0, p.width, colours[NORMAL][0]);
		return;
	}
	p.h40 = r[12] & 1;
	p.groups = p.h40 ? ~FROM(40) : ~FROM(32);
	p.cells = p.h40 ? ~FROM(41) : ~FROM(33);
	p.names_mask = p.tall ? 0x1bff : 0x1fff;
	p.all = 1;
	memset(&p.slow[y], 0, (end - y) * sizeof(*p.slow));
	if ((r[12] & 8) || (r[11] & 4)) {
		if (r[12] & 8) {
			set_colours(SHADOW);
			set_colours(HIGHLIGHT);
		}
		for (unsigned i = y; i < end; i++)
			p.slow[i] = p.groups;
	} else {
		/* the lines that the window has for itself (9.4), and beside it */
		p.strips[0] = p.strips[1] = p.strips[2] = 0;
		strips(1, y, end, md.vdp.vsram[1], p.groups);
		from = (r[18] & 31) * 8u;
		from = from < y ? y : from > end ? end : from;
		to = r[18] & 0x80 ? end : from;
		if (r[18] & 0x80 ? from < to : y < from)
			window_strips(r[18] & 0x80 ? from : y, r[18] & 0x80 ? end : from, p.groups);
		if (r[18] & 0x80)
			to = from, from = y;
		else
			to = end;
		if (edge > width)
			edge = width;
		beside = r[17] & 0x80 ? FROM(edge / 8) & p.groups : p.groups & ~FROM(edge / 8);	/* the window's part */
		under = p.groups & ~beside;
		if (from < to) {
			if (under)
				strips(0, from, to, md.vdp.vsram[0], under);
			if (beside)
				window_strips(from, to, beside);
			if (p.strips[2] > 1 && p.strip[2][0].y > p.strip[2][p.strips[2] - 1].y) {
				/* the lower part came first: put them in order */
				strip_t tmp[2 * 32];
				unsigned k = 0, n = p.strips[2];

				while (p.strip[2][k].y >= p.strip[2][0].y)
					k++;
				memcpy(tmp, p.strip[2], k * sizeof(*tmp));
				memmove(p.strip[2], &p.strip[2][k], (n - k) * sizeof(*tmp));
				memcpy(&p.strip[2][n - k], tmp, k * sizeof(*tmp));
			}
		}
		paint_b();
		paint_a(0, under && beside ? edge / 8 : 0, r[17] & 0x80);
		paint_a(2, 0, 0);
		paint_sprites(y, end);
	}
	for (unsigned i = y; i < end; i++)
		if (p.slow[i])
			slow(i, p.slow[i]);
	if (r[0] & 0x20)						/* 11.9 */
		fill(y, end, 0, 8, colours[NORMAL][0]);
	if (width < p.width)
		fill(y, end, width, p.width, colours[NORMAL][0]);
}

static void swap(change_t *c)
{
	unsigned i = c->what & 0xff, v = c->value;

	if (c->what < REG) {
		c->value = md.vram[c->what];
		md.vram[c->what] = (uint16_t)v;
		changed(c->what, c->what + 1u);
	} else if (c->what < CRAM) {
		c->value = md.vdp.reg[i];
		md.vdp.reg[i] = (uint8_t)v;
	} else if (c->what < VSRAM) {
		c->value = md.vdp.cram[i];
		md.vdp.cram[i] = (uint16_t)v;
	} else {
		c->value = md.vdp.vsram[i];
		md.vdp.vsram[i] = (uint16_t)v;
	}
}

/* all noted lines */
static void paint(void)
{
	unsigned y = p.from, i = p.changes;

	if (p.from == p.to)
		return;
	sprites_to(p.to, p.to);
	flags_to(p.to);
	if (!p.blind) {
		while (i)				/* back to the first line */
			swap(&p.change[--i]);
		while (y < p.to) {
			unsigned end = p.to;

			while (i < p.changes && p.change[i].line <= y)
				swap(&p.change[i++]);
			if (i < p.changes && p.change[i].line < end)
				end = p.change[i].line;
			take_ranges();
			segment(y, end);
			y = end;
		}
		while (i < p.changes)
			swap(&p.change[i++]);
	}
	p.changes = 0;
	p.from = p.to;
}

/* ---------------------------------------------------------------- what vdp.c says */

void picture_line(unsigned y)
{
	if (!y || y != p.to || p.blind != md_blind) {
		paint();
		p.blind = md_blind;
		if (!y || y != p.to) {			/* a new picture, or a state came */
			p.from = p.to = p.first = p.sprites_to = p.flags_to = (uint16_t)y;
			p.items = p.narrow = 0;
			p.masked = y ? md.vdp.masked : 0;
			p.field = md.vdp.field;
			p.width = md_width;
		}
	}
	if (md_width != p.width) {			/* vdp.c made the lines above black at the right */
		paint();
		if (md_width > p.width && !md_blind)
			for (unsigned i = 0; i < y; i++)
				memset(&md_picture[i][p.width], 0, (md_width - p.width) * sizeof(**md_picture));
		p.width = md_width;
	}
	memcpy(&p.scroll[y], md.vdp.scroll, sizeof(p.scroll[y]));
	p.to = (uint16_t)(y + 1);
}

static void note(unsigned what, unsigned value)
{
	if (p.changes == CHANGES)
		paint();
	if (p.from != p.to)
		p.change[p.changes++] = (change_t){ p.to, (uint16_t)what, (uint16_t)value };
}
/* before something changes that decides about the sprites of the lines to come */
static void before_sprites(void)
{
	if (p.from != p.to)
		sprites_to(p.to, p.to);
	if (p.sprites_to > p.to) {			/* we have looked too far ahead */
		for (unsigned k = p.last_items; k < p.items; k++) {
			item_t *t = &p.item[k];

			if (t->end > p.to)
				t->end = t->y > p.to ? t->y : (uint8_t)p.to;
		}
		p.sprites_to = p.to;
	}
	if (p.items > ITEMS - 80)
		paint();
	if (p.from == p.to)
		p.items = 0;
}

void painter_register(unsigned r, uint8_t value)
{
	unsigned other = value ^ md.vdp.reg[r];

	if (!other || (p.from == p.to && p.sprites_to <= p.to))
		return;
	if (r == 5 || (r == 1 && (other & 0x40)) || (r == 12 && (other & 7)))
		before_sprites();
	note(REG | r, md.vdp.reg[r]);
}
void painter_colour(unsigned i, uint16_t value)
{
	if (p.from != p.to && value != md.vdp.cram[i])
		note(CRAM | i, md.vdp.cram[i]);
}
void painter_vscroll(unsigned i, uint16_t value)
{
	if (p.from != p.to && value != md.vdp.vsram[i])
		note(VSRAM | i, md.vdp.vsram[i]);
}
static void range(unsigned at, unsigned end)
{
	if (p.ranges && p.range[p.ranges - 1].end == at)
		p.range[p.ranges - 1].end = (uint16_t)end;
	else if (p.ranges == RANGES)
		p.all_changed = 1;
	else {
		p.range[p.ranges].at = (uint16_t)at;
		p.range[p.ranges++].end = (uint16_t)end;
	}
}
void painter_vram(unsigned at, unsigned n)
{
	if (at + n > 0x8000) {
		painter_vram(0, at + n - 0x8000);
		n = 0x8000 - at;
	}
	if (p.from != p.to || p.sprites_to > p.to) {
		const unsigned h40 = md.vdp.reg[12] & 1, table = (md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8;

		if (at < table + (h40 ? 80 * 4 : 64 * 4) && at + n > table)
			before_sprites();
		if (p.changes + n > CHANGES)
			paint();
		if (p.from != p.to)
			for (unsigned i = at; i < at + n; i++)
				p.change[p.changes++] = (change_t){ p.to, (uint16_t)i, md.vram[i] };
	}
	range(at, at + n);
}
void painter_flags(void)
{
	if (p.flags_to < p.to) {
		sprites_to(p.to, md.vdp.lines > p.to ? md.vdp.lines : p.to);
		flags_to(p.to);
	}
}
void painter_finish(void)
{
	paint();
	if (p.first != p.to)
		md.vdp.masked = (uint8_t)masked_after(p.to - 1u);
}
void painter_loaded(void)
{
	p.from = p.to = p.first = p.sprites_to = p.flags_to = 0xffff;	/* no line is noted */
	p.changes = p.items = 0;
	p.all_changed = 1;
}
