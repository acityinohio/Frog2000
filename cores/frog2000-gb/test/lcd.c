/* SPDX-License-Identifier: MIT
 *
 * test/lcd.c: the picture chip alone, for what the free test programs do not look at.  They know much about single
 * M-cycles; here are the many ways in which things come together:
 * - lines(): thousands of random lines in which nothing is written, against a second way to the same: the end of mode 3
 *   by the formula of facts/lcd.md, chapter 7, and the colours by looking up each of the 160 dots for itself.  The fast
 *   version can do a line in this way, too.
 * - the same program done twice, the second time begun anew at the start of a line, or blind;
 * - what is asked for when, what is closed when, with the numbers of the fact sheet's tables;
 * - what the screen shows when the LCD goes off and on, palettes, the search for objects during a DMA;
 * - a register written in each M-cycle of a line, for each register and machine: all its dots by the tables of chapters
 *   8 and 11, without a model that goes dot by dot.
 * Numbers in brackets are of facts/lcd.md.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include "../lcd.c"

gb_t gb;
cart_t cart;
/* here each colour is its own number, so that nothing can hide */
const uint16_t lcd_grey[4] = { 0x8000, 0x8001, 0x8002, 0x8003 };
uint16_t lcd_rgb(unsigned colour) { return (uint16_t)(colour ^ 0x8000); }

static uint8_t rom[0x8000];
static unsigned hblanks, hblank_dot, hblank_line;
void gb_hblank(void)
{
	hblanks++;
	hblank_dot = L.dot;
	hblank_line = L.line;
}

static unsigned long looks, wrong;
static const char *where = "";
static void is(int line, const char *what, long got, long want)
{
	looks++;
	if (got == want)
		return;
	if (++wrong <= 40)
		printf("line %d: %s%s is %ld (%lx), not %ld (%lx)\n", line, where, what, got, got, want, want);
}
#define IS(got, want) is(__LINE__, #got, (long)(got), (long)(want))

static uint32_t seed = 1;
static unsigned any(unsigned n)			/* 0 to n - 1 */
{
	seed = seed * 1664525u + 1013904223u;
	return (seed >> 8) % n;
}

enum { DMG, CGB, FAST, OLD };			/* OLD: a game for the DMG on a CGB */
static const char *const NAME[] = { "DMG: ", "CGB: ", "CGB, double speed: ", "CGB, DMG game: " };
static void power(int m)
{
	memset(&gb, 0, sizeof(gb));
	cart.rom = rom;
	rom[0x143] = m == CGB || m == FAST ? 0x80 : 0;
	gb.cgb = m != DMG;
	gb.fast = m == FAST;
	gb.dma_at = 161;
	gb_blind = 0;
	lcd_power();
	where = NAME[m];
}
static void to(unsigned line, unsigned dot)		/* that is the next one done */
{
	do
		lcd_step(1);
	while (L.line != line || L.dot != dot);
}
static void noise(uint8_t *p, unsigned n) { while (n--) *p++ = (uint8_t)any(256); }
static void noise_all(void)
{
	noise(gb.vram, 0x4000);
	noise(L.bgp_ram, 64);
	noise(L.obp_ram, 64);
	noise(&L.bgp, 1);
	noise(L.obp, 2);
}

/* ---------------------------------------------------------------- a line by formula */

struct object { uint8_t n, y, x, tile, flags; };
static struct object found[10];
static unsigned nfound;

static void find(void)						/* [10.1] */
{
	nfound = 0;
	for (unsigned i = 0; i < 40 && nfound < 10; i++) {
		const uint8_t *o = gb.oam + 4 * i;

		if (L.line + 16 >= o[0] && L.line + 16 < o[0] + (L.lcdc & 4 ? 16 : 8))
			found[nfound++] = (struct object){ (uint8_t)i, o[0], o[1], o[2], o[3] };
	}
}

/* Does the window start; is there one pixel too many?  y: the Y condition; seen: it was there in this picture */
static int starts(int y) { return y && L.lcdc & 0x20 && L.wx <= (gb.cgb ? 166 : 165); }
static int too_many(int y, int seen)				/* [9.9, 9.16] */
{
	return !gb.cgb && y && seen && !(L.lcdc & 0x20) && L.wx <= 166 && ((L.wx + 1 + L.scx) & 7) == 0;
}

static unsigned longer(int window, int pixel)			/* x of [7] */
{
	const unsigned s = L.scx & 7;
	unsigned x = s + (!window ? 0 : L.wx || !s ? 6 : 7);
	uint8_t done[10] = { 0 }, met[3][32] = { { 0 } };

	if (!gb.cgb && !(L.lcdc & 2))
		return x;
	for (unsigned k = 0; k < nfound; k++) {
		unsigned best = 99, p, t, right = 0;

		for (unsigned i = 0; i < nfound; i++)
			if (!done[i] && (best == 99 || found[i].x < found[best].x))
				best = i;
		done[best] = 1;
		if (found[best].x >= 168)
			continue;
		p = found[best].x + s;
		if (window && found[best].x > L.wx) {		/* [7.4] */
			right = 1;
			p = found[best].x - L.wx - 1u + (L.wx ? 0 : s);
		}
		if (pixel && found[best].x > L.wx) {		/* [7.5] */
			right = 1;
			p = found[best].x - L.wx - 1u;
			p = p < 9 ? p : p - 1 + 64;
		}
		t = p / 8;
		if (p < 9 && right && pixel)
			t = 0;
		else
			p &= 7;
		if (!found[best].x)
			p = 0;
		x += met[right][t] ? 6 : 11 - (p < 5 ? p : 5);
		met[right][t] = 1;
	}
	return x;
}

