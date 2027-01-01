/* SPDX-License-Identifier: MIT
 *
 * test/sound_fast.c: sound_fast.c beside sound.c.  test/sound_fast.sh builds and runs it.
 *
 *   sound_fast [CASES [SEED]]	random work
 *   sound_fast -l FILE...	lists of what games asked of the chip: 12 bytes for each thing, struct asked below
 *
 * This file is compiled twice: with -DSIMPLE it is the simple version under other names, without it the fast one and
 * the test.  Both get the same writes, reads and events at the same clocks.  Compared: each read, and at the end of
 * each run all samples and the whole gb.snd.  A case is some runs; it begins at power on or from a random state, and
 * has a style: what is written, how often, and which values it likes.  Some clocks are those where something happens in
 * the chip, or near them.
 *
 * No source of an emulator was read for it.
 */
#ifdef SIMPLE
#define gb judge_gb
#define gb_sound judge_samples
#define gb_sounds judge_sounds
#define sound_power judge_power
#define sound_read judge_read
#define sound_write judge_write
#define sound_step judge_step
#define sound_to judge_to
#define sound_loaded judge_loaded
#include "../sound.c"
gb_t gb;
#else
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include "../sound_fast.c"

gb_t gb __attribute__((aligned(0x1000)));
extern gb_t judge_gb;
extern int16_t judge_samples[SOUND_MOST];
extern unsigned judge_sounds;
void judge_power(void), judge_step(uint32_t now), judge_to(uint32_t t), judge_loaded(void);
void judge_write(uint16_t a, uint8_t v, uint32_t now);
uint8_t judge_read(uint16_t a, uint32_t now);

static uint32_t seed;
static uint32_t any(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}
static unsigned upto(unsigned n) { return (unsigned)((uint64_t)any() * (n + 1ull) >> 32); }	/* 0 to n */
static int one_in(unsigned n) { return !upto(n - 1); }

/* the last things asked, to show them if something is wrong */
struct asked { uint8_t kind, reg, val, fast; uint32_t clock; uint16_t div, cgb; };
enum { POWER, STEP, WRITE, READ, TO, LOAD };
static struct asked last[256];
static unsigned asked, runs;
static const char *where;
static long number;

static void wrong(const char *what, unsigned i, long got, long want)
{
	static const char *const names[] = { "power", "step", "write", "read", "to", "load" };

	printf("WRONG %s %ld, run %u: %s %u: %ld, should be %ld\n", where, number, runs, what, i, got, want);
	for (unsigned k = asked > 40 ? asked - 40 : 0; k < asked; k++) {
		const struct asked *a = &last[k & 255];

		printf("  %u: %s FF%02X %02x at %u fast %u div %04x\n", k, names[a->kind], a->reg, a->val, a->clock,
		       a->fast, a->div);
	}
	exit(1);
}
static void crash(int s) { wrong("signal", 0, s, 0); }
static void compare(void)
{
	const uint8_t *a = (const uint8_t *)&gb.snd, *b = (const uint8_t *)&judge_gb.snd;

	if (gb_sounds != judge_sounds)
		wrong("number of samples", 0, gb_sounds, judge_sounds);
	for (unsigned i = 0; i < gb_sounds; i++)
		if (gb_sound[i] != judge_samples[i])
			wrong("sample", i, gb_sound[i], judge_samples[i]);
	for (unsigned i = 0; i < sizeof(snd_t); i++)
		if (a[i] != b[i])
			wrong("byte of snd", i, a[i], b[i]);
}
/* ask both of them */
static void ask(unsigned kind, unsigned reg, unsigned val, uint32_t clock)
{
	const uint16_t a = (uint16_t)(0xff00 | reg);

	last[asked++ & 255] =
		(struct asked){ (uint8_t)kind, (uint8_t)reg, (uint8_t)val, gb.fast, clock, gb.div, gb.cgb };
	gb.clock = judge_gb.clock = clock;
	judge_gb.fast = gb.fast;
	judge_gb.cgb = gb.cgb;
	judge_gb.div = gb.div;
	switch (kind) {
	case POWER:
		sound_power();
		judge_power();
		compare();
		break;
	case STEP:
		sound_step(clock);
		judge_step(clock);
		break;
	case WRITE:
		sound_write(a, (uint8_t)val, clock);
		judge_write(a, (uint8_t)val, clock);
		break;
	case READ: {
		const uint8_t got = sound_read(a, clock), want = judge_read(a, clock);

		if (got != want)
			wrong("read of FF", reg, got, want);
		break;
	}
	case TO:
		sound_to(clock);
		judge_to(clock);
		compare();
		runs++;
		break;
	case LOAD:
		gb.snd = judge_gb.snd;
		sound_loaded();
		judge_loaded();
		break;
	}
}
static void taken(void) { gb_sounds = judge_sounds = 0; }

