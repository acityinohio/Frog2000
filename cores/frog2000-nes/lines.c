/* SPDX-License-Identifier: MIT
 *
 * lines.c: the picture chip without drawing, by arithmetic.  ppu.c says what has to come out, dot by dot.
 *
 * The chip is in one of three phases:
 *
 * IDLE	It reads nothing for itself: the lines 240 to 260, and all lines as long as rendering is off.  Nothing happens
 *	there but what the program does, and a flag that goes up in line 241.  An access does at once all that it does (an
 *	address in v works two dots later, 2007 takes five: nobody can see it before the clock behind the next one).  Only
 *	if the very next clock brings another access to the chip (INC 2007) this is taken back, and the dots are done one
 *	by one: undo().  Lines of the picture have one colour then, and a run ends where it changes: fill_is().  window()
 *	says between which clocks an access need not ask for anything of this.
 * LINES	It draws.  Nothing is done until somebody asks or changes something.  The unit of this phase is what makes one
 *	line of the picture: dot 257 of the line before it to its dot 256 (UNIT, below).  A change closes the lines before
 *	it, as a run (lines.h), and then goes into the unit in which it comes: into all of it, if nothing of it was used
 *	there before, or it cuts the line into parts (cut_tiles(), cut_dots(), cut_sprites()).  If a tile or the sprites
 *	got half of their bytes before a change and half behind it, the line is drawn here by hand: draw_odd().
 * EXACT	The dots are done one by one by the code of ppu.c, which is taken in here as it is.  That is right for all that
 *	is not worth a short way, and slow: 2004 and 2007 while the chip draws, rendering that goes off in the middle of a
 *	picture, a program that changes more in a line than there are PIECES, boards that want to see every dot.
 *	replay() goes there from LINES, leave_exact() goes back as soon as the chip is idle, or a line begins as usual.
 *
 * What boards see of the chip is found by arithmetic, too: rises of A12 (walk()), the lines that the MMC5 counts
 * (count_lines()), the tiles that change the latches of MMC2 and MMC4 (latches_at(), note_latched()).  ppu_irq_at()
 * keeps its answer until something changes that it hangs on (irq_known), for the processor asks behind every access.
 *
 * What is in nes.ppu is right only in the phase EXACT, and after ppu_rebase(): see idle_to() and replay().
 *
 * No source of an emulator was read for it.
 */
#include <string.h>
#include "nes.h"
#include "lines.h"

static bool dots_shown;				/* what one_dot() draws is wanted, */
static int drawn;				/* behind these pixels of the line: they are noted already */
static void stored(uint8_t *at, uint8_t v);
static uint8_t looked(uint16_t a, unsigned kind, int32_t dot);
#define cart_look looked
#define PICTURE(line, x, c, mask) \
	do { if (dots_shown && (int)(x) >= drawn) nes_picture[line][x] = nes_rgb[(c) | ((mask) & 0xe0) << 1]; } while (0)
#define STORE(at, v) stored(at, v)
#define ppu_to simple_to
#define ppu_address simple_address
#define ppu_maps simple_maps
#define ppu_nmi simple_nmi
#define ppu_read simple_read
#define ppu_write simple_write
#define ppu_power simple_power
#define ppu_reset simple_reset
#define ppu_rebase simple_rebase
#define ppu_loaded simple_loaded
#define ppu_store simple_store
#define ppu_nmi_at simple_nmi_at
#define ppu_over_at simple_over_at
#define ppu_flags_at simple_flags_at
#define ppu_irq_at simple_irq_at
#define ppu_sprites simple_sprites
#include "ppu.c"
#undef ppu_to
#undef ppu_address
#undef ppu_maps
#undef ppu_nmi
#undef ppu_read
#undef ppu_write
#undef ppu_power
#undef ppu_reset
#undef ppu_rebase
#undef ppu_loaded
#undef ppu_store
#undef cart_look
#undef ppu_nmi_at
#undef ppu_over_at
#undef ppu_flags_at
#undef ppu_irq_at
#undef ppu_sprites

#define COLD __attribute__((noinline, cold))
#define SELDOM(x) __builtin_expect(!!(x), 0)
#define OFTEN(x) __builtin_expect(!!(x), 1)
#define P (&nes.ppu)
typedef uint32_t __attribute__((may_alias)) word_t;

#ifdef LINES_COUNT				/* test/lines.c wants to know which ways were taken */
#include <stdio.h>
unsigned lines_ways[64];
const char *lines_way_names[64];
#define WAY(n, name) (lines_ways[n]++, lines_way_names[n] = name)
#else
#define WAY(n, name) (void)0
#endif

run_t lines_runs[RUNS];
unsigned lines_n;
banks_t lines_banks[BANK_SETS];
colours_t lines_colours[COLOUR_SETS];

/* ---------------------------------------------------------------- what this file knows beside nes.ppu */

/* UNIT: unit u makes line u.  Offset 0 is dot 257 of line u - 1, 84 is dot 0 of line u and 340 its dot 256.  Unit 0
 * begins in the pre-render line, and the dots 1 to 256 there have the offsets -256 to -1; unit 240 is over with offset 83.
 *	0	v takes the column of t (unit 0: in 23 to 47 also the row)
 *	4 + 8s, 6 + 8s		both patterns of sprite s are read
 *	TILE(k), k = 0 to 33	tile k: its number, in +2 its colours, in +4 and +6 its pattern; v goes on behind +7
 *	85 + x	pixel x
 *	149 to 340	the sprites of the next line are looked for */
enum { UNIT = 341, O_SPRITE = 4, O_ZERO = 84, O_PIXEL = 85, O_SEARCH = 149 };
#define TILE(k) ((int)(k) < 2 ? 64 + 8 * (int)(k) : 69 + 8 * (int)(k))

enum { IDLE, LINES, EXACT };
typedef struct {				/* a piece of a line: tiles from number k on */
	uint16_t v;				/* as if tile 0 were also from this piece */
	uint8_t k, table, banks;
} tiles_t;
typedef struct { uint8_t x, fine, mask; } dots_t;	/* and dots from x on */
typedef struct { uint8_t low, high, colours, k; } odd_t;	/* what is read for tile k, half of it before a change */
enum { PIECES = 16, LOGGED = 96, ODDS = 4 };
typedef struct { int32_t clock; uint16_t t; uint8_t reg, v, second, banks; } log_t;

static struct {
	/* accesses in the clocks from .. end - 1 have a short way */
	int32_t from, end;
	int32_t oam_end;			/* PAL: from here on the address of OAM runs (23.3), and 2003 and 2004 have none */
	int32_t still;				/* LINES: until this clock every read of 2002 gives what is in nes.ppu.flags */
	int32_t known;				/* nes.ppu.nmi is right up to this clock, and did not change behind it */
	uint8_t phase;
	uint8_t filling;			/* from .. end lies in lines of the picture, and rendering is off */
	uint8_t hot;				/* clock from - 1 follows an access to 2007: 1 a write, 2 a read */
	uint8_t was;				/* nes.ppu.ahead before this read, or the colour before this write */
	/* ppu_irq_at(): the answer holds as long as the board waits for the same step */
	uint8_t irq_known;
	uint8_t irq_check;			/* somebody may have written to it */
	uint8_t irq_tail;			/* it hangs on the address at the end of the picture: on v or t */
	unsigned irq_left;			/* cart_steps_left() */
	int32_t irq_at;
	/* what the board wants */
	uint8_t a12;				/* it counts steps, and steps_to() does them */
	uint8_t mmc5;				/* it counts lines: count_lines().  Two sets of banks: for sprites, for the background */
	uint8_t latches;			/* MMC2, MMC4: four sets, and tiles choose between them */
	uint8_t slow;				/* it needs the dots one by one */
	uint8_t idle;				/* it wants to see addresses in the blank, */
	uint8_t every;				/* each of them */
	uint8_t sets;				/* so many sets of banks belong together */
	uint8_t simple;				/* the places of patterns as they are now need the dots one by one */
	uint8_t map_in_chr;			/* a map lies in the memory for patterns, or once did */
	uint8_t exram;				/* MMC5: a map lies in exram now: nes_exram_seen */
	uint8_t needs;				/* noted lines need the memory and the sprites as they are */
	uint8_t dirty;				/* there may be something under way in a line, though none is drawn */
	uint8_t new_colours;			/* the colours have changed since the last set was made */
	uint8_t group;				/* lines_banks[]: the first set of those that hold now */
	uint8_t bank, sbank;			/* that of the background and that of sprites.  MMC2: group */
	uint8_t cells_used;
	uint8_t banks_used, colour, colours_used;	/* how many painter_draw() needs; the last set of colours that was made */
	uint8_t next_simple, next_in_chr, next_exram;	/* banks_next() */
	/* lines with rendering off */
	int32_t fill_from;			/* the dot behind the last one that is noted */
	uint16_t fill;				/* its colour: backdrop() */
	uint16_t fill_store, fill_step;		/* hot: the colour from 2 dots behind the last access to 2007 on, and from 4 on */
	/* the phase LINES */
	int32_t u0, over;			/* the dots of unit 0, offset 0 and of line 240, dot 0 */
	uint8_t skip;				/* dot 340 of the pre-render line is left out */
	int16_t first, unit;			/* the first line that is not noted; the unit of the last change: then first is the same */
	uint8_t nt, nd, odds;
	uint8_t column, row;			/* v has got its column for unit first; its row: unit 0 */
	uint8_t sprites_read, sprite_ctrl, sprite_banks;	/* they were read for line first with these */
	uint8_t cut;				/* no: the banks have changed between them, and these sets had the bytes of place s */
	uint8_t low_from[8], high_from[8];
	int32_t asked;				/* the dot in which ppu_to() was called: banks change there */
	int32_t hit, ninth;			/* the dots before which the bits 6 and 5 of 2002 go up, as far as is known now */
	uint8_t hit_known, ninth_known;
	uint8_t none_239;			/* 8 or 16: with this height no sprite is in line 239 */
	int16_t hit_from, ninth_from;		/* lines before these are done */
	int16_t step_u, step_o;			/* all accesses of the chip before this one have been seen by the board */
	int16_t lines_seen;			/* MMC5: cart_lines() */
	uint8_t latch, last_latch, back_latch;	/* MMC2: the latches where unit first begins, the line before it, unit back_u */
	uint16_t back_v;			/* of the last line that close_lines() closed */
	/* where replay() begins: the beginning of unit back_u in which nobody changed anything */
	int16_t back_u;				/* -1: dot 1 of the pre-render line, from back */
	uint8_t back_whole;			/* all of back is right, else only the registers */
	uint8_t back_bank;
	uint8_t logged;				/* changes since then */
	int16_t log_unit;			/* the unit of the last one */
	int16_t no_sprites;			/* nobody knows the sprites of this unit: resume_lines() */
	tiles_t tiles[PIECES];
	dots_t dots[PIECES + 1];		/* one more for late_pixels() */
	odd_t odd[ODDS];
	log_t log[LOGGED];
	ppu_t back;
} L;

static uint8_t slots[241];			/* 8 x 16: bit s: place s of found[] has its patterns in the upper half, or is empty */
static uint8_t slots_known;			/* bit 0: slots[], bit 1: latching[] are as OAM is now */
static uint8_t slots_all;			/* no place has them in the lower half */

static uint8_t nobody[0x400];			/* what a program reads where nobody answers: the address */

/* ---------------------------------------------------------------- where is a dot? */

/* ppu_clock_of() and clock_behind() of ppu.c: the clock of the last access before this dot, and of the first one
 * behind it */
static inline int32_t clock_of(int32_t dot)
{
	return SELDOM(nes.region == PAL) ? ppu_clock_of(dot) : (int32_t)((uint32_t)(dot + 0x30000) / 3) - 0x10000;
}
static inline int32_t clock_at(int32_t dot)
{
	return SELDOM(nes.region == PAL) ? clock_behind(dot) : clock_of(dot + 2);
}

static inline int place(int32_t dot, int *offset)	/* the answer is the unit */
{
	int32_t d = dot - L.u0;

	if (d >= 83 && L.skip)
		d++;
	if (d < 0) {
		*offset = d;
		return 0;
	}
	*offset = (int)((uint32_t)d % UNIT);
	return (int)((uint32_t)d / UNIT);
}
static inline int32_t dot_at(int unit, int offset)
{
	return L.u0 + unit * UNIT + offset - (L.skip && (unit || offset > 83));
}

/* ---------------------------------------------------------------- the line of the interrupt (6.2) */

static void nmi_to(int32_t clock)
{
	int32_t n = clock - L.known;
	unsigned on = (P->flags & P->ctrl) >> 7;

	if (n <= 0)
		return;
	P->nmi = (uint8_t)(n > 7 ? 0u - on : (unsigned)P->nmi << n | ((1u << n) - 1) * on);
	L.known = clock;
}

/* ---------------------------------------------------------------- what the painter needs */

static void draw(void)
{
	painter_draw();
	lines_n = L.needs = L.cells_used = 0;
	L.banks_used = PIECES + 2;				/* that many may be in use by a line that is not noted */
	L.colours_used = 1;
}

static void stored(uint8_t *at, uint8_t v)
{
	if (*at == v)
		return;
	if (L.needs)
		draw();
	*at = v;
	if (cart.chr_ram && (uintptr_t)(at - cart.chr_ram) < cart.chr_ram_size) {
		tiles_changed(at);
		lines_maps_written |= L.map_in_chr;
	} else {
		lines_maps_written = 1;
	}
}

static run_t *new_run(unsigned kind, int first, int end)
{
	run_t *r;

	if (SELDOM(lines_n >= RUNS))
		draw();
	r = &lines_runs[lines_n++];
	memset(r, 0, sizeof(*r));
	r->kind = (uint8_t)kind;
	r->first = (uint8_t)first;
	r->end = (uint8_t)end;
	return r;
}

/* The colours as they are now get a number.  Behind it new_run() must not draw: first this, then the run */
static unsigned colours_now(void)
{
	if (L.new_colours) {
		const word_t *now = (const word_t *)P->pal, *last = (const word_t *)lines_colours[L.colour].pal;
		uint32_t other = 0;

		L.new_colours = 0;
		for (unsigned i = 0; i < 8; i++)
			other |= now[i] ^ last[i];
		if (other) {
			if (L.colours_used == COLOUR_SETS)
				draw();
			L.colours_used++;
			L.colour = (L.colour + 1) % COLOUR_SETS;
			memcpy(lines_colours[L.colour].pal, now, 32);
		}
	}
	return L.colour;
}

/* The places of patterns and maps as they are now go into the sets behind group.  Are they others than those of
 * group? */
