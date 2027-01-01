/* SPDX-License-Identifier: MIT
 *
 * test/sound_fast.c: sound_fast.c beside fm.c, psg.c and sound.c, on random work.  test/sound_fast.sh builds and runs
 * it.
 *
 * sound_fast [CASES [SEED]]
 *
 * This file is compiled twice: with -DSIMPLE it is the simple version under other names, without it the fast one and
 * the test.  Both get the same writes and reads at the same clocks.  Compared: each read, how long it stays the same,
 * and at the end of each picture all samples, md.fm, md.psg and the clocks.  A case is some pictures; it begins at
 * power on or from a random state, and has a style: what is written, how often, and which values it likes.  The last
 * lines say how often each of the loops was taken.
 *
 * No source of an emulator was read for it.
 */
#ifdef SIMPLE
#define md simple_md
#define cart simple_cart
#define md_sound simple_sound
#define md_sounds simple_sounds
#define sound_power simple_power
#define sound_fm simple_fm
#define sound_fm_read simple_fm_read
#define sound_fm_same simple_fm_same
#define sound_psg simple_psg
#define sound_fm_reset simple_fm_reset
#define sound_to simple_to
#include "../md.h"
md_t md;
cart_t cart;
#define key_code fm_key_code
#include "../fm.c"
#include "../psg.c"
#include "../sound.c"
#else
#include <stdio.h>
#include <stdlib.h>
#define LOOPS_ALL 130
static unsigned long taken[LOOPS_ALL], alone, nothing;	/* loops */
#define TAKEN(ways) (taken[ways]++)
#include "../sound_fast.c"

md_t md;
cart_t cart;
extern md_t simple_md;
extern cart_t simple_cart;
extern int16_t simple_sound[SOUND_MOST][2];
extern unsigned simple_sounds;
void simple_power(void), simple_fm(unsigned port, uint8_t v, uint32_t now), simple_psg(uint8_t v, uint32_t now);
void simple_fm_reset(uint32_t now), simple_to(uint32_t clock);
uint8_t simple_fm_read(unsigned port, uint32_t now);
uint32_t simple_fm_same(uint32_t now);

static uint32_t seed;
static uint32_t any(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	return seed ^= seed << 5;
}
static unsigned upto(unsigned n) { return (any() >> 7) % n; }
static int one_in(unsigned n) { return !upto(n); }

static unsigned long wrong, reads, asked, writes, samples, pictures;
static unsigned long the_case;
static const char *doing = "";

static void bad(const char *what, long a, long b)
{
	if (wrong++ < 20)
		printf("WRONG case %lu, %s: %s is %ld, not %ld\n", the_case, doing, what, a, b);
}

/* ---------------------------------------------------------------- both at once */

static uint32_t now;			/* the clock */

