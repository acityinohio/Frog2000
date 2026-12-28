/* SPDX-License-Identifier: MIT
 *
 * t_batt.c: battery module with injected raw sequences: the ADC init
 * (int_en never set, read-modify-write of reg3), median seed, EMA filter,
 * display hysteresis, LOW / CRITICAL / CUTOFF with their sample counts,
 * critical_edge, the acked -> unacked fallback, the 10 Hz schedule; the
 * cold start (frog_batt.h "Start-up") with the host model's cold
 * conversions (the device symptom) and the hand-overs.
 *
 * "warm" below presets the ADC registers as frog_batt's adc_init() leaves
 * them (an earlier process ran it), so frog_batt_init() takes the warm
 * path; frog_batt_host_reset() alone leaves them 0: a cold ADC.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_batt.h"
#include "frog_test_hooks.h"

#include <stdlib.h>
#include <string.h>

#define MS 1000ull

/* frog_batt_host_reset() + the registers of a running ADC (warm start) */
static void warm_reset(int raw, int acked)
{
	static const uint32_t run[4] = { 0x00cc0000u, 0x0100ff01u, 0x000000ffu, 0x00010000u };

	frog_batt_host_reset();
	frog_batt_host_set_regs(run);
	frog_batt_inject_raw(raw, acked);
}

/* the filter, recomputed independently */
static uint32_t ema(uint32_t f, int raw)
{
	int32_t d = (int32_t)((uint32_t)raw << 8) - (int32_t)f;

	return (uint32_t)((int32_t)f + (d >= 0 ? (d + 32) >> 6 : -((-d + 32) >> 6)));
}

void t_batt_init(void)
{
	frog_batt_t b;
	uint32_t regs[4], pre[4] = { 0x00000101u, 0xaa00aa00u, 0x00003300u, 0x00020011u };
	unsigned acks, en;

	/* cold (reg3 powered down, reg1 not ours): registers, discard window,
	 * provisional value, start-up period */
	frog_batt_host_reset();
	frog_batt_host_set_regs(pre);
	frog_batt_inject_raw(190, 1);
	frog_batt_init(&b, 0);
	frog_batt_host_regs(regs, &acks, &en);
	CHECK_EQ(regs[0] & 1u, 0);              /* int_en stays 0 */
	CHECK_EQ(en, 0);                        /* never written as 1 */
	CHECK_EQ(regs[1], 0x0100ff01u);         /* repeat 1, clk_div 0xff, sar_en */
	CHECK_EQ(regs[2], 0x000033ffu);         /* default 0xff, debounce kept */
	CHECK_EQ(regs[3], 0x00010010u);         /* clk_sel 1, power-down 0, inpsel kept */
	CHECK_EQ(b.cold, 1);
	CHECK(b.n_discarded >= 10);             /* 30 ms of conversions at 2 ms */
	CHECK_EQ(acks, b.n_discarded + 9);      /* then nine that agree */
	CHECK(b.init_us >= 30000 && b.init_us < 150000);
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.filt_q8, 190u << 8);
	CHECK_EQ(b.percent, 50);
	CHECK_EQ(b.bars, 2);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.startup, 1);
	CHECK_EQ(b.unacked_mode, 0);
	CHECK_EQ(frog_batt_seed(&b), 0);        /* no seed during the start-up */

	/* warm: nine fresh conversions that agree, nothing discarded */
	warm_reset(190, 1);
	frog_batt_init(&b, 0);
	frog_batt_host_regs(regs, &acks, &en);
	CHECK_EQ(b.cold, 0);
	CHECK_EQ(acks, 9);
	CHECK_EQ(b.n_acked, 9);
	CHECK_EQ(b.n_discarded, 0);
	CHECK(b.init_us < 100000);
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.filt_q8, 190u << 8);
	CHECK_EQ(b.percent, 50);
	CHECK_EQ(b.bars, 2);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(frog_batt_seed(&b), 190u << 8);
	/* the ADC as init left it is warm for the next process */
	frog_batt_init(&b, 0);
	CHECK_EQ(b.cold, 0);

	/* seed from the previous process: no ADC sample */
	frog_batt_host_reset();
	frog_batt_inject_raw(200, 1);
	frog_batt_init(&b, (186u << 8) + 128);
	frog_batt_host_regs(regs, &acks, &en);
	CHECK_EQ(acks, 0);
	CHECK_EQ(b.filt_q8, (186u << 8) + 128);
	CHECK_EQ(b.percent, 28);
	CHECK_EQ(b.bars, 2);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.startup, 0);
	/* an implausible seed (below raw 150 or above 230) is no seed */
	warm_reset(200, 1);
	frog_batt_init(&b, 120u << 8);
	CHECK_EQ(b.filt_q8, 200u << 8);
	CHECK_EQ(b.n_acked, 9);
	CHECK_EQ(b.level, FROG_BATT_OK);
	warm_reset(200, 1);
	frog_batt_init(&b, 240u << 8);
	CHECK_EQ(b.filt_q8, 200u << 8);
	frog_batt_host_reset();
}

void t_batt_filter(void)
{
	frog_batt_t b;
	uint32_t f;
	uint64_t t = 10 * 1000000ull;
	int i;

	warm_reset(195, 1);
	frog_batt_init(&b, 0);
	f = b.filt_q8;
	CHECK_EQ(f, 195u << 8);
	/* 10 Hz: a tick sooner than 100 ms after the last sample is a no-op */
	frog_batt_tick(&b, t);
	CHECK_EQ(b.n_samples, 10);
	frog_batt_tick(&b, t + 50 * MS);
	CHECK_EQ(b.n_samples, 10);
	frog_batt_tick(&b, t + 100 * MS);
	CHECK_EQ(b.n_samples, 11);
	t += 100 * MS;
	/* EMA alpha 1/64 in Q8, step by step */
	frog_batt_inject_raw(185, 1);
	for (i = 0; i < 200; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		f = ema(f, 185);
		CHECK_EQ(b.filt_q8, f);
	}
	CHECK(b.filt_q8 >= (185u << 8) && b.filt_q8 < (186u << 8));
	CHECK_EQ(b.raw_last, 185);
	CHECK_EQ(b.raw_min, 185);
	CHECK_EQ(b.raw_max, 195);
	/* raw 0 ("no conversion") is ignored */
	frog_batt_inject_raw(0, 1);
	f = b.filt_q8;
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.filt_q8, f);
	/* median seed rejects outliers */
	warm_reset(190, 1);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.filt_q8, 190u << 8);
}

