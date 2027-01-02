/* SPDX-License-Identifier: MIT
 *
 * life.c: a long random life of the whole core in one process, through the interface that the player uses.
 *
 * Written from: the head of nes.h, libretro.h (MIT), and for the programs below facts/.  The frame of it is that of our Genesis
 * core (cores/genesis-new/test/life.c).  No source of an emulator was read for it.
 *
 * The fast parts keep much outside of the block nes: tables made from the patterns, the map of the cartridge, what the
 * processor waits for, what the last picture showed.  All of it has to be made anew whenever nes changes from outside.
 * So this program lives: it loads a game, runs pictures (shown, hidden, or now this and now that), saves states and
 * loads them, pushes the button, writes battery memory, loads another game or the same again, is refused, and says for
 * every picture what came out: the size and a sum of it, and how many samples with which sum; and now and then a sum of
 * the state.  life.sh runs the same life
 * - with the simple version and with the fast parts: every line has to be the same;
 * - with detours and without (NODETOUR=1).  A detour saves a state, does something, and loads the state again: nothing
 *   at all, a second time, a refused one, a few pictures, a reset, another game, a state of another moment, a state
 *   with spoiled bytes.  Its lines begin with ~, and without them the life has to be the same as if it had not been.
 *   That the state is the same behind it is looked at here, and that a game begins each time as the first time, and
 *   that the button leaves the battery memory alone.
 *
 *   life SEED STEPS [GAME[=STATE]...]	GAME: a file, or made:N.  =STATE, up to four times: what retro_serialize()
 *					gave, for the life to load.  Without a game: five of made:N, others for
 *					each SEED
 *   life save N FILE			writes the program made:N
 * Environment: NODETOUR=1; CALM=1: no spoiled states; DUMP=STEP,FILE: the state behind that step.
 *
 * The programs made:N are made up here, each from its number, for nearly a hundred kinds of boards.  Each one goes through a list of things
 * that programs do, again and again: waiting in many ways, scrolling in the middle of the picture, tables, colours,
 * sprites, sound, samples, the registers of its board, interrupts, all instructions; what it does depends on the
 * pad and on a number in its memory that changes with everything.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "../nes.h"

#define GAMES 64
#define STATES 4
#define HEAD (retro_serialize_size() - sizeof(nes_t) - nes_more_size)	/* of a state */

/* ---------------------------------------------------------------- dice: each step has its own, for life and detours */

typedef struct { uint64_t s; } dice_t;
static dice_t life, aside, *dice;		/* dice: whose turn it is */

static uint32_t roll(dice_t *d)
{
	uint64_t z = d->s += 0x9e3779b97f4a7c15u;

	z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
	z = (z ^ z >> 27) * 0x94d049bb133111ebu;
	return (uint32_t)(z ^ z >> 31);
}
static unsigned below(unsigned n) { return roll(dice) % n; }
static int once_in(unsigned n) { return !below(n); }

/* ---------------------------------------------------------------- what is said */

static const char *mark = "";			/* "~ " in a detour */
static unsigned step, wrongs;

static __attribute__((format(printf, 1, 2))) void say(const char *how, ...)
{
	va_list a;

	printf("%s%u ", mark, step);
	va_start(a, how);
	vprintf(how, a);
	va_end(a);
	putchar('\n');
}
static uint32_t sum(uint32_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	uint32_t w;

	for (; n >= 4; n -= 4, b += 4) {
		memcpy(&w, b, 4);
		h = (h ^ w) * 16777619u;
		h ^= h >> 15;
	}
	while (n--)
		h = (h ^ *b++) * 16777619u;
	return h;
}

/* ---------------------------------------------------------------- the player's side */

static unsigned seen = 3, buttons[2];
static int mute;				/* the environment does not know the question for sound and picture */
static struct { unsigned w, h, n, pictures; uint32_t dots, sound; } got;
static bool environment(unsigned what, void *data)
{
	if (what == RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_ENABLE && !mute) {
		*(int *)data = (int)seen;
		return true;
	}
	if (what == RETRO_ENVIRONMENT_SET_MESSAGE)
		say("message: %s", ((struct retro_message *)data)->msg);
	return what == RETRO_ENVIRONMENT_SET_PIXEL_FORMAT || what == RETRO_ENVIRONMENT_SET_MESSAGE;
}
static void video(const void *data, unsigned w, unsigned h, size_t pitch)
{
	got.w = w;
	got.h = h;
	got.pictures++;
	got.dots = 0;
	for (unsigned y = 0; y < h; y++)
		got.dots = sum(got.dots, (const uint8_t *)data + y * pitch, w * 2);
}
static size_t audio(const int16_t *data, size_t n)
{
	if (n > 300)				/* the player may take a part only */
		n -= n / 3;
	got.sound = sum(got.sound, data, n * 4);
	got.n += (unsigned)n;
	return n;
}
static void audio1(int16_t l, int16_t r) { (void)l; (void)r; }
static void poll(void) { }
static int16_t pressed(unsigned port, unsigned device, unsigned index, unsigned id)
{
	(void)device; (void)index;
	return port < 2 && id < 16 ? buttons[port] >> id & 1 : 0;
}

/* ---------------------------------------------------------------- programs, made up */

static uint8_t *file;				/* the one that is being made: header, program, patterns */
static uint8_t image[0x2000];			/* what each bank of 8 KiB has, but for 0000-04FF and a few bytes */
static uint32_t at;				/* in the image; the program runs at E000 + at */
static dice_t maker;
static unsigned board;

static void b1(unsigned v) { if (at < sizeof(image)) image[at] = (uint8_t)v; at++; }
static void code(unsigned n, const uint8_t *p) { while (n--) b1(*p++); }
#define C(...) code(sizeof((uint8_t[]){ __VA_ARGS__ }), (uint8_t[]){ __VA_ARGS__ })
#define LO(a) ((uint8_t)(a))
#define HI(a) ((uint8_t)((a) >> 8))
/* at most one of these in a call or a sum: C does not say who is asked first, and two compilers would make two programs */
static unsigned m(unsigned n) { return roll(&maker) % n; }
static unsigned m_of(unsigned n, const unsigned *p) { return p[m(n)]; }
#define ONE_OF(...) m_of(sizeof((unsigned[]){ __VA_ARGS__ }) / sizeof(unsigned), (unsigned[]){ __VA_ARGS__ })

