/* SPDX-License-Identifier: MIT
 *
 * frogbench (Frog2000 copy): headless, deterministic libretro benchmark host.
 *
 * This is bench/frogbench.c, a copy of the repository's frogbench.c
 * (docs/design.md §8) linked by bench/link-frogbench.sh against one Frog2000
 * core archive and libfrog.  Without the Frog2000 options below it behaves
 * exactly like the repository's frogbench (same forced options, same input
 * script, same "v2" output hashes), so baseline and Frog2000 numbers compare.
 *
 * Statically linked against one libretro core archive.  Runs a ROM for a
 * fixed number of frames with a scripted joypad, then prints:
 *   - wall-clock frame statistics (meaningful on the SF2000 itself),
 *   - a hash over every presented frame and every audio sample ("v2": two
 *     32-bit multiply-xor lanes over 32-bit words; time spent hashing is
 *     measured and excluded from the frame times)
 *     (bit-exactness oracle: an optimisation must not change it),
 *   - "core_stats ..." when the core defines frogcore_stats() (docs/design.md §7),
 *   - "# core allocations failed at load, tolerated" (stderr) when the core
 *     went on without memory it had asked for.
 *
 * Frog2000 additions:
 *   --save=DIR   RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY (default
 *                /tmp/frogbench/save, RAM on the device), separate from
 *                --system=DIR, so a headless job never writes a core's own
 *                save files (gpSP's <rom>.sav) into a BIOS folder.
 *   --frog2000     answer GET_VARIABLE exactly as the Frog2000 player does: from
 *                the fixed option table of frog_coreopts.h for this core
 *                (FROGBENCH_CORE_ID, set at build time), NULL for any other
 *                key; --opt still overrides.  Every reply is logged once per
 *                key to stderr as "# getvar key=K value=V src=S".
 *   --logvars    log GET_VARIABLE replies without --frog2000.
 *   --state=FILE load a player save state (the A/B container the Frog2000
 *                player writes to /save/<sys>/<game>.sta, read with the
 *                player's own reader frog_ab_read: newest valid half, kind
 *                STATE, core id and ROM identity checked) and
 *                retro_unserialize it right after retro_load_game, before
 *                the warm-up.  Prints "state=... seq=... bytes=...
 *                payload_sha256=..." so results name the exact state.
 *                With --state the input script is off (no buttons): the
 *                START pulses would pause the game every 4 s.
 *   --pad=SPEC   replace the input script by SPEC: comma-separated
 *                BUTTON[:PERIOD[:ON[:PHASE]]], BUTTON one of B Y SELECT
 *                START UP DOWN LEFT RIGHT A X L R; pressed in frame f
 *                (counted from 0 at the warm-up start) when f >= PHASE and
 *                (f - PHASE) % PERIOD < ON (defaults 1:1:0 = held), e.g.
 *                --pad=B (hold B), --pad=A:60:4,RIGHT (A 4 of every 60
 *                frames, RIGHT held).  Gameplay workloads from --state.
 *
 * Under qemu-user with the insn/cache plugins the harness is used for
 * deterministic instruction and cache-miss counts.  Run once with
 * --frames=0 (warm-up only) and once with --frames=N and subtract, so
 * ROM loading and warm-up are excluded from the measurement.
 *
 * Usage: frogbench ROM [--warmup=N] [--frames=N] [--opt key=value]... [--profile[=HZ]]
 *                      [--nohash] [--system=DIR] [--save=DIR] [--frog2000] [--logvars]
 *                      [--state=FILE] [--pad=SPEC] [--cfgmirror]
 *   --cfgmirror  device frogbench only: stock's CP0 Config value around the
 *                timed window (perfctr.c; for A/B jobs)
 */
#define _POSIX_C_SOURCE 200809L
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#ifdef __mips__
#include <sys/cachectl.h>
extern int cacheflush(void *address, int bytes, int cache);
#endif

