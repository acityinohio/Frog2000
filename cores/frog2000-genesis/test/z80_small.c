/* SPDX-License-Identifier: MIT
 *
 * z80_small.c [ROUNDS [SEED [LIST.bin...]]]: the Z80 of the small machines in assembly (../z80_small.py) beside the one
 * in C (../z80.h).
 *
 * Both run from the same state up to the same clock, with the real ../sms.c, ../vdp4.c and ../cart.c around them.  Then
 * all of md must be the same: registers, clocks, all memory, the picture chip, the board of the cartridge; and each
 * call to the sound chip with its value and its clock.  The C side asks vdp4_to() behind every instruction, as
 * sms_frame() does without the assembly, so vdp4_stop(), vdp4_quiet() and vdp4_draws() are tried, too.  The painter is
 * a stand-in that only knows the flags of the sprites, and what it was told about the video memory has to be the same.
 *
 * - instructions: each operation byte behind each prefix, with random registers that often point to where something
 *   ends or begins, on every board, for one to some instructions
 * - blocks: LDIR, OTIR, CPIR, INIR and their kind in full length, and rows of them
 * - looks: a waiting loop, and somewhere in it something comes
 * - corners: what these and the next ones seldom bring together
 * - programs: random ones, with waiting loops, ports, bank switches, interrupts, for up to a picture at a time.
 *   Between two turns the test changes what the chips know
 * - lists: those of SingleStepTests/z80 as z80.py converts them (z80.c compares z80.h with them).  They have 64 KiB of
 *   plain memory: here the cartridge is that, and C000 to DFFF is there twice, so cases that use both are left out.
 *   They are compared with the list itself, those that read a port only with the C side.
 *
 * The assembly is built with COUNT=1 for this: it counts at each of its labels.  A label that nobody came to is a
 * mistake of the test, and is reported as one.  z80_small.sh builds and runs it, z80_small_mutants.txt has mistakes
 * that it must find.  No source of an emulator was read for it.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#undef FAST_PICTURE
#define FAST_PICTURE
#include "../md.h"

/* the cartridge: the real one, or for the lists 48 KiB of plain memory */
#define cart_sms_read real_read
#define cart_sms_write real_write
#define cart_sms_window real_window
#define cart_sms_first real_first
uint8_t real_read(uint16_t a);
void real_write(uint16_t a, uint8_t v);
const uint8_t *real_window(unsigned window), *real_first(void);
#include "../cart.c"
#undef cart_sms_read
#undef cart_sms_write
#undef cart_sms_window
#undef cart_sms_first
static uint8_t flat[0xc000], flat_before[0xc000], flat_fast[0xc000];
static int is_flat;
uint8_t cart_sms_read(uint16_t a) { return !is_flat ? real_read(a) : a < 0xc000 ? flat[a] : 0xff; }
void cart_sms_write(uint16_t a, uint8_t v)
{
	if (!is_flat)
		real_write(a, v);
	else if (a < 0xc000)
		flat[a] = v;
}
const uint8_t *cart_sms_window(unsigned w) { return is_flat ? flat + w * 0x2000 : real_window(w); }
const uint8_t *cart_sms_first(void) { return is_flat ? flat : real_first(); }

#include "../vdp4.c"
static uint32_t turn;				/* the assembly has to come back here, as if something happened */
static uint32_t limited_stop(void)
{
	const uint32_t stop = vdp4_stop();

	return md_past(stop, turn) ? turn : stop;
}
#define vdp4_stop limited_stop
#include "../sms.c"
#undef vdp4_stop

md_t md;
uint16_t md_width, md_lines;
uint8_t md_blind;
void (*md_trace)(void);

/* ---------------------------------------------------------------- chance */

static uint32_t seed = 1;
static uint32_t rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed * 0x9e3779b1u >> 3;
}
static unsigned below(unsigned n) { return rnd() % n; }
static int one_in(unsigned n) { return rnd() % n == 0; }

/* ---------------------------------------------------------------- the stand-ins */

typedef struct { uint32_t v, clock; } call_t;
#define CALLS 8192
static call_t call[2][CALLS];
static unsigned calls[2], who;
void sound_psg(uint8_t v, uint32_t now)
{
	if (calls[who] < CALLS)
		call[who][calls[who]] = (call_t){ v, now };
	calls[who]++;
}
void sound_to(uint32_t clock) { (void)clock; }
void sound_power(void) {}
/* The painter.  A few lines have something about sprites: that is in VRAM from 3F00 on.  As the real one it keeps what
 * it found there, and wants to hear of each byte that changes (SEEN) */
struct painter4_due painter4_due;
enum { TABLE = 0x3f00 };
static uint8_t found[LINES_MOST];
static int kept;
static void forget(void)
{
	kept = 0;
	painter4_due.part[TABLE >> 5] &= (uint8_t)~SEEN;
	painter4_due.part[(TABLE >> 5) + 1] &= (uint8_t)~SEEN;
}
static void look(void)
{
	if (kept)
		return;
	for (unsigned y = 0; y < LINES_MOST; y++) {
		const uint8_t v = ((uint8_t *)md.vram)[TABLE + (y & 63)];

		found[y] = v < 4 ? 0x20 : v < 8 ? 0x40 | (v & 3) : v == 9 ? 0x60 : 0;
	}
	kept = 1;
	painter4_due.part[TABLE >> 5] |= SEEN;
	painter4_due.part[(TABLE >> 5) + 1] |= SEEN;
}
void painter4_flags_to(void)
{
	vdp_t *v = &md.vdp;
	unsigned y = painter4_due.flags_to;

	painter4_due.flags_to = painter4_due.to;
	if (!(v->reg[1] & 0x40))
		return;
	look();
	for (; y < painter4_due.to; y++) {
		if (y == v->line) {
			v->flags = found[y];
			return;
		}
		v->hit |= found[y] & 0x20;
		if (!v->vint && !v->over)
			v->over = found[y] & 0x5f;
	}
}
unsigned painter4_next(unsigned y)
{
	if (!(md.vdp.reg[1] & 0x40))
		return md.vdp.lines;
	look();
	while (y < md.vdp.lines && !found[y])
		y++;
	return y;
}
void painter4_begin(unsigned y) { painter4_due.from = painter4_due.to = painter4_due.flags_to = (uint16_t)y; }
void painter4_finish(void)
{
	painter4_flags();
	painter4_due.from = painter4_due.to;
}
void painter4_vram_waits(unsigned at)
{
	painter4_finish();
	if (painter4_due.part[at >> 5] & SEEN)
		forget();
}
void painter4_register(unsigned r, uint8_t value) { (void)r, (void)value, painter4_finish(); }
void painter4_colour(unsigned i, uint16_t value) { (void)i, (void)value, painter4_finish(); }
void painter4_loaded(void) { forget(), painter4_begin(LINES_MOST + 1); }

