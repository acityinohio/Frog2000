// SPDX-License-Identifier: MIT
/*
 * Frog2000 per-core player (docs/design.md §6).
 *
 * Copyright (c) 2026 SF2000 Linux frontend contributors.
 * Forked from frog2k-linux-frontend src/main.c (MIT, see the licence text
 * below); Frog2000 changes are MIT as well.
 *
 * Permission is hereby granted, free of charge, to any person obtaining a
 * copy of this software and associated documentation files (the
 * "Software"), to deal in the Software without restriction, including
 * without limitation the rights to use, copy, modify, merge, publish,
 * distribute, sublicense, and/or sell copies of the Software, and to permit
 * persons to whom the Software is furnished to do so, subject to the
 * following conditions:
 *
 * The above copyright notice and this permission notice shall be included
 * in all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
 * OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
 * MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN
 * NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
 * DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
 * OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE
 * USE OR OTHER DEALINGS IN THE SOFTWARE.
 *
 * Kept from main.c (docs/design.md §6.1): the GE present paths, raw ALSA with rate
 * feedback and declicked underrun, the pacer, the fault handler with its
 * kmsg crash record and retained ring.  Removed (§6.2): logd handshakes and
 * identity hash, the per-frame alarm, metrics, START+RIGHT, READY_MARKER,
 * evdev, the options UI, fast-forward/frameskip menus, numbered SF2KST01
 * state slots, in-loop fsync, the start-up framebuffer memset and the
 * /proc/cmdline switches.  Added: argv (§6.3), frog_pad input with the
 * chord filter (§6.4), the pause menu (§6.5), A/B battery saves (§6.6), the
 * low-battery badge overlay (§6.7), render-skip (§6.8), padded geometry
 * (§6.9) and bench mode (§6.10).
 *
 * FROG_HOST builds (qemu-user tests) keep every line of the device code and
 * redirect its system calls at the boundary (host/host_io.h): a software GE
 * (host/soft_ge.c), a WAV-writing ALSA stand-in, a 320x240 memory
 * framebuffer and a virtual monotonic clock.
 */

#define _GNU_SOURCE
#include <libretro.h>
#include "ge_api.h"
#include "hc15xx_retained.h"
#include "sf2000_pacer.h"
#include "frog_ab.h"
#include "frog_batt.h"
#include "frog_coreopts.h"
#include "frog_draw.h"
#include "frog_hw.h"
#include "frog_log.h"
#include "frog_pad.h"
#include "frog_panel.h"
#include "frog_resample.h"
#include "frog_follow.h"
#include "frog_screen.h"
#include "frog_snd.h"
#include "frog_tick.h"
#include "frog_sys.h"
#include "frog_zip.h"
#include "badge.h"
#include "render_log.h"
#include "chord.h"
#include "content.h"
#include "hashv2.h"
#include "padmap.h"
#include "pausemenu.h"
#include "saves.h"
#include "statepic.h"
#include "tearcheck.h"
#ifdef FROG_SUPERFX
#include "superfx.h"
#endif

#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <limits.h>
#include <inttypes.h>
#include <poll.h>
#include <signal.h>
#include <sound/asound.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/utsname.h>
#include <sys/stat.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>

#ifdef __mips__
#include <sys/cachectl.h>
extern int cacheflush(void *address, int bytes, int cache);
#endif

#ifdef FROG_HOST
#include "host/host_io.h"
#endif

#ifndef FROG_CORE_ABI
#error "build with -DFROG_CORE_ABI=<abi from OUT/cores/<core>.info>"
#endif
#ifndef FROG_CORE_ID
#error "build with -DFROG_CORE_ID=\"<core>\""
#endif
#ifndef FROG_CORE_OPTS /* whose fixed options (build.sh: only for a core that is no card's any more) */
#define FROG_CORE_OPTS FROG_CORE_ID
#endif
#ifndef RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE
#define RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE (81 | RETRO_ENVIRONMENT_EXPERIMENTAL)
#endif
#define AUDIO_BUFFER_SAMPLES 16384u
#define AUDIO_SUSTAIN_SAMPLES 1024u
#define AUDIO_DROP_SAMPLES 1024u
#define AUDIO_CONVERT_SAMPLES 1024u
#define AUDIO_OUTPUT_RATE 32000u
_Static_assert((AUDIO_SUSTAIN_SAMPLES & (AUDIO_SUSTAIN_SAMPLES - 1u)) == 0,
	"AUDIO_SUSTAIN_SAMPLES must be a power of two");
/*
 * When a slow core cannot keep the DMA ring at its target delay, the
 * frontend sustains by repeating the most recent audio.  Sustains fire
 * only when the ring drains below the low water mark (one larger block
 * instead of a per-frame trickle), and every repeat boundary - fresh to
 * repeat, repeat loop wrap, and repeat back to fresh - is declicked with
 * a short linear ramp, so a starved session sounds like the music briefly
 * fluttering rather than a per-frame click train.  Repeat blocks also
 * decay (x160/256 per chunk, floor x32/256) toward a quiet tail.
 */
#define AUDIO_SUSTAIN_DECAY 160u
#define AUDIO_SUSTAIN_FLOOR 32u
#define AUDIO_DECLICK_SAMPLES 64u

/*
 * Full waveform diagnostics require two extra passes over every sample sent
 * to the mono DAC.  They are useful while diagnosing crackle, but are not
 * part of playback and become material when a slow core also needs several
 * million sustained samples.  Keep the counters in the metric ABI, while
 * compiling the sample-by-sample analysis out of production builds.
 */
#ifndef SF2000_AUDIO_WAVEFORM_METRICS
#define SF2000_AUDIO_WAVEFORM_METRICS 0
#endif

/*
 * Audio sink (docs/design.md §6.5 "Audio", round 4): the rate, the queue target
 * and the rate control come from frog_snd.h / frog_resample.h.  Every core
 * is still asked for AUDIO_OUTPUT_RATE (32 kHz: the cores' own output, and
 * with it every frogbench audio hash, is unchanged); the player resamples
 * to the configuration's sink rate (44.1 kHz for the card's one set-up,
 * Speaker B).  Round 5: below FROG_RC_SUSTAIN_MS (72 ms) the queue is
 * refilled with faded silence up to the target (audio_refill_sustain), as
 * the last resort for cores further behind than the rate control's
 * stretch; nothing is repeated.
 */
#define AUDIO_FEEDBACK_INTERVAL 8u
#define CORE_LOAD_TIMEOUT_SECONDS 30u
#define CORE_INIT_TIMEOUT_SECONDS 15u
/* Hang watchdog (docs/design.md §6.2): alarm(5), re-armed every 60 frames and
 * around saves and the pause loop; it exits with FROG_EXIT_HANG. */
#ifdef FROG_HOST
#define HANG_TIMEOUT_SECONDS host_hang_seconds() /* $FROG_HOST_HANG_S, default 5 */
#else
#define HANG_TIMEOUT_SECONDS 5u
#endif
#define HANG_REARM_FRAMES 60u
#define AUDIO_CONVERT_CAPACITY (AUDIO_CONVERT_SAMPLES * 8u)
#define AUDIO_WRITE_CHUNK 1024u
#define GE_SOURCE_BUFFERS 3u
#define GE_SOURCE_MAX_WIDTH 512u
#define GE_SOURCE_MAX_HEIGHT 320u
#define GE_SOURCE_STRIDE (GE_SOURCE_MAX_WIDTH * sizeof(uint16_t))
#define GE_FPS_LEFT_WIDTH 48u
#define GE_FPS_LEFT_HEIGHT 11u
#define GE_FPS_RIGHT_WIDTH 36u
#define GE_FPS_RIGHT_HEIGHT 21u
#define GE_FPS_OVERLAY_ALIGN 32u
/* The low-battery badge (docs/design.md §6.7): one 112x16 RGB565 overlay carved
 * from the headroom under the 1 MiB GE slab, after the FPS strips. */
#define GE_BADGE_WIDTH ((unsigned)FROG_BADGE_W)
#define GE_BADGE_HEIGHT ((unsigned)FROG_BADGE_H)
#define PAUSE_WIDTH 320u
#define PAUSE_HEIGHT 240u


struct host {
	int fb_fd;
	uint16_t *fb;
	size_t fb_bytes;
	unsigned fb_width, fb_height, fb_stride;
	uint32_t fb_phys;
	hcge_context ge_storage;
	hcge_context *ge;
	uint16_t *ge_source[GE_SOURCE_BUFFERS];
	uint32_t ge_source_phys[GE_SOURCE_BUFFERS];
	uint32_t ge_source_handle[GE_SOURCE_BUFFERS];
	size_t ge_source_bytes;
	/* The raw QPSX FPS strips live in the tail of the same contiguous GE
	 * allocation as the staging surfaces. They are cleaned only when their
	 * once-per-second contents change, not once per frame. */
	uint16_t *ge_fps_overlay[2];
	uint32_t ge_fps_overlay_phys[2];
	uint32_t ge_fps_overlay_hash[2];
	unsigned ge_fps_overlay_width[2];
	unsigned ge_fps_overlay_height[2];
	int ge_fps_overlay_valid[2];
	uint16_t *ge_badge;
	uint32_t ge_badge_phys;
	unsigned ge_width, ge_height, ge_buffers, ge_next, ge_pending;
	struct frog_pcm pcm;
	unsigned audio_rate, audio_head, audio_count;
	unsigned audio_tail_write, audio_tail_count, audio_tail_play;
	unsigned audio_resample_rate; /* applied (nominal + rate control) */
	unsigned audio_sink_rate;     /* the stream's nominal rate */
	unsigned audio_target, audio_sustain; /* frames */
	snd_pcm_sframes_t audio_delay;
	struct frog_rs resampler;
	int16_t audio_buffer[AUDIO_BUFFER_SAMPLES];
	int16_t audio_tail[AUDIO_SUSTAIN_SAMPLES];
	enum retro_pixel_format format;
	double fps;
	const char *system_dir;
	const char *save_dir;
};

/* Optional GE-composited diagnostic strips supplied by the QPSX core.  They
 * remain valid for the duration of sf2000_video_vram_fps(), so no copy or
 * full-frame CPU conversion is needed. */
struct ge_overlay_request {
	const void *data;
	uint32_t source_phys;
	unsigned width;
	unsigned height;
	size_t pitch;
	unsigned x;
	unsigned y;
};

static struct ge_overlay_request raw_overlays[2];
static unsigned raw_overlay_count;
static unsigned ge_fps_overlay_logged;
static unsigned ge_fps_overlay_source_logged;

static struct host host = { .fb_fd = -1, .pcm = { .fd = -1 },
	.format = RETRO_PIXEL_FORMAT_0RGB1555, .fps = 60.0 };
static volatile sig_atomic_t stopping;
static int first_frame;
/* GE path counters (formerly part of the metrics window); bench mode and
 * the FROG_HOST frame log report them. */
static struct sf2000_pacer pacer;
static unsigned interval_ge_stage_frames;
static unsigned interval_buffered_frames;
static unsigned audio_sustain_factor = 256u;
static int audio_last_output;
static unsigned audio_sustaining;
#if SF2000_AUDIO_WAVEFORM_METRICS
static int audio_last_sample;
#endif

static unsigned loading_game;
static char core_said[96]; /* why the core does not take the game, while it loads */
static int core_watchdog_kmsg_fd = -1;
static volatile sig_atomic_t core_watchdog_stage;
static uint16_t pause_pixels[PAUSE_WIDTH * PAUSE_HEIGHT];
static unsigned pause_frame_writes;
static unsigned pause_ge_disabled;
static unsigned pause_ge_presented;
static unsigned ge_raw_logged;

/* ---- Frog2000 player state ---- */
static const frog_system_info_t *sysinfo; /* --system */
static int sys_id = -1;
static const char *arg_rom, *arg_key, *arg_name;
static int arg_batt = -1;              /* --batt (q8), -1 when absent */
static unsigned bench_mode, bench_frames, bench_warmup;
static uint64_t bench_frame_no;        /* frogbench g_frame_no */
static uint64_t bench_video_hash = FROG_HASHV2_BASIS;
static uint64_t bench_audio_hash = FROG_HASHV2_BASIS;
static uint64_t bench_audio_frames;
static unsigned bench_last_w, bench_last_h;
static double bench_cb_us;
static uint64_t frame_no;              /* emulated frames since load */
static unsigned batt_edges;            /* FROG_SRAM_EDGE_* not yet handled */
static uint32_t core_pad;              /* RETRO_DEVICE_ID_JOYPAD_* bits */
static unsigned live_s;                 /* --live: seconds of play, 0: a player at the pad */
static int tear_check;                  /* --tear-check: its picture in place of the core's */
static uint32_t pad_phys;              /* FROG_BTN_* held (this frame) */
static frog_chord_t chord;
static frog_batt_t batt;
static int cutoff_now(void);
static frog_badge_t badge;
static int badge_visible;
static unsigned badge_src_x, badge_src_w;
static int av_skip;                    /* this frame: audio only */
static unsigned skip_run, speed_skipped, speed_late;
static frog_ab_id_t state_id;          /* identity of state containers */
static char state_path[FROG_PATH_MAX]; /* state_file() */
static void *state_buf;
static size_t state_cap;
static int pic_sending;                /* a picture (or the slot's file) is being written */
static int pic_busy;                   /* picture_frame() has something to do */
static char tmp_rom_path[FROG_PATH_MAX]; /* extracted zip, deleted on exit */
static volatile sig_atomic_t tmp_rom_set;
static int tmp_rom_on_sd; /* the extraction went to the SD fallback */
/* content.h: the ROM's exact-size mapping (memory cores), released after
 * retro_load_game (the cores copy it) or at exit. */
static void *rom_map;
static size_t rom_map_size;
static int pad_geometry;               /* 1 GB/GBC pillarbox, 2 GBA letterbox */
static unsigned pad_cleared[GE_SOURCE_BUFFERS + 1]; /* + the CPU buffer */
static unsigned pad_w, pad_h;          /* padded source size */
static unsigned pad_x, pad_y;          /* offset of the core image */
static uint64_t present_us_total, run_us_total, audio_us_total;
/* docs/design.md §7: optional core counters, defined next to retro_run. */
extern const char *frogcore_stats(void) __attribute__((weak));
extern uint32_t reg[] __attribute__((weak));
extern uint16_t *gba_screen_pixels __attribute__((weak));
static struct {
	unsigned generated, submitted, dropped, sustained, sustain_events;
	unsigned glitches;      /* delay readings held back as pointer glitches */
	unsigned peak, clicks, nearclip, eagain, xruns;
	/* Per-window crackle telemetry on the DAC-bound stream.  enq_* covers
	 * every sample actually queued (sustain, declick, decay and resample
	 * included); gen_* covers the core's generated stream alone, so
	 * enq_hf_ratio vs gen_hf_ratio shows how much high-frequency energy
	 * the frontend adds.  Ratios are first-difference energy / L1 energy
	 * scaled x1000; enq_clicks counts hard jumps in the output stream. */
	unsigned gen_hf, gen_l1, enq_hf, enq_l1, enq_clicks;
} audio_metrics;

static void log_kmsg(const char *message)
{
	char line[384];
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	int length;

	if (fd < 0)
		return;
	length = snprintf(line, sizeof(line), "<6>frog2000-player: %s", message);
	if (length > 0) {
		if (write(fd, line, (size_t)length) < 0) {
			/* best-effort kmsg telemetry */
		}
	}
	close(fd);
}

/*
 * A core is a statically linked executable on the NOMMU image, so opening a
 * different core starts a fresh process but does not guarantee that every
 * physically indexed cache line left by the previous process has been
 * invalidated.  BCACHE covers both the I- and D-cache; flush every private
 * executable/data mapping once at the process boundary.  Shared device
 * mappings (framebuffer/GE) are deliberately left
 * alone: they are maintained by their own cache-clean calls and passing a
 * device VMA to cacheflush is not portable across the vendor kernels.
 */
/* not inlined, as pacer_place(): inlining it into main() moves main()'s
 * stack frame (test/layout-player.sh) */
static __attribute__((noinline)) void clear_core_open_caches(void)
{
#ifdef __mips__
	FILE *maps;
	char line[320];
	unsigned ranges = 0;
	unsigned errors = 0;
	uint64_t bytes = 0;

	{
		/* uClibc-ng has no fopen "e" mode: open O_CLOEXEC, then fdopen. */
		int maps_fd = open("/proc/self/maps", O_RDONLY | O_CLOEXEC);

		maps = maps_fd >= 0 ? fdopen(maps_fd, "r") : NULL;
		if (!maps && maps_fd >= 0)
			close(maps_fd);
	}
	if (!maps) {
		char details[128];

		snprintf(details, sizeof(details),
			"core_cache_clear=maps-open-failed errno=%d\n", errno);
		log_kmsg(details);
		return;
	}
	while (fgets(line, sizeof(line), maps)) {
		unsigned long start;
		unsigned long end;
		char perms[5];
		char pathname[192];
		int fields;
		unsigned long cursor;

		pathname[0] = '\0';
		fields = sscanf(line, "%lx-%lx %4s %*s %*s %*s %191[^\n]",
			&start, &end, perms, pathname);
		if (fields < 3 || end <= start || perms[3] != 'p')
			continue;
		/* cacheflush takes an int byte count on the SF2000 ABI. */
		cursor = start;
		while (cursor < end) {
			unsigned long chunk = end - cursor;

			if (chunk > (unsigned long)INT_MAX)
				chunk = (unsigned long)INT_MAX;
			if (cacheflush((void *)(uintptr_t)cursor, (int)chunk,
					BCACHE) < 0)
				errors++;
			ranges++;
			bytes += chunk;
			cursor += chunk;
		}
	}
	fclose(maps);
	{
		char details[160];

		snprintf(details, sizeof(details),
			"core_cache_clear=whole-id-private-maps ranges=%u bytes=%" PRIu64
			" errors=%u\n", ranges, bytes, errors);
		log_kmsg(details);
	}
#else
	log_kmsg("core_cache_clear=host-none\n");
#endif
}

void unifrog_core_load_progress(const char *stage, unsigned current,
	unsigned total)
{
	char message[160];
	snprintf(message, sizeof(message), "load %s %u/%u\n", stage, current,
		total);
	log_kmsg(message);
}

static void stop_signal(int signal_number)
{
	(void)signal_number;
	stopping = 1;
}

/* Async-signal-safe: remove the extracted zip ROM (docs/design.md §6.10 path cores). */
static void unlink_tmp_rom(void)
{
	if (tmp_rom_set)
		(void)unlink(tmp_rom_path);
}

/* docs/design.md §2 "Large ROMs and memory": the ROM, or a core's own copy of it,
 * did not fit.  The launcher says "Not enough memory to load this game".
 * Also reached from oom.cpp's terminate handler (a core's operator new
 * threw std::bad_alloc, in the middle of the core): no heap, no core. */
void frog_player_nomem(void)
{
	static const char message[] =
		"<3>frog2000-player: not enough memory to load the game\n";

	if (core_watchdog_kmsg_fd >= 0 &&
		write(core_watchdog_kmsg_fd, message, sizeof(message) - 1u) < 0) {
		/* best-effort record */
	}
	if (write(2, message + 3, sizeof(message) - 4u) < 0) {
		/* best-effort record (bench mode: the results file) */
	}
	(void)frog_ab_wait();
	unlink_tmp_rom();
	{
		size_t first = 0;
		int failed = content_alloc_failed(&first);

		if (failed)
			frog_mark("player core allocations failed=%d first_bytes=%zu", failed, first);
	}
	frog_mark("player exit status=%d reason=nomem", FROG_EXIT_NOMEM);
	frog_flip_rehome_fast(); /* the home page for the launcher */
	_exit(FROG_EXIT_NOMEM);
}

static void core_load_timeout_signal(int signal_number)
{
	static const char init_message[] =
		"<3>frog2000-player: core init timeout\n";
	static const char load_message[] =
		"<3>frog2000-player: core load timeout\n";
	static const char run_message[] =
		"<3>frog2000-player: hang watchdog\n";
	const char *message = core_watchdog_stage == 3 ? run_message :
		core_watchdog_stage == 2 ? load_message : init_message;
	size_t message_length = core_watchdog_stage == 3 ?
		sizeof(run_message) - 1u : core_watchdog_stage == 2 ?
		sizeof(load_message) - 1u : sizeof(init_message) - 1u;

	(void)signal_number;
	if (core_watchdog_kmsg_fd >= 0 &&
		write(core_watchdog_kmsg_fd, message, message_length) < 0) {
		/* best-effort timeout record */
	}
#ifdef FROG_SUPERFX
	/* first: what follows waits for a child and touches the screen */
	superfx_crash(0, 0, cutoff_now());
#endif
	(void)frog_ab_wait();
	unlink_tmp_rom();
	frog_flip_rehome_fast(); /* the home page for the launcher */
	_exit(FROG_EXIT_HANG);
}

static char *append_hex(char *output, unsigned long long value)
{
	static const char digits[] = "0123456789abcdef";
	int shift;

	*output++ = '0';
	*output++ = 'x';
	for (shift = 60; shift >= 0; shift -= 4)
		*output++ = digits[(value >> shift) & 15];
	return output;
}

static void fault_signal(int signal_number, siginfo_t *info, void *context)
{
	char message[320];
	ucontext_t *machine = context;
	char *cursor = message;
	unsigned long long pc = machine ? machine->uc_mcontext.pc : 0;
	unsigned long long cause = 0, badvaddr = 0, sp = 0, ra = 0;
	int fd;

#ifdef __mips__
	if (machine) {
		cause = machine->uc_mcontext.hi1;
		badvaddr = machine->uc_mcontext.lo1;
		sp = machine->uc_mcontext.gregs[29];
		ra = machine->uc_mcontext.gregs[31];
	}
#endif
	memcpy(cursor, "<3>frog2000-player: fatal signal=", 33);
	cursor += 33;
	*cursor++ = (char)('0' + signal_number / 10);
	*cursor++ = (char)('0' + signal_number % 10);
	memcpy(cursor, " pc=", 4);
	cursor += 4;
	cursor = append_hex(cursor, pc);
	memcpy(cursor, " insn=", 6);
	cursor += 6;
	/*
	 * A signal handler cannot safely dereference the reported PC: SIGBUS
	 * may describe an unmapped or unaligned instruction address, and a
	 * second fault here hides the exception that we are trying to report.
	 * The kernel exception trace retains the instruction when it is safe
	 * to fetch; keep the user-space record focused on stable registers.
	 */
	cursor = append_hex(cursor, 0);
	memcpy(cursor, " cause=", 7);
	cursor += 7;
	cursor = append_hex(cursor, cause);
	memcpy(cursor, " badvaddr=", 10);
	cursor += 10;
	cursor = append_hex(cursor, badvaddr);
	memcpy(cursor, " si_addr=", 9);
	cursor += 9;
	cursor = append_hex(cursor, info ? (uintptr_t)info->si_addr : 0);
	memcpy(cursor, " si_code=", 9);
	cursor += 9;
	cursor = append_hex(cursor,
		info ? (unsigned int)info->si_code : 0);
	memcpy(cursor, " sp=", 4);
	cursor += 4;
	cursor = append_hex(cursor, sp);
	memcpy(cursor, " ra=", 4);
	cursor += 4;
	cursor = append_hex(cursor, ra);
	memcpy(cursor, " gba_pc=", 8);
	cursor += 8;
	cursor = append_hex(cursor, reg ? reg[15] : 0);
	*cursor++ = '\n';
	fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		if (write(fd, message, (size_t)(cursor - message)) < 0) {
			/* best-effort fault report */
		}
		close(fd);
	}
#ifdef FROG_SUPERFX
	/* first: what follows waits for a child and touches the screen */
	superfx_crash(signal_number, (unsigned long)pc, cutoff_now());
#endif
	/* docs/design.md §2 "Large ROMs and memory": a core that crashes before its
	 * first frame after one of its allocations failed (content_alloc_watch)
	 * ran out of memory; after the first frame this is 0 (a crash). */
	if (content_alloc_failed(NULL))
		frog_player_nomem();
	/* docs/design.md §6.6: never leave a half-written async SRAM write behind. */
	(void)frog_ab_wait();
	unlink_tmp_rom();
	frog_flip_rehome_fast(); /* the home page for the launcher */
	_exit(FROG_EXIT_CRASH_BASE + signal_number);
}

static void core_log(enum retro_log_level level, const char *format, ...)
{
	char message[128];
	va_list arguments;

	(void)level;
	va_start(arguments, format);
	(void)vsnprintf(message, sizeof(message), format, arguments);
	va_end(arguments);
	log_kmsg(message);
}

/* ---- the drawing engine: short waits, one way out of a fault ----
 *
 * Normal work takes under 5 ms.  On the console the engine
 * stopped in the middle of a page 11 times in 45 s, and the library's waits
 * (1 s, plus 250 ms in the driver's submit) made pauses of 1.4 to 2.5 s of
 * it.  Every wait of the player goes through ge_sync(): at most GE_WAIT_MS,
 * and a timeout is noted for the log, ends Follow for this session and
 * resets the engine at once.  No node is submitted while the engine works.
 * When it stops just then all the same, the driver's submit waits 40 ms and
 * says EBUSY, and __wrap_ioctl() keeps the library from waiting 1 s more. */
#define GE_WAIT_MS 40u
#define GE_DOWN_FRAMES 120u /* frames not drawn before the CPU takes over */
#define GE_FAULT_RUN 4u     /* ... and faults without a finished page between */
static struct {
	unsigned faults, run, down, wait_us, wait_max_us, wraps, submits, irqs, irq_busy;
	uint32_t producer;      /* the last one seen */
	uint32_t list, words;   /* the page's list: where it began, its length */
	struct {
		const char *where;
		unsigned up;
		uint32_t status, first, producer, list, words;
	} at[2];
} ge_stat;
static int ge_down;             /* the reset did not clear it: nothing is drawn */
static unsigned uptime_s(void);
static int follow_kept;         /* the scaled picture of this frame exists (Follow) */
static uint32_t follow_rest;    /* the page whose second list is still to be sent */
static uint32_t flip_pending;   /* the rendered page waiting to be staged */

#ifndef FROG_HOST
/* The library answers EBUSY from a submit with a wait of 1 s and a second
 * submit (hcge_linux.c, hcge_linux_submit()).  The driver has waited for 40 ms
 * by then, so this wait is the shortest there is: none for a full queue of an
 * idle engine.  When the engine does not answer in it either, it has stopped,
 * and nothing more is sent or waited for until the reset (ge_fault()): one
 * frame can have several lists.  build.sh links every ioctl() of the player here. */
#define GE_IOC_RESET _IO(35, 0x03)
#define GE_IOC_SYNC _IO(35, 0x04)
#define GE_IOC_SUBMIT _IO(35, 0x08)
int __real_ioctl(int fd, unsigned long request, ...);
int __wrap_ioctl(int fd, unsigned long request, ...);
int __wrap_ioctl(int fd, unsigned long request, ...)
{
	static enum { GE_OK, GE_REFUSED, GE_STOPPED } ge;
	unsigned long arg;
	va_list ap;
	int r;

	va_start(ap, request);
	arg = va_arg(ap, unsigned long);
	va_end(ap);
	if (request == GE_IOC_SUBMIT) {
		if (ge != GE_STOPPED) {
			r = __real_ioctl(fd, request, arg);
			ge = r < 0 && errno == EBUSY ? GE_REFUSED : GE_OK;
			return r;
		}
	} else if (request == GE_IOC_SYNC) {
		if (ge == GE_OK)
			return __real_ioctl(fd, request, arg);
		if (ge == GE_REFUSED && __real_ioctl(fd, request, 1ul) >= 0)
			return 0;
		ge = GE_STOPPED;
	} else {
		if (request == GE_IOC_RESET)
			ge = GE_OK;
		return __real_ioctl(fd, request, arg);
	}
	errno = ETIMEDOUT;
	return -1;
}

#define GE_REG(o) (*frog_reg(0xb8806000u + (o)))
/* the driver's queue header (sf2000-ge.c, struct hcge_cmdq_node_ctx) */
#define GE_QUEUE(w) (*frog_reg((0xa0000000u | host.ge->cmdq_buf_map_phyaddr) + 4u * (w)))
enum { GE_Q_IRQS = 3, GE_Q_PRODUCER = 6, GE_Q_IRQ_BUSY = 7 };

static uint32_t ge_producer(void)
{
	return (GE_QUEUE(GE_Q_PRODUCER) & ~1u) - host.ge->cmdq_buf_map_phyaddr;
}

static int ge_busy(void)
{
	return GE_REG(0x08) >> 31;
}

/* the counters run on from game to game until a reset clears them */
static void ge_irqs_base(void)
{
	ge_stat.irqs = 0u - GE_QUEUE(GE_Q_IRQS);
	ge_stat.irq_busy = 0u - GE_QUEUE(GE_Q_IRQ_BUSY);
}

static void ge_irqs_collect(void)
{
	ge_stat.irqs += GE_QUEUE(GE_Q_IRQS);
	ge_stat.irq_busy += GE_QUEUE(GE_Q_IRQ_BUSY);
}

/* after a look at the figures during a game (a pause) */
static void ge_irqs_uncollect(void)
{
	ge_stat.irqs -= GE_QUEUE(GE_Q_IRQS);
	ge_stat.irq_busy -= GE_QUEUE(GE_Q_IRQ_BUSY);
}
#else
static uint32_t ge_producer(void) { return 0; }
static int ge_busy(void) { return 0; }
static void ge_irqs_base(void) { }
static void ge_irqs_collect(void) { }
static void ge_irqs_uncollect(void) { }
#endif

