/* SPDX-License-Identifier: MIT
 *
 * sound.c: the sound side, fast.  It does the same as apu.c and dsp.c, bit for bit and cycle for cycle; test/both.c
 * compares them.  Those two are in here as well, for everything that is rare.
 *
 * Sources: the ones named in apu.c, dsp.c and spc.h.  No source of an emulator was read for it.
 *
 * How it saves time:
 * - Nothing runs until somebody looks: the 65816 at a port, or the end of the picture.
 * - Then the SPC700 runs ahead, up to the end of the picture, until it wants to know what the 65816 has written to
 *   a port.  What it writes to the ports itself waits in said[] until the 65816 has come as far.
 * - The SPC700 does whole instructions (whole()), as long as they only touch plain memory.  Ports, the start-up
 *   program, places the sound chip needs, and rare instructions go through spc.h, one bus access after the other
 *   (exact()).  So does an instruction that is not over yet, if the 65816 could notice.
 * - A loop that waits for a timer or a port changes nothing from one round to the next: it is skipped.
 * - The sound chip is behind the SPC700, up to LAG cycles, and then does many samples, one voice after the other.
 *   Most of what the SPC700 writes to its registers waits in later[] for its turn, so whole samples go on.
 *   place[] says which memory it may still need.  Where samples are, the old value is noted (notes[]) before the
 *   SPC700 writes; elsewhere the chip catches up first, also before the SPC700 reads what the echo writes.
 */
#include <stdint.h>
static uint8_t sample(unsigned a);
#define SAMPLE(A) sample(A)
#include "dsp.c"
#include "apu.c"

#define LAG 2048			/* cycles; 32 are a sample */
#define MANY (LAG / 32)			/* samples in one go */
#define REACH 192			/* so many bytes a voice can get ahead in LAG + 32 cycles, and more */
#define AHEAD 512			/* marked at once */

/* for each 16 bytes of the SPC700's memory */
enum { PORTS = 1,			/* a port, or the start-up program, is in it */
       HEARD = 2,			/* a voice may read it before the sound chip has caught up */
       ECHO = 4,			/* ... and write it */
       TABLE = 8,			/* says where a sample begins that a voice may need */
       CODE = 16,			/* an instruction that begins here may touch a port or the echo */
       RING = 32,			/* the echo reads it, but does not write */
       NOTED = 64 };			/* something in it is in notes[] */
enum { NOT_READ = PORTS | ECHO, NOT_WRITTEN = PORTS | HEARD | ECHO | TABLE | RING };
static uint8_t place[4096];
static uint16_t marked[8];		/* from here on AHEAD bytes are marked for the voice */
static struct { unsigned entry, begins, again; } seen[8];	/* the entry in the table that mark_sample() marked last */
static uint8_t careful;			/* the echo writes over what a voice needs: one sample after the other */
static uint8_t everywhere;		/* ... and where samples begin: all memory is marked */

static uint32_t target;			/* so far the SPC700 may go; sn.apu.clock says where it is */
static uint32_t heard;			/* so far the sound chip has come */
static uint32_t ticked;			/* and the timers */
static uint32_t counted;		/* not later than this one of them counted for the last time */

static uint32_t changed;		/* since the last look at a loop: memory, a port, or what a port gave */
static uint32_t loop[3], loop_clock, loop_tries;	/* registers and time at that look; how often they were others since */
static uint32_t quiet;			/* until then nothing happens that the 65816 could see */

/* ---------------------------------------------------------------- the sound chip */

static struct { int16_t by[4]; } weights[256];	/* the four numbers for one place together */
static int16_t sums[MANY][4];		/* left, right, the same for the echo */
static int echo_in;			/* 0: so far all voices that are heard have an echo, so that the sums are the same */
static int16_t outs[MANY], noises[MANY];

static void mark(unsigned from, unsigned n, unsigned what)
{
	for (unsigned i = from >> 4; i <= (from + n - 1) >> 4; i++) {
		uint8_t *p = &place[i & 4095];

		if (*p & ECHO && what & (HEARD | TABLE))
			careful |= (uint8_t)what;
		*p |= (uint8_t)what;
	}
}
static void mark_sample(int n, unsigned number)	/* the voice has it, or will have it soon */
{
	unsigned entry = sn.dsp.reg[DIR] * 256u + number * 4u, begins = word(entry), again = word(entry + 2);

	if (seen[n].entry == entry && seen[n].begins == begins && seen[n].again == again)
		return;				/* all of it is marked */
	seen[n].entry = entry;
	seen[n].begins = begins;
	seen[n].again = again;
	mark(entry, 4, TABLE);
	mark(begins, REACH, HEARD);
	mark(again, REACH, HEARD);
	if (careful & TABLE && !everywhere) {		/* the echo writes in that entry: samples could begin anywhere */
		everywhere = 1;
		for (int i = 0; i < 4096; i++)
			place[i] |= HEARD;
	}
}
static void mark_voice(int n)
{
	mark_sample(n, sn.dsp.reg[n * 16 + SRCN]);
	if (marked[n] != sn.dsp.v[n].block) {
		marked[n] = sn.dsp.v[n].block;
		mark(marked[n], AHEAD, HEARD);
	}
}
static void mark_echo(unsigned esa)
{
	unsigned size = (sn.dsp.reg[EDL] & 15u) << 9;
	int writes = !(sn.dsp.reg[FLG] & 0x20);

	if (size < sn.dsp.echo_size)
		size = sn.dsp.echo_size;
	if (size < sn.dsp.echo_at + 1u)
		size = sn.dsp.echo_at + 1u;
	if (writes) {
		mark(esa * 256, size * 4, ECHO | CODE);
		mark(esa * 256 + 65520, 1, CODE);	/* one that begins before it may end in it */
	} else
		mark(esa * 256, size * 4, RING);
}
static void mark_all(void)
{
	memset(place, 0, sizeof(place));
	memset(seen, 255, sizeof(seen));
	careful = everywhere = 0;
	mark_echo(sn.dsp.esa);
	if (sn.dsp.reg[ESA] != sn.dsp.esa)
		mark_echo(sn.dsp.reg[ESA]);
	for (int n = 0; n < 8; n++) {
		marked[n] = (uint16_t)~sn.dsp.v[n].block;
		mark_voice(n);
	}
	place[0x00f] |= PORTS | CODE;
	place[0x00e] |= CODE;
	place[0xfff] |= CODE;
	if (sn.apu.control & 0x80) {
		place[0xffb] |= CODE;
		for (int i = 0xffc; i < 0x1000; i++)
			place[i] |= PORTS | CODE;
	}
}

/* What the SPC700 wrote over, while the chip was behind: the byte, what was there, and in which cycle.  Each cycle of
 * the chip up to that one still sees the old byte. */
static struct { uint16_t a; uint8_t was; uint32_t cycle; } notes[128];
static unsigned noted;
static uint32_t now;			/* the cycle of the chip that reads */

static void dsp_to(uint32_t clock);
static void note(unsigned a, uint32_t cycle)
{
	if (noted == sizeof(notes) / sizeof(notes[0])) {
		dsp_to(cycle + 1);
		return;
	}
	notes[noted].a = (uint16_t)a;
	notes[noted].was = sn.apu.ram[a];
	notes[noted++].cycle = cycle;
	place[a >> 4] |= NOTED;
}
static uint8_t sample(unsigned a)
{
	a &= 0xffff;
	if (place[a >> 4] & NOTED)
		for (unsigned i = 0; i < noted; i++)
			if (notes[i].a == a && (int32_t)(notes[i].cycle - now) >= 0)
				return notes[i].was;
	return sn.apu.ram[a];
}

