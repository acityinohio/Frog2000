/* SPDX-License-Identifier: MIT
 *
 * badge.h: the low-battery badge of the player (docs/design.md §6.7).
 *
 * One 112x16 RGB565 image shown at x 200..311, y 2..17 on a FROG_C_HEADER
 * background: "LOW BATTERY" in 8x16 at (200,2) (ends at x=288) and the red
 * 20x10 battery icon at (292,5).  It blinks 1 s on / 1 s off; the text is
 * shown during the first 3 s of each LOW episode, after which only the
 * icon blinks (the sub-rectangle x 88..111 of the image, screen x
 * 288..311, whose first pixel is 16-byte aligned); at CRITICAL or
 * worse the icon is steady.  Pure: the caller passes the clock.
 */
#ifndef FROG_PLAYER_BADGE_H
#define FROG_PLAYER_BADGE_H

#include <stdint.h>
#include "frog_batt.h"

#define FROG_BADGE_X 200
#define FROG_BADGE_Y 2
#define FROG_BADGE_W 112
#define FROG_BADGE_H 16
#define FROG_BADGE_ICON_X 92   /* in the image: screen x 292 */
#define FROG_BADGE_ICON_Y 3    /* in the image: screen y 5 */
#define FROG_BADGE_ICON_SRC_X 88 /* icon-only sub-rectangle: image x 88..111 */
#define FROG_BADGE_TEXT_US 3000000u
#define FROG_BADGE_BLINK_US 1000000u

typedef struct {
	int low;                 /* inside a LOW-or-worse episode */
	uint64_t episode_us;     /* start of the episode */
	int drawn;               /* image content valid */
	int drawn_level, drawn_bars, drawn_valid;
	/* outputs of the last frog_badge_update() */
	int visible;             /* submit the overlay this frame */
	int src_x, src_w;        /* sub-rectangle of the image to show */
} frog_badge_t;

void frog_badge_reset(frog_badge_t *s);
/* Advance to now_us.  Returns a bit mask: 1 = the image (px, 112x16,
 * stride 112) was redrawn, 2 = an episode started ("lowbatt on"),
 * 4 = an episode ended ("lowbatt off"). */
int frog_badge_update(frog_badge_t *s, const frog_batt_t *b, uint64_t now_us, uint16_t *px);

#endif
