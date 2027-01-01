/* SPDX-License-Identifier: MIT
 *
 * sndtest.c: host unit tests of the player's audio helpers (docs/design.md
 * 6.5): the resampler, the rate control under synthetic clocks, the
 * Sound choice file, the `health` parser, the rate policy, the picker's
 * clip, the health log, the stream's stop threshold (at the boundary) and
 * the menu tick (its sound, and its stream under random input and faults).
 * Built and run by sndtest.sh (host gcc,
 * -DFROG_HOST with a fixture SD and tmp directory).  Prints one line per
 * failed check and "sndtest: N checks, M failures"; exit 1 on a failure.
 */
#define _GNU_SOURCE
#include "frog_log.h"
#include "frog_resample.h"
#include "frog_snd.h"
#include "frog_soundpick.h"
#include "frog_tick.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <sound/asound.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned long checks, failures;
static const char *cur = "-";

#define CHECK(c, ...)                                                                    \
	do {                                                                             \
		checks++;                                                                \
		if (!(c)) {                                                              \
			failures++;                                                      \
			printf("FAIL %s:%d [%s] %s: ", __FILE__, __LINE__, cur, #c);     \
			printf(__VA_ARGS__);                                             \
			printf("\n");                                                    \
		}                                                                        \
	} while (0)

/* ---- resampler ---- */

static void make_sine(int16_t *st, size_t n, double hz, double rate, double amp, double ph)
{
	size_t i;

	for (i = 0; i < n; i++) {
		int16_t v = (int16_t)lrint(amp * sin(2 * M_PI * hz * (double)i / rate + ph));

		st[2 * i] = v;
		st[2 * i + 1] = v;
	}
}

static size_t rs_all(unsigned in, unsigned out, const int16_t *st, size_t n, int16_t *o,
		     size_t cap, unsigned chunk)
{
	struct frog_rs r;
	size_t pos = 0, got = 0;

	frog_rs_init(&r, in, out);
	while (pos < n) {
		size_t k = n - pos, used = 0, c;

		if (chunk && k > chunk)
			k = chunk;
		c = frog_rs_stereo(&r, st + 2 * pos, k, o + got, cap - got, &used);
		got += c;
		pos += used;
		if (!used)
			break;
	}
	return got;
}

static void t_resample(void)
{
	static int16_t st[2 * 48000], a[80000], b[80000];
	size_t na, nb, i;
	struct frog_rs r;
	unsigned zc;

	cur = "resample";
	/* equal rates: output = input delayed by one frame, any chunking */
	make_sine(st, 4000, 1000, 44100, 20000, 0.3);
	na = rs_all(44100, 44100, st, 4000, a, 80000, 0);
	CHECK(na == 3999, "equal rates: %zu outputs from 4000", na);
	for (i = 0; i + 1 < na; i++)
		if (a[i] != st[2 * i])
			break;
	CHECK(i + 1 >= na, "equal rates: output %zu differs", i);
	nb = rs_all(44100, 44100, st, 4000, b, 80000, 37);
	CHECK(nb == na && !memcmp(a, b, na * 2), "equal rates: chunking changes the output");
	/* 22050 -> 44100: inputs and exact midpoints */
	for (i = 0; i < 1000; i++)
		st[2 * i] = st[2 * i + 1] = (int16_t)((i * 37) % 2000 - 1000);
	na = rs_all(22050, 44100, st, 1000, a, 80000, 0);
	CHECK(na == 1998, "22050->44100: %zu outputs", na);
	for (i = 0; i + 1 < na / 2; i++) {
		int x0 = st[2 * i], x1 = st[2 * i + 2];

		if (a[2 * i] != x0 || a[2 * i + 1] != x0 + ((x1 - x0) * 32768 >> 16))
			break;
	}
	CHECK(i + 1 >= na / 2, "22050->44100: output %zu is not the input/midpoint", 2 * i);
	/* the fold to mono is (L + R) / 2 on both paths (equal and other rates) */
	for (i = 0; i < 1000; i++) {
		st[2 * i] = (int16_t)(i & 1 ? 3000 : -1000);
		st[2 * i + 1] = (int16_t)(i & 1 ? -1000 : 3000);
	}
	na = rs_all(44100, 44100, st, 1000, a, 80000, 0);
	for (i = 0; i < na && a[i] == 1000; i++)
		;
	CHECK(na == 999 && i == na, "mono fold, equal rates: output %zu is %d", i, i < na ? a[i] : 0);
	na = rs_all(32000, 44100, st, 1000, a, 80000, 0);
	for (i = 0; i < na && a[i] == 1000; i++)
		;
	CHECK(na > 1000 && i == na, "mono fold, 32000->44100: output %zu is %d", i, i < na ? a[i] : 0);
	/* 32000 -> 44100: count, pitch, level; chunking and capacity invariance */
	make_sine(st, 32000, 1000, 32000, 16000, 0);
	na = rs_all(32000, 44100, st, 32000, a, 80000, 0);
	CHECK(na >= 44097 && na <= 44101, "32000->44100: %zu outputs for 1 s", na);
	for (i = 1, zc = 0; i < na; i++)
		zc += (a[i - 1] < 0) != (a[i] < 0);
	CHECK(zc >= 1998 && zc <= 2001, "32000->44100: %u zero crossings for 1000 Hz", zc);
	{
		int pk = 0;

		for (i = 0; i < na; i++)
			pk = abs(a[i]) > pk ? abs(a[i]) : pk;
		CHECK(pk >= 15900 && pk <= 16001, "32000->44100: peak %d", pk);
	}
	nb = rs_all(32000, 44100, st, 32000, b, 80000, 333);
	CHECK(nb == na && !memcmp(a, b, na * 2), "32000->44100: chunking changes the output");
	/* a small output capacity: nothing lost or repeated */
	{
		size_t pos = 0, got = 0;

		frog_rs_init(&r, 32000, 44100);
		while (pos < 32000) {
			size_t used = 0, c = frog_rs_stereo(&r, st + 2 * pos, 32000 - pos, b + got,
							    got + 7 <= 80000 ? 7 : 80000 - got, &used);

			got += c;
			pos += used;
		}
		CHECK(got == na && !memcmp(a, b, na * 2), "capacity 7: %zu vs %zu outputs", got, na);
	}
	/* max_out bounds what one call makes */
	frog_rs_init(&r, 11025, 48000);
	CHECK(frog_rs_max_out(&r, 1024) >= 4459, "max_out %zu", frog_rs_max_out(&r, 1024));
	/* a rate change is continuous (no step bigger than the signal's) */
	make_sine(st, 8000, 200, 32000, 20000, 0);
	frog_rs_init(&r, 32000, 44100);
	na = frog_rs_stereo(&r, st, 4000, a, 80000, NULL);
	frog_rs_set_out(&r, 44100 + 2205);
	nb = frog_rs_stereo(&r, st + 8000, 4000, a + na, 80000 - na, NULL);
	{
		int mx = 0;

		for (i = 1; i < na + nb; i++) {
			int d = abs(a[i] - a[i - 1]);

			mx = d > mx ? d : mx;
		}
		CHECK(mx < 700, "rate change: largest step %d", mx);
	}
}

/* ---- the same with a tone table ---- */

/* the loudness of a tone that went through, against what went in */
static double through(double hz, const int16_t (*tone)[8], double *rest)
{
	static int16_t st[2 * 32000], o[60000];
	struct frog_rs r;
	double re = 0, im = 0, all = 0, amp;
	size_t n;

	make_sine(st, 32000, hz, 32000, 12000, 0.7);
	frog_rs_init(&r, 32000, 44100);
	frog_rs_set_tone(&r, tone);
	n = frog_rs_stereo(&r, st, 32000, o, 60000, NULL);
	for (size_t i = 1000; i < 1000 + 40000 && i < n; i++) {
		double w = 0.5 - 0.5 * cos(2 * M_PI * (double)(i - 1000) / 40000), a = 2 * M_PI * hz / 32000 * (double)i * r.step / 65536;

		re += w * o[i] * cos(a);
		im += w * o[i] * sin(a);
		all += w * o[i] * o[i];
	}
	amp = sqrt(re * re + im * im) / 10000;
	/* what is left without the tone itself */
	*rest = 10 * log10((all / 20000 - amp * amp / 2 > 0 ? all / 20000 - amp * amp / 2 : 0) / (amp * amp / 2) + 1e-9);
	return 20 * log10(amp / 12000);
}

static size_t tone_all(const int16_t *st, size_t n, int16_t *o, size_t cap, size_t chunk, size_t room, int dc)
{
	struct frog_rs r;
	size_t pos = 0, got = 0;

	frog_rs_init(&r, 32000, 44100);
	frog_rs_set_dc(&r, dc);
	frog_rs_set_tone(&r, frog_tone32);
	while (pos < n) {
		size_t k = n - pos < chunk ? n - pos : chunk, used = 0;

		size_t c = frog_rs_stereo(&r, st + 2 * pos, k, o + got, cap - got < room ? cap - got : room, &used);

		CHECK(c <= room, "%zu outputs in a room of %zu", c, room);
		got += c;
		pos += used;
		if (!used)
			break;
	}
	return got;
}

static void t_tone(void)
{
	static int16_t st[2 * 32000], a[60000], b[60000];
	static const int hz[] = { 100, 1000, 2000, 4000, 6000, 8000, 10000 };
	struct frog_rs r;
	size_t na, nb, i;
	int mx;

	cur = "tone";
	for (i = 0; i < 128; i++) {
		int sum = 0;

		for (int k = 0; k < 8; k++)
			sum += frog_tone32[i][k];
		CHECK(sum == 16384, "place %zu: the weights add up to %d", i, sum);
		for (int k = 0; k < 8; k++) /* the same from the other side */
			CHECK(abs(frog_tone32[i][k] - frog_tone32[127 - i][7 - k]) <= 2, "place %zu, weight %d", i, k);
	}
	for (i = 0; i < sizeof(hz) / sizeof(hz[0]); i++) {
		double rest, line_rest, db = through(hz[i], frog_tone32, &rest), line = through(hz[i], NULL, &line_rest);

		CHECK(db > -0.25 && db < 0.25, "%d Hz comes out with %.2f dB", hz[i], db);
		CHECK(rest < (hz[i] <= 8000 ? -45 : -38), "%d Hz: %.1f dB of something else", hz[i], rest);
		CHECK(hz[i] != 10000 || line < -2.5, "straight lines: %.2f dB", line);
	}
	/* any chunking, and any room for the output, gives the same; the count is right */
	make_sine(st, 32000, 1234, 32000, 30000, 0.2);
	for (i = 0; i < 32000; i++) /* left and right are not the same */
		st[2 * i + 1] = (int16_t)(st[2 * i + 1] / 3 + (int)(i * 7919 % 2001) - 1000);
	na = tone_all(st, 32000, a, 60000, 32000, 60000, 1);
	CHECK(na >= 44097 && na <= 44101, "%zu outputs for 1 s", na);
	nb = tone_all(st, 32000, b, 60000, 333, 60000, 1);
	CHECK(nb == na && !memcmp(a, b, na * 2), "chunking changes the output");
	nb = tone_all(st, 32000, b, 60000, 32000, 7, 1);
	CHECK(nb == na && !memcmp(a, b, na * 2), "a small room changes the output");
	/* rounded to the nearest: no constant part of its own */
	make_sine(st, 32000, 1000, 32000, 9000, 0.4);
	na = tone_all(st, 32000, a, 60000, 32000, 60000, 0);
	{
		double sum = 0;

		for (i = 1000; i < 1000 + 39690; i++) /* 900 whole waves */
			sum += a[i];
		CHECK(fabs(sum / 39690) < 0.2, "the mean of a tone is %.2f", sum / 39690);
	}
	/* a constant input: exact zeros with the blocker, itself without; never past the ends */
	for (i = 0; i < 4000; i++)
		st[2 * i] = 32767, st[2 * i + 1] = 32767;
	na = tone_all(st, 4000, a, 60000, 4000, 60000, 1);
	for (i = 0; i < na && !a[i]; i++)
		;
	CHECK(i == na, "a constant input: output %zu is %d", i, a[i]);
	/* as the player does at a pause: the blocker's wave goes on, and after Load State it does not */
	for (int load = 0; load < 2; load++) {
		struct frog_rs keep;

		frog_rs_init(&r, 32000, 44100);
		frog_rs_set_dc(&r, 1);
		frog_rs_set_tone(&r, frog_tone32);
		for (i = 0; i < 100; i++)
			b[2 * i] = b[2 * i + 1] = i < 50 ? 0 : 12000;
		(void)frog_rs_stereo(&r, b, 100, a, 60000, NULL);
		keep = r;
		frog_rs_init(&r, 32000, 44100);
		r.dc = keep.dc;
		r.dc_acc = load ? 0 : keep.dc_acc;
		frog_rs_set_tone(&r, frog_tone32);
		na = frog_rs_stereo(&r, st, 4000, a, 60000, NULL);
		for (i = 8, mx = 0; i < na; i++)
			mx = abs(a[i]) > mx ? abs(a[i]) : mx;
		CHECK(load ? !mx : mx > 10000 && mx < 12000, "after a pause%s: up to %d", load ? " and a load" : "", mx);
	}
	na = tone_all(st, 4000, a, 60000, 4000, 60000, 0);
	for (i = 12; i < na && a[i] == 32767; i++)
		;
	CHECK(i == na, "a constant input without the blocker: output %zu is %d", i, a[i]);
	for (i = 0; i < 4000; i++)
		st[2 * i] = st[2 * i + 1] = (i / 5 & 1) ? 32767 : -32768;
	na = tone_all(st, 4000, a, 60000, 4000, 60000, 0);
	for (i = 1, mx = 0; i < na; i++) /* a value that turned over would jump back at once */
		mx += i > 1 && abs(a[i] - a[i - 1]) > 60000 ? 1 : 0;
	CHECK(mx == 0, "loud edges: %d jumps", mx);
	/* a change of the rate makes no step, and it can be switched off again */
	make_sine(st, 8000, 200, 32000, 20000, 0);
	frog_rs_init(&r, 32000, 44100);
	frog_rs_set_tone(&r, frog_tone32);
	na = frog_rs_stereo(&r, st, 4000, a, 60000, NULL);
	frog_rs_set_out(&r, 44100 + 2205);
	na += frog_rs_stereo(&r, st + 8000, 4000, a + na, 60000 - na, NULL);
	for (i = 1, mx = 0; i < na; i++)
		mx = abs(a[i] - a[i - 1]) > mx ? abs(a[i] - a[i - 1]) : mx;
	CHECK(mx < 700, "rate change: largest step %d", mx);
	frog_rs_init(&r, 32000, 44100);
	na = frog_rs_stereo(&r, st, 4000, a, 60000, NULL);
	nb = rs_all(32000, 44100, st, 4000, b, 60000, 0);
	CHECK(na == nb && !memcmp(a, b, na * 2), "without a table: straight lines, as before");
}

/* ---- rate control under synthetic clocks ---- */

struct sim {
	double speed;       /* game speed (1.0 full) */
	double core_ppm;    /* the core's audio rate error */
	double jitter;      /* frame time jitter (fraction) */
	double stall_at, stall_s; /* no audio produced (game stalls) */
	double hold_at, hold_s;   /* the sink does not drain (driver repair) */
	double notice_s;          /* the player sees the repair this late */
	double jump_at;           /* the pointer jumps ahead: the queue falls to 20 ms */
	double deficit_at;        /* the queue loses 100 ms once (a gap) */
	double secs;
	/* results */
	double min_delay_ms, max_delay_ms, end_delay_ms, max_dev, end_dev, max_step_per_s;
	double empty_ms;
	unsigned sign_changes;
	unsigned sustains, late_sustains; /* the player's repeat blocks (after 60 s) */
	/* from the reseed on */
	double post_max_dev, post_min_delay_ms, dropped_ms, back_s;
	unsigned post_sustains, catchups;
};

static void simulate(struct sim *s, unsigned sink)
{
	struct frog_ratectl c;
	double fps = 60.0988, t = 0, queued, frac = 0;
	double core = 32000 * (1 + s->core_ppm * 1e-6);
	unsigned rate = sink, n = 0;
	int last_sign = 0;
	double last_t = 0, last_rate = sink;
	int reseeded = 0;
	double skip = 0, reseed_t = 0;

	frog_ratectl_init(&c, sink, 8, fps);
	s->post_min_delay_ms = 1e9;
	s->back_s = -1;
	queued = sink * 0.176; /* primed */
	s->min_delay_ms = 1e9;
	s->max_delay_ms = 0;
	s->max_dev = 0;
	s->max_step_per_s = 0;
	s->sign_changes = 0;
	s->empty_ms = 0;
	srand(1);
	while (t < s->secs) {
		double dt = 1.0 / (fps * s->speed);
		double prod = core / fps * (double)rate / 32000.0, drain;
		double d_ms;

		if (s->jitter)
			dt *= 1 + s->jitter * ((double)rand() / RAND_MAX * 2 - 1);
		if (t >= s->stall_at && t < s->stall_at + s->stall_s)
			prod = 0;
		drain = sink * dt;
		if (t >= s->hold_at && t < s->hold_at + s->hold_s)
			drain = 0;
		if (s->deficit_at > 0 && t >= s->deficit_at) {
			queued -= sink * 0.1;
			s->deficit_at = 0;
		}
		if (s->jump_at > 0 && t >= s->jump_at) {
			queued = sink * 0.02;
			s->jump_at = 0;
		}
		frac += prod;
		queued += floor(frac);
		frac -= floor(frac);
		/* the delay is read after this frame's audio was queued */
		if (skip > 0) {
			/* the player leaves game audio out (audio_batch) */
			double k = skip < floor(prod) ? skip : floor(prod);

			queued -= k;
			skip -= k;
			s->dropped_ms += k / sink * 1000;
		}
		if (t >= s->hold_at + s->hold_s + s->notice_s && s->hold_s && !reseeded) {
			frog_ratectl_reseed(&c);
			reseeded = 1;
			reseed_t = t;
		}
		{
			/* audio_refill_sustain: the catch-up decision, then the
			 * rate update */
			int ex = frog_ratectl_excess(&c, (long)queued);

			if (ex > 0) {
				skip = ex;
				s->catchups++;
			}
		}
		rate = frog_ratectl_update(&c, (long)queued);
		/* the player (audio_refill_sustain): below the sustain mark it
		 * tops up to the target with a repeat block and switches the
		 * rate control to its recovery regime */
		if (queued < sink * FROG_RC_SUSTAIN_MS / 1000.0) {
			frog_ratectl_starved(&c);
			queued = sink * FROG_RC_TARGET_MS / 1000.0;
			s->sustains++;
			if (t > 60)
				s->late_sustains++;
			if (reseeded)
				s->post_sustains++;
		}
		if (t - last_t >= 1.0) {
			/* once a second: a move of more than 0.05 % is a
			 * direction; a reversal of direction is counted */
			double step = ((double)rate - last_rate) / sink;
			int sign = step > 0.0005 ? 1 : step < -0.0005 ? -1 : 0;

			if (t > 10 && fabs(step) / (t - last_t) > s->max_step_per_s)
				s->max_step_per_s = fabs(step) / (t - last_t);
			if (sign) {
				if (t > 20 && last_sign && sign != last_sign)
					s->sign_changes++;
				last_sign = sign;
			}
			last_rate = rate;
			last_t = t;
		}
		queued -= drain;
		if (queued < 0) {
			s->empty_ms += -queued / sink * 1000;
			queued = 0; /* the driver tops up with zeros */
		}
		d_ms = queued / sink * 1000;
		if (t > 5) {
			s->min_delay_ms = d_ms < s->min_delay_ms ? d_ms : s->min_delay_ms;
			s->max_delay_ms = d_ms > s->max_delay_ms ? d_ms : s->max_delay_ms;
		}
		{
			double dev = fabs((double)rate / sink - 1);

			if (t > 5)
				s->max_dev = dev > s->max_dev ? dev : s->max_dev;
			s->end_dev = (double)rate / sink - 1;
		}
		s->end_delay_ms = d_ms;
		if (reseeded) {
			double dev = fabs((double)rate / sink - 1);

			s->post_max_dev = dev > s->post_max_dev ? dev : s->post_max_dev;
			s->post_min_delay_ms = d_ms < s->post_min_delay_ms ? d_ms : s->post_min_delay_ms;
			if (s->back_s < 0 && fabs(d_ms - 176) < 20)
				s->back_s = t - reseed_t;
		}
		if (getenv("SIMTRACE") && n % 60 == 0)
			printf("t=%.0f delay=%.0f rate=%u trim=%d wide=%d avg=%d\n", t, d_ms, rate,
			       c.trim_q8 / 256, c.wide, c.avg_q4 / 16);
		t += dt;
		n++;
	}
}

static void t_ratectl(void)
{
	struct sim s;

	cur = "ratectl-full";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 120;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.end_dev == 0, "full speed ends at %+.4f%%", s.end_dev * 100);
	CHECK(s.empty_ms == 0, "full speed: %.0f ms empty", s.empty_ms);
	CHECK(s.sustains == 0, "full speed: %u repeat blocks", s.sustains);
	CHECK(fabs(s.end_delay_ms - 176) < 20, "full speed: delay %.0f ms", s.end_delay_ms);

	cur = "ratectl-core-0.15%";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.core_ppm = -1500;
	s.secs = 300;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.empty_ms == 0, "%.0f ms empty", s.empty_ms);
	CHECK(s.max_dev < 0.006, "rate deviation up to %.3f%%", s.max_dev * 100);
	CHECK(s.min_delay_ms > 100 && s.max_delay_ms < 260, "delay %.0f..%.0f ms", s.min_delay_ms,
	      s.max_delay_ms);
	CHECK(s.sign_changes <= 6, "%u direction changes after 20 s (limit cycle)", s.sign_changes);
	CHECK(s.max_step_per_s < 0.0012, "rate moves %.3f%%/s", s.max_step_per_s * 100);

	cur = "ratectl-slow96";
	memset(&s, 0, sizeof(s));
	s.speed = 0.96;
	s.secs = 240;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.end_dev > 0.038 && s.end_dev < 0.046, "slow core: stretch %+.2f%%", s.end_dev * 100);
	CHECK(s.end_delay_ms > 60, "slow core: delay %.0f ms at the end", s.end_delay_ms);
	CHECK(s.sign_changes <= 6, "%u direction changes", s.sign_changes);
	/* the stretch takes over from the repeat blocks within a minute */
	CHECK(s.late_sustains == 0, "slow core: %u repeat blocks after 60 s (of %u)",
	      s.late_sustains, s.sustains);

	cur = "ratectl-stall2s";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 90;
	s.stall_at = 30;
	s.stall_s = 2;
	s.hold_at = 1e9;
	simulate(&s, 44100);
	/* the fast regime brings it back within seconds; what its trim kept
	 * is unwound by the slow one (about 40 s) */
	CHECK(fabs(s.end_delay_ms - 176) < 35, "after a 2 s stall: delay %.0f ms", s.end_delay_ms);
	CHECK(s.max_delay_ms < 300, "after a 2 s stall: overshoot to %.0f ms", s.max_delay_ms);
	CHECK(fabs(s.end_dev) < 0.002, "after a 2 s stall: rate %+.3f%%", s.end_dev * 100);
	CHECK(s.sign_changes <= 2, "after a 2 s stall: %u direction changes", s.sign_changes);

	cur = "ratectl-jitter2%";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.jitter = 0.02;
	s.secs = 120;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.max_dev <= 0.003, "jitter: rate within %.3f%%", s.max_dev * 100);
	CHECK(s.empty_ms == 0, "jitter: %.0f ms empty", s.empty_ms);

	cur = "ratectl-repair150ms";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 90;
	s.hold_at = 30;
	s.hold_s = 0.15;
	s.stall_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.max_dev <= 0.006, "repair: rate within %.3f%%", s.max_dev * 100);
	CHECK(fabs(s.end_delay_ms - 176) < 20, "repair: delay %.0f ms at the end", s.end_delay_ms);
	CHECK(s.end_dev == 0, "repair: rate %+.3f%% at the end", s.end_dev * 100);

	/* A pointer stall of 230 ms that the player notices 0.9 s later (the
	 * health poll is once a second); meanwhile the queue rose above
	 * 300 ms and the recovery regime started.  From the reseed on: one
	 * catch-up, the pitch within the normal +-0.5 % (no -3.1 % dip), no
	 * undershoot into a repeat block, back near the target within 1 s. */
	cur = "ratectl-repair-late";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 60;
	s.hold_at = 30;
	s.hold_s = 0.23;
	s.notice_s = 0.9;
	s.stall_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.catchups == 1, "repair: %u catch-ups", s.catchups);
	CHECK(s.dropped_ms > 100 && s.dropped_ms < 260, "repair: %.0f ms left out", s.dropped_ms);
	CHECK(s.post_max_dev <= 0.005, "repair: rate within %.3f%% after the reseed",
	      s.post_max_dev * 100);
	CHECK(s.post_min_delay_ms > 120, "repair: delay down to %.0f ms after the reseed",
	      s.post_min_delay_ms);
	CHECK(s.post_sustains == 0, "repair: %u repeat blocks after the reseed", s.post_sustains);
	CHECK(s.back_s >= 0 && s.back_s < 1.0, "repair: back near the target %.2f s after",
	      s.back_s);
	CHECK(s.end_dev == 0, "repair: rate %+.3f%% at the end", s.end_dev * 100);

	/* The same on a core at 97 % (the recovery regime holding a steady
	 * stretch of about +3 %): the reseed goes back to that stretch, not
	 * to nominal (which would drain the queue into a repeat block). */
	cur = "ratectl-repair-slow97";
	memset(&s, 0, sizeof(s));
	s.speed = 0.97;
	s.secs = 120;
	s.hold_at = 90;
	s.hold_s = 0.23;
	s.notice_s = 0.9;
	s.stall_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.catchups == 1, "slow repair: %u catch-ups", s.catchups);
	CHECK(s.post_sustains == 0, "slow repair: %u repeat blocks after the reseed",
	      s.post_sustains);
	CHECK(s.post_min_delay_ms > 120, "slow repair: delay down to %.0f ms after the reseed",
	      s.post_min_delay_ms);
	CHECK(s.end_dev > 0.025 && s.end_dev < 0.04, "slow repair: stretch %+.2f%% at the end",
	      s.end_dev * 100);

	/* The QEMU frozen-at-ms sequence: the pointer jumps ahead (the queue
	 * really falls to 20 ms: a repeat block, the recovery regime), then
	 * stands still for 200 ms, and the repair is seen 0.6 s later.  The
	 * reseed must go back to the state from before the jump (the last
	 * settled update), not to the recovery regime the repeat block
	 * started. */
	cur = "ratectl-repair-jump";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 60;
	s.jump_at = 30;
	s.hold_at = 30.3;
	s.hold_s = 0.2;
	s.notice_s = 0.6;
	s.stall_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.post_max_dev <= 0.005, "jump+repair: rate within %.3f%% after the reseed",
	      s.post_max_dev * 100);
	CHECK(s.post_sustains == 0, "jump+repair: %u repeat blocks after the reseed",
	      s.post_sustains);

	/* a 100 ms deficit at full speed (above the low mark) is
	 * made up within +-1 % (the refill regime), not at -3.1/+5 % */
	cur = "ratectl-deficit";
	memset(&s, 0, sizeof(s));
	s.speed = 1;
	s.secs = 60;
	s.deficit_at = 30;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.max_dev <= 0.0101, "deficit: rate within %.3f%%", s.max_dev * 100);
	CHECK(s.sustains == 0, "deficit: %u low events", s.sustains);
	CHECK(fabs(s.end_delay_ms - 176) < 20, "deficit: delay %.0f ms at the end",
	      s.end_delay_ms);

	/* a core at 99.5 % stays within 1 % of pitch */
	cur = "ratectl-slow99.5";
	memset(&s, 0, sizeof(s));
	s.speed = 0.995;
	s.secs = 120;
	s.stall_at = s.hold_at = 1e9;
	simulate(&s, 44100);
	CHECK(s.max_dev <= 0.0101, "99.5 %% core: rate within %.3f%%", s.max_dev * 100);
	CHECK(s.late_sustains == 0, "99.5 %% core: %u low events after 60 s", s.late_sustains);

	/* the catch-up is one decision per reseed */
	cur = "ratectl-excess-once";
	{
		struct frog_ratectl c;
		int a, b, k;

		frog_ratectl_init(&c, 44100, 8, 60.0988);
		CHECK(frog_ratectl_excess(&c, 20000) == 0, "excess without a reseed");
		frog_ratectl_reseed(&c);
		a = frog_ratectl_excess(&c, 15000);
		b = frog_ratectl_excess(&c, 15000);
		CHECK(a == 15000 - c.target && b == 0, "excess %d then %d", a, b);
		/* held: the rate does not move while the excess drains */
		for (k = 0; k < 8 * 3; k++)
			CHECK(frog_ratectl_update(&c, 15000) == 44100, "held rate");
		frog_ratectl_reseed(&c);
		CHECK(frog_ratectl_excess(&c, c.target + c.band) == 0 &&
		      frog_ratectl_excess(&c, 20000) == 0, "in the band: no catch-up");
	}
}

