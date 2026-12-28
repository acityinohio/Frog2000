/* SPDX-License-Identifier: MIT
 *
 * standin.c: stand-in player (and frogbench-run) for the launcher's host
 * tests.  Installed as $FROG_SD/system/cores/frog2000-<core> and as
 * $FROG_SD/bench/bin/frogbench-run.
 *
 * Every run appends to $STANDIN_LOG (host tests), or, when STANDIN_LOG is
 * not set (the MIPS build run as a guest player in QEMU,
 * test/qemu_launcher.py), writes the same lines to /dev/kmsg as
 * "frog2000-test: standin <line>" and uses /tmp/frog2000 as STANDIN_TMP:
 *     run pid=<pid> argc=<n>
 *     argv[<i>]=<argument>          (one line each, verbatim)
 *     fds=<open descriptors>        (inherited: must be 0,1,2 only)
 *     tmp=<entries of $STANDIN_TMP>  (what an earlier run left: the
 *                                    launcher must have emptied it)
 *     end
 * then, when $STANDIN_TMP is set, leaves files behind in it (rom.bin and
 * core/scratch.sav: what a crashed player leaves in /tmp/frog2000), and ends
 * by the ROM key (--key=):
 *     exit<N>  exit status N        kill<N>  killed by signal N
 *     segv     a store to address 0  sleep<N>  sleep N ms, exit 0
 *     crashlauncher  SIGKILL to the parent (the launcher), exit 0: in QEMU
 *              frog2000-init then starts a new launcher (os_gates.py
 *              relaunch: no boot-splash hold on a relaunch)
 *     anything else: exit 0
 * Without --key (frogbench-run) it exits with $STANDIN_BENCH_EXIT (0).
 */
#define _GNU_SOURCE
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int kmsg_mode;

static void put(int fd, const char *s)
{
	size_t n = strlen(s);

	while (n) {
		ssize_t w = write(fd, s, n);

		if (w <= 0)
			return;
		s += w;
		n -= (size_t)w;
	}
}

static void list_dir(const char *dir, char *out, size_t n)
{
	DIR *d = dir ? opendir(dir) : NULL;
	struct dirent *e;
	size_t k = 0;

	out[0] = 0;
	if (!d) {
		snprintf(out, n, "%s", dir ? "(no dir)" : "");
		return;
	}
	while ((e = readdir(d)) && k < n) {
		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		k += (size_t)snprintf(out + k, n - k, "%s%s", k ? "," : "", e->d_name);
	}
	closedir(d);
}

static void leave_files(const char *dir)
{
	char p[1024];
	int fd;

	snprintf(p, sizeof(p), "%s/rom.bin", dir);
	fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		put(fd, "unzipped rom\n");
		close(fd);
	}
	snprintf(p, sizeof(p), "%s/core", dir);
	mkdir(p, 0755);
	snprintf(p, sizeof(p), "%s/core/scratch.sav", dir);
	fd = open(p, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		put(fd, "x\n");
		close(fd);
	}
}

int main(int argc, char **argv)
{
	const char *logp = getenv("STANDIN_LOG"), *tmp = getenv("STANDIN_TMP");

	if (!logp && !tmp) {
		/* guest player: the player's RAM folder (docs/design.md §2) */
		mkdir("/tmp/frog2000", 0755);
		tmp = "/tmp/frog2000";
	}
	const char *key = NULL;
	char buf[2048], fds[512], tmpls[512];
	int i, fd = -1;

	/* the open descriptors as inherited, before this program opens any */
	{
		DIR *d = opendir("/proc/self/fd");
		struct dirent *e;
		int self = d ? dirfd(d) : -1;
		size_t k = 0;

		fds[0] = 0;
		while (d && (e = readdir(d))) {
			if (e->d_name[0] == '.' || atoi(e->d_name) == self)
				continue;
			k += (size_t)snprintf(fds + k, sizeof(fds) - k, "%s%s", k ? "," : "", e->d_name);
			if (k >= sizeof(fds))
				break;
		}
		if (d)
			closedir(d);
	}
	list_dir(tmp, tmpls, sizeof(tmpls));
	for (i = 1; i < argc; i++)
		if (!strncmp(argv[i], "--key=", 6))
			key = argv[i] + 6;
	if (logp) {
		fd = open(logp, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
	} else {
		kmsg_mode = 1;
		fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	}
	if (fd >= 0) {
		/* kmsg: one record per line, "frog2000-test: standin <line>" */
		const char *pre = kmsg_mode ? "<6>frog2000-test: standin " : "";

		snprintf(buf, sizeof(buf), "%srun pid=%d argc=%d\n", pre, (int)getpid(), argc);
		put(fd, buf);
		for (i = 0; i < argc; i++) {
			snprintf(buf, sizeof(buf), "%sargv[%d]=%s\n", pre, i, argv[i]);
			put(fd, buf);
		}
		snprintf(buf, sizeof(buf), "%sfds=%s\n", pre, fds);
		put(fd, buf);
		snprintf(buf, sizeof(buf), "%stmp=%s\n", pre, tmpls);
		put(fd, buf);
		snprintf(buf, sizeof(buf), "%send\n", pre);
		put(fd, buf);
		close(fd);
	}
	if (tmp)
		leave_files(tmp);
	if (!key) {
		const char *e = getenv("STANDIN_BENCH_EXIT");

		return e ? atoi(e) : 0;
	}
	if (!strcmp(key, "crashlauncher")) {
		kill(getppid(), SIGKILL);
		return 0;
	}
	if (!strncmp(key, "exit", 4))
		return atoi(key + 4);
	if (!strncmp(key, "kill", 4)) {
		kill(getpid(), atoi(key + 4));
		pause();
	}
	if (!strncmp(key, "sleep", 5)) {
		struct timespec ts;
		long ms = atol(key + 5);

		ts.tv_sec = ms / 1000;
		ts.tv_nsec = (ms % 1000) * 1000000L;
		nanosleep(&ts, NULL);
		return 0;
	}
	if (!strcmp(key, "segv")) {
		signal(SIGSEGV, SIG_DFL);
		*(volatile int *)(uintptr_t)0 = 1;
	}
	return 0;
}