/* The engine did not answer (or refused a node): note it, reset it. */
static __attribute__((noinline)) void ge_fault(const char *where)
{
#ifndef FROG_HOST
	if (ge_stat.faults < 2u) {
		ge_stat.at[ge_stat.faults].where = where;
		ge_stat.at[ge_stat.faults].up = uptime_s();
		ge_stat.at[ge_stat.faults].status = GE_REG(0x08);
		ge_stat.at[ge_stat.faults].first = GE_REG(0x10) - host.ge->cmdq_buf_map_phyaddr;
		ge_stat.at[ge_stat.faults].producer = ge_producer();
		ge_stat.at[ge_stat.faults].list = ge_stat.list;
		ge_stat.at[ge_stat.faults].words = ge_stat.words;
	}
#endif
	ge_stat.faults++;
	ge_stat.run++;
	frog_screen_follow_fail("engine");
	follow_kept = 0;
	follow_rest = 0;
	flip_pending = 0;       /* perhaps half drawn: the last page stays */
	ge_irqs_collect();
	(void)hcge_reset(host.ge);
	ge_stat.producer = 0;
	host.ge_pending = 0;
	ge_down = ge_busy();
	frog_mark("player engine fault at=%s n=%u down=%d", where, ge_stat.faults, ge_down);
}

/* Wait until the engine is idle: 0, or -1 after a fault (it has been reset
 * and holds no work; ge_down: it still does not answer). */
static int ge_sync(const char *where)
{
	const uint32_t c0 = frog_panel_count();
	uint32_t us;
	int r;

	if (ge_down)
		return -1;
#ifndef FROG_HOST
	/* hcge_engine_sync() with a shorter time */
	r = ioctl(host.ge->ge_fd, GE_IOC_SYNC, (unsigned long)GE_WAIT_MS);
#else
	r = hcge_engine_sync(host.ge);
#endif
	us = (frog_panel_count() - c0) / 459u;
	ge_stat.wait_us = us;
	if (us > ge_stat.wait_max_us)
		ge_stat.wait_max_us = us;
	if (r >= 0 && host.ge_pending)
		ge_stat.run = 0; /* a page is finished */
	host.ge_pending = 0;
	if (r >= 0)
		return 0;
	ge_fault(where);
	return -1;
}

static bool software_framebuffer(struct retro_framebuffer *fb)
{
	size_t bytes;

	if (!fb || !host.ge || !host.ge_buffers || pad_geometry ||
			host.format != RETRO_PIXEL_FORMAT_RGB565 ||
			!(fb->access_flags & RETRO_MEMORY_ACCESS_WRITE) ||
			!fb->width || !fb->height ||
			fb->width > host.fb_width || fb->height > host.fb_height)
		return false;
	bytes = (size_t)fb->width * fb->height * sizeof(uint16_t);
	if (bytes > host.ge_source_bytes)
		return false;
	/*
	 * GET_CURRENT_SOFTWARE_FRAMEBUFFER precedes the frame's video callback.
	 * If every managed source is still referenced by queued GE work, fence
	 * before returning one to the core. This is the ownership boundary that
	 * the earlier FCEUmm integration missed: synchronizing later in video()
	 * is too late because the core has already overwritten the source.
	 */
	if (host.ge_pending >= host.ge_buffers && ge_sync("buffer") < 0)
		return false;
	fb->data = host.ge_source[host.ge_next];
	fb->pitch = (size_t)fb->width * sizeof(uint16_t);
	fb->format = RETRO_PIXEL_FORMAT_RGB565;
	fb->memory_flags = RETRO_MEMORY_TYPE_CACHED;
	return true;
}

static bool environment(unsigned command, void *data)
{
	switch (command) {
	case RETRO_ENVIRONMENT_GET_VARIABLE: {
		struct retro_variable *variable = data;

		/* docs/design.md §6.9: fixed options from the one compiled table. */
		if (!variable)
			return false;
		variable->value = variable->key ?
			frog_core_option(FROG_CORE_OPTS, variable->key) : NULL;
		return variable->value != NULL;
	}
	case RETRO_ENVIRONMENT_SET_VARIABLES:
		return true;
	case RETRO_ENVIRONMENT_GET_VARIABLE_UPDATE:
		*(bool *)data = false;
		return true;
	case RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE:
		/* docs/design.md §6.8: video and audio, or audio only on a skipped frame.
		 * Never bit 2 (fast savestates) or bit 3 (hard-disable audio). */
		*(int *)data = av_skip ? 2 : 3;
		return true;
	case RETRO_ENVIRONMENT_SET_INPUT_DESCRIPTORS:
	case RETRO_ENVIRONMENT_SET_CONTROLLER_INFO:
	case RETRO_ENVIRONMENT_SET_MEMORY_MAPS:
	case RETRO_ENVIRONMENT_SET_SUBSYSTEM_INFO:
	case RETRO_ENVIRONMENT_SET_PERFORMANCE_LEVEL:
	case RETRO_ENVIRONMENT_SET_SUPPORT_NO_GAME:
		/* Informational; accepted as frogbench accepts them, so bench
		 * mode and headless frogbench drive the core identically. */
		return true;
	case RETRO_ENVIRONMENT_GET_CAN_DUPE:
		*(bool *)data = true;
		return true;
	case RETRO_ENVIRONMENT_GET_CORE_OPTIONS_VERSION:
		/* The legacy SET_VARIABLES path: the options are fixed. */
		*(unsigned *)data = 0;
		return true;
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS:
	case RETRO_ENVIRONMENT_SET_CORE_OPTIONS_INTL:
		return false;
	case RETRO_ENVIRONMENT_SET_PIXEL_FORMAT:
		host.format = *(enum retro_pixel_format *)data;
		return host.format == RETRO_PIXEL_FORMAT_RGB565 ||
			host.format == RETRO_PIXEL_FORMAT_XRGB8888 ||
			host.format == RETRO_PIXEL_FORMAT_0RGB1555;
	case RETRO_ENVIRONMENT_GET_SYSTEM_DIRECTORY:
		*(const char **)data = host.system_dir;
		return true;
	case RETRO_ENVIRONMENT_GET_SAVE_DIRECTORY:
		*(const char **)data = host.save_dir;
		return true;
	case RETRO_ENVIRONMENT_SET_GEOMETRY:
		return true;
	case RETRO_ENVIRONMENT_GET_LOG_INTERFACE:
		((struct retro_log_callback *)data)->log = core_log;
		return true;
	case RETRO_ENVIRONMENT_SET_MESSAGE: {
		/* Why the core does not take a game: an add-on or a chip that it does not have, a part of the file that is
		 * missing.  The launcher goes by the exit status and has one short line for all of them; this is for the
		 * log (log_refused). */
		const struct retro_message *message = data;

		if (!loading_game || !message || !message->msg)
			return false;
		snprintf(core_said, sizeof(core_said), "%s", message->msg);
		frog_mark("player core says=\"%s\"", core_said);
		return true;
	}
	case RETRO_ENVIRONMENT_GET_TARGET_SAMPLE_RATE:
		*(unsigned *)data = AUDIO_OUTPUT_RATE;
		return true;
	case RETRO_ENVIRONMENT_GET_CURRENT_SOFTWARE_FRAMEBUFFER:
		return software_framebuffer(data);
	default:
		return false;
	}
}

static uint16_t xrgb8888_to_565(uint32_t pixel)
{
	return (uint16_t)(((pixel >> 8) & 0xf800u) |
		((pixel >> 5) & 0x07e0u) | ((pixel >> 3) & 0x001fu));
}

static uint16_t rgb1555_to_565(uint16_t pixel)
{
	unsigned red = (pixel >> 10) & 0x1fu;
	unsigned green = (pixel >> 5) & 0x1fu;
	unsigned blue = pixel & 0x1fu;

	green = (green << 1) | (green >> 4);
	return (uint16_t)((red << 11) | (green << 5) | blue);
}

static uint32_t frame_hash(const void *data, unsigned height, size_t pitch)
{
	const uint32_t *words = data;
	uint32_t hash = 2166136261u;
	size_t length = (size_t)height * pitch;
	size_t i;

	for (i = 0; i < length / sizeof(*words); i++) {
		hash ^= words[i];
		hash *= 16777619u;
	}
	return hash ^ (uint32_t)length;
}

/* The diagnostic strips are tiny, but cache-cleaning their original core
 * mappings through an ioctl on every frame is not.  Hash only the visible
 * pixels (not any caller padding), then refresh the persistent GE-managed
 * copy when the once-per-second counter changes. */
static uint32_t ge_overlay_data_hash(const void *data, unsigned width,
	unsigned height, size_t pitch)
{
	const uint8_t *row = data;
	uint32_t hash = 2166136261u;
	unsigned y;
	unsigned x;
	unsigned bytes = width * sizeof(uint16_t);

	for (y = 0; y < height; y++) {
		for (x = 0; x < bytes; x++) {
			hash ^= row[x];
			hash *= 16777619u;
		}
		row += pitch;
	}
	return hash ^ (width * 65537u + height);
}

static int ge_prepare_fps_overlay(unsigned slot, const void *data,
	unsigned width, unsigned height, size_t pitch,
	struct ge_overlay_request *request)
{
	uint32_t hash;
	unsigned y;
	unsigned row_bytes;

	if (slot >= 2u || !data || !width || !height ||
		pitch < (size_t)width * sizeof(uint16_t) ||
		!host.ge_fps_overlay[slot] ||
		width > (slot == 0u ? GE_FPS_LEFT_WIDTH : GE_FPS_RIGHT_WIDTH) ||
		height > (slot == 0u ? GE_FPS_LEFT_HEIGHT : GE_FPS_RIGHT_HEIGHT))
		return 0;
	row_bytes = width * sizeof(uint16_t);
	hash = ge_overlay_data_hash(data, width, height, pitch);
	if (!host.ge_fps_overlay_valid[slot] ||
		host.ge_fps_overlay_hash[slot] != hash ||
		host.ge_fps_overlay_width[slot] != width ||
		host.ge_fps_overlay_height[slot] != height) {
		uint8_t *destination = (uint8_t *)host.ge_fps_overlay[slot];
		const uint8_t *source = data;

		for (y = 0; y < height; y++) {
			memcpy(destination, source, row_bytes);
			destination += row_bytes;
			source += pitch;
		}
		if (hcge_linux_cache_clean(host.ge,
			(void *)host.ge_fps_overlay[slot], row_bytes * height) < 0)
			return -1;
		host.ge_fps_overlay_hash[slot] = hash;
		host.ge_fps_overlay_width[slot] = width;
		host.ge_fps_overlay_height[slot] = height;
		host.ge_fps_overlay_valid[slot] = 1;
	}
	*request = (struct ge_overlay_request){
		host.ge_fps_overlay[slot], host.ge_fps_overlay_phys[slot], width,
		height, row_bytes, 0u, 0u };
	return 1;
}

static void cpu_present(const void *data, unsigned width, unsigned height,
	size_t pitch, unsigned out_w, unsigned out_h, unsigned left, unsigned top)
{
	unsigned x_step = (width << 16) / out_w;
	unsigned y;

	memset(host.fb, 0, host.fb_bytes);
	if (host.format == RETRO_PIXEL_FORMAT_RGB565 && width == host.fb_width &&
			height == host.fb_height && pitch == host.fb_stride * 2u) {
		memcpy(host.fb, data, (size_t)height * pitch);
	} else for (y = 0; y < out_h; y++) {
		uint16_t *dst = host.fb + (top + y) * host.fb_stride + left;
		unsigned src_y = (y * ((height << 16) / out_h)) >> 16;
		unsigned x;

		if (host.format == RETRO_PIXEL_FORMAT_RGB565 && out_w == width) {
			memcpy(dst, (const uint8_t *)data + src_y * pitch,
				out_w * sizeof(*dst));
			continue;
		}
		for (x = 0; x < out_w; x++) {
			unsigned src_x = (x * x_step) >> 16;
			if (host.format == RETRO_PIXEL_FORMAT_RGB565)
				dst[x] = *(const uint16_t *)((const uint8_t *)data +
					src_y * pitch + src_x * 2u);
			else if (host.format == RETRO_PIXEL_FORMAT_0RGB1555)
				dst[x] = rgb1555_to_565(*(const uint16_t *)((
					const uint8_t *)data + src_y * pitch + src_x * 2u));
			else
				dst[x] = xrgb8888_to_565(*(const uint32_t *)(
					(const uint8_t *)data + src_y * pitch + src_x * 4u));
		}
	}
#ifdef __mips__
	(void)cacheflush(host.fb, (int)host.fb_bytes, BCACHE);
#endif
}

/* Queue one small opaque RGB565 diagnostic strip after the raw BGR555
 * stretch.  A missing/ordinary userspace mapping is intentionally a no-op:
 * the game frame must remain on the GE path even when the optional overlay
 * cannot be addressed by the NOMMU physical window. */
static void ge_submit_overlay(const struct ge_overlay_request *overlay)
{
	hcge_state *state;
	HCGERectangle source;
	uint32_t source_phys;
	size_t source_bytes;

	if (!overlay || !overlay->data || !host.ge || !host.fb_phys ||
		!overlay->width || !overlay->height ||
		overlay->width > host.fb_width || overlay->height > host.fb_height ||
		overlay->x > host.fb_width - overlay->width ||
		overlay->y > host.fb_height - overlay->height ||
		overlay->pitch < (size_t)overlay->width * sizeof(uint16_t))
		return;
	source_bytes = overlay->pitch * overlay->height;
	if (source_bytes / overlay->height != overlay->pitch ||
		source_bytes > UINT_MAX)
		return;
	source_phys = overlay->source_phys;
	if (!source_phys) {
		source_phys = hcge_linux_cached_phys(overlay->data);
		if (!source_phys || hcge_linux_cache_clean(host.ge,
				(void *)overlay->data, (unsigned)source_bytes) < 0)
			return;
	} else if (!ge_fps_overlay_source_logged) {
		log_kmsg("GE FPS overlay source=managed-cache");
		ge_fps_overlay_source_logged = 1;
	}
	state = &host.ge->state;
	memset(state, 0, sizeof(*state));
	state->render_options = HCGE_DSRO_NONE;
	state->drawingflags = HCGE_DSDRAW_NOFX;
	state->blittingflags = HCGE_DSBLIT_NOFX;
	state->destination.config.format = HCGE_DSPF_RGB16;
	state->destination.config.size.w = (int)host.fb_width;
	state->destination.config.size.h = (int)host.fb_height;
	state->source.config.format = HCGE_DSPF_RGB16;
	state->source.config.size.w = (int)overlay->width;
	state->source.config.size.h = (int)overlay->height;
	state->dst.phys = host.fb_phys;
	state->dst.pitch = host.fb_stride * sizeof(uint16_t);
	state->src.phys = source_phys;
	state->src.pitch = (uint32_t)overlay->pitch;
	state->accel = HCGE_DFXL_BLIT;
	hcge_set_state(host.ge, state, state->accel);
	source = (HCGERectangle){ 0, 0, (int)overlay->width,
		(int)overlay->height };
	if (!hcge_blit(host.ge, &source, (int)overlay->x, (int)overlay->y))
		return;
	if (!ge_fps_overlay_logged) {
		log_kmsg("GE FPS overlay strips active\n");
		ge_fps_overlay_logged = 1;
	}
}

/* docs/design.md §6.7: the low-battery badge, one more overlay queued after the
 * stretch on every present path, only while it is visible.  The icon-only
 * sub-rectangle is a view of the same image: its first pixel and phys
 * advance by badge_src_x (16-byte aligned), the pitch stays the image's. */
static void ge_submit_badge(void)
{
	struct ge_overlay_request request = {
		host.ge_badge + badge_src_x,
		host.ge_badge_phys + badge_src_x * (uint32_t)sizeof(uint16_t),
		badge_src_w, GE_BADGE_HEIGHT, GE_BADGE_WIDTH * sizeof(uint16_t),
		FROG_BADGE_X + badge_src_x, FROG_BADGE_Y };

	if (host.ge_badge && badge_src_w)
		ge_submit_overlay(&request);
}

static int flip_settle(void);

/* ---- Follow (frog_screen.h, frog_follow.h; docs/design.md §6.11 "Follow") ----
 *
 * A page is the newest frame plus the strips of the one or two frames before
 * it that the panel is still to show.  The strips are copied 1:1 from the
 * scaled pictures of those frames, kept behind the native picture in the
 * three source surfaces (frame number modulo 3).
 *
 * A page is two engine lists (since round 8; frog_follow_list()): the newest
 * frame stretched into the page from video(), and at the end of the game's
 * frame, once the engine has finished that, the strips, the badge and the
 * stretch for the kept picture.  In one list the strips came after a stretch
 * that writes the same pixels, and no number from the console shows that they
 * survived there.  follow_check() reads finished pages back and counts. */
#define FOLLOW_KEEP_OFFSET (GE_SOURCE_STRIDE * GE_SOURCE_MAX_HEIGHT - 320u * 240u * 2u)
static struct frog_follow_page follow_page; /* the page being drawn or waiting */
static uint32_t follow_no;                  /* game frames presented */
/* the strips, two scaling nodes (at most 32 words each) and the badge */
static uint32_t follow_words[FROG_FOLLOW_NODES_MAX + 128u];
static int follow_way = FROG_FOLLOW_TWO;    /* how the next page is drawn */
/* the page drawn last: its frame, way and native picture, for the second list */
static struct {
	uint32_t page, no, src;
	unsigned w, h;
	int way;
	int unchecked;                      /* complete, and not yet looked at */
} follow_last;
/* What finished pages held (follow_check()), over the session.  pts: points in
 * the pieces of older frames that held the older frame, the newest one (the
 * piece is missing), neither, and the older one only at a second look. */
static struct follow_seen {
	unsigned n, us_max;
	unsigned pts[4];
	unsigned base[2];                   /* the rest of the page: right, wrong */
	unsigned latch[2];                  /* the page looked at was scanned next: yes, no */
} seen;
static unsigned seen_was[3];                /* ... pts of the way given up */
static uint32_t seen_page, seen_at;         /* that page, on its way to the panel */
static int seen_going;                      /* staged; 2: in the sync that it should latch in */
static unsigned fin_n, fin_us, fin_max;     /* the waits for the base (us) */
static unsigned follow_refused;             /* pictures that Follow cannot take */

/* The page of this frame: 2 = follow_draw() it, 1 = the plain stretch of
 * the whole frame (no time for more, or a picture that leaves no room for
 * the scaled one). */
static __attribute__((noinline)) int follow_plan(unsigned width, unsigned height, int raw)
{
	int usable = !raw && host.ge_buffers == GE_SOURCE_BUFFERS &&
		width <= host.fb_width && height <= host.fb_height &&
		(size_t)width * height * sizeof(uint16_t) <= FOLLOW_KEEP_OFFSET;

	if (!usable) {
		follow_refused++;
		frog_screen_follow_reset();
	}
	usable &= frog_screen_follow_compose(follow_no, &follow_page);
	frog_screen_follow_kept(follow_no, usable);
	follow_kept = usable;
	return usable ? 2 : 1;
}

static int follow_scale(uint32_t src, unsigned width, unsigned height, uint32_t dst)
{
	hcge_state *state = &host.ge->state;
	HCGERectangle from = { 0, 0, (int)width, (int)height };
	HCGERectangle to = { 0, 0, (int)host.fb_width, (int)host.fb_height };
	/* the tear check's picture (320x240) is scaled 1:1: the engine is to do
	 * for it what it does for a game's */
	const int same = width == host.fb_width && height == host.fb_height && !tear_check;

	memset(state, 0, sizeof(*state));
	state->render_options = HCGE_DSRO_NONE;
	state->drawingflags = HCGE_DSDRAW_NOFX;
	state->blittingflags = HCGE_DSBLIT_NOFX;
	state->destination.config.format = HCGE_DSPF_RGB16;
	state->destination.config.size.w = (int)host.fb_width;
	state->destination.config.size.h = (int)host.fb_height;
	state->source.config.format = HCGE_DSPF_RGB16;
	state->source.config.size.w = (int)width;
	state->source.config.size.h = (int)height;
	state->dst.phys = dst;
	state->dst.pitch = host.fb_stride * sizeof(uint16_t);
	state->src.phys = src;
	state->src.pitch = width * sizeof(uint16_t);
	state->accel = same ? HCGE_DFXL_BLIT : HCGE_DFXL_STRETCHBLIT;
	hcge_set_state(host.ge, state, state->accel);
	return (same ? hcge_blit(host.ge, &from, 0, 0) :
		hcge_stretch_blit(host.ge, &from, &to)) ? 0 : -1;
}

/* One engine list of the page drawn last.  0: nothing to do or on its way. */
static __attribute__((noinline)) int follow_send(unsigned list)
{
	const uint32_t scan = host.fb_phys;
	uint32_t keep[FROG_FOLLOW_HIST];
	struct frog_follow_list l;
	hcge_batch batch;
	unsigned i;
	int ret = 0;

	if (!frog_follow_list(&follow_page, follow_last.no, follow_last.way, list, &l))
		return 0;
	for (i = 0; i < FROG_FOLLOW_HIST; i++)
		keep[i] = host.ge_source_phys[i] + FOLLOW_KEEP_OFFSET;
	if (hcge_batch_begin(host.ge, &batch, follow_words,
			(unsigned)(sizeof(follow_words) / sizeof(follow_words[0]))) != 0)
		return -1;
	if (l.base)
		ret = follow_scale(follow_last.src, follow_last.w, follow_last.h, follow_last.page);
	batch.words += frog_follow_nodes(&follow_page, &l, follow_last.way, follow_last.page, keep,
					 batch.buffer + batch.words);
	if (l.keep) {
		host.fb_phys = follow_last.page; /* it can be the next page's by now */
		if (badge_visible)
			ge_submit_badge();
		host.fb_phys = scan;
		/* last: nothing in this list reads or overlaps it */
		if (follow_scale(follow_last.src, follow_last.w, follow_last.h,
				 keep[follow_last.no % FROG_FOLLOW_HIST]) < 0)
			ret = -1;
		follow_last.unchecked = 1;
	}
	ge_stat.list = ge_producer();
	ge_stat.words = batch.words;
	ge_stat.submits++;
	if (hcge_batch_end(&batch, 0) < 0 || ret < 0)
		return -1;
	host.ge_pending++;
	return 0;
}

static __attribute__((noinline)) int follow_draw(uint32_t src, unsigned width, unsigned height)
{
	follow_last.page = host.fb_phys;
	follow_last.no = follow_no;
	follow_last.src = src;
	follow_last.w = width;
	follow_last.h = height;
	follow_last.way = follow_way;
	follow_last.unchecked = 0;
	if (follow_send(0) < 0)
		return -1;
	follow_rest = follow_way != FROG_FOLLOW_ONE ? follow_last.page : 0;
	host.ge_next = (host.ge_next + 1u) % host.ge_buffers;
	host.ge_width = width;
	host.ge_height = height;
	return 0;
}

/* The second list of the page drawn last, once the engine has finished the
 * first: at the end of the game's frame, where the wait is idle time, and
 * before anything that needs the page or the kept picture.  -1 after a fault. */
static __attribute__((noinline)) int follow_finish(void)
{
	if (!follow_rest)
		return 0;
	if (ge_down || !host.ge)
		return -1;
	if (host.ge_pending) {
		if (ge_sync("base") < 0)
			return -1;
		fin_n++;
		fin_us += ge_stat.wait_us;
		if (ge_stat.wait_us > fin_max)
			fin_max = ge_stat.wait_us;
	}
	follow_rest = 0;
	if (follow_send(1) < 0) {
		ge_fault("strips");
		return -1;
	}
	return 0;
}

/* ---- are the pieces in the page, and is it that page the panel gets? ----
 *
 * Passive: a finished page is read back, uncached, at a few points where the
 * kept picture of the older frame and that of the newest one differ, every
 * 16th page and every page whose base is a copy (about once a second).  When
 * more points are wrong than right, the drawing changes to FROG_FOLLOW_CLEAR,
 * and when that does not help Follow ends: never pages known to be wrong.
 * It also ends (follow=kept) when the rest of the page is not the kept
 * picture of its frame. */
#define SEEN_EVERY 16u
#define SEEN_PIECES 5u
#define SEEN_WAIT_US 3000u      /* a page staged in the sync has latched by then */
#define SEEN_JUDGE 32u          /* points for a judgement (about 2 s) */
#define SEEN_BASE 16u           /* the same for the rest of the page (4 s) */

static volatile uint16_t *seen_row(uint32_t phys, unsigned y)
{
	return (volatile uint16_t *)(uintptr_t)((phys | 0xa0000000u) + y * 640u);
}

static int seen_badge(unsigned x, unsigned y)
{
	return badge_visible && y >= FROG_BADGE_Y && y < FROG_BADGE_Y + GE_BADGE_HEIGHT &&
		x >= FROG_BADGE_X && x < FROG_BADGE_X + GE_BADGE_WIDTH;
}

/* more than the last bits of a colour apart (two stretches of one picture
 * need not agree to the bit) */
static int seen_far(uint16_t a, uint16_t b)
{
	const int r = (a >> 11) - (b >> 11), g = ((a >> 5) & 63) - ((b >> 5) & 63), l = (a & 31) - (b & 31);

	return r * r > 4 || g * g > 16 || l * l > 4;
}

static __attribute__((noinline)) void follow_judge(void)
{
	static unsigned from[2];        /* where the points of this judgement begin */
	static unsigned rest[2];        /* ... and those of the rest of the page */
	const unsigned good = seen.pts[0] + seen.pts[3], bad = seen.pts[1] + seen.pts[2];
	const unsigned g = good - from[0], b = bad - from[1];
	unsigned i;

	if (tear_check)
		return;
	if (seen.base[0] - rest[0] + seen.base[1] - rest[1] >= SEEN_BASE) {
		/* The kept pictures are not those of their frames: the pieces
		 * copied from them are then right by the look above and wrong
		 * on the glass, whatever the way. */
		const int wrong = (seen.base[1] - rest[1]) * 4u > SEEN_BASE;

		rest[0] = seen.base[0];
		rest[1] = seen.base[1];
		if (wrong) {
			frog_screen_follow_fail("kept");
			return;
		}
	}
	if (g + b < SEEN_JUDGE)
		return;
	from[0] = good;
	from[1] = bad;
	if (b <= g)
		return;
	if (follow_way == FROG_FOLLOW_CLEAR) {
		frog_screen_follow_fail("strips");
		return;
	}
	for (i = 0; i < 3u; i++) {
		seen_was[i] = seen.pts[i];
		seen.pts[i] = 0;
	}
	seen.pts[3] = 0;
	from[0] = from[1] = 0;
	follow_way = FROG_FOLLOW_CLEAR;
	frog_mark("player follow way=%d", follow_way);
}

/* At the wake, the engine idle; the page may still wait for its latch. */
static __attribute__((noinline)) void follow_check(void)
{
	const uint32_t c0 = frog_panel_count(), no = follow_last.no;
	uint32_t kept[FROG_FOLLOW_HIST];
	unsigned i, k, n = follow_page.rects - 1u, step, us;

	if (!follow_last.unchecked || ge_down || !host.ge)
		return;
	follow_last.unchecked = 0;
	if (follow_page.rects < 2u || ((no & (SEEN_EVERY - 1u)) && follow_page.r[0].frame == no))
		return;
	if (host.ge_pending && ge_sync("check") < 0)
		return;
	for (i = 0; i < FROG_FOLLOW_HIST; i++)
		kept[i] = host.ge_source_phys[i] + FOLLOW_KEEP_OFFSET;
	seen.n++;
	/* the pieces of older frames, some of them, at half their height */
	step = n > SEEN_PIECES ? n / SEEN_PIECES : 1u;
	for (i = 1u + (no / SEEN_EVERY) % step, n = 0; i < follow_page.rects && n < SEEN_PIECES; i += step) {
		const uint32_t g = follow_page.r[i].frame;
		const unsigned y = (unsigned)follow_page.r[i].y + (unsigned)follow_page.r[i].h / 2u;
		volatile uint16_t *page = seen_row(follow_last.page, y);
		volatile uint16_t *old = seen_row(kept[g % FROG_FOLLOW_HIST], y);
		volatile uint16_t *new = seen_row(kept[no % FROG_FOLLOW_HIST], y);

		if (g == no)
			continue; /* over a base that is a copy */
		n++;
		for (k = 0; k < 8u; k++) {
			const unsigned x = (unsigned)follow_page.r[i].x +
				(2u * k + 1u) * (unsigned)follow_page.r[i].w / 16u;
			const uint16_t o = old[x], w = new[x];
			uint16_t v = page[x];

			if (o == w || seen_badge(x, y))
				continue;
			if (v == w) {
				/* the engine said it was done: a little later? */
				const uint32_t t = frog_panel_count();

				while (frog_panel_count() - t < 20u * 459u)
					;
				v = page[x];
				seen.pts[v == o ? 3 : v == w ? 1 : 2]++;
			} else {
				seen.pts[v == o ? 0 : 2]++;
			}
			break;
		}
	}
	/* a place that no piece covers: the base, and with it the kept picture
	 * of its frame */
	for (k = 0; k < 8u; k++) {
		const unsigned x = 20u + 40u * k, y = 4u + 8u * ((no / SEEN_EVERY * 7u + 11u * k) % 30u);

		if (frog_follow_covered(&follow_page, (int)x, (int)y) || seen_badge(x, y))
			continue;
		seen.base[seen_far(seen_row(follow_last.page, y)[x],
				   seen_row(kept[follow_page.r[0].frame % FROG_FOLLOW_HIST], y)[x])]++;
		break;
	}
	seen_page = follow_last.page;
	seen_going = 0;
	if (!flip_pending) {
		seen_going = 2;
		seen_at = frog_panel_count();
	}
	us = (frog_panel_count() - c0) / 459u;
	if (us > seen.us_max)
		seen.us_max = us;
	follow_judge();
}

/* The page looked at is on the panel's stream by now: is it that one? */
static void seen_latch(void)
{
	seen.latch[frog_flip_scanned() != seen_page]++;
	seen_page = 0;
	seen_going = 0;
}

