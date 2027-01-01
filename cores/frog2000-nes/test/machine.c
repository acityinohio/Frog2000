/* SPDX-License-Identifier: MIT
 *
 * machine.c: checks ../machine.c with the processor of ../cpu.h and stand-ins for everybody else: a picture chip whose
 * registers only write down who touched them and whose interrupt line follows a plan, a sound part that asks for bytes
 * when the test says so, and a cartridge that sees each access from 6000 on.  What is checked:
 * - the map, mirrors, what an address gives where nobody answers, both data buses;
 * - the DMA of the sprites and of the samples clock by clock, put off by writes, given up, both at once for every clock
 *   in which the second one can begin; what the reads of a stopped processor do to registers and pads;
 * - the pads: order, strobe, runs of reads;
 * - interrupt lines: edge and level, all sources, over the end of a picture;
 * - a picture as a unit of time; power, reset, states, nes_peek().
 * Returns 1 if anything is wrong.  machine_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O1 -Wall -Wextra -o machine machine.c && ./machine
 *
 * Written from: facts/cpu.md, whose numbers stand with the checks; the answers that AccuracyCoin (MIT) has for the two
 * data buses, the strobe, the runs of reads and a sprite DMA that sees registers.  No source of an emulator was read
 * for it.  What is only a decision of ours is marked "open".
 */
#include <stdio.h>
#include "../machine.c"

/* ---- stand-ins ---- */
typedef struct { int32_t clock; uint16_t a; uint8_t v, write; } access_t;
#define MOST 4096
static access_t seen[MOST];			/* what the stand-ins saw: registers and everything from 4020 on */
static unsigned n_seen;
static uint8_t space[0x10000];			/* the cartridge */
static bool silent[32];				/* pieces of 2 KiB at which nobody answers */
static unsigned out_of_step;			/* somebody was not brought up to the clock of an access */

static void note(int32_t clock, unsigned a, uint8_t v, uint8_t write)
{
	if (n_seen < MOST)
		seen[n_seen++] = (access_t){ clock, (uint16_t)a, v, write };
}

uintptr_t nes_rd[32], nes_wr[32];
cart_t cart;
static int32_t cart_at, ppu_at, apu_at, shifted[3];
static unsigned powers, resets, maps, loads;
uint8_t cart_read(uint16_t a, int32_t clock)
{
	uint8_t v = silent[a >> 11] ? nes.cpu.bus : space[a];

	out_of_step += clock != nes.clk || cart_at != clock;
	note(clock, a, v, 0);
	return v;
}
void cart_write(uint16_t a, uint8_t v, int32_t clock)
{
	out_of_step += clock != nes.clk || cart_at != clock;
	note(clock, a, v, 1);
	space[a] = v;
}
void cart_to(int32_t clock) { out_of_step += clock != cart_at + 1; cart_at = clock; }
void cart_rebase(int32_t clocks) { shifted[0] = clocks; cart_at -= clocks; }
void cart_power(void) { powers |= 1; }
void cart_reset(void) { resets |= 1; }
void cart_maps(void) { maps++; }

static uint8_t ppu_gives[8], ppu_steps[8];	/* what each register gives, and what is added with each read */
static int32_t nmi_plan[4][2];			/* active from, until */
static int32_t picture_end = NEVER;
void ppu_to(int32_t clock)
{
	out_of_step += clock != ppu_at + 1;
	ppu_at = clock;
	if (clock >= picture_end)
		nes.ppu.over = 1;
}
uint8_t ppu_read(unsigned reg, int32_t clock)
{
	uint8_t v = ppu_gives[reg];

	out_of_step += clock != nes.clk || ppu_at != clock || reg > 7;
	ppu_gives[reg] = reg == 2 ? v & 0x7f : (uint8_t)(v + ppu_steps[reg]);
	note(clock, 0x2000 + reg, v, 0);
	return v;
}
void ppu_write(unsigned reg, uint8_t v, int32_t clock)
{
	out_of_step += clock != nes.clk || ppu_at != clock || reg > 7;
	note(clock, 0x2000 + reg, v, 1);
}
bool ppu_nmi(int32_t clock)
{
	out_of_step += clock != ppu_at - 1;
	for (unsigned k = 0; k < 4; k++)
		if (clock >= nmi_plan[k][0] && clock < nmi_plan[k][1])
			return true;
	return false;
}
void ppu_rebase(int32_t clocks)
{
	shifted[1] = clocks;
	ppu_at -= clocks;
	nes.ppu.over = 0;
	for (unsigned k = 0; k < 8; k++)
		if (nmi_plan[k / 2][k % 2] != NEVER)
			nmi_plan[k / 2][k % 2] -= clocks;
}
void ppu_power(void) { powers |= 2; }
void ppu_reset(void) { resets |= 2; }
void ppu_loaded(void) { loads++; }
static bool ppu_likes = true;
bool ppu_fits(const ppu_t *p) { return p != &nes.ppu && ppu_likes; }
static bool apu_likes = true;
bool apu_fits(const apu_t *a) { return a != &nes.apu && apu_likes; }
static bool cart_likes = true;
bool cart_fits(const board_t *b) { return b != &nes.board && cart_likes; }

