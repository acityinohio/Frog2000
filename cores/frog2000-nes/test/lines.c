/* SPDX-License-Identifier: MIT
 *
 * test/lines.c: lines.c and ppu.c side by side.  test/lines.sh makes the program.
 *
 *   lines [CASES [FIRST]]	so many cases, from this number on.  Returns 1 if something is wrong.
 *   lines -v CASE		one case, with everything that is done in it
 *   lines -d CASE		behind which step is the state wrong for the first time?
 *
 * A case is a cartridge that is made up (with the real boards of cart.c and boards.c), a state of the chip that is made up,
 * and a few pictures in which registers are read and written, banks are changed and questions are asked at clocks that are
 * chosen by chance, often near the dots where something begins.  One state in twelve is damaged, as far as ppu_fits() and
 * cart_fits() take it.  Some pictures are all of one kind: one register again and again (hammer()), more colours than
 * lines.c can note, other scrolling for each line, lines with as many parts as there is room for.
 * First it is done with ppu.c, which is called ref_... here; then the same is done again with lines.c and
 * test/painter_plain.c, which calls nothing between the accesses.  The same
 * must be:
 *   - each byte that is read, and the interrupt line where it is asked for
 *   - at the end of each picture the whole block nes, the memory of the cartridge and the lines of the picture that are
 *     shown
 *   - ppu_nmi_at(), ppu_over_at(): what ppu.c says.  ppu_irq_at(), ppu_flags_at(): what comes out if ppu.c goes on from
 *     there clock by clock and nobody touches anything.  ppu_flags_at() may be early, and ppu_irq_at() may say that it
 *     does not know
 * painter_plain.c says it if a run is not as lines.h wants it, and if a tile or a map has changed and lines.c did not say so.
 * At the end the ways are counted that lines.c has taken (LINES_COUNT): in 2000 cases each of them must have been taken.
 *
 * No source of an emulator was read for it.
 */
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../lines.h"
#include "../boards.h"

/* ---------------------------------------------------------------- both sides */

#define SIDE(n) \
	void n##ppu_power(void), n##ppu_reset(void), n##ppu_to(int32_t), n##ppu_maps(int32_t), n##ppu_loaded(void); \
	void n##ppu_rebase(int32_t), n##ppu_write(unsigned, uint8_t, int32_t), n##ppu_store(uint8_t *, uint8_t); \
	void n##ppu_sprites(const uint8_t *, int32_t); \
	uint8_t n##ppu_read(unsigned, int32_t); \
	bool n##ppu_nmi(int32_t), n##ppu_fits(const ppu_t *); \
	unsigned n##ppu_address(int32_t); \
	int32_t n##ppu_nmi_at(int32_t), n##ppu_over_at(void), n##ppu_irq_at(void), n##ppu_flags_at(int32_t);
SIDE(ref_)
extern uint16_t ref_nes_picture[240][256];
extern uint8_t ref_nes_blind;
enum { WAYS = 17 };					/* WAY() in lines.c: 0 to 16 */
extern unsigned lines_ways[64];
extern const char *lines_way_names[64];
void lines_settle(int32_t clock);

nes_t nes;
uint16_t nes_rgb[512];
static bool fast;					/* lines.c has its turn */
/* what cart.c and boards.c call */
void side_to(int32_t clock), side_maps(int32_t clock), side_store(uint8_t *at, uint8_t v);
unsigned side_address(int32_t clock);
void side_to(int32_t clock)
{
	if (fast)
		ppu_to(clock);
	else
		ref_ppu_to(clock);
}
unsigned side_address(int32_t clock) { return fast ? ppu_address(clock) : ref_ppu_address(clock); }
void side_maps(int32_t clock)
{
	if (fast)
		ppu_maps(clock);
	else
		ref_ppu_maps(clock);
}
void side_store(uint8_t *at, uint8_t v)
{
	if (fast)
		ppu_store(at, v);
	else
		ref_ppu_store(at, v);
}
void apu_to(int32_t clock) { (void)clock; }

/* ---------------------------------------------------------------- chance */

static uint32_t seed;
static uint32_t any(uint32_t below)
{
	seed = seed * 1664525 + 1013904223;
	return (uint32_t)((uint64_t)(seed ^ seed >> 15) * below >> 32);
}
static bool one_in(uint32_t n) { return any(n) == 0; }
static unsigned case_no;
static bool loud, search;

/* ---------------------------------------------------------------- what is done in a case */

enum { WRITE, READ, BOARD, BOARD_READ, DMA, LAST_ACCESS = DMA, TO, NMI, NMI_AT, OVER_AT, FLAGS_AT, IRQ_AT, END, LOAD, RESET,
	BLIND };
static const char *const op_names[] = { "write", "read", "board", "board read", "dma", "to", "nmi", "nmi at", "over at",
	"flags at", "irq at", "end", "load", "reset", "blind" };
typedef struct {
	uint8_t kind, v;
	uint16_t a;
	int32_t clock, answer;
	int32_t line, dot;			/* only for the one who reads it */
} op_t;
enum { OPS = 200000, PICTURES = 6, PAGES = 8 };
static op_t *ops;
static unsigned nops;
static nes_t first, after[PICTURES];
static uint8_t *more_first, *more_after[PICTURES];
static uint16_t seen[PICTURES][240][256];
static uint8_t pages[PAGES][256] __attribute__((aligned(4)));		/* for DMA */
static int32_t clk;							/* the clock of the next access */
static uint32_t irqs_known, irqs_unknown, flags_exact, flags_early;

static op_t *put(unsigned kind, uint16_t a, uint8_t v, int32_t clock)
{
	op_t *o = &ops[nops++];

	if (nops == OPS)
		exit((fprintf(stderr, "case %u: too much is done\n", case_no), 2));
	*o = (op_t){ (uint8_t)kind, v, a, clock, 0, nes.ppu.line, nes.ppu.dot };
	return o;
}

/* ---------------------------------------------------------------- a cartridge */

enum { ANY_OTHER = 256 };					/* one that cart.c or boards.c has, whatever it is */
static const struct { uint16_t mapper; uint8_t submapper, chr, often; } boards[] = {	/* chr: 8 KiB; 0: memory */
	{ 0, 0, 1, 5 }, { 0, 0, 0, 3 }, { 1, 0, 4, 3 }, { 1, 0, 0, 2 }, { 2, 0, 0, 2 }, { 3, 0, 4, 2 }, { 7, 0, 0, 2 },
	{ 66, 0, 4, 2 }, { 4, 0, 16, 10 }, { 4, 4, 16, 3 }, { 4, 0, 0, 4 }, { 64, 0, 16, 7 }, { 118, 0, 16, 1 }, { 119, 0, 8, 1 },
	{ 5, 0, 16, 5 }, { 9, 0, 16, 4 }, { 10, 0, 16, 3 }, { 48, 0, 16, 2 }, { 91, 0, 16, 1 }, { 218, 0, 0, 1 }, { 69, 0, 16, 1 },
	{ 19, 0, 16, 1 }, { 206, 0, 8, 1 }, { 30, 0, 0, 5 }, { 163, 0, 0, 1 }, { 77, 0, 4, 1 }, { 68, 0, 16, 1 },
	{ ANY_OTHER, 0, 16, 5 }, { ANY_OTHER, 0, 0, 2 },
};
static unsigned board, mapper;
static uint8_t *file;

