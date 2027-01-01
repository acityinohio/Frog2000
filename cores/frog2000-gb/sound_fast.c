/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the sound chip, fast.  It takes the place of sound.c: same functions, same samples, same bytes in
 * gb.snd behind sound_to(); test/sound_fast.c compares them.  sound.c says how the chip works; here is how work is
 * saved.
 *
 * - While the picture runs nothing is done.  Writes and the events of the sequencer go into a list with their clock;
 *   most reads look for what was written last.  sound_to(), at the end of the run, goes through the list: sound_go().
 * - There each channel has a clock of its own.  It is brought up to date when something happens to it, and, if it can
 *   be heard, before samples are made: sound_channel().  It is computed where its level changes, and only that is
 *   visited: a square wave goes from turn to turn (two in 8 places), the noise counts its bits in the time of a sample
 *   instead of looking at each, and a channel that nobody hears goes to the end at once.
 * - The changes are added up in acc[]: two or 16 numbers for each, as in snd.ahead.  From event to event of the
 *   sequencer, every 62.5 samples, they are made into samples, all channels together, and acc[] is used again.  So
 *   little memory is touched, again and again.
 * - What is asked often is kept: what each channel gives now (given), how far its level moves (amp), the mean of a wave
 *   that is a tone too high to be heard (means).
 *
 * The processor of the console has all that is hot in assembly, sound_mips.S; other computers have the same functions
 * in C below, behind #ifdef SOUND_IN_C.  What is rare is in C for both, and where it does not hurt it is sound.c
 * itself, which is in here: what a write to a register changes, the sweep, the chip switched off or on, and states that
 * no game can have come to (usual()).
 *
 * No source of an emulator was read for it.
 */
#include <stddef.h>
#include "gb.h"

/* the simple version, under other names */
#define sound_power simple_sound_power
#define sound_read simple_sound_read
#define sound_write simple_sound_write
#define sound_step simple_sound_step
#define sound_to simple_sound_to
#define sound_loaded simple_sound_loaded
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "sound.c"
#pragma GCC diagnostic pop
#undef sound_power
#undef sound_read
#undef sound_write
#undef sound_step
#undef sound_to
#undef sound_loaded

#ifndef __mips__
#define SOUND_IN_C
#endif

#define RARE __attribute__((cold, noinline))
#define SMALL __attribute__((optimize("Os"), noinline))	/* not so rare: its way into the cache counts */
#define HIDDEN __attribute__((visibility("hidden")))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

enum { ROOM = 84,			/* of acc[]: 64 samples, the 15 behind them, and some */
       MOST = 512,			/* writes and events that wait */
       SEARCHED = 64,			/* so many of them a read may look through */
       TONE = 48,			/* noise of 7 bits with at most so many clocks for a step is for sound_tone() */
       EVENT = 49,			/* in the list: an event of the sequencer; and a register is its number and 1 */
       CHIP_OFF = 2, ODD = 3 };		/* in fast: what has to be done at once */

/* what sound_mips.S works with, too; it knows the places */
struct sound_work {
	uint32_t bias;		/* clock * 125 + bias is its place: 1/16384 samples behind the begin of acc[0] */
	int32_t sum;		/* of all channels, less the mean: where the samples have come to */
	uint32_t loud;		/* 0: acc[] is all 0; 1: nothing was added to it since the last samples; else more */
	int32_t off;		/* snd.level and what is still in acc[], less all that was given: 0 in a game */
	int32_t acc[ROOM];	/* the changes of the sum */
	struct {		/* of each channel: its level is low - amp * n */
		uint16_t amp;	/* n is 1 while the wave is high, else 0; channel 3: 0 to 15.  amp 0: nobody hears it */
		uint16_t low;
	} amp[4];
	struct {
		int16_t level;	/* now */
		uint16_t sides;	/* both volumes, as far as the channel goes there: 0 to 16 */
	} given[4];
	uint32_t room;		/* SOUND_MOST; 0: samples may have to be cut to 16 bits; not in a game */
	snd_t *snd;		/* &gb.snd */
	int16_t *out;		/* gb_sound */
	unsigned *outs;		/* &gb_sounds */
	/* what waits */
	const uint8_t *fastp;	/* &gb.fast */
	uint32_t base;		/* clocks in the list are less this one */
	uint32_t *top;		/* the last entry: the list grows down */
	uint32_t fast;		/* what gb.fast is, as long as writes and events may wait; else CHIP_OFF or ODD */
	uint32_t list[MOST];	/* 18 bits of the clock, 6 of the register, 8 of what is written */
	int16_t kernel[32][16];	/* K, at an address that fits the cache */
	uint8_t ones[64];	/* how many bits of a number are 1 */
	uint8_t means[4];	/* twice the mean of the wave in the volumes 1 to 3; 255: not known */
	uint8_t always[24];	/* of each register and 1: the bits that read as 1 */
	/* for sound_tone(): K, two numbers in each, the second one times 65536; then the same, one place later */
	int32_t pairs[64][8] __attribute__((aligned(16)));
	uint32_t levels[128];	/* ... and 32 bits of the noise of 7 bits, from each 7 on */
};
HIDDEN struct sound_work sound_w __attribute__((aligned(16)));
#define w sound_w