static bool banks_next(void)
{
	banks_t *b;

	if (L.banks_used + L.sets > BANK_SETS)
		draw();
	b = &lines_banks[(L.group + L.sets) % BANK_SETS];
	L.next_simple = L.next_in_chr = L.next_exram = 0;
	for (unsigned n = 0; n < L.sets; n++) {
		for (unsigned i = 0; i < 8; i++)
			b[n].chr[i] = (const uint8_t *)(nes_vrd[i] + (i << 10));
		if (L.sets > 1 && !cart_sets(n, b[n].chr))
			L.next_simple = 1;
		for (unsigned i = 0; i < 4; i++)
			b[n].map[i] = nes_vrd[8 + i] ? (const uint8_t *)(nes_vrd[8 + i] + ((8 + i) << 10)) : nobody;
		if (L.mmc5)				/* it was written while it was no map, and nobody said so */
			for (unsigned i = 0; i < 4; i++)
				L.next_exram |= b[n].map[i] == nes.board.exram;
	}
	lines_maps_written |= L.next_exram;
	if (!memcmp(b, &lines_banks[L.group], L.sets * sizeof(*b)) && L.next_simple == L.simple)
		return false;
	for (unsigned i = 0; i < 8; i++)			/* the painter knows patterns only there */
		if (!(cart.chr && (uintptr_t)(b->chr[i] - cart.chr) < cart.chr_size) &&
				!(cart.chr_ram && (uintptr_t)(b->chr[i] - cart.chr_ram) < cart.chr_ram_size))
			L.next_simple = 1;
	for (unsigned i = 0; i < 4; i++)
		L.next_in_chr |= cart.chr_ram && (uintptr_t)(b->map[i] - cart.chr_ram) < cart.chr_ram_size;
	return true;
}
static inline void banks_of_now(void)				/* which of them? */
{
	L.sbank = L.group;
	L.bank = L.group + (L.mmc5 && P->ctrl & 0x20);
}
static void banks_take(void)
{
	nes_vrd_new = 0;
	L.banks_used += L.sets;
	L.group = (L.group + L.sets) % BANK_SETS;
	L.simple = L.next_simple;
	lines_maps_written |= L.next_in_chr & ~L.map_in_chr;	/* until now stored() did not say it */
	L.map_in_chr |= L.next_in_chr;
	nes_exram_seen |= L.exram = L.next_exram;
	banks_of_now();
}
/* Before lines begin.  False: they have to be done dot by dot */
static bool banks_now(void)
{
	if (nes_vrd_new && banks_next())
		banks_take();
	nes_vrd_new = 0;
	banks_of_now();
	return !L.simple;
}

/* ---------------------------------------------------------------- rendering off: one colour */

enum { GREY = 0xe1 };						/* the bits of 2001 that count when a pixel leaves the chip */
/* so many dots later: a write to 2001 changes pixels that were made before */
static inline int late_grey(void) { return nes.region == PAL ? 0 : 2; }
static inline unsigned backdrop_raw(void) { return P->pal[(P->v & 0x3f00) == 0x3f00 ? P->v & 31 : 0]; }	/* 16.6 */
static inline unsigned backdrop(void)
{
	return (backdrop_raw() & (P->mask & 1 ? 0x30u : 0x3fu)) | (P->mask & 0xe0u) << 1;
}
static void note_fill(int line, int from, int end)		/* pixels */
{
	if (from < end && !nes_blind) {
		run_t *r = new_run(RUN_COLOUR, line, line + 1);

		r->from = (uint8_t)from;
		r->to = (uint8_t)(256 - end);
		r->backdrop = L.fill & 63;
		r->mask = (uint8_t)(L.fill >> 1 & 0xe0);
	}
}
/* All pixels before this dot have the colour L.fill; nes.ppu.dots and line are those of some dot in the picture */
static void fill_to(int32_t dot)
{
	int32_t zero = P->dots - P->line * UNIT - P->dot;	/* dot 0 of line 0 */
	int32_t a = L.fill_from - zero, b = dot - zero;
	int line = a < 0 ? 0 : (int)(a / UNIT), end = b < 0 ? 0 : (int)(b / UNIT);
	int from = a < 0 ? 0 : a % UNIT - 1, to = b < 0 ? 0 : b % UNIT - 1;

	if (b <= a)
		return;
	L.fill_from = dot;
	from = from < 0 ? 0 : from > 256 ? 256 : from;
	to = to < 0 ? 0 : to > 256 ? 256 : to;
	if (end > 240)
		end = 240, to = 0;
	if (line < end && from) {
		note_fill(line++, from, 256);
		from = 0;
	}
	if (line < end && !nes_blind) {
		run_t *r = new_run(RUN_COLOUR, line, end);

		r->backdrop = L.fill & 63;
		r->mask = (uint8_t)(L.fill >> 1 & 0xe0);
	}
	if (end < 240)
		note_fill(end, from, to);
}
static void fill_is(unsigned colour, int32_t from)
{
	if (colour != L.fill) {
		fill_to(from);
		L.fill = (uint16_t)colour;
	}
}

/* ---------------------------------------------------------------- phases */

static void begin_lines(void);
static void begin_fill(void)
{
	L.fill_from = P->dots - late_grey();
	L.fill = (uint16_t)backdrop();
}
static COLD void be_exact(void)
{
	WAY(0, "exact");
	nmi_to(clock_of(P->dots - 1));
	L.phase = EXACT;
	L.from = L.end = L.still = -NEVER;
	L.hot = 0;
	drawn = 0;
	if (P->line < 240 && P->dot > 1 + late_grey() && P->dot <= 256 + late_grey())
		drawn = P->dot - 1 - late_grey();
	dots_shown = true;
}
/* The same from IDLE: in the lines of the picture two pixels are on their way out */
static COLD void idle_to_exact(void)
{
	int noted = 0;

	L.irq_known = 0;
	if (P->line < 240) {
		fill_to(P->dots - late_grey());
		if (P->dot > 1 && P->dot <= 256 + late_grey())
			P->waiting[0] = P->waiting[1] = (uint8_t)backdrop_raw();
		noted = L.fill_from - (P->dots - P->dot) - 1;	/* more, if v has just changed */
	}
	be_exact();
	if (drawn < noted && P->dot <= 256 + late_grey())
		drawn = noted < 256 ? noted : 256;
}

/* IDLE: so many dots until something happens by itself: line 240, the flag goes up, the flags go down, line 0 */
static int room(void)
{
	int here = P->line * UNIT + P->dot, up = flag_line() * UNIT + 1, down = last_line() * UNIT + 1;

	return (here < 240 * UNIT ? 240 * UNIT : here <= up ? up : here <= down ? down : down + 340) - here;
}
/* The next access has a short way if nothing happens by itself until all that it does is over */
static void window(void)
{
	L.end = -NEVER;
	L.oam_end = NEVER;
	L.filling = P->line < 240;
	if (L.phase != IDLE || (P->line == last_line() && P->dot > 1) || P->warm || (L.idle && P->address != (P->v & 0x3fff)))
		return;
	L.end = clock_at(P->dots + room() - 4);
	if (nes.region == PAL)
		L.oam_end = clock_at(P->dots + (265 - P->line) * UNIT - P->dot);
}

/* ---------------------------------------------------------------- IDLE */

static COLD void address_is(unsigned a, int32_t dot)		/* as idle_address() */
{
	if (a != P->address) {
		P->address = (uint16_t)a;
		cart_look((uint16_t)a, LOOK_IDLE, dot);
		L.irq_check = 1;
	}
}

static COLD void quiet_pal(int32_t n)				/* 23.3 */
{
	int32_t a = (P->line - 265) * UNIT + P->dot, b = a + n;

	for (a = a < 0 ? 0 : a; a < b && a < 46 * UNIT; a++)
		P->oam_at += a % UNIT && !(a % UNIT & 1);
}
static COLD void quiet_units(int32_t n)				/* the units of the sprites count, if they have something */
{
	int32_t b = P->line * UNIT + P->dot + n, pixels;
	int from = P->dot - 1, to = b % UNIT - 1;

	from = from < 0 ? 0 : from > 256 ? 256 : from;
	to = to < 0 ? 0 : to > 256 ? 256 : to;
	pixels = (b / UNIT - P->line) * 256 + to - from;
	if (!pixels)
		return;
	P->left_out = 0;
	for (unsigned s = 0; s < 8; s++) {
		if (P->begun >> s & 1)
			continue;
		if (P->sprite_x[s] < pixels) {
			P->begun |= (uint8_t)(1 << s);
			P->sprite_x[s] = 0;
		} else {
			P->sprite_x[s] = (uint8_t)(P->sprite_x[s] - pixels);
		}
	}
}
/* n dots in which nothing happens; the last one is in the same part of the picture: 240 ... , or 0 to 239 */
static void quiet(int32_t n)
{
	uint32_t at = (uint32_t)(P->dot + n);

	if (!n)
		return;
	idle_address(P, P->v & 0x3fff);
	L.irq_check |= L.idle;
	P->on = 0;
	if (SELDOM(nes.region == PAL) && P->line + at / UNIT >= 265)
		quiet_pal(n);
	if (P->line < 240 && (P->begun != 0xff || P->left_out))
		quiet_units(n);
	P->dots += n;
	P->line = (int16_t)(P->line + at / UNIT);
	P->dot = (int16_t)(at % UNIT);
}

static COLD void fade(void)					/* 4.2, as in picture_done() */
{
	for (unsigned bit = 0; bit < 8; bit++)
		if (++P->faded[bit] >= (nes.region == NTSC ? 36 : 30)) {
			P->faded[bit] = 0;
			P->bus &= (uint8_t)~(1 << bit);
		}
}
/* line 240 begins, and what is under way in a line is 0 already */
static inline void picture_over(void)
{
	word_t *f = (word_t *)P->faded;

	P->over = 1;
	if ((((f[0] | f[1]) + 0x03030303) | f[0] | f[1]) & 0xe0e0e0e0)		/* one of them may be 29 or more */
		fade();
	else
		f[0] += 0x01010101, f[1] += 0x01010101;
}

/* To dot n, or until the phase is another one.  L.end is -NEVER if something has happened */
static void idle_to(int32_t n)
{
	while (L.phase == IDLE && P->dots < n) {
		int32_t here = P->line * UNIT + P->dot, all = n - P->dots, rest = room();
		int32_t down = last_line() * UNIT + 1;
		bool flags = here >= 240 * UNIT && here <= down;	/* they change behind this dot */

		if (all < rest + flags) {
			quiet(all);
			return;
		}
		L.end = -NEVER;
		quiet(rest);
		if (here < 240 * UNIT) {
			fill_to(P->dots);
			picture_done(P);
			L.irq_known = 0;
			if (lines_n)
				draw();
		} else if (!flags) {
			P->line = 0;
			P->odd ^= 1;
			begin_fill();
		} else if (here + rest < down) {
			quiet(1);
			nmi_to(clock_at(P->dots - 1) - 1);		/* the clocks before the flag */
			if (!P->no_flag)
				P->flags |= 0x80;
			P->no_flag = 0;
		} else {
			nmi_to(clock_at(P->dots) - 1);
			P->flags = P->warm = 0;
			if (P->shown)
				begin_lines();
			else
				quiet(1);
		}
	}
}

/* ---------------------------------------------------------------- EXACT */

static bool found_is_regular(void);
static void resume_lines(void);

static COLD void note_drawn(int line, int from, int end)	/* pixels */
{
	run_t *r = lines_n ? &lines_runs[lines_n - 1] : NULL;

	if (nes_blind || from >= end)
		return;
	if (r && r->kind == RUN_DRAWN && r->end == line && !r->from && !r->to && !from && end == 256) {
		r->end++;
		return;
	}
	r = new_run(RUN_DRAWN, line, line + 1);
	r->from = (uint8_t)from;
	r->to = (uint8_t)(256 - end);
}

/* Dot 257 comes next, or one of the next 63.  Can the lines go on?  Without sprites from there on, too:
 * resume_lines() */
static COLD bool line_is_regular(void)
{
	if (!P->on || P->line == 239 || L.simple | L.slow | P->warm)
		return false;
	if (P->dot == 257)
		return found_is_regular();
	return P->dot > 256 + late_grey() && P->dot <= 320 && P->line < 239 && !(P->mask & SPRITES) &&
		!(L.a12 | L.mmc5 | L.latches);
}
static COLD void leave_exact(void)
{
	bool lines = P->line < 240 || P->line == last_line();

	if (P->v_in | P->shown_in | P->read_in | P->write_in | P->flags_in | cart.torn)
		return;
	if (!P->shown || !lines || (P->line == last_line() && !P->dot)) {
		if (P->on)
			return;					/* one dot more */
		if (P->line < 240 && P->dot > 1 && P->dot <= 256 + late_grey()) {
			if (late_grey() && (P->waiting[0] != backdrop_raw() || P->waiting[1] != backdrop_raw()))
				return;				/* or two, until other pixels have left */
			note_drawn(P->line, drawn, P->dot - 1 - late_grey());
		}
		L.phase = IDLE;
		if (P->line < 240)
			begin_fill();
		else if (P->line == last_line())
			L.dirty = 1;
	} else if (line_is_regular()) {
		resume_lines();
		if (L.phase == EXACT)
			return;
	} else {
		return;
	}
	drawn = 0;
	slots_known = 0;					/* found[] is another one */
	L.known = clock_of(P->dots - 1);
	L.irq_known &= L.phase == LINES;
	window();
}
static COLD void dot_done(int line, int dot)
{
	if (line < 240 && dot == 256 + late_grey()) {
		note_drawn(line, drawn, 256);
		drawn = 0;
	}
	if (line == 239 && dot == 340 && lines_n)
		draw();
	leave_exact();
}
/* The board counts by itself in the phase EXACT; if the interrupt has not come yet, the answer still holds.  Before the
 * dots: nobody has written to the board; and behind them */
static COLD void irq_is_same(void)
{
	if (L.irq_known && L.irq_left != cart_steps_left())
		L.irq_known = 0;
}
static COLD void irq_goes_on(void)
{
	if (L.irq_known && !(L.irq_left = cart_steps_left()))
		L.irq_known = 0;
}
static COLD void exact_to(int32_t n)
{
	irq_is_same();
	while (L.phase == EXACT && P->dots < n) {
		int line = P->line, dot = P->dot;

		if (!P->on && (P->shown | P->shown_in)) {	/* rendering begins: that may change sprites (14.9) */
			slots_known = 0;
			if (L.needs)
				draw();
		}
		next_dot();
		dot_done(line, dot);
	}
	irq_goes_on();
}

/* ---------------------------------------------------------------- the sprites of a line (section 10) */

/* What the search of a line that nobody disturbed leaves in found[], with the sprites as they are now and this bit 5
 * of 2000.  The answer is the dot in which it finds the ninth one (or takes something else for it: 10.10), 0: none */
