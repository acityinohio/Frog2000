/* SPDX-License-Identifier: MIT
 *
 * frog_panel.h: the only code that touches the SF2000 panel's command bus
 * (docs/design.md section 6.11 "Screen modes").
 *
 * The panel is an ST7789V in 8080 MCU mode.  While the shared pads are on
 * PRGB the SoC's RGB stream only writes the panel's memory (one pixel per
 * clock, into the CASET/RASET window, from the last RAMWR on); the panel
 * shows its memory with its own oscillator.  A command needs the pads on
 * GPIO: a transaction switches them, bit-bangs the bus and switches them
 * back, with interrupts masked (MIPS32 Release 1: Status.IE through
 * mfc0/mtc0, the sequence the Frog2000 kernel itself uses; no di/ei).
 *
 * GPIO-L08 is the VOU's VSYNC (device disptest-002: high 18029 us of each
 * 20451 us frame, low 2422 us = 36 lines), not a panel output.  A short
 * transaction starts while L08 is low and must end within 8 lines (the 10
 * back-porch lines follow VSYNC), so it never cuts a frame the stream is
 * writing.
 *
 * Pads: the constants and masks of the screen service (frog2k
 * sf2000-screen.c panel_control_pinmux / panel_config_outputs /
 * panel_rgb_pad_mux_only), which run at
 * every boot.  They are written, never decided from read-backs, so a
 * transaction works from any pad state.  L09 (VSYNC) stays PRGB.
 *
 * Never sent: RAMCTRL (B0h), COLMOD (3Ah), PORCTRL (B2h), SLPIN, DISPOFF,
 * FRCTRL2 (C6h).  Smooth reads nothing back.  The reads below (RDDID 04h,
 * GSCAN 45h: the panel's scan line) worked on the console;
 * no program on the card uses them (frog_gscan.h).
 *
 * Host builds: frog_panel_init() fails (-ENODEV) and nothing touches
 * hardware.
 */
#ifndef FROG_PANEL_H
#define FROG_PANEL_H

#include <stdint.h>

#define FROG_PANEL_MADCTL_BOOT 0x70u

/* Calibrate CP0 Count against CLOCK_MONOTONIC (round 5, docs/design.md 6.11
 * "Count calibration"): two warm-up clock calls, then 8 bracketed samples
 * (Count, clock, Count) at each end of an interval of at least 50 ms; the
 * narrowest bracket at each end is used whatever its width, so timer noise
 * cannot fail it.  The rate is kept as a 16.16 fixed-point number of ticks
 * per microsecond.  0, or -EIO when the rate is implausible (10..600 ticks
 * per us; every mode but Stock is then unavailable, code "count"),
 * -ENODEV on host builds.  Idempotent.  The rate is for log values and
 * budgets only: no go/no-go decision depends on it (frog_screen.c compares
 * tick ratios). */
int frog_panel_init(void);
/* Count ticks per microsecond, rounded (0 before a successful init). */
uint32_t frog_panel_count_per_us(void);
/* The same as a 16.16 fixed-point number, and 2^32 / rate (for the
 * conversion below).  0 before a successful init. */
uint32_t frog_panel_rate_q16(void);
uint32_t frog_panel_inv_q32(void);
/* Bracket widths in ticks of the two calibration ends (log only). */
void frog_panel_calib_widths(uint32_t *start, uint32_t *end);
uint32_t frog_panel_count(void);
static inline uint32_t frog_panel_count_us(uint32_t c0, uint32_t c1)
{
	return (uint32_t)(((uint64_t)(c1 - c0) * frog_panel_inv_q32()) >> 32);
}
/* Microseconds to ticks (saturates at 2^32 - 1). */
static inline uint32_t frog_panel_us_ticks(uint32_t us)
{
	uint64_t t = ((uint64_t)us * frog_panel_rate_q16()) >> 16;

	return t > 0xffffffffull ? 0xffffffffu : (uint32_t)t;
}

/* The calibration arithmetic (pure; host-tested).  One sample: Count read
 * before (c0) and after (c1) a CLOCK_MONOTONIC read t_ns.  From each group
 * the sample with the narrowest bracket (c1 - c0) is used; Count wraps are
 * handled (the interval must be under 7 s).  Returns the rate in 16.16
 * ticks per us, or 0 when implausible (outside 10..600 ticks per us).
 * *wa, *wb (may be NULL): the bracket widths used. */
struct frog_calib_sample {
	uint32_t c0, c1;
	uint64_t t_ns;
};
uint32_t frog_panel_calib_rate(const struct frog_calib_sample *a, unsigned na,
			       const struct frog_calib_sample *b, unsigned nb,
			       uint32_t *wa, uint32_t *wb);

/* GPIO-L08 level: 1 high (active video side), 0 low (VSYNC). */
int frog_panel_l08(void);
/* Wait (polling, interrupts on) until L08 reads `level`.  0, or -ETIMEDOUT
 * after max_us. */
int frog_panel_wait_level(int level, uint32_t max_us);
/* Wait for a falling edge of L08 (high then low).  0 with *edge_count the
 * Count value just after it, or -ETIMEDOUT after max_us. */
int frog_panel_wait_fall(uint32_t max_us, uint32_t *edge_count);
/* The same for the frame path: 0 with the fall at Count *t, give or take
 * *bound ticks (the last sample that was high and the first that was low lie
 * on either side of it, whatever interrupt came between them); 1: L08 is low
 * already; -ETIMEDOUT: still high after max_ticks.  Then *t is the time of
 * the last sample. */
int frog_panel_poll_fall(uint32_t max_ticks, uint32_t *t, uint32_t *bound);

/* Interrupt mask (Release 1 sequence) and restore of the saved IE bit. */
uint32_t frog_panel_irq_save(void);
void frog_panel_irq_restore(uint32_t saved);

/* The pad switches (exact constants above). */
void frog_panel_pads_gpio(void);
void frog_panel_pads_prgb(void);
/* Bus writes (pads must be on GPIO; frog_panel_pads_gpio() sets the bus
 * idle and reads the port words used here). */
void frog_panel_cmd(uint8_t cmd);
void frog_panel_data(uint8_t data);
/* CASET 0..w-1, RASET 0..h-1, RAMWR. */
void frog_panel_window_ramwr(unsigned w, unsigned h);
/* Read: command then count bytes (the first is the dummy cycle), each
 * sampled at least 1 us after RD fell.  Pads must be on GPIO. */
void frog_panel_read(uint8_t cmd, uint8_t *data, unsigned count);

/*
 * Short transaction: interrupts masked; requires L08 low on entry (else
 * -EAGAIN, nothing done); pads to GPIO; MADCTL madctl if madctl >= 0;
 * window w x h; RAMWR; pads to PRGB.  Returns its duration in us (>= 0).
 * *late is set when the duration exceeded budget_us (the caller repeats
 * it at the next opportunity).
 */
int frog_panel_txn_short(int madctl, unsigned w, unsigned h, uint32_t budget_us, int *late);

/*
 * Scan-line read (no caller on the card, never run on the console while the
 * 9 MHz stream runs): the short transaction with two GSCAN (45h) reads before the window and RAMWR.  ab: the two
 * values; *rc: the Count value at which the first was sampled (within a
 * few us).  The return value, -EAGAIN and *late as above.
 */
int frog_panel_txn_gscan(unsigned w, unsigned h, uint32_t budget_us, uint16_t ab[2], uint32_t *rc,
			 int *late);

#endif
