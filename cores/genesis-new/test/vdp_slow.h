/* SPDX-License-Identifier: MIT
 *
 * vdp_slow.h: the picture chip once more, as plainly as the facts tell it: one access, one byte and one event after the
 * other, each at its clock.  beside() in test/vdp.c lets it run beside ../vdp.c, which does many of them at once, and
 * all has to come out the same.  From ../vdp.c it takes the row of accesses and nothing else; other checks look at
 * that.  What the facts leave open is done here as the head of ../vdp.c says.
 *
 * Written from: facts/vdp.md; the numbers in the comments are its facts.
 * No source of an emulator was read for it.
 */
static md_t slow;				/* a machine of its own, with the same cartridge */
static vdp_t *const s = &slow.vdp;
static unsigned slow_width;			/* of the picture */

/* what both tell the others, in its order: say(1, ...) is the slow one */
enum { A_LINE, THE_Z80, THE_BUS, A_REGISTER, A_COLOUR, A_VSCROLL, SOME_VRAM, THE_FLAGS, ALL_NEW };
static void say(unsigned slowly, unsigned what, uint32_t a, uint32_t b);
static void z80_beside(unsigned slowly, uint32_t clock);	/* what the Z80 does to the chip meanwhile */
static uint16_t word_beside(uint32_t a);			/* a word of the 68000's memories */

/* the access that begins at a clock of the line, and the one before it */
static char slow_does[2][3420], slow_did[2][3420];

static void slow_tables(void)
{
	for (unsigned w = 0; w < 2; w++)
		for (unsigned i = 0, n = w ? 210 : 171; i < n; i++) {
			/* 13.7: the first one 47 dots before the left edge */
			unsigned at = dot_at[w][((w ? 116 : 100) - 47 + 2 * i) % (2 * n)];

			slow_does[w][at] = accesses[w][i];
			slow_did[w][at] = accesses[w][(i + n - 1) % n];
		}
}

static unsigned slow_wide(void) { return s->reg[12] & 1; }
static unsigned slow_lines(void) { return cart.pal ? 313 : 262; }
static unsigned slow_height(void) { return s->reg[1] & 8 ? 240 : 224; }
static int slow_blank(unsigned y)		/* 5.5, 5.6 */
{
	return !(s->reg[1] & 0x40) || (y >= s->lines && y + 1 < slow_lines());
}

/* the n-th access for the 68000 behind a clock, or the n-th that fetches a word for DMA */
static uint32_t slow_place(uint32_t clock, unsigned n, int fetch)
{
	uint32_t line = s->line_at;
	unsigned y = s->line, at = clock - line, w = slow_wide();

	for (; at >= 3420; at -= 3420, line += 3420)
		y = (y + 1) % slow_lines();
	while (n) {
		char now;

		if (++at == 3420) {
			at = 0;
			line += 3420;
			y = (y + 1) % slow_lines();
		}
		now = slow_does[w][at];
		if (now && (fetch ? now != 'r' && slow_did[w][at] != 'r' : slow_blank(y) ? now != 'r' : now == '~'))
			n--;
	}
	return line + at;
}
static unsigned slow_places(void) { return (s->code & 15) == VRAM ? 2 : 1; }	/* 13.8 */
static uint32_t slow_way(uint32_t clock) { return clock + 4 * (slow_wide() ? 8 : 10); }

/* when the queue is empty */
static uint32_t slow_empty(void)
{
	uint32_t t = s->fifo_n ? s->fifo_next : slow.clock;

	for (unsigned i = s->fifo_n; i > 1; i--)
		t = slow_place(t, s->fifo[(s->fifo_at - i + 1) & 3].places, 0);
	return t;
}

/* ---------------------------------------------------------------- what happens when */