static int search_all(int line, unsigned ctrl, uint8_t *found, uint8_t *zero)
{
	int tall = ctrl & 0x20 ? 16 : 8, n = 0, dot = 66;
	unsigned at;

	memset(found, 0xff, 32);
	*zero = (unsigned)(line - P->oam[0]) < (unsigned)tall;
	for (at = 0; at < 256; at += 4) {
		uint8_t y = P->oam[at];

		if ((unsigned)(line - y) < (unsigned)tall) {
			memcpy(found + n, P->oam + at, 4);
			dot += 8;
			if ((n += 4) == 32)
				break;
		} else {
			dot += 2;
		}
	}
	if (n < 32) {
		if ((unsigned)(line - P->oam[252]) >= (unsigned)tall)
			found[n] = P->oam[252];				/* each one that does not fit was there */
		return 0;
	}
	for (at += 4; at < 256; dot += 2) {
		if ((unsigned)(line - P->oam[at]) < (unsigned)tall)
			return dot;
		at = ((at + 4) & ~3u) | ((at + 1) & 3);
	}
	return 0;
}
static int found_on_line(int line, unsigned ctrl)		/* how many */
{
	int tall = ctrl & 0x20 ? 16 : 8, n = 0;

	for (unsigned at = 0; at < 256; at += 4)
		n += (unsigned)(line - P->oam[at]) < (unsigned)tall;
	return n > 8 ? 8 : n;
}

/* In the pre-render line found[] has what the search left there that came last, and the row of a sprite counts from that
 * line (11.5).  Line 0 is not shown, so that only sprite 0 counts there.  Is it not there?  begun: rendering is on already,
 * else found[] will change when it is: damage() */
static bool nothing_in_line_0(bool begun)
{
	int line = last_line() & 255, tall = P->ctrl & 0x20 ? 16 : 8;
	int y = P->found[begun || P->found_at || nes.region == PAL ? 0 : P->oam_at >> 3];

	return !P->found_zero || (unsigned)(line - y) >= (unsigned)tall;
}
/* Dot 257 comes next.  Did the search of this line leave what it leaves if nobody disturbs it? */
static COLD bool found_is_regular(void)
{
	uint8_t found[32], zero;

	if (P->found_at | P->found_full)
		return false;
	if (P->line == last_line())
		return nothing_in_line_0(true);
	search_all(P->line, P->ctrl, found, &zero);
	return zero == P->found_zero && !memcmp(found, P->found, 32);
}

/* ---------------------------------------------------------------- v, many lines and columns at once (section 8) */

static uint16_t rows_on(uint16_t v, int n)			/* n: 0 to 240 */
{
	int y = (v >> 2 & 0xf8) | v >> 12, from = y;

	y += n;
	if (y >= 240 && from < 240) {				/* rows 30 and 31 go on to 0 without the other table */
		y -= 240;
		v ^= 0x800;
	}
	return (uint16_t)((v & 0xc1f) | (y & 0xf8) << 2 | (y & 7) << 12);
}
static uint16_t columns_on(uint16_t v, int n)			/* n: -34 to 34 */
{
	int x = (v & 31) + n;

	return (uint16_t)((v & ~0x1f) ^ (x & 32) << 5) | (x & 31);
}
static inline uint16_t with_column(uint16_t v, uint16_t t) { return (uint16_t)((v & ~0x41f) | (t & 0x41f)); }

/* ---------------------------------------------------------------- what boards see: A12 (7.9) */

/* A12 goes up when a pattern in the upper half is read, and down when the next byte of a map is.  Between two
 * patterns in a row it is 0 for 4 dots, which no board counts; so the rises that count are few.  A walk goes through
 * the units and finds them */
typedef struct {
	int u, o;				/* the accesses before this place are done */
	int32_t fell;				/* as nes.board.when[0] */
	unsigned most, n;			/* it stops behind this step (0: nowhere); steps that were done */
	int32_t last;				/* the dot of the last one */
} walk_t;

static COLD void find_slots(void)
{
	static uint8_t used[241];

	slots_known |= 1;
	slots_all = 1;
	slots[0] = 0;
	for (unsigned i = 0; i < 8; i++)
		slots[0] |= (uint8_t)((P->found[4 * i + 1] & 1) << i);
	for (unsigned i = 0; i < 256; i += 4)
		if (P->oam[i] < 240 && !(P->oam[i + 1] & 1))
			slots_all = 0;
	if (slots_all)
		return;
	memset(slots + 1, 0xff, sizeof(slots) - 1);
	memset(used, 0, sizeof(used));
	for (unsigned i = 0; i < 256; i += 4)
		for (int u = P->oam[i] + 1; u <= P->oam[i] + 16 && u <= 240; u++)
			if (used[u] < 8)
				slots[u] &= (uint8_t)~((~P->oam[i + 1] & 1) << used[u]++);
}
static inline unsigned slots_of(int u)
{
	if (!(P->ctrl & 0x20))
		return P->ctrl & 8 ? 0xff : 0;
	return slots_all && u ? 0xff : slots[u];
}

static COLD int32_t clock_there(int unit, int offset) { return clock_of(dot_at(unit, offset)); }
/* the line is at this level from this place on.  True: that was the last step that is wanted */
static COLD bool level(walk_t *w, unsigned high, int u, int o)
{
	int32_t dot, clock;

	if ((w->fell == NEVER) == high)
		return false;
	dot = dot_at(u, o);
	clock = clock_of(dot);
	if (!high) {
		w->fell = clock;
		return false;
	}
	if (clock - w->fell < 3) {
		w->fell = NEVER;
		return false;
	}
	w->fell = NEVER;
	w->last = dot;
	return ++w->n == w->most;
}

static COLD void level_now(int u, int o, bool high)		/* out of turn */
{
	walk_t w = { u, o, nes.board.when[0], 1, 0, 0 };

	level(&w, high, u, o);
	if (w.n)
		cart_steps(1, w.last);
	nes.board.when[0] = w.fell;
	L.irq_known = 0;
}

/* A part of a unit: what comes before end.  Accesses come each 4 dots, number 0 in dot 257: those with an even number
 * read a map, 1, 3 ... 15 the patterns of a sprite, the other ones those of the background.  21 is dot 0, where the
 * address of number 23 stands already */
static COLD bool walk_part(walk_t *w, int end)
{
	unsigned m = slots_of(w->u), b = P->ctrl >> 4 & 1;
	int last = (end + (end > O_ZERO ? 6 : 3)) >> 2, left_out = !w->u && L.skip ? 21 : -99;

#define UP(i) ((unsigned)(i) < 16 ? m >> ((i) >> 1) & 1 : b)
	for (int i = (w->o + (w->o > O_ZERO ? 6 : 3)) >> 2; i < last; i++) {
		unsigned high = i & 1 ? UP(i) : 0;
		int o = 4 * i - (i > 21 ? 3 : 0);

		if (i == left_out)
			continue;
		if (level(w, high, w->u, o)) {
			w->o = o + 1;
			return true;
		}
		if (high)
			while (i + 2 < last && i + 2 != left_out && UP(i + 2))	/* up again after 4 dots */
				i += 2;
		else if (!b && i > 15)
			break;
	}
#undef UP
	w->o = end;
	return false;
}

/* So many whole units, in which bit s of m says what place s of found[] asks for.  None begins with A12 = 0 since
 * less than 3 clocks before its first rise, except for the 4 dots of two patterns in a row */
static bool walk_units(walk_t *w, int units, unsigned m)
{
	unsigned b = P->ctrl >> 4 & 1, groups = m & ~(m << 1), each, left;

	if (b)
		groups &= ~1u;				/* only 4 dots behind the last tile */
	each = b && !(m & 0x80);
	for (unsigned g = groups; g; g &= g - 1)
		each++;
	if (each) {
		left = w->most ? w->most - w->n : ~0u;
		if (left <= each * (unsigned)units) {	/* it is one of these */
			w->u += (int)((left - 1) / each);
			w->n = w->most;
			left = (left - 1) % each;
			while (left-- && groups)
				groups &= groups - 1;
			w->o = groups ? O_SPRITE + 8 * __builtin_ctz(groups) : 68;
			w->last = dot_at(w->u, w->o++);
			w->fell = NEVER;
			return true;
		}
		w->n += each * (unsigned)units;
		w->last = dot_at(w->u + units - 1, b && !(m & 0x80) ? 68 : O_SPRITE + 8 * (31 - __builtin_clz(groups)));
	}
	w->u += units;
	if (b)
		w->fell = NEVER;
	else if (m)
		w->fell = clock_there(w->u - 1, 8 + 8 * (31 - __builtin_clz(m)));
	return false;
}

/* All accesses before offset o of unit u.  False: it has stopped */
static bool walk(walk_t *w, int u, int o)
{
	unsigned b = P->ctrl >> 4 & 1;

	while (w->u < u) {
		int units = u - w->u;

		/* the first rise of a whole unit comes 4 to 64 dots behind its beginning */
		if (w->o || (!w->u && L.skip) || (w->fell != NEVER && clock_there(w->u, O_SPRITE) - w->fell < 3) ||
				(w->fell == NEVER) != b) {
			if (walk_part(w, UNIT))
				return false;
			w->u++;
			w->o = 0;
			continue;
		}
		if (P->ctrl & 0x20 && (!slots_all || !w->u))	/* unit 0 has what was found before */
			units = 1;
		if (walk_units(w, units, slots_of(w->u)))
			return false;
	}
	return o <= w->o || !walk_part(w, o);
}

static void steps_to(int u, int o)
{
	walk_t w = { L.step_u, L.step_o, nes.board.when[0], 0, 0, 0 };
	bool on;

	if (!(slots_known & 1) && P->ctrl & 0x20)
		find_slots();
	do {
		w.most = cart_steps_left();
		w.n = 0;
		on = !walk(&w, u, o);
		if (w.n) {
			cart_steps(w.n, w.last);
			if (L.irq_left && !(L.irq_left -= w.n))
				L.irq_known = 0;		/* it has come */
		}
	} while (on);
	L.step_u = (int16_t)w.u;
	L.step_o = (int16_t)w.o;
	nes.board.when[0] = w.fell;
}

/* ---------------------------------------------------------------- what boards see: lines (MMC5) */

static COLD void count_lines(int u, int o)
{
	int to = 2 * u + (o > 0) + (o > 87);			/* dots 257 and 3 */

	cart_lines(L.lines_seen, to, dot_at(0, 87));
	L.lines_seen = (int16_t)to;
	L.irq_known = 0;
	nes.board.when[0] = clock_of(dot_at(u, o));		/* it has just read something */
}
static void board_to(int u, int o)
{
	if (L.a12)
		steps_to(u, o);
	else if (L.mmc5)
		count_lines(u, o);
}

/* ---------------------------------------------------------------- what boards see: tiles FD, FE (MMC2, MMC4) */

/* M9.2 */
static inline unsigned latch_by(unsigned l, unsigned half, unsigned tile, unsigned row)
{
	if ((tile != 0xfd && tile != 0xfe) || (!half && cart.mapper == 9 && row & 7))
		return l;
	return (l & ~(1u << half)) | (tile & 2) >> 1 << half;
}
/* The eight sprites that are fetched in unit u.  sets[s]: the latches before number s */
static COLD unsigned latch_sprites(int u, unsigned l, uint8_t *sets)
{
	unsigned ctrl = u == L.first && L.sprites_read ? L.sprite_ctrl : P->ctrl;
	uint8_t other[32], zero, *found = P->found;
	int line = last_line() & 255;

	if (u) {
		line = u - 1;
		search_all(line, ctrl, found = other, &zero);
	}
	for (unsigned s = 0; s < 8; s++, found += 4) {
		unsigned row = (unsigned)(line - found[0]) ^ (found[2] & 0x80 ? ~0u : 0), tile = found[1], half = ctrl >> 3 & 1;

		if (ctrl & 0x20) {
			half = tile & 1;
			tile = (tile & 0xfe) | (row >> 3 & 1);
		}
		sets[s] = (uint8_t)l;
		l = latch_by(l, half, tile, row);
	}
	return l;
}
/* Can one of them change a latch?  8 x 16: also places where no sprite was found */
static uint8_t latching[256 + 8];
static COLD void find_latching(void)
{
	slots_known |= 2;
	memset(latching, 0, sizeof(latching));
	for (unsigned i = 0; i < 256; i += 4)
		if (P->oam[i + 1] == 0xfd || P->oam[i + 1] == 0xfe)
			memset(latching + P->oam[i] + 1, 1, 8);
}
static inline __attribute__((always_inline)) bool sprites_latch(int u)
{
	if (SELDOM(!(slots_known & 2)))
		find_latching();
	return !u || latching[u] || P->ctrl & 0x20 || (u == L.first && L.sprites_read);
}
/* The tiles 0 .. to - 1 of a line; v is the address of tile 0.  *hit: one of them is FD or FE, and counts */
static COLD unsigned latch_tiles(uint16_t v, int to, unsigned l, bool *hit)
{
	unsigned half = P->ctrl >> 4 & 1;
	const banks_t *b = &lines_banks[L.group];

	*hit = false;
	if (half || cart.mapper != 9 || !(v >> 12))
		while (to--) {
			uint16_t a = columns_on(v, to);
			unsigned tile = b->map[a >> 10 & 3][a & 0x3ff];

			if (tile == 0xfd || tile == 0xfe) {
				*hit = true;
				return latch_by(l, half, tile, 0);
			}
		}
	return l;
}
/* The latches before tile k of unit u (-1: before the sprites), which is not noted yet.  find_hit() asks for one line
 * behind the other */
static struct { int u; unsigned l; } latches_were;
static COLD unsigned latches_at(int u, int k)
{
	uint16_t v = L.tiles[0].v, w = 0xffff;
	unsigned l = L.latch;
	uint8_t sets[8];
	bool hit;
	int i = L.first;

	if (!L.column)
		v = with_column(v, P->t);
	if (!L.row)
		v = (v & 0x41f) | (P->t & ~0x41f);
	if (latches_were.u > i && latches_were.u <= u) {
		v = with_column(rows_on(v, latches_were.u - i), P->t);
		i = latches_were.u;
		l = latches_were.l;
	}
	for (; i < u; i++, v = with_column(rows_on(v, 1), P->t)) {
		unsigned was = l;

		if (sprites_latch(i))
			l = latch_sprites(i, l, sets);
		if (was != l || (v & 0xfff) != w || v >> 12 < 2)	/* else nothing changes in this line of the tiles */
			l = latch_tiles(v, 34, l, &hit);
		w = v & 0xfff;
	}
	latches_were.u = u;
	latches_were.l = l;
	if (k >= 0) {
		if (sprites_latch(u))
			l = latch_sprites(u, l, sets);
		l = latch_tiles(v, k, l, &hit);
	}
	return l;
}

/* ---------------------------------------------------------------- LINES: the flags of sprites */