static uint8_t tile_bits(unsigned bank, unsigned a, unsigned x)	/* colour number of column x in the two bytes at a */
{
	const uint8_t *p = gb.vram + bank * 0x2000 + a;

	return (uint8_t)((p[0] >> (7 - x) & 1) | (p[1] >> (7 - x) & 1) << 1);
}
static uint16_t dot_at(unsigned sx, int window, int pixel)	/* dot sx of the line: what colour? */
{
	const int shades = !gb.cgb || old_game();
	const unsigned s = L.scx & 7;
	unsigned map = L.lcdc & 8 ? 0x1c00 : 0x1800, x = sx + L.scx, y = (L.line + L.scy) & 255;
	unsigned tile, flags, back, front = 0, p = 0, behind = 0, n;
	const uint8_t *ram;
	int best = -1;

	if (window && (int)sx >= L.wx - 7) {			/* [9.5, 9.7] */
		map = L.lcdc & 0x40 ? 0x1c00 : 0x1800;
		x = sx + 7u - L.wx + (L.wx ? 0 : s);
		y = L.window_line;
	} else if (pixel && (int)sx > L.wx - 7)
		x--;
	x &= 255;
	tile = gb.vram[map + y / 8 * 32 + x / 8];
	flags = shades ? 0 : gb.vram[0x2000 + map + y / 8 * 32 + x / 8];
	back = tile_bits(flags >> 3 & 1, (L.lcdc & 0x10 ? tile * 16 : 0x1000u + (unsigned)((int8_t)tile * 16)) +
		2 * (flags & 0x40 ? 7 - y % 8 : y % 8), flags & 0x20 ? 7 - x % 8 : x % 8);
	if (pixel && (int)sx == L.wx - 7)
		back = 0;
	if (shades && !(L.lcdc & 1))				/* [12.1] */
		back = 0;
	for (unsigned k = 0; k < nfound && L.lcdc & 2; k++) {	/* [10] */
		const struct object *o = found + k;
		const int column = (int)sx - (o->x - 8);
		const unsigned high = L.lcdc & 4 ? 16 : 8;
		unsigned row = L.line + 16u - o->y, c;

		if (column < 0 || column > 7)
			continue;
		if (o->flags & 0x40)
			row = high - 1 - row;
		c = tile_bits(shades ? 0 : o->flags >> 3 & 1, (high == 16 ? o->tile & 0xfeu : o->tile) * 16 + 2 * row,
			o->flags & 0x20 ? 7u - (unsigned)column : (unsigned)column);
		if (!c || (best >= 0 && (gb.cgb && !L.opri ? 1 : found[best].x <= o->x)))
			continue;
		best = (int)k;
		front = c;
		behind = o->flags & 0x80;
		p = shades ? o->flags >> 4 & 1 : o->flags & 7;
	}
	if (front && back && L.lcdc & 1 && (behind || flags & 0x80))	/* [12.1, 12.3] */
		front = 0;
	n = front ? front : back;
	if (shades)
		n = (front ? L.obp[p] : L.bgp) >> 2 * n & 3;
	if (!gb.cgb)
		return lcd_grey[n];
	p = 4 * (front ? p : flags & 7) + n;
	ram = front ? L.obp_ram : L.bgp_ram;
	return lcd_rgb((ram[2 * p] | ram[2 * p + 1] << 8) & 0x7fff);
}

static void lines(int m, unsigned count)
{
	power(m);
	to(144, 20);
	while (count--) {
		const int y_was = any(4) != 0;
		const unsigned n = any(144), crowd = any(4);
		unsigned x, window, pixel;
		int y;
		uint16_t want[160];

		if (count % 64 == 0)
			noise_all();
		for (unsigned i = 0; i < 40; i++) {
			gb.oam[4 * i] = (uint8_t)(n + 16 - any(crowd == 3 ? 200 : 20));
			gb.oam[4 * i + 1] = (uint8_t)(crowd == 0 ? any(12) : crowd == 1 ? any(40) : any(180));
			gb.oam[4 * i + 2] = (uint8_t)any(256);
			gb.oam[4 * i + 3] = (uint8_t)any(256);
		}
		L.lcdc = (uint8_t)(0x80 | any(128));
		L.scx = (uint8_t)any(256);
		L.scy = (uint8_t)any(256);
		L.wx = (uint8_t)(any(3) ? any(20) : any(2) ? any(256) : 156 + any(14));
		L.wy = (uint8_t)(any(3) ? any(256) : n);
		L.opri = m == CGB || m == FAST ? any(2) : 1;
		L.stat = 8;
		L.level = 0;
		L.line = (uint8_t)n;
		L.ly = (uint8_t)(n ? n - 1 : 0);
		L.dot = 0;
		L.mode = 0;
		L.window_on = (uint8_t)y_was;
		L.window_line = (uint8_t)(y_was && any(2) ? any(100) : 0);
		gb.iflag = 0;
		lcd_fresh();
		y = y_was || L.wy == n;
		find();
		window = (unsigned)starts(y);
		pixel = (unsigned)too_many(y, L.window_line != 0);
		x = longer((int)window, (int)pixel);
		for (unsigned i = 0; i < 160; i++)
			want[i] = dot_at(i, (int)window, (int)pixel);
		y = L.window_line;

		lcd_step(3);
		IS(L.mode, 0);
		lcd_step(1);
		IS(L.mode, 2);
		lcd_step(79);
		IS(L.mode, 2);
		IS(L.objects, nfound);
		for (unsigned i = 0; i < nfound; i++)
			IS(L.object_n[i] << 16 | L.object_y[i] << 8 | L.object_x[i],
				found[i].n << 16 | found[i].y << 8 | found[i].x);
		hblanks = 0;
		lcd_step(1);
		gb.iflag = 0;
		IS(L.mode, 3);
		lcd_step(171 + x);
		if (L.mode != 3)
			printf("SCX %d WX %d LCDC %02x window %d pixel %d, objects at", L.scx, L.wx, L.lcdc, window,
				pixel);
		for (unsigned i = 0; L.mode != 3 && i < nfound; i++)
			printf(" %d%s", found[i].x, i == nfound - 1 ? "\n" : "");
		IS(L.mode, 3);
		IS(hblanks, 0);
		lcd_step(1);
		IS(L.mode, 0);
		IS(L.objects, 0);
		IS(L.object_n[0] | L.object_y[0] | L.object_x[0] | L.object_x[9], 0);
		IS(gb.iflag, gb.fast ? INT_STAT : 0);
		lcd_step(1);
		IS(hblanks, 1);					/* [m8.13] */
		IS(gb.iflag, INT_STAT);				/* [5.8] */
		IS(L.window_line, (uint8_t)(y + (int)window));
		for (unsigned i = 0; i < 160; i++)
			if (gb_picture[n][i] != want[i]) {
				printf("SCX %d WX %d LCDC %02x: ", L.scx, L.wx, L.lcdc);
				is(__LINE__, "a dot", i << 16 | gb_picture[n][i], i << 16 | want[i]);
				break;
			} else
				looks++;
		lcd_step(456 - 258 - x + 3);
		IS(L.mode, n == 143 || n < 143 ? 0 : 1);
	}
}

