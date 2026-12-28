/* SPDX-License-Identifier: MIT
 *
 * tg.h: helpers shared by the Frog2000 QEMU test programs (guest side).
 *
 * Test programs report through /dev/kmsg at KERN_ERR ("<3>") so the lines
 * reach the UART log whatever the console log level is; the QEMU harness
 * (test/qemu/frogqemu.py) waits for them in the -D log.
 * Lines that mirror a launcher contract marker (docs/design.md §5.3) use the
 * product prefix "frog2000: "; everything else uses "frog2000-test: ".
 */
#ifndef TG_H
#define TG_H

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

/* Uncached KSEG1 alias of a physical MMIO address (userspace runs in
 * kernel mode on the frog2k NOMMU kernel; CONFIG_DEVMEM is off). */
#define TG_KSEG1_32(phys) ((volatile uint32_t *)(uintptr_t)((phys) | 0xa0000000u))
#define TG_KSEG1_8(phys) ((volatile uint8_t *)(uintptr_t)((phys) | 0xa0000000u))

/* WDT0 (sf2000-screen.c WDT_BASE_PHYS 0x18818000 + WDT_REG_OFF 0x500). */
#define TG_WDT_COUNT_PHYS 0x18818500u
#define TG_WDT_CONF_PHYS  0x18818504u
#define TG_ADC_PHYS       0x18818400u

static inline void tg_vmark(const char *prefix, const char *fmt, va_list ap)
{
	char line[480];
	int n = snprintf(line, sizeof line, "<3>%s", prefix);

	if (n < 0 || (size_t)n >= sizeof line)
		return;
	int m = vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
	if (m < 0)
		return;
	n += m;
	if ((size_t)n > sizeof line - 2)
		n = (int)sizeof line - 2;
	line[n++] = '\n';
	int fd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC);
	if (fd >= 0) {
		(void)write(fd, line, (size_t)n);
		close(fd);
	}
	/* Also to stdout (frogbench-run captures it in its results file). */
	(void)write(1, line + 3, (size_t)n - 3);
}

static inline void tg_mark(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void tg_mark(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	tg_vmark("frog2000-test: ", fmt, ap);
	va_end(ap);
}

static inline void tg_product_mark(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static inline void tg_product_mark(const char *fmt, ...)
{
	va_list ap;

	va_start(ap, fmt);
	tg_vmark("frog2000: ", fmt, ap);
	va_end(ap);
}

static inline uint64_t tg_now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static inline void tg_sleep_ms(unsigned ms)
{
	struct timespec d = { (time_t)(ms / 1000u), (long)(ms % 1000u) * 1000000L };

	while (nanosleep(&d, &d) < 0 && errno == EINTR)
		;
}

/* Exactly sf2000-screen.c runtime_watchdog_arm(): 8 s runtime watchdog. */
static inline void tg_wdt_arm_8s(void)
{
	*TG_KSEG1_8(TG_WDT_CONF_PHYS) = 0;
	*TG_KSEG1_32(TG_WDT_COUNT_PHYS) = 0xffe64035u;
	*TG_KSEG1_8(TG_WDT_CONF_PHYS) = 0x26;
}

static inline int tg_publish(const char *path, const char *text)
{
	int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);

	if (fd < 0)
		return -1;
	(void)write(fd, text, strlen(text));
	close(fd);
	return 0;
}

#endif
