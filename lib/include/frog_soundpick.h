/* SPDX-License-Identifier: MIT
 *
 * frog_soundpick.h: the Sound picker (docs/design.md 6.5 "Audio", round 4).
 * One implementation, two entries: the "Sound" row of the pause menu
 * (player) and the bench tool "Sound picker" (bench/soundpick.c).
 *
 * It opens on the configuration in use.  LEFT/RIGHT switch to the
 * neighbouring candidate (Standard, Stereo, Speaker B, Classic, Earlier
 * card): the stream is stopped (the driver fades it), the driver's `sound`
 * is set and the stream is opened again through frog_snd (the clip goes
 * on).  UP/DOWN change the level (1-6) live.  A keeps the candidate and the
 * level (the choice file is written at once); B leaves everything as it
 * was.  Moving onto Earlier card does not program it: its line asks first
 * ("A: hear it"), because its one extra write lasts until the console is
 * switched off; after it has played the other lines say "switch off and on
 * to judge these".  One status word from the driver's `health`: ok,
 * repaired, fell back to Classic, silent.
 *
 * The clip is made block by block at the stream's rate (no buffer over
 * 4 KiB): an 8 s loop of 5 s of synthesised music (peaks about -4 dBFS),
 * 1.5 s of a quiet pad at -40 dBFS (hiss shows here) and 1.5 s of two long
 * notes at -12 dBFS (clipping shows as buzz).
 */
#ifndef FROG_SOUNDPICK_H
#define FROG_SOUNDPICK_H

#include <stdint.h>

struct frog_pcm;

struct frog_soundpick_cfg {
	const char *where; /* "pause" or "bench" (the P log line) */
	/* pad mask (FROG_BTN_*); NULL: frog_pad_scan() */
	uint32_t (*scan)(void *ctx);
	/* show a 320x240 RGB565 frame; NULL: frog_fb_present() */
	int (*present)(void *ctx, const uint16_t *frame);
	void (*pet)(void *ctx);                   /* each frame, or NULL */
	void (*log)(void *ctx, const char *line); /* "soundpick ..." lines, or NULL */
	void *ctx;
	/* The caller's stream (opened, stopped); NULL: the picker opens its
	 * own and closes it.  Left stopped (DROP) at the rate of the
	 * configuration in force at the end. */
	struct frog_pcm *pcm;
	unsigned core_rate; /* for the Classic / Earlier card rate policy */
	uint32_t max_ms;    /* 0: no limit; else the picker ends (as B) after this */
	int no_log;         /* 1: no P line in the health log (tests) */
};

struct frog_soundpick_result {
	int cfg, level; /* in force at the end */
	int kept;       /* A was pressed: the choice file holds cfg/level */
	unsigned rate;  /* the stream's rate at the end (0: no stream) */
};

/* Runs the picker. 0, or -1 when there is no sound driver (the picker
 * then shows a message for 2 s and changes nothing). */
int frog_soundpick_run(const struct frog_soundpick_cfg *cfg, struct frog_soundpick_result *res);

/* The clip, exposed for tests: n samples at rate from clip time t (samples
 * since its start); returns the next t. */
uint32_t frog_soundpick_clip(int16_t *out, unsigned n, unsigned rate, uint32_t t);

#endif
