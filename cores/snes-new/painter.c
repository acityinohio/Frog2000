/* SPDX-License-Identifier: MIT
 *
 * painter.c: the fast painter, in place of ppu.c when PAINTER is set.  It gives the same picture, dot by dot.
 *
 * ppu.c is the description of what is right: this file was written from it and from the test piece step1/painter.h,
 * and test/painter.c compares the two.  No source of an emulator was read for it.
 *
 * How it works:
 * - ppu_line() only notes that a line is due.  What a program changes between the lines goes on a list, and the picture
 *   is drawn in one go when it is over, or before something changes that is not on the list: the picture memory and the
 *   memory of the sprites (ppu_finish()).  The machine notices nothing of it.
 * - The picture is cut into bands in which no register changes, and those into blocks of up to 8 lines.  One block is
 *   finished, all layers from back to front, before the next begins.
 * - Tiles are kept unpacked: one word for the 8 dots of a row, 4 bits each.  "Empty" and "no hole in it" are known for
 *   each tile, so empty tiles cost nothing and full ones are drawn without a test.
 * - The map of a layer is read once for a block, not once for a line.  It gives a list of items, one for each tile; a
 *   short loop (draw_items) draws them.  Sprites give items too.
 * - Windows and the edges of the screen are a mask of 4 bits a dot, ANDed to the row of the tile.
 * - Colours in the palettes are finished: brightness, and colour math with the fixed colour.  Only math between two
 *   screens, or where a window decides about it, needs a pass over the dots: both screens are drawn into buffers that
 *   stay in the cache, and only the sum goes into the picture.
 * - What is seldom (mosaic, 512 dots, offset per tile, the borders of mode 7, too many sprites) is drawn line by line:
 *   each layer into a line of numbers of colours, and those one over the other.
 */
#include <stdlib.h>
#include <string.h>
#include "snes.h"

/* numbers of what can change between two lines: 00-33 like the register, but with the value it has in sn */
enum { SCROLL = 0x0d, MATRIX = 0x1b, FIXED = 0x32, SCROLL7 = 0x34, FIRST = 0x36, VALUES = 0x37, COLOUR = 0x100 };
#define MARK 0x8000u			/* bit 15 of a colour: takes part in the math; of the second screen: may be halved */
#define LOG 8192
#define MIXED 4				/* lines in a block when two screens are mixed */
#define PITCH 256

/* src: the top row of the tile on the screen; dst: in bytes, is added to where the block lies; pal: address | flags */
typedef struct { uint32_t src; int32_t dst; uint32_t pal, mask; } item_t;
enum { I_FULL = 1, I_HFLIP = 2, I_VFLIP = 4 };

/* the items of one row of tiles of a layer, for both priorities.  They stay while nothing of the layer changes */
typedef struct {
	uint32_t row, col, fine, layer_gen, vis_gen, pal;
	int n[2];
	item_t *edge[2];		/* the tiles at the left and the right edge, if they have items */
	item_t it[2][34];
} rowlist_t;
typedef struct { uint32_t w[34]; int all, none; } vis_t;	/* w[1..32]: where to draw; everywhere, nowhere */
typedef struct { int16_t x, y; uint8_t w, h, pri, pal, flip; uint16_t tile; } sprite_t;

/* the colours are kept in 6 sets: 0 finished, 1 finished with the math of the fixed colour, 2 as in the palette with MARK,
 * 3 without; 4 and 5 give the number of the colour instead, | MARK, and 5 | 2000h: the priority of a tile */
enum { PLAIN, MATH, WITH, WITHOUT, NUMBER, SETS = 6 };

static struct painter {
	uint32_t pair[4][8 * 256];	/* two dots of 4 bits -> their two colours, for the 8 palettes of the backgrounds */
	uint16_t pal[SETS][256];
	uint16_t two[SETS][32 * 16];	/* the palettes of 4 colours, each with room for 16 */
	uint16_t direct[SETS][8 * 256];
	uint8_t m7map[16384], m7pix[16384];	/* the map and the dots of mode 7, separated */
	uint16_t mainb[MIXED * 256], subb[MIXED * 256];
	uint32_t t2[4096 * 8], t4[2048 * 8], t8[1024 * 16];
	uint8_t s2[4096], s4[2048], s8[1024];	/* 0 to be unpacked, 1 has holes, 2 full, 3 empty */
	uint8_t dirty[1024], m7old[1024];	/* each 64 bytes of the picture memory */
	uint16_t picture[2][239][256], wide[2][239][512];
	rowlist_t lists[2][4][2];	/* [screen][layer][2 rows in turn] */
	uint32_t log[LOG];
} *painter;
#define W (*painter)

/* addresses in 32 bits: on a computer with 64 they are counted from where W lies */
#if UINTPTR_MAX > 0xffffffffu
#define BASE ((uintptr_t)painter)
#else
#define BASE 0u
#endif
#define adr(p) ((uint32_t)((uintptr_t)(p) - BASE))
#define at(type, a) ((const type *)(BASE + (a)))

uint8_t snes_blind, snes_wide, snes_alone;
uint8_t painter_waits;			/* lines are noted and not drawn */

static uint32_t R[VALUES], now[VALUES];	/* values while it draws, and at the end of the list */
static uint32_t logged;
static uint16_t mark[241];		/* how much of the list counts for a line */
static uint8_t mosaic_line[241];
static int first_line, last_line, blind, field, alone;
static uint8_t memory_new, memory7_new, colours_new, sprites_new;
static const uint16_t *where[SCREEN_ROWS];	/* for each row of the picture; bit 0: it has 512 dots */
static uint16_t newest[SCREEN_ROWS / 2];

static uint16_t cg[256];
static uint32_t set_key[2], set_ok, direct_ok, pair_ok[4];
static uint32_t layer_gen, win_gen, gen;
static uint32_t spread[256], spread8l[256], spread8h[256];

static const uint8_t *vram(uint32_t a) { return sn.vram + (a & 0xffff); }
static uint32_t vword(uint32_t a) { return *(const uint16_t *)(const void *)(sn.vram + (a & 0x7fff) * 2); }

/* ---------------------------------------------------------------- the inner loops, simple; painter_mips.S has fast ones */

#ifndef PAINTER_ASM
/* rows lines of n tiles; from: the first row of the tile, counted on the screen */
static void draw_items(const item_t *it, int n, int rows, uint16_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = at(uint32_t, it->src);
		const uint16_t *pal = at(uint16_t, it->pal & (it->pal & I_FULL ? ~1023u : ~31u));
		uint16_t *d = to + it->dst / 2;
		int step = it->pal & I_VFLIP ? -1 : 1, twice = it->pal & I_FULL ? 2 : 1;

		s += step * from;
		for (int r = 0; r < rows; r++, s += step, d += PITCH) {
			uint32_t w = *s & it->mask;

			for (int k = 0; w; k++, w >>= 4)
				if (w & 15)	/* in the table of pairs: the left dot of the pair w, 0 */
					d[it->pal & I_HFLIP ? 7 - k : k] = pal[(w & 15) * (unsigned)twice];
		}
	}
}
static void draw_items8(const item_t *it, int n, int rows, uint16_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = at(uint32_t, it->src);
		const uint16_t *pal = at(uint16_t, it->pal & ~31u);
		uint16_t *d = to + it->dst / 2;
		int step = it->pal & I_VFLIP ? -2 : 2;

		s += step * from;
		for (int r = 0; r < rows; r++, s += step, d += PITCH)
			for (int k = 0; k < 8; k++) {
				uint32_t c = s[k >> 2] >> 8 * (k & 3) & 255;

				if (c && it->mask >> 4 * k & 1)
					d[it->pal & I_HFLIP ? 7 - k : k] = pal[c];
			}
	}
}
/* 256 dots of mode 7.  x, y: 10 bits before the point, at the top of the word; k: step of x, step of y, map, dots, palette */
static void m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k)
{
	const uint8_t *map = at(uint8_t, k[2]), *pix = at(uint8_t, k[3]);
	const uint16_t *pal = at(uint16_t, k[4]);

	for (int i = 0; i < 256; i++, x += k[0], y += k[1])
		*to++ = pal[pix[(uint32_t)map[y >> 25 << 7 | x >> 25] << 6 | (y >> 22 & 7) << 3 | (x >> 22 & 7)]];
}
#define m7_line_flat m7_line
#else
extern void draw_items(const item_t *it, int n, int rows, uint16_t *to, int from);
extern void draw_items8(const item_t *it, int n, int rows, uint16_t *to, int from);
extern void m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
extern void m7_line_flat(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);	/* the same if k[1] is 0 */
#endif

