/* SPDX-License-Identifier: MIT
 *
 * nesdump: headless libretro host for the QuickNES audio gate.
 *
 * Linked statically against one core archive ($OUT/cores/quicknes*.a) and
 * run under qemu-user.  Plays ROM for FRAMES frames with frogbench's
 * deterministic joypad script (frogbench.c input_state_cb) and frogbench's
 * environment answers (no core options set), then writes every audio frame
 * the core produced as raw interleaved s16le stereo to OUT.pcm and prints:
 *
 *   rate=<av_info sample rate> frames=<n> audio_frames=<n>
 *   hash=v2 video_hash=<..> audio_hash=<..>
 *
 * The hashes use frogbench's "v2" algorithm over the same data, so they are
 * directly comparable with frogbench --warmup=0 --frames=FRAMES.
 *
 * Usage: nesdump ROM FRAMES OUT.pcm
 *   NESDUMP_VARS="key=value,..." answers those core options (for example
 *   quicknes_use_overscan_h=enabled, the Frog2000 player's setting, docs/design.md
 *   §6.9); without it no option is set, as in frogbench.
 *   NESDUMP_AV=A:B:FLAGS answers RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE
 *   with FLAGS in frames [A, B) and 3 otherwise (FLAGS 1: audio off, the
 *   core writes no samples; 2: video off); without it that call is not
 *   answered.  NESDUMP_HASH_FROM=F hashes (and writes) only what frames F
 *   and later produce, to compare runs after such a stretch.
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
static uint64_t g_audio_frames;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static FILE *g_pcm;

/* Copy of frogbench.c hash_v2. */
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

/* NESDUMP_VARS lookup: value of key, or NULL. */
static const char *var_value(const char *key)
{
	static char buf[64];
	const char *v = getenv("NESDUMP_VARS");
	size_t kl = strlen(key);
	while (v && *v) {
		const char *end = strchr(v, ',');
		size_t len = end ? (size_t)(end - v) : strlen(v);
		if (len > kl && v[kl] == '=' && !strncmp(v, key, kl) && len - kl - 1 < sizeof buf) {
			memcpy(buf, v + kl + 1, len - kl - 1);
			buf[len - kl - 1] = 0;
			return buf;
		}
		v = end ? end + 1 : NULL;
	}
	return NULL;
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
		var->value = var->key ? var_value(var->key) : NULL;
		return var->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned *)data = 0;
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE: {
		/* NESDUMP_AV=A:B:FLAGS: FLAGS in frames [A, B), 3 (video and
		 * audio) otherwise; without it unanswered, as in frogbench. */
		const char *v = getenv("NESDUMP_AV");
		unsigned long a, b;
		int fl;
		if (!v || sscanf(v, "%lu:%lu:%d", &a, &b, &fl) != 3)
			return false;
		*(int *)data = g_frame_no >= a && g_frame_no < b ? fl : 3;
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
		return true;
	default:
		return false;
	}
}

static uint64_t g_hash_from;

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data || g_frame_no < g_hash_from)
		return;
	size_t bpp = g_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	const uint8_t *row = data;
	for (unsigned y = 0; y < h; y++, row += pitch)
		g_video_hash = hash_v2(g_video_hash, row, w * bpp);
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	if (g_frame_no < g_hash_from)
		return;
	g_audio_frames++;
	g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
	if (fwrite(s, sizeof s, 1, g_pcm) != 1)
		exit(3);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	if (g_frame_no < g_hash_from)
		return frames;
	g_audio_frames += frames;
	g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	if (frames && fwrite(d, 4, frames, g_pcm) != frames)
		exit(3);
	return frames;
}

static void input_poll_cb(void) {}

/* Copy of frogbench.c input_state_cb. */
static int16_t input_state_cb(unsigned port, unsigned device, unsigned index,
			      unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD)
		return 0;
	uint64_t f = g_frame_no;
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

int main(int argc, char **argv)
{
	if (argc != 4) {
		fprintf(stderr, "usage: %s ROM FRAMES OUT.pcm\n", argv[0]);
		return 2;
	}
	unsigned frames = (unsigned)strtoul(argv[2], NULL, 10);
	const char *hf = getenv("NESDUMP_HASH_FROM");
	g_hash_from = hf ? strtoull(hf, NULL, 10) : 0;
	FILE *f = fopen(argv[1], "rb");
	if (!f) {
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *data = malloc(n > 0 ? (size_t)n : 1);
	if (!data || fread(data, 1, (size_t)n, f) != (size_t)n) {
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 1;
	}
	fclose(f);
	g_pcm = fopen(argv[3], "wb");
	if (!g_pcm) {
		fprintf(stderr, "cannot write %s\n", argv[3]);
		return 1;
	}

	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = argv[1], .data = data, .size = (size_t)n };
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	struct retro_system_av_info av;
	retro_get_system_av_info(&av);
	for (unsigned i = 0; i < frames; i++, g_frame_no++)
		retro_run();
	printf("rate=%.0f frames=%u audio_frames=%llu\n", av.timing.sample_rate,
	       frames, (unsigned long long)g_audio_frames);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	retro_unload_game();
	retro_deinit();
	if (fclose(g_pcm))
		return 3;
	free(data);
	return 0;
}
