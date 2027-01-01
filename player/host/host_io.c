/* SPDX-License-Identifier: MIT
 *
 * host_io.c: FROG_HOST stand-ins for the player's device files and clock
 * (see host_io.h).  Built only into the qemu-user test player.
 */
#define _GNU_SOURCE
#define FROG_HOST_IO_IMPL
#include "host_io.h"
#include "../hashv2.h"
#include "frog_batt.h"
#include "frog_pad.h"
#include "frog_hw.h"

#include <errno.h>
#include <libretro.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sound/asound.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define HOST_FB_W 320u
#define HOST_FB_H 240u
/* Without the pacing model DELAY reports the player's queue target
 * (FROG_RC_TARGET_MS, 176 ms) at the stream's rate: no rate correction. */
#define HOST_DELAY_TARGET_MS 176u

static uint16_t host_fb[HOST_FB_W * HOST_FB_H] __attribute__((aligned(64)));
static unsigned fb_w = HOST_FB_W, fb_h = HOST_FB_H;
static int fb_fd = -1, pcm_fd = -1, wav_fd = -1, log_fd = -1, raw_fd = -1;
static unsigned long long raw_frames; /* written to $FROG_HOST_RAW */
static unsigned pcm_rate = 32000, pcm_channels = 1;
static int pcm_state;          /* 0 setup, 1 prepared, 2 running */
static unsigned pcm_bad_writes; /* writes refused in setup */
static uint32_t wav_bytes;
static int kmsg_resolved;
static char kmsg_path[512];
static int clock_virtual = 1;
static uint64_t vnow_ns = 1000ull * 1000000000ull; /* starts at 1000 s */
static long long late_from = -1, late_to = -1, late_us;
static long long fault_frame = -1, hang_frame = -1, stop_frame = -1;
static uint64_t cur_frame;
static uint64_t pad_scans, pad_last_scan;
static int in_frame, src_ppm;
static long long pause_cost_us; /* $FROG_HOST_PAUSE_COST_US */
static int cost_mode; /* FROG_HOST_COST: no per-frame host hashing */
/* FROG_HOST_PACE=<file>: the pacing model (test/pace.py).  Each line of the
 * file is "<render_us> <skip_us>", the wall time of one frame when it is
 * rendered and when it is render-skipped (docs/design.md §6.8); the lines are used
 * in turn, cycled.  After each frame the virtual clock advances by that
 * cost, and the PCM stand-in becomes a DMA ring drained at the sink rate in
 * virtual time: SNDRV_PCM_IOCTL_DELAY reports what is left, a write that
 * finds it empty counts an underrun and the starved frames.  Every
 * $FROG_HOST_PACE_REPORT frames (default 600) one cumulative line goes to
 * stderr: "pace f= rendered= skipped= virt_us= written= underruns=
 * starved= min_delay=" (min_delay: the lowest DELAY read in that window). */
#define PACE_MAX 65536u
static uint32_t *pace_cost;       /* render_us, skip_us pairs */
static unsigned pace_n;
static uint64_t pace_frames, pace_rendered, pace_skipped, pace_report = 600;
static uint64_t pace_t0_ns, pace_written, pace_starved;
static unsigned pace_underruns;
static long long pace_min_delay = -1;
static long long pace_delay(void);
/* FROG_HOST_PCM_STALL=<at_ms>:<len_ms>[:<every_ms>:<count>] (with the
 * pacing model): the ring's pointer stands still for len_ms from at_ms after
 * the first write (the QEMU snd-variant frozen-at-ms fault), count times
 * every every_ms; each time it moves again the driver's `health` stand-in
 * ($FROG_HOST_SND_SYS/.../health) reports one more repair (reinit=n).  In
 * the second half of each stall one DELAY reading is a fifth of the truth
 * (seen in the QEMU model, s15 frozen-at-ms).  ratectl.py
 * `repair`. */
