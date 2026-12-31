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

/* the PSG for the sample that starts at md.sound_clock.  md.psg_clock is where the last step ends: here or up to 192
 * clocks behind it */
static void psg_sample(int32_t out[2])
{
	int32_t begun = (int32_t)(md.psg_clock - md.sound_clock) / UNIT;
	int32_t steps = (SAMPLE - begun) / STEP, rest = (SAMPLE - begun) % STEP;
	int32_t whole[2] = { 0, 0 };

	out[0] = md.psg.now[0] * begun;		/* the rest of the one that has begun in the sample before */
	out[1] = md.psg.now[1] * begun;
	psg_steps((unsigned)steps, whole);
	md.psg_clock += (uint32_t)steps * MCLK_PSG;
	if (rest) {				/* and one that goes on into the next */
		md.psg.now[0] = md.psg.now[1] = 0;
		psg_steps(1, md.psg.now);
		md.psg_clock += MCLK_PSG;
	}
	for (unsigned s = 0; s < 2; s++)
		out[s] = (out[s] + whole[s] * STEP + md.psg.now[s] * rest) / SAMPLE;
}

static void sample(void)
{
	int32_t fm[2] = { 0, 0 }, psg[2];

	psg_sample(psg);
	if (cart.machine == GENESIS)
		fm_sample(fm);
	md.sound_clock += MCLK_FM;
	for (unsigned s = 0; s < 2; s++) {
		int32_t v = fm[s] + psg[s] * (cart.machine == GENESIS ? 1 : SMALL);

		v -= md.psg.steady[s] >> FOLLOW;
		md.psg.steady[s] += v;
		if (md_sounds < SOUND_MOST)	/* nobody took them: the new ones are lost */
			md_sound[md_sounds][s] = (int16_t)(v < -32768 ? -32768 : v > 32767 ? 32767 : v);
	}
	if (md_sounds < SOUND_MOST)
		md_sounds++;
}

void sound_to(uint32_t clock)
{
	while ((int32_t)(clock - md.sound_clock) >= MCLK_FM)
		sample();
}

void sound_power(void)
{
	md.sound_clock = md.psg_clock = md.clock;
	psg_power();
	fm_power();
}
