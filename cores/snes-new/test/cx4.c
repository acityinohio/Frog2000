/* SPDX-License-Identifier: MIT
 *
 * test/cx4.c [CASES [SEED]]: the Cx4.  test/cx4.sh builds it: this file twice, with SIMPLE for the simple version.
 *
 * - What the descriptions say, one instruction and one port at a time.  The expected numbers were worked out by hand from
 *   the text of Fullsnes and from the notes named in chips/cx4.c.
 * - Programs made up at random, in chips/cx4.c and in the small interpreter that this repository has for another core.
 * - On the console's processor the programs of the chip are translated (chips/cx4_mips.h).  Random programs run in both
 *   versions, in pieces of any length: after each piece all registers, flags, memory and cycles must be the same.
 */
#ifdef SIMPLE
#undef CPU_ASM
#define sn simple
#define chip_cx4 simple_cx4
#include "../chips/cx4.c"
snes_t simple;
uint32_t simple_go(uint32_t cycles) { return go(cycles); }
#else
#include <stdio.h>
#include <stdlib.h>
#ifdef CPU_ASM
#include <stdint.h>
#define __builtin___clear_cache(from, to) made_code((const uint32_t *)(void *)(from), (const uint32_t *)(void *)(to))
static void made_code(const uint32_t *from, const uint32_t *to);
#endif
#include "../chips/cx4.c"

cart_t cart = { .size = 0x40000 };
static uint8_t rom[0x40000];
static const uint8_t *file = rom;
const uint8_t *cart_rom(uint32_t offset) { return file + offset % cart.size; }
#ifdef CPU_ASM
snes_t *snes_block;
#else
snes_t sn;
#endif

static uint32_t seed;
static unsigned any(unsigned n)			/* 0 to n - 1 */
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (unsigned)((uint64_t)seed * n >> 32);
}
static int one_in(unsigned n) { return !any(n); }

/* ---------------------------------------------------------------- made up at random */

static unsigned some_name(int written)
{
	static const uint8_t names[] = { 0x00, 0x00, 0x01, 0x02, 0x03, 0x08, 0x0c, 0x13, 0x1c, 0x28 };

	if (!written && one_in(8))
		return 0x50 + any(16);
	return one_in(3) ? names[any(sizeof(names))] : 0x60 + any(one_in(4) ? 16 : 4);
}
static unsigned some_instruction(unsigned pc)
{
	static const uint8_t sums[] = { 0x12, 0x14, 0x20, 0x20, 0x22, 0x24, 0x24, 0x26, 0x28, 0x2a, 0x2c, 0x2e, 0x30, 0x32, 0x34, 0x36 };
	static const uint8_t jumps[] = { 0x02, 0x03, 0x04, 0x05, 0x06, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e };
	unsigned kind, k;

	switch (any(20)) {
	case 0: case 1:				/* jumps: mostly a little way, some to another page */
		kind = jumps[any(sizeof(jumps))];
		return kind << 10 | (one_in(8) ? 0x200 : 0) | ((one_in(4) ? any(256) : pc + any(40) - (one_in(3) ? 30 : 0)) & 0xff);
	case 2: return one_in(3) ? 0x3c00 : 0x2400 | any(4) << 8 | any(2);
	case 3: case 4: return one_in(4) ? 0x6400 | any(256) : one_in(8) ? 0x6400 | any(1024) : 0x6000 | some_name(0);
	case 5: case 6: case 7: return 0xe000 | (one_in(8) ? 0x100 : 0) | some_name(1);
	case 8: case 9: return (one_in(3) ? 0x3a : 0x1a) << 10 | (one_in(4) ? 0 : 0x400) | any(3) << 8 | (one_in(4) ? some_name(0) : any(256));
	case 10: return one_in(3) ? 0xf060 | any(16) : one_in(2) ? 0x7400 | any(1024) : 0x7000 | some_name(0);
	case 11: return one_in(4) ? 0x7900 | any(2) : one_in(2) ? 0x7c00 | any(2) << 8 | any(5) : one_in(2) ? 0x5900 + (any(2) << 8) : 0;
	case 12: return one_in(4) ? 0x4000 : one_in(4) ? 0x1c00 : one_in(4) ? 0x6000 | (1 + any(3)) << 8 | some_name(0) : 0x612e;
	case 13:
		if (one_in(40))
			return any(65536);
		return one_in(20) ? 0xfc00 : 0;
	}
	kind = sums[any(sizeof(sums))];
	k = kind == 0x26 || kind >= 0x30 ? 0 : one_in(3) ? any(4) : 0;
	if (one_in(2))
		return kind << 10 | k << 8 | some_name(0);
	return (kind | 1) << 10 | k << 8 | (kind >= 0x30 && !one_in(20) ? any(25) : one_in(4) ? any(2) * 0x80 : any(256));
}
static void word(unsigned at, unsigned v) { rom[at * 2] = (uint8_t)v; rom[at * 2 + 1] = (uint8_t)(v >> 8); }
static uint32_t rounded(void)			/* numbers where something happens */
{
	static const uint32_t edge[] = { 0, 1, 0xffffff, 0x800000, 0x7fffff, 0x8000, 0xff, 0x10000 };

	return one_in(3) ? edge[any(8)] : one_in(3) ? any(0x200) : any(0x1000000);
}

#ifdef CPU_ASM
/* ---------------------------------------------------------------- programs made up at random, in both versions */

extern struct snes_simple simple;
extern const chip_t simple_cx4;
uint32_t simple_go(uint32_t cycles);
#define it (*(cx4_t *)(void *)((uint8_t *)&simple + offsetof(snes_t, chip)))

static int same(const char *what, uint32_t a, uint32_t b)
{
	static const struct { const char *name; unsigned at, size, n; } part[] = {
#define PART(x, n) { #x, offsetof(cx4_t, x), sizeof(me.x) / n, n }
		PART(a, 1), PART(high, 1), PART(low, 1), PART(ext, 1), PART(rom, 1), PART(ram, 1), PART(from, 1), PART(base, 1),
		PART(r, 16), PART(nz, 1), PART(carry, 1), PART(over, 1), PART(pc, 1), PART(depth, 1), PART(page, 1), PART(next, 1),
		PART(stack, 8), PART(odd, 1), PART(now, 1), PART(held, 2), PART(busy, 1), PART(open, 1), PART(until, 1), PART(part, 1),
		PART(mem, sizeof(me.mem)), PART(port, 64) };

	if (a == b && !memcmp(&me, &it, sizeof(me)))
		return 1;
	printf("WRONG: %s, %u cycles, simple %u\n", what, a, b);
	for (unsigned i = 0; i < sizeof(part) / sizeof(*part); i++)
		for (unsigned k = 0; k < part[i].n; k++) {
			uint32_t x = 0, y = 0;
			unsigned at = part[i].at + k * part[i].size;

			memcpy(&x, (uint8_t *)&me + at, part[i].size);
			memcpy(&y, (uint8_t *)&it + at, part[i].size);
			if (x != y)
				printf("  %s[%u] %x, simple %x\n", part[i].name, k, x, y);
		}
	return 0;
}
/* The code that is made: only instructions that the console has (AGENTS.md), and none that runs before the cache knows it */
static uint32_t flushed[ROOM / 4], entered, spoiled;
static const uint32_t *seen_to;
static int the_console_has(uint32_t v)
{
	static const uint8_t plain[] = { SLLV, SRLV, SRAV, JR, MOVZ, MFHI, MTHI, MFLO, MTLO, MULT, ADDU, SUBU, AND, OR, XOR, NOR, SLTU };
	static const uint8_t with_number[] = { BEQ, BNE, BLEZ, BGTZ, ADDIU, SLTIU, ANDI, ORI, XORI, LUI, BEQL, BNEL, LW, LBU, LHU, SB, SH, SW };
	unsigned op = v >> 26, f = v & 63;

	if (op == 0)
		return f == SLL || f == SRL || f == SRA ? !(v >> 21 & 31) : memchr(plain, (int)f, sizeof(plain)) && !(v >> 6 & 31);
	if (op == 1)
		return (v >> 16 & 31) < 4;
	return op == 31 ? f == 0 : memchr(with_number, (int)op, sizeof(with_number)) != NULL;
}
/* can the instruction behind this ext get its result in place of another register?  docs/hardware.md, "Processor" */
static int can_go_wrong(uint32_t v, uint32_t next)
{
	unsigned x = (v >> 11 & 30) | (v >> 16 & 1), op = next >> 26;
	int second = op == 0 || op == BEQ || op == BNE || op == BEQL || op == BNEL || op >= SB;	/* its second register is one that it reads */

	return v >> 26 == 31 && x && x != (v >> 16 & 31) && ((next >> 21 & 31) == x || (second && (next >> 16 & 31) == x));
}
#undef __builtin___clear_cache
static void made_code(const uint32_t *from, const uint32_t *to)
{
	unsigned table = from == room ? 0 : 256;	/* before the code of a page; that is only read */

	__builtin___clear_cache((char *)(uintptr_t)from, (char *)(uintptr_t)to);
	memcpy(flushed + (from - room) - table, from - table, (size_t)(to - from + table) * 4);
	for (const uint32_t *p = from; p < to; p++)
		if (!the_console_has(*p)) {
			printf("WRONG: an instruction that the console does not have: %08x\n", *p);
			spoiled++;
		} else if (p + 1 < to && can_go_wrong(p[0], p[1])) {
			printf("WRONG: an ext before an instruction that the console could do wrong: %08x %08x\n", p[0], p[1]);
			spoiled++;
		}
}
/* calls "enter", which must bring back all registers that belong to somebody else */
uint64_t around(const uint32_t *code, int32_t left, cx4_t *c, uint64_t (*real)(const uint32_t *, int32_t, cx4_t *), uint32_t *lost);
__asm__(".text\n.align 2\n.globl around\n.type around, @function\naround:\n.set push\n.set noreorder\n.set noat\n"
	"addiu $29, $29, -72\n sw $31, 68($29)\n sw $30, 64($29)\n sw $28, 60($29)\n sw $16, 28($29)\n sw $17, 32($29)\n"
	"sw $18, 36($29)\n sw $19, 40($29)\n sw $20, 44($29)\n sw $21, 48($29)\n sw $22, 52($29)\n sw $23, 56($29)\n"
	"li $16, 0x1001\n li $17, 0x1002\n li $18, 0x1004\n li $19, 0x1008\n li $20, 0x1010\n li $21, 0x1020\n"
	"li $22, 0x1040\n li $23, 0x1080\n li $28, 0x1100\n li $30, 0x1200\n jalr $7\n sw $29, 24($29)\n"
	"lw $9, 24($29)\n xor $9, $9, $29\n"
	"xori $8, $16, 0x1001\n or $9, $9, $8\n xori $8, $17, 0x1002\n or $9, $9, $8\n xori $8, $18, 0x1004\n or $9, $9, $8\n"
	"xori $8, $19, 0x1008\n or $9, $9, $8\n xori $8, $20, 0x1010\n or $9, $9, $8\n xori $8, $21, 0x1020\n or $9, $9, $8\n"
	"xori $8, $22, 0x1040\n or $9, $9, $8\n xori $8, $23, 0x1080\n or $9, $9, $8\n xori $8, $28, 0x1100\n or $9, $9, $8\n"
	"xori $8, $30, 0x1200\n or $9, $9, $8\n lw $8, 88($29)\n sw $9, 0($8)\n"
	"lw $31, 68($29)\n lw $30, 64($29)\n lw $28, 60($29)\n lw $16, 28($29)\n lw $17, 32($29)\n lw $18, 36($29)\n"
	"lw $19, 40($29)\n lw $20, 44($29)\n lw $21, 48($29)\n lw $22, 52($29)\n lw $23, 56($29)\n jr $31\n addiu $29, $29, 72\n"
	".set pop\n.size around, .-around\n");
