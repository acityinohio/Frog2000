/* SPDX-License-Identifier: MIT
 *
 * sound.c: the sound chip, and how its sound becomes 32,000 samples a second.  The simple version: it goes from one
 * moment at which something happens to the next, channel by channel.
 *
 * The chip stands still until somebody reads or writes one of its registers, the sequencer has an event, or a run is
 * over; then it is brought up to that clock.  At one clock the order is: the event of the sequencer, the check of the
 * sweep, the timers of the channels, the access of the processor [1.3], an event that is late [4.9].
 *
 * From the chip to the samples.  Each channel has a level, a small whole number: 0 when its DAC is off, else 15 - 2 *
 * (what it gives, 0 to 15) [13.5], times the volume of each side that NR51 sends it to, both sides added up [14.3,
 * 15.9].  When a level changes by d, that is a step.  A clock t lies at (t % 16384) * 125 / 16384 samples; a step
 * there is spread over the changes of 16 samples (snd.ahead) with the numbers of a kernel, which add up to 32768.
 * There are two kernels:
 * - fine: sound_table.h, for channels 1 to 3, and for channel 4 while NR43 asks for 7 bits: that is a tone, too, and
 *   its high harmonics would come back as wrong ones;
 * - coarse: each sample is the exact mean over its time, for the noise of 15 bits, which has up to 16 steps in a
 *   sample.  A fast version can compute that mean without making the steps.  What comes back wrong there is noise in
 *   noise.
 * Both come about 7 samples late.  Steps only add up, so it does not matter which channel comes first.  A sample that
 * the clock has passed is the one before it and its change, less the mean of the last milliseconds (the high-pass),
 * times 12: sample().
 *
 * A tone of 16 kHz or more cannot be heard, and must not come back as a wrong one: a channel 1, 2 or 3 that runs so
 * fast has the level of its mean and makes no steps (twice()).  So there are never more than about 13 steps in a
 * sample.
 *
 * Numbers in brackets are of facts/sound.md.  No source of an emulator was read for it.
 */
#include <string.h>
#include "gb.h"
#include "sound_table.h"

int16_t gb_sound[SOUND_MOST];
unsigned gb_sounds;

#define SND gb.snd
#define REG gb.snd.reg
/* Channel c has the registers 5 * c to 5 * c + 4 */
enum { NR10, NR11, NR12, NR13, NR14, NR30 = 10, NR31, NR32, NR33, NR34, NR42 = 17, NR43, NR44, NR50, NR51, NR52 };
enum { WAVE = 32 };

/* What goes out of each channel since its last step.  It can be computed from the state: sound_loaded() */
static int given[4];

/* ---------------------------------------------------------------- what a channel gives */

static int dac(unsigned c) { return c == 2 ? REG[NR30] & 0x80 : REG[5 * c + 2] & 0xf8; }		/* [13.1] */
static unsigned pitch(unsigned c) { return 2048 - ((REG[5 * c + 4] & 7u) << 8 | REG[5 * c + 3]); }	/* L [8] */

static unsigned digital(unsigned c)		/* 0 to 15, as PCM12 and PCM34 show it [14.6] */
{
	const voice_t *v = &SND.voice[c];
	const unsigned loud = REG[NR32] >> 5 & 3;

	if (!v->on)				/* [13.4] */
		return 0;
	if (c == 3)
		return SND.noise & 1 ? v->volume : 0;
	if (c < 2)
		return v->held ? v->volume : 0;
	return loud ? (v->place & 1 ? v->held & 15u : v->held >> 4) >> (loud - 1) : 0;	/* [10.1, 10.5] */
}
/* ... and twice of it, or of its mean if that is a tone of 16 kHz or more, rounded down */
static unsigned twice(unsigned c)
{
	static const uint8_t highs[4] = { 1, 2, 4, 6 };		/* places of 8 [8.2] */
	const voice_t *v = &SND.voice[c];
	const unsigned loud = REG[NR32] >> 5 & 3;
	unsigned sum = 0;

	if (c < 2 && v->on && v->load <= 8)			/* 131072 / load Hz [8.1] */
		return v->volume * highs[REG[5 * c + 1] >> 6] >> 2;
	if (c == 2 && v->on && v->load <= 4) {			/* 65536 / load Hz [10.1] */
		for (unsigned k = 0; loud && k < 16; k++)
			sum += (REG[WAVE + k] >> 4 >> (loud - 1)) + ((REG[WAVE + k] & 15) >> (loud - 1));
		return sum >> 4;
	}
	return 2 * digital(c);
}
static int level(unsigned c)
{
	int sides = 0;

	if (!dac(c))
		return 0;
	if (REG[NR51] >> c & 1)
		sides += (REG[NR50] & 7) + 1;
	if (REG[NR51] >> (c + 4) & 1)
		sides += (REG[NR50] >> 4 & 7) + 1;
	return (15 - (int)twice(c)) * sides;
}

