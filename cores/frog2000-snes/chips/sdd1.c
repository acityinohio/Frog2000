/* SPDX-License-Identifier: MIT
 *
 * chips/sdd1.c: the S-DD1, a chip that unpacks pictures while a DMA runs (Star Ocean, Street Fighter Alpha 2).
 *
 * Sources: Fullsnes, "SNES Cart S-DD1 (Data Decompressor) (2 games)" and "SNES Cart S-DD1 Decompression Algorithm";
 * Super Famicom Development Wiki, "S-DD1", which tells the same in words.  No source of an emulator was read for it.
 *
 * How the packing works, in short.  Each bit of the picture is guessed from its neighbours: the bit on its left and those
 * above it in the same plane, 3 or 4 of them, choose one of 32 places in a small memory.  Such a place knows the usual bit
 * and how sure that is.  The packed data only says how often in a row the guess was right.  The surer a place is, the
 * longer are the rows: up to 1, 2, 4 ... 128 bits.  There is one row under way for each of these eight lengths, and all
 * places that are equally sure take their bits from the same one.
 *
 * What the descriptions leave open, and how it is done here:
 * - After power on the four windows from C0 on show the first four megabytes, in order.  In the banks 00-3F and 80-BF the
 *   first two lie from 8000 on, as in other cartridges of this kind.
 * - Where the battery memory of Star Ocean lies.  Here it is in both usual places: at 6000 to 7FFF in the banks 00-3F and
 *   80-BF, and in the banks 70-7D.
 * - A stream that reaches the end of a window goes on in the ROM, whatever the next window shows.
 * - The bit in 4801 goes off after any DMA of its channel to a port, also if nothing was unpacked: not from the ROM, or
 *   without the bit in 4800.  After one in the other direction it stays.  Bytes that HDMA copies are never unpacked.
 * - Bits 3 to 7 of 4804 to 4807 do nothing.  Star Ocean writes 0 to 4802 and 4803: they do nothing, either.
 * - The real chip hangs when hundreds of 1 bits follow each other in the packed data, as it cannot read that fast.  No
 *   game is known to ask for such data.  This one does not hang.
 */
#include <string.h>
#include "chip.h"

#define REG (sn.chip)			/* 4800-4807: all that a state needs */

/* ---------------------------------------------------------------- the memory map */

static uint32_t rom_at(uint32_t a)	/* which byte of the ROM the console finds at an address of the cartridge */
{
	if (a < 0xc00000)
		return (a & 0x7f0000) >> 1 | (a & 0x7fff);
	return (REG[4 + (a >> 20 & 3)] & 7u) << 20 | (a & 0xfffff);
}
static uint8_t *place(uint32_t a, int write)
{
	if (a >= 0xc00000)
		return write ? NULL : (uint8_t *)(uintptr_t)cart_rom(rom_at(a));
	if (!(a & 0x400000) && (a & 0xe000) == 0x6000 && cart.sram_size)
		return sn.sram;
	return AS_USUAL;
}

/* ---------------------------------------------------------------- unpacking */

/*
 * How sure a place is: a number from 0 to 32.  A place holds 16 times that number, + 2 times the length of its rows (as a
 * power of 2), + the usual bit; so the loop needs the table only at the end of a row: [how sure][the usual bit][0: a full
 * row, 1: a wrong guess] is what the place holds then.
 */
static uint16_t steps[33][2][2];
static uint8_t turned[256];			/* a byte with its bits in the other order */

static struct {
	const uint8_t *from, *end;		/* the next packed byte; so far they lie in one piece */
	uint32_t address;			/* where "end" lies in the ROM */
	uint32_t bits;				/* packed bits that are read, the next one lowest */
	unsigned have;				/* how many */
	uint16_t place[2][16];			/* of the lower and the upper plane of a pair */
	uint16_t left[8];			/* of the row of each length: twice the right guesses to come, + 1 if a wrong one follows */
	unsigned before[8];			/* the last bits of each plane, the newest is bit 1, and bit 0 is 0 */
	unsigned far, near;			/* which of them choose the place: 2 or 3 from above, and 1 or 2 on the left */
	unsigned planes, plane, line;		/* 2, 4, 8, or 0: whole bytes; the lower plane of the present pair */
	uint8_t second;				/* the byte of the upper plane, if it waits */
	uint8_t waits;
	uint8_t on, channel;			/* a DMA is under way, of this channel */
	uint16_t next, count;			/* and goes on with this address and so many bytes left */
} u;

