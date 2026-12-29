/* SPDX-License-Identifier: MIT
 *
 * pausemenu.h: drawing and cursor logic of the pause menu (docs/design.md §6.5).
 *
 * Panel FROG_C_PANEL at x 6..313, y 44..196 (308x153) with a 1 px FROG_C_DIM
 * outline:
 *   - the title "Paused" in 8x16 at the panel's top left (14,49), the
 *     battery icon at its top right (286,52);
 *   - on the left three 32 px rows from y 72: Save State, Load State, Quit
 *     Game.  Each row has a 24x24 icon (original pixel art in pausemenu.c, in
 *     the style of the launcher's system icons: a floppy disk with an arrow
 *     into it, a floppy disk with an arrow out of it, a door with an exit
 *     arrow) at (FROG_PAUSE_ICON_X, row+4) and its label in 12x24 at
 *     (FROG_PAUSE_TEXT_X, row+4); the selected row sits on a FROG_C_SEL bar
 *     x 10..167;
 *   - on the right the chosen slot: "Slot 2" in 8x16 at y 49, centred over
 *     the picture, between two small triangles (Left/Right change it) while
 *     the cursor is on Save State or Load State; on Quit Game FROG_C_DIM and
 *     without them.  Slot 0 (benchmark jobs): nothing;
 *   - under it the preview: that slot's picture (128x96) in a 1 px FROG_C_DIM
 *     frame at (176,71), 130x98.  Without a picture the frame is filled
 *     FROG_C_BG and says so in 8x16 FROG_C_DIM: "No state yet", "No preview",
 *     or nothing while the state is still being looked at;
 *   - under that, at y 175, one line in 8x16 centred under the frame: the
 *     status of what was just done ("Saving...", "State saved", "Could not
 *     save", ...) in FROG_C_TEXT, or else what the chosen row does with that
 *     state, in FROG_C_DIM: "Will be replaced" (Save), "Will be loaded"
 *     (Load), "Saved state" (Quit); "Empty slot" on Save and Load without a
 *     state;
 *   - under the rows the hint "A Confirm  B Back" at y 175, drawn like the
 *     launcher's footer hints ("A Play  B Back"): per button a 16x16 round
 *     FROG_C_DIM badge with the letter cut out in FROG_C_PANEL (8x16 at badge
 *     x+4), 4 px, the label in 8x16 FROG_C_DIM, 14 px to the next button.
 *     16+4+56 + 14 + 16+4+32 = 142 px, centred under the rows: x 18..159
 *     (A badge 18..33, "Confirm" 38..93, B badge 108..123, "Back" 128..159).
 *     B resumes the game; Start+Select also does, unlisted.
 * A row that cannot be chosen (Load State without a valid state in any slot,
 * Save State at CUTOFF battery) is drawn with a greyed icon and FROG_C_DISABLED
 * text and is skipped by the cursor.  Quit Game can always be chosen.
 * Nothing moves from one state of the menu to another.  Pure drawing on a
 * 320x240 canvas.
 */
#ifndef FROG_PAUSEMENU_H
#define FROG_PAUSEMENU_H

#include "frog_batt.h"
#include "frog_draw.h"
#include "frog_pad.h"
#include "statepic.h"

#define FROG_PAUSE_X 6
#define FROG_PAUSE_Y 44
#define FROG_PAUSE_W 308
#define FROG_PAUSE_H 153
#define FROG_PAUSE_ROW_Y 72
#define FROG_PAUSE_ROW_H 32
/* The left part: the bar of the selected row; the icon, 6 px, the widest
 * label ("Save State", "Load State": 120 px) sit in it. */
#define FROG_PAUSE_LIST_X 10
#define FROG_PAUSE_LIST_W 158
#define FROG_PAUSE_ICON 24
#define FROG_PAUSE_ICON_X 14
#define FROG_PAUSE_TEXT_X (FROG_PAUSE_ICON_X + FROG_PAUSE_ICON + 6)
/* The picture itself; its frame is 1 px outside. */
#define FROG_PAUSE_PIC_X 177
#define FROG_PAUSE_PIC_Y 72
#define FROG_PAUSE_PIC_W 128
#define FROG_PAUSE_PIC_H 96
#define FROG_PAUSE_HINT_Y 175
#define FROG_PAUSE_HINT "A Confirm  B Back"
#define FROG_PAUSE_BADGE 16
#define FROG_PAUSE_BADGE_GAP 4
#define FROG_PAUSE_HINT_GAP 14
#define FROG_PAUSE_HINT_W 142
#define FROG_PAUSE_HINT_X (FROG_PAUSE_LIST_X + (FROG_PAUSE_LIST_W - FROG_PAUSE_HINT_W) / 2)

/* The slot's line over the picture: "Slot 2", 48 px, a triangle on each side. */
#define FROG_PAUSE_SLOTS FROG_SLOTS
#define FROG_PAUSE_SLOT_Y 49
#define FROG_PAUSE_SLOT_X (FROG_PAUSE_PIC_X + (FROG_PAUSE_PIC_W - 48) / 2)
#define FROG_PAUSE_ARROW_W 5
#define FROG_PAUSE_ARROW_H 9
#define FROG_PAUSE_ARROW_GAP 8

