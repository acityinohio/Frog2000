/* SPDX-License-Identifier: MIT
 *
 * test/sound.c: what the free test programs do not ask of sound.c.  It builds alone; no arguments; gives 1 if something
 * is wrong.
 *
 * The free programs look at the chip through its registers, and mostly as a CGB.  Here are: the same on the DMG, the
 * odd cases that the sheet has without a program, the samples, and that it does not matter when the chip is brought up.
 *
 * Numbers in brackets are of facts/sound.md.  No source of an emulator was read for it.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/resource.h>
#include <time.h>
#include "../sound.c"

gb_t gb;

static unsigned checks, wrong;
static const char *part = "";
static void is(long got, long want, const char *what, long n)
{
	checks++;
	if (got == want)
		return;
	if (wrong++ < 40)
		printf("%s, %s %ld: %ld, should be %ld\n", part, what, n, got, want);
}
static void near(double got, double want, double off, const char *what, long n)
{
	checks++;
	if (fabs(got - want) <= off)
		return;
	if (wrong++ < 40)
		printf("%s, %s %ld: %g, should be %g, or %g beside it\n", part, what, n, got, want, off);
}

/* ---------------------------------------------------------------- a machine of a clock and DIV, as in machine.c */

static int16_t *heard;				/* all samples, if somebody wants them */
static unsigned n_heard, most_heard;
static void take(void)
{
	for (unsigned i = 0; i < gb_sounds && heard && n_heard < most_heard; i++)
		heard[n_heard++] = gb_sound[i];
	gb_sounds = 0;
}
static void div_to(uint16_t new)
{
	const unsigned fell = gb.div & ~new;

	gb.div = new;
	if (fell & (gb.fast ? 0x2000 : 0x1000))
		sound_step(gb.clock);
}
static void cycle(void)
{
	gb.clock += gb_dots();
	div_to((uint16_t)(gb.div + 4));
	if (gb_sounds > SOUND_MOST / 2)
		take();
}
static void idle(unsigned n) { while (n--) cycle(); }
/* as other_speed() of machine.c; the clock gets odd */
static void speed(void)
{
	const unsigned event = gb.div & (gb.fast ? 0x2000 : 0x1000);

	gb.fast ^= 1;
	gb.clock += gb.fast ? 3 : 2;
	gb.div = 0;
	if (event)
		sound_step(gb.clock);
	sound_to(gb.clock);
}
static void wr(unsigned r, unsigned v) { cycle(); sound_write((uint16_t)(0xff00 | r), (uint8_t)v, gb.clock); }
/* a look that takes no time */
static unsigned now(unsigned r) { return sound_read((uint16_t)(0xff00 | r), gb.clock); }
static int on(unsigned c) { return now(0x26) >> c & 1; }
static unsigned gives(unsigned c) { sound_to(gb.clock); return digital(c); }
static unsigned place(unsigned c) { sound_to(gb.clock); return SND.voice[c].place; }

static void machine(int cgb, uint32_t clock)
{
	memset(&gb, 0, sizeof(gb));
	gb.cgb = (uint8_t)cgb;
	gb.clock = clock;
	sound_power();
	n_heard = 0;
}
/* the chip off and on, with the next event step 0 in 8192 clocks, all channels everywhere, no DAC on */
static void fresh(int cgb)
{
	machine(cgb, 0);
	wr(0x26, 0);
	gb.div = 0;
	sound_write(0xff26, 0x80, gb.clock);
	wr(0x24, 0x77);
	wr(0x25, 0xff);
}
/* n events.  Ends 8 M-cycles behind the last one */
static void events(unsigned n)
{
	while (n--) {
		const unsigned s = (sound_to(gb.clock), SND.step);

		while (SND.step == s) {
			cycle();
			sound_to(gb.clock);
		}
	}
	idle(8);
}
static void pulse_on(unsigned c, unsigned f, unsigned volume, unsigned more)	/* more: of NRx4 */
{
	wr(0x12 + 5 * c, volume);
	wr(0x13 + 5 * c, f & 255);
	wr(0x14 + 5 * c, 0x80 | more | f >> 8);
}
/* so many M-cycles behind the last access channel c is off.  0: not in the next 40 */
static unsigned goes_off(unsigned c)
{
	for (unsigned k = 1; k <= 40; k++) {
		cycle();
		if (!on(c))
			return k;
	}
	return 0;
}

/* ---------------------------------------------------------------- the registers */

static void registers(void)
{
	static const uint8_t boot[] = { 0x80, 0xbf, 0xf3, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf, 0x7f, 0xff, 0x9f,
		0xff, 0xbf, 0xff, 0xff, 0x00, 0x00, 0xbf, 0x77, 0xf3, 0xf1, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
		0xff, 0xff };

	part = "registers";
	for (int cgb = 0; cgb < 2; cgb++) {
		machine(cgb, 0);
		for (unsigned r = 0; r < sizeof(boot); r++)
			is(now(0x10 + r), boot[r], "after the boot program [16.1]: FF", 0x10 + r);
		if (cgb)
			is(now(0x76) | now(0x77), 0, "after the boot program: PCM", 0);
		is(SND.step, !cgb, "after the boot program: next step [16.3]", 0);
		is(now(0x30), cgb ? 0x00 : 0x84, "after the boot program: FF", 0x30);
		is(now(0x3f), cgb ? 0xff : 0xda, "after the boot program: FF", 0x3f);
		heard = malloc(2 * 2000), most_heard = 2000;
		idle(40000);
		sound_to(gb.clock);
		take();
		is(n_heard, 1220, "samples", 0);
		for (unsigned i = 0; i < n_heard; i++)
			is(heard[i], 0, "silence after the boot program", i);
		free(heard);
		heard = NULL;
		wr(0x26, 0);
		for (unsigned r = 0; r < 20; r++)	/* off: nothing is taken, but lengths on the DMG */
			wr(0x10 + r, 0xff);
		for (unsigned c = 0; c < 4; c++)
			is(SND.voice[c].length, cgb ? 0 : 1, "length after writes to a chip that is off [3.2, 3.3]", c);
		is(now(0x26), 0x70, "NR52 off [3.1]", 0);
		is(now(0x11), 0x3f, "NR11 off", 0);
		wr(0x30, 0x5a);
		is(now(0x30), 0x5a, "wave memory while the chip is off [3.4]", 0);
		gb.div = 0x1000;
		sound_write(0xff26, 0x80, gb.clock);
		is(SND.step, 7, "first step if DIV's bit is 1 [4.4]", 0);
		is(now(0x26), 0xf0, "NR52 on", 0);
		wr(0x24, 0x35);
		events(3);
		wr(0x26, 0xff);
		is(now(0x24), 0x35, "NR52 written again does nothing [3.6]: NR50", 0);
		is(SND.step, 2, "NR52 written again: step", 0);
		gb.fast = (uint8_t)cgb;
		wr(0x26, 0);
		gb.div = 0x1000;
		sound_write(0xff26, 0x80, gb.clock);
		is(SND.step, cgb ? 0 : 7, "double speed looks at the next bit [4.1]", 0);
	}
}

/* ---------------------------------------------------------------- lengths */

