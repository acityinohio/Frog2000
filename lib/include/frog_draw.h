/* SPDX-License-Identifier: MIT
 *
 * frog_draw.h: RGB565 software drawing for the launcher, the pause menu and
 * frogbench-run.  Fonts are Spleen (BSD-2-Clause, Frederic Cambus) bitmap
 * fonts compiled in from BDF at build time; no font file on the SD card.
 */
#ifndef FROG_DRAW_H
#define FROG_DRAW_H

#include <stdint.h>
#include "frog_batt.h"

typedef struct {
	uint16_t *px;
	int w, h;
	int stride; /* in pixels */
} frog_canvas_t;

#define FROG_RGB565(r, g, b) \
	((uint16_t)((((r) & 0xf8) << 8) | (((g) & 0xfc) << 3) | (((b) & 0xff) >> 3)))

/* Palette used by every Frog2000 screen (one look across launcher and pause). */
#define FROG_C_BG       FROG_RGB565(0x10, 0x14, 0x1c)
#define FROG_C_HEADER   FROG_RGB565(0x1c, 0x24, 0x34)
#define FROG_C_PANEL    FROG_RGB565(0x20, 0x28, 0x38)
#define FROG_C_SEL      FROG_RGB565(0x3a, 0x7b, 0x4c)
#define FROG_C_TEXT     FROG_RGB565(0xf0, 0xf0, 0xf0)
#define FROG_C_DIM      FROG_RGB565(0x90, 0x98, 0xa8)
#define FROG_C_DISABLED FROG_RGB565(0x60, 0x66, 0x70)
#define FROG_C_ACCENT   FROG_RGB565(0x7c, 0xd0, 0x6c)
#define FROG_C_WARN     FROG_RGB565(0xf0, 0x40, 0x30)

enum { FROG_FONT_8x16 = 0, FROG_FONT_12x24 = 1, FROG_FONT_COUNT };

void frog_fill(frog_canvas_t *c, int x, int y, int w, int h, uint16_t color);
void frog_rect(frog_canvas_t *c, int x, int y, int w, int h, uint16_t color); /* 1 px outline */
void frog_dim(frog_canvas_t *c, int x, int y, int w, int h);                 /* halve brightness */
void frog_blit(frog_canvas_t *c, int x, int y, const uint16_t *src, int w, int h, int src_stride);

/* Text is UTF-8; code points outside the font draw as '?'.  All calls clip
 * to the canvas.  Returns the x advance in pixels. */
int frog_text(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font);
int frog_text_width(const char *s, int font);
/* Draw at most max_w pixels; a longer string is cut and ends in "..". */
int frog_text_fit(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font, int max_w);
/* Draw s scrolled left by offset_px inside [x, x+max_w) (marquee). */
void frog_text_scroll(frog_canvas_t *c, int x, int y, const char *s, uint16_t color, int font,
		      int max_w, int offset_px);

/* 20x10 battery icon: outline, 4 bars; red when LOW/CRITICAL/CUTOFF; when
 * blink_off is non-zero only the outline is drawn; UNKNOWN draws an outline
 * with a '?'. */
#define FROG_BATT_ICON_W 20
#define FROG_BATT_ICON_H 10
void frog_battery_icon(frog_canvas_t *c, int x, int y, const frog_batt_t *b, int blink_off);

#endif
