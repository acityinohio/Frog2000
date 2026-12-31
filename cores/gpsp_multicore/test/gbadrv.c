/* SPDX-License-Identifier: MIT
 *
 * gbadrv: qemu-user test driver for the GBA gates (cores/gpsp_multicore).
 *
 * The same host as frogbench.c (same core options, same scripted joypad, same
 * "v2" video/audio hash), statically linked against one core archive, plus
 * what the gates need and frogbench lacks:
 *
 *   gbadrv ROM [--warmup=W] [--frames=N] [--system=DIR] [--save=DIR] [--opt k=v]...
 *              [--hash-from=K] [--input-shift=D[@F]] [--trace=FILE]
 *              [--ppm=PATH] [--ppm-at=F1,F2,...] [--ppm-dir=DIR] [--audio-raw=FILE]
 *              [--tc-scan]
 *
 *   Runs W+N frames (frame numbers 0..W+N-1).
 *   --system=DIR    RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY (gba_bios.bin),
 *   --save=DIR      ..._GET_SAVE_DIRECTORY (gpSP's <rom>.sav); both default
 *                   to ".".  The gates pass fresh empty directories, so no
 *                   run reads a file another run wrote.
 *   --hash-from=K   hash only frames >= K (default 0: then video_hash and
 *                   audio_hash equal frogbench's for the same W, N).
 *   --input-shift=D[@F]  frames >= F (default 0) read the joypad script at
 *                   frame number + D.  A core without the 360-frame splash
 *                   (G1) run with --input-shift=360@F0 sees the same input as
 *                   the splash core does 360 frames later.
 *   --trace=FILE    one line per frame: "frame video audio samples", hashes
 *                   of that frame alone (locates the first divergence).
 *   --ppm=PATH      writes the last presented frame as binary PPM (P6).
 *   --ppm-at=...    also writes frame F (after it ran) to DIR/frame-F.ppm.
 *   --audio-raw=FILE   every audio sample of the run (all frames, s16le
 *                   stereo), for comparing streams whose per-frame read-out
 *                   differs (the splash shifts the audio accumulator phase).
 *   --tc-scan       after every frame, scans the code gpSP emitted into its
 *                   ROM and RAM translation caches for instructions the
 *                   HC15xx lacks (seb, seh, wsbh, rotr, rotrv, rdhwr, synci,
 *                   other SPECIAL3, jr.hb/jalr.hb, COP1) and for ext and ins
 *                   behind which it can go wrong (kind "mixup"), and prints
 *                   "tc_scan forbidden=N live_words= ext= ins= [kind=n...]":
 *                   N distinct (address, word) sightings over the run (G3(d)
 *                   wants 0), the first 16 as "tc_forbidden KIND addr= word=";
 *                   ext/ins (allowed on the HC15xx) are counted in the caches
 *                   as they are at exit.  The ROM cache is scanned from the
 *                   previous frame's end point; it is rescanned whole when
 *                   its pointer moved back, when the words at its
 *                   watermark or just below the previous end point changed
 *                   (a flush and regrowth within one frame), every 64
 *                   frames and after the last frame.  The RAM cache is
 *                   rescanned whole every frame.  Code that exists only
 *                   between two scans is not seen here (the icoh plugin
 *                   scans every cacheflushed range).
 *
 * Prints core=, rom=, warmup=, "hash=v2 video_hash= audio_hash=" (frames
 * >= K), "final_frame WxH hash=" (the last presented frame alone),
 * "guest_time=T" (time(NULL) at start: the gates pin the guest clock to 0,
 * see tools/qemu-hc15xx), "tc rom=A ram=A watermark=N" (where the
 * translation caches are, for the icoh plugin's report) and, if the archive
 * exports frogcore_stats(), "core_stats ...".
 */
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "libretro.h"

/* Optional per-core counters (docs/design.md §7). */
const char *frogcore_stats(void) __attribute__((weak));

#define MAX_OPTS 32
#define MAX_PPM_AT 64
#define HASH_SEED 1469598103934665603ULL

