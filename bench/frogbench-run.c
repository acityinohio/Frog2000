/* SPDX-License-Identifier: MIT
 *
 * frogbench-run (Frog2000): the on-device benchmark job runner (docs/design.md §8),
 * rebuilt from the repository's frogbench-run.c.
 *
 *     frogbench-run /mnt/sd/bench/<job>.fbench
 *
 * The launcher starts it from its Benchmark row (vfork + execve, after
 * closing its own screen).  Every job runs in a child (vfork + execve) and
 * its stdout and stderr go to a new results file,
 * /mnt/sd/bench/results/<job>-NNN.txt, NNN one more than the highest number
 * already there.
 *
 * Job file ("fbench v2"): one job per line, "BINARY ROM [ARGS...]".
 *   - Tokens are separated by blanks; a double-quoted part ("...") may
 *     contain blanks ("rom:SNES/Super Metroid.smc").  A '#' line is a
 *     comment; "#!timeout=SECONDS" sets the time limit of the jobs after it
 *     (default 600 s); "#!hold=SECONDS" how long the final screen waits for
 *     a button (default 600 s, 5 s on a card with system/frog2000-debug);
 *     "#!caption=MS" how long the "game player" caption stays up before a
 *     player job (default 2000 ms; for tests); "#!retry=0" (or 1, the
 *     default) whether a crashed baseline runs a second time (below).
 *   - BINARY is a file in /mnt/sd/bench/bin/ (a headless frogbench), or
 *     "player:<core>": the Frog2000 player in bench mode, or
 *     "tool:<name>": the program /mnt/sd/bench/bin/<name> owning the screen.
 *   - ROM is "rom:<system>/<file>": <system> is any system-folder alias
 *     (frog_sys.h: "SNES", "Gameboy Advance", "gba", ...) and <file> is
 *     looked up, ignoring letter case, in every /rom (or /roms) folder of
 *     that system.  Otherwise an absolute path, or a path relative to the
 *     job file's folder.  A ROM that is not found gives "SKIP missing
 *     rom=<ROM>" and the run goes on.
 *   - Headless jobs: a .zip ROM is extracted to /mnt/sd/bench/tmp/ first
 *     (the SD card, streamed through a 128 KiB window: neither
 *     frogbench-run nor the RAM holds a copy while the job runs, so the
 *     unchanged baseline binaries, which read the whole file into one
 *     malloc, get the memory; removed after the job, and leftovers of a
 *     power cut at the next start).
 *     Every job runs with /tmp/frogbench as its working directory, and a
 *     "--system=DIR" argument is given as a fresh RAM copy of DIR's files
 *     (/tmp/frogbench/sys), so a core's own save files (gpSP writes
 *     <rom>.sav into the save directory, which the repository's frogbench
 *     makes equal to the system directory) never land in the BIOS folder
 *     and never carry over into the next run.  /tmp/frogbench is emptied
 *     after every job.
 *   - Player jobs, "player:<core> rom:<system>/<file> [--warmup=W]
 *     [--frames=F]": run
 *       /mnt/sd/system/cores/frog2000-<core> --system=<id> --rom=<path>
 *           --key=<frog_rom_key> --name=<frog_display_name> --bench=F,W
 *     (a .zip is passed unchanged: the player extracts it).  "--system=" and
 *     any other argument are rejected: the player finds the BIOS itself.
 *     Before the player starts, frogbench-run shows a caption screen ("Job
 *     N of M", "Next: the game player", what the user will see) for
 *     CAPTION_MS (B there stops the run before the player starts), then
 *     closes its own screen (frog_fb_close) with the caption still on the
 *     panel (the player does not clear it; its first frame replaces it),
 *     does not redraw while the player runs, and reopens the screen after.
 *     The caption is outside the job's timed window: "# job time_s" and
 *     the timeout start at the spawn, and the player measures its own
 *     frames.
 *   - Tool jobs, "tool:<name> - [ARGS]" (bench/sound-picker.fbench): run
 *     /mnt/sd/bench/bin/<name> ARGS with the screen closed as for a player
 *     job (no caption; the tool draws its own screen and reads the pad);
 *     exit status 0 is "ok", no frame_us line is needed.  The ROM field is
 *     not used ("-").  Afterwards, however the tool ended, the snd_sf2000
 *     "volume" parameter is put back to -1 (tool_audio_reset).
 *   - Live jobs, "live:<core> rom:<system>/<file> [state:<system>/<file>]
 *     [--pad=SPEC] --seconds=N [--pause=P]" (bench/Omni-Bench.fbench): the
 *     player exactly as the launcher starts it for a game (sound, pacing,
 *     the smooth screen: none of the bench mode's shortcuts), plus
 *     "--live=N[,P]" and the state and pad options.  It plays by the script
 *     for N seconds, with one pause and resume P seconds in when asked, and
 *     ends by itself.  Nothing of the user's is written (the battery memory
 *     goes to RAM); on the card only frog2000-log.txt grows, as after every
 *     game.  The output has the player's "live" line (frames, expected
 *     frames, gaps of more than 50 ms, sound) and "display" line (the
 *     engine's faults and waits, Follow), and frogbench-run adds
 *     "# verdict job=J live ok" or "... live gaps=N longest_ms=M faults=F
 *     ..." with only what was wrong.  speed_pct is frames/expected frames.
 *     Its time limit is N + LIVE_EXTRA_S seconds (or #!timeout, if less).
 *     "live:any" with several rom: tokens takes the first of these games
 *     that is on the card, and its system's player.  Games are always named:
 *     no job can take whatever lies in a folder.
 *   - The tear check, a live job with --tear-check: the game only sets the
 *     pace, the player shows its own test picture (player/tearcheck.h).  Its
 *     output also has a "tear step=" line for each of the TEAR_STEPS steps, and
 *     its caption says what to do and stays for TEAR_CAPTION_MS.
 *   - A list with live jobs ends for somebody who left the console alone:
 *     after the summary the lines this run added to frog2000-log.txt (at most
 *     LOG_COPY_MAX bytes) and the boot log are copied into the results
 *     file, so that one file is all there is to send, and the final screen
 *     names it and stays until a button is pressed.
 *   - Gameplay states (states.fbench): a headless, player or live job may
 *     carry one "state:<system>/<file>" token after the ROM: a player save
 *     state, looked up ignoring letter case in /mnt/sd/save/<id>/ (the
 *     folder the pause menu's Save State writes, <id> the system's id,
 *     "state:snes/Star Fox.sta"), or "state:/absolute/path".  The job gets
 *     "--state=<path>" (headless frogbench: load it after the ROM, before
 *     the warm-up) or "--bench-state=<path>" (the player's bench mode, the
 *     same), and the results get "# state file=<path> bytes=<n>
 *     sha256=<hex>" (the whole file) before the job runs.  A state file
 *     that is not there is not a failure: "SKIP no state=..." and status
 *     "no-state" (counted as skipped).  Player and live jobs also accept
 *     "--pad=SPEC" (frogbench.c's scripted pad), passed as
 *     "--bench-pad=SPEC", so a player job and its headless twin get the
 *     same input.
 *
 * Memory (docs/design.md §2 "Large ROMs and memory"): before every job, when no
 * free 16 MiB block is left (/proc/buddyinfo), the page cache is dropped so
 * the job's large contiguous allocations find room again (NOMMU: no
 * compaction); "# mem" lines record free memory and the free large blocks
 * before and after.  A job is not started when execve would find no free
 * block for its image even after a drop (frog_mem_exec_prepare; it would
 * die before main): status=nomem.  A player job or a Frog2000 headless job
 * (frogbench-*-frog2000) that exits with FROG_EXIT_NOMEM, and any job killed
 * by SIGABRT after printing "std::bad_alloc" (an unchanged baseline binary
 * whose core's operator new failed), are recorded as status=nomem too.
 * When even a drop leaves no room for two copies of the ROM and a 16 MiB
 * block (frog_mem_rom_fits: what a baseline binary needs), a "# mem low:"
 * line says so before the job runs.
 *
 * Crashes: when a job fails, the kernel messages logged while it ran
 * follow as "# klog ..." lines (/dev/kmsg; a crash's fault address, epc
 * and ra).  A baseline binary (not frogbench-*-frog2000, not the player, not
 * a tool) killed by SIGSEGV, SIGBUS or SIGILL runs once more in a fresh
 * working directory ("# retry:" lines); its status is the second run's, a
 * "# retried job=N first_run=<status> second_run=<status>" line comes
 * right before its "# result" line and the summary table is followed by a
 * line per such job (run_job; "#!retry=0" turns this off).
 *
 * Per job the results file gets the job line, the exact argv, the battery
 * state (raw, filtered, acked/unacked counts) before and after, the
 * child's output, its exit status and a one-line "# result job=N
 * status=..." record.  The run ends with a summary table (job, status,
 * mean ms, speed %, video and audio hash) and a per-ROM speed comparison.
 *
 * Power cuts (the slide switch is the only off switch): the results file
 * is created with O_EXCL in a dirsync-mounted folder (and the folder is
 * fsynced), written append-only, and fsynced after every job, after its
 * "# result" line.  A cut therefore loses at most the job that is running
 * (and the final summary table, which the "# result" lines repeat); bytes
 * already synced are never rewritten, apart from the FAT driver's
 * read-modify-write of the file's last partial sector.  Earlier results
 * files are never opened for writing.
 *
 * Stopping with B: the jobs after the current one are "not run" (status
 * not-run in the table, "not_run=" in the summary line), not "skipped"
 * (a missing ROM or program, a bad job line); the final screen gives the
 * real counts ("Stopped: 4 of 44 run") and the recent-results panel lists
 * the last jobs that ran, never skipped or not-run rows.
 *
 * Screen: job N of M, a progress bar, the current binary and ROM, clocks
 * (rewritten once a second during headless jobs only), the last results and
 * the results file name; battery icon in the header.  B during a headless
 * job (or between jobs) stops the run after the current job.  At CUTOFF
 * battery the run stops and nothing more is written to the SD card; the
 * final screen says why, for HOLD_S or until a button (hold_screen).
 *
 * Every descriptor is O_CLOEXEC.  The child gets stdout/stderr = the results
 * file and nothing else.  Exit status: 0 when the job file ran (whatever the
 * jobs did), 1 when the job file or the results file cannot be opened,
 * 2 on bad usage.
 */
#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "frog_batt.h"
#include "frog_draw.h"
#include "frog_fb.h"
#include "frog_hw.h"
#include "frog_log.h"
#include "frog_pad.h"
#include "frog_sys.h"
#include "frog_zip.h"

extern char **environ;

#define RUN_TMP        FROG_TMP_DIR "/frogbench"   /* RAM scratch, job cwd */
#define RUN_SAVE       RUN_TMP "/save"             /* Frog2000 frogbench --save default */
#define RUN_SYS        RUN_TMP "/sys"              /* RAM copy of a --system= dir */
#define RUN_SD_TMP     FROG_BENCH_DIR "/tmp"       /* SD: extracted zip ROMs */
#define RESULTS_DIR    FROG_BENCH_DIR "/results"
#define JOB_TIMEOUT_S  600
#define HOLD_S         600
#define HOLD_DEBUG_S   5
#define CAPTION_MS     2000          /* "game player" caption before a player job */
#define MAX_ARGS       40
#define MAX_JOBFILE    (64 * 1024)    /* static: fixed allocation (NOMMU) */
#define MAX_SUMMARY    256
#define POLL_US        100000ull     /* waitpid, pad and clock poll */
#define LIVE_POLL_US   500000ull     /* a live job: in play nothing else wakes up */
#define LIVE_EXTRA_S   60            /* a live job's time limit: its seconds and this */
#define LIVE_MAX_S     3600
#define TEAR_STEPS     16            /* as TEARCHECK_STEPS in player/tearcheck.h */
#define TEAR_CAPTION_MS 10000        /* time to get a phone ready */
#define LIVE_START_S   8             /* caption, loading and quitting (the estimate) */
#define OTHER_JOB_S    25            /* a job of another kind, before one has run */
#define LOG_COPY_MAX   (128 * 1024)
#define PLAY_LOG       FROG_SD "/system/frog2000-log.txt"
#define BOOT_LOG       FROG_SD "/system/frog2000-boot.log"
#define DEFAULT_WARMUP 300u   /* frogbench.c's defaults */
#define DEFAULT_FRAMES 1200u
#define SYS_COPY_MAX   (1024 * 1024)   /* per file copied into RUN_SYS */
#define SYS_COPY_FILES 32

#define W FROG_SCREEN_W
#define H FROG_SCREEN_H

/* ---- state ---- */

static int out_fd = -1;           /* results file (O_RDWR|O_APPEND: each job's
				     output is read back with pread) */
static int cutoff;                /* battery CUTOFF: no more SD writes */
static int stop_req;              /* B pressed: stop after this job */
static frog_batt_t batt;
static frog_repeat_t rep;
static int pad_ok;
static unsigned live_jobs;        /* live: jobs in the list (0: an ordinary list) */

enum { ST_OK, ST_SKIP, ST_FAIL, ST_NOTRUN };   /* NOTRUN: after a stop (B) */