/* ---------------------------------------------------------------- the same again, begun anew or blind */

static uint16_t kept[144][160];
static gb_t end;
static void keep(void)
{
	end = gb;
	for (unsigned y = 0; y < 144; y++)
		memcpy(kept[y], gb_picture[y], sizeof(kept[y]));
}
static int same_state(void) { return !memcmp(&end, &gb, offsetof(gb_t, sram)); }
static unsigned same_lines(void)
{
	unsigned n = 0;

	for (unsigned y = 0; y < 144; y++)
		n += !memcmp(kept[y], gb_picture[y], sizeof(kept[y]));
	return n;
}

/* Something else is drawn, and then gb is as it was: only lcd_fresh() says so */
static void disturb(void)
{
	static uint32_t own = 77;
	const uint32_t was = seed, calls = hblanks;
	const gb_t save = gb;
	const uint8_t was_last = last, was_going = last_goes_on, was_blind = gb_blind;	/* only colours */

	seed = own;
	noise(gb.oam, 160);
	L.line = (uint8_t)any(144);
	L.dot = 0;
	gb_blind = 1;
	lcd_fresh();
	lcd_step(90 + any(600));
	own = seed;
	seed = was;
	gb = save;
	last = was_last;
	last_goes_on = was_going;
	gb_blind = was_blind;
	hblanks = calls;
	lcd_fresh();
}

/* Two pictures of a program that writes at random.  often: in one of so many places where a run can end, disturb() */
static void program(int m, uint32_t start, unsigned often, int blind)
{
	static const uint8_t regs[] = { 0x40, 0x40, 0x41, 0x42, 0x43, 0x43, 0x45, 0x47, 0x48, 0x49, 0x4a, 0x4b, 0x4b };
	const unsigned per = m == FAST ? 2 : 4;
	unsigned place = 0;

	power(m);
	gb_blind = (uint8_t)blind;
	seed = start;
	noise_all();
	noise(gb.oam, 160);
	to(144, per + 3);
	for (unsigned clock = 0; clock < 2 * DOTS_FRAME || L.line < 144; clock += per) {
		const unsigned r = any(40);
		unsigned a = 0xff00, v = any(256);

		if (gb.dma_wait && !--gb.dma_wait)
			gb.dma_at = 0;
		if (gb.dma_at < 161 && ++gb.dma_at < 161)
			gb.oam[gb.dma_at - 1] = (uint8_t)any(200);
		if (r < sizeof(regs) && any(3) == 0)
			a += regs[r];
		if (a == 0xff40)
			v = L.lcdc ^ 1u << any(7);
		if (a == 0xff45 || a == 0xff4a)
			v %= 154;
		if (a > 0xff00)
			lcd_write((uint16_t)a, (uint8_t)v);
		else
			lcd_step(per);
		if (r == 20)
			lcd_write((uint16_t)(0x8000 + any(0x2000)), (uint8_t)v);
		if (r == 21)
			lcd_write((uint16_t)(0xfe00 + any(0xa0)), (uint8_t)v);
		if (r == 22 && any(20) == 0)
			gb.dma_wait = 2;
		if (r == 23 && gb.cgb)
			lcd_write((uint16_t)(0xff68 + any(4)), (uint8_t)v);
		if (r == 24 && gb.cgb)
			lcd_write(0xff4f, (uint8_t)v);
		if (often && (L.dot < 80 || L.line >= 144) && place++ % often == 0)
			disturb();
	}
	gb_blind = 0;
}

static void again(void)
{
	for (int m = DMG; m <= OLD; m++)
		for (uint32_t start = 1; start < 10; start++) {
			unsigned calls;

			hblanks = 0;
			program(m, start, 0, 0);
			calls = hblanks;
			keep();
			hblanks = 0;
			program(m, start, 13, 0);
			IS(same_state(), 1);
			IS(same_lines(), 144);
			IS(hblanks, calls);
			for (unsigned y = 0; y < 144; y++)
				for (unsigned x = 0; x < 160; x++)
					gb_picture[y][x] = kept[y][x] = 0x1234;
			hblanks = 0;
			program(m, start, 0, 1);
			IS(same_state(), 1);
			IS(same_lines(), 144);				/* nothing was drawn */
			IS(hblanks, calls);
		}
}

/* ---------------------------------------------------------------- when: one picture with one thing to ask for */

