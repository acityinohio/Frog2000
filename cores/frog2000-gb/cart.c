/* SPDX-License-Identifier: MIT
 *
 * cart.c: the cartridge: which board a file is for, its banks of program and RAM, the clocks of MBC3 and HuC3, and what
 * else sits on a board.  For both versions of the core.
 *
 * gb.board holds the registers as the game wrote them, and from these the place of a byte is worked out at each access
 * (rom_at(), ram_at()).  So nothing has to be made anew when a state is loaded, and no state can lead outside of a
 * table: every bank is cut to what is there.
 *
 * Numbers in brackets are of facts/cartridges.md.  No source of an emulator was read for it.
 *
 * ---- The save file
 *
 * It goes on from the core before this one, and back.  What that core keeps was found by running it as it is, with
 * small cartridges of our own, and looking at the memory that it offers:
 * - RAM from bank 0 on, as here.  New memory is FF.
 * - Its size is by 0149 alone: 8 KiB for 1 and 2, 32 KiB for 3, 128 KiB for 4 and everything above.  So for code 05 it
 *   keeps 128 KiB, though the chip has 64, and we do, too: with a clock behind it the player only takes a file whose
 *   size is exactly right.
 * - MBC2: 8 KiB, and it keeps whole bytes where the game wrote them, A000-A1FF.  We read only the lower half of these,
 *   and write the upper one as 1, as a console would read it [7.6].
 *
 * The clock: eight bytes behind the RAM, a number with sign, low byte first, which is called the base here:
 *
 *     seconds of the cartridge's clock = seconds of the host's clock - base
 *
 * That core writes the base when the game writes a clock register.  It cannot say that the clock is halted, or 63
 * seconds: after loading the clock runs, and shows the sum of all registers in seconds.  If the difference is 511 days
 * or more, it sets the carry and takes 511 days away until less are left.  (So it has no day 511.  The real clock has,
 * and ours.)  A carry of ours is written as 2 * 511 days more: then it is the carry for that core, too, with the right
 * day, and is no day 511.  All eight bytes count: there is no room for anything else of ours.  And a base that lies in
 * the future makes that core hang, for good.
 *
 * The console has no clock: its time() begins with 0 whenever it is switched on.  So the base of a game that set its
 * clock to 0 two minutes after power on is 120, and if the game is started sooner the next time, that core hangs; if
 * not, its clock is back where it was set.
 * We write the base for a host's clock of 0: minus the seconds of the cartridge's clock.  It is never in the future,
 * and both cores go on from where the clock stood when the game was last saved, as if the time in between had not been
 * (the old one adds the seconds since power on).  A base that the old core wrote is read in the same way.  If it is
 * above 0, nobody knows how far that clock was, and it begins with 0.
 * On a computer with a real clock (after July 1978) the base is the true one, in both directions.
 */
#include <string.h>
#include "gb.h"

enum {
	BOARD_NONE, BOARD_MBC1, BOARD_MBC1M, BOARD_MBC2, BOARD_MBC3, BOARD_MBC30, BOARD_MBC5, BOARD_RUMBLE, BOARD_HUC1,
	BOARD_HUC3, BOARD_MMM01, BOARD_MBC7, BOARD_CAMERA, BOARD_MBC6, BOARD_WISDOM, BOARD_M161, BOARD_NOT_BUILT
};

cart_t cart;
uint8_t cart_changed;
static uint32_t chip;			/* bytes of RAM on the board, a power of two; 0: none.  sram_size: the file */

#define B gb.board

/* ---------------------------------------------------------------- the file */

#define KIB 1024u
enum { HEAD = 0x150, RAM = 1, BATTERY = 2, CLOCK = 4 };

static int has_logo(const uint8_t *p)	/* p: the begin of a program.  The logo [2.2] */
{
	static const uint8_t logo[48] = {
		0xce, 0xed, 0x66, 0x66, 0xcc, 0x0d, 0x00, 0x0b, 0x03, 0x73, 0x00, 0x83, 0x00, 0x0c, 0x00, 0x0d,
		0x00, 0x08, 0x11, 0x1f, 0x88, 0x89, 0x00, 0x0e, 0xdc, 0xcc, 0x6e, 0xe6, 0xdd, 0xdd, 0xd9, 0x99,
		0xbb, 0xbb, 0x67, 0x63, 0x6e, 0x0e, 0xec, 0xcc, 0xdd, 0xdc, 0x99, 0x9f, 0xbb, 0xb9, 0x33, 0x3e
	};

	return !memcmp(p + 0x104, logo, sizeof(logo));
}

