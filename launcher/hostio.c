/* SPDX-License-Identifier: MIT
 *
 * hostio.c: the FROG_HOST test runner of frog2000-launcher.  Compiled only
 * into the host builds (x86-64 and the MIPS qemu-user build); the device
 * binary has none of this.
 *
 * Environment:
 *   FROG_LAUNCHER_SCRIPT   scripted run, one command per line, in frame order:
 *       <frame> pad <buttons>      hold buttons from this frame on
 *                                  (names UP DOWN LEFT RIGHT A B X Y L R
 *                                  START SELECT joined by '+', or none)
 *       <frame> look <n> <buttons> the same from the n-th look at the pad on that this
 *                                  frame takes while a list opens (host_look())
 *       <frame> onreturn <buttons> the mask held when the next child
 *                                  returns (buttons pressed in the game and
 *                                  still down when the launcher resumes)
 *       <frame> batt <raw> [acked] the ADC value the next samples return
 *       <frame> shot <name>        after this frame: the screen as
 *                                  $FROG_LAUNCHER_SHOTS/<name>.png
 *       <frame> loadshot <name>    the screen right before the next child
 *                                  starts (the loading card)
 *       <frame> note <text>        a "frog2000: host: note <text>" line
 *       <frame> stat <label>       a "host: stat <label> ..." line with the
 *                                  present, heap and fd counters
 *       <frame> fbfail on|off      frog_fb_open() fails (-ENODEV) from now on
 *       <frame> quit               leave after this frame (exit 0)
 *     <frame> is the launcher's 60 Hz grid frame (main.c L.frames): it
 *     counts from 0, is never reset, advances by one per iteration while
 *     the loop is ACTIVE and by the number of frames slept through while
 *     it is IDLE (main.c "Pacing"); a launch happens inside one frame and
 *     the frame after it is the next number.  Commands of frames the loop
 *     slept through act when it wakes, before its pad scan, as a person's
 *     input would: a press and its release both inside one sleep are not
 *     seen.  A shot of such a frame is the screen as it was then (taken at
 *     the wake, before the frame runs).  '#' starts a comment.
 *   FROG_LAUNCHER_VCLOCK=1  virtual clock: frame k is at exactly 1 s +
 *       k * 1e6/60 us (until the first child run), the clock advances by
 *       exactly the interval each sleep asked for and sleeps return at
 *       once, decode time is not counted, and every child run advances the
 *       clock by 1 s.  Runs are then deterministic and as fast as the host
 *       allows.  "host: f=<frame> t_us=<t>" marks every wake.
 *   FROG_LAUNCHER_FIXED60=1  pacing reference: the loop stays ACTIVE (wakes
 *       every frame, as before the idle pacing); tests compare against it.
 *   FROG_LAUNCHER_WRITE_US=<us>  virtual clock: the child that writes the
 *       identity cache counts as busy for so long (default 0: done at the
 *       next look, whatever the host's disk does).
 *   FROG_LAUNCHER_FOLDER_US=<us>  virtual clock: for so long of it nobody can
 *       look up a name on the card, when it makes its folder (default 0).
 *   FROG_LAUNCHER_UNIT=marquee  no launcher run: check ui_marquee_next()
 *       against a brute-force scan of ui_marquee_px() (unit_marquee below),
 *       print "unit marquee: PASS|FAIL ..." and exit 0 or 1.
 *   FROG_LAUNCHER_UNIT=wrap FROG_LAUNCHER_UNIT_ARG=<file>  no launcher run:
 *       the name panel's ui_wrap() (16 glyphs, 10 lines) of every line of
 *       <file>, printed as "unit wrap n=<lines> <start>:<len> ..." per name
 *       (byte offsets; test/run.py checks them).
 *   FROG_LAUNCHER_PCM=none|stuck  the menu tick's sound device cannot be
 *       opened / takes data but never plays it.  Else a stand-in plays what
 *       is written 40 ms behind START or the write; "host: pcm <event>
 *       t_us=<t>" lines: open, prepare, start, drop, close, and "write
 *       n=<frames> lead=<zeros in front> tail=<zeros behind> peak=<p>
 *       at_us=<when its sound is heard> hz=<rough pitch>"
 *   FROG_LAUNCHER_SHOTS     screenshot directory (default ".")
 *   FROG_LAUNCHER_MAX_FRAMES  quit after this many frames (safety)
 * Host log lines go through frog_mark ("frog2000: host: ..."), so they are
 * ordered with the product markers in $FROG_HOST_MARK_FILE.
 *
 * Heap accounting: the host builds link with --wrap=malloc,calloc,realloc,
 * free (as the device build does for the nommu allocator); the wrappers
 * here count live bytes and blocks, and allocations made outside a box-art
 * decode after start-up (all, and those of 16 KiB or more: on the static
 * uClibc qemu build libc's own opendir() buffers are wrapped too).
 *
 * Presentation accounting: the host builds also wrap frog_fb_open,
 * frog_fb_close, frog_fb_present, frog_fb_present_rows and frog_backlight
 * (libfrog's FROG_HOST versions still run).  The wrappers keep a shadow of
 * what was presented (the "scanout"), count presents and presented rows,
 * flag presents while the framebuffer is closed, and log the order of the
 * first present and the backlight.  Screenshots are written from the
 * shadow, and each one is compared with the launcher's canvas
 * ("shot <name> canvas=match|differs"): a partial present that missed a
 * changed row shows up there.
 */