static void fm(unsigned port, uint8_t v)
{
	if (cart.machine != GENESIS)		/* there is none */
		return;
	writes++;
	sound_fm(port, v, now);
	simple_fm(port, v, now);
}
static void fm_register(unsigned r, uint8_t v)
{
	fm(r >> 7 & 2, (uint8_t)r);
	if (one_in(4))
		now += upto(500);
	fm(r >> 7 & 2 ? (one_in(8) ? 1 : 3) : 1, v);
}
static void psg_byte(uint8_t v)
{
	writes++;
	sound_psg(v, now);
	simple_psg(v, now);
}
/* can fm.c say how long the status stays?  Not with a counter that is over its end, which only a state can bring */
static int counts(void)
{
	return simple_md.fm.a_count < 0x400 && simple_md.fm.b_count < 0x100 && simple_md.fm.sixteenth < 16;
}
/* if no timer runs, both say "long": the fast one may count from the clock and not from the sample */
static int apart(uint32_t fast, uint32_t simple)
{
	return fast != simple && !(simple - simple_md.sound_clock == 0x8000u * MCLK_FM && fast - simple < MCLK_FM);
}
/* sound_fm_ask() beside what z80_mips.h makes of the other two */
static void ask(unsigned port)
{
	fm_ask_t a = { .most = now + upto(one_in(2) ? 3000 : 3000000) }, b = a;
	unsigned more = upto(2) * 4;
	uint8_t v = sound_fm_ask(port | more, now, &a), was = simple_fm_read(port, now);
	uint32_t until = simple_fm_same(now);

	b.busy = now;
	if (was & 0x80) {
		b.busy = until;
		if (!more)
			until = simple_fm_same(until);
	}
	b.until = md_past(until, b.most) ? b.most : until;
	if (v != was || a.flags != (was & 0x7fu))
		bad("the status, asked for with all about it", v, was);
	if (a.busy != b.busy)
		bad("the end of \"busy\"", (long)(a.busy - now), (long)(b.busy - now));
	if (apart(a.until, b.until))
		bad("so long the flags stay the same", (long)(a.until - now), (long)(b.until - now));
	asked++;
}
static void read_status(void)
{
	unsigned port = upto(4);
	uint8_t a, b;

	if (cart.machine != GENESIS)
		return;
	if (one_in(4) && counts() && simple_md.fm.flags < 4)
		ask(port);
	if (!one_in(8)) {
		a = sound_fm_read(port, now);
		b = simple_fm_read(port, now);
		reads++;
		if (a != b)
			bad("the status", a, b);
	}
	if (one_in(2) && counts()) {
		uint32_t c = sound_fm_same(now), d = simple_fm_same(now);

		if (apart(c, d))
			bad("so long the status stays the same", (long)(c - now), (long)(d - now));
	}
}

static void compare(void)
{
	const uint8_t *a = (const uint8_t *)&md.fm, *b = (const uint8_t *)&simple_md.fm;

	if (md_sounds != simple_sounds)
		bad("the number of samples", md_sounds, simple_sounds);
	for (unsigned i = 0; i < simple_sounds && i < SOUND_MOST; i++)
		if (md_sound[i][0] != simple_sound[i][0] || md_sound[i][1] != simple_sound[i][1]) {
			char text[40];

			snprintf(text, sizeof(text), "sample %u of %u", i, simple_sounds);
			bad(text, md_sound[i][0], simple_sound[i][0]);
			break;
		}
	for (unsigned i = 0; i < sizeof(fm_t); i++)
		if (a[i] != b[i]) {
			char text[60];

			if (i < sizeof(fm_channel_t) * 6)
				snprintf(text, sizeof(text), "md.fm: channel %zu, byte %zu", i / sizeof(fm_channel_t),
					 i % sizeof(fm_channel_t));
			else
				snprintf(text, sizeof(text), "md.fm: byte %zu behind the channels",
					 i - sizeof(fm_channel_t) * 6);
			bad(text, a[i], b[i]);
			break;
		}
	a = (const uint8_t *)&md.psg, b = (const uint8_t *)&simple_md.psg;
	for (unsigned i = 0; i < sizeof(psg_t); i++)
		if (a[i] != b[i]) {
			char text[40];

			snprintf(text, sizeof(text), "md.psg: byte %u", i);
			bad(text, a[i], b[i]);
			break;
		}
	if (md.sound_clock != simple_md.sound_clock)
		bad("md.sound_clock", (long)md.sound_clock, (long)simple_md.sound_clock);
	if (md.psg_clock != simple_md.psg_clock)
		bad("md.psg_clock", (long)md.psg_clock, (long)simple_md.psg_clock);
}

static void take(void)
{
	compare();
	samples += simple_sounds;
	if (!one_in(20))			/* sometimes nobody takes them */
		md_sounds = simple_sounds = 0;
}

/* ---------------------------------------------------------------- what is written */

