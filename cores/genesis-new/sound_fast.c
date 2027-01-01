/* SPDX-License-Identifier: MIT
 *
 * sound_fast.c: the FM chip, the small sound chip and their sum, fast.  It takes the place of fm.c, psg.c and
 * sound.c, gives the same samples and leaves the same bytes in md; test/sound_fast.c compares them.  Those three say
 * how the chips work and name the documents; here is only how the work is saved.
 *
 * While the picture runs, nothing is rendered.
 * - What is written waits in lists with the time at which it counts: one for each FM channel, one for the values of
 *   the sample channel, one for the PSG.  What reaches no channel (the timers, "busy", halves of a pitch) is done at
 *   once.
 * - Reads are answered from that: a timer is one number here, the clock at which it runs over next.
 * - sound_to(), at the end of the picture, renders everything: render().
 * - Behind render() all is in md, and nothing here is needed any more: so a state can be loaded without a word to
 *   this file.  The first who comes after it calls begin().
 *
 * A channel is calculated for the whole picture at once: channel().  It is cut where something is written, where the
 * LFO moves on and where an envelope comes to its next phase; work_out() works out what is another one from there
 * on.  In between sound_run() does all by itself: the samples, with one loop for each way the operators hang together
 * and each set of them that is silent, and the steps of the envelopes.  It is in sound_mips.S, and behind #ifndef
 * SOUND_ASM in C, with one simple loop for all.  An operator that is silent only moves its phase, by a
 * multiplication.  Of a channel that nobody hears only the last two samples are calculated, because its state holds
 * them; S1 with feedback has to run through all.
 *
 * The PSG goes from edge to edge.  Between two edges its value is the same for each sample, and the loop sound_mix()
 * puts it together with the FM channels.  sound_noise() is for the noise when it is faster than the samples.
 *
 * No source of an emulator was read for it.
 */
#include <math.h>
#include <stddef.h>
#include <string.h>
#include "md.h"

#define FM md.fm
#define PSG md.psg
#define RARE __attribute__((cold, noinline))
/* for what is done so rarely that to bring its code into the cache costs more than to run it */
#define SMALL __attribute__((optimize("Os")))
/* x / n for x below 2^32 / n, without a division also in what is SMALL */
#define OVER(x, n) ((uint32_t)((uint64_t)(uint32_t)(x) * (0xffffffffu / (n) + 1) >> 32))
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)

enum { SILENT = 0x3ff, SSG_END = 0x200, BUSY = 32 * 6 * MCLK_68K };
enum { SSG_HOLD = 1, SSG_ALTERNATE = 2, SSG_ATTACK = 4, SSG_ON = 8 };
enum { UNIT = 48, STEP = MCLK_PSG / UNIT, SAMPLE = MCLK_FM / UNIT };	/* of the PSG, as in sound.c */
enum { OFF = 832,			/* from this attenuation on the wave is 0 */
       MOST = SILENT + 127 * 8 + 126,	/* and none is larger than this one: level, volume, LFO */
       LOSS_MOST = 2137,		/* the largest value in the table of the sine */
       POWER_SHIFT = 3, STEP_OF_POWER = 1 << POWER_SHIFT,	/* bytes in power[] for a step of the attenuation */
       RISES = 0x8000,			/* an attack that sound_run() can do */
       BLOCK = 1120,			/* samples in one go: more than a picture has (1062) */
       NEVER = 0x210000,		/* a sample that does not come; as a clock it still fits */
       STANDS = 1 << 30 };		/* an output of the PSG without edges */
#define NEVER_AT ((uint32_t)NEVER * MCLK_FM)

int16_t md_sound[SOUND_MOST][2];
unsigned md_sounds;

/* ---------------------------------------------------------------- what the loops work with */

/* What sound_run() works with; sound_mips.S knows where each of these is.  A sample is named here by the address in
 * t.sum[] that it is added to: AT() */
struct work {
	uint32_t phase[4], step[4];
	uintptr_t power[4];		/* t.power and the attenuation */
	int32_t out[4], before;
	uintptr_t to, stop;		/* from there up to here */
	uint32_t turn;			/* 9 - feedback */
	int32_t mask;			/* -2, without feedback 0 */
	uint32_t twice;			/* 0 or 1: heard on one side or both; MUTE */
	const uint16_t *sine;
	const void *code;		/* the loop: sound_loops[] and sound_code */
	/* The envelopes.  Each turn that has no bit in gaps makes it quieter by inc, or by twice that if it has one
	 * in twice.  Or it is an attack: then limit is 0, base is not, and the power goes down by a part of what it is
	 * above base, up to the step that would end the attack */
	uintptr_t when[4];		/* the sample of the next step */
	struct env {
		uint32_t turn;		/* that one; it counts on for ever */
		uint32_t gaps, twice;	/* the pattern repeats after 8 */
		uint32_t inc;		/* of power */
		uintptr_t limit;	/* a step that comes there is left to look(); 0: all are, without a base */
		uint32_t unit;		/* from turn to turn */
		uintptr_t base;		/* power[] at level -1 */
	} env[4];
	/* only for this file */
	uintptr_t zero;			/* AT(0) */
	uintptr_t placed[4];		/* power[] as it was when op[].level was right */
	uint16_t target[4];		/* the level at which something else begins, 0: always; or RISES */
	fm_channel_t *c;
	const uint32_t *next;		/* the next write */
	unsigned ways;			/* 16 x the algorithm */
	unsigned off;			/* the operators that are silent, as bits */
	unsigned heard;			/* those that are heard, if they are not silent */
	unsigned idle;			/* those that SSG-EG has ended, and whose key is off */
	unsigned am;			/* the volume change of the LFO, as it is now */
	unsigned bend;			/* 32 x how much it changes the pitch + its place, 0 to 31; or 0 */
	int lfo_when;			/* the sample of its next change */
	unsigned lfo_step;		/* its step, */
	unsigned lfo_turn;		/* the samples of each, */
	unsigned lfo_by;		/* steps from change to change: 1 or 4; 0: lfo() has to look at all again */
	unsigned lfo_am;		/* PLACE for the operators whose volume it changes */
	int write_when;			/* the sample of the next write that changes something */
	int csm_when;
	int tick;			/* the first sample in which envelopes move, and the counter then */
	unsigned ticks;
	uint8_t number;			/* of the channel */
	uint8_t mode, dac;		/* bits 6 and 7 of $27; the sample channel has the place of this one */
	uint8_t kc[4];
	uint16_t pitch[4];
	int8_t detune[4];
	uint8_t twice_mul[4];		/* 1 is one half */
};

/* The loops look things up here all the time.  sine[]: the upper half of the sine, 2 x how far it is under the top
 * (256 are a half).  That and 8 x the attenuation is the place in power[], in bytes, where the value of the wave is.
 * The lower half is the same below 0.  To have that in the tables, too, would save three instructions; but these are
 * touched all over, and as large as that they do not fit in the cache.  The order is for the cache as well.  What
 * lies 8 KiB apart shares two lines of it: so nothing shares them with the loud part of power[], and everything else
 * in here only with quiet parts of it. */
static struct {
	uint16_t sine[512];
	struct work work;
	int16_t sum[BLOCK];			/* of the FM channels, left and right together */
	int16_t power[LOSS_MOST + 1 + MOST * 4];
	uint8_t pieces[10][8];			/* sound_noise() */
} t __attribute__((aligned(16)));
#define w t.work

/* ---------------------------------------------------------------- tables */

static uint8_t detune[4][32];
static uint8_t vibrato[8][8];
static uint16_t loudness[16];

static RARE void tables(void)
{
	static const uint8_t most[8] = { 0, 1, 2, 3, 4, 6, 12, 24 };	/* fact 77 */
	const double turn = 2 * 3.14159265358979323846;
	uint16_t power[256];
	uint64_t v = (uint64_t)4096 << 32;

	for (unsigned i = 0; i < 256; i++) {
		unsigned l = (unsigned)lround(-log2(sin((i + 0.5) * turn / 1024)) * 256);

		t.sine[i] = t.sine[511 - i] = (uint16_t)(l * 2);
		power[i] = (uint16_t)lround((exp2(i / 256.0) - 1) * 1024);
	}
	for (unsigned loss = 0; loss < OFF * 4; loss++)		/* the rest is 0 */
		t.power[loss] = (int16_t)((1024u + power[~loss & 0xff]) * 4 >> (loss >> 8));
	for (int i = 0; i < 32; i++) {
		int k = i < 28 ? i : 28;

		detune[1][i] = (uint8_t)(exp2((k - 4) / 8.0) + 1e-6);
		detune[2][i] = (uint8_t)(exp2((k + 4) / 8.0) + 1e-6);
		detune[3][i] = (uint8_t)(exp2((k + 8) / 8.0) + 1e-6);
	}
	for (unsigned n = 0; n < 8; n++)
		for (unsigned i = 0; i < 8; i++)
			vibrato[n][i] = (uint8_t)lround(most[n] * sin(i / 7.0 * turn / 4));
	/* A sample that begins 0 and 9 to 1 units before the next shift of the noise, by the lowest bits of its
	 * register (at 0: after that shift): 4 x the units in which the bit that is heard is 1 */
	for (unsigned left = 10; left; left--)
		for (unsigned bits = 0; bits < 8; bits++)
			t.pieces[10 - left][bits] =
				(uint8_t)(4 * ((bits & 1) * left + (bits >> 1 & 1) * 10 + (bits >> 2) * (11 - left)));
	for (unsigned i = 0; i < 15; i++) {
		loudness[i] = (uint16_t)((v + (1u << 31)) >> 32);
		v = v / 1000000 * 794328;
	}
}