struct result {
	int state;               /* ST_* */
	char status[32];         /* one token: "ok", "SKIP", "not-run", "timeout", "exit=2",
				    "signal=11", "no-result", "vfork-failed", "wait-failed" */
	char bin[48];            /* "snes9x2005-frog2000", "player:snes9x2005" */
	char rom[64];            /* ROM file name */
	char romtok[96];         /* ROM as written (grouping key) */
	int have_mean, have_pct, have_hash;
	int bad_alloc;           /* "std::bad_alloc" in the output (C++ out of memory) */
	double mean_us, pct;
	char vhash[17], ahash[17];
	char retried[16];        /* first run's status when a crashed baseline ran again */
	int live;                /* a live job, and what its two lines said: */
	int have_live, have_display;
	int tear;                /* a tear check: its steps so far + 1 */
	unsigned frames, expected, gaps, gap_us, snd_low, faults, ge_down;
	char snd[12], follow[24], ran[16];
	char verdict[160];
};

static struct result res[MAX_SUMMARY];
static unsigned nres;

/* ---- results file ---- */

static void emit(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void emit(const char *fmt, ...)
{
	char buf[1024];
	va_list ap;
	int n;

	if (out_fd < 0 || cutoff)
		return;
	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n <= 0)
		return;
	if ((size_t)n >= sizeof(buf))
		n = (int)sizeof(buf) - 1;
	(void)!write(out_fd, buf, (size_t)n);
}

static void sync_out(void)
{
	if (out_fd >= 0 && !cutoff)
		(void)fsync(out_fd);
}

/* Writes argv with double quotes around arguments that contain blanks. */
static void emit_argv(const char *prefix, char *const argv[])
{
	char line[1024];
	size_t k = 0;
	int i;

	for (i = 0; argv[i] && k + 4 < sizeof(line); i++) {
		int q = !argv[i][0] || strpbrk(argv[i], " \t") != NULL;
		int n = snprintf(line + k, sizeof(line) - k, "%s%s%s%s", i ? " " : "", q ? "\"" : "",
				 argv[i], q ? "\"" : "");

		if (n < 0 || (size_t)n >= sizeof(line) - k) {
			k = sizeof(line) - 1;
			break;
		}
		k += (size_t)n;
	}
	line[k] = 0;
	emit("%s%s\n", prefix, line);
}

/* /mnt/sd/bench/results/<job>-NNN.txt, NNN = 1 + the highest number present
 * (names compared ignoring case: FAT).  Created with O_EXCL. */
static int open_results(const char *job_name, char *path, size_t n)
{
	size_t len = strlen(job_name);
	unsigned long max = 0, k;
	DIR *d;
	struct dirent *e;

	(void)frog_mkdirs(RESULTS_DIR);
	d = opendir(RESULTS_DIR);
	if (d) {
		while ((e = readdir(d))) {
			const char *p = e->d_name;
			unsigned long v = 0;
			int digits = 0;

			if (strncasecmp(p, job_name, len) || p[len] != '-')
				continue;
			for (p += len + 1; isdigit((unsigned char)*p); p++, digits++)
				if (v < 100000000ul)
					v = v * 10 + (unsigned long)(*p - '0');
			if (!digits || strcasecmp(p, ".txt"))
				continue;
			if (v > max)
				max = v;
		}
		closedir(d);
	}
	for (k = max + 1; k < max + 1000; k++) {
		int fd;

		if ((size_t)snprintf(path, n, "%s/%s-%03lu.txt", RESULTS_DIR, job_name, k) >= n)
			return -ENAMETOOLONG;
		fd = open(path, O_RDWR | O_CREAT | O_EXCL | O_APPEND | O_CLOEXEC, 0644);
		if (fd >= 0) {
			/* the new directory entry on the card now (the SD is
			 * mounted dirsync; this also covers a mount without it) */
			int dfd = open(RESULTS_DIR, O_RDONLY | O_DIRECTORY | O_CLOEXEC);

			if (dfd >= 0) {
				(void)fsync(dfd);
				close(dfd);
			}
			return fd;
		}
		if (errno != EEXIST)
			return -errno;
	}
	return -EEXIST;
}

/* ---- files ---- */

/* Copies at most n-1 bytes of src, never cutting a UTF-8 sequence. */
static void scpy(char *dst, size_t n, const char *src)
{
	size_t len = strlen(src);

	if (!n)
		return;
	if (len > n - 1) {
		len = n - 1;
		while (len && ((unsigned char)src[len] & 0xc0) == 0x80)
			len--;
	}
	memcpy(dst, src, len);
	dst[len] = 0;
}

static const char *base_name(const char *p)
{
	const char *s = strrchr(p, '/');

	return s ? s + 1 : p;
}

/* Removes everything inside dir (not dir itself); never follows links. */
static void empty_dir(const char *dir, int depth)
{
	DIR *d;
	struct dirent *e;
	char p[FROG_PATH_MAX];

	if (depth > 6 || !(d = opendir(dir)))
		return;
	while ((e = readdir(d))) {
		struct stat st;

		if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
			continue;
		if ((size_t)snprintf(p, sizeof(p), "%s/%s", dir, e->d_name) >= sizeof(p))
			continue;
		if (lstat(p, &st) == 0 && S_ISDIR(st.st_mode)) {
			empty_dir(p, depth + 1);
			(void)rmdir(p);
		} else {
			(void)unlink(p);
		}
	}
	closedir(d);
}