/* a case likes some values more than others */
static struct {
	unsigned pace;				/* clocks from one thing to the next, on the average */
	unsigned dac, reads, psg, timers, keys, pitches, volumes, odd;	/* of 256 */
	unsigned ssg, lfo, csm, three;		/* of 256: is it on? */
	unsigned fast, loud, same;		/* envelopes, volumes, one value for all operators */
	unsigned ways;				/* 8: any algorithm, else this one */
	unsigned back;				/* one in so many comes with an earlier clock */
	unsigned channels;			/* so many are used */
	unsigned crumbs;			/* the sound is asked for all the time */
} style;

static uint8_t a_rate(void)
{
	switch (upto(4)) {
	case 0: return (uint8_t)(style.fast > upto(256) ? 31 - upto(4) : upto(4));
	case 1: return (uint8_t)(style.fast > upto(256) ? 20 + upto(12) : upto(16));
	default: return (uint8_t)upto(32);
	}
}
static uint8_t register_value(unsigned kind)
{
	switch (kind) {
	case 3: return one_in(8) ? (uint8_t)any() : (uint8_t)(upto(8) << 4 | (one_in(3) ? upto(16) : upto(5)));
	case 4:
		return one_in(12) ? (uint8_t)(any() | 0x60) : (uint8_t)upto(style.loud > upto(256) ? 24 : 128);
	case 5: return (uint8_t)(upto(4) << 6 | (one_in(3) ? 31 : a_rate()));
	case 6: return (uint8_t)(upto(2) << 7 | a_rate());
	case 7: return a_rate();
	case 8: return (uint8_t)(upto(16) << 4 | (one_in(3) ? 15 : upto(16)));
	default: return style.ssg > upto(256) ? (uint8_t)(8 | upto(8)) : one_in(8) ? (uint8_t)upto(256) : 0;
	}
}
static void channel_register(unsigned n, unsigned r, uint8_t v)
{
	fm_register((n > 2 ? 0x100 : 0) | r | n % 3, v);
}
static void set_pitch(unsigned n)
{
	channel_register(n, 0xa4, (uint8_t)(any() & (one_in(16) ? 0xff : 0x3f)));
	if (one_in(16))
		now += upto(3000);
	channel_register(n, 0xa0, (uint8_t)any());
}
static uint8_t a_connection(void)
{
	return (uint8_t)((style.ways < 8 ? style.ways : upto(8)) | (one_in(4) ? 0 : upto(8)) << 3);
}
static uint8_t sides(void)
{
	unsigned v = one_in(6) ? upto(4) << 6 : 0xc0;

	return (uint8_t)(style.lfo > upto(256) ? v | upto(4) << 4 | upto(8) : v);
}
static void instrument(unsigned n)
{
	for (unsigned kind = 3; kind < 10; kind++)
		for (unsigned i = 0; i < 4; i++) {
			channel_register(n, kind << 4 | i << 2, register_value(kind));
			if (one_in(8))
				now += upto(2000);
		}
	channel_register(n, 0xb0, a_connection());
	channel_register(n, 0xb4, sides());
	set_pitch(n);
}
static void set_mode(void)
{
	unsigned v = any() & 0x3f;

	if (style.three > upto(256))
		v |= style.csm > upto(256) ? 0x80 : 0x40 | upto(2) << 7;
	fm_register(0x27, (uint8_t)v);
}

