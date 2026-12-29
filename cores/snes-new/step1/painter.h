/* SPDX-License-Identifier: MIT
 *
 * painter.h: draws a Super NES picture from picture memory and the list of register writes.
 * A test piece for speed (issue 37, step 1).
 *
 * Written from the list of the PPU's registers (LIB/SNES.INC of github.com/PeterLemon/SNES) and
 * general knowledge of the hardware, and compared with recorded pictures.  No source of an emulator
 * was read for it.
 *
 * The design:
 * - The picture is cut into bands in which no register changes, and those into blocks of up to 8
 *   lines (4 KiB of finished pixels, a quarter of the data cache).  One block is finished, all layers
 *   from back to front, before the next begins.
 * - Tiles are kept unpacked: one word for the 8 pixels of a row, 4 bits each.  "Empty" and "no hole in
 *   it" are known for each tile, so empty tiles cost nothing and full ones are drawn without a test.
 * - The map of a layer is read once for a block, not once for a line.  It gives a list of items, one
 *   for each tile; a short loop (draw_items, in assembly) draws them.  Sprites give items too.
 * - Windows and the edges of the screen are a mask of 4 bits a pixel, ANDed to the row of the tile.
 * - Colours in the palettes are finished: brightness and colour math with the fixed colour are done
 *   in the palette, not in the pixels.  Only math between two screens needs a pass over the pixels,
 *   which does two at a time.
 */
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t src, dst, pal, mask; } item_t;	/* src: the tile's top row on the screen; dst: is added to
							 * where the block lies; pal: address | flags */
enum { I_FULL = 1, I_HFLIP = 2, I_VFLIP = 4 };

#define FLAG 0x0020		/* in 565, the lowest bit of green: free, because the console has 5 bits */
#define PITCH 512
#define BLOCK 8
#ifndef MIXED
#define MIXED 4		/* lines in a block when two screens are mixed */
#endif

typedef struct {
	/* memories, as the program wrote them */
	uint8_t *vram, *cgram, *oam;
	uint32_t reg[64];
	/* unpacked tiles: [0] 2 bits a pixel, [1] 4 bits, [2] 8 bits */
	uint32_t *t2, *t4, *t8;
	uint8_t *s2, *s4, *s8;		/* 0 to be unpacked, 1 has holes, 2 full, 3 empty */
	/* finished colours: plain, with fixed-colour math, for the main screen of a pass, for the sub screen */
	uint16_t *pal[4], *pal2[4];
	uint32_t pal_ok;		/* bit: these four are right */
	uint16_t back[4];
	/* two pixels of 4 bits -> their two colours, for the 8 background palettes of 16 colours, made when needed */
	uint32_t *pair[4];
	uint8_t pair_ok[4];
	/* sprites */
	uint32_t obj_ok;
	uint32_t cgadd, cgbyte, oamadd, oambyte;
	uint16_t *fb;
	uint8_t *m7map8, *m7pix;	/* the map and the pixels of mode 7, separated */
} painter_t;

static painter_t P;
static uint32_t spread[256];		/* bit 7 -> the lowest nibble: the left pixel comes first */
static uint32_t spread8l[256], spread8h[256];
/* the items of one row of tiles of a layer, for both priorities.  They stay while nothing of the layer changes: a
 * change of colours in the middle of a tile, line by line, does not read the map again */
typedef struct {
	uint32_t row, col, fine, layer_gen, vis_gen, pal;
	int n[2];
	item_t *edge[2];		/* the tiles at the left and the right edge, if they have items */
	item_t it[2][34];
} rowlist_t;
static rowlist_t *lists;		/* [screen][layer][2 rows in turn] */
static uint32_t layer_gen[4], win_gen, gen;
static uint16_t *bufs;			/* a block of the sub screen, when the two screens are mixed */

#ifndef USE_C
extern void draw_items(const item_t *i, int n, int rows, uint8_t *to, int from);
extern void draw_items8(const item_t *i, int n, int rows, uint8_t *to, int from);
extern void m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
extern void m7_line_flat(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k);
extern void mix_add(uint16_t *a, const uint16_t *b, uint16_t *to, int pairs);
extern void mix_add_all(const uint16_t *a, const uint16_t *b, uint16_t *to, int pairs);
extern void colours(const uint16_t *cg, uint16_t *o, const uint16_t *st, int n);
#endif

static inline uint32_t adr(const void *p) { return (uint32_t)(uintptr_t)p; }

/* ---- the simple versions of what is in assembly ---- */
/* from: the first row of the tile to draw, counted on the screen */
static void c_draw_items(const item_t *it, int n, int rows, uint8_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = (const uint32_t *)(uintptr_t)it->src;
		uint8_t *d = to + it->dst;
		const uint16_t *pal = (const uint16_t *)(uintptr_t)(it->pal & ~31u);
		int step = it->pal & I_VFLIP ? -1 : 1;

		s += step * from;
		if (it->pal & I_FULL) pal = (const uint16_t *)(uintptr_t)(it->pal & ~1023u);
		for (int r = 0; r < rows; r++, s += step, d += PITCH) {
			uint32_t w = *s & it->mask;

			for (int k = 0; w; k++, w >>= 4)
				if (w & 15)	/* in the table of pairs, the colour of the left pixel of the pair w, 0 */
					((uint16_t *)(void *)d)[it->pal & I_HFLIP ? 7 - k : k] = pal[(w & 15) * (it->pal & I_FULL ? 2 : 1)];
		}
	}
}
static void c_draw_items8(const item_t *it, int n, int rows, uint8_t *to, int from)
{
	for (; n-- > 0; it++) {
		const uint32_t *s = (const uint32_t *)(uintptr_t)it->src;
		uint8_t *d = to + it->dst;
		const uint16_t *pal = (const uint16_t *)(uintptr_t)(it->pal & ~31u);
		int step = it->pal & I_VFLIP ? -2 : 2;

		s += step * from;
		for (int r = 0; r < rows; r++, s += step, d += PITCH)
			for (int k = 0; k < 8; k++) {
				uint32_t c = s[k >> 2] >> 8 * (k & 3) & 255;

				if (c && it->mask >> 4 * k & 1)
					((uint16_t *)(void *)d)[it->pal & I_HFLIP ? 7 - k : k] = pal[c];
			}
	}
}
/* x, y: 10 bits before the point, at the top of the word; k: step of x, step of y, map, pixels, palette, pixels to draw */
static void c_m7_line(uint16_t *to, uint32_t x, uint32_t y, const uint32_t *k)
{
	const uint8_t *map = (const uint8_t *)(uintptr_t)k[2], *pix = (const uint8_t *)(uintptr_t)k[3];
	const uint16_t *pal = (const uint16_t *)(uintptr_t)k[4];

	for (uint32_t i = k[5]; i; i--, x += k[0], y += k[1])
		*to++ = pal[pix[(uint32_t)map[y >> 25 << 7 | x >> 25] << 6 | (y >> 22 & 7) << 3 | (x >> 22 & 7)]];
}
#ifdef USE_C
#define draw_items c_draw_items
#define draw_items8 c_draw_items8
#define m7_line c_m7_line
#define m7_line_flat c_m7_line
#endif

