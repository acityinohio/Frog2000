/* SPDX-License-Identifier: MIT
 *
 * frog_tick.c: the menus' tick (frog_tick.h; docs/design.md 5 "Menu tick").
 */
#include "frog_tick.h"

#include <string.h>

/* ---- the sound ---- */

/* A struck, damped tone: a fundamental where the small speaker is loud and
 * an octave that dies away faster.  Peak and time constants in Q15 and us.
 * The level: A-weighted over 125 ms about -34 dBFS, a quiet passage (four
 * SNES games: median -25 to -38, their quietest tenth -27 to -41). */
static const struct {
	uint16_t hz;   /* the fundamental */
	uint16_t peak; /* of the fundamental */
	uint16_t over; /* of the octave */
} tones[FROG_TICK_KINDS] = {
	{ 1400, 6900, 2260 }, /* move */
	{ 1870, 6100, 1600 }, /* enter: a little higher */
	{ 1050, 7700, 3060 }, /* back: a little lower */
};
#define TAU_US 5500u      /* the fundamental falls to 1/e */
#define TAU_OVER_US 2200u
#define ATTACK_US 1500u
#define RELEASE_US 5000u

/* sin(2 pi ph / 2^32) in Q15 (Bhaskara's formula, error below 0.2 %) */
static int32_t sine(uint32_t ph)
{
	uint32_t x = (ph >> 16) & 0x7fffu; /* half a turn in Q15 */
	uint32_t q = (x * (0x8000u - x)) >> 15; /* x (1 - x), at most 1/4 */
	int32_t s = (int32_t)(((uint64_t)(q * 16u) << 15) / (5u * 32768u - 4u * q));

	return ph >> 31 ? -s : s;
}

/* 0..n -> 0..32768 with flat ends */
static uint32_t smooth(uint32_t i, uint32_t n)
{
	uint32_t x = (i << 15) / n, x2 = (x * x) >> 15;

	return (uint32_t)(((uint64_t)x2 * (3u * 32768u - 2u * x)) >> 15);
}

unsigned frog_tick_synth(int16_t *out, unsigned cap, unsigned rate, int kind)
{
	unsigned n = frog_snd_ms(rate, FROG_TICK_MS), i;
	unsigned att = (unsigned)((uint64_t)rate * ATTACK_US / 1000000u);
	unsigned rel = (unsigned)((uint64_t)rate * RELEASE_US / 1000000u);
	uint32_t ka = (uint32_t)((1000000ull << 16) / ((uint64_t)rate * TAU_US));
	uint32_t kb = (uint32_t)((1000000ull << 16) / ((uint64_t)rate * TAU_OVER_US));
	uint32_t ph = 0, step, a, b;

	if (kind < 0 || kind >= FROG_TICK_KINDS)
		kind = FROG_TICK_MOVE;
	if (n > cap)
		n = cap;
	if (n <= att + rel || !att)
		return 0;
	step = (uint32_t)(((uint64_t)tones[kind].hz << 32) / rate);
	a = (uint32_t)tones[kind].peak << 14; /* the envelopes, Q14 more */
	b = (uint32_t)tones[kind].over << 14;
	for (i = 0; i < n; i++) {
		int32_t s = (int32_t)(((int64_t)sine(ph) * (a >> 14) +
				       (int64_t)sine(ph * 2u) * (b >> 14)) >> 15);

		if (i < att)
			s = (int32_t)(((int64_t)s * smooth(i, att)) >> 15);
		if (i >= n - rel)
			s = (int32_t)(((int64_t)s * smooth(n - 1u - i, rel)) >> 15);
		out[i] = (int16_t)s;
		ph += step;
		a -= (uint32_t)(((uint64_t)a * ka) >> 16);
		b -= (uint32_t)(((uint64_t)b * kb) >> 16);
	}
	return n;
}

/* ---- the stream ---- */

#define RATE_MAX 48000u
#define FRAMES(ms) (RATE_MAX * (ms) / 1000u)

void frog_tick_init(struct frog_tick *t, int prepared, uint64_t now)
{
	memset(t, 0, sizeof(*t));
	t->state = FROG_TICK_READY;
	t->prepared = prepared != 0;
	t->ready_us = prepared ? now : now + FROG_TICK_SETTLE_US;
}