static void something(void)
{
	unsigned n = upto(style.channels), what = upto(256);

	if (what < style.dac) {
		if (md.fm.address != 0x2a || one_in(3))
			fm(0, 0x2a);
		for (unsigned i = one_in(8) ? upto(40) : 1; i--; now += upto(style.pace * 2))
			fm(1, (uint8_t)any());
		return;
	}
	what = upto(256);
	if (what < style.reads) {
		if (one_in(10)) {
			sound_to(now);
			simple_to(now);
			take();
		}
		for (unsigned i = upto(12); i--; now += upto(1500))
			read_status();
		return;
	}
	what = upto(256);
	if (what < style.psg) {
		uint8_t v = (uint8_t)any();

		if (one_in(40)) {			/* the noise with tone 3 at its fastest */
			psg_byte((uint8_t)(0xc0 | upto(3)));
			psg_byte(0);
			psg_byte((uint8_t)(0xe3 | upto(2) << 2));
			v = (uint8_t)(0xf0 | upto(16));
		} else if (one_in(4))
			v |= 0x90;			/* a volume */
		else if (one_in(6))
			v = (uint8_t)(0xc0 | upto(4));	/* a very high tone 3, for the noise */
		if (style.same && v < 0x80 && one_in(2))
			v &= 0x40;
		psg_byte(v);
		return;
	}
	what = upto(256);
	if (what < style.timers) {
		switch (upto(4)) {
		case 0: fm_register(0x24, (uint8_t)(one_in(2) ? 0xff - upto(8) : any())); break;
		case 1: fm_register(0x25, (uint8_t)any()); break;
		case 2: fm_register(0x26, (uint8_t)(one_in(2) ? 0xff - upto(8) : any())); break;
		default: set_mode();
		}
		return;
	}
	what = upto(256);
	if (what < style.keys) {
		fm_register(0x28, (uint8_t)((one_in(4) ? any() & 0xf0 : one_in(2) ? 0xf0 : 0) | (n > 2) << 2 | n % 3));
		return;
	}
	what = upto(256);
	if (what < style.pitches) {
		if (style.three > upto(256)) {
			fm_register(0xac + upto(3), (uint8_t)(any() & 0x3f));
			fm_register(0xa8 + upto(4), (uint8_t)any());
		} else {
			set_pitch(n);
		}
		return;
	}
	what = upto(256);
	if (what < style.volumes) {
		unsigned kind = one_in(2) ? 4 : 3 + upto(7);

		channel_register(n, kind << 4 | upto(4) << 2, register_value(kind));
		return;
	}
	if (upto(256) >= style.odd)
		return;
	switch (upto(12)) {
	case 0: instrument(n); break;
	case 1: channel_register(n, 0xb4, sides()); break;
	case 2: channel_register(n, 0xb0, a_connection()); break;
	case 3:
		if (one_in(3))
			fm_register(0x22, (uint8_t)(style.lfo > upto(256) ? 8 | upto(8) : any()));
		break;
	case 4: fm_register(0x2b, (uint8_t)(one_in(3) ? any() : style.dac ? 0x80 : 0)); break;
	case 5: fm_register(upto(0x200), (uint8_t)any()); break;	/* any register, also those that are none */
	case 6:
		if (one_in(20)) {
			sound_fm_reset(now);
			simple_fm_reset(now);
		}
		break;
	case 7:
		if (one_in(20)) {
			sound_to(now);
			simple_to(now);
			take();
		}
		break;
	case 8:
		if (cart.machine != GENESIS) {
			sound_to(now);
			simple_to(now);
			md.psg.stereo = simple_md.psg.stereo = (uint8_t)any();
		}
		break;
	case 9:
		if (one_in(20))
			now += upto(3) ? upto(300000) : one_in(8) ? upto(80000000) : upto(6000000);
		break;
	case 10:
		for (unsigned i = upto(20); i--; now += upto(64))	/* many in one sample */
			channel_register(n, 0x30 + upto(28) * 4, (uint8_t)any());
		break;
	default:
		if (one_in(4))
			for (unsigned i = 0; i < style.channels; i++)
				fm_register(0x28, (uint8_t)(0xf0 | (i > 2) << 2 | i % 3));
	}
}

/* ---------------------------------------------------------------- a case */