static void tile(uint8_t *p)
{
	unsigned kind = any(8);

	for (unsigned i = 0; i < 16; i++)
		p[i] = kind < 3 ? 0 : kind == 3 ? 0xff : kind == 4 && i != any(16) ? 0 : (uint8_t)any(256);
}
static void cartridge(void)
{
	unsigned sum = 0, n, size, region = one_in(4) ? one_in(3) ? 3 : 1 : 0;
	const char *why;

	for (unsigned i = 0; i < sizeof(boards) / sizeof(*boards); i++)
		sum += boards[i].often;
	n = any(sum);
	for (board = 0; n >= boards[board].often; board++)
		n -= boards[board].often;
	size = 16 + 0x20000 + boards[board].chr * 0x2000u;
	for (mapper = boards[board].mapper; mapper == ANY_OTHER; ) {
		const board_kind_t *k = one_in(6) ? cart_common : board_rare;

		n = 0;
		while (k[n].maps)
			n++;
		mapper = k[any(n)].mapper;
	}
	memset(file, 0, size);
	memcpy(file, "NES\x1a", 4);
	file[4] = 8;
	file[5] = boards[board].chr;
	file[6] = (uint8_t)((mapper & 15) << 4 | (any(mapper == 30 ? 2 : 3) ? any(2) : 8 + any(2)));
	file[7] = (uint8_t)((mapper & 0xf0) | 8);
	file[8] = (uint8_t)(boards[board].submapper << 4);
	file[11] = boards[board].chr ? 0 : 7;
	if (mapper == 119 || mapper == 77)
		file[11] = 7;
	if (mapper == 30)
		file[11] = 9;
	if (mapper == 1)
		file[10] = (uint8_t)(any(2) * 7);			/* memory that A12 can switch: cart.torn */
	file[12] = (uint8_t)region;
	memset(file + 16, 0xff, 0x20000);				/* so that the program never pulls a bit to 0 */
	for (unsigned i = 16 + 0x20000; i < size; i += 16)
		tile(file + i);
	why = cart_load(file, size);
	if (why)
		exit((fprintf(stderr, "case %u: mapper %u: %s\n", case_no, mapper, why), 2));
}

/* ---------------------------------------------------------------- a state */

static void sprites(uint8_t *o)
{
	unsigned style = any(6), y = any(240), tiles = any(256);

	for (unsigned i = 0; i < 256; i += 4) {
		o[i] = (uint8_t)(style == 0 ? any(256) : style == 1 ? 0xf0 + any(16) : style == 2 ? y + any(20) :
			style == 3 ? i / 2 : style == 4 ? (one_in(3) ? any(240) : 255) : y + i / 8);
		o[i + 1] = (uint8_t)(style & 1 ? tiles + any(4) : any(256));
		o[i + 2] = (uint8_t)any(256);
		o[i + 3] = (uint8_t)any(256);
	}
	if (!one_in(3)) {						/* sprite 0 is somewhere where it can be seen */
		o[0] = (uint8_t)any(238);
		o[3] = (uint8_t)(one_in(2) ? any(2) * 244 + any(12) : any(256));
	}
}
static void memories(void)
{
	unsigned some = any(200);

	for (unsigned i = 0; i < sizeof(nes.vram); i++)
		nes.vram[i] = (uint8_t)(one_in(3) ? any(256) : some);
	for (unsigned i = 0; i < 1024; i++)
		nes.board.exram[i] = (uint8_t)any(256);
	for (unsigned i = 0; i < 32; i++)
		nes.ppu.pal[i] = (uint8_t)any(64);
	for (unsigned i = 0; i < 16; i += 4)
		nes.ppu.pal[16 + i] = nes.ppu.pal[i];
	sprites(nes.ppu.oam);
	for (unsigned i = 0; i < PAGES; i++)
		sprites(pages[i]);
	if (one_in(2)) {					/* sprite 0 in line 239: with another 2003 it is in line 0, too */
		pages[0][0] = (uint8_t)(232 + any(8));
		pages[0][1] = (uint8_t)any(6);
	}
	if (cart.watch == WATCH_TILES)				/* tiles that change something */
		for (unsigned i = 0, n = any(3) * any(60); i < n; i++) {
			nes.vram[any(0x800)] = (uint8_t)(0xfc + any(4));
			(i % 9 ? pages[i % 9 - 1] : nes.ppu.oam)[any(64) * 4 + 1] = (uint8_t)(0xfc + any(4));
		}
	for (unsigned i = 2; i < 256; i += 4)
		nes.ppu.oam[i] &= 0xe3;
	for (uint32_t i = 0; i + 16 <= cart.chr_ram_size; i += 16)
		tile(cart.chr_ram + i);
}
static uint8_t usual_mask(void)
{
	return (uint8_t)(one_in(6) ? any(256) : one_in(4) ? 0x18 | any(8) : one_in(6) ? 0x0e : 0x1e);
}

/* A state from a file that is damaged: bytes by chance, as far as ppu_fits() and cart_fits() take them */
static void spoil(void *at, size_t size, unsigned how_many)
{
	for (; how_many; how_many--)
		((uint8_t *)at)[any((uint32_t)size)] = (uint8_t)(one_in(3) ? 255 * any(2) : any(256));
}
static void damaged(void)
{
	nes_t good = nes;

	for (unsigned tries = 0; tries < 50; tries++) {			/* most of them are refused */
		ppu_t *p = &nes.ppu;

		spoil(p, sizeof(*p), 1 + any(60));
		p->v &= 0x7fff, p->t &= 0x7fff, p->address &= 0x3fff;
		p->second &= 1, p->odd &= 1, p->over = 0, p->warm &= 1, p->no_flag &= 1, p->on &= 1, p->shown &= 0x18;
		p->fine &= 7, p->attr &= 3, p->attr_next &= 3, p->looking &= 1, p->left &= 3, p->found_at &= 31, p->found_full &= 1;
		p->found_zero &= 1, p->zero &= 1, p->left_out &= 1, p->waiting[0] &= 63, p->waiting[1] &= 63, p->phase = good.ppu.phase;
		for (unsigned i = 0; i < 32; i++)
			p->pal[i] = i > 15 && !(i & 3) && !one_in(200) ? p->pal[i - 16] : p->pal[i] & 63;
		p->line = (int16_t)any(nes.region == NTSC ? 262 : 312);
		p->dot = (int16_t)any(341);
		p->dots = (int32_t)any(11) - 9;
		if (ref_ppu_fits(p))
			break;
		*p = good.ppu;
	}
	for (unsigned tries = 0; tries < 50; tries++) {
		spoil(&nes.board, offsetof(board_t, exram), 1 + any(20));
		for (unsigned i = 0; i < 4; i++)			/* a time that can be */
			if (one_in(2))
				nes.board.when[i] = one_in(3) ? NEVER : one_in(3) ? -1000000 + (int32_t)any(2000000) : (int32_t)any(30) - 15;
		if (cart_fits(&nes.board))
			break;
		nes.board = good.board;
	}
	cart_maps();
}

