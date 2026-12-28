/* SPDX-License-Identifier: MIT
 *
 * pausemenu_test.c: host unit tests of the pause menu's cursor rules
 * (pausemenu.c): every enabled-row mask, every start row, both
 * directions, against a model written out here; plus the drawing of a
 * disabled row (no FROG_C_SEL bar even when the cursor would be on it), of
 * the hint line "A Confirm  B Back" (launcher footer style: round FROG_C_DIM
 * badges with the letter cut out, FROG_C_DIM labels, centred under the rows)
 * and of the slot and the preview (number, triangles, picture, texts, captions,
 * statuses; nothing else moves); the slot's way round; and the
 * buttons while the menu opens (frog_pausepad_*).
 */
#include "pausemenu.h"

#include <stdio.h>
#include <string.h>

static int fails, checks;

#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); \
	printf("\n"); } } while (0)

static int on(int row, unsigned m)
{
	return row == FROG_PAUSE_QUIT || (m >> row) & 1u;
}

/* Model: step dir until an enabled row; Quit is always enabled. */
static int model_move(int sel, int dir, unsigned m)
{
	int i;

	for (i = 1; i <= 3; i++) {
		int r = ((sel + dir * i) % 3 + 3) % 3;

		if (on(r, m))
			return r;
	}
	return FROG_PAUSE_QUIT;
}

static uint16_t px[320 * 240];
static const frog_preview_t no_state = { FROG_PREVIEW_EMPTY, NULL };

/* s centred at x 177..304, y..y+15, in color on bg, and nothing else there:
 * the pixels that differ from frog_text's (s "": the box is empty). */
static int text_off(int y, const char *s, uint16_t color, uint16_t bg)
{
	static uint16_t ref[16 * 160];
	frog_canvas_t r = { ref, 160, 16, 160 };
	const int w = frog_text_width(s, FROG_FONT_8x16), x0 = 177 + (128 - w) / 2;
	int x, j, off = 0;

	memset(ref, 0, sizeof(ref));
	if (*s)
		frog_text(&r, x0 - 177, 0, s, 1, FROG_FONT_8x16);
	for (j = 0; j < 16; j++)
		for (x = 0; x < 128; x++)
			off += px[(y + j) * 320 + 177 + x] != (ref[j * 160 + x] ? color : bg);
	return off;
}

/* The line over the picture, x 177..285, y 49..64: "Slot n" in 8x16 at x 217,
 * and while it can be changed a triangle 5 wide, 9 high on each side, 8 px off
 * the text; the pixels that are wrong. */
static int slot_off(int slot, int sel)
{
	static uint16_t ref[16 * 160];
	frog_canvas_t r = { ref, 160, 16, 160 };
	const char s[7] = { 'S', 'l', 'o', 't', ' ', (char)('0' + slot), 0 };
	int x, y, off = 0;

	memset(ref, 0, sizeof(ref));
	if (slot)
		frog_text(&r, 40, 0, s, 1, FROG_FONT_8x16);
	for (y = 0; y < 16; y++)
		for (x = 0; x < 109; x++) {
			uint16_t want = ref[y * 160 + x] ? sel == 2 ? FROG_C_DIM : FROG_C_TEXT : FROG_C_PANEL;
			const int far = y < 7 ? 7 - y : y - 7;

			if (slot && sel != 2 && ((x >= 27 && x < 32 && far <= x - 27) ||
						 (x >= 96 && x < 101 && far <= 100 - x)))
				want = FROG_C_TEXT;
			off += px[(49 + y) * 320 + 177 + x] != want;
		}
	return off;
}