/* In sound_mips.S, or below in C.  t: a clock; x: the place of one */
/* channel c up to clock t, and what falls on it */
HIDDEN void sound_channel(struct sound_work *s, unsigned c, uint32_t t);
/* something of channel c has changed at x: how high is it now? */
HIDDEN void sound_level(struct sound_work *s, unsigned c, uint32_t x);
/* all that waits; end: and then everything up to clock t */
HIDDEN void sound_go(struct sound_work *s, uint32_t t, int end);
/* a step of height d at x, with the fine kernel */
HIDDEN void sound_add(struct sound_work *s, uint32_t x, int d);
/* only in sound_mips.S, see there */
HIDDEN uint32_t sound_tone(struct sound_work *s, uint32_t a, uint32_t x, uint32_t per, uint32_t n);

/* here, for these */
HIDDEN void sound_first(struct sound_work *s, unsigned c, uint32_t t);
HIDDEN void sound_noise7(struct sound_work *s, unsigned c, uint32_t t);
HIDDEN void sound_mean(struct sound_work *s, unsigned c, uint32_t x);
HIDDEN void sound_level_rare(struct sound_work *s, unsigned c, uint32_t x);
HIDDEN void sound_slow(struct sound_work *s, uint32_t n);
HIDDEN void sound_put(struct sound_work *s, unsigned n, uint8_t v, uint32_t t);
HIDDEN void sound_put_more(struct sound_work *s, unsigned n, uint8_t v, uint32_t t);
HIDDEN void sound_ends(struct sound_work *s, unsigned c, uint32_t t, uint32_t done);
HIDDEN void sound_sweeps(struct sound_work *s, uint32_t t, uint32_t done);
HIDDEN void sound_to_slow(uint32_t t);
HIDDEN void sound_step_slow(uint32_t now);
HIDDEN void sound_write_slow(uint16_t a, uint8_t v, uint32_t now);
HIDDEN uint8_t sound_read_slow(uint16_t a, uint32_t now);

/* ---------------------------------------------------------------- steps */

/* where clock t lies, 1/16384 samples behind the begin of acc[0] */
static inline uint32_t place(uint32_t t) { return t * 125 + w.bias; }

/* a step of the noise of 15 bits: each sample is the mean over its time */
static void add_coarse(uint32_t x, int d)
{
	int32_t *a = w.acc + 7 + (x >> 14);
	const int b = d * 2 * (int)(x & 16383);

	w.loud = 2;
	a[0] += d * 32768 - b;
	a[1] += b;
}
static unsigned amplitude(unsigned c)
{
	const voice_t *v = &SND.voice[c];

	if (!v->on)
		return 0;
	return 2u * w.given[c].sides * (c == 2 ? (REG[NR32] & 0x60) != 0 : v->volume);
}
/* something of channel c has changed at place x: how high is it now? */
static void any_level(unsigned c, uint32_t x)
{
	const int now = level(c), d = now - w.given[c].level;

	w.amp[c].amp = (uint16_t)amplitude(c);
	w.amp[c].low = (uint16_t)(15 * w.given[c].sides);
	if (!d)
		return;
	w.given[c].level = (int16_t)now;
	if (c == 3 && !(REG[NR43] & 8))
		add_coarse(x, d);
	else
		sound_add(&w, x, d);
}
static void new_sides(void)
{
	const unsigned l = (REG[NR50] & 7) + 1, r = (REG[NR50] >> 4 & 7) + 1;

	for (unsigned c = 0; c < 4; c++)
		w.given[c].sides = (uint16_t)((REG[NR51] >> c & 1 ? l : 0) + (REG[NR51] >> (c + 4) & 1 ? r : 0));
}

/* ---------------------------------------------------------------- the noise */

/* In all of this the bits of the register are turned over: then a[k + 15] = a[k] ^ a[k + 1].  n steps, one by one: the
 * first one at place x, per from one to the next.  wide: 15 bits, else 7 */