static void state(void)
{
	ppu_t *p = &nes.ppu;

	memset(&nes, 0, sizeof(nes));
	if (nes_more_size)
		memset(nes_more, 0, nes_more_size);
	nes.region = cart.region;
	nes.clk = 7;
	cart_power();
	ref_ppu_power();
	memories();
	if (one_in(20)) {					/* as it is at power on */
		clk = 7;
		return;
	}
	p->warm = one_in(30);
	p->ctrl = (uint8_t)any(256);
	p->mask = usual_mask();
	p->shown = p->mask & 0x18;
	p->v = (uint16_t)any(0x8000);
	p->t = (uint16_t)any(0x8000);
	p->fine = (uint8_t)any(8);
	p->second = (uint8_t)any(2);
	p->odd = (uint8_t)any(2);
	p->bus = (uint8_t)any(256);
	for (unsigned i = 0; i < 8; i++)
		p->faded[i] = (uint8_t)(one_in(3) ? 27 + any(10) : any(40));
	p->flags = (uint8_t)(any(8) << 5);
	p->ahead = (uint8_t)any(256);
	p->line = 240;
	p->dot = (int16_t)any(3);
	p->dots = one_in(2) ? 0 : p->dot % 2;
	if (nes.region == PAL)
		p->phase = (uint8_t)any(5);
	if (one_in(8)) {					/* in the middle of anything */
		p->line = (int16_t)any(nes.region == NTSC ? 262 : 312);
		p->dot = (int16_t)any(341);
		p->on = p->shown && p->line < 240 ? 1 : 0;
		p->found_at = (uint8_t)any(32);
		p->oam_at = (uint8_t)any(256);
		for (unsigned i = 0; i < 32; i++)
			p->found[i] = (uint8_t)any(256);
		p->found_zero = (uint8_t)any(2);
		p->zero = (uint8_t)any(2);
		p->no_flag = (uint8_t)one_in(4);
		p->low = (uint16_t)any(65536);
		p->high = (uint16_t)any(65536);
		p->tile = (uint8_t)any(256);
		for (unsigned i = 0; i < 8; i++) {
			p->sprite_low[i] = (uint8_t)any(256);
			p->sprite_x[i] = (uint8_t)any(256);
			p->sprite_attr[i] = (uint8_t)any(256) & 0xe3;
		}
		p->begun = (uint8_t)any(256);
		if (one_in(2))					/* the flag stands, and a write to 2000 brings the NMI */
			p->flags |= 0x80, p->ctrl &= 0x7f;
	}
	clk = 0;
	if (one_in(12))
		damaged();
	ref_ppu_loaded();
}

/* ---------------------------------------------------------------- the first time, with ppu.c */

/* What shall be done is found out here, too */

static int32_t clocks_for(int32_t dots) { return nes.region == PAL ? dots * 5 / 16 : dots / 3; }
static int last_line(void) { return nes.region == NTSC ? 261 : 311; }

static nes_t kept;
static uint8_t *more_kept;
static void keep(void)
{
	kept = nes;
	memcpy(more_kept, nes_more, nes_more_size);
	ref_nes_blind = 1;
}
static void back(uint8_t blind)
{
	nes = kept;
	memcpy(nes_more, more_kept, nes_more_size);
	cart_maps();
	ref_nes_blind = blind;
}

/* If nobody touches anything: in which clock is the interrupt of the cartridge seen?  NEVER: not in this picture */
static int32_t true_irq(void)
{
	int32_t answer = NEVER, over = ref_ppu_over_at(), c;
	uint8_t blind = ref_nes_blind;

	keep();
	for (c = clk; c < over; c++) {
		ref_ppu_to(c + 1);
		cart_to(c + 1);
		if (nes.board.irq) {
			answer = c;
			break;
		}
	}
	back(blind);
	return answer;
}
/* 2002 was read in this clock.  The first clock in which a read gives something else */
static int32_t true_flags(int32_t clock)
{
	int32_t c = clock;
	uint8_t was, now, blind = ref_nes_blind;

	keep();
	ref_ppu_to(c);
	was = nes.ppu.flags & 0xe0;
	do {
		ref_ppu_to(++c);
		now = nes.ppu.flags & 0x80;				/* as ppu_read(), but it takes nothing away */
		for (int32_t n = nes.region == PAL ? (16 * c + nes.ppu.phase) / 5 : 3 * c; nes.ppu.dots <= n;)
			ref_ppu_nmi(c);
		now |= nes.ppu.flags & 0x60;
	} while (now == was && c < clock + 120000);
	back(blind);
	return c;
}

