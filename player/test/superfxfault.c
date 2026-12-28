/* SPDX-License-Identifier: MIT
 *
 * superfxfault.c: breaks the Super FX translator's code as it is written,
 * for superfx_test.py (the crash latch, player/superfx.c).  Linked into the
 * qemu player with -Wl,--wrap=cacheflush.  SUPERFX_FAULT:
 *   self    the self-test's first word is an illegal instruction
 *   ill     a built block starts with an illegal instruction
 *   trap    ... with a break (SIGTRAP: the player's own handlers lack it)
 *   sp      ... loses the stack pointer, then faults
 *   loop    ... never ends
 * SUPERFX_STALL=1 (-Wl,--wrap=frog_ab_wait): once the broken block is in
 * place, the player's wait for its save writer never comes back (exit 99):
 * what a handler does after it is not done.
 */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int planted;
int __real_frog_ab_wait(void);
int __wrap_frog_ab_wait(void);

int __wrap_frog_ab_wait(void)
{
	if (planted && getenv("SUPERFX_STALL"))
		_exit(99);
	return __real_frog_ab_wait();
}

int __real_cacheflush(void *p, int bytes, int op);
int __wrap_cacheflush(void *p, int bytes, int op);

int __wrap_cacheflush(void *p, int bytes, int op)
{
	static uintptr_t lo, hi;        /* the translator's code area */
	static unsigned n;
	const char *v = getenv("SUPERFX_FAULT");
	uint32_t *w = p;
	uintptr_t a = (uintptr_t)p;
	int i;

	if (!lo && bytes == AREA && w[0] == 0x03e00008u && (w[1] >> 16) == 0x2402u) {
		lo = a;                 /* the self-test (AREA: GSU_JIT_CACHE, superfx_test.py): jr $ra; addiu $v0, $zero, 1 */
		hi = a + (uintptr_t)bytes;
	}
	if (v && lo && a >= lo && a < hi) {
		n++;
		if (!strcmp(v, "self") && n == 1)
			w[0] = 0xffffffffu;
		planted |= n == 3;
		if (n == 3)
			/* the first build: every word, the entries are anywhere in it */
			for (i = 0; i + 1 < bytes / 4; i += 2) {
				if (!strcmp(v, "ill"))
					w[i] = w[i + 1] = 0xffffffffu;
				else if (!strcmp(v, "trap"))
					w[i] = w[i + 1] = 0x0000000du;
				else if (!strcmp(v, "sp"))
					/* move $sp, $zero in every word, then the fault: whichever word is entered */
					w[i] = w[i + 1] = i + 4 < bytes / 4 ? 0x0000e825u : 0xffffffffu;
				else if (!strcmp(v, "loop"))
					w[i] = 0x1000ffffu, w[i + 1] = 0; /* b . */
			}
	}
	return __real_cacheflush(p, bytes, op);
}