static void noise_steps(uint32_t *noise, uint32_t x, uint32_t per, uint32_t n, int amp, int wide)
{
	uint32_t a = *noise;

	while (n--) {
		const uint32_t b = (a ^ a >> 1) & 1;

		if (b && amp) {
			if (wide)
				add_coarse(x, a & 1 ? -amp : amp);
			else
				sound_add(&w, x, a & 1 ? -amp : amp);
		}
		a = a >> 1 | b << 14;
		if (!wide)
			a = (a & ~0x40u) | b << 6;
		x += per;
	}
	*noise = a;
}
#ifndef SOUND_IN_C
static uint32_t turned(uint32_t a)		/* 7 bits */
{
	uint32_t b = 0;

	for (unsigned k = 0; k < 7; k++)
		b = b << 1 | (a >> k & 1);
	return b;
}
/* the same for 7 bits, where a sample has some of them and everybody hears it */
static void tone_steps(uint32_t *noise, uint32_t x, uint32_t per, uint32_t n, int amp)
{
	const uint32_t edge = (x + 16383) & ~16383u, end = (x + (n - 8) * per) & ~16383u;
	uint32_t k;

	if (n > 16 && (int32_t)(end - edge) > 0) {
		k = (edge - x + per - 1) / per;		/* up to the first whole sample */
		noise_steps(noise, x, per, k, amp, 0);
		n -= k;
		x += k * per;
		*noise = turned(sound_tone(&w, turned(*noise), x, per, (end - edge) >> 14));
		k = (end - x + per - 1) / per;		/* 8 or more are left: they make the upper bits, too */
		n -= k;
		x += k * per;
	}
	noise_steps(noise, x, per, n, amp, 0);
}
#else
static inline uint32_t noise_bits(uint32_t a)		/* 32 bits of it from 15 */
{
	const uint32_t y = a ^ a >> 1;

	return a ^ y << 15 ^ y << 29 ^ y << 30;
}
/* The same equation holds with both distances doubled, as often as one likes: so 15, 60 or 240 at once */
static uint32_t noise_jump(uint32_t a, uint32_t n)
{
	for (;;) {
		const uint32_t b = noise_bits(a);

		if (n >= 240)
			a = (b ^ b >> 16) & 0x7fff, n -= 240;
		else if (n >= 60)
			a = (b ^ b >> 4) & 0x7fff, n -= 60;
		else if (n > 17)
			a = (b ^ b >> 1) & 0x7fff, n -= 15;
		else
			return b >> n & 0x7fff;
	}
}
/* Several steps in a sample: the change of a sample is the change of the area under the bits, which are counted */
static void noise_areas(uint32_t *noise, uint32_t x, uint32_t per, uint32_t n, int amp)
{
	const uint32_t edge = (x + 16383) & ~16383u, end = (x + (n - 1) * per + 1) & ~16383u;
	const uint32_t q = 16384 / per, rest = 16384 - q * per;
	int32_t *to = w.acc + 7 + (edge >> 14);
	uint32_t head, in, was, part, samples, k;

	if ((int32_t)(end - edge) <= 0) {
		noise_steps(noise, x, per, n, amp, 1);
		return;
	}
	/* single steps up to the first whole sample */
	head = (edge - x + per - 1) / per;
	noise_steps(noise, x, per, head, amp, 1);
	n -= head;
	x += head * per;
	/* so much of the bit that goes out now is over, 1 to per */
	in = per - (x - edge);
	was = (*noise & 1) << 14;
	part = *noise & 1 ? in : 0;
	for (samples = (end - edge) >> 14; samples; samples--) {
		const uint32_t b = noise_bits(*noise);
		uint32_t area;

		k = q;
		in += rest;
		if (in > per)
			in -= per, k++;
		*noise = b >> k & 0x7fff;
		area = (uint32_t)__builtin_popcount(b << (32 - k)) * per - part;
		part = *noise & 1 ? in : 0;
		area += part;
		*to++ += 2 * amp * (int)(area - was);
		was = area;
		n -= k;
	}
	*to += 2 * amp * (int)(((*noise & 1) << 14) - was);
	w.loud = 2;
	noise_steps(noise, end + per - in, per, n, amp, 1);
}
#endif
/* channel 4 up to clock t and with it.  With the assembly only the noise of 7 bits comes here */
static void noise_to(uint32_t t)
{
	voice_t *v = &SND.voice[3];
	const uint32_t first = v->next, behind = t - first;

	if (!v->on || (int32_t)behind < 0)
		return;
	const unsigned r = REG[NR43], s = r >> 4, d = r & 7 ? 8 * (r & 7) : 4, half = 1u << s;
	const uint32_t n = behind / d + 1, skip = (half - SND.count - 1) & (2 * half - 1);

	v->load = r & 7;
	v->next = first + n * d;
	SND.count = (SND.count + n) & 0x3fff;
	if (n > skip && s < 14) {
		const uint32_t shifts = ((n - skip - 1) >> (s + 1)) + 1, per = (d << (s + 1)) * 125;
		const uint32_t x = place(first) + skip * d * 125;
		const int amp = w.amp[3].amp;
		uint32_t a = SND.noise ^ 0x7fffu;

#ifndef SOUND_IN_C
		if (amp && per <= TONE * 125)
			tone_steps(&a, x, per, shifts, amp);
		else
#endif
		if (r & 8)	/* 127 steps, and its lower half is where it was; the upper one is made of the last 8 */
			noise_steps(&a, x, per, amp || shifts <= 8 + 127 ? shifts : 8 + (shifts - 8) % 127, amp, 0);
#ifdef SOUND_IN_C
		else if (!amp)
			a = noise_jump(a, shifts);
		else if (per <= 48 * 125)
			noise_areas(&a, x, per, shifts, amp);
		else
			noise_steps(&a, x, per, shifts, amp, 1);
#endif
		SND.noise = (uint16_t)(a ^ 0x7fff);
		if (amp)
			w.given[3].level = (int16_t)level(3);
	}
}

/* ---------------------------------------------------------------- what is rare in the channels */

