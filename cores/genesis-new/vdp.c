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
 * How it is made fast.  Nobody calls for each clock or line: vdp_to() is called when something is due for the 68000
 * (vdp_stop()) or when it touches a port, and events() then does all the lines since the last time in one loop.  Words
 * of a DMA are copied in runs.  What is needed all the time is small and lies together; what is rare is marked RARE and
 * lies elsewhere.  A line of code that is not in the cache costs as much as 100 instructions, so short comes before
 * clever.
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

#define RARE __attribute__((noinline, cold))
#define APART __attribute__((noinline))
#define SELDOM(x) __builtin_expect(!!(x), 0)

/* CD3-0 (2.4) */
enum { VRAM_READ = 0, VRAM_WRITE = 1, CRAM_WRITE = 3, VSRAM_READ = 4, VSRAM_WRITE = 5, CRAM_READ = 8 };
enum { LINE, SCROLL, LEFT_EDGE, FRAME };		/* v->event */
enum { DMA_START = 6 * MCLK_68K };			/* until a DMA fetches its first word (14.16) */
enum { SWITCH_LATE = 5 * MCLK_68K };			/* more than the bus cycle that follows a write (7.15) */

/* ---------------------------------------------------------------- the line in dots */

/* The clock at which a dot of the line begins.  H40: from dot 39 on there are four times 15 halves of a dot with 5 clocks
 * each and 2 with 4 (6.13) */
#define SLOW(half) (312 + 5 * (half) - 2 * ((half) / 17) - ((half) % 17 == 16))
#define CLOCK32(dot) (10 * (dot))
#define CLOCK40(dot) ((dot) < 39 ? 8 * (dot) : (dot) < 73 ? SLOW(2 * ((dot) - 39)) : 8 * (dot) + 60)
enum { SYNC = CLOCK40(39), BEHIND = CLOCK40(73) };

/* what happens at which dot (6.11, 6.12).  Each is a function: its clock in a line of H32 (0) or H40 (1) */
#define WHEN(name, dot32, dot40) \
	static inline unsigned name(unsigned w) { return w ? CLOCK40(dot40) : CLOCK32(dot32); }
enum { DOTS32 = 342, DOTS40 = 420, EDGE32 = 100, EDGE40 = 116, HB_SET = 28 };
enum { FIRST_ACCESS = 47 };				/* before the left edge (13.7) */
WHEN(hb_set, HB_SET, HB_SET)
WHEN(scroll_read, EDGE32 - FIRST_ACCESS, EDGE40 - FIRST_ACCESS)
WHEN(frame_interrupt, 77, 91)
WHEN(hb_clear, 86, 101)
WHEN(left_edge, EDGE32, EDGE40)

/* what the chip does with its accesses (13.6), 171 or 210 in a line.  ~ is free for the 68000, r is for the memory
 * itself */
#define FOUR "A~aaBSbb" "A~aaBSbb" "A~aaBSbb" "AraaBSbb"
static const char *const accesses[2] = {
	"Hssss" "AsaaBsbb" FOUR FOUR FOUR FOUR "~~" "sssssssssssss" "~" "sssssssssssss" "~",
	"Hssss" "AsaaBsbb" FOUR FOUR FOUR FOUR FOUR "~~" "sssssssssssssssssssssss" "~" "sssssssssss",
};

/* places in a line of the picture; in one without; to fetch a word for DMA (14.16) */
enum { SHOWN, BLANK, FETCH };
typedef struct {
	uint16_t at[211];		/* when each of them is, and 0xffff behind the last one */
	uint16_t count;
	uint8_t before[216];		/* how many there are before every 16th clock; until the next one comes one more at most */
} places_t;
static places_t places[2][3] __attribute__((aligned(16)));

/* What follows from registers, line and cartridge, so that it need not be worked out each time.  It fits into one line of
 * the cache.  follow() makes it when a state was loaded */