/* ---------------------------------------------------------------- what waits */

/* A write that a channel has to know: 17 bits the clock / 16 (the sample is that / 63), and then either 1 and the 14
 * bits of a pitch, or 0, 6 bits what it is and 8 bits the value.  What: from $30 on the register / 4, for its lowest
 * two bits choose the channel; below that one of these */
enum { W_KEY = 1, W_MODE, W_DAC, W_HIGH3, W_PITCH3, W_BYTES = 0x30 >> 2, W_CONNECT = 0xb0 >> 2, W_SIDES };
#define PITCH (1u << 14)
#define WHAT(e) ((e) >> 8 & 63)
#define END (0u - (1 << 15))		/* behind the last one */
#define STOP 0xffffffffu		/* the same for the sample channel and the PSG */
_Static_assert(MCLK_FM == 16 * 63, "a sample is not 63 x 16 clocks");

/* The lists lie so that the address says when one is full: the first word of each is not its own, but room for END
 * (or STOP) behind the one before.  Those of the channels stand as the registers name them: LIST_OF().  6 and 7 are
 * for registers that belong to no channel; nobody reads them */
enum { LIST = 128, VALUES = 1024 };
#define LISTS(name, n, size) static uint32_t name[(n) * (size) + 1] __attribute__((aligned(sizeof(uint32_t[size]))))
LISTS(list, 8, LIST);
LISTS(values, 2, VALUES);		/* the clock << 8 | the byte */
#define DAC_LIST (values + 1)
#define PSG_LIST (values + VALUES + 1)
#define LIST_AT(number) (list + (number) * LIST + 1)
#define FULL(p, size) (!((uintptr_t)(p) & (sizeof(uint32_t[size]) - 1)))
#define LIST_OF(channel) ((channel) % 3 * 2 + (channel) / 3)

/* Clocks are counted from base, samples as well.  Between render() and begin() room is 0, and nothing here holds */
static struct {
	uint32_t base;			/* md.sound_clock: so far is rendered */
	uint32_t latest;		/* the latest clock that somebody came with */
	uint32_t room;			/* 0, or 1 << 31: one who comes less than this later is simple */
	uint32_t calm;			/* before this clock no flag of the timers comes */
	uint32_t *dac_end;
	uint16_t address;		/* this one, busy, mode and flags belong to md, and are here to be at hand: */
	uint8_t mode, flags;		/* render().  The address is here twice the register + 1 in the upper half */
	uint32_t busy;
	uint32_t *psg_end, *end[8];
	uint32_t a_at, b_at;		/* when a timer runs over next: the first sample that sees it */
	uint32_t a_turn, b_turn;	/* from one to the next */
	uint32_t a_was;			/* and of the last one that saw timer A run over, for the key of CSM */
	uint8_t mode_then, dac_on_then;	/* as they were at base */
} now_;
#define N now_

static void render(unsigned n);

/* The functions that others call while the picture runs are small, lie side by side and begin with a line of the
 * cache: often they are no longer in there when they are called again.  layout/ knows better places for them. */
#ifdef PLACED
#define FRONT
#define BEHIND __attribute__((noinline))
#else
#define FRONT __attribute__((section(".text.sound_front"), aligned(16)))
#define BEHIND __attribute__((section(".text.sound_front"), aligned(16), noinline))
#endif

/* a timer that has run over at clock at: the next time that it does so is behind clock now */
static inline uint32_t again(uint32_t at, uint32_t turn, uint32_t now)
{
	at += turn;
	return likely(at > now) ? at : at + (now - at) / turn * turn + turn;
}
/* the timers run on to a clock */
static BEHIND void timers(uint32_t now)
{
	if (N.a_at <= now) {
		N.a_at = again(N.a_at, N.a_turn, now);
		N.a_was = N.a_at - N.a_turn;
		N.flags |= N.mode >> 2 & 1;
	}
	if (N.b_at <= now) {
		N.b_at = again(N.b_at, N.b_turn, now);
		N.flags |= N.mode >> 2 & 2;
	}
}
static void turns(void)
{
	N.a_turn = (FM.a < 0x400 ? 0x400u - FM.a : 1) * MCLK_FM;
	N.b_turn = (0x100u - FM.b) * 16 * MCLK_FM;
}
static inline void calm(void)
{
	unsigned coming = N.mode >> 2 & ~N.flags;
	uint32_t at = coming & 1 ? N.a_at : NEVER_AT;

	N.calm = coming & 2 && N.b_at < at ? N.b_at : at;
}
/* the clock at which timer B runs over: it counts in the samples in which the sixteenth is 0 */
static uint32_t b_from(unsigned at, unsigned count)
{
	return (at + 16 - ((FM.sixteenth + at) & 15) + 16 * (0x100u - (uint16_t)(count + 1))) * MCLK_FM;
}

/* and its counter in a sample: the last value that was seen, as long as it had no sixteenth */
static inline uint16_t b_count(unsigned at)
{
	return at < 16u - (FM.sixteenth & 15) ? FM.b_count : (uint16_t)(0x100 - (N.b_at / MCLK_FM - at + 15) / 16);
}

static SMALL BEHIND void begin(void)
{
	int k;

	N.base = md.sound_clock;
	N.latest = 0;
	N.room = 1u << 31;
	N.dac_end = DAC_LIST;
	N.psg_end = PSG_LIST;
	for (unsigned n = 0; n < 8; n++)
		N.end[n] = LIST_AT(n);
	N.mode_then = N.mode = FM.mode;
	N.flags = FM.flags;
	N.address = (uint16_t)((FM.address & 0xff) << 1 | FM.address >> 8);
	N.busy = FM.busy;
	N.dac_on_then = FM.dac_on;
	N.a_was = 0;
	N.a_at = N.b_at = NEVER_AT;
	if (N.mode & 1) {
		k = 0x401 - (uint16_t)(FM.a_count + 1);
		N.a_at = (k < 1 ? 1 : (uint32_t)k) * MCLK_FM;
	}
	if (N.mode & 2) {
		k = (int)b_from(0, FM.b_count);
		N.b_at = (16u - (FM.sixteenth & 15)) * MCLK_FM;
		N.b_at = k > (int)N.b_at ? (uint32_t)k : N.b_at;
	}
	turns();
	calm();
}

/* ---------------------------------------------------------------- writes and reads */

/* A list is full with this one, or the clock needs more bits than it has there: what waits is rendered, and this one
 * stands alone at time 0 */
static BEHIND __attribute__((cold)) void full(uint32_t **end, uint32_t e, uint32_t at)
{
	--*end;
	render(at / MCLK_FM);
	begin();
	*(*end)++ = e;
	render(0);
}
/* one more for the sample channel or the PSG.  The clock has 24 bits there, but must not look like STOP */
static inline void store(uint32_t **end, unsigned v, uint32_t at)
{
	uint32_t *p = *end;

	*p++ = at << 8 | v;
	*end = p;
	if (unlikely(FULL(p, VALUES) || at >> 23))
		full(end, v, at);
}
/* one more for a channel, or none */
static inline void push(unsigned number, unsigned e, uint32_t at)
{
	uint32_t **end = &N.end[number], *p = *end;

	*p++ = at >> 4 << 15 | e;
	*end = p;
	if (unlikely(FULL(p, LIST) || at >> 21))
		full(end, e, at);
}