static void lengths(void)
{
	part = "lengths";
	for (int cgb = 0; cgb < 2; cgb++)
		for (unsigned c = 0; c < 4; c++) {
			const unsigned r1 = 0x11 + 5 * c, r4 = r1 + 3, most = c == 2 ? 256 : 64;

			for (unsigned half = 0; half < 2; half++) {
				fresh(cgb);
				wr(c == 2 ? 0x1a : r1 + 1, 0xf0);
				if (half)
					events(1);
				wr(r1, most - 3);
				wr(r4, 0xc0);			/* 3, less the extra clock [5.5] */
				is(SND.voice[c].length, 3 - half, "counter", c);
				events(half ? 4 : 5);
				is(on(c), 0, "length 3 ends", c);
				is(SND.voice[c].length, 0, "and stays 0", c);
				events(4);
				is(SND.voice[c].length, 0, "still", c);
				wr(r1, 0);
				is(on(c), 0, "a new length does not bring it back [5.3]", c);
				is(SND.voice[c].length, most, "0 is the most [5.1]", c);

				fresh(cgb);			/* the maximum at the trigger [5.4, 5.7] */
				wr(c == 2 ? 0x1a : r1 + 1, 0xf0);
				SND.voice[c].length = 0;
				if (half)
					events(1);
				wr(r4, 0xc0);
				is(SND.voice[c].length, most - half, "maximum", c);
				wr(r4, 0xc0);
				is(SND.voice[c].length, most - half, "on to on: no extra clock [5.6]", c);
				wr(r4, 0x00);
				wr(r4, 0x00);
				is(SND.voice[c].length, most - half, "off: no extra clock", c);
				is(on(c), 1, "on", c);
				wr(r1, most - 1);
				wr(r4, 0x40);			/* 1, and the extra clock takes it */
				is(on(c), !half, "the extra clock ends it", c);
				if (c < 2 && half) {		/* not with a trigger: it was on all the time [8.5] */
					wr(r4, 0x87);
					wr(r1, 63);
					wr(r4, 0xc7);
					is(SND.voice[c].next - gb.clock, 4 * (256 + 1), "extra clock and trigger", c);
				}

				fresh(cgb);			/* [5.8, 5.9] */
				if (half)
					events(1);
				wr(r1, most - 1);
				wr(r4, 0xc0);
				is(SND.voice[c].length, half ? most - 1 : 1, "extra clock, then trigger", c);
				is(on(c), 0, "without a DAC it stays off", c);
			}
		}
}

/* The event of step 0 ends channel 2.  Is it still on in the M-cycle of the event, and in the next one? [4.6, 4.9] */
static void event_is(int late, const char *what)
{
	while (SND.step)
		events(1);
	wr(0x16, 63);
	wr(0x17, 0xf0);
	wr(0x19, 0xc0);
	while ((gb.div & (gb.fast ? 0x3fff : 0x1fff)) != (gb.fast ? 0x3ffc : 0x1ffc))
		cycle();
	is(on(1), 1, what, 0);
	cycle();
	is(on(1), late, what, 1);
	cycle();
	is(on(1), 0, what, 2);
}
static void late_events(void)
{
	part = "events behind a speed switch";
	fresh(1);
	event_is(0, "normal speed");
	speed();
	event_is(1, "double speed, the first time");
	cycle();
	div_to(0);
	event_is(1, "DIV written");
	speed();
	event_is(0, "normal speed again");
	speed();
	event_is(0, "double speed, the second time");
	speed();
	speed();
	event_is(1, "double speed, the third time");
	wr(0x26, 0);
	wr(0x26, 0x80);
	event_is(0, "the chip off and on");
	speed();
	speed();
	event_is(1, "double speed, the next time");
	wr(0x26, 0);
	speed();
	speed();
	wr(0x26, 0x80);
	event_is(0, "a switch while the chip is off");
}

/* ---------------------------------------------------------------- envelopes */

/* the volume behind each of n events */
static void volumes(unsigned c, const char *want, const char *what)
{
	for (unsigned k = 0; want[k]; k++) {
		events(1);
		is(SND.voice[c].volume, want[k] <= '9' ? want[k] - '0' : want[k] - 'a' + 10, what, k + 1);
	}
}
static void envelopes(void)
{
	/* [7.2, 7.3]: V = 5.  Old: up 0, up 3, down 0, down 3; new: up 0, up 3, down 0, down 3 */
	static const uint8_t nrx2[4] = { 0x08, 0x0b, 0x50, 0x03 };
	static const uint8_t cgb_e[4][4] = { { 6, 6, 11, 10 }, { 5, 5, 11, 11 }, { 10, 10, 5, 4 }, { 9, 9, 5, 5 } };
	static const uint8_t older[4][4] = { { 6, 6, 10, 10 }, { 5, 5, 11, 11 }, { 10, 10, 6, 6 }, { 9, 9, 7, 7 } };

	part = "envelopes";
	for (int cgb = 0; cgb < 2; cgb++)
		for (unsigned c = 0; c < 4; c += c == 1 ? 2 : 1) {
			const unsigned r = 0x12 + 5 * c;

			for (unsigned a = 0; a < 16; a++) {
				fresh(cgb);
				wr(r, 0x50 | nrx2[a / 4]);
				wr(r + 2, 0x80);
				wr(r, 0xa0 | nrx2[a % 4]);
				is(SND.voice[c].volume, (cgb ? cgb_e : older)[a / 4][a % 4], "NRx2 while it plays", a);
				wr(r, nrx2[a % 4] & 7);
				is(on(c), 0, "the DAC takes the channel along [7.1]", a);
			}
			fresh(cgb);			/* [7.5] */
			wr(r, 0x38);
			wr(r + 2, 0x80);
			for (unsigned k = 0; k < 15; k++)
				wr(r, 0x38);
			is(SND.voice[c].volume, 2, "fifteen times 08", c);

			fresh(cgb);			/* step 7 is the 8th event */
			wr(r, 0xe9);
			wr(r + 2, 0x80);
			volumes(c, "eeeeeeeffffffff", "up 1");
			is(SND.voice[c].stopped, 0, "15 is not the end yet", c);
			events(1);
			is(SND.voice[c].stopped, 1, "but the next move is [6.3]", c);
			wr(r, 0xe1);			/* down: 16 - 15, and no move any more */
			volumes(c, "11111111111111111", "no move behind the end");
			wr(r + 2, 0x80);		/* [6.1, 7.8]; the next event is step 1 */
			volumes(c, "eeeeeedddddddd", "a trigger sets it right");

			fresh(cgb);
			wr(r, 0x12);
			wr(r + 2, 0x80);
			volumes(c, "111111111111111000000000000000000", "down 2");
			is(on(c), 1, "volume 0 leaves it on [6.10]", c);
			is(SND.voice[c].stopped, 1, "stopped", c);

			fresh(cgb);			/* an envelope that has stopped [7.2, 7.3] */
			wr(r, 0x11);
			wr(r + 2, 0x80);
			events(16);
			is(SND.voice[c].stopped, 1, "down 1 from 1", c);
			wr(r, 0x10);
			is(SND.voice[c].volume, cgb ? 0 : 2, "NRx2 when it has stopped", 1);
			wr(r, 0x10);
			is(SND.voice[c].volume, cgb ? 0 : 4, "NRx2 when it has stopped", 2);

			fresh(cgb);			/* [6.4] */
			events(7);
			wr(r, 0x59);
			wr(r + 2, 0x80);
			volumes(c, "555555556", "the trigger came just before step 7");

			fresh(cgb);			/* [6.6] */
			wr(r, 0x08);
			wr(r + 2, 0x80);
			wr(r, 0x0a);
			volumes(c, "1222222222222223", "period 0 to 2");

			fresh(cgb);			/* [6.7, 6.8]: 2 to 1 and 0 */
			wr(r, 0x5a);
			wr(r + 2, 0x80);
			wr(r, 0x59);
			volumes(c, "5555555555555556666666677777777", "period 2 to 1");
			wr(r, 0x58);
			volumes(c, "7777777777", "period 0");
		}
}

