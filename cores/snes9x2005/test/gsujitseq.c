/* SPDX-License-Identifier: MIT
 *
 * gsujitseq: headless libretro host for the Super FX block translator's flush
 * points (patch 0026).  Usage: gsujitseq STEP...
 *   ROM.sfc   unload what is loaded, load this ROM (in the same process)
 *   +N        run N frames
 *   c:CODE    set cheat 0 (Pro Action Replay AAAAAADD), enabled
 *   r         retro_reset
 *   s / l     serialize / unserialize (one slot)
 *   x         spoil the screen pointer table (FxState.x) in that slot: a core must
 *             use it as it is up to the next CMODE and then make it again
 *   =FILE     load a player save state (built with -DSEQ_LIBFROG and libfrog)
 *   7:N       run N frames, serialize and unserialize after every 7th
 * With a -DGSU_CHECK -DGSU_CHECK_SLICE core every GSU session is compared
 * with the C interpreter; the counts are printed at exit by the core.
 * Always prints "seq video=H audio=H" (all frames), with s or 7:N also the hash of
 * the state's bytes, to compare two builds.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#ifdef SEQ_LIBFROG
#include "frog_ab.h"
#endif

static uint32_t vh = 0x811c9dc5u, ah = 0x811c9dc5u, sh = 0x811c9dc5u;
static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
	const uint8_t *q = p;
	while (n--)
		h = (h ^ *q++) * 0x01000193u;
	return h;
}

static int spoil(uint8_t *st, size_t n)
{
	for (size_t o = 0; o + 128 <= n; o++) {
		uint32_t x[32], i;
		memcpy(x, st + o, sizeof x);
		for (i = 1; i < 16 && !x[0] && x[1] >= 0x40 && x[1] < 0x4000 && x[i] == i * x[1]; i++)
			;
		if (i < 16)
			continue;
		for (i = 1; i < 32; i++)
			x[i] += 32;
		memcpy(st + o, x, sizeof x);
		return 1;
	}
	return 0;
}

static bool env_cb(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = ".";
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	default:
		return false;
	}
}
static void video_cb(const void *d, unsigned w, unsigned h, size_t p)
{
	for (unsigned y = 0; d && y < h; y++)
		vh = fnv(vh, (const uint8_t *)d + y * p, w * 2);
}
static void audio_cb(int16_t l, int16_t r) { int16_t s[2] = { l, r }; ah = fnv(ah, s, 4); }
static size_t batch_cb(const int16_t *d, size_t n) { ah = fnv(ah, d, n * 4); return n; }
static void poll_cb(void) {}
static int16_t input_cb(unsigned a, unsigned b, unsigned c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }

extern const char *frogcore_stats(void) __attribute__((weak));

int main(int argc, char **argv)
{
	uint8_t *rom = NULL, *st = NULL;
	size_t stn = 0, romn = 0;
	bool loaded = false;

	retro_set_environment(env_cb);
	retro_init();
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(batch_cb);
	retro_set_input_poll(poll_cb);
	retro_set_input_state(input_cb);
	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (a[0] == '+') {
			for (int n = atoi(a + 1); n > 0; n--)
				retro_run();
		} else if (a[0] == 'c' && a[1] == ':') {
			retro_cheat_set(0, true, a + 2);
		} else if (!strcmp(a, "r")) {
			retro_reset();
		} else if (!strcmp(a, "s")) {
			stn = retro_serialize_size();
			st = realloc(st, stn);
			if (!st || !retro_serialize(st, stn))
				return 3;
			sh = fnv(sh, st, stn);
		} else if (!strcmp(a, "x")) {
			if (!st || !spoil(st, stn))
				return 9;
		} else if (!strcmp(a, "l")) {
			if (!st || !retro_unserialize(st, stn))
				return 4;
		} else if (a[0] == '7' && a[1] == ':') {
			for (int n = 1; n <= atoi(a + 2); n++) {
				retro_run();
				if (n % 7)
					continue;
				stn = retro_serialize_size();
				st = realloc(st, stn);
				if (!st || !retro_serialize(st, stn) || !retro_unserialize(st, stn))
					return 7;
				sh = fnv(sh, st, stn);
			}
		} else if (a[0] == '=') {
#ifdef SEQ_LIBFROG
			frog_ab_id_t id;
			uint64_t seq = 0;
			size_t cap = retro_serialize_size(), len = 0;
			memset(&id, 0, sizeof id);
			id.kind = FROG_AB_KIND_STATE;
			snprintf(id.core, sizeof id.core, "%s", "snes9x2005");
			frog_rom_identity(rom, romn, &id.rom_size, &id.rom_crc);
			st = realloc(st, cap);
			if (!st || frog_ab_read(a + 1, &id, st, cap, &len, &seq) < 0 || !retro_unserialize(st, len))
				return 8;
#else
			(void)romn;
			return 8;
#endif
		} else {
			struct retro_game_info g = { a, NULL, 0, NULL };
			FILE *f = fopen(a, "rb");
			long n;
			if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) <= 0 || fseek(f, 0, SEEK_SET))
				return 5;
			if (loaded)
				retro_unload_game();
			free(rom);
			rom = malloc((size_t)n);
			if (!rom || fread(rom, 1, (size_t)n, f) != (size_t)n)
				return 5;
			fclose(f);
			g.data = rom;
			g.size = romn = (size_t)n;
			if (!retro_load_game(&g))
				return 6;
			loaded = true;
		}
	}
	if (frogcore_stats)
		printf("core_stats %s\n", frogcore_stats());
	printf("seq video=%08x audio=%08x", (unsigned)vh, (unsigned)ah);
	if (stn)
		printf(" state=%08x", (unsigned)sh);
	printf("\n");
	exit(0);
}