static struct {
	uint32_t stop;			/* what vdp_stop() answers, while known is 1 */
	const places_t *places;		/* those of the width as it is now */
	uint16_t last;			/* the number of the last line (6.14) */
	uint16_t lines;			/* v->lines */
	uint16_t below;			/* so many lines from that one on are without a picture: all but the last */
	uint8_t known;
	uint8_t drawn;			/* a line was drawn since the picture was asked for its flags */
} now __attribute__((aligned(16)));

static unsigned wide(void) { return v->reg[12] & 1; }

/* the dot at a clock of the line */
static unsigned dot_of(unsigned w, unsigned at)
{
	if (!w)
		return at / 10;
	if (at < SYNC)
		return at / 8;
	if (at >= BEHIND)
		return (at - 60) / 8;
	at -= SYNC;
	return 39 + (17 * (at / 83) + (at % 83 < 75 ? at % 83 / 5 : 15 + (at % 83 - 75) / 4)) / 2;
}

static RARE void tables(void)
{
	for (unsigned w = 0; w < 2; w++)
		for (unsigned kind = SHOWN; kind <= FETCH; kind++) {
			unsigned dots = w ? DOTS40 : DOTS32, count = 0;
			places_t *p = &places[w][kind];

			for (unsigned dot = 0; dot < dots; dot++) {
				/* the access that begins at this dot, if one does, and the one before it */
				unsigned from = (dot + dots - (w ? EDGE40 : EDGE32) + FIRST_ACCESS) % dots, i = from / 2;
				char here = accesses[w][i], before = accesses[w][i ? i - 1 : dots / 2 - 1];

				if (from % 2 == 0 &&
				    (kind == SHOWN ? here == '~' : here != 'r' && (kind == BLANK || before != 'r')))
					p->at[count++] = (uint16_t)(w ? CLOCK40(dot) : CLOCK32(dot));
			}
			p->at[count] = 0xffff;
			p->count = (uint16_t)count;
			for (unsigned i = 0, n = 0; i < sizeof(p->before); i++) {
				while (p->at[n] < 16 * i)
					n++;
				p->before[i] = (uint8_t)n;
			}
		}
}
/* how many there are up to a clock of the line */
static inline unsigned places_until(const places_t *p, unsigned at)
{
	unsigned n = p->before[at >> 4];

	return n + (p->at[n] <= at);
}

/* ---------------------------------------------------------------- lines (6.14) */

static unsigned line_after(unsigned y) { return y == now.last ? 0 : y + 1; }

/* no picture in line y: this is the bit VB, and the memories are free (5.6, 13.6).  The last line is already like one
 * of the picture */
static inline unsigned blank(unsigned y) { return !(v->reg[1] & 0x40) || y - now.lines < now.below; }

static void height(unsigned lines)
{
	v->lines = (uint8_t)lines;
	now.lines = (uint16_t)lines;
	now.below = (uint16_t)(now.last - lines);
}
static void follow(void)
{
	now.last = cart.pal ? 312 : 261;
	now.places = places[wide()];
	now.known = now.drawn = 0;
	height(v->lines);
}

/* the clock of the n-th place (1 is the first) after a clock, which is not before the present line */
static APART uint32_t place(uint32_t clock, unsigned n, unsigned fetch)
{
	uint32_t line = v->line_at;
	unsigned y = v->line, at = clock - line;
	const places_t *p;

	for (; at >= MCLK_LINE; at -= MCLK_LINE, line += MCLK_LINE)
		y = line_after(y);
	p = now.places + (fetch ? FETCH : blank(y));
	n += places_until(p, at);
	while (SELDOM(n > p->count)) {			/* all lines of this kind that it skips at once */
		unsigned k = (n - 1) / p->count;

		if (!fetch && v->reg[1] & 0x40) {
			unsigned most = p == now.places + BLANK ? now.last - y : y == now.last ? 1u : now.lines - y;

			if (k > most)
				k = most;
			y = y + k > now.last ? 0 : y + k;
		}
		line += k * MCLK_LINE;
		n -= k * p->count;
		if (!fetch)
			p = now.places + blank(y);
	}
	return line + p->at[n - 1];
}

/* ---------------------------------------------------------------- the queue of 4 words before the memories (13.8) */