/* ---------------------------------------------------------------- the sweep */

static void sweeps(void)
{
	part = "sweep";
	for (int cgb = 0; cgb < 2; cgb++) {
		for (unsigned by = 1; by < 8; by++) {
			static const uint16_t most[8] = { 0, 0x555, 0x666, 0x71c, 0x787, 0x7c1, 0x7e0, 0x7f0 };

			fresh(cgb);				/* the check of a trigger [9.2, 9.8, 9.9] */
			wr(0x10, by);
			pulse_on(0, most[by], 0xf0, 0);
			is(goes_off(0), 0, "the highest F", by);
			pulse_on(0, most[by] + 1u, 0xf0, 0);
			is(goes_off(0), 2 + by, "one more", by);
			pulse_on(0, 0x7ff, 0xf0, 0);
			idle(by);
			wr(0x10, 0);				/* [9.10] */
			is(goes_off(0), 0, "shift 0 takes the check away", by);
			wr(0x10, by);
			pulse_on(0, 0x7ff, 0xf0, 0);
			wr(0x10, 8 | by);
			is(goes_off(0), 0, "down does, too", by);
			wr(0x10, by);				/* [9.7] */
			is(on(0), 0, "but then up ends it", by);

			/* the second check of an event, and the first one.  F stays below the end, the next is above */
			fresh(cgb);
			events(2);
			wr(0x10, 0x10 | by);
			pulse_on(0, most[by], 0xf0, 0);
			while (SND.step == 2)
				cycle();
			is(SND.shadow, most[by] + (most[by] >> by), "the new F", by);
			is((REG[NR14] & 7) << 8 | REG[NR13], SND.shadow, "is the one of the tone, too", by);
			{
				const unsigned over = SND.shadow + (SND.shadow >> by) > 2047;

				is(goes_off(0), over ? 1 + by : 0, "second check", by);
			}
			fresh(cgb);
			events(2);
			wr(0x10, 0x10);
			pulse_on(0, most[by] + 1u, 0xf0, 0);
			wr(0x10, 0x10 | by);			/* no check at the trigger, as the shift was 0 */
			while (SND.step == 2)
				cycle();
			is(on(0), 1, "the first check, at once", by);
			is(goes_off(0), 1, "the first check, one step later", by);
		}
		fresh(cgb);				/* the check and a move at one clock: the check is first */
		wr(0x10, 1);
		pulse_on(0, 0x7ff, 0xf0, 0);
		idle(3);
		is(on(0), 0, "check and move together", 0);
		is(SND.voice[0].place, 0, "check and move together: place", 0);
		wr(0x10, 0x0b);				/* the calculation of a trigger counts from there on [9.7] */
		pulse_on(0, 0x100, 0xf0, 0);
		wr(0x10, 0x03);
		is(on(0), 0, "down was used at the trigger", 0);
		/* shift 0 [9.4] */
		for (unsigned f = 1023; f <= 1024; f++) {
			fresh(cgb);
			wr(0x10, 0x10);
			pulse_on(0, f, 0xf0, 0);
			events(7);
			is(on(0), f == 1023, "shift 0, F", f);
			is(SND.voice[0].on ? SND.shadow : 1023, 1023, "shift 0 does not change F", f);
		}
		/* period 0: the timer runs with 8, and takes the new one when it ends [9.3, 9.13] */
		fresh(cgb);
		wr(0x10, 0x01);
		pulse_on(0, 0x100, 0xf0, 0);
		wr(0x10, 0x21);
		events(3 + 4 * 7 - 1);
		is(SND.shadow, 0x100, "period 0 then 2: not yet", 0);
		events(1);
		is(SND.shadow, 0x180, "after 8", 0);
		events(7);
		is(SND.shadow, 0x180, "then 2: not yet", 0);
		events(1);
		is(SND.shadow, 0x240, "then 2", 0);
		/* on or off is settled at the trigger [9.1] */
		fresh(cgb);
		pulse_on(0, 0x100, 0xf0, 0);
		wr(0x10, 0x11);
		events(40);
		is(SND.shadow, 0x100, "the sweep was off at the trigger", 0);
		/* an F that is written lasts until the next event [9.5] */
		fresh(cgb);
		wr(0x10, 0x11);
		pulse_on(0, 0x100, 0xf0, 0);
		wr(0x13, 0x33);
		wr(0x14, 0x03);
		is(pitch(0), 2048 - 0x333, "the F that was written", 0);
		events(3);
		is(pitch(0), 2048 - 0x180, "the sweep writes over it", 0);
		/* down [9.6, 9.7] */
		fresh(cgb);
		wr(0x10, 0x1c);
		pulse_on(0, 0x5b0, 0xf0, 0);
		events(3);
		is(SND.shadow, 0x555, "down 4", 0);
		wr(0x10, 0x00);
		is(on(0), 0, "down was used", 0);
		fresh(cgb);
		wr(0x10, 0x18);					/* shift 0: nothing at the trigger, but at the event */
		pulse_on(0, 0x5b0, 0xf0, 0);
		wr(0x10, 0x10);
		is(on(0), 1, "down was not used", 0);
		wr(0x10, 0x18);
		events(3);
		is(SND.shadow, 0x5b0, "down 0 changes nothing", 0);
		wr(0x10, 0x10);
		is(on(0), 0, "down 0 was used", 0);
		/* a trigger near an event [9.11] */
		for (unsigned k = 1; k <= 4; k++) {
			fresh(cgb);
			wr(0x10, 0x11);
			wr(0x12, 0xf0);
			wr(0x13, 0);
			events(2);
			while ((0x2000u - (gb.div & 0x1fff)) / 4 > k + 1)
				cycle();
			wr(0x14, 0x81);				/* k M-cycles before the event */
			while (SND.step == 2)
				cycle();
			is(SND.shadow, k >= 3 ? 0x180 : 0x100, "trigger so many M-cycles before the event", k);
		}
	}
}

/* ---------------------------------------------------------------- channels 1 and 2 */

