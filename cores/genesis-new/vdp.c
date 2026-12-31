/* SPDX-License-Identifier: MIT
 *
 * vdp.c: the picture chip of the Genesis without its drawing, which is in picture.c: ports, memories, DMA, counters,
 * interrupts, and what happens when.
 *
 * One line, in master clocks from md.vdp.line_at.  A line begins here where the V counter steps.  That is before the
 * beam has reached the right edge: the line on the screen then is y - 1, and line y follows after the sync.
 *
 *     ... picture of line y - 1 |border|               sync           |border| picture of line y ...
 *     ----+---------------------+------+-------+==============+-------+------+---------- ... ---+
 *     H40 0                     128    224     312          626   788 868    988                3420
 *     H32 0                     140    280     370          630   770 860    1000               3420
 *         |                            |                   |      |   |      |                  |
 *         V counter steps              HB set              |      |   HB     left edge:         the next line
 *         line interrupt                                   |      |   clear  picture_line(y)
 *         VB set or cleared                                |      frame interrupt, in the first line without
 *                                                          |      a picture
 *                                                          horizontal scroll read (H40 606, H32 530)
 *
 * It is all counted in dots: a line of H32 has 342 of 10 clocks, one of H40 420 of 8, but 30 dots in its sync have 10
 * (6.13).  The chip does one access to its memory in 2 dots.  Which of them the 68000 and DMA get is a table for each
 * kind of line, made at power on from the row of accesses that Kabuto measured (13.6).  With it the n-th access from
 * now is found without counting dots: place().
 *
 * Written from: facts/vdp.md (the numbers in the comments are its facts), which rests on Sega's manuals and on what
 * Kabuto, Nemesis, Eke, Mask of Destiny and others measured on consoles.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - Memory has a word as soon as the 68000 has written it, and not when its place comes some dots later.  A line that
 *   is drawn meanwhile can see up to four words too early; nothing else can tell, because reads wait for the queue,
 *   and the flags EMPT and FULL go by the right time.  Words of a DMA come at their places.
 * - A line is drawn as a whole when its left edge comes.  What is written later shows from the next line on.  Only the
 *   horizontal scroll is taken earlier, at its own time (8.15).
 * - The time at which the oldest waiting word is written is fixed when it becomes the oldest: if DISP or the width is
 *   switched just then, only the words behind it notice.
 * - How long an interrupt needs from its switch to the 68000 is in no document, only that it is some dots.  Here one
 *   more instruction runs (7.15).
 * - Fill and copy have their result at once.  Only the flag DMA lasts as long as on the console (14.17).  If the 68000
 *   writes to the memory meanwhile, it is as if the fill was over.
 * - A DMA from the memory of the 68000 waits until the queue is empty.  Then its words follow each other without a
 *   gap, from the first one on (14.16).
 * - Interlace: both fields have the same number of lines.  A television needs half a line more; no document says which
 *   field gets it.
 * - V28 or V30 is taken over in the last line before the picture, so that each picture has one end and one frame
 *   interrupt (12.7).  The trick that opens the border by switching in the middle does not work.
 * - V30 on a 60 Hz machine rolls and has 512 lines on the console (6.14).  Here it is a picture of 240 lines of 262.
 * - The console hangs when the data port is read after a write command, or the PSG is read (13.10, 1.8).  Here the read
 *   gives what was read last, or the open bus, and changes nothing.  Written with a read command or an unknown one: the
 *   word takes its place in the queue and goes nowhere, and the address goes on.
 * - VSRAM has 64 words, as in the last consoles (3.12).  40 are shown.
 * - A read of VRAM with an odd address gives the word around it (3.4, against 3.15).
 * - Left out: the light gun (the input HL, level 2), the test registers at C00018 and C0001C, and 128 KB of VRAM
 *   (register 1 bit 7, and bit 16 of the addresses).
 */
#include <string.h>
#include "md.h"

uint16_t md_picture[LINES_MOST][320];
uint16_t md_width, md_lines;
uint8_t md_blind;

static vdp_t *const v = &md.vdp;

/* CD3-0 (2.4) */
enum { VRAM_READ = 0, VRAM_WRITE = 1, CRAM_WRITE = 3, VSRAM_READ = 4, VSRAM_WRITE = 5, CRAM_READ = 8 };
enum { LINE, SCROLL, LEFT_EDGE, FRAME };		/* v->event */
enum { HB_SET = 28, SYNC = 312 };
enum { DMA_START = 6 * MCLK_68K };			/* until a DMA fetches its first word (14.16) */
enum { SWITCH_LATE = 5 * MCLK_68K };			/* more than the bus cycle that follows a write (7.15) */

