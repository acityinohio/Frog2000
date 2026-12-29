/* SPDX-License-Identifier: MIT
 *
 * frog_screen.h: screen modes (docs/design.md section 6.11 "Screen modes").
 *
 * The SoC streams the picture into the ST7789V's memory at 48.9 Hz while
 * the panel refreshes from that memory on its own oscillator (about
 * 59 Hz), column by column against the stream's row order.  Two modes:
 *
 *   Smooth    9 MHz.  With Follow (below) h x v gives the game's own rate;
 *             plain Smooth is 444 x v_total, just above the game's rate:
 *             every game frame written once.
 *             The mode of every game (seen on the console).
 *   Stock     the boot loader's 6.6 MHz, 444 x 304 stream (48.898 Hz): the
 *             menus, and the only fallback of a game.
 *
 * Safety (docs/design.md 6.11): Smooth exists only between frog_screen_enter()
 * and frog_screen_leave(); the marker /run/frog2000-screen-mode exists for
 * exactly that time, and frog_fb_open() calls frog_screen_restore(), which
 * returns to Stock from any state when the marker exists (and reads
 * nothing when it does not).
 *
 * There is no setting and no state on the card: nothing here reads or
 * writes the SD card except the two kill switches (read) and the session
 * line in the log (written).  The screen files of older cards are deleted
 * by the launcher (frog_snd_retire()).
 */
#ifndef FROG_SCREEN_MODES_H
#define FROG_SCREEN_MODES_H

#include <stdint.h>

enum {
	FROG_SCREEN_STOCK = 0,
	FROG_SCREEN_SMOOTH = 1,
	FROG_SCREEN_MODES = 2
};

#define FROG_SCREEN_MARKER "/run/frog2000-screen-mode"
#define FROG_SCREEN_BROKEN "/run/frog2000-screen-broken"
#define FROG_SCREEN_SAFE "/run/frog2000-safe"
#define FROG_SCREEN_OFF_FLAG "/mnt/sd/system/frog2000-screen-off"
#define FROG_SCREEN_LOG "/mnt/sd/system/frog2000-log.txt"

/* "stock", "smooth" */
const char *frog_screen_key(int mode);
/* "Stock", "Smooth" */
const char *frog_screen_name(int mode);

/* Smooth only for games of 58-62 frames a second; other games (PAL) stay
 * in Stock. */
#define FROG_SCREEN_FPS_MIN 58.0
#define FROG_SCREEN_FPS_MAX 62.0
/* v_total for core_fps in mode (Stock: 304), 0 when out of the mode's range
 * or core_fps is outside FROG_SCREEN_FPS_MIN..MAX. */
unsigned frog_screen_vtotal(int mode, double core_fps);
/* Stream frame period in ns for mode and v_total. */
uint64_t frog_screen_period_ns(int mode, unsigned v_total);

/* Why Stock is forced before anything is read from the hardware: NULL when
 * nothing forces it, else a short word ("off", "noflip", "safe" = L+R at
 * this power-on, "broken" = the stream stayed dead after a Leave in this
 * power-on, "fallback": the HZ 250 fallback image, seen as a coarse
 * CLOCK_MONOTONIC).  The player adds "bench" and "noge". */
const char *frog_screen_forced(void);

/* The blind recovery, L+R at power-on (the launcher): every game in Stock
 * until power-off (creates /run/frog2000-safe). */
void frog_screen_safe(void);

/* ---- the guard's tick-ratio arithmetic (pure; host-tested) ----
 * Expected stream period of (mode, h x v) in ticks from the Stock period in
 * ticks (both counted by the same Count: the calibration cancels). */
uint32_t frog_screen_expect_ticks(uint32_t stock_ticks, int mode, unsigned h, unsigned v);
/* (got - want) / want in ppm. */
int32_t frog_screen_ppm(uint32_t got, uint32_t want);
/* Tolerances: the new mode's period ratio (1 %), the low time as a fraction
 * of the period (5 %), the absolute Stock span in CLOCK_MONOTONIC (5 %). */
#define FROG_SCREEN_RATIO_PPM 10000
#define FROG_SCREEN_LOW_PPM 50000
#define FROG_SCREEN_ABS_PPM 50000
/* The guard's go/no-go on one period measurement (check_timing uses it on
 * the device; host-tested both ways round).  p: the measured period in
 * ticks, span_ns: the 8 frames in CLOCK_MONOTONIC, stock_ticks: the
 * guard's Ps (0: not measured yet).  Stock: against Ps (1 %) when it
 * exists, else the absolute span (5 %, "clock").  Another mode: the ratio
 * to Ps within 1 % either way ("period"; no Ps: "period").  Fills
 * *ratio_ppm and *abs_ppm (when not NULL).  NULL when the period passes. */