static void pulses(void)
{
	static const uint8_t wave8[4][8] = { { 0, 0, 0, 0, 0, 0, 0, 1 }, { 1, 0, 0, 0, 0, 0, 0, 1 },
		{ 1, 0, 0, 0, 0, 1, 1, 1 }, { 0, 1, 1, 1, 1, 1, 1, 0 } };

	part = "pulses";
	for (int cgb = 0; cgb < 2; cgb++)
		for (unsigned c = 0; c < 2; c++)
			for (unsigned duty = 0; duty < 4; duty++) {
				const unsigned l = 3;

				fresh(cgb);
				wr(0x11 + 5 * c, duty << 6);
				pulse_on(c, 2048 - l, 0xa0, 0);
				for (unsigned k = 1; k <= 60; k++) {		/* [8.1-8.4] */
					const unsigned moves = k < l + 2 ? 0 : (k - 2) / l;

					cycle();
					is(gives(c), moves && wave8[duty][moves & 7] ? 10 : 0, "behind a trigger", k);
				}
				/* again [8.5, 8.6]: 19 moves are done, and the place stays */
				is(place(c), 19 & 7, "place", duty);
				pulse_on(c, 2048 - 20, 0xa0, 0);
				{
					const unsigned was = place(c);

					idle(20);
					is(place(c), was, "it was on: not yet", duty);
					idle(1);
					is(place(c), (was + 1) & 7, "it was on: L + 1", duty);
				}
				{					/* off: it stands still [8.7] */
					const unsigned was = place(c);

					wr(0x12 + 5 * c, 0);
					idle(100);
					pulse_on(c, 2048 - 20, 0xa0, 0);
					idle(21);
					is(place(c), was, "it was off: not yet", duty);
					idle(1);
					is(place(c), (was + 1) & 7, "it was off: L + 2", duty);
				}
			}
	/* a new F behind a trigger does not count for the first move; later it counts from the next one on [8.8] */
	fresh(1);
	pulse_on(0, 2048 - 20, 0xa0, 0);
	idle(1);
	wr(0x13, 2048 - 10 - 0x700);
	idle(19);
	is(place(0), 0, "new F behind a trigger: not yet", 0);
	idle(1);
	is(place(0), 1, "new F behind a trigger: L + 2 of the old one", 0);
	idle(9);
	is(place(0), 1, "then the new one: not yet", 0);
	idle(1);
	is(place(0), 2, "then the new one", 0);
	idle(9);
	wr(0x13, 2048 - 30 - 0x700);				/* in the M-cycle of a move */
	idle(29);
	is(place(0), 3, "in the M-cycle of a move: not yet", 0);
	idle(1);
	is(place(0), 4, "in the M-cycle of a move", 0);
	wr(0x13, 2048 - 10 - 0x700);				/* one later: too late */
	idle(28);
	is(place(0), 4, "one later: not yet", 0);
	idle(1);
	is(place(0), 5, "one later", 0);
	/* double speed, between two steps [1.5, 1.6]: W counts as 2 clocks later */
	for (unsigned odd = 0; odd < 2; odd++) {
		fresh(1);
		gb.fast = 1;
		wr(0x12, 0xa0);
		wr(0x13, 2048 - 5 - 0x700);
		if (((gb.clock + 2 - SND.beat) >> 1 & 1) == odd)
			idle(1);
		wr(0x14, 0x87);
		is((gb.clock - SND.beat) >> 1 & 1, !odd, "place of the write", odd);
		idle(13 + !odd);
		is(place(0), 0, "double speed: not yet", odd);
		idle(1);
		is(place(0), 1, "double speed: 2 * (L + 2)", odd);
	}
	/* every trigger that comes within L + 1 steps makes it stand still */
	fresh(0);
	for (unsigned k = 0; k < 20; k++) {
		pulse_on(0, 2048 - 8, 0xa0, 0);
		idle(4);
	}
	is(place(0), 0, "triggered too often", 0);
}

/* ---------------------------------------------------------------- channel 3 */

static void wave_fill(void)
{
	for (unsigned k = 0; k < 16; k++)
		wr(0x30 + k, 0x10 * k + 15 - k);		/* place p gives p / 2, or 15 - p / 2 */
}
static unsigned wave_has(unsigned place) { return place & 1 ? 15 - place / 2 : place / 2; }
static void wave_on(unsigned l)
{
	wr(0x1a, 0x80);
	wr(0x1c, 0x20);
	wr(0x1d, (2048 - l) & 255);
	wr(0x1e, 0x80 | (2048 - l) >> 8);
}
static void waves(void)
{
	part = "channel 3";
	for (int cgb = 0; cgb < 2; cgb++) {
		for (unsigned l = 1; l < 12; l++) {		/* [10.1, 10.2] */
			fresh(cgb);
			wave_fill();
			wave_on(l);
			for (unsigned k = 1; k < 200; k++) {
				const unsigned half = 2 * k, done = half < l + 3 ? 0 : 1 + (half - l - 3) / l;

				cycle();
				is(gives(2), done ? wave_has(done & 31) : 0, "M-cycles behind a trigger", k);
				/* [11.2-11.4] */
				if (cgb)
					is(now(0x35), 0x10 * (done / 2 & 15) + 15 - (done / 2 & 15), "a read", k);
				else
					is(now(0x35), done && (half - l - 3) % l == 0 ?
						0x10 * (done / 2 & 15) + 15 - (done / 2 & 15) : 0xff, "a read", k);
			}
			/* again: the last byte stays, and its upper half is heard [10.2, 10.3] */
			while (place(2) != 7)
				cycle();
			sound_write(0xff1e, 0x87, gb.clock);
			is(gives(2), 3, "between trigger and fetch the old byte", l);
			sound_write(0xff1c, 0x40, gb.clock);
			is(gives(2), 1, "half [10.5]", l);
			sound_write(0xff1c, 0x60, gb.clock);
			is(gives(2), 0, "a quarter", l);
			sound_write(0xff1a, 0x00, gb.clock);
			is(on(2), 0, "no DAC [10.7]", l);
			is(now(0x35), 0x5a, "off: plain memory [11.1]", l);
			sound_write(0xff1c, 0x20, gb.clock);
			sound_write(0xff1a, 0x80, gb.clock);
			is(gives(2), 0, "off", l);
			sound_write(0xff1e, 0x87, gb.clock);
			is(gives(2), 3, "the byte is still there [10.4]", l);
			wr(0x26, 0);
			wr(0x26, 0x80);
			wave_on(100);
			is(gives(2), 0, "but not behind power off", l);
		}
		/* DMG: writes [11.3]; CGB: to the byte that plays, which is heard when it is fetched again [11.2] */
		fresh(cgb);
		wave_fill();
		wave_on(5);					/* fetches at 4, 6.5, 9 M-cycles */
		idle(2);
		wr(0x3c, 0x77);
		is(REG[WAVE], cgb ? 0x77 : 0x0f, "a write before the first fetch", 3);
		wr(0x3c, 0x66);
		is(REG[WAVE], 0x66, "a write with a fetch", 4);
		is(gives(2), cgb ? 7 : 15, "which came first", 4);
		idle(1);
		wr(0x3c, 0x55);
		is(REG[WAVE], cgb ? 0x55 : 0x66, "a write beside it", 6);
		wr(0x3c, 0x44);
		is(REG[WAVE + 1], cgb ? 0x44 : 0x1e, "a write beside it", 7);
		idle(1);
		wr(0x3c, 0x33);
		is(REG[WAVE + 1], 0x33, "a write with a fetch", 9);
		is(now(0x3c), 0x33, "a read with a fetch", 9);
		/* [11.5] */
		for (unsigned b = 0; b < 16; b++)
			for (int beside = -1; beside < 2; beside++) {
				const unsigned at = b ? 2 * b : 32;	/* fetch this place */

				fresh(cgb);
				wave_fill();
				wave_on(9);
				while (gb.clock != SND.clock || SND.voice[2].fresh ||
				       SND.voice[2].next - gb.clock != 2 || SND.voice[2].place != ((at - 1) & 31)) {
					cycle();
					sound_to(gb.clock);
				}
				SND.voice[2].next += beside < 0 ? 2 : beside ? 4 : 0;
				sound_write(0xff1e, 0x87, gb.clock);
				for (unsigned k = 0; k < 4; k++) {
					const unsigned from = cgb || beside ? k : b < 4 ? (k ? k : b) : (b & 12) + k;

					is(REG[WAVE + k], 0x10 * from + 15 - from, "spoilt by a trigger", b);
				}
			}
	}
	/* a new F in the M-cycle of a fetch [O7] */
	fresh(0);
	wave_on(5);
	idle(3);
	wr(0x1d, 2048 - 8 - 0x700);				/* 4 behind the trigger, with the fetch */
	idle(3);
	is(place(2), 1, "new F with a fetch: not yet", 0);
	idle(1);
	is(place(2), 2, "new F with a fetch", 0);
	is(SND.voice[2].next - gb.clock, 16, "and from there on", 0);
}

