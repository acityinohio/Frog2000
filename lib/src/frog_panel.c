/* SPDX-License-Identifier: MIT
 *
 * frog_panel.c: panel command bus transactions (frog_panel.h; docs/design.md
 * section 6.11 "Screen modes").
 *
 * Every constant below is the screen service's (frog2k-linux
 * userspace/sf2000-screen.c, SPDX MIT): panel_control_pinmux(),
 * panel_config_outputs(), panel_bus_idle(), panel_write16(),
 * panel_read_data() and panel_rgb_pad_mux_only().  The service writes the
 * pads and the bus pin by pin; here the same pins reach the same levels
 * through whole port words (fewer accesses, the end state of every
 * register is the service's).
 */
#define _GNU_SOURCE
#include "frog_panel.h"
#include "frog_hw.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>
#include <time.h>

/* ---- Count calibration arithmetic (pure; frog_panel.h) ---- */

static const struct frog_calib_sample *narrowest(const struct frog_calib_sample *s, unsigned n,
						  uint32_t *w)
{
	const struct frog_calib_sample *best = NULL;
	unsigned i;

	for (i = 0; i < n; i++)
		if (!best || s[i].c1 - s[i].c0 < best->c1 - best->c0)
			best = &s[i];
	if (best && w)
		*w = best->c1 - best->c0;
	return best;
}

uint32_t frog_panel_calib_rate(const struct frog_calib_sample *a, unsigned na,
			       const struct frog_calib_sample *b, unsigned nb,
			       uint32_t *wa, uint32_t *wb)
{
	const struct frog_calib_sample *x = narrowest(a, na, wa), *y = narrowest(b, nb, wb);
	uint32_t cx, cy;
	uint64_t dt, q;

	if (!x || !y || y->t_ns <= x->t_ns)
		return 0;
	dt = y->t_ns - x->t_ns;
	if (dt > 7000000000ull) /* Count would have wrapped at 600 ticks per us */
		return 0;
	cx = x->c0 + (x->c1 - x->c0) / 2u;
	cy = y->c0 + (y->c1 - y->c0) / 2u;
	q = ((uint64_t)(cy - cx) << 16) * 1000u / dt;
	if (q < (10ull << 16) || q > (600ull << 16))
		return 0;
	return (uint32_t)q;
}

#ifndef FROG_HOST

#define SYS 0xb8800000u
#define LCD_SETUP 0x094u
#define PIN_L00 0x4a0u
#define PIN_L04 0x4a4u
#define PIN_L08 0x4a8u
#define PIN_T00 0x500u
#define PIN_T04 0x504u
#define PIN_T08 0x508u
#define PIN_T0C 0x50cu
#define GPIOL_IN 0x050u
#define GPIOL_OUT 0x054u
#define GPIOL_DIR 0x058u
#define GPIOT_IN 0x350u
#define GPIOT_OUT 0x354u
#define GPIOT_DIR 0x358u

/* GPIO-L: L01 reset, L02-L06 data 0-4, L07 WR, L08 VSYNC in, L10 CS.
 * GPIO-T: T00 RD, T01 RS, T02-T06 data 11-15, T09-T14 data 5-10. */
#define L_WR (1u << 7)
#define L_CS (1u << 10)
#define L_VS (1u << 8)
#define L_DATA 0x0000007cu
#define L_OUTS ((1u << 1) | L_DATA | L_WR | L_CS)
#define T_RD (1u << 0)
#define T_RS (1u << 1)
#define T_DATA 0x00007e7cu
#define T_OUTS (T_RD | T_RS | T_DATA)

static uint32_t rate_q16, inv_q32, cal_wa, cal_wb;
static int init_state; /* 0 not tried, 1 ok, -1 failed */
static uint32_t lw, tw;  /* port output words during a transaction */

static inline uint32_t rd(uint32_t off)
{
	return *frog_reg(SYS + off);
}

static inline void wr(uint32_t off, uint32_t v)
{
	*frog_reg(SYS + off) = v;
}

uint32_t frog_panel_count(void)
{
	uint32_t c;

	__asm__ volatile("mfc0 %0, $9" : "=r"(c));
	return c;
}

