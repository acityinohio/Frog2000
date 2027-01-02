/* SPDX-License-Identifier: MIT
 *
 * test/ppu.c: checks ../ppu.c and ../colours.c without the other parts.
 *
 *   ppu [NUMBER]	so many random pictures and random programs of each kind (12).  Returns 1 if something is wrong.
 *
 * What must come out is calculated here a second time and in another way: from the coordinates of a pixel, not from v;
 * from the table of a line, not from a counter.  The numbers are those of facts/ppu.md.  Two lists are measured: what
 * 2004 gives in each dot of a line, from the source of AccuracyCoin (MIT, github.com/100thCoin/AccuracyCoin).
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "../ppu.c"
#include "../colours.c"

/* ---------------------------------------------------------------- what the other parts would be */

nes_t nes;
cart_t cart;
uintptr_t nes_vrd[16], nes_vwr[16];

static uint8_t chr[0x2000];
typedef struct { uint16_t a; uint8_t kind, v; int32_t dot; } look_t;
static look_t *looks;				/* what the cartridge has seen */
static unsigned nlooks;
enum { LOOKS = 1 << 18, LOOK_WRITE = 99 };

static uint8_t at(uint16_t a) { return a < 0x2000 ? chr[a] : nes.vram[a & 0xfff]; }	/* four name tables */

uint8_t cart_look(uint16_t a, unsigned kind, int32_t dot)
{
	if (nlooks < LOOKS)
		looks[nlooks++] = (look_t){ a, (uint8_t)kind, 0, dot };
	return at(a);
}
void cart_look_write(uint16_t a, uint8_t v, int32_t dot)
{
	if (nlooks < LOOKS)
		looks[nlooks++] = (look_t){ a, LOOK_WRITE, v, dot };
	if (a < 0x2000)
		chr[a] = v;
}

/* ---------------------------------------------------------------- tools */

static unsigned checks, faults;
static const char *topic = "";

__attribute__((format(printf, 2, 3))) static void check(bool right, const char *what, ...)
{
	va_list more;

	checks++;
	if (right)
		return;
	if (faults++ < 30) {
		printf("%s: ", topic);
		va_start(more, what);
		vprintf(what, more);
		va_end(more);
		printf("\n");
	}
}

static uint32_t seed;
static uint32_t any(uint32_t below)
{
	seed = seed * 1664525 + 1013904223;
	return (uint32_t)((uint64_t)(seed ^ seed >> 15) * below >> 32);
}
static void any_bytes(uint8_t *p, unsigned n) { while (n--) *p++ = (uint8_t)any(256); }

static ppu_t *const P = &nes.ppu;
static int32_t now;				/* the clock of the next access */

static void memory_plain(void)
{
	for (unsigned i = 0; i < 16; i++) {
		nes_vrd[i] = i < 8 ? (uintptr_t)chr : (uintptr_t)nes.vram - (i < 12 ? 0x2000 : 0x3000);
		nes_vwr[i] = i < 8 ? 0 : nes_vrd[i];
	}
}
static void power(unsigned region)
{
	memset(&nes, 0, sizeof(nes));
	memset(&cart, 0, sizeof(cart));
	nes.region = cart.region = (uint8_t)region;
	memory_plain();
	ppu_power();
	nlooks = 0;
	now = 0;
}
static void warm_power(unsigned region) { power(region); P->warm = 0; }

/* runs to this dot of this line, which then is the next one, and begins to count clocks there: clock 0 is before it */
static void go(int line, int dot)
{
	do
		one_dot();
	while (P->line != line || P->dot != dot);
	P->dots = 0;
	P->phase = 0;
	now = 0;
}
static void go_back(int line, int dot, int back)
{
	go(line, dot);
	dot -= back;
	if (dot < 0)
		go(line - 1, dot + 341);
	else
		go(line, dot);
}
static void dots(int n) { while (n--) one_dot(); }
static void wr(unsigned reg, unsigned v) { ppu_write(reg, (uint8_t)v, now++); }
static uint8_t rd(unsigned reg) { return ppu_read(reg, now++); }
static void address(unsigned a) { rd(2); wr(6, a >> 8); wr(6, a); }
static void draw(unsigned mask) { P->mask = (uint8_t)mask; P->shown = mask & 0x18; }

/* ---------------------------------------------------------------- clocks, lines, pictures (5) */

static void test_clocks(void)
{
	topic = "clocks";
	for (unsigned region = NTSC; region <= DENDY; region++)
		for (unsigned phase = 0; phase < (region == PAL ? 5 : 1); phase++) {
			warm_power(region);
			P->phase = (uint8_t)phase;
			check(dot_of(0) == 0 && ppu_clock_of(0) == 0, "clock 0 is at dot %d", dot_of(0));
			for (int32_t c = -40; c < 400; c++) {
				int32_t d = dot_of(c);

				check(region == PAL ? dot_of(c + 5) == d + 16 && dot_of(c + 1) - d <= 4 &&
						dot_of(c + 1) - d >= 3 :
					dot_of(c + 1) == d + 3, "region %u: clock %d at dot %d", region, c, d);
				check(ppu_clock_of(d) == c && ppu_clock_of(d - 1) == c - 1,
						"region %u: clock of dot %d is %d", region, d,
					ppu_clock_of(d));
			}
			for (int32_t n = 1; n < 30; n++) {			/* a rebase moves nothing */
				int32_t c = (int32_t)any(1000), before = dot_of(c + n), moved = dot_of(n);

				P->dots = 12345;
				P->over = 1;
				ppu_rebase(n);
				check(dot_of(c) == before - moved && P->dots == 12345 - moved && !P->over &&
						P->phase < 5, "rebase by %d", n);
			}
		}
	/* 5.2, 5.4, 6.1 */
	for (unsigned region = NTSC; region <= DENDY; region++)
		for (unsigned on = 0; on < 2; on++) {
			int up = region == DENDY ? 291 : 241, down = region == NTSC ? 261 : 311;

			warm_power(region);
			draw(on ? 0x08 : 0);
			for (unsigned picture = 0; picture < 4; picture++) {
				int32_t all = region == NTSC ? 89342 - (on && (picture & 1)) : 106392,
						from = P->dots - P->dot;
				int fell = -1, rose = -1, over = -1, last;

				do {
					int i = P->line * 341 + P->dot;
					uint8_t was = P->flags;

					last = P->line;
					one_dot();
					if (~was & P->flags & 0x80)
						rose = i;
					if (was & ~P->flags & 0x80)
						fell = i;
					if (P->over) {
						over = P->line * 341 + P->dot;
						P->over = 0;
					}
				} while (P->line || !last);
				from = P->dots - P->dot - from;
				check(from == all, "region %u, rendering %u, picture %u: %d dots", region, on, picture,
						from);
				check(rose == up * 341 + 1 && fell == down * 341 + 1,
						"region %u: the flag goes up in %d.%d, down in %d.%d", region,
					rose / 341, rose % 341, fell / 341, fell % 341);
				check(over == 240 * 341, "region %u: the picture is over in %d.%d", region, over / 341,
						over % 341);
			}
		}
	/* 18.2: with the program starting in clock 7, the flag comes 27384 clocks later */
	power(NTSC);
	while (!(P->flags & 0x80))
		ppu_to(++now);
	check(now - 7 >= 27383 && now - 7 <= 27386, "the first flag comes %d clocks after the program begins", now - 7);
}

/* ---------------------------------------------------------------- the flag and the interrupt (6) */

/* Lets 30 clocks pass; the access of clock 10 begins k dots behind the one of (line, dot).  kind: 0 reads 2002, 1 writes v to
 * 2000.  The answer: how often the processor sees the line go down */
static unsigned phase;
static unsigned around(unsigned region, int line, int dot, int k, int kind, unsigned v, unsigned ctrl, uint8_t *got,
		bool lazy)
{
	unsigned edges = 0;
	bool was = false;

	warm_power(region);
	P->ctrl = (uint8_t)ctrl;
	go_back(line, dot, 50);
	P->phase = (uint8_t)phase;
	dots(50 + k - dot_of(10));
	P->dots = 0;
	P->nmi = 0;
	for (int32_t c = 0; c < 30; c++) {
		bool is;

		if (c == 10 && kind == 0)
			*got = ppu_read(2, c);
		else if (c == 10)
			ppu_write(0, (uint8_t)v, c);
		else
			ppu_to(c);
		if (!lazy)
			ppu_to(c + 1);
		is = ppu_nmi(c);
		edges += is && !was;
		was = is;
	}
	return edges;
}

