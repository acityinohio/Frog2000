// SPDX-License-Identifier: MIT
/*
 * frog2000-placeholder: stand-in for /usr/bin/frog2000-launcher used to bring
 * up and test the Frog2000 image before the real launcher exists.
 *
 * Every run:
 *   - counts its runs in /run/frog2000-placeholder-runs;
 *   - draws colour bars and a status text (run number, SD state) to
 *     /dev/fb0 with pwrite, then turns the backlight on (GPIO-R05, active
 *     low) and prints "frog2000: placeholder first-frame t_ms=...";
 *   - reports the /mnt/sd line of /proc/mounts and whether noatime,
 *     lazytime, dirsync and utf8 are set;
 *   - opens /test/CaseFile.txt on the SD under three other spellings
 *     (FAT lookups must be case-insensitive);
 *   - reports the hc15_mmc "card poll" kernel messages;
 *   - if /mnt/sd/test/exitcode holds a number N, exits with N (only during
 *     the first K runs when /mnt/sd/test/exitruns holds K); when
 *     /mnt/sd/test/exitearly also exists it exits before drawing and before
 *     the backlight, like a launcher that dies before its first frame;
 *   - otherwise stays: with /mnt/sd/test/diag present it prints, every
 *     10 s, the /proc/stat ctxt and intr deltas and per-line deltas of
 *     /proc/interrupts; without it it sleeps.
 *
 * Wrapper mode, for idle measurements with the real launcher: when
 * /usr/bin/frog2000-launcher.real exists (a test variant puts the real
 * launcher there and this program as /usr/bin/frog2000-launcher), it does
 * none of the above.  It vfork+execs the real launcher with the same
 * argv and environment, forwards SIGTERM, SIGINT and SIGHUP to it, runs
 * the same /mnt/sd/test/diag sampling while the launcher runs, and exits
 * with the launcher's exit status (128 + N when signal N killed it), so
 * frog2000-init sees what it would see without the wrapper.
 *
 * Markers go to /dev/kmsg at KERN_INFO with the "frog2000: placeholder"
 * prefix, so they reach the UART only with the debug flag (docs/design.md §3.2
 * step 4).  t_ms is CLOCK_MONOTONIC in milliseconds, the clock frog2000-init
 * uses.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <signal.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#include "font5x7.h"

#define RUNS_FILE    "/run/frog2000-placeholder-runs"
#define SD_FAIL_FLAG "/run/frog2000-sd-failed"
#define EXITCODE     "/mnt/sd/test/exitcode"
#define EXITRUNS     "/mnt/sd/test/exitruns"
#define EXITEARLY    "/mnt/sd/test/exitearly"
#define DIAG_FLAG    "/mnt/sd/test/diag"
#define DIAG_MS      10000u
#define WRAP_REAL    "/usr/bin/frog2000-launcher.real"
#define FB_W_MAX     1024

/* Backlight gate GPIO-R05, active low (sf2000-powerd.c:179-191). */
#define SYSIO_BASE     0xB8800000u
#define PINMUX_R_OFF   0x4e0u
#define GPIO_R_OUT_OFF 0x0f4u
#define GPIO_R_DIR_OFF 0x0f8u
#define PIN_R05        5u

static int kmsg = -1;

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000L);
}

__attribute__((format(printf, 1, 2)))
static void marker(const char *fmt, ...)
{
	char buf[512];
	int n = snprintf(buf, sizeof(buf), "<6>frog2000: placeholder ");
	va_list ap;

	va_start(ap, fmt);
	n += vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 2)
		n = (int)sizeof(buf) - 2;
	buf[n++] = '\n';
	/* One open per line: each open /dev/kmsg file is rate-limited to
	 * 10 lines per 5 s. */
	kmsg = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (kmsg >= 0) {
		(void)!write(kmsg, buf, (size_t)n);
		close(kmsg);
	}
}

static void backlight_on(void)
{
	volatile uint8_t *mux = (volatile uint8_t *)(uintptr_t)(SYSIO_BASE + PINMUX_R_OFF + PIN_R05);
	volatile uint32_t *dir = (volatile uint32_t *)(uintptr_t)(SYSIO_BASE + GPIO_R_DIR_OFF);
	volatile uint32_t *out = (volatile uint32_t *)(uintptr_t)(SYSIO_BASE + GPIO_R_OUT_OFF);

	*mux = 0;
	*dir |= 1u << PIN_R05;
	*out &= ~(1u << PIN_R05);
}