/* work RAM: 00 the number of chance, 01 counts NMIs, 02 the part that runs, 03 04 the watchman, 05 06 a pointer, 07 counts
 * IRQs, 08-0F for loops, 10-3F and 0400-07FF for everybody, 0200 sprites, 0300 a program */
static void poke(unsigned a, unsigned v) { C(0xa9, LO(v), 0x8d, LO(a), HI(a)); }
static void mix(void) { C(0x45, 0x00, 0x2a, 0x69, 0x35, 0x85, 0x00); }		/* A into the number of chance */
static void chance(void) { C(0xa5, 0x00, 0x2a, 0x49, LO(m(256)), 0x85, 0x00); }	/* and A is it */
static void poke_chance(unsigned a) { chance(); C(0x8d, LO(a), HI(a)); }
static void delay(unsigned clocks)
{
	if (clocks > 1280)
		C(0xa0, LO(clocks / 1290 + 1), 0xa2, 0x00, 0xca, 0xd0, 0xfd, 0x88, 0xd0, 0xf8);
	else
		C(0xa2, LO(clocks / 5 + 1), 0xca, 0xd0, 0xfd);
	for (unsigned k = m(3); k; k--)
		C(0xea);
	if (m(2))
		C(0xa5, 0x08);
}
static void some_delay(void) { delay(m(3) ? m(400) : m(12000)); }
static unsigned some_ctrl(void) { return m(4) ? 0x80 | m(128) : 0x80 | ONE_OF(0x08, 0x10, 0x18, 0x00, 0x28); }
static unsigned some_mask(void) { return m(5) ? ONE_OF(0x1e, 0x1e, 0x1e, 0x18, 0x0a, 0x14, 0x08, 0x10, 0x1f, 0x3e, 0xfe) : m(256); }
static void address(unsigned a) { C(0xa9, HI(a), 0x8d, 0x06, 0x20, 0xa9, LO(a), 0x8d, 0x06, 0x20); }
static void sprites(void) { poke(0x2003, 0); poke(0x4014, 0x02); }
static unsigned some_vram(void)
{
	unsigned a = m(0x4000);

	switch (m(6)) {
	case 0: return 0x3f00 + (a & 31);
	case 1: return a & 0x1fff;			/* patterns, if they are memory */
	case 2: return 0x23c0 | (a & 0xc3f);
	default: return 0x2000 | (a & 0xfff);
	}
}

/* ---- the registers of the boards.  Any write anywhere is good; these are those that do something */
static void board_poke(unsigned a, unsigned v)
{
	if (m(8))
		poke(a, v);
	else
		poke_chance(a);
}
static void some_board_write(void)
{
	unsigned v = m(3) ? m(32) : m(256), a = 0x8000 | m(8) << 12, low = ONE_OF(0, 1, 2, 3, 0, 1, 2, 3, 4, 8, 12, 0x10, 0x20, 0x30, 0x40, 0x3c);

	switch (board) {
	case 1: case 155:				/* five bits, one after the other; now and then broken off */
		a = 0x8000 + 0x2000 * m(4) + m(0x1f00);
		if (a < 0xa000 && m(2))
			v |= 0x0c;
		C(0xa9, LO(v));
		for (unsigned k = m(9) ? 5 : 1 + m(7); k; k--)
			C(0x8d, LO(a), HI(a), 0x4a);
		if (!m(12))
			poke(0x8000, 0x80);
		return;
	case 5:
		a = ONE_OF(0x5100, 0x5101, 0x5102, 0x5103, 0x5104, 0x5105, 0x5106, 0x5107, 0x5113, 0x5114, 0x5115, 0x5116, 0x5117, 0x5120, 0x5121,
			0x5122, 0x5123, 0x5124, 0x5125, 0x5126, 0x5127, 0x5128, 0x5129, 0x512a, 0x512b, 0x5130, 0x5200, 0x5201, 0x5202, 0x5203, 0x5204,
			0x5203, 0x5204, 0x5205, 0x5206, 0x5c00, 0x5c00, 0x5000, 0x5002, 0x5003, 0x5010, 0x5011, 0x5015);
		if (a == 0x5102 && m(2)) { poke(0x5102, 2); poke(0x5103, 1); return; }
		if (a == 0x5203) v = m(240);
		if (a == 0x5204) v = 0x80;
		if (a >= 0x5114 && a < 0x5118 && m(3)) v |= 0x80;
		if (a == 0x5c00) a += m(0x400);
		break;
	case 19: case 210:
		a = m(2) ? a | m(0x800) | m(2) << 11 : ONE_OF(0x4800, 0x5000, 0x5800, 0xf800, 0x4800);
		if (a == 0x5800) v = 0x80 | 0x70 | m(16);
		break;
	case 16: case 153: case 157: case 159:
		a = (board == 16 && m(3) ? 0x6000 : 0x8000) + m(16);
		break;
	case 69:
		poke(0x8000, v & 15);
		a = 0xa000;
		v = m(2) ? m(64) : 0x81;
		break;
	case 85:
		low = ONE_OF(0, 8, 0x10, 0x10, 0x20, 0x30);
		a |= low;
		break;
	case 4: case 64: case 118: case 119: case 158: case 206: case 95: case 88: case 76: case 154:
		a = 0x8000 | m(4) << 13 | m(2);
		if (a < 0xa000) {
			poke(0x8000, m(3) ? m(8) : m(16) | m(4) << 6);
			a = 0x8001;
		} else if (a >= 0xc000 && a < 0xe000 && m(2))
			v = m(200);
		break;
	default:
		if (m(5))
			a |= low;
		else
			a = ONE_OF(0x4020, 0x4100, 0x5000, 0x5100, 0x5fff, 0x6000, 0x7ef0, 0x7efa, 0x7fff, 0x5800) + m(16);
	}
	board_poke(a, v);
}
/* the interrupt of the cartridge is answered: as its programs do it, and now and then not */
static void answer(void)
{
	switch (board) {
	case 4: case 64: case 118: case 119: case 158: case 48:
		poke(board == 48 ? 0xe000 : 0xe000, 0);
		if (m(4))
			poke(0xe001, 0);
		return;
	case 5: C(0xad, 0x04, 0x52); return;
	case 19: poke(0x5800, 0xff); return;
	case 69: poke(0x8000, 13); poke(0xa000, 0x81); return;
	case 16: case 153: case 159: poke(0x800a, 1); return;
	case 18: poke(0xf000, 1); return;
	case 65: poke(0x9004, 0); return;
	case 67: poke(0x8000, 0); return;
	case 24: poke(0xf002, 0); return;
	case 26: poke(0xf001, 0); return;
	case 85: poke(0xf010, 0); poke(0xf008, 0); return;
	case 21: case 22: case 23: case 25: case 73: poke(0xf000 + ONE_OF(3, 6, 1, 2, 12, 9), 0); return;
	default: some_board_write();
	}
}

