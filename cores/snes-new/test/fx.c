/* SPDX-License-Identifier: MIT
 *
 * test/fx.c: random programs for the Super FX, in the simple and in the fast version of chips/fx.c.
 *
 *   fx-test [PROGRAMS [FIRST [LENGTHS]]]
 *
 * test/fx.sh builds the two versions as fx_simple and fx_fast.  Both get the same cartridge, the same registers and the
 * same work; after each slice of time, and after everything the main processor does in between, all of the state and of the
 * RAM must be the same, and what they ask of the machine, too.  There is a fast version only for the console's processor;
 * elsewhere both are the simple one, and only the compiler's checks find something.
 *
 * Before that both have to give answers that are known: how long instructions take, by the tables of SnesLab and Fullsnes,
 * and what the ports and the memory map do, by Fullsnes.  And if LENGTHS is there, some programs run in slices of every length.
 */
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../chip.h"

snes_t sn;
cart_t cart;
const chip_t *chip;
extern const chip_t fx_simple, fx_fast;

enum { ROM_SIZE = 0x20000, STATE = 1024 };
#ifndef FX_SLICE
#define FX_SLICE (64 * 1364)			/* as in chips/fx.c.  With shorter ones there are SHORT times as many */
#endif
enum { SHORT = 64 * 1364 / FX_SLICE };
static uint8_t file[ROM_SIZE], header[80];
static uint32_t seed;
static unsigned view;

const uint8_t *cart_rom(uint32_t offset) { return file + offset % ROM_SIZE; }
void snes_map_view(unsigned n) { view = n; }
void snes_map_part(uint32_t first, uint32_t last) { (void)first; (void)last; }
void snes_chip_at(uint32_t clock)
{
	sn.chip_at = clock;
	sn.chip_waits = 1;
}
void snes_chip_never(void) { sn.chip_waits = 0; }

static uint32_t any(uint32_t n)			/* 0 ... n - 1 */
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (uint32_t)((uint64_t)seed * n >> 32);
}
static void sow(uint32_t n)
{
	seed = n * 2654435761u ^ 0x9e3779b9u;
	seed += !seed;
	for (unsigned k = 0; k < 8; k++)
		any(2);
}
static int one_in(uint32_t n) { return !any(n); }

/* ---------------------------------------------------------------- programs */

static uint8_t *put, *put_end;
static void byte(unsigned v)
{
	if (put < put_end)
		*put++ = (uint8_t)v;
}
static unsigned reg(void)			/* R0 to R13, the first ones more often */
{
	return one_in(3) ? any(14) : any(7);
}
static void prefix(int more)			/* what may stand before a number */
{
	unsigned d = one_in(40) ? 14 : one_in(200) ? 15 : reg(), s = one_in(200) ? 15 : one_in(20) ? 14 : reg();

	switch (any(6)) {
	case 0: byte(0x20 | d); break;
	case 1: byte(0x10 | d); break;
	case 2: byte(0xb0 | s); break;
	case 3:
		byte(0x10 | d);
		byte(0xb0 | s);
		break;
	default: break;
	}
	if (more && one_in(3))
		byte(0x3d + any(3));
}
static void instruction(unsigned at)
{
	static const uint8_t plain[] = { 0x03, 0x04, 0x4d, 0x4f, 0x95, 0x96, 0x97, 0x9e, 0xc0, 0x70 };
	unsigned r = one_in(100) ? 14 + any(2) : reg(), v;

	switch (any(40)) {
	case 0: case 1: case 2: case 3: case 4: case 5: case 6: case 7:
		prefix(1);
		byte((0x50 + any(4) * 16) | r);
		break;
	case 8: case 9:
		prefix(1);
		byte(0xc0 | r);
		break;
	case 10: case 11: case 12:
		prefix(one_in(8));
		byte(plain[any(sizeof(plain))]);
		break;
	case 13:
		prefix(1);
		byte(0x9f);
		break;
	case 14: case 15: case 16: case 17:
		byte((one_in(3) ? 0xe0 : 0xd0) | (one_in(8) ? 14 : r));
		break;
	case 18:
		byte(0x20 | r);
		byte((one_in(2) ? 0x10 : 0xb0) | (one_in(10) ? 14 : reg()));
		break;
	case 19: case 20:				/* a number, sometimes for R14 */
		if (one_in(20))
			byte(0x3d + any(3));
		byte(0xf0 | (r = one_in(4) ? 14 : r));
		byte(any(256));
		byte(r == 15 ? (at >> 8) + any(3) - 1 : any(256));
		break;
	case 21:
		if (one_in(20))
			byte(0x3d + any(3));
		byte(0xa0 | (r == 15 ? 0 : r));
		byte(any(256));
		break;
	case 22: case 23: case 24: case 25: case 26:		/* RAM */
		switch (any(6)) {
		case 0: case 1:
			prefix(1);
			byte((one_in(2) ? 0x30 : 0x40) | any(12));
			break;
		case 2: byte(0x90); break;
		case 3:
			byte(0x3d + any(3));
			byte(0xa0 | r);
			byte(any(256));
			break;
		case 4:
			byte(0x3d + any(3));
			byte(0xf0 | r);
			byte(any(256));
			byte(any(256));
			break;
		default:
			byte(0x31);
			byte(0xd1);
		}
		break;
	case 27: case 28:				/* ROM */
		prefix(1);
		byte(one_in(3) ? 0xdf : 0xef);
		break;
	case 29: case 30: case 31:			/* dots */
		v = 1 + any(12);
		if (one_in(4))
			byte(0x4e);
		if (one_in(3))
			prefix(0);
		while (v--)
			byte(0x4c);
		break;
	case 32: case 33: case 34:			/* jumps, most of them near, and any byte behind them */
		if (one_in(60))
			prefix(1);
		byte(5 + any(11));
		byte(one_in(3) ? any(256) : one_in(2) ? any(24) : 256 - any(24));
		if (one_in(2))
			byte(1);
		break;
	case 35:					/* a loop */
		byte(0xfc);
		byte(1 + any(one_in(4) ? 255 : 12));
		byte(one_in(50));
		byte(0x2f);
		byte(0x1d);				/* R13 is here now */
		v = any(4);
		if (v == 1) {
			byte(0x3c);
			byte(0x4c);
			break;
		}
		if (v == 2) {
			r = any(12);
			byte(0x30 | r);
			byte(0xd0 | r);
			byte(0x3c);
			byte(0xd0 | (one_in(8) ? reg() : r));
			break;
		}
		for (unsigned n = any(5); n--;)
			if (one_in(4))
				byte(0x4c);
			else
				instruction(at);
		byte(0x3c);
		byte(one_in(3) ? 1 : one_in(2) ? 0x4c : 0xd0 | reg());
		break;
	case 36:
		if (one_in(4))
			byte(2);
		else if (one_in(3))
			byte(0x90 | (1 + any(4)));
		else
			byte(1);
		break;
	case 37:
		if (one_in(5)) {			/* JMP, LJMP */
			byte(0xf8 + (v = any(3)));
			byte(any(256));
			byte((at >> 8) + any(3) - 1);
			if (one_in(3)) {
				byte(0xf0);
				byte(any(256));
				byte((at >> 8) + any(2));
				byte(0xa0 | (v + 8));
				byte(one_in(3) ? 0x40 + any(4) : one_in(8) ? 0x70 + any(2) : any(8));
				byte(0x3d);
			}
			byte(0x98 + v);
		} else if (one_in(4)) {			/* RAMB, ROMB */
			byte(0xa0);
			byte(one_in(3) ? 0x40 + any(4) : one_in(12) ? any(256) : any(8));
			byte(0x3e + any(2));
			byte(0xdf);
		} else if (one_in(3)) {			/* CMODE, RPIX */
			prefix(0);
			byte(0x3d);
			byte(0x4e - (one_in(2) ? 2 : 0));
		} else
			byte(3 + any(2));
		break;
	case 38:
		if (one_in(8))
			byte(0);
		break;
	default:
		byte(any(256));
	}
}
/* The second kind: everything jumps to and fro in one small place, any prefix stands before anything, also one before the
 * other, and R14 and R15 are written much more often than any game does it */
static int dense;
static unsigned base;				/* there */
static unsigned there_(void) { return (base + any(one_in(3) ? 0x400 : 0x240) - (one_in(10) ? 0x20 : 0)) & 0xffff; }
static unsigned any_reg(void) { return one_in(6) ? 14 : one_in(12) ? 15 : any(14); }
static void number(unsigned op, unsigned v)
{
	byte(op);
	byte(v);
	if (op >= 0xf0)
		byte(v >> 8);
}
static void token(void)
{
	static const uint8_t plain[] = { 0x03, 0x04, 0x4d, 0x4f, 0x95, 0x96, 0x97, 0x9e, 0xc0, 0x70, 0x9f, 0x8f, 0x4e, 0xdf, 0xef, 0x4c, 0x90, 0x91, 0x94 };
	unsigned r;

	for (unsigned n = one_in(4) ? 1 + any(3) : 0; n--; )
		byte(one_in(3) ? 0x3d + any(3) : (one_in(3) ? 0x10 : one_in(2) ? 0x20 : 0xb0) | any_reg());
	switch (any(24)) {
	case 0: case 1: byte(one_in(2) ? 1 : 0x4c); break;
	case 2: byte((0x50 + any(4) * 16) | any(16)); break;
	case 3: byte(plain[any(sizeof(plain))]); break;
	case 4: byte((one_in(2) ? 0xd0 : 0xe0) | (one_in(3) ? 14 : any(16))); break;
	case 5: number(0xa0 | (one_in(3) ? 14 : any(15)), any(256)); break;
	case 6: number(0xf0 | (one_in(3) ? 14 : 8 + any(6)), there_()); break;
	case 7: byte((one_in(2) ? 0x30 : 0x40) | any(12)); break;
	case 8: byte(one_in(2) ? 0x90 : 0xef); break;
	case 9: number(one_in(2) ? 0xa0 | any_reg() : 0xf0 | any_reg(), any(65536)); break;
	case 10: byte(0x4c); byte(0x4c); break;
	case 11: case 12: case 13: case 14: case 15:
		byte(5 + (one_in(3) ? 0 : any(11)));
		byte(one_in(2) ? any(40) : one_in(2) ? any(256) : 256 - any(40));
		break;
	case 16: number(0xff, there_()); break;
	case 17: byte(0x98 + any(6)); break;
	case 18: byte(0x3c); break;
	case 19: byte(2); break;
	case 20: byte(one_in(3) ? 0 : 1); break;
	case 21:
		if (one_in(2)) {			/* LJMP */
			number(0xf8, there_());
			number(0xa9, one_in(2) ? any(4) : one_in(2) ? 0x40 + any(3) : 0x70 + any(2));
			byte(0xb8);
			byte(0x3d);
			byte(0x99);
		} else {				/* the picture is cleared */
			r = 1 + any(11);
			byte(0x30 | r);
			byte(0xd0 | r);
			byte(0x3c);
			byte(0xd0 | r);
		}
		break;
	case 22:
		number(0xfc, any(20));
		byte(0x2f);
		byte(0x1d);
		break;
	default: byte(one_in(3) ? any(256) : 1);
	}
}
static void programs(void)
{
	base = 0x8000;
	for (unsigned bank = 0; bank < ROM_SIZE; bank += 0x8000) {
		put = file + bank;
		put_end = put + 0x8000;
		while (put < put_end)
			if (dense)
				token();
			else
				instruction(0x8000 + (unsigned)(put - file - bank));
	}
}
/* a new place, in each bank another program; and the same place in the RAM */
static void place(void)
{
	static uint8_t some[0x600];

	base = one_in(2) ? 0x8000 : one_in(3) ? 0xfe00 : one_in(2) ? 0x7e00 : any(0x10000);
	for (unsigned to = 0; to <= ROM_SIZE; to += 0x8000) {
		put = some;
		put_end = some + sizeof(some);
		while (put < put_end)
			token();
		for (unsigned i = 0; i < sizeof(some); i++)
			*(to < ROM_SIZE ? &file[to + ((base - 0x100 + i) & 0x7fff)] : &sn.sram[(base - 0x100 + i) & (cart.sram_size - 1)]) = some[i];
	}
}

