/* SPDX-License-Identifier: MIT
 *
 * killplayer: a stand-in for /mnt/sd/system/cores/frog2000-<core> that runs
 * the real player (same path + ".real", same arguments) and SIGKILLs it
 * after 6 seconds (qemu/s17_screen.py "kill"): no handler of the player
 * runs, so the screen mode it left is the launcher's to put right.
 * Marker: frog2000-test: killplayer killed=1 signal=9
 * With a file <player>.choice on the card it does not kill: it writes
 * round 4's /system/frogos-screen-choice (mode=smooth, which the launcher
 * of today deletes at its start) and becomes the real player, so that the
 * round-4 player asks nothing ("trace").
 */
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <sys/wait.h>
#include "tg.h"

int main(int argc, char **argv)
{
	static char path[256];
	static const char choice[] = "mode=smooth rev=1 why=kept\n";
	int st = 0, fd;
	pid_t pid;

	(void)argc;
	snprintf(path, sizeof(path), "%s.choice", argv[0]);
	if (access(path, F_OK) == 0) {
		fd = open("/mnt/sd/system/frogos-screen-choice", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
		if (fd < 0 || write(fd, choice, sizeof(choice) - 1) != (ssize_t)sizeof(choice) - 1 || close(fd))
			return 3;
		snprintf(path, sizeof(path), "%s.real", argv[0]);
		execv(path, argv);
		return 127;
	}
	snprintf(path, sizeof(path), "%s.real", argv[0]);
	pid = vfork();
	if (pid == 0) {
		execv(path, argv);
		_exit(127);
	}
	if (pid < 0)
		return 2;
	sleep(6);
	kill(pid, SIGKILL);
	waitpid(pid, &st, 0);
	tg_mark("killplayer killed=1 signal=%d", WIFSIGNALED(st) ? WTERMSIG(st) : 0);
	return 0;
}
