/* SPDX-License-Identifier: MIT
 *
 * superfx.h: the crash latch of the Super FX translator (superfx.c; docs/design.md
 * §2 "Super FX translator").  It belongs to the Super NES core before ours,
 * cores/snes9x2005, and goes with it: only a player linked with that core has
 * it (-DFROG_SUPERFX, -Wl,--wrap=syscall; build.sh), and no card.
 *
 * That core translates the hot Super FX (GSU) code of Yoshi's Island,
 * Star Fox and the like into MIPS code.  If a session in which it had its
 * code memory ends in the crash handler or the hang watchdog, this file
 * leaves SUPERFX_LATCH on the card.  While that is there the player refuses
 * the translator its memory, and the core runs those games on its
 * interpreter: the same picture and sound, slower.  Nobody is asked and
 * nothing can be set; the file goes when it is deleted by hand, and a card
 * whose SUPERFX_LATCH_V differs ignores it.  Code that computes wrongly
 * without a fault leaves no file: L and R held at power-on
 * (FROG_SCREEN_SAFE, frog_screen.h) keep the translator off as well until
 * the next power-off, and an empty SUPERFX_LATCH made on a PC counts.
 * Not caught: a freeze that ends in a power-off, and SIGKILL.
 */
#ifndef FROG2000_PLAYER_SUPERFX_H
#define FROG2000_PLAYER_SUPERFX_H

#include <signal.h>

#define SUPERFX_LATCH FROG_SD "/system/frog2000-superfx-off"
/* Raise this when the translator changes: older latches then no longer
 * count. */
#define SUPERFX_LATCH_V 3

/* Before retro_init: reads the latch; gives the fault and alarm handlers a
 * stack of their own and catches the traps that broken code can raise
 * besides the player's three (SIGTRAP, SIGFPE). */
void superfx_start(void (*fault)(int, siginfo_t *, void *), void (*alarmed)(int));
/* From the crash handler (sig > 0) and the watchdog (sig 0): writes the
 * latch and a log line when the translator had its memory; at the battery
 * cut-off nothing is written.  Only async-signal-safe calls. */
void superfx_crash(int sig, unsigned long pc, int cutoff);
/* A Super FX game's line at a clean end: "translator=<granted|refused>
 * latch=<none|in-force|safe> ..." and the core's own numbers, to the log or, in
 * bench mode, to stdout ("superfx ..."). */
void superfx_end(int bench, int cutoff);

#endif