/* ---- one thing that programs do.  The registers are free, the stack is as it was behind it */
static void some_sound(void)
{
	unsigned r = m(20), v = m(256);

	if (r < 4 && m(2))
		v |= 0x10;
	if (r == 0x10 && !m(2))
		v &= 0x4f;
	if (r == 0x13)
		v &= ONE_OF(0, 1, 3, 15, 255);
	poke(0x4000 + r, v);
}
static void some_calculation(void)
{
	static const uint8_t zp[] = { 0x05, 0x06, 0x25, 0x26, 0x45, 0x46, 0x65, 0x66, 0x85, 0x86, 0x84, 0xa5, 0xa6, 0xa4, 0xc5, 0xc6, 0xc4, 0xe5, 0xe6, 0xe4,
		0x24, 0x15, 0x16, 0x35, 0x36, 0x55, 0x56, 0x75, 0x76, 0x95, 0x94, 0xb5, 0xb4, 0xd5, 0xd6, 0xf5, 0xf6, 0x07, 0x27, 0x47, 0x67, 0x87, 0xa7, 0xc7,
		0xe7, 0x04, 0x14 };
	static const uint8_t one[] = { 0x0a, 0x2a, 0x4a, 0x6a, 0xaa, 0xa8, 0x8a, 0x98, 0xe8, 0xc8, 0xca, 0x88, 0x18, 0x38, 0xb8, 0xea, 0x1a, 0xd8, 0xf8, 0xba };
	static const uint8_t im[] = { 0x09, 0x29, 0x49, 0x69, 0xa9, 0xa2, 0xa0, 0xc9, 0xe0, 0xc0, 0xe9, 0x0b, 0x4b, 0x6b, 0xcb, 0x80 };
	static const uint8_t ab[] = { 0x0d, 0x0e, 0x2d, 0x2e, 0x4d, 0x4e, 0x6d, 0x6e, 0x8d, 0x8e, 0x8c, 0xad, 0xae, 0xac, 0xcd, 0xce, 0xcc, 0xed, 0xee, 0xec,
		0x2c, 0x1d, 0x1e, 0x19, 0x3d, 0x3e, 0x39, 0x5d, 0x5e, 0x59, 0x7d, 0x7e, 0x79, 0x9d, 0x99, 0xbd, 0xbc, 0xb9, 0xbe, 0xdd, 0xde, 0xd9, 0xfd, 0xfe, 0xf9,
		0x0f, 0x1f, 0x3b, 0x8f, 0xbf, 0xdf, 0xff, 0x0c, 0x1c, 0x9c, 0x9e, 0x9f };
	static const uint8_t in[] = { 0x01, 0x11, 0x21, 0x31, 0x41, 0x51, 0x61, 0x71, 0x81, 0x91, 0xa1, 0xb1, 0xc1, 0xd1, 0xe1, 0xf1, 0x03, 0x53, 0xa3, 0x93 };

	for (unsigned n = 3 + m(14); n; n--) {
		unsigned a = m(0x4000);

		switch (m(9)) {
		case 0: case 1: case 2: C(zp[m(sizeof(zp))], LO(0x10 + a % 0x30)); break;
		case 3: case 4: C(one[m(sizeof(one))]); break;
		case 5: C(im[m(sizeof(im))], LO(a)); break;
		case 6: a = 0x400 + a % 0x300; C(ab[m(sizeof(ab))], LO(a), HI(a)); break;
		case 7: C(0xa9, LO(a), 0x85, 0x20, 0xa9, 4 + (a >> 8 & 1), 0x85, 0x21, 0xa0, LO(a * 7), 0xa2, 0, in[m(sizeof(in))], 0x20); break;
		default: C(ONE_OF(0x10, 0x30, 0x50, 0x70, 0x90, 0xb0, 0xd0, 0xf0), 0x02, 0xe6, LO(0x10 + a % 0x30));
		}
	}
	mix();
}
/* a loop that waits for something that the picture, an interrupt or nobody changes: the watchman ends it */
static void some_waiting(void)
{
	unsigned k = m(13);

	if (m(3))
		poke(0x2000, some_ctrl());
	switch (k) {
	case 0: C(0x2c, 0x02, 0x20, 0x10, 0xfb); break;
	case 1: C(0xad, 0x02, 0x20, 0x10, 0xfb); break;
	case 2: case 3: C(0xa5, 0x01, 0xc5, 0x01, 0xf0, 0xfc); break;
	case 4: C(0xa9, 0x00, 0x85, 0x08, 0xa5, 0x01, 0x29, 0x03, 0xd0, 0xfa); break;
	case 5: C(0xad, 0x01, 0x00, 0xcd, 0x01, 0x00, 0xd0, 0x03, 0x4c, LO(at + 3 - 11 + 3), HI(0xe000 + at - 5)); break;
	case 6: C(0x4c, LO(at), HI(0xe000 + at)); break;
	case 7: C(0xa5, 0x07, 0xc5, 0x07, 0xea, 0xf0, 0xfb); break;
	case 8: C(0x2c, 0x02, 0x20, 0x70, 0xfb, 0x2c, 0x02, 0x20, 0x50, 0xfb); break;		/* sprite 0: first not, then so */
	case 9: C(0xad, 0x02, 0x20, 0x29, 0x40, 0xf0, 0xf9); break;
	case 10: C(0xad, 0x02, 0x20, 0x29, 0x20, 0xf0, 0xf9); break;
	case 11: C(0xa2, LO(m(256)), 0x2c, 0x02, 0x20, 0x70, 0x03, 0xca, 0xd0, 0xf8); break;	/* not for ever */
	default: C(0xa5, 0x01, 0x85, 0x08, 0xe6, 0x09, 0xa5, 0x08, 0xc5, 0x01, 0xf0, 0xf8);	/* it counts meanwhile */
	}
}
static uint32_t ram_program;			/* in the image: 32 bytes that are copied to 0300 */
static void something(bool short_one)
{
	unsigned a = some_vram(), n = 1 + m(short_one ? 24 : m(3) ? 60 : 255), v = m(256), from = 0x8000 + 0x2000 * m(4) + 0x100 + m(0x300);

	switch (m(short_one ? 16 : 34)) {
	case 0: case 16: poke(0x2000, some_ctrl()); break;
	case 1: case 17: poke(0x2001, some_mask()); break;
	case 2: case 18: poke(0x2005, v); if (m(5)) poke(0x2005, a & 255); break;
	case 3: case 19: address(m(3) ? 0x2000 | (a & 0xfff) : a); if (m(3)) poke(0x2000, some_ctrl()); break;
	case 4:							/* some bytes one behind the other */
		address(a);
		C(0xa9, LO(v));
		for (unsigned k = 1 + n % 20; k; k--) {
			C(0x8d, 0x07, 0x20);
			if (k & 1)
				C(0x69, LO(n));
		}
		break;
	case 5: case 20: case 21:				/* a loop that copies */
		if (m(2))
			poke(0x2001, 0);
		address(a);
		C(0xa2, LO(v), 0xa0, LO(n), 0xbd, LO(from), HI(from), 0x8d, 0x07, 0x20, 0xe8, 0x88, 0xd0, 0xf6);
		if (m(2)) { address(0x2000 | m(0x1000)); }
		if (m(2))
			poke(0x2001, 0x1e);
		break;
	case 6: case 22:					/* colours */
		address(0x3f00 + (v & 31));
		C(0xa2, LO(a), 0xa0, 1 + n % 32, 0xbd, LO(from), HI(from), 0x8d, 0x07, 0x20, 0xe8, 0x88, 0xd0, 0xf6);
		break;
	case 7: sprites(); break;
	case 8: case 23:					/* sprites by chance, or many in a row */
		C(0xa2, LO(v), 0xa0, LO(n), 0xbd, LO(from), HI(from), 0x9d, 0x00, 0x02, 0xe8, 0x88, 0xd0, 0xf6);
		if (m(2))
			for (unsigned k = 0; k < 9 + v % 5; k++)
				C(0xa9, LO(a + k % 3), 0x8d, LO(4 * k), 0x02);
		sprites();
		break;
	case 9: case 24: some_sound(); break;
	case 10: poke(0x4015, v & 31); break;
	case 11: poke(0x4017, v & 0xc0); break;
	case 12: case 13: case 25: case 26: some_board_write(); break;
	case 14: C(0xad, 0x02, 0x20); mix(); break;
	case 15: case 27: {					/* any register in any way */
		static const uint8_t how[] = { 0xad, 0xad, 0x8d, 0x8d, 0xee, 0xce, 0x0e, 0x2c, 0xbd, 0x9d, 0xb9, 0x99, 0xfe, 0x1e, 0xae, 0x8e, 0x8f, 0xcf };
		unsigned r = m(3) ? 0x2000 + m(8) + 8 * m(0x400) : 0x4000 + m(0x18);

		C(0xa2, LO(v & 15), 0xa0, LO(v >> 4), 0xa5, 0x00, how[m(sizeof(how))], LO(r), HI(r)); mix();
		if (!m(3))
			C(0xa2, LO(v | 0x80), 0xa5, 0x00, ONE_OF(0xbd, 0x9d), 0xc0 + (v & 31), 0x1f); /* 1FC0,X: from memory into the registers */
		break; }
	case 28:						/* what is there is read */
		address(a);
		for (unsigned k = 1 + n % 6; k; k--) { C(0xad, 0x07, 0x20); mix(); }
		if (m(2)) { poke(0x2003, v); C(0xad, 0x04, 0x20); mix(); }
		break;
	case 29:						/* the pads */
		poke(0x4016, 1); poke(0x4016, 0);
		C(0xa2, 0x08, 0xad, v & 1 ? 0x17 : 0x16, 0x40, 0x4a, 0x26, 0x09, 0xca, 0xd0, 0xf7, 0xa5, 0x09); mix();
		break;
	case 30:						/* samples */
		poke(0x4010, (v & 0xcf) | 0x0c * (n & 1)); poke(0x4012, a); poke(0x4013, n & 7); poke(0x4015, 0x1f);
		break;
	case 31:						/* a program in the work RAM, which is changed there */
		C(0xa2, 0x1f, 0xbd, LO(ram_program), HI(ram_program), 0x9d, 0x00, 0x03, 0xca, 0x10, 0xf7, 0xa5, 0x00, 0x8d, 0x01, 0x03, 0x20, 0x00, 0x03);
		break;
	case 32:						/* the battery memory */
		a = 0x6000 | (a & 0x1fff);
		C(0xa5, 0x00, 0x8d, LO(a), HI(a), 0xee, LO(a + 1), HI(a), 0xad, LO(a ^ 0x103), HI(a ^ 0x100)); mix();
		break;
	default:						/* jumps, the stack, BRK */
		switch (v % 7) {
		case 0: C(0x00, 0xea); break;
		case 1: a = 0xe000 + at + 9; C(0xa9, HI(a - 1), 0x48, 0xa9, LO(a - 1), 0x48, 0x60, 0xea, 0xea); break;
		case 2: a = 0xe000 + at + 14; C(0xa9, LO(a), 0x85, 0x10, 0xa9, HI(a), 0x85, 0x11, 0x6c, 0x10, 0x00, 0xea, 0xea, 0xea); break;
		case 3: C(0x08, 0x58, 0x28, 0x08, 0x78, 0x68); mix(); break;
		case 4: C(0x58); break;
		case 5: C(0xba, 0x86, 0x0f, 0xa0, LO(n), v & 8 ? 0x9b : 0xbb, LO(a), 0x05, 0xa6, 0x0f, 0x9a); mix(); break;	/* two that set S */
		default: C(0x48, 0x8a, 0x48, 0xba, 0x8a, 0xa8, 0x68, 0xaa, 0x68); mix();
		}
	}
}

