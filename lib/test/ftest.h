/* SPDX-License-Identifier: MIT
 *
 * ftest.h: minimal unit-test framework for the libfrog host tests.
 */
#ifndef FTEST_H
#define FTEST_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

extern unsigned long ft_checks, ft_failures;
extern const char *ft_current;

#define CHECK(c)                                                                         \
	do {                                                                             \
		ft_checks++;                                                             \
		if (!(c)) {                                                              \
			ft_failures++;                                                   \
			fprintf(stderr, "FAIL %s %s:%d: %s\n", ft_current, __FILE__,     \
				__LINE__, #c);                                           \
		}                                                                        \
	} while (0)

#define CHECK_EQ(a, b)                                                                   \
	do {                                                                             \
		long long ft_a = (long long)(a), ft_b = (long long)(b);                  \
		ft_checks++;                                                             \
		if (ft_a != ft_b) {                                                      \
			ft_failures++;                                                   \
			fprintf(stderr, "FAIL %s %s:%d: %s == %s (%lld != %lld)\n",      \
				ft_current, __FILE__, __LINE__, #a, #b, ft_a, ft_b);     \
		}                                                                        \
	} while (0)

#define CHECK_STR(a, b)                                                                  \
	do {                                                                             \
		const char *ft_a = (a), *ft_b = (b);                                     \
		ft_checks++;                                                             \
		if (!ft_a || !ft_b || strcmp(ft_a, ft_b) != 0) {                         \
			ft_failures++;                                                   \
			fprintf(stderr, "FAIL %s %s:%d: %s == %s (\"%s\" != \"%s\")\n",  \
				ft_current, __FILE__, __LINE__, #a, #b,                  \
				ft_a ? ft_a : "(null)", ft_b ? ft_b : "(null)");         \
		}                                                                        \
	} while (0)

/* fixtures.c */
void fx_rm_rf(const char *path);
int fx_mkdirs(const char *path);
int fx_write(const char *path, const void *data, size_t len);
int fx_read(const char *path, void *buf, size_t cap, size_t *len);
long fx_size(const char *path);
int fx_exists(const char *path);
/* a fresh, empty scratch directory FROG_TMP_DIR/ft-<name>; returns it */
const char *fx_tmpdir(const char *name);
uint32_t fx_rand(uint32_t *state);
/* stb_image_write wrappers (test only) */
int fx_png(const char *path, int w, int h, int comp, const uint8_t *px);
int fx_jpg(const char *path, int w, int h, int comp, const uint8_t *px, int quality);
/* raw deflate of data; malloc'd, *out_len set */
uint8_t *fx_deflate(const uint8_t *data, size_t len, size_t *out_len);

/* fd-creation audit (wrap.c): opens without O_CLOEXEC seen so far */
unsigned long fx_cloexec_violations(void);
unsigned long fx_opens_seen(void);

#endif
