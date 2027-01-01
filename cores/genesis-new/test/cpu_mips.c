/* SPDX-License-Identifier: MIT
 *
 * test/cpu_mips.c: the fast 68000 (cpu_mips.py, cpu_mips.h) beside m68k.h, in one program.  test/cpu_mips.sh builds it.
 *
 * The whole Genesis is in it twice: once with the assembly and once, with SIMPLE and all names beginning with s_,
 * without.  Both have the same cartridge.  They run the same work, and all of md is compared, byte for byte, and what
 * is drawn and heard:
 *
 *   words [GROUPS [SEED]]          each operation word by itself (1024 groups: once each of the 65536), with random
 *                                  registers, memories and flags, the program in the cartridge or in the work memory,
 *                                  addresses that are odd or lead to a chip or to the next words of the program
 *   loops [N [SEED]]               loops by themselves, those that wait and others, from random moments on
 *   programs [N [SEED [FIRST]]]    random programs with loops, waiting for a flag or a chip, interrupts, DMA, both
 *                                  processors, programs in the work memory that change themselves; whole pictures
 *   soups [N [SEED [FIRST]]]       cartridge, work memory and vectors full of operation words by chance, and before
 *                                  each picture all that a state can hold becomes something else here and there
 *   edges [N [SEED]]               short programs that write to the registers of the picture chip, begun some clocks
 *                                  beside the start of a line where something happens
 *   lists FILE...                  lists of SingleStepTests, as test/m68k.py makes them, as far as this machine has
 *                                  memory at the addresses
 *   game FILE [STATE [PICTURES [SEED]]]
 *                                  a cartridge, from power on or from a state of the player ("-": power on).  With SEED
 *                                  the state is changed before each picture, as in the soups
 *
 * It returns 1 when something is different, or when one of the ways that the test counts (CPU_SEEN) was never taken.  A
 * part that is not over in two minutes never ends: alarm().
 *
 * No source of an emulator was read for it.
 */
#ifndef SIMPLE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define CPU_STOP(stop) (most && md_past(stop, limit) ? limit : (stop))
static uint32_t most, limit;		/* so many clocks at most for a turn; 0: as it likes */
/* the ways that were taken: a test that does not come to all of them says too little */
static struct { const char *what; unsigned long n; } ways[] = {
	{ "step", 0 }, { "divided by 0", 0 }, { "not possible", 0 }, { "interrupt", 0 }, { "stopped", 0 },
	{ "where", 0 }, { "again", 0 },
	{ "port read", 0 }, { "port write", 0 }, { "ports in a row", 0 }, { "chip read", 0 }, { "chip write", 0 },
	{ "the Z80's memory", 0 }, { "cartridge read", 0 }, { "cartridge write", 0 },
	{ "work memory read", 0 }, { "work memory write", 0 }, { "written over", 0 }, { "banks", 0 },
	{ "told again", 0 }, { "loop that asks", 0 }, { "asks: rounds", 0 },
	{ "wait", 0 }, { "wait: rounds", 0 }, { "wait: a known round", 0 },
};
static void seen(const char *what)
{
	unsigned i = 0;

	while (strcmp(ways[i].what, what))
		if (++i == sizeof(ways) / sizeof(*ways)) {
			printf("not in the list of ways: %s\n", what);
			exit(3);
		}
	ways[i].n++;
}
#define CPU_SEEN(what) seen(what)
static int seen_all(void)
{
	int bad = 0;

	for (unsigned i = 0; i < sizeof(ways) / sizeof(*ways); i++) {
		if (!ways[i].n)
			printf("NEVER: %s\n", ways[i].what);
		bad |= !ways[i].n;
	}
	return bad;
}
#endif
#include "../machine.c"

/* ---------------------------------------------------------------- what both sides have */

md_t *side_md(void) { return &md; }
cart_t *side_cart(void) { return &cart; }
/* What genesis_frame() does between two looks at the end of the picture */
void side_turn(uint32_t *line_at)
{
#ifndef SIMPLE
	limit = md.clock + most;
#endif
	genesis_turn(line_at);
}
/* what is not the same behind each instruction: nobody can see it, and it is 0 at the end of a picture */
void side_settle(void)
{
	vdp_to(md.clock);
	md.open_bus = md.cpu.ir = md.cpu.level = 0;
}
void side_new(void)
{
	dmas = 0;
	later.n = 0;
}
/* what genesis_frame() does when the picture is over */
void side_over(void)
{
	md.vdp.frame_done = 0;
	z80_to(md.clock);
	sound_to(md.clock);
	md_sounds = 0;
}
#ifndef SIMPLE
md_t *s_side_md(void);
cart_t *s_side_cart(void);
void s_side_turn(uint32_t *line_at), s_side_settle(void), s_side_new(void), s_side_over(void);
void s_genesis_frame(void), s_genesis_power(void), s_vdp_loaded(void);
const char *s_cart_load(const uint8_t *file, uint32_t size, uint16_t *room, unsigned machine);
extern uint16_t s_md_picture[LINES_MOST][320];
extern int16_t s_md_sound[SOUND_MOST][2];
extern unsigned s_md_sounds;
extern uint8_t s_md_blind;
extern uint16_t s_md_width, s_md_lines;
uint16_t md_rgb[3][16];
#define sm (*s_side_md())

/* ---------------------------------------------------------------- chance */

static uint64_t chance = 1;
static uint32_t any(void)
{
	chance ^= chance << 13;
	chance ^= chance >> 7;
	chance ^= chance << 17;
	return (uint32_t)(chance >> 16);
}
static uint32_t below(uint32_t n) { return any() % n; }
static int once_in(uint32_t n) { return !below(n); }
static uint32_t many(uint32_t from, uint32_t to) { return from + below(to - from + 1); }

/* ---------------------------------------------------------------- the cartridge */

static uint16_t *room;
static void put(uint32_t a, uint32_t v) { room[a >> 1] = (uint16_t)v; }
static void put32(uint32_t a, uint32_t v) { put(a, v >> 16); put(a + 2, v); }

enum { BOARD_PLAIN, BOARD_SMALL, BOARD_BANKS, BOARD_MEMORY, BOARD_EEPROM, BOARDS, BOARD_LARGE = BOARDS };
static uint8_t *file;
/* random bytes behind a head that makes cart.c choose this board */
static void cartridge(int board)
{
	static const uint32_t sizes[BOARDS + 1] = { 0x100000, 0x40000, 0x500000, 0x300000, 0x300000, 0x400000 };
	uint32_t size = sizes[board];
	const char *why;

	file = realloc(file, size);
	for (uint32_t i = 0; i < size; i++)
		file[i] = (uint8_t)any();
	/* nothing that looks like the address of a memory or its switch */
	for (uint32_t i = 0; i + 4 < size; i += 2)
		if (!file[i] && (file[i + 1] == 0x20 || file[i + 1] == 0xa1 || file[i + 1] == 0x38))
			file[i] = 1;
	for (unsigned i = 0; i < 0x100; i += 4)		/* stack, then where all exceptions lead to */
		memcpy(file + i, i ? "\0\0\2\0" : "\0\377\375\0", 4);
	memset(file + 0x100, ' ', 0x100);
	memcpy(file + 0x100, "SEGA GENESIS", 12);
	memcpy(file + 0x180, "GM 00000000-00", 14);
	memcpy(file + 0x1f0, "JUE", 3);
	if (board == BOARD_BANKS)
		memcpy(file + 0x100, "SEGA SSF", 8);
	if (board == BOARD_MEMORY)
		memcpy(file + 0x1b0, "RA\xf8\x20\0\x20\0\1\0\x20\xff\xff", 12);
	if (board == BOARD_EEPROM)
		memcpy(file + 0x1b0, "RA\xe8\x40\0\x20\0\0\0\x20\0\1", 12);
	if (!room)
		room = aligned_alloc(0x10000, 0x1080000 + 0x80000);
	if ((why = cart_load(file, size, room, GENESIS)) || (why = s_cart_load(file, size, room, GENESIS))) {
		printf("board %d: %s\n", board, why);
		exit(2);
	}
}
/* both sides are the same from here on */
static void equal(void)
{
	memcpy(&sm, &md, sizeof(md));
	side_new();
	s_side_new();
}
static void power(void)
{
	genesis_power();
	s_genesis_power();
	equal();
}

/* ---------------------------------------------------------------- comparing */

static const struct { const char *name; size_t at; } parts[] = {
#define PART(f) { #f, offsetof(md_t, f) }
	PART(ram), PART(vram), PART(zram), PART(cpu.d), PART(cpu.a), PART(cpu.other), PART(cpu.pc), PART(cpu.sr),
	PART(cpu.next), PART(cpu.ir), PART(cpu.stopped),
	PART(cpu.halted), PART(cpu.trace), PART(cpu.level), PART(z80), PART(clock), PART(z80_clock), PART(sound_clock),
	PART(psg_clock), PART(detours), PART(stolen), PART(z80_bus),
	PART(z80_reset), PART(z80_int), PART(z80_bank), PART(open_bus), PART(z80_int_end), PART(bus_end), PART(pad),
	PART(ports), PART(board), PART(vdp), PART(psg), PART(fm), PART(sram)
#undef PART
};
static void show(const char *who, const m68k_t *c, uint32_t clock)
{
	printf("  %-6s", who);
	for (int i = 0; i < 8; i++)
		printf(" d%d=%08x", i, c->d[i]);
	printf("\n        ");
	for (int i = 0; i < 8; i++)
		printf("a%d=%08x ", i, c->a[i]);
	printf("\n        other=%08x pc=%08x sr=%04x next=%04x,%04x stopped=%d trace=%d clock=%08x\n", c->other, c->pc,
	       c->sr, c->next[0], c->next[1], c->stopped, c->trace, clock);
}
/* 0: all is the same.  small: without the memories */
static int differ(int small)
{
	size_t from = small ? offsetof(md_t, cpu) : 0, end = small ? offsetof(md_t, sram) : sizeof(md_t), i;
	const uint8_t *a = (const uint8_t *)&md, *b = (const uint8_t *)&sm;

	if (!memcmp(a + from, b + from, end - from))
		return 0;
	for (i = from; a[i] == b[i]; i++)
		;
	for (unsigned k = sizeof(parts) / sizeof(*parts); k--; )
		if (parts[k].at <= i) {
			printf("DIFFERENT: %s, byte %u: %02x, and it should be %02x\n", parts[k].name,
			       (unsigned)(i - parts[k].at), a[i], b[i]);
			break;
		}
	return 1;
}

/* ---------------------------------------------------------------- word by word */

static uint32_t program_at;
static uint16_t words[5];
static int at_ports;				/* many accesses to the picture chip */
static uint32_t number(void)
{
	static const uint32_t some[] = { 0, 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 0x7f, 0x80, 0xff, 0x100, 0x7fff,
					 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff };

	switch (below(6)) {
	case 0: return some[below(sizeof(some) / sizeof(*some))];
	case 1: return (any() & 0xffff0000) | some[below(sizeof(some) / sizeof(*some))];
	case 2: return below(256);
	case 3: return 0 - below(256);
	default: return any();
	}
}
static uint32_t address(int pc_near)
{
	uint32_t a, high = once_in(3) ? 0xff000000 : once_in(6) ? any() & 0xff000000 : 0;

	switch (below(17)) {
	case 16: a = 0xe0ffa0 + 0x10000 * below(32) + below(0x70); break;	/* for MOVEM */
	case 0: a = below(cart.plain); break;
	case 1: a = cart.plain - 8 + below(16); break;
	case 2: a = 0xff0000 - 8 + below(16); break;
	case 3: a = 0xc00000 + below(32); break;
	case 4: a = once_in(2) ? 0xa00000 + below(0x10000) : below(4) ? 0xa10000 + below(32) :
	(once_in(2) ? 0xa11100 : 0xa11200) + below(2); break;
	case 5: a = below(0xa00000); break;
	case 6: a = any() & 0xffffff; break;
	case 7: a = pc_near ? program_at + below(16) - 6 : 0xff8000 + below(256); break;
	default: a = 0xe00000 + below(0x200000); break;
	}
	if (at_ports && once_in(3))
		a = 0xc00000 + below(8);
	if (!once_in(6))
		a &= ~1u;
	return high | (a & 0xffffff);
}
static uint16_t extension(void)
{
	switch (below(5)) {
	case 0: return (uint16_t)below(64);
	case 1: return (uint16_t)(0 - below(64));
	case 2: return (uint16_t)(address(1) >> 16);
	case 3: return (uint16_t)(any() & ~1u);
	default: return (uint16_t)any();
	}
}
/* a word in the work memory of both sides */
static void both(uint32_t a, uint32_t v)
{
	md.ram[(a & 0xffff) >> 1] = sm.ram[(a & 0xffff) >> 1] = (uint16_t)v;
}
/* One instruction for both sides, and all that it needs.  The memories are compared later: what is different there
 * must stay so */
