/* SPDX-License-Identifier: MIT
 *
 * test/lcd_fast.c: lcd_fast.c with the painter against lcd.c, side by side in one program, on a machine made by chance.
 *
 *   test/lcd_fast.sh builds it from two objects (JUDGE: lcd.c with its names changed), and runs it.  Its options:
 *     -n N      so many pictures (default 3000)      -s SEED    the first of the seeds
 *     -l FILE   a state of run.c -o: its memory and registers are used in half of the cases; as often as you like
 *     -v        which ways were taken how often         -t         what is written and painted, and where that is wrong
 *     -p        lcd.c's code draws in place of the painter
 *
 * The driver is what machine_fast.c is to the fast chip and machine.c to the simple one: M-cycles, accesses, DMA for
 * the sprites, HDMA, switches of the speed, runs.  The simple chip goes dot by dot.  The fast one is asked as rarely as
 * it can be.  Whenever it was asked, all that fast.h promises is compared; in every dot lcd_now, as long as it says that
 * it holds; and what lcd_next(), lcd_hblank() and lcd_open() said is held against what the simple chip does.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef JUDGE
#define gb judge_gb
#define gb_shown judge_shown
#define gb_new judge_new
#define gb_blind judge_blind
#define gb_hblank judge_hblank
#define lcd_power judge_power
#define lcd_step judge_step
#define lcd_read judge_read
#define lcd_write judge_write
#define lcd_fresh judge_fresh
#ifndef LCD
#define LCD "../lcd.c"
#endif
#include LCD
uint16_t *judge_white(void);
uint16_t *judge_white(void) { return &white; }
#else

/* what the painter is asked for is counted on the way */
#define paint counted_paint
#include "../lcd_fast.c"
#undef paint
void paint(unsigned first, unsigned last, int window, unsigned window_line);
static unsigned long paints, painted;
static int trace, plain;

/* -p: in place of the painter: a line by lcd.c's code */
static void plain_line(unsigned y, int window, unsigned window_line)
{
	const lcd_t l = L;
	const __typeof__(now) n = now;
	const uint8_t iflag = gb.iflag, at = gb.dma_at, wait = gb.dma_wait, due = gb.hdma_due;
	const uint8_t byte[2] = { last, last_goes_on };

	L.line = (uint8_t)y;
	L.dot = 4;
	L.wy = 255;
	L.window_on = window != 0;
	L.window_line = window == 2 ? 1 : (uint8_t)window_line;
	L.objects = 0;
	gb.dma_at = 161;
	gb.dma_wait = 0;
	lcd_fresh();
	while (!now.rest)
		simple_step(1);
	L = l;
	now = n;
	last = byte[0];
	last_goes_on = byte[1];
	gb.iflag = iflag;
	gb.dma_at = at;
	gb.dma_wait = wait;
	gb.hdma_due = due;
}
void counted_paint(unsigned first, unsigned last, int window, unsigned window_line)
{
	if (trace)
		printf("  paint %u-%u window %d %u (wx %02x wy %02x scx %02x scy %02x lcdc %02x bgp %02x)\n", first, last, window,
			window_line, gb.lcd.wx, gb.lcd.wy, gb.lcd.scx, gb.lcd.scy, gb.lcd.lcdc, gb.lcd.bgp);
	paints++;
	painted += last - first + 1;
	if (!plain)
		paint(first, last, window, window_line);
	if (trace)
		for (unsigned y = first, x; y <= last; y++) {
			uint16_t is[GB_WIDTH];

			memcpy(is, gb_picture[y], sizeof(is));
			plain_line(y, window, window_line + y - first);
			for (x = 0; x < GB_WIDTH && is[x] == gb_picture[y][x]; x++)
				;
			if (x < GB_WIDTH)
				printf("  the painter is wrong in line %u from dot %u on: %04x, right is %04x\n", y, x, is[x],
					gb_picture[y][x]);
			memcpy(gb_picture[y], is, sizeof(is));
		}
	if (plain)
		for (unsigned y = first; y <= last; y++)
			plain_line(y, window, window_line + y - first);
}

gb_t gb;
extern gb_t judge_gb;
extern struct gb_shown judge_shown;
extern uint8_t judge_new, judge_blind;
void judge_step(unsigned dots), judge_write(uint16_t a, uint8_t v), judge_power(void), judge_fresh(void);
void judge_hblank(void);
uint8_t judge_read(uint16_t a);
uint16_t *judge_white(void);
#define J judge_gb
gb_t judge_gb;
cart_t cart;
static uint8_t rom[0x200];

static uint32_t seed;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static unsigned below(unsigned n) { return (rnd() >> 4) % n; }
static unsigned one_in(unsigned n) { return !below(n); }

static uint32_t first_seed;			/* as -s wants it */
static const char *doing = "";
static unsigned long pictures, steps, lines_all, looks_kept, looks_all;
static struct { unsigned long n, early, sure; } asks[3];	/* lcd_next, lcd_hblank, lcd_open */