static void preview_tests(void)
{
	static const char *const caption[3] = { "Will be replaced", "Will be loaded", "Saved state" };
	static const char *const text[4] = { "No state yet", "", "", "No preview" };
	static const char *const status[] = { NULL, "Saving...", "State saved", "Could not save", "Could not load",
					      "Battery too low" };
	static uint16_t pic[128 * 96], first[3][320 * 240];
	frog_canvas_t c = { px, 320, 240, 320 };
	frog_preview_t p = { FROG_PREVIEW_PICTURE, pic };
	frog_batt_t b;
	int what, sel, st, slot, x, y, i;

	memset(&b, 0, sizeof(b));
	for (i = 0; i < 128 * 96; i++)
		pic[i] = (uint16_t)(i * 40503u + 7u);
	for (what = 0; what < 5; what++)
		for (sel = 0; sel < 3; sel++)
			for (slot = 0; slot <= 4; slot++)
				for (st = 0; st < 6; st++) {
					const char *want = what > FROG_PREVIEW_UNKNOWN ? caption[sel] :
						what == FROG_PREVIEW_EMPTY && slot && sel != 2 ? "Empty slot" : "";
					int off = 0;

					p.what = what;
					memset(px, 0x55, sizeof(px));
					frog_pause_draw(&c, &b, sel, FROG_PAUSE_ALL, slot, status[st], &p);
					for (y = 0; y < 98; y++)
						for (x = 0; x < 130; x++) {
							uint16_t q = px[(71 + y) * 320 + 176 + x];

							if (!x || !y || x == 129 || y == 97)
								off += q != FROG_C_DIM;
							else if (what == FROG_PREVIEW_PICTURE)
								off += q != pic[(y - 1) * 128 + x - 1];
							else if (y - 1 < 40 || y - 1 >= 56)
								off += q != FROG_C_BG;
						}
					if (what != FROG_PREVIEW_PICTURE)
						off += text_off(72 + 40, text[what], FROG_C_DIM, FROG_C_BG);
					CHECK(off == 0, "preview %d, row %d, status %d: frame and content (%d px off)", what,
					      sel, st, off);
					off = text_off(175, st ? status[st] : want, st ? FROG_C_TEXT : FROG_C_DIM, FROG_C_PANEL);
					CHECK(off == 0, "preview %d, row %d, slot %d, status %d: the line under it (%d px off)",
					      what, sel, slot, st, off);
					off = slot_off(slot, sel);
					CHECK(off == 0, "row %d: \"Slot %d\" over it (%d px off)", sel, slot, off);
					/* the left part and the title depend on the row alone */
					if (!what && !slot && !st)
						memcpy(first[sel], px, sizeof(px));
					for (off = 0, y = 0; y < 240; y++)
						for (x = 0; x < 176; x++)
							off += px[y * 320 + x] != first[sel][y * 320 + x];
					CHECK(off == 0, "preview %d, slot %d, status %d: the left part stays (%d px off)", what,
					      slot, st, off);
				}
	for (i = 1; i < 6; i++)
		CHECK(frog_text_width(status[i], FROG_FONT_8x16) <= 128, "status %d fits the picture", i);
	/* four slots, both ways round, and none on Quit Game */
	for (slot = 1; slot <= 4; slot++)
		for (sel = 0; sel < 3; sel++) {
			CHECK(frog_pause_slot(slot, 1, sel) == (sel == 2 ? slot : slot == 4 ? 1 : slot + 1),
			      "slot right of %d, row %d", slot, sel);
			CHECK(frog_pause_slot(slot, -1, sel) == (sel == 2 ? slot : slot == 1 ? 4 : slot - 1),
			      "slot left of %d, row %d", slot, sel);
		}
	/* the frame is inside the panel, clear of the rows' bar and the outline */
	CHECK(FROG_PAUSE_PIC_X - 1 > FROG_PAUSE_LIST_X + FROG_PAUSE_LIST_W &&
	      FROG_PAUSE_PIC_X + FROG_PAUSE_PIC_W + 1 < FROG_PAUSE_X + FROG_PAUSE_W - 1 &&
	      FROG_PAUSE_PIC_Y + FROG_PAUSE_PIC_H + 1 <= FROG_PAUSE_HINT_Y &&
	      FROG_PAUSE_HINT_Y + 16 < FROG_PAUSE_Y + FROG_PAUSE_H - 1, "the preview fits");
	for (i = 0; i < 3; i++)
		CHECK(frog_text_width(caption[i], FROG_FONT_8x16) <= 128, "caption %d fits the picture", i);
}

/* ---- buttons while the menu opens ---- */

#define CHORD (FROG_BTN_START | FROG_BTN_SELECT)

