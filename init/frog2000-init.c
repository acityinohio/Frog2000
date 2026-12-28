// SPDX-License-Identifier: MIT
/*
 * frog2000-init: PID 1 of Frog2000 (docs/design.md §3.2).
 *
 * Replaces frog2k's asm /init stub and sf2000-init.  In order:
 *   1. mount /proc (/run and /tmp are initramfs directories, so RAM);
 *   2. vfork+execve /usr/sbin/sf2000-screen with exactly sf2000-init's argv
 *      and environment, petting WDT0 every 100 ms while it runs (screen arms
 *      an 8 s runtime watchdog at guarded panel init);
 *   3. in the same loop, mount the SD card (/dev/mmcblk0p1, then
 *      /dev/mmcblk0, every 20 ms; vfat, noatime, lazytime, dirsync,
 *      utf8=1, shortname=mixed).  It gives up 1 s after the card's disk
 *      (mmcblk0) appeared in /proc/partitions if neither node mounts (a
 *      card that is there but unreadable: no partition, no FAT, read
 *      errors), or after 10 s if no card ever appeared (a slow or failing
 *      card init; see SD_* below), and then creates /run/frog2000-sd-failed;
 *   4. if /mnt/sd/system/frog2000-debug exists, raise the console log level
 *      (klogctl(8, NULL, 8)) so "frog2000:" markers reach the UART, and turn
 *      off the /dev/kmsg rate limit (kernel.printk_devkmsg=on) so bursts of
 *      markers from the launcher and players are not dropped;
 *   5. wait for /run/sf2000-screen-ready (10 ms poll) together with
 *      waitpid(screen, WNOHANG), with a hard 30 s deadline;
 *   6. stop screen, disarming WDT0 before SIGTERM, after SIGTERM and after
 *      the reap on every path (clean exit, SIGKILL after 500 ms, early exit,
 *      timeout); petting stops once screen is gone.  The wait after SIGKILL
 *      is bounded (2 s): if the kill does not take, init disarms and goes
 *      on, so no child can keep the launcher from starting;
 *   7. vfork+execve /usr/bin/frog2000-launcher at priority -20, reap every
 *      child, relaunch the launcher when it exits; after 5 exits within
 *      10 s turn the backlight on, draw a plain error screen on /dev/fb0 and
 *      stop relaunching (once the boot splash has been lit for 2 s, as
 *      the launcher's first frame: /run/frog2000-splash-lit).  Before the
 *      first launcher of the boot starts, init writes /run/frog2000-boot
 *      (see write_boot_record): it tells the launcher that this is the
 *      boot's first start (splash and 2 s hold; removed at its first menu
 *      frame) and carries init's stage times for the boot log;
 *   8. never call reboot(): power-off is a watchdog reboot on this board.
 *
 * Markers ("frog2000: init <step> t_ms=<CLOCK_MONOTONIC ms> ...", KERN_INFO)
 * are debug only.  Until the SD is mounted it is not known whether debug is
 * on, so earlier markers are kept in RAM and written once the flag is seen
 * (or dropped when it is absent); their t_ms values are the original times.
 * Errors are written at KERN_ERR, which loglevel=4 lets through.
 *
 * MMIO is direct KSEG1 access: userspace runs in kernel mode on the frog2k
 * NOMMU kernel and /dev/mem is not built .
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h> /* rename() only */
#include <string.h>
#include <sys/ioctl.h>
#include <sys/klog.h>
#include <sys/mount.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>

#include "font5x7.h"

#ifndef MS_LAZYTIME
#define MS_LAZYTIME (1 << 25)
#endif
#ifndef MS_SILENT
#define MS_SILENT 32768
#endif

/* ---- paths and timing (docs/design.md §3.2) ---------------------------------- */

#define SCREEN_PATH        "/usr/sbin/sf2000-screen"
#define SCREEN_READY       "/run/sf2000-screen-ready"
#define SCREEN_STOP_REQ    "/run/sf2000-screen-stop-request"
#define LAUNCHER_PATH      "/usr/bin/frog2000-launcher"
#define SD_MOUNTPOINT      "/mnt/sd"
#define SD_DEBUG_FLAG      "/mnt/sd/system/frog2000-debug"   /* FROG_DEBUG_FLAG */
#define SD_HEALTH_LOG      "/mnt/sd/system/frog2000-log.txt" /* frog_log.h */
#define SD_HEALTH_LOG_OLD  "/mnt/sd/system/frog2000-log.old.txt"
#define SD_HEALTH_LOG_MAX  (256L * 1024L)
#define SD_FAIL_FLAG       "/run/frog2000-sd-failed"        /* FROG_SD_FAIL_FLAG */
/* sf2000-screen (os/screen) writes the time it lit the boot splash,
 * CLOCK_MONOTONIC microseconds (the launcher writes it itself, with
 * " launcher" after the number, if the screen did not); the launcher removes
 * it at its first menu frame (launcher/main.c splash_hold,
 * L_SPLASH_HOLD_US). */