/* channel 1, and its sweep waits for the clock check */
RARE void sound_first(struct sound_work *s, unsigned c, uint32_t t)
{
	if (c == 0 && gb_past(t, SND.check)) {
		const uint32_t check = SND.check;

		SND.checking = 0;
		SND.check = 0;
		sound_channel(s, 0, check - 1);
		if (sweep_sum() > 2047) {
			off(0);
			sound_level(s, 0, place(check));
		}
		sound_channel(s, 0, t);
	} else if (SND.checking) {		/* not yet, or another channel: as if nothing was */
		SND.checking = 0;
		sound_channel(s, c, t);
		SND.checking = 1;
	}
}
/* channel c runs so fast now that it has the level of its mean */
RARE void sound_mean(struct sound_work *s, unsigned c, uint32_t x)
{
	(void)s;
	any_level(c, x);
}
#ifndef SOUND_IN_C
/* ... or may do so */
RARE void sound_level_rare(struct sound_work *s, unsigned c, uint32_t x)
{
	any_level(c, x);
	if (c == 2)
		s->means[(REG[NR32] >> 5 & 3) - 1] = (uint8_t)twice(2);
}
/* the noise of 7 bits */
RARE void sound_noise7(struct sound_work *s, unsigned c, uint32_t t)
{
	(void)s;
	(void)c;
	noise_to(t);
}
#endif

/* ---------------------------------------------------------------- what the sequencer does now and then */

/* the length of channel c is over at clock t; done: up to there it goes on before that */
SMALL void sound_ends(struct sound_work *s, unsigned c, uint32_t t, uint32_t done)
{
	sound_channel(s, c, done);
	off(c);
	sound_level(s, c, place(t));
}
/* an event for the sweep, which is not only to be counted */
SMALL void sound_sweeps(struct sound_work *s, uint32_t t, uint32_t done)
{
	sound_channel(s, 0, done);
	sweep_event(t);
}

/* ---------------------------------------------------------------- a write */

/* to a register of a channel, which is up to date; its level may be another then */
HIDDEN void sound_put(struct sound_work *s, unsigned n, uint8_t v, uint32_t t)
{
	write(n, v, t);
	if (n == NR34)
		memset(s->means, 255, sizeof(s->means));	/* a trigger can spoil the wave [11.5] */
}
/* to the wave memory, or to what all channels have together */
SMALL void sound_put_more(struct sound_work *s, unsigned n, uint8_t v, uint32_t t)
{
	uint8_t *p;

	if (n >= WAVE) {
		sound_channel(s, 2, t);
		p = wave_byte(n, t);
		if (p)
			*p = v;
		memset(s->means, 255, sizeof(s->means));
		if (SND.voice[2].load <= 4 && SND.voice[2].on)
			sound_level(s, 2, place(t));		/* its mean */
	} else if (n < NR52 && REG[n] != v) {
		for (unsigned c = 0; c < 4; c++)
			sound_channel(s, c, t);
		REG[n] = v;
		new_sides();
		for (unsigned c = 0; c < 4; c++)
			sound_level(s, c, place(t));
	}
}

/* ---------------------------------------------------------------- samples */

/* so many as are ready, where something is unusual: no room for them, or too loud */
RARE void sound_slow(struct sound_work *s, uint32_t n)
{
	for (unsigned i = 0; i < n; i++) {
		const int32_t v = s->sum + s->acc[i], o = v * 3 >> 13;

		s->acc[i] = 0;
		s->sum = v - ((v >> 7) * 45 >> 6);
		if (gb_sounds < SOUND_MOST)
			gb_sound[gb_sounds++] = (int16_t)(o > 32767 ? 32767 : o < -32768 ? -32768 : o);
	}
}

#ifdef SOUND_IN_C
/* ================================================================ sound_mips.S in C: for other computers, and for
 * comparisons.  The comments there say more about the way */

void sound_add(struct sound_work *s, uint32_t x, int d)
{
	int32_t *a = s->acc + (x >> 14);
	const int16_t *k = s->kernel[x >> 9 & 31];

	s->loud = 2;
	for (unsigned i = 0; i < 16; i++)
		a[i] += d * k[i];
}

static void pulse_to(struct sound_work *s, unsigned c, uint32_t t)
{
	static const uint16_t high[4] = { 0x8080, 0x8181, 0xe1e1, 0x7e7e };	/* bit n: place n */
	voice_t *v = &SND.voice[c];
	const uint32_t first = v->next, behind = t - first;

	if (!v->on || (int32_t)behind < 0)
		return;
	const unsigned p = pitch(c), u = 4 * p, more = behind / u, bits = high[REG[5 * c + 1] >> 6], was = v->load;
	const int amp = s->amp[c].amp, low = s->amp[c].low;
	unsigned at = (v->place + 1) & 7, left = more;
	uint32_t x;
	int d;

	v->place = (uint8_t)((at + more) & 7);
	v->held = bits >> v->place & 1;
	v->load = (uint16_t)p;
	v->next = first + (more + 1) * u;
	v->fresh = 0;
	if (!amp)
		return;
	if (p <= 8) {
		if (was > 8)
			sound_mean(s, c, place(first));
		return;
	}
	/* the first one, and it can be that it does not fit the others: the level was the mean, or the duty is new */
	x = place(first);
	d = low - (bits >> at & 1 ? amp : 0) - s->given[c].level;
	if (d)
		sound_add(&w, x, d);
	s->given[c].level = (int16_t)(low - (v->held ? amp : 0));
	/* then from turn to turn of the wave */
	for (d = bits >> at & 1 ? amp : -amp;; d = -d) {
		const unsigned b = bits >> at, k = (unsigned)__builtin_ctz(b ^ b >> 1) + 1;

		if (k > left)
			break;
		left -= k;
		at = (at + k) & 7;
		x += k * u * 125;
		sound_add(&w, x, d);
	}
}

