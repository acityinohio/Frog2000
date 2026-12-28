/* SPDX-License-Identifier: MIT
 *
 * sigprobe: does the kernel deliver signals to this process?
 *
 * The frog2k NOMMU kernel decides "returning to userspace" (and so whether
 * pending signals are handled) by user_mode(regs): KU_USER in Status, or
 * EPC inside 0x84000000-0x87ffffff (arch/mips/include/asm/ptrace.h,
 * arch/mips/kernel/entry.S, CONFIG_MIPS_SF2000 && !CONFIG_MMU).  Userspace
 * runs in kernel mode, so only the EPC window counts, and a static-PIE
 * program is loaded wherever vm_mmap puts it (fs/binfmt_elf_nommu.c).
 *
 * Run as a stand-in for /usr/bin/frog2000-launcher it reports, for itself
 * and for N children (vfork + execve of itself with --child):
 *   frog2000-test: sigprobe self text=<addr> window=<0|1> alarm=<0|1> eintr=<n>
 *   frog2000-test: sigprobe child=<k> pid=<p> text=<addr> window=<0|1>
 *                sigterm_ignored killed_by_sigkill=<0|1> after_ms=<ms>
 *   frog2000-test: sigprobe done
 * then idles.  A child that is not killed is left running (it spins with
 * SIGKILL pending), so each child is started only after the previous one
 * was handled.
 */
#include <signal.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "tg.h"

static volatile sig_atomic_t got_alarm;

static void on_alarm(int sig)
{
	(void)sig;
	got_alarm = 1;
}

static int in_window(const void *p)
{
	return ((uintptr_t)p & 0xfc000000u) == 0x84000000u;
}

static int child(void)
{
	signal(SIGTERM, SIG_IGN);
	tg_mark("sigprobe child pid=%d text=%p window=%d", (int)getpid(), (void *)child,
		in_window((void *)child));
	for (;;)
		tg_sleep_ms(50);
	return 0;
}

static __attribute__((noinline)) pid_t spawn_child(void)
{
	char *const av[] = { "/usr/bin/frog2000-launcher", "--child", NULL };
	char *const ev[] = { NULL };
	pid_t pid = vfork();

	if (pid == 0) {
		execve(av[0], av, ev);
		_exit(127);
	}
	return pid;
}

int main(int argc, char **argv)
{
	struct sigaction sa;
	unsigned eintr = 0;

	if (argc > 1 && !strcmp(argv[1], "--child"))
		return child();
	memset(&sa, 0, sizeof sa);
	sa.sa_handler = on_alarm;
	sigaction(SIGALRM, &sa, NULL);
	alarm(1);
	uint64_t t0 = tg_now_ms();
	while (!got_alarm && tg_now_ms() - t0 < 3000u) {
		struct timespec d = { 0, 50000000L };

		if (nanosleep(&d, NULL) < 0 && errno == EINTR)
			eintr++;
		if (eintr > 100000u)
			break;
	}
	tg_mark("sigprobe self pid=%d text=%p window=%d alarm=%d eintr=%u", (int)getpid(),
		(void *)main, in_window((void *)main), (int)got_alarm, eintr);
	for (int k = 1; k <= 4; k++) {
		pid_t pid = spawn_child();
		int st = 0, killed = 0;
		uint64_t t1;

		tg_sleep_ms(300);
		kill(pid, SIGTERM);
		tg_sleep_ms(200);
		kill(pid, SIGKILL);
		t1 = tg_now_ms();
		while (tg_now_ms() - t1 < 3000u) {
			if (waitpid(pid, &st, WNOHANG) == pid) {
				killed = WIFSIGNALED(st) && WTERMSIG(st) == SIGKILL;
				break;
			}
			tg_sleep_ms(20);
		}
		tg_mark("sigprobe child=%d pid=%d sigterm_ignored killed_by_sigkill=%d after_ms=%llu",
			k, (int)pid, killed, (unsigned long long)(tg_now_ms() - t1));
		if (!killed)
			break;
	}
	tg_mark("sigprobe done");
	for (;;)
		pause();
}