static uint64_t stall_at_ns, stall_len_ns, stall_every_ns;
static unsigned stall_count, stall_reported;
static uint64_t stall_glitched;
static unsigned hang_s = 5;
static char fb_dir[512];
static char ppm_spec[1024];
static unsigned pause_shots;
static uint64_t frame_vhash, frame_ahash;
static unsigned frame_video_calls;
static char batt_at[256]; /* $FROG_HOST_BATT_AT: "<frame>:<raw>,..." */
static char batt_scan[256]; /* $FROG_HOST_BATT_SCAN: "<scan>:<raw>,..." */
static char sram_poke[1024]; /* $FROG_HOST_SRAM_POKE: "<from>[-<to>]:<offset>,..." */
static long long kill_frame = -1;

static int ppm_wanted(uint64_t f);

static void resolve_kmsg(void)
{
	const char *p = getenv("FROG_HOST_KMSG");

	if (p && strlen(p) < sizeof(kmsg_path))
		strcpy(kmsg_path, p);
	else
		strcpy(kmsg_path, "/dev/null");
	kmsg_resolved = 1;
}

int host_open(const char *path, int flags, ...)
{
	mode_t mode = 0;

	if (flags & O_CREAT) {
		va_list ap;

		va_start(ap, flags);
		mode = (mode_t)va_arg(ap, int);
		va_end(ap);
	}
	if (!strcmp(path, "/dev/kmsg")) {
		/* First call comes from main() (not a signal handler). */
		if (!kmsg_resolved)
			resolve_kmsg();
		return open(kmsg_path, O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
	}
	if (!strcmp(path, "/dev/fb0")) {
		if (getenv("FROG_HOST_NO_FB")) {
			errno = ENOENT; /* platform init failure */
			return -1;
		}
		fb_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
		return fb_fd;
	}
	if (!strcmp(path, "/dev/snd/pcmC0D0p")) {
		if (getenv("FROG_HOST_NO_AUDIO")) {
			errno = ENOENT;
			return -1;
		}
		pcm_fd = open("/dev/null", O_RDWR | O_CLOEXEC);
		return pcm_fd;
	}
	return open(path, flags, mode);
}

static void wav_header(void)
{
	uint8_t h[44];
	uint32_t byte_rate = pcm_rate * pcm_channels * 2u;

	if (wav_fd < 0)
		return;
	memcpy(h, "RIFF", 4);
	h[4] = (uint8_t)(36 + wav_bytes);
	h[5] = (uint8_t)((36 + wav_bytes) >> 8);
	h[6] = (uint8_t)((36 + wav_bytes) >> 16);
	h[7] = (uint8_t)((36 + wav_bytes) >> 24);
	memcpy(h + 8, "WAVEfmt ", 8);
	h[16] = 16; h[17] = 0; h[18] = 0; h[19] = 0;
	h[20] = 1; h[21] = 0;
	h[22] = (uint8_t)pcm_channels; h[23] = 0;
	h[24] = (uint8_t)pcm_rate; h[25] = (uint8_t)(pcm_rate >> 8);
	h[26] = (uint8_t)(pcm_rate >> 16); h[27] = (uint8_t)(pcm_rate >> 24);
	h[28] = (uint8_t)byte_rate; h[29] = (uint8_t)(byte_rate >> 8);
	h[30] = (uint8_t)(byte_rate >> 16); h[31] = (uint8_t)(byte_rate >> 24);
	h[32] = (uint8_t)(pcm_channels * 2u); h[33] = 0;
	h[34] = 16; h[35] = 0;
	memcpy(h + 36, "data", 4);
	h[40] = (uint8_t)wav_bytes; h[41] = (uint8_t)(wav_bytes >> 8);
	h[42] = (uint8_t)(wav_bytes >> 16); h[43] = (uint8_t)(wav_bytes >> 24);
	if (pwrite(wav_fd, h, sizeof(h), 0) != (ssize_t)sizeof(h)) {
		/* best effort */
	}
}

int host_close(int fd)
{
	if (fd >= 0 && fd == fb_fd)
		fb_fd = -1;
	if (fd >= 0 && fd == pcm_fd)
		pcm_fd = -1;
	return close(fd);
}

int host_ioctl(int fd, unsigned long request, ...)
{
	va_list ap;
	void *arg;

	va_start(ap, request);
	arg = va_arg(ap, void *);
	va_end(ap);
	if (fd >= 0 && fd == fb_fd) {
		if (request == FBIOGET_FSCREENINFO) {
			struct fb_fix_screeninfo *fix = arg;

			memset(fix, 0, sizeof(*fix));
			fix->smem_start = (unsigned long)(uintptr_t)host_fb;
			fix->smem_len = fb_w * fb_h * 2u;
			fix->line_length = fb_w * 2u;
			return 0;
		}
		if (request == FBIOGET_VSCREENINFO) {
			struct fb_var_screeninfo *var = arg;

			memset(var, 0, sizeof(*var));
			var->xres = var->xres_virtual = fb_w;
			var->yres = var->yres_virtual = fb_h;
			var->bits_per_pixel = 16;
			return 0;
		}
		errno = ENOTTY;
		return -1;
	}
	if (fd >= 0 && fd == pcm_fd) {
		/* the ALSA stream states the player depends on: data is
		 * accepted only after PREPARE (until DROP); see host_write */
		if (request == SNDRV_PCM_IOCTL_PREPARE) {
			pcm_state = 1;
			/* PREPARE discards what the ring held (pacing model) */
			if (pace_n && pace_t0_ns)
				pace_written -= (uint64_t)pace_delay();
		}
		else if (request == SNDRV_PCM_IOCTL_START) {
			/* FROG_HOST_PCM_START_FAIL=n: the first n STARTs fail
			 * (EIO; the stream stays PREPARED) */
			static long fails = -1;

			if (fails < 0)
				fails = getenv("FROG_HOST_PCM_START_FAIL") ?
					atol(getenv("FROG_HOST_PCM_START_FAIL")) : 0;
			if (fails > 0) {
				fails--;
				errno = EIO;
				return -1;
			}
			pcm_state = pcm_state ? 2 : 0;
		}
		else if (request == SNDRV_PCM_IOCTL_DROP || request == SNDRV_PCM_IOCTL_HW_PARAMS)
			pcm_state = 0;
		if (request == SNDRV_PCM_IOCTL_HW_PARAMS) {
			struct snd_pcm_hw_params *p = arg;
			const struct snd_interval *ch = &p->intervals[
				SNDRV_PCM_HW_PARAM_CHANNELS - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];
			const struct snd_interval *rate = &p->intervals[
				SNDRV_PCM_HW_PARAM_RATE - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];

			if (ch->min != 1) {
				errno = EINVAL; /* the SF2000 DAC is mono */
				return -1;
			}
			pcm_channels = 1;
			pcm_rate = rate->min;
			if (wav_fd < 0 && getenv("FROG_HOST_WAV")) {
				wav_fd = open(getenv("FROG_HOST_WAV"),
					O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
				wav_bytes = 0;
				wav_header();
			}
			return 0;
		}
		if (request == SNDRV_PCM_IOCTL_DELAY) {
			long long d = pace_delay();

			/* in the second half of each stall one reading comes back
			 * far too low (the QEMU frozen fault's pointer does that
			 * once while the driver rebuilds the stream) */
			if (stall_len_ns && pace_t0_ns) {
				uint64_t el = vnow_ns - pace_t0_ns;
				unsigned i;

				for (i = 0; i < stall_count && i < 64; i++) {
					uint64_t at = stall_at_ns + (uint64_t)i * stall_every_ns;

					if (el > at + stall_len_ns / 2 && el < at + stall_len_ns &&
					    !(stall_glitched & (1ull << i))) {
						stall_glitched |= 1ull << i;
						d /= 5;
					}
				}
			}
			*(snd_pcm_sframes_t *)arg = (snd_pcm_sframes_t)d;
			return 0;
		}
		return 0; /* SW_PARAMS, PREPARE, DROP */
	}
	return ioctl(fd, request, arg);
}

ssize_t host_write(int fd, const void *data, size_t size)
{
	if (fd >= 0 && fd == pcm_fd) {
		if (!pcm_state) {
			/* ALSA answers EBADFD in SETUP (after DROP without
			 * PREPARE); the scenarios check for this mark */
			if (!pcm_bad_writes++)
				frog_mark("host pcm write while stopped");
			errno = EBADFD;
			return -1;
		}
		if (pace_n) {
			if (!pace_t0_ns)
				pace_t0_ns = vnow_ns;
			(void)pace_delay(); /* an empty ring restarts first */
			pace_written += size / (2u * (pcm_channels ? pcm_channels : 1u));
		}
		if (wav_fd >= 0 && size) {
			if (pwrite(wav_fd, data, size, (off_t)(44u + wav_bytes)) ==
					(ssize_t)size) {
				wav_bytes += (uint32_t)size;
				wav_header();
			}
		}
		return (ssize_t)size;
	}
	return write(fd, data, size);
}

ssize_t host_pwrite(int fd, const void *data, size_t size, off_t offset)
{
	if (fd >= 0 && fd == fb_fd) {
		if (offset < 0 || (size_t)offset > sizeof(host_fb) ||
				size > sizeof(host_fb) - (size_t)offset) {
			errno = EINVAL;
			return -1;
		}
		memcpy((uint8_t *)host_fb + offset, data, size);
		return (ssize_t)size;
	}
	return pwrite(fd, data, size, offset);
}

void *host_mmap(void *address, size_t length, int prot, int flags, int fd, off_t offset)
{
	if (fd >= 0 && fd == fb_fd)
		return length <= sizeof(host_fb) && !offset ? (void *)host_fb : MAP_FAILED;
	return mmap(address, length, prot, flags, fd, offset);
}

int host_munmap(void *address, size_t length)
{
	if (address == (void *)host_fb)
		return 0;
	return munmap(address, length);
}

/* The pacing model's DMA ring: frames written and not yet played at the
 * sink rate in virtual time.  An empty ring is an underrun (the device
 * repeats or plays silence): restart the ring at "now". */
static long long pace_delay(void)
{
	uint64_t played;
	long long delay;

	if (!pace_n || !pace_t0_ns)
		return (long long)(pcm_rate * HOST_DELAY_TARGET_MS / 1000u);
	{
		uint64_t el = vnow_ns - pace_t0_ns, sub = 0;
		unsigned i, done = 0;

		for (i = 0; stall_len_ns && i < stall_count; i++) {
			uint64_t at = stall_at_ns + (uint64_t)i * stall_every_ns;

			if (el <= at)
				break;
			sub += el - at < stall_len_ns ? el - at : stall_len_ns;
			if (el - at >= stall_len_ns)
				done++;
		}
		if (done != stall_reported) {
			const char *root = getenv("FROG_HOST_SND_SYS");
			char path[512];
			FILE *f;

			stall_reported = done;
			snprintf(path, sizeof(path), "%s/module/snd_sf2000/parameters/health",
				 root ? root : "");
			f = root ? fopen(path, "w") : NULL;
			if (f) {
				fprintf(f, "cfg=standard rung=0 floor=0 state=running level=3 "
					"rate=%u starts=1 reinit=%u rungup=0 last=frozen\n",
					pcm_rate, done);
				fclose(f);
			}
		}
		played = (el - sub) * pcm_rate / 1000000000ull;
	}
	delay = (long long)pace_written - (long long)played;
	if (delay < 0) {
		pace_underruns++;
		pace_starved += (uint64_t)(-delay);
		pace_written = played;
		delay = 0;
	}
	if (pace_min_delay < 0 || delay < pace_min_delay)
		pace_min_delay = delay;
	return delay;
}

int host_clock_gettime(clockid_t clock, struct timespec *ts)
{
	if (clock == CLOCK_MONOTONIC && clock_virtual) {
		ts->tv_sec = (time_t)(vnow_ns / 1000000000ull);
		ts->tv_nsec = (long)(vnow_ns % 1000000000ull);
		return 0;
	}
	return clock_gettime(clock, ts);
}

int host_clock_nanosleep(clockid_t clock, int flags, const struct timespec *request,
			 struct timespec *remain)
{
	if (clock == CLOCK_MONOTONIC && clock_virtual) {
		uint64_t t = (uint64_t)request->tv_sec * 1000000000ull +
			(uint64_t)request->tv_nsec;

		if (flags & TIMER_ABSTIME) {
			if (t > vnow_ns)
				vnow_ns = t;
		} else {
			vnow_ns += t;
		}
		return 0;
	}
	return clock_nanosleep(clock, flags, request, remain);
}

static long long env_ll(const char *name, long long fallback)
{
	const char *v = getenv(name);

	return v && *v ? strtoll(v, NULL, 0) : fallback;
}

void host_io_init(int bench_mode)
{
	const char *v;

	if (!kmsg_resolved)
		resolve_kmsg();
	clock_virtual = !bench_mode;
	hang_s = (unsigned)env_ll("FROG_HOST_HANG_S", 5);
	fault_frame = env_ll("FROG_HOST_FAULT_FRAME", -1);
	hang_frame = env_ll("FROG_HOST_HANG_FRAME", -1);
	stop_frame = env_ll("FROG_HOST_STOP_FRAME", -1);
	src_ppm = getenv("FROG_HOST_SRC_PPM") != NULL;
	pause_cost_us = env_ll("FROG_HOST_PAUSE_COST_US", 0);
	cost_mode = getenv("FROG_HOST_COST") != NULL;
	v = getenv("FROG_HOST_PACE");
	if (v && *v) {
		FILE *pf = fopen(v, "r");
		unsigned r, k;

		pace_cost = pf ? calloc(PACE_MAX * 2u, sizeof(*pace_cost)) : NULL;
		while (pace_cost && pace_n < PACE_MAX &&
				fscanf(pf, "%u %u", &r, &k) == 2) {
			pace_cost[pace_n * 2u] = r;
			pace_cost[pace_n * 2u + 1u] = k;
			pace_n++;
		}
		if (pf)
			fclose(pf);
		pace_report = (uint64_t)env_ll("FROG_HOST_PACE_REPORT", 600);
	}
	v = getenv("FROG_HOST_PCM_STALL");
	if (v) {
		unsigned long long a = 0, l = 0, e = 0;
		unsigned n = 1;

		if (sscanf(v, "%llu:%llu:%llu:%u", &a, &l, &e, &n) >= 2) {
			stall_at_ns = a * 1000000ull;
			stall_len_ns = l * 1000000ull;
			stall_every_ns = e * 1000000ull;
			stall_count = e ? n : 1;
		}
	}
	v = getenv("FROG_HOST_LATE"); /* from-to:us */
	if (v && sscanf(v, "%lld-%lld:%lld", &late_from, &late_to, &late_us) != 3)
		late_from = late_to = -1;
	v = getenv("FROG_HOST_FB_DIR");
	if (v && strlen(v) < sizeof(fb_dir))
		strcpy(fb_dir, v);
	v = getenv("FROG_HOST_PPM");
	if (v && strlen(v) + 2 < sizeof(ppm_spec))
		snprintf(ppm_spec, sizeof(ppm_spec), ",%s,", v);
	v = getenv("FROG_HOST_FRAME_LOG");
	if (v)
		log_fd = open(v, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC, 0644);
	v = getenv("FROG_HOST_RAW");
	if (v)
		raw_fd = open(v, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	fb_w = (unsigned)env_ll("FROG_HOST_FB_W", HOST_FB_W);
	fb_h = (unsigned)env_ll("FROG_HOST_FB_H", HOST_FB_H);
	if (fb_w < 64 || fb_w > HOST_FB_W)
		fb_w = HOST_FB_W;
	if (fb_h < 64 || fb_h > HOST_FB_H)
		fb_h = HOST_FB_H;
	v = getenv("FROG_HOST_BATT_AT");
	if (v && strlen(v) + 2 < sizeof(batt_at))
		snprintf(batt_at, sizeof(batt_at), ",%s", v);
	v = getenv("FROG_HOST_BATT_SCAN");
	if (v && strlen(v) + 2 < sizeof(batt_scan))
		snprintf(batt_scan, sizeof(batt_scan), ",%s", v);
	v = getenv("FROG_HOST_SRAM_POKE");
	if (v && strlen(v) < sizeof(sram_poke))
		snprintf(sram_poke, sizeof(sram_poke), "%s", v);
	kill_frame = env_ll("FROG_HOST_KILL_FRAME", -1);
	v = getenv("FROG_HOST_FB_INIT"); /* the launcher's loading card stand-in */
	if (v) {
		uint16_t c = (uint16_t)strtoul(v, NULL, 0);
		unsigned i;

		for (i = 0; i < HOST_FB_W * HOST_FB_H; i++)
			host_fb[i] = c;
	}
}

unsigned host_hang_seconds(void)
{
	return hang_s ? hang_s : 5u;
}

uint32_t host_pad_scan(void)
{
	pad_last_scan = pad_scans++;
	if (batt_scan[0]) {
		char tok[32];
		const char *p;

		snprintf(tok, sizeof(tok), ",%llu:", (unsigned long long)pad_last_scan);
		p = strstr(batt_scan, tok);
		if (p)
			frog_batt_inject_raw(atoi(p + strlen(tok)), 1);
	}
	return frog_pad_scan();
}

/* $FROG_HOST_SRAM_POKE: a stand-in for a game writing its battery RAM.
 * On every frame f of each "<from>[-<to>]:<offset>" entry, SAVE_RAM byte
 * <offset> becomes (f * 37 + 1) & 0xff, so it changes on every frame of a
 * range (a game rewriting SRAM continuously) and once for a single
 * frame. */
static void sram_poke_frame(uint64_t f)
{
	const char *p = sram_poke;

	while (*p) {
		unsigned long long from, to, off;
		int n = 0;

		if (sscanf(p, "%llu-%llu:%llu%n", &from, &to, &off, &n) != 3 || !n) {
			n = 0;
			if (sscanf(p, "%llu:%llu%n", &from, &off, &n) != 2 || !n)
				return;
			to = from;
		}
		if (f >= from && f <= to) {
			uint8_t *ram = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);

			if (ram && off < retro_get_memory_size(RETRO_MEMORY_SAVE_RAM))
				ram[off] = (uint8_t)(f * 37u + 1u);
		}
		p += n;
		if (*p == ',')
			p++;
	}
}

uint32_t host_fb_phys(void)
{
	return (uint32_t)(uintptr_t)host_fb;
}

void host_frame_begin(uint64_t f)
{
	soft_ge_frame_reset();
	cur_frame = f;
	in_frame = 1;
	frame_vhash = FROG_HASHV2_BASIS;
	frame_ahash = FROG_HASHV2_BASIS;
	frame_video_calls = 0;
	if (batt_at[0]) {
		char tok[32];
		const char *p;

		snprintf(tok, sizeof(tok), ",%llu:", (unsigned long long)f);
		p = strstr(batt_at, tok);
		if (p)
			frog_batt_inject_raw(atoi(p + strlen(tok)), 1);
	}
	if (late_from >= 0 && (long long)f >= late_from && (long long)f <= late_to)
		vnow_ns += (uint64_t)late_us * 1000u;
	if (fault_frame >= 0 && (long long)f == fault_frame)
		*(volatile int *)(uintptr_t)0 = 1; /* forced SIGSEGV */
	if (stop_frame >= 0 && (long long)f == stop_frame)
		(void)raise(SIGTERM); /* the launcher's stop: this frame still runs */
	if (kill_frame >= 0 && (long long)f == kill_frame)
		(void)raise(SIGKILL); /* the power switch: nothing more is written */
	if (sram_poke[0])
		sram_poke_frame(f);
	if (hang_frame >= 0 && (long long)f == hang_frame)
		for (;;)
			__asm__ __volatile__("" ::: "memory"); /* a hung core */
}

static int ppm_wanted(uint64_t f)
{
	char tok[32];
	const char *p = ppm_spec;

	if (!fb_dir[0] || !ppm_spec[0])
		return 0;
	if (strstr(ppm_spec, ",all,"))
		return 1;
	snprintf(tok, sizeof(tok), ",%llu,", (unsigned long long)f);
	if (strstr(ppm_spec, tok))
		return 1;
	while ((p = strchr(p, ',')) != NULL) {
		unsigned long long a, b;

		p++;
		if (sscanf(p, "%llu-%llu", &a, &b) == 2 && f >= a && f <= b)
			return 1;
	}
	return 0;
}

static void write_ppm(const char *name, const uint16_t *fb, unsigned w, unsigned h,
		      unsigned stride)
{
	char path[1100];
	char head[32];
	static uint8_t row[HOST_FB_W * 3];
	unsigned x, y;
	int fd, n;

	if (w > HOST_FB_W)
		return;
	snprintf(path, sizeof(path), "%s/%s", fb_dir, name);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	n = snprintf(head, sizeof(head), "P6\n%u %u\n255\n", w, h);
	if (write(fd, head, (size_t)n) != n) {
		close(fd);
		return;
	}
	for (y = 0; y < h; y++) {
		for (x = 0; x < w; x++) {
			uint16_t p = fb[y * stride + x];
			unsigned r = (p >> 11) & 31u, g = (p >> 5) & 63u, b = p & 31u;

			row[x * 3] = (uint8_t)((r << 3) | (r >> 2));
			row[x * 3 + 1] = (uint8_t)((g << 2) | (g >> 4));
			row[x * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
		}
		if (write(fd, row, w * 3u) != (ssize_t)(w * 3u))
			break;
	}
	close(fd);
}

void host_frame_presented(const uint16_t *fb, unsigned w, unsigned h, unsigned stride,
			  uint64_t f)
{
	char name[64];

	if (!ppm_wanted(f))
		return;
	snprintf(name, sizeof(name), "frame-%06llu.ppm", (unsigned long long)f);
	write_ppm(name, fb, w, h, stride);
}

void host_pause_presented(const uint16_t *fb, unsigned w, unsigned h, unsigned stride,
			  uint64_t f)
{
	char name[64];

	if (clock_virtual && pause_cost_us > 0)
		vnow_ns += (uint64_t)pause_cost_us * 1000u;
	if (!fb_dir[0] || !strstr(ppm_spec, ",pause,"))
		return;
	snprintf(name, sizeof(name), "pause-%03u-f%06llu.ppm", pause_shots++,
		 (unsigned long long)f);
	write_ppm(name, fb, w, h, stride);
}

/* The core's callback image as PPM (RGB565, 0RGB1555 or XRGB8888). */
static void write_src_ppm(const void *data, unsigned w, unsigned h, size_t pitch,
			  unsigned format)
{
	char path[1100], head[32];
	static uint8_t row[1024 * 3];
	unsigned x, y;
	int fd, n;

	if (w > 1024)
		return;
	snprintf(path, sizeof(path), "%s/src-%06llu.ppm", fb_dir,
		 (unsigned long long)cur_frame);
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	n = snprintf(head, sizeof(head), "P6\n%u %u\n255\n", w, h);
	if (write(fd, head, (size_t)n) != n) {
		close(fd);
		return;
	}
	for (y = 0; y < h; y++) {
		const uint8_t *in = (const uint8_t *)data + y * pitch;

		for (x = 0; x < w; x++) {
			unsigned r, g, b;

			if (format == 1) { /* XRGB8888, reduced to RGB565 */
				uint32_t p = ((const uint32_t *)in)[x];

				r = (p >> 19) & 31u;
				g = (p >> 10) & 63u;
				b = (p >> 3) & 31u;
			} else if (format == 0) { /* 0RGB1555 */
				uint16_t p = ((const uint16_t *)in)[x];

				r = (p >> 10) & 31u;
				g = (p >> 5) & 31u;
				g = (g << 1) | (g >> 4);
				b = p & 31u;
			} else {
				uint16_t p = ((const uint16_t *)in)[x];

				r = (p >> 11) & 31u;
				g = (p >> 5) & 63u;
				b = p & 31u;
			}
			row[x * 3] = (uint8_t)((r << 3) | (r >> 2));
			row[x * 3 + 1] = (uint8_t)((g << 2) | (g >> 4));
			row[x * 3 + 2] = (uint8_t)((b << 3) | (b >> 2));
		}
		if (write(fd, row, w * 3u) != (ssize_t)(w * 3u))
			break;
	}
	close(fd);
}

void host_hash_video(const void *data, unsigned w, unsigned h, size_t pitch, size_t bpp,
		     unsigned format)
{
	const uint8_t *row = data;
	unsigned y;

	if (!data || cost_mode)
		return;
	frame_video_calls++;
	for (y = 0; y < h; y++, row += pitch)
		frame_vhash = frog_hash_v2(frame_vhash, row, w * bpp);
	if (src_ppm && in_frame && ppm_wanted(cur_frame))
		write_src_ppm(data, w, h, pitch, format);
}

void host_hash_audio(const int16_t *samples, size_t frames)
{
	if (cost_mode)
		return;
	frame_ahash = frog_hash_v2(frame_ahash, samples, frames * 4u);
	if (raw_fd >= 0 && write(raw_fd, samples, frames * 4u) == (ssize_t)(frames * 4u))
		raw_frames += frames;
}

void host_frame_log(uint64_t f, uint32_t phys, uint32_t core, uint32_t read, int av_skip,
		    unsigned ge_stage, unsigned buffered)
{
	char line[320];
	int n;

	if (pace_n) {
		const uint32_t *c = pace_cost + (pace_frames % pace_n) * 2u;

		vnow_ns += (uint64_t)(av_skip ? c[1] : c[0]) * 1000u;
		pace_frames++;
		if (av_skip)
			pace_skipped++;
		else
			pace_rendered++;
		if (pace_report && pace_frames % pace_report == 0)
			fprintf(stderr, "pace f=%llu rendered=%llu skipped=%llu virt_us=%llu "
				"written=%llu underruns=%u starved=%llu min_delay=%lld\n",
				(unsigned long long)pace_frames,
				(unsigned long long)pace_rendered,
				(unsigned long long)pace_skipped,
				(unsigned long long)(vnow_ns / 1000u),
				(unsigned long long)pace_written, pace_underruns,
				(unsigned long long)pace_starved, pace_min_delay);
		if (pace_report && pace_frames % pace_report == 0)
			pace_min_delay = -1; /* min_delay is per report window */
	}
	if (log_fd < 0)
		return;
	n = snprintf(line, sizeof(line),
		     "f=%llu scan=%llu phys=0x%03x core=0x%04x read=0x%04x av=%d vcalls=%u "
		     "vh=%016llx ah=%016llx stage=%u buf=%u ge=%s t=%llu raw=%llu\n",
		     (unsigned long long)f, (unsigned long long)pad_last_scan, phys, core,
		     read, av_skip ? 2 : 3,
		     frame_video_calls, (unsigned long long)frame_vhash,
		     (unsigned long long)frame_ahash, ge_stage, buffered,
		     soft_ge_frame_ops(), (unsigned long long)(vnow_ns / 1000u), raw_frames);
	if (n > 0 && write(log_fd, line, (size_t)n) != n) {
		/* best effort */
	}
}