static void choose(void)
{
	static const uint32_t paces[8] = { 20, 200, 700, 1100, 2500, 6000, 20000, 80000 };

	memset(&style, 0, sizeof(style));
	style.pace = paces[upto(8)];
	style.dac = one_in(3) ? 40 + upto(200) : 0;
	style.reads = one_in(3) ? upto(200) : 4;
	style.psg = one_in(2) ? upto(200) : 0;
	style.timers = one_in(3) ? upto(200) : 4;
	style.keys = upto(200);
	style.pitches = upto(120);
	style.volumes = upto(160);
	style.odd = one_in(2) ? 30 : 160;
	style.ssg = one_in(4) ? 160 : 0;
	style.lfo = one_in(3) ? 220 : 0;
	style.three = one_in(5) ? 200 : 0;
	style.csm = one_in(2) ? 200 : 0;
	style.fast = one_in(2) ? 40 : 200;
	style.loud = one_in(3) ? 220 : 40;
	style.same = one_in(2);
	style.ways = one_in(3) ? 8 : upto(8);
	style.back = one_in(2) ? 10 : 100000;
	style.channels = one_in(3) ? 6 : 1 + upto(6);
	style.crumbs = one_in(12);
}

/* a state as md_fits() lets it pass */
static void any_state(void)
{
	uint8_t *p = (uint8_t *)&simple_md.fm;
	fm_t *f = &simple_md.fm;
	psg_t *s = &simple_md.psg;
	int strict = !one_in(8);		/* only what the chips can come to */

	for (unsigned i = 0; i < sizeof(fm_t); i++)
		p[i] = (uint8_t)any();
	p = (uint8_t *)s;
	for (unsigned i = 0; i < sizeof(psg_t); i++)
		p[i] = (uint8_t)any();
	for (unsigned n = 0; n < 6; n++) {
		fm_channel_t *c = &f->channel[n];

		c->pitch &= 0x3fff;
		c->connect = a_connection();
		c->sides = sides();
		for (unsigned i = 0; i < 4; i++) {
			fm_op_t *o = &c->op[i];

			for (unsigned k = 0; k < 7; k++)
				o->reg[k] = register_value(k + 3);
			o->state &= 3;
			o->level = one_in(4) ? (uint16_t)(one_in(2) ? 0x3ff : 0) : o->level & 0x3ff;
			o->key &= 1;
			o->on &= 1;
			o->turned &= 1;
			if (strict) {
				o->phase &= 0xfffff;
				o->out = (int16_t)(o->out >> 2);
			}
		}
		if (strict)
			c->before = (int16_t)(c->before >> 2);
	}
	for (unsigned i = 0; i < 3; i++)
		f->pitch3[i] &= 0x3fff;
	f->lfo_step &= 127;
	f->address &= 0x1ff;
	f->a &= 0x3ff;
	f->b &= 0xff;
	f->mode &= style.three ? 0xff : 0x3f;
	if (strict) {
		f->third %= 3;
		f->lfo_count %= 6;
		f->a_count &= 0x3ff;
		f->b_count &= 0xff;
		f->sixteenth &= 15;
		f->csm &= 1;
	}
	simple_md.sound_clock = now - upto(1000);
	f->busy = simple_md.sound_clock + upto(3000) - 1000;
	for (unsigned i = 0; i < 4; i++) {
		s->tone[i] = (uint16_t)(one_in(4) ? upto(4) : upto(0x400));
		s->count[i] = (uint16_t)(one_in(4) ? upto(4) : upto(0x400));
		s->volume[i] &= 15;
		if (!strict && one_in(4))
			s->tone[i] = s->count[i] = (uint16_t)any();
	}
	s->high &= 15;
	s->chosen &= 7;
	if (cart.machine != GAME_GEAR)
		s->stereo = 0xff;
	s->now &= strict ? 0x7fff : 0xffff;
	s->steady = (int32_t)any() >> 3;
	simple_md.psg_clock = simple_md.sound_clock + (strict ? upto(5) * 48 : upto(240));
	md.sound_clock = simple_md.sound_clock;
	md.psg_clock = simple_md.psg_clock;
	md.fm = simple_md.fm;
	md.psg = simple_md.psg;
}