static void test_interrupt(void)
{
	topic = "interrupt";
	for (unsigned region = NTSC; region <= DENDY; region++) {
		int up = region == DENDY ? 291 : 241, down = region == NTSC ? 261 : 311;

		for (phase = 0; phase < (region == PAL ? 5 : 1); phase++)
			for (int i = 0; i < 24; i++) {
				bool lazy = i & 1;
				/* 6.4: k = 0 is "dot 0" there */
				int k = i / 2 - 5, gap;
				uint8_t got = 0xff;
				unsigned n = around(region, up, 1, k, 0, 0, 0x80, &got, lazy);

				P->phase = (uint8_t)phase;
				gap = dot_of(10) - dot_of(9);				/* 3, on PAL also 4 */
				check((got & 0x80) == (k > 0 ? 0x80 : 0),
						"region %u: 2002 read %d dots behind the flag gives %02X", region, k, got);
				check((P->flags & 0x80) == (k < 0 ? 0x80 : 0),
						"region %u: the flag after a read at %d", region, k);
				check(n == (k < 0 || k >= gap), "region %u.%u: %u interrupts with a read at %d",
						region, phase, n, k);
				n = around(region, up, 1, k, 1, 0x00, 0x80, &got, lazy);	/* 6.7 */
				check(n == (k >= gap), "region %u.%u: %u interrupts, switched off at %d", region,
						phase, n, k);
				n = around(region, up, 1, k, 1, 0x80, 0x00, &got, lazy);
				check(n == 1, "region %u: %u interrupts, switched on at %d", region, n, k);
				/* 6.5, 6.7: the end */
				n = around(region, down, 1, k, 1, 0x80, 0x00, &got, lazy);
				check(n == (k < 0), "region %u: %u interrupts, switched on %d dots behind the end",
						region, n, k);
				around(region, down, 1, k, 0, 0, 0, &got, lazy);
				check((got & 0x80) == (k <= 0 ? 0x80 : 0),
						"region %u: 2002 read %d dots behind the end gives %02X", region, k, got);
			}
	}
	/* 6.6: each step from 0 to 1 */
	warm_power(NTSC);
	go(245, 0);
	for (unsigned i = 0, edges = 0, was = 0; i < 8; i++) {
		static const uint8_t ctrl[8] = { 0, 0x80, 0x80, 0, 0x80, 0, 0, 0x80 };
		bool is;

		wr(0, ctrl[i]);
		is = ppu_nmi(now - 1);
		check(is == ctrl[i] >> 7, "write %u of 2000: the line is %d", i, is);
		edges += is && !was;
		was = is;
		check(i < 7 || edges == 3, "%u interrupts", edges);
	}
	/* the processor may ask for the last clock when the next one has begun */
	warm_power(NTSC);
	P->ctrl = 0x80;
	/* clock 3 begins with the dot of the flag: seen in this clock */
	go_back(241, 1, 9);
	ppu_to(4);
	check(ppu_nmi(3), "not seen in the clock in which it comes");
	warm_power(NTSC);
	P->ctrl = 0x80;
	go_back(241, 1, 8);				/* clock 2 begins two dots before it: seen in clock 3 */
	ppu_to(3);
	check(!ppu_nmi(2), "seen one clock too early");
	check(ppu_nmi(3) && !ppu_nmi(2), "clock 2 has changed");
}

/* ---------------------------------------------------------------- registers (2, 3, 4, 14, 15, 18) */

static void test_registers(void)
{
	topic = "registers";
	warm_power(NTSC);
	go(245, 0);
	wr(0, 0x7f); wr(0, 0x02);
	check(P->t == 0x0800 && P->ctrl == 2, "2000: t %04X", P->t);
	wr(5, 0x7d);
	check(P->t == 0x080f && P->fine == 5 && P->second, "2005, first: t %04X, x %u", P->t, P->fine);
	wr(5, 0x5e);
	check(P->t == 0x696f && P->fine == 5 && !P->second, "2005, second: t %04X", P->t);
	wr(6, 0xfd);
	check(P->t == 0x3d6f && P->second && P->v == 0, "2006, first: t %04X, v %04X", P->t, P->v);
	wr(6, 0xf0);							/* 3.5 */
	check(P->t == 0x3df0 && !P->second && P->v == 0, "2006, second: t %04X, v %04X", P->t, P->v);
	dots(2);
	check(P->v == 0, "v comes too early");
	dots(1);
	check(P->v == 0x3df0, "v comes too late: %04X", P->v);
	wr(6, 0x12); rd(2); wr(6, 0x21); wr(6, 0x08);			/* 2.8 */
	dots(3);
	check(P->v == 0x2108, "2002 does not reset w: v %04X", P->v);
	wr(5, 0xff); wr(0, 1); wr(5, 0xff);				/* 2000 leaves w alone */
	check(P->t == 0x77ff, "t %04X", P->t);

	/* 4: the latch */
	wr(2, 0x5a);
	check(rd(0) == 0x5a && rd(1) == 0x5a && rd(3) == 0x5a && rd(5) == 0x5a && rd(6) == 0x5a, "the latch is %02X",
			P->bus);
	P->flags = 0x60;
	check(rd(2) == 0x7a && rd(0) == 0x7a, "2002 and the latch: %02X", P->bus);
	for (unsigned region = NTSC; region <= DENDY; region++) {
		unsigned most = region == NTSC ? 36 : 30;

		warm_power(region);
		go(250, 0);
		wr(2, 0xff);
		for (unsigned i = 0; i < 20; i++) {
			go(250, 0);
			if (i == 9) {
				P->flags = 0xe0;
				rd(2);
			}
			check(rd(3) == 0xff, "the latch fades after %u pictures", i);
		}
		for (unsigned i = 20; i < 50; i++) {
			unsigned want = i < most - 1 ? 0xff : i < most + 9 ? 0xe0 : 0;

			go(250, 0);
			check(rd(3) == want, "region %u: the latch has %02X after %u pictures", region, P->bus, i);
		}
	}
	/* 14.2, 14.3 */
	warm_power(NTSC);
	go(245, 0);
	wr(3, 0xfd);
	for (unsigned i = 0; i < 6; i++)
		wr(4, 0xff - i);
	check(P->oam_at == 3 && P->oam[0xfd] == 0xff && P->oam[0xfe] == 0xe2 && P->oam[0xff] == 0xfd &&
			P->oam[0] == 0xfc &&
		P->oam[1] == 0xfb && P->oam[2] == 0xe2, "2004 writes");
	wr(3, 0xfe);
	wr(2, 0xff);
	check(rd(4) == 0xe2 && rd(4) == 0xe2 && rd(0) == 0xe2 && P->oam_at == 0xfe, "2004 reads %02X", P->bus);

	/* 18.1, 18.3: deaf until dot 1 of the first pre-render line; after the reset button again */
	for (unsigned region = NTSC; region <= DENDY; region++)
		for (unsigned again = 0; again < 2; again++) {
			int last = region == NTSC ? 261 : 311;

			if (again) {
				P->v = 0x2155;
				P->flags = 0x80;
				P->oam_at = 77;
				P->pal[3] = 0x21;
				ppu_reset();
				check(P->v == 0x2155 && P->flags == 0x80 && P->oam_at == 77 && P->pal[3] == 0x21,
						"the reset clears too much");
			} else {
				power(region);
				check(P->oam[0] == 0xff && P->pal[0] == 0x0f && !P->v && !P->flags && !P->oam_at,
						"power on");
			}
			check(!P->warm, "it is deaf, and a game that does not wait shows nothing");
			P->warm = 1;		/* as an NES with the flap, which our console is not: 18.3, 18.4 */
			check(!P->ctrl && !P->mask && !P->t && !P->fine && !P->second && !P->odd && !P->line &&
					!P->dot && P->dots == -9 &&
				ppu_fits(P), "the chip does not begin at the top");
			go(last, 1);
			wr(0, 0xff); wr(1, 0xff); wr(5, 0xff);		/* the second one comes behind dot 1 */
			check(P->warm == 0 && !P->ctrl && P->mask == 0xff && P->t == 0x1f && P->second,
					"not deaf until dot 1");
			if (again)
				ppu_reset();
			else
				power(region);
			P->warm = 1;
			go(last, 0);
			wr(0, 0xff);
			check(!P->ctrl && !P->t, "2000 listens in dot 0");
			go(100, 0);
			P->warm = 1;
			nes.vram[0x155] = 0x66;
			wr(0, 0xff); wr(1, 0xff); wr(5, 0xff); wr(6, 0xff); wr(3, 9); wr(4, 7);
			check(!P->ctrl && !P->mask && !P->t && !P->fine && !P->second && P->oam[9] == 7, "not deaf");
			P->v = 0x2155;
			rd(7);
			now += 3;
			check(rd(7) == 0, "2007 gives something before the chip is warm");
			go(last, 5);
			P->v = 0x2155;
			check(rd(7) == 0, "the buffer is not empty when the chip is warm");
			now += 3;
			check(rd(7) != 0, "the buffer stays empty");
		}
}

