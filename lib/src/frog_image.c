/* SPDX-License-Identifier: MIT
 *
 * frog_image.c: box art decode (stb_image) and aspect-correct fit.
 *
 * Memory is bounded for the NOMMU kernel, where every malloc is one
 * physically contiguous block of the next power-of-two order:
 *  - the file may be at most FROG_IMAGE_MAX_FILE (4 MiB, order 10) bytes;
 *  - stbi_info_from_memory() must report at most 4096x4096 and at most
 *    FROG_IMAGE_MAX_PIXELS (2 Mpx, which also bounds the decode time);
 *  - during the decode, every stb allocation goes through the counting
 *    allocator of frog_stb.h, armed with FROG_IMAGE_MAX_BLOCK (no block
 *    above 8 MiB - 64 KiB, so never above order 11 with the allocator's
 *    header) and FROG_IMAGE_MAX_LIVE (file + stb buffers live at once at
 *    most 12 MiB).
 * Any of these gives -E2BIG.  Bytes live per source pixel, plus the file:
 * RGB PNG and 4:4:4 JPEG 6 (under 2 Mpx: a 1200x1600 scan fits), RGBA PNG
 * 8 (about 1.5 Mpx: 1024x1024 fits), baseline 4:2:0 JPEG 4.5 (the whole
 * 2 Mpx), progressive 4:2:0 JPEG 7.5 (about 1.6 Mpx); 16-bit PNGs twice
 * that.  The decoded image is 3 bytes per pixel (4 with alpha, which is
 * blended over bg).  Downscaling averages whole source spans (box
 * filter); upscaling repeats pixels (nearest).
 */
#define _GNU_SOURCE
#include "frog_image.h"
#include "frog_draw.h"
#include "frog_priv.h"
#include "frog_stb.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define FROG_IMAGE_MAX_DIM 4096
#define FROG_IMAGE_MAX_PIXELS (2048u * 1024u)
#define FROG_IMAGE_MAX_FILE (4u << 20)
#define FROG_IMAGE_MAX_BLOCK ((8u << 20) - (64u << 10))
#define FROG_IMAGE_MAX_LIVE (12u << 20)

static int read_file(const char *path, uint8_t **data, size_t *size)
{
	struct stat st;
	int fd, r;

	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	if (fstat(fd, &st) < 0) {
		r = -errno;
		close(fd);
		return r;
	}
	if (!S_ISREG(st.st_mode) || st.st_size <= 0) {
		close(fd);
		return -EINVAL;
	}
	if ((uint64_t)st.st_size > FROG_IMAGE_MAX_FILE) {
		close(fd);
		return -E2BIG;
	}
	*size = (size_t)st.st_size;
	*data = malloc(*size);
	if (!*data) {
		close(fd);
		return -ENOMEM;
	}
	r = frog_pread_full(fd, *data, *size, 0);
	close(fd);
	if (r) {
		free(*data);
		*data = NULL;
	}
	return r;
}

/* Scale src (w x h, comp 3 or 4) into the dw x dh rectangle at (ox, oy)
 * of out (box_w wide). */