/* Looks every `step` ms from *t on while `held` is down for `ms`. */
static void pad(frog_pausepad_t *p, uint64_t *t, uint32_t held, unsigned ms, unsigned step)
{
	unsigned i;

	for (i = 0; i < ms; i += step) {
		*t += step * 1000u;
		frog_pausepad_look(p, held, *t);
	}
}

static void pausepad_tests(void)
{
	frog_pausepad_t p;
	uint64_t t = 5000000u;
	unsigned i, k;

	/* Down, A while the menu writes its lines: both arrive, in order */
	frog_pausepad_open(&p, CHORD, t);
	pad(&p, &t, CHORD, 60, 20);
	p.stage = FROG_PAUSEPAD_SHOWN;
	pad(&p, &t, 0, 40, 20);
	pad(&p, &t, FROG_BTN_DOWN, 80, 40);
	pad(&p, &t, 0, 80, 40);
	pad(&p, &t, FROG_BTN_A, 80, 40);
	pad(&p, &t, 0, 40, 40);
	p.stage = FROG_PAUSEPAD_LOOP;
	CHECK(!frog_pausepad_doubt(&p, t), "a look every 40 ms: no doubt");
	CHECK(frog_pausepad_next(&p) == FROG_BTN_DOWN && frog_pausepad_next(&p) == FROG_BTN_A &&
	      !frog_pausepad_next(&p), "Down, A in the opening arrive in order, once");

	/* before it is on the screen: the cursor moves, A and B do nothing */
	frog_pausepad_open(&p, CHORD | FROG_BTN_RIGHT, t);
	pad(&p, &t, FROG_BTN_RIGHT, 20, 20);
	CHECK(!frog_pausepad_next(&p), "a button held since the game reports nothing");
	pad(&p, &t, FROG_BTN_DOWN, 40, 20);
	pad(&p, &t, FROG_BTN_A, 40, 20);
	pad(&p, &t, FROG_BTN_B, 40, 20);
	p.stage = FROG_PAUSEPAD_SHOWN;
	pad(&p, &t, FROG_BTN_B, 40, 20);
	CHECK(frog_pausepad_next(&p) == FROG_BTN_DOWN && !frog_pausepad_next(&p),
	      "before the menu is seen: Down counts, A and B do not, nor when still held");

	/* the chord let go unsteadily does not close the menu; later it does */
	frog_pausepad_open(&p, CHORD, t);
	p.stage = FROG_PAUSEPAD_SHOWN;
	pad(&p, &t, FROG_BTN_START, 20, 20);
	pad(&p, &t, CHORD, 40, 20);
	p.stage = FROG_PAUSEPAD_LOOP;
	pad(&p, &t, CHORD, 40, 20);
	CHECK(!frog_pausepad_next(&p), "Select bouncing in the opening is no press");
	pad(&p, &t, 0, 40, 20);
	pad(&p, &t, CHORD, 40, 20);
	CHECK(frog_pausepad_next(&p) == CHORD && p.held == CHORD, "Start+Select in the loop is one");

	/* doubt: only after a stretch without a look, and for its time */
	for (k = 0; k < 2; k++) {
		frog_pausepad_open(&p, 0, t);
		p.stage = FROG_PAUSEPAD_LOOP;
		t += FROG_PAUSEPAD_BLIND_US + k;
		frog_pausepad_look(&p, 0, t);
		CHECK(frog_pausepad_doubt(&p, t) == (int)k, "%u us without a look: doubt %u",
		      FROG_PAUSEPAD_BLIND_US + k, k);
	}
	t += FROG_PAUSEPAD_DOUBT_US - 1;
	CHECK(frog_pausepad_doubt(&p, t), "still in doubt just before the end");
	CHECK(!frog_pausepad_doubt(&p, t + 1), "and not after it");

	/* Down, Down, Up, A, the first Down lost: the doubt lasts to the A */
	frog_pausepad_open(&p, 0, t);
	p.stage = FROG_PAUSEPAD_LOOP;
	t += 400000u;
	frog_pausepad_look(&p, 0, t);
	pad(&p, &t, 0, 80, 20);
	pad(&p, &t, FROG_BTN_DOWN, 100, 20);
	pad(&p, &t, 0, 100, 20);
	pad(&p, &t, FROG_BTN_UP, 100, 20);
	pad(&p, &t, 0, 100, 20);
	pad(&p, &t, FROG_BTN_A, 20, 20);
	CHECK(frog_pausepad_doubt(&p, t), "arrows in quick succession carry the doubt on");
	/* an arrow held or repeating does not, nor one that comes later */
	for (k = 0; k < 2; k++) {
		frog_pausepad_open(&p, 0, t);
		p.stage = FROG_PAUSEPAD_LOOP;
		t += 400000u;
		frog_pausepad_look(&p, 0, t);
		pad(&p, &t, 0, k ? 260 : 20, 20);
		pad(&p, &t, FROG_BTN_RIGHT, k ? 80 : 500, 20);
		pad(&p, &t, 0, 80, 20);
		CHECK(!frog_pausepad_doubt(&p, t), "%s: no more doubt", k ? "an arrow after a look at the menu" :
		      "a held arrow");
	}

	/* a press while the menu was busy: gone, and what follows is in doubt */
	frog_pausepad_open(&p, 0, t);
	p.stage = FROG_PAUSEPAD_LOOP;
	pad(&p, &t, 0, 40, 20);
	frog_pausepad_drop(&p, 0);
	CHECK(!frog_pausepad_doubt(&p, t), "a save without a press: no doubt");
	pad(&p, &t, FROG_BTN_DOWN, 40, 20);
	frog_pausepad_drop(&p, 0);
	CHECK(!frog_pausepad_next(&p) && frog_pausepad_doubt(&p, t), "a press during a save");

	/* ... but for the buttons that are kept */
	frog_pausepad_open(&p, 0, t);
	p.stage = FROG_PAUSEPAD_LOOP;
	pad(&p, &t, FROG_BTN_B, 40, 20);
	frog_pausepad_drop(&p, FROG_BTN_B | CHORD);
	CHECK(!frog_pausepad_doubt(&p, t), "only B: nothing is lost");
	pad(&p, &t, 0, 20, 20);
	pad(&p, &t, FROG_BTN_A, 40, 20);
	pad(&p, &t, 0, 20, 20);
	pad(&p, &t, CHORD, 40, 20);
	frog_pausepad_drop(&p, FROG_BTN_B | CHORD);
	CHECK(frog_pausepad_next(&p) == FROG_BTN_B && frog_pausepad_next(&p) == CHORD && !frog_pausepad_next(&p) &&
	      frog_pausepad_doubt(&p, t), "B and the chord stay, in order; A does not");

	/* more presses than there is room for: the first ones stay, then doubt */
	frog_pausepad_open(&p, 0, t);
	p.stage = FROG_PAUSEPAD_LOOP;
	for (i = 0; i < 20; i++) {
		pad(&p, &t, i & 1 ? FROG_BTN_UP : FROG_BTN_DOWN, 20, 20);
		CHECK(frog_pausepad_doubt(&p, t) == (i >= 16), "press %u: doubt only when it is lost", i);
		pad(&p, &t, 0, 20, 20);
	}
	for (i = 0; i < 16; i++)
		CHECK(frog_pausepad_next(&p) == (i & 1 ? FROG_BTN_UP : FROG_BTN_DOWN), "press %u kept", i);
	CHECK(!frog_pausepad_next(&p), "16 presses kept");
}