/* takes out what is written at that clock: one word is */
static APART void queue_to(uint32_t clock)
{
	do {
		if (!--v->fifo_n)
			return;
		v->fifo_next = place(v->fifo_next, v->fifo[(v->fifo_at - v->fifo_n) & 3].places, 0);
	} while (md_past(clock, v->fifo_next));
}

/* a word needs 2 accesses until it can be written (13.8) */
static inline uint32_t way_in(uint32_t clock) { return clock + 4 * (wide() ? 8 : 10); }

/* The first word in the queue: place(way_in(md.clock), n, 0), and n is 1 or 2.  Most of them are written in a line of H40
 * without a picture.  Behind its sync access k begins at 16 k + 68, and those with k % 32 = 8 are for the memory itself */
static inline uint32_t soon(unsigned n)
{
	unsigned at = md.clock - v->line_at, k = (at + 32 - 68 + 16) >> 4;	/* the first one behind the way in */

	if (at - 676 < 3328 - 676 && wide() && blank(v->line))
		return v->line_at + 68 + 16 * (k + n - 1 + (((8 - k) & 31) < n));
	return place(way_in(md.clock), n, 0);
}

/* when all of them are written */
static uint32_t queue_end(void)
{
	uint32_t t = v->fifo_n ? v->fifo_next : md.clock;

	for (unsigned i = v->fifo_n; i > 1; i--)
		t = place(t, v->fifo[(v->fifo_at - i + 1) & 3].places, 0);
	return t;
}

/* the 68000 stands still until then, and goes on with its next clock */
static APART void wait_until(uint32_t clock)
{
	if (md_past(md.clock, clock))
		return;
	md.clock += (clock - md.clock + MCLK_68K - 1) / MCLK_68K * MCLK_68K;
	vdp_to(md.clock);
}

/* ---------------------------------------------------------------- the memories */

/* The chip has a copy of its own of the first two words of each sprite, and that gets what is written to the table where
 * it lies now (10.14).  Where that is, and how many bytes long */
static inline unsigned table_at(void) { return (v->reg[5] & (wide() ? 0x7eu : 0x7fu)) << 9; }
static inline unsigned table_size(void) { return wide() ? 80 * 8 : 64 * 8; }

/* n bytes from the a-th on of md.vram, as they lie in our memory, are now those at from: the copy gets its part */
static APART void sprites(unsigned a, const uint8_t *from, unsigned n)
{
	unsigned table = table_at(), size = table_size(), in, end = a + n - table;

	if (a + n <= table || a >= table + size)
		return;
	in = a > table ? a - table : 0;
	from += table + in - a;
	if (end > size)
		end = size;
	while (in < end)
		if (!(in & 7) && in + 8 <= end) {	/* whole sprites */
			const uint16_t *words = (const uint16_t *)(const void *)from;

			v->sat[in >> 3][0] = words[0];
			v->sat[in >> 3][1] = words[1];
			in += 8;
			from += 8;
		} else {
			if (!(in & 4))
				((uint8_t *)v->sat)[(in >> 3) * 4 + (in & 3)] = *from;
			in++;
			from++;
		}
}

/* a word, or with a mask a byte of it, goes to an address of VRAM */
static inline void vram_write(unsigned a, uint16_t w, uint16_t mask)
{
	unsigned in = a - table_at();
	uint16_t *to = &md.vram[a >> 1];

	w = (uint16_t)((*to & ~mask) | (w & mask));
	if (*to != w) {
		PICTURE(painter_vram(a >> 1, 1));
		*to = w;
	}
	if (SELDOM(in < table_size()) && !(in & 4)) {
		to = &v->sat[in >> 3][in >> 1 & 1];
		*to = (uint16_t)((*to & ~mask) | (w & mask));
	}
}
static void vram_byte(unsigned a, uint8_t b) { vram_write(a, (uint16_t)(b << 8 | b), a & 1 ? 0x00ff : 0xff00); }