#include "libretro.h"
#include "frog_coreopts.h"
#include "frog_sys.h"
#include "frog_zip.h"
#include "frog_ab.h"

/* The frog_coreopts.h core id of the linked archive ("gambatte", ...),
 * given by link-frogbench.sh from the archive's .info. */
#ifndef FROGBENCH_CORE_ID
#define FROGBENCH_CORE_ID ""
#endif

/* docs/design.md §7: optional one-line counters exported by a core.  Weak: a core
 * that defines it does so in the object file that holds retro_run. */
extern const char *frogcore_stats(void) __attribute__((weak));

/* Round 4 (perf pass 1, P1.2/P1.3): perfctr.c, linked into the DEVICE
 * frogbench only (link-frogbench.sh): CP0 report, store-stream timing and
 * hardware counters around the timed window.  Weak and NULL in the qemu
 * twin, so the twin runs no CP0 code (README-bench.txt "Device counters"). */
extern void frog_perf_start(int cfgmirror) __attribute__((weak));
extern void frog_perf_window(int begin) __attribute__((weak));
extern void frog_perf_frame(void) __attribute__((weak));
extern void frog_perf_report(void) __attribute__((weak));
static bool g_cfgmirror; /* --cfgmirror */

#define MAX_OPTS 32

static struct { const char *key; const char *value; } g_opts[MAX_OPTS];
static unsigned g_nopts;
static const char *g_system_dir = ".";
static const char *g_save_dir = "/tmp/frogbench/save";
static bool g_frog2000, g_logvars;
static bool g_hash = true;
static const char *g_state; /* --state=FILE */
/* --pad=SPEC: scripted pad, up to 12 entries (id, period, on, phase). */
static struct { unsigned id, period, on, phase; } g_pad[12];
static unsigned g_npad;
static bool g_pad_set;

static int parse_pad(const char *spec)
{
	static const char *const names[12] = { "B", "Y", "SELECT", "START", "UP", "DOWN",
					       "LEFT", "RIGHT", "A", "X", "L", "R" };
	const char *p = spec;

	g_pad_set = true;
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
static uint64_t g_frame_no;
static uint64_t g_video_hash = 1469598103934665603ULL;
static uint64_t g_audio_hash = 1469598103934665603ULL;
static uint64_t g_audio_frames;
static unsigned g_last_w, g_last_h;
static enum retro_pixel_format g_fmt = RETRO_PIXEL_FORMAT_0RGB1555;

/* Output oracle, cheap enough not to dominate a frame on the SF2000: two
 * independent 32-bit multiply-xor lanes over 32-bit words (64 bits of
 * state), trailing bytes folded in one at a time. */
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

/* Progress marker: unbuffered and forced to the SD card, so it survives
 * even a hang that takes the whole device down. */
static void stage(const char *fmt, ...)
{
	va_list ap;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fsync(2);
}

/* Microseconds spent inside the hashing callbacks; subtracted from frame
 * times so they measure the core, not the benchmark. */
static double g_cb_us;
static double now_us(void);

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
	va_list ap;
	if (level < RETRO_LOG_WARN)
		return;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
}

/* One "# getvar" line per distinct key (cores may ask again at every
 * check_variables); later answers for a logged key are not repeated. */