/* ---- tiles ---- */
static int unpack4(uint32_t t)			/* 32 bytes of picture memory -> 8 words */
{
	const uint8_t *v = P.vram + t * 32;
	uint32_t *o = P.t4 + t * 8, all = 0, hole = 0;

	for (int r = 0; r < 8; r++, v += 2) {
		uint32_t w = spread[v[0]] | spread[v[1]] << 1 | spread[v[16]] << 2 | spread[v[17]] << 3;

		*o++ = w;
		all |= w;
		hole |= (w - 0x11111111) & ~w & 0x88888888;
	}
	return P.s4[t] = !all ? 3 : hole ? 1 : 2;
}
static int unpack2(uint32_t t)
{
	const uint8_t *v = P.vram + t * 16;
	uint32_t *o = P.t2 + t * 8, all = 0, hole = 0;

	for (int r = 0; r < 8; r++, v += 2) {
		uint32_t w = spread[v[0]] | spread[v[1]] << 1;

		*o++ = w;
		all |= w;
		hole |= (w - 0x11111111) & ~w & 0x88888888;
	}
	return P.s2[t] = !all ? 3 : hole ? 1 : 2;
}
static int unpack8(uint32_t t)
{
	const uint8_t *v = P.vram + t * 64;
	uint32_t *o = P.t8 + t * 16, all = 0, hole = 0;

	for (int r = 0; r < 8; r++, v += 2) {
		uint32_t a = 0, b = 0;
		static const uint8_t at[8] = { 0, 1, 16, 17, 32, 33, 48, 49 };

		for (int p = 0; p < 8; p++) {
			a |= spread8l[v[at[p]]] << p;
			b |= spread8h[v[at[p]]] << p;
		}
		*o++ = a;
		*o++ = b;
		all |= a | b;
		hole |= ((a - 0x01010101) & ~a & 0x80808080) | ((b - 0x01010101) & ~b & 0x80808080);
	}
	return P.s8[t] = !all ? 3 : hole ? 1 : 2;
}

/* ---- colours ---- */
static uint8_t bright[16][32];
static uint16_t to565(uint32_t c, const uint8_t *b)
{
	return (uint16_t)(b[c & 31] << 11 | b[c >> 5 & 31] << 6 | b[c >> 10 & 31]);
}
static uint32_t fixed15(void) { return P.reg[0x32]; }	/* kept as 15 bits, see write_reg */
static uint32_t math15(uint32_t a, uint32_t b, int sub, int half)
{
	uint32_t r = 0;

	for (int s = 0; s < 15; s += 5) {
		int x = (int)(a >> s & 31), y = (int)(b >> s & 31);

		x = sub ? x - y : x + y;
		if (half) x >>= 1;
		r |= (uint32_t)(x < 0 ? 0 : x > 31 ? 31 : x) << s;
	}
	return r;
}
/* what becomes of each of the 32 steps of red, green and blue; together, because the assembly wants them so */
static uint16_t steps[4][3][32] __attribute__((aligned(64)));
#define step_r(k) steps[k][0]
#define step_g(k) steps[k][1]
#define step_b(k) steps[k][2]
#ifdef USE_C
static void colours(const uint16_t *cg, uint16_t *o, const uint16_t *st, int n)
{
	for (; n--; cg++) *o++ = st[*cg & 31] | st[32 + (*cg >> 5 & 31)] | st[64 + (*cg >> 10)];
}
#endif
static inline void one_colour(int k, uint32_t i)
{
	uint32_t c = ((const uint16_t *)(const void *)P.cgram)[i];

	c = step_r(k)[c & 31] | step_g(k)[c >> 5 & 31] | step_b(k)[c >> 10];
	P.pal[k][i] = (uint16_t)c;
	if (i < 32) {				/* the palettes of 4 colours, each with room for 16 */
		P.pal2[k][(i & ~3u) * 4 + (i & 3)] = (uint16_t)c;
		if (!i) P.back[k] = (uint16_t)c;
	}
}
static void make_pairs(int k, uint32_t p)
{
	const uint16_t *c = P.pal[k] + p * 16;
	uint32_t *o = P.pair[k] + p * 256;

	for (uint32_t i = 0; i < 16; i++, o += 16) {
		uint32_t hi = (uint32_t)c[i] << 16;

		for (uint32_t j = 0; j < 16; j += 4) {
			o[j] = hi | c[j]; o[j + 1] = hi | c[j + 1]; o[j + 2] = hi | c[j + 2]; o[j + 3] = hi | c[j + 3];
		}
	}
	P.pair_ok[k] |= (uint8_t)(1u << p);
}
static void change_pairs(int k, uint32_t i)	/* colour i changed */
{
	uint32_t *o = P.pair[k] + (i & ~15u) * 16, c = P.pal[k][i];

	if (i >= 128 || !(P.pair_ok[k] >> (i >> 4) & 1)) return;
	for (uint32_t j = 0; j < 16; j++) {
		o[j * 16 + (i & 15)] = (o[j * 16 + (i & 15)] & 0xffff0000) | c;
		o[(i & 15) * 16 + j] = (o[(i & 15) * 16 + j] & 0xffff) | c << 16;
	}
}
/* 0 finished, 1 finished with fixed-colour math, 2 for the pass over the pixels, with flag, 3 without */
static void make_palette(int k)
{
	const uint8_t *b = bright[k < 2 ? P.reg[0] & 15 : 15];
	uint32_t fix = k == 1 ? fixed15() : 0, op = k == 1 ? P.reg[0x31] : 0;

	for (uint32_t i = 0; i < 32; i++) {
		uint32_t c = to565(math15(i | i << 5 | i << 10, fix, op >> 7 & 1, op >> 6 & 1), b) | (k == 2 ? FLAG : 0);

		step_r(k)[i] = (uint16_t)(c & 0xf800);
		step_g(k)[i] = (uint16_t)(c & 0x07e0);
		step_b(k)[i] = (uint16_t)(c & 0x001f);
	}
	for (uint32_t i = 0; i < 32; i++) one_colour(k, i);
	{
		const uint16_t *cg = (const uint16_t *)(const void *)P.cgram;

		colours(cg + 32, P.pal[k] + 32, steps[k][0], 224);
	}
	P.pal_ok |= 1u << k;
	P.pair_ok[k] = 0;
}
static inline void need_palette(int k) { if (!(P.pal_ok >> k & 1)) make_palette(k); }

