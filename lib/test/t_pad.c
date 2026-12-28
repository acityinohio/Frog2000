/* SPDX-License-Identifier: MIT
 *
 * t_pad.c: keypad bit mapping (against the QEMU SF2000 key order),
 * confirm-on-change debounce, the scripted host input and the menu
 * auto-repeat timing.
 */
#define _GNU_SOURCE
#include "ftest.h"
#include "frog_hw.h"
#include "frog_pad.h"
#include "frog_test_hooks.h"

#include <stdlib.h>
#include <string.h>

/* QEMU hw/mips/sf2000.c SF2000_KEY_* enum order = shift-register bit i
 * (qcodes: w=R a=Y s=X q=L x=A z=B backspace=SELECT ret=START, arrows). */
static const uint32_t qemu_order[12] = {
	FROG_BTN_R, FROG_BTN_Y, FROG_BTN_X, FROG_BTN_L, FROG_BTN_A, FROG_BTN_B,
	FROG_BTN_SELECT, FROG_BTN_START, FROG_BTN_UP, FROG_BTN_DOWN, FROG_BTN_LEFT, FROG_BTN_RIGHT,
};

void t_pad_mapping(void)
{
	unsigned i, before;
	uint32_t all = 0;

	frog_pad_host_reset();
	CHECK_EQ(frog_pad_open(), 0);
	for (i = 0; i < 12; i++) {
		frog_pad_host_inject_raw(1u << i);
		CHECK_EQ(frog_pad_scan(), qemu_order[i]);
		all |= qemu_order[i];
	}
	CHECK_EQ(all, FROG_BTN_ALL);
	frog_pad_host_inject_raw(0xfff);
	CHECK_EQ(frog_pad_scan(), FROG_BTN_ALL);
	frog_pad_host_inject_raw(0x1000 | 0x10); /* bits above 11 never exist */
	CHECK_EQ(frog_pad_scan(), FROG_BTN_A);
	/* logical injection round-trips through the raw order */
	for (i = 0; i < 12; i++) {
		frog_pad_inject(1u << i);
		CHECK_EQ(frog_pad_scan(), 1u << i);
	}
	frog_pad_inject(FROG_BTN_START | FROG_BTN_SELECT);
	CHECK_EQ(frog_pad_scan(), FROG_BTN_START | FROG_BTN_SELECT);
	/* one raw scan when nothing changed, two (confirm) on a change */
	before = frog_pad_host_raw_scans();
	(void)frog_pad_scan();
	CHECK_EQ(frog_pad_host_raw_scans() - before, 1);
	frog_pad_inject(FROG_BTN_B);
	before = frog_pad_host_raw_scans();
	CHECK_EQ(frog_pad_scan(), FROG_BTN_B);
	CHECK_EQ(frog_pad_host_raw_scans() - before, 2);
	frog_pad_inject(0);
	CHECK_EQ(frog_pad_scan(), 0);
}

void t_pad_debounce(void)
{
	const uint32_t a = 1u << 4, b = 1u << 5; /* raw A, raw B */

	frog_pad_host_reset();
	frog_pad_open();
	frog_pad_host_inject_raw(0);
	CHECK_EQ(frog_pad_scan(), 0);
	/* a one-scan glitch (change not confirmed) is never reported */
	{
		uint32_t q[] = { a, 0 };

		frog_pad_host_queue_raw(q, 2);
		CHECK_EQ(frog_pad_scan(), 0);
		CHECK_EQ(frog_pad_scan(), 0);
	}
	/* a confirmed press is reported in the same frame */
	{
		uint32_t q[] = { a, a };

		frog_pad_host_queue_raw(q, 2);
		CHECK_EQ(frog_pad_scan(), FROG_BTN_A);
	}
	frog_pad_host_inject_raw(a);
	CHECK_EQ(frog_pad_scan(), FROG_BTN_A);
	/* change seen, confirm differs: the confirmed value is reported one
	 * frame later (it becomes raw_prev) */
	{
		uint32_t q[] = { b, a | b };

		frog_pad_host_queue_raw(q, 2);
		CHECK_EQ(frog_pad_scan(), FROG_BTN_A);
		frog_pad_host_inject_raw(a | b);
		CHECK_EQ(frog_pad_scan(), FROG_BTN_A | FROG_BTN_B);
	}
	/* release */
	frog_pad_host_inject_raw(0);
	CHECK_EQ(frog_pad_scan(), 0);
}

