/* SPDX-License-Identifier: MIT
 *
 * statedet: save-state determinism driver for Snes9x 2005 (docs/design.md §7.1).
 * Headless libretro host with frogbench's scripted joypad, linked against a
 * core archive by test/determinism.sh and run under qemu-user.
 *
 *   statedet save ROM F K FILE
 *     runs frames 0..F-1, serialises to FILE (state S), runs frames F..F+K-1
 *     and prints the hashes of that window as "A ...".  Then loads S back
 *     into the same (dirty) instance, runs frames F..F+K-1 again and prints
 *     "C ...".
 *   statedet load ROM F K FILE [SHIFT [GAP]]
 *     a fresh process (fresh core instance): optionally moves the heap and
 *     the mmap area by SHIFT bytes first (so every malloc'd core buffer sits
 *     at a different address, as when the device's player loads a state
 *     written by an earlier run), loads the ROM, loads S, prints whether
 *     serialising again at once gives S byte for byte ("roundtrip"), runs
 *     frames F..F+K-1 and prints "B ...".
 *     GAP=1 changes the buffers' positions *relative to each other*: the
 *     binary is linked with --wrap=malloc,--wrap=calloc, and every
 *     allocation of 64 KiB or more is then preceded by a leaked filler of
 *     a size that differs from one allocation to the next (and a page
 *     mapping), so WRAM, SRAM, VRAM, the ROM buffer, ... are no longer at
 *     the saving process's distances from each other, as on the device,
 *     where every allocation is its own NOMMU mapping.  A pointer that is
 *     stored relative to the wrong buffer (e.g. a PCBase below SRAM that
 *     happens to fall inside WRAM) then breaks the loaded run.  SHIFT alone
 *     moves every buffer by the same amount and cannot show that.
 *
 * Each "A/B/C" line carries four 64-bit hashes of the K-frame window:
 *   v  every presented frame (frogbench's hash_v2 over the rows),
 *   a  every audio sample,
 *   m  the core's RAM after the window: 128 KiB SRAM (Snes9x 2005 always
 *      allocates 128 KiB; GSU RAM lives there), 128 KiB WRAM, 64 KiB VRAM,
 *   s  retro_serialize() after the window (the whole saved state).
 * determinism.sh requires A == B == C.  "size" lines report
 * retro_serialize_size() after load, at F and after the window (must not
 * change for a ROM).  Frame numbers continue at F after a load, so the
 * input script sees the same frames.
 */
#define _DEFAULT_SOURCE
#define _POSIX_C_SOURCE 200809L
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

#include "libretro.h"

static uint64_t g_frame_no;

/* GAP: see the header.  Pass-through unless g_gap is set. */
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
static uint64_t g_vh, g_ah;
#define H0 1469598103934665603ULL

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
	for (unsigned y = 0; y < h; y++, row += pitch)
		g_vh = hash_v2(g_vh, row, w * 2);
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

/* frogbench.c's input script */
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
	fprintf(stderr, "statedet: %s\n", m);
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

static void start(const char *rom)
{
	size_t n;
	g_rom = read_file(rom, &n);
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	retro_init();
	struct retro_game_info gi = { .path = rom, .data = g_rom, .size = n };
	if (!retro_load_game(&gi))
		die("retro_load_game failed");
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

static uint64_t state_hash(size_t sz)
{
	void *b = calloc(1, sz ? sz : 1);
	if (!b || !retro_serialize(b, sz))
		die("retro_serialize failed");
	uint64_t h = hash_v2(H0, b, sz);
	free(b);
	return h;
}

/* run frames F..F+K-1 and print "<tag> v=.. a=.. m=.. s=.." */
static void window(const char *tag, unsigned F, unsigned K, size_t sz)
{
	g_vh = g_ah = H0;
	g_frame_no = F;
	for (unsigned i = 0; i < K; i++, g_frame_no++)
		retro_run();
	printf("%s v=%016llx a=%016llx m=%016llx s=%016llx\n", tag, (unsigned long long)g_vh,
	       (unsigned long long)g_ah, (unsigned long long)mem_hash(),
	       (unsigned long long)state_hash(sz));
}

int main(int argc, char **argv)
{
	if (argc < 6 || (strcmp(argv[1], "save") && strcmp(argv[1], "load"))) {
		fprintf(stderr, "usage: %s save|load ROM F K FILE [SHIFT [GAP]]\n", argv[0]);
		return 2;
	}
	bool save = !strcmp(argv[1], "save");
	unsigned F = (unsigned)strtoul(argv[3], NULL, 10);
	unsigned K = (unsigned)strtoul(argv[4], NULL, 10);
	const char *file = argv[5];

	if (!save && argc > 6) {
		/* move the brk heap and the mmap area: the pads stay allocated */
		size_t shift = (size_t)strtoul(argv[6], NULL, 0);
		if (shift) {
			volatile char *small = malloc(shift & 0xffff ? shift & 0xffff : 16);
			void *big = mmap(NULL, (shift + 4095) & ~(size_t)4095, PROT_READ | PROT_WRITE,
					 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
			if (!small || big == MAP_FAILED)
				die("shift allocation failed");
			small[0] = 1;
			printf("shift=%zu brk_pad=%p mmap_pad=%p\n", shift, (void *)small, big);
		}
	}
	if (!save && argc > 7 && atoi(argv[7]))
		g_gap = 1;
	start(argv[2]);
	g_gap = 0;
	size_t sz0 = retro_serialize_size();

	if (save) {
		g_frame_no = 0;
		g_vh = g_ah = H0;
		for (unsigned i = 0; i < F; i++, g_frame_no++)
			retro_run();
		size_t szF = retro_serialize_size();
		void *st = calloc(1, szF);
		if (!st || !retro_serialize(st, szF))
			die("retro_serialize failed");
		FILE *f = fopen(file, "wb");
		if (!f || fwrite(st, 1, szF, f) != szF || fclose(f))
			die("cannot write state");
		printf("prefix v=%016llx a=%016llx\n", (unsigned long long)g_vh, (unsigned long long)g_ah);
		window("A", F, K, szF);
		size_t szE = retro_serialize_size();
		printf("size load=%zu F=%zu end=%zu %s\n", sz0, szF, szE,
		       sz0 == szF && szF == szE ? "const" : "CHANGED");
		if (!retro_unserialize(st, szF))
			die("retro_unserialize (dirty) failed");
		window("C", F, K, szF);
		free(st);
	} else {
		size_t n;
		void *st = read_file(file, &n);
		printf("size load=%zu file=%zu %s\n", sz0, n, sz0 == n ? "same" : "DIFFERENT");
		if (!retro_unserialize(st, n))
			die("retro_unserialize (fresh) failed");
		void *rt = calloc(1, n);
		if (!rt || !retro_serialize(rt, n))
			die("retro_serialize failed");
		size_t i = 0;
		while (i < n && ((uint8_t *)rt)[i] == ((uint8_t *)st)[i])
			i++;
		if (i == n)
			printf("roundtrip same\n");
		else {
			size_t d = 0;
			for (size_t j = i; j < n; j++)
				d += ((uint8_t *)rt)[j] != ((uint8_t *)st)[j];
			printf("roundtrip DIFF first=%zu bytes=%zu\n", i, d);
		}
		free(rt);
		window("B", F, K, n);
		free(st);
	}
	retro_unload_game();
	retro_deinit();
	free(g_rom);
	return 0;
}