/* As decode(), but if the sample ends here it only says so: this comes behind the envelope. */
static int decode_fast(voice_t *v, int n, unsigned i)	/* i: of the samples in this go */
{
	const uint8_t *ram = sn.apu.ram;
	unsigned at = v->block + 1u + v->part * 2u;
	int head = ram[v->block], old = v->s[7], older = v->s[6], ends = 0, shift;
	uint32_t two = (uint32_t)ram[at & 0xffff] << 24 | (uint32_t)ram[(at + 1) & 0xffff] << 16;

	if (noted) {
		now = heard + 32 * i + 3 * (unsigned)n;
		head = sample(v->block);
		two = (uint32_t)sample(at) << 24 | (uint32_t)sample(at + 1) << 16;
	}
	shift = head >> 4;
	if (head & 1 && !v->part) {
		sn.dsp.reg[ENDX] |= (uint8_t)(1 << n);
		ends = !(head & 2);
	}
	if (shift > 12) {			/* only the signs count: -1 or 0 */
		two = (two >> 3 & 0x11110000) * 15;
		shift = 12;
	}
	memcpy(v->s, v->s + 4, 4 * sizeof(v->s[0]));
#define FOUR(FILTER) \
	for (i = 4; i < 8; i++) { \
		int s = ((int32_t)two >> 28) * (1 << shift) >> 1; \
		two <<= 4; \
		FILTER; \
		s = (int16_t)((uint32_t)clamp16(s) << 1) >> 1; \
		v->s[i] = (int16_t)s; \
		older = old; \
		old = s; \
	}
	switch (head >> 2 & 3) {
	case 0: FOUR((void)0) break;
	case 1: FOUR(s += old + (-old >> 4)) break;
	case 2: FOUR(s += old * 2 + (old * -3 >> 5) - older + (older >> 4)) break;
	default: FOUR(s += old * 2 + (old * -13 >> 6) - older + (older * 3 >> 4)) break;
	}
#undef FOUR
	if (++v->part == 4) {
		v->part = 0;
		v->block = (uint16_t)(v->block + 9);
		if (head & 1)
			v->block = begins_at(n, 2);
	}
	return ends;
}

/* So many samples, this one with them, until envelope() has something to do after one; tick: of this one */
#define NEVER 0x40000000
static int envelope_waits(const voice_t *v, const uint8_t *r, unsigned tick)
{
	int rate, gain = r[GAIN], level = v->level;

	if (v->phase == RELEASE)
		return level ? 1 : NEVER;
	if (v->phase == ATTACK && level >= 0x7e0)
		return 1;
	if (v->phase == DECAY && level <= (((r[ADSR1] & 0x80 ? r[ADSR2] : gain) >> 5) + 1) * 0x100)
		return 1;
	if (r[ADSR1] & 0x80)
		rate = v->phase == ATTACK ? (r[ADSR1] & 15) * 2 + 1 : v->phase == DECAY ? (r[ADSR1] >> 4 & 7) * 2 + 16 : r[ADSR2] & 31;
	else if (gain & 0x80)
		rate = gain & 31;
	else
		return level == gain * 16 && v->bent == level ? NEVER : 1;
	if (!rate)
		return NEVER;
	tick %= every[rate];
	return tick ? (int)(every[rate] - tick) + 1 : 1;
}

/* one voice, many samples; keep: the next one is shaken by it */
static void voice_block(int n, int many, int keep)
{
	voice_t *v = &sn.dsp.v[n];
	uint8_t *r = &sn.dsp.reg[n * 16], bit = (uint8_t)(1 << n);
	int left = (int8_t)r[VOLL], right = (int8_t)r[VOLR], echo = sn.dsp.reg[EON] & bit;
	int noise = sn.dsp.reg[NON] & bit, shaken = n && sn.dsp.reg[PMON] & bit;
	int step = (r[PITCHH] & 0x3f) << 8 | r[PITCHL], at, out = 0, i = 0, waits;

	if (sn.dsp.reg[FLG] & 0x80) {
		v->phase = RELEASE;
		v->level = 0;
	}
	for (; v->start && i < many; i++) {
		v->start--;
		now = heard + 32u * (unsigned)i + 3u * (unsigned)n;
		if (v->start == 4) {
			v->block = begins_at(n, 0);
			v->part = 0;
			v->at = 0;
		} else if (v->start < 2)
			decode(v, n);
		if (keep)
			outs[i] = 0;
	}
	at = v->at;
	waits = i < many ? envelope_waits(v, r, sn.dsp.tick + (unsigned)i) : 0;
	if (!(sn.dsp.reg[FLG] & 0x20) && !echo_in && !echo && (v->level || v->phase != RELEASE)) {
		echo_in = 2;			/* the first one without echo: from here on two sums */
		for (int k = 0; k < many; k++)
			memcpy(sums[k] + 2, sums[k], 4);
	}
	echo = echo && echo_in;
	while (i < many) {
		int m = waits, level = v->level, less = 0, end, from = i, ends = 0;

		if (v->phase == RELEASE && level > 8) {		/* each sample is 8 lower */
			less = 8;
			m = (level - 1) >> 3;
		}
		if (m > many - i)
			m = many - i;
		end = i + m;
		if (!level && !shaken) {			/* nothing to hear, but the sample goes on */
			if (keep)
				memset(outs + i, 0, (size_t)m * sizeof(outs[0]));
			for (; i < end; i++)
				if ((at += step) >= 0x4000) {
					at &= 0x3fff;
					if (decode_fast(v, n, (unsigned)i)) {
						ends = 1;
						i++;
						break;
					}
				}
			out = 0;
		} else if (!noise && !shaken && !keep) {	/* the usual voice */
			for (int16_t *sum = sums[i]; i < end; i++, sum += 4) {
				const int16_t *s = (const int16_t *)((const uint8_t *)v->s + (at >> 11 & 6));
				const int16_t *w = weights[at >> 4 & 255].by;
				int t = (w[0] * s[0] >> 10) + (w[1] * s[1] >> 10) + (w[2] * s[2] >> 10), l;

				out = clamp16((int16_t)t + (w[3] * s[3] >> 10)) >> 1;
				out = out * level >> 11;
				level -= less;
				l = out * left >> 6;
				t = out * right >> 6;
				sum[0] = (int16_t)clamp16(sum[0] + l);
				sum[1] = (int16_t)clamp16(sum[1] + t);
				if (echo) {
					sum[2] = (int16_t)clamp16(sum[2] + l);
					sum[3] = (int16_t)clamp16(sum[3] + t);
				}
				if ((at += step) >= 0x4000) {
					at &= 0x3fff;
					if (decode_fast(v, n, (unsigned)i)) {
						ends = 1;
						i++;
						break;
					}
				}
			}
		} else
			for (int16_t *sum = sums[i]; i < end; i++, sum += 4) {
				int go = step, l, t;

				if (shaken) {
					go = step * ((outs[i] >> 4) + 0x400) >> 10;
					if (go > 0x3fff)	/* four samples are the most */
						go = 0x3fff;
				}
				v->at = (uint16_t)at;
				out = noise ? noises[i] : between(v);
				out = out * level >> 11;
				level -= less;
				outs[i] = (int16_t)out;
				l = out * left >> 6;
				t = out * right >> 6;
				sum[0] = (int16_t)clamp16(sum[0] + l);
				sum[1] = (int16_t)clamp16(sum[1] + t);
				if (echo) {
					sum[2] = (int16_t)clamp16(sum[2] + l);
					sum[3] = (int16_t)clamp16(sum[3] + t);
				}
				if ((at += go) >= 0x4000) {
					at &= 0x3fff;
					if (decode_fast(v, n, (unsigned)i)) {
						ends = 1;
						i++;
						break;
					}
				}
			}
		v->level = (int16_t)level;
		if (!less && !(waits -= i - from))
			envelope(v, r, sn.dsp.tick + (unsigned)i - 1);
		if (ends) {
			v->phase = RELEASE;
			v->level = 0;
		}
		if (i < many && (less || !waits || ends))
			waits = envelope_waits(v, r, sn.dsp.tick + (unsigned)i);
	}
	v->at = (uint16_t)at;
	v->out = (int16_t)out;
	r[ENVX] = (uint8_t)(v->level >> 4);
	r[OUTX] = (uint8_t)(out >> 7);
}

