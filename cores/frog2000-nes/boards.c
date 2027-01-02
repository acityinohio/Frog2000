/* SPDX-License-Identifier: MIT
 *
 * boards.c: all boards that are not in cart.c, about 110 numbers.
 *
 * Every board keeps what was written to it in nes.board (B), and its maps() makes from that where everything lies.  So
 * a write has three steps: bring the picture chip up to this clock, keep the value, cart_maps().  Most boards are no
 * more than that: a few chips that keep the last value (or the last address) that was written.  They are all in one
 * function, latches_maps(), a few lines each.  Behind them come the chips with registers of their own, by maker.
 *
 * Interrupts.  Counters of clocks all work alike: X_until() says in how many clocks from B.now the interrupt comes,
 * X_pass(n) lets n clocks go by.  A write to a counter in clock c first lets c itself go by with the old values, so the
 * first clock with new ones is c + 1.  Counters of lines borrow the one of the MMC3 from cart.c.
 *
 * Here: 15, 16, 18, 19, 21-26, 28, 30, 32, 33, 36, 37, 40-50, 52, 56-58, 60-62, 65, 67, 68, 70, 72-80, 82, 85-89,
 * 91-97, 105, 112-115, 117, 133, 140, 146, 150-154, 157, 159, 163, 180, 182, 184, 185, 188, 189, 191, 192, 194,
 * 200-203, 205, 207, 210, 212, 213, 218, 225-234, 240-246, 255.
 * Not here, because too little is known: 6, 8, 17 (games changed for copiers), 51, 83, 90 (160, 209, 211), 168, 204,
 * 222, and the numbers of N.1.  99 (Vs. System) needs the register 4016 of the console, which a board does not see.
 *
 * Sources: facts/cartridges.md; "M18.2", "L.1" and so on in the comments are its numbers.
 * No source of an emulator was read for it.
 *
 * What nobody knows, or what the file does not say, and how it is done here:
 * - Old files with the numbers 16, 21, 23, 25, 85 do not say which of two chips it is.  Both listen then, each where it
 *   has its registers (M16.2, M21.2); memory at 6000 is always on in 21, 23, 25.
 * - LZ93D50: if it is started with 0 it interrupts at once like the FCG-1; behind 0 it goes on to FFFF (O6).
 * - SS 88006: mirroring 2 and 3 are one screen, lower and upper (O7).
 * - An EEPROM has a byte as soon as it has answered it; the real one needs some milliseconds and does not answer
 *   meanwhile.  Programs wait for that, so they do not notice.  Without a card the reader of the Datach sees black.
 * - Speech chips are silent: their samples are not in the file.
 * - 105: the four switches are as in the contest, 6:14 minutes (O8).
 * - 230: Contra first, the button exchanges it with the others.
 * - 30: a program can change 7 sectors of 4 KiB; the memory seems to be worn out for more than that.
 */
#include <string.h>
#include "boards.h"

#define B nes.board
#define R (nes.board.reg)
enum { ONCE = 62 };			/* reg[62]: the save file was looked at; it comes after cart_load() */

static void set(unsigned reg, uint8_t v, int32_t clock)	/* a register that does no more than to say what lies where */
{
	if (R[reg] == v)
		return;
	ppu_to(clock);
	R[reg] = v;
	cart_maps();
}
static void no_memory(void) { ram6000(0, 0, 0); }
static void first_and_last(int bank) { prg16(0, bank); prg16(1, -1); }
static void one_or_two(int bank, bool twice)		/* 16 KiB twice, or the 32 KiB in which they are */
{
	prg16(0, twice ? bank : bank & ~1);
	prg16(1, twice ? bank : bank | 1);
}
static unsigned side(unsigned how, unsigned table)	/* 2.9: which half does a name table show? */
{
	return how == MIRROR_DOWN ? table & 1 : how == MIRROR_ACROSS ? table >> 1 & 1 : how - MIRROR_LOW;
}
static void three_and_one(void)				/* an odd one of Sachen and others: A A over A B */
{
	mirror(MIRROR_LOW);
	names(3, 1);
}
static void no_patterns(void)				/* 2.17 */
{
	nes_vrd_new = 1;
	memset(nes_vrd, 0, 8 * sizeof nes_vrd[0]);
	memset(nes_vwr, 0, 8 * sizeof nes_vwr[0]);
}

/* ---------------------------------------------------------------- counters of clocks */

static void clocks_to(int32_t clock, int32_t until, void (*pass)(int32_t))
{
	int32_t n = clock - B.now;

	if (n <= 0)
		return;
	if (n > 0x2a000000)				/* only from a state that is damaged */
		n = 0x2a000000;
	if (n >= until)
		B.irq = 1;
	pass(n);
	B.now = clock;
}
#define CLOCKS(board) \
	static void board##_to(int32_t clock) { clocks_to(clock, board##_until(), board##_pass); } \
	static int32_t board##_irq_at(void) \
	{ \
		int32_t until = board##_until(); \
		return B.irq || until == NEVER ? NEVER : B.now + until - 1; \
	}

/* A counter goes up from count for n steps; behind size - 1 comes latch */
static int32_t goes_up(int32_t count, int32_t n, int32_t latch, int32_t size)
{
	count &= size - 1;
	latch &= size - 1;
	return count + n < size ? count + n : latch + (n - (size - count)) % (size - latch);
}

/* ---------------------------------------------------------------- boards with simple latches */

/* reg[i]: what was written last to register i, bank[i]: the address of that write.  reg[4-7]: small memories.
 * reg[8]: how often the reset button was pressed, for those that notice it */

/* Boards that do not listen at 8000-FFFF alone: (address & mask) == match is register first + (address & lines) */
static const struct { uint8_t mapper; uint16_t mask, match; uint8_t first, lines; } places[] = {
	{ 41, 0xf800, 0x6000, 1, 0 }, { 41, 0x8000, 0x8000, 0, 0 },
	{ 46, 0xe000, 0x6000, 1, 0 }, { 46, 0x8000, 0x8000, 0, 0 },
	{ 57, 0x8800, 0x8000, 0, 0 }, { 57, 0x8800, 0x8800, 1, 0 },
	{ 58, 0xc000, 0xc000, 0, 0 }, { 213, 0xc000, 0xc000, 0, 0 }, { 62, 0xc000, 0x8000, 0, 0 },
	{ 79, 0xe100, 0x4100, 0, 0 }, { 146, 0xe100, 0x4100, 0, 0 }, { 113, 0xe100, 0x4100, 0, 0 },
	{ 133, 0xe100, 0x4100, 0, 0 }, { 86, 0xf000, 0x6000, 0, 0 }, { 87, 0xe000, 0x6000, 0, 0 },
	{ 97, 0xc000, 0x8000, 0, 0 }, { 140, 0xe000, 0x6000, 0, 0 }, { 184, 0xe000, 0x6000, 0, 0 },
	{ 225, 0x8000, 0x8000, 0, 0 }, { 225, 0xf800, 0x5800, 4, 3 },
	{ 255, 0x8000, 0x8000, 0, 0 }, { 255, 0xf800, 0x5800, 4, 3 },
	{ 226, 0x8000, 0x8000, 0, 1 }, { 232, 0xc000, 0xc000, 0, 0 }, { 232, 0xc000, 0x8000, 1, 0 },
	{ 240, 0xf000, 0x4000, 0, 0 }, { 240, 0xf000, 0x5000, 0, 0 }, { 246, 0xf800, 0x6000, 0, 7 },
};

static void latches_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = a >= 0x8000 ? 0 : 64;

	for (unsigned i = 0; i < sizeof places / sizeof places[0]; i++) {
		if (places[i].mapper != cart.mapper)
			continue;
		reg = 64;
		if ((a & places[i].mask) == places[i].match) {
			reg = places[i].first + (a & places[i].lines);
			break;
		}
	}
	if (reg == 64 || (R[reg] == v && B.bank[reg] == a))
		return;
	if (cart.mapper == 41 && reg == 0 && !(B.bank[1] & 4))		/* L.1 */
		return;
	ppu_to(clock);
	R[reg] = v;
	B.bank[reg] = a;
	cart_maps();
}

static bool m185_on(void)			/* M185.1, M185.2 */
{
	if (cart.submapper >= 4)
		return (R[0] & 3) == (cart.submapper & 3);
	return R[0] & 15 && R[0] != 0x13;
}

static void of_226(unsigned first)		/* L.1: 226, 230, 233 */
{
	one_or_two((int)(first + (R[0] & 31)), R[0] & 0x20);
	chr8(0);
}

