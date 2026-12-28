/* SPDX-License-Identifier: MIT
 *
 * frog_test_hooks.h: FROG_HOST-only hooks for the unit tests and for the
 * host stand-ins.  Nothing here exists in the device library.
 */
#ifndef FROG_TEST_HOOKS_H
#define FROG_TEST_HOOKS_H

#ifdef FROG_HOST
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

/* frog_pad: inject a raw shift-register mask (bit i = sf2000-pad buttons[i],
 * the QEMU SF2000_KEY_* order).  Overrides frog_pad_inject() until
 * frog_pad_inject() is called again.  Returns the number of raw scans the
 * stand-in has served (each frog_pad_scan() does 1, or 2 on a change). */
void frog_pad_host_inject_raw(uint32_t raw);
unsigned frog_pad_host_raw_scans(void);
/* Queue raw masks served one per raw scan, before any injected value
 * (glitch and debounce tests); and forget every injection, queue and
 * override so the scripted input ($FROG_HOST_PAD_SCRIPT) applies again. */
void frog_pad_host_queue_raw(const uint32_t *raw, unsigned n);
void frog_pad_host_reset(void);

/* frog_batt: the stand-in ADC registers (reg0..reg3 as last written), the
 * number of acknowledge writes (reg0 bit8 = 1) and of writes that set
 * reg0 bit0 (int_en). */
void frog_batt_host_regs(uint32_t regs[4], unsigned *acks, unsigned *int_en_sets);
void frog_batt_host_reset(void);
/* Preset reg0..reg3 (reset values before frog_batt_init). */
void frog_batt_host_set_regs(const uint32_t regs[4]);
/* Cold-start model (frog_batt.c header): after each enable, the first
 * `reads` reg0 reads and those within `ms` ms return dout `raw` with int_st
 * set.  raw 0 turns it off (the default; frog_batt_host_reset() too).
 * _served: reads answered with the cold value since the last enable, and
 * the number of enables seen. */
void frog_batt_host_cold(int raw, unsigned reads, unsigned ms);
unsigned frog_batt_host_cold_served(unsigned *enables);
/* ADC noise model: every true conversion returns raw + uniform[lo, hi]
 * (an LCG from seed); 0, 0 turns it off (the default; host_reset too).
 * Whole programs: $FROG_HOST_BATT_NOISE="lo,hi[,seed]". */
void frog_batt_host_noise(int lo, int hi, unsigned seed);

/* frog_hw: last frog_backlight() argument (-1 before the first call). */
int frog_host_backlight_state(void);

/* frog_ab: crash simulation.  Every mutating I/O step of the synchronous
 * writer (pwrite, fsync, fdatasync, rename, in protocol order) is counted
 * from 0.  When the step number equals crash_at, the step's effect is
 * applied according to mode and the "power is cut": that step and every
 * later step fail with -EIO and change nothing.  crash_at < 0 disables.
 * A rename step follows the Frog2000 kernel's order (os/patches/0005):
 * PREFIX leaves the target's new entry (an empty file when the target did
 * not exist) and the source; GARBLE also removes the source (its data are
 * lost); NONE renames nothing, FULL all. */
enum {
	FROG_AB_CRASH_NONE = 0,   /* the in-flight write did not reach the media */
	FROG_AB_CRASH_PREFIX = 1, /* only the first half of it did */
	FROG_AB_CRASH_GARBLE = 2, /* its whole range holds random bytes */
	FROG_AB_CRASH_FULL = 3,   /* all of it did (the cut came right after) */
};
void frog_ab_test_crash(long crash_at, int mode, uint32_t seed);
long frog_ab_test_steps(void);  /* steps performed since frog_ab_test_crash() */
/* Clone flags of the last async writer start, and whether the FROG_HOST
 * qemu-user fallback (SIGCHLD only, see frog_ab.c) was used. */
unsigned long frog_ab_test_clone_flags(void);
int frog_ab_test_used_fork_fallback(void);
/* Forget the per-process memo of halves that did not read back (a new process). */
void frog_ab_test_forget(void);
/* A card that reports read errors: "<end of the file's name>:<from>:<to>:<n>[:<skip>]":
 * after skip reads of headers and payloads that touch these bytes the next n
 * fail with -EIO.  NULL: none.  Whole programs: $FROG_HOST_AB_EIO. */
void frog_ab_test_eio(const char *spec);
/* A card that does not answer: a writer, the caller or the child, does not
 * start while a file "<path>.hold" exists (whole programs, run.py). */
#endif

#endif
