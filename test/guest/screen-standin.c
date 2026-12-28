/* SPDX-License-Identifier: MIT
 *
 * screen-standin: replaces /usr/sbin/sf2000-screen in a test image for
 * docs/design.md §9.4 scenario 10 (watchdog hand-off, review hw1/arch1).
 *
 * It does what the real screen does to WDT0 at guarded panel init (arms
 * the 8 s runtime watchdog exactly as sf2000-screen.c
 * runtime_watchdog_arm()), publishes /run/sf2000-screen-ready, then ignores
 * SIGTERM and never pets or disarms the watchdog.  frog2000-init must disarm
 * WDT0 around its SIGTERM/SIGKILL stop, so the board must not reset.
 *
 * Before publishing ready it vfork+execs itself as "--helper": a process
 * that outlives the screen (it is reparented to PID 1 when frog2000-init
 * kills the screen) and then prints "frog2000-test: tick" lines every 5 s of
 * guest time for 90 s, so the harness can measure 30 s of guest time after
 * the hand-off independently of the launcher.
 *
 * Built with -DSTANDIN_TERM_PET ("screen-standin-termpet") it models a
 * screen whose SIGTERM path keeps the runtime watchdog alive: from the
 * moment SIGTERM arrives it re-arms WDT0 (8 s) every 50 ms and still never
 * exits, until frog2000-init's SIGKILL.  The watchdog is then armed at the
 * instant the screen dies, so only frog2000-init's disarm after the reap
 * (docs/design.md §3.2 step 6, "after the reap, whichever way screen ended") keeps
 * the board from resetting 8 s later.  The plain stand-in cannot tell that
 * disarm apart from the one before SIGTERM; this one can.
 *
 * Built with -DSTANDIN_REARM it is a mutant for the mutation check: the
 * helper also re-arms WDT0 (8 s) one second after the screen has gone.
 * That models a watchdog left armed after the hand-off; the scenario must
 * then see the reset and FAIL.  The mutant build also adds
 * -DSTANDIN_EXIT_ON_STOP (exit when the stop request appears, as the real
 * screen does) so the hand-off completes and the reset is what the check
 * sees, whatever the kernel does with SIGKILL (see sigprobe.c).
 */
#include <signal.h>
#include <stdlib.h>
#include <sys/types.h>
#include <sys/wait.h>
#include "tg.h"

#define STOP_REQUEST "/run/sf2000-screen-stop-request"

#ifdef STANDIN_TERM_PET
static volatile sig_atomic_t got_term;

static void on_term(int sig)
{
	(void)sig;
	got_term = 1;
	tg_wdt_arm_8s();        /* at once, then every 50 ms from the loop */
}
#endif

/* First line of a small /proc file, or "?" (diagnostics only). */
static void tg_read_line(const char *path, char *buf, size_t n)
{
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t r = fd >= 0 ? read(fd, buf, n - 1) : -1;

	if (fd >= 0)
		close(fd);
	if (r <= 0) {
		snprintf(buf, n, "?");
		return;
	}
	buf[r] = 0;
	buf[strcspn(buf, "\n")] = 0;
}

/* State and signal masks from /proc/<pid>/status (diagnostics only). */
static void tg_status_sig(const char *path)
{
	char buf[1024], out[300];
	int fd = open(path, O_RDONLY | O_CLOEXEC);
	ssize_t r = fd >= 0 ? read(fd, buf, sizeof buf - 1) : -1;
	size_t o = 0;

	if (fd >= 0)
		close(fd);
	if (r <= 0)
		return;
	buf[r] = 0;
	for (char *l = strtok(buf, "\n"); l; l = strtok(NULL, "\n"))
		if (!strncmp(l, "State", 5) || !strncmp(l, "Sig", 3) || !strncmp(l, "ShdPnd", 6))
			o += (size_t)snprintf(out + o, o < sizeof out ? sizeof out - o : 0, "%s; ", l);
	if (o >= sizeof out)
		out[sizeof out - 1] = 0;
	tg_mark("diag %s: %s", path, out);
}