/* the STAT bit of IF is set in this dot */
static int rises(int m, unsigned stat, unsigned lyc, unsigned n, unsigned d)
{
	const int shown = n < 144, mode0 = shown && d == (m == FAST ? 256u : 257u);
	const int mode2 = n == 0 ? d == 4 : n <= 144 && d == 2, mode1 = n == 144 && d == 4;
	const int same = lyc ? n == lyc && d == 4 : n == 153 && d == 12;

	switch (stat) {
	case 0x08: return mode0;
	case 0x10: return mode1;
	case 0x20: return mode2;
	case 0x40: return same;
	/* two of them: the line does not go down between [5.1] */
	case 0x28: return mode0 || (mode2 && !n);
	case 0x18: return mode0;
	case 0x30: return mode2 && n;
	case 0x48: return (mode0 && n != lyc) || (same && (lyc > 144 || !lyc));
	case 0x60: return (mode2 && n != lyc + 1 && (n || lyc)) || (same && (lyc > 144 || !lyc));
	case 0x50: return m == DMG || lyc != 143 ? (mode1 && lyc != 144) || (same && lyc <= 144 && lyc) : same;
	default: return 0;
	}
}
static void asked(void)
{
	static const uint8_t stats[] = { 0x08, 0x10, 0x20, 0x40, 0x28, 0x18, 0x30, 0x48, 0x60, 0x50, 0 };
	static const uint8_t lycs[] = { 0, 1, 50, 143, 144, 145, 152, 153, 154, 255 };

	for (int m = DMG; m <= FAST; m++)
		for (unsigned i = 0; i < sizeof(stats) * sizeof(lycs); i++) {
			const unsigned stat = stats[i % sizeof(stats)], lyc = lycs[i / sizeof(stats)];

			power(m);
			L.stat = (uint8_t)stat;
			L.lyc = (uint8_t)lyc;
			to(143, 100);
			for (unsigned k = 0; k < DOTS_FRAME; k++) {
				gb.iflag = 0;
				lcd_step(1);
				if (gb.iflag != (L.line == 144 && L.dot == 4 ? INT_VBLANK : 0) +
				    (rises(m, stat, lyc, L.line, L.dot) ? INT_STAT : 0)) {
					printf("STAT %02x LYC %d line %d dot %d: ", stat, lyc, L.line, L.dot);
					is(__LINE__, "IF", gb.iflag, rises(m, stat, lyc, L.line, L.dot) ? INT_STAT : 0);
				}
				looks++;
			}
		}
}

/* LY, the mode and LY = LYC, read behind each dot of a picture [2.8, 3.1 to 3.9] */
static void seen(void)
{
	for (int m = DMG; m <= FAST; m++) {
		power(m);
		to(153, 455);
		for (unsigned k = 0; k < DOTS_FRAME; k++) {
			const unsigned n = k / 456, d = k % 456, before = n ? n - 1 : 0;
			const unsigned zero = m == DMG ? 4 : m == CGB ? 8 : 7;
			unsigned ly = d < 2 ? before : n, mode, other;

			lcd_step(1);
			if (n == 153 && d >= zero)
				ly = 0;
			if (m != DMG && n && d == (m == FAST ? 1 : 2))
				ly = n & before;
			if (n >= 144)
				mode = n > 144 || d >= 4;
			else if (d < 4)
				mode = !n && (m != DMG || d < 2);
			else
				mode = d < 84 ? 2 : d < 256 ? 3 : 0;
			IS(lcd_read(0xff44), ly);
			IS(lcd_read(0xff41) & 0xfb, 0x80 | mode);
			/* which LYC would be the same one? */
			other = d >= 4 || !n ? n : m == DMG && d >= 2 ? 999 : before;
			if (n == 153 && d >= 12)
				other = 0;
			else if (n == 153 && d >= 8 && m == DMG)
				other = 999;
			for (unsigned i = 0; i < 2; i++) {
				L.lyc = (uint8_t)(i ? n : before);
				look();
				IS(lcd_read(0xff41) >> 2 & 1, L.lyc == other);
			}
			L.lyc = (uint8_t)other;
			look();
			IS(lcd_read(0xff41) >> 2 & 1, other < 999);
		}
	}
}

/* ---------------------------------------------------------------- what is closed [6] */

static void locks(void)
{
	/* first and last M-cycle: OAM read, OAM write, video read, video write; with a hole in the second on the DMG */
	static const uint8_t from[][4] = { { 0, 1, 20, 21 }, { 0, 0, 21, 21 }, { 0, 0, 41, 41 } };
	/* the same for line 0* */
	static const uint8_t first[][4] = { { 21, 21, 21, 21 }, { 21, 21, 22, 21 }, { 42, 41, 42, 42 } };

	for (int m = DMG; m <= FAST; m++)
		for (unsigned part = 0; part < 3; part++) {		/* line 9, line 0*, line 9 with SCX 3 */
			const unsigned per = m == FAST ? 2 : 4, all = 456 / per;

			for (unsigned c = part == 1 ? 8 / per : 0; c < all; c++) {
				const unsigned open = m != FAST ? 64 : 127 + part;
				uint8_t closed[4];

				power(m);
				L.scx = part == 2 ? 3 : 0;
				if (part == 1) {
					lcd_write(0xff40, 0);
					lcd_write(0xff40, 0x91);
					IS(L.dot, m == FAST ? 6 : 7);		/* [2.4, 2.5] */
				} else
					to(9, per == 2 ? 2 : 3);
				lcd_step(part == 1 ? c * per + per - (m == FAST ? 0 : 1) - L.dot : c * per);
				for (unsigned k = 0; k < 4; k++) {
					closed[k] = c >= (part == 1 ? first : from)[m][k] && c < open;
					if (m == DMG && part != 1 && k == 1 && c == 20)
						closed[k] = 0;
				}
				if (m == CGB && part == 2 && c == 64)		/* [6.5] */
					closed[0] = 1;
				gb.oam[7] = gb.vram[0x1234] = 0x55;
				IS(lcd_read(0xfe07), closed[0] ? 0xff : 0x55);
				IS(lcd_read(0xfea3), closed[0] ? 0xff : m == DMG ? 0 : 0xaa);	/* [6.6, m2.8, m2.10] */
				IS(lcd_read(0xfef3), closed[0] ? 0xff : m == DMG ? 0 : 0xff);
				IS(lcd_read(0x9234), closed[2] ? 0xff : 0x55);
				lcd_write(0xfe07, 0xaa);
				lcd_write(0x9234, 0xaa);
				IS(gb.oam[7], closed[1] ? 0x55 : 0xaa);
				IS(gb.vram[0x1234], closed[3] ? 0x55 : 0xaa);
			}
		}
	power(DMG);
	lcd_write(0xff40, 0);
	gb.oam[7] = gb.vram[0x1234] = 0x55;
	IS(lcd_read(0xfe07) + lcd_read(0x9234), 0xaa);
}