static void latches_maps(void)
{
	unsigned v = R[0], a = B.bank[0], n;

	switch (cart.mapper) {
	case 15:				/* M15.1 */
		n = v & 63;
		for (unsigned i = 0; i < 4 && (a & 3) == 2; i++)
			prg8(i, (int)(n * 2 | v >> 7));
		if ((a & 3) != 2)
			prg16(0, (int)n), prg16(1, (int)((a & 3) == 0 ? n | 1 : (a & 3) == 1 ? n | 7 : n));
		chr8(0);
		mirror(v >> 6 & 1);
		break;
	case 41:				/* L.1, and all below that have no other number */
		no_memory();
		a = B.bank[1];
		prg32(a & 7);
		chr8((a >> 1 & 12) | (v & 3));
		mirror(a >> 5 & 1);
		break;
	case 43:				/* the first chip has 1 MiB, the second 512 KiB */
		n = (a >> 8 & 3) * 64 + (a & 31) * 2;
		if (a & 0x800)
			one_or_two((int)(n | (a >> 12 & 1)), true);
		else
			one_or_two((int)n, false);
		if (n >= cart.prg_size >> 14)
			memset(nes_rd + 16, 0, 16 * sizeof nes_rd[0]);
		chr8(0);
		mirror(a >> 13 & 1);
		break;
	case 46:
		no_memory();
		prg32((R[1] & 15) * 2 + (v & 1));
		chr8((R[1] >> 4) * 8 + (v >> 4 & 7));
		break;
	case 57:
		one_or_two(R[1] >> 5, !(R[1] & 16));
		chr8(((v | R[1]) & 7) | (v >> 3 & 8));
		mirror(R[1] >> 3 & 1);
		break;
	case 58:
	case 213:
		one_or_two(a & 7, a & 0x40);
		chr8(a >> 3 & 7);
		mirror(a >> 7 & 1);
		break;
	case 60:				/* M60.1 */
		one_or_two(R[8] & 3, true);
		chr8(R[8] & 3);
		break;
	case 61:
		one_or_two((a & 15) * 2 | (a >> 5 & 1), a & 16);
		chr8(0);
		mirror(a >> 7 & 1);
		break;
	case 62:
		one_or_two((a & 0x40) | (a >> 8 & 63), a & 0x20);
		chr8((a & 31) * 4 + (v & 3));
		mirror(a >> 7 & 1);
		break;
	case 70:				/* M70.1 */
		first_and_last(v >> 4);
		chr8(v & 15);
		break;
	case 152:
		first_and_last(v >> 4 & 7);
		chr8(v & 15);
		mirror(MIRROR_LOW + (v >> 7));
		break;
	case 78:				/* M70.1, M70.2 */
		first_and_last(v & 7);
		chr8(v >> 4);
		if (cart.submapper == 3 || (cart.submapper == 0 && cart.mirror == MIRROR_FOUR))
			mirror(v & 8 ? MIRROR_DOWN : MIRROR_ACROSS);
		else
			mirror(MIRROR_LOW + (v >> 3 & 1));
		break;
	case 77:				/* M77.1 */
		prg32(v & 15);
		chr2(0, v >> 4);
		for (unsigned i = 2; i < 8; i++)
			chr1_ram(i, (int)i);
		mirror(MIRROR_FOUR);
		break;
	case 79:
	case 146:
		prg32(v >> 3 & 1);
		chr8(v & 7);
		break;
	case 113:
		prg32(v >> 3 & 7);
		chr8((v >> 3 & 8) | (v & 7));
		mirror(v & 0x80 ? MIRROR_DOWN : MIRROR_ACROSS);
		break;
	case 133:
		prg32(v >> 2 & 1);
		chr8(v & 3);
		break;
	case 86:
		no_memory();
		prg32(v >> 4 & 3);
		chr8((v >> 4 & 4) | (v & 3));
		break;
	case 87:
		no_memory();
		prg32(0);
		chr8((v & 1) << 1 | (v >> 1 & 1));
		break;
	case 89:
		first_and_last(v >> 4 & 7);
		chr8((v >> 4 & 8) | (v & 7));
		mirror(MIRROR_LOW + (v >> 3 & 1));
		break;
	case 93:
		first_and_last(v >> 4 & 7);
		chr8(0);
		if (!(v & 1))
			no_patterns();
		break;
	case 94:
		first_and_last(v >> 2 & 7);
		chr8(0);
		break;
	case 97:				/* M77.2 */
		prg16(0, -1);
		prg16(1, v & 31);
		chr8(0);
		mirror(v & 0x80 ? MIRROR_DOWN : MIRROR_ACROSS);
		break;
	case 140:
		no_memory();
		prg32(v >> 4 & 3);
		chr8(v & 15);
		break;
	case 180:
		prg16(0, 0);
		prg16(1, v & 7);
		chr8(0);
		break;
	case 184:
		no_memory();
		prg32(0);
		chr4(0, v & 7);
		chr4(1, (v >> 4 & 3) | 4);
		break;
	case 185:
		prg32(0);
		chr8(0);
		if (!m185_on())
			no_patterns();
		break;
	case 188:				/* the board's own program is in the second 128 KiB */
		no_memory();
		prg16(0, (v & 15) ^ 8);
		prg16(1, 7);
		chr8(0);
		break;
	case 200:				/* M200.1 */
		n = cart.submapper == 1 ? a & 7 : a & 15;
		one_or_two((int)n, true);
		chr8((int)n);
		mirror(a >> (cart.submapper == 1 ? 2 : 3) & 1);
		break;
	case 201:
		prg32(a & 255);
		chr8(a & 255);
		break;
	case 202:
		one_or_two(a >> 1 & 7, (a & 9) != 9);
		chr8(a >> 1 & 7);
		mirror(a & 1);
		break;
	case 203:
		one_or_two(v >> 2, true);
		chr8(v & 3);
		break;
	case 212:
		no_memory();
		one_or_two(a & 7, !(a & 0x4000));
		chr8(a & 7);
		mirror(a >> 3 & 1);
		break;
	case 218:				/* M218.1: the console's own 2 KiB for everything */
		prg32(0);
		n = cart.wires == 0 ? 1 : cart.wires == 1 ? 0 : cart.wires == 8 ? 2 : 3;
		nes_vrd_new = 1;
		for (unsigned i = 0; i < 16; i++) {
			unsigned half = (i >= 12 ? i - 4 : i) >> n & 1;

			nes_vrd[i] = nes_vwr[i] = (uintptr_t)nes.vram + half * 0x400 - (i << 10);
		}
		B.mirror = MIRROR_OWN;
		break;
	case 225:
	case 255:
		n = a >> 8 & 0x40;
		one_or_two((int)(n | (a >> 6 & 63)), a & 0x1000);
		chr8((int)(n | (a & 63)));
		mirror(a >> 13 & 1);
		break;
	case 226:
		of_226((v >> 2 & 0x20) | (R[1] & 1) << 6);
		mirror(v & 0x40 ? MIRROR_DOWN : MIRROR_ACROSS);
		if (R[1] & 2)
			memset(nes_vwr, 0, 8 * sizeof nes_vwr[0]);
		break;
	case 227:				/* L.2 */
		n = a >> 2 & 31;
		prg16(0, (int)(a & 1 ? n & ~1u : n));
		if (a & 0x80)
			prg16(1, (int)(a & 1 ? n | 1 : n));
		else
			prg16(1, (int)(a & 0x200 ? n | 7 : n & ~7u));
		chr8(0);
		if (a & 0x80 && !cart.battery_size)
			memset(nes_vwr, 0, 8 * sizeof nes_vwr[0]);
		mirror(a >> 1 & 1);
		break;
	case 228:				/* L.4: the third of four chips is not there */
		n = a >> 11 & 3;
		one_or_two((int)((n == 3 ? 2 : n) * 32 + (a >> 6 & 31)), a & 0x20);
		if (n == 2)
			memset(nes_rd + 16, 0, 16 * sizeof nes_rd[0]);
		chr8((a & 15) * 4 + (v & 3));
		mirror(a >> 13 & 1);
		break;
	case 229:
		one_or_two(a & 31, a & 0x1e);
		chr8(a & 31);
		mirror(a >> 5 & 1);
		break;
	case 230:
		if (R[8] & 1) {
			of_226(8);
			mirror(v & 0x40 ? MIRROR_DOWN : MIRROR_ACROSS);
		} else {
			prg16(0, v & 7);
			prg16(1, 7);
			chr8(0);
			mirror(MIRROR_DOWN);
		}
		break;
	case 231:
		prg16(0, a & 0x1e);
		prg16(1, (a & 0x1e) | (a >> 5 & 1));
		chr8(0);
		mirror(a >> 7 & 1);
		break;
	case 232:				/* M71.1, M71.2 */
		n = cart.submapper == 1 ? (R[1] >> 4 & 1) | (R[1] >> 2 & 2) : R[1] >> 3 & 3;
		prg16(0, (int)(n * 4 + (v & 3)));
		prg16(1, (int)(n * 4 + 3));
		chr8(0);
		break;
	case 233:
		of_226((R[8] & 1) << 5);
		if (v >> 6 == 0)
			three_and_one();
		else
			mirror(v >> 6 == 1 ? MIRROR_DOWN : v >> 6 == 2 ? MIRROR_ACROSS : MIRROR_HIGH);
		break;
	case 240:
		prg32(v >> 4);
		chr8(v & 15);
		break;
	case 241:
		prg32(v);
		chr8(0);
		break;
	case 242:
		prg32(a >> 3 & 15);
		chr8(0);
		mirror(a >> 1 & 1);
		break;
	case 246:
		for (unsigned i = 0; i < 4; i++)
			prg8(i, R[i]), chr2(i, R[4 + i]);
		nes_rd[12] = nes_wr[12] = 0;
		break;
	}
}

static uint8_t latches_read(uint16_t a, int32_t clock)
{
	uint8_t bus = nes.cpu.bus;

	(void)clock;
	if ((cart.mapper == 225 || cart.mapper == 255) && (a & 0xf800) == 0x5800)
		return (bus & 0xf0) | (R[4 + (a & 3)] & 15);
	if (cart.mapper == 188 && a >= 0x6000 && a < 0x8000)
		return bus & 0xf8;				/* nobody presses a button */
	if (cart.mapper == 212 && a >= 0x6000 && a < 0x8000)
		return (bus & 0x70) | (a & 16 ? 0 : 0x80);
	if (cart.mapper == 241 && a >= 0x5ff0 && a < 0x6000)
		return bus | 0x40;
	return bus;
}

static void latches_reset(void)				/* 2.3, M60.1, L.1 */
{
	memset(R, 0, 8);
	memset(B.bank, 0, sizeof B.bank);
	R[8]++;
}
static void m246_power(void) { R[3] = 0xff; }

/* 72, 92 (M72.1).  reg[0]: what was written last, reg[1]: bank of the program, reg[2]: of the patterns */
static void m72_maps(void)
{
	if (cart.mapper == 72)
		first_and_last(R[1] & 7);
	else
		prg16(0, 0), prg16(1, R[1] & 15);
	chr8(R[2]);
}
static void m72_write(uint16_t a, uint8_t v, int32_t clock)
{
	uint8_t rises = v & ~R[0];

	if (a < 0x8000)
		return;
	R[0] = v;
	if (rises & 0x80)
		set(1, v & 15, clock);
	if (rises & 0x40)
		set(2, v & 15, clock);
}

/* 244 (M244.1).  reg[0]: bank of the program, reg[1]: of the patterns */
static unsigned swapped(unsigned n, unsigned i, unsigned k)		/* bits i and k change places */
{
	return (n & ~(1u << i | 1u << k)) | (n >> i & 1) << k | (n >> k & 1) << i;
}
static void m244_maps(void) { prg32(R[0]); chr8(R[1]); }
static void m244_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned n = v & 7;

	if (a < 0x8000)
		return;
	if (!(v & 8)) {
		n = v & 0x20 ? swapped(v & 3, 0, 1) : v & 3;
		set(0, (uint8_t)(v & 0x10 ? n ^ 3 : n), clock);
		return;
	}
	if ((v & 0x70) == 0x70) {
		n ^= 7;
	} else {
		if (v & 0x10)
			n = swapped(n, 0, 1);
		if (v & 0x20)
			n = swapped(n, 1, 2);
		if (v & 0x40)
			n = swapped(n, 2, 0);
	}
	set(1, (uint8_t)n, clock);
}

/* 234 (L.3): reads count like writes, so F800-FFFF is not plain memory.  reg[0]: R1, reg[1]: R2 */
static void m234_maps(void)
{
	unsigned first = R[0] & 15, chip = R[0] >> 5 & 1;

	if (R[0] & 0x40) {
		prg32((int)(chip * 16 + (first & 14) + (R[1] & 1)));
		chr8((int)(chip * 64 + (first & 14) * 4 + (R[1] >> 4 & 7)));
	} else {
		prg32((int)(chip * 16 + first));
		chr8((int)(chip * 64 + first * 4 + (R[1] >> 4 & 3)));
	}
	if (chip && (R[0] & 0x10 || cart.prg_size <= 0x80000)) {
		memset(nes_rd + 16, 0, 16 * sizeof nes_rd[0]);
		no_patterns();
	}
	nes_rd[31] = 0;
	mirror(R[0] >> 7);
}
static void m234_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0xf800 && nes_rd[30])			/* the conflict; it is the same 8 KiB */
		v &= *(const uint8_t *)(nes_rd[30] + a);
	if (a >= 0xff80 && a < 0xffa0 && !(R[0] & 0x3f))
		set(0, v, clock);
	else if (a >= 0xffe8 && a < 0xfff8)
		set(1, v, clock);
}
static uint8_t m234_read(uint16_t a, int32_t clock)
{
	uint8_t v = nes.cpu.bus;

	if (a >= 0xf800) {
		if (nes_rd[30])
			v = *(const uint8_t *)(nes_rd[30] + a);
		m234_write(a, v, clock);
	}
	return v;
}