/* $27: the flags are taken back, and may come or not */
static inline void take_mode(unsigned v)
{
	N.flags &= (uint8_t)~(v >> 4 & 3);
	N.mode = (uint8_t)v;
	calm();
}
/* and something else in it changes, or a timer has run over before */
static BEHIND void change_mode(unsigned v, uint32_t now)
{
	unsigned at = now / MCLK_FM;

	/* CSM: timer A belongs to channel 3, and nothing about it may wait */
	if (unlikely(v >> 6 == 2 || N.mode >> 6 == 2))
		render(at);
	else if (unlikely((v ^ N.mode) >> 6))
		push(LIST_OF(2), W_MODE << 8 | v >> 6, now);
	if (unlikely(!N.room)) {
		begin();
		N.mode_then = (uint8_t)v;
		at = 0;
	}
	timers(at * MCLK_FM);
	if ((v ^ N.mode) & 1) {
		if (v & 1) {
			FM.a_count = FM.a;
			N.a_at = (at + 0x400 - FM.a) * MCLK_FM;
		} else {
			if (at)			/* else it is still what a state has brought */
				FM.a_count = (uint16_t)(0x400 - (N.a_at / MCLK_FM - at));
			N.a_at = NEVER_AT;
		}
	}
	if ((v ^ N.mode) & 2) {
		if (v & 2) {
			FM.b_count = FM.b;
			N.b_at = b_from(at, FM.b);
		} else {
			FM.b_count = b_count(at);
			N.b_at = NEVER_AT;
		}
	}
	take_mode(v);
}
/* games do that 400 times a picture, to know when timer A has run over again */
static BEHIND void write_mode(unsigned v, uint32_t now)
{
	if (unlikely((v ^ N.mode) & 0xc3 || v >> 6 == 2 || N.a_at <= now || N.b_at <= now))
		change_mode(v, now);
	else
		take_mode(v);
}

/* the numbers of the timers: they count when one starts again */
static BEHIND void write_timer(unsigned r, unsigned v, uint32_t now)
{
	if (unlikely(N.mode >> 6 == 2)) {
		render(now / MCLK_FM);
		begin();
		now = 0;
	}
	timers(now);
	calm();				/* what has run over without a flag is behind now */
	if (r == 0x24)
		FM.a = (uint16_t)((FM.a & 3) | v << 2);
	else if (r == 0x25)
		FM.a = (uint16_t)((FM.a & 0x3fc) | (v & 3));
	else
		FM.b = (uint8_t)v;
	turns();
}

/* what is not simply a byte for a channel */
static BEHIND void write_special(unsigned address, unsigned v, uint32_t now)
{
	unsigned low = address >> 1, half = address & 1, r = half << 8 | low, n = low & 3;

	if (low >= 0xa0) {
		if (n == 3 || low >= 0xb0)
			return;
		if (!(low & 8)) {
			if (low & 4)
				FM.held = (uint8_t)v;
			else
				push(address & 7, PITCH | (FM.held & 0x3fu) << 8 | v, now);
		} else if (!half) {
			if (low & 4) {
				FM.held3 = (uint8_t)v;
			} else {
				push(LIST_OF(2), W_HIGH3 << 8 | (FM.held3 & 0x3f), now);
				if (!N.room) {
					begin();
					now = 0;
				}
				push(LIST_OF(2), (W_PITCH3 + n) << 8 | v, now);
			}
		}
	} else if (r == 0x28) {
		if ((v & 3) != 3)
			push((v & 3) << 1 | (v >> 2 & 1), W_KEY << 8 | v >> 4, now);
	} else if (r >= 0x24 && r < 0x27) {
		write_timer(r, v, now);
	} else if (r == 0x2b) {
		if ((v ^ FM.dac_on) & 0x80)
			push(LIST_OF(5), W_DAC << 8 | v >> 7, now);
		FM.dac_on = (uint8_t)v;
	} else if (r == 0x22 && v != FM.lfo) {	/* reaches all channels, and hardly ever changes */
		render(now / MCLK_FM);
		FM.lfo = (uint8_t)v;
	}
}

static inline __attribute__((always_inline)) void takes(unsigned port, unsigned v, uint32_t now, uint32_t at)
{
	unsigned address, low;

	N.latest = at;
	if (!(port & 1)) {
		N.address = (uint16_t)(v << 1 | (port >> 1 & 1));
		return;
	}
	address = N.address;
	low = address >> 1;
	N.busy = now + BUSY;
	if (likely(address == 0x2a << 1))
		store(&N.dac_end, v, at);
	else if (likely(low >= 0x30 && low >> 4 != 0xa))	/* bytes of the channels; from $B8 on nobody reads it */
		push(address & 7, low >> 2 << 8 | v, at);
	else if (address == 0x27 << 1)
		write_mode(v, at);
	else
		write_special(address, v, at);
}

/* One who comes first after render(), or whose clock is earlier than that of the one before: the clock that counts */
static BEHIND uint32_t come(uint32_t now)
{
	uint32_t at;

	if (!N.room)
		begin();
	at = now - N.base;
	if (at - N.latest < N.room)
		return at;
	/* the sample of the one before.  "busy" follows the samples, and one who is more than a sample behind could
	 * notice: then let nothing wait */
	if ((int32_t)(at + MCLK_FM - N.latest / MCLK_FM * MCLK_FM) >= 0)
		return N.latest;
	render(N.latest / MCLK_FM);
	begin();
	return 0;
}
static RARE void sound_fm_come(unsigned port, uint8_t v, uint32_t now)
{
	takes(port, v, now, come(now));
}

FRONT void sound_fm(unsigned port, uint8_t v, uint32_t now)
{
	uint32_t at = now - N.base;

	if (unlikely(at - N.latest >= N.room))
		sound_fm_come(port, v, now);
	else
		takes(port, v, now, at);
}

static FRONT uint8_t flags(uint32_t now)
{
	return N.flags | (md_past(now, N.busy) ? 0 : 0x80);
}
static BEHIND uint8_t sound_fm_look(uint32_t now)
{
	uint32_t at = now - N.base;

	if (at - N.latest >= N.room)
		at = come(now);
	N.latest = at;
	if (at >= N.calm) {
		timers(at);
		calm();
	}
	return flags(now);
}
FRONT uint8_t sound_fm_read(unsigned port, uint32_t now)
{
	uint32_t at = now - N.base;

	(void)port;
	if (unlikely(at - N.latest >= N.room || at >= N.calm))
		return sound_fm_look(now);
	N.latest = at;
	return flags(now);
}

/* until when no flag comes, or as long as fm.c says */
static inline uint32_t flags_stay(void)
{
	return N.base + (N.calm < NEVER_AT ? N.calm : N.latest + 0x8000 * MCLK_FM);
}
FRONT uint32_t sound_fm_same(uint32_t now)
{
	uint32_t until;

	if (unlikely(!N.room || N.latest >= N.calm))
		sound_fm_look(N.room ? N.base + N.latest : md.sound_clock);
	if (unlikely((int32_t)(now - N.base - N.latest) < 0))		/* "busy", as in come() */
		sound_fm_look(now);
	until = flags_stay();
	return !md_past(now, N.busy) && md_past(until, N.busy) ? N.busy : until;
}
/* the two above in one, as md.h and z80_mips.h have it */
FRONT uint8_t sound_fm_ask(unsigned port, uint32_t now, fm_ask_t *k)
{
	uint32_t at = now - N.base, until, busy = now;
	unsigned v;

	if (unlikely(at - N.latest >= N.room || at >= N.calm))
		sound_fm_look(now);
	else
		N.latest = at;
	until = flags_stay();
	v = k->flags = N.flags;
	if (!md_past(now, N.busy)) {
		busy = md_past(until, N.busy) ? N.busy : until;
		until = port & 4 ? busy : until;
		v |= 0x80;
	}
	k->busy = busy;
	k->until = md_past(until, k->most) ? k->most : until;
	return (uint8_t)v;
}

FRONT void sound_psg(uint8_t v, uint32_t now)
{
	uint32_t at = now - N.base;

	if (unlikely(at - N.latest >= N.room))
		at = come(now);
	N.latest = at;
	store(&N.psg_end, v, at);
}

void sound_to(uint32_t clock)
{
	uint32_t at;

	if (!N.room)
		begin();
	at = clock - N.base;
	render(((int32_t)(at - N.latest) > 0 ? at : N.latest) / MCLK_FM);
}

/* ---------------------------------------------------------------- FM: one channel for many samples */

#define AT(s) (w.zero + (uintptr_t)(s) * sizeof(*t.sum))

/* what has to be worked out again: a bit for each operator */
enum { PLACE = 1, STEPS = 16, LOOK = 256 };
/* for all; LFO_GOES: it has only come to its next change */
enum { KEYS = 4096, PITCHES = 8192, LFO = 16384, WAYS = 32768, ALL = 65535, BENDS = 65536, LFO_GOES = 131072 };

/* The loops.  From 0 on: 16 x the algorithm and the operators that are silent.  They have given 0 before, too, and
 * are left alone.  Then one that calculates nothing, and one for S1 alone */
enum { SKIP = 8 * 16, FIRST, LOOPS };
enum { MUTE = 31 };			/* for twice: nothing is added to the sum */

static const uint8_t heard[8] = { 8, 8, 8, 8, 10, 14, 14, 15 };