/* made:N.  Every bank of 8 KiB is the same program for E000-FFFF, so the board may put there which it likes.  What differs is a
 * part that can be called at its beginning, and data.  A list of parts that do some things each goes round and round; the NMI
 * and the IRQ do things of their own, and a watchman in the NMI goes on with the next part if one lasts too long */
static uint8_t *make(unsigned number, size_t *size)
{
	static const uint16_t boards[] = { 0, 1, 2, 3, 4, 5, 7, 9, 64, 66, 4, 1, 10, 11, 13, 34, 69, 71, 118, 119, 155, 158, 206, 0, 2, 4, 5, 16, 18, 19, 21, 22,
		23, 24, 25, 26, 28, 30, 32, 33, 36, 40, 42, 48, 50, 65, 67, 68, 72, 73, 75, 76, 80, 82, 85, 88, 92, 95, 105, 112, 117, 153, 159, 163, 207, 210, 243,
		1, 4, 15, 41, 70, 78, 79, 87, 89, 93, 94, 97, 140, 180, 184, 200, 225, 228, 232, 240, 241, 242, 37, 45, 115, 189, 245, 90, 209, 35, 83 };
	static const uint16_t plain[] = { 0, 1, 2, 3, 4, 5, 7, 9, 64, 66 };
	uint32_t prg, chr, again, parts, list, nmi, irq, end;
	unsigned many_parts = 0, region;

	maker.s = number * 0x123456789u;
	board = number % 3 ? plain[number / 3 * 2 % 10 + (number % 3 == 2)] : boards[number / 3 % (sizeof(boards) / sizeof(*boards))];
	prg = board == 0 || board == 3 || board == 13 ? 0x8000 : 0x8000u << m(5);
	if ((board == 5 || board == 9 || board == 10 || board == 105) && prg < 0x20000)
		prg = 0x20000;
	chr = 0x2000u << m(6);
	if (board == 2 || board == 7 || board == 13 || board == 30 || board == 28 || (board < 5 && board != 3 && !m(3)))
		chr = 0;
	if (board == 0 && chr)
		chr = 0x2000;
	region = m(8) ? 0 : 1 + 2 * m(2);		/* now and then PAL or Dendy */
	*size = 16 + prg + chr;
	file = calloc(1, *size);
	memcpy(file, "NES\x1a", 4);
	file[4] = (uint8_t)(prg >> 14);
	file[5] = (uint8_t)(chr >> 13);
	file[6] = (uint8_t)((board & 15) << 4 | m(4));
	if (!m(8))
		file[6] |= 8;				/* four tables */
	file[7] = (uint8_t)((board & 0xf0) | 8);
	file[10] = (uint8_t)ONE_OF(0, 0x07, 0x70, 0x77, 0x90, 0x09);
	file[11] = (uint8_t)(chr ? board == 119 || board == 5 ? 7 : 0 : 7 + 2 * (board == 13 || board == 30 || board == 28));
	file[12] = (uint8_t)region;

	for (uint32_t i = 0; i < sizeof(image); i++)
		image[i] = (uint8_t)roll(&maker);
	at = 0x500 + m(0x100);
	ram_program = 0xe000 + at;				/* LDA #n (the n is changed); LDX #3; ADC 10,X; STA 10,X; INC 0301; DEX; BPL; INC 0305; RTS */
	C(0xa9, 0x00, 0xa2, 0x03, 0x75, 0x10, 0x95, 0x10, 0xee, 0x01, 0x03, 0xca, 0x10, 0xf6, 0xee, 0x05, 0x03, 0xad, 0x05, 0x03, 0x29, 0x1f, 0x8d, 0x05, 0x03, 0x60);
	while (0xe000 + at < ram_program + 32)
		b1(0xea);
	parts = at;						/* their addresses */
	at += 2 * 40;
	again = at;
	C(0x78, 0xd8, 0xa2, 0xff, 0x9a, 0xa9, 0x00, 0x8d, 0x00, 0x20, 0x8d, 0x01, 0x20, 0x2c, 0x02, 0x20, 0x10, 0xfb, 0x2c, 0x02, 0x20, 0x10, 0xfb);
	C(0xa2, 0x00, 0x8a, 0x95, 0x00, 0x9d, 0x00, 0x04, 0xe8, 0xd0, 0xf8);			/* the work RAM */
	C(0xa2, 0x00, 0xbd, 0x00, 0xe1, 0x9d, 0x00, 0x02, 0xe8, 0xd0, 0xf7);			/* sprites */
	address(0x3f00);
	C(0xa2, 0x20, 0xbd, 0x00, 0xe2, 0x8d, 0x07, 0x20, 0xca, 0xd0, 0xf7);
	if (!chr) {								/* patterns: 4 KiB */
		address(0);
		C(0xa0, 0x10, 0xa2, 0x00, 0xbd, 0x00, 0xe3, 0x29, LO(m(256)), 0x8d, 0x07, 0x20, 0xe8, 0xd0, 0xf5, 0x88, 0xd0, 0xf2);
	}
	address(0x2000);
	C(0xa0, 0x08, 0xa2, 0x00, 0xbd, 0x00, 0xe1, 0x8d, 0x07, 0x20, 0xe8, 0xd0, 0xf7, 0x88, 0xd0, 0xf4);
	sprites();
	address(0x2000);
	for (unsigned k = m(6); k; k--)
		some_board_write();
	poke(0x4015, 0x0f);
	poke(0x2000, 0x88);
	poke(0x2001, 0x1e);
	list = at;
	while (at < 0x1b00 && many_parts < 38) {
		image[parts + 2 * many_parts] = LO(0xe000 + at);
		image[parts + 2 * many_parts + 1] = HI(0xe000 + at);
		C(0xa9, many_parts++, 0x85, 0x02);
		for (unsigned k = 2 + m(6); k; k--)
			switch (m(20)) {
			case 0: case 1: case 2: some_waiting(); break;
			case 3: case 4: some_delay(); break;
			case 5: case 6: some_calculation(); break;
			case 7: C(0x20, 0x00, 0x80 + 0x20 * m(4)); break;	/* what differs from bank to bank */
			case 8:							/* a picture in parts: behind sprite 0 something changes */
				C(0xa5, 0x01, 0xc5, 0x01, 0xf0, 0xfc);
				C(0xa0, 0x00, 0x2c, 0x02, 0x20, 0x50, 0x05, 0x88, 0xd0, 0xf8, 0xf0, 0x00);
				delay(m(600)); something(true); delay(m(300)); something(true);
				break;
			default: something(false);
			}
	}
	C(0x4c, LO(0xe000 + list), HI(0xe000 + list));
	for (unsigned k = many_parts; k < 40; k++)				/* behind the last one: the first */
		memcpy(image + parts + 2 * k, (uint8_t[]){ LO(0xe000 + list), HI(0xe000 + list) }, 2);

	nmi = 0xe000 + at;
	C(0x48, 0x8a, 0x48, 0x98, 0x48, 0xe6, 0x01);
	if (m(3))
		sprites();
	for (unsigned k = m(4); k; k--)
		something(true);
	if (m(2)) {
		poke(0x2000, some_ctrl());
		C(0xa5, 0x01, 0x8d, 0x05, 0x20, 0xa9, LO(m(3) ? 0 : m(240)), 0x8d, 0x05, 0x20);		/* it scrolls */
	}
	C(0xa5, 0x02, 0xc5, 0x03, 0xf0, 0x06, 0x85, 0x03, 0xa9, 0x00, 0x85, 0x04, 0xe6, 0x04, 0xa5, 0x04, 0xc9, 0x06, 0x90, 0x18);
	C(0xa9, 0x00, 0x85, 0x04, 0xa2, 0xff, 0x9a, 0xa5, 0x02, 0x0a, 0xaa, 0xbd, LO(0xe002 + parts), HI(0xe002 + parts), 0x85, 0x05);
	C(0xbd, LO(0xe003 + parts), HI(0xe003 + parts), 0x85, 0x06, 0x6c, 0x05, 0x00);
	C(0x68, 0xa8, 0x68, 0xaa, 0x68, 0x40);
	irq = 0xe000 + at;
	C(0x48, 0x8a, 0x48, 0xe6, 0x07);
	if (m(8))
		C(0xad, 0x15, 0x40);
	answer();
	for (unsigned k = m(4); k; k--)
		something(true);
	C(0xa5, 0x07, 0x29, 0x1f, 0xd0, 0x09, 0xba, 0xbd, 0x03, 0x01, 0x09, 0x04, 0x9d, 0x03, 0x01);	/* now and then: no more of them */
	C(0x68, 0xaa, 0x68, 0x40);
	end = at;
	if (end > 0x1ff0)
		abort();
	memcpy(image + 0x1ffa, (uint8_t[]){ LO(nmi), HI(nmi), LO(0xe000 + again), HI(0xe000 + again), LO(irq), HI(irq) }, 6);

	for (uint32_t b = 0; b < prg; b += sizeof(image)) {
		uint8_t *p = file + 16 + b;

		at = 0;
		C(0xa9, LO(b >> 13), 0x45, 0x00, 0x85, 0x00);
		some_calculation();
		C(0x60);
		for (uint32_t i = at; i < 0x500; i++)
			image[i] = m(4) ? (uint8_t)roll(&maker) : 0;
		memcpy(p, image, sizeof(image));
	}
	for (uint32_t i = 0; i < chr; i++) {
		unsigned kind = i >> 4 & 7;			/* tiles by chance, empty ones, plain ones, one line of them */

		file[16 + prg + i] = kind < 3 ? (uint8_t)roll(&maker) : kind < 5 ? 0 : kind == 5 ? (i & 8 ? 0xff : 0) : kind == 6 ? 0xff : (i & 7) == 3 ? 0xff : 0;
	}
	return file;
}