/* the type byte 0147 [2.A] */
static const struct { uint8_t type, board, has; } types[] = {
	{ 0x00, BOARD_NONE, 0 }, { 0x08, BOARD_NONE, RAM }, { 0x09, BOARD_NONE, RAM | BATTERY },
	{ 0x01, BOARD_MBC1, 0 }, { 0x02, BOARD_MBC1, RAM }, { 0x03, BOARD_MBC1, RAM | BATTERY },
	{ 0x05, BOARD_MBC2, RAM }, { 0x06, BOARD_MBC2, RAM | BATTERY },
	{ 0x0b, BOARD_MMM01, 0 }, { 0x0c, BOARD_MMM01, RAM }, { 0x0d, BOARD_MMM01, RAM | BATTERY },
	{ 0x0f, BOARD_MBC3, BATTERY | CLOCK }, { 0x10, BOARD_MBC3, RAM | BATTERY | CLOCK },
	{ 0x11, BOARD_MBC3, 0 }, { 0x12, BOARD_MBC3, RAM }, { 0x13, BOARD_MBC3, RAM | BATTERY },
	{ 0x19, BOARD_MBC5, 0 }, { 0x1a, BOARD_MBC5, RAM }, { 0x1b, BOARD_MBC5, RAM | BATTERY },
	{ 0x1c, BOARD_RUMBLE, 0 }, { 0x1d, BOARD_RUMBLE, RAM }, { 0x1e, BOARD_RUMBLE, RAM | BATTERY },
	{ 0x20, BOARD_MBC6, RAM | BATTERY }, { 0x22, BOARD_MBC7, RAM | BATTERY }, { 0xfc, BOARD_CAMERA, RAM | BATTERY },
	{ 0xfd, BOARD_NOT_BUILT, 0 }, { 0xfe, BOARD_HUC3, RAM | BATTERY | CLOCK }, { 0xff, BOARD_HUC1, RAM | BATTERY },
};
/* the names in a GBX block [1.6].  Others get what the type byte says */
static const struct { char name[5]; uint8_t board; } names[] = {
	{ "ROM", BOARD_NONE }, { "MBC1", BOARD_MBC1 }, { "MB1M", BOARD_MBC1M }, { "MBC2", BOARD_MBC2 },
	{ "MBC3", BOARD_MBC3 }, { "MBC5", BOARD_MBC5 }, { "MBC6", BOARD_MBC6 }, { "MBC7", BOARD_MBC7 },
	{ "MMM1", BOARD_MMM01 }, { "CAMR", BOARD_CAMERA }, { "HUC1", BOARD_HUC1 }, { "HUC3", BOARD_HUC3 },
	{ "WISD", BOARD_WISDOM }, { "M161", BOARD_M161 }, { "TAM5", BOARD_NOT_BUILT },
};

static uint32_t big(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)(p[1] << 16 | p[2] << 8 | p[3]); }

/* Mani 4 in 1, the only M161.  None of us has seen its head [20.4]: we look for 256 KiB, and behind the menu for two of
 * its four games with heads of their own, each in 32 KiB.  Other collections of this kind are run as Wisdom Tree */
static int is_m161(void)
{
	unsigned found = 0;

	if (cart.size != 256 * KIB)
		return 0;
	for (const uint8_t *p = cart.rom + 32 * KIB; p < cart.rom + cart.size; p += 32 * KIB)
		if (has_logo(p))
			found |= !memcmp(p + 0x134, "TETRIS", 6) ? 1 : !memcmp(p + 0x134, "TENNIS", 6) ? 2 : 0;
	return found == 3;
}