static bool counts;					/* the board has an interrupt that counts lines */
/* As in machine.c, the chip is there before the board is: if a board forgets to call ppu_to(), lines.c does not know it */
static void board_write(uint16_t a, uint8_t v)
{
	if (one_in(8)) {					/* as INC does */
		uint8_t old = (uint8_t)any(256);

		ref_ppu_to(clk);
		cart_write(a, old, clk);
		put(BOARD, a, old, clk++);
	}
	ref_ppu_to(clk);
	cart_write(a, v, clk);
	put(BOARD, a, v, clk++);
}
/* The memory in the MMC5 is a map for some lines, then it is none, and then it is written where they were */
static void mmc5_map(void)
{
	static const uint8_t maps[] = { 0xaa, 0x50, 0xa5, 0x5a };
	uint16_t a;

	board_write(0x5104, (uint8_t)any(3));
	clk += 3;
	board_write(0x5105, maps[any(4)]);
	clk += 3 + (int32_t)any(3000);
	if (any(4))
		board_write(0x5105, one_in(2) ? 0x50 : maps[any(4)]);
	clk += 3;
	if (any(4))
		board_write(0x5104, one_in(3) ? 0 : 2);
	ref_ppu_to(clk);
	a = (uint16_t)((nes.ppu.v & 0x3ff) - 32 * any(8));
	for (unsigned n = any(20); n; n--) {
		clk += 3;
		board_write(0x5c00 | ((a + any(40)) & 0x3ff), (uint8_t)any(256));
	}
	if (one_in(3))
		board_write(0x5105, maps[any(4)]);
}
static void board_does(void)
{
	static const uint16_t mmc5[] = { 0x5101, 0x5104, 0x5105, 0x5106, 0x5107, 0x5120, 0x5121, 0x5122, 0x5123, 0x5124, 0x5125,
		0x5126, 0x5127, 0x5128, 0x5129, 0x512a, 0x512b, 0x5130, 0x5200, 0x5201, 0x5202, 0x5203, 0x5204 };
	uint8_t v = (uint8_t)any(256);

	switch (mapper) {
	case 1:
		for (unsigned i = 0, a = 0x8000 + 0x2000 * any(3); i < 5; i++) {
			board_write((uint16_t)a, (uint8_t)(v >> i & 1));
			clk += 3;
		}
		if (cart.torn)						/* then it asks for the address of the chip */
			for (unsigned i = any(4); i; i--) {
				uint16_t a = (uint16_t)(0x6000 + any(0xa000));

				if (one_in(4)) {
					board_write(a, (uint8_t)any(256));
				} else {
					ref_ppu_to(clk);
					put(BOARD_READ, a, 0, clk)->answer = cart_read(a, clk);
					clk++;
				}
				clk += (int32_t)any(one_in(4) ? 200 : 8);
			}
		break;
	case 5:
		if (one_in(12)) {
			mmc5_map();
		} else if (one_in(3)) {
			ref_ppu_to(clk);
			put(BOARD_READ, 0x5204, 0, clk)->answer = cart_read(0x5204, clk);
			clk++;
		} else if (one_in(3))
			board_write((uint16_t)(0x5c00 + any(1024)), v);
		else if (one_in(4))
			board_write((uint16_t)(0x5203 + any(2)),
				one_in(2) ? v : 0x80 | (uint8_t)any(nes.ppu.line < 200 ? nes.ppu.line + 30 : 240));
		else if (one_in(12))
			board_write(0x5101, 3);
		else if (one_in(3))					/* exram is a map, or not */
			board_write(0x5105, one_in(2) ? 0xaa : one_in(2) ? 0x50 : v);
		else
			board_write(mmc5[any(sizeof(mmc5) / 2)], one_in(3) ? v : (uint8_t)any(64));
		if (any(3)) {						/* mostly as one that needs no care for each tile */
			clk += 3;
			board_write(0x5104, any(2) * 2);
			clk += 3;
			board_write(0x5200, v & 0x7f);
		}
		break;
	case 9: case 10: board_write((uint16_t)(0xa000 + 0x1000 * any(6)), v & 31); break;
	case 91: board_write((uint16_t)(0x6000 + 0x1000 * any(2) + any(4)), v & 31); break;
	case 19: board_write((uint16_t)(0x8000 + 0x800 * any(10)), one_in(3) ? v : 0xe0 | (v & 1)); break;
	case 4: case 64: case 118: case 119: case 48: case 165: case 206:
		if (counts && one_in(2)) {
			static const uint16_t irq[] = { 0xc000, 0xc001, 0xe000, 0xe001, 0xe001 };
			static const uint16_t irq48[] = { 0xc000, 0xc001, 0xe001, 0xe000, 0xc003, 0xc002 };

			board_write(mapper == 48 ? irq48[any(6)] : irq[any(5)],
				one_in(3) ? v : (uint8_t)(one_in(6) ? 234 + any(10) : any(one_in(3) ? 3 : 40)));
		} else if (one_in(6)) {
			board_write(0xa000, v & 1);
		} else {
			board_write(0x8000, one_in(4) ? v & 0xdf : v & 7);
			clk += 3;
			board_write(0x8001, v >> 2);
		}
		break;
	default: board_write((uint16_t)(boards[board].mapper == ANY_OTHER && one_in(3) ? 0x4020 + any(0x3fe0) : 0x8000 + any(0x8000)), v);
	}
}

/* So many clocks until something happens that is worth it */
static int32_t gap(void)
{
	int here = nes.ppu.line * 341 + nes.ppu.dot, line = nes.ppu.line;
	static const int near[] = { 0, 1, 2, 8, 60, 64, 66, 80, 85, 250, 254, 256, 257, 258, 260, 265, 280, 300, 304, 318, 320,
		321, 325, 328, 330, 335, 337, 339, 340 };

	switch (any(12)) {
	case 0: case 1: case 2: return (int32_t)any(4);
	case 3: case 4: return 2 + (int32_t)any(20);
	case 5: return (int32_t)any(400);
	case 6: return line < 240 || one_in(4) ? (int32_t)any(8000) : (int32_t)any(40);
	case 7: case 8: case 9: {					/* near a dot where something begins */
		int dot = (line + (int)any(3)) * 341 + near[any(sizeof(near) / sizeof(*near))] + (int)any(5) - 2;

		if (one_in(3) && line < 236)
			dot = (line + 1 + (int)any(238 - (unsigned)line)) * 341 + dot % 341;
		return dot > here ? clocks_for(dot - here) : (int32_t)any(8);
	}
	case 10: {							/* the lines of sprite 0 */
		int dot = (nes.ppu.oam[0] + (int)any(18)) * 341 + (one_in(2) ? nes.ppu.oam[3] + (int)any(12) : (int)any(341));

		return dot > here ? clocks_for(dot - here) : (int32_t)any(8);
	}
	default: {							/* the flags go up, or down */
		int dot = (one_in(2) ? nes.region == DENDY ? 291 : 241 : one_in(3) ? 240 : last_line()) * 341 + (int)any(9) - 3;

		return dot > here && line >= 238 ? clocks_for(dot - here) : (int32_t)any(8);
	}
	}
}

static unsigned last_written;				/* 1000 times the clock, and the register */
static void write(unsigned reg, uint8_t v)
{
	if (reg == 1 && last_written == (unsigned)clk * 1000 - 1000 + 6)
		clk += 3;					/* no program can do that; lines.c would draw a pixel in the old grey */
	last_written = (unsigned)clk * 1000 + reg;
	ref_ppu_write(reg, v, clk);
	put(WRITE, (uint16_t)reg, v, clk++);
}
static void address(uint16_t a)
{
	write(6, (uint8_t)(a >> 8));
	clk += 1 + (int32_t)any(5);
	write(6, (uint8_t)a);
	clk += any(4) ? 2 + (int32_t)any(6) : 0;
}
static uint16_t some_address(void)
{
	switch (any(5)) {
	case 0: return (uint16_t)(0x3f00 + any(32));
	case 1: return (uint16_t)any(0x4000);
	case 2: return (uint16_t)any(0x2000);
	default: return (uint16_t)(0x2000 + any(0x1000));
	}
}
static void stream(void)				/* as a program fills memory */
{
	unsigned n = any(one_in(4) ? 120 : 20), step = one_in(6) ? 1 : 2 + any(12);
	uint8_t v = (uint8_t)any(256);

	address(some_address());
	while (n--) {
		if (one_in(40)) {
			uint8_t reg = one_in(4) ? 4 : 7;

			put(READ, reg, 0, clk)->answer = ref_ppu_read(reg, clk);
			clk++;
		} else {
			write(7, one_in(3) ? v : (uint8_t)any(256));
		}
		clk += (int32_t)step - 1;
	}
}
static void ask_irq(void)
{
	ref_ppu_to(clk);
	cart_to(clk);
	if (!nes.board.irq)
		put(IRQ_AT, 0, 0, clk)->answer = true_irq();
}
static void question(void)
{
	op_t *o;

	switch (any(5)) {
	case 0:
		if (nes.ppu.line >= 240 && ref_ppu_over_at() > clk && one_in(3))	/* where a dot may be left out */
			clk += clocks_for((last_line() - nes.ppu.line) * 341 + 337 + (int)any(7) - nes.ppu.dot);
		ref_ppu_to(clk);
		put(NMI_AT, 0, 0, clk - 1)->answer = ref_ppu_nmi_at(clk - 1);
		break;
	case 1:
		ref_ppu_to(clk);
		put(OVER_AT, 0, 0, clk)->answer = ref_ppu_over_at();
		break;
	case 2:
		put(READ, 2, 0, clk)->answer = ref_ppu_read(2, clk);
		o = put(FLAGS_AT, 0, 0, clk);
		o->answer = true_flags(clk++);
		if (o->answer > clk && o->answer < ref_ppu_over_at() && any(3)) {	/* look when they do */
			clk = o->answer - 1 + (int32_t)any(2);
			put(READ, 2, 0, clk)->answer = ref_ppu_read(2, clk);
			clk++;
		}
		break;
	case 3: case 4:
		if (cart.watch)
			ask_irq();
		break;
	}
}