static void test_2007(void)
{
	topic = "2007";
	for (unsigned watch = 0; watch < 2; watch++) {
		warm_power(NTSC);
		cart.watch = (uint8_t)watch;
		any_bytes(nes.vram, sizeof(nes.vram));
		any_bytes(chr, sizeof(chr));
		go(245, 0);
		address(0x2100);						/* 15.5 */
		now += 2;
		wr(7, 0x12);							/* begins with N: */
		check(P->v == 0x2100 && P->dots == (now - 1) * 3, "v %04X", P->v);
		nes.vram[0x100] = 0;
		dots(2);
		check(nes.vram[0x100] == 0, "the byte is there too early");
		dots(1);
		check(nes.vram[0x100] == 0x12 && P->v == 0x2100, "the byte is not there, or v moves too early");
		dots(2);
		check(P->v == 0x2101, "v does not move: %04X", P->v);
		now++;
		wr(7, 0x34); wr(7, 0x56);					/* in neighbouring clocks */
		now += 2;
		rd(0);
		check(nes.vram[0x101] == 0x34 && nes.vram[0x102] == 0x56 && P->v == 0x2103, "two writes");
		wr(0, 4);
		wr(7, 0x78);
		now += 2;
		wr(7, 0x79);
		now += 2;
		rd(0);
		check(nes.vram[0x103] == 0x78 && nes.vram[0x123] == 0x79 && P->v == 0x2143, "a step of 32: %04X", P->v);
		wr(0, 0);
		/* 15.2: the buffer */
		address(0x2102);
		now += 2;
		P->ahead = 0xaa;
		check(rd(7) == 0xaa && P->v == 0x2102, "the first read gives %02X", P->bus);
		dots(3);
		check(P->ahead == 0xaa, "the buffer is filled too early");
		dots(1);
		check(P->ahead == 0x56 && P->v == 0x2103, "the buffer is %02X", P->ahead);
		now += 2;
		/* 15.9: the next clock comes too early */
		check(rd(7) == 0x56 && rd(7) == 0x56, "the second read gives %02X", P->bus);
		now += 2;
		check(rd(7) == nes.vram[0x104] && P->v == 0x2105, "the fourth read gives %02X, v %04X", P->bus, P->v);
		now += 2;
		rd(0);
		P->v = 0x7fff;							/* 3.3 */
		rd(7);
		now += 2;
		rd(0);
		check(P->v == 0, "v behind 7FFF is %04X", P->v);
		P->v = 0x1234;
		rd(7);
		now += 2;
		check(rd(7) == chr[0x1234], "patterns");

		/* 16.1: colours */
		for (unsigned i = 0; i < 32; i++) {
			address(0x3f00 + i);
			now += 2;
			wr(7, 0xc0 | (i + 1));
			now += 2;
		}
		for (unsigned i = 0; i < 32; i++) {
			unsigned is = (i & 3 ? i : i | 16) + 1;		/* the second write to a pair counts */

			address(0x3fe0 + i);
			wr(2, 0x80);
			now += 2;
			check(rd(7) == (0x80 | is), "colour %02X is %02X", i, P->bus);
			now += 2;
			check(rd(0) == (0x80 | is), "the latch behind a colour");
			check(P->ahead == nes.vram[0xfe0 + i], "the buffer behind colour %02X: %02X", i, P->ahead);
		}
		wr(1, 1);							/* 15.4 */
		address(0x3f05);
		wr(2, 0x40);
		now += 2;
		P->pal[5] = 0x2c;
		check(rd(7) == 0x60 && P->pal[5] == 0x2c, "grey reads %02X", P->bus);
		wr(1, 0);
		/* nobody there: 1.8 */
		if (!watch) {
			nes_vrd[1] = nes_vwr[1] = 0;
			address(0x0789);
			now += 2;
			rd(7);
			now += 2;
			check(rd(7) == 0x89, "no memory gives %02X", P->bus);
			wr(7, 1);
			now += 2;
			rd(0);
			memory_plain();
		}
		/* patterns that cannot be written, or the cartridge wants to know it */
		chr[0x777] = 0x11;
		address(0x0777);
		now += 2;
		rd(0);
		nlooks = 0;
		wr(7, 0x22);
		dots(6);
		if (watch)
			check(nlooks == 2 && looks[0].kind == LOOK_WRITE && looks[0].a == 0x777 && looks[0].v == 0x22 &&
					looks[0].dot == (now - 1) * 3 + 2 && looks[1].kind == LOOK_IDLE &&
					looks[1].a == 0x778 && looks[1].dot == (now - 1) * 3 + 5,
				"a write is not shown to the cartridge as it is (%u)", nlooks);
		else
			check(chr[0x777] == 0x11, "patterns were written");
	}
	/* 1.7: v is on the address lines; each change is shown once, with its dot */
	warm_power(NTSC);
	cart.watch = WATCH_A12;
	go(245, 0);
	nlooks = 0;
	wr(6, 0x10); wr(6, 0x00);
	dots(4);
	check(nlooks == 1 && looks[0].kind == LOOK_IDLE && looks[0].a == 0x1000 && looks[0].dot == 3 + 2,
			"2006 is not seen");
	now++;
	rd(7);
	dots(9);
	check(nlooks == 3 && looks[1].kind == LOOK_2007 && looks[1].a == 0x1000 && looks[2].kind == LOOK_IDLE &&
			looks[2].a == 0x1001,
		"2007 is not seen (%u)", nlooks);
}

/* ---------------------------------------------------------------- whole pictures (7 to 13) */

static uint8_t want[240][256];				/* numbers of colours in pal[] */
/* what row line L shows: row of tiles, row in the tile, map (bit 1) */
static uint8_t rows[243][3];
static uint8_t found_want[241][32];			/* OAM2 behind the search in line L, [240]: unused */

static uint16_t tile_at(unsigned t, unsigned row, unsigned column)	/* column counts from the one in t */
{
	unsigned x = (t & 31) + column, map = (rows[row][2] ^ (t >> 10 & 1) ^ (x >> 5)) & 1;

	return (uint16_t)(0x2000 + 0x400 * ((rows[row][2] & 2) | map) + 32 * rows[row][0] + (x & 31));
}
static uint16_t attr_at(uint16_t tile)
{
	unsigned place = tile & 0x3ff, r = place / 32, c = place % 32;

	return (uint16_t)((tile & 0x2c00) + 0x3c0 + 8 * (r / 4) + c / 4);
}

typedef struct { int hit, ninth; } events_t;		/* line * 341 + dot behind which they can be read, or -1 */

static events_t picture_want(unsigned t, unsigned fine, unsigned ctrl, unsigned mask)
{
	events_t e = { -1, -1 };
	unsigned h = ctrl & 0x20 ? 16 : 8;
	unsigned r = t >> 5 & 31, y = t >> 12 & 7, m = t >> 10 & 2;

	for (unsigned line = 0; line < 243; line++) {			/* 8.3 */
		rows[line][0] = (uint8_t)r;
		rows[line][1] = (uint8_t)y;
		rows[line][2] = (uint8_t)m;
		if (++y == 8) {
			y = 0;
			if (r == 29)
				m ^= 2;
			r = r == 29 || r == 31 ? 0 : r + 1;
		}
	}
	for (int line = 0; line < 240; line++) {
		uint8_t *o2 = found_want[line];
		unsigned n = 0, f = 0, b = 0;
		int dot = 66;

		memset(o2, 0xff, 32);					/* 10.4, as a list of sprites */
		for (; n < 64 && f < 8; n++) {
			int above = line - P->oam[4 * n];

			o2[4 * f] = P->oam[4 * n];
			if (above >= 0 && above < (int)h) {
				memcpy(o2 + 4 * f++, P->oam + 4 * n, 4);
				dot += 6;
			}
			dot += 2;
		}
		for (; n < 64; n++, b = (b + 1) & 3, dot += 2) {
			int above = line - P->oam[4 * n + b];

			if (above >= 0 && above < (int)h) {
				if (e.ninth < 0)
					e.ninth = line * 341 + dot + 1;
				break;
			}
		}
	}
	for (int line = 0; line < 240; line++)
		for (unsigned x = 0; x < 256; x++) {
			unsigned background = 0, sprite = 0, colour;
			bool behind = false, zero = false;

			if ((mask & 8) && (x > 7 || (mask & 2))) {
				uint16_t tile = tile_at(t, (unsigned)line, (x + fine) / 8),
						a = (uint16_t)((ctrl & 0x10) << 8 | at(tile) << 4 |
					rows[line][1]);
				unsigned bit = 7 - (x + fine) % 8, quarter = (tile / 64 & 1) * 4 + (tile / 2 & 1) * 2;

				background = (at(a) >> bit & 1) + 2 * (at(a + 8) >> bit & 1);
				if (background)
					background += 4 * (at(attr_at(tile)) >> quarter & 3);
			}
			if ((mask & 16) && line && (x > 7 || (mask & 4)))
				for (unsigned s = 0; s < 8 && !sprite; s++) {
					const uint8_t *o = found_want[line - 1] + 4 * s;
					int row = line - 1 - o[0], column = (int)x - o[3];
					unsigned a;

					if (row < 0 || row >= (int)h || column < 0 || column > 7)
						continue;
					if (o[2] & 0x80)
						row = (int)h - 1 - row;
					a = h == 16 ? (o[1] & 1u) * 0x1000 + ((o[1] & 0xfeu) + (unsigned)row / 8) * 16 +
						(unsigned)row % 8 :
						(ctrl & 8u) * 512 + o[1] * 16u + (unsigned)row;
					if (!(o[2] & 0x40))
						column = 7 - column;
					sprite = (at((uint16_t)a) >> column & 1) +
						2 * (at((uint16_t)(a + 8)) >> column & 1);
					if (sprite)
						sprite += 16 + 4 * (o[2] & 3);
					behind = o[2] >> 5 & 1;
					zero = s == 0 && line - 1 - P->oam[0] >= 0 && line - 1 - P->oam[0] < (int)h;
				}
			if (sprite && background && zero && x < 255 && e.hit < 0)
				e.hit = line * 341 + (int)x + 2;		/* 13.5 */
			colour = sprite && !(behind && background) ? sprite : background;
			want[line][x] = (uint8_t)colour;
		}
	return e;
}

