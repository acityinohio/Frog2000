/* SPDX-License-Identifier: MIT
 *
 * qnstress: adversarial libretro host for the QuickNES gates (verifier).
 *
 * Linked statically against one core archive and run under qemu-user, like
 * nesdump.c.  It drives the core harder than frogbench's fixed joypad script
 * so that a build can be compared with the base build on paths the plain
 * gate does not reach:
 *
 *   QN_SEED=n      pseudo-random joypad (pattern changes every 8 frames,
 *                  start pressed now and then); 0 or unset: frogbench's script
 *   QN_OPTS=1      runtime option changes through GET_VARIABLE_UPDATE:
 *                  quicknes_use_overscan_h toggles every 97 frames,
 *                  quicknes_use_overscan_v every 131 frames, quicknes_palette
 *                  steps through every palette every 173 frames
 *   QN_AV=1        GET_AUDIO_VIDEO_ENABLE answered per frame from a hash of
 *                  the frame number: video off about 1 frame in 5, audio off
 *                  about 1 in 8 (bits 2 and 3 never set)
 *   QN_STATE=1     serialize to memory after frame 300, unserialize after
 *                  frames 500 and 900, retro_reset after frame 1200
 *   QN_SAVE=F:PATH serialize after frame F to PATH
 *   QN_LOAD=PATH   unserialize PATH right after retro_load_game
 *   QN_PCM=PATH    write the audio as raw s16le stereo
 *
 * Prints "serialize_size=N video_frames=N null_frames=N geom_changes=N" and
 * "hash=v2 video_hash=.. audio_hash=.." (frogbench's v2 hash; the video hash
 * also covers each frame's width and height).
 *
 * Usage: qnstress ROM FRAMES
 */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libretro.h"

static uint64_t g_frame_no;
static uint64_t g_video_hash = 1469598103934665603ULL;
static uint64_t g_audio_hash = 1469598103934665603ULL;
static unsigned long g_video_frames, g_null_frames, g_geom_changes;
static unsigned g_last_w, g_last_h;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static FILE *g_pcm;
static unsigned g_seed;
static bool g_opts, g_av;

static inline uint64_t hash_v2(uint64_t h, const void *p, size_t n)
{
	uint32_t a = (uint32_t)(h >> 32), b = (uint32_t)h;
	const uint8_t *q = p;
	for (; n >= 4; n -= 4, q += 4) {
		uint32_t w;
		memcpy(&w, q, 4);
		a = (a ^ w) * 0x01000193u;
		b = (b ^ w) * 0x5bd1e995u;
	}
	while (n--) {
		a = (a ^ *q) * 0x01000193u;
		b = (b ^ *q++) * 0x5bd1e995u;
	}
	return ((uint64_t)a << 32) | b;
}

static uint32_t mix32(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352dU;
	x ^= x >> 15;
	x *= 0x846ca68bU;
	x ^= x >> 16;
	return x;
}

static const char *const palettes[] = {
	"default", "asqrealc", "nintendo-vc", "rgb", "yuv-v3", "unsaturated-final",
	"sony-cxa2025as-us", "pal", "bmf-final2", "bmf-final3", "smooth-fbx",
	"composite-direct-fbx", "pvm-style-d93-fbx", "ntsc-hardware-fbx",
	"nes-classic-fbx-fs", "nescap", "wavebeam",
};

static const char *opt_value(const char *key)
{
	uint64_t f = g_frame_no;
	if (!g_opts)
		return NULL;
	if (!strcmp(key, "quicknes_use_overscan_h"))
		return (f / 97) % 2 ? "enabled" : "disabled";
	if (!strcmp(key, "quicknes_use_overscan_v"))
		return (f / 131) % 2 ? "enabled" : "disabled";
	if (!strcmp(key, "quicknes_palette"))
		return palettes[(f / 173) % (sizeof palettes / sizeof palettes[0])];
	return NULL;
}

static bool opts_changed(void)
{
	uint64_t f = g_frame_no;
	return g_opts && f && (f % 97 == 0 || f % 131 == 0 || f % 173 == 0);
}

static bool env_cb(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		g_fmt = *(const enum retro_pixel_format *)data;
		return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = ".";
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *var = data;
		var->value = var->key ? opt_value(var->key) : NULL;
		return var->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = opts_changed();
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned *)data = 0;
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: {
		if (!g_av)
			return false;
		uint32_t r = mix32((uint32_t)g_frame_no * 2654435761U + 12345U);
		int fl = 3;
		if (r % 5 == 0)
			fl &= ~1;
		if ((r >> 8) % 8 == 0)
			fl &= ~2;
		*(int *)data = fl;
		return true;
	}
	case RETRO_ENVIRONMENT_SET_VARIABLES:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
	case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
	case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
	case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
	case RETRO_ENVIRONMENT_SET_SYSTEM_AV_INFO:
		return true;
	default:
		return false;
	}
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data) {
		g_null_frames++;
		return;
	}
	g_video_frames++;
	if (w != g_last_w || h != g_last_h) {
		g_geom_changes++;
		g_last_w = w;
		g_last_h = h;
	}
	uint32_t wh[2] = { w, h };
	g_video_hash = hash_v2(g_video_hash, wh, sizeof wh);
	size_t bpp = g_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	const uint8_t *row = data;
	for (unsigned y = 0; y < h; y++, row += pitch)
		g_video_hash = hash_v2(g_video_hash, row, w * bpp);
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
	if (g_pcm && fwrite(s, sizeof s, 1, g_pcm) != 1)
		exit(3);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	if (g_pcm && frames && fwrite(d, 4, frames, g_pcm) != frames)
		exit(3);
	return frames;
}

