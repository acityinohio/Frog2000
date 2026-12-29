/* SPDX-License-Identifier: MIT
 *
 * test/cx4.c [CASES [SEED]]: the Cx4.  test/cx4.sh builds it: this file twice, with SIMPLE for the simple version.
 *
 * On the console's processor the programs of the chip are translated (chips/cx4_mips.h).  Programs made up at random run in
 * both versions, in pieces of any length: after each piece all registers, flags, memory and cycles must be the same.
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
#include "../chips/cx4.c"

cart_t cart;
static uint8_t rom[0x40000];
const uint8_t *cart_rom(uint32_t offset) { return rom + (offset & 0x3ffff); }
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

#ifdef CPU_ASM
/* ---------------------------------------------------------------- programs made up at random, in both versions */

extern struct snes_simple simple;
extern const chip_t simple_cx4;
uint32_t simple_go(uint32_t cycles);
#define it (*(cx4_t *)(void *)((uint8_t *)&simple + offsetof(snes_t, chip)))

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
	case 11: return one_in(4) ? 0x7900 | any(2) : one_in(2) ? 0x7c00 | any(2) << 8 | any(5) : one_in(2) ? 0x5900 | any(2) << 8 : 0;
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

int main(int n, char **v)
{
	unsigned cases = n > 1 ? (unsigned)atoi(v[1]) : 100, bad = 0;

	seed = n > 2 ? (uint32_t)atoi(v[2]) : 1;
#ifdef CPU_ASM
	snes_block = calloc(1, sizeof(snes_t));
	simple_cx4.begin();
#endif
	chip_cx4.begin();
#ifdef CPU_ASM
	for (unsigned i = 0; i < cases && !bad; i++) {
		uint32_t s = seed;

		if (!random_case()) {
			printf("  case %u, seed %u\n", i, s);
			bad = 1;
		}
	}
	printf("%u programs in both versions%s\n", cases, bad ? "" : ": the same");
#endif
	return bad != 0;
}
#endif