static void slow_event(void)
{
	const uint32_t clock = s->next;
	const unsigned w = slow_wide();
	uint16_t *table = &slow.vram[(s->reg[13] & 0x3f) << 9];
	unsigned entry;

	switch (s->event) {
	case LINE:				/* 6.12: V steps */
		s->line_at = clock;
		s->line = (uint16_t)((s->line + 1u) % slow_lines());
		if (s->line + 1u == slow_lines())
			s->lines = (uint8_t)slow_height();		/* 12.7 */
		if (s->line > s->lines) {				/* 7.4, 7.12 */
			s->lines_left = s->reg[10];
		} else if (!s->lines_left--) {
			s->lines_left = s->reg[10];
			s->hint = 1;
		}
		s->event = s->line < s->lines ? SCROLL : s->line == s->lines ? FRAME : LINE;
		s->next = clock + (s->event == SCROLL ? w ? 606 : 530 : s->event == FRAME ? w ? 788 : 770 : 3420);
		break;
	case SCROLL:				/* 8.15 */
		s->event = LEFT_EDGE;
		s->next = s->line_at + (w ? 988 : 1000);
		if (!(s->reg[1] & 0x40))
			break;
		entry = s->reg[11] & 3;		/* 8.5, 8.11 */
		entry = entry == 3 ? s->line : entry == 2 ? s->line / 8 * 8 : entry == 1 ? s->line % 8 : 0;
		for (unsigned plane = 0; plane < 2; plane++) {
			s->scroll[plane] = table[2 * entry + plane];
			for (unsigned i = s->fifo_n; i; i--) {		/* what the first word that waits has found */
				const fifo_t *f = &s->fifo[(s->fifo_at - i) & 3];

				if (f->at == (table - slow.vram) + 2 * entry + plane) {
					s->scroll[plane] = f->old;
					break;
				}
			}
		}
		break;
	case LEFT_EDGE:
		s->event = LINE;
		s->next = s->line_at + 3420;
		if (!s->line || slow_width < (w ? 320 : 256))	/* the widest line counts */
			slow_width = w ? 320 : 256;
		say(1, A_LINE, s->line, 0);
		if (s->line + 1 == s->lines)
			s->frame_done = 1;
		break;
	default:				/* the frame interrupt: 7.13, 12.8 */
		s->event = LINE;
		s->next = s->line_at + 3420;
		s->vint = 1;
		s->field = s->reg[12] & 2 ? !s->field : 0;
		z80_beside(1, clock);
		slow.z80_int = 1;
		slow.z80_int_end = clock + 3420;
		if (md_past(clock, s->busy))	/* md.h: clocks that have passed must not get old */
			s->busy = clock;
		if (md_past(clock, s->ahead_at))
			s->ahead_at = clock;
		if (md_past(clock, s->switched_at))
			s->switched_at = clock;
	}
}
/* the first word of the queue is written, and the next one gets its places */
static void slow_written(void)
{
	s->fifo_n--;
	s->fifo_next = s->fifo_n ? slow_place(s->fifo_next, s->fifo[(s->fifo_at - s->fifo_n) & 3].places, 0) : 0;
}
static void slow_to(uint32_t clock)
{
	for (;;)
		if (s->fifo_n && md_past(s->next, s->fifo_next) && md_past(clock, s->fifo_next))
			slow_written();
		else if (md_past(clock, s->next))
			slow_event();
		else
			return;
}
/* the 68000 stands until then */
static void slow_wait(uint32_t clock)
{
	while (!md_past(slow.clock, clock))
		slow.clock += 7;
	slow_to(slow.clock);
}

/* ---------------------------------------------------------------- the memories */

