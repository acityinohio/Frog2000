/* SPDX-License-Identifier: MIT
 *
 * saves.h: battery saves of the player (docs/design.md §6.6).
 *
 * /save/<sys>/<key>.sav is an A/B container of kind SRAM whose payload is
 * RETRO_MEMORY_SAVE_RAM followed by RETRO_MEMORY_RTC.  Sizes are queried
 * again at every check and flush (gpSP reports 128 KiB until it has seen
 * the backup type).  At start the newest valid half is loaded; without one
 * the player imports, in order: /save/<sys>/<key>.srm, frog2k's
 * /mnt/sd/saves/<stem>.srm, for GBA frog2k's raw /mnt/sd/saves/<rom stem>.sav,
 * and last a raw (non-container) file already at the .sav path.
 * A loaded container records the ROM identity but SRAM loading does not
 * require it to match (only kind, system and core are compared; core is the
 * name that the saves of a system always carry, frog_sys.h save_core).
 *
 * Autosave (the console is switched off by its power switch, with no
 * warning, so a game's own save must reach the card soon after it is made):
 *   - the content (SAVE_RAM + RTC) is hashed every FROG_SRAM_HASH_FRAMES
 *     (15 frames, 0.25 s); a change is seen at most 0.25 s late;
 *   - "quiet": a dirty SRAM that has not changed for FROG_SRAM_QUIET_FRAMES
 *     (60 frames, 1.0 s) is flushed asynchronously.  Games write a save in
 *     a burst of a few frames, then stop, so this lands about 1.0-1.25 s
 *     after the game's last write;
 *   - "busy": a game that keeps rewriting SRAM (a play clock, a rolling
 *     buffer) is never quiet; it is flushed once it has been dirty for
 *     FROG_SRAM_BUSY_FRAMES (600 frames, 10 s);
 *   - rate limit: quiet and busy flushes are paid from a token bucket of
 *     FROG_SRAM_BUCKET (4) flushes refilled at one per FROG_SRAM_REFILL_US
 *     (10 s): bursts of up to 4 saves go out at once, the long-run ceiling
 *     is 6 flushes a minute (360 an hour);
 *   - battery edges, outside the bucket: entering LOW and entering
 *     CRITICAL flush at once (async) if dirty; entering CUTOFF flushes a
 *     dirty SRAM one last time, but only in place into an existing
 *     container (never a create or grow: no directory or FAT write at
 *     CUTOFF).  Otherwise nothing is written at CUTOFF (no quiet, busy,
 *     pause or quit flush);
 *   - synchronous on pause open and on quit (outside the bucket).
 * An automatic save never holds up the game: the first one, which creates
 * the container (two halves, 520 KiB for the Super NES), and one that
 * replaces a container of another size are written by frog_ab's child like
 * every other, and a flush that falls due while the child still writes waits
 * for a later frame, not the game for the child.  (Only entering CUTOFF
 * waits for a save under way, so that the last one can follow in place.)
 * Worst-case loss on a power cut (OK battery): the writes of the last
 * 1.25 s + the write itself (an in-place write is payload, fdatasync,
 * 512-byte header, fdatasync) for a game that saves now and then; at most
 * 11.25 s (1.25 s + a 10 s wait for a token) after 4 saves in quick
 * succession, and 10.25 s for a game that rewrites SRAM continuously.  It
 * was 2.5 s + up to 30 s (rate limit) before, and unbounded (until pause or
 * quit) for a continuous writer.
 * SD wear: at most 360 automatic flushes an hour, each one payload write
 * (8-128 KiB) and one 512-byte header write to the same file clusters
 * (in place: no directory, FAT or FSInfo sector is touched after
 * creation, frog_ab.h).  Each flush is two separately fdatasync'ed
 * writes (payload, then header); even if each cost a whole 4 MiB erase
 * block (a cheap card's worst case), that is 5.6 GiB/h of flash wear,
 * about 700 hours of continuous play with such a game to wear out the
 * cheapest 8 GB card (500 P/E cycles); a game that saves only when asked
 * costs a few flushes an hour.  (Estimates, not measured on a card.)
 * Power cut during a flush: the A/B container writes the older half only
 * (payload, fdatasync, then the header), so the newest valid half survives
 * any cut; a cut while a container is created leaves at most a stray
 * "<key>.sav.new" (the old file, if any, stays valid until the rename).
 */
#ifndef FROG_SAVES_H
#define FROG_SAVES_H

