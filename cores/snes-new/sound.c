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
 *   a port.  What it writes to the ports itself waits in said[] until the 65816 has come as far.  What the 65816
 *   writes waits in told[] until the SPC700 has come as far; it goes on only when it asks for a port and must know.
 * - The SPC700 does whole instructions (whole()), as long as they only touch plain memory.  Ports, the start-up
 *   program, places the sound chip needs, and rare instructions go through spc.h, one bus access after the other
 *   (exact()).  So does an instruction that is not over yet, if the 65816 could notice.
 * - A loop that waits for a timer or a port changes nothing from one round to the next: it is skipped.
 * - The sound chip is behind the SPC700, mostly until the picture is over, and then does many samples, one voice after
 *   the other.  What the SPC700 writes to its registers waits in later[] for its turn.
 *   place[] says which memory it may still need.  Where samples are, the old value is noted (notes[]) before the
 *   SPC700 writes.  Only where the echo itself will read and write before then (echo_first()), the chip catches up first.
 *   Only what a voice can still reach is marked: up to the block that says that it is the last of its sample.
 * - A program that asks whether a voice has ended, or how loud it is, does not wake the chip: foretold() works that out.
 * - Between two pictures not all of the state is up to date: apu_state() sees to that when somebody wants it.
 *
 * With SOUND_ASM the SPC700, what the 65816 asks and tells it (spc_mips.S), and the inner loops of the sound chip
 * (sound_mips.S) are in assembly.  The simple versions here do the same.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
static uint8_t sample(unsigned a);
#define SAMPLE(A) sample(A)
#include "dsp.c"
#include "apu.c"
#ifndef CHIP_READS			/* test/both.c looks whether place[] says that it may do so */
#define CHIP_READS(A, WHAT) ((void)0)
#endif

#define LAG (704 * 32)			/* cycles that the sound chip may be behind; 32 are a sample.  More than a picture has */
#define MANY 128			/* samples in one go */

/* for each 16 bytes of the SPC700's memory */
enum { PORTS = 1,			/* a port, or the start-up program, is in it */
       HEARD = 2,			/* a voice may read it before the sound chip has caught up */
       ECHO = 4,			/* ... and write it */
       TABLE = 8,			/* says where a sample begins that a voice may need */
       CODE = 16,			/* an instruction that begins here may touch a port or the echo */
       RING = 32,			/* the echo reads it, but does not write */
       LAST = 64,			/* what is marked HEARD ends with a block that begins here: if that one is not the last any more, more is heard */
       ASK = 128 };			/* PORTS or ECHO: for spc_mips.S, which looks at the sign */
enum { NOT_READ = PORTS | ECHO, NOT_WRITTEN = PORTS | HEARD | ECHO | TABLE | RING };
static uint8_t place[4096 + 16] __attribute__((aligned(4)));	/* the last ones: an address and a register can be more than 64 KiB */
static uint8_t careful;			/* the echo writes near what a voice needs: see before_echo() */
static uint8_t everywhere;		/* ... and where samples begin: all memory is marked */
static uint8_t wrote[256];		/* the registers of the sound chip as the SPC700 has written them; there are only 128 */

static uint32_t heard;			/* so far the sound chip has come */
static uint32_t ticked;			/* and the timers */
static uint32_t counted;		/* not later than this one of them counted for the last time */

/* What whole() works with.  spc_mips.S knows where each of these is */
#ifdef SOUND_ASM
extern
#else
static
#endif
struct spc {
	uint32_t target;		/* so far the SPC700 may go; sn.apu.clock says where it is */
	uint32_t changed;		/* since the last look at a loop: memory, a port, or what a port gave */
	uint32_t asked;			/* since then: what the 65816 has written */
	uint32_t limit;			/* so far it may go this time */
	/* Between low and high an instruction needs no look at place[], if they are not 0.  There base is where address 0 is:
	 * the start-up program lies somewhere else.  Bytes of a page below plain are no ports and not in the echo; those below
	 * to_plain can be written, too, without a look. */
	uintptr_t low, high, base;
	uint32_t plain, to_plain;
	uintptr_t loop_at, loop_page;	/* registers and time at the last look at a loop */
	uint32_t loop[2], loop_clock, loop_tries;	/* how often they were others since */
	struct { uintptr_t o; uint32_t a, x, y, nz, c; int32_t left; const uint8_t *page; uint32_t sum, s, others; } cpu;
	const uint8_t *ram, *place;
	const uint32_t *ops;		/* where the code for each instruction is, and its cycles */
	const uint8_t *lengths;
	int32_t (*get)(uint32_t a, uint32_t end), (*get_to_change)(uint32_t a, uint32_t end), (*put)(uint32_t a, uint32_t end, uint32_t v),
		(*get_pair)(uint32_t a, uint32_t end, uint32_t how), (*put_pair)(uint32_t a, uint32_t end, uint32_t ya);
	uintptr_t (*look)(uint32_t a);
	int32_t (*again)(uint32_t nothing, uint32_t at, int32_t left);
	struct note { uint16_t a, before; uint8_t was; uint32_t cycle; } *notes;	/* see note() */
	uint16_t *noted_at;
	const uint8_t *wrote;
	uint32_t noted;			/* so many notes there are */
	uint32_t quiet;			/* until then nothing happens that the 65816 could see */
	uint32_t asks;			/* or this one is later: it cannot go on because it asks a port, and after that so long it says nothing */
	uint32_t listening;		/* the 65816 only waits until it hears something: apu_silent() */
	/* What the 65816 has written to the ports, and in which cycle, or for those that came last: at which sn.clock.  The cycle
	 * after that one is the first to read it. */
	uint32_t told_end;		/* 8 for each of these, from told_first on, that the SPC700 has not come to yet */
	struct said { uint32_t cycle; uint8_t port, v; } told[8];
	/* What the SPC700 has written to its ports, and in which cycle.  sn.apu.out is what the 65816 sees in cycle target. */
	uint32_t said_first, said_end;	/* 8 for each */
	uint8_t newest[4];
	struct said said[32];
	uint32_t wanted;		/* sn.clock when the 65816 said so last */
	uint32_t still;			/* up to this one it surely reads the same from the ports */
	uint32_t clocks;		/* of 100 ms in the cartridge's part of the world: see time_passes() */
	uint32_t far;			/* the picture is not over before this cycle, and the chip not too far behind */
	/* for apu_read(), apu_write() and apu_silent() in spc_mips.S */
	uint32_t live;			/* the registers of the SPC700 are in cpu, not in sn.apu.cpu, and it is not in the middle of an instruction */
	uint32_t room[5];
	void (*run_ahead)(void);
	uint32_t (*time_passes)(void);
	void (*written)(unsigned port, uint8_t v);
	uint32_t raw;			/* from here on it is not the cycle yet, but sn.clock */
	uint32_t next;			/* it asks no port before this cycle: the one after it is the first that can read something */
	uint32_t told_first;
	uint32_t (*see_far)(void);
	uint32_t table;			/* $28 of who asks, while the assembly has another number in it */
	uint32_t by_clocks;		/* 2^53 / clocks, rounded up: n * this >> 53 is n / clocks for all n of 32 bits */
} spc;

/* The registers of the sound chip lie more than 64 KiB behind the beginning of sn, and the compiler wants to begin there each
 * time.  It does not know where this pointer comes from */
static inline dsp_t *chip(void)
{
	dsp_t *d = &sn.dsp;

	__asm__("" : "+r"(d));
	return d;
}

/* What the SPC700 has written to registers of the chip: it counts from that cycle on.  Each voice has a list of what is only
 * for it, KON and KOFF have one, because the chip hardly ever looks at them, and one is for the others. */
static struct { uint32_t cycle; uint8_t reg, v, next; } later[256];	/* number 0 is not used */
enum { ALL = 8, KEYS = 9, LISTS = 10 };
static uint8_t later_first[LISTS], later_last[LISTS];
static unsigned waiting;		/* so many are in the lists */
static unsigned laters;			/* the last number: some of these may be over */

/* What the SPC700 wrote over that the chip may still read: the byte, what was there, and in which cycle.  Each cycle of the chip
 * up to that one still sees the old byte.  Those with the same bits in the middle of the address hang together, the newest first. */
static struct note notes[1024];
static uint16_t noted_at[256];		/* the newest of them + 1 */
#define NOTED(A) noted_at[(A) >> 4 & 255]

/* ---------------------------------------------------------------- the sound chip: which memory it may need */

static struct {
	uint32_t entry, begins, again;	/* the entry in the table that mark_sample() marked last */
	uint32_t from, far;		/* the blocks from this one on are marked, so many bytes */
	int32_t good;			/* that is enough until the voice is more bytes further than this.  -1: nothing is marked */
	uint32_t top, reach;		/* its highest pitch; so many bytes it can get ahead with that while the chip is behind */
} marks[8];

static void mark(unsigned from, unsigned n, unsigned what)
{
	for (unsigned i = from >> 4; i <= (from + n - 1) >> 4; i++) {
		uint8_t *p = &place[i & 4095];

		if (*p & ECHO && what & (HEARD | TABLE))
			careful |= (uint8_t)what;
		*p |= (uint8_t)what;
	}
	from &= 0xffff;
	if (from < 0x200 || from + n > 65536) {	/* the pages that instructions use without a look */
		spc.to_plain = 0;
		if (what & ECHO)
			spc.plain = 0;
	}
}
/* The blocks of a sample from this one on, up to one that says that it is the last: after it the voice goes on where the table
 * says, and that is marked for itself.  Or up to so many bytes from here, of which the first ones are marked already.  Gives
 * back how far it has come */
static unsigned mark_blocks(unsigned from, unsigned at, unsigned upto)
{
	unsigned begin = at;
	int last;

	do {		/* if it was written over a moment ago, the chip may still see one that was not the last; and the echo writes unseen */
		uint8_t *p = &place[(from + at) >> 4 & 4095];

		last = sn.apu.ram[(from + at) & 0xffff] & 1 && !(*p & ECHO) && !(spc.noted && NOTED(from + at));
		if (last)
			*p |= LAST;
		at += 9;
	} while (!last && at < upto);
	mark(from + begin, at - begin, HEARD);
	return at;
}
static void mark_sample(int n, unsigned number)	/* the voice has it, or will have it soon */
{
	unsigned entry = wrote[DIR] * 256u + number * 4u, begins = word(entry), again = word(entry + 2);
	int other = marks[n].entry != entry;	/* or all of it is marked, but for what is new in the entry: it is written byte by byte */

	if (other) {
		marks[n].entry = entry;
		mark(entry, 4, TABLE);
	}
	if (other || marks[n].begins != begins) {
		marks[n].begins = begins;
		mark_blocks(begins, 0, marks[n].reach);
	}
	if (other || marks[n].again != again) {
		marks[n].again = again;
		mark_blocks(again, 0, marks[n].reach);
	}
	if (careful & TABLE && !everywhere) {		/* the echo writes in that entry: samples could begin anywhere */
		everywhere = 1;
		for (int i = 0; i < 4096; i++)
			place[i] |= HEARD;
		spc.to_plain = 0;
	}
}
static void mark_block(int n)			/* where it is now */
{
	unsigned block = sn.dsp.v[n].block, further = (block - marks[n].from) & 0xffff;

	if (!marks[n].top && !sn.dsp.v[n].start)
		return;				/* it stays there and reads nothing */
	if ((int32_t)further > marks[n].good || further % 9) {	/* or it is between the blocks that were marked */
		unsigned upto = marks[n].reach + 128;
		unsigned have = marks[n].good >= 0 && !(further % 9) && further < marks[n].far ? marks[n].far - further : 0;

		marks[n].from = block;
		marks[n].far = have = mark_blocks(block, have, upto);
		marks[n].good = have < upto ? (int32_t)have - 9 : 128;
	}
}
/* One of the blocks that begin in these 16 bytes is not the last one of its sample any more.  A program may use this memory for
 * something else and change it all the time: what any voice could reach behind it is marked now, and nobody asks again */
static void mark_further(unsigned a)
{
	unsigned reach = 0;

	for (int n = 0; n < 8; n++)
		if (marks[n].reach > reach)
			reach = marks[n].reach;
	place[a >> 4] &= (uint8_t)~LAST;
	mark(a & 0xfff0, 15 + 9 + reach, HEARD);
}
/* A sample that it had, or will have for a moment only: the chip has not come as far, and plays it with the higher pitch */
static void mark_older(int n)
{
	const uint8_t *r = &chip()->reg[n * 16];

	for (unsigned i = 1; i <= laters; i++)
		if (later[i].reg == n * 16 + SRCN)
			mark_sample(n, later[i].v);
	if (r[SRCN] != wrote[n * 16 + SRCN])
		mark_sample(n, r[SRCN]);
}
static void mark_voice(int n)
{
	unsigned top = wrote[PMON] & 1 << n ? 0x3fff : (wrote[n * 16 + PITCHH] & 0x3fu) << 8 | wrote[n * 16 + PITCHL];

	if (top)				/* or it has never been used, and stands still where the memory begins, as a rule */
		top |= 255;
	if (top > marks[n].top || !marks[n].top) {
		marks[n].top = top;
		marks[n].reach = (((LAG / 32 + 2) * top >> 16) + 3) * 9;	/* 16 samples are a block */
		marks[n].entry = ~0u;
		marks[n].good = -1;
		mark_older(n);
	}
	mark_sample(n, wrote[n * 16 + SRCN]);
	mark_block(n);
}
/* An instruction that begins in these 16 bytes, or up to those, may touch a port or the echo.  What is marked so is also in a
 * list: look() wants to know what lies in between */