static int is_file(const char *p)
{
	struct stat st;

	return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* Looks up rel ('/'-separated) under dir, each component ignoring letter
 * case (an exact match wins).  Returns 0 and the path of a regular file. */
static int resolve_ci(const char *dir, const char *rel, char *out, size_t n)
{
	char cur[FROG_PATH_MAX];
	const char *p = rel;

	if ((size_t)snprintf(cur, sizeof(cur), "%s", dir) >= sizeof(cur))
		return -ENAMETOOLONG;
	while (*p) {
		char comp[256], found[256];
		const char *e;
		size_t len;
		DIR *d;
		struct dirent *de;

		while (*p == '/')
			p++;
		if (!*p)
			break;
		e = strchr(p, '/');
		len = e ? (size_t)(e - p) : strlen(p);
		if (len >= sizeof(comp))
			return -ENAMETOOLONG;
		memcpy(comp, p, len);
		comp[len] = 0;
		p += len;
		if (!strcmp(comp, "."))
			continue;
		if (!strcmp(comp, ".."))
			return -EINVAL;
		found[0] = 0;
		d = opendir(cur);
		if (!d)
			return -ENOENT;
		while ((de = readdir(d))) {
			if (!strcmp(de->d_name, comp)) {
				snprintf(found, sizeof(found), "%s", de->d_name);
				break;
			}
			if (!found[0] && !strcasecmp(de->d_name, comp))
				snprintf(found, sizeof(found), "%s", de->d_name);
		}
		closedir(d);
		if (!found[0])
			return -ENOENT;
		if (strlen(cur) + 1 + strlen(found) >= sizeof(cur))
			return -ENAMETOOLONG;
		strcat(cur, "/");
		strcat(cur, found);
	}
	if (!is_file(cur))
		return -ENOENT;
	if ((size_t)snprintf(out, n, "%s", cur) >= n)
		return -ENAMETOOLONG;
	return 0;
}

/* "rom:<system>/<file>": through the system-folder aliases.  Returns 0 and
 * the path; sys_out gets the system (or -1 when the alias is unknown). */
static int resolve_rom_spec(const char *spec, int *sys_out, char *out, size_t n)
{
	char sysname[128], dirs[16][FROG_PATH_MAX];
	const char *slash = strchr(spec, '/');
	int sys, nd, i;

	*sys_out = -1;
	if (!slash || slash == spec || (size_t)(slash - spec) >= sizeof(sysname) || !slash[1])
		return -EINVAL;
	memcpy(sysname, spec, (size_t)(slash - spec));
	sysname[slash - spec] = 0;
	sys = frog_sys_from_dirname(sysname);
	if (sys < 0)
		return -EINVAL;
	*sys_out = sys;
	nd = frog_sys_dirs(sys, dirs, 16);
	for (i = 0; i < nd; i++)
		if (resolve_ci(dirs[i], slash + 1, out, n) == 0)
			return 0;
	return -ENOENT;
}

static int copy_file(const char *src, const char *dst)
{
	static char buf[16384];
	int in, outf, r = 0;
	ssize_t k;

	in = open(src, O_RDONLY | O_CLOEXEC);
	if (in < 0)
		return -errno;
	outf = open(dst, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (outf < 0) {
		r = -errno;
		close(in);
		return r;
	}
	while ((k = read(in, buf, sizeof(buf))) > 0) {
		char *p = buf;

		while (k > 0) {
			ssize_t w = write(outf, p, (size_t)k);

			if (w < 0) {
				if (errno == EINTR)
					continue;
				r = -errno;
				goto done;
			}
			p += w;
			k -= w;
		}
	}
	if (k < 0)
		r = -errno;
done:
	close(in);
	if (close(outf) < 0 && !r)
		r = -errno;
	return r;
}

/* Fills RUN_SYS with copies of the regular files of dir (each at most
 * SYS_COPY_MAX bytes).  Returns the number copied. */
static int copy_sys_dir(const char *dir)
{
	DIR *d;
	struct dirent *e;
	int copied = 0;

	(void)frog_mkdirs(RUN_SYS);
	d = opendir(dir);
	if (!d)
		return 0;
	while ((e = readdir(d)) && copied < SYS_COPY_FILES) {
		char src[FROG_PATH_MAX], dst[FROG_PATH_MAX];
		struct stat st;

		if (e->d_name[0] == '.')
			continue;
		if ((size_t)snprintf(src, sizeof(src), "%s/%s", dir, e->d_name) >= sizeof(src) ||
		    (size_t)snprintf(dst, sizeof(dst), "%s/%s", RUN_SYS, e->d_name) >= sizeof(dst))
			continue;
		if (stat(src, &st) || !S_ISREG(st.st_mode) || st.st_size > SYS_COPY_MAX)
			continue;
		if (copy_file(src, dst) == 0)
			copied++;
	}
	closedir(d);
	return copied;
}

/* ---- job file ---- */

/* Splits s in place: blanks separate tokens, "..." groups (the quotes are
 * removed; a quote may start or end inside a token).  Returns the count,
 * -1 for an unterminated quote, -2 for too many tokens. */
static int split_line(char *s, char **tok, int max)
{
	char *r = s, *w = s;
	int n = 0;

	for (;;) {
		int q = 0;
		char end;

		while (*r == ' ' || *r == '\t')
			r++;
		if (!*r)
			break;
		if (n == max)
			return -2;
		tok[n++] = w;
		while (*r && (q || (*r != ' ' && *r != '\t'))) {
			if (*r == '"') {
				q = !q;
				r++;
				continue;
			}
			*w++ = *r++;
		}
		if (q)
			return -1;
		end = *r;
		*w++ = 0;
		if (!end)
			break;
		r++;
	}
	return n;
}

/* Kind of a line: 0 blank/comment, 1 job, 2 directive (#!). */
static int line_kind(const char *p)
{
	while (*p == ' ' || *p == '\t')
		p++;
	if (!*p)
		return 0;
	if (p[0] == '#' && p[1] == '!')
		return 2;
	return *p == '#' ? 0 : 1;
}

static char *read_job_file(const char *path, size_t *len)
{
	static char buf[MAX_JOBFILE + 2];
	size_t got = 0;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return NULL;
	/* one byte more than the limit: it tells a file of exactly the limit
	 * from a longer one */
	while (got <= MAX_JOBFILE) {
		ssize_t k = read(fd, buf + got, MAX_JOBFILE + 1 - got);

		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			break;
		got += (size_t)k;
	}
	close(fd);
	*len = got;
	buf[got] = 0;
	if (got > MAX_JOBFILE) {
		/* too long: keep whole lines only (main notes it in the results) */
		char *nl;

		buf[MAX_JOBFILE] = 0;
		nl = strrchr(buf, '\n');
		got = nl ? (size_t)(nl + 1 - buf) : 0;
		buf[got] = 0;
	}
	/* UTF-8 byte order mark (Windows editors) */
	if (got >= 3 && (unsigned char)buf[0] == 0xef && (unsigned char)buf[1] == 0xbb &&
	    (unsigned char)buf[2] == 0xbf)
		return buf + 3;
	return buf;
}

/* Next line of the buffer (NUL-terminated in place, CR/LF stripped). */
static char *next_line(char **cursor)
{
	char *s = *cursor, *e;

	if (!s || !*s)
		return NULL;
	e = strchr(s, '\n');
	if (e) {
		*e = 0;
		*cursor = e + 1;
	} else {
		*cursor = s + strlen(s);
	}
	e = s + strlen(s);
	while (e > s && (e[-1] == '\r' || e[-1] == '\n'))
		*--e = 0;
	return s;
}

/* ---- output parsing ---- */

/* The number after " key=" in a line of key=value pairs, or 0. */
static unsigned kv_num(const char *l, const char *key)
{
	const char *p = strstr(l, key);

	return p ? (unsigned)strtoul(p + strlen(key), NULL, 10) : 0;
}

static void kv_str(const char *l, const char *key, char *out, size_t n)
{
	const char *p = strstr(l, key);
	size_t k;

	snprintf(out, n, "?");
	if (!p)
		return;
	p += strlen(key);
	k = strcspn(p, " ");
	snprintf(out, n, "%.*s", (int)(k < n ? k : n - 1), p);
}

/* A live job's two lines (player.c live_step and session_log). */
static void parse_live_line(const char *l, struct result *r)
{
	const char *p;

	if (r->tear && !strncmp(l, "tear step=", 10)) {
		r->tear++;
	} else if (!strncmp(l, "live fps=", 9)) {
		r->have_live = 1;
		r->frames = kv_num(l, " frames=");
		r->expected = kv_num(l, " expected=");
		r->gaps = kv_num(l, " gaps50=");
		r->gap_us = kv_num(l, " gaps=");
		r->snd_low = kv_num(l, " xrun=") + kv_num(l, " dry=") + kv_num(l, " low=");
		kv_str(l, " snd=", r->snd, sizeof(r->snd));
		if (r->expected) {
			r->pct = 100.0 * r->frames / r->expected;
			r->have_pct = 1;
		}
	} else if (!strncmp(l, "display commits=", 16)) {
		r->have_display = 1;
		r->faults = kv_num(l, " ge=");
		p = strstr(l, " ge=");
		p = p ? strchr(p, '/') : NULL;
		r->ge_down = p ? (unsigned)strtoul(p + 1, NULL, 10) : 0;
		kv_str(l, " follow=", r->follow, sizeof(r->follow));
		kv_str(l, " ran=", r->ran, sizeof(r->ran));
	}
}

static void parse_output_line(const char *l, struct result *r)
{
	const char *p;

	if (r->live) {
		parse_live_line(l, r);
	} else if (!strncmp(l, "frame_us mean=", 14)) {
		r->mean_us = strtod(l + 14, NULL);
		r->have_mean = 1;
	} else if (!strncmp(l, "uncapped_fps=", 13) && (p = strstr(l, "realtime_pct="))) {
		r->pct = strtod(p + 13, NULL);
		r->have_pct = 1;
	} else if (strstr(l, "std::bad_alloc")) {
		/* libstdc++'s verbose terminate handler: "terminate called after
		 * throwing an instance of 'std::bad_alloc'" (an unchanged baseline
		 * binary whose core's operator new failed) */
		r->bad_alloc = 1;
	} else if (!strncmp(l, "hash=v2 ", 8)) {
		const char *v = strstr(l, "video_hash="), *a = strstr(l, "audio_hash=");

		if (v && a) {
			snprintf(r->vhash, sizeof(r->vhash), "%.16s", v + 11);
			snprintf(r->ahash, sizeof(r->ahash), "%.16s", a + 11);
			r->have_hash = 1;
		}
	}
}

/* Parses the job's output: the bytes of the results file in [from, to). */
static void parse_output(off_t from, off_t to, struct result *r)
{
	char chunk[4096], line[1600]; /* the display line is up to 1500 */
	size_t ll = 0;
	off_t off = from;

	while (off < to) {
		size_t want = (size_t)(to - off) < sizeof(chunk) ? (size_t)(to - off) : sizeof(chunk);
		int fd = out_fd;
		ssize_t k = pread(fd, chunk, want, off);
		ssize_t i;

		if (k <= 0)
			break;
		for (i = 0; i < k; i++) {
			char c = chunk[i];

			if (c == '\n') {
				line[ll] = 0;
				parse_output_line(line, r);
				ll = 0;
			} else if (ll + 1 < sizeof(line)) {
				line[ll++] = c;
			}
		}
		off += k;
	}
	if (ll) {
		line[ll] = 0;
		parse_output_line(line, r);
	}
}

/* ---- screen ---- */

static uint16_t px[W * H];
static frog_canvas_t cv = { px, W, H, W };
static int fb_open;
static unsigned presents;

#define Y_CLOCK0  110
#define Y_CLOCK1  148
#define Y_RECENT  152
#define N_RECENT  3
#define Y_PATH    204
#define Y_FOOT    222
#define Y_CAPTION 114            /* caption panel, 114..197 */
#define H_CAPTION 84

struct progress {
	const char *job_name;
	const char *results_rel;     /* "bench/results/homebrew-001.txt" */
	unsigned total;
	unsigned done;               /* jobs run or skipped (the bar), not the not-run ones */
	unsigned ran, ok, failed;    /* ran = ok + failed: jobs whose program was started */
	unsigned skipped, notrun;    /* skipped: missing ROM/program or bad line; notrun: after B */
	const char *bin;             /* current job, NULL between jobs */
	char rom[160];
	uint64_t t_start, job_start; /* us */
	long avg_s;                  /* mean of finished jobs */
	int finished;                /* 1 done, 2 stopped, 3 battery */
	int caption;                 /* the "game player" caption is up */
	char title[64], counts[96], notes[96];   /* what draw_top drew (the final mark) */
	int shown_bars, shown_level;
	long shown_job_s, shown_total_s;
};

static struct progress pg;
static uint64_t run_us_total;     /* executed (not skipped) jobs (no live ones) */
static unsigned run_count;
static unsigned live_left_s;      /* a list with live jobs: their seconds still to come, */
static unsigned other_left;       /* and the number of other jobs */

/* Seconds left in a list with live jobs, whose lengths are known. */
static long live_list_left(void)
{
	return (long)live_left_s + (long)other_left * (pg.avg_s > 0 ? pg.avg_s + 3 : OTHER_JOB_S);
}

/* presents counts every attempt, so the marks show any redraw while a
 * player owns the screen, even though nothing reaches a closed screen. */
static void present_rows(int y0, int h)
{
	presents++;
	if (fb_open)
		(void)frog_fb_present_rows(px, y0, h);
}

static void clock_text(char *buf, size_t n, long s)
{
	if (s >= 3600)
		snprintf(buf, n, "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
	else
		snprintf(buf, n, "%ld:%02ld", s / 60, s % 60);
}

static void draw_header(void)
{
	char t[96];

	frog_fill(&cv, 0, 0, W, 20, FROG_C_HEADER);
	snprintf(t, sizeof(t), "Benchmark: %s", pg.job_name);
	frog_text_fit(&cv, 6, 2, t, FROG_C_TEXT, FROG_FONT_8x16, 280);
	frog_battery_icon(&cv, 292, 5, &batt, 0);
	pg.shown_bars = batt.bars;
	pg.shown_level = (int)batt.level;
}

static void draw_clocks(uint64_t now)
{
	char a[24], b[24], line[96];
	long job_s = pg.bin ? (long)((now - pg.job_start) / 1000000u) : 0;
	long total_s = (long)((now - pg.t_start) / 1000000u);

	frog_fill(&cv, 0, Y_CLOCK0, W, Y_CLOCK1 - Y_CLOCK0, FROG_C_BG);
	clock_text(a, sizeof(a), job_s);
	clock_text(b, sizeof(b), total_s);
	if (pg.bin)
		snprintf(line, sizeof(line), "This job %s   Total %s", a, b);
	else
		snprintf(line, sizeof(line), "Total %s", b);
	frog_text(&cv, 10, Y_CLOCK0 + 2, line, FROG_C_TEXT, FROG_FONT_8x16);
	if ((pg.avg_s > 0 || live_jobs) && !pg.finished && pg.total > pg.done) {
		long left = (live_jobs ? live_list_left() : pg.avg_s * (long)(pg.total - pg.done)) - job_s;

		if (left < 60)
			left = 60;
		snprintf(line, sizeof(line), "About %ld min left", (left + 59) / 60);
		frog_text(&cv, 10, Y_CLOCK0 + 20, line, FROG_C_DIM, FROG_FONT_8x16);
	}
	pg.shown_job_s = job_s;
	pg.shown_total_s = total_s;
}

static void result_text(const struct result *r, char *buf, size_t n, uint16_t *color)
{
	if (r->state == ST_OK && r->have_pct) {
		snprintf(buf, n, "%.1f%%", r->pct);
		*color = FROG_C_ACCENT;
	} else if (r->state == ST_SKIP) {
		snprintf(buf, n, "skipped");
		*color = FROG_C_DIM;
	} else {
		snprintf(buf, n, "%s", r->status);
		*color = FROG_C_WARN;
	}
}

static void draw_footer(void)
{
	const char *t;

	frog_fill(&cv, 0, Y_FOOT, W, H - Y_FOOT, FROG_C_HEADER);
	if (pg.finished)
		t = "Press A to return";
	else if (pg.caption)
		t = "B now stops before the game starts";
	else if (stop_req)
		t = "Stopping after this job";
	else
		t = "Running - B stops after this job";
	frog_text_fit(&cv, 6, Y_FOOT + 1, t,
		      pg.finished || stop_req || pg.caption ? FROG_C_TEXT : FROG_C_DIM, FROG_FONT_8x16, 308);
}

/* Title, progress bar and the two lines under it, shared by the progress
 * screen and the caption. */
static void draw_top(void)
{
	char *line = pg.title;
	int bx = 10, by = 54, bw = 300, bh = 12;
	unsigned shown = pg.done > pg.total ? pg.total : pg.done;

	frog_fill(&cv, 0, 0, W, H, FROG_C_BG);
	draw_header();
	const size_t n = sizeof(pg.title);

	pg.counts[0] = pg.notes[0] = 0;
	if (pg.finished == 1 && live_jobs && pg.ran == pg.total)
		snprintf(line, n, "Finished: all %u done", pg.total);
	else if (pg.finished == 1 && live_jobs)
		snprintf(line, n, "Finished: %u of %u run", pg.ran, pg.total);
	else if (pg.finished == 1 && pg.ran == pg.total)
		snprintf(line, n, "All %u jobs done", pg.total);
	else if (pg.finished == 1)
		snprintf(line, n, "Done: %u of %u run", pg.ran, pg.total);
	else if (pg.finished == 2)
		snprintf(line, n, "Stopped: %u of %u run", pg.ran, pg.total);
	else if (pg.finished == 3)
		snprintf(line, n, "Battery too low");
	else
		snprintf(line, n, "Job %u of %u", pg.done + 1, pg.total);
	frog_text_fit(&cv, 10, 24, line, pg.finished == 3 ? FROG_C_WARN : FROG_C_TEXT,
		      FROG_FONT_12x24, 300);
	frog_rect(&cv, bx, by, bw, bh, FROG_C_DIM);
	if (pg.total)
		frog_fill(&cv, bx + 2, by + 2, (bw - 4) * (int)shown / (int)pg.total, bh - 4,
			  FROG_C_ACCENT);
	if (pg.bin) {
		frog_text_fit(&cv, 10, 72, pg.bin, FROG_C_TEXT, FROG_FONT_8x16, 300);
		frog_text_fit(&cv, 10, 90, pg.rom, FROG_C_DIM, FROG_FONT_8x16, 300);
	} else if (pg.finished == 3) {
		frog_text_fit(&cv, 10, 72, "The benchmark stopped to protect", FROG_C_TEXT,
			      FROG_FONT_8x16, 300);
		frog_text_fit(&cv, 10, 90, "the SD card. Charge the console.", FROG_C_TEXT,
			      FROG_FONT_8x16, 300);
	} else if (pg.finished) {
		/* the real counts: "4 ok, 1 failed, 2 skipped" / "40 not run ..." */
		char *c = pg.counts;
		const size_t cn = sizeof(pg.counts);
		size_t k = (size_t)snprintf(c, cn, "%u ok", pg.ok);

		if (pg.failed && k < cn)
			k += (size_t)snprintf(c + k, cn - k, ", %u failed", pg.failed);
		if (pg.skipped && k < cn)
			k += (size_t)snprintf(c + k, cn - k, ", %u skipped", pg.skipped);
		frog_text_fit(&cv, 10, 72, c, pg.failed ? FROG_C_WARN : FROG_C_TEXT, FROG_FONT_8x16, 300);
		if (pg.notrun)
			snprintf(pg.notes, sizeof(pg.notes), "%u not run (stopped with B)", pg.notrun);
		else if (pg.skipped)
			snprintf(pg.notes, sizeof(pg.notes), "Skipped: see the results file");
		frog_text_fit(&cv, 10, 90, pg.notes, FROG_C_DIM, FROG_FONT_8x16, 300);
	}
}

static void draw_path(void)
{
	char line[FROG_PATH_MAX + 16];

	if (pg.results_rel && live_jobs && (pg.finished == 1 || pg.finished == 2)) {
		frog_text_fit(&cv, 4, Y_PATH - 18, "The one file to send, on the SD card:", FROG_C_TEXT,
			      FROG_FONT_8x16, 312);
		frog_text_fit(&cv, 4, Y_PATH, pg.results_rel, FROG_C_ACCENT, FROG_FONT_8x16, 312);
	} else if (pg.results_rel) {
		snprintf(line, sizeof(line), "Results: %s", pg.results_rel);
		frog_text_fit(&cv, 4, Y_PATH, line, FROG_C_DIM, FROG_FONT_8x16, 312);
	}
}

static void draw_all(uint64_t now)
{
	char line[200];
	unsigned i, k = 0, idx[N_RECENT];
	/* the last row is the "file to send" line's */
	const unsigned rows = live_jobs && pg.finished ? N_RECENT - 1 : N_RECENT;

	draw_top();
	draw_clocks(now);
	/* the last jobs that ran (ok or failed); skipped and not-run rows
	 * only say that nothing was measured, the counts above give them */
	for (i = nres; i-- > 0 && k < rows;)
		if (res[i].state == ST_OK || res[i].state == ST_FAIL)
			idx[k++] = i;
	if (k && pg.finished && pg.finished != 3)
		frog_text(&cv, 10, Y_RECENT - 20, "Last results", FROG_C_DIM, FROG_FONT_8x16);
	for (i = 0; i < k; i++) {
		const struct result *r = &res[idx[k - 1 - i]];
		int y = Y_RECENT + (int)i * 16, rw;
		uint16_t color;
		char right[40];

		result_text(r, right, sizeof(right), &color);
		rw = frog_text_width(right, FROG_FONT_8x16);
		snprintf(line, sizeof(line), "%u %s %s", idx[k - 1 - i] + 1, r->bin, r->rom);
		frog_text_fit(&cv, 10, y, line, FROG_C_DIM, FROG_FONT_8x16, 300 - rw - 8);
		frog_text(&cv, 310 - rw, y, right, color, FROG_FONT_8x16);
	}
	draw_path();
	draw_footer();
	present_rows(0, H);
	if (pg.finished) {
		char list[N_RECENT * 6 + 2] = "-";
		size_t m = 0;

		for (i = 0; i < k; i++)
			m += (size_t)snprintf(list + m, sizeof(list) - m, "%s%u", i ? "," : "",
					      idx[k - 1 - i] + 1);
		frog_mark("bench screen final title=\"%s\" counts=\"%s\" notes=\"%s\" recent=%s bar=%u/%u "
			  "job=\"%s\"",
			  pg.title, pg.counts, pg.notes, list, pg.done > pg.total ? pg.total : pg.done,
			  pg.total, pg.bin ? pg.bin : "-");
	}
}

/* The caption before a player job: the next thing on screen is the game
 * itself, playing on its own, so it must not look like a glitch.  It stays
 * on the panel after frog_fb_close until the player's first frame.
 * live: a live job, at the game's own speed and with sound. */
static void draw_caption(int live, int tear)
{
	static const char *const body[] = {
		"The game plays by itself, as fast",
		"as it can. Buttons do nothing until",
		"this screen comes back.",
	};
	static char live3[52];	/* the sentence with any number */
	static const char *const live_body[] = {
		"It plays by itself, with sound, as",
		"in a real game. Nothing to do: the",
		live3,
	};
	static const char *const tear_body[] = {
		"Stripes may flicker: look away if",
		"that feels bad. Film with the phone",
		"sideways, or note the best number.",
	};
	unsigned i;

	snprintf(live3, sizeof(live3), "list goes on, about %ld min left.", (live_list_left() + 59) / 60);
	draw_top();
	frog_fill(&cv, 8, Y_CAPTION, 304, H_CAPTION, FROG_C_PANEL);
	frog_rect(&cv, 8, Y_CAPTION, 304, H_CAPTION, FROG_C_ACCENT);
	/* a "play" triangle, 16 px high */
	for (i = 0; i < 16; i++)
		frog_fill(&cv, 18, Y_CAPTION + 9 + (int)i, (int)(i < 8 ? i + 1 : 16 - i), 1,
			  FROG_C_ACCENT);
	frog_text_fit(&cv, 36, Y_CAPTION + 5, tear ? "Next: the tear check" : live ? "Next: a game, live" :
		      "Next: the game player",
		      FROG_C_TEXT, FROG_FONT_12x24, 270);
	for (i = 0; i < sizeof(body) / sizeof(body[0]); i++)
		frog_text_fit(&cv, 16, Y_CAPTION + 32 + 16 * (int)i, tear ? tear_body[i] : live ? live_body[i] :
			      body[i], FROG_C_DIM, FROG_FONT_8x16, 290);
	draw_path();
	draw_footer();
	present_rows(0, H);
}

/* Once a second during a headless job: clocks; the header when the
 * battery display changed; the footer when a stop was requested. */
static void redraw_tick(uint64_t now, int footer)
{
	long job_s = pg.bin ? (long)((now - pg.job_start) / 1000000u) : 0;
	long total_s = (long)((now - pg.t_start) / 1000000u);
	int y0 = H, y1 = 0;

	if (batt.bars != pg.shown_bars || (int)batt.level != pg.shown_level) {
		draw_header();
		y0 = 0;
		y1 = 20;
	}
	if (job_s != pg.shown_job_s || total_s != pg.shown_total_s) {
		draw_clocks(now);
		if (y0 > Y_CLOCK0)
			y0 = Y_CLOCK0;
		y1 = Y_CLOCK1;
	}
	if (footer) {
		draw_footer();
		if (y0 > Y_FOOT)
			y0 = Y_FOOT;
		y1 = H;
	}
	if (y1 > y0)
		present_rows(y0, y1 - y0);
}

static void screen_open(void)
{
	if (!fb_open && frog_fb_open() == 0)
		fb_open = 1;
}

static void screen_close(void)
{
	if (fb_open)
		frog_fb_close();
	fb_open = 0;
}

/* ---- battery ---- */

static const char *level_name(frog_batt_level_t l)
{
	switch (l) {
	case FROG_BATT_OK:
		return "ok";
	case FROG_BATT_LOW:
		return "low";
	case FROG_BATT_CRITICAL:
		return "critical";
	case FROG_BATT_CUTOFF:
		return "cutoff";
	default:
		return "unknown";
	}
}

/* A fresh sample (waits for the 100 ms sampling slot, at most 100 ms). */
static void batt_sample(void)
{
	uint64_t now = frog_now_us();

	if (batt.next_us > now)
		frog_sleep_until_us(batt.next_us);
	frog_batt_tick(&batt, frog_now_us());
}

static void batt_log(const char *when)
{
	emit("# batt %s raw=%d filt_q8=%u filt=%u.%02u pct=%d bars=%d level=%s mode=%s "
	     "samples=%u acked=%u unacked=%u misses=%u raw_min=%d raw_max=%d\n",
	     when, batt.raw_last, (unsigned)batt.filt_q8, (unsigned)(batt.filt_q8 >> 8),
	     (unsigned)((batt.filt_q8 & 0xffu) * 100u / 256u), batt.percent, batt.bars,
	     level_name(batt.level), batt.unacked_mode ? "unacked" : "acked",
	     (unsigned)batt.n_samples, (unsigned)batt.n_acked, (unsigned)batt.n_unacked,
	     (unsigned)batt.n_misses, batt.raw_min, batt.raw_max);
}

/* ---- pad ---- */

static void pad_reset(void)
{
	pad_ok = frog_pad_open() == 0;
	if (pad_ok)
		frog_repeat_reset(&rep, frog_pad_scan());
}

static uint32_t pad_events(uint64_t now)
{
	if (!pad_ok)
		return 0;
	return frog_repeat_step(&rep, frog_pad_scan(), now);
}

/* ---- jobs ---- */

struct job {
	char *tok[MAX_ARGS + 1];
	int ntok;
	char *argv[MAX_ARGS + 8];
	char exe[FROG_PATH_MAX];
	char rom[FROG_PATH_MAX];
	char extracted[FROG_PATH_MAX];
	char a_sys[48], a_rom[FROG_PATH_MAX + 8], a_key[FROG_PATH_MAX + 8];
	char a_name[FROG_PATH_MAX + 8], a_bench[48], a_sysdir[FROG_PATH_MAX + 16];
	char state[FROG_PATH_MAX];               /* "state:" token resolved, or "" */
	char a_state[FROG_PATH_MAX + 16], a_pad[128];
	char a_batt[32];
	int player;       /* "player:<core>" or "live:<core>" */
	unsigned live_s;  /* a live job's --seconds=, else 0 */
	int tear;         /* it is the tear check */
	char any_bin[48];        /* what live:any chose */
	int tool; /* "tool:<name>": owns the screen like a player job */
	int sys;
};

static struct job jb;

static void skip(struct result *r, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void skip(struct result *r, const char *fmt, ...)
{
	char buf[768];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	emit("SKIP %s\n", buf);
	r->state = ST_SKIP;
	snprintf(r->status, sizeof(r->status), "SKIP");
}

/* A job after a stop (B): not run, and not counted as skipped. */
static void not_run(struct result *r)
{
	emit("# not run: the run was stopped with B\n");
	r->state = ST_NOTRUN;
	snprintf(r->status, sizeof(r->status), "not-run");
}

static int known_core(const char *core)
{
	int s;

	for (s = 0; s < FROG_SYS_COUNT; s++)
		if (!strcmp(frog_systems[s].core, core))
			return 1;
	return 0;
}

static int parse_count(const char *s, unsigned *out)
{
	unsigned long v = 0;

	if (!*s)
		return -1;
	for (; *s; s++) {
		if (!isdigit((unsigned char)*s) || v > 100000000ul)
			return -1;
		v = v * 10 + (unsigned long)(*s - '0');
	}
	*out = (unsigned)v;
	return 0;
}

/* ---- gameplay states ("state:" tokens, states.fbench) ---- */

/* SHA-256 (FIPS 180-4) of a file, streamed: names the exact state a job
 * measured (saving a new state from the pause menu changes it). */
struct sha256 {
	uint32_t h[8];
	uint64_t bytes;
	uint8_t blk[64];
	size_t n;
};

static void sha256_block(uint32_t h[8], const uint8_t *blk)
{
	static const uint32_t K[64] = {
		0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
		0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
		0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
		0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
		0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
		0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
		0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
		0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
	};
	uint32_t w[64], a, b, c, d, e, f, g, hh;
	int i;

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
	for (i = 0; i < 16; i++)
		w[i] = (uint32_t)blk[4 * i] << 24 | (uint32_t)blk[4 * i + 1] << 16 |
		       (uint32_t)blk[4 * i + 2] << 8 | blk[4 * i + 3];
	for (i = 16; i < 64; i++)
		w[i] = w[i - 16] + (ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3)) +
		       w[i - 7] + (ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10));
	a = h[0]; b = h[1]; c = h[2]; d = h[3]; e = h[4]; f = h[5]; g = h[6]; hh = h[7];
	for (i = 0; i < 64; i++) {
		uint32_t t1 = hh + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] + w[i];
		uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));

		hh = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
	}
