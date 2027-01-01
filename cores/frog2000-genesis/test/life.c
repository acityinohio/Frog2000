/* SPDX-License-Identifier: MIT
 *
 * life.c: a long random life of the whole core in one process, through the interface that the player uses.
 *
 * Written from: the head of md.h, libretro.h (MIT), and for the programs below facts/ (vdp.md, machine.md, sms.md,
 * cartridges.md) and the manuals of the 68000 and the Z80.  No source of an emulator was read for it.
 *
 * The fast parts keep much outside of the block md: tables made from the video memory, the map of the cartridge, what
 * the 68000 waits for, what the last picture showed.  All of it has to be made anew whenever md changes from outside.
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
 * The programs made:N are made up here, each from its number.  Each one goes through a list of orders (registers,
 * tiles, colours, DMA, waiting in many ways, bank registers, battery memory, a program for the Z80), again and again;
 * what it does depends on the pad and on a number in its memory that changes with everything.
 */
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "md.h"

#define GAMES 64
#define STATES 4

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
static int anew;				/* a state was just loaded, or would have been without NODETOUR */
static int hidden;				/* the last picture was */

/* Has the picture chip begun the next picture already, when a picture is over?  So it is if a DMA lasts from the
 * bottom over the top.  The lines that are drawn then are not in a state, and nobody draws them while the picture is
 * hidden: the next one shows something older there, once */
static int begun(void)
{
	const vdp_t *v = &md.vdp;

	return cart.machine == GENESIS &&
	       (v->line + 1 < v->lines || (v->line < v->lines && v->next != v->line_at + MCLK_LINE));
}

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

/* ---------------------------------------------------------------- programs for the Genesis, made up */

static uint8_t *file;				/* the one that is being made */
static uint32_t at, file_size;
static dice_t maker;

static void b1(unsigned v) { file[at++ % file_size] = (uint8_t)v; }
static void w1(unsigned v) { b1(v >> 8 & 0xff); b1(v & 0xff); }
static void l1(uint32_t v) { w1(v >> 16); w1(v & 0xffff); }
static void words(unsigned n, ...)
{
	va_list a;

	va_start(a, n);
	while (n--)
		w1(va_arg(a, unsigned));
	va_end(a);
}
#define W(...) words(sizeof((unsigned[]){ __VA_ARGS__ }) / sizeof(unsigned), __VA_ARGS__)
static void text(uint32_t a, const char *t) { memcpy(file + a, t, strlen(t)); }

enum { R_WORD, R_LONG, R_BYTE, R_CONTROL, R_CONTROL2, R_FILL, R_COPY, R_COPY_LONG, R_RAM, R_RAM_BYTES, R_RAM_LONG,
	R_SR, R_VBLANK, R_VBLANK_LOOK, R_STOP, R_LINE, R_PADS, R_MIX, R_SCROLL, R_SUM, R_PORT, R_CALL, R_WAIT_Z80,
	R_TIMER, R_WRAP, ROUTINES };
static uint32_t routine[ROUTINES];

static void order(unsigned r) { l1(routine[r]); }
static void word_to(uint32_t a, unsigned v) { order(R_WORD); l1(a); w1(v); }
static void byte_to(uint32_t a, unsigned v) { order(R_BYTE); l1(a); w1(v); }
static void control(uint32_t v) { order(R_CONTROL); l1(v); }
static void reg(unsigned r, unsigned v) { word_to(0xc00004, 0x8000 | r << 8 | v); }
enum { VRAM = 0x40000000, CRAM = (int)0xc0000000, VSRAM = 0x40000010, DMA = 0x80 };
static uint32_t place(uint32_t kind, unsigned a) { return kind | (uint32_t)(a & 0x3fff) << 16 | a >> 14; }

/* DMA from the cartridge or the work memory, a fill or a copy */
static void dma(uint32_t from, uint32_t to, unsigned n)
{
	reg(1, 0x74);
	reg(19, n & 0xff);
	reg(20, n >> 8);
	reg(21, from >> 1 & 0xff);
	reg(22, from >> 9 & 0xff);
	reg(23, from >> 17 & 0x7f);
	control(to | DMA);
}
static uint32_t data_at;			/* random words and tiles in the cartridge */
#define SOMEWHERE (data_at + (roll(&maker) % 0x6000u & ~1u))
/* at most one of these in a call or a sum: C does not say who is asked first, and two compilers would make two
 * programs */
static unsigned m_below(unsigned n) { return roll(&maker) % n; }