static struct { uint16_t from, to; } rare[8];
static unsigned rares;
static void mark_code(unsigned from, unsigned to)
{
	if (to > 4096) {
		mark_code(0, to - 4096);
		to = 4096;
	}
	rare[rares].from = (uint16_t)from;
	rare[rares++].to = (uint16_t)to;
	while (from < to)
		place[from++] |= CODE;
}
/* Where the echo will read or write: from here up to there */
static void mark_echo(unsigned esa, unsigned at, unsigned end)
{
	unsigned from = (esa * 256 + at * 4) & 0xffff, n = (end - at) * 4, code;

	if (!(chip()->reg[FLG] & 0x20)) {
		mark(from, n, ECHO | ASK);
		code = ((from >> 4) - 1) & 4095;	/* one that begins before it may end in it */
		mark_code(code, code + ((from + n - 1) >> 4) - (from >> 4) + 2);
	} else
		mark(from, n, RING);
}
static uint8_t moving;			/* the echo is somewhere for the last time: soon less will be marked */
static int echo_moves(void)		/* a new place counts after the sample, a new length when the buffer begins again */
{
	const dsp_t *d = chip();

	return d->esa != d->reg[ESA] || (d->echo_at && d->echo_size > (d->reg[EDL] & 15u) << 9);
}
static void mark_table(void);
static void mark_all(void)
{
	dsp_t *const d = chip();
	unsigned at = d->echo_at, size = (d->reg[EDL] & 15u) << 9;

	memset(place, 0, 4096);
	memset(place + 4096, PORTS | ASK, 16);
	careful = everywhere = 0;
	spc.low = spc.high = 0;
	rares = 0;
	spc.plain = spc.to_plain = 0xf0;
	if (d->esa != d->reg[ESA])
		mark_echo(d->esa, at, at + 1);
	mark_echo(d->reg[ESA], 0, size ? size : 1);
	if (at)					/* until it begins again */
		mark_echo(d->reg[ESA], at, d->echo_size > at ? d->echo_size : at + 1);
	moving = (uint8_t)echo_moves();
	for (int n = 0; n < 8; n++) {
		if (!laters)				/* else a higher one may still be to come */
			marks[n].top = 0;
		marks[n].good = -1;
		marks[n].entry = ~0u;
	}
	mark_table();
	place[0x00f] |= PORTS | ASK;
	mark_code(0x00e, 0x010);
	mark_code(sn.apu.control & 0x80 ? 0xffb : 0xfff, 0x1000);
	if (sn.apu.control & 0x80)
		for (int i = 0xffc; i < 0x1000; i++)
			place[i] |= PORTS | ASK;
}

/* ---------------------------------------------------------------- what the SPC700 has done, while the chip was behind */

static uint32_t now;			/* the cycle of the chip that reads */

static void dsp_to(uint32_t clock);
static void note(unsigned a, uint32_t cycle)
{
	if (spc.noted == sizeof(notes) / sizeof(notes[0])) {
		dsp_to(cycle + 1);
		return;
	}
	notes[spc.noted].a = (uint16_t)a;
	notes[spc.noted].was = sn.apu.ram[a];
	notes[spc.noted].cycle = cycle;
	notes[spc.noted].before = NOTED(a);
	NOTED(a) = (uint16_t)++spc.noted;
}
static uint8_t sample(unsigned a)
{
	uint8_t v = sn.apu.ram[a &= 0xffff];

	if (spc.noted)
		for (unsigned i = NOTED(a); i && (int32_t)(notes[i - 1].cycle - now) >= 0; i = notes[i - 1].before)
			if (notes[i - 1].a == a)
				v = notes[i - 1].was;
	return v;
}


static int own(unsigned reg) { return (reg & 14) == ENVX || reg == ENDX; }	/* does the chip write it itself? */
/* the first or the last cycle of a sample in which the chip looks at a register that is for all: see dsp_at() */
static int looks(unsigned reg, int last)
{
	switch (reg) {
	case MVOLL: case EVOLL: return 28;
	case MVOLL + 16: case EVOLL + 16: return 29;
	case FLG: return last ? 31 : 0;
	case ENDX: return last ? 31 : -1;		/* it writes it, too */
	case EFB: return last ? 31 : 30;
	case PMON: case NON: case EON: return last ? 21 : 0;
	default: return (reg & 15) == FIR ? last ? 25 : 23 : 31;	/* nobody looks */
	}
}
static uint16_t waits[8];		/* so many samples until envelope() of a voice has something to do after one; 0: not known */
static uint8_t filter_is_here;
static void do_first(int list)
{
	unsigned i = later_first[list];

	if (list < ALL && (later[i].reg & 15) >= ADSR1)
		waits[list] = 0;
	if ((later[i].reg & 15) == FIR)
		filter_is_here = 0;
	dsp_write(later[i].reg, later[i].v);
	later_first[list] = later[i].next;
	waiting--;
}
static void do_later(uint32_t clock)		/* what was written up to this cycle */
{
	for (int k = 0; waiting && k < LISTS; k++)
		while (later_first[k] && (int32_t)(later[later_first[k]].cycle - clock) <= 0)
			do_first(k);
}
static void table_changed(unsigned a)		/* this byte of it is another one now */
{
	const uint8_t *r = sn.dsp.reg;
	unsigned number = ((a - wrote[DIR] * 256u) & 0xffff) >> 2;

	for (int n = 0; n < 8; n++)
		if (wrote[n * 16 + SRCN] == number || r[n * 16 + SRCN] == number)
			mark_sample(n, number);
	for (unsigned i = 1; i <= laters; i++)
		if ((later[i].reg & 15) == SRCN && later[i].v == number)
			mark_sample(later[i].reg >> 4, number);
}
/* The byte at a, which was this, is another one now, and place[] has said TABLE or LAST */
static void changed(unsigned a, unsigned what, unsigned was)
{
	if (what & TABLE)
		table_changed(a);
	if (what & LAST && was & ~(unsigned)sn.apu.ram[a] & 1)
		mark_further(a);
}
static void mark_table(void)			/* all of it */
{
	for (int n = 0; n < 8; n++) {
		mark_older(n);
		mark_voice(n);
	}
}

/* ---------------------------------------------------------------- the voices */

/* What the inner loops work with: all of it together fits into one way of the data cache, and nothing gets in the way of the
 * others */
static struct {
	uint32_t ops[256];		/* for spc_mips.S: where the code for each instruction is, and its cycles */
	int16_t nowhere[MANY][2];	/* samples that nobody takes any more */
	uint8_t bytes[MANY][4];
	int16_t wave[8 + MANY * 4];	/* the samples of a voice, 1000h each; at a multiple of 16 * MANY */
	/* The sums of the voices, and what becomes of them.  sound_mips.S knows where each of these is */
	struct {
		int16_t old[8][2];	/* what the filter got last, the oldest first */
		uint32_t sums[2][MANY];	/* left and, in the upper half, right; 32768 is silence.  The same for the echo */
		uint8_t *ring;		/* where the next sample of the echo lies */
		uint32_t *dry, *wet, *end;	/* its sums: what is heard, up to end, and what goes into the echo */
		int16_t *to;
		int back, main[2], echo[2];	/* volumes */
		int by[8];		/* the filter */
		int ahead[2][8];	/* what the samples that it has add to the next seven; the last one: what it gave last */
	} mixer;
	int16_t outs[MANY], noises[MANY];	/* of the voice before, if it shakes the next one */
	uint32_t places[MANY + 1];
	struct { int16_t by[4]; } weights[256] __attribute__((aligned(2048)));	/* the four numbers for one place together */
} desk __attribute__((aligned(8192)));
#ifdef SOUND_ASM
/* Here, and not above: so it lies in the hole before the desk, and there not where machine.c has what it needs all the time:
 * the two take turns, and would push each other out of the data cache */
struct spc spc __attribute__((aligned(1024)));
#endif
static int peak;			/* no sum is further from silence so far, or it is above 32767 */
static int in_block;			/* so many samples in one go */
static int apart;			/* 0: so far all voices that are heard have an echo, so that the sums are the same */
static uint8_t loud;			/* voices with a sample beyond LIMIT among the last eight */
#define LIMIT 16368			/* sums of four samples up to this one never turn over: see between() */

#define NEVER 30000
static inline __attribute__((always_inline))
int envelope_waits(const voice_t *v, const uint8_t *r, unsigned tick)		/* tick: of this sample */
{
	int rate, gain = r[GAIN], level = v->level, floor = 0;	/* floor: what bent is when it goes down and cannot any more */

	if (v->phase == ATTACK && level >= 0x7e0)
		return 1;
	if (v->phase == DECAY && level <= (((r[ADSR1] & 0x80 ? r[ADSR2] : gain) >> 5) + 1) * 0x100)
		return 1;
	if (r[ADSR1] & 0x80) {
		rate = v->phase == ATTACK ? (r[ADSR1] & 15) * 2 + 1 : v->phase == DECAY ? (r[ADSR1] >> 4 & 7) * 2 + 16 : r[ADSR2] & 31;
		if (v->phase == ATTACK)
			floor = -1;
	} else if (gain & 0x80) {
		rate = gain & 31;
		floor = gain & 0x40 ? -1 : gain & 0x20 ? 0 : -32 & 0x7ff;
	} else
		return level == gain * 16 && v->bent == level ? NEVER : 1;
	if (!rate || (!level && v->bent == floor))
		return NEVER;
	tick %= every[rate];
	return tick ? (int)(every[rate] - tick) + 1 : 1;
}

/* where the voice goes in one go: from sample i on, at the place at; each time it goes on by step, or if that is not
 * always the same, places[] says where it is */
static struct { uint32_t at, step; int i, shaken; } way;
static int when(int group)			/* the sample that makes the voice need this group of four */
{
	uint32_t far = (group + 1u) << 14;
	int i = way.i;

	if (!way.shaken)
		return i + (int)((far - way.at - 1) / way.step);
	while (desk.places[i + 1] < far)
		i++;
	return i;
}
/* The next samples of a voice, in groups of four, behind the eight that are at to[-8].  Gives back in which group it ended,
 * without another round; or -1 */
#define TOO_LOUD(S) ((unsigned)((S) + LIMIT) > 2 * LIMIT)
static __attribute__((noinline)) int decode_many(int n, int groups, int16_t *to)
{
	dsp_t *const d = chip();
	/* filter 1 is old + (-old >> 4), 2 is old * 2 + (old * -3 >> 5) - older + (older >> 4), 3 has -13 >> 6 and * 3 >> 4.
	 * What is rounded down can be added before: 15 / 16, 61 / 32 and 115 / 64 of the old one */
	static const int8_t with_old[4] = { 0, 60, 122, 115 }, with_older[4] = { 0, 0, -15, -13 };
	voice_t *v = &d->v[n];
	const uint8_t *ram = sn.apu.ram;
	uint32_t block = v->block, part = v->part;
	unsigned entry = d->reg[DIR] * 256u + d->reg[n * 16 + SRCN] * 4u;
	int old = to[-1], older = to[-2], ended = -1, group = 0, high = 0;

	do {
		const uint8_t *p = ram + block;
		uint8_t round[9];
		int head = *p, shift = 29 - (head >> 4), much = 4 - (int)part, by_old, by_older, s;
		int32_t two;
		int16_t *end;

		CHIP_READS(block, HEARD);
		CHIP_READS((block + 8) & 0xffff, HEARD);
		if (head & 1)
			CHIP_READS(entry, TABLE);
		if (much > groups - group)
			much = groups - group;
		if (spc.noted && (NOTED(block) | NOTED(block + 8) | (head & 1 ? NOTED(entry) : 0))) {
			int phase = v->phase, level = v->level;	/* something is rare here: each four of them at their time */

			v->block = (uint16_t)block;
			v->part = (uint8_t)part;
			memcpy(v->s, to - 8, sizeof(v->s));
			do {
				now = heard + 32 * (unsigned)when(group) + 3 * (unsigned)n;
				v->phase = SUSTAIN;
				decode(v, n);
				if (v->phase == RELEASE && ended < 0)
					ended = group;
				for (int i = 4; i < 8; i++) {
					*to++ = v->s[i];
					high |= TOO_LOUD(v->s[i]);
				}
				group++;
			} while (--much);
			v->phase = (uint8_t)phase;
			v->level = (int16_t)level;
			block = v->block;
			part = v->part;
			old = to[-1];
			older = to[-2];
			continue;
		}
		if (head & 1 && !part) {
			d->reg[ENDX] |= (uint8_t)(1 << n);
			if (!(head & 2) && ended < 0)
				ended = group;
		}
		if (__builtin_expect(shift < 17 || block > 0xfff7, 0)) {
			int keep = 0xff;

			if (shift < 17) {		/* of each sample only the sign counts: -2048 or 0 */
				keep = 0x88;
				shift = 20;
			}
			for (unsigned i = 1; i < sizeof(round); i++)	/* it goes on where the memory begins */
				round[i] = (uint8_t)(ram[(block + i) & 0xffff] & keep);
			p = round;
		}
		by_old = with_old[head >> 2 & 3];
		by_older = with_older[head >> 2 & 3];
		p += 1 + part * 2;
		group += much;
		part += (unsigned)much;
		end = to + much * 4;
/* two samples in each byte.  Most of them are far from where they would be cut off */
#define ONE(NIBBLE, OLD, OLDER) \
		s = ((NIBBLE) >> shift) + (OLD * by_old >> 6) + (OLDER * by_older >> 4); \
		if (__builtin_expect(TOO_LOUD(s), 0)) { \
			s = (int16_t)((uint32_t)clamp16(s) << 1) >> 1; \
			high = 1; \
		}
		do {
			two = (int32_t)((uint32_t)*p++ << 24);
			ONE(two & (int32_t)0xf0000000, old, older)
			to[0] = (int16_t)(older = s);
			ONE((int32_t)((uint32_t)two << 4), older, old)
			to[1] = (int16_t)(old = s);
		} while ((to += 2) != end);
#undef ONE
		if (part == 4) {
			part = 0;
			block = head & 1 ? word(entry + 2) : (block + 9) & 0xffff;
		}
	} while (group < groups);
	v->block = (uint16_t)block;
	v->part = (uint8_t)part;
	if (high)
		loud |= (uint8_t)(1 << n);
	return ended;
}