/* ---------------------------------------------------------------- tiles */

static uint32_t unpack(uint32_t t, unsigned bits)
{
	const uint8_t *v = vram(t * bits * 8);
	uint32_t *o = bits == 2 ? W.t2 + t * 8 : bits == 4 ? W.t4 + t * 8 : W.t8 + t * 16, all = 0, hole = 0, state;

	for (int r = 0; r < 8; r++, v += 2) {
		uint32_t w = 0;

		if (bits == 8) {
			uint32_t b = 0;

			for (unsigned p = 0; p < 8; p++) {
				w |= spread8l[v[(p >> 1) * 16 + (p & 1)]] << p;
				b |= spread8h[v[(p >> 1) * 16 + (p & 1)]] << p;
			}
			*o++ = w;
			*o++ = b;
			all |= w | b;
			hole |= ((w - 0x01010101) & ~w & 0x80808080) | ((b - 0x01010101) & ~b & 0x80808080);
			continue;
		}
		w = spread[v[0]] | spread[v[1]] << 1;
		if (bits == 4)
			w |= spread[v[16]] << 2 | spread[v[17]] << 3;
		*o++ = w;
		all |= w;
		hole |= (w - 0x11111111) & ~w & 0x88888888;
	}
	state = !all ? 3 : hole ? 1 : 2;
	(bits == 2 ? W.s2 : bits == 4 ? W.s4 : W.s8)[t] = (uint8_t)state;
	return state;
}

/* ---------------------------------------------------------------- colours */

static uint16_t steps[2][3][32];	/* what becomes of the 32 steps of red, green and blue in the sets 0 and 1 */

static uint32_t math15(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)
{
	uint32_t r = 0;

	for (int s = 0; s < 15; s += 5) {
		int x = (int)(a >> s & 31), y = (int)(b >> s & 31);

		x = minus ? x - y : x + y;
		if (half)
			x >>= 1;
		r |= (uint32_t)(x < 0 ? 0 : x > 31 ? 31 : x) << s;
	}
	return r;
}
static uint16_t finish(uint32_t c)	/* brightness, and the order of the console */
{
	const uint8_t *s = snes_sixth[R[0] & 15];

	return (uint16_t)(s[c & 31] >> 1 << 11 | s[c >> 5 & 31] << 5 | s[c >> 10 & 31] >> 1);
}
static uint16_t in_set(int k, uint32_t c)
{
	return (uint16_t)(k < WITH ? steps[k][0][c & 31] | steps[k][1][c >> 5 & 31] | steps[k][2][c >> 10] : k == WITH ? c | MARK : c);
}
static void one_colour(int k, uint32_t i)
{
	uint16_t c = in_set(k, cg[i]);

	W.pal[k][i] = c;
	if (i < 128)
		W.two[k][(i & ~3u) * 4 + (i & 3)] = c;
}
static uint32_t math_key;		/* fixed colour | minus << 15 | half << 16 */
/* before a set is used */
static void need_set(int k)
{
	uint32_t key = k == PLAIN ? R[0] & 15 : (R[0] & 15) << 17 | math_key;

	if (set_ok >> k & 1 && (k >= WITH || set_key[k] == key))
		return;
	if (k < WITH) {
		set_key[k] = key;
		for (uint32_t i = 0; i < 32; i++) {
			uint32_t c = i | i << 5 | i << 10;

			c = finish(k == MATH ? math15(c, math_key & 0x7fff, math_key >> 15 & 1, math_key >> 16) : c);
			steps[k][0][i] = (uint16_t)(c & 0xf800);
			steps[k][1][i] = (uint16_t)(c & 0x07e0);
			steps[k][2][i] = (uint16_t)(c & 0x001f);
		}
	}
	for (uint32_t i = 0; i < 128; i++)
		one_colour(k, i);
	for (uint32_t i = 128; i < 256; i++)
		W.pal[k][i] = in_set(k, cg[i]);
	set_ok |= 1u << k;
	direct_ok &= ~(1u << k);
	if (pair_ok[k]) {		/* lists of items may lead to them */
		pair_ok[k] = 0;
		layer_gen = ++gen;
	}
}
static uint32_t direct(uint32_t c, uint32_t p)	/* BBGGGRRR and three lower bits bgr */
{
	return (c & 7) << 2 | (p & 1) << 1 | (c >> 3 & 7) << 7 | (p >> 1 & 1) << 6 | (c >> 6) << 13 | (p >> 2) << 12;
}
static void need_direct(int k)
{
	if (direct_ok >> k & 1)
		return;
	for (uint32_t i = 0; i < 8 * 256; i++)
		W.direct[k][i] = k >= NUMBER ? (uint16_t)(MARK | (uint32_t)(k - NUMBER) << 13 | i) : in_set(k, direct(i & 255, i >> 8));
	if (k >= NUMBER)
		W.direct[k][0] = 0;	/* mode 7: nothing here */
	direct_ok |= 1u << k;
}
static void make_pairs(int k, uint32_t p)
{
	const uint16_t *c = W.pal[k] + p * 16;
	uint32_t *o = W.pair[k] + p * 256;

	for (uint32_t i = 0; i < 16; i++, o += 16) {
		uint32_t hi = (uint32_t)c[i] << 16;

		for (uint32_t j = 0; j < 16; j += 4) {
			o[j] = hi | c[j]; o[j + 1] = hi | c[j + 1]; o[j + 2] = hi | c[j + 2]; o[j + 3] = hi | c[j + 3];
		}
	}
	pair_ok[k] |= 1u << p;
}
static void new_colour(uint32_t i, uint32_t c)
{
	cg[i] = (uint16_t)c;
	for (int k = 0; k < NUMBER; k++) {
		uint32_t *o = W.pair[k] + (i & ~15u) * 16;

		if (!(set_ok >> k & 1))
			continue;
		one_colour(k, i);
		if (i >= 128 || !(pair_ok[k] >> (i >> 4) & 1))
			continue;
		c = W.pal[k][i];
		for (uint32_t j = 0; j < 16; j++) {
			o[j * 16 + (i & 15)] = (o[j * 16 + (i & 15)] & 0xffff0000) | c;
			o[(i & 15) * 16 + j] = (o[(i & 15) * 16 + j] & 0xffff) | c << 16;
		}
	}
}

/* ---------------------------------------------------------------- windows: 4 bits for each dot, 32 words */

