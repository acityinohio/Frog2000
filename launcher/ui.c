/* SPDX-License-Identifier: MIT
 *
 * ui.c: drawing of the launcher screens (docs/design.md §5.1, §5.3) with frog_draw.
 *
 *   header      y 0-19 FROG_C_HEADER, title (6,2) 8x16, battery icon (292,5),
 *               "n/N" right-aligned before the icon (right edge x=286)
 *   SYSTEMS     7 rows of 28 px from y=22 to 217, more scroll: 24x24 icon at
 *               (10,row+2), title 12x24 at (44,row+2), ROM count 8x16 DIM
 *               right-aligned to x=312; selection bar FROG_C_SEL
 *   GAME LIST   11 rows x 17 px at y=26..212, x 0-167, text 8x16 at x=4, 20
 *               glyphs, longer names end in ".."; the selected row marquees
 *   box art     144x192 at (172,26) (ends at y=217); while the art is not
 *               known yet: the neutral placeholder (FROG_C_PANEL, 1 px DIM
 *               outline, the system icon in the middle); no art: the same
 *               panel with the title word-wrapped in 8x16 (at spaces, else
 *               after '-', '_', '/', '.', ':', ',')
 *   footer      y 220-239 FROG_C_HEADER: button hints, a 16 px round badge
 *               with the button letter and a DIM label ("A Open")
 *   BENCHMARK   the list layout at full width (39 glyphs), no art
 *   loading     the dimmed screen with a centred panel: title + name
 *   toast       a panel centred above the footer (at the top of the list when
 *               that would cover the selected row), 1 px FROG_C_WARN outline
 */
#define _GNU_SOURCE
#include "launcher.h"

#include <string.h>

#define FONT8 FROG_FONT_8x16
#define FONT12 FROG_FONT_12x24
#define G8 8
#define G12 12

void ui_header(frog_canvas_t *c, const char *title, const char *pos, const frog_batt_t *b)
{
	int pos_w = pos ? frog_text_width(pos, FONT8) : 0;
	int pos_x = 286 - pos_w;
	int title_w = (pos ? pos_x - 8 : 286) - 6;

	frog_fill(c, 0, 0, FROG_SCREEN_W, L_HEADER_H, FROG_C_HEADER);
	frog_text_fit(c, 6, 2, title, FROG_C_TEXT, FONT8, title_w);
	if (pos)
		frog_text(c, pos_x, 2, pos, FROG_C_DIM, FONT8);
	frog_battery_icon(c, L_BATT_X, L_BATT_Y, b, 0);
}

static void put_count(char *out, size_t n, int v)
{
	char tmp[16];
	size_t k = 0, i;
	unsigned u = v < 0 ? 0u : (unsigned)v;

	do {
		tmp[k++] = (char)('0' + u % 10);
		u /= 10;
	} while (u && k < sizeof(tmp));
	for (i = 0; i < k && i + 1 < n; i++)
		out[i] = tmp[k - 1 - i];
	out[i < n ? i : n - 1] = 0;
}

static const char *row_title(int id)
{
	return id == L_SYS_BENCH ? "Benchmark" : frog_systems[id].title;
}

void ui_systems(frog_canvas_t *c, const sysrow_t *rows, int nrows, int top, int sel)
{
	int i;

	frog_fill(c, 0, L_HEADER_H, FROG_SCREEN_W, FROG_SCREEN_H - L_HEADER_H, FROG_C_BG);
	for (i = top; i < nrows && i < top + L_SYS_ROWS; i++) {
		int y = L_SYS_Y0 + (i - top) * L_SYS_ROW_H, pad = (L_SYS_ROW_H - L_ICON) / 2;
		char num[16];

		if (i == sel)
			frog_fill(c, 0, y, FROG_SCREEN_W, L_SYS_ROW_H, FROG_C_SEL);
		icon_draw(c, 10, y + pad, rows[i].id);
		put_count(num, sizeof(num), rows[i].count);
		frog_text_fit(c, 44, y + pad, row_title(rows[i].id), FROG_C_TEXT, FONT12, 312 - 44 - 48);
		frog_text(c, 312 - frog_text_width(num, FONT8), y + pad + 4, num, FROG_C_DIM, FONT8);
	}
}

/* Marquee (docs/design.md §5.1): after the cursor has rested 0.5 s, a name wider
 * than text_w scrolls left at 30 px/s to its end, pauses 1 s, scrolls back
 * and pauses 1 s at the start, and so on.  Returns the offset in pixels,
 * or -1 when the name fits or the marquee has not started (drawn cut). */