#ifdef SOUND_ASM
extern const uint16_t sound_loops[LOOPS];	/* where each of them is */
extern const uint8_t sound_code[];
void sound_run(struct work *me);
#define AT_W(part, place) (offsetof(struct work, part) == (place))
_Static_assert(AT_W(step, 16) && AT_W(power, 32) && AT_W(out, 48) && AT_W(before, 64) && AT_W(to, 68) &&
	       AT_W(stop, 72) && AT_W(turn, 76) && AT_W(mask, 80) && AT_W(twice, 84) && AT_W(sine, 88) &&
	       AT_W(code, 92) && AT_W(when, 96) && AT_W(env, 112) && sizeof(struct env) == 28,
	       "sound_mips.S knows other places");
#define CODE(loop) (sound_code + sound_loops[loop])
#else
#define CODE(loop) ((const void *)(uintptr_t)(loop))

static int wave(unsigned i, int by)
{
	unsigned at = (w.phase[i] >> 10) + (unsigned)(by >> 1);
	int v = *(const int16_t *)(w.power[i] + w.sine[at & 0x1ff]);

	w.phase[i] += w.step[i];
	return at & 0x200 ? -v : v;
}
static void one_sample(unsigned loop)
{
	/* what changes the phase of S2, S3 and S4: fm.c, wires[] */
	static const uint8_t wires[8][3] = { { 1, 2, 4 }, { 0, 3, 4 }, { 0, 2, 5 }, { 1, 0, 6 },
					     { 1, 0, 4 }, { 1, 1, 1 }, { 1, 0, 0 }, { 0, 0, 0 } };
	unsigned off = loop == FIRST ? 14 : loop & 15;
	const uint8_t *wire = wires[loop >> 4 & 7];
	int32_t *o = w.out;
	int v = 0;

#define SUM(set) (((set) & 1 ? o[0] : 0) + ((set) & 2 ? o[1] : 0) + ((set) & 4 ? o[2] : 0) + ((set) & 8 ? o[3] : 0))
	if (loop == SKIP)
		return;
	if (!(off & 4))
		o[2] = wave(2, SUM(wire[1] & ~off));
	if (!(off & 1)) {
		int by = (o[0] + w.before) >> w.turn & w.mask;

		w.before = o[0];
		o[0] = wave(0, by);
	}
	if (!(off & 8))
		o[3] = wave(3, SUM(wire[2] & ~off));
	if (!(off & 2))
		o[1] = wave(1, SUM(wire[0] & ~off));
	if (loop == FIRST || w.twice == MUTE)
		return;
	for (unsigned i = 0; i < 4; i++)
		if (heard[loop >> 4] & ~off & 1u << i)
			v += o[i] >> 5;
	v = v < -256 ? -256 : v > 255 ? 255 : v;
	*(int16_t *)w.to += (int16_t)(v * (1 << w.twice));
}
/* From sample .to to sample .stop, with the steps of the envelopes, but for one at .stop.  Comes back earlier when
 * one of them is for look() */
static void sound_run(struct work *me)
{
	while (me->to != me->stop) {
		uintptr_t end = me->stop;

		for (unsigned i = 0; i < 4; i++) {
			struct env *v = &me->env[i];

			if (me->when[i] == me->to) {
				uint32_t inc = v->inc << (v->twice >> (v->turn & 31) & 1);
				uintptr_t power = me->power[i] + inc;

				if (power >= v->limit) {
					if (!v->base)
						return;
					/* level += ~level * n >> 4, with n = inc / STEP_OF_POWER */
					inc = ((uint32_t)(me->power[i] - v->base) * inc + 1023) >> 10;
					power = me->power[i] - inc * STEP_OF_POWER;
					if (power == v->base + STEP_OF_POWER)
						return;		/* level 0 */
				}
				me->power[i] = power;
				v->turn++;
				me->when[i] += v->unit;
				if (v->gaps >> (v->turn & 31) & 1) {
					v->turn++;
					me->when[i] += v->unit;
				}
			}
			end = me->when[i] < end ? me->when[i] : end;
		}
		for (; me->to != end; me->to += sizeof(*t.sum))
			one_sample((unsigned)(uintptr_t)me->code);
	}
}
#endif

/* ------------------------------------------------ pitch */

static unsigned key_code(unsigned pitch)
{
	unsigned f = pitch >> 7 & 15;

	return pitch >> 11 << 2 | (f >= 8) << 1 | (f > 8 || f == 7);
}

/* a pitch as a step of the phase, with the LFO, but without detune and multiple */
static uint32_t pitch_step(unsigned pitch)
{
	unsigned f = (pitch & 0x7ff) * 2, at = w.bend;

	if (at) {
		/* each bit of F from 4 to 10 gives its part, cut by itself: 1/16 of most, 1/8, ... 4 x */
		unsigned most = vibrato[at >> 5][(at & 8 ? 7 - at : at) & 7], sum = most * (f >> 9 & 7);

		if (f & 1 << 8)
			sum += most >> 1;
		if (f & 1 << 7)
			sum += most >> 2;
		if (f & 1 << 6)
			sum += most >> 3;
		if (f & 1 << 5)
			sum += most >> 4;
		f = (at & 16 ? f - sum : f + sum) & 0xfff;
	}
	return f << (pitch >> 11) >> 2;
}

/* ------------------------------------------------ envelopes, as in fm.c */

static unsigned rate(const fm_op_t *o, unsigned kc)
{
	unsigned r = o->state == FM_RELEASE ? (o->reg[FM_RR] & 15) * 2 + 1 : o->reg[FM_AR + o->state] & 31;

	r = r ? r * 2 + (kc >> (3 - (o->reg[FM_AR] >> 6))) : 0;
	return r < 63 ? r : 63;
}
static unsigned sustain(const fm_op_t *o)	/* the level where the decay ends */
{
	unsigned sl = o->reg[FM_RR] >> 4;

	return (sl < 15 ? sl : 31) * 32;
}
static int through(const fm_op_t *o)		/* is this phase over? */
{
	return o->state == FM_ATTACK ? !o->level : o->state == FM_DECAY && o->level >= sustain(o);
}
static void settle(fm_op_t *o)
{
	while (through(o))
		o->state++;
}
static void attack(fm_op_t *o, unsigned kc)
{
	o->state = FM_ATTACK;
	if (rate(o, kc) >= 62)
		o->level = 0;
	settle(o);
}
static int is_turned(const fm_op_t *o)
{
	unsigned r = o->reg[FM_SSG];

	return r & SSG_ON && o->state != FM_RELEASE && o->turned != !!(r & SSG_ATTACK);
}
/* its level, after sound_run() has moved it */
static inline void level_of(unsigned i)
{
	int moved = (int)(w.power[i] - w.placed[i]);

	if (moved) {
		w.c->op[i].level = (uint16_t)(w.c->op[i].level + (moved >> POWER_SHIFT));
		w.placed[i] = w.power[i];
	}
}
static void key(unsigned i, unsigned on)
{
	fm_op_t *o = &w.c->op[i];

	level_of(i);
	o->on = (uint8_t)on;
	if (on) {
		w.phase[i] = 0;
		o->turned = 0;
		attack(o, w.kc[i]);
	} else {
		if (is_turned(o))
			o->level = (SSG_END - o->level) & SILENT;
		o->state = FM_RELEASE;
	}
}

/* one sample of SSG-EG, as in fm.c.  Is there something to do in the next one, too? */
static RARE void ssg(unsigned i)
{
	fm_op_t *o = &w.c->op[i];
	unsigned r = o->reg[FM_SSG];

	if (o->level < SSG_END)
		return;
	if (r & SSG_ALTERNATE && !(r & SSG_HOLD && o->turned))
		o->turned ^= 1;
	if (!(r & (SSG_ALTERNATE | SSG_HOLD)))
		w.phase[i] = 0;
	if (!(r & SSG_HOLD) && (o->state == FM_DECAY || o->state == FM_SUSTAIN))
		attack(o, w.kc[i]);
	else if (o->state != FM_ATTACK && !is_turned(o))
		o->level = SILENT;
}
static RARE int ssg_again(unsigned i)
{
	fm_op_t *o = &w.c->op[i];
	unsigned r = o->reg[FM_SSG];

	if (o->level < SSG_END)
		return 0;
	if (o->state == FM_RELEASE && o->level == SILENT && !(r & SSG_HOLD)) {
		w.idle |= 1u << i;		/* nobody hears it: idle(), which counts this sample, too */
		if (r & SSG_ALTERNATE)
			o->turned ^= 1;
		return 0;
	}
	if (r & SSG_ALTERNATE ? !(r & SSG_HOLD && o->turned) : !(r & SSG_HOLD))
		return 1;
	return o->state != FM_ATTACK && !is_turned(o) && o->level != SILENT;
}
/* what it does in n samples to those that are silent for good */
static RARE void idle(unsigned n)
{
	for (unsigned i = 0; i < 4; i++) {
		if (!(w.idle >> i & 1))
			continue;
		if (w.c->op[i].reg[FM_SSG] & SSG_ALTERNATE)
			w.c->op[i].turned ^= n & 1;
		else
			w.phase[i] = w.step[i];
	}
}