static void some_graphics(void)
{
	unsigned a = m_below(0x10000) & ~1u, n = 1 + m_below(m_below(4) ? 64 : 700), i;
	uint32_t from = SOMEWHERE;

	switch (m_below(12)) {
	case 0: case 1:					/* words behind each other */
		control(place(VRAM, a));
		order(m_below(2) ? R_COPY : R_COPY_LONG); w1(n - 1); l1(from);
		break;
	case 2:						/* a pattern in steps */
		control(place(VRAM, a));
		order(R_FILL); w1(n - 1); w1(m_below(0x10000)); w1(m_below(3));
		break;
	case 3:						/* colours */
		control(place(CRAM, m_below(64) * 2));
		order(R_COPY); w1(m_below(16)); l1(SOMEWHERE);
		break;
	case 4:
		control(place(VSRAM, m_below(40) * 2));
		order(R_COPY); w1(m_below(8)); l1(SOMEWHERE);
		break;
	case 5: case 6:
		dma(from, place(VRAM, a), n);
		break;
	case 7:						/* from the work memory, which changes */
		i = m_below(6);
		dma(0xff0000 + (from & 0x7fff), place(i < 4 ? VRAM : i < 5 ? CRAM : VSRAM, a & 0x7e), 1 + n % 40);
		break;
	case 8:						/* fill */
		reg(15, 1 + m_below(2));
		dma(0, place(VRAM, a), n);
		file[at - 9] = 0x80;			/* register 23 of that one: see dma() */
		word_to(0xc00000, m_below(0x10000));
		reg(15, 2);
		break;
	case 9:						/* copy inside the video memory */
		reg(15, 1);
		reg(19, n & 0xff); reg(20, n >> 8); reg(21, m_below(256)); reg(22, m_below(256)); reg(23, 0xc0);
		control(0xc0 | place(0, a));
		reg(15, 2);
		break;
	case 10:					/* sprites */
		control(place(VRAM, 0xf000 + 8 * m_below(80)));
		order(R_COPY); w1(4 * (1 + m_below(8)) - 1); l1(SOMEWHERE);
		break;
	default:					/* lines and cells that scroll */
		control(place(VRAM, 0xfc00 + 4 * m_below(224)));
		order(R_FILL); w1(m_below(80)); w1(m_below(64)); w1(m_below(5));
	}
}
static void some_register(void)
{
	static const uint8_t r[] = { 0, 1, 1, 2, 3, 4, 5, 7, 10, 11, 11, 12, 12, 13, 16, 16, 17, 18, 19, 19, 20 };
	static const uint8_t v[][4] = {
		{ 0x04, 0x14, 0x14, 0x06 }, { 0x74, 0x74, 0x64, 0x34 }, { 0x30, 0x30, 0x28, 0x38 },
		{ 0x28, 0x3c, 0x30, 0x00 }, { 0x07, 0x07, 0x06, 0x01 }, { 0x78, 0x78, 0x70, 0x7c }, { 0 },
		{ 0x00, 0x11, 0x2f, 0x3e }, { 0 }, { 0 }, { 0xff, 0x07, 0x00, 0x1f }, { 0x00, 0x02, 0x03, 0x04 },
		{ 0x81, 0x81, 0x00, 0x89 }, { 0x3f, 0x3f, 0x3c, 0x2f }, { 0 }, { 0 }, { 0x01, 0x11, 0x00, 0x03 },
		{ 0x00, 0x8a, 0x05, 0x14 }, { 0x00, 0x04, 0x85, 0x92 }, { 0x01, 0x05, 0x28, 0xc8 }, { 0 } };
	unsigned i = r[m_below(sizeof(r))];

	reg(i, v[i][m_below(4)]);
}

/* ---- for its Z80: bytes that the 68000 copies to its memory */
static uint32_t z80_at[6];
static unsigned z80_size[6];

static void bytes(unsigned n, const uint8_t *p) { while (n--) b1(*p++); }
#define B(...) bytes(sizeof((uint8_t[]){ __VA_ARGS__ }), (uint8_t[]){ __VA_ARGS__ })