static uint64_t (*really_enter)(const uint32_t *, int32_t, cx4_t *);
static uint64_t enter_and_look(const uint32_t *code, int32_t left, cx4_t *c)
{
	uint32_t lost = 0;
	uint64_t end;

	entered++;
	if (out != seen_to && memcmp(flushed, room, (size_t)(out - room) * 4)) {
		puts("WRONG: code runs that the cache does not know yet");
		spoiled++;
	}
	seen_to = out;
	end = around(code, left, c, really_enter, &lost);
	if (lost) {
		puts("WRONG: a register that belongs to somebody else has changed");
		spoiled++;
	}
	return end;
}

static int random_case(void)
{
	static uint8_t before[sizeof(cx4_t)];

	for (unsigned page = 0; page < 6; page++)
		if (page < 4 || one_in(4))
			for (unsigned pc = 0; pc < 256; pc++) {
				unsigned at = page * 256 + pc;

				word(at, some_instruction(pc));
				if (one_in(40) && pc < 250) {		/* a byte from outside, as programs read them */
					word(at, 0x612e);
					if (one_in(2))
						word(at + 1, 0x4000), pc++;
					word(at + (pc & 255) - (at & 255) + 1, 0x1c00), pc++;
				} else if (one_in(20) && pc < 250) {
					word(at, 0x2400 | any(4) << 8 | any(2));
					word(at + 1, 0x0800 | any(256)), pc++;
				}
			}
	for (unsigned i = 0; i < 0x1000; i++)
		rom[0x8000 + any(0x38000)] = (uint8_t)any(256);
	make_room();
	if (one_in(4))			/* few places for pages are left */
		for (page_count = 0; page_count < PAGES - any(4); page_count++)
			pages[page_count] = (page_t){ .file = ~0u };
	for (int again = 0; again < 6; again++) {
		chip_cx4.power(0);
		for (unsigned i = 0; i < 0xc00; i++)
			me.mem[i] = (uint8_t)any(256);
		for (unsigned i = 0; i < 16; i++)
			me.r[i] = rounded();
		me.a = rounded();
		me.high = rounded();
		me.low = rounded();
		me.ext = rounded();
		me.rom = rounded();
		me.ram = rounded();
		me.nz = rounded();
		me.carry = (uint8_t)any(2);
		me.over = (uint8_t)any(2);
		me.next = (uint16_t)any(4);
		me.from = any(8) << 16 | 0x8000 | any(0x8000);
		me.base = one_in(8) ? any(0x1000000) : any(0xb01);
		for (unsigned i = 0; i < 8; i++)
			me.stack[i] = any(0x400);
		me.depth = (uint8_t)any(8);
		me.port[WAIT] = (uint8_t)(any(8) << 4);
		if (one_in(8)) {		/* little room is left */
			forget();
			byte_took = byte_cycles();
			out = room + ROOM / 4 - 1100 - 4 - any(375) * 8;
			memcpy(flushed, room, sizeof(flushed));
		}
		me.port[LOCK] = one_in(8) ? (uint8_t)any(4) : 0;
		me.port[BASE + 1] = 0x80;
		me.page = (uint16_t)any(4);
		me.pc = (uint8_t)any(256);
		me.open = 1;
		turn(begins(me.page), 0);
		memcpy(&it, &me, sizeof(me));
		for (int pieces = 0; pieces < 12 && me.open; pieces++) {
			uint32_t cycles = 1 + any(one_in(3) ? 4000 : 100), a, b;

			memcpy(before, &me, sizeof(me));
			a = go(cycles);
			b = simple_go(cycles);
			if (!same("a program", a, b)) {
				const cx4_t *c = (const cx4_t *)(const void *)before;

				printf("  from %02x:%02x, for %u cycles; now in the shortest pieces\n", c->page, c->pc, cycles);
				memcpy(&me, before, sizeof(me));
				memcpy(&it, before, sizeof(me));
				for (int i = 0; i < 100000; i++) {
					uint32_t file = me.held[me.now], from = me.pc, page = me.page;

					a = go(1);
					b = simple_go(1);
					if (!same("a piece", a, b)) {
						printf("  from %02x:%02x\n", page, from);
						for (unsigned pc = from; pc < from + 48 && pc < 256; pc++)
							printf(" %02x:%02x%02x", pc, rom[file + pc * 2 + 1], rom[file + pc * 2]);
						puts("");
						break;
					}
				}
				return 0;
			}
			if (one_in(10))
				it.port[WAIT] = me.port[WAIT] = (uint8_t)(any(8) << 4);
			if (one_in(20))
				it.port[BASE + 1] = me.port[BASE + 1] = one_in(2) ? 0x80 : 0x82;
		}
	}
	return 1;
}
#endif

/* ---------------------------------------------------------------- what the descriptions say */

static unsigned bad;
static void wrong(const char *what, const char *part, uint32_t is, uint32_t should)
{
	bad++;
	printf("WRONG: %s: %s is %x, should be %x\n", what, part, is, should);
}
static void check(const char *what, const char *part, uint32_t is, uint32_t should)
{
	if (is != should)
		wrong(what, part, is, should);
}
static void poke(uint32_t a, unsigned v) { chip_cx4.write(a, (uint8_t)v); }
static void poke3(uint32_t a, uint32_t v) { poke(a, v); poke(a + 1, v >> 8); poke(a + 2, v >> 16); }
static uint32_t peek3(uint32_t a)
{
	return (uint32_t)chip_cx4.read(a) | (uint32_t)chip_cx4.read(a + 1) << 8 | (uint32_t)chip_cx4.read(a + 2) << 16;
}
static void program(unsigned page, unsigned pc, const uint16_t *code, unsigned n)
{
	for (unsigned i = 0; i < n; i++)
		word(0x8000 + page * 256 + pc + i, code[i]);	/* at 02:8000, 10000h in the file */
	chip_cx4.begin();		/* the cartridge is another one now */
}
#define PROGRAM(page, pc, ...) program(page, pc, (const uint16_t[]){ __VA_ARGS__ }, sizeof((uint16_t[]){ __VA_ARGS__ }) / 2)
static void fresh(void)			/* power on, and what both games write to the ports */
{
	for (unsigned i = 0; i < 0x1000; i++)
		word(0x8000 + i, 0xfc00);
	memset(sn.chip, 0, sizeof(sn.chip));
	sn.clock = 1000;
	chip_cx4.power(0);
	poke(0x7f52, 0);
	poke(0x7f50, 0x44);
	poke(0x7f51, 1);
	poke3(0x7f49, 0x028000);
}
static void start(unsigned page, unsigned pc)
{
	poke(0x7f4d, page);
	poke(0x7f4e, page >> 8);
	poke(0x7f4f, pc);
}
static uint32_t finish(void)		/* how many clocks until it is over, looking at every one of them */
{
	uint32_t from = sn.clock;

	while (chip_cx4.read(0x7f5e) & 0x40 && sn.clock - from < 2000000)
		sn.clock++;
	return sn.clock - from;
}
static uint32_t in_clocks(uint32_t cycles) { return (uint32_t)((uint64_t)cycles * 2147727 / 2000000); }
/* cycles of a program at 0:0, without those for reading the page */
static uint32_t cycles(unsigned waits)
{
	poke(0x7f50, waits << 4);
	poke(0x7f4d, 0);
	poke(0x7f48, 0);			/* reads page 0 */
	finish();
	me.page = me.pc = me.now = 0;
	me.open = 1;
	return go(SLICE);
}