const char *cart_load(const uint8_t *file, uint32_t size, uint8_t *room)
{
	static const uint32_t rams[6] = { 0, 8 * KIB, 8 * KIB, 32 * KIB, 128 * KIB, 64 * KIB };	/* 0149 [2.11, 2.12] */
	const uint8_t *gbx = NULL, *head = room;
	unsigned has = 0, board = BOARD_NONE, code, type;
	int known = 0, named = 0;
	uint32_t most = 128 * KIB;

	memset(&cart, 0, sizeof(cart));
	chip = 0;
	if (size >= HEAD + 64 && !memcmp(file + size - 4, "GBX!", 4)) {
		size -= 64;
		gbx = file + size;
		if (big(gbx + 8) >= HEAD && big(gbx + 8) < size)
			size = big(gbx + 8);
	}
	if (size % (16 * KIB) == 512 && size >= 512 + HEAD && !has_logo(file) && has_logo(file + 512)) {
		file += 512;				/* the head of a copier [1.5] */
		size -= 512;
	}
	if (size < HEAD)
		return "The file is too short: there is no game in it.";
	if (size > 8192 * KIB)
		return "The file is larger than any Game Boy cartridge.";

	for (cart.size = 32 * KIB; cart.size < size; cart.size *= 2)	/* [1.2, 1.3] */
		;
	cart.mask = cart.size - 1;
	cart.rom = room;
	memcpy(room, file, size);
	memset(room + size, 0xff, cart.size - size);

	/* MMM01: the head that counts is the one of the menu, in the last 32 KiB [13.18, 20.3] */
	if (cart.size > 32 * KIB) {
		uint8_t *last = room + cart.size - 32 * KIB;

		if (has_logo(last) && last[0x147] >= 0x0b && last[0x147] <= 0x0d)
			head = last;
		else if (room[0x147] >= 0x0b && room[0x147] <= 0x0d && !has_logo(last)) {
			/* the menu stands in front: the first 32 KiB are taken for the last */
			memmove(room, room + 32 * KIB, cart.size - 32 * KIB);
			memcpy(last, file, 32 * KIB);
			head = last;
		}
	}

	type = head[0x147];
	code = head[0x149];
	for (unsigned i = 0; i < sizeof(types) / sizeof(*types); i++)
		if (types[i].type == type) {
			board = types[i].board;
			has = types[i].has;
			known = 1;
		}
	if (!known) {						/* [20.5] */
		board = cart.size <= 32 * KIB ? BOARD_NONE : cart.size > 2048 * KIB || head[0x143] & 0x80 ? BOARD_MBC5 :
			BOARD_MBC1;
		has = code ? RAM | BATTERY : 0;
	}
	for (unsigned i = 0; gbx && i < sizeof(names) / sizeof(*names); i++)
		if (!memcmp(gbx, names[i].name, 4)) {
			const uint32_t n = big(gbx + 12);

			named = 1;
			board = names[i].board == BOARD_MBC5 && gbx[5] ? BOARD_RUMBLE : names[i].board;
			has = (n ? RAM : 0) | (gbx[4] ? BATTERY : 0) | (gbx[6] ? CLOCK : 0);
			code = !n ? 0 : n <= rams[2] ? 2 : n <= rams[3] ? 3 : n <= rams[5] ? 5 : 4;
		}
	if (!named) {						/* boards that the type byte does not tell [20.3] */
		if (board == BOARD_MBC1 && cart.size == 1024 * KIB && memcmp(room, room + 256 * KIB, 256 * KIB) &&
		    (has_logo(room + 256 * KIB) || (has_logo(room + 512 * KIB) && has_logo(room + 768 * KIB))))
			board = BOARD_MBC1M;			/* [6.6, 6.8] */
		if (board != BOARD_MBC1 && board != BOARD_MMM01 && is_m161())
			board = BOARD_M161;
		/* [19.4, 19.5].  The title and a board that we know: somebody changed the game for that one */
		else if (cart.size > 32 * KIB && (type == 0 || (type == 0xc0 && head[0x14a] == 0xd1) ||
		    (!known && !memcmp(head + 0x134, "WISDOM", 6) && !memcmp(head + 0x13b, "TREE", 4))))
			board = BOARD_WISDOM;
	}
	if (board == BOARD_NOT_BUILT)
		return "This cartridge (Bandai TAMA5) is not supported.";
	/* more than an MBC3 reaches [8.9].  128 KB of RAM: an MBC30 has such a chip, and uses half of it [8.8] */
	if (board == BOARD_MBC3 && (cart.size > 2048 * KIB || code == 5 || code == 4))
		board = BOARD_MBC30;

	/* RAM: what is on the board, cut to what the board can reach [2.12, 2.18] */
	chip = code > 5 ? rams[3] : code ? rams[code] : has & RAM ? 8 * KIB : 0;
	switch (board) {
	case BOARD_NONE: most = 8 * KIB; break;
	case BOARD_MBC1: case BOARD_MBC1M: case BOARD_MBC3: case BOARD_HUC1: most = 32 * KIB; break;
	case BOARD_MBC30: case BOARD_RUMBLE: most = 64 * KIB; break;
	case BOARD_MBC2: chip = 512; break;
	case BOARD_MBC6: chip = 32 * KIB; break;
	case BOARD_MBC7: chip = 256; has |= BATTERY; break;	/* an EEPROM keeps itself [12.20, 12.21] */
	case BOARD_CAMERA: chip = 128 * KIB; break;
	case BOARD_WISDOM: case BOARD_M161: chip = 0; break;
	default: break;
	}
	if (chip > most)
		chip = most;
	cart.sram_size = chip;
	if (has & BATTERY && chip && board != BOARD_MMM01 && board != BOARD_MBC6 && board != BOARD_MBC7 &&
	    board != BOARD_CAMERA)		/* these are new.  For all others: the size that the core before had */
		cart.sram_size = code > 3 ? 128 * KIB : code == 3 ? 32 * KIB : 8 * KIB;
	cart.battery = (has & BATTERY) != 0;
	cart.clock = has & CLOCK && (board == BOARD_MBC3 || board == BOARD_MBC30 || board == BOARD_HUC3);
	cart.cgb = head[0x143] >> 7;				/* [2.7] */
	cart.board = (uint8_t)board;
	memcpy(cart.title, head + 0x134, 16);			/* [2.4] */
	if (cart.title[15] & 0x80)
		cart.title[15] = 0;
	return NULL;
}

/* ---------------------------------------------------------------- where the program lies */

static unsigned not_0(unsigned bank) { return bank ? bank : 1; }

/* MMM01 [13.9, 13.10]: low: bits 0-4 of the bank, mid: 5-6, high: 7-8.  A mask has the bits of low, or of the bank of
 * RAM, that belong to the menu.  swap ("multiplex"): mid and the bank of RAM have changed places */
static unsigned mmm01_bank(unsigned upper)
{
	const unsigned mask = B.mmm01.rom_mask, low = B.rom & 31, ram = B.ram & 3;
	const unsigned mid = !B.mmm01.swap ? B.rom >> 5 & 3 : upper || B.mode ? ram : ram & B.mmm01.ram_mask;

	if (!B.mmm01.mapped)
		return ~1u | upper;			/* the last 32 KiB [13.1] */
	return (B.rom & 0x180) | mid << 5 | (!upper ? low & mask : low | !(low & ~mask));
}

