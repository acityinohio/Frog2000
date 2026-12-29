/* SPDX-License-Identifier: MIT
 *
 * pausemenu.c: pause menu drawing (see pausemenu.h).
 */
#include "pausemenu.h"

#include <string.h>

static const char *const rows[FROG_PAUSE_ROWS] = { "Save State", "Load State", "Quit Game" };

/* ---- row icons ----
 * 24x24 pixel maps drawn by Frog2000 itself (original art, no image files),
 * in the launcher's icon style (icons.c): a dark outline 'K' around flat
 * colours.  '.' is transparent; every other character is a palette entry.
 * Save State: a floppy disk with a green arrow pointing into its label.
 * Load State: the same disk with the arrow pointing out of it.
 * Quit Game: a door with a red arrow leaving it. */
typedef struct {
	char ch;
	uint8_t r, g, b;
} icon_pal_t;

static const icon_pal_t icon_pal[] = {
	{ 'K', 0x14, 0x14, 0x18 }, /* outline */
	{ 'G', 0xc4, 0xc4, 0xbc }, /* light grey (disk shutter) */
	{ 'd', 0x58, 0x58, 0x60 }, /* dark grey (shutter slot) */
	{ 'k', 0x2c, 0x2c, 0x32 }, /* near black (doorway) */
	{ 'B', 0x38, 0x60, 0xd0 }, /* blue (disk body) */
	{ 'W', 0xf0, 0xf0, 0xf0 }, /* white (disk label) */
	{ 'N', 0x38, 0xa8, 0x48 }, /* green (save/load arrow) */
	{ 'Y', 0xf0, 0xc8, 0x30 }, /* yellow (door knob) */
	{ 'R', 0xd8, 0x30, 0x50 }, /* red (exit arrow) */
	{ 'O', 0xb8, 0x78, 0x38 }, /* wood (door) */
	{ 0, 0, 0, 0 }
};

static const char *const icon_save[FROG_PAUSE_ICON] = {
	"........................",
	"..KKKKKKKKKKKKKKKKKKK...",
	"..KBBBKGGGGGGGGGGKBBBK..",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGGGGGKBBBBK.",
	"..KBBBKKKKKKKKKKKKBBBBK.",
	"..KBBBBBBBBBBBBBBBBBBBK.",
	"..KBBKKKKKKKKKKKKKKKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWKKKKNNNKKKKWKBBK.",
	"..KBBKWKNNNNNNNNNKWKBBK.",
	"..KBBKWKKNNNNNNNKKWKBBK.",
	"..KBBKWWKKNNNNNKKWWKBBK.",
	"..KBBKWWWKKNNNKKWWWKBBK.",
	"..KBBKWWWWKKNKKWWWWKBBK.",
	"..KBBKWWWWWKKKWWWWWKBBK.",
	"..KKKKKKKKKKKKKKKKKKKKK.",
	"........................",
	"........................",
};

static const char *const icon_load[FROG_PAUSE_ICON] = {
	"........................",
	"..KKKKKKKKKKKKKKKKKKK...",
	"..KBBBKGGGGGGGGGGKBBBK..",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGddGGKBBBBK.",
	"..KBBBKGGGGGGGGGGKBBBBK.",
	"..KBBBKKKKKKKKKKKKBBBBK.",
	"..KBBBBBBBBBBBBBBBBBBBK.",
	"..KBBKKKKKKKKKKKKKKKBBK.",
	"..KBBKWWWWWKKKWWWWWKBBK.",
	"..KBBKWWWWKKNKKWWWWKBBK.",
	"..KBBKWWWKKNNNKKWWWKBBK.",
	"..KBBKWWKKNNNNNKKWWKBBK.",
	"..KBBKWKKNNNNNNNKKWKBBK.",
	"..KBBKWKNNNNNNNNNKWKBBK.",
	"..KBBKWKKKKNNNKKKKWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KBBKWWWWKNNNKWWWWKBBK.",
	"..KKKKKKKKKKKKKKKKKKKKK.",
	"........................",
	"........................",
};

