/* SPDX-License-Identifier: MIT
 *
 * cart.c: checks ../cart.c with made-up cartridges: files, chips and their repeats, bank registers, countries, battery
 * memory, EEPROM, odd boards, the boards of Master System and Game Gear, and that no file and no state can make it read or
 * write beside its memory.  Returns 1 if anything is wrong.  cart_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -I.. -o cart cart.c && ./cart [HOW MANY RANDOM FILES]
 *   cc -std=gnu11 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover -I.. -o cart cart.c && ./cart
 *   both once more with -DSAVE_PACKED=0: the other kind of save file
 *   ./cart GAME...    says what cart.c thinks of these files
 *
 * Written from: ../facts/cartridges.md; the number of the fact stands with each check, and the expected values are worked
 * out by hand from it.  No source of an emulator was read for it.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../cart.c"

md_t md;

/* ---------------------------------------------------------------- counting */

static unsigned checks, wrong, group_checks, group_wrong;

__attribute__((format(printf, 2, 3))) static void check(int good, const char *text, ...)
{
	va_list v;

	group_checks++;
	if (good)
		return;
	if (++group_wrong > 6)
		return;
	printf("  WRONG: ");
	va_start(v, text);
	vprintf(text, v);
	va_end(v);
	printf("\n");
}
static void is(const char *what, unsigned long got, unsigned long want)
{
	check(got == want, "%s: %lx, should be %lx", what, got, want);
}
static void group(const char *name)
{
	printf("%-44s %8u checks, %u wrong\n", name, group_checks, group_wrong);
	checks += group_checks;
	wrong += group_wrong;
	group_checks = group_wrong = 0;
}

/* ---------------------------------------------------------------- made-up files */

static uint8_t *file, *all;		/* all: what malloc gave.  The room has a fence behind it */
static uint32_t file_size;
static uint16_t *room;
enum { FENCE = 64 };

/* what is at byte i of a program: neighbours and the same place in another chip differ.  Never 32 (LD (nn),A), and no
 * address that names() could take for one */
static uint8_t made(uint32_t i)
{
	uint32_t h = (i / 2 + 1) * 0x9e3779b1u;

	h = (h ^ h >> 15) * 0x85ebca6bu;
	return (uint8_t)((h >> (i & 1 ? 9 : 17)) | 0x81);
}
static void put(uint32_t at, const char *text) { memcpy(file + at, text, strlen(text)); }
static void put_long(uint32_t at, uint32_t v)
{
	for (int i = 0; i < 4; i++)
		file[at + i] = (uint8_t)(v >> (24 - 8 * i));
}
static void put_word(uint32_t at, unsigned v)
{
	file[at] = (uint8_t)(v >> 8);
	file[at + 1] = (uint8_t)v;
}
static void new_file(uint32_t size)
{
	free(file);
	file = malloc(size ? size : 1);
	file_size = size;
	for (uint32_t i = 0; i < size; i++)
		file[i] = made(i);
}
/* a Genesis game with an ordinary head */
static void genesis(uint32_t size)
{
	new_file(size);
	put_long(0, 0xfffffe00);
	put_long(4, 0x00000200);
	memset(file + 0x100, ' ', 0x100);
	put(0x100, "SEGA MEGA DRIVE (C)TEST 1990.JAN");
	put(0x180, "GM 00000000-00");
	put(0x190, "J");
	put(0x1f0, "JUE");
}
static void entry(unsigned kind, unsigned second, uint32_t from, uint32_t to)
{
	put(0x1b0, "RA");
	file[0x1b2] = (uint8_t)kind;
	file[0x1b3] = (uint8_t)second;
	put_long(0x1b4, from);
	put_long(0x1b8, to);
}
static const char *load(unsigned machine)
{
	const char *why;
	size_t n = file_size + 0x80000;		/* exactly what md.h promises */

	free(all);
	all = malloc(n + FENCE);
	room = (uint16_t *)(void *)all;
	memset(all, 0x5a, n);
	memset(all + n, 0xc3, FENCE);
#ifdef __SANITIZE_ADDRESS__			/* there the end of the block is the fence */
	all = realloc(all, n);
	room = (uint16_t *)(void *)all;
#endif
	memset(&md, 0, sizeof(md));
	why = cart_load(file, file_size, room, machine);
	if (!why)
		cart_power();
	md.open_bus = 0x5aa5;
#ifndef __SANITIZE_ADDRESS__
	for (int i = 0; i < FENCE; i++)
		check(all[n + i] == 0xc3, "the room is too small for a file of %u bytes", file_size);
#endif
	return why;
}
static void play(void)				/* loads a Genesis game that has to run */
{
	const char *why = load(GENESIS);

	check(!why, "refused: %s", why ? why : "");
	if (why)
		exit((printf("cannot go on\n"), 1));
}
static unsigned made_word(uint32_t at) { return (unsigned)made(at) << 8 | made(at + 1); }
/* address a must show byte at of the program */
static void shows(uint32_t a, uint32_t at)
{
	for (uint32_t i = 0; i < 0x20; i += 2)
		check(cart_read(a + i) == made_word(at + i), "%06x shows %04x and not the program at %06x", a + i, cart_read(a + i),
		      at + i);
}
static void shows_bus(uint32_t a) { check(cart_read(a) == 0x5aa5, "%06x answers with %04x", a, cart_read(a)); }

/* ---------------------------------------------------------------- section 1: files */

/* the opposite of fact 1.3, written down once more: a block has first the odd bytes, then the even ones */
static void interleave(int marks)
{
	uint32_t n = file_size;
	uint8_t *to = calloc(1, n + 0x200);

	to[0] = (uint8_t)(n / 0x4000);
	if (marks) {
		to[8] = 0xaa;
		to[9] = 0xbb;
	}
	for (uint32_t block = 0; block < n; block += 0x4000)
		for (uint32_t i = 0; i < 0x2000; i++) {
			to[0x200 + block + i] = file[block + 2 * i + 1];
			to[0x200 + block + 0x2000 + i] = file[block + 2 * i];
		}
	free(file);
	file = to;
	file_size = n + 0x200;
}
static void in_front(void)
{
	uint8_t *to = malloc(file_size + 0x200);

	memset(to, 0x11, 0x200);
	memcpy(to + 0x200, file, file_size);
	free(file);
	file = to;
	file_size += 0x200;
}
static void as_made(uint32_t size, const char *what)
{
	uint32_t bad = 0;

	is(what, cart.size, size);
	for (uint32_t i = 0x200; i < size; i += 2)
		bad += cart.rom[i / 2] != made_word(i);
	check(!bad, "%s: %u words differ", what, bad);
	check(cart_read(0x100) == ('S' << 8 | 'E') || cart_read(0x100) == ' ' << 8 || cart_read(0x100) == made_word(0x100),
	      "%s: the head", what);
}

static void files(void)
{
	static const uint32_t small[] = { 0, 1, 2, 3, 255, 256, 257, 510, 511 };

	genesis(0x20000);
	play();
	as_made(0x20000, "plain (1.1)");
	is("a byte with an even address is the upper half (md.h)", cart.rom[0x100 / 2], 'S' << 8 | 'E');

	genesis(0x20000);
	in_front();
	play();
	as_made(0x20000, "512 bytes in front (1.2)");

	genesis(0x20000);
	interleave(0);
	play();
	as_made(0x20000, "interleaved (1.3)");

	genesis(0x20000);
	memset(file + 0x100, 0, 0x100);		/* no SEGA: the marks have to do */
	interleave(1);
	play();
	is("interleaved without a head (1.4)", cart.size, 0x20000);
	is("interleaved without a head: first word", cart_read(0x200), made_word(0x200));

	genesis(0x20000);
	memset(file + 0x100, 0, 0x100);
	in_front();
	play();
	is("in front, without a head (1.4)", cart_read(0x200), made_word(0x200));

	genesis(0x20000);
	put(0x100, " SEGA GENESIS   ");
	interleave(0);
	play();
	is("SEGA one place further (1.4)", cart_read(0x100), ' ' << 8 | 'S');

	/* fact 1.5: a file that is not padded and as long as one from a copier stays as it is */
	genesis(0x8200);
	play();
	for (uint32_t i = 0x200; i < 0x8200; i += 2)
		check(cart_read(i) == made_word(i), "not padded (1.5): %x", i);
	for (uint32_t i = 0x8200; i < 0x10000; i += 0x100)
		is("behind the end is FF (2.4)", cart_read(i), 0xffff);
	is("and it counts as a chip of 64 KiB", cart.size, 0x10000);
	genesis(0x4001);			/* an odd length */
	play();
	is("odd length: the last word", cart_read(0x4000), made(0x4000) << 8 | 0xff);
	is("odd length: behind it", cart_read(0x4002), 0xffff);

	for (unsigned i = 0; i < sizeof(small) / sizeof(*small); i++)
		for (unsigned m = GENESIS; m <= GAME_GEAR; m++) {
			new_file(small[i]);
			check(!!load(m), "%u bytes were loaded", small[i]);
			is("nothing is left of it", cart.size, 0);
		}
	genesis(0x20000);
	put_long(4, 0x201);
	check(!!load(GENESIS), "an odd start address was loaded (1.6)");
	put_long(4, 0x400000);
	check(!!load(GENESIS), "a start address without a program was loaded (1.6)");
	put_long(4, 0xff000200);		/* the upper byte counts for nothing */
	check(!load(GENESIS), "a start address with something in its upper byte was refused");
	put(0x100, "SEGA 32X        ");
	check(load(GENESIS) && strstr(load(GENESIS), "32X"), "32X (6.7)");
	put(0x100, "SEGA PICO       ");
	check(load(GENESIS) && strstr(load(GENESIS), "Pico"), "Pico (6.7)");
	genesis(0x20000);
	put(0x150, "Virtua Racing");
	check(load(GENESIS) && strstr(load(GENESIS), "SVP"), "SVP (6.6), overseas name");
	genesis(0x20000);
	put(0x120, "VIRTUA RACING");
	check(load(GENESIS) && strstr(load(GENESIS), "SVP"), "SVP (6.6), name in Japan");
	new_file(0x1000200);
	check(!!load(GENESIS), "more than 16 MiB were loaded");
	new_file(0x500000);
	check(!!load(MASTER_SYSTEM), "5 MiB for the Master System were loaded");
	group("files (1, 6.6, 6.7)");
}