#undef ROR
	h[0] += a; h[1] += b; h[2] += c; h[3] += d;
	h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
}

static void sha256_init(struct sha256 *s)
{
	static const uint32_t h0[8] = { 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
					0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 };

	memcpy(s->h, h0, sizeof(h0));
	s->bytes = 0;
	s->n = 0;
}

static void sha256_update(struct sha256 *s, const uint8_t *p, size_t len)
{
	s->bytes += len;
	while (len) {
		size_t k = 64 - s->n < len ? 64 - s->n : len;

		memcpy(s->blk + s->n, p, k);
		s->n += k;
		p += k;
		len -= k;
		if (s->n == 64) {
			sha256_block(s->h, s->blk);
			s->n = 0;
		}
	}
}

static void sha256_hex(struct sha256 *s, char out[65])
{
	uint64_t bits = s->bytes * 8;
	uint8_t pad = 0x80, z = 0, len[8];
	int i;

	sha256_update(s, &pad, 1);
	while (s->n != 56)
		sha256_update(s, &z, 1);
	for (i = 0; i < 8; i++)
		len[i] = (uint8_t)(bits >> (56 - 8 * i));
	sha256_update(s, len, 8);
	for (i = 0; i < 8; i++)
		snprintf(out + 8 * i, 9, "%08x", (unsigned)s->h[i]);
}