static unsigned looked;
static void look_is(int32_t base, int dot, unsigned a, unsigned kind, int line)
{
	const look_t *l = &looks[looked];

	check(looked < nlooks && l->a == a && l->kind == kind && l->dot == base + dot,
			"line %d, dot %d: %04X for %u, not %04X for %u in %d",
		line, dot, a, kind, l->a, l->kind, l->dot - base);
	looked++;
}

/* what 7.3 says of one line.  short_one: the line before had no dot 340 */
static void line_want(int line, int32_t base, unsigned t, unsigned ctrl, bool short_one)
{
	bool pre = line > 240;
	unsigned row = pre ? 240 : (unsigned)line, next = row + 1, h = ctrl & 0x20 ? 16 : 8, table = (ctrl & 0x10) << 8;
	const uint8_t *o2 = found_want[pre ? 239 : line];

	for (unsigned k = 0; k < 34; k++) {
		int dot = k < 32 ? (int)(8 * k + 1) : (int)(321 + 8 * (k - 32));
		unsigned r = k < 32 ? row : pre ? 0 : next;
		uint16_t tile = tile_at(t, r, k < 32 ? k + 2 : k - 32),
				a = (uint16_t)(table + at(tile) * 16 + rows[r][1]);

		if (k == 0 && !pre && !short_one)
			look_is(base, 0, a, LOOK_IDLE, line);
		if (k == 32) {
			uint16_t old = tile_at(t, next, 34);

			for (unsigned s = 0; s < 8; s++) {
				const uint8_t *o = o2 + 4 * s;
				unsigned from = pre && s > 2 ? 0 : next, where = tile_at(t, from, 0),
						up = (unsigned)(line - o[0]) & (h - 1), b;

				look_is(base, (int)(257 + 8 * s), s ? where : (where & 0x3f00) | (old & 0xff),
						LOOK_SPRITE_TILE, line);
				look_is(base, (int)(259 + 8 * s), where, LOOK_SPRITE_ATTR, line);
				if (o[2] & 0x80)
					up = h - 1 - up;
				b = h == 8 ? (ctrl & 8) * 512 + o[1] * 16u + up :
					(o[1] & 1) * 0x1000u + (o[1] & 0xfe) * 16u + up % 8 + up / 8 * 16;
				look_is(base, (int)(261 + 8 * s), b, LOOK_SPRITE_LOW, line);
				look_is(base, (int)(263 + 8 * s), b + 8, LOOK_SPRITE_HIGH, line);
			}
		}
		look_is(base, dot, tile, LOOK_TILE, line);
		look_is(base, dot + 2, attr_at(tile), LOOK_ATTR, line);
		look_is(base, dot + 4, a, LOOK_LOW, line);
		look_is(base, dot + 6, a + 8u, LOOK_HIGH, line);
	}
	for (int dot = 337; dot < 341; dot += 2)
		look_is(base, dot, tile_at(t, pre ? 0 : next, 2), LOOK_END, line);
}

static void any_picture(unsigned n)
{
	static int32_t base[312];
	unsigned region = n % 5 == 3 ? PAL : n % 5 == 4 ? DENDY : NTSC;
	unsigned ctrl, mask, kind = any(4), last = region == NTSC ? 261 : 311;
	int hit = -1, ninth = -1, stop = 0;
	events_t e;

	warm_power(region);
	cart.watch = n & 1;
	any_bytes(nes.vram, sizeof(nes.vram));
	any_bytes(chr, sizeof(chr));
	for (unsigned i = 0; i < sizeof(chr); i++)			/* transparent ones, too */
		if (any(4) < kind)
			chr[i] = 0;
	any_bytes(P->oam, 256);
	if (kind == 1)
		for (unsigned i = 0; i < 256; i += 4)
			P->oam[i] = (uint8_t)(any(30) * 8 + any(3));	/* many in a line */
	if (kind == 2)
		for (unsigned i = 0; i < 256; i += 4)
			P->oam[i] = any(3) ? 0xf0 : (uint8_t)any(256);
	if (kind == 3)
		P->oam[0] = (uint8_t)any(240);
	for (unsigned i = 2; i < 256; i += 4)
		P->oam[i] &= 0xe3;
	for (unsigned i = 0; i < 32; i++)
		P->pal[i] = (uint8_t)any(64);
	for (unsigned i = 0; i < 16; i += 4)
		P->pal[i + 16] = P->pal[i];
	P->t = (uint16_t)any(0x8000);
	if (n & 2)
		P->t = (uint16_t)((P->t & 0x7c1f) | any(30) << 5);
	P->fine = (uint8_t)any(8);
	P->ctrl = ctrl = any(128);
	mask = any(256);
	if (n % 7)
		mask |= 0x18;
	draw(mask);
	/* the first time v is not what the last picture leaves */
	go((int)last, 340);
	go(240, 0);
	nlooks = looked = 0;
	P->flags = 0;
	e = picture_want(P->t, P->fine, ctrl, mask);
	memset(nes_picture, 0xff, sizeof(nes_picture));
	nes_blind = n % 6 == 5;
	while (!stop) {
		int line = P->line, dot = P->dot;

		base[line] = P->dots - dot;
		one_dot();
		if (P->line != 240)
			base[P->line] = P->dots - P->dot;		/* also if dot 340 was left out */
		if (hit < 0 && (P->flags & 0x40))
			hit = line * 341 + dot;
		if (ninth < 0 && (P->flags & 0x20))
			ninth = line * 341 + dot;
		if (P->line == 240 && !P->dot)
			stop = 1;
	}
	if (!(mask & 0x18))
		e.hit = e.ninth = -1;
	check(hit == e.hit, "picture %u: the hit can be read behind %d.%d, not %d.%d", n, hit / 341, hit % 341,
			e.hit / 341, e.hit % 341);
	check(ninth == e.ninth, "picture %u: the ninth sprite can be read behind %d.%d, not %d.%d", n, ninth / 341,
			ninth % 341,
		e.ninth / 341, e.ninth % 341);
	for (unsigned y = 0; y < 240 && !nes_blind; y++)
		for (unsigned x = 0; x < 256; x++) {
			unsigned c = mask & 0x18 ? want[y][x] : (P->v & 0x3f00) == 0x3f00 ? P->v & 31 : 0;
			unsigned is = (P->pal[c] & (mask & 1 ? 0x30 : 0x3f)) + (mask >> 5) * 64;

			if (nes_picture[y][x] != is) {
				check(false, "picture %u (mask %02X, ctrl %02X, t %04X), %u, %u: %03X, not %03X", n,
						mask, ctrl, P->t, x, y,
					nes_picture[y][x], is);
				y = 240;
				break;
			}
		}
	if (nes_blind)
		check(nes_picture[100][100] == 0xffff, "a picture that nobody sees was drawn");
	nes_blind = 0;
	checks++;
	if (cart.watch && (mask & 0x18)) {
		if (looks[0].kind == LOOK_IDLE)				/* not if v is what was on the lines last */
			look_is(base[240], 0, looks[0].a, LOOK_IDLE, 240);
		line_want((int)last, base[last], P->t, ctrl, false);
		for (int line = 0; line < 240; line++)
			line_want(line, base[line], P->t, ctrl, !line && base[0] - base[last] == 340);
		check(looked == nlooks, "%u accesses, not %u", nlooks, looked);
	}
}

/* ---------------------------------------------------------------- what 2004 gives in each dot of a line: measured */