/* ---------------------------------------------------------------- lists */

static int list(const char *name)
{
	struct asked a;
	FILE *f = fopen(name, "rb");

	if (!f)
		return perror(name), 1;
	where = name;
	runs = 0;
	for (number = 0; fread(&a, sizeof(a), 1, f) == 1; number++) {
		gb.fast = a.fast;
		gb.cgb = (uint8_t)a.cgb;
		gb.div = a.div;
		ask(a.kind, a.reg, a.val, a.clock);
		if (a.kind == TO)
			taken();
	}
	fclose(f);
	printf("%s: %ld things, %u runs, all the same\n", name, number, runs);
	return 0;
}

/* ---------------------------------------------------------------- random work */

static uint32_t clock_;
static struct style {
	unsigned gap;			/* clocks between two things, at most */
	unsigned writes, reads;		/* so many of 64 things */
	unsigned high;			/* one in so many pitches is a high one */
	unsigned off;			/* one in so many writes goes to NR52 */
	unsigned channel;		/* 4: all; else mostly this one */
	unsigned steps;			/* events come every 8192 clocks (0), or at random */
	unsigned speed;			/* one in so many things is a switch of the speed; 0: none */
	unsigned run;			/* clocks of a run */
	unsigned beat;			/* everything comes at multiples of this, as in games: much falls on one */
	unsigned quiet;			/* one in so many notes cannot be heard */
} y;

static void wait(unsigned n) { clock_ = (clock_ + n + y.beat - 1) & ~(y.beat - 1); }