static void case_new(unsigned op)
{
	m68k_t *c = &md.cpu;
	uint32_t a;
	const int at_low_end = (op & 0xf0f8) == 0x50c8 && once_in(2), in_ram = at_low_end || once_in(2);

	a = in_ram ? 0xe00000 + below(0x200000) : once_in(8) ? 0x200000 + below(0x100000) : 0x200 +
	below(cart.plain - 0x300);
	if (at_low_end)
		a = 0xe00000 + below(12);
	if (once_in(16) && !in_ram)
		a = cart.plain - 600 + below(700);
	a &= ~1u;
	program_at = a;
	for (int i = 0; i < 8; i++) {
		c->d[i] = number();
		c->a[i] = address(in_ram);
	}
	for (int i = 0; i < 8; i++)			/* the sum or the difference of two is something special */
		if (once_in(6))
			c->d[i] = c->d[below(8)] ^ (once_in(2) ? 0xffffffff : 0);
	if (!once_in(12))
		c->a[7] = 0xff0000 + (below(0x10000) & ~1u);
	c->other = 0xff0000 + (below(0x10000) & ~1u);
	words[0] = (uint16_t)op;
	for (int i = 1; i < 5; i++)
		words[i] = extension();
	if ((op & 0xf0f8) == 0x50c8 && once_in(2)) {			/* DBcc to itself */
		words[1] = 0xfffe;
		if (once_in(2))
			c->d[op & 7] = (c->d[op & 7] & 0xffff0000) | below(8);
	}
	if (at_low_end) {				/* and to what is before the work memory: ports */
		words[1] = (uint16_t)(once_in(2) ? 0xdfffe0 + 2 * below(4) - a - 2 : 0 - 2 * many(8, 16));
		c->d[op & 7] = (c->d[op & 7] & 0xffff0000) | (once_in(3) ? 1 : 0);
		md.vdp.half = 1;			/* to read one of them is seen in this */
	}
	if ((op & 0xb130) == 0x9100 && once_in(2))	/* ADDX, SUBX: all depends on X */
		c->d[op >> 9 & 7] = (op & 0x4000 ? ~c->d[op & 7] : c->d[op & 7]) + below(3) - 1;
	if ((op & 0xffb8) == 0x48a0 && once_in(2))	/* MOVEM to -(An) at the lower end of the work memory */
		c->a[op & 7] = 0xff000000 | (0xe00000 + 0x10000 * below(32) + 2 * below(40));
	if ((op & 0xfb80) == 0x4880 && (op >> 3 & 7) < 4 && once_in(2))		/* and to the upper end, with (An) */
		c->a[op & 7] = 0xff000000 | (0xe10000 + 0x10000 * below(32) + 2 * below(4) - 2 -
				(op & 0x40 ? 4u : 2u) * (uint32_t)__builtin_popcount(words[1]));
	if ((op & 0xfff8) == 0x46d0 && once_in(2))	/* MOVE to SR from a port: it can fail behind the read */
		c->a[op & 7] = 0xc00000 + 2 * below(8);
	if ((op & 0xf0c0) == 0x80c0 && once_in(2)) {	/* a division by a register or #: a quotient that just fits, or not */
		static const int32_t quotients[] = { 0, 1, -1, 0x7fff, 0x8000, -0x7fff, -0x8000, -0x8001, 0xffff, 0x10000 };
		const uint32_t by = op & 0x100 ? any() | 1 : any() & 0xffff;
		const int32_t v = op & 0x100 ? (int16_t)by : (int32_t)(by | 1);

		if (op & 0x38)
			words[1] = (uint16_t)v;
		else
			c->d[op & 7] = (uint32_t)v;
		c->d[op >> 9 & 7] = (uint32_t)v * (uint32_t)quotients[below(10)] + (once_in(2) ? below(16) : 0) -
				    (once_in(2) ? below(16) : 0);
	}
	if (in_ram && once_in(2)) {			/* a call whose return address goes over the routine */
		uint32_t to = 0;

		if (op >> 8 == 0x61)
			to = a + 2 + (op & 255 ? (uint32_t)(int8_t)op : (uint32_t)(int16_t)words[1]);
		if (op == 0x4eb9 || (op & 0xfff8) == 0x4e90) {
			to = a + 2 * below(100);
			words[1] = (uint16_t)(to >> 16);
			words[2] = (uint16_t)to;
			c->a[op & 7] = to;
		}
		if (to)
			c->a[7] = 0xff000000 | (to + 2 * below(8));
	}
	for (unsigned i = 0; i < 5; i++) {
		uint32_t at = a + 2 * i;

		if (at >= 0xe00000)
			both(at, words[i]);
		else if (at < cart.size)
			put(at, words[i]);
	}
	c->sr = (uint16_t)((once_in(12) ? 0 : 0x2000) | (once_in(24) ? 0x8000 : 0) |
			   (once_in(2) ? 0x700 : below(8) << 8) | below(32));
	c->pc = a | (once_in(4) ? 0xff000000 : 0);
	c->next[0] = md_word(a);
	c->next[1] = md_word((a + 2) & 0xffffff);
	c->stopped = c->halted = c->trace = c->level = c->busy = 0;
	md.open_bus = 0;
	md.vdp.frame_done = 0;
	md.vdp.reg[19] |= 1;				/* no DMA of 65536 words: it would take too long */
	md.vdp.reg[20] &= 1;
	if (once_in(16))
		md.vdp.reg[1] ^= 0x20;
	if (once_in(16))
		md.vdp.reg[0] ^= 0x10;
	if (once_in(8))
		md.z80_bus = !md.z80_bus && !at_ports;
	if ((op & 0xfffc) == 0x4e74 && !once_in(4)) {		/* RTE, RTS, RTR: a place on the stack to go to */
		uint32_t sp = c->a[7] & 0xfffe;

		if (op != 0x4e75)
			both(sp, (once_in(6) ? any() & 0xa000 : 0x2000) | (any() & (once_in(3) ? 0x5fff : 0x71f)));
		sp += op == 0x4e75 ? 0 : 2;
		a = once_in(3) ? address(0) : in_ram ? a + 2 * below(100) : 2 * below(cart.plain / 2);
		a |= once_in(8);
		both(sp, a >> 16);
		both(sp + 2, a);
	}
	memcpy(&sm.cpu, &md.cpu, offsetof(md_t, sram) - offsetof(md_t, cpu));
}
static unsigned long done, by_asm;
static int case_run(int small)
{
	uint32_t line_at = md.vdp.line_at, s_line_at = line_at, before = cpu_mips.wrote;
	m68k_t was = md.cpu;
	uint32_t was_clock = md.clock, was_z80 = md.z80_clock, was_line = md.vdp.line, was_event = md.vdp.event,
	was_next = md.vdp.next;
	int bad;

	(void)before;
	cpu_mips.known = 1;
	cpu_mips.cy = 0;
	most = 1;
	if ((words[0] & 0xf0f8) == 0x50c8 && words[1] == 0xfffe)	/* DBcc to itself: some rounds of 70 */
		most = below(10) * 70 + (once_in(2) ? 70 : 1 + below(70));
	side_turn(&line_at);
	do
		s_side_turn(&s_line_at);
	while (!md_past(sm.clock, md_past(md.clock, limit) ? limit : md.clock));
	by_asm += cpu_mips.cy != 0;
	done++;
	side_settle();
	s_side_settle();
	bad = differ(small);
	if (!bad)
		return 0;
	printf("words %04x %04x %04x %04x %04x\n", words[0], words[1], words[2], words[3], words[4]);
	show("before", &was, 0);
	show("is", &md.cpu, md.clock);
	show("simple", &sm.cpu, sm.clock);
	printf("  before: clock %08x z80_clock %08x bank %03x line %u event %u next %08x bus %u reset %u; "
	       "line_at %08x\n",
	       was_clock, was_z80, md.z80_bank, was_line, was_event, was_next, md.z80_bus, md.z80_reset,
	       md.vdp.line_at);
	return 1;
}
/* LD A,93  LD (7F04),A and so on, all over again */
#define DMA_OF_Z80 "\x3e\x93\x32\x04\x7f\x3e\x41\x32\x04\x7f\x3e\x80\x32\x04\x7f\x18\xef"
static int test_words(unsigned groups, uint64_t seed)
{
	enum { GROUP = 64 };
	static md_t start;
	int wrong = 0;

	md_blind = s_md_blind = 1;			/* nobody looks at a picture here */
	for (unsigned g = 0; g < groups; g++) {
		uint64_t from;

		alarm(120);
		if (g % 1024 == 0) {
			chance = seed * 0x9e3779b97f4a7c15u + g + 1;
			cartridge((int)((g / 1024 + seed) % BOARDS));
			cart.pal = s_side_cart()->pal = (uint8_t)once_in(4);
			power();
			for (unsigned i = 0; i < sizeof(md.ram) / 2; i++)
				md.ram[i] = (uint16_t)any();
			for (unsigned i = 0; i < sizeof(md.zram); i++)
				md.zram[i] = (uint8_t)any();
			md.z80_reset = 0;
			equal();
		}
		at_ports = g % 8 == 7;
		if (at_ports || !(g % 8)) {		/* one group: the Z80 starts a DMA of 147 words whenever it runs */
			memcpy(md.zram, DMA_OF_Z80, sizeof(DMA_OF_Z80));
			md.z80.pc = md.z80_bus = md.z80_reset = md.vdp.reg[20] = md.vdp.reg[23] = 0;
			md.z80_bank = 0x1c0;		/* the window shows the work memory */
			md.vdp.reg[1] |= 0x10;
			if (!at_ports) {		/* and then something else again */
				md.z80_bank = (uint16_t)below(512);
				for (unsigned i = 0; i < sizeof(DMA_OF_Z80); i++)
					md.zram[i] = (uint8_t)any();
			}
			equal();
			vdp_loaded();
			s_vdp_loaded();
		}
		cpu_begin();
		start = md;
		from = chance;
		for (int again = 0; again < 2; again++) {
			for (unsigned i = 0; i < GROUP; i++) {
				/* those that are only one word come more often */
				static const uint16_t seldom[] = { 0x4e75, 0x4e75, 0x4e73, 0x4e73, 0x4e77, 0x4e76, 0x4e72,
					0x003c, 0x007c, 0x023c, 0x027c, 0x0a3c, 0x0a7c, 0x46fc, 0x44fc, 0x46d0, 0x46d1,
					0x4eb9, 0x4e90 };
				unsigned op = (g * GROUP + i) * 0x9e35u & 0xffff;

				if (once_in(64))
					op = seldom[below(sizeof(seldom) / sizeof(*seldom))];
				else if (op == 0x4e72 && !once_in(8))
					op = 0x4e71;
				case_new(op);
				if (case_run(!again)) {
					wrong = 1;
					break;
				}
			}
			if (!wrong && !differ(0))
				break;
			if (again) {
				printf("group %u, seed %llu\n", g, (unsigned long long)seed);
				return 1;
			}
			wrong = 0;
			printf("once more, with all memories:\n");
			chance = from;
			md = start;
			equal();
			vdp_loaded();
			s_vdp_loaded();
		}
	}
	printf("%lu instructions, %lu of them by the assembly: all the same\n", done, by_asm);
	return 0;
}