/* a word goes where the command says (3.2, 3.5, 3.7, 3.13), and the address goes on (2.13) */
static APART void store(uint16_t w)
{
	unsigned a = v->addr, i = a >> 1 & 63;

	v->addr = (uint16_t)(a + v->reg[15]);
	switch (v->code & 15) {
	case VRAM_WRITE:
		vram_write(a, a & 1 ? (uint16_t)(w << 8 | w >> 8) : w, 0xffff);
		break;
	case CRAM_WRITE:
		w &= 0x0eee;
		if (v->cram[i] != w) {
			PICTURE(painter_colour(i, w));
			v->cram[i] = w;
		}
		break;
	case VSRAM_WRITE:
		w &= 0x07ff;
		if (v->vsram[i] != w) {
			PICTURE(painter_vscroll(i, w));
			v->vsram[i] = w;
		}
		break;
	}
}

/* before store(): the word stands in the queue */
static inline void queue_in(uint16_t w)
{
	unsigned at = v->addr >> 1, i = v->fifo_at;
	fifo_t *f = &v->fifo[i];

	f->data = w;
	f->at = (uint16_t)at;
	f->old = md.vram[at];
	f->places = (v->code & 15) == VRAM_WRITE ? 2 : 1;	/* accesses that it takes */
	f->pad = 0;
	v->fifo_at = (uint8_t)((i + 1) & 3);
}

/* fetches the word that the 68000 will read next (13.9).  Bits that CRAM and VSRAM do not have are those of the word
 * that was written to the data port four words ago (3.14): it still lies in the queue */
static RARE void read_ahead(void)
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
static RARE uint16_t data_read(void)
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

/* four of our words, at any even address */
typedef struct { uint32_t w[4]; } __attribute__((packed, aligned(2), may_alias)) loose_t;
typedef struct { uint32_t w[4]; } __attribute__((may_alias)) tight_t;

/* n words that lie behind each other */
static APART void copy(uint16_t *to, const uint16_t *from, unsigned n)
{
	if ((uintptr_t)to & 2 && n) {
		*to++ = *from++;
		n--;
	}
	if ((uintptr_t)from & 2)
		for (; n >= 8; n -= 8, to += 8, from += 8) {
			const loose_t *f = (const loose_t *)from;
			tight_t *t = (tight_t *)(void *)to;
			uint32_t a = f->w[0], b = f->w[1], c = f->w[2], d = f->w[3];

			t->w[0] = a;
			t->w[1] = b;
			t->w[2] = c;
			t->w[3] = d;
		}
	else
		for (; n >= 8; n -= 8, to += 8, from += 8) {
			const tight_t *f = (const tight_t *)(const void *)from;
			tight_t *t = (tight_t *)(void *)to;
			uint32_t a = f->w[0], b = f->w[1], c = f->w[2], d = f->w[3];

			t->w[0] = a;
			t->w[1] = b;
			t->w[2] = c;
			t->w[3] = d;
		}
	for (; n; n--)
		*to++ = *from++;
}

/* The words of a DMA with these numbers arrive, from included, to not.  What lies behind each other in the program or in
 * the work memory is taken as a run.  Only the last four have to pass through the queue: of the others nothing stays there */
static APART void dma_words(unsigned from, unsigned to)
{
	unsigned left = to - from, n;

	if (!left)
		return;
	for (from += v->reg[22] << 8 | v->reg[21]; left; left -= n, from += n) {
		uint32_t in = from << 1 & 0x1ffff, a = (v->reg[23] & 0x7fu) << 17 | in;	/* it stays in its 128 KB (14.15) */
		uint32_t most = 0x20000 - in;			/* bytes in one piece */
		const uint16_t *words;
		uint16_t one;

		if (a < cart.plain) {
			words = &cart.rom[a >> 1];
			if (most > cart.plain - a)
				most = cart.plain - a;
		} else if (a >= 0xe00000) {
			words = &md.ram[(a & 0xffff) >> 1];
			most = 0x10000 - (a & 0xffff);
		} else {
			one = md_word(a);
			words = &one;
			most = 2;
		}
		n = left <= 4 ? left : left - 4;
		if (n > most / 2)
			n = most / 2;
		if (left <= 4) {
			for (unsigned i = 0; i < n; i++) {
				queue_in(words[i]);
				store(words[i]);
			}
		} else if ((v->code & 15) == VRAM_WRITE && v->reg[15] == 2 && !(v->addr & 1)) {
			unsigned at = v->addr;

			if (n > (0x10000 - at) / 2)
				n = (0x10000 - at) / 2;
			PICTURE(painter_vram(at >> 1, n));
			copy(&md.vram[at >> 1], words, n);
			sprites(at, (const uint8_t *)words, 2 * n);
			v->addr = (uint16_t)(at + 2 * n);
			v->fifo_at = (v->fifo_at + n) & 3;
		} else {
			for (unsigned i = 0; i < n; i++)
				store(words[i]);
			v->fifo_at = (v->fifo_at + n) & 3;
		}
	}
	md.open_bus = 0xffff;				/* as md_word() leaves it */
}