static void a_case(void)
{
	unsigned many = 1 + upto(4), picture = one_in(4) ? 313 * MCLK_LINE : 262 * MCLK_LINE;

	choose();
	if (one_in(12)) {			/* nobody asks for the sound for a long time */
		picture *= 2 + upto(6);
		if (one_in(3)) {		/* and for longer still, but nothing reaches a channel */
			picture *= 3;
			style.pace = 20000;
			style.dac = 40;
			style.reads = 0;
			style.psg = 256;
		}
	}
	cart.machine = simple_cart.machine = one_in(6) ? (one_in(2) ? MASTER_SYSTEM : GAME_GEAR) : GENESIS;
	if (cart.machine != GENESIS)
		style.psg = 100 + upto(150);
	doing = "from power on";
	now = one_in(4) ? 0u - upto(4000000) : any();	/* the clock runs over */
	md.clock = simple_md.clock = now;
	md.psg.stereo = simple_md.psg.stereo = 0;
	sound_power();
	simple_power();
	md_sounds = simple_sounds = 0;
	if (one_in(3)) {
		doing = "from a state";
		any_state();
		if (one_in(3)) {		/* before the first sample */
			set_mode();
		} else if (one_in(3)) {
			sound_to(now);
			simple_to(now);
			take();
		}
	} else if (!one_in(4)) {
		for (unsigned n = 0; n < style.channels; n++)
			instrument(n);
		if (style.lfo)
			fm_register(0x22, (uint8_t)(8 | upto(8)));
		if (style.dac)
			fm_register(0x2b, 0x80);
		if (!one_in(4))
			for (unsigned n = 0; n < style.channels; n++)
				fm_register(0x28, (uint8_t)(0xf0 | (n > 2) << 2 | n % 3));
	}
	while (many--) {
		uint32_t end = now + picture;

		while (!md_past(now, end)) {
			uint32_t was = now;

			something();
			if (one_in(style.back)) {		/* another processor, which is a bit behind */
				uint32_t then = now;

				now -= upto(one_in(4) ? 6000 : 400);
				if (one_in(2))
					read_status();
				else if (style.psg)
					psg_byte((uint8_t)any());
				else
					fm_register(0x40 + upto(16), (uint8_t)any());
				now = then;
			}
			now += now == was || !one_in(4) ? 1 + upto(style.pace * 2) : 0;
			if (style.crumbs && one_in(40)) {
				sound_to(now);
				simple_to(now);
				compare();
			}
			if (now - was > picture)
				break;
		}
		sound_to(now);
		simple_to(now);
		take();
		pictures++;
		if (one_in(12)) {
			doing = "from a state in the middle";
			any_state();
		}
	}
}

int main(int count, char **arg)
{
	unsigned long cases = count > 1 ? strtoul(arg[1], NULL, 0) : 1000;
	unsigned long first = count > 2 ? strtoul(arg[2], NULL, 0) : 1;
	unsigned ways = 0, least = 0;

	for (the_case = first; the_case < first + cases && wrong < 20; the_case++) {
		seed = (uint32_t)(the_case * 2654435761u) | 1;
		for (unsigned i = 0; i < 4; i++)
			any();
		a_case();
	}
	for (unsigned i = 0; i < SKIP; i++) {
		ways += !!taken[i];
		if (heard[i >> 4] & ~i & 15) {			/* somebody is heard: a loop of its own */
			nothing += !taken[i];
			if (!taken[least] || taken[i] < taken[least])
				least = i;
		} else {
			alone += taken[i];
		}
	}
	printf("%lu cases, %lu pictures, %lu writes, %lu reads, %lu questions, %lu samples: %lu wrong\n", cases, pictures,
	       writes, reads, asked, samples, wrong);
	printf("loops: %u taken, %lu never, the rarest %lu times (algorithm %u, silent %x), %lu that do not exist; "
	       "nothing %lu, S1 %lu\n",
	       ways, nothing, taken[least], least >> 4, least & 15, alone, taken[SKIP], taken[FIRST]);
	return wrong || alone;
}
#endif