static inline const uint8_t *pattern_of(const banks_t *b, unsigned a) { return b->chr[a >> 10] + (a & 0x3ff); }
static inline unsigned tile_of(const banks_t *b, uint16_t v) { return b->map[v >> 10 & 3][v & 0x3ff]; }
/* Does the background have a dot that is not clear in this tile?  Bit 7 is the left one */
static inline unsigned solid(uint16_t v, const banks_t *b, unsigned table)
{
	const uint8_t *p = pattern_of(b, table << 8 | tile_of(b, v) << 4 | v >> 12);

	return p[0] | p[8];
}
static COLD bool solid_dot(int x)				/* in line L.first, which has parts; also: are both shown there? */
{
	const dots_t *d = L.dots + L.nd - 1;
	const tiles_t *t = L.tiles + L.nt - 1;
	int k, bit;

	while (d->x > x)
		d--;
	if ((d->mask & RENDERING) != RENDERING || (x < 8 && (d->mask & 6) != 6))
		return false;
	k = (x + d->fine) >> 3;
	bit = 7 - ((x + d->fine) & 7);
	while (t->k > k)
		t--;
	for (unsigned i = 0; i < L.odds; i++)
		if (L.odd[i].k == k)
			return (L.odd[i].low | L.odd[i].high) >> bit & 1;
	return solid(columns_on(t->v, k), &lines_banks[L.latches ? L.group + latches_at(L.first, k) : t->banks],
		t->table) >> bit & 1;
}

/* find_hit() where line L.first is one of the lines, which may have parts, and for boards with latches.  next: v of
 * line, or of the one behind L.first */
static COLD int32_t find_hit_slow(int line, int end, uint16_t next)
{
	int y = P->oam[0], x = P->oam[3];

	for (; line <= end; line++) {
		bool first = line == L.first;
		bool cut = first && L.cut;
		const banks_t *b = &lines_banks[L.latches ? L.group + latches_at(line, -1) : cut ? L.low_from[0] :
			first && L.sprites_read ? L.sprite_banks : L.sbank];
		unsigned ctrl = first && L.sprites_read ? L.sprite_ctrl : P->ctrl, tall = ctrl & 0x20 ? 16 : 8;
		unsigned table = ctrl >> 3 & 1, tile = P->oam[1], row = (unsigned)(line - 1 - y);
		unsigned attr = P->oam[2], bits;
		const uint8_t *p;

		bits = row < tall ? 0xff : 0;
		if (attr & 0x80)
			row = ~row;
		if (tall == 16) {
			table = tile & 1;
			tile = (tile & 0xfe) | (row >> 3 & 1);
		}
		p = b->chr[table << 2 | tile >> 6] + (tile & 63) * 16 + (row & 7);
		bits &= p[0] | (cut ? lines_banks[L.high_from[0]].chr[table << 2 | tile >> 6] + (tile & 63) * 16 + (row & 7) : p)[8];
		if (attr & 0x40) {
			bits = (bits << 4 | bits >> 4) & 0xff;
			bits = (bits & 0x33) << 2 | (bits >> 2 & 0x33);
			bits = (bits & 0x55) << 1 | (bits >> 1 & 0x55);
		}
		if (x > 247)
			bits &= 0xff << (x - 247);		/* 255 gives none, and what is behind it does not exist */
		if (first && (L.nt > 1 || L.nd > 1 || L.odds)) {
			for (int i = 0; i < 8; i++)
				if (!(bits & 0x80 >> i) || !solid_dot(x + i))
					bits &= ~(0x80u >> i);
		} else if (bits) {
			uint16_t v = first ? L.tiles[0].v : next;
			unsigned fine = first ? L.dots[0].fine : P->fine, mask = first ? L.dots[0].mask : P->mask;
			unsigned at = (unsigned)x + fine, both;

			if (!first || !L.column)
				v = with_column(v, P->t);
			if (first && !L.row)
				v = (v & 0x41f) | (P->t & ~0x41f);
			b = &lines_banks[L.tiles[0].banks];
			if (!first)
				b = &lines_banks[L.tiles[L.nt - 1].banks];
			table = first ? L.tiles[0].table : P->ctrl & 0x10;
			v = columns_on(v, (int)(at >> 3));
			if (L.latches)
				b = &lines_banks[L.group + latches_at(line, (int)(at >> 3))];
			both = solid(v, b, table) << 8;
			if (L.latches)
				b = &lines_banks[L.group + latches_at(line, (int)(at >> 3) + 1)];
			if (at & 7)
				both |= solid(columns_on(v, 1), b, table);
			bits &= both >> (8 - (at & 7));
			if ((mask & 6) != 6 && x < 8)
				bits &= (1u << x) - 1;
			if ((mask & RENDERING) != RENDERING)
				bits = 0;
		}
		if (bits)
			return dot_at(line, O_PIXEL + x + __builtin_clz(bits) - 24 + 1);
		if (!first)
			next = rows_on(next, 1);
	}
	return NEVER;
}
/* 13: the dot before which bit 6 goes up, or NEVER.  Lines before hit_from have been looked at */
static COLD int32_t find_hit(void)
{
	int y = P->oam[0], x = P->oam[3], line = y + 1, tall = P->ctrl & 0x20 ? 16 : 8, end = y + tall;
	unsigned tile = P->oam[1], attr = P->oam[2], sides = P->shown != RENDERING ? 0 : 0xff, at;
	const banks_t *b = &lines_banks[L.sbank];
	const uint8_t *pattern;
	uint16_t v;

	if (L.sprites_read && L.sprite_ctrl & 0x20)
		end = y + 16;
	if (line < L.hit_from)
		line = L.hit_from;
	if (line < 1)
		line = 1;
	if (end > 239)
		end = 239;
	if (line > end)
		return NEVER;
	v = L.tiles[L.nt - 1].v;
	if (!L.row)
		v = (v & 0x41f) | (P->t & ~0x41f);
	v = rows_on(v, line > L.first ? line - L.first : 1);
	if (L.first >= line || L.latches)
		return !sides && (L.first > end || L.nd == 1) ? NEVER : find_hit_slow(line, end, v);

	if (x > 247)
		sides &= 0xff << (x - 247);			/* 255 gives none, and what is behind it does not exist */
	if (x < 8 && (P->mask & 6) != 6)
		sides &= (1u << x) - 1;
	if (!sides)
		return NEVER;
	if (tall == 16)
		pattern = b->chr[(tile & 1) << 2 | tile >> 6] + (tile & 62) * 16;
	else
		pattern = b->chr[(P->ctrl >> 1 & 4) | tile >> 6] + (tile & 63) * 16;
	if (end > y + tall)					/* line L.first was another one */
		end = y + tall;
	at = (unsigned)x + P->fine;
	v = columns_on(with_column(v, P->t), (int)(at >> 3));
	b = &lines_banks[L.tiles[L.nt - 1].banks];
	for (; line <= end; line++, v = rows_on(v, 1)) {
		int row = attr & 0x80 ? y + tall - line : line - 1 - y;
		const uint8_t *p = pattern + row + (row & 8);
		unsigned bits = p[0] | p[8];

		if (!bits)
			continue;
		if (attr & 0x40) {
			bits = (bits << 4 | bits >> 4) & 0xff;
			bits = (bits & 0x33) << 2 | (bits >> 2 & 0x33);
			bits = (bits & 0x55) << 1 | (bits >> 1 & 0x55);
		}
		bits &= sides & (solid(v, b, P->ctrl & 0x10) << 8 | solid(columns_on(v, 1), b, P->ctrl & 0x10)) >> (8 - (at & 7));
		if (bits)
			return dot_at(line, O_PIXEL + x + __builtin_clz(bits) - 24 + 1);
	}
	return NEVER;
}
static inline int32_t hit_at(void)
{
	if (!L.hit_known) {
		L.hit_known = 1;
		latches_were.u = 0;
		L.hit = P->flags & 0x40 ? NEVER : find_hit();
	}
	return L.hit;
}

/* 10.9, 10.10: the dot before which bit 5 goes up */
static COLD int32_t find_ninth(void)
{
	static int8_t more[256 + 16] __attribute__((aligned(4)));	/* so many sprites more than the line before it has */
	int tall = P->ctrl & 0x20 ? 16 : 8, sum = 0, dot;
	uint8_t found[32], zero;

	memset(more, 0, sizeof(more));
	for (unsigned i = 0; i < 256; i += 4) {
		int8_t *m = more + P->oam[i];

		m[0]++;
		m[tall]--;
	}
	for (int line = 0; line < 240; line++) {
		if (!(line & 3) && sum < 8 && !*(const word_t *)(more + line)) {
			line += 3;
			continue;
		}
		sum += more[line];
		if (sum >= 8 && line >= L.ninth_from && (dot = search_all(line, P->ctrl, found, &zero)))
			return dot_at(line, O_ZERO + dot + 1);
	}
	L.none_239 = sum ? 0 : (uint8_t)tall;
	return NEVER;
}
static inline int32_t ninth_at(void)
{
	if (!L.ninth_known) {
		L.ninth_known = 1;
		L.ninth = P->flags & 0x20 ? NEVER : find_ninth();
	}
	return L.ninth;
}

/* Something changes in dot n, which is in unit u.  What was foreseen until then has come */
static void flags_to(int32_t n, int u)
{
	if (!L.hit_known && !(P->flags & 0x40) && u > P->oam[0] + 1)
		hit_at();
	if (L.hit_known && L.hit <= n)
		P->flags |= 0x40;
	L.hit_known = 0;
	if (L.hit_from < u)
		L.hit_from = (int16_t)u;
}

/* ---------------------------------------------------------------- LINES: runs */

static inline bool sprites_as_now(void)
{
	return !L.sprites_read || (L.sprite_ctrl == (P->ctrl & 0x28) && L.sprite_banks == L.sbank);
}
/* A line that no run can say, drawn here.  low[], high[]: the sets with the patterns of its eight sprites */
static COLD void draw_line(int line, const odd_t *tiles, const uint8_t *low, const uint8_t *high)
{
	static uint8_t sprite[256 + 8];
	uint8_t found[32], zero;
	unsigned ctrl = line == L.first && L.sprites_read ? L.sprite_ctrl : P->ctrl, tall = ctrl & 0x20 ? 16 : 8;
	const dots_t *d = L.dots;
	uint16_t *to = nes_picture[line];

	memset(sprite, 0, sizeof(sprite));
	if (line)
		search_all(line - 1, ctrl, found, &zero);
	for (int s = line ? 28 : -4; s >= 0; s -= 4) {			/* the first one comes last, over the others */
		unsigned row = (unsigned)(line - 1 - found[s]), tile = found[s + 1], attr = found[s + 2], table = ctrl >> 3 & 1;
		const uint8_t *p, *q;

		if (row >= tall)
			continue;
		if (attr & 0x80)
			row = ~row;
		if (tall == 16) {
			table = tile & 1;
			tile = (tile & 0xfe) | (row >> 3 & 1);
		}
		p = pattern_of(&lines_banks[low[s / 4]], table << 12 | tile << 4 | (row & 7));
		q = pattern_of(&lines_banks[high[s / 4]], table << 12 | tile << 4 | (row & 7)) + 8;
		for (unsigned i = 0; i < 8; i++) {
			unsigned bit = attr & 0x40 ? i : 7 - i, c = (p[0] >> bit & 1) | (q[0] >> bit & 1) << 1;

			if (c)
				sprite[found[s + 3] + i] = (uint8_t)(16 | (attr & 0x23) << 2 | c);
		}
	}
	for (unsigned x = 0; x < 256; x++) {
		const odd_t *t;
		unsigned at, bit, c = 0, over = sprite[x];

		if (d + 1 < L.dots + L.nd && d[1].x == x)
			d++;
		at = x + d->fine;
		t = &tiles[at >> 3];
		bit = 7 - (at & 7);
		if (d->mask & BACKGROUND && (x > 7 || d->mask & 2))
			c = (t->low >> bit & 1) | (t->high >> bit & 1) << 1;
		if (c)
			c |= t->colours << 2;
		if (over && d->mask & SPRITES && (x > 7 || d->mask & 4) && !(c && over & 0x80))
			c = over & 0x1f;
		to[x] = nes_rgb[(P->pal[c] & (d->mask & 1 ? 0x30 : 0x3f)) | (d->mask & 0xe0) << 1];
	}
	note_drawn(line, 0, 256);
}
static void read_tile(odd_t *t, uint16_t v, const banks_t *b, unsigned table)
{
	const uint8_t *p = pattern_of(b, table << 8 | tile_of(b, v) << 4 | v >> 12);

	t->low = p[0];
	t->high = p[8];
	t->colours = b->map[v >> 10 & 3][0x3c0 | (v >> 4 & 0x38) | (v >> 2 & 7)] >> ((v >> 4 & 4) | (v & 2)) & 3;
}
/* One of the tiles of line first came half from before a change, or the sprites came from several banks, and it can
 * be seen */
static COLD bool draw_odd(int line)
{
	bool seen = L.cut && (L.nd > 1 || L.dots[0].mask & SPRITES);
	static odd_t tiles[34];
	uint8_t sets[8];

	for (unsigned i = 0; i < L.odds; i++) {
		int x = 8 * L.odd[i].k - L.dots[0].fine;

		if (L.nd > 1 || (x < 256 && (x > 0 || (x > -8 && L.dots[0].mask & 2))))
			seen = true;
	}
	if (!seen)
		return false;
	WAY(13, "line by hand");
	for (unsigned k = 0, t = 0; k < 34; k++) {
		while (t + 1 < L.nt && L.tiles[t + 1].k <= k)
			t++;
		read_tile(&tiles[k], columns_on(L.tiles[t].v, (int)k), &lines_banks[L.tiles[t].banks], L.tiles[t].table);
	}
	for (unsigned i = 0; i < L.odds; i++)
		tiles[L.odd[i].k] = L.odd[i];
	memset(sets, L.sprites_read ? L.sprite_banks : L.sbank, sizeof(sets));
	draw_line(line, tiles, L.cut ? L.low_from : sets, L.cut ? L.high_from : sets);
	return true;
}

/* Lines of boards with latches.  A row of tiles in which FD or FE comes is a run of cells, or two, if the latch is
 * another one at its first line.  Other lines are usual ones, from the set that the latches have chosen */