/* ---------------------------------------------------------------- the two versions beside each other */

typedef struct {
	uint8_t chip[STATE], ram[SRAM_MOST];
	uint32_t at, clock;
	uint8_t waits, irq, view;
} side_t;
static side_t sides[2];
static const chip_t *const version[2] = { &fx_simple, &fx_fast };
static char did[64][80];
static unsigned n_did;

static void on(int i)
{
	const side_t *s = &sides[i];

	chip = version[i];
	memcpy(sn.chip, s->chip, STATE);
	memcpy(sn.sram, s->ram, cart.sram_size);
	sn.chip_at = s->at;
	sn.clock = s->clock;
	sn.chip_waits = s->waits;
	sn.chip_irq = s->irq;
	view = s->view;
}
static void off(int i)
{
	side_t *s = &sides[i];

	memcpy(s->chip, sn.chip, STATE);
	memcpy(s->ram, sn.sram, cart.sram_size);
	s->at = sn.chip_at;
	s->clock = sn.clock;
	s->waits = sn.chip_waits;
	s->irq = sn.chip_irq;
	s->view = (uint8_t)view;
}
static int differ(uint32_t number)
{
	const side_t *a = &sides[0], *b = &sides[1];
	int bad = memcmp(a, b, sizeof(*a)) != 0;

	if (!bad) {
		if (chip->fits(a->chip))
			return 0;
		printf("WRONG program %u: its state would be refused\n", number);
		return 1;
	}
	printf("program %u: the two versions differ after\n", number);
	for (unsigned i = n_did > 12 ? n_did - 12 : 0; i < n_did; i++)
		printf("   %s\n", did[i % 64]);
	for (unsigned i = 0, n = 0; i < STATE && n < 24; i++)
		if (a->chip[i] != b->chip[i]) {
			printf("   state %u: %02x, fast %02x\n", i, a->chip[i], b->chip[i]);
			n++;
		}
	for (unsigned i = 0, n = 0; i < cart.sram_size && n < 8; i++)
		if (a->ram[i] != b->ram[i]) {
			printf("   RAM %05x: %02x, fast %02x\n", i, a->ram[i], b->ram[i]);
			n++;
		}
	if (a->at != b->at || a->waits != b->waits || a->irq != b->irq || a->view != b->view)
		printf("   moment %u %u, interrupt %u, map %u; fast %u %u, %u, %u\n", a->at, a->waits, a->irq, a->view, b->at, b->waits, b->irq, b->view);
	return 1;
}
#define DID(...) snprintf(did[n_did++ % 64], sizeof(did[0]), __VA_ARGS__)
static void write_to(unsigned port, unsigned v, unsigned n)
{
	DID("%04x = %0*x", port, (int)n * 2, v);
	for (int i = 0; i < 2; i++) {
		int done = 0;

		on(i);
		if (i) {				/* first as the fast 65816 does it, which does not say at which clock */
			sn.clock -= 5000;
			done = chip->at_rest(port, v, n);
			sn.clock += 5000;
		}
		for (unsigned k = 0; k < n && !done; k++)
			chip->write(port + k, (uint8_t)(v >> 8 * k));
		off(i);
	}
}
static void out(unsigned port, unsigned v) { write_to(port, v, 1); }
static void go_on(uint32_t to)			/* the time passes */
{
	DID("the time until %u", to);
	for (int i = 0; i < 2; i++) {
		on(i);
		sn.clock = to;
		sn.chip_waits = 0;
		chip->run(to);
		off(i);
	}
}
static void in(unsigned port)
{
	int got[2];

	DID("read %04x", port);
	for (int i = 0; i < 2; i++) {
		on(i);
		got[i] = chip->read(port);
		off(i);
	}
	if (got[0] != got[1]) {
		printf("%04x is %d, fast %d\n", port, got[0], got[1]);
		sides[0].chip[STATE - 1] = 1;
	}
}
static void word(unsigned port, unsigned v)
{
	if (one_in(4)) {
		out(port, v & 255);
		out(port + 1, v >> 8);
	} else
		write_to(port, v, 2);
}
static unsigned taken;				/* the line in which a memory was taken from the chip */
static int job(uint32_t number)
{
	unsigned slices = (1 + any(6)) * SHORT, start;

	/* how long the chip may run ahead also depends on where the picture is */
	sn.v = (uint16_t)(taken && !one_in(8) ? taken - any(10) : any(262));
	sn.h = (int32_t)any(1364);

	if (one_in(2))
		word(0x3030, 0);
	out(0x3034, one_in(3) ? 0x40 + any(4) : one_in(60) ? 0x70 : any(8));
	out(0x3037, one_in(2) ? any(256) : 0xa0);
	out(0x3038, any(64));
	out(0x3039, any(2));
	word(0x303a, one_in(40) ? any(256) : 0x18 | (any(256) & 0x27));
	for (unsigned r = 0; r < 15; r++)
		if (one_in(3))
			word(0x3000 + r * 2, one_in(2) ? any(65536) : any(256));
	word(0x3018, 1 + any(40));
	start = one_in(4) ? any(65536) : 0x8000 | any(0x7fff);
	word(0x301a, one_in(8) ? any(65536) : start + any(64));
	if (dense) {
		out(0x3034, one_in(8) ? 0x70 + any(2) : one_in(2) ? any(4) : 0x40 + any(2));
		for (unsigned r = 0; r < 14; r++)
			if (one_in(2) || r == 13)
				word(0x3000 + r * 2, there_());
		start = there_();
	}
	if (one_in(30))
		for (unsigned i = any(64); i--;)
			out(0x3100 + any(512), any(256));
	if (one_in(6))					/* a few bytes before the cache begins or ends */
		start = ((unsigned)(chip->read(0x303e) | chip->read(0x303f) << 8) + (one_in(2) ? 0x1f0 : 0xfff0) + any(16)) & 0xffff;
	if (one_in(20)) {				/* a program that the main processor puts into the cache */
		unsigned line = any(32) * 16, from = any(ROM_SIZE - 64), n = 16 << any(3);

		for (unsigned i = 0; i < n; i++)
			out(0x3100 + ((line + i) & 511), one_in(20) ? 2 : file[from + i]);
		start = line + any(16);
	}
	if (one_in(10))
		out(0x3030, 0x20 | any(32));
	else
		word(0x301e, start);
	if (differ(number))
		return 1;
	while (slices--) {
		if (one_in(12)) {
			out(0x303a, one_in(2) ? any(256) : 0x18);
			if (differ(number))
				return 1;
		}
		if (one_in(40))
			out(0x3030, 0);
		if (one_in(15)) {			/* sometimes with nonsense in it; what is refused is not loaded */
			uint8_t good[STATE];

			memcpy(good, sides[0].chip, STATE);
			if (one_in(2))
				for (unsigned k = 1 + any(3); k--;)
					sides[0].chip[any(chip->state)] = (uint8_t)any(one_in(2) ? 256 : 4);
			if (!chip->fits(sides[0].chip))
				memcpy(sides[0].chip, good, STATE);
			DID("the state is loaded%s", memcmp(good, sides[0].chip, STATE) ? ", with nonsense" : "");
			memcpy(sides[1].chip, sides[0].chip, STATE);
			for (int i = 0; i < 2; i++) {
				on(i);
				chip->loaded();
				off(i);
			}
		}
		go_on(sides[0].waits ? sides[0].at + (one_in(4) ? any(100) : 0) : sides[0].clock + any(3000));
		in(0x3030 + any(16));
		if (one_in(4))
			in(0x3000 + any(0x300));
		if (differ(number))
			return 1;
	}
	return 0;
}

/* ---------------------------------------------------------------- known answers */

