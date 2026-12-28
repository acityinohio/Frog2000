/* SPDX-License-Identifier: MIT
 *
 * frog_batt.h: battery level from the SAR ADC (docs/hardware.md).
 *
 * Sampling is non-blocking: call frog_batt_tick() once per frame; it takes
 * one sample at most every 100 ms (10 Hz) and never spins on the ADC.
 *
 * ADC (base 0xB8818400): reg0 bit0 int_en, bit8 int_st (write 1 to clear,
 * the acknowledge), bits 23:16 dout; reg1 bit0 sar_en, 15:8 clk_div,
 * 31:24 repeat; reg2 7:0 default, 15:8 debounce; reg3 bit0 power-down,
 * bit4 inpsel, 17:16 clk_sel.  The init sequence is the one the
 * original system uses EXCEPT that reg0
 * int_en (bit0) is written 0, as powerd and the EC do: Linux has no IRQ-45
 * handler and the sysint irqchip does not mask unmapped pending sources, so
 * int_en=1 could livelock the CPU on the device.
 * reg3 is changed only by read-modify-write of bit0 and bits 17:16.  Never
 * touch the sysint enable registers (0xB8800038/3C/40) from userspace.
 *
 * Per sample ("acked" mode): if reg0 bit8 is set, dout is a fresh conversion:
 * take it, then write bit8 (keeping bit0 = 0) to acknowledge.  If bit8
 * stays clear for 20 consecutive samples (int_st may not latch with
 * int_en=0; the polls of frog_batt_init() count as 9 at most) the module
 * falls back to "unacked" mode and reads dout directly
 * (what powerd and UniFrog do).  Both counts are kept so device logs can
 * settle which mode works.
 *
 * Scale (Dteyn, unverified): mV = raw * 20.  Percent: linear between
 * raw 183 -> 0%, 186 -> 25%, 190 -> 50%, 194 -> 75%, 200 -> 100%.
 *
 * Start-up (measured: after a cold boot the launcher showed
 * the red empty icon at a full battery, raw 204, and only a launcher
 * restart fixed it; the device logs hold only warm reads, so the cause, a
 * cold ADC's first conversions reading low, is the likeliest one, not an
 * observed one):
 *   Warm start: frog_batt_init() finds the ADC configured as adc_init()
 *     leaves it (an earlier Frog2000 process ran it: a return from the
 *     player, the player, frogbench-run).  It polls every 2 ms (at most
 *     16 polls, ending early once 9 fresh (acked) conversions agree within
 *     4 LSB, trimmed spread: max - min without the lowest and highest);
 *     the median of the last 9 seeds the filter whether or not they agreed
 *     (ADC noise), levels apply at once and a LOW run carries over as with
 *     a seed: the same icon as the player's, red stays red.  Only when that
 *     median is implausible (outside raw 150..230: 3.0..4.6 V) or there is
 *     no sample does a start-up period follow (as below).
 *   Cold start (the ADC was powered down or set up otherwise; the first
 *     process of a boot, which the launcher's first start also forces with
 *     frog_batt_init_boot()): the conversions of the first 30 ms after the
 *     enable are discarded and the polling may last 100 ms (the launcher
 *     does this before its first frame, under the boot splash).  Then
 *     always a start-up period:
 *       - the icon shows the polls' median; it moves only on a step: when
 *         the median of the last 3 samples is 8 LSB (0.16 V) or more away
 *         (wrong conversions ended), the icon shows it at once and the
 *         sample ring restarts from those 3.  Smaller moves (ADC noise)
 *         never move the icon.  No 60 s rise hold.  Level OK; UNKNOWN (a
 *         dim "?") while the shown value is implausible or at LOW or
 *         worse (10% or less: not yet confirmed, and an empty outline
 *         would be the device symptom if it is a wrong value): LOW,
 *         CRITICAL and CUTOFF are never taken from the first samples;
 *       - it ends when 2 s have passed since the first sample (5 s when
 *         its value is at LOW or worse, so wrong values steady for up to
 *         5 s after the enable never latch red or CUTOFF), 10 samples
 *         (1 s) have come without a step, they no longer trend (the means
 *         of the oldest 4 and the newest 4 of the last 10 are at most
 *         1.5 LSB apart, 0.5 LSB for a value at LOW or worse: a
 *         reading that settles gradually is followed, not latched while it
 *         still rises) and their value is plausible, or after 10 s
 *         whatever the samples are.  The value is the mean of
 *         the polls and samples since the last step, those within 8 LSB of
 *         the shown value (a glitch does not count; +/-3 LSB of noise
 *         averages to about +/-0.4).  The filter takes it, the display
 *         shows it and the levels apply at once (a LOW run counts as
 *         complete), so a low battery is reported 5 s after the launcher
 *         starts (about 3 s after its first menu frame, which the 2 s
 *         splash holds back) and CUTOFF at the latest after 10 s.  An implausible
 *         value at the 10 s cap is no value: UNKNOWN until a plausible
 *         sample;
 *       - frog_batt_seed() is 0 meanwhile: a player started then seeds
 *         itself (warm);
 *       - for 30 s after a cold start-up has ended, 10 samples that agree
 *         (trimmed spread <= 6 LSB) with a plausible median 8 LSB (0.16 V)
 *         or more above or below the filter replace it (display and levels
 *         at once): wrong values that stayed steady for longer than the
 *         start-up (low ones: more than 5 s; plausible high ones: more
 *         than 2 s) are corrected 1 s after they end, either way.
 *   A seed outside raw 150..230 is ignored (treated as no seed).
 * Filter: EMA alpha = 1/64 on raw (Q8), seeded as above.
 * Display (after the start-up): 0..4 bars and percent fall only while
 * running (1% hysteresis); they rise only after 60 s at 5% or more above
 * the shown value.  At LOW or worse the bars are 0 (five states:
 * 4, 3, 2, 1 bars, empty-red).
 * Levels:
 *   LOW       percent <= 10 for 10 consecutive samples; clears at >= 15%
 *   CRITICAL  filtered raw <= 183  (flush SRAM once, steady warning)
 *   CUTOFF    filtered raw <= 172  (no SD writes; Save State refused)
 * Charger detect is not implemented: frog2k's loader, kernel and init drive
 * GPIO-L25 as an output (status LED), so it cannot be read as an input.
 */
