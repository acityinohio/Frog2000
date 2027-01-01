/* SPDX-License-Identifier: MIT
 *
 * test/painter.c: painter.c beside a plain painter that finds each dot by itself, as Pandocs say it ("Tile Data", "Tile
 * Maps", "OAM", "Palettes", "LCDC", "Scrolling", "Window") and facts/lcd.md, whose numbers stand in brackets.
 *
 * A story is a machine with made-up memory in which things change, a lot or a little, and lines that are drawn in
 * between, one or many at a time.  In a calm story the same lines are drawn with the same registers in each picture,
 * as in a game: there painter.c must find out what is still to be seen from the picture before.  Now and then somebody
 * else draws in the picture.  After each step all dots of it must be right, also those of lines that were not to be
 * drawn, and nothing around gb_shown may be touched.  One line in four is drawn by lcd.c, too, dot by dot, and what the
 * plain painter says must be the same.
 *
 * painter.sh builds it, for this computer and for the console's processor.
 * No source of an emulator was read for it.
 *
 *   painter [STORIES [FIRST]]	FIRST: the number of the first one; each is the same every time
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../painter.c"		/* and not only fast.h: see poison() */
#include "../lcd_rgb.c"

gb_t gb __attribute__((aligned(0x1000)));

/* Nobody may write in front of the picture or behind it: the compiler's checks see that, or else this */
#ifdef __SANITIZE_ADDRESS__
struct gb_shown gb_shown __attribute__((aligned(16)));
static int spilled(void) { return 0; }
#else
struct { uint32_t front[64]; struct gb_shown shown; uint32_t behind[256]; } around __attribute__((aligned(16)));
__asm__(".globl gb_shown\n.set gb_shown, around + 256");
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

/* lcd.c, the judge of the core.  Its picture has another name: see painter.sh */
extern struct gb_shown judge_shown;
static uint8_t rom[0x200] = { [0x143] = 0x80 };		/* a game for the CGB, if there is one */
cart_t cart = { .rom = rom };
void gb_hblank(void) { }

static uint32_t seed;
static uint32_t rnd(void)			/* xorshift, G. Marsaglia 2003 */
{
	seed ^= seed << 13, seed ^= seed >> 17, seed ^= seed << 5;
	return seed;
}
static unsigned below(unsigned n) { return (rnd() >> 4) % n; }
static unsigned one_in(unsigned n) { return !below(n); }

/* ---------------------------------------------------------------- the plain painter */

static uint16_t right[GB_HEIGHT][GB_WIDTH];	/* what should be seen */
static unsigned long behind, hidden, crowds;

/* dot x, y of the tile at this address of a bank: 0-3 */
static unsigned dot_of(unsigned bank, unsigned a, unsigned x, unsigned y)
{
	const uint8_t *t = gb.vram + 0x2000 * bank + a + 2 * y;

	return (t[0] >> (7 - x) & 1) | (t[1] >> (7 - x) & 1) << 1;
}
static uint16_t shade(unsigned palette, unsigned dot) { return lcd_grey[palette >> 2 * dot & 3]; }
static uint16_t colour_of(const uint8_t *ram, unsigned palette, unsigned dot)
{
	const uint8_t *c = ram + 8 * palette + 2 * dot;

	return lcd_rgb((c[0] | (unsigned)c[1] << 8) & 0x7fff);
}