/* echo and volume, for all samples in sums[] */
static void mix_block(int many)
{
	static int16_t old[2][MANY + 8];
	int left = (int8_t)sn.dsp.reg[MVOLL], right = (int8_t)sn.dsp.reg[MVOLL + 16];
	int wet_left = (int8_t)sn.dsp.reg[EVOLL], wet_right = (int8_t)sn.dsp.reg[EVOLL + 16];
	int back = (int8_t)sn.dsp.reg[EFB], writes = !(sn.dsp.reg[FLG] & 0x20), all, first = 0, taps = 0;
	int heard_left = sn.dsp.heard[0], heard_right = sn.dsp.heard[1];
	int out = SOUND_MOST - (int)snes_sounds;	/* so many samples can be given out */
	unsigned ring = sn.dsp.esa * 256u, next = sn.dsp.echo_at, size = sn.dsp.echo_size;
	const int16_t *sum = sums[0];
	int16_t *to = snes_sound[snes_sounds];
	int by[8];

	for (int i = 0; i < 8; i++) {
		by[i] = (int8_t)sn.dsp.reg[FIR + 16 * i];
		if (by[i])
			taps = i + 1;
		old[0][i] = sn.dsp.fir[0][(sn.dsp.fir_at + i) & 7];
		old[1][i] = sn.dsp.fir[1][(sn.dsp.fir_at + i) & 7];
	}
	/* does anybody hear what the filter gives, or does it go back?  If not, only what the next ones need */
	all = wet_left || wet_right || (writes && back);
	if (!all && !writes)
		first = many - 8;
	for (int i = 0; i < many; i++, sum += 4, to += 2) {
		int16_t *is = &old[0][i + 1], *beside = is + (MANY + 8);	/* the oldest of the eight, left and right */

		if (i >= first) {
			uint8_t *p = &sn.apu.ram[(ring + next * 4) & 0xffff];

			is[7] = (int16_t)((int16_t)(p[0] | p[1] << 8) >> 1);
			beside[7] = (int16_t)((int16_t)(p[2] | p[3] << 8) >> 1);
			if (all || i == many - 1) {
				if (taps < 2) {			/* many games: only the oldest */
					heard_left = (int16_t)(is[0] * by[0] >> 6) & ~1;
					heard_right = (int16_t)(beside[0] * by[0] >> 6) & ~1;
				} else {
#define SEVEN(s) (int16_t)((s[0] * by[0] >> 6) + (s[1] * by[1] >> 6) + (s[2] * by[2] >> 6) + (s[3] * by[3] >> 6) + \
		(s[4] * by[4] >> 6) + (s[5] * by[5] >> 6) + (s[6] * by[6] >> 6))
					heard_left = clamp16(SEVEN(is) + (is[7] * by[7] >> 6)) & ~1;
					heard_right = clamp16(SEVEN(beside) + (beside[7] * by[7] >> 6)) & ~1;
#undef SEVEN
				}
			}
			if (writes) {
				int l = clamp16(sum[echo_in] + (int16_t)(heard_left * back >> 7)) & ~1;
				int r = clamp16(sum[echo_in + 1] + (int16_t)(heard_right * back >> 7)) & ~1;

				p[0] = (uint8_t)l;
				p[1] = (uint8_t)(l >> 8);
				p[2] = (uint8_t)r;
				p[3] = (uint8_t)(r >> 8);
			}
		}
		if (i < out) {
			to[0] = (int16_t)clamp16((int16_t)(sum[0] * left >> 7) + (int16_t)(heard_left * wet_left >> 7));
			to[1] = (int16_t)clamp16((int16_t)(sum[1] * right >> 7) + (int16_t)(heard_right * wet_right >> 7));
		}
		if (!next)			/* as echo_next() */
			size = (sn.dsp.reg[EDL] & 15u) << 9;
		if (++next >= size)
			next = 0;
		ring = sn.dsp.reg[ESA] * 256u;
	}
	sn.dsp.half_out = (int16_t)(sn.dsp.reg[FLG] & 0x40 ? 0 : clamp16((int16_t)(sum[-4] * left >> 7) + (int16_t)(heard_left * wet_left >> 7)));
	if (out > many)
		out = many;
	if (sn.dsp.reg[FLG] & 0x40)
		memset(snes_sound[snes_sounds], 0, (size_t)out * sizeof(snes_sound[0]));
	snes_sounds += (unsigned)out;
	sn.dsp.heard[0] = heard_left;
	sn.dsp.heard[1] = heard_right;
	sn.dsp.esa = sn.dsp.reg[ESA];
	sn.dsp.echo_at = (uint16_t)next;
	sn.dsp.echo_size = (uint16_t)size;
	sn.dsp.fir_at = (uint8_t)((sn.dsp.fir_at + many) & 7);
	for (int i = 0; i < 8; i++) {
		sn.dsp.fir[0][(sn.dsp.fir_at + i) & 7] = old[0][many + i];
		sn.dsp.fir[1][(sn.dsp.fir_at + i) & 7] = old[1][many + i];
	}
}

/* whole samples; gives back how many it did */
static int dsp_block(int many)
{
	int soon = sn.dsp.kon, rate = sn.dsp.reg[FLG] & 31;

	for (int n = 0; n < 8; n++)
		soon |= sn.dsp.reg[KOFF] & 1 << n && sn.dsp.v[n].phase != RELEASE;
	if (soon && many > 2 - (sn.dsp.half ^ 1))	/* until KON and KOFF are looked at */
		many = 2 - (sn.dsp.half ^ 1);
	memset(sums, 0, (size_t)many * sizeof(sums[0]));
	echo_in = sn.dsp.reg[EON] ? 0 : 2;

	if (rate || sn.dsp.reg[NON]) {
		unsigned tick = sn.dsp.tick, to = rate ? every[rate] - tick % every[rate] : NEVER;

		for (int i = 0; i < many; i++) {
			noises[i] = sn.dsp.noise;
			if (!--to) {
				to = every[rate];
				sn.dsp.noise = (int16_t)next_noise(sn.dsp.noise);
			}
		}
	}
	for (int n = 0; n < 8; n++)
		voice_block(n, many, sn.dsp.reg[PMON] & 2 << n);
	mix_block(many);
	sn.dsp.tick = (uint16_t)((sn.dsp.tick + (unsigned)many) % 30720);
	sn.dsp.half ^= many & 1;
	if (sn.dsp.half)
		keys();
	return many;
}

/* What the SPC700 has written to registers of the chip, while the chip was behind: it counts from that cycle on.  Most of
 * them are looked at in one cycle of a sample only, so the change can wait for the end of the sample, or be made at its
 * begin, and whole samples can go on. */
static struct { uint32_t cycle; uint8_t reg, v; } later[64];
static unsigned later_first, later_end;
enum { AT_ONCE = 32 };			/* a register for which the chip has to catch up */
/* the first or the last cycle of a sample in which the chip looks at the register: see dsp_at() */
static unsigned looks(unsigned reg, int last)
{
	static const uint8_t c[8] = { 28, 29, 28, 29, 31, 31, AT_ONCE, AT_ONCE };	/* volumes, KON KOFF, FLG ENDX */

	switch (reg & 15) {
	case ENVX: case OUTX: return AT_ONCE;
	case 10: case 11: case 14: return 31;		/* nobody looks */
	case 12: return c[reg >> 4];
	case 13:
		switch (reg) {
		case EFB: return last ? 31 : 30;
		case PMON: case NON: case EON: return last ? 21 : 0;
		case DIR: case ESA: case EDL: return AT_ONCE;
		default: return 31;
		}
	case FIR: return last ? 25 : 23;
	default: return (reg >> 4) * 3;
	}
}
static void do_later(uint32_t clock)		/* what was written up to this cycle */
{
	while (later_first != later_end && (int32_t)(later[later_first].cycle - clock) <= 0) {
		dsp_write(later[later_first].reg, later[later_first].v);
		later_first++;
	}
	if (later_first == later_end)
		later_first = later_end = 0;
}
/* A sample begins, and something is written before its end: it is made at the begin if the chip has not looked before that
 * cycle, or else at the end.  Gives 0 if that cannot be */
