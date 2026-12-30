/* SPDX-License-Identifier: MIT
 *
 * chips/clocks.c: the two clocks that a cartridge can have, S-RTC and RTC-4513.
 *
 * Sources: Fullsnes, "SNES Cart S-RTC (Realtime Clock) (1 game)" and "SNES Cart SPC7110 with RTC-4513 Real Time Clock
 * (1 game)"; Super Famicom Development Wiki, "SPC7110", the text on the registers of the clock; Seiko Epson, "Application
 * Manual, Real Time Clock Module RTC-4513", which counts where the others say something else.  No source of an emulator
 * was read for it.
 *
 * The console has no clock that runs while it is off.  So time goes on only while a game is played, by the clocks of the
 * machine, and the save file has to carry it over.  Two things matter there:
 * - The time must never run backwards for a game, also not after the power was cut.
 * - The player writes a save whenever the memory has changed.  A clock that ticks in it would make it write all the time.
 * So the file gets a time that is up to ten minutes ahead of the clock, and a new one only when the clock has nearly got
 * there: a minute before, as the player takes some seconds to write it.  The next time the clock begins with that one.  It
 * skips up to ten minutes then, while the console was off for longer.
 *
 * What the descriptions leave open, and how it is done here:
 * - S-RTC: command 4 does nothing.  An unknown command does nothing, either.
 * - S-RTC: the program sets 12 digits, but reads 13.  The last one is the day of the week, worked out from the date,
 *   0 is a Sunday.  If a program does send a 13th digit, that one counts.
 * - S-RTC: the time that a program reads is the one at the moment when it got the F before it.
 * - S-RTC: the reset button ends what the program was telling or reading.  The time goes on.
 * - RTC-4513: the maker has 3 for writing and C for reading.  The wiki says that both do both on the cartridge, and so it
 *   is here.
 * - RTC-4513: the bit RESET goes off when the clock is not selected any more.  That is only in Fullsnes; the maker says it
 *   of the bit TEST alone.  A program that sets STOP as well, as in the maker's examples, does not notice.  With RESET
 *   alone the clock goes on from 0 as soon as it is not selected any more.
 * - RTC-4513: the 125 microseconds that the 30 second adjustment takes are left out.  What IRQ-F shows for 7.8 ms counts
 *   from the end of the second, also if HOLD ends later; by the maker it begins only then.
 * - RTC-4513: behind MASK, IRQ-F reads as 0, as the maker's text and Fullsnes say.  The maker's diagrams show it as it is.
 *   Reading register D takes it back then, too.
 * - A clock without a save file, or with one that holds no time: S-RTC begins on 1 January 1996, RTC-4513 as the wiki
 *   lists it, but not held, and with the bit that says that the time was lost.  By the maker, anything can be in it then.
 */
#include <string.h>
#include "clocks.h"

enum {
	SECOND = 21477273,	/* clocks of the machine; both games with a clock are for the 60 Hz one */
	PART = SECOND / 64 + 1,	/* the last one is a little shorter */
	AHEAD = 10,		/* minutes */
	EARLY = 1
};

/* ---------------------------------------------------------------- the calendar, digit by digit */

/* one more in two digits; after the last one comes the first, and then it gives 1.  Numbers that cannot be are over, too */
static int up(uint8_t *low, uint8_t *high, unsigned mask, unsigned first, unsigned last)
{
	unsigned n = (*high & mask) * 10u + *low + 1, over = n > last;

	if (over)
		n = first;
	*low = (uint8_t)(n % 10);
	*high = (uint8_t)((*high & ~mask) | n / 10);
	return (int)over;
}
static unsigned days(unsigned month, int leap)
{
	return month == 2 ? 28u + (leap != 0) : 30u + ((month + (month > 7)) & 1);
}

/* ---------------------------------------------------------------- what both have in common */

/* the settings of the RTC-4513 */
enum { ADJUST = 8, IRQ_F = 4, CALENDAR = 2, HOLD = 1 };		/* D */
enum { UNTIL_READ = 2, MASK = 1 };				/* E; bits 2 and 3: how often */
enum { TEST = 8, HOURS_24 = 4, STOP = 2, RESET = 1 };		/* F */

