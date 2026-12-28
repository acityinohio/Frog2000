/* SPDX-License-Identifier: MIT
 *
 * t_image.c: box-art decode and fit: wide, tall, tiny (upscale), exact
 * box-filter downscale, alpha over bg, JPEG, the size limits (huge images
 * are refused before decoding), the NOMMU decode budget (no block over
 * 8 MiB - 64 KiB, at most 12 MiB live with the file: 16-bit PNGs and a
 * zlib stream that inflates past its image) and bad input.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_ab.h"
#include "frog_draw.h"
#include "frog_image.h"
#include "frog_stb.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#define BG 0x0841u

static int count(const uint16_t *img, int w, int x0, int y0, int x1, int y1, uint16_t c)
{
	int n = 0, x, y;

	for (y = y0; y < y1; y++)
		for (x = x0; x < x1; x++)
			n += img[y * w + x] == c;
	return n;
}

static uint8_t *solid(int w, int h, int comp, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	uint8_t *p = malloc((size_t)w * (size_t)h * (size_t)comp);
	size_t i;

	for (i = 0; p && i < (size_t)w * (size_t)h; i++) {
		p[i * (size_t)comp] = r;
		if (comp >= 3) {
			p[i * (size_t)comp + 1] = g;
			p[i * (size_t)comp + 2] = b;
		}
		if (comp == 2 || comp == 4)
			p[i * (size_t)comp + (size_t)comp - 1] = a;
	}
	return p;
}

void t_image_fit(void)
{
	const char *dir = fx_tmpdir("image");
	static uint16_t out[160 * 120];
	char path[1024];
	uint8_t *p;
	const uint16_t red = FROG_RGB565(255, 0, 0), blue = FROG_RGB565(0, 0, 255);

	/* wide 200x50 into 100x100: 100x25 band centred at y = 37 */
	p = solid(200, 50, 3, 255, 0, 0, 0);
	snprintf(path, sizeof(path), "%s/wide.png", dir);
	CHECK_EQ(fx_png(path, 200, 50, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 100, 100, BG), 0);
	CHECK_EQ(count(out, 100, 0, 37, 100, 62, red), 100 * 25);
	CHECK_EQ(count(out, 100, 0, 0, 100, 37, BG), 100 * 37);
	CHECK_EQ(count(out, 100, 0, 62, 100, 100, BG), 100 * 38);

	/* tall 50x200 into 100x100: 25x100 column centred at x = 37 */
	p = solid(50, 200, 3, 0, 0, 255, 0);
	snprintf(path, sizeof(path), "%s/tall.png", dir);
	CHECK_EQ(fx_png(path, 50, 200, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 100, 100, BG), 0);
	CHECK_EQ(count(out, 100, 37, 0, 62, 100, blue), 25 * 100);
	CHECK_EQ(count(out, 100, 0, 0, 37, 100, BG), 37 * 100);
	CHECK_EQ(count(out, 100, 62, 0, 100, 100, BG), 38 * 100);

	/* tiny 2x2 checker into 64x64: nearest upscale, exact quadrants */
	{
		uint8_t c[2 * 2 * 3] = { 255, 255, 255, 0, 0, 0, 0, 0, 0, 255, 255, 255 };

		snprintf(path, sizeof(path), "%s/tiny.png", dir);
		CHECK_EQ(fx_png(path, 2, 2, 3, c), 0);
		CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), 0);
		CHECK_EQ(count(out, 64, 0, 0, 32, 32, 0xffff), 32 * 32);
		CHECK_EQ(count(out, 64, 32, 0, 64, 32, 0x0000), 32 * 32);
		CHECK_EQ(count(out, 64, 0, 32, 32, 64, 0x0000), 32 * 32);
		CHECK_EQ(count(out, 64, 32, 32, 64, 64, 0xffff), 32 * 32);
		/* 1x1 image into a non-square box */
		snprintf(path, sizeof(path), "%s/one.png", dir);
		CHECK_EQ(fx_png(path, 1, 1, 3, c), 0);
		CHECK_EQ(frog_image_load_fit(path, out, 30, 10, BG), 0);
		CHECK_EQ(count(out, 30, 10, 0, 20, 10, 0xffff), 100);
		CHECK_EQ(count(out, 30, 0, 0, 10, 10, BG), 100);
	}
	/* exact box filter: 4x4 of 2x2 blocks into 2x2 */
	{
		uint8_t q[4 * 4 * 3];
		int x, y;
		static const uint8_t cols[4][3] = { { 248, 0, 0 }, { 0, 252, 0 }, { 0, 0, 248 },
						    { 128, 128, 128 } };

		for (y = 0; y < 4; y++)
			for (x = 0; x < 4; x++)
				memcpy(q + (y * 4 + x) * 3, cols[(y / 2) * 2 + x / 2], 3);
		snprintf(path, sizeof(path), "%s/blocks.png", dir);
		CHECK_EQ(fx_png(path, 4, 4, 3, q), 0);
		CHECK_EQ(frog_image_load_fit(path, out, 2, 2, BG), 0);
		CHECK_EQ(out[0], FROG_RGB565(248, 0, 0));
		CHECK_EQ(out[1], FROG_RGB565(0, 252, 0));
		CHECK_EQ(out[2], FROG_RGB565(0, 0, 248));
		CHECK_EQ(out[3], FROG_RGB565(128, 128, 128));
		/* average of black and white */
		{
			uint8_t bw[2 * 3] = { 0, 0, 0, 255, 255, 255 };

			snprintf(path, sizeof(path), "%s/bw.png", dir);
			CHECK_EQ(fx_png(path, 2, 1, 3, bw), 0);
			CHECK_EQ(frog_image_load_fit(path, out, 1, 1, BG), 0);
			CHECK_EQ(out[0], FROG_RGB565(128, 128, 128));
		}
	}
	/* alpha: transparent -> bg; half -> blend; grey+alpha PNG too */
	{
		uint16_t bg = FROG_RGB565(0, 0, 0);

		p = solid(8, 8, 4, 255, 255, 255, 0);
		snprintf(path, sizeof(path), "%s/clear.png", dir);
		CHECK_EQ(fx_png(path, 8, 8, 4, p), 0);
		free(p);
		CHECK_EQ(frog_image_load_fit(path, out, 16, 16, BG), 0);
		CHECK_EQ(count(out, 16, 0, 0, 16, 16, BG), 256);
		p = solid(8, 8, 4, 255, 255, 255, 128);
		snprintf(path, sizeof(path), "%s/half.png", dir);
		CHECK_EQ(fx_png(path, 8, 8, 4, p), 0);
		free(p);
		CHECK_EQ(frog_image_load_fit(path, out, 8, 8, bg), 0);
		CHECK_EQ(out[0], FROG_RGB565(128, 128, 128));
		p = solid(4, 4, 2, 255, 0, 0, 0);
		snprintf(path, sizeof(path), "%s/ga.png", dir);
		CHECK_EQ(fx_png(path, 4, 4, 2, p), 0); /* grey 255, alpha 0 */
		free(p);
		CHECK_EQ(frog_image_load_fit(path, out, 4, 4, BG), 0);
		CHECK_EQ(out[5], BG);
	}
	/* JPEG (lossy: compare loosely) */
	{
		uint8_t *g = malloc(64 * 48 * 3);
		int i, ok = 1;

		for (i = 0; i < 64 * 48; i++) {
			g[i * 3] = 200;
			g[i * 3 + 1] = 100;
			g[i * 3 + 2] = 50;
		}
		snprintf(path, sizeof(path), "%s/art.jpg", dir);
		CHECK_EQ(fx_jpg(path, 64, 48, 3, g, 95), 0);
		free(g);
		CHECK_EQ(frog_image_load_fit(path, out, 160, 120, BG), 0);
		for (i = 0; i < 160 * 120; i++) {
			int r = out[i] >> 11 << 3, gg = (out[i] >> 5 & 0x3f) << 2, b = (out[i] & 0x1f) << 3;

			if (abs(r - 200) > 12 || abs(gg - 100) > 12 || abs(b - 50) > 12)
				ok = 0;
		}
		CHECK(ok);
		/* .jpeg with grey JPEG content */
		g = malloc(32 * 32);
		memset(g, 77, 32 * 32);
		snprintf(path, sizeof(path), "%s/grey.jpeg", dir);
		CHECK_EQ(fx_jpg(path, 32, 32, 1, g, 90), 0);
		free(g);
		CHECK_EQ(frog_image_load_fit(path, out, 32, 32, BG), 0);
		CHECK(abs((out[100] >> 11 << 3) - 77) <= 8);
	}
}