static COLD void note_latched(int first, int n)
{
	enum { CELLS = 64 };
	static cell_t cells[CELLS][34];
	static uint8_t used;
	const cell_t *made[2] = { NULL, NULL };
	uint16_t v = L.tiles[0].v;
	unsigned table = L.tiles[0].table, half = table >> 4, colours = 0;
	int row = -1;
	run_t *r = NULL;
	bool any = false;
	unsigned began = 0, last = 0;				/* any: FD or FE is in this row of tiles, and the last one of them leaves this */

	for (int line = first; line < first + n; line++, v = v < 0x7000 ? v + 0x1000 : rows_on(v, 1)) {
		unsigned l = L.latch, set = l, after;
		uint8_t sets[8];
		bool mixed = line == L.first && L.nd > 1, hit;	/* other dots in the middle of the line */
		bool other = sprites_latch(line);

		L.last_latch = (uint8_t)l;
		if (other) {
			int n_found = line ? found_on_line(line - 1, line == L.first && L.sprites_read ? L.sprite_ctrl : P->ctrl) : 0;

			l = latch_sprites(line, l, sets);
			for (int s = 0; s < n_found; s++) {
				mixed |= sets[s] != sets[0];
				set = sets[0];
			}
			for (unsigned s = 0; s < 8; s++)
				sets[s] = (uint8_t)(sets[s] + L.group);
		} else if (r && (v & 0xfff) == row && l == began && v >> 12 > 1) {	/* all as in the line before */
			r->end++;
			continue;
		} else {
			memset(sets, (int)(L.group + l), sizeof(sets));
		}
		began = other ? ~0u : l;
		if ((v & 0xfff) != row) {
			row = v & 0xfff;
			last = latch_tiles(v & 0xfff, 34, 0, &any);
			made[0] = made[1] = NULL;
		}
		hit = any && (half || cart.mapper != 9 || !(v >> 12));
		after = hit ? (l & ~(1u << half)) | last : l;
		L.latch = (uint8_t)after;
		if (nes_blind || line < SHOWN_FIRST || line >= SHOWN_END) {
			r = NULL;
			continue;
		}
		if (hit && !made[l >> half & 1]) {
			cell_t *c = cells[used++ % CELLS], *end = c + 34;
			const banks_t *b = &lines_banks[L.group];
			const uint8_t *const *chr = b[l].chr + (table >> 2);
			const uint8_t *const *by_fd = b[l & ~(1u << half)].chr + (table >> 2);
			const uint8_t *const *by_fe = b[l | 1u << half].chr + (table >> 2);

			if (++L.cells_used > CELLS - 2) {
				draw();
				r = NULL;
			}
			made[l >> half & 1] = c;
			for (unsigned a = v & 0xfff; c < end; a = a & 31 ? a : (a - 32) ^ 0x400) {
				const uint8_t *map = b->map[a >> 10 & 3];
				unsigned colours = map[0x3c0 | (a >> 4 & 0x38) | (a >> 2 & 7)] >> ((a >> 4 & 4) | (a & 2)) & 3;

				do {					/* two tiles have the same colours */
					unsigned tile = map[a & 0x3ff];

					c->pattern = chr[tile >> 6] + ((tile & 63) << 4);
					c->colours = (uint8_t)colours;
					if (tile - 0xfd < 2)
						chr = tile == 0xfd ? by_fd : by_fe;
				} while (++c < end && ++a & 1);
			}
		}
		if (mixed) {
			static odd_t tiles[34];

			WAY(14, "latches, line by hand");
			for (unsigned k = 0; k < 34; k++) {
				if (!hit) {
					read_tile(&tiles[k], columns_on(v, (int)k), &lines_banks[L.group + l], table);
				} else {
					const cell_t *c = &made[l >> half & 1][k];

					tiles[k] = (odd_t){ c->pattern[v >> 12], c->pattern[v >> 12 | 8], c->colours, 0 };
				}
			}
			draw_line(line, tiles, sets, sets);
			r = NULL;
			continue;
		}
		if (r && r->sprite_banks == L.group + set && r->kind == (hit ? RUN_CELLS : RUN_TILES) &&
				(hit ? r->cells == made[l >> half & 1] : r->banks == L.group + l)) {
			r->end++;
			continue;
		}
		colours = colours_now();
		r = new_run(hit ? RUN_CELLS : RUN_TILES, line, line + 1);
		L.needs = 1;
		r->v = v;
		r->ctrl = (uint8_t)table;
		r->banks = (uint8_t)(L.group + l);
		r->fine = L.dots[0].fine;
		r->mask = L.dots[0].mask;
		r->colours = (uint8_t)colours;
		r->sprite_ctrl = (line == L.first && L.sprites_read ? L.sprite_ctrl : P->ctrl) & 0x28;
		r->sprite_banks = (uint8_t)(L.group + set);
		r->sprites = 1;
		r->cells = hit ? made[l >> half & 1] : NULL;
	}
}

static run_t *note_run(int first, int n, const tiles_t *tile, const dots_t *dot, unsigned colours)
{
	run_t *r = new_run(RUN_TILES, first, first + n);

	L.needs = 1;
	r->v = tile->v;
	r->ctrl = tile->table;
	r->banks = tile->banks;
	r->fine = dot->fine;
	r->mask = dot->mask;
	r->colours = (uint8_t)colours;
	r->sprite_ctrl = L.sprites_read ? L.sprite_ctrl : P->ctrl & 0x28;
	r->sprite_banks = L.sprites_read ? L.sprite_banks : L.sbank;
	r->sprites = 1;
	return r;
}
static COLD void note_parts(int line)			/* line L.first, which has parts */
{
	unsigned colours, t = 0, d = 0;
	int x = 0;

	if ((L.odds | L.cut) && draw_odd(line))
		return;
	colours = colours_now();
	if (lines_n + PIECES * 2 > RUNS)
		draw();
	do {
		const tiles_t *tile = L.tiles + t;
		const dots_t *dot = L.dots + d;
		int end_d = d + 1u < L.nd ? dot[1].x : 256, end = t + 1u < L.nt ? 8 * tile[1].k - dot->fine : 256;
		run_t *r;

		if (end <= x) {
			t++;
			continue;
		}
		if (end_d <= x) {
			d++;
			t = 0;					/* fine may take it back to the tile before */
			continue;
		}
		if (end > end_d)
			end = end_d;
		r = note_run(line, 1, tile, dot, colours);
		r->from = (uint8_t)x;
		r->to = (uint8_t)(256 - end);
		x = end;
	} while (x < 256);
}

/* Lines before line u are over */
static void close_lines(int u)
{
	while (L.first < u) {
		tiles_t *t = L.tiles;
		int first = L.first, n = u - first;
		bool parts = L.nt + L.nd > 2 || L.odds | L.cut;

		if (!L.column)
			t->v = with_column(t->v, P->t);
		if (!L.row)
			t->v = (t->v & 0x41f) | (P->t & ~0x41f);
		if (parts || ((t->v ^ P->t) & 0x41f) || (L.dots[0].mask ^ P->mask) & RENDERING || !sprites_as_now())
			n = 1;					/* the next ones are others */
		if (L.latches) {
			note_latched(first, n);
		} else if (!nes_blind && first < SHOWN_END && first + n > SHOWN_FIRST) {
			if (parts) {
				note_parts(first);
			} else {
				unsigned colours = colours_now();

				note_run(first, n, t, L.dots, colours);
			}
		}
		t += L.nt - 1;
		L.back_v = rows_on(t->v, n - 1);
		L.tiles[0] = (tiles_t){ rows_on(L.back_v, 1), 0, P->ctrl & 0x10, t->banks };
		L.dots[0] = (dots_t){ 0, P->fine, P->mask };
		L.nt = L.nd = L.row = 1;
		L.column = L.sprites_read = L.odds = L.cut = 0;
		L.first = (int16_t)(first + n);
	}
	L.unit = (int16_t)u;
}

/* Something changes before dot n: offset o of unit u.  What comes before it in this unit takes what it takes */
static void open_unit(int32_t n, int u, int o)
{
	flags_to(n, u);
	if (u != L.first)
		close_lines(u);
	L.unit = (int16_t)u;
	if (!L.column && o > 0) {
		L.tiles[0].v = with_column(L.tiles[0].v, P->t);
		L.column = 1;
	}
	if (!L.row && o > 47) {
		L.tiles[0].v = (L.tiles[0].v & 0x41f) | (P->t & ~0x41f);
		L.row = 1;
	}
	if (!L.sprites_read && o > O_SPRITE) {
		L.sprites_read = 1;
		L.sprite_ctrl = P->ctrl & 0x28;
		L.sprite_banks = L.sbank;
	}
}

/* ---------------------------------------------------------------- LINES: where a change cuts a line */

enum { CUT_V, CUT_TABLE, CUT_BANKS };

/* Tile k is read while something changes before its dot in (1 to 7): n instead of the last piece of L.tiles.  In the
 * first dot of an access the address goes out; in the second the chip has only its upper half (address_out(),
 * byte_in()) */
static COLD bool odd_tile(int k, int in, tiles_t n, unsigned what)
{
	const tiles_t *last = L.tiles + L.nt - 1;
	const banks_t *a = &lines_banks[last->banks], *b = &lines_banks[n.banks];
	uint16_t v = columns_on(last->v, k), w = what == CUT_V ? n.v : v, x;
	unsigned tile;
	odd_t *t = &L.odd[L.odds];

	if (L.latches || L.odds == ODDS || k < last->k || (L.odds && t[-1].k >= k))
		return false;
	L.odds++;
	t->k = (uint8_t)k;
	tile = tile_of(a, what == CUT_V && in == 1 ? (uint16_t)((w & 0xf00) | (v & 0xff)) : v);
	x = colours_at(v);
	if (what == CUT_V && in < 4)
		x = in == 3 ? (colours_at(w) & 0xf00) | (x & 0xff) : colours_at(w);
	t->colours = (what == CUT_BANKS && in < 3 ? b : a)->map[x >> 10 & 3][x & 0x3ff] >> (what == CUT_V && in < 4 ?
		(w >> 4 & 4) | (w & 2) : (v >> 4 & 4) | (v & 2)) & 3;
	t->low = pattern_of(what == CUT_BANKS && in < 5 ? b : a, last->table << 8 | tile << 4 | (in < 5 ? w : v) >> 12)[0];
	t->high = pattern_of(what == CUT_BANKS ? b : a,
		(what == CUT_TABLE ? n.table : last->table) << 8 | tile << 4 | w >> 12)[8];
	return true;
}

/* From offset o of unit L.first on tiles are read with n.  False: a tile is half old and half new, and can be seen */
static bool cut_tiles(int o, tiles_t n, unsigned what)
{
	const tiles_t *last = L.tiles + L.nt - 1;
	int k = o <= 64 ? 0 : o <= 72 ? 1 : o <= 85 ? 2 : 2 + (o - 85 + 7) / 8, in;

	in = k ? o - TILE(k - 1) : 8;			/* 1 to 7: tile k - 1 is being read */
	if (L.latches && k)
		return false;
	if (in < 8) {
		const banks_t *a = &lines_banks[last->banks], *b = &lines_banks[n.banks];
		int clean;

		if (what == CUT_V) {
			clean = in >= 4 && ((last->v ^ n.v) & 0x7000) == 0;
		} else if (what == CUT_TABLE) {
			if (in <= 5)
				k--;
			clean = in <= 5;
		} else {
			clean = in <= 4 && a->map[0] == b->map[0] && a->map[1] == b->map[1] && a->map[2] == b->map[2] &&
				a->map[3] == b->map[3];
			k -= clean;
		}
		if (!clean && (in < 7 || what == CUT_TABLE) && !odd_tile(k - 1, in, n, what))
			return false;
		if (what == CUT_V)
			n.v = columns_on(n.v, 1);
	}
	if (what == CUT_V)
		n.v = columns_on(n.v, -k);
	else
		n.v = last->v;
	n.k = (uint8_t)k;
	if (k < last->k)
		return false;
	if (k > last->k) {
		if (L.nt == PIECES)
			return false;
		L.nt++;
	}
	L.tiles[L.nt - 1] = n;
	return true;
}
/* From this offset on dots are made with other bits of 2001, and with this fine x */
static bool cut_dots(int o, unsigned fine, unsigned bits, unsigned mask)
{
	int x = o <= O_PIXEL ? 0 : o - O_PIXEL;
	unsigned i = L.nd - 1u;

	if (x > 255)
		return true;
	while (L.dots[i].x > x)
		i--;
	if (L.dots[i].x < x && (L.dots[L.nd - 1].fine != fine || (L.dots[L.nd - 1].mask ^ mask) & bits)) {
		if (L.nd == PIECES + (x > 253))
			return false;
		i++;
		memmove(&L.dots[i + 1], &L.dots[i], (L.nd++ - i) * sizeof(*L.dots));
		L.dots[i] = L.dots[i - 1];
		L.dots[i].x = (uint8_t)x;
	}
	for (; i < L.nd; i++) {
		L.dots[i].fine = (uint8_t)fine;
		L.dots[i].mask = (uint8_t)((L.dots[i].mask & ~bits) | (mask & bits));
	}
	return true;
}

/* ---------------------------------------------------------------- LINES: back to the dots */

/* Keeps an access of the processor for replay().  If nobody has changed anything in the unit before, that one is the
 * new beginning */
static bool keep(int32_t clock, int u, unsigned reg, uint8_t v)
{
	log_t *l;

	if (u > L.log_unit + 1) {
		ppu_t *b = &L.back;

		L.back_u = (int16_t)(u - 1);
		L.back_whole = 0;
		L.back_bank = L.tiles[0].banks & ~(L.sets - 1);
		L.back_latch = L.last_latch;
		L.logged = 0;
		b->v = L.back_v;
		b->t = P->t;
		b->ctrl = P->ctrl;
		b->mask = P->mask;
		b->shown = P->shown;
		b->fine = P->fine;
	}
	L.log_unit = (int16_t)u;
	if (L.logged == LOGGED || ((L.group - L.back_bank) & (BANK_SETS - 1)) > BANK_SETS / 2)
		return false;
	l = &L.log[L.logged++];
	l->clock = clock;
	l->reg = (uint8_t)reg;
	l->v = v;
	l->t = P->t;
	l->second = P->second;
	l->banks = L.group;
	return true;
}
enum { LOG_BANKS = 8 };
static struct {					/* replay(): what looked() does in place of the board */
	bool on;
	uint8_t group, latch, tiles, same;
	uint16_t last;
	int32_t dot;
} again;
static void banks_again(unsigned group)
{
	const banks_t *b = &lines_banks[group];

	again.group = (uint8_t)group;
	if (L.sets > 1)
		return;
	for (unsigned i = 0; i < 8; i++)
		nes_vrd[i] = (uintptr_t)b->chr[i] - (i << 10);
	for (unsigned i = 8; i < 16; i++)
		nes_vrd[i] = b->map[i & 3] == nobody ? 0 : (uintptr_t)b->map[i & 3] - (i << 10);
}
static uint8_t looked(uint16_t a, unsigned kind, int32_t dot)
{
	const banks_t *b = &lines_banks[again.group];
	unsigned half = a >> 12 & 1;
	uint8_t v;

	if (!again.on)
		return cart_look(a, kind, dot);
	if (kind == LOOK_IDLE)
		return 0;
	if (kind == LOOK_SPRITE_TILE)
		again.tiles = 0;
	again.tiles += kind == LOOK_TILE;
	again.same = (a & 0x3000) != 0x2000 ? 0 : a == again.last && again.same && again.same < 3 ? again.same + 1 : 1;
	again.last = a;
	again.dot = dot;
	if (L.latches)
		b += again.latch;
	else if ((kind == LOOK_LOW || kind == LOOK_HIGH) && P->ctrl & 0x20)
		b++;
	v = a & 0x2000 ? b->map[a >> 10 & 3][a & 0x3ff] : *pattern_of(b, a & 0x1fff);
	if (a < 0x2000 && a & 8)
		again.latch = (uint8_t)latch_by(again.latch, half, a >> 4 & 0xff, a);
	return v;
}
static void zero_line(void)					/* what is under way in a line: as picture_done() */
{
	P->fetched = 0;
	P->low = P->high = 0;
	P->attr_low = P->attr_high = P->attr_next = 0;
	P->tile = P->attr = P->pattern_low = P->pattern_high = 0;
	P->oam_byte = P->looking = P->left = P->zero = P->begun = P->sprite_y = P->sprite_tile = P->left_out = 0;
	memset(P->sprite_low, 0, 32);
}