/* What the preview shows. */
enum {
	FROG_PREVIEW_EMPTY = 0, /* there is no state */
	FROG_PREVIEW_UNKNOWN,   /* not known yet whether there is one */
	FROG_PREVIEW_WAIT,      /* there is one; it is still being looked at */
	FROG_PREVIEW_NONE,      /* it has no picture */
	FROG_PREVIEW_PICTURE,
};
typedef struct {
	int what;           /* FROG_PREVIEW_* */
	const uint16_t *px; /* FROG_PREVIEW_PICTURE: 128x96 RGB565 */
} frog_preview_t;

enum { FROG_PAUSE_SAVE = 0, FROG_PAUSE_LOAD, FROG_PAUSE_QUIT, FROG_PAUSE_ROWS };

/* Bit mask of the rows that can be chosen. */
#define FROG_PAUSE_BIT(r) (1u << (r))
#define FROG_PAUSE_ALL (FROG_PAUSE_BIT(FROG_PAUSE_SAVE) | FROG_PAUSE_BIT(FROG_PAUSE_LOAD) | \
			FROG_PAUSE_BIT(FROG_PAUSE_QUIT))

/* enabled: FROG_PAUSE_BIT mask (Quit Game is always treated as enabled).
 * slot: 1 to FROG_PAUSE_SLOTS, or 0 for none.  status: NULL or "" for none. */
void frog_pause_draw(frog_canvas_t *c, const frog_batt_t *b, int sel, unsigned enabled,
		     int slot, const char *status, const frog_preview_t *preview);
/* Move the cursor by dir (+1 down, -1 up), wrapping and skipping rows that
 * are not enabled. */
int frog_pause_move(int sel, int dir, unsigned enabled);
/* The cursor for sel under a (new) mask: sel itself when it is enabled,
 * else the next enabled row below it, wrapping.  The menu opens on
 * frog_pause_settle(FROG_PAUSE_SAVE, enabled). */
int frog_pause_settle(int sel, unsigned enabled);
/* The slot beside slot, dir +1 right, -1 left, wrapping; the same one on a row
 * without slots (Quit Game). */
int frog_pause_slot(int slot, int dir, int sel);

/* ---- buttons while the menu opens (docs/design.md §6.5) ----
 *
 * The menu takes a while to open: the screen's mode is left (about 0.4 s in
 * one piece), then the battery save and the log's lines are written.  A press
 * in that time must not get lost: of a quick "Down, A" for Load State the A
 * alone would save over the state.  So the player looks at the pad between
 * all these steps, and the menu's loop acts on the presses in their order.
 * Where it cannot look for so long that a whole press may have gone by, an A
 * on Save State does not replace a state for a moment.  Quick presses right
 * after it belong to the same sequence and carry the doubt on: of "Down,
 * Down, Up, A" without the first Down the A would save.
 *   - Until the menu is on the screen A and B are the game's: nobody has seen
 *     what they would do.
 *   - Until the loop runs Start and Select are the end of the chord. */
#define FROG_PAUSEPAD_BLIND_US 60000u  /* longer without a look: may be lost */
#define FROG_PAUSEPAD_DOUBT_US 400000u /* the time after that */
/* An arrow pressed this soon after it carries the doubt on.  Whoever waits
 * for the menu and then presses is later. */
#define FROG_PAUSEPAD_BURST_US 250000u
enum { FROG_PAUSEPAD_OPENING = 0, FROG_PAUSEPAD_SHOWN, FROG_PAUSEPAD_LOOP };
typedef struct {
	int stage;              /* FROG_PAUSEPAD_*, set by the player */
	frog_repeat_t repeat;
	uint32_t held;
	uint32_t press[16];     /* presses (frog_repeat_step) not acted on yet */
	unsigned n;
	uint64_t last_us;       /* the last look */
	uint32_t longest_us;    /* the longest time between two, since it was last set to 0 */
	uint64_t blind_us;      /* the end of the last stretch without one, or an
				 * arrow in quick succession to it, 0: none */
} frog_pausepad_t;
/* The menu opens; held: the buttons that are down (they report nothing until
 * let go once). */
void frog_pausepad_open(frog_pausepad_t *p, uint32_t held, uint64_t now_us);
/* A look at the pad. */
void frog_pausepad_look(frog_pausepad_t *p, uint32_t held, uint64_t now_us);
/* The next presses to act on, those of one look; 0: none. */
uint32_t frog_pausepad_next(frog_pausepad_t *p);
/* Forget the presses not acted on (the menu was busy), all but those with a
 * button of keep; if there were any, what follows is in doubt too. */
void frog_pausepad_drop(frog_pausepad_t *p, uint32_t keep);
/* 1 when a press may have been lost just before. */
int frog_pausepad_doubt(const frog_pausepad_t *p, uint64_t now_us);

#endif