/* ---------------------------------------------------------------- the samples */

/* channel c may have changed at clock t, which lies in the sample that snd.ahead begins with */
static void look(unsigned c, uint32_t t)
{
	const unsigned f = (t & 16383) * 125 & 16383;		/* the place in that sample, 1/16384 */
	const int new = level(c), d = new - given[c];
	int32_t *a = SND.ahead;

	if (!d)
		return;
	given[c] = new;
	if (c == 3 && !(REG[NR43] & 8)) {
		a[7] += d * 2 * (int)(16384 - f);
		a[8] += d * 2 * (int)f;
	} else
		for (unsigned k = 0; k < 16; k++)
			a[k] += d * K[f >> 9][k];
}
/* the first clock behind t that lies in another sample */
static uint32_t next_sample(uint32_t t)
{
	const uint32_t in = t & 16383;

	return t - in + ((((in * 125 >> 14) + 1) << 14) + 124) / 125;
}
/* The clock has passed a sample.  The high-pass is the one of the DMG for both machines: with that of 15.1 for the CGB
 * a game would lose its bass [15.6, O8].  45 / 8192 a sample is 0.999958 a clock [15.1].  It goes on when no DAC is on,
 * where the real one cuts the output off [15.3]: so the last of a sound fades, and does not click.
 * The loudness is that of the core before this one, measured: 12 for a level of 1.  The sum of four channels is between
 * -960 and 960, so less the mean it is at most 1920, and that times 12 and what the kernel puts on top (a fifth) fits
 * into 16 bits */
static void sample(void)
{
	int32_t v;

	SND.level += SND.ahead[0];
	memmove(SND.ahead, SND.ahead + 1, 15 * sizeof(SND.ahead[0]));
	SND.ahead[15] = 0;
	v = SND.level - SND.mean;
	SND.mean += (v >> 7) * 45 >> 6;
	v = v * 3 >> 13;
	if (gb_sounds < SOUND_MOST)
		gb_sound[gb_sounds++] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
}

/* ---------------------------------------------------------------- the channels */

static void off(unsigned c)			/* sound.h says what stays */
{
	voice_t *v = &SND.voice[c];

	v->on = v->fresh = v->volume = v->pace = v->stopped = 0;
	v->load = 0;
	v->next = 0;
	if (c == 0) {
		SND.sweep = SND.sweep_pace = SND.sweep_down = SND.checking = SND.deaf = 0;
		SND.shadow = 0;
		SND.check = SND.ready = 0;
	} else if (c == 2)
		v->place = 0;
	else if (c == 3)
		SND.noise = SND.count = 0;
}

/* The first clock from t on that is a step: the beat of 4 clocks of all but channel 3 [1.5, 1.6] */
static uint32_t on_beat(uint32_t t) { return t + ((SND.beat - t) & 3); }
/* ... that is an odd step: the beat of 8 clocks of the divider of channel 4 [12.7] */
static uint32_t on_odd(uint32_t t) { return t + ((SND.beat + 4 - t) & 7); }

/* what the sweep makes of its F [9, 9.7] */
static unsigned sweep_sum(void)
{
	const unsigned d = SND.shadow >> (REG[NR10] & 7);

	if (!(REG[NR10] & 8))
		return SND.shadow + d;
	SND.sweep_down = 1;
	return SND.shadow - d;
}
static void sweep_check(uint32_t t)
{
	SND.checking = 0;
	SND.check = 0;
	if (sweep_sum() > 2047) {
		off(0);
		look(0, t);
	}
}
/* it is made at clock t, whatever NR10 is then [9.10] */
static void sweep_check_at(uint32_t t)
{
	if (REG[NR10] & 8)
		SND.sweep_down = 1;
	SND.checking = 1;
	SND.check = t;
}