/* ---------------------------------------------------------------- the line in dots */

static const struct {
	uint16_t dots;			/* in a line */
	uint16_t first;			/* the H counter, all 9 bits, at dot 0 */
	uint16_t jump, behind;		/* from this dot on it is behind + dot (6.11) */
	uint16_t frame, hb_clear, edge;	/* frame interrupt; HB goes; left edge of the picture (6.12) */
} shape[2] = {
	{ 342, 0x10a, 30, 0x1d2 - 30, 77, 86, 100 },
	{ 420, 0x14a, 35, 0x1c9 - 35, 91, 101, 116 },
};

/* what the chip does with its accesses (13.6), 171 or 210 in a line.  ~ is free for the 68000, r is for the memory
 * itself.  The first one is 47 dots before the left edge (13.7) */
#define FOUR "A~aaBSbb" "A~aaBSbb" "A~aaBSbb" "AraaBSbb"
static const char *const accesses[2] = {
	"Hssss" "AsaaBsbb" FOUR FOUR FOUR FOUR "~~" "sssssssssssss" "~" "sssssssssssss" "~",
	"Hssss" "AsaaBsbb" FOUR FOUR FOUR FOUR FOUR "~~" "sssssssssssssssssssssss" "~" "sssssssssss",
};
enum { FIRST_ACCESS = 47 };

/* places in a line of the picture; in one without; to fetch a word for DMA (14.16) */
enum { SHOWN, BLANK, FETCH };
static struct {
	uint16_t at[210];		/* when each of them is */
	uint8_t until[421];		/* how many there are up to each dot */
	uint8_t count;
} places[2][3];
static uint16_t clock_of[2][421];	/* when a dot begins; the last one is the next line */

static unsigned wide(void) { return v->reg[12] & 1; }

/* the dot at a clock of the line */
static unsigned dot_of(unsigned w, unsigned at)
{
	if (!w)
		return at / 10;
	if (at < SYNC)
		return at / 8;
	at -= SYNC;
	if (at >= 4 * 83)
		return 73 + (at - 4 * 83) / 8;
	/* four times: 15 halves of a dot with 5 clocks each, then 2 with 4 (6.13) */
	return 39 + (17 * (at / 83) + (at % 83 < 75 ? at % 83 / 5 : 15 + (at % 83 - 75) / 4)) / 2;
}

static void tables(void)
{
	for (unsigned w = 0; w < 2; w++) {
		unsigned dots = shape[w].dots;

		for (unsigned at = MCLK_LINE + 1; at--; )
			clock_of[w][dot_of(w, at)] = (uint16_t)at;
		for (unsigned kind = SHOWN; kind <= FETCH; kind++) {
			unsigned count = 0;

			for (unsigned dot = 0; dot <= dots; dot++) {
				/* the access that begins at this dot, if one does, and the one before it */
				unsigned from = (dot + dots - (shape[w].edge - FIRST_ACCESS)) % dots, i = from / 2;
				char now = accesses[w][i], before = accesses[w][i ? i - 1 : dots / 2 - 1];

				if (from % 2 == 0 && dot < dots &&
				    (kind == SHOWN ? now == '~' : now != 'r' && (kind == BLANK || before != 'r')))
					places[w][kind].at[count++] = clock_of[w][dot];
				places[w][kind].until[dot] = (uint8_t)count;
			}
			places[w][kind].count = (uint8_t)count;
		}
	}
}

/* ---------------------------------------------------------------- lines (6.14) */

static unsigned lines_in_all(void) { return cart.pal ? 313 : 262; }
static unsigned line_after(unsigned y) { return y + 1 == lines_in_all() ? 0 : y + 1; }

/* no picture in line y: this is the bit VB, and the memories are free (5.6, 13.6).  The last line is already like one
 * of the picture */
static int blank(unsigned y)
{
	return !(v->reg[1] & 0x40) || (y >= v->lines && line_after(y));
}

