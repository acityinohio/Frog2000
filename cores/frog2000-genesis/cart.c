/* SPDX-License-Identifier: MIT
 *
 * cart.c: what is in a file, and what a cartridge does on the bus: program, bank registers, battery memory, serial
 * memory, for the Genesis and for Master System and Game Gear.
 *
 * Written from: facts/cartridges.md ("fact 4.2" in the comments is there), which names its sources: Sega's manuals,
 * Plutiedev, the forum SpritesMind and SMS Power.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - The save file has a byte for every address, also for those where nothing is: as in the files that are there already
 *   (section 10).
 * - The half of a word where no chip answers, and addresses without anything: what was last on the bus (md.open_bus).
 * - No entry about battery memory in the head: there is one if the program names the switch A130F1 or an address at
 *   200000.  Then all 64 KiB are there, even and odd bytes.
 * - Whether there is a battery: all memory counts as if it had one, whatever the head says (fact 10.3).
 * - A memory in the same place as the program is switched by A130F1.  One beside the program is always there.
 * - An EEPROM is never busy after a write, and keeps each byte at once and not at the stop.
 * - Pads at a J-Cart: nobody has plugged one in (other_pads()).
 * - Master System: whether a cartridge has memory is not in the file.  So each one that could switch it on has 32 KiB.
 */
#include <string.h>
#include "md.h"

cart_t cart;

enum { MOST = 0x1000000, PIECE = 0x80000, NOTHING = 0xff };
#define NOWHERE 0xffffffff			/* no address */
static uint8_t place[32];		/* where a piece of 512 KiB lies in the room (in pieces), or NOTHING */
static uint8_t fresh;			/* the battery memory has not been filled yet */

enum { PLAIN, BANKS, LOCK_ON };					/* cart.board, Genesis */
enum { NONE, SEGA, CODEMASTERS, KOREAN, MSX, MSX_LAST, JANGGUN };	/* cart.board, the small machines */

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }

/* ---------------------------------------------------------------- the program and its chips */

/* Fact 2.3: a program whose size is no power of two sits in several chips, the largest first; each answers at its place
 * and repeats up to the next power of two.  Where is the byte for address a? */
static uint32_t in_chips(uint32_t size, uint32_t a)
{
	uint32_t from = 0, chip = 0x80000000;

	for (;;) {
		while (chip > size)
			chip >>= 1;
		if (chip == size)
			return from + (a & (chip - 1));
		a &= 2 * chip - 1;
		if (a < chip)
			return from + a;
		a -= chip;
		from += chip;
		size -= chip;
	}
}

/* The program is in the room, size bytes.  Rounds it up to whole chips, repeats these up to the next power of two, or
 * up to a whole piece if it is longer than one, and fills place[].  That is always less than PIECE more */
static void lay_out(uint16_t *room, uint32_t size, uint32_t chip)
{
	uint8_t *r = (uint8_t *)room;
	uint32_t all;

	cart.rom = room;
	cart.size = (size + chip - 1) & ~(chip - 1);
	memset(r + size, 0xff, cart.size - size);
	for (cart.mask = chip - 1; cart.mask < cart.size - 1; )
		cart.mask = cart.mask * 2 + 1;
	all = cart.size > PIECE ? (cart.size + PIECE - 1) & ~(uint32_t)(PIECE - 1) : cart.mask + 1;
	for (uint32_t a = cart.size; a < all; a += chip)
		memcpy(r + a, r + in_chips(cart.size, a), chip);
	for (unsigned i = 0; i < 32; i++)
		place[i] = all > PIECE ? (uint8_t)(in_chips(all, i * PIECE) / PIECE) : 0;
}

/* ---------------------------------------------------------------- the head of a Genesis game */

static unsigned byte(uint32_t a) { return cart.rom[a >> 1] >> (a & 1 ? 0 : 8) & 0xff; }
static uint32_t word(uint32_t a) { return cart.rom[a >> 1]; }
static uint32_t two_words(uint32_t a) { return word(a) << 16 | word(a + 2); }
static unsigned capital(unsigned c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }

static int says(uint32_t a, const char *text)
{
	for (; *text; a++, text++)
		if (capital(byte(a)) != (uint8_t)*text)
			return 0;
	return 1;
}
static int named(const char *title) { return says(0x120, title) || says(0x150, title); }