static unsigned wrong, checks;
static void is(int i, const char *what, uint32_t got, uint32_t want)
{
	checks++;
	if (got != want) {
		wrong++;
		printf("  WRONG %s, %s version: %u (%x), should be %u (%x)\n", what, i ? "fast" : "simple", got, got, want, want);
	}
}
static void set(unsigned a, unsigned v)
{
	chip->write(a, (uint8_t)v);
	chip->write(a + 1, (uint8_t)(v >> 8));
}
/* The chip as it is after power on, and a program at the beginning of bank 0 */
static void fresh(int i, const uint8_t *code, unsigned n)
{
	memset(file, 1, 0x8000);
	memcpy(file, code, n);
	memset(&sn, 0, sizeof(sn));
	chip = version[i];
	chip->begin();
	chip->power(0);
	chip->write(0x303a, 0x18);
}
/* So many cycles from the start to STOP.  The program is code, STOP, NOP.  R0 = 4321, R1 = 0200, R2 to R13 = 0404 0606 ... */
static uint32_t cycles(int i, const uint8_t *code, unsigned n, unsigned clsr, unsigned cfgr, unsigned scmr)
{
	static uint8_t b[0x310];

	memcpy(b, code, n);
	b[n] = 0;
	b[n + 1] = 1;
	fresh(i, b, n + 2);
	chip->write(0x3039, (uint8_t)clsr);
	chip->write(0x3037, (uint8_t)cfgr);
	chip->write(0x303a, (uint8_t)scmr);
	set(0x3000, 0x4321);
	for (unsigned r = 1; r < 14; r++)
		set(0x3000 + r * 2, r > 1 ? r * 0x202 : 0x200);
	sn.clock = 1000;
	set(0x301e, 0x8000);
	return (sn.chip_at - 1000) >> !clsr;
}
/* the same for a program in the RAM */
static uint32_t cycles_ram(int i, const uint8_t *code, unsigned n, unsigned clsr)
{
	fresh(i, code, 0);
	memcpy(sn.sram, code, n);
	sn.sram[n] = 0;
	sn.sram[n + 1] = 1;
	chip->write(0x3034, 0x70);
	chip->write(0x3039, (uint8_t)clsr);
	chip->write(0x3000, 0);				/* the upper bytes have to be written, too */
	sn.clock = 1000;
	set(0x301e, 0);
	return (sn.chip_at - 1000) >> !clsr;
}
/* CACHE, and a jump in the same line, behind which all of it is there: IT_IS_THERE bytes */
#define IT_IS_THERE 5
static const uint8_t there[] = { 0x02, 0x05, 0x02, 0x01, 0x01 };
/* From the cache.  Times are for 10.7 MHz and for 21.4 MHz, with the slow multiplication if the fast one is not named.
 * For the ROM the tables of SnesLab have a cycle more in what takes longer than its bytes */