static void wave_to(struct sound_work *s, uint32_t t)
{
	voice_t *v = &SND.voice[2];
	const uint32_t first = v->next, behind = t - first;

	if (!v->on || (int32_t)behind < 0)
		return;
	const unsigned p = pitch(2), u = 2 * p, more = behind / u, was = v->load, less = (REG[NR32] >> 5 & 3) - 1;
	const int amp = s->amp[2].amp, low = s->amp[2].low;
	unsigned at = v->place;
	uint32_t x;

	v->place = (uint8_t)((at + 1 + more) & 31);
	v->held = REG[WAVE + v->place / 2];
	v->load = (uint16_t)p;
	v->next = first + (more + 1) * u;
	v->fresh = 0;
	if (!amp)
		return;
	if (p <= 4) {
		if (was > 4)
			sound_mean(s, 2, place(first));
		return;
	}
	x = place(first);
	for (unsigned left = more + 1; left; left--) {
		at = (at + 1) & 31;
		const unsigned b = REG[WAVE + at / 2];
		const int new = low - amp * (int)((at & 1 ? b & 15 : b >> 4) >> less), d = new - s->given[2].level;

		if (d) {
			sound_add(&w, x, d);
			s->given[2].level = (int16_t)new;
		}
		x += u * 125;
	}
}

void sound_level(struct sound_work *s, unsigned c, uint32_t x)
{
	(void)s;
	any_level(c, x);
}
void sound_channel(struct sound_work *s, unsigned c, uint32_t t)
{
	if (c == 3)
		noise_to(t);
	else if (SND.checking)
		sound_first(s, c, t);
	else if (c == 2)
		wave_to(s, t);
	else
		pulse_to(s, c, t);
}

/* the samples before the one that clock t lies in */
static void render(struct sound_work *s, uint32_t t)
{
	const uint32_t n = place(t) >> 14;

	s->bias -= n << 14;
	sound_slow(s, n);
	memmove(s->acc, s->acc + n, 16 * sizeof(s->acc[0]));
	memset(s->acc + 16, 0, (ROOM - 16) * sizeof(s->acc[0]));
}
/* everything that can be heard, or everything, up to clock done, and the samples before t */
static void settle(struct sound_work *s, uint32_t t, uint32_t done, int all)
{
	for (unsigned c = 0; c < 4; c++)
		if (s->amp[c].amp || all)
			sound_channel(s, c, done);
	render(s, t);
}

/* the volume of a channel moves, or has come to its end */
static void moves(unsigned c, uint32_t t, uint32_t done)
{
	voice_t *v = &SND.voice[c];
	const unsigned r = REG[5 * c + 2];

	sound_channel(&w, c, done);
	if (!v->on)				/* the sweep was too high meanwhile */
		return;
	if (v->volume == (r & 8 ? 15 : 0)) {
		v->stopped = 1;
		return;
	}
	v->volume = (uint8_t)(v->volume + (r & 8 ? 1 : -1));
	v->pace = r & 7;
	sound_level(&w, c, place(t));
}
/* an event of the sequencer */
static void event_at(uint32_t t, uint32_t done)
{
	const unsigned step = SND.step;

	SND.step = (step + 1) & 7;
	if (!(step & 1)) {
		for (unsigned c = 0; c < 4; c++)
			if (REG[5 * c + 4] & 0x40 && SND.voice[c].length && !--SND.voice[c].length)
				sound_ends(&w, c, t, done);
		if (step & 2 && SND.voice[0].on) {
			if (SND.deaf || SND.sweep_pace == 1)
				sound_sweeps(&w, t, done);
			else
				SND.sweep_pace--;
		}
	} else
		for (unsigned c = 0; c < 4; c++) {
			voice_t *v = &SND.voice[c];

			if (c == 2 || !v->on || v->stopped)
				continue;
			if (step == 7 && v->pace)
				v->pace--;
			if (!v->pace && REG[5 * c + 2] & 7)
				moves(c, t, done);
		}
}
static void late(uint32_t t, int event)
{
	if (SND.due && (event || t != SND.clock)) {
		SND.due = 0;
		event_at(SND.clock, SND.clock);
	}
}

/* nobody has come for more than 64 samples: 63 of them first */
static void gap(struct sound_work *s, uint32_t t, int all)
{
	uint32_t x;

	while ((x = place(t)) >> 20) {
		const uint32_t u = t - (x - (63 << 14)) / 125;

		settle(s, u, u - 1, all);
	}
}