static void fit(const uint8_t *src, int w, int h, int comp, uint16_t *out, int box_w, int ox, int oy,
		int dw, int dh, uint16_t bg)
{
	uint64_t bg_r = (uint64_t)((bg >> 11) & 0x1f) * 255u / 31u;
	uint64_t bg_g = (uint64_t)((bg >> 5) & 0x3f) * 255u / 63u;
	uint64_t bg_b = (uint64_t)(bg & 0x1f) * 255u / 31u;
	int dx, dy;

	for (dy = 0; dy < dh; dy++) {
		int y0 = (int)((int64_t)dy * h / dh);
		int y1 = (int)((int64_t)(dy + 1) * h / dh);
		uint16_t *row = out + (size_t)(oy + dy) * (size_t)box_w + (size_t)ox;

		if (y1 <= y0)
			y1 = y0 + 1;
		for (dx = 0; dx < dw; dx++) {
			int x0 = (int)((int64_t)dx * w / dw);
			int x1 = (int)((int64_t)(dx + 1) * w / dw);
			uint64_t sr = 0, sg = 0, sb = 0, sa = 0, n, r, g, b;
			int x, y;

			if (x1 <= x0)
				x1 = x0 + 1;
			for (y = y0; y < y1; y++) {
				const uint8_t *p = src + ((size_t)y * (size_t)w + (size_t)x0) * (size_t)comp;

				for (x = x0; x < x1; x++, p += comp) {
					uint32_t a = comp == 4 ? p[3] : 255u;

					sr += (uint32_t)p[0] * a;
					sg += (uint32_t)p[1] * a;
					sb += (uint32_t)p[2] * a;
					sa += a;
				}
			}
			n = (uint64_t)(x1 - x0) * (uint64_t)(y1 - y0);
			/* premultiplied average, blended over bg, rounded */
			r = (sr + bg_r * (n * 255u - sa) + n * 255u / 2) / (n * 255u);
			g = (sg + bg_g * (n * 255u - sa) + n * 255u / 2) / (n * 255u);
			b = (sb + bg_b * (n * 255u - sa) + n * 255u / 2) / (n * 255u);
			row[dx] = FROG_RGB565(r > 255 ? 255u : (unsigned)r, g > 255 ? 255u : (unsigned)g,
					      b > 255 ? 255u : (unsigned)b);
		}
	}
}

int frog_image_load_fit(const char *path, uint16_t *out, int box_w, int box_h, uint16_t bg)
{
	uint8_t *file = NULL, *img;
	size_t size = 0, i;
	int w, h, comp, req, dw, dh, r;

	if (!path || !out || box_w <= 0 || box_h <= 0)
		return -EINVAL;
	r = read_file(path, &file, &size);
	if (r)
		return r;
	if (size > 0x7fffffffu || !stbi_info_from_memory(file, (int)size, &w, &h, &comp)) {
		free(file);
		return -EINVAL;
	}
	if (w <= 0 || h <= 0) {
		free(file);
		return -EINVAL;
	}
	if (w > FROG_IMAGE_MAX_DIM || h > FROG_IMAGE_MAX_DIM ||
	    (uint64_t)w * (uint64_t)h > FROG_IMAGE_MAX_PIXELS) {
		free(file);
		return -E2BIG;
	}
	req = (comp == 2 || comp == 4) ? 4 : 3;
	{
		/* fast reject: the decoded image (at the source depth) or the
		 * converted one would be a block over the limit */
		uint64_t px = (uint64_t)w * (uint64_t)h;
		uint64_t native = px * (uint64_t)(comp > 0 ? comp : 4) *
				  (stbi_is_16_bit_from_memory(file, (int)size) ? 2u : 1u);
		uint64_t conv = px * (uint64_t)req;

		if (native > FROG_IMAGE_MAX_BLOCK || conv > FROG_IMAGE_MAX_BLOCK) {
			free(file);
			return -E2BIG;
		}
	}
	frog_stb_budget_arm(FROG_IMAGE_MAX_BLOCK, FROG_IMAGE_MAX_LIVE, size);
	img = stbi_load_from_memory(file, (int)size, &w, &h, &comp, req);
	r = frog_stb_budget_disarm();
	free(file);
	if (!img)
		return r ? -E2BIG : -EINVAL;
	if ((uint64_t)w * (uint64_t)box_h >= (uint64_t)h * (uint64_t)box_w) {
		dw = box_w;
		dh = (int)(((uint64_t)h * (uint64_t)box_w + (uint64_t)w / 2) / (uint64_t)w);
	} else {
		dh = box_h;
		dw = (int)(((uint64_t)w * (uint64_t)box_h + (uint64_t)h / 2) / (uint64_t)h);
	}
	if (dw < 1)
		dw = 1;
	if (dh < 1)
		dh = 1;
	if (dw > box_w)
		dw = box_w;
	if (dh > box_h)
		dh = box_h;
	for (i = 0; i < (size_t)box_w * (size_t)box_h; i++)
		out[i] = bg;
	fit(img, w, h, req, out, box_w, (box_w - dw) / 2, (box_h - dh) / 2, dw, dh, bg);
	stbi_image_free(img);
	return 0;
}
