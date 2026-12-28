/* SPDX-License-Identifier: MIT
 *
 * vf3probe: verifier's check that statedet's GAP mode really changes the
 * relative positions of the core's buffers.  Same --wrap=malloc,calloc
 * filler as test/statedet.c; prints WRAM, SRAM and VRAM addresses and their
 * distances for "vf3probe ROM 0" (plain) and "vf3probe ROM 1" (GAP).
 */
#define _DEFAULT_SOURCE
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>

#include "libretro.h"

static int g_gap, g_gap_n;
void *__real_malloc(size_t n);
void *__real_calloc(size_t c, size_t n);
void *__wrap_malloc(size_t n);
void *__wrap_calloc(size_t c, size_t n);
static void gap(size_t n)
{
	if (!g_gap || n < 0x10000)
		return;
	g_gap_n++;
	volatile char *f = __real_malloc((size_t)0x1000 * (size_t)(1 + g_gap_n % 5) + (size_t)(g_gap_n * 40));
	void *m = mmap(NULL, (size_t)4096 * (size_t)(1 + g_gap_n % 3), PROT_READ | PROT_WRITE,
		       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (f)
		f[0] = 1;
	(void)m;
}
void *__wrap_malloc(size_t n)
{
	gap(n);
	return __real_malloc(n);
}
void *__wrap_calloc(size_t c, size_t n)
{
	gap(c * n);
	return __real_calloc(c, n);
}

static bool env_cb(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = ".";
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	default:
		return false;
	}
}
static void video_cb(const void *d, unsigned w, unsigned h, size_t p) { (void)d; (void)w; (void)h; (void)p; }
static size_t audio_batch_cb(const int16_t *d, size_t f) { (void)d; return f; }
static void audio_cb(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll_cb(void) {}
static int16_t state_cb(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

int main(int argc, char **argv)
{
	if (argc < 3)
		return 2;
	FILE *f = fopen(argv[1], "rb");
	if (!f)
		return 2;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *rom = malloc((size_t)n);
	if (!rom || fread(rom, 1, (size_t)n, f) != (size_t)n)
		return 2;
	fclose(f);
	g_gap = atoi(argv[2]);
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(poll_cb);
	retro_set_input_state(state_cb);
	retro_init();
	struct retro_game_info gi = { .path = argv[1], .data = rom, .size = (size_t)n };
	if (!retro_load_game(&gi))
		return 3;
	uintptr_t s = (uintptr_t)retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	uintptr_t w = (uintptr_t)retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM);
	uintptr_t v = (uintptr_t)retro_get_memory_data(RETRO_MEMORY_VIDEO_RAM);
	printf("gap=%d wram=%#lx sram=%#lx vram=%#lx sram-wram=%ld vram-sram=%ld\n", g_gap, (unsigned long)w,
	       (unsigned long)s, (unsigned long)v, (long)(s - w), (long)(v - s));
	return 0;
}
