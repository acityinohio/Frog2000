/* SPDX-License-Identifier: MIT
 *
 * chord.h: the Start+Select chord filter of the player (docs/design.md §6.4).
 *
 * Pure: no I/O, no clock.  The player feeds it the physical FROG_BTN_* mask
 * once per emulated frame (before retro_run) and gets back the mask the core
 * may see, plus a flag that asks it to open the pause menu.
 *
 * Rules, with "frame 0" the frame on which Start (or Select) goes down:
 *   1. the key is withheld on frames 0, 1 and 2 (the window);
 *   2./4. whenever Start and Select are both physically held, pause opens
 *      (this covers a partner that arrives inside the window, and a partner
 *      that arrives later while the first key is still held); both keys are
 *      then masked until each is released;
 *   3. if the window closes without a partner, the press is delivered late
 *      for its full duration: the core sees the physical signal delayed by
 *      3 frames (a key held on frames 0..k-1 is seen on frames 3..k+2);
 *      a key released inside the window (on frame 1 or 2) is delivered as a
 *      synthesised 2-frame press on its release frame and the next one;
 *   5. frog_chord_resume() masks every button still held when the pause
 *      menu closes, until that button is physically released.
 */
#ifndef FROG_CHORD_H
#define FROG_CHORD_H

#include <stdint.h>

#define FROG_CHORD_WINDOW 3u   /* withheld frames */
#define FROG_CHORD_SYNTH 2u    /* frames of a synthesised short press */

enum {
	FROG_CHORD_IDLE = 0,
	FROG_CHORD_HOLD,   /* inside the window: withheld */
	FROG_CHORD_DELAY,  /* delivering the physical signal 3 frames late */
	FROG_CHORD_SYNTH_PRESS, /* delivering a synthesised 2-frame press */
};

typedef struct {
	uint8_t mode;      /* FROG_CHORD_* */
	uint8_t age;       /* frames since the key went down (HOLD) */
	uint8_t left;      /* frames left (SYNTH_PRESS) */
	uint8_t hist;      /* physical state of the last 3 frames, bit0 = 1 frame ago */
} frog_chord_key_t;

typedef struct {
	frog_chord_key_t key[2]; /* 0 = Start, 1 = Select */
	uint32_t mask;           /* buttons read as released until let go */
} frog_chord_t;

void frog_chord_reset(frog_chord_t *c);
/* One emulated frame.  held = physical FROG_BTN_* mask.  Returns the
 * FROG_BTN_* mask the core may see; *open_pause is set to 1 when the pause
 * menu must open instead of running this frame (the core then sees nothing
 * of Start/Select). */
uint32_t frog_chord_step(frog_chord_t *c, uint32_t held, int *open_pause);
/* Pause menu closed: every button in held reads as released until it has
 * been physically released once; the Start/Select state is cleared. */
void frog_chord_resume(frog_chord_t *c, uint32_t held);

#endif