static struct { const char *key; const char *value; } g_opts[MAX_OPTS];
static unsigned g_nopts;
static const char *g_system_dir = ".", *g_save_dir = ".";
static uint64_t g_frame_no, g_hash_from, g_shift_from;
static unsigned g_shift;
static uint64_t g_video_hash = HASH_SEED, g_audio_hash = HASH_SEED;
static uint64_t g_fv, g_fa, g_fsamples; /* per-frame hashes for --trace */
static uint64_t g_audio_frames;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;
/* Copy of the last presented frame, packed (pitch = w * bpp). */
static uint8_t *g_last;
static size_t g_last_cap;
static unsigned g_last_w, g_last_h, g_last_bpp;
static bool g_keep_frame;
static FILE *g_raw;

/* frogbench.c's "v2" hash: two 32-bit multiply-xor lanes over 32-bit words. */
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

/* Identical answers to frogbench.c's env_cb. */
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
		*(const char **)data = g_system_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = g_save_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		for (unsigned i = 0; i < g_nopts; i++)
			if (!strcmp(v->key, g_opts[i].key)) {
				v->value = g_opts[i].value;
				return true;
			}
		static const char *const frontend_opts[][2] = {
			{ "gpsp_drc", "enabled" },
			{ "gpsp_sound_rate", "32768" },
			{ "gpsp_frameskip", "disabled" },
			{ "fceumm_sndvolume", "100" },
			{ "fceumm_sndrate_hint", "44KHz" },
		};
		for (unsigned i = 0; i < sizeof(frontend_opts) / sizeof(frontend_opts[0]); i++)
			if (!strcmp(v->key, frontend_opts[i][0])) {
				v->value = frontend_opts[i][1];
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
	bool hashed = g_frame_no >= g_hash_from;
	uint64_t hv = g_video_hash, fv = g_fv;
	if (g_keep_frame && (size_t)w * h * bpp > g_last_cap) {
		g_last_cap = (size_t)w * h * bpp;
		g_last = realloc(g_last, g_last_cap);
		if (!g_last) {
			fprintf(stderr, "out of memory\n");
			exit(1);
		}
	}
	for (unsigned y = 0; y < h; y++, row += pitch) {
		if (hashed)
			hv = hash_v2(hv, row, w * bpp);
		fv = hash_v2(fv, row, w * bpp);
		if (g_keep_frame)
			memcpy(g_last + (size_t)y * w * bpp, row, w * bpp);
	}
	g_video_hash = hv;
	g_fv = fv;
	g_last_w = w;
	g_last_h = h;
	g_last_bpp = (unsigned)bpp;
}

static void audio_frames(const int16_t *d, size_t frames)
{
	g_audio_frames += frames;
	g_fsamples += frames;
	if (g_frame_no >= g_hash_from)
		g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
	g_fa = hash_v2(g_fa, d, frames * 4);
	if (g_raw && fwrite(d, 4, frames, g_raw) != frames) {
		perror("audio-raw");
		exit(1);
	}
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	audio_frames(s, 1);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	audio_frames(d, frames);
	return frames;
}

static void input_poll_cb(void) {}

/* ---- --tc-scan: static check of the dynarec's output -------------------
 * gpSP (MMAP_JIT_CACHE) keeps its caches as pointer variables; weak, so the
 * driver still links against a core without them. */
extern uint8_t *rom_translation_cache __attribute__((weak));
extern uint8_t *rom_translation_ptr __attribute__((weak));
extern uint8_t *ram_translation_cache __attribute__((weak));
extern uint8_t *ram_translation_ptr __attribute__((weak));
extern uint32_t rom_cache_watermark __attribute__((weak));

enum { K_SEB, K_SEH, K_WSBH, K_ROTR, K_ROTRV, K_RDHWR, K_SYNCI, K_SPECIAL3, K_HB, K_COP1, K_MIXUP, K_N };
static const char *const k_names[K_N] = {
	"seb", "seh", "wsbh", "rotr", "rotrv", "rdhwr", "synci", "special3", "hb", "cop1", "mixup"
};
static struct { uint32_t addr, word; int kind; } g_bad[16];
static unsigned g_nbad, g_bad_total, g_bad_kind[K_N];
static uint8_t *g_rom_done;

/* Distinct (address, word) pairs already counted: the RAM cache is rescanned
 * every frame.  Past 3/4 full every sighting counts (reported with '+'). */
#define TC_SEEN 4096
static uint32_t g_seen_a[TC_SEEN], g_seen_w[TC_SEEN];
static unsigned g_seen_n;
static bool g_seen_full;