/* ---------------------------------------------------------------- both, from the same state */

#define AT(x) offsetof(md_t, x)
static const struct { size_t from, size; } part[] = {		/* what the small machines have */
	{ AT(vram), 0x4000 }, { AT(zram), AT(fm) - AT(zram) }, { AT(sram), 0x8000 }
};
typedef struct { uint8_t part[3][0x8000]; struct painter4_due due; } world_t;
static world_t before, fast;
static unsigned long slices, wrong, steps, turns;
static char doing[200];

static unsigned parts(void) { return cart.sram_size ? 3 : 2; }
static void keep(world_t *w)
{
	for (unsigned i = 0; i < parts(); i++)
		memcpy(w->part[i], (uint8_t *)&md + part[i].from, part[i].size);
	w->due = painter4_due;
}
static void back(const world_t *w)
{
	for (unsigned i = 0; i < parts(); i++)
		memcpy((uint8_t *)&md + part[i].from, w->part[i], part[i].size);
	painter4_due = w->due;
}
static void late(int which)
{
	signal(SIGSEGV, SIG_DFL);
	printf("WRONG: %s: it %s.  Clock %u, PC %04x, code:", doing,
	       which == SIGALRM ? "does not come back" : "gets lost", (unsigned)md.clock, md.z80.pc);
	for (unsigned i = 0; i < 12; i++)
		printf(" %02x", bus_read((uint16_t)(md.z80.pc + i), 0));
	printf("\n");
	exit(1);
}
static void print(const char *name, const md_t *m)
{
	const z80_t *c = &m->z80;

	printf("  %-8s PC %04x SP %04x AF %04x BC %04x DE %04x HL %04x IX %04x IY %04x WZ %04x", name, c->pc, c->sp, c->af,
	       c->bc, c->de, c->hl, c->ix, c->iy, c->wz);
	printf(" AF' %04x BC' %04x DE' %04x HL' %04x\n", c->af2, c->bc2, c->de2, c->hl2);
	printf("           I %02x R %02x IFF %x%x IM %x halted %x ei %x ldair %x", c->i, c->r, c->iff1, c->iff2, c->im,
	       c->halted, c->ei, c->ldair);
	printf(" q %02x nmi %x prefix %02x clock %u; line %u hint %x vint %x status %02x %02x %02x registers %02x %02x\n", c->q,
	       c->nmi, c->prefix, (unsigned)m->clock, m->vdp.line, m->vdp.hint, m->vdp.vint, m->vdp.hit, m->vdp.over,
	       m->vdp.flags, m->vdp.reg[0], m->vdp.reg[1]);
}
/* the Z80 for so long, by both; or up to the end of the picture.  1 if they agree.  Afterwards md is as the one in C
 * has it */
static int slice(uint32_t clocks)
{
	static md_t f;
	const uint32_t start = md.clock;
	const char *what = NULL;
	unsigned pages = 0, where = 0;
	uint8_t code[12];

	turn = start + clocks;
	md.z80.lastq = 0;
	md.vdp.frame_done = 0;
	forget();
	keep(&before);
	if (is_flat)
		memcpy(flat_before, flat, sizeof flat);
	for (unsigned i = 0; i < 12; i++)
		code[i] = bus_read((uint16_t)(md.z80.pc + i), 0);
	calls[0] = calls[1] = 0;
	who = 0;
	alarm(20);
	small.there &= !one_in(4);
	z80_small_begin();
	do {
		const uint32_t now = md.clock;

		z80_small_run();
		if (md.clock == now) {
			printf("WRONG: %s: it stands still\n", doing);
			print("there", &md);
			exit(1);
		}
		vdp4_to(md.clock);
		turns++;
	} while (!md.vdp.frame_done && !md_past(md.clock, turn));
	for (unsigned k = 0; k < PIECES && !md.board.mirrored; k++)
		pages += *(uint8_t *)(uintptr_t)(small.map[k] + k * 1024 + 77) != bus_read((uint16_t)(k * 1024 + 77), 0);
	md.z80_int = 0;
	md.z80.lastq = 0;
	painter4_flags();
	forget();
	keep(&fast);
	if (is_flat) {
		memcpy(flat_fast, flat, sizeof flat);
		memcpy(flat, flat_before, sizeof flat);
	}
	turn = md.clock;
	back(&before);
	who = 1;
	do {
		z80_step(&md.z80);
		vdp4_to(md.clock);
		steps++;
	} while (!md_past(md.clock, turn));
	md.z80_int = 0;
	md.z80.lastq = 0;
	painter4_flags();
	forget();
	slices++;
	for (unsigned i = 0; i < parts() && !what; i++)
		if (memcmp(fast.part[i], (uint8_t *)&md + part[i].from, part[i].size)) {
			what = i == 0 ? "video memory" : i == 1 ? "md" : "the cartridge's memory";
			while (fast.part[i][where] == ((uint8_t *)&md + part[i].from)[where])
				where++;
		}
	if (!what && memcmp(&painter4_due, &fast.due, sizeof painter4_due))
		what = "what the painter knows";
	if (!what && is_flat && memcmp(flat, flat_fast, sizeof flat))
		what = "the plain memory";
	if (!what && (calls[0] != calls[1] || memcmp(call[0], call[1], (calls[0] < CALLS ? calls[0] : CALLS) * sizeof(call_t))))
		what = "the calls of the sound chip";
	if (!what && pages)
		what = "the pages";
	if (!what)
		return 1;
	if (wrong++ < 8) {
		printf("WRONG: %s: %s", doing, what);
		if (!strcmp(what, "md"))
			printf(" at zram + %x", where);
		printf(" (%x).  Board %u, size %x, pages %x %x %x %x %x %x, %u clocks\n", where, cart.board, (unsigned)cart.size,
		       md.board.page[0], md.board.page[1], md.board.page[2], md.board.page[3], md.board.page[4],
		       md.board.page[5], (unsigned)clocks);
		memcpy((uint8_t *)&f + part[1].from, before.part[1], part[1].size);
		print("from", &f);
		memcpy((uint8_t *)&f + part[1].from, fast.part[1], part[1].size);
		print("assembly", &f);
		print("C", &md);
		printf("  code:");
		for (unsigned i = 0; i < 12; i++)
			printf(" %02x", code[i]);
		printf("\n");
		for (unsigned i = 0; i < CALLS && i < calls[0]; i++)
			if (memcmp(&call[0][i], &call[1][i], sizeof(call_t))) {
				printf("  call %u of %u and %u: %x at %u, not %x at %u\n", i, calls[0], calls[1], call[0][i].v,
				       (unsigned)call[0][i].clock, call[1][i].v, (unsigned)call[1][i].clock);
				break;
			}
	}
	return 0;
}