static int ge_present(const void *data, unsigned width, unsigned height,
	size_t pitch, unsigned out_w, unsigned out_h, unsigned left, unsigned top)
{
	hcge_state *state;
	HCGERectangle source;
	HCGERectangle destination;
	uint16_t *source_buffer;
	uint32_t source_phys;
	uint32_t direct_phys = 0;
	size_t source_bytes;
	int direct;
	unsigned source_index;
	unsigned y;
	int direct_raw;
	int raw_batch_active = 0;
	hcge_batch raw_batch;
	uint32_t raw_batch_nodes[64];

	if (!host.ge || ge_down || !host.ge_buffers || width > GE_SOURCE_MAX_WIDTH ||
			height > GE_SOURCE_MAX_HEIGHT ||
			(size_t)width * height * sizeof(uint16_t) >
				host.ge_source_bytes)
		return -1;
	source_bytes = pitch * height;
	if (height && source_bytes / height != pitch)
		return -1;
	/*
	 * NOMMU maps physically contiguous allocations in KSEG0. In paced mode,
	 * let GE stage the core-owned RGB565 or XRGB8888 callback surface into a
	 * managed RGB565 source and fence that short copy before the callback
	 * returns. The later stretch remains asynchronous. This observes
	 * libretro's callback lifetime while removing the full-frame CPU copy.
	 * Physical log139 showed this path is also faster than CPU buffering in
	 * uncapped mode, because the core can still overlap the asynchronous
	 * stretch after the staging fence releases its callback surface.
	 *
	 * RGB565 takes this path with a padded pitch too (the blit reads
	 * src.pitch; pad_stage has staged Gambatte's 512-byte pitch this way on
	 * the device since the first card).  Beetle PCE Fast hands over 256x240
	 * with a 1024-byte pitch.  The CPU row copy below cost Snes9x 2005,
	 * which did the same with 256x224, about 2.3 ms a frame on the device
	 * (bench present_us 3.0 ms against QuickNES's 0.73 ms for the same
	 * picture on this path; docs/design.md §6.9).
	 */
	if (((host.format == RETRO_PIXEL_FORMAT_RGB565 &&
			pitch >= (size_t)width * sizeof(uint16_t)) ||
			(host.format == RETRO_PIXEL_FORMAT_XRGB8888 &&
			pitch == (size_t)width * sizeof(uint32_t)) ||
			(host.format == RETRO_PIXEL_FORMAT_0RGB1555 &&
			pitch >= (size_t)width * sizeof(uint16_t))) &&
			/* the GE's pitch field: even, at most 0xfff pixels */
			(host.format == RETRO_PIXEL_FORMAT_XRGB8888 ||
			(!(pitch & 1u) && pitch / 2u <= 0xfffu)) &&
			source_bytes <= UINT_MAX &&
			(uintptr_t)data + source_bytes >= (uintptr_t)data &&
			(uintptr_t)data + source_bytes <= 0xa0000000u)
	direct_phys = hcge_linux_cached_phys(data);
	direct = direct_phys != 0;
	direct_raw = direct && host.format == RETRO_PIXEL_FORMAT_0RGB1555;
	/*
	 * Keep one complete source surface available while the GE consumes the
	 * other.  The barrier before reuse is the ownership boundary: the CPU
	 * never modifies a surface referenced by an outstanding node.  A
	 * single-buffer allocation remains a correct synchronous fallback.
	 */
	if ((host.ge_pending >= host.ge_buffers || (direct && host.ge_pending)) &&
			ge_sync("reuse") < 0)
		return -1;
	source_index = host.ge_next;
	source_buffer = host.ge_source[source_index];
	if (!first_frame)
		log_kmsg("GE first present source prepare begin\n");
	if (direct_raw) {
		/*
		 * QPSX's optional raw-VRAM presenter hands us a display window in
		 * native PS1 BGR555 (red in bits 0..4).  KSEG0 VRAM is physically
		 * linear on the NOMMU target, so the GE can convert it directly; no
		 * managed staging buffer
		 * or CPU RGB conversion is needed.  The final fence below is required
		 * because the emulator reuses the same VRAM on its next frame.
		 */
		if (source_bytes > UINT_MAX ||
			hcge_linux_cache_clean(host.ge, (void *)data,
				(unsigned int)source_bytes) < 0)
			return -1;
		if (!ge_raw_logged) {
			char details[160];

			snprintf(details, sizeof(details),
				"GE raw VRAM path active phys=%08x size=%ux%u pitch=%lu\n",
				direct_phys, width, height, (unsigned long)pitch);
			log_kmsg(details);
			ge_raw_logged = 1;
		}
		source_phys = direct_phys;
		interval_ge_stage_frames++;
	} else if (data == (const void *)source_buffer &&
			host.format == RETRO_PIXEL_FORMAT_RGB565) {
		if (hcge_linux_cache_clean(host.ge, source_buffer,
				(unsigned int)(width * height * sizeof(uint16_t))) < 0)
			return -1;
		source_phys = host.ge_source_phys[source_index];
		interval_ge_stage_frames++;
	} else if (direct) {
		/*
		 * Queue order first completes an older stretch, if any, then copies
		 * this callback surface. The fence releases the core buffer while
		 * the managed snapshot remains valid for asynchronous scaling.
		 */
		if (hcge_linux_cache_clean(host.ge, (void *)data,
				(unsigned int)source_bytes) < 0)
			return -1;
		state = &host.ge->state;
		memset(state, 0, sizeof(*state));
		state->render_options = HCGE_DSRO_NONE;
		state->drawingflags = HCGE_DSDRAW_NOFX;
		state->blittingflags = HCGE_DSBLIT_NOFX;
		state->destination.config.format = HCGE_DSPF_RGB16;
		state->destination.config.size.w = (int)width;
		state->destination.config.size.h = (int)height;
		state->source.config.format =
			host.format == RETRO_PIXEL_FORMAT_XRGB8888 ?
			HCGE_DSPF_RGB32 : host.format == RETRO_PIXEL_FORMAT_0RGB1555 ?
			HCGE_DSPF_ARGB1555 : HCGE_DSPF_RGB16;
		state->source.config.size.w = (int)width;
		state->source.config.size.h = (int)height;
		state->dst.phys = host.ge_source_phys[source_index];
		state->dst.pitch = width * sizeof(uint16_t);
		state->src.phys = direct_phys;
		state->src.pitch = pitch;
		state->accel = HCGE_DFXL_BLIT;
		hcge_set_state(host.ge, state, state->accel);
		source = (HCGERectangle){ 0, 0, (int)width, (int)height };
		ge_stat.submits++;
		if (!hcge_blit(host.ge, &source, 0, 0) || ge_sync("stage") < 0)
			return -1;
		source_phys = host.ge_source_phys[source_index];
		interval_ge_stage_frames++;
	} else if (host.format == RETRO_PIXEL_FORMAT_RGB565) {
		size_t row_bytes = width * sizeof(uint16_t);

		/*
		 * gpSP exposes a tightly packed 240x160 RGB565 surface.  Copy it
		 * as one transfer rather than making 160 libc calls per frame.
		 * Cores with padded scanlines, including Gambatte, retain the
		 * general row-copy path.
		 */
		if (pitch == row_bytes)
			memcpy(source_buffer, data, row_bytes * height);
		else
			for (y = 0; y < height; y++)
				memcpy(source_buffer + y * width,
					(const uint8_t *)data + y * pitch,
					row_bytes);
		source_phys = host.ge_source_phys[source_index];
		if (hcge_linux_cache_clean(host.ge, source_buffer,
				width * height * sizeof(uint16_t)) < 0)
			return -1;
		interval_buffered_frames++;
	} else if (host.format == RETRO_PIXEL_FORMAT_XRGB8888) {
		for (y = 0; y < height; y++) {
			const uint32_t *input = (const uint32_t *)
				((const uint8_t *)data + y * pitch);
			uint16_t *output = source_buffer + y * width;
			unsigned x;

			for (x = 0; x < width; x++)
				output[x] = xrgb8888_to_565(input[x]);
		}
		source_phys = host.ge_source_phys[source_index];
		if (hcge_linux_cache_clean(host.ge, source_buffer,
				width * height * sizeof(uint16_t)) < 0)
			return -1;
		interval_buffered_frames++;
	} else {
		for (y = 0; y < height; y++) {
			const uint16_t *input = (const uint16_t *)
				((const uint8_t *)data + y * pitch);
			uint16_t *output = source_buffer + y * width;
			unsigned x;

			for (x = 0; x < width; x++)
				output[x] = rgb1555_to_565(input[x]);
		}
		source_phys = host.ge_source_phys[source_index];
		if (hcge_linux_cache_clean(host.ge, source_buffer,
				width * height * sizeof(uint16_t)) < 0)
			return -1;
		interval_buffered_frames++;
	}
	if (!first_frame)
		log_kmsg("GE first present cache clean\n");
	/* The previous page goes to the GMA now, after this frame's CPU
	 * staging work and before its stretch (docs/design.md §6.11, "Cost"). */
	flip_settle();
	/* The page waits for its latch: the engine is done with it all the same
	 * before it gets the next one (and with the kept pictures). */
	(void)follow_finish();
	if (ge_down || (host.ge_pending && ge_sync("page") < 0))
		return -1;
	if (frog_screen_follow_pages() && follow_plan(width, height, direct_raw) == 2)
		return follow_draw(source_phys, width, height);
	state = &host.ge->state;
	/*
	 * The physical GE rejects a stretch whose source is larger than the
	 * framebuffer surface when the destination is the scanout buffer.  C64
	 * produces 384x288 frames, for example.  Keep that work on the GE by
	 * scaling into the second managed surface first, then blitting the exact
	 * framebuffer-sized result.  This is synchronous by design: both source
	 * surfaces are reused on the next frame, so no surface can remain owned by
	 * an outstanding command.
	 */
	if ((width > out_w || height > out_h) && host.ge_buffers >= 2u) {
		unsigned scaled_index = (source_index + 1u) % host.ge_buffers;
		uint32_t scaled_phys = host.ge_source_phys[scaled_index];
		HCGERectangle scaled_source = { 0, 0, (int)width, (int)height };
		HCGERectangle scaled_destination = { 0, 0,
			(int)out_w, (int)out_h };

		state->render_options = HCGE_DSRO_NONE;
		state->drawingflags = HCGE_DSDRAW_NOFX;
		state->blittingflags = HCGE_DSBLIT_NOFX;
		state->destination.config.format = HCGE_DSPF_RGB16;
		state->destination.config.size.w = (int)out_w;
		state->destination.config.size.h = (int)out_h;
		state->source.config.format = HCGE_DSPF_RGB16;
		state->source.config.size.w = (int)width;
		state->source.config.size.h = (int)height;
		state->dst.phys = scaled_phys;
		/* Keep the intermediate compact.  The HC15xx can stage into a
		 * larger-pitch buffer, but its physical read-after-write path can
		 * stall when the scaled result is read through that larger pitch. */
		state->dst.pitch = out_w * sizeof(uint16_t);
		state->src.phys = source_phys;
		state->src.pitch = width * sizeof(uint16_t);
		state->accel = HCGE_DFXL_STRETCHBLIT;
		hcge_set_state(host.ge, state, state->accel);
		if (!hcge_stretch_blit(host.ge, &scaled_source,
				&scaled_destination)) {
			log_kmsg("GE oversized scale submit failed stage=stretch\n");
			return -1;
		}
		/* Complete the GE-to-GE read-after-write dependency before the
		 * second operation. Queue order alone is not sufficient on HC15xx. */
		if (ge_sync("scale") < 0)
			return -1;

		state->destination.config.size.w = (int)host.fb_width;
		state->destination.config.size.h = (int)host.fb_height;
		state->source.config.size.w = (int)out_w;
		state->source.config.size.h = (int)out_h;
		state->dst.phys = host.fb_phys;
		state->dst.pitch = host.fb_stride * sizeof(uint16_t);
		state->src.phys = scaled_phys;
		state->src.pitch = out_w * sizeof(uint16_t);
		state->accel = HCGE_DFXL_BLIT;
		hcge_set_state(host.ge, state, state->accel);
		if (badge_visible &&
			hcge_batch_begin(host.ge, &raw_batch, raw_batch_nodes,
				(unsigned)(sizeof(raw_batch_nodes) / sizeof(raw_batch_nodes[0]))) == 0)
			raw_batch_active = 1;
		if (!hcge_blit(host.ge, &scaled_destination, left, top)) {
			if (raw_batch_active)
				(void)hcge_batch_end(&raw_batch, 0);
			log_kmsg("GE oversized scale submit failed stage=present\n");
			return -1;
		}
		if (badge_visible)
			ge_submit_badge();
		if (raw_batch_active && hcge_batch_end(&raw_batch, 0) < 0)
			return -1;
		if (ge_sync("scaled") < 0)
			return -1;
		host.ge_next = (source_index + 1u) % host.ge_buffers;
		host.ge_width = width;
		host.ge_height = height;
		interval_ge_stage_frames++;
		if (!first_frame)
			log_kmsg("GE oversized scale synchronized\n");
		return 0;
	}
	if (width > out_w || height > out_h) {
		log_kmsg("GE oversized scale needs two source buffers\n");
		return -1;
	}
	memset(state, 0, sizeof(*state));
	state->render_options = HCGE_DSRO_NONE;
	state->drawingflags = HCGE_DSDRAW_NOFX;
	state->blittingflags = HCGE_DSBLIT_NOFX;
	state->destination.config.format = HCGE_DSPF_RGB16;
	state->destination.config.size.w = (int)host.fb_width;
	state->destination.config.size.h = (int)host.fb_height;
	state->source.config.format = direct_raw ? HCGE_DSPF_BGR555 :
		HCGE_DSPF_RGB16;
	state->source.config.size.w = (int)width;
	state->source.config.size.h = (int)height;
	state->dst.phys = host.fb_phys;
	state->dst.pitch = host.fb_stride * sizeof(uint16_t);
	state->src.phys = source_phys;
	state->src.pitch = direct_raw ? pitch : width * sizeof(uint16_t);
	/*
	 * The panel has one physical scanout buffer.  Submit the raw BGR555
	 * stretch and its optional FPS strips as one GE command batch, so the
	 * kernel sees one queue doorbell instead of exposing the tiny overlay
	 * blits as a separate update.  This also removes two ioctl round trips
	 * from every raw frame while keeping all pixel work on the GE.
	 */
	if (((direct_raw && raw_overlay_count) || badge_visible) &&
		hcge_batch_begin(host.ge, &raw_batch, raw_batch_nodes,
			(unsigned)(sizeof(raw_batch_nodes) / sizeof(raw_batch_nodes[0]))) == 0)
		raw_batch_active = 1;
	source = (HCGERectangle){ 0, 0, (int)width, (int)height };
	if (width == out_w && height == out_h) {
		state->accel = HCGE_DFXL_BLIT;
		hcge_set_state(host.ge, state, state->accel);
		if (!hcge_blit(host.ge, &source, (int)left, (int)top)) {
			if (raw_batch_active)
				(void)hcge_batch_end(&raw_batch, 0);
			return -1;
		}
	} else {
		state->accel = HCGE_DFXL_STRETCHBLIT;
		hcge_set_state(host.ge, state, state->accel);
		destination = (HCGERectangle){ (int)left, (int)top,
			(int)out_w, (int)out_h };
		if (!hcge_stretch_blit(host.ge, &source, &destination)) {
			if (raw_batch_active)
				(void)hcge_batch_end(&raw_batch, 0);
			return -1;
		}
	}
	if (direct_raw && raw_overlay_count) {
		unsigned overlay_index;

		for (overlay_index = 0; overlay_index < raw_overlay_count;
			overlay_index++)
			ge_submit_overlay(&raw_overlays[overlay_index]);
	}
	if (badge_visible)
		ge_submit_badge();
	if (raw_batch_active && hcge_batch_end(&raw_batch, 0) < 0)
		return -1;
	if (!first_frame)
		log_kmsg("GE first present submitted\n");
	host.ge_pending++;
	ge_stat.submits++;
	if (direct_raw) {
		/* The raw source is the emulator's live VRAM, not a queued snapshot. */
		if (ge_sync("raw") < 0)
			return -1;
	} else {
		host.ge_next = (host.ge_next + 1u) % host.ge_buffers;
	}
	/* Make the first frame observable before the first-frame marker. */
	if (!first_frame && !direct_raw) {
		if (ge_sync("first") < 0)
			return -1;
		log_kmsg("GE first present synchronized\n");
	}
	host.ge_width = width;
	host.ge_height = height;
	return 0;
}

/* Close the engine without the library's 1 s wait: the driver frees the
 * interrupt and the buffers of a closed file. */
static void ge_close(void)
{
	ge_irqs_collect();
#ifndef FROG_HOST
	if (ge_down) {
		close(host.ge->ge_fd);
		return;
	}
#endif
	hcge_close_context(host.ge);
}

/* Give the engine up after a present failure that a reset did not cure (it
 * holds no work: it has just been reset). */
static void ge_disable_cpu_fallback(void)
{
	unsigned i;

	if (!host.ge)
		return;
	for (i = 0; i < host.ge_buffers; i++) {
		if (host.ge_source_handle[i])
			(void)hcge_linux_free_buffer(host.ge,
				host.ge_source_handle[i]);
		host.ge_source[i] = NULL;
		host.ge_source_handle[i] = 0;
	}
	ge_close();
	host.ge = NULL;
	host.ge_buffers = 0;
	host.ge_pending = 0;
	/* The badge lived in the freed slab: redraw it into the CPU copy. */
	host.ge_badge = NULL;
	host.ge_badge_phys = 0;
	badge.drawn = 0;
}

static uint64_t monotonic_us(void);
static void pause_watch(void);
static int log_line(const char *line);
static void hang_arm(void);

/* docs/design.md §6.10: the frogbench video oracle, applied to every callback the
 * core makes (warm-up and load included), exactly as frogbench.c does. */
static void bench_video(const void *data, unsigned width, unsigned height,
	size_t pitch)
{
	const uint8_t *row = data;
	size_t bpp = host.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4 : 2;
	uint64_t t0, hv = bench_video_hash;
	unsigned y;

	bench_last_w = width;
	bench_last_h = height;
	if (!data)
		return;
	t0 = monotonic_us();
	for (y = 0; y < height; y++, row += pitch)
		hv = frog_hash_v2(hv, row, width * bpp);
	bench_video_hash = hv;
	bench_cb_us += (double)(monotonic_us() - t0);
}

/*
 * docs/design.md §6.9: GB/GBC (160x144 at x=16 in 192x144) and GBA (240x160 at
 * y=10 in 240x180) are presented through a black padded RGB565 source, so
 * the GE always stretches to the full 320x240 (a cropped GE destination is
 * unsafe).  The source is the next rotating GE surface (or, on the CPU
 * renderer, pause_pixels); its border is cleared once per surface.  The core
 * image is placed by one GE blit when its buffer is GE-addressable, else
 * copied by the CPU.  Returns NULL when the frame does not fit the layout
 * (it is then presented unpadded).
 */
static const uint16_t *pad_stage(const void *data, unsigned width,
	unsigned height, size_t pitch)
{
	size_t pad_bytes = (size_t)pad_w * pad_h * sizeof(uint16_t);
	size_t source_bytes = pitch * height;
	unsigned key = (pad_w << 16) | pad_h;
	unsigned index, y;
	uint16_t *buffer;
	uint32_t direct_phys = 0;

	if (!pad_geometry || width + pad_x > pad_w || height + pad_y > pad_h ||
			(height && source_bytes / height != pitch))
		return NULL;
	if (host.ge && host.ge_buffers) {
		if (pad_bytes > host.ge_source_bytes)
			return NULL;
		if (host.ge_pending && ge_sync("pad") < 0)
			return NULL;
		index = host.ge_next;
		buffer = host.ge_source[index];
	} else {
		if (pad_bytes > sizeof(pause_pixels))
			return NULL;
		index = GE_SOURCE_BUFFERS;
		buffer = pause_pixels;
	}
	if (pad_cleared[index] != key) {
		memset(buffer, 0, pad_bytes);
		/* Write the zeroes back before the GE writes the image area, so a
		 * later clean cannot overwrite GE output with stale lines. */
		if (host.ge && hcge_linux_cache_clean(host.ge, buffer,
				(unsigned)pad_bytes) < 0)
			return NULL;
		pad_cleared[index] = key;
	}
	if (host.ge && ((host.format == RETRO_PIXEL_FORMAT_RGB565 &&
			pitch >= (size_t)width * sizeof(uint16_t)) ||
			(host.format == RETRO_PIXEL_FORMAT_XRGB8888 &&
			pitch >= (size_t)width * sizeof(uint32_t)) ||
			(host.format == RETRO_PIXEL_FORMAT_0RGB1555 &&
			pitch >= (size_t)width * sizeof(uint16_t))) &&
			source_bytes <= UINT_MAX &&
			(uintptr_t)data + source_bytes >= (uintptr_t)data &&
			(uintptr_t)data + source_bytes <= 0xa0000000u)
		direct_phys = hcge_linux_cached_phys(data);
	if (direct_phys) {
		hcge_state *state = &host.ge->state;
		HCGERectangle source = { 0, 0, (int)width, (int)height };

		if (hcge_linux_cache_clean(host.ge, (void *)data,
				(unsigned)source_bytes) < 0)
			return NULL;
		memset(state, 0, sizeof(*state));
		state->render_options = HCGE_DSRO_NONE;
		state->drawingflags = HCGE_DSDRAW_NOFX;
		state->blittingflags = HCGE_DSBLIT_NOFX;
		state->destination.config.format = HCGE_DSPF_RGB16;
		state->destination.config.size.w = (int)pad_w;
		state->destination.config.size.h = (int)pad_h;
		state->source.config.format =
			host.format == RETRO_PIXEL_FORMAT_XRGB8888 ?
			HCGE_DSPF_RGB32 : host.format == RETRO_PIXEL_FORMAT_0RGB1555 ?
			HCGE_DSPF_ARGB1555 : HCGE_DSPF_RGB16;
		state->source.config.size.w = (int)width;
		state->source.config.size.h = (int)height;
		state->dst.phys = host.ge_source_phys[index];
		state->dst.pitch = pad_w * sizeof(uint16_t);
		state->src.phys = direct_phys;
		state->src.pitch = (uint32_t)pitch;
		state->accel = HCGE_DFXL_BLIT;
		hcge_set_state(host.ge, state, state->accel);
		/* Fenced: the core reuses its buffer after the callback. */
		ge_stat.submits++;
		if (hcge_blit(host.ge, &source, (int)pad_x, (int)pad_y) &&
				ge_sync("stage") == 0)
			return buffer;
		return NULL;
	}
	for (y = 0; y < height; y++) {
		const uint8_t *in = (const uint8_t *)data + y * pitch;
		uint16_t *out = buffer + (pad_y + y) * pad_w + pad_x;
		unsigned x;

		if (host.format == RETRO_PIXEL_FORMAT_RGB565)
			memcpy(out, in, width * sizeof(uint16_t));
		else if (host.format == RETRO_PIXEL_FORMAT_XRGB8888)
			for (x = 0; x < width; x++)
				out[x] = xrgb8888_to_565(((const uint32_t *)in)[x]);
		else
			for (x = 0; x < width; x++)
				out[x] = rgb1555_to_565(((const uint16_t *)in)[x]);
	}
	return buffer;
}

/* The CPU renderer's copy of the badge image (docs/design.md §6.7). */
static uint16_t badge_cpu_pixels[FROG_BADGE_W * FROG_BADGE_H];

/* Before a frame is drawn: 0 when it is not to be.  While the engine does not
 * answer at all (ge_down) nothing is drawn and nothing waits: the game and
 * the sound go on over the last picture, until the engine is back or, after
 * GE_DOWN_FRAMES, the CPU draws (in Stock).  An engine that answers after
 * every reset and stops on every page would cost GE_WAIT_MS a frame over a
 * frozen picture: after GE_FAULT_RUN of these the CPU draws too. */
static __attribute__((noinline)) int ge_ready(void)
{
	if (!host.ge)
		return 1;
	/* at work without any (the submit would wait for it, up to 1 s) */
	if (!ge_down && !host.ge_pending && ge_busy())
		(void)ge_sync("idle");
	if (ge_stat.run < GE_FAULT_RUN) {
		if (!ge_down)
			return 1;
		if (!ge_busy()) {
			(void)hcge_reset(host.ge);
			ge_down = 0;
			frog_mark("player engine back down=%u", ge_stat.down);
			return 1;
		}
		if (++ge_stat.down < GE_DOWN_FRAMES)
			return 0;
	}
	log_kmsg("GE down; using CPU renderer\n");
	ge_disable_cpu_fallback();
	return 1;
}

/* A frame on the glass: the engine, after a fault once more on the reset
 * engine, and the CPU when that does not work either.  0: not drawn (the
 * engine is down). */
static int present_frame(const void *data, unsigned width, unsigned height,
	size_t pitch, unsigned out_w, unsigned out_h, unsigned left, unsigned top)
{
	int drawn = 0, tries;

	for (tries = 0; tries < 2 && host.ge && !ge_down && !drawn; tries++) {
		const unsigned faults = ge_stat.faults;

		drawn = ge_present(data, width, height, pitch, out_w, out_h, left, top) == 0;
		if (!drawn && ge_stat.faults == faults)
			ge_fault("submit"); /* a node was refused */
	}
	if (host.ge && ge_down)
		return 0;
	if (!drawn) {
		if (host.ge)
			log_kmsg("GE present failed after engine reset; using CPU renderer\n");
		ge_disable_cpu_fallback();
		cpu_present(data, width, height, pitch, out_w, out_h, left, top);
	}
	/* The CPU renderer draws no overlay: blit the badge (its CPU copy,
	 * badge_cpu_pixels, since there is no GE slab) by hand. */
	if (!host.ge && badge_visible && badge_src_w && host.fb &&
			host.fb_width >= FROG_BADGE_X + GE_BADGE_WIDTH &&
			host.fb_height >= FROG_BADGE_Y + GE_BADGE_HEIGHT) {
		unsigned y;

		for (y = 0; y < GE_BADGE_HEIGHT; y++)
			memcpy(host.fb + (FROG_BADGE_Y + y) * host.fb_stride +
				FROG_BADGE_X + badge_src_x,
				badge_cpu_pixels + y * GE_BADGE_WIDTH + badge_src_x,
				badge_src_w * sizeof(uint16_t));
#ifdef __mips__
		(void)cacheflush(host.fb, (int)host.fb_bytes, BCACHE);
#endif
	}
	return 1;
}

/*
 * Scanout page flips (docs/design.md §6.11; frog_hw.h).  From the second presented
 * frame on, every frame is stretched into a page that is neither scanned
 * nor staged, and its descriptor is staged only once the GE has finished
 * with it: the GMA applies the staged descriptor at the next frame
 * boundary, so a frame is never shown half-written (the moving horizontal
 * tear of the single live page).  Nothing waits for vblank: the staging
 * happens before the pacer sleeps, or in the next present, after its CPU
 * staging work and before its stretch, when the core runs below full
 * speed (four pages: the next frame's page is chosen without waiting for
 * the GE to finish the previous one).  The pause menu, the CPU renderer and everything
 * after the player draw into the home page, so the home descriptor comes
 * back (with the newest frame copied into it) before those run.
 */
static int flip_state;           /* 0 not tried yet, 1 on, -1 off */

static int ge_page_copy(uint32_t dst, uint32_t src, void *ctx)
{
	hcge_state *state;
	HCGERectangle rect = { 0, 0, (int)host.fb_width, (int)host.fb_height };

	(void)ctx;
	if (!host.ge || follow_finish() < 0 || ge_sync("home") < 0)
		return -1;
	/* Follow's page holds strips of older frames: the newest frame whole */
	if (follow_kept)
		src = host.ge_source_phys[follow_no % FROG_FOLLOW_HIST] + FOLLOW_KEEP_OFFSET;
	state = &host.ge->state;
	memset(state, 0, sizeof(*state));
	state->render_options = HCGE_DSRO_NONE;
	state->drawingflags = HCGE_DSDRAW_NOFX;
	state->blittingflags = HCGE_DSBLIT_NOFX;
	state->destination.config.format = HCGE_DSPF_RGB16;
	state->destination.config.size.w = (int)host.fb_width;
	state->destination.config.size.h = (int)host.fb_height;
	state->source.config.format = HCGE_DSPF_RGB16;
	state->source.config.size.w = (int)host.fb_width;
	state->source.config.size.h = (int)host.fb_height;
	state->dst.phys = dst;
	state->dst.pitch = host.fb_stride * sizeof(uint16_t);
	state->src.phys = src;
	state->src.pitch = host.fb_stride * sizeof(uint16_t);
	state->accel = HCGE_DFXL_BLIT;
	hcge_set_state(host.ge, state, state->accel);
	if (!hcge_blit(host.ge, &rect, 0, 0) || ge_sync("copy") < 0)
		return -1;
	return 0;
}

/* Counters of the flip path (bench line player_flip, flip off marker):
 * syncs = GE waits the staging needed (0 when the CPU staging's own fence
 * already finished the GE's work), avoided = measured frames whose
 * previous page was still unstaged when the next one was chosen,
 * deadline = commits made at the pacer deadline (opt-in matched refresh).
 * Counters only: no clock reads on the per-frame path. */
static unsigned flip_settle_syncs, flip_bench_avoided, flip_deadline_commits;

/* Screen modes (frog_screen.h; docs/design.md §6.11 "Screen modes").  screen_want
 * is the mode this session asks for: Smooth, or 0 = Stock.  In Smooth the
 * present path is the paced queue: a frame is committed only once the
 * previous commit has latched, else it waits in flip_pending; a newer
 * frame replaces a waiting one (screen_skips). */
static int screen_want;
static const char *screen_ran = "stock"; /* what the session used, for the log */
static char screen_fb[32];               /* ... and why not Smooth */
static unsigned screen_commits, screen_skips, screen_waits;
/* frames the core handed over without a picture (video callback with NULL
 * data: a frame dupe, e.g. gambatte when its audio runs ahead); the panel
 * shows the previous picture again in every mode.  For the log. */
static unsigned video_nulls;
/* the session's work time a frame (250 us buckets) and the frames whose
 * work took longer than the game's frame, for the log */
static unsigned work_hist[128], work_n, work_over;
/* the longest time from one frame's end to the next, and its uptime */
static uint64_t frame_end_us;
static unsigned frame_gap_us, frame_gap_up;

static unsigned hist_pct(const unsigned *h, unsigned buckets, unsigned total, unsigned pct,
			 unsigned width)
{
	unsigned i, acc = 0;

	if (!total)
		return 0;
	for (i = 0; i < buckets; i++) {
		acc += h[i];
		if (acc * 100u >= total * pct)
			break;
	}
	return i * width + width / 2u;
}