/* The 68000 waits until the last word is in the queue.  That is when it was fetched, or when the 4th before it was
 * written: that one makes room (14.16) */
static APART void dma_from_68000(void)
{
	unsigned n = dma_length(), each = (v->code & 15) == VRAM_WRITE ? 2 : 1, done = 0, count = 0;
	uint32_t asked = md.clock, start, at, end, next;	/* next: when the first of the last four is written; they still wait */

	if (v->fifo_n)
		wait_until(queue_end());
	start = md.clock + DMA_START;
	next = at = way_in(place(start, 1, 1));
	end = place(start, n, 1);
	if (n > 4) {
		next = place(at, each * (n - 4), 0);
		if (md_past(next, end))
			end = next;
	}
	next = place(next, each, 0);
	bus_taken(asked, end);
	while (!md_past(v->next, end)) {	/* up to each event on the way: a line sees what is there by then */
		uint32_t stop = v->next;

		if (md_past(stop, at)) {
			const places_t *p = now.places + blank(v->line);

			if (!md_past(at, v->line_at))	/* the Z80 has started a DMA of its own meanwhile */
				at = v->line_at;
			count += places_until(p, stop - v->line_at) - places_until(p, at - v->line_at);
			at = stop;
			/* nobody looks when a line begins, unless the Z80 has put words into the queue meanwhile */
			if (v->event != LINE || v->fifo_n) {
				unsigned come = count / each < n ? count / each : n;

				dma_words(done, come);
				done = come;
			}
		}
		md.clock = stop;
		vdp_to(stop);
	}
	dma_words(done, n);
	dma_done(n);
	v->fifo_n = (uint8_t)(n < 4 ? n : 4);
	v->fifo_next = next;
	start += (end - start + DMA_START + MCLK_68K - 1) / MCLK_68K * MCLK_68K - DMA_START;
	if (md_past(start, md.clock))		/* no, if the Z80 has started another one meanwhile that took longer */
		md.clock = start;
	vdp_to(md.clock);
}

/* Fill and copy do bytes at addresses with bit 0 turned over: that is how bytes lie in our memory.  So with a step of 1
 * they are a run in it: the bytes from a on, up to the end of the memory at most */
