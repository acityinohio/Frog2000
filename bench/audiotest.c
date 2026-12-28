// SPDX-License-Identifier: GPL-2.0
/*
 * audiotest: a script-driven exerciser for the SF2000 sound driver
 * (kernel patch 0010).  A developer tool for the QEMU gates
 * (test/qemu/s18_sndmodel.py, s19_sndsurvive.py); it is built with
 * the bench tools but is not on the card's menu and nothing asks the user
 * to run it.  The on-device listening test it replaces (v6, 43 parts) is
 * gone: the sound is settled by ear with the "Sound" row of the pause menu.
 *
 *   audiotest [-] [SCRIPT]      default SCRIPT: /mnt/sd/audiotest.txt
 *
 * It behaves like a game: a stream is opened the way the player opens it
 * and fed one video frame of audio (rate / 60 frames) every 1/60 s with
 * blocking writes.  The samples carry their own position: frame n of a
 * stream is 1000 + n % 16000 (never 0), so a capture of what the board
 * played shows every missing, repeated or inserted frame.
 *
 * Script, one command per line (# starts a comment):
 *   sound NAME | level N | volume N | soft 0|1
 *                                     the driver's parameters (the first
 *                                     one sets patch 0011's test latch
 *                                     `dev`; `par` writes do not)
 *   par NAME VALUE                    any other snd_sf2000 parameter (the
 *                                     round-3 kernel's profile_test, ...)
 *   nonblock 1                        open streams O_NONBLOCK: a write
 *                                     that would block drops the rest of
 *                                     its frame instead (counted)
 *   open RATE CH [FRAMES] [boundary]  open, hw_params (buffer FRAMES,
 *                                     default 16384, 16 periods), sw_params
 *                                     (explicit start; stop at a full
 *                                     buffer, or never with "boundary"),
 *                                     PREPARE
 *   prepare | start | drop | close    the ioctls
 *   prime MS                          MS of zeros, written at once
 *   play MS [PCT]                     MS of signal, paced; PCT < 100: a
 *                                     game running slow (frames PCT % as
 *                                     often)
 *   burst MS                          MS of signal written at once
 *   quiet 1|0                         the signal of later play/burst is
 *                                     quiet programme: QUIET_BASE plus the
 *                                     frame number modulo QUIET_MOD (16 to
 *                                     143 LSB, about -47 dBFS at its peak;
 *                                     never zero), for the silence gate's
 *                                     test (s18 gm6); 0: the normal signal
 *   stall MS | sleep MS               no writes / nothing for MS
 *   spin MS                           busy for MS with interrupts off (a
 *                                     starved timer); the next play makes
 *                                     up for the time
 *   health | regs | boot | probe_pins | play_regs | dev | safe
 *   delay | stat | buddy
 *                                     one log line each: the driver's
 *                                     health, regs and boot_regs
 *                                     parameters, the stream's delay, this
 *                                     tool's write statistics,
 *                                     /proc/buddyinfo
 *   qemu 1                            allow the three commands below (they
 *                                     write registers; two of them one that
 *                                     exists only in the QEMU board model)
 *   poke ADDR VALUE                   write a 32-bit SoC register (hex,
 *                                     0x188xxxxx): the state another
 *                                     firmware could have left behind
 *   model TEXT                        the model's hostile variant
 *   mark TEXT                         a mark in the model's event log (and
 *                                     in this tool's)
 *   halt                              sleep for ever (when run in place of
 *                                     the launcher)
 * Every command logs "frog2000: audiotest ..." to the kernel log.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <sound/asound.h> /* after <time.h>: needs struct timespec */

#define SYS_MNT "/tmp/audiotest-sys"
#define PAR_REL "/module/snd_sf2000/parameters"
#define DEF_SCRIPT "/mnt/sd/audiotest.txt"
/* SND0+0xfc through KSEG1 (userspace runs in kernel mode): the QEMU
 * model's test port.  Never touched without "qemu 1". */
#define TESTPORT ((volatile uint8_t *)0xb880a0fcu)
#define SIG_BASE 1000
#define SIG_MOD 16000u
#define QUIET_BASE 16
#define QUIET_MOD 128u