static void test_sums(void)
{
	/* R0 comes to A, then this instruction; what is in A then, and the flags: small letters: as before (C and V are set) */
	static const struct { uint16_t op; uint32_t a, r1, is; const char *flags; } t[] = {
		{ 0x8061, 0x000001, 0x000002, 0x000003, "...." }, { 0x8061, 0xffffff, 0x000001, 0x000000, ".ZC." },
		{ 0x8061, 0x7fffff, 0x000001, 0x800000, "N..V" }, { 0x8061, 0x800000, 0x800000, 0x000000, ".ZCV" },
		{ 0x8000, 0xc00000, 0, 0x800000, "N.C." }, { 0x8461, 0x000001, 0, 0x000062, "...." }, { 0x84ff, 0x7fff01, 0, 0x800000, "N..V" },
		{ 0x8561, 0x800001, 0, 0x000063, "...." }, { 0x8661, 0x123456, 0, 0x345661, "...." }, { 0x8761, 0x123456, 0, 0x560061, "...." },
		{ 0x8361, 0x0000ff, 0x010000, 0x000000, ".ZC." },
		{ 0x8861, 0x000002, 0x000001, 0xffffff, "N..." }, { 0x8c05, 0x000002, 0, 0x000003, "..C." }, { 0x8850, 0x000001, 0, 0xffffff, "N..." },
		{ 0x9061, 0x000001, 0x000002, 0xffffff, "N..." }, { 0x9061, 0x000005, 0x000005, 0x000000, ".ZC." },
		{ 0x9061, 0x800000, 0x000001, 0x7fffff, "..CV" }, { 0x9601, 0x000001, 0, 0x0000ff, "..C." }, { 0x9480, 0x000080, 0, 0x000000, ".ZC." },
		{ 0x94ff, 0x000001, 0, 0xffff02, "N..." }, { 0x9400, 0x800000, 0, 0x800000, "N.C." },
		{ 0x5061, 0x000001, 0x000002, 0x000001, "N..." }, { 0x4861, 0x000001, 0x000002, 0x000001, "..C." },
		{ 0x5405, 0x000005, 0, 0x000005, ".ZC." }, { 0x4c05, 0x000006, 0, 0x000006, "N..." }, { 0x5050, 0x000000, 0, 0x000000, ".ZC." },
		{ 0x5050, 0x800000, 0, 0x800000, "N.C." }, { 0x5601, 0x800000, 0, 0x800000, "N..." }, { 0x4850, 0x800000, 0, 0x800000, "N..V" },
		{ 0xa061, 0xf0f0f0, 0xff00ff, 0xf00ff0, "N.cv" }, { 0xa861, 0xf0f0f0, 0xff00ff, 0x0ff00f, "..cv" }, { 0xacff, 0x0000ff, 0, 0x000000, ".Zcv" },
		{ 0xb061, 0xf0f0f0, 0xff00ff, 0xf000f0, "N.cv" }, { 0xb40f, 0xf0f0f0, 0, 0x000000, ".Zcv" }, { 0xb6ff, 0x001234, 0, 0x000000, ".Zcv" },
		{ 0xb861, 0xf0f0f0, 0xff00ff, 0xfff0ff, "N.cv" }, { 0xbc0f, 0x70f0f0, 0, 0x70f0ff, "..cv" }, { 0xbe0f, 0x0080f0, 0, 0x80f00f, "N.cv" },
		{ 0xc404, 0x800000, 0, 0x080000, "..cv" }, { 0xc418, 0x800000, 0, 0x000000, ".Zcv" }, { 0xc461, 0x800003, 0, 0x400001, "..cv" },
		{ 0xc419, 0x800003, 0, 0x800003, "N.cv" }, { 0xc061, 0x800000, 0x000017, 0x000001, "..cv" }, { 0xc061, 0x800003, 0xffff39, 0x800003, "N.cv" },
		{ 0xcc04, 0x800000, 0, 0xf80000, "N.cv" }, { 0xcc18, 0x800000, 0, 0xffffff, "N.cv" }, { 0xcc17, 0x7fffff, 0, 0x000000, ".Zcv" },
		{ 0xc861, 0x812345, 0x000008, 0xff8123, "N.cv" }, { 0xcc00, 0x812345, 0, 0x812345, "N.cv" },
		{ 0xd404, 0x123456, 0, 0x612345, "..cv" }, { 0xd418, 0x123456, 0, 0x123456, "..cv" }, { 0xd061, 0x123456, 0x000014, 0x234561, "..cv" },
		{ 0xd061, 0x123456, 0x000000, 0x123456, "..cv" },
		{ 0xdc04, 0x123456, 0, 0x234560, "..cv" }, { 0xdc18, 0xffffff, 0, 0x000000, ".Zcv" }, { 0xd861, 0x123456, 0x000003, 0x91a2b0, "N.cv" },
		{ 0x5900, 0x0000ff, 0, 0xffffff, "N.cv" }, { 0x5900, 0x12347f, 0, 0x00007f, "..cv" }, { 0x5900, 0x123400, 0, 0x000000, ".Zcv" },
		{ 0x5a00, 0x018000, 0, 0xff8000, "N.cv" }, { 0x5a00, 0xff7fff, 0, 0x007fff, "..cv" },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		char name[40], f[5];

		snprintf(name, sizeof(name), "%04x with %06x and %06x", t[i].op, t[i].a, t[i].r1);
		fresh();
		PROGRAM(0, 0, 0x6060, t[i].op, 0xe062, 0xfc00);
		poke3(0x7f80, t[i].a);
		poke3(0x7f83, t[i].r1);
		me.carry = me.over = 1;
		me.nz = t[i].is & 0x800000 ? 0 : 0x800000;
		check(name, "cycles", cycles(0), 4);
		me.busy = 0;
		check(name, "the result", peek3(0x7f86), t[i].is);
		check(name, "a register that it reads", peek3(0x7f83), t[i].r1);
		f[0] = me.nz & 0x800000 ? 'N' : '.';
		f[1] = me.nz ? '.' : 'Z';
		f[2] = t[i].flags[2] == 'c' ? me.carry ? 'c' : '-' : me.carry ? 'C' : '.';
		f[3] = t[i].flags[3] == 'v' ? me.over ? 'v' : '-' : me.over ? 'V' : '.';
		f[4] = 0;
		if (memcmp(f, t[i].flags, 4)) {
			printf("WRONG: %s: flags %s, should be %s\n", name, f, t[i].flags);
			bad++;
		}
	}
}
static void test_numbers(void)		/* the product, the constants and the table */
{
	static const struct { uint32_t x, y, high, low; } t[] = {
		{ 0x000002, 0xffffff, 0xffffff, 0xfffffe }, { 0x800000, 0x800000, 0x400000, 0x000000 }, { 0x123456, 0x654321, 0x07336b, 0xf94116 },
		{ 0xedcbaa, 0x654321, 0xf8cc94, 0x06beea }, { 0x7fffff, 0x7fffff, 0x3fffff, 0x000001 },
	};
	static const struct { unsigned at; uint32_t is; } table_is[] = {
		{ 0x000, 0xffffff }, { 0x001, 0x800000 }, { 0x003, 0x2aaaaa }, { 0x0ff, 0x008080 }, { 0x100, 0x000000 }, { 0x101, 0x100000 },
		{ 0x102, 0x16a09e }, { 0x104, 0x200000 }, { 0x1ff, 0xff7fdf }, { 0x200, 0x000000 }, { 0x240, 0xb504f3 }, { 0x27f, 0xfffb10 },
		{ 0x280, 0x000000 }, { 0x2c0, 0x2aaaaa }, { 0x2ff, 0x75ceb4 }, { 0x300, 0x000000 }, { 0x340, 0x010000 }, { 0x37f, 0x517bb5 },
		{ 0x380, 0xffffff }, { 0x3c0, 0xb504f3 }, { 0x3ff, 0x03243a },
	};
	static const uint32_t constants[16] = {
		0x000000, 0xffffff, 0x00ff00, 0xff0000, 0x00ffff, 0xffff00, 0x800000, 0x7fffff,
		0x008000, 0x007fff, 0xff7fff, 0xffff7f, 0x010000, 0xfeffff, 0x000100, 0x00feff };

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		fresh();
		PROGRAM(0, 0, 0x6060, 0x9861, 0x0000, 0x6001, 0xe062, 0x6002, 0xe063, 0xfc00);
		poke3(0x7f80, t[i].x);
		poke3(0x7f83, t[i].y);
		me.nz = 0;
		me.carry = 1;
		cycles(0);
		check("9861, a product", "the upper half", me.r[2], t[i].high);
		check("9861, a product", "the lower half", me.r[3], t[i].low);
		check("9861, a product", "a flag", me.nz | !me.carry, 0);
	}
	fresh();
	PROGRAM(0, 0, 0x6451, 0x59ff & 0xff00, 0x9c03, 0x6002, 0xe060, 0x6001, 0xe061, 0xfc00);	/* 51h, has no sign */
	cycles(0);
	check("9c03, a product with a number", "the lower half", me.r[0], 0x51 * 3);
	check("9c03, a product with a number", "the upper half", me.r[1], 0);
	for (unsigned i = 0; i < 16; i++) {
		fresh();
		PROGRAM(0, 0, 0x6050 + i, 0xe060, 0xfc00);
		cycles(0);
		check("a constant", "R0", me.r[0], constants[i]);
	}
	for (unsigned i = 0; i < sizeof(table_is) / sizeof(*table_is); i++) {
		fresh();
		PROGRAM(0, 0, 0x7400 + table_is[i].at, 0x6008, 0xe060, 0x6061, 0x7000, 0x6008, 0xe062, 0xfc00);
		poke3(0x7f83, table_is[i].at | 0xabcc00);	/* only 10 bits count */
		cycles(0);
		check("the table, by its number", "a value", me.r[0], table_is[i].is);
		check("the table, by a register", "a value", me.r[2], table_is[i].is);
	}
}
static void test_moves(void)
{
	static const uint8_t names[] = { 0x01, 0x02, 0x03, 0x08, 0x0c, 0x13, 0x1c, 0x28, 0x6f };

	for (unsigned i = 0; i < sizeof(names); i++) {
		fresh();
		PROGRAM(0, 0, 0x6060, 0xe000 + names[i], 0x6450, 0x6000 + names[i], 0xe061, 0xfc00);
		poke3(0x7f80, 0xfedcba);
		cycles(0);
		check("there and back", "R1", me.r[1], names[i] == 0x28 ? 0x5cba : 0xfedcba);
	}
	fresh();			/* one half of the product stays when the other is written */
	PROGRAM(0, 0, 0x6060, 0x9861, 0x6062, 0xe001, 0x6002, 0xe063, 0x6060, 0x9861, 0x6062, 0xe002, 0x6001, 0xe064, 0xfc00);
	poke3(0x7f80, 0x123456);
	poke3(0x7f83, 0x654321);
	cycles(0);
	check("the upper half is written", "the lower one", me.r[3], 0xf94116);
	check("the lower half is written", "the upper one", me.r[4], 0x07336b);
	fresh();			/* 61 62 63 65 66 67: straight to these three */
	PROGRAM(0, 0, 0x6160, 0x6003, 0xe061, 0x6260, 0x6013, 0xe062, 0x6360, 0x6028, 0xe063, 0x65ab, 0xe164, 0x66cd, 0x6013, 0xe065, 0x67ef,
		0x6028, 0xe066, 0xfc00);
	poke3(0x7f80, 0xfedcba);
	cycles(0);
	check("6160", "ext", me.r[1], 0xfedcba);
	check("6260", "from", me.r[2], 0xfedcba);
	check("6360", "the page", me.r[3], 0x5cba);
	check("65ab and e164", "R4", me.r[4], 0xab);
	check("66cd", "R5", me.r[5], 0xcd);
	check("67ef", "R6", me.r[6], 0xef);
	fresh();			/* the page by halves; a change; an address goes on by 1 */
	PROGRAM(0, 0, 0x6360, 0x7c12, 0x6028, 0xe061, 0x7dff, 0x6028, 0xe062, 0x7960, 0x7862, 0x6028, 0xe063, 0x6060, 0xf064, 0xe065,
		0x6251, 0x4000, 0x6013, 0xe066, 0xfc00);
	poke3(0x7f80, 0x00fedc);
	poke3(0x7f8c, 0x111111);
	cycles(0);
	check("7c12", "the page", me.r[1], 0x7e12);
	check("7dff", "the page", me.r[2], 0x7f12);
	check("7960 and 7862", "the page", me.r[3], 0x5c12);
	check("f064", "R4", me.r[4], 0x00fedc);
	check("f064", "A", me.r[5], 0x111111);
	check("4000", "from", me.r[6], 0);
	fresh();			/* a number comes into A, and the registers it was copied from change */
	PROGRAM(0, 0, 0x6061, 0xe062, 0xe063, 0x6461, 0xe061, 0x6062, 0x8063, 0xe064, 0x6064, 0xe062, 0x6400, 0xe063, 0xfc00);
	poke3(0x7f83, 0x000111);
	cycles(0);
	check("copies", "R1", me.r[1], 0x61);
	check("copies", "R2", me.r[2], 0x222);
	check("copies", "R3", me.r[3], 0);
	check("copies", "R4", me.r[4], 0x222);
}
static void test_memory(void)
{
	fresh();
	poke(0x6123, 0x11);
	poke(0x6124, 0x22);
	poke(0x6125, 0x33);
	poke(0x6bff, 0x77);
	PROGRAM(0, 0, 0x6060, 0xe01c, 0x6c03, 0x6d04, 0x6e05, 0x600c, 0xe061,	/* base = 120h */
		0xec20, 0xed21, 0xee22,						/* 140h: 11 22 33 */
		0x6062, 0x6900, 0x600c, 0xe063,					/* [000124h]: only the middle changes */
		0x6064, 0xe900, 0x6065, 0xe800, 0x6066, 0x6a00, 0x600c, 0xe067, 0xfc00);
	poke3(0x7f80, 0x000120);
	poke3(0x7f86, 0xabc124);			/* only 12 bits count */
	poke3(0x7f8c, 0x000fff);			/* nothing is there: to write */
	poke3(0x7f8f, 0x000bfe);
	poke3(0x7f92, 0x000c00);			/* and to read */
	cycles(0);
	me.busy = 0;
	check("6c 6d 6e", "R1", me.r[1], 0x332211);
	check("ec ed ee", "three bytes", peek3(0x6140), 0x332211);
	check("6900", "R3", me.r[3], 0x332211);
	check("e800", "a byte", (uint32_t)chip_cx4.read(0x6bfe), 0x11);
	check("e900 at FFF", "the last byte", (uint32_t)chip_cx4.read(0x6bff), 0x77);
	check("6a00 at C00", "R7", me.r[7], 0x002211);
	fresh();				/* base near the end: above it nothing is, and behind FFF it begins again */
	poke(0x6001, 0x5a);
	PROGRAM(0, 0, 0x6060, 0xe01c, 0x6451, 0xe00c, 0x6c11, 0xed01, 0xee12, 0x600c, 0xe061, 0xfc00);
	poke3(0x7f80, 0x000ff0);
	cycles(0);
	me.busy = 0;
	check("6c11 with base FF0", "R1", me.r[1], 0x5a);
	check("ee12 with base FF0", "the byte at 2", (uint32_t)chip_cx4.read(0x6002), 0);
	check("6c11 with base FF0", "nothing else", peek3(0x6bfd), 0);
	fresh();				/* base B01: with FFh more it is just behind the memory */
	PROGRAM(0, 0, 0x6060, 0xe01c, 0x6411, 0xe00c, 0xecff, 0x6450, 0xe00c, 0x6cff, 0x600c, 0xe061, 0xfc00);
	poke3(0x7f80, 0x000b01);
	cycles(0);
	check("ecff and 6cff with base B01", "R1", me.r[1], 0);
	check("ecff and 6cff with base B01", "what lies behind the memory", ((uint8_t *)&me)[offsetof(cx4_t, mem) + 0xc00], 0);
	/* bytes of the cartridge: 03:8000 is 18000h in the file */
	for (unsigned i = 0; i < 6; i++)
		rom[0x17ffd + i] = (uint8_t)(0xd1 + i);
	rom[0] = 0x99;
	fresh();
	PROGRAM(0, 0, 0x6260, 0x612e, 0x4000, 0x1c00, 0x6003, 0xe061, 0x612e, 0x1c00, 0x6003, 0xe062, 0x6013, 0xe063,
		0x6264, 0x612e, 0x1c00, 0xe165, 0x6266, 0x612e, 0x1c00, 0xe167, 0xfc00);
	poke3(0x7f80, 0x02fffe);
	poke3(0x7f8c, 0x838001);
	poke3(0x7f92, 0x700000);
	me.r[7] = 1;
	cycles(4);
	check("612e", "a byte", me.r[1], 0xd2);
	check("612e", "the next byte", me.r[2], 0xd3);
	check("4000", "the address", me.r[3], 0x02ffff);
	check("612e at 83:8001", "a byte", me.r[5], 0xd5);
	check("612e at 70:0000", "a byte", me.r[7], 0);
}