/* 36 (M36).  reg[0]: patterns, reg[1]: R, reg[2]: P, reg[3]: it counts, reg[4]: it inverts, reg[5]: the program */
static void m36_maps(void) { prg32(R[5] & 3); chr8(R[0] & 15); }
static void m36_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000) {
		set(5, R[1], clock);
		return;
	}
	if ((a & 0xe200) == 0x4200)
		set(0, v & 15, clock);
	switch (a & 0xe103) {
	case 0x4100: R[1] = (R[3] ? R[1] + 1 : R[4] ? ~R[2] : R[2]) & 3; break;
	case 0x4101: R[4] = v >> 4 & 1; break;
	case 0x4102: R[2] = v >> 4 & 3; break;
	case 0x4103: R[3] = v >> 4 & 1; break;
	}
}
static uint8_t m36_read(uint16_t a, int32_t clock)
{
	(void)clock;
	return (a & 0xe100) == 0x4100 ? (nes.cpu.bus & 0xcf) | R[1] << 4 : nes.cpu.bus;
}

/* 150, 243 (M150.1).  reg[0-7]: the registers, reg[8]: which of them */
static void m150_maps(void)
{
	int low = cart.mapper == 150 ? (R[4] & 1) * 4 + (R[6] & 3) : (R[6] & 3) * 2 + (R[4] & 1);

	no_memory();
	prg32(R[5] & 7);
	chr8((R[2] & 1) * 8 + low);
	switch (R[7] >> 1 & 3) {
	case 0: three_and_one(); break;
	case 1: mirror(MIRROR_ACROSS); break;
	case 2: mirror(MIRROR_DOWN); break;
	case 3: mirror(MIRROR_HIGH); break;
	}
}
static void m150_write(uint16_t a, uint8_t v, int32_t clock)
{
	if ((a & 0xc101) == 0x4100)
		R[8] = v & 7;
	else if ((a & 0xc101) == 0x4101)
		set(R[8] & 7, v & 7, clock);
}
static uint8_t m150_read(uint16_t a, int32_t clock)
{
	(void)clock;
	return (a & 0xc101) == 0x4101 ? (nes.cpu.bus & 0xf8) | R[R[8] & 7] : nes.cpu.bus;
}

/* 96 and 163 look at the picture chip: bit 9 (and 8) of the first address 2000-2FFF behind one of the patterns.
 * reg[9]: these bits, reg[10]: the last address was in 2000-3FFF */
static bool new_place(uint16_t a)
{
	bool rises = a & 0x2000 && !R[10];
	uint8_t place = a >> 8 & 3;

	R[10] = a >> 13 & 1;
	if (!rises || R[9] == place)
		return false;
	R[9] = place;
	return true;
}

static void m96_patterns(void) { chr4(0, (R[0] & 4) + (R[9] & 3)); chr4(1, (R[0] & 4) + 3); }	/* M96.1 */
static void m96_maps(void) { prg32(R[0] & 3); m96_patterns(); }
static void m96_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000)
		set(0, v, clock);
}
static uint8_t m96_look(uint16_t a, unsigned kind, int32_t dot)
{
	(void)kind, (void)dot;
	if (new_place(a))
		m96_patterns();
	return cart_byte(a);
}

/* 163 (M163.1 - M163.3).  reg[0-3]: 5000, 5100, 5200, 5300 */
static void m163_patterns(void)
{
	if (R[0] & 0x80)
		chr4(0, R[9] >> 1 & 1), chr4(1, R[9] >> 1 & 1);
	else
		chr8(0);
}
static void m163_maps(void)
{
	unsigned high = cart.prg_size > 0x100000 ? R[2] & 3 : !!(R[2] & 3);

	prg32((int)((R[0] & 15) | (R[3] & 4 ? 0 : 3) | high << 4));
	m163_patterns();
}
static void m163_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = a >> 8 & 3;

	if ((a & 0xfc00) != 0x5000)
		return;
	if (reg != 3 && R[3] & 1)
		v = (uint8_t)swapped(v, 0, 1);
	if (reg != 1)
		set(reg, v, clock);
	else if (!(a & 1))
		R[1] = v & 4;
	else if (v & 1)
		R[1] ^= 4;
}
static uint8_t m163_read(uint16_t a, int32_t clock)
{
	(void)clock;
	return (a & 0xf300) == 0x5100 ? (nes.cpu.bus & 0xfb) | (R[1] ^ 4) : nes.cpu.bus;
}
static uint8_t m163_look(uint16_t a, unsigned kind, int32_t dot)
{
	(void)kind, (void)dot;
	if (new_place(a))
		m163_patterns();
	return cart_byte(a);
}

/* ---------------------------------------------------------------- homebrew: 28, 30 */

/* 28 (M28).  reg[0-3]: the registers $00, $01, $80, $81, reg[8]: which of them */
static void m28_maps(void)
{
	unsigned mode = R[2] >> 2 & 3, inner = (1u << (R[2] >> 4 & 3)) - 1, outer = R[3];

	for (unsigned i = 0; i < 2; i++) {			/* M28.2 */
		unsigned bank = ((outer & ~inner) | (R[1] & inner)) * 2 + i;

		if (mode >= 2) {
			bank = outer * 2 + i;
			if (i == (mode == 2))
				bank = ((outer * 2) & ~(inner * 2 + 1)) | (R[1] & (inner * 2 + 1));
		}
		prg16(i, (int)bank);
	}
	chr8(R[0] & 3);
	mirror((R[2] & 3) ^ 2);
}
static void m28_power(void) { R[3] = 0xff; }			/* M28.4 */
static void m28_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x5000 && a < 0x6000)
		R[8] = (v >> 6 & 2) | (v & 1);
	if (a < 0x8000)
		return;
	if (R[8] < 2 && !(R[2] & 2))
		set(2, (R[2] & 0xfe) | (v >> 4 & 1), clock);
	set(R[8] & 3, v, clock);
}

/* 30 (M30).  reg[0]: the latch, reg[1]: how much of a command the flash memory has got.
 * The program cannot be changed in cart.prg, which is not part of a state.  So a sector that was changed lies in the
 * battery memory: byte i of its first 4 KiB is the number of the sector that lies i + 1 times 4 KiB behind, FF: none */
enum { SECTOR = 0x1000, SECTORS = 7 };
static bool m30_flash(void)
{
	return cart.battery_size >= (SECTORS + 1) * SECTOR && cart.submapper != 2 && cart.submapper != 3;
}
static uint8_t *m30_changed(unsigned sector)
{
	for (unsigned i = 0; i < SECTORS && m30_flash(); i++)
		if (cart.prg_ram[i] == sector)
			return cart.prg_ram + (i + 1) * SECTOR;
	return NULL;
}
static uint8_t *m30_change(unsigned sector)			/* takes a place for it; NULL: there is none left */
{
	uint8_t *p = m30_changed(sector);

	for (unsigned i = 0; i < SECTORS && !p; i++) {
		if (cart.prg_ram[i] != 0xff)
			continue;
		cart.prg_ram[i] = (uint8_t)sector;
		p = cart.prg_ram + (i + 1) * SECTOR;
		memcpy(p, cart.prg + sector * SECTOR % cart.prg_size, SECTOR);
	}
	return p;
}
static void m30_power(void)
{
	if (cart.battery_size)
		cart.battery_size = cart.prg_ram_size;		/* in an old file, too */
	cart.conflicts = cart.submapper == 2 || (cart.submapper == 0 && !cart.battery_size);	/* M30.2 */
}
static void m30_maps(void)
{
	unsigned bank = R[0] & 31, last = (cart.prg_size >> 14) - 1;

	no_memory();
	first_and_last((int)bank);
	for (unsigned i = 0; i < 8; i++) {
		uint8_t *p = m30_changed((i < 4 ? bank & last : last) * 4 + (i & 3));

		if (p)
			nes_rd[16 + 2 * i] = nes_rd[17 + 2 * i] = (uintptr_t)p - 0x8000 - i * SECTOR;
	}
	chr8(R[0] >> 5 & 3);
	if (cart.submapper == 3)			/* M30.3 */
		mirror(R[0] >> 7);
	else if (cart.wires == 8)
		mirror(MIRROR_LOW + (R[0] >> 7));
	for (unsigned i = 0; i < 4 && cart.wires == 9 && cart.submapper != 3; i++)
		chr1_as_names(i, 24 + (int)i);
}
static void m30_command(uint16_t a, uint8_t v)			/* M30.4 */
{
	static const struct { uint16_t at; uint8_t v, next; } steps[5] = {
		{ 0x5555, 0xaa, 1 }, { 0x2aaa, 0x55, 2 }, { 0x5555, 0x80, 3 }, { 0x5555, 0xaa, 4 },
		{ 0x2aaa, 0x55, 5 } };
	unsigned last = (cart.prg_size >> 14) - 1, chip = (R[0] & 31 & last) << 14 | (a & 0x3fff), step = R[1];
	uint8_t *p;

	R[1] = 0;
	if (step == 6) {					/* a byte: bits only go from 1 to 0 */
		p = m30_change(chip / SECTOR);
		if (p)
			p[chip % SECTOR] &= v;
		cart_maps();
	} else if (step == 5 && v == 0x30) {
		p = m30_change(chip / SECTOR);
		if (p)
			memset(p, 0xff, SECTOR);
		cart_maps();
	} else if (step == 2 && (chip & 0x7fff) == 0x5555 && v == 0xa0) {
		R[1] = 6;
	} else if (step < 5 && (chip & 0x7fff) == steps[step].at && v == steps[step].v) {
		R[1] = steps[step].next;
	}
}
static void m30_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x8000)
		return;
	if (!R[ONCE]) {
		R[ONCE] = 1;
		cart_maps();
	}
	if (a < 0xc000 && m30_flash())
		m30_command(a, v);
	else if (a >= 0xc000 || cart.conflicts)			/* M30.2 */
		set(0, v, clock);
}

/* ---------------------------------------------------------------- Bandai: 16, 153, 157, 159 */

/* reg[0-9], reg[13]: +0 to +9, +D.  reg[16]: what was written last to +0 to +3.  count, latch, irq_on: M16.3.
 * eeprom[0-3], for a second one [4-7]: bit 0 data, bit 1 clock, bit 2: it pulls the data line down, bits 6-4: what it
 * does (EE_...); how many bits of a byte are over; the byte; the address */
enum { EE_IDLE, EE_SELECT, EE_ADDRESS, EE_WRITE, EE_READ };

