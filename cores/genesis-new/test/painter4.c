/* SPDX-License-Identifier: MIT
 *
 * Test of vdp4.c and painter4.c together, the picture of the Master System and the Game Gear.  Does the painter show
 * the same, and find the same about the sprites, as picture4.c, which looks at everything when a line is drawn?  Does
 * vdp4.c tell it everything in time?  Beside them the same vdp4.c runs with picture4.c.  Both get the same random work
 * through the ports, made for what a picture can show: sprites that meet and leave the picture, tables that lie in each
 * other, colours, scroll and registers that change on each line, all modes and heights, pictures that nobody sees, a
 * status that is read at any time, loaded states.  At the end of each picture, and sometimes in the middle, both must
 * show the same and be in the same state, to the byte.  Each second round is a calm one: there little changes from one
 * picture to the next, and the painter leaves standing what was there.
 * What vdp4_stop(), vdp4_quiet() and vdp4_draws() promise is looked at on the other one.
 * painter4.sh builds it.  What the dots of a line are in the first place is checked by sms.c.
 * No source of an emulator was read for it.
 *
 * painter4 [ROUNDS [SEED]]: a round is a console with 10 pictures.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include "md.h"

/* the other one: painter4.sh gives its names this beginning */
extern md_t plain_md;
extern uint16_t plain_md_picture[LINES_MOST][320], plain_md_width, plain_md_lines;
extern uint8_t plain_md_blind;
void plain_vdp4_power(void), plain_vdp4_to(uint32_t), plain_vdp4_write(unsigned, uint8_t), plain_vdp4_loaded(void);
uint8_t plain_vdp4_read(unsigned);
int plain_vdp4_interrupt(void);

md_t md, plain_md;
cart_t cart;
uint16_t md_rgb[3][16], md_width, md_lines, plain_md_picture[LINES_MOST][320], plain_md_width, plain_md_lines;
uint8_t md_blind, plain_md_blind;

/* Nobody may write in front of the picture or behind it: the compiler's checks see that, or else this */
#ifdef __SANITIZE_ADDRESS__
struct md_shown md_shown __attribute__((aligned(16)));
static int spilled(void) { return 0; }
#else
struct { uint32_t front[64]; struct md_shown shown; uint32_t behind[256]; } around __attribute__((aligned(16)));
__asm__(".globl md_shown\n.set md_shown, around + 256");
static int spilled(void)
{
	uint32_t any = 0;

	for (unsigned i = 0; i < 64; i++)
		any |= around.front[i];
	for (unsigned i = 0; i < 256; i++)
		any |= around.behind[i];
	return any != 0;
}
#endif

static uint32_t seed;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static unsigned below(unsigned n) { return (rnd() >> 4) % n; }
static unsigned one_in(unsigned n) { return !below(n); }

/* ---------------------------------------------------------------- the same for both */
static const char *wrong;
static uint32_t quiet;				/* what vdp4_quiet() said, as long as it counts */
static unsigned is_quiet;
static unsigned pictures, unseen, loads, reads, quiet_reads, looks;
static unsigned hidden, lost;		/* some lines of this picture are not drawn; of one before only one side has them */

static void put(unsigned port, unsigned v)
{
	is_quiet = 0;
	vdp4_write(port, (uint8_t)v);
	plain_vdp4_write(port, (uint8_t)v);
}
static void reg(unsigned r, unsigned v) { put(1, v & 0xff), put(1, 0x80 | r); }
static void address(unsigned code, unsigned a) { put(1, a & 0xff), put(1, code << 6 | (a >> 8 & 0x3f)); }
static unsigned get(unsigned port)
{
	const uint8_t a = vdp4_read(port), b = plain_vdp4_read(port);

	if (a != b && !wrong)
		wrong = port == 1 ? "the status" : "what a port says";
	return b;
}
static void status(void)
{
	const int silent = is_quiet && md_past(quiet, md.clock) && quiet != md.clock;
	const unsigned v = get(1);

	reads++;
	quiet_reads += silent != 0;
	if (silent && v != 0x1f && !wrong)
		wrong = "vdp4_quiet(): the status is another one before";
	quiet = vdp4_quiet();
	is_quiet = 1;
}