static void tables(void)
{
	static const uint8_t after_first[8] = { 1, 2, 4, 8, 12, 16, 18, 22 };	/* from 25-32 after a wrong guess */
	uint16_t holds[33];

	/* 1-24: up and down by one, four each with rows of 1, 2, 4 and 8, two each with 16 to 128.  A place begins with 0,
	 * then 25, and from there it goes up in large steps until the first wrong guess */
	for (unsigned s = 0; s < 33; s++)
		holds[s] = (uint16_t)(s << 4 | (!s ? 0 : s > 24 ? s - 25 : s < 17 ? (s - 1) / 4 : (s - 9) / 2) << 1);
	for (unsigned s = 0; s < 33; s++)
		for (unsigned usual = 0; usual < 2; usual++) {
			steps[s][usual][0] = (uint16_t)(holds[!s ? 25 : s == 24 || s == 32 ? 24 : s + 1] | usual);
			steps[s][usual][1] = (uint16_t)(holds[!s ? 25 : s == 1 ? 1 : s > 24 ? after_first[s - 25] : s - 1] |
							(s < 2 ? !usual : usual));	/* only there the usual bit changes */
		}
	for (unsigned i = 0; i < 256; i++)
		for (unsigned k = 0; k < 8; k++)
			turned[i] |= (uint8_t)((i >> k & 1) << (7 - k));
}
static void piece(void)			/* the next 8 KiB of the ROM at most */
{
	u.from = cart_rom(u.address);
	u.end = u.from + 0x2000 - (u.address & 0x1fff);
	u.address = (u.address | 0x1fff) + 1;
}
static void start(uint32_t address)
{
	static const uint8_t planes[4] = { 2, 8, 4, 0 };
	static const uint16_t far[4] = { 0x380, 0x300, 0x180, 0x300 };	/* the 7th, 8th and 9th bit before; and the 1st, or 1st and 2nd */
	unsigned head;

	if (!turned[1])
		tables();
	memset(&u, 0, sizeof(u));
	u.address = rom_at(address);
	piece();
	head = *u.from++;
	u.planes = planes[head >> 6];
	u.far = far[head >> 4 & 3];
	u.near = (head >> 4 & 3) == 3 ? 6 : 2;
	u.bits = turned[head] >> 4;		/* four bits are the head */
	u.have = 4;
}

/* what the loops hold in registers */
struct run { const uint8_t *from; uint32_t bits; unsigned have; };