static bool tc_seen(uint32_t a, uint32_t w)
{
	if (g_seen_n >= TC_SEEN / 4 * 3) {
		g_seen_full = true;
		return false;
	}
	unsigned h = ((a >> 2) * 2654435761u) & (TC_SEEN - 1);
	for (; g_seen_a[h]; h = (h + 1) & (TC_SEEN - 1))
		if (g_seen_a[h] == a && g_seen_w[h] == w)
			return true;
	g_seen_a[h] = a;
	g_seen_w[h] = w;
	g_seen_n++;
	return false;
}

/* Forbidden-instruction class of one MIPS32 word, or -1 (allowed). */
static int tc_kind(uint32_t w)
{
	unsigned op = w >> 26, fn = w & 63, sa = (w >> 6) & 31, rs = (w >> 21) & 31;
	if (op == 0x1f) {			/* SPECIAL3 */
		if (fn == 0x00 || fn == 0x04)	/* ext, ins: the HC15xx has them */
			return -1;
		if (fn == 0x20)
			return sa == 0x10 ? K_SEB : sa == 0x18 ? K_SEH : sa == 0x02 ? K_WSBH : K_SPECIAL3;
		return fn == 0x3b ? K_RDHWR : K_SPECIAL3;
	}
	if (op == 0x01 && ((w >> 16) & 31) == 0x1f)
		return K_SYNCI;
	if (op == 0x00) {
		if (fn == 0x02 && rs == 1)
			return K_ROTR;
		if (fn == 0x06 && sa == 1)
			return K_ROTRV;
		if ((fn == 0x08 || fn == 0x09) && (w & (1u << 10)))
			return K_HB;
	}
	if (op == 0x11 || op == 0x31 || op == 0x35 || op == 0x39 || op == 0x3d)
		return K_COP1;			/* soft-float build: no FPU code */
	return -1;
}

/* The registers a word reads (*value: those whose value the fault below can
 * change), and the one it writes. */
static uint32_t tc_reads(uint32_t w, uint32_t *value, unsigned *writes)
{
	unsigned op = w >> 26, fn = w & 63, rs = (w >> 21) & 31, rt = (w >> 16) & 31, rd = (w >> 11) & 31;
	uint32_t s = 1u << rs, t = 1u << rt, v = 0, other = 0;
	unsigned d = 0;
	if (op == 0) {
		v = fn < 4 ? t : fn == 12 || fn == 13 || fn == 15 || fn == 16 || fn == 18 ? 0 :
		    fn == 8 || fn == 9 || fn == 17 || fn == 19 ? s : s | t;
		d = fn == 8 || fn == 12 || fn == 13 || fn == 15 || fn == 17 || fn == 19 ||
		    (fn >= 24 && fn < 28) || fn >= 0x30 ? 0 : rd;
	} else if (op == 0x1c) {
		v = s | t;
		d = fn == 2 || fn == 0x20 || fn == 0x21 ? rd : 0;
	} else if (op == 0x1f) {		/* ext, ins: ins also reads what it puts its bits into */
		v = s;
		other = fn == 4 ? t : 0;
		d = rt;
	} else if (op == 4 || op == 5) {
		v = s | t;
	} else if (op == 1 || op == 6 || op == 7) {
		v = s;
		d = op == 1 && (rt & 16) ? 31 : 0;
	} else if (op == 3) {
		d = 31;
	} else if (op >= 8 && op < 16) {
		v = op == 15 ? 0 : s;
		d = rt;
	} else if (op >= 0x20 && op < 0x28) {
		other = s | (op == 0x22 || op == 0x26 ? t : 0);
		d = rt;
	} else if (op >= 0x28 && op < 0x30) {
		v = t;
		other = s;
	}
	*value = v;
	*writes = d;
	return v | other;
}

/* Can the console's processor go wrong behind the ext or ins at p?  The
 * instruction right behind can get its result in place of register X; the
 * rule is in tools/extins.py, which reads finished programs.  Behind a jump
 * that leaves the cache, or goes through a register, any instruction can be
 * the next one.  Backwards the code is only followed in a straight line. */