static void compare(int whole)
{
	unsigned n;

	vdp4_to(md.clock);
	plain_vdp4_to(plain_md.clock);
	painter4_finish();
	if (whole && !md_blind && !hidden)
		lost = 0;
	/* all lines so far; if there are lost ones only those that came behind them */
	n = md_blind || (lost && (hidden || plain_md.vdp.line >= plain_md.vdp.lines)) ? 0 :
	    whole ? plain_md_lines : plain_md.vdp.line;
	for (unsigned y = 0; !wrong && y < n; y++) {
		const unsigned gear = cart.machine == GAME_GEAR, height = gear ? 144 : plain_md.vdp.lines;

		if (!whole && y >= height)
			break;
		if (!whole && gear && y + (plain_md.vdp.lines - 144u) / 2 >= plain_md.vdp.line)
			break;
		if (memcmp(md_picture[y], plain_md_picture[y], gear ? 320 : 512)) {
			printf("line %u of the screen\n", y);
			wrong = "the picture";
		}
	}
	if (!wrong && whole && !md_blind && (md_width != plain_md_width || md_lines != plain_md_lines))
		wrong = "the size of the picture";
	if (!wrong && memcmp(&md, &plain_md, offsetof(md_t, sram))) {
		const uint8_t *a = (const uint8_t *)&md, *b = (const uint8_t *)&plain_md;

		wrong = "the state";
		for (unsigned i = 0, n = 0; i < offsetof(md_t, sram) && n < 8; i++)
			if (a[i] != b[i])
				printf("byte %u of the picture chip: %02x, not %02x\n", i - (unsigned)offsetof(md_t, vdp), a[i], b[i]), n++;
	}
	if (!wrong && spilled())
		wrong = "something is beside the picture";
}

/* so many lines are drawn */
static unsigned drawn(void)
{
	const vdp_t *v = &plain_md.vdp;
	const unsigned n = v->line + (v->event == 0);	/* 0: the next thing to come is the start of a line */

	return n < v->lines ? n : v->lines;
}
static void pass(unsigned clocks)		/* but not over the end of a picture */
{
	while (clocks && !wrong && !plain_md.vdp.frame_done) {
		uint32_t stop, draws, t = clocks;
		unsigned before, lines;
		int asks;

		vdp4_to(md.clock);
		plain_vdp4_to(plain_md.clock);
		if (plain_md.vdp.frame_done)
			break;
		if (one_in(12)) {			/* far on, over all that comes, but not to another picture's end */
			const vdp_t *v = &plain_md.vdp;
			const unsigned all = cart.pal ? 313 : 262;

			lines = (v->line >= v->lines ? all + 190 : one_in(2) ? v->lines - 1u : all - 1) - v->line;
			t = (lines - 1) * MCLK_LINE;
			if (lines && t && t < clocks) {
				md.clock += t, plain_md.clock += t, clocks -= t;
				continue;
			}
			t = clocks;
		}
		stop = vdp4_stop() - md.clock;
		draws = vdp4_draws() - md.clock;
		if (stop - 1 > 2000000 || draws - 1 > 2000000) {
			wrong = "vdp4_stop() or vdp4_draws(): not after now";
			break;
		}
		if (t > stop)
			t = one_in(4) && stop > 1 ? stop - 1 : stop;
		if (t > draws && one_in(8))
			t = one_in(2) && draws > 1 ? draws - 1 : draws;
		before = drawn(), lines = plain_md.vdp.line, asks = plain_vdp4_interrupt();
		md.clock += t, plain_md.clock += t, clocks -= t;
		if (!one_in(4))				/* somebody else may bring it up to the clock */
			vdp4_to(md.clock);
		plain_vdp4_to(plain_md.clock);
		if (t < stop && (plain_vdp4_interrupt() != asks || plain_md.vdp.frame_done))
			wrong = "vdp4_stop(): something came before";
		if (t < draws ? plain_md.vdp.line >= lines && drawn() != before : drawn() == before)
			wrong = "vdp4_draws(): a line was drawn before, or none then";
		if (is_quiet && !md_past(plain_md.clock, quiet) &&
		    (plain_md.vdp.vint | plain_md.vdp.hint | plain_md.vdp.over | plain_md.vdp.hit))
			wrong = "vdp4_quiet(): a flag came before";
	}
}

