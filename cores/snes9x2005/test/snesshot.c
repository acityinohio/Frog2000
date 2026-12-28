/* SPDX-License-Identifier: MIT
 *
 * snesshot: headless libretro host that runs a ROM for N frames with
 * frogbench's scripted joypad (same frames, same input, same hash) and
 * writes chosen frames as binary PPM, so the gate frame counts can be
 * checked against the tests' result screens.
 *
 * Usage: snesshot ROM FRAMES OUTPREFIX [F1,F2,...]
 *   writes OUTPREFIX-<frame>.ppm for every listed frame (0-based; default:
 *   the last frame) and prints frogbench's "hash=v2 ..." line at the end.
 * Built and run by test/shots.sh (qemu-user).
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
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static const char *g_prefix;
static unsigned g_want[64], g_nwant;
static int g_clip;

/* frogbench.c's hash_v2 */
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
	case RETRO_ENVIRONMENT_GET_VARIABLE:
		((struct retro_variable *)data)->value = NULL;
		return false;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned *)data = 0;
		return true;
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

static void write_ppm(const void *data, unsigned w, unsigned h, size_t pitch)
{
	char path[1024];
	snprintf(path, sizeof path, "%s-%llu.ppm", g_prefix, (unsigned long long)g_frame_no);
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		exit(1);
	}
	fprintf(f, "P6\n%u %u\n255\n", w, h);
	const uint8_t *row = data;
	for (unsigned y = 0; y < h; y++, row += pitch)
		for (unsigned x = 0; x < w; x++) {
			uint16_t p;
			memcpy(&p, row + 2 * x, 2);
			uint8_t rgb[3];
			if (g_fmt == RETRO_PIXEL_FORMAT_RGB565) {
				rgb[0] = (uint8_t)(((p >> 11) & 31) * 255 / 31);
				rgb[1] = (uint8_t)(((p >> 5) & 63) * 255 / 63);
				rgb[2] = (uint8_t)((p & 31) * 255 / 31);
			} else {
				rgb[0] = (uint8_t)(((p >> 10) & 31) * 255 / 31);
				rgb[1] = (uint8_t)(((p >> 5) & 31) * 255 / 31);
				rgb[2] = (uint8_t)((p & 31) * 255 / 31);
			}
			fwrite(rgb, 1, 3, f);
		}
	fclose(f);
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data)
		return;
	const uint8_t *row = data;
	/* SNES_CLIP: only the rows inside the core's picture buffer (1024 * 478
	 * bytes).  The core can announce a doubled pitch with an unchanged
	 * height for one frame; the rows below are then whatever follows the
	 * buffer in memory (test/cliphash.sh). */
	unsigned out = 0;
	for (unsigned y = 0; y < h; y++, row += pitch)
		if (g_clip && row + w * 2 > (const uint8_t *)data + 1024 * 478)
			out++;
		else
			g_video_hash = hash_v2(g_video_hash, row, w * 2);
	if (out)
		fprintf(stderr, "clip: frame %u: %ux%u pitch %u, %u rows outside the buffer\n",
			(unsigned)g_frame_no, w, h, (unsigned)pitch, out);
	for (unsigned i = 0; i < g_nwant; i++)
		if (g_want[i] == g_frame_no)
			write_ppm(data, w, h, pitch);
}

/* SNES_LOUD: "loud=N" at the end, the frames with a sample over 255 (test/hdmaport.sh) */
static int g_peak;

static void peak(int v)
{
	if (v > g_peak || -v > g_peak)
		g_peak = v < 0 ? -v : v;
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	peak(l);
	peak(r);
	g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	for (size_t i = 0; i < 2 * frames; i++)
		peak(d[i]);
	return frames;
}

static void input_poll_cb(void) {}

/* frogbench.c's input script */
static int g_nopad;
/* SNES_PAD=SPEC: frogbench --pad (bench/frogbench.c), same grammar. */
/* --pad=SPEC: scripted pad, up to 12 entries (id, period, on, phase). */
static struct { unsigned id, period, on, phase; } g_pad[12];
static unsigned g_npad;
static int g_pad_set;