/* the byte at a (0000-7FFF) in cart.rom */
static uint32_t rom_at(uint16_t a)
{
	const unsigned upper = a >> 14;			/* 1: 4000-7FFF */
	unsigned bank = upper ? B.rom : 0;

	switch (cart.board) {
	case BOARD_MBC1:				/* [5.6] */
		bank = upper ? (unsigned)B.ram << 5 | not_0(bank) : B.mode ? (unsigned)B.ram << 5 : 0;
		break;
	case BOARD_MBC1M:				/* bit 4 is not connected, but the chip sees it [6.2, 6.3] */
		bank = upper ? (unsigned)B.ram << 4 | (not_0(bank) & 15) : B.mode ? (unsigned)B.ram << 4 : 0;
		break;
	case BOARD_MBC2: case BOARD_MBC3: case BOARD_MBC30: case BOARD_HUC1:
		bank = upper ? not_0(bank) : 0;
		break;
	case BOARD_MMM01:
		bank = mmm01_bank(upper);
		break;
	case BOARD_WISDOM: case BOARD_M161:		/* 32 KiB at once [14.2, 19.1] */
		bank = (unsigned)B.rom << 1 | upper;
		break;
	case BOARD_MBC6:				/* two windows of 8 KiB [11.1] */
		if (upper)
			return ((uint32_t)B.mbc6.bank[a >> 13 & 1] << 13 | (a & 0x1fff)) & cart.mask;
		break;
	case BOARD_NONE:
		bank = upper;
		break;
	default:					/* MBC5, MBC7, HuC3, camera: bank 0 is bank 0 */
		break;
	}
	return ((uint32_t)bank << 14 | (a & 0x3fff)) & cart.mask;	/* what is not there repeats [3.12] */
}

/* ---------------------------------------------------------------- the camera [17]: without eyes */

/* Is a picture that it takes ready?  Then it goes to the RAM: bars in the four greys, 16 x 16 tiles [17.11, 17.13] */
static int camera_works(void)
{
	if (!(B.camera.reg[0] & 1))
		return 0;
	if (!gb_past(gb.clock, B.camera.end))
		return 1;
	B.camera.reg[0] &= 0xfe;
	B.camera.left = 0;
	for (unsigned i = 0; i < 16 * 16 * 16; i++) {
		const unsigned grey = i >> 6 & 3;

		gb.sram[i] = grey >> (i & 1) & 1 ? 0xff : 0;
	}
	return 0;
}

static void camera_write(uint16_t a, uint8_t v)
{
	const unsigned r = a & 0x7f;
	const uint8_t *reg = B.camera.reg;
	const int works = camera_works();

	if (r >= 4)
		return;					/* nobody can see them, and our picture does not need them */
	if (r) {
		B.camera.reg[r] = v;
		return;
	}
	B.camera.reg[0] = v & 7;
	if (works && !(v & 1))				/* stopped; the next one goes on from there [17.7] */
		B.camera.left = B.camera.end - gb.clock;
	if (!works && v & 1) {				/* [17.9] */
		if (!B.camera.left)
			B.camera.left = (32446 + (reg[1] & 0x80 ? 0 : 512) + 16u * (reg[2] << 8 | reg[3])) * gb_dots();
		B.camera.end = gb.clock + B.camera.left;
	}
}

/* ---------------------------------------------------------------- where RAM lies */

/* the byte of gb.sram at a (A000-BFFF), if RAM answers there now, and for a write if it can be written; else NULL */
static uint8_t *ram_at(uint16_t a, int write)
{
	unsigned bank = B.ram;				/* of 8 KiB */

	if (!chip)
		return NULL;
	switch (cart.board) {
	case BOARD_NONE:				/* always on [4.3] */
		bank = 0;
		break;
	case BOARD_MBC1: case BOARD_MBC1M:		/* [5.6] */
		if (!B.on)
			return NULL;
		bank = B.mode ? bank : 0;
		break;
	case BOARD_MBC2:
		if (!B.on)
			return NULL;
		bank = 0;
		break;
	case BOARD_MBC3: case BOARD_MBC30:		/* 08 and up: the clock, or nothing */
		if (!B.on || bank >= 8)
			return NULL;
		break;
	case BOARD_MBC5: case BOARD_RUMBLE:
		if (!B.on)
			return NULL;
		break;
	case BOARD_HUC1:				/* never off [15.1] */
		if (B.on == 0x0e)
			return NULL;
		break;
	case BOARD_HUC3:				/* 0: to be read only [16.1] */
		if (B.on != 10 && (B.on || write))
			return NULL;
		break;
	case BOARD_MMM01: {				/* [13.9, 13.10] */
		const unsigned low = B.mmm01.swap ? B.rom >> 5 & 3u : B.mode ? B.ram & 3u : B.ram & B.mmm01.ram_mask;

		if (!B.on)
			return NULL;
		bank = (B.ram & 12) | low;
		break;
	}
	case BOARD_CAMERA:				/* "on" is for writes alone [17.1, 17.3, 17.6] */
		if (bank & 16 || (write && !B.on) || camera_works())
			return NULL;
		break;
	case BOARD_MBC6:				/* two windows of 4 KiB [11.1] */
		if (!B.on)
			return NULL;
		return &gb.sram[((uint32_t)B.mbc6.ram[a >> 12 & 1] << 12 | (a & 0xfff)) & (chip - 1)];
	default:
		return NULL;
	}
	return &gb.sram[((uint32_t)bank << 13 | (a & 0x1fff)) & (chip - 1)];	/* [3.11, 7.6] */
}

const uint8_t *cart_plain(uint16_t a)
{
	if (a >= 0x8000)
		return cart.board == BOARD_MBC2 ? NULL : ram_at(a, 0);
	if (cart.board == BOARD_MBC6 && a >= 0x4000 && B.mbc6.flash[a >> 13 & 1])
		return NULL;				/* there is no flash memory here [11.9] */
	return cart.rom + rom_at(a);
}
uint8_t *cart_plain_ram(uint16_t a)
{
	return cart.board == BOARD_MBC2 || cart.clock ? NULL : ram_at(a, 1);
}