/* ---------------------------------------------------------------- work */
enum { LINE = MCLK_LINE };
static unsigned now(void) { return md.vdp.line < md.vdp.lines ? md.vdp.line : 0; }
static unsigned names(void)
{
	return md.vdp.lines == 192 ? (md.vdp.reg[2] & 14u) << 10 : (md.vdp.reg[2] & 12u) << 10 | 0x700;
}
static unsigned list(void) { return (md.vdp.reg[5] & (md.vdp.reg[0] & 4 ? 0x7eu : 0x7fu)) << 7; }
static unsigned height(void) { return (md.vdp.reg[1] & 2 ? 16u : 8) << (md.vdp.reg[1] & 1); }

static unsigned beside;				/* where sprites like to be: then they meet */
static unsigned some_y(void)
{
	switch (below(8)) {
	case 0: return rnd() & 255;
	case 1: return one_in(3) ? 0xd0 : 0xe0;
	case 2: return (0u - below(height() + 2)) & 255;	/* it comes in from above */
	case 3: return (md.vdp.lines - 1 - below(height() + 2)) & 255;
	case 4: return (now() + below(20)) & 255;
	default: return (beside + below(24)) & 255;
	}
}
static unsigned some_x(void)
{
	static const uint8_t edge[] = { 0, 8, 248, 40, 48, 208, 32, 255 };

	return one_in(3) ? rnd() & 255 : one_in(4) ? (edge[below(8)] + below(17) - 8) & 255 :
	       (2 * beside + below(one_in(2) ? 12 : 80)) & 255;
}
static void sprite(unsigned i)
{
	if (md.vdp.reg[0] & 4) {
		address(1, list() + i);
		put(0, some_y());
		if (one_in(3))
			return;
		address(1, list() + 0x80 + 2 * i);
		put(0, some_x());
		put(0, below(one_in(8) ? 256 : 24));
	} else {
		address(1, list() + 4 * (i & 31));
		put(0, some_y());
		put(0, some_x());
		put(0, below(one_in(8) ? 256 : 24));
		put(0, (below(4) ? below(16) : 0) | (one_in(4) ? 0x80 : 0) | (one_in(4) ? rnd() & 0x70 : 0));
	}
}
static void dots_of_a_sprite(void)		/* the pattern of one of them, or its lower half, has other dots */
{
	const uint8_t *v = (const uint8_t *)md.vram, all = (uint8_t)(one_in(2) ? 0 : one_in(2) ? 0xff : rnd());
	const unsigned i = below(one_in(2) ? 8 : 32), mode4 = md.vdp.reg[0] & 4, size = mode4 ? 32 : 8;
	unsigned name = v[mode4 ? list() + 0x81 + 2 * i : list() + 4 * i + 2], n = one_in(2) ? size : 1 + below(4);

	if (md.vdp.reg[1] & 2)
		name = mode4 ? (name & 0xfe) + below(2) : (name & 0xfc) + below(4);
	address(1, (mode4 ? (md.vdp.reg[6] & 4u) << 11 : (md.vdp.reg[6] & 7u) << 11) + name * size + below(size + 1 - n));
	while (n--)
		put(0, all);
}
/* Only two sprites, which can meet on lines that come soon, and their patterns are full or empty and become another.
 * The status is read all the time: the painter has looked at these lines before they come */
