/* SPDX-License-Identifier: MIT
 *
 * frogbench: headless, deterministic libretro benchmark host.
 *
 * Statically linked against one libretro core archive.  Runs a ROM for a
 * fixed number of frames with a scripted joypad, then prints:
 *   - wall-clock frame statistics (meaningful on the SF2000 itself),
 *   - a hash over every presented frame and every audio sample ("v2": two
 *     32-bit multiply-xor lanes over 32-bit words; time spent hashing is
 *     measured and excluded from the frame times)
 *     (bit-exactness oracle: an optimisation must not change it).
 *
 * Under qemu-user with the insn/cache plugins the harness is used for
 * deterministic instruction and cache-miss counts.  Run once with
 * --frames=0 (warm-up only) and once with --frames=N and subtract, so
 * ROM loading and warm-up are excluded from the measurement.
 *
 * Usage: frogbench ROM [--warmup=N] [--frames=N] [--opt key=value]... [--profile[=HZ]]
 *                      [--nohash] [--system=DIR]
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
#include <unistd.h>
#include <signal.h>
#include <sys/time.h>
#include <ucontext.h>
#ifdef __mips__
#include <sys/cachectl.h>
extern int cacheflush(void *address, int bytes, int cache);
#endif

#include "libretro.h"

#define MAX_OPTS 32

static struct { const char *key; const char *value; } g_opts[MAX_OPTS];
static unsigned g_nopts;
static const char *g_system_dir = ".";
static bool g_hash = true;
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
	if (!__executable_start || !etext || etext <= __executable_start) {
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
	FILE *f = fopen(path, "r");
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
	FILE *maps = fopen("/proc/self/maps", "r");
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
				"[--opt key=value]... [--nohash] [--system=DIR]\n", argv[0]);
		return 2;
	}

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
	stage("# stage=load\n");
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "retro_load_game failed\n");
		return 1;
	}
	struct retro_system_av_info av;
	retro_get_system_av_info(&av);

	for (unsigned i = 0; i < warmup; i++, g_frame_no++) {
		if (i % 150 == 0)
			stage("# stage=warmup frame=%u\n", i);
		retro_run();
	}
	stage("# stage=measure frames=%u\n", frames);

	double *ft = frames ? malloc(frames * sizeof *ft) : NULL;
	if (prof_hz && prof_start(prof_hz) < 0)
		prof_hz = 0;
	double t_all = now_us(), cb_start = g_cb_us;
	for (unsigned i = 0; i < frames; i++, g_frame_no++) {
		double t0 = now_us(), cb0 = g_cb_us;
		retro_run();
		ft[i] = now_us() - t0 - (g_cb_us - cb0);
	}
	double hash_total = g_cb_us - cb_start;
	t_all = now_us() - t_all - hash_total;
	if (prof_hz)
		prof_stop();

	{
		/* Record the CPU clock so device results can be calibrated. */
		const char *paths[] = {
			"/sys/devices/system/cpu/cpu0/cpufreq/scaling_cur_freq",
			"/sys/devices/system/cpu/cpu0/cpufreq/cpuinfo_cur_freq",
		};
		for (unsigned i = 0; i < 2; i++) {
			FILE *cf = fopen(paths[i], "r");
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
	if (prof_hz)
		prof_report(argv[0], prof_hz);
	retro_unload_game();
	retro_deinit();
	free(ft);
	free(data);
	return 0;
}