void t_pad_script(void)
{
	const char *dir = fx_tmpdir("pad");
	char path[1024];
	const char *script =
		"# frame-based script\n"
		"0 A\n"
		"2 none\n"
		"3 START+select   # names, any case\n"
		"5 0x30\n"
		"6 -\n"
		"7 bogus+A\n"
		"8 up,left\n";
	uint32_t got[10];
	int i;

	snprintf(path, sizeof(path), "%s/script.txt", dir);
	CHECK_EQ(fx_write(path, script, strlen(script)), 0);
	setenv("FROG_HOST_PAD_SCRIPT", path, 1);
	frog_pad_host_reset();
	frog_pad_open();
	for (i = 0; i < 10; i++)
		got[i] = frog_pad_scan();
	CHECK_EQ(got[0], FROG_BTN_A);
	CHECK_EQ(got[1], FROG_BTN_A);
	CHECK_EQ(got[2], 0);
	CHECK_EQ(got[3], FROG_BTN_START | FROG_BTN_SELECT);
	CHECK_EQ(got[4], FROG_BTN_START | FROG_BTN_SELECT);
	CHECK_EQ(got[5], FROG_BTN_A | FROG_BTN_B);
	CHECK_EQ(got[6], 0);
	CHECK_EQ(got[7], 0); /* a bad line is skipped */
	CHECK_EQ(got[8], FROG_BTN_UP | FROG_BTN_LEFT);
	CHECK_EQ(got[9], FROG_BTN_UP | FROG_BTN_LEFT);
	/* time-based events */
	script = "@0 B\n@40 X\n";
	CHECK_EQ(fx_write(path, script, strlen(script)), 0);
	frog_pad_open();
	CHECK_EQ(frog_pad_scan(), FROG_BTN_B);
	{
		uint64_t t = frog_now_us();
		uint32_t m = 0;

		while (frog_now_us() - t < 2000000 && (m = frog_pad_scan()) != FROG_BTN_X)
			frog_sleep_until_us(frog_now_us() + 5000);
		CHECK_EQ(m, FROG_BTN_X);
		CHECK(frog_now_us() - t >= 30000);
	}
	unsetenv("FROG_HOST_PAD_SCRIPT");
	frog_pad_open();
	CHECK_EQ(frog_pad_scan(), 0);
}

void t_pad_repeat(void)
{
	frog_repeat_t r;
	const uint64_t T = 1000000;

	frog_repeat_reset(&r, 0);
	/* edge */
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T), FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 16667), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 299999), 0);
	/* first repeat at 300 ms, then every 66.667 ms (15 Hz) */
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 300000), FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 366666), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 366667), FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 433334), FROG_BTN_DOWN);
	/* a late frame gives one event, no burst */
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2000000), FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2000001), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2066667), FROG_BTN_DOWN);
	/* release and press again: a new edge, a new 300 ms delay */
	CHECK_EQ(frog_repeat_step(&r, 0, T + 2100000), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2200000), FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2400000), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 2500000), FROG_BTN_DOWN);
	/* A, B, START, SELECT, X, Y: edge only */
	frog_repeat_reset(&r, 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_A | FROG_BTN_START, T), FROG_BTN_A | FROG_BTN_START);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_A | FROG_BTN_START, T + 5 * T), 0);
	/* UP/LEFT/RIGHT/L/R repeat too; a second button joins with its own edge */
	frog_repeat_reset(&r, 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_L, T), FROG_BTN_L);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_L | FROG_BTN_RIGHT, T + 100000), FROG_BTN_RIGHT);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_L | FROG_BTN_RIGHT, T + 300000), FROG_BTN_L);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_L | FROG_BTN_RIGHT, T + 400000),
		 FROG_BTN_RIGHT | FROG_BTN_L);
	frog_repeat_reset(&r, 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_UP | FROG_BTN_LEFT | FROG_BTN_R, T),
		 FROG_BTN_UP | FROG_BTN_LEFT | FROG_BTN_R);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_UP | FROG_BTN_LEFT | FROG_BTN_R, T + 300000),
		 FROG_BTN_UP | FROG_BTN_LEFT | FROG_BTN_R);
	/* buttons held at reset report nothing until released */
	frog_repeat_reset(&r, FROG_BTN_A | FROG_BTN_DOWN);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_A | FROG_BTN_DOWN, T), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_A | FROG_BTN_DOWN, T + 10 * T), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 11 * T), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_A | FROG_BTN_DOWN, T + 12 * T), FROG_BTN_A);
	CHECK_EQ(frog_repeat_step(&r, 0, T + 13 * T), 0);
	CHECK_EQ(frog_repeat_step(&r, FROG_BTN_DOWN, T + 14 * T), FROG_BTN_DOWN);
}