static void slow_line(unsigned y, int window, unsigned window_line)
{
	const lcd_t *l = &gb.lcd;
	const unsigned height = l->lcdc & 4 ? 16 : 8;
	unsigned seen[10], n = 0;

	/* the first ten in OAM whose lines this is one of */
	for (unsigned i = 0; i < 40; i++) {
		const int top = gb.oam[4 * i] - 16;

		if ((int)y >= top && (int)y < top + (int)height) {
			if (n < 10)
				seen[n++] = i;
			else
				crowds++;
		}
	}
	for (unsigned x = 0; x < GB_WIDTH; x++) {
		unsigned back = 0, attr = 0, px = 0, py = 0, best = 40, dot = 0;
		unsigned map;
		uint16_t c;

		if (window == 1 && (int)x >= l->wx - 7) {
			map = l->lcdc & 0x40 ? 0x1c00 : 0x1800;
			px = x + 7 - l->wx + (l->wx ? 0 : l->scx & 7);		/* [9.7] */
			py = window_line;
		} else {
			map = l->lcdc & 8 ? 0x1c00 : 0x1800;
			px = (x + l->scx - (window == 2 && (int)x > l->wx - 7)) & 255;	/* [9.9] */
			py = (y + l->scy) & 255;
		}
		if ((gb.cgb || l->lcdc & 1) && !(window == 2 && (int)x == l->wx - 7)) {
			const unsigned cell = map + 32 * (py >> 3 & 31) + (px >> 3), tile = gb.vram[cell];

			attr = gb.cgb ? gb.vram[0x2000 + cell] : 0;
			back = dot_of(attr >> 3 & 1, l->lcdc & 0x10 ? 16 * tile : (unsigned)(0x1000 + 16 * (int8_t)tile),
				attr & 0x20 ? 7 - (px & 7) : px & 7, attr & 0x40 ? 7 - (py & 7) : py & 7);
		}
		c = gb.cgb ? colour_of(l->bgp_ram, attr & 7, back) : shade(l->bgp, back);
		for (unsigned k = 0; k < n && l->lcdc & 2; k++) {
			const uint8_t *o = gb.oam + 4 * seen[k];
			const int ox = (int)x - (o[1] - 8);
			unsigned oy = y + 16 - o[0], d;

			if (ox < 0 || ox > 7)
				continue;
			if (o[3] & 0x40)
				oy = height - 1 - oy;
			d = dot_of(gb.cgb ? o[3] >> 3 & 1 : 0, 16 * (height == 16 ? o[2] & 0xfeu : o[2]),
				o[3] & 0x20 ? 7 - (unsigned)ox : (unsigned)ox, oy);
			if (!d)
				continue;
			/* in front: on the DMG the one further left, else the first in OAM */
			if (best == 40 || ((!gb.cgb || l->opri) && o[1] < gb.oam[4 * best + 1])) {
				best = seen[k];
				dot = d;
			}
		}
		if (best < 40) {
			const unsigned a = gb.oam[4 * best + 3];

			if (back && l->lcdc & 1 && (a | attr) & 0x80)
				hidden++;
			else
				c = gb.cgb ? colour_of(l->obp_ram, a & 7, dot) : shade(l->obp[a >> 4 & 1], dot);
			behind += a >> 7;
		}
		right[y][x] = c;
	}
}

/* The same line by lcd.c.  Gives the first dot that is another one, or GB_WIDTH */
static unsigned judged;
static unsigned judge_line(unsigned y, int window, unsigned window_line)
{
	lcd_t *const l = &gb.lcd;
	const lcd_t was = *l;
	unsigned x = 0;

	l->line = (uint8_t)y;
	l->dot = 4;
	l->mode = 2;
	l->wy = 255;
	l->window_on = window != 0;
	l->window_line = window == 2 ? 1 : (uint8_t)window_line;	/* 2: it was seen in a line above */
	lcd_fresh();
	do
		lcd_step(1);
	while (l->mode);
	*l = was;
	while (x < GB_WIDTH && judge_shown.dots[y][x] == right[y][x])
		x++;
	judged++;
	return x;
}

/* ---------------------------------------------------------------- stories */

static unsigned wild;				/* 0: as in a game, up to 3: anything */

