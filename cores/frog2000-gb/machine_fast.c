/* SPDX-License-Identifier: MIT
 *
 * machine_fast.c: the machine of the fast version: same state at the end of each run as with machine.c, which is in it.
 *
 * There are two ways to go on.
 *
 * Lazily: the processor runs (cpu_run(), in assembly) until the next moment in which something can happen to it.  The
 * timer, the DMA for the sprites and the picture chip are behind; each has its own clock, and is brought up to date
 * when the processor looks at it or changes it: timers_to(), dma_to(), lcd_to().
 *
 * In steps: everything is brought up to gb.clock, and then it is the simple machine that goes on, by one instruction or
 * M-cycle: cpu_step() of machine.c.  That is done for all that is rare or hangs on single M-cycles: STOP, a DMA for the
 * sprites while lines are drawn, an instruction into which a block for the video memory falls, HALT when something
 * comes in that very moment, code in strange places, and the way into an interrupt if the stack is in such a place.
 *
 * So what has to be right here is when the lazy way has to end: others() and interrupts(); and which memory the
 * processor can use without asking: pages().
 *
 * In the comments M is an M-cycle.  Numbers in brackets are of facts/machine.md, with c in front of facts/cpu.md.
 * No source of an emulator was read for it.
 */
#define FAST
#define gb_power machine_power
#define gb_loaded machine_loaded
#include "machine.c"
#undef gb_power
#undef gb_loaded
#include "fast.h"

fast_t fast;

/* the clocks up to which the timers (with the serial port and the pad) and the DMA for the sprites are done */
static uint32_t timers_at, dma_at;
/* Before this clock the timers set no bit of gb.iflag that is in gb.ie.  Whoever changes one of their registers, or
 * gb.ie, or how long an M-cycle is, makes it gb.clock: then it is looked at again.  It may be too early, never too
 * late */
static uint32_t timers_due;
/* the next begin of a line behind which the run may end (LCD off: the end itself), and which line that is */
static uint32_t end_at;
static uint8_t end_line;
static uint32_t vram_shut;		/* when 8000-9FFF has to be closed again; only while it is open */
static uint8_t vram_open;
static uint8_t dma_steps;		/* there is a DMA for the sprites while lines are drawn: that goes in steps */
static uint8_t vram_asked;		/* accesses to it since it was closed */
static uint8_t planned;			/* what others() or interrupts() say may have changed while the processor ran */
static uint32_t ei_at;			/* the clock behind the last EI for which fast_ime() was called, and IME before it */
static uint8_t ei_ime;

/* The code is run once in each picture, for the most part, and then it is not in the cache: less of it is faster */
#define ONCE __attribute__((noinline))			/* not a copy at each place where it is called */
#define RARE __attribute__((noinline, cold))		/* not between what runs often */

static unsigned per(void) { return gb.fast ? 1 : 2; }		/* 1 << per() dots are an M-cycle */
static uint32_t sooner(uint32_t a, uint32_t b) { return gb_past(a, b) ? b : a; }

/* ---------------------------------------------------------------- what is behind */

static const uint8_t tac_shift[4] = { 10, 4, 6, 8 };		/* TIMA counts every 1 << so many clocks [4.1] */

/* machine.c's cycle() for the timers, many at once */
static ONCE void timers_slow(uint32_t now)
{
	const unsigned p = per();
	unsigned n = (now - timers_at) >> p;		/* M-cycles */

	while (n) {
		const unsigned old = gb.div, s = tac_shift[gb.tac & 3];
		unsigned m = n > 0x4000 ? 0x4000 : n, new, ticks;

		if (gb.reload) {				/* [4.6] */
			if (gb.reload == 1) {
				gb.tima = gb.tma;
				gb.iflag |= INT_TIMER;
				gb.reload = 2;
			} else
				gb.reload = 0;
			m = 1;					/* no tick: the counter is at most 8 behind a multiple of 16 */
		} else if (gb.tac & 4) {
			ticks = ((old + 4 * m) >> s) - (old >> s);
			if (gb.tima + ticks > 255) {		/* up to the M-cycle in which it runs over */
				m = ((((old >> s) + 256 - gb.tima) << s) - old) / 4;
				gb.tima = 0;
				gb.reload = 1;
			} else
				gb.tima = (uint8_t)(gb.tima + ticks);
		}
		new = old + 4 * m;
		if (gb.p1_wait) {
			if (gb.p1_wait <= m) {
				gb.p1_wait = 0;
				pad_look();
			} else
				gb.p1_wait = (uint8_t)(gb.p1_wait - m);
		}
		if (gb.falls) {					/* the serial port [5.4] */
			const unsigned t = gb.sc & 2 ? 3 : 8, f = (new >> t) - (old >> t), was = gb.falls;
			const unsigned left = f < was ? was - f : 0, bits = (was + 1) / 2 - (left + 1) / 2;

			gb.falls = (uint8_t)left;
			gb.sb = (uint8_t)(((gb.sb + 1u) << bits) - 1);
			if (!left) {
				gb.sc &= 0x7f;
				gb.iflag |= INT_SERIAL;
			}
		}
		const unsigned q = gb.fast ? 14 : 13;		/* what the sound chip hangs on [4.13] */

		for (unsigned c = ((old >> q) + 1) << q; c <= new; c += 1u << q)
			sound_step(timers_at + ((c - old) / 4 << p));
		gb.div = (uint16_t)new;
		timers_at += m << p;
		n -= m;
	}
}
/* nearly always nothing happens but that they count */
static ONCE void timers_to(uint32_t now)
{
	const unsigned p = per(), n = (now - timers_at) >> p, old = gb.div, new = old + 4 * n;

	if (gb.reload | gb.p1_wait | gb.falls | (new ^ old) >> 13) {
		timers_slow(now);
		return;
	}
	if (gb.tac & 4) {
		const unsigned s = tac_shift[gb.tac & 3], count = gb.tima + (new >> s) - (old >> s);

		if (count > 255) {
			timers_slow(now);
			return;
		}
		gb.tima = (uint8_t)count;
	}
	gb.div = (uint16_t)new;
	timers_at += n << p;
}
/* the counter behind DIV as it is now, above it what has run over since timers_at */
static unsigned div_now(void) { return gb.div + (((gb.clock - timers_at) >> per()) << 2); }
/* for the sound chip alone: only the steps that it gets from the counter must not be missed */
static void sound_due(void)
{
	const unsigned q = gb.fast ? 14 : 13;

	if (div_now() >> q != (unsigned)gb.div >> q)
		timers_to(gb.clock);
}