static void interrupt_in(uint8_t lines)
{
	static const uint16_t at[] = { 0xc000, 0xc001, 0xe001 };

	if (mapper == 5) {
		board_write(0x5203, lines);
		clk += 3;
		board_write(0x5204, 0x80);
		clk += 3;
		ask_irq();
		return;
	}
	for (unsigned i = 0; i < 3; i++) {
		board_write(at[i], lines);
		clk += 3;
	}
}
static void copy_sprites(unsigned page)
{
	ref_ppu_sprites(pages[page], clk);
	put(DMA, (uint16_t)page, 0, clk);
	clk += 511;
	if (counts && one_in(2)) {
		ref_ppu_to(clk);
		if (ref_ppu_over_at() > clk)
			ask_irq();
	}
}

/* Something by chance.  calm: what a program does while the picture is drawn; else all */
static void something(bool calm)
{
	bool blank = nes.ppu.line >= 240 || !nes.ppu.shown;

	if (nes.ppu.flags & nes.ppu.ctrl & 0x80 && one_in(5)) {
		ref_ppu_to(clk);
		put(NMI_AT, 0, 0, clk - 1)->answer = ref_ppu_nmi_at(clk - 1);
	}
	if (nes.ppu.line == last_line() && !nes.ppu.shown && one_in(3)) {	/* it begins in the pre-render line */
		write(1, 0x1e);
		return;
	}
	if (nes.ppu.line < 239 && nes.ppu.dot < 257 && !nes.ppu.shown && one_in(6)) {	/* or between two lines, first without sprites */
		clk += clocks_for(257 + (int)any(64) - nes.ppu.dot);
		write(1, 0x0e);
		clk += 2 + (int32_t)any(80);
		if (any(3))
			write(1, 0x1e);
		return;
	}
	if (!blank && nes.ppu.line < 236 && nes.ppu.dot < 318 && one_in(25)) {	/* off when the sprites of a line are ready, and on in it */
		uint8_t mask = nes.ppu.mask;

		clk += clocks_for(316 + (int)any(22) - nes.ppu.dot);
		write(1, mask & 0xe7);
		clk += 8 + (int32_t)any(90);
		write(1, mask | 0x10);
		return;
	}
	if (counts && !blank && nes.ppu.line < 236 && nes.ppu.dot < 318 && one_in(12)) {	/* the table changes where its tiles begin */
		clk += clocks_for(318 + (int)any(10) - nes.ppu.dot);
		write(0, any(3) ? (nes.ppu.ctrl & 0xe7) | 0x10 : nes.ppu.ctrl ^ 0x18);
		ref_ppu_to(clk);
		ask_irq();
		return;
	}
	switch (any(blank ? 18 : 16)) {
	case 0: case 1:
		write(0, (uint8_t)(one_in(3) ? any(256) : (nes.ppu.ctrl & 0xfc) | any(4)));
		if (nes.ppu.flags & nes.ppu.ctrl & 0x80 && one_in(2)) {
			ref_ppu_to(clk);
			put(NMI_AT, 0, 0, clk - 1)->answer = ref_ppu_nmi_at(clk - 1);
		}
		break;
	case 2:
		write(1, blank || one_in(4) ? usual_mask() : (uint8_t)(nes.ppu.mask ^ (1 << any(one_in(3) ? 8 : 3))));
		break;
	case 3: case 4: case 5:
		write(5, (uint8_t)any(256));
		clk += 1 + (int32_t)any(6);
		if (any(4))
			write(5, (uint8_t)any(256));
		break;
	case 6: case 7:
		address(blank && !one_in(4) ? some_address() : (uint16_t)any(0x3000));
		break;
	case 8: case 9:
		for (unsigned i = any(3) ? 1 : any(20); i; i--) {
			put(READ, 2, 0, clk)->answer = ref_ppu_read(2, clk);
			clk += i > 1 ? 7 : 1;
		}
		break;
	case 10: case 11:
		if (one_in(4) && nes.ppu.line < 239 && nes.ppu.dot < 257)	/* while the sprites are read */
			clk += clocks_for(258 + (int)any(64) - nes.ppu.dot);
		board_does();
		if (counts && one_in(4)) {
			clk += (int32_t)any(one_in(2) ? 200 : 3);
			ref_ppu_to(clk);
			if (ref_ppu_over_at() > clk)
				ask_irq();
		}
		break;
	case 12:
		if (!calm || one_in(10)) {
			static const uint8_t regs[] = { 3, 4, 7, 7 };

			write(regs[any(4)], (uint8_t)any(256));
			if (one_in(6)) {
				unsigned reg = one_in(3) ? 4 : 7;

				put(READ, (uint16_t)reg, 0, clk)->answer = ref_ppu_read(reg, clk);
				clk++;
			}
		}
		break;
	case 13: question(); break;
	case 14:
		ref_ppu_to(clk);
		put(TO, 0, 0, clk);
		if (one_in(2))
			put(NMI, 0, 0, clk - 1)->answer = ref_ppu_nmi(clk - 1);
		if (one_in(3))
			put(NMI, 0, 0, clk)->answer = ref_ppu_nmi(clk), clk++;
		break;
	case 15:
		if (!calm || one_in(20)) {
			uint8_t reg = (uint8_t)any(8);

			put(READ, reg, 0, clk)->answer = ref_ppu_read(reg, clk);
			clk++;
			if (reg == 7 && any(2)) {			/* again at once, as with an index that crosses a page */
				put(READ, reg, 0, clk)->answer = ref_ppu_read(reg, clk);
				clk++;
			}
		}
		break;
	case 16: stream(); break;
	case 17:
		if (any(4))
			write(3, one_in(5) ? (uint8_t)any(256) : one_in(8) ? 8 : 0);
		clk += 6 + (int32_t)any(2);
		copy_sprites(any(PAGES));
		break;
	}
}