/* sha256 and size of a file; 0 or a negative errno. */
static int file_sha256(const char *path, char hex[65], uint64_t *size)
{
	static uint8_t buf[32 * 1024]; /* static: no large stack or heap use (NOMMU) */
	struct sha256 s;
	ssize_t n;
	int fd = open(path, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return -errno;
	sha256_init(&s);
	while ((n = read(fd, buf, sizeof(buf))) > 0)
		sha256_update(&s, buf, (size_t)n);
	if (n < 0) {
		n = -errno;
		close(fd);
		return (int)n;
	}
	close(fd);
	*size = s.bytes;
	sha256_hex(&s, hex);
	return 0;
}

/* "state:<system>/<file>": <file> in the system's save folder
 * (/mnt/sd/save/<id>/, where the pause menu's Save State writes
 * <game>.sta), letter case ignored; "state:/path": that file.
 * 0 and the path, -EINVAL for a bad spec, else -ENOENT and the like. */
static int resolve_state_spec(const char *spec, char *out, size_t n)
{
	char sysname[128], dir[FROG_PATH_MAX];
	const char *slash = strchr(spec, '/');
	int sys;

	if (spec[0] == '/') {
		if ((size_t)snprintf(out, n, "%s", spec) >= n)
			return -ENAMETOOLONG;
		return is_file(out) ? 0 : -ENOENT;
	}
	if (!slash || slash == spec || (size_t)(slash - spec) >= sizeof(sysname) || !slash[1])
		return -EINVAL;
	memcpy(sysname, spec, (size_t)(slash - spec));
	sysname[slash - spec] = 0;
	sys = frog_sys_from_dirname(sysname);
	if (sys < 0)
		return -EINVAL;
	if ((size_t)snprintf(dir, sizeof(dir), "%s/%s", FROG_SAVE_DIR, frog_systems[sys].id) >= sizeof(dir))
		return -ENAMETOOLONG;
	return resolve_ci(dir, slash + 1, out, n);
}

/* Takes the job's "state:" token (at most one, after the ROM) out of
 * jb.tok and resolves it into jb.state.  0: no token or found; -1: a SKIP
 * (bad token, or status no-state: the file is not there) was written. */
static int take_state_token(struct result *r)
{
	const char *spec = NULL;
	int i, k, rc;

	jb.state[0] = 0;
	for (i = 2; i < jb.ntok; i++) {
		if (strncmp(jb.tok[i], "state:", 6))
			continue;
		if (spec) {
			skip(r, "bad job: more than one state: token");
			return -1;
		}
		spec = jb.tok[i] + 6;
		for (k = i; k + 1 < jb.ntok; k++)
			jb.tok[k] = jb.tok[k + 1];
		jb.ntok--;
		jb.tok[jb.ntok] = NULL;
		i--;
	}
	if (!spec)
		return 0;
	if (jb.tool) {
		skip(r, "bad job: a tool job takes no state: token");
		return -1;
	}
	rc = resolve_state_spec(spec, jb.state, sizeof(jb.state));
	if (rc == -EINVAL) {
		skip(r, "bad job: \"state:%s\" is not state:<system>/<file> or state:/<path>", spec);
		return -1;
	}
	if (rc) {
		/* not a failure: this card has no such state (yet) */
		emit("SKIP no state=%s (%s): save one in that game with the pause menu's "
		     "Save State, or remove the job (README-bench.txt, states.fbench)\n", spec, strerror(-rc));
		r->state = ST_SKIP;
		snprintf(r->status, sizeof(r->status), "no-state");
		jb.state[0] = 0;
		return -1;
	}
	return 0;
}

/* "# state file=... bytes=... sha256=..." for the record (before the job
 * runs, outside its timed window). */
static void state_record(void)
{
	char hex[65];
	uint64_t size = 0;
	int rc = file_sha256(jb.state, hex, &size);

	if (rc)
		emit("# state file=%s error=%d\n", jb.state, rc);
	else
		emit("# state file=%s bytes=%llu sha256=%s\n", jb.state, (unsigned long long)size, hex);
}

/* "live:any rom:A rom:B ... OPTIONS" becomes "live:<core> rom:X OPTIONS" with
 * the first game that is there.  Returns 0, or -1 after a SKIP line. */
static int choose_rom(struct result *r)
{
	int i, n = 1, sys;

	while (n < jb.ntok && !strncmp(jb.tok[n], "rom:", 4))
		n++;
	for (i = 1; i < n; i++) {
		char path[FROG_PATH_MAX];

		if (resolve_rom_spec(jb.tok[i] + 4, &sys, path, sizeof(path)))
			continue;
		snprintf(jb.any_bin, sizeof(jb.any_bin), "live:%s", frog_systems[sys].core);
		jb.tok[0] = jb.any_bin;
		jb.tok[1] = jb.tok[i];
		memmove(&jb.tok[2], &jb.tok[n], (size_t)(jb.ntok - n) * sizeof(jb.tok[0]));
		jb.ntok -= n - 2;
		emit("# game: %s %s\n", jb.any_bin, jb.tok[1]);
		return 0;
	}
	skip(r, "missing rom: none of the job's games is on the card");
	return -1;
}

/* Builds jb.argv for a job line.  Returns 0 when it can run, else writes
 * a SKIP line into the results and returns -1. */
static int prepare_job(const char *jobdir, struct result *r)
{
	const char *bin, *romtok;
	const int live = !strncmp(jb.tok[0], "live:", 5);
	int rc, i, na = 0, is_rom_spec;

	jb.live_s = 0;
	jb.tear = 0;
	if (!strcmp(jb.tok[0], "live:any") && choose_rom(r) < 0)
		return -1;
	bin = jb.tok[0];
	romtok = jb.tok[1];
	is_rom_spec = !strncmp(romtok, "rom:", 4);
	jb.player = live || !strncmp(bin, "player:", 7);
	jb.tool = !strncmp(bin, "tool:", 5);
	jb.sys = -1;
	jb.extracted[0] = 0;
	snprintf(r->bin, sizeof(r->bin), "%s",
		 jb.player ? bin : !strncmp(base_name(bin), "frogbench-", 10) ? base_name(bin) + 10
										: base_name(bin));
	scpy(r->romtok, sizeof(r->romtok), romtok);
	scpy(r->rom, sizeof(r->rom), base_name(is_rom_spec ? romtok + 4 : romtok));
	jb.a_pad[0] = 0;
	if (take_state_token(r) < 0)
		return -1;

	if (jb.player) {
		const char *core = strchr(bin, ':') + 1;
		unsigned frames = DEFAULT_FRAMES, warmup = DEFAULT_WARMUP, pause = 0;

		if (!known_core(core)) {
			skip(r, "bad job: unknown core \"%s\" (gambatte, quicknes, picodrive, "
				"snes9x2005, gpsp_multicore, pce_fast)", core);
			return -1;
		}
		if (!is_rom_spec) {
			skip(r, "bad job: a %s job needs a rom:<system>/<file> ROM", live ? "live" : "player");
			return -1;
		}
		for (i = 2; i < jb.ntok; i++) {
			const char *a = jb.tok[i];

			if (!strncmp(a, "--system=", 9)) {
				skip(r, "bad job: --system= is not allowed in a player job "
					"(the player finds the BIOS itself)");
				return -1;
			} else if (!live && !strncmp(a, "--warmup=", 9) && !parse_count(a + 9, &warmup)) {
				continue;
			} else if (!live && !strncmp(a, "--frames=", 9) && !parse_count(a + 9, &frames)) {
				continue;
			} else if (live && !strncmp(a, "--seconds=", 10) && !jb.live_s &&
				   !parse_count(a + 10, &jb.live_s) && jb.live_s && jb.live_s <= LIVE_MAX_S) {
				continue;
			} else if (live && !strncmp(a, "--pause=", 8) && !pause &&
				   !parse_count(a + 8, &pause) && pause) {
				continue;
			} else if (live && !strcmp(a, "--tear-check") && !jb.tear) {
				jb.tear = r->tear = 1;
				continue;
			} else if (!strncmp(a, "--pad=", 6) && a[6] && !jb.a_pad[0] &&
				   (size_t)snprintf(jb.a_pad, sizeof(jb.a_pad), "--bench-pad=%s", a + 6) <
					   sizeof(jb.a_pad)) {
				continue;
			}
			if (live)
				skip(r, "bad job: a live job takes only --seconds=N (1 to %d), --pause=P, "
					"--tear-check, --pad=SPEC and a state: token, once each, not \"%s\"", LIVE_MAX_S, a);
			else
				skip(r, "bad job: a player job takes only --warmup=N, --frames=N, --pad=SPEC "
					"and a state: token, not \"%s\"", a);
			return -1;
		}
		if (jb.tear && pause) {
			skip(r, "bad job: --tear-check has no --pause=");
			return -1;
		}
		if (live && (!jb.live_s || pause >= jb.live_s)) {
			skip(r, jb.live_s ? "bad job: --pause= must be less than --seconds=" :
			     "bad job: a live job needs --seconds=N");
			return -1;
		}
		rc = resolve_rom_spec(romtok + 4, &jb.sys, jb.rom, sizeof(jb.rom));
		if (jb.sys < 0) {
			skip(r, "missing rom=%s reason=no-such-system", romtok);
			return -1;
		}
		if (strcmp(frog_systems[jb.sys].core, core)) {
			skip(r, "bad job: %s cannot run %s ROMs (that is %s%s)", bin,
			     frog_systems[jb.sys].id, live ? "live:" : "player:", frog_systems[jb.sys].core);
			return -1;
		}
		if (rc) {
			skip(r, "missing rom=%s", romtok);
			return -1;
		}
		scpy(r->rom, sizeof(r->rom), base_name(jb.rom));
		snprintf(jb.exe, sizeof(jb.exe), "%s/frog2000-%s", FROG_CORES_DIR, core);
		if (access(jb.exe, X_OK)) {
			skip(r, "missing bin=%s", jb.exe);
			return -1;
		}
		{
			char key[FROG_PATH_MAX], name[FROG_PATH_MAX];

			frog_rom_key(base_name(jb.rom), key, sizeof(key));
			frog_display_name(base_name(jb.rom), name, sizeof(name));
			snprintf(jb.a_sys, sizeof(jb.a_sys), "--system=%s", frog_systems[jb.sys].id);
			snprintf(jb.a_rom, sizeof(jb.a_rom), "--rom=%s", jb.rom);
			snprintf(jb.a_key, sizeof(jb.a_key), "--key=%s", key);
			snprintf(jb.a_name, sizeof(jb.a_name), "--name=%s", name);
			if (!live)
				snprintf(jb.a_bench, sizeof(jb.a_bench), "--bench=%u,%u", frames, warmup);
			else if (pause)
				snprintf(jb.a_bench, sizeof(jb.a_bench), "--live=%u,%u", jb.live_s, pause);
			else
				snprintf(jb.a_bench, sizeof(jb.a_bench), "--live=%u", jb.live_s);
			/* as the launcher's launch_game() */
			snprintf(jb.a_batt, sizeof(jb.a_batt), "--batt=%u", (unsigned)frog_batt_seed(&batt));
		}
		jb.argv[na++] = jb.exe;
		jb.argv[na++] = jb.a_sys;
		jb.argv[na++] = jb.a_rom;
		jb.argv[na++] = jb.a_key;
		jb.argv[na++] = jb.a_name;
		if (live)
			jb.argv[na++] = jb.a_batt;
		jb.argv[na++] = jb.a_bench;
		if (jb.state[0]) {
			snprintf(jb.a_state, sizeof(jb.a_state), "--bench-state=%s", jb.state);
			jb.argv[na++] = jb.a_state;
			state_record();
		}
		if (jb.a_pad[0])
			jb.argv[na++] = jb.a_pad;
		if (jb.tear)
			jb.argv[na++] = "--tear-check";
		jb.argv[na] = NULL;
		return 0;
	}

	if (jb.tool) {
		const char *name = bin + 5;

		if (!name[0] || strchr(name, '/')) {
			skip(r, "bad job: tool:<name> names a program in %s", FROG_BENCH_BIN);
			return -1;
		}
		snprintf(jb.exe, sizeof(jb.exe), "%s/%s", FROG_BENCH_BIN, name);
		if (access(jb.exe, X_OK)) {
			skip(r, "missing bin=%s", jb.exe);
			return -1;
		}
		jb.argv[na++] = jb.exe;
		for (i = 2; i < jb.ntok; i++)
			jb.argv[na++] = jb.tok[i];
		jb.argv[na] = NULL;
		return 0;
	}

	/* headless frogbench */
	if (is_rom_spec) {
		rc = resolve_rom_spec(romtok + 4, &jb.sys, jb.rom, sizeof(jb.rom));
		if (rc) {
			skip(r, jb.sys < 0 ? "missing rom=%s reason=no-such-system" : "missing rom=%s",
			     romtok);
			return -1;
		}
	} else if (romtok[0] == '/') {
		if (!is_file(romtok) || (size_t)snprintf(jb.rom, sizeof(jb.rom), "%s", romtok) >=
						sizeof(jb.rom)) {
			skip(r, "missing rom=%s", romtok);
			return -1;
		}
	} else if (resolve_ci(jobdir, romtok, jb.rom, sizeof(jb.rom))) {
		skip(r, "missing rom=%s", romtok);
		return -1;
	}
	scpy(r->rom, sizeof(r->rom), base_name(jb.rom));
	if (bin[0] == '/')
		snprintf(jb.exe, sizeof(jb.exe), "%s", bin);
	else
		snprintf(jb.exe, sizeof(jb.exe), "%s/%s", FROG_BENCH_BIN, bin);
	if (access(jb.exe, X_OK)) {
		skip(r, "missing bin=%s", jb.exe);
		return -1;
	}
	if (frog_is_zip(jb.rom)) {
		static const char *const all_exts[] = { ".gba", ".sfc", ".smc", ".gbc", ".gb", ".cgb",
							".nes", ".gen", ".md", ".smd", ".bin", NULL };
		const char *const *exts = jb.sys >= 0 ? frog_systems[jb.sys].zip_exts : all_exts;
		char inner[FROG_PATH_MAX];
		const char *ib;
		uint32_t usize = 0;

		rc = frog_zip_find(jb.rom, exts, inner, sizeof(inner), &usize);
		ib = base_name(inner);
		if (!rc && frog_mkdirs(RUN_SD_TMP) < 0)
			rc = -errno;
		/* no name, a hidden one, or one no file system takes: rom.EXT */
		if (!rc && (!ib[0] || ib[0] == '.' || strlen(ib) > NAME_MAX ||
			    (size_t)snprintf(jb.extracted, sizeof(jb.extracted), "%s/%s", RUN_SD_TMP, ib) >=
				    sizeof(jb.extracted)))
			snprintf(jb.extracted, sizeof(jb.extracted), "%s/rom%s", RUN_SD_TMP,
				 strrchr(ib, '.') ? strrchr(ib, '.') : "");
		if (!rc)
			rc = frog_zip_extract_to(jb.rom, exts, jb.extracted, inner, sizeof(inner));
		if (rc == -EBADMSG) {
			/* once more without the page cache: the 7.1.4 SF2000
			 * kernel corrupts a cached page at 0x013f0000 (see
			 * player/content.c crc_failed) */
			emit("# zip crc mismatch: dropping the page cache, reading again\n");
			sync_out();
			sync();
			(void)frog_mem_drop_caches();
			rc = frog_zip_extract_to(jb.rom, exts, jb.extracted, inner, sizeof(inner));
		}
		if (rc) {
			jb.extracted[0] = 0;
			skip(r, "zip error=%d rom=%s (%s)", rc, romtok, strerror(-rc));
			return -1;
		}
		emit("# zip %s -> %s (%lu bytes)\n", jb.rom, jb.extracted, (unsigned long)usize);
	}
	jb.argv[na++] = jb.exe;
	jb.argv[na++] = jb.extracted[0] ? jb.extracted : jb.rom;
	for (i = 2; i < jb.ntok && na < MAX_ARGS + 6; i++) {
		const char *a = jb.tok[i];

		if (!strncmp(a, "--system=", 9)) {
			int copied = copy_sys_dir(a + 9);

			emit("# system dir %s -> %s (%d file%s copied)\n", a + 9, RUN_SYS, copied,
			     copied == 1 ? "" : "s");
			snprintf(jb.a_sysdir, sizeof(jb.a_sysdir), "--system=%s", RUN_SYS);
			jb.argv[na++] = jb.a_sysdir;
			continue;
		}
		jb.argv[na++] = jb.tok[i];
	}
	if (jb.state[0]) {
		snprintf(jb.a_state, sizeof(jb.a_state), "--state=%s", jb.state);
		jb.argv[na++] = jb.a_state;
		state_record();
	}
	jb.argv[na] = NULL;
	return 0;
}

static void label_for_screen(const struct result *r)
{
	static char binline[96];

	if (jb.tear)
		snprintf(binline, sizeof(binline), "Tear check, %u s", jb.live_s);
	else if (jb.live_s)
		snprintf(binline, sizeof(binline), "Live, %u s: %s", jb.live_s, r->bin + 5);
	else if (jb.player)
		snprintf(binline, sizeof(binline), "In player: %s", r->bin + 7);
	else if (jb.tool)
		snprintf(binline, sizeof(binline), "Tool: %s", r->bin + 5);
	else
		snprintf(binline, sizeof(binline), "Headless: %s", r->bin);
	pg.bin = binline;
	if (jb.sys >= 0)
		frog_display_name(base_name(jb.rom), pg.rom, sizeof(pg.rom));
	else
		scpy(pg.rom, sizeof(pg.rom), base_name(jb.rom));
}

/* vfork + execve of jb.argv with stdout/stderr = the results file and cwd
 * RUN_TMP.  Kept out of run_job so no local there is live across vfork. */
static pid_t __attribute__((noinline)) spawn_job(void)
{
	pid_t pid = vfork();

	if (pid == 0) {
		/* NOMMU vfork child: only dup2/chdir/execve/_exit */
		dup2(out_fd, 1);
		dup2(out_fd, 2);
		(void)!chdir(RUN_TMP);
		execve(jb.exe, jb.argv, environ);
		_exit(FROG_EXIT_EXECFAIL);
	}
	return pid;
}

/* Shows the caption before a player job for ms milliseconds (B and the
 * battery are polled).  Returns 0, -1 when B stopped the run there (the
 * player is not started) or -2 at battery CUTOFF.  Runs before run_job's
 * timed window. */
static int show_caption(long ms)
{
	uint64_t t = frog_now_us(), end = t + (uint64_t)ms * 1000u, now;
	int rc = 0;

	pg.caption = 1;
	draw_caption(jb.live_s != 0, jb.tear);
	frog_mark("bench caption n=%u presents=%u hold_ms=%ld t_us=%llu", pg.done + pg.notrun + 1, presents,
		  ms, (unsigned long long)t);
	while ((now = frog_now_us()) < end) {
		if (pad_events(now) & FROG_BTN_B) {
			stop_req = 1;
			frog_mark("bench stop requested (caption: the player is not started)");
			rc = -1;
			break;
		}
		frog_batt_tick(&batt, now);
		if (batt.level == FROG_BATT_CUTOFF) {
			rc = -2;
			break;
		}
		if (batt.bars != pg.shown_bars || (int)batt.level != pg.shown_level) {
			draw_header();
			present_rows(0, 20);
		}
		t += 50000u;
		frog_sleep_until_us(t < end ? t : end);
	}
	pg.caption = 0;
	return rc;
}

/* The job's ROM size: the extracted file, a player job's zip entry, or
 * the file; 0 when unknown. */
static size_t job_rom_bytes(void)
{
	struct stat st;
	uint32_t usize = 0;

	if (jb.extracted[0])
		return stat(jb.extracted, &st) == 0 ? (size_t)st.st_size : 0;
	if (frog_is_zip(jb.rom))
		return jb.sys >= 0 && frog_zip_find(jb.rom, frog_systems[jb.sys].zip_exts, NULL, 0,
						    &usize) == 0 ? usize : 0;
	return stat(jb.rom, &st) == 0 ? (size_t)st.st_size : 0;
}

/* "# mem <when> ..." (frog_zip.h); before a job also drops the page cache
 * unless frog_mem_rom_fits (a free 16 MiB block, and two blocks of the
 * ROM's order: frogbench's or the player's copy and the core's). */
static void mem_log(const char *when, int prepare)
{
	frog_meminfo_t m;
	char line[200];

	if (frog_meminfo(&m) < 0)
		return;
	frog_meminfo_line(&m, line, sizeof(line));
	emit("# mem %s %s\n", when, line);
	if (prepare && !frog_mem_rom_fits(&m, job_rom_bytes())) {
		int rc;
		size_t rom = job_rom_bytes();

		sync_out();
		sync();
		rc = frog_mem_drop_caches();
		(void)frog_meminfo(&m);
		frog_meminfo_line(&m, line, sizeof(line));
		emit("# mem drop_caches rc=%d %s\n", rc, line);
		/* NOMMU, no compaction: nothing more can be freed.  Said here so
		 * that a failure of the job reads as what it is; the job still
		 * runs (the player and the Frog2000 headless binaries need less:
		 * one copy, or they end with FROG_EXIT_NOMEM). */
		if (!frog_mem_rom_fits(&m, rom))
			emit("# mem low: still no room for two copies of the %zu-byte ROM and a 16 MiB "
			     "block (an unchanged baseline binary may run out of memory)\n", rom);
	}
}

/* A Frog2000 headless binary (frogbench-<core>-frog2000): it exits with
 * FROG_EXIT_NOMEM when the core's operator new fails (frogbench.c); the
 * baselines' exit codes mean nothing of the kind. */
/*
 * A Frog2000-built headless frogbench: frogbench-<core>-frog2000, or a Frog2000
 * frogbench.c reference link frogbench-<core>-ref<N> (states.fbench's
 * frogbench-snes9x2005-ref6).  Their crashes are never retried as baselines.
 */
static int job_is_frog2000_headless(void)
{
	const char *b = base_name(jb.exe);
	const char *r = strrchr(b, '-');
	size_t n = strlen(b);

	if (jb.player)
		return 0;
	if (n > 9 && !strcmp(b + n - 9, "-frog2000"))
		return 1;
	if (r && !strncmp(r, "-ref", 4) && r[4]) {
		for (r += 4; *r >= '0' && *r <= '9'; r++)
			;
		return !*r;
	}
	return 0;
}

/*
 * After a tool job, however it ended: put the snd_sf2000 "volume" parameter
 * (kernel patch 0007) back to the board default.  bench/audiotest sets it
 * while it plays and restores it itself, but not when it is killed here
 * (job timeout); every later game would then play at the test's level
 * until a reboot (the driver reads the parameter at each prepare).  Frog2000
 * mounts no sysfs: use /sys if it is there, else the mount audiotest makes
 * (left behind when it was killed) or a mount of our own, and unmount it.
 */
#define TOOL_SYSFS "/tmp/audiotest-sys"
#define TOOL_VOLUME "/module/snd_sf2000/parameters/volume"
static void tool_audio_reset(void)
{
	char path[64];
	struct stat st;
	int fd, mounted = 0, rc = -1;

	if (!stat("/sys/module", &st)) {
		snprintf(path, sizeof(path), "/sys%s", TOOL_VOLUME);
	} else {
		mkdir(TOOL_SYSFS, 0755);
		if (stat(TOOL_SYSFS "/module", &st) &&
		    mount("sysfs", TOOL_SYSFS, "sysfs", 0, "")) {
			frog_mark("bench tool audio reset rc=nosysfs");
			return;
		}
		mounted = 1;
		snprintf(path, sizeof(path), TOOL_SYSFS "%s", TOOL_VOLUME);
	}
	fd = open(path, O_WRONLY | O_CLOEXEC);
	if (fd < 0) {
		rc = -errno; /* -ENOENT: a kernel without patch 0007 */
	} else {
		rc = write(fd, "-1\n", 3) == 3 ? 0 : -errno;
		close(fd);
	}
	if (mounted)
		while (!umount(TOOL_SYSFS)) /* ours and a killed tool's */
			;
	frog_mark("bench tool audio reset rc=%d", rc);
}

/* Runs jb.argv; fills r from the exit status and the output.  The caller
 * has set pg.bin/pg.rom (label_for_screen) and pg.job_start; captioned:
 * the caption is on the screen (a player job), leave it there. */
/*
 * Kernel messages of a failed job.  /dev/kmsg is opened (at its end) just
 * before the job starts; when the job fails, what the kernel logged while it
 * ran goes into the results as "# klog <message>" lines (the last KLOG_LINES
 * of them): for a crash the MIPS fault handler's "do_page_fault(): sending
 * SIGSEGV to <prog> for invalid read access from <addr>", "epc = <pc>" and
 * "ra = <addr>" lines, for a failed allocation the allocator's report.
 */
#define KLOG_LINES 24
#define KLOG_TEXT  200

static int klog_open(void)
{
	int fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);

	if (fd >= 0 && lseek(fd, 0, SEEK_END) < 0) {
		close(fd);
		fd = -1;
	}
	return fd;
}