/* channels 1 and 2 up to clock t [8.1-8.3] */
static void pulse(unsigned c, uint32_t t)
{
	static const uint8_t high[4] = { 0x80, 0x81, 0xe1, 0x7e };	/* bit n: place n */
	voice_t *v = &SND.voice[c];

	while (v->on) {
		const uint32_t now = v->next;

		if (c == 0 && SND.checking && gb_past(now, SND.check)) {	/* that comes before */
			if (!gb_past(t, SND.check))
				break;
			sweep_check(SND.check);
			continue;
		}
		if (!gb_past(t, now))
			break;
		v->place = (v->place + 1) & 7;
		v->held = high[REG[5 * c + 1] >> 6] >> v->place & 1;
		v->load = (uint16_t)pitch(c);
		v->next = now + 4 * v->load;
		v->fresh = 0;
		look(c, now);
	}
}
/* channel 3 [10.1] */
static void wave(uint32_t t)
{
	voice_t *v = &SND.voice[2];

	while (v->on && gb_past(t, v->next)) {
		const uint32_t now = v->next;

		v->place = (v->place + 1) & 31;
		v->held = REG[WAVE + v->place / 2];
		v->load = (uint16_t)pitch(2);
		v->next = now + 2 * v->load;
		v->fresh = 0;
		look(2, now);
	}
}
/* channel 4 [12.1, 12.5] */
static void shift(void)
{
	const unsigned x = SND.noise, n = ~(x ^ x >> 1) & 1;

	SND.noise = (uint16_t)(x >> 1 | n << 14);
	if (REG[NR43] & 8)
		SND.noise = (uint16_t)((SND.noise & ~0x40) | n << 6);
}
static void noise(uint32_t t)
{
	voice_t *v = &SND.voice[3];

	while (v->on && gb_past(t, v->next)) {
		const uint32_t now = v->next;
		const unsigned half = 1u << (REG[NR43] >> 4);		/* [12.6]: count has no bits 14 and 15 */

		v->load = REG[NR43] & 7;
		v->next = now + (v->load ? 8 * v->load : 4);
		SND.count = (SND.count + 1) & 0x3fff;
		if ((SND.count & (2 * half - 1)) == half) {
			shift();
			look(3, now);
		}
	}
}
static void timers(uint32_t t)
{
	pulse(0, t);
	pulse(1, t);
	wave(t);
	noise(t);
}

/* ---------------------------------------------------------------- time */

static void event(uint32_t now);

/* an event that is late: it comes behind everything else of its clock [4.9] */
static void late_event(void)
{
	if (SND.due) {
		SND.due = 0;
		event(SND.clock);
	}
}
/* everything before clock t, but nothing that falls on it */
static void before(uint32_t t)
{
	uint32_t end;

	if (gb.fast != SND.fast) {		/* [4.9]: each switch to double speed turns it over */
		SND.fast = gb.fast;
		if (gb.fast && REG[NR52])
			SND.late ^= 1;
	}
	if (t == SND.clock)
		return;
	late_event();
	while (gb_past(t, end = next_sample(SND.clock))) {
		timers(end - 1);
		sample();
		SND.clock = end;
	}
	timers(t - 1);
	SND.clock = t;
}
void sound_to(uint32_t t)
{
	before(t);
	timers(t);
	if (SND.deaf && gb_past(t, SND.ready)) {
		SND.deaf = 0;
		SND.ready = 0;
	}
}