/* ---------------------------------------------------------------- channel 4 */

static unsigned shifts_until(unsigned most)	/* M-cycles until the register changes */
{
	const unsigned was = SND.noise;

	for (unsigned k = 1; k <= most; k++) {
		cycle();
		sound_to(gb.clock);
		if (SND.noise != was)
			return k;
	}
	return 0;
}
/* the next access will be at an odd step, or at an even one */
static void to_step(unsigned odd)
{
	while (((gb.clock + gb_dots() - SND.beat) >> 2 & 1) != odd)
		cycle();
}
static void noises(void)
{
	static const uint16_t after[] = { 1, 2, 7, 8, 15, 16, 31, 100, 1000 };	/* [12.4] */
	static const uint16_t bits15[] = { 0x4000, 0x6000, 0x7f00, 0x7f80, 0x3fff, 0x5fff, 0x4fff, 0x5fe6, 0x55e6 };
	static const uint16_t bits7[] = { 0x4040, 0x6060, 0x3f3f, 0x5fdf, 0x4fcf, 0x67e7, 0x30b0, 0x34b4, 0x3131 };
	/* [12.10]: NR43, first shift with W even and odd */
	static const uint8_t first[][3] = { { 0x01, 5, 4 }, { 0x10, 4, 4 }, { 0x02, 5, 6 }, { 0x20, 6, 6 },
		{ 0x03, 7, 8 }, { 0x12, 9, 10 }, { 0x04, 9, 10 }, { 0x21, 11, 10 }, { 0x30, 10, 10 } };

	part = "noise";
	for (int cgb = 0; cgb < 2; cgb++) {
		for (unsigned i = 0; i < sizeof(first) / 3; i++)
			for (unsigned odd = 0; odd < 2; odd++) {
				fresh(cgb);
				wr(0x21, 0xf0);
				wr(0x22, first[i][0]);
				to_step(odd);
				wr(0x23, 0x80);
				is((gb.clock - SND.beat) >> 2 & 1, odd, "place of the write", i);
				is(shifts_until(40), first[i][1 + odd], "first shift, NR43", first[i][0]);
				/* again, while it plays: a step later [12.13, O5] */
				to_step(!odd);
				wr(0x23, 0x80);
				is(shifts_until(40), first[i][1 + odd] + 1, "again: first shift, NR43", first[i][0]);
			}
		for (unsigned wide = 0; wide < 2; wide++) {
			unsigned n = 0;

			fresh(cgb);
			wr(0x21, 0xf0);
			wr(0x22, wide ? 0x00 : 0x08);
			wr(0x23, 0x80);
			for (unsigned k = 0; k < 9; k++) {
				for (; n < after[k]; n++)
					is(shifts_until(4) != 0, 1, "it goes on", n);
				is(SND.noise, (wide ? bits15 : bits7)[k], "register after shifts", after[k]);
			}
		}
		for (unsigned s = 0; s < 16; s++)		/* how often [12.5, 12.6] */
			for (unsigned r = 0; r < 8; r++) {
				const unsigned each = (r ? 2 * r : 1) << (s + 1);

				fresh(cgb);
				wr(0x21, 0xf0);
				wr(0x22, s << 4 | r);
				wr(0x23, 0x80);
				if (s > 9)			/* long: the counter is set near the end */
					SND.count = (uint16_t)((1u << (s > 13 ? 13 : s)) - 1);
				if (s > 13) {
					is(shifts_until(200), 0, "no shift with s", s);
					SND.count = 0x3ffe;
					is(shifts_until(200), 0, "no shift with s, when the counter begins again", s);
					continue;
				}
				is(shifts_until(20000) != 0, 1, "a shift with s", s);
				if (s <= 9)
					is(shifts_until(20000), each, "M-cycles from shift to shift, NR43", s << 4 | r);
			}
		/* another bit of the counter [12.11, O6]; another width counts from the next shift on [12.2] */
		fresh(cgb);
		wr(0x21, 0xf0);
		wr(0x22, 0x77);
		wr(0x23, 0x80);
		SND.count = 0x10;
		SND.noise = 0x0002;
		sound_write(0xff22, 0x17, gb.clock);
		is(SND.noise, 2, "0 to 0: no shift", 0);
		sound_write(0xff22, 0x4f, gb.clock);
		is(SND.noise, 1, "0 to 1: a shift", 0);
		sound_write(0xff22, 0x17, gb.clock);
		is(SND.noise, 1, "1 to 0: none", 0);
		SND.count = 0x30;
		sound_write(0xff22, 0x4f, gb.clock);
		is(SND.noise, 0, "0 to 1: a shift", 1);
		sound_write(0xff22, 0x5f, gb.clock);
		is(SND.noise, 0, "1 to 1: none", 0);
		is(gives(3), 0, "0 gives 0", 0);
		SND.noise = 3;
		is(gives(3), 15, "1 gives the volume", 0);
		/* r: at once in the step in which the divider was loaded, else from its next load on; to and from 0 */
		fresh(cgb);
		wr(0x21, 0xf0);
		wr(0x22, 0x03);
		wr(0x23, 0x80);
		shifts_until(20);
		sound_write(0xff22, 0x02, gb.clock);		/* in the step of a count; every second one shifts */
		is(shifts_until(40), 8, "r 3 to 2 with a count", 0);
		idle(1);
		sound_write(0xff22, 0x03, gb.clock);
		is(shifts_until(40), 3 + 6, "r 2 to 3 one later", 0);
		idle(2);
		sound_write(0xff22, 0x00, gb.clock);
		is(shifts_until(40), 2, "r 3 to 0", 0);
		idle((~(gb.clock - SND.beat) >> 2) & 1);	/* to an odd step */
		{
			const unsigned to = SND.count & 1 ? 2 : 1;

			sound_write(0xff22, 0x02, gb.clock);
			is(shifts_until(40), 4 * to, "r 0 to 2", 0);
		}
		wr(0x26, 0);
		is(SND.noise | SND.count | SND.voice[3].load, 0, "a channel that is off keeps nothing", 0);
	}
}

/* ---------------------------------------------------------------- the samples */

static void kernels(void)
{
	part = "kernels";
	for (unsigned r = 0; r < 32; r++) {
		long sum = 0, middle = 0;

		for (unsigned k = 0; k < 16; k++) {
			sum += K[r][k];
			middle += (long)K[r][k] * k * 64;
			is(K[r][k], K[31 - r][15 - k], "the other way round", r);
		}
		is(sum, 32768, "sum of row", r);
		near((double)middle / 32768, 7 * 64 + 2 * r + 1, 2, "its middle, in 64ths", r);
	}
	for (uint32_t t = 0xffffbf00u; t != 0x8100; t++) {
		const uint32_t end = next_sample(t);

		const unsigned in = (t & 16383) * 125 >> 14, in_end = (end & 16383) * 125 >> 14;

		if (end - t > 132 || end == t || (in_end ? in_end : 125) != in + 1 ||
		    ((end - 1) & 16383) * 125 >> 14 != in) {
			is(0, 1, "the end of the sample of clock", t);
			break;
		}
	}
}