/* Run ticks at raw until pred or max samples; returns samples used. */
static int run_until(frog_batt_t *b, uint64_t *t, int raw, int max, int (*pred)(const frog_batt_t *))
{
	int n = 0;

	frog_batt_inject_raw(raw, 1);
	while (n < max && !pred(b)) {
		*t += 100 * MS;
		frog_batt_tick(b, *t);
		n++;
	}
	return n;
}

static int is_low(const frog_batt_t *b)
{
	return b->level == FROG_BATT_LOW;
}

static int is_crit(const frog_batt_t *b)
{
	return b->level == FROG_BATT_CRITICAL;
}

static int is_cut(const frog_batt_t *b)
{
	return b->level == FROG_BATT_CUTOFF;
}

void t_batt_display(void)
{
	frog_batt_t b;
	uint64_t t = 5 * 1000000ull;
	int shown, i;

	warm_reset(194, 1);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.percent, 75);
	CHECK_EQ(b.bars, 3);
	/* a small rise (< 5%: 194 -> 195 is +4%) never shows */
	frog_batt_inject_raw(195, 1);
	for (i = 0; i < 1000; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.percent, 75);
	CHECK_EQ(b.rise_since_us, 0);
	/* falls at once by >= 1% */
	frog_batt_inject_raw(190, 1);
	for (i = 0; i < 300; i++) {
		int before = b.percent;

		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK(b.percent <= before);
	}
	CHECK(b.percent >= 50 && b.percent <= 51);
	CHECK_EQ(b.bars, 2);
	shown = b.percent;
	/* a big rise shows only after 60 s at >= +5% */
	frog_batt_inject_raw(200, 1);
	{
		uint64_t start = 0;

		for (i = 0; i < 3000; i++) {
			int pct_now;

			t += 100 * MS;
			frog_batt_tick(&b, t);
			pct_now = b.percent;
			if (!start && b.rise_since_us)
				start = t;
			if (pct_now != shown)
				break;
		}
		CHECK(start != 0);
		CHECK(t - start >= 60000 * MS);
		CHECK(t - start < 60000 * MS + 200 * MS);
		CHECK(b.percent >= shown + 5);
	}
}

void t_batt_levels(void)
{
	frog_batt_t b;
	uint64_t t = 1000000ull;
	int n;

	warm_reset(186, 1);
	frog_batt_init(&b, 0); /* 25% */
	CHECK_EQ(b.level, FROG_BATT_OK);
	/* a warm start whose samples agree is as good as a seed: a LOW run
	 * carries over (no LOW flicker on a return from the player) */
	warm_reset(184, 1);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.percent, 8);
	CHECK_EQ(b.level, FROG_BATT_LOW);
	CHECK_EQ(b.bars, 0);
	/* LOW: percent <= 10 for 10 consecutive samples, counted from the
	 * first sample at <= 10% */
	warm_reset(186, 1);
	frog_batt_init(&b, 0);
	b.filt_q8 = 184u << 8;
	t += 100 * MS;
	frog_batt_inject_raw(184, 1);
	frog_batt_tick(&b, t);
	CHECK_EQ(b.percent, 8);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.low_count, 1);
	CHECK_EQ(b.bars, 1);   /* 8%, not LOW yet: one bar */
	n = run_until(&b, &t, 184, 100, is_low);
	CHECK_EQ(n, 9);
	CHECK_EQ(b.low_count, 10);
	CHECK_EQ(b.critical_edge, 0);
	CHECK_EQ(b.bars, 0);   /* LOW: the empty red icon */
	/* stays LOW below 15%, clears at >= 15% */
	{
		frog_batt_t c = b;

		c.filt_q8 = (185u << 8); /* 16% */
		frog_batt_inject_raw(185, 1);
		t += 100 * MS;
		frog_batt_tick(&c, t);
		CHECK_EQ(c.level, FROG_BATT_OK);
		CHECK_EQ(c.bars, 1);   /* LOW cleared: bars come back */
		c = b;
		c.filt_q8 = (184u << 8) + 200; /* 14% */
		frog_batt_inject_raw(184, 1);
		t += 100 * MS;
		frog_batt_tick(&c, t);
		CHECK_EQ(c.percent, 8); /* the display never rose */
		CHECK_EQ(c.level, FROG_BATT_LOW);
	}
	/* a seed from the previous process carries a LOW run over */
	frog_batt_init(&b, (184u << 8) + 50); /* 9% */
	CHECK_EQ(b.percent, 9);
	CHECK_EQ(b.level, FROG_BATT_LOW);
	/* one sample above 10% resets the count */
	warm_reset(186, 1);
	frog_batt_init(&b, 0);
	b.filt_q8 = 184u << 8;
	run_until(&b, &t, 184, 5, is_low);
	CHECK_EQ(b.low_count, 5);
	b.filt_q8 = 185u << 8;
	frog_batt_inject_raw(185, 1);
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.low_count, 0);
	CHECK_EQ(b.level, FROG_BATT_OK);

	/* CRITICAL at filtered raw <= 183, edge set once */
	frog_batt_init(&b, (184u << 8) + 10);
	n = run_until(&b, &t, 170, 200, is_crit);
	CHECK(b.level == FROG_BATT_CRITICAL);
	CHECK(b.filt_q8 <= 183u << 8);
	CHECK(b.filt_q8 > (183u << 8) - 256);
	CHECK_EQ(b.critical_edge, 1);
	b.critical_edge = 0; /* the caller clears it */
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.critical_edge, 0);
	/* CUTOFF at <= 172 */
	run_until(&b, &t, 160, 2000, is_cut);
	CHECK_EQ(b.level, FROG_BATT_CUTOFF);
	CHECK(b.filt_q8 <= 172u << 8 && b.filt_q8 > (172u << 8) - 256);
	CHECK_EQ(b.critical_edge, 0); /* already critical: no new edge */
	CHECK_EQ(b.percent, 0);
	CHECK_EQ(b.bars, 0);
	/* release needs half an LSB above the threshold */
	b.filt_q8 = (172u << 8) + 100;
	frog_batt_inject_raw(172, 1);
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.level, FROG_BATT_CUTOFF);
	b.filt_q8 = (172u << 8) + 300;
	frog_batt_inject_raw(175, 1);
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.level, FROG_BATT_CRITICAL);
	/* straight from OK to CUTOFF (seeded low): edge set */
	frog_batt_init(&b, 170u << 8);
	CHECK_EQ(b.level, FROG_BATT_CUTOFF);
	CHECK_EQ(b.critical_edge, 1);
}