static void about_to_change(unsigned a, unsigned n)
{
	PICTURE(painter_vram(a >> 1, ((a + n - 1) >> 1) - (a >> 1) + 1));
	(void)a, (void)n;
}
/* the word that started it is written already, and the address has gone on (14.18, 14.19) */
static RARE void dma_fill(uint16_t w)
{
	unsigned n = dma_length(), i = 0;
	uint8_t *bytes = (uint8_t *)md.vram;

	v->fill = 0;
	if ((v->code & 15) != VRAM_WRITE)
		for (; i < n; i++)
			store(v->fifo[v->fifo_at].data);
	while (i < n)
		if (v->reg[15] == 1) {
			unsigned a = v->addr, k = n - i < 0x10000 - a ? n - i : 0x10000 - a;

			about_to_change(a, k);
			memset(bytes + a, w >> 8, k);
			sprites(a, bytes + a, k);
			v->addr = (uint16_t)(a + k);
			i += k;
		} else {
			vram_byte(v->addr ^ 1u, (uint8_t)(w >> 8));
			v->addr = (uint16_t)(v->addr + v->reg[15]);
			i++;
		}
	v->busy = place(queue_end(), n, 0);
	dma_done(n);
}
/* from VRAM to VRAM, a byte in two accesses (14.13, 14.20) */
static RARE void dma_copy(void)
{
	unsigned n = dma_length(), from = v->reg[22] << 8 | v->reg[21], a = v->addr;
	uint8_t *bytes = (uint8_t *)md.vram;

	if (v->reg[15] == 1 && a + n <= 0x10000 && from + n <= 0x10000 && a - from >= n) {
		about_to_change(a, n);
		memmove(bytes + a, bytes + from, n);
		sprites(a, bytes + a, n);
		v->addr = (uint16_t)(a + n);
	} else				/* also those that read again what they have written */
		for (unsigned i = 0; i < n; i++) {
			vram_byte(v->addr ^ 1u, bytes[(from + i) & 0xffff]);
			v->addr = (uint16_t)(v->addr + v->reg[15]);
		}
	v->busy = place(queue_end(), 2 * n, 0);
	dma_done(n);
}

/* ---------------------------------------------------------------- the ports */

static inline void data_write(uint16_t w)
{
	v->half = 0;
	if (SELDOM(v->fifo_n == 4))
		wait_until(v->fifo_next);
	queue_in(w);
	if (!v->fifo_n++)
		v->fifo_next = soon((v->code & 15) == VRAM_WRITE ? 2 : 1);
	store(w);
	if (SELDOM(v->fill))
		dma_fill(w);
}

/* V and H counter (6.7, 6.11, 6.14, 6.15) */
static uint16_t counters(void)
{
	unsigned w = wide(), dot = dot_of(w, md.clock - v->line_at), y = v->line;
	/* 9 bits.  H40: from 14A to 16C and from 1C9 on; H32: from 10A to 127 and from 1D2 on */
	unsigned h = w ? dot + (dot < 35 ? 0x14a : 0x1c9 - 35) : dot + (dot < 30 ? 0x10a : 0x1d2 - 30);

	if (y > (now.last == 312 ? 0x102 : 0xea) + (v->lines == 240 ? 8u : 0u))
		y += 511 - now.last;
	if (SELDOM(v->reg[12] & 2))
		y = v->reg[12] & 4 ? (y << 1 & 0xfe) | (y >> 7 & 1) : (y & 0xfe) | (y >> 8 & 1);
	return (uint16_t)(y << 8 | (h >> 1 & 0xff));
}

static inline uint16_t status(void)		/* 5.1 and what follows it */
{
	unsigned w = wide(), at = md.clock - v->line_at;
	unsigned s = (md.open_bus & 0xfc00) | (now.last == 312);	/* the chip does not drive the upper bits (5.7) */

	if (now.drawn) {
		now.drawn = 0;
		PICTURE(painter_flags());
	}
	if (!v->fifo_n)
		s |= 0x200;
	if (v->fifo_n == 4)
		s |= 0x100;
	s |= v->vint << 7;
	s |= v->over << 6;
	s |= v->hit << 5;
	s |= v->field << 4;
	s |= blank(v->line) << 3;
	s |= (at - hb_set(w) < hb_clear(w) - hb_set(w)) << 2;
	s |= (v->fill || !md_past(md.clock, v->busy)) << 1;
	v->over = v->hit = 0;
	v->half = 0;				/* 2.11 */
	return (uint16_t)s;
}

/* the interrupts that are switched on: 0x20 frame, 0x10 line */
static inline uint8_t switches(void) { return (v->reg[1] & 0x20) | (v->reg[0] & 0x10); }