static int later_fits(void)
{
	unsigned i, to = later_first;

	for (i = later_first; i != later_end && later[i].cycle - heard < 32; i++) {
		unsigned t = later[i].cycle - heard;

		if (t > looks(later[i].reg, 0) && t <= looks(later[i].reg, 1))
			return 0;
	}
	for (i = later_first; i != later_end && later[i].cycle - heard < 32; i++) {
		if (later[i].cycle - heard <= looks(later[i].reg, 0))
			dsp_write(later[i].reg, later[i].v);
		else {
			later[to].reg = later[i].reg;
			later[to].v = later[i].v;
			later[to++].cycle = heard + 32;
		}
	}
	for (; i != later_end; i++)
		later[to++] = later[i];
	later_end = to;
	return 1;
}
static void mark_table(void)			/* something in it is new */
{
	for (int n = 0; n < 8; n++)
		mark_voice(n);
	for (unsigned i = later_first; i != later_end; i++)
		if ((later[i].reg & 15) == SRCN)
			mark_sample(later[i].reg >> 4, later[i].v);
}
/* all cycles before this one */
static void dsp_to(uint32_t clock)
{
	if (heard == clock) {
		do_later(clock);
		return;
	}
	while (heard != clock) {
		unsigned t = heard & 31;
		uint32_t left = clock - heard;

		if (!t && left >= 32 && (later_first == later_end || later[later_first].cycle - heard >= 32 || later_fits())) {
			int many = left >= LAG ? MANY : (int)(left >> 5);

			if (later_first != later_end && (int)((later[later_first].cycle - heard) >> 5) < many)
				many = (int)((later[later_first].cycle - heard) >> 5);
			heard += 32u * (unsigned)dsp_block(careful ? 1 : many);
		} else {
			static const uint8_t next[32] = {	/* the next cycle with something in it */
				3, 3, 3, 6, 6, 6, 9, 9, 9, 12, 12, 12, 15, 15, 15, 18, 18, 18, 21, 21, 21, 23, 23, 25, 25, 28, 28, 28, 29, 30, 31, 32
			};
			uint32_t some = next[t] - t;

			do_later(heard);
			if (later_first != later_end && later[later_first].cycle - heard < some)
				some = later[later_first].cycle - heard;
			now = heard;
			dsp_at(t);
			heard += some < left ? some : left;
		}
	}
	do_later(clock);
	noted = 0;
	for (int n = 0; n < 8; n++)
		if ((uint16_t)(sn.dsp.v[n].block - marked[n]) > AHEAD - REACH) {
			marked[n] = sn.dsp.v[n].block;
			mark(marked[n], AHEAD, HEARD);
		}
}
static int own(unsigned reg) { return (reg & 14) == ENVX || reg == ENDX; }	/* does the chip write it itself? */
static int nothing_new(uint8_t v)	/* written to F3 */
{
	unsigned reg = sn.apu.dsp_at;

	return reg >= 0x80 || (later_first == later_end && sn.dsp.reg[reg] == v && reg != KON && !own(reg));
}
static void dsp_port(uint32_t clock, uint8_t v)
{
	unsigned reg = sn.apu.dsp_at;
	uint8_t was;

	if (nothing_new(v))
		return;
	changed = 1;
	if (looks(reg, 0) != AT_ONCE) {
		if (later_end == sizeof(later) / sizeof(later[0]))
			dsp_to(clock);
		if ((reg & 15) == SRCN)
			mark_sample((int)(reg >> 4), v);
		later[later_end].cycle = clock;
		later[later_end].reg = (uint8_t)reg;
		later[later_end++].v = v;
		return;
	}
	dsp_to(clock);
	was = sn.dsp.reg[reg];
	dsp_write(reg, v);
	if (reg == DIR || reg == ESA || reg == EDL || (reg == FLG && (was ^ v) & 0x20))
		mark_all();
}

/* ---------------------------------------------------------------- the timers */

/* cycles in between with these lower bits: 1 */
static uint32_t steps(uint32_t from, uint32_t to, int bits)
{
	uint32_t round = (1u << bits) - 2;

	return (((to + round) >> bits) - ((from + round) >> bits)) & 0xffffffff >> bits;
}
/* so many steps until a timer counts one more */
static uint32_t steps_left(int i) { return (uint8_t)(sn.apu.div[i] - sn.apu.count[i] - 1) + 1u; }
static void timers_to(uint32_t clock)
{
	for (int i = 0; i < 3; i++)
		if (sn.apu.control & 1 << i) {
			uint32_t n = steps(ticked, clock, i == 2 ? 4 : 7), left = steps_left(i);

			if (n >= left) {
				uint32_t all = sn.apu.div[i] ? sn.apu.div[i] : 256;

				n -= left;
				sn.apu.count[i] = 0;
				sn.apu.timer[i] = (uint8_t)((sn.apu.timer[i] + 1 + n / all) & 15);
				n %= all;
				counted = clock;
			}
			sn.apu.count[i] = (uint8_t)(sn.apu.count[i] + n);
		}
	ticked = clock;
}
/* the cycle in which the next timer counts one more; now, if one may have done so since the other time */
static uint32_t timers_next(uint32_t clock, uint32_t since)
{
	uint32_t next = 1u << 30;

	timers_to(clock);
	if ((int32_t)(counted - since) > 0)
		return clock;
	for (int i = 0; i < 3; i++)
		if (sn.apu.control & 1 << i) {
			uint32_t bits = i == 2 ? 4 : 7, t = ((1 - clock) & ((1u << bits) - 1)) + ((steps_left(i) - 1) << bits);

			if (t < next)
				next = t;
		}
	return clock + next;
}

/* ---------------------------------------------------------------- the SPC700, one cycle after the other */

/* What the SPC700 has written to its ports, and in which cycle.  sn.apu.out is what the 65816 sees in cycle target. */
static struct { uint32_t cycle; uint8_t port, v; } said[32];
static unsigned said_first, said_end;
static uint8_t newest[4];
static uint32_t listening;		/* the 65816 only waits until it hears something: apu_silent() */
static uint32_t asked;			/* since the last look at a loop: what the 65816 has written */

static void hear(void)			/* what was said before target */
{
	while (said_first != said_end && (int32_t)(said[said_first % 32].cycle - target) < 0) {
		sn.apu.out[said[said_first % 32].port] = said[said_first % 32].v;
		said_first++;
	}
}
static int say(unsigned port, uint8_t v, uint32_t cycle)	/* 0: there is no room */
{
	if (newest[port] == v)
		return 1;
	if (said_end - said_first == 32)
		hear();
	if (said_end - said_first == 32)
		return 0;
	said[said_end % 32].cycle = cycle;
	said[said_end % 32].port = (uint8_t)port;
	said[said_end++ % 32].v = newest[port] = v;
	if (listening && (int32_t)(cycle - target) < 0)
		target = cycle;			/* from then on it may write */
	changed = 1;
	return 1;
}

static uint8_t bus(int kind, uint16_t a, uint8_t v)
{
	uint8_t got = 0, what = place[a >> 4], was;
	unsigned port = a - 0xf0u;

	if (cycle < sn.apu.cycle)			/* over since the last time */
		return sn.apu.got[cycle++];
	if (sn.apu.clock == until)
		longjmp(enough, 1);
	sn.apu.clock++;
	if (kind == READ) {
		if (!(what & NOT_READ))
			got = sn.apu.ram[a];
		else if (a >= 0xffc0 && sn.apu.control & 0x80)
			got = start[a - 0xffc0];
		else if (port < 16) {
			asked |= port - 4 < 4;
			if (port == 3) {
				if (own(sn.apu.dsp_at & 0x7f) || later_first != later_end) {
					dsp_to(sn.apu.clock);
					changed = 1;
				}
			} else if (port >= 13) {
				timers_to(sn.apu.clock);
				changed |= sn.apu.timer[port - 13];
			}
			got = port_read(port);
		} else {
			dsp_to(sn.apu.clock);
			got = sn.apu.ram[a];
			changed = 1;
		}
	} else if (kind == WRITE) {
		if (what & ECHO || (what & RING && sn.apu.ram[a] != v)) {
			dsp_to(sn.apu.clock);
			changed = 1;
		} else if (what & (HEARD | TABLE) && sn.apu.ram[a] != v)
			note(a, sn.apu.clock - 1);
		changed |= sn.apu.ram[a] ^ v;
		sn.apu.ram[a] = v;
		if (what & TABLE)
			mark_table();
		if (port < 16) {
			if (port == 3)
				dsp_port(sn.apu.clock, v);
			else if (port - 4 < 4)
				say(port - 4, v, sn.apu.clock - 1);
			else {
				changed = 1;
				if (port == 1 || port >= 10)
					timers_to(sn.apu.clock);
				was = sn.apu.control;
				port_write(port, v);
				if ((was ^ sn.apu.control) & 0x80) {
					dsp_to(sn.apu.clock);
					mark_all();
				}
			}
		}
	}
	sn.apu.got[sn.apu.cycle++] = got;
	cycle++;
	return got;
}

