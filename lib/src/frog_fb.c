/* SPDX-License-Identifier: MIT
 *
 * frog_fb.c: full-screen presentation for the menu programs.
 *
 * Device: the GE presenter of the frog2k-linux-frontend browser
 * (src/browser.c main() setup, write_frame(), write_cpu_frame() and
 * close_ge_presenter(); Copyright (c) 2026 SF2000 Linux frontend
 * contributors, MIT licence), linked against the frog2k GE sources
 * (ge/hcge_linux.c, ge/hcge_node.c, LGPL-2.1-or-later, built into the
 * separate libhcge.a).  The state set-up, cache clean, blit and engine
 * sync are the browser's, unchanged; a failed GE present closes the
 * presenter and falls back to pwrite() on /dev/fb0 for good, as the
 * browser does.  frog_fb_present_rows() copies only the given rows into
 * the GE source buffer (the other rows still hold the previous frame) and
 * then presents the whole buffer through the same path.
 *
 * Opening first puts the home scanout descriptor back if a game player
 * died with one of its flip pages on the screen (frog_scanout_recover(),
 * frog_hw.h), and the boot screen mode if it died in another one
 * (frog_screen_restore()); the menu programs themselves draw
 * into the home page only.
 *
 * Host (FROG_HOST): every present writes $FROG_HOST_FB_DIR/frame-NNNN.ppm
 * (P6, 320x240), numbered from the first free NNNN; nothing is written
 * when the variable is unset.
 */
#define _GNU_SOURCE
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_screen.h"
#include "frog_priv.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define W FROG_SCREEN_W
#define H FROG_SCREEN_H

#ifndef FROG_HOST
#include <linux/fb.h>
#include <sys/ioctl.h>
#include "ge_api.h"

static int framebuffer_fd = -1;
static unsigned stride;            /* fb0 line length, pixels */
static uint32_t framebuffer_phys;
static hcge_context ge_storage;
static hcge_context *ge;
static uint16_t *ge_source;
static uint32_t ge_source_phys;
static uint32_t ge_source_handle;
static int ge_source_stale;        /* the next present must copy every row */

static void close_ge_presenter(void)
{
	if (ge && ge_source_handle)
		(void)hcge_linux_free_buffer(ge, ge_source_handle);
	ge_source = NULL;
	ge_source_handle = 0;
	if (ge) {
		hcge_close_context(ge);
		ge = NULL;
	}
}

int frog_fb_open(void)
{
	struct fb_fix_screeninfo fix;
	struct fb_var_screeninfo var;
	int fb;

	if (framebuffer_fd >= 0)
		return 0;
	fb = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fb < 0)
		return -errno;
	if (ioctl(fb, FBIOGET_FSCREENINFO, &fix) < 0 || ioctl(fb, FBIOGET_VSCREENINFO, &var) < 0 ||
	    var.bits_per_pixel != 16 || var.xres < W || var.yres < H || fix.line_length / 2u < W) {
		close(fb);
		return -ENODEV;
	}
	stride = fix.line_length / 2u;
	framebuffer_fd = fb;
	/* The boot screen mode, if a program died in another one
	 * (frog_screen.h: only when its marker exists; else nothing is read). */
	if (frog_screen_restore() > 0)
		frog_mark("fb: screen mode restored to Stock");
	/* ... and a game player that died while one of its flip pages was scanned
	 * (frog_hw.h): show the home page again before drawing into it. */
	if (fix.smem_start == FROG_SCANOUT_HOME && frog_scanout_recover())
		frog_mark("fb: scanout recovered from a flip page");
	framebuffer_phys = fix.smem_start;
	if (framebuffer_phys && hcge_open_context(&ge_storage) == 0) {
		ge = &ge_storage;
		ge_source = hcge_linux_alloc_buffer(ge, (unsigned int)(W * H * sizeof(uint16_t)),
						    &ge_source_phys, &ge_source_handle);
		if (!ge_source) {
			frog_mark("fb: GE source allocation failed errno=%d", errno);
			close_ge_presenter();
		}
	}
	ge_source_stale = 1;
	frog_mark("fb: open presenter=%s", ge ? "GE" : "CPU");
	return 0;
}

void frog_fb_close(void)
{
	close_ge_presenter();
	if (framebuffer_fd >= 0)
		close(framebuffer_fd);
	framebuffer_fd = -1;
}

static int write_cpu_rows(const uint16_t *frame, int y0, int h)
{
	size_t row_bytes = (size_t)W * sizeof(uint16_t);
	int y;

	if (stride == W)
		return frog_pwrite_full(framebuffer_fd, frame + (size_t)y0 * W, row_bytes * (size_t)h,
					(off_t)y0 * (off_t)row_bytes);
	for (y = y0; y < y0 + h; y++) {
		int r = frog_pwrite_full(framebuffer_fd, frame + (size_t)y * W, row_bytes,
					 (off_t)y * (off_t)stride * (off_t)sizeof(uint16_t));

		if (r)
			return r;
	}
	return 0;
}