/* M16.8.  One of its lines may have changed.  A 24C01 (128 bytes) has the address where the other one has its name */
static void eeprom(unsigned chip, unsigned clock, unsigned data, uint8_t *m, unsigned size)
{
	uint8_t *e = B.eeprom + chip * 4;
	unsigned old_clock = e[0] >> 1 & 1, old_data = e[0] & 1, pull = e[0] >> 2 & 1, mode = e[0] >> 4 & 7;
	unsigned page = size == 128 ? 3 : 7;

	if (old_clock && clock && data != old_data && !pull) {
		mode = data ? EE_IDLE : EE_SELECT;			/* stop, start */
		e[1] = 0;
	} else if (!old_clock && clock && mode) {			/* a bit is valid */
		if (mode == EE_READ && e[1] == 8 && data)
			mode = EE_IDLE;					/* the reader wants no more */
		if (mode != EE_READ && e[1] < 8)
			e[2] = (uint8_t)(e[2] << 1 | data);
		e[1]++;
	} else if (old_clock && !clock && mode) {			/* time for the next one */
		pull = 0;
		if (e[1] < 8) {
			pull = mode == EE_READ && !(e[2] << e[1] & 0x80);
		} else if (e[1] == 8) {
			if (mode == EE_SELECT && size != 128 && (e[2] & 0xf0) != 0xa0)
				mode = EE_IDLE;
			pull = mode != EE_IDLE && mode != EE_READ;	/* the answer */
		} else {
			e[1] = 0;
			if (mode == EE_SELECT && size == 128)
				e[3] = e[2] >> 1;
			else if (mode == EE_ADDRESS)
				e[3] = e[2];
			else if (mode == EE_WRITE)
				m[e[3] % size] = e[2];
			if (mode == EE_WRITE)
				e[3] = (uint8_t)((e[3] & ~page) | ((e[3] + 1) & page));
			if (mode == EE_READ)
				e[3]++;
			if (mode == EE_SELECT)
				mode = e[2] & 1 ? EE_READ : size == 128 ? EE_WRITE : EE_ADDRESS;
			else if (mode == EE_ADDRESS)
				mode = EE_WRITE;
			if (mode == EE_READ) {
				e[2] = m[e[3] % size];
				pull = !(e[2] & 0x80);
			}
		}
	}
	e[0] = (uint8_t)(mode << 4 | pull << 2 | clock << 1 | data);
}
static void m16_lines(void)
{
	unsigned data = (R[13] >> 7 | R[13] >> 6) & 1, clock = R[13] >> 5 & 1;	/* while it reads the line is free */

	if (cart.mapper == 159 && cart.prg_ram_size >= 128)
		eeprom(0, clock, data, cart.prg_ram, 128);
	else if (cart.mapper != 159 && cart.prg_ram_size >= 256)
		eeprom(0, clock, data, cart.prg_ram, 256);
	if (cart.mapper == 157 && cart.prg_ram_size >= 384)
		eeprom(1, R[16] >> 3 & 1, data, cart.prg_ram + 256, 128);	/* M16.6 */
}

static void m16_maps(void)
{
	if (cart.mapper == 153) {					/* M16.5 */
		prg16(0, (R[16] & 1) * 16 + (R[8] & 15));
		prg16(1, (R[16] & 1) * 16 + 15);
		ram6000(0, R[13] & 0x20, R[13] & 0x20);
	} else {
		first_and_last(R[8] & 15);
		no_memory();
	}
	if (cart.mapper == 153 || cart.mapper == 157)
		chr8(0);
	else
		for (unsigned i = 0; i < 8; i++)
			chr1(i, R[i]);
	mirror(R[9] & 3);
}
static int32_t m16_until(void) { return !B.irq_on ? NEVER : B.count & 0xffff ? B.count & 0xffff : 0x10000; }
static void m16_pass(int32_t n)
{
	if (B.irq_on)
		B.count = (B.count - n) & 0xffff;
}
CLOCKS(m16)
static void m16_write(uint16_t a, uint8_t v, int32_t clock)
{
	bool later = a >= 0x8000;				/* LZ93D50; the FCG-1 and 2 listen at 6000 (M16.2) */
	int32_t *to = later ? &B.latch : &B.count;
	unsigned reg = a & 15;

	if (a < 0x6000 || (later ? cart.submapper == 4 : cart.mapper != 16 || cart.submapper == 5))
		return;
	if (reg >= 10 && reg < 13)
		m16_to(clock + 1);
	switch (reg) {
	case 10:						/* M16.3 */
		if (later)
			B.count = B.latch;
		B.irq_on = v & 1;
		B.irq = B.irq_on && !B.count;
		break;
	case 11: *to = (*to & 0xff00) | v; break;
	case 12: *to = (*to & 0xff) | v << 8; break;
	case 13:
		if (later && cart.mapper == 153)
			set(13, v, clock);
		else if (later)
			R[13] = v, m16_lines();
		break;
	case 14:
	case 15: break;
	default:
		if (reg < 4)
			set(16, v, clock);
		set(reg, v, clock);
		if (cart.mapper == 157)
			m16_lines();
	}
}
static uint8_t m16_read(uint16_t a, int32_t clock)
{
	bool low = (B.eeprom[0] | B.eeprom[4]) & 4;

	(void)clock;
	if (a < 0x6000 || a >= 0x8000 || cart.submapper == 4 || cart.mapper == 153)
		return nes.cpu.bus;
	return (nes.cpu.bus & (cart.mapper == 157 ? 0xe7 : 0xef)) | (low ? 0 : 0x10);
}

/* ---------------------------------------------------------------- Jaleco: 18 */

/* M18.1.  Number of a register: A14-A12, A1, A0.  reg[0-27]: the lower 4 bits, reg[29]: F001, reg[30]: F002 */
static void m18_maps(void)
{
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[2 * i] | (R[2 * i + 1] & 3) << 4);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[8 + 2 * i] | R[9 + 2 * i] << 4);
	ram6000(0, R[6] & 1, (R[6] & 3) == 3);
	mirror(R[30] < 2 ? R[30] ^ 1 : R[30] & 3);		/* M18.3 */
}
static int32_t m18_mask(void) { return R[29] & 8 ? 15 : R[29] & 4 ? 0xff : R[29] & 2 ? 0xfff : 0xffff; }
static int32_t m18_until(void) { return R[29] & 1 ? (B.count & m18_mask()) + 1 : NEVER; }	/* M18.2 */
static void m18_pass(int32_t n)
{
	if (R[29] & 1)
		B.count = (B.count & ~m18_mask()) | ((B.count - n) & m18_mask());
}
CLOCKS(m18)
static void m18_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = (a >> 10 & 28) | (a & 3);

	if (a < 0x8000)
		return;
	if (reg < 24 || reg == 30) {
		set(reg, reg == 30 ? v & 3 : v & 15, clock);
		return;
	}
	m18_to(clock + 1);
	R[reg] = v & 15;
	if (reg == 28)
		B.count = R[24] | R[25] << 4 | R[26] << 8 | R[27] << 12;
	if (reg == 28 || reg == 29)
		B.irq = 0;
}

/* ---------------------------------------------------------------- Namco: 19, 210, and relatives of the 108 */

/* M19.1.  reg[i]: what was written to the 2 KiB with number i, 4800 is 9.  The chip's memory is the sound's, in exram;
 * with a battery there is a copy of it in the battery memory: behind the 8 KiB at 6000, or alone (M19.8) */
static uint8_t *m19_saved(void)
{
	if (!cart.battery_size || (cart.prg_ram_size >= 0x800 && cart.prg_ram_size < 0x2080))
		return NULL;
	return cart.prg_ram + (cart.prg_ram_size < 0x800 ? 0 : 0x2000);
}
static void m19_power(void)
{
	if (cart.battery_size && cart.prg_ram_size == 0x2080)
		cart.battery_size = 0x2080;
}
static void m19_maps(void)
{
	bool open = (R[31] & 0xf0) == 0x40;

	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[28 + i] & 63);
	prg8(3, -1);
	nes_vrd_new = 1;
	for (unsigned i = 0; i < 8; i++) {			/* M19.2, M19.3 */
		if (R[16 + i] < 0xe0 || R[29] >> (i < 4 ? 6 : 7) & 1) {
			chr1(i, R[16 + i]);
		} else if (cart.chr && cart.chr_ram_size) {
			chr1_ram(i, R[16 + i] & 31);
		} else {
			nes_vrd[i] = nes_vwr[i] = (uintptr_t)nes.vram + (R[16 + i] & 1) * 0x400 - (i << 10);
		}
	}
	B.mirror = MIRROR_OWN;
	for (unsigned i = 0; i < 4; i++) {
		if (R[24 + i] < 0xe0)
			chr1_as_names(i, R[24 + i]);
		else
			names(i, R[24 + i] & 1);
		if (!open || R[31] >> i & 1)			/* M19.5 */
			nes_wr[12 + i] = 0;
	}
}
static int32_t m19_until(void)				/* M19.4 */
{
	return R[11] & 0x80 && B.count < 0x7fff ? 0x7fff - B.count : NEVER;
}
static void m19_pass(int32_t n)
{
	if (m19_until() != NEVER)
		B.count = n < m19_until() ? B.count + n : 0x7fff;
}
CLOCKS(m19)
static void m19_chip(unsigned reg, uint8_t v)		/* 0: address, 1: data */
{
	uint8_t *saved = m19_saved();
	bool used = false;

	for (unsigned i = 0; saved && !R[ONCE] && i < 128; i++)
		used |= saved[i] != 0xff;
	if (used)
		memcpy(B.exram, saved, 128);
	R[ONCE] = 1;
	namco163_write(reg, v);
	if (saved && reg)
		memcpy(saved, B.exram, 128);
}
static void m19_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = a >> 11;

	if (reg == 9 || reg == 28 || reg == 31)
		chip_to(clock);
	if (reg == 9) {
		m19_chip(1, v);
	} else if (reg == 10 || reg == 11) {
		m19_to(clock + 1);
		B.irq = 0;
		R[reg] = v;
		B.count = reg == 10 ? (B.count & 0x7f00) | v : (B.count & 0xff) | (v & 0x7f) << 8;
	} else if (reg >= 16) {
		if (reg == 31)
			m19_chip(0, v);
		set(reg, v, clock);
	}
}
static uint8_t m19_read(uint16_t a, int32_t clock)
{
	unsigned reg = a >> 11;

	if (reg == 9) {
		chip_to(clock);
		if (!R[ONCE])
			m19_chip(0, 0);
		return namco163_read();
	}
	if (reg != 10 && reg != 11)
		return nes.cpu.bus;
	m19_to(clock);
	return reg == 10 ? B.count & 0xff : B.count >> 8 & 0x7f;
}
static int32_t m19_sound(unsigned clocks) { return R[28] & 0x40 ? 0 : namco163_sound(clocks); }

static bool is_175(void)				/* M210.1 */
{
	return cart.submapper == 1 || (cart.submapper != 2 && cart.battery_size);
}
static void m210_maps(void)
{
	static const uint8_t how[4] = { MIRROR_LOW, MIRROR_DOWN, MIRROR_HIGH, MIRROR_ACROSS };

	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[28 + i] & 63);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[16 + i]);
	if (is_175()) {
		ram6000(0, R[24] & 1, R[24] & 1);
	} else {
		no_memory();
		mirror(how[R[28] >> 6]);
	}
}
static void m210_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000)
		set(a >> 11, v, clock);
}

