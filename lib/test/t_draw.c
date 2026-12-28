/* SPDX-License-Identifier: MIT
 *
 * t_draw.c: canvas operations and text, clipped at every screen edge.  The
 * canvas sits inside a larger buffer whose guard band must never change.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_draw.h"
#include "frog_hw.h"

#include <stdlib.h>
#include <string.h>

#define W FROG_SCREEN_W
#define H FROG_SCREEN_H
#define G 40
#define BW (W + 2 * G)
#define BH (H + 2 * G)
#define GUARD 0xa5a5u

static uint16_t buf[BW * BH];

static frog_canvas_t canvas(uint16_t bg)
{
	frog_canvas_t c;
	int x, y;

	for (y = 0; y < BH; y++)
		for (x = 0; x < BW; x++)
			buf[y * BW + x] = (x >= G && x < G + W && y >= G && y < G + H) ? bg : GUARD;
	c.px = buf + G * BW + G;
	c.w = W;
	c.h = H;
	c.stride = BW;
	return c;
}

static int guard_ok(void)
{
	int x, y;

	for (y = 0; y < BH; y++)
		for (x = 0; x < BW; x++)
			if (!(x >= G && x < G + W && y >= G && y < G + H) && buf[y * BW + x] != GUARD)
				return 0;
	return 1;
}

static uint16_t px(int x, int y)
{
	return buf[(G + y) * BW + G + x];
}

/* pixels of color c inside the rectangle (clipped to the canvas) */
static int count(uint16_t c, int x0, int y0, int x1, int y1)
{
	int n = 0, x, y;

	for (y = y0 < 0 ? 0 : y0; y < y1 && y < H; y++)
		for (x = x0 < 0 ? 0 : x0; x < x1 && x < W; x++)
			n += px(x, y) == c;
	return n;
}

void t_draw_fill(void)
{
	static const int edge[][4] = {
		{ -10, -10, 30, 30 }, { 300, -5, 50, 20 }, { -7, 230, 20, 40 }, { 310, 235, 50, 50 },
		{ -1000, -1000, 5000, 5000 }, { 319, 239, 1, 1 }, { 320, 0, 10, 10 }, { 0, 240, 10, 10 },
		{ -10, 0, 10, 10 }, { 0, -10, 10, 10 }, { 5, 5, 0, 10 }, { 5, 5, 10, -3 },
		{ 0x7fffff00, 0x7fffff00, 0x7fffffff, 0x7fffffff }, { -0x7fffffff, 3, 0x7fffffff, 4 },
	};
	frog_canvas_t c = canvas(0);
	size_t i;

	for (i = 0; i < sizeof(edge) / sizeof(edge[0]); i++) {
		int x = edge[i][0], y = edge[i][1], w = edge[i][2], h = edge[i][3];
		long x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
		long x1 = (long)x + w > W ? W : (long)x + w, y1 = (long)y + h > H ? H : (long)y + h;
		long want = (x1 > x0 && y1 > y0 && w > 0 && h > 0) ? (x1 - x0) * (y1 - y0) : 0;

		c = canvas(0);
		frog_fill(&c, x, y, w, h, 0x1234);
		CHECK_EQ(count(0x1234, 0, 0, W, H), want);
		CHECK(guard_ok());
		c = canvas(0);
		frog_rect(&c, x, y, w, h, 0x4321);
		CHECK(guard_ok());
		c = canvas(0xffff);
		frog_dim(&c, x, y, w, h);
		CHECK_EQ(count(0x7bef, 0, 0, W, H), want);
		CHECK(guard_ok());
	}
	/* rect outline inside the screen */
	c = canvas(0);
	frog_rect(&c, 10, 20, 30, 12, 0x00ff);
	CHECK_EQ(count(0x00ff, 0, 0, W, H), 2 * 30 + 2 * 10);
	CHECK_EQ(px(10, 20), 0x00ff);
	CHECK_EQ(px(39, 31), 0x00ff);
	CHECK_EQ(px(11, 21), 0);
	c = canvas(0);
	frog_rect(&c, 10, 20, 1, 1, 0x00ff);
	CHECK_EQ(count(0x00ff, 0, 0, W, H), 1);
	c = canvas(0);
	frog_rect(&c, 10, 20, 5, 2, 0x00ff);
	CHECK_EQ(count(0x00ff, 0, 0, W, H), 10);
	/* NULL canvas pixels: nothing happens */
	{
		frog_canvas_t z = { NULL, W, H, W };

		frog_fill(&z, 0, 0, 10, 10, 1);
		frog_text(&z, 0, 0, "x", 1, 0);
	}
}

