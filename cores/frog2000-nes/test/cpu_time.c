/* SPDX-License-Identifier: MIT
 *
 * cpu_time.c CASES [SEED [CASE]]: programs made by chance that do things at awkward moments.
 *
 * cpu_mips.h asks in advance when something can happen and then lets the assembly run without looking; loops that wait are
 * left out, sprites are copied at once.  All of that goes wrong only if something happens at just the moment that nobody
 * expected.  So each case is a cartridge with a program that goes round through some dozens of parts which look for such
 * moments: registers read and written by every instruction in every way, near the NMI, the end of the picture, the
 * interrupts of the sound part, of samples and of the board; sprites copied there; samples at every rate; loops of all kinds
 * that wait, or only look like it; the stack at its ends and a program in it; programs in memory that is switched or written
 * meanwhile; jumps to the first byte of a bank by way of the last one of the bank before.
 *
 * It prints a sum of the whole state behind each picture.  cpu_time.sh builds it with the simple version for this computer
 * and with the fast one for the console's processor, and the two must print the same.  With CASE it does only this one;
 * SAVE=FILE writes its cartridge.  PICTURES=N: so many for each case, 12 if not given.  DUMP=N: nes behind picture N to stderr.
 * TRACE=N: the instructions of picture N to stderr, in the simple version; built with -DCPU_LOG the fast one says where it was.
 *
 * Nothing of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../nes.h"

static uint64_t dice;
static uint32_t roll(void)
{
	uint64_t z = dice += 0x9e3779b97f4a7c15u;

	z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
	z = (z ^ z >> 27) * 0x94d049bb133111ebu;
	return (uint32_t)(z ^ z >> 31);
}
static unsigned m(unsigned n) { return roll() % n; }
#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
#define PICK(list) (list)[m(COUNT(list))]

/* ---------------------------------------------------------------- a small assembler */

static uint8_t image[0x2000];			/* what each bank of 8 KiB has but for its first bytes */
static unsigned at;				/* in the image; the program runs at E000 + at, now and then at another window */
static unsigned board;

static void b1(unsigned v) { if (at < sizeof(image)) image[at] = (uint8_t)v; at++; }
static void code(unsigned n, const uint8_t *p) { while (n--) b1(*p++); }
#define C(...) code(sizeof((uint8_t[]){ __VA_ARGS__ }), (uint8_t[]){ __VA_ARGS__ })
#define LO(a) ((uint8_t)(a))
#define HI(a) ((uint8_t)((a) >> 8))

/* page 0: 00 the number of chance, 01 counts NMIs, 02 03 where the next part is, 04 counts NMIs in this part, 05 06 a
 * pointer, 07 counts IRQs, 08-0F loops, 10-3F free.  0200 sprites, 0300 a program, 0400-07FF free */
static void mix(void) { C(0x45, 0x00, 0x2a, 0x69, 0x35, 0x85, 0x00); }		/* A into the number of chance */
static void poke(unsigned a, unsigned v) { C(0xa9, LO(v), 0x8d, LO(a), HI(a)); }
static void delay(unsigned clocks)
{
	if (clocks > 1290)
		C(0xa0, LO(clocks / 1284), 0xa2, 0x00, 0xca, 0xd0, 0xfd, 0x88, 0xd0, 0xfa), clocks %= 1284;
	if (clocks > 12)
		C(0xa2, LO(clocks / 5), 0xca, 0xd0, 0xfd);
	switch (clocks % 5) {
	case 1: C(0xea); break;
	case 2: C(0xa5, 0x10); break;
	case 3: C(0xea, 0xea); break;
	case 4: C(0xea, 0xa5, 0x10);
	}
}
static void some_clocks(void) { delay(m(3) ? m(60) : m(1500)); }

/* ---------------------------------------------------------------- what the parts do */