/* the clock of the n-th place (1 is the first) after a clock, which is not before the present line */
static uint32_t place(uint32_t clock, unsigned n, int fetch)
{
	uint32_t line = v->line_at;
	unsigned y = v->line, w = wide();

	for (; clock - line >= MCLK_LINE; line += MCLK_LINE)
		y = line_after(y);
	n += places[w][fetch ? FETCH : blank(y) ? BLANK : SHOWN].until[dot_of(w, clock - line)];
	for (;; line += MCLK_LINE, y = line_after(y)) {
		unsigned kind = fetch ? FETCH : blank(y) ? BLANK : SHOWN;

		if (n <= places[w][kind].count)
			return line + places[w][kind].at[n - 1];
		n -= places[w][kind].count;
	}
}

/* ---------------------------------------------------------------- the queue of 4 words before the memories (13.8) */

static uint8_t places_of_word(void) { return (v->code & 15) == VRAM_WRITE ? 2 : 1; }

/* takes out what is written at that clock */
static void queue_to(uint32_t clock)
{
	while (v->fifo_n && md_past(clock, v->fifo_next))
		if (--v->fifo_n)
			v->fifo_next = place(v->fifo_next, v->fifo[(v->fifo_at - v->fifo_n) & 3].places, 0);
}
static void queue_in(uint16_t w)			/* before store() */
{
	unsigned at = v->addr >> 1;

	v->fifo[v->fifo_at] = (fifo_t){ w, (uint16_t)at, md.vram[at], places_of_word(), 0 };
	v->fifo_at = (v->fifo_at + 1) & 3;
}
/* a word needs 2 accesses until it can be written (13.8) */
static uint32_t way_in(uint32_t clock) { return clock + 4 * (wide() ? 8 : 10); }

/* when all of them are written */
static uint32_t queue_end(void)
{
	uint32_t t = v->fifo_n ? v->fifo_next : md.clock;

	for (unsigned i = v->fifo_n; i > 1; i--)
		t = place(t, v->fifo[(v->fifo_at - i + 1) & 3].places, 0);
	return t;
}

/* the 68000 stands still until then, and goes on with its next clock */
static void wait_until(uint32_t clock)
{
	if (md_past(md.clock, clock))
		return;
	md.clock += (clock - md.clock + MCLK_68K - 1) / MCLK_68K * MCLK_68K;
	vdp_to(md.clock);
}

/* ---------------------------------------------------------------- the memories */

/* writes the bits of mask into the word at an address of VRAM, and into the chip's own copy of the sprite table if the
 * table lies there now (10.14) */
static void vram_write(unsigned a, uint16_t w, uint16_t mask)
{
	unsigned in = a - ((v->reg[5] & (wide() ? 0x7eu : 0x7fu)) << 9);
	uint16_t *to = &md.vram[a >> 1];

	PICTURE(painter_vram(a >> 1, 1));
	*to = (uint16_t)((*to & ~mask) | (w & mask));
	if (in < (wide() ? 80 * 8 : 64 * 8) && !(in & 4)) {
		to = &v->sat[in >> 3][in >> 1 & 1];
		*to = (uint16_t)((*to & ~mask) | (w & mask));
	}
}
static void vram_byte(unsigned a, uint8_t b) { vram_write(a, (uint16_t)(b << 8 | b), a & 1 ? 0x00ff : 0xff00); }

/* a word goes where the command says (3.2, 3.5, 3.7, 3.13), and the address goes on (2.13) */
static void store(uint16_t w)
{
	unsigned a = v->addr;

	switch (v->code & 15) {
	case VRAM_WRITE: vram_write(a, a & 1 ? (uint16_t)(w << 8 | w >> 8) : w, 0xffff); break;
	case CRAM_WRITE:
		PICTURE(painter_colour(a >> 1 & 63, w & 0x0eee));
		v->cram[a >> 1 & 63] = w & 0x0eee;
		break;
	case VSRAM_WRITE:
		PICTURE(painter_vscroll(a >> 1 & 63, w & 0x07ff));
		v->vsram[a >> 1 & 63] = w & 0x07ff;
		break;
	}
	v->addr = (uint16_t)(a + v->reg[15]);
}

/* fetches the word that the 68000 will read next (13.9).  Bits that CRAM and VSRAM do not have are those of the word
 * that was written to the data port four words ago (3.14): it still lies in the queue */