#define SPLASH_LIT_FLAG    "/run/frog2000-splash-lit"
#define SPLASH_HOLD_MS     2000u
/* Written before the boot's first launcher starts, removed by the launcher
 * at its first menu frame (launcher/main.c, L_BOOT_FILE): "the boot's first
 * launcher start is not done yet" plus init's stage times. */
#define BOOT_RECORD        "/run/frog2000-boot"
/* Test images only (build.sh --debug-initramfs): markers on from the start,
 * for runs where the SD cannot carry the flag. */
#define INITRAMFS_DEBUG    "/etc/frog2000-debug"
#define DEVKMSG_SYSCTL     "/proc/sys/kernel/printk_devkmsg"

#define TICK_MS            10u      /* ready poll */
#define PET_MS             100u     /* WDT0 pet while screen runs */
#define SD_RETRY_TICKS     2u       /* 20 ms between mount attempts */
/*
 * When to give up on the SD card (the launcher then says "SD card not
 * readable").  Two cases, told apart by /proc/partitions:
 *
 * No disk listed yet: the MMC core has not attached the card.  hc15_mmc
 * keeps MMC_CAP_NEEDS_POLL until a card attaches (os/patches/0001 on the
 * main kernel; always on the fallback), so the core retries card init
 * every second (drivers/mmc/core/core.c mmc_rescan: HZ), and each attempt
 * may legitimately spend up to 2 s in ACMD41 waiting for a slow card's
 * power-up (sd_ops.c SD_APP_OP_COND_TIMEOUT_MS).  10 s covers at least
 * three such slow attempts.  The stage-2 loader has just read the boot
 * image from this card, so this case means a card init failure in Linux,
 * and the splash stays lit while init waits.
 *
 * Disk listed: the card is attached and the block layer has read its
 * partition table (add_disk scans partitions right after the disk node
 * appears, so a partition may show up a moment later; hence retries, not
 * one attempt).  If neither mmcblk0p1 nor mmcblk0 mounts as vfat within
 * SD_LISTED_GRACE_MS of the disk appearing, the card is there but has no
 * usable FAT file system (blank, no partition, exFAT/NTFS, damaged boot
 * sector) or keeps failing reads: nothing that more waiting fixes.  1 s is
 * 50 attempts and far longer than the partition scan; it runs in parallel
 * with the screen's ~2 s panel init, so on a blank card the error appears
 * when the systems screen would have (QEMU, blank, zeroed-boot-sector and
 * exFAT cards: init gives up at t_ms 1160-1170 instead of about 10160, and
 * the launcher's error screen is lit at 4.1-4.2 s of guest time, after the
 * boot splash and its 2 s hold; test/qemu/os_gates.py sdfail,
 * sdcorrupt).
 */
#define SD_DEADLINE_MS       10000u
#define SD_LISTED_GRACE_MS   1000u
#define SCREEN_DEADLINE_MS 30000u   /* sf2000-init.c:876-890 (300 x 100 ms) */
#define STOP_POLLS         50u      /* 50 x 10 ms, then SIGKILL */
#define KILL_POLLS         200u     /* 200 x 10 ms for SIGKILL to take */
#define LAUNCHER_NICE      (-20)
#define RELAUNCH_LIMIT     5u
#define RELAUNCH_WINDOW_MS 10000u

#define SD_MOUNT_FLAGS (MS_NOATIME | MS_LAZYTIME | MS_DIRSYNC)
#define SD_MOUNT_DATA  "utf8=1,shortname=mixed"

#define FB_W_MAX       1024     /* error screen row buffer (panel is 320) */

/* ---- hardware (KSEG1) ---------------------------------------------------- */

/* WDT0 (sf2000-init.c:60-66, 332-338, 380-399; sf2000-screen.c:152-158). */
#define WDT0_COUNT     0xB8818500u
#define WDT0_CONF      0xB8818504u
#define WDT_PET_COUNT  0xffc61075u  /* sf2000-init WDT_DIAG_COUNT, 18 s */

/* Backlight gate GPIO-R05, active low (sf2000-powerd.c:179-191). */
#define SYSIO_BASE     0xB8800000u
#define PINMUX_R_OFF   0x4e0u
#define GPIO_R_OUT_OFF 0x0f4u
#define GPIO_R_DIR_OFF 0x0f8u
#define PIN_R05        5u

static inline volatile uint32_t *reg32(uint32_t addr)
{
	return (volatile uint32_t *)(uintptr_t)addr;
}

static inline volatile uint8_t *reg8(uint32_t addr)
{
	return (volatile uint8_t *)(uintptr_t)addr;
}

static void wdt_pet(void)
{
	*reg32(WDT0_COUNT) = WDT_PET_COUNT;
}