static void slow_byte(unsigned a, unsigned b)	/* 3.2; an even address is the upper half */
{
	uint16_t *to = &slow.vram[a >> 1], *copy = NULL;
	const uint16_t mask = a & 1 ? 0xff : 0xff00, w = (uint16_t)(b << 8 | b);
	const unsigned in = a - ((s->reg[5] & (slow_wide() ? 0x7eu : 0x7fu)) << 9);

	if (in < (slow_wide() ? 640 : 512) && !(in & 4))	/* 10.14 */
		copy = &s->sat[in / 8][in / 2 % 2];
	/* a fast painter wants to know of both: the copy can change although VRAM has the byte already */
	if (((*to ^ w) & mask) || (copy && ((*copy ^ w) & mask)))
		say(1, SOME_VRAM, a >> 1, 1);
	*to = (uint16_t)((*to & ~mask) | (w & mask));
	if (copy)
		*copy = (uint16_t)((*copy & ~mask) | (w & mask));
}
static void slow_store(uint16_t w)
{
	const unsigned a = s->addr, i = a >> 1 & 63;

	switch (s->code & 15) {
	case VRAM:
		slow_byte(a, w >> 8);
		slow_byte(a ^ 1, w & 0xff);
		break;
	case CRAM:
		if (s->cram[i] != (w & 0x0eee))
			say(1, A_COLOUR, i, w & 0x0eee);
		s->cram[i] = w & 0x0eee;
		break;
	case VSRAM:
		if (s->vsram[i] != (w & 0x07ff))
			say(1, A_VSCROLL, i, w & 0x07ff);
		s->vsram[i] = w & 0x07ff;
	}
	s->addr = (uint16_t)(a + s->reg[15]);
}
static void slow_through_the_queue(uint16_t w)
{
	s->fifo[s->fifo_at] = (fifo_t){ w, s->addr >> 1, slow.vram[s->addr >> 1], (uint8_t)slow_places(), 0 };
	s->fifo_at = (s->fifo_at + 1) & 3;
	slow_store(w);
}
static void slow_read_ahead(void)		/* 13.9, 3.14 */
{
	const uint16_t old = s->fifo[s->fifo_at].data;
	const unsigned a = s->addr;

	switch (s->code & 15) {
	case FROM_VRAM: s->ahead = slow.vram[a >> 1]; break;
	case FROM_CRAM: s->ahead = s->cram[a >> 1 & 63] | (old & 0xf111); break;
	case FROM_VSRAM: s->ahead = s->vsram[a >> 1 & 63] | (old & 0xf800); break;
	default: return;
	}
	s->addr = (uint16_t)(a + s->reg[15]);
	s->ahead_at = slow_place(slow_empty(), (s->code & 15) == FROM_VRAM ? 2 : 1, 0);
}

/* ---------------------------------------------------------------- DMA */

static unsigned slow_steps(void)
{
	unsigned n = s->reg[19] | s->reg[20] << 8;

	return n ? n : 0x10000;
}
static unsigned slow_source(void) { return s->reg[21] | s->reg[22] << 8; }
static void slow_done(unsigned n)
{
	const unsigned from = slow_source() + n;

	s->reg[19] = s->reg[20] = 0;
	s->reg[21] = (uint8_t)from;
	s->reg[22] = (uint8_t)(from >> 8);
}

/* 14.16.  Fetched one behind the other; each is written when its places have come, but the last four can wait in the
 * queue, and the 68000 goes on then */