static bool tc_mixup(const uint8_t *base, const uint8_t *p, const uint8_t *hi)
{
	uint32_t w, next, value;
	const uint8_t *to[2] = { p + 4, p + 4 };
	unsigned t, x, d;
	bool hit = false, waited = false;

	memcpy(&w, p, 4);
	t = (w >> 16) & 31;
	x = ((w >> 11) & 30) | (t & 1);
	if ((w >> 26) != 0x1f || ((w & 63) != 0 && (w & 63) != 4) || !x || x == t || p + 8 > hi)
		return false;
	if (p > base) {				/* in a delay slot? */
		memcpy(&w, p - 4, 4);
		unsigned op = w >> 26, fn = w & 63;
		if (op == 2 || op == 3)
			to[0] = to[1] = (const uint8_t *)(((uintptr_t)p & 0xf0000000u) | (w & 0x3ffffff) << 2);
		else if (op == 1 || (op >= 4 && op < 8))
			to[1] = p + (int16_t)w * 4;
		else if (op == 0 && (fn == 8 || fn == 9))
			to[0] = NULL;
	}
	for (int i = 0; i < 2; i++) {
		if (to[i] < base || to[i] + 4 > hi) {
			hit = true;
			continue;
		}
		memcpy(&next, to[i], 4);
		uint32_t r = tc_reads(next, &value, &d);
		hit |= (value >> x & 1) && !(r >> t & 1);
	}
	for (unsigned far = 1; hit && far <= 64 && p - base >= (ptrdiff_t)far * 4; far++) {
		memcpy(&w, p - 4 * far, 4);
		uint32_t r = tc_reads(w, &value, &d);
		bool load = (w >> 26) >= 0x20 && (w >> 26) < 0x28;
		if (d == x)
			return load ? !waited : far <= 2;
		waited |= r >> x & 1;
	}
	return false;
}

static void tc_scan_range(const uint8_t *base, const uint8_t *lo, const uint8_t *hi)
{
	for (const uint8_t *p = lo; p + 4 <= hi; p += 4) {
		uint32_t w;
		memcpy(&w, p, 4);
		int k = tc_mixup(base, p, hi) ? K_MIXUP : tc_kind(w);
		if (k < 0)
			continue;
		if (tc_seen((uint32_t)(uintptr_t)p, w))
			continue;
		g_bad_total++;
		g_bad_kind[k]++;
		if (g_nbad < sizeof g_bad / sizeof g_bad[0]) {
			g_bad[g_nbad].addr = (uint32_t)(uintptr_t)p;
			g_bad[g_nbad].word = w;
			g_bad[g_nbad++].kind = k;
		}
	}
}

/* Fingerprints of the ROM cache: the words at its watermark (where code
 * starts again after a flush) and the words just below the previous scan
 * end point.  The ROM cache only grows between flushes, so a change in
 * either means it was flushed (and maybe regrown past the old end point)
 * within the frame. */
#define FP_WORDS 16
static uint32_t g_fp[2][FP_WORDS];
static const uint8_t *g_fp_at[2];

static void fp_take(int i, const uint8_t *p, const uint8_t *rb, const uint8_t *rp)
{
	g_fp_at[i] = p >= rb && p + 4 * FP_WORDS <= rp ? p : NULL;
	if (g_fp_at[i])
		memcpy(g_fp[i], p, sizeof g_fp[i]);
}

static bool fp_changed(int i, const uint8_t *rp)
{
	return g_fp_at[i] && (g_fp_at[i] + 4 * FP_WORDS > rp ||
			      memcmp(g_fp[i], g_fp_at[i], sizeof g_fp[i]));
}

/* After each frame (final: after the last one). */
static int tc_scan_step(bool final)
{
	if (!&rom_translation_cache || !&rom_translation_ptr ||
	    !&ram_translation_cache || !&ram_translation_ptr)
		return -1;
	uint8_t *rb = rom_translation_cache, *rp = rom_translation_ptr;
	if (rb && rp) {
		const uint8_t *wm = rb + (&rom_cache_watermark ? rom_cache_watermark : 0);
		if (final || g_frame_no % 64 == 0 || !g_rom_done || g_rom_done < rb ||
		    g_rom_done > rp || fp_changed(0, rp) || fp_changed(1, rp))
			g_rom_done = rb;	/* rescan the whole cache */
		tc_scan_range(rb, g_rom_done > rb ? g_rom_done - 4 : rb, rp);	/* the last word may have been cut off from the next */
		g_rom_done = rp;
		fp_take(0, wm, rb, rp);
		fp_take(1, rp - 4 * FP_WORDS, rb, rp);
	}
	if (ram_translation_cache && ram_translation_ptr)
		tc_scan_range(ram_translation_cache, ram_translation_cache, ram_translation_ptr);
	return 0;
}