static void log_getvar(const char *key, const char *value, const char *src)
{
	static char seen[64][64];
	static unsigned nseen;
	if (!key)
		return;
	for (unsigned i = 0; i < nseen; i++)
		if (!strncmp(seen[i], key, sizeof(seen[i]) - 1))
			return;
	if (nseen < sizeof(seen) / sizeof(seen[0]))
		snprintf(seen[nseen++], sizeof(seen[0]), "%s", key);
	fprintf(stderr, "# getvar key=%s value=%s src=%s\n", key, value ? value : "(null)", src);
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
		*(const char **)data = g_system_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = g_save_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;
		const char *src = "none";
		if (!v)
			return false;
		v->value = NULL;
		for (unsigned i = 0; v->key && i < g_nopts; i++)
			if (!strcmp(v->key, g_opts[i].key)) {
				v->value = g_opts[i].value;
				src = "opt";
				break;
			}
		if (!v->value && v->key && g_frog2000) {
			/* The player's answer (docs/design.md §6.9): the fixed table, NULL
			 * (the core's own default) for every other key. */
			v->value = frog_core_option(FROGBENCH_CORE_ID, v->key);
			if (v->value)
				src = "frog2000";
		} else if (!v->value && v->key) {
			/* Same forced options as the frog2k frontend (src/main.c), so
			 * benchmarks measure what the shipped player runs. */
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
					src = "frontend";
					break;
				}
		}
		if (g_frog2000 || g_logvars)
			log_getvar(v->key, v->value, src);
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned *)data = 0; /* legacy SET_VARIABLES path */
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
	g_last_w = w;
	g_last_h = h;
	if (!g_hash || !data)
		return;
	double t0 = now_us();
	size_t bpp = g_fmt == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	const uint8_t *row = data;
	uint64_t hv = g_video_hash;
	for (unsigned y = 0; y < h; y++, row += pitch)
		hv = hash_v2(hv, row, w * bpp);
	g_video_hash = hv;
	g_cb_us += now_us() - t0;
}

static void audio_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };
	g_audio_frames++;
	if (g_hash)
		g_audio_hash = hash_v2(g_audio_hash, s, sizeof s);
}

static size_t audio_batch_cb(const int16_t *d, size_t frames)
{
	g_audio_frames += frames;
	if (g_hash) {
		double t0 = now_us();
		g_audio_hash = hash_v2(g_audio_hash, d, frames * 4);
		g_cb_us += now_us() - t0;
	}
	return frames;
}

static void input_poll_cb(void) {}

/* Deterministic input script: get past title screens and keep the game
 * moving.  START pulses every 4 s (first at 2 s), A pulses every 0.5 s,
 * RIGHT held during alternate 3 s windows. */
static int16_t input_state_cb(unsigned port, unsigned device, unsigned index,
			      unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD)
		return 0;
	uint64_t f = g_frame_no;
	if (g_pad_set) {
		for (unsigned i = 0; i < g_npad; i++)
			if (g_pad[i].id == id && f >= g_pad[i].phase &&
			    (f - g_pad[i].phase) % g_pad[i].period < g_pad[i].on)
				return 1;
		return 0;
	}
	if (g_state)
		return 0; /* --state: gameplay workloads run with no input */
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

/* Read-only stdio stream on an O_CLOEXEC descriptor: this uClibc-ng is built
 * without the fopen "e" mode, so plain fopen() would leave the descriptor
 * inheritable (Frog2000 rule: every descriptor is O_CLOEXEC). */
static FILE *fopen_ro(const char *path)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	FILE *f;
	if (fd < 0)
		return NULL;
	f = fdopen(fd, "r");
	if (!f) {
		int e = errno;
		close(fd);
		errno = e;
	}
	return f;
}

static void *read_file(const char *path, size_t *size)
{
	FILE *f = fopen_ro(path);
	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	long n = ftell(f);
	fseek(f, 0, SEEK_SET);
	/* one exact mapping, placed so that it leaves the 16 MiB blocks a core's
	 * own copy needs (frog_zip.h; docs/design.md §2 "Large ROMs and memory") */
	void *buf = n >= 0 ? frog_rombuf_alloc((size_t)n) : NULL;
	int e = buf ? 0 : n >= 0 ? ENOMEM : EIO;
	/* read past the page cache (frog_read_nocache): a cached 8 MiB ROM
	 * would split the 16 MiB block the core's own copy needs next */
	if (buf && frog_read_nocache(fileno(f), buf, (size_t)n) != 0) {
		frog_rombuf_free(buf, (size_t)n);
		buf = NULL;
		e = EIO;
	}
	fclose(f);
	*size = (size_t)n;
	errno = e; /* ENOMEM: no room for the ROM (main exits with FROG_EXIT_NOMEM) */
	return buf;
}

