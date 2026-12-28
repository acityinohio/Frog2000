/* SPDX-License-Identifier: MIT
 *
 * frog_hw.h: SF2000 hardware access shared by Frog2000 programs.
 *
 * Userspace on the frog2k NOMMU kernel runs in CPU kernel mode (KU cleared
 * in sf2000_nommu_flat_kseg0_handoff) and CONFIG_DEVMEM is off, so MMIO is
 * reached directly through uncached KSEG1 addresses.  Every function here is
 * safe to call from the launcher, the player and frogbench-run; only one of
 * them runs at a time (the launcher is blocked in waitpid while a child runs).
 *
 * Host builds (FROG_HOST=1, used by unit tests and the screenshot renderer)
 * replace the MMIO functions with stubs that touch no hardware.
 */
#ifndef FROG_HW_H
#define FROG_HW_H

#include <stdint.h>
#include <stddef.h>

#define FROG_SCREEN_W 320
#define FROG_SCREEN_H 240

#define FROG_SYSIO_BASE 0xB8800000u /* GPIO, pinmux (KSEG1) */
#define FROG_ADC_BASE   0xB8818400u /* SAR ADC (battery) */

#ifndef FROG_HOST
static inline volatile uint32_t *frog_reg(uint32_t kseg1_addr)
{
	return (volatile uint32_t *)(uintptr_t)kseg1_addr;
}
#endif

/* CLOCK_MONOTONIC in microseconds. */
uint64_t frog_now_us(void);
/* Absolute-deadline sleep on CLOCK_MONOTONIC (clock_nanosleep TIMER_ABSTIME). */
void frog_sleep_until_us(uint64_t deadline_us);

/* LCD backlight gate: GPIO-R05, active low (sf2000-powerd.c backlight code).
 * Read-modify-write of the GPIO-R direction/output registers. */
void frog_backlight(int on);

/* Debug markers.
 * frog_debug_enabled() is true when /mnt/sd/system/frog2000-debug exists
 * (checked once per process, after the SD is mounted).  frog_mark() writes
 * one line "frog2000: <text>\n" to /dev/kmsg at KERN_INFO, and does nothing
 * at all when debug is off.  The QEMU system test reads these lines from
 * the UART log; release cards carry no frog2000-debug file, so markers cost
 * nothing on the device.  frog2000-init raises the console log level when
 * the flag exists so the lines reach the UART. */
int frog_debug_enabled(void);
void frog_mark(const char *fmt, ...) __attribute__((format(printf, 1, 2)));

/*
 * Scanout page flips (docs/design.md §6.11, the display path).
 *
 * The HC15 GMA layer scans a 0x280-byte descriptor whose word 7 is the
 * frame address.  GMA_DMBA (0x18808304) is a staging register: the masked
 * write below only takes effect at the next VOU frame boundary, where the
 * hardware copies it to its mirror GMA_DMBA_HW (0x18808b04)
 * (sf2000-screen.c panel_wait_gma_raster()).  Rendering into a page that
 * is neither scanned nor staged and then staging its descriptor is
 * therefore an atomic, tear-free flip, and nothing ever waits for vblank.
 *
 * Four pages: the home page 0x00f10000 (/dev/fb0, simplefb) and three more
 * in the same reserved 1 MiB GMA arena (0x00f40000, 0x00f70000, 0x00fa0000;
 * unused once sf2000-screen has exited).  Four descriptors at 0x00f00800 +
 * k*0x280,
 * copies of the descriptor the screen program left active with only word 7
 * changed.  Everything else that draws (the launcher, frogbench-run,
 * frog2000-init's error screens, the pause menu) draws into the home page,
 * so the home descriptor must be active whenever a flipping program is not
 * presenting: frog_flip_home() before the pause menu and at exit,
 * frog_flip_rehome_fast() in fault handlers, and frog_scanout_recover() in
 * frog_fb_open() for a flipping program that died without either.
 *
 * Off when /mnt/sd/system/frog2000-noflip exists (the user's kill switch).
 * Host builds: frog_flip_open() fails, the rest are no-ops.
 */