void sound_go(struct sound_work *s, uint32_t t, int end)
{
	const uint32_t *p = s->list + MOST, *const top = s->top;
	uint32_t sum = 0;

	s->top = s->list + MOST;
	while (p != top) {
		const uint32_t e = *--p, now = s->base + (e >> 14);
		const unsigned a = e >> 8 & 63;

		late(now, a == EVENT);
		gap(s, now, 0);
		if (a == EVENT) {
			/* it comes before the timers of this clock, if nobody was there at it already */
			const uint32_t done = now == SND.clock ? now : now - 1;

			settle(s, now, done, 0);
			if (SND.fast && SND.late)
				SND.due = 1;
			else
				event_at(now, done);
		} else if (a - 1 < NR50) {
			const unsigned c = (a - 1) / 5;

			sound_channel(s, c, now);
			sound_put(s, a - 1, (uint8_t)e, now);
			sound_level(s, c, place(now));
		} else
			sound_put_more(s, a - 1, (uint8_t)e, now);
		SND.clock = now;
	}
	if (!end)
		return;
	late(t, 0);
	gap(s, t, 1);
	settle(s, t, t, 1);
	for (unsigned i = 0; i < 16; i++)
		sum -= (uint32_t)(SND.ahead[i] = s->acc[i]);
	for (unsigned c = 0; c < 4; c++)
		sum += (uint32_t)(int32_t)s->given[c].level << 15;
	SND.level = (int32_t)(sum + (uint32_t)s->off);
	SND.mean = SND.level - s->sum;
	SND.clock = s->base = t;
	if (SND.deaf && gb_past(t, SND.ready)) {
		SND.deaf = 0;
		SND.ready = 0;
	}
}

void sound_to(uint32_t t) { sound_to_slow(t); }
void sound_step(uint32_t now) { sound_step_slow(now); }
void sound_write(uint16_t a, uint8_t v, uint32_t now) { sound_write_slow(a, v, now); }
uint8_t sound_read(uint16_t a, uint32_t now)
{
	const unsigned n = a - 0xff10 + 1;
	const uint32_t *p = w.top, *const end = w.list + MOST;

	if (n > NR52 || end - p > SEARCHED)
		return sound_read_slow(a, now);
	while (p != end && (*p >> 8 & 63) != n)
		p++;
	return (uint8_t)((p != end ? *p : REG[n - 1]) | w.always[n]);
}
#endif

/* ---------------------------------------------------------------- what the machine calls */

/* gb.fast is not what it was, or nothing may wait, or (then it gives 1) sound.c has to do all of it */
static RARE int other_way(void)
{
	if (w.fast == ODD)
		return 1;
	sound_go(&w, 0, 0);
	if (gb.fast != SND.fast) {			/* the other speed [4.9] */
		SND.fast = gb.fast;
		if (gb.fast && REG[NR52])
			SND.late ^= 1;
	}
	w.fast = REG[NR52] ? SND.fast : CHIP_OFF;
	return 0;
}
RARE void sound_to_slow(uint32_t t)
{
	if (gb.fast != w.fast && other_way()) {
		simple_sound_to(t);
		sound_loaded();
	} else
		sound_go(&w, t, 1);
}
static void waits(unsigned n, uint8_t v, uint32_t now)
{
	if (unlikely(w.top == w.list || (now - w.base) >> 18)) {	/* make room */
		sound_go(&w, 0, 0);
		w.base = now;
	}
	*--w.top = (now - w.base) << 14 | n << 8 | v;
}
RARE void sound_step_slow(uint32_t now)
{
	if (gb.fast != w.fast && other_way()) {
		simple_sound_step(now);
		sound_loaded();
	} else if (w.fast != CHIP_OFF)
		waits(EVENT, 0, now);
}
/* what is rare, and everything while the chip is off: as sound.c does it */
static void write_now(uint16_t a, uint8_t v, uint32_t now)
{
	sound_to(now);
	simple_sound_loaded();
	simple_sound_write(a, v, now);
	sound_loaded();
}
RARE void sound_write_slow(uint16_t a, uint8_t v, uint32_t now)
{
	const unsigned n = a - 0xff10;

	if ((gb.fast != w.fast && other_way()) || (n == NR52 && !(v & 0x80 && w.fast != CHIP_OFF)))
		write_now(a, v, now);
	else if (w.fast == CHIP_OFF) {		/* games fill the wave memory then, and some go on with all the rest */
		if (n >= WAVE)
			REG[n] = v;
		else if (!gb.cgb && n < NR50 && n % 5 == 1)	/* [3.2] */
			new_length(n / 5, v);
	} else if (n != NR52)
		waits(n + 1, v, now);
}
/* NR52: which channels are on at clock now, behind all that waits?  Games ask it in the middle of a picture, when all
 * of this is out of the cache: so only what can switch a channel is looked at, and nothing stays changed.  The order is
 * that of sound_go() */
