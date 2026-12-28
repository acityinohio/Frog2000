/* SPDX-License-Identifier: MIT
 *
 * statepic_test.c: host unit tests of statepic.c: the area average against
 * plain 64-bit arithmetic at every size the cores show and at odd ones, the
 * blank test's border, the tag: every field of the state counts, and the names
 * of the slots' files.
 */
#include "statepic.h"

#include <stdio.h>
#include <string.h>

static int fails, checks;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); \
	printf("\n"); } } while (0)

static uint16_t src[512 * 320], got[FROG_PIC_W * FROG_PIC_H + 2];
static uint32_t seed = 1;

static uint32_t rnd(void)
{
	return seed = seed * 1103515245u + 12345u, seed >> 8;
}

/* How much of pixel i (of n) lies in output o (of d), in 1/d pixels. */
static unsigned part(unsigned i, unsigned o, unsigned n, unsigned d)
{
	unsigned a = i * d > o * n ? i * d : o * n;
	unsigned b = (i + 1) * d < (o + 1) * n ? (i + 1) * d : (o + 1) * n;

	return b > a ? b - a : 0;
}

static int scale_off(unsigned w, unsigned h, unsigned stride)
{
	unsigned x, y, i, j;
	int off = 0;

	got[0] = got[FROG_PIC_W * FROG_PIC_H + 1] = 0x1234;
	frog_pic_scale(got + 1, src, w, h, stride);
	for (y = 0; y < FROG_PIC_H; y++)
		for (x = 0; x < FROG_PIC_W; x++) {
			uint64_t r = 0, g = 0, b = 0, area = (uint64_t)w * h;

			for (j = y * h / FROG_PIC_H; j < h && j * FROG_PIC_H < (y + 1) * h; j++)
				for (i = x * w / FROG_PIC_W; i < w && i * FROG_PIC_W < (x + 1) * w; i++) {
					uint64_t n = (uint64_t)part(i, x, w, FROG_PIC_W) * part(j, y, h, FROG_PIC_H);
					uint16_t p = src[j * stride + i];

					r += (p >> 11) * n;
					g += ((p >> 5) & 63u) * n;
					b += (p & 31u) * n;
				}
			r = (r + area / 2) / area;
			g = (g + area / 2) / area;
			b = (b + area / 2) / area;
			off += got[1 + y * FROG_PIC_W + x] != (uint16_t)(r << 11 | g << 5 | b);
		}
	return off + (got[0] != 0x1234) + (got[FROG_PIC_W * FROG_PIC_H + 1] != 0x1234);
}