void t_batt_unacked(void)
{
	frog_batt_t b;
	uint64_t t = 1000000ull;
	uint32_t regs[4], f;
	unsigned acks, en;
	int i;

	/* int_st never latches: the init still reads dout; warm, the median
	 * of the polls seeds the filter like agreeing fresh ones (no
	 * start-up) ... */
	warm_reset(192, 0);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.filt_q8, 192u << 8);
	CHECK_EQ(b.n_misses, 9);     /* 16 polls count as 9 misses */
	CHECK_EQ(b.unacked_mode, 0);
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(frog_batt_seed(&b), 192u << 8);
	/* ... ticks are misses until 20 in a row, then unacked mode */
	frog_batt_inject_raw(180, 0);
	f = b.filt_q8;
	for (i = 0; i < 10; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK_EQ(b.filt_q8, f); /* no fresh conversion: nothing taken */
	}
	CHECK_EQ(b.n_misses, 19);
	CHECK_EQ(b.unacked_mode, 0);
	t += 100 * MS;
	frog_batt_tick(&b, t); /* 20th miss */
	CHECK_EQ(b.unacked_mode, 1);
	CHECK_EQ(b.filt_q8, f);
	for (i = 0; i < 5; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		f = ema(f, 180);
		CHECK_EQ(b.filt_q8, f); /* then the EMA */
	}
	CHECK_EQ(b.n_unacked, 16 + 5);

	/* cold, int_st never latching: a provisional value from dout and a
	 * start-up period that follows the unacked samples (a step: 192 ->
	 * 180, shown as "?": CRITICAL is not confirmed yet) and ends 5 s
	 * after its first sample (a value at LOW or worse) */
	frog_batt_host_reset();
	frog_batt_inject_raw(192, 0);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.cold, 1);
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.filt_q8, 192u << 8);
	CHECK_EQ(b.n_misses, 9);
	CHECK_EQ(b.startup, 1);
	CHECK_EQ(b.level, FROG_BATT_OK);
	frog_batt_inject_raw(180, 0);
	for (i = 0; i < 11; i++) { /* misses 10..20 */
		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK_EQ(b.filt_q8, 192u << 8);
	}
	CHECK_EQ(b.unacked_mode, 1);
	/* the ring holds the init's 192s: the step needs 2 of the last 3 */
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.filt_q8, 192u << 8);
	for (i = 1; i < 6; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK_EQ(b.filt_q8, 180u << 8);
		CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
		CHECK_EQ(b.bars, 0);
		CHECK_EQ(b.startup, 1);
	}
	for (i = 6; i < 50; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK_EQ(b.startup, 1);
		CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
	}
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.level, FROG_BATT_CRITICAL);
	f = b.filt_q8;
	CHECK_EQ(f, 180u << 8);
	for (i = 0; i < 5; i++) {
		t += 100 * MS;
		frog_batt_inject_raw(170, 0);
		frog_batt_tick(&b, t);
		f = ema(f, 170);
		CHECK_EQ(b.filt_q8, f);
	}
	frog_batt_host_regs(regs, &acks, &en);
	CHECK_EQ(acks, 0);
	CHECK_EQ(en, 0);
	CHECK_EQ(b.n_unacked, 50 + 56); /* 50 cold polls */
	CHECK_EQ(b.n_acked, 0);

	/* an acked sample resets the miss run: misses must be consecutive */
	warm_reset(190, 1);
	frog_batt_init(&b, 0);
	for (i = 0; i < 60; i++) {
		frog_batt_inject_raw(190, i % 15 != 14 ? 0 : 1); /* 14 misses, 1 ack */
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.unacked_mode, 0);
	frog_batt_host_regs(regs, &acks, &en);
	CHECK_EQ(acks, 9 + 4);
	CHECK_EQ(en, 0);
	CHECK_EQ(regs[0] & 1u, 0);
}

/* ---- cold start (frog_batt.h "Start-up") ---- */

/* The icon the launcher draws (frog_battery_icon): red at LOW or worse. */
static int is_red(const frog_batt_t *b)
{
	return b->level >= FROG_BATT_LOW;
}

/* A cold boot (registers as the board resets them: powered down, reg1 not
 * ours) with the model's cold conversions.  Returns after init. */
static void cold_boot(frog_batt_t *b, int true_raw, int cold_raw, unsigned cold_reads)
{
	static const uint32_t reset[4] = { 0x00c80000u, 0x20001400u, 0x00000f2du, 0x00000001u };

	frog_batt_host_reset();
	frog_batt_host_set_regs(reset);
	frog_batt_inject_raw(true_raw, 1);
	if (cold_raw)
		frog_batt_host_cold(cold_raw, cold_reads, 0);
	frog_batt_init(b, 0);
}