/* facts 3.4 to 3.6: bit 0 Japan, 2 America, 3 Europe */
static unsigned countries(void)
{
	unsigned signs = 0, last = 0, bits = 0;

	if (!says(0x100, "SEGA") && !says(0x101, "SEGA"))
		return 15;				/* there is no head */
	for (uint32_t a = 0x1f0; a < 0x1f3; a++) {
		unsigned c = capital(byte(a));

		if (c <= ' ' || c >= 0x7f)
			continue;
		signs++;
		last = c;
		bits |= c == 'J' ? 1 : c == 'U' ? 4 : c == 'E' ? 8 : 0;
	}
	if (signs == 1 && last >= '0' && last <= '9')
		bits = last - '0';
	if (signs == 1 && ((last >= 'A' && last <= 'D') || last == 'F'))
		bits = last - 'A' + 10;
	return bits ? bits : 15;
}

/* fact 3.8: the letter 6, or a game from a time in which the pad was there and the letter not yet */
static int six_buttons(void)
{
	unsigned year = 0;

	for (uint32_t a = 0x190; a < 0x1a0; a++)
		if (byte(a) == '6')
			return 1;
	for (uint32_t a = 0x118; a < 0x11c; a++) {
		if (byte(a) < '0' || byte(a) > '9')
			return 0;
		year = year * 10 + byte(a) - '0';
	}
	return year >= 1993;
}

/* the number behind "T-" in the product number, 0: there is none */
static uint32_t product(void)
{
	uint32_t n = 0, a = 0x180;

	while (a < 0x18c && !says(a, "T-"))
		a++;
	for (a += 2; a < 0x18e && byte(a) >= '0' && byte(a) <= '9'; a++)
		n = n * 10 + byte(a) - '0';
	return n;
}

/* How often does the program name an address from..to?  LONG: in any long word.  POINTS: with LEA or MOVEA.L #.  MOVES:
 * with MOVE.B from it or to it (M68000 Programmer's Reference Manual, part 4; the words of the source come before those
 * of the destination, so MOVE.B #x is looked for two words back) */
enum { LONG, POINTS, MOVES };
static unsigned names(uint32_t from, uint32_t to, unsigned how)
{
	const uint16_t *p = cart.rom;
	unsigned n = 0;

	for (uint32_t i = 0x100; i + 1 < cart.size / 2; i++) {
		uint32_t a = (uint32_t)p[i] << 16 | p[i + 1];
		unsigned op = p[i - 1];

		if (a < from || a > to)
			continue;
		if (how == POINTS)
			n += (op & 0xf1ff) == 0x41f9 || (op & 0xf1ff) == 0x207c;
		else
			n += how == LONG || (op & 0xf1ff) == 0x1039 || p[i - 2] == 0x13fc ||
				((op & 0xffc0) == 0x13c0 && (op & 0x3f) < 0x28);
	}
	return n;
}

/* Fact 1.8: the head says that the program is longer than the file, and the program looks for things in the part that
 * is not there.  From 200000 on it may mean something else */
static int is_cut(uint32_t size)
{
	uint32_t end = least(two_words(0x1a4), 0x1fffff);

	return says(0x100, "SEGA") && names(size, end, POINTS) >= 16;
}

/* ---------------------------------------------------------------- EEPROM (section 5) */

enum { X24C01 = 1, C24C02, C24C08, C24C16, C24C64 };
static const struct { uint16_t size; uint8_t page, address; } eeproms[] = {	/* fact 5.7; address: how many bits */
	{ 0, 0, 0 }, { 0x80, 4, 7 }, { 0x100, 4, 8 }, { 0x400, 16, 8 }, { 0x800, 16, 8 }, { 0x2000, 64, 16 },
};
/* Fact 5.8.  The bits are those of the word at the address.  either: the chip hears a byte at the even address as well
 * as at the odd one, and the lower half of a word */