#ifndef FROG_BATT_H
#define FROG_BATT_H

#include <stdint.h>

#define FROG_BATT_RING 10

typedef enum {
	FROG_BATT_UNKNOWN = 0, /* no valid sample yet: icon drawn as outline */
	FROG_BATT_OK,
	FROG_BATT_LOW,
	FROG_BATT_CRITICAL,
	FROG_BATT_CUTOFF,
} frog_batt_level_t;

typedef struct {
	int valid;
	uint32_t filt_q8;     /* filtered raw * 256 */
	int raw_last;         /* last raw dout accepted */
	int percent;          /* displayed, 0..100 */
	int bars;             /* displayed, 0..4 */
	frog_batt_level_t level;
	int low_count;        /* consecutive samples at <= 10% */
	int critical_edge;    /* set once when CRITICAL is first reached; caller clears */
	int unacked_mode;
	uint64_t next_us, rise_since_us;
	uint32_t n_samples, n_acked, n_unacked, n_misses;
	int raw_min, raw_max;
	/* start-up (see above) */
	int cold;             /* the ADC was not running when init began */
	int startup;          /* in the start-up period */
	uint64_t startup_t0_us; /* time of its first sample (0: none yet) */
	int ring[FROG_BATT_RING], ring_n, ring_head; /* its last samples */
	uint32_t n_discarded; /* fresh conversions discarded after a cold enable */
	uint64_t jump_until_us; /* end of the post-start-up jump window (0: none) */
	uint32_t n_jumps;     /* filter replaced in that window */
	uint32_t init_us;     /* time frog_batt_init() took */
	int shown;            /* start-up: the raw value shown (0: none yet) */
	int stable;           /* start-up: samples since the last step */
	int32_t sum;          /* start-up: sum of the samples since the last step */
	int sum_n;            /*   (within a step of the shown value), and their count */
	int cold_by_boot;     /* frog_batt_init_boot() found the ADC running: cold anyway */
} frog_batt_t;

/* Initialise the ADC and the filter.  seed_q8 != 0 continues the filter of
 * the previous process (the launcher passes it to the player with
 * --batt=<seed>); 0 samples the ADC: 18..32 ms warm, 50..100 ms cold
 * (see "Start-up" above). */
void frog_batt_init(frog_batt_t *b, uint32_t seed_q8);
/* The boot's first Frog2000 process (the launcher's first start): no seed,
 * and a cold start whatever the ADC registers say (were they left as
 * adc_init() leaves them by something before Linux, the conversions could
 * still be the cold ones; cold_by_boot records that case). */
void frog_batt_init_boot(frog_batt_t *b);
void frog_batt_tick(frog_batt_t *b, uint64_t now_us);
/* The filter state for the next process; 0 (no seed) during the start-up. */
uint32_t frog_batt_seed(const frog_batt_t *b);
/* Host builds: tests set the raw value the next samples return. */
void frog_batt_inject_raw(int raw, int acked);

#endif
