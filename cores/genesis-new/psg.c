/* SPDX-License-Identifier: MIT
 *
 * psg.c: the small sound chip, an SN76489 as Sega built it into the picture chip: three square waves and a noise.
 * The Genesis, the Master System and the Game Gear have the same one.
 *
 * Written from: facts/machine.md, section 10, which names the sources: Sega's manuals, Plutiedev, and SMS Power's
 * page about the SN76489.  The numbers in brackets are the facts there.
 * No source of an emulator was read for it.
 *
 * What it gives.  An output is down (0) or up (the volume), as in the chip, and not minus and plus one half.  The
 * steady part that this leaves is taken away in sound.c, as the console does it with a capacitor.  Two things speak
 * for it.  Games play samples by holding the output up (n = 1) and changing the volume; with halves these would be
 * half as loud beside the tones as they are in the console.  And a tone that begins or ends does it at 0, like the
 * silence around it.
 *
 * Loudness: PSG_FULL is the only number that sets it against the FM sound.  Nemesis found that all four channels
 * together are as loud as one channel of the FM chip, each at its most (10.24).  "Most" is taken here as the distance
 * from the lowest to the highest value, because that is what can be measured behind a capacitor: 4 x 4096 = 16384
 * here, -8192 to 8160 there.
 *
 * What the descriptions leave open, and how it is done here:
 * - The first step after a write.  The counters go on, the new number is loaded when they reach 0 (10.5).  So an
 *   output that shall stand still (n = 0 or 1) goes up when its counter is through, not at once.
 * - Tone 3 as the clock of the noise with n = 0: as n = 1.
 * - The speaker of the Game Gear has all channels, whatever port 06 says.  Here the headphones are heard.
 */
#include <string.h>
#include "md.h"

#define PSG md.psg
enum { PSG_FULL = 4096 };

static uint16_t loudness[16];		/* by volume: 2 dB down for each step, 15 is off (10.7) */

void psg_power(void)
{
	uint64_t v = (uint64_t)PSG_FULL << 32;

	for (unsigned i = 0; i < 15; i++) {
		loudness[i] = (uint16_t)((v + (1u << 31)) >> 32);
		v = v / 1000000 * 794328;	/* 10 ^ (-1 / 10) */
	}
	memset(&PSG, 0, sizeof(PSG));		/* silent at the start (10.23) */
	memset(PSG.volume, 15, sizeof(PSG.volume));
	PSG.shift = 0x8000;
	PSG.stereo = 0xff;
}

void psg_write(uint8_t v)
{
	unsigned n;

	if (v & 0x80)
		PSG.chosen = v >> 4 & 7;
	n = PSG.chosen >> 1;
	if (PSG.chosen & 1) {
		PSG.volume[n] = v & 15;		/* by either kind of byte (10.19) */
	} else if (n == 3) {
		PSG.tone[3] = v & 7;
		PSG.shift = 0x8000;		/* also if nothing changes (10.22) */
	} else if (v & 0x80) {
		PSG.tone[n] = (uint16_t)((PSG.tone[n] & 0x3f0) | (v & 15));
	} else {
		PSG.tone[n] = (uint16_t)((PSG.tone[n] & 15) | (v & 63) << 4);
	}
}

/* the noise moves on by one: the lowest bit goes out, and comes back at the top (10.21) */
static void shift_noise(void)
{
	unsigned s = PSG.shift, in = PSG.tone[3] & 4 ? (s ^ s >> 3) & 1 : s & 1;

	PSG.shift = (uint16_t)(s >> 1 | in << 15);
}

/* the counters move on by one (10.6, 10.20) */
static void step(void)
{
	for (unsigned i = 0; i < 4; i++) {
		unsigned n = PSG.tone[i];

		if (PSG.count[i])
			PSG.count[i]--;
		if (PSG.count[i])
			continue;
		if (i < 3) {
			PSG.count[i] = (uint16_t)n;
			PSG.high = (uint8_t)(n < 2 ? PSG.high | 1 << i : PSG.high ^ 1 << i);
			continue;
		}
		PSG.count[3] = (n & 3) < 3 ? (uint16_t)(16 << (n & 3)) : PSG.tone[2];
		PSG.high ^= 8;
		if (PSG.high & 8)		/* once in a wave (10.10) */
			shift_noise();
	}
}

void psg_steps(unsigned n, int32_t sum[2])
{
	while (n--) {
		step();
		for (unsigned i = 0; i < 4; i++) {
			int32_t v = (i < 3 ? PSG.high >> i & 1 : PSG.shift & 1) ? loudness[PSG.volume[i]] : 0;

			if (PSG.stereo >> (4 + i) & 1)		/* (10.25) */
				sum[0] += v;
			if (PSG.stereo >> i & 1)
				sum[1] += v;
		}
	}
}