static void test_jumps(void)
{
	/* after 5000 with these numbers: R0 cmp R1.  The jump is taken or not */
	static const struct { uint16_t op; uint32_t a, r1; uint8_t yes; } t[] = {
		{ 0x0800, 1, 1, 1 }, { 0x0c00, 1, 1, 1 }, { 0x0c00, 2, 1, 0 }, { 0x1000, 1, 1, 1 }, { 0x1000, 1, 2, 0 }, { 0x1400, 1, 2, 1 },
		{ 0x1400, 2, 1, 0 }, { 0x1800, 0x800000, 1, 1 }, { 0x1800, 2, 1, 0 }, { 0x2800, 1, 1, 1 }, { 0x2c00, 1, 1, 1 }, { 0x2c00, 2, 1, 0 },
		{ 0x3000, 1, 1, 1 }, { 0x3000, 1, 2, 0 }, { 0x3400, 1, 2, 1 }, { 0x3400, 2, 1, 0 }, { 0x3800, 0x800000, 1, 1 }, { 0x3800, 2, 1, 0 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++)
		for (int far = 0; far < 2; far++) {
			char name[40];
			uint16_t op = (uint16_t)(t[i].op | (far ? 0x200 : 0) | 0x80);
			int call = op >= 0x2800;
			uint32_t n;

			snprintf(name, sizeof(name), "%04x with %06x and %06x", op, t[i].a, t[i].r1);
			fresh();
			PROGRAM(0, 0, 0x6701, 0x6060, 0x5061, op, 0x6411, 0xe062, 0xfc00);
			PROGRAM(0, 0x80, 0x6422, 0xe063, call ? 0x3c00 : 0xfc00);
			PROGRAM(1, 0x80, 0x6433, 0xe064, call ? 0x3c00 : 0xfc00);
			poke3(0x7f80, t[i].a);
			poke3(0x7f83, t[i].r1);
			n = cycles(2);
			check(name, "R3", me.r[3], t[i].yes && !far ? 0x22 : 0);
			check(name, "R4", me.r[4], t[i].yes && far ? 0x33 : 0);
			check(name, "R2", me.r[2], t[i].yes && !call ? 0 : 0x11);
			/* 3 for a jump, 1 if it is not taken, 3 for a return; a page of 512 bytes with 3 cycles for each */
			check(name, "cycles", n, 3 + (t[i].yes ? 3 + 2 + (call ? 3 + 3 : 1) + (far ? 512 * 3 : 0) : 1 + 3));
			check(name, "the page", me.page, t[i].yes && far && !call);
		}
	for (unsigned k = 0; k < 4; k++)		/* V C Z N, off and on */
		for (unsigned on = 0; on < 2; on++)
			for (unsigned is = 0; is < 2; is++)
				for (unsigned next = 0; next < 2; next++) {
					char name[60];
					uint32_t n;

					snprintf(name, sizeof(name), "%04x, the flag is %u, %s", 0x2400 | k << 8 | on, is, next ? "a jump behind" : "a number behind");
					fresh();
					PROGRAM(0, 0, 0x2400 | k << 8 | on, next ? 0x0805 : 0x6411, 0xe062, 0xfc00, 0, 0xe163, 0xfc00);
					me.over = k == 0 ? (uint8_t)is : !is;
					me.carry = k == 1 ? (uint8_t)is : !is;
					me.nz = k == 2 ? !is : k == 3 && is ? 0x800000 : 1;
					me.a = 0x33;
					me.ext = 0x44;
					n = cycles(0);
					check(name, "R2", me.r[2], on == is ? 0x33 : next ? 0 : 0x11);
					check(name, "R3", me.r[3], on != is && next ? 0x44 : 0);
					check(name, "cycles", n, on != is && next ? 6 : 4);
				}
	/* calls in calls: 8 come back.  With 9 the last one lies where the first was */
	for (unsigned deep = 8; deep < 10; deep++) {
		fresh();
		for (unsigned i = 0; i < deep; i++)
			PROGRAM(0, i * 3, 0x2800 | (i + 1) * 3, 0x8401, i ? 0x3c00 : 0xfc00);
		PROGRAM(0, deep * 3, 0x3c00);
		poke(0x7f50, 0);
		start(0, 0);
		check("calls in calls", "the program has ended", !me.open, deep == 8);
		if (deep == 8)
			check("calls in calls", "how many came back", me.a, 8);
	}
}
static void test_time(void)
{
	static const struct { uint8_t waits, n; uint16_t code[12]; } t[] = {
		{ 4, 1, { 0xfc00 } }, { 4, 2, { 0x0000, 0xfc00 } }, { 4, 4, { 0x0802, 0xfc00, 0xfc00 } },
		{ 4, 6, { 0x612e, 0x1c00, 0xfc00 } }, { 4, 6, { 0x612e, 0x4000, 0x1c00, 0xfc00 } }, { 0, 3, { 0x612e, 0x1c00, 0xfc00 } },
		{ 7, 9, { 0x612e, 0x1c00, 0xfc00 } }, { 2, 7, { 0x612e, 0x4000, 0x4000, 0x4000, 0x4000, 0x1c00, 0xfc00 } }, { 4, 2, { 0x1c00, 0xfc00 } },
		{ 4, 12, { 0x612e, 0x612e, 0x1c00, 0x612e, 0x1c00, 0xfc00 } }, { 4, 6, { 0x612e, 0x0802, 0x1c00, 0xfc00 } },
		{ 7, 9, { 0x612e, 0x0802, 0x1c00, 0xfc00 } }, { 7, 9, { 0x612e, 0x2802, 0x1c00, 0xfc00 } }, { 5, 7, { 0x612e, 0x0802, 0x1c00, 0xfc00 } },
		{ 5, 7, { 0x612e, 0x0000, 0x0803, 0x1c00, 0xfc00 } }, { 6, 8, { 0x612e, 0x0c04, 0x0803, 0x1c00, 0xfc00 } },
		{ 3, 9, { 0x612e, 0x4000, 0x1c00, 0x612e, 0x4000, 0x1c00, 0xfc00 } }, { 1, 8, { 0x7000, 0x6c00, 0xec00, 0x9861, 0xf060, 0x6061, 0x8061, 0xfc00 } },
		{ 7, 9, { 0x612e, 0x6057, 0xe01c, 0x1c00, 0xfc00 } }, { 7, 9, { 0x612e, 0xf002, 0x1c00, 0xfc00 } },
	};
	uint32_t n;

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		char name[40];

		snprintf(name, sizeof(name), "%04x %04x %04x %04x, %u waits", t[i].code[0], t[i].code[1], t[i].code[2], t[i].code[3], t[i].waits);
		fresh();
		program(0, 0, t[i].code, 12);
		for (int again = 0; again < 2; again++) {	/* the fast version knows the bank only when it reads there again */
			me.from = 0x028000;
			me.base = 0;
			check(name, "cycles", cycles(t[i].waits), t[i].n);
		}
	}
	/* from outside: the page first, 512 bytes; then 20 million cycles a second beside 21.477 of the Super NES, 21.281 with 50 Hz */
	for (int pal = 0; pal < 2; pal++) {
		cart.pal = (uint8_t)pal;
		fresh();
		PROGRAM(3, 7, 0x0000, 0xfc00);
		start(3, 7);
		n = finish();
		check("a program from the start", "clocks", n, pal ? 2562 * 2128137ull / 2000000 : in_clocks(512 * 5 + 2));
		start(3, 7);
		n = finish();
		check("the same again, the page is there", "clocks", n, 2);
	}
	cart.pal = 0;
	/* two pages are held.  Far calls to a third one read it, and the one before the last is gone */
	fresh();
	PROGRAM(0, 0, 0x6701, 0x2a00, 0x2a00, 0x6702, 0x2a00, 0x6701, 0x2a00, 0xfc00);
	PROGRAM(1, 0, 0x3c00);
	PROGRAM(2, 0, 0x3c00);
	n = cycles(0);
	check("pages come and go", "cycles", n, 4 + 4 * 6 + 3 * 512);
	fresh();			/* on into the next page, which is read; behind the second place it ends */
	PROGRAM(0, 254, 0x0000, 0x6411);
	PROGRAM(1, 0, 0xe060, 0x08ff);
	PROGRAM(1, 255, 0xe061);
	PROGRAM(2, 0, 0xe062, 0xfc00);
	poke(0x7f50, 0);
	start(0, 254);
	check("over the end of a page", "clocks", finish(), in_clocks(512 + 2 + 512 + 1 + 3 + 1));
	check("over the end of a page", "R0", me.r[0], 0x11);
	check("over the end of a page", "R1", me.r[1], 0x11);
	check("over the end of the second page", "R2", me.r[2], 0);
	/* 7F4C keeps a page: the other place is taken.  With both kept, a program that needs another page ends */
	for (unsigned lock = 0; lock < 4; lock++) {
		static const uint8_t reads[4] = { 3, 2, 5, 0 };	/* pages of the second program, see below */

		fresh();
		PROGRAM(0, 0, 0x6701, 0x2a00, 0x2a00, 0x6702, 0x2a00, 0x6411, 0xe060, 0xfc00);
		PROGRAM(1, 0, 0x3c00);
		PROGRAM(2, 0, 0x3c00);
		PROGRAM(3, 0, 0x0000, 0xfc00);
		poke(0x7f50, 0);
		start(0, 0);
		finish();			/* the places have 0 and 2 now */
		poke(0x7f4c, lock);
		me.r[0] = 0;
		start(3, 0);			/* 3 2, or 0 3 */
		check("pages that are kept", "clocks of page 3", finish(), lock == 3 ? 0 : in_clocks(512 + 2));
		start(0, 0);			/* 0 2, 0 1, 0 2; or 0 1, 0 2; or 0 2, 1 2, 0 2, 1 2, 0 2 */
		n = finish();
		check("pages that are kept", "R0", me.r[0], lock == 3 ? 0 : 0x11);
		check("pages that are kept", "clocks", n, in_clocks(lock == 3 ? 4 : 23 + reads[lock] * 512));
	}
}
/* Files of other sizes, and another cartridge.  A program reads four bytes from 02:C000, 14000h in the file, and does it
 * again: compiled code has seen the place then */