#define _GNU_SOURCE
#include "launcher.h"
#include "frog_hw.h"
#include "frog_snd.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_STATIC
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"
#pragma GCC diagnostic pop

/* ---- heap accounting (--wrap) ---- */
void *__real_malloc(size_t n);
void *__real_calloc(size_t n, size_t m);
void *__real_realloc(void *p, size_t n);
void __real_free(void *p);
void *__wrap_malloc(size_t n);
void *__wrap_calloc(size_t n, size_t m);
void *__wrap_realloc(void *p, size_t n);
void __wrap_free(void *p);

#define HDR 16
static size_t live_bytes, peak_bytes;
static long live_blocks;
static unsigned long n_allocs, n_outside, n_outside_big, n_decode_allocs;
static size_t decode_peak, decode_base, base_live;
static long live_drift_max;
static int in_decode, in_tool, counting;

static void note_alloc(size_t n)
{
	live_bytes += n;
	live_blocks++;
	if (live_bytes > peak_bytes)
		peak_bytes = live_bytes;
	if (in_tool)
		return;
	n_allocs++;
	if (in_decode) {
		n_decode_allocs++;
		if (live_bytes - decode_base > decode_peak)
			decode_peak = live_bytes - decode_base;
	} else if (counting) {
		n_outside++;
		if (n >= 16384)
			n_outside_big++;
	}
}

void *__wrap_malloc(size_t n)
{
	unsigned char *p = __real_malloc(n + HDR);

	if (!p)
		return NULL;
	memcpy(p, &n, sizeof(n));
	note_alloc(n);
	return p + HDR;
}

void __wrap_free(void *q)
{
	unsigned char *p;
	size_t n;

	if (!q)
		return;
	p = (unsigned char *)q - HDR;
	memcpy(&n, p, sizeof(n));
	live_bytes -= n;
	live_blocks--;
	__real_free(p);
}

void *__wrap_calloc(size_t n, size_t m)
{
	void *p;

	if (m && n > (size_t)-1 / m)
		return NULL;
	p = __wrap_malloc(n * m);
	if (p)
		memset(p, 0, n * m);
	return p;
}

void *__wrap_realloc(void *q, size_t n)
{
	void *p;
	size_t old;

	if (!q)
		return __wrap_malloc(n);
	if (!n) {
		__wrap_free(q);
		return NULL;
	}
	memcpy(&old, (unsigned char *)q - HDR, sizeof(old));
	p = __wrap_malloc(n);
	if (!p)
		return NULL;
	memcpy(p, q, old < n ? old : n);
	__wrap_free(q);
	return p;
}

void host_decode_begin(void)
{
	in_decode = 1;
	decode_base = live_bytes;
}

void host_decode_end(void)
{
	in_decode = 0;
	if (live_bytes != decode_base)
		host_log("heap-leak-in-decode delta=%ld", (long)live_bytes - (long)decode_base);
}

/* ---- presentation accounting (--wrap=frog_fb_*, frog_backlight) ---- */
int __real_frog_fb_open(void);
void __real_frog_fb_close(void);
int __real_frog_fb_present(const uint16_t *frame);
int __real_frog_fb_present_rows(const uint16_t *frame, int y0, int h);
void __real_frog_backlight(int on);
int __wrap_frog_fb_open(void);
void __wrap_frog_fb_close(void);
int __wrap_frog_fb_present(const uint16_t *frame);
int __wrap_frog_fb_present_rows(const uint16_t *frame, int y0, int h);
void __wrap_frog_backlight(int on);

static uint16_t shadow[FROG_SCREEN_W * FROG_SCREEN_H];
static int fb_is_open, fb_open_fail;
static unsigned long n_presents, n_present_rows, n_present_closed, n_fb_opens, n_fb_closes;
static int backlight_logged;

int __wrap_frog_fb_open(void)
{
	int r;

	if (fb_open_fail) {
		host_log("fb open refused (test)");
		return -ENODEV;
	}
	r = __real_frog_fb_open();
	if (r == 0) {
		fb_is_open = 1;
		n_fb_opens++;
	}
	return r;
}