/* ---- choice file ---- */

#define CHOICE FROG_SD "/system/frogos-sound-choice"

static void put(const char *path, const char *s)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (fd >= 0) {
		if (write(fd, s, strlen(s)) < 0)
			perror(path);
		close(fd);
	}
}

static void t_choice(void)
{
	static const char *const bad[] = {
		"sound=standard level=3 rev=1",       "sound=standard level=3 rev=1\r\n",
		"sound=standard  level=3 rev=1\n",    "sound=standard level=0 rev=1\n",
		"sound=standard level=7 rev=1\n",     "sound=standard level=3 rev=2\n",
		"sound=loud level=3 rev=1\n",         "sound=d level=3 rev=1\n",
		"sound=standard level=3 rev=1\nx\n",  "sound=standard level=3 rev=1 x\n",
		" sound=standard level=3 rev=1\n",    "sound=Standard level=3 rev=1\n",
		"sound=standard level=03 rev=1\n",    "",
	};
	struct frog_snd_choice c;
	int cfg, lv, i;

	cur = "choice";
	CHECK(frog_snd_choice_parse("sound=classic level=5 rev=1\n", 28, &cfg, &lv) == 0 &&
		      cfg == FROG_SND_CLASSIC && lv == 5, "a valid line");
	for (i = 0; i < (int)(sizeof(bad) / sizeof(bad[0])); i++)
		CHECK(frog_snd_choice_parse(bad[i], strlen(bad[i]), &cfg, &lv) != 0, "accepted \"%s\"",
		      bad[i]);
	mkdir(FROG_SD, 0755);
	mkdir(FROG_SD "/system", 0755);
	unlink(CHOICE);
	unlink(CHOICE ".tmp");
	CHECK(frog_snd_choice_read(&c) < 0 && c.cfg == FROG_SND_STANDARD && c.level == 3 &&
		      !strcmp(c.src, "none"), "missing: %d/%d %s", c.cfg, c.level, c.src);
	put(CHOICE, "");
	CHECK(frog_snd_choice_read(&c) < 0 && !strcmp(c.src, "none"), "empty: %s", c.src);
	put(CHOICE, "sound=earlier level=9 rev=1\n");
	CHECK(frog_snd_choice_read(&c) < 0 && c.cfg == 0 && c.level == 3 && !strcmp(c.src, "bad"),
	      "bad: %d/%d %s", c.cfg, c.level, c.src);
	put(CHOICE ".tmp", "sound=speakerb level=2 rev=1\n");
	CHECK(frog_snd_choice_read(&c) == 0 && c.cfg == FROG_SND_SPEAKERB && c.level == 2 &&
		      !strcmp(c.src, "tmp"), "tmp: %d/%d %s", c.cfg, c.level, c.src);
	CHECK(frog_snd_choice_read(&c) == 0 && !strcmp(c.src, "ok") && access(CHOICE ".tmp", F_OK),
	      "the .tmp was renamed into place: %s", c.src);
	CHECK(frog_snd_choice_write(FROG_SND_EARLIER, 6) == 0, "write");
	CHECK(frog_snd_choice_read(&c) == 0 && c.cfg == FROG_SND_EARLIER && c.level == 6 &&
		      !strcmp(c.src, "ok") && access(CHOICE ".tmp", F_OK), "round trip %d/%d", c.cfg,
	      c.level);
	CHECK(frog_snd_choice_write(5, 3) < 0 && frog_snd_choice_write(0, 0) < 0, "range");
	unlink(CHOICE);
}