static int parse_pad(const char *spec)
{
	static const char *const names[12] = { "B", "Y", "SELECT", "START", "UP", "DOWN",
					       "LEFT", "RIGHT", "A", "X", "L", "R" };
	const char *p = spec;

	g_pad_set = 1;
	while (*p) {
		char name[8];
		size_t n = strcspn(p, ":,");
		unsigned v[3] = { 1, 1, 0 }, k = 0, id;

		if (n == 0 || n >= sizeof name || g_npad >= 12)
			return -1;
		memcpy(name, p, n);
		name[n] = 0;
		for (id = 0; id < 12 && strcmp(name, names[id]); id++)
			;
		if (id == 12)
			return -1;
		p += n;
		while (*p == ':' && k < 3) {
			char *e;

			v[k++] = (unsigned)strtoul(p + 1, &e, 10);
			if (e == p + 1)
				return -1;
			p = e;
		}
		if (*p == ',')
			p++;
		else if (*p)
			return -1;
		if (!v[0])
			return -1;
		g_pad[g_npad].id = id;
		g_pad[g_npad].period = v[0];
		g_pad[g_npad].on = v[1];
		g_pad[g_npad].phase = v[2];
		g_npad++;
	}
	return 0;
}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD || (g_nopad && !g_pad_set))
		return 0; /* SNES_STATE: no input, as frogbench --state */
	uint64_t f = g_frame_no;
	if (g_pad_set) {
		for (unsigned i = 0; i < g_npad; i++)
			if (g_pad[i].id == id && f >= g_pad[i].phase &&
			    (f - g_pad[i].phase) % g_pad[i].period < g_pad[i].on)
				return 1;
		return 0;
	}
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
	g_clip = getenv("SNES_CLIP") != NULL;
	if (argc < 4) {
		fprintf(stderr, "usage: %s ROM FRAMES OUTPREFIX [F1,F2,...]\n", argv[0]);
		return 2;
	}
	unsigned frames = (unsigned)strtoul(argv[2], NULL, 10);
	g_prefix = argv[3];
	if (argc > 4) {
		char *s = argv[4];
		while (*s && g_nwant < 64) {
			g_want[g_nwant++] = (unsigned)strtoul(s, &s, 10);
			if (*s == ',')
				s++;
		}
	} else if (frames)
		g_want[g_nwant++] = frames - 1;

	FILE *f = fopen(argv[1], "rb");
	if (!f) {
		perror(argv[1]);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *buf = malloc(n > 0 ? (size_t)n : 1);
	if (!buf || fread(buf, 1, (size_t)n, f) != (size_t)n) {
		fprintf(stderr, "cannot read %s\n", argv[1]);
		return 1;
	}
	fclose(f);

	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = argv[1], .data = buf, .size = (size_t)n };
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	/* SNES_STATE=FILE: a raw retro_serialize payload (e.g. extracted from
	 * a player .sta A/B container), unserialized right after the load. */
	const char *pad = getenv("SNES_PAD");
	if (pad && *pad && parse_pad(pad) < 0) {
		fprintf(stderr, "bad SNES_PAD=%s\n", pad);
		return 2;
	}
	const char *st = getenv("SNES_STATE");
	if (st && *st) {
		g_nopad = 1;
		FILE *sf = fopen(st, "rb");
		long sn;
		void *sb;
		if (!sf || fseek(sf, 0, SEEK_END) || (sn = ftell(sf)) <= 0 ||
		    fseek(sf, 0, SEEK_SET) || !(sb = malloc((size_t)sn)) ||
		    fread(sb, 1, (size_t)sn, sf) != (size_t)sn ||
		    !retro_unserialize(sb, (size_t)sn)) {
			fprintf(stderr, "SNES_STATE %s: load failed\n", st);
			return 1;
		}
		fclose(sf);
		free(sb);
	}
	unsigned loud = 0;
	for (unsigned i = 0; i < frames; i++, g_frame_no++) {
		g_peak = 0;
		retro_run();
		loud += g_peak > 255;
	}
	if (getenv("SNES_LOUD"))
		printf("loud=%u\n", loud);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	/* SNES_SAVERAM: write all of the battery RAM the core reports, as a
	 * frontend does when it loads a save (test/guard.sh) */
	if (getenv("SNES_SAVERAM") && retro_get_memory_data(RETRO_MEMORY_SAVE_RAM))
		memset(retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), 0x3c,
		       retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
	retro_unload_game();
	retro_deinit();
	free(buf);
	return 0;
}