static void range(uint32_t *m, uint32_t l, uint32_t r)	/* sets l..r */
{
	for (uint32_t x = l & ~7u; x <= r; x += 8) {
		uint32_t w = ~0u;

		if (x < l)
			w &= ~0u << 4 * (l - x);
		if (x + 7 > r)
			w &= ~0u >> 4 * (x + 7 - r);
		m[x >> 3] |= w;
	}
}
/* select: 4 bits of 2123-5, logic: 2 bits of 212A-B; m: where the window is; 0: nowhere */
static int window(uint32_t *m, uint32_t select, uint32_t logic)
{
	uint32_t a[32], b[32];

	if (!(select & 10))
		return 0;
	memset(a, 0, sizeof(a));
	memset(b, 0, sizeof(b));
	if (select & 2)
		range(a, R[0x26], R[0x27]);
	if (select & 8)
		range(b, R[0x28], R[0x29]);
	for (int i = 0; i < 32; i++) {
		uint32_t x = select & 1 ? ~a[i] : a[i], y = select & 4 ? ~b[i] : b[i];

		m[i] = !(select & 8) ? x : !(select & 2) ? y : logic == 0 ? x | y : logic == 1 ? x & y : logic == 2 ? x ^ y : ~(x ^ y);
	}
	return 1;
}
static vis_t vis[2][5];
static uint32_t vis_for[2];
static void visible(int sub)
{
	if (vis_for[sub] == win_gen)
		return;
	vis_for[sub] = win_gen;
	for (int l = 0; l < 5; l++) {
		vis_t *v = &vis[sub][l];
		uint32_t m[32], any = 0, all = ~0u;

		memset(v->w + 1, 255, 128);
		if (R[sub ? 0x2f : 0x2e] >> l & 1 &&
		    window(m, R[0x23 + (l >> 1)] >> (l & 1) * 4 & 15, (l < 4 ? R[0x2a] >> 2 * l : R[0x2b]) & 3))
			for (int i = 0; i < 32; i++)
				v->w[i + 1] = ~m[i];
		for (int i = 1; i <= 32; i++) {
			any |= v->w[i];
			all &= v->w[i];
		}
		v->all = all == ~0u;
		v->none = !any;
	}
}
static uint32_t mask_at(const vis_t *v, int x)		/* for 8 dots from x on, x may be -7..255 */
{
	uint32_t i = (uint32_t)(x + 8) >> 3, s = 4 * ((uint32_t)x & 7);

	return s ? v->w[i] >> s | v->w[i + 1] << (32 - s) : v->w[i];
}
static uint32_t turned(uint32_t w)			/* dot 0 <-> dot 7 */
{
	w = w >> 16 | w << 16;
	w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
	return (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
}

/* ---------------------------------------------------------------- backgrounds of tiles */

static const uint8_t depths[8][4] = {
	{ 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 }, { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 8, 0, 0, 0 }
};

/* where the palettes of a layer lie in set k; there are 32 bytes from one to the next, with direct colour 512 */
static const uint16_t *palettes(int layer, unsigned depth, int k)
{
	if (depth == 2)
		return W.two[k] + (R[5] & 7 ? 0 : layer * 8 * 16);
	if (depth == 8 && R[0x30] & 1) {
		need_direct(k);
		return W.direct[k];
	}
	return W.pal[k];
}
/* the items of the row of tiles that has line bgy of the layer */
static void bg_items(rowlist_t *li, int layer, unsigned depth, uint32_t bgy, int k, const uint16_t *pal, const vis_t *v)
{
	uint32_t sc = R[7 + layer], hofs = R[SCROLL + 2 * layer] & 1023;
	uint32_t big = R[5] >> (4 + layer) & 1, sh = 3 + big;
	uint32_t row = bgy >> sh & 31, base = (sc & 0xfc) << 9, other = sc & 1 ? 0x400 : 0;
	const uint16_t *map;
	const uint32_t *tiles = depth == 2 ? W.t2 : depth == 4 ? W.t4 : W.t8;
	const uint8_t *state = depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8;
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t palstep = depth != 8 ? 32 : R[0x30] & 1 ? 512 : 0, words = depth == 8 ? 2 : 1, col = hofs >> 3;
	item_t *i0 = li->it[0], *i1 = li->it[1];

	if (sc & 2 && bgy >> sh & 32)
		base += sc & 1 ? 0x1000 : 0x800;
	li->edge[0] = li->edge[1] = NULL;
	for (int x = 0; x <= 256; x += 8, col++) {
		uint32_t mc = col >> big, e, t, s;
		item_t *i;

		map = (const uint16_t *)(const void *)vram(base + (mc & 32 ? other * 2 : 0));
		e = map[row * 32 + (mc & 31)];
		t = e & 1023;
		if (big) {
			t += (col ^ e >> 14) & 1;
			t += ((bgy >> 3 ^ e >> 15) & 1) << 4;
			t &= 1023;
		}
		t = (first + t) & many;
		s = state[t];
		if (s != 1) {
			if (!s)
				s = unpack(t, depth);
			if (s == 3)
				continue;
		}
		i = e & 0x2000 ? i1++ : i0++;
		i->mask = ~0u;
		if (!v->all) {
			uint32_t m = mask_at(v, x - (int)(hofs & 7));

			if (~m) {
				s = 1;
				i->mask = e & 0x4000 ? turned(m) : m;
			}
		} else if (!(x & 255)) {
			s = 1;
			li->edge[x >> 8] = i;
		}
		i->src = adr(tiles + t * 8 * words + (e & 0x8000 ? 7 * words : 0));
		i->dst = x * 2;
		if (s == 2 && depth == 4) {
			uint32_t p = e >> 10 & 7;

			if (!(pair_ok[k] >> p & 1))
				make_pairs(k, p);
			i->pal = adr(W.pair[k] + p * 256) | I_FULL | (e >> 13 & 6);
			continue;
		}
		i->pal = (adr(pal) + (e >> 10 & 7) * palstep) | (depth == 8 ? s - 1 : 0) | (e >> 13 & 6);
	}
	li->n[0] = (int)(i0 - li->it[0]);
	li->n[1] = (int)(i1 - li->it[1]);
}
/* a layer that moves sideways by less than a tile, line by line, keeps its items; only the tiles at the edges change */
static void bg_edges(rowlist_t *li, uint32_t fine)
{
	for (int k = 0; k < 2; k++) {
		item_t *i = li->edge[k];
		uint32_t m = k ? ~(~0u << 4 * fine) : ~0u << 4 * fine;

		if (i)
			i->mask = i->pal & I_HFLIP ? turned(m) : m;
	}
	li->fine = fine;
}
static void draw_bg(uint16_t *dst, int line, int rows, int layer, unsigned depth, int pri, int sub, int k)
{
	uint32_t bgy = (R[SCROLL + 1 + 2 * layer] + (uint32_t)line) & 1023, n, hofs = R[SCROLL + 2 * layer] & 1023;
	const uint16_t *pal = palettes(layer, depth, k);
	const vis_t *v = &vis[sub][layer];

	for (int r = 0; r < rows; r += (int)n, bgy = (bgy + n) & 1023) {	/* one or two rows of tiles */
		rowlist_t *li = &W.lists[sub][layer][bgy >> 3 & 1];

		n = 8 - (bgy & 7);
		if (n > (uint32_t)(rows - r))
			n = (uint32_t)(rows - r);
		if (li->row != bgy >> 3 || li->col != hofs >> 3 || li->layer_gen != layer_gen || li->vis_gen != win_gen ||
		    li->pal != adr(pal) || (li->fine != (hofs & 7) && !v->all)) {
			bg_items(li, layer, depth, bgy, k, pal, v);
			li->row = bgy >> 3;
			li->col = hofs >> 3;
			li->layer_gen = layer_gen;
			li->vis_gen = win_gen;
			li->pal = adr(pal);
			bg_edges(li, hofs & 7);
		} else if (li->fine != (hofs & 7))
			bg_edges(li, hofs & 7);
		if (li->n[pri])
			(depth == 8 ? draw_items8 : draw_items)(li->it[pri], li->n[pri], (int)n, dst + r * PITCH - (hofs & 7), (int)(bgy & 7));
	}
}

/* ---------------------------------------------------------------- sprites */

static sprite_t spr[2 * 128];		/* one that goes over the lower edge of the 256 lines comes twice */
static int nspr;
static uint8_t zone[30][256], nzone[30];	/* the sprites on lines 8 * z .. 8 * z + 7, the first in front */
static uint8_t oddly[240];		/* this line has to be drawn dot by dot */
static uint8_t over[240];		/* the two flags of 213E */
static uint8_t crowd[241];		/* how many are on a line */

static void find_sprites(void)
{
	static const uint8_t wide[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 16, 32 }, { 16, 32 } };
	static const uint8_t high[8][2] = { { 8, 16 }, { 8, 32 }, { 8, 64 }, { 16, 32 }, { 16, 64 }, { 32, 64 }, { 32, 64 }, { 32, 32 } };
	const uint8_t *wd = wide[R[1] >> 5], *hg = high[R[1] >> 5];
	int16_t more[241], tiles[241];
	int least = 4, sum = 0, all = 0, small = R[0x33] >> 1 & 1;

	nspr = 0;
	memset(nzone, 0, sizeof(nzone));
	memset(more, 0, sizeof(more));
	memset(tiles, 0, sizeof(tiles));
	memset(oddly, 0, sizeof(oddly));
	memset(over, 0, sizeof(over));
	for (uint32_t j = 0; j < 128; j++) {
		uint32_t i = (R[FIRST] + j) & 127, hi = sn.oam[512 + (i >> 2)] >> 2 * (i & 3);
		const uint8_t *o = sn.oam + 4 * i;
		int x = o[0] - (hi & 1 ? 256 : 0), y = o[1], w = wd[hi >> 1 & 1], h = hg[hi >> 1 & 1] >> small, n;

		if (x != -256 && x <= -w)
			continue;
		/* tiles that count; at -256 all of them do, though none is seen */
		n = x == -256 ? w >> 3 : x < 0 ? (w + x + 7) >> 3 : x + w > 256 ? (256 - x + 7) >> 3 : w >> 3;
		for (; y > -h; y -= 256) {
			sprite_t *s = &spr[nspr];
			int from = y < 0 ? 0 : y, to = y + h > 239 ? 239 : y + h;

			if (from >= to)
				continue;
			more[from]++;
			more[to]--;
			tiles[from] = (int16_t)(tiles[from] + n);
			tiles[to] = (int16_t)(tiles[to] - n);
			s->x = (int16_t)x;
			s->y = (int16_t)y;
			s->w = (uint8_t)w;
			s->h = (uint8_t)h;
			s->tile = (uint16_t)(o[2] | (o[3] & 1) << 8);
			s->pal = o[3] >> 1 & 7;
			s->pri = o[3] >> 4 & 3;
			s->flip = o[3] >> 6;
			for (int z = from >> 3; z <= (to - 1) >> 3; z++)
				zone[z][nzone[z]++] = (uint8_t)nspr;
			/* A sprite hides those behind it even where a layer then hides itself.  Seldom two of different priority
			 * lie over each other that way */
			if (s->pri > least)
				for (const sprite_t *f = spr; f < s; f++)
					if (f->pri < s->pri && f->x < x + w && x < f->x + f->w)
						for (int l = f->y > from ? f->y : from; l < to && l < f->y + f->h; l++)
							oddly[l] = 1;
			if (s->pri < least)
				least = s->pri;
			nspr++;
		}
	}
	for (int l = 0; l < 239; l++) {
		sum += more[l];
		all += tiles[l];
		crowd[l] = (uint8_t)sum;
		if (small)
			oddly[l] = 1;
		if (sum <= 32 && all <= 34)
			continue;
		oddly[l] = 1;
		if (sum > 32) {
			int n = 0;

			over[l] = 0x40;
			for (int j = 0, t = 0; n < 32; j++) {	/* only the tiles of the first 32 count */
				const sprite_t *s = &spr[zone[l >> 3][j]];

				if (l < s->y || l >= s->y + s->h)
					continue;
				n++;
				t += s->x == -256 ? s->w >> 3 : s->x < 0 ? (s->w + s->x + 7) >> 3 : s->x + s->w > 256 ? (256 - s->x + 7) >> 3 : s->w >> 3;
				if (t > 34)
					over[l] = 0xc0;
			}
		} else
			over[l] = 0x80;
	}
	sprites_new = 0;
}
static uint32_t sprite_tile(uint32_t tile, uint32_t row, uint32_t col)
{
	uint32_t a = ((R[1] & 7) << 14) + (((tile + (row >> 3 << 4)) & 0xf0) | ((tile + col) & 15)) * 32;

	if (tile & 0x100)
		a += ((R[1] >> 3 & 3) + 1) << 13;
	return (a & 0xffff) >> 5;
}
static void draw_sprites(uint16_t *dst, int line, int rows, int pri, int plain, int math, const vis_t *v)
{
	int y0 = line - 1, z = y0 >> 3;		/* a block with sprites never crosses the border of a zone */

	for (int j = nzone[z] - 1; j >= 0; j--) {
		const sprite_t *s = &spr[zone[z][j]];
		int y, end;

		if (s->pri != pri || s->y >= y0 + rows || s->y + s->h <= y0)
			continue;
		y = s->y > y0 ? s->y : y0;
		end = s->y + s->h < y0 + rows ? s->y + s->h : y0 + rows;
		while (y < end) {
			uint32_t in = (uint32_t)(y - s->y), n = 8 - (in & 7), flip = (uint32_t)s->flip << 1;
			uint32_t pal = adr(W.pal[s->pal >= 4 ? math : plain] + 128 + s->pal * 16) | flip;
			item_t it[8], *i = it;

			if (n > (uint32_t)(end - y))
				n = (uint32_t)(end - y);
			if (flip & I_VFLIP)		/* one that is higher than wide turns each half for itself */
				in ^= s->w - 1u;
			for (int c = 0; c < s->w; c += 8) {
				int x = s->x + c;
				uint32_t q, state, m = ~0u;

				if (x <= -8 || x > 255)
					continue;
				q = sprite_tile(s->tile, in, (uint32_t)(flip & I_HFLIP ? s->w - 8 - c : c) >> 3);
				state = W.s4[q];
				if (!state)
					state = unpack(q, 4);
				if (state == 3)
					continue;
				if (!v->all || (uint32_t)x > 248) {
					m = mask_at(v, x);
					if (!m)
						continue;
					if (flip & I_HFLIP)
						m = turned(m);
				}
				i->src = adr(W.t4 + q * 8 + (in & 7));
				i->dst = ((y - y0) * PITCH + x) * 2;
				i->pal = pal;
				i++->mask = m;
			}
			if (i != it)
				draw_items(it, (int)(i - it), (int)n, dst, 0);
			y += (int)n;
		}
	}
}

