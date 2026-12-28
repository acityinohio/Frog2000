/* SPDX-License-Identifier: MIT
 *
 * frog_batt.c: battery level from the SAR ADC; the policy is the one in
 * include/frog_batt.h.
 *
 * ADC init (int_en = 0; see the header for why):
 *   1. reg0: int_en (bit0) cleared; bit8 written 0, so nothing is acked;
 *   2. reg3: power-down (bit0) cleared and clk_sel (17:16) = 1, by
 *      read-modify-write of exactly those bits;
 *   3. reg2: default value (7:0) = 0xff, as the original
 *      system has it; debounce untouched;
 *   4. reg1: repeat (31:24) = 1, clk_div (15:8) = 0xff, sar_en (bit0) = 1,
 *      the powerd/UniFrog query profile (frog2k sf2000-powerd.c:143-148);
 *   5. one dout read, discarded.
 * Sampling never spins: a sample is one reg0 read (and one ack write).
 *
 * FROG_HOST builds keep all of this and replace only adc_read/adc_write
 * with a register model fed by frog_batt_inject_raw(), $FROG_HOST_BATT_FILE
 * (re-read at every sample: "<raw> [acked]") or $FROG_HOST_BATT_RAW
 * ("<raw>[,<acked>]"); the default is raw 200, acked, like QEMU.
 * The registers start as an earlier Frog2000 process leaves them (the ADC
 * running: a warm start, what the launcher sees on a return from the
 * player) unless $FROG_HOST_BATT_COLD is set (then as the board resets
 * them: powered down) or a test sets them (frog_batt_host_reset() /
 * _set_regs()).
 * The model's cold start (frog_batt_host_cold() or $FROG_HOST_BATT_COLD
 * "<raw>,<reads>[,<ms>]"; <raw> 0: a cold ADC without wrong values): after an enable (reg3 bit0 cleared with reg1
 * bit0 set, from any other state) the first <reads> reg0 reads, and every
 * read in the first <ms> ms (CLOCK_MONOTONIC), return dout <raw> with
 * int_st set, i.e. conversions that look fresh but are wrong: the device
 * symptom (docs/design.md section 4, frog_batt.h "Start-up").
 * The noise model (frog_batt_host_noise() or $FROG_HOST_BATT_NOISE
 * "<lo>,<hi>[,<seed>]") adds uniform[lo, hi] to every true conversion.
 */
#define _GNU_SOURCE
#include "frog_batt.h"
#include "frog_hw.h"
#include "frog_test_hooks.h"

#include <limits.h>
#include <stdint.h>
#include <string.h>

#define ADC_INT_EN 0x1u
#define ADC_INT_ST 0x100u
#define SAMPLE_PERIOD_US 100000u
#define UNACKED_AFTER_MISSES 20
/* frog_batt_init() without a seed (frog_batt.h "Start-up") */
#define INIT_WINDOW 9            /* fresh conversions that must agree */
#define INIT_GAP_US 2000u        /* poll period */
#define INIT_WARM_POLLS 16       /* about 30 ms */
#define INIT_COLD_POLLS 50       /* about 100 ms */
#define INIT_COLD_DISCARD_US 30000u /* conversions discarded after a cold enable */
#define INIT_SPREAD 4            /* trimmed spread, LSB (ends the polling early) */
#define INIT_MISSES_MAX 9        /* the init counts as 9 misses at most */
#define PLAUSIBLE_MIN_RAW 150    /* 3.0 V: no running console reads less */
#define PLAUSIBLE_MAX_RAW 230    /* 4.6 V */
/* the start-up period (cold only) */
#define STARTUP_FAST 3           /* a step: the median of the last 3 samples ... */
#define STARTUP_STEP_LSB 8       /* ... this far from the shown value: follow at once;
                                  * smaller moves (ADC noise) are not shown */
#define STARTUP_STABLE 10        /* samples without a step */
#define STARTUP_MIN_US 2000000u  /* from its first sample */
/* ... 5 s when its value is at LOW or worse: wrong cold conversions that
 * stay steady for up to 5 s do not latch red (CUTOFF would also stop the
 * launcher's SD writes); a real low battery shows 3 s later than it would */
#define STARTUP_LOW_MIN_US 5000000u
#define STARTUP_MAX_US 10000000u
/* ... and the last 10 samples no longer trend: the means of the oldest 4
 * and the newest 4 are at most 1.5 LSB apart (in half LSB: 3) */