/* ---------------------------------------------------------------- random states */

static uint8_t room[0x180000] __attribute__((aligned(16)));

static uint8_t *cell_of(unsigned a)		/* where the address is now; NULL: not as a plain byte */
{
	a &= 0xffff;
	if (a >= 0xc000)
		return &md.zram[a & 0x1fff];
	if (a < 0x400)
		return (uint8_t *)(uintptr_t)cart_sms_first() + a;
	return cart_sms_window(a >> 13) ? (uint8_t *)(uintptr_t)cart_sms_window(a >> 13) + (a & 0x1fff) : NULL;
}
static void poke(unsigned a, unsigned v)
{
	uint8_t *p = cell_of(a);

	if (p)
		*p = (uint8_t)v;
}
static void pages(void)
{
	const unsigned most = cart.size / 0x2000, first = below(most);

	for (unsigned w = 0; w < 6; w++)		/* often one behind the other */
		md.board.page[w] = (uint16_t)(one_in(3) ? below(one_in(4) ? 0x200 : most) : first + w);
	if (one_in(2))
		for (unsigned w = 0; w < 6; w++)
			md.board.page[w] = (uint16_t)w;
	md.board.bank[0] = cart.board == SEGA && one_in(2) ? (uint8_t)rnd() : 0;
	md.board.bank[1] = cart.board == CODEMASTERS && one_in(2) ? (uint8_t)rnd() : 0;
	md.board.mirrored = cart.board == JANGGUN && one_in(20) ? (uint8_t)below(4) : 0;
}
static void machine(void)
{
	static const uint32_t size[] = { 0x2000, 0x8000, 0xc000, 0x20000, 0x40000, 0x80000, 0xa0000 };

	small.there = 0;				/* as in sms_power() */
	memset(&cart, 0, sizeof cart);
	cart.machine = one_in(2) ? MASTER_SYSTEM : GAME_GEAR;
	cart.pal = one_in(4);
	cart.overseas = !one_in(4);
	cart.board = (uint8_t)(one_in(2) ? SEGA : below(7));
	lay_out((uint16_t *)(void *)room, size[below(7)], 0x2000);
	cart.sram_size = cart.board == CODEMASTERS ? 0x2000 : cart.board == SEGA && one_in(2) ? 0x8000 : 0;
	md.ports[7] = (uint8_t)rnd();
	md.ports[0] = (uint8_t)rnd();
	md.pressed[0] = (uint16_t)rnd();
	pages();
	for (unsigned i = 0; i < 64; i++)
		((uint8_t *)md.vram)[0x3f00 + i] = one_in(40) ? (uint8_t)below(12) : 0xff;
}
static unsigned port(void)
{
	static const uint8_t some[] = { 0xbe, 0xbf, 0x7e, 0x7f, 0xdc, 0xdd, 0x3f, 0x06, 0x3e, 0x00 };

	return one_in(5) ? below(256) : some[below(one_in(2) ? 4 : sizeof some)];
}
static unsigned address(void)
{
	unsigned k = below(100);

	if (k < 45)
		return 0xd000 + below(64);
	if (k < 55)
		return 0xc000 + below(0x2000);
	if (k < 62)
		return 0xdffc + below(8);
	if (k < 68)
		return (0xfff8 + below(12)) & 0xffff;		/* the registers of the mapper */
	if (k < 72)
		return 0xe000 + below(0x1ff0);
	if (k < 75)
		return 0xbffc + below(8);
	if (k < 82)
		return 0x8000 + below(0x4000);
	if (k < 84)
		return 0xa000;
	if (k < 92)
		return (below(64) * 0x400 - 4 + below(8)) & 0xffff;	/* where a piece ends */
	return below(0x10000);
}
/* what the picture chip can be like: any line of any picture */
static void chip(void)
{
	vdp_t *v = &md.vdp;
	unsigned now = below(one_in(4) ? 300 : MCLK_LINE);

	v->lines = one_in(3) ? 224 : one_in(3) ? 240 : 192;
	v->line = (uint16_t)(one_in(3) ? v->lines - 2u + below(5) : one_in(4) ? below(3) : below(all_lines()));
	if (one_in(8))
		v->line = (uint16_t)(all_lines() - 1);
	v->line_at = md.clock - now;
	v->event = v->line < v->lines && now < LEFT_EDGE ? AT_LEFT_EDGE : AT_START;
	v->next = v->line_at + (v->event == AT_START ? MCLK_LINE : LEFT_EDGE);
	v->hint = one_in(4);
	v->vint = one_in(4);
	v->lines_left = (uint8_t)(one_in(2) ? below(4) : rnd());
	v->hit = one_in(8) ? 0x20 : 0;
	v->over = one_in(8) ? 0x45 : 0;
	v->flags = v->line < v->lines && v->event == AT_START && one_in(8) ? 0x20 : 0;
	v->reg[0] = (uint8_t)(one_in(2) ? 0x04 | (rnd() & 0x12) : rnd());
	v->reg[1] = (uint8_t)(one_in(2) ? 0x40 | (rnd() & 0x30) : rnd());
	v->reg[10] = (uint8_t)(one_in(2) ? below(6) : rnd());
	v->reg[8] = (uint8_t)rnd();
	v->addr = rnd() & 0x3fff;
	v->code = below(4);
	v->half = one_in(4);
	v->ahead = (uint8_t)rnd();
	v->hv = (uint8_t)rnd();
	painter4_begin(v->line < v->lines ? v->line : v->lines);	/* lines wait, or not */
	painter4_due.from = (uint16_t)(one_in(2) && painter4_due.to ? below(painter4_due.to) : painter4_due.to);
	for (unsigned i = 0; i < 64; i++)
		painter4_due.part[below(512)] = (uint8_t)(below(16) & (one_in(8) ? 15 : ~SEEN));
}
static void events(void)
{
	if (one_in(3))
		chip();
	if (one_in(3)) {				/* a look for a loop is due */
		small.next = md.clock + below(one_in(2) ? 1 : 3000);
		small.wait = 1 + below(2000);
	}
}
static void registers(void)
{
	z80_t *c = &md.z80;

	memset(c, 0, sizeof *c);
	c->af = (uint16_t)rnd();
	c->bc = (uint16_t)(one_in(4) ? below(0x300) : one_in(2) ? below(256) << 8 | port() : address());
	c->de = (uint16_t)address();
	c->hl = (uint16_t)address();
	c->ix = (uint16_t)(address() + below(3) - 1);
	c->iy = (uint16_t)address();
	c->af2 = (uint16_t)rnd();
	c->bc2 = (uint16_t)rnd();
	c->de2 = (uint16_t)address();
	c->hl2 = (uint16_t)address();
	c->sp = (uint16_t)(one_in(4) ? address() : 0xdf00 + below(0xf0));
	c->wz = (uint16_t)rnd();
	c->i = (uint8_t)rnd();
	c->r = (uint8_t)rnd();
	c->iff1 = (uint8_t)below(2);
	c->iff2 = one_in(4) ? (uint8_t)below(2) : c->iff1;
	c->im = (uint8_t)(one_in(3) ? below(3) : 1);
	c->ei = one_in(8);
	c->ldair = one_in(8);
	c->q = one_in(2) ? c->f : one_in(20) ? (uint8_t)rnd() : 0;
	c->nmi = one_in(200);
	c->halted = one_in(200);
	c->prefix = one_in(200) ? 0xdd : 0;
}
static unsigned place_for_code(void)
{
	return one_in(3) ? 0xc000 + below(0x1f00) : one_in(4) ? below(64) * 0x400 - 12 + below(16) : one_in(16) ? address() :
	       below(0xbf00);
}