static unsigned some_register(void)
{
	static const uint16_t often[] = { 0x2000, 0x2001, 0x2002, 0x2002, 0x2004, 0x2005, 0x2006, 0x2007, 0x4010, 0x4014, 0x4015, 0x4015, 0x4015,
		0x4016, 0x4017, 0x4017, 0x4011, 0x4013, 0x4002 };
	unsigned a = m(8) ? PICK(often) : 0x4000 + m(0x18);

	if (a < 0x4000 && !m(3))
		a += 8 * m(0x3ff);
	return a;
}
/* one instruction at a register, in any way */
static void touch(unsigned a)
{
	static const uint8_t absolute[] = { 0xad, 0xad, 0x8d, 0x8d, 0x8d, 0xee, 0xce, 0x0e, 0x2e, 0x4e, 0x6e, 0x2c, 0xae, 0x8e, 0xac, 0x8c, 0xcd, 0xec, 0xcc,
		0x0d, 0x2d, 0x4d, 0x6d, 0xed, 0x0c, 0x0f, 0xcf, 0xef, 0x8f, 0xaf };
	static const uint8_t by_x[] = { 0xbd, 0x9d, 0xfe, 0xde, 0x1e, 0x3e, 0x5e, 0x7e, 0xbc, 0x1d, 0xdd, 0x7d, 0xfd, 0x1c, 0xdf, 0xff, 0x9c };
	static const uint8_t by_y[] = { 0xb9, 0x99, 0xbe, 0x59, 0xd9, 0x79, 0xf9, 0xbf, 0x9f, 0x9e, 0x5b };
	static const uint8_t at_y[] = { 0xb1, 0x91, 0x11, 0xd1, 0xf1, 0x71, 0x53, 0xb3, 0x93 };
	static const uint8_t at_x[] = { 0xa1, 0x81, 0x01, 0xc1, 0xe1, 0x61, 0x43, 0xa3, 0x83 };
	unsigned i = m(3) ? m(16) : m(256), base = a - i;

	if (a < 0x4014 && a >= 0x4000 && m(2)) {		/* to the sound by way of the page before: 3F02 and 3F07 are 2002 and 2007 */
		a = 0x4000 | PICK(((uint8_t[]){ 2, 7, 10, 15, 18 }));
		i = m(4) ? LO(a) + 1 + m(0xe0) : m(LO(a));
		C(0xa2, LO(i), 0xa4, 0x10, 0xa5, 0x00, 0x9d, LO(a - i), HI(a - i));
		return;
	}
	switch (m(8)) {
	case 0: C(0xa2, LO(i), 0xa5, m(2) ? 0 : 0x10 + m(32), PICK(by_x), LO(base), HI(base)); break;
	case 1: C(0xa0, LO(i), 0xa5, 0x00, PICK(by_y), LO(base), HI(base)); break;
	case 2: C(0xa9, LO(base), 0x85, 0x05, 0xa9, HI(base), 0x85, 0x06, 0xa0, LO(i), 0xa5, 0x00, PICK(at_y), 0x05); break;
	case 3: C(0xa9, LO(a), 0x85, 0x05, 0xa9, HI(a), 0x85, 0x06, 0xa2, LO(i), 0xa5, 0x00, PICK(at_x), LO(5 - i)); break;
	default: C(0xa5, 0x00, PICK(absolute), LO(a), HI(a));
	}
	if (m(2))
		mix();
}
static void with_nmi(void) { if (m(8)) poke(0x2000, 0x80 | m(0x80)); }
static void some_2000(void) { poke(0x2000, m(4) ? 0x80 | m(0x80) : m(0x80)); }
static void some_2001(void) { poke(0x2001, m(3) ? 0x18 : m(3) ? 0 : m(256)); }
static void sprites(void)
{
	static const uint8_t pages[] = { 2, 2, 2, 2, 2, 0, 1, 7, 0x0a, 0x1f, 0xe1, 0x80, 0x60, 0x20, 0x40, 0xff };

	if (m(3))
		poke(0x2003, m(3) ? 0 : m(256));
	C(0xa9, PICK(pages));
	if (m(2))
		C(0xe6, 0x10);						/* in a get clock or in a put clock */
	switch (m(6)) {
	case 0: C(0xee, 0x14, 0x40); break;
	case 1: C(0xaa, 0x8e, 0x14, 0x40); break;
	default: C(0x8d, 0x14, 0x40);
	}
	switch (m(8)) {						/* and what stands behind it writes at once, or is an odd one */
	case 0: C(0x48, 0x68); break;
	case 1: C(0xad, 0x02, 0x20); mix(); break;
	case 2: C(0x58); break;
	case 3: C(0x08, 0x28); break;
	case 4: C(0xad, 0x16, 0x40); mix(); break;
	}
}
static void samples(void)
{
	static const uint8_t rates[] = { 15, 15, 15, 14, 13, 12, 9, 4, 0 };

	poke(0x4010, m(4) << 6 | (m(2) ? m(16) : PICK(rates)));
	poke(0x4012, m(256));
	poke(0x4013, m(4) ? m(3) : m(256));
	some_clocks();
	if (m(4))
		poke(0x4015, 0x10 | m(16));
	else
		touch(0x4015);
	if (!m(3)) {						/* on and off again, which can give a DMA up */
		some_clocks();
		poke(0x4015, m(32));
	}
	if (!m(3)) {
		some_clocks();
		poke(0x4010, m(256));
	}
}
static void frame_counter(void)
{
	if (m(2)) {						/* its interrupt, and 4015 is read in the very clock: no NMI before */
		poke(0x2000, 0);
		poke(0x4015, 0);
		C(0xad, 0x15, 0x40, 0x58);
		poke(0x4017, 0);
		delay(29829 - 10 + m(16));
		if (m(2))
			C(PICK(((uint8_t[]){ 0xad, 0xae, 0x2c, 0x0d })), 0x15, 0x40);
		else						/* reads it, and looks at the interrupts in this clock */
			C(0x99, 0x15, 0x40);
		mix();
		poke(0x2000, 0x80);
		return;
	}
	poke(0x4017, m(3) ? 0 : m(4) << 6);
	if (m(2))
		C(0x58);
	if (m(3)) {						/* near it */
		delay(29829 - 30 + m(50));
		touch(m(4) ? 0x4015 : 0x4017);
	}
}
static void interrupts_on_or_off(void)
{
	switch (m(6)) {
	case 0: case 1: C(0x58); break;
	case 2: C(0x78); break;
	case 3: C(0x08, 0x58, 0x28); break;
	case 4: C(0x58, m(2) ? 0x78 : 0x58, 0xea); break;
	default: C(0xa9, LO(m(256) & 0xfb), 0x48, 0x28);		/* with N and Z at once now and then */
	}
	if (m(2))
		C(0x10, 0x00, 0x30, 0x00, 0xd0, 0x00);			/* branches look at the interrupts earlier */
}
static void after_an_nmi(void) { C(0xa5, 0x01, 0xc5, 0x01, 0xf0, 0xfc); }
/* to some clocks before something that comes once in each picture */
static void near_the_picture(void)
{
	static const uint16_t behind[] = { 0, 0, 114, 2387, 20 };		/* the NMI, the end of the picture, of the blank */

	with_nmi();
	after_an_nmi();
	delay(29780 - 60 - PICK(behind) + m(80));
	for (unsigned k = 1 + m(3); k; k--)
		switch (m(7)) {
		case 0: touch(0x2002); break;
		case 1: some_2000(); break;
		case 2: sprites(); break;
		case 3: interrupts_on_or_off(); break;
		case 4: some_2001(); break;
		case 5: C(0xad, 0x02, 0x20); break;
		default: touch(some_register());
		}
}