/* A live job's gaps of more than 50 ms between two frames: how many, the three
 * longest and when. */
static struct { unsigned n, us[3], up[3]; } live_gaps;

static __attribute__((noinline)) void live_gap(unsigned us)
{
	unsigned i, j;

	live_gaps.n++;
	for (i = 0; i < 3u && us <= live_gaps.us[i]; i++)
		;
	if (i == 3u)
		return;
	for (j = 2; j > i; j--) {
		live_gaps.us[j] = live_gaps.us[j - 1u];
		live_gaps.up[j] = live_gaps.up[j - 1u];
	}
	live_gaps.us[i] = us;
	live_gaps.up[i] = uptime_s();
}

/* Once a frame, before the pacing.  Not inlined, and its state is static:
 * main()'s stack frame places the core's stack in the D-cache
 * (test/layout-player.sh). */
static __attribute__((noinline)) void work_note(const struct timespec *now, uint64_t start_us)
{
	const uint64_t end = (uint64_t)now->tv_sec * 1000000u + (uint64_t)now->tv_nsec / 1000u;
	const uint32_t us = (uint32_t)(end - start_us);
	const unsigned b = us / 250u;
	const int over = (uint64_t)us * 1000u > (uint64_t)pacer.frame_ns;

	if (frame_end_us && end - frame_end_us > frame_gap_us) {
		frame_gap_us = (unsigned)(end - frame_end_us);
		frame_gap_up = uptime_s();
	}
	if (live_s && frame_end_us && end - frame_end_us > 50000u)
		live_gap((unsigned)(end - frame_end_us));
	frame_end_us = end;

	work_hist[b < 127u ? b : 127u]++;
	work_n++;
	work_over += (unsigned)over;
	if (frogcore_frame)
		frogcore_frame(us, over); /* render_log.h */
}

static int flip_bench_frame(void)
{
	return bench_mode && frame_no >= bench_warmup;
}

/* Stage the rendered page once the GE is done with it.  Called after the
 * next frame's CPU staging work (ge_present), before the pacer sleeps, and
 * before the home page comes back; never at the start of a present, where
 * a wait for the GE would no longer overlap the CPU's own work. */
static int flip_settle(void)
{
	if (!flip_pending)
		return 0;
	/* paced queue: the previous commit must have latched (one GMA read) */
	if (frog_screen_mode() != FROG_SCREEN_STOCK && !frog_flip_latched()) {
		screen_waits++;
		return 0;
	}
	if (seen_going) /* its latch is behind it */
		seen_latch();
	if (follow_finish() < 0)
		return 0;
	if (host.ge && host.ge_pending) {
		flip_settle_syncs++;
		if (ge_sync("settle") < 0)
			return 0;
	}
	frog_flip_commit(flip_pending);
	if (seen_page) {
		seen_going = flip_pending == seen_page;
		if (!seen_going)
			seen_page = 0; /* it never went out */
	}
	flip_pending = 0;
	if (frog_screen_mode() != FROG_SCREEN_STOCK) {
		screen_commits++;
		frog_screen_frame();
		if (frog_screen_follow_pages())
			frog_screen_follow_commit(&follow_page);
	}
	return 1;
}

/* flip_settle() that waits (at most 50 ms) for the latch the paced queue
 * needs: before the home page comes back and when no page is free. */
static void flip_settle_wait(void)
{
	uint64_t t0 = 0;

	while (flip_pending && !flip_settle()) {
		if (!t0)
			t0 = monotonic_us();
		else if (monotonic_us() - t0 > 50000u)
			break;
	}
}

static __attribute__((noinline)) void pacer_place(void)
{
	uint64_t t = frog_screen_place();

	if (t) {
		int64_t ns = (int64_t)t * 1000 - pacer.frame_ns;

		pacer.deadline.tv_sec = (time_t)(ns / 1000000000);
		pacer.deadline.tv_nsec = (long)(ns % 1000000000);
		pacer.valid = 1;
	}
}

/* The end of a frame with Follow: plain Smooth's pacing (main()), with the
 * deadline kept at its place in the stream's frame and, at the wake, the
 * stream's edge measured and the scan line read.  Works on when Follow draws plain pages after a fault. */
static __attribute__((noinline)) void follow_step(const struct timespec *now)
{
	const int64_t ns = frog_screen_follow_align((int64_t)now->tv_sec * 1000000000 + now->tv_nsec,
		(int64_t)pacer.deadline.tv_sec * 1000000000 + pacer.deadline.tv_nsec);
	struct timespec deadline;
	int late;

	if (seen_going == 2 && frog_panel_count() - seen_at > SEEN_WAIT_US * 459u)
		seen_latch();
	(void)follow_finish();
	if (ns) {
		const int64_t t = (int64_t)pacer.deadline.tv_sec * 1000000000 +
			pacer.deadline.tv_nsec + ns;

		pacer.deadline.tv_sec = (time_t)(t / 1000000000);
		pacer.deadline.tv_nsec = (long)(t % 1000000000);
	}
	late = !sf2000_pacer_step(&pacer, now, &deadline);
	if (!late) {
		int64_t t;

		flip_settle();
		/* read again: settling can have waited for the engine */
		(void)clock_gettime(CLOCK_MONOTONIC, &deadline);
		t = frog_screen_follow_lead((int64_t)deadline.tv_sec * 1000000000 + deadline.tv_nsec,
			(int64_t)pacer.deadline.tv_sec * 1000000000 + pacer.deadline.tv_nsec);
		deadline.tv_sec = (time_t)(t / 1000000000);
		deadline.tv_nsec = (long)(t % 1000000000);
		(void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline, NULL);
	} else if (frog_screen_follow_settle_now()) {
		flip_settle();
	}
	if (!frog_screen_follow_on())
		return;
	if (frog_screen_follow_wake(late, flip_pending != 0)) {
		flip_pending = 0;
		follow_last.unchecked = 0; /* it never goes out: follow_check() would wait for it */
		screen_skips++;
	}
	if (late)
		return;
	if (flip_settle())
		flip_deadline_commits++;
	if (frog_screen_follow_pages())
		follow_check();
}

/* Leave the session's mode (pause, exit, a stalled latch, the CPU
 * renderer): the home page is scanned in Stock afterwards. */
static void screen_leave(const char *why)
{
	int r;

	if (frog_screen_mode() == FROG_SCREEN_STOCK)
		return;
	r = frog_screen_leave();
	follow_kept = 0;
	frog_mark("player screen leave why=%s r=%d", why, r);
}

/* Enter Smooth (game start, resume); Stock on any failure. */
static void screen_enter(const char *why)
{
	int r;

	frame_end_us = 0; /* a pause is not a gap, in Stock neither */
	if (!screen_want || flip_state <= 0 || frog_screen_failed(screen_want))
		return;
	hang_arm();
	flip_pending = 0;
	r = frog_screen_enter(screen_want, host.fps);
	follow_kept = 0;
	seen_page = 0;
	seen_going = 0;
	follow_last.unchecked = 0;
	frog_mark("player screen %s mode=%s r=%d code=%s period_us=%u", why,
		  frog_screen_key(screen_want), r, frog_screen_code(), frog_screen_period_us());
	if (r == 0) {
		pacer_place();
		screen_ran = frog_screen_key(screen_want);
	} else {
		snprintf(screen_fb, sizeof(screen_fb), "%s:%s", frog_screen_key(screen_want),
			 frog_screen_code());
	}
}

/* The engine's part of the session line.  ge1, ge2: the first two faults, as
 * place@uptime:status/first/producer/page's list+words, the addresses from the
 * start of the driver's queue (its nodes begin at 420). */
static int ge_log(char *buf, int n)
{
	unsigned i, len;

	if (host.ge)
		ge_irqs_collect();
	len = (unsigned)snprintf(buf, (size_t)n, "ge=%u/%u ge_wait=%u ge_wraps=%u ge_subs=%u ge_irq=%u/%u ",
				 ge_stat.faults, ge_stat.down, ge_stat.wait_max_us, ge_stat.wraps,
				 ge_stat.submits, ge_stat.irqs, ge_stat.irq_busy);
	if (host.ge)
		ge_irqs_uncollect(); /* the game may go on */
	for (i = 0; i < 2u && i < ge_stat.faults && ge_stat.at[i].where; i++)
		len += (unsigned)snprintf(buf + len, (size_t)n - len, "ge%u=%s@%u:%x/%x/%x/%x+%u ", i + 1u,
			ge_stat.at[i].where, ge_stat.at[i].up, (unsigned)ge_stat.at[i].status,
			(unsigned)ge_stat.at[i].first, (unsigned)ge_stat.at[i].producer,
			(unsigned)ge_stat.at[i].list, (unsigned)ge_stat.at[i].words);
	return (int)len;
}

/* What the finished pages held (follow_check()): points as older frame (right) /
 * newest frame (the piece is missing) / neither / right only at the second
 * look; strips2: those of way 2, given up for way 3; fin_us: the waits for the
 * base, mean/most; latch: the page looked at was the one scanned next. */
static int seen_log(char *buf, int n)
{
	int len = snprintf(buf, (size_t)n, "way=%d strips=%u/%u/%u/%u base=%u/%u chk=%u/%u fin_us=%u/%u "
			   "latch=%u/%u refused=%u ", follow_way, seen.pts[0], seen.pts[1], seen.pts[2],
			   seen.pts[3], seen.base[0], seen.base[1], seen.n, seen.us_max,
			   fin_n ? fin_us / fin_n : 0, fin_max, seen.latch[0], seen.latch[1],
			   follow_refused);

	if (follow_way == FROG_FOLLOW_CLEAR)
		len += snprintf(buf + len, (size_t)(n - len), "strips2=%u/%u/%u ", seen_was[0],
				seen_was[1], seen_was[2]);
	return len;
}

/* The game's line in the card's log, once, when the flips end (req=auto).
 * at_pause: the same figures up to now as a line of their own (req=pause), for
 * a console that is switched off without Quit Game; the last line of a
 * game counts, never their sum. */
static __attribute__((noinline)) void session_log(int at_pause)
{
	static char extra[1600];
	int n;

	if (!screen_want || bench_mode || cutoff_now())
		return;
	n = snprintf(extra, sizeof(extra), "commits=%u waits=%u skips=%u ran=%s fb=%s "
		     "notdrawn=%u late=%u over=%u/%u work_p50_us=%u work_p95_us=%u "
		     "work_p99_us=%u nulls=%u gap_us=%u@%u up=%u ",
		     screen_commits, screen_waits, screen_skips, screen_ran,
		     screen_fb[0] ? screen_fb : "-", speed_skipped, speed_late,
		     work_over, work_n, hist_pct(work_hist, 128, work_n, 50, 250),
		     hist_pct(work_hist, 128, work_n, 95, 250),
		     hist_pct(work_hist, 128, work_n, 99, 250), video_nulls,
		     frame_gap_us, frame_gap_up, uptime_s());
	n += ge_log(extra + n, (int)sizeof(extra) - n);
	n += seen_log(extra + n, (int)sizeof(extra) - n);
	(void)frog_screen_follow_summary(extra + n, (int)sizeof(extra) - n);
	frog_screen_log_session(at_pause ? "pause" : "auto", host.fps, extra);
	pause_watch();
	if (live_s && !at_pause) { /* the results file: also when the log is full */
		printf("display %s\n", extra);
		fflush(stdout);
	}
	if (render_log_line(extra, FROG_LOG_LINE_MAX, at_pause ? "pause" : "quit", uptime_s(),
			    (unsigned)state_id.rom_crc))
		(void)log_line(extra);
}

/* The home page scanned again, the newest frame in it; off != 0 also
 * turns flips off for good (exit, CPU renderer, a stalled latch). */
static void flip_home(int off, const char *why)
{
	if (flip_state <= 0)
		return;
	flip_settle_wait();
	/* Smooth: the newest frame is copied home at Smooth timing, then the
	 * mode is left. */
	if (frog_flip_home(host.ge ? ge_page_copy : NULL, NULL, off) < 0)
		log_kmsg("scanout flip: home latch not seen\n");
	screen_leave(why);
	flip_pending = 0;
	host.fb_phys = FROG_SCANOUT_HOME;
	if (off) {
		struct frog_flip_stats st;

		frog_flip_get_stats(&st);
		frog_mark("player flip off reason=%s commits=%u latch_timeouts=%u "
			"deadline=%u syncs=%u gma_reads=%u clock_reads=%u",
			why, st.commits, st.latch_timeouts, flip_deadline_commits,
			flip_settle_syncs, st.gma_reads, st.clock_reads);
		flip_state = -1;
		session_log(0);
	}
}

/* Before a present: the page to stretch into (host.fb_phys).  It is never
 * the page still waiting to be staged (flip_pending: the GE may still be
 * writing it), so nothing here waits for the GE. */
static void flip_prepare(void)
{
	uint32_t page;

	if (flip_state == 0) {
		int r = -ENODEV;

		flip_state = -1;
		if (host.ge && host.fb_phys == FROG_SCANOUT_HOME &&
				host.fb_width == 320u && host.fb_height == 240u &&
				host.fb_stride == 320u)
			r = frog_flip_open();
		if (r == 0) {
			struct frog_flip_stats st;

			frog_flip_get_stats(&st);
			flip_state = 1;
			frog_mark("player flip on open_us=%u", st.open_us);
			screen_enter("enter");
		} else {
			char details[64];

			snprintf(details, sizeof(details),
				"scanout flips off err=%d\n", r);
			log_kmsg(details);
			frog_mark("player flip unavailable err=%d", r);
		}
	}
	if (flip_state <= 0)
		return;
	if (flip_pending && frog_screen_mode() != FROG_SCREEN_STOCK)
		(void)flip_settle(); /* the paced queue: commit when latched */
	page = frog_flip_target_avoid(flip_pending);
	if (!page && flip_pending) {
		/* the stall limit (or no free page): settle and ask again */
		flip_settle_wait();
		page = frog_flip_target();
	}
	if (!page) {
		flip_home(1, "latch");
		return;
	}
	if (flip_pending && flip_bench_frame())
		flip_bench_avoided++;
	host.fb_phys = page;
	follow_no++;
	follow_kept = 0;
}

/* After a present: stage later (flip_settle), or stop when the present
 * fell back to the CPU renderer (it wrote the home page).  Not drawn (the
 * engine is down): the last page stays. */
static void flip_presented(int drawn)
{
	uint32_t producer;

	if (flip_state <= 0)
		return;
	if (!drawn) {
		flip_pending = 0;
		return;
	}
	if (!host.ge) {
		flip_pending = 0;
		host.fb_phys = FROG_SCANOUT_HOME;
		screen_leave("cpu");
		frog_flip_rehome_fast();
		flip_state = -1;
		frog_mark("player flip off reason=cpu");
		session_log(0);
		return;
	}
	if (flip_pending && frog_screen_mode() != FROG_SCREEN_STOCK)
		screen_skips++; /* a newer frame replaces the waiting one */
	flip_pending = host.fb_phys;
	producer = ge_producer();
	if (producer < ge_stat.producer)
		ge_stat.wraps++;
	ge_stat.producer = producer;
	if (frog_screen_mode() != FROG_SCREEN_STOCK)
		(void)frog_screen_poll();
}

/* ---- the tear check (tearcheck.h; docs/design.md §6.11 "Tear check") ----
 *
 * A live job whose game paces and sounds as ever, while the present path gets
 * the check's picture: staging, scaled copies, strips, engine, flips and
 * pacing are those of play.  live_step() moves it from step to step. */
static uint16_t *tear_px;
static unsigned tear_frame;             /* the pictures drawn */
static unsigned tear_no;                /* the step, 0: the warning */
static int tear_now;                    /* the trim in use before it */
static struct {
	unsigned frame, pages, cut, up;
	int trim;
	char why[12];
	struct follow_seen seen;
} tear_at[TEARCHECK_STEPS + 2];

static __attribute__((noinline)) const void *tear_picture(unsigned *w, unsigned *h, size_t *pitch)
{
	if (!tear_px) {
		tear_px = malloc(TEARCHECK_W * TEARCHECK_H * sizeof(*tear_px));
		if (!tear_px)
			return NULL;
	}
	tearcheck_draw(tear_px, tear_frame++, tear_no);
	*w = TEARCHECK_W;
	*h = TEARCHECK_H;
	*pitch = TEARCHECK_W * sizeof(*tear_px);
	return tear_px;
}

/* Once a frame, us: the time played.  In a step nothing changes but the trim,
 * and in OFF the pages are whole. */
static void tear_step(uint64_t us, int end)
{
	const unsigned no = end ? TEARCHECK_STEPS + 1u : tearcheck_step(us, live_s);
	struct frog_screen_follow_now n;
	unsigned i;

	if (no == tear_no)
		return;
	frog_screen_follow_get(&n);
	for (i = tear_no + 1u; i <= no; i++) { /* a step can be skipped by a long gap */
		tear_at[i].frame = tear_frame;
		tear_at[i].pages = n.pages;
		tear_at[i].cut = n.cut;
		tear_at[i].up = uptime_s();
		tear_at[i].seen = seen;
	}
	snprintf(tear_at[tear_no].why, sizeof(tear_at[0].why), "%s", n.why);
	tear_no = no;
	if (end)
		return;
	frog_screen_follow_plain(no == 1u);
	frog_screen_follow_trim(tearcheck_trim(no, tear_now));
	follow_way = tearcheck_way(no);
	frog_screen_follow_get(&n);
	tear_at[no].trim = n.trim;
	frog_mark("player tear step=%s trim=%d frame=%u", tearcheck_label(no), n.trim, tear_frame);
}

/* One line a step: its number, its trim, the pictures drawn (the first one's
 * number is the film's: modulo 256 in the strip of white cells), how many of the
 * pages went out and were made of pieces, why Follow was off at its end; the
 * way they were drawn and what the pages looked at held (seen_log()). */
static void tear_report(void)
{
	unsigned i;

	frog_screen_follow_trim(tear_now);
	for (i = 1; i <= TEARCHECK_STEPS; i++) {
		const struct follow_seen *a = &tear_at[i].seen, *b = &tear_at[i + 1u].seen;

		printf("tear step=%s trim=%d first=%u frames=%u pages=%u cut=%u follow=%s up=%u way=%d "
		       "strips=%u/%u/%u/%u base=%u/%u latch=%u/%u%s\n",
		       tearcheck_label(i), tear_at[i].trim, tear_at[i].frame,
		       tear_at[i + 1u].frame - tear_at[i].frame, tear_at[i + 1u].pages - tear_at[i].pages,
		       tear_at[i + 1u].cut - tear_at[i].cut, tear_at[i].why, tear_at[i].up,
		       tearcheck_way(i), b->pts[0] - a->pts[0], b->pts[1] - a->pts[1],
		       b->pts[2] - a->pts[2], b->pts[3] - a->pts[3], b->base[0] - a->base[0],
		       b->base[1] - a->base[1], b->latch[0] - a->latch[0], b->latch[1] - a->latch[1],
		       i == TEARCHECK_NOW + 1u ? " now" : "");
	}
}

static void video(const void *data, unsigned width, unsigned height,
	size_t pitch)
{
	unsigned out_w, out_h, left, top;
	uint32_t hash;
	const uint16_t *padded = NULL;
	uint64_t present_start = 0;
	unsigned faults;
	int drawn = 0;

	if (bench_mode)
		bench_video(data, width, height, pitch);
#ifdef FROG_HOST
	host_hash_video(data, width, height, pitch,
		host.format == RETRO_PIXEL_FORMAT_XRGB8888 ? 4u : 2u,
		(unsigned)host.format);
#endif
	/*
	 * Some cores publish transient blank frames from retro_load_game().
	 * Preserve the launcher's loading card until the ROM and core are fully
	 * ready; the first post-load retro_run() remains the ownership handoff.
	 */
	if (loading_game)
		return;
	/* docs/design.md §6.8: a render-skipped frame is not presented, whether or not
	 * the core honoured GET_AUDIO_VIDEO_ENABLE. */
	if (av_skip)
		return;
	if (tear_check && host.fb)
		data = tear_picture(&width, &height, &pitch);
	if (!data || !host.fb || !width || !height) {
		if (first_frame)
			video_nulls++;
		if (!first_frame) {
			char details[128];
			snprintf(details, sizeof(details),
				"video callback deferred data=%u size=%ux%u\n",
				data != NULL, width, height);
			log_kmsg(details);
		}
		return;
	}
	hash = first_frame ? 0 : frame_hash(data, height, pitch);
	/*
	 * The SF2000 panel is physically rotated and its display pipeline presents
	 * the 320x240 scanout as the handheld's full viewport.  Use the complete
	 * destination.  Besides matching the requested full-screen game mode, this
	 * follows the vendor GE's proven full-surface stretch contract; a cropped
	 * destination makes the HC15xx scaler continue to the surface boundary.
	 */
	out_w = host.fb_width;
	out_h = host.fb_height;
	left = 0;
	top = 0;
	if (bench_mode)
		present_start = monotonic_us();
	if (!ge_ready())
		return;
	/* The first frame goes to the home page (and is checked there). */
	if (first_frame)
		flip_prepare();
	faults = ge_stat.faults;
	if (pad_geometry && !tear_check)
		padded = pad_stage(data, width, height, pitch);
	if (tear_check) {
		const enum retro_pixel_format previous = host.format;

		host.format = RETRO_PIXEL_FORMAT_RGB565;
		drawn = present_frame(data, width, height, pitch, out_w, out_h, left, top);
		host.format = previous;
	} else if (pad_geometry && !padded && ge_stat.faults != faults) {
		/* a fault while staging: this frame is not drawn */
	} else if (padded) {
		enum retro_pixel_format previous = host.format;

		host.format = RETRO_PIXEL_FORMAT_RGB565;
		drawn = present_frame(padded, pad_w, pad_h, pad_w * sizeof(uint16_t),
			out_w, out_h, left, top);
		host.format = previous;
	} else {
		drawn = present_frame(data, width, height, pitch, out_w, out_h, left, top);
	}
	if (first_frame)
		flip_presented(drawn);
	if (bench_mode)
		present_us_total += monotonic_us() - present_start;
	if (!first_frame) {
		uint32_t scanout_hash = frame_hash(host.fb, host.fb_height,
			host.fb_stride * sizeof(*host.fb));
		char details[192];

		snprintf(details, sizeof(details),
			"first frame %ux%u pitch=%lu format=%u source_hash=%08x scanout_hash=%08x fb=%ux%u stride=%u\n",
			width, height, (unsigned long)pitch, (unsigned)host.format, hash,
			scanout_hash, host.fb_width, host.fb_height,
			host.fb_stride * 2u);
		log_kmsg(details);
#if defined(__mips__) && !defined(FROG_HOST)
		(void)hc15xx_retained_mark(
			(volatile struct hc15xx_retained_log *)(uintptr_t)
				HC15XX_RETAINED_UNCACHED,
			"frontend-first-source", 0x62u, hash);
		(void)hc15xx_retained_mark(
			(volatile struct hc15xx_retained_log *)(uintptr_t)
				HC15XX_RETAINED_UNCACHED,
			"frontend-first-scanout", 0x63u, scanout_hash);
#endif
		frog_mark("player first-frame size=%ux%u padded=%ux%u presenter=%s",
			width, height, padded ? pad_w : width,
			padded ? pad_h : height, host.ge ? "GE" : "CPU");
		first_frame = 1;
	}
#ifdef FROG_HOST
	host_frame_presented(host.fb, host.fb_width, host.fb_height,
		host.fb_stride, frame_no);
#endif
}

/*
 * Optional QPSX zero-copy path.  The ordinary libretro pixel-format
 * negotiation remains RGB565 for every core (and for QPSX menus); this narrow
 * entry point labels only a native PS1 VRAM callback as BGR555 so the GE
 * presenter can submit it without a CPU conversion pass.
 */
void sf2000_video_vram(const void *data, unsigned width, unsigned height,
	size_t pitch)
{
	enum retro_pixel_format previous = host.format;

	host.format = RETRO_PIXEL_FORMAT_0RGB1555;
	video(data, width, height, pitch);
	host.format = previous;
}

void sf2000_video_vram_fps(const void *data, unsigned width, unsigned height,
	size_t pitch, const void *left, unsigned left_width,
	unsigned left_height, size_t left_pitch, const void *right,
	unsigned right_width, unsigned right_height, size_t right_pitch)
{
	enum retro_pixel_format previous = host.format;

	raw_overlay_count = 0;
	if (left && left_width && left_height) {
		struct ge_overlay_request request;

		if (ge_prepare_fps_overlay(0u, left, left_width, left_height,
			left_pitch, &request) <= 0)
			request = (struct ge_overlay_request){ left, 0u, left_width,
				left_height, left_pitch, 2u, 2u };
		request.x = 2u;
		request.y = 2u;
		raw_overlays[raw_overlay_count++] = request;
	}
	if (right && right_width && right_height) {
		struct ge_overlay_request request;

		if (ge_prepare_fps_overlay(1u, right, right_width, right_height,
			right_pitch, &request) <= 0)
			request = (struct ge_overlay_request){ right, 0u, right_width,
				right_height, right_pitch, 0u, 2u };
		request.x = host.fb_width > right_width + 2u ?
			host.fb_width - right_width - 2u : 0u;
		request.y = 2u;
		raw_overlays[raw_overlay_count++] = request;
	}
	host.format = RETRO_PIXEL_FORMAT_0RGB1555;
	video(data, width, height, pitch);
	host.format = previous;
	raw_overlay_count = 0;
}

/*
 * ---- audio: the stream (docs/design.md §6.5 "Audio", round 4) ----
 *
 * The sound driver (kernel patch 0010) owns the hardware: its five
 * configurations, its own ring, the start on zeros, the supervisor.  The
 * player sets `sound` and `level` from the choice file (frog_snd.h), opens
 * one mono S16 stream at the configuration's rate, primes it with silence to
 * the queue target and starts it.  A late frame never stops the stream
 * (start and stop thresholds at the boundary): the driver's top-up plays
 * zeros, at most 40 ms ahead, and the sustain repeats below stay above it.
 * Pause drops the stream (the driver fades it out, the amplifier goes off);
 * resume prepares it, primes it and starts it again.  `health` is read
 * through a kept descriptor once a second (every 100 ms while the queue is
 * off its target, snd_health_poll): when the driver repaired its stream
 * the rate control goes back to its state from before the fault and the
 * queue is brought back to its target once, by leaving game audio out
 * (frog_ratectl_reseed/excess), with the rate held meanwhile.
 */
#ifdef FROG_HOST
static int snd_io_open(const char *path, int flags) { return open(path, flags); }
static int snd_io_close(int fd) { return close(fd); }
static int snd_io_ioctl(int fd, unsigned long r, void *a) { return ioctl(fd, r, a); }
static ssize_t snd_io_write(int fd, const void *d, size_t n) { return write(fd, d, n); }
static const struct frog_snd_io snd_host_io = { snd_io_open, snd_io_close, snd_io_ioctl,
						snd_io_write };
#endif

static struct frog_snd_choice snd_choice;
static int snd_cfg = FROG_SND_STANDARD, snd_level = FROG_SND_LEVEL_DEFAULT, snd_floor;
static int snd_sel_rc;
static int snd_health_fd = -1;
static struct frog_snd_health snd_health;
static unsigned snd_reinit_seen, snd_rungup_seen;
static int snd_null_seen;
static uint64_t snd_health_us;
static unsigned snd_skip;               /* game frames to leave out (catch-up) */
static int snd_start_failed;            /* START (open/resume) failed: retried */
static long snd_prev_delay = -1;        /* the last delay read (-1: none yet) */
static uint64_t snd_prev_us;
static int snd_low_held;                /* a too-fast fall awaits confirmation */
static int snd_repair_pending;          /* a repair seen, its stream not yet playing */
static uint64_t snd_retry_us;
static struct frog_ratectl ratectl;
/* round 5 */
static int snd_safe;                    /* the driver's `safe` (L+R): round 4's path */
static int snd_start_pending;           /* START after the next present */
static unsigned snd_start_waited;       /* presents the START waited for the screen */
/* The first START waits for the game's screen set-up (flip open and the
 * blocking screen enter, flip_prepare at the second present: 250-514 ms on
 * the device [DEV], 327 ms in the model); a core that presents nothing
 * starts after this many frames (under the queue target's worth). */
#define SND_START_WAIT_FRAMES 8u
static struct frog_lim snd_lim;
static unsigned audio_zero_run;         /* exact zeros the game sent, in a row */
static struct {
	unsigned dry, low, refills, over50;
	unsigned long zero_frames;      /* zeros the player wrote (gaps, refills) */
	uint64_t last_us, max_us;       /* wall time between two refill calls */
	const char *why;
} snd_gap;
/* this game's figures for the S log lines */
static struct {
	unsigned rate_lo, rate_hi;      /* applied rate, Hz */
	long dly_lo, dly_hi;            /* queue delay, frames */
	unsigned repairs, caught_up;
	uint32_t rom_crc;
	uint64_t t0_us;
	unsigned seq;
	/* the pause menu's ticks and their part of the driver's counters
	 * starts/stops, tu_ms and tu_n (docs/design.md §6.5) */
	unsigned mt_starts, mt_ticks, mt_tu_ms, mt_tu_n;
} snd_stats;

static void snd_stats_reset(void)
{
	snd_stats.rate_lo = snd_stats.rate_hi = host.audio_sink_rate;
	snd_stats.dly_lo = LONG_MAX;
	snd_stats.dly_hi = 0;
	memset(&snd_gap, 0, sizeof(snd_gap));
	snd_gap.why = "-";
	frog_lim_init(&snd_lim);
}

/* 32 kHz to the driver's rate without losing the high tones (frog_resample.h) */
static void audio_tone(void)
{
	if (host.audio_rate == 32000u && !snd_safe)
		frog_rs_set_tone(&host.resampler, frog_tone32);
}