/* conf=0 stops WDT0, then count=0 (docs/design.md §3.2 step 6; the same two
 * registers and access widths as sf2000-init's early_watchdog_disable). */
static void wdt_disarm(void)
{
	*reg8(WDT0_CONF) = 0;
	*reg32(WDT0_COUNT) = 0;
}

static void backlight_on(void)
{
	uint32_t bit = 1u << PIN_R05;

	*reg8(SYSIO_BASE + PINMUX_R_OFF + PIN_R05) = 0;        /* GPIO function */
	*reg32(SYSIO_BASE + GPIO_R_DIR_OFF) |= bit;            /* output */
	*reg32(SYSIO_BASE + GPIO_R_OUT_OFF) &= ~bit;           /* low = on */
}

/* ---- time ---------------------------------------------------------------- */

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000L);
}

static void sleep_ms(unsigned ms)
{
	struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

	while (nanosleep(&ts, &ts) < 0 && errno == EINTR)
		;
}

/* ---- log lines (no stdio: keeps PID 1 small) ----------------------------- */

struct line {
	char b[192];
	size_t n;
};

static void l_str(struct line *l, const char *s)
{
	while (*s && l->n + 1 < sizeof(l->b))
		l->b[l->n++] = *s++;
}

static void l_uint(struct line *l, unsigned long v)
{
	char tmp[12];
	int i = 0;

	do {
		tmp[i++] = (char)('0' + v % 10u);
		v /= 10u;
	} while (v && i < (int)sizeof(tmp));
	while (i > 0 && l->n + 1 < sizeof(l->b))
		l->b[l->n++] = tmp[--i];
}

static void l_int(struct line *l, long v)
{
	if (v < 0) {
		l_str(l, "-");
		l_uint(l, (unsigned long)-v);
	} else {
		l_uint(l, (unsigned long)v);
	}
}

static void l_kv(struct line *l, const char *k, long v)
{
	l_str(l, " ");
	l_str(l, k);
	l_str(l, "=");
	l_int(l, v);
}

static void l_kvs(struct line *l, const char *k, const char *v)
{
	l_str(l, " ");
	l_str(l, k);
	l_str(l, "=");
	l_str(l, v);
}

static void publish(const char *path, const char *text);

static int debug_state = -1;            /* -1 unknown, 0 off, 1 on */

#define PENDING_MAX 24
static struct line pending[PENDING_MAX];
static unsigned pending_n;

static void kmsg_put(const struct line *l)
{
	/* One open per line: the kernel rate-limits each open /dev/kmsg file
	 * to 10 lines per 5 s, which a relaunch burst or the final error
	 * lines would exceed (they were silently dropped). */
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);

	if (fd >= 0) {
		(void)!write(fd, l->b, l->n);
		close(fd);
	}
}

/* Starts a marker line: "<6>frog2000: init <step> t_ms=<now>". */
static void mark_begin(struct line *l, const char *step)
{
	l->n = 0;
	l_str(l, "<6>frog2000: init ");
	l_str(l, step);
	l_kv(l, "t_ms", (long)now_ms());
}

static void mark_end(struct line *l)
{
	l_str(l, "\n");
	if (debug_state > 0)
		kmsg_put(l);
	else if (debug_state < 0 && pending_n < PENDING_MAX)
		pending[pending_n++] = *l;
}

static void mark(const char *step)
{
	struct line l;

	mark_begin(&l, step);
	mark_end(&l);
}

/* Always written: errors pass loglevel=4. */
static void error_line(struct line *l)
{
	struct line e;

	e.n = 0;
	l_str(&e, "<3>frog2000: init error ");
	l_str(&e, l->b);
	l_kv(&e, "t_ms", (long)now_ms());
	l_str(&e, "\n");
	kmsg_put(&e);
}

static void set_debug(int on)
{
	unsigned i;

	if (debug_state >= 0)
		return;
	debug_state = on ? 1 : 0;
	if (on) {
		/* SYSLOG_ACTION_CONSOLE_LEVEL: every level reaches the UART. */
		(void)klogctl(8, NULL, 8);
		/* Test cards only: the kernel drops /dev/kmsg lines beyond 10
		 * per 5 s per open file ("printk.devkmsg=ratelimit", the
		 * default), which loses launcher and player markers in bursts.
		 * Production cards (no flag) keep the default. */
		publish(DEVKMSG_SYSCTL, "on\n");
		for (i = 0; i < pending_n; i++)
			kmsg_put(&pending[i]);
	}
	pending_n = 0;
}

/* ---- small file helpers -------------------------------------------------- */

static bool path_exists(const char *path)
{
	return access(path, F_OK) == 0;
}

/* The passive health log (frog_log.h, docs/design.md §6.5 "Health log"): one
 * rename per boot once it is over 256 KiB, so it never grows past twice
 * that; the old copy is replaced. */