static char par_dir[64];
static int kmsg = -1;
static int pcm = -1;
static unsigned rate = 44100, chans = 1, buffer_frames = 16384;
static int stop_boundary;
static int qemu_ok, nonblock, restart;
static int quiet;
static uint64_t play_next;
static uint64_t sig_n;          /* frames of signal written to this stream */
static int16_t chunk[2 * 4096];
static uint32_t count_per_us;

/* write statistics */
static unsigned st_writes, st_epipe, st_err, st_short, st_late, st_again;
static uint64_t st_frames;
static uint32_t st_wmax_us, st_late_max_us;

static void mark(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void mark(const char *fmt, ...)
{
	char line[480];
	va_list ap;
	int k, n;

	k = snprintf(line, sizeof(line), "<6>frog2000: audiotest ");
	va_start(ap, fmt);
	n = vsnprintf(line + k, sizeof(line) - (size_t)k - 1, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	n += k;
	if (n > (int)sizeof(line) - 2)
		n = (int)sizeof(line) - 2;
	line[n++] = '\n';
	if (kmsg < 0)
		kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (kmsg >= 0)
		(void)!write(kmsg, line, (size_t)n);
	else
		(void)!write(1, line + 3, (size_t)n - 3);
}

/* a long line in pieces of at most 380 bytes, cut at spaces */
static void mark_long(const char *what, const char *s)
{
	size_t len = strlen(s), off = 0;
	int part = 0;

	while (off < len) {
		size_t n = len - off;

		if (n > 200) {	/* the test harness keeps 255 bytes of a line */
			n = 200;
			while (n > 1 && s[off + n] != ' ')
				n--;
		}
		mark("%s[%d] %.*s", what, part++, (int)n, s + off);
		off += n;
		while (off < len && s[off] == ' ')
			off++;
	}
}

static uint64_t now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static void sleep_until(uint64_t t_us)
{
	struct timespec ts = { (time_t)(t_us / 1000000u), (long)(t_us % 1000000u) * 1000 };

	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
		;
}

static uint32_t cp0_count(void)
{
	uint32_t c;

	__asm__ volatile("mfc0 %0, $9" : "=r"(c));
	return c;
}

/* arch/mips/lib/mips-atomic.c, the MIPS32 R1 arch_local_irq_save() */
static uint32_t irq_save(void)
{
	uint32_t flags;

	__asm__ volatile(
		".set push\n\t.set noreorder\n\t.set noat\n\t"
		"mfc0 %0, $12\n\t"
		"ori $1, %0, 0x1f\n\t"
		"xori $1, $1, 0x1f\n\t"
		"mtc0 $1, $12\n\t"
		"ssnop\n\tssnop\n\tssnop\n\t"
		".set pop"
		: "=r"(flags) : : "$1", "memory");
	return flags;
}

static void irq_restore(uint32_t flags)
{
	__asm__ volatile(
		".set push\n\t.set noreorder\n\t.set noat\n\t"
		"mfc0 $1, $12\n\t"
		"andi %0, 1\n\t"
		"ori $1, 0x1f\n\t"
		"xori $1, 0x1f\n\t"
		"or %0, $1\n\t"
		"mtc0 %0, $12\n\t"
		"ssnop\n\tssnop\n\tssnop\n\t"
		".set pop"
		: "+r"(flags) : : "$1", "memory");
}

static void count_calibrate(void)
{
	uint64_t t0 = now_us(), t1;
	uint32_t c0 = cp0_count(), c1;

	do {
		t1 = now_us();
	} while (t1 - t0 < 5000);
	c1 = cp0_count();
	count_per_us = (uint32_t)((c1 - c0) / (uint32_t)(t1 - t0));
	if (!count_per_us)
		count_per_us = 1;
}

/* busy for ms with interrupts off: no timer, no scheduler, no syscalls */
static void spin_ms(unsigned ms)
{
	uint32_t flags, c0, want = ms * 1000u * count_per_us;

	flags = irq_save();
	c0 = cp0_count();
	while ((uint32_t)(cp0_count() - c0) < want)
		;
	irq_restore(flags);
}

static void params_init(void)
{
	struct stat st;

	snprintf(par_dir, sizeof(par_dir), "/sys%s", PAR_REL);
	if (stat(par_dir, &st)) {
		snprintf(par_dir, sizeof(par_dir), SYS_MNT "%s", PAR_REL);
		if (stat(par_dir, &st)) {
			mkdir(SYS_MNT, 0755);
			if (mount("sysfs", SYS_MNT, "sysfs", 0, ""))
				mark("error mount sysfs errno=%d", errno);
		}
	}
}

static int par_read(const char *name, char *s, size_t len)
{
	char p[128];
	ssize_t n;
	int fd;

	snprintf(p, sizeof(p), "%s/%s", par_dir, name);
	fd = open(p, O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return -1;
	n = read(fd, s, len - 1);
	close(fd);
	if (n <= 0)
		return -1;
	s[n] = 0;
	if (s[n - 1] == '\n')
		s[n - 1] = 0;
	return 0;
}

static int par_write(const char *name, const char *v)
{
	char p[128];
	int fd, ok;

	snprintf(p, sizeof(p), "%s/%s", par_dir, name);
	fd = open(p, O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	ok = write(fd, v, strlen(v)) == (ssize_t)strlen(v);
	close(fd);
	return ok ? 0 : -errno;
}

static void port_line(char kind, const char *text)
{
	if (!qemu_ok)
		return;
	*TESTPORT = (uint8_t)kind;
	*TESTPORT = ' ';
	while (*text)
		*TESTPORT = (uint8_t)*text++;
	*TESTPORT = '\n';
}

static void set_mask(struct snd_pcm_hw_params *p, unsigned n, unsigned v)
{
	struct snd_mask *m = &p->masks[n - SNDRV_PCM_HW_PARAM_FIRST_MASK];

	memset(m, 0, sizeof(*m));
	m->bits[v >> 5] = 1u << (v & 31);
}

static void set_int(struct snd_pcm_hw_params *p, unsigned n, unsigned v)
{
	struct snd_interval *i = &p->intervals[n - SNDRV_PCM_HW_PARAM_FIRST_INTERVAL];

	memset(i, 0, sizeof(*i));
	i->min = i->max = v;
	i->integer = 1;
}

static int do_sw_params(void)
{
	struct snd_pcm_sw_params sw;

	memset(&sw, 0, sizeof(sw));
	sw.tstamp_mode = SNDRV_PCM_TSTAMP_NONE;
	sw.period_step = 1;
	sw.avail_min = 1;
	sw.boundary = buffer_frames;
	while (sw.boundary * 2 <= 0x40000000u)
		sw.boundary *= 2;
	sw.start_threshold = sw.boundary;       /* explicit START, as the player */
	sw.stop_threshold = stop_boundary ? sw.boundary : buffer_frames;
	sw.proto = SNDRV_PCM_VERSION;
	return ioctl(pcm, SNDRV_PCM_IOCTL_SW_PARAMS, &sw);
}

static int do_open(void)
{
	struct snd_pcm_hw_params hw;
	unsigned i;

	if (pcm >= 0)
		close(pcm);
	pcm = open("/dev/snd/pcmC0D0p", O_WRONLY | O_CLOEXEC | (nonblock ? O_NONBLOCK : 0));
	if (pcm < 0)
		return -errno;
	memset(&hw, 0, sizeof(hw));
	for (i = 0; i < sizeof(hw.masks) / sizeof(hw.masks[0]); i++)
		memset(&hw.masks[i], 0xff, sizeof(hw.masks[i]));
	for (i = 0; i < sizeof(hw.intervals) / sizeof(hw.intervals[0]); i++)
		hw.intervals[i].max = UINT_MAX;
	hw.rmask = (1u << SNDRV_PCM_HW_PARAM_ACCESS) | (1u << SNDRV_PCM_HW_PARAM_FORMAT) |
		   (1u << SNDRV_PCM_HW_PARAM_SUBFORMAT) |
		   (1u << SNDRV_PCM_HW_PARAM_CHANNELS) | (1u << SNDRV_PCM_HW_PARAM_RATE) |
		   (1u << SNDRV_PCM_HW_PARAM_PERIOD_SIZE) |
		   (1u << SNDRV_PCM_HW_PARAM_PERIODS) |
		   (1u << SNDRV_PCM_HW_PARAM_BUFFER_SIZE);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_ACCESS, SNDRV_PCM_ACCESS_RW_INTERLEAVED);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_FORMAT, SNDRV_PCM_FORMAT_S16_LE);
	set_mask(&hw, SNDRV_PCM_HW_PARAM_SUBFORMAT, SNDRV_PCM_SUBFORMAT_STD);
	set_int(&hw, SNDRV_PCM_HW_PARAM_CHANNELS, chans);
	set_int(&hw, SNDRV_PCM_HW_PARAM_RATE, rate);
	set_int(&hw, SNDRV_PCM_HW_PARAM_PERIOD_SIZE, buffer_frames / 16);
	set_int(&hw, SNDRV_PCM_HW_PARAM_PERIODS, 16);
	set_int(&hw, SNDRV_PCM_HW_PARAM_BUFFER_SIZE, buffer_frames);
	if (ioctl(pcm, SNDRV_PCM_IOCTL_HW_PARAMS, &hw) < 0)
		return -errno;
	if (do_sw_params() < 0)
		return -errno;
	if (ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE) < 0)
		return -errno;
	sig_n = 0;
	/* the statistics are per stream */
	st_writes = st_epipe = st_err = st_short = st_late = st_again = 0;
	st_wmax_us = st_late_max_us = 0;
	st_frames = 0;
	restart = 0;
	play_next = 0;
	return 0;
}

/* Blocking writes of n frames (signal or zeros). */
static void write_frames(unsigned n, int signal)
{
	struct snd_xferi x;
	uint64_t t0, dt;
	unsigned i, c;

	while (n && pcm >= 0) {
		unsigned k = n > 4096 ? 4096 : n;

		for (i = 0; i < k; i++) {
			int16_t s = !signal ? 0 : quiet ?
				(int16_t)(QUIET_BASE + (unsigned)((sig_n + i) % QUIET_MOD)) :
				(int16_t)(SIG_BASE + (unsigned)((sig_n + i) % SIG_MOD));

			for (c = 0; c < chans; c++)
				chunk[i * chans + c] = s;
		}
		memset(&x, 0, sizeof(x));
		x.buf = chunk;
		x.frames = k;
		t0 = now_us();
		if (ioctl(pcm, SNDRV_PCM_IOCTL_WRITEI_FRAMES, &x) < 0) {
			int e = errno;

			if (e == EPIPE) {
				/* as an application does: prepare, go on, start
				 * with the next data (START refuses an empty
				 * buffer) */
				st_epipe++;
				ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE);
				restart = 1;
				continue;
			}
			if (e == EAGAIN) {
				/* full: a game drops the rest of the frame */
				st_again++;
				if (signal)
					sig_n += k;
				return;
			}
			st_err++;
			if (st_err <= 3)
				mark("error write errno=%d", e);
			return;
		}
		dt = now_us() - t0;
		if (restart && x.result > 0) {
			restart = 0;
			ioctl(pcm, SNDRV_PCM_IOCTL_START);
		}
		st_writes++;
		if (dt > st_wmax_us)
			st_wmax_us = (uint32_t)dt;
		if ((unsigned)x.result != k)
			st_short++;
		st_frames += (unsigned)x.result;
		if (signal)
			sig_n += (unsigned)x.result;
		if ((unsigned)x.result != k && nonblock) {
			if (signal)
				sig_n += k - (unsigned)x.result;
			return;
		}
		n -= (unsigned)x.result;
	}
}