static void audio_stream_setup(unsigned rate)
{
	host.audio_sink_rate = rate;
	host.audio_resample_rate = rate;
	host.audio_target = frog_snd_ms(rate, FROG_RC_TARGET_MS);
	host.audio_sustain = frog_snd_ms(rate, FROG_RC_SUSTAIN_MS);
	(void)frog_rs_init(&host.resampler, host.audio_rate, rate);
	/* round 5: the DC blocker (not with L+R); the bench times the same */
	frog_rs_set_dc(&host.resampler, !snd_safe);
	audio_tone();
	frog_ratectl_init(&ratectl, rate, AUDIO_FEEDBACK_INTERVAL, host.fps);
	host.audio_delay = 0;
	snd_skip = 0;
	snd_prev_delay = -1;
	snd_low_held = 0;
	snd_repair_pending = 0;
	snd_stats_reset();
}

/* The driver's state, once a second (and at a stop; force 2: every 100 ms,
 * while the queue does something unexplained, so a repair is seen before
 * the rate control has gone far): repairs re-seed the rate control; a
 * silent ("null") stream is only noted (the game goes on). */
static void snd_health_poll(uint64_t now_us, int force)
{
	if (snd_health_fd < 0 ||
	    (force != 1 && now_us - snd_health_us < (force == 2 ? 100000u : 1000000u)))
		return;
	snd_health_us = now_us;
	if (frog_snd_health_read(snd_health_fd, &snd_health) || !snd_health.valid)
		return;
	if (snd_health.reinit != snd_reinit_seen || snd_health.rungup != snd_rungup_seen) {
		if (snd_health.reinit > snd_reinit_seen || snd_health.rungup > snd_rungup_seen) {
			snd_repair_pending = 1;
			snd_stats.repairs++;
			frog_mark("audio driver repair reinit=%u rungup=%u rung=%d state=%s last=%s",
				  snd_health.reinit, snd_health.rungup, snd_health.rung,
				  snd_health.state, strstr(snd_health.line, "last=") ?
				  strstr(snd_health.line, "last=") + 5 : "-");
		}
		snd_reinit_seen = snd_health.reinit;
		snd_rungup_seen = snd_health.rungup;
	}
	/* the re-seed and catch-up once the repaired stream plays: while the
	 * driver is still arming, repairing or starting it, the queue does not drain and its delay
	 * says nothing about the game (QEMU stockclk=dead, [MODEL]) */
	if (snd_repair_pending && strcmp(snd_health.state, "starting") != 0 &&
	    strcmp(snd_health.state, "repair") != 0 && strcmp(snd_health.state, "armed") != 0) {
		snd_repair_pending = 0;
		frog_ratectl_reseed(&ratectl);
	}
	if ((strcmp(snd_health.state, "null") == 0) != snd_null_seen) {
		snd_null_seen = !snd_null_seen;
		frog_mark("audio driver %s", snd_null_seen ? "silent (null sink)" : "playing again");
	}
}

/* `text` as lines "<tag><n> v=1 ..." of whole words, n from `first`. */
static void snd_log_words(const char *tag, int first, const char *text)
{
	char line[FROG_LOG_LINE_MAX];
	size_t at = 0, len = strlen(text);
	int part = first;

	while (at < len && part < first + 9) {
		size_t room = FROG_LOG_LINE_MAX - 32, n = len - at;

		if (n > room) {
			n = room;
			while (n > 0 && text[at + n] != ' ' && text[at + n] != '\n')
				n--;
			if (!n)
				n = room;
		}
		snprintf(line, sizeof(line), "%s%d v=1 %.*s", tag, part, (int)n, text + at);
		for (char *c = line; *c; c++)
			if (*c == '\n')
				*c = ' ';
		(void)log_line(line);
		at += n;
		while (at < len && (text[at] == ' ' || text[at] == '\n'))
			at++;
		part++;
	}
}

static void snd_log_boot(void)
{
	char regs[1600], line[FROG_LOG_LINE_MAX];
	struct utsname u;
	size_t at = 0, len;
	int part = 1;

	if (!frog_log_boot_first())
		return;
	if (uname(&u))
		snprintf(u.release, sizeof(u.release), "-");
	if (frog_snd_param_read("boot_regs", regs, sizeof(regs)) <= 0)
		snprintf(regs, sizeof(regs), "none");
	len = strlen(regs);
	/* the snapshot in B1, B2, ... lines of whole words */
	while (at < len && part < 10) {
		size_t room = FROG_LOG_LINE_MAX - 64, n = len - at;

		if (n > room) {
			n = room;
			while (n > 0 && regs[at + n] != ' ')
				n--;
			if (!n)
				n = room;
		}
		snprintf(line, sizeof(line), "B%d v=1 kernel=%s %.*s", part, u.release, (int)n,
			 regs + at);
		(void)frog_log_append(line);
		at += n;
		while (at < len && regs[at] == ' ')
			at++;
		part++;
	}
	/* round 5: the pins the driver read at probe (P1: GPIO ports and the
	 * T15 read; P2...: the pinmux words) */
	if (frog_snd_param_read("probe_pins", regs, sizeof(regs)) > 0)
		snd_log_words("P", 1, regs);
}

static unsigned uptime_s(void)
{
	struct timespec t;

	return clock_gettime(CLOCK_BOOTTIME, &t) ? 0u : (unsigned)t.tv_sec;
}

/* G line: at every game start (docs/design.md §6.5 "Health log"). */
static void snd_log_game(void)
{
	char line[FROG_LOG_LINE_MAX];

	snd_log_boot();
	snprintf(line, sizeof(line),
		 "G v=1 up=%u core=%s rom=%08x cfg=%s snd=%s lvl=%d rate=%u core_hz=%u floor=%d "
		 "dac0_dirty=%d sel=%d pcm=%s",
		 uptime_s(), FROG_CORE_ID, (unsigned)snd_stats.rom_crc, snd_choice.src,
		 frog_snd_key(snd_cfg), snd_level, host.audio_sink_rate, host.audio_rate, snd_floor,
		 snd_health.valid ? snd_health.dac0_dirty : -1, snd_sel_rc,
		 host.pcm.fd >= 0 ? "ok" : host.pcm.stage ? host.pcm.stage : "-");
	(void)frog_log_append(line);
}

/* N line: the core did not take the game and said why (docs/design.md §6.5
 * "Health log").  Not inlined: main()'s stack frame. */
static __attribute__((noinline)) void log_refused(uint32_t rom_crc)
{
	char line[FROG_LOG_LINE_MAX];

	if (!core_said[0] || bench_mode)
		return;
	snprintf(line, sizeof(line), "N v=1 up=%u core=%s rom=%08x says=\"%s\"",
		 uptime_s(), FROG_CORE_ID, (unsigned)rom_crc, core_said);
	(void)frog_log_append(line);
}

/* S and H lines: at every pause entry and at quit (the stream is stopped;
 * a FAT write costs no game frame).  Cumulative for the game. */
static void snd_log_stop(const char *ev)
{
	char line[FROG_LOG_LINE_MAX];
	uint64_t now = monotonic_us();
	int rlo, rhi;

	if (bench_mode || !host.audio_sink_rate)
		return;
	snd_health_poll(now, 1);
	rlo = (int)((long long)snd_stats.rate_lo * 1000 / host.audio_sink_rate) - 1000;
	rhi = (int)((long long)snd_stats.rate_hi * 1000 / host.audio_sink_rate) - 1000;
	snprintf(line, sizeof(line),
		 "S v=1 ev=%s seq=%u up=%u core=%s rom=%08x snd=%s lvl=%d rung=%d floor=%d "
		 "state=%s rate=%u dur=%llu xrun=%u rc=%d..%d dly=%ld..%ld sust=%u drop=%u "
		 "repairs=%u caught=%u frames=%llu glitch=%u dry=%u low=%u gap_ms=%lu gap_max=%u "
		 "gaps50=%u gap_why=%s refill=%u lim=%lu limdb=%d.%d peak=%d",
		 ev, ++snd_stats.seq, uptime_s(), FROG_CORE_ID, (unsigned)snd_stats.rom_crc,
		 frog_snd_key(snd_cfg), snd_level, snd_health.valid ? snd_health.rung : -1,
		 snd_health.valid ? snd_health.floor : -1,
		 snd_health.valid ? snd_health.state : "-", host.audio_sink_rate,
		 (unsigned long long)((now - snd_stats.t0_us) / 1000000u), audio_metrics.xruns,
		 rlo, rhi, snd_stats.dly_lo == LONG_MAX ? -1L :
		 snd_stats.dly_lo * 1000 / (long)host.audio_sink_rate,
		 snd_stats.dly_hi * 1000 / (long)host.audio_sink_rate,
		 audio_metrics.sustain_events, audio_metrics.dropped, snd_stats.repairs,
		 snd_stats.caught_up, (unsigned long long)frame_no, audio_metrics.glitches,
		 snd_gap.dry, snd_gap.low,
		 (unsigned long)((uint64_t)snd_gap.zero_frames * 1000u / host.audio_sink_rate),
		 (unsigned)(snd_gap.max_us / 1000u), snd_gap.over50, snd_gap.why ? snd_gap.why : "-",
		 snd_gap.refills, snd_lim.frames, frog_lim_db10(snd_lim.gmin) / 10,
		 frog_lim_db10(snd_lim.gmin) % 10, (int)snd_lim.peak);
	/* the game's automatic battery saves (saves.h): written by the child /
	 * of them created / in the game loop / failed, the longest and its
	 * kind, the longest frame during one; then the pause menu's part of
	 * the driver's counters in the H lines, to be taken off for the
	 * game's: starts (and stops), ticks, tu_ms, tu_n (and tu_fade).
	 * Then the last field, as ever. */
	{
		const struct frog_sram_stats *sv = frog_sram_stats();
		size_t n = strlen(line);

		if (sv->how) {
			snprintf(line + n, sizeof(line) - n,
				 " sv=%u/%u/%u/%u sv_ms=%u@%c sv_gap=%u", sv->async,
				 sv->created, sv->held, sv->failed, sv->max_ms, sv->how,
				 sv->gap_ms);
			n = strlen(line);
		}
		if (snd_stats.mt_starts) {
			snprintf(line + n, sizeof(line) - n, " mt=%u/%u/%u/%u", snd_stats.mt_starts,
				 snd_stats.mt_ticks, snd_stats.mt_tu_ms, snd_stats.mt_tu_n);
			n = strlen(line);
		}
		snprintf(line + n, sizeof(line) - n, " safe=%d", snd_safe);
	}
	(void)log_line(line);
	if (snd_health.valid) {
		/* the driver's line (up to 1023 bytes) in parts of at most 400
		 * at a space: H, H2, H3 */
		const char *h = snd_health.line;
		int part;

		for (part = 1; *h && part <= 3; part++) {
			size_t n = strlen(h), cut = n;

			if (n > 400) {
				cut = 400;
				while (cut > 0 && h[cut] != ' ')
					cut--;
				if (!cut)
					cut = 400;
			}
			if (part == 1)
				snprintf(line, sizeof(line), "H v=1 seq=%u %.*s", snd_stats.seq,
					 (int)cut, h);
			else
				snprintf(line, sizeof(line), "H%d v=1 seq=%u %.*s", part, snd_stats.seq,
					 (int)cut, h);
			(void)log_line(line);
			h += cut;
			while (*h == ' ')
				h++;
		}
	}
	/* round 5: P3, once per boot, the registers at the first verified
	 * start (the driver keeps them) */
	{
		static int p3_done;
		char regs[600];

		if (!p3_done && frog_snd_param_read("play_regs", regs, sizeof(regs)) > 0 &&
		    strncmp(regs, "none", 4) != 0) {
			int fd = open(FROG_TMP_DIR "/frog2000-snd-p3", O_WRONLY | O_CREAT | O_EXCL |
				      O_CLOEXEC, 0644);

			p3_done = 1;
			if (fd >= 0) {
				close(fd);
				snd_log_words("P", 3, regs);
			}
		}
	}
}

static int open_audio(void)
{
	unsigned rate;
	int rc;

#ifdef FROG_HOST
	frog_snd_set_io(&snd_host_io);
#endif
	/* round 5: no sound settings; the driver plays its one set-up
	 * (Speaker B, level 3) and says which in `health` */
	snd_choice.src = "fixed";
	snd_cfg = FROG_SND_SPEAKERB;
	snd_level = FROG_SND_LEVEL_DEFAULT;
	snd_sel_rc = 0;
	{
		char v[16];

		snd_safe = frog_snd_param_read("safe", v, sizeof(v)) > 0 && v[0] == '1';
	}
	if (snd_health_fd < 0)
		snd_health_fd = frog_snd_health_open();
	if (snd_health_fd >= 0 && frog_snd_health_read(snd_health_fd, &snd_health) == 0 &&
	    snd_health.valid) {
		int c = frog_snd_from_key(snd_health.cfg);

		snd_floor = snd_health.floor;
		if (c >= 0)
			snd_cfg = c;
		if (snd_health.level > 0)
			snd_level = snd_health.level;
	}
	rate = frog_snd_rate(snd_cfg, snd_floor, host.audio_rate);
	rc = frog_pcm_open(&host.pcm, rate);
	if (rc < 0 && rate != AUDIO_OUTPUT_RATE) {
		/* never seen; the rounds 2-3 sink as the last resort */
		frog_mark("audio open rate=%u failed stage=%s errno=%d", rate, host.pcm.stage,
			  host.pcm.err);
		rate = AUDIO_OUTPUT_RATE;
		rc = frog_pcm_open(&host.pcm, rate);
	}
	if (rc < 0) {
		char details[160];

		snprintf(details, sizeof(details), "ALSA mono open failed stage=%s errno=%d rate=%u\n",
			 host.pcm.stage, host.pcm.err, rate);
		log_kmsg(details);
		frog_mark("audio open failed stage=%s errno=%d", host.pcm.stage, host.pcm.err);
		if (!bench_mode)
			snd_log_game(); /* health log G line (docs/design.md §6.5) */
		return -1;
	}
	audio_stream_setup(rate);
	if (!bench_mode) {
		/* the health log's B/G lines (append + fsync on FAT) before
		 * START: no SD write while the stream plays (docs/design.md §6.5) */
		snd_log_game();
		/* round 5: prepared only; START after the first present
		 * once the screen enter has run (audio_refill_sustain), so a
		 * blocking screen operation before it costs no audio */
		rc = 0;
		snd_start_pending = 1;
		snd_start_waited = 0;
		snd_start_failed = 0;
	}
	{
		char details[160];

		snprintf(details, sizeof(details),
			 "ALSA mono stream ready sound=%s level=%d rate=%u core_rate=%u start=%d (lazy)\n",
			 frog_snd_key(snd_cfg), snd_level, rate, host.audio_rate, rc);
		log_kmsg(details);
	}
	frog_mark("audio open sound=%s level=%d cfg=%s rate=%u floor=%d sel=%d start=%d health=%d "
		  "safe=%d", frog_snd_key(snd_cfg), snd_level, snd_choice.src, rate, snd_floor,
		  snd_sel_rc, rc, snd_health_fd >= 0, snd_safe);
	return 0;
}

static void audio_flush(void)
{
	const unsigned capacity = sizeof(host.audio_buffer) /
		sizeof(host.audio_buffer[0]);

	if (host.pcm.fd < 0)
		return;
	while (host.audio_count) {
		unsigned contiguous = capacity - host.audio_head;
		long frames;

		if (contiguous > host.audio_count)
			contiguous = host.audio_count;
		if (contiguous > AUDIO_WRITE_CHUNK)
			contiguous = AUDIO_WRITE_CHUNK;
		frames = frog_pcm_write(&host.pcm, host.audio_buffer + host.audio_head, contiguous);
		if (frames < 0) {
			if (frames == -EPIPE) {
				/* should never happen (stop threshold at the
				 * boundary); restart primed, keep the trim */
				audio_metrics.xruns++;
				(void)frog_pcm_restart(&host.pcm, host.audio_target);
				frog_ratectl_reset(&ratectl, 1);
			} else if (frames == -EAGAIN) {
				audio_metrics.eagain++;
			}
			return;
		}
		if (!frames)
			return;
		audio_metrics.submitted += (unsigned)frames;
		host.audio_head = (host.audio_head + (unsigned)frames) % capacity;
		host.audio_count -= (unsigned)frames;
	}
}

static void audio_queue(const int16_t *samples, unsigned count,
	unsigned generated)
{
	const unsigned capacity = sizeof(host.audio_buffer) /
		sizeof(host.audio_buffer[0]);
	unsigned tail;
	unsigned first;

	if (!count)
		return;
	if (generated)
		audio_metrics.generated += count;
	else
		audio_metrics.sustained += count;
	if (generated)
		audio_sustain_factor = 256u;
#if SF2000_AUDIO_WAVEFORM_METRICS
	{
		unsigned i;

		for (i = 0; i < count; ++i) {
			int sample = samples[i];
			unsigned magnitude = sample < 0 ?
				(unsigned)-sample : (unsigned)sample;

			if (magnitude > audio_metrics.peak)
				audio_metrics.peak = magnitude;
			if (generated) {
				int delta = sample - audio_last_sample;

				if (magnitude >= 32000u)
					audio_metrics.nearclip++;
				if (delta < 0)
					delta = -delta;
				if ((unsigned)delta > 24000u)
					audio_metrics.clicks++;
				audio_last_sample = sample;
			}
		}
	}
#endif
	if (count > capacity - host.audio_count)
		audio_flush();
	while (count > capacity - host.audio_count) {
		unsigned discard = AUDIO_DROP_SAMPLES;

		if (discard > host.audio_count)
			discard = host.audio_count;
		if (!discard)
			break;
		host.audio_head = (host.audio_head + discard) % capacity;
		host.audio_count -= discard;
		audio_metrics.dropped += discard;
	}
	if (count > capacity - host.audio_count) {
		unsigned skip = count - (capacity - host.audio_count);

		samples += skip;
		count -= skip;
		audio_metrics.dropped += skip;
	}
	if (count) {
#if SF2000_AUDIO_WAVEFORM_METRICS
		int enq_prev = audio_last_output;
		int gen_prev = audio_last_sample;
		unsigned i;

		for (i = 0; i < count; ++i) {
			int sample = samples[i];
			int d_enq = sample - enq_prev;
			unsigned magnitude = sample < 0 ?
				(unsigned)-sample : (unsigned)sample;

			if (d_enq < 0)
				d_enq = -d_enq;
			audio_metrics.enq_hf += (unsigned)d_enq;
			audio_metrics.enq_l1 += magnitude;
			if ((unsigned)d_enq > 24000u)
				audio_metrics.enq_clicks++;
			if (generated) {
				int d_gen = sample - gen_prev;

				if (d_gen < 0)
					d_gen = -d_gen;
				audio_metrics.gen_hf += (unsigned)d_gen;
				audio_metrics.gen_l1 += magnitude;
				gen_prev = sample;
			}
			enq_prev = sample;
		}
#endif
		audio_last_output = samples[count - 1];
	}
	tail = (host.audio_head + host.audio_count) % capacity;
	first = capacity - tail;
	if (first > count)
		first = count;
	memcpy(host.audio_buffer + tail, samples, first * sizeof(*samples));
	if (first < count)
		memcpy(host.audio_buffer, samples + first,
			(count - first) * sizeof(*samples));
	host.audio_count += count;
}

static void audio_enqueue(const int16_t *samples, unsigned count)
{
	audio_queue(samples, count, 1);
}

/*
 * Ramp the first `ramp` samples starting at `at` from the level of the
 * previous output (the raw sample before `at`, or the last enqueued
 * sample when `at` is the start of the buffer) toward the real samples,
 * so a hard repeat or resume boundary becomes a ~1.5 ms linear crossfade
 * instead of a click.  `limit` bounds the usable length of `samples`.
 * Integer-only math: no FPU on this part.
 */
static void audio_declick_into(int16_t *samples, unsigned at,
	unsigned ramp, unsigned limit)
{
	unsigned end = at + ramp;
	int from = at ? samples[at - 1] : audio_last_output;
	unsigned i;

	if (end > limit)
		end = limit;
	if (end <= at)
		return;
	for (i = at; i < end; ++i) {
		int target = samples[i];
		int delta = target - from;

		samples[i] = (int16_t)(from +
			(int32_t)delta * (int32_t)(i - at + 1) / (int32_t)ramp);
	}
	audio_last_output = samples[end - 1];
}

/* Round 5: no tail loop.  What is left of the old sustain state: the
 * last output (the declick's start) and the ramp-in flag. */
static void audio_tail_reset(void)
{
	audio_last_output = 0;
	audio_sustaining = 0;
	audio_zero_run = 0;
}

/* The ring of buffered (not yet written) samples, by position. */
static int16_t *audio_at(unsigned i)
{
	const unsigned capacity = sizeof(host.audio_buffer) / sizeof(host.audio_buffer[0]);

	return &host.audio_buffer[(host.audio_head + i) % capacity];
}

/* Zeros straight to the driver, behind what has been written (a gap). */
static void audio_write_zeros(unsigned n)
{
	static const int16_t zeros[512];

	audio_metrics.sustained += n;
	snd_gap.zero_frames += n;
	while (n) {
		long w = frog_pcm_write(&host.pcm, zeros, n > 512u ? 512u : n);

		if (w <= 0)
			break;
		n -= (unsigned)w;
	}
	audio_last_output = 0;
}

/* Round 5 (docs/design.md §6.5 "The player queue"): one write per frame, after
 * the present; the queue held at its target by the rate control; below
 * the low mark one gap with faded edges instead of a loop of the tail. */
/* not inlined: main()'s stack frame, see clear_core_open_caches() */
static __attribute__((noinline)) void audio_refill_sustain(void)
{
	long delay, prev_delay, q;
	uint64_t now_us, prev_us;
	unsigned rate, n = host.audio_count, i;
	int excess;

	if (host.pcm.fd < 0)
		return;
	if (snd_start_pending) {
		/* no stream runs yet: no refill gap to measure (the pause, the
		 * screen enter) */
		snd_gap.last_us = 0;
		if (flip_state == 0 && snd_start_waited < SND_START_WAIT_FRAMES) {
			snd_start_waited++;
			return;
		}
	}
	now_us = monotonic_us();
	if (snd_gap.last_us) {
		uint64_t dt = now_us - snd_gap.last_us;

		if (dt > 50000u)
			snd_gap.over50++;
		if (dt > snd_gap.max_us) {
			snd_gap.max_us = dt;
			snd_gap.why = frog_sram_saving() ? "sram" :
				pic_sending ? "pic" : "-";
		}
	}
	snd_gap.last_us = now_us;
	if (snd_start_pending) {
		/* the lazy START: the queue primed to the target behind this
		 * frame's audio, after its present and after the game's screen
		 * enter (no screen operation in between can stall a running
		 * stream) */
		unsigned prime = host.audio_target > n ? host.audio_target - n : 0;
		int rc = frog_pcm_start(&host.pcm, prime);

		snd_start_pending = 0;
		snd_start_failed = rc < 0;
		snd_retry_us = now_us;
		if (snd_health_fd >= 0 && frog_snd_health_read(snd_health_fd, &snd_health) == 0) {
			snd_reinit_seen = snd_health.reinit;
			snd_rungup_seen = snd_health.rungup;
		}
		if (rc < 0) {
			frog_mark("audio start rc=%d", rc);
			host.audio_head = 0;
			host.audio_count = 0;
			return;
		}
		frog_mark("audio start waited=%u flip=%d queued=%u", snd_start_waited, flip_state, n);
		audio_flush();
		return;
	}
	if (snd_start_failed) {
		/* the stream did not start (open or resume): fail towards
		 * playing, prepare, prime and start it again once a second */
		int rc;

		if (now_us - snd_retry_us < 1000000u)
			return;
		snd_retry_us = now_us;
		host.audio_head = 0;
		host.audio_count = 0;
		rc = frog_pcm_restart(&host.pcm, host.audio_target);
		if (rc < 0)
			return;
		snd_start_failed = 0;
		frog_ratectl_reset(&ratectl, 1);
		audio_sustaining = 1;
		frog_mark("audio start retried: playing");
		return;
	}
	delay = frog_pcm_delay(&host.pcm);
	if (delay == -EPIPE) {
		audio_metrics.xruns++;
		if (frog_pcm_restart(&host.pcm, host.audio_target) < 0)
			return;
		frog_ratectl_reset(&ratectl, 1);
		delay = (long)host.audio_target;
	} else if (delay < 0) {
		return;
	}
	/* the queue once this frame is written */
	q = delay + (long)n;
	host.audio_delay = q;
	prev_delay = snd_prev_delay;
	snd_prev_delay = q;
	prev_us = snd_prev_us;
	snd_prev_us = now_us;
	/* fast while a repair waits for its stream, while the queue is more
	 * than twice the dead band off its target, or within 2 s of a low
	 * event or of the queue leaving the refill band */
	snd_health_poll(now_us, snd_repair_pending || ratectl.quiet < ratectl.settle_n / 2 ||
			labs(q - (long)ratectl.target) > 2L * ratectl.band ? 2 : 0);
	/* after a driver repair, first the catch-up (the controller holds its
	 * rate while the excess drains), then the rate update */
	excess = frog_ratectl_excess(&ratectl, q);
	if (excess > 0) {
		snd_skip = (unsigned)excess; /* this delay already counts what was left out */
		snd_stats.caught_up++;
	}
	rate = frog_ratectl_update(&ratectl, q);
	if (rate && rate != host.audio_resample_rate && frog_rs_set_out(&host.resampler, rate) == 0)
		host.audio_resample_rate = rate;
	if (host.audio_resample_rate < snd_stats.rate_lo)
		snd_stats.rate_lo = host.audio_resample_rate;
	if (host.audio_resample_rate > snd_stats.rate_hi)
		snd_stats.rate_hi = host.audio_resample_rate;
	if (q < snd_stats.dly_lo)
		snd_stats.dly_lo = q;
	if (q > snd_stats.dly_hi)
		snd_stats.dly_hi = q;
#ifdef FROG_HOST
	{
		/* $FROG_HOST_RATE_TRACE=1: one line per update (ratectl.py). */
		static int trace = -1;
		static unsigned long updates;

		if (trace < 0)
			trace = getenv("FROG_HOST_RATE_TRACE") != NULL;
		if (trace && ratectl.count == 0)
			fprintf(stderr, "ratectl n=%lu delay=%ld avg=%d trim=%d rate=%u nominal=%d "
				"wide=%d slow=%d skip=%u\n", ++updates, q, ratectl.avg_q4 / 16,
				ratectl.trim_q8 / 256, host.audio_resample_rate, ratectl.nominal,
				ratectl.wide, ratectl.slow, snd_skip);
	}
#endif
	if ((unsigned long)q >= host.audio_sustain) {
		snd_low_held = 0;
		audio_flush();
		/* the game's own output exact zero for 1 s: the lead back to
		 * the target with zeros (inaudible), so a silence always ends
		 * with a full lead (the driver's amplifier gate) */
		if (audio_zero_run >= host.audio_sink_rate &&
		    q + (long)ratectl.band < (long)host.audio_target) {
			audio_write_zeros(host.audio_target - (unsigned)q);
			snd_gap.refills++;
		}
		return;
	}
	/* A reading that fell further than the stream could have played since
	 * the last one is a pointer glitch (seen while the driver rebuilds a
	 * stuck stream, QEMU frozen-at-ms): it must be confirmed by the next
	 * frame before a gap (which would add up to 176 ms of queue on top of
	 * the real one) and the recovery regime. */
	if (!snd_low_held && prev_delay >= 0) {
		uint64_t dt = now_us - prev_us;
		long can = (long)((uint64_t)host.audio_sink_rate * (dt > 200000u ? 200000u : dt) /
				  1000000u);

		if (prev_delay - q > can + can / 4 + (long)(host.audio_sink_rate / 100)) {
			snd_low_held = 1;
			audio_metrics.glitches++;
			audio_flush();
			return;
		}
	}
	snd_low_held = 0;
	/* below the low mark: has the driver cut (zeros queued behind the
	 * game's audio, its fade shaped the edge)?  Its health line says. */
	{
		long zq = 0;

		if (snd_health_fd >= 0 && frog_snd_health_read(snd_health_fd, &snd_health) == 0 &&
		    snd_health.valid)
			zq = frog_snd_kvl(snd_health.line, "zq", 0);
		if (zq < 0)
			zq = 0;
		if (zq > 0) {
			/* dry: zeros up to the target behind the driver's,
			 * then this frame ramped in from 0 */
			long z = (long)host.audio_target - zq - q;
			unsigned r = n < AUDIO_DECLICK_SAMPLES ? n : AUDIO_DECLICK_SAMPLES;

			snd_gap.dry++;
			audio_metrics.sustain_events++; /* the S line's sust= */
			if (z > 0)
				audio_write_zeros((unsigned)z);
			for (i = 0; i < r; i++)
				*audio_at(i) = (int16_t)((int32_t)*audio_at(i) * (int32_t)(i + 1) /
							 (int32_t)AUDIO_DECLICK_SAMPLES);
			audio_flush();
		} else {
			/* low: this frame faded out at its end, then zeros to
			 * the target; the next frame ramps in */
			unsigned r = n < AUDIO_DECLICK_SAMPLES ? n : AUDIO_DECLICK_SAMPLES;

			snd_gap.low++;
			audio_metrics.sustain_events++; /* the S line's sust= */
			for (i = 0; i < r; i++)
				*audio_at(n - 1u - i) = (int16_t)((int32_t)*audio_at(n - 1u - i) *
								  (int32_t)i / (int32_t)AUDIO_DECLICK_SAMPLES);
			audio_flush();
			if ((long)host.audio_target > q)
				audio_write_zeros(host.audio_target - (unsigned)q);
			audio_sustaining = 1;
		}
	}
	/* slower than the normal regime follows: the recovery regime */
	frog_ratectl_starved(&ratectl);
}