const char *frog_screen_period_verdict(int mode, unsigned h, unsigned v, uint32_t stock_ticks,
				       uint32_t p, uint64_t span_ns, int32_t *ratio_ppm,
				       int32_t *abs_ppm);

/* Enter Smooth for a game running at core_fps.  Runs the guard (first
 * call), the switch and its checks; on any failure returns to Stock and
 * returns <0 with frog_screen_code() set (and is not tried again in this
 * process).  Re-arm the caller's hang watchdog before calling: it takes at
 * most 1.4 s (600 ms without Follow).  The flip pages must be open (frog_flip_open) and hold the
 * picture to show. */
int frog_screen_enter(int mode, double core_fps);
/* Back to Stock (no-op in Stock).  0, or <0 when the stream stayed dead
 * (FROG_SCREEN_BROKEN then exists). */
int frog_screen_leave(void);
/* frog_fb_open()'s hook: when the marker exists, a complete Leave from any
 * state.  1 restored, 0 nothing to do, <0 failed. */
int frog_screen_restore(void);

/* ---- Follow (frog_follow.h; docs/design.md 6.11 "Follow") ----
 *
 * Smooth whose stream runs at the game's own rate, with every page composed so
 * that each panel refresh shows one whole game frame.  Asked for with
 * frog_screen_follow_want() before frog_screen_enter(); the entry then
 * surveys the panel's scan line (about 110 ms, the panel keeps its picture).
 * Any doubt there ends in plain Smooth.
 *
 * While frog_screen_follow_on() the player's pacer paces the game as ever;
 * once a frame align() before the pacer and wake() after its sleep.  While
 * frog_screen_follow_pages(), compose() before the page's engine work and
 * commit() straight after frog_flip_commit().  Without a usable phase
 * (nothing read for some seconds) a page is the whole newest frame: plain
 * Smooth, with nothing switched.  The first fault (fail()) does the same for
 * the rest of the process.  frog_screen_leave() ends it. */
struct frog_follow_page;
/* The h x v total (9 MHz) that gives a game of `fps` its own rate, within
 * FROG_SCREEN_FOLLOW_PPM; -1: none (pure; host-tested).  The game follows the
 * stream, so this is also how far its speed may be from what the core says.
 * The PC Engine's needs the most, 142: its core rounds 59.8261 to 59.82, and
 * no total is nearer. */
#define FROG_SCREEN_FOLLOW_PPM 150
int frog_screen_follow_total(double fps, unsigned *h, unsigned *v);
/* The user's two files on the card: plain Smooth; the panel's scan direction
 * taken the other way round. */
#define FROG_TEAR_OFF_FLAG FROG_SD "/system/frog2000-tear-off"
#define FROG_TEAR_FLIP_FLAG FROG_SD "/system/frog2000-tear-flip"
/* flip: the panel scans the other way round. */
void frog_screen_follow_want(int on, int flip);
/* Half stream lines (within FROG_SCREEN_TRIM_MAX) that the picture on the
 * glass is off against the reckoning, + for later (frog_follow_cfg.trim).  At
 * any time; holds for the process.  FROG_SCREEN_TRIM is built in: 0, nobody
 * has checked the constants on the glass (the tear check does, player/tearcheck.h). */
#define FROG_SCREEN_TRIM 0
#define FROG_SCREEN_TRIM_MAX 96
void frog_screen_follow_trim(int half_lines);
/* The service file on the card: one line with a trim, -48 to 48.  Without
 * it, or with anything else in it, the built-in trim.  _trim_of() is the rule
 * for its content (pure; host-tested). */
#define FROG_TEAR_TRIM_FILE FROG_SD "/system/frog2000-tear-trim"
#define FROG_TEAR_TRIM_FILE_MAX 48
int frog_screen_trim_of(const char *text, unsigned len);
int frog_screen_trim_file(void);
/* 1: every page is the whole newest frame, as in plain Smooth, but at Follow's
 * stream rate, with everything else going on (the tear check's "OFF"). */
void frog_screen_follow_plain(int on);
/* The stream is at the game's rate and its vertical syncs are known. */
int frog_screen_follow_on(void);
/* ... and pages are to be composed. */
int frog_screen_follow_pages(void);
/* No composed page again in this process (engine fault, ...): one word for
 * the log.  The first call counts. */
void frog_screen_follow_fail(const char *why);
/* 1 when a wait for the drawing engine at the end of a late frame still makes
 * the coming latch. */
int frog_screen_follow_settle_now(void);
/* At the end of a game frame, straight after the clock read now_ns and before
 * sf2000_pacer_step(): what to add to the pacer's deadline (deadline_ns: its
 * value, that is this frame's start) to keep the wake two lines into the
 * stream's vertical sync.  At most 30 us, or, after the pacer started again
 * following a lost frame, back by less than a frame; or, once, by what
 * the stream was found to have slipped. */