/* ---------------------------------------------------------------- line by line: numbers of colours
 * MARK | priority << 13 | number, or 0: nothing here */

static uint16_t number[5][2][256];
static const uint16_t *seen[5][2];	/* [layer][what the second screen sees, the main screen]: in number, or in room */
static uint16_t room[4][16 + 512 + 16];
static struct { uint32_t y, hofs, vofs, gen, bg3x, bg3y, mosaic; } same[4];	/* what they were made from */

static void number_sprites(int line)	/* as ppu.c does it */
{
	uint16_t *o = number[4][0];
	int l = line - 1, in = 0, tiles = 0;
	const sprite_t *list[32];

	seen[4][0] = seen[4][1] = o;
	memset(o, 0, 512);
	for (int j = 0; j < nzone[l >> 3] && in < 32; j++) {
		const sprite_t *s = &spr[zone[l >> 3][j]];

		if (l >= s->y && l < s->y + s->h)
			list[in++] = s;
	}
	while (in--) {
		const sprite_t *s = list[in];
		uint32_t row = (uint32_t)(l - s->y);

		if (R[0x33] & 2)
			row = row * 2 + (uint32_t)field;
		if (s->flip & 2)
			row ^= s->w - 1u;
		for (int c = 0; c < s->w; c += 8) {
			int x = s->x + c;
			uint32_t q, w, k;

			if (s->x != -256 && (x <= -8 || x > 255))
				continue;
			if (tiles++ == 34)
				return;
			if (x <= -8)
				continue;
			q = sprite_tile(s->tile, row, (uint32_t)(s->flip & 1 ? s->w - 8 - c : c) >> 3);
			if (!W.s4[q])
				unpack(q, 4);
			w = W.t4[q * 8 + (row & 7)];
			if (s->flip & 1)
				w = turned(w);
			k = MARK | (uint32_t)s->pri << 13 | (128u + s->pal * 16u);
			for (int p = x; w; w >>= 4, p++)
				if (w & 15 && p >= 0 && p < 256)
					o[p] = (uint16_t)(k | (w & 15));
		}
	}
}
static uint32_t map_entry(int n, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
	uint32_t sc = R[7 + n], a = (sc & 0xfc) << 8;

	x /= w;
	y /= h;
	a += (y & 31) << 5 | (x & 31);
	if (sc & 1 && x & 32)
		a += 0x400;
	if (sc & 2 && y & 32)
		a += sc & 1 ? 0x800 : 0x400;
	return vword(a);
}
static void number_bg(int layer, unsigned depth, int line)
{
	uint32_t mode = R[5] & 7, hires = mode == 5 || mode == 6, mosaic = R[6] >> layer & 1, size = (R[6] >> 4) + 1;
	uint32_t w = hires || R[5] >> (4 + layer) & 1 ? 16 : 8, h = R[5] >> (4 + layer) & 1 ? 16 : 8;
	uint32_t y = mosaic ? mosaic_line[line] : (uint32_t)line, hofs = R[SCROLL + 2 * layer], vofs = R[SCROLL + 1 + 2 * layer];
	uint32_t first = (R[0x0b + (layer >> 1)] >> (layer & 1) * 4 & 7) * (1024 / depth), many = 8192 / depth - 1;
	uint32_t small = R[5] & 0x40 ? 16 : 8, is_direct = depth == 8 && R[0x30] & 1;
	uint16_t *o = room[layer] + 16 - (hofs & 7) * (1 + hires);

	if (hires && R[0x33] & 1)		/* the two pictures show every other line */
		y = y * 2 + (mosaic ? 0u : (uint32_t)field);
	if (same[layer].y == y && same[layer].hofs == hofs && same[layer].vofs == vofs && same[layer].gen == layer_gen &&
	    same[layer].bg3x == R[SCROLL + 4] && same[layer].bg3y == R[SCROLL + 5] && same[layer].mosaic == R[6])
		return;				/* the same block of the mosaic */
	same[layer].y = y;
	same[layer].hofs = hofs;
	same[layer].vofs = vofs;
	same[layer].gen = layer_gen;
	same[layer].bg3x = R[SCROLL + 4];
	same[layer].bg3y = R[SCROLL + 5];
	same[layer].mosaic = R[6];
	memset(room[layer], 0, sizeof(room[layer]));
	for (uint32_t c = 0; c <= 32; c++) {
		uint32_t x = c * 8 + (hofs & ~7u), ay = y + vofs, e, row, k;

		if (c && mode && !(mode & 1)) {	/* 2, 4 and 6: BG3 holds other scroll values for each column but the first */
			uint32_t bx = (c - 1) * 8 + (R[SCROLL + 4] & ~7u), by = R[SCROLL + 5], valid = 0x2000u << layer;
			uint32_t ex = map_entry(2, bx, by, small, small), ey = mode == 4 ? 0 : map_entry(2, bx, by + 8, small, small);

			if (mode == 4 && ex & 0x8000) {	/* one value; its highest bit says for which direction */
				ey = ex;
				ex = 0;
			}
			if (ex & valid)
				x = c * 8 + (ex & 0x3f8);
			if (ey & valid)
				ay = y + (ey & 0x3ff);
		}
		x <<= hires;
		e = map_entry(layer, x, ay, w, h);
		row = ay & (h - 1);
		if (e & 0x8000)
			row ^= h - 1;
		k = e >> 10 & 7;
		k = MARK | (e & 0x2000) | (is_direct ? k << 8 : depth == 8 ? 0 : depth == 4 ? k << 4 : k * 4 + (mode ? 0 : (uint32_t)layer * 32));
		for (uint32_t part = 0; part <= hires; part++, x += 8, o += 8) {
			uint32_t col = (x & (w - 1)) >> 3, t, a, b = 0;

			if (e & 0x4000)
				col ^= (w - 1) >> 3;
			t = (first + ((e + col + (row >> 3) * 16) & 0x3ff)) & many;
			if (!(depth == 2 ? W.s2 : depth == 4 ? W.s4 : W.s8)[t])
				unpack(t, depth);
			if (depth == 8) {
				a = W.t8[t * 16 + (row & 7) * 2];
				b = W.t8[t * 16 + (row & 7) * 2 + 1];
				for (int i = 0; i < 8; i++) {
					uint32_t p = (i < 4 ? a : b) >> 8 * (i & 3) & 255;

					if (p)
						o[e & 0x4000 ? 7 - i : i] = (uint16_t)(k | p);
				}
				continue;
			}
			a = (depth == 2 ? W.t2 : W.t4)[t * 8 + (row & 7)];
			if (e & 0x4000)
				a = turned(a);
			for (int i = 0; a; i++, a >>= 4)
				if (a & 15)
					o[i] = (uint16_t)(k | (a & 15));
		}
	}
	o = room[layer] + 16;
	seen[layer][0] = seen[layer][1] = o;
	if (mosaic) {
		uint16_t *to = number[layer][0];

		seen[layer][0] = seen[layer][1] = to;
		for (uint32_t i = 0; i < 256; ) {
			uint16_t v = o[i << hires];

			for (uint32_t end = i + size < 256 ? i + size : 256; i < end; )
				to[i++] = v;
		}
	} else if (hires) {
		seen[layer][0] = number[layer][0];
		seen[layer][1] = number[layer][1];
		for (uint32_t i = 0; i < 256; i++) {
			number[layer][0][i] = o[i * 2];
			number[layer][1][i] = o[i * 2 + 1];
		}
	}
}

