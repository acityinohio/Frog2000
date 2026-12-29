/* SPDX-License-Identifier: MIT
 *
 * test/fx.c: random programs for the Super FX, in the simple and in the fast version of chips/fx.c.
 *
 *   fx-test [PROGRAMS [FIRST]]
 *
 * test/fx.sh builds the two versions as fx_simple and fx_fast.  Both get the same cartridge, the same registers and the
 * same work; after each slice of time, and after everything the main processor does in between, all of the state and of the
 * RAM must be the same, and what they ask of the machine, too.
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
static uint8_t file[ROM_SIZE];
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
		if (one_in(15)) {
			DID("the state is loaded");
			for (int i = 0; i < 2; i++) {
				on(i);
				if (!chip->fits(sn.chip)) {
					printf("program %u: its state would be refused\n", number);
					return 1;
				}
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
int main(int n, char **v)
{
	uint32_t programs_ = n > 1 ? (uint32_t)atoi(v[1]) : 2000, first = n > 2 ? (uint32_t)atoi(v[2]) : 0;
	static uint8_t header[80];
	unsigned bad = 0;

	cart.rom = file;
	cart.size = ROM_SIZE;
	cart.header = header + 16;
	header[16 + 0x1a] = 0x33;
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