static void health_log_rotate(void)
{
	struct stat st;

	if (stat(SD_HEALTH_LOG, &st) == 0 && st.st_size > SD_HEALTH_LOG_MAX)
		(void)rename(SD_HEALTH_LOG, SD_HEALTH_LOG_OLD);
}

static void publish(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (fd >= 0) {
		(void)!write(fd, text, strlen(text));
		close(fd);
	}
}

static void setup_stdio(void)
{
	int fd = open("/dev/null", O_RDWR);

	if (fd >= 0 && fd != 0) {
		dup2(fd, 0);
		close(fd);
	}
	/* Children (screen, launcher) log to kmsg through stdout/stderr,
	 * exactly as under sf2000-init's setup_stdio(). */
	fd = open("/dev/kmsg", O_WRONLY);
	if (fd >= 0) {
		dup2(fd, 1);
		dup2(fd, 2);
		if (fd > 2)
			close(fd);
	}
}

/* ---- children ------------------------------------------------------------ */

static char *const screen_argv[] = { SCREEN_PATH, NULL };
/* sf2000-init.c init_envp, unchanged. */
static char *const screen_envp[] = {
	"HOME=/",
	"PATH=/bin:/sbin:/usr/bin:/usr/sbin",
	"TERM=linux",
	"SF2000_PAD_PROFILE=auto",
	"SF2000_SCREEN=0",
	"SF2000_HEARTBEAT=0",
	NULL
};
static char *const launcher_argv[] = { LAUNCHER_PATH, NULL };
static char *const launcher_envp[] = {
	"HOME=/",
	"PATH=/usr/bin:/usr/sbin:/bin:/sbin",
	"TERM=linux",
	NULL
};

/* NOMMU: no fork.  The vfork child only calls execve and _exit. */
static pid_t spawn(char *const argv[], char *const envp[])
{
	pid_t pid = vfork();

	if (pid == 0) {
		execve(argv[0], argv, envp);
		_exit(127);
	}
	return pid;
}

static void l_status(struct line *l, int st)
{
	if (WIFEXITED(st))
		l_kv(l, "status", WEXITSTATUS(st));
	else if (WIFSIGNALED(st))
		l_kv(l, "signal", WTERMSIG(st));
	else
		l_kv(l, "raw", st);
}

/* ---- step 3: SD mount ---------------------------------------------------- */

static const char *const sd_devices[] = { "/dev/mmcblk0p1", "/dev/mmcblk0" };
static int sd_last_errno[2];
static bool sd_disk_seen;               /* mmcblk0 listed at least once */
static uint32_t sd_disk_seen_ms;        /* when, CLOCK_MONOTONIC ms */

/* True if /proc/partitions lists the block device (e.g. "mmcblk0p1");
 * `unknown` when /proc/partitions cannot be read. */