int ui_marquee_px(const char *s, int text_w, uint64_t rest_us)
{
	int over = frog_text_width(s, FONT8) - text_w;
	uint64_t scroll_us, period, t;

	if (over <= 0 || rest_us < L_MARQUEE_DELAY_US)
		return -1;
	scroll_us = (uint64_t)over * 1000000u / L_MARQUEE_PX_PER_S;
	period = 2 * scroll_us + 2 * (uint64_t)L_MARQUEE_PAUSE_US;
	t = (rest_us - L_MARQUEE_DELAY_US) % period;
	if (t < scroll_us)
		return (int)(t * L_MARQUEE_PX_PER_S / 1000000u);
	t -= scroll_us;
	if (t < L_MARQUEE_PAUSE_US)
		return over;
	t -= L_MARQUEE_PAUSE_US;
	if (t < scroll_us)
		return over - (int)(t * L_MARQUEE_PX_PER_S / 1000000u);
	return 0;
}

/* The first u > t at which floor(u * speed / 1e6) steps, or end. */
static uint64_t marquee_step_after(uint64_t t, uint64_t end)
{
	uint64_t n = t * L_MARQUEE_PX_PER_S / 1000000u + 1;
	uint64_t u = (n * 1000000u + L_MARQUEE_PX_PER_S - 1) / L_MARQUEE_PX_PER_S;

	return u < end ? u : end;
}

/* ui_marquee_px() is piecewise constant: it can only change at a pixel
 * step of a scroll phase or at a phase boundary.  Walk those candidates in
 * order until the value differs (a phase boundary need not change it: the
 * end pause and the scroll back both start at `over`). */
uint64_t ui_marquee_next(const char *s, int text_w, uint64_t rest_us)
{
	int over = frog_text_width(s, FONT8) - text_w, px0, i;
	uint64_t scroll_us, period, t, cand;

	if (over <= 0)
		return UINT64_MAX;
	if (rest_us < L_MARQUEE_DELAY_US)
		return L_MARQUEE_DELAY_US;
	px0 = ui_marquee_px(s, text_w, rest_us);
	scroll_us = (uint64_t)over * 1000000u / L_MARQUEE_PX_PER_S;
	period = 2 * scroll_us + 2 * (uint64_t)L_MARQUEE_PAUSE_US;
	for (i = 0; i < 8; i++) {
		t = (rest_us - L_MARQUEE_DELAY_US) % period;
		if (t < scroll_us)
			cand = marquee_step_after(t, scroll_us);
		else if (t < scroll_us + L_MARQUEE_PAUSE_US)
			cand = scroll_us + L_MARQUEE_PAUSE_US;
		else if (t < 2 * scroll_us + L_MARQUEE_PAUSE_US)
			cand = scroll_us + L_MARQUEE_PAUSE_US +
			       marquee_step_after(t - scroll_us - L_MARQUEE_PAUSE_US, scroll_us);
		else
			cand = period;
		rest_us += cand - t; /* every candidate is > t */
		if (ui_marquee_px(s, text_w, rest_us) != px0)
			return rest_us;
	}
	return rest_us; /* not reached; an early wake is harmless */
}

static void draw_row(frog_canvas_t *c, const glist_t *l, int idx, int y, int selected, int text_w,
		     int width, int marquee_px)
{
	const char *name = game_disp(l, idx);

	frog_fill(c, 0, y, width, L_LIST_ROW_H, selected ? FROG_C_SEL : FROG_C_BG);
	if (selected && marquee_px >= 0)
		frog_text_scroll(c, L_LIST_TEXT_X, y + 1, name, FROG_C_TEXT, FONT8, text_w, marquee_px);
	else
		frog_text_fit(c, L_LIST_TEXT_X, y + 1, name, FROG_C_TEXT, FONT8, text_w);
}

void ui_list_rows(frog_canvas_t *c, const glist_t *l, int top, int sel, int text_w, int width,
		  int marquee_px)
{
	int i;

	frog_fill(c, 0, L_HEADER_H, width, L_FOOTER_Y - L_HEADER_H, FROG_C_BG);
	if (l->n == 0) {
		frog_text(c, L_LIST_TEXT_X, L_LIST_Y0 + 1, "No games", FROG_C_DIM, FONT8);
		return;
	}
	for (i = 0; i < L_LIST_ROWS && top + i < l->n; i++)
		draw_row(c, l, top + i, L_LIST_Y0 + i * L_LIST_ROW_H, top + i == sel, text_w, width,
			 marquee_px);
}

