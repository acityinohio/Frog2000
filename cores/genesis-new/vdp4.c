/* SPDX-License-Identifier: MIT
 *
 * vdp4.c: the picture chip of the Master System and the Game Gear as the processor sees it: its four ports, the lines
 * one after the other, the counters and the two interrupts.  What a line looks like is in picture4.c.
 *
 * Written from: facts/sms.md, parts 4 to 6 and 15.  They come from Sega's manuals of the Mark III and the Game Gear and
 * Charles MacDonald's documentation of the chip.
 * No source of an emulator was read for it.
 *
 * A line begins when the dot counter becomes F4: there the line counter steps, a request for the line interrupt comes,
 * the flags of the sprites of the line before get into the status, and both scroll values are taken over.  240 clocks
 * later, at dot 0, the line is drawn.  So there are two events for a line that is shown and one for the others.
 *
 * What the descriptions leave open, and how it is done here:
 * - The end of the picture is noted when the line counter becomes C1 (E1, F1), one line after the last request of the
 *   line counter (fact 6.12): MacDonald's table has it, and Sega's "C0, F4" can be read like that.  His text and TMS
 *   have one line less.
 * - Dot 0 is at 00 of the dot counter (MacDonald; Sega's drawing makes it 08, fact 6.7).
 * - The height of the picture is taken over at its top, like the scroll value.  What the console does if it changes in
 *   the middle is not known.
 * - 240 lines with 60 pictures a second: the console gives no steady picture.  Here they are just shown; the line
 *   counter goes through to 105 = the last of 262.
 * - No access comes too early, all of them work (Open 13).  A status that is read in the clock in which a flag comes
 *   has it.
 * - The bits 4-0 of the status are ones: nobody drives them (fact 6.4), and later chips read 1 where nothing answers.
 */
#include <string.h>
#include "md.h"

enum { AT_START, AT_LEFT_EDGE };		/* md.vdp.event */
enum { DOT = 10, STEP = 2 * DOT };		/* clocks of a dot and of a step of the dot counter */
enum { LEFT_EDGE = (0x100 - 0xf4) * STEP };	/* from F4 to 00 */
enum { READ_VRAM, WRITE_VRAM, REGISTER, WRITE_CRAM };	/* bits 7-6 of the second byte of a command */

static unsigned all_lines(void) { return cart.pal ? 313 : 262; }

/* 224 and 240 lines need mode 4 with both lower bits (fact 5.7) */
static uint8_t height(void)
{
	const uint8_t *reg = md.vdp.reg;

	if ((reg[0] & 6) != 6)
		return 192;
	return (reg[1] & 0x18) == 0x10 ? 224 : (reg[1] & 0x18) == 0x08 ? 240 : 192;
}

static void start_line(void)
{
	vdp_t *v = &md.vdp;

	v->line_at += MCLK_LINE;
	v->line = v->line + 1u >= all_lines() ? 0 : (uint16_t)(v->line + 1);
	/* the sprites of the line that is over (fact 6.20); too many of them only while no end of a picture waits */
	v->hit |= v->flags & 0x20;
	if (!v->vint && !v->over)
		v->over = v->flags & 0x5f;	/* old modes: and the number of the fifth */
	v->flags = 0;
	if (v->line == 0) {
		v->lines = height();
		v->scroll_y = v->reg[9];	/* fact 7.5 */
	}
	v->scroll_x = v->reg[8];		/* fact 7.7 */
	/* the line interrupt (fact 6.14): it is noted whether it is allowed or not */
	if (v->line > v->lines) {
		v->lines_left = v->reg[10];
	} else if (v->lines_left == 0) {
		v->lines_left = v->reg[10];
		v->hint = 1;
	} else {
		v->lines_left--;
	}
	if (v->line == v->lines + 1) {		/* fact 6.12 */
		PICTURE(painter4_flags());	/* they still came without it */
		v->vint = 1;
	}
}

static void left_edge(void)
{
	vdp_t *v = &md.vdp;

	picture4_line(v->line);
	if (v->line == v->lines - 1) {
		v->frame_done = 1;
		md_width = cart.machine == GAME_GEAR ? 160 : 256;
		md_lines = cart.machine == GAME_GEAR ? 144 : v->lines;
	}
}

#ifdef FAST_PICTURE
/* The next line begins n lines or more before the clock: as many as there are of the same kind in one go, without line
 * 0, the last one that is shown and the two below it.  What is in v->flags waits for the line behind them.  How
 * many? */