static void halt(struct frog_tick *t, struct frog_pcm *p, uint64_t now)
{
	(void)frog_pcm_drop(p);
	t->state = FROG_TICK_READY;
	t->prepared = 0;
	t->check_us = 0;
	t->ready_us = now + FROG_TICK_SETTLE_US;
}

static void failed(struct frog_tick *t, struct frog_pcm *p, uint64_t now)
{
	halt(t, p, now);
	if (++t->fails >= 2)
		t->state = FROG_TICK_DEAD;
}

/* The tick and its zeros in one write, so that nothing falls between the
 * parts; the longer lead of a start goes in front of it, before START. */
static int put(struct frog_pcm *p, int kind, unsigned lead_ms)
{
	int16_t buf[FRAMES(FROG_TICK_PRE_MS + FROG_TICK_MS + FROG_TICK_POST_MS) + 1u];
	unsigned pre = frog_snd_ms(p->rate, FROG_TICK_PRE_MS);
	unsigned lead = frog_snd_ms(p->rate, lead_ms) - pre, n;

	if (p->rate > RATE_MAX)
		return -1;
	memset(buf, 0, sizeof(buf));
	while (lead) {
		n = lead < 1024u ? lead : 1024u;
		if (frog_pcm_write(p, buf, n) != (long)n)
			return -1;
		lead -= n;
	}
	n = frog_tick_synth(buf + pre, frog_snd_ms(p->rate, FROG_TICK_MS), p->rate, kind);
	n += pre + frog_snd_ms(p->rate, FROG_TICK_POST_MS);
	return frog_pcm_write(p, buf, n) == (long)n ? 0 : -1;
}

int frog_tick_play(struct frog_tick *t, struct frog_pcm *p, int kind, uint64_t now)
{
	if (p->fd < 0)
		return 0;
	if (t->state == FROG_TICK_RUN) {
		if (now < t->last_us + FROG_TICK_GAP_US ||
		    frog_pcm_delay(p) > (long)frog_snd_ms(p->rate, 10))
			return 0;
		if (put(p, kind, FROG_TICK_PRE_MS)) {
			failed(t, p, now);
			return 0;
		}
		t->last_us = now;
	} else if (t->state == FROG_TICK_READY) {
		if (now < t->ready_us)
			return 0;
		if (!t->prepared && frog_pcm_prepare(p)) {
			failed(t, p, now);
			return 0;
		}
		t->prepared = 1;
		if (put(p, kind, FROG_TICK_LEAD_MS) || frog_pcm_start(p, 0)) {
			failed(t, p, now);
			return 0;
		}
		t->state = FROG_TICK_RUN;
		t->starts++;
		t->last_us = now + FROG_TICK_LEAD_MS * 1000u;
	} else {
		return 0;
	}
	t->ticks++;
	/* played by then: the driver's 40 ms, the pieces, some room */
	t->check_us = t->last_us + 120000u;
	return 1;
}

void frog_tick_run(struct frog_tick *t, struct frog_pcm *p, uint64_t now)
{
	if (t->state != FROG_TICK_RUN)
		return;
	if (t->check_us && now >= t->check_us) {
		t->check_us = 0;
		if (frog_pcm_delay(p) > (long)frog_snd_ms(p->rate, 10)) {
			failed(t, p, now); /* the engine does not run */
			return;
		}
		t->fails = 0;
	}
	if (now >= t->last_us + FROG_TICK_HOLD_US)
		halt(t, p, now);
}

uint64_t frog_tick_due(const struct frog_tick *t)
{
	if (t->state != FROG_TICK_RUN)
		return 0;
	return t->check_us ? t->check_us : t->last_us + FROG_TICK_HOLD_US;
}

void frog_tick_stop(struct frog_tick *t, struct frog_pcm *p)
{
	if (t->state == FROG_TICK_RUN)
		(void)frog_pcm_drop(p);
	t->state = FROG_TICK_OFF;
	t->prepared = 0;
	t->check_us = 0;
}