static int helper(void)
{
	pid_t parent = getppid();
	uint64_t t0 = tg_now_ms(), gone;

	signal(SIGTERM, SIG_IGN);
	tg_mark("screen-standin helper pid=%d parent=%d", (int)getpid(), (int)parent);
	uint64_t next_note = t0 + 2000u;
	char parent_stat[32];

	char parent_status[32];

	snprintf(parent_stat, sizeof parent_stat, "/proc/%d/stat", (int)parent);
	snprintf(parent_status, sizeof parent_status, "/proc/%d/status", (int)parent);

	while (getppid() == parent && tg_now_ms() - t0 < 120000u) {
		tg_sleep_ms(20);
		if (tg_now_ms() >= next_note) {
			char st1[96], wc1[48], sts[300];

			tg_read_line("/proc/1/stat", st1, sizeof st1);
			tg_read_line("/proc/1/wchan", wc1, sizeof wc1);
			tg_read_line(parent_stat, sts, sizeof sts);
			tg_status_sig("/proc/1/status");
			tg_status_sig(parent_status);
			tg_mark("screen-standin helper: screen pid %d still alive at %llu ms; "
				"pid1 stat=\"%s\" wchan=%s; screen stat=\"%s\"",
				(int)parent, (unsigned long long)(tg_now_ms() - t0), st1, wc1, sts);
			next_note += 2000u;
		}
	}
	gone = tg_now_ms();
	tg_mark("screen-standin helper: screen gone after %llu ms (new parent %d)",
		(unsigned long long)(gone - t0), (int)getppid());
#ifdef STANDIN_REARM
	tg_sleep_ms(1000);
	tg_wdt_arm_8s();
	tg_mark("MUTANT helper re-armed WDT0 (8 s) after the screen died");
#endif
	for (unsigned k = 1; k <= 18; k++) {
		uint64_t due = gone + 5000u * k;

		while (tg_now_ms() < due)
			tg_sleep_ms(100);
		tg_mark("tick n=%u since_gone_ms=%llu", k, (unsigned long long)(tg_now_ms() - gone));
	}
	tg_mark("tick done");
	for (;;)
		pause();
	return 0;
}

static __attribute__((noinline)) pid_t spawn_helper(void)
{
	char *const av[] = { "/usr/sbin/sf2000-screen", "--helper", NULL };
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
	(void)argc;
	(void)argv;
	if (argc > 1 && !strcmp(argv[1], "--helper"))
		return helper();
#ifdef STANDIN_TERM_PET
	signal(SIGTERM, on_term);
#else
	signal(SIGTERM, SIG_IGN);
#endif
	tg_mark("screen-standin start pid=%d ppid=%d text=%p libc=%p stack=%p", (int)getpid(),
		(int)getppid(), (void *)main, (void *)nanosleep, (void *)&argc);
	tg_wdt_arm_8s();
	tg_mark("screen-standin wdt armed count=0xffe64035 conf=0x26 (8 s)");
	tg_mark("screen-standin spawned helper pid=%d%s", (int)spawn_helper(),
#ifdef STANDIN_REARM
		" (MUTANT: re-arms WDT0 after the hand-off)"
#else
		""
#endif
	);
	tg_publish("/run/sf2000-screen-ready", "ready\n");
#ifdef STANDIN_TERM_PET
	tg_mark("screen-standin ready published; on SIGTERM: re-arm WDT0 every 50 ms until killed");
#else
	tg_mark("screen-standin ready published; ignoring SIGTERM, never petting WDT0");
#endif
	int seen = 0;
	for (;;) {
#ifdef STANDIN_TERM_PET
		if (got_term) {
			if (got_term == 1) {
				got_term = 2;
				tg_mark("screen-standin SIGTERM: re-arming WDT0 every 50 ms until killed");
			}
			tg_wdt_arm_8s();
			tg_sleep_ms(50);
			continue;
		}
#endif
		tg_sleep_ms(100);
		if (!seen && access(STOP_REQUEST, F_OK) == 0) {
			seen = 1;
#ifdef STANDIN_EXIT_ON_STOP
			tg_mark("screen-standin stop request seen; exiting (mutant build)");
			_exit(0);
#else
			tg_mark("screen-standin stop request seen; ignoring it");
#endif
		}
	}
}
