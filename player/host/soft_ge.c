/* SPDX-License-Identifier: MIT
 *
 * soft_ge.c: FROG_HOST software stand-in for the HC15xx GE (the ge_api.h
 * functions the player calls).  Built only into the qemu-user test player,
 * in place of libhcge.a.
 *
 * "Physical" addresses are the stand-in process's own addresses (qemu-user
 * MIPS pointers are 32-bit), so a node's phys fields are dereferenced
 * directly.  Every operation executes immediately; a batch only groups them.
 * The validation mirrors hcge_linux.c (surface/rectangle bounds, managed
 * buffer limits) so that a submission the real GE would refuse also fails
 * here.  Stretches are nearest-neighbour; blits convert RGB32 (XRGB8888),
 * ARGB1555 and BGR555 sources to the RGB565 destination like the GE.
 *
 * Knobs (environment):
 *   FROG_HOST_NO_GE          hcge_open_context fails (CPU presenter)
 *   FROG_HOST_GE_NODIRECT    cached_phys() is 0 for core memory (only the
 *                            managed buffers are "cached"), forcing the
 *                            buffered present path
 *   FROG_HOST_GE_FAIL_AT=N   from the N-th stretch on, stretches fail
 *                            (exercises the reset retry and CPU fallback)
 *   FROG_HOST_GE_STALL_AT=N  from the N-th stretch on, the wait after a
 *                            stretch times out (every page stops the engine,
 *                            every reset cures it)
 *   FROG_HOST_COST           cost-model runs (test/qcost.sh): blits and
 *                            stretches are validated and recorded but write
 *                            no pixels, so the CPU cost the cache model
 *                            counts is the player's own (on the device the
 *                            GE does the pixel work)
 */
#define _GNU_SOURCE
#define FROG_HOST_IO_IMPL
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "ge_api.h"
#include "host_io.h"

#define SOFT_GE_MAX_BUFFERS 3u
#define SOFT_GE_MAX_BYTES (1024u * 1024u)

struct soft_buffer {
	uint8_t *data;
	unsigned bytes;
	uint32_t handle;
};

static struct soft_buffer buffers[SOFT_GE_MAX_BUFFERS];
static uint32_t next_handle = 1;
static int env_read, no_ge, no_direct, cost_free;
static long long fail_at = -1, stall_at = -1, stretches, synced;
static char ops[64];
static unsigned ops_len;

static void read_env(void)
{
	const char *v;

	if (env_read)
		return;
	env_read = 1;
	no_ge = getenv("FROG_HOST_NO_GE") != NULL;
	no_direct = getenv("FROG_HOST_GE_NODIRECT") != NULL;
	cost_free = getenv("FROG_HOST_COST") != NULL;
	v = getenv("FROG_HOST_GE_FAIL_AT");
	if (v && *v)
		fail_at = strtoll(v, NULL, 0);
	v = getenv("FROG_HOST_GE_STALL_AT");
	if (v && *v)
		stall_at = strtoll(v, NULL, 0);
}

static void op(char c)
{
	if (ops_len + 1u < sizeof(ops)) {
		ops[ops_len++] = c;
		ops[ops_len] = 0;
	}
}

void soft_ge_frame_reset(void)
{
	ops_len = 0;
	ops[0] = 0;
}

const char *soft_ge_frame_ops(void)
{
	return ops_len ? ops : "-";
}

static unsigned format_bytes(HCGESurfacePixelFormat format)
{
	switch (format) {
	case HCGE_DSPF_RGB16:
	case HCGE_DSPF_ARGB1555:
	case HCGE_DSPF_BGR555:
	case HCGE_DSPF_RGB555:
		return 2;
	case HCGE_DSPF_RGB32:
	case HCGE_DSPF_ARGB:
		return 4;
	default:
		return 0;
	}
}

static int surface_valid(const HCGE_CoreSurface *surface,
	const HCGE_CoreSurfaceBuffer *buffer)
{
	unsigned bytes = format_bytes(surface->config.format);

	return bytes && surface->config.size.w > 0 &&
		surface->config.size.w <= 0xfff && surface->config.size.h > 0 &&
		surface->config.size.h <= 0xfff && buffer->phys &&
		!(buffer->phys & (bytes - 1u)) &&
		buffer->pitch >= (uint32_t)surface->config.size.w * bytes &&
		!(buffer->pitch % bytes) && buffer->pitch / bytes <= 0xfff;
}