static void some_tile(unsigned at)
{
	static const uint8_t solid[2] = { 0, 255 };
	const unsigned kind = below(4 + wild);
	const uint8_t a = solid[below(2)], b = solid[below(2)];

	for (unsigned i = 0; i < 8; i++) {
		gb.vram[at + 2 * i] = kind < 2 ? a : (uint8_t)rnd();
		gb.vram[at + 2 * i + 1] = kind < 2 ? b : (uint8_t)rnd();
		if (kind == 2 && one_in(2))
			gb.vram[at + 2 * i] = a, gb.vram[at + 2 * i + 1] = b;
	}
}
static void some_cell(unsigned at)
{
	gb.vram[0x1800 + at] = (uint8_t)(wild ? rnd() >> 7 : 0x78 + below(16));
	gb.vram[0x3800 + at] = (uint8_t)(wild > 1 || one_in(8) ? rnd() >> 9 : below(3));
}
static void some_map(void)
{
	for (unsigned i = 0; i < 0x800; i++)
		if (i && below(wild ? 2 : 4)) {
			gb.vram[0x1800 + i] = gb.vram[0x1800 + i - 1];
			gb.vram[0x3800 + i] = gb.vram[0x3800 + i - 1];
		} else
			some_cell(i);
}
static void some_object(unsigned i)
{
	static unsigned y, x;

	if (!wild && one_in(3)) {
		gb.oam[4 * i] = (uint8_t)(one_in(2) ? 0 : 160);
		return;
	}
	if (one_in(3))
		y = rnd() & 255, x = rnd() & 255;
	else
		x += 8 * below(2);
	if (wild == 3 || one_in(6))
		x = below(one_in(2) ? 180 : 12);
	gb.oam[4 * i] = (uint8_t)(y + (one_in(4) ? below(9) : 0));
	gb.oam[4 * i + 1] = (uint8_t)x;
	gb.oam[4 * i + 2] = (uint8_t)rnd();
	gb.oam[4 * i + 3] = (uint8_t)(one_in(3) ? rnd() : rnd() & 0x3f);
}
/* About ten on a line: 9 to 12, and no others */
static void some_crowd(void)
{
	const unsigned y = 10 + below(140), n = 9 + below(4), first = below(28);

	for (unsigned i = 0; i < 40; i++) {
		some_object(i);
		gb.oam[4 * i] = (uint8_t)(i >= first && i < first + n ? y + (one_in(4) ? below(9) : 0) : 0);
	}
}
static void some_colours(void)
{
	const unsigned first = below(128), n = 1 + below(one_in(3) ? 128 - first : one_in(2) && first < 120 ? 8 : 1);
	const int same = one_in(4);

	for (unsigned i = first; i < first + n && !same; i++)
		(i < 64 ? gb.lcd.bgp_ram : gb.lcd.obp_ram)[i & 63] = (uint8_t)rnd();
	paint_colours(first, n);
}

static uint8_t some_wx(void)
{
	return (uint8_t)(one_in(3) ? 7 : one_in(6) ? 0 : one_in(6) ? 164 + below(3) : below(167));
}

static void new_story(void)
{
	wild = below(4);
	gb.cgb = (uint8_t)below(2);
	for (unsigned a = 0; a < 0x4000; a += 16)
		if (a % 0x2000 < 0x1800)
			some_tile(a);
	some_map();
	for (unsigned i = 0; i < 40; i++)
		some_object(i);
	for (unsigned i = 0; i < 128; i++)
		(i < 64 ? gb.lcd.bgp_ram : gb.lcd.obp_ram)[i & 63] = (uint8_t)rnd();
	gb.lcd.lcdc = (uint8_t)(rnd() | 0x83);
	gb.lcd.bgp = (uint8_t)rnd();
	gb.lcd.obp[0] = (uint8_t)rnd();
	gb.lcd.obp[1] = (uint8_t)rnd();
	gb.lcd.scx = (uint8_t)rnd();
	gb.lcd.scy = (uint8_t)rnd();
	gb.lcd.wx = some_wx();
	gb.lcd.opri = one_in(3);
	paint_loaded();
}

/* the painter is told that video memory was written: these 4 KiB at least, and sometimes more */
static void wrote(unsigned pages) { paint_memory(pages | (one_in(8) ? 3 : 0)); }

/* Something blinks: a cell, a tile or an object is as it was before, and the next time again as it is now.
 * Gives what paint_memory() should be told */
static unsigned blink(void)
{
	static uint8_t y[40];
	static unsigned last;
	static struct { unsigned at, n; uint8_t was[16]; } b[2];
	const unsigned k = below(2), o = one_in(2) ? last : 4 * below(40);

	if (one_in(3)) {
		const uint8_t now_at = gb.oam[o];

		last = o;
		gb.oam[o] = y[o / 4];
		y[o / 4] = now_at;
		paint_objects();
		return 0;
	}
	if (!b[k].n || one_in(4)) {
		b[k].at = one_in(2) ? 0x1800 + below(0x800) : 16 * below(384);
		b[k].n = b[k].at < 0x1800 ? 16 : 1;
		memcpy(b[k].was, gb.vram + b[k].at, b[k].n);
		if (b[k].n == 1)
			some_cell(b[k].at - 0x1800);
		else
			some_tile(b[k].at);
	} else {
		for (unsigned i = 0; i < b[k].n; i++) {
			const uint8_t v = gb.vram[b[k].at + i];

			gb.vram[b[k].at + i] = b[k].was[i];
			b[k].was[i] = v;
		}
	}
	return b[k].at & 0x1000 ? 2 : 1;
}