static void fail(const char *what, long a, long b)
{
	printf("seed %u, picture %lu, step %lu, %s%s: %s: %ld (%lx), right is %ld (%lx)\n", first_seed, pictures, steps, doing,
		gb_blind ? ", blind" : "", what, a, (unsigned long)a, b, (unsigned long)b);
	printf("  clock %u line %u dot %u, right %u %u; lcdc %02x stat %02x scx %02x scy %02x wy %02x wx %02x lyc %02x\n",
		gb.clock, gb.lcd.line, gb.lcd.dot, J.lcd.line, J.lcd.dot, J.lcd.lcdc, J.lcd.stat, J.lcd.scx, J.lcd.scy, J.lcd.wy,
		J.lcd.wx, J.lcd.lyc);
	printf("  cgb %d fast %d slow %d done %d drawn %d, DMA %d %d, %d objects\n", gb.cgb, J.fast, c.slow, c.done, c.drawn,
		J.dma_wait, J.dma_at, J.lcd.objects);
	exit(1);
}
#define SAME(what, a, b) do { const long x_ = (long)(a), y_ = (long)(b); if (x_ != y_) fail(what, x_, y_); } while (0)

/* ---------------------------------------------------------------- HDMA, as in machine.c; only the asking for it */

static void asks_for(gb_t *g)
{
	if (g->hdma_on && !g->hdma_due)
		g->hdma_due = g->lcd.lcdc & 0x80 ? 2 : 1;
}
static uint32_t judge_called;
static int judge_calls;
void gb_hblank(void) { asks_for(&gb); }
void judge_hblank(void)
{
	asks_for(&J);
	if (J.lcd.lcdc & 0x80) {
		judge_called = J.clock;
		judge_calls = 1;
	}
}

/* ---------------------------------------------------------------- what was said, against what comes */

static uint32_t said[3];		/* no earlier than this */
static int holds[3];
static unsigned want;

static void comes(unsigned i)
{
	static const char *const what[3] = { "lcd_next() is too late", "lcd_hblank() is too late",
		"lcd_open() is too late" };

	if (!holds[i])
		return;
	if (!gb_past(J.clock, said[i]))
		fail(what[i], (long)said[i], (long)J.clock);
	asks[i].sure += J.clock - said[i] < 4;
	asks[i].early += J.clock - said[i];
	holds[i] = 0;
}

static int lazy;			/* the fast chip is not told of each M-cycle, and the DMA in gb is as it was */
static int in_dma(const gb_t *g) { return g->dma_wait || g->dma_at <= 160; }

/* machine_fast.c's dma_to(): it was alone with OAM meanwhile */
static void dma_comes(void)
{
	if (!lazy || !in_dma(&gb))
		return;
	memcpy(gb.oam, J.oam, 160);
	gb.dma_at = J.dma_at;
	gb.dma_wait = J.dma_wait;
	gb.dma_from = J.dma_from;
}
/* and dma_meets() */
static void dma_meets(void)
{
	dma_comes();
	lazy = !in_dma(&J) || lcd_dma();
	if (trace)
		printf("%u.%u: DMA %u %u, lazy %d\n", J.lcd.line, J.lcd.dot, J.dma_wait, J.dma_at, lazy);
}

static void all_same(void)
{
	const lcd_t *a = &gb.lcd, *b = &J.lcd;

	SAME("line", a->line, b->line);
	SAME("dot", a->dot, b->dot);
	SAME("IF", gb.iflag, J.iflag);
	if (!c.slow) {			/* the rest is found out when somebody asks for it */
		tell();
		settle();
	}
	SAME("LY", a->ly, b->ly);
	SAME("mode", a->mode, b->mode);
	SAME("same", a->same, b->same);
	SAME("level", a->level, b->level);
	SAME("first", a->first, b->first);
	SAME("window_on", a->window_on, b->window_on);
	if (b->mode != 3)
		SAME("window_line", a->window_line, b->window_line);
	SAME("lcdc", a->lcdc, b->lcdc);
	SAME("stat", a->stat, b->stat);
	SAME("lyc", a->lyc, b->lyc);
	SAME("other registers", memcmp(&a->scy, &b->scy, 2) || memcmp(&a->bgp, &b->bgp, 9), 0);
	SAME("palettes", memcmp(a->bgp_ram, b->bgp_ram, 128), 0);
	SAME("gb_hblank()", gb.hdma_due, J.hdma_due);
	SAME("video memory", memcmp(gb.vram, J.vram, sizeof(gb.vram)), 0);
	if (!lazy || !in_dma(&gb))
		SAME("OAM", memcmp(gb.oam, J.oam, sizeof(gb.oam)), 0);
}

/* ---------------------------------------------------------------- time */


static void dma_goes(gb_t *g)
{
	if (g->dma_at <= 160)
		g->dma_at++;
	if (g->dma_wait && !--g->dma_wait) {
		g->dma_from = g->dma;
		g->dma_at = 1;
	}
	if (g->dma_at <= 160)
		g->oam[g->dma_at - 1] = g->dma_bus = g->wram[(unsigned)(g->dma_from & 15) << 8 | (g->dma_at - 1u)];
}

/* the judge goes on by a dot, or writes; and is looked at */
static void after(uint8_t iflag)
{
	if (J.iflag & ~iflag & want)
		comes(0);
	if (judge_calls) {
		judge_calls = 0;
		comes(1);
	}
	looks_all++;
	if (!gb_past(J.clock, lcd_now.until)) {
		looks_kept++;
		if (lcd_now.stat != judge_read(0xff41))
			fail("lcd_now.stat", lcd_now.stat, judge_read(0xff41));
		if (lcd_now.ly != judge_read(0xff44))
			fail("lcd_now.ly", lcd_now.ly, judge_read(0xff44));
	}
	if (holds[2] && !gb_past(J.clock, said[2])) {		/* then both would be open */
		const uint8_t old = J.vram[0], off = J.vram[0x2000], v = (uint8_t)(old + 1);

		judge_write(0x8000, v);
		if (judge_read(0x8000) != v)
			fail("lcd_open()", (long)said[2], (long)J.clock);
		J.vram[0] = old;
		J.vram[0x2000] = off;
	}
}
static void judge_goes(unsigned dots)
{
	while (dots--) {
		const uint8_t iflag = J.iflag;

		J.clock++;
		judge_step(1);
		after(iflag);
	}
}