static void palettes(void)				/* [1.6] */
{
	power(CGB);
	lcd_write(0xff68, 0xfe);
	IS(lcd_read(0xff68), 0xfe);
	lcd_write(0xff69, 0x11);
	lcd_write(0xff69, 0x22);
	lcd_write(0xff69, 0x33);
	IS(lcd_read(0xff68), 0xc1);
	IS(L.bgp_ram[62], 0x11);
	IS(L.bgp_ram[63], 0x22);
	IS(L.bgp_ram[0], 0x33);
	lcd_write(0xff6a, 0x3f);
	lcd_write(0xff6b, 0x44);
	lcd_write(0xff6b, 0x45);
	IS(lcd_read(0xff6a), 0x7f);
	IS(L.obp_ram[63], 0x45);
	IS(lcd_read(0xff6b), 0x45);
	to(5, 100);
	lcd_write(0xff6a, 0x80);
	L.obp_ram[0] = L.obp_ram[1] = 0x66;
	IS(lcd_read(0xff6b), 0xff);
	lcd_write(0xff6b, 0x77);
	IS(lcd_read(0xff6a), 0xc1);			/* it counts, and the byte is lost */
	IS(L.obp_ram[0], 0x66);
	IS(lcd_read(0xff69), 0xff);
	to(5, 300);
	IS(lcd_read(0xff6b), 0x66);
	lcd_write(0xff4f, 0xff);
	IS(lcd_read(0xff4f), 0xff);
	lcd_write(0x8001, 0x12);
	IS(gb.vram[0x2001], 0x12);
	lcd_write(0xff4f, 0);
	IS(lcd_read(0xff4f), 0xfe);
	IS(lcd_read(0x8001), 0);
	lcd_write(0xff6c, 0xff);
	IS(lcd_read(0xff6c), 0xff);
	IS(L.opri, 1);
	lcd_write(0xff41, 0xff);
	IS(lcd_read(0xff41) & 0xf8, 0xf8);
	lcd_write(0xff44, 77);
	IS(lcd_read(0xff44), 5);
}

/* ---------------------------------------------------------------- the LCD goes off and on [4, 13] */

static int all_white(void)
{
	for (unsigned y = 0; y < 144; y++)
		for (unsigned x = 0; x < 160; x++)
			if (gb_picture[y][x] != (gb.cgb ? lcd_rgb(0x7fff) : lcd_grey[0]))
				return 0;
	return 1;
}
static void off_and_on(void)
{
	for (int m = DMG; m <= FAST; m++) {
		unsigned was;

		power(m);
		gb_new = 0;
		memset(gb.vram, 0xff, 16);
		L.bgp = 0xe4;
		L.bgp_ram[6] = 0;
		to(0, 10);
		lcd_step(DOTS_FRAME);
		gb_new = 0;
		to(144, 3);
		IS(gb_new, 0);
		lcd_step(1);
		IS(gb_new, 1);
		IS(all_white(), 0);
		lcd_write(0xff4a, 30);
		L.lyc = 40;
		to(60, 120);
		gb_new = 0;
		hblanks = 0;
		gb.iflag = 0;
		IS(L.window_on, 1);
		lcd_write(0xff40, 0x93);
		IS(hblanks, 0);
		lcd_write(0xff40, 0x13);
		IS(hblanks, 1);					/* [m8.16] */
		IS(L.line | L.dot | L.mode | L.ly | L.window_on | L.window_line | L.first, 0);
		IS(L.objects | L.object_x[0], 0);
		IS(L.same, 0);
		lcd_step(4);
		IS(gb_new, 1);
		IS(all_white(), 1);
		gb_new = 0;
		lcd_step(1000);
		IS(gb_new, 0);					/* it was white already */
		IS(L.dot, 0);
		lcd_write(0xff45, 0);				/* LYC is not compared [4.2] */
		IS(L.same, 0);
		gb.iflag = 0;
		L.stat = 0x40;
		lcd_write(0xff40, 0x93);
		IS(hblanks, 1);
		IS(L.same, 1);
		IS(gb.iflag, INT_STAT);				/* [4.3] */
		IS(L.first, 1);
		IS(lcd_read(0xff41) & 7, 4);
		was = hblanks;
		for (unsigned i = L.dot; i < 260; i++) {	/* line 0* [4.4] */
			lcd_step(1);
			IS(L.mode, L.dot < 86 || L.dot >= 258 ? 0 : 3);
			IS(L.objects, 0);
		}
		IS(hblanks, was + 1);
		IS(hblank_dot, 259);
		to(143, 400);
		IS(gb_new, 0);
		IS(all_white(), 1);
		to(144, 4);
		IS(gb_new, 0);					/* white, as it was [13.6] */
		IS(all_white(), 1);
		IS(L.first, 0);
		to(0, 4);
		IS(L.mode, 2);
		to(144, 4);
		IS(gb_new, 1);
		IS(all_white(), 0);
		IS(hblanks, was + 288);
		/* off in the first picture, and LYC the same */
		lcd_write(0xff40, 0);
		lcd_write(0xff40, 0x91);
		lcd_write(0xff45, 0);
		IS(L.same, 1);
		lcd_write(0xff40, 0);
		IS(L.same, 1);					/* it stays as it was [4.2] */
		IS(L.first, 0);
		IS(hblanks, was + 290);
		memset(gb_picture[5], 0, 2 * 160);		/* STOP has made it black */
		gb_picture[0][0] = 0;
		lcd_step(4);
		IS(all_white(), 1);
	}
}

