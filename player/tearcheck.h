/* SPDX-License-Identifier: MIT
 *
 * tearcheck.h: the picture of the tear check (--tear-check, a live job of
 * a job list; docs/design.md 6.11 "Tear check").
 *
 * Where the picture that the stream writes really begins, against what
 * Follow reckons, can only be seen on the glass.  The check plays an ordinary
 * game (its pacing, its sound), but the player hands the present path this
 * picture in place of the core's: vertical bars that jump 8 pixels to the left
 * every game frame.  Where a page is cut in the wrong place the bars
 * are broken along a slanted band.  Step by step the cut moves by 4 lines:
 * whoever watches names the step without the band, or films it for
 * test/tools/tearfilm.py, which knows this picture (keep the two alike:
 * test/tools/tearcheck_test.py).
 *
 * The bars are irregular, about five on the screen, and nothing flashes
 * as a whole: the first two seconds are a still page with a warning.
 */
#ifndef FROG_TEARCHECK_H
#define FROG_TEARCHECK_H

#include <stdint.h>

#define TEARCHECK_W 320
#define TEARCHECK_H 240
#define TEARCHECK_STEPS 16      /* OFF, 1 to 13, A, B */
#define TEARCHECK_NOW 7         /* the step with the trim in use */
#define TEARCHECK_STEP_TRIM 8   /* half stream lines from step to step */
#define TEARCHECK_WARN_US 2000000u

/* The step at us of `total` seconds: 0 the warning, 1 OFF, 2 to 14 the
 * numbers 1 to 13, 15 and 16 A and B. */
unsigned tearcheck_step(uint64_t us, unsigned total);
/* What the screen says in a step: "-", "OFF", "1" to "13", "A", "B". */
const char *tearcheck_label(unsigned step);
/* The trim of a step (half stream lines) when `now` is in use. */
int tearcheck_trim(unsigned step, int now);
/* How a step's pages are drawn (frog_follow.h): as in play, but A the way of
 * round 7 and B the way that play changes to when pieces are missing. */
int tearcheck_way(unsigned step);
/* Draws game frame `frame` of a step into px (TEARCHECK_W x TEARCHECK_H). */
void tearcheck_draw(uint16_t *px, unsigned frame, unsigned step);

#endif