static void z80_programs(void)
{
	for (unsigned k = 0; k < 6; k++) {
		z80_at[k] = at;
		/* 0000: DI; LD SP,1F00; IM 1; EI or DI; JP 0080 */
		B(0xf3, 0x31, 0x00, 0x1f, 0xed, 0x56, k == 0 || k == 4 ? 0xf3 : 0xfb, 0xc3, 0x80, 0x00);
		while (at < z80_at[k] + 0x38)
			b1(0);
		/* 0038, the picture interrupt: counts at 1F01, a tone of the PSG from it over the other bus */
		B(0xf5, 0x3a, 0x01, 0x1f, 0x3c, 0x32, 0x01, 0x1f, 0xe6, 0x0f, 0xf6, 0x80 | m_below(8) << 4, 0x32,
		  0x11, 0x7f);
		if (k == 3)	/* and starts a DMA of its own: 40 and 80 to the control port, each in both halves */
			B(0x3e, 0x40, 0x32, 0x04, 0x7f, 0x3e, 0x80, 0x32, 0x04, 0x7f);
		B(0xf1, 0xfb, 0xc9);
		while (at < z80_at[k] + 0x80)
			b1(0);
		if (k == 0 || k == 1) {
			/* LD HL,0100; loop: LD A,(HL); OR A; JR Z,-7; LD (4000),A; INC L; LD A,(HL); LD (4001),A; INC L;
			 * busy: LD A,(4000); RLCA; JR C,-6; LD B,n; DJNZ -2; JR loop */
			B(0x21, 0x00, 0x01, 0x7e, 0xb7, 0x28, 0xf9, 0x32, 0x00, 0x40, 0x2c, 0x7e, 0x32, 0x01, 0x40,
			  0x2c, 0x3a, 0x00, 0x40, 0x07, 0x38, 0xfa, 0x06, 1 + m_below(200), 0x10, 0xfe, 0x18, 0xe7);
			while (at < z80_at[k] + 0x100)
				b1(0);
			for (unsigned i = 0; i < 120; i++) {
				static const uint8_t r[] = { 0x28, 0x28, 0x30, 0x40, 0x50, 0x60, 0x70, 0x80, 0xa0,
					0xa4, 0xb0, 0xb4, 0x22, 0x27, 0x24, 0x25, 0x26, 0x90 };
				unsigned x = r[m_below(sizeof(r))], w;

				b1(x < 0x30 ? x : x + m_below(16));
				w = m_below(256);
				b1(x == 0x28 ? (w & 0xc0 ? 0xf0 : 0) | w % 3 : x == 0x27 ? w & 63 : x == 0x40 ? w % 40 :
				   x == 0xb4 ? 0xc0 | w : w);
			}
			b1(0); b1(0);
		} else if (k == 2) {
			/* samples through the window.  LD A,2B; LD (4000),A; LD A,80; LD (4001),A; LD A,2A; LD (4000),A;
			 * next: LD HL,6000; LD A,(1F10); nine times LD (HL),A; RRCA; then LD HL,8000; LD DE,(1F12);
			 * loop: LD A,(HL); LD (4001),A; INC HL; LD B,n; DJNZ -2; DEC DE; LD A,D; OR E; JR NZ,loop;
			 * JP next */
			B(0x3e, 0x2b, 0x32, 0x00, 0x40, 0x3e, 0x80, 0x32, 0x01, 0x40, 0x3e, 0x2a, 0x32, 0x00, 0x40);
			B(0x21, 0x00, 0x60, 0x3a, 0x10, 0x1f);
			for (unsigned i = 0; i < 9; i++)
				B(0x77, 0x0f);
			B(0x21, 0x00, 0x80, 0xed, 0x5b, 0x12, 0x1f);
			B(0x7e, 0x32, 0x01, 0x40, 0x23, 0x06, 1 + m_below(40), 0x10, 0xfe, 0x1b, 0x7a, 0xb3, 0x20,
			  0xf2, 0xc3, 0x8f, 0x00);
		} else if (k == 3) {
			/* HALT, or the same DMA at any time; LD B,n; DJNZ -2; LD A,(7F08) (the V counter);
			 * LD (1F02),A; JP 0080 */
			if (m_below(2))
				B(0x76);
			else
				B(0x3e, 0x40, 0x32, 0x04, 0x7f, 0x3e, 0x80, 0x32, 0x04, 0x7f);
			B(0x06, 1 + m_below(250), 0x10, 0xfe, 0x3a, 0x08, 0x7f, 0x32, 0x02, 0x1f, 0xc3, 0x80, 0x00);
		} else {
			/* LD HL,(1F04); LD A,(HL); ADD A,L; LD L,A; LD (1F04),HL; RES 7,H; LD DE,1000; LD BC,n; LDIR;
			 * JR -22, and for 5 bytes of chance behind it */
			B(0x2a, 0x04, 0x1f, 0x7e, 0x85, 0x6f, 0x22, 0x04, 0x1f, 0xcb, 0xbc, 0x11, 0x00, 0x10, 0x01,
			  m_below(256), 0x00, 0xed, 0xb0, 0x18, 0xeb);
			if (k == 5)
				at -= 2;
			for (unsigned i = 0; i < 64; i++)
				b1(m_below(256));
		}
		z80_size[k] = at - z80_at[k];
		at += at & 1;
	}
}
static unsigned some_z80(void)
{
	const unsigned k = m_below(9);

	return k < 6 ? k : 3;			/* the one that does DMA: what it leaves behind is rare */
}
static void start_z80(unsigned k)
{
	word_to(0xa11100, 0x100);
	word_to(0xa11200, 0x100);
	order(R_RAM_BYTES); w1(z80_size[k] - 1); l1(z80_at[k]); l1(0xa00000);
	byte_to(0xa01f10, m_below(8)); byte_to(0xa01f11, 0);
	byte_to(0xa01f12, m_below(256)); byte_to(0xa01f13, 1 + m_below(3));
	word_to(0xa11200, 0);
	order(R_MIX);
	word_to(0xa11100, 0);
	word_to(0xa11200, 0x100);
}

enum { PLAIN_ONE, BATTERY, SWITCHED, MANY_BANKS, TWO_IN_ONE, SERIAL };