static void length_event(unsigned c)		/* [5.2, 5.3] */
{
	if (REG[5 * c + 4] & 0x40 && SND.voice[c].length && !--SND.voice[c].length)
		off(c);
}
static void sweep_event(uint32_t now)		/* [9.3, 9.4, 9.9] */
{
	const unsigned period = REG[NR10] >> 4 & 7, by = REG[NR10] & 7;
	unsigned f;

	if (!SND.voice[0].on || (SND.deaf && !gb_past(now, SND.ready)) || --SND.sweep_pace)
		return;
	SND.sweep_pace = period ? (uint8_t)period : 8;
	if (!SND.sweep || !period)
		return;
	f = sweep_sum();
	if (f > 2047)
		sweep_check_at(now + 4);	/* which finds the same */
	else if (by) {
		SND.shadow = (uint16_t)f;
		REG[NR13] = (uint8_t)f;
		REG[NR14] = (uint8_t)((REG[NR14] & 0xf8) | f >> 8);
		sweep_check_at(now + 4 * (1 + by));
	}
}
static void volume_event(unsigned c, int seven)	/* [6.2-6.8] */
{
	const unsigned r = REG[5 * c + 2];
	voice_t *v = &SND.voice[c];

	if (!v->on || v->stopped)
		return;
	if (seven && v->pace)
		v->pace--;
	if (v->pace || !(r & 7))
		return;
	if (v->volume == (r & 8 ? 15 : 0)) {
		v->stopped = 1;
		return;
	}
	v->volume = (uint8_t)(v->volume + (r & 8 ? 1 : -1));
	v->pace = r & 7;
}
static void event(uint32_t now)			/* [4.3] */
{
	for (unsigned c = 0; c < 4; c++)
		if (!(SND.step & 1))
			length_event(c);
		else if (c != 2)
			volume_event(c, SND.step == 7);
	if ((SND.step & 3) == 2)
		sweep_event(now);
	SND.step = (SND.step + 1) & 7;
	for (unsigned c = 0; c < 4; c++)
		look(c, now);
}
void sound_step(uint32_t now)
{
	before(now);
	if (REG[NR52]) {
		late_event();
		if (gb.fast && SND.late)
			SND.due = 1;
		else
			event(now);
	}
	sound_to(now);
}

/* ---------------------------------------------------------------- writes */

/* A new F.  It counts from the next load of the timer on, or at once in the unit (4 clocks, channel 3: 2) in which the
 * timer was loaded [8.8, 10.6] */
static void new_pitch(unsigned c, uint32_t now)
{
	voice_t *v = &SND.voice[c];
	const unsigned unit = c == 2 ? 2 : 4, load = pitch(c);
	const uint32_t loaded = v->next - unit * v->load;

	if (!v->on || v->fresh || now - loaded >= unit)
		return;
	v->load = (uint16_t)load;
	v->next = loaded + unit * load;
}
/* The same for the divider of channel 4, and another bit of its counter [12.11] */
static void new_noise(uint8_t r, uint32_t now)
{
	voice_t *v = &SND.voice[3];
	const unsigned old = SND.count >> (REG[NR43] >> 4) & 1, load = r & 7;

	REG[NR43] = r;
	if (!v->on)
		return;
	if (load) {
		/* the step at which the divider was loaded, or will be */
		const uint32_t loaded = v->load ? v->next - 8u * v->load : on_odd(now);

		if (!v->load || !gb_past(now, loaded + 4)) {
			v->load = (uint8_t)load;
			v->next = loaded + 8 * load;
		}
	} else if (v->load) {
		v->load = 0;
		v->next = on_beat(now + 1);
	}
	if (!old && SND.count >> (r >> 4) & 1)		/* [O6] */
		shift();
}

/* NRx2 while the channel plays moves the volume [7.2, 7.3] */
static uint8_t new_volume(const voice_t *v, unsigned old, unsigned new)
{
	const int was_up = old & 8, up = new & 8, was = old & 7, period = new & 7;
	int n = v->volume;

	if (!gb.cgb) {
		if (!was && !v->stopped)
			n++;
		else if (!was_up)
			n += 2;
		if (was_up != up)
			n = 16 - n;
	} else if (up)
		n = was_up ? n + !was : (was ? 14 : 15) - n;
	else if (was_up)
		n = (was || !period ? 16 : 15) - n;
	else
		n -= !was && period;
	return n & 15;
}

/* DMG: a trigger 2 clocks before a fetch spoils the first bytes of the wave memory [11.5] */
static void spoil(void)
{
	const unsigned b = ((SND.voice[2].place + 1) & 31) / 2;

	if (b < 4)
		REG[WAVE] = REG[WAVE + b];
	else
		memmove(REG + WAVE, REG + WAVE + (b & 12), 4);
}