struct kind {
	uint8_t first[16];			/* a clock that was never set */
	int (*runs)(const uint8_t *d);
	int (*good)(const uint8_t *d);		/* is that a time? */
	void (*minute)(uint8_t *d);		/* one more */
};
static int among(unsigned low, unsigned high, unsigned first, unsigned last)
{
	return low < 10 && high * 10 + low >= first && high * 10 + low <= last;
}
static void keep(rtc_t *c, const struct kind *k)
{
	memcpy(c->kept, c->now, sizeof(c->kept));
	c->kept[13] &= (uint8_t)~HOLD;		/* RTC-4513, and 0 with the other: programs hold it only for a moment */
	if (k->runs(c->now))
		for (int i = 0; i < AHEAD; i++)
			k->minute(c->kept);
	c->left = (AHEAD - EARLY) * 60;
}
static void wake(rtc_t *c, const struct kind *k)	/* the first time after power on */
{
	if (c->awake)
		return;
	c->awake = 1;
	for (int i = 0; i < 16; i++)
		c->now[i] = c->kept[i] & 15;
	if (!k->good(c->now))
		memcpy(c->now, k->first, sizeof(c->now));
	keep(c, k);
}
static void second(rtc_t *c, const struct kind *k)
{
	if (up(&c->now[0], &c->now[1], 7, 0, 59))
		k->minute(c->now);
	if (!--c->left)
		keep(c, k);
}

static uint32_t passed(rtc_t *c, uint32_t until)
{
	int32_t clocks = (int32_t)(until - c->until);

	if (clocks <= 0)
		return 0;
	c->until = until;
	return (uint32_t)clocks;
}
int clock_fits(const rtc_t *c) { return c->at < 16; }	/* nothing else is a place in a table */

/* ---------------------------------------------------------------- S-RTC */

/* digits 0-5: seconds, minutes, hours; 6, 7: day; 8: month 1-C; 9, 10: year; 11: century, 9 is 19xx; 12: day of the week */
enum { READY, READS, COMMAND, SETS, NOTHING };

static int s_leap(const uint8_t *d)
{
	unsigned year = d[10] * 10u + d[9];

	return !(year ? year % 4 : (d[11] + 10u) % 4);	/* of the full centuries only every fourth */
}
static void s_minute(uint8_t *d)
{
	if (!up(&d[2], &d[3], 15, 0, 59) || !up(&d[4], &d[5], 15, 0, 23))
		return;
	d[12] = (uint8_t)(d[12] >= 6 ? 0 : d[12] + 1);
	if (!up(&d[6], &d[7], 15, 1, days(d[8], s_leap(d))))
		return;
	if (++d[8] <= 12)
		return;
	d[8] = 1;
	if (up(&d[9], &d[10], 15, 0, 99))
		d[11] = (uint8_t)((d[11] + 1) & 15);
}
static int s_good(const uint8_t *d)
{
	return among(d[0], d[1], 0, 59) && among(d[2], d[3], 0, 59) && among(d[4], d[5], 0, 23) && d[8] >= 1 && d[8] <= 12 &&
	       among(d[6], d[7], 1, days(d[8], s_leap(d))) && among(d[9], d[10], 0, 99) && d[12] < 7;
}
static int s_runs(const uint8_t *d) { (void)d; return 1; }
static const struct kind s_kind = { { 0, 0, 0, 0, 0, 0, 1, 0, 1, 6, 9, 9, 1 }, s_runs, s_good, s_minute };

static uint8_t s_weekday(const uint8_t *d)
{
	unsigned year = 1000 + d[11] * 100u + d[10] * 10u + d[9], month = d[8], n = d[7] * 10u + d[6];

	/* a year that begins in March has its odd day at the end, and the months before a date have 30.6 days each */
	if (month < 3) {
		month += 12;
		year--;
	}
	n += year * 365 + year / 4 - year / 100 + year / 400 + (month + 1) * 306 / 10;
	return (uint8_t)((n + 6) % 7);
}