static int32_t irq_plan[3][2];			/* frame counter, samples, cartridge: active from, until */
static uint8_t apu_gives;
static int32_t dmc_clock;			/* when the last byte came */
static uint8_t dmc_byte;
static unsigned dmc_bytes;
static bool dmc_again;				/* the next byte is wanted in the clock behind the first one */
void apu_to(int32_t clock)
{
	out_of_step += clock != apu_at + 1;
	apu_at = clock--;
	if (clock == irq_plan[0][0])		/* stays until it is read */
		nes.apu.seq_irq = 1;
	nes.apu.dmc_irq = clock >= irq_plan[1][0] && clock < irq_plan[1][1];
	nes.board.irq = clock >= irq_plan[2][0] && clock < irq_plan[2][1];
}
uint8_t apu_read(int32_t clock)
{
	uint8_t v = (uint8_t)(apu_gives | nes.apu.seq_irq << 6);

	out_of_step += clock != nes.clk || apu_at != clock;
	nes.apu.seq_irq = 0;
	note(clock, 0x4015, v, 0);
	return v;
}
void apu_write(unsigned reg, uint8_t v, int32_t clock)
{
	out_of_step += clock != nes.clk || apu_at != clock;
	note(clock, 0x4000 + reg, v, 1);
}
void apu_dmc_byte(uint8_t v, int32_t clock)
{
	out_of_step += clock != nes.clk || !is_get(clock);
	dmc_clock = clock;
	dmc_byte = v;
	dmc_bytes++;
	nes.apu.dmc_want = dmc_again ? 2 : 0;
	nes.apu.dmc_when = dmc_again ? clock + 1 : NEVER;
	dmc_again = false;
}
void apu_rebase(int32_t clocks) { shifted[2] = clocks; apu_at -= clocks; }
void apu_power(void) { powers |= 4; }
void apu_reset(void) { resets |= 4; }

/* ---- reports ---- */
static unsigned checks, wrong;
static void check(bool right, const char *what, int number, int got)
{
	checks++;
	if (!right && wrong++ < 30)
		printf("wrong: %s (%d): %d\n", what, number, got);
}
static void same(const char *what, int number, int got, int want)
{
	checks++;
	if (got != want && wrong++ < 30)
		printf("wrong: %s (%d): %d = $%x, not %d = $%x\n", what, number, got, (unsigned)got, want, (unsigned)want);
}

/* ---- a small program at 8000 ---- */
enum { NOP = 0xea };
static void fresh(void)
{
	memset(&nes, 0, sizeof nes);
	memset(space, NOP, sizeof space);
	memset(silent, 0, sizeof silent);
	memset(nes_rd, 0, sizeof nes_rd);
	memset(nes_wr, 0, sizeof nes_wr);
	memset(ppu_gives, 0, sizeof ppu_gives);
	memset(ppu_steps, 0, sizeof ppu_steps);
	for (unsigned k = 0; k < 4; k++)
		nmi_plan[k][0] = nmi_plan[k][1] = NEVER;
	for (unsigned k = 0; k < 3; k++)
		irq_plan[k][0] = irq_plan[k][1] = NEVER;
	cart_at = ppu_at = apu_at = 0;
	apu_gives = 0;
	n_seen = dmc_bytes = 0;
	picture_end = NEVER;
	dmc_clock = -1;
	pads_low = pads_were_low = 0;
	nmi_level = false;
	nes.apu.dmc_when = NEVER;
	nes.cpu.pc = 0x8000;
	nes.cpu.s = 0xff;
	nes.cpu.p = FLAG_I;
	space[0xfffa] = 0; space[0xfffb] = 0x90;
	space[0xfffc] = 0; space[0xfffd] = 0xa0;
	space[0xfffe] = 0; space[0xffff] = 0xb0;
}
#define PROGRAM(...) do { static const uint8_t program_[] = { __VA_ARGS__ }; \
	fresh(); memcpy(space + 0x8000, program_, sizeof program_); } while (0)
static void steps(unsigned n)
{
	while (n--)
		cpu_step();
}
static void sample_at(int32_t clock, unsigned address, uint8_t v)
{
	nes.apu.dmc_want = 2;
	nes.apu.dmc_when = clock;
	nes.apu.dmc_at = (uint16_t)address;
	space[0x8000 | address] = v;
}
/* the accesses that were seen, from the one of a clock on: a row of addresses, 0 ends it, + W for a write */
#define W 0x10000
static void row(const char *what, int number, int32_t clock, const unsigned *want)
{
	unsigned k = 0;

	while (k < n_seen && seen[k].clock < clock)
		k++;
	for (; *want; want++, clock++, k++)
		if (k >= n_seen || seen[k].clock != clock || (seen[k].a | seen[k].write * (unsigned)W) != *want) {
			check(false, what, number, (int)clock);
			return;
		}
	check(true, what, number, 0);
}
#define ROW(what, number, clock, ...) do { static const unsigned want_[] = { __VA_ARGS__, 0 }; \
	row(what, number, clock, want_); } while (0)
static unsigned count(unsigned a)		/* how often: reads of a, writes to a with + W */
{
	unsigned n = 0;

	for (unsigned k = 0; k < n_seen; k++)
		n += (seen[k].a | seen[k].write * (unsigned)W) == a;
	return n;
}
static int pulses(unsigned port)		/* how often a pad moved on that gave nothing but 0 before */
{
	return __builtin_popcount(nes.cpu.shift[port]);
}