void t_batt_coldboot(void)
{
	frog_batt_t b;
	uint64_t t0 = 7 * 1000000ull, t;
	unsigned served, en;
	int i, first_true = -1, correct_at = -1, red = 0;
	struct {
		int raw;
		frog_batt_level_t level;
		int bars;
	} low[] = {
		{ 185, FROG_BATT_OK, 1 },       /* 16%: one bar, not LOW */
		{ 184, FROG_BATT_LOW, 0 },      /* 8% */
		{ 175, FROG_BATT_CRITICAL, 0 },
		{ 170, FROG_BATT_CUTOFF, 0 },
	};

	/* 1. The device case, conversions wrong only for the first few ms
	 * (fewer than the 30 ms discard window): the init alone gets it
	 * right, the first frame shows 4 bars, no red ever. */
	cold_boot(&b, 204, 170, 8);
	CHECK_EQ(b.cold, 1);
	CHECK_EQ(frog_batt_host_cold_served(&en), 8);
	CHECK_EQ(en, 1);
	CHECK_EQ(b.filt_q8, 204u << 8);
	CHECK_EQ(b.bars, 4);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.raw_min, 170);       /* the wrong conversions are logged */
	t = t0;
	for (i = 0; i < 600; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		CHECK_EQ(b.bars, 4);
		CHECK_EQ(b.level, FROG_BATT_OK);
	}
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(frog_batt_seed(&b), 204u << 8);

	/* 2. Wrong conversions for longer than the init (40 reads: all of the
	 * init, about 25 reads, and the first ticks, about 1.5 s), as
	 * plausible and steady as a real low battery: never red, "?" (not an
	 * empty icon) while they last; 4 bars from the second true sample
	 * on.  (Low wrong values that stay steady for more than the 5 s
	 * start-up cannot be told from a low battery: 5b.) */
	cold_boot(&b, 204, 170, 40);
	CHECK_EQ(b.filt_q8, 170u << 8);  /* provisional */
	CHECK_EQ(b.level, FROG_BATT_UNKNOWN); /* not latched: "?" */
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.bars, 0);
	CHECK_EQ(b.critical_edge, 0);
	t = t0;
	for (i = 0; i < 1200; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		served = frog_batt_host_cold_served(NULL);
		if (first_true < 0 && served >= 40)
			first_true = i + 1;
		if (correct_at < 0 && b.bars == 4 && b.level == FROG_BATT_OK)
			correct_at = i;
		if (correct_at >= 0)
			CHECK(b.bars == 4 && b.level == FROG_BATT_OK); /* no flicker */
		red |= is_red(&b);
	}
	CHECK_EQ(red, 0);
	CHECK_EQ(b.critical_edge, 0);
	CHECK(first_true > 0 && first_true < 20);
	CHECK_EQ(correct_at, first_true + 1);
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.filt_q8, 204u << 8);
	fprintf(stderr, "coldboot: first true sample at tick %d, 4 bars at tick %d\n",
		first_true, correct_at);

	/* 3. Implausible conversions (raw 100) through the whole init: "?"
	 * (UNKNOWN) instead of an icon, then the true value. */
	cold_boot(&b, 200, 100, 60);
	CHECK_EQ(b.valid, 0);
	CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
	CHECK_EQ(frog_batt_seed(&b), 0);
	t = t0;
	red = 0;
	for (i = 0; i < 100; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		red |= is_red(&b);
	}
	CHECK_EQ(red, 0);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.bars, 4);

	/* 4. A really low battery at a cold boot: the level applies exactly
	 * when the start-up ends, 5 s after the first sample (2 s for 185,
	 * one bar: not LOW), and not before ("?" until then); then it stays
	 * (no flicker). */
	for (unsigned k = 0; k < sizeof(low) / sizeof(low[0]); k++) {
		int at = -1;

		cold_boot(&b, low[k].raw, 0, 0);
		CHECK_EQ(b.level, low[k].level == FROG_BATT_OK ? FROG_BATT_OK : FROG_BATT_UNKNOWN);
		CHECK_EQ(b.startup, 1);
		t = t0;
		for (i = 0; i < 300; i++) {
			t += 100 * MS;
			frog_batt_tick(&b, t);
			if (at < 0 && !b.startup)
				at = i;
			if (at < 0) {
				CHECK_EQ(b.level, low[k].level == FROG_BATT_OK ? FROG_BATT_OK
									       : FROG_BATT_UNKNOWN);
				CHECK_EQ(b.bars, low[k].bars);
				CHECK_EQ(b.critical_edge, 0);
				CHECK_EQ(frog_batt_seed(&b), 0);
			} else {
				CHECK_EQ(b.level, low[k].level);
				CHECK_EQ(b.bars, low[k].bars);
			}
		}
		/* sample 21: 2.0 s after the first; at LOW or worse sample 51 */
		CHECK_EQ(at, low[k].level == FROG_BATT_OK ? 20 : 50);
		CHECK_EQ(b.critical_edge, low[k].level >= FROG_BATT_CRITICAL);
		CHECK_EQ(frog_batt_seed(&b), (uint32_t)low[k].raw << 8);
	}

	/* 5. A low battery behind wrong conversions (cold raw 150 for 40
	 * reads, true 170): never latched from the wrong ones; the display
	 * steps to 170 at the second true sample ("?" throughout: both are
	 * at LOW or worse), CUTOFF 5 s after the first sample. */
	cold_boot(&b, 170, 150, 40);
	first_true = -1;
	correct_at = -1;
	t = t0;
	for (i = 0; i < 300; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 40)
			first_true = i + 1;
		if (correct_at < 0 && b.level == FROG_BATT_CUTOFF)
			correct_at = i;
		if (correct_at < 0)
			CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
	}
	CHECK(first_true > 0 && first_true < 20);
	/* the step at the 2nd true sample, then 10 unchanged, and 5 s */
	CHECK_EQ(correct_at, first_true + 11 > 50 ? first_true + 11 : 50);
	CHECK_EQ(b.level, FROG_BATT_CUTOFF);
	fprintf(stderr, "coldboot: low behind wrong conversions: true from tick %d, CUTOFF at tick %d\n",
		first_true, correct_at);

	/* 5'. ... the same with the wrong values ending shortly before the
	 * 5 s minimum (cold raw 150 for 68 reads): the step to 170 restarts
	 * the stable count, so the start-up ends 10 unchanged samples after
	 * it, not at 5 s on the step's few samples */
	cold_boot(&b, 170, 150, 68);
	first_true = -1;
	correct_at = -1;
	t = t0;
	for (i = 0; i < 300; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 68)
			first_true = i + 1;
		if (correct_at < 0 && !b.startup)
			correct_at = i;
		if (correct_at < 0)
			CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
	}
	CHECK(first_true > 40 && first_true < 49);
	CHECK_EQ(correct_at, first_true + 11);
	CHECK_EQ(b.level, FROG_BATT_CUTOFF);
	CHECK_EQ(b.filt_q8, 170u << 8);

	/* 5b. Wrong low conversions steady for 4 s (25 init reads + 40
	 * ticks): shorter than the 5 s a low start-up lasts: never red, "?"
	 * until they end, 4 bars from the second true sample. */
	cold_boot(&b, 204, 170, 65);
	first_true = -1;
	correct_at = -1;
	red = 0;
	t = t0;
	for (i = 0; i < 900; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 65)
			first_true = i + 1;
		if (correct_at < 0 && b.level == FROG_BATT_OK && b.bars == 4)
			correct_at = i;
		if (correct_at < 0)
			CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
		else
			CHECK(b.level == FROG_BATT_OK && b.bars == 4); /* stays */
		red |= is_red(&b);
	}
	CHECK(first_true > 30 && first_true < 50);
	CHECK_EQ(red, 0);
	CHECK_EQ(correct_at, first_true + 1);
	CHECK_EQ(b.n_jumps, 0);
	CHECK_EQ(b.filt_q8, 204u << 8);
	/* 5b'. ... for longer than the start-up (25 init reads + 70 ticks,
	 * 7 s): the start-up settles on them at 5 s (red: a steady 170 is
	 * indistinguishable from a battery at CUTOFF), but in the 30 s after
	 * it, once 10 true samples agree 8+ LSB higher, the filter takes
	 * them: 4 bars, OK, 0.9 s after the wrong values end. */
	cold_boot(&b, 204, 170, 95);
	first_true = -1;
	correct_at = -1;
	red = 0;
	t = t0;
	for (i = 0; i < 900; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 95)
			first_true = i + 1;
		if (correct_at < 0 && b.level == FROG_BATT_OK && b.bars == 4)
			correct_at = i;
		if (correct_at >= 0)
			CHECK(b.level == FROG_BATT_OK && b.bars == 4); /* stays */
		if (i < 50)
			CHECK(!is_red(&b)); /* not before 5 s */
		red |= is_red(&b);
	}
	CHECK(first_true > 50);
	CHECK_EQ(red, 1);
	CHECK_EQ(correct_at, first_true + 8); /* 9 true: trimmed spread */
	CHECK_EQ(b.n_jumps, 1);
	CHECK_EQ(b.filt_q8, 204u << 8);
	fprintf(stderr, "coldboot: wrong for 7 s: true from tick %d, corrected at tick %d\n",
		first_true, correct_at);
	/* 5c. ... and downward too: wrong high conversions (215, 4 bars) steady
	 * for 4 s in front of a battery at CRITICAL (175): CRITICAL (and its
	 * edge: the SRAM flush) 0.9 s after the wrong values end, not 20 s
	 * later through the EMA */
	cold_boot(&b, 175, 215, 65);
	first_true = -1;
	correct_at = -1;
	t = t0;
	for (i = 0; i < 900; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 65)
			first_true = i + 1;
		if (correct_at < 0 && b.level == FROG_BATT_CRITICAL)
			correct_at = i;
		if (first_true < 0)
			CHECK(b.level == FROG_BATT_OK && b.bars == 4);
		if (correct_at >= 0)
			CHECK_EQ(b.level, FROG_BATT_CRITICAL); /* stays */
	}
	CHECK(first_true > 20);
	CHECK_EQ(correct_at, first_true + 8);
	CHECK_EQ(b.n_jumps, 1);
	CHECK_EQ(b.critical_edge, 1);
	CHECK_EQ(b.filt_q8, 175u << 8);
	/* ... but not after the 30 s window, and never after a warm start
	 * (a charger plugged in later shows only after the 60 s rise hold) */
	cold_boot(&b, 186, 0, 0);
	t = t0;
	for (i = 0; i < 21; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.startup, 0);
	t += 30 * 1000 * MS;
	frog_batt_inject_raw(200, 1);
	for (i = 0; i < 50; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.n_jumps, 0);
	CHECK_EQ(b.bars, 1);       /* 25%: held */
	warm_reset(186, 1);
	frog_batt_init(&b, 0);
	frog_batt_inject_raw(200, 1);
	for (i = 0; i < 50; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.n_jumps, 0);
	CHECK_EQ(b.bars, 1);       /* 25%: held */

	/* 6. Samples that keep stepping (180 / 210 alternating, 15 LSB either
	 * side of the polls' 195): the start-up ends after 10 s anyway, on
	 * the samples since the last step. */
	cold_boot(&b, 195, 0, 0);
	t = t0;
	for (i = 0; i < 100; i++) {
		t += 100 * MS;
		frog_batt_inject_raw(i & 1 ? 210 : 180, 1);
		frog_batt_tick(&b, t);
		CHECK_EQ(b.startup, 1);
		CHECK(b.level == FROG_BATT_OK || b.level == FROG_BATT_UNKNOWN); /* 180: "?" */
	}
	t += 100 * MS;
	frog_batt_tick(&b, t);
	CHECK_EQ(b.startup, 0);
	CHECK(b.filt_q8 == 180u << 8 || b.filt_q8 == 210u << 8);
	/* 6b. Noise within a step (190 / 200: +/-5 LSB around 195) is no
	 * step: the shown value stays, the start-up ends at 2 s on the mean
	 * of the polls and the samples (195 within half an LSB) */
	cold_boot(&b, 195, 0, 0);
	t = t0;
	for (i = 0; i < 21; i++) {
		t += 100 * MS;
		frog_batt_inject_raw(i & 1 ? 200 : 190, 1);
		frog_batt_tick(&b, t);
		CHECK_EQ(b.bars, 4);  /* 195 = 79% */
		CHECK_EQ(b.startup, i < 20);
	}
	CHECK(b.filt_q8 >= (195u << 8) - 128 && b.filt_q8 <= (195u << 8) + 128);
	/* 6c. One glitch (150) in the start-up is neither shown nor counted */
	cold_boot(&b, 200, 0, 0);
	t = t0;
	for (i = 0; i < 21; i++) {
		t += 100 * MS;
		frog_batt_inject_raw(i == 5 ? 150 : 200, 1);
		frog_batt_tick(&b, t);
		CHECK_EQ(b.bars, 4);
		CHECK_EQ(b.level, FROG_BATT_OK);
	}
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.filt_q8, 200u << 8);
	CHECK_EQ(b.raw_min, 150);
	/* 6d. ... and a small one (190, 10 LSB below: no step either) is not
	 * counted in the end's mean (it would move it by a third of an LSB) */
	cold_boot(&b, 200, 0, 0);
	t = t0;
	for (i = 0; i < 21; i++) {
		t += 100 * MS;
		frog_batt_inject_raw(i == 5 ? 190 : 200, 1);
		frog_batt_tick(&b, t);
		CHECK_EQ(b.bars, 4);
	}
	CHECK_EQ(b.startup, 0);
	CHECK_EQ(b.filt_q8, 200u << 8);

	/* 7. An implausible high transient (240, above 4.6 V) for 4 s in
	 * front of a battery at CRITICAL: "?" (UNKNOWN, never a value) while
	 * it lasts, the start-up does not end on it at 2 s; then the true
	 * value: CRITICAL 1 s after the transient ends (not "full"). */
	cold_boot(&b, 175, 240, 90);
	CHECK_EQ(b.valid, 0);
	CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
	first_true = -1;
	correct_at = -1;
	t = t0;
	for (i = 0; i < 300; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (first_true < 0 && frog_batt_host_cold_served(NULL) >= 90)
			first_true = i + 1;
		if (correct_at < 0 && b.level == FROG_BATT_CRITICAL)
			correct_at = i;
		if (first_true < 0) {
			CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
			CHECK_EQ(b.valid, 0);
			CHECK_EQ(b.startup, 1);
			CHECK_EQ(frog_batt_seed(&b), 0);
		} else if (correct_at < 0) {
			CHECK(b.level == FROG_BATT_UNKNOWN || b.level == FROG_BATT_OK);
			CHECK(b.bars == 0); /* 175: 0% */
		}
	}
	CHECK(first_true > 30);
	CHECK_EQ(correct_at, first_true + 11 > 50 ? first_true + 11 : 50);
	CHECK_EQ(b.level, FROG_BATT_CRITICAL);
	CHECK_EQ(b.critical_edge, 1);
	fprintf(stderr, "coldboot: implausible 240 for 4 s: true from tick %d, CRITICAL at tick %d\n",
		first_true, correct_at);

	/* 8. Implausible conversions past the 10 s cap (raw 100, 15 s): the
	 * start-up ends without a value (UNKNOWN, no seed, never red: no
	 * CUTOFF from a value no running console reads); the first plausible
	 * samples give one. */
	cold_boot(&b, 200, 100, 210); /* 51 init reads, then 159 ticks */
	t = t0;
	red = 0;
	for (i = 0; i < 150; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		red |= is_red(&b);
		CHECK_EQ(b.level, FROG_BATT_UNKNOWN);
		CHECK_EQ(b.valid, 0);
		CHECK_EQ(frog_batt_seed(&b), 0);
		CHECK_EQ(b.startup, i < 100 ? 1 : 0); /* the cap: sample 101 */
	}
	CHECK_EQ(red, 0);
	for (i = 0; i < 20; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
	}
	CHECK_EQ(b.valid, 1);
	CHECK_EQ(b.level, FROG_BATT_OK);
	CHECK_EQ(b.bars, 4);
	CHECK_EQ(frog_batt_seed(&b), 200u << 8);
	frog_batt_host_reset();
}