#define STARTUP_TREND_N 4
#define STARTUP_TREND_HALF_LSB 3
/* ... at most 0.5 LSB when the value is at LOW or worse: a reading that
 * still settles upwards slowly (2.5 LSB/s passes the 1.5 LSB rule) is not
 * latched red; a real low battery's noise passes this within a few
 * samples, the 10 s cap ends it anyway */
#define STARTUP_TREND_LOW_HALF_LSB 1
/* the last FROG_BATT_RING samples agree: trimmed spread, wide enough for
 * +/-3 LSB of noise, far narrower than a transient's step */
#define RING_SPREAD 6
/* for 30 s after a cold start-up: 10 samples that agree, 8 LSB or more
 * away from the filter (either way), replace it (wrong values steady for
 * longer than the start-up) */
#define JUMP_WINDOW_US 30000000u
#define JUMP_LSB 8
#define RISE_HOLD_US 60000000u
#define RISE_MIN_PCT 5
#define LOW_PCT 10
#define LOW_SAMPLES 10
#define LOW_CLEAR_PCT 15
#define CRITICAL_RAW 183
#define CUTOFF_RAW 172
/* Leave CRITICAL / CUTOFF only half an LSB above the threshold, so a
 * filtered value sitting on a threshold does not toggle the level. */
#define LEVEL_RELEASE_Q8 128u

#ifndef FROG_HOST
static uint32_t adc_read(unsigned reg)
{
	return frog_reg(FROG_ADC_BASE + 4u * reg)[0];
}

static void adc_write(unsigned reg, uint32_t value)
{
	frog_reg(FROG_ADC_BASE + 4u * reg)[0] = value;
}
#else
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>

static uint32_t host_regs[4];
static int host_raw = -1, host_acked = 1, host_injected;
static unsigned host_acks, host_int_en_sets;
/* cold-start model */
static int host_cold_raw, host_cold_set, host_enabled;
static unsigned host_cold_reads, host_cold_done, host_enables;
static uint64_t host_cold_us, host_enable_at;

static int host_regs_set;
/* noise: every true conversion gets raw + uniform[lo, hi] (LCG) */
static int host_noise_lo, host_noise_hi, host_noise_set;
static unsigned host_noise_rs = 1;

static void host_noise_config(void)
{
	const char *env;
	int lo = 0, hi = 0;
	unsigned seed = 1;

	if (host_noise_set)
		return;
	host_noise_set = 1;
	env = getenv("FROG_HOST_BATT_NOISE");
	if (env && sscanf(env, "%d,%d,%u", &lo, &hi, &seed) >= 2 && lo <= hi) {
		host_noise_lo = lo;
		host_noise_hi = hi;
		host_noise_rs = seed;
	}
}

static int host_noisy(int raw)
{
	host_noise_config();
	if (raw <= 0 || (!host_noise_lo && !host_noise_hi))
		return raw;
	host_noise_rs = host_noise_rs * 1103515245u + 12345u;
	raw += host_noise_lo +
	       (int)((host_noise_rs >> 16) % (unsigned)(host_noise_hi - host_noise_lo + 1));
	return raw < 1 ? 1 : raw > 255 ? 255 : raw;
}

static void host_cold_config(void)
{
	const char *env;
	unsigned raw = 0, reads = 0, ms = 0;

	if (host_cold_set)
		return;
	host_cold_set = 1;
	env = getenv("FROG_HOST_BATT_COLD");
	if (env && sscanf(env, "%u,%u,%u", &raw, &reads, &ms) >= 1 && raw < 256) {
		host_cold_raw = (int)raw;
		host_cold_reads = reads;
		host_cold_us = (uint64_t)ms * 1000u;
	}
}

/* First register access of a program that did not set them: warm (the
 * running ADC), or the board's reset values with $FROG_HOST_BATT_COLD. */
static void host_regs_default(void)
{
	static const uint32_t run[4] = { 0, 0x0100ff01u, 0x000000ffu, 0x00010000u };
	static const uint32_t reset[4] = { 0, 0x20001400u, 0x00000f2du, 0x00000001u };

	if (host_regs_set)
		return;
	host_regs_set = 1;
	memcpy(host_regs, getenv("FROG_HOST_BATT_COLD") ? reset : run, sizeof(host_regs));
	host_enabled = !(host_regs[3] & 1u) && (host_regs[1] & 1u);
}