static void trigger(unsigned c, uint32_t now)
{
	voice_t *v = &SND.voice[c];
	const unsigned was = v->on, r = REG[5 * c + 2];
	uint32_t w = on_beat(now);

	v->on = 1;
	if (c != 2) {					/* [6.1, 6.4] */
		v->volume = (uint8_t)(r >> 4);
		v->pace = (uint8_t)(r & 7 ? (r & 7) + (SND.step == 7) : 0);
		v->stopped = 0;
	}
	if (c < 2) {					/* [8.4, 8.5] */
		v->load = (uint16_t)pitch(c);
		v->next = w + 4 * (v->load + 2 - was);
		v->fresh = 1;
	} else if (c == 2) {				/* [10.2] */
		if (was && !gb.cgb && v->next - now == 2)
			spoil();
		v->load = (uint16_t)pitch(c);
		v->next = now + 2 * (v->load + 3);
		v->fresh = 1;
		v->place = 0;
	} else {					/* [12.8, 12.9, 12.13] */
		SND.noise = SND.count = 0;
		w += 4 * was;
		v->load = REG[NR43] & 7;
		v->next = v->load ? on_odd(w + 4) + 8 * v->load : w + 12;
		if (v->load && v->next == w + 12)	/* this one is lost */
			v->next += 8 * v->load;
	}
	if (c == 0) {					/* [9.1, 9.2, 9.9, 9.11] */
		const unsigned period = REG[NR10] >> 4 & 7, by = REG[NR10] & 7;

		SND.shadow = (uint16_t)(2048 - v->load);
		SND.sweep = period || by;
		SND.sweep_pace = period ? (uint8_t)period : 8;
		SND.sweep_down = SND.checking = 0;
		SND.check = 0;
		if (by)
			sweep_check_at(w + 4 * (2 + by));
		SND.deaf = 1;
		SND.ready = w + 12;
	}
}

static void new_length(unsigned c, uint8_t v)	/* [5.1] */
{
	SND.voice[c].length = (uint16_t)(c == 2 ? 256 - v : 64 - (v & 63));
}
static void new_control(unsigned c, uint8_t v, uint32_t now)	/* NRx4 */
{
	const unsigned most = c == 2 ? 256 : 64;
	const int new = v & ~REG[5 * c + 4] & 0x40;	/* length was off and is on now */
	const int extra = SND.step & 1;			/* the next event does not clock it [4.5] */
	uint16_t *n = &SND.voice[c].length;

	REG[5 * c + 4] = v & 0x7f;
	if (new && extra && *n && !--*n && !(v & 0x80))	/* [5.5] */
		off(c);
	if (!(v & 0x80)) {
		if (c < 3)
			new_pitch(c, now);
		return;
	}
	if (!*n)					/* [5.4, 5.7] */
		*n = (uint16_t)(most - (extra && v & 0x40));
	if (dac(c))					/* [13.2] */
		trigger(c, now);
}
static void new_sweep(uint8_t v)			/* NR10 [9.7, 9.10] */
{
	REG[NR10] = v;
	if (!(v & 8) && SND.sweep_down)
		off(0);
	if (!(v & 7)) {
		SND.checking = 0;
		SND.check = 0;
	}
}
static void write(unsigned n, uint8_t v, uint32_t now)
{
	const unsigned c = n / 5, old = REG[n];

	if (n >= NR50) {
		REG[n] = v;
		return;
	}
	switch (n % 5) {
	case 0:
		if (n == NR10)
			new_sweep(v);
		else if (n == NR30)
			REG[n] = v;
		break;
	case 1:
		REG[n] = v;
		new_length(c, v);
		break;
	case 2:
		REG[n] = v;
		if (c != 2 && SND.voice[c].on)
			SND.voice[c].volume = new_volume(&SND.voice[c], old, v);
		break;
	case 3:
		if (c == 3) {
			new_noise(v, now);
			break;
		}
		REG[n] = v;
		new_pitch(c, now);
		break;
	case 4:
		new_control(c, v, now);
		break;
	}
	if (!dac(c))					/* [7.1, 10.7, 13.2] */
		off(c);
}

static void switch_on(uint32_t now)			/* [3.5, 4.4] */
{
	REG[NR52] = 0x80;
	SND.step = gb.div & (gb.fast ? 0x2000 : 0x1000) ? 7 : 0;
	SND.beat = now & 7;
}
static void switch_off(uint32_t now)			/* [3.1, 3.3] */
{
	memset(REG, 0, WAVE);
	for (unsigned c = 0; c < 4; c++) {
		const uint16_t length = SND.voice[c].length;

		off(c);
		look(c, now);
		memset(&SND.voice[c], 0, sizeof(voice_t));
		SND.voice[c].length = gb.cgb ? 0 : length;
	}
	SND.step = SND.beat = SND.late = SND.due = 0;
}

