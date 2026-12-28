/* SPDX-License-Identifier: MIT
 *
 * superfx.c: the crash latch of the Super FX translator (superfx.h).
 *
 * The core asks for the translator's memory once, at the first reset of a
 * Super FX game, with a raw mmap2 through syscall() (cores/snes9x2005
 * patch 0026), and runs the interpreter when that fails.  The player is
 * linked with --wrap=syscall, so that request arrives here.  The core is
 * not changed.
 */
#define _GNU_SOURCE
#include "superfx.h"
#include "frog_log.h"
#include "frog_hw.h"
#include "frog_screen.h"
#include "frog_sys.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#define STR2(x) #x
#define STR(x) STR2(x)
#define VERSION "v=" STR(SUPERFX_LATCH_V)

#ifdef FROG_HOST                        /* as frog_screen.c */
#define SAFE_PATH FROG_SD "/.run-frog2000-safe"
#else
#define SAFE_PATH FROG_SCREEN_SAFE
#endif

extern const char *frogcore_stats(void) __attribute__((weak));

static volatile sig_atomic_t asked, granted;
static volatile uintptr_t map_lo;
static int latched;                     /* the translator stays off: 1 the file, 2 L+R at power-on */
static char latch_why[80];              /* the latch's first line, for the log */
static char handler_stack[16384] __attribute__((aligned(16)));

long __real_syscall(long n, long a, long b, long c, long d, long e, long f);
long __wrap_syscall(long n, long a, long b, long c, long d, long e, long f);

/* weak: the core's own failure test (cores/snes9x2005/test/gsujitfail.c)
 * brings another one */
__attribute__((weak)) long __wrap_syscall(long n, long a, long b, long c, long d, long e, long f)
{
	long r;

	if (n != __NR_mmap2 || !(c & PROT_EXEC))
		return __real_syscall(n, a, b, c, d, e, f);
	asked = 1;
	if (latched) {
		errno = ENOMEM;
		return -1;
	}
	r = __real_syscall(n, a, b, c, d, e, f);
	if (r != -1) {
		map_lo = (uintptr_t)r;
		granted = 1;
	}
	return r;
}

/* 1 when the latch counts: this version's, or a file that says nothing
 * (the power went while it was written). */
static int latch_read(void)
{
	char buf[128];
	int fd = open(SUPERFX_LATCH, O_RDONLY | O_CLOEXEC);
	ssize_t n;
	size_t i;

	if (fd < 0)
		return errno != ENOENT;
	n = read(fd, buf, sizeof(buf) - 1u);
	close(fd);
	if (n < 0)
		n = 0;
	buf[n] = 0;
	for (i = 0; i < sizeof(latch_why) - 1u && buf[i] >= ' ' && buf[i] < 127; i++)
		latch_why[i] = buf[i];
	latch_why[i] = 0;
	if (strncmp(buf, "v=", 2))
		return 1;
	i = sizeof(VERSION) - 1u;
	return !strncmp(buf, VERSION, i) && !(buf[i] >= '0' && buf[i] <= '9');
}

void superfx_start(void (*fault)(int, siginfo_t *, void *), void (*alarmed)(int))
{
	static const int sigs[] = { SIGILL, SIGBUS, SIGSEGV, SIGTRAP, SIGFPE };
	struct sigaction sa;
	stack_t st;
	unsigned i;

	latched = latch_read();
	if (!latched && access(SAFE_PATH, F_OK) == 0)
		latched = 2;
	memset(&st, 0, sizeof(st));
	st.ss_sp = handler_stack;
	st.ss_size = sizeof(handler_stack);
	if (sigaltstack(&st, NULL) < 0)
		frog_mark("superfx: no handler stack errno=%d", errno);
	memset(&sa, 0, sizeof(sa));
	sigemptyset(&sa.sa_mask);
	sa.sa_sigaction = fault;
	sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
	for (i = 0; i < sizeof(sigs) / sizeof(sigs[0]); i++)
		(void)sigaction(sigs[i], &sa, NULL);
	memset(&sa, 0, sizeof(sa));
	sigemptyset(&sa.sa_mask);
	sa.sa_handler = alarmed;
	sa.sa_flags = SA_RESTART | SA_ONSTACK;   /* as signal() sets it */
	(void)sigaction(SIGALRM, &sa, NULL);
	if (latched == 1)
		frog_mark("superfx: latch in force (%s): Super FX games on the interpreter", latch_why);
	else if (latched)
		frog_mark("superfx: safe start (L and R at power-on): Super FX games on the interpreter");
}

/* ---- in a signal handler ---- */

static char *put_s(char *p, const char *s)
{
	while (*s)
		*p++ = *s++;
	return p;
}

static char *put_hex(char *p, unsigned long v)
{
	int s;

	for (s = 28; s >= 0; s -= 4)
		*p++ = "0123456789abcdef"[(v >> s) & 15u];
	return p;
}

static int put_file(const char *path, int flags, const char *text, size_t n)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, 0644), ok;

	if (fd < 0)
		return -1;
	if ((flags & O_APPEND) && lseek(fd, 0, SEEK_END) > (off_t)FROG_LOG_CAP) {
		close(fd);
		return -1;
	}
	ok = frog_log_write(fd, text, n) == 0;
	close(fd);
	return ok ? 0 : -1;
}

void superfx_crash(int sig, unsigned long pc, int cutoff)
{
	static const char head[] = "superfx latch=set ";
	char buf[200], *p = buf, *why;

	if (!granted || cutoff)
		return;
	granted = 0;                    /* once, also if this faults itself */
	p = put_s(p, head);
	why = p;
	p = put_s(p, VERSION " why=");
	if (sig) {
		p = put_s(p, "sig");
		*p++ = (char)('0' + sig / 10 % 10);
		*p++ = (char)('0' + sig % 10);
	} else {
		p = put_s(p, "hang");
	}
	p = put_s(p, " pc=");
	p = put_hex(p, pc);
	p = put_s(p, " code=");
	p = put_hex(p, (unsigned long)map_lo);
	*p++ = '\n';
	(void)put_file(SUPERFX_LATCH, O_TRUNC, why, (size_t)(p - why));
	(void)put_file(FROG_SD "/system/frog2000-log.txt", O_APPEND, buf, (size_t)(p - buf));
}

/* ---- */

void superfx_end(int bench, int cutoff)
{
	static const char *const word[] = { "none", "in-force", "safe" };
	const char *stats = frogcore_stats ? frogcore_stats() : NULL;
	char line[FROG_LOG_LINE_MAX];

	if (!asked)
		return;                 /* not a Super FX game */
	snprintf(line, sizeof(line), "superfx translator=%s latch=%s%s%s%s core_stats %s",
		 granted ? "granted" : "refused", word[latched], latched == 1 ? " (" : "",
		 latched == 1 ? latch_why : "", latched == 1 ? ")" : "", stats ? stats : "-");
	if (bench)
		printf("superfx latch=%s\n", word[latched]);
	else if (!cutoff)
		(void)frog_log_append(line);
	frog_mark("%.200s", line);
}