/* cycles of an instruction, with the jump if it can jump (counted with spc.h) */
static const uint8_t most[256] = {
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  6,  5,  4,  5,  4,  6,  8,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  6,  5,  2,  2,  4,  6,
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  6,  5,  4,  5,  4,  7,  4,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  6,  5,  2,  2,  3,  8,
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  6,  4,  4,  5,  4,  6,  6,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  4,  5,  2,  2,  4,  3,
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  6,  4,  4,  5,  4,  7,  5,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  5,  5,  2,  2,  3,  6,
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  6,  5,  4,  5,  2,  4,  5,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  5,  5,  2,  2, 12,  5,
	 3,  8,  4,  7,  3,  4,  3,  6,  2,  6,  4,  4,  5,  2,  4,  4,
	 4,  8,  4,  7,  4,  5,  5,  6,  5,  5,  5,  5,  2,  2,  3,  4,
	 3,  8,  4,  7,  4,  5,  4,  7,  2,  5,  6,  4,  5,  2,  4,  9,
	 4,  8,  4,  7,  5,  6,  6,  7,  4,  5,  5,  5,  2,  2,  8,  3,
	 2,  8,  4,  7,  3,  4,  3,  6,  2,  4,  5,  3,  4,  3,  4,  3,
	 4,  8,  4,  7,  4,  5,  5,  6,  3,  4,  5,  4,  2,  2,  6,  3,
};

/* ---------------------------------------------------------------- the SPC700, whole instructions */

/* Bytes that place[] warns of, for whole().  end: the cycle after the one that reads or writes; 0: not known.
 * Gives back the byte, or: EXACT, exact() must do this instruction; WAIT, not before the 65816 has come as far, because
 * it may still write to this port. */
enum { EXACT = -1, WAIT = -2 };
static int32_t get_warned(uint32_t a, uint32_t end)
{
	uint32_t port = a - 0xf0;

	if (port - 8 < 2)			/* games use these two as memory, also for pointers */
		return sn.apu.aux[port - 8];
	if (!end || (a >= 0xffc0 && sn.apu.control & 0x80))
		return EXACT;
	if (port >= 16) {
		dsp_to(end);
		changed = 1;
		return sn.apu.ram[a];
	}
	if (port >= 13) {
		uint32_t v;

		timers_to(end);
		v = sn.apu.timer[port - 13];
		changed |= v;
	} else if (port - 4 < 4) {
		if ((int32_t)(end - target) > 0)
			return WAIT;
		asked = 1;
	} else if (port == 3 && (own(sn.apu.dsp_at & 0x7f) || later_first != later_end)) {
		dsp_to(end);
		changed = 1;
	}
	return port_read(port);
}
/* 0: EXACT; so for the timers, because most stores read first, and that sets them to 0 */
static int put_warned(uint32_t a, uint32_t v, uint32_t end)
{
	uint32_t port = a - 0xf0, what = place[a >> 4];

	if (port < 2 || port - 13 < 3 || (port - 4 < 4 && !say(port - 4, (uint8_t)v, end - 1)))
		return 0;
	if (what & ECHO || (what & RING && sn.apu.ram[a] != v)) {
		dsp_to(end);
		changed = 1;			/* also if it is the same byte: the echo writes there in between */
	}
	if (sn.apu.ram[a] != v) {
		changed = 1;
		if (what & (HEARD | TABLE) && !(what & (ECHO | RING)))
			note(a, end - 1);
		sn.apu.ram[a] = (uint8_t)v;
		if (what & TABLE)
			mark_table();
	}
	if (port == 3)
		dsp_port(end, (uint8_t)v);
	else if (port < 16 && port - 4 >= 4) {
		if (port >= 10)
			timers_to(end);
		else if (port == 2)
			changed |= sn.apu.dsp_at ^ v;
		port_write(port, (uint8_t)v);
	}
	return 1;
}

enum { ALL_DONE, NEXT_IS_RARE, NEXT_WAITS };
/* Runs until the next instruction would end after limit, or is one for exact().  limit may be later than target. */
static int whole(uint32_t limit)
{
	uint8_t *const ram = sn.apu.ram;
	const uint8_t *o;
	uint32_t pc = sn.apu.cpu.pc, a = sn.apu.cpu.a, x = sn.apu.cpu.x, y = sn.apu.cpu.y, s = sn.apu.cpu.s;
	uint32_t p = sn.apu.cpu.p & ~(uint32_t)(SN | SZ | SC), c = sn.apu.cpu.p & SC, page = (p & SP) << 3;
	uint32_t nz = (sn.apu.cpu.p & SZ ? 0u : 1u) | (uint32_t)(sn.apu.cpu.p & SN) << 8;	/* Z: the lower 8 bits are 0; N: bit 7 or 15 */
	uint32_t dirty = 0, op, at, v, w, to, r;
	int32_t left = (int32_t)(limit - sn.apu.clock);
	int why;

/* F8 and F9 are as good as memory everywhere */
#define PLACE(A, WHAT) if (place[(A) >> 4] & (WHAT) && (A) - 0xf8 > 1) goto rare
#define NO_TIMER(A) if ((A) - 0xfd < 3) goto rare
/* it is read and written: put_warned() must not say no any more.  F2, F3, F8 and F9; F4 to F7, if there is room */
#define PLACE_PORT(A) if (place[(A) >> 4] & PORTS && ((A) - 0xf2 > 7 || ((A) > 0xf3 && said_end - said_first > 30))) goto rare
#define NOW (limit - (uint32_t)left)		/* behind the last cycle of the instruction */
/* AFTER: so many cycles of the instruction come after this one */
#define GET_AT(V, A, END) do { \
	uint32_t a_ = (A); \
	if (place[a_ >> 4] & NOT_READ) { \
		int32_t got_ = get_warned(a_, END); \
		if (got_ < 0) { \
			if (got_ == WAIT) \
				goto waits; \
			goto rare; \
		} \
		(V) = (uint32_t)got_; \
	} else \
		(V) = ram[a_]; \
} while (0)
#define GET(V, A, AFTER) GET_AT(V, A, NOW - (AFTER))
#define GET_SOMETIME(V, A) GET_AT(V, A, 0)
#define PUT_AT(A, V, END) do { \
	uint32_t a_ = (A), v_ = (V); \
	if (place[a_ >> 4] & NOT_WRITTEN) { \
		if (!put_warned(a_, v_, END)) \
			goto rare; \
	} else { \
		dirty |= ram[a_] ^ v_; \
		ram[a_] = (uint8_t)v_; \
	} \
} while (0)
#define PUT(A, V) PUT_AT(A, V, NOW)
/* An address in the page; AFTER is for its first byte.  The next byte may still say no, so none of the two may be one that
 * the sound chip or a timer has to be asked for: only memory without the echo, and F4 to F9.  And what comes later must
 * not have to wait for the 65816 when a port was read already. */
#define PAIR(V, O, AFTER) do { \
	uint32_t o_ = (O) & 0xff, l_, h_; \
	if (!page && o_ >= 0xef) { \
		if (o_ - 0xf4 > 5) \
			goto rare; \
		if (o_ != 0xf8 && (int32_t)(NOW - target) > 0) { \
			if ((int32_t)(NOW - (AFTER) - target) > 0) \
				goto waits; \
			goto rare; \
		} \
	} \
	PLACE(page | o_, ECHO); \
	PLACE(page | ((o_ + 1) & 0xff), ECHO); \
	GET(l_, page | o_, AFTER); \
	GET(h_, page | ((o_ + 1) & 0xff), (AFTER) - 1); \
	(V) = l_ | h_ << 8; \
} while (0)
/* the same for YA; so many cycles after the first byte.  Both at once are read only if both can be */
#define PAIR_AT(V, O, AFTER) do { \
	uint32_t o_ = (O), l_, h_; \
	if (!page && o_ >= 0xef && o_ != 0xf8 && (int32_t)(NOW - target) > 0) { \
		if ((int32_t)(NOW - (AFTER) - target) > 0) \
			goto waits; \
		goto rare; \
	} \
	GET(l_, page | o_, AFTER); \
	GET(h_, page | ((o_ + 1) & 0xff), 0); \
	(V) = l_ | h_ << 8; \
} while (0)
#define ABS (o[1] | (uint32_t)o[2] << 8)
#define NEXT(LENGTH) pc += (LENGTH); continue
#define ADD(A, B) do { uint32_t b_ = (B); \
	r = (A) + b_ + c; \
	p = (p & ~(uint32_t)(SH | SV)) | (((A) ^ b_ ^ r) & 0x10) >> 1 | (~((A) ^ b_) & ((A) ^ r) & 0x80) >> 1; \
	c = r >> 8; \
	nz = r &= 0xff; } while (0)
