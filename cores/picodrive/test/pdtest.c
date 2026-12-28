/* SPDX-License-Identifier: MIT
 *
 * pdtest: gate driver for the Frog2000 PicoDrive build (qemu-user).
 *
 * Linked like frogbench against one PicoDrive archive.  Runs a ROM for N
 * frames with frogbench's exact input script and environment, and writes:
 *   --vlog=FILE   one line per frame: "F video HASH" (per-frame hash_v2 of
 *                 the presented rows, same seed and word order as frogbench),
 *                 "F dupe" for video_cb(NULL) or "F none"; plus
 *                 "F state HASH MHASH" every --state-every=K frames (the
 *                 retro_serialize image hashed, then hashed again with
 *                 Pico.m.dirtyPal zeroed: emulation-state equality).
 *   --state-dump=N:FILE writes the retro_serialize image after frame N.
 *   --frame-dump=N:FILE writes frame N as presented: "W H PITCH\n" then
 *                 the rows (W*bpp bytes each), or nothing for a dupe.
 *   --audio=FILE  every audio frame the core produced, raw s16le L,R.
 *   --avskip=K[:P] answer RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE with 2
 *                 (audio only, video off) on frames f with f % K == P, else 3;
 *   --avpattern=STR answer it from STR cycled over the frames: 'r' 3
 *                 (render), 's' 2 (skip), e.g. "rss" skips 2 of every 3;
 *   --avall       answer it with 3 on every frame;
 *                 without either, the call is unsupported (as in frogbench).
 *   --opt k=v     core option, as frogbench.
 *   --nohash      no hashing in the callbacks (instruction-cost runs, as
 *                 frogbench --nohash).
 * stdout ends with frogbench's summary lines: "hash=v2 video_hash=..
 * audio_hash=.." over all frames (identical to frogbench --warmup=0
 * --frames=N for the same archive and options), "frames=", "audio_frames=",
 * "rendered=", "duped=".
 */
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "libretro.h"

#define MAX_OPTS 32
static struct { const char *key; const char *value; } g_opts[MAX_OPTS];
static unsigned g_nopts;
static uint64_t g_frame_no;
static uint64_t g_video_hash = 1469598103934665603ULL;
static uint64_t g_audio_hash = 1469598103934665603ULL;
static uint64_t g_audio_frames;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
static FILE *g_vlog, *g_audio;
static int g_av_mode;		/* 0 unsupported, 1 all, 2 skip pattern, 3 string pattern */
static unsigned g_av_k = 3, g_av_p = 2;
static const char *g_av_pat;	/* --avpattern: 'r' render, 's' skip, cycled */
static unsigned g_av_queries;
static int g_frame_state;	/* 0 none, 1 video, 2 dupe */
static uint64_t g_frame_vhash;
static int g_nohash;		/* --nohash: callbacks do no hashing (cost runs) */
static unsigned long g_rendered, g_duped;
static unsigned g_fdump_at = ~0u;
static const char *g_fdump;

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
		*(const char **)data = ".";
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
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		g_av_queries++;
		if (g_av_mode == 0)
			return false;
		if (data) {
			int v = 3;
			if ((g_av_mode == 2 && g_frame_no % g_av_k == g_av_p) ||
			    (g_av_mode == 3 && g_av_pat[g_frame_no % strlen(g_av_pat)] == 's'))
				v = 2;
			*(int *)data = v;
		}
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
	if (!data) {
		g_frame_state = 2;
		return;
	}
	size_t bpp = g_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	const uint8_t *row = data;
	g_frame_state = 1;
	if (g_fdump && g_frame_no == g_fdump_at) {
		FILE *f = fopen(g_fdump, "wb");
		if (f) {
			fprintf(f, "%u %u %u\n", w, h, (unsigned)pitch);
			for (unsigned y = 0; y < h; y++)
				fwrite(row + y * pitch, bpp, w, f);
			fclose(f);
		}
	}
	if (g_nohash)
		return;
	uint64_t hv = g_video_hash, hf = 1469598103934665603ULL;
	for (unsigned y = 0; y < h; y++, row += pitch) {
		hv = hash_v2(hv, row, w * bpp);
		hf = hash_v2(hf, row, w * bpp);
	}
	g_video_hash = hv;
	g_frame_vhash = hf ^ ((uint64_t)w << 48) ^ ((uint64_t)h << 32);
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	g_audio_frames++;
	g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
	if (g_audio)
		fwrite(s, 2, 2, g_audio);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_audio_frames += frames;
	if (!g_nohash)
		g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	if (g_audio)
		fwrite(d, 4, frames, g_audio);
	return frames;
}

static void input_poll_cb(void) {}

/* frogbench.c's input script, unchanged. */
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

/* Zero Pico.m.dirtyPal in a PicoDrive savestate image ("PicoSEXT", s32
 * version, then chunks: u8 id, s32le length, data; pico/state.c): byte 6
 * of CHUNK_MISC (id 7, struct PicoMisc).  It is the renderer's "rebuild
 * the palette cache" flag, which a frame without line rendering leaves
 * set; the second state hash ignores it (see test/gate.sh, gate E). */
static void mask_dirtypal(uint8_t *img, size_t n)
{
	size_t p = 12;
	while (p + 5 <= n) {
		uint32_t len = img[p + 1] | img[p + 2] << 8 | img[p + 3] << 16 | (uint32_t)img[p + 4] << 24;
		if ((img[p] == 0 && len == 0) || len > n - p - 5)
			return;
		if (img[p] == 7 && len > 6)
			img[p + 5 + 6] = 0;
		p += 5 + len;
	}
}

