/* SPDX-License-Identifier: MIT
 *
 * test/cart.c: the cartridge alone, for what the free test programs do not look at: files and heads, boards other than
 * MBC1, MBC2 and MBC5, the plain places that the fast version uses, the clocks and their save file.  What is expected
 * stands here as numbers, from facts/cartridges.md (numbers in brackets) or as the core before this one showed it from
 * outside (the save files: see cart.c).
 */
#include <stdio.h>
#include <stdlib.h>
#include "../cart.c"

gb_t gb;
static unsigned long looks, wrong;
static uint8_t file[0x900000], room[0x1000000] __attribute__((aligned(0x1000)));

static void is(int line, const char *what, long got, long want)
{
	looks++;
	if (got == want)
		return;
	if (++wrong <= 40)
		printf("line %d: %s is %ld (%lx), not %ld (%lx)\n", line, what, got, got, want, want);
}
#define IS(got, want) is(__LINE__, #got, (long)(got), (long)(want))

/* ---------------------------------------------------------------- cartridges: each 4 KiB has its number at 2 and 3 */

static const char LOGO[] = "\xce\xed\x66\x66\xcc\x0d\x00\x0b\x03\x73\x00\x83\x00\x0c\x00\x0d\x00\x08\x11\x1f\x88\x89"
	"\x00\x0e\xdc\xcc\x6e\xe6\xdd\xdd\xd9\x99\xbb\xbb\x67\x63\x6e\x0e\xec\xcc\xdd\xdc\x99\x9f\xbb\xb9\x33\x3e";

static void head(uint8_t *p, const char *title, unsigned type, unsigned ram, unsigned cgb)
{
	memcpy(p + 0x104, LOGO, 48);
	memset(p + 0x134, 0, 0x1c);
	memcpy(p + 0x134, title, strlen(title));
	p[0x143] |= (uint8_t)cgb;
	p[0x147] = (uint8_t)type;
	p[0x149] = (uint8_t)ram;
}
static void blank(uint32_t size)
{
	memset(file, 0, size);
	for (uint32_t i = 0; i < size; i += 0x1000) {
		file[i + 2] = (uint8_t)(i >> 12);
		file[i + 3] = (uint8_t)(i >> 20);
	}
}
static const char *put_in(uint32_t size)
{
	const char *no;

	memset(room, 0x55, CART_ROOM(size) + 64 < sizeof(room) ? CART_ROOM(size) + 64 : sizeof(room));
	no = cart_load(file, size, room);
	gb.clock = 0;
	gb.cpu.halted = HALT_NO;
	gb.fast = 0;
	if (!no) {
		cart_first();
		cart_power();
	}
	return no;
}
static const char *game(unsigned type, unsigned ram, uint32_t size)
{
	blank(size);
	head(file, "TEST", type, ram, 0);
	return put_in(size);
}
/* which 4 KiB of the program, which 16 KiB */
static long page(uint16_t a) { return cart_read(a | 2) | cart_read(a | 3) << 8; }
static long bank(uint16_t a) { return page(a) % 4 ? -1 : page(a) / 4; }
/* RAM: each 4 KiB gets its number; which one answers?  -1: none */
static void number_ram(void)
{
	for (uint32_t i = 0; i < SRAM_MOST; i += 0x200)
		gb.sram[i + 5] = (uint8_t)(i >> 12);
}
static long ram(uint16_t a) { return cart_plain(a) ? cart_read(a | 5) : -1; }

/* ---------------------------------------------------------------- files and heads */

