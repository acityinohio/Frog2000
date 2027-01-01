/* SPDX-License-Identifier: MIT
 *
 * frog_screen.c: screen modes (frog_screen.h; docs/design.md 6.11).
 *
 * F(mode) below is a port of the screen service's panel_rgb_engine_prepare()
 * (panel_lcd_setup_enable, panel_rgb_output_mux_enable, panel_vou_rgb_enable)
 * and panel_rgb_controller_connect() (frog2k-linux userspace/sf2000-screen.c,
 * SPDX MIT), write for write; only the timing words, VOU 0x094 / 0x1b8 and
 * the clock select bits 18:16 of 0xb88003c8 (written in the same write as
 * the source select) depend on the mode (and, with Follow, on the game's
 * rate).  Both modes stream 320 x 240 with
 * MADCTL 0x70, the boot loader's value.  F(Stock) is the boot sequence.
 */
#define _GNU_SOURCE
#include "frog_screen.h"
#include "frog_follow.h"
#include "frog_gscan.h"
#include "frog_panel.h"
#include "frog_hw.h"
#include "frog_log.h"
#include "frog_sys.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

struct mdef {
	const char *key, *name;
	unsigned h_total, vmin, vmax;
	uint32_t w014, w024, w094, w1b8;
	unsigned sel;      /* 0xb88003c8 bits 18:16 */
	uint32_t clk;      /* pixel clock, Hz */
};

#define WIN_W 320u
#define WIN_H 240u

static const struct mdef M[FROG_SCREEN_MODES] = {
	{ "stock", "Stock", 444, 304, 304, 0x028e000au, 0x011e002eu, 0x140, 320, 0, 6600000u },
	{ "smooth", "Smooth", 444, 330, 420, 0x028e000au, 0x011e002eu, 0x140, 320, 1, 9000000u },
};

const char *frog_screen_key(int mode)
{
	return mode >= 0 && mode < FROG_SCREEN_MODES ? M[mode].key : "?";
}

const char *frog_screen_name(int mode)
{
	return mode >= 0 && mode < FROG_SCREEN_MODES ? M[mode].name : "?";
}

unsigned frog_screen_vtotal(int mode, double fps)
{
	double v;

	if (mode < 0 || mode >= FROG_SCREEN_MODES)
		return 0;
	if (mode == FROG_SCREEN_STOCK)
		return 304;
	/*
	 * Smooth was checked on the console at about 60 Hz: only games of
	 * that rate get it (NTSC 59.7-60.1 Hz).  A 50 Hz (PAL) game would run a
	 * blanking the panel never saw (405 lines instead of 337) and stays in
	 * Stock [MODEL only].
	 */
	if (!(fps >= FROG_SCREEN_FPS_MIN && fps <= FROG_SCREEN_FPS_MAX))
		return 0;
	v = (double)M[mode].clk / ((double)M[mode].h_total * fps);
	if (v < M[mode].vmin || v >= M[mode].vmax + 1)
		return 0;
	return (unsigned)v;
}

uint64_t frog_screen_period_ns(int mode, unsigned v)
{
	if (mode < 0 || mode >= FROG_SCREEN_MODES)
		return 0;
	return (uint64_t)M[mode].h_total * v * 1000000000ull / M[mode].clk;
}

/* The 9 MHz totals that give a game's own rate (Follow): no line is shorter
 * than Smooth's 444 and no frame shorter than Stock's 304 lines. */
int frog_screen_follow_total(double fps, unsigned *h, unsigned *v)
{
	static const struct { uint16_t h, v; } T[] = {
		{ 447, 336 },   /* 59.9233: Mega Drive */
		{ 487, 308 },   /* 60.0016: 60.0 */
		{ 491, 305 },   /* 60.0982: NES, Super NES (60.0988) */
		{ 458, 329 },   /* 59.7284: Game Boy, GBA */
		{ 490, 307 },   /* 59.8285: PC Engine (59.8261; its core says 59.82) */
	};
	unsigned i;

	for (i = 0; i < sizeof(T) / sizeof(T[0]); i++) {
		const double r = 9000000.0 / ((double)T[i].h * T[i].v * fps);

		if (r > 1.0 - FROG_SCREEN_FOLLOW_PPM * 1e-6 && r < 1.0 + FROG_SCREEN_FOLLOW_PPM * 1e-6) {
			*h = T[i].h;
			*v = T[i].v;
			return 0;
		}
	}
	return -1;
}

#ifdef FROG_HOST
#define LOG_PATH FROG_SD "/system/frog2000-log.txt"
#define SAFE_PATH FROG_SD "/.run-frog2000-safe"
#else
#define LOG_PATH FROG_SCREEN_LOG
#define SAFE_PATH FROG_SCREEN_SAFE
#endif