enum { SEGA_WIRES, ACCLAIM_WIRES, NBA_WIRES, EA_WIRES, JCART_WIRES };
static const struct { uint32_t write, read; uint16_t sda, scl, out; uint8_t either; } wires[] = {
	{ 0x200000, 0x200000, 0x0001, 0x0002, 0x0001, 0 },
	{ 0x200000, 0x200000, 0x0001, 0x0100, 0x0001, 0 },
	{ 0x200000, 0x200000, 0x0001, 0x0002, 0x0202, 1 },
	{ 0x200000, 0x200000, 0x8000, 0x4000, 0x8000, 0 },
	{ 0x300000, 0x380000, 0x0001, 0x0002, 0x0080, 1 },
};
/* fact 5.9: the games that the head does not describe.  By the number behind T-, or, if that is 0, by the checksum */
static const struct { uint32_t product; uint16_t sum; uint8_t eeprom, wires; } games[] = {
	{ 81326, 0, C24C02, NBA_WIRES },	/* NBA Jam */
	{ 81033, 0, C24C02, NBA_WIRES },	/* the same, Japan */
	{ 81406, 0, C24C02, ACCLAIM_WIRES },	/* NBA Jam Tournament Edition, Blockbuster Championship II */
	{ 81276, 0, C24C02, ACCLAIM_WIRES },	/* NFL Quarterback Club */
	{ 81586, 0, C24C16, ACCLAIM_WIRES },	/* NFL Quarterback Club 96 */
	{ 81576, 0, C24C64, ACCLAIM_WIRES },	/* College Slam */
	{ 81476, 0, C24C64, ACCLAIM_WIRES },	/* Frank Thomas Big Hurt Baseball */
	{ 50396, 0, X24C01, EA_WIRES },		/* NHLPA Hockey 93 */
	{ 50176, 0, X24C01, EA_WIRES },		/* Rings of Power */
	{ 120096, 0, C24C08, JCART_WIRES },	/* Micro Machines 2 */
	{ 0, 0x168b, C24C08, JCART_WIRES },	/* Micro Machines Military */
	{ 0, 0xcee0, C24C08, JCART_WIRES },
	{ 0, 0x165e, C24C16, JCART_WIRES },	/* Micro Machines Turbo Tournament 96 */
	{ 0, 0x2c41, C24C16, JCART_WIRES },
};

static int find_eeprom(void)
{
	uint32_t number = product();

	for (unsigned i = 0; i < sizeof(games) / sizeof(*games); i++)
		if (games[i].product ? games[i].product == number :
		    games[i].sum == word(0x18e) && cart.size <= 0x200000) {
			cart.eeprom = games[i].eeprom;
			cart.wires = games[i].wires;
			return 1;
		}
	return 0;
}

enum { OFF, DEVICE, HIGH, LOW, WRITE, READ };	/* md.board.stage: what the next eight bits are */

/* eight bits have come in: returns 1 if the chip acknowledges them */
static int eeprom_takes(unsigned v)
{
	board_t *b = &md.board;
	unsigned width = eeproms[cart.eeprom].address, page = eeproms[cart.eeprom].page - 1u;

	switch (b->stage) {
	case DEVICE:
		if (width == 7) {			/* fact 5.3: address and direction in one byte */
			b->at = (uint16_t)(v >> 1);
			b->stage = v & 1 ? READ : WRITE;
			return 1;
		}
		if (v >> 4 != 10) {			/* fact 5.4: somebody else is called */
			b->stage = OFF;
			return 0;
		}
		if (width == 8)				/* fact 5.5 */
			b->at = (uint16_t)((b->at & 0xff) | (v >> 1 & 7) << 8);
		b->stage = v & 1 ? READ : width == 8 ? LOW : HIGH;
		return 1;
	case HIGH:
		b->at = (uint16_t)(v << 8);
		b->stage = LOW;
		return 1;
	case LOW:
		b->at = (uint16_t)((b->at & 0xff00) | v);
		b->stage = WRITE;
		return 1;
	case WRITE:
		md.sram[b->at & (cart.sram_size - 1)] = (uint8_t)v;
		b->at = (uint16_t)((b->at & ~page) | ((b->at + 1) & page));	/* round in the page (5.6) */
		return 1;
	default:
		return 0;
	}
}
/* the next byte that is read: its first bit goes out */
static void eeprom_gives(void)
{
	board_t *b = &md.board;

	b->shift = md.sram[b->at & (cart.sram_size - 1)];
	b->at++;
	b->bits = 0;
	b->out = b->shift >> 7;
}
/* the program has written the two lines.  Fact 5.2 */
static void eeprom_lines(unsigned sda, unsigned scl)
{
	board_t *b = &md.board;

	if (b->scl && scl) {			/* the data line may move now only for a start or a stop */
		if (sda != b->sda) {
			b->stage = sda ? OFF : DEVICE;
			b->bits = 0;
			b->out = 1;
		}
	} else if (scl) {			/* up: this is when a bit counts */
		if (b->bits < 8)
			b->shift = b->stage == READ ? b->shift : (uint8_t)(b->shift << 1 | sda);
		else if (b->stage == READ && b->out && sda)
			b->stage = OFF;		/* nobody wants more */
		if (b->bits < 9)
			b->bits++;
	} else if (b->scl) {			/* down: the lines change */
		if (b->bits == 8 && b->stage != READ)
			b->out = !eeprom_takes(b->shift);
		else if (b->bits == 8)
			b->out = 1;		/* now the program acknowledges */
		else if (b->bits == 9) {
			b->bits = 0;
			b->out = 1;
			if (b->stage == READ)
				eeprom_gives();
		} else if (b->stage == READ)
			b->out = b->shift >> (~b->bits & 7) & 1;	/* bit 7 less those that are out */
	}
	b->sda = (uint8_t)sda;
	b->scl = (uint8_t)scl;
}
/* what the program sees on the data line: the chip while it gives a bit, otherwise both of them */
static unsigned eeprom_sda(void)
{
	const board_t *b = &md.board;

	return b->out && (b->sda || (b->stage == READ && b->bits < 8));
}