static const struct { const char *what, *code; uint8_t cfgr, scmr, slow, fast; } times[] = {
	{ "NOP", "\x01", 0, 0x18, 1, 1 }, { "ADD Rn", "\x51", 0, 0x18, 1, 1 }, { "ADC #n", "\x3f\x51", 0, 0x18, 2, 2 },
	{ "CMP", "\x3f\x61", 0, 0x18, 2, 2 }, { "IBT", "\xa1\x05", 0, 0x18, 2, 2 }, { "IWT", "\xf1\x05\x06", 0, 0x18, 3, 3 },
	{ "MOVE", "\x21\x12", 0, 0x18, 2, 2 }, { "BEQ, not taken", "\x09\x05", 0, 0x18, 2, 2 },
	{ "MULT", "\x81", 0, 0x18, 2, 2 }, { "MULT, the fast one", "\x81", 0x20, 0x18, 1, 1 },
	{ "UMULT #n", "\x3f\x81", 0, 0x18, 3, 3 }, { "UMULT #n, the fast one", "\x3f\x81", 0x20, 0x18, 2, 2 },
	{ "FMULT", "\x9f", 0, 0x18, 8, 8 }, { "FMULT, the fast one", "\x9f", 0x20, 0x18, 4, 4 },
	{ "LMULT", "\x3d\x9f", 0, 0x18, 9, 9 }, { "LMULT, the fast one", "\x3d\x9f", 0x20, 0x18, 5, 5 },
	{ "LDB", "\x3d\x41", 0, 0x18, 6, 8 }, { "LDW", "\x41", 0, 0x18, 7, 11 }, { "LMS", "\x3d\xa1\x05", 0, 0x18, 10, 14 },
	{ "LM", "\x3d\xf1\x05\x06", 0, 0x18, 11, 15 }, { "STW", "\x31", 0, 0x18, 1, 1 }, { "STB", "\x3d\x31", 0, 0x18, 2, 2 },
	{ "SMS", "\x3e\xa1\x05", 0, 0x18, 3, 3 }, { "SM", "\x3e\xf1\x05\x06", 0, 0x18, 4, 4 }, { "SBK", "\x90", 0, 0x18, 1, 1 },
#define ALONE 25			/* so many without anything that waits for something else */
	{ "STW twice", "\x31\x31", 0, 0x18, 1 + 6, 1 + 10 }, { "STB and STB", "\x3d\x31\x3d\x31", 0, 0x18, 2 + 3, 2 + 5 },
	{ "STW and LDW", "\x31\x41", 0, 0x18, 1 + 6 + 6, 1 + 10 + 10 }, { "STW, five NOP, STW", "\x31\x01\x01\x01\x01\x01\x31", 0, 0x18, 7, 11 },
	{ "INC R14 and GETB", "\xde\xef", 0, 0x18, 1 + 3, 1 + 5 }, { "INC R14, two NOP, GETB", "\xde\x01\x01\xef", 0, 0x18, 4, 6 },
	{ "STW, a jump, STW", "\x31\x05\x02\x01\x01\x31", 0, 0x18, 7, 11 }, { "INC R14 and ROMB", "\xde\x3f\xdf", 0, 0x18, 1 + 3, 1 + 5 },
	{ "INC R14, INC R14, GETC", "\xde\xde\xdf", 0, 0x18, 2 + 3, 2 + 5 }, { "RPIX, 4 colours", "\x3d\x4c", 0, 0x18, 2 + 6, 2 + 10 },
	{ "RPIX, 16 colours", "\x3d\x4c", 0, 0x19, 2 + 12, 2 + 20 }, { "RPIX, 256 colours", "\x3d\x4c", 0, 0x1b, 2 + 24, 2 + 40 },
	{ "COLOR, PLOT and RPIX, 256 colours", "\x4e\x4c\x3d\x4c", 0, 0x1b, 2 + 74, 2 + 122 },
	{ "a row of dots and STW, 16 colours", "\x4e\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x31", 0, 0x19, 9 + 12, 9 + 20 },
};
static const uint8_t vectors[16] = { 0, 1, 0, 1, 4, 1, 0, 1, 0, 1, 8, 1, 0, 1, 12, 1 };	/* Fullsnes: "GSU Interrupt Vectors" */
static void known(int i)
{
	static const uint8_t number[] = { 0xf5, 0xcd, 0xab, 0x00 };			/* IWT R5; STOP */
	static const uint8_t dot[] = { 0xa0, 1, 0x4e, 0x4c, 0 }, mode[] = { 0xa0, 0, 0x3d, 0x4e, 0 };
	static const uint8_t some[] = { 0xf1, 0x34, 0x12, 0xec, 0x01, 0xd3 };	/* IWT R1; DEC R12; NOP; INC R3 */
	static uint8_t nops[400];
	uint32_t at;
	uint8_t b[16];

	memset(nops, 1, sizeof(nops));
	for (unsigned fast = 0; fast < 2; fast++) {
		unsigned a = fast ? 5 : 3;		/* a byte from the ROM or the RAM */

		for (unsigned k = 0; k < sizeof(times) / sizeof(times[0]); k++) {
			unsigned n = (unsigned)strlen(times[k].code), more = fast ? times[k].fast : times[k].slow;

			memcpy(b, there, IT_IS_THERE);
			memcpy(b + IT_IS_THERE, times[k].code, n);
			is(i, times[k].what, cycles(i, b, IT_IS_THERE + n, fast, times[k].cfgr, times[k].scmr) -
						     cycles(i, b, IT_IS_THERE, fast, times[k].cfgr, times[k].scmr), more);
			if (k < ALONE)				/* outside of the cache each byte takes so much more */
				is(i, times[k].what, cycles(i, b + IT_IS_THERE, n, fast, times[k].cfgr, times[k].scmr) -
							     cycles(i, b, 0, fast, times[k].cfgr, times[k].scmr), more + n * (a - 1));
		}
		/* a line of the cache is filled while its code is done, and STOP ends that */
		is(i, "CACHE and STOP", cycles(i, there, 1, fast, 0, 0x18), 3 * a);
		is(i, "CACHE and a jump: all 16 bytes", cycles(i, there, IT_IS_THERE, fast, 0, 0x18), 17 * a + 1);
		/* CACHE; BRA into the next line, at any place: it is loaded from its beginning on */
		for (unsigned k = 0; k < 16; k += 5) {
			memcpy(nops, "\x02\x05", 2);
			nops[2] = (uint8_t)(13 + k);
			is(i, "a jump into a line", cycles(i, nops, 32, fast, 0, 0x18), 34 * a);
			memset(nops, 1, 3);
		}
		/* the same from any place in a line to the next one: it is loaded to its end */
		for (unsigned k = 3; k < 15; k += 4) {
			nops[0] = 2;
			nops[14 + k] = 5;
			nops[15 + k] = (uint8_t)(16 - k);
			is(i, "a jump out of a line", cycles(i, nops, 32, fast, 0, 0x18), 34 * a);
			nops[0] = nops[14 + k] = nops[15 + k] = 1;
		}
		/* CACHE, NOP and so on, IBT in the last byte of the cache: what comes behind it is not in there */
		{
			static uint8_t all[0x201];

			memset(all, 1, sizeof(all));
			all[0] = 2;
			all[0x1ff] = 0xa1;
			at = cycles(i, all, sizeof(all), fast, 0, 0x18);
			is(i, "IBT at the end of the cache", at, (0x201 + 2) * a);	/* and STOP, and the first byte once more */
			chip->write(0x3030, 0);		/* once more, when the code is known already */
			set(0x301e, 0x8000);
			is(i, "IBT at the end of the cache again", (sn.chip_at - sn.clock) >> !fast, at);
		}
		is(i, "STW, NOP, STW in a line that is coming", cycles(i, (const uint8_t *)"\x02\x31\x01\x31", 4, fast, 0, 0x18), 6 * a);
		is(i, "STW, STW in a line that is coming", cycles(i, (const uint8_t *)"\x02\x31\x31", 3, fast, 0, 0x18), 6 * a);
		is(i, "INC R14 in a line that is coming", cycles(i, (const uint8_t *)"\x02\xde", 2, fast, 0, 0x18), 5 * a);
		is(i, "JMP to the byte behind the next in a line that is coming", cycles(i, (const uint8_t *)"\x02\xf8\x06\x80\x98\x01", 6, fast, 0, 0x18), 8 * a);
		/* IWT R12, #100; IWT R13, #8006; INC R14; GETB; NOP; LOOP; NOP: in the ROM; the byte for R14 takes the time of one more */
		is(i, "a loop with GETB outside of the cache",
		   cycles(i, (const uint8_t *)"\xfc\x64\x00\xfd\x06\x80\xde\xef\x01\x3c\x01", 11, fast, 0, 0x18), (6 + 100 * 6 + 1) * a);
		is(i, "STW, a jump and STW outside of the cache", cycles(i, (const uint8_t *)"\x31\x05\x02\x01\x01\x31", 6, fast, 0, 0x18), 6 * a);
		is(i, "STW, STW outside of the cache", cycles(i, (const uint8_t *)"\x31\x31", 2, fast, 0, 0x18), 4 * a);
		/* CACHE; IWT R15 to 8100 + 256 * k; there INC R14 or INC R3 is behind an IWT R15 to 8006, where STOP is */
		for (unsigned k = 0; k < 2; k++) {
			static uint8_t far[0x304];
			uint32_t t[2];

			memset(far, 1, sizeof(far));
			memcpy(far, "\x02\xff\x00\x82\x01\x01\x00", 7);
			memcpy(far + 0x200, "\xff\x06\x80", 3);
			for (unsigned r14 = 0; r14 < 2; r14++) {
				far[0x203] = r14 ? 0xde : 0xd3;
				far[0] = k ? 2 : 1;
				t[r14] = cycles(i, far, 0x204, fast, 0, 0x18);
			}
			is(i, "INC R14 before the code goes on in the cache or in the ROM", t[1] - t[0], k ? 0 : a);
		}
		/* IWT R0, #8008 or #8048; LJMP R8, which is 1010; NOP; and STOP there: the byte behind LJMP is in the chip already */
		for (unsigned k = 0; k < 2; k++) {
			uint8_t l[0x49];

			memset(l, 1, sizeof(l));
			memcpy(l, k ? "\xf0\x48\x80\x3d\x98" : "\xf0\x08\x80\x3d\x98", 5);
			l[8] = 0;
			is(i, "LJMP", cycles(i, l, 0x48, fast, 0, 0x18), (6 + 8 + 1) * a);
			is(i, "PBR after LJMP", (uint32_t)chip->read(0x3034), 0x10);
		}
		/* a program in the RAM waits for what it has stored, but not for the ROM */
		is(i, "NOP in the RAM", cycles_ram(i, nops, 1, fast) - cycles_ram(i, nops, 0, fast), a);
		is(i, "STW in the RAM", cycles_ram(i, (const uint8_t *)"\x31", 1, fast) - cycles_ram(i, nops, 0, fast), 3 * a);
		is(i, "SMS in the RAM", cycles_ram(i, (const uint8_t *)"\x3e\xa1\x05", 3, fast) - cycles_ram(i, nops, 0, fast), 5 * a);
		is(i, "INC R14 in the RAM", cycles_ram(i, (const uint8_t *)"\xde", 1, fast) - cycles_ram(i, nops, 0, fast), a);
	}
	/* the ports */
	at = cycles(i, some, 6, 0, 0, 0x18) * 2 + 1000;
	is(i, "3030 while it runs", (uint32_t)chip->read(0x3030) & 0x20, 0x20);
	is(i, "the ROM while the chip has it", (uint32_t)(uintptr_t)chip->place(0x008000, 0), 0);
	is(i, "the RAM while the chip has it", (uint32_t)(uintptr_t)chip->place(0x700000, 0), 0);
	is(i, "a byte of the RAM while the chip has it", (uint32_t)chip->read(0x700000), (uint32_t)-1);
	for (unsigned k = 0; k < 16; k++)
		is(i, "the vectors while the chip has the ROM", (uint32_t)chip->read(0x00ffe0 + k), vectors[k]);
	is(i, "the map", view, 3);
	chip->write(0x3034, 5);
	is(i, "PBR cannot be written while it runs", (uint32_t)chip->read(0x3034), 0);
	chip->write(0x3030, 0x22);
	is(i, "nor can the flags", (uint32_t)chip->read(0x3030), 0x20);
	sn.clock = at - 1;
	chip->run(at - 1);
	is(i, "GO a clock before STOP", (uint32_t)chip->read(0x3030) & 0x20, 0x20);
	is(i, "the interrupt a clock before STOP", sn.chip_irq, 0);
	sn.clock = at;
	chip->run(at);
	is(i, "the flags after STOP", (uint32_t)chip->read(0x3030), 0);
	is(i, "the map after STOP", view, 0);
	is(i, "the interrupt at STOP", sn.chip_irq, 1);
	is(i, "3031 does not stay with the interrupt in it", chip->silent(&(chip_byte_t){ 0x3031, 0x80 }, 1, 1000) << 8 | sn.chip_irq, 1);
	is(i, "3031", (uint32_t)chip->read(0x3031), 0x80);
	is(i, "the interrupt after 3031 was read", sn.chip_irq, 0);
	is(i, "3031 again", (uint32_t)chip->read(0x3031), 0);
	is(i, "R1", (uint32_t)(chip->read(0x3002) | chip->read(0x3003) << 8), 0x1234);
	is(i, "R12", (uint32_t)(chip->read(0x3018) | chip->read(0x3019) << 8), 0x1817);
	for (unsigned k = 0; k < 2; k++) {		/* two more jobs, and nobody has asked for the interrupt of the first one */
		set(0x301e, 0x8000);
		is(i, "3031 with an interrupt while it runs", chip->silent(&(chip_byte_t){ 0x3031, 0 }, 1, 1), !k);
		chip->run(sn.clock = sn.chip_at);
	}
	is(i, "the ROM is there again", chip->place(0x008000, 0) == file && chip->place(0x400000, 0) == file, 1);
	is(i, "the RAM is there again", chip->place(0x702000, 1) == sn.sram + 0x2000 && chip->place(0x006000, 1) == sn.sram, 1);
	is(i, "nobody writes to the ROM", (uint32_t)(uintptr_t)chip->place(0x008000, 1), 0);
	chip->write(0x3034, 0x85);
	is(i, "PBR", (uint32_t)chip->read(0x3034), 0x85);
	chip->write(0x3034, 0);
	chip->write(0x3000, 0x77);
	is(i, "a register does not change before its upper byte is written", (uint32_t)chip->read(0x3000), 0x21);
	chip->write(0x3001, 0x66);
	is(i, "a register", (uint32_t)(chip->read(0x3000) | chip->read(0x3001) << 8), 0x6677);
	set(0x301c, 0x8000);
	is(i, "its state when R14 is written after a job", (uint32_t)chip->fits(sn.chip), 1);
	cycles(i, some, 6, 0, 0, 0x18);
	sn.clock = sn.chip_at;
	is(i, "3030 at the clock of STOP", (uint32_t)chip->read(0x3030), 0);
	cycles(i, some, 6, 0, 0, 0x18);
	sn.clock = sn.chip_at;
	chip->write(0x303a, 0);
	is(i, "303A at the clock of STOP", (uint32_t)chip->read(0x3030), 0);
	cycles(i, some, 6, 0, 0, 0x18);
	sn.clock = sn.chip_at;
	set(0x3000, 0x5432);
	is(i, "R0 written at the clock of STOP", (uint32_t)(chip->read(0x3000) | chip->read(0x3001) << 8), 0x5432);
	cycles(i, some, 0, 0, 0x80, 0x18);
	chip->run(sn.clock = sn.chip_at);
	is(i, "an interrupt that is masked", sn.chip_irq << 8 | (uint32_t)chip->read(0x3031), 0x80);
	/* FROM Rn, CMODE; COLOR; PLOT; DEC R1; TO R5, RPIX: 21 becomes 22 with the upper half twice, and 01 if that is frozen */
	for (unsigned k = 0; k < 2; k++) {
		memcpy(b, "\xb2\x3d\x4e\x4e\x4c\xe1\x15\x3d\x4c", 9);
		b[0] = k ? 0xb4 : 0xb2;				/* R2 is 0404, R4 is 0808 */
		cycles(i, b, 9, 0, 0, 0x1b);
		is(i, "a colour", (uint32_t)chip->read(0x300a), k ? 0x01 : 0x22);
	}
	/* IBT R0, #10; COLOR; FROM R4, CMODE; PLOT; DEC R1; TO R5, RPIX: while the upper half is frozen, only the lower one is
	 * asked whether there is a dot */
	cycles(i, (const uint8_t *)"\xa0\x10\x4e\xb4\x3d\x4e\x4c\xe1\x15\x3d\x4c", 11, 0, 0, 0x1b);
	is(i, "no dot, as the lower half of a frozen colour is 0", (uint32_t)chip->read(0x300a), 0);
	/* IBT R0, #1; COLOR; PLOT; IBT R1, #16; PLOT: a dot at 0, 4, which goes to the RAM when the next one is in another row;
	 * then the same on another screen */
	cycles(i, (const uint8_t *)"\xa0\x01\x4e\x4c\xa1\x10\x4c", 7, 0, 0, 0x18);
	chip->run(sn.clock = sn.chip_at);
	chip->write(0x3038, 1);
	set(0x3002, 0x200);
	set(0x301e, 0x8000);
	chip->run(sn.clock = sn.chip_at);
	is(i, "a dot on each of two screens", (uint32_t)(sn.sram[8] << 8 | sn.sram[1024 + 8]), 0x8080);
	/* IBT R0, #-1; DIV2: only that becomes 0 */
	cycles(i, (const uint8_t *)"\xa0\xff\x3d\x96", 4, 0, 0, 0x18);
	is(i, "DIV2 of -1", (uint32_t)(chip->read(0x3000) | chip->read(0x3001) << 8), 0);
	/* IWT R7; IWT R8; MERGE with one bit: the flags S, V, C and Z ask for the highest one, two, three and four of each byte */
	for (unsigned bit = at = 0; bit < 16; bit++) {
		static const uint8_t flags[] = { 0, 0, 0, 0, 2, 6, 0x16, 0x1e };
		uint8_t merge[] = { 0xf7, 0, (uint8_t)(1 << bit >> 8), 0xf8, 0, (uint8_t)(1 << bit), 0x70 };

		cycles(i, merge, sizeof(merge), 0, 0, 0x18);
		chip->run(sn.clock = sn.chip_at);
		at += (uint32_t)chip->read(0x3030) == flags[bit & 7];
	}
	is(i, "the flags of MERGE for each bit", at, 16);
	/* CACHE, and the program in the cache */
	cycles(i, (const uint8_t *)"\x01\x02", 2, 0, 0, 0x18);
	is(i, "303E after CACHE", (uint32_t)(chip->read(0x303e) | chip->read(0x303f) << 8), 0x8000);
	chip->run(sn.clock = sn.chip_at);
	is(i, "the first byte in the cache", (uint32_t)chip->read(0x3100), 1);
	chip->write(0x3030, 0);
	is(i, "303E after 3030 = 0", (uint32_t)(chip->read(0x303e) | chip->read(0x303f) << 8), 0);
	for (unsigned k = 0; k < 16; k++)
		chip->write(0x3100 + k, k < 4 ? number[k] : 1);
	chip->write(0x303a, 0);				/* it needs no ROM for that */
	set(0x301e, 0);
	is(i, "a program in the cache takes no time for the ROM", sn.chip_at - sn.clock, 4 * 2);
	is(i, "R5", (uint32_t)(chip->read(0x300a) | chip->read(0x300b) << 8), 0xabcd);
	is(i, "the ROM is not taken", chip->place(0x008000, 0) == file, 1);
	/* it needs a memory that it does not have, and gets it 5000 clocks later */
	chip->run(sn.clock = sn.chip_at);
	at = sn.clock += 100;
	set(0x301e, 0x8000);
	is(i, "it waits for the ROM", sn.chip_waits << 8 | (uint32_t)chip->read(0x3030), 0x20);
	sn.clock += 5000;
	chip->run(sn.clock);
	chip->write(0x303a, 0x18);
	is(i, "it goes on", sn.chip_waits, 1);
	chip->run(sn.chip_at);
	is(i, "and is over so much later", sn.chip_at - at - 5000, (3 + 3 + 9) * 2);
	/* a job of 400 NOP, 1200 cycles: the ROM is taken away in the middle, and comes back 5000 clocks later */
	for (unsigned part = 0; part < 2; part++) {
		cycles(i, nops, sizeof(nops), 0, 0, 0x18);
		is(i, "400 NOP", at = sn.chip_at - sn.clock, 401 * 3 * 2);
		sn.v = 100;
		sn.clock += 700;
		chip->write(0x303a, 8);
		is(i, "it stands still", sn.chip_waits << 8 | (uint32_t)(chip->place(0x008000, 0) == file), 1);
		chip->write(0x303a, 9);
		is(i, "and still does, when only something else in 303A changes", sn.chip_waits, 0);
		sn.clock += 5000;
		chip->write(0x303a, 0x18);
		is(i, "it is as much later", sn.chip_at, 1000 + 5000 + at);
		if (part)
			break;
		chip->write(0x3030, 0);				/* or it does not come back, and the job is given up */
		is(i, "given up", sn.chip_waits << 8 | (uint32_t)chip->read(0x3030), 0);
	}
	/* CACHE; IWT R12, #100; IWT R13, #8007; LOOP; NOP; STOP: a memory is taken away for good, so many clocks after the start.
	 * It needs the ROM only until the line is there, and the RAM not at all */
	for (unsigned part = 0; part < 3; part++) {
		cycles(i, (const uint8_t *)"\x02\xfc\x64\x00\xfd\x07\x80\x3c\x01", 9, 0, 0, 0x18);
		sn.clock += part ? 200 : 2;
		chip->write(0x303a, part == 2 ? 0x10 : 0x08);
		is(i, "a memory is taken from a job that needs it, and that does not need it any more", sn.chip_waits, part != 0);
	}
	/* the same with the last thing that asks for the RAM at the end: STW, LDW, LDB, RPIX; and INC R14 for the ROM */
	for (unsigned part = 0; part < 5; part++) {
		memcpy(b, "\x02\xfc\x64\x00\xfd\x07\x80\x3c\x01", 9);
		memcpy(b + 9, part == 0 ? "\x31\x01" : part == 1 ? "\x41\x01" : part == 2 ? "\x3d\x41" : part == 3 ? "\x3d\x4c" : "\xde\x01", 2);
		cycles(i, b, 11, 0, 0, 0x18);
		sn.clock += 200;
		chip->write(0x303a, part == 4 ? 0x08 : 0x10);
		is(i, "a memory is taken from a job that needs it at its end", sn.chip_waits, 0);
	}
	/* IWT R1, #0; IWT R12, #1000; IWT R13, #9; STW (R1); INC R1; LOOP; INC R1; GETB; STOP, all in the cache, and it has only
	 * the RAM: at clock 12014 it needs the ROM for GETB.  Until it gets that, the RAM may go and come, too.  Then all that it
	 * has written in advance waits.  GETB and STOP take 2 cycles, 4 clocks */
	for (unsigned part = 0; part < 6; part++) {
		static const struct { uint32_t at; uint8_t scmr; } gives[6][3] = {
			{ { 1000, 0x18 } }, { { 20000, 0x18 } }, { { 1000, 0 }, { 200000, 0x18 } }, { { 1000, 0 }, { 5000, 0x08 }, { 10000, 0x18 } },
			{ { 1000, 0 }, { 5000, 0x08 }, { 20000, 0x18 } }, { { 1000, 0x10 }, { 5000, 0x18 } } };
		static const uint32_t over[6] = { 12018, 20004, 200000 + 11014 + 4, 5000 + 11014 + 4, 20004, 5000 + 11014 + 4 };
		static const uint8_t two[] = { 0xf1, 0, 0, 0xfc, 0xe8, 3, 0xfd, 9, 0, 0x31, 0xd1, 0x3c, 0xd1, 0xef, 0, 1 };

		fresh(i, nops, 1);
		chip->write(0x3030, 0);
		for (unsigned k = 0; k < 16; k++)
			chip->write(0x3100 + k, two[k]);
		chip->write(0x303a, 8);
		set(0x301e, 0);
		is(i, "it waits for the ROM, and has the RAM", sn.chip_waits, 0);
		for (unsigned k = 0; k < 3 && gives[part][k].at; k++) {
			chip->run(sn.clock = gives[part][k].at);
			chip->write(0x303a, gives[part][k].scmr);
		}
		for (unsigned k = 0; k < 9 && sn.chip_waits; k++)
			chip->run(sn.clock = sn.chip_at);
		is(i, "it waits for one memory while the other one goes and comes: it is over", sn.clock, over[part]);
	}
	/* a job in the cache, STOP in its last byte: the chip asks for the next one, too.  With 303A = 0 it waits */
	for (unsigned part = 0; part < 2; part++) {
		fresh(i, nops, 1);
		chip->write(0x3030, 0);
		for (unsigned k = 0; k < 512; k++)
			chip->write(0x3100 + k, k == 511 - part ? 0 : 1);
		chip->write(0x303a, 0);
		set(0x301e, 0x1f0);
		is(i, "STOP in the last byte of the cache, and one before", sn.chip_waits, part);
	}
	/* It comes to the end of a line in the cache: the main processor has written that, or a job before, CACHE and STOP, has
	 * left it.  The next line is not there, and neither is the ROM until clock 5000.  Then come ADD and STOP, 3 cycles each.
	 * The third time it begins with them.  Before: WITH R4, ADD R4 and a jump.  Nobody asks for these flags, but they are there */
	for (unsigned part = 0; part < 3; part++) {
		static const uint8_t two[] = { 2, 0, 0x24, 0x54, 5, 2, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0x51 };
		static uint8_t was[3][STATE];

		cycles(i, two, sizeof(two), 0, 0, 0x18);
		chip->run(sn.clock = sn.chip_at);
		if (!part) {
			chip->write(0x3030, 0);
			for (unsigned k = 0; k < 16; k++)
				chip->write(0x3100 + k, two[k]);
		}
		set(0x3008, 0x8000);
		chip->write(0x303a, 8);			/* it has the RAM */
		set(0x301e, part == 2 ? 0x8010 : part ? 0x8002 : 2);
		is(i, "the next line needs the ROM", sn.chip_waits, 0);
		chip->run(sn.clock = 5000);
		if (!i)
			memcpy(was[part], sn.chip, STATE);
		is(i, "all of it while it waits", memcmp(was[part], sn.chip, STATE) != 0, 0);
		chip->write(0x303a, 0x18);
		for (unsigned k = 0; k < 9 && sn.chip_waits; k++)
			chip->run(sn.clock = sn.chip_at);
		is(i, "the next line has got it", sn.clock, 5000 + 2 * 3 * 2);
	}
	/* IBT R0, #1; COLOR; PLOT: a dot waits; then IBT R0, #0 or #10; CMODE: the second one sends it to the RAM, and needs that */
	chip->write(0x3030, 0);
	for (unsigned k = 0; k < 32; k++)
		chip->write(0x3100 + k, k % 8 > 4 || k > 23 ? 1 : k < 5 ? dot[k] : mode[k % 8]);
	chip->write(0x3111, 0x10);
	chip->write(0x303a, 0x08);
	set(0x301e, 0);
	for (unsigned k = 8; k < 24; k += 8) {
		chip->run(sn.clock = sn.chip_at);
		chip->write(0x303a, 0);
		set(0x301e, k);
		is(i, "CMODE without the RAM", sn.chip_waits, k == 8);
	}
	/* it is started in the RAM without having it, and the program is written only then */
	fresh(i, nops, 1);
	chip->write(0x3034, 0x70);
	chip->write(0x303a, 0x10);
	set(0x301e, 0);
	is(i, "it waits for the RAM", sn.chip_waits, 0);
	for (unsigned k = 0; k < 4; k++)
		chip->write(0x700000 + k, number[k]);
	chip->write(0x303a, 0x18);
	chip->run(sn.clock = sn.chip_at);
	chip->run(sn.clock = sn.chip_at);
	is(i, "R5 from a program that was written then", (uint32_t)(chip->read(0x300a) | chip->read(0x300b) << 8), 0xabcd);
	/* it waits for more than 100 seconds */
	fresh(i, nops, 1);
	chip->write(0x303a, 0x08);
	set(0x301e, 0x8000);
	for (unsigned k = 0; k < 6100; k++)
		chip->run(sn.clock += 262 * 1364);
	chip->write(0x303a, 0x18);
	is(i, "it goes on at once after 101 seconds", sn.chip_at - sn.clock, 0);
	/* a state from line 312 of a picture with 625 lines */
	cycles(i, (const uint8_t *)"\x05\xfe\x01", 3, 0, 0, 0x18);
	sn.v = 312;
	chip->write(0x303a, 0x08);
	is(i, "a state from line 312", (uint32_t)chip->fits(sn.chip), 1);
	/* the RAM is full of CACHE: no jump, no byte outside of the cache, but it does not run for ever */
	fresh(i, nops, 1);
	memset(sn.sram, 2, 0x10000);
	chip->write(0x3034, 0x70);
	set(0x301e, 0);
	at = sn.chip_at - sn.clock;
	is(i, "how far it is ahead with CACHE everywhere", at + 100 > 64 * 1364 && at < 64 * 1364 + 200, 1);
	/* or full of A0, and it begins at an odd address: no jump, and each 16 bytes end in the middle of an instruction */
	fresh(i, nops, 1);
	memset(sn.sram, 0xa0, 0x10000);
	chip->write(0x3034, 0x70);
	set(0x301e, 1);
	at = sn.chip_at - sn.clock;
	is(i, "how far it is ahead with IBT everywhere", at >= 64 * 1364 + 2 * 32768 && at < 64 * 1364 + 2 * 32768 + 20, 1);
	/* the cache has lines from bank 1, but now bank 0 is there.  IWT R15, #8010; CACHE: the byte at 8010 still comes from
	 * bank 1, INC R3, and the next one from bank 0.  Without that it would be INC R4 */
	fresh(i, nops, 1);
	memset(file + 0x8000, 1, 0x20);
	file[0x8000] = 2;
	memcpy(file + 0x8010, "\xd3", 2);
	memcpy(file + 0x10, "\xd4", 2);
	memcpy(file + 0x400, "\xff\x10\x80\x02", 4);
	chip->write(0x3034, 1);
	set(0x3006, 0);
	set(0x3008, 0);
	set(0x301e, 0x8000);
	chip->run(sn.clock = sn.chip_at);
	chip->write(0x3034, 0);
	set(0x301e, 0x8400);
	chip->run(sn.clock = sn.chip_at);
	is(i, "CACHE behind a jump into an old line: R3 and R4", (uint32_t)(chip->read(0x3006) << 8 | chip->read(0x3008)), 0x200);
	/* the cache begins at 8000, and has INC R3 from bank 1.  Then bank 0 comes there by IWT R15, #8000; CACHE, or from 7FF8 on
	 * with CACHE before it.  It begins there already, so all in it stays */
	for (unsigned part = 0; part < 2; part++) {
		fresh(i, nops, 1);
		memcpy(file + 0x8000, "\x02\xd3\x00\x01", 4);
		memcpy(file, "\x02\xd4\x00\x01", 4);
		memcpy(file + 0x400, "\xff\x00\x80\x02", 4);
		file[0x7fff] = 2;
		chip->write(0x3034, 1);
		set(0x3006, 0);
		set(0x3008, 0);
		set(0x301e, 0x8000);
		chip->run(sn.clock = sn.chip_at);
		chip->write(0x3034, 0);
		set(0x301e, part ? 0x7ff8 : 0x8400);
		chip->run(sn.clock = sn.chip_at);
		is(i, "CACHE where it begins already: R3 and R4", (uint32_t)(chip->read(0x3006) << 8 | chip->read(0x3008)), 0x200);
	}
	/* INC R4 in the ROM, and then INC R3 in the cache at the same place, from the main processor */
	fresh(i, (const uint8_t *)"\xd4\x00\x01", 3);
	set(0x3006, 0);
	set(0x3008, 0);
	set(0x301e, 0);
	chip->run(sn.clock = sn.chip_at);
	chip->write(0x3030, 0);
	for (unsigned k = 0; k < 16; k++)
		chip->write(0x3100 + k, k ? k > 1 : 0xd3);
	set(0x301e, 0);
	chip->run(sn.clock = sn.chip_at);
	is(i, "a program in the cache that is not the one of the ROM: R3 and R4", (uint32_t)(chip->read(0x3006) << 8 | chip->read(0x3008)), 0x101);
	/* bank 1 has made the cache, then bank 0 comes to another line of it, which is not there yet: INC R4.  Bank 1 has INC R3
	 * at that place, but finds the other one */
	fresh(i, nops, 1);
	memcpy(file + 0x8000, "\x02\x00\x01", 3);
	memcpy(file + 0x8020, "\xd3\x00\x01", 3);
	memcpy(file + 0x20, "\xd4\x00\x01", 3);
	set(0x3006, 0);
	set(0x3008, 0);
	for (unsigned k = 0; k < 3; k++) {
		chip->write(0x3034, k != 1);
		set(0x301e, k ? 0x8020 : 0x8000);
		chip->run(sn.clock = sn.chip_at);
	}
	is(i, "a line from the bank between: R3 and R4", (uint32_t)(chip->read(0x3006) << 8 | chip->read(0x3008)), 2);
	/* the same place in both banks: INC R4 in bank 0, INC R3 in bank 1.  Bank 0 runs, then bank 1, then a jump of bank 0 goes
	 * into the line that is still from bank 1 */
	fresh(i, nops, 1);
	memcpy(file + 0x8000, "\x02\xd3\x00\x01", 4);
	memcpy(file, "\x02\xd4\x00\x01", 4);
	memcpy(file + 0x400, "\x01\xff\x01\x80\x01", 5);
	set(0x301e, 0x8000);
	chip->run(sn.clock = sn.chip_at);
	chip->write(0x3030, 0);
	chip->write(0x3034, 1);
	set(0x3006, 0);
	set(0x3008, 0);
	set(0x301e, 0x8000);
	chip->run(sn.clock = sn.chip_at);
	chip->write(0x3034, 0);
	set(0x301e, 0x8400);
	chip->run(sn.clock = sn.chip_at);
	is(i, "a jump into a line of another bank: R3 and R4", (uint32_t)(chip->read(0x3006) << 8 | chip->read(0x3008)), 0x200);
	/* a loop without an end: 64 lines in advance, but not past the line in which a memory was taken away */
	for (unsigned v = 0; v < 2; v++) {
		cycles(i, (const uint8_t *)"\x05\xfe\x01", 3, 0, 0, 0x18);
		if (v) {
			sn.v = 100;
			chip->write(0x303a, 8);
			chip->write(0x3030, 0);
			chip->write(0x303a, 0x18);
			sn.v = 97;
			set(0x301e, 0x8000);
		}
		at = sn.chip_at - sn.clock;
		is(i, "how far it is ahead", at + 100 > (v ? 3 : 64) * 1364 && at < (v ? 3 : 64) * 1364 + 100, 1);
		is(i, "how long 3030 stays", chip->silent(&(chip_byte_t){ 0x3030, 0x20 }, 1, 1000000), at);
		is(i, "a shorter time", chip->silent(&(chip_byte_t){ 0x3030, 0x20 }, 1, 1000), 1000);
		is(i, "with bit 7 of 3031 set it does not stay", chip->silent(&(chip_byte_t){ 0x3031, 0x80 }, 1, 1000), 0);
		is(i, "nor does R1", chip->silent(&(chip_byte_t){ 0x3002, 0 }, 1, 1000), 0);
		chip->write(0x3030, 0);
		is(i, "without a job it stays", chip->silent(&(chip_byte_t){ 0x3030, 0 }, 1, 1000000), 1000000);
		is(i, "but not if it was another byte before", chip->silent(&(chip_byte_t){ 0x3030, 0x20 }, 1, 1000000), 0);
	}
	/* the size of the RAM */
	is(i, "RAM of 64 KiB", cart.sram_size, 0x10000);
	header[16 + 0x1a] = 0;
	chip->begin();
	is(i, "RAM without the longer header", cart.sram_size, 0x8000);
	memcpy(header + 16, "STAR FOX 2", 10);
	chip->begin();
	is(i, "RAM of Star Fox 2", cart.sram_size, 0x10000);
	memset(header + 16, 0, 10);
	header[16 + 0x1a] = 0x33;
	header[16 - 3] = 7;
	chip->begin();
	is(i, "the second bank of the RAM", (uint32_t)(chip->place(0x712000, 1) - sn.sram), 0x12000);
	header[16 - 3] = 6;
	/* a job that is given up when it is at its end already, though nobody knows it yet; then another one */
	at = cycles(i, nops, sizeof(nops), 0, 0, 0x18);
	chip->write(0x3030, 0);
	set(0x301e, 0x8000);
	is(i, "a job after one that was given up", (sn.chip_at - sn.clock) / 2, at);
	/* states */
	is(i, "its state is fine", (uint32_t)chip->fits(sn.chip), 1);
	for (unsigned part = 0; part < 2; part++) {
		fresh(i, nops, 1);
		at = 0;
		for (unsigned k = 0; k < chip->state; k++) {
			uint8_t was = sn.chip[k];

			sn.chip[k] = part ? 3 : 255;
			at += !chip->fits(sn.chip);
			sn.chip[k] = was;
		}
		is(i, part ? "bytes of a state that must not be 3" : "bytes of a state that must not be 255", at, part ? 21 : 28);
	}
}
/* Star Fox has a chip that is eight times as fast as the real one, no other game has it; and that by the name in the cartridge.
 * Clocks of the machine, so the parts of one count as a whole one */