static void change(int calm)
{
	lcd_t *l = &gb.lcd;
	unsigned a;

	switch (calm ? below(13) : below(16) + 4) {
	case 0: wrote(1 + below(3)); break;			/* the same bytes as before */
	case 1: case 2: wrote(blink()); break;
	case 3: some_cell(below(0x800)); wrote(2); break;
	case 4:
		a = 16 * (below(384) + (one_in(2) ? 512 : 0));
		if (one_in(3))
			gb.vram[a + below(16)] ^= (uint8_t)rnd();
		else
			some_tile(a);
		wrote(a & 0x1000 ? 2 : 1);
		break;
	case 5:
		for (unsigned i = below(200); i; i--)
			gb.vram[rnd() & 0x3fff] = (uint8_t)rnd();
		wrote(3);
		break;
	case 6: case 7:
		for (unsigned i = below(40); i; i--)
			some_cell(below(0x800));
		wrote(2);
		break;
	case 8: case 9:
		if (one_in(4))
			some_crowd();
		for (unsigned i = below(40); i; i--)
			some_object(below(40));
		if (one_in(4))
			some_crowd();
		paint_objects();
		break;
	case 10: some_object(below(40)); paint_objects(); break;
	case 11: gb.oam[4 * below(40) + below(2)] += (uint8_t)(below(3) - 1); paint_objects(); break;
	case 12: paint_objects(); break;
	case 13:
		l->lcdc ^= (uint8_t)(1 << below(7));
		paint_objects();
		break;
	case 14:
		if (one_in(2))
			l->bgp = (uint8_t)rnd();
		if (one_in(2))
			l->obp[below(2)] = (uint8_t)rnd();
		break;
	case 15: some_colours(); break;
	case 16: l->scx = (uint8_t)(one_in(2) ? rnd() : l->scx + below(5) - 2); break;
	case 17: l->scy = (uint8_t)(one_in(2) ? rnd() : l->scy + below(5) - 2); break;
	case 18: l->wx = some_wx(); break;
	case 19:
		if (one_in(2))
			some_map(), wrote(2);
		else if (one_in(4))
			l->opri ^= 1;
		break;
	}
}

/* DMG, and the window is switched off: where it would begin there can be a dot too many [9.9] */
static int some_glitch(void)
{
	if (one_in(2))
		return 0;
	gb.lcd.scx = (uint8_t)((gb.lcd.scx & 0xf8) | ((7 - gb.lcd.wx) & 7));
	return 2;
}

static const char *wrong_at(void)
{
	static char text[80];

	for (unsigned y = 0; y < GB_HEIGHT; y++)
		for (unsigned x = 0; x < GB_WIDTH; x++)
			if (gb_picture[y][x] != right[y][x]) {
				snprintf(text, sizeof(text), "dot %u of line %u is %04x, not %04x", x, y, gb_picture[y][x],
					right[y][x]);
				return text;
			}
	return spilled() ? "something around the picture was touched" : NULL;
}

/* The lines of a picture that are drawn at once, and the registers they have: as in a game with a status line, which
 * has the same ones there in each picture */
static struct { unsigned n, window_line; int window; lcd_t lcd; } part[GB_HEIGHT], other[GB_HEIGHT];
static unsigned parts, others;