/* when the timers set one of these bits of FF0F: the clock of the M-cycle; or far away */
static uint32_t timers_next(unsigned want)
{
	unsigned best = 0x8000, m;			/* M-cycles */

	if (!(gb.reload | (gb.tac & 4) | gb.falls | gb.p1_wait))
		return timers_at + 0x8000;
	if (want & INT_TIMER) {
		const unsigned s = tac_shift[gb.tac & 3];

		m = gb.reload == 1 ? 1 : gb.tac & 4 ? ((((gb.div >> s) + 256u - gb.tima) << s) - gb.div) / 4 + 1 : best;
		if (m < best)
			best = m;
	}
	if (want & INT_SERIAL && gb.falls) {
		const unsigned t = gb.sc & 2 ? 3 : 8;

		m = ((((unsigned)gb.div >> t) + gb.falls) << t) / 4 - gb.div / 4;
		if (m < best)
			best = m;
	}
	if (want & INT_PAD && gb.p1_wait && gb.p1_wait < best)
		best = gb.p1_wait;
	return timers_at + (best << per());
}

/* When it is only asked whether something waits in gb.iflag, that is enough */
static ONCE void timers_look(uint32_t now)
{
	timers_to(now);
	timers_due = timers_next(gb.ie);
}
static void timers_flags(uint32_t now)
{
	if (gb_past(now, timers_due))
		timers_look(now);
}

static int dma_busy(void) { return gb.dma_wait || gb.dma_at <= 160; }
/* what lies at a (but FE00 and up) for a DMA, if each byte can be read there as it is */
static const uint8_t *dma_plain(uint16_t a)
{
	a = dma_source(a);
	if ((a & 0xe000) == 0x8000)
		return gb.vram + ((unsigned)gb.lcd.vbk << 13 | (a & 0x1fff));
	return a >= 0xc000 ? wram(a) : cart_plain(a);
}
static ONCE void dma_slow(unsigned n)				/* M-cycles */
{
	while (n && dma_busy()) {
		const unsigned at = gb.dma_at, all = at + n > 160 ? 160 - at : n;	/* bytes at, at + 1 ... */
		const uint8_t *p;

		if (gb.dma_wait || n == 1 || at == 160 || !(p = dma_plain((uint16_t)(gb.dma_from << 8)))) {
			dma_goes();
			n--;
			continue;
		}
		memcpy(gb.oam + at, p + at, all);
		gb.dma_bus = gb.oam[at + all - 1];
		gb.dma_at = (uint8_t)(at + all);
		n -= all;
	}
}

static void dma_to(uint32_t now)
{
	if (dma_busy())
		dma_slow((now - dma_at) >> per());
	dma_at = now;
}

static ONCE void all_to(uint32_t now)
{
	timers_to(now);
	dma_to(now);
	lcd_to(now);
}
static ONCE void flags_to(uint32_t now)				/* the same, with timers_flags() */
{
	timers_flags(now);
	dma_to(now);
	lcd_to(now);
}

/* ---------------------------------------------------------------- the pages */

/* Which banks of the program end so that an instruction could go on behind them? Bit n % 8 of byte n / 8. They go
 * through fast.edge in 3000-3FFF or 7000-7FFF, the others through fast.code. A bank that ends with the same byte 16
 * times, 00 or FF, is not full: a program that gets there is lost, but for that we do not pay */