/* The usual voice, many samples from the place at in wave[]: into the sum, or into both.  No sum of four samples can turn
 * over here (loud), nor can one of the voices (peak).  Both sides are added at once.  Gives back the last sample. */
#ifdef SOUND_ASM				/* sound_mips.S */
int sound_voice(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from,
		const void *by);
int sound_voice_twice(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from,
		      const void *by);
/* here a sum of four samples may turn over, and one of the voices, and the level goes down by less from sample to sample */
int sound_voice_loud(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from,
		     const void *by, int less);
#else
static inline int sound_voices(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from, int twice)
{
	int left = (int8_t)volumes[VOLL], right = (int8_t)volumes[VOLR], out;

	do {
		const int16_t *s = from + (at >> 12), *w = desk.weights[at >> 4 & 255].by;
		uint32_t both;

		out = ((w[0] * s[0] >> 10) + (w[1] * s[1] >> 10) + (w[2] * s[2] >> 10) + (w[3] * s[3] >> 10)) >> 1;
		at += step;
		out = out * level >> 11;
		both = (uint32_t)(out * left >> 6) + ((uint32_t)(out * right >> 6) << 16);
		sum[0] += both;
		if (twice)
			sum[MANY] += both;
	} while (sum++, --many);
	return out;
}
static int sound_voice(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from,
		       const void *by)
{
	(void)by;
	return sound_voices(at, step, level, volumes, sum, many, from, 0);
}
static int sound_voice_twice(uint32_t at, uint32_t step, int level, const uint8_t *volumes, uint32_t *sum, int many, const int16_t *from,
			     const void *by)
{
	(void)by;
	return sound_voices(at, step, level, volumes, sum, many, from, 1);
}
#endif
/* A voice that shakes the next one, or is shaken itself, as long as no sum can turn over: the same, but its samples stay in
 * outs[], too.  Here a sum of four samples may turn over, and the level goes down by less from sample to sample */
static inline __attribute__((always_inline))
int voice_shakes(uint32_t at, uint32_t step, int level, int less, const uint8_t *volumes, int i, int many, int twice, int shaken)
{
	int left = (int8_t)volumes[VOLL], right = (int8_t)volumes[VOLR], out;
	uint32_t *sum = &desk.mixer.sums[0][i];
	const uint32_t *place = desk.places + i;
	int16_t *to = desk.outs + i;

	do {
		const int16_t *s, *w;
		uint32_t both;

		if (shaken)
			at = *place++;
		s = desk.wave + (at >> 12);
		w = desk.weights[at >> 4 & 255].by;
		out = (int16_t)((w[0] * s[0] >> 10) + (w[1] * s[1] >> 10) + (w[2] * s[2] >> 10)) + (w[3] * s[3] >> 10);
		if (__builtin_expect((uint32_t)(out + 32768) >> 16, 0))
			out = clamp16(out);
		at += step;
		*to++ = (int16_t)(out = (out >> 1) * level >> 11);
		level -= less;
		both = (uint32_t)(out * left >> 6) + ((uint32_t)(out * right >> 6) << 16);
		sum[0] += both;
		if (twice)
			sum[MANY] += both;
	} while (sum++, --many);
	return out;
}
static __attribute__((noinline)) int voice_shaken(int level, int less, const uint8_t *volumes, int i, int many, int twice)
{
	return voice_shakes(0, 0, level, less, volumes, i, many, twice, 1);
}
static __attribute__((noinline))
int voice_shaking(uint32_t at, uint32_t step, int level, int less, const uint8_t *volumes, int i, int many, int twice)
{
	return voice_shakes(at, step, level, less, volumes, i, many, twice, 0);
}
/* Every other voice, in two steps: into outs[], and that into one of the sums */
static __attribute__((noinline)) int voice_out(uint32_t at, uint32_t step, int level, int less, int noise, int i, int many)
{
	int out = 0;

	for (int end = i + many; i < end; i++) {
		if (way.shaken)
			at = desk.places[i];
		if (noise)
			out = desk.noises[i];
		else {
			const int16_t *s = desk.wave + (at >> 12), *w = desk.weights[at >> 4 & 255].by;

			out = (int16_t)((w[0] * s[0] >> 10) + (w[1] * s[1] >> 10) + (w[2] * s[2] >> 10));
			out = clamp16(out + (w[3] * s[3] >> 10)) >> 1;
		}
		at += step;
		desk.outs[i] = (int16_t)(out = out * level >> 11);
		level -= less;
	}
	return out;
}
static __attribute__((noinline)) void out_mix(const int16_t *out, int left, int right, uint32_t *sum, int many)
{
	for (; many; many--) {
		int l = (int)(*sum & 0xffff) + (*out * left >> 6), r = (int)(*sum >> 16) + (*out * right >> 6);

		if ((l | r) >> 16) {
			l = l < 0 ? 0 : l > 65535 ? 65535 : l;
			r = r < 0 ? 0 : r > 65535 ? 65535 : r;
		}
		*sum++ = (uint32_t)l | (uint32_t)r << 16;
		out++;
	}
}
/* how far the loudest of these is from silence, which is 0 or 32768 */
static int quieter(const uint32_t *sum)		/* is no sum of the block further from silence than 16384?  Both sides at once */
{
	uint32_t any = 0;

	for (const uint32_t *end = sum + in_block; sum != end; sum++)
		any |= *sum - 0x40004000;		/* what the lower half takes from the upper one does not matter: then it is no */
	return !(any & 0x80008000);
}
static __attribute__((noinline)) int loudest(const int16_t *s, int many, int silence)
{
	int most = 0;

	for (const int16_t *end = s + many; s != end; s++) {
		int d = abs((int16_t)(*s ^ silence));

		if (d > most)
			most = d;
	}
	return most;
}

/* Samples i to end of a voice that has begun, with nothing written to its registers in between.  Gives back the last one */
static __attribute__((noinline)) int voice_run(int n, int i, int end, int keep)
{
	dsp_t *const d = chip();
	voice_t *v = &d->v[n];
	const uint8_t *r = &d->reg[n * 16];
	int bit = 1 << n, groups, ended = -1, stop = end, out = 0, was = loud & bit, noise, echo, volume, most = 0, looked = 0;
	int before = peak;				/* peak without this voice; most: of its samples; both only as good as needed */
	uint32_t at = v->at, step = (r[PITCHH] & 0x3fu) << 8 | r[PITCHL], far;

	way.shaken = n && d->reg[PMON] & bit;
	if (way.shaken) {
		far = at;
		for (int k = i; k < end; k++) {
			uint32_t go = step * ((desk.outs[k] >> 4) + 0x400u) >> 10;

			desk.places[k] = far;
			far += go > 0x3fff ? 0x3fff : go;	/* four samples are the most */
		}
		desk.places[end] = far;
	} else
		far = at + step * (unsigned)(end - i);
	groups = (int)(far >> 14);
	memcpy(desk.wave, v->s, sizeof(v->s));
	if (groups) {
		way.at = at;
		way.step = step;
		way.i = i;
		loud &= (uint8_t)~bit;
		ended = decode_many(n, groups, desk.wave + 8);
		was |= loud & bit;
		if (groups < 2)
			loud |= (uint8_t)was;
		memcpy(v->s, desk.wave + groups * 4, sizeof(v->s));
		if (ended >= 0)
			stop = when(ended) + 1;
	}
	v->at = far & 0x3fff;
	noise = d->reg[NON] & bit;
	echo = d->reg[EON] & bit;
	volume = abs((int8_t)r[VOLL]) > abs((int8_t)r[VOLR]) ? abs((int8_t)r[VOLL]) : abs((int8_t)r[VOLR]);
	while (i < stop) {
		int level = v->level, less = 0, many;

		if (v->phase == RELEASE) {		/* each sample is 8 lower */
			if (!level)
				break;
			less = 8;
			many = (level + 7) >> 3;
		} else {
			if (!waits[n])
				waits[n] = (uint16_t)envelope_waits(v, r, d->tick + (unsigned)i);
			many = waits[n];
		}
		if (many > stop - i)
			many = stop - i;
		if (level) {
			int high = (level * volume >> 3) + 2;	/* so much louder the sum can get: samples have 15 bits */

			if (!echo && !apart && !(d->reg[FLG] & 0x20)) {
				apart = 1;		/* the first one without echo: from here on two sums */
				memcpy(desk.mixer.sums[1], desk.mixer.sums[0], sizeof(desk.mixer.sums[0]));
			}
			if (before + high > 32767 && !(was || noise)) {	/* too loud?  Then look how loud it really is */
				if (!most)
					most = loudest(desk.wave, 8 + groups * 4, 0) + 32;
				high = ((most * level >> 11) + 1) * volume / 64 + 2;
				if (before + high > 32767 && !looked) {
					looked = 1;
					peak = 16384;		/* mostly this is enough, and soon seen */
					if (high > 32767 - peak || !quieter(desk.mixer.sums[0]) || (apart && !quieter(desk.mixer.sums[1]))) {
						peak = loudest((int16_t *)desk.mixer.sums[0], 2 * in_block, -32768);
						if (apart && (before = loudest((int16_t *)desk.mixer.sums[1], 2 * in_block, -32768)) > peak)
							peak = before;
					}
					before = peak;
				}
			}
			if (peak < before + high)
				peak = before + high;
			if (before + high <= 32767 && !(noise || way.shaken || keep || was || less))
				out = (echo && apart ? sound_voice_twice : sound_voice)(at, step, level, r, &desk.mixer.sums[0][i], many, desk.wave, desk.weights);
			else if (before + high <= 32767 && way.shaken && !noise)
				out = voice_shaken(level, less, r, i, many, echo && apart);
			else if (before + high <= 32767 && keep && !noise)
				out = voice_shaking(at, step, level, less, r, i, many, echo && apart);
#ifdef SOUND_ASM
			else if (!(noise || way.shaken || keep)) {
				out = sound_voice_loud(at, step, level, r, &desk.mixer.sums[0][i], many, desk.wave, desk.weights, less);
				if (echo && apart)
					sound_voice_loud(at, step, level, r, &desk.mixer.sums[1][i], many, desk.wave, desk.weights, less);
			}
#endif
			else {
				out = voice_out(at, step, level, less, noise, i, many);
				out_mix(desk.outs + i, (int8_t)r[VOLL], (int8_t)r[VOLR], &desk.mixer.sums[0][i], many);
				if (echo && apart)
					out_mix(desk.outs + i, (int8_t)r[VOLL], (int8_t)r[VOLR], &desk.mixer.sums[1][i], many);
			}
		} else {
			out = 0;
			if (keep)
				memset(desk.outs + i, 0, (size_t)many * sizeof(desk.outs[0]));
		}
		at += step * (unsigned)many;
		i += many;
		if (less)
			v->level = (int16_t)(level > 8 * many ? level - 8 * many : 0);
		else if (!(waits[n] = (uint16_t)(waits[n] - many)))
			envelope(v, r, d->tick + (unsigned)i - 1);
	}
	if (ended >= 0) {
		v->phase = RELEASE;
		v->level = 0;
	}
	if (i < end) {
		out = 0;
		if (keep)
			memset(desk.outs + i, 0, (size_t)(end - i) * sizeof(desk.outs[0]));
	}
	return out;
}
/* one voice, many samples; keep: the next one is shaken by it */
static void voice_block(int n, int many, int keep)
{
	dsp_t *const d = chip();
	voice_t *v = &d->v[n];
	uint8_t *r = &d->reg[n * 16];
	int i = 0, out = 0;

	if (d->reg[FLG] & 0x80) {
		v->phase = RELEASE;
		v->level = 0;
	}
	do {
		int to = many;

		while (later_first[n]) {		/* it looks at its registers in cycle 3n */
			unsigned k = later_first[n];
			int from = ((int)(later[k].cycle - heard) - 3 * n + 31) >> 5;

			if (from > i) {
				if (from < to)
					to = from;
				break;
			}
			do_first(n);
		}
		for (; v->start && i < to; i++) {
			v->start--;
			now = heard + 32u * (unsigned)i + 3u * (unsigned)n;
			if (v->start == 4) {
				v->block = begins_at(n, 0);
				v->part = 0;
				v->at = 0;
			} else if (v->start < 2)
				decode(v, n);
			loud |= (uint8_t)(1 << n);
			if (keep)
				desk.outs[i] = 0;
			out = 0;
		}
		if (i < to)
			out = voice_run(n, i, to, keep);
		i = to;
	} while (i < many);
	v->out = (int16_t)out;
	r[ENVX] = (uint8_t)(v->level >> 4);
	r[OUTX] = (uint8_t)(out >> 7);
}