static size_t audio_batch(const int16_t *samples, size_t frames)
{
	int16_t converted[AUDIO_CONVERT_CAPACITY];
	size_t offset = 0;

	if (host.pcm.fd < 0 || !host.audio_rate)
		return frames;
	while (offset < frames) {
		size_t input_frames = frames - offset;
		size_t produced, used = 0, k;
		int16_t *out = converted;

		if (input_frames > AUDIO_CONVERT_SAMPLES)
			input_frames = AUDIO_CONVERT_SAMPLES;
		produced = frog_rs_stereo(&host.resampler, samples + offset * 2, input_frames,
			converted, AUDIO_CONVERT_CAPACITY, &used);
		offset += used;
		if (!used)
			break;
		if (snd_skip && produced) {
			/* catch-up after a driver repair: leave game audio out */
			k = produced < snd_skip ? produced : snd_skip;

			snd_skip -= (unsigned)k;
			audio_metrics.dropped += (unsigned)k;
			out += k;
			produced -= k;
			if (!produced)
				continue;
			audio_sustaining = 1; /* ramp in after the cut */
		}
		if (!produced)
			continue;
		/* the peak limiter (round 5; off with L+R) */
		if (!snd_safe)
			frog_lim_run(&snd_lim, out, produced);
		if (audio_sustaining) {
			audio_declick_into(out, 0, AUDIO_DECLICK_SAMPLES, (unsigned)produced);
			audio_sustaining = 0;
		}
		/* the length of the run of exact zeros the game sends */
		for (k = produced; k > 0 && out[k - 1] == 0; k--)
			;
		audio_zero_run = k ? (unsigned)(produced - k) : audio_zero_run + (unsigned)produced;
		audio_enqueue(out, (unsigned)produced);
	}
	/* written once per frame, after the present (audio_refill_sustain) */
	return frames;
}

static void audio_sample(int16_t left, int16_t right)
{
	int16_t pair[2] = { left, right };
	(void)audio_batch(pair, 1);
}

/* docs/design.md §6.10: the frogbench audio oracle over every sample the core
 * produces, then the normal (resample-only) path, timed for player_split. */
/* docs/design.md §6.10: bench mode resamples exactly as audio_batch() does but
 * never writes to ALSA (no feedback, queue or flush). */
static void bench_resample(const int16_t *samples, size_t frames)
{
	int16_t converted[AUDIO_CONVERT_CAPACITY];
	size_t offset = 0, n;

	if (host.pcm.fd < 0 || !host.audio_rate)
		return;
	while (offset < frames) {
		size_t input_frames = frames - offset, used = 0;

		if (input_frames > AUDIO_CONVERT_SAMPLES)
			input_frames = AUDIO_CONVERT_SAMPLES;
		n = frog_rs_stereo(&host.resampler, samples + offset * 2, input_frames,
			converted, AUDIO_CONVERT_CAPACITY, &used);
		offset += used;
		if (!used)
			break;
		/* the limiter's cost, as in audio_batch (round 5) */
		frog_lim_run(&snd_lim, converted, n);
	}
}

static size_t bench_audio_batch(const int16_t *samples, size_t frames)
{
	uint64_t t0 = monotonic_us(), t1;

	bench_audio_frames += frames;
	bench_audio_hash = frog_hash_v2(bench_audio_hash, samples, frames * 4u);
	t1 = monotonic_us();
	bench_cb_us += (double)(t1 - t0);
	bench_resample(samples, frames);
	audio_us_total += monotonic_us() - t1;
	return frames;
}

static void bench_audio_sample(int16_t left, int16_t right)
{
	int16_t pair[2] = { left, right };
	(void)bench_audio_batch(pair, 1);
}

#ifdef FROG_HOST
/* Per-frame audio hash for the FROG_HOST frame log. */
static size_t host_audio_batch(const int16_t *samples, size_t frames)
{
	host_hash_audio(samples, frames);
	return bench_mode ? bench_audio_batch(samples, frames) :
		audio_batch(samples, frames);
}

static void host_audio_sample(int16_t left, int16_t right)
{
	int16_t pair[2] = { left, right };

	host_hash_audio(pair, 1);
	if (bench_mode)
		bench_audio_sample(left, right);
	else
		audio_sample(left, right);
}
#endif

static void pause_audio(unsigned resume)
{
	host.audio_head = 0;
	host.audio_count = 0;
	audio_tail_reset();
	if (host.pcm.fd < 0)
		return;
	(void)frog_pcm_drop(&host.pcm);
	{
		/* the DC blocker stays on; with a table of weights its wave also goes on where it was
		 * (straight lines begin at zero again) */
		struct frog_rs keep = host.resampler;

		(void)frog_rs_init(&host.resampler, host.audio_rate, host.audio_resample_rate);
		host.resampler.dc = keep.dc;
		host.resampler.dc_x1 = keep.dc_x1;
		host.resampler.dc_acc = keep.dc_acc;
		audio_tone();
	}
	host.audio_delay = 0;
	snd_skip = 0;
	snd_prev_delay = -1;
	snd_low_held = 0;
	snd_repair_pending = 0;
	/* Keep the trim: the game's speed has not changed. */
	frog_ratectl_reset(&ratectl, 1);
	if (resume) {
		/* prepare; primed to the target and started after the next
		 * present, as at the game's start (round 5) */
		int rc = frog_pcm_prepare(&host.pcm);

		if (rc < 0)
			frog_mark("audio resume rc=%d", rc);
		snd_start_failed = rc < 0;
		snd_start_pending = rc >= 0;
		snd_start_waited = 0;
		snd_retry_us = monotonic_us();
		/* The stream restarts from silence: ramp the first converted
		 * block in from 0 (audio_batch's declick), no step. */
		audio_sustaining = 1;
	}
}

static uint64_t monotonic_us(void)
{
	struct timespec now;

	(void)clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000u +
		(uint64_t)now.tv_nsec / 1000u;
}

static int finish_game_present(void)
{
	unsigned pending = host.ge_pending;
	char details[96];

	if (!host.ge || !host.ge_pending)
		return 0;
	if (ge_sync("pause") < 0) {
		log_kmsg("pause GE fence failed\n");
		return -1;
	}
	snprintf(details, sizeof(details),
		"pause GE fence complete pending=%u\n", pending);
	log_kmsg(details);
	return 0;
}

static int ge_present_pause_frame(void)
{
	hcge_state *state;
	HCGERectangle source = { 0, 0, (int)host.fb_width,
		(int)host.fb_height };
	uint16_t *source_buffer;
	size_t bytes = (size_t)host.fb_width * host.fb_height *
		sizeof(*pause_pixels);

	if (!host.ge || pause_ge_disabled || !host.ge_buffers ||
		host.fb_width > PAUSE_WIDTH || host.fb_height > PAUSE_HEIGHT ||
		bytes > host.ge_source_bytes)
		return -1;
	if (ge_down || (host.ge_pending && ge_sync("menu") < 0))
		return -1;
	source_buffer = host.ge_source[host.ge_next];
	memcpy(source_buffer, pause_pixels, bytes);
	if (hcge_linux_cache_clean(host.ge, source_buffer, (unsigned)bytes) < 0)
		return -1;
	state = &host.ge->state;
	memset(state, 0, sizeof(*state));
	state->render_options = HCGE_DSRO_NONE;
	state->drawingflags = HCGE_DSDRAW_NOFX;
	state->blittingflags = HCGE_DSBLIT_NOFX;
	state->destination.config.format = HCGE_DSPF_RGB16;
	state->destination.config.size.w = (int)host.fb_width;
	state->destination.config.size.h = (int)host.fb_height;
	state->source.config.format = HCGE_DSPF_RGB16;
	state->source.config.size.w = (int)host.fb_width;
	state->source.config.size.h = (int)host.fb_height;
	state->dst.phys = host.fb_phys;
	state->dst.pitch = host.fb_stride * sizeof(*pause_pixels);
	state->src.phys = host.ge_source_phys[host.ge_next];
	state->src.pitch = host.fb_width * sizeof(*pause_pixels);
	state->accel = HCGE_DFXL_BLIT;
	hcge_set_state(host.ge, state, state->accel);
	if (!hcge_blit(host.ge, &source, 0, 0) || ge_sync("menu") < 0)
		return -1;
	host.ge_next = (host.ge_next + 1u) % host.ge_buffers;
	host.ge_pending = 0;
	return 0;
}

static int write_pause_frame(void)
{
	size_t row_bytes = (size_t)host.fb_width * sizeof(*pause_pixels);
	size_t fb_row_bytes = (size_t)host.fb_stride * sizeof(*pause_pixels);
	unsigned y;

	pause_ge_presented = 0;
	if (ge_present_pause_frame() == 0) {
		pause_ge_presented = 1;
		return 0;
	}
	/* The engine can wedge like the live present path; reset and retry the
	 * single pause frame once before disabling GE for the pause screen. */
	if (host.ge && !pause_ge_disabled && hcge_reset(host.ge) == 0 &&
			ge_present_pause_frame() == 0) {
		pause_ge_presented = 1;
		return 0;
	}
	if (host.ge && !pause_ge_disabled) {
		pause_ge_disabled = 1;
		log_kmsg("pause GE present failed; using CPU framebuffer write\n");
	}

	if (host.fb_width > PAUSE_WIDTH || host.fb_height > PAUSE_HEIGHT ||
			host.fb_stride < host.fb_width)
		return -1;
	/* The framebuffer's smem_len includes the whole reserved DMA arena, not
	 * just the visible image. Never use it as the pause image length. */
	if (host.fb_stride == PAUSE_WIDTH) {
		ssize_t written = pwrite(host.fb_fd, pause_pixels,
			(size_t)host.fb_height * fb_row_bytes, 0);

		return written == (ssize_t)((size_t)host.fb_height * fb_row_bytes) ?
			0 : -1;
	}
	for (y = 0; y < host.fb_height; y++) {
		ssize_t written = pwrite(host.fb_fd,
			pause_pixels + y * PAUSE_WIDTH, row_bytes,
			(off_t)y * (off_t)fb_row_bytes);

		if (written != (ssize_t)row_bytes)
			return -1;
	}
	return 0;
}

/* ------------------------------------------------------------------ */
/* Frog2000 player: watchdog, battery, input, states, pause, bench      */

static void sleep_until_us(uint64_t deadline_us)
{
	struct timespec deadline;

	deadline.tv_sec = (time_t)(deadline_us / 1000000u);
	deadline.tv_nsec = (long)(deadline_us % 1000000u) * 1000L;
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &deadline,
			NULL) == EINTR)
		;
}

/* docs/design.md §6.2: alarm(5), re-armed every 60 frames and around saves and the
 * pause loop; core_load_timeout_signal exits with FROG_EXIT_HANG. */
static void hang_arm(void)
{
	core_watchdog_stage = 3;
	(void)alarm(HANG_TIMEOUT_SECONDS);
}

/* The badge image: the GE slab tail, or badge_cpu_pixels for the CPU
 * renderer. */
static uint16_t *badge_pixels(void)
{
	return host.ge_badge ? host.ge_badge : badge_cpu_pixels;
}

static int cutoff_now(void)
{
	return batt.valid && batt.level == FROG_BATT_CUTOFF;
}

/* docs/design.md §6.7: frog_batt_tick every frame, the badge, the markers.
 * Returns the FROG_SRAM_EDGE_* levels entered in this frame (§6.6: the
 * SRAM is flushed on entering LOW, CRITICAL and CUTOFF). */
static unsigned battery_frame(uint64_t now_us)
{
	static int cutoff_seen, low_seen;
	unsigned edges = 0;
	int changed;

	frog_batt_tick(&batt, now_us);
	if (batt.critical_edge)
		edges |= FROG_SRAM_EDGE_CRITICAL;
	batt.critical_edge = 0;
	if (batt.valid && batt.level >= FROG_BATT_LOW) {
		if (!low_seen)
			edges |= FROG_SRAM_EDGE_LOW;
		low_seen = 1;
	} else if (batt.valid) {
		low_seen = 0;
	}
	changed = frog_badge_update(&badge, &batt, now_us, badge_pixels());
	if ((changed & 1) && host.ge && host.ge_badge)
		(void)hcge_linux_cache_clean(host.ge, host.ge_badge,
			GE_BADGE_WIDTH * GE_BADGE_HEIGHT * sizeof(uint16_t));
	if (changed & 2)
		frog_mark("lowbatt on");
	if (changed & 4)
		frog_mark("lowbatt off");
	badge_visible = badge.visible;
	badge_src_x = (unsigned)badge.src_x;
	badge_src_w = (unsigned)badge.src_w;
	if (cutoff_now() && !cutoff_seen) {
		/* §6.6: let an in-flight SRAM write finish before the lock-out;
		 * frog_sram_frame then writes a dirty SRAM one last time, in
		 * place. */
		cutoff_seen = 1;
		if (!pic_sending) /* else no battery save is on its way */
			(void)frog_sram_wait();
		frog_mark("batt cutoff");
		edges |= FROG_SRAM_EDGE_CUTOFF;
	} else if (!cutoff_now()) {
		cutoff_seen = 0;
	}
	return edges;
}

/* Bench mode (and --live) on a gameplay state (states.fbench; the twin of frogbench
 * --state=FILE [--pad=SPEC]): --bench-state=FILE is loaded right after the
 * ROM, before the warm-up, and then the pad is SPEC (frogbench.c's
 * parse_pad syntax and meaning) or no buttons at all. */
static const char *bench_state;
static struct { unsigned id, period, on, phase; } bench_script[12];
static unsigned bench_nscript;
static int bench_script_set;

static int bench_parse_pad(const char *spec)
{
	static const char *const names[12] = { "B", "Y", "SELECT", "START", "UP", "DOWN",
					       "LEFT", "RIGHT", "A", "X", "L", "R" };
	const char *p = spec;

	bench_script_set = 1;
	while (*p) {
		char name[8];
		size_t n = strcspn(p, ":,");
		unsigned v[3] = { 1, 1, 0 }, k = 0, id;

		if (n == 0 || n >= sizeof(name) || bench_nscript >= 12)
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
		bench_script[bench_nscript].id = id;
		bench_script[bench_nscript].period = v[0];
		bench_script[bench_nscript].on = v[1];
		bench_script[bench_nscript].phase = v[2];
		bench_nscript++;
	}
	return 0;
}

/* frogbench.c's deterministic input script, by frame number. */
static uint32_t bench_pad(uint64_t f)
{
	uint32_t mask = 0;

	if (bench_script_set) {
		unsigned i;

		for (i = 0; i < bench_nscript; i++)
			if (f >= bench_script[i].phase &&
			    (f - bench_script[i].phase) % bench_script[i].period <
					bench_script[i].on)
				mask |= 1u << bench_script[i].id;
		return mask;
	}
	if (bench_state)
		return 0; /* a state with no script: no buttons */
	if (f >= 120 && (f % 240) < 6)
		mask |= 1u << RETRO_DEVICE_ID_JOYPAD_START;
	if (f >= 150 && (f % 30) < 4)
		mask |= (1u << RETRO_DEVICE_ID_JOYPAD_A) |
			(1u << RETRO_DEVICE_ID_JOYPAD_B);
	if (f >= 300 && (f / 180) % 2 == 0)
		mask |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
	return mask;
}

/* --live=SECONDS[,PAUSE] (bench/Omni-Bench.fbench): normal play, started and
 * run as from the menu (Smooth, Follow, sound, pacing), with three
 * differences: the core's pad is live_pad(); the buttons are live_scan()'s
 * script, nothing or, once, PAUSE seconds into the game, Start+Select and 2 s
 * later B, so that the pause menu opens and closes by its own code; and after
 * SECONDS of play (the pause not counted) it quits by itself.  A state comes
 * from --bench-state, and the battery memory is written to RAM
 * (frog_sram_divert), so nothing of the user's changes. */
static unsigned live_pause_s;
static unsigned live_seq;               /* the script's next scan, 0: none */
static unsigned live_f0;
static uint64_t live_t0, live_pause_at, live_paused_us;

static __attribute__((noinline)) uint32_t live_pad(void)
{
	return bench_pad(bench_frame_no);
}

static uint32_t live_scan(void)
{
	const unsigned n = live_seq;

	if (!n)
		return 0;
	live_seq = n < 122u ? n + 1u : 0u;
	return n == 1u ? FROG_BTN_START | FROG_BTN_SELECT : n == 122u ? FROG_BTN_B : 0u;
}

static uint32_t pad_scan(void)
{
	const uint32_t held = frog_pad_scan();

	return live_s ? live_scan() : held;
}

static void audio_stop_now(void);

/* At the start of every frame; 1: the time is up, the report is written.
 * Not inlined, as pacer_place(). */
static __attribute__((noinline)) int live_step(uint64_t now)
{
	uint64_t us;
	unsigned i;

	if (!live_t0) {
		/* Not before the switch to the game's screen mode is over (0.85 s,
		 * in the frame that presents the second picture: when the first
		 * frame is late the next one is not drawn, and it comes later),
		 * nor for ever without a picture. */
		if (frame_no < 2u || (flip_state == 0 && frame_no < 600u))
			return 0;
		live_t0 = now;
		live_f0 = (unsigned)frame_no;
	}
	if (live_pause_at && !live_seq) { /* back from the pause */
		live_paused_us = now - live_pause_at;
		live_pause_at = 0;
		frame_end_us = now; /* the first frame after it counts */
	}
	us = now - live_t0 - live_paused_us;
	if (live_pause_s && us >= (uint64_t)live_pause_s * 1000000u) {
		live_pause_s = 0;
		live_pause_at = now;
		live_seq = 1;
	}
	if (tear_check)
		tear_step(us, us >= (uint64_t)live_s * 1000000u);
	if (us < (uint64_t)live_s * 1000000u)
		return 0;
	hang_arm();
	audio_stop_now();
	snd_log_stop("live");
	printf("live fps=%.3f play_ms=%u paused_ms=%u frames=%u expected=%u notdrawn=%u late=%u "
	       "xrun=%u dry=%u low=%u repairs=%u snd=%s gaps50=%u gaps=",
	       host.fps, (unsigned)(us / 1000u), (unsigned)(live_paused_us / 1000u),
	       (unsigned)frame_no - live_f0, (unsigned)((double)us * host.fps / 1e6), speed_skipped, speed_late,
	       audio_metrics.xruns, snd_gap.dry, snd_gap.low, snd_stats.repairs,
	       host.pcm.fd < 0 ? "none" : snd_start_failed ? "nostart" : snd_null_seen ? "silent" : "ok",
	       live_gaps.n);
	for (i = 0; i < 3u && live_gaps.us[i]; i++)
		printf("%s%u@%u", i ? "," : "", live_gaps.us[i], live_gaps.up[i]);
	printf("%s\n", i ? "" : "-");
	if (tear_check)
		tear_report();
	fflush(stdout);
	frog_mark("player live end frames=%u gaps50=%u", (unsigned)frame_no, live_gaps.n);
	return 1;
}

#ifdef FROG_HOST
static uint32_t host_read_mask;  /* buttons the core read as pressed */
#endif

static void input_poll(void)
{
	/* The pad is scanned once per frame before retro_run (input_frame). */
}

static int16_t input_state(unsigned port, unsigned device, unsigned index,
	unsigned id)
{
	(void)index;
	if (port != 0 || device != RETRO_DEVICE_JOYPAD)
		return 0;
	if (id == RETRO_DEVICE_ID_JOYPAD_MASK) {
#ifdef FROG_HOST
		if (!bench_mode)
			host_read_mask |= core_pad;
#endif
		return bench_mode ? 0 : (int16_t)core_pad;
	}
	if (id >= 16u)
		return 0;
#ifdef FROG_HOST
	if ((core_pad >> id) & 1u)
		host_read_mask |= 1u << id;
#endif
	return (int16_t)((core_pad >> id) & 1u);
}

/* docs/design.md §6.4: one scan per frame (frog_pad debounces a change with a
 * second scan), the chord filter, the per-system map.  Returns 1 when the
 * pause menu must open instead of running this frame. */
static int input_frame(void)
{
	int open_pause = 0;
	uint32_t seen;

	pad_phys = pad_scan();
	seen = frog_chord_step(&chord, pad_phys, &open_pause);
	core_pad = open_pause ? 0 : frog_padmap(sys_id, seen);
	if (live_s && !open_pause)
		core_pad = live_pad();
	return open_pause;
}

/* ---- save states (docs/design.md §6.5): one A/B container per game ---- */

static int state_buffer(size_t size)
{
	void *grown;

	if (size <= state_cap)
		return 0;
	grown = realloc(state_buf, size);
	if (!grown)
		return -ENOMEM;
	state_buf = grown;
	state_cap = size;
	return 0;
}

/* ---- the slots' states and pictures (docs/design.md §6.5 "Preview", statepic.h) ----
 *
 * A game has four slots, each a file of its own.  The preview of the pause menu
 * shows the state that Load State would load from the chosen slot, and never the
 * picture of another one: a state is known by its sequence
 * number and payload CRC, and its picture carries both.  What would be loaded
 * is the newest half of the container unless its payload is damaged, so the
 * payload is read and checked before a picture is shown: a piece in every turn
 * of the menu's loop, once for each state and start of the game, after the
 * menu is on the screen.  A state just saved or loaded has been read already.
 *
 * Save State takes the picture from the surface under the menu.  A state
 * loaded without a picture gets one from the game: the fourth picture after
 * the load, later while the screen is blank.  The battery saves' child writes
 * it (frog_sram_lend), in the menu or in the game, after the state is on the
 * card and read back.  Nothing depends on it: a failure is a line in the log.
 *
 * The menu opens on the slot saved to or loaded from last.  <key>.slt keeps its
 * number over a restart: written by the same child after the pictures, and only
 * when it says something else (no file: slot 1).
 * Benchmark jobs, live ones too, have no part in this: slot 1 alone, and
 * nothing is written but the state itself. */
#define PIC_AFTER 4u          /* pictures after a load, the last one is taken */
#define PIC_BLANK 60u         /* so many blank ones more at most */
#define PIC_SETTLE 16u        /* frames until frog_sram_dirty() knows the load */
#define PIC_SRAM_WAIT 300u    /* frames to let a due battery save go first */
#define PIC_CHECK_BYTES 32768u
#define PIC_CHECK_US 8000u    /* a turn of the menu's loop is 16.7 ms */
#define SLOT_FILE (FROG_SLOTS + 1) /* pic_sending: 1 to FROG_SLOTS a picture, or this */

static struct {
	int on;                 /* pictures, and the slot's file */
	int slots;              /* 1 or FROG_SLOTS; they count from 0 here */
	char path[FROG_PATH_MAX]; /* pic_file() */
	frog_ab_id_t id;
	struct {
		int seen;             /* its headers have been read in this menu */
		frog_ab_ref_t state;  /* what Load State would load ... */
		int known;            /* ... if there is anything */
		int sound;            /* its payload is good */
		int looked, have;     /* its picture: looked for, in pic[] */
		int unsent;           /* pic[] is not on the card */
	} s[FROG_SLOTS];
	frog_pic_t pic[FROG_SLOTS];
	uint16_t shot[FROG_PIC_W * FROG_PIC_H]; /* the screen under the menu */
	const uint16_t *src;    /* the game's picture there, ... */
	unsigned w, h;
	int grabbed;            /* ... in shot */
	unsigned menu_staged;   /* staged() when the menu closed */
	/* after a load without a picture */
	int wanted, want;       /* one is wanted, for this slot */
	unsigned staged, pictures;
	unsigned waited;
	int used;               /* saved to or loaded from last */
	int noted;              /* what its file says, -1: not known */
	int tell;               /* it is to be written */
	/* the log's V line */
	uint64_t t0_us, last_us;
	unsigned written, failed, logged, max_ms, gap_ms;
	int err;
} spic;

static const char *state_file(int i)
{
	frog_save_path(sys_id, arg_key, frog_state_ext(i + 1), state_path, sizeof(state_path));
	return state_path;
}

static const char *pic_file(int i)
{
	frog_save_path(sys_id, arg_key, frog_pic_ext(i + 1), spic.path, sizeof(spic.path));
	return spic.path;
}

static const char *slot_file(void)
{
	frog_save_path(sys_id, arg_key, ".slt", spic.path, sizeof(spic.path));
	return spic.path;
}

/* Pictures the game has staged for the engine so far. */
static unsigned staged(void)
{
	return interval_ge_stage_frames + interval_buffered_frames;
}

/* The newest one; NULL when the engine does not draw. */
static const uint16_t *staged_picture(unsigned *w, unsigned *h)
{
	const uint16_t *source;

	*w = host.ge_width;
	*h = host.ge_height;
	if (!host.ge || !host.ge_buffers || !*w || !*h || *w > GE_SOURCE_MAX_WIDTH ||
			*h > GE_SOURCE_MAX_HEIGHT)
		return NULL;
	source = host.ge_source[(host.ge_next + host.ge_buffers - 1u) % host.ge_buffers];
#ifdef __mips__
	/* The GE wrote it: drop any stale cached lines first. */
	(void)cacheflush((void *)source, (int)(*w * *h * sizeof(uint16_t)), DCACHE);
#endif
	return source;
}

/* The payload of the slot's file: "FSLT" and the slot, 1 to FROG_SLOTS. */
static void slot_payload(uint8_t p[8], int i)
{
	memcpy(p, "FSLT", 4);
	p[4] = (uint8_t)(i + 1);
	memset(p + 5, 0, 3);
}

/* Before the battery saves are opened: they may need a larger buffer. */
static __attribute__((noinline)) void state_pictures_open(void)
{
	uint8_t got[8], want[8];
	size_t len = 0;
	int i, r;

	spic.on = !live_s && state_cap;
	spic.slots = live_s ? 1 : FROG_SLOTS;
	if (!spic.on)
		return;
	spic.id = state_id;
	spic.id.kind = FROG_AB_KIND_SLOT;
	r = frog_ab_read(slot_file(), &spic.id, got, sizeof(got), &len, NULL);
	if (r != -ENOENT) /* there is one: slot 1 is written over what it says */
		spic.noted = -1;
	for (i = 0; r == 0 && len == sizeof(got) && i < FROG_SLOTS; i++) {
		slot_payload(want, i);
		if (!memcmp(got, want, sizeof(got)))
			spic.used = spic.noted = i;
	}
	spic.id.kind = FROG_AB_KIND_PIC;
	(void)frog_ab_async_init(sizeof(frog_pic_t));
	frog_sram_spare(pic_file(spic.used));
}

/* Which state would be loaded from the slot, by the headers: 1 when there is
 * one.  Until its payload has been read the preview is open, in each menu again;
 * a header that could not be read may hide a newer state, so then there is
 * none. */
static int state_look(int i)
{
	frog_ab_ref_t r;

	spic.s[i].seen = 1;
	if (!frog_ab_peek(state_file(i), &state_id, &r)) {
		spic.s[i].known = spic.s[i].sound = spic.s[i].looked = spic.s[i].have = 0;
		return 0;
	}
	if (!spic.s[i].known || r.seq != spic.s[i].state.seq || r.crc != spic.s[i].state.crc ||
			r.len != spic.s[i].state.len) {
		spic.s[i].state = r;
		spic.s[i].known = 1;
		spic.s[i].sound = spic.s[i].looked = spic.s[i].have = 0;
		spic.s[i].unsent = 0; /* those were of another one */
		if (i == spic.want)
			spic.wanted = 0;
	}
	if (!spic.s[i].sound)
		spic.s[i].looked = r.unread;
	return 1;
}

/* 1 when Load State has something to load, in whichever slot. */
static int state_any(void)
{
	int i, any = 0;

	for (i = 0; i < spic.slots; i++)
		any |= spic.s[i].known;
	return any;
}

static void picture_result(void)
{
	const int what = pic_sending;
	int rc = 0, r;
	unsigned ms;

	if (!what)
		return;
	r = frog_sram_lent(&rc);
	if (r > 0)
		return;
	pic_sending = 0;
	ms = (unsigned)((monotonic_us() - spic.t0_us) / 1000u);
	if (what == SLOT_FILE) {
		if (rc < 0)
			spic.noted = -1; /* the next state used tries again */
		frog_mark("state slot write %s err=%d", rc < 0 ? "fail" : "ok", rc);
		return;
	}
	if (rc < 0) {
		spic.failed++;
		spic.err = rc;
	} else {
		spic.written++;
		if (ms > spic.max_ms)
			spic.max_ms = ms;
	}
	frog_mark("state picture write %s err=%d ms=%u", rc < 0 ? "fail" : "ok", rc, ms);
}

/* Before its file is read, a battery save that cannot wait, or the end (some
 * 0.1 s, on a slow card over a second).  pic[] itself is free all the time: the
 * child has its own copy. */
static void picture_wait(void)
{
	if (pic_sending)
		(void)frog_sram_wait();
	picture_result();
}

/* Its picture, from either half of its file. */
static void state_find_picture(int i)
{
	size_t len = 0;
	int older;

	spic.s[i].looked = 1;
	if (pic_sending == i + 1)
		picture_wait();
	for (older = 0; older < 2 && !spic.s[i].have; older++)
		spic.s[i].have = frog_ab_read_half(pic_file(i), &spic.id, older, &spic.pic[i],
				sizeof(frog_pic_t), &len) == 0 &&
			frog_pic_is_of(&spic.pic[i], len, &spic.s[i].state);
	frog_mark("state picture %s seq=%llu slot=%d", spic.s[i].have ? "found" : "none",
		(unsigned long long)spic.s[i].state.seq, i + 1);
}

static int pause_waiting(void);
static frog_pausepad_t watch;

/* A turn of the menu's loop, slot i chosen: read on; 1 when the preview has
 * changed.  A press ends it: it may be for another slot. */
static __attribute__((noinline)) int state_check(int i)
{
	const uint64_t t0 = monotonic_us();

	if (!spic.s[i].seen) {
		(void)state_look(i);
		return 1;
	}
	if (!spic.on || !spic.s[i].known || spic.s[i].looked) {
		/* nothing more to see here: is there a state in the others? */
		for (i = 0; i < spic.slots && spic.s[i].seen; i++)
			;
		if (i < spic.slots)
			(void)state_look(i);
		return 0;
	}
	while (!spic.s[i].sound) {
		int r = frog_ab_check(state_file(i), &spic.s[i].state, state_buf,
			state_cap < PIC_CHECK_BYTES ? state_cap : PIC_CHECK_BYTES);

		if (r < 0) {
			frog_mark("state half %s seq=%llu err=%d",
				r == -EBADMSG ? "damaged" : "not read",
				(unsigned long long)spic.s[i].state.seq, r);
			if (r != -EBADMSG) {
				/* it may load all the same, but which one is
				 * not known: no picture in this menu */
				spic.s[i].looked = 1;
				return 1;
			}
			if (!state_look(i)) {
				/* nothing to load: Load State will say so */
				spic.s[i].known = spic.s[i].looked = 1;
				return 1;
			}
		}
		spic.s[i].sound = r == 0;
		pause_watch();
		if (!spic.s[i].sound && (pause_waiting() || monotonic_us() - t0 >= PIC_CHECK_US))
			return 0;
	}
	state_find_picture(i);
	pause_watch();
	/* from the menu's loop on, or from the state before this one */
	frog_mark("state read slot=%d bytes=%u pad_longest_ms=%u", i + 1,
		(unsigned)spic.s[i].state.len, (unsigned)(watch.longest_us / 1000u));
	watch.longest_us = 0;
	return 1;
}