/* ---------------------------------------------------------------- whole pictures */

static uint32_t passed[16];			/* the last instructions of the simple one */
static unsigned passes;
/* one turn, and the simple one as far.  Returns if they are the same.  small: without the memories */
static int turn(uint32_t *line_at, uint32_t *s_line_at, int small)
{
	side_turn(line_at);
	do {
		passed[passes++ & 15] = sm.cpu.pc;
		s_side_turn(s_line_at);
	} while (!md_past(sm.clock, md.clock) && !sm.vdp.frame_done);
	side_settle();
	s_side_settle();
	return small ? !memcmp(&md.cpu, &sm.cpu, offsetof(md_t, sram) - offsetof(md_t, cpu)) : !memcmp(&md, &sm, sizeof(md));
}
static void again(const md_t *from)
{
	md = *from;
	equal();
	vdp_loaded();
	s_vdp_loaded();
}
static void show_program(uint32_t pc)
{
	printf("  program at %08x:", pc);
	for (int i = 0; i < 12; i++)
		printf(" %04x", md_word((pc + 2 * (unsigned)i) & 0xfffffe));
	printf("\n");
}
/* Where in this picture do they part?  First the turn, then the shortest one from the same place that goes wrong.
 * each: only one instruction in a turn */
static int walk(const md_t *start, int each)
{
	static md_t was;
	static uint8_t vars[offsetof(cpu_mips_t, table)];	/* it knows loops from before */
	uint32_t line_at, s_line_at, from, few = 0;
	unsigned n = 0;

	again(start);
	cpu_begin();
	if (md_past(md.z80_clock, md.bus_end))
		md.bus_end = md.z80_clock;
	pads_frame();
	again(&md);
	line_at = s_line_at = md.vdp.line_at;
	most = (uint32_t)each;
	do {
		was = md;
		memcpy(vars, &cpu_mips, sizeof(vars));
		from = s_line_at = line_at;
		n++;
		if (turn(&line_at, &s_line_at, 0))
			continue;
		for (uint32_t step = 1u << 20; step && !each; step >>= 1) {	/* few: so long all is right */
			most = few + step;
			line_at = s_line_at = from;
			again(&was);
			memcpy(&cpu_mips, vars, sizeof(vars));
			if (turn(&line_at, &s_line_at, 0))
				few += step;
		}
		most = few + 1;
		line_at = s_line_at = from;
		again(&was);
		memcpy(&cpu_mips, vars, sizeof(vars));
		turn(&line_at, &s_line_at, 0);
		printf("  %u clocks behind the start of the turn; the last ones:", few);
		for (unsigned i = 0; i < 16; i++)
			printf(" %x", passed[(passes + i) & 15]);
		printf("\n");
		printf("line %u, turn %u of the picture; line began at %08x, now %08x and %08x; todo %u\n", sm.vdp.line,
		       n, from, line_at, s_line_at, cpu_mips.todo);
		differ(0);
		show("before", &was.cpu, was.clock);
		show("is", &md.cpu, md.clock);
		show("simple", &sm.cpu, sm.clock);
		show_program(was.cpu.pc);
		show_program(sm.cpu.pc);
		most = 0;
		return 1;
	} while (!md.vdp.frame_done);
	most = 0;
	printf("  only without looks in between\n");
	return 0;
}
/* the turns of a picture, none of them longer than some lines, and a look at everything behind each.  0: the same */
static int pieces(void)
{
	uint32_t line_at, s_line_at, wide = 1u << many(8, 16);
	unsigned n = 0;

	cpu_begin();
	pads_frame();
	again(&md);
	line_at = s_line_at = md.vdp.line_at;
	do {
		most = many(1, wide);
		if (!turn(&line_at, &s_line_at, ++n & 31)) {
			differ(0);
			return 1;
		}
	} while (!md.vdp.frame_done);
	return 0;
}
static int picture(int in_pieces)
{
	static md_t start;
	static uint8_t vars[offsetof(cpu_mips_t, table)];

	start = md;
	if (!cpu_mips.regs)
		cpu_begin();
	memcpy(vars, &cpu_mips, sizeof(vars));
	if (in_pieces) {
		in_pieces = pieces();
		most = 0;
		if (in_pieces) {
			memcpy(&cpu_mips, vars, sizeof(vars));
			if (!walk(&start, 0))
				walk(&start, 1);
			return 1;
		}
		again(&start);
		memcpy(&cpu_mips, vars, sizeof(vars));
	}
	md_sounds = s_md_sounds = 0;
	genesis_frame();
	s_genesis_frame();
	if (differ(0)) {
		memcpy(&cpu_mips, vars, sizeof(vars));
		if (!walk(&start, 0))
			walk(&start, 1);
		return 1;
	}
	if (md_sounds != s_md_sounds || memcmp(md_sound, s_md_sound, md_sounds * sizeof(*md_sound))) {
		printf("DIFFERENT sound\n");
		return 1;
	}
	if (md_width != s_md_width || md_lines != s_md_lines || memcmp(md_picture, s_md_picture, sizeof(md_picture))) {
		printf("DIFFERENT picture\n");
		return 1;
	}
	return 0;
}