/* ---------------------------------------------------------------- the games of this life */

typedef struct {
	char name[1000];
	struct retro_game_info info;
	uint8_t *state[STATES];
	size_t size;				/* of a state */
	uint8_t *battery;			/* as the player keeps it */
	size_t battery_size;
	uint32_t new;				/* the sum of its state when it was loaded the first time */
} game_t;
static game_t games[GAMES];
static unsigned many, here;			/* the one that is loaded */

static uint8_t *read_file(const char *name, size_t *size)
{
	FILE *f = fopen(name, "rb");
	uint8_t *p;

	if (!f) {
		perror(name);
		exit(2);
	}
	fseek(f, 0, SEEK_END);
	*size = (size_t)ftell(f);
	rewind(f);
	p = malloc(*size + 1);
	if (fread(p, 1, *size, f) != *size)
		exit(2);
	fclose(f);
	return p;
}
static void add_game(const char *what)
{
	game_t *g = &games[many++];
	char *state;
	static char names[GAMES][32];

	snprintf(g->name, sizeof(g->name), "%s", what);
	state = strchr(g->name, '=');
	for (unsigned i = 0; state && i < STATES; i++) {
		*state++ = 0;
		char *next = strchr(state, '=');

		if (next)
			*next = 0;
		g->state[i] = read_file(state, &g->size);
		state = next;
	}
	if (!strncmp(g->name, "made:", 5)) {
		g->info.data = make((unsigned)atoi(g->name + 5), &g->info.size);
		snprintf(names[many - 1], sizeof(names[0]), "%s.nes", g->name);
		g->info.path = names[many - 1];
	} else {
		g->info.data = read_file(g->name, &g->info.size);
		g->info.path = g->name;
	}
}