/* one line of numbers over what is there already */
static void put_numbers(uint16_t *to, const uint16_t *from, uint32_t pri, const vis_t *v, const uint16_t *plain, const uint16_t *math)
{
	for (int i = 1; i <= 32; i++, to += 8, from += 8) {
		uint32_t m = v->w[i];

		if (!m || !(from[0] | from[1] | from[2] | from[3] | from[4] | from[5] | from[6] | from[7]))
			continue;
		for (int x = 0; x < 8; x++, m >>= 4)
			if ((uint32_t)from[x] >> 13 == (4 | pri) && m & 1)
				to[x] = ((from[x] & 0xc0) == 0xc0 ? math : plain)[from[x] & 0x7ff];
	}
}

/* ---------------------------------------------------------------- mode 7 */

#ifdef GATE		/* see ppu.c */
#define no_fraction(v) (v)
#else
#define no_fraction(v) ((v) & ~63)
#endif
static int cut13(int v) { return v < 0 ? v | 0x1c00 : v & ~0x1c00; }

static void mode7_memory(void)
{
	if (!memory7_new)
		return;
	memory7_new = 0;
	for (uint32_t i = 0; i < 1024; i++) {
		const uint8_t *v = sn.vram + i * 64;

		if (!W.m7old[i])
			continue;
		W.m7old[i] = 0;
		for (uint32_t j = i * 32; j < i * 32 + 32 && j < 16384; j++, v += 2) {
			W.m7map[j] = v[0];
			W.m7pix[j] = v[1];
		}
	}
}
typedef struct { int x, y, dx, dy; } turn_t;
static turn_t mode7_start(int y)
{
	int a = (int16_t)R[MATRIX], b = (int16_t)R[MATRIX + 1], c = (int16_t)R[MATRIX + 2], d = (int16_t)R[MATRIX + 3];
	int cx = (int16_t)R[MATRIX + 4], cy = (int16_t)R[MATRIX + 5];
	int ox = cut13((int16_t)R[SCROLL7] - cx), oy = cut13((int16_t)R[SCROLL7 + 1] - cy);
	turn_t t = { 0, 0, a, c };

	if (R[0x1a] & 2)
		y ^= 255;
	t.x = no_fraction(a * ox) + no_fraction(b * oy) + no_fraction(b * y) + cx * 256;
	t.y = no_fraction(c * ox) + no_fraction(d * oy) + no_fraction(d * y) + cy * 256;
	if (R[0x1a] & 1) {
		t.x += a * 255;
		t.y += c * 255;
		t.dx = -a;
		t.dy = -c;
	}
	return t;
}
/* does the line stay inside of the 1024 x 1024 dots?  If both ends do */
static int mode7_inside(turn_t t)
{
	return !((t.x | t.y | (t.x + 255 * t.dx) | (t.y + 255 * t.dy)) >> 8 & ~1023);
}
static void mode7_draw(uint16_t *to, turn_t t, const uint16_t *pal)
{
	uint32_t k[5] = { (uint32_t)t.dx << 14, (uint32_t)t.dy << 14, adr(W.m7map), adr(W.m7pix), adr(pal) };

	if (t.dy)
		m7_line(to, (uint32_t)t.x << 14, (uint32_t)t.y << 14, k);
	else
		m7_line_flat(to, (uint32_t)t.x << 14, (uint32_t)t.y << 14, k);
}
/* layer 1 takes the highest bit of a dot as its priority */
static void number_mode7(int layer, int line)
{
	uint32_t size = (R[6] >> 4) + 1;
	uint16_t *o = number[layer][1];
	turn_t t = mode7_start(R[6] & 1 ? mosaic_line[line] : line);
	const uint16_t *pal = palettes(0, layer ? 4 : 8, NUMBER);

	same[layer].gen = 0;

	if (!(R[0x1a] & 0x80) || mode7_inside(t))
		mode7_draw(o, t, pal);
	else
		for (int i = 0; i < 256; i++, t.x += t.dx, t.y += t.dy) {
			uint32_t x = (uint32_t)(t.x >> 8), y = (uint32_t)(t.y >> 8), tile = W.m7map[(y >> 3 & 127) * 128 + (x >> 3 & 127)];

			if ((x | y) & ~1023u)
				tile = R[0x1a] & 0x40 ? 0 : 256;	/* nothing outside */
			o[i] = tile < 256 ? pal[W.m7pix[tile * 64 + (y & 7) * 8 + (x & 7)]] : 0;
		}
	if (layer)
		for (int i = 0; i < 256; i++)
			o[i] = (uint16_t)(o[i] & 127 ? MARK | (o[i] & 128) << 6 | (o[i] & 127) : 0);
	if (R[6] >> layer & 1)
		for (uint32_t i = 0, left = 0, last = 0; i < 256; i++) {
			if (!left--) {
				last = o[i];
				left = size - 1;
			}
			o[i] = (uint16_t)last;
		}
	seen[layer][0] = seen[layer][1] = o;
}