void t_draw_blit(void)
{
	static uint16_t src[20 * 10];
	frog_canvas_t c;
	int x, y, i;

	for (i = 0; i < 20 * 10; i++)
		src[i] = (uint16_t)(0x8000 | i);
	/* top-left corner: src (5,3) lands on (0,0) */
	c = canvas(0);
	frog_blit(&c, -5, -3, src, 10, 6, 20);
	CHECK(guard_ok());
	CHECK_EQ(px(0, 0), 0x8000 | (3 * 20 + 5));
	CHECK_EQ(px(4, 2), 0x8000 | (5 * 20 + 9));
	CHECK_EQ(px(5, 0), 0);
	CHECK_EQ(count(0, 0, 0, W, H), W * H - 5 * 3);
	/* bottom-right corner */
	c = canvas(0);
	frog_blit(&c, W - 4, H - 2, src, 20, 10, 20);
	CHECK(guard_ok());
	CHECK_EQ(px(W - 4, H - 2), 0x8000);
	CHECK_EQ(px(W - 1, H - 1), 0x8000 | (1 * 20 + 3));
	CHECK_EQ(count(0, 0, 0, W, H), W * H - 4 * 2);
	/* fully outside on every side */
	for (i = 0; i < 4; i++) {
		static const int pos[4][2] = { { -20, 0 }, { W, 0 }, { 0, -10 }, { 0, H } };

		c = canvas(0);
		frog_blit(&c, pos[i][0], pos[i][1], src, 20, 10, 20);
		CHECK(guard_ok());
		CHECK_EQ(count(0, 0, 0, W, H), W * H);
	}
	/* inside: exact copy */
	c = canvas(0);
	frog_blit(&c, 100, 50, src, 20, 10, 20);
	for (y = 0; y < 10; y++)
		for (x = 0; x < 20; x++)
			CHECK(px(100 + x, 50 + y) == src[y * 20 + x]);
	CHECK(guard_ok());
}

void t_draw_text(void)
{
	frog_canvas_t c;
	int adv, n, x, y, i;

	CHECK_EQ(frog_text_width("abc", FROG_FONT_8x16), 24);
	CHECK_EQ(frog_text_width("abc", FROG_FONT_12x24), 36);
	CHECK_EQ(frog_text_width("", FROG_FONT_8x16), 0);
	CHECK_EQ(frog_text_width(NULL, FROG_FONT_8x16), 0);
	CHECK_EQ(frog_text_width("Pok\xc3\xa9mon", FROG_FONT_8x16), 7 * 8);
	CHECK_EQ(frog_text_width("\xe4\xb8\xad", FROG_FONT_8x16), 8); /* one code point */

	/* full block U+2588 fills its whole cell: bit order and placement */
	c = canvas(0);
	adv = frog_text(&c, 10, 10, "\xe2\x96\x88", 0xffff, FROG_FONT_8x16);
	CHECK_EQ(adv, 8);
	CHECK_EQ(count(0xffff, 0, 0, W, H), 8 * 16);
	CHECK_EQ(count(0xffff, 10, 10, 18, 26), 8 * 16);
	c = canvas(0);
	adv = frog_text(&c, 10, 10, "\xe2\x96\x88", 0xffff, FROG_FONT_12x24);
	CHECK_EQ(adv, 12);
	CHECK_EQ(count(0xffff, 10, 10, 22, 34), 12 * 24);
	CHECK_EQ(count(0xffff, 0, 0, W, H), 12 * 24);
	/* a space draws nothing */
	c = canvas(0);
	CHECK_EQ(frog_text(&c, 0, 0, "   ", 0xffff, FROG_FONT_8x16), 24);
	CHECK_EQ(count(0xffff, 0, 0, W, H), 0);
	/* glyphs stay inside their cell */
	c = canvas(0);
	frog_text(&c, 50, 50, "Wg|_", 0xffff, FROG_FONT_8x16);
	n = count(0xffff, 0, 0, W, H);
	CHECK(n > 20);
	CHECK_EQ(count(0xffff, 50, 50, 82, 66), n);
	/* outside the font / invalid UTF-8 draw '?' */
	{
		frog_canvas_t q;
		int k;

		q = canvas(0);
		frog_text(&q, 0, 0, "?", 0xffff, FROG_FONT_8x16);
		k = count(0xffff, 0, 0, 8, 16);
		CHECK(k > 0);
		c = canvas(0);
		frog_text(&c, 0, 0, "\xe4\xb8\xad", 0xffff, FROG_FONT_8x16); /* CJK */
		CHECK_EQ(count(0xffff, 0, 0, 8, 16), k);
		c = canvas(0);
		frog_text(&c, 0, 0, "\xff", 0xffff, FROG_FONT_8x16);
		CHECK_EQ(count(0xffff, 0, 0, 8, 16), k);
		c = canvas(0);
		CHECK_EQ(frog_text(&c, 0, 0, "\xc3", 0xffff, FROG_FONT_8x16), 8); /* cut sequence */
		CHECK_EQ(count(0xffff, 0, 0, 8, 16), k);
	}
	/* clipping at every edge, both fonts, every offset of a glyph */
	for (i = 0; i < 2; i++) {
		int gw = i ? 12 : 8, gh = i ? 24 : 16;

		for (x = -gw; x <= W; x += 3) {
			c = canvas(0);
			frog_text(&c, x, -gh / 2, "\xe2\x96\x88\xe2\x96\x88", 0xffff, i);
			frog_text(&c, x, H - gh / 2, "\xe2\x96\x88\xe2\x96\x88", 0xffff, i);
			CHECK(guard_ok());
		}
		for (y = -gh; y <= H; y += 5) {
			c = canvas(0);
			adv = frog_text(&c, -gw / 2, y, "\xe2\x96\x88", 0xffff, i);
			CHECK_EQ(adv, gw);
			frog_text(&c, W - gw / 2, y, "\xe2\x96\x88\xe2\x96\x88\xe2\x96\x88", 0xffff, i);
			CHECK(guard_ok());
			{
				int vis = (y < 0 ? gh + y : y + gh > H ? H - y : gh);

				if (vis < 0)
					vis = 0;
				CHECK_EQ(count(0xffff, 0, 0, gw / 2, H), (gw / 2) * vis);
				CHECK_EQ(count(0xffff, W - gw / 2, 0, W, H), (gw / 2) * vis);
			}
		}
	}
	/* a very long string */
	{
		char *s = malloc(5001);

		memset(s, 'M', 5000);
		s[5000] = 0;
		c = canvas(0);
		CHECK_EQ(frog_text(&c, 0, 0, s, 0xffff, FROG_FONT_8x16), 40000);
		CHECK(guard_ok());
		free(s);
	}
}

