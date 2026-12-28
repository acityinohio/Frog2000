/* SPDX-License-Identifier: MIT
 *
 * exitcode-driver: test stand-in for /usr/bin/frog2000-launcher, used by
 * docs/design.md §9.4 scenario 9 while the real launcher does not exist yet.
 *
 * It runs every line of /mnt/sd/system/test-plan.txt
 *     <system> <core> <rom path> <key>
 * through the launch protocol of docs/design.md §5.3 step 4 (vfork + execve of
 * /mnt/sd/system/cores/frog2000-<core> --system= --rom= --key= --name=
 * --batt=; the child calls _exit(127) if execve fails), waits with
 * waitpid and maps the status through the frog_sys.h table, printing the
 * launcher's markers plus the toast text:
 *     frog2000: launch sys=<id> core=<core> rom="<path>"
 *     frog2000: player exit status=<n>        (or signal=<s>)
 *     frog2000-test: toast key=<key> text="<toast>"
 * then idles (so frog2000-init does not relaunch it).
 * -DMUTANT_TABLE builds a mutant whose table lacks the 127 row (a missing
 * player would show "The emulator crashed"); the scenario must FAIL on it.
 */
#include <signal.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "tg.h"

#define PLAN "/mnt/sd/system/test-plan.txt"

/* frog_sys.h player exit table (FROG_EXIT_*). */
static const char *toast_for(int status)
{
	if (WIFSIGNALED(status))
		return "The emulator crashed";
	if (!WIFEXITED(status))
		return "The emulator crashed";
	switch (WEXITSTATUS(status)) {
	case 0: return "";
	case 2: return "Could not load this game";
	case 3: return "Emulator failed to start";
	case 4: return "The game stopped responding";
#ifndef MUTANT_TABLE
	case 127: return "Emulator missing";
#endif
	default: return "The emulator crashed";
	}
}

/* vfork + execve as the launcher does; returns the waitpid status or -1. */
static __attribute__((noinline)) int run_player(const char *exe, char *const av[])
{
	char *const ev[] = { NULL };
	int status = 0;
	pid_t pid = vfork();

	if (pid == 0) {
		execve(exe, av, ev);
		_exit(127);
	}
	if (pid < 0 || waitpid(pid, &status, 0) != pid)
		return -1;
	return status;
}

int main(void)
{
	char line[600];
	struct stat st;
	uint64_t t0 = tg_now_ms();
	int n = 0;

	tg_mark("exitcode-driver start pid=%d text=%p", (int)getpid(), (void *)main);
	while (stat(PLAN, &st) != 0 && tg_now_ms() - t0 < 20000u)
		tg_sleep_ms(50);
	int pfd = open(PLAN, O_RDONLY | O_CLOEXEC);
	FILE *f = pfd >= 0 ? fdopen(pfd, "r") : NULL;
	if (!f) {
		tg_mark("exitcode-driver no plan %s errno=%d", PLAN, errno);
		for (;;)
			pause();
	}
	while (fgets(line, sizeof line, f)) {
		char sys[32], core[64], rom[400], key[128];

		if (line[0] == '#' || sscanf(line, "%31s %63s %399s %127s", sys, core, rom, key) != 4)
			continue;
		char exe[160], a_sys[48], a_rom[420], a_key[140], a_name[140];
		snprintf(exe, sizeof exe, "/mnt/sd/system/cores/frog2000-%s", core);
		snprintf(a_sys, sizeof a_sys, "--system=%s", sys);
		snprintf(a_rom, sizeof a_rom, "--rom=%s", rom);
		snprintf(a_key, sizeof a_key, "--key=%s", key);
		snprintf(a_name, sizeof a_name, "--name=%s", key);
		char *const av[] = { exe, a_sys, a_rom, a_key, a_name, "--batt=0", NULL };

		tg_product_mark("launch sys=%s core=%s rom=\"%s\"", sys, core, rom);
		int status = run_player(exe, av);
		if (status < 0) {
			tg_mark("exitcode-driver vfork/waitpid failed errno=%d", errno);
			continue;
		}
		if (WIFSIGNALED(status))
			tg_product_mark("player exit signal=%d", WTERMSIG(status));
		else
			tg_product_mark("player exit status=%d", WEXITSTATUS(status));
		tg_mark("toast key=%s text=\"%s\"", key, toast_for(status));
		n++;
	}
	fclose(f);
	tg_mark("exitcode-driver done cases=%d", n);
	for (;;)
		pause();
}