static int present(const uint16_t *frame, int y0, int h)
{
	int ge_presented = 0;

	if (framebuffer_fd < 0)
		return -EBADF;
	if (ge) {
		size_t row_bytes = (size_t)W * sizeof(uint16_t);
		hcge_state *state = &ge->state;
		HCGERectangle source = { 0, 0, W, H };

		if (ge_source_stale) {
			y0 = 0;
			h = H;
		}
		memcpy(ge_source + (size_t)y0 * W, frame + (size_t)y0 * W, row_bytes * (size_t)h);
		ge_source_stale = 0;
		if (hcge_linux_cache_clean(ge, ge_source, (unsigned int)(row_bytes * H)) == 0) {
			memset(state, 0, sizeof(*state));
			state->render_options = HCGE_DSRO_NONE;
			state->drawingflags = HCGE_DSDRAW_NOFX;
			state->blittingflags = HCGE_DSBLIT_NOFX;
			state->destination.config.format = HCGE_DSPF_RGB16;
			state->destination.config.size.w = W;
			state->destination.config.size.h = H;
			state->source.config.format = HCGE_DSPF_RGB16;
			state->source.config.size.w = W;
			state->source.config.size.h = H;
			state->dst.phys = framebuffer_phys;
			state->dst.pitch = stride * sizeof(uint16_t);
			state->src.phys = ge_source_phys;
			state->src.pitch = W * sizeof(uint16_t);
			state->accel = HCGE_DFXL_BLIT;
			hcge_set_state(ge, state, state->accel);
			if (hcge_blit(ge, &source, 0, 0) && hcge_engine_sync(ge) == 0)
				ge_presented = 1;
		}
		if (!ge_presented) {
			frog_mark("fb: GE present failed; using CPU write");
			close_ge_presenter();
			/* the CPU path writes only what it is given: send all */
			y0 = 0;
			h = H;
		}
	}
	if (ge_presented)
		return 0;
	return write_cpu_rows(frame, y0, h);
}
#else /* FROG_HOST */

static int host_open;
static uint16_t shadow[W * H];
static unsigned host_next = 0;

int frog_fb_open(void)
{
	host_open = 1;
	return 0;
}

void frog_fb_close(void)
{
	host_open = 0;
}

static int host_write_ppm(void)
{
	const char *dir = getenv("FROG_HOST_FB_DIR");
	char path[1024];
	static uint8_t rgb[W * H * 3];
	char head[32];
	struct stat st;
	int fd, n, r, i;

	if (!dir || !dir[0])
		return 0;
	for (;;) {
		if ((size_t)snprintf(path, sizeof(path), "%s/frame-%04u.ppm", dir, host_next) >=
		    sizeof(path))
			return -ENAMETOOLONG;
		if (stat(path, &st) < 0)
			break;
		host_next++;
	}
	for (i = 0; i < W * H; i++) {
		uint16_t p = shadow[i];
		unsigned r5 = p >> 11, g6 = (p >> 5) & 0x3f, b5 = p & 0x1f;

		rgb[3 * i] = (uint8_t)(r5 << 3 | r5 >> 2);
		rgb[3 * i + 1] = (uint8_t)(g6 << 2 | g6 >> 4);
		rgb[3 * i + 2] = (uint8_t)(b5 << 3 | b5 >> 2);
	}
	fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0644);
	if (fd < 0)
		return -errno;
	n = snprintf(head, sizeof(head), "P6\n%d %d\n255\n", W, H);
	r = frog_pwrite_full(fd, head, (size_t)n, 0);
	if (!r)
		r = frog_pwrite_full(fd, rgb, sizeof(rgb), n);
	if (close(fd) < 0 && !r)
		r = -errno;
	host_next++;
	return r;
}

static int present(const uint16_t *frame, int y0, int h)
{
	if (!host_open)
		return -EBADF;
	memcpy(shadow + (size_t)y0 * W, frame + (size_t)y0 * W, (size_t)h * W * sizeof(uint16_t));
	return host_write_ppm();
}

#endif

int frog_fb_present(const uint16_t *frame)
{
	if (!frame)
		return -EINVAL;
	return present(frame, 0, H);
}

int frog_fb_present_rows(const uint16_t *frame, int y0, int h)
{
	if (!frame)
		return -EINVAL;
	if (y0 < 0) {
		h += y0;
		y0 = 0;
	}
	if (y0 + h > H)
		h = H - y0;
	if (h <= 0)
		return 0;
	return present(frame, y0, h);
}