static void some_part(unsigned k, unsigned left)
{
	part[k].n = 1 + (one_in(3) ? left - 1 : one_in(2) ? below(left) : below(left < 9 ? left : 9));
	part[k].window = !gb.cgb && !(gb.lcd.lcdc & 0x20) ? some_glitch() : gb.lcd.lcdc & 0x20 && !one_in(4);
	part[k].window_line = one_in(2) ? below(GB_HEIGHT - part[k].n + 1) : GB_HEIGHT - left;
}
static void some_parts(int calm)
{
	parts = 0;
	for (unsigned left = GB_HEIGHT; left; left -= part[parts++].n) {
		for (unsigned i = below(4); i && calm; i--)
			change(0);
		some_part(parts, left);
		part[parts].lcd = gb.lcd;
	}
}
/* From now on a register is another one in all of them: a picture that begins to move or fades, larger objects ... */
static void change_parts(void)
{
	static const uint8_t bits[4] = { 0x01, 0x08, 0x10, 0x40 };	/* of LCDC: which tiles and maps */
	const unsigned what = below(12), v = rnd() & 255;

	if (what == 8)
		some_colours();
	if (what == 9)
		gb.lcd.opri ^= 1;
	for (unsigned k = 0; k < parts; k++) {
		lcd_t *l = &part[k].lcd;

		switch (what) {
		case 0: l->lcdc ^= 4; break;
		case 1: l->lcdc = (uint8_t)(v & 6 ? l->lcdc | 2 : l->lcdc & ~2); break;
		case 2: l->obp[v & 1] = (uint8_t)v; break;
		case 3: l->bgp = (uint8_t)v; break;
		case 4: l->scy++; break;
		case 5: l->scx += part[k].window == 2 ? 8 : 1; break;
		case 6: part[k].window_line = below(GB_HEIGHT - part[k].n + 1); break;
		case 7: l->wx += part[k].window == 1 && l->wx < 166; break;
		case 10: case 11: l->lcdc ^= bits[v & 3]; break;
		}
	}
}
/* Another division of the picture, and later back to this one: a status line comes and goes */
static void swap_parts(void)
{
	static __typeof__(part) t;
	const unsigned n = parts;

	memcpy(t, part, sizeof(t)), memcpy(part, other, sizeof(t)), memcpy(other, t, sizeof(t));
	parts = others, others = n;
}
static void take_registers(const lcd_t *from)
{
	lcd_t *l = &gb.lcd;

	if ((l->lcdc ^ from->lcdc) & 4)
		paint_objects();
	l->lcdc = from->lcdc, l->scx = from->scx, l->scy = from->scy, l->wx = from->wx, l->bgp = from->bgp;
	l->obp[0] = from->obp[0], l->obp[1] = from->obp[1];
}

/* What only holds during a paint(), or is not in use, is wrong before each: nothing may be left over from there */
static void poison(void)
{
	memset(now.runs, 0xa5, sizeof(now.runs));
	memset(now.turned, 0xa5, sizeof(now.turned));
	memset(now.rows, 0xa5, sizeof(now.rows));
	memset(now.order + now.n, 0xa5, sizeof(now.order) - now.n * sizeof(now.order[0]));
	memset(now.gone + now.n_gone, 0xa5, sizeof(now.gone) - now.n_gone * sizeof(now.gone[0]));
	if (!now.dropped)
		memset(now.without, 0xa5, sizeof(now.without));
	memset(&now.at, 0xa5, sizeof(now.at));
	memset(&now.behind, 0xa5, sizeof(now.behind));
	now.line = NULL;
	now.first = now.lines = now.care = now.over = 0xa5a5a5a5;
}

/* Somebody else has drawn in all lines */
static void nobody_knows(void)
{
	memset(gb_shown.dots, 0x55, sizeof(gb_shown.dots));
	memset(right, 0x55, sizeof(right));
	paint_loaded();
}

static void lines_are(unsigned first, unsigned n, int window, unsigned window_line)
{
	static unsigned count;

	poison();
	paint(first, first + n - 1, window, window_line);
	for (unsigned i = 0; i < n; i++) {
		slow_line(first + i, window, window_line + i);
		if (count++ & 3 || (!gb.cgb && window == 1 && gb.lcd.wx == 166))	/* there the DMG has no window [9.8] */
			continue;
		const unsigned x = judge_line(first + i, window, window_line + i);

		if (x < GB_WIDTH) {
			printf("dot %u of line %u, %s, window %d line %u, lcdc %02x scx %u scy %u wx %u: lcd.c has %04x, "
				"not %04x\n", x, first + i, gb.cgb ? "CGB" : "DMG", window, window_line + i, gb.lcd.lcdc,
				gb.lcd.scx, gb.lcd.scy, gb.lcd.wx, judge_shown.dots[first + i][x], right[first + i][x]);
			exit(1);
		}
	}
}

/* A row of the map is another one and then again what it was; also when a state was loaded in between, and the lines
 * are divided otherwise.  A painter that remembers the row from before would take it for drawn */