static int host_is_enabled(void)
{
	return !(host_regs[3] & 1u) && (host_regs[1] & 1u);
}

static void host_note_enable(int was)
{
	if (!was && host_is_enabled()) {
		host_enable_at = frog_now_us();
		host_cold_done = 0;
		host_enables++;
	}
	host_enabled = host_is_enabled();
}

static void host_source(void)
{
	const char *file = getenv("FROG_HOST_BATT_FILE");
	const char *env = getenv("FROG_HOST_BATT_RAW");
	int raw = 200, acked = 1;

	if (host_injected)
		return;
	if (file) {
		char buf[64];
		int fd = open(file, O_RDONLY | O_CLOEXEC);

		if (fd >= 0) {
			ssize_t n = read(fd, buf, sizeof(buf) - 1);

			close(fd);
			if (n > 0) {
				buf[n] = 0;
				if (sscanf(buf, "%d %d", &raw, &acked) < 1)
					raw = 200;
			}
		}
	} else if (env) {
		if (sscanf(env, "%d,%d", &raw, &acked) < 1)
			raw = 200;
	}
	host_raw = raw;
	host_acked = acked;
}

static uint32_t adc_read(unsigned reg)
{
	host_regs_default();
	if (reg == 0) {
		host_source();
		host_cold_config();
		if (host_cold_raw && host_enabled &&
		    (host_cold_done < host_cold_reads ||
		     frog_now_us() - host_enable_at < host_cold_us)) {
			host_cold_done++;
			return (host_regs[0] & ADC_INT_EN) | ADC_INT_ST |
			       ((uint32_t)host_cold_raw << 16);
		}
		return (host_regs[0] & ADC_INT_EN) | (host_acked ? ADC_INT_ST : 0) |
		       ((uint32_t)(host_noisy(host_raw) & 0xff) << 16);
	}
	return host_regs[reg & 3];
}

static void adc_write(unsigned reg, uint32_t value)
{
	host_regs_default();
	if (reg == 0) {
		if (value & ADC_INT_ST)
			host_acks++;
		if (value & ADC_INT_EN)
			host_int_en_sets++;
		host_regs[0] = value & ~ADC_INT_ST;
		return;
	}
	host_regs[reg & 3] = value;
	host_note_enable(host_enabled);
}

void frog_batt_inject_raw(int raw, int acked)
{
	host_raw = raw;
	host_acked = acked;
	host_injected = 1;
}

void frog_batt_host_regs(uint32_t regs[4], unsigned *acks, unsigned *int_en_sets)
{
	memcpy(regs, host_regs, sizeof(host_regs));
	if (acks)
		*acks = host_acks;
	if (int_en_sets)
		*int_en_sets = host_int_en_sets;
}

void frog_batt_host_set_regs(const uint32_t regs[4])
{
	memcpy(host_regs, regs, sizeof(host_regs));
	host_regs_set = 1;
	/* preset state, not an enable: a running ADC stays warm */
	host_enabled = host_is_enabled();
}

void frog_batt_host_cold(int raw, unsigned reads, unsigned ms)
{
	host_cold_set = 1;
	host_cold_raw = raw > 0 && raw < 256 ? raw : 0;
	host_cold_reads = reads;
	host_cold_us = (uint64_t)ms * 1000u;
	host_cold_done = 0;
}

void frog_batt_host_noise(int lo, int hi, unsigned seed)
{
	host_noise_set = 1;
	host_noise_lo = lo <= hi ? lo : 0;
	host_noise_hi = lo <= hi ? hi : 0;
	host_noise_rs = seed;
}

unsigned frog_batt_host_cold_served(unsigned *enables)
{
	if (enables)
		*enables = host_enables;
	return host_cold_done;
}

void frog_batt_host_reset(void)
{
	memset(host_regs, 0, sizeof(host_regs));
	host_regs_set = 1; /* all 0: a cold ADC */
	host_raw = -1;
	host_acked = 1;
	host_injected = 0;
	host_acks = 0;
	host_int_en_sets = 0;
	host_cold_set = 0;
	host_cold_raw = 0;
	host_cold_reads = 0;
	host_cold_us = 0;
	host_cold_done = 0;
	host_enabled = 0;
	host_enables = 0;
	host_noise_set = 1; /* $FROG_HOST_BATT_NOISE is for whole programs */
	host_noise_lo = 0;
	host_noise_hi = 0;
	host_noise_rs = 1;
}
#endif