static unsigned many_lines(unsigned n)
{
	vdp_t *v = &md.vdp;
	const unsigned line = v->line + 1u, above = line < v->lines, last = above ? v->lines - 1u : all_lines();
	const unsigned every = v->reg[10] + 1u;

	if (line == v->lines || line == v->lines + 1u || line >= last)
		return 0;
	if (n > last - line)
		n = last - line;
	v->scroll_x = v->reg[8];
	if (!above) {
		v->lines_left = v->reg[10];
	} else {
		painter4_lines(line, n);
		if (n <= v->lines_left) {
			v->lines_left = (uint8_t)(v->lines_left - n);
		} else {
			v->lines_left = (uint8_t)(every - 1 - (n - v->lines_left - 1) % every);
			v->hint = 1;
		}
	}
	v->line = (uint16_t)(v->line + n);
	v->line_at += n * MCLK_LINE;
	v->next = v->line_at + MCLK_LINE;
	return n;
}
#endif

static __attribute__((noinline)) void lines_to(uint32_t clock)
{
	vdp_t *v = &md.vdp;

	while (md_past(clock, v->next)) {
#ifdef FAST_PICTURE
		if (v->event == AT_START && clock - v->next >= 2 * MCLK_LINE &&
		    many_lines((clock - v->next) / MCLK_LINE))
			continue;
#endif
		if (v->event == AT_START)
			start_line();
		else
			left_edge();
		v->event = v->event == AT_START && v->line < v->lines ? AT_LEFT_EDGE : AT_START;
		v->next = v->line_at + (v->event == AT_START ? MCLK_LINE : LEFT_EDGE);
	}
}

void vdp4_to(uint32_t clock)
{
	if (md_past(clock, md.vdp.next))	/* mostly not: this is asked for each access */
		lines_to(clock);
}

/* so many lines from now a request of the line counter comes; more than any picture has: none before the top of the
 * next one, where the height can become another */
static unsigned lines_to_hint(void)
{
	const unsigned n = 1u + md.vdp.lines_left;

	return md.vdp.line + n <= md.vdp.lines ? n : 1000;
}
uint32_t vdp4_stop(void)
{
	const vdp_t *v = &md.vdp;
	const unsigned last = v->lines - 1u;
	unsigned n = all_lines() - v->line;		/* the top of the next picture: then we look again */
	uint32_t stop, edge;

	if (v->reg[1] & 0x20 && v->line <= v->lines)
		n = v->lines + 1u - v->line;
	if (v->reg[0] & 0x10 && lines_to_hint() < n)
		n = lines_to_hint();
	stop = v->line_at + n * MCLK_LINE;
	if (v->line > last || (v->line == last && v->event == AT_START))
		return stop;
	edge = v->line_at + (last - v->line) * MCLK_LINE + LEFT_EDGE;
	return md_past(stop, edge) ? edge : stop;
}
uint32_t vdp4_draws(void)
{
	const vdp_t *v = &md.vdp;

	if (v->event == AT_LEFT_EDGE)
		return v->next;
	return v->line_at + (v->line + 1u < v->lines ? 1 : all_lines() - v->line) * MCLK_LINE + LEFT_EDGE;
}
uint32_t vdp4_quiet(void)
{
	const vdp_t *v = &md.vdp;
	const unsigned next = v->line + (v->event == AT_START);		/* the first line that is not drawn yet */
	unsigned n = all_lines() - v->line, y = next;

	if (v->line <= v->lines)
		n = v->lines + 1u - v->line;
	if (lines_to_hint() < n)
		n = lines_to_hint();
	if (v->flags)
		return v->line_at + MCLK_LINE;
	if (next < v->lines) {
		PICTURE(y = painter4_next(next));
		if (y < v->lines && y + 1 - v->line < n)
			n = y + 1 - v->line;
	}
	return v->line_at + n * MCLK_LINE;
}

int vdp4_interrupt(void)
{
	return (md.vdp.vint && md.vdp.reg[1] & 0x20) || (md.vdp.hint && md.vdp.reg[0] & 0x10);
}

/* The lower 8 bits of the line counter.  It jumps once, somewhere below the picture, so that the line above the picture
 * is always FF (fact 6.21) */
static uint8_t line_counter(void)
{
	unsigned line = md.vdp.line, last;	/* the last one before the jump */

	if (cart.pal)
		last = md.vdp.lines == 192 ? 0xf2 : md.vdp.lines == 224 ? 0x102 : 0x10a;
	else
		last = md.vdp.lines == 192 ? 0xda : md.vdp.lines == 224 ? 0xea : 0x105;
	return (uint8_t)(line > last ? line + 0x200 - all_lines() : line);
}

/* E9 to FF, then 00 to 93; a line begins at F4 (facts 6.6, 6.8) */
static uint8_t dot_counter(void)
{
	unsigned steps = (md.clock - md.vdp.line_at) / STEP + 0xf4 - 0xe9;	/* since E9, or since the E9 before */

	return (uint8_t)(0xe9 + steps % (MCLK_LINE / STEP));
}

void vdp4_latch(void)
{
	md.vdp.hv = dot_counter();		/* it does not matter if lines have gone by since line_at */
}