static uint8_t open_end[512 / 8];
static int goes_on(const uint8_t *end)
{
	const uint8_t a = end[-3], b = end[-2], c = end[-1];
	unsigned same = 1;

	while (same < 16 && end[-1 - (int)same] == c)
		same++;
	if (same == 16 && (!c || c == 0xff))
		return 0;
	/* the last byte alone: RET, RETI, JP HL, RST; two: JR; three: JP.  What begins with the last but one or two can also
	 * be shorter, then it comes to the next of these three questions */
	if (c != 0xc9 && c != 0xd9 && c != 0xe9 && (c & 0xc7) != 0xc7)
		return 1;
	if ((b & 0xc7) == 0x06 || (b & 0xe7) == 0x20 || (b & 0xc7) == 0xc6 || b == 0xcb || (b & 0xe7) == 0xe0 || b == 0x10 ||
	    (b & 0xcf) == 0x01 || b == 0x08 || (b & 0xe7) == 0xc2 || (b & 0xe7) == 0xc4 || b == 0xc3 || b == 0xcd ||
	    (b & 0xef) == 0xea)
		return 1;
	return (a & 0xcf) == 0x01 || a == 0x08 || (a & 0xe7) == 0xc2 || (a & 0xe7) == 0xc4 || a == 0xcd || (a & 0xef) == 0xea;
}
static void look_at_ends(void)
{
	memset(open_end, 0, sizeof(open_end));
	for (uint32_t n = 0; n < cart.size >> 14 && n < 512; n++)
		if (goes_on(cart.rom + ((n + 1) << 14)))
			open_end[n >> 3] |= (uint8_t)(1u << (n & 7));
}

static void put_page(unsigned n, const uint8_t *r, uint8_t *w, int plain_end)
{
	const unsigned a = n << 12;

	fast.rd[n] = r ? (const uint8_t *)((uintptr_t)r - a) : 0;	/* by numbers: the compiler does not like r - a */
	fast.wr[n] = w ? (uint8_t *)((uintptr_t)w - a) : 0;
	fast.code[n] = plain_end ? fast.rd[n] : 0;
	fast.edge[n] = plain_end ? 0 : fast.rd[n];
	fast.moved = 1;
}
/* 16 KiB of the program: 4 pages from n on */
static void put_rom(unsigned n)
{
	const uint8_t *const r = cart_plain((uint16_t)(n << 12)), *const half = cart_plain((uint16_t)((n + 2) << 12));
	const uint32_t bank = r ? (uint32_t)(r - cart.rom) >> 14 : 0;
	const int whole = half == r + 0x2000 && r;		/* not with MBC6, which has windows of 8 KiB */
	int ends = whole && !(open_end[bank >> 3 & 63] >> (bank & 7) & 1);

	if (!n && whole && cart_plain(0x4000) == r + 0x4000)	/* there lies what follows */
		ends = 1;
	put_page(n, r, 0, 1);
	put_page(n + 1, r ? r + 0x1000 : 0, 0, whole);
	put_page(n + 2, half, 0, 1);
	put_page(n + 3, half ? half + 0x1000 : 0, 0, ends);
}
static void put_cart_ram(void)
{
	for (unsigned n = 10; n < 12; n++)
		put_page(n, cart_plain((uint16_t)(n << 12)), cart_plain_ram((uint16_t)(n << 12)), 0);
}
static void put_wram(void)
{
	for (unsigned n = 12; n < 15; n++) {
		uint8_t *const p = wram((uint16_t)(n << 12));

		put_page(n, p, p, n == 12 && gb.svbk < 2);
	}
}
static void put_vram(void)				/* a program there goes in steps */
{
	uint8_t *const p = gb.vram + ((unsigned)gb.lcd.vbk << 13);

	for (unsigned n = 8; n < 10; n++) {
		fast.rd[n] = vram_open ? p - 0x8000 : 0;
		fast.wr[n] = vram_open ? p - 0x8000 : 0;
	}
	fast.moved = 1;
}

/* In a DMA for the sprites those are closed in which the processor would meet it: then gb_read() and gb_write() do it
 * right, when dma_to() was before [7.10, 7.11] */
static void pages_shut(void)
{
	const unsigned from = bus(dma_source((uint16_t)(gb.dma << 8))), old = bus(dma_source((uint16_t)(gb.dma_from << 8)));

	for (unsigned n = 0; n < 15; n++) {
		const unsigned b = bus((uint16_t)(n << 12));

		if (b == from || b == old || (b == 3 && (from == 1 || old == 1)))
			put_page(n, 0, 0, 0);
	}
}
/* Nearly each game does one in each picture, and nothing else changes meanwhile: how they were before it */
static const uint8_t *kept[4 * 16];
static uint8_t keeps;
_Static_assert(sizeof(kept) == offsetof(fast_t, own) - offsetof(fast_t, rd), "fast.h");

/* All of them */
static void pages(void)
{
	const int back = keeps && stale == STALE_DMA;		/* it is over, and no more */

	stale = keeps = 0;
	if (back) {
		memcpy(fast.rd, kept, sizeof(kept));
		put_vram();
		return;
	}
	put_rom(0);
	put_rom(4);
	put_vram();
	put_cart_ram();
	put_wram();
	if (dma_busy())
		pages_shut();
}

/* A write to a register of the cartridge, and no DMA: which of the pages are new? Nearly always it is 4000-7FFF
 * alone */
static void banks(uint16_t a)
{
	const unsigned moved = cart_moves(a);
	const uint8_t *r;

	if (moved & (CART_LOW | CART_PIECES)) {
		put_rom(0);
		put_rom(4);
	} else if (moved & CART_HIGH && (r = cart_plain(0x4000) - 0x4000) != fast.rd[4]) {
		const unsigned bank = (unsigned)(r + 0x4000 - cart.rom) >> 14;
		const int open = open_end[bank >> 3 & 63] >> (bank & 7) & 1;

		fast.rd[4] = fast.rd[5] = fast.rd[6] = fast.rd[7] = r;
		fast.code[4] = fast.code[5] = fast.code[6] = r;
		fast.code[7] = open ? 0 : r;
		fast.edge[7] = open ? r : 0;
		if (open_end[0] & 1) {			/* 3000-3FFF hangs on what lies behind it */
			fast.code[3] = r == fast.rd[3] ? r : 0;
			fast.edge[3] = r == fast.rd[3] ? 0 : fast.rd[3];
		}
		fast.moved = 1;
	}
	if (moved & (CART_RAM | CART_PIECES))
		put_cart_ram();
}