#ifndef FROG_HOST
void frog_batt_inject_raw(int raw, int acked)
{
	(void)raw;
	(void)acked;
}
#endif

static void adc_init(void)
{
	adc_write(0, adc_read(0) & ~(ADC_INT_EN | ADC_INT_ST));
	adc_write(3, (adc_read(3) & ~(1u | (3u << 16))) | (1u << 16));
	adc_write(2, (adc_read(2) & ~0xffu) | 0xffu);
	adc_write(1, (adc_read(1) & ~0xff00ff01u) | 0x0100ff01u);
	(void)adc_read(0);
}

/* Linear between the Dteyn points (raw -> percent). */
static const struct {
	int raw, pct;
} pct_table[] = { { 183, 0 }, { 186, 25 }, { 190, 50 }, { 194, 75 }, { 200, 100 } };

static int percent_of(uint32_t filt_q8)
{
	unsigned i;

	if (filt_q8 <= (uint32_t)pct_table[0].raw << 8)
		return 0;
	for (i = 1; i < sizeof(pct_table) / sizeof(pct_table[0]); i++) {
		uint32_t hi = (uint32_t)pct_table[i].raw << 8;

		if (filt_q8 <= hi) {
			uint32_t lo = (uint32_t)pct_table[i - 1].raw << 8;
			int span = pct_table[i].pct - pct_table[i - 1].pct;

			return pct_table[i - 1].pct +
			       (int)(((filt_q8 - lo) * (uint32_t)span) / (hi - lo));
		}
	}
	return 100;
}

static int bars_of(int pct)
{
	int bars = (pct + 24) / 25;

	return bars < 0 ? 0 : bars > 4 ? 4 : bars;
}

/* One ADC sample.  Returns the raw value, or -1 for no fresh data; in the
 * init (seeding) a dout read without int_st returns -2 - raw. */
static int take_sample(frog_batt_t *b, int seeding)
{
	uint32_t r0 = adc_read(0);
	int raw = (int)((r0 >> 16) & 0xffu);

	b->n_samples++;
	if (!b->unacked_mode) {
		if (r0 & ADC_INT_ST) {
			/* Fresh conversion: take it, then acknowledge (int_en
			 * stays 0). */
			adc_write(0, (r0 & ~ADC_INT_EN) | ADC_INT_ST);
			b->n_acked++;
			b->n_misses = 0;
		} else {
			b->n_misses++;
			if (!seeding) {
				if (b->n_misses >= UNACKED_AFTER_MISSES)
					b->unacked_mode = 1;
				return -1;
			}
			/* init: dout as is, a fallback when nothing is fresh */
			b->n_unacked++;
			if (raw == 0)
				return -1;
			return -2 - raw;
		}
	} else {
		b->n_unacked++;
	}
	if (raw == 0)
		return -1; /* powerd's "no conversion" value */
	return raw;
}

static void update_display(frog_batt_t *b, uint64_t now_us, int first)
{
	int pct = percent_of(b->filt_q8);
	int was_low = b->level >= FROG_BATT_LOW;
	int was_crit = b->level >= FROG_BATT_CRITICAL;
	int was_cut = b->level == FROG_BATT_CUTOFF;
	int low, crit, cut;
	frog_batt_level_t level;

	if (first) {
		b->percent = pct;
		b->rise_since_us = 0;
	} else if (pct <= b->percent - 1) {
		b->percent = pct;        /* falls at once (1% hysteresis) */
		b->rise_since_us = 0;
	} else if (pct >= b->percent + RISE_MIN_PCT) {
		if (!b->rise_since_us)
			b->rise_since_us = now_us ? now_us : 1;
		else if (now_us - b->rise_since_us >= RISE_HOLD_US) {
			b->percent = pct;
			b->rise_since_us = 0;
		}
	} else {
		b->rise_since_us = 0;
	}
	b->bars = bars_of(b->percent);

	if (pct <= LOW_PCT) {
		if (b->low_count < INT_MAX)
			b->low_count++;
	} else {
		b->low_count = 0;
	}
	low = b->low_count >= LOW_SAMPLES || (was_low && pct < LOW_CLEAR_PCT);
	crit = b->filt_q8 <= (uint32_t)CRITICAL_RAW << 8 ||
	       (was_crit && b->filt_q8 <= ((uint32_t)CRITICAL_RAW << 8) + LEVEL_RELEASE_Q8);
	cut = b->filt_q8 <= (uint32_t)CUTOFF_RAW << 8 ||
	      (was_cut && b->filt_q8 <= ((uint32_t)CUTOFF_RAW << 8) + LEVEL_RELEASE_Q8);
	level = cut ? FROG_BATT_CUTOFF : crit ? FROG_BATT_CRITICAL :
		low ? FROG_BATT_LOW : FROG_BATT_OK;
	if (level >= FROG_BATT_CRITICAL && !was_crit)
		b->critical_edge = 1;
	b->level = level;
	/* Five display states, 4, 3, 2 and 1 bars and
	 * "empty-red": at LOW or worse the icon shows no bars (it is red). */
	if (level >= FROG_BATT_LOW)
		b->bars = 0;
}

