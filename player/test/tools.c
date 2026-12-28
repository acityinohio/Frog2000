/* SPDX-License-Identifier: MIT
 *
 * tools.c: host helper of the player tests (test/run.py).  Linked with the
 * host libfrog, badge.c and pausemenu.c, so the expected images are drawn
 * by the same drawing code the player uses, independently of the player's
 * present path.
 *
 *   tools opts CORE                 the fixed options, one "key=value" per line
 *   tools romid FILE                "size crc" (frog_rom_identity_file)
 *   tools badge LEVEL BARS OUT.ppm  the 112x16 badge image for a level
 *                                   (1 OK .. 4 CUTOFF) and bar count
 *   tools pause IN.ppm OUT.ppm SEL ENABLED LEVEL BARS PREVIEW SLOT [STATUS]
 *                                   IN dimmed to 50% (RGB565 (p>>1)&0x7bef)
 *                                   with the pause panel drawn on top;
 *                                   ENABLED is the row mask (1 Save,
 *                                   2 Load, 4 Quit); PREVIEW is empty, unknown,
 *                                   wait, none or a 128x96 PPM; SLOT 0-4
 *   tools scale IN.ppm W H OUT.ppm  frog_pic_scale to 128x96
 *   tools pausemove SEL DIR ENABLED   frog_pause_move
 *   tools pausesettle SEL ENABLED     frog_pause_settle
 */
#define _GNU_SOURCE
#include "badge.h"
#include "frog_ab.h"
#include "frog_batt.h"
#include "frog_coreopts.h"
#include "frog_draw.h"
#include "pausemenu.h"
#include "statepic.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t px[512 * 320], small[FROG_PIC_W * FROG_PIC_H];

static int read_ppm(const char *path, uint16_t *out, unsigned w, unsigned h)
{
	FILE *f = fopen(path, "rb");
	unsigned fw, fh, max, i;

	if (!f)
		return -1;
	if (fscanf(f, "P6 %u %u %u", &fw, &fh, &max) != 3 || fw != w || fh != h ||
	    max != 255 || fgetc(f) == EOF) {
		fclose(f);
		return -1;
	}
	for (i = 0; i < w * h; i++) {
		int r = fgetc(f), g = fgetc(f), b = fgetc(f);

		if (b == EOF) {
			fclose(f);
			return -1;
		}
		out[i] = (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
	}
	fclose(f);
	return 0;
}

static int write_ppm(const char *path, const uint16_t *in, unsigned w, unsigned h)
{
	FILE *f = fopen(path, "wb");
	unsigned i;

	if (!f)
		return -1;
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	for (i = 0; i < w * h; i++) {
		unsigned r = (in[i] >> 11) & 31u, g = (in[i] >> 5) & 63u, b = in[i] & 31u;

		fputc((int)((r << 3) | (r >> 2)), f);
		fputc((int)((g << 2) | (g >> 4)), f);
		fputc((int)((b << 3) | (b >> 2)), f);
	}
	return fclose(f);
}

static void batt_state(frog_batt_t *b, int level, int bars)
{
	memset(b, 0, sizeof(*b));
	b->valid = level != FROG_BATT_UNKNOWN;
	b->level = (frog_batt_level_t)level;
	b->bars = bars;
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "opts")) {
		const frog_coreopt_t *o;

		for (o = frog_coreopts; o->core; o++)
			if (!strcmp(o->core, argv[2]))
				printf("%s=%s\n", o->key, o->value);
		return 0;
	}
	if (argc == 3 && !strcmp(argv[1], "romid")) {
		uint32_t size, crc;

		if (frog_rom_identity_file(argv[2], &size, &crc) < 0)
			return 1;
		printf("%u %u\n", size, crc);
		return 0;
	}
	if (argc == 5 && !strcmp(argv[1], "badge")) {
		frog_badge_t s;
		frog_batt_t b;
		static uint16_t img[FROG_BADGE_W * FROG_BADGE_H];

		batt_state(&b, atoi(argv[2]), atoi(argv[3]));
		frog_badge_reset(&s);
		(void)frog_badge_update(&s, &b, 0, img);
		return write_ppm(argv[4], img, FROG_BADGE_W, FROG_BADGE_H) ? 1 : 0;
	}
	if ((argc == 10 || argc == 11) && !strcmp(argv[1], "pause")) {
		frog_canvas_t c = { px, 320, 240, 320 };
		frog_batt_t b;
		frog_preview_t p = { FROG_PREVIEW_PICTURE, small };
		unsigned i;

		if (read_ppm(argv[2], px, 320, 240) < 0) {
			fprintf(stderr, "tools: cannot read %s\n", argv[2]);
			return 1;
		}
		for (i = 0; i < 320 * 240; i++)
			px[i] = (uint16_t)((px[i] >> 1) & 0x7befu);
		if (!strcmp(argv[8], "empty"))
			p.what = FROG_PREVIEW_EMPTY;
		else if (!strcmp(argv[8], "unknown"))
			p.what = FROG_PREVIEW_UNKNOWN;
		else if (!strcmp(argv[8], "wait"))
			p.what = FROG_PREVIEW_WAIT;
		else if (!strcmp(argv[8], "none"))
			p.what = FROG_PREVIEW_NONE;
		else if (read_ppm(argv[8], small, FROG_PIC_W, FROG_PIC_H) < 0) {
			fprintf(stderr, "tools: cannot read %s\n", argv[8]);
			return 1;
		}
		batt_state(&b, atoi(argv[6]), atoi(argv[7]));
		frog_pause_draw(&c, &b, atoi(argv[4]), (unsigned)atoi(argv[5]),
				atoi(argv[9]), argc == 11 ? argv[10] : NULL, &p);
		return write_ppm(argv[3], px, 320, 240) ? 1 : 0;
	}
	if (argc == 6 && !strcmp(argv[1], "scale")) {
		unsigned w = (unsigned)atoi(argv[3]), h = (unsigned)atoi(argv[4]);

		if (!w || !h || w > 512 || h > 320 || read_ppm(argv[2], px, w, h) < 0) {
			fprintf(stderr, "tools: cannot read %s\n", argv[2]);
			return 1;
		}
		frog_pic_scale(small, px, w, h, w);
		return write_ppm(argv[5], small, FROG_PIC_W, FROG_PIC_H) ? 1 : 0;
	}
	if (argc == 5 && !strcmp(argv[1], "pausemove")) {
		printf("%d\n", frog_pause_move(atoi(argv[2]), atoi(argv[3]), (unsigned)atoi(argv[4])));
		return 0;
	}
	if (argc == 4 && !strcmp(argv[1], "pausesettle")) {
		printf("%d\n", frog_pause_settle(atoi(argv[2]), (unsigned)atoi(argv[3])));
		return 0;
	}
	fprintf(stderr, "usage: tools opts CORE | romid FILE | badge LEVEL BARS OUT |"
		" pause IN OUT SEL ENABLED LEVEL BARS PREVIEW SLOT [STATUS] | scale IN W H OUT | pausemove SEL DIR ENABLED |"
		" pausesettle SEL ENABLED\n");
	return 2;
}