int frog_screen_trim_of(const char *text, unsigned len)
{
	unsigned i = 0, digits = 0;
	int v = 0, neg = 0;

	while (i < len && (text[i] == ' ' || text[i] == '\t'))
		i++;
	if (i < len && (text[i] == '-' || text[i] == '+'))
		neg = text[i++] == '-';
	for (; i < len && text[i] >= '0' && text[i] <= '9' && digits < 4u; i++, digits++)
		v = v * 10 + (text[i] - '0');
	while (i < len && (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n'))
		i++;
	return i == len && digits && v <= FROG_TEAR_TRIM_FILE_MAX ? (neg ? -v : v) : FROG_SCREEN_TRIM;
}

int frog_screen_trim_file(void)
{
	char t[32];
	const int fd = open(FROG_TEAR_TRIM_FILE, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return FROG_SCREEN_TRIM;
	n = read(fd, t, sizeof(t));
	close(fd);
	return n > 0 && n < (ssize_t)sizeof(t) ? frog_screen_trim_of(t, (unsigned)n) : FROG_SCREEN_TRIM;
}

static int exists(const char *p)
{
	return access(p, F_OK) == 0;
}

const char *frog_screen_forced(void)
{
	if (exists(FROG_SCREEN_OFF_FLAG))
		return "off";
	if (exists(FROG_NOFLIP_FLAG))
		return "noflip";
	if (exists(SAFE_PATH))
		return "safe";
	if (exists(FROG_SCREEN_BROKEN))
		return "broken";
	{
		/* the fallback image (HZ 250, no high-resolution timers) */
		struct timespec r;

		if (clock_getres(CLOCK_MONOTONIC, &r) == 0 && (r.tv_sec || r.tv_nsec > 1000000))
			return "fallback";
	}
	return NULL;
}

void frog_screen_safe(void)
{
	close(open(SAFE_PATH, O_WRONLY | O_CREAT | O_CLOEXEC, 0644));
}

/* ---- guard arithmetic (frog_screen.h) ---- */

uint32_t frog_screen_expect_ticks(uint32_t stock_ticks, int mode, unsigned h, unsigned v)
{
	uint64_t num, den;

	if (mode < 0 || mode >= FROG_SCREEN_MODES)
		return 0;
	/* Pm = Ps * (h v / clk) / (444 * 304 / 6.6 MHz) */
	num = (uint64_t)stock_ticks * h * v * (M[0].clk / 100u);
	den = (uint64_t)M[0].h_total * 304u * (M[mode].clk / 100u);
	return (uint32_t)((num + den / 2u) / den);
}

int32_t frog_screen_ppm(uint32_t got, uint32_t want)
{
	int64_t d = (int64_t)got - (int64_t)want;

	if (!want)
		return INT32_MAX;
	d = d * 1000000 / (int64_t)want;
	return d > INT32_MAX ? INT32_MAX : d < -INT32_MAX ? -INT32_MAX : (int32_t)d;
}

static int32_t iabs32(int32_t x)
{
	return x < 0 ? -x : x;
}

const char *frog_screen_period_verdict(int mode, unsigned h, unsigned v, uint32_t stock_ticks,
				       uint32_t p, uint64_t span_ns, int32_t *ratio_ppm,
				       int32_t *abs_ppm)
{
	int32_t r = 0, a = 0;
	const char *why = NULL;

	if (mode == FROG_SCREEN_STOCK) {
		a = frog_screen_ppm((uint32_t)(span_ns / 8u),
				    (uint32_t)frog_screen_period_ns(FROG_SCREEN_STOCK, 304));
		if (stock_ticks) {
			r = frog_screen_ppm(p, stock_ticks);
			if (iabs32(r) > FROG_SCREEN_RATIO_PPM)
				why = "period";
		} else if (iabs32(a) > FROG_SCREEN_ABS_PPM) {
			why = "clock";
		}
	} else {
		r = frog_screen_ppm(p, frog_screen_expect_ticks(stock_ticks, mode, h, v));
		if (!stock_ticks || iabs32(r) > FROG_SCREEN_RATIO_PPM)
			why = "period";
	}
	if (ratio_ppm)
		*ratio_ppm = r;
	if (abs_ppm && mode == FROG_SCREEN_STOCK)
		*abs_ppm = a;
	return why;
}

/* ---- state ---- */

static int cur;                 /* current mode */
static unsigned cur_v = 304, cur_h = 444;
static int failed[FROG_SCREEN_MODES];
static char code[12] = "-";
static struct frog_screen_stats st;

static void set_code(const char *c)
{
	snprintf(code, sizeof(code), "%s", c);
}

int frog_screen_mode(void)
{
	return cur;
}

const char *frog_screen_code(void)
{
	return code;
}

int frog_screen_failed(int mode)
{
	return mode > 0 && mode < FROG_SCREEN_MODES && failed[mode];
}

void frog_screen_get_stats(struct frog_screen_stats *s)
{
	*s = st;
	s->mode = cur;
	s->v_total = cur_v;
	s->h_total = cur_h;
	snprintf(s->code, sizeof(s->code), "%s", code);
}

uint32_t frog_screen_period_us(void)
{
	return cur ? cur_h * cur_v / (M[cur].clk / 1000000u) : 0;
}

static void log_append(const char *line, int n)
{
	struct stat sb;
	int fd;

	if (n <= 0)
		return;
	if (stat(LOG_PATH, &sb) == 0 && sb.st_size > 256 * 1024)
		return; /* bounded: a card is not a log store */
	fd = open(LOG_PATH, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	if (fd < 0)
		return;
	/* on the card before the player exits: a power-off at the launcher
	 * (and QEMU's quit) must not lose the session's line.  A failure is
	 * nothing: the log is information only. */
	(void)frog_log_write(fd, line, (size_t)n);
	close(fd);
}

void frog_screen_log_session(const char *req, double hz, const char *extra)
{
	static char line[2000];
	int n;

	n = snprintf(line, sizeof(line),
		     "display req=%s mode=%s code=%s hz=%.3f period_us=%u vs_us=%u txn_us=%u "
		     "rearms=%u rearm_gap_max=%u placed=%u late_txn=%u "
		     "irq_max_us=%u enters=%u switch_ms=%u cnt_khz=%u cal_w=%u/%u stock_ticks=%u "
		     "mode_ticks=%u ratio_ppm=%d abs_ppm=%d low_ppm=%d%s%s\n",
		     req ? req : "-", M[cur].key, code, hz, st.period_us, st.vs_us, st.txn_us,
		     st.rearms, st.rearm_gap_max, st.placed, st.late_txn,
		     st.irq_masked_max_us, st.enters, st.switch_ms, st.cnt_khz, st.cal_wa, st.cal_wb,
		     st.stock_ticks, st.mode_ticks, (int)st.ratio_ppm, (int)st.abs_ppm,
		     (int)st.low_ppm, extra ? " " : "", extra ? extra : "");
	if (n >= (int)sizeof(line)) {
		n = (int)sizeof(line) - 1;
		line[n - 1] = '\n';
	}
	log_append(line, n);
}

#ifndef FROG_HOST

#define SYS 0xb8800000u
#define VOU 0xb8808000u

static uint32_t frames_since;   /* frames since the last re-arm */

static inline uint32_t srd(uint32_t o) { return *frog_reg(SYS + o); }
static inline void swr(uint32_t o, uint32_t v) { *frog_reg(SYS + o) = v; }
static inline uint32_t vrd(uint32_t o) { return *frog_reg(VOU + o); }
static inline void vwr(uint32_t o, uint32_t v) { *frog_reg(VOU + o) = v; }

/* F(mode): see the file comment. */
static void F(int mode, unsigned h, unsigned v)
{
	static const uint32_t vpo_cmd[] = {
		0x00000010u, 0x01000011u, 0x00000012u, 0x00000013u, 0x00000014u,
		0x01000015u, 0x00000016u, 0x01000017u, 0x00000018u, 0x01000019u,
	};
	const struct mdef *m = &M[mode];
	uint32_t x;
	unsigned i;

	/* panel_lcd_setup_enable() */
	swr(0x094, srd(0x094) | (1u << 16));
	/* panel_rgb_output_mux_enable() */
	swr(0x064, srd(0x064) | (1u << 9) | (1u << 10));
	swr(0x094, srd(0x094) | (1u << 16));
	swr(0x444, srd(0x444) & ~((3u << 4) | (3u << 20)));
	swr(0x448, srd(0x448) & ~((3u << 0) | (3u << 4) | (0xfu << 12) | (3u << 16) | (3u << 18)));
	swr(0x44c, srd(0x44c) & ~0x70000777u);
	/* panel_vou_rgb_enable() */
	vwr(0x1ec, 0x00010000u);
	vwr(0x1e4, 0x016c6800u);
	vwr(0x1e4, 0x016ca000u);
	vwr(0x234, 0xa13c7c00u);
	vwr(0x234, 0xa13c7b00u);
	vwr(0x190, 0x00000001u);
	vwr(0x190, 0x00000001u);
	vwr(0x190, 0x00800001u);
	vwr(0x190, 0x00800001u);
	vwr(0x190, 0x00800001u);
	vwr(0x19c, 0);
	vwr(0x19c, 0);
	vwr(0x190, 0x00800001u);
	for (i = 0; i < sizeof(vpo_cmd) / sizeof(vpo_cmd[0]); i++)
		vwr(0x14c, vpo_cmd[i]);
	vwr(0x190, 0x00800101u);
	vwr(0x1b8, m->w1b8);
	vwr(0x188, 0x00108080u);
	vwr(0x18c, 0);
	vwr(0x190, 0x00800101u);
	for (i = 0; i < 8; i++) {
		vwr(0x194, 0x00000800u + i * 0x100u);
		vwr(0x198, 0x0000000fu);
	}
	vwr(0x194, 0);
	vwr(0x194, 0x00010000u);
	vwr(0x1dc, 0);
	vwr(0x190, 0x00800100u);
	vwr(0x000, 0x00000011u);
	vwr(0x000, 0x00000001u);
	vwr(0x084, 0x00127002u);
	vwr(0x084, 0x00127002u);
	vwr(0x084, 0x00127102u);
	vwr(0x084, 0x00127102u);
	vwr(0x080, 0x00020502u);
	vwr(0x080, 0x00020102u);
	vwr(0x07c, 0);
	vwr(0x080, 0x00020102u);
	vwr(0x084, 0x00127102u);
	vwr(0x07c, 0x00010000u);
	vwr(0x080, 0x00030102u);
	vwr(0x084, 0x00137102u);
	vwr(0x07c, 0x00010000u);
	vwr(0x080, 0x00030102u);
	vwr(0x084, 0x00137102u);
	vwr(0x080, 0x00030102u);
	vwr(0x084, 0x00137102u);
	vwr(0x004, 0x00122914u);
	vwr(0x030, 0x00000038u);
	vwr(0x030, 0x000a0038u);
	vwr(0x084, 0x00137102u);
	vwr(0x084, 0x00137102u);
	vwr(0x084, 0x00137102u);
	vwr(0x000, 0x00000011u);
	vwr(0x064, 0x0037012au);
	vwr(0x068, 0x021d0089u);
	vwr(0x06c, 0x000001cbu);
	vwr(0x080, 0x00030302u);
	vwr(0x080, 0x00030702u);
	vwr(0x094, m->w094);
	vwr(0x080, 0x00030702u);
	vwr(0x084, 0x00137102u);
	vwr(0x084, 0x00137102u);
	vwr(0x084, 0x00137102u);
	x = srd(0x078) | 0x00083700u;
	swr(0x078, x);
	x &= ~(1u << 19);
	swr(0x078, x);
	swr(0x3c8, (srd(0x3c8) & ~0x00070777u) | (m->sel << 16));
	vwr(0x00c, (v << 16) | 2u * h);
	vwr(0x010, 0x00040000u | 2u * h);
	vwr(0x040, 0x00040000u | 2u * h);
	vwr(0x014, m->w014);
	vwr(0x044, m->w014);
	vwr(0x018, (0x24u << 16) | v);
	vwr(0x048, (0x24u << 16) | v);
	vwr(0x01c, 0x07ff07ffu);
	vwr(0x04c, 0x07ff07ffu);
	vwr(0x020, 0x00001fffu);
	vwr(0x050, 0x00001fffu);
	vwr(0x024, m->w024);
	vwr(0x054, m->w024);
	vwr(0x028, 0x07ff07ffu);
	vwr(0x058, 0x07ff07ffu);
	vwr(0x02c, (v << 16) | 0x07ffu);
	vwr(0x05c, (v << 16) | 0x07ffu);
	vwr(0x000, 0x00000015u);
	vwr(0x000, 0x00000015u);
	vwr(0x1ec, 0x00050000u);
	vwr(0x1ec, 0x00050000u);
	/* panel_rgb_controller_connect() */
	{
		uint32_t ctrl = vrd(0x084) & ~(1u << 8);
		uint32_t md = (vrd(0x000) & ~0xffu) | 0x15u;

		vwr(0x084, ctrl);
		vwr(0x000, md);
	}
}

/* ---- L08 measurements ---- */

static uint32_t line_us_x8(int mode)
{
	return (uint32_t)(8ull * (mode ? cur_h : 444u) * 1000000ull / M[mode].clk);
}

/* bounded wait: 3 periods of the slower of the two modes, at most 62 ms */
#define EDGE_MAX_US 62000u

static void irq_note(uint32_t us)
{
	if (us > st.irq_masked_max_us)
		st.irq_masked_max_us = us;
}

static int sort_u32(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;

	return x < y ? -1 : x > y;
}

static uint64_t mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

/* Round 5 guard (docs/design.md 6.11 "Guard"): every go/no-go decision is a ratio
 * of Count ticks, so the calibration cancels.  Ps: the Stock period in
 * ticks, measured by the guard of this process (0: not measured). */
static uint32_t stock_ticks;

/* 9 falling edges: the median of the 8 intervals in ticks, and the span of
 * the 8 frames in CLOCK_MONOTONIC (read straight after the first and the
 * last edge).  0, or -1 when the stream is dead. */
static int measure_ticks(uint32_t *p, uint64_t *span_ns)
{
	uint32_t e[9], d[8];
	uint64_t t0 = 0, t1 = 0;
	int i;

	for (i = 0; i < 9; i++) {
		if (frog_panel_wait_fall(EDGE_MAX_US, &e[i]) < 0)
			return -1;
		if (i == 0)
			t0 = mono_ns();
		else if (i == 8)
			t1 = mono_ns();
	}
	for (i = 0; i < 8; i++)
		d[i] = e[i + 1] - e[i];
	qsort(d, 8, sizeof(d[0]), sort_u32);
	*p = d[3] / 2u + d[4] / 2u + (d[3] & d[4] & 1u);
	*span_ns = t1 - t0;
	return 0;
}

/* One masked low-time measurement around the next falling edge, in ticks;
 * 0 when the stream is dead. */
static uint32_t measure_low_once(uint32_t period_ticks)
{
	uint32_t e0, now, flags, f, r, c0;
	uint32_t lead = 300u, lead_t = frog_panel_us_ticks(lead);

	if (frog_panel_wait_fall(EDGE_MAX_US, &e0) < 0)
		return 0;
	if (period_ticks < 2u * lead_t)
		period_ticks = 2u * lead_t;
	/* spin (unmasked) until shortly before the predicted next edge */
	do
		now = frog_panel_count();
	while (now - e0 + lead_t < period_ticks && frog_panel_count_us(e0, now) < EDGE_MAX_US);
	flags = frog_panel_irq_save();
	c0 = frog_panel_count();
	if (frog_panel_wait_fall(2u * lead, &f) < 0 ||
	    frog_panel_wait_level(1, 3000u - frog_panel_count_us(c0, f)) < 0) {
		uint32_t m = frog_panel_count_us(c0, frog_panel_count());

		frog_panel_irq_restore(flags);
		irq_note(m);
		return 0;
	}
	r = frog_panel_count();
	frog_panel_irq_restore(flags);
	irq_note(frog_panel_count_us(c0, r));
	return r - f;
}

/* low / period against 36 / v, in ppm */
static int32_t low_ppm(uint32_t low, uint32_t p, unsigned v)
{
	return frog_screen_ppm((uint32_t)(((uint64_t)low * v) >> 4),
			       (uint32_t)(((uint64_t)36u * p) >> 4));
}

/* Period and low time, one retry after 2 frames.  Stock: against the
 * guard's Ps when it exists (1 %), else the absolute span in
 * CLOCK_MONOTONIC (5 %: catches another clock tree, not timer noise;
 * code "clock").  Another mode: the tick ratio to Ps (1 %).  The low time
 * as a fraction of the period, 36 / v within 5 % (best 2 of 3).
 * Returns NULL or a code. */
static const char *check_timing(int mode, unsigned v)
{
	int attempt;
	const char *why = "dead";

	for (attempt = 0; attempt < 2; attempt++) {
		uint32_t p, l[3];
		uint64_t span;
		int i, ok = 0;

		if (attempt) {
			(void)frog_panel_wait_fall(EDGE_MAX_US, NULL);
			(void)frog_panel_wait_fall(EDGE_MAX_US, NULL);
		}
		if (measure_ticks(&p, &span) < 0) {
			st.period_us = 0;
			why = "dead";
			continue;
		}
		st.mode_ticks = p;
		st.period_us = frog_panel_count_us(0, p);
		why = frog_screen_period_verdict(mode, mode ? cur_h : 444u, v, stock_ticks, p, span, &st.ratio_ppm,
						 &st.abs_ppm);
		if (why)
			continue;
		for (i = 0; i < 3; i++) {
			l[i] = measure_low_once(p);
			ok += l[i] && iabs32(low_ppm(l[i], p, v)) <= FROG_SCREEN_LOW_PPM;
		}
		qsort(l, 3, sizeof(l[0]), sort_u32);
		st.vs_us = frog_panel_count_us(0, l[1]);
		st.low_ppm = low_ppm(l[1], p, v);
		if (ok >= 2)
			return NULL;
		why = "low";
	}
	return why;
}

static void read_regs(void)
{
	static const uint32_t vo[7] = { 0x00c, 0x010, 0x014, 0x018, 0x024, 0x02c, 0x000 };
	static const uint32_t so[3] = { 0x078, 0x3c8, 0x4a4 };
	int i;

	for (i = 0; i < 7; i++)
		st.regs[i] = vrd(vo[i]);
	for (i = 0; i < 3; i++)
		st.regs[7 + i] = srd(so[i]);
}

static int regs_are(unsigned h, unsigned v)
{
	return vrd(0x00c) == ((v << 16) | 2u * h) && vrd(0x010) == (0x00040000u | 2u * h);
}

/* ---- transactions ---- */

/* Pads to GPIO at an L08 falling edge (the long transaction's start).
 * 0, or -ETIMEDOUT (no edge: pads go to GPIO at once). */
static int pads_gpio_at_edge(void)
{
	uint32_t flags, c0;
	int r = frog_panel_wait_fall(EDGE_MAX_US, NULL);

	flags = frog_panel_irq_save();
	c0 = frog_panel_count();
	frog_panel_pads_gpio();
	irq_note(frog_panel_count_us(c0, frog_panel_count()));
	frog_panel_irq_restore(flags);
	return r;
}

static void note_txn(int us, int late)
{
	if (us > 0 && (uint32_t)us > st.txn_us)
		st.txn_us = (uint32_t)us;
	irq_note(us > 0 ? (uint32_t)us : 0);
	if (late)
		st.late_txn++;
}

/* Short transaction (MADCTL if >= 0, window, RAMWR, pads PRGB) at the
 * next L08-low moment: at most 8 tries, 100 ms.  1 ok, 0 late, <0 dead. */
static int txn_retry(int mode, int madctl)
{
	uint64_t t0 = frog_now_us();
	int tries;

	for (tries = 0; tries < 8 && frog_now_us() - t0 < 100000u; tries++) {
		int late = 0, us;

		if (frog_panel_wait_fall(EDGE_MAX_US, NULL) < 0)
			continue;
		us = frog_panel_txn_short(madctl, WIN_W, WIN_H,
					  line_us_x8(mode), &late);
		if (us == -EAGAIN)
			continue;
		note_txn(us, late);
		return late ? 0 : 1;
	}
	return -ETIMEDOUT;
}

/* The same transaction without waiting for L08 (dead stream). */
static void txn_blind(int madctl)
{
	uint32_t flags = frog_panel_irq_save(), c0 = frog_panel_count();

	frog_panel_pads_gpio();
	if (madctl >= 0) {
		frog_panel_cmd(0x36);
		frog_panel_data((uint8_t)madctl);
	}
	frog_panel_window_ramwr(WIN_W, WIN_H);
	frog_panel_pads_prgb();
	irq_note(frog_panel_count_us(c0, frog_panel_count()));
	frog_panel_irq_restore(flags);
}

/* ---- marker ---- */

static void marker_write(int mode)
{
	char buf[48];
	int fd = open(FROG_SCREEN_MARKER, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	int n;

	if (fd < 0)
		return;
	n = snprintf(buf, sizeof(buf), "%s %d\n", M[mode].key, (int)getpid());
	if (write(fd, buf, (size_t)n) != n) {
		/* the marker's existence is what matters */
	}
	close(fd);
}

/* ---- guard ---- */

static int guard_state; /* 0 not run, 1 ok, -1 failed */
static char guard_code[12];

static int guard(void)
{
	const char *why;

	if (guard_state)
		return guard_state > 0 ? 0 : -1;
	guard_state = -1;
	read_regs();
	if (!regs_are(444, 304)) {
		snprintf(guard_code, sizeof(guard_code), "regs");
		return -1;
	}
	{
		uint32_t wa, wb;

		st.cnt_khz = (uint32_t)(((uint64_t)frog_panel_rate_q16() * 1000u) >> 16);
		frog_panel_calib_widths(&wa, &wb);
		st.cal_wa = wa;
		st.cal_wb = wb;
	}
	stock_ticks = 0; /* the absolute check decides the guard */
	why = check_timing(FROG_SCREEN_STOCK, 304);
	if (why) {
		snprintf(guard_code, sizeof(guard_code), "%s", why);
		return -1;
	}
	stock_ticks = st.mode_ticks;
	st.stock_ticks = stock_ticks;
	guard_state = 1;
	return 0;
}

/* ---- Leave ---- */

static void fo_stop(void);

static int do_leave(void)
{
	int dead = 0, r, k;

	fo_stop();

	if (frog_panel_init() < 0) {
		/* no timebase: the same steps, unwaited */
		frog_panel_pads_gpio();
		F(FROG_SCREEN_STOCK, 444, 304);
		(void)frog_scanout_home_relatch(100000u);
		txn_blind(0x70);
		cur = FROG_SCREEN_STOCK;
		cur_v = 304;
		cur_h = 444;
		unlink(FROG_SCREEN_MARKER);
		return 0;
	}
	if (pads_gpio_at_edge() < 0)
		dead = 1;
	for (k = 0; k < 2; k++) {
		F(FROG_SCREEN_STOCK, 444, 304);
		r = frog_scanout_home_relatch(100000u);
		st.latch = r == 0 ? 2 : 0;
		if (check_timing(FROG_SCREEN_STOCK, 304) == NULL && regs_are(444, 304)) {
			dead = 0;
			break;
		}
		dead = 1;
	}
	cur = FROG_SCREEN_STOCK;
	cur_v = 304;
	cur_h = 444;
	if (dead) {
		txn_blind(0x70);
		if (frog_panel_wait_fall(EDGE_MAX_US, NULL) == 0 &&
		    frog_panel_wait_fall(EDGE_MAX_US, NULL) == 0) {
			(void)txn_retry(FROG_SCREEN_STOCK, -1);
			unlink(FROG_SCREEN_MARKER);
			return 0;
		}
		close(open(FROG_SCREEN_BROKEN, O_WRONLY | O_CREAT | O_CLOEXEC, 0644));
		unlink(FROG_SCREEN_MARKER);
		frog_mark("screen: stream dead after leave; modes off until power-off");
		return -EIO;
	}
	if (txn_retry(FROG_SCREEN_STOCK, 0x70) < 0)
		txn_blind(0x70);
	(void)txn_retry(FROG_SCREEN_STOCK, -1);
	unlink(FROG_SCREEN_MARKER);
	return 0;
}

int frog_screen_leave(void)
{
	return cur == FROG_SCREEN_STOCK ? 0 : do_leave();
}

int frog_screen_restore(void)
{
	if (!exists(FROG_SCREEN_MARKER))
		return 0;
	frog_mark("screen: marker found; restoring Stock");
	return do_leave() < 0 ? -EIO : 1;
}

static int fail(int mode, const char *c)
{
	set_code(c);
	if (mode > 0 && mode < FROG_SCREEN_MODES)
		failed[mode] = 1;
	frog_mark("screen: %s not available (%s)", M[mode].name, c);
	return -1;
}

/* ---- the panel's rate, before the switch (Follow) ----
 *
 * With the pads on GPIO (the panel keeps its picture) 128 pairs of reads of
 * the scan line over about 110 ms, then the fit of frog_gscan.c: the way the
 * console was surveyed six times, 344 lines each time. */
#define SURVEY_N 128u
#define FOLLOW_LINES 344u

static struct {
	int want;               /* the player asked for it */
	int off;                /* not again in this process */
	const char *why;        /* why it is not on ("-": it is) */
	int rev;                /* gate = 319 - x */
	int trim;               /* half stream lines */
	int plain;              /* whole pages only (the tear check) */
	uint32_t tp_ps;         /* the panel's line time */
	uint64_t tp_us;         /* ... and when it was known */
	unsigned fits, fit_rms_x100;
	int fit_pairs;
} fw = { .why = "-", .trim = FROG_SCREEN_TRIM };

static uint32_t ticks_ns(uint32_t dt)
{
	return (uint32_t)((((uint64_t)dt * frog_panel_inv_q32()) >> 16) * 1000u >> 16);
}

static int survey(void)
{
	static struct frog_gscan_sample smp[SURVEY_N];
	struct frog_gscan_fit fit;
	uint32_t c0 = frog_panel_count(), off_us = 0;
	unsigned i;

	for (i = 0; i < SURVEY_N; i++) {
		uint8_t g[3];
		uint32_t flags, ca, cb, want = frog_panel_us_ticks(off_us);

		while (frog_panel_count() - c0 < want)
			;
		flags = frog_panel_irq_save();
		ca = frog_panel_count();
		frog_panel_read(0x45, g, 3);
		smp[i].a = (uint16_t)((unsigned)g[1] << 8 | g[2]);
		frog_panel_read(0x45, g, 3);
		smp[i].b = (uint16_t)((unsigned)g[1] << 8 | g[2]);
		cb = frog_panel_count();
		frog_panel_irq_restore(flags);
		irq_note(frog_panel_count_us(ca, cb));
		smp[i].t_ns = ticks_ns(ca + (cb - ca) / 2u - c0);
		/* uneven spacing, 0.64 to 1.08 ms: the reads do not alias the
		 * panel's line count */
		off_us += 640u + (i * 7u % 12u) * 40u;
	}
	/* this panel has 344 lines (all six surveys on the console) */
	(void)frog_screen_gscan_fit_range(smp, SURVEY_N, FOLLOW_LINES, FOLLOW_LINES, &fit);
	fw.fits++;
	fw.fit_rms_x100 = fit.rms_x100;
	fw.fit_pairs = (int)fit.pairs_ok_pct;
	if (!fit.ok || fit.rms_x100 > 45u) {
		fw.why = fit.ok ? "rms" : fit.why;
		frog_mark("screen: survey fit=%s L=%u used=%u blank=%u pairs=%u", fw.why, fit.lines,
			  fit.used, fit.blank, fit.pairs_ok_pct);
		return -1;
	}
	fw.tp_ps = fit.tp_ps;
	fw.tp_us = frog_now_us();
	frog_mark("screen: survey fit=ok L=%u tp_ps=%u rms_x100=%u", fit.lines, fit.tp_ps,
		  fit.rms_x100);
	return 0;
}

/* ---- Enter ---- */

static int fo_start(void);

/* One entry with the pads on GPIO.  NULL, or the code of the check that
 * failed (the caller leaves). */
static const char *enter_with(int mode, unsigned h, unsigned v)
{
	const char *why;
	int r;

	cur_h = h;
	F(mode, h, v);
	cur = mode;
	cur_v = v;
	r = frog_flip_relatch(0, 100000u);
	st.latch = r == 0 ? 2 : 0;
	if (r < 0)
		return "latch";
	why = check_timing(mode, v);
	if (why)
		return why;
	if (!regs_are(h, v))
		return "regs";
	r = txn_retry(mode, -1);
	if (r > 0)
		r = txn_retry(mode, -1);
	return r > 0 ? NULL : r < 0 ? "dead" : "txn";
}

int frog_screen_enter(int mode, double fps)
{
	uint64_t t0 = frog_now_us();
	unsigned v, mh = 0, mv = 0;
	const char *why;
	int follow;

	if (mode == cur)
		return 0;
	if (mode != FROG_SCREEN_SMOOTH)
		return -EINVAL;
	if (failed[mode])
		return -1;
	if ((why = frog_screen_forced()) != NULL)
		return fail(mode, why);
	v = frog_screen_vtotal(mode, fps);
	if (!v)
		return fail(mode, "range");
	if (frog_panel_init() < 0)
		return fail(mode, "count");
	if (!frog_flip_active())
		return fail(mode, "flip");
	if (guard() < 0)
		return fail(mode, guard_code);

	marker_write(mode);
	st.enters++;
	if (pads_gpio_at_edge() < 0) {
		(void)do_leave();
		return fail(mode, "dead");
	}
	/* Follow: a stream at the game's own rate, and the panel's line time
	 * (known for a minute, else surveyed now).  Anything unexpected: plain
	 * Smooth. */
	follow = fw.want && !fw.off;
	if (follow && (!fw.tp_ps || frog_now_us() - fw.tp_us > 60000000u) && survey() < 0) {
		fw.off = 1;
		follow = 0;
	}
	if (follow) {
		/* the panel is the slower one, by 3 % at most */
		const double r = frog_screen_follow_total(fps, &mh, &mv) < 0 ? 0 :
				 (double)FOLLOW_LINES * fw.tp_ps * 1e-12 * 9000000.0 / (mh * mv);

		if (r < 1.0 || r > 1.03) {
			fw.off = 1;
			fw.why = "rate";
			follow = 0;
		}
	}
	if (follow) {
		why = enter_with(mode, mh, mv);
		if (!why && fo_start() < 0)
			why = "start";
		if (why) {
			frog_mark("screen: follow %ux%u refused (%s)", mh, mv, why);
			(void)do_leave();
			fw.off = 1;
			fw.why = why;
			follow = 0;
			marker_write(mode);
			if (pads_gpio_at_edge() < 0) {
				(void)do_leave();
				return fail(mode, "dead");
			}
		}
	}
	if (!follow) {
		why = enter_with(mode, 444, v);
		if (why) {
			(void)do_leave();
			return fail(mode, why);
		}
	}
	frames_since = 0;
	set_code("-");
	st.switch_ms = (uint32_t)((frog_now_us() - t0) / 1000u);
	frog_mark("screen: %s h_total=%u v_total=%u period_us=%u vs_us=%u txn_us=%u switch_ms=%u follow=%d",
		  M[mode].name, cur_h, cur_v, st.period_us, st.vs_us, st.txn_us, st.switch_ms, follow);
	return 0;
}

/* ---- paced queue support ---- */

#define REARM_FRAMES 64u
#define OVERDUE_FRAMES 1800u

static void rearm_now(void)
{
	int late = 0;
	int us = frog_panel_txn_short(-1, WIN_W, WIN_H, line_us_x8(cur), &late);

	if (us == -EAGAIN)
		return;
	note_txn(us, late);
	if (late)
		return; /* repeated at the next opportunity */
	st.rearms++;
	if (frames_since > st.rearm_gap_max)
		st.rearm_gap_max = frames_since;
	frames_since = 0;
}

void frog_screen_frame(void)
{
	if (cur)
		frames_since++;
}

int frog_screen_poll(void)
{
	if (!cur || frames_since < REARM_FRAMES)
		return 0;
	if (!frog_panel_l08())
		rearm_now();
	return frames_since >= REARM_FRAMES + OVERDUE_FRAMES;
}

uint64_t frog_screen_place(void)
{
	uint32_t e, now;
	uint64_t t;

	if (!cur || frog_panel_wait_fall(EDGE_MAX_US, &e) < 0)
		return 0;
	if (frames_since >= REARM_FRAMES)
		rearm_now();
	now = frog_panel_count();
	t = frog_now_us();
	st.placed++;
	return t - frog_panel_count_us(e, now) + 300u;
}

/* ---- Follow while the game runs (frog_follow.h; docs/design.md 6.11 "Follow") ----
 *
 * The stream runs at the game's own rate and the player's pacer paces the
 * game, as in plain Smooth.  Between two measurements the stream's edges are
 * reckoned from the last one: Count and the pixel clock come from one crystal,
 * 51 to 1.  But on the console the stream left that reckoning in 5 of 12
 * sessions (cause unknown), so every fourth frame ends its sleep
 * just before L08 falls and measures the fall, and every other wake checks the
 * level.  The pacer's deadline is held two lines into the vertical sync by
 * corrections of at most FO_NUDGE_NS a frame; a wake that falls into the sync
 * can read the panel's scan line (45h, every eighth frame), a later one leaves
 * the read to the next frame.  The panel gets nothing that Smooth does not
 * send already. */
static struct frog_follow fo;
static int fo_run;              /* the stream is at the game's rate, its edges reckoned */
static int fo_pages;            /* ... and pages are composed */
static uint32_t fo_edge;        /* Count of the latest L08 fall reckoned */
static uint32_t fo_no;          /* the number of the write that follows it */
static uint32_t fo_line, fo_per; /* ticks per stream line and frame */
static uint32_t fo_read_no;
static int64_t fo_ns;           /* the last frame end */
static unsigned fo_far;         /* deadlines far from their place, in a row */
static unsigned fo_tries;       /* reads in a row that gave no phase */
static int fo_late;             /* the game frame before this one ended late */
static unsigned fo_ahead;       /* frames in a row that a finished page waited */
/* over the session (a game with its pauses), for the log */
static struct {
	unsigned starts, frames, ok, reads, rej, blank, losts, read_us;
	unsigned pages, whole, tight, nokept, repeats, dropped, late;
	unsigned shed, snaps, wake150, wake_out, wake_max, copies;
	int32_t e_min, e_max;
	uint64_t e_sq;
	unsigned e_n;
	unsigned h, v;
	/* the stream's edge */
	unsigned edges, emiss, searched, slips, spin_max;
	int32_t slip_max, slip_d[2]; /* ticks */
	unsigned slip_up[2];
	int64_t d_sum, d_gap;   /* small errors, over how many ticks */
	uint64_t d_sq;
	unsigned d_n;
	int32_t in_ppm;         /* the period measured at the entry */
	/* uptimes, s: Follow went off, the edge was lost (first) and found again
	 * (last) */
	unsigned off_up, off_frame, lost_up, back_up;
} fs;

/* one engine pass, from the submit to the staged page: two stretches and
 * the strips; and with one stretch only */
#define FO_GE_US 1700u
#define FO_GE_WHOLE_US 900u
/* the new page is taken about 42 lines after the L08 fall: be there by 34 */
#define FO_LATCH_LINE 34u
/* the deadline's place, and the last line at which a read may start (the
 * sync is 36 lines long, a read under one) */
#define FO_PLACE 2u
#define FO_LAST_LINE 30u
#define FO_NUDGE_NS 30000
#define FO_AHEAD_MAX 300u
/* strips of 8 rows: their steps stay within 1.6 pixels of the strip that no
 * refresh shows, for half the copies of 4 rows */
#define FO_STRIP 8u
/* L08's fall is looked for on every FO_EDGE_EVERY-th frame, from FO_MARGIN_US
 * before it (and the most that wakes are late) and for FO_POLL_US at most */
#define FO_EDGE_EVERY 4u
#define FO_MARGIN_US 40u
#define FO_POLL_US 300u
#define FO_BOUND_US 10u         /* a fall known no better than this is not used */
#define FO_LAT_MAX_US 4000u     /* later than this says nothing about the next wake */
#define FO_LAT_VAR_US 220u      /* wakes that vary by more: some of them will do */
/* the search after a slip: how far past the deadline, the longest run of
 * lines that polling starts on, and the frames before the pacer is moved */
#define FO_SEARCH_US 1700u
#define FO_POLL_LINES 12u
#define FO_WALK_AFTER 4u
#define FO_NOEDGE_MAX 60u       /* frames that looked for the fall in vain, in a row */
#define FO_VS 36u               /* lines L08 is low */
#define FO_V_MAX 424u

/* the L08 fall before write `no` (not before fo_no) */
static uint32_t fo_edge_of(uint32_t no)
{
	return fo_edge + (no - fo_no) * fo_per;
}

static void fo_stop(void);

static void fo_advance(uint32_t now)
{
	while (now - fo_edge < 0x80000000u && now - fo_edge >= fo_per) {
		fo_edge += fo_per;
		fo_no++;
		frog_follow_tick(&fo, fo_edge);
	}
}

static uint32_t fo_edge_no;     /* the write whose fall was measured last */
static uint32_t fo_dead;        /* Count at the pacer's deadline */
static uint32_t fo_wake_at;     /* ... and where the sleep was to end */
static int fo_slept, fo_due;    /* fo_wake_at holds; this wake is for the fall */
static uint32_t fo_lat_lo, fo_lat_hi; /* how late wakes are, ticks: about the least, the most */
static unsigned fo_noedge;
static int fo_slipped;          /* the deadline's place moved with the stream */
static int fo_lost;             /* the fall is being searched */
static unsigned fo_lost_n;
/* fo_may[i]: it may lie in line i, counted from the reckoned one */
static uint8_t fo_may[FO_V_MAX];

/* Count c as ticks after the reckoned fall before it */
static uint32_t fo_phase(uint32_t c)
{
	int32_t d = (int32_t)(c - fo_edge) % (int32_t)fo_per;

	return (uint32_t)(d < 0 ? d + (int32_t)fo_per : d);
}

/* L08 was low (or high) at Count c: strike out the lines that cannot hold the
 * fall, with half a line of tolerance. */
static void fo_rule(uint32_t c, int low)
{
	const uint32_t p = fo_phase(c), tol = fo_line / 2u;
	unsigned i, left = 0;

	for (i = 0; i < cur_v; i++) {
		/* how long ago, had it been at the line's start */
		uint32_t a = p + fo_per - i * fo_line;
		int ok;

		if (a >= fo_per)
			a -= fo_per;
		ok = low ? a < (FO_VS + 1u) * fo_line + tol || a > fo_per - tol
				   : a >= FO_VS * fo_line - tol || a < fo_line + tol;

		fo_may[i] = fo_may[i] && ok;
		left += fo_may[i];
	}
	if (!left) /* it slips on: from the start */
		memset(fo_may, 1, sizeof(fo_may));
}

/* One look at L08: 1 low, 0 high */
static int fo_sample(void)
{
	const uint32_t c = frog_panel_count();
	const int low = !frog_panel_l08();

	if (frog_panel_count() - c < frog_panel_us_ticks(FO_BOUND_US))
		fo_rule(c, low); /* else an interrupt: the time is not known */
	return low;
}

static void fo_lose(void)
{
	fo_lost = 1;
	fo_lost_n = 0;
	if (!fs.lost_up)
		fs.lost_up = (unsigned)(frog_now_us() / 1000000u);
	memset(fo_may, 1, sizeof(fo_may));
}

/* L08 fell at Count e, give or take bound: the reckoning goes on from there. */
static void fo_found(uint32_t e, uint32_t bound)
{
	uint32_t p;
	int32_t d;

	fo_advance(e);
	p = fo_phase(e);
	d = p > fo_per / 2u ? (int32_t)p - (int32_t)fo_per : (int32_t)p;
	if (d < 0)
		fo_no++; /* the next write began before its time */
	fo_edge = e;
	frog_follow_tick(&fo, e);
	fs.edges++;
	if ((uint32_t)iabs32(d) > fo_line / 2u + bound) {
		if (fs.slips < 2u) {
			fs.slip_d[fs.slips] = d;
			fs.slip_up[fs.slips] = (unsigned)(frog_now_us() / 1000000u);
		}
		fs.slips++;
		if (iabs32(d) > iabs32(fs.slip_max))
			fs.slip_max = d;
		fo_slipped = 1;
		if ((uint32_t)iabs32(d) > fo_per / 8u)
			frog_follow_reset(&fo); /* the last page's place is not known */
	} else {
		fs.d_sum += d;
		fs.d_gap += (int64_t)(fo_no - fo_edge_no) * fo_per;
		fs.d_sq += (uint64_t)((int64_t)d * d);
		fs.d_n++;
	}
	fo_edge_no = fo_no;
	fo_noedge = 0;
	if (fo_lost)
		fs.back_up = (unsigned)(frog_now_us() / 1000000u);
	fo_lost = 0;
}

static void fo_missed(void)
{
	fs.emiss++;
	if (++fo_noedge >= FO_NOEDGE_MAX) {
		frog_screen_follow_fail("edge");
		fo_stop();
	}
}

/* Poll for the fall, from now on.  1: measured; 0: not, with what was seen
 * struck out in fo_may when it is being searched. */
static int fo_poll(void)
{
	const uint32_t c0 = frog_panel_count();
	uint32_t t, b, us;
	const int r = frog_panel_poll_fall(frog_panel_us_ticks(FO_POLL_US), &t, &b);

	us = frog_panel_count_us(c0, frog_panel_count());
	if (us > fs.spin_max)
		fs.spin_max = us;
	if (r == 0 && b <= frog_panel_us_ticks(FO_BOUND_US)) {
		fo_found(t, b);
		return 1;
	}
	if (r == 0)
		return 0; /* an interrupt on the edge itself: the next frame again */
	if (!fo_lost) {
		/* low already: a wake too late for the fall, unless that is
		 * still to come; high to the end: it should have come */
		const uint32_t p = fo_phase(t);

		if (r > 0 ? p < fo_per - frog_panel_us_ticks(FO_BOUND_US) && p > FO_VS * fo_line
			  : p > frog_panel_us_ticks(FO_BOUND_US) && p < FO_VS * fo_line)
			fo_lose();
		else
			return 0;
	}
	if (r < 0)
		fo_rule(c0, 0);
	else
		/* Low already, although the poll began before the first line that
		 * was left: the stream may have slipped again since, and then what
		 * was struck out is no longer true.  Only this look counts, or
		 * the same line would be polled in vain on every frame. */
		memset(fo_may, 1, sizeof(fo_may));
	fo_rule(t, r > 0);
	return 0;
}

/* Sleep until about Count t (nothing when that is close) */
static void fo_nap(uint32_t t)
{
	const int32_t left = (int32_t)(t - frog_panel_count());
	struct timespec ts = { 0, 1000 };

	if (left < (int32_t)frog_panel_us_ticks(30u))
		return;
	if (left > (int32_t)fo_lat_lo)
		ts.tv_nsec = (long)frog_panel_count_us(fo_lat_lo, (uint32_t)left) * 1000 + 1000;
	(void)clock_nanosleep(CLOCK_MONOTONIC, 0, &ts, NULL);
}

/* The fall is not where it should be.  From the end of the game's work to a
 * little after the deadline, looks at L08 so far apart that no vertical sync
 * passes unseen; then, once it was seen low, close together; then polls. */
static void fo_search(int late)
{
	const uint32_t end = fo_dead + frog_panel_us_ticks(FO_SEARCH_US);
	int hop;

	fo_lost_n++;
	fs.searched++;
	(void)fo_sample();
	if (late)
		return;
	for (hop = 0; hop < 24; hop++) {
		const uint32_t now = frog_panel_count(), p = fo_phase(now);
		const unsigned at = p / fo_line % cur_v;
		unsigned j, n, all = 0, step;
		uint32_t t;
		int near;

		for (j = 0; j < cur_v; j++)
			all += fo_may[j];
		for (j = 0; j < cur_v && !fo_may[(at + j) % cur_v]; j++)
			;
		for (n = 0; n < cur_v && fo_may[(at + j + n) % cur_v]; n++)
			;
		/* the lines that come next: n of them, from Count t on */
		t = now - p % fo_line + j * fo_line;
		near = all <= FO_VS + 3u;
		if (near && all <= FO_POLL_LINES) {
			if ((int32_t)(end - t) < 0)
				break;
			if (j) {
				t -= frog_panel_us_ticks(FO_MARGIN_US / 2u);
				fo_nap(t);
			}
			if (!fo_poll())
				fo_missed();
			return; /* one poll a frame */
		}
		step = near ? 5u : FO_VS - 2u;
		t += (n < step ? n : step) * fo_line;
		if ((int32_t)(end - t) < 0) {
			if ((int32_t)(end - now) < (int32_t)(3u * fo_line))
				break;
			t = end;
		}
		fo_nap(t);
		if (fo_sample())
			break; /* it has passed: closer the next time */
	}
	fo_missed();
}

static void fo_collect(void)
{
	const struct frog_follow_stats *s = &fo.st;

	fs.reads += s->reads;
	fs.rej += s->rej;
	fs.blank += s->blank;
	fs.losts += s->losts;
	fs.pages += s->pages;
	fs.whole += s->plain;
	fs.nokept += s->nokept;
	fs.repeats += s->repeats;
	fs.dropped += s->dropped;
	fs.late += s->late;
	if (s->e_min_q8 < fs.e_min)
		fs.e_min = s->e_min_q8;
	if (s->e_max_q8 > fs.e_max)
		fs.e_max = s->e_max_q8;
	fs.e_sq += s->e_sq_q8;
	fs.e_n += s->e_n;
	memset(&fo.st, 0, sizeof(fo.st));
}

/* At the entry (the pads are on PRGB, no game frame runs): the stream's edge,
 * from the earliest of four (an interrupt only makes one look late). */
static int fo_start(void)
{
	struct frog_follow_cfg c;
	uint32_t e, x;
	int i;

	fo_run = fo_pages = 0;
	fo_line = cur_h * 51u;
	fo_per = cur_v * fo_line;
	/* if the measured period is not 51 ticks a pixel, nothing below holds */
	if (iabs32(frog_screen_ppm(st.mode_ticks, fo_per)) > 60)
		return -1;
	if (frog_panel_wait_fall(EDGE_MAX_US, &e) < 0)
		return -1;
	for (i = 0; i < 3; i++) {
		if (frog_panel_wait_fall(EDGE_MAX_US, &x) < 0)
			return -1;
		e += fo_per;
		if ((int32_t)(x - e) < 0)
			e = x;
	}
	memset(&c, 0, sizeof(c));
	c.px_q8 = 51u << 8;
	c.tw_q8 = fo_line << 8;
	c.frame_q8 = fo_per << 8;
	c.tp_q8 = (uint32_t)(((uint64_t)fw.tp_ps * 459u * 256u + 500000u) / 1000000u);
	c.lines = FOLLOW_LINES;
	c.strip = FO_STRIP;
	c.rev = (uint8_t)fw.rev;
	c.trim = (int16_t)fw.trim;
	frog_follow_init(&fo, &c, e);
	fo_edge = e;
	fo_no += 1000u;                 /* no page of before is meant by any number */
	fo_read_no = fo_no;
	fo_ns = 0;
	fo_far = fo_tries = fo_ahead = fo_noedge = 0;
	fo_late = fo_slept = fo_due = fo_slipped = fo_lost = 0;
	fo_edge_no = fo_no;
	fo_lat_lo = 0;
	fo_lat_hi = frog_panel_us_ticks(100u);
	fs.in_ppm = frog_screen_ppm(st.mode_ticks, fo_per);
	/* the kernel may end a sleep 50 us late to save a wake: not this one */
	(void)prctl(PR_SET_TIMERSLACK, 1ul, 0ul, 0ul, 0ul);
	fs.starts++;
	fs.h = cur_h;
	fs.v = cur_v;
	fw.why = "-";
	fo_run = fo_pages = 1;
	return 0;
}

static void fo_stop(void)
{
	if (!fo_run)
		return;
	if (fo_pages && frog_follow_ok(&fo)) {
		/* the next entry within a minute needs no survey */
		fw.tp_ps = (uint32_t)(((uint64_t)fo.tp_q12 * 1000000u / 459u) >> 12);
		fw.tp_us = frog_now_us();
	}
	fo_collect();
	fo_run = fo_pages = 0;
}

void frog_screen_follow_want(int on, int flip)
{
	fw.want = on != 0;
	fw.rev = !flip;
	if (!on)
		fw.why = "off";
}

void frog_screen_follow_trim(int half_lines)
{
	fw.trim = half_lines < -FROG_SCREEN_TRIM_MAX ? -FROG_SCREEN_TRIM_MAX :
		  half_lines > FROG_SCREEN_TRIM_MAX ? FROG_SCREEN_TRIM_MAX : half_lines;
	fo.c.trim = (int16_t)fw.trim;
}

void frog_screen_follow_plain(int on)
{
	fw.plain = on != 0;
}

int frog_screen_follow_on(void)
{
	return fo_run && cur == FROG_SCREEN_SMOOTH;
}

int frog_screen_follow_pages(void)
{
	return fo_pages && frog_screen_follow_on();
}

void frog_screen_follow_fail(const char *why)
{
	if (fw.off || !fw.want)
		return;
	fw.off = 1;
	fw.why = why;
	fs.off_up = (unsigned)(frog_now_us() / 1000000u);
	fs.off_frame = fs.frames;
	fo_pages = 0;
	frog_mark("screen: follow off (%s)", why);
}

/* the first write whose latch is still ahead at Count c */
static uint32_t fo_target(uint32_t c)
{
	uint32_t no = fo_no, e = fo_edge;

	while (c - e < 0x80000000u && c - e >= FO_LATCH_LINE * fo_line) {
		e += fo_per;
		no++;
	}
	return no;
}

static void fo_read(void)
{
	uint16_t ab[2];
	uint32_t rc = 0, blank = fo.st.blank;
	int late = 0, us;

	us = frog_panel_txn_gscan(WIN_W, WIN_H, line_us_x8(cur), ab, &rc, &late);
	if (us < 0)
		return; /* not in the vertical sync: an interrupt, or a slip */
	note_txn(us, late);
	if ((unsigned)us > fs.read_us)
		fs.read_us = (unsigned)us;
	/* it ends in a re-arm */
	st.rearms++;
	if (frames_since > st.rearm_gap_max)
		st.rearm_gap_max = frames_since;
	frames_since = 0;
	fo_read_no = fo_no;
	frog_follow_read(&fo, rc, iabs32((int32_t)ab[0] - (int32_t)ab[1]) <= 1 ? ab[0] : 0xffffu);
	if (frog_follow_ok(&fo))
		fo_tries = 0;
	else if (fo.st.blank == blank)
		fo_tries++;
	if (fo_tries >= 60u || fs.losts + fo.st.losts >= 4u)
		frog_screen_follow_fail(fo_tries >= 60u ? "reads" : "phase");
}

int frog_screen_follow_settle_now(void)
{
	const uint32_t now = frog_panel_count();

	fo_advance(now);
	if (fo_lost)
		(void)fo_sample();
	return now - fo_edge < FO_LATCH_LINE * fo_line;
}

int64_t frog_screen_follow_align(int64_t now_ns, int64_t deadline_ns)
{
	const uint32_t c = frog_panel_count();
	const int64_t gap = fo_ns ? now_ns - fo_ns : 0;
	const int64_t dt = deadline_ns - now_ns;
	int64_t e;

	fs.frames++;
	fo_ns = now_ns;
	if (gap > 4000000000 || dt > 4000000000 || dt < -4000000000) {
		/* Count wraps every 9.4 s: the reckoning is void */
		frog_screen_follow_fail("gap");
		fo_stop();
		return 0;
	}
	fo_advance(c);
	if (fo_lost) {
		(void)fo_sample();
		/* the part of the frame that the game's work hides comes into
		 * view when the deadline moves */
		return fo_lost_n > FO_WALK_AFTER ? FO_SEARCH_US * 900 : 0;
	}
	/* the deadline's distance from its place, in ticks */
	e = (int64_t)(uint32_t)(c - fo_edge) + dt * 459 / 1000 - (int64_t)(FO_PLACE * fo_line);
	e %= (int64_t)fo_per;
	if (e < 0)
		e += fo_per;
	if (e > (int64_t)(fo_per - 1500u * 459u))
		e -= fo_per;
	if (fo_slipped) {
		/* the way that is shorter, at once */
		fo_slipped = 0;
		fo_far = 0;
		if (e > (int64_t)(fo_per / 2u))
			e -= fo_per;
		return -(e * 1000 / 459);
	}
	if (e > 1500 * 459) {
		/* The pacer started again after a lost frame (twice in a row: not
		 * a clock read that was interrupted): back to the place before. */
		if (++fo_far < 2u)
			return 0;
		fo_far = 0;
		fs.snaps++;
		return -(e * 1000 / 459);
	}
	fo_far = 0;
	e = -(e * 1000 / (459 * 8));
	return e > FO_NUDGE_NS ? FO_NUDGE_NS : e < -FO_NUDGE_NS ? -FO_NUDGE_NS : e;
}

int64_t frog_screen_follow_lead(int64_t now_ns, int64_t deadline_ns)
{
	const uint32_t c = frog_panel_count();
	const int64_t dt = (deadline_ns - now_ns) * 459 / 1000;
	uint32_t t, e;

	fo_slept = fo_due = 0;
	if (!fo_run || dt <= 0 || dt > 2 * (int64_t)fo_per)
		return deadline_ns;
	fo_dead = c + (uint32_t)dt;
	if (fo_lost)
		return now_ns; /* fo_search() sleeps */
	t = fo_dead - fo_lat_lo;
	/* the fall nearest to the deadline */
	e = fo_edge + (fo_dead - fo_edge + fo_per / 2u) / fo_per * fo_per;
	if (fo_no + (e - fo_edge) / fo_per - fo_edge_no >= FO_EDGE_EVERY &&
	    iabs32((int32_t)(fo_dead - e)) < (int32_t)frog_panel_us_ticks(1500u) &&
	    (int32_t)(e - c) > (int32_t)frog_panel_us_ticks(FO_MARGIN_US)) {
		const uint32_t v = fo_lat_hi - fo_lat_lo, m = frog_panel_us_ticks(FO_LAT_VAR_US);

		t = e - frog_panel_us_ticks(FO_MARGIN_US) - fo_lat_lo - (v < m ? v : m);
		fo_due = 1;
	}
	if ((int32_t)(t - c) < 0)
		t = c;
	fo_slept = (int32_t)(t - c) > (int32_t)frog_panel_us_ticks(20u);
	fo_wake_at = t;
	return now_ns + (int64_t)(t - c) * 1000 / 459;
}

/* how late this wake is, for the log and for the next ones */
static void fo_note_wake(uint32_t now)
{
	const uint32_t lat = (int32_t)(now - fo_wake_at) > 0 ? now - fo_wake_at : 0;
	const uint32_t us = frog_panel_count_us(0, lat);

	fs.wake150 += us > 150u;
	if (us > fs.wake_max && us < 16000u)
		fs.wake_max = us;
	if (us > FO_LAT_MAX_US)
		return;
	fo_lat_lo = lat < fo_lat_lo ? lat : fo_lat_lo + (lat - fo_lat_lo) / 32u;
	fo_lat_hi = lat > fo_lat_hi ? lat : fo_lat_hi - (fo_lat_hi - lat) / 32u;
}

int frog_screen_follow_wake(int late, int waiting)
{
	uint32_t now = frog_panel_count(), in;
	int fresh = 0;

	fo_advance(now);
	if (!late && fo_slept)
		fo_note_wake(now);
	in = now - fo_edge;
	if (fo_lost) {
		fo_search(late);
		fresh = !fo_lost;
	} else if (!late && fo_due &&
		   (fo_per - in < frog_panel_us_ticks(FO_POLL_US - 30u) || in < fo_line)) {
		fresh = fo_poll(); /* about to fall */
		if (!fresh)
			fo_missed();
	} else if (!late && in >= fo_line && in < (FO_VS - 2u) * fo_line) {
		if (frog_panel_l08())
			fresh = fo_poll(); /* it should be low by now */
		if (!fresh && (fo_due || fo_lost))
			fo_missed();
	}
	if (!fo_run)
		return 0;
	now = frog_panel_count();
	fo_advance(now);
	in = now - fo_edge;
	if (!late)
		fs.wake_out += in > FO_LAST_LINE * fo_line;
	if (!fo_lost && (fresh || in >= fo_line) && in <= FO_LAST_LINE * fo_line) {
		if (fo_pages && fo_no - fo_read_no >= frog_follow_read_every(&fo) &&
		    !frog_follow_blank_at(&fo, now + frog_panel_us_ticks(12u)))
			fo_read();
		else if (frames_since >= REARM_FRAMES && !frog_panel_l08())
			rearm_now();
	}
	if (fo_pages)
		fs.ok += (unsigned)frog_follow_ok(&fo);
	fo_late = late;
	/* A page that waits here for the latch of the one before it: after a late
	 * frame the game is one frame further ahead of the panel.  That is a
	 * reserve while frames keep coming late, and a frame of delay for nothing
	 * when they do not: after some seconds the page is dropped. */
	if (waiting && !late && in <= FO_LAST_LINE * fo_line)
		fo_ahead++;
	else if (!waiting || late)
		fo_ahead = 0;
	if (fo_ahead < FO_AHEAD_MAX)
		return 0;
	fo_ahead = 0;
	fs.shed++;
	return 1;
}

int frog_screen_follow_compose(uint32_t newest, struct frog_follow_page *p)
{
	const uint32_t now = frog_panel_count();
	uint32_t t, w;

	fo_advance(now);
	if (fo_lost)
		(void)fo_sample();
	t = fo_target(now + frog_panel_us_ticks(FO_GE_US));
	w = fo_target(now + frog_panel_us_ticks(FO_GE_WHOLE_US));
	if (fo.w_have && (int32_t)(t - fo.w_no) <= 0)
		t = w = fo.w_no + 1u; /* the page before it waits for its latch */
	/* the strips would miss a latch that a whole frame can make: that
	 * counts for a game behind its schedule only (a very light game would
	 * be here on every frame) */
	if (!fo_late)
		w = t;
	if (w != t)
		fs.tight++;
	frog_follow_compose(&fo, fo_edge_of(w), w, newest, w != t || fw.plain, p);
	if (p->rects > fs.copies)
		fs.copies = p->rects;
	return w == t;
}

void frog_screen_follow_commit(const struct frog_follow_page *p)
{
	const uint32_t now = frog_panel_count();
	uint32_t t;

	fo_advance(now);
	t = fo_target(now);
	if (fo.w_have && (int32_t)(t - fo.w_no) <= 0)
		t = fo.w_no + 1u;
	frog_follow_commit(&fo, p, t);
}

void frog_screen_follow_kept(uint32_t frame, int ok)
{
	frog_follow_kept(&fo, frame, ok);
}

void frog_screen_follow_reset(void)
{
	frog_follow_reset(&fo);
}

static unsigned isqrt(uint64_t x)
{
	unsigned r = 0;

	while ((uint64_t)(r + 1u) * (r + 1u) <= x && r < 65535u)
		r++;
	return r;
}

/* ticks as stream lines with one decimal */
static const char *fo_lines(char b[12], int32_t d)
{
	const unsigned t = (unsigned)((uint64_t)iabs32(d) * 10u / (fs.h ? fs.h * 51u : 1u));

	(void)snprintf(b, 12, "%s%u.%u", d < 0 ? "-" : "", t / 10u % 1000u, t % 10u);
	return b;
}

void frog_screen_follow_get(struct frog_screen_follow_now *n)
{
	/* what a session has so far: the open part is not collected yet */
	n->pages = fs.pages + fo.st.pages;
	n->cut = n->pages - (fs.whole + fo.st.plain);
	n->slips = fs.slips;
	n->searched = fs.searched;
	n->why = fw.why;
	n->trim = fw.trim;
}

int frog_screen_follow_summary(char *buf, int n)
{
	char l0[12], l1[12], l2[12];
	uint32_t rms;
	int32_t ppb;

	if (fo_run)
		fo_collect();
	rms = isqrt(fs.e_n ? fs.e_sq * 256u / fs.e_n : 0); /* lines, Q8 */
	ppb = fs.d_gap ? (int32_t)(fs.d_sum * 1000000000 / fs.d_gap) : 0;
	/* edges: measured/looked for in vain; ppm/ppb: the stream's period against
	 * the reckoned one, at the entry (10^-6) and since (10^-9); edge_ns: rms of the small errors;
	 * slip: how many, the largest and the first two (lines, + late) with
	 * their uptime; lost: frames spent searching; lat: how late wakes are;
	 * cut: pages with pieces of older frames; off: uptime/frame, edge_lost: uptimes (0: never),
	 * the first loss / the last time it was found again */
	return snprintf(buf, (size_t)n,
			"follow=%s dir=%s fit=%u/%u/%d hv=%ux%u starts=%u frames=%u ok=%u "
			"reads=%u rej=%u blank=%u losts=%u read_us=%u err_rms=%u.%02u "
			"err=%d/%d pages=%u whole=%u tight=%u nokept=%u repeats=%u "
			"dropped=%u moved=%u shed=%u snaps=%u copies=%u wake150=%u wake_out=%u wake_max=%u "
			"edges=%u/%u ppm=%d ppb=%d edge_ns=%u slip=%u/%s/%s@%u/%s@%u lost=%u "
			"spin_max=%u lat=%u/%u cut=%u off=%u/%u edge_lost=%u/%u trim=%d",
			fw.why, fw.rev ? "std" : "flip", fw.fits, fw.fit_rms_x100, fw.fit_pairs,
			fs.h, fs.v, fs.starts, fs.frames, fs.ok, fs.reads, fs.rej,
			fs.blank, fs.losts, fs.read_us, rms >> 8, (rms & 255u) * 100u >> 8,
			(int)(fs.e_min / 256), (int)(fs.e_max / 256), fs.pages,
			fs.whole, fs.tight, fs.nokept, fs.repeats, fs.dropped, fs.late,
			fs.shed, fs.snaps, fs.copies, fs.wake150, fs.wake_out, fs.wake_max,
			fs.edges, fs.emiss, (int)fs.in_ppm, (int)ppb,
			isqrt(fs.d_n ? fs.d_sq / fs.d_n : 0) * 1000u / 459u, fs.slips,
			fo_lines(l0, fs.slip_max), fo_lines(l1, fs.slip_d[0]), fs.slip_up[0],
			fo_lines(l2, fs.slip_d[1]), fs.slip_up[1], fs.searched, fs.spin_max,
			frog_panel_count_us(0, fo_lat_lo), frog_panel_count_us(0, fo_lat_hi),
			fs.pages - fs.whole, fs.off_up, fs.off_frame, fs.lost_up, fs.back_up, fw.trim);
}

#else /* FROG_HOST: no panel, Stock only */

int frog_screen_enter(int mode, double fps)
{
	(void)fps;
	if (mode == FROG_SCREEN_STOCK)
		return 0;
	if (mode > 0 && mode < FROG_SCREEN_MODES)
		failed[mode] = 1;
	set_code("host");
	return -ENODEV;
}

int frog_screen_leave(void)
{
	return 0;
}

int frog_screen_restore(void)
{
	return 0;
}

void frog_screen_frame(void)
{
}

int frog_screen_poll(void)
{
	return 0;
}

uint64_t frog_screen_place(void)
{
	return 0;
}

void frog_screen_follow_want(int on, int flip)
{
	(void)on;
	(void)flip;
}

static int host_trim = FROG_SCREEN_TRIM;

void frog_screen_follow_trim(int half_lines)
{
	host_trim = half_lines;
}

void frog_screen_follow_plain(int on)
{
	(void)on;
}

void frog_screen_follow_get(struct frog_screen_follow_now *n)
{
	memset(n, 0, sizeof(*n));
	n->why = "host";
	n->trim = host_trim;
}

int64_t frog_screen_follow_lead(int64_t now_ns, int64_t deadline_ns)
{
	(void)now_ns;
	return deadline_ns;
}

int frog_screen_follow_on(void)
{
	return 0;
}

int frog_screen_follow_pages(void)
{
	return 0;
}

void frog_screen_follow_fail(const char *why)
{
	(void)why;
}

int frog_screen_follow_settle_now(void)
{
	return 1;
}

int64_t frog_screen_follow_align(int64_t now_ns, int64_t deadline_ns)
{
	(void)now_ns;
	(void)deadline_ns;
	return 0;
}

int frog_screen_follow_wake(int late, int waiting)
{
	(void)late;
	(void)waiting;
	return 0;
}

int frog_screen_follow_compose(uint32_t newest, struct frog_follow_page *p)
{
	(void)newest;
	memset(p, 0, sizeof(*p));
	return 1;
}

void frog_screen_follow_commit(const struct frog_follow_page *p)
{
	(void)p;
}

void frog_screen_follow_kept(uint32_t frame, int ok)
{
	(void)frame;
	(void)ok;
}

void frog_screen_follow_reset(void)
{
}

int frog_screen_follow_summary(char *buf, int n)
{
	return snprintf(buf, (size_t)n, "follow=host trim=%d", host_trim);
}

#endif