/* ms of signal, one video frame of audio every 1/60 s (pct: of a game
 * that runs at pct % speed) */
static void play(unsigned ms, unsigned pct)
{
	uint64_t period = 1000000u * 100u / (60u * pct);
	uint64_t t = now_us(), end = t + (uint64_t)ms * 1000u;
	uint32_t acc = 0;

	/* a play that follows a play or a spin goes on from where the last
	 * frame was due: the game makes up for the time it was held */
	if (play_next && t >= play_next && t - play_next < 250000u)
		t = play_next;

	while (t < end) {
		uint64_t now;
		unsigned n;

		acc += rate;            /* rate / 60 frames, remainder carried */
		n = acc / 60u;
		acc %= 60u;
		write_frames(n, 1);
		t += period;
		now = now_us();
		if (now > t) {
			uint32_t late = (uint32_t)(now - t);

			if (late > st_late_max_us)
				st_late_max_us = late;
			if (late > 4000)
				st_late++;
			if (late > 250000)
				t = now;        /* a stalled game does not catch up */
		} else {
			sleep_until(t);
		}
	}
	play_next = t;
}

static void cat_file(const char *what, const char *path)
{
	char buf[1600];
	ssize_t n;
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	char *p;

	if (fd < 0) {
		mark("%s error errno=%d", what, errno);
		return;
	}
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n < 0)
		n = 0;
	buf[n] = 0;
	for (p = buf; *p; p++)
		if (*p == '\n')
			*p = p[1] ? ';' : 0;
	mark_long(what, buf);
}

