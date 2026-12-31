/* SPDX-License-Identifier: MIT
 *
 * chips/srtc.c: the S-RTC, a clock with a battery (Dai Kaiju Monogatari 2).  How it works is in clocks.c.
 *
 * Source: Fullsnes, "SNES Cart S-RTC (Realtime Clock) (1 game)".  No source of an emulator was read for it.
 *
 * What the description leaves open: in which banks the two addresses lie.  Here it is 00-3F and 80-BF, as with all others.
 */
#include <stddef.h>
#include <string.h>
#include "chip.h"
#include "clocks.h"

#define CLOCK ((rtc_t *)(void *)sn.chip)

static int begin(void) { return 1; }
static void power(int reset)
{
	if (reset)
		srtc_write(CLOCK, 13);		/* the end of whatever it was */
	else
		srtc_power(CLOCK);
	CLOCK->until = 0;
}
static void run(uint32_t until) { srtc_run(CLOCK, until); }
static int port(uint32_t a) { return !(a & 0x400000) && (a & 0xfffe) == 0x2800; }
static int read(uint32_t a)
{
	if (!port(a) || a & 1)
		return -1;
	run(sn.clock);
	return (sn.mdr & 0xf0) | srtc_read(CLOCK);
}
static void write(uint32_t a, uint8_t v)
{
	if (!port(a) || !(a & 1))
		return;
	run(sn.clock);
	srtc_write(CLOCK, v);
}
static int fits(const void *state) { return clock_fits(state); }

const chip_t chip_srtc = { .name = "S-RTC", .state = sizeof(rtc_t),
	.clock_at = offsetof(rtc_t, kept), .clock_size = sizeof(((rtc_t *)0)->kept),
	.begin = begin, .power = power, .read = read, .write = write, .run = run, .fits = fits };