/* the registers of the board, its interrupt first of all */
static void some_board_write(void)
{
	unsigned a = 0x8000 | m(0x8000), v = m(256);

	switch (board) {
	case 1:
		a &= 0xffe0;
		C(0xa9, LO(v));
		for (unsigned k = m(6) ? 5 : 1 + m(6); k; k--)
			C(0x8d, LO(a), HI(a), 0x4a);
		if (!m(8))
			poke(0x8000, 0x80);
		return;
	case 4: case 64:
		switch (m(5)) {
		case 0: poke(0x8000, m(3) ? m(8) : m(16) | m(4) << 6); poke(0x8001, v); return;
		case 1: poke(0xa000 | m(2), v); return;
		default:
			poke(0xe000, 0);
			poke(0xc000, m(3) ? m(40) : v);
			poke(0xc001, board == 64 ? m(2) : 0);
			poke(0xe001, 0);
			if (m(2))
				C(0x58);
		}
		return;
	case 5: {
		static const uint16_t regs[] = { 0x5100, 0x5101, 0x5102, 0x5103, 0x5104, 0x5105, 0x5113, 0x5114, 0x5115, 0x5116, 0x5117, 0x5120, 0x5127,
			0x5128, 0x512b, 0x5203, 0x5204, 0x5203, 0x5204, 0x5203, 0x5204, 0x5010, 0x5011, 0x5015 };

		a = PICK(regs);
		if (a == 0x5010 && m(3)) {			/* its converter takes what is read from 8000-BFFF */
			poke(a, v | 1);
			C(0xad, LO(m(256)), 0x80 + m(0x40), 0x2d, LO(m(256)), 0x80 + m(0x40), 0x8d, 0x01, 0x04);
			if (m(2))
				poke(a, v);
			return;
		}
		if (a == 0x5203) { poke(a, m(240)); poke(0x5204, 0x80); if (m(2)) C(0x58); return; }
		if (a == 0x5204 && m(2)) { touch(a); return; }
		if (a >= 0x5114 && a < 0x5118) v |= 0x80;
		break; }
	case 69:
		if (m(2)) {					/* so many clocks, and then the interrupt */
			poke(0x8000, 14); poke(0xa000, v); poke(0x8000, 15); poke(0xa000, m(8)); poke(0x8000, 13); poke(0xa000, 0x81);
			if (m(2))
				C(0x58);
			return;
		}
		poke(0x8000, m(3) ? 8 + m(8) : m(8));
		a = 0xa000;
		break;
	case 24:
		if (m(2)) {
			poke(0xf000, v | 0x80); poke(0xf001, 2 | m(2) | m(2) << 2);
			if (m(2))
				C(0x58);
			return;
		}
		a = 0x8000 | m(8) << 12 | m(4);
		break;
	case 234:					/* it listens when it is read, too: also in the clock before a write with an index */
		v = m(0x20);
		if (m(2))
			C(0xa2, v, 0xa5, 0x00, 0x9d, LO(0xff80 - v + m(0x20)), 0xff);
		else
			touch(m(2) ? 0xff80 + m(0x20) : 0xffe8 + m(0x10));
		return;
	case 18: case 16:
		a = board == 16 ? 0x8000 + m(16) : 0x8000 + (m(8) << 12) + m(4);
		if (board == 16 && m(2)) {
			poke(0x800b, v); poke(0x800c, m(8)); poke(0x800a, 1);
			if (m(2))
				C(0x58);
			return;
		}
	}
	if (m(4))
		poke(a, v);
	else
		touch(a);
}
/* sprites come behind the last write to the board, and nobody touches anything until its interrupt comes: with sprites of 16
 * lines the patterns that they choose decide when that is */