unsigned cart_moves(uint16_t a)
{
	static const uint8_t usual[4] = { CART_RAM, CART_HIGH, CART_RAM, 0 };

	switch (cart.board) {
	case BOARD_NONE:
		return 0;
	case BOARD_MBC1: case BOARD_MBC1M:		/* BANK2 and the mode: all [5.11] */
		return a < 0x4000 ? usual[a >> 13] : CART_LOW | CART_HIGH | CART_RAM;
	case BOARD_MBC2:				/* its RAM is never plain */
		return a < 0x4000 && a & 0x100 ? CART_HIGH : 0;
	case BOARD_MMM01: case BOARD_WISDOM: case BOARD_M161:
		return CART_LOW | CART_HIGH | CART_RAM;
	case BOARD_MBC6:
		return CART_HIGH | CART_RAM | CART_PIECES;
	default:
		return usual[a >> 13 & 3];
	}
}

/* ---------------------------------------------------------------- the clocks */

/* MBC3: a second more.  A counter goes to 0 and moves the next one only from its last right value; from a higher one it
 * goes on, and runs over without the next one noticing [9.17, 9.18] */
static void mbc3_second(uint8_t *t)
{
	t[0] = (t[0] + 1) & 63;
	if (t[0] != 60)
		return;
	t[0] = 0;
	t[1] = (t[1] + 1) & 63;
	if (t[1] != 60)
		return;
	t[1] = 0;
	t[2] = (t[2] + 1) & 31;
	if (t[2] != 24)
		return;
	t[2] = 0;
	if (++t[3])
		return;
	t[4] = t[4] & 1 ? (t[4] & 0x40) | 0x80 : t[4] | 1;	/* 511 days: 0 and the carry, which stays [9.19] */
}
static void huc3_second(void)			/* [16.11, 16.14] */
{
	if (++B.huc3.second < 60)
		return;
	B.huc3.second = 0;
	if (++B.huc3.minute < 24 * 60)
		return;
	B.huc3.minute = 0;
	B.huc3.day = (B.huc3.day + 1) & 0xfff;
}

/* up to gb.clock.  Before every look and every write [9.45] */
static void clock_to_now(void)
{
	const uint32_t past = gb.clock - B.at, part = (B.part & (GB_HZ - 1)) + (past & (GB_HZ - 1));
	unsigned seconds = past / GB_HZ + part / GB_HZ;

	B.at = gb.clock;
	if (cart.board != BOARD_HUC3 && B.mbc3.now[4] & 0x40)
		return;					/* halted: the part of the second stays, too [9.23] */
	B.part = part & (GB_HZ - 1);
	while (seconds--)
		if (cart.board == BOARD_HUC3)
			huc3_second();
		else
			mbc3_second(B.mbc3.now);
}

static void mbc3_write(unsigned r, uint8_t v)
{
	static const uint8_t there[5] = { 0x3f, 0x3f, 0x1f, 0xff, 0xc1 };	/* [9.3] */

	clock_to_now();
	B.mbc3.now[r] = v & there[r];
	if (!r)						/* and only this one [9.21, 9.22] */
		B.part = 0;
	cart_changed = 1;
}

/* what is in place p: minute of the day at 10 to 12 and day at 13 to 15 are the clock itself [16.11] */
static uint8_t huc3_place(unsigned p)
{
	if (p < 0x10 || p > 0x15)
		return B.huc3.place[p];
	clock_to_now();
	return (p < 0x13 ? B.huc3.minute >> 4 * (p - 0x10) : B.huc3.day >> 4 * (p - 0x13)) & 15;
}

/* HuC3: what was written to its command register is done [16.5, 16.9, 16.10] */
static void huc3_do(void)
{
	const unsigned argument = B.huc3.command & 15;
	uint8_t *const place = B.huc3.place, p = B.huc3.pointer;

	switch (B.huc3.command >> 4) {
	case 0: case 1:
		B.huc3.result = huc3_place(p);
		B.huc3.pointer += B.huc3.command >> 4;
		break;
	case 2: case 3:
		if (p < 8 || p >= 0x20)			/* [16.17] */
			place[p] = (uint8_t)argument;
		B.huc3.pointer += B.huc3.command >> 4 & 1;
		break;
	case 4: B.huc3.pointer = (uint8_t)((p & 0xf0) | argument); break;
	case 5: B.huc3.pointer = (uint8_t)((p & 15) | argument << 4); break;
	case 6:
		clock_to_now();
		if (argument == 0)
			for (unsigned i = 0; i < 6; i++)
				place[i] = huc3_place(0x10 + i);
		else if (argument == 1) {
			B.huc3.minute = (uint16_t)(place[0] | place[1] << 4 | place[2] << 8);
			B.huc3.day = (uint16_t)(place[3] | place[4] << 4 | place[5] << 8);
			B.huc3.second = 0;
			B.part = 0;
			cart_changed = 1;
		} else if (argument == 2)
			B.huc3.result = 1;
		break;
	default: break;
	}
}

void cart_run(void)
{
	if (cart.clock) {
		if (gb.cpu.halted == HALT_STOP)		/* gb.clock stands still, the crystal here does not [9.1] */
			B.at -= DOTS_FRAME;
		clock_to_now();
	}
	if (cart.board == BOARD_CAMERA)
		camera_works();
}

