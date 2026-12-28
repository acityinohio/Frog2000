/* SPDX-License-Identifier: MIT
 *
 * tearcheck.c: see tearcheck.h.
 */
#include "tearcheck.h"

#include <string.h>

#include "frog_draw.h"
#include "frog_follow.h"

#define PERIOD 2048u            /* pixels: 256 game frames */
#define SPEED 8u
#define DARK FROG_RGB565(16, 24, 56)
#define LIGHT FROG_RGB565(232, 232, 200)
#define BLACK 0x0000u
#define WHITE 0xffffu

unsigned tearcheck_step(uint64_t us, unsigned total)
{
	const uint64_t all = (uint64_t)total * 1000000u;
	uint64_t n;

	if (us < TEARCHECK_WARN_US || all <= TEARCHECK_WARN_US)
		return 0;
	n = (us - TEARCHECK_WARN_US) * TEARCHECK_STEPS / (all - TEARCHECK_WARN_US);
	return n < TEARCHECK_STEPS ? (unsigned)n + 1u : TEARCHECK_STEPS;
}

const char *tearcheck_label(unsigned step)
{
	static const char *const names[TEARCHECK_STEPS + 1] = {
		"-", "OFF", "1", "2", "3", "4", "5", "6", "7", "8", "9", "10", "11", "12", "13",
		"A", "B"
	};

	return names[step <= TEARCHECK_STEPS ? step : 0];
}

int tearcheck_trim(unsigned step, int now)
{
	return step < 2u || step > 14u ? now : now + ((int)step - 1 - TEARCHECK_NOW) * TEARCHECK_STEP_TRIM;
}

int tearcheck_way(unsigned step)
{
	return step == 15u ? FROG_FOLLOW_ONE : step == 16u ? FROG_FOLLOW_CLEAR : FROG_FOLLOW_TWO;
}

/* one row, long enough for every start; 16 to 44 pixels a bar */
static uint16_t row[PERIOD + TEARCHECK_W];

static void bars(void)
{
	uint32_t r = 1;
	unsigned x = 0, on = 0;

	while (x < PERIOD) {
		unsigned w;

		r = r * 1103515245u + 12345u;
		w = 16u + (r >> 16) % 29u;
		if (PERIOD - x < w + 16u)
			w = PERIOD - x;
		while (w--)
			row[x++] = on ? LIGHT : DARK;
		on ^= 1u;
	}
	memcpy(row + PERIOD, row, TEARCHECK_W * sizeof(*row));
}

/* a line of the 12 x 24 font, twice as large */
static void big(frog_canvas_t *c, int x, int y, const char *s)
{
	static uint16_t small[36 * 24];
	frog_canvas_t t = { small, 36, 24, 36 };
	const int w = frog_text_width(s, FROG_FONT_12x24);
	int i, j;

	memset(small, 0, sizeof(small));
	(void)frog_text(&t, 0, 0, s, WHITE, FROG_FONT_12x24);
	for (j = 0; j < 48; j++)
		for (i = 0; i < 2 * w && i < 72; i++)
			c->px[(y + j) * c->stride + x + i] = small[(j / 2) * 36 + i / 2];
}

static void warning(frog_canvas_t *c)
{
	static const struct { const char *s; uint16_t color; int font; } text[] = {
		{ "Tear check", FROG_C_TEXT, FROG_FONT_12x24 },
		{ "WARNING: moving stripes that flicker,", FROG_C_WARN, FROG_FONT_8x16 },
		{ "for 75 seconds. Look away if stripes", FROG_C_WARN, FROG_FONT_8x16 },
		{ "or flicker make you feel unwell.", FROG_C_WARN, FROG_FONT_8x16 },
		{ "Film the screen, or remember the", FROG_C_TEXT, FROG_FONT_8x16 },
		{ "number with the cleanest picture.", FROG_C_TEXT, FROG_FONT_8x16 },
		{ "No button is needed.", FROG_C_DIM, FROG_FONT_8x16 },
	};
	unsigned i;
	int y = 24;

	frog_fill(c, 0, 0, TEARCHECK_W, TEARCHECK_H, FROG_C_BG);
	for (i = 0; i < sizeof(text) / sizeof(text[0]); i++) {
		(void)frog_text(c, 12, y, text[i].s, text[i].color, text[i].font);
		y += i == 0u ? 40 : i == 3u || i == 5u ? 30 : 18;
	}
}

void tearcheck_draw(uint16_t *px, unsigned frame, unsigned step)
{
	frog_canvas_t c = { px, TEARCHECK_W, TEARCHECK_H, TEARCHECK_W };
	const unsigned n = frame & 255u, gray = n ^ (n >> 1);
	const uint16_t *from = row + n * SPEED;
	unsigned y, i, parity = 0;

	if (step == 0u) {
		warning(&c);
		return;
	}
	if (!row[0])
		bars();
	for (y = 0; y < TEARCHECK_H; y++)
		memcpy(px + y * TEARCHECK_W, from, TEARCHECK_W * sizeof(*px));
	/* the number */
	frog_fill(&c, 0, 0, 104, 72, BLACK);
	big(&c, 16, 4, tearcheck_label(step));
	if (step == TEARCHECK_NOW + 1u)
		(void)frog_text(&c, 16, 53, "as now", WHITE, FROG_FONT_8x16);
	if (step > 14u)
		(void)frog_text(&c, 16, 53, step == 15u ? "old way" : "way 3", WHITE, FROG_FONT_8x16);
	/* for the film: the frame number (Gray code) and the step (modulo 16:
	 * the warning has no code), its parity, white, black, white */
	frog_fill(&c, 208, 208, 112, 32, BLACK);
	for (i = 0; i < 8u; i++)
		if (gray >> (7u - i) & 1u)
			frog_fill(&c, 212 + 13 * (int)i, 212, 11, 10, WHITE);
	for (i = 0; i < 4u; i++)
		parity ^= step >> i & 1u;
	for (i = 0; i < 8u; i++)
		if (i < 4u ? step >> (3u - i) & 1u : i == 4u ? parity : i != 6u)
			frog_fill(&c, 212 + 13 * (int)i, 226, 11, 10, WHITE);
	/* the two corners without a box */
	frog_fill(&c, 304, 0, 16, 16, BLACK);
	frog_fill(&c, 308, 4, 8, 8, WHITE);
	frog_fill(&c, 0, 224, 16, 16, BLACK);
	frog_fill(&c, 4, 228, 8, 8, WHITE);
}