#include <stddef.h>
#include <stdint.h>
#include "frog_ab.h"

#define FROG_SRAM_HASH_FRAMES 15u
#define FROG_SRAM_QUIET_FRAMES 60u
#define FROG_SRAM_BUSY_FRAMES 600u
#define FROG_SRAM_BUCKET 4u
#define FROG_SRAM_REFILL_US 10000000u

/* frog_sram_frame edges: the battery level just entered LOW, CRITICAL or
 * CUTOFF. */
#define FROG_SRAM_EDGE_LOW 1u
#define FROG_SRAM_EDGE_CRITICAL 2u
#define FROG_SRAM_EDGE_CUTOFF 4u

/* Before frog_sram_open: the ROM as it was read, NULL when the core reads it
 * itself.  A game known to have no battery although the core reports one (the
 * work memory of a Super FX or SA-1 chip, as in Star Fox) then never writes a
 * save; one that is there is still loaded and stays as it is. */
void frog_sram_rom(int sys, const void *rom, size_t size);
/* sys: frog_sys_t; key: save key; rom_path: --rom (frog2k stem); id: the
 * container identity (kind is set to SRAM here).  Loads or imports.
 * Returns 1 when the game has battery memory, 0 when not. */
int frog_sram_open(int sys, const char *key, const char *rom_path, const frog_ab_id_t *id);
/* After frog_sram_open: every later write goes to this file instead (a live
 * benchmark job: the user's save is read and never written). */
void frog_sram_divert(const char *path);
/* Once per emulated frame.  cutoff: battery at CUTOFF (no automatic
 * writes); edges: FROG_SRAM_EDGE_* seen this frame (flush at once, async;
 * at CUTOFF in place only). */
void frog_sram_frame(uint64_t frame, uint64_t now_us, int cutoff, unsigned edges);
/* Synchronous flush if dirty (pause open, quit).  Returns 0 when nothing
 * had to be written or the write succeeded, -1 when refused (cutoff) or
 * failed (negative errno in *err). */
int frog_sram_flush_sync(int cutoff, const char *why);
/* 1 when that would have something to write (looks at the memory now). */
int frog_sram_due(void);
/* frog_ab_wait() for the in-flight async SRAM write; a failed write
 * leaves the SRAM dirty.  Call it instead of a bare frog_ab_wait() outside
 * signal handlers (frog_ab_write and frog_ab_write_async reap a previous
 * writer themselves and drop its result).  Returns frog_ab_wait()'s
 * value. */
int frog_sram_wait(void);
/* The one writer child belongs to the battery saves.  They lend it for another
 * small container (the picture of a save state, the slot used last): 0 started,
 * -EBUSY while a battery save is being written, another negative errno when it
 * cannot be done by a child; it is never written in the caller.  A battery save that falls due
 * meanwhile is written in a later frame, as after one of its own, and neither
 * ever gets the other's result. */
int frog_sram_lend(const char *path, const frog_ab_id_t *id, const void *payload, size_t len);
/* 1 while that is being written, -1 once with its result in *rc, else 0. */
int frog_sram_lent(int *rc);
/* Pictures of save states, of every slot, give way when the card is full: path
 * is the first to go, this game's of the slot in use.  Not called (benchmark
 * jobs): none is ever deleted. */
void frog_sram_spare(const char *path);
/* A write ended with rc.  1 when that was -ENOSPC and pictures were deleted, that
 * one, then others, until need bytes were freed or none was left:
 * try again. */
int frog_sram_room(int rc, uint64_t need);
/* 1 when an automatic save began or was still being written at the last
 * frog_sram_frame() call: the time since then fell into a save. */
int frog_sram_saving(void);
/* The automatic saves of this start of the game (S line of the card's log,
 * docs/design.md §6.5). */
struct frog_sram_stats {
	unsigned async;   /* written by the child ... */
	unsigned created; /* ... of them a new or larger container */
	unsigned held;    /* written in the game loop (no child could start) */
	unsigned failed;
	unsigned max_ms;  /* the longest one, seen from the game loop ... */
	char how;         /* ... 'a' in place, 'n' created, 's' held; 0: none */
	unsigned gap_ms;  /* the longest frame while one began or ran */
};
const struct frog_sram_stats *frog_sram_stats(void);
/* Bytes of battery memory right now (0 when none). */
size_t frog_sram_size(void);
int frog_sram_dirty(void);
/* The largest payload frog_ab_async_init was sized for. */
size_t frog_sram_cap_bytes(void);

#endif
