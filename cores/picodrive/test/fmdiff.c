/* SPDX-License-Identifier: MIT
 *
 * fmdiff: differential test driver for PicoDrive's YM2612.
 *
 * Linked against one PicoDrive archive (DRIVER=fmdiff test/link.sh NAME),
 * it drives the YM2612 directly through the core's exported API
 * (YM2612Init_, YM2612ResetChip_, YM2612Write_, YM2612UpdateOne_) with a
 * pseudo-random but reproducible stream of register writes: every per-slot
 * register (DT/MUL, TL, KS/AR, AM/DR, SR, SL/RR, SSG-EG), frequencies
 * including the channel 3 special-mode ones, FB/ALG, pan/AMS/PMS, LFO,
 * channel 3 mode, key on/off and the DAC.  Between writes it renders
 * blocks of random length, in stereo or mono, and hashes every output
 * sample.  Two builds whose FM renderers are equivalent print the same
 * lines for the same arguments.  Not one of gate.sh's gates: it checked a
 * register-cached chan_render loop that was not kept (see ../build.sh),
 * and is here for any later change to the FM renderer.  (FROGOS_MONO_FM
 * changes the mono mix on purpose, so against the base build only the
 * stereo seeds, seed % 3 == 1, are expected to match.)
 *
 * usage: fmdiff [--seeds=N] [--first=S] [--samples=N] [--rate=R]
 * prints one line per seed: "seed=S flags=F rate=R samples=N
 * nonzero=N hash=H" and a final "total hash=H".
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int YM2612Write_(unsigned int a, unsigned int v);
void YM2612Init_(int baseclock, int rate, int flags);
void YM2612ResetChip_(void);
int YM2612UpdateOne_(int32_t *buffer, int length, int stereo, int is_buf_empty);

static uint32_t rng;
static uint32_t rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

static void reg(unsigned int r, unsigned int v)
{
	unsigned int port = r >> 8;	/* 0x000-0x0ff part I, 0x100-0x1ff part II */
	YM2612Write_(port * 2, r & 0xff);
	YM2612Write_(port * 2 + 1, v & 0xff);
}

static void random_write(void)
{
	unsigned int ch = rnd() % 3, part = (rnd() & 1) << 8, k = rnd() % 100;
	unsigned int slot = (rnd() % 4) * 4;

	if (k < 30)		/* per-slot registers 0x30-0x9f */
		reg(part | (0x30 + (rnd() % 7) * 0x10 + slot + ch), rnd());
	else if (k < 42) {	/* frequency: high byte (block) first, then low */
		reg(part | (0xa4 + ch), rnd() & 0x3f);
		reg(part | (0xa0 + ch), rnd());
	} else if (k < 46) {	/* channel 3 special-mode frequencies */
		reg(0xac + ch, rnd() & 0x3f);
		reg(0xa8 + ch, rnd());
	} else if (k < 52)	/* FB/ALG */
		reg(part | (0xb0 + ch), rnd() & 0x3f);
	else if (k < 58)	/* pan, AMS, PMS */
		reg(part | (0xb4 + ch), rnd());
	else if (k < 61)	/* LFO */
		reg(0x22, rnd() & 0x0f);
	else if (k < 63)	/* channel 3 mode (timers stay stopped) */
		reg(0x27, rnd() & 0xc0);
	else if (k < 85) {	/* key on/off: slot mask, channel 0-2 / 4-6 */
		unsigned int c = rnd() % 6;
		reg(0x28, (rnd() & 0xf0) | (c < 3 ? c : c + 1));
	} else if (k < 88)	/* DAC enable */
		reg(0x2b, rnd() & 0x80);
	else			/* DAC data */
		reg(0x2a, rnd());
}

int main(int argc, char **argv)
{
	unsigned int seeds = 40, first = 1, samples = 200000, rate = 32000;
	static int32_t buf[2 * 1024];
	uint64_t total = 1469598103934665603ULL;

	for (int i = 1; i < argc; i++) {
		if (!strncmp(argv[i], "--seeds=", 8))
			seeds = (unsigned int)strtoul(argv[i] + 8, NULL, 10);
		else if (!strncmp(argv[i], "--first=", 8))
			first = (unsigned int)strtoul(argv[i] + 8, NULL, 10);
		else if (!strncmp(argv[i], "--samples=", 10))
			samples = (unsigned int)strtoul(argv[i] + 10, NULL, 10);
		else if (!strncmp(argv[i], "--rate=", 7))
			rate = (unsigned int)strtoul(argv[i] + 7, NULL, 10);
		else {
			fprintf(stderr, "usage: %s [--seeds=N] [--first=S] [--samples=N] [--rate=R]\n", argv[0]);
			return 2;
		}
	}
	for (unsigned int s = first; s < first + seeds; s++) {
		uint64_t h = 1469598103934665603ULL;
		unsigned long nonzero = 0, done = 0;
		/* seed 1, 5, 9..: SSG-EG on and DAC; 2, 6..: SSG-EG only; 3..: DAC
		 * only; 4..: neither (ST_SSG 1, ST_DAC 2) */
		int flags = (s % 4 == 1) ? 3 : (s % 4 == 2) ? 1 : (s % 4 == 3) ? 2 : 0;
		int stereo_mode = s % 3;	/* 0 mono, 1 stereo, 2 mixed */

		rng = 0x9e3779b9u * s + 1;
		YM2612Init_(7670453, (int)rate, flags);
		YM2612ResetChip_();
		/* start with sound: all channels centre, a simple patch keyed on */
		for (unsigned int c = 0; c < 6; c++) {
			unsigned int p = c < 3 ? 0 : 0x100, cc = c % 3;
			reg(p | (0xb4 + cc), 0xc0);
			reg(p | (0xb0 + cc), rnd() & 0x3f);
			for (unsigned int sl = 0; sl < 16; sl += 4) {
				reg(p | (0x30 + sl + cc), rnd());
				reg(p | (0x40 + sl + cc), rnd() & 0x3f);
				reg(p | (0x50 + sl + cc), 0x1f);
				reg(p | (0x60 + sl + cc), rnd() & 0x9f);
				reg(p | (0x70 + sl + cc), rnd() & 0x1f);
				reg(p | (0x80 + sl + cc), rnd());
			}
			reg(p | (0xa4 + cc), 0x22);
			reg(p | (0xa0 + cc), 0x69);
			reg(0x28, 0xf0 | (c < 3 ? c : c + 1));
		}
		while (done < samples) {
			unsigned int n = 1 + rnd() % 600, w = rnd() % 6;
			int stereo = stereo_mode == 2 ? (int)(rnd() & 1) : stereo_mode;
			if (n > samples - done)
				n = samples - done;
			while (w--)
				random_write();
			memset(buf, 0, sizeof buf);
			YM2612UpdateOne_(buf, (int)n, stereo, 1);
			for (unsigned int i = 0; i < n << stereo; i++) {
				uint32_t v = (uint32_t)buf[i];
				nonzero += v != 0;
				h = (h ^ v) * 0x100000001b3ULL;
			}
			done += n;
		}
		printf("seed=%u flags=%d stereo_mode=%d rate=%u samples=%lu nonzero=%lu hash=%016llx\n",
		       s, flags, stereo_mode, rate, done, nonzero, (unsigned long long)h);
		total = (total ^ h) * 0x100000001b3ULL;
	}
	printf("total hash=%016llx\n", (unsigned long long)total);
	return 0;
}