void __wrap_frog_fb_close(void)
{
	if (fb_is_open)
		n_fb_closes++;
	fb_is_open = 0;
	__real_frog_fb_close();
}

static int note_present(const uint16_t *frame, int y0, int h)
{
	if (!fb_is_open) {
		n_present_closed++;
		host_log("present while closed y0=%d h=%d", y0, h);
		return -EBADF;
	}
	if (y0 < 0) {
		h += y0;
		y0 = 0;
	}
	if (y0 + h > FROG_SCREEN_H)
		h = FROG_SCREEN_H - y0;
	if (h <= 0)
		return 0;
	memcpy(shadow + (size_t)y0 * FROG_SCREEN_W, frame + (size_t)y0 * FROG_SCREEN_W,
	       (size_t)h * FROG_SCREEN_W * sizeof(uint16_t));
	n_presents++;
	n_present_rows += (unsigned long)h;
	return 0;
}

int __wrap_frog_fb_present(const uint16_t *frame)
{
	int r = note_present(frame, 0, FROG_SCREEN_H);

	return r ? r : __real_frog_fb_present(frame);
}

int __wrap_frog_fb_present_rows(const uint16_t *frame, int y0, int h)
{
	int r = note_present(frame, y0, h);

	return r ? r : __real_frog_fb_present_rows(frame, y0, h);
}

void __wrap_frog_backlight(int on)
{
	if (!backlight_logged || on != frog_host_backlight_state()) {
		host_log("backlight %s presents=%lu", on ? "on" : "off", n_presents);
		backlight_logged = 1;
	}
	__real_frog_backlight(on);
}

/* ---- log ---- */
void host_log(const char *fmt, ...)
{
	char buf[480];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	frog_mark("host: %s", buf);
}

/* ---- clock ---- */
static int vclock, fixed60;
static uint64_t vnow = 1000000;

int host_vclock(void)
{
	return vclock;
}

uint64_t host_write_us(void)
{
	const char *s = getenv("FROG_LAUNCHER_WRITE_US");

	return s ? strtoull(s, NULL, 10) : 0;
}

uint64_t host_folder_us(void)
{
	const char *s = getenv("FROG_LAUNCHER_FOLDER_US");

	return s ? strtoull(s, NULL, 10) : 0;
}

int host_fixed60(void)
{
	return fixed60;
}

uint64_t host_now(void)
{
	return vnow;
}

void host_set_now(uint64_t t)
{
	if (t > vnow)
		vnow = t;
}

/* ---- script ---- */
enum { C_PAD, C_LOOK, C_ONRETURN, C_BATT, C_SHOT, C_LOADSHOT, C_NOTE, C_STAT, C_FBFAIL, C_QUIT };

typedef struct {
	uint64_t frame;
	int cmd;
	uint32_t mask;
	int a, b;
	char arg[96];
} ev_t;

#define MAX_EV 8192
static ev_t evs[MAX_EV];
static int nev, evpos;
static uint32_t onreturn_mask;
static int onreturn_set;
static int quit_now;
static uint64_t max_frames;
static char shots_dir[FROG_PATH_MAX] = ".";
static char shot_names[8][96];
static int nshots;
static char loadshot_name[96];

static const struct {
	const char *name;
	uint32_t bit;
} names[] = {
	{ "UP", FROG_BTN_UP },	   { "DOWN", FROG_BTN_DOWN },	{ "LEFT", FROG_BTN_LEFT },
	{ "RIGHT", FROG_BTN_RIGHT }, { "A", FROG_BTN_A },	{ "B", FROG_BTN_B },
	{ "X", FROG_BTN_X },	   { "Y", FROG_BTN_Y },		{ "L", FROG_BTN_L },
	{ "R", FROG_BTN_R },	   { "START", FROG_BTN_START }, { "SELECT", FROG_BTN_SELECT },
};

static int parse_mask(const char *s, uint32_t *out)
{
	uint32_t m = 0;

	if (!strcmp(s, "0") || !strcasecmp(s, "none") || !strcmp(s, "-")) {
		*out = 0;
		return 0;
	}
	while (*s) {
		size_t n = strcspn(s, "+"), i;
		int found = 0;

		for (i = 0; i < sizeof(names) / sizeof(names[0]); i++)
			if (strlen(names[i].name) == n && !strncasecmp(s, names[i].name, n)) {
				m |= names[i].bit;
				found = 1;
			}
		if (!found)
			return -1;
		s += n;
		if (*s)
			s++;
	}
	*out = m;
	return 0;
}