/* ---------------------------------------------------------------- battery memory (section 4) */

/* reads the entry at 1B0 of the head that begins at base; returns 0 if there is none, 1 if it is one of an EEPROM, 2 if
 * it is one of battery memory */
static int read_entry(uint32_t base)
{
	unsigned kind = byte(base + 0x1b2);
	uint32_t from = two_words(base + 0x1b4), to = two_words(base + 0x1b8);

	if (!says(base + 0x1b0, "RA"))
		return 0;
	cart.sram_from = from;
	cart.sram_to = to;
	if (kind == 0xe8 || byte(base + 0x1b3) == 0x40 || (from >> 1 == to >> 1 && from >= 0x200000 && from < 0x400000))
		return 1;				/* fact 4.4 */
	if ((kind & 0xa7) == 0xa0)
		cart.sram_lanes = (kind & 0x18) == 0x18 ? 1 : (kind & 0x18) == 0x10 ? 2 : 3;
	else
		cart.sram_lanes = from & 1 ? 1 : 3;		/* fact 4.5 */
	if (from < 0x200000 || from > to || from >= 0x400000) {	/* fact 4.5: the addresses cannot be right */
		cart.sram_from = 0x200000;
		cart.sram_to = 0x20ffff;
	}
	return 2;
}

static void find_memory(void)
{
	uint32_t base = 0;
	int entry;

	if (cart.board == LOCK_ON) {		/* fact 6.4: only the cartridge on top has some */
		if (cart.size < 0x210000)
			return;
		base = 0x200000;
	}
	entry = read_entry(base);
	if (entry < 2 && !base && find_eeprom())
		entry = 1;
	else if (entry == 1) {			/* fact 5.10 */
		cart.eeprom = cart.sram_from & 1 ? X24C01 : C24C02;
		cart.wires = cart.sram_from & 1 ? SEGA_WIRES : ACCLAIM_WIRES;
	}
	if (entry == 1) {
		cart.sram_from = cart.sram_to = 0;
		cart.sram_lanes = 0;
		cart.sram_size = eeproms[cart.eeprom].size;
		/* fact 5.11: the switch, if the program is there as well and knows the switch */
		cart.switched = cart.size > wires[cart.wires].read && names(0xa130f0, 0xa130f1, LONG);
		return;
	}
	if (!entry) {				/* fact 4.6 */
		if (cart.board == LOCK_ON || (!names(0xa130f0, 0xa130f1, LONG) && (cart.size > 0x200000 ||
		    (!names(0x200000, 0x20ffff, POINTS) && names(0x200000, 0x20ffff, MOVES) < 3))))
			return;
		cart.sram_from = 0x200000;
		cart.sram_to = 0x20ffff;
		cart.sram_lanes = 3;
	}
	cart.sram_from &= ~1u;			/* from here on whole words */
	cart.sram_to = least(least(cart.sram_to | 1, 0x3fffff), cart.sram_from + SRAM_MOST - 1);
	cart.sram_size = cart.sram_to - cart.sram_from + 1;	/* fact 10.1 */
	cart.switched = cart.board == LOCK_ON || cart.sram_from < cart.size;	/* facts 4.7, 4.8 */
}

/* ---------------------------------------------------------------- loading a Genesis game */

/* byte i of the program in a file: as it is, or interleaved (fact 1.3).  Beyond the end FF */
static unsigned file_byte(const uint8_t *file, uint32_t size, int interleaved, uint32_t i)
{
	if (i >= size)
		return 0xff;
	if (interleaved) {
		uint32_t block = i & ~0x3fffu, half = least(size - block, 0x4000) / 2;

		i = block + (i - block) / 2 + (i & 1 ? 0 : half);
	}
	return file[i];
}
/* fact 1.4: is "SEGA" where it should be? */
static int is_head(const uint8_t *file, uint32_t size, int interleaved)
{
	for (uint32_t at = 0x100; at < 0x102; at++) {
		unsigned right = 0;

		for (uint32_t i = 0; i < 4; i++)
			right += file_byte(file, size, interleaved, at + i) == (uint8_t)"SEGA"[i];
		if (right == 4)
			return 1;
	}
	return 0;
}