/* ---------------------------------------------------------------- the registers */

/* where an access to the wave memory goes, and whether it does [11.1-11.3] */
static uint8_t *wave_byte(unsigned n, uint32_t now)
{
	const voice_t *v = &SND.voice[2];

	if (!v->on)
		return &REG[n];
	if (!gb.cgb && (v->fresh || v->next - 2u * v->load != now))
		return NULL;
	return &REG[WAVE + v->place / 2];
}

uint8_t sound_read(uint16_t a, uint32_t now)
{
	static const uint8_t ones[WAVE] = {		/* [2.1] */
		0x80, 0x3f, 0x00, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf, 0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff,
		0xff, 0x00, 0x00, 0xbf, 0x00, 0x00, 0x70, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
	};
	const unsigned n = a - 0xff10;

	sound_to(now);
	if (a >= 0xff76)				/* [14.6] */
		return (uint8_t)(a == 0xff76 ? digital(0) | digital(1) << 4 : digital(2) | digital(3) << 4);
	if (n >= WAVE) {
		const uint8_t *p = wave_byte(n, now);

		return p ? *p : 0xff;
	}
	if (n == NR52)
		return (uint8_t)(0x70 | REG[NR52] | SND.voice[0].on | SND.voice[1].on << 1 | SND.voice[2].on << 2 |
			SND.voice[3].on << 3);
	return REG[n] | ones[n];
}

void sound_write(uint16_t a, uint8_t v, uint32_t now)
{
	const unsigned n = a - 0xff10;

	sound_to(now);
	if (n >= WAVE) {
		uint8_t *p = wave_byte(n, now);

		if (p)
			*p = v;
		look(2, now);				/* its mean */
	} else if (n == NR52) {
		if (!(v & 0x80) && REG[NR52])
			switch_off(now);
		else if (v & 0x80 && !REG[NR52])	/* [3.6] */
			switch_on(now);
	} else if (n < NR52) {
		if (REG[NR52]) {
			write(n, v, now);
			for (unsigned c = 0; c < 4; c++)
				look(c, now);
		} else if (!gb.cgb && n < NR50 && n % 5 == 1)	/* [3.2] */
			new_length(n / 5, v);
	}
}

/* ---------------------------------------------------------------- power on */

void sound_loaded(void)
{
	for (unsigned c = 0; c < 4; c++)
		given[c] = level(c);
}

/* As the boot program leaves it: channel 1 is still on from the second note of the start sound, with volume 0 [16] */
void sound_power(void)
{
	static const uint8_t left[WAVE] = {
		0x00, 0x80, 0xf3, 0xc1, 0x07, [NR50] = 0x77, [NR51] = 0xf3, [NR52] = 0x80,
	};
	static const uint8_t found[16] = {		/* what one DMG had in its wave memory [11.7] */
		0x84, 0x40, 0x43, 0xaa, 0x2d, 0x78, 0x92, 0x3c, 0x60, 0x59, 0x59, 0xb0, 0x34, 0xb8, 0x2e, 0xda,
	};

	memset(&SND, 0, sizeof(SND));
	SND.clock = gb.clock;
	memcpy(REG, left, WAVE);
	for (unsigned k = 0; k < 16; k++)
		REG[WAVE + k] = gb.cgb ? (k & 1 ? 0xff : 0x00) : found[k];
	for (unsigned c = 0; c < 4; c++)
		SND.voice[c].length = c == 2 ? 256 : 64;
	SND.voice[0].on = SND.voice[0].stopped = 1;
	SND.voice[0].load = (uint16_t)pitch(0);
	SND.voice[0].next = SND.clock + 4 * pitch(0);
	SND.sweep_pace = 8;
	SND.shadow = (uint16_t)(2048 - pitch(0));
	SND.step = gb.cgb ? 0 : 1;			/* [16.3, 16.4] */
	sound_loaded();
	for (unsigned c = 0; c < 4; c++)
		SND.level += given[c] * 32768;
	SND.mean = SND.level;				/* it has been so for a while: silence */
	gb_sounds = 0;
}