/* Operator i at sample s: moves its envelope, if it is time for that, and says when the next step is and what
 * sound_run() may do by itself.  Between two steps its level does not change, nor anything else but the phase.
 * place() has to follow. */
static void look(unsigned i, int s)
{
	/* by the lowest two bits of a rate, for each of 8 turns: does it make no step there?  And of a fast one: is
	 * the step twice as large? */
	static const uint32_t gaps[4] = { 0x55555555, 0x45454545, 0x11111111, 0x01010101 };
	static const uint32_t twice[4] = { 0, 0x88888888, 0xaaaaaaaa, 0xeeeeeeee };
	fm_op_t *o = &w.c->op[i];
	struct env *v = &w.env[i];
	unsigned with_ssg = o->reg[FM_SSG] & SSG_ON, r, shift, turn;
	/* envelopes move in each third sample: the first one of these from s on */
	int tick = s > w.tick ? (s + 2 - w.tick) / 3 : 0, at = w.tick + tick * 3;
	unsigned count = w.ticks + (unsigned)tick;

	w.idle &= ~(1u << i);
	w.target[i] = 0;
	if (unlikely(with_ssg)) {
		ssg(i);
	} else if (o->level == SILENT && o->state >= FM_SUSTAIN) {	/* silent for good */
		w.when[i] = AT(NEVER);
		return;
	}
	for (;; at += 3, count++) {
		unsigned level = o->level, n = 0;

		r = rate(o, w.kc[i]);
		v->twice = 0;
		if (r >= 48) {
			shift = 0;
			v->gaps = 0;
			v->inc = r >= 60 ? 8 : 1u << ((r >> 2) - 12);
			if (r < 60)
				v->twice = twice[r & 3];
		} else {
			shift = r < 44 ? 11 - (r >> 2) : 0;
			v->gaps = gaps[r >= 8 ? r & 3 : r >= 6 ? 2 : 0];
			v->inc = 1;
		}
		turn = count >> shift;
		if (at != s)
			break;
		if (r >= 2 && turn << shift == count && !(v->gaps >> (turn & 31) & 1))
			n = v->inc << (v->twice >> (turn & 31) & 1);
		if (o->state == FM_ATTACK) {
			if (r < 62)
				level = (unsigned)((int)level + (~(int)level * (int)n >> 4));
		} else if (likely(!with_ssg)) {
			level += n;
		} else if (level < SSG_END) {
			level += n * 4;
		}
		o->level = (uint16_t)(level < SILENT ? level : SILENT);
		settle(o);
	}
	if (unlikely(with_ssg) && ssg_again(i)) {
		at = s + 1;
	} else if (!through(o)) {	/* else a register has changed: the next time that envelopes move */
		if (r < 2 || (o->state == FM_ATTACK ? r >= 62 : o->level >= (with_ssg ? SSG_END : SILENT))) {
			at = NEVER;
		} else {
			turn += turn << shift != count;
			turn += v->gaps >> (turn & 31) & 1;
			at += (int)((turn << shift) - count) * 3;
			v->turn = turn;
			v->unit = 3 * sizeof(*t.sum) << shift;
			v->inc *= STEP_OF_POWER;
			if (!with_ssg)
				w.target[i] = o->state == FM_ATTACK ? RISES : o->state == FM_DECAY ? sustain(o) : SILENT;
		}
	}
	w.when[i] = AT(at);
}

/* where the wave of operator i is in t.power[], and how far sound_run() may move that */
static void place(unsigned i)
{
	fm_op_t *o = &w.c->op[i];
	unsigned a = unlikely(is_turned(o)) ? (SSG_END - o->level) & SILENT : o->level;
	uintptr_t power;

	a += (o->reg[FM_TL] & 127) * 8u;
	if (o->reg[FM_DR] & 0x80)
		a += w.am;
	w.off = (w.off & ~(1u << i)) | (unsigned)(a >= OFF) << i;
	w.power[i] = w.placed[i] = power = (uintptr_t)t.power + a * STEP_OF_POWER;
	w.env[i].limit = w.env[i].base = 0;
	if (w.target[i] == RISES) {
		if (a < OFF)			/* else it can come to be heard, and needs another loop */
			w.env[i].base = power - (o->level + 1u) * STEP_OF_POWER;
	} else if (w.target[i]) {
		power += (w.target[i] - o->level) * STEP_OF_POWER;
		if (a < OFF && power > (uintptr_t)t.power + OFF * STEP_OF_POWER)
			power = (uintptr_t)t.power + OFF * STEP_OF_POWER;
		w.env[i].limit = power;
	}
}

/* ------------------------------------------------ the LFO */

/* What its step does to the volume and the pitch.  Gives what has to be worked out again */
static unsigned lfo_does(unsigned step)
{
	static const uint8_t depth[4] = { 7, 3, 1, 0 };
	unsigned sides = w.c->sides, need = 0, am, bend;

	w.lfo_step = step;
	am = (step < 64 ? 63 - step : step - 64) * 2 >> depth[sides >> 4 & 3];
	if (am != w.am) {
		w.am = am;
		need = w.lfo_am;
	}
	bend = sides & 7 ? (sides & 7) << 5 | step >> 2 : 0;
	if (bend != w.bend) {
		w.bend = bend;
		need |= BENDS;
	}
	return need;
}
/* where it is at sample s, and the sample of the next step that this channel notices */
static SMALL unsigned lfo(int s)
{
	static const uint8_t samples[8] = { 109, 78, 72, 68, 63, 45, 9, 6 };
	unsigned sides = w.c->sides, turn = samples[FM.lfo & 7], step = FM.lfo_step, by = 0;
	int again = NEVER;

	w.lfo_am = 0;
	for (unsigned i = 0; i < 4; i++)
		w.lfo_am |= (w.c->op[i].reg[FM_DR] >> 7) * PLACE << i;
	if (!(FM.lfo & 8)) {
		if (s)
			step = 0;
		else if (step)
			again = 1;
	} else if (sides & 7 || (sides & 0x30 && w.lfo_am)) {
		int first = 1;

		if ((uint8_t)(FM.lfo_count + 1) < turn)
			first += (int)turn - (uint8_t)(FM.lfo_count + 1);
		again = first;
		if (s >= first) {
			int n = (s - first) / (int)turn + 1;

			step = (step + (unsigned)n) & 127;
			again += n * (int)turn;
		}
		by = 1;
		if (!w.lfo_am || !(sides & 0x20)) {	/* only each fourth one counts */
			again += (int)((3 - (step & 3)) * turn);
			by = 4;
		}
	}
	w.lfo_when = again;
	w.lfo_turn = turn;
	w.lfo_by = by;
	return lfo_does(step);
}
static inline unsigned lfo_goes(int s)
{
	unsigned by = w.lfo_by;

	if (unlikely(!by))
		return lfo(s);
	w.lfo_when += (int)(by * w.lfo_turn);
	return lfo_does(((w.lfo_step | (by - 1)) + 1) & 127);
}

/* ------------------------------------------------ CSM: timer A gives the key to channel 3 for one sample */

static RARE int csm(int s)
{
	int turn = 0x400 - FM.a, on = 0, from = 0x401 - (uint16_t)(FM.a_count + 1);

	turn = turn < 1 ? 1 : turn;
	from = from < 1 ? 1 : from;
	w.csm_when = NEVER;
	if (s == 0) {
		on = !!FM.csm;
		if (on)
			w.csm_when = 1;
	}
	if (N.mode_then & 1) {
		int next = s < from ? from : from + (s - from + turn - 1) / turn * turn;	/* here or later */

		if (next == s)
			on = 1;
		next = on ? s + 1 : next;
		w.csm_when = next < w.csm_when ? next : w.csm_when;
	}
	return on;
}

/* ------------------------------------------------ a channel */

