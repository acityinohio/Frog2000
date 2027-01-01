/* SPDX-License-Identifier: MIT
 *
 * sound.c: puts the two sound chips together, one sample for each of the FM chip: 1008 master clocks, 53,267 a second
 * (52,781 with 50 pictures a second).
 *
 * Written from: facts/fm.md and facts/machine.md, section 10.  The numbers in brackets are the facts of machine.md.
 * No source of an emulator was read for it.
 *
 * The PSG steps every 240 master clocks, so 21 steps are 5 samples.  A sample takes the average of the steps that
 * fall into it, each by the time that it has in the sample: whole numbers, because 48 clocks go into both.
 *
 * The steady part.  Outputs of the PSG are never below 0, a tone lies half its volume above it on the average, and a
 * game may leave a value in the FM chip's sample channel.  The console has capacitors behind the chips that take such
 * a part away (10.27).  Here it is done, too: it would eat up the room for the loud places on one side, and give a
 * knock whenever the sound stops for a menu.  What is taken away follows the sound with 1/1024 for each sample: that
 * cuts below 8 Hz, which nobody hears.
 *
 * One side.  The console that this core is for has one loudspeaker, so both sides are added here, where the sum costs
 * one instruction and not two of everything behind it.  md_sound has it twice, as the player asks for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - Writes take effect at the start of the sample in which they come, or for the PSG up to one step later.
 * - The filters of the consoles (they differ from one to the next) are left out.
 * - A tone of the PSG above half the sample rate is not heard in the console.  The average leaves a weak one below it:
 *   n = 2 at 2.7 kHz with 1/20 of its height, n = 3 at 16 kHz with 1/3.
 * - Loudness of the small machines beside the Genesis: SMALL times as loud as the PSG of the Genesis, so that all
 *   four channels just fill the 16 bits.  There is nothing beside them there that needs the room.
 */
#include "md.h"

enum { UNIT = 48, STEP = MCLK_PSG / UNIT, SAMPLE = MCLK_FM / UNIT, SMALL = 2, FOLLOW = 10 };

int16_t md_sound[SOUND_MOST][2];
unsigned md_sounds;

/* the PSG for the sample that starts at md.sound_clock, both sides together.  md.psg_clock is where the last step ends:
 * here or up to 192 clocks behind it */
static int32_t steps_of_psg(unsigned n)
{
	int32_t sum[2] = { 0, 0 };

	psg_steps(n, sum);
	return sum[0] + sum[1];
}
static int32_t psg_sample(void)
{
	int32_t begun = (int32_t)(md.psg_clock - md.sound_clock) / UNIT;
	int32_t steps = (SAMPLE - begun) / STEP, rest = (SAMPLE - begun) % STEP;
	int32_t sum = md.psg.now * begun;	/* the rest of the one that has begun in the sample before */

	sum += steps_of_psg((unsigned)steps) * STEP;
	md.psg_clock += (uint32_t)steps * MCLK_PSG;
	if (rest) {				/* and one that goes on into the next */
		md.psg.now = steps_of_psg(1);
		md.psg_clock += MCLK_PSG;
	}
	return (sum + md.psg.now * rest) / SAMPLE;
}

static void sample(void)
{
	int32_t fm[2] = { 0, 0 }, v = psg_sample();

	if (cart.machine == GENESIS)
		fm_sample(fm);
	else
		v *= SMALL;
	md.sound_clock += MCLK_FM;
	v = (v + fm[0] + fm[1]) >> 1;
	v -= md.psg.steady >> FOLLOW;
	md.psg.steady += v;
	if (md_sounds < SOUND_MOST) {		/* else nobody took them, and the new ones are lost */
		v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
		md_sound[md_sounds][0] = md_sound[md_sounds][1] = (int16_t)v;
		md_sounds++;
	}
}

void sound_to(uint32_t clock)
{
	while ((int32_t)(clock - md.sound_clock) >= MCLK_FM)
		sample();
}

/* what is written counts from the sample that has begun, and the FM chip is read as it was at its start */
void sound_fm(unsigned port, uint8_t v, uint32_t now)
{
	sound_to(now);
	fm_write(port, v, now);
}
uint8_t sound_fm_read(unsigned port, uint32_t now)
{
	sound_to(now);
	return fm_read(port, now);
}
uint32_t sound_fm_same(uint32_t now) { return fm_same(now); }
void sound_fm_reset(uint32_t now)
{
	sound_to(now);
	fm_power();
}
void sound_psg(uint8_t v, uint32_t now)
{
	sound_to(now);
	psg_write(v);
}

void sound_power(void)
{
	md.sound_clock = md.psg_clock = md.clock;
	psg_power();
	fm_power();
}