static const char *const icon_quit[FROG_PAUSE_ICON] = {
	"........................",
	"..KKKKKKKKKKKKK.........",
	"..KOOOOOOKKkkkK.........",
	"..KOOOOOOOKkkkK.........",
	"..KOOOOOOOKkkkK.........",
	"..KOOOOOOOKkkkK.........",
	"..KOOOOOOOKkkkK.KKK.....",
	"..KOOOOOOOKkkkK.KRKK....",
	"..KOOOOOOOKkkkK.KRRKK...",
	"..KOOOOOOOKkkkK.KRRRKK..",
	"..KOOOOOOOKKKKKKKRRRRKK.",
	"..KOOOOOOOKKRRRRRRRRRRKK",
	"..KOOOOOYOKKRRRRRRRRRRRK",
	"..KOOOOOYOKKRRRRRRRRRRKK",
	"..KOOOOOOOKKKKKKKRRRRKK.",
	"..KOOOOOOOKkkkK.KRRRKK..",
	"..KOOOOOOOKkkkK.KRRKK...",
	"..KOOOOOOOKkkkK.KRKK....",
	"..KOOOOOOOKkkkK.KKK.....",
	"..KOOOOOOOKkkkK.........",
	"..KOOOOOOOKkkkK.........",
	"..KOOOOOOKKkkkK.........",
	"..KKKKKKKKKKKKK.........",
	"........................",
};

static const char *const *const icons[FROG_PAUSE_ROWS] = { icon_save, icon_load, icon_quit };

/* A greyed icon keeps its shape: every colour becomes a grey of about the
 * same lightness, squeezed into 0x28..0x88 (FROG_C_DISABLED is 0x60). */
static uint16_t icon_color(const icon_pal_t *p, int disabled)
{
	unsigned l, v;

	if (!disabled)
		return FROG_RGB565(p->r, p->g, p->b);
	l = (77u * p->r + 150u * p->g + 29u * p->b) >> 8;
	v = 0x28u + l * 0x60u / 255u;
	return FROG_RGB565(v, v + 4u, v + 8u);
}

static void draw_icon(frog_canvas_t *c, int x0, int y0, const char *const *map, int disabled)
{
	int x, y;

	for (y = 0; y < FROG_PAUSE_ICON; y++) {
		int py = y0 + y;

		if (py < 0 || py >= c->h)
			continue;
		for (x = 0; x < FROG_PAUSE_ICON; x++) {
			const icon_pal_t *p;
			int px = x0 + x;

			if (map[y][x] == '.' || px < 0 || px >= c->w)
				continue;
			for (p = icon_pal; p->ch && p->ch != map[y][x]; p++)
				;
			if (p->ch)
				c->px[py * c->stride + px] = icon_color(p, disabled);
		}
	}
}

/* A round 16x16 badge with the button letter: the launcher's footer badge
 * (launcher/ui.c badge(): a FROG_C_DIM disc, the letter cut out of it in
 * the background colour, 8x16 at x+4), here on the panel colour. */
static void draw_badge(frog_canvas_t *c, int x, int y, const char *letter)
{
	int dx, dy;

	for (dy = 0; dy < FROG_PAUSE_BADGE; dy++)
		for (dx = 0; dx < FROG_PAUSE_BADGE; dx++) {
			int ex = 2 * dx - 15, ey = 2 * dy - 15;

			if (ex * ex + ey * ey <= 16 * 16)
				frog_fill(c, x + dx, y + dy, 1, 1, FROG_C_DIM);
		}
	frog_text(c, x + 4, y, letter, FROG_C_PANEL, FROG_FONT_8x16);
}

/* FROG_PAUSE_HINT, "A Confirm  B Back", drawn the way the launcher draws
 * its footer ("A Play  B Back"): per button a badge, 4 px, the label in
 * FROG_C_DIM, 14 px to the next button.  The line is centred under the rows. */
static void draw_hint(frog_canvas_t *c)
{
	static const char *const hint[] = { "A", "Confirm", "B", "Back" };
	int x = FROG_PAUSE_HINT_X;
	unsigned i;

	for (i = 0; i + 1 < sizeof(hint) / sizeof(hint[0]); i += 2) {
		draw_badge(c, x, FROG_PAUSE_HINT_Y, hint[i]);
		x += FROG_PAUSE_BADGE + FROG_PAUSE_BADGE_GAP;
		x += frog_text(c, x, FROG_PAUSE_HINT_Y, hint[i + 1], FROG_C_DIM, FROG_FONT_8x16);
		x += FROG_PAUSE_HINT_GAP;
	}
}

static void centred(frog_canvas_t *c, int x, int w, int y, const char *s, uint16_t color)
{
	frog_text(c, x + (w - frog_text_width(s, FROG_FONT_8x16)) / 2, y, s, color,
		  FROG_FONT_8x16);
}