void t_draw_fit_scroll(void)
{
	frog_canvas_t c;
	int adv, k, n;
	uint16_t ref[W * 16];

	/* fits: drawn whole */
	c = canvas(0);
	CHECK_EQ(frog_text_fit(&c, 10, 0, "Hello", 0xffff, FROG_FONT_8x16, 40), 40);
	/* too long: cut, ends in ".." and never passes x + max_w */
	c = canvas(0);
	adv = frog_text_fit(&c, 10, 0, "Hello World", 0xffff, FROG_FONT_8x16, 52);
	CHECK_EQ(adv, 48); /* 4 glyphs + ".." */
	CHECK_EQ(count(0xffff, 62, 0, W, 16), 0);
	{
		frog_canvas_t d = canvas(0);

		frog_text(&d, 10, 0, "Hell..", 0xffff, FROG_FONT_8x16);
		memcpy(ref, buf + G * BW + G, sizeof(uint16_t) * W);
		c = canvas(0);
		frog_text_fit(&c, 10, 0, "Hello World", 0xffff, FROG_FONT_8x16, 52);
		CHECK(memcmp(ref, buf + G * BW + G, sizeof(uint16_t) * W) == 0);
	}
	/* tiny boxes: dots only, then nothing */
	c = canvas(0);
	CHECK_EQ(frog_text_fit(&c, 0, 0, "Hello", 0xffff, FROG_FONT_8x16, 10), 8);
	CHECK_EQ(count(0xffff, 8, 0, W, H), 0);
	c = canvas(0);
	CHECK_EQ(frog_text_fit(&c, 0, 0, "Hello", 0xffff, FROG_FONT_8x16, 5), 0);
	CHECK_EQ(count(0xffff, 0, 0, W, H), 0);
	CHECK_EQ(frog_text_fit(&c, 0, 0, "Hello", 0xffff, FROG_FONT_8x16, 0), 0);
	/* at the right screen edge */
	c = canvas(0);
	frog_text_fit(&c, W - 30, H - 10, "A long game title", 0xffff, FROG_FONT_12x24, 100);
	CHECK(guard_ok());
	/* UTF-8 is cut on code points */
	c = canvas(0);
	CHECK_EQ(frog_text_fit(&c, 0, 0, "\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9\xc3\xa9", 0xffff,
			       FROG_FONT_8x16, 32), 32);

	/* marquee: shifted copies, clipped to [x, x + max_w) */
	c = canvas(0);
	frog_text_scroll(&c, 40, 100, "ABCDEFGHIJKLMNOP", 0xffff, FROG_FONT_8x16, 64, 0);
	n = count(0xffff, 0, 0, W, H);
	CHECK(n > 0);
	CHECK_EQ(count(0xffff, 40, 100, 104, 116), n);
	for (k = 1; k < 40; k += 7) {
		frog_canvas_t d;
		int y, same = 1;

		c = canvas(0);
		frog_text_scroll(&c, 40, 100, "ABCDEFGHIJKLMNOP", 0xffff, FROG_FONT_8x16, 64, k);
		CHECK_EQ(count(0xffff, 0, 0, 40, H) + count(0xffff, 104, 0, W, H), 0);
		/* compare the window of both renders row by row */
		c = canvas(0);
		frog_text_scroll(&c, 40, 100, "ABCDEFGHIJKLMNOP", 0xffff, FROG_FONT_8x16, 64, k);
		{
			static uint16_t a[16 * 64];

			for (y = 0; y < 16; y++)
				memcpy(a + y * 64, buf + (G + 100 + y) * BW + G + 40, 64 * 2);
			d = canvas(0);
			frog_text(&d, 40 - k, 100, "ABCDEFGHIJKLMNOP", 0xffff, FROG_FONT_8x16);
			for (y = 0; y < 16; y++)
				if (memcmp(a + y * 64, buf + (G + 100 + y) * BW + G + 40, 64 * 2))
					same = 0;
		}
		CHECK(same);
	}
	/* scroll window at the screen edges */
	c = canvas(0);
	frog_text_scroll(&c, -20, -8, "Marquee text", 0xffff, FROG_FONT_12x24, 400, 5);
	frog_text_scroll(&c, W - 10, H - 10, "Marquee text", 0xffff, FROG_FONT_12x24, 400, 5);
	CHECK(guard_ok());
	c = canvas(0);
	frog_text_scroll(&c, 10, 10, "x", 0xffff, FROG_FONT_8x16, 0, 0);
	CHECK_EQ(count(0xffff, 0, 0, W, H), 0);
}