static const char *row_comes_back(unsigned story)
{
	static const struct { uint8_t row, loaded, wrote, first; } steps[] =	/* row: which one is in the map */
		{ { 0, 1, 0, 10 }, { 0, 0, 3, 10 }, { 1, 0, 2, 10 }, { 0, 0, 2, 10 },
		{ 1, 1, 0, 12 }, { 1, 0, 1, 12 }, { 0, 0, 2, 12 } };
	uint8_t was[2][32];

	new_story();
	gb.lcd.lcdc |= 1;
	for (unsigned i = 0; gb.cgb && story & 1 && i < 0x800; i++) {		/* more tiles than a painter may count on */
		gb.vram[0x1800 + i] = (uint8_t)i;
		gb.vram[0x3800 + i] = (uint8_t)(i >> 5 & 8);
	}
	uint8_t *const row = gb.vram + (gb.lcd.lcdc & 8 ? 0x1c00 : 0x1800) + 32 * ((gb.lcd.scy + 70) >> 3 & 31);

	for (unsigned i = 0; i < 32; i++)
		was[0][i] = row[i], was[1][i] = row[i ^ 1];
	for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
		memcpy(row, was[steps[i].row], 32);
		if (steps[i].loaded)
			paint_loaded();
		if (steps[i].wrote)
			paint_memory(steps[i].wrote);
		lines_are(0, steps[i].first, 0, 0);
		lines_are(steps[i].first, GB_HEIGHT - steps[i].first, 0, 0);
		if (wrong_at())
			return wrong_at();
	}
	return NULL;
}

/* Assembly has to leave the registers that C counts on as they were, $28 among them.  kept() calls f with the other
 * arguments, and is not 0 if it did not */
#ifdef PAINTER_ASM
uint32_t kept(void *f, void *a, uintptr_t b, unsigned c, unsigned d, unsigned e);
__asm__(".text\n.align 2\n.globl kept\n.ent kept\nkept:\n.set push\n.set noreorder\n"
	"addiu $29, $29, -72\n" "sw $31, 64($29)\n" "sw $30, 60($29)\n" "sw $28, 56($29)\n"
	".irp r, 16, 17, 18, 19, 20, 21, 22, 23\n sw $\\r, 24 + 4 * (\\r - 16)($29)\n li $\\r, 0x5a5a0000 + \\r\n .endr\n"
	"li $30, 0x5a5a001e\n" "move $25, $4\n" "move $4, $5\n" "move $5, $6\n" "move $6, $7\n"
	"lw $7, 88($29)\n" "lw $8, 92($29)\n" "jalr $25\n" "sw $8, 16($29)\n"
	"lw $2, 56($29)\n" "xor $2, $2, $28\n"
	".irp r, 16, 17, 18, 19, 20, 21, 22, 23, 30\n li $3, 0x5a5a0000 + \\r\n xor $3, $3, $\\r\n or $2, $2, $3\n .endr\n"
	".irp r, 16, 17, 18, 19, 20, 21, 22, 23\n lw $\\r, 24 + 4 * (\\r - 16)($29)\n .endr\n"
	"lw $28, 56($29)\n" "lw $30, 60($29)\n" "lw $31, 64($29)\n" "jr $31\n" "addiu $29, $29, 72\n"
	".set pop\n.end kept\n");
static uint32_t registers_lost(void)
{
	const uintptr_t order = (uintptr_t)now.order;

	return kept(painter_dmg, &now, 1, now.lines - 1, 0, now.at.cells) |
		kept(painter_cgb, &now, 1, now.lines - 1, 0, now.at.cells) |
		(now.n ? kept(painter_wipe_dmg, &now, order, now.n, now.height, 0) |
		kept(painter_wipe_cgb, &now, order, now.n, now.height, 0) : 0) | kept(painter_objects, &now, 0, 0, 0, 0);
}
#else
static uint32_t registers_lost(void) { return 0; }
#endif

/* Objects stand still over a background that does, too, and their tiles blink: in some of the lines only, or between
 * two parts of the picture, or in the lower half of a tall one; rarely one moves, or the background does */