/* ---- the save file: see the head of this file */

#define REAL_CLOCK 0x10000000		/* July 1978: a clock that shows less was never set, it counts from power on */
#define DAY 86400u
#define CARRY (2 * 511u)			/* days */

void cart_clock_out(uint8_t file[RTC_BYTES], int64_t now)
{
	const uint8_t *t = B.mbc3.now;
	uint32_t s;
	uint64_t base;

	clock_to_now();
	if (cart.board == BOARD_HUC3)
		s = B.huc3.day * DAY + B.huc3.minute * 60u + B.huc3.second;
	else
		s = (((t[4] & 1u) << 8 | t[3]) + (t[4] & 0x80 ? CARRY : 0)) * DAY + t[2] * 3600u + t[1] * 60u + t[0];
	base = (uint64_t)(now < REAL_CLOCK ? 0 : now) - s;
	for (unsigned i = 0; i < RTC_BYTES; i++)
		file[i] = (uint8_t)(base >> 8 * i);
}

void cart_clock_in(const uint8_t file[RTC_BYTES], int64_t now)
{
	uint64_t base = 0, s;
	uint32_t days, rest;

	for (unsigned i = 0; i < RTC_BYTES; i++)
		base |= (uint64_t)file[i] << 8 * i;
	s = (uint64_t)(now < REAL_CLOCK ? 0 : now) - base;
	if (s >> 63)					/* a base in the future */
		s = 0;
	days = (uint32_t)(s / DAY < 0xffffffffu ? s / DAY : 0xffffffffu);
	rest = (uint32_t)(s % DAY);
	B.at = gb.clock;
	B.part = 0;
	if (cart.board == BOARD_HUC3) {
		B.huc3.day = days & 0xfff;
		B.huc3.minute = (uint16_t)(rest / 60);
		B.huc3.second = rest % 60;
		return;
	}
	B.mbc3.now[0] = rest % 60;
	B.mbc3.now[1] = rest / 60 % 60;
	B.mbc3.now[2] = (uint8_t)(rest / 3600);
	B.mbc3.now[4] = days > 511 ? 0x80 : 0;		/* CARRY, or so much time has gone by */
	if (days >= CARRY)
		days -= CARRY;
	B.mbc3.now[3] = (uint8_t)days;
	B.mbc3.now[4] |= days >> 8 & 1;
	memcpy(B.mbc3.latched, B.mbc3.now, 5);		/* [9.16] */
}

/* ---------------------------------------------------------------- MBC7: a sensor that lies still, and an EEPROM */

static uint16_t word(unsigned n) { return (uint16_t)(gb.sram[n * 2] | gb.sram[n * 2 + 1] << 8); }
static void put_word(unsigned n, unsigned v)
{
	gb.sram[n * 2] = (uint8_t)v;
	gb.sram[n * 2 + 1] = (uint8_t)(v >> 8);
}
enum { WORDS = 128 };			/* 93LC56: the first of the eight bits of the address is not used [12.20] */

/* CLK goes up while CS is high, with this bit at DI [12.12 to 12.16] */
static void eeprom_edge(unsigned bit)
{
	unsigned op, n;

	if (!B.mbc7.edges) {				/* a start bit? */
		B.mbc7.edges = (uint8_t)bit;
		B.mbc7.command = 0;
		return;
	}
	if (B.mbc7.edges < 27)
		B.mbc7.edges++;
	else if (B.mbc7.command >> 8 != 2)
		return;					/* all that is needed is there */
	if (B.mbc7.edges <= 11)
		B.mbc7.command = (uint16_t)(B.mbc7.command << 1 | bit);
	op = B.mbc7.command >> 8;
	n = B.mbc7.command % WORDS;
	if (B.mbc7.edges < 11)
		return;
	if (B.mbc7.edges == 11) {
		if (op == 2) {				/* READ: first a 0 */
			B.mbc7.bits = word(n);
			B.mbc7.out = 0;
		}
		if (op == 0 && B.mbc7.command >> 6 == 3)	/* EWEN */
			B.mbc7.allowed = 1;
		if (op == 0 && B.mbc7.command >> 6 == 0)	/* EWDS */
			B.mbc7.allowed = 0;
	} else if (op == 2) {
		B.mbc7.out = B.mbc7.bits >> 15;
		B.mbc7.bits = (uint16_t)(B.mbc7.bits << 1);
		if (B.mbc7.edges == 27) {		/* the next word follows, without the 0 */
			n = (n + 1) % WORDS;
			B.mbc7.command = (uint16_t)(2u << 8 | n);
			B.mbc7.bits = word(n);
			B.mbc7.edges = 11;
		}
	} else						/* WRITE, WRAL: its data */
		B.mbc7.bits = (uint16_t)(B.mbc7.bits << 1 | bit);
}

static void eeprom_pins(uint8_t v)
{
	const unsigned was = B.mbc7.pins, op = B.mbc7.command >> 6;

	B.mbc7.pins = v & 0xc2;
	if (v & 0x80) {
		if (v & ~was & 0x40)
			eeprom_edge(v >> 1 & 1);
		return;
	}
	/* CS is low: a command that is whole is done, at once, and DO is 1 from now on [12.11, 12.15, 12.17] */
	if (B.mbc7.allowed && B.mbc7.edges >= 11) {
		const int data = B.mbc7.edges == 27;

		if (op >> 2 == 1 && data)		/* WRITE */
			put_word(B.mbc7.command % WORDS, B.mbc7.bits);
		if (op >> 2 == 3)			/* ERASE */
			put_word(B.mbc7.command % WORDS, 0xffff);
		if (op == 2 || (op == 1 && data))	/* ERAL, WRAL */
			for (unsigned n = 0; n < WORDS; n++)
				put_word(n, op == 2 ? 0xffff : B.mbc7.bits);
	}
	B.mbc7.edges = 0;
	B.mbc7.out = 1;
}