/* an M-cycle; a: 0, or a write to FF40-FF4B that takes its place */
static void fast_writes(uint16_t a, uint8_t v);
static unsigned dma_late;
static void cycle_of(unsigned dots, uint16_t a, uint8_t v)
{
	steps++;
	if (a) {
		J.clock += dots;
		gb.clock = J.clock;
		if (trace)
			printf("%u.%u: %04x = %02x\n", J.lcd.line, J.lcd.dot, a, v);
		fast_writes(a, v);
		judge_write(a, v);
		holds[0] = holds[1] = 0;
		judge_calls = 0;
		after(J.iflag);
	} else {
		judge_goes(dots);
		if (!lazy) {
			gb.clock += dots / 2;
			lcd_step(dots / 2);
			gb.clock += dots - dots / 2;
			lcd_step(dots - dots / 2);
		} else
			gb.clock += dots;
	}
	if (in_dma(&J)) {
		dma_goes(&J);
		if (!lazy) {
			dma_goes(&gb);
			if (gb.dma_at == 160 && !gb.dma_wait && one_in(2))	/* machine_fast.c is as early */
				gb.dma_at = 161;
		}
	}
	/* the machine comes at its end, but not in the middle of an instruction */
	if (lazy && in_dma(&gb) && !in_dma(&J) && ++dma_late > 5)
		dma_comes();
}
static void fast_writes(uint16_t a, uint8_t v)
{
	if (one_in(2))
		lcd_to(gb.clock - gb_dots());
	lcd_write(a, v);
}
static void cycle(void) { cycle_of(gb_dots(), 0, 0); }

/* the fast chip comes along, and is asked when something is going to come */
static void when(void)
{
	want = 1 + below(3);
	said[0] = lcd_next(want);
	said[1] = lcd_hblank();
	if (!lazy && in_dma(&J))		/* then the machine goes in steps, and does not ask */
		return;
	if (gb_past(gb.clock, said[0]))		/* the machine would never go on */
		fail("lcd_next() says now", (long)said[0], (long)gb.clock);
	holds[0] = holds[1] = 1;
	asks[0].n++;
	asks[1].n++;
}
static void ask(void)
{
	lcd_to(gb.clock);
	all_same();
	when();
}

/* ---------------------------------------------------------------- what a program does */

static uint8_t taste[16];		/* values this case likes, for FF40-FF4F */
static unsigned style;

static uint8_t value_for(unsigned r)
{
	static const uint8_t wxs[] = { 0, 0, 1, 3, 6, 7, 8, 15, 23, 87, 158, 163, 164, 165, 166, 166, 167, 168, 255 };

	if (one_in(3))
		return taste[r];
	switch (r) {
	case 0: return (uint8_t)((rnd() & 0x7f) | (one_in(12) ? 0 : 0x80));
	case 1: return one_in(3) ? 0 : one_in(2) ? (uint8_t)(8 << below(4)) : (uint8_t)rnd();
	case 2: case 3: return one_in(2) ? (uint8_t)(taste[r] + below(9)) : (uint8_t)rnd();
	case 5: return one_in(4) ? (uint8_t)(J.lcd.line + 1) : one_in(2) ? (uint8_t)below(154) : (uint8_t)(143 + below(13));
	case 10: return one_in(3) ? (uint8_t)(J.lcd.line + below(3)) : (uint8_t)below(150);
	case 11: return one_in(2) ? wxs[below(sizeof(wxs))] : (uint8_t)below(170);
	default: return (uint8_t)rnd();
	}
}

/* wait: so that what follows meets the places where much happens */
static void wait(void)
{
	static const uint16_t near[] = { 0, 3, 7, 11, 79, 83, 87, 91, 95, 99, 103, 107, 119, 159, 239, 247, 251, 255, 259, 263,
		267, 275, 300, 360, 443, 447, 451, 455 };
	unsigned n;

	switch (below(8)) {
	case 0: case 1: n = below(6); break;
	case 2: n = below(60); break;
	case 3: n = 114 * below(8) / (gb.fast ? 1 : 2); break;
	case 4: n = below(one_in(4) ? 20000 : 400); break;
	default: {
		const unsigned to = near[below(sizeof(near) / 2)] + below(4), from = J.lcd.dot;

		n = ((to + DOTS_LINE - from) % DOTS_LINE + (one_in(4) ? DOTS_LINE * below(20) : 0)) / gb_dots();
		break;
	}
	}
	while (n--)
		cycle();
}