static uint8_t *vram(void) { return (uint8_t *)md.vram + (md.vdp.addr & 0x3fff); }

static void step(void) { md.vdp.addr = (md.vdp.addr + 1) & 0x3fff; }

static uint8_t status(void)
{
	vdp_t *v = &md.vdp;
	uint8_t s;

	PICTURE(painter4_flags());
	s = (uint8_t)((v->vint ? 0x80 : 0) | v->hit | (v->over ? v->over : 0x1f));

	if (v->reg[0] & 4)			/* only the old modes have a number there */
		s |= 0x1f;
	v->vint = v->hint = v->over = v->hit = v->half = 0;	/* fact 6.18 */
	return s;
}

uint8_t vdp4_read(unsigned port)
{
	uint8_t was;

	vdp4_to(md.clock);
	switch (port) {
	case 0:			/* always one byte behind, and always from the video memory (facts 4.4, 4.13) */
		was = (uint8_t)md.vdp.ahead;
		md.vdp.ahead = *vram();
		step();
		md.vdp.half = 0;
		return was;
	case 1: return status();
	case 2: return line_counter();
	default: return (uint8_t)md.vdp.hv;	/* what the last pulse caught (fact 6.22) */
	}
}

static void command(uint8_t v)
{
	if (!md.vdp.half) {			/* counts at once (fact 4.12) */
		md.vdp.addr = (md.vdp.addr & 0x3f00) | v;
		md.vdp.half = 1;
		return;
	}
	md.vdp.half = 0;
	md.vdp.addr = (uint16_t)((md.vdp.addr & 0xff) | (v & 0x3f) << 8);
	md.vdp.code = v >> 6;
	if (md.vdp.code == READ_VRAM) {
		md.vdp.ahead = *vram();
		step();
	} else if (md.vdp.code == REGISTER && (v & 15) <= 10) {
		PICTURE(painter4_register(v & 15, (uint8_t)md.vdp.addr));
		md.vdp.reg[v & 15] = (uint8_t)md.vdp.addr;
	}
}

static void colour(unsigned i, uint16_t v)
{
	if (md.vdp.cram[i] == v)
		return;
	PICTURE(painter4_colour(i, v));
	md.vdp.cram[i] = v;
}
static void data(uint8_t v)
{
	unsigned at = md.vdp.addr;
	uint8_t *to = vram();

	md.vdp.half = 0;
	md.vdp.ahead = v;			/* fact 4.13 */
	step();
	if (md.vdp.code != WRITE_CRAM) {
		if (*to != v) {
			PICTURE(painter4_vram(at & 0x3fff));
			*to = v;
		}
	} else if (cart.machine != GAME_GEAR) {
		colour(at & 31, v & 0x3f);
	} else if (at & 1) {			/* fact 4.10 */
		colour(at >> 1 & 31, (uint16_t)((v & 15) << 8 | md.vdp.latch));
	} else {
		md.vdp.latch = v;
	}
}

void vdp4_write(unsigned port, uint8_t v)
{
	vdp4_to(md.clock);
	if (port)
		command(v);
	else
		data(v);
}

static void line_0(void)	/* it begins now */
{
	md.vdp.line = 0;
	md.vdp.line_at = md.clock;
	md.vdp.event = AT_LEFT_EDGE;
	md.vdp.next = md.clock + LEFT_EDGE;
}

/* The registers as the manuals have them.  Master System: what its start program writes (fact 2.16).  Game Gear: 0, and
 * those that are "left to chance" and register 10 as on the other one (fact 5.3).  The rest is 0 already (sms.c). */
void vdp4_power(void)
{
	static const uint8_t start[11] = { 0x36, 0xa0, 0xff, 0xff, 0xff, 0xff, 0xfb, 0, 0, 0, 0xff };

	memcpy(md.vdp.reg, start, sizeof(start));
	if (cart.machine == GAME_GEAR)
		md.vdp.reg[0] = md.vdp.reg[1] = 0;
	md.vdp.lines = 192;
	md.vdp.lines_left = md.vdp.reg[10];
	line_0();
	PICTURE(painter4_loaded());
}

/* nothing is kept outside of md but by the painter; but a state that somebody spoiled must not lead out of the picture,
 * nor to a next line that is minutes away or lies behind us: then a picture begins */
void vdp4_loaded(void)
{
	const vdp_t *v = &md.vdp;
	const unsigned start = v->event == AT_START, next = start ? MCLK_LINE : LEFT_EDGE;

	if (v->lines != 224 && v->lines != 240)
		md.vdp.lines = 192;
	if (v->event > AT_LEFT_EDGE || v->line >= (start ? all_lines() : v->lines) || v->next - v->line_at != next ||
	    md.clock - v->line_at >= next)
		line_0();
	PICTURE(painter4_loaded());
}
