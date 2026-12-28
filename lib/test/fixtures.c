/* SPDX-License-Identifier: MIT
 *
 * fixtures.c: file helpers for the libfrog unit tests, and the test-only
 * use of stb_image_write (third_party/stb, public domain / MIT) to build
 * PNG, JPEG and deflate fixtures at run time, so the tests need no binary
 * fixture files and run the same natively and under qemu-user.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_sys.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#pragma GCC diagnostic pop

void fx_rm_rf(const char *path)
{
	struct stat st;

	if (lstat(path, &st) < 0)
		return;
	if (S_ISDIR(st.st_mode)) {
		DIR *d = opendir(path);
		struct dirent *e;

		if (d) {
			while ((e = readdir(d))) {
				char sub[4096];

				if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
					continue;
				snprintf(sub, sizeof(sub), "%s/%s", path, e->d_name);
				fx_rm_rf(sub);
			}
			closedir(d);
		}
		rmdir(path);
	} else {
		unlink(path);
	}
}

int fx_mkdirs(const char *path)
{
	return frog_mkdirs(path);
}

int fx_write(const char *path, const void *data, size_t len)
{
	const uint8_t *p = data;
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (fd < 0)
		return -errno;
	while (len) {
		ssize_t r = write(fd, p, len);

		if (r <= 0) {
			close(fd);
			return -EIO;
		}
		p += r;
		len -= (size_t)r;
	}
	return close(fd) < 0 ? -errno : 0;
}

int fx_read(const char *path, void *buf, size_t cap, size_t *len)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	size_t got = 0;

	if (fd < 0)
		return -errno;
	while (got < cap) {
		ssize_t r = read(fd, (uint8_t *)buf + got, cap - got);

		if (r < 0) {
			close(fd);
			return -errno;
		}
		if (r == 0)
			break;
		got += (size_t)r;
	}
	close(fd);
	if (len)
		*len = got;
	return 0;
}

long fx_size(const char *path)
{
	struct stat st;

	return stat(path, &st) < 0 ? -1 : (long)st.st_size;
}

int fx_exists(const char *path)
{
	struct stat st;

	return stat(path, &st) == 0;
}

const char *fx_tmpdir(const char *name)
{
	char buf[1024];
	char *s;

	snprintf(buf, sizeof(buf), "%s/ft-%s", FROG_TMP_DIR, name);
	fx_rm_rf(buf);
	frog_mkdirs(buf);
	s = strdup(buf);
	return s ? s : FROG_TMP_DIR;
}

uint32_t fx_rand(uint32_t *state)
{
	uint32_t x = *state ? *state : 0x12345678u;

	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	*state = x;
	return x;
}

struct membuf {
	uint8_t *p;
	size_t n, cap;
	int err;
};

static void mem_put(void *ctx, void *data, int size)
{
	struct membuf *m = ctx;

	if (m->err || size <= 0)
		return;
	if (m->n + (size_t)size > m->cap) {
		size_t cap = (m->n + (size_t)size) * 2;
		uint8_t *p = realloc(m->p, cap);

		if (!p) {
			m->err = 1;
			return;
		}
		m->p = p;
		m->cap = cap;
	}
	memcpy(m->p + m->n, data, (size_t)size);
	m->n += (size_t)size;
}

int fx_png(const char *path, int w, int h, int comp, const uint8_t *px)
{
	struct membuf m = { 0 };
	int r;

	if (!stbi_write_png_to_func(mem_put, &m, w, h, comp, px, w * comp) || m.err) {
		free(m.p);
		return -EINVAL;
	}
	r = fx_write(path, m.p, m.n);
	free(m.p);
	return r;
}

int fx_jpg(const char *path, int w, int h, int comp, const uint8_t *px, int quality)
{
	struct membuf m = { 0 };
	int r;

	if (!stbi_write_jpg_to_func(mem_put, &m, w, h, comp, px, quality) || m.err) {
		free(m.p);
		return -EINVAL;
	}
	r = fx_write(path, m.p, m.n);
	free(m.p);
	return r;
}

uint8_t *fx_deflate(const uint8_t *data, size_t len, size_t *out_len)
{
	int n = 0;
	unsigned char *z = stbi_zlib_compress((unsigned char *)data, (int)len, &n, 8);
	uint8_t *raw;

	if (!z || n < 6)
		return NULL;
	/* zlib = 2-byte header + raw deflate + 4-byte Adler-32 */
	raw = malloc((size_t)n - 6 + 1);
	if (raw)
		memcpy(raw, z + 2, (size_t)n - 6);
	STBIW_FREE(z);
	*out_len = (size_t)n - 6;
	return raw;
}
