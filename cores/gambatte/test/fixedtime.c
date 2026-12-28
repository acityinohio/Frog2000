/* SPDX-License-Identifier: MIT
 * fixedtime.so: host LD_PRELOAD for qemu-user so RTC ROMs (std::time) are reproducible.
 * gcc -O2 -shared -fPIC -o fixedtime.so fixedtime.c -ldl; LD_PRELOAD=./fixedtime.so qemu-mipsel ... */
#define _GNU_SOURCE
#include <time.h>
#include <sys/time.h>
#include <dlfcn.h>
#define FIXED 1700000000
int clock_gettime(clockid_t c, struct timespec *ts) {
	static int (*real)(clockid_t, struct timespec *);
	if (c == CLOCK_REALTIME || c == CLOCK_REALTIME_COARSE) { ts->tv_sec = FIXED; ts->tv_nsec = 0; return 0; }
	if (!real) real = dlsym(RTLD_NEXT, "clock_gettime");
	return real(c, ts);
}
int gettimeofday(struct timeval *tv, void *tz) { (void)tz; if (tv) { tv->tv_sec = FIXED; tv->tv_usec = 0; } return 0; }
time_t time(time_t *t) { if (t) *t = FIXED; return FIXED; }