static int plausible(int raw)
{
	return raw >= PLAUSIBLE_MIN_RAW && raw <= PLAUSIBLE_MAX_RAW;
}

static void note_raw(frog_batt_t *b, int raw)
{
	b->raw_last = raw;
	if (raw < b->raw_min)
		b->raw_min = raw;
	if (raw > b->raw_max)
		b->raw_max = raw;
}

/* Sort a copy of v[0..n) into out; returns n. */
static int sorted_copy(const int *v, int n, int *out)
{
	int i, j;

	for (i = 0; i < n; i++) {
		for (j = i; j > 0 && out[j - 1] > v[i]; j--)
			out[j] = out[j - 1];
		out[j] = v[i];
	}
	return n;
}

/* max - min without the lowest and the highest value (n >= 5), so one
 * outlier on either side does not count; plain max - min below 5. */
static int trimmed_spread(const int *sorted, int n)
{
	if (n >= 5)
		return sorted[n - 2] - sorted[1];
	return n ? sorted[n - 1] - sorted[0] : 0;
}

/* The last n samples of the start-up ring, oldest first. */
static int ring_last(const frog_batt_t *b, int n, int *out)
{
	int i;

	if (n > b->ring_n)
		n = b->ring_n;
	for (i = 0; i < n; i++)
		out[i] = b->ring[(b->ring_head + FROG_BATT_RING - n + i) % FROG_BATT_RING];
	return n;
}

static void ring_push(frog_batt_t *b, int raw)
{
	b->ring[b->ring_head] = raw;
	b->ring_head = (b->ring_head + 1) % FROG_BATT_RING;
	if (b->ring_n < FROG_BATT_RING)
		b->ring_n++;
}

/* Keep only the last n samples of the ring. */
static void ring_keep(frog_batt_t *b, int n)
{
	int v[FROG_BATT_RING] = { 0 }, i;

	n = ring_last(b, n, v);
	b->ring_n = 0;
	b->ring_head = 0;
	for (i = 0; i < n; i++)
		ring_push(b, v[i]);
}

/* The last FROG_BATT_RING samples still move: the mean of the newest 4
 * is more than 1.5 LSB from the mean of the oldest 4 (a reading that
 * settles gradually, an RC on the sense line: the start-up must not end on
 * a value that is still rising or falling).  Halves of 4, not 5: a value
 * alternating between two codes cancels out.  Fewer samples than
 * FROG_BATT_RING count as moving. */
static int ring_trending(const frog_batt_t *b, int half_lsb)
{
	int v[FROG_BATT_RING] = { 0 }, n = ring_last(b, FROG_BATT_RING, v), i, old = 0, recent = 0;

	if (n < FROG_BATT_RING)
		return 1;
	for (i = 0; i < STARTUP_TREND_N; i++) {
		old += v[i];
		recent += v[FROG_BATT_RING - STARTUP_TREND_N + i];
	}
	/* |recent - old| / N > HALF_LSB / 2 */
	return 2 * (recent > old ? recent - old : old - recent) > half_lsb * STARTUP_TREND_N;
}

/* The median of the last FROG_BATT_RING samples when they agree (trimmed
 * spread <= RING_SPREAD), else -1. */
static int ring_agreed(const frog_batt_t *b)
{
	int v[FROG_BATT_RING] = { 0 }, srt[FROG_BATT_RING], n;

	if (b->ring_n < FROG_BATT_RING)
		return -1;
	n = ring_last(b, FROG_BATT_RING, v);
	sorted_copy(v, n, srt);
	return trimmed_spread(srt, n) <= RING_SPREAD ? srt[n / 2] : -1;
}

