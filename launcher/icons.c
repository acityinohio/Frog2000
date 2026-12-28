/* SPDX-License-Identifier: MIT
 *
 * icons.c: the 24x24 system icons of the SYSTEMS screen (docs/design.md §5.1),
 * drawn by Frog2000 itself from the pixel maps below (no image files):
 * Game Boy and Game Boy Color handhelds, a Game Boy Advance, NES, Super NES,
 * Genesis, Master System and PC Engine controllers, a Game Gear, and a
 * stopwatch for Benchmark.  '.' is transparent; every other character is a palette entry.
 */
#define _GNU_SOURCE
#include "launcher.h"

#include <string.h>

typedef struct {
	char ch;
	uint16_t color;
} pal_t;

static const pal_t base_pal[] = {
	{ 'K', FROG_RGB565(0x14, 0x14, 0x18) }, /* outline */
	{ 'G', FROG_RGB565(0xc4, 0xc4, 0xbc) }, /* light grey */
	{ 'g', FROG_RGB565(0x98, 0x98, 0xa0) }, /* mid grey */
	{ 'd', FROG_RGB565(0x58, 0x58, 0x60) }, /* dark grey */
	{ 'k', FROG_RGB565(0x2c, 0x2c, 0x32) }, /* near black */
	{ 'S', FROG_RGB565(0x8c, 0xb0, 0x2c) }, /* DMG screen */
	{ 'C', FROG_RGB565(0x50, 0xa8, 0xd8) }, /* colour screen */
	{ 'R', FROG_RGB565(0xd8, 0x30, 0x50) }, /* red */
	{ 'P', FROG_RGB565(0x8a, 0x4c, 0xc4) }, /* purple */
	{ 'I', FROG_RGB565(0x50, 0x48, 0xb8) }, /* indigo */
	{ 'N', FROG_RGB565(0x38, 0xa8, 0x48) }, /* green */
	{ 'B', FROG_RGB565(0x38, 0x60, 0xd0) }, /* blue */
	{ 'Y', FROG_RGB565(0xf0, 0xc8, 0x30) }, /* yellow */
	{ 'W', FROG_RGB565(0xf0, 0xf0, 0xf0) }, /* white */
	{ 0, 0 }
};

/* Game Boy (portrait handheld).  Game Boy Color reuses it with G -> P
 * (purple body) and S -> C (colour screen). */
static const char *const icon_gb[L_ICON] = {
	"....KKKKKKKKKKKKKKKK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGddddddddddddGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGdSSSSSSSSSSdGK....",
	"....KGddddddddddddGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGGKGGGGGGGGGGGK....",
	"....KGKKKGGGGGGGRRGK....",
	"....KGGKGGGGGRRGRRGK....",
	"....KGGGGGGGGRRGGGGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGGGGddGddGGGGGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGGGGGGGGGGGdGdK....",
	"....KGGGGGGGGGGdGdGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KGGGGGGGGGGGGGGK....",
	"....KKKKKKKKKKKKKKKK....",
};