static const char *load_genesis(const uint8_t *file, uint32_t size, uint16_t *room)
{
	int interleaved = 0;
	uint32_t start, end;
	unsigned c;

	if (!is_head(file, size, 0) && size > 0x400) {	/* fact 1.4 */
		const uint8_t *behind = file + 0x200;
		int as_it_is = is_head(behind, size - 0x200, 0);

		interleaved = !as_it_is && (is_head(behind, size - 0x200, 1) ||
			((size & 0x3ff) == 0x200 && file[8] == 0xaa && file[9] == 0xbb));
		if (as_it_is || interleaved || (size & 0x3ff) == 0x200) {
			file = behind;
			size -= 0x200;
		}
	}
	for (uint32_t i = 0; i < (size + 1) / 2; i++)
		room[i] = (uint16_t)(file_byte(file, size, interleaved, 2 * i) << 8 |
			file_byte(file, size, interleaved, 2 * i + 1));
	lay_out(room, (size + 1) & ~1u, 0x10000);

	if (says(0x100, "SEGA 32X"))
		return "This game needs the add-on 32X, which is not there yet";
	if (says(0x100, "SEGA PICO"))
		return "This is a game for the Sega Pico, which is another machine";
	if (named("VIRTUA RACING"))
		return "This game needs the chip SVP, which is not there yet";
	start = two_words(4) & 0xffffff;
	if (start & 1 || start >= 0x400000)		/* fact 1.6 */
		return "This is not a program for the Genesis";
	if (is_cut(size))
		return "A part of this file is missing";

	c = countries();				/* fact 3.7 */
	cart.overseas = c & 4 || (!(c & 1) && c & 8);
	cart.pal = !(c & 4) && !(c & 1);
	cart.six_buttons = (uint8_t)six_buttons();
	if (named("SONIC & KNUCKLES") && cart.size >= 0x200000 && cart.size <= 0x400000)
		cart.board = LOCK_ON;
	else if (cart.size > 0x400000 || says(0x100, "SEGA SSF"))
		cart.board = BANKS;
	find_memory();
	cart.jcart = (cart.eeprom && cart.wires == JCART_WIRES) ||	/* fact 6.2 */
		(cart.board == PLAIN && cart.size <= 0x200000 &&
		 names(0x380000, 0x38ffff, POINTS) + names(0x380000, 0x38ffff, MOVES));

	if (cart.board == LOCK_ON) {			/* facts 6.3 to 6.5: place[8-15] is for A130F1 = 1 */
		uint32_t whole = (cart.size + PIECE - 1) & ~(uint32_t)(PIECE - 1);
		uint32_t top = cart.size == 0x340000 ? 2 * PIECE : whole - 0x200000;

		for (unsigned i = 0; i < 4; i++) {
			place[i + 4] = top ? (uint8_t)(4 + in_chips(top, i * PIECE) / PIECE) : NOTHING;
			place[i + 8] = place[i];
			place[i + 12] = cart.size == 0x340000 && i >= 2 ? 6 : place[i + 4];
		}
	}
	/* where something else begins than the program */
	end = least(cart.size, cart.board == BANKS ? PIECE : cart.board == LOCK_ON ? 0x200000 : 0x400000);
	if (cart.sram_lanes)
		end = least(end, cart.sram_from);
	if (cart.eeprom)
		end = least(end, wires[cart.wires].read);
	if (cart.jcart)
		end = least(end, 0x380000);
	cart.plain = end;
	return NULL;
}

/* ---------------------------------------------------------------- the bus of the Genesis */

static int memory_on(void) { return !cart.switched || (md.board.bank[0] & 1); }

/* Fact 6.2: a J-Cart has two sockets for pads 3 and 4.  Whoever wants to use them puts bits 6-0 of one into bits 6-0
 * here and those of the other into bits 14-8, and has to note TH, which the game writes.  1: not pressed */
static unsigned other_pads(void) { return 0x7f7f; }

/* Which piece of the room shows at the piece with this number, 0 to 7?  Or NOTHING */
static unsigned lies_at(unsigned piece)
{
	if (cart.board == BANKS && piece)
		piece = md.board.bank[piece] & 31;
	if (cart.board == LOCK_ON && (md.board.bank[0] & 1))
		piece += 8;
	return place[piece];
}
/* the 512 KiB around a, if there is nothing but the program at the moment.  One word can be the wire of an EEPROM:
 * *hole */