static void read_ahead(void)
{
	unsigned a = v->addr, places_of_read = 1;
	uint16_t old = v->fifo[v->fifo_at].data;

	switch (v->code & 15) {
	case VRAM_READ: v->ahead = md.vram[a >> 1]; places_of_read = 2; break;
	case CRAM_READ: v->ahead = v->cram[a >> 1 & 63] | (old & 0xf111); break;
	case VSRAM_READ: v->ahead = v->vsram[a >> 1 & 63] | (old & 0xf800); break;
	default: return;
	}
	v->addr = (uint16_t)(a + v->reg[15]);
	v->ahead_at = place(queue_end(), places_of_read, 0);
}
static uint16_t data_read(void)
{
	uint16_t w = v->ahead;

	v->half = 0;
	if (v->code & 3)			/* a write command, or an unknown one */
		return w;
	wait_until(v->ahead_at);
	read_ahead();
	return w;
}

/* ---------------------------------------------------------------- DMA */

static unsigned dma_length(void)
{
	unsigned n = v->reg[20] << 8 | v->reg[19];

	return n ? n : 0x10000;			/* 14.15 */
}
/* the registers count along: n steps are done (14.15) */
static void dma_done(unsigned n)
{
	unsigned from = (v->reg[22] << 8 | v->reg[21]) + n;

	v->reg[19] = v->reg[20] = 0;
	v->reg[21] = (uint8_t)from;
	v->reg[22] = (uint8_t)(from >> 8);
}

static void dma_words(unsigned from, unsigned to)	/* the words with these numbers, from included, to not */
{
	uint32_t bank = (v->reg[23] & 0x7fu) << 17, first = v->reg[22] << 8 | v->reg[21];

	for (; from < to; from++) {
		uint16_t w = md_word(bank | ((first + from) << 1 & 0x1ffff));	/* stays in its 128 KB (14.15) */

		queue_in(w);
		store(w);
	}
}
/* The 68000 waits until the last word is in the queue.  That is when it was fetched, or when the 4th before it was
 * written: that one makes room (14.16) */
static void dma_from_68000(void)
{
	unsigned n = dma_length(), last = n < 4 ? n : 4, each = places_of_word(), done = 0, count = 0;
	uint32_t asked = md.clock, start, at, end, next;		/* next: when the first of the last words is written; they still wait */

	wait_until(queue_end());
	start = md.clock + DMA_START;
	at = way_in(place(start, 1, 1));
	next = place(at, each * (n - last + 1), 0);
	end = place(start, n, 1);
	if (n > 4) {
		uint32_t room = place(at, each * (n - 4), 0);

		if (md_past(room, end))
			end = room;
	}
	bus_taken(asked, end);
	while (!md_past(v->next, end)) {	/* up to each event on the way: a line sees what is there by then */
		uint32_t stop = v->next;

		if (md_past(stop, at)) {
			const uint8_t *until = places[wide()][blank(v->line) ? BLANK : SHOWN].until;
			unsigned now;

			if (!md_past(at, v->line_at))	/* the Z80 has started another one behind the last event */
				at = v->line_at;
			count += until[dot_of(wide(), stop - v->line_at)] - until[dot_of(wide(), at - v->line_at)];
			at = stop;
			now = count / each < n ? count / each : n;
			dma_words(done, now);
			done = now;
		}
		md.clock = stop;
		vdp_to(stop);
	}
	dma_words(done, n);
	dma_done(n);
	v->fifo_n = (uint8_t)last;
	v->fifo_next = next;
	start += (end - start + DMA_START + MCLK_68K - 1) / MCLK_68K * MCLK_68K - DMA_START;
	if (md_past(start, md.clock))		/* no, if that of the Z80 took longer */
		md.clock = start;
	vdp_to(md.clock);
}

/* the word that started it is written already, and the address has gone on (14.18, 14.19) */
static void dma_fill(uint16_t w)
{
	unsigned n = dma_length();

	v->fill = 0;
	for (unsigned i = 0; i < n; i++)
		if ((v->code & 15) == VRAM_WRITE) {
			vram_byte(v->addr ^ 1u, (uint8_t)(w >> 8));
			v->addr = (uint16_t)(v->addr + v->reg[15]);
		} else
			store(v->fifo[v->fifo_at].data);
	v->busy = place(queue_end(), n, 0);
	dma_done(n);
}
/* from VRAM to VRAM, a byte in two accesses (14.13, 14.20) */
static void dma_copy(void)
{
	unsigned n = dma_length(), from = v->reg[22] << 8 | v->reg[21];

	for (unsigned i = 0; i < n; i++) {
		unsigned a = (from + i) & 0xffff;

		vram_byte(v->addr ^ 1u, (uint8_t)(a & 1 ? md.vram[a >> 1] >> 8 : md.vram[a >> 1]));
		v->addr = (uint16_t)(v->addr + v->reg[15]);
	}
	v->busy = place(queue_end(), 2 * n, 0);
	dma_done(n);
}

