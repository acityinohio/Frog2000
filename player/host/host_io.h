/* SPDX-License-Identifier: MIT
 *
 * host_io.h: FROG_HOST (qemu-user) system-call boundary of the player.
 *
 * Included by player.c after every system header, only in FROG_HOST builds.
 * The device code of player.c stays unchanged; these macros route its
 * calls to stand-ins (host_io.c):
 *   /dev/fb0             a 320x240 RGB565 memory framebuffer (ioctl
 *                        FBIOGET_*, mmap, pwrite); frames are written as
 *                        PPM to $FROG_HOST_FB_DIR on request;
 *                        $FROG_HOST_FB_W/$FROG_HOST_FB_H shrink the visible
 *                        size (e.g. H=200 forces the oversized GE path);
 *                        $FROG_HOST_NO_FB makes the open fail (exit 3)
 *   /dev/snd/pcmC0D0p    ALSA stand-in: stereo HW_PARAMS fails with EINVAL
 *                        (the SF2000 DAC is mono), DELAY reports the target,
 *                        writes go to the WAV file $FROG_HOST_WAV
 *   /dev/kmsg            appended to $FROG_HOST_KMSG (else discarded)
 *   CLOCK_MONOTONIC      a virtual clock that only advances when the
 *                        player sleeps (pacing is free-running and every
 *                        timed behaviour is deterministic); bench mode uses
 *                        the real clock so frame_us is meaningful
 * The GE is replaced by host/soft_ge.c (same ge_api.h functions).
 */
#ifndef FROG_PLAYER_HOST_IO_H
#define FROG_PLAYER_HOST_IO_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <time.h>

int host_open(const char *path, int flags, ...);
int host_close(int fd);
int host_ioctl(int fd, unsigned long request, ...);
ssize_t host_write(int fd, const void *data, size_t size);
ssize_t host_pwrite(int fd, const void *data, size_t size, off_t offset);
void *host_mmap(void *address, size_t length, int prot, int flags, int fd, off_t offset);
int host_munmap(void *address, size_t length);
int host_clock_gettime(clockid_t clock, struct timespec *ts);
int host_clock_nanosleep(clockid_t clock, int flags, const struct timespec *request,
			 struct timespec *remain);

/* Player hooks. */
void host_io_init(int bench_mode);
unsigned host_hang_seconds(void);
/* Before retro_run of frame f: lateness injection ($FROG_HOST_LATE=
 * from-to:us), forced fault ($FROG_HOST_FAULT_FRAME), hang
 * ($FROG_HOST_HANG_FRAME), SIGTERM ($FROG_HOST_STOP_FRAME), SIGKILL (a
 * power cut, $FROG_HOST_KILL_FRAME), a new ADC raw value from that frame
 * on ($FROG_HOST_BATT_AT=<frame>:<raw>,...) and battery-RAM writes
 * standing in for the game's ($FROG_HOST_SRAM_POKE=<from>[-<to>]:<offset>,
 * ...: byte <offset> of SAVE_RAM changes on each of those frames).
 * $FROG_HOST_BATT_SCAN=<scan>:<raw>,... sets the ADC raw value at a pad
 * scan instead (pad scans go on inside the pause menu, frames do not).
 * $FROG_HOST_PAUSE_COST_US=<us>: drawing the pause menu takes that long on the
 * virtual clock (default 0), so that the pad is read in the middle of a save. */
void host_frame_begin(uint64_t f);
/* After a game frame was presented (scanout in fb). */
void host_frame_presented(const uint16_t *fb, unsigned w, unsigned h, unsigned stride,
			  uint64_t f);
/* After a pause-menu frame was presented. */
void host_pause_presented(const uint16_t *fb, unsigned w, unsigned h, unsigned stride,
			  uint64_t f);
/* Per-frame log ($FROG_HOST_FRAME_LOG, opened O_APPEND so that it can be
 * the same file as $FROG_HOST_MARK_FILE: markers then interleave in order). */
void host_frame_log(uint64_t f, uint32_t phys, uint32_t core, uint32_t read, int av_skip,
		    unsigned ge_stage, unsigned buffered);
/* Per-frame output hashes for the frame log (frogbench hash v2 of this
 * frame's video callback and audio samples).  With $FROG_HOST_SRC_PPM set,
 * the callback image of every frame selected by $FROG_HOST_PPM is also
 * written as src-<frame>.ppm (format: enum retro_pixel_format).
 * $FROG_HOST_COST (cost-model runs, test/qcost.sh) turns both off.
 * $FROG_HOST_RAW=<file> gets the samples as the core gave them (stereo, 16
 * bits); raw= in the frame log says how many frames of them there are. */
void host_hash_video(const void *data, unsigned w, unsigned h, size_t pitch, size_t bpp,
		     unsigned format);
void host_hash_audio(const int16_t *samples, size_t frames);
/* The stand-in framebuffer's "physical" address (soft_ge.c). */
uint32_t host_fb_phys(void);
/* soft_ge.c: per-frame GE operation string for the frame log
 * (S/B stretch/blit into the framebuffer, s/b into another surface,
 * [ ] batch, R reset). */
void soft_ge_frame_reset(void);
const char *soft_ge_frame_ops(void);

/* The stand-ins themselves (host_io.c, soft_ge.c) call the real
 * functions: they define FROG_HOST_IO_IMPL first. */
#ifndef FROG_HOST_IO_IMPL
#define open host_open
#define close host_close
#define ioctl host_ioctl
#define write host_write
#define pwrite host_pwrite
#define mmap host_mmap
#define munmap host_munmap
#define clock_gettime host_clock_gettime
#define clock_nanosleep host_clock_nanosleep
#define frog_pad_scan host_pad_scan
#endif
/* frog_pad_scan() counted: the frame log reports the index of the scan
 * each emulated frame used (the frame index of $FROG_HOST_PAD_SCRIPT). */
uint32_t host_pad_scan(void);

#endif