/* those that something else hangs on than fill, copy and DMA */
static APART void important_register(unsigned r, uint8_t value)
{
	unsigned other = v->reg[r] ^ value;

	if (r < 2) {
		if (r == 0 && value & other & 2)
			v->hv = counters();	/* 6.16 */
		v->switches = switches();
		v->switched_at = md.clock + SWITCH_LATE;
	}
	if (!other)
		return;
	PICTURE(painter_register(r, value));
	v->reg[r] = value;
	now.known = 0;
	now.places = places[wide()];
}
static inline void set_register(unsigned r, uint8_t value)
{
	if (r > 23 || (r > 10 && !(v->reg[1] & 4)))	/* 4.2 */
		return;
	if (r < 19 && r != 15)
		important_register(r, value);
	else
		v->reg[r] = value;
}

/* The port is the address register itself: both kinds of a first word change its lower half (2.9).  So after a register
 * was set the address has to be set again (2.10) */
static inline void control(uint16_t w)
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
	if (!(v->code & 3))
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
	now.known = 0;
	switch (vdp_level()) {
	case 6: v->vint = 0; break;
	case 4: v->hint = 0; break;
	}
}

/* ---------------------------------------------------------------- what happens when */

/* the frame interrupt.  The line to the Z80 stays up for a line (7.13) */
static RARE void frame(uint32_t clock)
{
	v->event = LINE;
	v->next = v->line_at + MCLK_LINE;
	v->vint = 1;
	now.known = 0;
	v->field = v->reg[12] & 2 ? !v->field : 0;	/* 12.8 */
	z80_to(clock);
	md.z80_int = 1;
	md.z80_int_end = clock + MCLK_LINE;
	/* clocks that have passed must not get old (md.h) */
	if (md_past(clock, v->busy))
		v->busy = clock;
	if (md_past(clock, v->ahead_at))
		v->ahead_at = clock;
	if (md_past(clock, v->switched_at))
		v->switched_at = clock;
}

/* the first line of a picture says how wide it is.  If it gets wider on the way, the lines above are narrow: black beside
 * them */
static RARE void new_width(unsigned y, unsigned width)
{
	if (!y)
		md_lines = v->lines;
	for (unsigned i = 0; i < y; i++)
		memset(&md_picture[i][md_width], 0, (width - md_width) * sizeof(**md_picture));
	md_width = (uint16_t)width;
}

/* what waited in the queue when the scroll was read is not there yet */
static RARE void scroll_before(unsigned at)
{
	for (unsigned i = 1; i <= v->fifo_n; i++) {	/* the last one first */
		const fifo_t *f = &v->fifo[(v->fifo_at - i) & 3];

		if (f->at >> 1 == at >> 1)
			v->scroll[f->at & 1] = f->old;
	}
}

/* All that happens up to a clock, and something does.  A line of the picture has three events, LINE, SCROLL and LEFT_EDGE;
 * the others have one, and the first of them FRAME, too.  If there is time for a whole line and nothing waits in the
 * queue, it goes from one to the next without looking.  Behind a frame interrupt it comes back: the Z80 may have written
 * to the registers */