static void test_files(void)
{
	static uint8_t another[0x40000];
	static const uint32_t size[] = { 0x12000, 0x12400, 0x14000, 0x18000, 0x40000 };

	for (unsigned i = 0; i < 5; i++) {
		uint32_t at;

		fresh();
		PROGRAM(0, 0, 0x6260, 0x612e, 0x4000, 0x1c00, 0x6003, 0xe061, 0x612e, 0x4000, 0x1c00, 0x6003, 0xe062, 0x612e, 0x4000, 0x1c00, 0x6003,
			0xe063, 0x612e, 0x4000, 0x1c00, 0x6003, 0xe064, 0x6065, 0x8401, 0xe065, 0x5402, 0x0c1b, 0x0800, 0xfc00);	/* twice */
		for (unsigned k = 0; k < 0x8000; k++)
			rom[k] = (uint8_t)(k * 7 + 1);
		for (unsigned k = 0x14000; k < 0x18000; k++)
			rom[k] = (uint8_t)(k * 5 + 3);
		cart.size = size[i];
		at = 0x14000 % cart.size;
		chip_cx4.begin();
		poke3(0x7f80, 0x02c000);
		cycles(4);
		me.busy = 0;
		for (unsigned k = 0; k < 4; k++)
			check("a file of another size", "a byte for the program", me.r[1 + k], rom[at + k]);
		poke3(0x7f40, 0x02c000);
		poke(0x7f43, 4);
		poke3(0x7f44, 0x604000);	/* 7F44 = 0, to 6040 */
		poke(0x7f47, 0);
		finish();
		for (unsigned k = 0; k < 4; k++)
			check("a file of another size", "a byte of a copy", (uint32_t)chip_cx4.read(0x6040 + k), rom[at + k]);
		if (size[i] >= 0x14000)
			continue;
		poke3(0x7f40, 0x028000 + size[i] - 0x10000 - 2);	/* over the end of the file */
		poke(0x7f47, 0);
		finish();
		for (unsigned k = 0; k < 4; k++)
			check("a copy over the end of the file", "a byte", (uint32_t)chip_cx4.read(0x6040 + k), rom[(size[i] - 2 + k) % size[i]]);
	}
	memcpy(another, rom, sizeof(another));
	another[0x14001] ^= 0xff;
	file = another;
	chip_cx4.begin();
	me.r[5] = 0;
	cycles(4);
	check("another cartridge", "a byte for the program", me.r[2], another[0x14001]);
	file = rom;
	chip_cx4.begin();
}

