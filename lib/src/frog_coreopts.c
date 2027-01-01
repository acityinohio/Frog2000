/* SPDX-License-Identifier: MIT
 *
 * frog_coreopts.c: the fixed core options of Frog2000 (docs/design.md §6.9).
 * Keys and values are the cores' own libretro option strings:
 *   gambatte:  colourisation off (grey DMG palette), GBC colour correction
 *              for GBC games only, no boot ROM;
 *   quicknes:  horizontal overscan kept, vertical overscan cropped by the
 *              core (256x224, pitch 512: the player's direct GE path),
 *              default palette;
 *   snes, genesis: none, these cores ask for none;
 *   picodrive: no card has this core any more, it is only there to compare
 *              the new one with (player/build.sh, bench/build.sh): 32 kHz
 *              audio, 3-button pad, region auto-detected, Master System
 *              without the FM unit, Game Gear without the imitated smear
 *              of its screen;
 *   pce_fast:  the 240 lines from 3 on, as the core offers them (it would
 *              give 243, which does not fit the lines of the screen); X and Y do not
 *              switch rapid fire on and off;
 *   gpsp_multicore: dynarec on, saves through libretro SAVE_RAM, BIOS
 *              "auto" = <system dir>/gba_bios.bin when present and valid,
 *              else the built-in replacement BIOS.
 */
#include "frog_coreopts.h"

#include <stddef.h>
#include <string.h>

const frog_coreopt_t frog_coreopts[] = {
	{ "gambatte", "gambatte_gb_colorization", "disabled" },
	{ "gambatte", "gambatte_gbc_color_correction", "GBC only" },
	{ "gambatte", "gambatte_gb_bootloader", "disabled" },
	{ "quicknes", "quicknes_use_overscan_h", "enabled" },
	{ "quicknes", "quicknes_use_overscan_v", "disabled" },
	{ "quicknes", "quicknes_palette", "default" },
	{ "picodrive", "picodrive_sound_rate", "32000" },
	{ "picodrive", "picodrive_input1", "3 button pad" },
	{ "picodrive", "picodrive_region", "Auto" },
	{ "picodrive", "picodrive_smsfm", "off" },
	{ "picodrive", "picodrive_ggghost", "off" },
	{ "pce_fast", "pce_fast_initial_scanline", "3" },
	{ "pce_fast", "pce_fast_last_scanline", "242" },
	{ "pce_fast", "pce_fast_turbo_toggling", "disabled" },
	{ "gpsp_multicore", "gpsp_drc", "enabled" },
	{ "gpsp_multicore", "gpsp_save_method", "libretro" },
	{ "gpsp_multicore", "gpsp_bios", "auto" },
	{ NULL, NULL, NULL },
};

const char *frog_core_option(const char *core, const char *key)
{
	const frog_coreopt_t *o;

	if (!core || !key)
		return NULL;
	for (o = frog_coreopts; o->core; o++)
		if (strcmp(o->core, core) == 0 && strcmp(o->key, key) == 0)
			return o->value;
	return NULL;
}