static void vram_shuts(void)
{
	vram_open = vram_asked = 0;
	put_vram();
}
static void leave_at(uint32_t until);
/* 8000-9FFF was just used: is it plain memory for a while?  Only if that is worth it */
static void vram_opens(void)
{
	if (vram_open || ++vram_asked < 3)
		return;
	vram_shut = lcd_open() - (5u << per());		/* what begins before it is over in time: 6 M at most */
	if (gb_past(gb.clock + 8, vram_shut) || (dma_busy() && ((gb.dma & 0xe0) == 0x80 || (gb.dma_from & 0xe0) == 0x80)))
		return;
	vram_open = planned = 1;
	put_vram();
	if (gb_past(fast.until, vram_shut))
		leave_at(vram_shut);
}

/* a DMA for the sprites is under way: does it meet the picture so that the chip has to know each M-cycle of it? */
static void dma_meets(void)
{
	dma_steps = gb.lcd.lcdc & 0x80 && dma_busy() && !lcd_dma();
}

/* ---------------------------------------------------------------- when the lazy way ends */

/* L, when the M-cycle that is over at gb.clock is the one that looks */
static void leave_at(uint32_t until)
{
	fast.until = until;
	fast.left = (int32_t)(until - gb.clock) * (gb.fast ? 2 : 1);
}
static void came(void) { gb.clock = fast.until - (uint32_t)(fast.left >> gb.fast); }

/* The next begin of a line behind which over() may say yes.  Not every line: if the clock is at run_end before the next
 * vertical blank, and that is far enough away.  A GDMA is an instruction of up to 4100 dots, in which lines begin */
static ONCE void find_end(void)
{
	const uint32_t begins = gb.clock - gb.lcd.dot, soon = gb.run_end - (gb.cgb ? 4200 : 32);
	unsigned n = 1, l = gb.lcd.line;

	if (!(gb.lcd.lcdc & 0x80)) {
		end_at = gb.run_end;
		return;
	}
	if (!gb_past(begins + DOTS_LINE, soon))
		n = (soon - begins + DOTS_LINE - 1) / DOTS_LINE;
	if (l < LINES_SHOWN && l + n > LINES_SHOWN)		/* that is always one of them */
		n = LINES_SHOWN - l;
	if (l >= LINES_SHOWN && l + n > LINES + LINES_SHOWN)
		n = LINES + LINES_SHOWN - l;
	for (;; n++) {
		end_line = (uint8_t)((l + n) % LINES);
		if (end_line >= LINES_SHOWN || (LINES_SHOWN - end_line) * DOTS_LINE > DOTS_FRAME / 2)
			break;
	}
	end_at = begins + n * DOTS_LINE;
}
/* An instruction is over, and the clock at end_at or behind it, for the first time: so it began in the line before */
static ONCE int run_is_over(void)
{
	flags_to(gb.clock);
	if (over(end_line - 1u))
		return 1;
	find_end();
	return 0;
}

static uint32_t dma_ends(void)
{
	return dma_at + ((gb.dma_wait ? gb.dma_wait + 160u : 161u - gb.dma_at) << per());
}

/* These say when the processor must come out, seen from gb.clock, up to which everything is done: an instruction
 * whose fetch ends there or later does not begin.  First, all but the interrupts */
static uint32_t others(void)
{
	const unsigned p = per();
	uint32_t t = sooner(gb.clock + 0x8000, end_at + (1u << p));

	if (dma_busy())
		t = sooner(t, dma_ends());
	if (vram_open)
		t = sooner(t, vram_shut);
	return t;
}
/* A block for the video memory: what begins before this has its last M at the M that tells of the HBlank, or before */
static uint32_t block_near(void) { return gb.hdma_on ? lcd_hblank() - (4u << per()) : gb.clock + 0x8000; }
static uint32_t interrupts(void)
{
	const unsigned want = CPU.ime ? gb.ie & 0x1f : 0;
	uint32_t t = gb.clock + 0x8000;

	if (want & gb.iflag)
		return gb.clock;
	if (want & (INT_TIMER | INT_SERIAL | INT_PAD))
		t = sooner(t, timers_due);
	if (want & (INT_VBLANK | INT_STAT))
		t = sooner(t, lcd_next(want));
	return t;
}

/* Blocks for the video memory, as many as go before something else can happen to it [8.9].  Everything is done up to
 * gb.clock */
