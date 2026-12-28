/* SPDX-License-Identifier: MIT
 *
 * frog_pad.c: in-process SF2000 keypad scan and menu auto-repeat.
 *
 * The register helpers and scan_sf2000() below are lifted unchanged from
 * frog2k-linux userspace/sf2000-pad.c (SPDX-License-Identifier: MIT): the
 * same GPIO-L23 data/load and GPIO-L24 clock sequence, the same spin delays
 * and the same buttons[] order.  Differences: the SYSIO block is always the
 * direct KSEG1 mapping (CONFIG_DEVMEM is off, so sf2000-pad also ends up
 * there), buttons[].code holds the logical FROG_BTN_* bit instead of an
 * evdev code, and the GB300 board detection is not used (it drives L25).
 *
 * Debounce: the confirm-on-change logic of sf2000-pad's main loop, run once
 * per frame: a raw value that differs from the previous one is confirmed by
 * an immediate second scan before it becomes the reported state.
 *
 * FROG_HOST builds replace only scan_sf2000() (the MMIO) with a stand-in
 * that serves frog_pad_inject() masks or a scripted input file named by
 * $FROG_HOST_PAD_SCRIPT, one event per line, in time order:
 *     <frame> <buttons>   from the frame-th frog_pad_scan() call (0-based,
 *                         counted from frog_pad_open()) onwards
 *     @<ms> <buttons>     from <ms> milliseconds after frog_pad_open() on
 * <buttons> is 0 / none / -, a hex mask of FROG_BTN_* bits (0x410), or
 * names joined by '+': UP DOWN LEFT RIGHT A B X Y L R START SELECT.
 * '#' starts a comment.  A mask holds until the next event.
 */
#define _GNU_SOURCE
#include "frog_pad.h"
#include "frog_hw.h"
#include "frog_test_hooks.h"

#include <stdint.h>
#include <stddef.h>

#ifndef ARRAY_SIZE
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))
#endif

#define SYSIO_BASE_PHYS 0x18800000u
#define KSEG1ADDR(x) ((volatile uint8_t *)((uintptr_t)(x) | 0xa0000000u))
#define PINMUX_L_OFF 0x4a0u
#define GPIO_L_IN_OFF 0x50u
#define GPIO_L_OUT_OFF 0x54u
#define GPIO_L_DIR_OFF 0x58u

#define PIN_L23 23u
#define PIN_L24 24u

#define KEY_SHIFTER_LOAD_SPINS 300u
#define KEY_SHIFTER_SETTLE_SPINS 300u
#define KEY_SHIFTER_CLOCK_LOW_SPINS 180u
#define KEY_SHIFTER_CLOCK_HIGH_SPINS 180u
#define NORMAL_DEBOUNCE_SCANS 1u

struct button_def {
	const char *name;
	int code;
};

/* Shift-register order (bit i of the raw mask), as sf2000-pad.c buttons[]
 * and the QEMU model's SF2000_KEY_* enum (hw/mips/sf2000.c:2321-2350). */
static const struct button_def buttons[] = {
	{ "R", FROG_BTN_R },
	{ "Y", FROG_BTN_Y },
	{ "X", FROG_BTN_X },
	{ "L", FROG_BTN_L },
	{ "A", FROG_BTN_A },
	{ "B", FROG_BTN_B },
	{ "SELECT", FROG_BTN_SELECT },
	{ "START", FROG_BTN_START },
	{ "UP", FROG_BTN_UP },
	{ "DOWN", FROG_BTN_DOWN },
	{ "LEFT", FROG_BTN_LEFT },
	{ "RIGHT", FROG_BTN_RIGHT },
};

static uint32_t raw_to_logical(uint32_t raw)
{
	uint32_t mask = 0;
	unsigned i;

	for (i = 0; i < ARRAY_SIZE(buttons); i++)
		if (raw & (1u << i))
			mask |= (uint32_t)buttons[i].code;
	return mask;
}

#ifndef FROG_HOST
#define sysio KSEG1ADDR(SYSIO_BASE_PHYS)

/* ---- lifted from sf2000-pad.c (unchanged) ---- */
static void delay_spins(unsigned count)
{
	volatile unsigned i;

	for (i = 0; i < count; i++)
		__asm__ volatile ("nop");
}

static uint32_t mmio_read32(uint32_t off)
{
	return *(volatile uint32_t *)(sysio + off);
}

static void mmio_write32(uint32_t off, uint32_t value)
{
	*(volatile uint32_t *)(sysio + off) = value;
}

static void mmio_write8(uint32_t off, uint8_t value)
{
	*(volatile uint8_t *)(sysio + off) = value;
}

static void pinmux_l_gpio(unsigned pin)
{
	mmio_write8(PINMUX_L_OFF + pin, 0);
}

static void gpio_l_configure(unsigned pin, int output)
{
	uint32_t bit = 1u << pin;
	uint32_t dir;

	pinmux_l_gpio(pin);
	dir = mmio_read32(GPIO_L_DIR_OFF);
	if (output)
		dir |= bit;
	else
		dir &= ~bit;
	mmio_write32(GPIO_L_DIR_OFF, dir);
}