/* ---------------------------------------------------------------- echo and volume */

static uint8_t old_is_here;		/* the last eight are in mixer.old and not in sn.dsp.fir */
static uint16_t old_at[8];		/* or only where they are, for so many of them: nobody hears the echo, and it does not write */
static uint8_t behind;
static uint8_t taps, ahead_is_here;		/* so many numbers of the filter, the others are 0 */

static int filter(int side)
{
	int t = 0;

	for (int i = 0; i < 7; i++)
		t += desk.mixer.old[i][side] * desk.mixer.by[i] >> 6;
	return clamp16((int16_t)t + (desk.mixer.old[7][side] * desk.mixer.by[7] >> 6)) & ~1;
}
/* The samples that nobody needed so far.  It must be as if they had been read at their time, before anything changes */
static void old_now(void)
{
	if (!behind)
		return;
	for (int i = 8 - behind; i < 8; i++)
		for (unsigned side = 0; side < 2; side++) {
			now = heard - 32 * (unsigned)(8 - i) + 23 + 2 * side;
			desk.mixer.old[i][side] = (int16_t)((int16_t)(sample(old_at[i] + 2 * side) | sample(old_at[i] + 2 * side + 1) << 8) >> 1);
		}
	behind = ahead_is_here = 0;
	for (int side = 0; side < 2; side++)
		sn.dsp.heard[side] = filter(side);
}
static void old_to(int here)
{
	old_now();
	ahead_is_here = 0;
	if (here == old_is_here)
		return;
	for (int i = 0; i < 16; i++) {
		int16_t *a = &desk.mixer.old[i & 7][i >> 3], *b = &sn.dsp.fir[i >> 3][(sn.dsp.fir_at + i) & 7];

		if (here)
			*a = *b;
		else
			*b = *a;
	}
	old_is_here = (uint8_t)here;
}
static void filter_new(void)
{
	taps = 0;
	for (int i = 0; i < 8; i++)
		if ((desk.mixer.by[i] = (int8_t)sn.dsp.reg[FIR + 16 * i]) != 0)
			taps = (uint8_t)(i + 1);
	filter_is_here = 1;
	ahead_is_here = 0;
}
/* The left or the right side: the filter, then the echo for later, then what is heard.  What the filter gets goes to the
 * place of the sum, which is not needed any more: so the last ones always lie before the next sum */
static __attribute__((noinline)) void one_side(int side, int writes)
{
	int volume = desk.mixer.main[side], echo = desk.mixer.echo[side], back = desk.mixer.back, got;
	const uint16_t *dry = (uint16_t *)desk.mixer.dry + side, *wet = (uint16_t *)desk.mixer.wet + side, *end = (uint16_t *)desk.mixer.end + side;
	int16_t *ring = (int16_t *)desk.mixer.ring + side, *to = desk.mixer.to + side, *is = (int16_t *)desk.mixer.dry + side;
	const int *by = desk.mixer.by;

	do {
		int t = *ring >> 1, sum = *dry - 32768, sum2 = *wet - 32768;

		*is = (int16_t)t;
		got = (is[-14] * by[0] >> 6) + (is[-12] * by[1] >> 6) + (is[-10] * by[2] >> 6) + (is[-8] * by[3] >> 6) + (is[-6] * by[4] >> 6) +
		      (is[-4] * by[5] >> 6) + (is[-2] * by[6] >> 6);
		got = clamp16((int16_t)got + (t * by[7] >> 6)) & ~1;
		if (writes)
			*ring = (int16_t)(clamp16(sum2 + (int16_t)(got * back >> 7)) & ~1);
		*to = (int16_t)clamp16((int16_t)(sum * volume >> 7) + (int16_t)(got * echo >> 7));
		ring += 2;
		is += 2;
		wet += 2;
		to += 2;
	} while ((dry += 2) != end);
	desk.mixer.ahead[side][7] = got;
}
#ifdef SOUND_ASM				/* sound_mips.S.  Not for volumes of -128 */
void sound_mix_first(void *);		/* only the first number of the filter is not 0: both sides */
void sound_mix_all(void *, int side);
/* what the last seven samples add to the next ones */
static void filter_ahead(void)
{
	_Static_assert(offsetof(__typeof__(desk.mixer), sums) == 32 && offsetof(__typeof__(desk.mixer), ring) == 32 + 8 * MANY &&
		       offsetof(__typeof__(desk.mixer), ahead) == 104 + 8 * MANY && offsetof(__typeof__(desk), wave) % (16 * MANY) == 0,
		       "sound_mips.S knows other places");
	for (int side = 0; side < 2; side++)
		for (int j = 0; j < 7; j++) {
			int t = 0;

			for (int i = 0; i < 7 - j; i++)
				t += desk.mixer.old[i + j + 1][side] * desk.mixer.by[i] >> 6;
			desk.mixer.ahead[side][j] = t;
		}
	ahead_is_here = 1;
}
#endif
static void mix_some(int writes)		/* up to mixer.end */
{
#ifdef SOUND_ASM
	const int *volumes = &desk.mixer.back;		/* and main[] and echo[] behind it */

	if (writes && volumes[0] != -128 && volumes[1] != -128 && volumes[2] != -128 && volumes[3] != -128 && volumes[4] != -128 &&
	    (taps > 1 || desk.mixer.by[0] != -128)) {
		if (taps < 2) {
			sound_mix_first(&desk.mixer);
			ahead_is_here = 0;
			return;
		}
		if (!ahead_is_here)
			filter_ahead();
		sound_mix_all(&desk.mixer, 0);
		sound_mix_all(&desk.mixer, 1);
		return;
	}
	ahead_is_here = 0;
#endif
	one_side(0, writes);
	one_side(1, writes);
}
static void mix_dry(int16_t *to, int many)	/* the echo gives nothing: only the voices, from mixer.dry on */
{
	int left = desk.mixer.main[0], right = desk.mixer.main[1];
	const uint16_t *dry = (uint16_t *)desk.mixer.dry, *end = dry + 2 * many;

	do {
		to[0] = (int16_t)((dry[0] - 32768) * left >> 7);
		to[1] = (int16_t)((dry[1] - 32768) * right >> 7);
		to += 2;
	} while ((dry += 2) != end);
}
static int is_empty(const int16_t *ring, int many)
{
	int any = 0;

	for (const int16_t *end = ring + 2 * many; ring != end; ring += 2)
		any |= ring[0] | ring[1];
	return !any;
}
/* for all samples in the sums */
static void mix_block(int many)
{
	dsp_t *const d = chip();
	const uint8_t *r = d->reg;
	int writes = !(r[FLG] & 0x20), room = SOUND_MOST - (int)snes_sounds;
	int16_t *to = room >= many ? snes_sound[snes_sounds] : desk.nowhere[0];
	unsigned next = d->echo_at, size = d->echo_size, most = (r[EDL] & 15u) << 9;

	if (!old_is_here)
		old_to(1);
	if (!filter_is_here)
		filter_new();
	desk.mixer.main[0] = (int8_t)r[MVOLL];
	desk.mixer.main[1] = (int8_t)r[MVOLL + 16];
	if (!writes && !r[EVOLL] && !r[EVOLL + 16]) {	/* nobody hears it: only what stays */
		int first, keep = 8 - many;

		desk.mixer.dry = desk.mixer.sums[0];
		mix_dry(to, many);
		if (!next)				/* as echo_next() */
			size = most;
		first = size > next ? (int)(size - next) : 1;	/* then the echo begins again */
		for (int i = 0; i < 8; i++)
			if (i < keep) {
				desk.mixer.old[i][0] = desk.mixer.old[i + many][0];
				desk.mixer.old[i][1] = desk.mixer.old[i + many][1];
				old_at[i] = old_at[i + many];
			} else {
				int k = i - keep;

				old_at[i] = (uint16_t)(r[ESA] * 256u + 4 * (k < first ? next + (unsigned)k : most ? (unsigned)(k - first) : 0));
			}
		behind = (uint8_t)(behind + many > 8 ? 8 : behind + many);
		if (many > first)
			size = most;
		next = many < first ? next + (unsigned)many : most ? (unsigned)(many - first) : 0;
	} else {
		int empty = writes && (!r[EON] || !peak);	/* nothing comes in.  If nothing is in there either, it stays so */

		old_now();
		if (empty)
			empty = is_empty(desk.mixer.old[0], 8);
		desk.mixer.back = (int8_t)r[EFB];
		desk.mixer.echo[0] = (int8_t)r[EVOLL];
		desk.mixer.echo[1] = (int8_t)r[EVOLL + 16];
		for (int i = 0, n; i < many; i += n) {	/* until the echo begins again, or the memory */
			unsigned a = (r[ESA] * 256u + next * 4) & 0xffff;

			n = many - i;
			if (!next)
				size = most;
			if (next + (unsigned)n > size)
				n = size > next ? (int)(size - next) : 1;
			if (a + (unsigned)n * 4 > 65536)
				n = (int)(65536 - a) / 4;
			CHIP_READS(a, RING | ECHO);
			CHIP_READS(a + (unsigned)n * 4 - 1, RING | ECHO);
			desk.mixer.ring = sn.apu.ram + a;
			if (spc.noted && !writes) {
				for (int k = 0; k < n; k++)
					for (unsigned j = 0; j < 4; j++) {
						now = heard + 32u * (unsigned)(i + k) + 23 + (j & 2);
						desk.bytes[k][j] = sample(a + (unsigned)k * 4 + j);
					}
				desk.mixer.ring = desk.bytes[0];
			}
			desk.mixer.dry = &desk.mixer.sums[0][i];
			desk.mixer.wet = &desk.mixer.sums[apart][i];
			desk.mixer.end = &desk.mixer.sums[0][i + n];
			desk.mixer.to = to + 2 * i;
			if (empty && (empty = is_empty((int16_t *)desk.mixer.ring, n)) != 0) {
				mix_dry(desk.mixer.to, n);
				memset(desk.mixer.dry, 0, (size_t)n * 4);	/* what the filter has got */
				memset(desk.mixer.ahead, 0, sizeof(desk.mixer.ahead));
				ahead_is_here = 0;
			} else
				mix_some(writes);
			if ((next += (unsigned)n) >= size)
				next = 0;
		}
		memmove(desk.mixer.old, (uint8_t *)desk.mixer.old + 4 * many, sizeof(desk.mixer.old));	/* they go on in the sums */
		d->heard[0] = desk.mixer.ahead[0][7];
		d->heard[1] = desk.mixer.ahead[1][7];
	}
	if (r[FLG] & 0x40)
		memset(to, 0, (size_t)many * sizeof(desk.nowhere[0]));
	d->half_out = to[2 * many - 2];
	if (room < many) {
		memcpy(snes_sound[snes_sounds], desk.nowhere, (size_t)room * sizeof(desk.nowhere[0]));
		snes_sounds = SOUND_MOST;
	} else
		snes_sounds += (unsigned)many;
	d->echo_at = (uint16_t)next;
	d->echo_size = (uint16_t)size;
	d->fir_at = (uint8_t)((d->fir_at + many) & 7);
}

/* ---------------------------------------------------------------- the sound chip */

/* KON and KOFF are looked at in the last cycle of every other sample.  So many samples until that changes something, or
 * more than many */