/* ---- the map, and nobody there: 15, 16 ---- */
static void map(void)
{
	static uint8_t plain[0x800];

	PROGRAM(0xa9, 0x5a, 0x8d, 0x34, 0x12, 0xad, 0x34, 0x0a);		/* LDA #5A; STA 1234; LDA 0A34 */
	steps(3);
	same("RAM four times", 0, nes.ram[0x234], 0x5a);
	same("RAM four times", 1, nes.cpu.a, 0x5a);
	same("RAM asks nobody", 2, (int)count(0x1234) + (int)count(W | 0x1234), 0);

	PROGRAM(0xa9, 0x5a, 0x8d, 0xfd, 0x3f, 0xad, 0x0a, 0x20, 0x8d, 0x04, 0x40, 0x8d, 0x15, 0x40, 0x8d, 0x17, 0x40,
		0x8d, 0x18, 0x40, 0x8d, 0x1f, 0x40, 0x8d, 0x20, 0x40, 0x8d, 0xff, 0xff);
	ppu_gives[2] = 0xc3;
	steps(10);
	same("3FFD is 2005", 0, (int)count(W | 0x2005), 1);
	same("200A is 2002", 0, (int)count(0x2002), 1);
	same("200A is 2002", 1, nes.cpu.a, 0xc3);
	same("4004", 0, (int)count(W | 0x4004), 1);
	same("4015", 0, (int)count(W | 0x4015), 1);
	same("4017", 0, (int)count(W | 0x4017), 1);
	same("4018", 0, (int)count(W | 0x4018) + (int)count(W | 0x401f), 0);
	same("4020", 0, (int)count(W | 0x4020), 1);
	same("FFFF", 0, (int)count(W | 0xffff), 1);

	PROGRAM(0xad, 0x23, 0x61, 0x8d, 0x24, 0x61);				/* plain memory at 6000 */
	nes_rd[12] = nes_wr[12] = (uintptr_t)plain - 0x6000;
	plain[0x123] = 0x77;
	steps(2);
	same("plain memory", 0, nes.cpu.a, 0x77);
	same("plain memory", 1, plain[0x124], 0x77);
	same("plain memory", 2, (int)count(0x6123) + (int)count(W | 0x6124), 0);
	same("nes_peek()", 0, nes_peek(0x6124), 0x77);
	nes.ram[0x7ff] = 0x66;
	same("nes_peek()", 1, nes_peek(0x1fff), 0x66);
	same("nes_peek()", 2, nes_peek(0x2002) | nes_peek(0x4016) | nes_peek(0x8000), 0);
}

static void open_bus(void)
{
	static const struct { uint8_t code[3], x; uint8_t got; } load[] = {		/* 16.2 */
		{ { 0xad, 0x00, 0x50 }, 0x00, 0x50 }, { { 0xbd, 0x00, 0x50 }, 0x10, 0x50 },
		{ { 0xbd, 0xf0, 0x50 }, 0x20, 0x50 }, { { 0xb1, 0x04, 0x00 }, 0x31, 0x73 },
		{ { 0xbd, 0xf0, 0x3f }, 0x18, 0x99 }, { { 0xad, 0x00, 0x40 }, 0x00, 0x40 },
		{ { 0xad, 0x14, 0x40 }, 0x00, 0x40 }, { { 0xad, 0x18, 0x40 }, 0x00, 0x40 },
		{ { 0xad, 0x1f, 0x40 }, 0x00, 0x40 }, { { 0xad, 0x16, 0x40 }, 0x00, 0x40 },
		{ { 0xbd, 0x01, 0x3f }, 0xff, 0x99 }, { { 0xbd, 0xff, 0x3f }, 0x17, 0xe0 },	/* the two last: below */
	};

	for (unsigned k = 0; k < sizeof load / sizeof *load; k++) {
		fresh();
		memcpy(space + 0x8000, load[k].code, 3);
		for (unsigned piece = 8; piece < 16; piece++)
			silent[piece] = true;
		nes.cpu.x = nes.cpu.y = load[k].x;
		nes.ram[4] = 0xfa;
		nes.ram[5] = 0x73;
		ppu_gives[0] = 0x99;			/* 2000 or 3F08 leaves this on the bus */
		ppu_gives[6] = 0xff;			/* LDA 3FFF,X: a read of 3F16, then 4016 with 1 1 1 in front */
		steps(1);
		same("nobody there", (int)k, nes.cpu.a, load[k].got);
	}
	PROGRAM(0xee, 0x00, 0x50);			/* INC 5000 */
	silent[10] = true;
	steps(1);
	same("INC where nobody is", 0, seen[n_seen - 2].v << 8 | seen[n_seen - 1].v, 0x5051);

	/* 15.3, 19.14: what 4015 gives stays inside.  LDA 40FF,X over a page: 4015, then 4115 */
	PROGRAM(0xbd, 0xff, 0x40);
	silent[8] = true;
	nes.cpu.x = 0x16;
	apu_gives = 0x1f;
	steps(1);
	same("the outer bus does not see 4015", 0, nes.cpu.a, 0x40);
	PROGRAM(0xbd, 0xff, 0x20, 0xad, 0x15, 0x40);
	apu_gives = 0x9f;
	steps(2);
	same("bit 5 of 4015 is that of 40", 0, nes.cpu.a, 0x9f);
	PROGRAM(0xa1, 0x04);				/* a pointer to 4015 with the high byte 40, behind a 60 */
	nes.ram[4] = 0x15; nes.ram[5] = 0x40;
	steps(1);
	same("bit 5 of 4015", 1, nes.cpu.a, 0);
	PROGRAM(0xbd, 0xf5, 0x3f);			/* LDA 3FF5,X, X = 20: the dummy read of 3F15 gives 20 */
	nes.cpu.x = 0x20;
	ppu_gives[5] = 0x20;
	apu_gives = 1;
	steps(1);
	same("bit 5 of 4015", 2, nes.cpu.a, 0x21);
	PROGRAM(0xa9, 0xff, 0x8d, 0x15, 0x40, 0xad, 0x15, 0x40);
	apu_gives = 0xc0;
	steps(3);
	same("bit 5 of 4015", 3, nes.cpu.a, 0xc0);
}