/* ---- health, policy ---- */

static void t_health(void)
{
	char dir[256], path[384];
	struct frog_snd_health h;
	char v[16];
	int fd;

	cur = "health";
	snprintf(dir, sizeof(dir), "%s/sys/module/snd_sf2000/parameters", FROG_TMP_DIR);
	{
		char cmd[512];

		snprintf(cmd, sizeof(cmd), "mkdir -p %s", dir);
		if (system(cmd))
			return;
	}
	snprintf(path, sizeof(path), "%s/health", dir);
	put(path, "cfg=standard rung=1 floor=0 state=running level=3 rate=44100 starts=2 stops=1"
		  " reinit=1 rungup=1 passive=0 null_ms=0 hw_und=0 resync=0 jump=0 pub_bad=0 torn=0"
		  " esc=0 stuck=0 order=0 rate_bad=0 odd=0 tu_ms=0 tu_max=0 late_max=0 drift=0:0:0"
		  " dac0_dirty=1 guard=1 ppm=-12 last=h5@60 irq=9 sreinit=1 newkey=7\n");
	snprintf(path, sizeof(path), "%s/sys", FROG_TMP_DIR);
	setenv("FROG_HOST_SND_SYS", path, 1);
	fd = frog_snd_health_open();
	CHECK(fd >= 0, "open %d", fd);
	CHECK(frog_snd_health_read(fd, &h) == 0 && h.valid, "read");
	CHECK(!strcmp(h.cfg, "standard") && !strcmp(h.state, "running") && h.rung == 1 &&
		      h.rate == 44100 && h.reinit == 1 && h.rungup == 1 && h.dac0_dirty == 1 &&
		      h.sreinit == 1, "fields: %s", h.line);
	CHECK(frog_snd_kvl(h.line, "ppm", 0) == -12 && frog_snd_kvl(h.line, "newkey", 0) == 7 &&
		      frog_snd_kvl(h.line, "rung", 9) == 1 && frog_snd_kvl(h.line, "nope", 9) == 9,
	      "kv lookups");
	CHECK(frog_snd_kv(h.line, "last", v, sizeof(v)) == 0 && !strcmp(v, "h5@60"), "last=%s", v);
	close(fd);
	snprintf(path, sizeof(path), "%s/sound", dir);
	put(path, "");
	snprintf(path, sizeof(path), "%s/level", dir);
	put(path, "");
	CHECK(frog_snd_select(FROG_SND_CLASSIC, 4) == 0, "select");
	CHECK(frog_snd_param_read("sound", v, sizeof(v)) > 0 && !strcmp(v, "classic"), "sound=%s", v);
	CHECK(frog_snd_param_read("level", v, sizeof(v)) == 1 && !strcmp(v, "4"), "level=%s", v);
	unsetenv("FROG_HOST_SND_SYS");
	CHECK(frog_snd_health_open() < 0, "no driver without FROG_HOST_SND_SYS");

	cur = "policy";
	CHECK(frog_snd_rate(FROG_SND_STANDARD, 0, 32000) == 44100, "standard");
	CHECK(frog_snd_rate(FROG_SND_SPEAKERB, 1, 48000) == 44100, "speaker b");
	CHECK(frog_snd_rate(FROG_SND_STEREO, 2, 22050) == 22050, "floor classic");
	CHECK(frog_snd_rate(FROG_SND_CLASSIC, 0, 32040) == 32000, "classic odd rate");
	CHECK(frog_snd_rate(FROG_SND_EARLIER, 0, 44100) == 44100, "earlier native");
	CHECK(frog_snd_from_key("speakerb") == 2 && frog_snd_from_key("x") < 0, "keys");
}

