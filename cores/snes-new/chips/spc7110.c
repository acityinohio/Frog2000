/* SPDX-License-Identifier: MIT
 *
 * chips/spc7110.c: the SPC7110, a chip that unpacks pictures, reads its own ROM, multiplies and divides (Far East of Eden
 * Zero, Momotaro Dentetsu Happy, Super Power League 4).  The clock of the first of these games is in clocks.c.
 *
 * Sources: Fullsnes, the chapters "SNES Cart SPC7110 ..." (memory and ports, unpacking, direct reading, multiply and
 * divide, notes); Super Famicom Development Wiki, "SPC7110": the list of registers and the memory map that was measured
 * on a cartridge.  No source of an emulator was read for it.
 *
 * How the packing works, in short.  The picture is told bit by bit.  What is already known of a bit chooses one of 32
 * places in a small memory, and such a place knows the usual bit and how sure that is.  The packed data is one long binary
 * fraction: a range is cut in two parts for each bit, as large as the two bits are likely, and the fraction says in which
 * part it lies.  In mode 0 four bits belong together and say what is different from the same half two bytes before.  In modes 1 and 2 a dot
 * of 2 or 4 bits is told as a place in the list of colours: first the one on its left, then the one above it, the one on
 * the left of that, and then all others, those used last first.  Mode 1 has a quirk: it takes not the dot on the left, but
 * the one before that.
 *
 * Two slips in the text of Fullsnes, shown by its own examples: after an unusual bit the value goes down by top+1, not by
 * top-1; and planes 2 and 3 are kept at buf_index AND 0F, not at buf_index.
 *
 * What the descriptions leave open, and how it is done here:
 * - Unpacking begins when 4806 is written, and has its first byte at once.
 * - 4805 and 4806 say how many bytes are left out at the beginning.  If bit 1 of 480B is set, the number counts bytes in
 *   mode 0, 2 bytes in mode 1 and 4 bytes in mode 2; that is how the wiki can be understood.
 * - 480C: 80 after the start and 00 with the next read ("reportedly" a read clears it), and so on in turn.  So a
 *   program can wait for either.
 * - Banks 50 and 58 give the same bytes as 4800.  The wiki has 64 KiB of unpacked data in bank 50; for a program that reads
 *   them in order from the first on, there is no difference.
 * - 4809 and 480A keep what the program wrote, and go down by 1 with each byte that it reads after the start.  Bytes that
 *   are left out do not count.  That the chip puts the packed length there ("reportedly") is not done.
 * - 4807 and 4808 do nothing but keep their value.  A mode above 2 in the directory gives zeros.
 * - 4818 counts as soon as both 4814 and 4815 were written after it, as the wiki reports.  If it asks for it, the offset is
 *   then added, and again each time when 4815 is written after 4814 or the other way round, or 4814 alone if it is an
 *   offset of 8 bits.  A read of 4818 gives its value; "reportedly" it does something else that nobody knows.
 * - The direct reading "reportedly" works only after something other than 0 was written to 4813, or in another way that is
 *   not known.  Here it always works.
 * - Multiplication and division take no time.  Bit 0 of 482E switches to numbers with a sign ("reportedly"), and any write
 *   to it clears 4820 to 482D.  A division by 0 gives 0, and the lower half of the dividend as the rest ("reportedly").
 * - 4834 does nothing but keep its value.
 * - Banks 10-1F show the program from 8000 on, as measured, and not the data like D0-DF.
 */
#include <stddef.h>
#include <string.h>
#include "chip.h"
#include "clocks.h"

typedef struct {
	uint8_t reg[0x40];		/* 4800-483F, as they are read; the clock is behind 4840-4842 */
	/* unpacking */
	uint32_t from;			/* the next packed byte in the data ROM */
	uint32_t value;			/* packed bits that are read, the next one highest */
	uint32_t dots;			/* the last 32 bits of the picture */
	uint8_t have, range;		/* how many bits; what is left of the range, less 1 */
	uint8_t mode, active, ready;	/* active: 4806 was written */
	uint8_t left_above;		/* the dot on the left of the one above */
	uint8_t n;			/* bytes of the present block that are out */
	uint8_t second;			/* plane 1 of the row whose plane 0 is out */
	uint8_t place[32];		/* how sure each place is, times 2, + 1 if its usual bit is a 1 */
	uint8_t order[16];		/* the colours, the last one used first */
	uint8_t later[16];		/* planes 2 and 3 of a tile: they come after 0 and 1 */
	/* reading the data ROM */
	uint8_t steps, wrote, wants;	/* 4818 as it counts; which of 4814 and 4815 were written; 4818 waits for both */
	uint8_t unused;
	rtc_t rtc;
} spc7110_t;
#define C ((spc7110_t *)(void *)sn.chip)

