/* SPDX-License-Identifier: MIT
 *
 * frog_draw.c: RGB565 canvas drawing, Spleen bitmap text, battery icon.
 * Every call clips to the canvas; nothing is ever written outside
 * [0, w) x [0, h) of the canvas.
 */
#define _GNU_SOURCE
#include "frog_draw.h"
#include "frog_font.h"

#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct {
	int x0, y0, x1, y1; /* half-open clip rectangle */
} clip_t;

static clip_t canvas_clip(const frog_canvas_t *c)
{
	clip_t k = { 0, 0, c->w, c->h };

	return k;
}

static int clip_rect(const clip_t *k, int *x, int *y, int *w, int *h)
{
	long x0 = *x, y0 = *y, x1 = (long)*x + *w, y1 = (long)*y + *h;

	if (*w <= 0 || *h <= 0)
		return 0;
	if (x0 < k->x0)
		x0 = k->x0;
	if (y0 < k->y0)
		y0 = k->y0;
	if (x1 > k->x1)
		x1 = k->x1;
	if (y1 > k->y1)
		y1 = k->y1;
	if (x0 >= x1 || y0 >= y1)
		return 0;
	*x = (int)x0;
	*y = (int)y0;
	*w = (int)(x1 - x0);
	*h = (int)(y1 - y0);
	return 1;
}

void frog_fill(frog_canvas_t *c, int x, int y, int w, int h, uint16_t color)
{
	clip_t k = canvas_clip(c);
	int r, i;

	if (!c->px || !clip_rect(&k, &x, &y, &w, &h))
		return;
	for (r = 0; r < h; r++) {
		uint16_t *p = c->px + (size_t)(y + r) * (size_t)c->stride + (size_t)x;

		for (i = 0; i < w; i++)
			p[i] = color;
	}
}

void frog_rect(frog_canvas_t *c, int x, int y, int w, int h, uint16_t color)
{
	if (w <= 0 || h <= 0)
		return;
	frog_fill(c, x, y, w, 1, color);
	if (h > 1)
		frog_fill(c, x, y + h - 1, w, 1, color);
	if (h > 2) {
		frog_fill(c, x, y + 1, 1, h - 2, color);
		if (w > 1)
			frog_fill(c, x + w - 1, y + 1, 1, h - 2, color);
	}
}

void frog_dim(frog_canvas_t *c, int x, int y, int w, int h)
{
	clip_t k = canvas_clip(c);
	int r, i;

	if (!c->px || !clip_rect(&k, &x, &y, &w, &h))
		return;
	for (r = 0; r < h; r++) {
		uint16_t *p = c->px + (size_t)(y + r) * (size_t)c->stride + (size_t)x;

		for (i = 0; i < w; i++)
			p[i] = (uint16_t)((p[i] >> 1) & 0x7befu);
	}
}

void frog_blit(frog_canvas_t *c, int x, int y, const uint16_t *src, int w, int h, int src_stride)
{
	clip_t k = canvas_clip(c);
	int cx = x, cy = y, cw = w, ch = h, r;

	if (!c->px || !src || !clip_rect(&k, &cx, &cy, &cw, &ch))
		return;
	for (r = 0; r < ch; r++)
		memmove(c->px + (size_t)(cy + r) * (size_t)c->stride + (size_t)cx,
			src + (size_t)(cy - y + r) * (size_t)src_stride + (size_t)(cx - x),
			(size_t)cw * sizeof(uint16_t));
}

/* ---- text ---- */

static const frog_font_t *font_get(int font)
{
	return &frog_fonts[(font == FROG_FONT_12x24) ? 1 : 0];
}

/* Decode one UTF-8 code point; invalid bytes decode as U+FFFD (drawn '?'). */
static uint32_t utf8_next(const unsigned char **ps)
{
	const unsigned char *s = *ps;
	uint32_t cp;
	int n, i;

	if (s[0] < 0x80) {
		*ps = s + 1;
		return s[0];
	}
	if ((s[0] & 0xe0) == 0xc0) {
		cp = s[0] & 0x1f;
		n = 1;
	} else if ((s[0] & 0xf0) == 0xe0) {
		cp = s[0] & 0x0f;
		n = 2;
	} else if ((s[0] & 0xf8) == 0xf0) {
		cp = s[0] & 0x07;
		n = 3;
	} else {
		*ps = s + 1;
		return 0xfffd;
	}
	for (i = 1; i <= n; i++) {
		if ((s[i] & 0xc0) != 0x80) {
			*ps = s + 1;
			return 0xfffd;
		}
		cp = cp << 6 | (s[i] & 0x3fu);
	}
	*ps = s + n + 1;
	if ((n == 1 && cp < 0x80) || (n == 2 && cp < 0x800) || (n == 3 && cp < 0x10000))
		return 0xfffd;
	return cp;
}