uint32_t frog_panel_irq_save(void)
{
	uint32_t flags;

	/* arch/mips/lib/mips-atomic.c, the MIPS32 R1 arch_local_irq_save() */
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

void frog_panel_irq_restore(uint32_t flags)
{
	/* arch_local_irq_restore(), R1: put back only the saved IE bit */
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

static uint64_t mono_ns(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
}

static void calib_group(struct frog_calib_sample *s, unsigned n)
{
	unsigned i;

	for (i = 0; i < n; i++) {
		s[i].c0 = frog_panel_count();
		s[i].t_ns = mono_ns();
		s[i].c1 = frog_panel_count();
	}
}

#define CALIB_SAMPLES 8u
#define CALIB_NS 50000000ull

int frog_panel_init(void)
{
	struct frog_calib_sample a[CALIB_SAMPLES], b[CALIB_SAMPLES];
	uint64_t t0;

	if (init_state)
		return init_state > 0 ? 0 : -EIO;
	init_state = -1;
	(void)mono_ns(); /* warm-up: the first calls fault pages in */
	(void)mono_ns();
	calib_group(a, CALIB_SAMPLES);
	t0 = mono_ns();
	while (mono_ns() - t0 < CALIB_NS)
		;
	calib_group(b, CALIB_SAMPLES);
	/* Count runs at half the CPU clock: 10..600 ticks per us is any
	 * plausible SF2000 clock (the device runs 918 MHz / 2 = 459). */
	rate_q16 = frog_panel_calib_rate(a, CALIB_SAMPLES, b, CALIB_SAMPLES, &cal_wa, &cal_wb);
	if (!rate_q16)
		return -EIO;
	inv_q32 = (uint32_t)((1ull << 48) / rate_q16);
	init_state = 1;
	return 0;
}

uint32_t frog_panel_count_per_us(void)
{
	return (rate_q16 + 0x8000u) >> 16;
}

uint32_t frog_panel_rate_q16(void)
{
	return rate_q16;
}

uint32_t frog_panel_inv_q32(void)
{
	return inv_q32;
}

void frog_panel_calib_widths(uint32_t *start, uint32_t *end)
{
	*start = cal_wa;
	*end = cal_wb;
}

int frog_panel_l08(void)
{
	return (rd(GPIOL_IN) & L_VS) != 0;
}

int frog_panel_wait_level(int level, uint32_t max_us)
{
	uint32_t c0 = frog_panel_count();

	while (frog_panel_l08() != !!level)
		if (frog_panel_count_us(c0, frog_panel_count()) >= max_us)
			return -ETIMEDOUT;
	return 0;
}

int frog_panel_wait_fall(uint32_t max_us, uint32_t *edge_count)
{
	uint32_t c0 = frog_panel_count();
	int last = frog_panel_l08();

	for (;;) {
		int l = frog_panel_l08();

		if (last && !l) {
			if (edge_count)
				*edge_count = frog_panel_count();
			return 0;
		}
		last = l;
		if (frog_panel_count_us(c0, frog_panel_count()) >= max_us)
			return -ETIMEDOUT;
	}
}

int frog_panel_poll_fall(uint32_t max_ticks, uint32_t *t, uint32_t *bound)
{
	const uint32_t c0 = frog_panel_count();
	uint32_t a = c0, high = 0;
	int seen = 0;

	for (;;) {
		if (!frog_panel_l08()) {
			const uint32_t b = frog_panel_count();

			*t = seen ? high + (b - high) / 2u : b;
			*bound = (b - high) / 2u;
			return !seen;
		}
		seen = 1;
		high = a; /* read before the sample: not later than it */
		a = frog_panel_count();
		if (a - c0 >= max_ticks) {
			*t = high;
			return -ETIMEDOUT;
		}
	}
}

/* panel_control_pinmux() + panel_config_outputs() + panel_bus_idle() */
void frog_panel_pads_gpio(void)
{
	wr(LCD_SETUP, rd(LCD_SETUP) | (1u << 16));
	wr(PIN_L04, 0);                                    /* L04-L07 */
	/* L10 to GPIO (0xff00ffff), L09 stays PRGB (6), L08 GPIO input */
	wr(PIN_L08, (rd(PIN_L08) & 0xff00ff00u) | 0x00000600u);
	wr(PIN_L00, rd(PIN_L00) & 0x000000ffu);            /* L01-L03 */
	wr(PIN_T08, rd(PIN_T08) & 0x000000ffu);            /* T09-T11 */
	wr(PIN_T0C, rd(PIN_T0C) & 0xff000000u);            /* T12-T14 */
	wr(PIN_T00, 0);                                    /* T00-T03 */
	wr(PIN_T04, rd(PIN_T04) & 0xff000000u);            /* T04-T06 */
	wr(GPIOL_DIR, (rd(GPIOL_DIR) | L_OUTS) & ~L_VS);
	wr(GPIOT_DIR, rd(GPIOT_DIR) | T_OUTS);
	lw = rd(GPIOL_OUT) | L_WR | L_CS;
	tw = rd(GPIOT_OUT) | T_RS | T_RD;
	wr(GPIOL_OUT, lw);
	wr(GPIOT_OUT, tw);
}

/* panel_rgb_pad_mux_only(), VSYNC enabled */
void frog_panel_pads_prgb(void)
{
	wr(PIN_L04, 0xb6060606u);
	wr(PIN_L00, (rd(PIN_L00) & 0x0000ffffu) | 0x06060000u);
	wr(PIN_T08, (rd(PIN_T08) & 0x000000ffu) | 0x06060600u);
	wr(PIN_T0C, (rd(PIN_T0C) & 0xff000000u) | 0x00060606u);
	wr(PIN_T00, (rd(PIN_T00) & 0x0000ffffu) | 0x06060000u);
	wr(PIN_T04, (rd(PIN_T04) & 0xff000000u) | 0x00060606u);
	wr(PIN_L08, (rd(PIN_L08) & 0xff0000ffu) | 0x00060600u);
}

/* panel_write16(): RS, CS low, data, WR low, WR high (latch), CS high */
static void bus_write(int rs, uint16_t v)
{
	uint32_t t = (tw & ~(T_DATA | T_RS)) | (rs ? T_RS : 0) |
		((uint32_t)(v & 0x07e0u) << 4) | (((uint32_t)v >> 9) & 0x7cu);
	uint32_t l = (lw & ~(L_DATA | L_CS)) | ((uint32_t)(v & 0x1fu) << 2) | L_WR;

	wr(GPIOT_OUT, t);
	wr(GPIOL_OUT, l);
	wr(GPIOL_OUT, l & ~L_WR);
	(void)rd(GPIOL_OUT); /* panel_bus_delay() */
	wr(GPIOL_OUT, l);
	wr(GPIOL_OUT, l | L_CS);
	wr(GPIOT_OUT, t | T_RS);
	lw = l | L_CS;
	tw = t | T_RS;
}

void frog_panel_cmd(uint8_t cmd)
{
	bus_write(0, cmd);
}

void frog_panel_data(uint8_t data)
{
	bus_write(1, data);
}

void frog_panel_window_ramwr(unsigned w, unsigned h)
{
	frog_panel_cmd(0x2a);
	frog_panel_data(0);
	frog_panel_data(0);
	frog_panel_data((uint8_t)((w - 1u) >> 8));
	frog_panel_data((uint8_t)((w - 1u) & 0xffu));
	frog_panel_cmd(0x2b);
	frog_panel_data(0);
	frog_panel_data(0);
	frog_panel_data((uint8_t)((h - 1u) >> 8));
	frog_panel_data((uint8_t)((h - 1u) & 0xffu));
	frog_panel_cmd(0x2c);
}

static void spin_us(uint32_t us)
{
	uint32_t c0 = frog_panel_count();

	while (frog_panel_count_us(c0, frog_panel_count()) < us)
		;
}

void frog_panel_read(uint8_t cmd, uint8_t *data, unsigned count)
{
	unsigned i;

	frog_panel_cmd(cmd);
	/* panel_config_data_input() */
	wr(GPIOL_DIR, rd(GPIOL_DIR) & ~L_DATA);
	wr(GPIOT_DIR, rd(GPIOT_DIR) & ~T_DATA);
	for (i = 0; i < count; i++) {
		uint32_t l, t;

		/* panel_read_data(): RS high, CS low, RD low, sample, RD high */
		wr(GPIOT_OUT, tw | T_RS);
		wr(GPIOL_OUT, lw & ~L_CS);
		wr(GPIOT_OUT, (tw | T_RS) & ~T_RD);
		spin_us(1); /* the service samples at once; the datasheet needs 40 ns */
		l = rd(GPIOL_IN);
		t = rd(GPIOT_IN);
		wr(GPIOT_OUT, tw | T_RS | T_RD);
		wr(GPIOL_OUT, lw | L_CS);
		data[i] = (uint8_t)(((l >> 2) & 0x1fu) | ((t >> 4) & 0xe0u));
	}
	/* panel_config_data_output() */
	wr(GPIOL_DIR, rd(GPIOL_DIR) | L_DATA);
	wr(GPIOT_DIR, rd(GPIOT_DIR) | T_DATA);
}

int frog_panel_txn_short(int madctl, unsigned w, unsigned h, uint32_t budget_us, int *late)
{
	uint32_t flags, c0, c1, us;

	if (late)
		*late = 0;
	flags = frog_panel_irq_save();
	if (frog_panel_l08()) {
		frog_panel_irq_restore(flags);
		return -EAGAIN;
	}
	c0 = frog_panel_count();
	frog_panel_pads_gpio();
	if (madctl >= 0) {
		frog_panel_cmd(0x36);
		frog_panel_data((uint8_t)madctl);
	}
	frog_panel_window_ramwr(w, h);
	frog_panel_pads_prgb();
	c1 = frog_panel_count();
	frog_panel_irq_restore(flags);
	us = frog_panel_count_us(c0, c1);
	if (late && us > budget_us)
		*late = 1;
	return (int)us;
}

int frog_panel_txn_gscan(unsigned w, unsigned h, uint32_t budget_us, uint16_t ab[2], uint32_t *rc,
			 int *late)
{
	uint32_t flags, c0, c1, c2, us;
	uint8_t g[3];

	if (late)
		*late = 0;
	flags = frog_panel_irq_save();
	if (frog_panel_l08()) {
		frog_panel_irq_restore(flags);
		return -EAGAIN;
	}
	c0 = frog_panel_count();
	frog_panel_pads_gpio();
	frog_panel_read(0x45, g, 3);
	ab[0] = (uint16_t)((unsigned)g[1] << 8 | g[2]);
	c1 = frog_panel_count();
	frog_panel_read(0x45, g, 3);
	ab[1] = (uint16_t)((unsigned)g[1] << 8 | g[2]);
	frog_panel_window_ramwr(w, h);
	frog_panel_pads_prgb();
	c2 = frog_panel_count();
	frog_panel_irq_restore(flags);
	/* the first value was sampled between c0 and c1 */
	*rc = c0 + (c1 - c0) / 2u;
	us = frog_panel_count_us(c0, c2);
	if (late && us > budget_us)
		*late = 1;
	return (int)us;
}

#else /* FROG_HOST */

int frog_panel_init(void)
{
	return -ENODEV;
}

uint32_t frog_panel_count_per_us(void)
{
	return 0;
}

uint32_t frog_panel_rate_q16(void)
{
	return 0;
}

uint32_t frog_panel_inv_q32(void)
{
	return 0;
}

void frog_panel_calib_widths(uint32_t *start, uint32_t *end)
{
	*start = 0;
	*end = 0;
}

uint32_t frog_panel_count(void)
{
	return 0;
}

int frog_panel_l08(void)
{
	return 1;
}

int frog_panel_wait_level(int level, uint32_t max_us)
{
	(void)level;
	(void)max_us;
	return -ETIMEDOUT;
}

int frog_panel_wait_fall(uint32_t max_us, uint32_t *edge_count)
{
	(void)max_us;
	(void)edge_count;
	return -ETIMEDOUT;
}

int frog_panel_poll_fall(uint32_t max_ticks, uint32_t *t, uint32_t *bound)
{
	(void)max_ticks;
	*t = *bound = 0;
	return -ETIMEDOUT;
}

uint32_t frog_panel_irq_save(void)
{
	return 0;
}

void frog_panel_irq_restore(uint32_t saved)
{
	(void)saved;
}

void frog_panel_pads_gpio(void)
{
}

void frog_panel_pads_prgb(void)
{
}

void frog_panel_cmd(uint8_t cmd)
{
	(void)cmd;
}

void frog_panel_data(uint8_t data)
{
	(void)data;
}

void frog_panel_window_ramwr(unsigned w, unsigned h)
{
	(void)w;
	(void)h;
}

void frog_panel_read(uint8_t cmd, uint8_t *data, unsigned count)
{
	unsigned i;

	(void)cmd;
	for (i = 0; i < count; i++)
		data[i] = 0;
}

int frog_panel_txn_short(int madctl, unsigned w, unsigned h, uint32_t budget_us, int *late)
{
	(void)madctl;
	(void)w;
	(void)h;
	(void)budget_us;
	if (late)
		*late = 0;
	return -ENODEV;
}

int frog_panel_txn_gscan(unsigned w, unsigned h, uint32_t budget_us, uint16_t ab[2], uint32_t *rc,
			 int *late)
{
	(void)w;
	(void)h;
	(void)budget_us;
	ab[0] = ab[1] = 0;
	*rc = 0;
	if (late)
		*late = 0;
	return -ENODEV;
}
#endif
