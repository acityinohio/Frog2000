/* SPDX-License-Identifier: MIT
 *
 * frog_font.h (private): bitmap font tables generated at build time by
 * tools/bdf2c.py from the vendored Spleen BDF sources.
 */
#ifndef FROG_FONT_H
#define FROG_FONT_H

#include <stdint.h>

typedef struct {
	uint8_t w, h;          /* cell size in pixels */
	uint8_t bpr;           /* bytes per glyph row (MSB = leftmost pixel) */
	uint16_t count;        /* number of glyphs */
	const uint16_t *cps;   /* sorted code points */
	const uint8_t *bits;   /* count * h * bpr bytes */
} frog_font_t;

extern const frog_font_t frog_fonts[2];

#endif