int main(int argc, char **argv)
{
	unsigned frames = 1500, state_every = 0, dump_at = ~0u;
	const char *rom = NULL, *vlog = NULL, *audio = NULL, *dump = NULL;

	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strncmp(a, "--frames=", 9))
			frames = (unsigned)strtoul(a + 9, NULL, 10);
		else if (!strncmp(a, "--vlog=", 7))
			vlog = a + 7;
		else if (!strncmp(a, "--audio=", 8))
			audio = a + 8;
		else if (!strncmp(a, "--state-every=", 14))
			state_every = (unsigned)strtoul(a + 14, NULL, 10);
		else if (!strncmp(a, "--state-dump=", 13)) {
			char *e;
			dump_at = (unsigned)strtoul(a + 13, &e, 10);
			if (*e != ':') {
				fprintf(stderr, "bad --state-dump\n");
				return 2;
			}
			dump = e + 1;
		} else if (!strncmp(a, "--frame-dump=", 13)) {
			char *e;
			g_fdump_at = (unsigned)strtoul(a + 13, &e, 10);
			if (*e != ':') {
				fprintf(stderr, "bad --frame-dump\n");
				return 2;
			}
			g_fdump = e + 1;
		} else if (!strcmp(a, "--nohash"))
			g_nohash = 1;
		else if (!strcmp(a, "--avall"))
			g_av_mode = 1;
		else if (!strncmp(a, "--avskip=", 9)) {
			char *e;
			g_av_mode = 2;
			g_av_k = (unsigned)strtoul(a + 9, &e, 10);
			g_av_p = *e == ':' ? (unsigned)strtoul(e + 1, NULL, 10) : g_av_k - 1;
			if (g_av_k < 2 || g_av_p >= g_av_k) {
				fprintf(stderr, "bad --avskip\n");
				return 2;
			}
		} else if (!strncmp(a, "--avpattern=", 12)) {
			g_av_mode = 3;
			g_av_pat = a + 12;
			if (!*g_av_pat || strspn(g_av_pat, "rs") != strlen(g_av_pat)) {
				fprintf(stderr, "bad --avpattern\n");
				return 2;
			}
		} else if (!strcmp(a, "--opt") && i + 1 < argc && g_nopts < MAX_OPTS) {
			char *kv = argv[++i], *eq = strchr(kv, '=');
			if (!eq) {
				fprintf(stderr, "bad --opt %s\n", kv);
				return 2;
			}
			*eq = 0;
			g_opts[g_nopts].key = kv;
			g_opts[g_nopts++].value = eq + 1;
		} else if (a[0] != '-')
			rom = a;
		else {
			fprintf(stderr, "unknown argument %s\n", a);
			return 2;
		}
	}
	if (!rom) {
		fprintf(stderr, "usage: %s ROM [--frames=N] [--opt k=v]... [--vlog=F] "
			"[--audio=F] [--state-every=K] [--state-dump=N:F] [--frame-dump=N:F]\n"
			"       [--nohash]\n"
			"       [--avall | --avskip=K[:P] | --avpattern=[rs]+]\n", argv[0]);
		return 2;
	}
	if (vlog && !(g_vlog = fopen(vlog, "w")))
		return perror(vlog), 1;
	if (audio && !(g_audio = fopen(audio, "wb")))
		return perror(audio), 1;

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
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	size_t ssize = retro_serialize_size();
	void *sbuf = state_every || dump ? malloc(ssize) : NULL;

	for (unsigned i = 0; i < frames; i++, g_frame_no++) {
		g_frame_state = 0;
		retro_run();
		if (g_frame_state == 1)
			g_rendered++;
		else if (g_frame_state == 2)
			g_duped++;
		if (g_vlog) {
			if (g_frame_state == 1)
				fprintf(g_vlog, "%u video %016llx\n", i, (unsigned long long)g_frame_vhash);
			else
				fprintf(g_vlog, "%u %s\n", i, g_frame_state ? "dupe" : "none");
			if (state_every && (i + 1) % state_every == 0) {
				memset(sbuf, 0, ssize);
				if (!retro_serialize(sbuf, ssize))
					fprintf(g_vlog, "%u state FAIL\n", i);
				else {
					uint64_t h = hash_v2(1469598103934665603ULL, sbuf, ssize);
					mask_dirtypal(sbuf, ssize);
					fprintf(g_vlog, "%u state %016llx %016llx\n", i, (unsigned long long)h,
						(unsigned long long)hash_v2(1469598103934665603ULL, sbuf, ssize));
				}
			}
		}
		if (dump && i == dump_at) {
			FILE *f = fopen(dump, "wb");
			memset(sbuf, 0, ssize);
			if (!f || !retro_serialize(sbuf, ssize) || fwrite(sbuf, 1, ssize, f) != ssize)
				return perror(dump), 1;
			fclose(f);
		}
	}
	printf("core=%s %s\n", si.library_name, si.library_version);
	printf("rom=%s frames=%u audio_frames=%llu rendered=%lu duped=%lu av_queries=%u\n", rom,
	       frames, (unsigned long long)g_audio_frames, g_rendered, g_duped, g_av_queries);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	retro_unload_game();
	retro_deinit();
	if (g_vlog)
		fclose(g_vlog);
	if (g_audio)
		fclose(g_audio);
	free(sbuf);
	return 0;
}