/* The saved state's picture, or why there is none. */
static void draw_preview(frog_canvas_t *c, const frog_preview_t *p)
{
	static const char *const why[] = { "No state yet", "", "", "No preview" };
	const int x = FROG_PAUSE_PIC_X, y = FROG_PAUSE_PIC_Y;

	frog_rect(c, x - 1, y - 1, FROG_PAUSE_PIC_W + 2, FROG_PAUSE_PIC_H + 2, FROG_C_DIM);
	if (p->what == FROG_PREVIEW_PICTURE) {
		frog_blit(c, x, y, p->px, FROG_PAUSE_PIC_W, FROG_PAUSE_PIC_H, FROG_PAUSE_PIC_W);
		return;
	}
	frog_fill(c, x, y, FROG_PAUSE_PIC_W, FROG_PAUSE_PIC_H, FROG_C_BG);
	centred(c, x, FROG_PAUSE_PIC_W, y + (FROG_PAUSE_PIC_H - 16) / 2, why[p->what], FROG_C_DIM);
}

/* A triangle in the style of the font, pointing left (dir -1) or right. */
static void draw_arrow(frog_canvas_t *c, int x, int y, int dir)
{
	int i;

	for (i = 0; i < FROG_PAUSE_ARROW_W; i++)
		frog_fill(c, x + (dir < 0 ? i : FROG_PAUSE_ARROW_W - 1 - i),
			  y + FROG_PAUSE_ARROW_H / 2 - i, 1, 2 * i + 1, FROG_C_TEXT);
}

/* "Slot 2" over the picture; choose: Left and Right change it now. */
static void draw_slot(frog_canvas_t *c, int slot, int choose)
{
	char s[] = "Slot 0";
	const int x = FROG_PAUSE_SLOT_X, y = FROG_PAUSE_SLOT_Y + (16 - FROG_PAUSE_ARROW_H) / 2;
	int w;

	s[5] = (char)('0' + slot);
	w = frog_text(c, x, FROG_PAUSE_SLOT_Y, s, choose ? FROG_C_TEXT : FROG_C_DIM,
		      FROG_FONT_8x16);
	if (!choose)
		return;
	draw_arrow(c, x - FROG_PAUSE_ARROW_GAP - FROG_PAUSE_ARROW_W, y, -1);
	draw_arrow(c, x + w + FROG_PAUSE_ARROW_GAP, y, 1);
}

static int row_enabled(int row, unsigned enabled)
{
	return row == FROG_PAUSE_QUIT || (enabled & FROG_PAUSE_BIT(row));
}

void frog_pause_draw(frog_canvas_t *c, const frog_batt_t *b, int sel, unsigned enabled,
		     int slot, const char *status, const frog_preview_t *preview)
{
	/* what the chosen row does with the state in the preview */
	static const char *const caption[FROG_PAUSE_ROWS] = {
		"Will be replaced", "Will be loaded", "Saved state"
	};
	int i;

	frog_fill(c, FROG_PAUSE_X, FROG_PAUSE_Y, FROG_PAUSE_W, FROG_PAUSE_H, FROG_C_PANEL);
	frog_rect(c, FROG_PAUSE_X, FROG_PAUSE_Y, FROG_PAUSE_W, FROG_PAUSE_H, FROG_C_DIM);
	frog_text(c, FROG_PAUSE_X + 8, FROG_PAUSE_Y + 5, "Paused", FROG_C_TEXT, FROG_FONT_8x16);
	frog_battery_icon(c, FROG_PAUSE_X + FROG_PAUSE_W - 8 - FROG_BATT_ICON_W,
			  FROG_PAUSE_Y + 8, b, 0);
	if (slot)
		draw_slot(c, slot, sel != FROG_PAUSE_QUIT);
	draw_preview(c, preview);
	for (i = 0; i < FROG_PAUSE_ROWS; i++) {
		int y = FROG_PAUSE_ROW_Y + i * FROG_PAUSE_ROW_H;
		int disabled = !row_enabled(i, enabled);
		uint16_t color = disabled ? FROG_C_DISABLED : FROG_C_TEXT;

		if (i == sel && !disabled)
			frog_fill(c, FROG_PAUSE_LIST_X, y, FROG_PAUSE_LIST_W, FROG_PAUSE_ROW_H,
				  FROG_C_SEL);
		draw_icon(c, FROG_PAUSE_ICON_X, y + (FROG_PAUSE_ROW_H - FROG_PAUSE_ICON) / 2,
			  icons[i], disabled);
		frog_text_fit(c, FROG_PAUSE_TEXT_X, y + (FROG_PAUSE_ROW_H - 24) / 2, rows[i], color,
			      FROG_FONT_12x24, FROG_PAUSE_LIST_X + FROG_PAUSE_LIST_W - FROG_PAUSE_TEXT_X);
	}
	if (status && *status)
		centred(c, FROG_PAUSE_PIC_X, FROG_PAUSE_PIC_W, FROG_PAUSE_HINT_Y, status,
			FROG_C_TEXT);
	else if (preview->what > FROG_PREVIEW_UNKNOWN)
		centred(c, FROG_PAUSE_PIC_X, FROG_PAUSE_PIC_W, FROG_PAUSE_HINT_Y, caption[sel],
			FROG_C_DIM);
	else if (preview->what == FROG_PREVIEW_EMPTY && slot && sel != FROG_PAUSE_QUIT)
		centred(c, FROG_PAUSE_PIC_X, FROG_PAUSE_PIC_W, FROG_PAUSE_HINT_Y, "Empty slot",
			FROG_C_DIM);
	draw_hint(c);
}

