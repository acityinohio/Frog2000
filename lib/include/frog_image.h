/* SPDX-License-Identifier: MIT
 *
 * frog_image.h: box art decoding (stb_image, PNG and baseline/progressive
 * JPEG) scaled to fit a box with the aspect ratio kept, centred on bg.
 * Downscaling uses an integer area (box) filter; upscaling, nearest.
 */
#ifndef FROG_IMAGE_H
#define FROG_IMAGE_H

#include <stdint.h>

/* Decode path and write a box_w x box_h RGB565 image into out (stride
 * box_w).  Returns 0, or a negative errno (-ENOENT, -EINVAL bad image,
 * -E2BIG: a source larger than 4096x4096 or with more than 2 Mpx
 * (2048x1024 pixels), a file larger than 4 MiB, or a decode that would
 * need a single block over 8 MiB - 64 KiB or more than 12 MiB live with
 * the file (NOMMU: every allocation is one physically contiguous block, so
 * no decode asks for more than an order-11 block; about 1.5 Mpx with
 * alpha, just under 2 Mpx without). */
int frog_image_load_fit(const char *path, uint16_t *out, int box_w, int box_h, uint16_t bg);

#endif
