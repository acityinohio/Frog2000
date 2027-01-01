/* SPDX-License-Identifier: MIT
 *
 * sound.h: the state of the sound chip, for gb.h.  sound.c alone knows what is in it.
 *
 * Between two calls the chip is at snd.clock: everything up to that clock is done, also what falls on it.  Each field
 * has one value for one past, however the chip came there.  What a channel does not use is 0.
 *
 * A channel that is off stands still, and everything that its next trigger sets anew is 0; the rest is marked "stays".
 * (The chip itself may go on with its sweep or its noise then.  Nobody can hear or read that, with one exception that
 * no document speaks of: a sweep that changes NR13 behind a channel that is off.)
 * The chip switched off: all of it is 0 but clock, fast, the wave memory, length (only the DMG), ahead, level and mean.
 */
#ifndef SOUND_H
#define SOUND_H
#include <stdint.h>

/* channels 1 to 4 are voice[0] to voice[3] */
typedef struct {
	uint32_t next;		/* when its timer runs out: the wave goes on (1, 2), a fetch (3), a count (4) */
	uint16_t load;		/* what the timer was loaded with last: 2048 - F (1-3), the r of NR43 (4) */
	uint16_t length;	/* the length counter, 0 to 64 or 256.  Stays, and goes on counting */
	uint8_t on;		/* as NR52 shows it */
	uint8_t fresh;		/* 1-3: triggered, and the timer has not run out since */
	uint8_t place;		/* in the wave: 0-7 (1, 2; stays), 0-31 (3) */
	uint8_t held;		/* 1, 2: the wave is high (1) since a move.  3: the byte fetched last.  Stays */
	uint8_t volume;		/* 1, 2, 4: as the envelope has it now */
	uint8_t pace;		/* its timer: so many times step 7 until the volume moves */
	uint8_t stopped;	/* it ran into 0 or 15: no more moves */
	uint8_t spare;
} voice_t;

typedef struct {
	uint32_t clock;		/* how far the sound is */
	uint8_t reg[0x30];	/* FF10-FF3F as written; but NRx4 without bit 7, NR52 only bit 7, and F of channel 1
				 * (NR13, NR14) as the sweep left it.  FF15, FF1F, FF27-FF2F are 0 */
	voice_t voice[4];

	/* the sequencer */
	uint8_t step;		/* the next event is this one, 0-7 */
	uint8_t beat;		/* the clock at which the chip was switched on, modulo 8: the beats of 4 and 8 clocks */
	uint8_t fast;		/* gb.fast when the chip was brought up last, also if it is off */
	uint8_t late;		/* turned over by each switch to double speed: events of double speed come late [4.9] */
	uint8_t due;		/* one is due behind everything else of this clock */

	/* the sweep, as long as channel 1 is on */
	uint8_t sweep;		/* it is on */
	uint8_t sweep_pace;	/* its timer, 1-8 events */
	uint8_t sweep_down;	/* something was calculated downwards since the trigger */
	uint8_t checking;	/* at the clock check it is looked whether F would run over */
	uint8_t deaf;		/* an event before the clock ready does not count for sweep_pace: the trigger is too
				 * near.  0 from that clock on */
	uint16_t shadow;	/* its own F */

	/* the noise, as long as channel 4 is on */
	uint16_t noise;		/* the register, 15 bits */
	uint16_t count;		/* N, 14 bits */

	uint32_t check, ready;	/* 0 if checking, deaf are */

	/* what has left the chip (the head of sound.c) */
	int32_t ahead[16];	/* changes of the sum of all channels: the sample clock lies in, the 15 behind it */
	int32_t level;		/* that sum, 1/32768 */
	int32_t mean;		/* what the high-pass takes off */
} snd_t;

/* may these bytes be used as a state at this clock?  Nothing leads outside of a table, and nothing takes long */
static inline int sound_fits(const snd_t *s, uint32_t clock)
{
	uint32_t sum = 0;

	if (s->clock != clock || s->step > 7 || s->beat > 7 || (s->checking && s->check - clock > 64))
		return 0;
	for (unsigned c = 0; c < 4; c++)
		if (s->voice[c].place > (c < 2 ? 7 : 31) || s->voice[c].load > 2048 ||
		    (s->voice[c].on && s->voice[c].next - clock - 1 > 8208))
			return 0;
	for (unsigned k = 0; k < 18; k++) {		/* three times all of it together still fits into 32 bits: sample() */
		const int32_t v = k < 16 ? s->ahead[k] : k == 16 ? s->level : s->mean;

		if (v > 1 << 27 || v < -(1 << 27))
			return 0;
		sum += (uint32_t)(v < 0 ? -v : v);
	}
	return sum <= 700000000;
}
#endif