static void test_ports(void)
{
	static const uint32_t yes[] = { 0x006000, 0x3f6000, 0x806000, 0xbf6000, 0x700000, 0x776000, 0xf04000 };
	static const uint32_t no[] = { 0x008000, 0x004000, 0x406000, 0xc06000, 0x7e6000, 0x780000, 0x708000, 0x000000 };
	uint32_t n;
	uint8_t was;

	for (unsigned i = 0; i < sizeof(yes) / sizeof(*yes); i++)
		check("what the chip answers", "an address", chip_cx4.place(yes[i], (int)i & 1) != NULL, 0);
	for (unsigned i = 0; i < sizeof(no) / sizeof(*no); i++)
		check("what the chip does not answer", "an address", chip_cx4.place(no[i], (int)i & 1) != AS_USUAL, 0);
	{						/* what is not the chip's is left alone */
		static const uint32_t foreign[] = { 0x008000, 0x00ff4f, 0x40e000, 0x416000, 0xc17f4f, 0x002200, 0x005010, 0x003f4f,
			0x7e6000, 0x786000, 0x708000, 0x00e000 };
		static cx4_t before;

		fresh();
		before = me;
		for (unsigned i = 0; i < sizeof(foreign) / sizeof(*foreign); i++) {
			poke(foreign[i], 0xa5);
			check("an address of somebody else", "a byte", (uint32_t)chip_cx4.read(foreign[i]), ~0u);
		}
		for (unsigned i = 0x7fb0; i < 0x8000; i++) {
			poke(i, 0);
			check("7FB0-7FFF", "a byte", (uint32_t)chip_cx4.read(i), 0);
		}
		check("an address of somebody else", "the chip is as before", memcmp(&before, &me, sizeof(me)) != 0, 0);
	}
	/* after power on, before anybody has written to a port: 3 wait states, the flag Z is off */
	memset(sn.chip, 0, sizeof(sn.chip));
	chip_cx4.power(0);
	word(0, 0x0c03);
	word(1, 0x6411);
	word(2, 0xe060);
	word(3, 0xfc00);
	chip_cx4.begin();
	check("power on", "7F50", (uint32_t)chip_cx4.read(0x7f50), 0x33);
	start(0, 0);
	check("power on", "clocks of a program", finish(), in_clocks(512 * 4 + 4));
	check("power on", "R0", me.r[0], 0x11);
	fresh();
	for (unsigned i = 0; i < 48; i++)
		poke(0x7f80 + i, 0x40 + i);
	{						/* where read() has to give the bytes for DMA one by one */
		static const struct { uint32_t a; unsigned n; uint8_t param; } no[] = { { 0x6123, 0xade, 0 }, { 0x6c00, 1, 0 }, { 0x7f40, 1, 0 },
			{ 0x406000, 1, 0 }, { 0x7e6000, 1, 0 }, { 0x708000, 1, 0 }, { 0x4000, 1, 0 }, { 0x6100, 2, 0x08 }, { 0x6100, 2, 0x10 } };

		for (unsigned i = 0; i < sizeof(no) / sizeof(*no); i++) {
			sn.dma[5].param = no[i].param;
			check("DMA from elsewhere, or not upwards", "bytes", chip_cx4.dma(5, no[i].a, no[i].n) != NULL, 0);
		}
		sn.dma[5].param = 0;
	}
	for (unsigned i = 0; i < 16; i++)
		check("7F80-7FAF", "a register", me.r[i], (0x42 + i * 3) << 16 | (0x41 + i * 3) << 8 | (0x40 + i * 3));
	check("7F80-7FAF", "a byte", (uint32_t)chip_cx4.read(0x807faf), 0x6f);
	poke(0x6000, 1);
	poke(0x807bff, 2);
	check("the memory", "its first byte", (uint32_t)chip_cx4.read(0x3f7000), 1);
	check("the memory", "its last byte", (uint32_t)chip_cx4.read(0x6bff), 2);
	check("behind the memory", "nobody", (uint32_t)chip_cx4.read(0x6c00), ~0u);
	poke(0x700000, 0x55);
	check("70:0000", "a byte", (uint32_t)chip_cx4.read(0x700000), 0);
	check("70:0000", "is not the memory", (uint32_t)chip_cx4.read(0x6000), 1);

	/* a program runs: bit 6 of 7F5E, FF instead of the memory, vectors from 7F60-7F7F, and it does not listen */
	fresh();
	PROGRAM(0, 0, 0x6411, 0xe00c, 0xec00, 0xe060, 0xfc00);
	PROGRAM(1, 0, 0x6422, 0xe060, 0xfc00);
	poke(0x6000, 0x99);
	poke(0x7f6a, 0x34);
	poke(0x7f6b, 0x12);
	was = (uint8_t)chip_cx4.read(0x7f5e);
	check("nothing runs", "7F5E", was, 0);
	check("nothing runs", "a vector", (uint32_t)chip_cx4.vector(0xffea), ~0u);
	start(0, 0);
	check("it runs", "7F5E", (uint32_t)chip_cx4.read(0x7f5e), 0x40);
	check("it runs", "7F53", (uint32_t)chip_cx4.read(0x7f53), 0x40);
	check("it runs", "7F50", (uint32_t)chip_cx4.read(0x7f50), 0x44);
	check("it runs", "its memory", (uint32_t)chip_cx4.read(0x6000), 0xff);
	check("it runs", "a vector", (uint32_t)chip_cx4.vector(0xffea) | (uint32_t)chip_cx4.vector(0xffeb) << 8, 0x1234);
	start(1, 0);
	{
		chip_byte_t ask[2] = { { 0x7f5e, 0x40 }, { 0x6000, 0xff } };

		n = chip_cx4.silent(ask, 2, 1000000);
		check("nothing changes for so long", "clocks", n, in_clocks(512 * 5 + 5));
		check("nothing changes for so long", "clocks, if less is asked", chip_cx4.silent(ask, 1, 7), 7);
		ask[1].is = 0;
		check("nothing changes for so long", "clocks, with another byte", chip_cx4.silent(ask, 2, 1000000), 0);
		check("nothing changes for so long", "that is true", finish(), n);
		check("it is over", "clocks", (ask[0].is = 0, chip_cx4.silent(ask, 1, 1000000)), 1000000);
	}
	poke(0x7f7c, 0x78);
	sn.dma[3].param = 0;
	start(0, 0);
	check("it runs", "bytes for DMA", chip_cx4.dma(3, 0x6000, 1) != NULL, 0);
	check("it runs", "the last vector", (uint32_t)chip_cx4.vector(0xfffc), 0x78);
	sn.clock = me.until;				/* nobody has looked at the chip since */
	check("it is over", "bytes for DMA", chip_cx4.dma(3, 0x807123, 0xadd) != me.mem + 0x123, 0);
	start(0, 0);
	sn.clock = me.until;
	check("it is over", "a vector", (uint32_t)chip_cx4.vector(0xffea), ~0u);
	check("it is over", "its memory", (uint32_t)chip_cx4.read(0x6000), 0x11);
	check("it is over", "R0; the second start did not count", peek3(0x7f80), 0x11);
	check("it is over", "a vector", (uint32_t)chip_cx4.vector(0xffea), ~0u);

	/* The base is written while a program runs for a long time.  What a chip does then is not described, but here both
	 * versions have to do the same: a far jump to a page with the same number stays where it is */
	fresh();
	PROGRAM(0, 0, 0x6700, 0x6056, 0xe061, 0x6061, 0x8440, 0xe061, 0x1008, 0x0803, 0x0a0a, 0, 0x6411, 0xe060, 0xfc00);
	PROGRAM(1, 0, 0x080b, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0x6422, 0xe060, 0xfc00);
	poke3(0x7f49, 0x028200);
	start(0, 0);			/* page 1 is called 0 and lies in the first place */
	finish();
	poke3(0x7f49, 0x028000);
	poke(0x7f48, 1);		/* and page 0 in the second */
	finish();
	start(0, 0);
	poke3(0x7f49, 0x028200);
	check("the base is written while a program runs", "clocks", finish() > 900000, 1);
	check("the base is written while a program runs", "R0", me.r[0], 0x11);
	/* the same page in both places, and the program is in the second: there it stays, so it ends at the end of the page */
	fresh();
	PROGRAM(0, 0, 0x6700, 0x0a80);
	PROGRAM(0, 0x80, 0x6422, 0xe061, 0x08fe);
	PROGRAM(0, 0xfe, 0x0000, 0x0000);
	PROGRAM(1, 0, 0x6411, 0xe060, 0xfc00);
	poke(0x7f48, 1);
	finish();
	start(0, 0);			/* in the second place */
	poke(0x7f48, 0);
	finish();
	poke(0x7f48, 0);
	finish();
	me.r[0] = me.r[1] = 0;
	start(0, 0);
	finish();
	check("the same page twice", "R1", me.r[1], 0x22);
	check("the same page twice", "R0", me.r[0], 0);
	/* and the way back from another page leads to the page that has the number now, not to the one it came from */
	fresh();
	PROGRAM(1, 0, 0x6702, 0x6056, 0xe061, 0x6061, 0x8440, 0xe061, 0x1008, 0x0803, 0x2a10, 0x6411, 0xe060, 0xfc00);
	PROGRAM(2, 9, 0x6422, 0xe060, 0xfc00);
	PROGRAM(3, 0, 0x2810, 0xfc00);
	PROGRAM(3, 0x10, 0x3c00);
	poke3(0x7f49, 0x028200);
	start(2, 0);			/* page 3 is called 2 */
	finish();
	poke3(0x7f49, 0x028000);
	poke(0x7f4d, 1);
	poke(0x7f48, 1);
	finish();
	start(1, 0);
	poke3(0x7f49, 0x028200);
	finish();
	check("the base is written while a program runs", "R0 after a call", me.r[0], 0x22);
	/* a call in the last instruction of the last page: the way back is to page 0 */
	fresh();
	word(0x7f00 + 0xff, 0x2810);
	word(0x7f00 + 0x10, 0x3c00);
	PROGRAM(0, 0, 0x6411, 0xe060, 0xfc00);
	start(0x7fff, 0xff);
	finish();
	check("a call at 7FFF:FF", "the page", me.page, 0);
	check("a call at 7FFF:FF", "R0", me.r[0], 0x11);

	/* 7F47: bytes from the cartridge, over the end of a bank and of the memory */
	fresh();
	for (unsigned i = 0; i < 0x100; i++)
		rom[0x17f80 + i] = (uint8_t)(i * 3 + 1);
	poke3(0x7f40, 0x02fff0);
	poke(0x7f43, 0x20);
	poke(0x7f44, 0);
	poke(0x7f45, 0xf0);
	poke(0x7f46, 0x6b);
	poke(0x7f47, 0);
	check("a copy", "clocks", finish(), in_clocks(0x20 * 5));
	for (unsigned i = 0; i < 0x10; i++)
		check("a copy", "a byte", (uint32_t)chip_cx4.read(0x6bf0 + i), (uint8_t)((0x70 + i) * 3 + 1));
	poke(0x7f45, 0x10);
	poke(0x7f46, 0x60);
	poke(0x7f47, 0);
	finish();
	for (unsigned i = 0; i < 0x20; i++)
		check("a copy over the end of a bank", "a byte", (uint32_t)chip_cx4.read(0x6010 + i),
			i < 0x10 ? (uint8_t)((0x70 + i) * 3 + 1) : 0);	/* 03:0000 is no address of the cartridge */
	poke(0x7f46, 0x40);
	poke(0x7f40, 0);
	poke(0x7f47, 0);
	finish();
	check("a copy to 4010", "a byte", (uint32_t)chip_cx4.read(0x6010), (uint8_t)(0x70 * 3 + 1));
	poke(0x7f40, 0x80);
	poke(0x7f45, 0xf8);
	poke(0x7f46, 0x6b);
	poke(0x7f47, 0);
	finish();
	check("a copy over the end of the memory", "its last byte", (uint32_t)chip_cx4.read(0x6bff), 7 * 3 + 1);
	check("a copy over the end of the memory", "what lies behind it", ((uint8_t *)&me)[sizeof(cx4_t)], 0);

	rom[0x187ff] = 0x77;
	poke3(0x7f40, 0x038000);		/* 800h bytes */
	poke(0x7f43, 0);
	poke(0x7f44, 8);
	poke(0x7f45, 0);
	poke(0x7f46, 0x60);
	poke(0x7f47, 0);
	check("a copy of 800h bytes", "clocks", finish(), in_clocks(0x800 * 5));
	check("a copy of 800h bytes", "the last one", (uint32_t)chip_cx4.read(0x67ff), 0x77);

	/* pages above 255, by 7F4F and by 7F48 */
	fresh();
	PROGRAM(0x104, 0, 0x6455, 0xe060, 0xfc00);
	start(0x104, 0);
	finish();
	check("page 104", "R0", me.r[0], 0x55);
	fresh();
	poke(0x7f4d, 4);
	poke(0x7f4e, 1);
	poke(0x7f48, 0);
	finish();
	start(0x104, 0);
	check("page 104 is there already", "clocks", finish(), in_clocks(3));

	/* 7F48 reads a page in advance */
	fresh();
	PROGRAM(5, 0, 0xfc00);
	poke(0x7f4d, 5);
	poke(0x7f48, 1);
	check("7F48", "clocks", finish(), in_clocks(512 * 5));
	start(5, 0);
	check("7F48", "clocks of a program in that page", finish(), 1);
	fresh();
	word(0, 0xfc00);
	poke3(0x7f49, 0x008000);
	start(0, 0);
	check("the first page of the cartridge", "clocks", finish(), in_clocks(512 * 5 + 1));
	/* the base: another place in the cartridge, a page from its beginning on; its lowest 9 bits do not count */
	fresh();
	PROGRAM(128, 0, 0x6433, 0xe060, 0xfc00);
	poke3(0x7f49, 0x8481ff);
	start(127, 0);
	finish();
	check("7F49-7F4B", "R0", me.r[0], 0);
	start(0, 0);
	finish();
	check("7F49-7F4B", "R0", me.r[0], 0x33);
	poke3(0x7f49, 0x028000);
	start(128, 0);
	check("7F49-7F4B", "clocks, the same page under another number", finish(), in_clocks(3));
}
static void test_ends(void)
{
	static uint8_t a[sizeof(cx4_t)];
	static cx4_t c;

	/* instructions that are not described, or not done: names, bits and kinds */
	static const uint16_t odd[] = { 0x0400, 0x0900, 0x2000, 0x2402, 0x2900, 0x4400, 0x4804, 0x5020, 0x5800, 0x5b00, 0x5c00,
		0x6004, 0x612f, 0x6804, 0x6b00, 0x6f00, 0x7004, 0x7100, 0x7a00, 0x7e00, 0x8004, 0x9804, 0x9960, 0x9d00, 0xa004, 0xc161, 0xc500,
		0xd061 | 0x200, 0xe020, 0xe050, 0xe200, 0xe400, 0xe804, 0xeb00, 0xef00, 0xf050, 0xf160, 0xf400, 0xf800 };

	for (unsigned i = 0; i < sizeof(odd) / sizeof(*odd); i++) {
		char name[8];

		snprintf(name, sizeof(name), "%04x", odd[i]);
		fresh();
		PROGRAM(0, 0, 0x6411, 0xe060, odd[i], 0x6422, 0xe061, 0xfc00);
		start(0, 0);
		finish();
		check(name, "the program has ended", me.busy, 0);
		check(name, "it is remembered", me.odd, odd[i]);
		check(name, "R0", me.r[0], 0x11);
		check(name, "R1", me.r[1], 0);
	}
	/* A program without an end: the machine goes on, and it makes no difference how often somebody looks */
	for (int often = 0; often < 2; often++) {
		fresh();
		PROGRAM(0, 0, 0x6060, 0x8401, 0xe060, 0x2804, 0x0800, 0x3c00);
		start(0, 0);
		for (uint32_t i = 0; i < 3000000; i += often ? 999 : 3000000 - 999) {
			sn.clock = 1000 + i;
			chip_cx4.run(sn.clock);
		}
		sn.clock = 1000 + 3000000;
		chip_cx4.run(sn.clock);
		check("without an end", "busy", me.busy, 1);
		check("without an end", "has done much", me.r[0] > 100000, 1);
		if (often)
			check("without an end", "is the same", memcmp(a, &me, sizeof(a)), 0);
		memcpy(a, &me, sizeof(a));
	}
	poke(0x6000, 0x12);
	chip_cx4.power(1);
	check("the reset button", "7F5E", (uint32_t)chip_cx4.read(0x7f5e), 0);
	check("the reset button", "the memory stays", (uint32_t)chip_cx4.read(0x6000), 0x12);
	check("a state", "size", chip_cx4.state <= CHIP_MOST && chip_cx4.state >= sizeof(cx4_t), 1);
	memcpy(&c, &me, sizeof(c));
	check("a state", "fits", (uint32_t)chip_cx4.fits(&c), 1);
	c.depth = 8;
	check("a state with 8 calls", "fits", (uint32_t)chip_cx4.fits(&c), 0);
	c.depth = 0;
	c.now = 2;
	check("a state in a third page", "fits", (uint32_t)chip_cx4.fits(&c), 0);
	c.now = 0;
	c.part = 2000000;
	check("a state with too much of a clock", "fits", (uint32_t)chip_cx4.fits(&c), 0);
	c.part = 0;
	c.page = 0x8000;
	check("a state with a page that is none", "fits", (uint32_t)chip_cx4.fits(&c), 0);
	c.page = 0;
	c.open = 1;
	c.held[c.now] = 0x3ffff;
	check("a state with a page over the end", "fits", (uint32_t)chip_cx4.fits(&c), 0);
	c.open = 0;
	check("a state without a program", "fits", (uint32_t)chip_cx4.fits(&c), 1);
}