static bool partition_listed_or(const char *name, bool unknown)
{
	char buf[1024];
	size_t n = strlen(name);
	ssize_t len;
	const char *p;
	int fd;

#ifdef FROG2000_TEST_SD_HIDE_MS
	/* Test builds only (test/qemu/os_gates.py sdlate, sdnocard; the
	 * shipped init is built without it, byte for byte the same as before):
	 * the card's disk and partitions are not listed, so not mounted, for
	 * the first FROG2000_TEST_SD_HIDE_MS ms after the first SD attempt, as
	 * with a card that the MMC core attaches late (or never, for a value
	 * past SD_DEADLINE_MS).  QEMU's card always attaches within ~150 ms. */
	static uint32_t test_t0;
	static bool test_started;
	uint32_t test_now = now_ms();

	/* A separate flag, not "test_t0 = now | 1": with an even now that
	 * made now - test_t0 wrap to UINT32_MAX on the first call, so the
	 * card was listed (and mounted) at once on about half of all boots. */
	if (!test_started) {
		test_started = true;
		test_t0 = test_now;
	}
	if (test_now - test_t0 < (uint32_t)(FROG2000_TEST_SD_HIDE_MS))
		return false;
#endif
	fd = open("/proc/partitions", O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return unknown;
	len = read(fd, buf, sizeof(buf) - 1);
	close(fd);
	if (len < 0)
		return unknown;
	/* Empty: no disk registered yet (genhd prints no header then). */
	if (len == 0)
		return false;
	buf[len] = 0;
	for (p = buf; (p = strstr(p, name)) != NULL; p += n)
		if (p > buf && p[-1] == ' ' && (p[n] == '\n' || p[n] == 0))
			return true;
	return false;
}

static bool partition_listed(const char *name)
{
	return partition_listed_or(name, true); /* cannot tell: let mount decide */
}

/* One attempt over both device nodes.  A node is only mounted once
 * /proc/partitions lists it: the block layer prints "Can't open blockdev"
 * at KERN_ERR for every mount of a missing device, which was 400+ console
 * lines at 115200 baud on a card without partition 1.  MS_SILENT keeps vfat
 * quiet about a device without a FAT file system.  The final failure is
 * reported once by frog2000-init itself. */
static const char *try_mount_sd(void)
{
	unsigned i;

	/* Only a positive listing starts the short grace period. */
	if (!sd_disk_seen && partition_listed_or("mmcblk0", false)) {
		sd_disk_seen = true;
		sd_disk_seen_ms = now_ms();
	}

	for (i = 0; i < 2; i++) {
		if (!partition_listed(sd_devices[i] + 5)) {     /* skip "/dev/" */
			sd_last_errno[i] = ENODEV;
			continue;
		}
		if (mount(sd_devices[i], SD_MOUNTPOINT, "vfat",
			  SD_MOUNT_FLAGS | MS_SILENT, SD_MOUNT_DATA) == 0)
			return sd_devices[i];
		sd_last_errno[i] = errno;
	}
	return NULL;
}

/* ---- step 6: stop screen ------------------------------------------------- */

/* A screen that survived SIGKILL (pid), reaped later by the launcher loop. */
static pid_t stale_screen;

/* Reap bookkeeping shared by the launcher loop and the final loop. */
static void reaped_other(pid_t r, int st)
{
	struct line l;

	if (r == stale_screen) {
		wdt_disarm();                   /* after every reap of screen */
		stale_screen = 0;
	}
	mark_begin(&l, "reap");
	l_kv(&l, "pid", r);
	l_status(&l, st);
	mark_end(&l);
}

static void stop_screen(pid_t pid, const char *why)
{
	struct line l;
	int st = 0;
	pid_t r = 0;
	unsigned i;
	bool killed = false;

	wdt_disarm();                           /* before SIGTERM */
	publish(SCREEN_STOP_REQ, "requested\n");
	kill(pid, SIGTERM);
	wdt_disarm();                           /* after SIGTERM */
	for (i = 0; i < STOP_POLLS; i++) {
		r = waitpid(pid, &st, WNOHANG);
		if (r == pid)
			break;
		sleep_ms(10);                   /* no petting from here on */
	}
	if (r != pid) {
		kill(pid, SIGKILL);
		killed = true;
		/* Bounded: on frog2k's kernel a program loaded below 64 MiB
		 * never receives signals (os/patches/0002), and a blocking
		 * wait would then keep the launcher from ever starting. */
		for (i = 0; i < KILL_POLLS; i++) {
			r = waitpid(pid, &st, WNOHANG);
			if (r == pid)
				break;
			sleep_ms(10);
		}
	}
	wdt_disarm();                           /* after the reap */
	unlink(SCREEN_STOP_REQ);

	if (r != pid) {
		/* Left running; the launcher loop reaps it if it ever exits. */
		stale_screen = pid;
		l.n = 0;
		l_str(&l, "screen survived sigkill");
		l_kv(&l, "pid", pid);
		l_kv(&l, "waited_ms", (long)(KILL_POLLS * 10u));
		l_str(&l, " wdt=disarmed launcher=starting");
		error_line(&l);
		return;
	}
	mark_begin(&l, "screen-stop");
	l_kvs(&l, "reason", why);
	l_kvs(&l, "how", killed ? "sigkill" : "exit");
	l_status(&l, st);
	l_str(&l, " wdt=disarmed");
	mark_end(&l);
}

/* ---- step 7: error screen ------------------------------------------------ */

/* The boot splash stays lit for SPLASH_HOLD_MS before the error screen
 * replaces it, as before the launcher's first frame.  The flag is still
 * there only if no launcher got as far as its first menu frame (it removes
 * the flag then); without it (the splash was never lit, by sf2000-screen or
 * a launcher) there is no wait: nothing is on the panel to hold. */
static void splash_hold(void)
{
	char buf[32];
	uint32_t lit = 0, elapsed;
	ssize_t n, i;
	int fd = open(SPLASH_LIT_FLAG, O_RDONLY | O_CLOEXEC);

	if (fd < 0)
		return;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	unlink(SPLASH_LIT_FLAG);
	/* the number only (the launcher appends " launcher" when it lit the
	 * splash itself) */
	for (i = 0; i < n && buf[i] >= '0' && buf[i] <= '9'; i++)
		;
	n = i;
	/* microseconds -> milliseconds: drop the last three digits (no
	 * 64-bit division in PID 1); modulo 2^32 like now_ms() */
	for (i = 0; i + 3 < n; i++)
		lit = lit * 10u + (uint32_t)(buf[i] - '0');
	if (n < 4)
		return;
	elapsed = now_ms() - lit;
	if (elapsed < SPLASH_HOLD_MS)
		sleep_ms(SPLASH_HOLD_MS - elapsed);
}

/* docs/design.md §6.11 "Screen modes": a player or the screen picker that died in
 * another screen mode leaves /run/frog2000-screen-mode behind.  The error
 * screen is drawn without libfrog, so the launcher binary restores the
 * boot mode first (frog2000-launcher --screen-restore, at most 1 s).  With
 * no marker this is one access() call. */
#define SCREEN_MODE_MARKER "/run/frog2000-screen-mode"
static void screen_restore(void)
{
	static char *const argv[] = { LAUNCHER_PATH, "--screen-restore", NULL };
	pid_t pid;
	unsigned i;
	int st;

	if (access(SCREEN_MODE_MARKER, F_OK) != 0)
		return;
	pid = spawn(argv, launcher_envp);
	if (pid < 0)
		return;
	for (i = 0; i < 100u; i++) {
		if (waitpid(pid, &st, WNOHANG) == pid)
			return;
		sleep_ms(10);
	}
	kill(pid, SIGKILL);
	(void)waitpid(pid, &st, WNOHANG);
}

static void error_screen(int last_status)
{
	static uint16_t row[FB_W_MAX];
	char code[24];
	struct line c;
	struct font5x7_text t[5];
	struct fb_var_screeninfo var;
	struct fb_fix_screeninfo fix;
	int w = 320, h = 240, stride = 640;
	int fd, y;

	splash_hold();
	backlight_on();                         /* before drawing (review hw1) */

	c.n = 0;
	if (WIFSIGNALED(last_status)) {
		l_str(&c, "SIGNAL ");
		l_uint(&c, (unsigned)WTERMSIG(last_status));
	} else {
		l_str(&c, "EXIT CODE ");
		l_uint(&c, (unsigned)WEXITSTATUS(last_status));
	}
	memcpy(code, c.b, c.n < sizeof(code) - 1 ? c.n : sizeof(code) - 1);
	code[c.n < sizeof(code) - 1 ? c.n : sizeof(code) - 1] = 0;

	t[0] = (struct font5x7_text){ 24, 30, 4, 0xFFFF, "FROG2000" };
	t[1] = (struct font5x7_text){ 24, 90, 2, 0xFFFF, "LAUNCHER FAILED" };
	t[2] = (struct font5x7_text){ 24, 116, 2, 0xFFE0, code };
	t[3] = (struct font5x7_text){ 24, 160, 2, 0xFFFF, "SWITCH OFF AND" };
	t[4] = (struct font5x7_text){ 24, 182, 2, 0xFFFF, "ON AGAIN" };

	fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
	if (fd < 0)
		return;
	if (ioctl(fd, FBIOGET_VSCREENINFO, &var) == 0 &&
	    ioctl(fd, FBIOGET_FSCREENINFO, &fix) == 0 &&
	    var.bits_per_pixel == 16 && var.xres > 0 &&
	    var.xres <= FB_W_MAX && fix.line_length >= var.xres * 2) {
		w = (int)var.xres;
		h = (int)var.yres;
		stride = (int)fix.line_length;
	}
	for (y = 0; y < h; y++) {
		int x;

		for (x = 0; x < w; x++)
			row[x] = 0x8000;        /* dark red */
		font5x7_row(row, w, y, t, 5);
		(void)!pwrite(fd, row, (size_t)w * 2u, (off_t)y * stride);
	}
	close(fd);
}

/* ---- step 7: the boot record for the launcher ----------------------------- */

/* What init saw of the boot, for the first launcher (launcher/main.c reads
 * BOOT_RECORD: its presence marks the boot's first launcher start; the
 * values go into the boot log on debug cards).  CLOCK_MONOTONIC ms; -1:
 * did not happen. */
static struct {
	uint32_t start_ms, screen_spawn_ms, sd_ms, screen_ms;
	const char *sd;                 /* device, or "failed" */
	const char *sd_why;             /* "unreadable" / "no-card" when failed */
	const char *screen;             /* ready, exit, timeout, spawn-failed */
	int screen_status;              /* wait status when it exited early */
	bool sd_known, screen_known, spawned;
	char lit[24];                   /* the lit flag at the screen's stop */
} boot;

static void l_line_ms(struct line *l, const char *k, bool known, uint32_t ms)
{
	l_str(l, k);
	l_str(l, "=");
	if (known)
		l_uint(l, ms);
	else
		l_str(l, "-1");
	l_str(l, "\n");
}

/* The splash flag as sf2000-screen left it when init stopped the screen
 * (it is written before the ready flag): digits only, or "missing". */
static void boot_note_lit(void)
{
	char buf[32];
	ssize_t n, i;
	int fd = open(SPLASH_LIT_FLAG, O_RDONLY | O_CLOEXEC);

	strcpy(boot.lit, "missing");
	if (fd < 0)
		return;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	for (i = 0; i < n && i < (ssize_t)sizeof(boot.lit) - 1 &&
	     buf[i] >= '0' && buf[i] <= '9'; i++)
		boot.lit[i] = buf[i];
	if (i > 0)
		boot.lit[i] = 0;
}

/* One write of key=value lines to /run (RAM), before the first launcher. */
static void write_boot_record(uint32_t launcher_ms)
{
	struct line l;
	char all[6 * sizeof(l.b)];
	size_t n = 0;
	unsigned k;
	int fd;

	for (k = 0; k < 6; k++) {
		l.n = 0;
		switch (k) {
		case 0:
			l_line_ms(&l, "init_start_ms", true, boot.start_ms);
			break;
		case 1:
			l_line_ms(&l, "screen_spawn_ms", boot.spawned,
				  boot.screen_spawn_ms);
			break;
		case 2:
			l_str(&l, "sd=");
			l_str(&l, boot.sd ? boot.sd : "unknown");
			if (boot.sd_why) {
				l_str(&l, " why=");
				l_str(&l, boot.sd_why);
			}
			l_str(&l, " ");
			l_line_ms(&l, "sd_ms", boot.sd_known, boot.sd_ms);
			break;
		case 3:
			l_str(&l, "screen=");
			l_str(&l, boot.screen ? boot.screen : "unknown");
			if (boot.screen && !strcmp(boot.screen, "exit"))
				l_status(&l, boot.screen_status);
			l_str(&l, " ");
			l_line_ms(&l, "screen_ms", boot.screen_known, boot.screen_ms);
			break;
		case 4:
			l_str(&l, "lit_us_at_screen_stop=");
			l_str(&l, boot.lit[0] ? boot.lit : "missing");
			l_str(&l, "\n");
			break;
		default:
			l_line_ms(&l, "launcher_spawn_ms", true, launcher_ms);
			break;
		}
		memcpy(all + n, l.b, l.n);
		n += l.n;
	}
	fd = open(BOOT_RECORD, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
	if (fd >= 0) {
		(void)!write(fd, all, n);
		close(fd);
	}
}

/* ---- main ---------------------------------------------------------------- */

int main(void)
{
	struct line l;
	pid_t screen_pid;
	uint32_t t_start, last_pet;
	unsigned tick = 0;
	bool screen_done, sd_done = false;
	uint32_t exits[RELAUNCH_LIMIT] = { 0 };
	unsigned nexit = 0, run = 0;
	int last_status = 0;

	boot.start_ms = now_ms();
	setup_stdio();
	/* The kernel already disarmed its boot watchdog in a late initcall;
	 * this only guards against a future boot chain that leaves WDT0 armed. */
	wdt_disarm();
	mark("start");

	/* Step 1. */
	mkdir("/proc", 0555);
	mkdir("/run", 0755);
	mkdir("/tmp", 01777);
	mkdir("/mnt", 0755);
	mkdir(SD_MOUNTPOINT, 0755);
	if (mount("proc", "/proc", "proc", 0, "") != 0) {
		l.n = 0;
		l_str(&l, "proc mount failed");
		l_kv(&l, "errno", errno);
		error_line(&l);
	}
	if (path_exists(INITRAMFS_DEBUG))
		set_debug(1);
	mark("proc");

	/* Step 2. */
	screen_pid = spawn(screen_argv, screen_envp);
	t_start = now_ms();
	last_pet = t_start;
	boot.screen_spawn_ms = t_start;
	boot.spawned = screen_pid > 0;
	mark_begin(&l, "screen-spawn");
	l_kv(&l, "pid", screen_pid);
	mark_end(&l);
	screen_done = screen_pid <= 0;
	if (screen_done) {
		l.n = 0;
		l_str(&l, "screen spawn failed");
		l_kv(&l, "errno", errno);
		error_line(&l);
		boot.screen = "spawn-failed";
	}

	/* Steps 3, 4, 5 and 6 in one 10 ms loop. */
	for (;;) {
		uint32_t now = now_ms();

		if (!screen_done) {
			int st = 0;
			pid_t r = waitpid(screen_pid, &st, WNOHANG);

			if (r == screen_pid) {
				/* Early exit without ready (screen abort paths,
				 * sf2000-screen.c:4888-5127). */
				wdt_disarm();
				unlink(SCREEN_STOP_REQ);
				screen_done = true;
				boot.screen = "exit";
				boot.screen_status = st;
				boot.screen_ms = now;
				boot.screen_known = true;
				boot_note_lit();
				mark_begin(&l, "screen-exit");
				l_status(&l, st);
				l_str(&l, " ready=0 wdt=disarmed");
				mark_end(&l);
			} else if (path_exists(SCREEN_READY)) {
				mark_begin(&l, "screen-ready");
				l_kv(&l, "after_ms", (long)(now - t_start));
				mark_end(&l);
				boot.screen = "ready";
				boot.screen_ms = now;
				boot.screen_known = true;
				boot_note_lit();
				stop_screen(screen_pid, "ready");
				screen_done = true;
			} else if (now - t_start >= SCREEN_DEADLINE_MS) {
				mark("screen-timeout");
				boot.screen = "timeout";
				boot.screen_ms = now;
				boot.screen_known = true;
				boot_note_lit();
				stop_screen(screen_pid, "timeout");
				screen_done = true;
			} else if (now - last_pet >= PET_MS) {
				wdt_pet();
				last_pet = now;
			}
		}

		if (!sd_done && tick % SD_RETRY_TICKS == 0) {
			const char *dev = try_mount_sd();
			uint32_t t = now_ms();    /* not `now`: the disk may have
						   * been seen during this attempt */

			if (dev) {
				sd_done = true;
				boot.sd = dev;
				boot.sd_ms = t;
				boot.sd_known = true;
				/* Step 4. */
				set_debug(path_exists(SD_DEBUG_FLAG));
				health_log_rotate();
				mark_begin(&l, "sd-mounted");
				l_kvs(&l, "dev", dev);
				l_kv(&l, "after_ms", (long)(now_ms() - t_start));
				mark_end(&l);
			} else if ((sd_disk_seen &&
				    t - sd_disk_seen_ms >= SD_LISTED_GRACE_MS) ||
				   t - t_start >= SD_DEADLINE_MS) {
				sd_done = true;
				boot.sd = "failed";
				boot.sd_why = sd_disk_seen ? "unreadable" : "no-card";
				boot.sd_ms = t;
				boot.sd_known = true;
				publish(SD_FAIL_FLAG, "failed\n");
				set_debug(0);
				l.n = 0;
				l_str(&l, "sd mount failed flag=" SD_FAIL_FLAG);
				l_kv(&l, "p1_errno", sd_last_errno[0]);
				l_kv(&l, "disk_errno", sd_last_errno[1]);
				l_kvs(&l, "why", sd_disk_seen ? "unreadable" : "no-card");
				l_kv(&l, "disk_listed_ms", sd_disk_seen ?
				     (long)(sd_disk_seen_ms - t_start) : -1L);
				error_line(&l);
				mark("sd-failed");
			}
		}

		if (screen_done && sd_done)
			break;
		sleep_ms(TICK_MS);
		tick++;
	}

	/* Step 7.  Priority -20 is set on init itself and inherited through
	 * vfork, so the launcher runs at -20 from its first instruction (a
	 * setpriority(pid) after vfork would race the child's start). */
	if (setpriority(PRIO_PROCESS, 0, LAUNCHER_NICE) != 0) {
		l.n = 0;
		l_str(&l, "setpriority failed");
		l_kv(&l, "errno", errno);
		error_line(&l);
	}
	for (;;) {
		pid_t pid, r;
		int st = 0;
		uint32_t t;

		if (run == 0)
			write_boot_record(now_ms());
		pid = spawn(launcher_argv, launcher_envp);
		run++;
		if (pid > 0) {
			mark_begin(&l, "launcher");
			l_kv(&l, "pid", pid);
			l_kv(&l, "run", (long)run);
			mark_end(&l);
			for (;;) {
				r = waitpid(-1, &st, 0);
				if (r == pid)
					break;
				if (r > 0) {
					/* Orphans, e.g. an async save writer left by
					 * a crashed player. */
					reaped_other(r, st);
					continue;
				}
				if (errno == EINTR)
					continue;
				break;
			}
		} else {
			st = 127 << 8;
			sleep_ms(100);
		}
		last_status = st;
		t = now_ms();
		mark_begin(&l, "launcher-exit");
		l_kv(&l, "run", (long)run);
		l_status(&l, st);
		mark_end(&l);

		exits[nexit % RELAUNCH_LIMIT] = t;
		nexit++;
		if (nexit >= RELAUNCH_LIMIT &&
		    t - exits[nexit % RELAUNCH_LIMIT] <= RELAUNCH_WINDOW_MS)
			break;
	}

	screen_restore();
	error_screen(last_status);
	l.n = 0;
	l_str(&l, "launcher stopped");
	l_kv(&l, "exits", (long)RELAUNCH_LIMIT);
	l_kv(&l, "within_ms", (long)RELAUNCH_WINDOW_MS);
	l_status(&l, last_status);
	l_str(&l, " relaunch=off backlight=on");
	error_line(&l);
	mark("error-screen");

	/* Step 8: no reboot().  Keep reaping (reparented orphans). */
	for (;;) {
		int st;
		pid_t r = waitpid(-1, &st, 0);

		if (r > 0) {
			reaped_other(r, st);
			continue;
		}
		if (errno == EINTR)
			continue;
		sleep_ms(60000);                /* ECHILD: nothing left to reap */
	}
	return 0;
}
