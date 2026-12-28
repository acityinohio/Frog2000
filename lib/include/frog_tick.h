/* SPDX-License-Identifier: MIT
 *
 * frog_tick.h: the menus' tick (docs/design.md 5 "Menu tick").
 *
 * A soft 20 ms tick when the highlight moves, through the same driver
 * path and at the same digital level as the games, so that it tells how
 * the volume wheel is set.  Used by the launcher's lists and the player's
 * pause menu on their own struct frog_pcm; the caller opens and closes the
 * device, this file starts and stops the stream.
 *
 * The stream runs only while the highlight moves: the first tick starts it
 * (the driver opens the amplifier), it is stopped FROG_TICK_HOLD_US after
 * the last tick (the driver closes the amplifier).  Between ticks the
 * driver plays its own zeros, so nothing here has to feed it.  A tick is
 * never queued behind another one: a step that comes too early is silent.
 * When the engine does not take the data the ticks stop for good (DEAD);
 * the menu goes on without them.
 */
#ifndef FROG_TICK_H
#define FROG_TICK_H

#include "frog_snd.h"

#include <stdint.h>

enum { FROG_TICK_MOVE = 0, FROG_TICK_ENTER, FROG_TICK_BACK, FROG_TICK_KINDS };

/* The stream stops this long after the last tick: the amplifier is on, and
 * its own faint noise with it, only while someone moves about.  A step
 * after a longer rest ticks late (FROG_TICK_LEAD_MS).  Must be shorter than
 * the driver's 3 s amplifier hold, so that its gate never closes by itself. */
#define FROG_TICK_HOLD_US 2000000u
/* ticks at least this far apart: the one before has been played by then
 * (a held key steps every 67 ms: every second step ticks, 7.5 a second) */
#define FROG_TICK_GAP_US 75000u
/* from START to the first tick: zeros of ours behind the driver's 40 ms.
 * The amplifier opens about 20 ms after START and is known to be fully on
 * 100 ms later; nothing shorter has been measured on the console. */
#define FROG_TICK_LEAD_MS 80u
#define FROG_TICK_MS 20u  /* the sound */
#define FROG_TICK_PRE_MS 4u  /* zeros in front: the driver's 4 ms ramp-in */
#define FROG_TICK_POST_MS 12u /* zeros behind: the driver fades the last 8 ms */
/* after a DROP the driver needs about 13 ms to stop the engine */
#define FROG_TICK_SETTLE_US 30000u

enum { FROG_TICK_OFF = 0, FROG_TICK_READY, FROG_TICK_RUN, FROG_TICK_DEAD };

struct frog_tick {
	uint8_t state;     /* FROG_TICK_* */
	uint8_t prepared;  /* the stream is PREPAREd */
	uint8_t fails;     /* starts in a row whose data was not played */
	uint32_t starts, ticks; /* counted since the init */
	uint64_t last_us;  /* the last tick (its lead included) */
	uint64_t check_us; /* when to look whether it was played; 0: not */
	uint64_t ready_us; /* no start before this */
};

/* The stream is open and stopped.  prepared: it has just been opened;
 * else it was DROPped at `now` (the player's pause). */
void frog_tick_init(struct frog_tick *t, int prepared, uint64_t now);
/* One tick; 1 when it was written, 0 when left out. */
int frog_tick_play(struct frog_tick *t, struct frog_pcm *p, int kind, uint64_t now);
/* Once per loop: stops the stream when it is time. */
void frog_tick_run(struct frog_tick *t, struct frog_pcm *p, uint64_t now);
/* The time frog_tick_run() is next needed, 0 when it is not. */
uint64_t frog_tick_due(const struct frog_tick *t);
/* Stop at once (before a game starts, a resume, a power-off).  No more
 * ticks until the next frog_tick_init(). */
void frog_tick_stop(struct frog_tick *t, struct frog_pcm *p);

/* The sound alone (tests, the WAV for the report): frames written. */
unsigned frog_tick_synth(int16_t *out, unsigned cap, unsigned rate, int kind);

#endif
