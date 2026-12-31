/* SPDX-License-Identifier: MIT
 *
 * jit: exercises the icoh plugin (plugins/icoh.c) the way a dynarec does.
 *
 *   jit flush       writes "li v0, 42; jr ra; nop" into an RWX buffer,
 *                   cacheflushes it, calls it: no violation
 *   jit noflush     the same without the cacheflush: violations, written by
 *                   emit() (the store in this program)
 *   jit patch       flushes, calls, rewrites the immediate in place without
 *                   a second flush, calls again: violation on the patched word
 *   jit forbidden   also writes (and flushes) a seb that is never executed:
 *                   forbidden_flushed=1, no violation
 *   jit mixup       the same with an ext and an instruction behind it that
 *                   the console's processor could give a wrong register
 *   jit mixuplate   that instruction comes later, with a flush of its own
 * Prints "jit MODE ret=N" (the routine's return values).
 */
#define _GNU_SOURCE			/* MAP_ANONYMOUS */
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

typedef int (*fn)(void);

static __attribute__((noinline)) void emit(volatile uint32_t *p, uint32_t w)
{
	*p = w;
}

int main(int argc, char **argv)
{
	const char *mode = argc > 1 ? argv[1] : "flush";
	volatile uint32_t *code = mmap(NULL, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
				       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (code == MAP_FAILED) {
		perror("mmap");
		return 1;
	}
	emit(&code[0], 0x2402002a);		/* li v0, 42 */
	emit(&code[1], 0x03e00008);		/* jr ra */
	emit(&code[2], 0x00000000);		/* nop */
	if (!strcmp(mode, "forbidden"))
		emit(&code[3], 0x7c021420);	/* seb v0, v0 (never executed) */
	if (!strncmp(mode, "mixup", 5)) {
		emit(&code[7], 0x7c824000);	/* ext v0, a0, 0, 9 (never executed) */
		if (strcmp(mode, "mixup"))
			__builtin___clear_cache((char *)code, (char *)(code + 8));
		emit(&code[8], 0x01001821);	/* addu v1, t0, zero: can get v0 for t0 */
	}
	if (!strcmp(mode, "mixuplate"))
		__builtin___clear_cache((char *)(code + 8), (char *)(code + 9));
	else if (strcmp(mode, "noflush"))
		__builtin___clear_cache((char *)code, (char *)(code + 9));
	int r1 = ((fn)(uintptr_t)code)(), r2 = r1;
	if (!strcmp(mode, "patch")) {
		emit(&code[0], 0x24020007);	/* li v0, 7: no flush */
		r2 = ((fn)(uintptr_t)code)();
	}
	printf("jit %s ret=%d,%d\n", mode, r1, r2);
	return 0;
}