static void slow_dma(void)
{
	const unsigned n = slow_steps(), each = slow_places(), last = n < 4 ? n : 4;
	const uint32_t asked = slow.clock;
	uint32_t start, at, end, room, next;
	unsigned count = 0, done = 0;

	slow_wait(slow_empty());
	start = slow.clock + 6 * 7;
	at = slow_way(slow_place(start, 1, 1));
	end = slow_place(start, n, 1);
	room = n > 4 ? slow_place(at, each * (n - 4), 0) : end;
	if (md_past(room, end))
		end = room;
	next = slow_place(at, each * (n - last + 1), 0);
	if (!md_past(next, end))
		next = end;
	slow.bus_end = end;
	say(1, THE_BUS, asked, end);
	for (;;) {
		uint32_t t = 0;

		if (done < n) {
			if (!md_past(at, s->line_at))	/* the Z80 has started another DMA meanwhile */
				at = s->line_at;
			t = slow_place(at, 1, 0);
		}
		if (!md_past(s->next, end) && (done == n || !md_past(s->next, t))) {
			slow.clock = s->next;
			slow_to(slow.clock);
			continue;
		}
		if (done == n)
			break;
		at = t;
		if (++count % each)
			continue;
		{
			unsigned in = (slow_source() + done++) & 0xffff;		/* 14.15 */

			slow_through_the_queue(word_beside((s->reg[23] & 0x7fu) << 17 | in << 1));
		}
	}
	slow.open_bus = 0xffff;
	slow_done(n);
	s->fifo_n = (uint8_t)last;
	s->fifo_next = next;
	while (!md_past(start, end))			/* the 68000 goes on with a clock of its own */
		start += 7;
	if (md_past(start, slow.clock))
		slow.clock = start;
	slow_to(slow.clock);
}
static void slow_fill(uint16_t w)		/* 14.18, 14.19 */
{
	const unsigned n = slow_steps();

	s->fill = 0;
	for (unsigned i = 0; i < n; i++)
		if ((s->code & 15) == VRAM) {
			slow_byte(s->addr ^ 1, w >> 8);
			s->addr = (uint16_t)(s->addr + s->reg[15]);
		} else {
			slow_store(s->fifo[s->fifo_at].data);
		}
	s->busy = slow_place(slow_empty(), n, 0);
	slow_done(n);
}
static void slow_copy(void)			/* 14.13, 14.20 */
{
	const unsigned n = slow_steps(), from = slow_source();

	for (unsigned i = 0; i < n; i++) {
		unsigned a = ((from + i) & 0xffff) ^ 1;

		slow_byte(s->addr ^ 1, slow.vram[a >> 1] >> (a & 1 ? 0 : 8) & 0xff);
		s->addr = (uint16_t)(s->addr + s->reg[15]);
	}
	s->busy = slow_place(slow_empty(), 2 * n, 0);
	slow_done(n);
}

/* ---------------------------------------------------------------- the ports */

static uint16_t slow_counters(void)
{
	const unsigned at = slow.clock - s->line_at, jump = (cart.pal ? 0x102 : 0xea) + (s->lines == 240 ? 8 : 0);
	unsigned v = s->line > jump ? s->line + 512 - slow_lines() : s->line;	/* 6.14 */

	if ((s->reg[12] & 6) == 2)		/* 6.15 */
		v = (v & 0xfe) | v >> 8;
	if ((s->reg[12] & 6) == 6)
		v = (v << 1 & 0xfe) | (v >> 7 & 1);
	return (uint16_t)(v << 8 | h_at[slow_wide()][at] >> 1);
}
static uint16_t slow_read(unsigned port)
{
	const unsigned at = (slow_to(slow.clock), slow.clock - s->line_at);
	unsigned answer;

	switch (port >> 2 & 7) {
	case 0:
		s->half = 0;
		answer = s->ahead;
		if (!(s->code & 3)) {
			slow_wait(s->ahead_at);
			slow_read_ahead();
		}
		return (uint16_t)answer;
	case 1:
		say(1, THE_FLAGS, 0, 0);
		answer = (slow.open_bus & 0xfc00) | cart.pal;
		answer |= s->fifo_n ? s->fifo_n == 4 ? FULL : 0 : EMPT;
		answer |= (s->vint ? F : 0) | (s->over ? SOVR : 0) | (s->hit ? C : 0) | (s->field ? ODD : 0);
		answer |= slow_blank(s->line) ? VB : 0;
		answer |= at >= (slow_wide() ? 224 : 280) && at < (slow_wide() ? 868 : 860) ? HB : 0;
		answer |= s->fill || !md_past(slow.clock, s->busy) ? DMA : 0;
		s->over = s->hit = s->half = 0;
		return (uint16_t)answer;
	case 2: case 3: return s->reg[0] & 2 ? s->hv : slow_counters();
	default: return slow.open_bus;
	}
}
/* 0x20: the frame interrupt is switched on, 0x10: that of the lines */
static uint8_t slow_switches(void) { return (s->reg[1] & 0x20) | (s->reg[0] & 0x10); }
/* what picture.c looks at in each register: only a change of these has to be told */
static const uint8_t in_the_picture[24] = {
	0x24, 0x40, 0x38, 0x3e, 0x07, 0x7f, 0, 0x3f, 0, 0, 0, 0x04, 0x0f, 0, 0, 0, 0x33, 0xff, 0xff };