/* ---------------------------------------------------------------- section 2: chips and banks */

static void chips(void)
{
	/* size, address, byte of the program: facts 2.2, 2.3 */
	static const uint32_t t[][3] = {
		{ 0x20000, 0x20000, 0 }, { 0x20000, 0x3ffe0, 0x1ffe0 }, { 0x20000, 0x3fffe0, 0x1ffe0 }, { 0x20000, 0x123400, 0x3400 },
		{ 0x80000, 0x80200, 0x200 }, { 0x80000, 0x3fffe0, 0x7ffe0 },
		{ 0xa0000, 0x9ff00, 0x9ff00 }, { 0xa0000, 0xa0200, 0x80200 }, { 0xa0000, 0xe0200, 0x80200 }, { 0xa0000, 0x100200, 0x200 },
		{ 0xc0000, 0xc0200, 0x80200 }, { 0xc0000, 0x1fff00, 0xbff00 },
		{ 0x100000, 0x200200, 0x200 }, { 0x100000, 0x3fff00, 0xfff00 },
		{ 0x140000, 0x140200, 0x100200 }, { 0x140000, 0x1c0200, 0x100200 }, { 0x140000, 0x340200, 0x100200 },
		{ 0x180000, 0x180200, 0x100200 }, { 0x180000, 0x200200, 0x200 }, { 0x180000, 0x3fff00, 0x17ff00 },
		{ 0x200000, 0x200200, 0x200 }, { 0x200000, 0x3fff00, 0x1fff00 },
		{ 0x280000, 0x280200, 0x200200 }, { 0x280000, 0x300200, 0x200200 }, { 0x280000, 0x3fff00, 0x27ff00 },
		{ 0x300000, 0x2fff00, 0x2fff00 }, { 0x300000, 0x300200, 0x200200 }, { 0x300000, 0x3fff00, 0x2fff00 },
		{ 0x380000, 0x37ff00, 0x37ff00 }, { 0x380000, 0x380200, 0x300200 }, { 0x380000, 0x3fff00, 0x37ff00 },
		{ 0x400000, 0x3fff00, 0x3fff00 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		if (!i || t[i][0] != t[i - 1][0]) {
			genesis(t[i][0]);
			play();
			is("size", cart.size, t[i][0]);
			check(cart.mask + 1 >= cart.size && cart.mask / 2 + 1 < cart.size, "mask %x for %x", cart.mask, cart.size);
			is("nothing but program", cart.plain, t[i][0]);
			is("no battery memory", cart.sram_size, 0);
			for (uint32_t a = 0x200; a < cart.size; a += 0x3ff0)
				check(cart_read(a) == made_word(a), "size %x, address %x", cart.size, a);
		}
		if (t[i][2])				/* what lies at 0 is the head */
			shows(t[i][1], t[i][2]);
	}
	shows_bus(0x400000);				/* fact 2.1 */
	shows_bus(0x7ffffe);
	shows_bus(0x9ffffe);
	cart_write(0x1000, 0, 3);
	is("a program cannot be written", cart_read(0x1000), made_word(0x1000));
	group("chips and their repeats (2.1-2.4)");

	/* facts 2.5 to 2.7: 5 MiB */
	genesis(0x500000);
	play();
	is("the first bank is always there", cart.plain, 0x80000);
	for (uint32_t a = 0x200; a < 0x400000; a += 0x7ff10)
		check(cart_read(a & ~1u) == made_word(a & ~1u), "start: %x", a);
	for (unsigned r = 1; r < 8; r++)
		for (unsigned page = 0; page < 10; page++) {
			cart_port(0xa130f1 + 2 * r, (uint8_t)page);
			shows(r * 0x80000 + 0x200, page * 0x80000u + 0x200);
			shows(r * 0x80000 + 0x7ffe0, page * 0x80000u + 0x7ffe0);
			shows((r == 7 ? 6 : r + 1) * 0x80000 + 0x10000, (r == 7 ? 9 : r + 1) * 0x80000u + 0x10000);
			if (page == 9)			/* leave it: the next round looks at this one, too */
				cart_port(0xa130f1 + 2 * r, r == 6 ? 9 : (uint8_t)r);
		}
	cart_port(0xa130f3, 10);			/* 5 MiB are 4 and 1: page 10 is 8 again (2.3) */
	shows(0x80200, 0x400200);
	cart_port(0xa130f3, 1);
	cart_port(0xa130f2, 5);				/* the registers are at the odd addresses */
	shows(0x80200, 0x80200);
	cart_port(0xa130e3, 5);
	shows(0x80200, 0x80200);
	cart_port(0xa130f1, 5);				/* there is none for the first piece */
	shows(0x200, 0x200);
	cart_port(0xa130f3, 0x85);
	cart_power();
	shows(0x80200, 0x80200);

	genesis(0x100000);
	put(0x100, "SEGA SSF        ");
	play();
	cart_port(0xa130f5, 1);
	shows(0x100200, 0x80200);
	genesis(0x20000);				/* smaller than a bank */
	put(0x100, "SEGA SSF        ");
	play();
	is("128 KiB with banks: only program", cart.plain, 0x20000);
	shows(0x20200, 0x200);
	shows(0x3a0200, 0x200);
	genesis(0x100000);				/* an ordinary cartridge has no such registers */
	play();
	cart_port(0xa130f3, 0);
	shows(0x80200, 0x80200);
	group("bank registers (2.5-2.7)");
}

/* ---------------------------------------------------------------- section 3: the head */

static void head(void)
{
	/* 1F0-1F2, overseas, 50 Hz: facts 3.4 to 3.7 */
	static const struct { const char *text; uint8_t overseas, pal; } t[] = {
		{ "JUE", 1, 0 }, { "J  ", 0, 0 }, { "U  ", 1, 0 }, { "E  ", 1, 1 }, { "JE ", 0, 0 }, { "JU ", 1, 0 }, { "UE ", 1, 0 },
		{ " U ", 1, 0 }, { "  E", 1, 1 }, { "J E", 0, 0 }, { "  J", 0, 0 }, { "e  ", 1, 1 }, { "j  ", 0, 0 },
		{ "1  ", 0, 0 }, { "2  ", 0, 1 }, { "3  ", 0, 0 }, { "4  ", 1, 0 }, { "5  ", 1, 0 }, { "8  ", 1, 1 }, { "9  ", 0, 0 },
		{ "A  ", 1, 1 }, { "B  ", 0, 0 }, { "C  ", 1, 0 }, { "D  ", 1, 0 }, { "F  ", 1, 0 }, { "0  ", 1, 0 }, { "   ", 1, 0 },
		{ "\0\0\0", 1, 0 }, { "\xff\xff\xff", 1, 0 }, { "a  ", 1, 1 }, { "K  ", 1, 0 }, { "AE ", 1, 1 }, { "E4 ", 1, 1 }, { "JA ", 0, 0 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		genesis(0x20000);
		memcpy(file + 0x1f0, t[i].text, 3);
		play();
		check(cart.overseas == t[i].overseas && cart.pal == t[i].pal, "country %.3s: overseas %u, 50 Hz %u", t[i].text, cart.overseas,
		      cart.pal);
	}
	genesis(0x20000);
	memcpy(file + 0x1f0, "E   J           ", 16);	/* only three places count (3.4) */
	play();
	is("the fourth place", cart.pal, 1);
	genesis(0x20000);
	memset(file + 0x100, 'E', 0x100);		/* no head at all */
	play();
	is("without a head: 60 Hz", cart.pal, 0);
	is("without a head: overseas", cart.overseas, 1);

	/* fact 3.8 */
	genesis(0x20000);
	play();
	is("1990, J: three buttons", cart.six_buttons, 0);
	put(0x190, "J6");
	play();
	is("1990, J6: six buttons", cart.six_buttons, 1);
	put(0x190, "J ");
	file[0x19f] = '6';
	play();
	is("the letter in the last place", cart.six_buttons, 1);
	file[0x19f] = ' ';
	file[0x1a0] = '6';
	play();
	is("the letter behind the last place", cart.six_buttons, 0);
	put(0x118, "1993");
	play();
	is("1993", cart.six_buttons, 1);
	put(0x118, "1992");
	play();
	is("1992", cart.six_buttons, 0);
	put(0x118, "19X4");
	play();
	is("a year that is none", cart.six_buttons, 0);
	group("country, speed, pad (3)");
}

/* ---------------------------------------------------------------- section 4: battery memory */

static void memory(void)
{
	/* kind, first, last address: lanes, bytes, battery: facts 4.1 to 4.3 */
	static const struct { uint32_t kind, from, to, lanes, size, battery; } t[] = {
		{ 0xf8, 0x200001, 0x203fff, 1, 0x2000, 1 }, { 0xf8, 0x200000, 0x20ffff, 1, 0x8000, 1 },
		{ 0xf8, 0x200001, 0x2003ff, 1, 0x200, 1 }, { 0xf0, 0x200000, 0x203ffe, 2, 0x2000, 1 },
		{ 0xe0, 0x200000, 0x203fff, 3, 0x4000, 1 }, { 0xe0, 0x200000, 0x20ffff, 3, 0x10000, 1 },
		{ 0xb8, 0x200001, 0x203fff, 1, 0x2000, 0 }, { 0xb0, 0x200000, 0x203ffe, 2, 0x2000, 0 },
		{ 0xa0, 0x200000, 0x203fff, 3, 0x4000, 0 }, { 0xf8, 0x300001, 0x303fff, 1, 0x2000, 1 },
		{ 0xf8, 0x200001, 0x21ffff, 1, 0x10000, 1 },
		/* fact 4.5: a kind that is none */
		{ 0x20, 0x200001, 0x203fff, 1, 0x2000, 1 }, { 0x00, 0x200000, 0x203fff, 3, 0x4000, 1 }, { 0x98, 0x200000, 0x203fff, 3, 0x4000, 1 },
		/* more than there is room for: the beginning of it */
		{ 0xf8, 0x200001, 0x3fffff, 1, 0x10000, 1 }, { 0xe0, 0x200000, 0x3fffff, 3, 0x10000, 1 },
		/* fact 4.5: addresses that cannot be right */
		{ 0xf8, 0, 0, 1, 0x8000, 1 }, { 0xf8, 0x20ffff, 0x200001, 1, 0x8000, 1 }, { 0xe0, 0xff0000, 0xffffff, 3, 0x10000, 1 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		uint32_t from = t[i].from & ~1u, n = t[i].size, step = t[i].lanes == 3 ? 1 : 2, first = t[i].lanes == 1;
		uint32_t gap = SAVE_PACKED ? 1 : step;	/* 10.1: in the file, from one byte of the memory to the next */

		if (n * gap > SRAM_MOST)
			n = SRAM_MOST / gap;
		if (from < 0x200000 || t[i].from > t[i].to || from >= 0x400000)
			from = 0x200000;
		genesis(0x20000);
		entry(t[i].kind, 0x20, t[i].from, t[i].to);
		play();
		is("bytes", cart.sram_size, n * gap);
		is("lanes", cart.sram_lanes, t[i].lanes);
		is("battery", cart.battery, t[i].battery);
		is("first address", cart.sram_from, from);
		is("last address", cart.sram_to, from + n * step - 1);
		is("the program ends below it", cart.plain, 0x20000);
		is("a new one is full of FF (4.9)", md.sram[n - 1], 0xff);
		/* one after the other as bytes, without the switch (4.8) */
		for (uint32_t k = 0; k < n; k++) {
			uint32_t a = from + first + k * step;

			cart_write(a & ~1u, (uint16_t)((k * 7 + k / 251) & 0xff) * 0x101, a & 1 ? 1 : 2);
		}
		for (uint32_t k = 0; k < n; k++) {
			uint32_t a = from + first + k * step;
			unsigned v = (k * 7 + k / 251) & 0xff, got = cart_read(a & ~1u);

			check(md.sram[k * gap + (gap == 2 && first)] == v, "byte %x of the memory in the file (10.1)", k);
			check(gap == 1 || md.sram[k * gap + !first] == 0xff, "beside byte %x in the file (10.1)", k);
			check((a & 1 ? got & 0xff : got >> 8) == v, "address %x", a);
			if (step == 2)
				check((a & 1 ? got >> 8 : got & 0xff) == (a & 1 ? 0x5au : 0xa5u), "the other half at %x (4.10)", a);
		}
		cart_power();
		is("power on leaves it (4.9)", md.sram[gap + (gap == 2 && first)], 7);
		cart_write(from, 0x1234, 3);		/* a word */
		is("a word", cart_read(from), t[i].lanes == 3 ? 0x1234 : t[i].lanes == 1 ? 0x5a34 : 0x12a5);
		cart_write(from, 0xabcd, t[i].lanes == 1 ? 2 : 1);	/* a byte on the other side */
		is("a byte beside it", cart_read(from), t[i].lanes == 3 ? 0x12cd : t[i].lanes == 1 ? 0x5a34 : 0x12a5);
		if (from + n * step + 0x200 < 0x300000 && t[i].to == from + n * step - 1)
			shows(from + n * step + 0x200, (from + n * step + 0x200) & 0x1ffff);
	}
	group("battery memory: entries (4.1-4.5, 4.9, 4.10)");

	/* fact 4.8: beside the program it is always there, whatever A130F1 says */
	genesis(0x200000);
	entry(0xf8, 0x20, 0x200001, 0x203fff);
	play();
	is("2 MiB: no switch", cart.switched, 0);
	is("2 MiB: only program", cart.plain, 0x200000);
	for (unsigned v = 0; v < 4; v++) {
		cart_port(0xa130f1, (uint8_t)v);
		cart_write(0x200000, (uint16_t)(0x40 + v), 1);
		is("2 MiB, with the switch at 0 to 3", cart_read(0x200000) & 0xff, 0x40 + v);
	}
	shows(0x204200, 0x4200);
	/* fact 4.7: in the same place as the program */
	genesis(0x300000);
	entry(0xf8, 0x20, 0x200001, 0x203fff);
	play();
	is("3 MiB: a switch", cart.switched, 1);
	is("3 MiB: only program", cart.plain, 0x200000);
	shows(0x200200, 0x200200);			/* at the start it is off */
	cart_write(0x200200, 0x77, 1);
	is("nothing is written while it is off", md.sram[SAVE_PACKED ? 0x100 : 0x201], 0xff);
	cart_port(0xa130f1, 1);
	is("on", cart_read(0x200200), 0x5aff);
	cart_write(0x200200, 0x77, 1);
	is("on: written", cart_read(0x200200), 0x5a77);
	shows(0x204200, 0x204200);
	shows(0x200000 - 0x40, 0x200000 - 0x40);
	cart_port(0xa130f1, 3);
	cart_write(0x200200, 0x78, 1);
	is("protected (bit 1), but there", cart_read(0x200200), 0x5a77);
	cart_port(0xa130f1, 2);
	shows(0x200200, 0x200200);
	cart_port(0xa130f1, 0);
	shows(0x200200, 0x200200);
	cart_port(0xa130f0, 1);				/* the even address (4.7) */
	shows(0x200200, 0x200200);
	cart_power();
	shows(0x200200, 0x200200);
	/* the program reaches a little into it */
	genesis(0x210000);
	entry(0xf8, 0x20, 0x200001, 0x20ffff);
	play();
	is("2 MiB and 64 KiB: a switch", cart.switched, 1);
	/* 5 MiB with both kinds of registers */
	genesis(0x500000);
	entry(0xf8, 0x20, 0x200001, 0x203fff);
	play();
	cart_port(0xa130f9, 8);
	shows(0x200200, 0x400200);
	cart_port(0xa130f1, 1);
	is("5 MiB: memory over the bank", cart_read(0x200200), 0x5aff);
	shows(0x204200, 0x404200);
	group("battery memory: the switch (4.7, 4.8)");

	/* fact 4.6: no entry, but the program names it */
	{
		static const struct { const char *what; uint16_t op[4]; int finds; } p[] = {
			{ "LEA 200001,A0", { 0x41f9, 0x0020, 0x0001 }, 1 }, { "LEA 200000,A7", { 0x4ff9, 0x0020, 0x0000 }, 1 },
			{ "LEA 20FFFF,A1", { 0x43f9, 0x0020, 0xffff }, 1 }, { "MOVEA.L #200001,A3", { 0x267c, 0x0020, 0x0001 }, 1 },
			{ "MOVE.B 200001,D5", { 0x1a39, 0x0020, 0x0001 }, 1 }, { "MOVE.B D1,200001", { 0x13c1, 0x0020, 0x0001 }, 1 },
			{ "MOVE.B -(A7),200001", { 0x13e7, 0x0020, 0x0001 }, 1 }, { "MOVE.B #5,200001", { 0x13fc, 0x0005, 0x0020, 0x0001 }, 1 },
			{ "MOVE.B #20,FFxxxx", { 0x13fc, 0x0020, 0x00ff, 0x1234 }, 0 }, { "LEA 210000,A0", { 0x41f9, 0x0021, 0x0000 }, 0 },
			{ "LEA 1FFFFF,A0", { 0x41f9, 0x001f, 0xffff }, 0 }, { "a table", { 0x0000, 0x0020, 0x0001 }, 0 },
			{ "MOVE.B #1,A130F1", { 0x13fc, 0x0001, 0x00a1, 0x30f1 }, 1 }, { "a pointer to A130F0", { 0x0000, 0x00a1, 0x30f0 }, 1 },
			{ "A130F3", { 0x0000, 0x00a1, 0x30f3 }, 0 }, { "MOVE.B 20(A1),200000", { 0x13e9, 0x0020, 0x0000 }, 0 },
		};
		for (unsigned i = 0; i < sizeof(p) / sizeof(*p); i++)
			for (unsigned at = 0x200; at < 0x20000; at += 0x1fdf8) {	/* the first and the last place */
				genesis(0x20000);
				for (unsigned k = 0; k < 4; k++)
					put_word(at + 2 * k, p[i].op[k]);
				play();
				check(cart.sram_size == (p[i].finds ? 0x10000u : 0), "%s at %x: %x bytes", p[i].what, at, cart.sram_size);
				check(cart.battery == p[i].finds, "%s: battery %u", p[i].what, cart.battery);
				check(!cart.switched, "%s: a switch", p[i].what);
				if (p[i].finds) {
					cart_write(0x200000, 0x1234, 3);
					is("both halves", cart_read(0x200000), 0x1234);
				}
			}
		/* more than 2 MiB: only the switch says it */
		genesis(0x300000);
		put_word(0x1000, 0x41f9);
		put_long(0x1002, 0x200001);
		play();
		is("3 MiB with LEA 200001", cart.sram_size, 0);
		put_long(0x1010, 0xa130f1);
		play();
		is("3 MiB with A130F1", cart.sram_size, 0x10000);
		is("3 MiB with A130F1: a switch", cart.switched, 1);
	}
	group("battery memory without an entry (4.6)");
}

/* ---------------------------------------------------------------- section 5: EEPROM */

/* how a program moves the two lines, from fact 5.8 alone */
typedef struct { uint32_t sda_at, scl_at, read_at; uint16_t sda, scl, out; unsigned lane_sda, lane_scl; } board_wires;
static const board_wires w_sega = { 0x200000, 0x200000, 0x200000, 0x01, 0x02, 0x01, 1, 1 };
static const board_wires w_acclaim = { 0x200000, 0x200000, 0x200000, 0x0001, 0x0100, 0x0001, 1, 2 };
static const board_wires w_ea = { 0x200000, 0x200000, 0x200000, 0x8000, 0x4000, 0x8000, 2, 2 };
static const board_wires w_nba_low = { 0x200000, 0x200000, 0x200000, 0x0001, 0x0002, 0x0002, 1, 1 };
static const board_wires w_nba_high = { 0x200000, 0x200000, 0x200000, 0x0100, 0x0200, 0x0200, 2, 2 };
static const board_wires w_nba_word = { 0x200000, 0x200000, 0x200000, 0x0001, 0x0002, 0x0002, 3, 3 };
static const board_wires w_codemasters = { 0x300000, 0x300000, 0x380000, 0x0100, 0x0200, 0x0080, 2, 2 };
static const board_wires *w;
static unsigned line_sda, line_scl;

static void sda(unsigned v)
{
	line_sda = v;
	/* the wires of one byte are written together */
	cart_write(w->sda_at, (uint16_t)((v ? w->sda : 0) | (w->lane_scl == w->lane_sda && line_scl ? w->scl : 0)), w->lane_sda);
}
static void scl(unsigned v)
{
	line_scl = v;
	cart_write(w->scl_at, (uint16_t)((v ? w->scl : 0) | (w->lane_scl == w->lane_sda && line_sda ? w->sda : 0)), w->lane_scl);
}
static unsigned in(void) { return !!(cart_read(w->read_at) & w->out); }
static void start(void) { sda(1); scl(1); sda(0); scl(0); }
static void stop(void) { sda(0); scl(1); sda(1); }
static int send(unsigned v)			/* 1: the chip has acknowledged */
{
	int heard;

	for (int i = 7; i >= 0; i--) {
		sda(v >> i & 1);
		scl(1);
		scl(0);
	}
	sda(1);
	scl(1);
	heard = !in();
	scl(0);
	return heard;
}
static unsigned get(int more)
{
	unsigned v = 0;

	sda(1);
	for (int i = 0; i < 8; i++) {
		scl(1);
		v = v << 1 | in();
		scl(0);
	}
	sda(!more);
	scl(1);
	scl(0);
	sda(1);
	return v;
}
/* start, and the address of a byte as this chip wants it */
static int address(unsigned width, unsigned a, int read)
{
	int heard;

	start();
	if (width == 7)
		return send(a << 1 | (read ? 1 : 0));
	if (width == 8)
		heard = send(0xa0 | (a >> 8 & 7) << 1) && send(a & 0xff);
	else
		heard = send(0xa0) && send(a >> 8) && send(a & 0xff);
	if (read) {
		start();
		heard = heard && send(0xa1 | (width == 8 ? (a >> 8 & 7) << 1 : 0));
	}
	return heard;
}

static void use_eeprom(const char *name, const board_wires *wire, unsigned width, uint32_t size, unsigned page)
{
	w = wire;
	line_sda = line_scl = 1;
	check(cart.sram_size == size, "%s: %x bytes, should be %x", name, cart.sram_size, size);
	is("a battery, so to speak", cart.battery, 1);
	memset(md.sram, 0xee, size);
	/* one byte at each place, with everything that a program does */
	for (uint32_t a = 0; a < size; a += size > 0x200 ? 37 : 1) {
		check(address(width, a, 0), "%s: address %x is not acknowledged", name, a);
		check(send((a * 5 + a / 256) & 0xff), "%s: data for %x is not acknowledged", name, a);
		stop();
		check(md.sram[a] == ((a * 5 + a / 256) & 0xff), "%s: byte %x of the file is %02x", name, a, md.sram[a]);
	}
	for (uint32_t a = 0; a < size; a += size > 0x200 ? 37 : 1) {
		unsigned v;

		check(address(width, a, 1), "%s: address %x for reading is not acknowledged", name, a);
		v = get(0);
		check(v == ((a * 5 + a / 256) & 0xff), "%s: %x reads %02x", name, a, v);
		check(in() == 1, "%s: the chip holds the line after the last byte", name);
		stop();
	}
	/* a page goes round (5.6) */
	for (uint32_t i = 0; i < size; i++)
		md.sram[i] = (uint8_t)(i ^ i >> 8);
	address(width, 2 * page + 1, 0);
	for (unsigned i = 0; i < page; i++)
		check(send(0x80 + i), "%s: byte %u of a page", name, i);
	stop();
	is("page: the last byte is the first of the page", md.sram[2 * page], 0x80 + page - 1);
	for (unsigned i = 1; i < page; i++)
		check(md.sram[2 * page + i] == 0x80 + i - 1, "%s: page, byte %u", name, i);
	is("the page before", md.sram[2 * page - 1], (2 * page - 1) & 0xff);
	is("the page behind", md.sram[3 * page], (3 * page) & 0xff);
	/* reading goes on through the whole memory and round its end (5.6) */
	for (uint32_t i = 0; i < size; i++)
		md.sram[i] = (uint8_t)(i * 3 ^ i >> 8);
	address(width, size - 3, 1);
	for (uint32_t i = 0; i < 8; i++) {
		uint32_t a = (size - 3 + i) & (size - 1);
		unsigned v = get(i < 7);

		check(v == (uint8_t)(a * 3 ^ a >> 8), "%s: one after the other, %x is %02x", name, a, v);
	}
	/* no acknowledge means silence, whatever the clock does */
	is("silence after the last byte", get(1), 0xff);
	stop();
	/* the counter stays where it was (5.6) */
	if (width != 7) {
		start();
		send(0xa1);
		if (size <= 0x100 || width == 16)
			is("from the present address", get(0), (uint8_t)(5 * 3 ^ 0));
		else
			(void)get(0);
		stop();
		start();
		is("another device is called (5.4)", send(0x30), 0);
		is("and its address is not ours", send(0x01), 0);
		is("nor its data", send(0x5c), 0);
		stop();
		is("nothing written", md.sram[1], (uint8_t)3);
	}
	/* the line itself: both can pull it down, but while the chip gives a bit it is alone (5.8) */
	address(width, 7, 0);
	is("the chip lets go after it has acknowledged", in(), 1);
	sda(0);
	is("the program pulls the line down", in(), 0);
	send(0xa5);
	stop();
	address(width, 7, 1);
	sda(0);
	is("the first bit is there, whatever the program does", in(), 1);
	is("the rest of the byte", get(0), 0xa5);
	stop();
	/* a start in the middle of a byte begins anew (5.2) */
	start();
	sda(1); scl(1); scl(0); sda(0); scl(1); scl(0);
	address(width, 5, 0);
	send(0x99);
	stop();
	is("a start in the middle of a byte", md.sram[5], 0x99);
	/* without a start nothing happens; a stop ends it */
	is("without a start", send(0xa0), 0);
	send(6 << 1);
	send(0x98);
	is("without a start nothing is written", md.sram[6], (uint8_t)18);
}

static void eeprom(void)
{
	static const struct { const char *name, *number; uint32_t from, to, size; unsigned width, bytes, page; const board_wires *wire; } t[] = {
		{ "NBA Jam", "GM T-081326-00", 0x200001, 0x200001, 0x200000, 8, 0x100, 4, &w_nba_low },
		{ "NBA Jam, even bytes", "GM T-081326-01", 0x200001, 0x200001, 0x200000, 8, 0x100, 4, &w_nba_high },
		{ "NBA Jam (J), words", "GM T-81033 -00", 0x200001, 0x200001, 0x200000, 8, 0x100, 4, &w_nba_word },
		{ "NBA Jam TE", "GM T-81406 -01", 0, 0, 0x300000, 8, 0x100, 4, &w_acclaim },
		{ "NFL Quarterback Club", "GM T-081276-00", 0x200000, 0x200001, 0x200000, 8, 0x100, 4, &w_acclaim },
		{ "NFL Quarterback Club 96", "GM T-081586-00", 0x200000, 0x200001, 0x200000, 8, 0x800, 16, &w_acclaim },
		{ "College Slam", "GM T-81576 -00", 0x200001, 0x200001, 0x400000, 16, 0x2000, 64, &w_acclaim },
		{ "Frank Thomas", "GM T-81476 -00", 0x200000, 0x200001, 0x200000, 16, 0x2000, 64, &w_acclaim },
		{ "NHLPA Hockey 93", "GM T-50396 -00", 0, 0, 0x80000, 7, 0x80, 4, &w_ea },
		{ "Rings of Power", "GM T-50176 -00", 0, 0, 0x100000, 7, 0x80, 4, &w_ea },
		{ "Megaman", "GM T-12046 -00", 0x200001, 0x200001, 0x200000, 7, 0x80, 4, &w_sega },
		{ "Evander Holyfield", "GM MK-1215 -00", 0x200001, 0x200001, 0x100000, 7, 0x80, 4, &w_sega },
		{ "Greatest Heavyweights", "GM MK-1228 -00", 0x200001, 0x200001, 0x200000, 7, 0x80, 4, &w_sega },
		{ "Wonder Boy V", "GM G-4060  -00", 0x200001, 0x200001, 0xc0000, 7, 0x80, 4, &w_sega },
		{ "nobody knows it, two addresses", "GM T-99999 -00", 0x200000, 0x200001, 0x100000, 8, 0x100, 4, &w_acclaim },
		{ "Micro Machines 2", "GM T-120096-50", 0, 0, 0x100000, 8, 0x400, 16, &w_codemasters },
		{ "Micro Machines Military", "168B", 0, 0, 0x100000, 8, 0x400, 16, &w_codemasters },
		{ "Micro Machines Military", "CEE0", 0, 0, 0x100000, 8, 0x400, 16, &w_codemasters },
		{ "Micro Machines TT 96", "165E", 0, 0, 0x180000, 8, 0x800, 16, &w_codemasters },
		{ "Micro Machines TT 96", "2C41", 0, 0, 0x180000, 8, 0x800, 16, &w_codemasters },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		genesis(t[i].size);
		if (t[i].number[2] == ' ')
			put(0x180, t[i].number);
		else
			put_word(0x18e, (unsigned)strtoul(t[i].number, NULL, 16));
		if (t[i].from)
			entry(0xe8, 0x40, t[i].from, t[i].to);
		play();
		if (i == 15)				/* fact 5.12 */
			for (unsigned k = 0; k < 0x400; k++)
				check(md.sram[k] == (uint8_t)"PETETEST01234567"[k & 15], "Micro Machines 2: byte %x of a new one", k);
		else
			is("a new one (4.9)", md.sram[0], 0xff);
		use_eeprom(t[i].name, t[i].wire, t[i].width, t[i].bytes, t[i].page);
		/* the words beside it are the program (5.11) */
		shows(0x200200, t[i].size > 0x200000 ? 0x200200 : 0x200);
		is("only program", cart.plain, t[i].size < t[i].wire->read_at ? t[i].size : t[i].wire->read_at);
	}
	/* other ways to say it (4.4), and the other bits (4.10) */
	genesis(0x100000);
	entry(0xf8, 0x20, 0x200001, 0x200001);
	play();
	use_eeprom("RA F8, one address", &w_sega, 7, 0x80, 4);
	is("the other bits of the word", cart_read(0x200000) | 1, 0x5aa5);
	genesis(0x100000);
	entry(0xe8, 0x20, 0x200001, 0x2000ff);
	play();
	is("kind E8 is an EEPROM", cart.sram_size, 0x80);
	genesis(0x100000);
	entry(0xf8, 0x40, 0x200001, 0x2000ff);
	play();
	is("40 behind the kind is an EEPROM", cart.sram_size, 0x80);
	genesis(0x100000);				/* an entry of real memory goes before the list */
	put(0x180, "GM T-50396 -00");
	entry(0xf8, 0x20, 0x200001, 0x203fff);
	play();
	is("battery memory goes before the list", cart.sram_size, SAVE_PACKED ? 0x2000 : 0x4000);
	genesis(0x300000);				/* a sum counts only for the size of those games */
	put_word(0x18e, 0x168b);
	play();
	is("3 MiB with the sum of a J-Cart", cart.sram_size, 0);
	group("EEPROM: chips, wires, games (5)");

	/* both lines move in one write: that is the clock, not a start or a stop (5.2) */
	genesis(0x100000);
	entry(0xe8, 0x40, 0x200001, 0x200001);
	play();
	md.sram[0] = 0x3c;
	w = &w_sega;
	cart_write(0x200000, 0, 1);			/* from 1 1 to 0 0 */
	line_sda = line_scl = 0;
	is("from 11 to 00 is no start", send(1), 0);
	cart_write(0x200000, 3, 1);			/* from 0 0 to 1 1 */
	cart_write(0x200000, 0, 2);			/* a byte in the other half does not touch the lines */
	is("the other half", md.board.sda << 1 | md.board.scl, 3);
	line_sda = line_scl = 1;
	sda(0);
	scl(0);
	is("start", send(1), 1);			/* address 0, reading */
	is("reads", get(0), 0x3c);
	stop();

	/* the switch (5.11) */
	genesis(0x300000);
	put(0x180, "GM T-81406 -01");
	put_long(0x1002, 0xa130f1);
	play();
	is("a switch", cart.switched, 1);
	shows(0x200000, 0x200000);
	cart_port(0xa130f1, 1);
	use_eeprom("NBA Jam TE with the switch", &w_acclaim, 8, 0x100, 4);
	shows(0x200020, 0x200020);
	genesis(0x200000);
	put(0x180, "GM T-081276-00");
	put_long(0x1002, 0xa130f1);
	play();
	is("beside the program there is no switch", cart.switched, 0);
	use_eeprom("NFL Quarterback Club without", &w_acclaim, 8, 0x100, 4);
	group("EEPROM: lines, switch (5.2, 5.11)");
}

/* ---------------------------------------------------------------- section 6: odd boards */

static void odd(void)
{
	/* fact 6.2 */
	genesis(0x100000);
	put_word(0x2000, 0x1039);
	put_long(0x2002, 0x380001);
	play();
	is("J-Cart: found", cart.jcart, 1);
	is("J-Cart: nobody presses", cart_read(0x380000) & 0x7f7f, 0x7f7f);
	is("J-Cart: the rest is the bus", cart_read(0x3ffffe) & 0x8080, 0x5aa5 & 0x8080);
	shows(0x300200, 0x200);
	is("J-Cart: no memory", cart.sram_size, 0);
	genesis(0x100000);
	play();
	is("no J-Cart", cart.jcart, 0);
	shows(0x380200, 0x80200);

	/* fact 6.3: Sonic & Knuckles alone */
	genesis(0x200000);
	put(0x150, "SONIC & KNUCKLES");
	entry(0xf8, 0x20, 0x200001, 0x2003ff);		/* what it says is for the cartridge on top */
	play();
	shows(0x1fff00, 0x1fff00);
	for (uint32_t a = 0x200000; a < 0x400000; a += 0xfffe)
		shows_bus(a);
	is("alone: no memory", cart.sram_size, 0);
	is("only program", cart.plain, 0x200000);
	cart_port(0xa130f1, 1);
	shows_bus(0x200100);
	shows_bus(0x300100);

	/* fact 6.4: with Sonic 3 */
	genesis(0x400000);
	put(0x150, "Sonic & Knuckles");
	memset(file + 0x200100, ' ', 0x100);
	put(0x200100, "SEGA MEGA DRIVE ");
	put(0x2001b0, "RA\xf8 ");
	put_long(0x2001b4, 0x200001);
	put_long(0x2001b8, 0x2003ff);
	play();
	is("with Sonic 3: 512 bytes", cart.sram_size, SAVE_PACKED ? 0x200 : 0x400);
	is("with Sonic 3: battery", cart.battery, 1);
	is("its head is seen", cart_read(0x200100), 'S' << 8 | 'E');
	shows(0x200200, 0x200200);
	shows(0x3fff00, 0x3fff00);
	cart_port(0xa130f1, 1);
	is("its memory", cart_read(0x200200), 0x5aff);
	shows(0x200400, 0x200400);
	shows(0x300200, 0x300200);
	cart_write(0x200000, 0x42, 1);
	is("written", md.sram[!SAVE_PACKED], 0x42);

	/* fact 6.5: with Sonic 2 and the extra ROM */
	genesis(0x340000);
	put(0x120, "SONIC & KNUCKLES");
	play();
	shows(0x200200, 0x200200);
	shows(0x2fff00, 0x2fff00);
	shows(0x300200, 0x200200);			/* switch 0: Sonic 2 again */
	shows(0x3fff00, 0x2fff00);
	cart_port(0xa130f1, 1);
	shows(0x200200, 0x200200);
	shows(0x280200, 0x280200);
	shows(0x300200, 0x300200);			/* switch 1: the extra ROM, four times */
	shows(0x33ff00, 0x33ff00);
	shows(0x340200, 0x300200);
	shows(0x380200, 0x300200);
	shows(0x3fff00, 0x33ff00);
	is("with Sonic 2: no memory", cart.sram_size, 0);

	/* a small cartridge on top repeats (2.2), so that its head is found */
	genesis(0x240000);
	put(0x150, "SONIC & KNUCKLES");
	play();
	shows(0x240200, 0x200200);
	shows(0x3c0200, 0x200200);
	cart_port(0xa130f1, 1);
	shows(0x3c0200, 0x200200);
	/* another game with that size is an ordinary one */
	genesis(0x340000);
	play();
	shows(0x300200, 0x300200);
	shows(0x3c0200, 0x300200);
	group("J-Cart, lock-on (6)");
}

/* ---------------------------------------------------------------- sections 7 to 9: the small machines */

static void small(uint32_t size)
{
	new_file(size);
	for (uint32_t i = 0; i < size; i++)		/* no LD (nn),A and no FFFC by chance */
		file[i] = made(i) & 0x7f;
	for (uint32_t i = 0; i < size; i++)
		if (file[i] == 0x32)
			file[i] = 0x33;
}
static uint8_t small_made(uint32_t i) { uint8_t v = made(i) & 0x7f; return v == 0x32 ? 0x33 : v; }
static void ld(uint32_t at, unsigned a, unsigned n)	/* n times LD (a),A */
{
	for (; n--; at += 3) {
		file[at] = 0x32;
		file[at + 1] = (uint8_t)a;
		file[at + 2] = (uint8_t)(a >> 8);
	}
}
static void small_shows(unsigned a, uint32_t at)
{
	for (unsigned i = 0; i < 16; i++) {
		uint8_t v = cart_sms_read((uint16_t)(a + i));

		check(v == small_made(at + i), "%04x shows %02x and not the program at %05x", a + i, v, at + i);
	}
}
static void small_play(unsigned machine, unsigned board)
{
	const char *why = load(machine);

	check(!why, "refused: %s", why ? why : "");
	check(cart.board == board, "board %u, should be %u", cart.board, board);
}
static void bank(unsigned a, unsigned v) { cart_sms_write((uint16_t)a, (uint8_t)v); }

static void small_boards(void)
{
	/* facts 8.1, 9.1: no registers */
	for (uint32_t size = 0x2000; size <= 0xc000; size += 0x2000) {
		small(size);
		small_play(MASTER_SYSTEM, NONE);
		for (uint32_t a = 0x100; a < size; a += 0x700)
			small_shows(a, a);
		bank(0xffff, 1);
		bank(0x8000, 1);
		bank(0x4000, 1);
		small_shows(size - 0x100, size - 0x100);
		is("no memory", cart.sram_size, 0);
	}
	small(0x2000);					/* 8 KiB repeat (2.2) */
	small_play(MASTER_SYSTEM, NONE);
	small_shows(0xa100, 0x100);
	small(0x4000 + 0x200);				/* fact 7.1 */
	small_play(MASTER_SYSTEM, NONE);
	small_shows(0x100, 0x300);
	is("a copier's 512 bytes are gone", cart.size, 0x4000);
	group("small machines: up to 48 KiB (7.1, 8.1)");

	/* facts 8.2 to 8.6 */
	small(0x80000);
	small_play(MASTER_SYSTEM, SEGA);
	is("nothing names FFFC: no memory (8.6)", cart.sram_size, 0);
	bank(0xfffc, 8);
	small_shows(0x8100, 0x8100);
	ld(0x500, 0xfffc, 1);
	small_play(MASTER_SYSTEM, SEGA);
	is("memory (8.6)", cart.sram_size, 0x8000);
	is("perhaps with a battery (10.3)", cart.battery, 1);
	small_shows(0x700, 0x700);
	small_shows(0x4100, 0x4100);
	small_shows(0x8100, 0x8100);
	for (unsigned n = 0; n < 32; n++) {
		bank(0xfffd, n);
		bank(0xfffe, 31 - n);
		bank(0xffff, n ^ 5);
		small_shows(0x0100, 0x100);		/* the first KiB stays */
		small_shows(0x03f0, 0x3f0);
		small_shows(0x2700, n * 0x4000 + 0x2700);
		if (n)
			small_shows(0x0400, n * 0x4000 + 0x400);
		small_shows(0x4100, (31 - n) * 0x4000 + 0x100);
		small_shows(0x7ff0, (31 - n) * 0x4000 + 0x3ff0);
		small_shows(0x9ff8, (n ^ 5) * 0x4000 + 0x1ff8);
		small_shows(0xbff0, (n ^ 5) * 0x4000 + 0x3ff0);
	}
	bank(0xffff, 0x25);				/* bits that this ROM has no lines for */
	small_shows(0x8100, 5 * 0x4000 + 0x100);
	bank(0xfffb, 3);
	bank(0xdfff, 3);				/* the same memory, but no register (8.3) */
	small_shows(0x8100, 5 * 0x4000 + 0x100);
	bank(0xfffc, 1);				/* fact 8.4 */
	small_shows(0x8100, 5 * 0x4000 + 0x100);
	bank(0xffff, 5);
	small_shows(0x8100, 13 * 0x4000 + 0x100);
	bank(0xfffc, 3);
	bank(0xfffe, 0x0a);
	small_shows(0x4100, ((0x0a + 24) % 32) * 0x4000 + 0x100);
	/* memory */
	bank(0xfffc, 8);
	for (unsigned a = 0x8000; a < 0xc000; a += 0x101)
		cart_sms_write((uint16_t)a, (uint8_t)(a >> 3));
	bank(0xfffc, 12);
	for (unsigned a = 0x8000; a < 0xc000; a += 0x101)
		cart_sms_write((uint16_t)a, (uint8_t)~(a >> 3));
	for (unsigned a = 0x8000; a < 0xc000; a += 0x101)
		is("second bank of memory", cart_sms_read((uint16_t)a), (uint8_t)~(a >> 3));
	bank(0xfffc, 8);
	for (unsigned a = 0x8000; a < 0xc000; a += 0x101) {
		is("first bank of memory", cart_sms_read((uint16_t)a), (uint8_t)(a >> 3));
		is("in the file, first bank", md.sram[a - 0x8000], (uint8_t)(a >> 3));
		is("in the file, second bank", md.sram[a - 0x4000], (uint8_t)~(a >> 3));
	}
	small_shows(0x4100, ((0x0a + 24) % 32) * 0x4000 + 0x100);
	bank(0xffff, 6);				/* under the memory the bank can change */
	bank(0xfffc, 0);
	small_shows(0x8100, 6 * 0x4000 + 0x100);
	bank(0x8000, 0x77);
	is("off: nothing is written", md.sram[0], 0x8000 >> 3 & 0xff);
	cart_power();
	is("power on keeps it", md.sram[0x101], 0x8101 >> 3 & 0xff);
	small_shows(0x8100, 0x8100);
	/* 1 MiB: six bits; 768 KiB: two chips */
	small(0x100000);
	small_play(GAME_GEAR, SEGA);
	bank(0xffff, 0x3f);
	small_shows(0x8100, 0xfc100);
	small(0xc0000);
	small_play(GAME_GEAR, SEGA);
	bank(0xffff, 0x2f);
	small_shows(0x8100, 0xbc100);
	bank(0xffff, 0x3f);
	small_shows(0x8100, 0xbc100);
	group("small machines: Sega's registers (8.2-8.6)");

	/* facts 8.7, 8.8, 9.2 */
	small(0x40000);
	put_word(0x7fe6, 0x3412);			/* 1234 and EDCC, the lower half first */
	put_word(0x7fe8, 0xcced);
	ld(0x500, 0xffff, 5);				/* the head goes before everything */
	small_play(GAME_GEAR, CODEMASTERS);
	small_shows(0x100, 0x100);
	small_shows(0x4100, 0x4100);
	small_shows(0x8100, 0x100);
	bank(0x8000, 9);
	small_shows(0x8100, 9 * 0x4000 + 0x100);
	bank(0xbfff, 10);				/* each of the 16 KiB is the register */
	small_shows(0xb100, 10 * 0x4000 + 0x3100);
	bank(0x5a5a, 3);
	small_shows(0x4100, 3 * 0x4000 + 0x100);
	bank(0x3fff, 2);
	small_shows(0x100, 2 * 0x4000 + 0x100);		/* no fixed KiB here */
	bank(0xffff, 1);
	small_shows(0x8100, 10 * 0x4000 + 0x100);
	bank(0xa123, 0x44 & 15);
	small_shows(0x8100, 4 * 0x4000 + 0x100);
	bank(0x4000, 0x81);
	small_shows(0x4100, 0x4100);
	small_shows(0x9f00, 4 * 0x4000 + 0x1f00);
	is("its memory is new", cart_sms_read(0xa000), 0xff);
	bank(0xa000, 0x12);
	bank(0xbfff, 0x34);
	is("memory at A000", cart_sms_read(0xa000), 0x12);
	is("memory at BFFF", cart_sms_read(0xbfff), 0x34);
	is("8 KiB of it", cart.sram_size, 0x2000);
	is("the end of the file", md.sram[0x1fff], 0x34);
	small_shows(0x8100, 4 * 0x4000 + 0x100);	/* and the register did not hear it */
	bank(0x4000, 0x01);
	small_shows(0xa100, 4 * 0x4000 + 0x2100);
	small(0x40000);					/* fact 9.7 */
	ld(0x500, 0x8000, 4);
	ld(0x600, 0xffff, 3);
	small_play(MASTER_SYSTEM, CODEMASTERS);
	small(0x40000);
	ld(0x500, 0x8000, 3);
	ld(0x600, 0xffff, 3);
	small_play(MASTER_SYSTEM, SEGA);

	/* facts 8.9, 9.6 */
	small(0x40000);
	ld(0x500, 0xa000, 2);
	ld(0x600, 0xffff, 1);
	small_play(MASTER_SYSTEM, KOREAN);
	small_shows(0x8100, 0x8100);
	bank(0xa000, 7);
	small_shows(0x8100, 7 * 0x4000 + 0x100);
	small_shows(0xbf00, 7 * 0x4000 + 0x3f00);
	small_shows(0x4100, 0x4100);
	bank(0xa001, 6);
	bank(0xffff, 6);
	small_shows(0x8100, 7 * 0x4000 + 0x100);
	is("no memory", cart.sram_size, 0);
	small(0x40000);
	ld(0x500, 0xa000, 2);
	ld(0x600, 0xfffc, 2);				/* a game with battery memory writes there, too */
	small_play(MASTER_SYSTEM, SEGA);

	/* facts 8.10, 9.5 */
	for (unsigned k = 0; k < 2; k++) {
		small(0x20000);
		for (unsigned i = 0; i < 4; i++)
			ld(0x500 + 3 * i, i, 1);
		if (k)
			put(0, "AB");
		small_play(MASTER_SYSTEM, k ? MSX_LAST : MSX);
		small_shows(0x0100, k ? 0x1e100 : 0x100);
		small_shows(0x2100, k ? 0x1c100 : 0x2100);
		small_shows(0x4100, 0x4100);
		bank(0, 9);
		bank(1, 10);
		bank(2, 11);
		bank(3, 12);
		bank(4, 1);
		small_shows(0x8100, 9 * 0x2000 + 0x100);
		small_shows(0xa100, 10 * 0x2000 + 0x100);
		small_shows(0x4100, 11 * 0x2000 + 0x100);
		small_shows(0x7f00, 12 * 0x2000 + 0x1f00);
		small_shows(0x0100, k ? 0x1e100 : 0x100);
	}
	small(0x20000);					/* one of the three is missing: chance */
	ld(0x500, 1, 5);
	ld(0x600, 2, 5);
	small_play(MASTER_SYSTEM, SEGA);

	/* facts 8.11, 8.12, 9.4 */
	small(0x80000);
	for (unsigned i = 2; i < 6; i++)
		ld(0x500 + 3 * i, i * 0x2000, 1);
	ld(0x600, 0xffff, 9);
	small_play(MASTER_SYSTEM, JANGGUN);
	bank(0x4000, 60);
	bank(0x6000, 50);
	bank(0x8000, 40);
	bank(0xa000, 30);
	small_shows(0x4100, 60 * 0x2000 + 0x100);
	small_shows(0x6100, 50 * 0x2000 + 0x100);
	small_shows(0x8100, 40 * 0x2000 + 0x100);
	small_shows(0xa100, 30 * 0x2000 + 0x100);
	bank(0xa001, 31);
	bank(0x2000, 31);
	small_shows(0xa100, 30 * 0x2000 + 0x100);
	small_shows(0x2100, 0x2100);
	bank(0xfffe, 9);
	small_shows(0x4100, 9 * 0x4000 + 0x100);
	small_shows(0x6100, 9 * 0x4000 + 0x2100);
	bank(0xffff, 0x40 | 8);
	for (unsigned a = 0x8000; a < 0xc000; a += 0x111) {
		uint8_t v = small_made(8 * 0x4000 + a - 0x8000), turned = 0;

		for (int i = 0; i < 8; i++)
			turned |= (uint8_t)((v >> i & 1) << (7 - i));
		is("bits in reverse order", cart_sms_read((uint16_t)a), turned);
	}
	small_shows(0x4100, 9 * 0x4000 + 0x100);
	small_shows(0x100, 0x100);
	bank(0xa000, 30);
	is("the small registers leave it as it is", md.board.mirrored, 2);
	bank(0xfffe, 0x40 | 9);
	is("both reversed", md.board.mirrored, 3);
	small_shows(0x100, 0x100);
	bank(0xffff, 8);
	small_shows(0x8100, 8 * 0x4000 + 0x100);
	is("only the first is reversed", md.board.mirrored, 1);
	small(0x80000);					/* all four have to be there */
	ld(0x500, 0x6000, 1);
	ld(0x503, 0x8000, 1);
	ld(0x600, 0xffff, 9);
	small_play(MASTER_SYSTEM, SEGA);
	small(0x80000);
	for (unsigned i = 2; i < 6; i++)
		ld(0x500 + 3 * i, i * 0x2000, 1);
	file[0x4000 * 9] = 0xc0;			/* the example of the source: C0 reads as 03 */
	small_play(MASTER_SYSTEM, JANGGUN);
	bank(0xfffe, 0x40 | 9);
	is("C0", cart_sms_read(0x4000), 0x03);
	is("C000 and up is not the cartridge", cart_sms_read(0xc000), 0xff);
	group("small machines: other boards (8.7-8.12, 9)");

	/* facts 7.2 to 7.4 */
	{
		static const struct { unsigned machine, digit, overseas; } h[] = {
			{ MASTER_SYSTEM, 3, 0 }, { MASTER_SYSTEM, 4, 1 }, { GAME_GEAR, 5, 0 }, { GAME_GEAR, 6, 1 }, { GAME_GEAR, 7, 1 },
		};
		static const uint32_t places[] = { 0x7ff0, 0x3ff0, 0x1ff0 };

		for (unsigned i = 0; i < 5; i++)
			for (unsigned k = 0; k < 3; k++) {
				small(k == 0 ? 0x20000 : k == 1 ? 0x4000 : 0x2000);
				put(places[k], "TMR SEGA");
				file[places[k] + 15] = (uint8_t)(h[i].digit << 4 | 0xc);
				check(!load(h[i].machine) && cart.overseas == h[i].overseas, "digit %u at %x", h[i].digit, places[k]);
				is("60 Hz (7.6)", cart.pal, 0);
			}
		small(0x20000);
		load(MASTER_SYSTEM);
		is("Master System without a head: Japan", cart.overseas, 0);
		load(GAME_GEAR);
		is("Game Gear without a head: overseas", cart.overseas, 1);
		is("machine", cart.machine, GAME_GEAR);
	}
	group("small machines: head (7.2-7.4)");
}

/* ---------------------------------------------------------------- anything at all */

static uint32_t dice_state = 1;
static uint32_t dice(void)
{
	dice_state ^= dice_state << 13;
	dice_state ^= dice_state >> 17;
	dice_state ^= dice_state << 5;
	return dice_state;
}
/* everything that must not be touched: md without board and battery memory */
static uint32_t rest_of_md(void)
{
	const uint8_t *p = (const uint8_t *)&md;
	uint32_t h = 0;

	for (size_t i = 0; i < offsetof(md_t, sram); i += 4)
		if (i < offsetof(md_t, board) || i >= offsetof(md_t, board) + sizeof(board_t)) {
			uint32_t v;

			memcpy(&v, p + i, 4);
			h = (h ^ v) * 16777619u;
		}
	return h;
}
static void anything(unsigned n)
{
	static const uint32_t sizes[] = { 0x200, 0x201, 0x3ff, 0x400, 0x401, 0x600, 0x2000, 0x2200, 0x4000, 0x4200, 0x8000, 0x8200, 0xc000, 0xc001,
		0x10000, 0x20000, 0x7ffff, 0x80000, 0x80001, 0x80200, 0xfffff, 0x100001, 0x17ffff, 0x200000, 0x200200, 0x240001, 0x300001,
		0x340000, 0x3fffff, 0x400000, 0x400200, 0x400001, 0x500000 };
	static const char *const words[] = { "SEGA", " SEGA", "SEGA SSF", "RA", "TMR SEGA", "SONIC & KNUCKLES", "GM T-81406 -00", "GM T-120096-50",
		"GM T-50396 -00", "GM T-81576 -00", "\x32\xff\xff", "\x32\x01\x00\x32\x02\x00\x32\x03", "\x32\xfc\xff" };
	static const uint32_t spots[] = { 0x100, 0x180, 0x1b0, 0x150, 0x300, 0x7ff0, 0x3ff0, 0x1ff0, 0x2001b0, 0x80, 0x2080 };
	static const uint8_t kinds[] = { 0xe8, 0xf8, 0xe0, 0xf0, 0xb8 };
	unsigned loaded = 0;

	for (unsigned i = 0; i < n; i++) {
		uint32_t size = dice() % 3 ? sizes[dice() % (sizeof(sizes) / sizeof(*sizes))] : dice() % 0x90000;
		unsigned machine = dice() % 3, seed = dice();
		uint32_t before;

		new_file(size);
		for (uint32_t k = 0; k < size && k < 0x9000; k++)
			file[k] = (uint8_t)(dice() >> 7);
		for (unsigned k = 0; k < 6; k++) {
			const char *text = words[dice() % (sizeof(words) / sizeof(*words))];
			uint32_t at = k < 4 ? spots[dice() % (sizeof(spots) / sizeof(*spots))] : dice() % (size + 1);

			if (at + strlen(text) <= size)
				memcpy(file + at, text, strlen(text));
		}
		if (size >= 0x200 && dice() % 4) {
			put_long(4, dice() & (dice() & 1 ? 0x3ffffe : 0xffffffff));
			if (dice() & 1)
				entry(kinds[dice() % 5], dice() & 1 ? 0x20 : 0x40, dice() % 2 ? 0x200001 : dice() & 0xffffff,
				      dice() % 3 ? 0x200001 + (dice() & 0x1ffff) : dice());
		}
		if (load(machine)) {
			is("a refused file leaves nothing", cart.size | cart.sram_size, 0);
			continue;
		}
		loaded++;
		check(cart.sram_size <= SRAM_MOST, "%x bytes of battery memory", cart.sram_size);
		check(cart.size >= 0x2000 && cart.size - 1 <= cart.mask && !(cart.mask & (cart.mask + 1)), "size %x, mask %x", cart.size, cart.mask);
		check(cart.plain <= cart.size && cart.plain <= 0x400000, "plain %x, size %x", cart.plain, cart.size);
		/* a state from somebody else can have anything in it */
		if (seed & 1)
			for (unsigned k = 0; k < sizeof(md.board); k++)
				((uint8_t *)&md.board)[k] = (uint8_t)(dice() >> 9);
		before = rest_of_md();
		for (unsigned k = 0; k < 3000; k++) {
			uint32_t r = dice(), a = dice() % 4 ? dice() % 0xa00000 : 0x200000 + (dice() & 0x18000f);

			if (machine == GENESIS)
				switch (r % 5) {
				case 0: cart_write(a & ~1u, (uint16_t)(r >> 16), 1 + (r >> 8) % 3); break;
				case 1: cart_port(0xa13000 + (r >> 8 & 0xff), (uint8_t)(r >> 16)); break;
				default: {
					uint16_t v = cart_read(a);
					uint32_t plain = cart.plain;

					/* the short way and the long one say the same */
					cart.plain = 0;
					check(cart_read(a) == v, "%x: the two ways differ", a);
					cart.plain = plain;
				} }
			else if (r % 3)
				(void)cart_sms_read((uint16_t)(r >> 8));
			else
				cart_sms_write((uint16_t)(r % 7 ? r >> 8 : 0xfffc + (r >> 8 & 3)), (uint8_t)(r >> 24));
		}
		is("nothing else of the machine is touched", rest_of_md(), before);
	}
	printf("  %u files, %u of them could be loaded\n", n, loaded);
	group("anything at all");
}

/* ---------------------------------------------------------------- */

static int tell(const char *name)
{
	FILE *f = fopen(name, "rb");
	const char *dot = strrchr(name, '.'), *why;

	if (!f) {
		perror(name);
		return 1;
	}
	fseek(f, 0, SEEK_END);
	new_file((uint32_t)ftell(f));
	rewind(f);
	if (fread(file, 1, file_size, f) != file_size)
		return 1;
	fclose(f);
	why = load(dot && !strcmp(dot, ".sms") ? MASTER_SYSTEM : dot && !strcmp(dot, ".gg") ? GAME_GEAR : GENESIS);
	printf("%s: ", name);
	if (why)
		printf("%s\n", why);
	else
		printf("size %x plain %x board %u; memory %x at %x-%x lanes %u battery %u switched %u eeprom %u wires %u jcart %u; "
		       "overseas %u pal %u six %u\n", cart.size, cart.plain, cart.board, cart.sram_size, cart.sram_from, cart.sram_to,
		       cart.sram_lanes, cart.battery, cart.switched, cart.eeprom, cart.wires, cart.jcart, cart.overseas, cart.pal,
		       cart.six_buttons);
	return 0;
}

int main(int n, char **v)
{
	if (n > 1 && (v[1][0] < '0' || v[1][0] > '9')) {
		for (int i = 1; i < n; i++)
			if (tell(v[i]))
				return 1;
		return 0;
	}
	files();
	chips();
	head();
	memory();
	eeprom();
	odd();
	small_boards();
	anything(n > 1 ? (unsigned)atoi(v[1]) : 1500);
	printf("%u checks, %u wrong\n", checks, wrong);
	free(file);
	free(all);
	return wrong ? 1 : 0;
}