/* ---- clip ---- */

static void t_clip(void)
{
	static int16_t a[8 * 44100], b[8 * 44100];
	unsigned rate = 44100, i, pos;
	int pk_music = 0, pk_pad = 0, pk_notes = 0;
	double rms_pad = 0;

	cur = "clip";
	(void)frog_soundpick_clip(a, 8 * rate, rate, 0);
	for (pos = 0; pos < 8 * rate; pos += 256)
		(void)frog_soundpick_clip(b + pos, 8 * rate - pos < 256 ? 8 * rate - pos : 256, rate, pos);
	CHECK(!memcmp(a, b, sizeof(a)), "the clip depends on its position only");
	for (i = 0; i < 5 * rate; i++)
		pk_music = abs(a[i]) > pk_music ? abs(a[i]) : pk_music;
	for (; i < 5 * rate + 3 * rate / 2; i++) {
		pk_pad = abs(a[i]) > pk_pad ? abs(a[i]) : pk_pad;
		rms_pad += (double)a[i] * a[i];
	}
	rms_pad = sqrt(rms_pad / (3 * rate / 2));
	for (; i < 8 * rate; i++)
		pk_notes = abs(a[i]) > pk_notes ? abs(a[i]) : pk_notes;
	CHECK(pk_music > 18000 && pk_music < 21500, "music peak %d (-4 dBFS is 20650)", pk_music);
	CHECK(rms_pad > 300 && rms_pad < 360, "pad rms %.0f (-40 dBFS is 328)", rms_pad);
	CHECK(pk_notes > 8000 && pk_notes < 8300, "notes peak %d (-12 dBFS is 8230)", pk_notes);
	(void)frog_soundpick_clip(b, 100, rate, 8 * rate);
	CHECK(!memcmp(a, b, 200), "the clip loops after 8 s");
}