static int for_dma(uint16_t a)						/* machine.c asks nobody then */
{
	if (a < 0xfe00 || a >= 0xff00)
		return 0;
	dma_comes();
	return in_dma(&J);
}
static void write_to(uint16_t a, uint8_t v)
{
	if (for_dma(a))
		return;
	if (a >= 0xff40 && a < 0xff4c) {
		const uint8_t lcdc = J.lcd.lcdc;

		cycle_of(gb_dots(), a, v);
		if ((lcdc ^ J.lcd.lcdc) & 0x80)
			dma_meets();
		if (a == 0xff40 || one_in(4))
			holds[2] = 0;
	} else {
		cycle();
		lcd_write(a, v);
		judge_write(a, v);
		if (a < 0xff00 && a >= 0xfe00)
			holds[0] = holds[1] = 0;
		if (a == 0xff4f)
			holds[2] = 0;
		judge_calls = 0;
	}
	after(J.iflag);
}
static void read_of(uint16_t a)
{
	if (for_dma(a))
		return;
	cycle();
	SAME(a < 0xa000 ? "a read of video memory" : a < 0xff00 ? "a read of OAM" : "a read of a register",
		lcd_read(a), judge_read(a));
}

static uint16_t some_vram(void) { return (uint16_t)(0x8000 | (one_in(3) ? 0x1800 | below(0x800) : below(0x2000))); }

static void dma(void)
{
	lcd_to(gb.clock);
	cycle();
	lcd_to(gb.clock);
	dma_comes();
	gb.dma = J.dma = (uint8_t)rnd();
	gb.dma_wait = J.dma_wait = 2;
	holds[0] = holds[1] = 0;
	dma_late = below(6);
	if (one_in(8))
		lazy = 0;
	else
		dma_meets();
	if (lazy && one_in(2))		/* to where it is over, and the picture is not yet there */
		while (in_dma(&J))
			cycle();
}
static void back_to_lazy(void)
{
	if (!lazy && one_in(3)) {
		lcd_to(gb.clock);
		dma_meets();
	}
}

/* HALT in the middle of a DMA: it stands still, but OAM is its own */
static void halts(void)
{
	const unsigned n = (1 + below(one_in(4) ? 9000 : 300)) * gb_dots();

	lcd_to(gb.clock);
	if (!in_dma(&J))
		return;
	while (J.dma_wait)		/* it begins before the processor sleeps */
		cycle();
	lcd_to(gb.clock);
	dma_comes();
	lazy = 0;
	judge_goes(n);
	gb.clock += n;
	lcd_step(n);
}

static void speed(void)
{
	if (one_in(3))
		write_to(0xff41, 8);
	if (one_in(2))
		/* the first dots of mode 0 are not the same in both */
		while (J.lcd.mode == (J.lcd.line < LINES_SHOWN ? 3 : 1) || J.lcd.mode == 2)
			cycle();
	lcd_to(gb.clock);
	dma_comes();
	if (one_in(2))				/* so that one more is seen */
		gb.iflag = J.iflag = 0;
	gb.fast ^= 1;
	J.fast ^= 1;
	holds[0] = holds[1] = 0;
	if (one_in(3))				/* when will it wake? */
		when();
	lazy = 0;
	cycle_of(gb.fast ? 2 : 3, 0, 0);
	if (one_in(2))
		dma_meets();
}

/* many games begin it so late in the vertical blank that it is still there in line 0; or in the search of another one */
static void dma_at_begin(void)
{
	const int line = J.lcd.line, to_top = (LINES - line) * DOTS_LINE - J.lcd.dot, to_line = DOTS_LINE - J.lcd.dot;
	int n = line >= LINES_SHOWN ? to_top - 640 + (int)below(700) : to_line - 50 + (int)below(100);

	for (; n > 0; n -= gb_dots())
		cycle();
	dma();
}

/* it is over in the last dots of a line, and the machine, which comes some M-cycles later, writes in the next one */
static void dma_at_end(void)
{
	const int long_it_is = 162 * gb_dots(), at = (DOTS_LINE - (int)below(28) + 2 * DOTS_LINE - long_it_is) % DOTS_LINE;

	for (unsigned i = 0; i < 500 && (J.lcd.dot > at || J.lcd.dot + (int)gb_dots() <= at); i++)
		cycle();
	lcd_to(gb.clock);
	dma_comes();
	gb.dma = J.dma = (uint8_t)rnd();
	gb.dma_wait = J.dma_wait = 2;
	holds[0] = holds[1] = 0;
	dma_late = 0;
	dma_meets();
	while (in_dma(&J))
		cycle();
	while (J.lcd.dot > 400 && J.lcd.dot < DOTS_LINE)
		cycle();
	for (unsigned i = below(4); i; i--)
		cycle();
	write_to(0xff40, J.lcd.lcdc ^ (one_in(2) ? 4 : 2));
}

/* a line without objects for it, and a write while that is drawn: when does its HBlank begin? */
static void dma_and_write(void)
{
	if (J.lcd.line >= 142 || in_dma(&J))
		return;
	write_to(0xff41, 8);
	for (unsigned i = 0; i < 500 && (J.lcd.mode || J.lcd.dot < 200); i++)
		cycle();
	dma();
	for (unsigned i = 0; i < 500 && J.lcd.mode != 3; i++)
		cycle();
	for (unsigned i = below(30); i; i--)
		cycle();
	write_to((uint16_t)(0xff42 + 5 * below(2)), (uint8_t)rnd());
	for (unsigned i = 0; i < 120; i++) {
		cycle();
		ask();
	}
}

/* CGB: LCDC bit 4 while tiles are fetched [11.9], in some lines that follow each other or nearly so */
static void other_tiles(void)
{
	for (unsigned k = below(4); k < 4 && J.lcd.lcdc & 0x80; k++) {
		const unsigned at = 84 + below(one_in(2) ? 24 : 170);

		for (unsigned i = 0; i < 500 && (J.lcd.dot + gb_dots() <= at || J.lcd.dot > at); i++)
			cycle();
		write_to(0xff40, J.lcd.lcdc ^ 0x10);
		if (one_in(2))
			write_to(0xff40, J.lcd.lcdc ^ 0x10);
		for (unsigned i = DOTS_LINE / gb_dots() * below(3); i; i--)
			cycle();
	}
}