static void quick(int i)
{
	static const struct { char title[22]; uint8_t is; } games[] = {
		{ "STAR FOX             ", 1 }, { "STAR FOX 2           ", 0 }, { "STARWING             ", 1 }, { "YOSHI'S ISLAND       ", 0 },
		{ "STAR WING            ", 1 }, { "STAR WINGS           ", 0 }, { "STAR FOX             ", 1 }, { "", 0 } };
	/* CACHE; IWT R12, #100; IWT R13, #8007; LOOP; NOP; INC R14; the same loop once more, in the next line, STOP: the ROM is needed
	 * at the beginning and in the middle.  Each loop takes 200 cycles, 50 clocks */
	static const uint8_t loops[] = { 2, 0xfc, 100, 0, 0xfd, 7, 0x80, 0x3c, 1, 0xde, 0xfc, 100, 0, 0xfd, 0x11, 0x80, 1, 0x3c, 1 };
	static uint8_t nops[400];
	uint32_t at;

	memset(nops, 1, sizeof(nops));
	for (unsigned k = 0; k < sizeof(games) / sizeof(games[0]); k++) {
		memcpy(header + 16, games[k].title, 21);
		for (unsigned fast = 0; fast < 2; fast++) {		/* 401 bytes from the ROM, of 6 or 5 clocks */
			cycles(i, nops, sizeof(nops), fast, 0, 0x18);
			at = sn.chip_at;
			is(i, games[k].title, at - 1000, games[k].is ? fast ? 251 : 301 : fast ? 2005 : 2406);
			chip->run(sn.clock = at - 1);
			is(i, "a clock before STOP", (uint32_t)chip->read(0x3030) << 8 | sn.chip_irq, 0x2000);
			chip->run(sn.clock = at);
			is(i, "at STOP", (uint32_t)chip->read(0x3030) << 8 | sn.chip_irq, 1);
		}
		if (!games[k].is)
			continue;
		/* the ROM is taken away in the middle, and comes back 5000 clocks later */
		cycles(i, nops, sizeof(nops), 0, 0, 0x18);
		sn.v = 100;
		sn.clock += 100;
		chip->write(0x303a, 8);
		is(i, "a quick chip stands still, too", sn.chip_waits, 0);
		sn.clock += 5000;
		chip->write(0x303a, 0x18);
		is(i, "a quick chip is as much later, too", sn.chip_at, 1000 + 5000 + 301);
		for (unsigned part = 0; part < 2; part++) {
			cycles(i, loops, sizeof(loops), 0, 0, 0x18);
			sn.clock += part ? 100 : 40;
			chip->write(0x303a, 0x08);
			is(i, "the ROM is taken from a quick chip that needs it, and that does not any more", sn.chip_waits, part);
		}
		/* 64 lines of the machine in advance, as any chip, and not past the line in which a memory was taken away */
		for (unsigned v = 0; v < 2; v++) {
			cycles(i, (const uint8_t *)"\x05\xfe\x01", 3, 0, 0, 0x18);
			if (v) {
				sn.v = 100;
				chip->write(0x303a, 8);
				chip->write(0x3030, 0);
				chip->write(0x303a, 0x18);
				sn.v = 97;
				set(0x301e, 0x8000);
			}
			at = sn.chip_at - sn.clock;
			is(i, "how far a quick chip is ahead", at + 100 > (v ? 3 : 64) * 1364 && at < (v ? 3 : 64) * 1364 + 100, 1);
		}
	}
}
/* States that cannot be: nothing runs, and one byte is another one, as if there were a prefix, a memory that is not ready, or a STOP
 * that nobody has seen.  Then three jobs, which begin with ADD, TO and PLOT: each does something else behind a prefix.  They
 * must do the same in both versions */