/* ---- registers ---- */
static void write_reg(uint32_t a, uint32_t v)
{
	uint32_t old = P.reg[a];

	switch (a) {
	case 0x00: if ((old ^ v) & 15) P.pal_ok &= ~3u; break;
	case 0x01: P.obj_ok = 0; break;
	case 0x02: case 0x03:
		P.reg[a] = v;
		P.oamadd = ((P.reg[3] & 1) << 8 | P.reg[2]) << 1;
		P.obj_ok = 0;
		return;
	case 0x04:
		if (P.oamadd >= 512)
			P.oam[512 + (P.oamadd & 31)] = (uint8_t)v;
		else if (P.oamadd & 1) {
			P.oam[P.oamadd - 1] = (uint8_t)P.oambyte;
			P.oam[P.oamadd] = (uint8_t)v;
		} else
			P.oambyte = v;
		P.oamadd = (P.oamadd + 1) & 1023;
		P.obj_ok = 0;
		break;
	case 0x0d: case 0x0e: case 0x0f: case 0x10: case 0x11: case 0x12: case 0x13: case 0x14:
	case 0x1b: case 0x1c: case 0x1d: case 0x1e: case 0x1f: case 0x20:
		v = (old >> 8 | v << 8) & 0xffff;	/* the last two bytes */
		break;
	case 0x05: case 0x07: case 0x08: case 0x09: case 0x0a: case 0x0b: case 0x0c:
		if (old != v) { gen++; for (int l = 0; l < 4; l++) layer_gen[l] = gen; }
		break;
	case 0x23: case 0x24: case 0x25: case 0x26: case 0x27: case 0x28: case 0x29: case 0x2a: case 0x2b: case 0x2e: case 0x2f:
		if (old != v) win_gen = ++gen;
		break;
	case 0x21: P.cgadd = v * 2; break;
	case 0x22:
		if (P.cgadd & 1) {
			uint16_t *c = (uint16_t *)(void *)P.cgram + (P.cgadd >> 1);
			uint16_t n = (uint16_t)((v << 8 | P.cgbyte) & 0x7fff);

			if (*c != n) {
				*c = n;
				for (int k = 0; k < 4; k++) if (P.pal_ok >> k & 1) { one_colour(k, P.cgadd >> 1); change_pairs(k, P.cgadd >> 1); }
			}
		} else
			P.cgbyte = v;
		P.cgadd = (P.cgadd + 1) & 511;
		break;
	case 0x31: if ((old ^ v) & 0xc0) P.pal_ok &= ~2u; break;
	}
	P.reg[a] = v;
}
static void write_fixed(uint32_t v)
{
	uint32_t c = v & 31, f = P.reg[0x32], n = f;

	if (v & 0x20) n = (n & ~31u) | c;
	if (v & 0x40) n = (n & ~(31u << 5)) | c << 5;
	if (v & 0x80) n = (n & ~(31u << 10)) | c << 10;
	if (n != f) { P.reg[0x32] = n; P.pal_ok &= ~2u; }
}

