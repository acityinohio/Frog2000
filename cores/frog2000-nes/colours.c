/* SPDX-License-Identifier: MIT
 *
 * colours.c: what a television makes of the 64 colours and the three bits of emphasis: nes_rgb[512] in RGB565.
 *
 * The chip knows no red, green and blue.  For each colour it switches its output between two voltages, in step with the
 * carrier of the colour signal: the mean of both is the brightness, their distance says how strong the colour is, and when it
 * switches which one it is.  A television takes that apart again.  Here the same is done once, for an area of one colour:
 * the twelve steps of a period are added up, by themselves for the brightness and with a cosine and a sine for the colour.
 * What neighbouring pixels do to each other on a television (19.7) is left out.
 *
 * Sources: facts/ppu.md sections 19 to 21: the levels are measured ones from the NESdev wiki.  No source of an emulator
 * was read for it.
 *
 * Nobody can say "the" colours of the NES (20.6): each television has knobs for them, and reads the colour carrier in its own
 * way.  Chosen here, inside of what a set of that time could show, so that skies are blue, skin and ground are warm, and
 * games look as they did with the core before this one:
 * - STRENGTH 0.8: a set that takes the signal as it is has 1, one that levels it by the burst 0.6.
 * - TURN -12 degrees on NTSC.  The hues are 30 degrees apart, so this is a small turn of the knob "tint": blue goes away from
 *   violet, and brown from green.  A PAL set has no such knob: -15 is what its signal says (21.3).
 * - White is the level of $20, not the norm for white, which is a little lower: so that $20 is white and no more.
 * - The hue is the same in all four rows.  On a 2C02G it turns by some degrees from row to row (19.8).
 * - No gamma: a screen today expects what a television of that time did.
 */
#include "nes.h"

uint16_t nes_rgb[512];

#define STRENGTH 0.8
#define BLACK 312.0
#define WHITE 1100.0

/* 19.3, in millivolts: low and high level of the four rows, without and with the attenuator of the emphasis */
static const double level[2][2][4] = {
	{ { 228, 312, 552, 880 }, { 616, 840, 1100, 1100 } },
	{ { 192, 256, 448, 712 }, { 500, 676, 896, 896 } },
};

/* 19.5: is the wave of this hue (1-12) high in this step of the period (0-11)? */
static bool wave(unsigned hue, unsigned step) { return (step + hue + 11) % 12 < 6; }

/* 20.1, 20.3: the signal in one step.  red, green, blue: the bits of emphasis */
static double signal(unsigned colour, bool red, bool green, bool blue, unsigned step)
{
	unsigned hue = colour & 15, row = colour >> 4;
	bool high = hue == 0 || (hue < 13 && wave(hue, step));
	bool less = (red && wave(12, step)) || (green && wave(4, step)) || (blue && wave(8, step));

	return hue > 13 ? BLACK : level[less][high][row];
}

static unsigned part(double v, unsigned most)		/* 0 to 1 becomes 0 to most */
{
	return v <= 0 ? 0 : v >= 1 ? most : (unsigned)(v * most + 0.5);
}

void colours_make(void)
{
	/* cosines of 0, 30, ... 330 degrees; a sine is the cosine 90 degrees before it */
	static const double cosine[12] = { 1, 0.8660254, 0.5, 0, -0.5, -0.8660254, -1, -0.8660254, -0.5, 0, 0.5, 0.8660254 };
	/* cosine and sine of 45 + TURN degrees: 33 and, on PAL, 30 */
	const double c = cart.region == PAL ? 0.8660254 : 0.8386706, s = cart.region == PAL ? 0.5 : 0.5446390;
	bool pal_bits = cart.region != NTSC;		/* 21.4: bits 5 and 6 of 2001 have changed places */

	for (unsigned i = 0; i < 512; i++) {
		bool red = i >> (pal_bits ? 7 : 6) & 1, green = i >> (pal_bits ? 6 : 7) & 1, blue = i >> 8;
		double y = 0, along = 0, across = 0, u, v;

		for (unsigned step = 0; step < 12; step++) {			/* 20.4, with an angle of -30 x step */
			double now = signal(i & 63, red, green, blue, step);

			y += now / 12;
			along += now * cosine[step] / 6;
			across -= now * cosine[(step + 9) % 12] / 6;
		}
		y = (y - BLACK) / (WHITE - BLACK);				/* 20.5 */
		u = (along * c - across * s) * STRENGTH / (WHITE - BLACK);
		v = (across * c + along * s) * STRENGTH / (WHITE - BLACK);
		nes_rgb[i] = (uint16_t)(part(y + 1.139883 * v, 31) << 11 | part(y - 0.394642 * u - 0.580622 * v, 63) << 5 |
			part(y + 2.032062 * u, 31));
	}
}