static unsigned some_pitch(void)
{
	if (one_in(y.high))
		return 2047 - upto(one_in(2) ? 10 : 40);
	return one_in(4) ? upto(2047) : 1024 + upto(1000);
}
static void some_write(void)
{
	static const uint8_t edges[] = { 0x00, 0x08, 0xf0, 0xf8, 0xff, 0x80, 0x0f, 0x10, 0xf1, 0xf9, 0x19, 0x11 };
	const unsigned c = y.channel < 4 && !one_in(8) ? y.channel : upto(3);
	unsigned r, v = one_in(3) ? edges[upto(11)] : any() & 255;

	if (one_in(y.off)) {
		ask(WRITE, 0x26, one_in(3) ? 0 : 0x80 | (any() & 127), clock_);
		return;
	}
	switch (upto(15)) {
	case 0: r = 0x24; break;
	case 1: r = 0x25; v = one_in(3) ? v : 0xff; break;
	case 2: case 3:				/* the wave memory: some bytes, or all */
		if (one_in(2)) {
			for (unsigned k = 0; k < 16; k++)
				wait(y.gap < 64 ? 2 : 12), ask(WRITE, 0x30 + k, any() & 255, clock_);
			return;
		}
		r = 0x30 + upto(15);
		break;
	case 4: case 5: case 6: case 7: {	/* a note, as a game writes it */
		const int steep = !c && one_in(3);	/* its sweep finds at once that F is too high */
		const unsigned p = steep ? 1800 + upto(247) : some_pitch(), first = 0x10 + 5 * c;
		const unsigned step = y.gap < 64 ? upto(8) : 12 + upto(40);
		const unsigned volume = steep && one_in(2) ? 0x09 : one_in(y.quiet) ? upto(1) << 3 :
			one_in(4) ? any() & 255 : 0x10 + upto(0xef);

		if (steep)
			wait(step), ask(WRITE, first, upto(127) | 1, clock_);
		else if (one_in(2))
			wait(step), ask(WRITE, first, c == 2 ? 0x80 : c ? v : one_in(2) ? v & 0x7f : 0, clock_);
		if (one_in(2))
			wait(step), ask(WRITE, first + 1, v, clock_);
		wait(step);
		ask(WRITE, first + 2, c == 2 ? (volume < 16 ? 0 : any() & 0x60) : volume == 8 ? 8 + upto(7) : volume,
		    clock_);
		wait(step);
		ask(WRITE, first + 3, c != 3 ? p & 255 : one_in(2) ? any() & 0x3f : one_in(8) ? 0xd0 + 16 * upto(2) :
			any() & 255, clock_);
		wait(step);
		ask(WRITE, first + 4, (one_in(8) ? 0 : 0x80) | (one_in(4) ? 0x40 : 0) | p >> 8, clock_);
		if (one_in(4))				/* ... and again */
			wait(upto(60)), ask(WRITE, first + 4, 0x80 | p >> 8, clock_);
		return;
	}
	case 8: case 9:				/* only a pitch */
		r = 0x13 + 5 * c;
		if (c != 3)
			v = some_pitch() & 255;
		break;
	case 10: r = 0x12 + 5 * c; break;
	case 11: r = one_in(4) ? 0x10 + upto(0x2f) : 0x14 + 5 * c; break;
	case 12: r = 0x10; break;
	default: r = 0x10 + 5 * c + upto(4); break;
	}
	if (r == 0x26)
		r = 0x25;
	ask(WRITE, r, v, clock_);
}
/* A very high note that is at its end, and then an access and an event at one clock, where the timer runs out, too */
static void some_crowd(void)
{
	const unsigned c = upto(3), first = 0x10 + 5 * c;

	ask(WRITE, 0x25, 0xff, clock_);
	ask(WRITE, first, c == 2 ? 0x80 : upto(1) << 4 | upto(7), clock_);
	ask(WRITE, first + 1, 0xff - upto(1), clock_);
	ask(WRITE, first + 2, c == 2 ? 0x20 : any() & 255, clock_);
	ask(WRITE, first + 3, c == 3 ? upto(2) : 0xff - upto(3), clock_);
	ask(WRITE, first + 4, 0xc7, clock_);
	do {
		wait(upto(100));
		ask(WRITE, 0x24, any() & 255, clock_);
		ask(STEP, 0, 0, clock_);
	} while (!one_in(4));
}
/* a state that no game has made, or that none can make */
static void some_state(void)
{
	snd_t *s = &judge_gb.snd;
	unsigned left = 0;

	for (unsigned c = 0; c < 4; c++) {
		voice_t *v = &s->voice[c];

		if (c < 3 && one_in(2)) {
			s->reg[5 * c + 3] = (uint8_t)any();
			s->reg[5 * c + 4] = any() & 0x47;
		}
		v->length = (uint16_t)upto(c == 2 ? 256 : 64);
		if (v->on) {
			if (c < 2)
				v->held = (uint8_t)upto(1), v->place = (uint8_t)upto(7);
			if (c == 2)
				v->held = (uint8_t)any(), v->place = (uint8_t)upto(31);
			if (c != 2)
				v->volume = (uint8_t)upto(15), v->pace = (uint8_t)upto(7), v->stopped = one_in(2);
			v->next = s->clock + 1 + upto(c == 3 ? 55 : 8191);
			if (c < 3)
				v->fresh = (uint8_t)upto(1);
		}
	}
	if (s->voice[3].on) {
		s->noise = (uint16_t)upto(0x7fff);
		s->count = (uint16_t)upto(0x3fff);
	}
	if (s->voice[0].on) {
		s->shadow = (uint16_t)upto(2047);
		s->sweep_pace = (uint8_t)(1 + upto(7));
		s->sweep = (uint8_t)upto(1);
	}
	s->step = (uint8_t)upto(7);
	for (unsigned k = 0; k < 16; k++)
		s->ahead[k] = (int32_t)upto(2000000) - 1000000;
	s->level = (int32_t)upto(40000000) - 20000000;
	s->mean = (int32_t)upto(40000000) - 20000000;
	if (one_in(3)) {			/* any bytes that sound_fits() lets in: many, few, or about one */
		const unsigned few = one_in(2) ? 200 : one_in(2) ? 40 : 3;

		for (unsigned k = offsetof(snd_t, reg); k < offsetof(snd_t, ahead); k++)
			if (one_in(few))
				((uint8_t *)s)[k] = (uint8_t)(one_in(4) ? upto(3) : any());
		if (one_in(8))
			s->fast = (uint8_t)upto(3);
		s->step &= 7;
		s->beat &= 7;
		for (unsigned c = 0; c < 4; c++) {
			voice_t *v = &s->voice[c];

			v->place &= c < 2 ? 7 : 31;
			if (v->load > 2048)
				v->load = (uint16_t)upto(2048);
			if (v->on && v->next - s->clock - 1 > 8208)
				v->next = s->clock + 1 + upto(8208);
		}
		if (s->checking || one_in(8))
			s->check = s->clock + upto(64);
		if (one_in(8))
			s->ready = s->clock + upto(64);
	} else if (!s->voice[0].on && one_in(2)) {	/* what a channel that is off should not have */
		s->reg[NR12] &= 7;
		if (one_in(2))
			s->check = s->clock + upto(64);
		else
			*(one_in(3) ? &s->sweep_pace : one_in(2) ? &s->deaf : &s->sweep) = 1;
		left = 1;
	}
	if (s->checking && s->check - s->clock > 64)	/* from the last such state */
		s->check = s->clock;
	if (!sound_fits(s, s->clock))
		wrong("fit of the state", 0, 0, 1);
	gb.fast = judge_gb.fast;
	ask(LOAD, 0, 0, clock_);
	if (one_in(2))					/* a trigger looks at most of it */
		ask(WRITE, 0x14 + 5 * upto(3), 0x80 | upto(7), clock_);
	else if (left) {
		ask(WRITE, 0x13, any() & 255, clock_);
		ask(TO, 0, 0, clock_ += upto(20));
	}
}