static void load_script(const char *path)
{
	static char text[512 * 1024];
	char *line, *next;
	ssize_t got = 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0) {
		fprintf(stderr, "launcher: cannot open FROG_LAUNCHER_SCRIPT %s\n", path);
		exit(2);
	}
	in_tool = 1;
	while ((size_t)got < sizeof(text) - 1) {
		ssize_t r = read(fd, text + got, sizeof(text) - 1 - (size_t)got);

		if (r <= 0)
			break;
		got += r;
	}
	close(fd);
	text[got] = 0;
	for (line = text; line && *line && nev < MAX_EV; line = next) {
		char cmd[32], a1[96], a2[32];
		unsigned long long frame;
		char *hash;
		ev_t *e = &evs[nev];
		int k;

		next = strchr(line, '\n');
		if (next)
			*next++ = 0;
		hash = strchr(line, '#');
		if (hash)
			*hash = 0;
		a1[0] = a2[0] = 0;
		k = sscanf(line, "%llu %31s %95s %31s", &frame, cmd, a1, a2);
		if (k < 2)
			continue;
		memset(e, 0, sizeof(*e));
		e->frame = frame;
		if (!strcmp(cmd, "pad") || !strcmp(cmd, "onreturn")) {
			e->cmd = cmd[0] == 'p' ? C_PAD : C_ONRETURN;
			if (k < 3 || parse_mask(a1, &e->mask) < 0) {
				fprintf(stderr, "launcher: bad buttons '%s'\n", a1);
				exit(2);
			}
		} else if (!strcmp(cmd, "look")) {
			e->cmd = C_LOOK;
			e->a = atoi(a1);
			if (k < 4 || parse_mask(a2, &e->mask) < 0) {
				fprintf(stderr, "launcher: bad buttons '%s'\n", a2);
				exit(2);
			}
		} else if (!strcmp(cmd, "batt")) {
			e->cmd = C_BATT;
			e->a = atoi(a1);
			e->b = k >= 4 ? atoi(a2) : 1;
		} else if (!strcmp(cmd, "shot")) {
			e->cmd = C_SHOT;
			snprintf(e->arg, sizeof(e->arg), "%s", a1);
		} else if (!strcmp(cmd, "loadshot")) {
			e->cmd = C_LOADSHOT;
			snprintf(e->arg, sizeof(e->arg), "%s", a1);
		} else if (!strcmp(cmd, "note")) {
			char *p = strstr(line, "note");

			e->cmd = C_NOTE;
			snprintf(e->arg, sizeof(e->arg), "%s", p ? p + 5 : "");
		} else if (!strcmp(cmd, "stat")) {
			e->cmd = C_STAT;
			snprintf(e->arg, sizeof(e->arg), "%s", a1);
		} else if (!strcmp(cmd, "fbfail")) {
			e->cmd = C_FBFAIL;
			e->a = !strcmp(a1, "on");
		} else if (!strcmp(cmd, "quit")) {
			e->cmd = C_QUIT;
		} else {
			fprintf(stderr, "launcher: bad script command '%s'\n", cmd);
			exit(2);
		}
		nev++;
	}
	in_tool = 0;
}

static void host_stat(const char *label);
static void write_shot(const char *name, const frog_canvas_t *c);
static const frog_canvas_t *last_canvas;

/* ---- unit check: ui_marquee_next() against a brute-force scan ----
 * FROG_LAUNCHER_UNIT=marquee: for many text widths (overflow 1..48 px and
 * larger ones, plus names that fit), find every rest time at which
 * ui_marquee_px() changes, over the delay and three full periods, by
 * scanning it alone (no use of ui_marquee_next or of its phase logic):
 * steps of UNIT_STEP us, each change located to the exact microsecond by
 * bisection (a pixel lasts 33 ms, so a step holds at most one change; for
 * the shortest period, overflow 1 px, the change list is also checked
 * against a scan of every microsecond).  Then ui_marquee_next(rest) must equal the first
 * change after rest exactly, for rest = 0, around the delay, every change
 * time -1/0/+1 (all three periods: the wrap), rest times on the 60 Hz
 * frame grid in three start phases over the delay and the first period,
 * and pseudo-random rest times.  Prints "unit marquee: ..." lines and exits
 * 0 (all equal) or 1. */
#define UNIT_STEP 4999u
#define UNIT_MAXCH 8192

static uint64_t unit_ch[UNIT_MAXCH];

static int unit_changes(const char *s, int text_w, uint64_t horizon, uint64_t step)
{
	uint64_t u, prev = 0;
	int n = 0, p0 = ui_marquee_px(s, text_w, 0);

	for (u = step; u <= horizon; prev = u, u += step) {
		uint64_t lo = prev, hi = u; /* px(lo) == p0, px(hi) != p0 */
		int p = ui_marquee_px(s, text_w, u);

		if (p == p0)
			continue;
		while (hi - lo > 1) {
			uint64_t mid = lo + (hi - lo) / 2;

			if (ui_marquee_px(s, text_w, mid) == p0)
				lo = mid;
			else
				hi = mid;
		}
		if (n == UNIT_MAXCH)
			return -1;
		unit_ch[n++] = hi;
		p0 = p;
	}
	return n;
}