/* 76, 88, 95, 154 (M206).  reg[0-7]: the numbers, reg[8]: which comes next, reg[9]: what was written last */
static void m88_power(void)
{
	static const uint8_t at_first[8] = { 0, 2, 4, 5, 6, 7, 0, 1 };

	memcpy(R, at_first, 8);
}
static void m88_maps(void)
{
	prg8(0, R[6]);
	prg8(1, R[7]);
	prg16(1, -1);
	for (unsigned i = 0; i < 4; i++) {
		if (cart.mapper == 76) {
			chr2(i, R[2 + i]);
			continue;
		}
		chr1(i, (R[i >> 1] & 0x3e) | (i & 1));
		chr1(4 + i, R[2 + i] | (cart.mapper == 95 ? 0 : 0x40));
		if (cart.mapper == 95)
			names(i, R[i >> 1] >> 5);
	}
	if (cart.mapper == 154)
		mirror(MIRROR_LOW + (R[9] >> 6 & 1));
}
static void m88_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x8000)
		return;
	if (cart.mapper == 154)
		set(9, v & 0x40, clock);
	if (a >= 0xa000)
		return;
	if (a & 1)
		set(R[8] & 7, v & 63, clock);
	else
		R[8] = v & 7;
}

/* ---------------------------------------------------------------- Konami: 21 - 26, 73, 75, 85 */

/* The interrupt of VRC4, VRC6, VRC7 (V.1 - V.4).  count, latch: 8 bits.  irq_on: the control register.  bank[20]: dots
 * until the next step, 341 in a line and 3 in each clock */
static int32_t vrc_until(void)
{
	int32_t steps = 256 - (B.count & 255);

	return !(B.irq_on & 2) ? NEVER : B.irq_on & 4 ? steps : (B.bank[20] + 341 * (steps - 1) + 2) / 3;
}
static void vrc_pass(int32_t n)
{
	int32_t steps = n;

	if (!(B.irq_on & 2))
		return;
	if (!(B.irq_on & 4)) {
		steps = 3 * n >= B.bank[20] ? (3 * n - B.bank[20]) / 341 + 1 : 0;
		B.bank[20] = (uint16_t)(B.bank[20] + 341 * steps - 3 * n);
	}
	B.count = goes_up(B.count, steps, B.latch, 256);
}
CLOCKS(vrc)
static void vrc_control(uint8_t v, int32_t clock)
{
	vrc_to(clock + 1);
	B.irq = 0;
	B.irq_on = v & 7;
	B.bank[20] = 341;
	if (v & 2)
		B.count = B.latch;
}
static void vrc_acknowledge(int32_t clock)
{
	vrc_to(clock + 1);
	B.irq = 0;
	B.irq_on = (B.irq_on & 5) | (B.irq_on & 1) << 1;
}
static void vrc_latch(uint8_t v, int32_t clock)
{
	vrc_to(clock + 1);
	B.latch = v;
}

/* 21, 22, 23, 25: VRC2, VRC4 (M21).  Number of a register: A14-A12 and the two pins of M21.1.  reg[0-27]: what was
 * written there, reg[32]: the one bit of a VRC2 without memory */
static const struct { uint8_t mapper, low[2], high[2]; } vrc_pins[] = {	/* submapper 1 or 3, submapper 2; 0: both */
	{ 21, { 0x02, 0x40 }, { 0x04, 0x80 } }, { 22, { 0x02, 0x02 }, { 0x01, 0x01 } },
	{ 23, { 0x01, 0x04 }, { 0x02, 0x08 } }, { 25, { 0x02, 0x08 }, { 0x01, 0x04 } } };

static bool is_vrc2(void) { return cart.mapper == 22 || cart.submapper == 3; }
static void m21_maps(void)
{
	bool exchanged = R[6] & 2 && !is_vrc2();

	prg8(0, exchanged ? -2 : R[0] & 31);
	prg8(1, R[8] & 31);
	prg8(2, exchanged ? R[0] & 31 : -2);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++) {
		int bank = (R[12 + 2 * i] & 15) | (R[13 + 2 * i] & (is_vrc2() ? 15 : 31)) << 4;

		chr1(i, cart.mapper == 22 ? bank >> 1 : bank);		/* M21.5 */
	}
	/* M21.6: a VRC2 knows only bit 0, and Wai Wai World writes FF.  No game for a VRC4 does */
	mirror(R[4] & (is_vrc2() || (!cart.submapper && R[4] > 3) ? 1 : 3));
	if (!is_vrc2() && cart.submapper)
		ram6000(0, R[6] & 1, R[6] & 1);
	if (cart.prg_ram_size == 0x800)				/* M21.8 */
		nes_rd[14] = nes_rd[15] = nes_wr[14] = nes_wr[15] = 0;
}
static void m21_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned i = 0, kind = cart.submapper == 2, low, high, reg;

	if (a < 0x8000) {
		if (a >= 0x6000 && a < 0x7000)
			R[32] = v & 1;
		return;
	}
	while (vrc_pins[i].mapper != cart.mapper)
		i++;
	low = vrc_pins[i].low[kind] | (cart.submapper ? 0 : vrc_pins[i].low[1]);
	high = vrc_pins[i].high[kind] | (cart.submapper ? 0 : vrc_pins[i].high[1]);
	reg = (a >> 10 & 28) | !!(a & high) << 1 | !!(a & low);
	if (reg < 12 && (is_vrc2() || reg < 6 || reg > 7))
		reg &= 28;
	if (reg < 28)
		set(reg, v, clock);
	else if (is_vrc2())
		return;
	else if (reg == 28)
		vrc_latch((B.latch & 0xf0) | (v & 15), clock);
	else if (reg == 29)
		vrc_latch((uint8_t)((B.latch & 15) | v << 4), clock);
	else if (reg == 30)
		vrc_control(v, clock);
	else
		vrc_acknowledge(clock);
}
static uint8_t m21_read(uint16_t a, int32_t clock)		/* M21.7 */
{
	(void)clock;
	return is_vrc2() && a >= 0x6000 && a < 0x7000 ? (nes.cpu.bus & 0xfe) | R[32] : nes.cpu.bus;
}

/* 24, 26: VRC6 (M24).  Number of a register: A14-A12, A1, A0.  reg[0]: 8000, reg[15]: B003, reg[16]: C000,
 * reg[20-27]: the numbers R0-R7 of the patterns */
static void m24_maps(void)
{
	static const uint8_t from[3][8] = {			/* M24.3 */
		{ 0, 1, 2, 3, 4, 5, 6, 7 }, { 0, 0, 1, 1, 2, 2, 3, 3 }, { 0, 1, 2, 3, 4, 4, 5, 5 } };
	static const uint8_t tables[7][4] = {			/* M24.4, its different lines; + 8: even, + 16: odd */
		{ 14, 22, 15, 23 }, { 14, 15, 22, 23 }, { 14, 14, 15, 15 }, { 22, 23, 22, 23 },
		{ 4, 5, 6, 7 }, { 6, 7, 6, 7 }, { 6, 6, 7, 7 } };
	static const uint8_t line[16] = { 0, 4, 5, 1, 1, 4, 6, 0, 2, 4, 5, 3, 3, 4, 6, 2 };
	unsigned v = R[15], mode = v & 3;

	prg16(0, R[0] & 15);
	prg8(2, R[16] & 31);
	prg8(3, -1);
	ram6000(0, v & 0x80, v & 0x80);
	for (unsigned i = 0; i < 8; i++) {
		unsigned bank = R[20 + from[mode > 2 ? 2 : mode][i]];

		if (v & 0x20 && mode && (mode == 1 || i >= 4))
			bank = (bank & 0xfe) | (i & 1);
		chr1(i, (int)bank);
	}
	B.mirror = MIRROR_OWN;
	for (unsigned i = 0; i < 4; i++) {
		unsigned how = tables[line[v & 15]][i], bank = R[20 + (how & 7)];

		if (v & 0x20 && how & 24)
			bank = (bank & 0xfe) | how >> 4;
		if (v & 0x10)
			chr1_as_names(i, (int)bank);
		else
			names(i, bank & 1);
	}
}
static void m24_power(void) { R[15] = 0x20; }			/* M24.2 */
static void m24_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned low = a & 3, reg;

	if (a < 0x8000)
		return;
	if (cart.mapper == 26)
		low = low >> 1 | (low & 1) << 1;
	reg = (a >> 10 & 28) | low;
	if (reg < 4) {
		set(0, v, clock);
	} else if (reg < 15) {
		chip_to(clock);
		vrc6_sound_write(reg - 4, v);
	} else if (reg < 28) {
		set(reg >= 16 && reg < 20 ? 16 : reg, v, clock);
	} else if (reg == 28) {
		vrc_latch(v, clock);
	} else if (reg == 29) {
		vrc_control(v, clock);
	} else if (reg == 30) {
		vrc_acknowledge(clock);
	}
}

/* 85: VRC7 (M85).  Number of a register: A14-A12 and the line that chooses one of two.  reg[0-2], reg[4-12] */
static void m85_maps(void)
{
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[i] & 63);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[4 + i]);
	mirror(R[12] & 3);
	ram6000(0, R[12] & 0x80, R[12] & 0x80);
}
static void m85_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned lines = cart.submapper == 1 ? 8 : cart.submapper == 2 ? 16 : 24, reg = (a >> 11 & 14) | !!(a & lines);

	if (a < 0x8000)
		return;
	if (reg == 3 && cart.submapper != 1 && a & 16) {
		chip_to(clock);
		vrc7_sound_write(a >> 5 & 1, v);
	} else if (reg < 13 && reg != 3) {
		if (reg == 12) {
			chip_to(clock);
			vrc7_sound_write(2, v);
		}
		set(reg, v, clock);
	} else if (reg == 13) {
		vrc_latch(v, clock);
	} else if (reg == 14) {
		vrc_control(v, clock);
	} else if (reg == 15) {
		vrc_acknowledge(clock);
	}
}
static int32_t m85_sound(unsigned clocks) { return cart.submapper == 1 ? 0 : vrc7_sound(clocks); }

/* 73: VRC3 (M73).  reg[7]: F000.  irq_on: bit 0 A, bit 1 it runs, bit 2 only 8 bits.
 * 56 has the same counter behind other registers, reg[8-10]: the program, reg[16-23]: patterns */
static int32_t m73_until(void)
{
	return !(B.irq_on & 2) ? NEVER : B.irq_on & 4 ? 0x100 - (B.count & 0xff) : 0x10000 - (B.count & 0xffff);
}
static void m73_pass(int32_t n)
{
	if (B.irq_on & 4 && B.irq_on & 2)
		B.count = (B.count & 0xff00) | goes_up(B.count, n, B.latch, 0x100);
	else if (B.irq_on & 2)
		B.count = goes_up(B.count, n, B.latch, 0x10000);
}
CLOCKS(m73)
static void m73_maps(void)
{
	if (cart.mapper == 73) {
		first_and_last(R[7] & 7);
		chr8(0);
		return;
	}
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[8 + i]);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[16 + i]);
}
static void m73_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = a >> 12 & 7;

	if (a < 0x8000)
		return;
	if (reg < 6)
		m73_to(clock + 1);
	if (reg < 4) {
		B.latch = (B.latch & ~(15 << 4 * reg)) | (v & 15) << 4 * reg;
	} else if (reg == 4) {
		B.irq = 0;
		B.irq_on = cart.mapper == 73 ? v & 7 : v & 1 ? 3 : 0;	/* M56.1 */
		if (B.irq_on & 2)
			B.count = B.latch & 0xffff;
	} else if (reg == 5) {
		B.irq = 0;
		B.irq_on = (B.irq_on & 5) | (B.irq_on & 1) << 1;
	} else if (reg == 7) {
		if (cart.mapper == 73)
			set(7, v, clock);
		else if (a & 0x400)
			set(16 + (a & 7), v, clock);
		else if ((a & 3) < 3)
			set(8 + (a & 3), v, clock);
	}
}