static void gpio_l_set(unsigned pin, int high)
{
	uint32_t bit = 1u << pin;
	uint32_t out = mmio_read32(GPIO_L_OUT_OFF);

	if (high)
		out |= bit;
	else
		out &= ~bit;
	mmio_write32(GPIO_L_OUT_OFF, out);
}

static int gpio_l_get(unsigned pin)
{
	return (mmio_read32(GPIO_L_IN_OFF) >> pin) & 1u;
}

static uint32_t scan_sf2000(void)
{
	uint32_t raw_mask = 0;
	unsigned i;

	gpio_l_configure(PIN_L24, 1);
	gpio_l_set(PIN_L24, 1);
	gpio_l_configure(PIN_L23, 1);
	gpio_l_set(PIN_L23, 0);
	delay_spins(KEY_SHIFTER_LOAD_SPINS);
	gpio_l_configure(PIN_L23, 0);
	delay_spins(KEY_SHIFTER_SETTLE_SPINS);

	for (i = 0; i < ARRAY_SIZE(buttons); i++) {
		if (1 ^ gpio_l_get(PIN_L23))
			raw_mask |= 1u << i;

		gpio_l_set(PIN_L24, 0);
		delay_spins(KEY_SHIFTER_CLOCK_LOW_SPINS);
		gpio_l_set(PIN_L24, 1);
		delay_spins(KEY_SHIFTER_CLOCK_HIGH_SPINS);
	}

	return raw_mask;
}
/* ---- end of lifted code ---- */

/* Idle pin state, as scan_sf2000() leaves it: L24 (clock) output high,
 * L23 (data/load) input, both muxed to GPIO. */
static void pins_setup(void)
{
	gpio_l_configure(PIN_L24, 1);
	gpio_l_set(PIN_L24, 1);
	gpio_l_configure(PIN_L23, 0);
}

static void host_open(void)
{
}

static void host_frame_done(void)
{
}

#else /* FROG_HOST stand-in for the shift register */
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define HOST_MAX_EVENTS 4096

struct host_event {
	int timed;       /* 1: when = microseconds since open; 0: frame */
	uint64_t when;
	uint32_t mask;
};

static struct host_event host_events[HOST_MAX_EVENTS];
static unsigned host_nevents;
static uint64_t host_open_us;
static uint64_t host_frame;
static uint32_t host_inject;
static int host_inject_set;
static uint32_t host_raw_override;
static int host_raw_override_set;
static unsigned host_raw_count;
static uint32_t host_queue[64];
static unsigned host_queue_n, host_queue_pos;

static uint32_t logical_to_raw(uint32_t mask)
{
	uint32_t raw = 0;
	unsigned i;

	for (i = 0; i < ARRAY_SIZE(buttons); i++)
		if (mask & (uint32_t)buttons[i].code)
			raw |= 1u << i;
	return raw;
}

static int parse_buttons(const char *s, uint32_t *out)
{
	uint32_t mask = 0;
	char tok[16];

	if (!strcmp(s, "0") || !strcasecmp(s, "none") || !strcmp(s, "-")) {
		*out = 0;
		return 0;
	}
	if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
		char *end;
		unsigned long v = strtoul(s, &end, 16);

		if (*end)
			return -1;
		*out = (uint32_t)v & FROG_BTN_ALL;
		return 0;
	}
	while (*s) {
		size_t n = strcspn(s, "+,|");
		unsigned i;
		int found = 0;

		if (n == 0 || n >= sizeof(tok))
			return -1;
		memcpy(tok, s, n);
		tok[n] = 0;
		for (i = 0; i < ARRAY_SIZE(buttons); i++) {
			if (!strcasecmp(tok, buttons[i].name)) {
				mask |= (uint32_t)buttons[i].code;
				found = 1;
			}
		}
		if (!found)
			return -1;
		s += n;
		if (*s)
			s++;
	}
	*out = mask;
	return 0;
}

static void host_load_script(void)
{
	static char text[256 * 1024];
	const char *path = getenv("FROG_HOST_PAD_SCRIPT");
	char *line, *next;
	ssize_t got = 0;
	int fd;

	host_nevents = 0;
	if (!path || !*path)
		return;
	fd = open(path, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		fprintf(stderr, "frog_pad: cannot open FROG_HOST_PAD_SCRIPT=%s\n", path);
		return;
	}
	while ((size_t)got < sizeof(text) - 1) {
		ssize_t r = read(fd, text + got, sizeof(text) - 1 - (size_t)got);

		if (r <= 0)
			break;
		got += r;
	}
	close(fd);
	text[got] = 0;
	for (line = text; line && *line && host_nevents < HOST_MAX_EVENTS; line = next) {
		char when[64], what[128];
		char *hash;
		struct host_event *ev = &host_events[host_nevents];

		next = strchr(line, '\n');
		if (next)
			*next++ = 0;
		hash = strchr(line, '#');
		if (hash)
			*hash = 0;
		if (sscanf(line, "%63s %127s", when, what) != 2)
			continue;
		ev->timed = when[0] == '@';
		ev->when = strtoull(when + ev->timed, NULL, 10);
		if (ev->timed)
			ev->when *= 1000u;
		if (parse_buttons(what, &ev->mask) < 0) {
			fprintf(stderr, "frog_pad: bad buttons '%s' in %s\n", what, path);
			continue;
		}
		host_nevents++;
	}
}