/* ---- windows: 4 bits for each pixel, 32 words and one more at each end ---- */
static void range(uint32_t *m, uint32_t l, uint32_t r)	/* sets l..r */
{
	for (uint32_t x = l & ~7u; x <= r; x += 8) {
		uint32_t w = ~0u;

		if (x < l) w &= ~0u << 4 * (l - x);
		if (x + 7 > r) w &= ~0u >> 4 * (x + 7 - r);
		m[x >> 3] |= w;
	}
}
static int window(uint32_t *m, uint32_t sel, uint32_t log)	/* m: where the layer's window is; 0: nowhere */
{
	uint32_t a[32], b[32];

	if (!(sel & 10)) return 0;
	memset(a, 0, sizeof a);
	memset(b, 0, sizeof b);
	if (sel & 2 && P.reg[0x26] <= P.reg[0x27]) range(a, P.reg[0x26], P.reg[0x27]);
	if (sel & 8 && P.reg[0x28] <= P.reg[0x29]) range(b, P.reg[0x28], P.reg[0x29]);
	for (int i = 0; i < 32; i++) {
		uint32_t x = sel & 1 ? ~a[i] : a[i], y = sel & 4 ? ~b[i] : b[i];

		m[i] = !(sel & 8) ? x : !(sel & 2) ? y : log == 0 ? x | y : log == 1 ? x & y : log == 2 ? x ^ y : ~(x ^ y);
	}
	return 1;
}
typedef struct { uint32_t w[34]; int all; } vis_t;	/* w[1..32]: where to draw; all: everywhere */
static void visible(vis_t *v, int layer, int sub, const uint32_t *region)
{
	uint32_t m[32], sel = P.reg[0x23 + (layer >> 1)] >> (layer & 1 ? 4 : 0) & 15;
	uint32_t log = (layer < 4 ? P.reg[0x2a] >> 2 * layer : P.reg[0x2b]) & 3;

	v->all = 1;
	v->w[0] = v->w[33] = 0;
	memset(v->w + 1, 255, 128);
	if (P.reg[sub ? 0x2f : 0x2e] >> layer & 1 && window(m, sel, log)) {
		v->all = 0;
		for (int i = 0; i < 32; i++) v->w[i + 1] = ~m[i];
	}
	if (region) {
		v->all = 0;
		for (int i = 0; i < 32; i++) v->w[i + 1] &= region[i];
	}
}
static inline uint32_t mask_at(const vis_t *v, int x)	/* for 8 pixels from x on, x may be -7..255 */
{
	uint32_t i = (uint32_t)(x + 8) >> 3, s = 4 * ((uint32_t)x & 7);

	return s ? v->w[i] >> s | v->w[i + 1] << (32 - s) : v->w[i];
}
static inline uint32_t nibbles_back(uint32_t w)		/* pixel 0 <-> pixel 7 */
{
	w = w >> 16 | w << 16;
	w = (w >> 8 & 0x00ff00ff) | (w & 0x00ff00ff) << 8;
	return (w >> 4 & 0x0f0f0f0f) | (w & 0x0f0f0f0f) << 4;
}