/* ---- sprites: 11 ---- */
static void sprite_dma(void)
{
	for (unsigned odd = 0; odd < 2; odd++) {
		int32_t w = 5, length = odd ? 513 : 514;		/* the write is in clock 5 */
		int32_t from = odd ? 7 : 8;
		bool good = true;

		PROGRAM(0xa9, 0xc1, 0x8d, 0x14, 0x40);
		nes.cpu.odd = (uint8_t)odd;
		for (unsigned k = 0; k < 256; k++)
			space[0xc100 + k] = (uint8_t)(k * 7 + 3);
		steps(2);
		same("the write to 4014", 0, nes.clk, w + 1);
		n_seen = 0;
		steps(1);
		same("sprites", (int)odd, nes.clk, w + length + 3);	/* and the NOP */
		check(is_get(w + length + 1), "sprites: a get clock behind it", 0, 0);	/* 11.3 */
		for (int32_t c = w + 1; c < from; c++)
			good &= seen[c - w - 1].a == 0x8005 && !seen[c - w - 1].write && seen[c - w - 1].clock == c;
		check(good, "sprites: the processor repeats its read", (int)odd, 0);
		for (unsigned k = 0; k < 512; k++) {
			const access_t *s = seen + from - w - 1 + k;

			good &= s->clock == from + (int32_t)k && s->v == (uint8_t)(k / 2 * 7 + 3) &&
				s->write == (k & 1) && s->a == (k & 1 ? 0x2004 : 0xc100 + k / 2);
		}
		check(good, "sprites: read, write", (int)odd, 0);
		same("sprites: then the read that counts", (int)odd, seen[from - w - 1 + 512].a, 0x8005);
		same("sprites: once", (int)odd, (int)n_seen, length + 2);
	}
	PROGRAM(0xee, 0x14, 0x40);			/* INC 4014 reads 40 and writes 40, 41: 11.5 */
	silent[8] = true;
	steps(3);
	same("INC 4014", 0, (int)count(W | 0x2004), 256);
	same("INC 4014", 1, (int)count(0x4100) + (int)count(0x41ff), 2);
	same("INC 4014", 2, (int)count(0x4080), 0);

	PROGRAM(0xa9, 0x20, 0x8d, 0x14, 0x40);		/* page 20: registers of the picture chip, 32 times each */
	steps(3);
	same("page 20", 0, (int)count(0x2007), 32);

	PROGRAM(0xa9, 0x40, 0x8d, 0x14, 0x40);		/* page 40 and the program elsewhere: 14.7 */
	silent[8] = true;
	irq_plan[0][0] = 1;
	nes.cpu.odd = 1;
	steps(3);
	same("page 40", 0, (int)count(0x4015), 0);
	same("page 40", 1, pulses(0) + pulses(1), 0);
	check(nes.apu.seq_irq, "page 40: the flag stays", 0, 0);
	for (unsigned k = 0; k < n_seen; k++)
		if (seen[k].write && seen[k].a == 0x2004 && seen[k].v != NOP) {
			check(false, "page 40 gives what was fetched", (int)k, seen[k].v);
			break;
		}
}

/* The processor is stopped at 4001: registers answer, again and again.  Both tables are measured: AccuracyCoin, "APU
 * Register Activation" */
static void sprites_from_registers(void)
{
	static const uint8_t head[8] = { 0x44, 0x41, 0x40, 0x40, 0x40, 0x40, 0x40, 0x40 };
	unsigned k, bad = 0;

	fresh();
	silent[8] = silent[10] = true;
	nes.cpu.shift[0] = 0xff;
	nes.apu.seq_irq = 1;
	apu_gives = 4;
	nes.cpu.bus = 0x50;
	nes.cpu.sprite_page = 0x50;
	nes.cpu.sprite_dma = 1;
	dma(0x4001);
	for (k = 0; n_seen && k < n_seen; k++)
		if (seen[k].write) {
			unsigned at = bad >> 16, v = at < 0x15 ? 0x50 : at < 0x1d ? head[at - 0x15] : at < 0x35 ? 0x40 :
				(at & 0x1f) == 0x15 ? 4 : (at & 0x1f) == 0x16 ? 1 : 0;

			bad = (bad + 0x10000) | (seen[k].v != v);
		}
	same("registers in page 50", 0, (int)bad, 256 << 16);
	same("registers in page 50: 4015 each 32 bytes", 0, (int)count(0x4015), 8);
	same("registers in page 50: pad 2", 0, pulses(1), 8);

	fresh();
	apu_gives = 4;
	memset(nes.ram + 0x200, 0xff, 128);
	nes.cpu.sprite_page = 2;
	nes.cpu.sprite_dma = 1;
	dma(0x4001);
	for (k = bad = 0; k < n_seen; k++)
		if (seen[k].write) {
			unsigned at = bad >> 16, low = at & 0x1f, v = at < 128 ? 0xff : 0;

			if (low == 0x15)
				v = (v & 0x20) | 4;
			if (low == 0x16 || low == 0x17)		/* open: RAM may win, see there */
				v &= 0xe0;
			bad = (bad + 0x10000) | (seen[k].v != v);
		}
	same("registers in page 2", 0, (int)bad, 256 << 16);
}

