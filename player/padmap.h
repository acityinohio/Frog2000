/* SPDX-License-Identifier: MIT
 *
 * padmap.h: FROG_BTN_* -> libretro RETRO_DEVICE_ID_JOYPAD_* bits per system
 * (docs/design.md §6.4, research §5.8).
 *   SNES          1:1 (all 12 buttons)
 *   GB, GBC, NES  D-pad, A, B, Start, Select
 *   GBA           D-pad, A, B, L, R, Start, Select
 *   Genesis       D-pad, Y, B, A, Start (straight through as libretro Y, B,
 *                 A: A, B, C of the Genesis) and L, X, R: X, Y, Z of the pad
 *                 with six buttons, which a game for three does not hear.
 *                 Select never reaches the core.
 *   Master System, Game Gear
 *                 D-pad, B (button 1), A (button 2), Start (the Pause button
 *                 of the Master System, Start of the Game Gear)
 *   PC Engine     1:1.  A is I, B is II, Start is Run.  Y, X, L, R are III to
 *                 VI, which the core hears only from the pad with six
 *                 buttons: Street Fighter II has it
 */
#ifndef FROG_PADMAP_H
#define FROG_PADMAP_H

#include <stdint.h>

/* Returns a mask with bit (1 << RETRO_DEVICE_ID_JOYPAD_x) set for every
 * button of `frog` (FROG_BTN_* mask) that system `sys` passes to its core. */
uint32_t frog_padmap(int sys, uint32_t frog);
/* The FROG_BTN_* buttons that reach the core of `sys`. */
uint32_t frog_padmap_used(int sys);

#endif
