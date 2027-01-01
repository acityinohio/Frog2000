/* SPDX-License-Identifier: MIT
 *
 * frog_resample.h: the player's stereo-to-mono linear resampler
 * (docs/design.md 6.5 "Audio", round 4).
 *
 * (L+R)/2 fold, then linear interpolation driven by a Q16 phase
 * accumulator: one multiply per output sample, no divide (the step is
 * computed once per rate change).  With straight lines, equal rates take a
 * copy-only path that produces exactly what the interpolating path would (one
 * frame of delay, the previous input), so a rate that snaps to and from the
 * nominal rate never drops or repeats a sample.  22050 -> 44100 is exact (midpoints).
 *
 * Frequency response of linear interpolation from 32 kHz: -1 dB at 6 kHz,
 * -2.9 dB at 10 kHz; images 21-34 dB down at 16-22 kHz (beyond the
 * SF2000's speaker).
 *
 * A stream of 32 kHz can take a table of weights instead (frog_rs_set_tone):
 * each output is the sum of eight inputs around it, with the weights of the
 * nearest of 128 places between two inputs, at equal rates too.  frog_tone32
 * keeps all tones up to 10 kHz as they are.  tools/tone.py makes the tables.
 */
#ifndef FROG_RESAMPLE_H
#define FROG_RESAMPLE_H

#include <stddef.h>
#include <stdint.h>

struct frog_rs {
	uint32_t in_rate, out_rate;
	uint32_t step;   /* input frames per output frame, Q16 */
	uint32_t phase;  /* position of the next output after prev, Q16 */
	int32_t prev;    /* the last folded input frame */
	int primed;      /* prev is valid */
	/* DC blocker on the folded input (round 5; off unless set) */
	int dc;          /* on */
	int32_t dc_x1;   /* the last folded input before the blocker */
	int32_t dc_acc;  /* output, Q8 */
	/* the tone table, and the last eight folded inputs, each twice */
	const int16_t (*tone)[8];
	int16_t last[16];
	unsigned at;
};

/* 0, or -1 for a zero rate. */
int frog_rs_init(struct frog_rs *r, unsigned in_rate, unsigned out_rate);
/* New output rate; the phase and the previous frame are kept (no click). */
int frog_rs_set_out(struct frog_rs *r, unsigned out_rate);
/* Resample up to `frames` interleaved stereo S16 frames into at most `cap`
 * mono samples.  Returns the samples written; *used (if not NULL) gets the
 * input frames consumed (fewer than `frames` only when `cap` ran out). */
size_t frog_rs_stereo(struct frog_rs *r, const int16_t *stereo, size_t frames, int16_t *out,
		      size_t cap, size_t *used);
/* The most output samples `frames` input frames can produce. */
size_t frog_rs_max_out(const struct frog_rs *r, size_t frames);
/*
 * Round 5: a DC blocker on the folded input, y = x - x1 + (1 - 2^-9) y1
 * (corner 6.9 Hz at 22050, 10 Hz at 32040, 13.7 Hz at 44100), in integer
 * arithmetic with a leak towards zero, so that a constant input gives
 * exact zeros (also from the first sample: the state is seeded from it)
 * and zero input reaches exact zero.  Set before the first frame; the player
 * keeps it across pause and resume.  frog_rs_dc_step is the per-sample model.
 */
void frog_rs_set_dc(struct frog_rs *r, int on);
/* Eight weights (sum 16384) for each of 128 places; NULL: straight lines.
 * Set before the first frame, or the last inputs count as silence.  The
 * output comes three inputs later than with straight lines. */
void frog_rs_set_tone(struct frog_rs *r, const int16_t (*tone)[8]);
extern const int16_t frog_tone32[128][8];
static inline int32_t frog_rs_dc_step(struct frog_rs *r, int32_t x)
{
	int32_t acc = r->dc_acc, y;

	acc += (x - r->dc_x1) * 256;
	acc -= (acc + (acc > 0 ? 511 : 0)) >> 9;
	r->dc_x1 = x;
	r->dc_acc = acc;
	y = (acc + 128) >> 8;
	return y > 32767 ? 32767 : y < -32768 ? -32768 : y;
}

/*
 * Round 5: a peak limiter on the output, threshold FROG_LIM_T (-6 dBFS).
 * Per chunk of FROG_LIM_CHUNK samples the peak gives the gain needed
 * (T / peak); a chunk's target is the lower of its own and the next
 * chunk's (look-ahead inside the batch); the gain moves down to it
 * linearly over FROG_LIM_ATTACK samples, is held FROG_LIM_HOLD chunks,
 * then returns towards unity with a time constant of FROG_LIM_REL chunks
 * and snaps to unity within 1.5 %.  At unity the samples are not touched.
 */
#define FROG_LIM_T 16384
#define FROG_LIM_CHUNK 32
#define FROG_LIM_ATTACK 16
#define FROG_LIM_HOLD 64
#define FROG_LIM_REL_SHIFT 9 /* 512 chunks */
#define FROG_LIM_SNAP 491    /* 1.5 % of 32768 */