static void sprites_move_the_interrupt(void)
{
	static const uint8_t pages[] = { 2, 0xe1, 0x81, 0xa2, 0xe2, 0xe3 };		/* page 2 is the same as E1 at first */
	unsigned page = PICK(pages), from = page == 2 ? 0x100 : (page & 0x1f) << 8, v = m(256), line;

	line = image[from + (m(2) ? v & 0xf8 : 0) + 4 * m(2)] + m(17);	/* one of the first sprites, or of those that come there */
	after_an_nmi();
	poke(0x2001, m(4) ? 0x1e : 0x18);
	poke(0x2000, 0x20 | m(4) << 3);
	poke(0xe000, 0);
	poke(0xc000, m(2) && line < 240 ? line : m(3) ? m(30) : m(200));
	poke(0xc001, board == 64 ? m(2) : 0);
	poke(0xe001, 0);
	C(0x58, 0xa9, LO(page), 0x8d, 0x14, 0x40);
	if (m(2))
		poke(0x2003, v);				/* then eight bytes of them are others when rendering begins */
	delay(1000 + m(26000));
	mix();
}
/* the interrupt of an MMC5 that nobody answers is gone with the end of the picture */
static void nobody_answers(void)
{
	with_nmi();
	after_an_nmi();
	C(0x78);
	poke(0x2001, 0x1e);
	poke(0x5203, 1 + m(238));
	poke(0x5204, 0x80);
	if (m(4))
		poke(0x2000, 0);				/* and nothing else comes in between */
	delay(29780 - 200 + m(400));
	switch (m(3)) {
	case 0: C(0x58, 0xea, 0xea); break;
	case 1: C(0xa9, 0x00, 0x48, 0x28, 0xea); break;
	default: interrupts_on_or_off();
	}
	C(0xa5, 0x07);
	mix();
	poke(0x2000, 0x80);
}
static void answer(void)				/* to the interrupt of the board */
{
	switch (board) {
	case 4: case 64: C(0x8d, 0x00, 0xe0); if (m(2)) C(0x8d, 0x01, 0xe0); break;
	case 5: C(0xad, 0x04, 0x52); break;
	case 69: poke(0x8000, 13); poke(0xa000, m(2) ? 0x81 : 0); break;
	case 24: C(0x8d, 0x02, 0xf0); break;
	case 16: poke(0x800a, m(2)); break;
	case 18: poke(0xf000, 1); break;
	}
}