static int glyph_index(const frog_font_t *f, uint32_t cp)
{
	int lo = 0, hi = (int)f->count - 1;

	if (cp >= 0x20 && cp < 0x7f && f->cps[cp - 0x20] == cp)
		return (int)(cp - 0x20);
	while (lo <= hi) {
		int mid = (lo + hi) / 2;

		if (f->cps[mid] == cp)
			return mid;
		if (f->cps[mid] < cp)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return '?' - 0x20;
}

static void draw_glyph(frog_canvas_t *c, const clip_t *k, const frog_font_t *f, int gi, int x, int y,
		       uint16_t color)
{
	const uint8_t *g = f->bits + (size_t)gi * f->h * f->bpr;
	int r, col;

	if (x >= k->x1 || y >= k->y1 || x + f->w <= k->x0 || y + f->h <= k->y0)
		return;
	for (r = 0; r < f->h; r++) {
		int py = y + r;
		uint16_t *row;
		uint32_t bits = 0;
		int b;

		if (py < k->y0 || py >= k->y1)
			continue;
		for (b = 0; b < f->bpr; b++)
			bits = bits << 8 | g[r * f->bpr + b];
		if (!bits)
			continue;
		row = c->px + (size_t)py * (size_t)c->stride;
		for (col = 0; col < f->w; col++) {
			int px = x + col;

			if (px < k->x0 || px >= k->x1)
				continue;
			if (bits & (1u << (f->bpr * 8 - 1 - col)))
				row[px] = color;
		}
	}
}

/* Draw at most max_glyphs glyphs of s (all when < 0), clipped to k.
 * Returns the advance of the glyphs drawn. */
static int draw_text_clip(frog_canvas_t *c, const clip_t *k, int x, int y, const char *s, uint16_t color,
			  int font, int max_glyphs)
{
	const frog_font_t *f = font_get(font);
	const unsigned char *p = (const unsigned char *)s;
	int adv = 0, n = 0;

	if (!s)
		return 0;
	while (*p && (max_glyphs < 0 || n < max_glyphs)) {
		uint32_t cp = utf8_next(&p);

		if (c && c->px && x + adv < k->x1)
			draw_glyph(c, k, f, glyph_index(f, cp), x + adv, y, color);
		adv += f->w;
		n++;
	}
	return adv;
}

static int glyph_count(const char *s)
{
	const unsigned char *p = (const unsigned char *)s;
	int n = 0;

	if (!s)
		return 0;
	while (*p) {
		(void)utf8_next(&p);
		n++;
	}
	return n;
}

int frog_text(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font)
{
	clip_t k = canvas_clip(c);

	return draw_text_clip(c, &k, x, y, s, color, font, -1);
}

int frog_text_width(const char *s, int font)
{
	return glyph_count(s) * font_get(font)->w;
}

int frog_text_fit(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font, int max_w)
{
	const frog_font_t *f = font_get(font);
	clip_t k = canvas_clip(c);
	int n = glyph_count(s), fit, adv;

	if (max_w <= 0)
		return 0;
	if (n * f->w <= max_w)
		return draw_text_clip(c, &k, x, y, s, color, font, -1);
	/* Keep the text inside [x, x + max_w) even if a glyph would overhang. */
	if (k.x1 > x + max_w)
		k.x1 = x + max_w;
	fit = max_w / f->w - 2;
	if (fit < 0) {
		/* Not even "..": as many dots as fit. */
		return draw_text_clip(c, &k, x, y, "..", color, font, max_w / f->w);
	}
	adv = draw_text_clip(c, &k, x, y, s, color, font, fit);
	adv += draw_text_clip(c, &k, x + adv, y, "..", color, font, -1);
	return adv;
}

void frog_text_scroll(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font, int max_w,
		      int offset_px)
{
	clip_t k = canvas_clip(c);

	if (max_w <= 0)
		return;
	if (k.x0 < x)
		k.x0 = x;
	if (k.x1 > x + max_w)
		k.x1 = x + max_w;
	if (k.x0 >= k.x1)
		return;
	(void)draw_text_clip(c, &k, x - offset_px, y, s, color, font, -1);
}

/* ---- battery icon ----
 * 20x10: body outline 19x10 at (0,0), terminal nub 1x4 at (19,3); four
 * 3x6 bars at x = 2, 6, 10, 14 (y 2..7). */
static void put_px(frog_canvas_t *c, int x, int y, uint16_t color)
{
	frog_fill(c, x, y, 1, 1, color);
}

void frog_battery_icon(frog_canvas_t *c, int x, int y, const frog_batt_t *b, int blink_off)
{
	/* 3x5 question mark for the UNKNOWN state */
	static const uint8_t qmark[5] = { 0x7, 0x1, 0x3, 0x0, 0x2 };
	frog_batt_level_t level = b ? b->level : FROG_BATT_UNKNOWN;
	int warn = level == FROG_BATT_LOW || level == FROG_BATT_CRITICAL || level == FROG_BATT_CUTOFF;
	uint16_t edge = level == FROG_BATT_UNKNOWN ? FROG_C_DIM : warn ? FROG_C_WARN : FROG_C_TEXT;
	uint16_t fillc = warn ? FROG_C_WARN : FROG_C_ACCENT;
	int i, r;

	frog_rect(c, x, y, FROG_BATT_ICON_W - 1, FROG_BATT_ICON_H, edge);
	frog_fill(c, x + FROG_BATT_ICON_W - 1, y + 3, 1, 4, edge);
	if (level == FROG_BATT_UNKNOWN) {
		for (r = 0; r < 5; r++)
			for (i = 0; i < 3; i++)
				if (qmark[r] & (4 >> i))
					put_px(c, x + 8 + i, y + 2 + r, edge);
		return;
	}
	if (blink_off)
		return;
	for (i = 0; i < 4 && i < b->bars; i++)
		frog_fill(c, x + 2 + 4 * i, y + 2, 3, 6, fillc);
}
