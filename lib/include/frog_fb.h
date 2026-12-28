/* SPDX-License-Identifier: MIT
 *
 * frog_fb.h: full-screen presentation for menu programs (launcher,
 * frogbench-run).  The player keeps its own GE presenter (from the
 * frog2k-linux-frontend core host).
 *
 * frog_fb_open() opens /dev/fb0 and, when available, one GE managed buffer
 * (320x240 RGB565): frog_fb_present() then memcpys the frame into it, cleans
 * the cache and GE-blits it to the scanout (the browser's write_frame path).
 * Without the GE it pwrite()s to /dev/fb0.  All descriptors are O_CLOEXEC.
 *
 * The GE has only 3 managed buffer slots system-wide.  Programs that exec a
 * player must call frog_fb_close() first (releasing the slot) and
 * frog_fb_open() again after the child exits.
 *
 * Host builds write each presented frame to $FROG_HOST_FB_DIR/frame-NNNN.ppm
 * (when that variable is set) for screenshot tests.
 */
#ifndef FROG_FB_H
#define FROG_FB_H

#include <stdint.h>

int frog_fb_open(void);
void frog_fb_close(void);
/* frame: 320x240 RGB565, stride 320. */
int frog_fb_present(const uint16_t *frame);
/* Present only rows [y0, y0+h) (frogbench-run's clock line). */
int frog_fb_present_rows(const uint16_t *frame, int y0, int h);

#endif