/* One register again and again, every few dots: lines in many parts, and more changes than lines.c has room for */
static void hammer(void)
{
	unsigned which = any(8), n = any(one_in(3) ? 500 : 80), wait = 1 + any(one_in(3) ? 30 : 6);
	uint8_t ctrl = nes.ppu.ctrl, mask = nes.ppu.mask;

	while (n-- && ref_ppu_over_at() > clk + 40) {
		ref_ppu_to(clk);
		switch (which < 6 ? which : any(6)) {
		case 0: write(0, one_in(8) ? (uint8_t)any(256) : ctrl ^ (uint8_t)(any(4) | any(2) << 4)); break;
		case 1: write(1, one_in(9) ? mask : mask ^ (uint8_t)(1 << any(one_in(9) ? 8 : 3))); break;
		case 2: write(1, mask ^ (uint8_t)(0x20 << any(3))); break;
		case 3: write(5, (uint8_t)any(256)); break;
		case 4: write(6, (uint8_t)any(256)); break;
		case 5: board_does(); break;
		}
		if (one_in(20)) {
			put(READ, 2, 0, clk)->answer = ref_ppu_read(2, clk);
			clk++;
		}
		clk += (int32_t)any(wait);
	}
}
/* Every line, or each second one and so on, has its own scroll or banks, which are set behind the line before */
static void raster(void)
{
	unsigned which = any(6), n = any(240), lines = 1 + any(one_in(2) ? 2 : 20), at = 250 + any(80), wobble = any(20);

	if ((counts && one_in(2)) || mapper == 5)
		interrupt_in((uint8_t)any(mapper == 5 ? 240 : 60));
	while (n-- && nes.ppu.line + lines < 236) {
		int dot = (nes.ppu.line + (int)lines - (nes.ppu.dot < (int)at)) * 341 + (int)(at + any(wobble + 1));

		clk += clocks_for(dot - nes.ppu.line * 341 - nes.ppu.dot);
		switch (which) {
		case 0: case 1:
			write(5, (uint8_t)any(256));
			clk += 3 + (int32_t)any(4);
			write(5, (uint8_t)any(240));
			break;
		case 2: address((uint16_t)any(0x8000)); break;
		case 3: write(0, nes.ppu.ctrl ^ (uint8_t)(any(4) | any(4) << 3)); break;
		case 4: board_does(); break;
		case 5:
			address((uint16_t)any(0x8000));
			clk += 3;
			board_does();
			break;
		}
		ref_ppu_to(clk);
		if (counts && one_in(2))
			ask_irq();
	}
}
/* 2001 or fine x change so often in a line that it has about as many parts as lines.c keeps, and then 2001 at its end */
static void full_line(void)
{
	unsigned fine = any(3);

	clk += clocks_for(341 - nes.ppu.dot + 5 + (int)any(20));
	for (unsigned n = 12 + any(6); n; n--) {
		if (fine) {
			write(5, (uint8_t)any(256));
			write(5, (uint8_t)any(240));
			clk += (int32_t)any(3);
		} else {
			write(1, nes.ppu.mask ^ (uint8_t)(0x20 << any(3)));
			clk += 2 + (int32_t)any(3);
		}
	}
	for (unsigned n = 1 + any(2); n; n--) {
		ref_ppu_to(clk);
		if (nes.ppu.dot < 250)
			clk += clocks_for(250 + (int)any(9) - nes.ppu.dot);
		write(1, nes.ppu.mask ^ (uint8_t)(any(2) << 5 | any(2) | (any(3) ? 8 << any(2) : 0)));
		ref_ppu_to(clk);
	}
}
/* Rendering goes off between two lines, colours change, and it goes on again: a picture with many colours */
static void many_colours(void)
{
	unsigned n = any(70), lines = 1 + any(6), at = 250 + any(20), how = any(4);

	while (n-- && nes.ppu.line < 230) {
		int dot = (nes.ppu.line + (int)any(lines) + (nes.ppu.dot >= (int)at)) * 341 + (int)at;

		clk += clocks_for(dot - nes.ppu.line * 341 - nes.ppu.dot);
		if (how)
			write(1, 0x06);
		clk += 3;
		address((uint16_t)(0x3f00 + any(32)));
		clk += 3;
		write(7, (uint8_t)any(64));
		clk += 3;
		address((uint16_t)any(0x3000));
		clk += 1 + (int32_t)any(3);
		if (how)
			write(1, how == 1 ? 0x0e : 0x1e);
		ref_ppu_to(clk);
	}
}