static void copy_block(void)		/* as HDMA does: a byte in each dot or two */
{
	uint16_t a = some_vram() & 0xfff0;

	for (unsigned i = 0; i < 16; i++) {
		const uint8_t v = one_in(2) ? J.vram[J.lcd.vbk << 13 | ((a + i) & 0x1fff)] : (uint8_t)rnd();

		if (gb.fast || !(i & 1))
			cycle();
		lcd_write((uint16_t)(0x8000 | ((a + i) & 0x1fff)), v);
		judge_write((uint16_t)(0x8000 | ((a + i) & 0x1fff)), v);
		after(J.iflag);
	}
	gb.hdma_due = J.hdma_due = 0;
}

static void open_memory(void)
{
	lcd_to(gb.clock);
	said[2] = lcd_open();
	holds[2] = said[2] != gb.clock;
	asks[2].n++;
	asks[2].sure += holds[2];
}

/* the interrupts are served: only then it is seen when the next one comes */
static void serves(void)
{
	lcd_to(gb.clock);
	SAME("IF", gb.iflag, J.iflag);
	gb.iflag = J.iflag = one_in(8) ? 2 : 0;
	holds[0] = 0;
}

/* the LCD goes on, and the first lines are quiet, but for a source of the interrupt */
static void switched_on(void)
{
	write_to(0xff40, (uint8_t)(taste[0] & 0x7f));
	for (unsigned i = below(300); i; i--)
		cycle();
	if (one_in(2))
		write_to(0xff41, (uint8_t)(8 << below(4)));
	if (one_in(2))
		write_to(0xff43, (uint8_t)below(8));
	write_to(0xff40, (uint8_t)(taste[0] & (one_in(2) ? 0xdd : 0xff)));
	for (unsigned k = below(6); k; k--) {
		for (unsigned i = below(150); i; i--)
			cycle();
		serves();
	}
}

/* DMG: the window was seen, and is then switched off where it is one pixel too many [9.16]; with objects near to it */
static void one_pixel(void)
{
	const unsigned wx = ((7u - J.lcd.scx) & 7) + 8 * below(20);

	if (gb.cgb || !J.lcd.window_line || J.lcd.line >= 130)
		return;
	while (J.lcd.mode)
		cycle();
	write_to(0xff4b, (uint8_t)wx);
	write_to(0xff40, (uint8_t)((J.lcd.lcdc & ~0x20) | 2));
	for (unsigned i = 0; i < 3 && !J.lcd.mode; i++) {
		const unsigned o = 0xfe00 + 4 * below(40);

		write_to((uint16_t)(o + 1), (uint8_t)(wx + below(20)));
		write_to((uint16_t)o, (uint8_t)(J.lcd.line + 17 - below(4)));
	}
	for (unsigned i = below(600); i; i--)
		cycle();
}

/* WY becomes this line, or the next one, when the line is over or nearly so */
static void late_wy(void)
{
	int ends = 0;

	if (J.lcd.line >= LINES_SHOWN) {
		write_to(0xff4a, (uint8_t)below(LINES_SHOWN));
		return;
	}
	if (J.lcd.window_on || J.lcd.line >= 140)
		return;
	write_to(0xff4a, 200);
	write_to(0xff4b, (uint8_t)below(160));
	write_to(0xff40, J.lcd.lcdc | 0x20);
	if (one_in(2)) {			/* or in the very M-cycle in which mode 0 begins: in the last line it was at ends */
		for (unsigned i = 0; i < 500 && J.lcd.mode != 3; i++)
			cycle();
		for (unsigned i = 0; i < 500 && J.lcd.mode == 3; i++)
			cycle();
		ends = J.lcd.dot + 1 - (int)below(8);
		while (J.lcd.dot >= 200)
			cycle();
		for (unsigned i = 0; i < 500 && J.lcd.dot + (int)gb_dots() < ends; i++)
			cycle();
		write_to(0xff4a, J.lcd.line);
		for (unsigned i = below(3); i; i--)
			cycle();
		return;
	}
	for (unsigned i = (DOTS_LINE - J.lcd.dot) / gb_dots() + 1 - below(one_in(2) ? 4 : 60); i && i < 500; i--)
		cycle();
	write_to(0xff4a, (uint8_t)(J.lcd.line + below(2)));
	for (unsigned i = below(600); i; i--)
		cycle();
}

/* sources of the interrupt that follow one another without a gap, looked at in the first dots of a line */
static void no_gap(void)
{
	for (unsigned k = 1 + below(5); k && J.lcd.lcdc & 0x80; k--) {
		write_to(0xff45, (uint8_t)(J.lcd.line + below(2)));
		for (unsigned i = (DOTS_LINE - J.lcd.dot) / gb_dots() + below(3); i > 1; i--)
			cycle();
		write_to(0xff41, (uint8_t)(8 << below(4) | 8 << below(4)));
		serves();
		for (unsigned i = below(8); i; i--)
			cycle();
		lcd_to(gb.clock);
		all_same();
	}
}

