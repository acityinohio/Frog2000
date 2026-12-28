/* SPDX-License-Identifier: MIT
 *
 * clock: prints the guest's clocks for the -fixed-realtime and -step-clock
 * checks.
 *   time=T gettimeofday=S.U realtime=S coarse=S monotonic_ok=0|1
 *   mono0=S.N mono1=S.N reads=R
 * monotonic_ok: CLOCK_MONOTONIC advances across a short busy loop (it must
 * not be pinned, frogbench times frames with it).  mono0/mono1: the first
 * and last CLOCK_MONOTONIC reads around a loop that waits 2 ms, R reads in
 * the loop (with -step-clock NS: mono0=1.000000000 and mono1 = mono0 +
 * R*NS on every run).
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

int main(void)
{
	struct timeval tv;
	struct timespec rt, co, m0, m1;
	long reads = 0;
	time_t t = time(NULL);
	gettimeofday(&tv, NULL);
	clock_gettime(CLOCK_REALTIME, &rt);
	clock_gettime(CLOCK_REALTIME_COARSE, &co);
	clock_gettime(CLOCK_MONOTONIC, &m0);
	do {
		clock_gettime(CLOCK_MONOTONIC, &m1);
		reads++;
	} while (m1.tv_sec == m0.tv_sec && m1.tv_nsec - m0.tv_nsec < 2000000);
	printf("time=%lld gettimeofday=%lld.%06ld realtime=%lld coarse=%lld monotonic_ok=%d\n",
	       (long long)t, (long long)tv.tv_sec, (long)tv.tv_usec, (long long)rt.tv_sec,
	       (long long)co.tv_sec, m1.tv_sec > m0.tv_sec || m1.tv_nsec > m0.tv_nsec);
	printf("mono0=%lld.%09ld mono1=%lld.%09ld reads=%ld\n", (long long)m0.tv_sec, m0.tv_nsec,
	       (long long)m1.tv_sec, m1.tv_nsec, reads);
	return 0;
}