int64_t frog_screen_follow_align(int64_t now_ns, int64_t deadline_ns);
/* Between sf2000_pacer_step() and the sleep (not in a late frame): when to end
 * the sleep, in ns, at or before deadline_ns.  Earlier by what wakes are known
 * to be late, and on every fourth frame early enough to see L08 fall. */
int64_t frog_screen_follow_lead(int64_t now_ns, int64_t deadline_ns);
/* After the pacer's sleep, or instead of it in a late frame: reads the
 * panel's scan line when due and in the sync.  waiting: a finished page could
 * not be committed yet.  Returns 1 when that page is to be dropped (the game
 * has been a frame ahead of the panel for some seconds).  When due it polls
 * L08 for its fall, 300 us at most; when the fall is not where it should be it
 * samples L08 over the idle time and up to 1.7 ms past the deadline, asleep in
 * between, for the few frames that takes. */
int frog_screen_follow_wake(int late, int waiting);
/* The page of game frame `newest`.  1; 0 when there is no time for more than
 * one stretch (p is the whole frame then, and its scaled copy is not to be
 * made). */
int frog_screen_follow_compose(uint32_t newest, struct frog_follow_page *p);
void frog_screen_follow_commit(const struct frog_follow_page *p);
/* The scaled copy of game frame `frame` was queued (1) or not made (0). */
void frog_screen_follow_kept(uint32_t frame, int ok);
/* The scaled copies are void. */
void frog_screen_follow_reset(void);
/* So far in this session: pages staged, pages with pieces of older frames in
 * them, the stream's slips, frames spent searching its edge; why it is off
 * ("-": it is on). */
struct frog_screen_follow_now {
	unsigned pages, cut, slips, searched;
	const char *why;
	int trim;
};
void frog_screen_follow_get(struct frog_screen_follow_now *n);
/* For the session line.  Returns what snprintf returns. */
int frog_screen_follow_summary(char *buf, int n);

/* The current mode (FROG_SCREEN_STOCK when no mode was entered). */
int frog_screen_mode(void);
/* The last failure code ("-" when none): period, low, regs, latch, txn,
 * count, range, flip, clock, dead, ... */
const char *frog_screen_code(void);
/* 1 when mode failed in this process (then it is not tried again). */
int frog_screen_failed(int mode);

/* Paced-queue support, all cheap no-ops in Stock.
 * frog_screen_frame(): call once per presented frame (re-arm bookkeeping).
 * frog_screen_poll(): call at the pacer wake and after each present; when a
 * re-arm is due and L08 is low it runs one short transaction.  Returns 1
 * when the caller should place the pacer again (re-arm overdue). */
void frog_screen_frame(void);
int frog_screen_poll(void);
/* Pacer placement: wait (bounded, at most one stream period) for an L08
 * falling edge and return the CLOCK_MONOTONIC time in us 0.3 ms after it;
 * 0 on timeout. */
uint64_t frog_screen_place(void);
/* Stream period of the current mode in us (0 in Stock). */
uint32_t frog_screen_period_us(void);

struct frog_screen_stats {
	int mode;
	char code[12];
	uint32_t h_total, v_total;
	uint32_t period_us;   /* measured L08 period */
	uint32_t vs_us;       /* measured L08 low time */
	uint32_t txn_us;      /* longest short transaction */
	uint32_t late_txn;
	uint32_t rearms;
	uint32_t rearm_gap_max; /* frames */
	uint32_t placed;
	uint32_t enters;
	uint32_t switch_ms;   /* last Enter */
	uint32_t latch;       /* latches seen by the last switch check */
	uint32_t irq_masked_max_us;
	/* the guard (docs/design.md 6.11 "Guard") */
	uint32_t cnt_khz;        /* calibrated Count rate */
	uint32_t cal_wa, cal_wb; /* calibration bracket widths, ticks */
	uint32_t stock_ticks;    /* Stock period, ticks (median of 8) */
	uint32_t mode_ticks;     /* the mode's period, ticks */
	int32_t ratio_ppm;       /* mode period / Stock period against nominal */
	int32_t abs_ppm;         /* Stock span in CLOCK_MONOTONIC against nominal */
	int32_t low_ppm;         /* low time / period against 36 / v_total */
	/* guard read-backs (information only) */
	uint32_t regs[10];
};
void frog_screen_get_stats(struct frog_screen_stats *s);

/* The session log line (docs/design.md 6.11), O_APPEND to FROG_SCREEN_LOG;
 * extra: the player's commit counters ("commits=.. latched=.. ...") or NULL. */
void frog_screen_log_session(const char *req, double hz, const char *extra);

#endif