static void a_pair(void)
{
	const unsigned mode4 = md.vdp.reg[0] & 4, size = mode4 ? 32 : 8;
	const unsigned y = now() + below(30), x = one_in(4) ? some_x() : 60 + below(100), name = below(64) * 4;

	address(1, list());
	for (unsigned i = 0; i < 128; i++)
		put(0, mode4 || !(i & 3) ? 0xe0 : 0);
	for (unsigned i = 0; i < 2; i++) {
		const uint8_t at[4] = { (uint8_t)(y + (i ? below(20) : 0)), (uint8_t)(x + (i ? below(24) : 0)),
			(uint8_t)(name + 4 * i), 15 };

		address(1, list() + (mode4 ? i : 4 * i));
		for (unsigned k = 0; k < (mode4 ? 1 : 4); k++)
			put(0, at[k]);
		if (mode4)
			address(1, list() + 0x80 + 2 * i), put(0, at[1]), put(0, at[2]);
	}
	for (unsigned k = 0; k < 20 && !wrong && !plain_md.vdp.frame_done; k++) {
		const unsigned one = name + below(8), dots = one_in(2) ? 0xff : 0;

		address(1, (mode4 ? (md.vdp.reg[6] & 4u) << 11 : (md.vdp.reg[6] & 7u) << 11) + one * size);
		for (unsigned i = 0; i < size; i++)
			put(0, dots);
		if (k > 8)
			pass(below(3 * LINE)), status();
	}
}
static unsigned some_register(unsigned r)
{
	switch (r) {
	case 0: return (one_in(12) ? rnd() : 4 | (rnd() & 0xea)) & (one_in(3) ? 0xff : 0xdf);
	case 1: return (one_in(6) ? 0 : 0x40) | (rnd() & 0x23) | (one_in(6) ? rnd() & 0x98 : 0);
	case 2: return one_in(3) ? rnd() : 0xff;
	case 3: return one_in(2) ? rnd() : 0xff;
	case 4: return one_in(2) ? rnd() : 0xff;
	case 5: return one_in(3) ? rnd() : 0xff - below(3);
	case 6: return one_in(2) ? 0xff : rnd();
	case 10: return one_in(4) ? rnd() : below(20);
	default: return rnd();
	}
}
static void colours(unsigned n)
{
	address(3, one_in(2) ? 0 : rnd() & 63);
	while (n--)
		put(0, rnd());
}
static void line_by_line(void)			/* as games do with an interrupt on each line */
{
	const unsigned what = rnd(), many = one_in(4) ? 64 : 1 + below(3);
	unsigned x = rnd();

	for (unsigned n = 2 + below(70); n-- && !plain_md.vdp.frame_done && !wrong; x += what >> 8 & 3) {
		pass(md.vdp.line_at + LINE - md.clock + below(200));
		if (what & 1)
			status();
		if (what & 2)
			reg(8, x);
		if (what & 4)
			colours(many);
		if (what & 8)
			reg(what >> 12 & 7, some_register(what >> 12 & 7));
		if (what & 16)
			sprite(below(64));
	}
}
static void some_work(void)
{
	unsigned a, n = 1 + below(4);

	switch (below(20)) {
	case 0: case 1: case 2:
		while (n--)
			sprite(below(64));
		break;
	case 3:						/* a whole list */
		beside = 8 + below(one_in(2) ? 100 : 180);
		n = below(65);
		for (unsigned i = 0; i < n; i++)
			sprite(i);
		break;
	case 4: case 5:					/* cells */
		a = names() + 2 * below(32 * 32);
		address(1, a);
		for (n *= 2; n--; ) {
			const unsigned name = below(one_in(3) ? 512 : 24) | (one_in(3) ? rnd() & 0x1e00 : 0);

			for (unsigned k = one_in(3) ? 1 + below(9) : 1; k--; )
				put(0, name), put(0, name >> 8);
		}
		break;
	case 6: case 7:					/* patterns */
		if (one_in(2)) {
			dots_of_a_sprite();
			break;
		}
		address(1, below(24) * 32 + below(32) + (one_in(2) ? 0x2000 : 0));
		while (n--)
			put(0, one_in(2) ? 0 : rnd());
		break;
	case 8:						/* anywhere */
		address(one_in(8) ? 2 * below(2) : 1, rnd());
		while (n--)
			put(0, rnd());
		break;
	case 9: case 10: colours(n); break;
	case 11: case 12: n = below(11), reg(n, some_register(n)); break;
	case 13: reg(one_in(2) ? 8 : 9, rnd()); break;
	case 14: case 15: status(); break;
	case 16: (void)get(one_in(2) ? 0 : 2); break;
	case 17:
		if (one_in(2))
			line_by_line();
		else if (one_in(2))
			a_pair();
		break;
	case 18:
		if (one_in(3))
			looks++, compare(0);
		break;
	default: put(1, rnd()); break;
	}
}