/* ---------------------------------------------------------------- objects: the search goes on for 80 dots */

static void searching(void)
{
	for (int m = DMG; m <= FAST; m++)
		for (unsigned d = 3; d < 84; d++) {	/* a DMA runs up to this dot, or the size is new behind it */
			const unsigned first = d < 5 ? 0 : (d - 5) / 2 + 1;
			unsigned n;

			power(m);
			for (unsigned i = 0; i < 40; i++) {
				gb.oam[4 * i] = 50 + 16 - 10;		/* only in the line if they are tall */
				gb.oam[4 * i + 1] = (uint8_t)(200 - i);
			}
			to(50, 3);
			L.lcdc |= TALL;
			if (d % 2)
				gb.dma_at = (uint8_t)(d + 76);		/* up to 159 */
			else
				gb.dma_wait = 1;
			lcd_step(d - 3);
			gb.dma_at = d & 4 ? 160 : 161;
			gb.dma_wait = d & 4 ? 2 : 0;
			lcd_step(83 - d);
			n = 40 - first > 10 ? 10 : 40 - first;
			IS(L.objects, n);
			if (n) {
				IS(L.object_n[0], first);
				IS(L.object_y[n - 1], 56);
				IS(L.object_x[n - 1], 200 - (first + n - 1));
			}
			to(51, 3);
			gb.dma_wait = 0;
			gb.dma_at = 161;
			L.lcdc &= (uint8_t)~TALL;
			for (unsigned i = 0; i < 40; i++)
				gb.oam[4 * i] = 51 + 16 - 10;
			lcd_step(d - 3);
			L.lcdc |= TALL;
			lcd_step(83 - d);
			IS(L.objects, n);
			IS(L.object_n[0], n ? first : 0);
		}
	/* in mode 3 the tile and the attributes are the word that the DMA writes [6.8] */
	for (unsigned k = 0; k < 3; k++) {
		power(CGB);
		memset(gb.vram + 16 * 7, 0xff, 16);
		gb.oam[0] = 30 + 16;
		gb.oam[1] = 20;
		gb.oam[30] = gb.oam[4] = 7;
		gb.oam[31] = 5;
		L.lcdc |= OBJECTS;
		L.obp_ram[5 * 8 + 6] = 0x21;
		L.obp_ram[5 * 8 + 7] = 0x43;
		L.obp_ram[6] = 0x65;
		L.obp_ram[7] = 0x07;
		to(144, 4);					/* the first picture is over */
		to(30, 84);
		if (k == 0)
			gb.dma_at = 30;
		if (k == 1)
			gb.dma_at = 31;
		if (k == 2) {
			gb.oam[2] = 7;
			gb.dma_at = 160;
		}
		lcd_step(200);
		IS(gb_picture[30][11], lcd_rgb(0x7fff));
		IS(gb_picture[30][12], lcd_rgb(k < 2 ? 0x4321 : 0x0765));
		IS(gb_picture[30][19], lcd_rgb(k < 2 ? 0x4321 : 0x0765));
		IS(gb_picture[30][20], lcd_rgb(0x7fff));
	}
}

/* ---------------------------------------------------------------- written in the middle of mode 3 [11.1] */

