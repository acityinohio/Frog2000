/* SPDX-License-Identifier: MIT */
/*
 * gsujitfail.c: makes the Super FX translator's system calls fail (patch
 * 0026), for test/gsujit.sh fail.  Linked into frogbench or the player with
 * -Wl,--wrap=syscall,--wrap=cacheflush; the core archive is the shipped one.
 * GSUJIT_FAIL in the environment:
 *   mmap    the mapping of the code memory fails (ENOMEM)
 *   flush0  the self-test's first cacheflush() fails
 *   flush1  the self-test passes, the first cacheflush() of a build fails
 *   stale   cacheflush() succeeds, but the second self-test still runs the
 *           code of the first one, as with an I-cache that was not flushed
 */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>

long __real_syscall(long n, long a, long b, long c, long d, long e, long f);
long __wrap_syscall(long n, long a, long b, long c, long d, long e, long f);
int __real_cacheflush(void *p, int bytes, int op);
int __wrap_cacheflush(void *p, int bytes, int op);

static int is(const char *what)
{
	const char *v = getenv("GSUJIT_FAIL");
	return v && !strcmp(v, what);
}

static uintptr_t lo, hi;	/* the translator's mapping */
static unsigned nflush;	/* cacheflush() calls inside it: the first two are the self-test's */

long __wrap_syscall(long n, long a, long b, long c, long d, long e, long f)
{
	long r;

	if (n != __NR_mmap2)
		return __real_syscall(n, a, b, c, d, e, f);
	if (is("mmap")) {
		errno = ENOMEM;
		return -1;
	}
	r = __real_syscall(n, a, b, c, d, e, f);
	if (r != -1) {
		lo = (uintptr_t)r;
		hi = lo + (uintptr_t)b;
	}
	return r;
}

int __wrap_cacheflush(void *p, int bytes, int op)
{
	uintptr_t a = (uintptr_t)p;

	if (a < lo || a >= hi)
		return __real_cacheflush(p, bytes, op);
	nflush++;
	if ((is("flush0") && nflush == 1) || (is("flush1") && nflush == 3)) {
		errno = EINVAL;
		return -1;
	}
	if (is("stale") && nflush == 2)
		((uint32_t *)p)[1]--;	/* addiu $v0, $zero, 2 -> 1 */
	return __real_cacheflush(p, bytes, op);
}