const uint16_t *cart_piece(uint32_t a, uint32_t *hole)
{
	unsigned piece = a / PIECE, at;

	*hole = NOWHERE;
	if (piece > 7 || (cart.mask & (PIECE - 1)) != PIECE - 1 || (cart.jcart && piece == 7))
		return NULL;
	a = piece * (uint32_t)PIECE;
	if (cart.sram_lanes && a <= cart.sram_to && cart.sram_from < a + PIECE && memory_on())
		return NULL;
	if (cart.eeprom && wires[cart.wires].read / PIECE == piece && memory_on())
		*hole = wires[cart.wires].read;
	at = lies_at(piece);
	return at == NOTHING ? NULL : &cart.rom[at * (uint32_t)PIECE / 2];
}

static uint16_t beyond_plain(uint32_t a)
{
	unsigned piece = a / PIECE;

	a &= ~1u;
	if (a >= 0x400000)
		return md.open_bus;
	if (cart.sram_lanes && a >= cart.sram_from && a < cart.sram_to && memory_on()) {
		const uint8_t *m = md.sram + (a - cart.sram_from);

		return (uint16_t)((cart.sram_lanes & 2 ? m[0] << 8 : md.open_bus & 0xff00) |
			(cart.sram_lanes & 1 ? m[1] : md.open_bus & 0xff));
	}
	if (cart.jcart && a >= 0x380000) {
		unsigned sda = cart.eeprom ? eeprom_sda() : md.open_bus >> 7 & 1;

		return (uint16_t)(other_pads() | sda << 7 | (md.open_bus & 0x8000));
	}
	if (cart.eeprom && a == wires[cart.wires].read && memory_on())
		return (uint16_t)((md.open_bus & ~wires[cart.wires].out) | (eeprom_sda() ? wires[cart.wires].out : 0));
	piece = lies_at(piece);
	if (piece == NOTHING)
		return md.open_bus;
	return cart.rom[(piece * (uint32_t)PIECE + (a & (PIECE - 1) & cart.mask)) >> 1];
}

uint16_t cart_read(uint32_t a)
{
	if (a < cart.plain)
		return cart.rom[a >> 1];
	return beyond_plain(a);
}

void cart_write(uint32_t a, uint16_t v, unsigned lanes)
{
	a &= ~1u;
	if (cart.eeprom && a == wires[cart.wires].write) {
		unsigned sda = md.board.sda, scl = md.board.scl;
		unsigned had = lanes == 1 ? 0x00ff : lanes == 2 ? 0xff00 : 0xffff;

		if (wires[cart.wires].either) {		/* fact 5.8 */
			v = lanes == 2 ? v >> 8 : v & 0xff;
			had = 0xff;
		}
		if (had & wires[cart.wires].sda)
			sda = !!(v & wires[cart.wires].sda);
		if (had & wires[cart.wires].scl)
			scl = !!(v & wires[cart.wires].scl);
		eeprom_lines(sda, scl);
		return;
	}
	if (cart.sram_lanes && a >= cart.sram_from && a < cart.sram_to && memory_on() &&
	    !(cart.switched && (md.board.bank[0] & 2))) {	/* fact 4.7: bit 1 protects */
		if (lanes & cart.sram_lanes & 2)
			md.sram[a - cart.sram_from] = (uint8_t)(v >> 8);
		if (lanes & cart.sram_lanes & 1)
			md.sram[a - cart.sram_from + 1] = (uint8_t)v;
	}
}

/* facts 2.5, 4.7: A130F1, F3, ... FF */
void cart_port(uint32_t a, uint8_t v)
{
	if ((a & 0xf1) == 0xf1)
		md.board.bank[a >> 1 & 7] = v;
}

/* ---------------------------------------------------------------- loading for the small machines */

/* Facts 9.1 to 9.7: to which registers does the program write?  LD (nn),A is 32, then the address, the lower half first
 * (Z80 CPU User Manual).  Whoever writes to others more often than to Sega's has another board */