/* ---------------------------------------------------------------- beside the small interpreter */

#ifdef SMALL
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#include SMALL
#pragma GCC diagnostic pop
static uint8_t small_bus(uint32_t a) { return outside(a); }
static unsigned beside_small(unsigned cases)
{
	static uint8_t m[0x2000];
	static hg_t h;

	fresh();
	hg_tables();
	hg_bus = small_bus;
	for (unsigned i = 0; i < 1024; i++)
		check("beside the small interpreter", "the table", table[i], hg_rom[i]);
	for (unsigned i = 0; i < cases && !bad; i++) {
		for (unsigned pc = 0; pc < 256; pc++) {
			unsigned op = some_instruction(pc), kind = op >> 10;

			if (kind >= 0x02 && kind < 0x0f)		/* no jumps back, so it ends */
				op = kind == 0x09 ? op : (op & 0xfc00) | (pc + 1 + any(20) > 255 ? 255 : pc + 1 + any(20));
			if (!known(op) || op == 0x612e || kind == 0x0f || kind == 0x07 || kind == 0x1e || kind == 0x3f)
				op = 0;
			if (kind == 0x1c || kind == 0x1a || kind == 0x3a)
				op &= 0xff00;			/* it knows them only with A */
			word(0x8000 + pc, pc > 252 ? 0xfc00 : op);
			if (pc < 250 && one_in(30)) {
				word(0x8000 + pc, 0x612e);
				word(0x8001 + pc, 0x4000);
				word(0x8002 + pc, 0x1c00);
				pc += 2;
			}
		}
		chip_cx4.begin();
		chip_cx4.power(0);
		poke3(0x7f49, 0x028000);
		for (unsigned k = 0; k < 0xc00; k++)
			m[k] = me.mem[k] = (uint8_t)any(256);
		for (unsigned k = 0; k < 16; k++) {
			uint32_t v = rounded();

			poke3(0x7f80 + k * 3, v);
			m[0x1f80 + k * 3] = (uint8_t)v;
			m[0x1f81 + k * 3] = (uint8_t)(v >> 8);
			m[0x1f82 + k * 3] = (uint8_t)(v >> 16);
		}
		memset(&h, 0, sizeof(h));
		h.a = me.a = rounded();
		h.mar = me.from = rounded() | 0x8000;
		h.dpr = me.base = rounded();
		h.ram = me.ram = rounded();
		h.z = !me.nz;
		start(0, 0);
		if (hg_run(&h, m, rom + 0x10000, 0, 0) || me.open || me.odd) {
			wrong("beside the small interpreter", "an end", me.odd, 0);
			break;
		}
		check("beside the small interpreter", "A", me.a, h.a);
		check("beside the small interpreter", "the product", me.low, h.mul & 0xffffff);
		check("beside the small interpreter", "the product", me.high, h.mul >> 24 & 0xffffff);
		check("beside the small interpreter", "ext", me.ext, h.mdr);
		check("beside the small interpreter", "rom", me.rom, h.rom);
		check("beside the small interpreter", "ram", me.ram, h.ram);
		check("beside the small interpreter", "from", me.from, h.mar);
		check("beside the small interpreter", "base", me.base, h.dpr);
		check("beside the small interpreter", "the page", me.next, h.p);
		check("beside the small interpreter", "N", me.nz >> 23, (uint32_t)h.n);
		check("beside the small interpreter", "Z", !me.nz, (uint32_t)h.z);
		check("beside the small interpreter", "C", me.carry, (uint32_t)h.c);
		check("beside the small interpreter", "V", me.over, (uint32_t)h.v);
		for (unsigned k = 0; k < 16; k++)
			check("beside the small interpreter", "a register", me.r[k], h.r[k]);
		check("beside the small interpreter", "the memory", memcmp(m, me.mem, 0xc00) != 0, 0);
		if (bad)
			printf("  case %u\n", i);
	}
	return cases;
}
#endif