/* ---- samples: 12 ---- */
static void sample_dma(void)
{
	/* LDA 8765 alone; the try is at its last clock, number 3: a put clock if odd = 0 */
	PROGRAM(0xad, 0x65, 0x87);
	sample_at(3, 0x1123, 0xab);
	steps(1);
	ROW("samples: 4 clocks", 0, 0, 0x8000, 0x8001, 0x8002, 0x8765, 0x8765, 0x8765, 0x9123, 0x8765);	/* 12.3 */
	same("samples: the byte", 0, dmc_byte << 8 | (int)dmc_bytes, 0xab01);
	same("samples: its clock", 0, dmc_clock, 6);
	same("samples: what the processor gets", 0, nes.cpu.a, NOP);
	PROGRAM(0xad, 0x65, 0x87);
	nes.cpu.odd = 1;
	sample_at(3, 0x1123, 0xab);
	steps(1);
	ROW("samples: 3 clocks", 0, 0, 0x8000, 0x8001, 0x8002, 0x8765, 0x8765, 0x9123, 0x8765);
	PROGRAM(0xad, 0x65, 0x87);				/* one behind the other: each from its halt on */
	sample_at(3, 0x1123, 0xab);
	dmc_again = true;
	steps(1);
	ROW("samples: two", 0, 0, 0x8000, 0x8001, 0x8002, 0x8765, 0x8765, 0x8765, 0x9123,
		0x8765, 0x8765, 0x8765, 0x9123, 0x8765);
	PROGRAM(0xad, 0x65, 0x87);				/* not before its time */
	sample_at(4, 0x1123, 0xab);
	steps(1);
	same("samples: not yet", 0, nes.clk, 4);
	same("samples: not yet", 1, (int)dmc_bytes, 0);

	/* put off by 1, 2, 2, 3 writes: 10.5, 12.4.  first: the first of them; then the halt, for a put and a get try */
	static const struct { uint8_t code[2]; int first, writes; unsigned halt; } late[] = {
		{ { 0x85, 0x10 }, 2, 1, 0x8002 }, { { 0xe6, 0x10 }, 3, 2, 0x8002 }, { { 0x20, 0x00 }, 3, 2, 0x8002 },
		{ { 0x00, 0x00 }, 2, 3, 0xfffe } };
	for (unsigned k = 0; k < 4; k++)
		for (unsigned get = 0; get < 2; get++) {
			bool halt_get = (late[k].writes & 1) ^ get;
			int length = halt_get ? 3 : 4, halt = late[k].first + late[k].writes;

			fresh();
			memcpy(space + 0x8000, late[k].code, 2);
			nes.cpu.odd = (uint8_t)((late[k].first & 1) ^ !get);
			check(is_get(late[k].first) == get, "the test itself", (int)k, 0);
			sample_at(late[k].first, 0x4000, 0x11);
			steps(2);
			same("put off: read in", (int)(k * 2 + get), dmc_clock, halt + length - 1);
			for (int c = 0; c <= length; c++)
				ROW("put off", (int)k, halt + length - 1, 0xc000);
			same("put off: halt at", (int)(k * 2 + get), (int)count(late[k].halt), length);
		}

	/* given up after one clock: 12.6 */
	for (unsigned odd = 0; odd < 2; odd++) {
		PROGRAM(0xad, 0x65, 0x87);
		nes.cpu.odd = (uint8_t)odd;
		sample_at(3, 0x4000, 0x11);
		nes.apu.dmc_want = 3;
		steps(1);
		ROW("given up", (int)odd, 0, 0x8000, 0x8001, 0x8002, 0x8765, 0x8765);
		same("given up: length", (int)odd, nes.clk, 5);
		same("given up: no byte", (int)odd, (int)dmc_bytes, 0);
		check(!nes.apu.dmc_want && nes.apu.dmc_when == NEVER, "given up: over", 0, 0);
	}
	PROGRAM(0x85, 0x10);
	sample_at(2, 0x4000, 0x11);
	nes.apu.dmc_want = 3;
	steps(2);
	same("given up in a write", 0, nes.clk, 5);
	same("given up in a write", 1, nes.apu.dmc_want, 0);
	PROGRAM(0x85, 0x10);					/* but not by a write before it */
	sample_at(3, 0x4000, 0x11);
	nes.apu.dmc_want = 3;
	steps(2);
	same("given up behind a write", 0, nes.clk, 6);

	/* the DMA leaves its byte on the outer bus: 14.10.  The inner one does not see it: "Internal Data Bus" */
	PROGRAM(0xad, 0x00, 0x40);
	sample_at(3, 0x4000, 0x6c);
	steps(1);
	same("a sample on the bus", 0, nes.cpu.a, 0x6c);
	PROGRAM(0xad, 0x15, 0x40);
	sample_at(3, 0x4000, 0x60);
	steps(1);
	same("a sample and bit 5 of 4015", 0, nes.cpu.a, 0);
	PROGRAM(0xad, 0x16, 0x40);
	sample_at(3, 0x4000, 0xbf);
	steps(1);
	same("a sample and bits 7-5 of 4016", 0, nes.cpu.a, 0xa0);
}

/* ---- both at once: 13.2, and the same rules for a try in a get clock ---- */
static void both(void)
{
	for (unsigned odd = 0; odd < 2; odd++) {
		int32_t alone = 6 + (odd ? 513 : 514), last = alone - 1;	/* the write is in clock 5 */

		for (int32_t try = 5; try < alone + 6; try++) {
			bool get;
			int want;
			unsigned good = 0;

			PROGRAM(0xa9, 0xc1, 0x8d, 0x14, 0x40);
			nes.cpu.odd = (uint8_t)odd;
			for (unsigned k = 0; k < 256; k++)
				space[0xc100 + k] = (uint8_t)(k ^ 0x5a);
			get = is_get(try);
			sample_at(try, 0x7654, 0x33);
			steps(5);
			if (get)
				want = try <= last - 3 ? 2 : try == last - 1 ? 1 : 3;
			else
				want = try <= last - 4 ? 2 : try == last - 2 ? 1 : try == last ? 3 : 4;
			if (try == 5 && get != odd)
				continue;
			same("both: clocks more", try - last, nes.clk - alone - 6, want);
			same("both: the sample", try - last, (int)dmc_bytes, 1);
			for (unsigned k = 0; k < n_seen; k++)
				if (seen[k].a == 0x2004)
					good += seen[k].write && seen[k].v == (uint8_t)(good ^ 0x5a);
			same("both: 256 bytes in their order", try - last, (int)good, 256);
			same("both: no read twice", try - last, (int)count(0xc100) + (int)count(0xc1ff), 2);
		}
	}
	/* 13.3, clock by clock.  The write is in clock 5, a get clock; halt 6, first read 7.  The try in 10, a put clock */
	PROGRAM(0xa9, 0xc1, 0x8d, 0x14, 0x40);
	nes.cpu.odd = 1;
	sample_at(10, 0x7654, 0x33);
	steps(3);
	ROW("both", 0, 6, 0x8005, 0xc100, W | 0x2004, 0xc101, W | 0x2004, 0xc102, W | 0x2004, 0xf654, 0x8005, 0xc103,
		W | 0x2004);
	PROGRAM(0xa9, 0xc1, 0x8d, 0x14, 0x40);			/* given up inside: it costs nothing */
	nes.cpu.odd = 1;
	sample_at(10, 0x7654, 0x33);
	nes.apu.dmc_want = 3;
	steps(3);
	same("both, given up", 0, nes.clk, 6 + 513 + 2);
}

