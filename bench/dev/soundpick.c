/* SPDX-License-Identifier: MIT
 *
 * soundpick: the Sound picker as a bench tool (bench/sound-picker.fbench,
 * job "tool:soundpick -"; docs/design.md 6.5 "Audio", README-bench.txt "Sound
 * picker").  The same picker as the pause menu's "Sound" row.
 *
 * A thin wrapper around frog_soundpick_run() (libfrog): it opens the
 * framebuffer and the pad, runs the picker on a stream of its own (the clip
 * plays at once) and prints "soundpick ..." lines that frogbench-run stores
 * with its results.  A keeps the configuration and level (the choice file
 * /mnt/sd/system/frogos-sound-choice, read by every game); B leaves it as it
 * was.
 *
 * Watchdog: alarm(12), re-armed every frame; its handler only calls
 * _exit() (the kernel driver stops a stream whose file is closed).
 */
#define _GNU_SOURCE
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_pad.h"
#include "frog_snd.h"
#include "frog_soundpick.h"

#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void on_alarm(int sig)
{
	(void)sig;
	_exit(3);
}

static void pet(void *ctx)
{
	(void)ctx;
	alarm(12);
}

static void log_line(void *ctx, const char *line)
{
	(void)ctx;
	printf("%s\n", line);
	fflush(stdout);
	frog_mark("%s", line);
}

int main(void)
{
	struct frog_soundpick_cfg cfg;
	struct frog_soundpick_result res;
	struct frog_snd_choice ch;
	int fb_ok, r;

	signal(SIGALRM, on_alarm);
	alarm(12);
	fb_ok = frog_fb_open() == 0;
	frog_pad_open();
	(void)frog_snd_choice_read(&ch);
	printf("soundpick start fb=%d choice=%s/%d src=%s\n", fb_ok, frog_snd_key(ch.cfg), ch.level,
	       ch.src);
	fflush(stdout);
	memset(&cfg, 0, sizeof(cfg));
	cfg.where = "bench";
	cfg.pet = pet;
	cfg.log = log_line;
	cfg.core_rate = 32000; /* the Classic / Earlier card policy of SNES games */
	memset(&res, 0, sizeof(res));
	r = frog_soundpick_run(&cfg, &res);
	printf("soundpick end rc=%d sound=%s level=%d kept=%d rate=%u\n", r, frog_snd_key(res.cfg),
	       res.level, res.kept, res.rate);
	fflush(stdout);
	alarm(0);
	if (fb_ok)
		frog_fb_close();
	return 0;
}