int main(void)
{
	/* GB/GBC and GBA as padded, SNES/NES/Genesis, hi-res, the whole
	 * screen, one to one, smaller than the picture, the limits */
	static const unsigned size[][2] = { { 192, 144 }, { 240, 180 }, { 256, 224 }, { 256, 239 }, { 256, 240 },
		{ 320, 224 }, { 320, 240 }, { 512, 224 }, { 256, 192 }, { 128, 96 }, { 160, 144 }, { 512, 320 },
		{ 64, 48 }, { 131, 97 }, { 2, 1 }, { 509, 317 } };
	static frog_pic_t p;
	frog_ab_ref_t r = { 0 };
	unsigned i, k, n;

	for (k = 0; k < sizeof(size) / sizeof(size[0]); k++) {
		const unsigned w = size[k][0], h = size[k][1];

		for (n = 0; n < 4; n++) {
			static const char *const what[] = { "random", "white", "black", "extremes" };
			int off;

			for (i = 0; i < 512 * 320; i++)
				src[i] = (uint16_t)(n == 0 ? rnd() : n == 1 ? 0xffffu : n == 2 ? 0 : rnd() & 1 ? 0xffffu : 0);
			off = scale_off(w, h, w);
			CHECK(off == 0, "scale %ux%u %s: %d px off", w, h, what[n], off);
		}
	}
	CHECK(scale_off(200, 150, 233) == 0, "scale with a stride");

	memset(src, 0, sizeof(src));
	CHECK(frog_pic_blank(src, 192, 144, 192, 16, 0), "black is blank");
	for (i = 0; i < 192 * 144; i++)
		src[i] = i % 192 < 16 || i % 192 >= 176 ? 0 : 0xffff;
	CHECK(frog_pic_blank(src, 192, 144, 192, 16, 0), "white between the black bars is blank");
	CHECK(!frog_pic_blank(src, 192, 144, 192, 0, 0), "without the border it is not");
	for (i = 0; i < 240 * 180; i++)
		src[i] = i / 240 < 10 || i / 240 >= 170 ? 0 : 0x1234;
	CHECK(frog_pic_blank(src, 240, 180, 240, 0, 10), "the bars above and below");
	src[98 * 240 + 100] = 1;
	CHECK(!frog_pic_blank(src, 240, 180, 240, 0, 10), "one dot (on the grid of every 4th) is enough");

	r.seq = 0x1122334455667788ull;
	r.crc = 0xa1b2c3d4u;
	r.len = 520000u;
	memset(&p, 0xee, sizeof(p));
	frog_pic_tag(&p, &r);
	{
		static const uint8_t want[32] = { 'F', 'P', 'I', 'C', 1, 0, 0, 0, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33,
			0x22, 0x11, 0xd4, 0xc3, 0xb2, 0xa1, 0x40, 0xef, 0x07, 0, 128, 0, 96, 0, 0, 0, 0, 0 };

		CHECK(!memcmp(p.tag, want, 32), "the tag's bytes");
	}
	CHECK(p.px[0] == 0xeeee, "the tag leaves the picture alone");
	CHECK(frog_pic_is_of(&p, sizeof(p), &r), "its own state");
	CHECK(!frog_pic_is_of(&p, sizeof(p) - 1, &r) && !frog_pic_is_of(&p, sizeof(p.tag), &r), "a short payload");
	for (i = 0; i < 64; i++) {
		frog_ab_ref_t q = r;

		q.seq ^= 1ull << i;
		CHECK(!frog_pic_is_of(&p, sizeof(p), &q), "another seq (bit %u)", i);
		q = r;
		if (i < 32)
			q.crc ^= 1u << i;
		else
			q.len ^= 1u << (i - 32);
		CHECK(!frog_pic_is_of(&p, sizeof(p), &q), "another payload (bit %u)", i);
	}
	for (i = 0; i < 32; i++) {
		p.tag[i] ^= 1;
		CHECK(!frog_pic_is_of(&p, sizeof(p), &r), "a changed tag (byte %u)", i);
		p.tag[i] ^= 1;
	}
	/* no two files of a folder have one name, whatever the games are called:
	 * two of the games here differ by any ending there is */
	{
		static const char *const other[] = { ".sav", ".srm", ".slt" };
		static const char *const end[] = { "", ".new", ".2", ".st2", ".st2.new", ".sta", ".pi3", ".slt", ".sav" };
		static char name[9 * 11 * 2][32];
		unsigned g, e, n = 0, k;

		for (g = 0; g < 9; g++)
			for (e = 0; e < 11; e++)
				for (i = 0; i < 2; i++)
					snprintf(name[n++], sizeof(name[0]), "Foo%s%s%s", end[g], e < 4 ?
						 frog_state_ext((int)e + 1) : e < 8 ? frog_pic_ext((int)e - 3) :
						 other[e - 8], i ? ".new" : "");
		for (i = 0; i < n; i++)
			for (k = 0; k < i; k++)
				CHECK(strcmp(name[i], name[k]) != 0, "one name twice: %s", name[i]);
		CHECK(!strcmp(frog_state_ext(1), ".sta") && !strcmp(frog_pic_ext(1), ".pic"), "slot 1: the old names");
		for (i = 1; i <= FROG_SLOTS; i++)
			CHECK(frog_pic_name(frog_pic_ext((int)i)) && !frog_pic_name(frog_state_ext((int)i)),
			      "pictures may be deleted, states not (slot %u)", i);
		for (i = 0; i < 3; i++)
			CHECK(!frog_pic_name(other[i]), "%s is not a picture", other[i]);
	}
	printf("statepic_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