/* ---- reads that are repeated: 14 ---- */
static void repeated(void)
{
	for (unsigned odd = 0; odd < 2; odd++) {		/* even: 4 clocks, odd: 3 */
		PROGRAM(0xad, 0x02, 0x20);
		nes.cpu.odd = (uint8_t)odd;
		ppu_gives[2] = 0x80;
		sample_at(3, 0x4000, 0);
		steps(1);
		same("2002 stopped", (int)odd, nes.cpu.a, 0);
		same("2002 stopped", 2 + (int)odd, (int)count(0x2002), odd ? 3 : 4);
		PROGRAM(0xad, 0x07, 0x20);
		nes.cpu.odd = (uint8_t)odd;
		ppu_gives[7] = 0x10;
		ppu_steps[7] = 1;
		sample_at(3, 0x4000, 0);
		steps(1);
		same("2007 stopped", (int)odd, nes.cpu.a, odd ? 0x12 : 0x13);
		PROGRAM(0xad, 0x15, 0x40);
		nes.cpu.odd = (uint8_t)odd;
		nes.apu.seq_irq = 1;
		sample_at(3, 0x4000, 0);
		steps(1);
		same("4015 stopped", (int)odd, nes.cpu.a, 0);
	}
	/* pads: 14.3, 14.6.  The bits of pad 1 are 0 1 0 1 ..., so the one that counts says how often it moved before */
	static const struct { unsigned address, odd, want, port1, port2, given; } pad[] = {
		{ 0x4000, 0, 2, 2, 0, 0x41 }, { 0x4000, 1, 2, 2, 0, 0x41 }, { 0x4000, 0, 3, 1, 0, 0x40 },
		{ 0x4016, 0, 2, 1, 0, 0x40 }, { 0x4016, 1, 2, 1, 0, 0x40 }, { 0x7ff6, 0, 2, 1, 0, 0x40 },
		{ 0x4017, 0, 2, 2, 1, 0x41 }, { 0x4015, 0, 2, 2, 0, 0x41 } };
	for (unsigned k = 0; k < sizeof pad / sizeof *pad; k++) {
		PROGRAM(0xad, 0x16, 0x40);
		nes.cpu.odd = (uint8_t)pad[k].odd;
		nes.cpu.shift[0] = 0xaa;
		nes.apu.seq_irq = 1;
		sample_at(3, pad[k].address, 0x5f);
		nes.apu.dmc_want = (uint8_t)pad[k].want;
		steps(1);
		same("4016 stopped: bit 0", (int)k, nes.cpu.a & 1, pad[k].given & 1);
		same("4016 stopped: port 1", (int)k, nes.cpu.shift[0], pad[k].port1 == 2 ? 0xea : 0xd5);
		same("4016 stopped: port 2", (int)k, pulses(1), (int)pad[k].port2);
		same("4016 stopped: 4015", (int)k, nes.apu.seq_irq, (pad[k].address & 0x1f) != 0x15);
		if (pad[k].want == 2)
			same("4016 stopped: the sample", (int)k, dmc_byte, 0x5f);		/* open: 19.11 */
	}
	PROGRAM(0xad, 0x00, 0x40);				/* "DMC DMA Bus Conflicts": stopped at 4000, sample at C016 */
	nes.cpu.shift[0] = 1;
	sample_at(3, 0x4016, 0xff);
	steps(1);
	same("a pad and a sample on the bus", 0, nes.cpu.a, 0xe1);
	PROGRAM(0xad, 0x00, 0x40);				/* and one at C015 clears the flag, but only the chip sees it */
	apu_gives = 0x1f;
	nes.apu.seq_irq = 1;
	sample_at(3, 0x4015, 0x00);
	steps(1);
	same("4015 and a sample on the bus", 0, nes.cpu.a, 0);
	same("4015 and a sample on the bus", 1, nes.apu.seq_irq, 0);
	PROGRAM(0xad, 0x00, 0x60);				/* stopped elsewhere: no register */
	sample_at(3, 0x4016, 0xff);
	steps(1);
	same("no pad", 0, pulses(0), 0);

	/* PAL: the same clocks, but registers only see the read that counts.  Open: 19.5 */
	PROGRAM(0xad, 0x07, 0x20);
	nes.region = PAL;
	ppu_gives[7] = 0x10;
	ppu_steps[7] = 1;
	sample_at(3, 0x4000, 0);
	steps(1);
	same("PAL: 2007", 0, nes.cpu.a, 0x10);
	same("PAL: 2007", 1, nes.clk, 8);
	PROGRAM(0xad, 0x16, 0x40);
	nes.region = PAL;
	sample_at(3, 0x4017, 0x1f);
	steps(1);
	same("PAL: 4016", 0, pulses(0), 1);
	same("PAL: 4017", 0, pulses(1), 0);
	same("PAL: 4016", 1, nes.cpu.a, 0);
	PROGRAM(0xa9, 0x40, 0x8d, 0x14, 0x40);			/* page 40: the code behind the write, 14.7 */
	nes.region = PAL;
	silent[8] = true;
	nes_rd[16] = (uintptr_t)space;
	steps(3);
	same("PAL: page 40", 0, seen[n_seen - 1].v, NOP);
	PROGRAM(0xad, 0x07, 0x20);				/* Dendy: as NTSC */
	nes.region = DENDY;
	ppu_steps[7] = 1;
	sample_at(3, 0x4000, 0);
	steps(1);
	same("Dendy: 2007", 0, nes.cpu.a, 3);
}