static void klog_emit(int fd)
{
	static char ring[KLOG_LINES][KLOG_TEXT + 1];
	char rec[1024];
	unsigned n = 0, i, guard = 0;

	if (fd < 0) {
		emit("# klog unavailable (no /dev/kmsg)\n");
		return;
	}
	for (;;) {
		ssize_t k = read(fd, rec, sizeof(rec) - 1);
		char *msg;

		if (k < 0 && errno == EPIPE && guard++ < 64)
			continue; /* overwritten records: on with the oldest kept */
		if (k <= 0)
			break;
		rec[k] = 0;
		msg = strchr(rec, ';'); /* "prio,seq,usec,flags;text\n[ KEY=value\n]" */
		if (!msg)
			continue;
		msg++;
		msg[strcspn(msg, "\n")] = 0;
		scpy(ring[n % KLOG_LINES], sizeof(ring[0]), msg);
		n++;
	}
	if (!n) {
		emit("# klog: no kernel messages while the job ran\n");
		return;
	}
	if (n > KLOG_LINES)
		emit("# klog: %u earlier kernel messages not shown\n", n - KLOG_LINES);
	for (i = n > KLOG_LINES ? n - KLOG_LINES : 0; i < n; i++)
		emit("# klog %s\n", ring[i % KLOG_LINES]);
}

/* A fresh working directory for a second run of the same job: the first
 * run's files gone, its --system= dirs copied again. */
static void job_dir_again(void)
{
	int i;

	empty_dir(RUN_TMP, 0);
	for (i = 2; i < jb.ntok; i++) {
		if (!strncmp(jb.tok[i], "--system=", 9)) {
			int copied = copy_sys_dir(jb.tok[i] + 9);

			emit("# system dir %s -> %s (%d file%s copied)\n", jb.tok[i] + 9, RUN_SYS,
			     copied, copied == 1 ? "" : "s");
		}
	}
}

/* A live job in one line: "live ok", or only what was wrong. */
static void live_verdict(struct result *r)
{
	char *v = r->verdict;
	const size_t n = sizeof(r->verdict);
	size_t k = 0;

#define BAD(...) do { if (k < n) k += (size_t)snprintf(v + k, n - k, __VA_ARGS__); } while (0)
	v[0] = 0;
	if (r->state != ST_OK)
		BAD(" ended=%s", r->status);
	if (r->gaps)
		BAD(" gaps=%u longest_ms=%u", r->gaps, r->gap_us / 1000u);
	if (r->faults || r->ge_down)
		BAD(" faults=%u%s", r->faults, r->ge_down ? " engine=off" : "");
	if (r->have_display && strncmp(r->ran, "smooth", 6))
		BAD(" screen=%s", r->ran);
	if (r->have_display && strcmp(r->follow, "-"))
		BAD(" follow=%s", r->follow);
	if (r->state == ST_OK && !r->have_display)
		BAD(" display=none");
	if (r->tear && r->tear != TEAR_STEPS + 1)
		BAD(" tear_steps=%d", r->tear - 1);
	if (r->have_live && strcmp(r->snd, "ok"))
		BAD(" snd=%s", r->snd);
	if (r->snd_low)
		BAD(" sound_low=%u", r->snd_low);
	if (r->have_pct && r->pct < 98.0)
		BAD(" speed=%.1f%%", r->pct);
#undef BAD
	if (!v[0])
		snprintf(v, n, " ok");
	emit("# verdict job=%u live%s\n", pg.done + pg.notrun + 1, v);
}

/* Runs the job once; returns the signal that killed it when that is a crash
 * (SIGSEGV, SIGBUS, SIGILL), else 0. */