/* line 128.  First: byte i of OAM is FF - i.  Then eight sprites in the line, and from byte 32 on 0, 1, 2 ... */
static const uint8_t eight[32] = {
	0x80, 0x00, 0x00, 0xff, 0x7f, 0x01, 0x20, 0xee, 0x7e, 0x02, 0x40, 0xdd, 0x7d, 0x03, 0x60, 0xcc,
	0x7c, 0x04, 0x80, 0xbb, 0x7b, 0x05, 0xa0, 0xaa, 0x7a, 0x06, 0xc0, 0x99, 0x79, 0x07, 0xe0, 0x88,
};
static const char *const measured[2] = {
	/* dots 65-320; before them 7F and 64 times FF, behind them 20 times the first byte of OAM2 */
	"FFFFFBFBF7F7F3F3EFEFEBEBE7E7E3E3DFDFDBDBD7D7D3D3CFCFCBCBC7C7C3C3BFBFBBBBB7B7B3B3AFAFABABA7A7A3A39F9F9B9B97979393"
	"8F8F8B8B878783837F7F7E7E61617C7C7B7B7A7A61617878777773736F6F6B6B676763635F5F5B5B575753534F4F4B4B474743433F3F3B3B"
	"373733332F2F2B2B272723231F1F1B1B171713130F0F0B0B07070303FF03FB03F703F303EF03EB03E703E303DF03DB03D703D303CF03CB03"
	"C703C303BF03BB03B703B303AF03AB03A703A3039F039B037F7E617C7C7C7C7C7B7A61787878787803FFFFFFFFFFFFFFFFFFFFFFFFFFFFFF"
	"FFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF",
	"808000000000FFFF7F7F01012020EEEE7E7E02024040DDDD7D7D03036060CCCC7C7C04048080BBBB7B7B0505A0A0AAAA7A7A0606C0C09999"
	"79790707E0E088880080058002800F801080158002801F802080258022802F803080358022803F804080458042804F805080558042805F80"
	"6080658062806F807080758062807F808080818082808080848088808C809080948098809C80A080A480A880AC80B080B480B880BC80C080"
	"C480C880CC80D080D480D880DC8080807F807E807D807C80800000FFFFFFFFFF7F0120EEEEEEEEEE7E0240DDDDDDDDDD7D0360CCCCCCCCCC"
	"7C0480BBBBBBBBBB7B05A0AAAAAAAAAA7A06C099999999997907E08888888888",
};

static void test_2004(void)
{
	topic = "2004";
	for (unsigned way = 0; way < 2; way++) {
		const char *s = measured[way];

		check(strlen(s) == 2 * 256, "the list has %zu letters", strlen(s));
		for (unsigned mask = 8; mask <= 16; mask += 8) {
			warm_power(NTSC);
			for (unsigned i = 0; i < 256; i++)
				P->oam[i] = (uint8_t)(way == 0 ? 255 - i : i < 32 ? eight[i] : i - 32) &
					((i & 3) == 2 ? 0xe3 : 0xff);
			draw(mask);
			go(128, 0);
			for (int dot = 0; dot < 341; dot++) {
				char two[3] = { 0, 0, 0 };
				unsigned is;

				if (dot >= 65 && dot <= 320)
					memcpy(two, s + 2 * (dot - 65), 2);
				is = dot == 0 ? 0x7f : dot < 65 ? 0xff :
					dot < 321 ? (unsigned)strtoul(two, NULL, 16) : way ? 0x80 : 0x7f;
				P->dots = 0;
				check(ppu_read(4, 0) == is, "list %u: dot %d gives %02X, not %02X", way, dot, P->bus,
						is);
			}
		}
	}
	/* O10: the pre-render line has no search */
	any_bytes(P->oam, 256);
	draw(0x18);
	/* behind the dot in which rendering begins (14.9) */
	go(261, 2);
	P->oam_at = 0x35;
	memcpy(found_want[0], P->found, 32);
	for (int dot = 2; dot < 257; dot++) {
		P->dots = 0;
		check(ppu_read(4, 0) == P->oam[0x35] && P->oam_at == 0x35, "pre-render, dot %d: %02X", dot, P->bus);
	}
	check(!memcmp(found_want[0], P->found, 32), "the pre-render line changes OAM2");
	dots(1);
	check(P->oam_at == 0, "the address of OAM is not set to 0");
	/* 14.5 */
	go(100, 20);
	P->oam_at = 0x35;
	memcpy(found_want, P->oam, 256);
	wr(4, 0x77);
	check(P->oam_at == 0x38 && !memcmp(found_want, P->oam, 256), "a write while rendering: %02X", P->oam_at);
	go(245, 20);
	P->oam_at = 0x35;
	wr(4, 0x77);
	check(P->oam_at == 0x36 && P->oam[0x35] == 0x77, "a write in the vertical blank");
	/* 23.3: the address runs in lines 265-310 of the 2C07, and nothing can be written */
	warm_power(PAL);
	go(264, 340);
	P->oam_at = 0;
	wr(4, 0x55);
	check(P->oam[0] == 0x55 && P->oam_at == 1, "PAL: no write in line 264");
	go(265, 6);
	check(P->oam_at == 3, "PAL: the address is %02X", P->oam_at);
	wr(4, 0x66);
	check(P->oam[3] == 0xff && P->oam_at == 4, "PAL: a write in line 265: %02X", P->oam_at);
	go(310, 340);
	P->oam_at = 9;
	dots(5);
	check(P->oam_at == 10, "PAL: the address runs in line 311");
}

/* ---------------------------------------------------------------- the search from anywhere (10.10, 14.7) */

static void test_search(void)
{
	topic = "search";
	/* sprites of one line, n of them, the others far below; the search begins at byte `from` */
	for (unsigned tall = 0; tall < 2; tall++)
		for (int above = -1; above < 18; above++) {			/* 10.5 */
			bool in = above >= 0 && above < (tall ? 16 : 8);

			warm_power(NTSC);
			P->ctrl = (uint8_t)(tall << 5);
			P->oam[0] = (uint8_t)(50 - above);
			P->oam[1] = 0x11; P->oam[2] = 0x22; P->oam[3] = 0x33;
			draw(8);
			go(50, 257);
			check(P->zero + 0 == P->zero && P->found_zero == in && P->found[1] == (in ? 0x11 : 0xff),
					"a sprite %d lines above", above);
			check(P->found[0] == (in ? 50 - above : 0xff), "the first place has %02X", P->found[0]);
		}
	/* 14.7: it begins at the address of OAM; the sprite there counts as sprite 0 */
	warm_power(NTSC);
	draw(8);
	P->oam[0x80] = 50;
	P->oam[0x81] = 0x55;
	P->oam[0x10] = 50;
	go(50, 65);
	P->oam_at = 0x80;
	go(50, 257);
	check(P->found_zero && P->found[1] == 0x55 && P->found[4] == 0xff,
			"the search does not begin at the address of OAM");
	/* an address that is no multiple of 4: the next Y is at one */
	warm_power(NTSC);
	draw(8);
	memset(P->oam, 0xff, 256);
	P->oam[0x11] = 50; P->oam[0x12] = 1; P->oam[0x13] = 2; P->oam[0x14] = 200;	/* X out of range */
	P->oam[0x17] = 50;								/* not looked at */
	P->oam[0x18] = 50; P->oam[0x19] = 7;
	go(50, 65);
	P->oam_at = 0x11;
	go(50, 257);
	check(P->found[0] == 50 && P->found[3] == 200 && P->found[4] == 50 && P->found[5] == 7,
			"behind an X out of range: %02X %02X",
		P->found[4], P->found[5]);
	warm_power(NTSC);
	draw(8);
	memset(P->oam, 0xff, 256);
	P->oam[0x11] = 50; P->oam[0x12] = 1; P->oam[0x13] = 2; P->oam[0x14] = 45;	/* X in range: no step back */
	P->oam[0x15] = 50; P->oam[0x16] = 9;
	go(50, 65);
	P->oam_at = 0x11;
	go(50, 257);
	check(P->found[3] == 45 && P->found[4] == 50 && P->found[5] == 9, "behind an X in range: %02X", P->found[5]);
	/* OAM2 is full, and its address stays where it is until the end of the search */
	warm_power(NTSC);
	draw(8);
	memset(P->oam, 50, 256);
	go(50, 130);
	check(P->found_full && !P->found_at && !(P->flags & 0x20), "OAM2 is not full");
	dots(1);							/* the ninth is compared in dot 130 */
	check(!(P->flags & 0x20), "the ninth sprite can be read too early");
	dots(1);
	check(P->flags & 0x20, "the ninth sprite cannot be read");
	go(50, 257);
	check(!P->found_full && !P->found_at, "OAM2 stays full");
	check(P->oam_at == (uint8_t)(32 + 4 + 4 * 60), "the address of OAM is %02X", P->oam_at);
	/* rendering off from dot 241 to behind dot 256: the patterns are all fetched for the first byte */
	warm_power(NTSC);
	memset(P->oam, 50, 256);
	draw(8);
	go(50, 242);
	draw(0);
	go(50, 257);
	draw(8);
	go(50, 321);
	check(P->found_full && P->found_at == 0 && P->sprite_x[7] == 50 && P->sprite_attr[3] == 50,
			"the address of OAM2 moves");
	go(50, 340);
	check(!P->found_full, "dot 339 does not free it");
	/* 13.4: a search that begins later changes nothing; 2001 in the middle of it */
	warm_power(NTSC);
	draw(8);
	P->oam[0] = 50;
	P->oam[1] = 0x44;
	go(50, 0);
	draw(0);
	go(50, 100);
	draw(8);
	go(50, 257);
	check(!P->found_zero && P->found[1] != 0x44, "a search that did not begin finds something");
}

/* ---------------------------------------------------------------- writes in the middle of a line (17) */