static double now_us(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3;
}

static int cmp_double(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;
	return (x > y) - (x < y);
}

/* ------------------------------------------------------------------------
 * --profile[=HZ]: statistical PC sampling during the measured frames.
 * A SIGALRM timer (default 250 Hz: the frog2k kernel is HZ=250 without
 * high-resolution timers, so faster rates are not delivered) records the interrupted user PC into
 * 16-byte buckets over the program text.  At the end the buckets are
 * attributed to functions using BINARY.syms (nm -nS output written next to
 * the device binary by mkpackage.sh), and hot buckets are dumped as
 * "prof-raw LINKADDR COUNT" for line-level analysis against the unstripped
 * build.  Wall-clock sampling: the process runs alone, so time spent in
 * the kernel on its behalf shows up at the PC that entered it.
 * ---------------------------------------------------------------------- */
extern char __executable_start[] __attribute__((weak));
extern char etext[] __attribute__((weak));
#define PROF_SHIFT 4
static uint32_t *g_prof;
static uintptr_t g_prof_lo, g_prof_hi;
static volatile uint32_t g_prof_total, g_prof_outside;

static void prof_handler(int sig, siginfo_t *si, void *ctx)
{
	(void)sig; (void)si;
	uintptr_t pc = (uintptr_t)((ucontext_t *)ctx)->uc_mcontext.pc;
	g_prof_total++;
	if (pc >= g_prof_lo && pc < g_prof_hi)
		g_prof[(pc - g_prof_lo) >> PROF_SHIFT]++;
	else
		g_prof_outside++;
}

static int prof_start(unsigned hz)
{
	if (!__executable_start || !etext || (uintptr_t)etext <= (uintptr_t)__executable_start) {
		fprintf(stderr, "# profile: text range unknown\n");
		return -1;
	}
	g_prof_lo = (uintptr_t)__executable_start;
	g_prof_hi = (uintptr_t)etext;
	g_prof = calloc(((g_prof_hi - g_prof_lo) >> PROF_SHIFT) + 1, sizeof *g_prof);
	if (!g_prof)
		return -1;
	struct sigaction sa = { 0 };
	sa.sa_sigaction = prof_handler;
	sa.sa_flags = SA_SIGINFO | SA_RESTART;
	sigemptyset(&sa.sa_mask);
	sigaction(SIGALRM, &sa, NULL);
	/* execve keeps the signal mask: the launcher may have SIGALRM blocked. */
	sigset_t set;
	sigemptyset(&set);
	sigaddset(&set, SIGALRM);
	sigprocmask(SIG_UNBLOCK, &set, NULL);
	struct itimerval it = { { 0, (long)(1000000 / hz) }, { 0, (long)(1000000 / hz) } };
	return setitimer(ITIMER_REAL, &it, NULL);
}

static void prof_stop(void)
{
	struct itimerval it = { { 0, 0 }, { 0, 0 } };
	setitimer(ITIMER_REAL, &it, NULL);
	signal(SIGALRM, SIG_IGN);
}

struct prof_sym { uintptr_t addr; char *name; uint32_t count; };

static int prof_sym_by_count(const void *a, const void *b)
{
	uint32_t x = ((const struct prof_sym *)a)->count;
	uint32_t y = ((const struct prof_sym *)b)->count;
	return x < y ? 1 : x > y ? -1 : 0;
}

int main(int argc, char **argv);

