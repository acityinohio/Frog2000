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
#define ALL (~0ull)

enum { WIDE = sizeof(*md_picture) / 2 };
enum { CHANGES = 1024, RANGES = 128, ITEMS = 512, STRIPS = LINES_MOST + 32, STATES = 40 };
enum { NORMAL, SHADOW, SPRITE_SHADOW, HIGHLIGHT };	/* SPRITE_SHADOW: colour 14 of a palette does not become dark */
enum { USED_UP = 1, DARK = 2 };		/* md.vdp.masked */

/* ---------------------------------------------------------------- what is noted */

/* something that changed while lines wait to be painted: from this line on.  Who goes back and forth in time swaps it */
typedef struct { uint16_t line, what, value; } change_t;
enum { REG = 0x8000, CRAM = 0x8100, VSRAM = 0x8200 };	/* below: a word of VRAM */

/* a sprite of the list, in some lines */
typedef struct {
	cells_t groups;			/* where it is on the screen, by 8 dots */
	uint32_t uses;			/* as look_t.uses */
	int16_t x, top;			/* on the screen */
	uint8_t y, end;			/* only the lines y <= line < end */
	uint8_t w, h;			/* cells */
	uint16_t entry;
	uint8_t odd;			/* interlace mode 2: its first row is not seen in this field */
	uint8_t tall;			/* interlace mode 2 */
} item_t;

/* a line of the sprites: cells and sprites that are found, so that the upper bit of 8 says that there are enough */
enum { CELLS_FULL = 0x80, ONE_MORE = 0x100, PLACES_FULL = 0x8000, BEFORE = 0x10000, OVER = 0x20000, AT_0 = 0x40000,
	MAY_HIT = 0x80000, IS_DARK = 0x100000, IS_H40 = 0x200000 };

typedef struct {
	uint8_t y, rows, row, f;	/* so many lines from y on show the cells from this row on, f dots to the right */
	uint16_t names, column, wrap;	/* their names: a line of the table, the column of cell 0, columns - 1 */
	uint16_t odd;			/* interlace mode 2: 0x400 for the odd rows */
	cells_t groups, cells;		/* those that belong to it: by 8 dots of the screen, cells */
	cells_t some, full, flat, high;	/* not empty; without a hole; all dots alike, or empty; with priority */
} strip_t;

/* 32 names of a table: as in strip_t */
typedef struct {
	uint32_t some, full, flat, high;
	uint32_t uses;			/* a bit for each 2 KiB of patterns that these names are from */
	uint32_t fresh, picture;	/* those that are new in this picture */
	uint32_t turn;			/* as of this turn; 0: the names have changed */
} look_t;
enum { NEVER = 255 };

/* what a line was painted with, beside its scroll, its cells and its sprites */
typedef struct {
	uint16_t y, end;
	uint8_t reg[12];		/* the last two as the names below say */
	uint16_t cram[64], vsram[64];
} state_t;
enum { STATE_COLUMNS = 10, STATE_FIELD };

static struct {
	uint16_t from, first;		/* the lines from <= y < painter_due.to are noted, and not painted; the first of this picture */
	uint16_t sprites_to;		/* the lines before it have their sprites */
	uint16_t changes, ranges;
	uint16_t items, last_items;	/* and those that the last look at the list found */
	uint16_t width;			/* of the picture at the first line noted */
	uint8_t blind, masked, field;	/* md_blind; md.vdp.masked before the first line; md.vdp.field */
	uint8_t tall;			/* interlace mode 2: the patterns are made for that */
	uint8_t all_changed;		/* VRAM: more than fits into the list */
	uint8_t any_cut, shown_any_cut;	/* cut[] says something */
	uint8_t breaks;			/* all of break_at[] */
	/* for the lines that are painted */
	uint8_t shading;
	uint8_t whole;			/* all of them are painted from side to side */
	uint8_t h40;
	uint8_t some_high[3];		/* a strip has cells with priority */
	uint8_t edge, edge_left;	/* the cell of A that the window covers in part, if there is one; A is at the left of it */
	uint8_t wait_at;		/* from this line on something in VRAM is used that has changed before it */
	uint16_t names_mask;		/* of a name: what chooses the pattern */
	uint32_t picture, turn;		/* the pictures, and the times that the memories were another, are counted */
	uint32_t news, news_planes;	/* as look_t.uses: patterns that have changed since they were painted; and names have them */
	uint32_t planes_turn;		/* what was looked at before this turn: names may have patterns that are new since */
	uint32_t waiting;		/* as look_t.uses: patterns that change in a line to come */
	cells_t cells, groups;		/* a line has these */
	unsigned strips[3];
	/* what the lines of the last picture were painted with, 0 <= y < shown_to */
	uint16_t shown_to, shown_items, shown_width, states;
	uint8_t shown_state;		/* which half of state[] */
	uint8_t break_at[LINES_MOST];	/* not 0: something else than VRAM changes at this line */
	uint32_t line[LINES_MOST];	/* the sprites of a line */
	uint32_t shown_scroll[LINES_MOST];
	uint16_t cut[LINES_MOST];	/* the first one that is not all there, times 8, and how many of its cells are */
	uint16_t shown_cut[LINES_MOST];
	cells_t need[LINES_MOST];	/* what has to be painted, by 8 dots */
	cells_t slow[LINES_MOST];	/* what has to be painted dot by dot */
	cells_t moved[LINES_MOST];	/* where sprites are another than they were */
	cells_t touched[LINES_MOST];
	cells_t bright[LINES_MOST];	/* shading: groups of 8 dots that are not in the shadow */
	cells_t dark[LINES_MOST];	/* and those that are */
	strip_t strip[3][STRIPS];
	strip_t *seen[3];		/* the same, or if pairs of cells are scrolled by themselves: a line of all of them */
	unsigned seens[3];
	strip_t line_seen[2][LINES_MOST];
	item_t item[ITEMS], shown_item[ITEMS];
	uint8_t under[ITEMS];		/* a sprite without priority under cells with it */
	state_t state[2][STATES];
	uint32_t new_pattern[64];	/* a bit for each 32 bytes of VRAM: as news */
	uint8_t wait_pattern[0x800], wait_names[0x400];	/* the next line at which these 32 bytes, 32 names change, or NEVER */
	struct { uint16_t at, end; } range[RANGES];	/* words of VRAM that were written */
	change_t change[CHANGES];
} p;

struct painter_due painter_due;
struct md_shown md_shown __attribute__((aligned(16)));
static uint32_t pairs[3][4][256] __attribute__((aligned(1024)));	/* two dots for each byte of a pattern */
static uint16_t colours[4][64];
static uint8_t kind[0x2000];		/* of a pattern: see make() */
static uint32_t made[0x2000][8] __attribute__((aligned(16)));	/* patterns that are turned */
static look_t looks[0x400] __attribute__((aligned(32)));

#define scroll_of painter_due.scroll
#define TO painter_due.to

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
static inline unsigned kind_of(unsigned id) { return kind[id] ? kind[id] : make(id); }
/* its rows.  Its kind has to be known */
static inline const uint32_t *rows_of(unsigned id)
{
	return p.tall || (id & 0x1800) ? made[id] : (const uint32_t *)(const void *)&md.vram[id << 4];
}

