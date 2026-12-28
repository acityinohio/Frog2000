/* SPDX-License-Identifier: MIT
 *
 * wrap.c: fd-creation audit for the unit-test binaries.  The tests are
 * linked with -Wl,--wrap for every open entry point that libfrog (or, in
 * the static MIPS link, libc itself) references; each wrapper records the
 * call and counts the ones without O_CLOEXEC.
 */
#define _GNU_SOURCE
#include "ftest.h"

#include <fcntl.h>
#include <stdarg.h>
#include <sys/types.h>

static unsigned long seen, violations;

static void audit(const char *fn, const char *path, int flags)
{
	seen++;
	if (!(flags & O_CLOEXEC)) {
		violations++;
		fprintf(stderr, "CLOEXEC violation: %s(\"%s\", 0x%x)\n", fn, path ? path : "?",
			(unsigned)flags);
	}
}

unsigned long fx_cloexec_violations(void)
{
	return violations;
}

unsigned long fx_opens_seen(void)
{
	return seen;
}

#ifdef O_TMPFILE
#define NEEDS_MODE(f) (((f) & O_CREAT) || ((f) & O_TMPFILE) == O_TMPFILE)
#else
#define NEEDS_MODE(f) ((f) & O_CREAT)
#endif

#define WRAP_OPEN(name)                                                       \
	int __real_##name(const char *path, int flags, ...);                  \
	int __wrap_##name(const char *path, int flags, ...);                  \
	int __wrap_##name(const char *path, int flags, ...)                   \
	{                                                                     \
		mode_t mode = 0;                                              \
		if (NEEDS_MODE(flags)) {                                      \
			va_list ap;                                           \
			va_start(ap, flags);                                  \
			mode = (mode_t)va_arg(ap, int);                       \
			va_end(ap);                                           \
		}                                                             \
		audit(#name, path, flags);                                    \
		return __real_##name(path, flags, mode);                      \
	}

WRAP_OPEN(open)
WRAP_OPEN(open64)

int __real_openat(int dfd, const char *path, int flags, ...);
int __wrap_openat(int dfd, const char *path, int flags, ...);
int __wrap_openat(int dfd, const char *path, int flags, ...)
{
	mode_t mode = 0;

	if (NEEDS_MODE(flags)) {
		va_list ap;

		va_start(ap, flags);
		mode = (mode_t)va_arg(ap, int);
		va_end(ap);
	}
	audit("openat", path, flags);
	return __real_openat(dfd, path, flags, mode);
}

#ifdef __GLIBC__
int __real___open_2(const char *path, int flags);
int __wrap___open_2(const char *path, int flags);
int __wrap___open_2(const char *path, int flags)
{
	audit("__open_2", path, flags);
	return __real___open_2(path, flags);
}

int __real___open64_2(const char *path, int flags);
int __wrap___open64_2(const char *path, int flags);
int __wrap___open64_2(const char *path, int flags)
{
	audit("__open64_2", path, flags);
	return __real___open64_2(path, flags);
}
#endif