static int mbc7_open(uint16_t a) { return B.on && B.ram && a < 0xb000; }	/* [12.1, 12.3] */

static uint8_t mbc7_read(uint16_t a)
{
	const unsigned tilt = B.mbc7.latched ? 0x81d0 : 0x8000;	/* lying flat, on both axes [12.7]; or erased */

	if (!mbc7_open(a))
		return 0xff;
	switch (a >> 4 & 15) {				/* [12.5, 12.6, 12.10] */
	case 2: case 4: return (uint8_t)tilt;
	case 3: case 5: return (uint8_t)(tilt >> 8);
	case 6: return 0;
	case 8: return B.mbc7.pins | B.mbc7.out;
	default: return 0xff;
	}
}
static void mbc7_write(uint16_t a, uint8_t v)
{
	if (!mbc7_open(a))
		return;
	switch (a >> 4 & 15) {
	case 0:						/* [12.4] */
		if (v == 0x55)
			B.mbc7.latched = 0;
		break;
	case 1:						/* only if they were erased: not seen while nothing moves */
		if (v == 0xaa)
			B.mbc7.latched = 1;
		break;
	case 8: eeprom_pins(v); break;
	default: break;
	}
}

/* ---------------------------------------------------------------- the bus */

uint8_t cart_read(uint16_t a)
{
	const uint8_t *p = cart_plain(a);

	if (p)
		return *p;
	if (a < 0x8000)
		return 0xff;
	switch (cart.board) {				/* what is no RAM [20.14] */
	case BOARD_MBC2:
		p = ram_at(a, 0);
		return p ? *p | 0xf0 : 0xff;
	case BOARD_MBC3: case BOARD_MBC30:
		return B.on && cart.clock && B.ram >= 8 && B.ram < 13 ? B.mbc3.latched[B.ram - 8] : 0xff;
	case BOARD_HUC1:				/* no light [15.5] */
		return B.on == 0x0e ? 0xc0 : 0xff;
	case BOARD_HUC3:				/* bit 7 is not connected [16.3, 16.6 to 16.8] */
		return B.on == 12 ? 0x80 | (B.huc3.command & 0x70) | B.huc3.result : B.on == 14 ? 0x80 : 0xff;
	case BOARD_MBC7:
		return mbc7_read(a);
	case BOARD_CAMERA:				/* 00, but for A000 among the registers [17.4, 17.6] */
		return B.ram & 16 && !(a & 0x7f) ? (camera_works(), B.camera.reg[0]) : 0;
	default:
		return 0xff;				/* nobody drives the lines [3.9] */
	}
}

/* MMM01: bits of old that a mask has stay as they are [13.8] */
static unsigned keep(unsigned old, unsigned new, unsigned mask) { return (old & mask) | (new & ~mask); }

static void mmm01_register(unsigned r, uint8_t v)	/* [13.3 to 13.8] */
{
	const int menu = !B.mmm01.mapped;

	switch (r) {
	case 0:
		B.on = (v & 15) == 10;
		if (menu) {
			B.mmm01.ram_mask = v >> 4 & 3;
			B.mmm01.mapped = v >> 6 & 1;
		}
		break;
	case 1:
		B.rom = (uint16_t)((B.rom & 0x1e0) | keep(B.rom & 31, v & 31, B.mmm01.rom_mask));
		if (menu)
			B.rom = (uint16_t)((B.rom & 0x19f) | (v & 0x60));
		break;
	case 2:
		B.ram = (uint8_t)((B.ram & 12) | keep(B.ram & 3, v & 3, B.mmm01.ram_mask));
		if (menu) {
			B.ram = (uint8_t)((B.ram & 3) | (v & 12));
			B.rom = (uint16_t)((B.rom & 0x7f) | (v & 0x30) << 3);
			B.mmm01.fixed |= v >> 6 & 1;
		}
		break;
	default:
		if (!B.mmm01.fixed)
			B.mode = v & 1;
		if (menu) {
			B.mmm01.rom_mask = v >> 1 & 0x1e;
			B.mmm01.swap = v >> 6 & 1;
		}
		break;
	}
}

static void mbc6_register(uint16_t a, uint8_t v)	/* [11.2 to 11.4] */
{
	const unsigned half = a >> 12 & 1;

	if (a < 0x400)
		B.on = (v & 15) == 10;
	else if (a < 0x800)
		B.mbc6.ram[0] = v & 7;
	else if (a < 0xc00)
		B.mbc6.ram[1] = v & 7;
	else if (a >= 0x2000 && a < 0x4000) {
		if (a & 0x800)
			B.mbc6.flash[half] = v >> 3 & 1;
		else
			B.mbc6.bank[half] = v & 0x7f;
	}
}