static void tc_scan_report(void)
{
	unsigned ext = 0, ins = 0, words = 0;
	uint8_t *r[2][2] = { { rom_translation_cache, rom_translation_ptr },
			     { ram_translation_cache, ram_translation_ptr } };
	for (int c = 0; c < 2; c++)
		for (const uint8_t *p = r[c][0]; p && r[c][1] && p + 4 <= r[c][1]; p += 4) {
			uint32_t w;
			memcpy(&w, p, 4);
			words++;
			ext += (w >> 26) == 0x1f && (w & 63) == 0x00;
			ins += (w >> 26) == 0x1f && (w & 63) == 0x04;
		}
	printf("tc_scan forbidden=%u%s live_words=%u ext=%u ins=%u", g_bad_total,
	       g_seen_full ? "+" : "", words, ext, ins);
	for (int k = 0; k < K_N; k++)
		if (g_bad_kind[k])
			printf(" %s=%u", k_names[k], g_bad_kind[k]);
	printf("\n");
	for (unsigned i = 0; i < g_nbad; i++)
		printf("tc_forbidden %s addr=%08x word=%08x\n", k_names[g_bad[i].kind],
		       (unsigned)g_bad[i].addr, (unsigned)g_bad[i].word);
}

/* frogbench.c's joypad script, read at the (optionally shifted) frame. */
static int16_t input_state_cb(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD)
		return 0;
	uint64_t f = g_frame_no >= g_shift_from ? g_frame_no + g_shift : g_frame_no;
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

/* Last presented frame -> P6 PPM (8 bits per channel, low bits replicated). */
static int write_ppm(const char *path)
{
	if (!g_last_w || !g_last) {
		fprintf(stderr, "no frame to write to %s\n", path);
		return -1;
	}
	FILE *f = fopen(path, "wb");
	if (!f) {
		perror(path);
		return -1;
	}
	fprintf(f, "P6\n%u %u\n255\n", g_last_w, g_last_h);
	for (size_t i = 0; i < (size_t)g_last_w * g_last_h; i++) {
		uint8_t rgb[3];
		if (g_last_bpp == 4) {
			uint32_t p;
			memcpy(&p, g_last + i * 4, 4);
			rgb[0] = p >> 16;
			rgb[1] = p >> 8;
			rgb[2] = p;
		} else {
			uint16_t p;
			memcpy(&p, g_last + i * 2, 2);
			unsigned r, g, b;
			if (g_fmt == RETRO_PIXEL_FORMAT_RGB565) {
				r = p >> 11;
				g = (p >> 5) & 63;
				b = p & 31;
				rgb[1] = (uint8_t)(g << 2 | g >> 4);
			} else {
				r = (p >> 10) & 31;
				g = (p >> 5) & 31;
				b = p & 31;
				rgb[1] = (uint8_t)(g << 3 | g >> 2);
			}
			rgb[0] = (uint8_t)(r << 3 | r >> 2);
			rgb[2] = (uint8_t)(b << 3 | b >> 2);
		}
		fwrite(rgb, 1, 3, f);
	}
	return fclose(f);
}