/* to where a timer of the chip runs out, or the sweep looks, or near it */
static void near_something(void)
{
	const snd_t *s = &judge_gb.snd;
	const unsigned c = upto(5);
	const uint32_t t = (c < 4 ? s->voice[c].next : c == 4 ? s->check : s->ready) + upto(4) - 2;

	if (t - clock_ < 9000)
		clock_ = t;
}
/* may an event come now?  In an M-cycle it is before a read, and before a write */
static int before_this(void)
{
	const struct asked *a = &last[(asked - 1) & 255];

	return a->clock != clock_ || (a->kind != READ && !(a->kind == WRITE && a->reg == 0x26));
}

/* A sweep that soon comes to its end: events and questions just where it looks, and just behind the trigger */
static void some_sweep(void)
{
	const snd_t *s = &judge_gb.snd;
	unsigned n = 3 + upto(12);

	ask(WRITE, 0x10, upto(3) << 4 | upto(15), clock_);
	ask(WRITE, 0x11, any() & 255, clock_);
	ask(WRITE, 0x12, 0xf0, clock_);
	ask(WRITE, 0x13, any() & 255, clock_);
	wait(upto(3));
	ask(WRITE, 0x14, (one_in(3) ? 0xc0 : 0x80) | (3 + upto(4)), clock_);
	while (n--) {
		const uint32_t t = (one_in(3) ? s->ready : s->check) + upto(2) - 1;

		if (!one_in(4) && t - clock_ < 100)
			clock_ = t;
		else
			clock_ += upto(one_in(8) ? 100 : 6);
		if (one_in(3) && before_this())
			ask(STEP, 0, 0, clock_);
		if (one_in(8))
			ask(WRITE, one_in(3) ? 0x13 : 0x10, one_in(2) ? upto(127) : 0, clock_);
		if (one_in(2))
			clock_ += upto(3);
		if (one_in(2))
			ask(READ, 0x26, 0, clock_);
	}
}

