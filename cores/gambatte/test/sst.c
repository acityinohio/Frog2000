/* SPDX-License-Identifier: MIT
 *
 * sst: scripted libretro host for the Gambatte state/reset gates (qemu-user).
 * Environment answers, scripted joypad and hash_v2 are gbdump.c's.
 *
 *   sst ROM [--opt key=value]... [--stack BYTE] [--clock SECONDS] CMD...
 *   CMD: run:N  save:FILE  load:FILE  snap  restore  reset  audio:FILE  hashreset
 * Prints state_size= per save/snap, then frames=, audio_frames= and the
 * "hash=v2 video_hash=.. audio_hash=.." line.  Used by xgates.sh and stgate.sh.
 * --stack fills the free part of the stack with BYTE before the game is loaded
 * and before every command: what the core leaves unset then depends on it.
 * --clock is the time the game sees (link with -Wl,--wrap=time).
 */
#define _POSIX_C_SOURCE 200809L
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "libretro.h"

#define MAX_OPTS 32

static struct { const char *key; const char *value; } g_opts[MAX_OPTS];
static unsigned g_nopts;
static const char *g_system_dir = ".";
static uint64_t g_frame_no;
static uint64_t g_video_hash = 1469598103934665603ULL;
static uint64_t g_audio_hash = 1469598103934665603ULL;
static uint64_t g_frame_hash;
static uint64_t g_audio_frames;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static FILE *g_audio_out;
static int g_stack = -1;
static long g_clock = -1;

time_t __real_time(time_t *t) __attribute__((weak));
time_t __wrap_time(time_t *t);
time_t __wrap_time(time_t *t)
{
	if (g_clock < 0)
		return __real_time(t);
	if (t)
		*t = g_clock;
	return g_clock;
}

/* 32 KiB below main: more than any call of the core uses. */
static void __attribute__((noinline)) fill_stack(void)
{
	volatile unsigned char room[32768];
	if (g_stack >= 0)
		for (size_t i = 0; i < sizeof room; i++)
			room[i] = (unsigned char)g_stack;
}

/* frogbench.c hash_v2, verbatim. */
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

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;
	if (level < RETRO_LOG_WARN)
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

static bool env_cb(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = log_cb;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		g_fmt = *(const enum retro_pixel_format *)data;
		return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = g_system_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		for (unsigned i = 0; i < g_nopts; i++)
			if (!strcmp(v->key, g_opts[i].key)) {
				v->value = g_opts[i].value;
				return true;
			}
		v->value = NULL;
		return false;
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

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data)
		return;
	size_t bpp = g_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	const uint8_t *row = data;
	uint64_t hv = g_video_hash, hf = 1469598103934665603ULL;
	for (unsigned y = 0; y < h; y++, row += pitch) {
		hv = hash_v2(hv, row, w * bpp);
		hf = hash_v2(hf, row, w * bpp);
	}
	g_video_hash = hv;
	g_frame_hash = hf;
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	g_audio_frames++;
	g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
	if (g_audio_out)
		fwrite(s, sizeof s, 1, g_audio_out);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_audio_frames += frames;
	g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	if (g_audio_out)
		fwrite(d, 4, frames, g_audio_out);
	return frames;
}

static void input_poll_cb(void) {}

/* frogbench.c's scripted joypad, verbatim. */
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

static void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen(path, "rb");
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *buf = malloc(n > 0 ? (size_t)n : 1);
	if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
		free(buf);
		buf = NULL;
	}
	fclose(f);
	*size = (size_t)n;
	return buf;
}


int main(int argc, char **argv)
{
	const char *rom = NULL;
	int first_cmd = argc;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "--opt") && i + 1 < argc && g_nopts < MAX_OPTS) {
			char *kv = argv[++i], *eq = strchr(kv, '=');
			if (!eq) return 2;
			*eq = 0; g_opts[g_nopts].key = kv; g_opts[g_nopts++].value = eq + 1;
		} else if (!strcmp(argv[i], "--stack") && i + 1 < argc) g_stack = (int)strtoul(argv[++i], NULL, 0) & 0xff;
		else if (!strcmp(argv[i], "--clock") && i + 1 < argc) g_clock = strtol(argv[++i], NULL, 0);
		else if (!rom) rom = argv[i];
		else { first_cmd = i; break; }
	}
	if (!rom) return 2;
	struct retro_system_info si = { 0 };
	retro_get_system_info(&si);
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = rom };
	size_t size = 0;
	void *data = read_file(rom, &size);
	if (!data) return 1;
	gi.data = data; gi.size = size;
	fill_stack();
	if (!retro_load_game(&gi)) { fprintf(stderr, "load failed\n"); return 1; }
	void *snap = NULL; size_t snapn = 0;
	unsigned long frames = 0;
	for (int i = first_cmd; i < argc; i++) {
		const char *c = argv[i];
		fill_stack();
		if (!strncmp(c, "run:", 4)) {
			unsigned long n = strtoul(c + 4, NULL, 10);
			for (unsigned long k = 0; k < n; k++, g_frame_no++, frames++) retro_run();
		} else if (!strncmp(c, "save:", 5) || !strcmp(c, "snap")) {
			size_t n = retro_serialize_size();
			void *b = malloc(n);
			fill_stack();
			if (!b || !retro_serialize(b, n)) { fprintf(stderr, "serialize failed\n"); return 1; }
			if (c[0] == 's' && c[1] == 'a') {
				FILE *f = fopen(c + 5, "wb"); fwrite(b, 1, n, f); fclose(f); free(b);
			} else { free(snap); snap = b; snapn = n; }
			printf("state_size=%zu\n", n);
		} else if (!strncmp(c, "load:", 5) || !strcmp(c, "restore")) {
			void *b = snap; size_t n = snapn;
			if (c[0] == 'l') { b = read_file(c + 5, &n); if (!b) return 1; }
			if (!retro_unserialize(b, n)) { fprintf(stderr, "unserialize failed\n"); return 1; }
			if (c[0] == 'l') free(b);
		} else if (!strcmp(c, "reset")) {
			retro_reset();
		} else if (!strncmp(c, "audio:", 6)) {
			if (g_audio_out) fclose(g_audio_out);
			g_audio_out = fopen(c + 6, "wb");
		} else if (!strcmp(c, "hashreset")) {
			g_video_hash = g_audio_hash = 1469598103934665603ULL;
		} else { fprintf(stderr, "bad cmd %s\n", c); return 2; }
	}
	if (g_audio_out) fclose(g_audio_out);
	printf("frames=%lu audio_frames=%llu\n", frames, (unsigned long long)g_audio_frames);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	retro_unload_game();
	retro_deinit();
	return 0;
}
