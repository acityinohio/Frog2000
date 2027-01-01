/* SPDX-License-Identifier: MIT
 *
 * pads.h: the buttons of a pad, from the player's numbers to those of the console.
 *
 * The player counts them as libretro does: bit 0 B, 2 Select, 3 Start, 4 up, 5 down, 6 left, 7 right, 8 A.  The console
 * shifts them out of the pad in the order A, B, Select, Start, up, down, left, right: PAD_... of nes.h, from bit 0 on.
 *
 * The cross of a pad cannot be pressed on two opposite sides, and some games do wild things when they see it.  So left
 * and right at once count as neither, and so do up and down.
 *
 * Sources: libretro.h (MIT licence) for the one, facts/cpu.md (the pads) for the other.  No source of an emulator was read
 * for it.
 */
#ifndef PADS_H
#define PADS_H
#include "nes.h"

static inline uint8_t pad_of(unsigned keys)
{
	unsigned p = (keys & 0xfc) | (keys >> 8 & 1) * PAD_A | (keys & 1) * PAD_B;

	if ((p & (PAD_UP | PAD_DOWN)) == (PAD_UP | PAD_DOWN))
		p &= ~(unsigned)(PAD_UP | PAD_DOWN);
	if ((p & (PAD_LEFT | PAD_RIGHT)) == (PAD_LEFT | PAD_RIGHT))
		p &= ~(unsigned)(PAD_LEFT | PAD_RIGHT);
	return (uint8_t)p;
}

#endif