/* ---- log ---- */

static void t_log(void)
{
	char big[1000], buf[2048];
	int fd, n;

	cur = "log";
	unlink(FROG_SD "/system/frog2000-log.txt");
	unlink(FROG_TMP_DIR "/frog2000-log-boot");
	CHECK(frog_log_boot_first() == 1 && frog_log_boot_first() == 0, "boot marker once");
	CHECK(frog_log_append("G v=1 a") == 0 && frog_log_append("S v=1 b\n") == 0, "append");
	memset(big, 'x', sizeof(big));
	big[sizeof(big) - 1] = 0;
	CHECK(frog_log_append(big) == 0, "append long");
	fd = open(FROG_SD "/system/frog2000-log.txt", O_RDONLY | O_CLOEXEC);
	n = fd >= 0 ? (int)read(fd, buf, sizeof(buf) - 1) : -1;
	if (fd >= 0)
		close(fd);
	buf[n > 0 ? n : 0] = 0;
	CHECK(n == 8 + 8 + FROG_LOG_LINE_MAX, "log size %d", n);
	CHECK(!strncmp(buf, "G v=1 a\nS v=1 b\nxxx", 19) && buf[n - 1] == '\n', "content");
	/* rotation */
	{
		int i, bad = 0;

		for (i = 0; i < 600; i++) /* over many cluster ends, frog_log_write() */
			bad += frog_log_append(big) != 0;
		CHECK(!bad, "%d of 600 lines failed", bad);
		frog_log_rotate();
		CHECK(access(FROG_SD "/system/frog2000-log.old.txt", F_OK) == 0 &&
			      access(FROG_SD "/system/frog2000-log.txt", F_OK) != 0,
		      "rotated over 256 KiB");
	}
}