static int blocks_at_once(void)
{
	const uint8_t *from = 0;
	unsigned n = 1;
	int plain = 1;

	if (dma_busy())
		return 0;
	if (!gb.hdma_on) {					/* a GDMA: all of them */
		const int32_t dots = (int32_t)(lcd_open() - gb.clock);

		n = gb.hdma_left + 1u;
		if (dots < (int32_t)(32 * n))
			n = dots < 0 ? 0 : (unsigned)dots >> 5;
	} else if (!gb_past(lcd_open(), gb.clock + 32)) {
		/* A line that the picture chip does dot by dot.  If it is in HBlank, it reads nothing for a while.  Not at the
		 * begin of the first line of all, where STAT says the same up to dot 80 or so */
		plain = 0;
		if (gb.lcd.dot < 256 || gb.lcd.dot > DOTS_LINE - 32 || !lcd_rests())
			return 0;
	}
	for (unsigned k = 0; k < n; k++) {
		if (!from || !(gb.hdma_from & 0xfff))
			from = (gb.hdma_from & 0xe000) == 0x8000 ? 0 : dma_plain(gb.hdma_from);
		if (!from)
			n = k;
		if (k == n)
			break;
		if (plain)
			memcpy(gb.vram + ((unsigned)gb.lcd.vbk << 13 | (gb.hdma_to & 0x1fff)), from, 16);
		else
			for (unsigned i = 0; i < 16; i++)
				lcd_write((uint16_t)(0x8000 | ((gb.hdma_to + i) & 0x1fff)), from[i]);
		from += 16;
		gb.hdma_from = (uint16_t)(gb.hdma_from + 16);
		gb.hdma_to = (uint16_t)(gb.hdma_to + 16);
		gb.hdma_left = gb.hdma_to ? (gb.hdma_left - 1) & 0x7f : 0x7f;	/* [8.7, O12] */
		if (gb.hdma_left == 0x7f)
			n = k + 1;
	}
	if (!n)
		return 0;
	timers_at = dma_at = gb.clock;
	gb.clock += 32 * n;
	all_to(gb.clock);
	return 1;
}

/* ---------------------------------------------------------------- the processor touches something that is not plain */

/* In the middle of an instruction something changed that they hang on */
static void plan_again(void)
{
	planned = 1;
	lcd_to(gb.clock);
	timers_flags(gb.clock);
	leave_at(gb.hdma_due || dma_steps ? gb.clock : sooner(sooner(others(), block_near()), interrupts()));
}

/* An instruction with two writes, and the first has started a block for the video memory: that stands between them,
 * as in turn() of machine.c */
static RARE void block_between(void)
{
	gb.clock -= 1u << per();
	all_to(gb.clock);
	hblank_block();
	timers_at = dma_at = gb.clock;
	gb.clock += 1u << per();
	leave_at(gb.clock);
}

static uint8_t register_read(uint16_t a)
{
	uint32_t t;

	if (a >= 0xff80 && a != 0xffff)
		return gb.high[a & 0xff];
	if (a >= 0xff40 && a != 0xff55 && a != 0xff76 && a != 0xff77) {
		if (a < 0xff4c && a != 0xff41 && a != 0xff44 && fast.left > 1)
			fast.same = 1;			/* only the processor changes these */
		return io_read(a);			/* lcd_read() looks after itself */
	}
	if (a >= 0xff10 && a != 0xff55) {
		sound_due();
		return io_read(a);
	}
	switch (a & 0xff) {
	case 0x00: case 0x55:				/* they stay as they are until the processor comes out */
		if (fast.left > 1)
			fast.same = 1;
		return io_read(a);
	case 0x04:
		return (uint8_t)(div_now() >> 8);
	case 0x0f:
		timers_to(gb.clock);
		lcd_to(gb.clock);
		t = sooner(timers_next(INT_TIMER | INT_SERIAL | INT_PAD), lcd_next(INT_VBLANK | INT_STAT));
		if (gb_past(fast.until, t) && !gb_past(gb.clock, t))
			fast.same = (int32_t)((fast.until - t) << gb.fast) + 1;
		return gb.iflag | 0xe0;
	default:
		timers_to(gb.clock);
		return io_read(a);
	}
}

uint8_t fast_read(uint16_t a)
{
	uint8_t v;

	came();
	if ((a == 0xff41 || a == 0xff44) && !gb_past(gb.clock, lcd_now.until)) {
		fast.same = (int32_t)((fast.until - lcd_now.until) << gb.fast) + 1;
		return a == 0xff41 ? lcd_now.stat : lcd_now.ly;
	}
	if (a >= 0xff00)
		return register_read(a);
	dma_to(gb.clock);
	v = gb_read(a);
	if ((a & 0xe000) == 0x8000)
		vram_opens();
	return v;
}

/* does the processor wait for one of these interrupts? */
static int hangs_on(unsigned bits) { return CPU.ime && gb.ie & bits; }