struct unit_q {
	const char *name;
	int over, text_w, n;
	unsigned long queries, fails;
};

/* ui_marquee_next(rest) against the first scanned change after rest */
static void unit_q(struct unit_q *q, uint64_t rest)
{
	uint64_t want = UINT64_MAX, got;
	int a = 0, b = q->n;

	while (a < b) {
		int m = (a + b) / 2;

		if (unit_ch[m] > rest)
			b = m;
		else
			a = m + 1;
	}
	if (a < q->n)
		want = unit_ch[a];
	else if (q->n)
		return; /* past the scanned range */
	got = ui_marquee_next(q->name, q->text_w, rest);
	q->queries++;
	if (got != want && q->fails++ < 10)
		printf("unit marquee: MISMATCH over=%d text_w=%d rest=%llu next=%llu brute=%llu\n", q->over, q->text_w,
		       (unsigned long long)rest, (unsigned long long)got, (unsigned long long)want);
}

static int unit_marquee(void)
{
	static const int overs[] = { 59, 60, 61, 89, 90, 91, 100, 151, 248, 300, 401 }; /* + 1..48 */
	static uint64_t exact[UNIT_MAXCH];
	const int nfit = 4, nsmall = 48, nover = (int)(sizeof(overs) / sizeof(overs[0]));
	char name[96];
	struct unit_q q = { name, 0, 0, 0, 0, 0 };
	unsigned long widths = 0;
	uint32_t lcg = 12345;
	int w, i, k, ph;

	memset(name, 'W', 56); /* 448 px */
	name[56] = 0;
	for (w = 0; w < nfit + nsmall + nover; w++) {
		int over = w < nfit ? -2 * w : w < nfit + nsmall ? w - nfit + 1 : overs[w - nfit - nsmall];
		uint64_t period = 2 * ((uint64_t)(over > 0 ? over : 0) * 1000000u / L_MARQUEE_PX_PER_S) +
				  2 * (uint64_t)L_MARQUEE_PAUSE_US;
		uint64_t horizon = L_MARQUEE_DELAY_US + 3 * period + 1000000u, last, r;

		q.over = over;
		q.text_w = frog_text_width(name, FROG_FONT_8x16) - over;
		widths++;
		q.n = unit_changes(name, q.text_w, horizon, UNIT_STEP);
		if (q.n < 0 || (over > 0 && q.n < 6) || (over <= 0 && q.n != 0)) {
			printf("unit marquee: FAIL over=%d: %d changes found\n", over, q.n);
			q.fails++;
			continue;
		}
		if (over == 1) {
			/* the one-change-per-step assumption, checked against a scan
			 * of every microsecond over the delay and the first period */
			int ne = 0, nc = 0, p0 = ui_marquee_px(name, q.text_w, 0), p;
			uint64_t u, lim = L_MARQUEE_DELAY_US + period + 1;

			for (u = 1; u <= lim && ne < UNIT_MAXCH; u++)
				if ((p = ui_marquee_px(name, q.text_w, u)) != p0) {
					exact[ne++] = u;
					p0 = p;
				}
			while (nc < q.n && unit_ch[nc] <= lim)
				nc++;
			if (ne != nc || ne < 3 || memcmp(exact, unit_ch, (size_t)ne * sizeof(exact[0]))) {
				printf("unit marquee: FAIL over=%d: stepped scan %d changes, 1 us scan %d\n", over, nc, ne);
				q.fails++;
			}
		}
		last = q.n ? unit_ch[q.n - 1] : horizon;
		unit_q(&q, 0);
		unit_q(&q, 1);
		unit_q(&q, L_MARQUEE_DELAY_US - 1);
		unit_q(&q, L_MARQUEE_DELAY_US);
		unit_q(&q, L_MARQUEE_DELAY_US + 1);
		for (k = 0; k + 1 < q.n; k++) {
			unit_q(&q, unit_ch[k] - 1);
			unit_q(&q, unit_ch[k]);
			unit_q(&q, unit_ch[k] + 1);
		}
		for (ph = 0; ph < 3; ph++) /* the cursor rested at 3 phases of a frame */
			for (r = (uint64_t)ph * 5555u; r < L_MARQUEE_DELAY_US + period + 100000u && r < last;
			     r += 50000u / 3u)
				unit_q(&q, r);
		for (i = 0; i < 400; i++) {
			lcg = lcg * 1103515245u + 12345u;
			unit_q(&q, (uint64_t)(lcg >> 4) % (last + 1));
		}
		if (over <= 0) /* fits: never changes, at any rest time */
			for (r = 0; r < 40000000u; r += 777777u)
				unit_q(&q, r);
	}
	printf("unit marquee: %s widths=%lu queries=%lu mismatches=%lu\n", q.fails ? "FAIL" : "PASS", widths,
	       q.queries, q.fails);
	return q.fails ? 1 : 0;
}