void srtc_power(rtc_t *c)
{
	memset(c, 0, sizeof(*c));
	memcpy(c->kept, s_kind.first, sizeof(c->kept));
}
void srtc_run(rtc_t *c, uint32_t until)
{
	wake(c, &s_kind);
	for (c->rest += passed(c, until); c->rest >= SECOND; c->rest -= SECOND)
		second(c, &s_kind);
}
uint8_t srtc_read(rtc_t *c)
{
	uint8_t v;

	wake(c, &s_kind);
	if (c->phase == READY) {
		memcpy(c->seen, c->now, sizeof(c->seen));
		c->phase = READS;
		c->at = 0;
		return 15;
	}
	if (c->phase != READS)
		return 0;
	v = c->seen[c->at++];
	if (c->at >= 13)
		c->phase = READY;
	return v;
}
void srtc_write(rtc_t *c, uint8_t v)
{
	v &= 15;
	wake(c, &s_kind);
	if (v == 13)			/* the end; neither this one nor the next is ever a digit */
		c->phase = READY;
	else if (v == 14)
		c->phase = COMMAND;
	else if (c->phase == COMMAND) {
		c->phase = v ? NOTHING : SETS;
		c->at = 0;
	} else if (c->phase == SETS && c->at < 13) {
		c->seen[c->at++] = v;
		if (c->at < 12)
			return;
		memcpy(c->now, c->seen, 12);
		c->now[12] = c->at == 13 ? v : s_weekday(c->now);
		c->rest = 0;
		keep(c, &s_kind);
	}
}

/* ---------------------------------------------------------------- RTC-4513 */

/* Registers 0-5: seconds, minutes, hours; 6-B: day, month, year; C: day of the week; D-F: settings.  In front of the tens
 * is a bit that says that the time has changed while somebody reads, in register 1 one that the time was lost. */
enum { LOST = 8, CHANGED = 8, PM = 4 };
enum { OFF, WANTS_COMMAND, WANTS_PLACE, OPEN, SILENT };

static void e_minute(uint8_t *d)
{
	if (!up(&d[2], &d[3], 7, 0, 59))
		return;
	if (d[15] & HOURS_24) {
		if (!up(&d[4], &d[5], 3, 0, 23))
			return;
	} else {					/* 12, 1, 2 ... 11, and the other half of the day begins with 12 */
		up(&d[4], &d[5], 3, 1, 12);
		if (d[4] != 2 || !(d[5] & 3))
			return;
		d[5] ^= PM;
		if (d[5] & PM)
			return;
	}
	d[12] = (uint8_t)(d[12] >= 6 ? 0 : d[12] + 1);
	if (!(d[13] & CALENDAR))			/* then 6-B are only memory */
		return;
	if (up(&d[6], &d[7], 3, 1, days((d[9] & 1) * 10u + d[8], !((d[11] * 10 + d[10]) & 3))) && up(&d[8], &d[9], 1, 1, 12))
		up(&d[10], &d[11], 15, 0, 99);
}
static int e_good(const uint8_t *d)
{
	unsigned tens = d[5] & 3;

	return among(d[0], d[1] & 7, 0, 59) && among(d[2], d[3] & 7, 0, 59) &&
	       (d[15] & HOURS_24 ? among(d[4], tens, 0, 23) : among(d[4], tens, 1, 12)) && (!(d[13] & CALENDAR) ||
	       (among(d[8], d[9] & 1, 1, 12) && among(d[6], d[7] & 3, 1, 31) && among(d[10], d[11], 0, 99)));	/* 31 November: 1 December comes next */
}
static int e_runs(const uint8_t *d) { return !(d[15] & (STOP | RESET)); }
static const struct kind e_kind = {
	{ 0, LOST, 0, 0, 0, 0, 1, 0, 1, 0, 0, 0, 0, 0, 15, HOURS_24 | STOP }, e_runs, e_good, e_minute
};