static uint32_t scripted_mask(void)
{
	uint64_t now = frog_now_us() - host_open_us;
	uint32_t mask = 0;
	unsigned i;

	for (i = 0; i < host_nevents; i++) {
		const struct host_event *ev = &host_events[i];

		if (ev->timed ? now < ev->when : host_frame < ev->when)
			break;
		mask = ev->mask;
	}
	return mask;
}

static uint32_t scan_sf2000(void)
{
	host_raw_count++;
	if (host_queue_pos < host_queue_n)
		return host_queue[host_queue_pos++];
	if (host_raw_override_set)
		return host_raw_override;
	return logical_to_raw(host_inject_set ? host_inject : scripted_mask());
}

static void pins_setup(void)
{
}

static void host_open(void)
{
	host_open_us = frog_now_us();
	host_frame = 0;
	host_load_script();
}

static void host_frame_done(void)
{
	host_frame++;
}

void frog_pad_inject(uint32_t mask)
{
	host_inject = mask & FROG_BTN_ALL;
	host_inject_set = 1;
	host_raw_override_set = 0;
}

void frog_pad_host_inject_raw(uint32_t raw)
{
	host_raw_override = raw & 0xfffu;
	host_raw_override_set = 1;
}

unsigned frog_pad_host_raw_scans(void)
{
	return host_raw_count;
}

void frog_pad_host_queue_raw(const uint32_t *raw, unsigned n)
{
	unsigned i;

	if (n > ARRAY_SIZE(host_queue))
		n = ARRAY_SIZE(host_queue);
	for (i = 0; i < n; i++)
		host_queue[i] = raw[i] & 0xfffu;
	host_queue_n = n;
	host_queue_pos = 0;
}

void frog_pad_host_reset(void)
{
	host_inject_set = 0;
	host_raw_override_set = 0;
	host_queue_n = 0;
	host_queue_pos = 0;
}
#endif

#ifndef FROG_HOST
void frog_pad_inject(uint32_t mask)
{
	(void)mask;
}
#endif

static uint32_t state;
static uint32_t raw_prev;
static uint32_t raw_count;

int frog_pad_open(void)
{
	pins_setup();
	state = 0;
	raw_prev = 0;
	raw_count = 0;
	host_open();
	return 0;
}

uint32_t frog_pad_scan(void)
{
	uint32_t raw = scan_sf2000();

	/* sf2000-pad.c main loop, normal (non-standby) polling. */
	if (raw == raw_prev) {
		if (raw_count < 3)
			raw_count++;
	} else {
		uint32_t confirmed;

		raw_prev = raw;
		raw_count = 0;
		confirmed = scan_sf2000();
		if (confirmed == raw)
			raw_count = NORMAL_DEBOUNCE_SCANS;
		else {
			raw = confirmed;
			raw_prev = confirmed;
		}
	}
	if (raw_count >= NORMAL_DEBOUNCE_SCANS && raw != state)
		state = raw;
	host_frame_done();
	return raw_to_logical(state);
}

/* ---- menu auto-repeat ---- */
#define REPEAT_DELAY_US 300000u
#define REPEAT_PERIOD_US 66667u /* 15 Hz */
#define REPEAT_MASK (FROG_BTN_UP | FROG_BTN_DOWN | FROG_BTN_LEFT | FROG_BTN_RIGHT | \
		     FROG_BTN_L | FROG_BTN_R)
#define REPEAT_NEVER UINT64_MAX

void frog_repeat_reset(frog_repeat_t *r, uint32_t held_now)
{
	unsigned i;

	r->prev = held_now & FROG_BTN_ALL;
	/* Buttons already held report nothing (no edge, no repeat) until they
	 * have been released once. */
	for (i = 0; i < FROG_BTN_COUNT; i++)
		r->next_us[i] = (r->prev & (1u << i)) ? REPEAT_NEVER : 0;
}

uint32_t frog_repeat_step(frog_repeat_t *r, uint32_t held, uint64_t now_us)
{
	uint32_t events = 0;
	unsigned i;

	held &= FROG_BTN_ALL;
	for (i = 0; i < FROG_BTN_COUNT; i++) {
		uint32_t bit = 1u << i;

		if (!(held & bit)) {
			r->next_us[i] = 0;
			continue;
		}
		if (!(r->prev & bit)) {
			events |= bit;
			r->next_us[i] = (bit & REPEAT_MASK) ? now_us + REPEAT_DELAY_US : REPEAT_NEVER;
		} else if (r->next_us[i] != REPEAT_NEVER && now_us >= r->next_us[i]) {
			events |= bit;
			r->next_us[i] += REPEAT_PERIOD_US;
			if (r->next_us[i] <= now_us) /* a late frame: no burst */
				r->next_us[i] = now_us + REPEAT_PERIOD_US;
		}
	}
	r->prev = held;
	return events;
}