static void be32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)(v >> 24);
	p[1] = (uint8_t)(v >> 16);
	p[2] = (uint8_t)(v >> 8);
	p[3] = (uint8_t)v;
}

static size_t chunk(uint8_t *o, const char *type, const uint8_t *data, size_t len)
{
	be32(o, (uint32_t)len);
	memcpy(o + 4, type, 4);
	if (len)
		memcpy(o + 8, data, len);
	be32(o + 8 + len, frog_crc32(0, o + 4, len + 4));
	return len + 12;
}

/* A PNG from raw (already filtered) scanline bytes: any bit depth and
 * colour type, one IDAT with a zlib stream over raw. */
static int png_raw(const char *path, uint32_t w, uint32_t h, int depth, int ctype, const uint8_t *raw,
		   size_t raw_len)
{
	static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
	uint8_t ihdr[13], *z, *file;
	size_t zl = 0, n = 0;
	uint32_t a = 1, b = 0;
	size_t i;
	int r;

	z = fx_deflate(raw, raw_len, &zl);
	if (!z)
		return -ENOMEM;
	file = malloc(zl + 128);
	if (!file) {
		free(z);
		return -ENOMEM;
	}
	be32(ihdr, w);
	be32(ihdr + 4, h);
	ihdr[8] = (uint8_t)depth;
	ihdr[9] = (uint8_t)ctype;
	ihdr[10] = ihdr[11] = ihdr[12] = 0;
	memcpy(file, sig, 8);
	n = 8 + chunk(file + 8, "IHDR", ihdr, 13);
	/* zlib: header 78 01, raw deflate, Adler-32 (big endian) */
	for (i = 0; i < raw_len; i++) {
		a = (a + raw[i]) % 65521u;
		b = (b + a) % 65521u;
	}
	{
		uint8_t *idat = malloc(zl + 6);

		if (!idat) {
			free(z);
			free(file);
			return -ENOMEM;
		}
		idat[0] = 0x78;
		idat[1] = 0x01;
		memcpy(idat + 2, z, zl);
		be32(idat + 2 + zl, b << 16 | a);
		n += chunk(file + n, "IDAT", idat, zl + 6);
		free(idat);
	}
	n += chunk(file + n, "IEND", NULL, 0);
	r = fx_write(path, file, n);
	free(z);
	free(file);
	return r;
}

