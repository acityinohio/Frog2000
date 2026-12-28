/* SPDX-License-Identifier: MIT
 *
 * frog_follow.h: Smooth without the slanted seam ("follow").
 *
 * The stream writes the panel's memory in landscape rows, the panel scans it
 * in landscape columns at its own rate.  Every panel refresh therefore shows
 * the rows above a 45 degree seam from the newest write and the rest from
 * the write before.  Nothing here moves that seam.  Instead each page is
 * composed so that both sides of the seam hold the same game frame:
 *
 *   K(x, y, n) = the first refresh that shows pixel (x, y) of write n
 *   page n at (x, y) = game frame G(K(x, y, n))
 *
 * with one game frame G(K) for each refresh K.  A page holds at most three
 * different K (two seams) and a row at most two, so it is made of pieces of
 * the last three game frames.
 *
 * The game and the stream run at the game's own rate and the panel is 1 to
 * 1.6 % slower: one game frame every one to two seconds is in no refresh.
 * G(K) then goes on by two, on both sides of the seam alike.
 *
 * Scan direction: with MADCTL 0x70 gate line g is landscape column 319 - x.
 * Measured from video of the grey-swap pattern (the
 * phase across the picture of the panel-rate component, docs/design.md 6.11).
 *
 * Pure integer arithmetic in CP0 Count ticks; no hardware, no clock.
 */
#ifndef FROG_FOLLOW_H
#define FROG_FOLLOW_H

#include <stdint.h>

#define FROG_FOLLOW_VSTART 46u  /* stream lines from the L08 fall to row 0 */
#define FROG_FOLLOW_GATE0 13    /* the counter's value at the first visible gate line */
#define FROG_FOLLOW_HIST 3      /* game frames kept as scaled 320x240 pictures */
#define FROG_FOLLOW_RECTS 121   /* most rectangles of one page: 1 + 2 per strip of 4 rows */
/* Stream frames without a good read for which the phase still holds: the line
 * time is known to about 20 ppm by then, a line and a half after 4 s. */
#define FROG_FOLLOW_HOLD 240u

struct frog_follow_cfg {
	uint32_t px_q8;         /* ticks x 256 per stream pixel (9 MHz: 13056) */
	uint32_t tw_q8;         /* ticks x 256 per stream line */
	uint32_t frame_q8;      /* ticks x 256 per stream frame */
	uint32_t tp_q8;         /* ticks x 256 per panel line, first guess */
	uint16_t lines;         /* panel lines per refresh (344) */
	uint8_t strip;          /* strip height in rows: 4, 8 or 16 */
	uint8_t rev;            /* 1: gate = 319 - x (MADCTL ML = 1, Frog2000); 0: gate = x */
	/* Half stream lines the picture really starts after (+) or before (-)
	 * the L08 fall + FROG_FOLLOW_VSTART, seen from the glass: it holds every
	 * constant nobody has checked there.  +2 moves the cut one pixel to the
	 * left (rev = 1). */
	int16_t trim;
};

struct frog_follow_stats {
	uint32_t reads, blank, rej, locks, losts;
	uint32_t pages, plain, repeats, stale, late, nokept, dropped, e_n;
	int32_t e_min_q8, e_max_q8;     /* read minus prediction, lines x 256 */
	uint64_t e_sq_q8;
	uint32_t tp_min_q8, tp_max_q8;
};

struct frog_follow {
	struct frog_follow_cfg c;
	struct frog_follow_stats st;
	/* the panel: line 0.0 of refresh ref_k began at s_q8 */
	int64_t s_q8;
	uint32_t ref_k;
	uint32_t tp_q12;
	uint32_t last32;
	int64_t last;           /* Count extended to 64 bits */
	uint8_t have, good, bad;
	uint32_t since;         /* stream frames since the last good read */
	int64_t t_good;         /* the time of that read, extended ticks */
	/* the scaled pictures that exist: frame number per slot (number % 3) */
	uint32_t kept[FROG_FOLLOW_HIST];
	uint8_t kept_ok[FROG_FOLLOW_HIST];
	/* the last committed page */
	uint32_t w_no;          /* its write number */
	uint32_t w_k0;          /* refresh of slot 0 */
	uint32_t w_g[4];        /* game frame per refresh w_k0 + i */
	uint8_t w_n, w_have;
	uint32_t w_top;         /* the newest game frame shown so far */
};

/* One page: which game frame each refresh region shows, and the copies that
 * build it.  The first rectangle is the whole page. */