/* FROG_LAUNCHER_UNIT=wrap: ui_wrap() as the name panel calls it */
static int unit_wrap(const char *file)
{
	static char buf[16384];
	int fd = file ? open(file, O_RDONLY | O_CLOEXEC) : -1;
	ssize_t n;
	char *line, *nl;

	if (fd < 0) {
		printf("unit wrap: no input file\n");
		return 1;
	}
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n < 0)
		return 1;
	buf[n] = 0;
	for (line = buf; *line; line = nl + 1) {
		int starts[10], lens[10], k, i;

		nl = strchr(line, '\n');
		if (!nl)
			nl = line + strlen(line) - 1;
		else
			*nl = 0;
		k = ui_wrap(line, 16, 10, starts, lens);
		printf("unit wrap n=%d", k);
		for (i = 0; i < k; i++)
			printf(" %d:%d", starts[i], lens[i]);
		printf("\n");
	}
	return 0;
}

/* ---- the sound device's stand-in (frog_snd.h io) ---- */

#define PCM_FD 9999
#define PCM_LAG_US 40000u /* the driver's own zeros */
static struct {
	int open, run, stuck;
	uint64_t end;       /* when the last frame written has been played */
	uint64_t queued;    /* frames written before START */
	unsigned rate;
} pcm = { .rate = 44100 };

static int pcm_open(const char *path, int flags)
{
	const char *s = getenv("FROG_LAUNCHER_PCM");

	(void)path;
	(void)flags;
	if (s && !strcmp(s, "none")) {
		host_log("pcm open failed t_us=%llu", (unsigned long long)host_now());
		errno = ENODEV;
		return -1;
	}
	host_log("pcm open t_us=%llu%s", (unsigned long long)host_now(), pcm.open ? " TWICE" : "");
	pcm.open = 1;
	pcm.run = 0;
	pcm.queued = 0;
	pcm.stuck = s && !strcmp(s, "stuck");
	return PCM_FD;
}

static int pcm_close(int fd)
{
	(void)fd;
	host_log("pcm close t_us=%llu%s", (unsigned long long)host_now(), pcm.run ? " RUNNING" : "");
	pcm.open = pcm.run = 0;
	return 0;
}

static int pcm_ioctl(int fd, unsigned long req, void *arg)
{
	uint64_t now = host_now();

	(void)fd;
	if (req == SNDRV_PCM_IOCTL_PREPARE) {
		host_log("pcm prepare t_us=%llu%s", (unsigned long long)now, pcm.run ? " RUNNING" : "");
		pcm.queued = 0;
	} else if (req == SNDRV_PCM_IOCTL_START) {
		host_log("pcm start t_us=%llu queued=%llu", (unsigned long long)now,
			 (unsigned long long)pcm.queued);
		pcm.run = 1;
		pcm.end = now + PCM_LAG_US + pcm.queued * 1000000u / pcm.rate;
	} else if (req == SNDRV_PCM_IOCTL_DROP) {
		if (pcm.run)
			host_log("pcm drop t_us=%llu left_us=%lld", (unsigned long long)now,
				 pcm.end > now ? (long long)(pcm.end - now) : 0ll);
		pcm.run = 0;
		pcm.queued = 0;
	} else if (req == SNDRV_PCM_IOCTL_DELAY) {
		snd_pcm_sframes_t *d = arg;

		*d = pcm.stuck ? 4096 :
		     pcm.end > now ? (snd_pcm_sframes_t)((pcm.end - now) * pcm.rate / 1000000u) : 0;
	}
	return 0;
}

static ssize_t pcm_write(int fd, const void *data, size_t size)
{
	const int16_t *s = data;
	size_t n = size / 2, i, lead = 0, tail = 0;
	unsigned cross = 0;
	int peak = 0;
	uint64_t now = host_now(), at;

	(void)fd;
	while (lead < n && !s[lead])
		lead++;
	while (tail < n - lead && !s[n - 1 - tail])
		tail++;
	for (i = 0; i < n; i++) {
		int v = s[i] < 0 ? -s[i] : s[i];

		if (v > peak)
			peak = v;
		if (i && (s[i] < 0) != (s[i - 1] < 0))
			cross++;
	}
	if (pcm.run) {
		at = pcm.end > now + PCM_LAG_US ? pcm.end : now + PCM_LAG_US;
		pcm.end = at + n * 1000000u / pcm.rate;
	} else {
		at = now + PCM_LAG_US + pcm.queued * 1000000u / pcm.rate;
		pcm.queued += n;
	}
	if (peak)
		host_log("pcm write t_us=%llu n=%zu lead=%zu tail=%zu peak=%d at_us=%llu hz=%llu",
			 (unsigned long long)now, n, lead, tail, peak,
			 (unsigned long long)(at + lead * 1000000u / pcm.rate),
			 (unsigned long long)cross * pcm.rate / 2u / (n - lead - tail));
	return (ssize_t)size;
}