/* Something is to be written, or on its way. */
static int picture_due(void)
{
	int i, due = spic.tell || pic_sending;

	for (i = 0; i < FROG_SLOTS; i++)
		due |= spic.s[i].unsent;
	return due;
}

/* Give the next one to the child, unless that is busy or the battery is empty:
 * the pictures, then the slot's file. */
static void picture_send(void)
{
	uint8_t slot[8];
	int i, rc;

	if (pic_sending || !picture_due() || cutoff_now())
		return;
	for (i = 0; i < FROG_SLOTS && !spic.s[i].unsent; i++)
		;
	if (i == FROG_SLOTS) {
		frog_ab_id_t id = spic.id;

		id.kind = FROG_AB_KIND_SLOT;
		slot_payload(slot, spic.used);
		rc = frog_sram_lend(slot_file(), &id, slot, sizeof(slot));
		if (rc == -EBUSY)
			return;
		spic.tell = 0;
		spic.last_us = 0;
		spic.noted = rc < 0 ? -1 : spic.used;
		pic_sending = rc < 0 ? 0 : SLOT_FILE;
		frog_mark("state slot write slot=%d err=%d", spic.used + 1, rc);
		return;
	}
	rc = frog_sram_lend(pic_file(i), &spic.id, &spic.pic[i], sizeof(frog_pic_t));
	if (rc == -EBUSY)
		return;
	spic.s[i].unsent = 0;
	spic.last_us = 0;
	spic.t0_us = monotonic_us();
	if (rc < 0) {
		spic.failed++;
		spic.err = rc;
		frog_mark("state picture write fail err=%d", rc);
		return;
	}
	pic_sending = i + 1;
	frog_mark("state picture write seq=%llu slot=%d", (unsigned long long)spic.s[i].state.seq,
		i + 1);
}

/* pic[i] holds the pixels of the slot's state. */
static void picture_taken(int i)
{
	frog_pic_tag(&spic.pic[i], &spic.s[i].state);
	spic.s[i].have = spic.s[i].looked = spic.s[i].unsent = 1;
	spic.waited = 0;
}

/* A state was saved to slot i or loaded from it: the next menu opens there. */
static void state_used(int i)
{
	spic.used = i;
	spic.tell = spic.on && i != spic.noted;
	spic.waited = 0;
}

/* The state is on the card and has been read back. */
static void state_saved(int i, uint64_t seq)
{
	state_used(i);
	if (!state_look(i) || spic.s[i].state.seq != seq || !spic.on)
		return;
	spic.s[i].sound = spic.s[i].looked = 1;
	if (!spic.grabbed)
		return;
	memcpy(spic.pic[i].px, spic.shot, sizeof(spic.shot));
	picture_taken(i);
	picture_send();
}

static void state_loaded(int i, uint64_t seq)
{
	const int same = state_look(i) && spic.s[i].state.seq == seq;

	state_used(i);
	spic.wanted = 0;
	if (!same || !spic.on)
		return;
	spic.s[i].sound = 1;
	if (!spic.s[i].looked)
		state_find_picture(i);
	spic.wanted = !spic.s[i].have;
	spic.want = i;
	spic.pictures = 0;
	spic.staged = staged();
}

/* A new picture of the game after a load: keep it if it is one to keep. */
static void picture_take(void)
{
	const uint16_t *src;
	unsigned w, h;

	spic.staged = staged();
	if (++spic.pictures < PIC_AFTER)
		return;
	src = staged_picture(&w, &h);
	if (!src)
		return;
	if (frog_pic_blank(src, w, h, w, pad_geometry ? pad_x : 0, pad_geometry ? pad_y : 0)) {
		if (spic.pictures >= PIC_AFTER + PIC_BLANK) {
			spic.wanted = 0; /* the next load tries again */
			frog_mark("state picture not taken: blank screen");
		}
		return;
	}
	spic.wanted = 0;
	frog_pic_scale(spic.pic[spic.want].px, src, w, h, w);
	picture_taken(spic.want);
	frog_mark("state picture taken frame=%llu pictures=%u",
		(unsigned long long)frame_no, spic.pictures);
}

/* After a frame of the game, only while pic_busy (one word for main(), whose
 * stack frame must not change). */
static __attribute__((noinline)) void picture_frame(void)
{
	picture_result();
	if (pic_sending) {
		const uint64_t now = monotonic_us();

		if (spic.last_us && (now - spic.last_us) / 1000u > spic.gap_ms)
			spic.gap_ms = (unsigned)((now - spic.last_us) / 1000u);
		spic.last_us = now;
	} else if (spic.wanted) {
		if (staged() != spic.staged)
			picture_take();
	} else if (picture_due() && ++spic.waited > PIC_SETTLE &&
			(spic.waited > PIC_SRAM_WAIT || !frog_sram_dirty())) {
		picture_send();
	}
	pic_busy = spic.wanted || picture_due();
}

/* The V line of the health log, when a picture was written or not since the
 * last one: written / failed, the last error, the longest write and the
 * longest frame of the game during one, in ms. */
static __attribute__((noinline)) void picture_log(const char *ev)
{
	char line[160];

	if (ev[0] == 'q') { /* no later chance; each has the watchdog's time */
		int n;

		for (n = 0; n <= SLOT_FILE; n++) {
			hang_arm();
			picture_wait();
			picture_send();
		}
		hang_arm();
	}
	if (spic.logged == spic.written + spic.failed || cutoff_now())
		return;
	spic.logged = spic.written + spic.failed;
	snprintf(line, sizeof(line), "V v=1 ev=%s up=%u rom=%08x pic=%u/%u err=%d ms=%u gap=%u",
		 ev, uptime_s(), (unsigned)state_id.rom_crc, spic.written, spic.failed,
		 spic.err, spic.max_ms, spic.gap_ms);
	(void)log_line(line);
}

/* Write the battery save now (menu, end of the game).  Each file has the
 * watchdog's time for itself: a picture under way, then the save. */
static __attribute__((noinline)) void battery_flush(const char *why)
{
	hang_arm();
	if (pic_sending && !cutoff_now() && frog_sram_due()) {
		picture_wait();
		hang_arm();
	}
	(void)frog_sram_flush_sync(cutoff_now(), why);
	hang_arm();
}

/* To slot i.  The pad is read between the steps: B may be pressed already. */
static int state_save(int i)
{
	size_t size, len = 0;
	uint64_t seq = 0;
	int rc;

	hang_arm();
	size = retro_serialize_size();
	rc = !size ? -ENOTSUP : state_buffer(size);
	if (!rc && !retro_serialize(state_buf, size))
		rc = -EIO;
	hang_arm();
	pause_watch();
	if (!rc) {
		/* frog_ab_write would reap an in-flight SRAM write and drop its
		 * result: collect it first so a failure keeps the SRAM dirty. */
		(void)frog_sram_wait();
		hang_arm();
		if (spic.on)
			frog_sram_spare(pic_file(i));
		rc = frog_ab_write(state_file(i), &state_id, state_buf, size, size);
		if (frog_sram_room(rc, 2u * ((uint64_t)size + 8192u))) {
			hang_arm();
			rc = frog_ab_write(state_path, &state_id, state_buf, size, size);
		}
	}
	hang_arm();
	pause_watch();
	/* Read it back: the marker reports the half's seq, and a container
	 * that does not validate is reported as a failure. */
	if (!rc)
		rc = frog_ab_read(state_path, &state_id, state_buf, state_cap,
			&len, &seq);
	hang_arm();
	if (rc < 0) {
		frog_mark("state save fail err=%d", rc);
		return rc;
	}
	frog_mark("state save ok bytes=%zu seq=%llu", size,
		(unsigned long long)seq);
	state_saved(i, seq);
	return 0;
}

static int state_load(int i)
{
	size_t len = 0;
	uint64_t seq = 0;
	int rc;

	hang_arm();
	rc = frog_ab_read(state_file(i), &state_id, state_buf, state_cap, &len,
		&seq);
	if (rc == -ENOBUFS && len > state_cap && state_buffer(len) == 0)
		rc = frog_ab_read(state_path, &state_id, state_buf, state_cap,
			&len, &seq);
	hang_arm();
	if (!rc && !retro_unserialize(state_buf, len))
		rc = -EINVAL;
	hang_arm();
	if (rc < 0) {
		frog_mark("state load fail err=%d", rc);
		return rc;
	}
	frog_mark("state load ok bytes=%zu seq=%llu", len,
		(unsigned long long)seq);
	state_loaded(i, seq);
	return 0;
}

/* ---- pause menu (docs/design.md §6.5) ---- */

/* Stop the core's audio at once (docs/design.md §6.5).  The pause used to queue
 * a 256-sample ramp behind the ~176 ms already in the DMA ring and let the
 * stream run dry: the ring then still held the last 0.26 s of game audio,
 * which the SF2000 replayed in a loop for as long as the menu was up (the
 * stream stayed running: SND0 cycling its ring, or the driver's underrun
 * concealment repeating the last period; QEMU shows neither).
 * Now the stream is dropped: the kernel (patch 0007) fades the next 8 ms
 * to zero, zeroes the rest of the ring and stops 30 ms later; nothing old
 * is left to replay, and the menu, Save/Load State and Quit run on a
 * stopped stream.  Resume re-prepares it (pause_audio). */
static void audio_stop_now(void)
{
	int rc;

	host.audio_head = 0;
	host.audio_count = 0;
	audio_tail_reset();
	if (host.pcm.fd < 0)
		return;
	rc = frog_pcm_drop(&host.pcm);
	frog_mark("audio stop rc=%d", rc);
}

/* Step 1-2: the last presented frame, dimmed to 50%. */
static void pause_snapshot(void)
{
	unsigned w, h, x, y;
	const uint16_t *source = staged_picture(&w, &h);
	int whole = 0;

	spic.src = NULL;
	spic.grabbed = 0;
	if (source) {
		/* The last GE source surface, stretched like the GE did. */
		for (y = 0; y < PAUSE_HEIGHT; y++) {
			const uint16_t *row = source + ((y * h) / PAUSE_HEIGHT) * w;
			uint16_t *out = pause_pixels + y * PAUSE_WIDTH;

			for (x = 0; x < PAUSE_WIDTH; x++)
				out[x] = row[(x * w) / PAUSE_WIDTH];
		}
	} else if (host.fb && host.fb_width <= PAUSE_WIDTH &&
			host.fb_height <= PAUSE_HEIGHT) {
		/* Read back the scanout once. */
#ifdef __mips__
		(void)cacheflush(host.fb, (int)host.fb_bytes, DCACHE);
#endif
		for (y = 0; y < host.fb_height; y++)
			memcpy(pause_pixels + y * PAUSE_WIDTH,
				host.fb + y * host.fb_stride,
				host.fb_width * sizeof(uint16_t));
		whole = host.fb_width == PAUSE_WIDTH && host.fb_height == PAUSE_HEIGHT;
	} else {
		memset(pause_pixels, 0, sizeof(pause_pixels));
	}
	/* The picture for Save State: from the surface, which the menu's first
	 * frame leaves alone, so after that is on the screen (pause_grab).  Not
	 * the menu itself, still there when the game has drawn nothing since. */
	if (!spic.on || (source && staged() == spic.menu_staged)) {
		/* none */
	} else if (source && host.ge_buffers >= 2u) {
		spic.src = source;
		spic.w = w;
		spic.h = h;
	} else if (source || whole) {
		frog_pic_scale(spic.shot, pause_pixels, PAUSE_WIDTH, PAUSE_HEIGHT,
			PAUSE_WIDTH);
		spic.grabbed = 1;
	}
	for (x = 0; x < PAUSE_WIDTH * PAUSE_HEIGHT; x++)
		pause_pixels[x] = (uint16_t)((pause_pixels[x] >> 1) & 0x7befu);
	/* pause_pixels doubles as the CPU renderer's padded source. */
	pad_cleared[GE_SOURCE_BUFFERS] = 0;
}

static void pause_grab(void)
{
	if (!spic.src)
		return;
	frog_pic_scale(spic.shot, spic.src, spic.w, spic.h, spic.w);
	spic.src = NULL;
	spic.grabbed = 1;
}

/* What the menu shows. */
static struct {
	int row;            /* the cursor, FROG_PAUSE_* */
	int slot;           /* the chosen one, from 0 */
	unsigned enabled;   /* the rows that can be chosen */
	uint64_t jumped_us; /* the cursor left a row that went off, 0: it did not */
	const char *status; /* of the last save or load, until the cursor or the
	                     * slot moves; NULL: none */
} menu;

static const char state_is_saved[] = "State saved";
#define PAUSE_JUMP_US 1000000u

static void pause_present(void)
{
	frog_canvas_t canvas = { pause_pixels, PAUSE_WIDTH, PAUSE_HEIGHT,
		PAUSE_WIDTH };
	const frog_preview_t preview = {
		!spic.s[menu.slot].known ? spic.s[menu.slot].seen ? FROG_PREVIEW_EMPTY :
			FROG_PREVIEW_UNKNOWN :
		spic.s[menu.slot].have ? FROG_PREVIEW_PICTURE :
		spic.on && !spic.s[menu.slot].looked ? FROG_PREVIEW_WAIT : FROG_PREVIEW_NONE,
		spic.pic[menu.slot].px };

	frog_pause_draw(&canvas, &batt, menu.row, menu.enabled,
		spic.slots > 1 ? menu.slot + 1 : 0, menu.status, &preview);
	if (write_pause_frame() < 0)
		log_kmsg("pause framebuffer write failed\n");
	else if (!pause_frame_writes++) {
		char details[128];

		snprintf(details, sizeof(details),
			"pause framebuffer wrote presenter=%s\n",
			pause_ge_presented ? "GE" : "CPU");
		log_kmsg(details);
	}
#ifdef FROG_HOST
	host_pause_presented(host.fb, host.fb_width, host.fb_height,
		host.fb_stride, frame_no);
#endif
}

enum { PAUSE_RESUMED = 0, PAUSE_QUIT = 1 };

/* The menu's pad (pausemenu.h): read between all steps of the opening too. */
static int watch_on;
static frog_pausepad_t watch;

static __attribute__((noinline)) void pause_watch(void)
{
	uint64_t now;

	if (!watch_on)
		return;
	now = monotonic_us();
	if (now - watch.last_us < 1000u) /* a quick step: nothing new to see */
		return;
	pad_phys = pad_scan();
	frog_pausepad_look(&watch, pad_phys, now);
}

/* 1 when a press has not been acted on. */
static int pause_waiting(void)
{
	return watch.n != 0;
}

/* A line of the card's log; in the pause menu the pad is read after each. */
static int log_line(const char *line)
{
	const int rc = frog_log_append(line);

	pause_watch();
	return rc;
}

/* The rows that can be chosen (docs/design.md §6.5): Save State not at CUTOFF
 * battery, Load State when a slot has a valid state, Quit Game always.  The
 * cursor moves off a row that cannot be chosen any more, and A does nothing for
 * PAUSE_JUMP_US: it was meant for the row before.  1 when they changed. */
static int pause_rows(void)
{
	unsigned enabled = FROG_PAUSE_BIT(FROG_PAUSE_QUIT);
	int row;

	if (!cutoff_now())
		enabled |= FROG_PAUSE_BIT(FROG_PAUSE_SAVE);
	if (state_any())
		enabled |= FROG_PAUSE_BIT(FROG_PAUSE_LOAD);
	if (enabled == menu.enabled)
		return 0;
	row = frog_pause_settle(menu.row, enabled);
	if (row != menu.row) {
		menu.status = NULL;
		if (menu.enabled) /* not as the menu opens */
			menu.jumped_us = monotonic_us();
	}
	menu.enabled = enabled;
	menu.row = row;
	return 1;
}

static void pause_rows_mark(void)
{
	frog_mark("pause rows save=%d load=%d sel=%d",
		!!(menu.enabled & FROG_PAUSE_BIT(FROG_PAUSE_SAVE)),
		!!(menu.enabled & FROG_PAUSE_BIT(FROG_PAUSE_LOAD)), menu.row);
}

static void pause_status(const char *status)
{
	(void)pause_rows(); /* first: what is said stays when the cursor has to move */
	menu.status = status;
	pause_present();
}

/* The menu tick (docs/design.md §5, frog_tick.h) on the game's own stream, which
 * the pause has stopped: PREPARE empties it, so nothing of the game is
 * left in it.  Not on the recovery sound path (its amplifier stays open)
 * and not at a low battery. */
static void pause_tick_begin(struct frog_tick *tick)
{
	frog_tick_init(tick, 0, monotonic_us());
}

static void pause_tick_end(struct frog_tick *tick)
{
	frog_tick_stop(tick, &host.pcm);
	if (tick->starts && snd_health.valid) {
		/* snd_health is from before the first tick (the S line of
		 * this pause, or the end below of the menu's last ticks) */
		long ms = frog_snd_kvl(snd_health.line, "tu_ms", 0);
		long n = frog_snd_kvl(snd_health.line, "tu_n", 0);

		snd_health_poll(monotonic_us(), 1);
		if (snd_health.valid) {
			ms = frog_snd_kvl(snd_health.line, "tu_ms", 0) - ms;
			n = frog_snd_kvl(snd_health.line, "tu_n", 0) - n;
			snd_stats.mt_tu_ms += ms > 0 ? (unsigned)ms : 0u;
			snd_stats.mt_tu_n += n > 0 ? (unsigned)n : 0u;
		}
	}
	snd_stats.mt_starts += tick->starts;
	snd_stats.mt_ticks += tick->ticks;
	tick->starts = tick->ticks = 0;
}

/* Up, Down: the cursor.  Left, Right: the slot.  The new slot's number is on the
 * screen before anything of it is read from the card. */
static void pause_move(struct frog_tick *tick, uint32_t pressed)
{
	int row = menu.row, slot = menu.slot;

	if (pressed & (FROG_BTN_UP | FROG_BTN_DOWN))
		row = frog_pause_move(row, pressed & FROG_BTN_UP ? -1 : 1, menu.enabled);
	else if (spic.slots > 1)
		slot = frog_pause_slot(slot + 1, pressed & FROG_BTN_LEFT ? -1 : 1, row) - 1;
	if (row == menu.row && slot == menu.slot)
		return;
	(void)frog_tick_play(tick, &host.pcm, FROG_TICK_MOVE, monotonic_us());
	if (slot != menu.slot)
		frog_mark("pause slot=%d", slot + 1);
	menu.row = row;
	menu.slot = slot;
	menu.status = NULL;
	pause_present();
}

/* A on Save State; the menu stays open. */
static void pause_save(void)
{
	int rc;

	if (cutoff_now()) {
		/* Not reachable through the menu (the row is off at CUTOFF);
		 * kept as the last guard. */
		frog_mark("state save refused cutoff");
		pause_status("Battery too low");
		return;
	}
	pause_status("Saving...");
	rc = state_save(menu.slot);
	if (rc)
		(void)state_look(menu.slot);
	pause_status(rc ? "Could not save" : state_is_saved);
	pause_watch();
	/* What was pressed meanwhile does nothing, but B or the chord after a
	 * save that went well. */
	frog_pausepad_drop(&watch, rc ? 0 : FROG_BTN_B | FROG_BTN_START | FROG_BTN_SELECT);
}

/* A on Load State; 1: back to the game.  A state that was shown and is gone
 * (damaged) says so; an empty slot does nothing. */
static int pause_load(void)
{
	const int shown = spic.s[menu.slot].known;

	if (!state_look(menu.slot) && !shown) { /* an empty slot */
		frog_mark("state load nothing slot=%d", menu.slot + 1);
		pause_status(NULL);
		return 0;
	}
	if (state_load(menu.slot) == 0) {
		host.resampler.dc_acc = 0; /* the wave from before the load does not go on */
		return 1;
	}
	(void)state_look(menu.slot);
	pause_status("Could not load");
	pause_watch();
	frog_pausepad_drop(&watch, 0);
	return 0;
}

static __attribute__((noinline)) int run_pause(void)
{
	const uint32_t both = FROG_BTN_START | FROG_BTN_SELECT;
	uint64_t next_us;
	int i, result = -1;
	struct frog_tick tick;

	frog_mark("pause open");
	log_kmsg("pause menu opened\n");
	hang_arm();
	frog_pausepad_open(&watch, pad_phys, monotonic_us());
	watch_on = 1;
	/* Audio first: silent within ~10 ms of the chord, before the menu is
	 * drawn and the SRAM flush below. */
	audio_stop_now();
	(void)finish_game_present();
	pause_watch();
	/* The pause menu draws into the home page (docs/design.md §6.11); after the
	 * audio stop: the home page can wait up to a refresh for its latch. */
	flip_home(0, "pause");
	pause_watch();
	pause_snapshot();
	pause_watch();
	/* The slot used last, and enough of the others to know whether there is
	 * a state at all; the rest when the menu is on the screen. */
	memset(&menu, 0, sizeof(menu));
	menu.slot = spic.used;
	for (i = 0; i < spic.slots; i++)
		spic.s[i].seen = 0;
	(void)state_look(menu.slot);
	for (i = 0; i < spic.slots && !state_any(); i++)
		if (!spic.s[i].seen)
			(void)state_look(i);
	pause_watch();
	(void)pause_rows();
	pause_frame_writes = 0;
	pause_present();
	pause_watch();
	watch.stage = FROG_PAUSEPAD_SHOWN;
	frog_mark("pause drawn");
	pause_rows_mark();
	frog_mark("pause slot=%d", menu.slot + 1);
	pause_grab();
	pause_watch();
	/* §6.6: flush SRAM on entering pause (never at CUTOFF), after the menu
	 * is on screen. */
	battery_flush("pause");
	pause_watch();
	snd_log_stop("pause"); /* health log S/H lines, stream stopped */
	session_log(1);
	picture_log("pause");
	hang_arm();
	watch.stage = FROG_PAUSEPAD_LOOP;
	watch.longest_us = 0;
	pause_tick_begin(&tick);
	next_us = monotonic_us();
	while (result < 0 && !stopping) {
		uint32_t pressed;
		uint64_t now_us;

		next_us += 16667u;
		sleep_until_us(next_us);
		hang_arm();
		now_us = monotonic_us();
		frog_batt_tick(&batt, now_us);
		if (snd_safe || (batt.valid && batt.level >= FROG_BATT_LOW))
			pause_tick_end(&tick);
		else
			frog_tick_run(&tick, &host.pcm, now_us);
		/* The battery can cross CUTOFF (or recover) while the menu is
		 * open: grey Save State out (moving the cursor off it) or bring
		 * it back, before this scan's press is acted on. */
		if (pause_rows()) {
			pause_present();
			pause_rows_mark();
		}
		picture_result();
		picture_send();
		pause_watch();
		if (!pause_waiting() && state_check(menu.slot)) {
			(void)pause_rows();
			pause_present();
		}
		pressed = frog_pausepad_next(&watch);
		if ((pressed & FROG_BTN_B) ||
				((watch.held & both) == both && (pressed & both))) {
			result = PAUSE_RESUMED;
		} else if (pressed & (FROG_BTN_UP | FROG_BTN_DOWN | FROG_BTN_LEFT |
				FROG_BTN_RIGHT)) {
			pause_move(&tick, pressed);
		} else if (!(pressed & FROG_BTN_A)) {
			/* nothing, or a button without a meaning here */
		} else if (menu.jumped_us && monotonic_us() - menu.jumped_us < PAUSE_JUMP_US) {
			frog_mark("pause key not taken: the cursor had to move");
		} else if (menu.row == FROG_PAUSE_SAVE && menu.status == state_is_saved) {
			frog_mark("pause save not taken: saved already");
		} else if (menu.row == FROG_PAUSE_SAVE && state_look(menu.slot) &&
				frog_pausepad_doubt(&watch, monotonic_us())) {
			frog_mark("pause save not taken: the pad was not read just before");
			pause_present(); /* the state may have been found only now */
		} else {
			pause_tick_end(&tick); /* silent while it works */
			if (menu.row == FROG_PAUSE_SAVE)
				pause_save();
			else if (menu.row == FROG_PAUSE_QUIT)
				result = PAUSE_QUIT;
			else if (pause_load())
				result = PAUSE_RESUMED;
			if (result < 0) {
				pause_tick_begin(&tick);
				next_us = monotonic_us();
			}
		}
	}
	pause_tick_end(&tick);
	watch_on = 0;
	if (result != PAUSE_RESUMED) {
		log_kmsg("pause menu exit selected\n");
		return PAUSE_QUIT;
	}
	{
		struct timespec now;

		frog_chord_resume(&chord, watch.held);
		pause_audio(1);
		/* The pause frame went through a rotating GE source surface. */
		memset(pad_cleared, 0, sizeof(pad_cleared));
		spic.menu_staged = staged();
		pic_busy = spic.wanted || picture_due();
		(void)clock_gettime(CLOCK_MONOTONIC, &now);
		sf2000_pacer_init(&pacer, pacer.frame_ns, &now);
		screen_enter("resume"); /* Smooth, checked again */
	}
	log_kmsg("pause menu resumed\n");
	frog_mark("pause resume");
	return PAUSE_RESUMED;
}

static int open_platform(void)
{
	struct fb_fix_screeninfo fix;
	struct fb_var_screeninfo var;

	host.fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (host.fb_fd < 0 || ioctl(host.fb_fd, FBIOGET_FSCREENINFO, &fix) < 0 ||
			ioctl(host.fb_fd, FBIOGET_VSCREENINFO, &var) < 0)
		return -1;
	if (var.bits_per_pixel != 16) {
		errno = ENOTSUP;
		return -1;
	}
	host.fb_width = var.xres;
	host.fb_height = var.yres;
	host.fb_stride = fix.line_length / sizeof(uint16_t);
	host.fb_bytes = fix.smem_len;
	host.fb_phys = (uint32_t)fix.smem_start;
	host.fb = mmap(NULL, host.fb_bytes, PROT_READ | PROT_WRITE, MAP_SHARED,
		host.fb_fd, 0);
	if (host.fb == MAP_FAILED) {
		host.fb = NULL;
		return -1;
	}
	if (host.fb_phys && hcge_open_context(&host.ge_storage) == 0) {
		unsigned i;
		uint16_t *allocation;
		uint32_t allocation_phys;
		uint32_t allocation_handle;
		size_t allocation_bytes;
		size_t overlay_offset;
		size_t overlay_left_bytes;
		size_t overlay_right_bytes;
		size_t badge_offset;

		host.ge = &host.ge_storage;
		ge_irqs_base();
		host.ge_source_bytes = (size_t)GE_SOURCE_MAX_WIDTH *
			GE_SOURCE_MAX_HEIGHT * sizeof(uint16_t);
		overlay_left_bytes = GE_FPS_LEFT_WIDTH * GE_FPS_LEFT_HEIGHT *
			sizeof(uint16_t);
		overlay_right_bytes = GE_FPS_RIGHT_WIDTH * GE_FPS_RIGHT_HEIGHT *
			sizeof(uint16_t);
		overlay_offset = host.ge_source_bytes * GE_SOURCE_BUFFERS;
		/* Keep the tail on a separate cache-line boundary so cache-cleaning a
		 * strip never flushes the neighbouring staging surface. */
		overlay_offset = (overlay_offset + GE_FPS_OVERLAY_ALIGN - 1u) &
			~(size_t)(GE_FPS_OVERLAY_ALIGN - 1u);
		/* docs/design.md §6.7: the 112x16 badge after the strips, on its own
		 * cache-line boundary (the slab stays under the 1 MiB GE limit). */
		badge_offset = (overlay_offset + overlay_left_bytes +
			overlay_right_bytes + GE_FPS_OVERLAY_ALIGN - 1u) &
			~(size_t)(GE_FPS_OVERLAY_ALIGN - 1u);
		allocation_bytes = badge_offset +
			GE_BADGE_WIDTH * GE_BADGE_HEIGHT * sizeof(uint16_t);
		allocation = hcge_linux_alloc_buffer(host.ge,
			(unsigned int)allocation_bytes, &allocation_phys,
			&allocation_handle);
		if (allocation) {
			/* The kernel exposes only three managed GE handles globally and
			 * the screen service owns one.  Suballocate all frontend surfaces
			 * from one contiguous handle so triple buffering really fits. */
			for (i = 0; i < GE_SOURCE_BUFFERS; i++) {
				host.ge_source[i] = allocation +
					i * (host.ge_source_bytes / sizeof(*allocation));
				host.ge_source_phys[i] = allocation_phys +
					i * (uint32_t)host.ge_source_bytes;
			}
			host.ge_fps_overlay[0] = (uint16_t *)((uint8_t *)allocation +
				overlay_offset);
			host.ge_fps_overlay[1] = (uint16_t *)((uint8_t *)
				host.ge_fps_overlay[0] + overlay_left_bytes);
			host.ge_fps_overlay_phys[0] = allocation_phys +
				(uint32_t)overlay_offset;
			host.ge_fps_overlay_phys[1] = host.ge_fps_overlay_phys[0] +
				(uint32_t)overlay_left_bytes;
			host.ge_badge = (uint16_t *)((uint8_t *)allocation +
				badge_offset);
			host.ge_badge_phys = allocation_phys + (uint32_t)badge_offset;
			host.ge_source_handle[0] = allocation_handle;
			host.ge_buffers = GE_SOURCE_BUFFERS;
		} else {
			char details[160];

			snprintf(details, sizeof(details),
				"GE source slab allocation failed bytes=%lu errno=%d; trying separate buffers\n",
				(unsigned long)allocation_bytes, errno);
			log_kmsg(details);
			for (i = 0; i < GE_SOURCE_BUFFERS; i++) {
				host.ge_source[i] = hcge_linux_alloc_buffer(host.ge,
					(unsigned int)host.ge_source_bytes,
					&host.ge_source_phys[i],
					&host.ge_source_handle[i]);
				if (!host.ge_source[i])
					break;
				host.ge_buffers++;
			}
		}
		/* The kept pictures of Follow are the engine's alone: no line of the
		 * CPU's cache may be written back over them later. */
		for (i = 0; i < host.ge_buffers; i++)
			(void)hcge_linux_cache_clean(host.ge, host.ge_source[i],
				(unsigned)host.ge_source_bytes);
		if (!host.ge_buffers) {
			hcge_close_context(host.ge);
			host.ge = NULL;
		} else {
			char details[224];

			/* No start-up framebuffer clear (docs/design.md §6.2): the launcher's
			 * loading card stays until the first game frame. */
			snprintf(details, sizeof(details),
				"GE RGB565 presenter ready fb_phys=%08x source0=%08x source1=%08x source2=%08x bytes=%lu buffers=%u fenced_depth=%u max_source=%ux%u\n",
				host.fb_phys, host.ge_source_phys[0],
				host.ge_buffers > 1 ? host.ge_source_phys[1] : 0,
				host.ge_buffers > 2 ? host.ge_source_phys[2] : 0,
				(unsigned long)host.ge_source_bytes, host.ge_buffers,
				host.ge_buffers, GE_SOURCE_MAX_WIDTH, GE_SOURCE_MAX_HEIGHT);
			log_kmsg(details);
		}
	}
	if (!host.ge)
		log_kmsg("GE unavailable; CPU presenter active\n");
	return 0;
}

