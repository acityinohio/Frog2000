/* SPDX-License-Identifier: MIT
 *
 * render_log.h: why a game was slow, one line in the card's log.
 *
 * A core may count what its renderer did (snes9x2005, patch 0030; no core that
 * is on the card does): the
 * player tells it the length of every frame, and asks for the sums where
 * it writes the session's line anyway, at a pause and at the end.  Nothing is
 * written while a game runs.  The other cores have neither function: no line.
 *
 *   R v=1 ev=quit up=1200 rom=1234abcd n=3400 fr=2200 slow=1700 fl=6.5/38
 *     old=plain:12.0,mos:0.5 slow_by=flush:200,none:1500 worst=32000@980/200/flush
 *
 *   n, fr    frames, frames drawn
 *   slow     frames longer than a frame of the game
 *   fl       pieces a picture is drawn in, mean/most
 *   old      percent of the lines drawn by the old renderer, by reason: plain
 *            (no colour math), win (windows), m3, m4 (modes 3, 4), hi (modes
 *            5, 6, interlace, pseudo hi-res), mos (mosaic), m7x (mode 7 extras)
 *   slow_by  the slow frames by reason: flush (more than 24 pieces), one of the
 *            above (more than a quarter of the lines), none (not the picture)
 *   worst    the longest frame after the first 60: us@number/pieces/reason
 * As with the display line, the last line of a game counts, never the sum. */
#ifndef FROG2000_RENDER_LOG_H
#define FROG2000_RENDER_LOG_H

#include <stdint.h>
#include <stdio.h>

/* words as in the core's frw_sum (fr_engine.c) */
enum { RL_N, RL_FR, RL_SLOW, RL_LINES, RL_FL, RL_FLMAX, RL_OLD, RL_NOLD = 7, RL_BY = RL_OLD + RL_NOLD,
       RL_NBY = 9, RL_WORST = RL_BY + RL_NBY };
extern void frogcore_frame(uint32_t us, int slow) __attribute__((weak));
extern const uint32_t *frogcore_session(void) __attribute__((weak));

/* The line without a newline; 0: this core counts nothing, or no frame yet. */
static __attribute__((noinline)) int render_log_line(char *s, size_t size, const char *ev, unsigned up,
						     unsigned rom)
{
	static const char names[RL_NBY][6] = { "plain", "win", "m3", "m4", "hi", "mos", "m7x", "flush", "none" };
	const uint32_t *w = frogcore_session ? frogcore_session() : NULL;
	uint32_t fr;
	size_t n;
	int i, k;

	if (!w || !w[RL_N])
		return 0;
	fr = w[RL_FR] ? w[RL_FR] : 1u;
	n = (size_t)snprintf(s, size, "R v=1 ev=%s up=%u rom=%08x n=%u fr=%u slow=%u fl=%u.%u/%u old=", ev, up, rom,
			     (unsigned)w[RL_N], (unsigned)w[RL_FR], (unsigned)w[RL_SLOW], (unsigned)(w[RL_FL] / fr),
			     (unsigned)(w[RL_FL] % fr * 10u / fr), (unsigned)w[RL_FLMAX]);
	for (i = k = 0; i < RL_NOLD && n < size; i++) {
		unsigned p = w[RL_LINES] ? (unsigned)((uint64_t)w[RL_OLD + i] * 1000u / w[RL_LINES]) : 0;

		if (w[RL_OLD + i])
			n += (size_t)snprintf(s + n, size - n, "%s%.5s:%u.%u", k++ ? "," : "", names[i], p / 10u, p % 10u);
	}
	if (n < size)
		n += (size_t)snprintf(s + n, size - n, "%s slow_by=", k ? "" : "-");
	for (i = k = 0; i < RL_NBY && n < size; i++)
		if (w[RL_BY + i])
			n += (size_t)snprintf(s + n, size - n, "%s%.5s:%u", k++ ? "," : "", names[i], (unsigned)w[RL_BY + i]);
	if (n < size)
		n += (size_t)snprintf(s + n, size - n, "%s worst=%u@%u/%u/%.5s", k ? "" : "-", (unsigned)w[RL_WORST],
				      (unsigned)w[RL_WORST + 1], (unsigned)w[RL_WORST + 2],
				      names[w[RL_WORST + 3] < RL_NBY ? w[RL_WORST + 3] : RL_NBY - 1]);
	return n < size;
}
#endif