static void register_write(uint16_t a, uint8_t v)
{
	int again = 0;
	uint32_t t;

	if (a >= 0xff80 && a != 0xffff) {
		gb.high[a & 0xff] = v;
		return;
	}
	if (lcd_register(a)) {
		const uint8_t was = gb.lcd.lcdc;

		lcd_to(gb.clock - (1u << per()));
		lcd_write(a, v);
		if ((was ^ gb.lcd.lcdc) & 0x80) {
			vram_shuts();
			dma_to(gb.clock);
			dma_meets();
			find_end();
			again = 1;
		}
		/* SCY and the palettes of the DMG change no moment */
		if (again || (a != 0xff42 && (a < 0xff47 || a > 0xff49) && (gb.hdma_on || hangs_on(INT_VBLANK | INT_STAT))))
			plan_again();
		return;
	}
	if (a >= 0xff68 && a < 0xff6c) {			/* colours: some games write hundreds of them */
		if (gb.cgb)
			lcd_write(a, v);
		return;
	}
	switch (a & 0xff) {
	case 0x00:
		timers_to(gb.clock);
		io_write(a, v);
		timers_due = gb.clock;
		again = gb.p1_wait && hangs_on(INT_PAD);
		break;
	case 0x01: case 0x02: case 0x04: case 0x05: case 0x06: case 0x07:
		timers_to(gb.clock);
		io_write(a, v);
		timers_due = gb.clock;
		again = hangs_on(INT_TIMER | INT_SERIAL);
		break;
	case 0x0f: case 0xff:
		timers_to(gb.clock);
		lcd_to(gb.clock);
		io_write(a, v);
		timers_due = gb.clock;
		again = CPU.ime;
		break;
	case 0x46:
		lcd_to(gb.clock);
		dma_to(gb.clock);
		if (!dma_busy()) {
			if (stale)			/* the last one is over just now: open them first */
				pages();
			memcpy(kept, fast.rd, sizeof(kept));
			io_write(a, v);
			pages_shut();
			stale = 0;
			keeps = 1;
		} else {
			io_write(a, v);
			pages();
		}
		dma_meets();
		if (gb.hdma_on || hangs_on(INT_STAT)) {	/* a line may have no objects now, and is shorter than lcd_next()
							 * and lcd_hblank() said */
			again = 1;
			break;
		}
		planned = 1;				/* it has to come out at its end, or at once; nothing else is new */
		t = dma_steps ? gb.clock : dma_ends();
		if (gb_past(fast.until, t))
			leave_at(t);
		break;
	case 0x4f: case 0x70:				/* the DMA reads there, too */
		dma_to(gb.clock);
		if (stale)
			pages();
		io_write(a, v);
		if (dma_busy())
			pages();
		else if (a == 0xff4f)
			put_vram();
		else
			put_wram();
		stale = 0;
		break;
	case 0x55:
		if (!gb.cgb)
			break;
		all_to(gb.clock);
		io_write(a, v);
		timers_at = dma_at = gb.clock;		/* it may have stood still meanwhile */
		vram_shuts();
		again = 1;
		break;
	default:
		io_write(a, v);
		break;
	}
	if (again)
		plan_again();
}

void fast_write(uint16_t a, uint8_t v)
{
	came();
	if (gb.hdma_due)
		block_between();
	if (a >= 0xff10 && a < 0xff40) {
		if (a == 0xff26)			/* switched on, it looks at the counter itself */
			timers_to(gb.clock);
		else
			sound_due();
		sound_write(a, v, gb.clock);
		return;
	}
	if (a >= 0xff00) {
		register_write(a, v);
		return;
	}
	if (a < 0x8000 && !dma_busy()) {
		if (stale)			/* a DMA is over, and its pages are not open yet: pages() would undo banks() */
			pages();
		cart_write(a, v);
		banks(a);
		return;
	}
	dma_to(gb.clock);
	gb_write(a, v);
	if (a < 0x8000)
		pages();
	else if (a < 0xa000)
		vram_opens();
	else if (a >= 0xfe00 && gb.lcd.line < LINES_SHOWN && (gb.hdma_on || hangs_on(INT_STAT)))
		plan_again();				/* mode 3 of the next line becomes longer or shorter */
}

/* RETI, or EI with an instruction behind it: that one is done, whatever waits [c8.15] */
void fast_ime(void)
{
	const uint32_t one = CPU.ei ? (1u << per()) + 1 : 0;	/* so much is an instruction more */
	uint32_t t;

	came();
	if (CPU.ei) {
		ei_at = gb.clock;
		ei_ime = CPU.ime;
	}
	CPU.ime = planned = 1;
	CPU.ei = 0;
	lcd_to(gb.clock);
	t = interrupts();				/* nothing else has changed */
	if (gb_past(gb.clock + one, t))
		t = gb.clock + one;
	if (gb_past(fast.until, t))
		leave_at(t);
}

/* ---------------------------------------------------------------- the way into an interrupt */

static int in_memory(uint16_t a) { return (a >= 0xa000 && fast.wr[a >> 12]) || (a >= 0xff80 && a != 0xffff); }
static int stack_is_plain(void) { return in_memory((uint16_t)(CPU.sp - 1)) && in_memory((uint16_t)(CPU.sp - 2)); }
static void store(uint16_t a, uint8_t v)
{
	if (a >= 0xff80)
		gb.high[a & 0xff] = v;
	else
		fast.wr[a >> 12][a] = v;
}
/* dispatch() of machine.c in one piece, if the stack is plain memory. Its first M is over, and everything is done up
 * to there */
static void enter(void)
{
	unsigned n;

	CPU.ime = CPU.ei = 0;
	gb.clock += 3u << per();
	store(--CPU.sp, (uint8_t)(CPU.pc >> 8));
	timers_flags(gb.clock);
	lcd_to(gb.clock);
	n = waiting();					/* one that is more urgent may have come [c8.13] */
	n &= 0u - n;
	gb.iflag &= (uint8_t)~n;
	store(--CPU.sp, (uint8_t)CPU.pc);
	CPU.pc = (uint16_t)(0x40 + 8 * (unsigned)__builtin_ctz(n));
	gb.clock += 1u << per();
}

/* ---------------------------------------------------------------- in steps */