enum { PROGRAM = 0x100000 };		/* the first megabyte is the program, the rest the data */

static uint8_t data(uint32_t a)
{
	uint32_t size = cart.size - PROGRAM;

	if (cart.size <= PROGRAM)
		return 0;
	a &= 0xffffff;
	return cart.rom[PROGRAM + (a < size ? a : a % size)];
}
static unsigned word(const spc7110_t *c, unsigned port) { return c->reg[port] | (unsigned)c->reg[port + 1] << 8; }
static uint32_t three(const spc7110_t *c, unsigned port) { return word(c, port) | (uint32_t)c->reg[port + 2] << 16; }
static void put(spc7110_t *c, unsigned port, uint32_t v, unsigned bytes)
{
	for (; bytes--; v >>= 8)
		c->reg[port++] = (uint8_t)v;
}

/* ---------------------------------------------------------------- the memory map */

static uint8_t *place(uint32_t a, int write)
{
	uint32_t bank = a >> 16 & 0x7f, window = bank >> 4 & 3, at = a & 0xfffff, size = cart.size;

	if (a >> 16 == 0x7e || a >> 16 == 0x7f || (!(bank & 0x40) && !(a & 0xe000)))
		return AS_USUAL;			/* WRAM */
	if (!(bank & 0x40) && (a & 0xe000) == 0x6000)
		return cart.sram_size && C->reg[0x30] & 0x80 ? sn.sram : NULL;
	if (write)
		return NULL;
	if (a < 0xc00000) {
		if (bank & 0x40 || !(a & 0x8000))
			return NULL;
		if (window == 1)
			window = 0;
	}
	if (window) {
		if (size <= PROGRAM)
			return NULL;
		size -= PROGRAM;
		at |= (C->reg[0x30 + window] & 7u) << 20;
	}
	return (uint8_t *)(uintptr_t)cart.rom + (window ? PROGRAM : 0) + at % size;
}

/* ---------------------------------------------------------------- unpacking */

/*
 * How sure a place is: a number from 0 to 52; it is kept times 2, + the usual bit.  The table holds the part of the range that
 * the unusual bit gets, and the number after an unusual bit and after a usual one.  0 to 18 take large steps: a place
 * begins there, and one that has become very sure (38) comes back to 5.  Where the two bits are about as likely (a part above 80), an unusual bit is the usual one from then on.
 */
#define S(part, less, more) \
	{ part, 2 * less + (part > 80), 2 * more, 0 }, { part, 2 * less + !(part > 80), 2 * more + 1, 0 },
static const struct sure { uint8_t part, less, more, unused; } sure[2 * 53] = {
	S(90,  1,  1) S(37,  6,  2) S(17,  8,  3) S( 8, 10,  4) S( 3, 12,  5) S( 1, 15,  5)
	S(90,  7,  7) S(63, 19,  8) S(44, 21,  9) S(32, 22, 10) S(23, 23, 11) S(17, 25, 12) S(12, 26, 13)
	S( 9, 28, 14) S( 7, 29, 15) S( 5, 31, 16) S( 4, 32, 17) S( 3, 34, 18) S( 2, 35,  5)
	S(90, 20, 20) S(72, 39, 21) S(58, 40, 22) S(46, 42, 23) S(38, 44, 24) S(31, 45, 25) S(25, 46, 26)
	S(21, 25, 27) S(17, 26, 28) S(14, 26, 29) S(11, 27, 30) S( 9, 28, 31) S( 8, 29, 32) S( 7, 30, 33)
	S( 5, 31, 34) S( 4, 33, 35) S( 4, 33, 36) S( 3, 34, 37) S( 2, 35, 38) S( 2, 36,  5)
	S(88, 39, 40) S(77, 47, 41) S(67, 48, 42) S(59, 49, 43) S(52, 50, 44) S(46, 51, 45) S(41, 44, 46)
	S(37, 45, 24)
	S(86, 47, 48) S(79, 47, 49) S(71, 48, 50) S(65, 49, 51) S(60, 50, 52) S(55, 51, 43)
};
#undef S

/* what the loops hold in registers */
struct unpack { spc7110_t *c; uint32_t value; unsigned have, range; };