#define COMPARE(A, B) do { uint32_t b_ = (B); c = (A) >= b_; nz = ((A) - b_) & 0xff; } while (0)
/* the eight instructions with A, for one way to say where; case 6 is the store */
#define WITH_A(CODE_, LENGTH, WHERE) \
	case 0x00 | CODE_: WHERE; GET(v, at, 0); nz = a |= v; NEXT(LENGTH); \
	case 0x20 | CODE_: WHERE; GET(v, at, 0); nz = a &= v; NEXT(LENGTH); \
	case 0x40 | CODE_: WHERE; GET(v, at, 0); nz = a ^= v; NEXT(LENGTH); \
	case 0x60 | CODE_: WHERE; GET(v, at, 0); COMPARE(a, v); NEXT(LENGTH); \
	case 0x80 | CODE_: WHERE; GET(v, at, 0); ADD(a, v); a = r; NEXT(LENGTH); \
	case 0xa0 | CODE_: WHERE; GET(v, at, 0); ADD(a, v ^ 0xff); a = r; NEXT(LENGTH); \
	case 0xc0 | CODE_: WHERE; PUT(at, a); NEXT(LENGTH); \
	case 0xe0 | CODE_: WHERE; GET(v, at, 0); nz = a = v; NEXT(LENGTH);
/* a byte in the page with a second one: V, at AT.  What may go wrong comes before what cannot be done again */
#define ON_PAGE(CODE_, LENGTH, SECOND, WHERE) \
	case 0x00 | CODE_: WHERE; SECOND; GET(v, at, 1); PUT(at, v | w); nz = v | w; NEXT(LENGTH); \
	case 0x20 | CODE_: WHERE; SECOND; GET(v, at, 1); PUT(at, v & w); nz = v & w; NEXT(LENGTH); \
	case 0x40 | CODE_: WHERE; SECOND; GET(v, at, 1); PUT(at, v ^ w); nz = v ^ w; NEXT(LENGTH); \
	case 0x60 | CODE_: WHERE; SECOND; GET(v, at, 1); COMPARE(v, w); NEXT(LENGTH); \
	case 0x80 | CODE_: WHERE; SECOND; PLACE_PORT(at); GET(v, at, 1); ADD(v, w); PUT(at, r); NEXT(LENGTH); \
	case 0xa0 | CODE_: WHERE; SECOND; PLACE_PORT(at); GET(v, at, 1); ADD(v, w ^ 0xff); PUT(at, r); NEXT(LENGTH);
#define SHIFTS(CODE_, LENGTH, WHERE, LOAD, STORE) \
	case 0x00 | CODE_: WHERE; LOAD; c = v >> 7; v = v << 1 & 0xff; STORE; nz = v; NEXT(LENGTH); \
	case 0x20 | CODE_: WHERE; LOAD; v = v << 1 | c; c = v >> 8; v &= 0xff; STORE; nz = v; NEXT(LENGTH); \
	case 0x40 | CODE_: WHERE; LOAD; c = v & 1; v >>= 1; STORE; nz = v; NEXT(LENGTH); \
	case 0x60 | CODE_: WHERE; LOAD; v |= c << 8; c = v & 1; v >>= 1; STORE; nz = v; NEXT(LENGTH); \
	case 0x80 | CODE_: WHERE; LOAD; v = (v - 1) & 0xff; STORE; nz = v; NEXT(LENGTH); \
	case 0xa0 | CODE_: WHERE; LOAD; v = (v + 1) & 0xff; STORE; nz = v; NEXT(LENGTH);
#define IN_MEMORY(CODE_, LENGTH, WHERE) SHIFTS(CODE_, LENGTH, WHERE, PLACE_PORT(at); GET(v, at, 1), PUT(at, v))
#define BIT(N) \
	case 0x02 | (N) << 5: at = page | o[1]; NO_TIMER(at); GET(v, at, 1); PUT(at, v | 1u << (N)); NEXT(2); \
	case 0x12 | (N) << 5: at = page | o[1]; NO_TIMER(at); GET(v, at, 1); PUT(at, v & ~(1u << (N))); NEXT(2); \
	case 0x03 | (N) << 5: GET(v, page | o[1], 4); pc += 3; if (v >> (N) & 1) { at = o[2]; goto jump; } left += 2; continue; \
	case 0x13 | (N) << 5: GET(v, page | o[1], 4); pc += 3; if (!(v >> (N) & 1)) { at = o[2]; goto jump; } left += 2; continue;
/* one bit of memory and the carry; the upper three bits of the address say which bit */
#define CARRY(CODE_, AFTER, WHAT) \
	case CODE_: w = ABS >> 13; at = ABS & 0x1fff; GET(v, at, AFTER); v = v >> w & 1; WHAT; NEXT(3);