/* these words of VRAM have changed, or will */
static void changed(unsigned at, unsigned end)
{
	for (unsigned i = at >> 5; i <= (end - 1) >> 5; i++) {
		look_t *l = &looks[i];
		uint32_t m = ~0u;

		if (l->picture != p.picture)
			l->fresh = 0, l->picture = p.picture;
		if (i == at >> 5)
			m = ~0u >> (at & 31);
		if (i == (end - 1) >> 5)
			m &= ~0u << (31 - ((end - 1) & 31));
		l->fresh |= m;
		l->turn = 0;
	}
	for (unsigned i = at >> 4; i <= (end - 1) >> 4; i++) {
		const unsigned step = p.tall ? 0x400 : 0x800;
		unsigned used = 0;

		for (unsigned k = p.tall ? i >> 1 : i; k < 0x2000; k += step) {
			used |= kind[k];
			kind[k] = 0;
		}
		p.new_pattern[i >> 5] |= 1u << (i & 31);
		p.news |= 1u << (i >> 6);
		if (used & IN_USE)
			p.news_planes |= 1u << (i >> 6);
	}
}
static void all_changed(void)
{
	memset(kind, 0, sizeof(kind));
	for (unsigned i = 0; i < 0x400; i++)
		looks[i].turn = 0;
	p.ranges = p.all_changed = 0;
	p.shown_to = 0;
}
/* the patterns and names are as VRAM is now */
static void take_ranges(void)
{
	const unsigned tall = (md.vdp.reg[12] & 6) == 6;

	if (p.all_changed || p.tall != tall) {
		p.tall = (uint8_t)tall;
		all_changed();
	}
	if (p.ranges)
		p.turn++;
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
	p.any_cut = 1;
	if (p.cut[y] == 0xffff)
		p.cut[y] = (uint16_t)(item << 3 | cells);
}

static inline int boxes_meet(const item_t *a, const item_t *b)
{
	return a->x < b->x + 8 * b->w && b->x < a->x + 8 * a->w && a->y < b->end && b->y < a->end;
}
/* does the box of this new one touch one before it?  Most do not come near one */
static void find_meeting(cells_t *there, const item_t *t, unsigned n)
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
		const item_t *o = &p.item[k];

		if (boxes_meet(t, o))
			for (unsigned y = t->y > o->y ? t->y : o->y; y < t->end && y < o->end; y++)
				p.line[y] |= MAY_HIT;
	}
}