static inline unsigned bit(struct unpack *u, unsigned place)
{
	unsigned s = u->c->place[place], left;
	const struct sure *t = &sure[s];

	left = u->range - t->part;
	if (u->value < left << 24) {			/* the usual one */
		if (left >= 128) {
			u->range = left;
			return s & 1;
		}
		u->c->place[place] = t->more;
	} else {
		u->value -= left << 24;
		left = t->part;
		u->c->place[place] = t->less;
		s ^= 1;
	}
	do {
		left <<= 1;
		u->value <<= 1;
		u->have--;
	} while (left < 128);
	u->range = left;
	while (u->have <= 24) {
		u->value |= (uint32_t)data(u->c->from++) << (24 - u->have);
		u->have += 8;
	}
	return s & 1;
}
/* The dot on the left (a), the one above (b) and the one on the left of that (c) are the first in the list of colours,
 * then all others follow, those that were on the left last first.  Gives the colour at this place of the list. */
static inline unsigned colour(uint8_t *order, unsigned a, unsigned b, unsigned c, unsigned place)
{
	unsigned x = order[0], m = 0;

	if (x != a) {					/* a goes to the front */
		do {
			unsigned next = order[++m];

			order[m] = (uint8_t)x;
			x = next;
		} while (x != a);
		order[0] = (uint8_t)a;
	}
	if (!place)
		return a;
	if (b != a && !--place)
		return b;
	if (c != a && c != b && !--place)
		return c;
	for (m = 1;; m++) {
		x = order[m];
		if (x != b && x != c && !--place)
			return x;
	}
}
/* which of these three are the same: 0-4 */
static inline unsigned alike(unsigned a, unsigned b, unsigned c)
{
	return a == b ? b != c : b == c ? 2 : a == c ? 3 : 4;
}

/* the next unpacked byte: a tile comes in the order of the console's memory */
static uint8_t next(spc7110_t *c)
{
	struct unpack u = { c, c->value, c->have, c->range + 1u };
	uint32_t dots = c->dots, planes = 0;
	unsigned n = c->n, was = c->left_above;

	if (c->mode > 2)
		return 0;
	c->n = (uint8_t)((n + 1) & 31);
	if (c->mode == 2 && n & 16)
		return c->later[n & 15];
	if (c->mode && n & 1)
		return c->second;
	if (c->mode == 0)
		for (unsigned half = 0; half < 2; half++) {
			unsigned v = 1;

			for (int i = 0; i < 4; i++)		/* a tree: what is known of these four bits is the place */
				v = v << 1 | bit(&u, 15 * half + v - 1);
			dots = dots << 4 | ((dots >> 12 ^ v) & 15);
		}
	else if (c->mode == 1)
		for (int i = 0; i < 8; i++) {
			unsigned a = dots >> 2 & 3, b = dots >> 14 & 3, k = alike(a, b, was), v = bit(&u, k);

			v = v << 1 | bit(&u, 5 + 2 * k + v);
			v = colour(c->order, a, b, was, v);
			was = b;
			dots = dots << 2 | v;
			planes = planes << 1 | v >> 1 | (v & 1) << 8;
		}
	else
		for (int i = 0; i < 8; i++) {
			unsigned a = dots & 15, b = dots >> 28, v = bit(&u, 0), k;

			if (v)
				v = 2 | bit(&u, 2), k = 13 + (v & 1);
			else
				v = bit(&u, 1), k = 3 + 5 * v + alike(a, b, was);
			v = v << 1 | bit(&u, k);
			/* the last place depends on the one before, but no more than this */
			k = k < 8 ? 15 + 2 * (k - 3) : k < 13 ? 25 : 27 + 2 * (k - 13);
			v = v << 1 | bit(&u, k + (v & 1));
			v = colour(c->order, a, b, was, v);
			was = b;
			dots = dots << 4 | v;
			planes = planes << 1 | v >> 3 | (v & 4) << 6 | (v & 2) << 15 | (v & 1) << 24;
		}
	c->dots = dots;
	c->left_above = (uint8_t)was;
	c->value = u.value;
	c->have = (uint8_t)u.have;
	c->range = (uint8_t)(u.range - 1);
	if (c->mode == 0)
		return (uint8_t)dots;
	c->second = (uint8_t)(planes >> 8);
	if (c->mode == 2) {
		c->later[n] = (uint8_t)(planes >> 16);
		c->later[n + 1] = (uint8_t)(planes >> 24);
	}
	return (uint8_t)planes;
}
static uint8_t unpacked(spc7110_t *c)
{
	if (!c->active)
		return 0;
	put(c, 0x09, word(c, 0x09) - 1, 2);
	return next(c);
}
static void unpack(spc7110_t *c)
{
	uint32_t entry = three(c, 0x01) + 4u * c->reg[0x04], out = word(c, 0x05);

	c->mode = data(entry);
	c->from = (uint32_t)data(entry + 1) << 16 | (uint32_t)data(entry + 2) << 8 | data(entry + 3);
	c->value = 0;
	for (c->have = 0; c->have < 32; c->have += 8)
		c->value = c->value << 8 | data(c->from++);
	c->range = 255;
	c->dots = 0;
	c->n = c->left_above = 0;
	memset(c->place, 0, sizeof(c->place));
	for (unsigned i = 0; i < 16; i++)
		c->order[i] = (uint8_t)i;
	c->active = c->ready = 1;
	if (c->reg[0x0b] & 2 && c->mode < 3)
		out <<= c->mode;
	while (out--)
		next(c);
}