/* 75, 151: VRC1 (M75).  reg[i]: 8000 + i * 1000 */
static void m75_maps(void)
{
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[2 * i] & 15);
	prg8(3, -1);
	chr4(0, (R[6] & 15) | (R[1] & 2) << 3);
	chr4(1, (R[7] & 15) | (R[1] & 4) << 2);
	if (cart.mapper == 151)
		mirror(MIRROR_FOUR);
	else if (cart.mirror != MIRROR_FOUR)
		mirror(R[1] & 1);
}
static void m75_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000)
		set(a >> 12 & 7, v, clock);
}

/* ---------------------------------------------------------------- Irem: 32, 65 */

/* 32 (M32).  reg[0-2]: 8000, 9000, A000, reg[8-15]: patterns */
static void m32_maps(void)
{
	bool exchanged = R[1] & 2 && cart.submapper != 1;

	prg8(0, exchanged ? -2 : R[0] & 31);
	prg8(1, R[2] & 31);
	prg8(2, exchanged ? R[0] & 31 : -2);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[8 + i]);
	mirror(cart.submapper == 1 ? MIRROR_HIGH : R[1] & 1);	/* M32.3 */
}
static void m32_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = a >> 12;

	if (reg >= 8 && reg < 12)
		set(reg < 11 ? reg - 8 : 8 | (a & 7), v, clock);
}

/* 65 (M65).  reg[0], reg[2]: 8000, A000, reg[16], reg[17]: 9000, 9001, reg[8-15]: patterns */
static void m65_maps(void)
{
	static const uint8_t how[4] = { MIRROR_DOWN, MIRROR_LOW, MIRROR_ACROSS, MIRROR_LOW };

	prg8(0, R[16] & 0x80 ? -2 : R[0]);
	prg8(1, R[2]);
	prg8(2, R[16] & 0x80 ? R[0] : -2);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[8 + i]);
	mirror(how[R[17] >> 6]);
}
static void m65_power(void) { R[2] = 1; }
static int32_t m65_until(void) { return B.irq_on && B.count > 0 ? B.count : NEVER; }	/* M65.2 */
static void m65_pass(int32_t n)
{
	if (m65_until() != NEVER)
		B.count = n < B.count ? B.count - n : 0;
}
CLOCKS(m65)
static void m65_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned low = a & 7;

	switch (a >> 12) {
	case 8:
	case 10:
		if (!low)
			set((a >> 12) - 8, v, clock);
		break;
	case 11: set(8 + low, v, clock); break;
	case 9:
		if (low < 2)
			set(16 + low, v, clock);
		else
			m65_to(clock + 1);
		if (low == 3)
			B.irq_on = v >> 7;
		if (low == 4)
			B.count = B.latch;
		if (low == 3 || low == 4)
			B.irq = 0;
		if (low == 5)
			B.latch = (B.latch & 0xff) | v << 8;
		if (low == 6)
			B.latch = (B.latch & 0xff00) | v;
	}
}

/* ---------------------------------------------------------------- Sunsoft: 67, 68 */

/* 67 (M67).  reg[0-3]: patterns, reg[4]: E800, reg[5]: F800, reg[6]: the next write to C800 is the low byte */
static void m67_maps(void)
{
	first_and_last(R[5] & 15);
	for (unsigned i = 0; i < 4; i++)
		chr2(i, R[i] & 63);
	mirror(R[4] & 3);
}
static int32_t m67_until(void) { return B.irq_on ? (B.count & 0xffff) + 1 : NEVER; }	/* M67.2 */
static void m67_pass(int32_t n)
{
	if (!B.irq_on)
		return;
	if (n >= m67_until())
		B.irq_on = 0, B.count = 0xffff;
	else
		B.count = (B.count & 0xffff) - n;
}
CLOCKS(m67)
static void m67_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x8000)
		return;
	if (!(a & 0x800)) {
		m67_to(clock + 1);
		B.irq = 0;
		return;
	}
	if (a >= 0xc000 && a < 0xe000)
		m67_to(clock + 1);
	switch (a >> 12 & 7) {
	case 4:
		B.count = R[6] ? (B.count & 0xff00) | v : (B.count & 0xff) | v << 8;
		R[6] ^= 1;
		break;
	case 5:
		B.irq_on = v >> 4 & 1;
		R[6] = 0;
		break;
	case 6: set(4, v, clock); break;
	case 7: set(5, v, clock); break;
	default: set(a >> 12 & 3, v, clock);
	}
}

/* 68 (M68).  reg[i]: 8000 + i * 1000.  when[0]: until then the second cartridge can be read (M68.3) */
static bool m68_outside(void) { return cart.submapper == 1 && !(R[7] & 8); }
static void m68_maps(void)
{
	first_and_last(R[7] & (cart.submapper == 1 ? 7 : 15));
	if (m68_outside())
		memset(nes_rd + 16, 0, 8 * sizeof nes_rd[0]);
	if (cart.submapper == 1)				/* the last of its own ROM, not of the file */
		prg16(1, 7);
	for (unsigned i = 0; i < 4; i++)
		chr2(i, R[i]);
	mirror(R[6] & 3);
	for (unsigned i = 0; i < 4 && R[6] & 16; i++)
		chr1_as_names(i, R[4 + side(R[6] & 3, i)] | 0x80);
	ram6000(0, R[7] & 16, R[7] & 16);
}
static void m68_power(void) { B.when[0] = 0; }
static void m68_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000)
		set(a >> 12 & 7, v, clock);
	else if (a >= 0x6000)
		B.when[0] = clock + 107520;
}
static uint8_t m68_read(uint16_t a, int32_t clock)
{
	if (a >= 0x8000 && a < 0xc000 && m68_outside() && clock < B.when[0] && cart.prg_size > 0x20000)
		return cart.prg[0x20000 | (a & 0x3fff)];
	return nes.cpu.bus;
}

/* ---------------------------------------------------------------- Taito: 33, 48, 80, 82, 207 */

/* 33, 48 (M33).  reg[16-19]: 8000-8003, reg[20-23]: A000-A003, reg[24]: E000.  The counter of 48 is that of an MMC3 */
static void m33_maps(void)
{
	prg8(0, R[16] & 63);
	prg8(1, R[17] & 63);
	prg16(1, -1);
	chr2(0, R[18]);
	chr2(1, R[19]);
	for (unsigned i = 0; i < 4; i++)
		chr1(4 + i, R[20 + i]);
	mirror((cart.mapper == 33 ? R[16] : R[24]) >> 6 & 1);
}
static void m33_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x8000)
		return;
	if (cart.mapper == 33 || a < 0xc000)
		set((a >> 11 & 4) + 16 + (a & 3), v, clock);
	else if ((a & 0xe003) == 0xe000)
		set(24, v, clock);
	else if (a < 0xe000)					/* M33.2: 0: latch, 1: reload, 2: on, 3: off */
		mmc3_write((uint16_t[]) { 0xc000, 0xc001, 0xe001, 0xe000 }[a & 3], a & 3 ? v : ~v, clock);
}
static void m48_steps(unsigned n, int32_t dot)
{
	int32_t before = B.when[1];

	mmc3_steps(n, dot);
	if (B.when[1] != before)
		B.when[1] += 4;					/* M33.2, O4 */
}
static uint8_t m48_look(uint16_t a, unsigned kind, int32_t dot)
{
	(void)kind;
	if (a12_rises(a, dot))
		m48_steps(1, dot);
	return cart_byte(a);
}

/* 80, 207, 82 (M80).  reg[i]: 7EF0 + i */
static void m80_maps(void)
{
	unsigned other = 0;

	no_memory();
	if (cart.mapper == 82) {
		other = R[6] & 2 ? 4 : 0;
		for (unsigned i = 0; i < 3; i++)
			prg8(i, R[10 + i] >> 2);
		mirror(R[6] & 1 ? MIRROR_DOWN : MIRROR_ACROSS);
	} else {
		for (unsigned i = 0; i < 3; i++)
			prg8(i, R[10 + 2 * i] & 63);
		if (cart.mapper == 80)
			mirror(R[6] & 1 ? MIRROR_DOWN : MIRROR_ACROSS);
		for (unsigned i = 0; i < 4 && cart.mapper == 207; i++)
			names(i, R[i >> 1] >> 7);
	}
	prg8(3, -1);
	for (unsigned i = 0; i < 4; i++) {
		chr1(i ^ other, (R[i >> 1] & (cart.mapper == 207 ? 0x7e : 0xfe)) | (i & 1));
		chr1((4 + i) ^ other, R[2 + i]);
	}
}
/* The memory in the chip: where is address a?  In a save file of 8 KiB it lies where it lies at 6000 */
static uint8_t *m80_memory(uint16_t a)
{
	bool whole = cart.prg_ram_size >= 0x2000;

	if (cart.mapper != 82)
		return a >= 0x7f00 && a < 0x8000 && R[8] == 0xa3 && cart.prg_ram ?
			cart.prg_ram + (whole ? 0x1f00 : 0) + (a & 0x7f) : NULL;
	if ((a >= 0x6000 && a < 0x6800 && R[7] == 0xca) || (a >= 0x6800 && a < 0x7000 && R[8] == 0x69) ||
			(a >= 0x7000 && a < 0x7400 && R[9] == 0x84))
		return a - 0x6000u < cart.prg_ram_size ? cart.prg_ram + (a - 0x6000) : NULL;
	return NULL;
}
static void m80_write(uint16_t a, uint8_t v, int32_t clock)
{
	uint8_t *p = m80_memory(a);
	unsigned reg = a & 15;

	if (p)
		*p = v;
	else if (cart.mapper == 82 && (a & 0xfff0) == 0x7ef0 && reg < 13)
		set(reg, v, clock);
	else if (cart.mapper != 82 && (a & 0xff70) == 0x7e70 && reg != 7)
		set(reg < 8 ? reg : reg & 14, v, clock);
}
static uint8_t m80_read(uint16_t a, int32_t clock)
{
	const uint8_t *p = m80_memory(a);

	(void)clock;
	return p ? *p : cart.mapper == 82 && a >= 0x6000 && a < 0x8000 ? 0 : nes.cpu.bus;
}

/* ---------------------------------------------------------------- disk games: 40, 42, 50 */