static const char *const icon_gba[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"...KKKKKKKKKKKKKKKKKK...",
	"..KIIIIIIIIIIIIIIIIIIK..",
	".KIIIIIKKKKKKKKKKIIIIIK.",
	".KIIIIIKCCCCCCCCKIIIIIK.",
	".KIIIIIKCCCCCCCCKIIRRIK.",
	".KIIKIIKCCCCCCCCKIIRRIK.",
	".KIKKKIKCCCCCCCCKRRIIIK.",
	".KIIKIIKCCCCCCCCKRRIIIK.",
	".KIIIIIKCCCCCCCCKIIIIIK.",
	".KIIIIIKKKKKKKKKKIIIIIK.",
	"..KIIIIIIIIIIIIIIIIIIK..",
	"...KKKKKKKKKKKKKKKKKK...",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_nes[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	".KKKKKKKKKKKKKKKKKKKKKK.",
	".KGGGGGGGGGGGGGGGGGGGGK.",
	".KGddddddddddddddddddGK.",
	".KGddddddddddddddddddGK.",
	".KGdddKddddddddddddddGK.",
	".KGddKKKddggdggRRdRRdGK.",
	".KGdddKddddddddRRdRRdGK.",
	".KGddddddddddddddddddGK.",
	".KGddddddddddddddddddGK.",
	".KGGGGGGGGGGGGGGGGGGGGK.",
	".KKKKKKKKKKKKKKKKKKKKKK.",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_snes[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"..KKKKKK........KKKKKK..",
	".KGGGGGGKKKKKKKKGGGGGGK.",
	"KGGGGGGGGGGGGGGGGGBBGGGK",
	"KGGGGKGGGGGGGGGGGGBBGGGK",
	"KGGGGKGGGGGGGGGGNNGGRRGK",
	"KGGKKKKKGGGGGGGGNNGGRRGK",
	"KGGGGKGGGGddGddGGGYYGGGK",
	"KGGGGKGGGGGGGGGGGGYYGGGK",
	"KGGGGGGGGGGGGGGGGGGGGGGK",
	".KGGGGGGKKKKKKKKGGGGGGK.",
	"..KKKKKK........KKKKKK..",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_genesis[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"...gggggggggggggggggg...",
	"..gkkkkkkkkkkkkkkkkkkg..",
	".gkkkkkkkkkkkkkkkkkkkkg.",
	".gkkkdkkkkkkkkkkkkkkkkg.",
	".gkkkdkkkkkkkkkkkkRRkkg.",
	".gkdddddkkkkkkkRRkRRkkg.",
	".gkkkdkkkkkkRRkRRkkkkkg.",
	".gkkkdkkkkkkRRkkkkkkkkg.",
	".gkkkkkkkkkkkkkkkkkkkkg.",
	"..gkkkkkkkkkkkkkkkkkkg..",
	"...gggggggggggggggggg...",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_sms[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"gggggggggggggggggggggggg",
	"gkkkkkkkkkkkkkkkkkkkkkkg",
	"gkddddddkkkkkkkkkkkkkkkg",
	"gkddGGddkkkkkkkkkkkkkkkg",
	"gkddGGddkRRRkkGGkkkGGkkg",
	"gkGGGGGGkkkkkGGGGkGGGGkg",
	"gkGGGGGGkkkkkGGGGkGGGGkg",
	"gkddGGddkkkkkkGGkkkGGkkg",
	"gkddGGddkkkkkkkkkkkkkkkg",
	"gkddddddkkkkkkkkkkkkkkkg",
	"gkkkkkkkkkkkkkkkkkkkkkkg",
	"gggggggggggggggggggggggg",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_gg[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"..gggggggggggggggggggg..",
	".gkkkkkkkkkkkkkkkkkkkkg.",
	"gkkkkkddddddddddddkkkkkg",
	"gkkkkkdCCCCCCCCCCdkkRkkg",
	"gkkGkkdCCCCCCCCCCdkkkkkg",
	"gkGGGkdCCCCCCCCCCdkkkGGg",
	"gkkGkkdCCCCCCCCCCdkkkGGg",
	"gkkkkkdCCCCCCCCCCdkGGkkg",
	"gkkkkkdCCCCCCCCCCdkGGkkg",
	"gkkkkkddddddddddddkkkkkg",
	"gkkkkkkkkkkkkkkkkkkkkkkg",
	".gkkkkRRkCCkNNkkkkkkkkg.",
	"..gggggggggggggggggggg..",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_pce[L_ICON] = {
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	".gggggggggggggggggggggg.",
	"gWWWWWWWWWWWWWWWWWWWWWWg",
	"gWWWWWWWRRRRRRRRWWWWWWWg",
	"gWWWkkWWWWWWWWWWWWWWWWWg",
	"gWWWkkWWWWWWWWWWWWWkkkWg",
	"gWkkkkkkWWWWWWWkkkWkkkWg",
	"gWkkkkkkWWddWddkkkWkkkWg",
	"gWWWkkWWWWWWWWWkkkWWWWWg",
	"gWWWkkWWWWWWWWWWWWWWWWWg",
	"gWWWWWWWWWWWWWWWWWWWWWWg",
	"gGGGGGGGGGGGGGGGGGGGGGGg",
	".gggggggggggggggggggggg.",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
	"........................",
};

static const char *const icon_bench[L_ICON] = {
	"..........KKKK..........",
	"...........KK...........",
	".........KKKKKK.........",
	".......KKWWWWWWKK.......",
	"......KWWWWWWWWWWK......",
	".....KWWWWWWWWWWWWK.....",
	"....KWWWWWWWRWWWWWWK....",
	"....KWWWWWWWRWWWWWWK....",
	"...KWWWWWWWWRWWWWWWWK...",
	"...KWWWWWWWWRWWWWWWWK...",
	"...KWWWWWWWWRWWWWWWWK...",
	"...KWWWWWWWWKWWWWWWWK...",
	"...KWWWWWWWWWWWWWWWWK...",
	"...KWWWWWWWWWWWWWWWWK...",
	"...KWWWWWWWWWWWWWWWWK...",
	"....KWWWWWWWWWWWWWWK....",
	"....KWWWWWWWWWWWWWWK....",
	".....KWWWWWWWWWWWWK.....",
	"......KWWWWWWWWWWK......",
	".......KKWWWWWWKK.......",
	".........KKKKKK.........",
	"........................",
	"........................",
	"........................",
};

static uint16_t color_of(char ch, const char *remap)
{
	int i;

	/* remap: pairs "fromto..." applied before the palette lookup */
	for (i = 0; remap && remap[i] && remap[i + 1]; i += 2)
		if (ch == remap[i]) {
			ch = remap[i + 1];
			break;
		}
	for (i = 0; base_pal[i].ch; i++)
		if (base_pal[i].ch == ch)
			return base_pal[i].color;
	return FROG_C_TEXT;
}

static void draw_map(frog_canvas_t *c, int x, int y, const char *const map[L_ICON], const char *remap)
{
	int r;

	for (r = 0; r < L_ICON; r++) {
		const char *row = map[r];
		int col = 0;

		while (col < L_ICON && row[col]) {
			int start = col;
			char ch = row[col];

			while (col < L_ICON && row[col] == ch)
				col++;
			if (ch != '.')
				frog_fill(c, x + start, y + r, col - start, 1, color_of(ch, remap));
		}
	}
}

void icon_draw(frog_canvas_t *c, int x, int y, int id)
{
	switch (id) {
	case FROG_SYS_GB:
		draw_map(c, x, y, icon_gb, NULL);
		break;
	case FROG_SYS_GBC:
		draw_map(c, x, y, icon_gb, "GPSCRY");
		break;
	case FROG_SYS_GBA:
		draw_map(c, x, y, icon_gba, NULL);
		break;
	case FROG_SYS_NES:
		draw_map(c, x, y, icon_nes, NULL);
		break;
	case FROG_SYS_SNES:
		draw_map(c, x, y, icon_snes, NULL);
		break;
	case FROG_SYS_GENESIS:
		draw_map(c, x, y, icon_genesis, NULL);
		break;
	case FROG_SYS_SMS:
		draw_map(c, x, y, icon_sms, NULL);
		break;
	case FROG_SYS_GG:
		draw_map(c, x, y, icon_gg, NULL);
		break;
	case FROG_SYS_PCE:
		draw_map(c, x, y, icon_pce, NULL);
		break;
	default:
		draw_map(c, x, y, icon_bench, NULL);
		break;
	}
}