#define JUMP_IF(CODE_, YES) case CODE_: pc += 2; if (YES) { at = o[1]; goto jump; } left += 2; continue;

	if (sn.apu.cpu.stopped) {		/* rounds of two cycles */
		if (place[pc >> 4] & CODE || left < 2)
			return NEXT_IS_RARE;
		sn.apu.clock += (uint32_t)left & ~1u;
		return ALL_DONE;
	}
	for (;;) {
		o = ram + pc;
		if (place[pc >> 4] & CODE) {
			if (pc < 0xffc0 || pc >= 0xfffe || !(sn.apu.control & 0x80)) {
				why = NEXT_IS_RARE;
				break;
			}
			o = start + (pc - 0xffc0);
		}
		op = o[0];
		if ((left -= most[op]) < 0) {
			left += most[op];
			why = ALL_DONE;
			break;
		}
		switch (op) {
		WITH_A(0x04, 2, at = page | o[1])
		WITH_A(0x05, 3, at = ABS)
		WITH_A(0x06, 1, at = page | x)
		WITH_A(0x07, 2, PAIR(at, o[1] + x, op == 0xc7 ? 3 : 2))
		WITH_A(0x14, 2, at = page | ((o[1] + x) & 0xff))
		WITH_A(0x15, 3, at = (ABS + x) & 0xffff)
		WITH_A(0x16, 3, at = (ABS + y) & 0xffff)
		WITH_A(0x17, 2, PAIR(at, o[1], op == 0xd7 ? 4 : 2); at = (at + y) & 0xffff)
		case 0x08: nz = a |= o[1]; NEXT(2);
		case 0x28: nz = a &= o[1]; NEXT(2);
		case 0x48: nz = a ^= o[1]; NEXT(2);
		case 0x68: COMPARE(a, o[1]); NEXT(2);
		case 0x88: ADD(a, o[1]); a = r; NEXT(2);
		case 0xa8: ADD(a, o[1] ^ 0xffu); a = r; NEXT(2);
		case 0xc8: COMPARE(x, o[1]); NEXT(2);
		case 0xe8: nz = a = o[1]; NEXT(2);
		ON_PAGE(0x09, 3, GET(w, page | o[1], 3), at = page | o[2]; PLACE(at, PORTS))
		ON_PAGE(0x18, 3, w = o[1], at = page | o[2]; NO_TIMER(at))
		ON_PAGE(0x19, 1, GET(w, page | y, 2), at = page | x; PLACE(at, PORTS))
		IN_MEMORY(0x0b, 2, at = page | o[1])
		IN_MEMORY(0x0c, 3, at = ABS)
		IN_MEMORY(0x1b, 2, at = page | ((o[1] + x) & 0xff))
		SHIFTS(0x1c, 1, , v = a, a = v)
		CARRY(0x0a, 1, c |= v) CARRY(0x2a, 1, c |= v ^ 1) CARRY(0x4a, 0, c &= v) CARRY(0x6a, 0, c &= v ^ 1)
		CARRY(0x8a, 1, c ^= v) CARRY(0xaa, 0, c = v)
		case 0xca: w = ABS >> 13; at = ABS & 0x1fff; PLACE_PORT(at); GET(v, at, 2); PUT(at, (v & ~(1u << w)) | c << w); NEXT(3);
		case 0xea: w = ABS >> 13; at = ABS & 0x1fff; PLACE_PORT(at); GET(v, at, 1); PUT(at, v ^ 1u << w); NEXT(3);
		case 0x9e:						/* DIV: see sdiv() */
			v = y << 8 | a;
			w = x << 9;
			p = (p & ~(uint32_t)(SH | SV)) | ((x & 15) <= (y & 15) ? SH : 0);
			for (int i = 0; i < 9; i++) {
				v = (v << 1 | v >> 16) & 0x1ffff;
				v ^= v >= w;
				if (v & 1)
					v = (v - w) & 0x1ffff;
			}
			nz = a = v & 0xff;
			y = v >> 9;
			p |= v & 0x100 ? SV : 0;
			NEXT(1);
		BIT(0) BIT(1) BIT(2) BIT(3) BIT(4) BIT(5) BIT(6) BIT(7)

		/* loads and stores of X and Y */
		case 0xcd: nz = x = o[1]; NEXT(2);
		case 0x8d: nz = y = o[1]; NEXT(2);
		case 0xf8: GET(v, page | o[1], 0); nz = x = v; NEXT(2);
		case 0xeb: GET(v, page | o[1], 0); nz = y = v; NEXT(2);
		case 0xf9: GET(v, page | ((o[1] + y) & 0xff), 0); nz = x = v; NEXT(2);
		case 0xfb: GET(v, page | ((o[1] + x) & 0xff), 0); nz = y = v; NEXT(2);
		case 0xe9: GET(v, ABS, 0); nz = x = v; NEXT(3);
		case 0xec: GET(v, ABS, 0); nz = y = v; NEXT(3);
		case 0xd8: PUT(page | o[1], x); NEXT(2);
		case 0xcb: PUT(page | o[1], y); NEXT(2);
		case 0xd9: PUT(page | ((o[1] + y) & 0xff), x); NEXT(2);
		case 0xdb: PUT(page | ((o[1] + x) & 0xff), y); NEXT(2);
		case 0xc9: PUT(ABS, x); NEXT(3);
		case 0xcc: PUT(ABS, y); NEXT(3);
		case 0x8f: PUT(page | o[2], o[1]); NEXT(3);
		case 0xfa: at = page | o[2]; PLACE_PORT(at); if (place[at >> 4] & PORTS) PLACE((uint32_t)(page | o[1]), PORTS); GET(v, page | o[1], 2); PUT(at, v); NEXT(3);
		case 0xaf: PUT(page | x, a); x = (x + 1) & 0xff; NEXT(1);
		case 0xbf: GET(v, page | x, 1); nz = a = v; x = (x + 1) & 0xff; NEXT(1);

		/* between registers */
		case 0x5d: nz = x = a; NEXT(1);
		case 0x7d: nz = a = x; NEXT(1);
		case 0xdd: nz = a = y; NEXT(1);
		case 0xfd: nz = y = a; NEXT(1);
		case 0x9d: nz = x = s; NEXT(1);
		case 0xbd: s = x; NEXT(1);
		case 0x1d: nz = x = (x - 1) & 0xff; NEXT(1);
		case 0x3d: nz = x = (x + 1) & 0xff; NEXT(1);
		case 0xdc: nz = y = (y - 1) & 0xff; NEXT(1);
		case 0xfc: nz = y = (y + 1) & 0xff; NEXT(1);
		case 0x9f: nz = a = (a << 4 | a >> 4) & 0xff; NEXT(1);
		case 0xcf: v = y * a; a = v & 0xff; nz = y = v >> 8; NEXT(1);

		case 0xad: COMPARE(y, o[1]); NEXT(2);
		case 0x7e: GET(v, page | o[1], 0); COMPARE(y, v); NEXT(2);
		case 0x5e: GET(v, ABS, 0); COMPARE(y, v); NEXT(3);
		case 0x3e: GET(v, page | o[1], 0); COMPARE(x, v); NEXT(2);
		case 0x1e: GET(v, ABS, 0); COMPARE(x, v); NEXT(3);

		/* two bytes */
		case 0xba: PAIR_AT(v, o[1], 2); goto pair;
		case 0x7a:
			PAIR_AT(v, o[1], 2);
			c = 0;
			ADD(a, v & 0xff);
			w = r;
			ADD(y, v >> 8);
			v = w | r << 8;
			goto pair;
		case 0x9a:
			PAIR_AT(v, o[1], 2);
			v ^= 0xffff;
			c = 1;
			ADD(a, v & 0xff);
			w = r;
			ADD(y, v >> 8);
			v = w | r << 8;
		pair:
			a = v & 0xff;
			y = v >> 8;
			nz = y | !!a;
			NEXT(2);
		case 0x5a:
			PAIR_AT(v, o[1], 1);
			w = y << 8 | a;
			c = w >= v;
			v = (w - v) & 0xffff;
			nz = v >> 8 | !!(v & 0xff);
			NEXT(2);
		case 0xda:
			at = page | o[1];
			w = page | ((o[1] + 1) & 0xff);
			if (at >= 0xef)
				PLACE_PORT(at);
			PLACE_PORT(w);
			PUT_AT(at, a, NOW - 1);
			PUT(w, y);
			NEXT(2);
		case 0x1a: case 0x3a:
			at = page | o[1];
			w = page | ((o[1] + 1) & 0xff);
			PLACE(at, PORTS | ECHO);
			PLACE(w, PORTS | ECHO);
			GET_SOMETIME(v, at);
			GET_SOMETIME(r, w);
			v = (v | r << 8) + (op == 0x3a ? 1 : 0xffff);
			v &= 0xffff;
			PUT_AT(at, v & 0xff, NOW - 2);
			PUT(w, v >> 8);
			nz = v >> 8 | !!(v & 0xff);
			NEXT(2);

		/* flags */
		case 0x00: NEXT(1);
		case 0x20: p &= ~(uint32_t)SP; page = 0; NEXT(1);
		case 0x40: p |= SP; page = 0x100; NEXT(1);
		case 0x60: c = 0; NEXT(1);
		case 0x80: c = 1; NEXT(1);
		case 0xed: c ^= 1; NEXT(1);
		case 0xe0: p &= ~(uint32_t)(SV | SH); NEXT(1);

		/* the stack */
		case 0x2d: PUT_AT(0x100 | s, a, NOW - 1); s = (s - 1) & 0xff; NEXT(1);
		case 0x4d: PUT_AT(0x100 | s, x, NOW - 1); s = (s - 1) & 0xff; NEXT(1);
		case 0x6d: PUT_AT(0x100 | s, y, NOW - 1); s = (s - 1) & 0xff; NEXT(1);
		case 0x0d: PUT_AT(0x100 | s, p | c | (nz & 0xff ? 0 : SZ) | (nz & 0x8080 ? SN : 0), NOW - 1); s = (s - 1) & 0xff; NEXT(1);
		case 0xae: GET_SOMETIME(v, 0x100 | ((s + 1) & 0xff)); a = v; s = (s + 1) & 0xff; NEXT(1);
		case 0xce: GET_SOMETIME(v, 0x100 | ((s + 1) & 0xff)); x = v; s = (s + 1) & 0xff; NEXT(1);
		case 0xee: GET_SOMETIME(v, 0x100 | ((s + 1) & 0xff)); y = v; s = (s + 1) & 0xff; NEXT(1);
		case 0x8e:
			GET_SOMETIME(v, 0x100 | ((s + 1) & 0xff));
			s = (s + 1) & 0xff;
			p = v & ~(uint32_t)(SN | SZ | SC);
			c = v & SC;
			nz = (v & SZ ? 0 : 1) | (v & SN) << 8;
			page = (p & SP) << 3;
			NEXT(1);

		/* jumps */
		JUMP_IF(0x10, !(nz & 0x8080))
		JUMP_IF(0x30, nz & 0x8080)
		JUMP_IF(0x50, !(p & SV))
		JUMP_IF(0x70, p & SV)
		JUMP_IF(0x90, !c)
		JUMP_IF(0xb0, c)
		JUMP_IF(0xd0, nz & 0xff)
		JUMP_IF(0xf0, !(nz & 0xff))
		case 0x2f: pc += 2; at = o[1]; goto jump;
		case 0x2e: GET(v, page | o[1], 4); pc += 3; if (v != a) { at = o[2]; goto jump; } left += 2; continue;
		case 0xde: GET(v, page | ((o[1] + x) & 0xff), 4); pc += 3; if (v != a) { at = o[2]; goto jump; } left += 2; continue;
		case 0x6e:
			at = page | o[1];
			PLACE_PORT(at);
			GET(v, at, 4);
			v = (v - 1) & 0xff;
			PUT_AT(at, v, NOW - 3);
			pc += 3;
			if (v) { at = o[2]; goto jump; }
			left += 2;
			continue;
		case 0xfe: y = (y - 1) & 0xff; pc += 2; if (y) { at = o[1]; goto jump; } left += 2; continue;
		case 0x5f: to = ABS; goto go;
		case 0x1f:
			at = (ABS + x) & 0xffff;
			GET_SOMETIME(v, at);
			GET_SOMETIME(w, (at + 1) & 0xffff);
			to = v | w << 8;
			goto go;
		case 0x01: case 0x11: case 0x21: case 0x31: case 0x41: case 0x51: case 0x61: case 0x71:
		case 0x81: case 0x91: case 0xa1: case 0xb1: case 0xc1: case 0xd1: case 0xe1: case 0xf1:
			w = 0x100 | ((s - 1) & 0xff);
			at = 0xffde - (op >> 4) * 2;
			GET_SOMETIME(v, at);
			GET_SOMETIME(r, at + 1);
			to = v | r << 8;
			PUT_AT(0x100 | s, (pc + 1) >> 8 & 0xff, NOW - 4);
			PUT_AT(w, (pc + 1) & 0xff, NOW - 3);
			s = (s - 2) & 0xff;
			goto go;
		case 0x3f: case 0x4f:
			w = 0x100 | ((s - 1) & 0xff);
			v = pc + (op == 0x3f ? 3 : 2);
			to = op == 0x3f ? ABS : 0xff00u | o[1];
			PLACE(w, PORTS);
			at = op == 0x3f ? NOW - 2 : NOW - 1;
			PUT_AT(0x100 | s, v >> 8 & 0xff, at - 1);
			PUT_AT(w, v & 0xff, at);
			s = (s - 2) & 0xff;
			goto go;
		case 0x6f:
			GET_SOMETIME(v, 0x100 | ((s + 1) & 0xff));
			GET_SOMETIME(w, 0x100 | ((s + 2) & 0xff));
			s = (s + 2) & 0xff;
			pc = v | w << 8;
			continue;
		default: goto rare;
		}
	jump:						/* at: how far, 8 bits with a sign */
		to = (pc + at - ((at & 0x80) << 1)) & 0xffff;
	go:
		if (to > pc) {
			pc = to;
			continue;
		}
		pc = to;
		/* Backwards: is everything as it was the last time, and nothing was written in between?  Then the same will
		 * happen again and again until a timer counts, or the 65816 writes to a port. */
		v = to | s << 16;
		w = a | x << 8 | y << 16 | (p | c) << 24;
		at = NOW;
		if (dirty | changed)
			;
		else if (v == loop[0] && w == loop[1] && nz == loop[2]) {
			uint32_t round = at - loop_clock, much;

			quiet = timers_next(at, loop_clock);
			much = asked && (int32_t)(target - at) < left ? target - at : (uint32_t)left;
			if ((int32_t)much > 0 && quiet - at < much)
				much = quiet - at;
			if ((int32_t)much > 0 && much >= round) {
				much -= much % round;
				left -= (int32_t)much;
				at += much;
			}
		} else if (++loop_tries < 8)		/* a loop with loops and calls in it: this place may come again */
			continue;
		loop_tries = 0;
		loop[0] = v;
		loop[1] = w;
		loop[2] = nz;
		loop_clock = at;
		dirty = changed = asked = 0;
		continue;
	waits:
		left += most[op];
		why = NEXT_WAITS;
		break;
	rare:
		left += most[op];
		why = NEXT_IS_RARE;
		break;
	}
	sn.apu.clock = NOW;
	sn.apu.cpu.pc = (uint16_t)pc;
	sn.apu.cpu.a = (uint8_t)a;
	sn.apu.cpu.x = (uint8_t)x;
	sn.apu.cpu.y = (uint8_t)y;
	sn.apu.cpu.s = (uint8_t)s;
	sn.apu.cpu.p = (uint8_t)(p | c | (nz & 0xff ? 0 : SZ) | (nz & 0x8080 ? SN : 0));
	changed |= dirty;
	return why;
}