void host_snd_init(void)
{
	static const struct frog_snd_io io = { pcm_open, pcm_close, pcm_ioctl, pcm_write };

	frog_snd_set_io(&io);
}

void host_init(void)
{
	const char *s;

	if ((s = getenv("FROG_LAUNCHER_UNIT")) && !strcmp(s, "marquee"))
		exit(unit_marquee());
	if ((s = getenv("FROG_LAUNCHER_UNIT")) && !strcmp(s, "wrap"))
		exit(unit_wrap(getenv("FROG_LAUNCHER_UNIT_ARG")));
	vclock = (s = getenv("FROG_LAUNCHER_VCLOCK")) && atoi(s) > 0;
	fixed60 = (s = getenv("FROG_LAUNCHER_FIXED60")) && atoi(s) > 0;
	if ((s = getenv("FROG_LAUNCHER_SHOTS")) && *s)
		snprintf(shots_dir, sizeof(shots_dir), "%s", s);
	if ((s = getenv("FROG_LAUNCHER_MAX_FRAMES")))
		max_frames = strtoull(s, NULL, 10);
	if ((s = getenv("FROG_LAUNCHER_SCRIPT")) && *s)
		load_script(s);
	host_log("init vclock=%d fixed60=%d events=%d", vclock, fixed60, nev);
	/* frame-0 events act before the launcher's first scan: "0 pad A" is
	 * a button held at power-on */
	host_frame_begin(0);
}

/* "<frame> look <n> <buttons>": from the n-th look at the pad on that a frame
 * takes while a list opens.  5 ms go by before each look, as long as the script has
 * more of them for that frame; without any no time does. */
static ev_t looks[64];
static int nlooks, lookpos, looked;

void host_look(void)
{
	if (lookpos >= nlooks)
		return;
	vnow += 5000;
	looked++;
	while (lookpos < nlooks && looks[lookpos].a <= looked)
		frog_pad_inject(looks[lookpos++].mask);
}

void host_frame_begin(uint64_t frame)
{
	if (lookpos < nlooks)
		host_log("looks left over: %d", nlooks - lookpos);
	nlooks = lookpos = looked = 0;
	frog_mark("host: f=%llu t_us=%llu", (unsigned long long)frame,
		  (unsigned long long)(vclock ? vnow : frog_now_us()));
	if (frame >= 1 && !counting) {
		counting = 1; /* start-up (arena, first scan) is over */
		base_live = live_bytes;
	} else if (counting) {
		/* between frames the heap must be back at its start-up size */
		long d = (long)live_bytes - (long)base_live;

		if (d < 0)
			d = -d;
		if (d > live_drift_max)
			live_drift_max = d;
	}
	while (evpos < nev && evs[evpos].frame <= frame) {
		ev_t *e = &evs[evpos++];

		switch (e->cmd) {
		case C_PAD:
			frog_pad_inject(e->mask);
			break;
		case C_LOOK:
			if (nlooks < 64)
				looks[nlooks++] = *e;
			break;
		case C_ONRETURN:
			onreturn_mask = e->mask;
			onreturn_set = 1;
			break;
		case C_BATT:
			frog_batt_inject_raw(e->a, e->b);
			break;
		case C_SHOT:
			if (e->frame < frame && last_canvas)
				write_shot(e->arg, last_canvas); /* slept through: the screen then */
			else if (nshots < 8)
				snprintf(shot_names[nshots++], sizeof(shot_names[0]), "%s", e->arg);
			break;
		case C_LOADSHOT:
			snprintf(loadshot_name, sizeof(loadshot_name), "%s", e->arg);
			break;
		case C_NOTE:
			host_log("note %s", e->arg);
			break;
		case C_STAT:
			host_stat(e->arg);
			break;
		case C_FBFAIL:
			fb_open_fail = e->a;
			break;
		case C_QUIT:
			quit_now = 1;
			break;
		}
	}
}

static int write_fd = -1;

static void png_write(void *ctx, void *data, int size)
{
	(void)ctx;
	if (write_fd >= 0 && size > 0)
		(void)!write(write_fd, data, (size_t)size);
}

/* The screenshot is the presented image (the shadow of every present);
 * it is compared with the canvas the launcher drew. */