static SMALL unsigned on_now(uint32_t now)
{
	enum { NOW = EVENT, LATE };
	const voice_t voice = SND.voice[0];		/* the sweep works on gb.snd itself: for later */
	uint32_t clock = SND.clock, rest[6], regs[2];
	unsigned on = 0, dacs = 0, counts = 0, step = SND.step, due = SND.due, length[4];

	_Static_assert(offsetof(snd_t, ahead) - offsetof(snd_t, step) == sizeof(rest), "on_now");
	memcpy(rest, &SND.step, sizeof(rest));
	memcpy(regs, REG, sizeof(regs));
	for (unsigned c = 0; c < 4; c++) {
		on |= (unsigned)SND.voice[c].on << c;
		dacs |= (unsigned)!!dac(c) << c;
		counts |= (REG[5 * c + 4] >> 6 & 1u) << c;
		length[c] = SND.voice[c].length;
	}
	for (const uint32_t *p = w.list + MOST;;) {
		const uint32_t e = p != w.top ? p[-1] : (NOW + 1) << 8;
		uint32_t t = p != w.top ? w.base + (e >> 14) : now, done = t;
		const unsigned v = e & 255;
		unsigned n = (e >> 8 & 63) - 1, c, bit;

		if (due && (n == EVENT - 1 || t != clock)) {	/* the one before is late, and comes first */
			n = EVENT - 1;
			t = done = clock;
			due = 0;
		} else {
			p--;
			if (n == EVENT - 1) {
				done -= t != clock;
				due = SND.fast & SND.late;
				n += due * (LATE - EVENT + 1);
			}
			clock = t;
		}
		if (on & 1 && SND.checking && gb_past(done, SND.check)) {
			SND.checking = 0;
			if (sweep_sum() > 2047)
				on &= ~1u;
		}
		if (n == NOW)
			break;
		if (n == EVENT - 1) {
			for (c = 0; c < 4 && !(step & 1); c++)
				if (counts >> c & 1 && length[c] && !--length[c])
					on &= ~(1u << c);
			if ((step & 3) == 2 && on & 1 && SND.sweep) {
				SND.voice[0].on = 1;
				sweep_event(t);
			}
			step = (step + 1) & 7;
		}
		if (n >= NR50)
			continue;
		c = n / 5;
		bit = 1u << c;
		switch (n % 5) {
		case 0:
			if (c == 0) {
				REG[NR10] = (uint8_t)v;		/* new_sweep() */
				if (!(v & 8) && SND.sweep_down)
					on &= ~1u;
				if (!(v & 7))
					SND.checking = 0;
			} else if (c == 2)
				dacs = (dacs & ~bit) | (v & 0x80 ? bit : 0);
			break;
		case 1:
			length[c] = c == 2 ? 256 - v : 64 - (v & 63);
			break;
		case 2:
			if (c != 2)
				dacs = (dacs & ~bit) | (v & 0xf8 ? bit : 0);
			break;
		case 3:
			if (c == 0)
				REG[NR13] = (uint8_t)v;
			break;
		case 4: {				/* new_control() */
			const int extra = step & 1, new = v & 0x40 && !(counts & bit);

			counts = (counts & ~bit) | (v & 0x40 ? bit : 0);
			if (c == 0)
				REG[NR14] = (uint8_t)v;
			if (new && extra && length[c] && !--length[c])
				on &= ~bit;
			if (!(v & 0x80))
				break;
			if (!length[c])
				length[c] = (c == 2 ? 256u : 64u) - (extra && v & 0x40);
			on |= bit;
			if (c == 0) {			/* the end of trigger() */
				const unsigned period = REG[NR10] >> 4 & 7, by = REG[NR10] & 7;

				t = on_beat(t);
				SND.shadow = (uint16_t)(2048 - pitch(0));
				SND.sweep = period || by;
				SND.sweep_pace = period ? (uint8_t)period : 8;
				SND.sweep_down = by && REG[NR10] & 8;
				SND.checking = by != 0;
				SND.check = t + 4 * (2 + by);
				SND.deaf = 1;
				SND.ready = t + 12;
			}
			break;
		}
		}
		on &= dacs;
	}
	SND.voice[0] = voice;
	memcpy(&SND.step, rest, sizeof(rest));
	memcpy(REG, regs, sizeof(regs));
	return on;
}
/* The registers that say what was written to them last do not come here, but for a long list.  Nobody has to be brought
 * up to date for them, nor for NR52.  So an event at the very same clock behind a read would come too early, and so
 * behind a write to NR52 that switches nothing.  The machine never does that: in an M-cycle the event is first.  Nor
 * does a read see another speed: behind each switch the machine calls sound_to() at once */
RARE uint8_t sound_read_slow(uint16_t a, uint32_t now)
{
	if (a == 0xff10 + NR52 && gb.fast == w.fast)
		return (uint8_t)(0xf0 | on_now(now));
	sound_to(now);
	return simple_sound_read(a, now);
}