static APART void go_on(uint32_t clock)
{
	/* the entries of the scroll table that count (8.5, 8.11, 8.12) */
	const unsigned w = wide(), mode = v->reg[11], entries = (mode & 1 ? 7 : 0) | (mode & 2 ? 0xf8 : 0);
	const unsigned table = (v->reg[13] & 0x3fu) << 9, scroll = scroll_read(w), edge = left_edge(w);
	uint32_t at;
	unsigned y;

	while (md_past(clock, at = v->next)) {
		if (SELDOM(v->fifo_n) && md_past(at, v->fifo_next))
			queue_to(at);
		y = v->line;
		switch (v->event) {
		/* The V counter steps to the next line.  The counter of the line interrupt goes down with each step to a line
		 * of the picture or to the one below it, so with N in register 10 the lines from N on can look different (7.12) */
		case LINE:
			y = line_after(y);
			v->line_at = at;
			v->line = (uint16_t)y;
			if (y > now.lines) {
				if (y == now.last)
					height(v->reg[1] & 8 ? 240 : 224);	/* 12.7 */
				v->lines_left = v->reg[10];
				v->next = at + MCLK_LINE;
				continue;
			}
			if (v->lines_left)
				v->lines_left--;
			else {
				v->lines_left = v->reg[10];
				v->hint = 1;
				now.known = 0;
			}
			if (y == now.lines) {
				v->event = FRAME;
				v->next = at + frame_interrupt(w);
				continue;
			}
			if (clock - at < edge || SELDOM(v->fifo_n)) {
				v->event = SCROLL;
				v->next = at + scroll;
				continue;
			}
			/* fall through */
		/* The first access for a line reads its horizontal scroll, long before the left edge (8.15, 13.7): what a
		 * routine of the line interrupt writes there counts from the next line on.  Words in the queue are not there
		 * yet: in the last places before this one nothing of such a routine can come */
		case SCROLL:
			if (v->reg[1] & 0x40) {				/* else the old one stays */
				unsigned from = table | (y & entries) << 1;

				v->scroll[0] = md.vram[from];
				v->scroll[1] = md.vram[from + 1];
				if (SELDOM(v->fifo_n))
					scroll_before(from);
			}
			if (clock - v->line_at < edge || SELDOM(v->fifo_n)) {
				v->event = LEFT_EDGE;
				v->next = v->line_at + edge;
				continue;
			}
			/* fall through */
		case LEFT_EDGE:
			v->event = LINE;
			v->next = v->line_at + MCLK_LINE;
			if (SELDOM(!y) || SELDOM(md_width < 256 + 64 * w))
				new_width(y, 256 + 64 * w);
			now.drawn = 1;
			picture_line(y);
			if (y + 1 == now.lines) {
				v->frame_done = 1;
				now.known = 0;
			}
			continue;
		default:
			frame(at);
			return;
		}
	}
}
void vdp_to(uint32_t clock)
{
	while (md_past(clock, v->next))
		go_on(clock);
	if (v->fifo_n && md_past(clock, v->fifo_next))
		queue_to(clock);
}

/* For a fast version, after vdp_to(md.clock): the next clock at which the 68000 can notice something without asking: an
 * interrupt that is switched on begins to wait, or the picture ends.  Whoever writes to the chip has to ask again.  An
 * interrupt that waits already is not counted: vdp_level() tells of it. */
static RARE uint32_t next_stop(void)
{
	const unsigned w = wide(), all = now.last + 1, y = v->line;
	const unsigned after = y + 1 == all ? v->lines : v->reg[1] & 8 ? 240 : 224;	/* the height of the next picture */
	unsigned k = v->lines - 1 - y;			/* so many lines from here */
	uint32_t stop, next;

	if (y >= v->lines || (!k && v->event == LINE))	/* its last line is drawn */
		k = all - y + after - 1;
	stop = v->line_at + k * MCLK_LINE + left_edge(w);
	if (v->reg[1] & 0x20 && !v->vint && y <= v->lines && (y < v->lines || v->event == FRAME)) {
		next = v->line_at + (v->lines - y) * MCLK_LINE + frame_interrupt(w);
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
uint32_t vdp_stop(void)
{
	if (!now.known) {
		now.stop = next_stop();
		now.known = 1;
	}
	return now.stop;
}

/* ---------------------------------------------------------------- power, states */

static void plan(unsigned event, unsigned at)
{
	v->event = (uint8_t)event;
	v->next = v->line_at + at;
}

/* registers are 0 (16.1).  The memories hold anything on the console (16.3) */
RARE void vdp_power(void)
{
	PICTURE(painter_loaded());
	tables();
	memset(v, 0, sizeof(*v));
	memset(md.vram, 0, sizeof(md.vram));
	v->line_at = v->busy = v->ahead_at = v->switched_at = md.clock;
	v->lines = 224;
	follow();
	plan(LEFT_EDGE, left_edge(0));			/* of line 0 */
}

/* a state may come from a damaged file: nothing in it may lead out of a table */
RARE void vdp_loaded(void)
{
	PICTURE(painter_loaded());
	tables();
	if (v->lines != 240)
		v->lines = 224;
	follow();
	if (v->line > now.last || v->next - v->line_at > MCLK_LINE || md.clock - v->line_at > 1u << 24) {
		v->line = 0;
		v->line_at = md.clock;
		plan(LEFT_EDGE, left_edge(wide()));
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