/* ---------------------------------------------------------------- reading the data ROM */

enum { STEP = 1, WITH_OFFSET = 2, STEP_SIGNED = 4, OFFSET_SIGNED = 8, STEP_OFFSET = 16, ADD = 0x60, ADD_8 = 0x20, ADD_16 = 0x40, ADD_AFTER = 0x60 };

static uint32_t wide(unsigned v, int is_signed) { return is_signed ? (uint32_t)(int32_t)(int16_t)v : v; }
static uint32_t offset(const spc7110_t *c) { return wide(word(c, 0x14), c->steps & OFFSET_SIGNED); }
static void move(spc7110_t *c, uint32_t by) { put(c, 0x11, three(c, 0x11) + by, 3); }

static uint8_t direct(spc7110_t *c)
{
	uint32_t step = c->steps & STEP ? wide(word(c, 0x16), c->steps & STEP_SIGNED) : 1;
	uint8_t v = data(three(c, 0x11) + (c->steps & WITH_OFFSET ? offset(c) : 0));

	if (c->steps & STEP_OFFSET)
		put(c, 0x14, word(c, 0x14) + step, 2);
	else
		move(c, step);
	return v;
}
static void offset_written(spc7110_t *c, unsigned which)	/* 1: 4814, 2: 4815 */
{
	unsigned add;

	c->wrote |= (uint8_t)which;
	if (c->wants && c->wrote == 3) {
		c->steps = c->reg[0x18];
		c->wants = 0;
	} else if (c->wants)
		return;
	else if ((c->steps & ADD) == ADD_8 && which == 1)
		c->wrote = 3;
	if (c->wrote != 3)
		return;
	c->wrote = 0;
	add = c->steps & ADD;
	if (add == ADD_8)
		move(c, c->steps & OFFSET_SIGNED ? (uint32_t)(int32_t)(int8_t)c->reg[0x14] : c->reg[0x14]);
	else if (add == ADD_16)
		move(c, offset(c));
}

/* ---------------------------------------------------------------- multiply and divide */

static void multiply(spc7110_t *c)
{
	unsigned a = word(c, 0x20), b = word(c, 0x24);

	put(c, 0x28, c->reg[0x2e] & 1 ? (uint32_t)((int32_t)(int16_t)a * (int16_t)b) : a * b, 4);
}
static void divide(spc7110_t *c)
{
	uint32_t a = word(c, 0x20) | (uint32_t)word(c, 0x22) << 16, b = word(c, 0x26), q = 0, r = a;

	if (c->reg[0x2e] & 1 && b) {		/* the rest has the sign of the dividend */
		uint32_t p = a >> 31 ? 0 - a : a, by = b & 0x8000 ? 0x10000 - b : b;

		q = a >> 31 != b >> 15 ? 0 - p / by : p / by;
		r = a >> 31 ? 0 - p % by : p % by;
	} else if (b) {
		q = a / b;
		r = a % b;
	}
	put(c, 0x28, q, 4);
	put(c, 0x2c, r, 2);
}

/* ---------------------------------------------------------------- the ports */

static int begin(void)
{
	cart.no_clock = cart.header[0x16] != 0xf9;	/* the other two games have F5 */
	return 1;
}
static void power(int reset)
{
	spc7110_t *c = C;

	if (reset)
		rtc4513_select(&c->rtc, 0);
	else
		rtc4513_power(&c->rtc);
	c->rtc.until = 0;
	memset(c, 0, offsetof(spc7110_t, rtc));
	c->reg[0x32] = 1;
	c->reg[0x33] = 2;
}
static void run(uint32_t until) { rtc4513_run(&C->rtc, until); }