/* the byte that a write from W_BYTES on is for.  $30, $34, $38 and $3C are S1, S3, S2 and S4 */
static inline uint8_t *byte_of(unsigned what)
{
	if (what >= W_CONNECT)
		return what == W_CONNECT ? &w.c->connect : &w.c->sides;
	return &w.c->op[(what & 1) << 1 | (what >> 1 & 1)].reg[(what - W_BYTES) >> 2];
}
static uint8_t high3;			/* W_HIGH3; its W_PITCH3 follows at once */
/* does a write change nothing? */
static int same(uint32_t e)
{
	unsigned what = WHAT(e);

	if (e & PITCH)
		return w.c->pitch == (e & (PITCH - 1));
	if (what < W_BYTES) {
		if (what != W_HIGH3)
			return 0;
		high3 = (uint8_t)e;
		return 1;
	}
	return what > W_SIDES || *byte_of(what) == (uint8_t)e;
}
static unsigned apply(uint32_t e)
{
	static const uint16_t bytes[8] = {
		[FM_MUL] = STEPS, [FM_TL] = PLACE, [FM_AR] = LOOK, [FM_DR] = LOOK | PLACE | LFO, [FM_SR] = LOOK,
		[FM_RR] = LOOK, [FM_SSG] = LOOK | PLACE
	};
	unsigned what = WHAT(e), v = (uint8_t)e, need;

	if (e & PITCH) {
		w.c->pitch = (uint16_t)(e & (PITCH - 1));
		return PITCHES;
	}
	switch (what) {
	case W_KEY:
		for (unsigned i = 0; i < 4; i++)
			w.c->op[i].key = v >> i & 1;
		return KEYS;
	case W_MODE:
		w.mode = (uint8_t)v;
		return PITCHES;
	case W_DAC:
		w.dac = (uint8_t)v;
		return WAYS;
	case W_PITCH3: case W_PITCH3 + 1: case W_PITCH3 + 2:
		FM.pitch3[what - W_PITCH3] = (uint16_t)(high3 << 8 | v);
		return PITCHES;
	}
	*byte_of(what) = (uint8_t)v;
	if (what >= W_CONNECT)
		return what == W_CONNECT ? WAYS : LFO | WAYS;
	need = bytes[(what - W_BYTES) >> 2];
	return (need & 0xfff) << ((what & 1) << 1 | (what >> 1 & 1)) | (need & ~0xfffu);
}

/* works out again what has changed at sample s, but for the operators; gives what is to do for these */
static unsigned work_out(unsigned need, int s)
{
	fm_channel_t *c = w.c;

	if (need & PITCHES) {
		for (unsigned i = 0; i < 4; i++) {
			w.pitch[i] = w.number == 2 && w.mode && i < 3 ? FM.pitch3[(i + 1) % 3] : c->pitch;
			w.kc[i] = (uint8_t)key_code(w.pitch[i]);
		}
		need |= (STEPS | LOOK) * 15;
	}
	if (need & KEYS) {
		unsigned forced = w.number == 2 && w.mode == 2 ? (unsigned)csm(s) : 0;

		for (unsigned i = 0; i < 4; i++)
			if (c->op[i].on != (c->op[i].key | forced)) {
				key(i, c->op[i].key | forced);
				need |= LOOK << i;
			}
	}
	if (need & WAYS) {
		unsigned feedback = c->connect >> 3 & 7;

		w.turn = 9 - feedback;
		w.mask = feedback ? -2 : 0;
		w.twice = c->sides >> 6 == 3;
		w.ways = (c->connect & 7) << 4;
		w.heard = w.dac || !(c->sides >> 6) ? 0 : heard[c->connect & 7];
	}
	if (need & LFO)
		need |= lfo(s);
	else if (need & LFO_GOES)
		need |= lfo_goes(s);
	if (need & STEPS * 15) {
		for (unsigned i = 0; i < 4; i++) {
			unsigned r = c->op[i].reg[FM_MUL], by = detune[r >> 4 & 3][w.kc[i]];

			w.detune[i] = (int8_t)(r & 0x40 ? -by : by);
			w.twice_mul[i] = (uint8_t)(r & 15 ? (r & 15) * 2 : 1);
		}
		need |= BENDS;
	}
	if (need & BENDS) {
		unsigned was = ~0u, step = 0;

		for (unsigned i = 0; i < 4; i++) {
			if (w.pitch[i] != was)
				step = pitch_step(was = w.pitch[i]);
			/* the bits above the 20 of the phase do no harm */
			w.step[i] = ((step + (unsigned)w.detune[i]) & 0x1ffff) * w.twice_mul[i] >> 1;
		}
	}
	return need;
}
/* the operators whose envelope makes a step at sample s that is not for sound_run(), or about which something has
 * changed */
static void operators(unsigned need, int s)
{
	uintptr_t here = AT(s);

	for (unsigned i = 0; i < 4; i++, need >>= 1) {
		int due = need & LOOK || w.when[i] == here;

		if (!due && !(need & PLACE))
			continue;
		level_of(i);
		if (due)
			look(i, s);
		place(i);
	}
}

#ifndef TAKEN				/* test/sound_fast.c counts them */
#define TAKEN(loop) ((void)0)
#endif

/* One of the loops from sample s to sample stop, or until look() has to do something: gives the sample.  still: the
 * operators that the loop leaves alone */
static int run(unsigned loop, unsigned still, int s, int stop)
{
	unsigned n;

	TAKEN(loop);
	w.to = AT(s);
	w.stop = AT(stop);
	w.code = CODE(loop);
	sound_run(&w);
	n = (unsigned)((w.to - AT(s)) / sizeof(*t.sum));
	for (unsigned i = 0; still; i++, still >>= 1)
		if (still & 1)
			w.phase[i] += n * w.step[i];
	if (unlikely(w.idle) && n)
		idle(n);
	return s + (int)n;
}
/* after n samples operators that are silent have given 0 */
static void quiet(int n)
{
	if (!n)
		return;
	if (w.off & 1)
		w.before = n > 1 ? 0 : w.out[0];
	for (unsigned i = 0; i < 4; i++)
		if (w.off >> i & 1)
			w.out[i] = 0;
}

/* From sample s on to stop, or until look() has to do something */
static int go(int s, int stop)
{
	int from;

	if (likely(w.heard & ~w.off)) {
		if (!w.off)
			return run(w.ways, 0, s, stop);
		/* those who take the sample before still hear it */
		if ((w.off & 1 && w.out[0]) || (w.off & 2 && w.out[1])) {
			s = run(w.ways, 0, s, s + 1);
			if (s == stop)
				return s;
		}
		from = s;
		s = run(w.ways | w.off, w.off, s, stop);
		quiet(s - from);
		return s;
	}
	if (w.off == 15) {
		from = s;
		s = run(SKIP, 15, s, stop);
		quiet(s - from);
		return s;
	}
	/* What an operator gives needs no more than the sample before, but for S1: so the last two are enough.  For
	 * that the last one has to be known: what can make a silent operator louder ends this stretch.  Then nobody who
	 * is not heard now is heard before */
	for (unsigned i = 0; i < 4; i++)
		if (!w.env[i].limit && !w.env[i].base && w.when[i] < AT(stop))
			stop = (int)((w.when[i] - w.zero) / sizeof(*t.sum));
	if (stop - s > 2) {
		s = w.mask && !(w.off & 1) ? run(FIRST, 14, s, stop - 2) : run(SKIP, 15, s, stop - 2);
		if (s < stop - 2)
			return s;
	}
	from = (int)w.twice;
	w.twice = MUTE;
	s = run(w.ways, 0, s, stop);
	w.twice = (uint32_t)from;
	return s;
}

/* where something from DAC_LIST or PSG_LIST counts */
static inline int sample_of(uint32_t e)
{
	return e == STOP ? STANDS : (int)OVER(e >> 12, MCLK_FM / 16);
}

/* channel 6 comes first: samples s to to - 1 of the sum begin with the sample channel, or with 0 */
static const uint32_t *dac_next;
static int dac_value, dac_on;
static void dac(int16_t *sum, int s, int to)
{
	typedef uint32_t __attribute__((may_alias)) two_t;
	const uint32_t *d = dac_next;
	int v = dac_value, loud = w.dac ? ((w.c->sides >> 7) + (w.c->sides >> 6 & 1)) * 2 : 0;

	/* a line that was read once takes what is stored there; else it goes to the memory, and is read a bit later */
	for (const volatile int16_t *p = sum; p < sum + (to - s); p += 8)
		(void)*p;
	while (s < to) {
		int until, x;
		uint32_t two;

		while ((until = sample_of(*d)) <= s)
			v = *d++ & 0xff;
		x = (v - 0x80) * loud;
		until = until < to ? until : to;
		if ((uintptr_t)sum & 2) {
			*sum++ = (int16_t)x;
			s++;
		}
		two = (uint32_t)x << 16 | (uint16_t)x;
		for (; until - s >= 8; s += 8, sum += 8)
			((two_t *)(void *)sum)[0] = ((two_t *)(void *)sum)[1] =
				((two_t *)(void *)sum)[2] = ((two_t *)(void *)sum)[3] = two;
		for (; until - s >= 2; s += 2, sum += 2)
			*(two_t *)(void *)sum = two;
		if (s < until) {
			*sum++ = (int16_t)x;
			s++;
		}
	}
	dac_next = d;
	dac_value = v;
}