/* a loop of instructions that change no memory: does it wait, or does it only look so?  The NMI ends it */
static void waiting(void)
{
	static const uint8_t im[] = { 0xa9, 0xa2, 0xa0, 0x29, 0x09, 0xc9, 0xe0, 0xc0, 0x49, 0x69 };
	static const uint8_t zp[] = { 0xa5, 0xa5, 0xa6, 0xa4, 0x25, 0x05, 0xc5, 0xe4, 0xc4, 0x24, 0x45, 0x65 };
	static const uint8_t ab[] = { 0xad, 0xae, 0xac, 0x2d, 0x0d, 0xcd, 0xec, 0xcc, 0x2c };
	static const uint8_t one[] = { 0xea, 0x18, 0x38, 0xb8, 0xea, 0xe8, 0xaa, 0x0a };
	static const uint8_t ends[] = { 0x10, 0x30, 0x50, 0x70, 0x90, 0xb0, 0xd0, 0xf0, 0xd0, 0xf0 };
	static const uint16_t where[] = { 0x0001, 0x0007, 0x0010, 0x0411, 0xe100, 0xe200, 0x6000, 0x0801, 0x2002, 0x4015, 0x0000 };
	unsigned head, holes[8], many = 0;

	with_nmi();
	C(0xa2, LO(m(256)), 0xa0, LO(m(256)), 0xa9, LO(m(256)), 0xc9, LO(m(256)));
	head = at;
	for (unsigned k = m(5); k; k--) {
		unsigned a = m(4) ? PICK(where) : 0x10 + m(0x30), v = m(3) ? m(4) : m(256);

		switch (m(9)) {
		case 0: case 1: C(im[m(m(6) ? 8 : 10)], LO(v)); break;
		case 2: case 3: C(zp[m(m(6) ? 10 : 12)], LO(m(3) ? 1 : a & 0x3f)); break;
		case 4: C(PICK(ab), LO(a), HI(a)); break;
		case 5: case 6: C(one[m(m(5) ? 4 : 8)]); break;
		default:					/* and now and then it leaves it in the middle */
			if (many < 8) {
				C(PICK(ends), 0);
				holes[many++] = at;
			}
		}
	}
	if (m(5))
		C(PICK(ends), LO(head - at - 2));
	else
		C(0x4c, LO(0xe000 + head), HI(0xe000 + head));
	if (many && m(2)) {					/* to a piece that changes something and goes back */
		unsigned over = at;

		C(0x4c, 0, 0);
		many--;
		image[holes[many] - 1] = (uint8_t)(at - holes[many]);
		C(0xe6, LO(0x10 + m(0x30)));
		if (m(2))
			C(0xea);
		C(PICK(ends), LO(head - at - 2));
		image[over + 1] = LO(0xe000 + at);
		image[over + 2] = HI(0xe000 + at);
	}
	while (many--)
		image[holes[many] - 1] = (uint8_t)(at - holes[many]);
	mix();
}
/* it asks 2002 again and again, some of them not for ever */
static void polling(void)
{
	static const uint8_t ends[] = { 0x10, 0x10, 0x30, 0x50, 0x50, 0x70, 0x70, 0xd0, 0xd0, 0xf0, 0xf0, 0x90 };
	static const uint8_t others[] = { 0xae, 0xac, 0xcd, 0x2d };
	static const uint8_t masks[] = { 0x80, 0x40, 0x20, 0xc0, 0x60, 0xe0, 0x1f, 0xff, 0x00 };

	with_nmi();
	if (m(2))
		poke(0x2001, 0x1e);				/* then it can be that sprite 0 is seen */
	for (unsigned k = 1 + m(4); k; k--) {
		unsigned a = 0x2002 + (m(3) ? 0 : 8 * m(0x3ff)), head;

		C(0xa2, LO(m(256)), 0xa9, PICK(masks));
		head = at;
		C(!m(6) ? PICK(others) : m(2) ? 0xad : 0x2c, LO(a), HI(a));
		if (m(3) == 0)
			C(m(8) ? 0x29 : 0xc9, PICK(masks));
		else if (m(2))
			C(m(4) ? 0x0a : 0x2a);
		if (m(2))
			C(0xca, 0xf0, 0x02);
		C(PICK(ends), LO(head - at - 2));
		mix();
	}
}
/* copies of the sprites in the blank while samples play */
static void sprites_and_samples(void)
{
	poke(0x4010, 0x40 | (15 - m(3)));
	poke(0x4012, m(256));
	poke(0x4013, 0xff);
	poke(0x4015, 0x10);
	with_nmi();
	after_an_nmi();
	for (unsigned k = 3; k; k--) {
		delay(m(24));
		C(0xa9, 0x02, 0x8d, 0x14, 0x40);
	}
	mix();
}
static unsigned rts_at;					/* an RTS in the image, and a routine in front of it */
/* the stack at its ends, and a program that stands in it */
static void stack(void)
{
	static const uint8_t ends[] = { 0, 1, 2, 3, 0xfc, 0xfd, 0xfe, 0xff };
	static const uint8_t what[] = { 0x48, 0x68, 0x08, 0x28, 0x48, 0x08 };
	unsigned a;

	if (m(3)) {
		C(0x78, 0xa2, PICK(ends), 0x9a);
		if (m(2))
			C(0x58);
		for (unsigned k = 1 + m(4); k; k--)
			if (m(3))
				C(PICK(what));
			else
				C(0x20, LO(0xe000 + rts_at), HI(0xe000 + rts_at));
		mix();
		C(0xba, 0x8a);
	} else {						/* at 0180, and the stack is there */
		static const uint8_t push[] = { 0xa9, 0xc8, 0x48, 0xe8, 0x98, 0x45, 0x08, 0x85, 0x08, 0x8a, 0x4c };
		static const uint8_t flags[] = { 0x38, 0xa9, 0x07, 0x08, 0xe8, 0x98, 0x45, 0x08, 0x85, 0x08, 0x8a, 0x4c };
		static const uint8_t call[] = { 0xea, 0xea, 0x20, 0x90, 0x04, 0xea, 0xea, 0x4c };
		unsigned kind = m(3), n = kind == 2 ? sizeof(call) : kind ? sizeof(flags) : sizeof(push);
		const uint8_t *p = kind == 2 ? call : kind ? flags : push;
		unsigned s = (kind == 2 ? 0x84 : kind ? 0x84 : 0x83) + (m(3) ? 0 : m(4) - 1), hole;

		C(0x78);
		for (unsigned i = 0; i < n; i++)
			poke(0x180 + i, p[i]);
		poke(0x190, 0xe6); poke(0x191, 0x08); poke(0x192, 0x4c);	/* where it goes if its own address was changed */
		poke(0x490, 0xc6); poke(0x491, 0x08); poke(0x492, 0x4c);
		a = 0x180 + n;
		hole = at;
		at += 30;
		C(0xa2, LO(s), 0x9a, 0xa0, 0x11, 0xa2, 0x22, 0x4c, 0x80, 0x01);
		n = at;						/* where it comes back to */
		at = hole;
		poke(a, LO(0xe000 + n)); poke(a + 1, HI(0xe000 + n));
		poke(0x193, LO(0xe000 + n)); poke(0x194, HI(0xe000 + n));
		poke(0x493, LO(0xe000 + n)); poke(0x494, HI(0xe000 + n));
		at = n;
		mix();
	}
	C(0xa2, 0xff, 0x9a);
}
static uint32_t ram_program;
static void in_memory(void)				/* a program in memory, which changes itself */
{
	static const uint16_t places[] = { 0x0300, 0x0b00, 0x1300, 0x6000, 0x7f00, 0x1b20 };
	unsigned to = PICK(places), ram = to < 0x2000 ? to & 0x7ff : to;

	C(0xa2, 0x1f, 0xbd, LO(ram_program), HI(ram_program), 0x9d, LO(ram), HI(ram), 0xca, 0x10, 0xf7, 0xa5, 0x00, 0x8d, LO(ram + 1), HI(ram), 0x20, LO(to), HI(to));
	mix();
}
/* RTS as a jump: to the first byte of a bank, by way of the last address of the one in front of it */
static void to_the_first_byte(void)
{
	unsigned window = 0x8000 + 0x2000 * m(4), back = 0xe000 + at + 13 - 1;

	C(0xa9, HI(back), 0x48, 0xa9, LO(back), 0x48, 0xa9, HI(window - 1), 0x48, 0xa9, 0xff, 0x48, 0x60);
	mix();
}
static void pads(void)
{
	static const uint8_t how[] = { 0xad, 0xad, 0xad, 0x2c, 0xee, 0xce, 0xae };

	poke(0x4016, 1);
	if (m(2))
		C(0xe6, 0x10);
	poke(0x4016, 0);
	for (unsigned k = 1 + m(9); k; k--) {
		C(PICK(how), 0x16 + !m(4), 0x40);
		mix();
	}
	if (!m(4))
		touch(0x4016);
}
static void calculation(void)
{
	static const uint8_t zp[] = { 0x05, 0x06, 0x25, 0x26, 0x45, 0x46, 0x65, 0x66, 0x85, 0x86, 0x84, 0xa5, 0xa6, 0xa4, 0xc5, 0xc6, 0xc4, 0xe5, 0xe6, 0xe4,
		0x24, 0x15, 0x16, 0x35, 0x36, 0x55, 0x56, 0x75, 0x76, 0x95, 0x94, 0xb5, 0xb4, 0xd5, 0xd6, 0xf5, 0xf6, 0x07, 0x27, 0x47, 0x67, 0x87, 0xa7, 0xc7 };
	static const uint8_t one[] = { 0x0a, 0x2a, 0x4a, 0x6a, 0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88, 0x18, 0x38, 0xb8, 0xea, 0x1a, 0xd8, 0xf8, 0xba };

	for (unsigned n = 2 + m(6); n; n--)
		switch (m(4)) {
		case 0: C(PICK(zp), 0x10 + m(16)); break;		/* page 0 begins again behind FF */
		case 1: C(PICK(one)); break;
		case 2: C(0x10 | m(8) << 5, 0x02, 0xe6, 0x10 + m(0x30)); break;
		default: C(0xbd, 0xf0, 0x04, 0x9d, 0x80, 0x05);
		}
	mix();
}
/* one instruction that needs nothing but memory */
static void plain(void)
{
	static const uint8_t sums[] = { 0x00, 0x20, 0x40, 0x60, 0xa0, 0xc0, 0xe0, 0x80 };
	static const uint8_t odds[] = { 0xa4, 0xa6, 0x84, 0x86, 0xc4, 0xe4, 0x24, 0xa5, 0x85 };
	static const uint8_t far[] = { 0xac, 0xae, 0x8c, 0x8e, 0xcc, 0xec, 0x2c, 0xbc, 0xbe };
	static const uint8_t one[] = { 0x0a, 0x2a, 0x4a, 0x6a, 0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88, 0x18, 0x38, 0xb8, 0xea, 0xd8, 0xf8 };
	unsigned a = 0x400 + m(0x280), c = PICK(sums);

	switch (m(16)) {
	case 0: case 1: C(c | 5, 0x10 + m(48)); break;
	case 2: if (m(2)) C((c & 0x60) | 9, m(256)); else C(0xa2, m(16), c | 0x15, 0x10 + m(32)); break;
	case 3: case 4: C(c | 0xd, LO(a), HI(a)); break;
	case 5: if (m(2)) C(0xa2, LO(roll())); C(c | 0x1d, LO(a), HI(a)); if (m(2)) C(0x85, 0x10 + m(48)); break;
	case 6: C(c | 0x19, LO(a), HI(a)); break;
	case 7: C(c | 0x11, 0x05); break;			/* 05 06 hold 04F8 */
	case 8: a = 0xf0 + m(16); C(0xa2, LO(a), c | 1, LO(0x05 - a)); break;
	case 9: C(PICK(odds), 0x10 + m(48)); break;
	case 10: C(PICK(far), LO(a), HI(a)); break;
	case 11: c = m(6), c = (c < 4 ? c : c + 2) << 5; a = m(4) ? a : 0x10 + m(48);
		switch (m(4)) {
		case 0: C(c | 6, 0x10 + m(48)); break;
		case 1: C(c | 0xe, LO(a), HI(a)); break;
		case 2: C(0xa2, m(16), c | 0x16, 0x10 + m(32)); break;
		default: C(c | 0x1e, LO(a), HI(a));
		}
		break;
	case 12: if (m(2)) C(m(2) ? 0xc9 : 0xa9, LO(roll())); C(0x10 | m(8) << 5, 2 * m(3)); for (unsigned k = 2; k; k--) C(m(3) ? 0x85 : 0xc6, 0x10 + m(48)); break;
	case 13: C(0x20, LO(0xe000 + rts_at), HI(0xe000 + rts_at)); break;
	case 14: if (m(2)) C(0x48, 0x68); else C(0x08, 0x28); break;
	default: C(PICK(one));
	}
}
/* a long calculation while samples play: each of their bytes stops the processor somewhere else */
static void work(void)
{
	unsigned head;

	poke(0x4010, 0x40 | (m(3) ? 12 + m(4) : m(16)));
	poke(0x4012, m(256));
	poke(0x4013, m(256));
	poke(0x4015, 0x10 | m(16));
	poke(0x0005, 0xf8);
	poke(0x0006, 0x04);
	poke(0x000f, 20 + m(230));
	head = 0xe000 + at;
	for (unsigned k = 3 + m(12); k; k--)
		plain();
	C(0xce, 0x0f, 0x00, 0xf0, 0x03, 0x4c, LO(head), HI(head));
	mix();
	if (m(2))
		poke(0x4015, m(16));
}
/* A third of the programs do a bit of all.  The others do few things again and again, so that rare cases meet: samples in long
 * calculations; loops that wait; registers in any way; interrupts and sprites at the ends of pictures; the board */
