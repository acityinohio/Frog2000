/* SPDX-License-Identifier: MIT
 *
 * console.h: the same two test pieces on a console, as jobs of the benchmark (console.sh builds them).
 *
 * Here pr_frame() notes the time instead of doing nothing.  Every scene is played six times: three times with
 * the caches as the last frame left them, three times with both emptied before each frame.  The benchmark
 * wants the two lines that report() prints at the end; the others go into the results file with them.
 * The model counts the same program: model.py runs it with tools/pr-cost.c and compares.
 */
#ifdef CONSOLE
#include <time.h>
#define PASSES 6
#define COLD(pass) ((pass) >= PASSES / 2)

static struct timespec when[1024];
static unsigned nwhen;

__attribute__((noinline)) void pr_frame(void)
{
	if (nwhen < sizeof when / sizeof *when)
		clock_gettime(CLOCK_MONOTONIC, &when[nwhen++]);
}
static long between(unsigned k)		/* from call k to call k + 1, in ns; no frame takes 2 s */
{
	return (when[k + 1].tv_sec - when[k].tv_sec) * 1000000000l + when[k + 1].tv_nsec - when[k].tv_nsec;
}
/* one pass is over: frame k lies between call first + k * step and the next one */
/* what was read from the card, to compare with the computer's copy */
static void file_sum(const char *name, const uint8_t *p, size_t n)
{
	uint32_t t[256], c = ~0u;

	for (uint32_t i = 0; i < 256; i++) {
		t[i] = i;
		for (int k = 0; k < 8; k++) t[i] = t[i] >> 1 ^ (t[i] & 1 ? 0xedb88320 : 0);
	}
	for (size_t i = 0; i < n; i++) c = c >> 8 ^ t[(c ^ p[i]) & 255];
	printf("step1 file=%s bytes=%lu crc=%08x at=%lx\n", name, (unsigned long)n, (unsigned)~c, (unsigned long)(uintptr_t)p);
}
static double cold_us;
static unsigned cold_frames;
static void report_pass(const char *piece, int pass, unsigned first, unsigned step, unsigned frames)
{
	printf("step1 piece=%s pass=%d caches=%s first=%u step=%u ns=", piece, pass, COLD(pass) ? "empty" : "warm", first, step);
	for (unsigned k = 0; k < frames; k++) {
		long t = between(first + k * step);

		printf("%s%ld", k ? "," : "", t);
		if (COLD(pass)) { cold_us += (double)t / 1000; cold_frames++; }
	}
	printf("\n");
}
static void report(void)
{
	double mean = cold_us / cold_frames;

	printf("frame_us mean=%.1f p50=0 p90=0 p99=0 max=0\n", mean);
	printf("uncapped_fps=%.2f realtime_pct=%.1f\n", 1e6 / mean, 1e8 / mean / 60.0988);
}
#else
__attribute__((noinline)) void pr_frame(void) { __asm__ volatile(""); }
#endif

/* 32 KiB of nothing and a return: running it empties the instruction cache */
static void (*wipe_code)(void);
static uint8_t *wipe_data;
static void wipe_init(void *(*aligned_)(size_t, size_t))
{
	uint32_t *c = aligned_(32768 + 4096, 4096);

	wipe_data = aligned_(32768, 4096);
	mprotect(c, 32768 + 4096, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that */
	memset(c, 0, 32768 + 8);
	c[8192] = 0x03e00008;		/* jr $31 */
	__builtin___clear_cache((char *)c, (char *)(c + 8194));
	wipe_code = (void (*)(void))(uintptr_t)c;
}
static void wipe(void)
{
	for (int i = 0; i < 32768; i += 16)
		*(volatile uint8_t *)(wipe_data + i);
	wipe_code();
}