static void prof_report(const char *self, unsigned hz)
{
	char path[600];
	struct prof_sym *syms = NULL;
	size_t nsyms = 0, cap = 0;
	uintptr_t main_link = 0, bias = 0;
	snprintf(path, sizeof path, "%s.syms", self);
	FILE *f = fopen_ro(path);
	if (f) {
		char line[512], name[400], type;
		unsigned long addr, size;
		while (fgets(line, sizeof line, f)) {
			if (sscanf(line, "%lx %lx %c %399s", &addr, &size, &type, name) != 4)
				continue;
			if (nsyms == cap) {
				cap = cap ? cap * 2 : 4096;
				syms = realloc(syms, cap * sizeof *syms);
			}
			syms[nsyms].addr = addr;
			syms[nsyms].name = strdup(name);
			syms[nsyms].count = 0;
			nsyms++;
			if (!strcmp(name, "main"))
				main_link = addr;
		}
		fclose(f);
	}
	if (nsyms && main_link)
		bias = (uintptr_t)main - main_link;
	else
		bias = g_prof_lo;	/* raw addresses become offsets from text start */

	uint32_t in_text = g_prof_total - g_prof_outside;
	if (!g_prof_total)
		printf("# profile: no samples arrived (timer signal not delivered)\n");
	printf("profile hz=%u samples=%u outside_text=%u syms=%zu bias=%#lx\n",
	       hz, (unsigned)g_prof_total, (unsigned)g_prof_outside, nsyms,
	       (unsigned long)bias);
	size_t nb = ((g_prof_hi - g_prof_lo) >> PROF_SHIFT) + 1;
	if (nsyms) {
		size_t j = 0;
		for (size_t b = 0; b < nb; b++) {
			if (!g_prof[b])
				continue;
			uintptr_t link = g_prof_lo + (b << PROF_SHIFT) - bias;
			while (j + 1 < nsyms && syms[j + 1].addr <= link)
				j++;
			if (syms[j].addr <= link)
				syms[j].count += g_prof[b];
		}
		qsort(syms, nsyms, sizeof *syms, prof_sym_by_count);
		for (size_t i = 0; i < nsyms && i < 50 && syms[i].count; i++)
			printf("prof %6.2f%% %7u %s\n", 100.0 * syms[i].count / (in_text ? in_text : 1),
			       (unsigned)syms[i].count, syms[i].name);
	}
	uint32_t min = in_text / 4000;
	if (min < 3)
		min = 3;
	for (size_t b = 0; b < nb; b++)
		if (g_prof[b] >= min)
			printf("prof-raw %08lx %u\n",
			       (unsigned long)(g_prof_lo + (b << PROF_SHIFT) - bias),
			       (unsigned)g_prof[b]);
}

/* Same as the frog2k frontend's clear_core_open_caches(): on the no-MMU
 * SF2000 a new process can inherit stale physically indexed I/D-cache lines
 * left by the previous one, which breaks gpSP's dynarec on real hardware
 * (QEMU does not model caches, so it never shows there).  Flush every private
 * mapping once before the core runs. */
static void clear_process_caches(void)
{
#ifdef __mips__
	FILE *maps = fopen_ro("/proc/self/maps");
	char line[320];
	unsigned ranges = 0, errors = 0;
	if (!maps) {
		fprintf(stderr, "# cache_clear=maps-open-failed\n");
		return;
	}
	while (fgets(line, sizeof line, maps)) {
		unsigned long start, end;
		char perms[5];
		if (sscanf(line, "%lx-%lx %4s", &start, &end, perms) != 3 ||
		    end <= start || perms[3] != 'p')
			continue;
		for (unsigned long c = start; c < end;) {
			unsigned long chunk = end - c;
			if (chunk > 0x7fffffffUL)
				chunk = 0x7fffffffUL;
			if (cacheflush((void *)c, (int)chunk, BCACHE) < 0)
				errors++;
			ranges++;
			c += chunk;
		}
	}
	fclose(maps);
	fprintf(stderr, "# cache_clear ranges=%u errors=%u\n", ranges, errors);
#endif
}