/* Hand-overs: launcher (cold boot) -> player (seed) -> launcher (warm, no
 * seed), at a full and at a LOW battery: the icon never changes. */
void t_batt_handover(void)
{
	static const int raws[] = { 204, 184, 176 };
	frog_batt_t l, p;
	uint64_t t = 3 * 1000000ull;
	unsigned k;
	int i;

	for (k = 0; k < sizeof(raws) / sizeof(raws[0]); k++) {
		int lvl, bars;
		uint32_t seed;

		cold_boot(&l, raws[k], 0, 0);
		for (i = 0; i < 60; i++) {
			t += 100 * MS;
			frog_batt_tick(&l, t);
		}
		CHECK_EQ(l.startup, 0);
		lvl = l.level;
		bars = l.bars;
		seed = frog_batt_seed(&l);
		CHECK_EQ(seed, (uint32_t)raws[k] << 8);
		/* the player: seeded */
		frog_batt_init(&p, seed);
		CHECK_EQ(p.level, lvl);
		CHECK_EQ(p.bars, bars);
		for (i = 0; i < 50; i++) {
			t += 100 * MS;
			frog_batt_tick(&p, t);
			CHECK_EQ(p.level, lvl);
			CHECK_EQ(p.bars, bars);
		}
		/* back in the launcher: no seed, the ADC is warm */
		frog_batt_init(&l, 0);
		CHECK_EQ(l.cold, 0);
		CHECK_EQ(l.startup, 0);
		CHECK_EQ(l.level, lvl);
		CHECK_EQ(l.bars, bars);
		for (i = 0; i < 50; i++) {
			t += 100 * MS;
			frog_batt_tick(&l, t);
			CHECK_EQ(l.level, lvl);
			CHECK_EQ(l.bars, bars);
		}
	}
	/* a game started during the start-up gets no seed: the player samples
	 * the (now warm) ADC itself and needs no start-up of its own */
	cold_boot(&l, 196, 0, 0);
	t += 100 * MS;
	frog_batt_tick(&l, t);
	CHECK_EQ(l.startup, 1);
	CHECK_EQ(frog_batt_seed(&l), 0);
	frog_batt_init(&p, frog_batt_seed(&l));
	CHECK_EQ(p.cold, 0);
	CHECK_EQ(p.startup, 0);
	CHECK_EQ(p.filt_q8, 196u << 8);
	CHECK_EQ(p.bars, 4);
	frog_batt_host_reset();
}