#define FROG_NOFLIP_FLAG "/mnt/sd/system/frog2000-noflip"
#define FROG_SCANOUT_HOME 0x00f10000u
#define FROG_FLIP_PAGES 4

/* Validate the GMA state, build the descriptors, stage the home copy and
 * check that the hardware latches it (at most 100 ms; the image does not
 * change).  0: flips are on; <0: off (-EPERM kill switch, -ENODEV GMA state
 * not as expected, -ETIMEDOUT no latch), the home page stays scanned. */
int frog_flip_open(void);
int frog_flip_active(void);
/* The page to render the next frame into: never the scanned page, never a
 * staged one.  0 when flips are off or the hardware stopped latching
 * (at least 8 commits and 250 ms with no latch: the scanned page would
 * freeze): the caller turns flips off with frog_flip_home().  Per frame
 * cost (docs/design.md §6.11 "Cost"): no GMA register read and no clock read here
 * (the scanned page is one of the two known at the last commit); a commit
 * is five posted register writes and one read (the update masks are read
 * at open and every 64 commits), and reads the clock only while commits go
 * unlatched (the stall check). */
uint32_t frog_flip_target(void);
/* The same, and never `avoid` either (a rendered page the GE may still be
 * writing, staged later): with four pages one is always free, so a caller
 * never has to wait for the GE before choosing where to render. */
uint32_t frog_flip_target_avoid(uint32_t avoid);
/* Stage page (a frog_flip_target() result) once every write into it has
 * completed. */
void frog_flip_commit(uint32_t page);
/* The newest committed page (the home page when nothing was committed). */
uint32_t frog_flip_newest(void);
/* Copy the newest page into the home page with copy (NULL: an uncached CPU
 * copy), stage the home descriptor and wait for its latch (at most
 * 100 ms).  off != 0 also turns flips off for good.  Returns 0, or -ETIMEDOUT
 * when the latch was not seen (the home descriptor stays staged). */
typedef int (*frog_page_copy_fn)(uint32_t dst, uint32_t src, void *ctx);
int frog_flip_home(frog_page_copy_fn copy, void *ctx, int off);
/* Async-signal-safe: stage the home descriptor if a flip page is staged or
 * scanned (no copy, no wait). */
void frog_flip_rehome_fast(void);
/* For every program that draws into the home page: if a flip descriptor of
 * a program that died is staged or scanned, stage the home descriptor and
 * wait for it (at most 100 ms).  Returns 1 when it did that, else 0. */
int frog_scanout_recover(void);
/* Counters for logs: commits, latch timeouts; gma_reads and clock_reads
 * count the uncached GMA register reads and clock reads of the per-frame
 * calls (frog_flip_target*, frog_flip_commit) since frog_flip_open(). */
struct frog_flip_stats {
	unsigned commits, latch_timeouts, open_us;
	uint32_t home_desc;
	unsigned gma_reads, clock_reads;
};
void frog_flip_get_stats(struct frog_flip_stats *s);

/*
 * The paced queue and the relatch (docs/design.md section 6.11 "Screen modes").
 */
/* 1 when the last committed page is the scanned one (it latched): the
 * paced queue commits a new frame only then.  One uncached GMA read. */
int frog_flip_latched(void);
/* The page the scanned descriptor names, read from the hardware and from the
 * descriptor in memory (two uncached reads); 0 when it is none of ours. */
uint32_t frog_flip_scanned(void);
/* Stage flip slot idx through the switch descriptor (a copy at 0x00f01200),
 * wait for its latch, then stage the slot's own descriptor and wait again
 * (each wait at most max_us): two latches of two different descriptors,
 * the GMA check after a timing switch.  The flip state then has slot idx
 * scanned and committed.  0, or -ETIMEDOUT. */
int frog_flip_relatch(int idx, uint32_t max_us);
/* From any state, open flips or not: rebuild the home copy
 * (0x00f00800) from the screen service's own descriptor, stage the
 * service's descriptor, wait for its latch, stage the home copy, wait
 * again.  The flip state (if open) then has the home page scanned and
 * committed.  0, -ENODEV (no valid service descriptor),
 * or -ETIMEDOUT. */
int frog_scanout_home_relatch(uint32_t max_us);

#endif