static long read_long(const char *path, long dflt)
{
	char buf[32];
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return dflt;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return dflt;
	buf[n] = 0;
	return strtol(buf, NULL, 0);
}

static void write_long(const char *path, long v)
{
	char buf[32];
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	int n;

	if (fd < 0)
		return;
	n = snprintf(buf, sizeof(buf), "%ld\n", v);
	(void)!write(fd, buf, (size_t)n);
	close(fd);
}

/* Reads a whole small /proc file; returns length or -1. */
static ssize_t slurp(const char *path, char *buf, size_t cap)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	size_t len = 0;

	if (fd < 0)
		return -1;
	while (len + 1 < cap) {
		ssize_t n = read(fd, buf + len, cap - 1 - len);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			break;
		len += (size_t)n;
	}
	close(fd);
	buf[len] = 0;
	return (ssize_t)len;
}

/* ---- frame ---------------------------------------------------------------- */

static void draw_frame(long run, const char *sd)
{
	static const uint16_t bars[8] = {
		0xFFFF, 0xFFE0, 0x07FF, 0x07E0, 0xF81F, 0xF800, 0x001F, 0x0000
	};
	static uint16_t row[FB_W_MAX];
	char l_run[32], l_sd[32];
	struct font5x7_text t[4];
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	int w = 320, h = 240, stride = 640, y, fd;

	snprintf(l_run, sizeof(l_run), "RUN %ld", run);
	snprintf(l_sd, sizeof(l_sd), "SD %s", sd);
	t[0] = (struct font5x7_text){ 16, 138, 3, 0xFFFF, "FROG2000" };
	t[1] = (struct font5x7_text){ 16, 170, 2, 0x07E0, "PLACEHOLDER LAUNCHER" };
	t[2] = (struct font5x7_text){ 16, 198, 2, 0xFFFF, l_run };
	t[3] = (struct font5x7_text){ 16, 218, 2, strcmp(sd, "OK") ? 0xF800 : 0xFFE0, l_sd };

	fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fd < 0) {
		marker("error fb0 errno=%d", errno);
		return;
	}
	if (ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0 &&
	    ioctl(fd, FBIOGET_FSCREENINFO, &fix) == 0 &&
	    var.bits_per_pixel == 16 && var.xres > 0 && var.xres <= FB_W_MAX &&
	    fix.line_length >= var.xres * 2) {
		w = (int)var.xres;
		h = (int)var.yres;
		stride = (int)fix.line_length;
	}
	for (y = 0; y < h; y++) {
		int x;

		for (x = 0; x < w; x++)
			row[x] = y < 128 ? bars[x * 8 / w] : 0x0010;  /* navy */
		font5x7_row(row, w, y, t, 4);
		(void)!pwrite(fd, row, (size_t)w * 2u, (off_t)y * stride);
	}
	close(fd);
}

/* ---- checks --------------------------------------------------------------- */

static bool has_opt(const char *opts, const char *o)
{
	size_t n = strlen(o);
	const char *p = opts;

	while ((p = strstr(p, o)) != NULL) {
		if ((p == opts || p[-1] == ',') && (p[n] == ',' || p[n] == 0))
			return true;
		p += n;
	}
	return false;
}

static bool sd_mounted(void)
{
	static char buf[4096];

	return slurp("/proc/mounts", buf, sizeof(buf)) > 0 && strstr(buf, " /mnt/sd ");
}

static void check_mounts(void)
{
	static char buf[4096];
	char *line, *save = NULL;

	if (slurp("/proc/mounts", buf, sizeof(buf)) < 0) {
		marker("mounts error errno=%d", errno);
		return;
	}
	for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		char dev[64], mnt[64], type[32], opts[512];

		if (sscanf(line, "%63s %63s %31s %511s", dev, mnt, type, opts) != 4)
			continue;
		if (strcmp(mnt, "/mnt/sd") != 0)
			continue;
		marker("mounts dev=%s type=%s noatime=%d lazytime=%d dirsync=%d utf8=%d shortname_mixed=%d opts=%s",
		       dev, type, has_opt(opts, "noatime"), has_opt(opts, "lazytime"),
		       has_opt(opts, "dirsync"), has_opt(opts, "utf8"),
		       has_opt(opts, "shortname=mixed"), opts);
		return;
	}
	marker("mounts sd=absent");
}