/* ---------------------------------------------------------------- instructions */

static unsigned at;				/* where the next byte goes */
static void put(unsigned v) { poke(at++, v); }
static void put2(unsigned v) { put(v); put(v >> 8); }

static void instructions(unsigned rounds)
{
	static const uint8_t prefix[5] = { 0, 0xcb, 0xed, 0xdd, 0xfd };
	static const char *const name[7] = { "", "CB", "ED", "DD", "FD", "DD CB d", "FD CB d" };

	for (unsigned k = 0; k < 7; k++)		/* the last two: DD CB and FD CB */
		for (unsigned op = 0; op < 256; op++)
			for (unsigned r = 0; r < rounds; r++) {
				if (one_in(8))
					machine();
				registers();
				chip();
				events();
				for (unsigned i = 0; i < 8; i++)
					md.zram[below(0x2000)] = (uint8_t)rnd();
				at = place_for_code() & 0xffff;
				md.z80.pc = (uint16_t)at;
				if (one_in(4))
					put(0x80 + below(0x40));	/* writes F */
				else if (one_in(4))
					put(0x40 + below(8));		/* does not */
				if (k)
					put(k < 5 ? prefix[k] : k == 5 ? 0xdd : 0xfd);
				if (k >= 5) {
					put(0xcb);
					put(rnd());
				}
				put(op);
				if (!k && (op == 0xdb || op == 0xd3))
					put(port());
				if (one_in(3))				/* its number: a likely address */
					put2(address());
				if (one_in(3))
					put(one_in(2) ? 0x37 : 0x3f);
				snprintf(doing, sizeof doing, "instruction %s %02x", name[k], op);
				for (unsigned n = 1 + below(2); n--;)
					slice(1 + (one_in(2) ? 0 : below(700)));
			}
}

/* ---------------------------------------------------------------- blocks and rows */

static void blocks(unsigned rounds)
{
	for (unsigned r = 0; r < rounds; r++) {
		unsigned op = 0xa0 | (one_in(4) ? below(32) : 0x10 | below(4) | below(4) / 3 << 3);

		if (one_in(4))
			machine();
		registers();
		chip();
		events();
		snprintf(doing, sizeof doing, "block ED %02x", op);
		if (one_in(3))
			md.z80.hl = (uint16_t)below(0xffff);
		if (one_in(3))
			md.z80.de = (uint16_t)(one_in(3) ? md.z80.hl + 1u : 0xc000 + below(0x2000));
		md.z80.bc = (uint16_t)(one_in(3) ? rnd() : one_in(2) ? below(40) : below(0x900));
		if (op & 2)
			md.z80.c = (uint8_t)(one_in(2) ? 0xbe : port());
		if (one_in(2)) {
			md.vdp.half = 0;
			md.vdp.code = one_in(4) ? 3 : 1;
		}
		at = place_for_code() & 0xffff;
		md.z80.pc = (uint16_t)at;
		if (op & 0x10) {
			put(0xed), put(op);
			for (unsigned i = 0; i < 4; i++)
				put(one_in(2) ? 0x37 : 0x80 + below(64));
		} else {				/* a row */
			for (unsigned i = below(60); i--;)
				put(0xed), put(op);
		}
		if (one_in(3))				/* IFF1 is off: nothing comes in between */
			md.z80.iff1 = 0;
		for (unsigned n = 1 + below(4); n--;)
			if (!slice(1 + below(one_in(3) ? 400000 : 30000)))
				break;
	}
	/* a thousand instructions of one byte and 4 clocks, and then one of two bytes: as many fetches as can be
	 * counted */
	for (unsigned r = 0; r < rounds / 4; r++) {
		static const uint8_t one[] = { 0x00, 0x3c, 0x04, 0x0d, 0x47, 0x78, 0x80, 0xa9, 0x2f, 0x37, 0x3f, 0x07, 0xeb, 0xd9 };
		static const uint8_t two[][2] = { { 0xcb, 0x00 }, { 0xcb, 0xc1 }, { 0xed, 0x44 }, { 0xdd, 0x7c } };
		const unsigned pc = one_in(2) ? below(0xa000) : 0xc000 + below(0x1000), plain = one_in(2);

		snprintf(doing, sizeof doing, "row %u", r);
		if (one_in(4))
			machine();
		registers();
		chip();
		md.z80.iff1 = 0;
		at = pc;
		for (unsigned i = 0; i < 1100 + below(3000); i++)
			put(plain ? 0 : one[below(sizeof one)]);
		at = pc + (one_in(4) ? below(1100) : 1016 + below(10));
		for (unsigned i = 1 + below(3); i--;) {
			const unsigned k = below(4);

			put(two[k][0]), put(two[k][1]);
		}
		md.z80.pc = (uint16_t)pc;
		small.next = md.clock + 0x18000;
		slice(one_in(4) ? 1 + below(70000) : 61280 + below(200));
	}
}