/* ---- ADC noise (the device's is unmeasured; the models above are
 * noise-free) ---- */

/* the icon state: level and bars */
static int icon_of(const frog_batt_t *b)
{
	return (int)b->level * 8 + b->bars;
}

/* A boot (cold: the board's reset registers; warm: as an earlier process
 * left them) at true_raw with noise uniform[lo, hi], then ticks for secs:
 * returns the icon changes after init; *first the icon at init, *end_tick
 * the tick the start-up ended (-1: none), *red_ticks the ticks shown red. */
static uint32_t noisy_end_filt; /* the filter when the start-up ended */

static int noisy_boot(int warm, int true_raw, int lo, int hi, unsigned seed, int secs,
		      int *first, int *end_tick, int *red_ticks)
{
	static const uint32_t reset[4] = { 0x00c80000u, 0x20001400u, 0x00000f2du, 0x00000001u };
	frog_batt_t b;
	uint64_t t = 9 * 1000000ull;
	int i, prev, changes = 0;

	if (warm)
		warm_reset(true_raw, 1);
	else {
		frog_batt_host_reset();
		frog_batt_host_set_regs(reset);
		frog_batt_inject_raw(true_raw, 1);
	}
	frog_batt_host_noise(lo, hi, seed);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.cold, !warm);
	prev = *first = icon_of(&b);
	*end_tick = b.startup ? -1 : 0;
	*red_ticks = 0;
	for (i = 1; i <= secs * 10; i++) {
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (*end_tick < 0 && !b.startup) {
			*end_tick = i;
			noisy_end_filt = b.filt_q8;
		}
		if (is_red(&b))
			(*red_ticks)++;
		if (icon_of(&b) != prev)
			changes++;
		prev = icon_of(&b);
	}
	frog_batt_host_noise(0, 0, 1);
	return changes;
}

