/* SPDX-License-Identifier: MIT
 *
 * frog_pad.h: in-process keypad scanning and menu auto-repeat.
 *
 * Frog2000 has no pad daemon and no uinput device.  The launcher, the player
 * and frogbench-run each scan the SF2000 keypad shift register themselves,
 * once per frame, using the same GPIO-L23 (data/load) and GPIO-L24 (clock)
 * sequence and spin delays as frog2k's sf2000-pad.c scan_sf2000().  The
 * GB300 board detection of sf2000-pad is not used.
 *
 * Buttons are returned as an active-high logical mask, independent of the
 * hardware bit order.
 */
#ifndef FROG_PAD_H
#define FROG_PAD_H

#include <stdint.h>

#define FROG_BTN_UP     (1u << 0)
#define FROG_BTN_DOWN   (1u << 1)
#define FROG_BTN_LEFT   (1u << 2)
#define FROG_BTN_RIGHT  (1u << 3)
#define FROG_BTN_A      (1u << 4)
#define FROG_BTN_B      (1u << 5)
#define FROG_BTN_X      (1u << 6)
#define FROG_BTN_Y      (1u << 7)
#define FROG_BTN_L      (1u << 8)
#define FROG_BTN_R      (1u << 9)
#define FROG_BTN_START  (1u << 10)
#define FROG_BTN_SELECT (1u << 11)
#define FROG_BTN_COUNT  12
#define FROG_BTN_ALL    0xfffu

/* Configure the scan pins (pinmux/direction exactly as sf2000-pad.c does for
 * the SF2000 profile).  Returns 0 on success. */
int frog_pad_open(void);

/* One scan.  Like sf2000-pad, a change from the previous call is confirmed by
 * an immediate second scan before it is reported (debounce).  Returns the
 * active-high mask of buttons currently held. */
uint32_t frog_pad_scan(void);

/* Host builds: tests inject the mask the next scan returns. */
void frog_pad_inject(uint32_t mask);

/* Menu auto-repeat: a button reports a press on its
 * down edge; UP/DOWN/LEFT/RIGHT/L/R then repeat after 300 ms at 15 Hz.
 * Other buttons report only their down edge. */
typedef struct {
	uint32_t prev;
	uint64_t next_us[FROG_BTN_COUNT];
} frog_repeat_t;

void frog_repeat_reset(frog_repeat_t *r, uint32_t held_now);
/* Returns the mask of press events (edges plus repeats) for this frame. */
uint32_t frog_repeat_step(frog_repeat_t *r, uint32_t held, uint64_t now_us);

#endif