static void write_shot(const char *name, const frog_canvas_t *c)
{
	static uint8_t rgb[FROG_SCREEN_W * FROG_SCREEN_H * 3];
	char path[FROG_PATH_MAX * 2];
	int i, n = FROG_SCREEN_W * FROG_SCREEN_H, diff_rows = 0, first_diff = -1, y;

	for (y = 0; y < FROG_SCREEN_H; y++)
		if (memcmp(shadow + (size_t)y * FROG_SCREEN_W, c->px + (size_t)y * (size_t)c->stride,
			   FROG_SCREEN_W * sizeof(uint16_t))) {
			if (first_diff < 0)
				first_diff = y;
			diff_rows++;
		}
	for (i = 0; i < n; i++) {
		uint16_t p = shadow[i];
		unsigned r5 = p >> 11, g6 = (p >> 5) & 0x3f, b5 = p & 0x1f;

		rgb[3 * i] = (uint8_t)(r5 << 3 | r5 >> 2);
		rgb[3 * i + 1] = (uint8_t)(g6 << 2 | g6 >> 4);
		rgb[3 * i + 2] = (uint8_t)(b5 << 3 | b5 >> 2);
	}
	snprintf(path, sizeof(path), "%s/%s.png", shots_dir, name);
	write_fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (write_fd < 0) {
		host_log("shot %s failed errno=%d", path, errno);
		return;
	}
	in_tool = 1;
	stbi_write_png_to_func(png_write, NULL, FROG_SCREEN_W, FROG_SCREEN_H, 3, rgb, FROG_SCREEN_W * 3);
	in_tool = 0;
	close(write_fd);
	write_fd = -1;
	if (diff_rows)
		host_log("shot %s canvas=differs rows=%d first=%d", name, diff_rows, first_diff);
	else
		host_log("shot %s canvas=match", name);
}

int host_frame_end(uint64_t frame, const frog_canvas_t *c)
{
	int i;

	last_canvas = c;
	for (i = 0; i < nshots; i++)
		write_shot(shot_names[i], c);
	nshots = 0;
	if (quit_now || (max_frames && frame + 1 >= max_frames)) {
		unsigned dec, ev, used;

		art_stats(&dec, &ev, &used);
		host_log("art decodes=%u evictions=%u slots=%u", dec, ev, used);
		host_log("quit frame=%llu heap_live=%zu base_live=%zu live_drift_max=%ld blocks=%ld "
			 "allocs=%lu outside_decode=%lu outside_big=%lu decode_allocs=%lu decode_peak=%zu "
			 "presents=%lu rows=%lu present_closed=%lu fb_opens=%lu fb_closes=%lu",
			 (unsigned long long)frame, live_bytes, base_live, live_drift_max, live_blocks,
			 n_allocs, n_outside, n_outside_big, n_decode_allocs, decode_peak, n_presents,
			 n_present_rows, n_present_closed, n_fb_opens, n_fb_closes);
		return 1;
	}
	return 0;
}

void host_before_spawn(const frog_canvas_t *c)
{
	host_log("spawn fb_open=%d", fb_is_open);
	if (loadshot_name[0]) {
		write_shot(loadshot_name, c);
		loadshot_name[0] = 0;
	}
}

void host_child_returned(void)
{
	if (vclock)
		vnow += 1000000;
	if (onreturn_set) {
		frog_pad_inject(onreturn_mask);
		onreturn_set = 0;
	}
}

static int count_fds(void)
{
	DIR *d = opendir("/proc/self/fd");
	struct dirent *e;
	int n = 0;

	if (!d)
		return -1;
	while ((e = readdir(d)))
		if (e->d_name[0] != '.')
			n++;
	closedir(d);
	return n - 1; /* the directory's own descriptor */
}

void host_cycle_report(unsigned launches)
{
	unsigned dec, ev, used;
	int fds;

	in_tool = 1;
	fds = count_fds();
	in_tool = 0;
	art_stats(&dec, &ev, &used);
	host_log("cycle n=%u fds=%d heap_live=%zu blocks=%ld outside_decode=%lu outside_big=%lu "
		 "decodes=%u evictions=%u slots=%u presents=%lu present_closed=%lu",
		 launches, fds, live_bytes, live_blocks, n_outside, n_outside_big, dec, ev, used,
		 n_presents, n_present_closed);
}

static void host_stat(const char *label)
{
	unsigned dec, ev, used;
	int fds;

	in_tool = 1;
	fds = count_fds();
	in_tool = 0;
	art_stats(&dec, &ev, &used);
	host_log("stat %s presents=%lu rows=%lu present_closed=%lu fds=%d heap_live=%zu "
		 "live_drift_max=%ld outside_decode=%lu outside_big=%lu decodes=%u evictions=%u slots=%u",
		 label, n_presents, n_present_rows, n_present_closed, fds, live_bytes, live_drift_max,
		 n_outside, n_outside_big, dec, ev, used);
}
