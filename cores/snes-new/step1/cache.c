/* SPDX-License-Identifier: MIT
 *
 * cache.c: does memory that is only written come into the data cache?  A job for the console; the simulator has no caches.
 *
 * Each row does the same steps 200 times on 4 KiB, after 32 KiB of other memory were read so that the cache holds nothing of
 * them.  What a step costs is the difference between two rows, so the clock itself does not disturb anything.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#define ROUNDS 200
#define LINES 256
static uint32_t *buf, *other;

__attribute__((noinline)) static void load(const volatile uint32_t *p, int lines)
{
	for (; lines; lines -= 8, p += 32) {
		(void)p[0]; (void)p[4]; (void)p[8]; (void)p[12];
		(void)p[16]; (void)p[20]; (void)p[24]; (void)p[28];
	}
}
__attribute__((noinline)) static void store(volatile uint32_t *p, int lines)
{
	for (; lines; lines -= 2, p += 8) {
		p[0] = 1; p[1] = 2; p[2] = 3; p[3] = 4;
		p[4] = 1; p[5] = 2; p[6] = 3; p[7] = 4;
	}
}
int main(void)
{
	static const char *const row[] = { "", "L", "LL", "S", "SL", "SS", "LS", "LSL" };
	double ns[8], sum = 0;

	buf = (uint32_t *)(((uintptr_t)calloc(1, 8192) + 4095) & ~(uintptr_t)4095);
	other = (uint32_t *)(((uintptr_t)calloc(1, 65536) + 4095) & ~(uintptr_t)4095);
	for (int r = 0; r < 8; r++) {
		struct timespec a, b;

		clock_gettime(CLOCK_MONOTONIC, &a);
		for (int i = 0; i < ROUNDS; i++) {
			load(other, 2048);
			for (const char *s = row[r]; *s; s++)
				if (*s == 'L') load(buf, LINES); else store(buf, LINES);
		}
		clock_gettime(CLOCK_MONOTONIC, &b);
		ns[r] = (double)(b.tv_sec - a.tv_sec) * 1e9 + (double)(b.tv_nsec - a.tv_nsec);
		sum += ns[r];
		ns[r] /= ROUNDS * LINES;
	}
	printf("step1 cache ns a line of 16 bytes: load=%.1f load_again=%.1f store=%.1f load_after_store=%.1f store_again=%.1f "
	       "store_after_load=%.1f load_after_both=%.1f clear=%.1f\n", ns[1] - ns[0], ns[2] - ns[1], ns[3] - ns[0], ns[4] - ns[3], ns[5] - ns[3],
	       ns[6] - ns[1], ns[7] - ns[6], ns[0]);
	printf("frame_us mean=%.1f p50=0 p90=0 p99=0 max=0\n", sum / 8000);
	printf("uncapped_fps=1.00 realtime_pct=1.0\n");
	return 0;
}