static int run_job_once(long timeout_s, struct result *r, int captioned)
{
	const uint64_t poll_us = jb.live_s ? LIVE_POLL_US : POLL_US;
	pid_t pid, w = -1;
	int klog = -1, crash = 0;
	int status = 0, timed_out = 0, battery_kill = 0, exec_ok, eo = 0;
	uint64_t start, next;
	off_t from, to;
	unsigned presents_before;

	if (jb.live_s && timeout_s > (long)jb.live_s + LIVE_EXTRA_S)
		timeout_s = (long)jb.live_s + LIVE_EXTRA_S;
	(void)frog_mkdirs(RUN_SAVE);
	emit_argv("# exec ", jb.argv);
	mem_log("before", 1);
	/* execve needs one free block for the program's whole image (8 MiB
	 * for PicoDrive's player); without it the job would die before main */
	exec_ok = frog_mem_exec_prepare(jb.exe, &eo);
	if (!exec_ok)
		emit("# not enough memory to start the job: no free block of order %d "
		     "(after drop_caches)\n", eo);
	batt_sample();
	batt_log("start");
	sync_out();
	from = lseek(out_fd, 0, SEEK_END);

	if (!captioned)
		draw_all(frog_now_us());
	if (jb.player || jb.tool) {
		/* exactly one program owns the screen: the player (or tool) */
		screen_close();
		frog_mark("bench fb closed for player presents=%u", presents);
	}
	presents_before = presents;
	frog_mark("bench job start n=%u kind=%s fb=%s presents=%u exe=\"%s\"", pg.done + pg.notrun + 1,
		  jb.live_s ? "live" : jb.player ? "player" : jb.tool ? "tool" : "headless", fb_open ? "open" : "closed", presents, jb.exe);

	klog = klog_open();
	start = frog_now_us();
	pid = exec_ok ? spawn_job() : -1;
	next = start + poll_us;
	if (pid > 0) {
		for (;;) {
			uint64_t now;

			w = waitpid(pid, &status, WNOHANG);
			if (w == pid || (w < 0 && errno != EINTR))
				break;
			frog_sleep_until_us(next);
			now = frog_now_us();
			next = next + poll_us > now ? next + poll_us : now + poll_us;
			if (!jb.player && !jb.tool) {
				uint32_t ev;
				int footer = 0;

				frog_batt_tick(&batt, now);
				ev = pad_events(now);
				if ((ev & FROG_BTN_B) && !stop_req) {
					stop_req = 1;
					footer = 1;
					frog_mark("bench stop requested");
				}
				redraw_tick(now, footer);
				if (batt.level == FROG_BATT_CUTOFF && !battery_kill) {
					kill(pid, SIGKILL);
					battery_kill = 1;
				}
			}
			if (!timed_out && now - start >= (uint64_t)timeout_s * 1000000u) {
				kill(pid, SIGKILL);
				timed_out = 1;
			}
		}
	}
	if (jb.player) {
		frog_mark("bench player done presents=%u (before %u)", presents, presents_before);
		/* the player emptied its own /tmp/frog2000 unless it crashed */
		empty_dir(FROG_TMP_ROM_DIR, 0);
		screen_open();
		pad_reset();
	} else if (jb.tool) {
		frog_mark("bench tool done");
		tool_audio_reset();
		screen_open();
		pad_reset();
	}
	if (battery_kill)
		cutoff = 1;
	to = lseek(out_fd, 0, SEEK_END);
	parse_output(from, to, r);

	r->state = ST_FAIL;
	if (!exec_ok) {
		snprintf(r->status, sizeof(r->status), "nomem");
	} else if (pid < 0) {
		emit("# vfork failed errno=%d\n", errno);
		snprintf(r->status, sizeof(r->status), "vfork-failed");
	} else if (w < 0) {
		emit("# waitpid failed errno=%d\n", errno);
		snprintf(r->status, sizeof(r->status), "wait-failed");
	} else if (timed_out) {
		emit("# job timed out after %ld s and was killed\n", timeout_s);
		snprintf(r->status, sizeof(r->status), "timeout");
	} else if (WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT && r->bad_alloc) {
		/* an uncaught std::bad_alloc: out of memory, not an emulator bug
		 * (a baseline binary; the Frog2000 ones exit with FROG_EXIT_NOMEM) */
		emit("# job killed by signal %d after std::bad_alloc: not enough memory to load "
		     "the game\n", WTERMSIG(status));
		snprintf(r->status, sizeof(r->status), "nomem");
	} else if (WIFSIGNALED(status)) {
		emit("# job killed by signal %d\n", WTERMSIG(status));
		snprintf(r->status, sizeof(r->status), "signal=%d", WTERMSIG(status));
		if (WTERMSIG(status) == SIGSEGV || WTERMSIG(status) == SIGBUS ||
		    WTERMSIG(status) == SIGILL)
			crash = WTERMSIG(status);
	} else if ((jb.player || job_is_frog2000_headless()) && WEXITSTATUS(status) == FROG_EXIT_NOMEM) {
		emit("# job exit status %d: not enough memory to load the game\n", WEXITSTATUS(status));
		snprintf(r->status, sizeof(r->status), "nomem");
	} else if (WEXITSTATUS(status)) {
		emit("# job exit status %d\n", WEXITSTATUS(status));
		snprintf(r->status, sizeof(r->status), "exit=%d", WEXITSTATUS(status));
	} else if (jb.tool) {
		r->state = ST_OK; /* a tool job has no frame times */
		snprintf(r->status, sizeof(r->status), "ok");
	} else if (jb.live_s && r->have_live) {
		r->state = ST_OK;
		snprintf(r->status, sizeof(r->status), "ok");
	} else if (jb.live_s) {
		/* it ended before its time */
		emit("# job exit status 0 but no live line\n");
		snprintf(r->status, sizeof(r->status), "no-result");
	} else if (!r->have_mean || !r->have_pct) {
		emit("# job exit status 0 but no frame_us/realtime_pct line\n");
		snprintf(r->status, sizeof(r->status), "no-result");
	} else {
		r->state = ST_OK;
		snprintf(r->status, sizeof(r->status), "ok");
	}
	if (r->state == ST_FAIL && exec_ok && pid > 0)
		klog_emit(klog);
	if (klog >= 0)
		close(klog);
	emit("# job time_s=%.1f\n", (double)(frog_now_us() - start) / 1e6);
	mem_log("after", 0);
	if (jb.live_s) {
		live_verdict(r);
	} else {
		run_us_total += frog_now_us() - pg.job_start;
		run_count++;
	}
	batt_sample();
	batt_log("end");
	sync_out();
	return crash;
}

/*
 * A baseline (an unchanged binary: not a Frog2000 headless one, not the
 * player, not a tool) that crashes runs once more, in a fresh working
 * directory, and both runs stay in the results: the first run's lines, its
 * "# klog" lines and a "# retry" line, then the second run.  The job's
 * status is the second run's; its "# result" line carries
 * "retried=<first status>" and the summary lists it.  Why:
 * the stock gpSP core (frogbench-gpsp-multicore-shipped, byte for byte the
 * binary of the passing runs of 12-15 and 12-16) died with SIGSEGV within
 * its first frames of game code on three of four commercial ROMs, after a
 * page-cache drop had changed where its memory lay; the same job sequence
 * passes bit-exact in the QEMU board model (README-bench.txt, "Stock gpSP
 * crashes").  The status stays the plain second-run status ("ok" when it
 * passed: its numbers and hashes are a normal run's), so every reader of
 * the "# result" format keeps working; "# retried job=N first_run=..."
 * says what happened.  A crash of Frog2000's own binaries is never retried:
 * that is a Frog2000 bug to see.  "#!retry=0" in a job file turns this off.
 */
static int retry_crash = 1;

static void run_job(long timeout_s, struct result *r, int captioned)
{
	int crash = run_job_once(timeout_s, r, captioned);

	if (!crash || !retry_crash || jb.player || jb.tool || job_is_frog2000_headless() ||
	    stop_req || cutoff)
		return;
	{
		struct result first = *r;

		emit("# retry: a baseline binary crashed (%s); running it once more\n", first.status);
		memset(r, 0, sizeof(*r));
		scpy(r->bin, sizeof(r->bin), first.bin);
		scpy(r->rom, sizeof(r->rom), first.rom);
		scpy(r->romtok, sizeof(r->romtok), first.romtok);
		scpy(r->retried, sizeof(r->retried), first.status);
		job_dir_again();
		(void)run_job_once(timeout_s, r, captioned);
		emit("# retry: second run %s (first run %s)\n", r->status, first.status);
	}
}

/* ---- summary ---- */

/* mean ms and speed % as the table and the "# result" line print them */
static void result_numbers(const struct result *r, char *mean, char *pct, size_t n)
{
	snprintf(mean, n, "-");
	snprintf(pct, n, "-");
	if (r->have_mean)
		snprintf(mean, n, "%.3f", r->mean_us / 1000.0);
	if (r->have_pct)
		snprintf(pct, n, "%.1f", r->pct);
}

/* One line per finished job, written and fsynced as soon as the job ends,
 * so a power cut keeps every finished job's result even without the final
 * summary table (same values and order as a table row; the ROM last). */
static void emit_result(unsigned n, const struct result *r)
{
	char mean[16], pct[16];

	result_numbers(r, mean, pct, sizeof(mean));
	/* a crashed baseline's second run: said on its own line, so every
	 * reader of the fixed "# result" format keeps working */
	if (r->retried[0])
		emit("# retried job=%u first_run=%s second_run=%s\n", n, r->retried, r->status);
	emit("# result job=%u status=%s mean_ms=%s speed_pct=%s video_hash=%s audio_hash=%s "
	     "binary=%s rom=%s\n", n, r->status, mean, pct, r->have_hash ? r->vhash : "-",
	     r->have_hash ? r->ahash : "-", r->bin[0] ? r->bin : "-", r->rom[0] ? r->rom : "-");
}

static void write_summary(uint64_t now)
{
	unsigned i, j, ok = 0, sk = 0, fail = 0, nr = 0;
	char t[24];

	for (i = 0; i < nres; i++) {
		if (res[i].state == ST_OK)
			ok++;
		else if (res[i].state == ST_SKIP)
			sk++;
		else if (res[i].state == ST_NOTRUN)
			nr++;
		else
			fail++;
	}
	clock_text(t, sizeof(t), (long)((now - pg.t_start) / 1000000u));
	/* ran = ok + failed (started); skipped = missing ROM/program or a bad
	 * line; not_run = after a stop with B */
	emit("\n## summary jobs=%u ok=%u skipped=%u failed=%u not_run=%u ran=%u time=%s\n", nres, ok,
	     sk, fail, nr, ok + fail, t);
	if (nr)
		emit("# stopped with B: %u of %u jobs ran, %u not run\n", ok + fail, nres, nr);
	emit("%-4s %-10s %9s %8s %-16s %-16s %-28s %s\n", "job", "status", "mean_ms", "speed_%",
	     "video_hash", "audio_hash", "binary", "rom");
	for (i = 0; i < nres; i++) {
		const struct result *r = &res[i];
		char mean[16], pct[16];

		result_numbers(r, mean, pct, sizeof(mean));
		/* one token per column except the last (the ROM name) */
		emit("%-4u %-10s %9s %8s %-16s %-16s %-28s %s\n", i + 1, r->status, mean, pct,
		     r->have_hash ? r->vhash : "-", r->have_hash ? r->ahash : "-",
		     r->bin[0] ? r->bin : "-", r->rom[0] ? r->rom : "-");
	}
	if (nres == MAX_SUMMARY)
		emit("# (table limited to the first %u jobs)\n", MAX_SUMMARY);
	for (i = 0; i < nres; i++)
		if (res[i].retried[0])
			emit("# job %u: the baseline crashed (%s) and ran once more: %s\n", i + 1,
			     res[i].retried, res[i].status);
	if (live_jobs) {
		emit("\n## live jobs (play as from the menu)\n");
		for (i = 0; i < nres; i++)
			if (res[i].live)
				emit("job %-3u live%s  %s\n", i + 1,
				     res[i].verdict[0] ? res[i].verdict :
				     res[i].state == ST_SKIP ? " skipped" : " not run", res[i].rom);
	}
	/* the same ROM across binaries (baseline / Frog2000 headless / player) */
	emit("\n## speed by rom (realtime %%)\n");
	for (i = 0; i < nres; i++) {
		char line[1024];
		size_t k;

		if (!res[i].romtok[0])
			continue;
		for (j = 0; j < i; j++)
			if (!strcmp(res[j].romtok, res[i].romtok))
				break;
		if (j < i)
			continue;
		k = (size_t)snprintf(line, sizeof(line), "%s:", res[i].rom);
		for (j = i; j < nres && k < sizeof(line); j++) {
			const struct result *r = &res[j];

			if (strcmp(r->romtok, res[i].romtok))
				continue;
			if (r->state == ST_OK && r->have_pct)
				k += (size_t)snprintf(line + k, sizeof(line) - k, " %s %.1f;", r->bin, r->pct);
			else
				k += (size_t)snprintf(line + k, sizeof(line) - k, " %s %s;", r->bin, r->status);
		}
		if (k >= sizeof(line))
			k = sizeof(line) - 1;
		if (k && line[k - 1] == ';')
			line[k - 1] = 0;
		emit("%s\n", line);
	}
}

/* ---- the logs, in a list with live jobs ---- */

static off_t play_log_from;

/* Appends a file's bytes [from, to) to the results; blanks at the end of
 * the part are left out (the boot log is padded with them). */
static void copy_part(int fd, off_t from, off_t to)
{
	static char buf[8192];
	char c = 0;

	while (to > from && pread(fd, &c, 1, to - 1) == 1 && isspace((unsigned char)c))
		to--;
	while (from < to) {
		size_t want = (size_t)(to - from) < sizeof(buf) ? (size_t)(to - from) : sizeof(buf);
		ssize_t k = pread(fd, buf, want, from);

		if (k <= 0 || write(out_fd, buf, (size_t)k) != k)
			break;
		from += k;
	}
	emit("\n");
}

/* What this run added to frog2000-log.txt, and the boot log, into the
 * results: one file to send.  Both stay where they are, so a cut in here
 * loses nothing.  Over LOG_COPY_MAX the beginning and the end are kept. */