static int until_keys(int many)
{
	int i = sn.dsp.half, playing = 0;

	for (int n = 0; n < 8; n++)
		if (sn.dsp.v[n].phase != RELEASE)
			playing |= 1 << n;
	while (i < many) {
		unsigned k;
		int from;

		while ((k = later_first[KEYS]) != 0 && (from = (int)(later[k].cycle - heard) >> 5) <= i)
			do_first(KEYS);
		if (sn.dsp.kon | (sn.dsp.reg[KOFF] & playing))
			return i + 1;
		if (!k)
			break;
		i += (from - i + 1) & ~1;
	}
	return NEVER;
}
/* whole samples; gives back how many it did */
static int dsp_block(int many)
{
	dsp_t *const d = chip();
	int soon, rate = d->reg[FLG] & 31, tick = d->tick;

	if (d->esa != d->reg[ESA])		/* the echo moves after the first one */
		many = 1;
	soon = until_keys(many);
	if (soon <= many)
		many = soon;
	in_block = many;
	apart = !d->reg[EON] && !(d->reg[FLG] & 0x20);
	peak = 0;
	for (uint32_t *sum = desk.mixer.sums[0], *end = sum + many; sum < end; sum += 4) {	/* some more do not matter */
		sum[0] = sum[1] = sum[2] = sum[3] = 0x80008000;
		if (apart)
			sum[MANY] = sum[MANY + 1] = sum[MANY + 2] = sum[MANY + 3] = 0x80008000;
	}
	if (rate || d->reg[NON]) {
		int to = rate ? (int)(every[rate] - (unsigned)tick % every[rate]) : NEVER, noise = d->noise;

		if (d->reg[NON])
			for (int i = 0, k = to; i < many; i++) {	/* what each sample of this block gets */
				desk.noises[i] = (int16_t)noise;
				if (!--k) {
					k = every[rate];
					noise = next_noise(noise);
				}
			}
		else
			for (; to <= many; to += every[rate])
				noise = next_noise(noise);
		d->noise = (int16_t)noise;
	}
	for (int n = 0; n < 8; n++)
		voice_block(n, many, d->reg[PMON] & 2 << n);
	if (d->esa != d->reg[ESA]) {
		uint8_t esa = d->reg[ESA];

		d->reg[ESA] = d->esa;
		mix_block(1);
		d->reg[ESA] = d->esa = esa;
	} else
		mix_block(many);
	d->tick = (uint16_t)(tick + many >= 30720 ? tick + many - 30720 : tick + many);
	d->half ^= many & 1;
	if (soon == many) {
		keys();
		memset(waits, 0, sizeof(waits));
	}
	return many;
}

/* Careful: a block of samples does the voices first and then the echo, which may write something that a voice reads later in the
 * same block.  Then it has to be over before.  So many samples it may have; that can be less than need be, but one at least. */
static struct { unsigned at[2], n[2], first; } echo;	/* here it writes: until it begins again, and then */
static int echo_writes(unsigned a, unsigned n)	/* the first sample in which it writes to one of these bytes */
{
	for (int i = 0; i < 2; i++) {
		unsigned further = (a - echo.at[i]) & 0xffff;

		if (further >= echo.n[i] && ((echo.at[i] - a) & 0xffff) < n)
			further = 0;
		if (further < echo.n[i])
			return (int)((i ? echo.first : 0) + further / 4);
	}
	return NEVER;
}
/* A byte that says where a voice goes on, as the chip sees it in this cycle.  If the SPC700 has written over it since then, that
 * counts from a sample on, and the block must be over before */
static unsigned as_now(unsigned a, uint32_t clock, int *many)
{
	unsigned v = sn.apu.ram[a &= 0xffff];

	if (spc.noted)
		for (unsigned i = NOTED(a); i && (int32_t)(notes[i - 1].cycle - clock) >= 0; i = notes[i - 1].before)
			if (notes[i - 1].a == a) {
				int same = (int)((notes[i - 1].cycle - clock) >> 5) + 1;

				v = notes[i - 1].was;
				if (same < *many)
					*many = same;
			}
	return v;
}
static void echo_goes(int many)			/* in the next samples */
{
	const dsp_t *d = chip();
	unsigned next = d->echo_at, size = d->echo_size, most = (d->reg[EDL] & 15u) << 9;

	if (!next)				/* as echo_next() */
		size = most;
	echo.first = size > next ? size - next : 1;
	echo.at[0] = d->esa * 256u + next * 4;
	echo.n[0] = (echo.first < (unsigned)many ? echo.first : (unsigned)many) * 4;
	echo.at[1] = d->esa * 256u;
	echo.n[1] = echo.first < (unsigned)many ? (most ? most : 1) * 4 : 0;
}
/* The SPC700 reads or writes a byte of the echo's buffer in this cycle.  Must the chip come first?  Not if the echo comes there
 * only later, as for a program that fills the buffer or clears it */
static __attribute__((noinline)) int echo_first(unsigned a, uint32_t clock)
{
	const dsp_t *d = chip();

	if (d->esa != d->reg[ESA])
		return 1;
	echo_goes(((int)(clock - heard) >> 5) + 2);
	return echo_writes(a, 1) != NEVER;
}
static __attribute__((noinline)) int before_echo(int many)
{
	dsp_t *const d = chip();

	if (d->reg[FLG] & 0x20 || d->esa != d->reg[ESA])	/* it does not write, or dsp_block() does only one sample */
		return many;
	echo_goes(many);
	for (int k = 0; k < 8; k++) {
		const voice_t *v = &d->v[k];
		const uint8_t *r = &d->reg[k * 16];
		uint32_t at = v->at, clock = heard + 3 * (unsigned)k, step, far;
		unsigned high = r[PITCHH] & 0x3f, low = r[PITCHL], number = r[SRCN], block = v->block, left = 4u - v->part, entry;
		int other = NEVER;		/* from that sample on it has another number */

		for (unsigned i = later_first[k]; i; i = later[i].next) {	/* of the pitches that it will have the highest */
			unsigned reg = later[i].reg & 15, value = later[i].v;
			int from = ((int)(later[i].cycle - clock) + 31) >> 5;

			if (reg == PITCHH && (value & 0x3f) > high)
				high = value & 0x3f;
			else if (reg == PITCHL)
				low = 255;
			else if (reg == SRCN && from < 1)
				number = value;
			else if (reg == SRCN && other == NEVER)
				other = from;
		}
		step = d->reg[PMON] & 1 << k ? 0x3fff : high << 8 | low;
		entry = d->reg[DIR] * 256u + number * 4;
		if (v->start) {				/* in truth it needs them some samples later */
			at = step = 0x3fff;
			if (v->start == 5) {
				left = 4;
				block = as_now(entry, clock, &many) | as_now(entry + 1, clock, &many) << 8;
				if (other < many)
					many = other;
			}
		}
		/* from block to block: the next four samples it needs when it is 4000h further */
		for (far = 0x4000; at + step * (unsigned)many >= far; far += left << 14, left = 4) {
			int last = as_now(block, clock, &many) & 1, written = echo_writes(block, 9);

			if (last) {
				int too = echo_writes(entry, 4);

				if (too < written)
					written = too;
			}
			if (written + 1 < many) {
				int from = (int)((far - at - 1) / step);	/* not earlier than this it reads here */

				many = from > written ? from : written + 1;
			}
			if (last) {
				block = as_now(entry + 2, clock, &many) | as_now(entry + 3, clock, &many) << 8;
				if (other < many)
					many = other;
			} else
				block = (block + 9) & 0xffff;
		}
	}
	return many;
}

/* Can a voice set its bit in ENDX in the next sample?  It may say yes for nothing. */
static int ends_soon(int n)
{
	const dsp_t *d = chip();
	const voice_t *v = &d->v[n];
	const uint8_t *r = &d->reg[n * 16];

	return v->start || (!v->part && (later_first[n] || d->reg[PMON] & 1 << n || v->at + ((r[PITCHH] & 0x3f) << 8 | r[PITCHL]) >= 0x4000) &&
			    ((spc.noted && NOTED(v->block)) || sn.apu.ram[v->block] & 1));
}
/* So many whole samples until a register for all voices changes; 0: that is in the middle of the next one */
static int until_change(int many)
{
	unsigned k;

	while ((k = later_first[ALL]) != 0) {
		unsigned reg = later[k].reg;
		int from = (int)(later[k].cycle - heard), t = from < 0 ? 0 : from & 31, i = from < 0 ? 0 : from >> 5;

		if (t > looks(reg, 1)) {		/* counts from the next one on */
			t = 0;
			i++;
		}
		if (i)
			return i < many ? i : many;
		if (t > looks(reg, 0)) {
			int n = 0;

			if (reg == ENDX)		/* no matter when, if no voice sets a bit of it in this sample */
				while (n < 8 && !ends_soon(n))
					n++;
			else if (reg == FLG && t <= 28 && !((later[k].v ^ sn.dsp.reg[FLG]) & 0x80))	/* the voices only look at that bit */
				n = 8;
			if (n < 8)
				return 0;
		}
		do_first(ALL);
	}
	return many;
}
/* A program that wants to know whether a voice is silent or over need not wake the chip: where the voices will be until then,
 * and how loud, is soon said without a sample.  See foretold() */
static uint8_t walked, bent;		/* voices whose way is known from the chip on, and whose envelope */
static struct {
	int i;				/* so many samples further than the chip */
	uint32_t at, step;
	unsigned block, part, number;
	uint8_t seen, ends;		/* the last of later[] that is in these; does its bit in ENDX get set? */
	uint8_t from;			/* ... since that one, which wrote to ENDX and with it cleared them all */
	uint8_t over;			/* its sample was over, without another round: it is silent */
	uint8_t last;			/* seen, for the envelope */
	int k;
	voice_t v;
	uint8_t r[16];
} walks[8];
static struct { uint32_t until; unsigned reg; int v; } known;	/* that register gives this up to that cycle */
/* all cycles before this one */
static void dsp_to(uint32_t clock)
{
	walked = bent = 0;
	if ((int32_t)(clock - known.until) > 0)
		known.until = clock - 1;	/* it is over, and must not seem to come again 2^31 cycles later */
	if (heard == clock) {
		do_later(clock);
		return;
	}
	while (heard != clock) {
		uint32_t left = clock - heard;
		int many = 0;

		if (!(heard & 31) && left >= 32 && (many = until_change(left >= 32 * MANY ? MANY : (int)(left >> 5))) != 0) {
			if (careful && many > 1)
				many = before_echo(many);
			heard += 32u * (unsigned)dsp_block(many);
			continue;
		}
		old_to(0);
		memset(waits, 0, sizeof(waits));
		loud = 255;
		do {					/* one cycle after the other, up to the end of the sample */
			do_later(heard);
			now = heard;
			dsp_at(heard & 31);
		} while (++heard != clock && heard & 31);
	}
	old_now();
	do_later(clock);
	if (spc.noted && (int32_t)(notes[spc.noted - 1].cycle - clock) < 0) {
		spc.noted = 0;
		memset(noted_at, 0, sizeof(noted_at));
	}
	if (!waiting)
		laters = 0;
	if (moving && !spc.noted && !echo_moves())	/* a table that is noted says where a voice may still begin, but not to mark_all() */
		mark_all();
	else
		for (int n = 0; n < 8; n++)
			mark_block(n);
}
/* OUTX of a voice, before cycle t of the sample that begins now: what it would do up to then, only to see it.  -1: that is not
 * so easy */
