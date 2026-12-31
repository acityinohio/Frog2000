/* SPDX-License-Identifier: MIT
 *
 * test/battery.c KIB FILE: a battery save goes through a core, as the player does it: what is in FILE is put into the
 * battery memory after the game is loaded, and written back after 60 pictures.  The game is made here: it adds 1 to
 * every byte, once.  test/gate.sh sends one save through the core three times, or, if snes9x2005 is there, through that
 * one, ours and that one again: at the end every byte must be 3 more, and nothing else may have happened.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"

static uint8_t rom[0x10000];
static bool env(unsigned c, void *d)
{
	if (c != RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE)
		return c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT;
	*(int *)d = 3;
	return true;
}
static void picture(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t sound(const int16_t *d, size_t n) { (void)d; return n; }
static void one(int16_t l, int16_t r) { (void)l; (void)r; }
static void look(void) { }
static int16_t button(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

int main(int argc, char **argv)
{
	unsigned kib = argc == 3 ? (unsigned)atoi(argv[1]) : 0, size = kib * 1024, power = 0;
	const uint8_t program[] = {
		0x78, 0x18, 0xfb, 0xc2, 0x10, 0xe2, 0x20, 0xa2, 0x00, 0x00,	/* SEI CLC XCE REP #10 SEP #20 LDX #0 */
		0xbf, 0x00, 0x00, 0x70, 0x1a, 0x9f, 0x00, 0x00, 0x70,		/* LDA 700000,X INC STA 700000,X */
		0xe8, 0xe0, (uint8_t)size, (uint8_t)(size >> 8), 0xd0, 0xf1,	/* INX CPX #size BNE */
		0x80, 0xfe,							/* stop here */
	};
	struct retro_game_info g = { 0 };
	uint8_t *h = rom + 0x7fc0, *save = malloc(size + 1);
	FILE *f;

	while (1u << power < kib)
		power++;
	if (!kib || kib > 32 || 1u << power != kib || !(f = fopen(argv[2], "rb")) || fread(save, 1, size + 1, f) != size)
		return 2;
	fclose(f);
	memset(rom, 0xea, sizeof(rom));
	memcpy(rom, program, sizeof(program));
	memset(h, ' ', 21);
	h[0x15] = 0x20;
	h[0x16] = 2;
	h[0x17] = 6;
	h[0x18] = (uint8_t)power;
	h[0x19] = 1;
	h[0x1c] = h[0x1d] = 0xff;
	h[0x1e] = h[0x1f] = 0;
	h[0x3c] = 0;
	h[0x3d] = 0x80;
	g.path = "battery.sfc";
	g.data = rom;
	g.size = sizeof(rom);
	retro_set_environment(env);
	retro_set_video_refresh(picture);
	retro_set_audio_sample(one);
	retro_set_audio_sample_batch(sound);
	retro_set_input_poll(look);
	retro_set_input_state(button);
	retro_init();
	if (!retro_load_game(&g) || retro_get_memory_size(RETRO_MEMORY_SAVE_RAM) != size)
		return 3;
	memcpy(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), save, size);
	for (int i = 0; i < 60; i++)
		retro_run();
	f = fopen(argv[2], "wb");
	if (!f || fwrite(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), 1, size, f) != size || fclose(f))
		return 4;
	return 0;
}