static void first_time(unsigned pictures)
{
	static unsigned picture_style;
	bool below = false, dark = mapper == 30 && one_in(2);

	fast = false;
	memset(ref_nes_picture, 0, sizeof(seen[0]));
	memset(nes_picture, 0, sizeof(seen[0]));
	picture_style = any(12);						/* 0: much is done all the time; else little while it is drawn */
	ref_nes_blind = 0;
	for (unsigned k = 0; k < pictures; k++) {
		if (one_in(5)) {
			ref_nes_blind ^= 1;
			put(BLIND, 0, ref_nes_blind, clk);
		}
		if (cart.watch && one_in(2))				/* the processor asks at the beginning of each picture */
			ask_irq();
		if (below) {						/* now it is in line 0, too: memories() */
			clk += (int32_t)any(2000);
			write(3, 8);
		}
		below = one_in(10);
		if (below) {
			clk += (int32_t)any(200);
			if (!one_in(3))
				write(3, 0);
			copy_sprites(0);
			write(1, 0x1e);
		}
		if (one_in(10))						/* nobody does anything */
			clk = ref_ppu_over_at() + (int32_t)any(5);
		if (picture_style && one_in(2)) {			/* as most programs: all is set in the blank */
			clk += (int32_t)any(1200);
			while (one_in(2))
				stream();
			if (mapper == 5 ? one_in(2) : counts && one_in(4))	/* an interrupt in one of the first lines */
				interrupt_in((uint8_t)any(mapper == 5 ? 30 : 3));
			address((uint16_t)any(0x3000));
			if (one_in(2)) {
				write(5, (uint8_t)any(256));
				clk += 3;
				write(5, (uint8_t)any(240));
				clk += 3;
			}
			write(0, one_in(2) ? 0x90 : (uint8_t)any(256));
			clk += 3;
			write(1, usual_mask());
			if (counts && one_in(2)) {
				ask_irq();
				if (one_in(2))
					copy_sprites(any(PAGES));
			}
		}
		/* its maps can lie in the memory for patterns, and lines.c has not looked yet when they are written */
		if (dark && !k && nes.ppu.line >= 240 && clk < ref_ppu_over_at()) {
			write(1, 0);
			clk = ref_ppu_over_at();
		} else if (dark && k == 1) {
			address((uint16_t)(0x2000 + any(0xf00)));
			for (unsigned i = any(20); i; i--, clk += 3)
				write(7, (uint8_t)any(256));
			write(1, 0x1e);
		}
		while (ref_ppu_over_at() > clk) {
			int32_t d;

			ref_ppu_to(clk);
			d = gap();
			if (picture_style && nes.ppu.line < 240 && any(3))
				d += (int32_t)any(5000);
			if (clk + d > ref_ppu_over_at() && counts && one_in(3) && clk < ref_ppu_over_at() - 90) {
				clk = ref_ppu_over_at() - 90 + (int32_t)any(50);	/* it goes on counting into the next picture */
				write(0, 0x08);
				address((uint16_t)(0x2000 | any(0x1000)));		/* A12 goes up when the picture is over: 8.3 */
				board_write(0xe000, 0);
				clk += 3;
				board_write(0xe001, 0);
				continue;
			}
			if (clk + d > ref_ppu_over_at()) {
				d = ref_ppu_over_at() - clk + (one_in(4) ? (int32_t)any(5) : 0);
				if (one_in(8)) {			/* as if sprites were copied just then */
					put(NMI_AT, 0, 0, clk - 1)->answer = ref_ppu_nmi_at(clk - 1);
					d += 520;
				}
			}
			clk += d;
			if (ref_ppu_over_at() > clk || one_in(5)) {
				ref_ppu_to(clk);
				if (picture_style > 7 && nes.ppu.line < 230 && one_in(3))
					picture_style == 8 ? hammer() : picture_style == 9 ? many_colours() :
						picture_style == 10 ? raster() : full_line();
				else
					something(picture_style);
			}
		}
		ref_ppu_to(clk);
		cart_to(clk);
		ref_ppu_rebase(clk);
		cart_rebase(clk);
		put(END, (uint16_t)k, 0, clk);
		clk = 0;
		after[k] = nes;
		if (!ref_ppu_fits(&nes.ppu) || !cart_fits(&nes.board))
			exit((printf("case %u: this state cannot be loaded\n", case_no), 1));
		memcpy(more_after[k], nes_more, nes_more_size);
		if (!ref_nes_blind)
			memcpy(seen[k], ref_nes_picture, sizeof(seen[k]));
		if (one_in(6)) {
			put(LOAD, 0, 0, 0);
			ref_ppu_loaded();
		} else if (one_in(mapper == 30 ? 4 : 40)) {		/* 30: its maps lie in the memory for patterns */
			nes.clk = 0;
			put(RESET, 0, 0, 0);
			ref_ppu_reset();
			clk = 7;
		}
	}
}

/* ---------------------------------------------------------------- the second time, with lines.c */

static void tell(const op_t *o)
{
	printf("  %6u %-9s %04x %02x  clock %6d  line %3d dot %3d  answer %d\n", (unsigned)(o - ops), op_names[o->kind], o->a, o->v,
		o->clock, o->line, o->dot, o->answer);
}
static bool wrong(unsigned i, const char *what, int32_t is)
{
	printf("case %u (mapper %u, region %u), step %u: %s: %d, not %d\n", case_no, mapper, nes.region, i, what, is,
		ops[i].answer);
	for (unsigned k = i > 12 ? i - 12 : 0; k <= i; k++)
		tell(&ops[k]);
	return false;
}

#define FIELD(f) { offsetof(nes_t, f), sizeof(nes.f), #f }
static const struct { size_t at, size; const char *name; } fields[] = {
	FIELD(vram), FIELD(ppu.v), FIELD(ppu.t), FIELD(ppu.fine), FIELD(ppu.second), FIELD(ppu.ctrl), FIELD(ppu.mask),
	FIELD(ppu.flags), FIELD(ppu.ahead), FIELD(ppu.oam_at), FIELD(ppu.bus), FIELD(ppu.faded), FIELD(ppu.pal),
	FIELD(ppu.oam), FIELD(ppu.line), FIELD(ppu.dot), FIELD(ppu.dots), FIELD(ppu.odd), FIELD(ppu.nmi),
	FIELD(ppu.over), FIELD(ppu.no_flag), FIELD(ppu.warm), FIELD(ppu.lazy), FIELD(ppu.phase), FIELD(ppu.on),
	FIELD(ppu.shown), FIELD(ppu.shown_in), FIELD(ppu.v_in), FIELD(ppu.read_in), FIELD(ppu.write_in),
	FIELD(ppu.store), FIELD(ppu.flags_in), FIELD(ppu.latched), FIELD(ppu.fetched), FIELD(ppu.address),
	FIELD(ppu.low), FIELD(ppu.high), FIELD(ppu.attr_low), FIELD(ppu.attr_high), FIELD(ppu.attr_next),
	FIELD(ppu.tile), FIELD(ppu.attr), FIELD(ppu.pattern_low), FIELD(ppu.pattern_high), FIELD(ppu.oam_byte),
	FIELD(ppu.looking), FIELD(ppu.left), FIELD(ppu.found_zero), FIELD(ppu.zero), FIELD(ppu.found_at),
	FIELD(ppu.found_full), FIELD(ppu.found), FIELD(ppu.sprite_y), FIELD(ppu.sprite_tile), FIELD(ppu.sprite_low),
	FIELD(ppu.sprite_high), FIELD(ppu.sprite_attr), FIELD(ppu.sprite_x), FIELD(ppu.begun), FIELD(ppu.left_out),
	FIELD(ppu.spare), FIELD(board.reg), FIELD(board.bank), FIELD(board.now), FIELD(board.count),
	FIELD(board.latch), FIELD(board.when), FIELD(board.irq), FIELD(board.exram), FIELD(board), FIELD(ram),
	FIELD(cpu), FIELD(apu), FIELD(clk), FIELD(region),
};
static bool same_state(unsigned i, const nes_t *right, const uint8_t *more)
{
	const uint8_t *a = (const uint8_t *)&nes, *b = (const uint8_t *)right;

	if (!memcmp(a, b, sizeof(nes)) && !memcmp(nes_more, more, nes_more_size))
		return true;
	wrong(i, "the state", 0);
	for (unsigned f = 0; f < sizeof(fields) / sizeof(*fields); f++)
		for (size_t n = fields[f].at; n < fields[f].at + fields[f].size; n++)
			if (a[n] != b[n]) {
				printf("  %s+%u is %02x, not %02x\n", fields[f].name, (unsigned)(n - fields[f].at), a[n], b[n]);
				break;
			}
	return false;
}
static bool same_picture(unsigned i, unsigned k)
{
	unsigned places = 0;

	for (int y = SHOWN_FIRST; y < SHOWN_END; y++)
		for (int x = 0, from = -1; x <= 256; x++) {
			bool same = x == 256 || nes_picture[y][x] == seen[k][y][x];

			if (!same && from < 0)
				from = x;
			if (same && from >= 0 && places++ < 8) {
				if (places == 1)
					wrong(i, "the picture", 0);
				printf("  line %d, dots %d-%d begin with %03x, not %03x\n", y, from, x - 1, nes_picture[y][from], seen[k][y][from]);
			}
			if (same)
				from = -1;
		}
	return !places;
}