/* ---- the pads: 17 ---- */
static void pads(void)
{
	int got = 0, other = 0;

	fresh();
	nes.cpu.pressed[0] = PAD_A | PAD_SELECT | PAD_LEFT;
	nes.cpu.pressed[1] = PAD_B | PAD_RIGHT;
	nes.cpu.bus = 0x40;
	bus_write(0x4016, 1);
	bus_read(0x8000);
	bus_write(0x4016, 0xfe);				/* only bit 0 counts */
	bus_read(0x8000);
	bus_read(0x8000);
	for (unsigned k = 0; k < 10; k++) {			/* 17.4 */
		got = got << 1 | (bus_read(0x4016) & 1);
		bus_read(0x8000);
	}
	for (unsigned k = 0; k < 10; k++) {			/* 17.5 */
		other = other << 1 | (bus_read(0x4017) & 1);
		bus_read(0x8000);
	}
	same("A, B, Select, Start, up, down, left, right, 1, 1", 0, got, 0x28b);
	same("the other port", 0, other, 0x107);

	fresh();						/* 17.3: the strobe is on */
	nes.cpu.pressed[0] = PAD_A | PAD_START;
	bus_write(0x4016, 1);
	bus_read(0x8000);
	for (unsigned k = got = 0; k < 9; k++) {
		got = got << 1 | (bus_read(0x4016) & 1);
		bus_read(0x8000);
	}
	same("strobe on: always A", 0, got, 0x1ff);
	nes.cpu.pressed[0] = PAD_B;				/* another picture, and the strobe is still on */
	same("strobe on: always A", 1, bus_read(0x4016) & 1, 0);
	bus_write(0x4016, 0);
	bus_read(0x8000);
	bus_read(0x8000);
	got = bus_read(0x4016) & 1;
	bus_read(0x8000);
	same("strobe off: what was there then", 0, got << 1 | (bus_read(0x4016) & 1), 1);

	for (unsigned odd = 0; odd < 2; odd++) {		/* DEC 4016 writes 41 in clock 4 and 40 in clock 5 */
		PROGRAM(0xce, 0x16, 0x40, 0xea);
		nes.cpu.odd = (uint8_t)odd;
		nes.cpu.shift[0] = 0xff;
		steps(2);
		same("a strobe of one clock", (int)odd, nes.cpu.shift[0], odd ? 0xff : 0x00);
	}
	PROGRAM(0xad, 0x16, 0x40, 0xad, 0x16, 0x40);		/* 14.4 */
	steps(2);
	same("LDA 4016 twice", 0, pulses(0), 2);
	PROGRAM(0xfe, 0x16, 0x40);				/* INC 4016,X: dummy read and read */
	nes.cpu.odd = 1;					/* so that the 41 it writes does not strobe yet */
	nes.cpu.shift[0] = 0xaa;
	steps(1);
	same("INC 4016,X", 0, nes.cpu.shift[0], 0xd5);
	PROGRAM(0x1f, 0x16, 0x40);				/* SLO 4016,X: twice the same bit */
	nes.cpu.shift[0] = 0xfe;
	nes.cpu.a = 0;
	steps(1);
	same("SLO 4016,X", 0, nes.cpu.a & 2, 0);
}

/* ---- interrupt lines: 9 ---- */
static unsigned entries(unsigned vector) { return count(vector); }
static void lines(void)
{
	fresh();						/* a long level is one NMI, two are two */
	nmi_plan[0][0] = 5; nmi_plan[0][1] = 100;
	nmi_plan[1][0] = 101; nmi_plan[1][1] = 102;
	steps(80);
	same("edges of the NMI", 0, (int)entries(0xfffa), 2);
	for (int32_t c = 4; c < 8; c++) {			/* NOPs in clocks 4-5, 6-7: 9.4 */
		fresh();
		nmi_plan[0][0] = c; nmi_plan[0][1] = c + 1;
		steps(20);
		for (unsigned k = 0; k < n_seen; k++)
			if (seen[k].a == 0xfffa)
				same("the NMI comes at", c, seen[k].clock, (c + 1) / 2 * 2 + 2 + 5);
	}
	for (unsigned who = 0; who < 3; who++) {		/* 9.10 */
		fresh();
		nes.cpu.p = 0;
		irq_plan[who][0] = 6;
		irq_plan[who][1] = 7;
		nes.cpu.p = who ? 0 : FLAG_I;
		steps(4);
		if (!who) {					/* stays until it is read: a level */
			same("IRQ with I = 1", 0, (int)entries(0xfffe), 0);
			nes.cpu.p = 0;
			steps(2);
		}
		steps(1);
		same("IRQ", (int)who, (int)entries(0xfffe), 1);
		if (who) {
			nes.cpu.p = 0;
			steps(5);
			same("IRQ: a level that is over", (int)who, (int)entries(0xfffe), 1);
		}
	}
	fresh();						/* a level of one clock in the wrong clock is not seen: 9.3 */
	nes.cpu.p = 0;
	irq_plan[1][0] = 7;
	irq_plan[1][1] = 8;
	steps(6);
	same("IRQ for a last clock", 0, (int)entries(0xfffe), 0);
	PROGRAM(0xad, 0x00, 0x60);				/* lines are watched in the clocks of a DMA, too: 19.2, 9.2 */
	sample_at(3, 0x4000, 0);
	nmi_plan[0][0] = 4; nmi_plan[0][1] = 5;
	nes.cpu.odd = 0;
	steps(2);
	same("NMI in a DMA", 0, (int)entries(0xfffa), 1);
}