static unsigned small_board(const uint8_t *p)
{
	unsigned sega = 0, at4000 = 0, at6000 = 0, at8000 = 0, ata000 = 0, low[3] = { 0, 0, 0 };
	const uint8_t *last = p + cart.size - 0x2000;

	if (cart.size <= 0xc000) {
		for (uint32_t i = 0; i + 2 < cart.size; i++)
			if (p[i] == 0x32 && p[i + 1] == 0xfc && p[i + 2] == 0xff)	/* for battery memory */
				return SEGA;
		return NONE;
	}
	if ((p[0x7fe6] | p[0x7fe7] << 8) + (p[0x7fe8] | p[0x7fe9] << 8) == 0x10000)	/* fact 9.2 */
		return CODEMASTERS;
	for (uint32_t i = 0; i + 2 < cart.size; i++) {
		unsigned a = p[i + 1] | p[i + 2] << 8;

		if (p[i] != 0x32)
			continue;
		sega += a >= 0xfffc;
		at4000 += a == 0x4000;
		at6000 += a == 0x6000;
		at8000 += a == 0x8000;
		ata000 += a == 0xa000;
		if (a >= 1 && a <= 3)
			low[a - 1]++;
	}
	if (at4000 && at6000 && at8000 && ata000)
		return JANGGUN;
	if (low[0] && low[1] && low[2] && low[0] + low[1] + low[2] > sega)	/* fact 9.5 */
		return p[0] == 'A' && p[1] == 'B' && !(last[0] == 'A' && last[1] == 'B') ? MSX_LAST : MSX;
	if (ata000 > sega && ata000 >= at8000)
		return KOREAN;
	return at8000 > sega ? CODEMASTERS : SEGA;
}

static const char *load_small(const uint8_t *file, uint32_t size, uint16_t *room)
{
	const uint8_t *p = (const uint8_t *)room, *head = NULL;

	if ((size & 0x1fff) == 0x200 && size > 0x200) {		/* fact 7.1 */
		file += 0x200;
		size -= 0x200;
	}
	if (size > 0x400000)
		return "The file is larger than any cartridge of this machine";
	memcpy(room, file, size);
	lay_out(room, size, 0x2000);
	for (uint32_t at = 0x7ff0; at >= 0x1ff0 && !head; at = (at + 0x10) / 2 - 0x10)	/* fact 7.2 */
		if (at < cart.size && !memcmp(p + at, "TMR SEGA", 8))
			head = p + at;
	/* fact 7.3: 3 and 5 are Japan.  Fact 7.4: a machine for export does not start a program without a head */
	cart.overseas = head ? head[15] >> 4 != 3 && head[15] >> 4 != 5 : cart.machine == GAME_GEAR;
	/* sms.md 7.14.  A small file without a head can be Japanese or somebody's own program for any machine */
	cart.first_chip = cart.machine == MASTER_SYSTEM && !cart.overseas && (head || size > 0x10000);
	cart.board = (uint8_t)small_board(p);
	if (cart.board == CODEMASTERS)				/* fact 8.8 */
		cart.sram_size = 0x2000;
	for (uint32_t i = 0; cart.board == SEGA && i + 1 < cart.size; i++)	/* fact 8.6 */
		if (p[i] == 0xfc && p[i + 1] == 0xff) {
			cart.sram_size = 0x8000;
			break;
		}
	return NULL;
}

const char *cart_load(const uint8_t *file, uint32_t size, uint16_t *room, unsigned machine)
{
	const char *why;

	memset(&cart, 0, sizeof(cart));
	cart.machine = (uint8_t)machine;
	fresh = 1;
	if (size < 0x200)
		why = "The file is too small for a game";
	else if (size > MOST)
		why = "The file is larger than any cartridge";
	else
		why = machine == GENESIS ? load_genesis(file, size, room) : load_small(file, size, room);
	if (why)
		memset(&cart, 0, sizeof(cart));
	cart.battery = cart.sram_size != 0;			/* fact 10.3 */
	return why;
}

/* ---------------------------------------------------------------- the bus of the small machines */

static void show(unsigned window, unsigned page) { md.board.page[window] = (uint16_t)page; }
static void show_two(unsigned window, unsigned bank)		/* 16 KiB at once */
{
	show(window, 2 * bank);
	show(window + 1, 2 * bank + 1);
}

uint8_t cart_sms_read(uint16_t a)
{
	const uint8_t *p = (const uint8_t *)cart.rom;
	const board_t *b = &md.board;
	uint32_t at;
	uint8_t v;

	if (a >= 0xc000)
		return 0xff;
	if (cart.board == SEGA) {
		if (a < 0x400)					/* fact 8.2 */
			return p[a];
		if (a >= 0x8000 && (b->bank[0] & 8) && cart.sram_size)	/* fact 8.5 */
			return md.sram[(b->bank[0] & 4) << 12 | (a & 0x3fff)];
	}
	if (cart.board == CODEMASTERS && a >= 0xa000 && (b->bank[1] & 0x80))	/* fact 8.8 */
		return md.sram[a & 0x1fff];
	at = b->page[a >> 13] * 0x2000u | (a & 0x1fff);
	v = p[place[at / PIECE & 31] * (uint32_t)PIECE + (at & (PIECE - 1) & cart.mask)];
	if (b->mirrored & (a >= 0x8000 ? 2 : 1) && a >= 0x4000) {		/* fact 8.12 */
		v = (uint8_t)(v >> 4 | v << 4);
		v = (uint8_t)((v >> 2 & 0x33) | (v & 0x33) << 2);
		v = (uint8_t)((v >> 1 & 0x55) | (v & 0x55) << 1);
	}
	return v;
}