/* ---- the stream's software parameters ----
 * The player never wants the engine stopped for being late: the stop and
 * start thresholds go to the boundary the kernel reported, the last
 * SW_PARAMS the stream gets.  A fake ioctl layer records them. */
static struct snd_pcm_sw_params pcm_sw_last;
static unsigned pcm_sw_calls, pcm_prep_calls;
static unsigned long pcm_boundary = 0x40000000ul;

static int fake_open(const char *path, int flags)
{
	(void)path;
	(void)flags;
	return 42;
}
static int fake_close(int fd)
{
	(void)fd;
	return 0;
}
static int fake_ioctl(int fd, unsigned long req, void *arg)
{
	const unsigned long R_SW = SNDRV_PCM_IOCTL_SW_PARAMS, R_PREP = SNDRV_PCM_IOCTL_PREPARE;

	(void)fd;
	if (req == R_SW) {
		struct snd_pcm_sw_params *sw = arg;

		sw->boundary = pcm_boundary;
		pcm_sw_last = *sw;
		pcm_sw_calls++;
	} else if (req == R_PREP) {
		pcm_prep_calls++;
	}
	return 0;
}
static ssize_t fake_write(int fd, const void *d, size_t n)
{
	(void)fd;
	(void)d;
	return (ssize_t)n;
}

static void t_pcm(void)
{
	static const struct frog_snd_io fake = { fake_open, fake_close, fake_ioctl, fake_write };
	struct frog_pcm p;
	unsigned long b;
	static const unsigned long bounds[] = { 0x40000000ul, 0x7fffc000ul, 16384ul * 3 };
	unsigned i;

	cur = "pcm";
	frog_snd_set_io(&fake);
	for (i = 0; i < sizeof(bounds) / sizeof(bounds[0]); i++) {
		b = pcm_boundary = bounds[i];
		pcm_sw_calls = pcm_prep_calls = 0;
		memset(&pcm_sw_last, 0, sizeof(pcm_sw_last));
		CHECK(frog_pcm_open(&p, 44100) == 0, "open at boundary %lu", b);
		CHECK(p.boundary == b, "boundary %lu kept (%lu)", b, p.boundary);
		CHECK(pcm_sw_calls >= 1 && pcm_sw_last.stop_threshold == b,
		      "stop_threshold %lu == boundary %lu (last of %u SW_PARAMS)",
		      (unsigned long)pcm_sw_last.stop_threshold, b, pcm_sw_calls);
		CHECK(pcm_sw_last.start_threshold == b, "start_threshold %lu == boundary %lu",
		      (unsigned long)pcm_sw_last.start_threshold, b);
		CHECK(pcm_prep_calls == 1, "PREPAREd once after the parameters (%u)", pcm_prep_calls);
		frog_pcm_close(&p);
	}
	frog_snd_set_io(NULL);
}

/* ---- DC blocker and limiter ---- */

