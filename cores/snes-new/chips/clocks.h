/* SPDX-License-Identifier: MIT
 *
 * chips/clocks.h: the two clocks that a cartridge can have, S-RTC (Dai Kaiju Monogatari 2) and RTC-4513, which hangs on the
 * SPC7110 (Far East of Eden Zero).  See clocks.c.
 */
#ifndef CLOCKS_H
#define CLOCKS_H
#include <stdint.h>

typedef struct {
	uint8_t kept[16];		/* for the save file: RETRO_MEMORY_RTC.  The only part that others may write to */
	uint8_t now[16];		/* the digits, as the chip shows them */
	uint8_t seen[16];		/* S-RTC: the 13 digits that are being read or written */
	uint8_t awake;			/* 0 after power on: "kept" may just have come from a file */
	uint8_t phase, at;		/* how far the program is in talking to the chip */
	uint8_t late, owed, flag;	/* RTC-4513: a second passed while it was selected, or held; IRQ-F */
	uint16_t left;			/* seconds until "kept" gets a new time, a minute before "now" has reached it */
	uint32_t rest;			/* clocks of the machine since the last second */
	uint32_t until;			/* sn.clock, up to which all this has happened */
} rtc_t;

/* the reset button: "until" goes back to 0, like sn.clock, and what the program was telling or reading ends.  The time goes on */
int clock_fits(const rtc_t *c);			/* from a save state */

void srtc_power(rtc_t *c);
void srtc_run(rtc_t *c, uint32_t until);
uint8_t srtc_read(rtc_t *c);			/* 2800: 4 bits */
void srtc_write(rtc_t *c, uint8_t v);		/* 2801 */

void rtc4513_power(rtc_t *c);
void rtc4513_run(rtc_t *c, uint32_t until);
void rtc4513_select(rtc_t *c, int on);
uint8_t rtc4513_read(rtc_t *c);			/* 4 bits */
void rtc4513_write(rtc_t *c, uint8_t v);
#endif