int main(void)
{
	unsigned m;
	int sel, dir;

	for (m = 0; m < 8; m++) {
		for (sel = 0; sel < 3; sel++)
			for (dir = -1; dir <= 1; dir += 2) {
				int got = frog_pause_move(sel, dir, m), want = model_move(sel, dir, m);

				CHECK(got == want, "move(sel=%d, dir=%d, mask=%u) = %d, want %d", sel,
				      dir, m, got, want);
				CHECK(on(got, m), "move lands on an enabled row (mask %u)", m);
			}
		for (sel = 0; sel < 3; sel++) {
			int got = frog_pause_settle(sel, m);
			int want = on(sel, m) ? sel : model_move(sel, 1, m);

			CHECK(got == want, "settle(sel=%d, mask=%u) = %d, want %d", sel, m, got, want);
		}
	}
	/* The menu opens on Save; at CUTOFF (no Save) on Load if a state
	 * exists, else on Quit. */
	CHECK(frog_pause_settle(FROG_PAUSE_SAVE, FROG_PAUSE_ALL) == FROG_PAUSE_SAVE, "open: Save");
	CHECK(frog_pause_settle(FROG_PAUSE_SAVE, FROG_PAUSE_BIT(FROG_PAUSE_LOAD)) == FROG_PAUSE_LOAD,
	      "open at CUTOFF with a state: Load");
	CHECK(frog_pause_settle(FROG_PAUSE_SAVE, 0) == FROG_PAUSE_QUIT, "open at CUTOFF: Quit");
	/* A disabled Save row is never drawn selected. */
	{
		frog_canvas_t c = { px, 320, 240, 320 };
		frog_batt_t b;
		int x, y, sel_px = 0;

		memset(&b, 0, sizeof(b));
		frog_pause_draw(&c, &b, FROG_PAUSE_SAVE, FROG_PAUSE_BIT(FROG_PAUSE_QUIT), 1, NULL, &no_state);
		for (y = FROG_PAUSE_ROW_Y; y < FROG_PAUSE_ROW_Y + FROG_PAUSE_ROW_H; y++)
			for (x = FROG_PAUSE_X; x < FROG_PAUSE_X + FROG_PAUSE_W; x++)
				sel_px += px[y * 320 + x] == FROG_C_SEL;
		CHECK(sel_px == 0, "disabled Save row drawn without the FROG_C_SEL bar (%d px)", sel_px);
	}
	/* The hint line, y 175..190: two 16x16 round badges at x 18 and 108
	 * (launcher footer: badge, 4 px, label, 14 px), "Confirm" from x 38,
	 * "Back" from x 128; only FROG_C_DIM on FROG_C_PANEL (no FROG_C_TEXT:
	 * the old "A to confirm, Start+Select back" had its button names
	 * bright); centred under the rows, x 10..167. */
	{
		frog_canvas_t c = { px, 320, 240, 320 };
		frog_batt_t b;
		const int y0 = FROG_PAUSE_HINT_Y, x0 = 18, x1 = 159, bx[2] = { 18, 108 };
		int x, y, i, other = 0, dim = 0, outside = 0, same = 1;

		memset(&b, 0, sizeof(b));
		memset(px, 0, sizeof(px));
		frog_pause_draw(&c, &b, FROG_PAUSE_SAVE, FROG_PAUSE_ALL, 0, NULL, &no_state);
		CHECK(FROG_PAUSE_HINT_X == x0 && FROG_PAUSE_HINT_W == 142,
		      "hint x %d w %d, want 18 / 142", FROG_PAUSE_HINT_X, FROG_PAUSE_HINT_W);
		CHECK(frog_text_width("Confirm", FROG_FONT_8x16) + frog_text_width("Back", FROG_FONT_8x16) +
		      2 * (FROG_PAUSE_BADGE + FROG_PAUSE_BADGE_GAP) + FROG_PAUSE_HINT_GAP ==
		      FROG_PAUSE_HINT_W, "FROG_PAUSE_HINT_W matches the drawn parts");
		CHECK(!strcmp(FROG_PAUSE_HINT, "A Confirm  B Back"), "FROG_PAUSE_HINT is \"%s\"",
		      FROG_PAUSE_HINT);
		for (y = y0; y < y0 + 16; y++)
			for (x = FROG_PAUSE_X + 1; x < FROG_PAUSE_X + FROG_PAUSE_W - 1; x++) {
				uint16_t p = px[y * 320 + x];

				if (p == FROG_C_DIM)
					dim++;
				else if (p != FROG_C_PANEL)
					other++;
				if (p != FROG_C_PANEL && (x < x0 || x > x1))
					outside++;
			}
		CHECK(dim > 300 && other == 0, "hint only FROG_C_DIM on FROG_C_PANEL (%d dim, %d other)",
		      dim, other);
		CHECK(outside == 0, "hint inside x %d..%d, no caption without a state (%d px outside)", x0, x1,
		      outside);
		CHECK(y0 == 175 && x0 - FROG_PAUSE_LIST_X == FROG_PAUSE_LIST_X + FROG_PAUSE_LIST_W - 1 - x1,
		      "hint centred under the rows");
		for (i = 0; i < 2; i++) {
			int x = bx[i];
			int ring = px[(y0 + 7) * 320 + x] == FROG_C_DIM &&
				   px[(y0 + 8) * 320 + x + 15] == FROG_C_DIM &&
				   px[y0 * 320 + x + 7] == FROG_C_DIM &&
				   px[(y0 + 15) * 320 + x + 8] == FROG_C_DIM;
			int corners = px[y0 * 320 + x] == FROG_C_PANEL &&
				      px[y0 * 320 + x + 15] == FROG_C_PANEL &&
				      px[(y0 + 15) * 320 + x] == FROG_C_PANEL &&
				      px[(y0 + 15) * 320 + x + 15] == FROG_C_PANEL;
			int cut = 0;

			for (y = y0 + 2; y < y0 + 14; y++)
				for (x = bx[i] + 4; x < bx[i] + 12; x++)
					cut += px[y * 320 + x] == FROG_C_PANEL;
			CHECK(ring && corners && cut >= 10,
			      "badge %c at x %d: round FROG_C_DIM disc, letter cut out (%d px)",
			      "AB"[i], bx[i], cut);
			CHECK(px[(y0 + 8) * 320 + bx[i] + 16] == FROG_C_PANEL &&
			      px[(y0 + 8) * 320 + bx[i] + 19] == FROG_C_PANEL,
			      "4 px gap after badge %c", "AB"[i]);
		}
		for (y = y0; y < y0 + 16; y++)
			for (x = 0; x < 16; x++)
				same &= px[y * 320 + 18 + x] == px[y * 320 + 108 + x];
		CHECK(!same, "the two badges carry different letters");
		/* The text itself, independent of pausemenu.c's string table:
		 * badge "A" at x 18 and "B" at x 108 (the disc, the letter at
		 * x+4 cut out), the labels "Confirm" at x 38 and "Back" at
		 * x 128 in FROG_C_DIM, compared pixel for pixel with frog_text
		 * renderings on a scratch canvas. */
		{
			static uint16_t ref[16 * 64];
			frog_canvas_t r = { ref, 64, 16, 64 };
			static const struct {
				int x, badge;
				const char *s;
			} part[] = { { 18, 1, "A" }, { 38, 0, "Confirm" }, { 108, 1, "B" }, { 128, 0, "Back" } };
			unsigned k;

			for (k = 0; k < sizeof(part) / sizeof(part[0]); k++) {
				int w = part[k].badge ? 16 : frog_text_width(part[k].s, FROG_FONT_8x16), bad = 0;

				memset(ref, 0, sizeof(ref));
				frog_text(&r, part[k].badge ? 4 : 0, 0, part[k].s, 1, FROG_FONT_8x16);
				for (y = 0; y < 16; y++)
					for (x = 0; x < w; x++) {
						int g = ref[y * 64 + x] == 1, ex = 2 * x - 15, ey = 2 * y - 15;
						uint16_t want = part[k].badge ?
							(ex * ex + ey * ey <= 256 && !g ? FROG_C_DIM : FROG_C_PANEL) :
							(g ? FROG_C_DIM : FROG_C_PANEL);

						bad += px[(y0 + y) * 320 + part[k].x + x] != want;
					}
				CHECK(bad == 0, "hint %s \"%s\" at x %d matches frog_text (%d px differ)",
				      part[k].badge ? "badge" : "label", part[k].s, part[k].x, bad);
			}
		}
		for (y = y0; y < y0 + 16; y++)
			for (x = 94; x < 108; x++)
				CHECK(px[y * 320 + x] == FROG_C_PANEL, "gap x 94..107 between Confirm and B "
				      "(%d,%d)", x, y);
	}
	preview_tests();
	pausepad_tests();
	printf("pausemenu_test: %d checks, %d failed\n", checks, fails);
	return fails ? 1 : 0;
}