static void t_dc(void)
{
	static int16_t st[44100 * 2 * 2], o[44100 * 3];
	static const unsigned rates[2] = {32040, 44100};
	struct frog_rs r;
	size_t n, i, k;
	int ok;

	for (k = 0; k < 2; k++) {
		cur = "dc-constant";
		for (i = 0; i < 44100 * 2; i++)
			st[i] = 10000;
		frog_rs_init(&r, rates[k], 44100);
		frog_rs_set_dc(&r, 1);
		n = frog_rs_stereo(&r, st, 44100, o, sizeof(o) / 2, NULL);
		ok = 1;
		for (i = 0; i < n; i++)
			ok &= o[i] == 0;
		CHECK(ok && n > 40000, "DC in at %u Hz: not exact zeros out (n=%zu)", rates[k], n);
	}
	/* programme, then zeros: exact zero again */
	cur = "dc-tail";
	make_sine(st, 44100, 440, 44100, 8000, 0);
	memset(st + 44100 * 2, 0, 44100 * 2 * sizeof(int16_t));
	frog_rs_init(&r, 44100, 44100);
	frog_rs_set_dc(&r, 1);
	n = frog_rs_stereo(&r, st, 88200, o, sizeof(o) / 2, NULL);
	for (i = n; i > 0 && o[i - 1] == 0; i--)
		;
	CHECK(n > 88000 && i < 44100 + 6000, "zeros reached %zu samples after the programme",
	      i - 44100);
	/* 200 Hz passes within 0.1 dB */
	cur = "dc-200hz";
	{
		double a = 0, b = 0;

		make_sine(st, 44100, 200, 44100, 8000, 0);
		frog_rs_init(&r, 44100, 44100);
		frog_rs_set_dc(&r, 1);
		n = frog_rs_stereo(&r, st, 44100, o, sizeof(o) / 2, NULL);
		for (i = 22050; i < n; i++) {
			a += (double)o[i] * o[i];
			b += (double)st[i * 2 - 2] * st[i * 2 - 2];
		}
		CHECK(fabs(10 * log10(a / b)) < 0.1, "200 Hz: %.3f dB", 10 * log10(a / b));
	}
	/* +-1 LSB: no limit cycle; then zero in, zero out */
	cur = "dc-lsb";
	for (i = 0; i < 44100; i++)
		st[i * 2] = st[i * 2 + 1] = i < 22050 ? (i & 1 ? 1 : -1) : 0;
	frog_rs_init(&r, 44100, 44100);
	frog_rs_set_dc(&r, 1);
	n = frog_rs_stereo(&r, st, 44100, o, sizeof(o) / 2, NULL);
	ok = 1;
	for (i = 0; i < n; i++)
		ok &= o[i] >= -2 && o[i] <= 2 && (i < 22050 + 1024 || o[i] == 0);
	CHECK(ok, "+-1 LSB: a limit cycle or no exact zero");
	/* full-scale steps: clamped, never wrapped */
	cur = "dc-fullscale";
	for (i = 0; i < 44100; i++)
		st[i * 2] = st[i * 2 + 1] = (i / 2205) & 1 ? 32767 : -32768;
	frog_rs_init(&r, 44100, 44100);
	frog_rs_set_dc(&r, 1);
	n = frog_rs_stereo(&r, st, 44100, o, sizeof(o) / 2, NULL);
	{
		double y = 0, x1 = st[0], worst = 0;

		for (i = 1; i < 44100 && i < n; i++) {
			double x = st[i * 2], e;

			y = (x - x1 + y) * (1 - 1.0 / 512); /* the leak after the input */
			x1 = x;
			if (y > 32767 || y < -32768)
				e = fabs((y > 0 ? 32767.0 : -32768.0) - o[i]);
			else
				e = fabs(y - o[i]);
			worst = e > worst ? e : worst;
		}
		CHECK(worst <= 3, "full-scale steps: %.0f LSB off the model", worst);
	}
	/* a full output buffer leaves the frame whole: in pieces = at once */
	cur = "dc-pieces";
	{
		static int16_t o2[44100];
		struct frog_rs r2;
		size_t m = 0, used, pos = 0;

		make_sine(st, 8000, 300, 32040, 12000, 0);
		frog_rs_init(&r, 32040, 44100);
		frog_rs_set_dc(&r, 1);
		n = frog_rs_stereo(&r, st, 8000, o, sizeof(o) / 2, NULL);
		frog_rs_init(&r2, 32040, 44100);
		frog_rs_set_dc(&r2, 1);
		while (pos < 8000) {
			m += frog_rs_stereo(&r2, st + pos * 2, 8000 - pos, o2 + m, 37 < sizeof(o2) / 2 - m ?
					    37 : sizeof(o2) / 2 - m, &used);
			pos += used;
		}
		CHECK(m == n && !memcmp(o, o2, n * 2), "pieces differ (%zu vs %zu)", m, n);
	}
}

static void t_lim(void)
{
	static int16_t x[44100 * 4], y[44100 * 4];
	struct frog_lim l;
	size_t i, off, over;
	double pk;

	cur = "lim-below";
	srand(7);
	for (i = 0; i < 44100; i++)
		x[i] = (int16_t)(rand() % 32769 - 16384);
	memcpy(y, x, 44100 * 2);
	frog_lim_init(&l);
	for (off = 0; off < 44100; off += 735)
		frog_lim_run(&l, y + off, 735);
	CHECK(!memcmp(x, y, 44100 * 2) && l.frames == 0, "touched below the threshold");

	/* silence, a 1 kHz tone at -0.8 dBFS for 1 s, then -12 dBFS */
	cur = "lim-tone";
	for (i = 0; i < 44100 * 4; i++) {
		double a = i < 44100 ? 0 : i < 88200 ? 30000 : 8000;

		x[i] = (int16_t)lrint(a * sin(2 * M_PI * 1000 * i / 44100.0));
	}
	memcpy(y, x, sizeof(x));
	frog_lim_init(&l);
	{
		double t_rel = -1, g_hold = 0;
		size_t hold_end = 0;
		int32_t g_loud = -1, g_33ms = -1;

		for (off = 0; off < 44100 * 4; off += 735) {
			frog_lim_run(&l, y + off, 735);
			if (off + 735 == 88200)
				g_loud = l.g;	/* the last frame of the loud part */
			if (off + 735 == 88200 + 1470)
				g_33ms = l.g;	/* two frames (33 ms) into the quiet part */
			if (off >= 88200 && !hold_end && l.hold == 0) {
				hold_end = off;
				g_hold = l.g;
			}
			if (hold_end && t_rel < 0 &&
			    32768 - l.g <= (32768 - g_hold) / M_E)
				t_rel = (off - hold_end) / 44100.0;
		}
		over = 0;
		for (i = 44100; i < 88200; i++)
			over += abs(y[i]) > FROG_LIM_T * 1.012;
		CHECK(over <= 16, "%zu samples over the threshold", over);
		pk = 0;
		for (i = 88200 - 22050; i < 88200; i++)
			pk = abs(y[i]) > pk ? abs(y[i]) : pk;
		CHECK(fabs(20 * log10(pk / FROG_LIM_T)) < 0.1, "steady peak %.2f dB from T",
		      20 * log10(pk / FROG_LIM_T));
		CHECK(t_rel >= 0.35 && t_rel <= 0.45, "release time constant %.3f s", t_rel);
		CHECK(g_loud > 0 && g_loud < 32768 && g_33ms == g_loud,
		      "hold: the gain moved within 33 ms of the loud part's end (%d -> %d)",
		      (int)g_loud, (int)g_33ms);
		CHECK(!memcmp(x + 44100 * 3 + 22050, y + 44100 * 3 + 22050, 22050 * 2),
		      "not bit-exact after the snap");
		CHECK(frog_lim_db10(l.gmin) >= 50 && frog_lim_db10(l.gmin) <= 56,
		      "max reduction %d/10 dB", frog_lim_db10(l.gmin));
	}
}

/*
 * "sndtest lim N": the player's limiter as a filter, for the model gates
 * (test/qemu/s18_sndmodel.py G-M3): mono s16le on stdin, limited the way
 * the player does it (one frog_lim_run per frame of N samples), on stdout.
 */
