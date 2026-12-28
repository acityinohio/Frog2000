/* SPDX-License-Identifier: MIT
 *
 * frog_hw.c: time, backlight and debug markers.
 *
 * frog_backlight() is the GPIO-R05 sequence of frog2k-linux
 * userspace/sf2000-powerd.c backlight_set() (SPDX MIT), reached through
 * KSEG1 because userspace runs in kernel mode and /dev/mem is off.
 */
#define _GNU_SOURCE
#include "frog_hw.h"
#include "frog_sys.h"
#include "frog_priv.h"
#include "frog_test_hooks.h"

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

uint64_t frog_now_us(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

void frog_sleep_until_us(uint64_t deadline_us)
{
	struct timespec ts;

	ts.tv_sec = (time_t)(deadline_us / 1000000u);
	ts.tv_nsec = (long)(deadline_us % 1000000u) * 1000L;
	while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &ts, NULL) == EINTR)
		;
}

#ifndef FROG_HOST
#define PINMUX_R_OFF 0x4e0u
#define GPIO_R_OUT_OFF 0xf4u
#define GPIO_R_DIR_OFF 0xf8u
#define PIN_R05 5u

void frog_backlight(int on)
{
	volatile uint8_t *sysio = (volatile uint8_t *)(uintptr_t)FROG_SYSIO_BASE;
	volatile uint32_t *dir = (volatile uint32_t *)(sysio + GPIO_R_DIR_OFF);
	volatile uint32_t *out = (volatile uint32_t *)(sysio + GPIO_R_OUT_OFF);
	uint32_t bit = 1u << PIN_R05;

	*(volatile uint8_t *)(sysio + PINMUX_R_OFF + PIN_R05) = 0;
	*dir |= bit;
	if (on)
		*out &= ~bit;
	else
		*out |= bit;
}
#else
static int host_backlight = -1;

void frog_backlight(int on)
{
	host_backlight = on ? 1 : 0;
}

int frog_host_backlight_state(void)
{
	return host_backlight;
}
#endif

static int debug_state = -1; /* -1 unknown, 0 off, 1 on */
static int kmsg_fd = -1;

int frog_debug_enabled(void)
{
	if (debug_state < 0) {
		struct stat st;

		debug_state = stat(FROG_DEBUG_FLAG, &st) == 0;
#ifdef FROG_HOST
		if (getenv("FROG_HOST_DEBUG"))
			debug_state = 1;
#endif
	}
	return debug_state;
}