/* player/oom.cpp: a core whose operator new fails (std::bad_alloc,
 * the cores are built without exceptions) ends the run here with exit
 * status FROG_EXIT_NOMEM instead of SIGABRT; frogbench-run records
 * status=nomem (docs/design.md §2 "Large ROMs and memory"). */
void frog_oom_install(void (*nomem)(void));

static void nomem_exit(void)
{
	static const char msg[] = "frogbench: not enough memory to load this game\n";

	if (write(2, msg, sizeof(msg) - 1) < 0) {
		/* best effort: the exit status says it */
	}
	_exit(FROG_EXIT_NOMEM);
}

/* --state: SHA-256 of the loaded payload (FIPS 180-4), for the record. */
static void sha256_hex(const void *data, size_t len, char out[65])
{
	static const uint32_t K[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	uint32_t h[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
			  0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };
	const uint8_t *p = data;
	uint64_t bits = (uint64_t)len * 8;
	size_t done = 0;
	int tail = 0; /* 0: data, 1: 0x80 written, 2: length written */

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
	while (tail < 2) {
		uint8_t blk[64];
		uint32_t w[64], a, b, c, d, e, f, g, hh;
		size_t n = len - done < 64 ? len - done : 64;

		memset(blk, 0, sizeof blk);
		memcpy(blk, p + done, n);
		done += n;
		if (n < 64) {
			if (tail == 0) {
				blk[n] = 0x80;
				tail = 1;
			}
			if (n < 56) {
				for (int i = 0; i < 8; i++)
					blk[63 - i] = (uint8_t)(bits >> (8 * i));
				tail = 2;
			}
		}
		for (int i = 0; i < 16; i++)
			w[i] = (uint32_t)blk[4 * i] << 24 | (uint32_t)blk[4 * i + 1] << 16 |
			       (uint32_t)blk[4 * i + 2] << 8 | blk[4 * i + 3];
		for (int i = 16; i < 64; i++) {
			uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
			uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
			w[i] = w[i - 16] + s0 + w[i - 7] + s1;
		}
		a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
		for (int i = 0; i < 64; i++) {
			uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) +
				      ((e & f) ^ (~e & g)) + K[i] + w[i];
			uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) +
				      ((a & b) ^ (a & c) ^ (b & c));
			hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
		}
		h[0] += a; h[1] += b; h[2] += c; h[3] += d;
		h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
	}
#undef ROR
	for (int i = 0; i < 8; i++)
		snprintf(out + 8 * i, 9, "%08x", (unsigned)h[i]);
}

/* --state=FILE: read the player's A/B state container exactly as the
 * player's state_load does and unserialize it.  The expected identity is
 * kind STATE, the name that the saves of this core carry (frog_sys.h
 * save_core; a core that no system has: its own) and the loaded ROM's identity
 * (frog_rom_identity over the bytes given to the core, as the player);
 * system and core_abi are left to the core's own check (0 = not compared). */
static int load_state_file(const char *path, const void *rom, size_t rom_size,
			   const char *rom_path)
{
	frog_ab_id_t id;
	size_t cap = retro_serialize_size(), len = 0;
	uint64_t seq = 0;
	void *buf;
	char hex[65];
	int rc;

	memset(&id, 0, sizeof id);
	id.kind = FROG_AB_KIND_STATE;
	snprintf(id.core, sizeof id.core, "%s", FROGBENCH_CORE_ID);
	for (int s = 0; s < FROG_SYS_COUNT; s++)
		if (!strcmp(frog_systems[s].core, FROGBENCH_CORE_ID))
			snprintf(id.core, sizeof id.core, "%s", frog_systems[s].save_core);
	if (rom)
		frog_rom_identity(rom, rom_size, &id.rom_size, &id.rom_crc);
	else if (frog_rom_identity_file(rom_path, &id.rom_size, &id.rom_crc) < 0)
		id.rom_size = id.rom_crc = 0;
	if (!cap)
		cap = 1;
	buf = malloc(cap);
	if (!buf)
		return -ENOMEM;
	rc = frog_ab_read(path, &id, buf, cap, &len, &seq);
	if (rc == -ENOBUFS && len > cap) {
		void *nb = realloc(buf, len);

		if (!nb) {
			free(buf);
			return -ENOMEM;
		}
		buf = nb;
		cap = len;
		rc = frog_ab_read(path, &id, buf, cap, &len, &seq);
	}
	if (rc < 0) {
		fprintf(stderr, "--state %s: frog_ab_read failed err=%d\n", path, rc);
		free(buf);
		return rc;
	}
	sha256_hex(buf, len, hex);
	if (!retro_unserialize(buf, len)) {
		fprintf(stderr, "--state %s: retro_unserialize(%zu bytes) failed\n", path, len);
		free(buf);
		return -EINVAL;
	}
	printf("state=%s seq=%llu bytes=%zu payload_sha256=%s\n", path,
	       (unsigned long long)seq, len, hex);
	free(buf);
	return 0;
}

