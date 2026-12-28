/* SPDX-License-Identifier: MIT
 *
 * vfstate: adversarial save-state checks for Snes9x 2005 (verifier's
 * complement to statedet.c; same libretro host, joypad script and hashes).
 *
 *   vfstate pure  ROM F K          run 0..F+K-1, never serialising; print
 *                                  "P v a m" for frames F..F+K-1
 *   vfstate save  ROM F K          run 0..F-1, retro_serialize (discarded),
 *                                  run F..F+K-1; print "S v a m"
 *                                  (save-and-continue must equal pure)
 *   vfstate every ROM F K          run 0..F-1, then for every frame of the
 *                                  window: serialise, unserialise into the
 *                                  same instance, run one frame; "E v a m"
 *   vfstate fresh ROM F K          run 0..F-1, then for every frame of the
 *                                  window: serialise, tear the core down,
 *                                  start a new core instance (new buffers),
 *                                  load the state, run one frame; "R v a m"
 *   vfstate dump  ROM F K DIR [STATE]  write each frame of the window as raw
 *                                  RGB565 DIR/fNNNNN.raw (+ .hdr), after
 *                                  optionally loading STATE at F
 *   vfstate dumpfresh ROM F K DIR STATE   the same in a fresh instance
 *                                  (frames 0..F-1 are not run)
 *   vfstate loadat ROM F K STATE    fresh instance: load STATE at F, run
 *                                  F..F+K-1, print "L v a m".  With VF_GAP=1
 *                                  the core's buffers are laid out
 *                                  differently from the saving process: built
 *                                  with -DVF_WRAP -Wl,--wrap=malloc,--wrap=calloc,
 *                                  every allocation of 64 KiB or more is
 *                                  preceded by a leaked 4 KiB filler, so RAM,
 *                                  SRAM, VRAM, ... are no longer adjacent, as
 *                                  after a reboot on the device, where every
 *                                  allocation is its own NOMMU mapping
 *   vfstate savef ROM F STATE      run 0..F-1 and write the state to STATE
 * All of pure/save/every/fresh must print the same v/a/m.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libretro.h"

static uint64_t g_frame_no;
#ifdef VF_WRAP
static int g_gap;
void *__real_malloc(size_t n);
void *__real_calloc(size_t c, size_t n);
void *__wrap_malloc(size_t n);
void *__wrap_calloc(size_t c, size_t n);
void *__wrap_malloc(size_t n)
{
	if (g_gap && n >= 0x10000)
		(void)__real_malloc(0x1000);
	return __real_malloc(n);
}
void *__wrap_calloc(size_t c, size_t n)
{
	if (g_gap && c * n >= 0x10000)
		(void)__real_malloc(0x1000);
	return __real_calloc(c, n);
}
#endif
static uint64_t g_vh, g_ah;
static const char *g_dump;
#define H0 1469598103934665603ULL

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

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (!data)
		return;
	const uint8_t *row = data;
	FILE *f = NULL;
	if (g_dump) {
		char p[512];
		snprintf(p, sizeof p, "%s/f%05llu.raw", g_dump, (unsigned long long)g_frame_no);
		f = fopen(p, "wb");
		snprintf(p, sizeof p, "%s/f%05llu.hdr", g_dump, (unsigned long long)g_frame_no);
		FILE *hf = fopen(p, "w");
		if (hf) {
			fprintf(hf, "%u %u\n", w, h);
			fclose(hf);
		}
	}
	for (unsigned y = 0; y < h; y++, row += pitch) {
		g_vh = hash_v2(g_vh, row, w * 2);
		if (f)
			fwrite(row, 1, w * 2, f);
	}
	if (f)
		fclose(f);
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	g_ah = hash_v2(g_ah, s, sizeof s);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_ah = hash_v2(g_ah, d, frames * 4);
	return frames;
}

static void input_poll_cb(void) {}

static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id)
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

static void die(const char *m)
{
	fprintf(stderr, "vfstate: %s\n", m);
	exit(2);
}

static void *read_file(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	if (!f) {
		perror(path);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	long l = ftell(f);
	fseek(f, 0, SEEK_SET);
	void *buf = malloc(l > 0 ? (size_t)l : 1);
	if (!buf || fread(buf, 1, (size_t)l, f) != (size_t)l)
		die("cannot read file");
	fclose(f);
	*n = (size_t)l;
	return buf;
}

static void *g_rom;
static size_t g_romn;
static const char *g_path;

static void start(void)
{
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = g_path, .data = g_rom, .size = g_romn };
	if (!retro_load_game(&gi))
		die("retro_load_game failed");
}

static void stop(void)
{
	if (getenv("VF_ADDR"))
		fprintf(stderr, "RAM=%p SRAM=%p\n", retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM),
			retro_get_memory_data(RETRO_MEMORY_SAVE_RAM));
	retro_unload_game();
	retro_deinit();
}

static uint64_t mem_hash(void)
{
	static const struct { unsigned id; size_t n; } r[] = {
		{ RETRO_MEMORY_SAVE_RAM, 0x20000 },
		{ RETRO_MEMORY_SYSTEM_RAM, 0x20000 },
		{ RETRO_MEMORY_VIDEO_RAM, 0x10000 },
	};
	uint64_t h = H0;
	for (unsigned i = 0; i < 3; i++) {
		const void *p = retro_get_memory_data(r[i].id);
		if (p)
			h = hash_v2(h, p, r[i].n);
	}
	return h;
}

static void *snap(size_t *n)
{
	*n = retro_serialize_size();
	void *b = calloc(1, *n);
	if (!b || !retro_serialize(b, *n))
		die("retro_serialize failed");
	return b;
}

int main(int argc, char **argv)
{
	if (argc < 4)
		die("usage: vfstate pure|save|every|fresh|dump|savef ROM F [K] ...");
	const char *mode = argv[1];
	g_path = argv[2];
	g_rom = read_file(g_path, &g_romn);
	unsigned F = (unsigned)strtoul(argv[3], NULL, 10);
	unsigned K = argc > 4 ? (unsigned)strtoul(argv[4], NULL, 10) : 0;
#ifdef VF_WRAP
	if (!strcmp(mode, "loadat") && getenv("VF_GAP"))
		g_gap = 1;
#endif
	start();
	g_frame_no = 0;
	if (!strcmp(mode, "dumpfresh") || !strcmp(mode, "loadat")) /* fresh instance: load at F without running 0..F-1 */
		g_frame_no = F;
	else
		for (unsigned i = 0; i < F; i++, g_frame_no++)
			retro_run();
	if (!strcmp(mode, "savef")) {
		size_t n;
		void *b = snap(&n);
		FILE *f = fopen(argv[4], "wb");
		if (!f || fwrite(b, 1, n, f) != n || fclose(f))
			die("cannot write state");
		return 0;
	}
	g_vh = g_ah = H0;
	char tag = 'P';
	if (!strcmp(mode, "pure")) {
		for (unsigned i = 0; i < K; i++, g_frame_no++)
			retro_run();
	} else if (!strcmp(mode, "save")) {
		tag = 'S';
		size_t n;
		free(snap(&n));
		for (unsigned i = 0; i < K; i++, g_frame_no++)
			retro_run();
	} else if (!strcmp(mode, "every")) {
		tag = 'E';
		for (unsigned i = 0; i < K; i++, g_frame_no++) {
			size_t n;
			void *b = snap(&n);
			if (!retro_unserialize(b, n))
				die("retro_unserialize failed");
			free(b);
			retro_run();
		}
	} else if (!strcmp(mode, "fresh")) {
		tag = 'R';
		void *pad = NULL;
		for (unsigned i = 0; i < K; i++, g_frame_no++) {
			size_t n;
			void *b = snap(&n);
			stop();
			/* move the heap a little each time so buffers land elsewhere */
			free(pad);
			pad = malloc(4096 + 4096 * (i % 7));
			start();
			if (!retro_unserialize(b, n))
				die("retro_unserialize (fresh) failed");
			free(b);
			retro_run();
		}
	} else if (!strcmp(mode, "loadat")) {
		tag = 'L';
		size_t n;
		void *b = read_file(argv[5], &n);
		if (!retro_unserialize(b, n))
			die("retro_unserialize failed");
		free(b);
		for (unsigned i = 0; i < K; i++, g_frame_no++)
			retro_run();
	} else if (!strcmp(mode, "dump") || !strcmp(mode, "dumpfresh")) {
		tag = 'D';
		if (argc > 6) {
			size_t n;
			void *b = read_file(argv[6], &n);
			if (!retro_unserialize(b, n))
				die("retro_unserialize failed");
			free(b);
		}
		g_dump = argv[5];
		for (unsigned i = 0; i < K; i++, g_frame_no++)
			retro_run();
	} else
		die("bad mode");
	printf("%c v=%016llx a=%016llx m=%016llx\n", tag, (unsigned long long)g_vh,
	       (unsigned long long)g_ah, (unsigned long long)mem_hash());
	stop();
	return 0;
}