static void par_line(const char *name)
{
	char buf[1600];

	if (par_read(name, buf, sizeof(buf))) {
		mark("%s error errno=%d", name, errno);
		return;
	}
	mark_long(name, buf);
}

static int run_line(char *line, int lineno)
{
	char cmd[16] = "", a1[160] = "";
	unsigned u1 = 0, u2 = 0, u3 = 0;
	char w4[16] = "";
	int n, rc = 0;

	n = sscanf(line, "%15s %159[^\n]", cmd, a1);
	if (n < 1 || cmd[0] == '#')
		return 0;
	sscanf(a1, "%u %u %u %15s", &u1, &u2, &u3, w4);
	if (!strcmp(cmd, "sound") || !strcmp(cmd, "level") || !strcmp(cmd, "volume") ||
	    !strcmp(cmd, "soft")) {
		/* kernel patch 0011: these refuse writes until the test latch
		 * is set (no file on a card sets it); `par` writes stay raw */
		static int latched;

		if (!latched) {
			latched = 1;
			mark("par dev latch rc=%d", par_write("dev", "frog2000-qemu-test"));
		}
		rc = par_write(cmd, a1);
		mark("%s %s rc=%d", cmd, a1, rc);
	} else if (!strcmp(cmd, "par")) {
		char pn[32] = "", pv[64] = "";

		sscanf(a1, "%31s %63s", pn, pv);
		rc = par_write(pn, pv);
		mark("par %s %s rc=%d", pn, pv, rc);
	} else if (!strcmp(cmd, "nonblock")) {
		nonblock = u1 == 1;
	} else if (!strcmp(cmd, "open")) {
		rate = u1 ? u1 : 44100;
		chans = u2 == 2 ? 2 : 1;
		buffer_frames = u3 >= 64 ? u3 : 16384;
		stop_boundary = !strcmp(w4, "boundary");
		rc = do_open();
		mark("open rate=%u ch=%u buffer=%u stop=%s rc=%d", rate, chans, buffer_frames,
		     stop_boundary ? "boundary" : "buffer", rc);
	} else if (!strcmp(cmd, "prepare")) {
		rc = ioctl(pcm, SNDRV_PCM_IOCTL_PREPARE) < 0 ? -errno : 0;
		sig_n = 0;
		play_next = 0;
		mark("prepare rc=%d", rc);
	} else if (!strcmp(cmd, "start")) {
		rc = ioctl(pcm, SNDRV_PCM_IOCTL_START) < 0 ? -errno : 0;
		mark("start rc=%d", rc);
	} else if (!strcmp(cmd, "drop")) {
		rc = ioctl(pcm, SNDRV_PCM_IOCTL_DROP) < 0 ? -errno : 0;
		mark("drop rc=%d", rc);
	} else if (!strcmp(cmd, "close")) {
		if (pcm >= 0)
			close(pcm);
		pcm = -1;
		mark("close");
	} else if (!strcmp(cmd, "prime")) {
		write_frames(rate * u1 / 1000u, 0);
		mark("prime ms=%u", u1);
	} else if (!strcmp(cmd, "quiet")) {
		quiet = u1 != 0;
		mark("quiet %d", quiet);
	} else if (!strcmp(cmd, "burst")) {
		write_frames(rate * u1 / 1000u, 1);
		mark("burst ms=%u", u1);
	} else if (!strcmp(cmd, "play")) {
		mark("play ms=%u pct=%u from=%llu", u1, u2 ? u2 : 100, (unsigned long long)sig_n);
		play(u1, u2 && u2 <= 100 ? u2 : 100);
		mark("played to=%llu", (unsigned long long)sig_n);
	} else if (!strcmp(cmd, "stall") || !strcmp(cmd, "sleep")) {
		play_next = 0;
		mark("%s ms=%u", cmd, u1);
		sleep_until(now_us() + (uint64_t)u1 * 1000u);
	} else if (!strcmp(cmd, "spin")) {
		spin_ms(u1);
		mark("spin ms=%u", u1);
	} else if (!strcmp(cmd, "health") || !strcmp(cmd, "regs")) {
		par_line(cmd);
	} else if (!strcmp(cmd, "boot")) {
		par_line("boot_regs");
	} else if (!strcmp(cmd, "probe_pins") || !strcmp(cmd, "play_regs") ||
		   !strcmp(cmd, "dev") || !strcmp(cmd, "safe")) {
		par_line(cmd);
	} else if (!strcmp(cmd, "buddy")) {
		cat_file("buddy", "/proc/buddyinfo");
	} else if (!strcmp(cmd, "delay")) {
		snd_pcm_sframes_t d = 0;

		rc = pcm >= 0 && ioctl(pcm, SNDRV_PCM_IOCTL_DELAY, &d) < 0 ? -errno : 0;
		mark("delay frames=%ld ms=%ld rc=%d", (long)d, (long)d * 1000 / (long)rate, rc);
	} else if (!strcmp(cmd, "stat")) {
		mark("stat writes=%u frames=%llu wmax_us=%u epipe=%u err=%u short=%u late=%u "
		     "late_max_us=%u signal=%llu again=%u",
		     st_writes, (unsigned long long)st_frames, st_wmax_us, st_epipe, st_err,
		     st_short, st_late, st_late_max_us, (unsigned long long)sig_n, st_again);
		st_wmax_us = st_late_max_us = 0;
	} else if (!strcmp(cmd, "qemu")) {
		qemu_ok = u1 == 1;
	} else if (!strcmp(cmd, "model")) {
		port_line('v', a1);
		mark("model %s", a1);
	} else if (!strcmp(cmd, "poke")) {
		unsigned long ad = 0, v = 0;

		if (qemu_ok && sscanf(a1, "%lx %lx", &ad, &v) == 2 &&
				(ad >> 20) == 0x188 && !(ad & 3)) {
			*(volatile uint32_t *)(0xa0000000ul | ad) = (uint32_t)v;
			mark("poke %08lx %08lx", ad, v);
		} else {
			mark("poke refused");
		}
	} else if (!strcmp(cmd, "mark")) {
		port_line('m', a1);
		mark("mark %s", a1);
	} else if (!strcmp(cmd, "halt")) {
		mark("halt");
		for (;;)
			pause();
	} else {
		mark("error line %d: unknown command %s", lineno, cmd);
		rc = -EINVAL;
	}
	return rc;
}

int main(int argc, char **argv)
{
	const char *path = DEF_SCRIPT;
	char line[200];
	int i, lineno = 0;
	FILE *f;

	for (i = 1; i < argc; i++)
		if (strcmp(argv[i], "-"))
			path = argv[i];
	params_init();
	count_calibrate();
	f = fopen(path, "r");
	if (!f) {
		mark("error no script %s errno=%d", path, errno);
		/* in place of the launcher: do not make init respawn in a loop */
		if (getppid() == 1)
			for (;;)
				pause();
		return 2;
	}
	mark("start script=%s count_per_us=%u", path, count_per_us);
	while (fgets(line, sizeof(line), f))
		run_line(line, ++lineno);
	fclose(f);
	if (pcm >= 0)
		close(pcm);
	mark("done lines=%d", lineno);
	if (getppid() == 1)
		for (;;)
			pause();
	return 0;
}