static void middle(void)
{
	for (int m = DMG; m <= FAST; m++) {
		const unsigned per = m == FAST ? 2 : 4, end_dot = m == FAST ? 2 : 3;

		for (unsigned c = 80 / per; c < 250 / per; c++) {
			unsigned bad = 0, hit;

			/* BGP: dot x of the screen leaves in dot 96 + x; the DMG has old | new in the first one */
			if (m == DMG) {
				power(m);
				memset(gb.vram, 0xff, 16);
				L.bgp = 0x40;
				L.line = 20;
				L.dot = 0;
				lcd_fresh();
				lcd_step(c * 4 - 1);
				lcd_write(0xff47, 0x80);
				lcd_step(280 - L.dot);
				for (unsigned x = 0; x < 160; x++) {
					const unsigned d = 96 + x;
					const unsigned want = d < 4 * c + 1 ? 1 : d == 4 * c + 1 && x ? 3 : 2;

					bad += gb_picture[20][x] != lcd_grey[want];
				}
				IS(bad, 0);
			}
			/* LCDC bit 1 and OBP: an object at 12 to 19, which leaves in the dots 115 to 122 */
			for (unsigned k = 0; k < 2; k++) {
				const unsigned n = m == FAST ? 2 - !k : k ? 1 : m == DMG ? 2 : 3;

				if (k && m != DMG)
					continue;
				power(m);
				L.lcdc |= OBJECTS;
				memset(gb.vram + 16, 0xff, 16);
				gb.oam[0] = 36;
				gb.oam[1] = 20;
				gb.oam[2] = 1;
				L.obp[0] = 0x40;
				L.obp_ram[6] = L.obp_ram[7] = 0x12;
				L.line = 20;
				L.dot = 0;
				lcd_fresh();
				lcd_step(c * per + end_dot - per);
				lcd_write(k ? 0xff48 : 0xff40, k ? 0x80 : 0x91);
				lcd_step(280 - L.dot);
				bad = 0;
				for (unsigned x = 12; x < 20; x++) {
					const int new = 103 + x >= per * c + end_dot + 1 - per + n + (m == FAST && !k);
					const uint16_t old_one = m == DMG ? lcd_grey[1] : lcd_rgb(0x1212);
					const uint16_t new_one = m != DMG ? lcd_rgb(0x7fff) : lcd_grey[k ? 2 : 0];

					bad += gb_picture[20][x] != (new ? new_one : old_one);
				}
				if (m != DMG || c * per > 100)	/* before that, the DMG does not fetch it: see below */
					IS(bad, 0);
			}
			/* the window starts in the dot 89 + WX, if WX, WY and LCDC bit 5 are right by then */
			for (unsigned wx = 1; wx < 100; wx += 7)
				for (unsigned k = 0; k < 3; k++) {
					static const uint8_t from[3][3] = { { 3, 2, 1 }, { 4, 2, 3 }, { 2, 2, 2 } };
					const unsigned n = from[m][k];

					hit = 89 + wx;
					power(m);
					L.lcdc |= k == 2 ? 0 : WINDOW;
					L.wx = (uint8_t)(k ? wx : 200);
					L.window_on = k != 1;
					L.wy = k == 1 ? 90 : 20;
					L.line = 20;
					L.dot = 0;
					lcd_fresh();
					lcd_step(c * per + end_dot - per);
					lcd_write((uint16_t)(k == 0 ? 0xff4b : k == 1 ? 0xff4a : 0xff40),
						(uint8_t)(k == 0 ? wx : k == 1 ? 20 : 0xb1));
					lcd_step(280 - L.dot);
					IS(L.window_line, c * per + end_dot + 1 - per + n <= hit);
				}
		}
	}
}

/* A register is written in each M-cycle of a line of the background: what has each of its dots to be?  By the dots of
 * [8.5]: the number of tile n is read in dot 89 + 8n, its planes 2 and 4 dots later, and its first pixel leaves in dot
 * 96 + 8n.  held: an object at X = 3 holds all that up for 8 dots, one at X = 0 for 11 [10.6, 10.8], but not the
 * reads of tile 0 */
static uint8_t tiles[0x2000];
static struct { unsigned m, reg, old, new, from, held; } put;	/* from: the dot from which the new value counts */

static unsigned value(unsigned reg, unsigned dot)
{
	if (put.reg != reg)
		return reg == 0x40 ? 0x93 : 0;
	return dot < put.from ? put.old : put.new;
}
static int number_at(unsigned x)				/* the colour number in this dot; -1: nobody knows */
{
	const unsigned m = put.m, s = put.reg == 0x43 ? put.old & 7 : 0, n = (x + s) / 8, bit = 7 - (x + s) % 8;
	const unsigned leaves = 96 + s + x + put.held + (m == DMG && !x);			/* [11.4] */
	const unsigned reads = 89 + 8 * n + (n ? put.held : 0), gone = reads - (m != DMG) - 88;	/* [8.9] */
	const unsigned column = ((gone > s + put.held ? gone - s - put.held : 0) + value(0x43, reads)) / 8 & 31;
	unsigned row = (20 + value(0x42, reads)) & 255, colour = 0;
	const unsigned tile = tiles[(value(0x40, reads) & 8 ? 0x1c00 : 0x1800) + row / 8 * 32 + column];

	for (unsigned p = 0; p < 2; p++) {
		const unsigned dot = reads + 2 + 2 * p, low = value(0x40, dot) & 0x10;
		unsigned byte;

		if (m == DMG)
			row = (20 + value(0x42, dot)) & 255;					/* [11.6] */
		byte = tiles[(low || tile > 127 ? 0 : 0x1000) + tile * 16 + row % 8 * 2 + p];
		if (dot == put.from && (m == CGB || m == OLD) && low != (value(0x40, dot - 1) & 0x10)) {
			if (low && (!n || !put.held))
				return -1;
			byte = low ? tiles[16 + 2 * 3 + 1] : tile;				/* [11.9, 11.10] */
		}
		colour |= (byte >> bit & 1) << p;
	}
	return (m == DMG || m == OLD) && !(value(0x40, leaves) & 1) ? 0 : (int)colour;		/* [12.1] */
}
static void background(void)
{
	static const struct { uint8_t reg, old, new, n[4]; } what[] = {	/* n: of [11.1], for the four machines */
		{ 0x43, 0x00, 0x58, { 2, 4, 2, 4 } },
		{ 0x43, 0x05, 0x5c, { 2, 4, 2, 4 } },
		{ 0x42, 0x03, 0x86, { 2, 4, 2, 4 } },
		{ 0x40, 0x93, 0x9b, { 2, 4, 2, 4 } },
		{ 0x40, 0x83, 0x93, { 2, 3, 2, 3 } },
		{ 0x40, 0x93, 0x83, { 2, 3, 2, 3 } },
		{ 0x40, 0x93, 0x92, { 2, 3, 2, 3 } },
	};

	noise(tiles, sizeof(tiles));
	for (unsigned k = 16; k < 32; k++)
		tiles[k] &= 0xf8;			/* the object: what is on the screen of it is empty */
	for (unsigned i = 0; i < 8 * sizeof(what) / sizeof(*what); i++) {
		const unsigned m = i / 2 % 4, per = m == FAST ? 2 : 4, reg = what[i / 8].reg, old = what[i / 8].old;

		for (unsigned c = (old == 5 ? 108 : 76) / per; c < 290 / per; c++) {
			const unsigned first = c * per + (m == FAST);			/* dot of this M-cycle [2.5] */
			unsigned bad = 0;

			power((int)m);
			memcpy(gb.vram, tiles, sizeof(tiles));
			L.lcdc = 0x93;
			L.bgp = 0xe4;
			for (unsigned k = 0; k < 8; k++)
				L.bgp_ram[k] = (uint8_t)(0x11 * k);
			gb.oam[0] = i & 1 ? 20 + 16 - 3 : 0;
			gb.oam[1] = old == 5 ? 0 : 3;
			gb.oam[2] = 1;
			*(reg == 0x43 ? &L.scx : reg == 0x42 ? &L.scy : &L.lcdc) = (uint8_t)old;
			L.line = 20;
			L.dot = 0;
			lcd_fresh();
			lcd_step(first - 1);
			lcd_write((uint16_t)(0xff00 | reg), what[i / 8].new);
			lcd_step(300 - L.dot);
			put.m = m;
			put.reg = reg;
			put.old = old;
			put.new = what[i / 8].new;
			put.from = first + what[i / 8].n[m];
			put.held = i & 1 ? 11u - gb.oam[1] : 0;
			for (unsigned x = 0; x < 160; x++) {
				const int n = number_at(x);
				const unsigned k = 2u * (unsigned)n;

				if (n >= 0)
					bad += gb_picture[20][x] != (m == DMG ? lcd_grey[n] :
						lcd_rgb((0x1100 * (k + 1) | 0x11 * k) & 0x7fff));
			}
			if (bad && wrong < 40)
				printf("FF%02x = %02x in the M-cycle from dot %u: ", reg, what[i / 8].new, first);
			IS(bad, 0);
		}
	}
}

