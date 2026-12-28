/* SPDX-License-Identifier: MIT
 *
 * zipstream_check.c: drives the four extraction paths of frog_zip.c on one
 * archive and compares them (zipstream_check.py generates the archives).
 *
 *   zipstream_check ZIP EXT EXPECTED|- OUTFILE
 *
 * Runs frog_zip_extract (malloc), frog_zip_extract_rombuf (exact mapping),
 * frog_zip_stream (a CRC-only sink, chunk sizes checked) and
 * frog_zip_extract_to (OUTFILE).  With EXPECTED: every path must return 0
 * and the same bytes as EXPECTED.  With "-" (a damaged archive): the paths
 * must agree on the return value, and on failure OUTFILE must not exist.
 * Prints one line "rc=<rc> size=<n> crc=<crc32>" and exits 0 when the
 * paths agree, 1 otherwise.
 */
#define _GNU_SOURCE
#include "frog_ab.h"
#include "frog_zip.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static unsigned char *slurp(const char *path, size_t *n)
{
	struct stat st;
	unsigned char *b;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0 || fstat(fd, &st) < 0)
		return NULL;
	b = malloc((size_t)st.st_size + 1);
	*n = 0;
	while (b && *n < (size_t)st.st_size) {
		ssize_t g = read(fd, b + *n, (size_t)st.st_size - *n);

		if (g <= 0)
			break;
		*n += (size_t)g;
	}
	close(fd);
	return b;
}

struct crcsink {
	uint32_t crc;
	size_t total;
	unsigned chunks;
	int bad_chunk;
};

static int crc_sink(void *ctx, const void *data, size_t len)
{
	struct crcsink *c = ctx;

	if (!len || len > (128u << 10))
		c->bad_chunk = 1;
	c->crc = frog_crc32(c->crc, data, len);
	c->total += len;
	c->chunks++;
	return 0;
}

int main(int argc, char **argv)
{
	const char *exts[2];
	unsigned char *want = NULL, *file;
	size_t want_n = 0, n1 = 0, n2 = 0, fn = 0;
	void *d1 = NULL, *d2 = NULL;
	struct crcsink cs = { 0, 0, 0, 0 };
	uint32_t usize = 0;
	int r1, r2, r3, r4, ok = 1;
	char inner[256];

	if (argc != 5) {
		fprintf(stderr, "usage: zipstream_check ZIP EXT EXPECTED|- OUTFILE\n");
		return 2;
	}
	exts[0] = argv[2];
	exts[1] = NULL;
	if (strcmp(argv[3], "-")) {
		want = slurp(argv[3], &want_n);
		if (!want)
			return 2;
	}
	unlink(argv[4]);
	r1 = frog_zip_extract(argv[1], exts, &d1, &n1, inner, sizeof(inner));
	r2 = frog_zip_extract_rombuf(argv[1], exts, &d2, &n2, inner, sizeof(inner));
	r3 = frog_zip_stream(argv[1], exts, crc_sink, &cs, inner, sizeof(inner), &usize);
	r4 = frog_zip_extract_to(argv[1], exts, argv[4], inner, sizeof(inner));
	file = slurp(argv[4], &fn);
	if (r1 != r2 || r1 != r3 || r1 != r4) {
		printf("MISMATCH rc extract=%d rombuf=%d stream=%d to=%d\n", r1, r2, r3, r4);
		ok = 0;
	}
	if (cs.bad_chunk) {
		printf("BAD chunk size from the sink\n");
		ok = 0;
	}
	if (r1 == 0) {
		if (n1 != n2 || n1 != cs.total || n1 != fn || memcmp(d1, d2, n1) || memcmp(d1, file, n1) ||
		    frog_crc32(0, d1, n1) != cs.crc) {
			printf("MISMATCH data n=%zu/%zu/%zu/%zu\n", n1, n2, cs.total, fn);
			ok = 0;
		}
	} else if (file) {
		printf("LEFTOVER %s after rc=%d\n", argv[4], r4);
		ok = 0;
	}
	if (want && (r1 != 0 || n1 != want_n || memcmp(d1, want, want_n))) {
		printf("WRONG rc=%d n=%zu want n=%zu\n", r1, n1, want_n);
		ok = 0;
	}
	printf("rc=%d size=%zu crc=%08x chunks=%u\n", r1, n1, r1 ? 0u : frog_crc32(0, d1, n1),
	       cs.chunks);
	free(d1);
	frog_rombuf_free(d2, n2);
	free(file);
	free(want);
	unlink(argv[4]);
	return ok ? 0 : 1;
}