/* ---------------------------------------------------------------- programs */

static unsigned start[512], starts;		/* where instructions begin */
static unsigned base;
static unsigned somewhere(void) { return starts ? start[below(starts)] : base; }
static unsigned cell(void) { return one_in(12) ? address() : 0xd000 + below(24); }	/* few: they are read again */
static const uint8_t cond[4] = { 0x00, 0x08, 0x10, 0x18 };

/* one instruction or two that a waiting loop could have; quiet: nothing that ends the look for one */
static void harmless(int quiet)
{
	static const uint8_t one[] = {
		0x00, 0xb7, 0xa7, 0x07, 0x0f, 0x17, 0x1f, 0x2f, 0x37, 0x3f, 0x08, 0xeb, 0x7f, 0xfb, 0xf3, 0xaf, 0x27
	};
	static const uint8_t bits[] = {
		0x42, 0x43, 0x44, 0x4a, 0x52, 0x57, 0x5a, 0x62, 0x6a, 0x72, 0x7a, 0x46, 0x56, 0x5e, 0x47
	};

	switch (below(quiet ? 20 : 28)) {
	case 0: put(one[below(sizeof one)]); break;
	case 1: put(0x3a); put2(cell()); break;
	case 2: put(0x7e); break;
	case 3: put(0xe6); put(rnd()); break;
	case 4: put(0xfe); put(rnd()); break;
	case 5: put(0x80 + below(64)); break;
	case 6: put(0xcb); put(0x40 + below(64)); break;
	case 7: put(0x21); put2(cell()); break;
	case 8: put(0x3e + 8 * below(2)); put(rnd()); break;
	case 9: put(0x32); put2(0xd000 + below(24)); break;
	case 10: put(0xc5 + 16 * below(4)); put(0xc1 + 16 * below(4)); break;	/* PUSH POP */
	case 11: put(one_in(2) ? 0xdd : 0xfd); put(0x7e); put(below(16)); break;
	case 12: put(0xdd); put(0xcb); put(below(8)); put(0x46 + 8 * below(8)); break;
	case 13: put(0xed); put(bits[below(sizeof bits)]); break;
	case 14: put(0x06); put(1 + below(one_in(8) ? 255 : 20)); put(0x10); put(0xfe); break;	/* a delay */
	case 15: put(0xd9); put(0xd9); break;
	case 16: put(0x20 + cond[below(4)]); put(0); break;			/* a jump to what follows */
	case 17: put(0xdd); put(0x21); put2(cell()); break;
	case 18: put(0xdb); put(0xbf); break;					/* the status */
	case 19: put(0x22); put2(0xd000 + below(24)); break;
	case 20: put(0x77); break;
	case 21: put(0x34 + below(2)); break;
	case 22: put(0xed); put(one_in(2) ? 0x5f : 0x4f); break;
	case 23: put(0x03 + 8 * below(8)); break;
	case 24: put(0xcb); put(rnd()); break;
	case 25: put(0xdb); put(0x7e); break;					/* the line counter */
	case 26: put(0xdb); put(port()); break;
	default: put(0xe3); break;
	}
}
static void waiting(void)
{
	unsigned loop = at, n = below(one_in(3) ? 30 : 5), quiet = !one_in(5);

	if (one_in(6)) {		/* to itself */
		put(0x18), put(0xfe);
		return;
	}
	if (one_in(5)) {		/* for a line */
		put(0xdb), put(0x7e);
		put(0xfe), put(one_in(2) ? below(256) : 0xc0 + below(4));
		put(0x20 + cond[below(4)]), put(loop - (at + 1));
		return;
	}
	if (one_in(4)) {		/* for the picture's end, without an interrupt */
		put(0xdb), put(one_in(4) ? 0x81 | (rnd() & 0x3e) : 0xbf);
		if (one_in(2))
			put(0xe6), put(one_in(2) ? 0x80 : 0x20 << below(3));
		else
			put(one_in(2) ? 0x07 : 0xb7);
		put(0x20 + cond[below(4)]), put(loop - (at + 1));
		return;
	}
	if (one_in(3)) {		/* the usual ones: a byte that the interrupt changes */
		put(0x3a);
		put2(0xd000 + below(24));
		put(one_in(2) ? 0xb7 : 0xa7);
	} else {
		while (n--)
			harmless((int)quiet);
	}
	if (at - loop < 110 && !one_in(3)) {
		put(one_in(2) ? 0x18 : 0x20 + cond[below(4)]);
		put(loop - (at + 1));
	} else {
		put(one_in(2) ? 0xc3 : 0xc2 + 8 * below(8));
		put2(loop);
	}
}
static void handler(void)		/* what an interrupt does */
{
	static const uint8_t way[][12] = {
		{ 0xf5, 0xdb, 0xbf, 0x3a, 0x05, 0xd0, 0x3c, 0x32, 0x05, 0xd0, 0xf1, 0xfb },	/* goes on behind them: RET */
		{ 0xf5, 0xdb, 0xbf, 0xf1, 0xfb, 0xed, 0x4d, 0, 0, 0, 0, 0 },
		{ 0x08, 0xdb, 0xbf, 0x32, 0x06, 0xd0, 0x08, 0xfb, 0xc9, 0, 0, 0 },
		{ 0xf5, 0x3e, 0x01, 0x32, 0x07, 0xd0, 0xdb, 0xbf, 0xf1, 0xfb, 0xc9, 0 },
		{ 0xfb, 0xc9, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 },	/* it does not ask for the status: once more */
	};
	const unsigned k = one_in(12) ? 4 : below(4);

	at = 0x38;
	for (unsigned i = 0; i < 12; i++)
		put(way[k][i]);
	put(0xc9);
	for (unsigned i = 0; i < 0x38; i += 8) {
		static const uint8_t restart[3][8] = {
			{ 0xf5, 0x3a, 0x05, 0xd0, 0x3c, 0xf1, 0xfb, 0xc9 }, { 0x08, 0xfb, 0x08, 0xed, 0x4d }, { 0xfb, 0xc9 }
		};

		at = i;
		for (unsigned n = 0, w = below(3); n < 8; n++)
			put(restart[w][n]);
	}
	at = 0x66;
	put(0xed), put(0x45);
}
static void program(void)
{
	unsigned end;

	machine();
	for (unsigned i = 0; i < 0x2000; i++)
		md.zram[i] = one_in(3) ? 0 : (uint8_t)rnd();
	handler();
	starts = 0;
	base = one_in(3) ? 0xc000 + below(0x800) : one_in(3) ? below(44) * 0x400 + 0x200 + below(0x200) : 0x80 + below(0x6000);
	at = base;
	end = base + 0x100 + below(0x500);
	while (at < end && starts < 500) {
		unsigned k = below(100);

		start[starts++] = at;
		if (k < 12) {
			waiting();
		} else if (k < 38) {
			harmless(0);
		} else if (k < 44) {
			unsigned pair = 16 * below(3);

			put(0x01 + pair);
			if (one_in(4)) {		/* it goes over the end, and a sum shows it */
				put2(0u - below(2));
				put(0x03 + pair + 8 * below(2));
				put(0x09 + 16 * below(3));
			} else {
				put2(address());
			}
		} else if (k < 47) {
			put(0x31);
			put2(0xdf00 + below(0xf0));
		} else if (k < 51) {
			put(0xcd);
			put2(somewhere());
		} else if (k < 53) {
			put(0xc4 + 8 * below(8));
			put2(somewhere());
		} else if (k < 56) {
			put(one_in(2) ? 0xc9 : 0xc0 + 8 * below(8));
		} else if (k < 59) {
			put(0xc2 + 8 * below(8));
			put2(somewhere());
		} else if (k < 61) {
			put(0x32);
			put2(address());
		} else if (k < 63) {		/* another page, where the program does not lie, or right under it */
			put(0x3e), put(one_in(4) ? rnd() : below(16));
			put(0x32), put2(cart.board == CODEMASTERS ? below(3) << 14 : cart.board == KOREAN ? 0xa000 :
					cart.board == JANGGUN ? (one_in(2) ? 0xfffe + below(2) : 0x4000 + 0x2000 * below(4)) :
					cart.board >= MSX ? below(4) : 0xfffc + below(4));
		} else if (k < 65) {		/* a register of the picture chip */
			unsigned r = one_in(2) ? below(2) : below(11);

			if (one_in(3))
				put(0xf3);
			put(0x3e), put(r == 10 ? below(8) : rnd()), put(0xd3), put(0xbf);
			put(0x3e), put(0x80 | r), put(0xd3), put(0xbf);
			if (one_in(3))
				put(0xfb);
		} else if (k < 67) {		/* bytes for the video memory or the colours */
			put(0x3e), put(rnd()), put(0xd3), put(0xbf);
			put(0x3e), put(0x40 | (one_in(4) ? 0xc0 : 0) | (one_in(4) ? 0x3f : below(64))), put(0xd3), put(0xbf);
			for (unsigned i = below(8); i--;) {
				if (one_in(2))
					put(0xd3), put(0xbe);
				else if (one_in(2))
					put(0x0e), put(0xbe), put(0xed), put(0xa3);
				else if (one_in(2))
					put(0x0e), put(0xbe), put(0xed), put(0x41 + 8 * below(8));
				else
					put(0x3e), put(rnd());
			}
		} else if (k < 69) {		/* LDIR and its like */
			put(0x01);
			put2(one_in(2) ? 1 + below(40) : port() | below(40) << 8);
			put(0xed);
			put(0xa0 | below(4) << 3 | below(4));
		} else if (k < 71) {
			put(one_in(2) ? 0xdd : 0xfd);
			put(rnd());
			put(below(16));
		} else if (k < 72) {
			put(0xed);
			put(rnd());
		} else if (k < 73) {
			put(0xfb), put(0x76);
		} else if (k < 74) {
			put(0xc7 + 8 * below(8));
		} else if (k < 75) {
			put(rnd());
			put(rnd());
		} else if (k < 77) {
			put(0xd3), put(port());
		} else {
			unsigned op = rnd() & 0xff;	/* anything of one byte */

			while (op == 0x76 || op == 0xdd || op == 0xfd || op == 0xed || op == 0xcb ||	/* HALT, prefixes, */
			       (op & 0xc7) == 0xc4 || (op & 0xc7) == 0xc0 || op == 0xc9 || op == 0xe9)	/* CALL, RET, JP (HL) */
				op = rnd() & 0xff;
			put(op);
		}
	}
	put(0xc3);
	put2(base);
}
static void looks(unsigned rounds)
{
	for (unsigned r = 0; r < rounds; r++) {
		const unsigned from = seed;
		unsigned pc;

		snprintf(doing, sizeof doing, "look %u (seed %u)", r, from);
		if (one_in(4))
			machine();
		pc = one_in(3) ? 0xc000 + below(0x1000) : one_in(3) ? below(47) * 0x400 + 0x380 : 0x80 + below(0xbf00);
		handler();
		for (unsigned i = 0; i < 24; i++)
			md.zram[0x1000 + i] = one_in(2) ? 0 : (uint8_t)rnd();
		at = pc;
		waiting();
		put(0x0c), put(0x18), put(pc - (at + 1));	/* INC C, and again */
		registers();
		chip();
		md.z80.pc = (uint16_t)pc;
		md.z80.sp = 0xdf80;
		for (unsigned n = 0; n < 5; n++) {
			if (!slice(1 + below(2000)))
				break;
			if (one_in(3))
				chip();
			small.next = md.clock;
			if (!slice(21000 + below(one_in(3) ? 900000 : 200000)))
				break;
		}
	}
}
static void programs(unsigned rounds)
{
	for (unsigned r = 0; r < rounds; r++) {
		const uint32_t from = seed;

		program();
		registers();
		chip();
		md.z80.pc = (uint16_t)somewhere();
		for (unsigned n = 0; n < 24; n++) {
			const unsigned far = below(20);

			snprintf(doing, sizeof doing, "program %u (seed %u), turn %u", r, (unsigned)from, n);
			events();
			for (unsigned i = below(4); i--;)
				md.zram[0x1000 + below(24)] = one_in(2) ? 0 : (uint8_t)rnd();
			if (one_in(12))
				md.z80.pc = (uint16_t)somewhere();
			if (!one_in(4) && (md.z80.sp < 0xd800 || md.z80.sp >= 0xe000))
				md.z80.sp = (uint16_t)(0xdf00 + below(0xf0));
			if (!slice(1 + below(far < 3 ? 900000 : far < 8 ? 150000 : 1u << below(16))))
				break;
		}
	}
}