void t_batt_noise(void)
{
	unsigned seed;
	int first, end, red, ch, total = 0;

	for (seed = 1; seed <= 6; seed++) {
		/* cold boot on a bar boundary (190/191: 50%/56%, 2/3 bars) with
		 * 1 LSB of dither: at most one icon change in 70 s (none while
		 * the start-up shows the raw value), the start-up ends at 2 s */
		ch = noisy_boot(0, 190, 0, 1, seed, 70, &first, &end, &red);
		CHECK(ch <= 1);
		CHECK_EQ(red, 0);
		CHECK(end >= 20 && end <= 22);
		CHECK_EQ(first, FROG_BATT_OK * 8 + 2 + (first & 1)); /* 2 or 3 bars */
		total += ch;
		/* ... and with +/-3 LSB at 196 (83%: 4 bars, 194 = 75% is 3):
		 * the start-up still ends within 3 s, the icon hardly moves */
		ch = noisy_boot(0, 196, -3, 3, seed, 70, &first, &end, &red);
		CHECK(ch <= 2);
		/* the start-up's value is the mean since the last step (~30
		 * samples), not one median: within 0.75 LSB */
		CHECK(noisy_end_filt >= (196u << 8) - 192 && noisy_end_filt <= (196u << 8) + 192);
		CHECK_EQ(red, 0);
		CHECK(end >= 20 && end <= 40);
		/* cold boot at CUTOFF with +/-3 LSB: "?" (UNKNOWN) during the
		 * start-up, red CUTOFF from its end (5 s) on, for good */
		ch = noisy_boot(0, 170, -3, 3, seed, 30, &first, &end, &red);
		CHECK_EQ(first, FROG_BATT_UNKNOWN * 8);
		CHECK(end >= 50 && end <= 70);
		CHECK_EQ(red, 300 - end + 1);
		CHECK_EQ(ch, 1);
		/* every return from a game (warm, no seed) with +/-3 LSB: at
		 * CUTOFF red from the first frame on; at LOW (184, 8%) LOW from
		 * the first frame on; at a bar boundary no flicker */
		ch = noisy_boot(1, 170, -3, 3, seed, 10, &first, &end, &red);
		CHECK_EQ(first, FROG_BATT_CUTOFF * 8);
		CHECK_EQ(end, 0);
		CHECK_EQ(red, 100);
		CHECK_EQ(ch, 0);
		ch = noisy_boot(1, 184, -3, 3, seed, 10, &first, &end, &red);
		CHECK_EQ(end, 0);
		/* the polls' median is 183..185: CRITICAL, LOW or 1 bar (16%) */
		CHECK(first == FROG_BATT_CRITICAL * 8 || first == FROG_BATT_LOW * 8 ||
		      first == FROG_BATT_OK * 8 + 1);
		CHECK(ch <= 1);
		ch = noisy_boot(1, 190, 0, 1, seed, 10, &first, &end, &red);
		CHECK_EQ(end, 0);
		CHECK(ch <= 1);
	}
	fprintf(stderr, "noise: cold dither at a bar boundary: %d icon changes in 6 boots x 70 s\n",
		total);
	frog_batt_host_reset();
}