/* M40.  reg[0]: the bank that can be switched, reg[1]: E001, reg[2]: the patterns.  count goes up while irq_on */
static int32_t m40_after(void) { return cart.mapper == 42 ? 24576 : 4096; }
static int32_t m40_until(void)
{
	return B.irq_on && B.count < m40_after() ? m40_after() - B.count : NEVER;
}
static void m40_pass(int32_t n)
{
	if (m40_until() != NEVER)
		B.count = n < m40_until() ? B.count + n : m40_after();
}
CLOCKS(m40)
static void m40_maps(void)
{
	static const int8_t at[2][5] = { { 4, 5, -1, 7, 6 }, { 8, 9, -1, 11, 15 } };	/* 8000-E000, 6000 */
	const int8_t *fixed = at[cart.mapper == 50];

	if (cart.mapper == 42) {
		rom6000(R[0] & 15);
		prg32(-1);
		chr8(R[2]);
		mirror(R[1] >> 3 & 1);
		return;
	}
	for (unsigned i = 0; i < 4; i++)
		prg8(i, fixed[i] < 0 ? R[0] : fixed[i]);
	rom6000(fixed[4]);
	chr8(0);
}
static void m40_switch(uint8_t on, int32_t clock)		/* off: the counter goes back to 0 */
{
	m40_to(clock + 1);
	B.irq_on = on;
	if (!on)
		B.count = B.irq = 0;
}
static void m40_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (cart.mapper == 50) {
		if ((a & 0xe120) == 0x4020)			/* M40.2 */
			set(0, (v & 8) | (v & 1) << 2 | (v >> 1 & 3), clock);
		else if ((a & 0xe120) == 0x4120)
			m40_switch(v & 1, clock);
	} else if (cart.mapper == 40) {
		if (a >= 0x8000 && a < 0xc000)
			m40_switch(a >> 13 & 1, clock);
		else if (a >= 0xe000)
			set(0, v & 7, clock);
	} else if (a >= 0xe000) {
		if ((a & 3) == 0)
			set(0, v, clock);
		else if ((a & 3) == 1)
			set(1, v, clock);
		else if ((a & 3) == 2)
			m40_switch(v >> 1 & 1, clock);
	} else if (a >= 0x8000 && a < 0xa000) {			/* M40.3 */
		set(2, v, clock);
	}
}

/* ---------------------------------------------------------------- copies of known games: 91, 112, 117 */

/* 91 (M91.1).  reg[0-3]: patterns, reg[4], reg[5]: the program.  count: lines since the last interrupt, which comes in
 * clock when[1] */
static void m91_maps(void)
{
	prg8(0, R[4]);
	prg8(1, R[5]);
	prg16(1, -1);
	for (unsigned i = 0; i < 4; i++)
		chr2(i, R[i]);
	no_memory();
	mirror(MIRROR_DOWN);
}
static void m91_power(void) { B.when[0] = 0; }
static void m91_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x6000 || a >= 0x8000)
		return;
	if (a < 0x7000) {
		set(a & 3, v, clock);
	} else if ((a & 7) < 2) {
		set(4 + (a & 1), v, clock);
	} else if ((a & 7) >= 6) {
		ppu_to(clock);
		B.irq_on = a & 1;
		B.irq = 0;
		B.count = 0;
		B.when[1] = NEVER;
	}
}
static uint8_t m91_look(uint16_t a, unsigned kind, int32_t dot)
{
	(void)kind;
	if (a12_rises(a, dot) && B.irq_on && ++B.count >= 8) {
		B.when[1] = ppu_clock_of(dot) + 1;
		B.count = 0;
	}
	return cart_byte(a);
}

/* 112 (M112.1).  reg[0-7]: the numbers, reg[8]: which comes next, reg[9]: E000 */
static void m112_maps(void)
{
	prg8(0, R[0]);
	prg8(1, R[1]);
	prg16(1, -1);
	for (unsigned i = 0; i < 4; i++) {
		chr1(i, (R[2 + (i >> 1)] & 0xfe) | (i & 1));
		chr1(4 + i, R[4 + i]);
	}
	mirror(R[9] & 1);
}
static void m112_power(void) { R[1] = 1; }
static void m112_write(uint16_t a, uint8_t v, int32_t clock)
{
	switch (a & 0xe001) {
	case 0x8000: R[8] = v & 7; break;
	case 0xa000: set(R[8] & 7, v, clock); break;
	case 0xe000: set(9, v, clock); break;
	}
}

/* 117 (M117.1).  reg[16-18]: the program, reg[20]: D000, reg[24-31]: patterns.  The counter is that of an MMC3 */
static void m117_maps(void)
{
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[16 + i]);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[24 + i]);
	mirror(R[20] & 1);
}
static void m117_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned low = a & 15;

	switch (a >> 12) {
	case 8:
		if (low < 3)
			set(16 + low, v, clock);
		break;
	case 10:
		if (low < 8)
			set(24 + low, v, clock);
		break;
	case 12:
		if (low == 1 || low == 3) {
			mmc3_write(0xc000, v, clock);
			mmc3_write(0xc001, v, clock);
		} else if (low == 2) {
			ppu_to(clock);
			B.irq = 0;
			B.when[1] = NEVER;
		}
		break;
	case 13: set(20, v, clock); break;
	case 14: mmc3_write(v & 1 ? 0xe001 : 0xe000, v, clock); break;
	}
}

/* ---------------------------------------------------------------- an MMC3 and something else */

/* reg[0-15]: the MMC3, in cart.c.  reg[16-19]: the register of the board, reg[20]: how often it was written */
static void mmc3_ram_patterns(unsigned first, unsigned n)	/* M37.3: some numbers are memory */
{
	mmc3_maps_in(0xff, 0, 0xff, 0);
	for (unsigned i = 0; i < 8; i++)
		if (mmc3_chr(i) - first < n)
			chr1_ram(i, (int)(mmc3_chr(i) - first));
}
static void mmc3s_maps(void)
{
	unsigned v = R[16], n;

	switch (cart.mapper) {
	case 37:				/* M37.1 */
		n = v & 7;
		mmc3_maps_in(n < 4 ? 7 : 15, n < 3 ? 0 : n == 3 ? 8 : n == 7 ? 24 : 16, 0x7f, (v & 4) << 5);
		break;
	case 44:
		n = v & 7;
		if (n < 6)
			mmc3_maps_in(15, n * 16, 0x7f, n * 0x80);
		else
			mmc3_maps_in(31, 0x60, 0xff, 0x300);
		return;				/* its register is in the MMC3 */
	case 45:				/* M37.2 */
		n = R[18];
		mmc3_maps_in(~R[19] & 63u, R[17], n & 8 ? (2u << (n & 7)) - 1 : 0, v | (n & 0xf0) << 4);
		if (R[19] & 0x40)
			return;			/* locked: there is memory now */
		break;
	case 47:
		n = v & 1;
		mmc3_maps_in(15, n * 16, 0x7f, n * 0x80);
		break;
	case 49:
		n = v >> 6;
		mmc3_maps_in(15, n * 16, 0x7f, n * 0x80);
		if (!(v & 1))
			prg32((int)(n * 4 + (v >> 4 & 3)));
		break;
	case 52:
		n = (v >> 3 & 4) | (v >> 1 & 2) | (v >> 4 & 1);
		mmc3_maps_in(v & 8 ? 15 : 31, (v & (v & 8 ? 7 : 6)) * 16, v & 0x40 ? 0x7f : 0xff,
			(n & (v & 0x40 ? 7 : 6)) * 0x80);
		if (R[20])
			return;
		break;
	case 114:
	case 182:
	case 115:				/* M115.1, M114.1 */
		mmc3_maps_in(63, 0, 0xff, (R[17] & 1) << 8);
		if (v & 0x80)
			one_or_two(v & 15, !(v & 0x20));
		break;
	case 189:
		mmc3_maps_in(63, 0, 0xff, 0);
		prg32((v >> 4 | v) & 15);
		break;
	case 205:				/* M205.1 */
		n = v & 3;
		mmc3_maps_in(n < 2 ? 31 : 15, n * 16, n < 2 ? 0xff : 0x7f, n * 0x80);
		break;
	case 74: mmc3_ram_patterns(8, 2); return;
	case 191: mmc3_ram_patterns(0x80, 0x80); return;
	case 192: mmc3_ram_patterns(8, 4); return;
	case 194: mmc3_ram_patterns(0, 2); return;
	case 245:
		mmc3_maps_in(63, (R[0] & 2) << 5, 0, 0);
		chr4(0, R[8] >> 7);
		chr4(1, !(R[8] >> 7));
		return;
	}
	no_memory();
}
static void mmc3s_write(uint16_t a, uint8_t v, int32_t clock)
{
	static const uint8_t order[8] = { 0, 3, 1, 5, 6, 7, 2, 4 };		/* M114.1 */
	bool outside = a >= 0x6000 && a < 0x8000;

	switch (cart.mapper) {
	case 37:
	case 47:
	case 49:
		if (outside && mmc3_ram_writable())
			set(16, v, clock);
		break;
	case 44:
		if ((a & 0xe001) == 0xa001)
			set(16, v, clock);
		break;
	case 45:
		if (outside && mmc3_ram_writable() && !(R[19] & 0x40)) {
			set(16 + (R[20] & 3), v, clock);
			R[20]++;
		}
		break;
	case 52:
		if (outside && mmc3_ram_writable() && !R[20]) {
			ppu_to(clock);
			R[16] = v;
			R[20] = 1;
			cart_maps();
		}
		break;
	case 114:
	case 182:
		if (outside)
			set(16 + (a & 1), v, clock);
		if (a < 0x8000)
			return;
		switch (a & 0xe001) {
		case 0x8001: a = 0xa000; break;
		case 0xa000: a = 0x8000; v = (v & 0xc0) | order[v & 7]; break;
		case 0xa001: a = 0xc000; break;
		case 0xc000: a = 0x8001; break;
		case 0x8000: return;
		}
		break;
	case 115:
		if (outside)
			set(16 + (a & 1), v, clock);
		break;
	case 189:
		if (a >= 0x4100 && a < 0x8000)
			set(16, v, clock);
		break;
	case 205:
		if (outside)
			set(16, v, clock);
		break;
	}
	if (a >= 0x8000)
		mmc3_write(a, v, clock);
}
static void m52_reset(void) { R[16] = R[20] = 0; }			/* 2.3 */

/* ---------------------------------------------------------------- 105: Nintendo World Championships */

/* M105.  reg[0-3]: the registers of an MMC1, reg[4], reg[5]: its shift register and how many bits it has.
 * reg[6]: 0 after power on, 1: bit 4 of A000 was 0, 2: and then 1.  when[0]: the clock of the last write.
 * The counter has 30 bits: latch the upper ones, count the lower 24 */
