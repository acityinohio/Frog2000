/* SPDX-License-Identifier: MIT
 *
 * statepic.c: scaling and tag of a save state's picture (see statepic.h).
 */
#include "statepic.h"

#include <string.h>

_Static_assert(sizeof(frog_pic_t) == FROG_PIC_TAG + FROG_PIC_W * FROG_PIC_H * 2u,
	       "the payload has no padding");
_Static_assert(FROG_PIC_FILE == 2 * ((FROG_AB_HEADER + sizeof(frog_pic_t) + 4095) / 4096 * 4096),
	       "both halves of its container");

static const char *const exts[2][FROG_SLOTS] = {
	{ ".sta", ".st2", ".st3", ".st4" },
	{ ".pic", ".pi2", ".pi3", ".pi4" },
};

const char *frog_state_ext(int slot)
{
	return exts[0][slot - 1];
}

const char *frog_pic_ext(int slot)
{
	return exts[1][slot - 1];
}

int frog_pic_name(const char *ext)
{
	int i;

	for (i = 0; i < FROG_SLOTS && strcmp(ext, exts[1][i]); i++)
		;
	return i < FROG_SLOTS;
}

/* One source row, summed over each output column in units of 1/FROG_PIC_W
 * pixel: red << 16 | blue, and green.  31 * 512 and 63 * 512 fit 16 bits. */
static uint32_t row_rb[FROG_PIC_W], row_g[FROG_PIC_W];
/* The output row under way: red, green, blue */
static uint32_t sum[FROG_PIC_W][3];

static void add_row(const uint16_t *src, unsigned w)
{
	unsigned x, i = 0, left = FROG_PIC_W; /* what is left of pixel i */

	for (x = 0; x < FROG_PIC_W; x++) {
		unsigned need = w;
		uint32_t rb = 0, g = 0;

		while (need) {
			unsigned n = left < need ? left : need;
			uint32_t p = src[i];

			rb += ((p & 0xf800u) << 5 | (p & 0x1fu)) * n;
			g += ((p >> 5) & 0x3fu) * n;
			need -= n;
			left -= n;
			if (!left) {
				left = FROG_PIC_W;
				i++;
			}
		}
		row_rb[x] = rb;
		row_g[x] = g;
	}
}

void frog_pic_scale(uint16_t *out, const uint16_t *src, unsigned w, unsigned h, unsigned stride)
{
	const uint32_t area = w * h, half = area / 2u;
	uint32_t inv;
	unsigned x, y, i = 0, left = 0, s = 32;

	/* x / area == x * inv >> s for every sum here (x < 64 * area < 2^24):
	 * inv has 32 bits, the smallest power of two above area / 2 in s */
	while ((2u << (s - 32u)) < area)
		s++;
	inv = (uint32_t)(((1ull << s) + area - 1u) / area);

	for (y = 0; y < FROG_PIC_H; y++) {
		unsigned need = h;

		memset(sum, 0, sizeof(sum));
		while (need) {
			unsigned n;

			if (!left) {
				add_row(src + i++ * stride, w);
				left = FROG_PIC_H;
			}
			n = left < need ? left : need;
			for (x = 0; x < FROG_PIC_W; x++) {
				sum[x][0] += (row_rb[x] >> 16) * n;
				sum[x][1] += row_g[x] * n;
				sum[x][2] += (row_rb[x] & 0xffffu) * n;
			}
			need -= n;
			left -= n;
		}
		for (x = 0; x < FROG_PIC_W; x++) {
			uint32_t r = (uint32_t)(((uint64_t)(sum[x][0] + half) * inv) >> s);
			uint32_t g = (uint32_t)(((uint64_t)(sum[x][1] + half) * inv) >> s);
			uint32_t b = (uint32_t)(((uint64_t)(sum[x][2] + half) * inv) >> s);

			*out++ = (uint16_t)(r << 11 | g << 5 | b);
		}
	}
}

int frog_pic_blank(const uint16_t *src, unsigned w, unsigned h, unsigned stride, unsigned bx,
		   unsigned by)
{
	const uint16_t first = src[by * stride + bx];
	unsigned x, y;

	for (y = by; y < h - by; y += 4u)
		for (x = bx; x < w - bx; x += 4u)
			if (src[y * stride + x] != first)
				return 0;
	return 1;
}

static void put32(uint8_t *p, uint32_t v)
{
	unsigned i;

	for (i = 0; i < 4u; i++)
		p[i] = (uint8_t)(v >> (8u * i));
}

static void make_tag(uint8_t *t, const frog_ab_ref_t *state)
{
	memset(t, 0, FROG_PIC_TAG);
	memcpy(t, "FPIC", 4);
	put32(t + 4, 1);
	put32(t + 8, (uint32_t)state->seq);
	put32(t + 12, (uint32_t)(state->seq >> 32));
	put32(t + 16, state->crc);
	put32(t + 20, state->len);
	put32(t + 24, FROG_PIC_W | FROG_PIC_H << 16);
}

void frog_pic_tag(frog_pic_t *p, const frog_ab_ref_t *state)
{
	make_tag(p->tag, state);
}

int frog_pic_is_of(const frog_pic_t *p, size_t len, const frog_ab_ref_t *state)
{
	uint8_t want[FROG_PIC_TAG];

	make_tag(want, state);
	return len == sizeof(*p) && !memcmp(p->tag, want, sizeof(want));
}