static int in_sample(unsigned reg, unsigned t)
{
	dsp_t *const d = chip();
	unsigned n = reg >> 4;
	uint8_t *r = &d->reg[n * 16], level = r[ENVX], out = r[OUTX], ends = d->reg[ENDX];
	int l = d->sum[0], right = d->sum[1], echo_l = d->echo[0], echo_r = d->echo[1], got;
	voice_t v = d->v[n];

	if (waiting)
		return -1;
	if (3 * n >= t)
		return out;
	if (n && d->reg[PMON] & 1 << n)
		return -1;
	now = heard + 3 * n;
	voice((int)n);
	got = r[OUTX];
	d->v[n] = v;
	r[ENVX] = level;
	r[OUTX] = out;
	d->reg[ENDX] = ends;
	d->sum[0] = l;
	d->sum[1] = right;
	d->echo[0] = echo_l;
	d->echo[1] = echo_r;
	return got;
}
/* The next one that is written to a register of this voice, and the sample that sees it first */
static unsigned written_next(int n, unsigned last, int *from)
{
	unsigned k = last ? later[last].next : later_first[n];

	if (k)
		*from = ((int)(later[k].cycle - heard) - 3 * n + 31) >> 5;
	return k;
}
/* the first byte of the block, when it goes on to the group of four that begins at far */
static int head_of(int n, uint32_t far)
{
	unsigned a = walks[n].block;

	CHIP_READS(a, HEARD);
	if (!spc.noted)
		return sn.apu.ram[a];
	now = heard + 32 * (walks[n].i + (far - walks[n].at - 1) / walks[n].step) + 3 * (unsigned)n;
	return sample(a);
}
static void walk(int n, int many)		/* the way of a voice, until so many samples are over; as voice() and decode() */
{
	__typeof__(&walks[0]) w = &walks[n];

	if (!(walked & 1 << n)) {
		const dsp_t *d = chip();
		const uint8_t *r = &d->reg[n * 16];

		walked |= (uint8_t)(1 << n);
		w->i = w->seen = w->ends = w->from = w->over = 0;
		w->at = d->v[n].at;
		w->step = (r[PITCHH] & 0x3fu) << 8 | r[PITCHL];
		w->block = d->v[n].block;
		w->part = d->v[n].part;
		w->number = r[SRCN];
	}
	for (;;) {
		int to = many, from = 0;
		unsigned k = written_next(n, w->seen, &from);
		uint32_t far, next = 0x4000;

		if (k && from <= w->i) {
			unsigned reg = later[k].reg & 15, v = later[k].v;

			if (reg == PITCHL)
				w->step = (w->step & 0x3f00) | v;
			else if (reg == PITCHH)
				w->step = (v & 0x3f) << 8 | (w->step & 255);
			else if (reg == SRCN)
				w->number = v;
			w->seen = (uint8_t)k;
			continue;
		}
		if (w->i >= many)
			return;
		if (k && from < to)
			to = from;
		far = w->at + w->step * (unsigned)(to - w->i);
		while (far >= next) {
			unsigned left = 3 - w->part;

			if (!w->part) {
				int head = head_of(n, next);

				if (head & 1) {
					w->ends = 1;
					w->over |= !(head & 2);
				}
			}
			if (far < next + (left << 14)) {
				left = (far - next) >> 14;
				w->part += left + 1;
				break;
			}
			next += left << 14;
			w->part = 0;
			if (head_of(n, next) & 1) {
				unsigned a = sn.dsp.reg[DIR] * 256u + w->number * 4 + 2;

				CHIP_READS(a, TABLE);
				w->block = sample(a) | (unsigned)sample(a + 1) << 8;
			} else
				w->block = (w->block + 9) & 0xffff;
			next += 0x4000;
		}
		w->at = far & 0x3fff;
		w->i = to;
	}
}
/* after so many samples more its level is still the same */
static __attribute__((noinline)) int envelope_calm(const voice_t *v, const uint8_t *r, unsigned tick)
{
	return v->phase != RELEASE ? envelope_waits(v, r, tick) - 1 : v->level ? 0 : NEVER;
}
static void bend(int n, int many)		/* and its envelope */
{
	__typeof__(&walks[0]) w = &walks[n];
	const dsp_t *d = chip();

	if (!(bent & 1 << n)) {
		bent |= (uint8_t)(1 << n);
		w->k = w->last = 0;
		w->v = d->v[n];
		memcpy(w->r, &d->reg[n * 16], sizeof(w->r));
	}
	for (;;) {
		int to = many, from = 0, calm;
		unsigned k = written_next(n, w->last, &from);

		if (k && from <= w->k) {
			w->r[later[k].reg & 15] = later[k].v;
			w->last = (uint8_t)k;
			continue;
		}
		if (w->k == many)
			return;
		if (k && from < to)
			to = from;
		calm = envelope_calm(&w->v, w->r, d->tick + (unsigned)w->k);
		if (calm < to - w->k) {
			w->k += calm + 1;
			envelope(&w->v, w->r, d->tick + (unsigned)w->k - 1);
		} else
			w->k = to;
	}
}
/* So many samples of voice n are over before this cycle */
static int samples_until(uint32_t clock, int n) { return ((int)(clock - heard) - 3 * n + 31) >> 5; }
/* ENDX, or ENVX of a voice, in this cycle.  -1: too much happens until then, the chip has to do it */
static int foretold(unsigned reg, uint32_t clock)
{
	const dsp_t *d = chip();
	int first = 0, last = 7, got = d->reg[ENDX], again = known.reg == reg;
	uint32_t until = clock + 32 * MANY;		/* the same is said up to this cycle */
	unsigned k = later_first[KEYS], cleared = 0, on = reg == ENDX ? 255 : 1 << (reg >> 4), off = reg == ENDX ? 0 : on;

	while (k && !(later[k].v & (later[k].reg == KON ? on : off)))
		k = later[k].next;
	if (k)						/* they are looked at in the end of that sample */
		until = later[k].cycle | 31;
	if (careful || d->kon & on || (d->reg[KOFF] & off && d->v[reg >> 4].phase != RELEASE))
		until = heard + 31;
	if (heard & 31 || (int32_t)(clock - until) > 0)
		return -1;
	for (k = later_first[ALL]; k; k = later[k].next)
		if (later[k].reg == PMON || later[k].reg == FLG)
			return -1;
		else if (later[k].reg == ENDX)
			cleared = k;
	if (cleared)
		got = 0;
	if (reg != ENDX) {
		first = last = (int)(reg >> 4);
		for (k = later_first[first]; k; k = later[k].next)
			if (later[k].reg == reg)
				return -1;
		got = 0;
	}
	known.reg = 0;
	for (int n = first; n <= last; n++) {
		__typeof__(&walks[0]) w = &walks[n];
		int many = samples_until(clock, n), calm = 0;	/* so many samples more nothing happens */
		uint32_t then;

		if (got & 1 << n)
			continue;
		if (many <= 0) {
			many = 0;
			if (reg != ENDX)
				got = d->reg[reg];
		} else {
			if (d->v[n].start || (n && d->reg[PMON] & 1 << n))
				return -1;
			if (cleared && (!(walked & 1 << n) || walks[n].from != cleared)) {
				walk(n, samples_until(later[cleared].cycle, n));
				w->from = (uint8_t)cleared;
				w->ends = 0;
			}
			walk(n, many);
			if (reg != ENDX) {
				bend(n, many);
				got = w->over || d->reg[FLG] & 0x80 ? 0 : w->v.level >> 4;
			} else if (w->ends) {
				got |= 1 << n;
				continue;
			}
			if (again) {			/* only if it asks a second time, this is worth while */
				calm = w->step ? (int)((((w->part ? 5u - w->part : 1) << 14) - w->at - 1) / w->step) : NEVER;
				if (reg != ENDX) {
					int same = envelope_calm(&w->v, w->r, d->tick + (unsigned)many);

					if (same < calm)
						calm = same;
				}
			}
		}
		then = heard + 32 * (unsigned)(many + calm) + 3 * (unsigned)n;
		if ((int32_t)(then - until) < 0)
			until = then;
	}
	known.until = until;
	known.reg = reg;
	known.v = got;
	return got;
}
/* what F3 gives in this cycle */
static uint8_t dsp_ask(uint32_t clock)
{
	unsigned reg = sn.apu.dsp_at & 0x7f;
	int got = -1;

	if (!own(reg))
		return wrote[reg];
	spc.changed = 1;
	if (reg == known.reg && (int32_t)(clock - known.until) <= 0)
		return (uint8_t)known.v;
	if ((reg & 15) != OUTX)
		got = foretold(reg, clock);
	if (got < 0 && (!(heard & 31) || (int32_t)((clock & ~31u) - heard) > 0)) {	/* whole samples as far as possible */
		dsp_to(clock & ~31u);
		got = (reg & 15) != OUTX ? foretold(reg, clock) : in_sample(reg, clock & 31);
	}
	if (got < 0) {
		dsp_to(clock);
		got = sn.dsp.reg[reg];
	}
	return (uint8_t)got;
}
static void dsp_port(uint32_t clock, uint8_t v)
{
	unsigned reg = sn.apu.dsp_at, list = (reg & 15) < 10 ? reg >> 4 : reg == KON || reg == KOFF ? KEYS : ALL;
	uint8_t was;

	if (reg >= 0x80 || (wrote[reg] == v && (reg != KON || !v) && !own(reg)))
		return;
	spc.changed = 1;
	known.reg = 0;
	was = wrote[reg];
	wrote[reg] = v;
	if (reg == DIR || reg == ESA || reg == EDL || (reg == FLG && (was ^ v) & 0x20)) {
		dsp_to(clock);
		dsp_write(reg, v);
		mark_all();
		return;
	}
	if (++laters == sizeof(later) / sizeof(later[0])) {
		laters--;
		dsp_to(clock);
		laters = 1;
	}
	later[laters].cycle = clock;
	later[laters].reg = (uint8_t)reg;
	later[laters].v = v;
	later[laters].next = 0;
	if (later_first[list])
		later[later_last[list]].next = (uint8_t)laters;
	else
		later_first[list] = (uint8_t)laters;
	later_last[list] = (uint8_t)laters;
	waiting++;
	if (reg == PMON)
		mark_table();
	else if (list < ALL && ((reg & 15) == PITCHH || (reg & 15) == SRCN || ((reg & 15) == PITCHL && !marks[list].top)))
		mark_voice((int)list);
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
static uint32_t counts;			/* the first cycle after which one of them has counted one more */
static __attribute__((noinline)) void timers_all(uint32_t clock)
{
	uint32_t next = 1u << 30;

	for (int i = 0; i < 3; i++)
		if (sn.apu.control & 1 << i) {
			int bits = i == 2 ? 4 : 7;
			uint32_t n = steps(ticked, clock, bits), left = steps_left(i);

			if (n >= left) {
				uint32_t all = sn.apu.div[i] ? sn.apu.div[i] : 256;

				n -= left;
				sn.apu.count[i] = 0;
				sn.apu.timer[i] = (uint8_t)((sn.apu.timer[i] + 1 + n / all) & 15);
				n %= all;
				counted = clock;
			}
			sn.apu.count[i] = (uint8_t)(sn.apu.count[i] + n);
			left = ((1 - clock) & ((1u << bits) - 1)) + ((steps_left(i) - 1) << bits);
			if (left < next)
				next = left;
		}
	ticked = clock;
	counts = clock + next + 1;
}
static inline void timers_to(uint32_t clock)	/* what the SPC700 sees of them */
{
	if ((int32_t)(clock - counts) >= 0)
		timers_all(clock);
}
/* the cycle in which the next timer counts one more; now, if one may have done so since the other time */
static uint32_t timers_next(uint32_t clock, uint32_t since)
{
	timers_to(clock);
	return (int32_t)(counted - since) > 0 ? clock : counts - 1;
}

/* ---------------------------------------------------------------- the SPC700, one cycle after the other */

static void hear(void)			/* what was said before target */
{
	while (spc.said_first != spc.said_end) {
		const struct said *next = &spc.said[spc.said_first / 8 % 32];

		if ((int32_t)(next->cycle - spc.target) >= 0)
			break;
		sn.apu.out[next->port] = next->v;
		spc.said_first += 8;
	}
}
static int say(unsigned port, uint8_t v, uint32_t cycle)	/* 0: there is no room */
{
	struct said *to;

	if (spc.newest[port] == v)
		return 1;
	if (spc.said_end - spc.said_first == sizeof(spc.said))
		hear();
	if (spc.said_end - spc.said_first == sizeof(spc.said))
		return 0;
	to = &spc.said[spc.said_end / 8 % 32];
	spc.said_end += 8;
	to->cycle = cycle;
	to->port = (uint8_t)port;
	to->v = spc.newest[port] = v;
	if (spc.listening && (int32_t)(cycle - spc.target) < 0)
		spc.target = cycle;			/* from then on it may write */
	spc.changed = 1;
	return 1;
}
#define SAID_ENOUGH (spc.said_end - spc.said_first > 30 * 8)	/* an instruction writes to two ports at most */
static __attribute__((noinline)) void tell(uint32_t cycle)	/* what this cycle and those before it could not read yet, but the next one can */
{
	for (; spc.told_first != spc.raw; spc.told_first += 8) {
		const struct said *next = &spc.told[spc.told_first / 8 % 8];

		if ((int32_t)(cycle - next->cycle) < 0)
			return;
		sn.apu.in[next->port] = next->v;
		spc.changed = 1;
	}
}
/* the first cycle after which a port may give something else: the 65816 has written then, or may write from then on */
static uint32_t told_until(void) { return spc.told_first != spc.told_end ? spc.told[spc.told_first / 8 % 8].cycle : spc.target; }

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
			if (port - 4 < 4) {
				spc.asked = 1;
				tell(sn.apu.clock - 1);
			}
			if (port >= 13) {
				timers_to(sn.apu.clock);
				spc.changed |= sn.apu.timer[port - 13];
			}
			got = port == 3 ? dsp_ask(sn.apu.clock) : port_read(port);
		} else {
			if (echo_first(a, sn.apu.clock))
				dsp_to(sn.apu.clock);
			got = sn.apu.ram[a];
			spc.changed = 1;
		}
	} else if (kind == WRITE) {
		spc.changed |= what & ECHO;
		if (what & ECHO && echo_first(a, sn.apu.clock))
			dsp_to(sn.apu.clock);
		else if (what & (HEARD | TABLE | RING) && sn.apu.ram[a] != v)
			note(a, sn.apu.clock - 1);
		was = sn.apu.ram[a];
		spc.changed |= was ^ v;
		sn.apu.ram[a] = v;
		what = place[a >> 4];			/* the chip may have moved on, and marked something else */
		if (what & (TABLE | LAST) && was != v)
			changed(a, what, was);
		if (port < 16) {
			if (port == 3)
				dsp_port(sn.apu.clock, v);
			else if (port - 4 < 4)
				say(port - 4, v, sn.apu.clock - 1);
			else {
				spc.changed = 1;
				if (port == 1 || port >= 10)
					timers_all(sn.apu.clock);
				was = sn.apu.control;
				tell(sn.apu.clock - 1);		/* F1 can make it forget that */
				port_write(port, v);
				counts = ticked;		/* that can be soon now */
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

enum { ALL_DONE, NEXT_IS_RARE, NEXT_WAITS };
/* Bytes that place[] warns of, for whole().  end: the cycle after the one that reads or writes; 0: not known.
 * Gives back the byte, or: EXACT, exact() must do this instruction; WAIT, not before the 65816 has come as far, because
 * it may still write to this port. */
enum { EXACT = -1, WAIT = -2 };
static int32_t wait_for(uint32_t end)
{
	spc.asks = spc.next = end;
	return WAIT;
}
static int32_t get_warned(uint32_t a, uint32_t end)
{
	uint32_t port = a - 0xf0;

	if (port - 8 < 2)			/* games use these two as memory, also for pointers */
		return sn.apu.aux[port - 8];
	if (!end || (a >= 0xffc0 && sn.apu.control & 0x80))
		return EXACT;
	if (port >= 16) {
		if (echo_first(a, end))
			dsp_to(end);
		spc.changed = 1;
		return sn.apu.ram[a];
	}
	if (port >= 13) {
		uint32_t v;

		timers_to(end);
		v = sn.apu.timer[port - 13];
		spc.changed |= v;
	} else if (port - 4 < 4) {
		if ((int32_t)(end - spc.target) > 0)
			return wait_for(end);
		if (spc.told_first != spc.told_end)
			tell(end - 1);
		spc.asked = 1;
	} else if (port == 3)
		return dsp_ask(end);
	return port_read(port);
}
/* 0: EXACT; so for the timers, because most stores read first, and that sets them to 0 */
static int put_warned(uint32_t a, uint32_t v, uint32_t end)
{
	uint32_t port = a - 0xf0, what = place[a >> 4], was;

	if (!port || port - 13 < 3 || (port - 4 < 4 && !say(port - 4, (uint8_t)v, end - 1)))
		return 0;
	/* the start-up program comes or goes; or it forgets what the 65816 has written, which may still write before */
	if (port == 1 && ((v ^ sn.apu.control) & 0x80 || (v & 0x30 && (int32_t)(end - spc.target) > 0)))
		return 0;
	if (what & ECHO) {
		spc.changed = 1;			/* also if it is the same byte: the echo writes there in between */
		if (echo_first(a, end)) {
			dsp_to(end);
			what = 0;
		}
	}
	if ((was = sn.apu.ram[a]) != v) {
		spc.changed = 1;
		if (what & (HEARD | TABLE | RING))
			note(a, end - 1);
		sn.apu.ram[a] = (uint8_t)v;
		what = place[a >> 4];			/* the chip may have moved on, and marked something else */
		if (what & (TABLE | LAST))
			changed(a, what, was);
	}
	if (port == 3)
		dsp_port(end, (uint8_t)v);
	else if (port < 16 && port - 4 >= 4) {
		if (port == 1 || port >= 10) {
			timers_all(end);
			spc.changed = 1;
			counts = ticked;		/* that can be soon now */
		}
		if (port == 2)
			spc.changed |= sn.apu.dsp_at ^ v;
		else if (port - 8 < 2)			/* the echo can have written to the memory behind them */
			spc.changed |= sn.apu.aux[port - 8] ^ v;
		if (port == 1)
			tell(end - 1);			/* it can make it forget that */
		port_write(port, (uint8_t)v);
	}
	return 1;
}

/* Half an address was read from a port before the cycle end, the other half is read in it.  Has the 65816 written in between?
 * If exact() has to do this instruction in the end, it reads the first half again, and must not see that */
static int told_between(uint32_t end) { return spc.told_first != spc.told_end && (int32_t)(told_until() - end) <= 0; }

/* A loop has changed nothing in a round that ends now: so long it will go on like that, but for these cycles that are left */
static uint32_t until_other(uint32_t at, int32_t left)
{
	uint32_t much = spc.asked && (int32_t)(told_until() - at) < left ? told_until() - at : (uint32_t)left;

	spc.quiet = timers_next(at, spc.loop_clock);
	if ((int32_t)much > 0 && spc.quiet - at < much)
		much = spc.quiet - at;
	if (spc.told_first != spc.told_end && (int32_t)(told_until() - spc.quiet) < 0)
		spc.quiet = told_until();		/* something else it may do then */
	return much;
}

#ifdef SOUND_ASM
/* The same as the one in C below, in spc_mips.S: gives back which of the three it is.  What it asks of this side: */
int sound_spc(void *);
extern const uint16_t sound_ops[256];		/* where in it the code for each instruction begins */
/* a byte that is read, and will be written by the same instruction, which then must not say no any more */
static int32_t get_to_change(uint32_t a, uint32_t end)
{
	if (place[a >> 4] & PORTS && (a - 0xf2 > 7 || (a > 0xf3 && SAID_ENOUGH)))
		return EXACT;
	return get_warned(a, end);
}
static int32_t put_asked(uint32_t a, uint32_t end, uint32_t v) { return put_warned(a, v, end); }
/* Two bytes of a page.  end: the cycle after the one that reads the first one; how: so many more the instruction has, and
 * 16 if the two are an address.  See PAIR and PAIR_AT below */
static int32_t get_pair(uint32_t a, uint32_t end, uint32_t how)
{
	uint32_t after = how & 15, next = (a & 0x100) | ((a + 1) & 255);
	int32_t low = sn.apu.ram[a], high = sn.apu.ram[next];

	if (how & 16 && ((a - 0xef < 17 && a - 0xf4 > 5) || (place[a >> 4] | place[next >> 4]) & ECHO))
		return EXACT;
	if (a - 0xef < 17 && a != 0xf8 && (int32_t)(end + after - spc.target) > 0)
		return wait_for(end);
	if (place[a >> 4] & NOT_READ)
		low = get_warned(a, end);
	if (how & 16 && next - 0xf4 < 4 && told_between(end))
		return EXACT;
	if (low >= 0 && place[next >> 4] & NOT_READ)
		high = get_warned(next, end + (how & 16 ? 1 : after));
	return low < 0 ? low : high < 0 ? high : low | high << 8;
}
static int32_t put_pair(uint32_t a, uint32_t end, uint32_t ya)
{
	uint32_t next = (a & 0x100) | ((a + 1) & 255);

	for (int i = 0; i < 2; i++) {
		uint32_t to = i ? next : a;

		if (place[to >> 4] & PORTS && (to - 0xf2 > 7 || (to > 0xf3 && SAID_ENOUGH)))
			return 0;
	}
	return put_warned(a, ya & 255, end) && put_warned(next, ya >> 8, end + 1);
}
/* An instruction at this place: from where to where does none need a look at place[]?  Gives back where it is for the
 * console; 0: exact() must do it */
static uintptr_t look(uint32_t a)
{
	uint32_t at = a >> 4, from = 0, to = 4096;

	spc.low = spc.high = 0;
	if (a >= 0xffc0 && a < 0xfffe && sn.apu.control & 0x80) {
		spc.low = (uintptr_t)start;
		spc.high = spc.low + 62;
		return (spc.base = spc.low - 0xffc0) + a;
	}
	spc.base = (uintptr_t)sn.apu.ram;
	if (place[at] & CODE)
		return 0;
	for (unsigned i = 0; i < rares; i++) {
		if (rare[i].to <= at && rare[i].to > from)
			from = rare[i].to;
		if (rare[i].from > at && rare[i].from < to)
			to = rare[i].from;
	}
	spc.low = spc.base + from * 16;
	spc.high = spc.base + to * 16;
	return spc.base + a;
}
/* A loop that comes round and changes nothing.  Gives back how many cycles are left behind the last time: see whole() */
static int32_t again(uint32_t nothing, uint32_t at, int32_t left)
{
	uint32_t round = at - spc.loop_clock, much;

	(void)nothing;
	much = until_other(at, left);
	return (int32_t)much > 0 && much >= round ? left - (int32_t)(much - much % round) : left;
}
static void run_ahead(void);
static uint32_t time_passes(void), see_far(void);
static void written(unsigned port, uint8_t v);
static void spc_new(void)
{
	static const uint8_t lengths[256] = {		/* bytes of an instruction */
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 1, 3, 1,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 3, 3,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 1, 3, 2,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 2, 3,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 1, 3, 2,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 3, 3,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 1, 3, 1,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 2, 1,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 2, 1, 3,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 1, 1,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 2, 1, 1,
		2, 1, 2, 3, 2, 3, 3, 2, 3, 1, 2, 2, 1, 1, 1, 1,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 2, 1, 1,
		2, 1, 2, 3, 2, 3, 3, 2, 2, 2, 2, 2, 1, 1, 3, 1,
		1, 1, 2, 3, 2, 3, 1, 2, 2, 3, 3, 2, 3, 1, 1, 1,
		2, 1, 2, 3, 2, 3, 3, 2, 2, 2, 3, 2, 1, 1, 2, 1,
	};

	_Static_assert(offsetof(struct spc, wanted) == 512 && offsetof(struct spc, live) == 528 && offsetof(struct spc, run_ahead) == 552 && offsetof(struct spc, told_first) == 572 &&
		       offsetof(struct spc, told) == 180 && offsetof(struct spc, table) == 580 && offsetof(struct spc, by_clocks) == 584 && sizeof(spc.told) == 64 && sizeof(spc.said) == 256 &&
		       offsetof(apu_t, ram) - offsetof(apu_t, out) == 17 && offsetof(apu_t, ram) - offsetof(apu_t, clock) == 42 &&
		       offsetof(apu_t, ram) - offsetof(apu_t, seen) == 50 &&
		       offsetof(__typeof__(sn), apu.ram) - offsetof(__typeof__(sn), clock) == 382, "spc_mips.S knows other places");
	_Static_assert(offsetof(apu_t, ram) - offsetof(apu_t, in) == 21 && offsetof(apu_t, ram) - offsetof(apu_t, dsp_at) == 12 &&
		       offsetof(__typeof__(spc), cpu) == 60 && offsetof(__typeof__(spc), again) == 144 &&
		       offsetof(__typeof__(spc), noted) == 160 && offsetof(__typeof__(spc), asks) == 168 && offsetof(__typeof__(spc), said) == 256 && sizeof(notes[0]) == 12 && sizeof(notes) == 1024 * 12, "spc_mips.S knows other places");
	for (int i = 0; i < 256; i++)
		desk.ops[i] = (uint32_t)(uintptr_t)sound_spc + sound_ops[i] + most[i];
	spc.ram = sn.apu.ram;
	spc.base = (uintptr_t)sn.apu.ram;
	spc.place = place;
	spc.ops = desk.ops;
	spc.lengths = lengths;
	spc.get = get_warned;
	spc.get_to_change = get_to_change;
	spc.put = put_asked;
	spc.get_pair = get_pair;
	spc.put_pair = put_pair;
	spc.look = look;
	spc.again = again;
	spc.notes = notes;
	spc.noted_at = noted_at;
	spc.wrote = wrote;
	spc.live = 0;
	spc.run_ahead = run_ahead;
	spc.time_passes = time_passes;
	spc.see_far = see_far;
	spc.written = written;
}
#endif

/* The registers of the SPC700 as spc_mips.S has them, and back */
#ifdef SOUND_ASM
static void cpu_in(void)
{
	const spc_t *c = &sn.apu.cpu;

	spc.cpu.o = spc.base + c->pc;
	spc.cpu.a = c->a;
	spc.cpu.x = c->x;
	spc.cpu.y = c->y;
	spc.cpu.s = c->s;
	spc.cpu.c = c->p & SC;
	spc.cpu.nz = (c->p & SZ ? 0u : 1u) | (uint32_t)(c->p & SN) << 8;	/* Z: the lower 8 bits are 0; N: bit 7 or 15 */
	spc.cpu.page = sn.apu.ram + ((c->p & SP) << 3);
	spc.cpu.sum = (uint32_t)(c->p & (SH | SV)) << 1;	/* H is bit 4, V is bit 7 beside bit 8 */
	spc.cpu.others = c->p & (SI | SB);
	spc.live = 1;
}
static void cpu_out(void)
{
	spc_t *c = &sn.apu.cpu;

	if (!spc.live)
		return;
	spc.live = 0;
	c->pc = (uint16_t)(spc.cpu.o - spc.base);
	c->a = (uint8_t)spc.cpu.a;
	c->x = (uint8_t)spc.cpu.x;
	c->y = (uint8_t)spc.cpu.y;
	c->s = (uint8_t)spc.cpu.s;
	c->p = (uint8_t)(spc.cpu.others | spc.cpu.c | (spc.cpu.nz & 0xff ? 0 : SZ) | (spc.cpu.nz & 0x8080 ? SN : 0) |
			 (spc.cpu.page == sn.apu.ram ? 0 : SP) | (spc.cpu.sum >> 1 & SH) | ((spc.cpu.sum ^ spc.cpu.sum >> 1) & 0x80) >> 1);
}
#else
static void cpu_out(void) { }
#endif

/* It asks a port and writes nothing.  Then the next instruction that could say something does so in its fourth cycle */
static int only_reads(unsigned op)
{
	return (op & 0x0c) == 4 ? (op & 0xe0) != 0xc0 : (op & 0x0f) == 3 || op == 0x7e || op == 0x3e || op == 0x78 || op == 0xf8 || op == 0xeb;
}
/* Runs until the next instruction would end after limit, or is one for exact().  limit may be later than target. */
static int whole(uint32_t limit)
{
#ifdef SOUND_ASM
	if (!spc.live) {
		if (sn.apu.cpu.stopped) {	/* rounds of two cycles */
			if (place[sn.apu.cpu.pc >> 4] & CODE || (int32_t)(limit - sn.apu.clock) < 2)
				return NEXT_IS_RARE;
			sn.apu.clock += (limit - sn.apu.clock) & ~1u;
			return ALL_DONE;
		}
		cpu_in();
	}
	spc.limit = limit;
	return sound_spc(&spc);
#else
	static uint32_t nz_then;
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
#define PLACE_PORT(A) if (place[(A) >> 4] & PORTS && ((A) - 0xf2 > 7 || ((A) > 0xf3 && SAID_ENOUGH))) goto rare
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
		if (o_ != 0xf8 && (int32_t)(NOW - spc.target) > 0) { \
			wait_for(NOW - (AFTER)); \
			goto waits; \
		} \
	} \
	PLACE(page | o_, ECHO); \
	PLACE(page | ((o_ + 1) & 0xff), ECHO); \
	GET(l_, page | o_, AFTER); \
	if (!page && o_ - 0xf3 < 4 && told_between(NOW - (AFTER))) \
		goto rare; \
	GET(h_, page | ((o_ + 1) & 0xff), (AFTER) - 1); \
	(V) = l_ | h_ << 8; \
} while (0)
/* the same for YA; so many cycles after the first byte.  Both at once are read only if both can be */
#define PAIR_AT(V, O, AFTER) do { \
	uint32_t o_ = (O), l_, h_; \
	if (!page && o_ >= 0xef && o_ != 0xf8 && (int32_t)(NOW - spc.target) > 0) { \
		wait_for(NOW - (AFTER)); \
		goto waits; \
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
		case 0xfa:
			at = page | o[2];
			PLACE_PORT(at);
			if (place[at >> 4] & PORTS)
				PLACE((uint32_t)(page | o[1]), PORTS);
			GET(v, page | o[1], 2);
			PUT(at, v);
			NEXT(3);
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
		if (dirty | spc.changed)
			;
		else if (v == spc.loop[0] && w == spc.loop[1] && nz == nz_then) {
			uint32_t round = at - spc.loop_clock, much = until_other(at, left);

			if ((int32_t)much > 0 && much >= round) {
				much -= much % round;
				left -= (int32_t)much;
				at += much;
			}
		} else if (++spc.loop_tries < 8)		/* a loop with loops and calls in it: this place may come again */
			continue;
		spc.loop_tries = 0;
		spc.loop[0] = v;
		spc.loop[1] = w;
		nz_then = nz;
		spc.loop_clock = at;
		dirty = spc.changed = spc.asked = 0;
		continue;
	waits:
		if (only_reads(op))
			spc.asks += 3;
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
	spc.changed |= dirty;
	return why;
#endif
}

/* one instruction, or as much of it as fits before target */
static void exact(void)
{
	spc_t c;

	cpu_out();
	c = sn.apu.cpu;
	until = spc.target;
	if (spc.target - sn.apu.clock < 12 && setjmp(enough))
		return;
	cycle = 0;
	spc_step(&c);
	spc.changed |= (c.p ^ sn.apu.cpu.p) & (SI | SB);	/* a look at a loop in spc_mips.S does not see these */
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
			if ((int32_t)(spc.target - sn.apu.clock) <= 0)
				break;
			exact();
		}
		if (sn.apu.clock - heard > LAG - 16)
			dsp_to(sn.apu.clock);
	}
	spc.asks = spc.next = sn.apu.clock;
}
/* The SPC700 may be ahead of the 65816, but not of the end of the picture */
static uint32_t see_far(void)
{
	uint32_t far = spc.far = spc.target + snes_left() / 21;	/* cycles; it is a little more */

	if ((int32_t)(far - heard) > LAG)
		spc.far = heard + LAG;			/* spc_mips.S does not look after the chip */
	return far;
}
static void run_ahead(void)
{
	run(!spc.listening && (int32_t)(spc.far - spc.target) < 100 ? see_far() : spc.far);
}