/* channel n from sample from to sample to */
static void channel(unsigned n, int from, int to)
{
	unsigned need = ALL;
	int s = from, begun = from;

	w.c = &FM.channel[n];
	w.number = (uint8_t)n;
	w.zero = (uintptr_t)t.sum - (uintptr_t)from * sizeof(*t.sum);
	for (unsigned i = 0; i < 4; i++) {
		w.phase[i] = w.c->op[i].phase;
		w.out[i] = w.c->op[i].out;
		w.power[i] = w.placed[i] = 0;
	}
	w.before = w.c->before;
	w.idle = 0;
	w.csm_when = NEVER;
	w.write_when = from;
	for (;;) {
		int stop;

		while (s >= w.write_when) {	/* what is written for this sample, or changes nothing */
			uint32_t e = *w.next;

			if (e == END) {
				w.write_when = NEVER;
				break;
			}
			if (!same(e)) {
				int at = (int)((e >> 15) / (MCLK_FM / 16));

				if (at > s) {
					w.write_when = at;
					break;
				}
				need |= apply(e);
			}
			w.next++;
		}
		if (s == to)
			break;
		if (need)
			need = work_out(need, s);
		operators(need, s);
		need = 0;
		stop = w.write_when < to ? w.write_when : to;
		stop = w.lfo_when < stop ? w.lfo_when : stop;
		stop = w.csm_when < stop ? w.csm_when : stop;
		if (n == 5 && stop > begun) {
			dac(t.sum + (begun - from), begun, stop);
			begun = stop;
		}
		s = go(s, stop);
		if (s == w.lfo_when)
			need |= LFO_GOES;
		if (s == w.csm_when)
			need |= KEYS;
	}
	for (unsigned i = 0; i < 4; i++)
		level_of(i);
	for (unsigned i = 0; to > from && i < 4; i++) {
		w.c->op[i].phase = w.phase[i] & 0xfffff;
		w.c->op[i].out = (int16_t)w.out[i];
	}
	w.c->before = (int16_t)w.before;
}

/* ---------------------------------------------------------------- the sum of both chips */

/* sound_mips.S knows where each of these is, too */
static struct mix {
	const int16_t *from;		/* the FM channels, left and right together, 9 bits each */
	int16_t (*to)[2];
	int32_t steady;			/* sound.c */
	uint32_t half;			/* 1: the PSG is a half of the sum.  In the small machines it is louder */
	/* only for sound_noise() */
	const uint8_t *pieces;		/* where in t.pieces[] the next sample is */
	uint32_t shift, tap;		/* the register of the noise; 3: white, 31: not */
	int32_t part[22];		/* what the noise gives when it is up in 0 to 21 units of a sample */
} mix;

#ifdef SOUND_ASM
void sound_mix(struct mix *m, unsigned n, int32_t psg, int32_t first);
void sound_noise(struct mix *m, unsigned n, int32_t tones, const uint8_t *pieces);
#define AT_M(part, place) (offsetof(struct mix, part) == (place))
_Static_assert(AT_M(half, 12) && AT_M(pieces, 16) && AT_M(shift, 20) && AT_M(tap, 24) && AT_M(part, 28),
	       "sound_mips.S knows other places");
#else
static void mix_one(struct mix *m, int32_t psg)
{
	int32_t v = *m->from++ * 16 + (psg >> m->half) - (m->steady >> 10);

	m->steady += v;
	v = v < -32768 ? -32768 : v > 32767 ? 32767 : v;
	(*m->to)[0] = (*m->to)[1] = (int16_t)v;
	m->to++;
}
/* n samples with the same value of the PSG, but for the first one */
static void sound_mix(struct mix *m, unsigned n, int32_t psg, int32_t first)
{
	for (; n--; first = psg)
		mix_one(m, first);
}
/* n samples with the noise, when it shifts each 10 units.  In the first of t.pieces[] a shift is due */
static void sound_noise(struct mix *m, unsigned n, int32_t tones, const uint8_t *pieces)
{
	while (n--) {
		unsigned s = m->shift;

		if (m->pieces == pieces)
			s = s >> 1 | ((s ^ s >> m->tap) & 1) << 15;
		mix_one(m, tones + *(const int32_t *)((const uint8_t *)m->part + m->pieces[s & 7]));
		m->shift = s >> 2 | ((s ^ s >> m->tap) & 3) << 14;
		m->pieces += 8;
		if (m->pieces == pieces + 80)
			m->pieces = pieces;
	}
}
#endif

/* ---------------------------------------------------------------- PSG */

#pragma GCC optimize("Os")		/* from here on all is SMALL; the loops are in sound_mips.S */

/* The edges of an output come when its counter is through: at step edge[i], counted from the first one of the block.
 * Outputs that nobody hears are left behind, until something about them changes: follow().  The noise is up and down
 * like the others, but what is heard of it is the lowest bit of its register, which moves on at each second edge.  So
 * it is not cut at each of them: noise(). */
static struct {
	int edge[4];
	uint8_t zero[4];		/* the counter itself is 0, and not 1, before that step */
	int32_t loud[4];		/* both sides together, 0: not heard */
	int32_t tones;			/* of all three that are up */
	int32_t part;			/* of the sample that has begun: value x units */
	int filled;			/* so many units */
} p;

static unsigned shifted(unsigned s, unsigned n)
{
	while (n) {			/* 13 at once: until then no new bit comes to where one is taken */
		unsigned k = n < 13 ? n : 13, in = (PSG.tone[3] & 4 ? s ^ s >> 3 : s) & ((1u << k) - 1);

		s = s >> k | in << (16 - k);
		n -= k;
	}
	return s;
}
static int noise_turn(void)			/* from edge to edge; 0 is as 1 */
{
	unsigned n = PSG.tone[3] & 3;

	return n < 3 ? 16 << n : PSG.tone[2];
}

/* output i has its edges up to step k, without that one */
static void follow(unsigned i, int k)
{
	int n = PSG.tone[i], late = k - 1 - p.edge[i], edges;

	if (late < 0)
		return;
	if (i == 3)
		n = noise_turn();
	p.zero[i] = !n;
	if (i < 3 && n < 2) {			/* it stays up */
		PSG.high |= (uint8_t)(1 << i);
		p.edge[i] = STANDS;
		return;
	}
	n += !n;
	edges = late < n ? 1 : late / n + 1;
	p.edge[i] += edges * n;
	if (i == 3)
		PSG.shift = (uint16_t)shifted(PSG.shift, (unsigned)(edges + !(PSG.high & 8)) >> 1);
	if (edges & 1)
		PSG.high ^= (uint8_t)(1 << i);
}

static void psg_tones(void)
{
	p.tones = 0;
	for (unsigned i = 0; i < 3; i++)
		if (PSG.high >> i & 1)
			p.tones += p.loud[i];
}
static void psg_loud(unsigned i)
{
	p.loud[i] = loudness[PSG.volume[i]] * ((PSG.stereo >> i & 1) + (PSG.stereo >> (4 + i) & 1));
}

static void psg_takes(uint8_t v, int k)
{
	unsigned n;

	if (v & 0x80)
		PSG.chosen = v >> 4 & 7;
	n = PSG.chosen >> 1;
	if (PSG.chosen & 1) {
		if (PSG.volume[n] == (v & 15))
			return;
		PSG.volume[n] = v & 15;
		follow(n, k);
		psg_loud(n);
	} else if (n == 3) {
		follow(3, k);
		PSG.tone[3] = v & 7;
		PSG.shift = 0x8000;
		return;
	} else {
		follow(n, k);
		if (n == 2)
			follow(3, k);
		if (p.edge[n] == STANDS)		/* it stood, and its counter was 0 or 1 */
			p.edge[n] = k;
		if (v & 0x80)
			PSG.tone[n] = (uint16_t)((PSG.tone[n] & 0x3f0) | (v & 15));
		else
			PSG.tone[n] = (uint16_t)((PSG.tone[n] & 15) | (v & 63) << 4);
	}
	psg_tones();
}

/* the same value for some units */
static void goes(int units, int32_t value)
{
	unsigned end = (unsigned)(p.filled + units);

	if (end >= SAMPLE) {
		unsigned whole = OVER(end, SAMPLE);

		sound_mix(&mix, whole, value, (int32_t)OVER(p.part + (SAMPLE - p.filled) * value, SAMPLE));
		end -= whole * SAMPLE;
		p.part = 0;
		units = (int)end;
	}
	p.part += units * value;
	p.filled = (int)end;
}

/* some units with the noise that shifts each 10 units, but no more than the sample has.  left: until the next shift */
static int pieces(int left, int units)
{
	while (units) {
		int n = left < units ? left : units;

		if (!left) {
			mix.shift = shifted(mix.shift, 1);
			left = 10;
			continue;
		}
		goes(n, p.tones + (mix.shift & 1 ? p.loud[3] : 0));
		units -= n;
		left -= n;
	}
	return left;
}