/* The phase EXACT begins before dot n.  The chip is put back to a unit in which nobody changed anything: it makes all
 * that is under way in a line anew, so that only the registers, v and found[] have to be known at its beginning.
 * From there the dots are done again, with what the program has changed since.  What is outside of the chip has seen
 * them already */
static COLD void replay(int32_t n)
{
	int o, u = place(n, &o);
	static ppu_t now;
	static uintptr_t maps[16];
	uint8_t watch = cart.watch;
	const ppu_t *b = &L.back;

	WAY(1, "replay");
	flags_to(n, u);
	if (u != L.first)
		close_lines(u);
	if (!L.ninth_known || L.ninth != NEVER)
		if (ninth_at() <= n)
			P->flags |= 0x20;
	board_to(u, o);
	if (u > L.log_unit + 1) {				/* nobody has changed anything in the unit before */
		keep(0, u, 0, 0);
		L.logged = 0;
	}
	now = *P;
	memcpy(maps, nes_vrd, sizeof(maps));
	if (L.a12)
		cart.watch = 0;
	again.on = L.sets > 1;
	again.latch = L.back_latch;
	again.tiles = L.mmc5 && L.back_u < 0 ? (uint8_t)(cart_line_tiles() - 32) : 0;
	again.same = 0;
	again.dot = NEVER;
	banks_again(L.back_bank);

	if (L.back_whole) {
		static uint8_t oam[256];

		memcpy(oam, P->oam, 256);
		*P = *b;
		memcpy(P->oam, oam, 256);
	} else {
		zero_line();
		P->v = b->v;
		P->t = b->t;
		P->ctrl = b->ctrl;
		P->mask = b->mask;
		P->shown = b->shown;
		P->fine = b->fine;
		P->v_in = P->shown_in = P->read_in = P->write_in = P->flags_in = 0;
		if (L.back_u < 0) {
			P->line = (int16_t)last_line();
			P->dot = b->dot;
			P->dots = L.u0 - 257 + b->dot;
			P->on = 0;
			P->odd = b->odd;
		} else {
			P->line = (int16_t)(L.back_u ? L.back_u - 1 : last_line());
			P->dot = 257;
			P->dots = dot_at(L.back_u, 0);
			P->on = 1;
			if (L.back_u)
				search_all(L.back_u - 1, P->ctrl, P->found, &P->found_zero);
			else
				P->odd = b->odd;
			P->found_at = P->found_full = 0;
		}
	}
	P->flags = 0;
	for (unsigned i = 0; i <= L.logged; i++) {
		const log_t *l = &L.log[i];
		int32_t to = i < L.logged ? dot_of(l->clock) : n, line = dot_at(u, O_ZERO);

		dots_shown = false;
		if (line > to)
			line = to;
		while (P->dots < line)
			one_dot();
		dots_shown = true;
		while (P->dots < to)
			one_dot();
		if (i == L.logged)
			break;
		if (l->reg == LOG_BANKS) {
			banks_again(l->banks);
		} else {
			P->second = l->second;
			P->t = l->t;
			simple_write(l->reg, l->v, l->clock);
		}
	}
	P->flags |= now.flags;
	P->nmi = now.nmi;
	P->bus = now.bus;
	memcpy(P->faded, now.faded, 8);
	P->second = now.second;
	P->t = now.t;
	memcpy(nes_vrd, maps, sizeof(maps));
	cart.watch = watch;
	again.on = false;
	if (L.latches)
		cart_latches_are(again.latch);
	else if (L.mmc5 && again.dot != NEVER)
		cart_line_is(again.tiles, again.last, again.same, again.dot);
	be_exact();
	drawn = P->line < 240 && P->dot > 256 && P->dot <= 256 + late_grey() ? 256 : 0;	/* 256: that line is noted */
}

/* Dot 257 comes next, and the unit that begins has all that it needs.  Or a dot up to 320 of a line of the picture,
 * and rendering has just been switched on: nobody knows the sprites of this unit, but they are not shown */
static COLD void resume_lines(void)
{
	int unit = P->line == last_line() ? 0 : P->line + 1;
	bool late = P->dot > 257;

	WAY(2, "resume");
	if (!banks_now() || (L.mmc5 && !cart_line_tiles()))
		return;
	if (unit && late_grey() && !late) {			/* as if nobody writes to 2001 in the next two dots; else late_pixels() */
		leaves(P, unit - 1, 254);
		leaves(P, unit - 1, 255);
		note_drawn(unit - 1, drawn, 256);
	}
	L.phase = LINES;
	L.u0 = P->dots - (P->dot - 257) - unit * UNIT;
	L.skip = !unit && nes.region == NTSC && P->odd;
	L.back = *P;
	L.back_whole = 1;
	L.back_u = (int16_t)unit;
	L.back_bank = L.group;
	L.latch = L.back_latch = (uint8_t)cart_latches();
	L.lines_seen = (int16_t)(2 * unit);
	L.logged = 0;
	L.log_unit = (int16_t)(unit - !late);			/* late: replay() has to begin here as long as possible */
	L.no_sprites = (int16_t)(late ? unit : -1);
	if (!unit)
		P->odd ^= 1;
	L.over = dot_at(240, O_ZERO);
	zero_line();
	L.first = L.unit = L.hit_from = L.ninth_from = (int16_t)unit;
	L.nt = L.nd = 1;
	L.column = L.sprites_read = L.odds = L.cut = 0;
	L.row = unit != 0;
	if (late) {
		WAY(9, "rendering begins between lines");
		L.column = L.sprites_read = 1;
		L.sprite_ctrl = P->ctrl & 0x28;
		L.sprite_banks = L.sbank;
		L.hit_from = (int16_t)(unit + 1);
	}
	L.tiles[0] = (tiles_t){ P->v, 0, P->ctrl & 0x10, L.bank };
	L.dots[0] = (dots_t){ 0, P->fine, P->mask };
	L.hit_known = L.ninth_known = L.none_239 = 0;
	L.step_u = (int16_t)unit;
	L.step_o = 0;
}

/* ---------------------------------------------------------------- LINES: from the beginning to the end */

/* Dot 1 of the pre-render line comes next, or a later one (begins_late()), and rendering is on */
static void begin_lines(void)
{
	if (!banks_now() || L.slow || !nothing_in_line_0(false) || (L.mmc5 && !cart_lines_begin(P->dots))) {
		L.irq_known &= L.a12;
		be_exact();
		return;
	}
	if (P->oam_at >> 3 != P->found_at) {
		damage(P, 1);
		slots_known = 0;
	}
	if (L.dirty)
		zero_line();
	L.dirty = 0;
	nes_exram_seen = L.exram;
	L.phase = LINES;
	L.end = -NEVER;
	L.u0 = P->dots - P->dot + 257;
	L.skip = nes.region == NTSC && P->odd;
	L.back.v = P->v;
	L.back.t = P->t;
	L.back.ctrl = P->ctrl;
	L.back.mask = P->mask;
	L.back.shown = P->shown;
	L.back.fine = P->fine;
	L.back.odd = P->odd;
	L.back.dot = P->dot;
	L.back_whole = 0;
	L.back_u = L.log_unit = L.no_sprites = -1;
	L.back_bank = L.group;
	L.lines_seen = 0;
	if (L.latches) {
		bool hit;

		L.latch = L.back_latch = (uint8_t)cart_latches();
		L.latch = (uint8_t)latch_tiles(P->v, 32, L.latch, &hit);
	}
	L.logged = 0;
	P->odd ^= 1;
	L.over = dot_at(240, O_ZERO);
	L.first = L.unit = L.hit_from = L.ninth_from = 0;
	L.nt = L.nd = 1;
	L.column = L.row = L.sprites_read = L.odds = L.cut = 0;
	L.tiles[0] = (tiles_t){ P->t, 0, P->ctrl & 0x10, L.bank };
	L.dots[0] = (dots_t){ 0, P->fine, P->mask };
	L.hit_known = L.ninth_known = L.none_239 = 0;
	L.step_u = 0;
	L.step_o = P->dot - 257;
	if (L.a12 && P->dot > 1)
		level_now(0, L.step_o, (P->dot - 1) & 4 && P->ctrl & 0x10);
}

static void end_lines(void)				/* line 240, dot 0 comes next */
{
	uint16_t v;

	open_unit(L.over, 240, O_ZERO);
	if (ninth_at() <= L.over)
		P->flags |= 0x20;
	board_to(240, O_ZERO);
	v = L.tiles[L.nt - 1].v;
	if (L.latches) {
		unsigned l = L.latch;
		uint8_t sets[8];
		bool hit;

		if (sprites_latch(240))
			l = latch_sprites(240, l, sets);
		cart_latches_are(latch_tiles(v, 2, l, &hit));
		nes_vrd_new = 0;
	}
	v = columns_on(v, 2);
	if (L.mmc5)
		cart_line_is(2, map_at(v), 2, L.over - 2);
	P->v = v;
	P->address = map_at(v);
	P->latched = (uint8_t)v;
	P->on = 1;
	P->waiting[0] = P->waiting[1] = 0;
	P->oam_at = 0;
	P->found_at = P->found_full = 0;
	if (L.none_239 == (L.sprite_ctrl & 0x20 ? 16 : 8)) {	/* as search_all() */
		memset(P->found, 0xff, 32);
		P->found[0] = P->oam[252];
		P->found_zero = 0;
	} else {
		search_all(239, L.sprite_ctrl, P->found, &P->found_zero);
	}
	slots_known = 0;
	P->dots = L.over;
	P->line = 240;
	P->dot = 0;
	picture_over();
	L.phase = IDLE;
	L.irq_known = 0;
	if (lines_n)
		draw();
	window();
}

/* Everything before dot n is done, or can be */
static COLD void banks_changed(void);
static void upto(int32_t n)
{
	for (;;) {
		if (L.phase == LINES) {
			if (nes_vrd_new) {
				banks_changed();
				continue;
			}
			if (n < L.over)
				return;
			end_lines();
		}
		if (P->dots >= n)
			return;
		if (L.phase == EXACT)
			exact_to(n);
		else
			idle_to(n);
		if (L.phase == IDLE && L.end == -NEVER)
			window();
	}
}

/* ---------------------------------------------------------------- LINES: what the program does there */

/* What places s of found[] get is changed from offset o of unit u on.  False: one of them is half old */
static bool sprites_change(int u, int o)
{
	int n;

	if (o <= O_SPRITE || o > 67)
		return true;
	if (L.latches || !u)
		return !L.latches;
	n = found_on_line(u - 1, P->ctrl);
	return !n || o > 8 * n;
}

static unsigned other_patterns(const banks_t *a, const banks_t *b)	/* bit i: piece i */
{
	unsigned other = 0;

	for (unsigned i = 0; i < 8; i++)
		other |= (unsigned)(a->chr[i] != b->chr[i]) << i;
	return other;
}

/* The places of patterns are others from offset o of unit u on, which is between the sprites */
static COLD void cut_sprites(int u, int o)
{
	unsigned tall = L.sprite_ctrl & 0x20 ? 16 : 8;
	const banks_t *b = &lines_banks[L.sbank];
	uint8_t found[32], zero;

	if (!L.cut) {
		memset(L.low_from, L.sprite_banks, 8);
		memset(L.high_from, L.sprite_banks, 8);
	}
	if (u)
		search_all(u - 1, L.sprite_ctrl, found, &zero);
	for (int s = (o - O_SPRITE) / 8; s < 8; s++) {
		unsigned tile = found[4 * s + 1], piece = (tall == 16 ? tile << 2 & 4 : L.sprite_ctrl >> 1 & 4) | tile >> 6;
		bool is = u && (unsigned)(u - 1 - found[4 * s]) < tall;

		if (o <= O_SPRITE + 8 * s) {
			L.cut |= is && lines_banks[L.low_from[s]].chr[piece] != b->chr[piece];
			L.low_from[s] = L.sbank;
		}
		if (o <= O_SPRITE + 8 * s + 2) {
			L.cut |= is && lines_banks[L.high_from[s]].chr[piece] != b->chr[piece];
			L.high_from[s] = L.sbank;
		}
	}
}

/* ppu_to() was called for dot L.asked, and behind it the banks have changed */
static COLD void banks_changed(void)
{
	int o, u = place(L.asked, &o);
	unsigned parts, maps = 0;
	const banks_t *a, *b;
	tiles_t n;

	if (!banks_next()) {
		nes_vrd_new = 0;
		return;
	}
	if (L.asked >= L.over) {				/* line 240 comes before it */
		end_lines();
		return;
	}
	open_unit(L.asked, u, o);
	if (L.latches || L.next_simple || !keep(clock_of(L.asked), u, LOG_BANKS, 0)) {
		replay(L.asked);
		return;
	}
	a = &lines_banks[L.tiles[L.nt - 1].banks];
	banks_take();
	L.log[L.logged - 1].banks = L.group;
	b = &lines_banks[L.bank];
	for (unsigned i = 0; i < 4; i++)
		maps |= (unsigned)(a->map[i] != b->map[i]) << i;
	if (L.row && L.column && o > 0)				/* this line goes only through two of them */
		maps &= 3u << (L.tiles[L.nt - 1].v >> 10 & 2);
	if (L.sprites_read) {
		parts = L.sprite_ctrl & 0x20 ? 0xff : L.sprite_ctrl & 8 ? 0xf0 : 0x0f;
		if (!L.cut && !(other_patterns(&lines_banks[L.sprite_banks], &lines_banks[L.sbank]) & parts)) {
			L.sprite_banks = L.sbank;
		} else if (!sprites_change(u, o)) {
			WAY(16, "banks change between sprites");
			cut_sprites(u, o);
		}
	}
	n = L.tiles[L.nt - 1];
	n.banks = L.bank;
	parts = n.table ? 0xf0 : 0x0f;
	if (!(other_patterns(a, b) & parts) && !maps) {
		L.tiles[L.nt - 1].banks = L.bank;
	} else if (!cut_tiles(o, n, CUT_BANKS)) {
		WAY(10, "half a tile, banks");
		L.logged--;
		replay(L.asked);
	}
}