/* What comes out, made again in another way: clock by clock, all in a long row of 64 bit numbers */
static uint32_t seed;
static unsigned dice(unsigned n)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed % n;
}
static void made_again(void)
{
	enum { CYCLES = 200000, N = CYCLES * 4 / 131 + 40 };
	static int64_t row[N];
	static int16_t got[N];
	int was[4];
	int64_t sum = 0, mean = 0;
	uint32_t begin;

	part = "samples made again";
	seed = 4711;
	heard = got, most_heard = N;
	memset(row, 0, sizeof(row));
	machine(0, 0xffffc000u - 16384 * 7);			/* so that the clock runs over */
	begin = gb.clock;
	for (unsigned c = 0; c < 4; c++) {
		was[c] = level(c);
		sum += was[c] * 32768;
	}
	mean = sum;
	for (unsigned k = 0; k < CYCLES; k++) {
		const unsigned what = dice(64);

		/* at the middle of the M-cycle, at its end, and behind the access: a step that NR43 makes itself goes
		 * with the kernel of the new value */
		for (unsigned part = 0; part < 3; part++) {
			if (part == 0)
				sound_to(gb.clock + 2);
			else if (part == 1) {
				cycle();
				sound_to(gb.clock);
			} else if (what == 0)
				sound_write((uint16_t)(0xff11 + 5 * dice(4)), (uint8_t)dice(256), gb.clock);
			else if (what == 1)
				sound_write((uint16_t)(0xff12 + 5 * dice(2)), (uint8_t)dice(256), gb.clock);
			else if (what == 2)
				sound_write((uint16_t)(0xff13 + 5 * dice(2)), (uint8_t)dice(256), gb.clock);
			else if (what == 3)
				sound_write(dice(2) ? 0xff14 : 0xff19, (uint8_t)(0x80 | dice(7)), gb.clock);
			else if (what == 4)
				sound_write(0xff1e, (uint8_t)(0x87 | dice(256)), gb.clock);
			else if (what == 5)
				sound_write(0xff1d, (uint8_t)(dice(2) ? 0xe1 + dice(31) : dice(256)), gb.clock);
			else if (what == 6)
				sound_write((uint16_t)(0xff24 + dice(2)), (uint8_t)dice(256), gb.clock);
			else if (what == 7)
				sound_write((uint16_t)(0xff21 + dice(3)), (uint8_t)dice(256), gb.clock);
			else if (what == 8)
				sound_write(dice(8) ? 0xff1c : 0xff1a, (uint8_t)(dice(256) | 0x80), gb.clock);
			for (unsigned c = 0; c < 4; c++) {
				const int d = level(c) - was[c];
				const uint64_t at = (uint64_t)(SND.clock - begin) * 125;
				int64_t *a = row + at / 16384;
				const unsigned f = at % 16384;

				was[c] += d;
				if (c < 3 || REG[NR43] & 8)
					for (unsigned i = 0; d && i < 16; i++)
						a[i] += d * K[f / 512][i];
				else {
					a[7] += 2ll * d * (16384 - (int)f);
					a[8] += 2ll * d * (int)f;
				}
			}
		}
		if (gb_sounds > 400)
			take();
	}
	take();
	is(n_heard, (long)((uint64_t)(gb.clock - begin) * 125 / 16384), "samples", 0);
	for (unsigned i = 0; i < n_heard; i++) {
		int64_t v;

		sum += row[i];
		v = sum - mean;
		mean += (int64_t)floor(floor((double)v / 128) * 45 / 64);
		is(got[i], (long)floor((double)v * 3 / 8192), "sample", i);
	}
	heard = NULL;
}

/* what is left of a tone: the high-pass and the low-pass of the fine kernel (sound_table.py -show), here -96 dB from
 * 17 kHz on */
static double left_of(double hz)
{
	static const double db[] = { 0, .63, 2.42, 6.08, 12.5, 23.68, 96 };	/* 11 kHz and on */
	const double k = hz / 1000 - 11, hp = hz / sqrt(hz * hz + 28. * 28.);
	const int i = k < 0 ? 0 : (int)k;

	if (k < 0)
		return hp;
	return i >= 6 ? 0 : hp * pow(10, -(db[i] + (db[i + 1] - db[i]) * (k - i)) / 20);
}
/* Tones: how high and how loud */
static void tones(void)
{
	enum { N = 70000 };
	static int16_t w[N];
	static const unsigned ls[] = { 20, 45, 149, 298, 500, 1000, 1500 };

	part = "tones";
	for (unsigned c = 0; c < 3; c++)
		for (unsigned i = 0; i < 7; i++)
			for (unsigned duty = c < 2 ? 0 : 2; duty < (c < 2 ? 4 : 3); duty++) {
				static const double part_of[4] = { .125, .25, .5, .75 };
				const double hz = (c == 2 ? 65536. : 131072.) / ls[i], p = part_of[duty];
				double sum = 0, mean = 0, want = 0;
				unsigned ups = 0;
				int high = 0;

				fresh(0);
				heard = w, most_heard = N;
				if (c == 2) {
					for (unsigned k = 0; k < 16; k++)
						wr(0x30 + k, k < 8 ? 0xff : 0);
					wave_on(ls[i]);
				} else {
					wr(0x11 + 5 * c, duty << 6);
					pulse_on(c, 2048 - ls[i], 0xf0, 0);
				}
				idle(2100000);				/* 2 seconds */
				sound_to(gb.clock);
				take();
				for (unsigned k = n_heard - 32000; k < n_heard; k++)
					mean += w[k] / 32000.;
				for (unsigned k = n_heard - 32000; k < n_heard; k++) {
					sum += (w[k] - mean) * (w[k] - mean);
					if (!high && w[k] > 400)
						ups += high = 1;
					else if (w[k] < -400)
						high = 0;
				}
				near(ups, hz, 1.5, "Hz, L", ls[i]);
				/* 240 * 12 to each side of the middle, as a sum of its harmonics */
				for (unsigned h = 1; h * hz < 17000; h++) {
					const double a = 4 * 2880 * sin(M_PI * h * p) / (M_PI * h) *
						left_of(h * hz);

					want += a * a / 2;
				}
				near(sqrt(sum / 32000), sqrt(want), sqrt(want) / 100, "RMS, L", ls[i]);
			}
	/* 16 kHz and more: the mean, and behind the high-pass nothing.  The last one can be heard */
	for (unsigned c = 0; c < 3; c++)
		for (unsigned duty = 0; duty < 4; duty++)
			for (unsigned l = 1; l <= (c < 2 ? 9 : 5); l++) {
				static const int high[4] = { 1, 2, 4, 6 };
				const unsigned v = 15 - duty;
				int most = 0;

				fresh(0);
				heard = w, most_heard = N;
				if (c == 2) {
					wave_fill();		/* 0 15 1 14 ...: 240 in all, halves 112, quarters 48 */
					wave_on(l);
					wr(0x1c, duty << 5);
				} else {
					wr(0x11 + 5 * c, duty << 6);
					pulse_on(c, 2048 - l, v << 4, 0);
				}
				idle(4);
				if (l == (c < 2 ? 9 : 5)) {
					is(twice(c) & 1, 0, "a tone: twice what it gives, L", l);
				} else if (c < 2)
					is(twice(c), 2 * (int)v * high[duty] / 8, "the mean, L", l);
				else
					is(twice(c), duty ? (duty == 1 ? 240 : duty == 2 ? 112 : 48) / 16 : 0,
						"the mean, L", l);
				idle(300000);
				sound_to(gb.clock);
				take();
				for (unsigned k = n_heard - 3000; k < n_heard; k++)
					if (abs(w[k]) > most)
						most = abs(w[k]);
				is(most > 100, l == (c < 2 ? 9 : 5) && !(c == 2 && !duty), "is heard, L", l);
				if (l != (c < 2 ? 9 : 5))
					is(most < 2, 1, "silence, L", l);
				if (c == 2 && l < 5 && duty == 1) {	/* its mean goes with the wave memory */
					gb.cgb = 1;
					SND.voice[2].place = 30;
					sound_write(0xff30, 0x01, gb.clock);	/* f0 before: now 14 less */
					is(twice(2), 14, "the mean of another wave, L", l);
					is(given[2], 16, "the mean of another wave: level, L", l);
				}
			}
	/* NR50 and NR51 [14.2] */
	for (unsigned v = 0; v < 8; v++)
		for (unsigned side = 0; side < 4; side++) {
			fresh(0);
			wr(0x24, v << 4 | (7 - v));
			wr(0x25, (side & 1 ? 0x10 : 0) | (side & 2 ? 0x01 : 0));
			pulse_on(0, 1900, 0xf0, 0);
			is(level(0), 15 * (int)((side & 1 ? v + 1 : 0) + (side & 2 ? 8 - v : 0)), "level, NR50", v);
		}
	heard = NULL;
}

