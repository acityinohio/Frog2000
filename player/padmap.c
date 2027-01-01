/* SPDX-License-Identifier: MIT
 *
 * padmap.c: per-system button map (see padmap.h).
 */
#include "padmap.h"
#include "frog_pad.h"
#include "frog_sys.h"

#include <libretro.h>

static const struct {
	uint32_t frog;
	unsigned id;
} map[] = {
	{ FROG_BTN_UP, RETRO_DEVICE_ID_JOYPAD_UP },
	{ FROG_BTN_DOWN, RETRO_DEVICE_ID_JOYPAD_DOWN },
	{ FROG_BTN_LEFT, RETRO_DEVICE_ID_JOYPAD_LEFT },
	{ FROG_BTN_RIGHT, RETRO_DEVICE_ID_JOYPAD_RIGHT },
	{ FROG_BTN_A, RETRO_DEVICE_ID_JOYPAD_A },
	{ FROG_BTN_B, RETRO_DEVICE_ID_JOYPAD_B },
	{ FROG_BTN_X, RETRO_DEVICE_ID_JOYPAD_X },
	{ FROG_BTN_Y, RETRO_DEVICE_ID_JOYPAD_Y },
	{ FROG_BTN_L, RETRO_DEVICE_ID_JOYPAD_L },
	{ FROG_BTN_R, RETRO_DEVICE_ID_JOYPAD_R },
	{ FROG_BTN_START, RETRO_DEVICE_ID_JOYPAD_START },
	{ FROG_BTN_SELECT, RETRO_DEVICE_ID_JOYPAD_SELECT },
};

#define DPAD (FROG_BTN_UP | FROG_BTN_DOWN | FROG_BTN_LEFT | FROG_BTN_RIGHT)

uint32_t frog_padmap_used(int sys)
{
	switch (sys) {
	case FROG_SYS_SNES:
		return FROG_BTN_ALL;
	case FROG_SYS_GBA:
		return DPAD | FROG_BTN_A | FROG_BTN_B | FROG_BTN_L | FROG_BTN_R |
			FROG_BTN_START | FROG_BTN_SELECT;
	case FROG_SYS_GENESIS:
		/* L, X, R are X, Y, Z of the pad with six buttons; a game for three does not hear them */
		return DPAD | FROG_BTN_Y | FROG_BTN_B | FROG_BTN_A | FROG_BTN_L |
			FROG_BTN_X | FROG_BTN_R | FROG_BTN_START;
	case FROG_SYS_SMS:
	case FROG_SYS_GG:
		return DPAD | FROG_BTN_B | FROG_BTN_A | FROG_BTN_START;
	case FROG_SYS_PCE:
		/* X, Y, L, R only count for Street Fighter II, whose pad has six buttons */
		return FROG_BTN_ALL;
	case FROG_SYS_GB:
	case FROG_SYS_GBC:
	case FROG_SYS_NES:
	default:
		return DPAD | FROG_BTN_A | FROG_BTN_B | FROG_BTN_START | FROG_BTN_SELECT;
	}
}

uint32_t frog_padmap(int sys, uint32_t frog)
{
	uint32_t out = 0;
	unsigned i;

	frog &= frog_padmap_used(sys);
	for (i = 0; i < sizeof(map) / sizeof(map[0]); i++)
		if (frog & map[i].frog)
			out |= 1u << map[i].id;
	return out;
}