static int lim_pipe(size_t n)
{
	static int16_t buf[4096];
	struct frog_lim l;
	size_t k;

	if (n < 1 || n > 4096)
		return 2;
	frog_lim_init(&l);
	while ((k = fread(buf, 2, n, stdin)) > 0) {
		frog_lim_run(&l, buf, k);
		if (fwrite(buf, 2, k, stdout) != k)
			return 1;
	}
	return 0;
}

/* ---- menu tick ---- */

static struct {
	int run, prepared, fault; /* fault: 1 never plays, 2 write fails, 3 START fails */
	uint64_t now, end, drop_at, start_at;
	unsigned long queued, bad, prepares, starts, writes;
	const char *why;
} td;

static void td_bad(const char *why)
{
	if (!td.bad++)
		td.why = why;
}

static int td_open(const char *p, int f)
{
	(void)p;
	(void)f;
	td.prepared = 0;
	return 77;
}

static int td_close(int fd)
{
	(void)fd;
	return 0;
}

static int td_ioctl(int fd, unsigned long r, void *a)
{
	(void)fd;
	if (r == SNDRV_PCM_IOCTL_PREPARE) {
		if (td.run)
			td_bad("PREPARE while running");
		if (td.drop_at && td.now < td.drop_at + 20000u)
			td_bad("PREPARE while the engine stops");
		td.prepared = 1;
		td.queued = 0;
		td.prepares++;
	} else if (r == SNDRV_PCM_IOCTL_START) {
		if (td.run || !td.prepared || !td.queued)
			td_bad("START without PREPARE or data");
		if (td.fault == 3) {
			errno = EIO;
			return -1;
		}
		td.run = 1;
		td.prepared = 0;
		td.start_at = td.now;
		td.end = td.now + 40000u + td.queued * 1000000u / 44100u;
		td.starts++;
	} else if (r == SNDRV_PCM_IOCTL_DROP) {
		if (td.run)
			td.drop_at = td.now;
		td.run = td.prepared = 0;
		td.queued = 0;
	} else if (r == SNDRV_PCM_IOCTL_DELAY) {
		*(snd_pcm_sframes_t *)a = td.fault == 1 ? 6000 :
			td.end > td.now ? (snd_pcm_sframes_t)((td.end - td.now) * 44100u / 1000000u) : -50;
	}
	return 0;
}

static ssize_t td_write(int fd, const void *d, size_t n)
{
	const int16_t *s = d;

	(void)fd;
	if (td.fault == 2) {
		errno = EPIPE;
		return -1;
	}
	if (!td.run && !td.prepared)
		td_bad("write to a stopped stream");
	if (td.run && td.end > td.now + 10000u)
		td_bad("a tick queued behind another");
	if (s[n / 2 - 1] || s[n / 2 - 400] || s[0])
		td_bad("no zeros around the tick");
	if (td.run)
		td.end = td.now + 40000u + n / 2 * 1000000u / 44100u;
	else
		td.queued += n / 2;
	td.writes++;
	return (ssize_t)n;
}

static void t_tick(void)
{
	static const struct frog_snd_io io = { td_open, td_close, td_ioctl, td_write };
	static const unsigned rates[] = { 32000, 44100, 48000 };
	int16_t b[1000];
	struct frog_pcm p;
	struct frog_tick t;
	unsigned i, k, n;
	int f;

	cur = "tick";
	for (i = 0; i < 3; i++)
		for (k = 0; k < FROG_TICK_KINDS; k++) {
			long sum = 0, peak = 0, step = 0;
			unsigned j;

			n = frog_tick_synth(b, 1000, rates[i], (int)k);
			CHECK(n == rates[i] / 50u, "%u frames at %u", n, rates[i]);
			for (j = 0; j < n; j++) {
				sum += b[j];
				if (labs(b[j]) > peak)
					peak = labs(b[j]);
				if (j && labs(b[j] - b[j - 1]) > step)
					step = labs(b[j] - b[j - 1]);
			}
			CHECK(peak > 4000 && peak < 8192, "peak %ld", peak);
			CHECK(labs(sum / (long)n) <= 8, "mean %ld", sum / (long)n);
			CHECK(step < 2600, "step %ld", step);
			CHECK(!b[0] && labs(b[1]) < 8 && !b[n - 1] && labs(b[n - 2]) < 8 && labs(b[n - 20]) < 64,
			      "ends %d %d .. %d %d", b[0], b[1], b[n - 2], b[n - 1]);
		}
	CHECK(frog_tick_synth(b, 100, 44100, 0) == 0, "too small a buffer");

	frog_snd_set_io(&io);
	for (f = 0; f < 4; f++) {
		uint64_t last = 0, due;
		unsigned got = 0, r = 12345u + (unsigned)f;

		memset(&td, 0, sizeof(td));
		td.now = 1000000u;
		CHECK(frog_pcm_open(&p, 44100) == 0, "open");
		frog_tick_init(&t, 1, td.now);
		td.fault = f;
		for (i = 0; i < 200000u; i++) {
			r = r * 1103515245u + 12345u;
			td.now += 1000u + (r >> 16) % 30000u;
			frog_tick_run(&t, &p, td.now);
			due = frog_tick_due(&t);
			CHECK(!due || due > td.now, "due in the past");
			if ((r >> 8) % 97u < (i / 5000u % 4u) * 20u) {
				int was = t.state;

				if (frog_tick_play(&t, &p, (int)(r % 3u), td.now)) {
					got++;
					CHECK(td.now - last >= FROG_TICK_GAP_US, "too close");
					last = td.now;
				} else if (f == 0 && was == FROG_TICK_READY) {
					CHECK(td.now < td.drop_at + FROG_TICK_SETTLE_US, "a tick left out");
				}
			}
			if (f == 0 && (r >> 4) % 5000u == 0) { /* a pause ends, another begins */
				frog_tick_stop(&t, &p);
				CHECK(!td.run && !frog_tick_play(&t, &p, 0, td.now), "stopped");
				frog_tick_init(&t, 0, td.now);
				last = 0;
			}
			CHECK(!td.run || td.now < last + 80000u + FROG_TICK_HOLD_US + 31000u, "left running");
			if (failures > 20)
				break;
		}
		CHECK(!td.bad, "%lu protocol errors, first: %s", td.bad, td.why);
		if (f == 0)
			CHECK(got > 5000 && td.starts > 20, "%u ticks, %lu starts", got, td.starts);
		else
			CHECK(t.state == FROG_TICK_DEAD && !td.run && td.starts <= 2 && got <= 2,
			      "fault %d: gives up (%d, %lu starts)", f, t.state, td.starts);
		frog_tick_stop(&t, &p);
		frog_pcm_close(&p);
		CHECK(!frog_tick_play(&t, &p, 0, td.now + 1000000u), "closed");
	}
	frog_snd_set_io(NULL);
}

int main(int argc, char **argv)
{
	if (argc == 3 && !strcmp(argv[1], "lim"))
		return lim_pipe((size_t)atoi(argv[2]));
	t_pcm();
	t_resample();
	t_tone();
	t_ratectl();
	t_dc();
	t_lim();
	t_choice();
	t_health();
	t_clip();
	t_log();
	t_tick();
	printf("sndtest: %lu checks, %lu failures\n", checks, failures);
	return failures ? 1 : 0;
}