/* in each line, or some of them, something is written at about the same dot: what raster effects do */
static void effect(void)
{
	static const uint16_t dots[] = { 12, 40, 60, 75, 80, 86, 90, 100, 150, 250, 258, 262, 270, 300, 400, 440, 450 };
	const unsigned r = (const uint8_t[]){ 2, 3, 3, 7, 0, 8, 11, 10, 9, 1, 5 }[below(11)];
	const unsigned at = dots[below(17)] + below(8);
	const unsigned lines = below(40), each = 1 + below(3);

	for (unsigned i = 0; i < lines && J.lcd.lcdc & 0x80; i++) {
		unsigned n = ((at + DOTS_LINE - J.lcd.dot) % DOTS_LINE + DOTS_LINE * (each - 1)) / gb_dots();

		while (n--)
			cycle();
		write_to((uint16_t)(0xff40 | r), value_for(r));
		if (one_in(6))
			write_to((uint16_t)(0xff40 | r), value_for(r));
		if (one_in(3))
			serves();
	}
}

static void polls(void)
{
	const uint16_t a = one_in(2) ? 0xff41 : 0xff44;
	const uint8_t mask = a == 0xff41 ? 3 : 0xff, v = a == 0xff41 ? (uint8_t)below(4) : (uint8_t)below(154);

	for (unsigned i = 0; i < 3000; i++) {
		const unsigned t = below(3);

		cycle();
		if (gb_past(gb.clock, lcd_now.until))
			SAME("a read in a loop", lcd_read(a), judge_read(a));
		if ((judge_read(a) & mask) == v)
			return;
		for (unsigned k = 0; k < t; k++)
			cycle();
	}
}

static void sleeps(void)		/* up to what comes, as the machine does it */
{
	if (!lazy)
		return;
	ask();
	const uint32_t t = said[0];

	while (!gb_past(gb.clock, t) && !gb_past(gb.clock, said[1]))
		cycle();
	if (one_in(2))
		serves();
	ask();
}

/* Pictures that are nearly the same, as in games: so the painter keeps what it has, if nobody says that something is
 * new.  SCX is another one in line still_at, always the same way; what changes is written in the vertical blank; and now
 * and then that line goes dot by dot, though nothing comes of it */
static int still_at, still_scx;
static void still(void)
{
	const int n = J.lcd.line;

	if (!(J.lcd.lcdc & 0x80))
		write_to(0xff40, J.lcd.lcdc | 0x80);
	else if (n >= LINES_SHOWN && one_in(60)) {
		const unsigned old = gb.cgb ? below(4) : below(3);

		if (!old)
			write_to(some_vram(), (uint8_t)rnd());
		else if (old == 1)
			write_to((uint16_t)(0xfe00 | below(0xa0)), (uint8_t)below(170));
		else if (old == 2)
			write_to((uint16_t)(0x8000 | below(0x1000)), (uint8_t)rnd());
		else
			write_to((uint16_t)(0xff69 + 2 * below(2)), (uint8_t)rnd());
	} else if (J.lcd.mode == 0 && (n == still_at - 1 || n == still_at)) {
		const uint8_t scx = (uint8_t)(still_scx + (n == still_at - 1 ? 9 : 0));

		if (J.lcd.scx != scx)
			write_to(0xff43, scx);
	} else if (J.lcd.mode == 3 && n == still_at && one_in(200)) {
		const uint8_t bgp = J.lcd.bgp, wy = J.lcd.scy;

		write_to(0xff47, (uint8_t)~bgp);
		write_to(0xff42, (uint8_t)~wy);
		write_to(0xff47, bgp);
		write_to(0xff42, wy);
	}
	cycle();
}

static void piece(void)
{
	back_to_lazy();
	switch (below(style & 1 ? 24 : 19)) {
	case 0: case 1: case 2: case 3: wait(); break;
	case 4: case 5: case 19: case 20: {
		const unsigned r = (const uint8_t[]){ 0, 1, 2, 3, 5, 7, 8, 9, 10, 11, 4, 0 }[below(12)];

		write_to((uint16_t)(0xff40 | r), value_for(r));
		break;
	}
	case 6: {
		const unsigned r = (const uint8_t[]){ 0, 1, 1, 1, 2, 3, 4, 4, 4, 5, 7, 8, 9, 10, 11 }[below(15)];

		read_of((uint16_t)(0xff40 | r));
		break;
	}
	case 7:
		for (unsigned i = below(12); i; i--)
			write_to(some_vram(), one_in(3) ? 0 : (uint8_t)rnd());
		break;
	case 8: read_of(one_in(2) ? some_vram() : (uint16_t)(0xfe00 | below(256))); break;
	case 9:
		for (unsigned i = 1 + below(5); i; i--)
			write_to((uint16_t)(0xfe00 | below(0xa0)), (uint8_t)below(170));
		break;
	case 10: ask(); break;
	case 11: sleeps(); break;
	case 12: if (gb.cgb) write_to((uint16_t)(0xff68 | below(4)), (uint8_t)rnd()); break;
	case 13:
		if (gb.cgb && one_in(4))
			other_tiles();
		else if (gb.cgb)
			write_to(one_in(3) ? 0xff6c : 0xff4f, (uint8_t)rnd());
		else if (one_in(2))
			one_pixel();
		break;
	case 14: polls(); break;
	case 15:
		if (one_in(4) && !in_dma(&J))
			dma_at_end();
		else if (one_in(4))
			dma_and_write();
		else if (in_dma(&J))
			halts();
		if (one_in(4))
			dma_at_begin();
		else if (one_in(3))
			dma();
		if (gb.cgb && one_in(4)) {
			for (unsigned i = below(50); i; i--)
				cycle();
			speed();
		}
		break;
	case 16: if (gb.cgb) copy_block(); break;
	case 17:
		open_memory();
		if (holds[2])
			for (unsigned i = below(8); i; i--) {
				cycle();
				if (gb_past(gb.clock, said[2]))
					break;
				const unsigned p = J.lcd.vbk << 13 | below(0x2000);

				SAME("plain video memory", gb.vram[p], J.vram[p]);
				gb.vram[p] = J.vram[p] = (uint8_t)rnd();
			}
		break;
	case 18: if (style & 2) effect(); break;
	case 21:
		for (unsigned i = gb.cgb ? below(4) : 0; i; i--)
			speed();
		break;
	case 22:
		if (one_in(3))
			serves();
		if (one_in(3))
			switched_on();
		if (one_in(3))
			no_gap();
		if (one_in(3))
			late_wy();
		break;
	case 23:
		if (gb.cgb) {
			lcd_to(gb.clock);
			if (one_in(2))
				gb.hdma_on = J.hdma_on = (uint8_t)below(2);
			SAME("gb_hblank()", gb.hdma_due, J.hdma_due);
			gb.hdma_due = J.hdma_due = 0;
			holds[1] = 0;
		}
		break;
	}
}