void frog_mark(const char *fmt, ...)
{
	char line[512];
	va_list ap;
	int n, k;

	if (!frog_debug_enabled())
		return;
#ifndef FROG_HOST
	k = snprintf(line, sizeof(line), "<6>frog2000: ");
#else
	k = snprintf(line, sizeof(line), "frog2000: ");
#endif
	va_start(ap, fmt);
	n = vsnprintf(line + k, sizeof(line) - (size_t)k - 1, fmt, ap);
	va_end(ap);
	if (n < 0)
		return;
	n += k;
	if (n > (int)sizeof(line) - 2)
		n = (int)sizeof(line) - 2;
	line[n++] = '\n';
#ifndef FROG_HOST
	if (kmsg_fd < 0)
		kmsg_fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (kmsg_fd >= 0)
		(void)!write(kmsg_fd, line, (size_t)n);
#else
	{
		const char *path = getenv("FROG_HOST_MARK_FILE");

		if (path && kmsg_fd < 0)
			kmsg_fd = open(path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
		(void)!write(kmsg_fd >= 0 ? kmsg_fd : STDERR_FILENO, line, (size_t)n);
	}
#endif
}

/* ---- scanout page flips (frog_hw.h) ------------------------------------ */

#define GMA_BASE 0xb8808000u
#define GMA_DMBA 0x304u
#define GMA_MASK 0x350u
#define GMA_MASK_ALT 0x3d0u
#define GMA_CTL_HW 0xb00u
#define GMA_DMBA_HW 0xb04u
#define GMA_ARENA 0x00f00000u
#define GMA_DESC_BYTES 0x280u
#define GMA_DESC_WORDS (GMA_DESC_BYTES / 4u)
/* Past the two 0x280-byte slots sf2000-screen alternates (0x00f00000,
 * 0x00f00280), before the home page. */
#define FLIP_DESC0 0x00f00800u
#define FLIP_PAGE_BYTES (320u * 240u * 2u)
#define FLIP_LATCH_WAIT_US 100000u
#define FLIP_STALL_US 250000u
/* Commits in a row without a latch before the stall check reads the clock
 * (a game at 400 fps commits about 8 times per 49 Hz refresh). */
#define FLIP_STALL_COMMITS 8u
/* The cached update masks are read again every this many commits. */
#define FLIP_MASK_REREAD 64u

/* 0x00fa0000 + FLIP_PAGE_BYTES = 0x00fc5800, inside the 1 MiB arena (the
 * kernel's gma_scratch reservation 0x00f00000-0x00ffffff; sf2000-screen's
 * GE render source 0x00fa8000 is unused once the screen has exited). */
static const uint32_t flip_page[FROG_FLIP_PAGES] = {
	FROG_SCANOUT_HOME, 0x00f40000u, 0x00f70000u, 0x00fa0000u
};
/* The switch descriptor (frog_flip_relatch), past the four flip slots. */
#define FLIP_SWITCH_DESC (0x00f00800u + 4u * 0x280u)

static struct {
	int on;
	int committed;          /* index of the last staged page */
	int seen;               /* page scanned right after the last staging:
	                         * until the next commit the scanned page is
	                         * this one or `committed` (only the staged
	                         * descriptor can latch) */
	int stop;               /* stalled, or a foreign descriptor seen */
	unsigned unlatched;     /* commits in a row that saw no latch */
	uint64_t suspect_us;    /* when unlatched reached FLIP_STALL_COMMITS */
	uint32_t m0, m1;        /* the update masks (GMA_MASK, GMA_MASK_ALT) */
	struct frog_flip_stats st;
} flip;

static uint32_t flip_desc(int i)
{
	return FLIP_DESC0 + (uint32_t)i * GMA_DESC_BYTES;
}

#ifndef FROG_HOST
static int flip_desc_index(uint32_t desc)
{
	int i;

	for (i = 0; i < FROG_FLIP_PAGES; i++)
		if (desc == flip_desc(i))
			return i;
	return -1;
}

static volatile uint32_t *k1(uint32_t phys)
{
	return (volatile uint32_t *)(uintptr_t)(phys | 0xa0000000u);
}

static uint32_t gma_rd(uint32_t off)
{
	return *frog_reg(GMA_BASE + off);
}

static void gma_wr(uint32_t off, uint32_t v)
{
	*frog_reg(GMA_BASE + off) = v;
}

/* sf2000-screen.c present_frame_profile(), steady state, primary doorbell:
 * arm both update masks, write the staging DMBA, release both; the second
 * release commits the transaction, applied at the next frame boundary. */
static void gma_stage_masks(uint32_t desc, uint32_t m0, uint32_t m1)
{
	gma_wr(GMA_MASK, m0 | 1u);
	gma_wr(GMA_MASK_ALT, m1 | 1u);
	gma_wr(GMA_DMBA, desc);
	gma_wr(GMA_MASK, m0 & ~1u);
	gma_wr(GMA_MASK_ALT, m1 & ~1u);
}

/* Off the per-frame path (open, home, fault handlers): masks read fresh. */
static void gma_stage(uint32_t desc)
{
	gma_stage_masks(desc, gma_rd(GMA_MASK), gma_rd(GMA_MASK_ALT));
}

static uint32_t gma_scanned(void)
{
	return gma_rd(GMA_DMBA_HW);
}

/* The descriptor sf2000-screen builds (profile G1 native): 320x240 RGB565,
 * pitch 640, frame address in word 7. */
static int desc_valid(uint32_t desc, uint32_t page)
{
	volatile uint32_t *w;

	if (desc < GMA_ARENA || desc + GMA_DESC_BYTES > FROG_SCANOUT_HOME || (desc & 3u))
		return 0;
	w = k1(desc);
	return w[7] == page && (w[5] >> 16) == 640u && w[4] == ((240u << 16) | 320u);
}

static int wait_scanned(uint32_t desc, uint32_t max_us)
{
	uint64_t t0 = frog_now_us();

	for (;;) {
		if (gma_scanned() == desc)
			return 0;
		if (frog_now_us() - t0 >= max_us)
			return -ETIMEDOUT;
		frog_sleep_until_us(frog_now_us() + 1000u);
	}
}

int frog_flip_open(void)
{
	struct stat st;
	uint32_t cur;
	volatile uint32_t *src;
	int i, k, ri;
	uint64_t t0 = frog_now_us();

	if (flip.on)
		return 0;
	memset(&flip, 0, sizeof(flip));
	if (stat(FROG_NOFLIP_FLAG, &st) == 0)
		return -EPERM;
	if (!(gma_rd(GMA_CTL_HW) & 1u))
		return -ENODEV;
	cur = gma_scanned();
	ri = flip_desc_index(cur);
	if (ri > 0 || (ri == 0 && desc_valid(cur, flip_page[0]))) {
		/* A flipping program died: our own home copy is the template. */
		cur = flip_desc(0);
	}
	if (!desc_valid(cur, FROG_SCANOUT_HOME))
		return -ENODEV;
	src = k1(cur);
	/* Build the copies (uncached: no cache maintenance needed).  The home
	 * copy is rewritten only when it is not the scanned descriptor. */
	for (i = 0; i < FROG_FLIP_PAGES; i++) {
		volatile uint32_t *dst = k1(flip_desc(i));
		uint32_t w[GMA_DESC_WORDS];

		if (flip_desc(i) == gma_scanned())
			continue;
		for (k = 0; k < (int)GMA_DESC_WORDS; k++)
			w[k] = src[k];
		w[7] = flip_page[i];
		for (k = 0; k < (int)GMA_DESC_WORDS; k++)
			dst[k] = w[k];
	}
	/* Self-test: stage the home copy (same image) and see it latch. */
	flip.m0 = gma_rd(GMA_MASK);
	flip.m1 = gma_rd(GMA_MASK_ALT);
	gma_stage_masks(flip_desc(0), flip.m0, flip.m1);
	if (wait_scanned(flip_desc(0), FLIP_LATCH_WAIT_US) < 0) {
		/* Staged and identical to the old one: harmless; flips stay off. */
		flip.st.latch_timeouts++;
		return -ETIMEDOUT;
	}
	flip.on = 1;
	flip.committed = 0;
	flip.seen = 0;
	flip.st.home_desc = flip_desc(0);
	flip.st.open_us = (unsigned)(frog_now_us() - t0);
	return 0;
}

uint32_t frog_flip_target(void)
{
	return frog_flip_target_avoid(0);
}

uint32_t frog_flip_target_avoid(uint32_t avoid)
{
	int shown, i;

	/* Stalled (commits but no latch: the scanned page would freeze) or
	 * someone else's descriptor seen: the caller re-homes. */
	if (!flip.on || flip.stop)
		return 0;
	/* No register read: since the last commit the scanned page is
	 * flip.seen or flip.committed (frog_flip_commit). */
	for (i = 0; i < FROG_FLIP_PAGES; i++)
		if (i != flip.seen && i != flip.committed && flip_page[i] != avoid)
			return flip_page[i];
	/* Unreachable with four pages; read the scanned page. */
	flip.st.gma_reads++;
	shown = flip_desc_index(gma_scanned());
	if (shown < 0)
		return 0;
	for (i = 0; i < FROG_FLIP_PAGES; i++)
		if (i != shown && i != flip.committed && flip_page[i] != avoid)
			return flip_page[i];
	return 0;
}

void frog_flip_commit(uint32_t page)
{
	int i;

	if (!flip.on)
		return;
	for (i = 0; i < FROG_FLIP_PAGES; i++)
		if (flip_page[i] == page)
			break;
	if (i == FROG_FLIP_PAGES || flip.stop)
		return;
	if (flip.st.commits && flip.st.commits % FLIP_MASK_REREAD == 0) {
		flip.m0 = gma_rd(GMA_MASK);
		flip.m1 = gma_rd(GMA_MASK_ALT);
		flip.st.gma_reads += 2;
	}
	gma_stage_masks(flip_desc(i), flip.m0, flip.m1);
	flip.st.commits++;
	{
		/* Read after the staging: from here on only page i can latch,
		 * so the scanned page stays cur or i (frog_flip_target_avoid). */
		int cur = flip_desc_index(gma_scanned());

		flip.st.gma_reads++;
		if (cur < 0) {
			flip.stop = 1; /* someone else staged a descriptor */
			return;
		}
		/* A latch since the last commit (the scanned page changed, or
		 * it is the new page already) ends a stall suspicion; mailbox
		 * replacements before the next latch count up. */
		if (cur != flip.seen || cur == i) {
			flip.unlatched = 0;
			flip.suspect_us = 0;
		} else if (++flip.unlatched >= FLIP_STALL_COMMITS) {
			uint64_t now = frog_now_us();

			flip.st.clock_reads++;
			if (!flip.suspect_us) {
				flip.suspect_us = now;
			} else if (now - flip.suspect_us > FLIP_STALL_US) {
				flip.st.latch_timeouts++;
				flip.stop = 1;
			}
		}
		flip.seen = cur;
		flip.committed = i;
	}
}

static int cpu_page_copy(uint32_t dst, uint32_t src, void *ctx)
{
	volatile uint32_t *d = k1(dst), *s = k1(src);
	unsigned i;

	(void)ctx;
	for (i = 0; i < FLIP_PAGE_BYTES / 4u; i++)
		d[i] = s[i];
	return 0;
}

int frog_flip_home(frog_page_copy_fn copy, void *ctx, int off)
{
	int r = 0;

	if (!flip.on)
		return 0;
	if (flip.committed != 0) {
		if (!copy || copy(FROG_SCANOUT_HOME, flip_page[flip.committed], ctx) < 0)
			(void)cpu_page_copy(FROG_SCANOUT_HOME, flip_page[flip.committed], NULL);
		gma_stage(flip_desc(0));
		flip.committed = 0;
	}
	if (gma_scanned() != flip_desc(0) && wait_scanned(flip_desc(0), FLIP_LATCH_WAIT_US) < 0) {
		flip.st.latch_timeouts++;
		r = -ETIMEDOUT;
	}
	/* Only the home descriptor is staged now: the scanned page is it or
	 * the one read here. */
	flip.seen = flip_desc_index(gma_scanned());
	if (flip.seen < 0)
		flip.seen = 0;
	flip.unlatched = 0;
	flip.suspect_us = 0;
	if (off)
		flip.on = 0;
	return r;
}

/* A flip page is scanned, or staged (GMA_DMBA reads back the staging
 * value) and about to be. */
static int flip_page_live(void)
{
	return flip_desc_index(gma_scanned()) > 0 || flip_desc_index(gma_rd(GMA_DMBA)) > 0;
}

void frog_flip_rehome_fast(void)
{
	if (flip_page_live() || (flip.on && flip.committed != 0))
		gma_stage(flip_desc(0));
	flip.on = 0;
}

int frog_scanout_recover(void)
{
	if (!flip_page_live() || !desc_valid(flip_desc(0), FROG_SCANOUT_HOME))
		return 0;
	gma_stage(flip_desc(0));
	(void)wait_scanned(flip_desc(0), FLIP_LATCH_WAIT_US);
	return 1;
}

/* ---- paced queue, relatch (frog_hw.h) ----------------------- */

int frog_flip_latched(void)
{
	flip.st.gma_reads++;
	return gma_scanned() == flip_desc(flip.committed);
}

uint32_t frog_flip_scanned(void)
{
	const int i = flip_desc_index(gma_scanned());

	return i < 0 ? 0 : k1(flip_desc(i))[7];
}

static void relatch_state(int idx)
{
	flip.committed = idx;
	flip.seen = idx;
	flip.unlatched = 0;
	flip.suspect_us = 0;
}

int frog_flip_relatch(int idx, uint32_t max_us)
{
	volatile uint32_t *src = k1(flip_desc(idx)), *dst = k1(FLIP_SWITCH_DESC);
	int k, r;

	if (idx < 0 || idx >= FROG_FLIP_PAGES)
		return -EINVAL;
	for (k = 0; k < (int)GMA_DESC_WORDS; k++)
		dst[k] = src[k];
	gma_stage(FLIP_SWITCH_DESC);
	r = wait_scanned(FLIP_SWITCH_DESC, max_us);
	gma_stage(flip_desc(idx));
	if (r == 0)
		r = wait_scanned(flip_desc(idx), max_us);
	relatch_state(idx);
	return r;
}

/* The screen service alternates two descriptor slots at the start of the
 * arena; the one that describes the home page is the template. */
static int service_desc(uint32_t *out)
{
	static const uint32_t slots[2] = { 0x00f00000u, 0x00f00280u };
	int i;

	for (i = 0; i < 2; i++)
		if (desc_valid(slots[i], FROG_SCANOUT_HOME)) {
			*out = slots[i];
			return 0;
		}
	return -ENODEV;
}

int frog_scanout_home_relatch(uint32_t max_us)
{
	uint32_t sd;
	volatile uint32_t *src;
	volatile uint32_t *dst = k1(flip_desc(0));
	uint32_t t[GMA_DESC_WORDS];
	int k, r;

	if (service_desc(&sd) < 0)
		return -ENODEV;
	src = k1(sd);
	for (k = 0; k < (int)GMA_DESC_WORDS; k++)
		t[k] = src[k];
	gma_stage(sd);
	r = wait_scanned(sd, max_us);
	t[7] = FROG_SCANOUT_HOME;
	for (k = 0; k < (int)GMA_DESC_WORDS; k++)
		dst[k] = t[k];
	gma_stage(flip_desc(0));
	if (r == 0)
		r = wait_scanned(flip_desc(0), max_us);
	if (flip.on)
		relatch_state(0);
	return r;
}
#else /* FROG_HOST: no GMA; flips are always off */
int frog_flip_open(void)
{
	memset(&flip, 0, sizeof(flip));
	return -ENODEV;
}

uint32_t frog_flip_target(void)
{
	return 0;
}

uint32_t frog_flip_target_avoid(uint32_t avoid)
{
	(void)avoid;
	return 0;
}

void frog_flip_commit(uint32_t page)
{
	(void)page;
}

int frog_flip_home(frog_page_copy_fn copy, void *ctx, int off)
{
	(void)copy;
	(void)ctx;
	(void)off;
	return 0;
}

void frog_flip_rehome_fast(void)
{
}

int frog_scanout_recover(void)
{
	return 0;
}

int frog_flip_latched(void)
{
	return 1;
}

uint32_t frog_flip_scanned(void)
{
	return 0;
}

int frog_flip_relatch(int idx, uint32_t max_us)
{
	(void)idx;
	(void)max_us;
	return -ENODEV;
}

int frog_scanout_home_relatch(uint32_t max_us)
{
	(void)max_us;
	return -ENODEV;
}
#endif

int frog_flip_active(void)
{
	return flip.on;
}

uint32_t frog_flip_newest(void)
{
	return flip.on ? flip_page[flip.committed] : FROG_SCANOUT_HOME;
}

void frog_flip_get_stats(struct frog_flip_stats *s)
{
	*s = flip.st;
	s->home_desc = flip_desc(0);
}

/* Shared helpers (frog_priv.h). */
int frog_pread_full(int fd, void *buf, size_t len, off_t off)
{
	uint8_t *p = buf;

	while (len) {
		ssize_t r = pread(fd, p, len, off);

		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -errno;
		}
		if (r == 0)
			return -EIO;
		p += r;
		len -= (size_t)r;
		off += r;
	}
	return 0;
}

int frog_pwrite_full(int fd, const void *buf, size_t len, off_t off)
{
	const uint8_t *p = buf;

	while (len) {
		ssize_t r = pwrite(fd, p, len, off);

		if (r < 0) {
			if (errno == EINTR)
				continue;
			return -errno;
		}
		if (r == 0)
			return -EIO;
		p += r;
		len -= (size_t)r;
		off += r;
	}
	return 0;
}

int frog_has_suffix_ci(const char *s, const char *suffix)
{
	size_t ls = strlen(s), lx = strlen(suffix);

	return ls >= lx && strcasecmp(s + ls - lx, suffix) == 0;
}