struct frog_follow_page {
	uint32_t write_no, k0;
	uint32_t g[4];
	uint8_t n, plain;
	uint16_t rects;
	/* r[0] is the whole page.  When r[0].frame is the newest frame the
	 * player stretches it straight into the page; every other rectangle is
	 * a 1:1 copy from the kept scaled picture of its frame, all of which
	 * were finished (engine synced) before this frame.  The engine never
	 * reads what the same queue has written. */
	struct { int16_t x, y, w, h; uint32_t frame; } r[FROG_FOLLOW_RECTS];
};

void frog_follow_init(struct frog_follow *f, const struct frog_follow_cfg *c, uint32_t now);
/* The kept pictures are void (pause): the next page is one whole frame, the
 * phase stays. */
void frog_follow_reset(struct frog_follow *f);
/* The scaled picture of game frame `frame` exists (ok = 1: its stretch is in
 * the queue and is finished before the next page reads it) or its slot was
 * overwritten (ok = 0). */
void frog_follow_kept(struct frog_follow *f, uint32_t frame, int ok);
/* One scan-line value n sampled at Count rc. */
void frog_follow_read(struct frog_follow *f, uint32_t rc, unsigned n);
/* Once per stream frame. */
void frog_follow_tick(struct frog_follow *f, uint32_t now);
/* 1 when the panel's phase is known well enough to compose. */
int frog_follow_ok(const struct frog_follow *f);
/* Stream frames until the next read is wanted (1 while acquiring). */
unsigned frog_follow_read_every(const struct frog_follow *f);
/* 1 when a read at Count c is expected to find the panel in its blanking
 * (the counter rests at 1: nothing to learn). */
int frog_follow_blank_at(struct frog_follow *f, uint32_t c);
/* Compose the page for the write whose L08 fall is at Count edge; newest:
 * the number of the newest game frame.  whole: one whole frame, whatever the
 * phase (no time to spare).  A page that needs an older frame whose scaled
 * picture was not kept is one whole frame too.  Changes nothing in f but
 * counters. */
void frog_follow_compose(struct frog_follow *f, uint32_t edge, uint32_t write_no, uint32_t newest,
			 int whole, struct frog_follow_page *p);
/* The page was staged and goes out as write write_no (p->write_no unless
 * the commit came late). */
void frog_follow_commit(struct frog_follow *f, const struct frog_follow_page *p,
			uint32_t write_no);

/* The ways to draw a page (player.c, "Follow"):
 *   ONE    everything as one engine list (round 7),
 *   TWO    the base alone, and once the engine has finished it the pieces of
 *          older frames, the badge, and last the kept picture.  A copy then
 *          never shares a list with a stretch before it,
 *   CLEAR  as TWO, but the second list begins with the words that the chip
 *          maker's library sends between a stretch and a copy (scaling matrix
 *          off), and a copy's place is in the source's address, not in its
 *          source position. */
enum { FROG_FOLLOW_ONE = 1, FROG_FOLLOW_TWO, FROG_FOLLOW_CLEAR };

/* One engine list of a page, in this order: base, the newest picture stretched
 * into the page; the rectangles from..to-1 as copies; with keep, the badge
 * and the newest picture stretched into its kept place. */
struct frog_follow_list {
	uint8_t base, keep;
	uint16_t from, to;
};
/* List number `list` (0, 1) of page p; 0: the page has no such list. */
int frog_follow_list(const struct frog_follow_page *p, uint32_t newest, int way, unsigned list,
		     struct frog_follow_list *l);

/* The copies of a list as engine commands, word for word what hcge_blit()
 * builds for a plain RGB565 copy, for one hcge_linux_submit() call.  dst:
 * the page; src[i]: the scaled 320x240 picture of the game frames with
 * number % FROG_FOLLOW_HIST == i.  Returns the words written (at most
 * FROG_FOLLOW_NODES_MAX). */
#define FROG_FOLLOW_NODE_WORDS 9u
#define FROG_FOLLOW_NODES_MAX (FROG_FOLLOW_RECTS * FROG_FOLLOW_NODE_WORDS + 3u)
#define FROG_FOLLOW_RGB565 (6u << 12) /* the engine's RGB565 format code */
unsigned frog_follow_nodes(const struct frog_follow_page *p, const struct frog_follow_list *l, int way,
			   uint32_t dst, const uint32_t src[FROG_FOLLOW_HIST], uint32_t *out);

/* 1 when rectangle i > 0 covers pixel x, y of the page (0: the base is seen). */
int frog_follow_covered(const struct frog_follow_page *p, int x, int y);

#endif
