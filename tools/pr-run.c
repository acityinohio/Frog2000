/* SPDX-License-Identifier: MIT
 *
 * tools/pr-run.c: runs one core without a console for tools/pr-speed.py.
 *
 *   pr-run ROM --frames=N [--script=FILE] [--load=FILE] [--save=F] [--reset=F]
 *          [--clock=SECONDS] [--skip=MASK] [--quiet]
 *
 * Everything the core gives back goes to stdout as records, and whoever reads
 * them compares; this program has no opinion.  A record is a head of four
 * 32-bit words (magic, kind, a, number of bytes) and its bytes:
 *     I   what the core says about itself      A  sound of this frame
 *     V   picture (a = width << 16 | height)   D  no new picture in this frame
 *     M   memory (a = libretro's id)           S  a saved state
 *     Q   a question for a setting             F  a frame begins (a = its number)
 *     E   the end (a = frames)
 * Memory comes every 60 frames and at the end.
 *
 * --script   lines "FRAME MASK" (hex, bit = libretro's number of the button)
 * --load     a state (the bytes of an S record) before the first frame
 * --save=F   the state before frame F, --reset=F: the reset button before frame F
 * --clock    what time() says, and it moves with the frames; default 0
 * --skip     (hex) frame F is one that nobody will see when bit F % 32 is set
 * --quiet    only E records, and pr_frame() is called before each frame: for
 *            the cost model (pr-cost.c counts between two calls)
 */
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "libretro.h"
#include "frog_coreopts.h"

static unsigned frame, nscript, at;
static struct { unsigned frame, mask; } *script;
static uint32_t mask, clock_base, skip;
static bool quiet;
static int bpp = 2;
static bool seen;
static uint8_t out[1 << 16];
static size_t nout;
static int rec = 1;

static void flush(void)
{
	size_t k = 0;

	while (k < nout) {
		ssize_t w = write(rec, out + k, nout - k);

		if (w <= 0)
			_exit(9);
		k += (size_t)w;
	}
	nout = 0;
}

static void put(const void *p, size_t n)
{
	const uint8_t *q = p;

	while (n) {
		size_t k = sizeof(out) - nout < n ? sizeof(out) - nout : n;

		memcpy(out + nout, q, k);
		nout += k;
		q += k;
		n -= k;
		if (nout == sizeof(out))
			flush();
	}
}

static void head(int kind, uint32_t a, size_t n)
{
	uint32_t h[4] = { 0x46524f47, (uint32_t)kind, a, (uint32_t)n };

	put(h, sizeof(h));
}

static void record(int kind, uint32_t a, const void *p, size_t n)
{
	if (quiet && kind != 'E')
		return;
	head(kind, a, n);
	put(p, n);
}

/* the clock, for a core that asks: the same in every run */
time_t __wrap_time(time_t *t);
int __wrap_gettimeofday(struct timeval *tv, void *z);
int __wrap_clock_gettime(clockid_t id, struct timespec *ts);

time_t __wrap_time(time_t *t)
{
	time_t v = (time_t)(clock_base + frame / 60);

	if (t)
		*t = v;
	return v;
}

int __wrap_gettimeofday(struct timeval *tv, void *z)
{
	(void)z;
	tv->tv_sec = __wrap_time(NULL);
	tv->tv_usec = (suseconds_t)(frame % 60 * 16666);
	return 0;
}

int __wrap_clock_gettime(clockid_t id, struct timespec *ts)
{
	(void)id;
	ts->tv_sec = __wrap_time(NULL);
	ts->tv_nsec = (long)(frame % 60) * 16666000;
	return 0;
}

static void log_cb(enum retro_log_level level, const char *fmt, ...)
{
	(void)level;
	(void)fmt;
}

static bool env_cb(unsigned cmd, void *data)
{
	switch (cmd) {
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = log_cb;
		return true;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		bpp = *(const enum retro_pixel_format *)data == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
		record('I', cmd, data, 4);
		return true;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = "/nowhere";
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *v = data;

		if (!v || !v->key)
			return false;
		v->value = frog_core_option(PR_CORE, v->key);
		if (!frame)
			record('Q', 0, v->key, strlen(v->key));
		return v->value != NULL;
	}
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		if (!skip)
			return false;
		*(int *)data = skip >> frame % 32 & 1 ? 2 : 3;
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		*(unsigned *)data = 0;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		record('I', cmd, data, sizeof(struct retro_game_geometry));
		return true;
	case RETRO_ENVIRONMENT_SET_VARIABLES:
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
	case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
	case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
	case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
		return true;
	default:
		return false;
	}
}

static void video_cb(const void *data, unsigned w, unsigned h, size_t pitch)
{
	if (quiet || !data)
		return;
	seen = true;
	head('V', w << 16 | h, (size_t)w * h * (size_t)bpp);
	for (unsigned y = 0; y < h; y++)
		put((const char *)data + y * pitch, (size_t)w * (size_t)bpp);
}

static size_t batch_cb(const int16_t *d, size_t n)
{
	record('A', 0, d, n * 4);
	return n;
}

static void sample_cb(int16_t l, int16_t r)
{
	int16_t s[2] = { l, r };

	batch_cb(s, 1);
}