static int rect_in_surface(const HCGERectangle *r, const HCGE_CoreSurface *s)
{
	return r && r->x >= 0 && r->y >= 0 && r->w > 0 && r->h > 0 &&
		r->x <= 0xfff && r->y <= 0xfff && r->w <= 0xfff &&
		r->h <= 0xfff && r->x + r->w <= s->config.size.w &&
		r->y + r->h <= s->config.size.h;
}

static uint16_t read_pixel(const hcge_state *state, int x, int y)
{
	const uint8_t *row = (const uint8_t *)(uintptr_t)state->src.phys +
		(size_t)y * state->src.pitch;
	uint32_t p;
	unsigned r, g, b;

	switch (state->source.config.format) {
	case HCGE_DSPF_RGB32:
	case HCGE_DSPF_ARGB:
		p = ((const uint32_t *)row)[x];
		return (uint16_t)(((p >> 8) & 0xf800u) | ((p >> 5) & 0x07e0u) |
			((p >> 3) & 0x001fu));
	case HCGE_DSPF_ARGB1555:
	case HCGE_DSPF_RGB555:
		p = ((const uint16_t *)row)[x];
		r = (p >> 10) & 31u;
		g = (p >> 5) & 31u;
		b = p & 31u;
		return (uint16_t)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
	case HCGE_DSPF_BGR555:
		p = ((const uint16_t *)row)[x];
		b = (p >> 10) & 31u;
		g = (p >> 5) & 31u;
		r = p & 31u;
		return (uint16_t)((r << 11) | (((g << 1) | (g >> 4)) << 5) | b);
	default:
		return ((const uint16_t *)row)[x];
	}
}

static int state_ok(const hcge_context *ctx, HCGEAccelerationMask accel)
{
	const hcge_state *state = &ctx->state;

	return ctx->ge_fd >= 0 && state->accel == accel &&
		state->blittingflags == HCGE_DSBLIT_NOFX &&
		state->destination.config.format == HCGE_DSPF_RGB16 &&
		surface_valid(&state->destination, &state->dst) &&
		surface_valid(&state->source, &state->src);
}

static void record(const hcge_state *state, char to_fb, char other)
{
	op(state->dst.phys == host_fb_phys() ? to_fb : other);
}

bool hcge_blit(hcge_context *ctx, HCGERectangle *source, int dx, int dy)
{
	const hcge_state *state;
	int x, y;

	if (!ctx || dx < 0 || dy < 0 || dx > 0xfff || dy > 0xfff)
		return false;
	state = &ctx->state;
	if (!state_ok(ctx, HCGE_DFXL_BLIT) ||
			!rect_in_surface(source, &state->source) ||
			dx + source->w > state->destination.config.size.w ||
			dy + source->h > state->destination.config.size.h)
		return false;
	for (y = 0; !cost_free && y < source->h; y++) {
		uint16_t *out = (uint16_t *)((uint8_t *)(uintptr_t)state->dst.phys +
			(size_t)(dy + y) * state->dst.pitch) + dx;

		for (x = 0; x < source->w; x++)
			out[x] = read_pixel(state, source->x + x, source->y + y);
	}
	record(state, 'B', 'b');
	return true;
}

bool hcge_stretch_blit(hcge_context *ctx, HCGERectangle *source,
	HCGERectangle *destination)
{
	const hcge_state *state;
	int x, y;

	if (!ctx)
		return false;
	state = &ctx->state;
	if (!state_ok(ctx, HCGE_DFXL_STRETCHBLIT) ||
			!rect_in_surface(source, &state->source) ||
			!rect_in_surface(destination, &state->destination))
		return false;
	stretches++;
	if (fail_at >= 0 && stretches >= fail_at)
		return false;
	for (y = 0; !cost_free && y < destination->h; y++) {
		int sy = source->y + (int)(((long long)y * source->h) / destination->h);
		uint16_t *out = (uint16_t *)((uint8_t *)(uintptr_t)state->dst.phys +
			(size_t)(destination->y + y) * state->dst.pitch) +
			destination->x;

		for (x = 0; x < destination->w; x++)
			out[x] = read_pixel(state, source->x + (int)(((long long)x *
				source->w) / destination->w), sy);
	}
	record(state, 'S', 's');
	return true;
}

void hcge_set_state(hcge_context *ctx, hcge_state *state,
	HCGEAccelerationMask accel)
{
	if (!ctx || !state)
		return;
	if (state != &ctx->state)
		ctx->state = *state;
	ctx->state.accel = accel;
}