static unsigned strange_states(void)
{
	static const uint8_t code[] = { 0x51, 0, 1, 1, 0x12, 0x51, 0, 1, 0x4c, 0x13, 0x31, 0 }, bytes[] = { 1, 2, 16, 128 };
	static uint8_t was[2][STATE + SRAM_MOST];
	unsigned bad = 0;

	for (unsigned k = 0; k < version[0]->state * 4 * 3; k++) {
		unsigned at = k / 12, v = bytes[k / 3 % 4], loaded = 0;

		for (int i = 0; i < 2; i++) {
			fresh(i, code, sizeof(code));
			for (unsigned r = 0; r < 14; r++)
				set(0x3000 + r * 2, 0x1234 + r * 0x1111);
			sn.chip[at] = (uint8_t)v;
			if (!chip->fits(sn.chip))
				break;
			loaded++;
			chip->loaded();
			set(0x301e, 0x8000 + k % 3 * 4);
			for (unsigned more = 0; more < 3 && sn.chip_waits; more++)
				chip->run(sn.clock = sn.chip_at);
			memcpy(was[i], sn.chip, STATE);
			memcpy(was[i] + STATE, sn.sram, cart.sram_size);
			memset(sn.sram, 0, cart.sram_size);
		}
		if (loaded && (loaded == 1 || memcmp(was[0], was[1], STATE + cart.sram_size))) {
			printf("  WRONG byte %u of the state is %u when a job begins at %x: the two versions differ\n", at, v, 0x8000 + k % 3 * 4);
			bad++;
		}
	}
	return bad;
}
/* ---------------------------------------------------------------- the code that the fast version makes */