/* ---------------------------------------------------------------- what can happen */

static uint8_t *take_state(size_t *size)
{
	uint8_t *p;

	*size = retro_serialize_size();
	p = malloc(*size);
	if (!retro_serialize(p, *size)) {
		say("WRONG: no state");
		wrongs++;
	}
	return p;
}
static void say_state(const char *why)
{
	size_t n;
	uint8_t *p = take_state(&n);

	say("%s: state %zu %08x", why, n, sum(0, p, n));
	free(p);
}

static void pictures(unsigned n)
{
	unsigned how = below(8), sound = once_in(4) ? 0 : 2;	/* without sound: the core may give it all the same */

	for (unsigned i = 0; i < n; i++) {
		if (once_in(6))
			buttons[i & 1] = below(2) ? 1u << below(12) : roll(dice) & 0xfff & roll(dice);
		seen = sound | (how < 4 ? 1 : how == 4 ? 0 : how == 5 ? i & 1 : below(2));
		mute = once_in(50);
		memset(&got, 0, sizeof(got));
		retro_run();
		if (got.pictures != (mute || seen & 1)) {
			say("WRONG: %u pictures", got.pictures);
			wrongs++;
		}
		say("%ux%u %08x sound %u %08x", got.w, got.h, got.dots, got.n, got.sound);
		if (once_in(8))
			say_state("run");
	}
}

