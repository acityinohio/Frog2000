/* SPDX-License-Identifier: MIT
 *
 * player-standin: a stand-in for /mnt/sd/system/cores/frog2000-<core> used by
 * docs/design.md §9.4 scenario 9 (exit codes).  It logs the arguments it received
 * (the launch protocol of docs/design.md §5.3 step 4) and then ends according to
 * the ROM key:
 *   exit<N>  _exit(N)              (2, 3, 4, 129, 139, ...)
 *   kill<N>  kill(getpid(), N)     (9: killed by SIGKILL)
 *   segv     a store to address 0  (a crash: SIGSEGV / kernel fault path)
 *   anything else: _exit(0)
 * Marker: frog2000-test: player-standin pid=P system=S key=K rom="R" name="D" batt=B argc=N text=ADDR
 * (text = where the kernel loaded it: see sigprobe.c on signal delivery)
 */
#include <signal.h>
#include <stdlib.h>
#include "tg.h"

/* Not a constant, so the compiler cannot prove the store traps. */
volatile uintptr_t tg_zero;

static const char *arg_value(int argc, char **argv, const char *name)
{
	size_t n = strlen(name);

	for (int i = 1; i < argc; i++)
		if (!strncmp(argv[i], name, n))
			return argv[i] + n;
	return "";
}

int main(int argc, char **argv)
{
	const char *key = arg_value(argc, argv, "--key=");

	tg_mark("player-standin pid=%d system=%s key=%s rom=\"%s\" name=\"%s\" batt=%s argc=%d text=%p",
		(int)getpid(), arg_value(argc, argv, "--system="), key,
		arg_value(argc, argv, "--rom="), arg_value(argc, argv, "--name="),
		arg_value(argc, argv, "--batt="), argc, (void *)main);
	if (!strncmp(key, "exit", 4)) {
		int code = atoi(key + 4);

		tg_mark("player-standin key=%s exit %d", key, code);
		_exit(code);
	}
	if (!strcmp(key, "segv")) {
		tg_mark("player-standin key=%s store to address 0", key);
		*(volatile int *)(uintptr_t)tg_zero = 1;
		tg_sleep_ms(1000);
		_exit(98);
	}
	if (!strncmp(key, "kill", 4)) {
		int sig = atoi(key + 4);

		tg_mark("player-standin key=%s kill self with signal %d", key, sig);
		kill(getpid(), sig);
		tg_sleep_ms(1000);
		_exit(99);
	}
	tg_mark("player-standin key=%s exit 0", key);
	_exit(0);
}