#ifdef __mips__
/* fx.sh puts this in the place of __builtin___clear_cache().  Only instructions that the console has may come (AGENTS.md; no
 * ext at all), and nothing may run that the instruction cache has not been told of: no difference is seen in qemu */
enum { MADE = 0x80000 / 4 };
static uint32_t told[MADE];			/* what it was when that was said */
static uint32_t *made;				/* the place of told[0] */
static ptrdiff_t made_from = MADE, made_to;
static unsigned spoiled;
static int the_console_has(uint32_t v)
{
	static const uint8_t plain[] = { 4, 6, 7, 8, 9, 10, 11, 16, 18, 24, 25, 33, 35, 36, 37, 38, 39, 42, 43 };
	static const uint8_t others[] = { 2, 3, 4, 5, 6, 7, 9, 10, 11, 12, 13, 14, 15, 32, 33, 35, 36, 37, 40, 41, 43 };
	unsigned op = v >> 26, f = v & 63, t = v >> 16 & 31;

	if (!op)
		return !f || f == 2 || f == 3 ? !(v >> 21 & 31) : memchr(plain, (int)f, sizeof(plain)) && !(v >> 6 & 31);
	return op == 1 ? (t & 15) < 2 : memchr(others, (int)op, sizeof(others)) != NULL;
}
void fx_made(uint32_t *from, uint32_t *to);
void fx_made(uint32_t *from, uint32_t *to)
{
	__builtin___clear_cache((char *)from, (char *)to);
	if (!made)
		made = from - MADE / 2;			/* it is not larger than that */
	for (uint32_t *p = from; p < to; p++) {
		told[p - made] = *p;
		if (!the_console_has(*p) && !spoiled++)
			printf("WRONG: an instruction that the console does not have: %08x\n", *p);
	}
	if (from < to) {
		made_from = from - made < made_from ? from - made : made_from;
		made_to = to - made > made_to ? to - made : made_to;
	}
}
static int all_told(void)
{
	for (ptrdiff_t i = made_from; i < made_to; i++)
		if (made[i] != told[i] && !spoiled++)
			printf("WRONG: code that the instruction cache does not know: %08x\n", made[i]);
	return !spoiled;
}
#else
static int all_told(void) { return 1; }
#endif

/* ---------------------------------------------------------------- slices of every length */

/* What is done at once in the fast version may not go over the end of a slice, or both must do it.  So each of these runs
 * in slices of every length there is between two and three lines, but for the last two, which are seldom or never at a place
 * where a slice may end.  They begin at 8000, and go on for ever */