/* ---------------------------------------------------------------- the ports */

static void data_write(uint16_t w)
{
	v->half = 0;
	if (v->fifo_n == 4)
		wait_until(v->fifo_next);
	queue_in(w);
	if (!v->fifo_n++)
		v->fifo_next = place(way_in(md.clock), places_of_word(), 0);
	store(w);
	if (v->fill)
		dma_fill(w);
}

/* V and H counter (6.7, 6.11, 6.14, 6.15) */
static uint16_t counters(void)
{
	unsigned w = wide(), dot = dot_of(w, md.clock - v->line_at), y = v->line;
	unsigned h = dot < shape[w].jump ? shape[w].first + dot : (shape[w].behind + dot) & 0x1ff;

	if (y > (cart.pal ? 0x102 : 0xea) + (v->lines == 240 ? 8u : 0u))
		y += 512 - lines_in_all();
	switch (v->reg[12] & 6) {
	case 2: y = (y & 0xfe) | (y >> 8 & 1); break;
	case 6: y = (y << 1 & 0xfe) | (y >> 7 & 1); break;
	}
	return (uint16_t)(y << 8 | h >> 1);
}

static uint16_t status(void)			/* 5.1 and what follows it */
{
	unsigned dot = dot_of(wide(), md.clock - v->line_at);
	unsigned s = md.open_bus & 0xfc00;	/* the chip does not drive these (5.7) */

	PICTURE(painter_flags());
	s |= !v->fifo_n << 9;
	s |= (v->fifo_n == 4) << 8;
	s |= v->vint << 7;
	s |= v->over << 6;
	s |= v->hit << 5;
	s |= v->field << 4;
	s |= blank(v->line) << 3;
	s |= (dot >= HB_SET && dot < shape[wide()].hb_clear) << 2;
	s |= (v->fill || !md_past(md.clock, v->busy)) << 1;
	s |= !!cart.pal;
	v->over = v->hit = 0;
	v->half = 0;				/* 2.11 */
	return (uint16_t)s;
}

/* the interrupts that are switched on: 0x20 frame, 0x10 line */
static uint8_t switches(void) { return (v->reg[1] & 0x20) | (v->reg[0] & 0x10); }

static void set_register(unsigned r, uint8_t value)
{
	if (r > 23 || (r > 10 && !(v->reg[1] & 4)))	/* 4.2 */
		return;
	if (r == 0 && (value & 2) && !(v->reg[0] & 2))
		v->hv = counters();		/* 6.16 */
	if (r < 2) {
		v->switches = switches();
		v->switched_at = md.clock + SWITCH_LATE;
	}
	PICTURE(painter_register(r, value));
	v->reg[r] = value;
}

/* The port is the address register itself: both kinds of a first word change its lower half (2.9).  So after a register
 * was set the address has to be set again (2.10) */
static void control(uint16_t w)
{
	if (!v->half) {
		v->addr = (uint16_t)((v->addr & 0xc000) | (w & 0x3fff));
		v->code = (uint8_t)((v->code & 0x1c) | w >> 14);
		v->half = (w & 0xc000) != 0x8000;
		if (!v->half)
			set_register(w >> 8 & 31, (uint8_t)w);
		return;
	}
	v->half = 0;
	v->addr = (uint16_t)((v->addr & 0x3fff) | w << 14);
	v->code = (uint8_t)((v->code & 3) | (w >> 2 & 0x1c));
	if (v->reg[1] & 0x10) {				/* CD5 only changes with M1 (14.15) */
		v->fill = 0;
		if (w & 0x80) {
			switch (v->reg[23] >> 6) {
			case 2: v->fill = 1; break;	/* the next word for the data port starts it */
			case 3: dma_copy(); break;
			default: dma_from_68000();
			}
			return;
		}
	}
	read_ahead();
}

uint16_t vdp_read(unsigned port)
{
	vdp_to(md.clock);
	switch (port >> 2 & 7) {
	case 0: return data_read();
	case 1: return status();
	case 2: case 3: return v->reg[0] & 2 ? v->hv : counters();
	default: return md.open_bus;
	}
}
void vdp_write(unsigned port, uint16_t w)
{
	vdp_to(md.clock);
	switch (port >> 2 & 7) {
	case 0: data_write(w); break;
	case 1: control(w); break;
	}
}