static int32_t do_it(const op_t *o)			/* with the one whose turn it is; the answer, if it is a question for both */
{
	int32_t c = o->clock;

#define WHO(f) (fast ? ppu_##f : ref_ppu_##f)
	switch (o->kind) {
	case WRITE: WHO(write)(o->a, o->v, c); break;
	case READ: return WHO(read)(o->a, c);
	case TO: WHO(to)(c); break;
	case NMI: return WHO(nmi)(c);
	case BOARD: cart_write(o->a, o->v, c); break;
	case BOARD_READ: return cart_read(o->a, c);
	case DMA: WHO(sprites)(pages[o->a], c); break;
	case NMI_AT: WHO(to)(c + 1); return WHO(nmi_at)(c);
	case OVER_AT: WHO(to)(c); return WHO(over_at)();
	case IRQ_AT:
		if (fast && case_no % 4 == 3)				/* what was foreseen behind the last access still holds */
			break;
		WHO(to)(c);
		cart_to(c);
		break;
	case END:
		WHO(to)(c);
		cart_to(c);
		WHO(rebase)(c);
		cart_rebase(c);
		break;
	case LOAD: WHO(loaded)(); break;
	case RESET: nes.clk = 0; WHO(reset)(); break;
	case BLIND: *(fast ? &nes_blind : &ref_nes_blind) = o->v; break;
	}
	return o->answer;
}

static bool second_time(void)
{
	fast = true;
	nes_blind = 0;
	ppu_loaded();
	for (unsigned i = 0; i < nops; i++) {
		const op_t *o = &ops[i];
		int32_t is = do_it(o);

		if (is != o->answer)
			return wrong(i, "the answer", is);
		if (case_no & 1 && cart.watch && o->kind <= LAST_ACCESS && o[1].kind != FLAGS_AT) {	/* as cpu_mips.h does */
			if (cart.counts)
				cart_to(o->clock + (o->kind == DMA ? 511 : 1));
			if (!nes.board.irq)
				ppu_irq_at();
		}
		if (o->kind == FLAGS_AT) {
			is = ppu_flags_at(o->clock);
			if (is > o->answer || is <= o->clock)
				return wrong(i, "ppu_flags_at()", is);
			*(is == o->answer ? &flags_exact : &flags_early) += 1;
		} else if (o->kind == IRQ_AT) {
			is = ppu_irq_at();
			if (is && cart.counts && cart_irq_at() < is)		/* it can count clocks, too: as the processor asks */
				is = cart_irq_at();
			if (is == 0) {
				irqs_unknown += cart.steps || cart.mapper == 5;
				continue;
			}
			irqs_known++;
			if (is != o->answer && !(o->answer == NEVER && is >= ppu_over_at()))
				return wrong(i, "ppu_irq_at()", is);
		} else if (o->kind == END) {
			if (!same_state(i, &after[o->a], more_after[o->a]) || (!nes_blind && !same_picture(i, o->a)))
				return false;
		}
	}
	return true;
}

/* So many steps with one of the two, and then everything that is under way is in nes */
static void begin_again(void)
{
	nes = first;
	memcpy(nes_more, more_first, nes_more_size);
	cart_maps();
}
static void some_steps(bool with, unsigned n, int32_t clock)
{
	begin_again();
	fast = with;
	nes_blind = ref_nes_blind = 0;
	if (fast)
		ppu_loaded();
	else
		ref_ppu_loaded();
	for (unsigned i = 0; i < n; i++)
		do_it(&ops[i]);
	if (fast)
		lines_settle(clock);
	else
		ref_ppu_to(clock);
	cart_to(clock);
}
static void find_first(void)
{
	for (unsigned i = 0; i < nops; i++) {
		unsigned kind = ops[i].kind;
		int32_t next = i + 1 < nops ? ops[i + 1].clock : 0;
		int32_t c = ops[i].clock + (kind == DMA ? 511 : kind != TO && kind != IRQ_AT);

		if (kind == END || kind == LOAD)
			c = 0;
		if (c < next)
			c = next;
		some_steps(false, i + 1, c);
		after[0] = nes;
		memcpy(more_after[0], nes_more, nes_more_size);
		some_steps(true, i + 1, c);
		if (!same_state(i, &after[0], more_after[0])) {
			printf("before clock %d\n", c);
			return;
		}
	}
	printf("the state is right behind each step\n");
}

static bool one_case(void)
{
	seed = case_no * 2654435761u + 12345;
	for (unsigned i = 0; i < 8; i++)
		any(2);
	cartridge();
	counts = cart.watch == WATCH_A12;
	more_kept = realloc(more_kept, nes_more_size + 1);
	more_first = realloc(more_first, nes_more_size + 1);
	for (unsigned k = 0; k < PICTURES; k++)
		more_after[k] = realloc(more_after[k], nes_more_size + 1);
	nops = 0;
	fast = false;
	state();
	first = nes;
	memcpy(more_first, nes_more, nes_more_size);
	first_time(2 + any(PICTURES - 1));
	if (loud)
		for (unsigned i = 0; i < nops; i++)
			tell(&ops[i]);
	if (search) {
		find_first();
		return true;
	}
	begin_again();
	return second_time();
}

static void stopped(int sig)				/* painter_plain.c has found something */
{
	(void)sig;
	printf("case %u\n", case_no);
	exit(1);
}
int main(int argc, char **argv)
{
	unsigned cases = argc > 1 ? (unsigned)atoi(argv[1]) : 2000, from = argc > 2 ? (unsigned)atoi(argv[2]) : 0, faults = 0;

	if (argc > 2 && argv[1][0] == '-') {
		loud = argv[1][1] == 'v';
		search = argv[1][1] == 'd';
		cases = 1;
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	signal(SIGABRT, stopped);
	ops = malloc(OPS * sizeof(*ops));
	file = malloc(16 + 0x20000 + 16 * 0x2000);
	for (unsigned i = 0; i < 512; i++)
		nes_rgb[i] = (uint16_t)i;
	for (case_no = from; case_no < from + cases && faults < 4; case_no++)
		faults += !one_case();
	for (unsigned i = 0; i < 64; i++) {
		if (lines_way_names[i])
			printf("%-28s %u\n", lines_way_names[i], lines_ways[i]);
		else if (i < WAYS && cases >= 2000)
			faults += !!printf("way %u of lines.c was never taken\n", i);
	}
	printf("%u cases, %u faults; interrupts foreseen %u, not known %u; flags foreseen %u, too early %u\n", case_no - from,
		faults, irqs_known, irqs_unknown, flags_exact, flags_early);
	return faults != 0;
}