static COLD void exact_write(unsigned reg, uint8_t v, int32_t clock, int32_t n)
{
	if (L.phase == LINES)
		replay(n);
	else if (L.phase == IDLE)
		idle_to_exact();
	if (reg == 4 && L.needs)
		draw();
	L.irq_known &= reg == 1 ? P->shown && v & RENDERING : (reg == 5 || reg == 6) && !L.irq_tail;
	simple_write(reg, v, clock);
	if (reg == 3 || reg == 4)
		slots_known = 0;
	if (reg == 7)
		L.new_colours = 1;
}

/* 2001 gets v in dot n.  Grey and emphasis work from two pixels before on, which can be the end of the line before */
static COLD bool late_pixels(uint8_t v, int32_t n)
{
	int o, u = place(n - late_grey(), &o);

	if (u < L.first) {						/* they come from the dots: resume_lines() */
		uint8_t was = P->mask;

		P->mask = v;
		for (int x = o - O_PIXEL; x < 256; x++)
			leaves(P, u, x);
		P->mask = was;
		return true;
	}
	open_unit(n - late_grey(), u, o);
	return (o + late_grey() >= UNIT || L.nd + 3 <= PIECES) && cut_dots(o, P->fine, GREY, v);	/* the next line has room */
}

/* 2000 gets v in offset o of unit u, and what it says of sprites is changed: is that too much for a short way? */
static bool sprites_differ(int u, int o, uint8_t v)
{
	unsigned d = P->ctrl ^ v;

	if (d & 0x28 && !sprites_change(u, o))
		return true;
	if (!(d & 0x20))
		return false;
	if (L.mmc5 || o > O_SEARCH)				/* the search goes on, or the board has another set */
		return true;
	return o <= 67 && ((L.a12 | L.latches) || (u && found_on_line(u - 1, P->ctrl) + found_on_line(u - 1, v)));
}