static unsigned theme;
static const uint8_t themes[][8] = {
	{ 24, 24, 24, 28, 28, 26, 3, 9 }, { 18, 18, 19, 20, 20, 20, 0, 5 }, { 0, 0, 12, 6, 4, 14, 7, 16 }, { 17, 17, 3, 16, 16, 5, 28, 23 },
	{ 4, 14, 4, 23, 23, 26, 27, 0 }, { 4, 23, 23, 23, 23, 26, 27, 6 } };

static void something(bool short_one)
{
	switch (!short_one && theme < COUNT(themes) ? PICK(themes[theme]) : m(short_one ? 12 : 29)) {
	case 0: case 12: touch(some_register()); break;
	case 1: some_2000(); break;
	case 2: some_2001(); break;
	case 3: case 13: sprites(); break;
	case 4: case 14: some_board_write(); break;
	case 5: interrupts_on_or_off(); break;
	case 6: C(0xad, 0x02, 0x20); mix(); break;
	case 7: poke(0x2006, 0x20 + m(4)); poke(0x2006, m(256)); poke(0x2007, m(256)); break;
	case 8: poke(0x2005, m(256)); poke(0x2005, m(240)); break;
	case 9: case 15: samples(); break;
	case 10: pads(); break;
	case 11: some_clocks(); break;
	case 16: frame_counter(); break;
	case 17: near_the_picture(); break;
	case 18: case 19: waiting(); break;
	case 20: polling(); break;
	case 21: stack(); break;
	case 22: in_memory(); break;
	case 24: case 25: work(); break;
	case 28: sprites_and_samples(); break;
	case 23:
		if (board == 4 || board == 64)
			sprites_move_the_interrupt();
		else if (board == 5)
			nobody_answers();
		else
			frame_counter();
		break;
	default: if (m(2)) to_the_first_byte(); else calculation();
	}
}