/* An M-cycle of HALT is over, or an instruction that was done with machine.c's cycle(); 1: the run is over */
static ONCE int step_ends(unsigned line, unsigned lcdc)
{
	if (dma_busy())
		dma_meets();
	if (over(line))
		return 1;
	if ((lcdc ^ gb.lcd.lcdc) & 0x80) {
		vram_shuts();
		find_end();
	} else if (gb_past(gb.clock, end_at))
		find_end();
	return 0;
}
static RARE int step(unsigned line)				/* line: where it begins */
{
	const unsigned lcdc = gb.lcd.lcdc;

	timers_to(gb.clock);
	cpu_step();
	timers_at = dma_at = timers_due = gb.clock;
	return step_ends(line, lcdc);
}

/* the clock of the M-cycle in which an interrupt that wakes sets its bit, or one before it */
static uint32_t wakes(void)
{
	const unsigned want = gb.ie & 0x1f;
	uint32_t t = gb.clock + 0x8000;

	if (want & (INT_TIMER | INT_SERIAL | INT_PAD))
		t = sooner(t, timers_due);
	if (want & (INT_VBLANK | INT_STAT))
		t = sooner(t, lcd_next(want));
	return t;
}

/* It sleeps, and something is there that the simple machine has to see: on to the M before the last one in which
 * nothing can happen, and then an M with it */
static RARE int dozes(void)
{
	const unsigned p = per();
	uint32_t t = end_at, n = 0;

	timers_look(gb.clock);
	if (CPU.halted == HALT_SPEED ? CPU.wait < SPEED_WAIT - 1 : CPU.halted != HALT_NEW) {
		if (CPU.halted == HALT_SPEED || CPU.halted == HALT_WAKE)
			t = sooner(t, gb.clock + ((uint32_t)CPU.wait << p));
		if (CPU.halted == HALT_SPEED || CPU.halted == HALT_YES)
			t = waiting() ? gb.clock : sooner(t, wakes());
		if (!gb_past(gb.clock, t))
			n = (t - gb.clock - 1) >> p;
	}
	if (n > 2) {
		n--;
		if (CPU.halted == HALT_SPEED || CPU.halted == HALT_WAKE)
			CPU.wait = (uint16_t)(CPU.wait - n);
		gb.clock += n << p;
		dma_at = gb.clock;				/* it stands still [7.14] */
		timers_to(gb.clock);
		if (dma_busy())					/* but it has OAM for itself meanwhile */
			lcd_step(n << p);
		else
			lcd_to(gb.clock);
	}
	return step(gb.lcd.line);
}

/* HALT, as nearly always: without a DMA */
static int nap(void)
{
	const uint32_t m = 1u << per();
	const unsigned line = gb.lcd.line, lcdc = gb.lcd.lcdc;
	uint32_t t, n = 0;

	if (gb_trace || dma_busy() || (CPU.halted == HALT_NEW ? gb.hdma_due != 0 : CPU.halted != HALT_YES))
		return dozes();
	timers_flags(gb.clock);
	if (CPU.halted == HALT_NEW) {				/* surely nothing in the M that looks [c9.4]? */
		if (waiting() || gb_past(gb.clock + m, wakes()))
			return step(line);
		CPU.halted = HALT_YES;
	}
	if (!waiting()) {
		t = sooner(end_at, wakes());
		if (!gb_past(gb.clock + m, t))
			n = (t - gb.clock - 1) & ~(m - 1);	/* the M-cycles that end before it */
		gb.clock += n;
		if (n) {
			timers_flags(gb.clock);
			lcd_to(gb.clock);
		}
		/* now it can be in each M.  On the CGB one that sleeps sees it in the next M, on the DMG in the middle of
		 * this one, where the timer's is not there yet [c9.10, c9.12] */
		if (!gb.cgb)
			lcd_to(gb.clock + 2);
		if (gb.cgb || !waiting()) {
			gb.clock += m;
			flags_to(gb.clock);
			if (gb_past(gb.clock, end_at) && run_is_over())
				return 1;
			if (!gb.cgb || !waiting())
				return 0;
		}
	}
	if (gb.hdma_due)					/* an HBlank began meanwhile [8.17, O18] */
		return step(gb.lcd.line);
	CPU.halted = HALT_NO;
	if (stale)						/* for the stack */
		pages();
	if (!CPU.ime || gb.hdma_on || !stack_is_plain()) {
		if (gb.cgb)
			return 0;				/* go_on() fetches, or goes into the interrupt */
		gb.clock += m;
		all_to(gb.clock);
		if (CPU.ime)
			dispatch();
		else
			cpu_do(gb_read(CPU.pc++));
		timers_at = dma_at = timers_due = gb.clock;
	} else {
		gb.clock += m;
		flags_to(gb.clock);
		enter();
		flags_to(gb.clock);
	}
	return step_ends(line, lcdc);
}

/* ---------------------------------------------------------------- a run */