void t_draw_battery(void)
{
	frog_batt_t b;
	frog_canvas_t c;
	int bars;

	memset(&b, 0, sizeof(b));
	b.valid = 1;
	b.level = FROG_BATT_OK;
	for (bars = 0; bars <= 4; bars++) {
		b.bars = bars;
		c = canvas(0);
		frog_battery_icon(&c, 100, 100, &b, 0);
		CHECK_EQ(count(FROG_C_ACCENT, 0, 0, W, H), bars * 3 * 6);
		CHECK_EQ(count(FROG_C_TEXT, 0, 0, W, H), 2 * 19 + 2 * 8 + 4);
		CHECK_EQ(count(FROG_C_TEXT, 100, 100, 120, 110) + count(FROG_C_ACCENT, 100, 100, 120, 110),
			 54 + 4 + bars * 18);
	}
	/* blink: outline only */
	b.bars = 3;
	c = canvas(0);
	frog_battery_icon(&c, 100, 100, &b, 1);
	CHECK_EQ(count(FROG_C_ACCENT, 0, 0, W, H), 0);
	CHECK_EQ(count(FROG_C_TEXT, 0, 0, W, H), 58);
	/* LOW / CRITICAL / CUTOFF: red */
	b.level = FROG_BATT_LOW;
	b.bars = 1;
	c = canvas(0);
	frog_battery_icon(&c, 100, 100, &b, 0);
	CHECK_EQ(count(FROG_C_WARN, 0, 0, W, H), 58 + 18);
	CHECK_EQ(count(FROG_C_TEXT, 0, 0, W, H), 0);
	b.level = FROG_BATT_CUTOFF;
	b.bars = 0;
	c = canvas(0);
	frog_battery_icon(&c, 100, 100, &b, 1);
	CHECK_EQ(count(FROG_C_WARN, 0, 0, W, H), 58);
	/* UNKNOWN: dim outline and a '?' */
	b.level = FROG_BATT_UNKNOWN;
	b.bars = 4;
	c = canvas(0);
	frog_battery_icon(&c, 100, 100, &b, 0);
	CHECK(count(FROG_C_DIM, 0, 0, W, H) > 58);
	CHECK_EQ(count(FROG_C_ACCENT, 0, 0, W, H), 0);
	c = canvas(0);
	frog_battery_icon(&c, 100, 100, NULL, 0);
	CHECK(count(FROG_C_DIM, 0, 0, W, H) > 58);
	/* clipped at the edges */
	b.level = FROG_BATT_OK;
	c = canvas(0);
	frog_battery_icon(&c, W - 10, H - 4, &b, 0);
	frog_battery_icon(&c, -10, -4, &b, 0);
	frog_battery_icon(&c, -10, H - 4, &b, 0);
	frog_battery_icon(&c, W - 10, -4, &b, 0);
	CHECK(guard_ok());
}