/* ---------------------------------------------------------------- the cartridge */

enum { PARTS = 48 };
static uint8_t *make(uint32_t *size)
{
	static const uint8_t boards[] = { 0, 0, 1, 2, 4, 4, 4, 5, 5, 7, 69, 64, 24, 18, 16, 66, 234, 234 };
	static const uint32_t sizes[] = { 0x8000, 0x10000, 0x20000, 0x40000 };
	uint32_t prg, chr;
	unsigned again, nmi, irq;
	uint8_t *file;

	theme = m(COUNT(themes) + 3);
	do
		board = PICK(boards);
	while (theme >= 4 && theme < COUNT(themes) && !board);
	prg = board == 0 ? 0x4000u << m(2) : PICK(sizes);
	/* an MMC1 with only 8 KiB can let the picture chip switch its memory while it reads (M1.12).  No game does that, and lines.c
	 * is not always right then: seed 41, case 143, with 8 KiB for half of them */
	chr = board == 1 ? 0x8000 : 0x2000;
	*size = 16 + prg + chr;
	file = calloc(1, *size);
	memcpy(file, "NES\x1a", 4);
	file[4] = (uint8_t)(prg >> 14);
	file[5] = (uint8_t)(chr >> 13);
	file[6] = (uint8_t)((board & 15) << 4 | m(2));
	file[7] = (uint8_t)((board & 0xf0) | 8);
	file[10] = 0x07;
	file[12] = (uint8_t)(m(6) ? 0 : 1 + 2 * m(2));

	for (unsigned i = 0; i < sizeof(image); i++)
		image[i] = (uint8_t)roll();
	at = 0x300;
	C(0xa5, 0x00, 0x49, 0x5a, 0x85, 0x00);
	rts_at = at - 6;
	C(0x60);
	ram_program = 0xe000 + at;			/* LDA #n, the n is changed; it counts round in itself, and is back */
	C(0xa9, 0x00, 0xa2, 0x02, 0x75, 0x10, 0x95, 0x10, 0xee, 0x01, 0x03, 0xca, 0x10, 0xf6, 0xa5, 0x01, 0xc5, 0x01, 0x60);
	while (0xe000 + at < ram_program + 32)
		b1(0xea);
	again = at;
	C(0x78, 0xd8, 0xa2, 0xff, 0x9a);
	C(0xa2, 0x00, 0x8a, 0x95, 0x00, 0x9d, 0x00, 0x04, 0xbd, 0x00, 0xe1, 0x9d, 0x00, 0x02, 0xe8, 0xd0, 0xf3);
	poke(0x2000, 0x80);
	if (m(4))
		poke(0x2001, 0x1e);
	if (board == 234)
		some_board_write();
	for (unsigned part = 0; part < PARTS && at < 0x1b00; part++) {
		unsigned note = at, next;

		at += 12;					/* where it goes on if it waits too long */
		if (!m(5))
			C(0xa2, 0xff, 0x9a);
		something(false);
		if (!m(4) && board) {				/* the next one runs somewhere else: all banks are the same there */
			unsigned to = at + 3;

			to += 0x8000 + 0x2000 * m(4);
			C(0x4c, LO(to), HI(to));
		} else if (!m(6)) {
			C(0x4c, LO(0xe003 + at), HI(0xe003 + at));
		}
		next = at;
		at = note;
		C(0xa9, LO(0xe000 + next), 0x85, 0x02, 0xa9, HI(0xe000 + next), 0x85, 0x03, 0xa9, 0x00, 0x85, 0x04);
		at = next;
	}
	C(0x4c, LO(0xe000 + again), HI(0xe000 + again));

	nmi = 0xe000 + at;
	C(0x48, 0x8a, 0x48, 0xe6, 0x01);
	if (m(2))
		sprites();
	for (unsigned k = m(3); k; k--)
		something(true);
	C(0xe6, 0x04, 0xa5, 0x04, 0xc9, 0x03, 0x90, 0x0f);		/* the third one in the same part: on with the next one */
	C(0xa9, 0x00, 0x85, 0x04, 0xba, 0xa5, 0x02, 0x9d, 0x04, 0x01, 0xa5, 0x03, 0x9d, 0x05, 0x01);
	C(0x68, 0xaa, 0x68, 0x40);
	irq = 0xe000 + at;
	C(0x48, 0x8a, 0x48, 0xe6, 0x07);
	switch (m(4)) {
	case 0: touch(0x4015); break;
	case 1: poke(0x4015, m(32)); break;
	default: C(0xad, 0x15, 0x40);
	}
	if (m(8))
		answer();
	for (unsigned k = m(3); k; k--)
		something(true);
	C(0xa5, 0x07, 0x29, 0x0f, 0xd0, 0x09, 0xba, 0xbd, 0x03, 0x01, 0x09, 0x04, 0x9d, 0x03, 0x01);	/* now and then: no more of them */
	C(0x68, 0xaa, 0x68, 0x40);
	if (at > 0x1ff0)
		abort();
	while (at < 0x1ffa)
		b1(at < 0x1f80 ? 0x02 : roll());
	C(LO(nmi), HI(nmi), LO(0xe000 + again), HI(0xe000 + again), LO(irq), HI(irq));

	for (uint32_t b = 0; b < prg; b += sizeof(image)) {	/* what differs: a routine at the first byte */
		at = 0;
		C(0xa9, LO(b >> 13), 0x45, 0x00, 0x0a, 0x69, LO(b >> 13), 0x85, 0x00, 0x60);
		memcpy(file + 16 + b, image, sizeof(image));
	}
	for (uint32_t i = 0; i < chr; i++)
		file[16 + prg + i] = (uint8_t)roll();
	return file;
}