void ui_list_row(frog_canvas_t *c, const glist_t *l, int top, int sel, int text_w, int width,
		 int marquee_px)
{
	if (sel < top || sel >= top + L_LIST_ROWS || sel >= l->n)
		return;
	draw_row(c, l, sel, L_LIST_Y0 + (sel - top) * L_LIST_ROW_H, 1, text_w, width, marquee_px);
}

static int glyphs(const char *s, int len)
{
	int i, n = 0;

	for (i = 0; i < len; i++)
		if (((unsigned char)s[i] & 0xc0) != 0x80)
			n++;
	return n;
}

/* Byte length of the first max_glyphs glyphs of s[0..len). */
static int glyph_bytes(const char *s, int len, int max_glyphs)
{
	int i, n = 0;

	for (i = 0; i < len; i++) {
		if (((unsigned char)s[i] & 0xc0) != 0x80) {
			if (n == max_glyphs)
				return i;
			n++;
		}
	}
	return len;
}

static int break_after(char ch)
{
	return ch == '-' || ch == '_' || ch == '/' || ch == '.' || ch == ':' || ch == ',';
}

/* Greedy wrap of s into lines of at most max_glyphs glyphs, breaking at
 * word boundaries: at the last space that fits (the space is dropped),
 * else after the last '-', '_', '/', '.', ':' or ',' that fits (it stays at
 * the end of the line); only a word with neither, longer than a whole
 * line, is cut.  Returns the number of lines (at most max_lines; the last
 * line then holds the rest, possibly too long). */
int ui_wrap(const char *s, int max_glyphs, int max_lines, int starts[], int lens[])
{
	int pos = 0, len = (int)strlen(s), nl = 0;

	while (pos < len && nl < max_lines) {
		int line_end, best = -1, i, cut;

		while (pos < len && s[pos] == ' ')
			pos++;
		if (pos >= len)
			break;
		cut = glyph_bytes(s + pos, len - pos, max_glyphs);
		line_end = pos + cut;
		if (line_end >= len || nl == max_lines - 1) {
			starts[nl] = pos;
			lens[nl] = len - pos;
			while (lens[nl] && s[pos + lens[nl] - 1] == ' ')
				lens[nl]--;
			nl++;
			break;
		}
		/* the last space at or before the cut (a space right after the
		 * cut also ends the line cleanly) */
		for (i = line_end; i > pos; i--)
			if (s[i] == ' ') {
				best = i;
				break;
			}
		if (best > pos) {
			starts[nl] = pos;
			lens[nl] = best - pos;
			while (lens[nl] && s[pos + lens[nl] - 1] == ' ')
				lens[nl]--;
			pos = best + 1;
			nl++;
			continue;
		}
		/* no space: after a punctuation mark inside the line */
		for (i = line_end - 1; i > pos; i--)
			if (break_after(s[i]))
				break;
		if (i > pos)
			cut = i + 1 - pos;
		starts[nl] = pos;
		lens[nl] = cut;
		pos += cut;
		nl++;
	}
	return nl;
}

void ui_art(frog_canvas_t *c, const uint16_t *img, const char *name, int placeholder, int sys)
{
	enum { PAD = 6, LINE = 18, MAXL = (L_ART_H - 2 * PAD) / LINE };
	int starts[MAXL], lens[MAXL], nl, i, y0, maxg = (L_ART_W - 2 * PAD) / G8;

	if (img) {
		frog_blit(c, L_ART_X, L_ART_Y, img, L_ART_W, L_ART_H, L_ART_W);
		return;
	}
	frog_fill(c, L_ART_X, L_ART_Y, L_ART_W, L_ART_H, FROG_C_PANEL);
	frog_rect(c, L_ART_X, L_ART_Y, L_ART_W, L_ART_H, FROG_C_DIM);
	if (placeholder) {
		/* art not known yet: no text that the art would replace */
		icon_draw(c, L_ART_X + (L_ART_W - L_ICON) / 2, L_ART_Y + (L_ART_H - L_ICON) / 2, sys);
		return;
	}
	nl = ui_wrap(name, maxg, MAXL, starts, lens);
	y0 = L_ART_Y + (L_ART_H - (nl * LINE - 2)) / 2;
	for (i = 0; i < nl; i++) {
		char line[FROG_PATH_MAX];
		int len = lens[i] < (int)sizeof(line) - 1 ? lens[i] : (int)sizeof(line) - 1;
		int w, x;

		memcpy(line, name + starts[i], (size_t)len);
		line[len] = 0;
		w = glyphs(line, len) * G8;
		if (w > maxg * G8)
			w = maxg * G8;
		x = L_ART_X + (L_ART_W - w) / 2;
		frog_text_fit(c, x, y0 + i * LINE, line, FROG_C_TEXT, FONT8, maxg * G8);
	}
}