static void append_logs(void)
{
	struct stat st;
	char head[64];
	int fd;

	if (cutoff)
		return;
	fd = open(PLAY_LOG, O_RDONLY | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &st) < 0) {
		emit("\n## frog2000-log.txt: none\n");
	} else {
		off_t from = st.st_size >= play_log_from ? play_log_from : 0, n = st.st_size - from;

		emit("\n## frog2000-log.txt: the %ld bytes of this run%s\n", (long)n,
		     st.st_size > FROG_LOG_CAP ? " (the log is full: lines are missing)" : "");
		if (n > LOG_COPY_MAX) {
			copy_part(fd, from, from + LOG_COPY_MAX / 2);
			emit("# (%ld bytes left out; they are in system/frog2000-log.txt)\n",
			     (long)(n - LOG_COPY_MAX));
			copy_part(fd, st.st_size - LOG_COPY_MAX / 2, st.st_size);
		} else if (n) {
			copy_part(fd, from, st.st_size);
		}
	}
	if (fd >= 0)
		close(fd);
	fd = open(BOOT_LOG, O_RDONLY | O_CLOEXEC);
	if (fd < 0 || fstat(fd, &st) < 0) {
		emit("\n## frog2000-boot.log: none\n");
	} else if (pread(fd, head, sizeof(head), 0) == (ssize_t)sizeof(head) &&
		   !memcmp(head, "Frog2000 boot log (placeholder", 30)) {
		emit("\n## frog2000-boot.log: not written (no system/frog2000-debug file on this card)\n");
	} else {
		emit("\n## frog2000-boot.log\n");
		copy_part(fd, 0, st.st_size < LOG_COPY_MAX ? st.st_size : LOG_COPY_MAX);
	}
	if (fd >= 0)
		close(fd);
}

/* Counts a live job line's seconds (from the text: quoted names may hold
 * anything, so the last --seconds= counts) for the estimate. */
static unsigned line_seconds(const char *l, size_t n)
{
	static const char k[] = "--seconds=";
	unsigned v = 0;
	size_t i;

	for (i = 0; i + sizeof(k) - 1 < n; i++)
		if (!memcmp(l + i, k, sizeof(k) - 1))
			v = (unsigned)strtoul(l + i + sizeof(k) - 1, NULL, 10);
	return v <= LIVE_MAX_S ? v : 0;
}

/* ---- main ---- */

/* Leaves the final screen up until A, B or START (or hold_s seconds; -1:
 * the default, shorter on a card with system/frog2000-debug, or for ever when
 * the list has live jobs: nobody is there when it ends).  A run that the
 * battery ended never waits for ever: it shows why for the default time. */
static void hold_screen(long hold_s)
{
	const int forever = hold_s < 0 && live_jobs && !cutoff;
	uint64_t now, end, t;

	if (hold_s < 0)
		hold_s = frog_debug_enabled() ? HOLD_DEBUG_S : HOLD_S;
	t = frog_now_us();
	end = t + (uint64_t)hold_s * 1000000u;
	pad_reset();
	while ((now = frog_now_us()) < end || forever) {
		if (pad_events(now) & (FROG_BTN_A | FROG_BTN_B | FROG_BTN_START))
			break;
		frog_batt_tick(&batt, now);
		if (batt.bars != pg.shown_bars || (int)batt.level != pg.shown_level) {
			draw_header();
			present_rows(0, 20);
		}
		/* finished and left alone until the battery is empty: the menu
		 * deals with it */
		if (forever && batt.level == FROG_BATT_CUTOFF)
			break;
		t += 50000u;
		frog_sleep_until_us(t);
	}
}

static void reset_signals(void)
{
	sigset_t none;

	/* waitpid needs SIGCHLD not ignored; children start unblocked */
	signal(SIGCHLD, SIG_DFL);
	sigemptyset(&none);
	sigprocmask(SIG_SETMASK, &none, NULL);
}

int main(int argc, char **argv)
{
	static char results_path[FROG_PATH_MAX], results_rel[FROG_PATH_MAX];
	char dir[FROG_PATH_MAX], job_name[128], *text, *cursor, *line;
	const char *job, *bn;
	size_t len, bl;
	long timeout_s = JOB_TIMEOUT_S, hold_s = -1, caption_ms = CAPTION_MS;
	unsigned total = 0, jn = 0;
	int lineno = 0;
	uint64_t now;

	if (argc != 2) {
		fprintf(stderr, "usage: %s JOBFILE.fbench\n", argv[0]);
		return 2;
	}
	reset_signals();
	job = argv[1];
	snprintf(dir, sizeof(dir), "%s", job);
	if (strrchr(dir, '/'))
		*strrchr(dir, '/') = 0;
	else
		snprintf(dir, sizeof(dir), ".");
	bn = base_name(job);
	bl = strlen(bn);
	if (bl > 7 && !strcasecmp(bn + bl - 7, ".fbench"))
		bl -= 7;
	if (bl >= sizeof(job_name))
		bl = sizeof(job_name) - 1;
	memcpy(job_name, bn, bl);
	job_name[bl] = 0;
	if (!job_name[0])
		snprintf(job_name, sizeof(job_name), "bench");

	frog_batt_init(&batt, 0);
	pad_reset();
	screen_open();
	pg.job_name = job_name;
	pg.t_start = frog_now_us();

	text = read_job_file(job, &len);
	if (!text) {
		frog_mark("bench cannot open job file \"%s\" errno=%d", job, errno);
		screen_close();
		return 1;
	}
	if (batt.level == FROG_BATT_CUTOFF) {
		/* nothing at all is written to the SD card at CUTOFF */
		cutoff = 1;
		pg.finished = 3;
		frog_mark("bench battery cutoff at start: no results file");
		draw_all(frog_now_us());
		hold_screen(-1);
		screen_close();
		return 0;
	}
	out_fd = open_results(job_name, results_path, sizeof(results_path));
	if (out_fd < 0) {
		frog_mark("bench cannot create results in %s err=%d", RESULTS_DIR, out_fd);
		screen_close();
		return 1;
	}
	if (!strncmp(results_path, FROG_SD "/", sizeof(FROG_SD)))
		snprintf(results_rel, sizeof(results_rel), "%s", results_path + sizeof(FROG_SD));
	else
		snprintf(results_rel, sizeof(results_rel), "%s", results_path);
	pg.results_rel = results_rel;

	/* count the jobs: lines that are not blank and not '#' lines */
	{
		const char *p = text;

		while (*p) {
			const char *e = strchr(p, '\n');
			size_t l = e ? (size_t)(e - p) : strlen(p), k = 0;

			while (k < l && (p[k] == ' ' || p[k] == '\t'))
				k++;
			if (k < l && p[k] != '#' && p[k] != '\r') {
				total++;
				if (l - k > 5 && !strncmp(p + k, "live:", 5)) {
					live_jobs++;
					live_left_s += line_seconds(p + k, l - k) + LIVE_START_S;
				} else {
					other_left++;
				}
			}
			p = e ? e + 1 : p + l;
		}
	}
	pg.total = total;
	now = frog_now_us();
	emit("# frogbench-run job=%s results=%s jobs=%u uptime_s=%llu\n", job, results_path, total,
	     (unsigned long long)(now / 1000000u));
	if (len > MAX_JOBFILE)
		emit("# job file longer than %u bytes: only its first %u bytes (whole lines) are run\n",
		     (unsigned)MAX_JOBFILE, (unsigned)MAX_JOBFILE);
	if (live_jobs) {
		struct stat st;

		play_log_from = stat(PLAY_LOG, &st) == 0 ? st.st_size : 0;
	}
	frog_mark("bench start job=\"%s\" jobs=%u results=\"%s\"", job, total, results_path);
	(void)frog_mkdirs(RUN_TMP);
	empty_dir(RUN_TMP, 0);
	empty_dir(RUN_SD_TMP, 0); /* a power cut's leftovers */
	draw_all(now);

	cursor = text;
	while ((line = next_line(&cursor))) {
		struct result *r, dummy;
		char *p = line;
		int kind;
		unsigned line_s = 0;

		lineno++;
		kind = line_kind(p);
		while (*p == ' ' || *p == '\t')
			p++;
		if (kind == 2) {
			if (!strncmp(p, "#!timeout=", 10)) {
				long t = strtol(p + 10, NULL, 10);

				if (t > 0)
					timeout_s = t;
				emit("# timeout=%ld s\n", timeout_s);
			} else if (!strncmp(p, "#!hold=", 7)) {
				long t = strtol(p + 7, NULL, 10);

				if (t >= 0)
					hold_s = t;
			} else if (!strncmp(p, "#!retry=", 8)) {
				retry_crash = strtol(p + 8, NULL, 10) != 0;
			} else if (!strncmp(p, "#!caption=", 10)) {
				long t = strtol(p + 10, NULL, 10);

				if (t >= 0 && t <= 60000)
					caption_ms = t;
			}
			continue;
		}
		if (kind != 1)
			continue;
		if (cutoff)
			break;
		r = nres < MAX_SUMMARY ? &res[nres] : &dummy;
		memset(r, 0, sizeof(*r));
		jn++;
		emit("\n## job %u/%u (line %d): %s\n", jn, total, lineno, p);
		r->live = !strncmp(p, "live:", 5);
		if (r->live)
			line_s = line_seconds(p, strlen(p)) + LIVE_START_S;
		jb.ntok = split_line(p, jb.tok, MAX_ARGS);
		snprintf(r->bin, sizeof(r->bin), "%s", jb.ntok > 0 ? jb.tok[0] : "?");
		if (jb.ntok >= 2) {
			const char *rt = jb.tok[1];

			scpy(r->romtok, sizeof(r->romtok), rt);
			scpy(r->rom, sizeof(r->rom), base_name(!strncmp(rt, "rom:", 4) ? rt + 4 : rt));
		}
		if (stop_req) {
			not_run(r);
		} else if (jb.ntok == -1) {
			skip(r, "bad job: unterminated quote");
		} else if (jb.ntok == -2) {
			skip(r, "bad job: more than %d fields", MAX_ARGS);
		} else if (jb.ntok < 2) {
			skip(r, "bad job: a job is BINARY ROM [ARGS...]");
		} else {
			frog_batt_tick(&batt, frog_now_us());
			if (batt.level == FROG_BATT_CUTOFF) {
				cutoff = 1; /* no more SD writes */
				frog_mark("bench battery cutoff: stopped");
				break;
			}
			if (prepare_job(dir, r) == 0) {
				int c = 0;

				label_for_screen(r);
				pg.job_start = frog_now_us();
				if (jb.player && caption_ms > 0)
					c = show_caption(jb.tear && caption_ms == CAPTION_MS ? TEAR_CAPTION_MS :
							 caption_ms);
				if (c == -2) {
					cutoff = 1; /* no more SD writes */
					/* the player never started: the final screen
					 * shows the CUTOFF explanation, not this job */
					pg.bin = NULL;
					frog_mark("bench battery cutoff: stopped");
					break;
				}
				if (c == -1)
					not_run(r);
				else
					run_job(timeout_s, r, jb.player && caption_ms > 0);
			}
			empty_dir(RUN_TMP, 0);
			if (jb.extracted[0] && !cutoff)
				empty_dir(RUN_SD_TMP, 0);
		}
		if (line_s)
			live_left_s -= line_s < live_left_s ? line_s : live_left_s;
		else if (other_left)
			other_left--;
		emit_result(jn, r);
		switch (r->state) {
		case ST_OK:
			pg.ok++;
			pg.ran++;
			break;
		case ST_FAIL:
			pg.failed++;
			pg.ran++;
			break;
		case ST_SKIP:
			pg.skipped++;
			break;
		default:
			pg.notrun++;
			break;
		}
		if (nres < MAX_SUMMARY)
			nres++;
		pg.bin = NULL;
		if (r->state == ST_NOTRUN) {
			/* after a stop: the rows are written without a redraw
			 * per job and synced once, before the summary */
			continue;
		}
		/* this job's output and "# result" line on the card before the
		 * next job starts: a power cut loses at most the running job */
		sync_out();
		pg.done++;
		if (r->state == ST_OK || r->state == ST_FAIL)
			frog_mark("bench job end n=%u status=\"%s\" presents=%u", jn, r->status, presents);
		now = frog_now_us();
		if (run_count)
			pg.avg_s = (long)(run_us_total / run_count / 1000000u);
		/* B between jobs (headless jobs poll it while they run) */
		if (!stop_req && (pad_events(now) & FROG_BTN_B)) {
			stop_req = 1;
			frog_mark("bench stop requested");
		}
		draw_all(now);
	}

	now = frog_now_us();
	if (cutoff) {
		pg.finished = 3;
	} else {
		write_summary(now);
		if (live_jobs) {
			sync_out();
			append_logs();
		}
		emit("# frogbench-run done jobs=%u\n", nres);
		pg.finished = pg.notrun ? 2 : 1;
	}
	sync_out();
	close(out_fd);
	out_fd = -1;
	/* at CUTOFF too: what was written before the battery fell would reach
	 * the card up to half a minute later, with even less battery */
	sync();
	empty_dir(RUN_TMP, 0);
	if (!cutoff)
		empty_dir(RUN_SD_TMP, 0);
	frog_mark("bench done jobs=%u finished=%d results=\"%s\" ran=%u ok=%u failed=%u skipped=%u "
		  "not_run=%u", nres, pg.finished, results_path, pg.ran, pg.ok, pg.failed, pg.skipped,
		  pg.notrun);
	draw_all(now);
	hold_screen(hold_s);
	screen_close();
	return 0;
}