static uint8_t *load(const char *name, size_t *size)
{
	FILE *f = fopen(name, "rb");
	uint8_t *p;

	if (!f) {
		perror(name);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	rewind(f);
	p = malloc(*size + 1);
	if (fread(p, 1, *size, f) != *size)
		exit(2);
	fclose(f);
	return p;
}
/* an address with a program, or with something else */
static uint32_t somewhere(void) { return once_in(8) ? 0xff0000 + 2 * below(0x8000) : 2 * below((cart.plain - 16) / 2); }
static void goes_on(uint32_t pc)
{
	md.cpu.pc = pc;
	md.cpu.next[0] = md_word(pc & 0xfffffe);
	md.cpu.next[1] = md_word((pc + 2) & 0xfffffe);
}
/* another clock: all that is one moves with it */
static void clock_is(uint32_t clock)
{
	uint32_t *const all[] = { &md.z80_clock, &md.sound_clock, &md.psg_clock, &md.z80_int_end, &md.bus_end,
				  &md.vdp.line_at, &md.vdp.next, &md.vdp.busy, &md.vdp.ahead_at, &md.vdp.fifo_next,
				  &md.vdp.switched_at, &md.fm.busy, &md.pad[0].since, &md.pad[1].since,
				  &md.pad[2].since, &md.clock };
	const uint32_t by = clock - md.clock;

	for (unsigned i = 0; i < sizeof(all) / sizeof(*all); i++)
		*all[i] += by;
}
/* LD A,93 and so on, a DMA with a counter behind it; the window read; the FM status read; the window written; a bank
 * written again and again */
static const char *const z80_work[] = {
	"\x3e\x93\x32\x04\x7f\x3e\x41\x32\x04\x7f\x3e\x80\x32\x04\x7f\x10\xfe\x18\xed",
	"\x21\x00\x80\x7e\x32\x00\x1f\x23\xcb\xfc\x18\xf7\0\0\0\0\0\0\0",
	"\x3a\x04\x7f\x32\x00\x1f\x18\xf8\0\0\0\0\0\0\0\0\0\0\0",
	"\x21\x00\x90\x34\x2c\x18\xfc\0\0\0\0\0\0\0\0\0\0\0\0",
	"\x3e\x91\x32\x11\x7f\xc6\x13\x18\xf9\0\0\0\0\0\0\0\0\0\0" };
/* Something of the state becomes something else, also what no program can bring about, but a state can hold */
static void shake(void)
{
	m68k_t *c = &md.cpu;
	uint8_t *reg = md.vdp.reg;

	if (once_in(3))
		reg[0] ^= 0x10;				/* the interrupts */
	if (once_in(4))
		reg[1] ^= 0x20;
	if (once_in(8))
		reg[1] ^= 1 << many(3, 6);		/* 240 lines, DMA, the picture */
	if (once_in(3))
		reg[10] = (uint8_t)(once_in(2) ? below(6) : any());
	if (once_in(5))
		reg[12] ^= 0x81;			/* the width */
	if (once_in(12))
		reg[12] ^= 6;
	if (once_in(5))
		c->sr = (uint16_t)((c->sr & ~0x700) | below(8) << 8);
	if (once_in(40))
		c->sr |= 0x8000;
	if (once_in(40) && c->sr & 0x2000) {		/* a user now */
		const uint32_t sp = c->a[7];

		c->a[7] = c->other;
		c->other = sp;
		c->sr &= 0xdfff;
	}
	if (once_in(4))
		md.stolen = (uint16_t)(once_in(8) ? any() : once_in(4) ? 3200 + below(600) : below(2800));
	if (once_in(6))
		md.z80_bank = (uint16_t)(once_in(2) ? 0x1c0 + below(64) : below(512));
	if (once_in(10)) {
		const unsigned k = below(sizeof(z80_work) / sizeof(*z80_work));

		memcpy(md.zram, z80_work[k], 19);
		md.z80.pc = 0;
		md.z80_reset = md.z80_bus = 0;
		if (!k) {
			reg[20] = (uint8_t)below(3);
			reg[1] |= 0x10;
			reg[23] &= 0x7f;
		}
	}
	if (once_in(4))
		for (unsigned k = many(1, 8); k--; )
			md.ram[below(0x8000)] = (uint16_t)any();
	if (once_in(6))
		c->d[below(8)] = number();
	if (once_in(12))
		c->a[below(7)] = address(0);
	if (once_in(50))
		c->stopped = 1;
	if (once_in(50))
		c->busy = M_GROUP1;			/* no processor leaves it so, but a damaged state can have it */
	if (once_in(20))
		cart.pal = s_side_cart()->pal = !cart.pal;
	if (once_in(3))
		md.pressed[0] = (uint16_t)(any() & 0xfff);
	if (once_in(40))
		md.bus_end = md.clock + below(20 * MCLK_LINE);
	if (once_in(60))
		md.vdp.frame_done = 1;
	if (once_in(12))				/* in this picture it goes over 32 bits */
		clock_is(0u - below(900000));
	if (once_in(20))
		goes_on(somewhere() | (once_in(4) ? 0xff000000 : 0));
	again(&md);
}
static int test_game(const char *name, const char *state, unsigned pictures, uint64_t seed)
{
	size_t n, i;
	uint8_t *p = load(name, &n);
	static md_t start;
	uint8_t pal;

	room = aligned_alloc(0x10000, (n + 0x9ffff) & ~0xffffu);
	if (cart_load(p, (uint32_t)n, room, GENESIS) || s_cart_load(p, (uint32_t)n, room, GENESIS))
		return 2;
	power();
	if (state && strcmp(state, "-")) {
		p = load(state, &n);
		for (i = 0; i < n && memcmp(p + i, "FRMD", 4); i++)
			;
		if (i == n)
			return 2;
		memcpy(&md, p + i + 16,
		       sizeof(md) - SRAM_MOST +
		       (n - i - 16 > sizeof(md) ? SRAM_MOST : n - i - 16 - sizeof(md) + SRAM_MOST));
		again(&md);
	}
	start = md;
	pal = cart.pal;
	chance = seed * 0x9e3779b97f4a7c15u | 1;
	for (unsigned k = 0; k < pictures; k++) {
		alarm(120);
		if (seed && once_in(8)) {		/* before the game is lost for good */
			cart.pal = s_side_cart()->pal = pal;
			again(&start);
		}
		if (seed && !once_in(3))
			shake();
		md_blind = s_md_blind = seed && once_in(3);
		if (picture(seed && once_in(12))) {
			printf("in picture %u\n", k);
			return 1;
		}
	}
	printf("%u pictures: all the same\n", pictures);
	return 0;
}

/* ---------------------------------------------------------------- the lists of SingleStepTests */

enum { LIST_USER = 15, LIST_SUPER, LIST_SR, LIST_PC, LIST_QUEUE, LIST_REGS = 21 };	/* see test/m68k.py */

/* Can this machine have this test?  All that is written has to lie in the work memory, all that is read there or in
 * the cartridge, and nothing twice in one place */
static int fits(uint32_t a, int writes)
{
	static uint32_t used[0x8000], number_of;
	uint32_t mark;

	if (writes < 0)				/* another test */
		return !!++number_of;
	if (a < 0xe00000)
		return !writes && a < cart.plain;
	mark = number_of << 8 | a >> 16;
	if (used[(a & 0xffff) >> 1] >> 8 == number_of && used[(a & 0xffff) >> 1] != mark)
		return 0;
	used[(a & 0xffff) >> 1] = mark;
	return 1;
}
static void set_byte(uint32_t a, uint32_t v)
{
	uint16_t *at = a < 0xe00000 ? &room[a >> 1] : &md.ram[(a & 0xffff) >> 1];

	*at = (uint16_t)(a & 1 ? (*at & 0xff00) | (v & 0xff) : (*at & 0xff) | (v & 0xff) << 8);
	if (a >= 0xe00000)
		sm.ram[(a & 0xffff) >> 1] = *at;
}
static int test_list(const char *name)
{
	size_t size;
	uint32_t *p = (uint32_t *)(void *)load(name, &size), *from = p, line_at, s_line_at;
	unsigned tests = 0, fast = 0, as_list = 0;
	const int list = (int)p[0];
	int wrong = 0;

	if (list > 1)				/* the map of operation words */
		return 0;
	p += 2;
	for (uint32_t i = 0; i < from[1] && !wrong; i++) {
		const uint32_t *before = p, *after = p + LIST_REGS, *ram = after + LIST_REGS,
		*ram_after = ram + 1 + ram[0], *cycle = ram_after + 1 + ram_after[0];
		const uint32_t pc = before[LIST_PC] - (list ? 0 : 4);
		uint32_t ours[LIST_REGS];
		m68k_t *c = &md.cpu;
		int s = before[LIST_SR] >> 13 & 1, ok = 1;

		p += 2 * LIST_REGS + 2 + ram[0] + ram_after[0] + 2 + 3 * cycle[1];
		fits(0, -1);
		for (uint32_t k = 0; k < cycle[1] && ok; k++)
			if ((cycle[2 + 3 * k] & 0xff) && (cycle[2 + 3 * k] & 0xff) < 4)
				ok = fits(cycle[3 + 3 * k], (cycle[2 + 3 * k] & 0xff) != 2);
		for (uint32_t k = 1; k <= ram[0] && ok; k++)
			ok = fits(ram[k] >> 8, 0);
		if (!ok || !fits(pc & 0xffffff, 0) || !fits((pc + 2) & 0xffffff, 0) || pc & 1)
			continue;
		for (unsigned k = 0; k < 4; k++)
			set_byte((pc + k) & 0xffffff, before[LIST_QUEUE + k / 2] >> (k & 1 ? 0 : 8));
		for (uint32_t k = 1; k <= ram[0]; k++)
			set_byte(ram[k] >> 8, ram[k]);
		memset(c, 0, sizeof(*c));
		memcpy(c->d, before, 32);
		memcpy(c->a, before + 8, 28);
		c->sr = (uint16_t)before[LIST_SR];
		c->a[7] = before[LIST_USER + s];
		c->other = before[LIST_SUPER - s];
		c->pc = pc;
		c->next[0] = (uint16_t)before[LIST_QUEUE];
		c->next[1] = (uint16_t)before[LIST_QUEUE + 1];
		md.open_bus = 0;
		md.vdp.frame_done = 0;
		memcpy(&sm.cpu, &md.cpu, offsetof(md_t, sram) - offsetof(md_t, cpu));
		line_at = s_line_at = md.vdp.line_at;
		cpu_mips.known = 1;
		cpu_mips.cy = 0;
		side_turn(&line_at);
		s_side_turn(&s_line_at);
		fast += cpu_mips.cy != 0;
		tests++;
		side_settle();
		s_side_settle();
		wrong = differ(1);
		for (uint32_t k = 1; k <= ram_after[0]; k++)
			wrong |= md.ram[(ram_after[k] >> 8 & 0xffff) >> 1] != sm.ram[(ram_after[k] >> 8 & 0xffff) >> 1];
		if (wrong || i == from[1] - 1)
			wrong |= differ(0);
		memcpy(ours, c->d, 32);
		memcpy(ours + 8, c->a, 28);
		s = c->sr >> 13 & 1;
		ours[LIST_USER + s] = c->a[7];
		ours[LIST_SUPER - s] = c->other;
		ours[LIST_SR] = c->sr;
		ours[LIST_PC] = c->pc + (list || c->stopped ? 0 : 4);
		as_list += !memcmp(ours, after, 4 * LIST_QUEUE);
		if (wrong) {
			printf("test %u of %s\n", i, name);
			show("is", &md.cpu, md.clock);
			show("simple", &sm.cpu, sm.clock);
		}
	}
	printf("%s: %u tests of %u, %u by the assembly, %u end as the list says\n", name, tests, from[1], fast,
	       as_list);
	free(from);
	return wrong;
}
static int test_lists(char **names, int n)
{
	int wrong = 0;

	cartridge(BOARD_LARGE);
	power();
	most = 1;
	cpu_begin();
	while (n--)
		wrong |= test_list(*names++);
	return wrong;
}

/* ---------------------------------------------------------------- random programs */

/* A program is a row of blocks that runs in a circle.  In each block is one thing that games do: calculations, loops,
 * waiting for a flag or a chip, runs of words for the picture chip, DMA, calls, a program in the work memory ...
 * Interrupts come if the program has switched them on, and the one of the frame leads out of a block that does not
 * end. */

enum {						/* in the work memory: the last 4 KiB, reached with short addresses */
	FRAMES = 0xf000, LINES = 0xf002, STUCK = 0xf004, LAST = 0xf006, PROGRESS = 0xf008, NEXT_BLOCK = 0xf00c,
	FLAG = 0xf010, LINE_FLAG = 0xf012, COUNT = 0xf014, REG10 = 0xf016,
	STACK = 0xf000, RAM_CODE = 0xffc000
};
enum { DATA = 0xc00000, CONTROL = 0xc00004 };
enum { T = 0, NE = 6, EQ = 7, CS = 5, PL = 10, MI = 11 };	/* conditions of the 68000 */
static uint8_t exists[65536];			/* operation words */
static uint32_t code;				/* where the next word of the program goes */
static int inside;				/* a program for the work memory is being made */

static void word(uint32_t v)
{
	put(code, v & 0xffff);
	code += 2;
}
static void words2(uint32_t a, uint32_t b) { word(a); word(b); }
static void words3(uint32_t a, uint32_t b, uint32_t c) { word(a); word(b); word(c); }
static void word_long(uint32_t op, uint32_t v) { word(op); word(v >> 16); word(v); }
static void jump_to(unsigned condition, uint32_t to)	/* back, as short as it can be */
{
	uint32_t d = to - code - 2;

	if (d + 128 < 256 && d && once_in(8) == 0)
		word(0x6000 | condition << 8 | (d & 0xff));
	else
		words2(0x6000 | condition << 8, d);
}
static uint32_t jump_on(unsigned condition)	/* forward: land() says where to */
{
	words2(0x6000 | condition << 8, 0);
	return code - 2;
}
static void land(uint32_t from) { put(from, code - from); }
static void moveq(unsigned n, int v) { word(0x7000 | n << 9 | (v & 0xff)); }
static void lea(unsigned n, uint32_t a) { word_long(0x41f9 | n << 9, a); }

/* an address for data; words: even */
static uint32_t place(void)
{
	switch (below(40)) {
	case 0: return 0xff0000 - 2 * below(8);			/* the ends of the memories */
	case 1: return 0xffffff80 + 2 * below(64);
	case 2: return cart.plain - 2 * below(8);
	case 3: return DATA + 2 * below(16);
	case 4: return any() & 0xfffffe;
	case 5: return 0xe00000 + 2 * below(0xf0000);
	case 6: return (inside ? RAM_CODE : code) + 2 * below(32);
	case 7: case 8: case 9: case 10: case 11: case 12: return 2 * below(cart.plain / 2);
	default: return (once_in(3) ? 0xffff0000 : 0xff0000) + 2 * many(32, 0x5f00);
	}
}
static void extend(unsigned ea, unsigned size)		/* what follows the operation word for this operand */
{
	switch (ea >> 3 == 7 ? 7 + (ea & 7) : ea >> 3) {
	case 5: case 9: word(2 * below(64) - 64); break;
	case 6: case 10: word((once_in(8) ? 0x7800 : 0x7000) | ((2 * below(32)) & 0xff)); break;	/* D7 */
	case 7: word(once_in(8) ? 2 * below(0x4000) : 0x8000 + 2 * below(0x2000)); break;
	case 8: {
		uint32_t a = place();

		words2(a >> 16, a);
		break;
	}
	case 11:
		if (size == 4)
			word(any());
		word(any());
	}
}
/* any instruction that goes on with the next one and leaves the stack pointer alone */
static void some(void)
{
	for (;;) {
		const unsigned op = any() & 0xffff, g = op >> 12, ea = op & 63, k = op >> 6 & 3, x = op >> 9 & 7;
		unsigned size = k == 3 ? 2 : 1u << k, to = 0;
		int points = 0;				/* it changes an address register */

		if (!exists[op] || g == 6 || g == 10 || g == 15 || (op & 0xff00) == 0x4e00 || (op & 0xffc0) == 0x46c0 ||
		    (op & 0xf0f8) == 0x50c8 || ((op & 0xffc0) == 0x4840 && ea > 7) || op == 0x4afc || ea == 0x1f ||
		    ea == 0x27 || (!g && ea == 0x3c && k == 1 && !(op & 0x100)))
			continue;
		if (g && g < 4) {
			size = g == 1 ? 1 : g == 3 ? 2 : 4;
			to = (op >> 3 & 0x38) | x;
			points = to >> 3 == 1;
			if (to == 0x1f || to == 0x27)
				continue;
		} else if ((g == 9 || g == 11 || g == 13) && k == 3) {
			size = op & 0x100 ? 4 : 2;
			points = g != 11;
		} else if ((op & 0xf1c0) == 0x41c0 || (op & 0xf130) == 0xc100) {
			points = 1;
		} else if (g == 5 && ea >> 3 == 1) {
			points = 1;
			if (ea == 15)
				continue;
		} else if (g == 11 && (op & 0x138) == 0x108 && (x == 7 || (ea & 7) == 7)) {
			continue;			/* CMPM */
		} else if ((g == 8 || g == 9 || g == 12 || g == 13) && (op & 0x130) == 0x100 && ea >> 3 == 1 &&
			   (x == 7 || (ea & 7) == 7)) {
			continue;			/* ABCD and the like */
		}
		if (points && (x == 7 || !once_in(4)))
			continue;
		word(op);
		if (!g && !(op & 0x100)) {
			if (x != 4 && size == 4)
				word(any());
			word(x == 4 ? any() & 31 : any());
			size = x == 4 ? 1 : size;
		} else if (!g && ea >> 3 == 1) {	/* MOVEP */
			word(2 * below(64));
			return;
		} else if ((op & 0xfb80) == 0x4880 && ea > 7) {
			word(op & 0x400 ? any() & 0x7f : any());
		}
		extend(ea, size);
		if (g && g < 4)
			extend(to, size);
		return;
	}
}
static void registers(void)			/* addresses in A0 to A5, small and large numbers in D0 to D7 */
{
	for (unsigned i = 0; i < 6; i++)
		if (!once_in(3))
			lea(i, place());
	for (unsigned i = 0; i < 7; i++)
		if (once_in(4))
			word_long(0x203c | i << 9, any());
		else if (once_in(2))
			moveq(i, (int)any());
	moveq(7, (int)(2 * below(64)));
}
static void straight(unsigned n)
{
	registers();
	while (n--)
		some();
}
static void block_straight(void) { straight(many(3, 30)); }
static void block_loop(void)
{
	const unsigned n = below(7), condition = once_in(3) ? below(16) : 1;
	uint32_t top;

	registers();
	words2(0x303c | n << 9, once_in(6) ? below(3000) : below(60));
	top = code;
	for (unsigned k = many(1, 5); k--; )
		some();
	words2(0x50c8 | condition << 8 | n, top - code - 2);
}
static void block_delay(void)			/* DBF to itself, or with something in between */
{
	const unsigned n = below(8), more = once_in(2) ? below(3) : 0;
	uint32_t top;

	word_long(0x203c | n << 9, (any() & 0xffff0000) | (once_in(2) ? below(20) : below(3000)));
	if (once_in(3))
		some();
	top = code;
	for (unsigned i = 0; i < more; i++)
		word(once_in(2) ? 0x4e71 : 0x4a00 | below(8));
	words2(0x51c8 | n, top - code - 2);
}
static void block_wait(void)			/* for a flag in the work memory, or a counter */
{
	const uint32_t flag = once_in(2) ? FLAG : LINE_FLAG, counter = once_in(2) ? FRAMES : LINES;
	const unsigned times = many(1, 6), kind = below(12);
	uint32_t top, again, over;

	words2(0x3c3c, times - 1);			/* MOVE.W #,D6: so often */
	lea(3, 0xff0000 | flag);
	again = code;
	if (once_in(3))
		some();
	words2(0x4278, flag);				/* CLR.W */
	words2(0x3038, counter);			/* MOVE.W ,D0 */
	top = code;
	switch (kind) {
	case 0: words2(0x4a78, flag); jump_to(EQ, top); break;				/* TST.W */
	case 1: words2(0xb078, counter); jump_to(EQ, top); break;			/* CMP.W ,D0 */
	case 2: words2(0x3238, counter); word(0xb041); jump_to(EQ, top); break;		/* MOVE.W ,D1  CMP.W D1,D0 */
	case 3: words2(0x0813, 0); jump_to(EQ, top); break;				/* BTST #0,(A3) */
	case 4: word(0x4a53); word(0x4e71); word(0x4a53); jump_to(EQ, top); break;	/* TST.W (A3)  NOP */
	/* the frame interrupt leads out */
	case 5: word(0x4e71); jump_to(T, top); break;
	case 6: words2(0x5278, COUNT); words2(0x4a78, flag); jump_to(EQ, top); break;	/* it writes */
	case 7: word(0x5282); words2(0x4a78, flag); jump_to(EQ, top); break;		/* it counts */
	case 8:									/* a call: it writes the stack */
		over = jump_on(T);
		top = code;
		word(0x4a53);
		word(0x4e75);
		land(over);
		over = code;
		words2(0x6100, top - code - 2);
		words2(0x4a78, flag);
		jump_to(EQ, over);
		break;
	case 9: words2(0x3438, counter); words2(0x0242, many(1, 7)); jump_to(NE, top); break;	/* ANDI.W #,D2 */
	case 10:
		registers();
		lea(3, 0xff0000 | flag);
		top = code;
		for (unsigned k = many(1, 8); k--; )
			some();
		words2(0x4a78, flag);
		jump_to(EQ, top);
		break;
	default:									/* STOP */
		words2(0x4e72, 0x2000 | below(6) << 8 | below(32));
		words2(0x4a78, flag);
		jump_to(EQ, top);
	}
	if (once_in(2))
		some();
	words2(0x51ce, again - code - 2);		/* DBF D6 */
}
static void poll(void)
{
	static const uint32_t chips[] = {
		0xc00004, 0xc00004, 0xc00004, 0xc00005, 0xc00005, 0xc00006, 0xc00008, 0xc00008, 0xc00009, 0xc0000a,
		0xc0000c, 0xa04000, 0xa04000, 0xa04002, 0xa11100, 0xa10003, 0xc00010,
	};
	static const uint8_t bits[] = { 0, 1, 1, 2, 2, 2, 3, 3, 3, 5, 6, 7, 7, 7, 8, 9 },
	compare[] = { 2, 3, 4, 5, 6, 6, 7, 7, 12, 13, 14, 15 };
	const unsigned kinds = below(11), kind = kinds > 6 ? 2 : kinds;		/* CMP has many conditions */
	const int sign = kinds > 8;			/* until the sign of the V counter changes */
	const uint32_t a = sign || (kind == 2 && once_in(2)) ? 0xc00008 : chips[below(sizeof(chips) / sizeof(*chips))];
	const unsigned n = below(6), m = (n + many(1, 5)) % 6, r = below(6), way = below(3),
	size = a & 1 || (!sign && once_in(3)) ? 1 : 2;
	const unsigned ea = way == 0 ? 0x10 | r : way == 1 ? 0x28 | r : 0x39, d = (once_in(2) ? 0 : 8) + 2 * below(4);
	unsigned bit = bits[below(sizeof(bits))], condition = once_in(2) ? NE : EQ;
	uint32_t top, over = 0;

	if (a == 0xa11100 || a >> 8 == 0xa040 || once_in(6)) {
		word_long(0x33fc, 0x01000000 | 0xa1);	/* MOVE.W #$100,$A11100 */
		word(0x1100);
	}
	lea(r, (once_in(3) ? 0xff000000 : 0) | (way == 1 ? a - d : a));
	word_long(0x203c | n << 9, sign ? 0 - below(2) : once_in(2) ? below(256) : kind == 2 ? below(0x10000) : any());
	moveq(m, (int)bit + (once_in(4) ? 32 : 0));
	if (once_in(3))
		over = jump_on(once_in(2) ? T : many(2, 15));
	if (once_in(6))					/* the jump goes farther back */
		word(0x4e71);
	top = code;
	if (once_in(8))
		word(0x4e71);
	if (over)
		land(over);
	if (kind == 0) {				/* BTST #,<ea> */
		words2(0x0800 | ea, bit);
	} else if (kind == 1) {				/* TST */
		word((size == 2 ? 0x4a40 : 0x4a00) | ea);
	} else if (kind == 2) {				/* CMP */
		word((size == 2 ? 0xb040 : 0xb000) | n << 9 | ea);
		condition = sign ? many(12, 15) : compare[below(sizeof(compare))];
	} else {					/* MOVE */
		word((size == 2 ? 0x3000 : 0x1000) | n << 9 | ea);
	}
	if (way == 1)
		word(d);
	else if (way == 2)
		words2(a >> 16, a);
	if ((kind == 1 || kind == 3) && !once_in(3))
		condition = once_in(2) ? PL : MI;
	if (kind == 4)
		words2(0x0800 | n, bit);		/* BTST #,D */
	if (kind == 5)
		word(0x0100 | m << 9 | n);		/* BTST D,D */
	if (kind == 6)
		/* ANDI */
		words2((size == 2 ? 0x0240 : 0x0200) | n,
		       once_in(8) ? any() : 1u << bit | (once_in(3) ? 1u << below(16) : 0));
	if (once_in(12))
		word(0x4e71);
	if (once_in(12))
		condition = below(16);
	jump_to(condition == 1 ? T : condition, top);
}
static void block_poll(void)			/* the same for a chip */
{
	for (unsigned k = many(1, 4); k--; )
		poll();
	for (unsigned k = below(4); k--; )
		some();
}
static void set(unsigned r, unsigned v)		/* a register of the picture chip */
{
	if (once_in(3)) {
		words3(0x33fc, 0x8000 | r << 8 | (v & 0xff), 0x00c0);
		word(0x0004);
	} else if (once_in(2)) {				/* MOVE.L #,$C00002: the second word goes there */
		words3(0x23fc, any(), 0x8000 | r << 8 | (v & 0xff));
		words2(0x00c0, 0x0002);
	} else {
		words2(0x38bc, 0x8000 | r << 8 | (v & 0xff));		/* MOVE.W #,(A4) */
	}
}
static void ports(void)				/* A4: control, A5: data */
{
	const uint32_t high = once_in(3) ? 0xff000000 : 0;

	lea(4, high | (CONTROL + (once_in(8) ? 2 : 0)));
	lea(5, high | (DATA + (once_in(8) ? 2 : 0)));
}
/* the address of the next access: VRAM, CRAM or VSRAM, to write or to read */
static int calm;				/* they start no DMA */
static void aim(unsigned kinds)
{
	static const uint8_t what[] = { 1, 1, 1, 3, 5, 0, 8, 4 };
	const unsigned cd = what[below(kinds)] | (kinds == 5 && once_in(4) && !calm ? 0x20 : 0),
	a = cd & 7 && (cd & 7) != 1 ? 2 * below(64) : any() & 0xffff;

	/* MOVE.L #,(A4) */
	word_long(0x28bc, (uint32_t)(cd & 3) << 30 | (a & 0x3fff) << 16 | (cd >> 2) << 4 | a >> 14);
}
static void block_ports(void)
{
	ports();
	set(15, once_in(4) ? any() : 2);
	for (unsigned rows = many(1, 5); rows--; ) {
		/* MOVE.W, MOVE.L */
		const unsigned from = below(4), size = once_in(2) ? 0x3000 : 0x2000, to = once_in(8) ? 4 : 5;
		const unsigned ea = once_in(6) ? 0x28 | from : once_in(12) ? many(0, 7) : 0x18 | from;
		uint32_t top;

		aim(once_in(5) ? 8 : 5);
		lea(from, once_in(8) ? place() : once_in(12) ? 0xffffffe0 + 2 * below(16) : once_in(12) ?
		    cart.plain - 2 * below(24) : 0xff0000 + 2 * below(0x5000));
		if (once_in(3)) {				/* a loop with the run in it */
			words2(0x3c3c, below(20));
			top = code;
		} else {
			top = 0;
		}
		for (unsigned k = once_in(4) ? many(1, 60) : many(1, 9); k--; ) {
			word(size | to << 9 | 0x80 | ea);
			if (ea >> 3 == 5)
				word(2 * k);
		}
		if (once_in(4))
			word(0x3015);				/* MOVE.W (A5),D0 */
		if (top)
			words2(0x51ce, top - code - 2);
	}
}
static void block_set(void)
{
	ports();
	for (unsigned n = many(1, 6); n--; )
		switch (below(8)) {
		case 0: case 1: set(0, 4 | (once_in(2) ? 0x10 : 0) | (once_in(16) ? 2 : 0)); break;
		case 2: case 3: set(1, 4 | (once_in(4) ? 0 : 0x40) | (once_in(4) ? 0 : 0x20) | (once_in(3) ? 0x10 : 0) |
				    (once_in(3) ? 8 : 0)); break;
		case 4: case 5: set(10, once_in(3) ? 0 : once_in(2) ? below(16) : any()); break;
		case 6: set(12, once_in(2) ? 0x81 : any()); break;
		default: {
			const unsigned r = below(20);

			set(r, r == 1 ? 0x64 : any());
		}
		}
	for (unsigned n = below(6); n--; )
		some();
}
static void block_dma(void)
{
	const unsigned kind = below(4), n = once_in(5) ? many(1, 0x1200) : many(1, once_in(2) ? 12 : 200);
	const uint32_t from = (once_in(2) ? 0xff0000 + 2 * below(0x7000) : 2 * below(cart.plain / 2)) >> 1;

	ports();
	set(1, 0x74 & (once_in(8) ? ~0x10u : ~0u));
	set(15, once_in(4) ? any() : 2);
	word_long(0x28bc, 0x93009400 | (n & 0xff) << 16 | n >> 8);
	word_long(0x28bc, 0x95009600 | (from & 0xff) << 16 | (from >> 8 & 0xff));
	set(23, kind == 2 ? 0x80 : kind == 3 ? 0xc0 : from >> 16 & 0x7f);
	if (kind == 3) {
		word_long(0x28bc, (any() & 0x3fff) << 16 | 0xc0 | below(4));
	} else {
		const unsigned a = any() & 0xffff, cd = kind == 1 && once_in(2) ? once_in(2) ? 3 : 5 : 1;

		word_long(0x28bc, (uint32_t)(cd & 3) << 30 | (a & 0x3fff) << 16 | (cd >> 2) << 4 | 0x80 | a >> 14);
	}
	if (kind == 2)
		words2(0x3abc, any());				/* MOVE.W #,(A5) */
	if (once_in(2)) {					/* until it is over */
		words3(0x082c, 1, 1);				/* BTST #1,1(A4) */
		word(0x66f8);
	}
	set(23, 0);
}
/* LD SP  IM 1  EI  HALT, and LD B  DJNZ until almost a picture is over, LD A,93  LD (7F04),A and so on: a DMA */
#define DMA_IN_TIME "\x31\x00\x20\xed\x56\xfb\x76\x0e\x11\x06\x00\x10\xfe\x0d\x20\xf9\x06\xc8\x10\xfe" \
		    "\x3e\x93\x32\x04\x7f\x3e\x41\x32\x04\x7f\x3e\x80\x32\x04\x7f\x18\xe0"
enum { DMA_WHEN = 17 };
static void block_z80(void)
{
	/* it reads and writes its window; waits for its interrupt; plays the FM chip; the PSG; counts; asks the
	 * picture chip; writes to the work memory; starts DMAs of 147 words; starts one just before its next
	 * interrupt */
	static const char *const programs[] = {
		"\x21\x00\x80\x7e\x32\x00\x1f\x23\xcb\xfc\x18\xf7", "\xed\x56\xfb\x76\x21\x00\x1f\x34\x18\xf9",
		"\x3a\x00\x40\x07\x38\xfa\x3e\x28\x32\x00\x40\x3e\xf0\x32\x01\x40\x18\xee",
		"\x3e\x91\x32\x11\x7f\xc6\x13\x18\xf9",
		"\x21\x00\x1f\x34\x18\xfd", "\x3a\x04\x7f\x32\x00\x1f\x18\xf8", "\x21\x00\x90\x34\x2c\x18\xfc",
		"\x3e\x93\x32\x04\x7f\x3e\x41\x32\x04\x7f\x3e\x80\x32\x04\x7f\x10\xfe\x18\xed",
		DMA_IN_TIME,
	};
	static const uint8_t length[] = { 12, 10, 18, 9, 6, 8, 7, 19, 37 };
	const unsigned which = once_in(3) ? 7 + below(2) : below(7),
	bank = which > 6 && once_in(2) ? 0 : once_in(3) ? below(512) : once_in(2) ? 0x1c0 + below(64) :
	below(cart.plain >> 15);

	if (which > 6) {
		ports();
		set(1, once_in(2) ? 0x54 : 0x74);	/* the frame interrupt is not for the 68000 */
		set(20, 0);
		set(21, any());
		set(23, once_in(2) ? 0x7f : 0);
	}
	word_long(0x33fc, 0x01000000 | 0xa1);			/* the bus, and it runs */
	word(0x1100);
	word_long(0x33fc, 0x01000000 | 0xa1);
	word(0x1200);
	words3(0x0839, 0, 0x00a1);				/* BTST #0,$A11100 */
	word(0x1100);
	word(0x66f6);
	lea(0, 0xa00000);
	for (unsigned i = 0; i < length[which]; i++)
		/* MOVE.B #,(A0)+ */
		words2(0x10fc, which == 8 && i == DMA_WHEN ? 180 + below(40) : (uint8_t)programs[which][i]);
	words3(0x13fc, 0xfb, 0x00a0);
	word(0x0038);
	words3(0x13fc, 0xc9, 0x00a0);
	word(0x0039);
	word_long(0x203c, bank);
	lea(1, 0xa06000);
	moveq(1, 8);
	word(0x1280);						/* MOVE.B D0,(A1)  LSR.W #1,D0  DBF D1 */
	word(0xe248);
	words2(0x51c9, (uint32_t)-6);
	word_long(0x33fc, 0x000000a1);				/* reset, and let it go */
	word(0x1200);
	word(0x4e71);
	word_long(0x33fc, 0x01000000 | 0xa1);
	word(0x1200);
	if (!once_in(4)) {
		word_long(0x33fc, 0x000000a1);
		word(0x1100);
	}
}
static void block_chips(void)
{
	static const uint32_t chips[] = { 0xa04000, 0xa04001, 0xa04002, 0xa04003, 0xc00011, 0xa10003, 0xa10005,
					  0xa10009, 0xa1000b, 0xa11100, 0xa11200, 0xa130f1, 0xa06000, 0xa01f00,
		0xa01000, 0xc00000, 0xc00004, 0xc00008, 0xc0001c, 0xa07f11, 0xa14000, 0x200001, 0x200000, 0xa10001 };

	for (unsigned n = many(2, 12); n--; ) {
		const uint32_t a = once_in(12) ? 0xa00000 + below(0x400000) :
		chips[below(sizeof(chips) / sizeof(*chips))];
		const unsigned size = a & 1 ? 0x1000 : once_in(3) ? 0x2000 : once_in(2) ? 0x3000 : 0x1000, r = below(8);

		if (once_in(2))
			moveq(r, (int)any());
		if (once_in(2))
			word_long(size | 0x03c0 | r, a);	/* MOVE D,<a> */
		else
			word_long(size | r << 9 | 0x39, a);	/* MOVE <a>,D */
		/* a chip is read, and then the address to write to is odd */
		if (once_in(16)) {
			lea(r & 3, place() | 1);
			word_long((once_in(2) ? 0x2000 : 0x3000) | (r & 3) << 9 | (once_in(2) ? 0x80 : 0x100) | 0x39,
				  a & ~1u);
		}
		if (once_in(6))
			some();
	}
}
static void block_calls(void)
{
	uint32_t over = jump_on(T), routine[4];

	for (unsigned i = 0; i < 4; i++) {
		const unsigned link = once_in(3), some_registers = any() & 0xfffe;
		unsigned back = 0;

		routine[i] = code;
		if (link)
			words2(0x4e56, 0 - 2 * below(16));		/* LINK A6 */
		else
			words2(once_in(2) ? 0x48e7 : 0x48a7, some_registers);	/* MOVEM ,-(A7) */
		for (unsigned b = 0; b < 16; b++)
			back |= (some_registers >> b & 1) << (15 - b);
		if (i && once_in(2))
			words2(0x6100, routine[below(i)] - code - 2);
		some();
		word_long(0x4879, any());				/* PEA  ADDQ.L #4,A7 */
		word(0x588f);
		if (link)
			word(0x4e5e);
		else
			words2(room[routine[i] >> 1] == 0x48e7 ? 0x4cdf : 0x4c9f, back);
		word(0x4e75);
	}
	land(over);
	for (unsigned n = many(1, 6); n--; ) {
		const uint32_t to = routine[below(4)];

		if (once_in(3) || inside)
			words2(0x6100, to - code - 2);
		else if (once_in(2))
			word_long(0x4eb9, to);
		else
			lea(2, to), word(0x4e92);
		if (once_in(3))
			some();
	}
	if (once_in(2) && !inside)
		word_long(0x4ef9, code + 6);
}
static void block_exceptions(void)
{
	registers();
	for (unsigned n = many(1, 6); n--; )
		switch (below(9)) {
		case 0: word(0x4e40 | below(16)); break;			/* TRAP */
		case 1: word(0x4afc); break;
		case 2: words2(0x80fc | below(7) << 9 | below(2) << 8, 0); break;	/* DIVU, DIVS #0 */
		case 3: words2(0x41bc | below(7) << 9, below(100)); break;	/* CHK */
		case 4: word((once_in(2) ? 0xa000 : 0xf000) | below(4096)); break;
		case 5: words2(0x44fc, below(32)); word(0x4e76); break;		/* TRAPV */
		case 6: word_long(0x3039, 0xff0001 + 2 * below(100)); break;	/* it leads to the next block */
		case 7: word(0x4e70); break;					/* RESET */
		default: some(); break;
		}
}
static void block_status(void)
{
	const unsigned mask = below(8) << 8;

	words2(0x46fc, 0x2000 | mask | below(32));		/* MOVE #,SR */
	for (unsigned n = below(5); n--; )
		some();
	words2(once_in(2) ? 0x007c : 0x0a7c, below(8) << 8 | below(32));	/* ORI, EORI */
	some();
	words2(0x027c, 0xf8ff);
	if (once_in(3)) {
		word(0x40e7);					/* MOVE SR,-(A7) */
		words2(0x46fc, 0x2700);
		some();
		word(0x46df);					/* MOVE (A7)+,SR */
	}
	if (once_in(5))
		words2(0x46fc, once_in(2) ? 0xa000 : 0x0000);	/* traced; the user */
	for (unsigned n = below(4); n--; )
		some();
	if (once_in(3))
		words2(0x4e72, 0x2000 | below(5) << 8);
}
/* the words behind the one that writes them, or before */
static void block_itself(void)
{
	static const uint16_t harmless[] = { 0x4e71, 0x7001, 0x5240, 0x4a41, 0x4640, 0x4842 };
	const int d = once_in(2) ? 4 : 2 * (int)below(8) - 4;		/* 4: the word behind the one that writes */

	words2(0x41fa, (uint32_t)d + 4);			/* LEA d(PC),A0 */
	words2(0x303c, harmless[below(6)]);
	switch (below(5)) {
	case 0: word(0x3080); break;				/* MOVE.W D0,(A0) */
	case 1: word(0x30c0); word(0x30c0); break;
	case 2: word(0x3100); break;
	case 3: word_long(0x20bc, 0x4e715241); break;		/* MOVE.L #,(A0) */
	default: word(0x4290 - 0x40 * below(2)); break;		/* CLR (A0): ORI.B #0,D0 */
	}
	for (int i = 0; i < 8; i++)
		word(harmless[below(6)]);
}
static void block_banks(void)
{
	const unsigned piece = many(1, 7);

	if (once_in(2) && !inside) {
		words2(0x103c, below(12));			/* MOVE.B #,D0  MOVE.B D0,$A130Fx */
		word_long(0x13c0, 0xa130f1 + 2 * piece);
	}
	if ((piece + 1) << 19 <= cart.size) {
		lea(1, once_in(2) && !inside ? 0xa130f1 + 2 * piece : 0xff8000);
		words2(0x103c, many(1, 9));			/* another one that has the routines */
		word_long(0x4eb9, piece << 19 | 0x60000);
	}
}
static void block_in_ram(void);
static void block(void)
{
	static void (*const blocks[])(void) = {
		block_straight, block_loop, block_loop, block_delay, block_wait, block_wait, block_wait, block_poll,
		block_poll, block_poll, block_ports, block_ports, block_ports,
		block_set, block_set, block_dma, block_z80, block_z80, block_chips, block_calls, block_exceptions, block_status,
		block_itself, block_banks, block_in_ram, block_in_ram, block_in_ram,
	};

	blocks[below(sizeof(blocks) / sizeof(*blocks))]();
}
/* a routine is copied to the work memory and called there */
static void block_in_ram(void)
{
	uint32_t over, from, to = (once_in(2) ? 0xffff0000 : 0xff0000) | (RAM_CODE + 2 * below(0x800)), n;

	if (inside)
		return;
	inside = 1;
	over = jump_on(T);
	from = code;
	for (n = many(1, 3); n--; )
		once_in(4) ? block_itself() : once_in(2) ? block_dma() : block();	/* games begin DMA here */
	word(0x4e75);
	inside = 0;
	land(over);
	lea(0, from);
	lea(1, to);
	words2(0x303c, (code - from) / 2);
	word(0x32d8);						/* MOVE.W (A0)+,(A1)+ */
	words2(0x51c8, (uint32_t)-4);
	word_long(0x4eb9, to);
}
/* what the interrupts and exceptions lead to; the vectors */
static void handlers(void)
{
	uint32_t same, out, next, skip, back;

	next = code;						/* no way back: the next block */
	words2(0x2078, NEXT_BLOCK);				/* MOVEA.L ,A0  JMP (A0) */
	word(0x4ed0);
	/* behind the word that was the reason; as the supervisor */
	skip = code;
	words2(0x54af, 2);					/* ADDQ.L #2,2(A7)  ORI.W #$2000,(A7) */
	words2(0x0057, 0x2000);
	back = code;
	word(0x4e73);
	for (unsigned i = 2; i < 64; i++)
		put32(4 * i, i < 4 ? next : i == 4 || i == 8 || i == 10 || i == 11 ? skip : back);

	put32(4 * 30, code);					/* the frame */
	words2(0x5278, FRAMES);
	words2(0x50f8, FLAG);
	word(0x3f00);
	words2(0x3038, PROGRESS);
	words2(0xb078, LAST);
	same = jump_on(EQ);
	words2(0x31c0, LAST);
	words2(0x4278, STUCK);
	out = jump_on(T);
	land(same);
	words2(0x5278, STUCK);
	words3(0x0c78, many(2, 3), STUCK);
	same = jump_on(CS);
	words2(0x4278, STUCK);
	words3(0x2f78, NEXT_BLOCK, 4);				/* MOVE.L ,4(A7) */
	land(same);
	land(out);
	if (once_in(3)) {					/* register 10 gets another value in each picture */
		words2(0x5038 | below(8) << 9, REG10 + 1);	/* ADDQ.B #,REG10+1  MOVE.W REG10,CONTROL */
		word_long(0x33f8, (uint32_t)REG10 << 16 | 0xc0), word(4);
	}
	if (once_in(2)) {
		words2(0x48e7, 0xfffe);
		if (once_in(2))
			block_ports();
		if (once_in(2))
			straight(many(1, 6));
		words2(0x4cdf, 0x7fff);
	}
	word(0x301f);
	word(0x4e73);

	put32(4 * 28, code);					/* a line */
	words2(0x5278, LINES);
	words2(0x50f8, LINE_FLAG);
	if (once_in(3)) {
		words3(0x33fc, once_in(2) ? 0x8700 | below(64) : 0x8a00 | below(32), 0x00c0);
		word(0x0004);
	}
	if (once_in(4))
		word_long(0x33f8, LINES << 16 | 0xc0), word(0);	/* MOVE.W ,$C00000 */
	if (once_in(4))
		word_long(0x31f9, 0x00c00008), word(0x8000);
	word(0x4e73);
}
static void program(void)
{
	const uint32_t base = once_in(4) && cart.plain >= 0x100000 ? 0x80000 - 0x1000 : 0x400;
	const unsigned blocks = many(3, 14);
	uint32_t first = 0, next = 0;

	for (uint32_t k = 1; (k + 1) << 19 <= cart.size; k++) {	/* routines for block_banks() */
		code = k << 19 | 0x60000;
		word(0x1280);				/* MOVE.B D0,(A1): it can exchange itself.  All begin like this */
		for (unsigned n = below(4); n--; )
			word(0x4e71);
		moveq(below(7), (int)k);
		if (once_in(2)) {
			words2(0x4278, LINE_FLAG);
			words2(0x4a78, LINE_FLAG);
			word(0x67fa);
		}
		word(0x4e75);
	}
	inside = 0;
	code = base;
	handlers();
	put32(0, 0xfff000);
	put32(4, code);
	word_long(0x23fc, 0);					/* MOVE.L #next,NEXT_BLOCK */
	next = code - 4;
	word(0xffff);
	word(NEXT_BLOCK);
	words3(0x31fc, 0x8a00 | below(64), REG10);		/* MOVE.W #,REG10 */
	ports();
	set(0, 4 | (once_in(2) ? 0x10 : 0));
	set(1, 0x74);
	set(10, once_in(3) ? 0 : below(230));
	set(12, once_in(2) ? 0x81 : 0);
	set(15, 2);
	for (unsigned i = 0; i < blocks; i++) {
		if (!i)
			first = code;
		put32(next, code);
		words2(0x46fc, 0x2000 | (once_in(6) ? below(6) << 8 : 0));
		words2(0x4ff8, STACK);				/* LEA ,A7 */
		word_long(0x23fc, 0);
		next = code - 4;
		words2(0xffff, NEXT_BLOCK);
		words2(0x5278, PROGRESS);
		block();
	}
	put32(next, first);
	word_long(0x4ef9, first);
}
/* which operation words are there?  The simple one shall say it */
static void find_words(void)
{
	uint32_t line_at;

	put32(16, 0x300);
	power();
	for (unsigned op = 0; op < 65536; op++) {
		m68k_t *c = &sm.cpu;

		put(0x400, op);
		for (unsigned i = 1; i < 5; i++)
			put(0x400 + 2 * i, 0x1000);
		for (unsigned i = 0; i < 8; i++) {
			c->d[i] = 2;
			c->a[i] = 0xff1000;
		}
		c->pc = 0x400;
		c->sr = 0x2700;
		c->next[0] = (uint16_t)op;
		c->next[1] = 0x1000;
		c->stopped = c->halted = c->trace = 0;
		line_at = sm.vdp.line_at;
		sm.vdp.frame_done = 0;
		s_side_turn(&line_at);
		exists[op] = c->pc != 0x300;
	}
	/* the simple one has drawn meanwhile.  A picture that is over before it has begun draws nothing */
	md_width = s_md_width;
	md_lines = s_md_lines;
	memcpy(md_picture, s_md_picture, sizeof(md_picture));
}
/* a loop, or some, from a random moment on.  Everything but the clock and the picture chip is new for each case */
static int test_loops(unsigned n, uint64_t seed)
{
	static void (*const loops[])(void) = { block_wait, block_wait, block_poll, block_poll, block_poll, block_delay,
					       block_loop };
	unsigned long turns = 0;
	uint32_t top = 0;

	md_blind = s_md_blind = calm = 1;
	for (unsigned k = 0; k < n; k++) {
		const int z80_dma = k / 512 % 4 == 2;		/* but the Z80 does: see block_z80() */
		m68k_t *c = &md.cpu;
		uint32_t line_at, s_line_at, end, wide = 1u << many(6, 17), t;

		alarm(120);
		if (k % 512 == 0) {
			chance = (seed * 0x9e3779b97f4a7c15u + k) | 1;
			cartridge((int)((k / 512 + seed) % BOARDS));
			if (!k)
				find_words();
			cart.pal = s_side_cart()->pal = (uint8_t)once_in(4);
			inside = 0;
			code = 0x400;
			handlers();
			top = code;
			power();
			for (unsigned i = 0; i < 0x6000; i++)
				md.ram[i] = (uint16_t)any();
			for (unsigned i = 0; i < 80; i++) {		/* sprites are a part of the status */
				md.vdp.sat[i][0] = (uint16_t)(0x80 + below(240));
				md.vdp.sat[i][1] = (uint16_t)((any() & 0xf00) | (i + 1) % 80);
				md.vram[i * 4 + 3] = (uint16_t)(0x80 + below(320));
			}
			md.vdp.reg[1] = 0x64;
			md.vdp.reg[12] = once_in(2) ? 0x81 : 0;
			md.z80_reset = md.z80_bus = 0;
			if (z80_dma) {
				memcpy(md.zram, DMA_IN_TIME, sizeof(DMA_IN_TIME));
				md.zram[DMA_WHEN] = (uint8_t)(180 + below(40));
				md.zram[0x38] = 0xfb;
				md.zram[0x39] = 0xc9;
			}
			again(&md);
		}
		code = top;
		do
			loops[below(sizeof(loops) / sizeof(*loops))]();
		while (once_in(3));
		end = code;
		word(0x60fe);
		if (code > 0x7000 || cart.plain < 0x8000) {
			printf("no room\n");
			return 2;
		}
		for (unsigned i = 0; i < 8; i++) {
			c->d[i] = number();
			c->a[i] = 0xff0000 + 2 * below(0x5000);
		}
		c->a[7] = STACK;
		c->sr = (uint16_t)(0x2000 | (once_in(3) ? 0x700 : below(8) << 8) | below(32));
		c->pc = top;
		c->next[0] = md_word(top);
		c->next[1] = md_word(top + 2);
		c->stopped = c->halted = c->trace = 0;
		md.ram[NEXT_BLOCK >> 1] = sm.ram[NEXT_BLOCK >> 1] = 0;
		md.ram[(NEXT_BLOCK >> 1) + 1] = sm.ram[(NEXT_BLOCK >> 1) + 1] = (uint16_t)end;
		if (once_in(4))
			md.vdp.reg[0] ^= 0x10;
		if (once_in(4))
			md.vdp.reg[1] ^= 0x20;
		md.vdp.reg[1] = (uint8_t)((md.vdp.reg[1] & ~0x10) | (z80_dma ? 0x10 : 0));
		if (z80_dma)
			md.z80_bus = 0;			/* the loop before may have taken it */
		if (once_in(4))
			md.vdp.reg[10] = (uint8_t)(once_in(2) ? below(8) : any());
		memcpy(&sm.cpu, &md.cpu, offsetof(md_t, sram) - offsetof(md_t, cpu));
		vdp_loaded();
		s_vdp_loaded();
		cpu_begin();
		line_at = s_line_at = md.vdp.line_at;
		for (t = 0; t < 100 && c->pc != end; t++) {
			const m68k_t was = *c;
			const uint32_t clock = md.clock;

			if (z80_dma)				/* never 65536 words, if something came between */
				md.vdp.reg[19] = sm.vdp.reg[19] |= 1;

			most = many(1, wide);
			if (!turn(&line_at, &s_line_at, 1) || (!(t & 63) && differ(0))) {
				differ(0);
				printf("loop %u of seed %llu, turn %u, %u clocks\n", k, (unsigned long long)seed, t, most);
				show("before", &was, clock);
				show("is", &md.cpu, md.clock);
				show("simple", &sm.cpu, sm.clock);
				show_program(was.pc);
				return 1;
			}
			if (md.vdp.frame_done) {
				side_over();
				s_side_over();
				cpu_begin();
			}
		}
		turns += t;
		if (differ(0)) {
			printf("loop %u of seed %llu, at its end\n", k, (unsigned long long)seed);
			return 1;
		}
	}
	printf("%u loops in %lu turns: all the same\n", n, turns);
	return 0;
}
static int test_programs(unsigned programs, uint64_t seed, unsigned first)
{
	enum { PICTURES = 12 };
	static md_t old;
	unsigned long pictures = 0;

	for (unsigned k = first; k < first + programs; k++) {
		int kept = 0;

		if (k == first || k % 32 == 0) {
			chance = (seed * 0x9e3779b97f4a7c15u + k / 32) | 1;
			cartridge((int)(k / 32 % BOARDS));
			if (k == first)
				find_words();
		}
		chance = (seed * 0xd1342543de82ef95u + k * 0x9e3779b97f4a7c15u) | 1;
		for (unsigned i = 0; i < 8; i++)
			any();
		program();
		cart.pal = s_side_cart()->pal = (uint8_t)once_in(4);
		power();
		for (unsigned i = 0; i < 0x6000; i++)
			md.ram[i] = (uint16_t)any();
		if (once_in(2)) {				/* many sprites, one over the other */
			for (unsigned i = 0; i < sizeof(md.vram) / 2; i++)
				md.vram[i] = (uint16_t)any();
			for (unsigned i = 0; i < 80; i++) {
				md.vdp.sat[i][0] = (uint16_t)(0x80 + below(240));
				md.vdp.sat[i][1] = (uint16_t)(any() & 0xf00) | (uint16_t)((i + 1) % 80);
			}
		}
		equal();
		vdp_loaded();
		s_vdp_loaded();
		for (unsigned i = 0; i < PICTURES; i++) {
			alarm(120);
			md_blind = s_md_blind = once_in(3);
			md.pressed[0] = sm.pressed[0] = (uint16_t)(any() & 0xfff);
			if (once_in(6))				/* the Z80 has started a DMA that is not over */
				md.bus_end = sm.bus_end = md.clock + below(20 * MCLK_LINE);
			if (once_in(30))			/* and it was so long that this picture is over, too */
				md.vdp.frame_done = sm.vdp.frame_done = 1;
			if (once_in(12)) {
				old = md;
				kept = 1;
			} else if (kept && once_in(12)) {
				md = old;
				equal();
				vdp_loaded();
				s_vdp_loaded();
			}
			if (picture(once_in(6))) {
				printf("program %u of seed %llu, picture %u\n", k, (unsigned long long)seed, i);
				return 1;
			}
			pictures++;
		}
	}
	printf("%lu pictures of %u programs: all the same\n", pictures, programs);
	return seen_all();
}

/* Operation words by chance, everywhere.  Most of them exist, and the vectors lead to them too, some to odd
 * addresses */
static uint16_t some_word(void)
{
	uint16_t op = (uint16_t)any();

	while (!once_in(4) && !exists[op])
		op = (uint16_t)any();
	return op;
}
static int test_soups(unsigned soups, uint64_t seed, unsigned first)
{
	unsigned long pictures = 0;
	m68k_t *c = &md.cpu;

	for (unsigned k = first; k < first + soups; k++) {
		if (k == first || k % 32 == 0) {
			chance = (seed * 0x9e3779b97f4a7c15u + k / 32) | 1;
			cartridge((int)(k / 32 % BOARDS));
			if (k == first)
				find_words();
			chance = (seed * 0x9e3779b97f4a7c15u + k / 32) | 1;
			for (uint32_t a = 0x200; a < cart.size; a += 2)
				put(a, some_word());
		}
		chance = (seed * 0xd1342543de82ef95u + k * 0x9e3779b97f4a7c15u) | 1;
		for (unsigned i = 0; i < 8; i++)
			any();
		for (unsigned i = 2; i < 64; i++)
			put32(4 * i, somewhere() | once_in(20) | (once_in(4) ? any() << 24 : 0));
		cart.pal = s_side_cart()->pal = (uint8_t)once_in(4);
		power();
		for (unsigned i = 0; i < 0x8000; i++)
			md.ram[i] = some_word();
		for (unsigned i = 0; i < 0x2000; i++)
			md.zram[i] = (uint8_t)any();
		md.z80_reset = md.z80_bus = 0;
		md.vdp.reg[0] = 0x14;
		md.vdp.reg[1] = 0x74;
		for (unsigned i = many(2, 12); i--; pictures++) {
			alarm(120);
			for (unsigned r = 0; r < 8; r++) {
				if (once_in(2))
					c->d[r] = number();
				if (once_in(2))
					c->a[r] = address(0);
			}
			if (!once_in(8))
				c->a[7] = 0xff0000 + 2 * below(0x8000);
			if (!once_in(8))
				c->other = 0xff0000 + 2 * below(0x8000);
			if (!once_in(4))
				c->sr = (uint16_t)((any() & 0x71f) | 0x2000);
			c->halted = c->stopped = c->busy = 0;
			goes_on(somewhere() | (once_in(4) ? 0xff000000 : 0));
			shake();
			md_blind = s_md_blind = !once_in(3);
			if (picture(once_in(12))) {
				printf("soup %u of seed %llu, %u pictures before its end\n", k,
				       (unsigned long long)seed, i);
				return 1;
			}
		}
	}
	printf("%lu pictures of %u soups: all the same\n", pictures, soups);
	return 0;
}

/* what a program does to the picture chip where a line begins */
static void edge_program(void)
{
	lea(4, CONTROL);
	lea(5, DATA);
	for (unsigned i = many(1, 14); i--; )
		switch (below(13)) {
		case 0: set(0, 4 | (once_in(2) ? 0x10 : 0)); break;
		case 1: set(1, 0x44 | (once_in(2) ? 0x20 : 0) | (once_in(3) ? 8 : 0)); break;
		case 2: set(10, below(4)); break;
		case 3: case 4: case 5: set(12, once_in(2) ? 0x81 : 0); break;
		case 6: words2(0x46fc, 0x2000 | below(8) << 8 | below(32)); break;
		case 7: word_long(0x203c, below(12)), words2(0x51c8, (uint32_t)-2); break;
		case 8: words3(0x3039, 0xc0, once_in(2) ? 4 : 8); break;
		case 9: words2(0x4a78, FLAG), jump_to(EQ, code - 4); break;
		case 10: words3(0x082c, 3, 1), jump_to(once_in(2) ? EQ : NE, code - 6); break;
		case 11: some(); break;
		default:
			for (unsigned j = many(1, 20); j--; )
				word(0x4e71);
		}
}
void s_vdp_to(uint32_t clock);
static int test_edges(unsigned n, uint64_t seed)
{
	unsigned long turns = 0;
	uint32_t top = 0;

	md_blind = s_md_blind = calm = 1;
	for (unsigned k = 0; k < n; k++) {
		const int z80_dma = k / 256 % 3 == 2;
		m68k_t *c = &md.cpu;
		vdp_t *v = &md.vdp;
		uint32_t line_at, s_line_at, end, t;
		unsigned line, last;

		alarm(120);
		if (k % 256 == 0) {
			chance = (seed * 0x9e3779b97f4a7c15u + k) | 1;
			cartridge((int)((k / 256 + seed) % BOARDS));
			if (!k)
				find_words();
			cart.pal = s_side_cart()->pal = (uint8_t)once_in(4);
			inside = 0;
			code = 0x400;
			handlers();
			top = code;
			power();
			for (unsigned i = 0; i < 0x6000; i++)
				md.ram[i] = (uint16_t)any();
			md.z80_reset = md.z80_bus = 0;
			if (z80_dma) {
				memcpy(md.zram, DMA_IN_TIME, sizeof(DMA_IN_TIME));
				md.zram[0x38] = 0xfb;
				md.zram[0x39] = 0xc9;
			}
		}
		code = top;
		edge_program();
		end = code;
		word(0x60fe);
		for (unsigned i = 0; i < 8; i++) {
			c->d[i] = number();
			c->a[i] = 0xff0000 + 2 * below(0x5000);
		}
		c->a[7] = STACK;
		c->sr = (uint16_t)(0x2000 | (once_in(3) ? 0x700 : below(8) << 8) | below(32));
		goes_on(top);
		c->stopped = c->halted = c->trace = 0;
		md.ram[FLAG >> 1] = md.ram[NEXT_BLOCK >> 1] = 0;
		md.ram[(NEXT_BLOCK >> 1) + 1] = (uint16_t)end;
		v->reg[0] = (uint8_t)(4 | (once_in(2) ? 0x10 : 0));
		v->reg[1] = (uint8_t)(0x44 | (once_in(3) ? 0 : 0x20) | (once_in(3) ? 8 : 0) | (z80_dma ? 0x10 : 0));
		v->reg[10] = (uint8_t)(once_in(2) ? below(4) : any());
		v->reg[12] = once_in(2) ? 0x81 : 0;
		v->reg[19] |= 1;
		v->reg[20] = 0;
		v->hint = once_in(4);
		v->vint = once_in(4);
		v->lines = once_in(4) ? 240 : 224;
		v->lines_left = (uint8_t)below(once_in(2) ? 4 : 256);
		v->frame_done = 0;
		md.stolen = (uint16_t)(once_in(2) ? 0 : below(4000));
		/* the last line of the picture, the one below it, the last one of all, or any */
		last = cart.pal ? 312 : 261;
		line = below(5) < 3 ? v->lines - 1u : once_in(2) ? v->lines : once_in(2) ? last : below(last + 1);
		v->line = (uint16_t)(line ? line - 1 : last);
		v->line_at = md.clock - 3000;
		v->next = v->line_at + MCLK_LINE;
		v->event = 0;				/* a line begins */
		again(&md);
		md.clock = sm.clock = v->next +
				      (once_in(6) ? below(MCLK_LINE) : once_in(2) ? 400 + below(700) : below(120));
		vdp_to(md.clock);
		s_vdp_to(sm.clock);
		v->frame_done = sm.vdp.frame_done = 0;
		md.z80_clock = sm.z80_clock = md.clock;
		cpu_begin();
		line_at = s_line_at = v->line_at;
		for (t = 0; t < 60 && c->pc != end && !c->halted && !v->frame_done; t++) {
			const m68k_t was = *c;
			const uint32_t clock = md.clock;

			most = once_in(4) ? many(1, 3000) : 0;
			if (!turn(&line_at, &s_line_at, 1)) {
				differ(0);
				printf("edge %u of seed %llu, line %u, turn %u, %u clocks\n", k,
				       (unsigned long long)seed, line, t, most);
				show("before", &was, clock);
				show("is", &md.cpu, md.clock);
				show("simple", &sm.cpu, sm.clock);
				show_program(was.pc);
				return 1;
			}
		}
		side_over();
		s_side_over();
		turns += t;
		if (differ(0)) {
			printf("edge %u of seed %llu, at its end\n", k, (unsigned long long)seed);
			return 1;
		}
	}
	printf("%u edges in %lu turns: all the same\n", n, turns);
	return 0;
}

int main(int n, char **arg)
{
	const char *what = n > 1 ? arg[1] : "words";

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!strcmp(what, "words"))
		return test_words(n > 2 ? (unsigned)atoi(arg[2]) : 4096, n > 3 ? strtoull(arg[3], NULL, 0) : 1);
	if (!strcmp(what, "programs"))
		return test_programs(n > 2 ? (unsigned)atoi(arg[2]) : 200, n > 3 ? strtoull(arg[3], NULL, 0) : 1,
				     n > 4 ? (unsigned)atoi(arg[4]) : 0);
	if (!strcmp(what, "loops"))
		return test_loops(n > 2 ? (unsigned)atoi(arg[2]) : 4096, n > 3 ? strtoull(arg[3], NULL, 0) : 1);
	if (!strcmp(what, "soups"))
		return test_soups(n > 2 ? (unsigned)atoi(arg[2]) : 320, n > 3 ? strtoull(arg[3], NULL, 0) : 1,
				  n > 4 ? (unsigned)atoi(arg[4]) : 0);
	if (!strcmp(what, "edges"))
		return test_edges(n > 2 ? (unsigned)atoi(arg[2]) : 4096, n > 3 ? strtoull(arg[3], NULL, 0) : 1);
	if (!strcmp(what, "lists"))
		return test_lists(arg + 2, n - 2);
	if (!strcmp(what, "game") && n > 2)
		return test_game(arg[2], n > 3 ? arg[3] : NULL, n > 4 ? (unsigned)atoi(arg[4]) : 60,
				 n > 5 ? strtoull(arg[5], NULL, 0) : 0);
	return 2;
}
#endif