void t_image_budget(void)
{
	const char *dir = fx_tmpdir("image-budget");
	static uint16_t out[64 * 64];
	char path[1024];
	uint8_t *p;

	/* 1200x1600 RGB scan: 6 bytes per pixel live (zlib output + image),
	 * about 11.5 MB: within the 12 MiB, every block below 8 MiB */
	p = solid(1200, 1600, 3, 0, 255, 0, 0);
	snprintf(path, sizeof(path), "%s/scan.png", dir);
	CHECK_EQ(fx_png(path, 1200, 1600, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 48, 64, BG), 0);
	CHECK(frog_stb_budget_peak() > (size_t)11 << 20);
	CHECK(frog_stb_budget_peak() <= (size_t)12 << 20);
	CHECK_EQ(count(out, 48, 0, 0, 48, 64, 0x07e0), 48 * 64);
	/* 1024x1024 RGBA (1 Mpx with alpha): 8 MiB live, decodes */
	p = solid(1024, 1024, 4, 0, 0, 255, 255);
	snprintf(path, sizeof(path), "%s/rgba1m.png", dir);
	CHECK_EQ(fx_png(path, 1024, 1024, 4, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), 0);
	CHECK(frog_stb_budget_peak() <= (size_t)12 << 20);
	CHECK_EQ(count(out, 64, 0, 0, 64, 64, 0x001f), 64 * 64);
	/* 2048x1024 RGBA (2 Mpx, at the pixel cap): the decoded image alone
	 * is 8 MiB, an order-12 block: refused before decoding */
	p = solid(2048, 1024, 4, 9, 9, 9, 255);
	snprintf(path, sizeof(path), "%s/rgba2m.png", dir);
	CHECK_EQ(fx_png(path, 2048, 1024, 4, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
	/* 1448x1448 RGB (2.097 Mpx, under the pixel cap, every block 6 MiB):
	 * 12.6 MB live is refused by the counting allocator inside stb */
	p = solid(1448, 1448, 3, 9, 9, 9, 0);
	snprintf(path, sizeof(path), "%s/rgb2m.png", dir);
	CHECK_EQ(fx_png(path, 1448, 1448, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
	CHECK(frog_stb_budget_peak() <= (size_t)12 << 20);
	/* the budget is disarmed after a refusal: a small image decodes */
	p = solid(32, 32, 3, 255, 255, 255, 0);
	snprintf(path, sizeof(path), "%s/small.png", dir);
	CHECK_EQ(fx_png(path, 32, 32, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 32, 32, BG), 0);
	CHECK_EQ(count(out, 32, 0, 0, 32, 32, 0xffff), 32 * 32);
	/* 16-bit PNGs: 600x600 RGB16 (2.16 MB per buffer) decodes to 8 bits */
	{
		size_t row = 1 + 600 * 6, i, x;
		uint8_t *raw = malloc(row * 600);

		for (i = 0; i < 600; i++) {
			raw[i * row] = 0;
			for (x = 0; x < 600; x++) {
				uint8_t *s = raw + i * row + 1 + x * 6;

				s[0] = 0xff; s[1] = 0xff;   /* R 65535 */
				s[2] = 0x00; s[3] = 0x00;   /* G 0 */
				s[4] = 0x80; s[5] = 0x00;   /* B 32768 */
			}
		}
		snprintf(path, sizeof(path), "%s/rgb16.png", dir);
		CHECK_EQ(png_raw(path, 600, 600, 16, 2, raw, row * 600), 0);
		free(raw);
		CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), 0);
		CHECK_EQ(count(out, 64, 0, 0, 64, 64, FROG_RGB565(255, 0, 128)), 64 * 64);
	}
	/* 1024x1024 RGBA16: 8 MiB at the source depth: refused before decoding */
	{
		size_t row = 1 + 1024 * 8;
		uint8_t *raw = calloc(row, 1024);

		snprintf(path, sizeof(path), "%s/rgba16.png", dir);
		CHECK(raw != NULL);
		CHECK_EQ(png_raw(path, 1024, 1024, 16, 6, raw, row * 1024), 0);
		free(raw);
		CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
	}
	/* zlib bomb: a 64x64 RGB header over 9 MiB of zeros.  stb grows its
	 * output buffer by doubling; the 12.6 MB step is refused (without the
	 * budget it would be allocated, then rejected as corrupt) */
	{
		size_t len = (size_t)9 << 20;
		uint8_t *raw = calloc(len, 1);

		snprintf(path, sizeof(path), "%s/bomb.png", dir);
		CHECK(raw != NULL);
		CHECK_EQ(png_raw(path, 64, 64, 8, 2, raw, len), 0);
		free(raw);
		CHECK(fx_size(path) < 256 * 1024);
		CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
		CHECK(frog_stb_budget_peak() <= (size_t)12 << 20);
	}
}

void t_image_limits(void)
{
	const char *dir = fx_tmpdir("image-limits");
	static uint16_t out[64 * 64];
	char path[1024];
	uint8_t *p;

	/* wider than 4096 */
	p = solid(5000, 2, 3, 1, 2, 3, 0);
	snprintf(path, sizeof(path), "%s/wide.png", dir);
	CHECK_EQ(fx_png(path, 5000, 2, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
	/* within 4096x4096 but over the pixel budget (2 Mpx) */
	p = solid(1500, 1500, 1, 9, 0, 0, 0);
	snprintf(path, sizeof(path), "%s/big.png", dir);
	CHECK_EQ(fx_png(path, 1500, 1500, 1, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -E2BIG);
	/* a 1200x1600 scan (1.92 Mpx) is within it */
	p = solid(1200, 1600, 3, 0, 255, 0, 0);
	snprintf(path, sizeof(path), "%s/scan.png", dir);
	CHECK_EQ(fx_png(path, 1200, 1600, 3, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 48, 64, BG), 0);
	CHECK_EQ(count(out, 48, 0, 0, 48, 64, 0x07e0), 48 * 64);
	/* exactly at the budget: decodes, a huge downscale */
	p = solid(4096, 256, 1, 255, 0, 0, 0);
	snprintf(path, sizeof(path), "%s/edge.png", dir);
	CHECK_EQ(fx_png(path, 4096, 256, 1, p), 0);
	free(p);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), 0); /* 64x4 at y = 30 */
	CHECK_EQ(count(out, 64, 0, 30, 64, 34, 0xffff), 64 * 4);
	CHECK_EQ(count(out, 64, 0, 0, 64, 64, BG), 64 * 60);
	/* bad input */
	snprintf(path, sizeof(path), "%s/missing.png", dir);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -ENOENT);
	snprintf(path, sizeof(path), "%s/junk.png", dir);
	CHECK_EQ(fx_write(path, "this is not an image at all", 27), 0);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -EINVAL);
	CHECK_EQ(fx_write(path, "", 0), 0);
	CHECK_EQ(frog_image_load_fit(path, out, 64, 64, BG), -EINVAL);
	CHECK_EQ(frog_image_load_fit(dir, out, 64, 64, BG), -EINVAL); /* a directory */
	CHECK_EQ(frog_image_load_fit(path, out, 0, 64, BG), -EINVAL);
	/* a truncated PNG */
	{
		uint8_t *q = solid(40, 40, 3, 10, 20, 30, 0), *file = malloc(100000);
		size_t n = 0;

		snprintf(path, sizeof(path), "%s/cut.png", dir);
		CHECK_EQ(fx_png(path, 40, 40, 3, q), 0);
		CHECK_EQ(fx_read(path, file, 100000, &n), 0);
		CHECK_EQ(fx_write(path, file, n / 2), 0);
		CHECK(frog_image_load_fit(path, out, 64, 64, BG) == -EINVAL);
		free(q);
		free(file);
	}
}
