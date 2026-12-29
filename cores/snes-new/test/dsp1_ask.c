/* SPDX-License-Identifier: MIT
 *
 * test/dsp1_ask.c GAME PICTURES: runs a program in a core through libretro.h until it writes A5 to 7E:0030, and writes out the work
 * memory.  test/dsp1.py makes the programs.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
static bool env(unsigned c, void *d)
{
	if (c != RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE)
		return c == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT;
	*(int *)d = 0;
	return true;
}
static void picture(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t sound(const int16_t *d, size_t n) { (void)d; return n; }
static void one(int16_t l, int16_t r) { (void)l; (void)r; }
static void look(void) { }
static int16_t button(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }
int main(int argc, char **argv)
{
	static uint8_t rom[0x100000];
	struct retro_game_info g = { 0 };
	FILE *f = argc > 2 ? fopen(argv[1], "rb") : NULL;
	int n, most = argc > 2 ? atoi(argv[2]) : 0;
	const uint8_t *w;

	if (!f)
		return 2;
	g.size = fread(rom, 1, sizeof(rom), f);
	fclose(f);
	g.path = "ask.sfc";
	g.data = rom;
	retro_set_environment(env);
	retro_set_video_refresh(picture);
	retro_set_audio_sample(one);
	retro_set_audio_sample_batch(sound);
	retro_set_input_poll(look);
	retro_set_input_state(button);
	retro_init();
	if (!retro_load_game(&g))
		return 3;
	w = retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	for (n = 0; n < most && w[0x30] != 0xa5; n++)
		retro_run();
	fprintf(stderr, "%d pictures\n", n);
	fwrite(w, 1, 0x20000, stdout);
	return w[0x30] == 0xa5 ? 0 : 4;
}