void ui_message(frog_canvas_t *c, int y0, const char *const *lines, const int *fonts,
		const uint16_t *colors, int n)
{
	int i, h = 0, y;

	frog_fill(c, 0, y0, FROG_SCREEN_W, FROG_SCREEN_H - y0, FROG_C_BG);
	for (i = 0; i < n; i++)
		h += (fonts[i] == FONT12 ? 24 : 16) + 6;
	y = y0 + (FROG_SCREEN_H - y0 - h) / 2;
	for (i = 0; i < n; i++) {
		int w = frog_text_width(lines[i], fonts[i]);

		if (lines[i][0])
			frog_text_fit(c, (FROG_SCREEN_W - (w < 312 ? w : 312)) / 2, y, lines[i], colors[i],
				      fonts[i], 312);
		y += (fonts[i] == FONT12 ? 24 : 16) + 6;
	}
}

void ui_loading(frog_canvas_t *c, const char *title, const char *name)
{
	enum { PW = 240, PH = 72, PX = (FROG_SCREEN_W - PW) / 2, PY = (FROG_SCREEN_H - PH) / 2 };
	int tw = frog_text_width(title, FONT12), nw = frog_text_width(name, FONT8);

	frog_dim(c, 0, 0, FROG_SCREEN_W, FROG_SCREEN_H);
	frog_fill(c, PX, PY, PW, PH, FROG_C_PANEL);
	frog_rect(c, PX, PY, PW, PH, FROG_C_DIM);
	frog_text(c, PX + (PW - tw) / 2, PY + 10, title, FROG_C_TEXT, FONT12);
	if (nw > PW - 16)
		nw = PW - 16;
	frog_text_fit(c, PX + (PW - nw) / 2, PY + 44, name, FROG_C_DIM, FONT8, PW - 16);
}

/* The toast sits above the footer (y 186..213); when that would cover the
 * selected list row (avoid_y0..avoid_y1), it moves to the top of the list
 * area (y 30..57) so the game the status is about stays visible. */
void ui_toast(frog_canvas_t *c, const char *text, int avoid_y0, int avoid_y1)
{
	int tw = frog_text_width(text, FONT8), w, x;
	const int h = 28;
	int y = L_FOOTER_Y - 6 - h;

	if (avoid_y1 > y && avoid_y0 < y + h)
		y = L_HEADER_H + 10;

	if (tw > FROG_SCREEN_W - 40)
		tw = FROG_SCREEN_W - 40;
	w = tw + 24;
	x = (FROG_SCREEN_W - w) / 2;
	frog_fill(c, x, y, w, h, FROG_C_PANEL);
	frog_rect(c, x, y, w, h, FROG_C_WARN);
	frog_text_fit(c, x + 12, y + 6, text, FROG_C_TEXT, FONT8, tw);
}

/* A round 16x16 badge with the button letter. */
static void badge(frog_canvas_t *c, int x, int y, const char *letter)
{
	int dx, dy;

	for (dy = 0; dy < 16; dy++)
		for (dx = 0; dx < 16; dx++) {
			int ex = 2 * dx - 15, ey = 2 * dy - 15;

			if (ex * ex + ey * ey <= 16 * 16)
				frog_fill(c, x + dx, y + dy, 1, 1, FROG_C_DIM);
		}
	frog_text(c, x + 4, y, letter, FROG_C_HEADER, FONT8);
}

void ui_footer(frog_canvas_t *c, const char *const *hints, int n)
{
	int i, x = 8;

	frog_fill(c, 0, L_FOOTER_Y, FROG_SCREEN_W, L_FOOTER_H, FROG_C_HEADER);
	for (i = 0; i + 1 < n; i += 2) {
		badge(c, x, L_FOOTER_Y + 2, hints[i]);
		x += 20;
		x += frog_text(c, x, L_FOOTER_Y + 2, hints[i + 1], FROG_C_DIM, FONT8);
		x += 14;
	}
}
