/* SPDX-License-Identifier: MIT
 *
 * test/fx.c: random programs for the Super FX, in the simple and in the fast version of chips/fx.c.
 *
 *   fx-test [PROGRAMS [FIRST]]
 *
 * test/fx.sh builds the two versions as fx_simple and fx_fast.  Both get the same cartridge, the same registers and the
 * same work; after each slice of time, and after everything the main processor does in between, all of the state and of the
 * RAM must be the same, and what they ask of the machine, too.
 *
 * Before that both have to give answers that are known: how long instructions take, by the tables of SnesLab and Fullsnes,
 * and what the ports and the memory map do, by Fullsnes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../chip.h"

snes_t sn;
cart_t cart;
const chip_t *chip;
extern const chip_t fx_simple, fx_fast;

enum { ROM_SIZE = 0x20000, STATE = 1024 };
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
static void programs(void)
{
	for (unsigned bank = 0; bank < ROM_SIZE; bank += 0x8000) {
		put = file + bank;
		put_end = put + 0x8000;
		while (put < put_end)
			instruction(0x8000 + (unsigned)(put - file - bank));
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

	if (!bad)
		return 0;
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
static void out(unsigned port, unsigned v)
{
	DID("%04x = %02x", port, v);
	for (int i = 0; i < 2; i++) {
		on(i);
		chip->write(port, (uint8_t)v);
		off(i);
	}
}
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
		sides[0].chip[STATE - 1] ^= 1;
	}
}
static void word(unsigned port, unsigned v)
{
	out(port, v & 255);
	out(port + 1, v >> 8);
}
static int job(uint32_t number)
{
	unsigned slices = 1 + any(6), start;

	sn.v = (uint16_t)any(262);		/* how long the chip may run ahead also depends on where the picture is */
	sn.h = (int32_t)any(1364);

	if (one_in(2))
		out(0x3030, 0);
	out(0x3034, one_in(3) ? 0x40 + any(4) : one_in(60) ? 0x70 : any(8));
	out(0x3037, one_in(2) ? any(256) : 0xa0);
	out(0x3038, any(64));
	out(0x3039, any(2));
	out(0x303a, one_in(40) ? any(256) : 0x18 | (any(256) & 0x27));
	for (unsigned r = 0; r < 15; r++)
		if (one_in(3))
			word(0x3000 + r * 2, one_in(2) ? any(65536) : any(256));
	word(0x3018, 1 + any(40));
	start = one_in(4) ? any(65536) : 0x8000 | any(0x7fff);
	word(0x301a, one_in(8) ? any(65536) : start + any(64));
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
			if (!chip->fits(sides[0].chip)) {
				memcpy(sides[0].chip, good, STATE);
				if (!chip->fits(good)) {
					printf("program %u: its state would be refused\n", number);
					return 1;
				}
			}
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
	static uint8_t b[500];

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
/* Behind CACHE, in a line that is there.  Times are for 10.7 MHz and for 21.4 MHz, with the slow multiplication if the
 * fast one is not named.  For the ROM the tables of SnesLab have a cycle more in LDB, LDW and LM */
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
	{ "INC R14, INC R14, GETC", "\xde\xde\xdf", 0, 0x18, 2 + 3, 2 + 5 }, { "RPIX, 4 colours", "\x3d\x4c", 0, 0x18, 2 + 6, 2 + 10 },
	{ "RPIX, 16 colours", "\x3d\x4c", 0, 0x19, 2 + 12, 2 + 20 }, { "RPIX, 256 colours", "\x3d\x4c", 0, 0x1b, 2 + 24, 2 + 40 },
	{ "COLOR, PLOT and RPIX, 256 colours", "\x4e\x4c\x3d\x4c", 0, 0x1b, 2 + 74, 2 + 122 },
	{ "a row of dots and STW, 16 colours", "\x4e\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x4c\x31", 0, 0x19, 9 + 12, 9 + 20 },
};
static const uint8_t vectors[16] = { 0, 1, 0, 1, 4, 1, 0, 1, 0, 1, 8, 1, 0, 1, 12, 1 };	/* Fullsnes: "GSU Interrupt Vectors" */
static void known(int i)
{
	static const uint8_t number[] = { 0xf5, 0xcd, 0xab, 0x00 };			/* IWT R5; STOP */
	static const uint8_t cache = 2, some[] = { 0xf1, 0x34, 0x12, 0xec, 0x01, 0xd3 };	/* IWT R1; DEC R12; NOP; INC R3 */
	static uint8_t nops[400];
	uint32_t at;
	uint8_t b[16];

	memset(nops, 1, sizeof(nops));
	for (unsigned fast = 0; fast < 2; fast++) {
		int more = fast ? 5 : 3;

		/* 16 bytes from the ROM; what is done in it takes a cycle for each byte later */
		is(i, "a line for the cache", cycles(i, &cache, 1, fast, 0, 0x18) - cycles(i, &cache, 0, fast, 0, 0x18), (uint32_t)(16 * more - 15));
		for (unsigned k = 0; k < sizeof(times) / sizeof(times[0]); k++) {
			unsigned n = (unsigned)strlen(times[k].code), t = fast ? times[k].fast : times[k].slow;

			b[0] = 2;
			memcpy(b + 1, times[k].code, n);
			is(i, times[k].what, cycles(i, b, n + 1, fast, times[k].cfgr, times[k].scmr) - cycles(i, b, 1, fast, times[k].cfgr, times[k].scmr), t);
			if (k < ALONE)				/* outside of the cache each byte takes so much more */
				is(i, times[k].what, cycles(i, b + 1, n, fast, times[k].cfgr, times[k].scmr) - cycles(i, b + 1, 0, fast, times[k].cfgr, times[k].scmr),
				   t + n * (unsigned)(more - 1));
		}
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
	sn.clock = at - 1;
	chip->run(at - 1);
	is(i, "GO a clock before STOP", (uint32_t)chip->read(0x3030) & 0x20, 0x20);
	is(i, "the interrupt a clock before STOP", sn.chip_irq, 0);
	sn.clock = at;
	chip->run(at);
	is(i, "the flags after STOP", (uint32_t)chip->read(0x3030), 0);
	is(i, "the map after STOP", view, 0);
	is(i, "the interrupt at STOP", sn.chip_irq, 1);
	is(i, "3031", (uint32_t)chip->read(0x3031), 0x80);
	is(i, "the interrupt after 3031 was read", sn.chip_irq, 0);
	is(i, "3031 again", (uint32_t)chip->read(0x3031), 0);
	is(i, "R1", (uint32_t)(chip->read(0x3002) | chip->read(0x3003) << 8), 0x1234);
	is(i, "R12", (uint32_t)(chip->read(0x3018) | chip->read(0x3019) << 8), 0x1817);
	is(i, "the ROM is there again", chip->place(0x008000, 0) == file && chip->place(0x400000, 0) == file, 1);
	is(i, "the RAM is there again", chip->place(0x702000, 1) == sn.sram + 0x2000 && chip->place(0x006000, 1) == sn.sram, 1);
	is(i, "nobody writes to the ROM", (uint32_t)(uintptr_t)chip->place(0x008000, 1), 0);
	chip->write(0x3000, 0x77);
	is(i, "a register does not change before its upper byte is written", (uint32_t)chip->read(0x3000), 0x21);
	chip->write(0x3001, 0x66);
	is(i, "a register", (uint32_t)(chip->read(0x3000) | chip->read(0x3001) << 8), 0x6677);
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
	is(i, "and is over so much later", sn.chip_at - at - 5000, (3 + 3 + 33) * 2);
	/* a job of 400 NOP, 1200 cycles: the ROM is taken away in the middle, and comes back 5000 clocks later */
	for (unsigned part = 0; part < 2; part++) {
		cycles(i, nops, sizeof(nops), 0, 0, 0x18);
		is(i, "400 NOP", at = sn.chip_at - sn.clock, 401 * 3 * 2);
		sn.v = 100;
		sn.clock += 700;
		chip->write(0x303a, 8);
		is(i, "it stands still", sn.chip_waits << 8 | (uint32_t)(chip->place(0x008000, 0) == file), 1);
		sn.clock += 5000;
		chip->write(0x303a, 0x18);
		is(i, "it is as much later", sn.chip_at, 1000 + 5000 + at);
		if (part)
			break;
		chip->write(0x3030, 0);				/* or it does not come back, and the job is given up */
		is(i, "given up", sn.chip_waits << 8 | (uint32_t)chip->read(0x3030), 0);
	}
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
	at = 0;
	for (unsigned k = 0; k < chip->state; k++) {
		uint8_t was = sn.chip[k];

		sn.chip[k] = 255;
		at += !chip->fits(sn.chip);
		sn.chip[k] = was;
	}
	is(i, "bytes of a state that must not be 255", at, 26);
}
int main(int n, char **v)
{
	uint32_t programs_ = n > 1 ? (uint32_t)atoi(v[1]) : 2000, first = n > 2 ? (uint32_t)atoi(v[2]) : 0;
	unsigned bad = 0;

	cart.rom = file;
	cart.size = ROM_SIZE;
	cart.header = header + 16;
	header[16 + 0x1a] = 0x33;
	header[16 - 3] = 6;
	for (int i = 0; i < 2; i++)
		known(i);
	printf("the Super FX beside what is known of it: %u checks, %u wrong\n", checks, wrong);
	if (wrong)
		return 1;
	for (uint32_t i = first; i < first + programs_ && bad < 3; i++) {
		if (i == first || !(i % 64)) {		/* the same ROM for 64 programs */
			sow(~(i / 64));
			programs();
		}
		sow(i);
		n_did = 0;
		header[16 - 3] = (uint8_t)(5 + any(3));
		memset(sides, 0, sizeof(sides));
		for (int k = 0; k < 2; k++) {
			uint32_t was = seed;

			on(k);
			chip->begin();
			for (unsigned a = 0; a < cart.sram_size; a++)
				sn.sram[a] = (uint8_t)any(256);
			seed = k ? seed : was;
			chip->power(0);
			off(k);
		}
		for (unsigned jobs = 1 + any(4); jobs--;)
			if (job(i)) {
				bad++;
				break;
			}
	}
	printf("random programs for the Super FX: %u, %u with a difference\n", programs_, bad);
	return bad != 0;
}