static const char *tiles_blink(void)
{
	struct { unsigned at; uint8_t was; } b[2] = { { 0, 1 }, { 1, 1 } };
	const unsigned split = 8 + below(GB_HEIGHT - 16);

	new_story();
	gb.lcd.lcdc = (uint8_t)((gb.lcd.lcdc & 0x4c) | 0x83);	/* no window.  The background has its tiles in 9000-97FF */
	for (unsigned i = 0; i < 0x800; i++)
		gb.vram[0x1800 + i] &= 0x7f;
	for (unsigned step = 0; step < 48; step++) {
		const unsigned k = below(2), o = 4 * below(40);

		if (one_in(3)) {
			b[k].at = 16 * gb.oam[o + 2] + below(16);
			if (gb.lcd.lcdc & 4)
				b[k].at = (b[k].at & ~0x10u) | below(2) << 4;
			if (gb.cgb)
				b[k].at += (gb.oam[o + 3] & 8u) << 10;
			b[k].was = (uint8_t)rnd();
		}
		if (!one_in(4)) {
			const uint8_t v = gb.vram[b[k].at];

			gb.vram[b[k].at] = b[k].was;
			b[k].was = v;
			paint_memory(1);
		}
		if (one_in(12)) {
			gb.oam[o] += (uint8_t)(below(3) - 1);
			paint_objects();
		}
		if (one_in(12))
			gb.lcd.scx++;
		if (step & 1)
			lines_are(split, GB_HEIGHT - split, 0, 0);
		else
			lines_are(0, split, 0, 0);
		if (wrong_at())
			return wrong_at();
	}
	paint_loaded();
	lines_are(0, GB_HEIGHT, 0, 0);
	if (registers_lost())
		return "a register is not what it was";
	nobody_knows();
	return NULL;
}

int main(int argc, char **argv)
{
	const unsigned stories = argc > 1 ? (unsigned)atoi(argv[1]) : 200, from = argc > 2 ? (unsigned)atoi(argv[2]) : 1;
	unsigned long steps = 0, lines = 0;

	gb.dma_at = 161;			/* no DMA is under way */
	for (unsigned story = from; story < from + stories; story++) {
		unsigned y = 0, k = 0, calm;
		const char *wrong;

		seed = story * 2654435761u | 1;
		for (unsigned i = 0; i < 10; i++)
			rnd();
		wrong = row_comes_back(story);
		if (wrong) {
			printf("story %u, when a row comes back: %s\n", story, wrong);
			return 1;
		}
		wrong = tiles_blink();
		if (wrong) {
			printf("story %u, when tiles of objects blink: %s\n", story, wrong);
			return 1;
		}
		new_story();
		calm = below(4);
		for (unsigned step = 0; step < 80; step++) {
			unsigned n, line;
			int window;

			if (!y) {
				k = 0;
				if (calm && step && one_in(12)) {	/* a state is loaded: nobody says what is new */
					swap_parts();
					blink();
					paint_loaded();
				}
				if (!step || one_in(calm ? 24 : 2)) {
					some_parts(calm != 0);
					if (!step || one_in(2))
						swap_parts(), some_parts(calm != 0);
				} else if (one_in(6)) {
					swap_parts();
				} else if (one_in(4)) {
					change_parts();
				}
			}
			if (calm) {
				take_registers(&part[k].lcd);
				if (one_in(60)) {	/* and a little moves on */
					change(0);
					part[k].window = !!part[k].window && gb.lcd.lcdc & 0x20;
					part[k].lcd = gb.lcd;
				}
			} else {
				some_part(k, GB_HEIGHT - y);
			}
			n = part[k].n, window = part[k].window, line = part[k].window_line;
			lines_are(y, n, window, line);
			steps++;
			lines += n;
			wrong = wrong_at();
			if (wrong) {
				printf("story %u (%s%s), step %u, lines %u to %u, window %d line %u, "
					"lcdc %02x scx %u scy %u wx %u: %s\n",
					story, gb.cgb ? "CGB" : "DMG", calm ? ", calm" : "", step, y, y + n - 1, window, line, gb.lcd.lcdc,
					gb.lcd.scx, gb.lcd.scy, gb.lcd.wx, wrong);
				return 1;
			}
			y = (y + n) % GB_HEIGHT;
			k++;
			for (unsigned i = calm ? one_in(calm) : below(6); i; i--)
				change(calm != 0);
			if (one_in(100))
				nobody_knows();
			if (one_in(50)) {
				const unsigned at = below(GB_HEIGHT);

				memset(gb_picture[at], 0x99, 2 * GB_WIDTH);
				memset(right[at], 0x99, sizeof(right[at]));
				paint_lost(at);
			}
		}
	}
	printf("%u stories, %lu times %lu lines, all the same (objects behind %lu dots, hidden %lu, left out of a line %lu)"
		"; %u lines by lcd.c, too\n", stories, steps, lines, behind, hidden, crowds, judged);
	return 0;
}