/* LCDC bit 1 in each M-cycle around an object at X = 20: it is met in dot 108, the background's fetch needs one dot
 * more, then come its 6 dots [10.6].  The DMG looks at the bit in the first two of these dots, and from the dot behind
 * the one in which the write begins; a CGB never does [10.12 to 10.14] */
static void object_switch(void)
{
	for (unsigned i = 0; i < 8; i++) {
		const unsigned m = i / 2, per = m == FAST ? 2 : 4;
		const int on = i & 1;

		for (unsigned c = 76 / per; c < 140 / per; c++) {
			const unsigned first = c * per + (m == FAST), from = first + (m & 1 ? 3 : 2);
			const int met = m != DMG || (first + 1 <= 108) == on;
			const int done = met && (m != DMG || on || first + 1 > 109);
			const unsigned held = (unsigned)met + (done ? 6 : 0);
			unsigned bad = 0;

			power((int)m);
			memset(gb.vram + 16, 0xff, 16);
			gb.oam[0] = 20 + 16;
			gb.oam[1] = 20;
			gb.oam[2] = 1;
			L.obp_ram[6] = L.obp_ram[7] = 0x12;
			L.lcdc = on ? 0x91 : 0x93;
			L.line = 20;
			L.dot = 0;
			lcd_fresh();
			lcd_step(first - 1);
			lcd_write(0xff40, on ? 0x93 : 0x91);
			if (L.dot < 120)
				lcd_step(120 - L.dot);
			while (L.mode == 3)
				lcd_step(1);
			IS(L.dot, 256 + held);
			for (unsigned x = 0; x < 160; x++) {
				const int seen = done && x >= 12 && x < 20 && (96 + x + held >= from) == on;

				bad += (gb_picture[20][x] == (m == DMG ? lcd_grey[3] : lcd_rgb(0x1212))) != seen;
			}
			IS(bad, 0);
		}
	}
}

/* DMG: a write to STAT asks as if FF had come first, if one of the three sources is there [5.11] */
static void stat_writes(void)
{
	static const struct { uint8_t line, lyc; uint16_t dot; uint8_t asks; } at[] = {
		{ 20, 99, 39, 0 }, { 20, 99, 199, 0 }, { 20, 99, 299, 1 }, { 20, 20, 39, 1 }, { 20, 20, 199, 1 },
		{ 150, 99, 99, 1 }, { 0, 99, 39, 0 } };

	for (int m = DMG; m <= CGB; m++)
		for (unsigned i = 0; i < sizeof(at) / sizeof(*at); i++) {
			power(m);
			L.lyc = at[i].lyc;
			to(at[i].line, at[i].dot);
			gb.iflag = 0;
			lcd_write(0xff41, 0);
			IS(gb.iflag, m == DMG && at[i].asks ? INT_STAT : 0);
			IS(L.stat, 0);
			gb.iflag = 0;
			lcd_write(0xff41, 0x40);
			IS(gb.iflag & INT_STAT, (m == DMG && at[i].asks) || at[i].lyc == at[i].line ? INT_STAT : 0);
		}
}

static void begins(void)				/* [1.7, 1.8] */
{
	power(DMG);
	IS(lcd_read(0xff40), 0x91);
	IS(lcd_read(0xff41), 0x85);
	IS(lcd_read(0xff44), 0);
	IS(lcd_read(0xff47), 0xfc);
	IS(L.line, 153);
	IS(L.dot, 399);
	power(CGB);
	IS(L.bgp_ram[0] | L.bgp_ram[63] << 8, 0x7fff);
	IS(lcd_read(0xff41), 0x85);
}

int main(void)
{
	for (int m = DMG; m <= OLD; m++)
		lines(m, 8000);
	again();
	asked();
	seen();
	locks();
	palettes();
	off_and_on();
	searching();
	middle();
	background();
	object_switch();
	stat_writes();
	begins();
	printf("lcd: %lu looks, %lu wrong\n", looks, wrong);
	return wrong != 0;
}