/* a line of a map of one tile, its columns in the colours 1 1 1 1 2 2 2 2 */
static void stripes(void)
{
	warm_power(NTSC);
	memset(chr, 0, sizeof(chr));
	memset(chr + 0x10, 0xf0, 8);					/* tile 1 */
	memset(chr + 0x18, 0x0f, 8);
	memset(chr + 0x1010, 0xff, 16);					/* tile 1 of the other table: 3 */
	memset(nes.vram, 1, sizeof(nes.vram));
	memset(nes.vram + 0x3c0, 0, 64);
	memset(nes.vram + 0x7c0, 0x55, 64);
	for (unsigned i = 0; i < 32; i++)
		P->pal[i] = (uint8_t)i;
	P->pal[16] = P->pal[0];
	draw(0x1e);
	go(240, 0);
}
static unsigned stripe(unsigned x) { return (x & 7) < 4 ? 1 : 2; }

static void test_middle(void)
{
	topic = "middle of a line";
	/* in the last dots of a line: the last pixels are on their way until dot 258 */
	for (int n = 254; n < 262; n++) {
		int x = 255;

		stripes();
		go(100, n);
		wr(1, 0x3e);
		go(101, 0);
		while (x >= 0 && nes_picture[100][x] >> 6 == 1)
			x--;
		check(x == (n < 259 ? n - 4 : 255), "2001 in dot %d: pixel %d is the last one without emphasis", n, x);
	}
	for (int n = 20; n < 60; n++) {
		unsigned x;

		/* grey and emphasis: O3 */
		for (unsigned region = 0; region < 3; region++) {
			int first = region == PAL ? n - 1 : n - 3;

			stripes();
			nes.region = (uint8_t)region;
			go(100, n);
			wr(1, 0xff);
			go(101, 0);
			for (x = 0; x < 256; x++)
				if (nes_picture[100][x] != ((int)x < first ? stripe(x) : 0x1c0))
					break;
			check(x == 256, "region %u, 2001 in dot %d: pixel %u is %03X", region, n, x, nes_picture[100][x & 255]);
		}
		/* rendering off: from dot N + 2 on; on again the same.  The background stands still meanwhile */
		stripes();
		go(100, n);
		wr(1, 0x06);
		go(101, 0);
		for (x = 0; x < 256; x++)
			if (nes_picture[100][x] != ((int)x + 1 < n + 2 ? stripe(x) : 0))
				break;
		check(x == 256, "rendering off in dot %d: pixel %u is %03X", n, x, nes_picture[100][x & 255]);
		check(P->v != P->t && (P->v & 31) == (unsigned)(2 + (n + 1) / 8), "v stands at %04X", P->v);
		/* 2005: x at once, the column in the next line */
		stripes();
		go(100, n);
		wr(5, 4);
		go(101, 0);
		for (x = 0; x < 256; x++)
			if (nes_picture[100][x] != ((int)x + 1 < n ? stripe(x) : stripe(x + 4) + (x + 4) / 256 * 4))
				break;
		check(x == 256, "2005 in dot %d: pixel %u is %03X", n, x, nes_picture[100][x & 255]);
		/* 2000: the table, from dot N on */
		stripes();
		go(100, n);
		wr(0, 0x10);
		go(101, 0);
		for (x = 0; x < 256; x++) {
			/* the second dots of its accesses: the table is in the upper half of the address (1.6) */
			int low = (int)(x & ~7u) - 16 + 6, high = low + 2;
			unsigned is = low >= n ? 3 : high >= n ? stripe(x) | 2 : stripe(x);

			if (nes_picture[100][x] != is)
				break;
		}
		check(x == 256, "2000 in dot %d: pixel %u is %03X", n, x, nes_picture[100][x & 255]);
		/* 2006: the access behind N + 2 (3.5, 1.6).  Map 1 has other colours */
		stripes();
		go(100, n - 3);
		wr(6, 0x26);
		wr(6, 0x00);
		go(101, 0);
		for (x = 0; x < 256; x++) {
			/* its second dot: only the upper half of the address counts there */
			int attr = (int)(x & ~7u) - 16 + 4;
			unsigned is = attr >= n + 2 ? stripe(x) + 4 : stripe(x);

			if (nes_picture[100][x] != is)
				break;
		}
		check(x == 256, "2006 in dot %d: pixel %u is %03X", n, x, nes_picture[100][x & 255]);
	}
	/* "BG Serial In": 18 dots without rendering.  Three tiles are not loaded if the last one came in 6 dots before; then the ones
	 * from the high plane are to be seen, 6 pixels of them */
	for (int off = 62; off < 72; off++) {
		unsigned ones = 0, first = 0;

		stripes();
		memset(nes.vram, 0, sizeof(nes.vram));
		go(99, 0);
		go(100, off);
		draw(6);
		dots(18);
		draw(0x1e);
		go(101, 0);
		for (unsigned x = 0; x < 256; x++)
			if (nes_picture[100][x]) {
				first = ones++ ? first : x;
				check(nes_picture[100][x] == 2, "colour %u", nes_picture[100][x]);
			}
		if ((off & 7) == 7 || !(off & 7))
			check(ones == 6 && first == ((unsigned)off + 1) / 8 * 8 + 26,
					"rendering off in dot %d: %u pixels from %u on", off, ones, first);
		else
			check(ones == 0, "rendering off in dot %d: %u pixels from %u on", off, ones, first);
	}
	/* 8.1: t goes to v, the column in dot 257, the rest in each of 280-304 of the pre-render line */
	for (int n = 250; n < 312; n++)
		for (int line = 100; line < 262; line += 161) {
			unsigned column, row;

			stripes();
			go(line, n);
			P->second = 0;
			wr(5, 0x50);					/* column 10 */
			go(line, 320);
			column = P->v & 31;
			check(column == (n <= 257 ? 10 : 0), "2005 in %d.%d: column %u", line, n, column);
			stripes();
			go(line, n);
			P->second = 1;
			wr(5, 0x6b);					/* row 13, line 3 in it */
			go(line, 320);
			row = (P->v >> 5 & 31) * 8 + (P->v >> 12);
			check(row == (line < 240 ? 101 : n <= 304 ? 0x6b : 0), "2005 in %d.%d: row %u", line, n, row);
		}
	/* 16.6: the colour at v */
	stripes();
	draw(0);
	P->v = 0x3f15;
	go(100, 50);
	P->v = 0x3e15;
	go(101, 0);
	check(nes_picture[100][48] == 0x15 && nes_picture[100][49] == 0, "the colour at v");
	/* 15.6: 2007 while rendering.  The step is made behind dot N + 4; one that is made anyway is made once */
	for (int n = 100; n < 109; n++) {
		uint16_t v;

		stripes();
		P->t = 0x2c1f;
		go(50, n);
		v = P->v;
		if (n <= 104)
			v = column_on(v);				/* that of dot 104 is before it, or the same */
		if (n != 100)
			v = column_on(v);
		v = row_on(v);
		(void)rd(7);
		go(50, 110);
		check(P->v == v || n == 108 || n > 104, "2007 in dot %d: v %04X, not %04X", n, P->v, v);
		/* nothing is stored */
		stripes();
		go(50, n);
		memcpy(want, nes.vram, 0x1000);
		wr(7, 0x99);
		go(50, 120);
		check(!memcmp(want, nes.vram, 0x1000), "2007 writes while rendering");
	}
	/* the buffer gets what the chip reads in this dot, in even dots */
	stripes();
	any_bytes(nes.vram, sizeof(nes.vram));
	cart.watch = 1;
	for (int n = 2; n < 340; n += 2) {
		go(50, 0);
		nlooks = 0;
		P->ahead = 0;
		if (n < 4) {
			go(49, 339);
			nlooks = 0;
			go_back(50, 0, 2);
			nlooks = 0;
		} else {
			dots(n - 4);
		}
		P->dots = 0;
		P->read_in = 0;
		ppu_read(7, 0);
		dots(4);
		check(P->ahead == P->fetched && nlooks, "the buffer behind dot %d has %02X, not %02X", n, P->ahead,
				P->fetched);
	}
	/* in an odd one it spoils the address: the low half is the byte that was on the same pins ("ALE + Read") */
	for (int n = 3; n < 200; n += 2) {
		uint8_t last;

		stripes();
		any_bytes(nes.vram, sizeof(nes.vram));
		go(50, n - 1);
		one_dot();
		last = P->fetched;
		P->read_in = 1;
		one_dot();
		check((P->address & 0xff) == last && P->ahead == P->fetched, "2007 in the first dot of an access, %d",
				n);
		one_dot();
		check((P->address & 0xff) == last, "the access of dot %d is not spoiled", n);
	}
}

/* one sprite at X = 40 in lines 100-107, 8 pixels of colour 1, over an empty map */
static void one_sprite(void)
{
	stripes();
	memset(nes.vram, 0, sizeof(nes.vram));
	memset(chr + 0x20, 0xff, 8);
	memset(P->oam, 0xff, 256);
	P->oam[0] = 99;
	P->oam[1] = 2;
	P->oam[2] = 1;
	P->oam[3] = 40;
}
static void seen(unsigned line, unsigned from, unsigned n, const char *what)
{
	unsigned many = 0, first = 0;

	for (unsigned x = 0; x < 256; x++)
		if (nes_picture[line][x] == 21 && !many++)
			first = x;
	check(many == n && first == from, "%s: %u pixels from %u on", what, many, first);
}