/* the sprites of the lines from <= y < end by the list as it is now */
static void scan(unsigned from, unsigned end)
{
	const unsigned h40 = md.vdp.reg[12] & 1, tall = (md.vdp.reg[12] & 6) == 6;
	const unsigned most = h40 ? 80 : 64, width = h40 ? 320 : 256;
	const uint32_t empty = h40 ? IS_H40 | (128 - 20) << 8 | (128 - 40) : (128 - 16) << 8 | (128 - 32);
	const uint16_t *entry = &md.vram[(md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8];
	unsigned before = !from ? 0 : from == p.first ? p.masked : masked_after(from - 1);
	cells_t there[LINES_MOST / 8 + 1] = { 0 };	/* where there is a sprite already, by 8 lines */
	unsigned y, at_0 = 0, n = p.items;

	p.last_items = p.items;
	p.sprites_to = (uint16_t)end;
	if (!(md.vdp.reg[1] & 0x40)) {
		for (y = from; y < end; y++)
			p.line[y] = IS_DARK, p.cut[y] = 0;
		p.any_cut = 1;
		return;
	}
	for (y = from; y < end; y++)
		p.line[y] = empty, p.cut[y] = 0xffff;
	if (before & DARK) {				/* nobody has looked for the sprites of this line (10.21) */
		p.cut[from++] = 0;
		p.any_cut = 1;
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

				const int left = (int)x - 128, first = left >> 3, last = (left + 8 * (int)w + 7) >> 3;
				const unsigned e = entry[4 * s + 2], n0 = (e & (tall ? 0x3ff : 0x7ff)) << tall;

				t->groups = FROM(first < 0 ? 0 : first) & ~FROM(last);
				t->uses = 1u << (n0 >> 6) | 1u << ((n0 + (w * h << tall) - 1) >> 6 & 31);
				t->x = (int16_t)left, t->top = (int16_t)top;
				t->y = (uint8_t)a, t->end = (uint8_t)b, t->w = (uint8_t)w, t->h = (uint8_t)h;
				t->entry = (uint16_t)e;
				t->odd = tall && ((own[0] ^ p.field) & 1);
				t->tall = (uint8_t)tall;
				find_meeting(there, t, n);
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
				p.cut[y] = 0, p.any_cut = 1;
			before = masked_after(y);
		}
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
			uint32_t v, dots, *to;
			unsigned id;

			if (x <= -8 || x >= (int)width)
				continue;
			id = item_id(t, c, y);
			if (kind_of(id) == FILLED)
				continue;
			v = rows_of(id)[((unsigned)((int)y - t->top)) & 7];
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
/* md.vdp.over and hit for all lines that are noted.  The patterns are still as they were for them */
void painter_flags_to(void)
{
	const unsigned to = TO;

	if (p.sprites_to < to)			/* at once for the lines to come: most often the list stays as it is */
		scan(p.sprites_to, md.vdp.lines >= to ? md.vdp.lines : LINES_MOST);
	for (unsigned y = painter_due.flags_to; y < to; y++) {
		uint32_t l = p.line[y];

		if (l & OVER)
			md.vdp.over = 1;
		if ((l & MAY_HIT) && !md.vdp.hit) {
			take_ranges();
			if (hit(y, l & IS_H40 ? 320 : 256))
				md.vdp.hit = 1;
		}
	}
	painter_due.flags_to = (uint16_t)to;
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
			uint16_t c = !i ? back : colour(md.vdp.cram[16 * k + i], light != SPRITE_SHADOW ? light : i == 14 ? NORMAL : SHADOW);

			other |= have[i] ^ c;
			have[i] = c;
		}
		if (!other || light == HIGHLIGHT)
			continue;
		for (unsigned i = 0; i < 256; i++)
			pairs[light][k][i] = have[i >> 4] | (uint32_t)have[i & 15] << 16;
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

/* ---------------------------------------------------------------- planes: strips of up to 8 lines that cut the same row of cells */

/* kinds: not empty; without a hole */
static inline unsigned has_some(unsigned k) { return !(k & FILLED) || (k & 15); }
static inline unsigned has_all(unsigned k) { return k & FILLED ? (k & 15) != 0 : k >> 1 & 1; }

static void look_at(look_t *l)
{
	const uint16_t *names = &md.vram[(unsigned)(l - looks) << 5];
	const unsigned mask = p.tall ? 0x3ff : 0x7ff;
	uint32_t some = 0, full = 0, flat = 0, high = 0, uses = 0, fresh = 0;

	for (unsigned i = 0; i < 32; i++) {
		unsigned e = names[i], id = e & p.names_mask, k = kind[id], n = (e & mask) << p.tall;

		if (!k)
			k = make(id);
		kind[id] = (uint8_t)(k | IN_USE);
		some = some << 1 | has_some(k);
		full = full << 1 | has_all(k);
		flat = flat << 1 | k >> 7;
		high = high << 1 | e >> 15;
		uses |= 1u << (n >> 6);
		if (p.tall) {				/* both halves of its rows */
			id |= 0x400;
			k = kind[id];
			if (!k)
				k = make(id);
			kind[id] = (uint8_t)(k | IN_USE);
			some |= has_some(k);
			full &= ~1u | has_all(k);
			flat &= ~1u;
		}
	}
	if (uses & p.news)
		for (unsigned i = 0; i < 32; i++) {
			unsigned n = (names[i] & mask) << p.tall;

			if (p.new_pattern[n >> 5] >> (n & 31) & (p.tall ? 3 : 1))
				fresh |= 0x80000000u >> i;
		}
	if (fresh) {
		if (l->picture != p.picture)
			l->fresh = 0, l->picture = p.picture;
		l->fresh |= fresh;
	}
	l->some = some, l->full = full, l->flat = flat, l->high = high, l->uses = uses;
	l->turn = p.turn;
}
static inline cells_t view(uint32_t a, uint32_t b, uint32_t c, unsigned left)
{
	uint32_t hi = a << left | b >> 1 >> (31 - left), lo = b << left | c >> 1 >> (31 - left);

	return (cells_t)hi << 32 | lo;
}
static unsigned wait_of(const look_t *l)
{
	const uint16_t *names = &md.vram[(unsigned)(l - looks) << 5];
	unsigned first = p.wait_names[l - looks];

	if (l->uses & p.waiting)
		for (unsigned i = 0; i < 32; i++) {
			unsigned n = p.tall ? (names[i] & 0x3ffu) << 1 : names[i] & 0x7ffu;

			if (p.wait_pattern[n] < first)
				first = p.wait_pattern[n];
			if (p.tall && p.wait_pattern[n + 1] < first)
				first = p.wait_pattern[n + 1];
		}
	return first;
}
static inline void see(look_t *l)
{
	if (!l->turn || l->turn < p.planes_turn || ((l->uses & p.news_planes) && l->turn != p.turn))
		look_at(l);
	l->turn = p.turn;
}
/* these lines use something that changes in line at */
static inline void wait(unsigned at, unsigned y, unsigned end)
{
	if (at < y)
		at = y;
	if (at < end && at < p.wait_at)
		p.wait_at = (uint8_t)at;
}
static void look(strip_t *s)
{
	const unsigned m = s->wrap >> 5, i = s->column >> 5, left = s->column & 31;
	look_t *first = &looks[s->names >> 5], *a = first + (i & m), *b = first + ((i + 1) & m), *c = first + ((i + 2) & m);

	see(a);
	see(b);
	if (left > 23)
		see(c);
	s->some = view(a->some, b->some, c->some, left) & s->cells;
	s->full = view(a->full, b->full, c->full, left) & s->cells;
	s->flat = view(a->flat, b->flat, c->flat, left);
	s->high = view(a->high, b->high, c->high, left) & s->cells;
	if (p.breaks & 1) {
		wait(wait_of(a), s->y, s->y + s->rows);
		wait(wait_of(b), s->y, s->y + s->rows);
		if (left > 23)
			wait(wait_of(c), s->y, s->y + s->rows);
	}
	if (!p.whole) {					/* what is new in them */
		uint32_t fa = a->picture == p.picture ? a->fresh : 0, fb = b->picture == p.picture ? b->fresh : 0,
			fc = left > 23 && c->picture == p.picture ? c->fresh : 0;

		if (fa | fb | fc)
			add(p.need, s->y, s->rows, to_groups(view(fa, fb, fc, left) & s->cells, s->f));
	}
}

/* where they have priority it is bright (11.6) */
static void shade(const strip_t *s, unsigned n)
{
	for (; n--; s++) {
		const cells_t g = s->high << 1, bright = (s->f ? g & s->high : g) & s->groups;
		const cells_t dark = ~((s->f ? g | s->high : g) & s->groups);

		for (unsigned y = s->y; y < s->y + s->rows; y++)
			p.bright[y] |= bright, p.dark[y] &= dark;
	}
}

static const uint8_t sizes[4] = { 32, 64, 32, 128 };	/* of a plane.  2 is forbidden (8.16) */

/* The strips of plane A (0) or B (1) in some lines, and of all cells or of the pairs from <= n < end of them (from -1 on) */
static void strips(unsigned which, unsigned y, unsigned end, unsigned scroll, cells_t groups, int first, int behind)
{
	const unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;	/* in words */
	const unsigned w = sizes[md.vdp.reg[16] & 3], h = sizes[md.vdp.reg[16] >> 4 & 3];
	strip_t *s = &p.strip[which][p.strips[which]];

	while (y < end) {
		unsigned v = ((p.tall ? 2 * y + p.field : y) + scroll) & ((h << (3 + p.tall)) - 1), n, k;
		unsigned x = scroll_of[y] >> (which ? 16 : 0) & 0xffff;

		s->y = (uint8_t)y;
		s->row = p.tall ? v >> 1 & 7 : v & 7;
		s->odd = p.tall && (v & 1) ? 0x400 : 0;
		n = 8u - s->row;
		if (n > end - y)
			n = end - y;
		for (k = 1; k < n && (scroll_of[y + k] >> (which ? 16 : 0) & 0xffff) == x; k++)
			;
		s->rows = (uint8_t)k;
		s->f = x & 7;
		s->names = (uint16_t)(base + ((v >> (3 + p.tall)) * w & 0xfff));
		s->wrap = (uint16_t)(w - 1);
		s->column = (uint16_t)((0u - 1 - (x >> 3)) & (w - 1));
		s->groups = groups;
		s->cells = of_groups(groups, s->f);
		if (first < behind) {			/* pair n are the cells 2n + 1 and 2n + 2, or with half a pair more one behind */
			const int from = 2 * first + 1 + (int)(x >> 3 & 1), to = 2 * behind + 1 + (int)(x >> 3 & 1);

			s->cells &= (from < 0 ? ALL : FROM(from)) & ~FROM(to);
		}
		look(s);
		p.some_high[which] |= (s->high & s->some) != 0;
		y += k;
		s++;
	}
	p.strips[which] = (unsigned)(s - p.strip[which]);
}
/* the vertical scroll of a plane for pair n of cells; -1 is the one that looks in at the left (8.7, 8.13, 8.14) */
static unsigned scroll_y(unsigned which, int n)
{
	const uint16_t *v = md.vdp.vsram;

	if (!(md.vdp.reg[11] & 4))
		return v[which];
	return n >= 0 ? v[2 * (unsigned)n + which] : p.h40 ? v[38] & v[39] : 0;
}
static void plane_strips(unsigned which, unsigned y, unsigned end, cells_t groups)
{
	const int pairs = p.h40 ? 20 : 16;
	strip_t *l = p.line_seen[which];
	int from = -1, n = -1;

	if (md.vdp.reg[11] & 4)
		while (n < pairs && scroll_y(which, n) == scroll_y(which, -1))
			n++;
	if (!(md.vdp.reg[11] & 4) || n == pairs) {
		strips(which, y, end, scroll_y(which, 0), groups, 0, 0);
		return;
	}
	for (; from < pairs; from = n) {		/* pairs with the same scroll */
		for (n = from + 1; n < pairs && scroll_y(which, n) == scroll_y(which, from); n++)
			;
		strips(which, y, end, scroll_y(which, from), groups, from, n);
	}
	/* and line by line what all of them have */
	p.seen[which] = l;
	p.seens[which] = end - y;
	for (unsigned i = y; i < end; i++, l++) {
		*l = (strip_t){ .y = (uint8_t)i, .rows = 1, .f = scroll_of[i] >> (which ? 16 : 0) & 7, .groups = groups };
		l->cells = of_groups(groups, l->f);
	}
	for (const strip_t *s = p.strip[which]; s < &p.strip[which][p.strips[which]]; s++)
		for (unsigned i = 0; i < s->rows; i++) {
			l = &p.line_seen[which][s->y + i - y];
			l->some |= s->some, l->full |= s->full, l->high |= s->high;
		}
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
				.column = p.h40 ? 63 : 31, .groups = groups, .cells = groups >> 1 };
		look(s);
		p.some_high[2] |= (s->high & s->some) != 0;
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
/* the cells of a strip that have to be painted */
static cells_t needed(const strip_t *s)
{
	cells_t g = 0;

	if (p.whole)
		return s->cells;
	for (unsigned y = s->y; y < s->y + s->rows; y++)
		g |= p.need[y];
	return of_groups(g, s->f) & s->cells;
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
	const uint32_t *from;		/* its first row, or two dots of its colour */
	const uint32_t *two;		/* its table, or 0 */
} place_t;

#ifdef PAINTER_ASM
void painter_cells(const job_t *j, uint32_t left, uint32_t right);
void painter_filled(const job_t *j, uint32_t left, uint32_t right);
void painter_row(uint16_t *to, const place_t *place, unsigned n, unsigned rows);
void painter_holes(uint16_t *to, const uint32_t *from, const uint32_t *two, unsigned rows);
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
/* n cells without holes beside each other, line by line, anywhere */
static void painter_row(uint16_t *to, const place_t *place, unsigned n, unsigned rows)
{
	for (unsigned r = 0; r < rows; r++, to += WIDE)
		for (unsigned i = 0; i < n; i++)
			if (place[i].two)
				eight(to + 8 * i, place[i].from + r, place[i].two);
			else
				for (unsigned k = 0; k < 8; k++)
					to[8 * i + k] = (uint16_t)(uintptr_t)place[i].from;
}
/* a cell that may have holes, anywhere */
static void painter_holes(uint16_t *to, const uint32_t *from, const uint32_t *two, unsigned rows)
{
	for (; rows--; from++, to += WIDE) {
		uint32_t w = *from >> 16 | *from << 16;

		for (unsigned i = 0; i < 8; i++, w <<= 4)
			if (w >> 28)
				to[i] = (uint16_t)(two[w >> 28] >> 16);
	}
}
#endif

static inline unsigned name_of(const strip_t *s, unsigned n) { return md.vram[s->names + ((s->column + n) & s->wrap)]; }
#define EACH(n, c) for (unsigned n; (c) && ((n) = (unsigned)__builtin_clzll(c), 1); (c) &= ~BIT(n))

/* cells without holes, or those at the bottom, where a hole shows the backdrop */
static void draw_full(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light)
{
	const unsigned row = s->row + y - s->y;
	const uint32_t *plain = (p.tall ? made[0] : (const uint32_t *)(const void *)md.vram) + row, *turned = made[0] + row;
	uint16_t *to = dot(y, (int)s->f - 8);

	if (!s->f) {
		const cells_t flat = c & s->flat;
		const job_t j = { to, &md.vram[s->names], s->column, s->wrap, p.names_mask, s->odd, plain, turned,
				  pairs[light][0], rows };

		c &= ~flat;
		if (c)
			painter_cells(&j, (uint32_t)(c >> 32), (uint32_t)c);
		if (flat)
			painter_filled(&j, (uint32_t)(flat >> 32), (uint32_t)flat);
		return;
	}
	while (c) {
		place_t place[41];
		const unsigned from = (unsigned)__builtin_clzll(c);
		unsigned n = from, k = 0;

		do {
			unsigned e = name_of(s, n), id = (e & p.names_mask) | s->odd;
			const uint32_t *two = pairs[light][e >> 13 & 3], *rows_here = (e & 0x1800 ? turned : plain) + 8 * id;

			if (s->flat & BIT(n))
				place[k++] = (place_t){ (const uint32_t *)(uintptr_t)two[*rows_here & 255], 0 };
			else
				place[k++] = (place_t){ rows_here, two };
			c &= ~BIT(n);
			n++;
		} while (c & BIT(n));
		painter_row(to + 8 * from, place, k, rows);
	}
}
/* cells with holes */
static void draw_part(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light)
{
	const unsigned row = s->row + y - s->y;
	uint16_t *to = dot(y, (int)s->f - 8);

	EACH(n, c) {
		unsigned e = name_of(s, n);

		painter_holes(to + 8 * n, rows_of((e & p.names_mask) | s->odd) + row, pairs[light][e >> 13 & 3], rows);
	}
}

/* ---------------------------------------------------------------- the passes */

/* the strips that share lines with these */
#define WITH(o, k, at, line, count) for (strip_t *o = at; o < &p.seen[k][p.seens[k]] && o->y < (line) + (count); o++) \
		if (o->y + o->rows > (line))

/* the cells of these lines, all with the same light */
static void draw(const strip_t *s, cells_t c, unsigned y, unsigned rows, unsigned light)
{
	if (c & s->full)
		draw_full(s, c & s->full, y, rows, light);
	if (c & ~s->full)
		draw_part(s, c & ~s->full, y, rows, light);
}
/* Cells without priority: normal where another layer has priority, else in the shadow (11.6).  Where 8 dots of the screen are
 * partly one and partly the other, slow() does them.  how: draw or draw_full */
static void draw_shaded(const strip_t *s, cells_t c, void (*how)(const strip_t *, cells_t, unsigned, unsigned, unsigned))
{
	const unsigned end = s->y + s->rows;

	for (unsigned y = s->y, n; y < end; y = n) {
		const cells_t b = p.bright[y] | ~p.groups, d = p.dark[y] | ~p.groups;
		cells_t in_b = c & (b >> 1 | BIT(0)), in_d = c & (d >> 1 | BIT(0)), rest;

		if (s->f)
			in_b &= b, in_d &= d;
		for (n = y + 1; n < end && p.bright[n] == p.bright[y] && p.dark[n] == p.dark[y]; n++)
			;
		if (in_b)
			how(s, in_b, y, n - y, NORMAL);
		if (in_d)
			how(s, in_d, y, n - y, SHADOW);
		rest = c & ~(in_b | in_d);
		if (rest)
			add(p.slow, y, n - y, to_groups(rest, s->f));
	}
}
static void draw_strip(const strip_t *s, cells_t c)
{
	if (p.shading) {
		if (c & s->high)
			draw(s, c & s->high, s->y, s->rows, NORMAL);
		if (c & ~s->high)
			draw_shaded(s, c & ~s->high, draw);
	} else
		draw(s, c, s->y, s->rows, NORMAL);
	painted(c, s->f, s->y, s->rows);
}

/* at the bottom B, all of it but what is hidden by the others */
static void paint_b(void)
{
	strip_t *a = p.seen[0], *w = p.seen[2];
	unsigned y = 0;

	for (strip_t *b = p.strip[1]; b < &p.strip[1][p.strips[1]]; b++) {
		cells_t c = needed(b), all = ~0ull, high = ~0ull;

		if (!c)
			continue;
		if (b->y < y)				/* the next pairs of cells, from the top */
			a = p.seen[0], w = p.seen[2];
		y = b->y;
		while (a < &p.seen[0][p.seens[0]] && a->y + a->rows <= b->y)
			a++;
		while (w < &p.seen[2][p.seens[2]] && w->y + w->rows <= b->y)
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
		if (p.shading) {
			if (c & b->high)
				draw_full(b, c & b->high, b->y, b->rows, NORMAL);
			if (c & ~b->high)
				draw_shaded(b, c & ~b->high, draw_full);
		} else
			draw_full(b, c, b->y, b->rows, NORMAL);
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
	painter_holes(dot(s->y, (int)(8 * n + s->f) - 8), dots + s->row, pairs[NORMAL][e >> 13 & 3], s->rows);
}

/* A or the window over it.  edge: a cell that is not all there, 0 if there is none */
static void paint_a(unsigned which, unsigned edge, unsigned left)
{
	strip_t *first = p.seen[1];
	unsigned y = 0;

	for (strip_t *a = p.strip[which]; a < &p.strip[which][p.strips[which]]; a++) {
		cells_t c = needed(a) & a->some, over = 0, hidden = p.some_high[1] ? ALL : 0, low;

		if (!c)
			continue;
		if (a->y < y)
			first = p.seen[1];
		y = a->y;
		while (first < &p.seen[1][p.seens[1]] && first->y + first->rows <= a->y)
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
				add(p.slow, a->y, a->rows, to_groups(BIT(edge), a->f));
		}
		low = c & ~a->high;
		if (!(over & low)) {
			draw_strip(a, c);
			continue;
		}
		if (p.seen[1] != p.strip[1]) {		/* these are no cells to draw */
			draw_strip(a, c);
			add(p.slow, a->y, a->rows, to_groups(over & low, a->f));
			continue;
		}
		draw_strip(a, low);
		WITH(b, 1, first, a->y, a->rows) {
			cells_t again = b->high & b->some & touching(low, a->f, b->f);
			unsigned y = a->y > b->y ? a->y : b->y;
			unsigned end = a->y + a->rows < b->y + b->rows ? a->y + a->rows : b->y + b->rows;

			draw(b, again, y, end - y, NORMAL);
			painted(again, b->f, y, end - y);
			if (p.edge && b->f && (again & BIT(p.edge)))	/* it reaches over the edge of the window */
				add(p.slow, y, end - y, to_groups(BIT(p.edge), b->f));
		}
		c = needed(a) & a->some & a->high & ~(edge && a->f ? BIT(edge) : 0);
		draw(a, c, a->y, a->rows, NORMAL);
		painted(c, a->f, a->y, a->rows);
	}
}

/* ---------------------------------------------------------------- sprites */

/* A cell of a sprite at dot x, with shading: colours 14 and 15 of palette 3 are no colours but make what is below them bright
 * or dark (11.6): slow() does those lines */
static void draw_shaded_cell(const uint32_t *from, unsigned k, unsigned pal, unsigned high, int x, unsigned y, unsigned rows)
{
	const cells_t g = (x < 0 ? 0 : BIT(x >> 3)) | (x & 7 ? BIT((x >> 3) + 1) : 0);

	for (unsigned n, light; rows; rows -= n, from += n, y += n) {
		n = 1;
		if (pal == 3 && !(k & FILLED ? (k & 15) < 14 : !(k & HAS_14))) {
			if (from[0] & from[0] << 1 & from[0] << 2 & 0x88888888) {
				p.slow[y] |= g;
				continue;
			}
		}
		if (high || !(g & p.groups & ~p.bright[y]))
			light = NORMAL;
		else if (!(g & p.groups & ~p.dark[y]))
			light = SPRITE_SHADOW;
		else {
			p.slow[y] |= g;
			continue;
		}
		if (pal != 3 || !(k & (FILLED | HAS_14)))
			while (n < rows && p.bright[y + n] == p.bright[y] && p.dark[y + n] == p.dark[y])
				n++;
		painter_holes(dot(y, x), from, pairs[light][pal], n);
	}
}
/* some lines of a sprite, w cells of it */
static void draw_item(const item_t *t, unsigned y, unsigned end, unsigned w)
{
	const unsigned pal = t->entry >> 13 & 3;
	const int width = p.h40 ? 320 : 256;

	while (y < end) {
		unsigned row = (unsigned)((int)y - t->top) & 7, rows = 8 - row;

		if (rows > end - y)
			rows = end - y;
		for (unsigned c = 0; c < w; c++) {
			int x = t->x + 8 * (int)c;
			unsigned id, k;

			if (x <= -8 || x >= width)
				continue;
			id = item_id(t, c, y);
			k = kind_of(id) & ~(unsigned)IN_USE;
			if (k == FILLED)
				continue;
			if (p.shading)
				draw_shaded_cell(rows_of(id) + row, k, pal, t->entry & 0x8000, x, y, rows);
			else
				painter_holes(dot(y, x), rows_of(id) + row, pairs[NORMAL][pal], rows);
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

		if (from >= to || p.under[k] != under)
			continue;
		g = t->groups;
		for (; from < to; from = n) {
			unsigned w = t->w;

			n = to;
			if (p.any_cut) {
				unsigned cut = p.cut[from], most = cut >> 3;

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
			if (under)
				add(p.touched, from, n - from, g);
		}
	}
}
/* Sprites without priority under cells with it.  Those cells are painted again.  Gives back if there are any */
static int find_under(unsigned y, unsigned end)
{
	int some = 0;

	if (!(p.some_high[0] | p.some_high[1] | p.some_high[2])) {
		memset(p.under, 0, p.items);
		return 0;
	}
	for (unsigned k = 0; k < p.items; k++) {
		const item_t *t = &p.item[k];
		cells_t g;

		p.under[k] = 0;
		if (t->end <= y || t->y >= end || (t->entry & 0x8000))
			continue;
		g = t->groups;
		for (unsigned j = 0; j < 3; j++)
			for (strip_t *s = p.seen[j]; s < &p.seen[j][p.seens[j]] && s->y < t->end; s++)
				if (s->y + s->rows > t->y && (to_groups(s->some & s->high, s->f) & g))
					p.under[k] = 1;
		for (unsigned i = 0; i < k && !p.under[k]; i++)
			p.under[k] = p.under[i] && boxes_meet(t, &p.item[i]);
		some |= p.under[k];
	}
	if (some)			/* one with priority behind one without: the first counts (10.10) */
		for (unsigned k = 1; k < p.items; k++) {
			const item_t *t = &p.item[k];

			if (!p.under[k])
				for (unsigned i = 0; i < k; i++) {
					const item_t *o = &p.item[i];
					unsigned from = t->y > o->y ? t->y : o->y, to = t->end < o->end ? t->end : o->end;

					if (from < y)
						from = y;
					if (to > end)
						to = end;
					if (p.under[i] && from < to && t->x < o->x + 8 * o->w && o->x < t->x + 8 * t->w)
						add(p.slow, from, to - from, t->groups & o->groups);
				}
		}
	return some;
}
static void paint_sprites(unsigned y, unsigned end)
{
	if (find_under(y, end)) {
		memset(&p.touched[y], 0, (end - y) * sizeof(*p.touched));
		paint_items(y, end, 1);
		for (unsigned j = 1; j < 4; j++)		/* B, A, window */
			for (strip_t *s = p.strip[j % 3]; s < &p.strip[j % 3][p.strips[j % 3]]; s++) {
				cells_t g = 0, c;

				for (unsigned i = s->y; i < s->y + s->rows; i++)
					g |= p.touched[i];
				c = of_groups(g, s->f) & s->some & s->high;
				if (p.edge && s->f && (c & BIT(p.edge))) {	/* it reaches over the edge of the window */
					add(p.slow, s->y, s->rows, to_groups(BIT(p.edge), s->f));
					if (j == 3)
						c &= ~BIT(p.edge);
				}
				if (!c)
					continue;
				draw(s, c, s->y, s->rows, NORMAL);
				painted(c, s->f, s->y, s->rows);
				g = to_groups(c, s->f);
				add(p.touched, s->y, s->rows, g);
			}
	}
	paint_items(y, end, 0);
}

/* ---------------------------------------------------------------- 8 dots of the screen, layer over layer
 *
 * What is too rare or too mixed for whole cells.  A layer is a word with 4 bits for each dot, the left one on top; so are the masks
 * that say what holds for a dot, with all 4 bits set
 */
typedef struct {
	const uint16_t *names;		/* a line of the table */
	unsigned column, wrap, odd, row, f;
} line_t;
typedef struct { uint32_t dots, high, pal0, pal1; } layer_t;

/* where the dots are not 0 */
static inline uint32_t set_dots(uint32_t w)
{
	w |= w >> 1;
	w |= w >> 2;
	w &= 0x11111111;
	return (w << 4) - w;
}
static inline uint32_t row_in_order(unsigned id, unsigned row)
{
	const uint32_t w = rows_of(id)[row];

	return w >> 16 | w << 16;
}
/* Plane A (0) or B (1) in a line.  n: the pair of cells, if they are scrolled by themselves */
static void line_of(line_t *l, unsigned which, unsigned y, int n)
{
	const unsigned base = which ? (md.vdp.reg[4] & 7u) << 12 : (md.vdp.reg[2] & 0x38u) << 9;
	const unsigned w = sizes[md.vdp.reg[16] & 3], h = sizes[md.vdp.reg[16] >> 4 & 3];
	const unsigned x = scroll_of[y] >> (which ? 16 : 0) & 0xffff;
	const unsigned v = ((p.tall ? 2 * y + p.field : y) + scroll_y(which, n)) & ((h << (3 + p.tall)) - 1);
	l->names = &md.vram[base + ((v >> (3 + p.tall)) * w & 0xfff)];
	l->odd = p.tall && (v & 1) ? 0x400 : 0;
	l->row = p.tall ? v >> 1 & 7 : v & 7;
	l->wrap = w - 1;
	l->column = (0u - 1 - (x >> 3)) & (w - 1);
	l->f = x & 7;
}
static void window_line(line_t *l, unsigned y)
{
	l->names = &md.vram[(p.h40 ? (md.vdp.reg[3] & 0x3cu) << 9 : (md.vdp.reg[3] & 0x3eu) << 9) + (y >> 3) * (p.h40 ? 64 : 32)];
	l->odd = p.tall && p.field ? 0x400 : 0;
	l->row = y & 7;
	l->wrap = p.h40 ? 63 : 31;
	l->column = l->wrap;
	l->f = 0;
}
/* the dots of cell n of plane or window l, moved to the left (left > 0) or to the right, where mask says */
static inline void put_cell(layer_t *to, const line_t *l, unsigned n, unsigned left, unsigned right, uint32_t mask)
{
	const unsigned e = l->names[(l->column + n) & l->wrap];

	to->dots |= row_in_order((e & p.names_mask) | l->odd, l->row) << left >> right;
	if (e & 0x8000)
		to->high |= mask;
	if (e & 0x2000)
		to->pal0 |= mask;
	if (e & 0x4000)
		to->pal1 |= mask;
}
/* the same for a plane whose pairs of cells are scrolled by themselves */
static void put_column_cell(layer_t *to, unsigned which, unsigned y, unsigned n, unsigned left, unsigned right, uint32_t mask)
{
	const unsigned x = scroll_of[y] >> (which ? 16 : 0);
	line_t l;

	line_of(&l, which, y, ((int)n - 1 - (int)(x >> 3 & 1)) >> 1);
	put_cell(to, &l, n, left, right, mask);
}
static void slow(unsigned y, cells_t groups)
{
	const unsigned shading = md.vdp.reg[12] & 8, columns = md.vdp.reg[11] & 4, most = p.cut[y] >> 3;
	const unsigned across = md.vdp.reg[17], down = md.vdp.reg[18];
	cells_t beside = FROM((across & 31) * 2 > 40 ? 40 : (across & 31) * 2);
	line_t line[3];
	uint16_t here[20];		/* the sprites of this line */
	unsigned heres = 0;

	if (!(across & 0x80))
		beside = ~beside;
	if (down & 0x80 ? y >= (down & 31) * 8 : y < (down & 31) * 8)
		beside = ALL;
	window_line(&line[2], y);
	line_of(&line[0], 0, y, 0);
	line_of(&line[1], 1, y, 0);
	for (unsigned k = 0, end = p.cut[y] & 7 ? most + 1 : most; k < p.items && k < end; k++)
		if (y >= p.item[k].y && y < p.item[k].end && (p.item[k].groups & groups))
			here[heres++] = (uint16_t)k;
	EACH(g, groups) {
		layer_t layer[2] = { { 0 } }, s = { 0 };
		uint32_t a_wins, s_wins, high, dots, pal0, pal1, dark, bright = 0, set, op = 0;
		uint16_t *to = dot(y, 8 * (int)g);

		for (unsigned k = 0; k < 2; k++) {
			const line_t *l = !k && (beside & BIT(g)) ? &line[2] : &line[k];
			const unsigned f = l->f;
			const uint32_t mask = f ? ~0u << (32 - 4 * f) : 0;

			if (columns && l != &line[2]) {
				if (f)
					put_column_cell(&layer[k], k, y, g, 32 - 4 * f, 0, mask);
				put_column_cell(&layer[k], k, y, g + 1, 0, 4 * f, ~mask);
			} else {
				if (f)
					put_cell(&layer[k], l, g, 32 - 4 * f, 0, mask);
				put_cell(&layer[k], l, g + 1, 0, 4 * f, ~mask);
			}
		}
		for (unsigned i = 0; i < heres; i++) {
			const item_t *t = &p.item[here[i]];
			const int x = 8 * (int)g - t->x;	/* this group begins so many dots right of it */
			const unsigned w = here[i] == most ? p.cut[y] & 7 : t->w, row = (unsigned)((int)y - t->top) & 7;
			uint32_t v = 0;

			for (int c = x >> 3; c <= (x + 7) >> 3; c++) {
				unsigned id;

				if (c < 0 || c >= (int)w)
					continue;
				id = item_id(t, (unsigned)c, y);
				if (kind_of(id) == FILLED)
					continue;
				if (8 * c <= x)
					v |= row_in_order(id, row) << 4 * (x - 8 * c);
				else
					v |= row_in_order(id, row) >> 4 * (8 * c - x);
			}
			set = set_dots(v) & ~set_dots(s.dots);
			s.dots |= v & set;
			if (t->entry & 0x8000)
				s.high |= set;
			if (t->entry & 0x2000)
				s.pal0 |= set;
			if (t->entry & 0x4000)
				s.pal1 |= set;
		}
		set = set_dots(layer[1].dots);
		high = layer[1].high & set;
		a_wins = set_dots(layer[0].dots) & (layer[0].high | ~high);
		high = (high & ~a_wins) | (layer[0].high & a_wins);
		s_wins = set_dots(s.dots) & (s.high | ~high);
		dark = shading ? ~(layer[0].high | layer[1].high) : 0;
		if (shading) {
			const uint32_t to_14 = set_dots(s.dots & s.dots << 1 & s.dots << 2 & 0x88888888) & s_wins;
			const uint32_t is_15 = to_14 & set_dots(s.dots & 0x11111111);

			op = to_14 & s.pal0 & s.pal1;
			bright = op & ~is_15 & ~dark;		/* highlight */
			dark = (dark & ~(op & ~is_15)) | (op & is_15);
			s_wins &= ~op;
			dark &= ~(s_wins & (s.high | (to_14 & ~is_15)));
		}
		dots = (((layer[1].dots & ~a_wins) | (layer[0].dots & a_wins)) & ~s_wins) | (s.dots & s_wins);
		pal0 = (((layer[1].pal0 & ~a_wins) | (layer[0].pal0 & a_wins)) & ~s_wins) | (s.pal0 & s_wins);
		pal1 = (((layer[1].pal1 & ~a_wins) | (layer[0].pal1 & a_wins)) & ~s_wins) | (s.pal1 & s_wins);
		for (unsigned i = 0; i < 8; i++, dots <<= 4, pal0 <<= 4, pal1 <<= 4, dark <<= 4, bright <<= 4)
			to[i] = colours[bright >> 31 ? HIGHLIGHT : dark >> 31 ? SHADOW : NORMAL]
				[dots >> 28 ? dots >> 28 | (pal0 >> 31) << 4 | (pal1 >> 31) << 5 : 0];
	}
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
		for (unsigned i = 0, n = (unsigned)(t->w * t->h) << t->tall; i < n; i++) {
			const unsigned at = pattern_of(t, i);

			if (p.new_pattern[at >> 5] >> (at & 31) & 1)
				return 1;
		}
	return 0;
}
/* where sprites come, go or change: p.moved */
static void compare_items(unsigned to)
{
	const unsigned n = p.items, old = p.shown_items;

	memset(p.moved, 0, to * sizeof(*p.moved));
	for (unsigned k = 0; k < n || k < old; k++) {
		item_t *t = &p.item[k], *o = &p.shown_item[k];

		if (k < n && k < old && !memcmp(t, o, sizeof(*t)) && !item_is_new(t))
			continue;
		if (k < old && o->y < to)
			add(p.moved, o->y, (o->end < to ? o->end : to) - o->y, o->groups);
		if (k < n && t->y < to)
			add(p.moved, t->y, (t->end < to ? t->end : to) - t->y, t->groups);
	}
	if (p.any_cut || p.shown_any_cut)
		for (unsigned y = 0; y < to; y++)
			if (p.cut[y] != p.shown_cut[y])
				p.moved[y] = ALL;
}
static int same_state(const state_t *a, const state_t *b)
{
	return !memcmp(a->reg, b->reg, sizeof(a->reg)) && !memcmp(a->cram, b->cram, sizeof(a->cram)) &&
		!memcmp(a->vsram, b->vsram, a->reg[STATE_COLUMNS] & 4 ? sizeof(a->vsram) : 2 * sizeof(*a->vsram));
}
/* p.need for these lines, from what is known before their cells are looked at */
static void begin_need(unsigned y, unsigned end)
{
	static const uint8_t kept[] = { 0, 1, 2, 3, 4, 7, 12, 16, 17, 18, 11 };
	state_t *now = &p.state[!p.shown_state][p.states];
	unsigned i = 0;

	p.whole = 1;
	if (p.states == STATES) {			/* that many are not kept: what comes now is not known in the next one */
		add(p.need, y, end - y, ALL);
		return;
	}
	now->y = (uint16_t)y;
	for (unsigned k = 0; k < sizeof(kept); k++)
		now->reg[k] = md.vdp.reg[kept[k]];
	now->reg[STATE_FIELD] = p.tall ? p.field : 0;
	memcpy(now->cram, md.vdp.cram, sizeof(now->cram));
	memcpy(now->vsram, md.vdp.vsram, sizeof(now->vsram));
	if (p.states && same_state(now - 1, now))
		now--;
	else
		p.states++;
	while (y < end) {
		const state_t *old = &p.state[p.shown_state][i];
		unsigned n = end;
		int same = 0;

		if (y < p.shown_to) {
			while (old->end <= y)
				old++, i++;
			if (n > old->end)
				n = old->end;
			same = same_state(now, old);
		}
		for (; y < n; y++)
			if (same && scroll_of[y] == p.shown_scroll[y])
				p.need[y] = p.moved[y], p.whole = 0;
			else
				p.need[y] = ALL;
	}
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

/* the strips of some lines, and what has to be painted in them */
static void prepare(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;
	const unsigned width = r[12] & 1 ? 320 : 256;
	unsigned edge = (r[17] & 31) * 16, from, to;
	cells_t beside, under;

	p.strips[0] = p.strips[1] = p.strips[2] = 0;
	p.some_high[0] = p.some_high[1] = p.some_high[2] = 0;
	p.edge = 0;
	p.wait_at = (uint8_t)end;
	p.shading = 0;
	if (!(r[1] & 0x40))
		return;
	if (r[12] & 8) {
		p.shading = 1;
		for (unsigned i = y; i < end; i++)
			p.bright[i] = 0, p.dark[i] = ALL;
	}
	p.h40 = r[12] & 1;
	p.groups = p.h40 ? ~FROM(40) : ~FROM(32);
	p.cells = p.h40 ? ~FROM(41) : ~FROM(33);
	p.names_mask = p.tall ? 0x1bff : 0x1fff;
	for (unsigned k = 0; k < 3; k++)
		p.seen[k] = p.strip[k];
	p.seens[0] = p.seens[1] = 0;
	plane_strips(1, y, end, p.groups);
	/* the lines that the window has for itself (9.4), and beside it */
	from = (r[18] & 31) * 8u;
	from = from < y ? y : from > end ? end : from;
	if (edge > width)
		edge = width;
	beside = r[17] & 0x80 ? FROM(edge / 8) & p.groups : p.groups & ~FROM(edge / 8);	/* the window's part */
	under = p.groups & ~beside;
	p.edge = under && beside ? (uint8_t)(edge / 8) : 0;
	p.edge_left = r[17] >> 7;			/* A is at the left */
	if (r[18] & 0x80)
		to = from, from = y;
	else {
		to = end;
		window_strips(y, from, p.groups);
	}
	if (under)
		plane_strips(0, from, to, under);
	if (beside)
		window_strips(from, to, beside);
	if (r[18] & 0x80)
		window_strips(to, end, p.groups);
	for (unsigned k = 0; k < 3; k++) {
		if (p.seen[k] == p.strip[k])
			p.seens[k] = p.strips[k];
		if (p.shading)
			shade(p.seen[k], p.seens[k]);
	}
	if (p.breaks & 1)
		for (const item_t *t = p.item; t < &p.item[p.items]; t++)
			if (t->y < end && t->end > y && (t->uses & p.waiting))
				for (unsigned i = 0; i < (unsigned)(t->w * t->h) << t->tall; i++)
					wait(p.wait_pattern[pattern_of(t, i)], t->y > y ? t->y : y, t->end < end ? t->end : end);
}

/* lines in which nothing changes but the horizontal scroll */
static void segment(unsigned y, unsigned end)
{
	const uint8_t *r = md.vdp.reg;
	const unsigned width = r[12] & 1 ? 320 : 256;
	cells_t some = p.whole;

	for (unsigned i = y; i < end && !some; i++)
		some = p.need[i];
	if (!some)
		return;
	if (p.shading)
		for (unsigned light = SHADOW; light <= HIGHLIGHT; light++)
			set_colours(light);
	set_colours(NORMAL);
	if (!(r[1] & 0x40)) {
		fill(y, end, 0, p.width, colours[NORMAL][0]);
		return;
	}
	memset(&p.slow[y], 0, (end - y) * sizeof(*p.slow));
	paint_b();
	paint_a(0, p.edge, p.edge_left);
	paint_a(2, 0, 0);
	paint_sprites(y, end);
	for (unsigned i = y; i < end; i++) {
		cells_t g = p.slow[i] & p.groups & (p.whole ? ALL : p.need[i]);

		if (g)
			slow(i, g);
	}
	if (r[0] & 0x20)						/* 11.9 */
		fill(y, end, 0, 8, colours[NORMAL][0]);
	if (width < p.width)
		fill(y, end, width, p.width, colours[NORMAL][0]);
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
static void swap(change_t *c)
{
	const unsigned i = c->what & 0xff, v = c->value;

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
/* back to the first line that waits */
static void go_back(void)
{
	memset(p.break_at, 0, sizeof(p.break_at));
	for (unsigned i = p.changes; i--; ) {
		change_t *c = &p.change[i];

		swap(c);
		if (c->what < REG)
			p.breaks |= 1;
		else if (c->line < LINES_MOST)
			p.break_at[c->line] = p.breaks |= 2;
	}
}
/* what of VRAM changes from change i on, and when first */
static void find_waiting(unsigned i)
{
	memset(p.wait_pattern, NEVER, sizeof(p.wait_pattern));
	memset(p.wait_names, NEVER, sizeof(p.wait_names));
	p.waiting = 0;
	for (unsigned k = p.changes; k-- > i; ) {
		const change_t *c = &p.change[k];

		if (c->what < REG && c->line < TO) {
			p.wait_pattern[c->what >> 4] = p.wait_names[c->what >> 5] = (uint8_t)c->line;
			p.waiting |= 1u << (c->what >> 10);
		}
	}
}

/* pairs of cells with a scroll of their own: only so many lines at once that their strips have room */
static unsigned lines_of_columns(unsigned y, unsigned end)
{
	unsigned n = 1;

	for (unsigned i = y + 1; i < end; i++) {
		n += (scroll_of[i] != scroll_of[i - 1]) + !((i - y) & 7);
		if ((n + 1) * 21 > STRIPS)
			return i;
	}
	return end;
}

/* all noted lines */
static void paint(void)
{
	const unsigned from = p.from, to = TO;
	unsigned y = from, i = 0;

	if (from == to)
		return;
	painter_flags();
	p.from = (uint16_t)to;
	if (p.blind) {
		p.changes = 0;
		return;
	}
	take_ranges();
	p.turn++;
	p.breaks = 0;
	if (p.changes) {
		go_back();
		take_ranges();				/* interlace may have been another */
		find_waiting(0);
	}
	if (from || p.width != p.shown_width)
		p.shown_to = 0;
	p.shown_width = p.width;
	if (p.shown_to)
		compare_items(p.shown_to < to ? p.shown_to : to);
	p.states = 0;
	while (y < to) {
		unsigned end = to;

		if (i < p.changes && p.change[i].line <= y) {
			while (i < p.changes && p.change[i].line <= y)
				swap(&p.change[i++]);
			p.turn++;
			if (p.breaks & 2)
				take_ranges();			/* interlace may be another */
			if (p.breaks & 1)
				find_waiting(i);
		}
		if (p.breaks & 2)
			for (end = y + 1; end < to && !p.break_at[end]; end++)
				;
		if ((md.vdp.reg[12] & 1) && p.width == 256) {	/* vdp.c made the lines above black at the right */
			for (unsigned k = 0; k < y; k++)
				memset(dot(k, 256), 0, 64 * sizeof(uint16_t));
			p.width = 320;
			p.shown_to = 0;
		}
		begin_need(y, end);
		if (md.vdp.reg[11] & 4)
			end = lines_of_columns(y, end);
		prepare(y, end);
		if (p.wait_at < end) {
			end = p.wait_at;
			prepare(y, end);
		}
		p.state[!p.shown_state][p.states - 1].end = (uint16_t)end;
		segment(y, end);
		y = end;
	}
	while (i < p.changes)
		swap(&p.change[i++]);
	/* for the next one */
	p.shown_to = from || p.width != p.shown_width || p.states == STATES ? 0 : (uint16_t)to;
	if (p.shown_to) {
		p.shown_state = !p.shown_state;
		p.shown_items = p.items;
		p.shown_any_cut = p.any_cut;
		memcpy(p.shown_item, p.item, p.items * sizeof(*p.item));
		memcpy(p.shown_scroll, scroll_of, to * sizeof(*scroll_of));
		if (p.any_cut)
			memcpy(p.shown_cut, p.cut, sizeof(p.cut));
		else
			memset(p.shown_cut, 0xff, sizeof(p.cut));
	}
	p.picture++;
	p.turn++;
	if (p.news)
		memset(p.new_pattern, 0, sizeof(p.new_pattern));
	if (p.news_planes)
		p.planes_turn = p.turn;
	p.news = p.news_planes = 0;
	if (p.breaks & 1)			/* what was another at the top is new for it */
		for (i = 0; i < p.changes; i++)
			if (p.change[i].what < REG)
				range(p.change[i].what, p.change[i].what + 1u);
	p.changes = 0;
}

/* ---------------------------------------------------------------- what vdp.c says */

/* the line y, but not the one behind the last one */
void painter_begin(unsigned y)
{
	paint();
	p.from = p.first = p.sprites_to = painter_due.flags_to = (uint16_t)y;
	p.items = p.last_items = p.any_cut = 0;
	p.masked = y ? md.vdp.masked : 0;
	p.field = md.vdp.field;
	p.blind = md_blind;
	p.width = md_width;
}

static void note(unsigned what, unsigned value)
{
	if (p.changes == CHANGES)
		paint();
	if (p.from != TO && !p.blind)
		p.change[p.changes++] = (change_t){ TO, (uint16_t)what, (uint16_t)value };
}
/* before something changes that decides about the sprites of the lines to come */
static void before_sprites(void)
{
	if (p.sprites_to > TO) {			/* we have looked too far ahead */
		for (unsigned k = p.last_items; k < p.items; k++) {
			item_t *t = &p.item[k];

			if (t->end > TO)
				t->end = t->y > TO ? t->y : (uint8_t)TO;
		}
		p.sprites_to = TO;
	}
	if (p.items > ITEMS - 80)
		paint();
	if (p.from == TO)
		p.items = p.last_items = 0;
}

void painter_register(unsigned r, uint8_t value)
{
	unsigned other = value ^ md.vdp.reg[r];

	if (!other || (p.from == TO && p.sprites_to <= TO))
		return;
	painter_flags();
	if (r == 5 || (r == 1 && (other & 0x40)) || (r == 12 && (other & 7)))
		before_sprites();
	note(REG | r, md.vdp.reg[r]);
}
void painter_colour(unsigned i, uint16_t value)
{
	if (p.from != TO && value != md.vdp.cram[i])
		note(CRAM | i, md.vdp.cram[i]);
}
void painter_vscroll(unsigned i, uint16_t value)
{
	if (p.from != TO && value != md.vdp.vsram[i])
		note(VSRAM | i, md.vdp.vsram[i]);
}
void painter_vram(unsigned at, unsigned n)
{
	if (at + n > 0x8000) {
		painter_vram(0, at + n - 0x8000);
		n = 0x8000 - at;
	}
	if (p.from != TO || p.sprites_to > TO) {
		const unsigned h40 = md.vdp.reg[12] & 1, table = (md.vdp.reg[5] & (h40 ? 0x7eu : 0x7fu)) << 8;

		painter_flags();
		if (at < table + (h40 ? 80 * 4 : 64 * 4) && at + n > table)
			before_sprites();
		if (p.changes + n > CHANGES)
			paint();
		if (p.from != TO && !p.blind)
			for (unsigned i = at; i < at + n; i++)
				p.change[p.changes++] = (change_t){ TO, (uint16_t)i, md.vram[i] };
	}
	range(at, at + n);
}
void painter_finish(void)
{
	paint();
	if (p.first != TO)
		md.vdp.masked = (uint8_t)masked_after(TO - 1u);
}
void painter_loaded(void)
{
	p.from = p.first = p.sprites_to = painter_due.flags_to = TO = 0xffff;	/* no line is noted */
	p.changes = p.items = p.last_items = 0;
	p.all_changed = 1;
	p.shown_to = 0;
}