/* 4800-4842 in the banks 00-3F and 80-BF: 0-42; the banks 50 and 58: the same as 4800; -1: not this chip */
static int port(uint32_t a)
{
	if ((a & 0xf70000) == 0x500000)
		return 0;
	a &= 0x40ffff;
	return a >= 0x4800 && a < 0x4843 ? (int)(a - 0x4800) : -1;
}
static int read(uint32_t a)
{
	spc7110_t *c = C;
	uint8_t v;
	int i = port(a);

	if (i >= 0x40)
		run(sn.clock);
	switch (i) {
	case 0x00: return unpacked(c);
	case 0x0c:
		v = (uint8_t)(c->active && c->ready ? 0x80 : 0);
		c->ready ^= 1;
		return v;
	case 0x10: return direct(c);
	case 0x1a:
		v = data(three(c, 0x11) + offset(c));
		if ((c->steps & ADD) == ADD_AFTER)
			move(c, offset(c));
		return v;
	case 0x40: return c->rtc.phase != 0;
	case 0x41: return rtc4513_read(&c->rtc);
	case 0x42: return 0x80;
	}
	return (i > 0 && i < 0x0c) || (i > 0x10 && i < 0x19) || (i >= 0x20 && i < 0x35) ? c->reg[i] : -1;
}
/* a part of the banks from first to last, and of the same ones from 80 on */
static void map_part(uint32_t first, uint32_t last, uint32_t from, uint32_t to)
{
	for (; first <= last; first++) {
		snes_map_part(first << 16 | from, first << 16 | to);
		snes_map_part((first | 0x80) << 16 | from, (first | 0x80) << 16 | to);
	}
}
static void write(uint32_t a, uint8_t v)
{
	spc7110_t *c = C;
	uint8_t was;
	int i = port(a);

	if (i >= 0x40)
		run(sn.clock);
	if (i == 0x40)
		rtc4513_select(&c->rtc, v & 1);
	if (i == 0x41)
		rtc4513_write(&c->rtc, v);
	if (i == 0x2e)
		memset(c->reg + 0x20, 0, 14);
	if (!((i > 0 && i < 0x0c) || (i > 0x10 && i < 0x19) || (i >= 0x20 && i < 0x28) || i == 0x2e || (i >= 0x30 && i < 0x35)))
		return;
	was = c->reg[i];
	c->reg[i] = v;
	switch (i) {
	case 0x06: unpack(c); break;
	case 0x14: offset_written(c, 1); break;
	case 0x15: offset_written(c, 2); break;
	case 0x18:
		c->wants = 1;
		c->wrote = 0;
		break;
	case 0x25: multiply(c); break;
	case 0x27: divide(c); break;
	case 0x30:
		if ((was ^ v) & 0x80)
			map_part(0, 0x3f, 0x6000, 0x7fff);
		break;
	case 0x31: case 0x32: case 0x33:
		if ((was ^ v) & 7) {
			uint32_t part = (uint32_t)(i - 0x30) << 20;

			snes_map_part(0xc00000 + part, 0xcfffff + part);
			if (i > 0x31)
				map_part(part >> 16, (part >> 16) + 15, 0x8000, 0xffff);
		}
		break;
	}
}
/* many bytes of 4800 at once.  The address stays, or it is in the banks 50 and 58, where that makes no difference */
static const uint8_t *dma(unsigned channel, uint32_t a, unsigned n)
{
	static uint8_t room[0x2000];

	if (port(a) != 0 || n > sizeof(room) || (n > 1 && !(sn.dma[channel].param & 8) && !(a & 0x400000)))
		return NULL;
	for (unsigned i = 0; i < n; i++)
		room[i] = unpacked(C);
	return room;
}
/* only what would lead out of a table, or into a loop without an end */
static int fits(const void *state)
{
	const spc7110_t *c = state;
	unsigned used = c->mode == 1 ? 4 : 16, colours = 0;

	if (!clock_fits(&c->rtc))
		return 0;
	if (!c->active || c->mode > 2)		/* the next start sets all of it */
		return 1;
	for (int i = 0; i < 32; i++)
		if (c->place[i] >= 2 * 53)
			return 0;
	for (unsigned i = 0; i < used; i++)		/* each of them once */
		if (c->order[i] < used)
			colours |= 1u << c->order[i];
	return colours == (1u << used) - 1 && c->range >= 127 && c->have > 24 && c->have <= 32 && c->n < 32;
}

const chip_t chip_spc7110 = { .name = "SPC7110", .state = sizeof(spc7110_t),
	.clock_at = offsetof(spc7110_t, rtc) + offsetof(rtc_t, kept), .clock_size = sizeof(((rtc_t *)0)->kept),
	.begin = begin, .power = power, .read = read, .write = write, .place = place, .dma = dma, .as_placed = 1, .run = run, .fits = fits };
