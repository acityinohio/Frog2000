/* SPDX-License-Identifier: MIT
 *
 * frog_priv.h (private to libfrog): byte-order helpers and full-length I/O.
 */
#ifndef FROG_PRIV_H
#define FROG_PRIV_H

#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>

static inline void frog_put_le32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static inline uint32_t frog_get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static inline uint16_t frog_get_le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | p[1] << 8);
}

static inline void frog_put_le64(uint8_t *p, uint64_t v)
{
	frog_put_le32(p, (uint32_t)v);
	frog_put_le32(p + 4, (uint32_t)(v >> 32));
}

static inline uint64_t frog_get_le64(const uint8_t *p)
{
	return (uint64_t)frog_get_le32(p) | (uint64_t)frog_get_le32(p + 4) << 32;
}

/* pread/pwrite the whole range, retrying short transfers and EINTR.
 * Return 0, or a negative errno (-EIO for an unexpected end of file). */
int frog_pread_full(int fd, void *buf, size_t len, off_t off);
int frog_pwrite_full(int fd, const void *buf, size_t len, off_t off);

/* ASCII case-insensitive suffix test. */
int frog_has_suffix_ci(const char *s, const char *suffix);

#endif