int frog_pause_move(int sel, int dir, unsigned enabled)
{
	int i;

	for (i = 0; i < FROG_PAUSE_ROWS; i++) {
		sel = (sel + dir + FROG_PAUSE_ROWS) % FROG_PAUSE_ROWS;
		if (row_enabled(sel, enabled))
			return sel;
	}
	return FROG_PAUSE_QUIT;
}

int frog_pause_settle(int sel, unsigned enabled)
{
	if (sel >= 0 && sel < FROG_PAUSE_ROWS && row_enabled(sel, enabled))
		return sel;
	if (sel < 0 || sel >= FROG_PAUSE_ROWS)
		sel = FROG_PAUSE_SAVE;
	return frog_pause_move(sel, 1, enabled);
}

int frog_pause_slot(int slot, int dir, int sel)
{
	if (sel == FROG_PAUSE_QUIT)
		return slot;
	return (slot - 1 + dir + FROG_PAUSE_SLOTS) % FROG_PAUSE_SLOTS + 1;
}

/* ---- buttons while the menu opens ---- */

void frog_pausepad_open(frog_pausepad_t *p, uint32_t held, uint64_t now_us)
{
	memset(p, 0, sizeof(*p));
	p->held = held;
	p->last_us = now_us;
	frog_repeat_reset(&p->repeat, held);
}

void frog_pausepad_look(frog_pausepad_t *p, uint32_t held, uint64_t now_us)
{
	uint32_t pressed = frog_repeat_step(&p->repeat, held, now_us);

	if (now_us - p->last_us > FROG_PAUSEPAD_BLIND_US)
		p->blind_us = now_us;
	if (now_us - p->last_us > p->longest_us)
		p->longest_us = (uint32_t)(now_us - p->last_us);
	p->last_us = now_us;
	if ((held & ~p->held & (FROG_BTN_UP | FROG_BTN_DOWN | FROG_BTN_LEFT | FROG_BTN_RIGHT)) &&
			p->blind_us && now_us - p->blind_us < FROG_PAUSEPAD_BURST_US)
		p->blind_us = now_us; /* the presses before it may be missing */
	p->held = held;
	if (p->stage < FROG_PAUSEPAD_LOOP)
		pressed &= ~(FROG_BTN_START | FROG_BTN_SELECT);
	if (p->stage < FROG_PAUSEPAD_SHOWN)
		pressed &= ~(FROG_BTN_A | FROG_BTN_B);
	if (!pressed)
		return;
	if (p->n < sizeof(p->press) / sizeof(p->press[0]))
		p->press[p->n++] = pressed;
	else
		p->blind_us = now_us; /* no room: lost */
}

uint32_t frog_pausepad_next(frog_pausepad_t *p)
{
	const uint32_t pressed = p->n ? p->press[0] : 0;

	if (p->n)
		memmove(p->press, p->press + 1, --p->n * sizeof(p->press[0]));
	return pressed;
}

void frog_pausepad_drop(frog_pausepad_t *p, uint32_t keep)
{
	unsigned i, n = 0;

	for (i = 0; i < p->n; i++)
		if (p->press[i] & keep)
			p->press[n++] = p->press[i];
	if (n < p->n)
		p->blind_us = p->last_us;
	p->n = n;
}

int frog_pausepad_doubt(const frog_pausepad_t *p, uint64_t now_us)
{
	return p->blind_us && now_us - p->blind_us < FROG_PAUSEPAD_DOUBT_US;
}
