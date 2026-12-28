/* SPDX-License-Identifier: MIT
 *
 * frog_soundpick_clip.c: the Sound picker's clip (frog_soundpick.h).
 */
#include "frog_soundpick.h"

/* ---- the clip ---- */

static int16_t sine[256];

static void sine_init(void)
{
	unsigned i;

	if (sine[64])
		return;
	/* Bhaskara I's approximation over each half wave (no libm) */
	for (i = 0; i < 128; i++) {
		double x = (double)i / 128.0 * 3.14159265358979;
		double s = 16.0 * x * (3.14159265358979 - x) /
			   (5.0 * 9.8696044010894 - 4.0 * x * (3.14159265358979 - x));

		sine[i] = (int16_t)(s * 32767.0);
		sine[i + 128] = (int16_t)-sine[i];
	}
}

/* melody: 20 notes of 250 ms; bass: 5 notes of 1 s (Hz) */
static const uint16_t melody[20] = {
	523, 659, 784, 659, 587, 698, 880, 698, 523, 659, 784, 1047,
	988, 784, 659, 587, 523, 587, 659, 523,
};
static const uint16_t bass[5] = { 131, 175, 131, 196, 131 };

static uint32_t inc_for(unsigned hz, unsigned rate)
{
	return (uint32_t)(((uint64_t)hz << 32) / rate);
}

uint32_t frog_soundpick_clip(int16_t *out, unsigned n, unsigned rate, uint32_t t)
{
	unsigned loop = 8u * rate, q = rate / 4u, i;
	int seg = -1, note = -1;
	uint32_t ph1 = 0, ph2 = 0, inc1 = 0, inc2 = 0, k = 0;

	sine_init();
	for (i = 0; i < n; i++, t++) {
		uint32_t pos = t % loop;
		int32_t s;

		if (pos < 5u * rate) {
			uint32_t tin = pos % q, bin = pos % rate;
			int nn = (int)(pos / q);

			if (seg != 0 || nn != note || tin == 0 || bin == 0) {
				seg = 0;
				note = nn;
				inc1 = inc_for(melody[nn], rate);
				inc2 = inc_for(bass[pos / rate], rate);
				ph1 = tin * inc1;
				ph2 = bin * inc2;
				k = (uint32_t)((180ull << 16) / q);
			} else {
				ph1 += inc1;
				ph2 += inc2;
			}
			{
				int32_t env = 256 - (int32_t)((tin * k) >> 16);
				int32_t m = (sine[ph1 >> 24] * 13000) >> 15;
				int32_t b = (sine[ph2 >> 24] * 7500) >> 15;

				s = ((m * env) >> 8) + b;
			}
		} else if (pos < 5u * rate + rate * 3u / 2u) {
			/* quiet pad, -40 dBFS RMS */
			uint32_t tin = pos - 5u * rate;

			if (seg != 1 || tin == 0) {
				seg = 1;
				inc1 = inc_for(440, rate);
				ph1 = tin * inc1;
			} else {
				ph1 += inc1;
			}
			s = (sine[ph1 >> 24] * 463) >> 15;
		} else {
			/* two long notes, peaks -12 dBFS */
			uint32_t tin = pos - 5u * rate - rate * 3u / 2u;
			int nn = tin < rate * 3u / 4u ? 0 : 1;
			uint32_t tn = nn ? tin - rate * 3u / 4u : tin;

			if (seg != 2 || nn != note || tn == 0) {
				seg = 2;
				note = nn;
				inc1 = inc_for(nn ? 330 : 220, rate);
				ph1 = tn * inc1;
			} else {
				ph1 += inc1;
			}
			s = (sine[ph1 >> 24] * 8230) >> 15;
			/* 5 ms ramps at each end of a note */
			{
				uint32_t r5 = rate / 200u, len = rate * 3u / 4u;

				if (tn < r5)
					s = s * (int32_t)tn / (int32_t)r5;
				else if (len - tn < r5)
					s = s * (int32_t)(len - tn) / (int32_t)r5;
			}
		}
		out[i] = (int16_t)s;
	}
	return t;
}