/* The start-up display shows raw: no level but OK, UNKNOWN while raw is
 * implausible. */
static int dist(int a, int b)
{
	return a > b ? a - b : b - a;
}

static void startup_show(frog_batt_t *b, int raw)
{
	b->shown = raw;
	b->filt_q8 = (uint32_t)raw << 8;
	b->valid = plausible(raw);
	b->percent = b->valid ? percent_of(b->filt_q8) : 0;
	/* "?" (UNKNOWN) while the value is implausible, or at LOW or worse:
	 * not confirmed until the start-up ends (an empty outline would be
	 * the device symptom if the value is a wrong one) */
	b->level = b->valid && b->percent > LOW_PCT ? FROG_BATT_OK : FROG_BATT_UNKNOWN;
	if (b->level == FROG_BATT_UNKNOWN)
		b->percent = 0;
	b->bars = bars_of(b->percent);
	b->rise_since_us = 0;
	b->low_count = 0;
	b->stable = 0;
}

/* The start-up's sum restarts from the ring's samples within a step of
 * the shown value (after a step: the last samples that made it). */
static void startup_sum_restart(frog_batt_t *b)
{
	int v[FROG_BATT_RING] = { 0 }, n = ring_last(b, FROG_BATT_RING, v), i;

	b->sum = 0;
	b->sum_n = 0;
	for (i = 0; i < n; i++)
		if (dist(v[i], b->shown) < STARTUP_STEP_LSB) {
			b->sum += v[i];
			b->sum_n++;
		}
}

/* The start-up's value (Q8): the mean of the samples since the last step
 * (ADC noise averages out: +/-3 LSB uniform over 20..30 samples is about
 * +/-0.4 LSB, where a median of 10 is off by 2 LSB one time in ten). */
static uint32_t startup_value_q8(const frog_batt_t *b)
{
	if (!b->sum_n)
		return (uint32_t)b->shown << 8;
	return (uint32_t)((b->sum * 256 + b->sum_n / 2) / b->sum_n);
}

/* The value the start-up would end on (Q8): the mean since the last
 * step, or the recent samples' mean after a gradual settle (below). */
static uint32_t startup_end_value(const frog_batt_t *b)
{
	uint32_t v = startup_value_q8(b);
	int r[FROG_BATT_RING] = { 0 }, n = ring_last(b, FROG_BATT_RING, r), i, rn = 0;
	int32_t rs = 0;

	/* After a gradual settle the samples since the last step began low
	 * (or high): when the last FROG_BATT_RING samples' mean (those within
	 * a step of the shown value) is more than 1.5 LSB from that mean, the
	 * recent samples are the value. */
	for (i = 0; n == FROG_BATT_RING && i < n; i++)
		if (dist(r[i], b->shown) < STARTUP_STEP_LSB) {
			rs += r[i];
			rn++;
		}
	if (rn == FROG_BATT_RING) {
		uint32_t rv = (uint32_t)((rs * 256 + rn / 2) / rn);

		if ((rv > v ? rv - v : v - rv) > 384u)
			v = rv;
	}
	return v;
}

/* Leave the start-up: the filter becomes the start-up's value
 * (startup_end_value), the display shows it and the levels apply at
 * once.  An implausible value (only at the 10 s cap) is no value: UNKNOWN
 * until a plausible sample comes. */
static void startup_end(frog_batt_t *b, uint64_t now_us)
{
	uint32_t v = startup_end_value(b);

	b->startup = 0;
	if (b->cold)
		b->jump_until_us = now_us + JUMP_WINDOW_US;
	if (!plausible((int)((v + 128) >> 8))) {
		b->valid = 0;
		b->level = FROG_BATT_UNKNOWN;
		b->percent = 0;
		b->bars = 0;
		b->low_count = 0;
		return;
	}
	b->filt_q8 = v;
	b->valid = 1;
	b->level = FROG_BATT_OK;
	/* 1 s of agreeing samples at <= 10% is a complete LOW run */
	b->low_count = percent_of(b->filt_q8) <= LOW_PCT ? LOW_SAMPLES - 1 : 0;
	update_display(b, now_us, 1);
}