static void one_case(void)
{
	static const unsigned gaps[] = { 4, 40, 300, 3000, 3000, 9000, 20000 };
	uint32_t next_step, end;
	unsigned n = 1 + upto(5);

	memset(&y, 0, sizeof(y));
	y.gap = gaps[upto(6)];
	y.writes = 8 + upto(50);
	y.reads = one_in(3) ? upto(8) : 0;
	y.high = one_in(3) ? 2 : one_in(2) ? 5 : 100;
	y.off = one_in(4) ? 20 : 400;
	y.channel = upto(7);
	y.steps = one_in(3);
	y.run = one_in(4) ? 1 + upto(400000) : 70224;
	y.beat = one_in(3) ? 1 : 2u << upto(2);
	y.quiet = one_in(3) ? 2 : 10;
	gb.cgb = one_in(2);
	y.speed = gb.cgb && one_in(3) ? 50 : 0;
	gb.fast = gb.cgb && one_in(3);
	gb.div = (uint16_t)any();
	clock_ = one_in(2) ? any() : upto(100000);
	runs = 0;
	ask(POWER, 0, 0, clock_);
	if (one_in(2))
		ask(WRITE, 0x25, 0xff, clock_);
	next_step = (clock_ + upto(8192)) & ~(y.beat - 1);
	while (n--) {
		unsigned things = y.gap < 300 ? 300 : 1000000;

		end = clock_ + y.run;
		for (; things && (int32_t)(end - clock_) > 0; things--) {
			const unsigned k = upto(63);

			if (!one_in(8))
				wait(upto(y.gap));
			else if (one_in(2))
				near_something();
			while (!y.steps && (int32_t)(clock_ - next_step) >= 0) {
				const uint32_t now = clock_;

				if ((int32_t)(next_step - last[(asked - 1) & 255].clock) >= 0)
					ask(STEP, 0, 0, next_step);
				next_step += 8192;
				clock_ = now;
			}
			gb.div = (uint16_t)any();
			if (y.speed && one_in(y.speed)) {
				gb.fast ^= 1;
				/* the machine brings the sound up behind each switch; here another thing may see it
				 * first, but not a read */
				if (one_in(2) && before_this())
					ask(STEP, 0, 0, clock_);
				else if (one_in(4))
					ask(WRITE, 0x24, any() & 255, clock_);
				else
					ask(TO, 0, 0, clock_);
			}
			if (y.steps && one_in(60))
				some_crowd();
			else if (y.steps && one_in(60))
				some_sweep();
			else if (k < y.writes)
				some_write();
			else if (k < y.writes + y.reads)
				ask(READ, one_in(4) ? 0x26 : gb.cgb && one_in(4) ? 0x76 + upto(1) : 0x10 + upto(47), 0,
				    clock_);
			else if (y.steps && one_in(3) && before_this())
				ask(STEP, 0, 0, clock_);
			if ((int32_t)(clock_ - next_step) > 20000)
				next_step = clock_;
		}
		ask(TO, 0, 0, clock_ += one_in(4) ? 0 : upto(one_in(8) ? 30000 : 300));
		if (!one_in(8))
			taken();
		if (one_in(3))
			ask(LOAD, 0, 0, clock_);
		if (one_in(6))
			some_state();
	}
	taken();
}

#ifndef __mips__				/* (in qemu it takes a while) */
/* sound_tone() adds and subtracts lines of the kernel in halves of 16 bits: is there room, whatever it begins with, and
 * wherever it ends? */
static void tone_fits(void)
{
	for (int clocks = 8; clocks <= TONE; clocks += 8) {
		const int per = clocks * 125;

		for (unsigned a0 = 1; a0 < 128; a0++)
			for (int x0 = 0; x0 < per; x0 += 8) {	/* (the lines begin at multiples of 8) */
				int x = x0, part[16], sum;
				unsigned a = a0;

				for (unsigned k = 0; k < 16; k++, x -= 16384)	/* what comes to one place */
					for (part[k] = 0; x < 16384; x += per) {
						const unsigned b = (a ^ a >> 1) & 1;

						if (b)
							part[k] += a & 1 ? -K[x >> 9][15 - k] : K[x >> 9][15 - k];
						a = a >> 1 | b << 6;
					}
				for (unsigned from = 0; from < 16; from++) {
					sum = 0;
					for (unsigned k = from; k < 16; k++) {
						sum += part[k];
						if (sum > 32767 || sum < -32767)
							wrong("half of the tone", (unsigned)clocks, sum, 32767);
					}
				}
			}
	}
}
#endif

int main(int argc, char **argv)
{
	long cases = argc > 1 ? atol(argv[1]) : 1000;
	uint32_t from = argc > 2 ? (uint32_t)strtoul(argv[2], NULL, 10) : 1;

	if (argc > 2 && !strcmp(argv[1], "-l")) {
		for (int i = 2; i < argc; i++)
			if (list(argv[i]))
				return 2;
		return 0;
	}
	signal(SIGSEGV, crash);
	signal(SIGBUS, crash);
	signal(SIGFPE, crash);
	where = "case";
#ifndef __mips__
	tone_fits();
#endif
	for (number = 0; number < cases; number++) {
		seed = (from + (uint32_t)number) * 2654435761u | 1;
		for (unsigned k = 0; k < 8; k++)
			any();
		one_case();
	}
	printf("%ld cases from %u on, all the same\n", cases, from);
	return 0;
}
#endif