/* ---------------------------------------------------------------- pictures and runs */

static void picture_same(void)
{
	SAME("gb_new", gb_new, judge_new);
	if (gb_blind)
		return;
	for (unsigned y = 0; y < GB_HEIGHT; y++)
		for (unsigned x = 0; x < GB_WIDTH; x++)
			if (gb_picture[y][x] != judge_shown.dots[y][x]) {
				printf("dot %u of line %u: ", x, y);
				fail("the picture", gb_picture[y][x], judge_shown.dots[y][x]);
			}
}

static void run_over(void)
{
	lcd_to(gb.clock);
	dma_comes();
	if (gb.cpu.halted == HALT_STOP)
		for (unsigned i = 0; i < GB_HEIGHT; i++)
			for (unsigned k = 0; k < GB_WIDTH; k++)
				gb_picture[i][k] = judge_shown.dots[i][k] = gb.cgb ? 0 : lcd_grey[0];
	lcd_done();
	gb_new |= gb.cpu.halted == HALT_STOP;
	judge_new |= gb.cpu.halted == HALT_STOP;
	all_same();
	if (J.lcd.mode != 3) {
		SAME("what the search has found", memcmp(&gb.lcd, &J.lcd, sizeof(lcd_t)), 0);
		picture_same();
		SAME("all of it is white", white, *judge_white());
	}
	gb_new = judge_new = 0;
}

static gb_t *states[64];
static unsigned nstates;

static void memory(void)
{
	const int plain = one_in(3);

	if (nstates && one_in(2)) {
		const gb_t *s = states[below(nstates)];

		memcpy(J.vram, s->vram, sizeof(J.vram));
		memcpy(J.oam, s->oam, sizeof(J.oam));
		memcpy(J.wram, s->wram, 0x1000);
		memcpy(J.lcd.bgp_ram, s->lcd.bgp_ram, 128);
		J.lcd.lcdc = s->lcd.lcdc | 0x80, J.lcd.bgp = s->lcd.bgp, J.lcd.obp[0] = s->lcd.obp[0], J.lcd.obp[1] = s->lcd.obp[1];
		J.lcd.wx = s->lcd.wx, J.lcd.wy = s->lcd.wy, J.lcd.scx = s->lcd.scx, J.lcd.scy = s->lcd.scy, J.lcd.lyc = s->lcd.lyc;
		J.lcd.stat = s->lcd.stat;
		J.cgb = cart.cgb = s->cgb;
		return;
	}
	for (unsigned i = 0; i < sizeof(J.vram); i++)
		J.vram[i] = plain && i >= 0x1800 && one_in(2) ? 0 : (uint8_t)rnd();
	for (unsigned i = 0; i < 40; i++) {
		const unsigned near = below(3), base = below(160);
		uint8_t *o = (one_in(2) ? J.oam : J.wram) + 4 * i;

		for (unsigned k = 0; k < 17; k++, o = J.wram + (k << 8) % 0xf00 + 4 * i) {
			o[0] = (uint8_t)(near ? base + below(20) : below(176));
			o[1] = (uint8_t)(one_in(3) ? 8 * below(22) : below(180));
			o[2] = (uint8_t)rnd();
			o[3] = (uint8_t)rnd();
		}
		memcpy(J.oam + 4 * i, J.wram + 4 * i, 4);
	}
	for (unsigned i = 0; i < 64; i++)
		J.lcd.bgp_ram[i] = (uint8_t)rnd(), J.lcd.obp_ram[i] = (uint8_t)rnd();
}

/* the judge's state goes to the fast chip, and both begin from it as gb_loaded() lets them */
static void load(void)
{
	memcpy(&gb, &J, sizeof(gb));
	judge_fresh();
	lcd_loaded();
	memcpy(&gb_shown, &judge_shown, sizeof(gb_shown));
	white = *judge_white();
	holds[0] = holds[1] = holds[2] = 0;
	judge_calls = 0;
	lazy = 0;
	dma_meets();
}