static void startup_sample(frog_batt_t *b, int raw, uint64_t now_us)
{
	int v[FROG_BATT_RING] = { 0 }, srt[FROG_BATT_RING], n, fast;

	if (!b->startup_t0_us)
		b->startup_t0_us = now_us ? now_us : 1;
	n = ring_last(b, STARTUP_FAST, v);
	sorted_copy(v, n, srt);
	fast = n == STARTUP_FAST ? srt[1] : v[n - 1];
	if (!b->shown || dist(fast, b->shown) >= STARTUP_STEP_LSB) {
		/* the first value, or a step (wrong conversions ended, or
		 * started): follow at once; the ring restarts from the samples
		 * that made the step */
		ring_keep(b, n);
		startup_show(b, fast);
		startup_sum_restart(b);
	} else {
		/* no step: the shown value stays (ADC noise does not move the
		 * icon); the sample counts for the end's value unless it is an
		 * outlier (a step's first sample, a glitch) */
		if (dist(raw, b->shown) < STARTUP_STEP_LSB) {
			b->sum += raw;
			b->sum_n++;
		}
		if (b->stable < INT_MAX)
			b->stable++;
	}
	if (now_us - b->startup_t0_us >= STARTUP_MAX_US) {
		startup_end(b, now_us);
		return;
	}
	{
		/* a value at LOW or worse: 5 s, and no trend to half an LSB */
		uint32_t v = startup_end_value(b);
		int low = percent_of(v) <= LOW_PCT;
		uint64_t min_us = low ? STARTUP_LOW_MIN_US : STARTUP_MIN_US;

		if (now_us - b->startup_t0_us >= min_us && b->stable >= STARTUP_STABLE &&
		    plausible((int)((v + 128) >> 8)) &&
		    !ring_trending(b, low ? STARTUP_TREND_LOW_HALF_LSB : STARTUP_TREND_HALF_LSB))
			startup_end(b, now_us);
	}
}

static void accept_sample(frog_batt_t *b, int raw, uint64_t now_us)
{
	note_raw(b, raw);
	ring_push(b, raw);
	if (b->startup) {
		startup_sample(b, raw, now_us);
		return;
	}
	if (!b->valid) {
		/* no value yet (an implausible start-up): the first plausible
		 * sample is one */
		if (!plausible(raw))
			return;
		b->filt_q8 = (uint32_t)raw << 8;
		b->valid = 1;
		b->level = FROG_BATT_OK;
		update_display(b, now_us, 1);
		return;
	}
	if (b->jump_until_us && now_us < b->jump_until_us) {
		int med = ring_agreed(b);

		if (med > 0 && plausible(med) &&
		    dist(med << 8, (int)b->filt_q8) >= JUMP_LSB << 8) {
			/* the start-up settled on wrong values: start over from
			 * the agreeing samples, levels re-evaluated */
			b->filt_q8 = (uint32_t)med << 8;
			b->level = FROG_BATT_OK;
			b->low_count = percent_of(b->filt_q8) <= LOW_PCT ? LOW_SAMPLES - 1 : 0;
			b->n_jumps++;
			update_display(b, now_us, 1);
			return;
		}
	}
	{
		/* EMA, alpha = 1/64, rounded symmetrically. */
		int32_t d = (int32_t)((uint32_t)raw << 8) - (int32_t)b->filt_q8;
		int32_t step = d >= 0 ? (d + 32) >> 6 : -((-d + 32) >> 6);

		b->filt_q8 = (uint32_t)((int32_t)b->filt_q8 + step);
	}
	update_display(b, now_us, 0);
}

/* Before adc_init(): is the ADC already running as adc_init() leaves it
 * (an earlier Frog2000 process of this boot set it up)? */
static int adc_running(void)
{
	return (adc_read(1) & 0xff00ff01u) == 0x0100ff01u &&
	       (adc_read(3) & (1u | (3u << 16))) == (1u << 16) &&
	       (adc_read(2) & 0xffu) == 0xffu;
}

/* No seed: poll the ADC (frog_batt.h "Start-up") until INIT_WINDOW fresh
 * conversions agree (or the polls run out); sets filt_q8 / valid from
 * their median when it is plausible. */