static void check_case(void)
{
	/* The SD carries /test/CaseFile.txt; none of these spellings match. */
	static const char *const names[] = {
		"/mnt/sd/test/casefile.txt",
		"/mnt/sd/TEST/CASEFILE.TXT",
		"/mnt/sd/Test/cAsEfIlE.TxT",
	};
	unsigned i, ok = 0;

	for (i = 0; i < 3; i++) {
		char buf[64];
		int fd = open(names[i], O_RDONLY | O_CLOEXEC);
		ssize_t n = 0;

		if (fd >= 0) {
			n = read(fd, buf, sizeof(buf) - 1);
			close(fd);
			if (n > 0 && strncmp(buf, "frog2000-case", 13) == 0)
				ok++;
		}
		marker("case open=%s ok=%d errno=%d bytes=%d", names[i], fd >= 0,
		       fd >= 0 ? 0 : errno, (int)n);
	}
	marker("case result=%u/3", ok);
}

static void check_mmc_log(void)
{
	static char buf[16384];
	int n = klogctl(3, buf, (int)sizeof(buf) - 1);
	char *line, *save = NULL;
	unsigned found = 0;

	if (n < 0) {
		marker("mmc klog errno=%d", errno);
		return;
	}
	buf[n] = 0;
	for (line = strtok_r(buf, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		if (strstr(line, "card poll")) {
			marker("mmc log=\"%s\"", line);
			found++;
		}
	}
	marker("mmc card-poll-messages=%u", found);
}

/* ---- diag ----------------------------------------------------------------- */

#define IRQ_MAX 64
struct irq_line {
	char name[16];
	unsigned long long count;
};

static int read_interrupts(struct irq_line *v, char lines[][160])
{
	static char buf[8192];
	char *line, *save = NULL;
	int n = 0;

	if (slurp("/proc/interrupts", buf, sizeof(buf)) < 0)
		return 0;
	for (line = strtok_r(buf, "\n", &save); line && n < IRQ_MAX;
	     line = strtok_r(NULL, "\n", &save)) {
		char *p = line, *colon;

		while (*p == ' ')
			p++;
		colon = strchr(p, ':');
		if (!colon || colon == p)
			continue;
		snprintf(v[n].name, sizeof(v[n].name), "%.*s", (int)(colon - p), p);
		v[n].count = strtoull(colon + 1, NULL, 10);
		snprintf(lines[n], 160, "%s", line);
		n++;
	}
	return n;
}

static bool read_stat(unsigned long long *ctxt, unsigned long long *intr)
{
	static char buf[4096];
	char *p;

	if (slurp("/proc/stat", buf, sizeof(buf)) < 0)
		return false;
	p = strstr(buf, "\nintr ");
	*intr = p ? strtoull(p + 6, NULL, 10) : 0;
	p = strstr(buf, "\nctxt ");
	*ctxt = p ? strtoull(p + 6, NULL, 10) : 0;
	return true;
}

/* "<n * 1000 / dt_ms>" with two decimals, into buf (24 bytes). */
static const char *rate(char *buf, unsigned long long n, uint32_t dt_ms)
{
	unsigned long long c = n * 100000ull / dt_ms;   /* hundredths per second */

	snprintf(buf, 24, "%llu.%02llu", c / 100ull, c % 100ull);
	return buf;
}

static volatile sig_atomic_t child_exited;

/* Samples every DIAG_MS.  With child > 0 (wrapper mode) it also returns
 * the child's wait status once the child has exited; with child == 0 it
 * never returns. */
static int diag_loop(pid_t child)
{
	char r1[24], r2[24];
	static struct irq_line prev[IRQ_MAX], cur[IRQ_MAX];
	static char lines[IRQ_MAX][160];
	unsigned long long pctxt = 0, pintr = 0;
	int np, i, j;
	uint32_t pt = now_ms();
	unsigned sample = 0;

	read_stat(&pctxt, &pintr);
	np = read_interrupts(prev, lines);
	for (;;) {
		unsigned long long ctxt, intr;
		uint32_t t, dt;
		int nc;
		struct timespec ts = { DIAG_MS / 1000u, 0 };

		while (nanosleep(&ts, &ts) < 0 && errno == EINTR && !child_exited)
			;
		if (child > 0) {
			int st;

			child_exited = 0;
			if (waitpid(child, &st, WNOHANG) == child)
				return st;
		}
		t = now_ms();
		dt = t - pt;
		if (!dt)
			dt = 1;
		read_stat(&ctxt, &intr);
		nc = read_interrupts(cur, lines);
		sample++;
		/* Rates with two decimals: an idle Frog2000 takes only a few
		 * wakeups per second. */
		marker("diag sample=%u t_ms=%lu dt_ms=%lu ctxt=%llu ctxt_per_s=%s intr=%llu intr_per_s=%s",
		       sample, (unsigned long)t, (unsigned long)dt, ctxt - pctxt,
		       rate(r1, ctxt - pctxt, dt), intr - pintr, rate(r2, intr - pintr, dt));
		for (i = 0; i < nc; i++) {
			unsigned long long d = 0;

			for (j = 0; j < np; j++)
				if (strcmp(prev[j].name, cur[i].name) == 0)
					d = cur[i].count - prev[j].count;
			marker("diag irq=%s delta=%llu per_s=%s line=\"%s\"", cur[i].name, d,
			       rate(r1, d, dt), lines[i]);
		}
		memcpy(prev, cur, sizeof(prev));
		np = nc;
		pctxt = ctxt;
		pintr = intr;
		pt = t;
	}
}

static pid_t wrap_child;

static void on_chld(int sig)
{
	(void)sig;
	child_exited = 1;
}

static void forward(int sig)
{
	if (wrap_child > 0)
		kill(wrap_child, sig);
}

/* Wrapper mode (see the top of the file). */
static int wrap(char **argv)
{
	static const int fwd[] = { SIGTERM, SIGINT, SIGHUP };
	extern char **environ;
	struct sigaction sa;
	unsigned i;
	int st = 0;
	pid_t r;

	memset(&sa, 0, sizeof(sa));
	sigemptyset(&sa.sa_mask);
	sa.sa_handler = on_chld;
	sigaction(SIGCHLD, &sa, NULL);
	sa.sa_handler = forward;
	for (i = 0; i < sizeof(fwd) / sizeof(fwd[0]); i++)
		sigaction(fwd[i], &sa, NULL);

	marker("wrap start t_ms=%lu real=%s pid=%d", (unsigned long)now_ms(), WRAP_REAL,
	       (int)getpid());
	/* NOMMU: the vfork child only calls execve and _exit. */
	wrap_child = vfork();
	if (wrap_child == 0) {
		execve(WRAP_REAL, argv, environ);
		_exit(127);
	}
	if (wrap_child < 0) {
		marker("wrap vfork failed errno=%d", errno);
		return 127;
	}
	if (access(DIAG_FLAG, F_OK) == 0) {
		marker("diag on interval_ms=%u child=%d", DIAG_MS, (int)wrap_child);
		st = diag_loop(wrap_child);
	} else {
		while ((r = waitpid(wrap_child, &st, 0)) < 0 && errno == EINTR)
			;
		if (r < 0)
			st = 127 << 8;
	}
	marker("wrap exit status=0x%x t_ms=%lu", (unsigned)st, (unsigned long)now_ms());
	if (WIFSIGNALED(st))
		return 128 + WTERMSIG(st);
	return WEXITSTATUS(st);
}

int main(int argc, char **argv)
{
	long run, code, exitruns;
	const char *sd;
	uint32_t t0 = now_ms();

	(void)argc;
	if (access(WRAP_REAL, X_OK) == 0)
		return wrap(argv);

	run = read_long(RUNS_FILE, 0) + 1;
	write_long(RUNS_FILE, run);

	if (access(SD_FAIL_FLAG, F_OK) == 0)
		sd = "FAILED";
	else if (sd_mounted())
		sd = "OK";
	else
		sd = "UNKNOWN";
	marker("start t_ms=%lu run=%ld pid=%d nice=%d", (unsigned long)t0, run,
	       (int)getpid(), nice(0));

	code = read_long(EXITCODE, -1);
	exitruns = read_long(EXITRUNS, -1);
	if (code >= 0 && (exitruns < 0 || run <= exitruns) &&
	    access(EXITEARLY, F_OK) == 0) {
		marker("exit code=%ld run=%ld early=1 t_ms=%lu", code, run,
		       (unsigned long)now_ms());
		return (int)(code & 0xff);
	}

	draw_frame(run, sd);
	backlight_on();
	marker("first-frame t_ms=%lu run=%ld sd=%s", (unsigned long)now_ms(), run, sd);

	if (run == 1) {
		check_mounts();
		check_case();
		check_mmc_log();
	}

	if (code >= 0 && (exitruns < 0 || run <= exitruns)) {
		marker("exit code=%ld run=%ld early=0 t_ms=%lu", code, run, (unsigned long)now_ms());
		return (int)(code & 0xff);
	}

	if (access(DIAG_FLAG, F_OK) == 0) {
		marker("diag on interval_ms=%u", DIAG_MS);
		diag_loop(0);
	}
	marker("idle");
	for (;;)
		pause();
}