static void poll_cb(void)
{
	while (at < nscript && script[at].frame <= frame)
		mask = script[at++].mask;
}

static int16_t input_cb(unsigned port, unsigned dev, unsigned i, unsigned id)
{
	(void)i;
	if (port || dev != RETRO_DEVICE_JOYPAD)
		return 0;
	return (int16_t)(id < 16 ? mask >> id & 1 : mask);
}

static void memory(void)
{
	static const unsigned ids[] = { RETRO_MEMORY_SAVE_RAM, RETRO_MEMORY_RTC, RETRO_MEMORY_SYSTEM_RAM,
					RETRO_MEMORY_VIDEO_RAM };

	for (unsigned k = 0; k < 4 && !quiet; k++) {
		const void *p = retro_get_memory_data(ids[k]);

		record('M', ids[k], p, p ? retro_get_memory_size(ids[k]) : 0);
	}
}

static void *slurp(const char *path, size_t *n)
{
	FILE *f = fopen(path, "rb");
	void *p;

	if (!f || fseek(f, 0, SEEK_END) || (*n = (size_t)ftell(f)) == 0 || fseek(f, 0, SEEK_SET) ||
	    !(p = malloc(*n + 1)) || fread(p, 1, *n, f) != *n) {
		fprintf(stderr, "pr-run: cannot read %s\n", path);
		exit(2);
	}
	fclose(f);
	((char *)p)[*n] = 0;
	return p;
}

/* tools/pr-cost.c counts from one call to the next */
void pr_frame(void);
__attribute__((noinline, noclone)) void pr_frame(void) { __asm__ volatile("" ::: "memory"); }

int main(int argc, char **argv)
{
	unsigned frames = 0, save = ~0u, reset = ~0u;
	const char *load = NULL, *rom = NULL;
	struct retro_system_info si;
	struct retro_system_av_info av;
	struct retro_game_info gi;
	size_t n = 0;

	/* what a core prints is not a record */
	rec = dup(1);
	dup2(2, 1);
	for (int i = 1; i < argc; i++) {
		char *a = argv[i], *v = strchr(a, '=');

		v = v ? v + 1 : a + strlen(a);
		if (!strncmp(a, "--frames=", 9))
			frames = (unsigned)strtoul(v, NULL, 10);
		else if (!strncmp(a, "--save=", 7))
			save = (unsigned)strtoul(v, NULL, 10);
		else if (!strncmp(a, "--reset=", 8))
			reset = (unsigned)strtoul(v, NULL, 10);
		else if (!strncmp(a, "--clock=", 8))
			clock_base = (uint32_t)strtoul(v, NULL, 10);
		else if (!strncmp(a, "--skip=", 7))
			skip = (uint32_t)strtoul(v, NULL, 16);
		else if (!strncmp(a, "--load=", 7))
			load = v;
		else if (!strcmp(a, "--quiet"))
			quiet = true;
		else if (!strncmp(a, "--script=", 9)) {
			char *t = slurp(v, &n), *e;

			script = calloc(n / 4 + 1, sizeof(*script));
			for (;; nscript++) {
				script[nscript].frame = (unsigned)strtoul(t, &e, 10);
				if (e == t)
					break;
				script[nscript].mask = (unsigned)strtoul(e, &t, 16);
			}
		} else if (a[0] != '-' && !rom)
			rom = a;
		else {
			fprintf(stderr, "pr-run: what is %s?\n", a);
			return 2;
		}
	}
	if (!rom)
		return 2;
	memset(&gi, 0, sizeof(gi));
	gi.path = rom;
	retro_set_environment(env_cb);
	retro_set_video_refresh(video_cb);
	retro_set_audio_sample(sample_cb);
	retro_set_audio_sample_batch(batch_cb);
	retro_set_input_poll(poll_cb);
	retro_set_input_state(input_cb);
	memset(&si, 0, sizeof(si));
	retro_get_system_info(&si);
	retro_init();
	if (!si.need_fullpath) {
		gi.data = slurp(rom, &n);
		gi.size = n;
	}
	if (!retro_load_game(&gi)) {
		fprintf(stderr, "pr-run: the core does not load it\n");
		return 3;
	}
	memset(&av, 0, sizeof(av));
	retro_get_system_av_info(&av);
	record('I', 0, &av, sizeof(av));
	retro_set_controller_port_device(0, RETRO_DEVICE_JOYPAD);
	if (load) {
		void *p = slurp(load, &n);

		if (!retro_unserialize(p, n)) {
			fprintf(stderr, "pr-run: the core does not take the state\n");
			return 4;
		}
		free(p);
	}
	for (; frame < frames; frame++) {
		record('F', frame, NULL, 0);
		if (frame == save) {
			size_t cap = retro_serialize_size();
			void *p = calloc(1, cap + 1);

			if (!p || !retro_serialize(p, cap))
				cap = 0;
			record('S', frame, p, cap);
			free(p);
		}
		if (frame == reset)
			retro_reset();
		seen = false;
		pr_frame();
		retro_run();
		if (!seen)
			record('D', 0, NULL, 0);
		if (frame % 60 == 59)
			memory();
	}
	pr_frame();
	memory();
	retro_unload_game();
	retro_deinit();
	record('E', frame, NULL, 0);
	flush();
	return 0;
}