static void one_case(uint32_t s, unsigned most)
{
	first_seed = s;
	seed = s * 2654435761u | 1;
	for (unsigned i = 0; i < 8; i++)
		rnd();
	memset(&J, 0, sizeof(J));
	J.cgb = cart.cgb = (uint8_t)below(2);
	memory();
	rom[0x143] = J.cgb && !one_in(12) ? 0x80 : 0;		/* 0 on a CGB: a game for the DMG */
	{
		const lcd_t l = J.lcd;

		judge_power();
		memcpy(J.lcd.bgp_ram, l.bgp_ram, 128);
		if (l.lcdc) {
			J.lcd.scy = l.scy, J.lcd.scx = l.scx, J.lcd.wx = l.wx, J.lcd.wy = l.wy, J.lcd.lcdc = l.lcdc;
			J.lcd.bgp = l.bgp, J.lcd.obp[0] = l.obp[0], J.lcd.obp[1] = l.obp[1];
			judge_write(0xff45, 1);			/* STAT knows of these two */
			judge_write(0xff41, l.stat);
		}
	}
	J.dma_at = 161;
	J.clock = rnd();
	style = rnd();
	for (unsigned i = 0; i < 16; i++)
		taste[i] = (uint8_t)rnd();
	taste[0] |= 0x80;
	if (one_in(2))
		taste[1] = 0x40;
	gb_blind = judge_blind = 0;
	unsigned quiet = 0;

	load();
	for (unsigned p = 0; p < most; p++) {
		const uint32_t from = J.clock;
		const unsigned often = 1 + below(6);

		if (one_in(8)) {
			quiet = 3 + below(5);
			still_at = 1 + (int)below(LINES_SHOWN - 2);
			still_scx = (int)below(256);
			lcd_to(gb.clock);
			dma_meets();
		} else if (quiet)
			quiet--;

		/* to the begin of the vertical blank, as a run of the machine */
		for (unsigned line = J.lcd.line;;) {
			const unsigned was = line;

			if (quiet)
				still();
			else if (one_in(often))
				piece();
			else
				wait();
			if (one_in(quiet ? 3000 : 3)) {
				lcd_to(gb.clock);
				all_same();
			}
			line = J.lcd.line;
			if (was != line)
				lines_all++;
			if (was != line && line >= LINES_SHOWN && was < LINES_SHOWN && (J.lcd.dot >= 4 || line > LINES_SHOWN))
				break;
			if (J.clock - from > 3 * DOTS_FRAME)
				break;
		}
		pictures++;
		doing = "the end of a run";
		const int stops = one_in(30) && (J.lcd.dot < 80 || J.lcd.line >= LINES_SHOWN);

		if (one_in(12) && J.lcd.lcdc & 0x80)		/* the last that happens in it */
			write_to(0xff40, J.lcd.lcdc & 0x7f);
		if (one_in(4) && !(J.lcd.lcdc & 0x80)) {
			write_to(0xff4a, (uint8_t)below(2));
			write_to(0xff40, J.lcd.lcdc | 0x80);
		}
		gb.cpu.halted = J.cpu.halted = stops ? HALT_STOP : 0;
		if (J.lcd.line >= LINES_SHOWN || !(J.lcd.lcdc & 0x80) || (J.lcd.dot < 80 && J.lcd.first) || stops) {
			run_over();
			if (J.lcd.line >= LINES_SHOWN || J.lcd.first || !(J.lcd.lcdc & 0x80))
				gb_blind = judge_blind = one_in(6);
		}
		gb.cpu.halted = J.cpu.halted = 0;
		if (one_in(8) && (J.lcd.mode != 3 && (J.lcd.line >= LINES_SHOWN || J.lcd.dot < 80)))
			load();
		doing = "";
	}
}

int main(int argc, char **argv)
{
	unsigned n = 3000, from = 1, verbose = 0;

	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v"))
			verbose = 1;
		else if (!strcmp(argv[i], "-t"))
			trace = 1;
		else if (!strcmp(argv[i], "-p"))
			plain = 1;
		else if (i + 1 < argc && !strcmp(argv[i], "-n"))
			n = (unsigned)atoi(argv[++i]);
		else if (i + 1 < argc && !strcmp(argv[i], "-s"))
			from = (unsigned)atoi(argv[++i]);
		else if (i + 1 < argc && !strcmp(argv[i], "-l") && nstates < 64) {
			FILE *f = fopen(argv[++i], "rb");

			states[nstates] = malloc(sizeof(gb_t));
			if (!f || fread(states[nstates], sizeof(gb_t), 1, f) != 1)
				return printf("%s: no state\n", argv[i]), 2;
			nstates++;
			fclose(f);
		} else
			return printf("%s?\n", argv[i]), 2;
	}
	cart.rom = rom;
	for (uint32_t s = from; pictures < n; s++)
		one_case(s, 6);
	if (verbose) {
		printf("%lu M-cycles, %lu calls of paint(), %.1f lines each; lcd_now held in %.1f %% of the dots\n", steps, paints,
			(double)painted / (double)(paints + !paints), 100.0 * (double)looks_kept / (double)looks_all);
		for (unsigned i = 0; i < 2; i++)
			printf("%s: asked %lu times, right to the M-cycle %lu, too early by %lu dots in all\n",
				i ? "lcd_hblank()" : "lcd_next()", asks[i].n, asks[i].sure, asks[i].early);
		printf("lcd_open(): asked %lu times, yes %lu\n", asks[2].n, asks[2].sure);
	}
	printf("lcd_fast: %lu pictures the same\n", pictures);
	return 0;
}
#endif