/* A reading that settles gradually (an RC on the sense line, a reference
 * that settles in seconds): after a cold boot
 * the conversions follow V(t) = 204 - 75 e^(-(t + 5 s) / tau), the
 * launcher starting 5 s after power-on.  The start-up must not end while
 * the samples still trend (frog_batt.h "Start-up"): with tau 6 s it ends
 * late (a 2 s end would latch about 181, CRITICAL, red at a full battery)
 * and the icon is never red.  Also frog_batt_init_boot(): cold whatever
 * the registers say. */
void t_batt_ramp(void)
{
	static const uint32_t run[4] = { 0x00cc0000u, 0x0100ff01u, 0x000000ffu, 0x00010000u };
	static const struct {
		double e0, k;   /* e^(-5 s / tau), e^(-0.1 s / tau) */
		int tau;
	} ramps[] = {
		{ 0.286504797, 0.975309912, 4 },
		{ 0.434598209, 0.983471454, 6 },
		/* tau 7 s, the launcher 8 s after power-on: the end's value is
		 * the last 10 samples' mean, not the mean since the last step
		 * (which began about 2 LSB lower: CRITICAL) */
		{ 0.318906557, 0.985815842, 7 },
		/* tau 7 s, the launcher 3 s after power-on (155 at its start,
		 * still CRITICAL, 180, after 5 s and rising 0.3 LSB a sample):
		 * the 5 s minimum alone would latch CRITICAL; the trend rule
		 * waits, and the end takes the recent samples' mean */
		{ 0.651439058, 0.985815842, 7 },
	};
	frog_batt_t b;
	uint64_t t;
	unsigned r;
	int i, red, end, raw, end_lag = 0;

	for (r = 0; r < sizeof(ramps) / sizeof(ramps[0]); r++) {
		double f = ramps[r].e0;

		raw = (int)(204.0 - 75.0 * f + 0.5);
		cold_boot(&b, raw, 0, 0);
		CHECK_EQ(b.cold, 1);
		CHECK_EQ(b.startup, 1);
		t = 7 * 1000000ull;
		red = 0;
		end = -1;
		for (i = 1; i <= 600; i++) {
			f *= ramps[r].k;
			raw = (int)(204.0 - 75.0 * f + 0.5);
			frog_batt_inject_raw(raw, 1);
			t += 100 * MS;
			frog_batt_tick(&b, t);
			if (end < 0 && !b.startup) {
				end = i;
				/* the end's value follows the recent samples,
				 * not the mean since the last step (lower) */
				end_lag = (raw << 8) - (int)b.filt_q8;
			}
			red += is_red(&b);
		}
		fprintf(stderr, "ramp tau %d s: start-up ended at tick %d (%.2f LSB below the "
			"sample), red ticks %d, final bars %d\n",
			ramps[r].tau, end, end_lag / 256.0, red, b.bars);
		CHECK_EQ(red, 0);
		CHECK(end_lag <= 3 * 256);
		CHECK(end > 0);
		if (ramps[r].tau == 6)
			CHECK(end > 25); /* not at 2 s: the samples still rose */
		CHECK_EQ(b.level, FROG_BATT_OK);
	}

	/* A settle in one small move (195 -> 200 after 1.2 s, under the 8 LSB
	 * step): the start-up ends once the last 10 samples no longer trend,
	 * on their mean (199.5..200), not on the mean since the last step
	 * (about 197). */
	cold_boot(&b, 195, 0, 0);
	t = 7 * 1000000ull;
	end = -1;
	for (i = 0; i < 60; i++) {
		frog_batt_inject_raw(i < 12 ? 195 : 200, 1);
		t += 100 * MS;
		frog_batt_tick(&b, t);
		if (end < 0 && !b.startup) {
			end = i;
			/* 199.5 or 200: one 195 may still be in the ring */
			CHECK(b.filt_q8 >= (199u << 8) && b.filt_q8 <= (200u << 8));
		}
	}
	CHECK(end >= 20 && end <= 25);

	/* The launcher's first start: cold even with the ADC registers as
	 * adc_init() leaves them (something before Linux set them up). */
	frog_batt_host_reset();
	frog_batt_host_set_regs(run);
	frog_batt_inject_raw(200, 1);
	frog_batt_init_boot(&b);
	CHECK_EQ(b.cold, 1);
	CHECK_EQ(b.cold_by_boot, 1);
	CHECK_EQ(b.startup, 1);
	CHECK_EQ(frog_batt_seed(&b), 0);
	/* the same registers, the ordinary init: warm, seeded at once */
	frog_batt_host_reset();
	frog_batt_host_set_regs(run);
	frog_batt_inject_raw(200, 1);
	frog_batt_init(&b, 0);
	CHECK_EQ(b.cold, 0);
	CHECK_EQ(b.cold_by_boot, 0);
	CHECK_EQ(b.startup, 0);
	/* a truly cold ADC through frog_batt_init_boot(): cold, not "by boot" */
	frog_batt_host_reset();
	frog_batt_inject_raw(200, 1);
	frog_batt_init_boot(&b);
	CHECK_EQ(b.cold, 1);
	CHECK_EQ(b.cold_by_boot, 0);
	frog_batt_host_reset();
}