/* ---------------------------------------------------------------- one block of one screen */

typedef struct { uint8_t layer, pri; } order_t;		/* layer 4: sprites; from back to front */
static const order_t order_0[] = { {3,0}, {2,0}, {4,0}, {3,1}, {2,1}, {4,1}, {1,0}, {0,0}, {4,2}, {1,1}, {0,1}, {4,3}, {9,0} };
static const order_t order_1[] = { {2,0}, {4,0}, {2,1}, {4,1}, {1,0}, {0,0}, {4,2}, {1,1}, {0,1}, {4,3}, {9,0} };
static const order_t order_1h[] = { {2,0}, {4,0}, {4,1}, {1,0}, {0,0}, {4,2}, {1,1}, {0,1}, {4,3}, {2,1}, {9,0} };
static const order_t order_2[] = { {1,0}, {4,0}, {0,0}, {4,1}, {1,1}, {4,2}, {0,1}, {4,3}, {9,0} };

static uint32_t numbered;		/* layers that are drawn from number[] */
static int whole7;			/* mode 7: there is nothing behind the first layer but one colour */

static void fill(uint16_t *to, int n, uint32_t c)
{
	uint32_t *d = (uint32_t *)(void *)to, *end = d + n / 2;

	for (c |= c << 16; d != end; d += 8)
		d[0] = d[1] = d[2] = d[3] = d[4] = d[5] = d[6] = d[7] = c;
}
/* plain, math: the sets for layers without and with colour math; back: the colour behind all */
static void screen(uint16_t *dst, int line, int rows, uint32_t on, int sub, int plain, int math, uint32_t with, uint32_t back)
{
	uint32_t mode = R[5] & 7;

	need_set(plain);
	need_set(math);
	visible(sub);
	if (!whole7 || !(on & 1) || vis[sub][0].none)
		fill(dst, rows * 256, back);
	for (const order_t *o = mode == 0 ? order_0 : mode == 1 ? R[5] & 8 ? order_1h : order_1 : order_2; o->layer < 9; o++) {
		int l = o->layer, k = with >> l & 1 ? math : plain;

		if (!(on >> l & 1) || vis[sub][l].none)
			continue;
		if (l == 4) {
			if (numbered & 16)
				put_numbers(dst, seen[4][0], o->pri, &vis[sub][4], W.pal[plain], W.pal[k]);
			else
				draw_sprites(dst, line, rows, o->pri, plain, k, &vis[sub][4]);
		} else if (numbered >> l & 1) {
			const uint16_t *pal = l || depths[mode][0] != 8 || !(R[0x30] & 1) ? W.pal[k] : palettes(0, 8, k);

			put_numbers(dst, seen[l][!sub], o->pri, &vis[sub][l], pal, pal);
		} else if (mode != 7)
			draw_bg(dst, line, rows, l, depths[mode][l], o->pri, sub, k);
		else if (!o->pri) {
			uint16_t *pal = (uint16_t *)(uintptr_t)palettes(0, 8, k), was = pal[0];

			pal[0] = (uint16_t)back;	/* no tile uses this one */
			for (int r = 0; r < rows; r++) {
				uint16_t *d = dst + r * PITCH;

				mode7_draw(d, mode7_start(line + r), pal);
				for (int i = 1; !vis[sub][0].all && i <= 32; i++, d += 8)
					for (uint32_t x = 0, m = ~vis[sub][0].w[i]; m; x++, m >>= 4)
						if (m & 1)
							d[x] = (uint16_t)back;
			}
			pal[0] = was;
		}
	}
}

/* ---------------------------------------------------------------- math between two screens */

#define BOTH(c) ((c) | (c) << 16)
/* two dots at a time: a and b (or a - b), with 5 bits a colour; more than 31 is 31 */
static inline __attribute__((always_inline)) uint32_t sum(uint32_t a, uint32_t b, uint32_t minus, uint32_t half)
{
	uint32_t x, m, top;

	a &= BOTH(0x7fffu);
	b &= BOTH(0x7fffu);
	if (minus)			/* 31 - (31 - a + b) */
		a ^= BOTH(0x7fffu);
	x = a ^ b;
	m = (a & b) + (x >> 1 & BOTH(0x3defu));		/* half of the sum */
	if (half && !minus)
		return m;
	top = m & BOTH(0x4210u);
	m = (m ^ top) << 1 | (x & BOTH(0x0421u)) | top | (top - (top >> 4));
	if (!minus)
		return m;
	m ^= BOTH(0x7fffu);
	return half ? m >> 1 & BOTH(0x3defu) : m;
}
static inline __attribute__((always_inline)) uint32_t finish2(uint32_t c, int full)	/* two dots; bits 15 are left out */
{
	const uint16_t *red = steps[0][0], *green = steps[0][1], *blue = steps[0][2];

	if (full)
		return (c & BOTH(0x1fu)) << 11 | (c & BOTH(0x3e0u)) << 1 | (c >> 4 & BOTH(0x20u)) | (c >> 10 & BOTH(0x1fu));
	return red[c & 31] | green[c >> 5 & 31] | blue[c >> 10 & 31] |
	       (uint32_t)(red[c >> 16 & 31] | green[c >> 21 & 31] | blue[c >> 26 & 31]) << 16;
}
#ifdef GATE
#define FULL 0				/* there the full brightness is another one */
#else
#define FULL ((R[0] & 15) == 15)
#endif
static void finish_all(const uint16_t *from, uint16_t *to, int n)
{
	const uint32_t *f = (const uint32_t *)(const void *)from;
	uint32_t *t = (uint32_t *)(void *)to;

	need_set(PLAIN);
	if (FULL)
		for (; n > 0; n -= 2)
			*t++ = finish2(*f++, 1);
	else
		for (; n > 0; n -= 2)
			*t++ = finish2(*f++, 0);
}
/* main and second screen -> the picture */
static inline __attribute__((always_inline)) void mix_as(const uint16_t *main, const uint16_t *second, uint16_t *to, int n, uint32_t minus, uint32_t half, int full)
{
	const uint32_t *x = (const uint32_t *)(const void *)main, *y = (const uint32_t *)(const void *)second;
	uint32_t *t = (uint32_t *)(void *)to;

	for (; n > 0; n -= 2, y++) {
		uint32_t p = *x++, f = p >> 15 & BOTH(1u), q, h, r;

		if (f) {
			q = *y;
			h = q >> 15 & BOTH(1u);
			if (!half || !h)
				r = sum(p, q, minus, 0);
			else if (h == BOTH(1u))
				r = sum(p, q, minus, 1);
			else {
				h = (h << 16) - h;			/* FFFF where it is halved */
				r = (sum(p, q, minus, 1) & h) | (sum(p, q, minus, 0) & ~h);
			}
			if (f != BOTH(1u)) {
				f = (f << 16) - f;
				r = (r & f) | (p & ~f);
			}
			p = r;
		}
		*t++ = finish2(p, full);
	}
}
static void mix_screens(const uint16_t *main, const uint16_t *second, uint16_t *to, int n, uint32_t op)
{
	need_set(PLAIN);
	switch ((op >> 6 & 3) | (FULL ? 4 : 0)) {
	case 0: mix_as(main, second, to, n, 0, 0, 0); break;
	case 1: mix_as(main, second, to, n, 0, 1, 0); break;
	case 2: mix_as(main, second, to, n, 1, 0, 0); break;
	case 3: mix_as(main, second, to, n, 1, 1, 0); break;
	case 4: mix_as(main, second, to, n, 0, 0, 1); break;
	case 5: mix_as(main, second, to, n, 0, 1, 1); break;
	case 6: mix_as(main, second, to, n, 1, 0, 1); break;
	case 7: mix_as(main, second, to, n, 1, 1, 1); break;
	}
}

/* 512 dots: the second screen shows its dots left of those of the main screen, and is treated like the main dot before */
static void mix_wide(uint16_t *to, const uint16_t *main, const uint16_t *second, const uint32_t *win, uint32_t dark, uint32_t does)
{
	uint32_t op = R[0x31], minus = op >> 7 & 1, two = R[0x30] & 2, fix = R[FIXED];
	uint32_t did = 0, black = 0, halved = 0, fixed = 0, before = 0;

	for (int x = 0; x < 256; x++) {
		uint32_t in = win[x >> 3] >> 4 * (x & 7) & 1, c = black ? 0 : second[x] & 0x7fffu, front = second[x] >> 15;

		to[x * 2] = (uint16_t)(did ? math15(c, fixed ? fix : before, minus, halved) : c);
		before = main[x] & 0x7fffu;
		black = dark >> in & 1;
		did = main[x] >> 15 & does >> in;
		fixed = !two || !front;
		halved = op & 0x40 && !black && !(two && !front);
		c = black ? 0 : before;
		to[x * 2 + 1] = (uint16_t)(did ? math15(c, fixed ? fix : second[x] & 0x7fffu, minus, halved) : c);
	}
}