/* ---------------------------------------------------------------- corners: what chance seldom brings together */

static void upper_half(void)			/* a loop that counts in the upper byte of a word: it is not waiting */
{
	const unsigned loop = at, push = below(2);

	put(0x2a), put2(0xd000), put(0x24);		/* LD HL,(D000); INC H */
	if (push)
		put(0x31), put2(0xd002), put(0xe5);	/* LD SP,D002; PUSH HL */
	else
		put(0x22), put2(0xd000);		/* LD (D000),HL */
	put(0xaf), put(0x67), put(0x6f);		/* XOR A; LD H,A; LD L,A */
	put(0x18), put(loop - (at + 1));
	small.next = md.clock;
	for (unsigned n = 0; n < 3; n++)
		slice(21000 + below(200000));
}
static void ldir_up_to_an_interrupt(void)	/* or to the end of the picture: how many rounds are done? */
{
	uint32_t stop;

	put(0xed), put(0xb0);
	md.vdp.reg[0] = 0x14;
	md.vdp.lines_left = (uint8_t)below(3);
	md.vdp.hint = md.vdp.vint = 0;
	md.z80.iff1 = md.z80.iff2 = 1;
	md.z80.hl = (uint16_t)(one_in(3) ? 0x3e8 + below(0x18) : below(0xb000));	/* 400 can be another page */
	md.z80.de = (uint16_t)(0xd000 + below(0x100));
	md.z80.bc = (uint16_t)(300 + below(600));
	vdp4_to(md.clock);
	stop = vdp4_stop() - MCLK_Z80 * (60 + below(340));
	if (md_past(stop, md.clock))
		md.clock = stop;
	slice(9000);
}
static void sprites_come(void)			/* the status says nothing for a long time, but then sprites are written */
{
	vdp_t *v = &md.vdp;
	const unsigned y = v->line = (uint16_t)below(150), many = one_in(2) ? 2 + below(30) : 0;
	unsigned loop;

	v->lines = 192;
	v->event = AT_START;
	v->next = v->line_at + MCLK_LINE;
	v->hint = v->vint = v->hit = v->over = v->flags = v->half = 0;
	v->lines_left = 200;
	v->reg[0] = 4, v->reg[1] = 0x40;
	painter4_begin(v->line + 1u);
	for (unsigned i = 0; i < 64; i++)
		((uint8_t *)md.vram)[TABLE + i] = 0xff;
	md.z80.iff1 = 0;
	for (unsigned i = 0; i < many; i++)
		md.zram[0x1200 + i] = (uint8_t)below(16);
	put(0x3e), put((y + 2 + below(20)) & 63), put(0xd3), put(0xbf);
	put(0x3e), put(0x7f), put(0xd3), put(0xbf);
	put(0xdb), put(0xbf), put(0xdb), put(0xbf);		/* the status, twice */
	if (many) {						/* LD HL,D200; LD BC,..BE; OTIR */
		put(0x21), put2(0xd200), put(0x01), put2(many << 8 | 0xbe);
		put(0xed), put(0xb3);
	} else {
		put(0x3e), put(below(10)), put(0xd3), put(0xbe);
	}
	put(0x21), put2(0xd100), put(0x06), put(200);		/* LD HL,D100; LD B,200 */
	loop = at;
	put(0xdb), put(0xbf), put(0x77), put(0x2c);		/* the status, LD (HL),A; INC L; DJNZ */
	put(0x10), put(loop - (at + 1));
	put(0x18), put(0xfe);
	slice(120000);
}
static void row_with_others(void)		/* OUTI, and in between something that looks like one */
{
	for (unsigned i = 3 + below(40); i--;) {
		put(one_in(12) ? 0xcb : 0xed);
		put(one_in(6) ? (one_in(2) ? 0xab : 0x41 + 8 * below(8)) : 0xa3);
	}
	md.z80.b = (uint8_t)rnd(), md.z80.c = 0xbe;
	md.z80.hl = (uint16_t)below(0xbf00);
	md.z80.iff1 = md.vdp.half = 0;
	md.vdp.code = 1;
	slice(1 + below(20000));
}
static void over_an_end(void)			/* of the video memory, or of the first KiB, with OTIR or OUTI */
{
	const unsigned again = below(2);

	for (unsigned i = again ? 1 : 2 + below(60); i--;)
		put(0xed), put(again ? 0xb3 : 0xa3);
	md.z80.b = (uint8_t)rnd(), md.z80.c = 0xbe;
	md.z80.hl = (uint16_t)(one_in(2) ? 0x380 + below(0x80) : below(0xbf00));
	md.z80.iff1 = md.vdp.half = 0;
	md.vdp.code = 1;
	md.vdp.addr = (uint16_t)(one_in(2) ? 0x3f80 + below(0x80) : below(0x4000));
	painter4_begin(md.vdp.line < md.vdp.lines ? md.vdp.line : md.vdp.lines);	/* no line waits */
	slice(1 + below(60000));
}
static void pages_turn_round(void)		/* the program makes two pages mirrored ones, and reads there at once */
{
	cart.board = JANGGUN;
	pages();
	md.board.mirrored = 0;
	small.there = 0;
	md.z80.pc = (uint16_t)(at = 0xc800 + below(0x400));
	md.z80.iff1 = 0;
	put(0x3e), put(0x40 | below(0x40)), put(0x32), put2(0xfffe + below(2));		/* LD A,n; LD (FFFE),A */
	for (unsigned i = 0; i < 4; i++) {						/* LD A,(nn); LD (nn),A */
		put(0x3a), put2(0x4000 + below(0x8000));
		put(0x32), put2(0xd000 + i);
	}
	put(0x18), put(0xfe);
	slice(1 + below(4000));
	pages();
	md.board.mirrored = 0;
	small.there = 0;
}
static void corners(unsigned rounds)
{
	static void (*const what[])(void) = {
		upper_half, ldir_up_to_an_interrupt, sprites_come, row_with_others, over_an_end,
		pages_turn_round
	};
	enum { WHAT = sizeof(what) / sizeof(*what) };

	for (unsigned r = 0; r < rounds; r++) {
		snprintf(doing, sizeof doing, "corner %u (seed %u)", r % WHAT, (unsigned)seed);
		if (one_in(4))
			machine();
		handler();
		registers();
		chip();
		at = one_in(2) ? 0xc800 + below(0x400) : 0x100 + below(0xb000);
		md.z80.pc = (uint16_t)at;
		md.z80.sp = 0xdf80;
		md.z80.halted = md.z80.nmi = md.z80.prefix = 0;
		md.z80.im = 1;
		what[r % WHAT]();
	}
}