static void load_battery(void)
{
	game_t *g = &games[here];
	uint8_t *p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);

	if (!p || !n)
		return;
	if (g->battery && g->battery_size == n && !once_in(4))
		memcpy(p, g->battery, n);
	else if (once_in(2))
		for (size_t i = 0; i < n; i++)
			p[i] = (uint8_t)roll(dice);
}
static void keep_battery(void)
{
	game_t *g = &games[here];
	uint8_t *p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
	size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);

	if (!p || !n)
		return;
	free(g->battery);
	g->battery = malloc(n);
	g->battery_size = n;
	memcpy(g->battery, p, n);
}
static void push_the_button(void)
{
	size_t n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
	void *was = malloc(n + 1);

	if (n)
		memcpy(was, retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), n);
	retro_reset();
	if (n && memcmp(was, retro_get_memory_data(RETRO_MEMORY_SAVE_RAM), n)) {
		say("WRONG: the button has changed the battery memory");
		wrongs++;
	}
	free(was);
}
static void failed_load(void)
{
	static uint8_t junk[0x3000];
	struct retro_game_info info = { "x.nes", junk, sizeof(junk), NULL };

	memcpy(junk, "NES\x1a\x01\x01", 7);
	switch (below(5)) {
	case 0: info.size = 0; break;
	case 1: info.data = NULL; break;
	case 2: info.size = 1 + below(15); break;
	case 3: junk[0] = 'M'; break;
	default: junk[7] = 0x08, junk[8] = 0x0f;	/* a board that nobody has */
	}
	if (retro_load_game(once_in(8) ? NULL : &info)) {
		say("WRONG: loaded");
		wrongs++;
	}
}
static void load_game(unsigned n)
{
	struct retro_system_av_info av;
	size_t size;
	uint8_t *p;
	uint32_t now;

	for (unsigned tries = 1; !retro_load_game(&games[n].info); tries++) {
		say("cannot load %s", games[n].name);
		if (step || tries == many)		/* the first one may have a board that is not built here */
			exit(2);
		n = (n + 1) % many;
	}
	here = n;
	retro_get_system_av_info(&av);
	say("%s: %ux%u %.3f %.0f region %u battery %zu", games[n].name, av.geometry.base_width, av.geometry.base_height,
	    av.timing.fps, av.timing.sample_rate, retro_get_region(), retro_get_memory_size(RETRO_MEMORY_SAVE_RAM));
	p = take_state(&size);
	now = sum(1, p, size);
	if (games[n].new && games[n].new != now) {
		say("WRONG: it does not begin as the first time");
		wrongs++;
	}
	games[n].new = now;
	free(p);
	if (!once_in(4))
		load_battery();
}
static void change_game(unsigned n)
{
	if (once_in(2))
		retro_unload_game();
	while (once_in(4))
		failed_load();
	if (once_in(8)) {
		retro_deinit();
		retro_init();
	}
	load_game(n);
}
static int load_state(const uint8_t *p, size_t n)
{
	int ok = retro_unserialize(p, n);

	say("state %s", ok ? "loaded" : "refused");
	return ok;
}
/* one that has to be refused, and change nothing */
static void refused(const uint8_t *p, size_t n)
{
	uint8_t *q = malloc(n);
	size_t len = n, m;

	memcpy(q, p, n);
	switch (below(5)) {
	case 0: len = below((unsigned)n); break;
	case 1: m = below(128); q[m >> 3] ^= 1u << (m & 7); break;	/* the head */
	case 2: len = below(17); break;
	case 3:						/* of another game */
		for (unsigned i = 0; i < many; i++)
			if (i != here && games[i].state[0]) {
				free(q);
				q = malloc(games[i].size);
				memcpy(q, games[i].state[0], len = games[i].size);
				break;
			}
		if (len == n && !memcmp(q, p, 16))
			len = 0;
		break;
	default:					/* a clock that is hours away */
		q[HEAD + offsetof(nes_t, clk) + 3] ^= 0x40;
	}
	if (retro_unserialize(q, len)) {
		say("WRONG: not refused");
		wrongs++;
	}
	free(q);
}
/* bytes of chance where the chips are, or anywhere.  If it is taken, whatever happens then: behind it all has to be
 * forgotten */