/* ---------------------------------------------------------------- one block */

/* where the lines go.  With interlace each line has a row from this picture and one from the picture before */
static uint16_t *rows_of(int line, int rows, int is_wide)
{
	int laced = R[0x33] & 1, f = laced ? field : 0, size = is_wide ? 512 : 256;
	uint16_t *to = is_wide ? W.wide[f][line - 1] : W.picture[f][line - 1];

	for (int r = 0; r < rows; r++) {
		int row = (line - 1 + r) * 2;
		uint16_t *t = to + r * size;
		const uint16_t *is = (const uint16_t *)((uintptr_t)t | (uintptr_t)is_wide);

		newest[line - 1 + r] = (uint16_t)(row + f);
		if (!laced || alone) {
			where[row] = where[row + 1] = is;
			continue;
		}
		if (where[row + !f] == is) {		/* the older half lies where the new one goes */
			uint16_t *o = is_wide ? W.wide[!f][line - 1 + r] : W.picture[!f][line - 1 + r];

			memcpy(o, t, (size_t)size * 2);
			where[row + !f] = (const uint16_t *)((uintptr_t)o | (uintptr_t)is_wide);
		}
		where[row + f] = is;
	}
	return to;
}
static int block(int line, int most)	/* gives back how many lines are done */
{
	static const uint8_t there[8] = { 15, 7, 3, 3, 3, 3, 1, 1 };
	uint32_t mode = R[5] & 7, here = there[mode] | 16 | (mode == 7 && R[0x33] & 0x40 ? 2 : 0);
	uint32_t on = R[0x2c] & here, on2 = R[0x2d] & here, cgw = R[0x30], op = R[0x31], fix = R[FIXED];
	uint32_t hires = mode == 5 || mode == 6 || R[0x33] & 8, does = 3, dark = 0, with, any = 0, win[32], in = 0, out = 0;
	int n = most, y = line - 1, z = y >> 3, uniform = 1, two;
	uint16_t *dst;

	numbered = 0;
	if (hires && n > MIXED)
		n = MIXED;
	if ((on | on2) & 16) {
		if ((nzone[z] || nzone[z < 29 ? z + 1 : z]) && n > 8 - (y & 7))
			n = 8 - (y & 7);
		for (int i = 0; i < n; i++) {
			if (oddly[y + i] && crowd[y + i]) {
				if (i)
					n = i;
				else {
					n = 1;
					any = 1;
					numbered |= 16;
				}
				break;
			}
			any |= crowd[y + i];
		}
		if (!any) {
			on &= ~16u;
			on2 &= ~16u;
		}
	}
	/* what has to be drawn line by line? */
	if (mode == 2 || mode >= 4)
		numbered |= here & 15;
	if (R[6] & 15 && !(R[6] < 16 && mosaic_line[line] == line))
		numbered |= R[6] & 15;
	numbered &= on | on2;
	whole7 = 0;
	if (mode == 7) {
		mode7_memory();
		if ((on | on2) & 1 && !((on | on2) & 2) && !(R[6] & 1) && !(numbered & 16)) {
			whole7 = 1;
			for (int i = 0; whole7 && any && i < nzone[z]; i++)
				whole7 = spr[zone[z][i]].pri != 0;
			for (int r = 0; whole7 && R[0x1a] & 0x80 && r < n; r++)
				if (!mode7_inside(mode7_start(line + r))) {
					if (r)
						n = r;
					else
						whole7 = 0;
					break;
				}
		}
		if (whole7)
			numbered &= ~1u;
	}
	if (numbered) {
		n = 1;
		for (int l = 0; l < 4; l++)
			if (numbered >> l & 1) {
				if (mode == 7)
					number_mode7(l, line);
				else
					number_bg(l, depths[mode][l], line);
			}
		if (numbered & 16)
			number_sprites(line);
	}

	/* colour math: does and dark have bit 0 for dots outside of the window and bit 1 for those inside */
	with = op & 63 & (on | 32);
	two = cgw & 2 && on2;
	if (!two && !fix && !(op & 0x40 && !(cgw & 2)))
		with = 0;			/* adding nothing */
	switch (cgw >> 4 & 3) {
	case 1: does = 2; break;
	case 2: does = 1; break;
	case 3: with = 0; break;
	}
	switch (cgw >> 6) {
	case 1: dark = 1; break;
	case 2: dark = 2; break;
	case 3: dark = 3; break;
	}
	memset(win, 0, sizeof(win));
	if (((with && does != 3) || (dark && dark != 3)) && window(win, R[0x25] >> 4, R[0x2b] >> 2 & 3)) {
		for (int i = 0; i < 32; i++) {
			in |= win[i];
			out |= ~win[i];
		}
		if (in && out)
			uniform = (!with || does == 3) && (dark == 0 || dark == 3);
		else if (in) {
			does = does >> 1 ? 3 : 0;
			dark = dark >> 1 ? 3 : 0;
		}
	}
	if (uniform && !in) {
		does = does & 1 ? 3 : 0;
		dark = dark & 1 ? 3 : 0;
	}
	if (!does)
		with = 0;

	if (!hires && uniform && !(two && with) && !(dark && with)) {
		dst = rows_of(line, n, 0);
		math_key = fix | (op & 0x80) << 8 | (uint32_t)(op & 0x40 && !(cgw & 2)) << 16;
		if (dark)
			fill(dst, n * 256, 0);
		else {
			uint32_t back = with & 32 ? math15(cg[0], fix, op & 0x80, math_key >> 16) : cg[0];

			screen(dst, line, n, on, 0, PLAIN, with & 31 ? MATH : PLAIN, with, finish(back));
		}
		return n;
	}
	if (n > MIXED)
		n = MIXED;
	screen(W.mainb, line, n, on, 0, WITHOUT, WITH, with, cg[0] | (with & 32 ? MARK : 0));
	if (hires || two)
		screen(W.subb, line, n, on2, 1, WITH, WITH, 0, hires ? cg[0] : fix);
	else
		fill(W.subb, n * 256, fix | (cgw & 2 ? 0 : MARK));
	if (hires) {
		dst = rows_of(line, n, 1);
		for (int r = 0; r < n; r++) {
			uint16_t room[512];

			mix_wide(room, W.mainb + r * 256, W.subb + r * 256, win, dark, does);
			finish_all(room, dst + r * 512, 512);
		}
		return n;
	}
	if (does != 3 || dark)
		for (int i = 0; i < 32; i++) {		/* 8 dots at a time */
			uint32_t black = (dark & 1 ? ~win[i] : 0) | (dark & 2 ? win[i] : 0);
			uint32_t none = (does & 1 ? 0 : ~win[i]) | (does & 2 ? 0 : win[i]);
			uint32_t *m = (uint32_t *)(void *)W.mainb + i * 4, *s = (uint32_t *)(void *)W.subb + i * 4;

			if (!(black | none))
				continue;
			for (int k = 0; k < 4; k++, m++, s++, black >>= 8, none >>= 8) {
				uint32_t b = (black & 1) * 0x7fff | (black >> 4 & 1) * 0x7fff0000;
				uint32_t f = (none & 1) << 15 | (none >> 4 & 1) << 31, h = (black & 1) << 15 | (black >> 4 & 1) << 31;

				for (int r = 0; r < n; r++) {
					m[r * 128] &= ~(b | f);
					s[r * 128] &= ~h;	/* black is not halved */
				}
			}
		}
	dst = rows_of(line, n, 0);
	if (with)
		mix_screens(W.mainb, W.subb, dst, n * 256, op);
	else
		finish_all(W.mainb, dst, n * 256);
	return n;
}

/* ---------------------------------------------------------------- what changes */