enum { M105_TIME = 0x28000000 };			/* clocks: switches 0100, the contest of 6:14 minutes */
static void m105_maps(void)
{
	static const uint8_t how[4] = { MIRROR_LOW, MIRROR_HIGH, MIRROR_DOWN, MIRROR_ACROSS };
	int bank = 8 + (R[3] & 7);

	if (R[6] < 2)
		prg32(0);
	else if (!(R[1] & 8))
		prg32(R[1] >> 1 & 3);
	else if (!(R[0] & 8))
		prg32(bank >> 1);
	else
		prg16(0, R[0] & 4 ? bank : 8), prg16(1, R[0] & 4 ? 15 : bank);
	chr8(0);
	ram6000(0, !(R[3] & 16), !(R[3] & 16));
	mirror(how[R[0] & 3]);
}
static void m105_power(void) { R[0] = 0x0c; R[1] = 0x10; }
static int32_t m105_time(void) { return (B.latch & 63) << 24 | (B.count & 0xffffff); }
static int32_t m105_until(void)
{
	return !(R[1] & 16) && m105_time() < M105_TIME ? M105_TIME - m105_time() : NEVER;
}
static void m105_pass(int32_t n)
{
	int32_t time = n < m105_until() ? m105_time() + n : M105_TIME;

	if (m105_until() == NEVER)
		return;
	B.latch = time >> 24;
	B.count = time & 0xffffff;
}
CLOCKS(m105)
static void m105_write(uint16_t a, uint8_t v, int32_t clock)
{
	int32_t last = B.when[0];

	if (a < 0x8000)
		return;
	B.when[0] = clock;
	if (last == clock - 1)					/* M1.5 */
		return;
	if (v & 0x80) {
		R[4] = R[5] = 0;
		set(0, R[0] | 0x0c, clock);
		return;
	}
	R[4] |= (v & 1) << (R[5] & 7);
	if (++R[5] < 5)
		return;
	v = R[4];
	R[4] = R[5] = 0;
	if ((a >> 13 & 3) != 1) {
		set(a >> 13 & 3, v, clock);
		return;
	}
	m105_to(clock + 1);
	if (v & 16)
		B.count = B.latch = B.irq = 0;
	if (R[6] < 2 && !(v & 16) == !R[6]) {
		R[6]++;
		cart_maps();
	}
	set(1, v, clock);
}

/* ---------------------------------------------------------------- the list */

#define LATCHES(n) .mapper = n, .maps = latches_maps, .write = latches_write
#define MMC3S(n) .mapper = n, .power = mmc3_power, .maps = mmc3s_maps, .write = mmc3s_write, .to = mmc3_to, \
	.irq_at = mmc3_irq_at, .look = mmc3_look, .steps = mmc3_steps, .left = mmc3_left, .watch = WATCH_A12

const board_kind_t board_rare[] = {
	{ LATCHES(15) },
	{ .mapper = 16, .maps = m16_maps, .write = m16_write, .read = m16_read, .to = m16_to, .irq_at = m16_irq_at,
		.prg_ram = 256 },
	{ .mapper = 153, .maps = m16_maps, .write = m16_write, .read = m16_read, .to = m16_to, .irq_at = m16_irq_at },
	{ .mapper = 157, .maps = m16_maps, .write = m16_write, .read = m16_read, .to = m16_to, .irq_at = m16_irq_at,
		.prg_ram = 384 },
	{ .mapper = 159, .maps = m16_maps, .write = m16_write, .read = m16_read, .to = m16_to, .irq_at = m16_irq_at,
		.prg_ram = 128 },
	{ .mapper = 18, .maps = m18_maps, .write = m18_write, .to = m18_to, .irq_at = m18_irq_at },
	{ .mapper = 19, .power = m19_power, .maps = m19_maps, .write = m19_write, .read = m19_read, .to = m19_to,
		.irq_at = m19_irq_at, .sound = m19_sound, .prg_ram = 0x2080 },
	{ .mapper = 21, .maps = m21_maps, .write = m21_write, .read = m21_read, .to = vrc_to, .irq_at = vrc_irq_at },
	{ .mapper = 22, .maps = m21_maps, .write = m21_write, .read = m21_read },
	{ .mapper = 23, .maps = m21_maps, .write = m21_write, .read = m21_read, .to = vrc_to, .irq_at = vrc_irq_at },
	{ .mapper = 25, .maps = m21_maps, .write = m21_write, .read = m21_read, .to = vrc_to, .irq_at = vrc_irq_at },
	{ .mapper = 24, .power = m24_power, .maps = m24_maps, .write = m24_write, .to = vrc_to, .irq_at = vrc_irq_at,
		.sound = vrc6_sound },
	{ .mapper = 26, .power = m24_power, .maps = m24_maps, .write = m24_write, .to = vrc_to, .irq_at = vrc_irq_at,
		.sound = vrc6_sound },
	{ .mapper = 28, .power = m28_power, .maps = m28_maps, .write = m28_write, .chr_ram = 0x8000 },
	{ .mapper = 30, .power = m30_power, .maps = m30_maps, .write = m30_write, .prg_ram = 0x8000,
		.chr_ram = 0x8000 },
	{ .mapper = 32, .maps = m32_maps, .write = m32_write },
	{ .mapper = 33, .maps = m33_maps, .write = m33_write },
	{ .mapper = 36, .maps = m36_maps, .write = m36_write, .read = m36_read },
	{ .mapper = 40, .maps = m40_maps, .write = m40_write, .to = m40_to, .irq_at = m40_irq_at },
	{ .mapper = 42, .maps = m40_maps, .write = m40_write, .to = m40_to, .irq_at = m40_irq_at },
	{ .mapper = 50, .maps = m40_maps, .write = m40_write, .to = m40_to, .irq_at = m40_irq_at },
	{ LATCHES(41), .conflicts = 1, .reset = latches_reset },
	{ LATCHES(43) },
	{ LATCHES(46) },
	{ .mapper = 48, .power = mmc3_power, .maps = m33_maps, .write = m33_write, .to = mmc3_to, .irq_at = mmc3_irq_at,
		.look = m48_look, .steps = m48_steps, .left = mmc3_left, .late = 4, .watch = WATCH_A12 },
	{ MMC3S(37) },
	{ MMC3S(44) },
	{ MMC3S(45) },
	{ MMC3S(47) },
	{ MMC3S(49) },
	{ MMC3S(52), .reset = m52_reset },
	{ MMC3S(74), .chr_ram = 0x800 },
	{ MMC3S(114) },
	{ MMC3S(115) },
	{ MMC3S(182) },
	{ MMC3S(189) },
	{ MMC3S(191), .chr_ram = 0x800 },
	{ MMC3S(192), .chr_ram = 0x1000 },
	{ MMC3S(194), .chr_ram = 0x800 },
	{ MMC3S(205) },
	{ MMC3S(245) },
	{ .mapper = 56, .maps = m73_maps, .write = m73_write, .to = m73_to, .irq_at = m73_irq_at },
	{ .mapper = 73, .maps = m73_maps, .write = m73_write, .to = m73_to, .irq_at = m73_irq_at },
	{ LATCHES(57) },
	{ LATCHES(58) },
	{ LATCHES(60), .reset = latches_reset },
	{ LATCHES(61) },
	{ LATCHES(62) },
	{ .mapper = 65, .power = m65_power, .maps = m65_maps, .write = m65_write, .to = m65_to, .irq_at = m65_irq_at },
	{ .mapper = 67, .maps = m67_maps, .write = m67_write, .to = m67_to, .irq_at = m67_irq_at },
	{ .mapper = 68, .power = m68_power, .maps = m68_maps, .write = m68_write, .read = m68_read },
	{ LATCHES(70), .conflicts = 1 },
	{ .mapper = 72, .maps = m72_maps, .write = m72_write, .conflicts = 1 },
	{ .mapper = 92, .maps = m72_maps, .write = m72_write, .conflicts = 1 },
	{ .mapper = 75, .maps = m75_maps, .write = m75_write },
	{ .mapper = 151, .maps = m75_maps, .write = m75_write },
	{ .mapper = 76, .power = m88_power, .maps = m88_maps, .write = m88_write },
	{ .mapper = 88, .power = m88_power, .maps = m88_maps, .write = m88_write },
	{ .mapper = 95, .power = m88_power, .maps = m88_maps, .write = m88_write },
	{ .mapper = 154, .power = m88_power, .maps = m88_maps, .write = m88_write },
	{ LATCHES(77), .conflicts = 1, .chr_ram = 0x2000 },
	{ LATCHES(78), .conflicts = 1 },
	{ LATCHES(79) },
	{ .mapper = 80, .maps = m80_maps, .write = m80_write, .read = m80_read },
	{ .mapper = 82, .maps = m80_maps, .write = m80_write, .read = m80_read },
	{ .mapper = 207, .maps = m80_maps, .write = m80_write, .read = m80_read },
	{ .mapper = 85, .maps = m85_maps, .write = m85_write, .to = vrc_to, .irq_at = vrc_irq_at, .sound = m85_sound },
	{ LATCHES(86) },
	{ LATCHES(87) },
	{ LATCHES(89), .conflicts = 1 },
	{ .mapper = 91, .power = m91_power, .maps = m91_maps, .write = m91_write, .to = mmc3_to, .irq_at = mmc3_irq_at,
		.look = m91_look, .watch = WATCH_A12 },
	{ LATCHES(93), .conflicts = 1 },
	{ LATCHES(94), .conflicts = 1 },
	{ .mapper = 96, .maps = m96_maps, .write = m96_write, .look = m96_look, .watch = WATCH_ALL, .conflicts = 1,
		.chr_ram = 0x8000 },
	{ LATCHES(97) },
	{ .mapper = 105, .power = m105_power, .maps = m105_maps, .write = m105_write, .to = m105_to,
		.irq_at = m105_irq_at },
	{ .mapper = 112, .power = m112_power, .maps = m112_maps, .write = m112_write },
	{ LATCHES(113) },
	{ .mapper = 117, .power = mmc3_power, .maps = m117_maps, .write = m117_write, .to = mmc3_to,
		.irq_at = mmc3_irq_at, .look = mmc3_look, .steps = mmc3_steps, .left = mmc3_left, .watch = WATCH_A12 },
	{ LATCHES(133) },
	{ LATCHES(140) },
	{ LATCHES(146) },
	{ .mapper = 150, .maps = m150_maps, .write = m150_write, .read = m150_read },
	{ .mapper = 243, .maps = m150_maps, .write = m150_write, .read = m150_read },
	{ LATCHES(152), .conflicts = 1 },
	{ .mapper = 163, .maps = m163_maps, .write = m163_write, .read = m163_read, .look = m163_look,
		.watch = WATCH_ALL },
	{ LATCHES(180), .conflicts = 1 },
	{ LATCHES(184) },
	{ LATCHES(185), .conflicts = 1 },
	{ LATCHES(188), .conflicts = 1, .read = latches_read },
	{ LATCHES(200) },
	{ LATCHES(201) },
	{ LATCHES(202) },
	{ LATCHES(203) },
	{ .mapper = 210, .maps = m210_maps, .write = m210_write },
	{ LATCHES(212), .read = latches_read },
	{ LATCHES(213) },
	{ LATCHES(218) },
	{ LATCHES(225), .read = latches_read },
	{ LATCHES(226), .reset = latches_reset },
	{ LATCHES(227) },
	{ LATCHES(228) },
	{ LATCHES(229) },
	{ LATCHES(230), .reset = latches_reset },
	{ LATCHES(231) },
	{ LATCHES(232) },
	{ LATCHES(233), .reset = latches_reset },
	{ .mapper = 234, .maps = m234_maps, .write = m234_write, .read = m234_read, .conflicts = 1,
		.reset = latches_reset },
	{ LATCHES(240) },
	{ LATCHES(241), .read = latches_read },
	{ LATCHES(242) },
	{ .mapper = 244, .maps = m244_maps, .write = m244_write, .conflicts = 1 },
	{ LATCHES(246), .power = m246_power },
	{ LATCHES(255), .read = latches_read },
	{ .maps = NULL }
};