int main(int argc, char **argv)
{
	unsigned warmup = 300, frames = 1200, n_at = 0;
	uint64_t ppm_at[MAX_PPM_AT];
	const char *rom = NULL, *trace = NULL, *ppm = NULL, *ppm_dir = ".";
	bool tc_scan = false;

	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strncmp(a, "--warmup=", 9))
			warmup = (unsigned)strtoul(a + 9, NULL, 10);
		else if (!strncmp(a, "--frames=", 9))
			frames = (unsigned)strtoul(a + 9, NULL, 10);
		else if (!strncmp(a, "--hash-from=", 12))
			g_hash_from = strtoull(a + 12, NULL, 10);
		else if (!strncmp(a, "--input-shift=", 14)) {
			char *end;
			g_shift = (unsigned)strtoul(a + 14, &end, 10);
			if (*end == '@')
				g_shift_from = strtoull(end + 1, NULL, 10);
		} else if (!strncmp(a, "--trace=", 8))
			trace = a + 8;
		else if (!strncmp(a, "--ppm=", 6))
			ppm = a + 6;
		else if (!strncmp(a, "--ppm-dir=", 10))
			ppm_dir = a + 10;
		else if (!strcmp(a, "--tc-scan"))
			tc_scan = true;
		else if (!strncmp(a, "--audio-raw=", 12)) {
			if (!(g_raw = fopen(a + 12, "wb"))) {
				perror(a + 12);
				return 1;
			}
		}
		else if (!strncmp(a, "--ppm-at=", 9)) {
			const char *s = a + 9;
			while (*s && n_at < MAX_PPM_AT) {
				char *end;
				ppm_at[n_at++] = strtoull(s, &end, 10);
				s = *end == ',' ? end + 1 : end + strlen(end);
			}
		} else if (!strncmp(a, "--system=", 9))
			g_system_dir = a + 9;
		else if (!strncmp(a, "--save=", 7))
			g_save_dir = a + 7;
		else if (!strcmp(a, "--opt") && i + 1 < argc && g_nopts < MAX_OPTS) {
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
		fprintf(stderr, "usage: %s ROM [--warmup=W] [--frames=N] [--hash-from=K] "
				"[--input-shift=D[@F]] [--trace=FILE] [--ppm=PATH] "
				"[--ppm-at=F,...] [--ppm-dir=DIR] [--audio-raw=FILE] [--tc-scan] "
				"[--system=DIR] [--save=DIR] [--opt k=v]...\n", argv[0]);
		return 2;
	}
	g_keep_frame = ppm || n_at;
	FILE *tf = NULL;
	if (trace && !(tf = fopen(trace, "w"))) {
		perror(trace);
		return 1;
	}
	if (tf)
		setvbuf(tf, NULL, _IOLBF, 0);	/* keep every frame if the core crashes */

	long long guest_time = (long long)time(NULL);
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
	void *data = NULL;
	if (!si.need_fullpath) {
		data = read_file(rom, &size);
		if (!data) {
			fprintf(stderr, "cannot read %s\n", rom);
			return 1;
		}
		gi.data = data;
		gi.size = size;
	}
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}

	uint64_t total = (uint64_t)warmup + frames;
	for (g_frame_no = 0; g_frame_no < total; g_frame_no++) {
		g_fv = g_fa = HASH_SEED;
		g_fsamples = 0;
		retro_run();
		if (tc_scan && tc_scan_step(g_frame_no + 1 == total) < 0) {
			fprintf(stderr, "--tc-scan: core has no translation cache symbols\n");
			return 1;
		}
		if (tf)
			fprintf(tf, "%llu %016llx %016llx %llu\n", (unsigned long long)g_frame_no,
				(unsigned long long)g_fv, (unsigned long long)g_fa,
				(unsigned long long)g_fsamples);
		for (unsigned k = 0; k < n_at; k++)
			if (ppm_at[k] == g_frame_no) {
				char path[1024];
				snprintf(path, sizeof path, "%s/frame-%llu.ppm", ppm_dir,
					 (unsigned long long)g_frame_no);
				write_ppm(path);
			}
	}
	if (tf)
		fclose(tf);
	if (g_raw && fclose(g_raw)) {
		perror("audio-raw");
		return 1;
	}

	printf("core=%s %s\n", si.library_name, si.library_version);
	printf("rom=%s size=%zu\n", rom, size);
	printf("warmup=%u frames=%u audio_frames=%llu hash_from=%llu input_shift=%u@%llu\n",
	       warmup, frames, (unsigned long long)g_audio_frames,
	       (unsigned long long)g_hash_from, g_shift, (unsigned long long)g_shift_from);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
	       (unsigned long long)g_video_hash, (unsigned long long)g_audio_hash);
	if (g_keep_frame && g_last_w)
		printf("final_frame %ux%u hash=%016llx\n", g_last_w, g_last_h,
		       (unsigned long long)hash_v2(HASH_SEED, g_last,
						   (size_t)g_last_w * g_last_h * g_last_bpp));
	printf("guest_time=%lld\n", guest_time);
	if (&rom_translation_cache && &ram_translation_cache)
		printf("tc rom=%08x ram=%08x watermark=%u\n",
		       (unsigned)(uintptr_t)rom_translation_cache,
		       (unsigned)(uintptr_t)ram_translation_cache,
		       &rom_cache_watermark ? (unsigned)rom_cache_watermark : 0u);
	if (tc_scan)
		tc_scan_report();
	if (frogcore_stats)
		printf("core_stats %s\n", frogcore_stats());
	int rc = 0;
	if (ppm && write_ppm(ppm) < 0)
		rc = 1;
	retro_unload_game();
	retro_deinit();
	free(data);
	free(g_last);
	return rc;
}