/* one instruction, or as much of it as fits before target */
static void exact(void)
{
	spc_t c = sn.apu.cpu;

	until = target;
	if (target - sn.apu.clock < 12 && setjmp(enough))
		return;
	cycle = 0;
	spc_step(&c);
	sn.apu.cpu = c;
	sn.apu.cycle = 0;
}
/* At least up to target, and further if that makes no difference to anybody.  Then sn.apu.clock can still be before
 * target: in the middle of an instruction (exact()), or of one that waits for a port and is not begun. */
static void run(uint32_t end)
{
	while ((int32_t)(end - sn.apu.clock) > 0) {
		uint32_t limit = end;
		int why = NEXT_IS_RARE;

		if (limit - heard > LAG)
			limit = heard + LAG;
		if (!sn.apu.cycle && limit != sn.apu.clock) {
			why = whole(limit);
			if (why == NEXT_WAITS)
				return;
			/* it does not fit in any more, but may already write to a port before target is over */
			if (why == ALL_DONE && limit == end)
				why = NEXT_IS_RARE;
		}
		if (why == NEXT_IS_RARE) {
			if ((int32_t)(target - sn.apu.clock) <= 0)
				return;
			exact();
		}
		if (sn.apu.clock - heard > LAG - 16)
			dsp_to(sn.apu.clock);
	}
}
static void run_ahead(void)
{
	uint32_t ahead = snes_left() / 21;		/* cycles; it is a little more */

	run(target + ahead);
}

void apu_run(void) { target += passed(); }
void apu_finish(void)
{
	run(target);
	while ((int32_t)(target - sn.apu.clock) > 0)
		exact();
	hear();
	dsp_to(sn.apu.clock);			/* which is target, else snes_left() was wrong */
	timers_to(sn.apu.clock);
	if ((int32_t)(quiet - target) < 0)
		quiet = target;
	if (target - counted > 1u << 30)
		counted = target - (1u << 30);
	memset(sn.apu.got + sn.apu.cycle, 0, sizeof(sn.apu.got) - sn.apu.cycle);
	mark_all();				/* forgets what was marked and is not needed any more */
}
uint8_t apu_read(unsigned port)
{
	apu_run();
	if ((int32_t)(target - sn.apu.clock) > 0 && (int32_t)(quiet - target) < 0)
		run_ahead();
	if (said_first != said_end)
		hear();
	return sn.apu.out[port];
}
void apu_write(unsigned port, uint8_t v)
{
	apu_run();
	if ((int32_t)(target - sn.apu.clock) > 0)
		run_ahead();
	sn.apu.in[port] = v;
	quiet = target;
	changed = 1;
}

/* The 65816 has just read a port, and will only read them again and again until one of them changes, or until so many
 * clocks have passed.  For how many clocks will they surely stay the same?  The SPC700 goes on until it says something. */
uint32_t apu_silent(uint32_t clocks)
{
	uint32_t now = target, end = now + clocks / 21;

	if (said_first == said_end && (int32_t)(end - sn.apu.clock) > 0 && (int32_t)(end - quiet) > 0) {
		target = end;
		listening = 1;
		run(end);
		listening = 0;
		target = now;
	}
	if (said_first != said_end && (int32_t)(said[said_first % 32].cycle - end) < 0)
		end = said[said_first % 32].cycle;
	return end - now < 2 ? 0 : (end - now - 1) * 665 >> 5;	/* 20.78 clocks (PAL) or 20.97 for a cycle, which may have begun */
}

/* everything may be new */
void apu_new(void)
{
	target = heard = ticked = counted = quiet = sn.apu.clock;
	changed = 1;
	said_first = said_end = later_first = later_end = 0;
	memcpy(newest, sn.apu.out, 4);
	for (int i = 0; i < 256; i++) {
		weights[i].by[0] = weight[255 - i];
		weights[i].by[1] = weight[511 - i];
		weights[i].by[2] = weight[256 + i];
		weights[i].by[3] = weight[i];
	}
	mark_all();
}