static void test_sprites(void)
{
	static const int left = 88;

	topic = "sprites";
	one_sprite();
	go(108, 0);
	seen(99, 0, 0, "the line before");
	seen(100, 40, 8, "the first line");
	seen(107, 40, 8, "the last line");
	go(109, 0);
	seen(108, 0, 0, "behind the last line");
	/* 13.3, 13.5: one pixel of sprite 0, on a background without holes */
	for (int x = 250; x < 256; x++) {
		one_sprite();
		memset(nes.vram, 1, 0x3c0);
		memset(chr + 0x10, 0xff, 8);
		memset(chr + 0x20, 0x01, 8);
		P->oam[3] = (uint8_t)(x - 7);
		P->flags = 0;
		go(100, x + 2);
		check(!(P->flags & 0x40), "a hit at pixel %d can be read too soon", x);
		one_dot();
		check((P->flags & 0x40) == (x < 255 ? 0x40 : 0), "a hit at pixel %d: %02X", x, P->flags);
	}
	/* "Stale Sprite Shift Regs": the units count while rendering is off, but give nothing and keep their bits */
	one_sprite();
	go(100, 10);
	draw(0);
	go(100, 30);
	draw(0x1e);
	go(101, 0);
	seen(100, 40, 8, "off and on before it");
	one_sprite();
	go(100, 43);							/* two pixels are out */
	draw(0);
	go(100, 61);
	draw(0x1e);
	go(101, 0);
	check(nes_picture[100][41] == 21 && !nes_picture[100][42] && !nes_picture[100][59] &&
			nes_picture[100][60] == 21 &&
		nes_picture[100][65] == 21 && !nes_picture[100][66], "off and on in the middle of a sprite");
	/* dot 339 without rendering: nobody begins to count, all units go on at once */
	one_sprite();
	go(99, 330);
	draw(0);
	go(100, left);
	draw(0x1e);
	go(101, 0);
	seen(100, left - 1, 8, "without dot 339");
	/* "Suddenly Resize Sprite": the height is looked at again when the patterns are fetched */
	one_sprite();
	P->ctrl = 0x20;
	P->oam[1] = 2;
	memset(chr + 0x30, 0xff, 8);
	go(109, 257);
	P->ctrl = 0;
	go(109, 321);
	P->ctrl = 0x20;
	go(111, 0);
	seen(109, 40, 8, "16 lines");
	seen(110, 0, 0, "8 lines again");
	/* "Sprites On Scanline 0": the pre-render line counts as line 5, and fetches what is in OAM2 */
	for (unsigned odd = 0; odd < 2; odd++)
		for (unsigned y = 0; y < 8; y++) {
			one_sprite();
			go(261, 1);
			P->odd = (uint8_t)odd;
			P->found[0] = (uint8_t)y;
			P->found[1] = 2; P->found[2] = 1; P->found[3] = 40;
			go(1, 0);
			if (y > 5)
				seen(0, 0, 0, "line 0, not in range");
			else if (!odd)
				seen(0, 40, 8, "line 0");
			else
				check(nes_picture[0][0] == 21 && !nes_picture[0][1] && nes_picture[0][40] == 21 &&
						nes_picture[0][46] == 21 &&
					!nes_picture[0][47], "line 0 behind the dot that is left out");
		}
	/* 14.9 and "OAM Corruption": a row is written over another one when rendering begins */
	for (unsigned region = NTSC; region <= DENDY; region++)
		for (unsigned on = 0; on < 2; on++) {
			uint8_t oam[256], o2[32];

			warm_power(region);
			any_bytes(P->oam, 256);
			go(on ? 100 : 250, 0);
			P->oam_at = 0x8c;
			P->found_at = 5;
			any_bytes(P->found, 32);
			memcpy(oam, P->oam, 256);
			memcpy(o2, P->found, 32);
			if (on)
				go(100, 3);
			P->mask = 0x10;
			P->shown_in = 1;
			if (!on) {
				go(region == NTSC ? 261 : 311, 1);
				check(!memcmp(oam, P->oam, 256) || region == PAL, "OAM changes before dot 1");
				/* 23.3: the address has moved, but there is no damage */
				if (region == PAL) {
					check(P->oam_at != 0x8c, "PAL: the address stands still");
					continue;
				}
			}
			one_dot();
			if (region != PAL) {
				memcpy(oam + 40, oam + 0x88, 8);
				o2[5] = o2[17];
			}
			if (on)						/* dots 3 and 4 fill OAM2 */
				o2[5] = P->found[5];
			check(!memcmp(oam, P->oam, 256) && !memcmp(o2, P->found, 32), "region %u: damage to OAM",
					region);
		}
}

/* ---------------------------------------------------------------- it does not matter how the time is cut */

typedef struct { int32_t gap; uint8_t reg, v, write; } step_t;
enum { STEPS = 3000 };

static uint32_t pictures_sum;
static void run_program(const step_t *s, unsigned region, unsigned way, uint8_t *got)
{
	uint32_t keep = seed;

	warm_power(region);
	cart.watch = 1;
	memset(nes_picture, 0, sizeof(nes_picture));
	seed = 99;
	any_bytes(P->oam, 256);
	any_bytes(nes.vram, sizeof(nes.vram));
	any_bytes(chr, sizeof(chr));
	for (unsigned i = 0; i < STEPS; i++) {
		int32_t to = now + s[i].gap;

		if (way == 1)
			while (now < to) {
				ppu_to(now);
				ppu_nmi(now++);
			}
		if (way == 2)						/* a picture ends where it wants */
			for (;;) {
				int32_t part_of = any(40) ? to : now + (int32_t)any(50);

				if (part_of >= to)
					break;
				ppu_to(part_of);
				ppu_rebase(part_of);
				to -= part_of;
				now = 0;
			}
		now = to;
		if (s[i].write)
			ppu_write(s[i].reg, s[i].v, now);
		else
			got[i] = ppu_read(s[i].reg, now);
		if (way == 1)
			ppu_nmi(now);
		now++;
	}
	ppu_to(now);
	for (unsigned i = 0; i < 240 * 256; i++)
		pictures_sum = pictures_sum * 31 + nes_picture[i / 256][i % 256];
	seed = keep;
}

static void any_program(unsigned n)
{
	static step_t s[STEPS];
	static uint8_t got[3][STEPS];
	static uint16_t shown[240][256];
	static nes_t first;
	static look_t *kept;
	unsigned region = n % 3, kept_n = 0;
	uint32_t sums[3];

	if (!kept)
		kept = malloc(LOOKS * sizeof(*kept));
	for (unsigned i = 0; i < STEPS; i++) {
		static const uint8_t often[12] = { 0, 1, 1, 2, 3, 4, 5, 6, 6, 7, 7, 7 };

		s[i].gap = (int32_t)(any(8) ? any(4) : any(10) ? any(300) : any(3000));
		s[i].reg = often[any(12)];
		s[i].v = (uint8_t)any(256);
		if (s[i].reg == 1)
			s[i].v |= any(3) ? 0x18 : 0;
		s[i].write = any(3) > 0;
	}
	for (unsigned way = 0; way < 3; way++) {
		memset(got[way], 0, STEPS);
		pictures_sum = 0;
		run_program(s, region, way, got[way]);
		sums[way] = pictures_sum;
		check(ppu_fits(P) || P->dots < -9 || P->dots > 1, "program %u, %u: a state that cannot be", n, way);
		if (way == 0) {
			first = nes;
			kept_n = nlooks;
			memcpy(kept, looks, nlooks * sizeof(*looks));
			memcpy(shown, nes_picture, sizeof(shown));
			check(nlooks < LOOKS, "too many accesses");
			continue;
		}
		check(!memcmp(got[0], got[way], STEPS), "program %u, %u: reads differ", n, way);
		check(sums[way] == sums[0] && !memcmp(shown, nes_picture, sizeof(shown)),
				"program %u, %u: pictures differ", n, way);
		check(nlooks == kept_n, "program %u, %u: %u accesses, not %u", n, way, nlooks, kept_n);
		if (way == 2) {
			for (unsigned i = 0; i < nlooks && i < kept_n; i++)
				looks[i].dot = kept[i].dot = 0;
			P->dots = first.ppu.dots;
			P->phase = first.ppu.phase;
			P->over = first.ppu.over;
		}
		check(!memcmp(looks, kept, nlooks * sizeof(*looks)), "program %u, %u: other accesses", n, way);
		check(!memcmp(&nes, &first, sizeof(nes)), "program %u, %u: the states differ", n, way);
	}
}

/* ---------------------------------------------------------------- line 240, states */