int main(int n, char **v)
{
	unsigned cases = n > 1 ? (unsigned)atoi(v[1]) : 100;

	seed = n > 2 && atoi(v[2]) ? (uint32_t)atoi(v[2]) : 1;
#ifdef CPU_ASM
	snes_block = calloc(1, sizeof(snes_t));
	simple_cx4.begin();
#endif
	chip_cx4.begin();
#ifdef CPU_ASM
	really_enter = enter;
	enter = enter_and_look;
	check("what the made code looks at", "its place, modulo 32", (uint32_t)(uintptr_t)&seen % 32, 0);
#endif
	test_sums();
	test_numbers();
	test_moves();
	test_memory();
	test_jumps();
	test_time();
	test_ports();
	test_files();
	test_ends();
#ifdef SMALL
	printf("%u programs beside the small interpreter\n", beside_small(cases * (sizeof(void *) == 4 ? 1 : 10)));
#endif
#ifdef CPU_ASM
	unsigned done = 0;

	for (; done < cases && !bad; done++) {
		uint32_t s = seed;

		if (!random_case()) {
			printf("  case %u, seed %u\n", done, s);
			bad++;
		}
	}
	printf("%u programs in both versions, %u times into the made code\n", done, entered);
	bad += !entered + spoiled;
#endif
	puts(bad ? "Cx4: WRONG, see above" : "Cx4: all right");
	return bad != 0;
}
#endif