/* a write to 0000-7FFF */
static void set_register(uint16_t a, uint8_t v)
{
	const unsigned r = a >> 13;			/* 0000, 2000, 4000, 6000 */
	const uint8_t on = (v & 15) == 10;

	switch (cart.board) {
	case BOARD_MBC1: case BOARD_MBC1M:		/* [5.1 to 5.5] */
		if (r == 0)
			B.on = on;
		else if (r == 1)
			B.rom = v & 31;
		else if (r == 2)
			B.ram = v & 3;
		else
			B.mode = v & 1;
		break;
	case BOARD_MBC2:				/* address bit 8 decides [7.1, 7.2] */
		if (a >= 0x4000)
			break;
		if (a & 0x100)
			B.rom = v & 15;
		else
			B.on = on;
		break;
	case BOARD_MBC3: case BOARD_MBC30:		/* [8] */
		if (r == 0)
			B.on = on;
		else if (r == 1)
			B.rom = v & (cart.board == BOARD_MBC3 ? 0x7f : 0xff);
		else if (r == 2)
			B.ram = v & 15;
		else {					/* [9.13] */
			if (v & 1 && !B.mode && cart.clock) {
				clock_to_now();
				memcpy(B.mbc3.latched, B.mbc3.now, 5);
			}
			B.mode = v & 1;
		}
		break;
	case BOARD_MBC5: case BOARD_RUMBLE:		/* [10.1 to 10.11] */
		if (r == 0)
			B.on = v == 10;
		else if (a < 0x3000)
			B.rom = (B.rom & 0x100) | v;
		else if (r == 1)
			B.rom = (uint16_t)((B.rom & 0xff) | (v & 1) << 8);
		else if (r == 2)
			B.ram = v & (cart.board == BOARD_MBC5 ? 15 : 7);	/* bit 3 is the motor */
		break;
	case BOARD_HUC1:				/* [15] */
	case BOARD_HUC3:				/* [16.1, 16.2] */
		if (r == 0)
			B.on = cart.board == BOARD_HUC1 ? v : v & 15;
		else if (r == 1)
			B.rom = cart.board == BOARD_HUC1 ? v : v & 0x7f;
		else if (r == 2)
			B.ram = v & 15;
		break;
	case BOARD_MBC7:				/* [12.1, 12.2] */
		if (r == 0)
			B.on = v == 0x0a;
		else if (r == 1)
			B.rom = v & 0x7f;
		else if (r == 2)
			B.ram = v == 0x40;
		break;
	case BOARD_CAMERA:				/* [17.1 to 17.3] */
		if (r == 0)
			B.on = on;
		else if (r == 1)
			B.rom = v & 0x3f;
		else if (r == 2)
			B.ram = v & 31;
		break;
	case BOARD_MMM01:
		mmm01_register(r, v);
		break;
	case BOARD_MBC6:
		mbc6_register(a, v);
		break;
	case BOARD_WISDOM:				/* the address says it [19.1] */
		B.rom = a & 0xff;
		break;
	case BOARD_M161:				/* once [14.2, 14.3] */
		if (!B.mode)
			B.rom = v & 7;
		B.mode = 1;
		break;
	default:
		break;
	}
}

void cart_write(uint16_t a, uint8_t v)
{
	uint8_t *p;

	if (a < 0x8000) {
		set_register(a, v);
		return;
	}
	p = ram_at(a, 1);
	if (p) {
		if (cart.board == BOARD_MBC2)		/* four bits; the file has the others as they are read [7.6] */
			v |= 0xf0;
		if (*p != v && cart.clock)
			cart_changed = 1;
		*p = v;
		return;
	}
	switch (cart.board) {
	case BOARD_MBC3: case BOARD_MBC30:
		if (B.on && cart.clock && B.ram >= 8 && B.ram < 13)
			mbc3_write(B.ram - 8u, v);
		break;
	case BOARD_HUC3:				/* [16.4, 16.5] */
		if (B.on == 11)
			B.huc3.command = v & 0x7f;
		else if (B.on == 13 && !(v & 1))
			huc3_do();
		break;
	case BOARD_MBC7:
		mbc7_write(a, v);
		break;
	case BOARD_CAMERA:
		if (B.ram & 16)
			camera_write(a, v);
		break;
	default:
		break;
	}
}

/* ---------------------------------------------------------------- power on */

void cart_first(void)
{
	memset(&B, 0, sizeof(B));
	memset(gb.sram, 0xff, sizeof(gb.sram));		/* [3.14] */
	cart_changed = 0;
}

void cart_power(void)
{
	const board_t old = B;

	memset(&B, 0, sizeof(B));
	if (cart.clock) {				/* it goes on, and so does what its battery keeps */
		B.at = gb.clock;
		B.part = old.part;
		if (cart.board == BOARD_HUC3) {
			B.huc3 = old.huc3;
			B.huc3.pointer = B.huc3.command = B.huc3.result = 0;
		} else {
			memcpy(B.mbc3.now, old.mbc3.now, 5);
			memcpy(B.mbc3.latched, old.mbc3.now, 5);	/* [9.16] */
		}
	}
	if (cart.board != BOARD_MMM01 && cart.board != BOARD_WISDOM && cart.board != BOARD_M161)
		B.rom = 1;
	if (cart.board == BOARD_MBC6) {			/* as without a board [11.9] */
		B.mbc6.bank[0] = 2;
		B.mbc6.bank[1] = 3;
	}
	if (cart.board == BOARD_MBC7)
		B.mbc7.out = 1;
}