int hcge_open_context(hcge_context *ctx)
{
	int fd;

	if (!ctx)
		return -EINVAL;
	read_env();
	memset(ctx, 0, sizeof(*ctx));
	ctx->ge_fd = -1;
	if (no_ge)
		return -ENODEV;
	fd = open("/dev/null", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return -errno;
	ctx->ge_fd = fd;
	return 0;
}

void hcge_close_context(hcge_context *ctx)
{
	if (!ctx)
		return;
	if (ctx->ge_fd >= 0)
		close(ctx->ge_fd);
	memset(ctx, 0, sizeof(*ctx));
	ctx->ge_fd = -1;
}

int hcge_reset(hcge_context *ctx)
{
	if (!ctx || ctx->ge_fd < 0)
		return -EINVAL;
	op('R');
	return 0;
}

int hcge_engine_sync(hcge_context *ctx)
{
	const int page = stretches != synced;

	synced = stretches;
	if (page && stall_at >= 0 && stretches >= stall_at)
		return -ETIMEDOUT;
	return ctx && ctx->ge_fd >= 0 ? 0 : -EINVAL;
}

int hcge_batch_begin(hcge_context *ctx, hcge_batch *batch, uint32_t *buffer,
		     unsigned int capacity_words)
{
	if (!ctx || ctx->ge_fd < 0 || !batch || !buffer || !capacity_words ||
			ctx->batch)
		return -EINVAL;
	*batch = (hcge_batch){ .context = ctx, .buffer = buffer,
		.capacity = capacity_words };
	ctx->batch = batch;
	op('[');
	return 0;
}

int hcge_batch_end(hcge_batch *batch, int wait)
{
	(void)wait;
	if (!batch || !batch->context || batch->context->batch != batch)
		return -EINVAL;
	batch->context->batch = NULL;
	batch->context = NULL;
	op(']');
	return batch->error;
}

uint32_t hcge_linux_cached_phys(const void *address)
{
	uintptr_t value = (uintptr_t)address;
	unsigned i;

	read_env();
	if (!value || value >= 0xa0000000u)
		return 0;
	if (!no_direct)
		return (uint32_t)value;
	for (i = 0; i < SOFT_GE_MAX_BUFFERS; i++)
		if (buffers[i].data && value >= (uintptr_t)buffers[i].data &&
				value < (uintptr_t)buffers[i].data + buffers[i].bytes)
			return (uint32_t)value;
	return 0;
}

void *hcge_linux_alloc_buffer(hcge_context *ctx, unsigned int bytes,
			      uint32_t *physical, uint32_t *handle)
{
	unsigned i;

	if (!ctx || ctx->ge_fd < 0 || !bytes || !physical || !handle)
		return NULL;
	if (bytes > SOFT_GE_MAX_BYTES) {
		errno = EINVAL;
		return NULL;
	}
	for (i = 0; i < SOFT_GE_MAX_BUFFERS; i++) {
		if (buffers[i].data)
			continue;
		buffers[i].data = aligned_alloc(64, (bytes + 63u) & ~63u);
		if (!buffers[i].data) {
			errno = ENOMEM;
			return NULL;
		}
		/* Uncleared, like the kernel's managed buffers. */
		memset(buffers[i].data, 0xa5, bytes);
		buffers[i].bytes = bytes;
		buffers[i].handle = next_handle++;
		*physical = (uint32_t)(uintptr_t)buffers[i].data;
		*handle = buffers[i].handle;
		return buffers[i].data;
	}
	errno = ENOSPC;
	return NULL;
}

int hcge_linux_free_buffer(hcge_context *ctx, uint32_t handle)
{
	unsigned i;

	if (!ctx || ctx->ge_fd < 0 || !handle)
		return -EINVAL;
	for (i = 0; i < SOFT_GE_MAX_BUFFERS; i++) {
		if (buffers[i].data && buffers[i].handle == handle) {
			free(buffers[i].data);
			buffers[i] = (struct soft_buffer){ 0 };
			return 0;
		}
	}
	return -EINVAL;
}

int hcge_linux_cache_clean(hcge_context *ctx, void *address,
			   unsigned int bytes)
{
	if (!ctx || ctx->ge_fd < 0 || !address || !bytes)
		return -EINVAL;
	return hcge_linux_cached_phys(address) ? 0 : -EINVAL;
}