/* the same for a fast version: where the 8 KiB from window * 0x2000 on lie now, if they can be read as they are; and
 * the first 1 KiB, which can be another page */
const uint8_t *cart_sms_window(unsigned window)
{
	const uint8_t *p = (const uint8_t *)cart.rom;
	const board_t *b = &md.board;
	uint32_t at;

	if (cart.board == SEGA && window >= 4 && (b->bank[0] & 8) && cart.sram_size)
		return md.sram + ((b->bank[0] & 4u) << 12) + (window - 4) * 0x2000;
	if (cart.board == CODEMASTERS && window == 5 && (b->bank[1] & 0x80))
		return md.sram;
	if (window >= 2 && b->mirrored & (window >= 4 ? 2 : 1))
		return NULL;
	at = b->page[window] * 0x2000u;
	return p + place[at / PIECE & 31] * (uint32_t)PIECE + (at & (PIECE - 1) & cart.mask);
}
const uint8_t *cart_sms_first(void)
{
	return cart.board == SEGA ? (const uint8_t *)cart.rom : cart_sms_window(0);
}

void cart_sms_write(uint16_t a, uint8_t v)
{
	board_t *b = &md.board;

	switch (cart.board) {
	case SEGA:
		if (a >= 0x8000 && a < 0xc000 && (b->bank[0] & 8) && cart.sram_size)
			md.sram[(b->bank[0] & 4) << 12 | (a & 0x3fff)] = v;
		else if (a == 0xfffc)
			b->bank[0] = v;
		else if (a >= 0xfffd)				/* facts 8.3, 8.4: the shift counts now, and only now */
			show_two((a - 0xfffdu) * 2, (v + (b->bank[0] & 3) * 8) & 0xff);
		break;
	case CODEMASTERS:					/* facts 8.7, 8.8 */
		if (a >= 0xc000)
			break;
		if (a >= 0xa000 && (b->bank[1] & 0x80)) {
			md.sram[a & 0x1fff] = v;
			break;
		}
		if (a >> 14 == 1)
			b->bank[1] = v;
		show_two(a >> 14 << 1, v & 0x7f);
		break;
	case KOREAN:						/* fact 8.9 */
		if (a == 0xa000)
			show_two(4, v);
		break;
	case MSX:						/* fact 8.10: 8000, A000, 4000, 6000 */
	case MSX_LAST:
		if (a < 4)
			show(a < 2 ? a + 4 : a, v);
		break;
	case JANGGUN:						/* facts 8.11, 8.12 */
		if (a >= 0xfffe) {
			unsigned half = a == 0xfffe ? 1 : 2;	/* 4000-7FFF or 8000-BFFF */

			show_two(2 * half, v & 0x3f);
			b->mirrored = (uint8_t)((b->mirrored & ~half) | (v & 0x40 ? half : 0));
		} else if (a >= 0x4000 && a < 0xc000 && !(a & 0x1fff))
			show(a >> 13, v & 0x3f);
		break;
	default:
		break;
	}
}

/* ---------------------------------------------------------------- power on */

void cart_power(void)
{
	static const char first[] = "PETETEST01234567";
	board_t *b = &md.board;

	memset(b, 0, sizeof(*b));
	b->sda = b->scl = b->out = 1;
	if (cart.machine == GENESIS)
		for (unsigned i = 1; i < 8; i++)
			b->bank[i] = (uint8_t)i;	/* fact 2.6 */
	else {
		for (unsigned i = 0; i < 6; i++)
			show(i, i);			/* facts 8.3, 8.9 to 8.11: banks 0, 1, 2 */
		if (cart.board == CODEMASTERS)
			show_two(4, 0);			/* fact 8.7 */
		if (cart.board == MSX_LAST) {		/* fact 8.10 */
			show(0, cart.size / 0x2000 - 1);
			show(1, cart.size / 0x2000 - 2);
		}
	}
	if (fresh) {					/* fact 4.9.  Later it holds what was saved */
		memset(md.sram, 0xff, sizeof(md.sram));
		if (cart.machine == GENESIS && product() == 120096)	/* fact 5.12 */
			for (uint32_t i = 0; i < cart.sram_size; i++)
				md.sram[i] = (uint8_t)first[i & 15];
		fresh = 0;
	}
}