/* ---------------------------------------------------------------- the lists */

/* registers in the order of REG in z80.py */
static const struct { const char *name; uint8_t at, size; } reg[] = {
#define R(name, field) { name, offsetof(z80_t, field), sizeof(((z80_t *)0)->field) }
	R("pc", pc), R("sp", sp), R("a", a), R("f", f), R("b", b), R("c", c), R("d", d), R("e", e), R("h", h), R("l", l),
	R("af'", af2), R("bc'", bc2), R("de'", de2), R("hl'", hl2), R("ix", ix), R("iy", iy), R("wz", wz), R("i", i),
	R("r", r), R("iff1", iff1), R("iff2", iff2), R("im", im), R("ei", ei), R("p", ldair), R("q", q)
#undef R
};
#define NREG (sizeof reg / sizeof *reg)
static unsigned next(FILE *f)
{
	int l = getc(f), h = getc(f);

	if (h == EOF) {
		printf("a list ends too early\n");
		exit(1);
	}
	return (unsigned)(l | h << 8);
}
static unsigned long listed, listed_itself;
static void list(const char *file)
{
	FILE *f = fopen(file, "rb");

	if (!f) {
		printf("%s: cannot be read\n", file);
		exit(1);
	}
	snprintf(doing, sizeof doing, "%s", file);
	for (unsigned cases = next(f); cases--;) {
		uint16_t v[2][NREG], cells[2][64][2];
		unsigned n[2], clocks, itself = 1;
		uint32_t clock;

		for (unsigned w = 0; w < 2; w++)
			for (unsigned k = 0; k < NREG; k++)
				v[w][k] = (uint16_t)next(f);
		for (unsigned w = 0; w < 2; w++) {
			n[w] = next(f);
			for (unsigned k = 0; k < n[w]; k++) {
				cells[w][k & 63][0] = (uint16_t)next(f);
				cells[w][k & 63][1] = (uint16_t)next(f);
			}
		}
		for (unsigned k = 0; k < n[1]; k++)		/* twice the same byte of ours? */
			for (unsigned i = 0; i < k; i++)
				itself &= cells[1][k][0] < 0xc000 || cells[1][i][0] < 0xc000 ||
					  (cells[1][k][0] ^ cells[1][i][0]) != 0x2000;
		clocks = next(f);
		for (unsigned k = 4 * next(f); k--;) {
			const unsigned x = next(f);

			itself &= k % 4 != 2 || x != 3;		/* the kind, IN: here the ports say something else */
		}
		memset(&md.z80, 0, sizeof md.z80);
		for (unsigned k = 0; k < NREG; k++)
			memcpy((uint8_t *)&md.z80 + reg[k].at, &v[0][k], reg[k].size);
		for (unsigned k = 0; k < n[0]; k++)
			poke(cells[0][k][0], cells[0][k][1]);
		chip();
		md.vdp.hint = md.vdp.vint = 0;			/* no interrupt now */
		md.vdp.line = 10;
		clock = md.clock;
		md.vdp.line_at = clock;
		md.vdp.event = AT_LEFT_EDGE;
		md.vdp.next = clock + LEFT_EDGE;
		slice(1);
		listed++;
		if (!itself)
			continue;
		listed_itself++;
		for (unsigned k = 0; k < NREG; k++) {
			uint16_t x = 0;

			memcpy(&x, (uint8_t *)&md.z80 + reg[k].at, reg[k].size);
			if (x != v[1][k]) {
				printf("WRONG: %s: %s is %x, not %x\n", file, reg[k].name, x, v[1][k]);
				wrong++;
			}
		}
		for (unsigned k = 0; k < n[1]; k++)
			if (bus_read(cells[1][k][0], 0) != cells[1][k][1])
				printf("WRONG: %s: (%04x)\n", file, cells[1][k][0]), wrong++;
		if (md.clock - clock != clocks * MCLK_Z80)
			printf("WRONG: %s: %u clocks\n", file, (unsigned)(md.clock - clock)), wrong++;
	}
	fclose(f);
}