/* How many M-cycles has the instruction at pc, at most?  Two in a byte, the even one below */
static unsigned most_cycles(uint16_t pc)
{
	static const uint8_t t[128] = {
		0x31, 0x22, 0x11, 0x12, 0x25, 0x22, 0x11, 0x12, 0x31, 0x22, 0x11, 0x12, 0x23, 0x22, 0x11, 0x12,
		0x33, 0x22, 0x11, 0x12, 0x23, 0x22, 0x11, 0x12, 0x33, 0x22, 0x33, 0x13, 0x23, 0x22, 0x11, 0x12,
		0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12,
		0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x22, 0x22, 0x22, 0x21, 0x11, 0x11, 0x11, 0x12,
		0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12,
		0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12, 0x11, 0x11, 0x11, 0x12,
		0x35, 0x44, 0x46, 0x42, 0x45, 0x44, 0x66, 0x42, 0x35, 0x14, 0x46, 0x42, 0x45, 0x14, 0x16, 0x42,
		0x33, 0x12, 0x41, 0x42, 0x14, 0x14, 0x11, 0x42, 0x33, 0x12, 0x41, 0x42, 0x23, 0x14, 0x11, 0x42,
	};
	const uint8_t *const p = fast.rd[pc >> 12];
	const uint8_t op = p ? p[pc] : gb.high[pc & 0xff];

	return t[op >> 1] >> (op & 1) * 4 & 15;
}

/* The processor is awake, and everything but the timers is done up to gb.clock. Goes on for a while; 1: the run is
 * over */
static int go_on(void)
{
	const uint32_t m = 1u << per();
	const unsigned line = gb.lcd.line;
	int first, alone = 0, due;
	uint32_t until, t, h = 0;

	if (gb.hdma_due == 1 && !dma_steps && !gb_trace) {
		timers_to(gb.clock);
		hblank_block();
		timers_at = dma_at = gb.clock;
	}
	if (gb.dma_at == 160 && !gb.dma_wait)			/* its last byte is copied: in the next M it is over */
		dma_to(gb.clock + m);
	if (dma_steps && !dma_busy())
		dma_steps = 0;
	if (vram_open && gb_past(gb.clock + m, vram_shut))
		vram_shuts();
	if (stale)
		pages();
	until = others();
	if (dma_steps || gb_trace || gb_past(gb.clock + m, until) || !fast_runs(CPU.pc))
		return step(line);
	/* A block for the video memory begins behind the M after the one in which HBlank has lasted for a dot, also in the
	 * middle of an instruction [8.12, 8.13].  Near to that each instruction goes alone; and in steps, if it could still
	 * be on its way then */
	due = gb.hdma_due;
	if (gb.hdma_on) {
		h = lcd_hblank();
		if (due || gb_past(gb.clock + 5 * m, h)) {
			const unsigned n = most_cycles(CPU.pc);

			if (due ? n > 1 : gb_past(gb.clock + (n - 1) * m, h))
				return step(line);
			alone = 1;
		} else
			until = sooner(until, h - 4 * m);
	}

	first = CPU.ei && !CPU.ime;		/* fast_ime() was not called.  The instruction behind EI is done [c8.15] */
	if (first)
		CPU.ime = 1;
	CPU.ei = 0;
	t = interrupts();
	if (first && gb_past(gb.clock + m, t))
		t = gb.clock + m + 1;
	else if (gb_past(gb.clock + m, t)) {			/* it can be in this very M */
		if (alone || !stack_is_plain())
			return step(line);
		gb.clock += m;
		timers_flags(gb.clock);
		lcd_to(gb.clock);
		if (waiting()) {
			enter();
			flags_to(gb.clock);
			return gb_past(gb.clock, end_at) && run_is_over();
		}
		t = interrupts();				/* it was not.  All are an M further than the processor */
		gb.clock -= m;
	}
	until = sooner(until, t);
	planned = 0;
	do {
		gb.clock += m;
		leave_at(alone ? gb.clock + 1 : until);
		cpu_run();
		came();
		gb.clock -= m;
		/* one more alone?  That costs much less than to begin again */
	} while (alone && !(due | first | planned | CPU.halted | CPU.ei | fast.stopped) && !gb_past(gb.clock + m, until) &&
		 fast_runs(CPU.pc) && !gb_past(gb.clock + (most_cycles(CPU.pc) - 1) * m, h));
	if (gb.clock == ei_at) {			/* cpu_run() does nothing in the place where the one behind EI stands */
		CPU.ime = ei_ime;
		CPU.ei = 1;
	}
	if (due)					/* and it had one M */
		gb.hdma_due = 1;
	lcd_to(gb.clock);
	dma_to(gb.clock);
	if (fast.stopped) {
		fast.stopped = 0;
		timers_to(gb.clock);
		cpu_stop();
		timers_due = gb.clock;
	}
	return gb_past(gb.clock, end_at) && run_is_over();
}

void gb_frame(void)
{
	run_begins();
	find_end();
	for (;;) {
		if (!CPU.halted) {
			if (go_on())
				break;
			continue;
		}
		if (CPU.halted != HALT_STOP) {
			if (nap())
				break;
			continue;
		}
		stands_still();				/* that has made a picture, and may have moved the clock */
		timers_at = dma_at = gb.clock;		/* (the picture chip was asked to come with it) */
		break;
	}
	timers_to(gb.clock);
	run_ends();
	lcd_done();
}

/* ---------------------------------------------------------------- begin, and states */

static void begin(void)
{
	timers_at = dma_at = gb.clock;
	timers_due = gb.clock;
	ei_at = gb.clock - 1;
	vram_open = 0;
	stale = 1;
	memset(fast.own, 0, sizeof(fast.own));
	lcd_loaded();
	dma_meets();
}
void gb_power(void)
{
	machine_power();
	look_at_ends();
	begin();
}
void gb_loaded(void)
{
	machine_loaded();
	begin();
}