static void sizes(void)
{
	static const struct { uint32_t file, size; } t[] = {
		{ 0x150, 0x8000 }, { 0x7fff, 0x8000 }, { 0x8000, 0x8000 }, { 0x8001, 0x10000 }, { 0x10000, 0x10000 },
		{ 0x14000, 0x20000 }, { 0x20001, 0x40000 }, { 0x180000, 0x200000 }, { 0x400001, 0x800000 },
		{ 0x7fffff, 0x800000 }, { 0x800000, 0x800000 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {			/* [1.2, 1.3] */
		blank(0x800000);
		head(file, "TEST", 0x19, 0, 0);
		file[t[i].file - 1] = 0x77;
		IS(put_in(t[i].file) == NULL, 1);
		IS(cart.size, t[i].size);
		IS(cart.mask, t[i].size - 1);
		IS(CART_ROOM(t[i].file), t[i].size);
		IS(room[t[i].file - 1], 0x77);
		if (t[i].file < t[i].size)
			IS(room[t[i].file] == 0xff && room[t[i].size - 1] == 0xff, 1);
		IS(room[t[i].size], t[i].size == sizeof(room) ? 0 : 0x55);
		IS(cart.rom == room, 1);
	}
	IS(cart_load(file, 0, room) != NULL, 1);				/* [1.8] */
	IS(cart_load(file, 0x14f, room) != NULL, 1);
	IS(cart_load(file, 0x800001, room) != NULL, 1);
	memset(file, 0, 0x8000);						/* no logo, no sum: it plays [1.9] */
	IS(put_in(0x8000) == NULL, 1);
}

static void copier(void)							/* [1.5] */
{
	blank(0x10000);
	head(file, "TEST", 1, 0, 0);
	memmove(file + 512, file, 0x10000);
	memset(file, 0, 512);
	IS(put_in(0x10200) == NULL, 1);
	IS(cart.size, 0x10000);
	IS(cart.board, BOARD_MBC1);
	IS(page(0x7000), 7);
	file[512 + 0x104]++;						/* no logo there either: it is a program */
	put_in(0x10200);
	IS(cart.size, 0x20000);
	blank(0x10200);						/* both have one: a program that is not filled up */
	head(file, "TEST", 1, 0, 0);
	head(file + 512, "TEST", 1, 0, 0);
	put_in(0x10200);
	IS(cart.size, 0x20000);
}

static void boards(void)
{
	/* type, board, battery, clock, and KiB of RAM for 0149 = 0 to 6: what the core before this one offers, but for
	 * 0 where the type byte says that there is RAM, and for boards that it does not know [2.A, 2.12, 2.18, 21] */
	static const struct { uint8_t type, board, battery, clock; uint16_t kib[7]; } t[] = {
		{ 0x00, BOARD_NONE, 0, 0, { 0, 8, 8, 8, 8, 8, 8 } },
		{ 0x08, BOARD_NONE, 0, 0, { 8, 8, 8, 8, 8, 8, 8 } },
		{ 0x09, BOARD_NONE, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x01, BOARD_MBC1, 0, 0, { 0, 8, 8, 32, 32, 32, 32 } },
		{ 0x02, BOARD_MBC1, 0, 0, { 8, 8, 8, 32, 32, 32, 32 } },
		{ 0x03, BOARD_MBC1, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x06, BOARD_MBC2, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x0f, BOARD_MBC3, 1, 1, { 0, 8, 8, 32, 128, 128, 128 } },
		{ 0x10, BOARD_MBC3, 1, 1, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x11, BOARD_MBC3, 0, 0, { 0, 8, 8, 32, 64, 64, 32 } },
		{ 0x12, BOARD_MBC3, 0, 0, { 8, 8, 8, 32, 64, 64, 32 } },
		{ 0x13, BOARD_MBC3, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x19, BOARD_MBC5, 0, 0, { 0, 8, 8, 32, 128, 64, 32 } },
		{ 0x1a, BOARD_MBC5, 0, 0, { 8, 8, 8, 32, 128, 64, 32 } },
		{ 0x1b, BOARD_MBC5, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x1c, BOARD_RUMBLE, 0, 0, { 0, 8, 8, 32, 64, 64, 32 } },
		{ 0x1d, BOARD_RUMBLE, 0, 0, { 8, 8, 8, 32, 64, 64, 32 } },
		{ 0x1e, BOARD_RUMBLE, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x20, BOARD_MBC6, 1, 0, { 32, 32, 32, 32, 32, 32, 32 } },
		{ 0xfc, BOARD_CAMERA, 1, 0, { 128, 128, 128, 128, 128, 128, 128 } },
		{ 0xfe, BOARD_HUC3, 1, 1, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0xff, BOARD_HUC1, 1, 0, { 8, 8, 8, 32, 128, 128, 128 } },
		{ 0x0b, BOARD_MMM01, 0, 0, { 0, 8, 8, 32, 128, 64, 32 } },
		{ 0x0c, BOARD_MMM01, 0, 0, { 8, 8, 8, 32, 128, 64, 32 } },
		{ 0x0d, BOARD_MMM01, 1, 0, { 8, 8, 8, 32, 128, 64, 32 } },
		{ 0x04, BOARD_NONE, 1, 0, { 0, 8, 8, 32, 128, 128, 128 } },	/* no such type [20.5] */
	};
	char text[64];

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++)
		for (unsigned code = 0; code < 7; code++) {
			IS(game(t[i].type, code, 0x8000) == NULL, 1);
			sprintf(text, "type %02x code %u:", t[i].type, code);
			is(__LINE__, text, cart.board,
				t[i].board == BOARD_MBC3 && (code == 4 || code == 5) ? BOARD_MBC30 : t[i].board);
			is(__LINE__, text, cart.battery, t[i].type == 4 ? code != 0 : t[i].battery);
			is(__LINE__, text, cart.clock, t[i].clock);
			is(__LINE__, text, cart.sram_size, t[i].kib[code] * 1024);
			is(__LINE__, text, gb.sram[0] & gb.sram[SRAM_MOST - 1], 0xff);		/* [3.14] */
		}
	game(0x05, 0, 0x8000);
	IS(cart.sram_size, 512);
	IS(cart.battery, 0);
	game(0x22, 0, 0x8000);
	IS(cart.sram_size, 256);
	IS(cart.battery, 1);
	IS(game(0xfd, 0, 0x80000) != NULL, 1);					/* [20.7] */
	/* unknown: by the size and the machine [20.5] */
	game(0x99, 0, 0x10000), IS(cart.board, BOARD_MBC1);
	game(0x99, 0, 0x200000), IS(cart.board, BOARD_MBC1);
	game(0x99, 0, 0x400000), IS(cart.board, BOARD_MBC5);
	blank(0x10000), head(file, "TEST", 0x99, 0, 0x80), put_in(0x10000), IS(cart.board, BOARD_MBC5);
	/* MBC30: more than 2 MB, or more than 32 KB of RAM [8.8, 8.9] */
	game(0x13, 3, 0x200000), IS(cart.board, BOARD_MBC3);
	game(0x13, 3, 0x200001), IS(cart.board, BOARD_MBC30);
}

static void titles(void)							/* [2.4, 2.7] */
{
	blank(0x8000);
	head(file, "ABCDEFGHIJKLMNOP", 0, 0, 0), put_in(0x8000);
	IS(strcmp(cart.title, "ABCDEFGHIJKLMNOP"), 0);
	IS(cart.cgb, 0);
	head(file, "ABCDEFGHIJKLMNO", 0, 0, 0x80), put_in(0x8000);
	IS(strcmp(cart.title, "ABCDEFGHIJKLMNO"), 0);
	IS(cart.cgb, 1);
	head(file, "AB", 0, 0, 0xc0), put_in(0x8000);
	IS(strcmp(cart.title, "AB"), 0);
	IS(cart.cgb, 1);
}

static void hidden(void)						/* boards that the type does not tell [20.3] */
{
	for (unsigned logos = 0; logos < 8; logos++) {			/* bit 0: bank 10, 1: 20, 2: 30 [6.6] */
		blank(0x100000);
		head(file, "MENU", 1, 0, 0);
		for (unsigned k = 0; k < 3; k++)
			if (logos >> k & 1)
				head(file + 0x40000 * (k + 1), "GAME", 1, 0, 0);
		put_in(0x100000);
		IS(cart.board, logos & 1 || logos == 6 ? BOARD_MBC1M : BOARD_MBC1);
	}
	memcpy(file + 0x40000, file, 0x40000), put_in(0x100000);		/* a bad file [6.8] */
	IS(cart.board, BOARD_MBC1);
	blank(0x200000), head(file, "MENU", 1, 0, 0), head(file + 0x40000, "GAME", 1, 0, 0), put_in(0x200000);
	IS(cart.board, BOARD_MBC1);
	blank(0x100000), head(file, "MENU", 0x19, 0, 0), head(file + 0x40000, "GAME", 1, 0, 0), put_in(0x100000);
	IS(cart.board, BOARD_MBC5);

	game(0, 0, 0x8000), IS(cart.board, BOARD_NONE);				/* [19.4, 19.5] */
	game(0, 0, 0x10000), IS(cart.board, BOARD_WISDOM);
	blank(0x10000), head(file, "WISDOM TREE", 0x99, 0, 0), put_in(0x10000), IS(cart.board, BOARD_WISDOM);
	blank(0x10000), head(file, "WISDOM", 0x99, 0, 0), memcpy(file + 0x13b, "TREE", 4), put_in(0x10000);
	IS(cart.board, BOARD_WISDOM);
	file[0x147] = 0x19, put_in(0x10000), IS(cart.board, BOARD_MBC5);	/* somebody changed it to this board */
	blank(0x10000), head(file, "TEST", 0xc0, 0, 0), put_in(0x10000), IS(cart.board, BOARD_MBC1);
	file[0x14a] = 0xd1, put_in(0x10000), IS(cart.board, BOARD_WISDOM);

	for (unsigned type = 0; type < 0x11; type += 0x10) {			/* Mani 4 in 1 [14] */
		blank(0x40000), head(file, "MANI", type, 0, 0);
		head(file + 0x8000, "TETRIS", 0, 0, 0), put_in(0x40000);
		IS(cart.board, type ? BOARD_MBC3 : BOARD_WISDOM);
		head(file + 0x10000, "TENNIS", 0, 0, 0), put_in(0x40000);
		IS(cart.board, BOARD_M161);
		IS(cart.sram_size | cart.clock, 0);
	}

	/* MMM01: the head of the menu is the last one [13.18] */
	blank(0x80000), head(file, "FIRST GAME", 3, 2, 0x80), head(file + 0x78000, "MENU", 0x0d, 3, 0), put_in(0x80000);
	IS(cart.board, BOARD_MMM01);
	IS(cart.sram_size, 0x8000);
	IS(cart.battery, 1);
	IS(cart.cgb, 0);
	IS(strcmp(cart.title, "MENU"), 0);
	IS(page(0), 0x78);
	/* and the other order: the menu in front is taken to the end */
	blank(0x80000), head(file, "MENU", 0x0b, 0, 0), head(file + 0x8000, "GAME", 1, 0, 0), put_in(0x80000);
	IS(cart.board, BOARD_MMM01);
	IS(strcmp(cart.title, "MENU"), 0);
	IS(page(0), 0);
	IS(page(0x7000), 7);
	IS(room[2] | room[3] << 8, 8);
	IS(room[0x77002] | room[0x77003] << 8, 0x7f);
	/* an ordinary game with a logo in the last 32 KiB is none */
	blank(0x80000), head(file, "GAME", 1, 0, 0), head(file + 0x78000, "GAME", 1, 0, 0), put_in(0x80000);
	IS(cart.board, BOARD_MBC1);
}

static void gbx(void)								/* [1.6, 1.7] */
{
	static const struct { char name[5]; uint8_t battery, rumble, clock, board; uint32_t ram, file; } t[] = {
		{ "MBC1", 1, 0, 0, BOARD_MBC1, 0x2000, 0x2000 }, { "MB1M", 0, 0, 0, BOARD_MBC1M, 0, 0 },
		{ "MBC3", 1, 0, 1, BOARD_MBC3, 0x8000, 0x8000 }, { "MBC3", 1, 0, 0, BOARD_MBC3, 0x8000, 0x8000 },
		{ "MBC3", 1, 0, 1, BOARD_MBC30, 0x10000, 0x20000 }, { "MBC5", 1, 0, 0, BOARD_MBC5, 0x20000, 0x20000 },
		{ "MBC5", 0, 1, 0, BOARD_RUMBLE, 0x8000, 0x8000 }, { "WISD", 0, 0, 0, BOARD_WISDOM, 0, 0 },
		{ "M161", 0, 0, 0, BOARD_M161, 0, 0 }, { "MBC2", 1, 0, 0, BOARD_MBC2, 512, 0x2000 },
		{ "LICH", 0, 0, 0, BOARD_MBC5, 0, 0 },		/* not known: what the type byte says */
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		uint8_t *b = file + 0x20000;

		blank(0x20040);
		head(file, "TEST", t[i].board == BOARD_MBC5 ? 0x19 : 0, 0, 0);	/* 0: Wisdom Tree without the block */
		memset(b, 0, 64);
		memcpy(b, t[i].name, 4);
		b[4] = t[i].battery, b[5] = t[i].rumble, b[6] = t[i].clock;
		b[9] = 2;						/* 128 KB */
		b[13] = (uint8_t)(t[i].ram >> 16), b[14] = (uint8_t)(t[i].ram >> 8);
		b[0x33] = 0x40, b[0x37] = 1;
		memcpy(b + 60, "GBX!", 4);
		IS(put_in(0x20040) == NULL, 1);
		is(__LINE__, t[i].name, cart.board, t[i].board);
		is(__LINE__, t[i].name, cart.size, 0x20000);
		is(__LINE__, t[i].name, cart.sram_size, t[i].file);
		is(__LINE__, t[i].name, cart.battery, t[i].battery);
		is(__LINE__, t[i].name, cart.clock, t[i].clock);
	}
	file[0x20009] = 1, put_in(0x20040), IS(cart.size, 0x10000);		/* the block says: 64 KB of it */
	IS(room[0xffff], file[0xffff]);
	memcpy(file + 0x20000, "TAM5", 4);
	IS(put_in(0x20040) != NULL, 1);
}

/* ---------------------------------------------------------------- the boards */

static void mbc1(void)
{
	static const struct { uint32_t size; uint8_t low, high; long at4, at0, mode1; } t[] = {	/* [5, examples] */
		{ 0x200000, 0x00, 2, 0x41, 0, 0x40 }, { 0x200000, 0x12, 1, 0x32, 0, 0x20 },
		{ 0x100000, 5, 3, 0x25, 0, 0x20 }, { 0x80000, 0, 3, 1, 0, 0 },
		{ 0x40000, 0x10, 0, 0, 0, 0 }, { 0x40000, 0x11, 0, 1, 0, 0 },
		{ 0x200000, 0xe0, 0xff, 0x61, 0, 0x60 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		game(3, 3, t[i].size);
		IS(bank(0x4000), 1);
		cart_write(0x2000, t[i].low);
		cart_write(0x5fff, t[i].high);
		IS(bank(0x4000), t[i].at4);
		IS(bank(0), t[i].at0);
		cart_write(0x6000, 1);
		IS(bank(0x4000), t[i].at4);
		IS(bank(0), t[i].mode1);
	}
	number_ram();
	IS(ram(0xa000), -1);
	IS(cart_read(0xa005), 0xff);
	cart_write(0x1fff, 0x5a);
	IS(ram(0xa000), 6);
	IS(ram(0xb000), 7);
	cart_write(0x6000, 0xfe);
	IS(ram(0xa000), 0);
	cart_write(0, 0x0b);
	IS(ram(0xa000), -1);
}

static void mbc2(void)							/* [7] */
{
	game(6, 0, 0x40000);
	cart_write(0x3eff, 0x1a);					/* A8 = 0: RAM on */
	cart_write(0x0100, 0xf7);					/* A8 = 1: bank */
	cart_write(0x4100, 0x03);
	IS(bank(0x4000), 7);
	cart_write(0x2100, 0x10);
	IS(bank(0x4000), 1);
	cart_write(0xa234, 0x35);
	IS(gb.sram[0x34], 0xf5);					/* as it goes into the file */
	IS(cart_read(0xa034), 0xf5);
	IS(cart_read(0xbe34), 0xf5);
	gb.sram[0x35] = 0x07;						/* a file of the core before this one */
	IS(cart_read(0xa035), 0xf7);
	for (unsigned i = 0x200; i < 0x2000; i++)
		if (gb.sram[i] != 0xff)
			IS(i, 0);
	IS(cart_plain(0xa000) == NULL && cart_plain_ram(0xa000) == NULL, 1);
	cart_write(0x0000, 0);
	IS(cart_read(0xa034), 0xff);
	cart_write(0xa034, 1);
	IS(gb.sram[0x34], 0xf5);
}

static void mbc3(void)							/* [8] */
{
	static const struct { uint32_t size; uint8_t v; long want; } t[] = {
		{ 0x200000, 0, 1 }, { 0x200000, 0x20, 0x20 }, { 0x200000, 0x60, 0x60 }, { 0x200000, 0x80, 1 },
		{ 0x200000, 0xff, 0x7f }, { 0x400000, 0x80, 0x80 }, { 0x400000, 0xff, 0xff }, { 0x400000, 0, 1 },
		{ 0x40000, 0x12, 2 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		game(0x13, 3, t[i].size);
		IS(bank(0x4000), 1);
		cart_write(0x3000, t[i].v);
		IS(bank(0x4000), t[i].want);
		IS(bank(0), 0);
	}
	for (unsigned code = 2; code <= 5; code++)				/* 8, 32, 64, 64 KB [8.5, 8.6] */
		for (long b = 0; b < 32; b++) {
			game(0x13, code, 0x8000);
			number_ram();
			cart_write(0, 10);
			cart_write(0x4000, (uint8_t)b);
			IS(ram(0xb000), (b & 15) >= 8 ? -1 : (b & (code == 2 ? 0 : code == 3 ? 3 : 7)) * 2 + 1);
			if ((b & 15) >= 8) {				/* no clock: nothing is there [8.10] */
				cart_write(0xa000, 0);
				IS(cart_read(0xa000), 0xff);
			}
		}
	game(0x0f, 0, 0x8000);						/* a clock without RAM */
	cart_write(0, 10);
	for (unsigned b = 0; b < 16; b++)
		if (b < 8 || b > 12)
			cart_write(0x4000, (uint8_t)b), cart_write(0xa000, 0x55);
	IS(B.mbc3.now[0] | B.mbc3.now[1] | B.mbc3.now[2] | B.mbc3.now[3] | B.mbc3.now[4], 0);
	cart_write(0x4000, 0);
	IS(cart_read(0xa000), 0xff);
	cart_write(0x4000, 8);
	IS(cart_read(0xa000), 0);
	for (unsigned r = 13; r < 16; r++) {
		cart_write(0x4000, (uint8_t)r);
		IS(cart_read(0xa000), 0xff);
	}
	cart_write(0x4000, 8), cart_write(0, 0);
	IS(cart_read(0xa000), 0xff);					/* [9.8] */
}

static void mbc5(void)							/* [10] */
{
	game(0x1b, 4, 0x800000);
	IS(bank(0x4000), 1);
	cart_write(0x2fff, 0), IS(bank(0x4000), 0);
	cart_write(0x3000, 0xff), IS(bank(0x4000), 0x100);
	cart_write(0x2000, 0xfe), IS(bank(0x4000), 0x1fe);
	cart_write(0x3fff, 0xfe), IS(bank(0x4000), 0xfe);
	cart_write(0x6000, 1), IS(bank(0), 0);
	number_ram();
	cart_write(0, 0x1a), IS(ram(0xa000), -1);			/* all eight bits [10.1] */
	cart_write(0, 0x0a), IS(ram(0xa000), 0);
	cart_write(0x4000, 0x1f), IS(ram(0xa000), 30);
	game(0x1b, 5, 0x8000), number_ram();				/* the file has 128 KB, the chip 64 [2.18] */
	cart_write(0, 0x0a), cart_write(0x4000, 0x0b), IS(ram(0xa000), 6);
	game(0x1e, 4, 0x8000), number_ram();				/* bit 3 is the motor [10.11] */
	cart_write(0, 0x0a), cart_write(0x4000, 0x0b), IS(ram(0xa000), 6);
}

static void mbc1m(void)							/* [6.2, 6.3] */
{
	blank(0x100000), head(file, "MENU", 3, 3, 0), head(file + 0x40000, "GAME", 1, 0, 0), put_in(0x100000);
	cart_write(0x4000, 2);
	cart_write(0x2000, 0), IS(bank(0x4000), 0x21);
	cart_write(0x2000, 0x10), IS(bank(0x4000), 0x20);
	cart_write(0x2000, 0x1e), IS(bank(0x4000), 0x2e);
	IS(bank(0), 0);
	cart_write(0x6000, 1), IS(bank(0), 0x20);
}

static void one_chip(void)							/* Wisdom Tree, M161 [14, 19] */
{
	game(0, 0, 0x40000);
	IS(page(0), 0);
	IS(page(0x7000), 7);
	cart_write(0x3fe5, 0x77);
	IS(page(0), 5 * 8);
	IS(page(0x7000), 5 * 8 + 7);
	cart_write(0xa003, 1);
	IS(page(0), 5 * 8);
	IS(cart_read(0xa003), 0xff);
	cart_write(0, 9), IS(page(0x4000), 4);

	blank(0x40000), head(file, "MANI", 0, 0, 0), head(file + 0x8000, "TETRIS", 0, 0, 0);
	head(file + 0x10000, "TENNIS", 0, 0, 0), put_in(0x40000);
	IS(page(0x1000), 1);
	cart_write(0x7000, 0xfb);
	IS(page(0x1000), 3 * 8 + 1);
	cart_write(0x7000, 2);
	IS(page(0x1000), 3 * 8 + 1);
	cart_power(), cart_write(0, 0), cart_write(0, 1);		/* also if the first one is 0 [14.3] */
	IS(page(0x1000), 1);
}

static void huc1(void)							/* [15] */
{
	game(0xff, 3, 0x100000), number_ram();
	IS(ram(0xa000), 0);						/* never off */
	cart_write(0x2000, 0x3f), IS(bank(0x4000), 0x3f);
	cart_write(0x2000, 0), IS(bank(0x4000), 1);
	cart_write(0x4000, 2), IS(ram(0xa000), 4);
	cart_write(0, 0), IS(ram(0xa000), 4);
	cart_write(0, 0x0e), IS(cart_read(0xa000), 0xc0);
	IS(cart_plain(0xa000) == NULL && cart_plain_ram(0xb000) == NULL, 1);
	cart_write(0xa005, 1);
	cart_write(0, 0x0a), IS(ram(0xa000), 4);
	game(0xff, 4, 0x100000), number_ram(), cart_write(0x4000, 7);
	IS(ram(0xa000), 6);						/* 32 KB at most [2.18] */
}

static void mmm01(void)						/* [13], table 13.A: the games of five cartridges */
{
	static const struct { uint8_t r2, r4, r6, r0; uint32_t size; long first, banks; } t[] = {
		{ 0x00, 0x01, 0x01, 0x7a, 0x100000, 0x00, 32 }, { 0x20, 0x40, 0x21, 0x7a, 0x100000, 0x20, 16 },
		{ 0x60, 0x70, 0x30, 0x40, 0x80000, 0x00, 8 }, { 0x68, 0x70, 0x30, 0x40, 0x80000, 0x08, 8 },
		{ 0x70, 0x70, 0x30, 0x40, 0x80000, 0x10, 8 }, { 0x78, 0x70, 0x38, 0x40, 0x80000, 0x18, 4 },
		{ 0x10, 0x40, 0x38, 0x40, 0x80000, 0x10, 4 }, { 0x14, 0x40, 0x3c, 0x40, 0x80000, 0x14, 2 },
		{ 0x00, 0x40, 0x20, 0x40, 0x100000, 0x00, 16 }, { 0x18, 0x40, 0x30, 0x40, 0x100000, 0x18, 8 },
	};

	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		blank(t[i].size), head(file, "GAME", 1, 0, 0);
		head(file + t[i].size - 0x8000, "MENU", 0x0d, 3, 0), put_in(t[i].size);
		const long last = (long)(t[i].size >> 14) - 2;

		IS(bank(0), last), IS(bank(0x4000), last + 1);
		cart_write(0x2000, t[i].r2), cart_write(0x4000, t[i].r4), cart_write(0x6000, t[i].r6);
		IS(bank(0), last), IS(bank(0x4000), last + 1);		/* the menu is still there [13.1] */
		cart_write(0x0000, t[i].r0);
		IS(bank(0), t[i].first);
		for (unsigned v = 0; v < 32; v++) {		/* the game as an MBC1 that cannot leave its part */
			long b = v & (unsigned)(t[i].banks - 1);

			cart_write(0x2000, (uint8_t)(v | 0x60));
			IS(bank(0), t[i].first);
			IS(bank(0x4000), t[i].first + (b ? b : 1));
		}
		cart_write(0x6000, 0x7c), cart_write(0, 0);		/* fixed by now [13.7] */
		IS(bank(0), t[i].first);
	}
	/* RAM: Momotarou Collection 2, 32 KB here: one game has bank 1, the other bank 0 */
	blank(0x100000), head(file, "GAME", 1, 0, 0), head(file + 0xf8000, "MENU", 0x0d, 3, 0);
	put_in(0x100000), number_ram();
	cart_write(0x4000, 1), cart_write(0x6000, 1), cart_write(0, 0x3a), IS(ram(0xa000), 2);
	cart_write(0, 0x7a), cart_write(0x4000, 2), IS(ram(0xa000), 2);	/* both bits are masked [13.8] */
	cart_write(0x6000, 0), IS(ram(0xa000), 2);			/* mode 0: low & mask */
	cart_write(0, 0x00), IS(ram(0xa000), -1);
	/* without a mask the mode decides; bits 2 and 3 are of the menu; bit 6 of 4000 fixes the mode [13.5, 13.9] */
	cart_power(), cart_write(0x4000, 0x40), cart_write(0x6000, 1), cart_write(0, 0x4a), cart_write(0x4000, 3);
	IS(ram(0xa000), 0);
	cart_power(), cart_write(0x6000, 1), cart_write(0, 0x4a), cart_write(0x4000, 3), IS(ram(0xa000), 6);
	cart_write(0x6000, 0), IS(ram(0xa000), 0);
	/* bit 1 of 6000 is nothing: bit 0 of the bank is never masked [13.6].  RAM high stays as it was */
	cart_power(), cart_write(0x6000, 0x3e), cart_write(0, 0x4a), cart_write(0x2000, 31), IS(bank(0x4000), 1);
	cart_power(), cart_write(0x2000, 0x15), cart_write(0x4000, 1), cart_write(0, 0x40), IS(bank(0x4000), 0x15);
	game(0x0d, 4, 0x80000), number_ram();
	cart_write(0x4000, 0x0e), cart_write(0x6000, 1), cart_write(0, 0x4a), IS(ram(0xa000), 28);
	cart_write(0x4000, 0x01), IS(ram(0xa000), 26);
	blank(0x100000), head(file, "GAME", 1, 0, 0), head(file + 0xf8000, "MENU", 0x0d, 3, 0);
	put_in(0x100000), number_ram();
	/* multiplex [13.10]: mid goes to RAM, the bank of RAM to bits 5 and 6 of the program */
	cart_power(), cart_write(0x2000, 0x45), cart_write(0x6000, 0x40), cart_write(0, 0x4a), cart_write(0x4000, 1);
	IS(bank(0x4000), 0x25), IS(bank(0), 0), IS(ram(0xa000), 4);
	cart_write(0x6000, 1), IS(bank(0), 0x20);
}

static void mbc6(void)							/* [11] */
{
	game(0x20, 3, 0x100000), number_ram();
	for (unsigned i = 0; i < 8; i++)
		IS(page((uint16_t)(i << 12)), i);
	cart_write(0x27ff, 0x7f), IS(page(0x4000), 0xfe), IS(page(0x5000), 0xff), IS(page(0x6000), 6);
	cart_write(0x3001, 0x12), IS(page(0x6000), 0x24), IS(page(0x7000), 0x25);
	cart_write(0x3800, 8), IS(cart_read(0x6002), 0xff), IS(cart_plain(0x7000) == NULL, 1), IS(page(0x4000), 0xfe);
	cart_write(0x3fff, 0xc6), IS(page(0x6000), 0x24);		/* [11.5] */
	IS(ram(0xa000), -1);
	cart_write(0, 10), cart_write(0x0400, 5), cart_write(0x0800, 2);
	IS(ram(0xa000), 5), IS(ram(0xb000), 2);
	cart_write(0x07ff, 0xfe), cart_write(0x0bff, 0xf9), IS(ram(0xa000), 6), IS(ram(0xb000), 1);
	cart_write(0x0c00, 3), cart_write(0x1000, 3), IS(ram(0xa000), 6), IS(ram(0xb000), 1);	/* of the flash */
	cart_write(0x03ff, 0), IS(ram(0xa000), -1);
}

/* ---------------------------------------------------------------- MBC7 [12] */

static void pins(unsigned v) { cart_write(0xa080, (uint8_t)(v | 0x3d)); }	/* the other bits are nothing */
static unsigned clocked(unsigned bits, unsigned n)		/* n bits in, and what came out behind each edge */
{
	unsigned out = 0;

	while (n--) {
		pins(0x80 | (bits >> n & 1) << 1);
		pins(0xc0 | (bits >> n & 1) << 1);
		out = out << 1 | (cart_read(0xa080) & 1);
	}
	return out;
}
static unsigned command(unsigned bits, unsigned n)			/* begin, a command of n bits, end */
{
	unsigned r;

	pins(0), pins(0x80), pins(0xc0);
	r = clocked(bits, n);
	pins(0), pins(0x80);
	return r;
}
static unsigned eeprom(unsigned n) { return command((0x600u | n) << 17, 28) >> 1 & 0xffff; }

static void mbc7(void)
{
	game(0x22, 0, 0x100000);
	cart_write(0x2000, 0), IS(bank(0x4000), 0);
	cart_write(0, 0x0a), IS(cart_read(0xa020), 0xff);			/* both locks [12.1] */
	cart_write(0x4000, 0x40), cart_write(0, 0x1a), IS(cart_read(0xa020), 0xff);
	cart_write(0, 0x0a), cart_write(0x4000, 0x41), IS(cart_read(0xa020), 0xff);
	cart_write(0x4000, 0x40);
	IS(cart_read(0xaf2f) | cart_read(0xa130) << 8, 0x8000);		/* [12.5] */
	IS(cart_read(0xa060), 0);
	IS(cart_read(0xa070), 0xff);
	IS(cart_read(0xb020) & cart_read(0xb080) & cart_read(0xb060), 0xff);
	cart_write(0xa010, 0xaa);						/* [12.4, 12.7] */
	IS(cart_read(0xa020) | cart_read(0xa030) << 8, 0x81d0);
	IS(cart_read(0xa040) | cart_read(0xa050) << 8, 0x81d0);
	cart_write(0xa000, 0x54), IS(cart_read(0xa030), 0x81);
	cart_write(0xa000, 0x55), IS(cart_read(0xa020), 0);
	IS(cart_plain(0xa000) == NULL && cart_plain_ram(0xa000) == NULL, 1);

	IS(cart_read(0xa080), 1);
	pins(0xfd), IS(cart_read(0xa080) & 0xfe, 0xc0);			/* [12.10] */
	pins(2), IS(cart_read(0xa080), 3);
	command(0x5051234, 27), IS(gb.sram[10], 0xff);			/* WRITE 5, but it is not allowed [12.16] */
	IS(eeprom(5), 0xffff);
	command(0x4c0, 11);						/* EWEN */
	command(0x5051234 >> 1, 26), IS(eeprom(5), 0xffff);		/* a bit is missing [12.15] */
	command(0x5051234, 27);
	IS(eeprom(5), 0x1234);
	IS(gb.sram[10] | gb.sram[11] << 8, 0x1234);			/* in the file the low byte first [12.21] */
	IS(eeprom(4), 0xffff), IS(eeprom(6), 0xffff), IS(eeprom(0x85), 0x1234);
	IS(cart_read(0xa080) & 1, 1);					/* ready [12.17] */
	command(0x5055678 << 3 | 5, 30), IS(eeprom(5), 0x5678);		/* clocks behind the last bit are nothing */
	command(0x280, 10), IS(eeprom(5), 0x5678);			/* a command without its last bit, too */
	command(0x5051234, 27);
	command(0x506abcd, 27), command(0x5078001, 27);
	pins(0), pins(0x80);			/* three words in one go, a 0 only before the first [12.14] */
	IS(clocked(0x605, 11), 0x7fe);
	IS(clocked(0, 32), 0x1234abcd), IS(clocked(0, 16), 0x8001);
	command(0x705, 11), IS(eeprom(5), 0xffff), IS(eeprom(6), 0xabcd);	/* ERASE */
	command(0x4405a5a, 27), IS(eeprom(0), 0x5a5a), IS(eeprom(127), 0x5a5a);	/* WRAL */
	command(0x480, 11), IS(eeprom(77), 0xffff);			/* ERAL */
	command(0x507abcd, 27), command(0x400, 11), command(0x480, 11), command(0x707, 11);	/* EWDS */
	command(0x5051234, 27), IS(eeprom(5), 0xffff), IS(eeprom(7), 0xabcd);
	command(0x4c0, 11), cart_power();			/* power off forgets the permission, not the words */
	cart_write(0, 0x0a), cart_write(0x4000, 0x40);
	command(0x5051234, 27), IS(eeprom(5), 0xffff);
}

/* ---------------------------------------------------------------- HuC3 [16] and the camera [17] */

static unsigned ask(unsigned v)
{
	cart_write(0, 11), cart_write(0xa123, (uint8_t)v);
	cart_write(0, 13), IS(cart_read(0xa000) & 1, 1), cart_write(0xa000, 0xfe);
	cart_write(0, 12);
	return cart_read(0xbfff);
}
static void huc3_set(unsigned day, unsigned minute)
{
	ask(0x40), ask(0x50);
	for (unsigned i = 0; i < 6; i++)
		ask(0x30 | ((day << 12 | minute) >> 4 * i & 15));
	ask(0x61);
}
static long huc3_time(void)
{
	long v = 0;

	ask(0x60), ask(0x40), ask(0x50);
	for (unsigned i = 0; i < 6; i++)
		v |= (long)(ask(0x10) & 15) << 4 * i;
	return v;
}

static void huc3(void)
{
	game(0xfe, 3, 0x100000), number_ram();
	cart_write(0x2000, 0), IS(bank(0x4000), 0);
	IS(ram(0xa000), 0), IS(cart_plain_ram(0xa000) == NULL, 1);		/* 0: read only [16.1] */
	cart_write(0xa005, 9), IS(ram(0xa000), 0);
	cart_write(0, 0x1a), cart_write(0x4000, 3), cart_write(0xa005, 9), IS(ram(0xa000), 9);
	cart_write(0, 1), IS(cart_read(0xa005), 0xff);
	cart_write(0, 11), IS(cart_read(0xa005), 0xff);
	cart_write(0, 14), IS(cart_read(0xa000), 0x80);
	IS(ask(0x62), 0xe1);							/* [16.10] */
	cart_write(0, 11), cart_write(0xa000, 0xb5), cart_write(0, 13), cart_write(0xa000, 1);
	cart_write(0, 12), IS(cart_read(0xa000), 0xb1);			/* not done, bit 7 is nothing [16.3, 16.5] */
	IS(ask(0x10), 0x90);
	ask(0x43), ask(0x52);							/* the pointer: 23 */
	cart_write(0, 11), cart_write(0xa000, 0x35), cart_write(0, 14), cart_write(0xa000, 0);	/* not done */
	ask(0x37), ask(0x28), ask(0x39);					/* 2: without + 1 */
	ask(0x43), ask(0x52);
	IS(ask(0x10), 0x97), IS(ask(0x00), 0x89), IS(ask(0x10), 0x99), IS(ask(0x10), 0x90);
	for (unsigned p = 6; p < 0x22; p++) {					/* 08 to 1F cannot be written [16.17] */
		ask(0x40 | (p & 15)), ask(0x50 | p >> 4), ask(0x35);
		ask(0x40 | (p & 15)), ask(0x50 | p >> 4), IS(ask(0x10), p < 8 || p > 0x1f ? 0x95 : 0x90);
	}
	huc3_time(), IS(ask(0x10), 0x95);					/* 06 stays as it was */
	huc3_set(0xabc, 1438);
	gb.clock += 59 * GB_HZ, cart_run(), IS(huc3_time(), 0xabc59e);
	gb.clock += GB_HZ, IS(huc3_time(), 0xabc59f);
	ask(0x40), ask(0x51);					/* 10 to 15: the running clock [16.11] */
	IS(ask(0x10), 0x9f), IS(ask(0x00), 0x89), IS(ask(0x10), 0x99), IS(ask(0x10), 0x95);
	IS(ask(0x10), 0x9c), IS(ask(0x10), 0x9b), IS(ask(0x10), 0x9a), IS(ask(0x10), 0x90);
	ask(0x40), gb.clock += 60u * GB_HZ, IS(ask(0x10), 0x90), ask(0x43), IS(ask(0x10), 0x9d);
	IS(huc3_time(), 0xabd000);
	huc3_set(5, 5), gb.clock += 30 * GB_HZ, huc3_set(5, 5);			/* seconds begin with 0 */
	gb.clock += 60u * GB_HZ - 1, IS(huc3_time(), 0x5005), gb.clock++, IS(huc3_time(), 0x5006);
	gb.clock += 60u * GB_HZ - 1, IS(huc3_time(), 0x5006), gb.clock++, IS(huc3_time(), 0x5007);
	huc3_set(0xfff, 1439);
	gb.clock += 60u * GB_HZ, IS(huc3_time(), 0);				/* [16.14] */
	huc3_set(5, 5), ask(0x62), cart_power(), cart_write(0, 12), IS(cart_read(0xa000), 0x80);
	ask(0x3a), ask(0x40), IS(ask(0x10), 0x9a);				/* the pointer was 0 */
	gb.clock += 60u * GB_HZ, IS(huc3_time(), 0x5006);
}

static void camera(void)
{
	static const struct { uint8_t n, high, low; uint32_t cycles; } t[] = {	/* [17.9] */
		{ 0, 0, 0, 32446 + 512 }, { 0x80, 0, 0, 32446 }, { 0x80, 0x12, 0x34, 32446 + 16 * 0x1234 },
		{ 0x7f, 0xff, 0xff, 32446 + 512 + 16 * 0xffff },
	};

	game(0xfc, 0, 0x100000), number_ram();
	cart_write(0x2000, 0x7f), IS(bank(0x4000), 0x3f);
	cart_write(0x2000, 0), IS(bank(0x4000), 0);
	cart_write(0x4000, 15), IS(ram(0xb000), 31);
	IS(cart_plain_ram(0xb000) == NULL, 1);
	cart_write(0xb005, 1), IS(ram(0xb000), 31);				/* 0A is for writing alone [17.1] */
	cart_write(0xa000, 7), cart_write(0x4000, 0x10), IS(cart_read(0xa000), 0), cart_write(0x4000, 15);
	cart_write(0, 10), cart_write(0xb005, 1), IS(ram(0xb000), 1);
	for (unsigned i = 0; i < 4; i++) {
		cart_write(0, 10), cart_write(0x4000, 0), cart_write(0xa100, 0x33), cart_write(0xaf00, 0x33);
		cart_write(0xb000, 0xff), cart_write(0, 0);
		cart_write(0x4000, 0x10);
		gb.fast = i & 1;						/* M-cycles, at both speeds */
		cart_write(0xa000, 6);				/* begins nothing, with the times of before */
		cart_write(0xa001, t[i].n), cart_write(0xa102, 0), cart_write(0xa082, t[i].high);
		cart_write(0xa003, t[i].low);
		gb.clock = 0u - 1000u;
		IS(cart_read(0xa000), 6);
		IS(cart_read(0xa001), 0);
		cart_write(0xa000, 7);
		IS(cart_read(0xa080), 7);
		cart_write(0x4000, 0), IS(cart_read(0xa100), 0), IS(cart_plain(0xa000) == NULL, 1);	/* [17.6] */
		cart_write(0x4000, 1), IS(cart_read(0xa000), 0), cart_write(0x4000, 0);
		gb.clock += t[i].cycles * gb_dots() - 1, IS(cart_read(0xa140), 0);
		gb.clock++;
		IS(cart_read(0xa100), 0), IS(cart_read(0xa140), 0xff), IS(cart_read(0xa141), 0);	/* [17.13] */
		IS(cart_read(0xa000), 0), IS(cart_read(0xa0ff), 0xff), IS(cart_read(0xafff), 0xff);
		IS(cart_read(0xaf00), 0), IS(cart_read(0xb000), 0xff);
	}
	gb.fast = 0;
	/* stopped half way, and on again with another exposure: the old one goes on [17.7] */
	cart_write(0x4000, 0x10), cart_write(0xa001, 0x80), cart_write(0xa002, 0), cart_write(0xa003, 0);
	cart_write(0xa000, 1), gb.clock += 32446 * 2, cart_write(0xa000, 2), IS(cart_read(0xa000), 2);
	cart_write(0x4000, 1), IS(cart_read(0xa005), 2), gb.clock += 1000000;
	cart_write(0x4000, 0x10), cart_write(0xa002, 1), cart_write(0xa000, 1);
	gb.clock += 32446 * 2 - 1, IS(cart_read(0xa000), 1), gb.clock++, IS(cart_read(0xa000), 0);
	/* behind each run it is looked after, too */
	cart_write(0xa000, 1), gb.clock += 5000000, cart_run(), IS(gb.board.camera.reg[0], 0);
}

/* ---------------------------------------------------------------- the clock of MBC3 [9] */

static void reg(unsigned r, unsigned v) { cart_write(0x4000, (uint8_t)(8 + r)), cart_write(0xa000, (uint8_t)v); }
/* in the order of the sheet: 0C 0B 0A 09 08 */
static void set(unsigned c, unsigned d, unsigned h, unsigned m, unsigned s)
{
	reg(4, c), reg(3, d), reg(2, h), reg(1, m), reg(0, s);
}
static long now(void)						/* the running ones, and by the way the latched ones */
{
	long v = 0;

	cart_write(0x6000, 0), cart_write(0x6000, 1);
	for (unsigned r = 5; r--; )
		cart_write(0x4000, (uint8_t)(8 + r)), v = v << 8 | cart_read(0xa000);
	return v;
}
static void wait(uint32_t clocks) { gb.clock += clocks; }

static void clock_game(void)
{
	game(0x10, 3, 0x8000);
	cart_write(0, 10);
}

static void clocks(void)
{
	static const struct { long before, behind; } t[] = {		/* a second more [9.17 to 9.19, 9.29 to 9.40] */
		{ 0x000000003a, 0x000000003b }, { 0x000000003b, 0x0000000100 }, { 0x0000003b3b, 0x0000010000 },
		{ 0x0000173b3b, 0x0001000000 }, { 0x00ff173b3b, 0x0100000000 }, { 0x01ff173b3b, 0x8000000000 },
		{ 0x81ff173b3b, 0x8000000000 }, { 0x80ff173b3b, 0x8100000000 }, { 0x400000003b, 0x400000003b },
		{ 0x0000003f3b, 0x0000000000 }, { 0x00000f3c3b, 0x00000f3d00 }, { 0x000000053f, 0x0000000500 },
		{ 0x00001c3f3c, 0x00001c3f3d }, { 0x0000183b3b, 0x0000190000 }, { 0x00051f3b3b, 0x0005000000 },
		{ 0xffffffffff, 0xc1ff1f3f3f },
	};
	board_t once;

	clock_game();
	IS(now(), 0);
	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		const long b = t[i].before;

		set(b >> 32, b >> 24 & 255, b >> 16 & 255, b >> 8 & 255, b & 255);
		wait(GB_HZ - 1), IS(now(), b & 0xc1ff1f3f3f);
		wait(1), IS(now(), t[i].behind);
	}
	set(0, 0, 0, 0, 59), wait(GB_HZ / 2), reg(1, 0), wait(GB_HZ / 2 - 1), IS(now(), 59);		/* [9.22] */
	wait(1), IS(now(), 0x100);
	set(0, 0, 0, 0, 7), wait(GB_HZ / 2), reg(0, 7), wait(GB_HZ - 1), IS(now(), 7);			/* [9.21] */
	wait(1), IS(now(), 8);
	set(0, 0, 0, 0, 0), wait(GB_HZ / 2), now(), wait(GB_HZ / 2), IS(now(), 1);			/* [9.20] */
	set(0, 0, 0, 0, 0), wait(GB_HZ / 2), reg(4, 0x40), wait(3 * GB_HZ), reg(4, 0);			/* [9.23] */
	wait(GB_HZ / 2 - 1), IS(now(), 0), wait(1), IS(now(), 1);
	set(0, 0, 0, 0, 59), wait(2 * GB_HZ), reg(0, 0), IS(now(), 0x100);				/* [9.38] */
	set(0x40, 0, 0, 10, 0), now(), reg(1, 20), IS(cart_read(0xa000), 10), IS(now(), 0x4000001400);	/* [9.7] */
	/* the latch: from 0 to 1 only, other bits do not count, also with RAM off [9.10 to 9.15] */
	set(0, 0, 0, 0, 0), now(), wait(5 * GB_HZ), cart_write(0x4000, 8);
	cart_write(0x6000, 1), IS(cart_read(0xa000), 0);
	cart_write(0x7fff, 0xfe), IS(cart_read(0xa000), 0);
	cart_write(0, 0), cart_write(0x6000, 0xff), cart_write(0, 10), IS(cart_read(0xa000), 5);
	IS(cart_read(0xbfff), 5);
	cart_write(0, 0), cart_write(0xa000, 33), cart_write(0, 10), IS(now(), 5);	/* off: no write [9.8] */

	/* all at once, in pieces, and over the end of gb.clock: the same state */
	for (unsigned piece = 0; piece < 3; piece++) {
		clock_game();
		set(0, 0xfe, 23, 61, 50), gb.clock = gb.board.at = 0xc0000000u;
		for (unsigned k = 0; k < (piece == 0 ? 1 : piece == 1 ? 1000 : 7000); k++)
			wait(piece == 0 ? 0xfa000000u : piece == 1 ? GB_HZ : GB_HZ / 7), cart_run();
		if (piece == 2)
			wait(1000u * (GB_HZ - GB_HZ / 7 * 7)), cart_run();
		if (!piece)
			once = gb.board;
		IS(memcmp(&once, &gb.board, sizeof(once)), 0);
	}
	/* 23:61:50: minute 62 after 10 seconds, 63 and then 0 without an hour after 130, and 870 are left */
	IS(now(), 0x00fe170e1e);

	/* in STOP the time of the machine stands still, but not this one */
	clock_game(), gb.cpu.halted = HALT_STOP;
	for (unsigned k = 0; k < 120; k++)
		cart_run();
	IS(now(), 2), gb.cpu.halted = HALT_NO;
	/* the reset button */
	set(1, 2, 3, 4, 5), wait(GB_HZ / 4), cart_run(), cart_write(0x4000, 9), gb.clock = 0, cart_power();
	IS(cart_read(0xa000), 0xff);
	cart_write(0, 10), cart_write(0x4000, 8), IS(cart_read(0xa000), 5);				/* [9.16] */
	cart_write(0x4000, 12), IS(cart_read(0xa000), 1);
	wait(GB_HZ / 4 * 3 - 1), IS(now(), 0x0102030405), wait(1), IS(now(), 0x0102030406);
}

static void changes(void)							/* cart_changed: gb.h */
{
	clock_game(), cart_changed = 0;
	IS(cart_plain(0xa000) == gb.sram && cart_plain_ram(0xa000) == NULL, 1);
	cart_write(0xa000, 0xff), IS(cart_changed, 0);
	now(), cart_read(0xa000), wait(GB_HZ), cart_run(), IS(cart_changed, 0);
	cart_write(0x4000, 0), cart_write(0xa000, 0xfe), IS(cart_changed, 1), cart_changed = 0;
	reg(1, 0), IS(cart_changed, 1), cart_changed = 0;
	game(0x13, 3, 0x8000), cart_changed = 0, cart_write(0, 10), cart_write(0xa000, 1), IS(cart_changed, 0);
	IS(cart_plain_ram(0xa000) == gb.sram, 1);
	game(0xfe, 3, 0x8000), IS(cart_changed, 0), huc3_set(1, 2), IS(cart_changed, 1);
}

/* ---- its eight bytes in the save file.  The bytes and times are from runs of the core before this one (old) */

static int64_t base_of(int64_t time)
{
	uint8_t f[8];
	int64_t b = 0;

	cart_clock_out(f, time);
	for (unsigned i = 8; i--; )
		b = (int64_t)((uint64_t)b << 8 | f[i]);
	return b;
}
static long from(int64_t base, int64_t time)
{
	uint8_t f[8];

	for (unsigned i = 0; i < 8; i++)
		f[i] = (uint8_t)((uint64_t)base >> 8 * i);
	cart_clock_in(f, time);
	return now();
}

static void clock_file(void)
{
	enum { T = 1790000000, D = 86400 };					/* some day in 2026 */
	static const struct { long regs; int32_t s; } t[] = {		/* registers, seconds.  And what comes back: */
		{ 0, 0 }, { 0x0001020304, 93784 }, { 0x012c173b3a, 300 * D + 86398 }, { 0x01ff140000, 511 * D + 72000 },
		{ 0x8001020304, 1022 * D + 93784 }, { 0x81ff173b3b, 1022 * D + 512 * D - 1 },
		{ 0x8000000000, 1022 * D },
	};
	uint8_t f[8];

	clock_game();
	for (unsigned i = 0; i < sizeof(t) / sizeof(*t); i++) {
		const long r = t[i].regs;

		set(r >> 32, r >> 24 & 255, r >> 16 & 255, r >> 8 & 255, r & 255);
		/* the console: base = - seconds, and the time since power on does not count */
		IS(base_of(30), -(int64_t)t[i].s), IS(base_of(7200), -(int64_t)t[i].s);
		IS(from(-(int64_t)t[i].s, 20), r), IS(from(-(int64_t)t[i].s, 100000), r);
		/* a computer with a clock */
		IS(base_of(T), (int64_t)T - t[i].s), IS(from((int64_t)T - t[i].s, T), r);
	}
	set(0x40, 1, 2, 3, 4), IS(base_of(0), -93784);			/* halted; 63 seconds: a sum, and it runs */
	set(0, 0, 31, 63, 63), IS(base_of(0), -115443);
	IS(from(-115443, 0), 0x0001080403);
	/* what old wrote: a base above 0 on the console; time that went by; a base in the future; far away */
	IS(from(120, 20), 0), IS(from(120, 7200), 0), IS(from(T + 1, T), 0), IS(from(T, 20), 0);
	IS(from((int64_t)T - 93784, T + 1000), 0x000102132c);
	IS(from((int64_t)T - 600 * D, T), 0x8058000000);				/* 512 days and 88 */
	IS(from(INT64_MIN, 0), 0), IS(from(INT64_MIN, T), 0);
	IS(from(-1, -1), 1);							/* time() that fails */
	/* the part of a second and the time in between: it goes on with a whole second */
	from(-5, 20), wait(GB_HZ - 1), IS(now(), 5), wait(1), IS(now(), 6);
	set(0, 0, 0, 0, 0), wait(3 * GB_HZ), cart_clock_out(f, 0), IS(f[0], 0xfd), IS(f[7], 0xff);
	set(0x80, 9, 9, 9, 9), cart_clock_out(f, 0), now(), set(0, 0, 0, 0, 0), now(), cart_clock_in(f, 0);
	for (unsigned r = 0; r < 5; r++)						/* latched, too [9.16] */
		cart_write(0x4000, (uint8_t)(8 + r)), IS(cart_read(0xa000), r < 4 ? 9 : 0x80);

	game(0xfe, 3, 0x8000), huc3_set(3, 125), wait(20 * GB_HZ);
	IS(base_of(77), -(3 * D + 125 * 60 + 20)), IS(base_of(T), T - (3 * D + 125 * 60 + 20));
	from(-(5000 * (int64_t)D + 130), 20), IS(huc3_time(), (5000 - 4096) << 12 | 2);	/* old: the same */
	from(-(3 * D + 1439 * 60 + 59), 20), IS(huc3_time(), 0x359f);
	from(-(3 * D + 600), 20), wait(60u * GB_HZ - 1), IS(huc3_time(), 0x300a), wait(1), IS(huc3_time(), 0x300b);
}

static uint32_t dice(void)
{
	static uint32_t x = 1;

	x ^= x << 13, x ^= x >> 17, x ^= x << 5;
	return x;
}

/* ---------------------------------------------------------------- a second model, and accesses at random */

/* Written from the sheet by somebody else than cart.c, and as simply as can be: each register as it was written last,
 * and all rules at the moment of a look.  The camera, MBC6, MBC7 and HuC3 are not in it */
static struct {
	uint32_t banks, ram;					/* of 16 KiB; bytes */
	uint8_t gate, low, high, mode, clock, was_open;		/* as written; MBC5: high is 3000 */
	uint8_t bank;						/* of RAM: MBC3, MBC5, HuC1 */
	uint8_t outer;						/* Wisdom Tree, M161 */
	uint8_t r[4], first[4];					/* MMM01: as the program has it now */
	int s, m, h, d, halt, carry, part;
	uint8_t latched[5], memory[SRAM_MOST];
} M;

static unsigned mid(unsigned upper)	/* MMM01 [13.9, 13.10] */
{
	const unsigned low = M.r[2] & 3, mask = M.first[0] >> 4 & 3;

	return !(M.r[3] & 0x40) ? M.r[1] >> 5 & 3 : upper || M.mode ? low : low & mask;
}
static uint8_t model_rom(uint16_t a)
{
	const unsigned upper = a >= 0x4000;
	unsigned b = upper;

	switch (cart.board) {
	case BOARD_MBC1: case BOARD_MBC1M: {
		const unsigned k = cart.board == BOARD_MBC1 ? 32 : 16;

		b = (upper || M.mode & 1 ? (M.high & 3) * k : 0) + (upper ? (M.low & 31 ? M.low & 31 : 1) % k : 0);
		break;
	}
	case BOARD_MBC2: b = !upper ? 0 : M.low & 15 ? M.low & 15 : 1; break;
	case BOARD_MBC3: b = !upper ? 0 : M.low & 127 ? M.low & 127 : 1; break;
	case BOARD_MBC30: case BOARD_HUC1: b = !upper ? 0 : M.low ? M.low : 1; break;
	case BOARD_MBC5: case BOARD_RUMBLE: b = upper ? (M.high & 1) * 256u + M.low : 0; break;
	case BOARD_WISDOM: case BOARD_M161: b = M.outer * 2u + upper; break;
	case BOARD_MMM01: {
		const unsigned mask = M.r[3] >> 1 & 0x1e, low = M.r[1] & 31;

		if (!(M.first[0] & 0x40))
			b = M.banks - 2 + upper;
		else
			b = (M.r[2] >> 4 & 3) * 128 + mid(upper) * 32 +
				(upper ? low + ((low & ~mask) == 0) : low & mask);
		break;
	}
	default: break;
	}
	return room[b % M.banks * 0x4000 + (a & 0x3fff)];
}
static uint8_t *model_ram(uint16_t a)
{
	int on = (M.gate & 15) == 10;
	unsigned b = M.bank & 15;

	switch (cart.board) {
	case BOARD_NONE: on = 1, b = 0; break;
	case BOARD_MBC1: case BOARD_MBC1M: b = M.mode & 1 ? M.high & 3 : 0; break;
	case BOARD_MBC2: b = 0, a &= 0xa1ff; break;
	case BOARD_MBC3: case BOARD_MBC30: on &= b < 8; break;
	case BOARD_RUMBLE: b &= 7;	/* fall through */
	case BOARD_MBC5: on = M.gate == 10; break;
	case BOARD_HUC1: on = M.gate != 14; break;
	case BOARD_MMM01:
		b = (M.r[2] >> 2 & 3) * 4;
		b += M.r[3] & 0x40 ? M.r[1] >> 5 & 3 : M.mode ? M.r[2] & 3 : M.r[2] & 3 & M.first[0] >> 4;
		break;
	default: on = 0; break;
	}
	return on && M.ram ? &M.memory[(b * 0x2000 + (a & 0x1fff)) % M.ram] : NULL;
}
static uint8_t model_read(uint16_t a)
{
	const uint8_t *p;

	if (a < 0x8000)
		return model_rom(a);
	p = model_ram(a);
	if (cart.board == BOARD_MBC2)
		return p ? *p | 0xf0 : 0xff;
	if (p)
		return *p;
	if (cart.board == BOARD_HUC1 && M.gate == 14)
		return 0xc0;
	if (M.clock && (M.gate & 15) == 10 && (M.bank & 15) > 7 && (M.bank & 15) < 13)
		return M.latched[(M.bank & 15) - 8];
	return 0xff;
}
/* a value of MMM01 goes in, but for the bits that the menu keeps or has masked [13.7, 13.8] */
static void model_mmm01(unsigned r, uint8_t v)
{
	const int menu = !(M.first[0] & 0x40);
	const unsigned masked = r == 1 ? M.r[3] >> 1 & 0x1e : r == 2 ? M.first[0] >> 4 & 3 : 0;
	const unsigned open = menu ? 0x7f : r == 1 ? 31 : r == 2 ? 3 : 0;
	const unsigned change = open & ~masked;

	if (r == 0)
		M.gate = v;
	if (r == 3 && !(M.r[2] & 0x40))
		M.mode = v & 1;
	v = (uint8_t)((M.r[r] & ~change) | (v & change));
	if (r == 2)
		v |= M.r[2] & 0x40;
	M.r[r] = v;
	if (r == 0)
		M.first[0] = v;
}
static void model_write(uint16_t a, uint8_t v)
{
	uint8_t *p;

	if (a >= 0x8000) {
		const unsigned r = M.bank & 15;

		if ((p = model_ram(a)))
			*p = v;
		else if (M.clock && (M.gate & 15) == 10)
			switch (r) {
			case 8: M.s = v & 63, M.part = 0; break;
			case 9: M.m = v & 63; break;
			case 10: M.h = v & 31; break;
			case 11: M.d = (M.d & 256) | v; break;
			case 12: M.d = (M.d & 255) | (v & 1) << 8, M.halt = v >> 6 & 1, M.carry = v >> 7; break;
			default: break;
			}
		return;
	}
	switch (cart.board) {
	case BOARD_MBC2:
		if (a < 0x4000)
			*(a & 0x100 ? &M.low : &M.gate) = v;
		break;
	case BOARD_WISDOM: M.outer = a & 0xff; break;
	case BOARD_M161:
		if (!M.was_open)
			M.outer = v & 7;
		M.was_open = 1;
		break;
	case BOARD_MMM01: model_mmm01(a >> 13, v); break;
	case BOARD_MBC5: case BOARD_RUMBLE:
		*(a < 0x2000 ? &M.gate : a < 0x3000 ? &M.low : a < 0x4000 ? &M.high : a < 0x6000 ? &M.bank :
			&M.mode) = v;
		break;
	default:
		if (a >= 0x6000 && M.clock && v & 1 && !(M.mode & 1)) {
			M.latched[0] = (uint8_t)M.s, M.latched[1] = (uint8_t)M.m, M.latched[2] = (uint8_t)M.h;
			M.latched[3] = (uint8_t)M.d, M.latched[4] = (uint8_t)(M.d >> 8 | M.halt << 6 | M.carry << 7);
		}
		*(a < 0x2000 ? &M.gate : a < 0x4000 ? &M.low : a < 0x6000 ? &M.high : &M.mode) = v;
		M.bank = M.high;
		break;
	}
}
static void model_wait(uint32_t clocks)				/* [9.17 to 9.19] */
{
	if (!M.clock || M.halt)
		return;
	for (; clocks >= (uint32_t)(GB_HZ - M.part); clocks -= (uint32_t)(GB_HZ - M.part), M.part = 0) {
		const int s = M.s, m = M.m, h = M.h;

		M.s = s == 59 ? 0 : (s + 1) % 64;
		if (s == 59)
			M.m = m == 59 ? 0 : (m + 1) % 64;
		if (s == 59 && m == 59)
			M.h = h == 23 ? 0 : (h + 1) % 32;
		if (s == 59 && m == 59 && h == 23 && ++M.d == 512)
			M.d = 0, M.carry = 1;
	}
	M.part += (int)clocks;
}

/* where all 4 KiB lie, for reading and for writing */
static void places(const uint8_t *p[12])
{
	for (unsigned i = 0; i < 8; i++)
		p[i] = cart_plain((uint16_t)(i << 12));
	for (unsigned i = 0; i < 2; i++) {
		p[8 + i] = cart_plain((uint16_t)(0xa000 + 0x1000 * i));
		p[10 + i] = cart_plain_ram((uint16_t)(0xa000 + 0x1000 * i));
	}
}
/* a write to 0000-7FFF: has it moved anything that cart_moves() does not name?  Are the pieces whole? */
static void moves(uint16_t a, uint8_t v)
{
	const uint8_t *was[12], *is_now[12];
	unsigned named;

	places(was), cart_write(a, v), places(is_now), named = cart_moves(a);
	for (unsigned i = 0; i < 12; i++) {
		const unsigned first = i < 8 ? i & 4 : i & 10;

		looks++;
		if (was[i] != is_now[i] && !(named & (i < 4 ? CART_LOW : i < 8 ? CART_HIGH : CART_RAM)))
			IS(a << 4 | i, -7);
		if (named & CART_PIECES)
			continue;
		if (is_now[i] != (is_now[first] ? is_now[first] + 0x1000 * (i - first) : NULL))
			IS(a << 4 | i, -8);
	}
}

static void at_random(void)
{
	static const uint32_t rams[6] = { 0x2000, 0x2000, 0x2000, 0x8000, 0x20000, 0x10000 };
	static const uint8_t edges[] = { 59, 23, 255, 58, 1, 63, 31, 0x81, 0xc1, 0x40 };
	static const struct { uint8_t type, board; uint32_t most, ram; } t[] = {	/* most: bytes of program */
		{ 9, BOARD_NONE, 0x8000, 0x2000 }, { 3, BOARD_MBC1, 0x200000, 0x8000 }, { 3, BOARD_MBC1M, 0, 0x8000 },
		{ 6, BOARD_MBC2, 0x40000, 0x200 }, { 0x10, BOARD_MBC3, 0x200000, 0x8000 },
		{ 0x13, BOARD_MBC3, 0x200000, 0x8000 }, { 0x10, BOARD_MBC30, 0x400000, 0x10000 },
		{ 0x1b, BOARD_MBC5, 0x800000, 0x20000 }, { 0x1e, BOARD_RUMBLE, 0x800000, 0x10000 },
		{ 0xff, BOARD_HUC1, 0x400000, 0x8000 }, { 0x0d, BOARD_MMM01, 0x800000, 0x20000 },
		{ 0x0d, BOARD_MMM01, 0x800000, 0x20000 }, { 0, BOARD_WISDOM, 0x800000, 0 },
		{ 0, BOARD_M161, 0x40000, 0 },
	};
	static gb_t kept;

	for (unsigned i = 0; i < 4 * sizeof(t) / sizeof(*t); i++) {
		const unsigned k = i % (sizeof(t) / sizeof(*t));
		const unsigned code = t[k].board == BOARD_MBC3 ? dice() % 4 : 2 + dice() % 4;
		uint32_t size = t[k].most >> dice() % 4, n;

		if (t[k].board == BOARD_MBC1M || (t[k].board == BOARD_MBC1 && size == 0x100000))
			size = t[k].board == BOARD_MBC1M ? 0x100000 : 0x80000;
		if (size < 0x10000)
			size = t[k].board == BOARD_NONE ? 0x8000 : 0x10000;
		if (t[k].board == BOARD_M161)
			size = 0x40000;
		for (n = 0; n < size; n++)
			file[n] = (uint8_t)(n >> 14 ^ n * 7 ^ n >> 9);
		head(file, "GAME", t[k].board == BOARD_MMM01 ? 1 : t[k].type, code, 0);
		if (t[k].board == BOARD_MBC1M)
			head(file + 0x40000, "GAME", 1, 0, 0);
		if (t[k].board == BOARD_MMM01)
			head(file + size - 0x8000, "MENU", 0x0d, code, 0);
		if (t[k].board == BOARD_M161)
			head(file + 0x8000, "TETRIS", 0, 0, 0), head(file + 0x10000, "TENNIS", 0, 0, 0);
		put_in(size);
		IS(cart.board, t[k].board == BOARD_MBC30 && code < 4 && size <= 0x200000 ? BOARD_MBC3 : t[k].board);
		memset(&M, 0, sizeof(M));
		memset(M.memory, 0xff, sizeof(M.memory));
		M.banks = size / 0x4000;
		M.ram = cart.board == BOARD_MBC3 ? 0x8000 : t[k].ram;
		M.ram = cart.board != BOARD_MBC2 && rams[code] < M.ram ? rams[code] : M.ram;
		M.low = 1;
		M.clock = t[k].type == 0x10;

		for (unsigned step = 0; step < 6000; step++) {
			uint16_t a = dice() % 5 < 3 ? dice() % 0x8000 : 0xa000 + dice() % 0x2000;
			uint8_t v = dice() % 3 ? (uint8_t)dice() : 10;

			if (cart.board == BOARD_MMM01 && a < 0x2000 && dice() % 16)
				v &= 0xbf;			/* so that the menu has time to write something */
			if (M.clock && dice() % 2) {
				const unsigned what = dice() % 4;

				if (what < 2)
					a = what ? 0x4000 : 0x6000, v = what ? 8 + dice() % 5 : dice() % 2;
				else
					v = edges[dice() % sizeof(edges)];
			}
			if (dice() % 64 == 0) {			/* a state, something else, and the state again */
				memcpy(&kept, &gb, sizeof(gb));
				for (n = 0; n < 20; n++) {
					cart_write(dice() % 0x8000, (uint8_t)dice());
					cart_write(0xa000 + dice() % 0x2000, (uint8_t)dice());
				}
				memcpy(&gb, &kept, sizeof(gb));
			}
			if (a < 0x8000)
				moves(a, v);
			else
				cart_write(a, v);
			model_write(a, v);
			if (M.clock) {
				n = dice() % 3 ? GB_HZ : dice() % 64 ? 70u * GB_HZ : 700u * GB_HZ, n = dice() % n;
				gb.clock += n, model_wait(n);
				if (dice() % 2)
					cart_run();
			}
			for (n = 0; n < 6; n++) {
				a = n < 3 ? dice() % 0x8000 : 0xa000 + dice() % 0x2000;
				looks++;
				if (cart_read(a) != model_read(a))
					IS(cart_read(a) << 16 | a, model_read(a) << 16 | a);
			}
		}
		for (n = 0; n < M.ram; n++)				/* and the file [21.2] */
			if (gb.sram[n] != (cart.board == BOARD_MBC2 ? M.memory[n] | 0xf0 : M.memory[n]))
				IS(n, -1);
	}
}

/* ---------------------------------------------------------------- the plain places, for every board */

static void plain(void)
{
	static const uint8_t kinds[] = {
		0x00, 0x09, 0x03, 0x06, 0x0d, 0x10, 0x13, 0x1b, 0x1e, 0x20, 0x22, 0xfc, 0xfe, 0xff
	};
	static board_t before;

	for (unsigned k = 0; k < sizeof(kinds) * 4; k++) {
		game(kinds[k / 4], k & 1 ? 3 : 4, k & 2 ? 0x80000 : 0x20000);
		for (uint32_t i = 0; i < cart.size; i++)
			room[i] = (uint8_t)(i >> 12 ^ i >> 4 ^ i);
		for (unsigned n = 0; n < 3000; n++) {
			const uint16_t w = dice() % 3 ? dice() % 0x8000 : 0xa000 + dice() % 0x2000;

			if (k & 1 && n % 50 == 0) {		/* a state with any bytes: no way out of the tables */
				for (unsigned i = 0; i < sizeof(B); i++)
					((uint8_t *)&B)[i] = (uint8_t)dice();
				B.at = gb.clock;
			}
			if (w < 0x8000)
				moves(w, dice() % 2 ? 10 : (uint8_t)dice());
			else
				cart_write(w, dice() % 2 ? 10 : (uint8_t)dice());
			gb.clock += dice() % 2 ? 4 : 100000;
			for (unsigned i = 0; i < 16; i++) {
				const uint16_t a = (uint16_t)(i << 12 | dice() % 0x1000);
				const uint8_t *p, *q;
				uint8_t v, old;

				if (i >= 8 && i != 10 && i != 11)
					continue;
				p = cart_plain(a & 0xf000);
				before = B;
				v = cart_read(a);
				looks++;
				if (i < 8 ? p && (p < cart.rom || p + 0x1000 > cart.rom + cart.size) :
				    p && (p < gb.sram || p + 0x1000 > gb.sram + (chip > 0x1000 ? chip : 0)))
					IS(i, -1);
				if (p && v != p[a & 0xfff])
					IS(v, p[a & 0xfff]);
				if (cart_plain(a) != (p ? p + (a & 0xfff) : p))
					IS(a, 0);	/* each address has its place, and reading changes none */
				if (i < 8) {
					if (!p && cart.board != BOARD_MBC6)
						IS(i, -2);
					continue;
				}
				q = cart_plain_ram(a & 0xf000);
				if (q && q != p)
					IS(i, -3);			/* what can be written can be read there */
				if (!p)
					continue;
				old = p[a & 0xfff];
				cart_write(a, (uint8_t)~old);
				if (q && p[a & 0xfff] != (uint8_t)~old)
					IS(i, -4);
				if (!q && !cart.clock && p[a & 0xfff] != old)
					IS(i, -5);
				if (q && memcmp(&before, &B, sizeof(B)))
					IS(i, -6);			/* and such a write is nothing but a write */
			}
			if (n % 100 == 0)
				cart_run();
		}
	}
}

int main(void)
{
	sizes();
	copier();
	boards();
	titles();
	hidden();
	gbx();
	mbc1();
	mbc1m();
	mbc2();
	mbc3();
	mbc5();
	one_chip();
	huc1();
	mmm01();
	mbc6();
	mbc7();
	huc3();
	camera();
	clocks();
	changes();
	clock_file();
	at_random();
	plain();
	printf("cart: %lu looks, %lu wrong\n", looks, wrong);
	return wrong != 0;
}