/* The noise of 7 bits is a tone that repeats after 127 shifts.  What is beside its harmonics, against all of it? */
static void noise_tones(void)
{
	/* NR43; so many samples are a whole number of its rounds; the most beside, in dB */
	static const struct { uint8_t nr43; uint16_t n, rounds; int8_t db; } t[] = {
		{ 0x08, 15875, 2048, -16 }, { 0x09, 15875, 1024, -20 }, { 0x1a, 15875, 256, -26 },
		{ 0x1c, 15875, 128, -30 } };
	static int16_t w[30000];

	part = "noise of 7 bits";
	for (unsigned i = 0; i < 4; i++) {
		const unsigned n = t[i].n;
		double sum = 0, all = 0, tone = 0;

		fresh(0);
		heard = w, most_heard = 30000;
		wr(0x21, 0xf0);
		wr(0x22, t[i].nr43);
		wr(0x23, 0x80);
		idle(900000);
		sound_to(gb.clock);
		take();
		heard = NULL;
		for (unsigned k = n_heard - n; k < n_heard; k++)
			sum += w[k];
		for (unsigned k = n_heard - n; k < n_heard; k++)
			all += (w[k] - sum / n) * (w[k] - sum / n) / n;
		for (unsigned h = 1; h * t[i].rounds < n / 2; h++) {
			double c = 0, s = 0;

			for (unsigned k = 0; k < n; k++) {
				const double a = 2 * M_PI * (double)((uint64_t)h * t[i].rounds * k % n) / n;

				c += cos(a) * w[n_heard - n + k];
				s += sin(a) * w[n_heard - n + k];
			}
			tone += 2 * (c * c + s * s) / n / n;
		}
		is(10 * log10((all - tone) / all) < t[i].db, 1, "wrong tones are soft enough, NR43", t[i].nr43);
	}
}

/* as loud as it can be: nothing may be cut, nothing may run over (-fsanitize=undefined) */
static void loud(void)
{
	static int16_t w[60000];
	int low = 0, top = 0;

	part = "loud";
	for (unsigned round = 0; round < 40; round++) {
		const unsigned hold = 30000 >> (round % 10);		/* from so low that the high-pass follows */

		fresh(round & 1);
		heard = w, most_heard = 60000;
		n_heard = 0;
		for (unsigned k = 0; k < 16; k++)
			wr(0x30 + k, 0xff);
		for (unsigned c = 0; c < 2; c++)
			wr(0x11 + 5 * c, 0xc0);
		pulse_on(0, 0, 0xf0, 0);
		pulse_on(1, 0, 0xf0, 0);
		wave_on(2000);
		wr(0x21, 0xf0);
		wr(0x22, 0x08);
		wr(0x23, 0x80);
		for (unsigned k = 0; k < 120000 / hold && k < 400; k++) {
			/* all four from one end to the other at once: as no game can */
			sound_to(gb.clock);
			for (unsigned c = 0; c < 4; c++) {
				SND.voice[c].volume = k & 1 ? 0 : 15;
				SND.voice[c].held = c == 2 ? (k & 1 ? 0 : 0xff) : 1;
				SND.voice[c].next = gb.clock + 4 * hold + 200;
			}
			SND.noise = 0x7fff;
			for (unsigned c = 0; c < 4; c++)
				look(c, gb.clock);
			idle(hold + dice(33));
		}
		sound_to(gb.clock);
		take();
		for (unsigned i = 0; i < n_heard; i++) {
			if (w[i] < low)
				low = w[i];
			if (w[i] > top)
				top = w[i];
		}
	}
	is(top < 32767 && top > 20000, 1, "top", top);
	is(low > -32768 && low < -20000, 1, "bottom", low);
	/* and everything at once with tones in phase, as a game can */
	fresh(0);
	n_heard = 0;
	for (unsigned k = 0; k < 16; k++)
		wr(0x30 + k, k < 8 ? 0xff : 0);
	pulse_on(0, 1024, 0xf0, 0);
	pulse_on(1, 1024, 0xf0, 0);
	wave_on(512);
	wr(0x21, 0xf0);
	wr(0x22, 0x6f);
	wr(0x23, 0x80);
	idle(1000000);
	sound_to(gb.clock);
	take();
	heard = NULL;
}

/* ---------------------------------------------------------------- when it is brought up does not matter */

/* What sound.h says of fields that are not in use: a fast version has to come to the same */
static void tidy(long k)
{
	const snd_t *s = &SND;

	for (unsigned c = 0; c < 4; c++) {
		const voice_t *v = &s->voice[c];

		if (!v->on)
			is((long)v->next | v->load | v->fresh | v->volume | v->pace | v->stopped, 0,
				"off, but not 0: channel", c);
		is(c == 2 ? v->volume | v->pace | v->stopped : c == 3 ? v->fresh | v->place | v->held : v->spare, 0,
			"not used, but not 0: channel", c);
		if (v->stopped)
			is(v->pace, 0, "stopped, but not 0: channel", c);
	}
	if (!s->voice[2].on)
		is(s->voice[2].place, 0, "off, but not 0: place", k);
	if (!s->voice[3].on)
		is(s->noise | s->count, 0, "off, but not 0: noise", k);
	if (!s->voice[0].on)
		is(s->sweep | s->sweep_pace | s->sweep_down | s->checking | s->deaf | s->shadow, 0,
			"off, but not 0: sweep", k);
	if (!s->checking)
		is(s->check, 0, "not 0: check", k);
	if (!s->deaf)
		is(s->ready, 0, "not 0: ready", k);
	is(s->deaf && gb_past(s->clock, s->ready), 0, "over, but not 0: deaf", k);
	is(s->fast, gb.fast, "fast", k);
	is(REG[5] | REG[15] | ((REG[4] | REG[9] | REG[14] | REG[19]) & 0x80) | (REG[NR52] & 0x7f), 0, "registers", k);
	if (!REG[NR52]) {
		is(s->step | s->beat | s->late | s->due, 0, "the chip is off, but not 0", k);
		for (unsigned c = 0; c < 4; c++) {
			is(s->voice[c].on | s->voice[c].place | s->voice[c].held, 0, "the chip is off: channel", c);
			if (gb.cgb)
				is(s->voice[c].length, 0, "the chip is off: length", c);
		}
	}
}

typedef struct { uint8_t kind, r, v; } act_t;		/* kind: 0 nothing, 1 write, 2 read, 3 DIV, 4 the other speed */