static void spoiled(const uint8_t *p, size_t n)
{
	uint8_t *q = malloc(n);

	memcpy(q, p, n);
	for (unsigned i = 1 + below(once_in(3) ? 400 : 12); i; i--) {
		size_t a = once_in(3) ? below((unsigned)n - HEAD) :
			offsetof(nes_t, cpu) + below(sizeof(nes_t) - offsetof(nes_t, cpu));

		q[HEAD + a] = (uint8_t)roll(dice);
	}
	if (load_state(q, n))
		pictures(1 + below(4));
	free(q);
}

static void detour(void)
{
	size_t n, m;
	uint8_t *p = take_state(&n), *q;
	unsigned old = here, what = below(getenv("CALM") ? 10 : 12);
	unsigned had[2] = { buttons[0], buttons[1] };

	say("detour %u", what);
	switch (what) {
	case 0: break;
	case 1: load_state(p, n); break;
	case 2: refused(p, n); break;
	case 3: load_state(p, n); refused(p, n); break;
	case 4: pictures(1 + below(6)); break;
	case 5:
		push_the_button();
		pictures(below(6));
		break;
	case 6:
		change_game(here);
		pictures(below(6));
		break;
	case 7:
		change_game(below(many));
		pictures(below(6));
		if (once_in(2))
			push_the_button();
		change_game(old);
		pictures(below(2));
		break;
	case 8:						/* a state of another moment */
		m = below(STATES);
		if (games[here].state[m])
			load_state(games[here].state[m], games[here].size);
		pictures(below(4));
		break;
	case 9:
		load_battery();
		push_the_button();
		break;
	default: spoiled(p, n);
	}
	if (!load_state(p, n)) {
		say("WRONG: its own state is refused");
		wrongs++;
	}
	q = take_state(&m);
	if (m != n || memcmp(p, q, n)) {
		size_t i = 0;

		while (i < n && p[i] == q[i])
			i++;
		say("WRONG: the state is another one, from byte %zx on", i);
		wrongs++;
	}
	free(p);
	free(q);
	buttons[0] = had[0];
	buttons[1] = had[1];
}

static void one_step(void)
{
	game_t *g = &games[here];
	unsigned what = below(16), i;
	uint8_t *p;
	size_t n;

	if (what < 6) {
		pictures(1 + below(once_in(4) ? 60 : 8));
	} else if (what < 9) {
		i = below(STATES);
		free(g->state[i]);
		g->state[i] = take_state(&g->size);
		say("save %u: %08x", i, sum(0, g->state[i], g->size));
	} else if (what < 12) {
		for (i = below(STATES); i < STATES && !g->state[i]; i++)
			;
		if (i < STATES)
			load_state(g->state[i], g->size);
		pictures(below(3));
	} else if (what == 12) {
		say("reset");
		push_the_button();
		pictures(below(3));
	} else if (what < 15) {
		keep_battery();
		change_game(below(many));
		if (once_in(2))
			for (i = 0; i < STATES; i++)
				if (games[here].state[i]) {
					load_state(games[here].state[i], games[here].size);
					break;
				}
		pictures(below(3));
	} else {
		p = retro_get_memory_data(RETRO_MEMORY_SAVE_RAM);
		n = retro_get_memory_size(RETRO_MEMORY_SAVE_RAM);
		if (p && n)
			for (i = below(200); i; i--) {
				uint32_t v = roll(dice);

				p[v % n] = (uint8_t)(v >> 24);
			}
		pictures(below(3));
	}
}

int main(int count, char **word)
{
	uint64_t seed;
	unsigned steps, dump = ~0u;
	const char *d = getenv("DUMP");
	size_t n;

	if (count == 4 && !strcmp(word[1], "save")) {
		uint8_t *p = make((unsigned)atoi(word[2]), &n);
		FILE *f = fopen(word[3], "wb");

		if (!f || fwrite(p, 1, n, f) != n || fclose(f))
			return 2;
		return 0;
	}
	if (count < 3 || count - 3 > GAMES) {
		fprintf(stderr, "life SEED STEPS [GAME[=STATE]...]: see the top of life.c\n");
		return 2;
	}
	seed = strtoull(word[1], NULL, 0);
	steps = (unsigned)atoi(word[2]);
	if (d)
		dump = (unsigned)atoi(d);
	for (int i = 3; i < count; i++)
		add_game(word[i]);
	for (unsigned i = 0; count == 3 && i < 5; i++) {
		char name[32];

		snprintf(name, sizeof(name), "made:%u", (unsigned)(seed % 100000 * 5 + i));
		add_game(name);
	}
	retro_set_environment(environment);
	retro_set_video_refresh(video);
	retro_set_audio_sample(audio1);
	retro_set_audio_sample_batch(audio);
	retro_set_input_poll(poll);
	retro_set_input_state(pressed);
	retro_init();
	dice = &life;
	life.s = seed;
	load_game(below(many));
	for (step = 1; step <= steps; step++) {
		life.s = (seed << 20 ^ step) * 0x2545f4914f6cdd1du;
		aside.s = ~life.s;
		one_step();
		if (!(roll(&aside) % 2) && !getenv("NODETOUR")) {
			mark = "~ ";
			dice = &aside;
			detour();
			mark = "";
			dice = &life;
		}
		say_state("step");
		if (step == dump) {
			uint8_t *p = take_state(&n);
			FILE *f = fopen(strchr(d, ',') + 1, "wb");

			if (!f || fwrite(p, 1, n, f) != n || fclose(f))
				return 2;
		}
	}
	retro_unload_game();
	retro_deinit();
	fflush(stdout);
	return wrongs != 0;
}