static void slow_register(unsigned r, uint8_t value)
{
	if (r > 23 || (r > 10 && !(s->reg[1] & 4)))
		return;
	if (r == 0 && value & 2 && !(s->reg[0] & 2))
		s->hv = slow_counters();	/* 6.16 */
	if (r < 2) {
		s->switches = slow_switches();
		s->switched_at = slow.clock + 5 * 7;			/* 7.15 */
	}
	if ((s->reg[r] ^ value) & in_the_picture[r])
		say(1, A_REGISTER, r, value);
	s->reg[r] = value;
}
static void slow_write(unsigned port, uint16_t w)
{
	slow_to(slow.clock);
	switch (port >> 2 & 7) {
	case 0:
		s->half = 0;
		while (s->fifo_n == 4) {	/* the Z80 can fill it again meanwhile */
			slow_wait(s->fifo_next);
			s->half = 0;
		}
		if (!s->fifo_n++)
			s->fifo_next = slow_place(slow_way(slow.clock), slow_places(), 0);
		slow_through_the_queue(w);
		if (s->fill)
			slow_fill(w);
		break;
	case 1:
		if (!s->half) {			/* 2.9, 2.10 */
			s->addr = (uint16_t)((s->addr & 0xc000) | (w & 0x3fff));
			s->code = (uint8_t)((s->code & 0x1c) | w >> 14);
			if (w >> 14 == 2)
				slow_register(w >> 8 & 31, (uint8_t)w);
			else
				s->half = 1;
			break;
		}
		s->half = 0;
		s->addr = (uint16_t)((s->addr & 0x3fff) | w << 14);
		s->code = (uint8_t)((s->code & 3) | (w >> 2 & 0x1c));
		if (s->reg[1] & 0x10) {		/* 14.15 */
			s->fill = 0;
			if (w & 0x80) {
				if (s->reg[23] >> 6 == 2)
					s->fill = 1;
				else if (s->reg[23] >> 6 == 3)
					slow_copy();
				else
					slow_dma();
				break;
			}
		}
		slow_read_ahead();
	}
}

/* ---------------------------------------------------------------- interrupts */

static unsigned slow_level(void)		/* 7.1, 7.15 */
{
	unsigned on = slow_switches();

	if (!md_past(slow.clock, s->switched_at))
		on &= s->switches;
	return s->vint && on & 0x20 ? 6 : s->hint && on & 0x10 ? 4 : 0;
}
static void slow_taken(void)			/* 7.8, 7.11 */
{
	unsigned level = (slow_to(slow.clock), slow_level());

	if (level == 6)
		s->vint = 0;
	if (level == 4)
		s->hint = 0;
}
/* the next clock at which vdp_level() can say something else, the picture is over, or the Z80 is asked: from event to
 * event */
static uint32_t slow_stop(void)
{
	const vdp_t was = *s;
	uint32_t stop;

	for (;;) {
		stop = s->next;
		if (s->event == FRAME || (s->event == LEFT_EDGE && s->line + 1 == s->lines))
			break;
		if (s->event == LINE) {
			slow_event();
			if (s->hint && !was.hint && s->reg[0] & 0x10)
				break;
		} else {
			s->event = s->event == SCROLL ? LEFT_EDGE : LINE;
			s->next = s->line_at + (s->event == LINE ? 3420 : slow_wide() ? 988 : 1000);
		}
	}
	*s = was;
	if (((s->vint ? 0x20 : 0) | (s->hint ? 0x10 : 0)) & slow_switches() & ~s->switches &&
	    !md_past(slow.clock, s->switched_at) && !md_past(s->switched_at, stop))
		return s->switched_at;
	return stop;
}