static void test_states(void)
{
	static const struct { size_t at; uint8_t bad; } broken[] = {
#define F(x, v) { offsetof(ppu_t, x), v }
		F(fine, 8), F(second, 2), F(odd, 2), F(phase, 5), F(over, 2), F(warm, 2), F(no_flag, 2), F(on, 2),
				F(shown, 1), F(attr, 4),
		F(attr_next, 4), F(looking, 2), F(left, 4), F(found_at, 32), F(found_full, 2), F(found_zero, 2),
				F(zero, 2), F(left_out, 2),
		F(pal[7], 64),
#undef F
	};
	ppu_t other;

	topic = "states";
	warm_power(NTSC);
	any_bytes(nes.vram, sizeof(nes.vram));
	any_bytes(chr, sizeof(chr));
	any_bytes(P->oam, 256);
	draw(0x1e);
	go(100, 200);
	go(240, 0);
	check(P->over && !P->low && !P->high && !P->attr_low && !P->attr_high && !P->attr_next && !P->tile &&
		!P->attr && !P->pattern_low && !P->pattern_high && !P->oam_byte && !P->looking && !P->left &&
		!P->zero && !P->begun && !P->sprite_y && !P->sprite_tile &&
		!P->waiting[0] && !P->waiting[1] && !P->fetched && !P->found_at && !P->found_full,
		"line 240 does not clean up");
	for (unsigned i = 0; i < 8; i++)
		check(!P->sprite_low[i] && !P->sprite_high[i] && !P->sprite_attr[i] && !P->sprite_x[i],
				"sprite %u stays", i);
	ppu_loaded();
	check(ppu_fits(P), "a good state is refused");
	for (unsigned i = 0; i < sizeof(broken) / sizeof(*broken); i++) {
		other = *P;
		((uint8_t *)&other)[broken[i].at] = broken[i].bad;
		check(!ppu_fits(&other), "byte %zu: a bad state is taken", broken[i].at);
	}
	other = *P; other.line = 262; check(!ppu_fits(&other), "line 262");
	other = *P; other.line = -1; check(!ppu_fits(&other), "line -1");
	other = *P; other.dot = 341; check(!ppu_fits(&other), "dot 341");
	other = *P; other.dot = -1; check(!ppu_fits(&other), "dot -1");
	other = *P; other.pal[20] ^= 1; check(!ppu_fits(&other), "a colour that is two");
	other = *P; other.v = 0x8000; check(!ppu_fits(&other), "v 8000");
	other = *P; other.t = 0x8000; check(!ppu_fits(&other), "t 8000");
	other = *P; other.dots = 100; check(!ppu_fits(&other), "100 dots");
	other = *P; other.phase = 1; check(!ppu_fits(&other), "a phase on NTSC");
	other = *P; other.address = 0x4000; check(!ppu_fits(&other), "address 4000");
	nes.region = PAL;
	other = *P; other.line = 311; other.phase = 4; check(ppu_fits(&other), "line 311 on PAL");
	/* the machine does not notice that nobody looks */
	nes_blind = 1;
	warm_power(NTSC);
	draw(0x1e);
	go(240, 0);
	other = *P;
	nes_blind = 0;
	warm_power(NTSC);
	draw(0x1e);
	go(240, 0);
	check(!memcmp(&other, P, sizeof(other)), "a picture that nobody sees changes something");
}

/* ---------------------------------------------------------------- colours (19 to 21) */

static void parts(unsigned c, int *r, int *g, int *b)
{
	*r = nes_rgb[c] >> 11;
	*g = nes_rgb[c] >> 5 & 63;
	*b = nes_rgb[c] & 31;
}

static double whole(double v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

static void test_colours(void)
{
	/* 20.4: a hue that is switched has the mean level, a size of 0.644 x the distance, and its direction */
	static const double low[4] = { 228, 312, 552, 880 }, high[4] = { 616, 840, 1100, 1100 };
	static const double sine[24] = { 0, 0.258819, 0.5, 0.707107, 0.866025, 0.965926, 1, 0.965926, 0.866025,
			0.707107, 0.5, 0.258819, 0,
		-0.258819, -0.5, -0.707107, -0.866025, -0.965926, -1, -0.965926, -0.866025, -0.707107, -0.5,
				-0.258819 };
	int r, g, b, r2, g2, b2;

	topic = "colours";
	for (unsigned region = NTSC; region <= DENDY; region++) {
		int red = region == NTSC ? 64 : 128, green = 192 - red;

		cart.region = (uint8_t)region;
		colours_make();
		for (unsigned row = 0; row < 4; row++) {
			for (unsigned hue = 1; hue < 13; hue++) {
				/* in steps of 15 degrees: 180 + 30 (hue - 8), for hue >= 1 */
				unsigned at15 = (12 + 2 * (hue + 4)) % 24;
				double y = ((low[row] + high[row]) / 2 - 312) / 788,
						size = STRENGTH * 0.64395 * (high[row] - low[row]) / 788;
				/* and the turn: -12 or -15 degrees */
				double ct = region == PAL ? 0.965926 : 0.978148,
						st = region == PAL ? -0.258819 : -0.207912;
				double c0 = sine[(at15 + 6) % 24], s0 = sine[at15];
				double u = size * (c0 * ct - s0 * st), v = size * (s0 * ct + c0 * st);

				parts(row * 16 + hue, &r, &g, &b);
				check(abs(r - (int)(31 * whole(y + 1.139883 * v) + 0.5)) <= 1 &&
						abs(g - (int)(63 * whole(y - 0.394642 * u - 0.580622 * v) +
					0.5)) <= 1 && abs(b - (int)(31 * whole(y + 2.032062 * u) + 0.5)) <= 1,
							"region %u: $%X%X is %d %d %d", region, row, hue,
					r, g, b);
			}
			for (unsigned e = 0; e < 8; e++) {
				unsigned i = e << 6 | row << 4;

				check(nes_rgb[i + 14] == 0 && nes_rgb[i + 15] == 0,
						"$%XE is not black with emphasis %u", row, e);
				parts(i, &r, &g, &b);
				check(e % 7 || (abs(2 * r - g) <= 1 && abs(r - b) <= 1),
						"$%X0 is not grey with emphasis %u: %d %d %d", row, e, r, g, b);
				parts(i + 13, &r, &g, &b);
				check(e % 7 || (abs(2 * r - g) <= 1 && abs(r - b) <= 1),
						"$%XD is not grey with emphasis %u: %d %d %d", row, e, r, g, b);
			}
		}
		check(nes_rgb[0x20] == 0xffff && nes_rgb[0x30] == 0xffff && nes_rgb[0x1d] == 0 && nes_rgb[0x0d] == 0,
				"white and black");
		/* skies: blue is the strongest by far; skin, brown and ground: red, green, blue in this order; grass */
		for (unsigned i = 0; i < 4; i++) {
			static const uint8_t sky[4] = { 0x21, 0x22, 0x12, 0x11 }, skin[4] = { 0x36, 0x27, 0x17, 0x07 },
					grass[4] = { 0x1a, 0x2a, 0x19, 0x0a };

			parts(sky[i], &r, &g, &b);
			check(b > r + 8 && 2 * b > g + 12 && b > 25 && 2 * r <= g + 5, "sky $%02X is %d %d %d", sky[i],
					r, g, b);
			parts(skin[i], &r, &g, &b);
			check(2 * r > g && g > 2 * b, "$%02X is %d %d %d", skin[i], r, g, b);
			parts(grass[i], &r, &g, &b);
			check(g > 2 * r + 8 && g > 2 * b + 8, "grass $%02X is %d %d %d", grass[i], r, g, b);
		}
		/* 16.4: emphasis darkens the other two */
		parts(0x10, &r, &g, &b);
		parts(0x10 + (unsigned)red, &r2, &g2, &b2);
		check(r2 - r > 2 * (b2 - b) - 2 && g - g2 > 4 && b - b2 > 4 && r2 >= r - 1,
				"emphasis of red: %d %d %d, %d %d %d", r, g, b, r2, g2, b2);
		parts(0x10 + (unsigned)green, &r2, &g2, &b2);
		check(r - r2 > 4 && b - b2 > 4 && g2 >= g - 2, "emphasis of green: %d %d %d, %d %d %d", r, g, b, r2,
				g2, b2);
		parts(0x10 + 256, &r2, &g2, &b2);
		check(r - r2 > 2 && g - g2 > 4 && b2 >= b - 1, "emphasis of blue: %d %d %d, %d %d %d", r, g, b, r2, g2,
				b2);
		parts(0x10 + 448, &r2, &g2, &b2);
		check(r - r2 > 4 && g - g2 > 8 && b - b2 > 4, "all three: %d %d %d", r2, g2, b2);
	}
}

int main(int argc, char **argv)
{
	unsigned many = argc > 1 ? (unsigned)atoi(argv[1]) : 12;

	setvbuf(stdout, NULL, _IOLBF, 0);
	looks = malloc(LOOKS * sizeof(*looks));
	test_clocks();
	test_interrupt();
	test_registers();
	test_2007();
	test_2004();
	test_search();
	test_middle();
	test_sprites();
	test_states();
	test_colours();
	topic = "whole pictures";
	for (unsigned i = 0; i < many; i++) {
		seed = i * 7919 + 1;
		any_picture(i);
	}
	topic = "cuts";
	for (unsigned i = 0; i < many; i++) {
		seed = i * 104729 + 5;
		any_program(i);
	}
	printf("%u checks, %u pictures and %u programs at random: %u faults\n", checks, many, many, faults);
	return faults != 0;
}