/* What changes in a calm round: seldom more than one thing in a picture.  Some put it back in the next one */
static unsigned back[2];			/* this register, and what it was; 0: none */
static void other_register(unsigned r, unsigned v)
{
	if (one_in(2))
		back[0] = r, back[1] = md.vdp.reg[r];
	reg(r, v);
}
static void calm_work(void)
{
	const uint8_t *v = (const uint8_t *)md.vram, *r = md.vdp.reg;
	unsigned n = 1 + below(4), a;

	switch (below(20)) {
	case 0: case 1: case 2: case 3:
		while (n--)
			sprite(below(one_in(4) ? 64 : 8));
		break;
	case 4:						/* one goes on a little */
		a = list() + (one_in(2) ? below(8) : 0x80 + 2 * below(8));
		n = v[a & 0x3fff];
		address(1, a), put(0, n + below(17) - 8);
		break;
	case 5: colours(1); break;
	case 6: address(3, 16 + (r[7] & 15)), put(0, rnd()); break;
	case 7: case 8:					/* cells: another place, colours, priority or pattern */
		a = names() + 2 * below(32 * 28);
		n = v[a & 0x3fff] | (unsigned)v[(a + 1) & 0x3fff] << 8;
		address(1, a);
		n ^= one_in(2) ? 1u << below(13) : rnd() & 0x1fff;
		put(0, n), put(0, n >> 8);
		break;
	case 9: case 10: case 11:			/* a row of a pattern that is there, or of any one */
		a = one_in(4) ? below(512) : v[(names() + 2 * below(32 * 28)) & 0x3fff];
		address(1, 32 * a + below(32));
		while (n--)
			put(0, rnd());
		break;
	case 12: other_register(8, r[8] + (one_in(2) ? 8 * below(32) : below(4))); break;
	case 13: other_register(9, r[9] + (one_in(2) ? 8 * below(28) : below(4))); break;
	case 14: other_register(7, rnd()); break;
	case 15: other_register(0, r[0] ^ 0x20u << below(3)); break;
	case 16: other_register(2, r[2] ^ 1u << below(4)); break;
	case 17: other_register(1, r[1] ^ (one_in(2) ? 0x40 : 1u << below(5))); break;
	case 18: a = one_in(3) ? 0 : 5 + below(2), other_register(a, some_register(a)); break;
	default: status(); break;
	}
}
/* from here on somebody looks, or nobody any more */
static void look_away(void)
{
	vdp4_to(md.clock);
	plain_vdp4_to(plain_md.clock);
	painter4_finish();
	md_blind = plain_md_blind = !md_blind;
	hidden = 1;
}
static void calm_picture(const unsigned split[3])
{
	const unsigned work = below(3), pause = 1 + below(one_in(3) ? 40 : 400);

	if (back[0] && below(4))
		reg(back[0], back[1]);
	back[0] = 0;
	if (below(4))					/* in most of them there is something to see */
		reg(0, md.vdp.reg[0] | 4), reg(1, (md.vdp.reg[1] | 0x40) & (one_in(8) ? 0xff : 0xe7));
	for (unsigned k = 0; k < work && one_in(2); k++)
		calm_work();
	if (split[0]) {					/* two parts that scroll on their own */
		reg(8, split[1]);
		while (!plain_md.vdp.frame_done && !wrong && !(md.vdp.line < md.vdp.lines && md.vdp.line >= split[0]))
			pass(LINE);
		reg(8, split[2]);
	}
	for (unsigned k = 0; !plain_md.vdp.frame_done && !wrong; k++) {
		pass(1 + below(pause * LINE));
		if (k < work)
			calm_work();
		if (one_in(40))
			looks++, compare(0);
		if (one_in(md_blind ? 4 : 40))
			look_away();
	}
}