/* ---- a layer of tiles: the items of the row of tiles that has line bgy of the layer ---- */
__attribute__((noinline)) static void bg_items(rowlist_t *li, int layer, int depth, uint32_t bgy, int kpal, const vis_t *vis)
{
	uint32_t sc = P.reg[7 + layer], hofs = P.reg[0x0d + 2 * layer] & 1023;
	uint32_t big = P.reg[5] >> (4 + layer) & 1, sh = 3 + big;
	uint32_t nba = (P.reg[0x0b + (layer >> 1)] >> (layer & 1 ? 4 : 0) & 7) << 13;
	uint32_t row = bgy >> sh & 31, base = (sc & 0xfc) << 9;
	const uint16_t *map;
	uint32_t other = sc & 1 ? 0x400 : 0;
	uint32_t *tiles = depth == 2 ? P.t2 : depth == 4 ? P.t4 : P.t8;
	uint8_t *state = depth == 2 ? P.s2 : depth == 4 ? P.s4 : P.s8;
	uint32_t first = nba >> (depth == 2 ? 4 : depth == 4 ? 5 : 6), many = depth == 2 ? 4095 : depth == 4 ? 2047 : 1023;
	const uint16_t *pal = depth == 2 ? P.pal2[kpal] : P.pal[kpal];
	uint32_t palstep = depth == 8 ? 0 : 32, words = depth == 8 ? 2 : 1, col = hofs >> 3;
	item_t *i0 = li->it[0], *i1 = li->it[1];

	if (sc & 2 && bgy >> sh & 32)
		base += sc & 1 ? 0x1000 : 0x800;
	map = (const uint16_t *)(const void *)(P.vram + ((base + row * 64) & 0xffff));
	li->edge[0] = li->edge[1] = NULL;
	for (int x = 0; x <= 256; x += 8, col++) {
		uint32_t mc = col >> big, e, t, s;
		item_t *i;

		e = map[(mc & 31) + (mc & 32 ? other : 0)];
		t = e & 1023;
		if (big) {
			t += (col ^ e >> 14) & 1;
			t += ((bgy >> 3 ^ e >> 15) & 1) << 4;
			t &= 1023;
		}
		t = (first + t) & many;
		s = state[t];
		if (s != 1) {
			if (!s) s = (uint32_t)(depth == 2 ? unpack2(t) : depth == 4 ? unpack4(t) : unpack8(t));
			if (s == 3) continue;
		}
		i = e & 0x2000 ? i1++ : i0++;
		i->mask = ~0u;
		if (!vis->all) {
			uint32_t m = mask_at(vis, x - (int)(hofs & 7));

			if (~m) {
				s = 1;
				i->mask = e & 0x4000 ? nibbles_back(m) : m;
			}
		} else if (!(x & 255)) {
			s = 1;
			li->edge[x >> 8] = i;
		}
		i->src = adr(tiles + t * 8 * words + (e & 0x8000 ? 7 * words : 0));
		i->dst = (uint32_t)x * 2;
		if (s == 2 && depth == 4) {
			uint32_t p = e >> 10 & 7;

			if (!(P.pair_ok[kpal] >> p & 1)) make_pairs(kpal, p);
			i->pal = adr(P.pair[kpal] + p * 256) | I_FULL | (e >> 13 & 6);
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
		uint32_t m = k ? (fine ? ~(~0u << 4 * fine) : 0) : ~0u << 4 * fine;

		if (i) i->mask = i->pal & I_HFLIP ? nibbles_back(m) : m;
	}
	li->fine = fine;
}

/* ---- sprites ---- */
static struct { int16_t x, y; uint8_t w, h, pri, pal; uint16_t tile; uint8_t flip, cut; } spr[128];
static int hidden_by(int k);
static int nspr;
static uint8_t zone[30][128], nzone[30];	/* the sprites on lines 8 * z .. 8 * z + 7, the first in front */
static void find_sprites(int height)
{
	static const uint8_t size[8][4] = { { 8, 8, 16, 16 }, { 8, 8, 32, 32 }, { 8, 8, 64, 64 }, { 16, 16, 32, 32 }, { 16, 16, 64, 64 }, { 32, 32, 64, 64 }, { 16, 32, 32, 64 }, { 16, 32, 32, 32 } };
	const uint8_t *z = size[P.reg[1] >> 5 & 7];
	uint32_t from = P.reg[3] & 0x80 ? P.reg[2] >> 1 & 127 : 0;

	nspr = 0;
	memset(nzone, 0, sizeof nzone);
	for (uint32_t k = 0; k < 128; k++) {
		uint32_t i = (from + k) & 127, hi = P.oam[512 + (i >> 2)] >> 2 * (i & 3);
		const uint8_t *o = P.oam + 4 * i;
		int x = o[0] - (hi & 1 ? 256 : 0), y = o[1], w = z[hi & 2], h = z[(hi & 2) + 1];

		if (y + h > 256) y -= 256;
		if (x <= -w || y >= height || y + h <= 0) continue;
		spr[nspr].x = (int16_t)x;
		spr[nspr].y = (int16_t)y;
		spr[nspr].w = (uint8_t)w;
		spr[nspr].h = (uint8_t)h;
		spr[nspr].tile = (uint16_t)(o[2] | (o[3] & 1) << 8);
		spr[nspr].pal = o[3] >> 1 & 7;
		spr[nspr].pri = o[3] >> 4 & 3;
		spr[nspr].flip = o[3] >> 6;
		spr[nspr].cut = (uint8_t)(spr[nspr].pri && hidden_by(nspr));
		for (int z = (y < 0 ? 0 : y) >> 3; z <= (y + h - 1) >> 3 && z < 30; z++) zone[z][nzone[z]++] = (uint8_t)nspr;
		nspr++;
	}
	P.obj_ok = 1;
}
/* the items of all sprites on the lines y0 .. y0 + rows - 1; because of draw_items' one number of rows, a sprite
 * that begins or ends inside goes line by line */
static inline uint32_t spr_tile(int k, uint32_t t, uint32_t cc)
{
	uint32_t a = ((P.reg[1] & 7) << 14) + ((t & 0xf0) | ((t + cc) & 15)) * 32;

	if (spr[k].tile & 0x100) a += ((P.reg[1] >> 3 & 3) + 1) << 13;
	return (a & 0xffff) >> 5;
}
/* A sprite hides those behind it even where a layer then hides itself.  Seldom two sprites of different priority
 * overlap that way; then the rows of the one behind are cut, one by one. */
static int hidden_by(int k)
{
	for (int i = 0; i < k; i++)
		if (spr[i].pri < spr[k].pri && spr[i].x < spr[k].x + spr[k].w && spr[k].x < spr[i].x + spr[i].w &&
		    spr[i].y < spr[k].y + spr[k].h && spr[k].y < spr[i].y + spr[i].h)
			return 1;
	return 0;
}
static uint32_t spr_row(int k, int c, int in);	/* the 8 pixels from column c on of line in */
static uint32_t cut_mask(int k, int x, int y)	/* which pixels x .. x + 7 of line y are free for sprite k */
{
	uint32_t m = 0;

	for (int i = 0; i < k; i++) {
		if (spr[i].pri >= spr[k].pri || y < spr[i].y || y >= spr[i].y + spr[i].h) continue;
		for (int c = 0; c < spr[i].w; c += 8) {
			int d = spr[i].x + c - x;

			if (d > -8 && d < 8) {
				uint32_t w = spr_row(i, c, y - spr[i].y);

				w |= w >> 1; w |= w >> 2;
				w = (w & 0x11111111) * 15;
				m |= d < 0 ? w >> 4 * -d : w << 4 * d;
			}
		}
	}
	return ~m;
}
__attribute__((noinline)) static void draw_sprites(int pri, int y0, int rows, uint8_t *dst, uint16_t *const *pal, const vis_t *vis, uint32_t math_pal)
{
	for (int j = nzone[y0 >> 3] - 1; j >= 0; j--) {	/* a block with sprites never crosses the border of a zone */
		int k = zone[y0 >> 3][j], ya, yb, y = spr[k].y;

		if (spr[k].pri != pri || y >= y0 + rows || y + spr[k].h <= y0) continue;
		ya = y > y0 ? y : y0;
		yb = y + spr[k].h < y0 + rows ? y + spr[k].h : y0 + rows;
		while (ya < yb) {
			int in = ya - y, n = 8 - (in & 7), cnt = 0;
			uint32_t t, fy;
			item_t it[8];

			if (n > yb - ya) n = yb - ya;
			if (spr[k].cut) n = 1;
			if (spr[k].flip & 2) in = spr[k].h - 1 - in;	/* sprites taller than wide flip in halves; none in these scenes */
			fy = (uint32_t)in & 7;
			t = spr[k].tile + ((uint32_t)in >> 3 << 4);
			for (int c = 0; c < spr[k].w; c += 8) {
				int x = spr[k].x + c;
				uint32_t cc = (uint32_t)(spr[k].flip & 1 ? spr[k].w - 8 - c : c) >> 3, q, s, m;

				if (x <= -8 || x > 255) continue;
				q = spr_tile(k, t, cc);
				s = P.s4[q];
				if (!s) s = (uint32_t)unpack4(q);
				if (s == 3) continue;
				m = ~0u;
				if (!vis->all || (uint32_t)x > 248 || spr[k].cut) {
					m = mask_at(vis, x);
					if (spr[k].cut) m &= cut_mask(k, x, ya);
					if (!m) continue;
					if (~m) { s = 1; if (spr[k].flip & 1) m = nibbles_back(m); }
				}
				it[cnt].src = adr(P.t4 + q * 8 + fy);
				it[cnt].dst = (uint32_t)((ya - y0) * PITCH + x * 2);
				it[cnt].pal = adr(pal[math_pal >> spr[k].pal & 1] + 128 + spr[k].pal * 16) | (uint32_t)spr[k].flip << 1;
				it[cnt++].mask = m;
			}
			if (cnt) draw_items(it, cnt, n, dst, 0);
			ya += n;
		}
	}
}

static uint32_t spr_row(int k, int c, int in)
{
	uint32_t q, w;

	if (spr[k].flip & 2) in = spr[k].h - 1 - in;
	q = spr_tile(k, spr[k].tile + ((uint32_t)in >> 3 << 4), (uint32_t)(spr[k].flip & 1 ? spr[k].w - 8 - c : c) >> 3);
	if (!P.s4[q]) unpack4(q);
	w = P.t4[q * 8 + ((uint32_t)in & 7)];
	return spr[k].flip & 1 ? nibbles_back(w) : w;
}

/* ---- one block of one screen ---- */
typedef struct { uint8_t layer, pri; } order_t;		/* layer 4: sprites; from back to front */
static const order_t order_0[] = { {3,0},{2,0},{4,0},{3,1},{2,1},{4,1},{1,0},{0,0},{4,2},{1,1},{0,1},{4,3} };
static const order_t order_1[] = { {2,0},{4,0},{2,1},{4,1},{1,0},{0,0},{4,2},{1,1},{0,1},{4,3} };
static const order_t order_1h[] = { {2,0},{4,0},{4,1},{1,0},{0,0},{4,2},{1,1},{0,1},{4,3},{2,1} };
static const order_t order_2[] = { {1,0},{4,0},{0,0},{4,1},{1,1},{4,2},{0,1},{4,3} };
static const order_t order_7[] = { {4,0},{0,0},{4,1},{4,2},{4,3} };

static void mode7(int y0, int rows, uint8_t *dst, const uint16_t *pal)
{
	int cx = (int)(P.reg[0x1f] << 19) >> 19, cy = (int)(P.reg[0x20] << 19) >> 19;
	int hx = (int)(P.reg[0x0d] << 19) >> 19, vy = (int)(P.reg[0x0e] << 19) >> 19;
	int a = (int16_t)P.reg[0x1b], b = (int16_t)P.reg[0x1c], c = (int16_t)P.reg[0x1d], d = (int16_t)P.reg[0x1e];
	uint32_t k[6] = { (uint32_t)a << 14, (uint32_t)c << 14, adr(P.m7map8), adr(P.m7pix), adr(pal), 256 };
	int dx = hx - cx, dy = vy - cy;

	dx = dx & 0x2000 ? dx | ~1023 : dx & 1023;
	dy = dy & 0x2000 ? dy | ~1023 : dy & 1023;
	for (int r = 0; r < rows; r++, dst += PITCH) {
		int y = y0 + r + 1;
		int x7, y7;

		if (P.reg[0x1a] & 2) y = 255 - y;
		x7 = ((a * dx)) + ((b * dy)) + ((b * y)) + cx * 256;
		y7 = ((c * dx)) + ((d * dy)) + ((d * y)) + cy * 256;
		if (c == 0)
			m7_line_flat((uint16_t *)(void *)dst, (uint32_t)x7 << 14, (uint32_t)y7 << 14, k);
		else
			m7_line((uint16_t *)(void *)dst, (uint32_t)x7 << 14, (uint32_t)y7 << 14, k);
	}
}
__attribute__((noinline)) static void fill(uint8_t *dst, int rows, uint32_t c)
{
	c |= c << 16;
	for (uint32_t *d = (uint32_t *)(void *)dst, *e = d + rows * (PITCH / 4); d != e; d += 8)
		d[0] = d[1] = d[2] = d[3] = d[4] = d[5] = d[6] = d[7] = c;
}
/* pal_plain, pal_math: the palettes for layers without and with colour math; region: where to draw, or NULL; part: 0 for
 * all, another number for each region that one state of the windows can give */
static void screen(uint8_t *dst, int y0, int rows, uint32_t on, int sub, int pal_plain, int pal_math, uint32_t math, const uint32_t *region, uint32_t part, uint32_t backc)
{
	uint32_t mode = P.reg[5] & 7;
	static vis_t vis[2][5];
	static uint32_t vis_for[2];
	static int vis_sub[2] = { -1, -1 };
	uint32_t vis_key = win_gen * 4 + part;
	const order_t *o;
	int no;
	int depth[4] = { 4, 4, 2, 0 };

	switch (mode) {
	case 0: o = order_0; no = 12; depth[0] = depth[1] = depth[3] = 2; break;
	case 1: o = P.reg[5] & 8 ? order_1h : order_1; no = 10; break;
	case 3: o = order_2; no = 8; depth[0] = 8; depth[2] = 0; break;
	case 7: o = order_7; no = 5; depth[0] = 7; depth[1] = depth[2] = 0; break;
	default: o = order_2; no = 8; depth[2] = 0; break;
	}
	need_palette(pal_plain);
	need_palette(pal_math);
	if (region) {		/* only a part of the block: pixel by pixel */
		uint16_t *d = (uint16_t *)(void *)dst;

		for (int r = 0; r < rows; r++, d += 256)
			for (int i = 0; i < 32; i++) {
				if (!region[i]) continue;
				for (int x = 0; x < 8; x++) if (region[i] >> 4 * x & 1) d[8 * i + x] = (uint16_t)backc;
			}
	} else if (!(mode == 7 && on & 1))
		fill(dst, rows, backc);
	if (sub != vis_sub[sub] || vis_for[sub] != vis_key) {
		for (int l = 0; l < 5; l++) visible(&vis[sub][l], l, sub, region);
		vis_sub[sub] = sub;
		vis_for[sub] = vis_key;
	}
	for (int i = 0; i < no; i++) {
		int l = o[i].layer, p = o[i].pri;

		if (!(on >> l & 1)) continue;
		if (l == 4) {
			uint16_t *q[2] = { P.pal[pal_plain], P.pal[pal_math] };

			if (nzone[y0 >> 3]) draw_sprites(p, y0, rows, dst, q, &vis[sub][4], math >> 4 & 1 ? 0xf0 : 0);
			continue;
		}
		if (!depth[l]) continue;
		{
			int k = math >> l & 1 ? pal_math : pal_plain;
			uint32_t bgy, n, hofs = P.reg[0x0d + 2 * l] & 1023;

			if (depth[l] == 7) {
				if (region) {
					static uint16_t line[256];

					for (int r = 0; r < rows; r++) {
						uint16_t *d = (uint16_t *)(void *)(dst + r * PITCH);

						mode7(y0 + r, 1, (uint8_t *)line, P.pal[k]);
						for (int x = 0; x < 256; x++) if (region[x >> 3] >> 4 * (x & 7) & 1) d[x] = line[x];
					}
				} else
					mode7(y0, rows, dst, P.pal[k]);
				continue;
			}
			bgy = (P.reg[0x0e + 2 * l] + (uint32_t)y0 + 1) & 1023;
			for (int at = 0; at < rows; at += (int)n, bgy = (bgy + n) & 1023) {	/* one or two rows of tiles */
				rowlist_t *li = lists + (sub * 8 + l * 2) + (bgy >> 3 & 1);
				const uint16_t *pl = depth[l] == 2 ? P.pal2[k] : P.pal[k];

				n = 8 - (bgy & 7);
				if (n > (uint32_t)(rows - at)) n = (uint32_t)(rows - at);
				if (li->row != bgy >> 3 || li->col != hofs >> 3 || li->layer_gen != layer_gen[l] || li->vis_gen != vis_key ||
				    li->pal != adr(pl) || (li->fine != (hofs & 7) && !vis[sub][l].all)) {
					bg_items(li, l, depth[l], bgy, k, &vis[sub][l]);
					li->row = bgy >> 3;
					li->col = hofs >> 3;
					li->layer_gen = layer_gen[l];
					li->vis_gen = vis_key;
					li->pal = adr(pl);
					bg_edges(li, hofs & 7);
				} else if (li->fine != (hofs & 7))
					bg_edges(li, hofs & 7);
				if (!li->n[p]) continue;
				if (depth[l] == 8) draw_items8(li->it[p], li->n[p], (int)n, dst + at * PITCH - 2 * (hofs & 7), (int)(bgy & 7));
				else draw_items(li->it[p], li->n[p], (int)n, dst + at * PITCH - 2 * (hofs & 7), (int)(bgy & 7));
			}
		}
	}
}

/* ---- the pass over the pixels: main screen, sub screen -> picture ---- */
static void mix(uint16_t *a, const uint16_t *b, uint16_t *to, int n)
{
	uint32_t op = P.reg[0x31], half = op >> 6 & 1, sub = op >> 7;
	uint32_t *x = (uint32_t *)(void *)a, *o = (uint32_t *)(void *)to;
	const uint32_t *y = (const uint32_t *)(const void *)b;
	const uint32_t F2 = FLAG | FLAG << 16;

#ifndef USE_C
	if (!half && !sub) { mix_add(a, b, to, n / 2); return; }
#endif
	for (; n > 0; n -= 2, x++, y++, o++) {
		uint32_t p = *x, q = *y;

		if ((p & F2) == F2 && !sub && (!half || (q & F2) == F2)) {
			p ^= F2;
			q &= ~F2;
			if (half) *o = (p & q) + (((p ^ q) & 0xf79ef79e) >> 1 & ~F2);
			else {
				uint32_t s = p ^ q, m = (p & q) + ((s & 0xf79ef79e) >> 1), top = m & 0x84108410;

				*o = ((m ^ top) << 1) | (s & 0x08410841 & ~F2) | top | (top - (top >> 4));
			}
			*o &= ~F2;
			continue;
		}
		uint32_t r = 0;
		for (int k = 0; k < 32; k += 16) {
			uint32_t u = p >> k & 0xffff, v = q >> k & 0xffff, w = 0;

			if (u & FLAG) {
				int h = half && v & FLAG;

				for (int s = 0; s < 16; s += s ? 5 : 6) {	/* blue at 0, green at 6, red at 11 */
					int c = (int)(u >> s & 31), d = (int)(v >> s & 31);

					c = sub ? c - d : c + d;
					if (h) c >>= 1;
					w |= (uint32_t)(c < 0 ? 0 : c > 31 ? 31 : c) << s;
				}
			} else
				w = u;
			r |= w << k;
		}
		*o = r;
	}
}
__attribute__((noinline)) static void darken(const uint16_t *s, uint16_t *d, int n, const uint8_t *b)
{
	for (; n--; s++, d++) *d = (uint16_t)(b[*s >> 11] << 11 | b[*s >> 6 & 31] << 6 | b[*s & 31]);
}

/* ---- one block: how the two screens and the fixed colour come together ---- */
static int low_sprites(int y)			/* sprites with one of the four palettes that take no part in math */
{
	for (int j = 0; j < nzone[y >> 3]; j++) if (spr[zone[y >> 3][j]].pal < 4) return 1;
	return 0;
}
static void block_of_lines(int y0, int rows)
{
	uint8_t *dst = (uint8_t *)(P.fb + y0 * 256);
	uint32_t tm = P.reg[0x2c] & 31, ts = P.reg[0x2d] & 31, cgw = P.reg[0x30], op = P.reg[0x31];
	uint32_t math = op & 63, nomath = cgw >> 4 & 3, black = cgw >> 6 & 3, fix = fixed15();
	uint32_t win[32], reg[32];
	int two;

	if (P.reg[0] & 0x80 || !(P.reg[0] & 15)) { fill(dst, rows, 0); return; }
	if ((P.reg[0x33] >> 6 & 1) == 0 && (P.reg[5] & 7) == 7) { tm &= 17; ts &= 17; }
	two = cgw & 2 && ts;
	if (nomath == 3) math = 0;
	if (!two && !fix && !(op & 0xc0)) math = 0;			/* adding nothing */
	if (!math && !black) {
		need_palette(0);
		screen(dst, y0, rows, tm, 0, 0, 0, 0, NULL, 0, P.back[0]);
		return;
	}
	if (nomath == 0 && black == 0) memset(win, 0, sizeof win);
	else if (!window(win, P.reg[0x25] >> 4 & 15, P.reg[0x2b] >> 2 & 3)) memset(win, 0, sizeof win);
	if (!two) {
		/* the fixed colour is in the palette; where math or black depends on the window, the block is drawn in parts */
		uint32_t in = 0, out = 0;

		for (int i = 0; i < 32; i++) { in |= win[i]; out |= ~win[i]; }
		for (int part = 0; part < 2; part++) {		/* 0: outside of the window, 1: inside */
			uint32_t m = math, k, b;
			const uint32_t *r = NULL;

			if (!(part ? in : out)) continue;
			if (in && out) {
				for (int i = 0; i < 32; i++) reg[i] = part ? win[i] : ~win[i];
				r = reg;
			}
			if (nomath == (part ? 2u : 1u)) m = 0;
			b = black == 3 || black == (part ? 2u : 1u);
			if (b) {			/* the main screen is black here, but the math still happens */
				uint16_t *d = (uint16_t *)(void *)dst;

				k = m ? to565(math15(0, fix, op >> 7, 0), bright[P.reg[0] & 15]) : 0;
				if (!r) fill(dst, rows, k);
				else for (int y = 0; y < rows; y++, d += 256) for (int x = 0; x < 256; x++) if (r[x >> 3] >> 4 * (x & 7) & 1) d[x] = (uint16_t)k;
				continue;
			}
			need_palette(0);
			if (m) need_palette(1);
			screen(dst, y0, rows, tm, 0, 0, m ? 1 : 0, m, r, r ? 1 + (uint32_t)part : 0, P.back[m >> 5 & 1]);
		}
		return;
	}
	{
		/* Both screens are drawn into buffers that stay in the cache, and only the sum goes into the picture: on the
		 * console a line of memory that is only written does not come into the cache, so reading the picture back costs
		 * a miss for every 8 pixels. */
		int bri = (int)(P.reg[0] & 15);
		uint16_t *mb = bufs + MIXED * 256, *to = bri != 15 ? mb : (uint16_t *)(void *)dst;

		screen((uint8_t *)bufs, y0, rows, ts, 1, 2, 2, 0, NULL, 0, to565(fix, bright[15]));
#ifndef USE_C
		if (!(op & 0xc0) && !nomath && !black && !(tm & ~math) && math & 32 && !(tm & 16 && low_sprites(y0))) {
			/* everything on the main screen takes part: no flags */
			need_palette(3);
			screen((uint8_t *)mb, y0, rows, tm, 0, 3, 3, 0, NULL, 0, P.back[3]);
			mix_add_all(mb, bufs, to, rows * 128);
			if (bri != 15) darken(mb, (uint16_t *)(void *)dst, rows * 256, bright[bri]);
			return;
		}
#endif
		need_palette(2);
		need_palette(3);
		screen((uint8_t *)mb, y0, rows, tm, 0, 3, 2, math, NULL, 0, P.back[math >> 5 & 1 ? 2 : 3]);
		if (nomath || black)
			for (int x = 0; x < 256; x++) {
				int i = win[x >> 3] >> 4 * (x & 7) & 1;

				for (int y = 0; y < rows; y++) {
					if (black == 3 || black == (i ? 2u : 1u)) mb[y * 256 + x] &= FLAG;
					if (nomath == (i ? 2u : 1u)) mb[y * 256 + x] &= (uint16_t)~FLAG;
				}
			}
		mix(mb, bufs, to, rows * 256);
		if (bri != 15) darken(mb, (uint16_t *)(void *)dst, rows * 256, bright[bri]);
	}
}

/* w: the writes of this frame: line << 16 | register << 8 | value */
__attribute__((noinline)) static void paint_frame(const uint32_t *w, const uint32_t *end, int height)
{
	int y = 0;

	P.obj_ok = 0;
	while (y < height) {
		int to = height;

		while (w < end && (int)(*w >> 16) <= y + 1) {
			uint32_t a = *w >> 8 & 63, v = *w++ & 255;

			if (a == 0x32) write_fixed(v); else write_reg(a, v);
		}
		if (w < end && (int)(*w >> 16) - 1 < to) to = (int)(*w >> 16) - 1;
		if (!P.obj_ok) find_sprites(height);
		while (y < to) {
			/* cut where the rows of tiles of the first layer do */
			int n = 8 - (int)((P.reg[0x0e] + (uint32_t)y + 1) & 7);

			if (n > to - y) n = to - y;
			if (n > 8 - (y & 7) && nzone[y >> 3] + nzone[(y >> 3) + 1 < 30 ? (y >> 3) + 1 : 29]) n = 8 - (y & 7);
			if (n > MIXED && P.reg[0x30] & 2 && P.reg[0x2d] & 31) n = MIXED;
			block_of_lines(y, n);
			y += n;
		}
	}
}
