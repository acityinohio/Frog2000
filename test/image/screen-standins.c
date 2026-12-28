// SPDX-License-Identifier: MIT
/*
 * Screen stand-ins for the Frog2000 image gates (test/qemu/os_gates.py).
 * Installed as /usr/sbin/sf2000-screen in test images only.
 *
 * -DSTANDIN_SIGTERM ("sigterm"): arms WDT0 exactly as sf2000-screen's
 *   runtime_watchdog_arm (conf=0, count=8 s, conf=0x26), publishes
 *   /run/sf2000-screen-ready, ignores SIGTERM and re-arms WDT0 every
 *   100 ms until it is SIGKILLed.  WDT0 is therefore armed with up to 8 s
 *   left when frog2000-init reaps it: only init's disarm after the reap
 *   prevents a watchdog reset.
 *
 * -DSTANDIN_NOREADY ("noready"): arms WDT0 the same way, sleeps 1 s and
 *   exits with status 3 without publishing ready and without disarming
 *   (an abrupt crash).  frog2000-init must see the exit through
 *   waitpid(WNOHANG), disarm, and start the launcher long before its 30 s
 *   deadline.
 *
 * Both print "frog2000: standin ..." lines to /dev/kmsg at KERN_ERR so
 * they reach the UART whatever the console level.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define WDT0_COUNT 0xB8818500u
#define WDT0_CONF  0xB8818504u
#define WDT_ARM_COUNT 0xffe64035u   /* sf2000-screen.c: 8 s */
#define WDT_CONF_ON 0x26u

static void wdt_arm(void)
{
	volatile uint32_t *count = (volatile uint32_t *)(uintptr_t)WDT0_COUNT;
	volatile uint8_t *conf = (volatile uint8_t *)(uintptr_t)WDT0_CONF;

	*conf = 0;
	*count = WDT_ARM_COUNT;
	*conf = WDT_CONF_ON;
}

static uint32_t now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint32_t)ts.tv_sec * 1000u + (uint32_t)(ts.tv_nsec / 1000000L);
}

static void say(const char *what)
{
	char buf[160];
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	int n;

	if (fd < 0)
		return;
	n = snprintf(buf, sizeof(buf), "<3>frog2000: standin %s t_ms=%lu pid=%d\n", what,
		     (unsigned long)now_ms(), (int)getpid());
	(void)!write(fd, buf, (size_t)n);
	close(fd);
}

static void sleep_ms(unsigned ms)
{
	struct timespec ts = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

	nanosleep(&ts, NULL);
}

int main(void)
{
#if defined(STANDIN_SIGTERM)
	int fd;

	signal(SIGTERM, SIG_IGN);
	wdt_arm();
	say("sigterm armed-wdt");
	sleep_ms(300);
	fd = open("/run/sf2000-screen-ready", O_WRONLY | O_CREAT | O_TRUNC, 0644);
	if (fd >= 0)
		close(fd);
	say("sigterm published-ready ignoring-sigterm");
	for (;;) {
		wdt_arm();
		sleep_ms(100);
	}
#elif defined(STANDIN_NOREADY)
	wdt_arm();
	say("noready armed-wdt");
	sleep_ms(1000);
	say("noready exiting status=3 ready=0 wdt=armed");
	return 3;
#else
#error "build with -DSTANDIN_SIGTERM or -DSTANDIN_NOREADY"
#endif
}