static uint8_t *make_genesis(unsigned number, size_t *size)
{
	unsigned kind = number % 7 == 6 ? PLAIN_ONE : number % 7;
	uint32_t again, list, patch, vint, hint, code, body, wrap = 0;

	file_size = kind == MANY_BANKS ? 0x480000 : kind == TWO_IN_ONE ? 0x280000 :
		    kind == SWITCHED ? 0x210000 : 0x40000;
	if (kind == MANY_BANKS && number & 8)
		file_size = 0x180000;
	*size = file_size;
	file = malloc(file_size);
	for (uint32_t i = 0; i < file_size; i += 4) {
		uint32_t v = roll(&maker);

		memcpy(file + i, &v, 4);
	}
	memset(file, 0, 0x200);
	text(0x100, kind == MANY_BANKS ? "SEGA SSF        " : "SEGA MEGA DRIVE ");
	text(0x110, "(C)LIFE 1994.JAN");
	memset(file + 0x120, ' ', 0x60);
	text(0x120, kind == TWO_IN_ONE ? "SONIC & KNUCKLES" : "A LIFE OF CHANCE");
	text(0x180, kind == SERIAL ? "GM T-81326 -00" : "GM T-00000 -00");
	text(0x190, number & 1 ? "J6              " : "J               ");
	memset(file + 0x1c8, ' ', 0x38);
	text(0x1f0, number % 5 == 3 ? "E" : number % 5 == 4 ? "J" : "JUE");
	at = 0x1a4;
	l1(file_size - 1);
	if (kind == BATTERY || kind == SWITCHED || kind == TWO_IN_ONE) {
		at = kind == TWO_IN_ONE ? 0x2001b0 : 0x1b0;
		w1(0x5241);
		w1(number & 8 ? 0xe020 : 0xf820);
		l1(number & 8 ? 0x200000 : 0x200001);
		l1(number & 8 ? 0x200fff : 0x203fff);
	}

	/* each program lies elsewhere, so what somebody remembers of an address is wrong in the next one */
	at = 0x200 + 2 * m_below(0x400);
	again = at;
	W(0x46fc, 0x2700, 0x4ff9, 0x00ff, 0xff00, 0x4bf9, 0x00c0, 0x0004, 0x4df9, 0x00c0, 0x0000);
	W(0x33fc, 0x0100, 0x00a1, 0x1100, 0x33fc, 0x0100, 0x00a1, 0x1200, 0x41f9);
	patch = at;
	l1(0);
	W(0x2458, 0x4e92, 0x60fa);			/* MOVEA.L (A0)+,A2; JSR (A2); BRA */
	vint = at;
	W(0x5278, 0x8000, 0x4e73);			/* counts at FF8000 */
	hint = at;					/* changes the number of chance, and a colour with it */
	W(0x3f00, 0x3038, 0x8002, 0x0640, m_below(0x10000), 0x31c0, 0x8002);
	W(0x2abc, 0xc000 | 2 * m_below(64), 0, 0x3c80, 0x301f, 0x4e73);
	for (unsigned r = 0; r < ROUTINES; r++) {
		for (unsigned i = m_below(20); i; i--)	/* nobody comes here */
			w1(0x4e71);
		routine[r] = at;
		switch (r) {
		case R_WORD: W(0x2258, 0x3298); break;
		case R_LONG: W(0x2258, 0x2298); break;
		case R_BYTE: W(0x2258, 0x3018, 0x1280); break;
		case R_CONTROL: W(0x2a98); break;
		case R_CONTROL2: W(0x3a98, 0x3a98); break;
		case R_FILL: W(0x3e18, 0x3018, 0x3218, 0x3c80, 0xd041, 0x51cf, 0xfffa); break;
		case R_COPY: W(0x3e18, 0x2258, 0x3c99, 0x51cf, 0xfffc); break;
		case R_COPY_LONG: W(0x3e18, 0x2258, 0xe24f, 0x2c99, 0x51cf, 0xfffc); break;
		case R_RAM: W(0x3e18, 0x2258, 0x2658, 0x36d9, 0x51cf, 0xfffc); break;
		case R_RAM_BYTES: W(0x3e18, 0x2258, 0x2658, 0x16d9, 0x51cf, 0xfffc); break;
		case R_RAM_LONG: W(0x3e18, 0x2258, 0x2658, 0x26d9, 0x51cf, 0xfffc); break;
		case R_SR: W(0x46d8); break;
		case R_VBLANK:				/* until the interrupt has counted */
			W(0x4a55, 0x3abc, 0x8174, 0x46fc, 0x2000, 0x3038, 0x8000, 0xb078, 0x8000, 0x67fa);
			break;
		case R_VBLANK_LOOK:			/* until the status says so: first not, then so */
			W(0x4a55, 0x3abc, 0x8154, 0x3015, 0x0800, 0x0003, 0x66f8, 0x3015, 0x0800, 0x0003, 0x67f8);
			break;
		case R_STOP: W(0x4a55, 0x3abc, 0x8174, 0x4e72, 0x2000); break;
		case R_LINE: W(0x3018, 0xb02e, 0x0008, 0x62fa); break;
		case R_PADS:				/* also the pad changes the number of chance */
			W(0x33fc, 0x0040, 0x00a1, 0x0008, 0x33fc, 0x0000, 0x00a1, 0x0002, 0x3039, 0x00a1, 0x0002);
			W(0x33fc, 0x0040, 0x00a1, 0x0002, 0x3239, 0x00a1, 0x0002, 0xd041, 0xd178, 0x8002);
			break;
		case R_MIX: W(0x3038, 0x8002, 0xc0fc, 0x6255, 0x0640, 0x3619, 0x31c0, 0x8002); break;
		case R_SCROLL: W(0x2a98, 0x3cb8, 0x8002); break;
		case R_SUM: W(0x3e18, 0x2258, 0x4240, 0xd059, 0x51cf, 0xfffc, 0xd178, 0x8002); break;
		case R_PORT: W(0x2a98, 0x3016, 0xd178, 0x8002); break;
		case R_CALL: W(0x4eb9, 0x00ff, 0x9000); break;
		case R_WAIT_Z80:			/* until its counter has changed, but no longer than 400 rounds */
			W(0x323c, 0x0190, 0x1039, 0x00a0, 0x1f01, 0xb039, 0x00a0, 0x1f01, 0x56c9, 0xfff8);
			break;
		case R_TIMER:				/* until the FM chip is not busy */
			W(0x1039, 0x00a0, 0x4000, 0x6bf8);
			break;
		case R_WRAP: W(0x41f9); wrap = at; l1(0); break;
		}
		w1(0x4e75);
	}
	at += 0x10;
	z80_programs();
	data_at = at + (at & 1);
	for (uint32_t i = 0; i < 0x400; i++)		/* a few plain tiles among those of chance */
		if (i % 32 < 8)
			memset(file + data_at + 32 * i, (i & 15) * 0x11, 32);
	at = code = data_at + 0x8000;
	/* a program for the work memory, which is changed there later: MOVEQ #7,D0; ADD D0,(8002); SUBQ #1,D0; BNE -8;
	 * RTS */
	W(0x7007, 0xd178, 0x8002, 0x5340, 0x66f8, 0x4e75);
	list = at;
	for (unsigned i = 0; i < 24; i++) {
		static const uint8_t first[24] = { 0x04, 0x34, 0x30, 0x28, 0x07, 0x78, 0, 0, 0, 0, 0x3f, 0, 0x81,
			0x3f, 0, 2, 1 };

		reg(i, first[i]);
	}
	control(VRAM);
	order(R_COPY); w1(0x2fff); l1(data_at);
	control(place(VRAM, 0xc000));
	order(R_COPY); w1(0x1fff); l1(data_at + 0x1000);
	control((uint32_t)CRAM);
	order(R_COPY); w1(63); l1(SOMEWHERE);
	order(R_RAM); w1(5); l1(code); l1(0xff9000);
	order(R_CALL);
	start_z80(some_z80());
	body = at;
	at = wrap;
	l1(body);
	at = patch;
	l1(list);
	at = 0;
	l1(0xffff00);
	for (unsigned i = 1; i < 64; i++)
		l1(i == 28 ? hint : i == 30 ? vint : again);
	at = body;
	for (unsigned n = 40 + m_below(160); n; n--) {
		unsigned what = m_below(40), x = m_below(32), y = m_below(0x800);

		if (what < 8)
			some_graphics();
		else if (what < 12)
			some_register();
		else if (what < 16)
			order(R_VBLANK);
		else if (what < 18)
			order(R_VBLANK_LOOK);
		else if (what < 20)
			order(R_STOP);
		else if (what < 22)
			order(R_PADS);
		else if (what == 22) {
			order(R_LINE); w1(m_below(224));
		} else if (what == 23) {
			order(R_SR); w1(x < 20 ? 0x2000 : 0x2000 + 0x100 * (x % 8));
		} else if (what == 24) {
			order(R_SCROLL); l1(place(x & 1 ? VSRAM : VRAM, (x & 2) + (x & 4 ? 0xfc00 : 0)));
		} else if (what == 25) {
			order(R_PORT); l1(roll(&maker) & 0x3fff00ff);
		} else if (what == 26) {
			order(R_SUM); w1(m_below(300)); l1(m_below(2) ? SOMEWHERE : 0xff0000 + 2 * m_below(0x4000));
		} else if (what == 27) {
			order(R_RAM); w1(m_below(300)); l1(SOMEWHERE); l1(0xff0000 + 2 * m_below(0x3000));
		} else if (what == 28) {
			order(R_RAM_LONG); w1(m_below(300)); l1(0xff0000 + 2 * m_below(0x3000));
			l1(0xff0000 + 2 * m_below(0x3000));
		} else if (what == 29) {		/* another number of rounds, or another program */
			word_to(0xff9000, 0x7000 | (1 + m_below(100)));
			if (m_below(2))
				word_to(0xff9002, m_below(2) ? 0x9178 : 0xb178);
			order(R_CALL);
		} else if (what == 30) {
			start_z80(some_z80());
		} else if (what == 31) {
			word_to(0xa11100, 0x100);
			byte_to(0xa04000 + x % 4, m_below(256));
			order(R_TIMER);
			word_to(0xa11100, m_below(4) ? 0 : 0x100);
		} else if (what == 32) {
			byte_to(0xc00011, 0x80 | m_below(128));
		} else if (what == 33) {
			order(R_WAIT_Z80);
		} else if (what == 34) {
			order(R_MIX);
			order(R_CALL);
		} else if (what == 35) {
			order(R_CONTROL2); l1(place(VRAM, m_below(0x10000)));
			word_to(0xc00000, m_below(0x10000));
		} else if (kind == BATTERY) {
			if (x & 1)
				byte_to(0x200001 + 2 * y, m_below(256));
			else {
				order(R_SUM); w1(m_below(300)); l1(0x200000 + 2 * m_below(0x800));
			}
		} else if (kind == SWITCHED) {
			byte_to(0xa130f1, x % 4);
			byte_to(0x200001 + 2 * y, m_below(256));
			order(R_SUM); w1(m_below(300)); l1(0x200000 + 2 * m_below(0x800));
		} else if (kind == MANY_BANKS || kind == TWO_IN_ONE) {
			unsigned r = m_below(8);

			byte_to(0xa130f1 + 2 * r, r ? m_below(12) : m_below(2));
			order(R_SUM); w1(m_below(300)); l1((0x80000 * (x % 8)) | SOMEWHERE);
			if (m_below(2))
				dma((0x80000 * r) | SOMEWHERE, place(VRAM, 2 * y + 0x800 * x), 1 + y % 200);
		} else if (kind == SERIAL) {
			for (unsigned i = 3 + m_below(20); i; i--)
				byte_to(0x200001, m_below(4));
			order(R_SUM); w1(0); l1(0x200000);
		} else
			order(R_MIX);
		if (at > 0x3f000)
			break;
	}
	order(R_VBLANK);
	order(R_WRAP);
	return file;
}