static void lines_write(unsigned reg, uint8_t v, int32_t clock, int32_t n)
{
	int o, u = place(n, &o), o2, u2;
	uint16_t t = P->t;
	unsigned d;
	tiles_t tile;

	if (reg < 2 || reg == 5 || reg == 6) {
		if (reg == 0 ? v == P->ctrl && ((t >> 10 ^ v) & 3) == 0 : reg == 1 && v == P->mask)
			return;
		if (reg == 1 && (v ^ P->mask) & GREY && !late_pixels(v, n)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (reg == 1 && (!(v & RENDERING) || (v & SPRITES && u <= L.no_sprites))) {
			WAY(3, "off");
			exact_write(reg, v, clock, n);
			return;
		}
		open_unit(n, u, o);
		L.irq_known &= reg == 1 || (reg && !L.irq_tail);
	}
	switch (reg) {
	case 0:
		d = P->ctrl ^ v;
		if (sprites_differ(u, o, v) || (d & 0x10 && L.latches && o < 0)) {
			WAY(4, "sprites change");
			exact_write(reg, v, clock, n);
			return;
		}
		if (d & 0x10) {
			tile = L.tiles[L.nt - 1];
			tile.table = v & 0x10;
			if (!cut_tiles(o, tile, CUT_TABLE)) {
				WAY(5, "half a tile, 2000");
				exact_write(reg, v, clock, n);
				return;
			}
		}
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (L.a12 && d & 0x38)
			steps_to(u, o);
		if (d & 0x20) {					/* other sprites are found */
			if (ninth_at() <= n)
				P->flags |= 0x20;
			L.ninth_known = 0;
			L.ninth_from = (int16_t)u;
			slots_known = 0;
		}
		if (P->flags & d & 0x80)			/* the flag can be from before a reset */
			nmi_to(clock - 1);
		P->ctrl = v;
		P->t = (t & ~0xc00) | (v & 3) << 10;
		if (L.a12 && d & 0x18) {			/* between the first dot of a pattern and the last one of the next */
			int step = (o < 80 ? o : o - 85) & 7;

			if (step > 4 && (o < 80 || o > O_ZERO))
				level_now(u, o, o >= 0 && o < 64 ? slots_of(u) >> (o >> 3) & 1 : v >> 4 & 1);
		}
		break;
	case 1:
		if (L.nd + 2 > PIECES || n + LATE_2001 >= L.over || !keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		P->mask = (v & ~RENDERING) | P->shown;
		cut_dots(o, P->fine, ~RENDERING, P->mask);
		if ((v ^ P->shown) & RENDERING) {
			u2 = place(n + LATE_2001, &o2);
			P->mask = v;
			P->shown = v & RENDERING;
			if (u2 == u)				/* else they begin with the next line: close_lines() */
				cut_dots(o2, P->fine, RENDERING, v);
		}
		break;
	case 5:
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (!P->second) {
			P->t = (t & ~0x1f) | v >> 3;
			if (P->fine != (v & 7)) {
				if (!cut_dots(o, v & 7, 0, 0)) {
					P->t = t;
					L.logged--;
					exact_write(reg, v, clock, n);
					return;
				}
				P->fine = v & 7;
			}
		} else {
			P->t = (uint16_t)((t & 0xc1f) | (v & 7) << 12 | (v & 0xf8) << 2);
		}
		P->second ^= 1;
		break;
	case 6:
		/* the last address of the line lies in the latch; and what is read in the pre-render line counts for latches */
		if (P->second && (n + LATE_2006 >= L.over - 1 || (L.latches && o < 0) || (L.mmc5 && o > 60 && o < 88))) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (!keep(clock, u, reg, v)) {
			exact_write(reg, v, clock, n);
			return;
		}
		if (!P->second) {
			P->t = (uint16_t)((t & 0xff) | (v & 0x3f) << 8);
		} else {
			P->t = (t & 0x7f00) | v;
			u2 = place(n + LATE_2006, &o2);
			if (u2 != u)
				open_unit(n + LATE_2006, u2, o2);
			if (o2 > 0)
				L.column = 1;
			if (o2 > 47)
				L.row = 1;
			tile = L.tiles[L.nt - 1];
			tile.v = P->t;
			if (!cut_tiles(o2, tile, CUT_V)) {
				WAY(6, "half a tile, 2006");
				P->t = t;
				L.logged--;
				exact_write(reg, v, clock, n);
				return;
			}
		}
		P->second ^= 1;
		break;
	case 3:
	case 4:
		if (o >= 0 && o < 64)				/* the address of OAM is set to 0 in each of these dots */
			break;
		WAY(7, "OAM");
		exact_write(reg, v, clock, n);
		break;
	case 7:
		WAY(8, "2007");
		exact_write(reg, v, clock, n);
		break;
	}
}

/* ---------------------------------------------------------------- the short ways of an access: IDLE */

static inline void refresh(uint8_t v)				/* 4.1: all bits of the latch */
{
	word_t *f = (word_t *)P->faded;

	P->bus = v;
	f[0] = f[1] = 0;
}

/* 2007 moves v.  False: the board would do something when it sees that */
static inline bool goes_on(uint16_t next)
{
	return !L.idle || !(L.every || (P->v ^ next) & 0x1000);
}
static inline uint16_t next_v(void) { return (uint16_t)((P->v + (P->ctrl & 4 ? 32 : 1)) & 0x7fff); }

static inline void colour_is(unsigned a, uint8_t v)
{
	if (P->pal[a & 31] != v) {
		P->pal[a & 31] = v;
		if (!(a & 3))
			P->pal[(a & 31) ^ 16] = v;
		L.new_colours = 1;
	}
}

/* All that a write to 2007 in this clock does, at once.  False: no, it has to be done dot by dot */
static inline bool idle_store(uint8_t v, int32_t clock)
{
	unsigned a = P->v & 0x3fff;
	uint16_t next = next_v();
	uintptr_t there;

	refresh(v);
	if (SELDOM(!goes_on(next)))
		return false;
	if (a >= 0x3f00) {
		L.was = P->pal[a & 31];
		colour_is(a, v & 0x3f);
	} else if ((there = nes_vwr[a >> 10])) {
		uint8_t *at = (uint8_t *)(there + a);

		if (a < 0x2000 || L.needs || (uintptr_t)(at - nes.vram) >= sizeof(nes.vram)) {
			stored(at, v);
		} else if (*at != v) {
			*at = v;
			lines_maps_written = 1;
		}
	}
	P->store = v;
	P->latched = (uint8_t)a;
	P->v = next;
	L.hot = 1;
	L.from = clock + 2;
	return true;
}
/* OAM changes: a board's interrupt depends on it only if its patterns can be in both halves, or if line 0 may have one */
static inline void other_sprites(void) { L.irq_known &= !(L.mmc5 || P->ctrl & 0x20); }

/* The same for the other registers */
static __attribute__((noinline)) bool idle_write(unsigned reg, uint8_t v, int32_t clock)
{
	refresh(v);
	if (reg == 6) {
		L.irq_known &= !L.irq_tail;
		if (!P->second) {
			P->t = (uint16_t)((P->t & 0xff) | (v & 0x3f) << 8);
		} else {
			P->t = (P->t & 0x7f00) | v;
			if (L.idle) {
				address_is(P->v & 0x3fff, P->dots);
				L.irq_known &= !((P->v ^ P->t) & 0x1000);
				address_is(P->t & 0x3fff, dot_of(clock) + LATE_2006);
			}
			P->v = P->t;
		}
		P->second ^= 1;
	} else if (reg == 5) {
		L.irq_known &= !L.irq_tail;
		if (!P->second) {
			P->t = (P->t & ~0x1f) | v >> 3;
			P->fine = v & 7;
		} else {
			P->t = (uint16_t)((P->t & 0xc1f) | (v & 7) << 12 | (v & 0xf8) << 2);
		}
		P->second ^= 1;
	} else if (reg == 0) {
		if (P->flags & (P->ctrl ^ v) & 0x80)
			nmi_to(clock - 1);
		P->ctrl = v;
		P->t = (P->t & ~0xc00) | (v & 3) << 10;
		L.irq_known = 0;
	} else if (reg == 1) {
		P->mask = v;
		P->shown = v & RENDERING;
		L.irq_known = 0;
	} else if (clock >= L.oam_end) {
		return false;
	} else if (reg == 3) {
		P->oam_at = v;
		other_sprites();
	} else if (reg == 4) {
		if (SELDOM(L.needs))
			draw();
		P->oam[P->oam_at] = (P->oam_at & 3) == 2 ? v & 0xe3 : v;		/* 14.2 */
		P->oam_at++;
		slots_known = 0;
		other_sprites();
	}
	return true;
}
/* L.filling: does this access change the one colour of the picture?  Then fill_is() is needed */
static bool colour_moves(unsigned reg, bool write)
{
	L.fill_store = L.fill_step = L.fill;
	if (reg == 7)
		return (P->v & 0x3fff) >= 0x3f00 - 32;
	return write && (reg == 1 || (reg == 6 && P->second && ((P->v & 0x3f00) == 0x3f00 || (P->t & 0x3f00) == 0x3f00)));
}

static inline uint8_t from_some_bits(uint8_t v, unsigned driven)	/* 4.1 */
{
	word_t *f = (word_t *)P->faded;

	if (driven == 0xe0) {
		f[1] &= 0x000000ff;
	} else {
		f[0] = 0;
		f[1] &= 0xffff0000;
	}
	return P->bus = (uint8_t)((P->bus & ~driven) | (v & driven));
}
static inline uint8_t read_flags(int32_t clock)
{
	uint8_t v = P->flags;

	P->second = 0;
	if (v & 0x80) {
		nmi_to(clock - 1);
		P->flags = v & 0x7f;
	}
	return from_some_bits(v, 0xe0);
}
/* The same for a read; *v is the answer */
static inline bool idle_read(unsigned reg, int32_t clock, uint8_t *v)
{
	if (reg == 2) {
		*v = read_flags(clock);
	} else if (reg == 7) {
		unsigned a = P->v & 0x3fff;
		uint16_t next = next_v();
		uintptr_t there = nes_vrd[a >> 10];

		if ((cart.watch & ~WATCH_A12) || !goes_on(next))
			return false;
		L.was = P->ahead;
		if (a >= 0x3f00)
			*v = from_some_bits(P->pal[a & 31] & (P->mask & 1 ? 0x30 : 0x3f), 0x3f);
		else
			refresh(*v = P->ahead);
		P->ahead = there ? *(const uint8_t *)(there + a) : (uint8_t)a;
		P->latched = (uint8_t)a;
		P->v = next;
		L.hot = 2;
		L.from = clock + 2;
	} else if (reg == 4) {
		if (clock >= L.oam_end)
			return false;
		refresh(*v = P->oam[P->oam_at]);
	} else {
		*v = P->bus;
	}
	return true;
}

/* The access of clock L.from - 2 was one to 2007, and something wants to see the chip before the end of it */
static COLD void undo(void)
{
	int32_t dot = dot_of(L.from - 2);

	WAY(11, "undo");
	P->v = (uint16_t)((P->v - (P->ctrl & 4 ? 32 : 1)) & 0x7fff);
	idle_to(dot);
	if (L.hot == 2) {
		P->ahead = L.was;
		P->read_in |= 1 << LATE_2007;
	} else {
		if ((P->v & 0x3f00) == 0x3f00)
			colour_is(P->v, L.was);
		P->write_in |= 1 << LATE_2007;
	}
	idle_to_exact();
}
/* The chip is seen or touched in this clock; the answer is its dot */
static inline int32_t now_is(int32_t clock)
{
	int32_t n = dot_of(clock);

	if (L.hot) {
		if (clock < L.from) {
			undo();
		} else if (P->line < 240 && L.phase == IDLE) {
			fill_is(L.fill_store, dot_of(L.from - 2) + 2);
			fill_is(L.fill_step, dot_of(L.from - 2) + LATE_2007);
		}
		L.hot = 0;
	}
	if (L.phase != IDLE)
		L.from = L.still = -NEVER;
	upto(n);
	return n;
}

/* ---------------------------------------------------------------- what nes.h asks */

/* Rendering is switched on in the pre-render line, behind its first dot: 2001 gets v, and it works two dots later */
static COLD bool begins_late(uint8_t v)
{
	if (L.latches | L.mmc5 | L.slow || P->dot + LATE_2001 > 256 || P->oam_at >> 3 != P->found_at)
		return false;
	WAY(15, "rendering begins in the pre-render line");
	refresh(v);
	quiet(LATE_2001);
	P->mask = v;
	P->shown = v & RENDERING;
	L.irq_known = 0;
	begin_lines();
	return true;
}
static COLD void far_write(unsigned reg, uint8_t v, int32_t clock)
{
	int32_t n = now_is(clock);

	if (L.phase == LINES) {
		refresh(v);
		lines_write(reg, v, clock, n);
		return;
	}
	if (L.phase == IDLE && !P->warm && room() >= 5) {
		uint16_t old = P->v, next;

		if (reg == 1 && v & RENDERING && (P->line < 240 || P->line == last_line())) {
			if (P->line == last_line() && begins_late(v))
				return;
		} else if (reg == 7 ? idle_store(v, clock) : idle_write(reg, v, clock)) {
			if (P->line >= 240)
				return;
			if (reg == 7) {					/* first the colour, then v */
				next = P->v;
				P->v = old;
				L.fill_store = (uint16_t)backdrop();
				P->v = next;
				L.fill_step = (uint16_t)backdrop();
				L.end = -NEVER;				/* now_is() has to see them */
			} else {
				fill_is(backdrop(), n + (reg == 6 ? LATE_2006 : reg == 1 ? -late_grey() : 0));
			}
			return;
		}
	}
	exact_write(reg, v, clock, n);
}
void ppu_write(unsigned reg, uint8_t v, int32_t clock)
{
	if (OFTEN(clock >= L.from && clock < L.end) && !(SELDOM(L.filling) && colour_moves(reg, true)))
		if (OFTEN(reg == 7 ? idle_store(v, clock) : idle_write(reg, v, clock)))
			return;
	far_write(reg, v, clock);
}

static COLD uint8_t far_read(unsigned reg, int32_t clock)
{
	int32_t n = now_is(clock);
	uint8_t v;

	if (L.phase == LINES) {
		if (reg == 2) {
			if (!(P->flags & 0x40) && hit_at() <= n)
				P->flags |= 0x40;
			if (!(P->flags & 0x20) && ninth_at() <= n)
				P->flags |= 0x20;
			upto(n + 1);				/* before the answer is on the bus: the picture may be over with it */
			v = read_flags(clock);
			L.still = ppu_flags_at(clock);
			return v;
		}
		if (reg != 4 && reg != 7)
			return P->bus;
		WAY(12, "read");
		replay(n);
	} else if (L.phase == IDLE) {
		if (reg == 2) {
			v = P->flags & 0x80;
			if (P->dot == 1 && P->line == flag_line())
				P->no_flag = 1;					/* 6.4 */
			if (v)
				nmi_to(clock - 1);
			P->flags &= 0x7f;
			P->second = 0;
			upto(n + 1);
			return from_some_bits(v | (P->flags & 0x60), 0xe0);
		}
		if (reg != 7 && reg != 4)
			return P->bus;
		if (P->line < 240 && reg == 4) {
			upto(n + 1);
			refresh(v = P->oam[P->oam_at]);
			return v;
		}
		if (room() >= 5 && !P->warm) {
			L.fill_store = (uint16_t)backdrop();
			if (idle_read(reg, clock, &v)) {
				L.fill_step = (uint16_t)backdrop();
				L.end = -NEVER;
				return v;
			}
		}
		idle_to_exact();
	}
	n = P->line * UNIT + P->dot;
	L.irq_known &= reg != 7 || !L.irq_tail;
	irq_is_same();
	v = simple_read(reg, clock);
	irq_goes_on();
	dot_done(n / UNIT, n % UNIT);				/* it has done one */
	return v;
}
uint8_t ppu_read(unsigned reg, int32_t clock)
{
	uint8_t v;

	if (reg == 2 && clock < L.still) {
		P->second = 0;
		return from_some_bits(P->flags, 0xe0);
	}
	if (OFTEN(clock >= L.from && clock < L.end) && !(SELDOM(L.filling) && colour_moves(reg, false)))
		if (OFTEN(idle_read(reg, clock, &v)))
			return v;
	return far_read(reg, clock);
}

static COLD void far_to(int32_t clock)
{
	int32_t n = now_is(clock);

	if (L.phase == LINES) {
		L.asked = n;
		if (L.a12 | L.mmc5) {
			int o, u = place(n, &o);

			board_to(u, o);
		}
	}
}
void ppu_to(int32_t clock)
{
	L.irq_check = 1;
	if (SELDOM(clock < L.from || clock >= L.end))
		far_to(clock);
}
void ppu_maps(int32_t clock)
{
	if (SELDOM(clock < L.from || clock >= L.end))
		L.asked = now_is(clock);
}

/* From here on the chip is done dot by dot: leave_exact() */
COLD unsigned ppu_address(int32_t clock)
{
	int32_t n = now_is(clock);

	if (L.phase == LINES)
		replay(n);
	else if (L.phase == IDLE)
		idle_to_exact();
	return P->address;
}

/* One clock: what the simple processor asks for in each of them */
bool ppu_nmi(int32_t clock)
{
	if (clock < L.from || clock >= L.end) {
		int32_t n = dot_of(clock) + 1;

		if (L.hot && clock < L.from)
			now_is(clock);
		if (P->dots < n && L.phase != LINES)
			upto(n);
		if (L.phase == EXACT)
			return P->nmi >> (clock_of(P->dots - 1) - clock) & 1;
	}
	return clock > L.known ? (P->flags & P->ctrl) >> 7 : P->nmi >> (L.known - clock) & 1;
}

void ppu_rebase(int32_t clocks)
{
	int32_t dots = dot_of(clocks);

	now_is(clocks);
	if (L.phase == LINES)					/* never: the picture is over */
		replay(dots);
	if (L.phase == IDLE)
		nmi_to(clock_of(P->dots - 1));
	simple_rebase(clocks);
	L.known -= clocks;
	L.fill_from -= dots;
	L.from = L.still = -NEVER;
	L.irq_known = 0;
	window();
}

#ifdef LINES_COUNT
void lines_settle(int32_t clock);
void lines_settle(int32_t clock)			/* for the test: everything in nes.ppu is right now */
{
	int32_t n = now_is(clock);

	if (L.phase == LINES)
		replay(n);
	if (L.phase == IDLE)
		nmi_to(clock_of(P->dots - 1));
}
#endif

static COLD void find_phase(void)
{
	L.hot = 0;
	L.dirty = 1;
	L.a12 = cart.watch == WATCH_A12 && cart.steps;
	L.mmc5 = cart.mapper == 5;
	L.latches = cart.watch == WATCH_TILES;
	L.sets = L.latches ? 4 : L.mmc5 ? 2 : 1;
	L.slow = cart.watch && !L.a12 && L.sets == 1;
	L.idle = L.a12 | L.slow;
	L.every = L.slow && cart.watch == WATCH_ALL;
	lines_n = L.needs = 0;
	L.banks_used = PIECES + 2;
	L.colours_used = 1;
	L.new_colours = nes_vrd_new = 1;
	slots_known = 0;
	for (unsigned i = 0; i < sizeof(nobody); i++)
		nobody[i] = (uint8_t)i;
	L.fill_from = P->dots;
	L.known = clock_of(P->dots - 1);
	L.group = L.odds = L.simple = L.map_in_chr = L.exram = nes_exram_seen = 0;
	memset(lines_banks, 0, sizeof(lines_banks));
	be_exact();
	leave_exact();
	painter_loaded();
}
void ppu_power(void)
{
	simple_power();
	find_phase();
}
void ppu_reset(void)
{
	simple_reset();
	find_phase();
}
void ppu_loaded(void) { find_phase(); }
void ppu_store(uint8_t *at, uint8_t v)
{
	if (*at == v)
		return;
	if (L.phase == LINES)
		replay(L.asked);
	stored(at, v);
}

/* The line of the interrupt is active, or was it not long ago: does it get active behind from? */
static COLD int32_t nmi_seen(int32_t from)
{
	int32_t last = L.phase == EXACT ? clock_of(P->dots - 1) : L.known;

	for (int32_t c = from > last - 7 ? from : last - 7; c <= last; c++)
		if ((P->nmi >> (last - c) & 3) == 1)
			return c;
	if (P->flags & P->ctrl & 0x80)
		return P->nmi & 1 || last + 1 < from ? NEVER : last + 1;
	return -NEVER;
}
int32_t ppu_nmi_at(int32_t from)
{
	int32_t flag = flag_line() * UNIT + 1, here = P->line * UNIT + P->dot, seen;

	if ((P->nmi | (P->flags & P->ctrl & 0x80)) && (seen = nmi_seen(from)) != -NEVER)
		return seen;
	if (!(P->ctrl & 0x80))
		return NEVER;
	if (L.phase == LINES)				/* in the next picture; in the pre-render line not yet, as in ppu.c */
		return dot_of(from + 1) < L.u0 + O_ZERO ? NEVER : clock_at(L.over + flag - 240 * UNIT);
	return here > flag || (here == flag && P->no_flag) ? NEVER : clock_at(P->dots + flag - here);
}

int32_t ppu_over_at(void)
{
	if (P->over)
		return 0;
	return clock_at(L.phase == LINES ? L.over : dots_until_over());
}

int32_t ppu_flags_at(int32_t clock)
{
	int32_t dot;

	if (L.phase == LINES) {
		dot = P->flags & 0x40 ? NEVER : hit_at();
		if (!(P->flags & 0x20) && ninth_at() < dot)
			dot = L.ninth;
		if (dot > L.over - 1)
			dot = L.over - 1;			/* a read in that dot has to know that the picture is over: far_read() */
	} else if (L.phase == IDLE) {
		dot = P->dots + room();
	} else {
		return clock + 1;
	}
	dot = clock_at(dot);
	return dot > clock ? dot : clock + 1;
}

/* What walk() finds in nearly all pictures, without a walk: all sprites have their patterns in one half and the background
 * has them in the other, so that A12 rises once in each unit.  False: this is another case, or nearly one */
static bool one_in_each_unit(walk_t *w)
{
	unsigned b = P->ctrl >> 4 & 1, m = slots_of(w->u);
	int u = w->u, rise = b ? 68 : O_SPRITE, n = (int)w->most - 1;

	if (m != (b ? 0 : 0xff) || (P->ctrl & 0x20 && !slots_all))
		return false;
	if (b && !u && L.skip) {			/* between the tiles 1 and 2 it is 0 for 8 dots */
		if (w->o > rise)
			return false;
		if (n && clock_of(dot_at(0, TILE(2) + 4)) - clock_of(dot_at(0, TILE(1) + 8)) >= 3 && !--n)
			rise = TILE(2) + 4;
	}
	if (b ? w->o > 68 || w->o < 0 : w->o > O_SPRITE && w->o <= 64) {	/* up and down, for less than 3 clocks? */
		if (w->fell != NEVER && clock_of(dot_at(u, w->o + 7)) - w->fell >= 3)
			return false;
		u += w->o > 0;
	} else if (w->o > (b ? 68 : 64)) {
		if (w->o > 320)
			return false;
		u++;
	} else if (clock_of(dot_at(u, b ? 68 : O_SPRITE)) - (w->fell == NEVER ? clock_of(dot_at(u, w->o + 8)) : w->fell) < 3) {
		return false;
	}
	u += n;
	w->last = dot_at(u, rise);
	return u <= 240;
}
static bool walk_to_end(walk_t *w, uint16_t v)			/* v: of line 240.  Does it come before that? */
{
	if (one_in_each_unit(w))
		return true;
	if (!walk(w, 240, O_ZERO))
		return true;
	L.irq_tail = 1;
	return level(w, v >> 12 & 1, 240, O_ZERO);
}
static COLD int32_t find_irq(unsigned left)
{
	walk_t w = { 0, -256, nes.board.when[0], left, 0, 0 };
	uint16_t v;
	bool found_steps;

	if (!(L.a12 | L.mmc5) || L.phase == EXACT || L.simple)
		return 0;
	if (L.mmc5 && L.phase == IDLE && P->line >= 240 && P->shown && cart_lines_on())
		return L.irq_known = 0;				/* soon it will see that the picture is over */
	L.irq_known = 1;
	L.irq_tail = 0;
	L.irq_left = left;
	L.irq_at = NEVER;
	if (!left)
		return NEVER;
	if (L.phase == LINES) {
		w.u = L.step_u;
		w.o = L.step_o;
		v = L.tiles[L.nt - 1].v;
		if (!L.row)
			v = P->t;
		v = rows_on(v, 240 - L.first);
	} else {
		if (!P->shown || P->line < 240)
			return NEVER;
		if (L.mmc5 && !nothing_in_line_0(false))
			return L.irq_known = 0;
		L.u0 = P->dots + (last_line() - P->line) * UNIT + 257 - P->dot;
		L.skip = nes.region == NTSC && P->odd;
		L.over = dot_at(240, O_ZERO);
		v = P->t;
		L.lines_seen = 0;
		/* line 240 has just begun, and v comes out with its first dot: quiet() */
		if (L.a12 && P->address != (P->v & 0x3fff) && level(&w, P->v >> 12 & 1, 0, P->dots - L.u0))
			return L.irq_at = cart_step_seen(w.last);
	}
	if (L.mmc5) {
		int line = (L.lines_seen | 1) / 2 + (int)left - 1;

		return L.irq_at = line < 240 ? cart_step_seen(dot_at(line, 87) + 1) : NEVER;
	}
	if (P->ctrl & 0x20 && L.phase == IDLE && P->oam_at >> 3 != P->found_at) {	/* begin_lines() will change sprites */
		unsigned to = P->found_at;
		uint8_t sprites[8], found = P->found[to];

		memcpy(sprites, P->oam + 8 * to, 8);
		damage(P, 1);
		find_slots();
		memcpy(P->oam + 8 * to, sprites, 8);
		P->found[to] = found;
		found_steps = walk_to_end(&w, v);
		slots_known = 0;
	} else {
		if (!(slots_known & 1) && P->ctrl & 0x20)
			find_slots();
		found_steps = walk_to_end(&w, v);
	}
	return L.irq_at = found_steps ? cart_step_seen(w.last) : NEVER;
}
static COLD int32_t irq_again(void)
{
	unsigned left = cart_steps_left();

	L.irq_check = 0;
	if (!left && L.a12 | L.latches) {			/* not before somebody writes to the board; those with latches have none */
		L.irq_known = 1;
		L.irq_tail = L.irq_left = 0;
		return L.irq_at = NEVER;
	}
	if (L.phase == LINES && nes_vrd_new) {
		banks_changed();
		left = cart_steps_left();
	}
	return L.irq_known && L.irq_left == left ? L.irq_at : find_irq(left);
}
int32_t ppu_irq_at(void) { return OFTEN(L.irq_known && !L.irq_check) ? L.irq_at : irq_again(); }

void ppu_sprites(const uint8_t *from, int32_t clock)
{
	int32_t last = clock + 2 * 255;

	if (clock < L.from || last >= L.end || last >= L.oam_end || P->oam_at || (uintptr_t)from & 3) {
		for (unsigned i = 0; i < 256; i++)
			ppu_write(4, from[i], clock + 2 * (int32_t)i);
		return;
	}
	if (SELDOM(L.needs))
		draw();
	for (unsigned i = 0; i < 64; i += 4) {
		const word_t *a = (const word_t *)from + i;
		word_t *b = (word_t *)P->oam + i;
		uint32_t w = a[0], x = a[1], y = a[2], z = a[3];

		b[0] = w & 0xffe3ffff;					/* 14.2 */
		b[1] = x & 0xffe3ffff;
		b[2] = y & 0xffe3ffff;
		b[3] = z & 0xffe3ffff;
	}
	refresh(from[255]);
	slots_known = 0;
	other_sprites();
}