static const struct { const char *what, *code; uint8_t n, colours; } endless[] = {		/* colours: 303A; 0: 256 */
#define P(what, code) { what, code, sizeof(code) - 1, 0 }
	P("a jump over the end of 16 bytes", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x05\xef\xd3"),
	P("IWT R15 over the end of 16 bytes", "\xde\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\xff\x00\x80\xd3"),
	P("a branch with a prefix over it", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x23\x05\xef\xd3"),
	P("a branch with two prefixes over it", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x10\xb5\x05\xec\x01"),
	P("JMP with two prefixes over it", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x10\x23\x98\xd3"),
	P("JMP with a prefix over it", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x23\x98\xd3"),
	P("IBT behind a jump", "\x41\x31\x01\x05\xfb\xa1"), P("IBT behind a jump and over it", "\x41\x31\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\xff\x00\x80\xa1"),
	P("IBT behind a jump in the cache", "\x02\x31\x01\x05\xfb\xa1"),
	P("IBT over it, in the cache", "\x02\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\xa1\x05\x05\xed\x01"),
	P("RPIX for R15", "\xa0\x01\x3d\x4e\x4c\x1f\x3d\x4c\x01"), P("RPIX for R15 in the cache", "\x02\xa0\x01\x3d\x4e\x4c\x1f\x3d\x4c\x01"),
	P("LM for R15", "\x31\x3d\xff\x00\x10\x01"), P("LM for R15 in the cache", "\x02\x31\x3d\xff\x00\x10\x01"),
	P("LJMP to the byte behind the next", "\xf0\x08\x80\xa8\x01\x3d\x98\x01\x05\xf6\x01"),
	P("the picture is cleared", "\x02\xfc\x40\x00\xf3\x00\x10\x2f\x1d\x33\xd3\x3c\xd3\x05\xf1\x01"),
	P("dots", "\xa0\x35\x4e\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x05\xf2\xd2"), P("dots in the cache", "\x02\xa0\x35\x4e\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x05\xf1\xd2"),
	/* the NOPs: when it begins, the RAM is done with the last dots */
	{ "a surface is filled with dots", "\x02\xa0\x35\x4e\xfc\x43\x00\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01"
	  "\x2f\x1d\x3c\x4c\x05\xe3\xd2", 30, 0x19 },
	/* the colours 0, 1, 2 and so on, line after line: first every second dot is not drawn */
	{ "a surface of two colours", "\x02\xa0\x02\x3d\x4e\xb3\x4e\xd3\xfc\x0b\x00\x2f\x1d\x3c\x4c\x05\xef\xd2", 18, 0x19 },
	/* five rounds of another loop: all of the first 16 bytes have come, but the next ones have not */
	{ "a surface, and its PLOT is in the next 16 bytes", "\x02\xa0\x35\x4e\xac\x05\x2f\x1d\x3c\x01\xac\x43\x01\x2f\x1d\x3c\x4c\xff\x00\x92\xd2", 21, 0x19 },
	{ "a surface over dots that wait", "\x02\xa0\x35\x4e\xa1\x04\x4c\x4c\x4c\x4c\xa1\x00\xfc\x0b\x00\x2f\x1d\x3c\x4c\x05\xef\xd2", 22, 0x19 },
	P("bytes from the ROM", "\xde\xef\x3d\xef\xde\x05\xf9\xde"), P("bytes from the ROM in the cache", "\x02\xde\xef\x3d\xef\xde\x05\xf8\xde"),
	P("out of the cache and back", "\x02\x31\xff\x00\x92\x41"), 
	P("CACHE behind a jump", "\x02\x31\x05\x04\x02\x01\x01\x01\x31\xff\x00\x92\x01"),
	P("R15 shifted, summed and compared, and the flags of it", "\x02\xbf\x03\x24\x04\x01\xbf\x03\x24\x04\xbf\x3d\x55\x24\x04\xbf\x3f\x66\x24\x04\xbf\x3f\x66"
	  "\x0b\x01\x01\xd7\x23\xbf\x0e\x01\x01\xd8\x05\xde\x01"),
	P("IWT behind a jump, and in its number the cache begins", "\x05\x0d\xf1\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x34\x12\x02\x05\xec\x01"),
	P("a jump, and the cache begins behind it", "\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x05\x02\xd3\xd4\x02\x05\xeb\x01"),
	/* line 2 of the cache is there already when the end of line 1 comes; and 9200 empties the cache each time */
#define LINE_2_FIRST "\x02\xff\x2c\x80\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01"
	P("OR for R15 into a line that is there", LINE_2_FIRST "\x1f\xb9\xc4\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x01\x05\xe2\x01"),
	P("a branch with a prefix into it", LINE_2_FIRST "\x23\x05\x03\x01\x01\x01\xff\x00\x92\x01\x01\x01\x01\x01\x05\xe2\x01"),
	P("a prefix for nothing into it", LINE_2_FIRST "\x01\x10\xd3\xff\x00\x92\xde\x01\x01\x01\x01\x01\x01\x01\x05\xe2\x01"),
	/* as in Star Fox, where it draws the map: the prefix behind the branch means nothing to LOOP, the one behind LOOP does to ADD */
	P("a branch to LOOP with a prefix behind it", "\xfc\x05\x00\xfd\x06\x80\x53\x05\x02\x24\x01\x3c\x23\x05\xf1\x01"),
	P("a branch to LOOP with a prefix behind it, in the cache", "\x02\xfc\x05\x00\xfd\x07\x80\x53\x05\x02\x24\x01\x3c\x23\x05\xf0\x01"),
	P("dots, each one read, 500 bytes in the cache", "\x02\xa0\x35\x4e"), P("IBT everywhere", ""),
};
static int every_length(void)
{
	unsigned bad = 0;

	header[16 - 3] = 3;				/* 8 KiB */
	/* the last one has no jump, and all 16 bytes end in the middle of an instruction.  The one before is PLOT, RPIX 166 times
	 * and then a jump.  Both take long, so not every length */
	for (unsigned k = 0; k < sizeof(endless) / sizeof(endless[0]); k++) {
		for (unsigned bank = 0; bank < ROM_SIZE; bank += 0x8000) {
			memset(file + bank, endless[k].n ? 1 : 0xa0, 0x8000);
			memcpy(file + bank, endless[k].code, endless[k].n);
			for (unsigned i = 4; endless[k].n == 4 && i < 502; i++)
				file[bank + i] = i % 3 == 2 ? 0x3d : 0x4c;
			if (endless[k].n == 4)
				memcpy(file + bank + 502, "\xff\x01\x80", 3);
			file[bank + 0x1120] = 0;
			if (endless[k].n)
				memcpy(file + bank + 0x1200, "\x02\xff\x00\x80\x33", 5);
		}
		for (unsigned h = 0; h < 2 * 1364; h += endless[k].n > 4 ? 1 : 17) {
			static uint8_t was[2][STATE + SRAM_MOST];
			uint32_t at[2] = { 0 };

			for (int i = 0; i < 2; i++) {
				chip = version[i];
				if (!h)
					chip->begin();		/* another ROM */
				memset(sn.chip, 0, STATE);
				memset(sn.sram, 0, cart.sram_size);
				chip->power(0);
				sn.clock = sn.h = 0;
				sn.v = 100;
				chip->write(0x3039, h & 1);
				chip->write(0x303a, 0x1b);	/* 256 colours */
				set(0x301e, 0x9100);		/* 32 NOP; a memory is taken in this line */
				chip->write(0x303a, 0);
				chip->write(0x3030, 0);
				chip->write(0x303a, endless[k].colours ? endless[k].colours : 0x1b);
				sn.v = 97;
				sn.h = (int32_t)h / 2;
				set(0x3006, 0x1000);
				set(0x3010, 0x8000);
				set(0x3012, 0x9200);
				set(0x301e, endless[k].n ? 0x8000 : 0x8001);
				for (unsigned slices = 0; slices < 2; slices++) {
					at[i] = at[i] * 0x10001 + sn.chip_at;
					chip->run(sn.clock = sn.chip_at);
				}
				memcpy(was[i], sn.chip, STATE);
				memcpy(was[i] + STATE, sn.sram, cart.sram_size);
			}
			if (at[0] != at[1] || memcmp(was[0], was[1], STATE + cart.sram_size)) {
				printf("  WRONG %s, slices of %u clocks: the two versions differ\n", endless[k].what, 3 * 1364 - h / 2);
				bad++;
				break;
			}
		}
	}
	header[16 - 3] = 6;
	return bad != 0;
}
/* ---------------------------------------------------------------- lines in any order */

/* The third kind: programs in which the next line is often in the cache already when this one ends, with anything over the
 * end: 9000 has CACHE and jumps to the first of 2 to 7 lines, each of them to another one, and the last one to 9200, which begins again */
static void in_lines(void)
{
	unsigned lines = 2 + any(6), at = 0x1001 + any(3);
	uint8_t order[7];

	put = file + 0x1000;
	put_end = put + 16 * 9;
	while (put < put_end) {
		unsigned r = one_in(5) ? 14 : any(14);

		for (unsigned k = one_in(2) ? any(3) : 0; k--;)
			byte(one_in(3) ? 0x3d + any(3) : (one_in(3) ? 0x10 : one_in(2) ? 0x20 : 0xb0) | (one_in(12) ? 15 : one_in(5) ? 14 : any(14)));
		switch (any(16)) {
		case 0: byte(0x30 | any(12)); break;
		case 1: byte(0x40 | any(12)); break;
		case 2: byte(0x90); break;
		case 3: byte(0x4c); break;
		case 4: byte(0xef); break;
		case 5: byte(0xdf); break;
		case 6: byte((one_in(2) ? 0xd0 : 0xe0) | r); break;
		case 7: byte(0xa0 | r); byte(any(256)); break;
		case 8: byte(0x3d + any(3)); byte(0xa0 | r); byte(any(256)); break;
		case 9: byte(one_in(2) ? 0x3d + any(3) : 1); byte(0xf0 | r); byte(any(256)); byte(any(256)); break;
		case 10: byte(0x50 + any(4) * 16 + any(16)); break;
		case 11: byte(0x80 + any(2) * 64 + any(16)); break;
		case 12: byte(one_in(2) ? 0x9f : 0x90 | any(8)); break;
		case 13: byte(5 + any(11)); byte(any(3)); break;
		case 14: byte(0x4e); byte(0x4c); break;
		default: byte(one_in(3) ? 0x4d : 1);
		}
	}
	file[0x1000] = 2;
	for (unsigned k = 0; k < lines; k++)
		order[k] = (uint8_t)(k + 1);
	for (unsigned k = lines; k; k--) {
		unsigned j = any(k), to = 0x1000 + 16 * order[j] + (one_in(3) ? any(4) : 0);

		order[j] = order[k - 1];
		if (one_in(2)) {
			file[at] = 0xff;		/* IWT R15 */
			file[at + 1] = (uint8_t)to;
			file[at + 2] = (uint8_t)(to >> 8 | 0x80);
			file[at + 3] = (uint8_t)(one_in(2) ? 1 : any(256));
		} else {
			file[at] = 5;			/* BRA */
			file[at + 1] = (uint8_t)(to - (at + 2));
			file[at + 2] = (uint8_t)(one_in(2) ? 1 : any(256));
		}
		at = (to & ~15u) + 4 + any(14) + 2 * one_in(3);
	}
	memcpy(file + at, "\xff\x00\x92\x01", 4);
	memcpy(file + 0x1200, "\x02\xff\x00\x90\x01", 5);
}
static int job_in_lines(uint32_t number)
{
	sn.v = (uint16_t)(taken - any(4));
	sn.h = (int32_t)any(1364);
	out(0x3037, one_in(2) ? any(256) : 0xa0);
	out(0x3038, any(64));
	out(0x3039, any(2));
	out(0x303a, 0x18 | (any(256) & 0x27));
	for (unsigned r = 0; r < 15; r++)
		word(0x3000 + r * 2, one_in(2) ? any(65536) : any(256));
	word(0x301e, 0x9000);
	for (unsigned slices = 3 * SHORT; !differ(number); slices--) {
		if (!slices || !sides[0].waits)
			return 0;
		go_on(sides[0].at);
	}
	return 1;
}
int main(int n, char **v)
{
	uint32_t programs_ = n > 1 ? (uint32_t)atoi(v[1]) : 2000, first = n > 2 ? (uint32_t)atoi(v[2]) : 0;
	unsigned bad = 0, kind = 0;

	cart.rom = file;
	cart.size = ROM_SIZE;
	cart.header = header + 16;
	header[16 + 0x1a] = 0x33;
	header[16 - 3] = 6;
	for (int i = 0; i < 2 && SHORT == 1; i++) {	/* that is with slices as they are */
		known(i);
		quick(i);
	}
	if (checks)
		printf("the Super FX beside what is known of it: %u checks, %u wrong\n", checks, wrong);
	if (wrong || strange_states())
		return 1;
	if (!programs_) {
		printf("how many programs?\n");
		return 1;
	}
	for (uint32_t i = first, quick_ = first + programs_; i < quick_ + programs_ / 8 && bad < 3; i++) {
		int same = i != first && i != quick_ && i % 64;

		if (i == quick_)			/* the rest with the quick chip of Star Fox */
			memcpy(header + 16, "STAR FOX             ", 21);
		if (!same) {				/* the same ROM for 64 programs */
			sow(~(i / 64));
			kind = i / 64 % 3;
			dense = kind == 1;
			programs();
		}
		sow(i);
		n_did = 0;
		/* A third of them are like one long game: it is the same cartridge, so all code that was made stays.  So what is
		 * wrong in one of these may need those before it, from a multiple of 64 on */
		same &= !kind;
		if (!same)
			header[16 - 3] = (uint8_t)(5 + any(3));
		if (kind == 2)
			in_lines();
		memset(sides, 0, sizeof(sides));
		for (int k = 0; k < 2; k++) {
			uint32_t was = seed;

			on(k);
			if (!same)
				chip->begin();
			for (unsigned a = 0; a < cart.sram_size; a++)
				sn.sram[a] = (uint8_t)any(256);
			if (dense)
				place();
			seed = k ? seed : was;
			chip->power(0);
			off(k);
		}
		taken = 0;
		if (kind == 2 || (dense && !one_in(3))) {	/* a memory is taken from it in this line: it stops there, and does less ahead */
			sn.v = (uint16_t)(taken = 100 + any(100));
			out(0x303a, 0x18);
			out(0x3030, 0x20);
			out(0x303a, 0);
			out(0x3030, 0);
			out(0x303a, 0x18);
		}
		for (unsigned jobs = kind == 2 ? 1 : 1 + any(4); jobs--;)
			if (kind == 2 ? job_in_lines(i) : job(i)) {
				bad++;
				break;
			}
		if (!all_told())
			return 1;
	}
	memset(header + 16, 0, 21);
	if (!bad && n > 3 && (every_length() || !all_told()))
		return 1;
	printf("random programs for the Super FX: %u, %u with a difference\n", programs_ + programs_ / 8, bad);
	return bad != 0;
}