#define PLACE_(t, f, n) _Static_assert(offsetof(t, f) == n, "sound_mips.S")
#define THERE(f, n) PLACE_(struct sound_work, f, n)
#ifndef SOUND_IN_C
THERE(sum, 4); THERE(loud, 8); THERE(off, 12); THERE(acc, 16); THERE(amp, 352); THERE(given, 368); THERE(room, 384);
THERE(snd, 388); THERE(out, 392); THERE(outs, 396); THERE(fastp, 400); THERE(base, 404); THERE(top, 408);
THERE(fast, 412); THERE(list, 416); THERE(kernel, 2464); THERE(ones, 3488); THERE(means, 3552); THERE(always, 3556);
THERE(pairs, 3584); THERE(levels, 5632);
#endif
#undef THERE
#define THERE(f, n) PLACE_(snd_t, f, n)
THERE(reg, 4); THERE(voice, 0x34); THERE(step, 0x74); THERE(fast, 0x76); THERE(late, 0x77); THERE(due, 0x78);
THERE(sweep, 0x79); THERE(sweep_pace, 0x7a); THERE(checking, 0x7c); THERE(deaf, 0x7d); THERE(noise, 0x80);
THERE(count, 0x82); THERE(ready, 0x88); THERE(ahead, 0x8c); THERE(level, 0xcc); THERE(mean, 0xd0);
#undef THERE
#define THERE(f, n) PLACE_(voice_t, f, n)
THERE(load, 4); THERE(length, 6); THERE(on, 8); THERE(fresh, 9); THERE(place, 10); THERE(held, 11); THERE(volume, 12);
THERE(pace, 13); THERE(stopped, 14);

static int beyond(int32_t v, int32_t most) { return v > most || v < -most; }
/* Can a game have come to this state?  If not, sound.c goes on with it until one can.  So what the fast ways leave out,
 * because it changes nothing in such a state, needs no second look */
static RARE int usual(void)
{
	for (unsigned c = 0; c < 4; c++) {
		const voice_t *v = &SND.voice[c];

		if (v->on ? v->on > 1 || !REG[NR52] || v->volume > 15 || !dac(c) || v->next - SND.clock - 1 > 8208 :
		    v->next || v->load || v->fresh || v->volume || v->pace || v->stopped || (c == 2 && v->place))
			return 0;
		if (c < 2 && v->held > 1)
			return 0;
	}
	if (!SND.voice[0].on && (SND.sweep | SND.sweep_pace | SND.sweep_down | SND.checking | SND.deaf | SND.shadow))
		return 0;
	if (!SND.voice[3].on && (SND.noise | SND.count))
		return 0;
	if (SND.checking > 1 || (SND.check && !SND.checking) || (SND.deaf ? SND.ready - SND.clock - 1 > 63 : SND.ready))
		return 0;
	return !(REG[NR52] & 0x7f) && SND.fast < 2 && SND.late < 2 && SND.noise < 0x8000 && SND.count < 0x4000;
}
/* what stays as it is; once */
static RARE void tables(void)
{
	static const uint8_t always[NR52] = { 0x80, 0x3f, 0x00, 0xff, 0xbf, 0xff, 0x3f, 0x00, 0xff, 0xbf,
		0x7f, 0xff, 0x9f, 0xff, 0xbf, 0xff, 0xff, 0x00, 0x00, 0xbf };

	w.snd = &SND;
	w.out = gb_sound;
	w.outs = &gb_sounds;
	w.fastp = &gb.fast;
	memcpy(w.always + 1, always, sizeof(always));
	memcpy(w.kernel, K, sizeof(K));
	for (unsigned i = 0; i < 32; i++)
		for (unsigned k = 0; k < 16; k += 2) {
			w.pairs[i][k / 2] = K[i][k + 1] * 65536 + K[i][k];
			w.pairs[i + 32][k / 2] = K[i][k] * 65536 + K[i][(k - 1) & 15];
		}
	for (unsigned i = 0; i < 128; i++) {
		uint32_t a = i;

		for (unsigned k = 7; k < 32; k++)
			a = a << 1 | ((a >> 6 ^ a >> 5) & 1);
		w.levels[i] = a;
	}
	for (unsigned i = 0; i < 64; i++)
		w.ones[i] = (uint8_t)((i & 1) + w.ones[i / 2]);
}
/* gb.snd is new: from a state, or sound.c has done something to it */
void sound_loaded(void)
{
	uint32_t sum = (uint32_t)SND.level;

	if (!w.snd)
		tables();
	memset(w.means, 255, sizeof(w.means));
	w.top = w.list + MOST;
	w.base = SND.clock;
	w.bias = ((SND.clock & 16383) * 125 & 16383) - SND.clock * 125;
	memset(w.acc, 0, sizeof(w.acc));
	memcpy(w.acc, SND.ahead, sizeof(SND.ahead));
	w.loud = 1;
	w.sum = SND.level - SND.mean;
	new_sides();
	for (unsigned c = 0; c < 4; c++) {
		w.given[c].level = (int16_t)level(c);
		w.amp[c].amp = (uint16_t)amplitude(c);
		w.amp[c].low = (uint16_t)(15 * w.given[c].sides);
		sum -= (uint32_t)(int32_t)w.given[c].level << 15;
	}
	for (unsigned i = 0; i < 16; i++)
		sum += (uint32_t)w.acc[i];
	w.off = (int32_t)sum;
	w.room = w.off || beyond(SND.level, 1430 * 32768) || beyond(SND.mean, 1000 * 32768) ? 0 : SOUND_MOST;
	w.fast = REG[NR52] ? SND.fast : CHIP_OFF;
	if (!usual()) {
		simple_sound_loaded();
		w.fast = ODD;
	}
}
void sound_power(void)
{
	simple_sound_power();
	sound_loaded();
}