static void init_sample(frog_batt_t *b)
{
	int fresh[INIT_WINDOW], stale[INIT_WINDOW], srt[INIT_WINDOW];
	int nf = 0, ns = 0, hf = 0, hs = 0, i, n;
	int polls = b->cold ? INIT_COLD_POLLS : INIT_WARM_POLLS;
	uint64_t t0 = frog_now_us(), t = t0;

	for (i = 0; i < polls; i++) {
		int raw;

		if (i) {
			t += INIT_GAP_US;
			frog_sleep_until_us(t);
		}
		raw = take_sample(b, 1);
		if (raw == -1)
			continue;
		if (raw < -1) {
			/* no int_st: kept only for a module that never sees one */
			raw = -2 - raw;
			note_raw(b, raw);
			stale[hs] = raw;
			hs = (hs + 1) % INIT_WINDOW;
			ring_push(b, raw);
			if (ns < INIT_WINDOW)
				ns++;
			continue;
		}
		note_raw(b, raw);
		if (b->cold && frog_now_us() - t0 < INIT_COLD_DISCARD_US) {
			b->n_discarded++;
			continue;
		}
		fresh[hf] = raw;
		hf = (hf + 1) % INIT_WINDOW;
		ring_push(b, raw); /* the start-up's ring starts with them */
		if (nf < INIT_WINDOW)
			nf++;
		if (nf == INIT_WINDOW) {
			sorted_copy(fresh, nf, srt);
			if (trimmed_spread(srt, nf) <= INIT_SPREAD && plausible(srt[nf / 2]))
				break;
		}
	}
	if (b->n_misses > INIT_MISSES_MAX)
		b->n_misses = INIT_MISSES_MAX;
	if (nf)
		n = sorted_copy(fresh, nf, srt);
	else
		n = sorted_copy(stale, ns, srt);
	if (n && plausible(srt[n / 2])) {
		b->filt_q8 = (uint32_t)srt[n / 2] << 8;
		b->valid = 1;
	}
}

static void batt_init(frog_batt_t *b, uint32_t seed_q8, int boot)
{
	uint64_t t0 = frog_now_us();

	memset(b, 0, sizeof(*b));
	b->level = FROG_BATT_UNKNOWN;
	b->raw_min = 255;
	b->raw_max = 0;
	b->cold = !adc_running();
	b->cold_by_boot = boot && !b->cold;
	if (boot)
		b->cold = 1;
	adc_init();
	if (seed_q8 && !plausible((int)(seed_q8 >> 8)))
		seed_q8 = 0; /* not a filter state: sample instead */
	if (seed_q8) {
		b->filt_q8 = seed_q8;
		b->valid = 1;
		/* The seed is the filter state of the previous process, which
		 * took its samples: a LOW run carries over (no LOW flicker at
		 * every launcher <-> player hand-over). */
		if (percent_of(seed_q8) <= LOW_PCT)
			b->low_count = LOW_SAMPLES - 1;
		update_display(b, frog_now_us(), 1);
	} else {
		init_sample(b);
		if (!b->cold && b->valid) {
			/* warm: the median of the polls is as good as a seed,
			 * whether or not they agreed (noise): levels at once, a
			 * LOW run carries over on a return from the player */
			if (percent_of(b->filt_q8) <= LOW_PCT)
				b->low_count = LOW_SAMPLES - 1;
			update_display(b, frog_now_us(), 1);
		} else {
			/* cold, or warm without a plausible value: start-up */
			b->startup = 1;
			if (b->valid) {
				startup_show(b, (int)(b->filt_q8 >> 8));
				startup_sum_restart(b); /* from the polls */
			}
		}
	}
	b->next_us = 0;
	b->init_us = (uint32_t)(frog_now_us() - t0);
}

void frog_batt_init(frog_batt_t *b, uint32_t seed_q8)
{
	batt_init(b, seed_q8, 0);
}

void frog_batt_init_boot(frog_batt_t *b)
{
	batt_init(b, 0, 1);
}

void frog_batt_tick(frog_batt_t *b, uint64_t now_us)
{
	int raw;

	if (b->next_us && now_us < b->next_us)
		return;
	b->next_us = b->next_us ? b->next_us + SAMPLE_PERIOD_US : now_us + SAMPLE_PERIOD_US;
	if (b->next_us <= now_us)
		b->next_us = now_us + SAMPLE_PERIOD_US;
	raw = take_sample(b, 0);
	if (raw > 0)
		accept_sample(b, raw, now_us);
}

uint32_t frog_batt_seed(const frog_batt_t *b)
{
	return b->valid && !b->startup ? b->filt_q8 : 0;
}
