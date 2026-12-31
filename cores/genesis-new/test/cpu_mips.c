/* SPDX-License-Identifier: MIT
 *
 * test/cpu_mips.c: the fast 68000 (cpu_mips.py, cpu_mips.h) beside m68k.h, in one program.  test/cpu_mips.sh builds it.
 *
 * The whole Genesis is in it twice: once with the assembly and once, with SIMPLE and all names beginning with s_, without.
 * Both have the same cartridge.  They run the same work, and all that the contract names is compared (md, byte for byte):
 *
 *   words [GROUPS [SEED]]          each of the 65536 operation words by itself, with random registers, memories and flags, the program in the cartridge
 *                                  or in the work memory, addresses that are odd or lead to a chip or to the next words of the program
 *   programs [N [SEED]]            random programs with loops, waiting loops, interrupts, DMA, chips; whole pictures
 *   lists FILE...                  lists of SingleStepTests, as test/m68k.py makes them, as far as this machine has memory at the addresses
 *   game FILE [STATE [PICTURES]]   a cartridge, from power on or from a state of the player
 *
 * No source of an emulator was read for it.
 */
#ifndef SIMPLE
#define CPU_ONE_BY_ONE one_by_one
static int one_by_one;
#endif
#include "../machine.c"
#include <stdio.h>
#include <stdlib.h>

/* ---------------------------------------------------------------- what both sides have */

md_t *side_md(void) { return &md; }
cart_t *side_cart(void) { return &cart; }
/* What genesis_frame() does between two looks at the end of the picture */
void side_turn(uint32_t *line_at)
{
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
}
#ifndef SIMPLE
md_t *s_side_md(void);
cart_t *s_side_cart(void);
void s_side_turn(uint32_t *line_at), s_side_settle(void), s_side_new(void);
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

/* ---------------------------------------------------------------- the cartridge */

static uint16_t *room;
static void put(uint32_t a, uint32_t v) { room[a >> 1] = (uint16_t)v; }
static void put32(uint32_t a, uint32_t v) { put(a, v >> 16); put(a + 2, v); }

enum { BOARD_PLAIN, BOARD_SMALL, BOARD_BANKS, BOARD_MEMORY, BOARD_EEPROM, BOARDS };
static uint8_t *file;
/* random bytes behind a head that makes cart.c choose this board */
static void cartridge(int board)
{
	static const uint32_t sizes[BOARDS] = { 0x100000, 0x40000, 0x500000, 0x300000, 0x300000 };
	uint32_t size = sizes[board];
	const char *why;

	file = realloc(file, size);
	for (uint32_t i = 0; i < size; i++)
		file[i] = (uint8_t)any();
	for (uint32_t i = 0; i + 4 < size; i += 2)	/* nothing that looks like the address of a memory or its switch */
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
	PART(ram), PART(vram), PART(zram), PART(cpu.d), PART(cpu.a), PART(cpu.other), PART(cpu.pc), PART(cpu.sr), PART(cpu.next), PART(cpu.ir), PART(cpu.stopped),
	PART(cpu.halted), PART(cpu.trace), PART(cpu.level), PART(z80), PART(clock), PART(z80_clock), PART(sound_clock), PART(psg_clock), PART(detours), PART(stolen), PART(z80_bus),
	PART(z80_reset), PART(z80_int), PART(z80_bank), PART(open_bus), PART(z80_int_end), PART(bus_end), PART(pad), PART(ports), PART(board), PART(vdp), PART(psg), PART(fm), PART(sram)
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
	printf("\n        other=%08x pc=%08x sr=%04x next=%04x,%04x stopped=%d trace=%d clock=%08x\n", c->other, c->pc, c->sr, c->next[0], c->next[1], c->stopped, c->trace, clock);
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
			printf("DIFFERENT: %s, byte %u: %02x, and it should be %02x\n", parts[k].name, (unsigned)(i - parts[k].at), a[i], b[i]);
			break;
		}
	return 1;
}

/* ---------------------------------------------------------------- word by word */