/* ---------------------------------------------------------------- pictures */
static void some_memory(void)
{
	uint8_t *v = (uint8_t *)md.vram;
	const unsigned empty = below(4), few = one_in(2) ? 16 : 512;

	for (unsigned i = 0; i < 0x4000; i++)
		v[i] = below(4) < empty ? 0 : (uint8_t)(empty == 2 ? rnd() & rnd() : rnd());
	for (unsigned i = 0x3700; i < 0x3f00; i += 2) {
		const unsigned name = below(few) | (one_in(2) ? rnd() & 0x1e00 : 0);

		if (i >= 0x3702 && below(3))		/* as the one before */
			v[i] = v[i - 2], v[i + 1] = v[i - 1];
		else
			v[i] = (uint8_t)name, v[i + 1] = (uint8_t)(name >> 8);
	}
	for (unsigned i = 0; i < 32; i++)
		md.vdp.cram[i] = (uint16_t)(rnd() & (cart.machine == GAME_GEAR ? 0xfff : 0x3f));
}
static void first_picture(void)
{
	const unsigned old = one_in(5), tall = one_in(3);

	memset(&md, 0, sizeof(md));
	memset(&cart, 0, sizeof(cart));
	cart.machine = one_in(3) ? GAME_GEAR : MASTER_SYSTEM;
	cart.pal = one_in(3);
	cart.first_chip = one_in(4);
	md.clock = rnd();
	memcpy(&plain_md, &md, sizeof(md));
	vdp4_power();
	plain_vdp4_power();
	beside = 8 + below(150);
	some_memory();
	memcpy(&plain_md, &md, sizeof(md));
	md_blind = plain_md_blind = hidden = 0, lost = 1;
	is_quiet = 0;
	vdp4_loaded();
	plain_vdp4_loaded();
	for (unsigned r = 0; r < 11; r++)
		reg(r, some_register(r));
	if (old)
		reg(0, below(2) * 2 | (rnd() & 0xf8)), reg(1, 0x40 | (rnd() & 3) | (1u << below(4) << 2 & 0x18));
	else
		reg(0, 6 | (rnd() & 0xe8)), reg(1, 0x40 | (rnd() & 3) | (tall ? 8u << below(2) : 0));
	for (unsigned i = 0; i < 64; i++)
		sprite(i);
}
static void ten_pictures(void)
{
	static md_t away;
	const unsigned calm = one_in(2), split[3] = { one_in(3) ? 1 + below(180) : 0, rnd(), rnd() };
	unsigned kept = 0;

	first_picture();
	back[0] = 0;
	if (calm && below(8))
		reg(0, 4 | (rnd() & 0xa2)), reg(2, 0xff);
	for (unsigned p = 0; p < 10 && !wrong; p++) {
		static const unsigned most[] = { 150, 20, 4, 1 };
		const unsigned pause = most[below(4)] * LINE;

		if (calm)
			calm_picture(split);
		while (!plain_md.vdp.frame_done && !wrong) {
			pass(1 + below(pause));
			if (below(4))
				some_work();
		}
		if (wrong)
			return;
		if (one_in(8)) {				/* nobody wants to see it */
			vdp4_to(md.clock);
			md.vdp.frame_done = plain_md.vdp.frame_done = 0;
			lost = 1;
			continue;
		}
		compare(1);
		pictures++;
		md.vdp.frame_done = plain_md.vdp.frame_done = 0;
		if (one_in(6))
			memcpy(&away, &md, sizeof(md)), kept = 1;
		if (one_in(6) && !wrong) {			/* a state that somebody has kept, or a changed one */
			if (kept && one_in(2))
				memcpy(&md, &away, sizeof(md));
			if (one_in(2))
				some_memory();
			memcpy(&plain_md, &md, sizeof(md));
			vdp4_loaded(), plain_vdp4_loaded(), loads++;
			is_quiet = 0;
		}
		md_blind = plain_md_blind = one_in(6), unseen += md_blind;
		hidden = md_blind;
	}
}
int main(int n, char **v)
{
	const unsigned rounds = n > 1 ? (unsigned)atoi(v[1]) : 200, first = n > 2 ? (unsigned)atoi(v[2]) : 1;
	unsigned bad = 0;

	for (unsigned i = 0; i < 16; i++)
		md_rgb[0][i] = (uint16_t)i, md_rgb[1][i] = (uint16_t)(i << 4), md_rgb[2][i] = (uint16_t)(i << 8);
	for (unsigned i = 0; i < rounds && bad < 5; i++) {
		seed = (first + i) * 0x9e3779b1u | 1;
		for (unsigned k = 0; k < 5; k++)
			rnd();
		wrong = NULL;
		ten_pictures();
		if (wrong) {
			printf("round %u, picture %u: %s, line %u\n", first + i, pictures, wrong, plain_md.vdp.line);
			bad++;
		}
	}
	printf("%u pictures, %u of them unseen, %u states loaded, %u looked at on the way, the status read %u times, "
	       "%u of them when it is quiet: %u rounds wrong\n", pictures, unseen, loads, looks, reads, quiet_reads, bad);
	return bad != 0;
}