struct frog_lim {
	int32_t g;            /* gain, Q15 (32768 = unity) */
	unsigned hold;        /* chunks left before the release */
	int32_t gmin;         /* the lowest gain since the last read */
	int32_t peak;         /* the highest input magnitude since the last read */
	unsigned long frames; /* samples played under unity since the last read */
};
void frog_lim_init(struct frog_lim *l);
void frog_lim_run(struct frog_lim *l, int16_t *buf, size_t n);
/* The reduction in 0.1 dB steps for a Q15 gain (0 at unity). */
int frog_lim_db10(int32_t g);

/*
 * Rate control (the player's, docs/design.md 6.5): a PI controller on the queue
 * delay sets the resampler's output rate, so a core whose audio runs slow
 * or fast against the sink (a game at 96 % speed, QuickNES -0.15 %) holds
 * the queue at its target instead of under- or overrunning.  One update
 * every `interval` video frames from the delay read after that frame's
 * audio was queued (smoothed 1/4).  Two regimes:
 *   - normal: inside FROG_RC_BAND_MS of the target the error counts as 0
 *     (the rate is held); beyond it a slow PI (Kp 0.05/s, Ki 0.000625/s^2,
 *     about 40 s) acts on the error past the band's edge, within +-0.5 %
 *     of nominal, and the applied rate moves at most 0.1 % of nominal per
 *     second.  In the band within nominal/1024 of nominal the exact
 *     nominal rate is used (exact pitch at full speed);
 *   - recovery: once the delay leaves FROG_RC_LO_MS..FROG_RC_HI_MS (or
 *     the caller had to sustain, frog_ratectl_starved), the
 *     round-3 controller (Kp 0.8/s, Ki 0.15/s^2, about 2.6 s; round 5:
 *     within +-1 %, +5 % / -1 % for a slow core, slewed, see below) until
 *     the delay has been back in the band
 *     for 4 s with the trim inside +-0.1 % (hysteresis: a core at 96 % speed stays in
 *     this regime, steady, instead of cycling at its edge).
 */
#define FROG_RC_TARGET_MS 176
#define FROG_RC_SUSTAIN_MS 72 /* the player's low mark (round 5) */
#define FROG_RC_BAND_MS 15
#define FROG_RC_LO_MS 136 /* target - 40 ms (round 5) */
#define FROG_RC_HI_MS 236 /* target + 60 ms */
#define FROG_RC_SLOW_S 10  /* two starved calls within: a slow core */

struct frog_ratectl {
	int nominal;
	int target, band, lo, hi;    /* frames */
	int narrow, wide_hi, wide_lo; /* Hz */
	int slew;                    /* Hz per update */
	int trim_q8;                 /* integral, Hz * 256 */
	int avg_q4;                  /* smoothed delay, frames * 16 */
	int applied;                 /* output rate - nominal, Hz */
	int wide, catchup;
	int per_update;              /* output frames per update (nominal) */
	int good_trim_q8, good_applied, good_wide; /* last settled update */
	unsigned good_age;           /* updates since then */
	unsigned quiet;              /* updates without a repeat or leaving lo..hi */
	unsigned interval, count, skip, settle, settle_n;
	/* round 5: the recovery regime within +-1 % (refill) unless the core
	 * is slow (two starved calls within FROG_RC_SLOW_S, or 2 s at +1 %
	 * with the queue still short): then +5 % / -1 %, left as soon as the
	 * queue is more than the band over its target */
	int slow;
	int refill_lim, slow_hi;     /* Hz */
	unsigned since_starved, at_cap, slow_n, cap_n;
	int prev_avg_q4, good_slow;
};

/* fps: the core's frame rate (the slew per update follows from it). */
void frog_ratectl_init(struct frog_ratectl *c, unsigned nominal, unsigned interval, double fps);
/* keep_trim: the speed of the game has not changed (pause/resume). */
void frog_ratectl_reset(struct frog_ratectl *c, int keep_trim);
/* The driver repaired its stream: back to the controller state from before
 * the fault (if recent) and decide on a catch-up at the next excess call. */
void frog_ratectl_reseed(struct frog_ratectl *c);
/* Call before frog_ratectl_update.  Once after a reseed: the frames above
 * the target to leave out (0 when within the band); while they drain the
 * controller holds its rate.  0 at every other call. */
int frog_ratectl_excess(struct frog_ratectl *c, long delay);
/* The caller had to fill the queue with repeats (it fell below the sustain
 * mark): the core is slower than the normal regime's +-0.5 % can follow;
 * switch to the recovery regime (whatever the smoothed delay says, as the
 * refill brings it back to the target at once). */
void frog_ratectl_starved(struct frog_ratectl *c);
/* Once per video frame; returns the output rate (Hz) to use. */
unsigned frog_ratectl_update(struct frog_ratectl *c, long delay);

#endif