/* ---------------------------------------------------------------- interrupts (section 7) */

/* As of the last vdp_to().  The 68000 looks at the level at the start of the last bus cycle of an instruction.  If the
 * one before that has switched an interrupt on, it comes too late for this look: one more instruction runs (7.15) */
unsigned vdp_level(void)
{
	unsigned on = switches();

	if (!md_past(md.clock, v->switched_at))
		on &= v->switches;
	return v->vint && (on & 0x20) ? 6 : v->hint && (on & 0x10) ? 4 : 0;
}
/* The chip takes away the one that it asks for at this moment, and that need not be the one that the 68000 has chosen:
 * if the frame interrupt came in between, it is lost, and the line interrupt is taken a second time (7.8, 7.11) */
void vdp_taken(unsigned level)
{
	(void)level;
	vdp_to(md.clock);
	switch (vdp_level()) {
	case 6: v->vint = 0; break;
	case 4: v->hint = 0; break;
	}
}

/* ---------------------------------------------------------------- what happens when */

static void plan(unsigned event, unsigned dot)
{
	v->event = (uint8_t)event;
	v->next = v->line_at + clock_of[wide()][dot];
}

/* The V counter steps to the next line.  The counter of the line interrupt goes down with each step to a line of the
 * picture or to the one below it, so with N in register 10 the lines from N on can look different (7.12) */
static void next_line(void)
{
	v->line_at = v->next;
	v->line = (uint16_t)line_after(v->line);
	if (!line_after(v->line))
		v->lines = v->reg[1] & 8 ? 240 : 224;	/* 12.7 */
	if (v->line > v->lines)
		v->lines_left = v->reg[10];
	else if (v->lines_left)
		v->lines_left--;
	else {
		v->lines_left = v->reg[10];
		v->hint = 1;
	}
	if (v->line < v->lines)
		plan(SCROLL, shape[wide()].edge - FIRST_ACCESS);
	else if (v->line == v->lines)
		plan(FRAME, shape[wide()].frame);
	else
		plan(LINE, shape[wide()].dots);
}

/* The first access for a line reads its horizontal scroll, long before the left edge (8.15, 13.7): what a routine of
 * the line interrupt writes there counts from the next line on.  Words in the queue are not there yet: in the last
 * places before this one nothing of such a routine can come */
static void read_scroll(void)
{
	static const uint8_t bits[4] = { 0, 7, 0xf8, 0xff };	/* those of the line that count (8.5, 8.11, 8.12) */
	unsigned at = (v->reg[13] & 0x3fu) << 9 | (v->line & bits[v->reg[11] & 3]) << 1;

	plan(LEFT_EDGE, shape[wide()].edge);
	if (!(v->reg[1] & 0x40))			/* the old one stays */
		return;
	memcpy(v->scroll, &md.vram[at], sizeof(v->scroll));
	for (unsigned i = 1; i <= v->fifo_n; i++) {	/* the last one first */
		const fifo_t *f = &v->fifo[(v->fifo_at - i) & 3];

		if (f->at >> 1 == at >> 1)
			v->scroll[f->at & 1] = f->old;
	}
}

static void left_edge(void)
{
	unsigned y = v->line, width = wide() ? 320 : 256;

	plan(LINE, shape[wide()].dots);
	if (!y) {
		md_width = (uint16_t)width;
		md_lines = v->lines;
	} else if (width > md_width) {			/* the lines above are narrow: black beside them */
		for (unsigned i = 0; i < y; i++)
			memset(&md_picture[i][md_width], 0, (width - md_width) * sizeof(**md_picture));
		md_width = (uint16_t)width;
	}
	picture_line(y);
	if (y + 1 == v->lines)
		v->frame_done = 1;
}

/* the frame interrupt.  The line to the Z80 stays up for a line (7.13) */
static void frame(uint32_t now)
{
	plan(LINE, shape[wide()].dots);
	v->vint = 1;
	v->field = v->reg[12] & 2 ? !v->field : 0;	/* 12.8 */
	z80_to(now);
	md.z80_int = 1;
	md.z80_int_end = now + MCLK_LINE;
	/* clocks that have passed must not get old (md.h) */
	if (md_past(now, v->busy))
		v->busy = now;
	if (md_past(now, v->ahead_at))
		v->ahead_at = now;
	if (md_past(now, v->switched_at))
		v->switched_at = now;
}