/* The machine says the time many times in a picture.  What that is for the SPC700 only counts when somebody looks */
static uint32_t passes(uint32_t clock)		/* as passed(); gives back target */
{
	uint32_t d = clock - sn.apu.seen;

	sn.apu.seen = clock;
	while (d) {
		uint32_t some = d < 41000 ? d : 41000, t = some * 102400 + sn.apu.rest, n = t / spc.clocks;	/* it fits into 32 bits */

		sn.apu.rest = t - n * spc.clocks;
		spc.target += n;
		d -= some;
	}
	return spc.target;
}
static __attribute__((noinline)) uint32_t time_passes(void)
{
	if (spc.raw != spc.told_end) {
		uint32_t cycle = 0;

		for (; spc.raw != spc.told_end; spc.raw += 8) {
			struct said *it = &spc.told[spc.raw / 8 % 8];

			it->cycle = cycle = passes(it->cycle);
		}
		if ((int32_t)(spc.next - cycle) > 0)
			tell(cycle);		/* it asks no port before it can see all of it */
	}
	return passes(spc.wanted);
}
/* For so many clocks from now on spc.target will not be later than this cycle.  20.78 (PAL) or 20.97 are a cycle */
static uint32_t clocks_until(uint32_t cycle)
{
	uint32_t left = cycle - spc.target;

	if (left < 1998)				/* exactly, and still in 32 bits */
		return ((left + 1) * spc.clocks - sn.apu.rest - 1) / 102400;
	return (int32_t)left < 0 ? 0 : (left < 100000 ? left - 1 : 100000) * 665 >> 5;
}
/* the SPC700 is where the 65816 is, in the middle of an instruction if need be, and has been told all */
static void all_up_to(uint32_t end)
{
	run(spc.target);
	while ((int32_t)(end - sn.apu.clock) > 0)
		exact();
	tell(sn.apu.clock);
}
/* The picture is over: all its samples are made.  The rest may stay behind until apu_state() */
static uint8_t pictures;		/* since the last mark_all() */
void apu_finish(void)
{
	uint32_t end;

	time_passes();
	end = (spc.target & 31) < 30 ? spc.target & ~31u : spc.target;	/* a sample is given out in cycle 29 */
	all_up_to(end);
	hear();
	if ((int32_t)(end - heard) > 0)
		dsp_to(end);
	if ((int32_t)(spc.quiet - spc.target) < 0)
		spc.quiet = spc.target;
	if ((int32_t)(spc.asks - spc.target) < 0)
		spc.asks = spc.target;
	if ((int32_t)(spc.next - spc.target) < 0)
		spc.next = spc.target;
	if ((int32_t)(spc.still - spc.wanted) < 0)
		spc.still = spc.wanted;
	if ((int32_t)(spc.far - spc.target) < 0)
		spc.far = spc.target;
	if (spc.target - ticked > 1u << 20)
		timers_all(sn.apu.clock);
	if (spc.target - counted > 1u << 30)
		counted = spc.target - (1u << 30);
	if (++pictures > 15 && !spc.noted) {	/* (see dsp_to()) */
		pictures = 0;
		mark_all();			/* forgets what was marked and is not needed any more */
	}
}
/* everything in sn is as it should be now, for a state */
void apu_state(void)
{
	time_passes();
	all_up_to(spc.target);
	cpu_out();
	hear();
	dsp_to(sn.apu.clock);			/* which is target, else snes_left() was wrong */
	old_to(0);
	timers_all(sn.apu.clock);
	memset(sn.apu.got + sn.apu.cycle, 0, sizeof(sn.apu.got) - sn.apu.cycle);
}
/* Nobody has to run for it.  The SPC700 gets to know of it when it asks a port after this cycle */
static void written(unsigned port, uint8_t v)
{
	struct said *to = &spc.told[spc.told_end / 8 % 8];

	spc.wanted = sn.clock;
	if (spc.told_end - spc.told_first == sizeof(spc.told)) {
		time_passes();
		if ((int32_t)(spc.next - spc.target) > 0)
			tell(spc.target);	/* it asks no port before it can see all of it */
		else
			all_up_to(spc.target);	/* also in the middle of an instruction that asks two of them */
	}
	spc.told_end += 8;
	to->cycle = sn.clock;
	to->port = (uint8_t)port;
	to->v = v;
	if ((int32_t)(spc.quiet - spc.asks) > 0) {	/* what is known goes on longer than until it asks: that is not so any more */
		spc.quiet = spc.asks;
		spc.still = spc.wanted;
	}
}
#ifndef SOUND_ASM				/* else these are in spc_mips.S */
/* where the SPC700 is, or further, if it surely says nothing on the way there */
static uint32_t silent_until(void) { return (int32_t)(spc.quiet - spc.asks) > 0 ? spc.quiet : spc.asks; }
static __attribute__((noinline)) uint8_t read_anew(unsigned port)
{
	uint32_t end, target = time_passes();

	if ((int32_t)(target - silent_until()) > 0)
		run_ahead();
	hear();
	end = spc.said_first != spc.said_end ? spc.said[spc.said_first / 8 % 32].cycle : silent_until();
	spc.still = spc.wanted + clocks_until(end);
	return sn.apu.out[port];
}
uint8_t apu_read(unsigned port)
{
	spc.wanted = sn.clock;
	return (int32_t)(spc.wanted - spc.still) < 0 ? sn.apu.out[port] : read_anew(port);
}
void apu_write(unsigned port, uint8_t v) { written(port, v); }