int main(int argc, char **argv)
{
	unsigned warmup = 300, frames = 1200, prof_hz = 0;
	const char *rom = NULL;

	for (int i = 1; i < argc; i++) {
		const char *a = argv[i];
		if (!strncmp(a, "--warmup=", 9))
			warmup = (unsigned)strtoul(a + 9, NULL, 10);
		else if (!strncmp(a, "--frames=", 9))
			frames = (unsigned)strtoul(a + 9, NULL, 10);
		else if (!strcmp(a, "--profile"))
			prof_hz = 250;
		else if (!strncmp(a, "--profile=", 10))
			prof_hz = (unsigned)strtoul(a + 10, NULL, 10);
		else if (!strcmp(a, "--nohash"))
			g_hash = false;
		else if (!strncmp(a, "--system=", 9))
			g_system_dir = a + 9;
		else if (!strncmp(a, "--save=", 7))
			g_save_dir = a + 7;
		else if (!strcmp(a, "--frog2000"))
			g_frog2000 = true;
		else if (!strcmp(a, "--logvars"))
			g_logvars = true;
		else if (!strncmp(a, "--state=", 8))
			g_state = a + 8;
		else if (!strcmp(a, "--cfgmirror"))
			g_cfgmirror = true;
		else if (!strncmp(a, "--pad=", 6)) {
			if (parse_pad(a + 6) < 0) {
				fprintf(stderr, "bad --pad=%s\n", a + 6);
				return 2;
			}
		}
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
		fprintf(stderr, "usage: %s ROM [--warmup=N] [--frames=N] "
				"[--opt key=value]... [--nohash] [--system=DIR] [--save=DIR] "
				"[--frog2000] [--logvars] [--state=FILE] [--pad=SPEC]\n", argv[0]);
		return 2;
	}
	if (g_frog2000 && !FROGBENCH_CORE_ID[0]) {
		fprintf(stderr, "--frog2000: this frogbench was built without FROGBENCH_CORE_ID\n");
		return 2;
	}
	if (g_frog2000)
		fprintf(stderr, "# frog2000 options core_id=%s\n", FROGBENCH_CORE_ID);

	struct retro_system_info si = { 0 };
	retro_get_system_info(&si);
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(audio_cb);
	retro_set_audio_sample_batch(audio_batch_cb);
	retro_set_input_poll(input_poll_cb);
	retro_set_input_state(input_state_cb);
	/* Progress markers go to unbuffered stderr, so a hang or crash still
	 * shows how far the job got. */
	stage("# stage=start\n");
	clear_process_caches();
	stage("# stage=init\n");
	frog_oom_install(nomem_exit);
	retro_init();

	struct retro_game_info gi = { .path = rom };
	size_t size = 0;
	void *data = NULL;
	if (!si.need_fullpath) {
		data = read_file(rom, &size);
		if (!data) {
			int e = errno;

			fprintf(stderr, "cannot read %s%s\n", rom, e == ENOMEM ? " (no memory for the ROM buffer)" : "");
			if (e == ENOMEM)
				nomem_exit();
			return 1;
		}
		gi.data = data;
		gi.size = size;
	}
	stage("# stage=load\n");
	errno = 0;
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	/* a core that goes on without a table it wanted is slower, and its hash is the same: say so */
	if (errno == ENOMEM)
		fprintf(stderr, "# core allocations failed at load, tolerated\n");
	struct retro_system_av_info av;
	retro_get_system_av_info(&av);
	if (g_state) {
		stage("# stage=state\n");
		if (load_state_file(g_state, data, size, rom) < 0)
			return 1;
	}

	if (frog_perf_start)
		frog_perf_start(g_cfgmirror);
	else if (g_cfgmirror)
		printf("cfg_mirror unsupported (no device counters in this build)\n");
	for (unsigned i = 0; i < warmup; i++, g_frame_no++) {
		if (i % 150 == 0)
			stage("# stage=warmup frame=%u\n", i);
		retro_run();
	}
	stage("# stage=measure frames=%u\n", frames);

	double *ft = frames ? malloc(frames * sizeof *ft) : NULL;
	if (prof_hz && prof_start(prof_hz) < 0)
		prof_hz = 0;
	if (frog_perf_window)
		frog_perf_window(1);
	double t_all = now_us(), cb_start = g_cb_us;
	for (unsigned i = 0; i < frames; i++, g_frame_no++) {
		double t0 = now_us(), cb0 = g_cb_us;
		retro_run();
		ft[i] = now_us() - t0 - (g_cb_us - cb0);
		if (frog_perf_frame)
			frog_perf_frame();
	}
	double hash_total = g_cb_us - cb_start;
	t_all = now_us() - t_all - hash_total;
	if (prof_hz)
		prof_stop();
	if (frog_perf_window)
		frog_perf_window(0);

	{
		/* Record the CPU clock so device results can be calibrated. */
		const char *paths[] = {
			"/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq",
			"/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq",
		};
		for (unsigned i = 0; i < 2; i++) {
			FILE *cf = fopen_ro(paths[i]);
			unsigned long khz = 0;
			if (cf && fscanf(cf, "%lu", &khz) == 1) {
				printf("cpu_khz=%lu\n", khz);
				fclose(cf);
				break;
			}
			if (cf)
				fclose(cf);
		}
	}
	printf("core=%s %s\n", si.library_name, si.library_version);
	printf("rom=%s size=%zu fps_target=%.3f geometry=%ux%u\n", rom, size,
	       av.timing.fps, g_last_w, g_last_h);
	printf("warmup=%u frames=%u audio_frames=%llu\n", warmup, frames,
	       (unsigned long long)g_audio_frames);
	if (g_hash)
		printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
		       (unsigned long long)g_video_hash,
		       (unsigned long long)g_audio_hash);
	if (frames) {
		qsort(ft, frames, sizeof *ft, cmp_double);
		double mean = t_all / frames;
		printf("frame_us mean=%.1f p50=%.1f p90=%.1f p99=%.1f max=%.1f\n",
		       mean, ft[frames / 2], ft[frames * 9 / 10],
		       ft[frames * 99 / 100], ft[frames - 1]);
		printf("uncapped_fps=%.2f realtime_pct=%.1f\n", 1e6 / mean,
		       100.0 * (1e6 / mean) / av.timing.fps);
		printf("excluded_hash_us_per_frame=%.1f\n", hash_total / frames);
	}
	if (frogcore_stats) {
		const char *stats = frogcore_stats();
		if (stats && *stats)
			printf("core_stats %s\n", stats);
	}
	if (frog_perf_report)
		frog_perf_report();
	if (prof_hz)
		prof_report(argv[0], prof_hz);
	retro_unload_game();
	retro_deinit();
	free(ft);
	frog_rombuf_free(data, size);
	return 0;
}
