// SPDX-License-Identifier: MIT
/*
 * stray: does anything write into memory that belongs to a program?
 * Launcher stand-in for the image gate "stray" (os/patches/0015), also a job
 * for a console: "tool:stray - 60" in a list of the benchmark.
 *
 * There is no MMU, so a kernel or a program that writes to a wrong address
 * hits whatever is there.  This program takes nearly all free memory in
 * blocks of 64 KiB, writes a different word everywhere, makes system calls
 * for some seconds (argument, default 2), and looks at every word again.
 *
 * Physical page 0x00401000 has to be among the blocks ("aim=1"): until
 * patch 0015 the breadcrumbs of the system call path went there when an
 * interrupt came between two of their instructions.
 *
 * Markers: "frog2000-test: stray ready|worked|at|done ...".
 */
#include <stdlib.h>
#include <sys/mman.h>

#include "../guest/tg.h"

#define BLOCK   0x10000u
#define KEEP_KB 6144u		/* left for the kernel */
#define AIM     0x80401000u
#define SHOW    16

static uint32_t *block[2048];

static unsigned free_kb(void)
{
	char b[256];
	int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
	ssize_t n = fd < 0 ? -1 : read(fd, b, sizeof b - 1);
	const char *p;

	if (fd >= 0)
		close(fd);
	b[n > 0 ? n : 0] = 0;
	p = strstr(b, "MemFree:");
	return p ? (unsigned)strtoul(p + 8, NULL, 10) : 0;
}

static uint32_t word(const uint32_t *p)	/* no two places hold the same, and none a small number */
{
	return (uint32_t)(uintptr_t)p * 2654435761u ^ 0x5a5a0000u;
}

int main(int argc, char **argv)
{
	unsigned seconds = argc > 1 ? (unsigned)strtoul(argv[1], NULL, 10) : 2, n = 0, calls = 0, wrong = 0;
	int null = open("/dev/null", O_WRONLY | O_CLOEXEC), drop = open("/proc/sys/vm/drop_caches", O_WRONLY | O_CLOEXEC), aim = 0;
	uint64_t t0;

	if (drop >= 0) {	/* files that stay in memory may hold the page */
		(void)write(drop, "3", 1);
		close(drop);
	}
	while (n < sizeof block / sizeof *block && free_kb() > KEEP_KB) {
		uint32_t *p = mmap(NULL, BLOCK, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);

		if (p == MAP_FAILED)
			break;
		for (unsigned i = 0; i < BLOCK / 4; i++)
			p[i] = word(p + i);
		if (AIM - (uint32_t)(uintptr_t)p < BLOCK)
			aim = 1;
		block[n++] = p;
	}
	tg_mark("stray ready mb=%u aim=%d", n / 16, aim);

	/* What the console did when it was seen: one byte written, so 1 comes back. */
	for (t0 = tg_now_ms(); tg_now_ms() - t0 < seconds * 1000ull; calls += 64)
		for (int i = 0; i < 64; i++)
			if (write(null, "", 1) != 1)
				wrong++;
	tg_mark("stray worked calls=%u", calls);

	for (unsigned b = 0; b < n; b++)
		for (uint32_t *p = block[b]; p < block[b] + BLOCK / 4; p++)
			if (*(volatile uint32_t *)p != word(p) && wrong++ < SHOW)
				tg_mark("stray at=%08x is=%08x", (unsigned)(uintptr_t)p, (unsigned)*p);
	tg_mark("stray done mb=%u aim=%d calls=%u wrong=%u", n / 16, aim, calls, wrong);
	if (argc > 1)
		return wrong || !aim;
	for (;;)		/* as the launcher: init would start it again */
		tg_sleep_ms(1000);
}