/* The 65816 has just read a port, and will only read them again and again until one of them changes, or until so many
 * clocks have passed.  For how many clocks will they surely stay the same?  The SPC700 goes on until it says something. */
uint32_t apu_silent(uint32_t clocks)
{
	uint32_t now = time_passes(), end = now + clocks / 21;

	if ((int32_t)(end - spc.far) > 0) {		/* the picture may be over before that */
		if ((int32_t)(spc.far - now) < 100)
			see_far();
		if ((int32_t)(end - spc.far) > 0)
			end = spc.far;
	}
	if (spc.said_first == spc.said_end && (int32_t)(end - silent_until()) > 0) {
		spc.target = end;
		spc.listening = 1;
		run_ahead();
		spc.listening = 0;
		spc.target = now;
	}
	if (spc.said_first != spc.said_end && (int32_t)(spc.said[spc.said_first / 8 % 32].cycle - end) < 0)
		end = spc.said[spc.said_first / 8 % 32].cycle;
	clocks = clocks_until(end);
	spc.still = spc.wanted + clocks;
	return clocks;
}
#endif
void apu_run(void) { spc.wanted = sn.clock; }

/* everything may be new */
void apu_new(void)
{
#ifdef SOUND_ASM
	spc_new();
#endif
	spc.clocks = cart.pal ? 2128137 : 2147727;
	spc.by_clocks = cart.pal ? 0xfc45d10e : 0xf9f8bf95;
	spc.wanted = spc.still = sn.apu.seen;
	spc.target = spc.far = spc.quiet = spc.asks = spc.next = heard = ticked = counted = counts = sn.apu.clock;
	spc.changed = 1;
	spc.said_first = spc.said_end = spc.told_first = spc.told_end = spc.raw = known.reg = walked = bent = laters = waiting = spc.noted = old_is_here = behind = filter_is_here = 0;
	memset(later_first, 0, sizeof(later_first));
	memset(noted_at, 0, sizeof(noted_at));
	memset(waits, 0, sizeof(waits));
	loud = 255;
	memcpy(wrote, sn.dsp.reg, sizeof(sn.dsp.reg));
	memcpy(spc.newest, sn.apu.out, 4);
	for (int i = 0; i < 256; i++) {
		desk.weights[i].by[0] = weight[255 - i];
		desk.weights[i].by[1] = weight[511 - i];
		desk.weights[i].by[2] = weight[256 + i];
		desk.weights[i].by[3] = weight[i];
	}
	mark_all();
}