void rtc4513_power(rtc_t *c)
{
	memset(c, 0, sizeof(*c));
	memcpy(c->kept, e_kind.first, sizeof(c->kept));
}
/* IRQ-F: with each 64th of a second, second, minute, hour.  LEAST: of these, the shortest that can be over now */
static void e_over(rtc_t *c, unsigned least)
{
	const uint8_t *d = c->now;
	unsigned often = d[14] >> 2;

	if (often >= least && !(d[14] & MASK) && !(often > 1 && d[0] | (d[1] & 7)) && !(often > 2 && d[2] | d[3]))
		c->flag = 1;
}
static void e_second(rtc_t *c)
{
	second(c, &e_kind);
	c->late = CHANGED;
	e_over(c, 1);			/* rtc4513_run() does the 64ths */
}
static void e_from_0(rtc_t *c)				/* the seconds */
{
	c->now[0] = 0;
	c->now[1] &= LOST;
	c->rest = 0;
	c->owed = 0;
	if (!(c->now[14] & UNTIL_READ))
		c->flag = 0;
}
void rtc4513_run(rtc_t *c, uint32_t until)
{
	uint32_t clocks = passed(c, until);

	wake(c, &e_kind);
	if (c->now[15] & (STOP | RESET))
		return;
	if (c->now[14] < 4 && (c->rest % PART + clocks >= PART || c->rest + clocks >= SECOND))	/* 64 times a second */
		c->flag = !(c->now[14] & MASK) || (c->flag && c->now[14] & UNTIL_READ);
	for (c->rest += clocks; c->rest >= SECOND; c->rest -= SECOND) {
		if (c->now[14] >= 4 && !(c->now[14] & UNTIL_READ))
			c->flag = 0;		/* its 7.8 ms are over */
		if (c->now[13] & HOLD)
			c->owed = 1;		/* one second, however long it is held */
		else
			e_second(c);
	}
}
void rtc4513_select(rtc_t *c, int on)
{
	wake(c, &e_kind);
	if (on) {
		if (c->phase == OFF) {
			c->phase = WANTS_COMMAND;
			c->late = 0;
		}
		return;
	}
	c->phase = OFF;
	if (c->now[15] & (TEST | RESET)) {
		c->now[15] &= (uint8_t)~(TEST | RESET);
		keep(c, &e_kind);
	}
}
static uint8_t irq_f(const rtc_t *c)			/* without the mask */
{
	unsigned e = c->now[14];

	return c->flag && (e & UNTIL_READ || (e < 4 ? c->rest % PART : c->rest) < PART / 2);	/* 7.8 ms */
}
/* is bit 3 of this register the one that says that the time has changed?  Without a calendar 6-B are only memory */
static int e_sign(const rtc_t *c, unsigned at)
{
	return at == 3 || at == 5 || at == 12 || ((at == 7 || at == 9) && c->now[13] & CALENDAR);
}
uint8_t rtc4513_read(rtc_t *c)
{
	unsigned at = c->at;
	uint8_t v;

	if (c->phase != OPEN)
		return 0;
	c->at = (uint8_t)((at + 1) & 15);
	v = c->now[at];
	if (e_sign(c, at))
		v = (uint8_t)((v & 7) | c->late);
	if (at == 13) {
		v = (uint8_t)(v | (irq_f(c) && !(c->now[14] & MASK) ? IRQ_F : 0));
		c->flag = 0;
	}
	return v;
}
static void e_control(rtc_t *c, uint8_t v)			/* D */
{
	uint8_t was = c->now[13];

	c->now[13] = v & (CALENDAR | HOLD);
	if (v & ADJUST) {				/* to the nearest minute */
		unsigned half = (c->now[1] & 7) >= 3;

		e_from_0(c);
		if (half) {
			e_minute(c->now);
			e_over(c, 2);
		}
	}
	if (was & HOLD && !(v & HOLD) && c->owed) {
		c->owed = 0;
		e_second(c);
	}
	/* a game may hold it each time it reads: no reason for a new save, if the one that there is lies ahead */
	if (v & ADJUST || (was ^ v) & CALENDAR || !e_runs(c->now))
		keep(c, &e_kind);
}
static void e_set(rtc_t *c, unsigned at, uint8_t v)
{
	if (at == 13) {
		e_control(c, v);
		return;
	}
	if (at > 13 && v == c->now[at] && !(at == 15 && v & RESET))
		return;					/* nothing new, also not for the file */
	if (at == 5)
		v &= c->now[15] & HOURS_24 ? 3 : PM | 1;
	else if (e_sign(c, at))
		v &= 7;
	else if (at == 15 && v & RESET) {
		v &= (uint8_t)~TEST;
		e_from_0(c);
	} else if (at == 14)
		c->flag = irq_f(c);		/* what waits goes on waiting */
	c->now[at] = v;
	keep(c, &e_kind);
}
void rtc4513_write(rtc_t *c, uint8_t v)
{
	v &= 15;
	if (c->phase == WANTS_COMMAND)
		c->phase = v == 3 || v == 12 ? WANTS_PLACE : SILENT;	/* after any other all is disregarded until it is chosen anew */
	else if (c->phase == WANTS_PLACE) {
		c->at = v;
		c->phase = OPEN;
	} else if (c->phase == OPEN) {
		e_set(c, c->at, v);
		c->at = (uint8_t)((c->at + 1) & 15);
	}
}