/* ---------------------------------------------------------------- programs for the small machines, made up */

enum { S_OUT, S_CONTROL, S_POKE, S_OTIR, S_LDIR, S_HALT, S_LOOK, S_COUNT, S_LINE, S_PADS, S_SUM, S_SCROLL, S_MIX,
	S_FILL, S_OUTI, S_WRAP };

static void s_poke(unsigned a, unsigned v) { B(S_POKE, a & 0xff, a >> 8 & 0xff, v); }
static void s_control(unsigned lo, unsigned hi) { B(S_CONTROL, lo, hi); }

static uint8_t *make_small(unsigned number, size_t *size, int gear)
{
	static const uint8_t first[11] = { 0x06, 0xe0, 0xff, 0xff, 0xff, 0xff, 0xfb, 0x00, 0x00, 0x00, 0xff };
	enum { WITHOUT, WITH_SEGA, WITH_MEMORY, FROM_CODEMASTERS, KOREA, MIRRORS, BOARDS };
	unsigned kind = number % BOARDS;
	uint32_t body, stop = 0;

	file_size = kind == WITHOUT ? 0x8000 : 0x20000;
	*size = file_size;
	file = malloc(file_size);
	for (uint32_t i = 0; i < file_size; i += 4) {
		uint32_t v = roll(&maker) & (i & 64 ? 0xffffffff : 0x0f0f0f0f);

		memcpy(file + i, &v, 4);
	}
	memset(file, 0, 0x400);
	/* nobody shall take chance for a write to a register of the cartridge */
	for (uint32_t i = 0; i < file_size; i++)
		if (file[i] == 0x32 || file[i] == 0xfc)
			file[i] = 0;
	at = 0x38;					/* counts at C000, scrolls a bit */
	B(0xf5, 0xdb, 0xbf, 0xe5, 0x21, 0x00, 0xc0, 0x34, 0x21, 0x02, 0xc0, 0x7e, 0xc6, 0x0d, 0x77, 0xe1, 0xf1,
	  0xfb, 0xc9);
	at = 0x66;
	B(0xe5, 0x21, 0x04, 0xc0, 0x34, 0xe1, 0xed, 0x45);
	at = 0;
	B(0xf3, 0xed, 0x56, 0x31, 0xf0, 0xdf, 0x11, 0x00, 0x04, 0xc3, 0x80, 0x00);
	at = 0x80;
	B(0x1a, 0x13, 0xe6, 0x0f, 0x87, 0x6f, 0x26, 0x03, 0x7e, 0x23, 0x66, 0x6f, 0xe9);
	at = 0xa0;
	for (unsigned r = 0; r < 16; r++) {
		at += m_below(12);
		file[0x300 + 2 * r] = (uint8_t)at;
		file[0x301 + 2 * r] = (uint8_t)(at >> 8);
		switch (r) {
		case S_OUT: B(0x1a, 0x13, 0x4f, 0x1a, 0x13, 0xed, 0x79); break;
		case S_CONTROL: B(0xf3, 0x1a, 0x13, 0xd3, 0xbf, 0x1a, 0x13, 0xd3, 0xbf, 0xfb); break;
		case S_POKE: B(0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0x1a, 0x13, 0x77); break;
		case S_OTIR: B(0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0x1a, 0x13, 0x47, 0x0e, 0xbe, 0xed, 0xb3); break;
		case S_LDIR:	/* where to, where from, how many */
			B(0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0xe5, 0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0x1a, 0x13,
			  0x4f, 0x1a, 0x13, 0x47, 0xe3, 0xeb, 0xe3, 0xed, 0xb0, 0xd1);
			break;
		case S_HALT: B(0xf3, 0xdb, 0xbf, 0x3e, 0xe0, 0xd3, 0xbf, 0x3e, 0x81, 0xd3, 0xbf, 0xfb, 0x76); break;
		case S_LOOK: B(0xf3, 0xdb, 0xbf, 0x07, 0x30, 0xfb, 0xfb); break;
		case S_COUNT:
			B(0xf3, 0xdb, 0xbf, 0x3e, 0xe0, 0xd3, 0xbf, 0x3e, 0x81, 0xd3, 0xbf, 0xfb, 0x3a, 0x00, 0xc0,
			  0x47, 0x3a, 0x00, 0xc0, 0xb8, 0x28, 0xfa);
			break;
		case S_LINE: B(0x1a, 0x13, 0x47, 0xdb, 0x7e, 0xb8, 0x38, 0xfb); break;
		case S_PADS: B(0xdb, 0xdc, 0x21, 0x02, 0xc0, 0x86, 0x77, 0xdb, 0xdd, 0xae, 0x77, 0xdb, 0x00, 0x86,
		  0x77); break;
		case S_SUM: B(0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0x1a, 0x13, 0x47, 0xaf, 0x86, 0x23, 0x10, 0xfc,
		  0x21, 0x02, 0xc0, 0x86, 0x77); break;
		case S_SCROLL: B(0xf3, 0x3a, 0x02, 0xc0, 0xd3, 0xbf, 0x1a, 0x13, 0xd3, 0xbf, 0xfb); break;
		case S_MIX: B(0x3a, 0x02, 0xc0, 0x47, 0x87, 0x87, 0x80, 0xc6, 0x35, 0x21, 0x02, 0xc0, 0x77); break;
		case S_FILL: B(0x1a, 0x13, 0x47, 0x3a, 0x02, 0xc0, 0xd3, 0xbe, 0xc6, 0x07, 0x10, 0xfa); break;
		case S_OUTI:
			B(0x1a, 0x13, 0x6f, 0x1a, 0x13, 0x67, 0x0e, 0xbe);
			for (unsigned i = 0; i < 32; i++)
				B(0xed, 0xa3);
			break;
		case S_WRAP: B(0x11); stop = at; B(0, 0); break;
		}
		B(0xc3, 0x80, 0x00);
	}
	at = 0x400;
	for (unsigned i = 0; i < 11; i++)
		s_control(first[i], 0x80 | i);
	s_control(0x00, 0x40);
	for (unsigned i = 0; i < 24; i++)
		B(S_OTIR, 0, 0x10 + i, 0);
	s_control(0x00, 0x78);
	for (unsigned i = 0; i < 7; i++)
		B(S_OTIR, 0, 0x20 + i, 0);
	s_control(0x00, 0xc0);
	B(S_OTIR, 0, 0x30 + m_below(8), gear ? 64 : 32);
	for (unsigned i = 0; i < 4; i++) {		/* four tones */
		B(S_OUT, 0x7f, 0x80 | i << 5 | m_below(16));
		B(S_OUT, 0x7f, 4 + m_below(60));
		B(S_OUT, 0x7f, 0x90 | i << 5 | m_below(8));
	}
	body = at;
	file[stop] = (uint8_t)body;
	file[stop + 1] = (uint8_t)(body >> 8);
	for (unsigned n = 30 + m_below(100); n && at < 0xff0; n--) {
		unsigned what = m_below(30), from = 0x1000 + m_below(0xa000), x = m_below(256), y = m_below(0x2000);

		if (what < 4) {
			s_control(y & 0xff, 0x40 | x >> 2);
			if (m_below(2))
				B(S_OTIR, from & 0xff, from >> 8, m_below(256));
			else
				B(S_OUTI, from & 0xff, from >> 8);
		} else if (what < 6) {
			s_control(m_below(32), 0xc0);
			B(S_OTIR, from & 0xff, from >> 8, 1 + m_below(6));
		} else if (what < 9) {
			static const uint8_t r[] = { 0, 0, 1, 2, 5, 6, 7, 8, 9, 10 };
			static const uint8_t v[][3] = { { 0x06, 0x26, 0x16 }, { 0xe0, 0xe2, 0xa1 }, { 0xff, 0xfd,
				0xf1 }, { 0 }, { 0 }, { 0xff, 0xfd, 0x81 }, { 0xfb, 0xff, 0xfb }, { 0, 3, 9 }, { 0,
				  17, 90 }, { 0, 5, 200 }, { 0xff, 0x20, 0x03 } };
			unsigned i = r[m_below(sizeof(r))];

			s_control(v[i][m_below(3)], 0x80 | i);
		} else if (what < 12)
			B(S_HALT);
		else if (what == 12)
			B(S_LOOK);
		else if (what < 15)
			B(S_COUNT);
		else if (what == 15)
			B(S_LINE, m_below(190));
		else if (what < 18)
			B(S_PADS);
		else if (what == 18)
			B(S_SCROLL, 0x88 + m_below(2));
		else if (what == 19)
			B(S_OUT, 0x7f, 0x80 | m_below(128));
		else if (what == 20)
			B(S_MIX);
		else if (what == 21) {
			s_control(x, 0x78 | y >> 10);		/* the table of names, and the sprites behind it */
			B(S_FILL, 1 + m_below(200));
		} else if (what == 22) {
			unsigned to = 0xc100 + m_below(0x1c00), many = 1 + m_below(0x200);

			if (m_below(2))
				from = 0xc100 + m_below(0x1c00);
			if (to + many > 0xdf00)
				many = 0xdf00 - to;
			B(S_LDIR, to & 0xff, to >> 8, from & 0xff, from >> 8, many & 0xff, many >> 8);
		} else if (what < 25)
			B(S_SUM, from & 0xff, from >> 8, m_below(256));
		else if (kind == WITH_SEGA || kind == WITH_MEMORY) {
			if (kind == WITH_MEMORY && m_below(2)) {
				s_poke(0xfffc, x < 160 ? 8 | (x & 1) << 2 : 0);
				s_poke(0x8000 + 2 * y, x);
			} else
				s_poke(0xfffe + (x & 1), 1 + y % 8);
			B(S_SUM, from & 0xff, 0x40 | (from >> 8 & 0x3f), 100);
		} else if (kind == FROM_CODEMASTERS) {
			s_poke(x & 1 ? 0x4000 : 0x8000, (x >> 1 & 7) | (x < 192 ? 0 : 0x80));
			s_poke(0xa000 + y, x);
		} else if (kind == KOREA)
			s_poke(0xa000, m_below(8));
		else if (kind == MIRRORS) {
			if (m_below(2))
				s_poke(0xfffe + (x & 1), x >> 1 & 0x47);
			else
				s_poke(0x4000 + 0x2000 * (x & 3), x >> 2 & 15);
		} else
			B(S_MIX);
	}
	B(S_HALT);
	B(S_WRAP);
	/* where the core looks for the board: writes to its registers with LD (nn),A, in a place that nobody runs */
	at = 0xff0;
	if (kind == WITH_SEGA || kind == WITH_MEMORY)
		B(0x32, 0xff, 0xff);
	if (kind == WITH_MEMORY)
		B(0x32, 0xfc, 0xff);
	if (kind == KOREA)
		B(0x32, 0x00, 0xa0);
	if (kind == MIRRORS)
		B(0x32, 0x00, 0x40, 0x32, 0x00, 0x60, 0x32, 0x00, 0x80, 0x32, 0x00, 0xa0);
	file[0x7fe6] = file[0x7fe7] = file[0x7fe8] = file[0x7fe9] = 0;
	if (kind == FROM_CODEMASTERS) {
		file[0x7fe7] = 0x34;
		file[0x7fe9] = 0xcc;
	}
	if (number % 4 != 3) {
		at = 0x7ff0;
		text(at, "TMR SEGA");
		file[0x7fff] = gear ? 0x70 : number % 4 ? 0x4c : 0x3c;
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
/* made:N: three for the Genesis, then one for the Master System, one for the Game Gear */
static uint8_t *make(unsigned n, size_t *size, const char **end)
{
	maker.s = n * 0x123456789u;
	*end = n % 5 < 3 ? ".md" : n % 5 == 3 ? ".sms" : ".gg";
	return n % 5 < 3 ? make_genesis(n / 5 * 3 + n % 5, size) : make_small(n / 5, size, n % 5 == 4);
}
static void add_game(const char *what)
{
	game_t *g = &games[many++];
	char *state;
	const char *end;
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
		g->info.data = make((unsigned)atoi(g->name + 5), &g->info.size, &end);
		snprintf(names[many - 1], sizeof(names[0]), "%s%s", g->name, end);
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
		int part = (anew || hidden) && begun();

		anew = 0;
		if (once_in(6))
			buttons[i & 1] = below(2) ? 1u << below(12) : roll(dice) & 0xfff & roll(dice);
		seen = sound | (how < 4 ? 1 : how == 4 ? 0 : how == 5 ? i & 1 : below(2));
		mute = once_in(50);
		hidden = !mute && !(seen & 1);
		memset(&got, 0, sizeof(got));
		retro_run();
		if (got.pictures != (mute || seen & 1)) {
			say("WRONG: %u pictures", got.pictures);
			wrongs++;
		}
		if (part)
			say("a part only, sound %u %08x", got.n, got.sound);
		else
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
	struct retro_game_info info = { "x.md", junk, sizeof(junk), NULL };

	switch (below(5)) {
	case 0: info.size = 0; break;
	case 1: info.data = NULL; break;
	case 2: info.size = 1 + below(0x1ff); break;
	case 3: info.size = 0x1000001; break;
	default:
		junk[7] = 1;			/* an odd address to begin at */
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

	here = n;
	if (!retro_load_game(&games[n].info)) {
		say("cannot load %s", games[n].name);
		exit(2);
	}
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
	anew |= ok;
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
		q[16 + offsetof(md_t, sound_clock) + 3] ^= 0x40;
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
		size_t a = once_in(3) ? below((unsigned)n - 16) :
			offsetof(md_t, cpu) + below(offsetof(md_t, sram) - offsetof(md_t, cpu));

		q[16 + a] = (uint8_t)roll(dice);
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
		const char *end;
		uint8_t *p = make((unsigned)atoi(word[2]), &n, &end);
		FILE *f = fopen(word[3], "wb");

		if (!f || fwrite(p, 1, n, f) != n || fclose(f))
			return 2;
		puts(end);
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
		if (roll(&aside) % 2) {
			;
		} else if (getenv("NODETOUR")) {
			anew = 1;
		} else {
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