/* ---------------------------------------------------------------- */

#ifdef COUNT
extern uint32_t z80_small_counts[];
extern const char z80_small_count_names[];
static unsigned missed;			/* so many places */
static void counted(void)
{
	const char *s = z80_small_count_names;
	unsigned n = 0;

	for (; *s; s += strlen(s) + 1, n++) {
		if (getenv("SHOW"))
			printf("%10u %s\n", (unsigned)z80_small_counts[n], s);
		if (!z80_small_counts[n])
			printf("NOT REACHED: %s\n", s), missed++;
	}
	printf("%u places in the assembly, %u not reached\n", n, missed);
}
#else
static const unsigned missed;
static void counted(void) {}
#endif

int main(int n, char **arg)
{
	unsigned rounds = n > 1 ? (unsigned)atoi(arg[1]) : 20;
	unsigned long s;

	seed = n > 2 ? (uint32_t)atoi(arg[2]) * 0x10001u + 77 : 78;
	for (unsigned i = 0; i < sizeof room; i++)
		room[i] = (uint8_t)rnd();
	signal(SIGALRM, late);
	signal(SIGSEGV, late);
	cart.machine = MASTER_SYSTEM;
	machine();
	sms_power();
	md.clock = 0xffff0000;				/* it runs over soon */
	chip();
	if (n <= 3) {
		instructions(rounds);
		printf("instructions: %lu slices, %lu steps, %lu wrong\n", slices, steps, wrong);
		s = slices;
		if (wrong < 8)
			blocks(rounds * 100);
		printf("blocks: %lu slices, %lu wrong so far\n", slices - s, wrong);
		s = slices;
		if (wrong < 8)
			looks(rounds * 100);
		printf("looks: %lu slices, %lu wrong so far\n", slices - s, wrong);
		s = slices;
		if (wrong < 8)
			corners(rounds * 100);
		printf("corners: %lu slices, %lu wrong so far\n", slices - s, wrong);
		s = slices;
		if (wrong < 8)
			programs(rounds * 50);
		printf("programs: %lu slices, %lu wrong so far\n", slices - s, wrong);
		if (!wrong)
			counted();
	} else {
		memset(&cart, 0, sizeof cart);
		cart.machine = GAME_GEAR;
		lay_out((uint16_t *)(void *)room, 0xc000, 0x2000);
		is_flat = 1;
		small.there = 0;
		for (int i = 3; i < n && wrong < 20; i++)
			list(arg[i]);
		printf("lists: %lu cases, %lu of them compared with the list itself, %lu wrong\n", listed, listed_itself, wrong);
	}
	printf("%s: %lu slices, %lu steps, %lu turns\n", wrong ? "WRONG" : missed ? "too short a test" : "nothing wrong",
	       slices, steps, turns);
	return wrong || missed;
}