void vdp_to(uint32_t clock)
{
	while (md_past(clock, v->next)) {
		uint32_t now = v->next;

		queue_to(now);
		switch (v->event) {
		case LINE: next_line(); break;
		case SCROLL: read_scroll(); break;
		case LEFT_EDGE: left_edge(); break;
		default: frame(now);
		}
	}
	queue_to(clock);
}

/* For a fast version, after vdp_to(md.clock): the next clock at which the 68000 can notice something without asking: an
 * interrupt that is switched on begins to wait, or the picture ends.  Whoever writes to the chip has to ask again.  An
 * interrupt that waits already is not counted: vdp_level() tells of it. */
uint32_t vdp_stop(void)
{
	const unsigned w = wide(), all = lines_in_all(), y = v->line;
	const unsigned after = y + 1 == all ? v->lines : v->reg[1] & 8 ? 240 : 224;	/* the height of the next picture */
	unsigned k = v->lines - 1 - y;			/* so many lines from here */
	uint32_t stop, next;

	if (y >= v->lines || (!k && v->event == LINE))	/* its last line is drawn */
		k = all - y + after - 1;
	stop = v->line_at + k * MCLK_LINE + clock_of[w][shape[w].edge];
	if (v->reg[1] & 0x20 && !v->vint && y <= v->lines && (y < v->lines || v->event == FRAME)) {
		next = v->line_at + (v->lines - y) * MCLK_LINE + clock_of[w][shape[w].frame];
		if (!md_past(next, stop))
			stop = next;
	}
	if (v->reg[0] & 0x10 && !v->hint) {
		/* the counter goes down with each step, up to the line below the picture; it begins anew in all lines below */
		k = v->lines_left + 1u;
		if (y + 1 < all && y + k > v->lines)
			k = all - y + v->reg[10];	/* too late if that is not in a picture: that one ends before */
		next = v->line_at + k * MCLK_LINE;
		if (!md_past(next, stop))
			stop = next;
	}
	return stop;
}

/* For a fast version, behind vdp_read() of the status at md.clock: until when does it give the same, at least in these
 * bits?  This knows only HB, VB and the frame interrupt, and does not look further than to the end of the line */
uint32_t vdp_same(unsigned bits)
{
	const uint32_t at = md.clock - v->line_at;
	const uint32_t set = clock_of[wide()][HB_SET], clear = clock_of[wide()][shape[wide()].hb_clear];
	uint32_t same = MCLK_LINE;

	if (bits & ~0x8cu)
		return md.clock;
	if (bits & 4)
		same = at < set ? set : at < clear ? clear : MCLK_LINE;
	if (bits & 0x80 && v->event == FRAME && !md_past(v->next, v->line_at + same))
		same = v->next - v->line_at;
	return v->line_at + same;
}

/* ---------------------------------------------------------------- power, states */

/* registers are 0 (16.1).  The memories hold anything on the console (16.3) */
void vdp_power(void)
{
	PICTURE(painter_loaded());
	tables();
	memset(v, 0, sizeof(*v));
	memset(md.vram, 0, sizeof(md.vram));
	v->line_at = v->busy = v->ahead_at = v->switched_at = md.clock;
	v->lines = 224;
	plan(LEFT_EDGE, shape[0].edge);			/* of line 0 */
}

/* a state may come from a damaged file: nothing in it may lead out of a table */
void vdp_loaded(void)
{
	PICTURE(painter_loaded());
	tables();
	if (v->lines != 240)
		v->lines = 224;
	if (v->line >= lines_in_all() || v->next - v->line_at > MCLK_LINE || md.clock - v->line_at > 1u << 24) {
		v->line = 0;
		v->line_at = md.clock;
		plan(LEFT_EDGE, shape[wide()].edge);
	}
	if ((v->event == SCROLL || v->event == LEFT_EDGE) && v->line >= v->lines)
		v->event = LINE;
	v->fifo_at &= 3;
	/* the 68000 waits for these two, and never for as long as 20 lines */
	if (v->fifo_n > 4 || !md_past(md.clock + 20 * MCLK_LINE, v->fifo_next))
		v->fifo_n = 0;
	if (!md_past(md.clock + 20 * MCLK_LINE, v->ahead_at))
		v->ahead_at = md.clock;
}