static inline unsigned row(struct run *r, unsigned length)	/* a new row */
{
	unsigned most = (1u << length) - 1, n;

	if (r->have < 8) {
		if (r->from == u.end) {
			piece();
			r->from = u.from;
		}
		r->bits |= (uint32_t)turned[*r->from++] << r->have;
		r->have += 8;
	}
	if (!(r->bits & 1)) {			/* 0: a full one */
		r->bits >>= 1;
		r->have--;
		return 2 * (most + 1);
	}
	n = r->bits >> 1 & most;		/* 1, and by how many right guesses it is shorter than it could be */
	r->bits >>= length + 1;
	r->have -= length + 1;
	return 2 * (most - n) + 1;
}
/* the next bit of the plane whose last ones are x: gives x with it */
static inline unsigned bit(struct run *r, uint16_t *place, unsigned x, unsigned far, unsigned near)
{
	uint16_t *p, *l;
	unsigned s, left;

	p = (uint16_t *)(void *)((uint8_t *)place + ((x & far) >> 5 | (x & near)));	/* bit 0 of x is 0, so this is a place */
	s = *p;
	l = (uint16_t *)(void *)((uint8_t *)u.left + (s & 14));				/* and so is this */
	left = *l;
	if (left > 2) {				/* the usual case: in the middle of a row */
		*l = (uint16_t)(left - 2);
		return (x | (s & 1)) << 1;
	}
	if (!left && (left = row(r, s >> 1 & 7)) > 2)
		*l = (uint16_t)(left - 2);
	else {
		*l = 0;				/* the row is over: the place learns from it */
		*p = steps[s >> 4][s & 1][left & 1];
		s ^= left & 1;
	}
	return (x | (s & 1)) << 1;
}
static void bytes(uint8_t *to, unsigned n)
{
	struct run r = { u.from, u.bits, u.have };
	unsigned far = u.far, near = u.near;

	if (n && u.waits) {
		*to++ = u.second;
		u.waits = 0;
		n--;
	}
	if (!u.planes)				/* a dot is a byte: mode 7 */
		for (; n; n--) {
			unsigned v = 0;

			for (unsigned k = 0; k < 8; k++) {
				u.before[k] = bit(&r, u.place[k & 1], u.before[k], far, near);
				v |= (u.before[k] >> 1 & 1) << k;
			}
			*to++ = (uint8_t)v;
		}
	while (n) {				/* 8 dots of two planes, dot by dot */
		unsigned a = u.before[u.plane], b = u.before[u.plane + 1];

		for (int i = 0; i < 8; i++) {
			a = bit(&r, u.place[0], a, far, near);
			b = bit(&r, u.place[1], b, far, near);
		}
		u.before[u.plane] = a;
		u.before[u.plane + 1] = b;
		if (++u.line == 8) {
			u.line = 0;
			u.plane = (u.plane + 2) & (u.planes - 1);
		}
		*to++ = (uint8_t)(a >> 1);
		if (!--n) {
			u.second = (uint8_t)(b >> 1);
			u.waits = 1;
			break;
		}
		*to++ = (uint8_t)(b >> 1);
		n--;
	}
	u.from = r.from;
	u.bits = r.bits;
	u.have = r.have;
}

/* ---------------------------------------------------------------- the ports, and DMA */

static int begin(void) { return 1; }
static void power(int reset)
{
	(void)reset;
	memset(REG, 0, 8);
	for (unsigned i = 0; i < 4; i++)
		REG[4 + i] = (uint8_t)i;
	u.on = 0;
}
static int port(uint32_t a) { return !(a & 0x400000) && (a & 0xfff8) == 0x4800; }
static int read(uint32_t a) { return port(a) ? REG[a & 7] : -1; }
static void write(uint32_t a, uint8_t v)
{
	unsigned i = a & 7, was = REG[i];

	if (!port(a))
		return;
	if (i < 2)
		u.on = 0;
	REG[i] = v;
	if (i >= 4 && (was ^ v) & 7)
		snes_map_part(0x800000 + (i << 20), 0x8fffff + (i << 20));
}
static const uint8_t *dma(unsigned channel, uint32_t a, unsigned n)
{
	static uint8_t room[0x2000];
	const dma_t *d = &sn.dma[channel];

	if (!(REG[1] & sn.dma_on & 1 << channel))
		return NULL;
	if (d->count == (uint16_t)n)			/* the last ones */
		REG[1] &= (uint8_t)~(1 << channel);
	if (!(REG[0] & 1 << channel) || n > sizeof(room) || (a < 0xc00000 && (a & 0x408000) != 0x8000))
		return NULL;
	if (!u.on || u.channel != channel || u.next != (uint16_t)a || u.count != d->count) {	/* it begins */
		start(a);
		u.on = 1;
		u.channel = (uint8_t)channel;
	}
	bytes(room, n);
	u.next = (uint16_t)(d->param & 8 ? a : d->param & 0x10 ? a - n : a + n);
	u.count = (uint16_t)(d->count - n);
	u.on = u.count != 0;
	return room;
}

const chip_t chip_sdd1 = { .name = "S-DD1", .state = 8, .begin = begin, .power = power, .read = read, .write = write, .place = place, .dma = dma };