static uint8_t some_value(unsigned r)
{
	const unsigned v = dice(256), how = dice(4);

	if (r % 5 == 4 && r >= 0x10 && r < 0x24)	/* NRx4 (r counts from FF10, so 14, 19, 1E, 23) */
		return (uint8_t)(v | (how ? 0x80 : 0));
	if (r == 0x14 || r == 0x19 || r == 0x1e || r == 0x23)
		return (uint8_t)(v | (how ? 0x80 : 0) | (how == 1 ? 7 : 0));
	if (r == 0x1a)
		return how ? 0x80 : 0;
	if (r == 0x26)
		return dice(8) ? 0x80 : 0;
	if (r == 0x13 || r == 0x18 || r == 0x1d)
		return (uint8_t)(how == 1 ? 0xf0 | v : v);
	return (uint8_t)v;
}
/* one way through a list.  helper: extra looks at random moments.  Gives a sum of what the reads found */
static uint32_t way(const act_t *act, unsigned n, int cgb, uint32_t clock, int helper, int16_t *w, unsigned most)
{
	uint32_t reads = 2166136261u;

	machine(cgb, clock);
	heard = w, most_heard = most;
	for (unsigned k = 0; k < n; k++) {
		cycle();
		switch (act[k].kind) {
		case 1: sound_write((uint16_t)(0xff00 | act[k].r), act[k].v, gb.clock); break;
		case 2: reads = (reads ^ sound_read((uint16_t)(0xff00 | act[k].r), gb.clock)) * 16777619u; break;
		case 3: div_to(0); break;
		case 4: if (cgb) speed(); break;
		default: break;
		}
		if (!(k & 0x3f)) {
			long sum, want = 0;

			sound_to(gb.clock);
			tidy(k);
			sum = SND.level;
			for (unsigned i = 0; i < 16; i++)
				sum += SND.ahead[i];
			for (unsigned c = 0; c < 4; c++)
				want += level(c) * 32768;
			is(sum, want, "all steps together are the level", k);
		}
		if (helper && k + 1 < n && !(rand() % helper)) {
			switch (rand() % 4) {
			case 0: sound_to(gb.clock); break;
			case 1: sound_to(gb.clock + 1); break;	/* no M-cycle ends there, but it may not matter */
			case 2: sound_read((uint16_t)(0xff10 + rand() % 0x30), gb.clock); break;
			case 3:					/* a state is taken and comes back */
				sound_to(gb.clock);
				memset(given, rand() & 255, sizeof(given));
				is(sound_fits(&SND, gb.clock), 1, "a state does not fit, clock", gb.clock);
				sound_loaded();
				break;
			}
		}
		if (gb_sounds > 300)
			take();
	}
	sound_to(gb.clock);
	take();
	heard = NULL;
	return reads;
}
static void whenever(void)
{
	enum { N = 12000, W = N * 4 / 131 + 10 };
	static act_t act[N];
	static int16_t a[W], b[W];

	part = "whenever";
	for (unsigned round = 0; round < 150; round++) {
		const int cgb = round & 1;
		const unsigned each = 4u << (round / 2 % 6);		/* from every few M-cycles to rarely */
		uint32_t ra, rb;
		snd_t sa;
		unsigned na;

		seed = 99991u * (round + 1);
		srand(round);
		for (unsigned k = 0; k < N; k++) {
			const unsigned what = dice(each) ? 99 : dice(40);

			act[k] = (act_t){ 0, 0, 0 };
			if (what < 30) {
				act[k].kind = 1;
				act[k].r = (uint8_t)(0x10 + dice(dice(4) ? 0x16 : 0x30));
				if (act[k].r == 0x26 && dice(6))
					act[k].r = 0x14;
				act[k].v = some_value(act[k].r);
			} else if (what < 37) {
				act[k].kind = 2;
				act[k].r = (uint8_t)(cgb && dice(2) ? 0x76 + dice(2) :
					dice(2) ? 0x26 : 0x10 + dice(0x30));
			} else if (what < 39)
				act[k].kind = 3;
			else if (what == 39 && !dice(4))
				act[k].kind = 4;
		}
		ra = way(act, N, cgb, 0, 0, a, W);
		na = n_heard;
		sa = SND;
		rb = way(act, N, cgb, 0, 1 + (int)(round % 50), b, W);
		is(n_heard, na, "samples in round", round);
		is(memcmp(a, b, na * 2), 0, "the samples differ in round", round);
		is(memcmp(&sa, &SND, sizeof(sa)), 0, "the states differ in round", round);
		is((long)rb, (long)ra, "the reads differ in round", round);
		/* the clock runs over in between, and it makes no difference */
		rb = way(act, N, cgb, 0xffffc000u, 0, b, W);
		is(memcmp(a, b, na * 2), 0, "the samples differ when the clock runs over, in round", round);
		is((long)rb, (long)ra, "the reads differ when the clock runs over, in round", round);
	}
}

/* bytes that are no state */
static void states(void)
{
	snd_t s;

	part = "states";
	fresh(1);
	pulse_on(0, 0, 0xf0, 0);
	wave_on(2048);
	s = SND;
	is(sound_fits(&s, gb.clock), 1, "a good one", 0);
	is(sound_fits(&s, gb.clock + 4), 0, "another clock", 0);
	s.voice[2].place = 32;
	is(sound_fits(&s, gb.clock), 0, "place", 2);
	s = SND, s.voice[0].place = 8;
	is(sound_fits(&s, gb.clock), 0, "place", 0);
	s = SND, s.voice[0].next -= 10000;
	is(sound_fits(&s, gb.clock), 0, "next", 0);
	s = SND, s.voice[2].next += 10000;
	is(sound_fits(&s, gb.clock), 0, "next", 2);
	s = SND, s.step = 8;
	is(sound_fits(&s, gb.clock), 0, "step", 0);
	s = SND, s.voice[1].load = 4000;
	is(sound_fits(&s, gb.clock), 0, "load", 1);
}

/* not a check: how long the sound of a picture takes */
static void quick(void)
{
	static const struct { const char *name; unsigned l, nr43; } t[3] = {
		{ "usual tones", 300, 0x33 }, { "the fastest", 1, 0x00 }, { "the same, 7 bits", 9, 0x08 } };

	for (unsigned i = 0; i < 3; i++) {
		clock_t begin;

		fresh(1);
		pulse_on(0, 2048 - t[i].l, 0xf0, 0);
		pulse_on(1, 2048 - t[i].l, 0xf0, 0);
		wave_on(t[i].l);
		wr(0x21, 0xf0);
		wr(0x22, t[i].nr43);
		wr(0x23, 0x80);
		begin = clock();
		for (unsigned k = 0; k < 600 * 9; k++) {		/* 600 pictures, about */
			gb.clock += 8192;
			sound_step(gb.clock);
			gb_sounds = 0;
		}
		printf("a picture's sound, %s: %.3f ms\n", t[i].name,
			(double)(clock() - begin) * 1000 / CLOCKS_PER_SEC / 600 * 70224 / 73728);
	}
}

int main(void)
{
	/* it takes a second or two.  A chip that is wrong may never come to where a check waits for it */
	setrlimit(RLIMIT_CPU, &(struct rlimit){ 10, 10 });
	registers();
	lengths();
	late_events();
	envelopes();
	sweeps();
	pulses();
	waves();
	noises();
	kernels();
	made_again();
	tones();
	noise_tones();
	loud();
	whenever();
	states();
	quick();
	printf("sound: %u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