static uint32_t value(unsigned i)	/* what counts of a register now */
{
	if (i >= SCROLL && i < SCROLL + 8)
		return sn.scroll[i - SCROLL];
	if (i >= MATRIX && i < MATRIX + 6)
		return (uint16_t)sn.m7[i - MATRIX];
	if (i == FIXED)
		return sn.fixed;
	if (i == SCROLL7 || i == SCROLL7 + 1)
		return (uint16_t)sn.m7[6 + i - SCROLL7];
	if (i == FIRST)
		return sn.reg[0x03] & 0x80 ? sn.oam_addr >> 2 & 127u : 0;
	if ((i >= 0x02 && i <= 0x04) || (i >= 0x15 && i <= 0x19) || i == 0x21 || i == 0x22)
		return 0;			/* nothing that is seen */
	return sn.reg[i];
}
static void change(unsigned i, uint32_t v)
{
	uint32_t old;

	if (i >= COLOUR) {
		new_colour(i - COLOUR, v);
		return;
	}
	old = R[i];
	R[i] = v;
	if (i == 0x01 || i == FIRST || (i == 0x33 && (old ^ v) & 2))
		sprites_new = 1;
	if (i == 0x05 || (i >= 0x07 && i <= 0x0c) || (i == 0x30 && (old ^ v) & 1))
		layer_gen = ++gen;
	if ((i >= 0x23 && i <= 0x2b) || i == 0x2e || i == 0x2f)
		win_gen = ++gen;
}
static __attribute__((noinline)) void note(unsigned i, uint32_t v)
{
	W.log[logged++] = (uint32_t)i << 16 | v;
	if (logged == LOG)
		ppu_finish();
}
/* a register was written, and lines wait */
void painter_change(unsigned r)
{
	uint32_t v = value(r);

	if (v != now[r])
		note(r, now[r] = v);
	if (painter_waits && (r == SCROLL || r == SCROLL + 1) && (v = value(r - SCROLL + SCROLL7)) != now[r - SCROLL + SCROLL7])
		note(r - SCROLL + SCROLL7, now[r - SCROLL + SCROLL7] = v);
}
void painter_colour(unsigned i, uint16_t c)	/* before it changes */
{
	if (sn.cgram[i * 2] == (c & 255) && sn.cgram[i * 2 + 1] == c >> 8)
		return;
	if (painter_waits)
		note(COLOUR + i, c);
	else
		colours_new = 1;
}
void painter_vram(unsigned a)		/* before it changes */
{
	if (painter_waits)
		ppu_finish();
	W.dirty[a >> 6] = memory_new = 1;
}
void painter_oam(void)
{
	if (painter_waits)
		ppu_finish();
	sprites_new = 1;
}
void painter_new(void)			/* everything may be new */
{
	painter_waits = 0;
	memset(W.dirty, 1, sizeof(W.dirty));
	memory_new = colours_new = sprites_new = 1;
}

static void begin(void)			/* the first line that waits */
{
	if (memory_new) {
		uint32_t *d = (uint32_t *)(void *)W.dirty;

		memory_new = 0;
		memory7_new = 1;
		layer_gen = ++gen;
		for (uint32_t i = 0; i < 256; i++) {
			if (!d[i])
				continue;
			for (uint32_t c = i * 4; c < i * 4 + 4; c++)
				if (W.dirty[c]) {
					memset(W.s2 + c * 4, 0, 4);
					W.s4[c * 2] = W.s4[c * 2 + 1] = 0;
					W.s8[c] = 0;
					W.m7old[c] = 1;
				}
			d[i] = 0;
		}
	}
	if (colours_new) {
		colours_new = 0;
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = (sn.cgram[i * 2] | (uint32_t)sn.cgram[i * 2 + 1] << 8) & 0x7fff;

			if (c != cg[i])
				new_colour(i, c);
		}
	}
	for (unsigned i = 0; i < VALUES; i++) {
		uint32_t v = value(i);

		now[i] = v;
		if (v != R[i])
			change(i, v);
	}
	field = sn.field;
	alone = snes_alone;
	logged = 0;
	painter_waits = 1;
}
void ppu_finish(void)			/* draws the lines that wait */
{
	uint32_t done = 0;

	if (!painter_waits)
		return;
	painter_waits = 0;
	for (int l = first_line, to; l <= last_line; l = to + 1) {
		for (; done < mark[l]; done++)
			change(W.log[done] >> 16, W.log[done] & 0xffff);
		for (to = l; to < last_line && mark[to + 1] == mark[l]; )
			to++;
		if (R[0] & 0x80) {
			if (!blind)
				fill(rows_of(l, to + 1 - l, 0), (to + 1 - l) * 256, 0);
			continue;
		}
		if (sprites_new)
			find_sprites();
		for (int i = l; i <= to; i++)
			sn.obj_over |= over[i - 1];
		for (int i = l; !blind && i <= to; ) {
			/* cut where the rows of tiles of the first layer do */
			int n = 8 - (int)((R[SCROLL + 1] + (uint32_t)i) & 7);

			i += block(i, n > to + 1 - i ? to + 1 - i : n);
		}
	}
	if (logged > done)
		colours_new = 1;
}
/* the first line of a picture, or something else that is new */
static __attribute__((noinline)) void begin_at(unsigned v, int is_blind)
{
	ppu_finish();
	if (v == 1) {
		snes_wide = 0;
		sn.mosaic_size = 0;		/* a block begins */
	}
	begin();
	first_line = (int)v;
	last_line = (int)v - 1;
	blind = is_blind;
}
void ppu_line(void)			/* small, because it comes between two lines of the program */
{
	unsigned v = sn.v, mode = sn.reg[0x05] & 7;
	int is_blind = snes_blind && !sn.frame_done;	/* see ppu.c */

	if (!painter_waits || (int)v != last_line + 1 || is_blind != blind)
		begin_at(v, is_blind);
	if (v - sn.mosaic_from >= sn.mosaic_size) {
		sn.mosaic_from = (uint16_t)v;
		sn.mosaic_size = (uint8_t)((sn.reg[0x06] >> 4) + 1);
	}
	if ((mode == 5 || mode == 6 || sn.reg[0x33] & 8) && !(sn.reg[0x00] & 0x80) && !is_blind)
		snes_wide = 1;
	if (sn.reg[0x03] & 0x80 || now[FIRST])
		painter_change(FIRST);
	last_line = (int)v;
	mark[v] = (uint16_t)logged;
	mosaic_line[v] = (uint8_t)sn.mosaic_from;
}

/* the picture as the player wants it; room is as large as the largest one */
const uint16_t *painter_show(unsigned lines, unsigned laced, uint16_t *room)
{
	unsigned rows = laced ? lines * 2 : lines, y = 0;
	uint16_t *to = room;

	if (!laced) {			/* most of the time it is there already */
		const uint16_t *is = snes_wide ? W.wide[0][0] : W.picture[0][0];

		while (y < rows && where[newest[y]] == (const uint16_t *)((uintptr_t)(is + y * (snes_wide ? 512 : 256)) | snes_wide))
			y++;
		if (y == rows)
			return is;
	}
	for (y = 0; y < rows; y++) {
		uintptr_t w = (uintptr_t)where[laced ? y : newest[y]];
		const uint16_t *from = (const uint16_t *)(w & ~(uintptr_t)1);

		for (unsigned x = 0; x < 256; x++) {
			unsigned a = w & 1 ? from[x * 2] : from[x], b = w & 1 ? from[x * 2 + 1] : a;

			if (snes_wide)
				*to++ = (uint16_t)a;
			*to++ = (uint16_t)b;
		}
	}
	return room;
}

/* room for all of it, at a round address: some loops put numbers into the low bits of an address */
int painter_place(void)
{
	enum { ROUND = 4096 };
	uint8_t *p;

	if (painter)
		return 1;
	if (!(p = calloc(1, sizeof(W) + ROUND)))
		return 0;
	painter = (struct painter *)(void *)(((uintptr_t)p + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	for (uint32_t i = 0; i < 256; i++)
		for (uint32_t b = 0; b < 8; b++)
			if (i & 0x80 >> b) {
				spread[i] |= 1u << 4 * b;
				if (b < 4)
					spread8l[i] |= 1u << 8 * b;
				else
					spread8h[i] |= 1u << 8 * (b - 4);
			}
	for (uint32_t i = 1; i < 256; i++)
		W.pal[NUMBER][i] = (uint16_t)(MARK | i);
	for (int i = 0; i < SCREEN_ROWS; i++)
		where[i] = W.picture[0][i / 2];
	set_ok = 1u << NUMBER | 1u << (NUMBER + 1);
	gen = layer_gen = win_gen = 1;
	return 1;
}
