// SPDX-License-Identifier: MIT
/*
 * kfault: launcher stand-in for the Frog2000 image gate "kfault" (kernel
 * patch os/patches/0003: TLB exceptions on the SF2000 NOMMU port).
 * Installed as /usr/bin/frog2000-launcher in a test image only.
 *
 * Runner mode (no arguments): runs every case below in its own process
 * (vfork + execve of argv[0] with the case name), waits for it and
 * compares the wait status with the expected one:
 *   store0   store to address 0                      -> killed by SIGSEGV
 *   load0    load from address 0x10                  -> killed by SIGSEGV
 *   call0    call through a NULL function pointer    -> killed by SIGSEGV
 *   kseg2    store to 0xc0000000 (KSEG2, TLBS)       -> killed by SIGSEGV
 *   kseg3    load from 0xe0000000 (KSEG3, TLBL)      -> killed by SIGSEGV
 *   handler  SIGSEGV handler installed, store to 0x10: the handler checks
 *            si_signo, si_code == SEGV_MAPERR and si_addr == 0x10 and
 *            exits 128 + 11                          -> exit status 139
 *   uaccess  read() into 0x10, uname(0x20) and the raw clock_gettime
 *            syscall into 0x30 (raw, because uClibc-ng's wrapper converts
 *            from a local time64 buffer and would store to 0x30 itself):
 *            the kernel's uaccess fixups must return EFAULT -> exit status 0
 *   koops    calls the kernel's strlen(NULL) (address from
 *            /mnt/sd/test/kfault-strlen, taken from the image's
 *            System.map): a kernel-text fault with no fixup must oops,
 *            which kills the caller with SIGSEGV     -> killed by SIGSEGV,
 *            and the kernel log holds the oops with epc inside strlen
 * After the cases it sleeps 2 s and checks that CLOCK_MONOTONIC advanced
 * (the system is not frozen), prints the kernel's fault lines, then
 * idles so frog2000-init does not relaunch it.
 *
 * Markers: "frog2000: kfault <step> ..." at KERN_ERR (they reach the UART
 * whatever the console level).
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/klog.h>
#include <sys/syscall.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define STRLEN_ADDR_FILE "/mnt/sd/test/kfault-strlen"
#define STRLEN_SIZE      0x100u     /* generous upper bound for strlen() */

/* Not constants, so the compiler cannot prove the accesses trap. */
volatile uintptr_t kf_zero;

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000L);
}

__attribute__((format(printf, 1, 2)))
static void mark(const char *fmt, ...)
{
	char buf[400];
	int n = snprintf(buf, sizeof(buf), "<3>frog2000: kfault ");
	va_list ap;
	int fd;

	va_start(ap, fmt);
	n += vsnprintf(buf + n, sizeof(buf) - (size_t)n - 1, fmt, ap);
	va_end(ap);
	if (n > (int)sizeof(buf) - 2)
		n = (int)sizeof(buf) - 2;
	buf[n++] = '\n';
	fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		(void)!write(fd, buf, (size_t)n);
		close(fd);
	}
}