/* from step k to step to, without an edge of the tones, but with the noise */
static void noise(int k, int to)
{
	int n = noise_turn(), up = PSG.high & 8, next, begun = k;
	unsigned s = PSG.shift;

	n += !n;
	next = p.edge[3] + (up ? n : 0);		/* the next shift */
	if (p.edge[3] < to)
		p.zero[3] = !noise_turn();
	if (n == 1 && next == k + !!up) {		/* a sample is longer than from shift to shift */
		int units = (to - k) * STEP, left = up ? STEP : 0, first = SAMPLE - p.filled, whole;

		mix.shift = s;
		first = first < units ? first : units;
		left = pieces(left, first);
		units -= first;
		whole = (int)OVER(units, SAMPLE);
		if (whole) {
			for (int i = 0; mix.part[SAMPLE] != p.loud[3] && i <= SAMPLE; i++)
				mix.part[i] = (int32_t)OVER(p.loud[3] * i, SAMPLE);
			mix.tap = PSG.tone[3] & 4 ? 3 : 31;
			mix.pieces = t.pieces[left ? 10 - left : 0];
			sound_noise(&mix, (unsigned)whole, p.tones, t.pieces[0]);
			left = 10 - (int)(mix.pieces - t.pieces[0]) / 8;
			left = left < 10 ? left : 0;
			units -= whole * SAMPLE;
		}
		left = pieces(left, units);
		PSG.shift = (uint16_t)mix.shift;
		PSG.high = (uint8_t)((PSG.high & 7) | (left == STEP ? 8 : 0));
		p.edge[3] = to;
		return;
	}
	for (; next < to; next += 2 * n) {
		unsigned was = s;

		s = shifted(s, 1);
		if ((s ^ was) & 1) {
			goes((next - begun) * STEP, p.tones + (was & 1 ? p.loud[3] : 0));
			begun = next;
		}
		PSG.high |= 8;
		p.edge[3] = next + n;
	}
	PSG.shift = (uint16_t)s;
	if (p.edge[3] < to) {
		PSG.high ^= 8;
		p.edge[3] += n;
	}
	goes((to - begun) * STEP, p.tones + (s & 1 ? p.loud[3] : 0));
}

/* the PSG of n samples, and with it the sum of both chips; what is written to it comes from psg_next on */
static const uint32_t *psg_next;
static void psg(int from, int n)
{
	int begun = (int32_t)(md.psg_clock - (N.base + (uint32_t)from * MCLK_FM)) / UNIT, units = n * SAMPLE - begun;
	int k = 0, end = (units + STEP - 1) / STEP;	/* the step it is at; that many begin in these samples */
	int stop = NEVER;

	/* md.psg.now is what the last step gave that goes on into the next sample.  If the last one ends with these
	 * samples, it is the one that went on into the last sample: behind that one is a stop, too */
	if (n && units % STEP)
		stop = end;
	else if (n > 1)
		stop = (units - SAMPLE + STEP - 1) / STEP;
	for (unsigned i = 0; i < 4; i++) {
		p.zero[i] = !PSG.count[i];
		p.edge[i] = PSG.count[i] - !p.zero[i];
		psg_loud(i);
	}
	psg_tones();
	p.part = PSG.now * begun;
	p.filled = begun;
	for (;;) {
		int at = sample_of(*psg_next) - from, due = end, until;

		if (at < n) {
			due = at * SAMPLE - begun;
			due = due > 0 ? (int)OVER(due + STEP - 1, STEP) : 0;
		}
		until = stop < due ? stop : due;
		while (k < until) {
			int next = until;

			for (unsigned i = 0; i < 3; i++)
				if (p.loud[i]) {
					if (p.edge[i] <= k) {
						follow(i, k + 1);
						psg_tones();
					}
					next = p.edge[i] < next ? p.edge[i] : next;
				}
			if (p.loud[3])
				noise(k, next);
			else
				goes((next - k) * STEP, p.tones);
			k = next;
		}
		if (k == stop) {
			PSG.now = p.tones + (PSG.shift & 1 ? p.loud[3] : 0);
			stop = NEVER;
		}
		if (k < due)
			continue;
		if (at > n)
			break;
		psg_takes((uint8_t)*psg_next++, k);
	}
	for (unsigned i = 0; i < 4; i++) {
		follow(i, k);
		PSG.count[i] = p.edge[i] == STANDS ? !p.zero[i] : (uint16_t)(p.zero[i] ? 0 : p.edge[i] - k + 1);
	}
	md.psg_clock += (uint32_t)end * MCLK_PSG;
}

/* ---------------------------------------------------------------- all of it */

/* what goes on behind the channels, n samples */
static void fm_goes_on(unsigned n)
{
	int third = FM.third < 3 ? FM.third : FM.third - 256;

	if (N.mode & 1)
		FM.a_count = (uint16_t)(0x400 - (N.a_at / MCLK_FM - n));
	FM.csm = N.a_was == n * MCLK_FM;
	if (N.mode & 2)
		FM.b_count = b_count(n);
	FM.sixteenth = (FM.sixteenth + n) & 15;
	third += (int)n;
	if (third >= 0) {
		FM.ticks = (uint16_t)(FM.ticks + third / 3);
		third %= 3;
	}
	FM.third = (uint8_t)third;
	if (!(FM.lfo & 8)) {
		FM.lfo_count = FM.lfo_step = 0;
	} else {
		static const uint8_t samples[8] = { 109, 78, 72, 68, 63, 45, 9, 6 };
		int turn = samples[FM.lfo & 7], count = (uint8_t)(FM.lfo_count + 1);

		count = (count < turn ? count : turn) + (int)n - 1;
		FM.lfo_step = (FM.lfo_step + count / turn) & 127;
		FM.lfo_count = (uint8_t)(count % turn);
	}
}

/* n samples, and what was written for the one behind them */
static void render(unsigned n)
{
	static int16_t lost[BLOCK][2];
	const uint32_t *next[6];
	int from = 0;

	for (unsigned i = 0; i < 6; i++) {
		*N.end[LIST_OF(i)] = END;
		next[i] = LIST_AT(LIST_OF(i));
	}
	*N.dac_end = *N.psg_end = STOP;
	dac_next = DAC_LIST;
	dac_value = FM.dac;
	psg_next = PSG_LIST;
	w.sine = t.sine;
	w.mode = N.mode_then >> 6;
	dac_on = N.dac_on_then >> 7;
	w.tick = FM.third ? (FM.third < 3 ? 3 : 256) - FM.third : 0;
	w.ticks = FM.ticks + (FM.third == 1 || FM.third == 2);
	mix.steady = PSG.steady;
	mix.half = cart.machine == GENESIS;
	do {
		int room = (int)(SOUND_MOST - md_sounds), to = from + BLOCK;

		to = to < (int)n ? to : (int)n;
		mix.to = md_sound + md_sounds;
		if (likely(room))
			to = to - from < room ? to : from + room;
		else
			mix.to = lost;		/* nobody took them */
		if (cart.machine == GENESIS) {
			for (unsigned i = 0; i < 6; i++) {
				unsigned c = i ? i - 1 : 5;

				w.next = next[c];
				w.dac = i ? 0 : dac_on;
				channel(c, from, to);
				next[c] = w.next;
				dac_on = i ? dac_on : w.dac;
			}
		} else {
			memset(t.sum, 0, (size_t)(to - from) * sizeof(*t.sum));
		}
		mix.from = t.sum;
		psg(from, to - from);
		md_sounds += room ? (unsigned)(to - from) : 0;
		from = to;
	} while (from < (int)n);
	PSG.steady = mix.steady;
	if (N.dac_end != DAC_LIST)
		FM.dac = (uint8_t)N.dac_end[-1];
	if (n && cart.machine == GENESIS) {
		timers(n * MCLK_FM);
		fm_goes_on(n);
		if (md_past(N.base + (n - 1) * MCLK_FM, N.busy))
			N.busy = N.base + (n - 1) * MCLK_FM;
	}
	FM.mode = N.mode;
	FM.flags = N.flags;
	FM.address = (uint16_t)((N.address & 1) << 8 | N.address >> 1);
	FM.busy = N.busy;
	md.sound_clock = N.base + n * MCLK_FM;
	N.room = 0;
}

static void fm_off(void)
{
	memset(&FM, 0, sizeof(FM));
	FM.dac = 0x80;			/* the middle: no click when a game switches the samples on (O13) */
	FM.busy = md.sound_clock;
	for (unsigned n = 0; n < 6; n++) {
		FM.channel[n].sides = 0xc0;
		for (unsigned i = 0; i < 4; i++) {
			FM.channel[n].op[i].state = FM_RELEASE;
			FM.channel[n].op[i].level = SILENT;
		}
	}
}
void sound_fm_reset(uint32_t now)
{
	sound_to(now);
	fm_off();
}
void sound_power(void)
{
	if (!loudness[0])
		tables();
	N.room = 0;
	md.sound_clock = md.psg_clock = md.clock;
	memset(&PSG, 0, sizeof(PSG));
	memset(PSG.volume, 15, sizeof(PSG.volume));
	PSG.shift = 0x8000;
	PSG.stereo = 0xff;
	fm_off();
}