static uint32_t program_at;
static uint16_t words[5];
static uint32_t number(void)
{
	static const uint32_t some[] = { 0, 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33, 63, 0x7f, 0x80, 0xff, 0x100, 0x7fff, 0x8000, 0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff };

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

	switch (below(16)) {
	case 0: a = below(cart.plain); break;
	case 1: a = cart.plain - 8 + below(16); break;
	case 2: a = 0xff0000 - 8 + below(16); break;
	case 3: a = 0xc00000 + below(32); break;
	case 4: a = once_in(2) ? 0xa00000 + below(0x10000) : below(4) ? 0xa10000 + below(32) : (once_in(2) ? 0xa11100 : 0xa11200) + below(2); break;
	case 5: a = below(0xa00000); break;
	case 6: a = any() & 0xffffff; break;
	case 7: a = pc_near ? program_at + below(16) - 6 : 0xff8000 + below(256); break;
	default: a = 0xe00000 + below(0x200000); break;
	}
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
/* one instruction for both sides, and all that it needs */
static void case_new(unsigned op)
{
	m68k_t *c = &md.cpu;
	uint32_t a;
	int in_ram = once_in(2);

	a = in_ram ? 0xe00000 + below(0x200000) : once_in(8) ? 0x200000 + below(0x100000) : 0x200 + below(cart.plain - 0x300);
	if (once_in(16) && !in_ram)
		a = cart.plain - 600 + below(700);
	a &= ~1u;
	program_at = a;
	for (int i = 0; i < 8; i++) {
		c->d[i] = number();
		c->a[i] = address(in_ram);
	}
	if (!once_in(12))
		c->a[7] = 0xff0000 + (below(0x10000) & ~1u);
	c->other = 0xff0000 + (below(0x10000) & ~1u);
	words[0] = (uint16_t)op;
	for (int i = 1; i < 5; i++)
		words[i] = extension();
	for (unsigned i = 0; i < 5; i++) {
		uint32_t at = a + 2 * i;

		if (at >= 0xe00000)
			md.ram[(at & 0xffff) >> 1] = words[i];
		else if (at < cart.size)
			put(at, words[i]);
	}
	c->sr = (uint16_t)((once_in(12) ? 0 : 0x2000) | (once_in(24) ? 0x8000 : 0) | (once_in(2) ? 0x700 : below(8) << 8) | below(32));
	c->pc = a | (once_in(4) ? 0xff000000 : 0);
	c->next[0] = md_word(a);
	c->next[1] = md_word((a + 2) & 0xffffff);
	c->stopped = c->halted = c->trace = c->level = c->busy = 0;
	md.open_bus = 0;
	md.vdp.frame_done = 0;
	if (once_in(16))
		md.vdp.reg[1] ^= 0x20;
	if (once_in(16))
		md.vdp.reg[0] ^= 0x10;
	if (once_in(8))
		md.z80_bus ^= 1;
	memcpy(&sm.cpu, &md.cpu, offsetof(md_t, sram) - offsetof(md_t, cpu));
	memcpy(sm.ram, md.ram, in_ram ? sizeof(md.ram) : 0);
}
static unsigned long done, by_asm;
static int case_run(int small)
{
	uint32_t line_at = md.vdp.line_at, s_line_at = line_at, before = cpu_mips.wrote;
	m68k_t was = md.cpu;
	uint32_t was_clock = md.clock, was_z80 = md.z80_clock, was_line = md.vdp.line, was_event = md.vdp.event, was_next = md.vdp.next;
	int bad;

	(void)before;
	cpu_mips.known = 1;
	cpu_mips.cy = 0;
	side_turn(&line_at);
	s_side_turn(&s_line_at);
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
	printf("  before: clock %08x z80_clock %08x bank %03x line %u event %u next %08x bus %u reset %u; line_at %08x\n", was_clock, was_z80, md.z80_bank, was_line, was_event, was_next, md.z80_bus, md.z80_reset, md.vdp.line_at);
	return 1;
}
static int test_words(unsigned groups, uint64_t seed)
{
	enum { GROUP = 64 };
	static md_t start;
	int wrong = 0;

	one_by_one = 1;
	for (unsigned g = 0; g < groups; g++) {
		uint64_t from;

		if (g % 1024 == 0) {
			chance = seed * 0x9e3779b97f4a7c15u + g + 1;
			cartridge((int)(g / 1024 % BOARDS));
			power();
			for (unsigned i = 0; i < sizeof(md.ram) / 2; i++)
				md.ram[i] = (uint16_t)any();
			for (unsigned i = 0; i < sizeof(md.zram); i++)
				md.zram[i] = (uint8_t)any();
			md.z80_reset = 0;
			equal();
		}
		cpu_begin();
		start = md;
		from = chance;
		for (int again = 0; again < 2; again++) {
			for (unsigned i = 0; i < GROUP; i++) {
				unsigned op = (g * GROUP + i) * 0x9e35u & 0xffff;

				if ((op & 0xffff) == 0x4e72 && !once_in(8))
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

static int walk(const md_t *start)		/* where in this picture do they part? */
{
	uint32_t line_at, s_line_at;
	unsigned n = 0;

	md = *start;
	equal();
	vdp_loaded();
	s_vdp_loaded();
	line_at = s_line_at = md.vdp.line_at;
	cpu_begin();
	if (md_past(md.z80_clock, md.bus_end))
		md.bus_end = md.z80_clock;
	pads_frame();
	memcpy(sm.pad, md.pad, sizeof(md.pad));
	sm.bus_end = md.bus_end;
	do {
		m68k_t was = md.cpu;
		uint32_t clock = md.clock, s_clock = sm.clock, last = 0;

		side_turn(&line_at);
		do {
			last = sm.cpu.pc;
			s_side_turn(&s_line_at);
			n++;
		} while (!md_past(sm.clock, md.clock) && !sm.vdp.frame_done);
		side_settle();
		s_side_settle();
		if (differ(0)) {
			printf("line %u, instruction %u of the picture; clocks before %08x, %08x; lines began at %08x, %08x; todo %u; last instruction of the simple one at %08x\n",
			       sm.vdp.line, n, clock, s_clock, line_at, s_line_at, cpu_mips.todo, last);
			show("before", &was, clock);
			show("is", &md.cpu, md.clock);
			show("simple", &sm.cpu, sm.clock);
			printf("  program at %08x:", was.pc);
			for (int i = 0; i < 12; i++)
				printf(" %04x", md_word((was.pc + 2 * (unsigned)i) & 0xfffffe));
			printf("\n");
			return 1;
		}
	} while (!md.vdp.frame_done);
	printf("  only without looks in between\n");
	return 0;
}
static int picture(void)
{
	static md_t start;

	start = md;
	md_sounds = s_md_sounds = 0;
	genesis_frame();
	s_genesis_frame();
	if (differ(0)) {
		if (!walk(&start)) {
			one_by_one = 1;
			walk(&start);
		}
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
static int test_game(const char *name, const char *state, unsigned pictures)
{
	size_t n, i;
	uint8_t *p = load(name, &n);

	room = aligned_alloc(0x10000, (n + 0x9ffff) & ~0xffffu);
	if (cart_load(p, (uint32_t)n, room, GENESIS) || s_cart_load(p, (uint32_t)n, room, GENESIS))
		return 2;
	power();
	if (state) {
		p = load(state, &n);
		for (i = 0; i < n && memcmp(p + i, "FRMD", 4); i++)
			;
		if (i == n)
			return 2;
		memcpy(&md, p + i + 16, sizeof(md) - SRAM_MOST + (n - i - 16 > sizeof(md) ? SRAM_MOST : n - i - 16 - sizeof(md) + SRAM_MOST));
		equal();
		vdp_loaded();
		s_vdp_loaded();
	}
	for (unsigned k = 0; k < pictures; k++)
		if (picture()) {
			printf("in picture %u\n", k);
			return 1;
		}
	printf("%u pictures: all the same\n", pictures);
	return 0;
}

int main(int n, char **arg)
{
	const char *what = n > 1 ? arg[1] : "words";

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (!strcmp(what, "words"))
		return test_words(n > 2 ? (unsigned)atoi(arg[2]) : 4096, n > 3 ? strtoull(arg[3], NULL, 0) : 1);
	if (!strcmp(what, "game") && n > 2)
		return test_game(arg[2], n > 3 ? arg[3] : NULL, n > 4 ? (unsigned)atoi(arg[4]) : 60);
	return 2;
}
#endif