static unsigned long strlen_addr(void)
{
	char buf[32];
	int fd = open(STRLEN_ADDR_FILE, O_RDONLY | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return 0;
	n = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (n <= 0)
		return 0;
	buf[n] = 0;
	return strtoul(buf, NULL, 16);
}

/* ---- child cases ----------------------------------------------------------- */

static void on_segv(int sig, siginfo_t *si, void *uc)
{
	(void)uc;
	if (sig == SIGSEGV && si->si_signo == SIGSEGV && si->si_code == SEGV_MAPERR &&
	    (uintptr_t)si->si_addr == 0x10u)
		_exit(128 + sig);
	_exit(100);
}

static int efault(const char *what, long r)
{
	int e = errno;

	mark("uaccess call=%s ret=%ld errno=%d", what, r, r < 0 ? e : 0);
	return r == -1 && e == EFAULT;
}

static int run_case(const char *c)
{
	if (!strcmp(c, "store0")) {
		*(volatile int *)kf_zero = 1;
	} else if (!strcmp(c, "load0")) {
		(void)*(volatile int *)(kf_zero + 0x10u);
	} else if (!strcmp(c, "call0")) {
		void (*fn)(void) = (void (*)(void))kf_zero;

		fn();
	} else if (!strcmp(c, "kseg2")) {
		*(volatile int *)(kf_zero + 0xc0000000u) = 1;
	} else if (!strcmp(c, "kseg3")) {
		(void)*(volatile int *)(kf_zero + 0xe0000000u);
	} else if (!strcmp(c, "handler")) {
		struct sigaction sa;

		memset(&sa, 0, sizeof(sa));
		sa.sa_sigaction = on_segv;
		sa.sa_flags = SA_SIGINFO;
		sigemptyset(&sa.sa_mask);
		if (sigaction(SIGSEGV, &sa, NULL) != 0)
			return 101;
		*(volatile int *)(kf_zero + 0x10u) = 1;
	} else if (!strcmp(c, "uaccess")) {
		int p[2], ok = 0;

		if (pipe(p) != 0 || write(p[1], "frog", 4) != 4)
			return 102;
		ok += efault("read", (long)read(p[0], (void *)(kf_zero + 0x10u), 4));
		ok += efault("uname", (long)uname((struct utsname *)(kf_zero + 0x20u)));
		ok += efault("clock_gettime",
			     syscall(SYS_clock_gettime, CLOCK_MONOTONIC, (void *)(kf_zero + 0x30u)));
		return ok == 3 ? 0 : 103;
	} else if (!strcmp(c, "koops")) {
		unsigned long a = strlen_addr();
		size_t (*kstrlen)(const char *) = (size_t (*)(const char *))a;

		if (!a)
			return 104;
		mark("koops calling kernel strlen=0x%08lx with NULL", a);
		return (int)kstrlen((const char *)kf_zero);
	} else {
		return 105;
	}
	/* The faulting cases never get here. */
	return 99;
}

/* ---- runner ---------------------------------------------------------------- */

struct kcase {
	const char *name;
	int signal;     /* expected terminating signal, or 0 */
	int status;     /* expected exit status when signal == 0 */
};

static const struct kcase cases[] = {
	{ "store0", SIGSEGV, 0 },
	{ "load0", SIGSEGV, 0 },
	{ "call0", SIGSEGV, 0 },
	{ "kseg2", SIGSEGV, 0 },
	{ "kseg3", SIGSEGV, 0 },
	{ "handler", 0, 128 + SIGSEGV },
	{ "uaccess", 0, 0 },
	{ "koops", SIGSEGV, 0 },
};

static char klog[65536];

/* Prints the kernel's fault lines; checks the oops of the koops case. */
static int scan_klog(unsigned long kstrlen)
{
	int n = klogctl(3, klog, (int)sizeof(klog) - 1);
	char *line, *save = NULL;
	int oops = 0, epc_ok = 0, segv_lines = 0;

	if (n < 0) {
		mark("klog error errno=%d", errno);
		return 0;
	}
	klog[n] = 0;
	for (line = strtok_r(klog, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
		const char *p;

		if (strstr(line, "sending SIGSEGV") || strstr(line, "epc = ")) {
			segv_lines++;
			mark("klog %s", line);
		}
		if ((p = strstr(line, "Unable to handle kernel paging request")) != NULL) {
			const char *e = strstr(line, "epc == ");
			unsigned long epc = e ? strtoul(e + 7, NULL, 16) : 0;

			oops++;
			epc_ok = kstrlen && epc >= kstrlen && epc < kstrlen + STRLEN_SIZE;
			mark("klog %s", line);
			mark("koops-epc epc=0x%08lx strlen=0x%08lx inside=%d", epc, kstrlen, epc_ok);
		}
		if (strstr(line, "Oops[#"))
			mark("klog %s", line);
	}
	mark("klog sigsegv_lines=%d oops_lines=%d", segv_lines, oops);
	return oops == 1 && epc_ok;
}

/* vfork + execve of this program with the case name; the wait status,
 * or -1.  Separate and noinline so no local of main() lives across vfork. */
static __attribute__((noinline)) int spawn_case(char *self, const char *name, pid_t *pidp)
{
	char *const av[] = { self, (char *)name, NULL };
	char *const envp[] = { NULL };
	int st = 0;
	pid_t pid = vfork();

	if (pid == 0) {
		execve(self, av, envp);
		_exit(127);
	}
	*pidp = pid;
	if (pid < 0 || waitpid(pid, &st, 0) != pid)
		return -1;
	return st;
}

int main(int argc, char **argv)
{
	unsigned i, pass = 0, fail = 0;
	uint32_t t0, t1;
	int oops_ok;

	if (argc >= 2)
		return run_case(argv[1]);

	mark("start pid=%d text=%p cases=%u", (int)getpid(), (void *)main,
	     (unsigned)(sizeof(cases) / sizeof(cases[0])));
	for (i = 0; i < sizeof(cases) / sizeof(cases[0]); i++) {
		const struct kcase *k = &cases[i];
		int ok;
		uint32_t t = now_ms();
		pid_t pid = 0;
		int st = spawn_case(argv[0], k->name, &pid);

		if (st < 0) {
			mark("case=%s spawn-failed errno=%d", k->name, errno);
			fail++;
			continue;
		}
		if (k->signal)
			ok = WIFSIGNALED(st) && WTERMSIG(st) == k->signal;
		else
			ok = WIFEXITED(st) && WEXITSTATUS(st) == k->status;
		if (WIFSIGNALED(st))
			mark("case=%s pid=%d got=signal:%d want=%s:%d ok=%d ms=%lu", k->name, (int)pid,
			     WTERMSIG(st), k->signal ? "signal" : "status",
			     k->signal ? k->signal : k->status, ok, (unsigned long)(now_ms() - t));
		else
			mark("case=%s pid=%d got=status:%d want=%s:%d ok=%d ms=%lu", k->name, (int)pid,
			     WIFEXITED(st) ? WEXITSTATUS(st) : -1, k->signal ? "signal" : "status",
			     k->signal ? k->signal : k->status, ok, (unsigned long)(now_ms() - t));
		if (ok)
			pass++;
		else
			fail++;
	}
	oops_ok = scan_klog(strlen_addr());
	t0 = now_ms();
	sleep(2);
	t1 = now_ms();
	mark("alive slept_ms=%lu", (unsigned long)(t1 - t0));
	mark("done pass=%u fail=%u oops_ok=%d alive=%d", pass, fail, oops_ok, t1 - t0 >= 2000u);
	for (;;)
		pause();
}
