/* SPDX-License-Identifier: MIT
 *
 * frog_gscan.h: the panel's own refresh, from reads of its scan-line
 * counter (GSCAN 45h; frog_panel_read(), frog_panel_txn_gscan(),
 * the survey of frog_screen.c).
 *
 * Follow uses it (frog_follow.h): one survey at the entry of a game.  It was
 * shown to work on the console (six surveys of 128 pairs of
 * reads in the boot loader's stream: 344 lines, 49.06-49.22 us a line,
 * 59.06-59.25 Hz, residual 0.28-0.29 line rms).
 */
#ifndef FROG_GSCAN_H
#define FROG_GSCAN_H

#include <stdint.h>

/* The counter does not count through the blanking: this panel answers 1
 * for about 25 lines there (true lines about 333 to 13; the highest value
 * read is 332).  A read of 0 or 1 therefore says nothing about the line
 * and is left out. */
#define FROG_GSCAN_BLANK 1u

struct frog_gscan_sample {
	uint32_t t_ns;        /* since the first sample */
	uint16_t a, b;        /* the two reads of the pair */
};
struct frog_gscan_fit {
	int ok;               /* every criterion below met */
	const char *why;      /* first criterion missed, "-" when ok */
	unsigned lines;       /* fitted lines per panel frame */
	uint32_t tp_ps;       /* fitted panel line time, ps */
	uint32_t n0_x100;     /* fitted line at t_ns = 0, 1/100 line (0..lines) */
	uint32_t rms_x100;    /* residual rms, 1/100 line */
	uint32_t rms2_x100;   /* the same for the second-best line count */
	unsigned lines2;
	uint32_t maxres_x100; /* largest residual, 1/100 line */
	uint32_t w90_x100;    /* narrowest window holding 90 % of the residuals */
	uint32_t w90b_x100;   /* the same for the second-best line count */
	unsigned wraps, used, blank, pairs_ok_pct, nmax;
};
/* Least-squares fit of N = (n0 + t / tp) mod L with L a free integer from
 * 336 to 352 and tp from 46.1 to 52.0 us (pure; host-tested).  A pair with
 * a read of 0 or 1 (blank) is not used and not judged.
 * Criteria: the other pairs agree within 1 line in 90 % of reads; at least
 * 2 wraps; residual under 1.0 line rms; the second-best line count's rms
 * at least 1.08 times larger ("ambig" otherwise); no N at or above the
 * fitted L; tp in range.  0, or -1 with too few samples. */
int frog_screen_gscan_fit(const struct frog_gscan_sample *s, unsigned n,
			  struct frog_gscan_fit *out);
/* The same with the line count free in lmin..lmax. */
int frog_screen_gscan_fit_range(const struct frog_gscan_sample *s, unsigned n, unsigned lmin,
				unsigned lmax, struct frog_gscan_fit *out);

#endif