static void input_poll_cb(void) {}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index,
			      unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD)
		return 0;
	uint64_t f = g_frame_no;
	if (!g_seed) { /* frogbench.c input_state_cb */
		switch (id) {
		case RETRO_DEVICE_ID_JOYPAD_START:
			return f >= 120 && (f % 240) < 6;
		case RETRO_DEVICE_ID_JOYPAD_A:
		case RETRO_DEVICE_ID_JOYPAD_B:
			return f >= 150 && (f % 30) < 4;
		case RETRO_DEVICE_ID_JOYPAD_RIGHT:
			return f >= 300 && (f / 180) % 2 == 0;
		default:
			return 0;
		}
	}
	uint32_t r = mix32((uint32_t)(f / 8) * 0x9e3779b9U ^ g_seed);
	switch (id) {
	case RETRO_DEVICE_ID_JOYPAD_START:
		return (r & 15) == 0 && (f % 8) < 3;
	case RETRO_DEVICE_ID_JOYPAD_SELECT:
		return ((r >> 4) & 63) == 0 && (f % 8) < 3;
	case RETRO_DEVICE_ID_JOYPAD_A:
		return (r >> 10) & 1;
	case RETRO_DEVICE_ID_JOYPAD_B:
		return (r >> 11) & 1;
	case RETRO_DEVICE_ID_JOYPAD_LEFT:
		return ((r >> 12) & 3) == 1;
	case RETRO_DEVICE_ID_JOYPAD_RIGHT:
		return ((r >> 12) & 3) >= 2;
	case RETRO_DEVICE_ID_JOYPAD_UP:
		return ((r >> 14) & 7) == 1;
	case RETRO_DEVICE_ID_JOYPAD_DOWN:
		return ((r >> 14) & 7) == 2;
	default:
		return 0;
	}
}

static void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *d = malloc(n > 0 ? (size_t)n : 1);
	if (!d || fread(d, 1, (size_t)n, f) != (size_t)n) {
		fclose(f);
		free(d);
		return NULL;
	}
	fclose(f);
	*size = (size_t)n;
	return d;
}

int main(int argc, char **argv)
{
	if (argc != 3) {
		fprintf(stderr, "usage: %s ROM FRAMES\n", argv[0]);
		return 2;
	}
	unsigned frames = (unsigned)strtoul(argv[2], NULL, 10);
	const char *e;
	g_seed = (e = getenv("QN_SEED")) ? (unsigned)strtoul(e, NULL, 10) : 0;
	g_opts = (e = getenv("QN_OPTS")) && *e == '1';
	g_av = (e = getenv("QN_AV")) && *e == '1';
	bool state = (e = getenv("QN_STATE")) && *e == '1';
	const char *save = getenv("QN_SAVE");
	const char *load = getenv("QN_LOAD");
	unsigned long save_at = save ? strtoul(save, NULL, 10) : 0;
	const char *save_path = save ? strchr(save, ':') : NULL;
	if (save && !save_path) {
		fprintf(stderr, "QN_SAVE=F:PATH\n");
		return 2;
	}
	if ((e = getenv("QN_PCM")) && !(g_pcm = fopen(e, "wb"))) {
		fprintf(stderr, "cannot write %s\n", e);
		return 1;
	}
	size_t n;
	void *data = read_file(argv[1], &n);
	if (!data) {
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 1;
	}

	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = argv[1], .data = data, .size = n };
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	size_t ss = retro_serialize_size();
	if (load) {
		size_t ln;
		void *st = read_file(load, &ln);
		if (!st || !retro_unserialize(st, ln)) {
			fprintf(stderr, "cannot load state %s\n", load);
			return 4;
		}
		free(st);
	}
	void *mem = ss ? malloc(ss) : NULL;
	bool have_mem = false;
	for (unsigned i = 0; i < frames; i++, g_frame_no++) {
		retro_run();
		if (state && i == 300 && mem)
			have_mem = retro_serialize(mem, ss);
		if (state && (i == 500 || i == 900) && have_mem && !retro_unserialize(mem, ss)) {
			fprintf(stderr, "unserialize failed at %u\n", i);
			return 4;
		}
		if (state && i == 1200)
			retro_reset();
		if (save && i == save_at) {
			size_t sz = retro_serialize_size();
			void *b = malloc(sz);
			FILE *f = fopen(save_path + 1, "wb");
			if (!b || !f || !retro_serialize(b, sz) || fwrite(b, 1, sz, f) != sz || fclose(f)) {
				fprintf(stderr, "cannot save state %s\n", save_path + 1);
				return 4;
			}
			free(b);
		}
	}
	printf("serialize_size=%zu video_frames=%lu null_frames=%lu geom_changes=%lu\n",
	       ss, g_video_frames, g_null_frames, g_geom_changes);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	retro_unload_game();
	retro_deinit();
	free(mem);
	free(data);
	if (g_pcm && fclose(g_pcm))
		return 3;
	return 0;
}