/* ---- a picture ---- */
static unsigned traced;
static void trace(void) { traced++; }
static void pictures(void)
{
	PROGRAM(0x4c, 0x00, 0x80);				/* JMP 8000: 3 clocks each */
	picture_end = 300;
	nes_trace = trace;
	nes_frame();
	same("a picture ends at once", 0, shifted[0], 300);
	same("before each instruction", 0, (int)traced, 100);
	PROGRAM(0x4c, 0x00, 0x80);
	picture_end = 301;
	nmi_plan[0][0] = 302; nmi_plan[0][1] = 400;		/* the last clock */
	traced = 0;
	nes_frame();
	nes_trace = NULL;
	same("a picture ends with an instruction", 0, shifted[0], 303);
	same("before each instruction", 1, (int)traced, 101);
	check(shifted[1] == 303 && shifted[2] == 303, "the same for everybody", 0, shifted[1]);
	same("a picture begins with 0", 0, nes.clk, 0);
	same("get and put go on", 0, nes.cpu.odd, 1);
	check(nes.cpu.nmi_late && !nes.cpu.take, "an NMI in the last clock", 0, nes.cpu.take);
	picture_end = 300;
	n_seen = 0;
	nes_frame();
	same("it comes in the next picture, once", 0, (int)entries(0xfffa), 1);
	same("get and put go on", 1, nes.cpu.odd, (1 + shifted[0]) & 1);

	PROGRAM(0x4c, 0x00, 0x80);				/* a line that stays active over the end of a picture */
	nmi_plan[0][0] = 100; nmi_plan[0][1] = 900;
	for (unsigned k = 0; k < 2; k++) {
		picture_end = 300;
		nes_frame();
	}
	same("one NMI in two pictures", 0, (int)entries(0xfffa), 1);

	PROGRAM(0x4c, 0x00, 0x80);				/* stopped: pictures go on */
	space[0x8000] = 0x02;
	picture_end = 50;
	nes_frame();
	same("a processor that stopped", 0, shifted[0], 50);
	check(nes.cpu.jammed, "a processor that stopped", 1, 0);
	picture_end = 60;
	sample_at(7, 0x4000, 0x12);
	nes_frame();
	same("samples go on", 0, (int)dmc_bytes, 1);
	PROGRAM(NOP);						/* a picture forgets that a pad was being read */
	nes.cpu.pc = 0x4016;
	pads_were_low = 1;
	picture_end = 1;
	nes_frame();
	same("a new pulse", 0, pulses(0), 1);
}

/* ---- power, reset, states ---- */
static void power(void)
{
	nes_t n;

	fresh();
	nes.ram[5] = 9;
	nes.cpu.a = 9;
	cart.region = DENDY;
	maps = 0;
	nes_power();
	check(powers == 7 && maps >= 1, "power for everybody", 0, (int)powers);
	same("the region", 0, nes.region, DENDY);
	same("RAM", 0, nes.ram[3], 0);				/* 4.5 */
	same("RAM", 0, nes.ram[0x7fc], 0xff);
	check(is_get(0), "the first clock", 0, 0);		/* open: 19.13 */
	cart_at = ppu_at = apu_at = 0;
	steps(1);
	ROW("the first clocks", 0, 5, 0xfffc, 0xfffd);
	check(nes.cpu.pc == 0xa000 && nes.cpu.s == 0xfd && nes.cpu.p == FLAG_I && !nes.cpu.a && !nes.cpu.x && !nes.cpu.y,
		"the processor at power on", 0, nes.cpu.s);	/* 4.1 */
	same("7 clocks", 0, nes.clk, 7);

	PROGRAM(0xa9, 0x33, 0x8d, 0x14, 0x40);
	nes.ram[0x1fe] = 0x44;
	steps(2);
	nes.cpu.jammed = 1;
	nes_reset();
	check(resets == 7, "reset for everybody", 0, (int)resets);
	steps(1);
	check(nes.cpu.pc == 0xa000 && nes.cpu.s == 0xfc && nes.cpu.a == 0x33 && nes.ram[0x1fe] == 0x44 && !nes.cpu.jammed,
		"the processor behind a reset", 0, nes.cpu.s);
	same("no sprites behind a reset", 0, (int)count(W | 0x2004), 0);

	maps = loads = 0;
	nes_loaded();
	check(maps == 1 && loads == 1, "a state was loaded", 0, 0);

	nes.clk = 0;
	n = nes;
	check(nes_fits(&n), "a good state", 0, 0);
	n.cpu.take = 4;
	check(!nes_fits(&n), "a bad state", 0, 0);
	n = nes;
	n.region ^= 1;
	check(!nes_fits(&n), "a bad state", 1, 0);
	n = nes;
	n.clk = 1;
	check(!nes_fits(&n), "a bad state", 2, 0);
	n = nes;
	n.cpu.p |= FLAG_B;
	check(!nes_fits(&n), "a bad state", 3, 0);
	n = nes;
	n.cpu.strobe = 2;
	check(!nes_fits(&n), "a bad state", 4, 0);
	n = nes;
	ppu_likes = false;
	check(!nes_fits(&n), "a bad state", 5, 0);
	ppu_likes = true;
	apu_likes = false;
	check(!nes_fits(&n), "a bad state", 6, 0);
	apu_likes = true;
	cart_likes = false;
	check(!nes_fits(&n), "a bad state", 7, 0);
	cart_likes = true;
}

int main(void)
{
	map();
	open_bus();
	sprite_dma();
	sprites_from_registers();
	sample_dma();
	both();
	repeated();
	pads();
	lines();
	pictures();
	power();
	check(!out_of_step, "everybody is at the clock of the access", 0, (int)out_of_step);
	printf("%u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