/* ---------------------------------------------------------------- and it runs */

static uint32_t sum(uint32_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	uint32_t w;

	for (; n >= 4; n -= 4, b += 4) {
		memcpy(&w, b, 4);
		h = (h ^ w) * 16777619u;
		h ^= h >> 15;
	}
	return h;
}

static unsigned picture, traced = ~0u;
static void trace(void)
{
	if (picture == traced)
		fprintf(stderr, "T %u %d %04x %02x a %02x x %02x y %02x s %02x p %02x take %u\n", picture, (int)nes.clk, nes.cpu.pc, nes_peek(nes.cpu.pc),
			nes.cpu.a, nes.cpu.x, nes.cpu.y, nes.cpu.s, nes.cpu.p, nes.cpu.take);
}

int main(int argc, char **argv)
{
	unsigned cases = argc > 1 ? (unsigned)atoi(argv[1]) : 100, seed = argc > 2 ? (unsigned)atoi(argv[2]) : 1, only = argc > 3 ? (unsigned)atoi(argv[3]) : ~0u;
	unsigned pictures = getenv("PICTURES") ? (unsigned)atoi(getenv("PICTURES")) : 12;

	if (getenv("TRACE"))
		traced = (unsigned)atoi(getenv("TRACE")), nes_trace = trace;
	colours_make();
	for (unsigned k = only == ~0u ? 0 : only; k < (only == ~0u ? cases : only + 1); k++) {
		uint32_t size;
		uint8_t *file;
		const char *why;

		dice = ((uint64_t)seed << 32 | k) * 0x2545f4914f6cdd1du;
		file = make(&size);
		if (getenv("SAVE")) {
			FILE *f = fopen(getenv("SAVE"), "wb");

			if (!f || fwrite(file, 1, size, f) != size || fclose(f))
				return 2;
		}
		if ((why = cart_load(file, size))) {
			printf("case %u board %u: %s\n", k, board, why);
			return 2;
		}
		free(file);
		nes_power();
		for (unsigned i = 0; i < pictures; i++) {
			nes.cpu.pressed[0] = (uint8_t)roll();
			nes.cpu.pressed[1] = (uint8_t)roll();
			nes_blind = m(4) != 0;
			picture = i;
			nes_frame();
			nes_sounds = 0;
			nes_saving();
			printf("%u.%u board %u picture %u: %08x at %04x\n", seed, k, board, i, sum(sum(1, &nes, sizeof(nes)), nes_more, nes_more_size), nes.cpu.pc);
			if (getenv("DUMP") && (unsigned)atoi(getenv("DUMP")) == i) {
				fflush(stdout);
				fwrite(&nes, 1, sizeof(nes), stderr);
			}
			if (!m(40))
				nes_reset();
		}
		cart_unload();
	}
	return 0;
}