static void close_platform(void)
{
	frog_pcm_close(&host.pcm);
	if (snd_health_fd >= 0) {
		close(snd_health_fd);
		snd_health_fd = -1;
	}
	/* Leave the home page scanned, with the last frame (docs/design.md §6.11);
	 * before the GE goes (the copy uses it). */
	flip_home(1, "exit");
	if (host.ge) {
		unsigned i;

		(void)ge_sync("exit");
		for (i = 0; i < host.ge_buffers; i++)
			if (host.ge_source_handle[i])
				(void)hcge_linux_free_buffer(host.ge,
					host.ge_source_handle[i]);
		ge_close();
		host.ge = NULL;
	}
	if (host.fb)
		munmap(host.fb, host.fb_bytes);
	if (host.fb_fd >= 0)
		close(host.fb_fd);
}

void frog_oom_install(void (*nomem)(void)); /* oom.cpp */

static void retained_stage(const char *name, unsigned value)
{
#if defined(__mips__) && !defined(FROG_HOST) /* no KSEG1 ring in qemu-user */
	(void)hc15xx_retained_mark(
		(volatile struct hc15xx_retained_log *)(uintptr_t)
			HC15XX_RETAINED_UNCACHED,
		name, 0x64u, value);
#else
	(void)name;
	(void)value;
#endif
}

static void usage(void)
{
	fprintf(stderr, "usage: frog2000-%s --system=<id> --rom=<path> --key=<key> "
		"--name=<display> [--batt=<q8>] [--bench=<frames>,<warmup> "
		"[--bench-state=<file>] [--bench-pad=<spec>]] [--live=<seconds>[,<pause at>] [--tear-check]]\n",
		FROG_CORE_ID);
}

/* Not inlined: main()'s stack frame keeps its size (test/layout-player.sh). */
static __attribute__((noinline)) int parse_args(int argc, char **argv)
{
	int i;

	for (i = 1; i < argc; i++) {
		const char *a = argv[i];

		if (!strncmp(a, "--system=", 9))
			sys_id = frog_sys_from_id(a + 9);
		else if (!strncmp(a, "--rom=", 6))
			arg_rom = a + 6;
		else if (!strncmp(a, "--key=", 6))
			arg_key = a + 6;
		else if (!strncmp(a, "--name=", 7))
			arg_name = a + 7;
		else if (!strncmp(a, "--batt=", 7))
			arg_batt = (int)strtol(a + 7, NULL, 10);
		else if (!strncmp(a, "--bench=", 8)) {
			char *end;

			bench_frames = (unsigned)strtoul(a + 8, &end, 10);
			if (*end != ',')
				return -1;
			bench_warmup = (unsigned)strtoul(end + 1, &end, 10);
			if (*end)
				return -1;
			bench_mode = 1;
		} else if (!strncmp(a, "--live=", 7)) {
			char *end;

			live_s = (unsigned)strtoul(a + 7, &end, 10);
			if (*end == ',')
				live_pause_s = (unsigned)strtoul(end + 1, &end, 10);
			if (*end || !live_s || live_s > 3600u || live_pause_s >= live_s)
				return -1;
		} else if (!strcmp(a, "--tear-check")) {
			tear_check = 1;
		} else if (!strncmp(a, "--bench-state=", 14) && a[14]) {
			bench_state = a + 14;
		} else if (!strncmp(a, "--bench-pad=", 12) && !bench_script_set) {
			if (bench_parse_pad(a + 12) < 0)
				return -1;
		} else
			return -1;
	}
	if (sys_id < 0 || !arg_rom || !*arg_rom || !arg_key || !*arg_key)
		return -1;
	if (tear_check && (!live_s || live_pause_s))
		return -1;
	if (bench_mode ? live_s != 0 : (bench_state || bench_script_set) && !live_s)
		return -1; /* options of the benchmark's jobs only */
	sysinfo = &frog_systems[sys_id];
	/* GB and GBC share Gambatte: the player must be this system's core. */
	if (strcmp(sysinfo->core, FROG_CORE_ID))
		return -1;
	if (!arg_name)
		arg_name = arg_key;
	return 0;
}

/* Teardown shared by quit, SIGTERM and the end of bench mode. */
static void player_exit(struct retro_game_info *game, int code)
{
	(void)frog_sram_wait();
#ifdef FROG_SUPERFX
	superfx_end(bench_mode, cutoff_now());
	fflush(stdout);
#endif
	retro_unload_game();
	retro_deinit();
	close_platform();
	if (core_watchdog_kmsg_fd >= 0)
		close(core_watchdog_kmsg_fd);
	unlink_tmp_rom();
	content_release(rom_map, rom_map_size);
	(void)game;
	log_kmsg("returned cleanly\n");
	/* The process owns the core and all of its mappings.  Avoid running
	 * C++ static destructors after retro_deinit(); they duplicate core
	 * teardown and are not part of the libretro lifecycle. */
	_exit(code);
}

/* ROM bytes or path for retro_load_game; zips are extracted (docs/design.md §6.10,
 * §2 "Large ROMs and memory"; content.h): memory-loaded cores get one
 * exact-size mapping (a zip entry inflated straight into it), cores that
 * need a path get /tmp/frog2000/rom.<ext> (or the SD fallback).  Returns 0,
 * -ENOMEM when the ROM does not fit in memory, or another negative errno
 * when it cannot be read. */
static int load_rom(const struct retro_system_info *info,
	struct retro_game_info *game, uint32_t *rom_size, uint32_t *rom_crc)
{
	int rc;

	if (frog_is_zip(arg_rom)) {
		char inner[FROG_PATH_MAX];
		const char *ext;

		if (frog_mkdirs(FROG_TMP_ROM_DIR) < 0)
			return -errno;
		if (!info->need_fullpath) {
			rc = content_unzip(arg_rom, sysinfo->zip_exts, &rom_map,
				&rom_map_size, inner, sizeof(inner));
			if (rc < 0) {
				frog_mark("rom zip fail err=%d", rc);
				return rc;
			}
			ext = strrchr(inner, '.');
			snprintf(tmp_rom_path, sizeof(tmp_rom_path), "%s/rom%s",
				FROG_TMP_ROM_DIR, ext ? ext : "");
			game->path = tmp_rom_path; /* virtual: never written */
			game->data = rom_map;
			game->size = rom_map_size;
			frog_rom_identity(rom_map, rom_map_size, rom_size, rom_crc);
			frog_mark("rom zip inner=\"%s\" bytes=%zu mode=memory", inner,
				rom_map_size);
			return 0;
		}
		{
			int on_sd = 0;

			/* tmp_rom_path is known only once content_extract has
			 * chosen RAM or SD; a partial file a signal leaves is
			 * in RAM (the launcher or frogbench-run empties
			 * /tmp/frog2000 when the player returns) or removed by
			 * the next player start (content_prepare) */
			tmp_rom_set = 0;
			rc = content_extract(arg_rom, sysinfo->zip_exts, tmp_rom_path,
				sizeof(tmp_rom_path), inner, sizeof(inner), &on_sd);
			tmp_rom_set = tmp_rom_path[0] != 0;
			tmp_rom_on_sd = on_sd;
			if (rc == 0 && (frog_rom_identity_file(tmp_rom_path, rom_size,
					rom_crc) < 0 || !*rom_size))
				rc = -EINVAL;
			if (rc < 0) {
				frog_mark("rom zip fail err=%d", rc);
				return rc;
			}
			game->path = tmp_rom_path;
			frog_mark("rom zip inner=\"%s\" path=%s mode=file", inner,
				tmp_rom_path);
		}
		return 0;
	}
	game->path = arg_rom;
	if (!info->need_fullpath) {
		rc = content_read(arg_rom, &rom_map, &rom_map_size);
		if (rc < 0)
			return rc;
		game->data = rom_map;
		game->size = rom_map_size;
		frog_rom_identity(rom_map, rom_map_size, rom_size, rom_crc);
		return 0;
	}
	if (frog_rom_identity_file(arg_rom, rom_size, rom_crc) < 0)
		return -errno ? -errno : -EIO;
	/* An empty file is no ROM (content.c rejects it for memory cores;
	 * gpSP would accept it and jump into it). */
	return *rom_size ? 0 : -EINVAL;
}

/* docs/design.md §6.9 padded geometry by system. */
static void setup_geometry(void)
{
	/* Bench mode keeps the padded layout: it times the real present. */
	pad_geometry = 0;
	if (sys_id == FROG_SYS_GB || sys_id == FROG_SYS_GBC) {
		pad_geometry = 1;
		pad_w = 192;
		pad_h = 144;
		pad_x = 16;
		pad_y = 0;
	} else if (sys_id == FROG_SYS_GBA) {
		pad_geometry = 2;
		pad_w = 240;
		pad_h = 180;
		pad_x = 0;
		pad_y = 10;
	}
}

static int cmp_double(const void *a, const void *b)
{
	double x = *(const double *)a, y = *(const double *)b;

	return (x > y) - (x < y);
}

/* §6.10: frogbench-compatible report. */
/* How many of the sorted frame times are over us.  Not inlined: main()'s
 * stack frame, see clear_core_open_caches(). */
static __attribute__((noinline)) unsigned bench_over(const double *ft, unsigned frames, double us)
{
	unsigned n = 0;

	while (n < frames && ft[frames - 1u - n] > us)
		n++;
	return n;
}

static void bench_report(const struct retro_system_info *info,
	const struct retro_system_av_info *av, const struct retro_game_info *game,
	double *ft, double t_all, double hash_total)
{
	unsigned frames = bench_frames;

	printf("core=%s %s\n", info->library_name, info->library_version);
	printf("rom=%s size=%zu fps_target=%.3f geometry=%ux%u\n", arg_rom,
		game->size, av->timing.fps, bench_last_w, bench_last_h);
	printf("warmup=%u frames=%u audio_frames=%llu\n", bench_warmup, frames,
		(unsigned long long)bench_audio_frames);
	printf("hash=v2 video_hash=%016llx audio_hash=%016llx\n",
		(unsigned long long)bench_video_hash,
		(unsigned long long)bench_audio_hash);
	if (frames) {
		double mean = t_all / frames;
		qsort(ft, frames, sizeof(*ft), cmp_double);
		printf("frame_us mean=%.1f p50=%.1f p90=%.1f p99=%.1f max=%.1f "
			"over_16690=%u over_20000=%u\n",
			mean, ft[frames / 2], ft[frames * 9 / 10],
			ft[frames * 99 / 100], ft[frames - 1],
			bench_over(ft, frames, 16690.0), bench_over(ft, frames, 20000.0));
		printf("uncapped_fps=%.2f realtime_pct=%.1f\n", 1e6 / mean,
			100.0 * (1e6 / mean) / av->timing.fps);
		printf("excluded_hash_us_per_frame=%.1f\n", hash_total / frames);
		printf("player_split run_us=%.1f present_us=%.1f audio_us=%.1f\n",
			(double)run_us_total / frames,
			(double)present_us_total / frames,
			(double)audio_us_total / frames);
		/* docs/design.md §6.11 "Cost": counters of the whole job (warm-up
		 * included except avoided): GE syncs the staging needed,
		 * frames whose previous page was still unstaged when the next
		 * was chosen, commits, latch timeouts, and the uncached GMA
		 * register reads and clock reads of the per-frame flip calls.
		 * No clock is read for this, so present_us is measured as on
		 * earlier cards. */
		{
			struct frog_flip_stats fst;

			frog_flip_get_stats(&fst);
			printf("player_flip on=%d syncs=%u avoided=%u commits=%u "
				"latch_timeouts=%u gma_reads=%u clock_reads=%u\n",
				flip_state > 0, flip_settle_syncs, flip_bench_avoided,
				fst.commits, fst.latch_timeouts, fst.gma_reads,
				fst.clock_reads);
		}
	}
	/* docs/design.md §3.1: underruns are part of the bench output.  Bench mode
	 * resamples but never writes ALSA (§6.10), so it cannot underrun: the
	 * count is not applicable here; the speed marker of normal play has
	 * the real one. */
	printf("underruns=n/a\n");
	if (frogcore_stats) {
		const char *stats = frogcore_stats();

		if (stats)
			printf("core_stats %s\n", stats);
	}
	fflush(stdout);
}

/* Game start (docs/design.md §6.11 "Screen modes"): no offer, no setting, nothing
 * read from or written to the card but the kill switches and Follow's three
 * files (frog2000-tear-off, frog2000-tear-flip, frog2000-tear-trim).  Every game
 * asks for Smooth; it is entered (and checked) once the flips open, and the
 * only fallback is Stock: bench mode, a kill switch (frog_screen_forced:
 * off, noflip, safe = L+R at this power-on, broken, fallback), no GE, or a
 * failed check at the entry. */
static void screen_start(void)
{
	const char *why = bench_mode ? "bench" : frog_screen_forced();

	if (!why && !host.ge)
		why = "noge";
	if (why) {
		frog_mark("player screen stock reason=%s", why);
		return;
	}
	screen_want = FROG_SCREEN_SMOOTH;
	frog_screen_follow_want(access(FROG_TEAR_OFF_FLAG, F_OK) != 0,
		access(FROG_TEAR_FLIP_FLAG, F_OK) == 0);
	tear_now = frog_screen_trim_file();
	frog_screen_follow_trim(tear_now);
	frog_mark("player screen auto mode=%s", frog_screen_key(screen_want));
}

int main(int argc, char **argv)
{
	struct retro_system_info info;
	struct retro_system_av_info av;
	struct retro_game_info game = { 0 };
	struct timespec deadline;
	long frame_ns;
	struct sigaction fault_action;
	int load_ok;
	uint32_t rom_size = 0, rom_crc = 0;
	double *bench_ft = NULL, bench_t_all = 0.0, bench_cb_start = 0.0;
	uint64_t bench_t0 = 0;

	log_kmsg("entry\n");
	retained_stage("frontend-entry", 1);
	core_watchdog_kmsg_fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	(void)signal(SIGALRM, core_load_timeout_signal);
	memset(&fault_action, 0, sizeof(fault_action));
	fault_action.sa_sigaction = fault_signal;
	fault_action.sa_flags = SA_SIGINFO;
	sigemptyset(&fault_action.sa_mask);
	(void)sigaction(SIGILL, &fault_action, NULL);
	(void)sigaction(SIGBUS, &fault_action, NULL);
	(void)sigaction(SIGSEGV, &fault_action, NULL);
	if (parse_args(argc, argv) < 0) {
		usage();
		frog_mark("player exit status=%d reason=args", FROG_EXIT_INITFAIL);
		return FROG_EXIT_INITFAIL;
	}
#ifdef FROG_HOST
	host_io_init(bench_mode);
#endif
	frog_mark("player start core=%s sys=%s rom=\"%s\" bench=%u", FROG_CORE_ID,
		sysinfo->id, arg_rom, bench_mode);
	(void)frog_mkdirs(FROG_CORE_TMP_DIR);
#ifdef FROG_SUPERFX
	superfx_start(fault_signal, core_load_timeout_signal);
#endif
	if (open_platform() < 0) {
		log_kmsg("platform open failed\n");
		perror("frog2000-player: platform");
		close_platform();
		frog_mark("player exit status=%d reason=platform", FROG_EXIT_INITFAIL);
		return FROG_EXIT_INITFAIL;
	}
	if (!bench_mode) {
		(void)frog_pad_open();
		frog_chord_reset(&chord);
		frog_batt_init(&batt, arg_batt > 0 ? (uint32_t)arg_batt : 0u);
		frog_badge_reset(&badge);
	}
	screen_start();
	host.system_dir = FROG_SYSBIOS_DIR;
	host.save_dir = FROG_CORE_TMP_DIR;
	log_kmsg("platform ready\n");
	retained_stage("frontend-platform", 2);
	retro_set_environment(environment);
	retro_set_video_refresh(video);
#ifdef FROG_HOST
	retro_set_audio_sample(host_audio_sample);
	retro_set_audio_sample_batch(host_audio_batch);
#else
	retro_set_audio_sample(bench_mode ? bench_audio_sample : audio_sample);
	retro_set_audio_sample_batch(bench_mode ? bench_audio_batch :
		audio_batch);
#endif
	retro_set_input_poll(input_poll);
	retro_set_input_state(input_state);
	/* This is a process-open operation, never a per-frame operation.  Keep it
	 * after the platform mappings exist so every private core mapping is
	 * covered, but before retro_init can execute hot translated code. */
	clear_core_open_caches();
	frog_oom_install(frog_player_nomem);
	content_prepare(bench_mode, content_rom_size(arg_rom, sysinfo->zip_exts));
	if (retro_api_version() != RETRO_API_VERSION) {
		fprintf(stderr, "frog2000-player: incompatible libretro API\n");
		close_platform();
		return FROG_EXIT_INITFAIL;
	}
	memset(&info, 0, sizeof(info));
	retro_get_system_info(&info);
	log_kmsg("core init begin\n");
	retained_stage("frontend-core-begin", 3);
	core_watchdog_stage = 1;
	(void)alarm(CORE_INIT_TIMEOUT_SECONDS);
	content_alloc_watch(1); /* off for our own ROM buffer (load_rom) */
	retro_init();
	content_alloc_watch(0);
	(void)alarm(0);
	core_watchdog_stage = 0;
	log_kmsg("core init complete\n");
	retained_stage("frontend-core-done", 4);
	load_ok = load_rom(&info, &game, &rom_size, &rom_crc);
	content_mem_mark(load_ok < 0 ? "rom-failed" : "rom", bench_mode);
	if (load_ok == -ENOMEM)
		frog_player_nomem();
	if (load_ok < 0) {
		log_kmsg("ROM read failed\n");
		fprintf(stderr, "frog2000-player: cannot read %s\n", arg_rom);
		frog_mark("player exit status=%d reason=rom", FROG_EXIT_LOADFAIL);
		retro_deinit();
		close_platform();
		unlink_tmp_rom();
		return FROG_EXIT_LOADFAIL;
	}
	frog_sram_rom(sys_id, rom_map, rom_map_size);
	log_kmsg("ROM load begin\n");
	retained_stage("frontend-rom-begin", 5);
	loading_game = 1;
	core_watchdog_stage = 2;
	(void)alarm(CORE_LOAD_TIMEOUT_SECONDS);
	errno = 0;
	content_alloc_watch(1); /* until the first frame has run */
	load_ok = retro_load_game(&game);
	(void)alarm(0);
	core_watchdog_stage = 0;
	if (!load_ok && (errno == ENOMEM || content_alloc_failed(NULL))) {
		/* the core's own copy of the ROM did not fit (a failed malloc or
		 * mmap leaves ENOMEM and is recorded by content.c; a C++ core's
		 * bad_alloc ends in oom.cpp) */
		content_mem_mark("load-nomem", bench_mode);
		frog_player_nomem();
	}
	if (!load_ok) {
		loading_game = 0;
		log_kmsg("core rejected game\n");
		fprintf(stderr, "frog2000-player: core rejected %s\n", arg_rom);
		log_refused(rom_crc);
		frog_mark("player exit status=%d reason=load", FROG_EXIT_LOADFAIL);
		retro_deinit();
		close_platform();
		unlink_tmp_rom();
		content_release(rom_map, rom_map_size);
		return FROG_EXIT_LOADFAIL;
	}
	loading_game = 0;
	/* Gambatte, QuickNES, the Genesis and the Super NES core copy the ROM in
	 * retro_load_game (MemPtrs, Nes_Cart, room, rom_room): our copy can go now. */
	content_release(rom_map, rom_map_size);
	rom_map = NULL;
	game.data = NULL;
	/* A path core has read its RAM copy (gpSP keeps it open and its pages
	 * go when it closes it): unlink it now rather than at exit.  The SD
	 * fallback stays until exit: an unlinked open file on FAT would leave
	 * lost clusters after a power cut. */
	if (tmp_rom_set && !tmp_rom_on_sd && info.need_fullpath) {
		unlink_tmp_rom();
		tmp_rom_set = 0;
	}
	content_mem_mark("loaded", bench_mode);
	log_kmsg("ROM load complete\n");
	retained_stage("frontend-rom-done", 6);
	retro_get_system_av_info(&av);
	setup_geometry();
	/* State container identity: every field (lane finding b). */
	memset(&state_id, 0, sizeof(state_id));
	state_id.kind = FROG_AB_KIND_STATE;
	state_id.system = (uint32_t)sys_id;
	state_id.core_abi = FROG_CORE_ABI;
	snprintf(state_id.core, sizeof(state_id.core), "%s", sysinfo->save_core);
	state_id.rom_size = rom_size;
	state_id.rom_crc = rom_crc;
	snprintf(state_id.name, sizeof(state_id.name), "%s", arg_name);
	if (!bench_mode) {
		size_t size = retro_serialize_size();

		/* Allocated once now; grown only if a later state is larger. */
		if (size)
			(void)state_buffer(size);
		state_pictures_open();
		(void)frog_sram_open(sys_id, arg_key, arg_rom, &state_id);
		if (live_s)
			frog_sram_divert(FROG_TMP_ROM_DIR "/live.sav");
	}
	if (bench_state) {
		/* states.fbench: the gameplay state, read as Load State
		 * reads it, before the warm-up (frogbench --state's twin). */
		size_t size = retro_serialize_size(), len = 0;
		uint64_t seq = 0;
		int rc = state_buffer(size ? size : 1);

		if (!rc)
			rc = frog_ab_read(bench_state, &state_id, state_buf, state_cap, &len, &seq);
		if (rc == -ENOBUFS && len > state_cap && state_buffer(len) == 0)
			rc = frog_ab_read(bench_state, &state_id, state_buf, state_cap, &len, &seq);
		if (!rc && !retro_unserialize(state_buf, len))
			rc = -EINVAL;
		if (rc < 0) {
			printf("--bench-state %s: load failed err=%d\n", bench_state, rc);
			fflush(stdout); /* player_exit ends with _exit */
			frog_mark("player exit status=%d reason=bench-state err=%d",
				FROG_EXIT_INITFAIL, rc);
			player_exit(&game, FROG_EXIT_INITFAIL);
		}
		printf("state=%s seq=%llu bytes=%zu\n", bench_state, (unsigned long long)seq, len);
	}
	host.fps = av.timing.fps > 1.0 ? av.timing.fps : 60.0;
	host.audio_rate = av.timing.sample_rate > 1.0 ?
		(unsigned)av.timing.sample_rate : 32000u;
	snd_stats.rom_crc = rom_crc;
	snd_stats.t0_us = monotonic_us();
	if (open_audio() < 0) /* writes the health log's G line (docs/design.md §6.5) */
		log_kmsg("ALSA unavailable; audio disabled\n");
	frame_ns = (long)(1000000000.0 / host.fps);
	clock_gettime(CLOCK_MONOTONIC, &deadline);
	sf2000_pacer_init(&pacer, frame_ns, &deadline);
	{
		char details[96];

		snprintf(details, sizeof(details),
			"timing frame_ns=%ld audio_core_hz=%u audio_output_hz=%u\n",
			frame_ns, host.audio_rate, host.audio_resample_rate);
		log_kmsg(details);
	}
	frog_mark("player running fps=%.3f geometry=%ux%u pad=%d audio_hz=%u",
		host.fps, av.geometry.base_width, av.geometry.base_height,
		pad_geometry, host.audio_resample_rate);
	retained_stage("frontend-run", 7);
	if (bench_mode && bench_frames) {
		bench_ft = malloc(bench_frames * sizeof(*bench_ft));
		if (!bench_ft) {
			frog_mark("player exit status=%d reason=bench-alloc",
				FROG_EXIT_INITFAIL);
			player_exit(&game, FROG_EXIT_INITFAIL);
		}
	}
	signal(SIGINT, stop_signal);
	signal(SIGTERM, stop_signal);
	batt_edges = 0;
	while (!stopping) {
		struct timespec now;
		uint64_t now_us = 0;

		if (frame_no % HANG_REARM_FRAMES == 0)
			hang_arm();
		if (bench_mode) {
			if (frame_no == bench_warmup) {
				bench_t0 = monotonic_us();
				bench_cb_start = bench_cb_us;
			}
			core_pad = bench_pad(bench_frame_no);
			av_skip = 0;
		} else {
			now_us = monotonic_us();
			if (live_s && live_step(now_us))
				break;
			/* Kept until frog_sram_frame has seen them (a frame
			 * that opens pause does not get there). */
			batt_edges |= battery_frame(now_us);
			if (input_frame()) {
				/* The chord frame is not run (docs/design.md §6.4). */
				if (run_pause() == PAUSE_QUIT) {
					snd_log_stop("quit");
					break;
				}
				continue;
			}
			/* docs/design.md §6.8: skip rendering after a frame that ended more
			 * than 1/4 frame late, at most 2 frames in a row. */
			if (sf2000_pacer_last_late_ns(&pacer) >
					(uint64_t)pacer.frame_ns / 4u && skip_run < 2u) {
				av_skip = 1;
				skip_run++;
				speed_skipped++;
			} else {
				av_skip = 0;
				skip_run = 0;
			}
		}
#ifdef FROG_HOST
		host_frame_begin(frame_no);
		host_read_mask = 0;
#endif
		{
			uint64_t t0 = bench_mode ? monotonic_us() : 0;
			double cb0 = bench_cb_us;

			retro_run();
			if (bench_mode && frame_no >= bench_warmup) {
				uint64_t t1 = monotonic_us();

				bench_ft[frame_no - bench_warmup] =
					(double)(t1 - t0) - (bench_cb_us - cb0);
				run_us_total += t1 - t0;
			}
		}
		frame_no++;
		bench_frame_no++;
		if (frame_no == 1) {
			/* the game runs: failed mappings so far were tolerated
			 * (gpSP's gamepak buffers), and a later crash is a crash */
			size_t first = 0;
			int tolerated = content_alloc_watch_close(&first);

			if (tolerated) {
				frog_mark("player core allocations failed=%d first_bytes=%zu tolerated",
					  tolerated, first);
				if (bench_mode)
					fprintf(stderr, "# player core allocations failed=%d first_bytes=%zu "
						"tolerated\n", tolerated, first);
			}
		}
#ifdef FROG_HOST
		host_frame_log(frame_no - 1u, pad_phys, core_pad, host_read_mask,
			av_skip, host.ge ? interval_ge_stage_frames : 0u,
			interval_buffered_frames);
#endif
		if (bench_mode) {
			if (frame_no >= (uint64_t)bench_warmup + bench_frames) {
				double hash_total = bench_cb_us - bench_cb_start;

				bench_t_all = (double)(monotonic_us() - bench_t0) -
					hash_total;
				(void)alarm(0);
				bench_report(&info, &av, &game, bench_ft, bench_t_all,
					hash_total);
				frog_mark("player exit status=0 reason=bench");
				player_exit(&game, FROG_EXIT_OK);
			}
			/* §6.10: pacing uncapped. */
			sf2000_pacer_invalidate(&pacer);
			continue;
		}
		audio_refill_sustain();
		frog_sram_frame(frame_no, monotonic_us(), cutoff_now(),
			batt_edges);
		batt_edges = 0;
		if (pic_busy)
			picture_frame();
		if (frame_no % 600u == 0)
			frog_mark("speed skipped=%u late=%u underruns=%u sustain=%u "
				"sustained=%u",
				speed_skipped, speed_late, audio_metrics.xruns,
				audio_metrics.sustain_events, audio_metrics.sustained);
		(void)clock_gettime(CLOCK_MONOTONIC, &now);
		work_note(&now, now_us);
		if (frog_screen_follow_on()) {
			follow_step(&now);
		} else if (sf2000_pacer_step(&pacer, &now, &deadline)) {
			/* Idle time: stage the frame now, not at the next
			 * present (docs/design.md §6.11).  In Smooth (paced queue) a
			 * frame still waiting for the latch is committed at
			 * the wake. */
			flip_settle();
			(void)clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME,
				&deadline, NULL);
			if (frog_screen_mode() != FROG_SCREEN_STOCK) {
				if (flip_settle())
					flip_deadline_commits++;
				if (frog_screen_poll())
					pacer_place(); /* re-arm overdue */
			}
		}
		if (sf2000_pacer_last_late_ns(&pacer))
			speed_late++;
	}
	/* Quit Game (or SIGTERM): flush SRAM synchronously, never at CUTOFF.
	 * The flush runs under a fresh hang watchdog (a wedged SD must not
	 * keep the launcher waiting forever; the A/B container keeps the
	 * previous half valid). */
	if (!bench_mode) {
		battery_flush("quit");
		picture_log("quit");
	}
	(void)alarm(0);
	frog_mark("quit");
	player_exit(&game, FROG_EXIT_OK);
	return FROG_EXIT_OK;
}
