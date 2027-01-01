/* SPDX-License-Identifier: MIT
 *
 * z80_mips.c [ROUNDS [SEED [LIST.bin...]]]: the Z80 in assembly (../z80_mips.py) beside the one in C (../z80.h).
 *
 * Both run from the same state up to the same clock, in ../machine.c.  Then all of these must be the same: registers,
 * clocks and everything else of md, the memory of the Z80, the work memory of the 68000, and each call to the sound
 * chips, the picture chip and the cartridge with its value and its clock.  The status of the FM chip is the
 * exception: how often it is asked for may differ, and only what the program makes of it counts.  But reads behind
 * the clock at which the Z80 has to be are compared, because they move the sound on, and a write of the 68000 can
 * come next that is earlier.
 *
 * - instructions: each operation byte behind each prefix, with random registers that often point to where something
 *   ends or begins, for one to some instructions
 * - rows: a thousand instructions of one byte and 4 clocks, and then one of two bytes and 8 clocks: so many fetches as
 *   the assembly can count at most
 * - looks: a waiting loop, somewhere in it a look for loops begins, and a flag or an interrupt comes in the round
 *   that is looked at or soon behind it
 * - programs: random ones, with waiting loops of all kinds, for up to a picture at a time.  In between the test does
 *   what the 68000 could do: another value in the memory, an interrupt, DMA, another bank
 * - long: some of them for up to a second at once, as a state could ask for
 * - lists: those of SingleStepTests/z80 as z80.py converts them (z80.c compares z80.h with them).  Their addresses go
 *   over 64 KiB of memory, which this machine does not have.  Cases that stay in the first 8 KiB and read no port are
 *   compared with the list itself, the others are only starting points for both.
 *
 * The assembly is built with COUNT=1 for this: it counts at each of its labels.  A label that nobody came to is a
 * mistake of the test, and is reported as one.  z80_mips.sh builds and runs it, z80_mips_mutants.txt has mistakes
 * that it must find.  No source of an emulator was read for it.
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include "../machine.c"

/* ---------------------------------------------------------------- chance */

static uint32_t seed = 1;
static uint32_t rnd(void)
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed * 0x9e3779b1u >> 3;
}
static unsigned below(unsigned n) { return rnd() % n; }
static int one_in(unsigned n) { return rnd() % n == 0; }

/* ---------------------------------------------------------------- the stand-ins: they write down who called them */

typedef struct { uint32_t what, a, v, clock; } call_t;
enum { FM_W = 1, FM_R, PSG_W, VDP_R, VDP_W, VDP_TO, CART_R, CART_W };
#define CALLS 8192
static call_t call[2][CALLS];
static unsigned calls[2], who;
static void note(uint32_t what, uint32_t a, uint32_t v, uint32_t clock)
{
	if (calls[who] < CALLS)
		call[who][calls[who]] = (call_t){ what, a, v, clock };
	calls[who]++;
}

/* the FM chip: a flag for each of two timers, and "busy" behind a write.  Of the registers only 24 to 27 in the lower
 * half have to do with the flags; test/fm.c looks whether that is so in the real one */
static struct { uint32_t timer[2], busy; uint16_t address; uint8_t was; } chip;
static uint32_t asked;				/* the clock of the last read */
static uint32_t apart;				/* and how long the one before it was ago */
static uint32_t turn;				/* the clock up to which the Z80 has to go */
static uint8_t status(uint32_t now)
{
	return (uint8_t)(chip.was | md_past(now, chip.timer[0]) | md_past(now, chip.timer[1]) << 1 |
			 !md_past(now, chip.busy) << 7);
}
uint8_t sound_fm_read(unsigned port, uint32_t now)
{
	if (!md_past(turn, now))
		note(FM_R, port, 0, now);
	apart = now - asked;
	asked = now;
	return status(now);
}
uint32_t sound_fm_same(uint32_t now)
{
	uint32_t until = now + 0x1000000;

	if (!md_past(now, chip.busy) && md_past(until, chip.busy))
		until = chip.busy;
	for (int i = 0; i < 2; i++)
		if (!md_past(asked, chip.timer[i]) && md_past(until, chip.timer[i]))
			until = chip.timer[i];
	return until;
}
void sound_fm(unsigned port, uint8_t v, uint32_t now)
{
	note(FM_W, port, v, now);
	if (!(port & 1)) {
		chip.address = (uint16_t)((port & 2) << 7 | v);
		return;
	}
	chip.busy = now + 1344;
	if (chip.address >> 2 == 0x24 >> 2 && v & 16)
		chip.timer[v & 1] = now + v * 97u;
	else if (chip.address >> 2 == 0x24 >> 2)
		chip.was = v & 3;
}
void sound_psg(uint8_t v, uint32_t now) { note(PSG_W, 0, v, now); }
void sound_fm_reset(uint32_t now) { (void)now; }
void sound_power(void) {}
void sound_to(uint32_t clock) { (void)clock; }

/* the cartridge: 1 MiB of plain program, and something else behind it */
cart_t cart;
static uint16_t rom[0x80000 + 8];
uint16_t cart_read(uint32_t a)
{
	if (a >= cart.plain)
		note(CART_R, a, 0, md.z80_clock);
	return a < 0x100000 ? rom[a >> 1] : (uint16_t)(a * 7);
}
void cart_write(uint32_t a, uint16_t v, unsigned lanes) { note(CART_W, a | (uint32_t)lanes << 24, v, md.z80_clock); }
void cart_power(void) {}
const uint16_t *cart_piece(uint32_t a, uint32_t *hole) { (void)a, *hole = 0; return NULL; }	/* nothing plain behind it */
void cart_port(uint32_t a, uint8_t v) { (void)a, (void)v; }

/* the picture chip: an access can take longer, and can begin a DMA */
void vdp_power(void) {}
void vdp_to(uint32_t clock) { note(VDP_TO, 0, 0, clock); }
uint16_t vdp_read(unsigned port)
{
	note(VDP_R, port, md.open_bus, md.z80_clock);
	if (port & 4)
		md.clock += 100;
	return (uint16_t)(port * 0x1357 + 0x4321);
}
void vdp_write(unsigned port, uint16_t v)
{
	note(VDP_W, port, v, md.z80_clock);
	if (port & 4)
		md.clock += 200;
	if (v & 1)
		bus_taken(md.clock, md.clock + (v & 0xff) * 16);
	if (v & 2) {
		md.z80_int = 1;
		md.z80_int_end = md.z80_clock + 3000 + (v & 0xff) * 4;
	}
}
unsigned vdp_level(void) { return 0; }
void vdp_taken(unsigned level) { (void)level; }
void vdp_loaded(void) {}
void vdp4_loaded(void) {}
void sms_power(void) {}
void sms_reset(void) {}
void sms_frame(void) {}
uint8_t pads_read(unsigned a) { (void)a; return 0; }
void pads_write(unsigned a, uint8_t v) { (void)a, (void)v; }
void pads_power(void) {}
void pads_frame(void) {}

/* ---------------------------------------------------------------- both, from the same state */

#define PART offsetof(md_t, zram)			/* what is compared: from here ... */
#define SIZE (offsetof(md_t, sram) - PART)		/* ... to the battery memory */
typedef struct {
	uint8_t part[SIZE];
	__typeof__(dma) dma;
	unsigned dmas;
	__typeof__(chip) chip;
} world_t;
static world_t before, fast;
static uint16_t ram_before[0x8000], ram_fast[0x8000];
static unsigned long slices, wrong, steps;
static char doing[200];

static void keep(world_t *w)
{
	memcpy(w->part, (uint8_t *)&md + PART, SIZE);
	memcpy(w->dma, dma, sizeof dma);
	w->dmas = dmas;
	w->chip = chip;
}
static void back(const world_t *w)
{
	memcpy((uint8_t *)&md + PART, w->part, SIZE);
	memcpy(dma, w->dma, sizeof dma);
	dmas = w->dmas;
	chip = w->chip;
}
static void count_step(void) { steps++; }
static void late(int signal)
{
	(void)signal;
	printf("WRONG: %s: it does not come back.  Clock %u, PC %04x, code:", doing, (unsigned)md.z80_clock, md.z80.pc);
	for (unsigned i = 0; i < 12; i++)
		printf(" %02x", md.zram[(md.z80.pc + i) & 0x1fff]);
	printf("\n");
	exit(1);
}

static void show(const char *name, const z80_t *c, uint32_t clock)
{
	printf("  %-8s PC %04x SP %04x AF %04x BC %04x DE %04x HL %04x IX %04x IY %04x WZ %04x", name, c->pc, c->sp, c->af,
	       c->bc, c->de, c->hl, c->ix, c->iy, c->wz);
	printf(" AF' %04x BC' %04x DE' %04x HL' %04x\n", c->af2, c->bc2, c->de2, c->hl2);
	printf("           I %02x R %02x IFF %x%x IM %x halted %x ei %x ldair %x", c->i, c->r, c->iff1, c->iff2, c->im,
	       c->halted, c->ei, c->ldair);
	printf(" q %02x lastq %02x nmi %x prefix %02x clock %u\n", c->q, c->lastq, c->nmi, c->prefix, (unsigned)clock);
}
/* the Z80 up to a clock, by both; returns 1 if they agree.  Afterwards md is as the one in C has it */
static int slice(uint32_t clock)
{
	uint16_t detours = md.detours;
	int ram, bad = 0;
	unsigned at = 0;

	turn = clock;
	keep(&before);
	calls[0] = calls[1] = 0;
	who = 0;
	md_trace_z80 = NULL;
	if (slices % 256 == 0 || clock - md.z80_clock > 1000000)
		alarm(20);
	z80_to(clock);
	keep(&fast);
	ram = md.detours != detours;
	if (ram) {
		memcpy(ram_fast, md.ram, sizeof md.ram);
		memcpy(md.ram, ram_before, sizeof md.ram);
	}
	back(&before);
	who = 1;
	md_trace_z80 = count_step;		/* z80_run() asks z80.h for each step then */
	z80_to(clock);
	slices++;
	if (memcmp(fast.part, (uint8_t *)&md + PART, SIZE)) {
		while (fast.part[at] == ((uint8_t *)&md + PART)[at])
			at++;
		bad = 1;
	} else if (fast.dmas != dmas || memcmp(&fast.chip, &chip, sizeof chip) ||
		   (ram && memcmp(ram_fast, md.ram, sizeof md.ram))) {
		bad = 2;
	} else if (calls[0] != calls[1] || memcmp(call[0], call[1], (calls[0] < CALLS ? calls[0] : CALLS) * sizeof(call_t))) {
		bad = 3;
	}
	if (ram)
		memcpy(ram_before, md.ram, sizeof md.ram);
	if (!bad)
		return 1;
	if (wrong++ < 8) {
		static const char *const what[] = { "", "md differs", "DMA, FM or work memory differ", "the calls differ" };
		static md_t b, f;

		memcpy((uint8_t *)&b + PART, before.part, SIZE);
		memcpy((uint8_t *)&f + PART, fast.part, SIZE);
		printf("WRONG: %s: %s", doing, what[bad]);
		if (bad == 1)
			printf(" at zram + %x: %02x, not %02x", at, fast.part[at], ((uint8_t *)&md + PART)[at]);
		printf(".  To clock %u; bank %03x, interrupt %u until %u, %u DMA\n", (unsigned)clock, b.z80_bank, b.z80_int,
		       (unsigned)b.z80_int_end, before.dmas);
		show("from", &b.z80, b.z80_clock);
		show("assembly", &f.z80, f.z80_clock);
		show("C", &md.z80, md.z80_clock);
		printf("  code:");
		for (unsigned i = 0; i < 12; i++)
			printf(" %02x", b.zram[(b.z80.pc + i) & 0x1fff]);
		printf("\n");
		for (unsigned i = 0; bad == 3 && i < CALLS; i++)
			if (memcmp(&call[0][i], &call[1][i], sizeof(call_t))) {
				const call_t *x = &call[0][i], *y = &call[1][i];

				printf("  call %u of %u and %u: %u %x %x at %u, not %u %x %x at %u\n", i, calls[0], calls[1], x->what,
				       x->a, x->v, (unsigned)x->clock, y->what, y->a, y->v, (unsigned)y->clock);
				break;
			}
	}
	return 0;
}

/* ---------------------------------------------------------------- random states */

static unsigned address(void)
{
	unsigned k = below(100);

	if (k < 45)
		return 0x1000 + below(64);
	if (k < 55)
		return below(0x2000);
	if (k < 60)
		return 0x1ffc + below(8);
	if (k < 63)
		return 0x2000 + below(0x2000);
	if (k < 75)
		return 0x4000 + below(4);
	if (k < 77)
		return 0x3ffc + below(0x2008);
	if (k < 79)
		return 0x6000;
	if (k < 81)
		return 0x5ffe + below(0x1f04);
	if (k < 84)
		return 0x7f11;
	if (k < 86)
		return 0x7f00 + below(0x100);
	if (k < 96)
		return 0x8000 + below(0x8000);
	return k < 98 ? (0xfff8 + below(16)) & 0xffff : below(0x10000);
}
/* what the machine can do between two turns of the Z80 */
static void events(void)
{
	uint32_t now = md.z80_clock;

	md.clock = now + below(1000);
	if (one_in(3)) {
		md.z80_int = 1;
		md.z80_int_end = now + (one_in(2) ? below(8000) - 1000 : below(300000));
	}
	if (one_in(4)) {
		uint32_t t = now + below(3000) - 1000;

		dmas = 0;
		for (unsigned n = 1 + below(3); n--;) {
			uint32_t to = t + below(one_in(2) ? 200 : 9000);

			bus_taken(t, to);
			t = to + below(3000);
		}
	}
	md.open_bus = (uint16_t)rnd();
	if (one_in(3))
		md.z80_bank = (uint16_t)(one_in(3) ? below(0x200) : one_in(3) ? 0x1f : below(0x21));
	if (one_in(3))
		chip.timer[below(2)] = now + below(one_in(2) ? 400 : 200000);
	if (one_in(2) && apart && apart < 20000) {	/* a loop asks again and again: just when it asks, or a clock off */
		uint32_t t = asked + apart * (1 + below(one_in(2) ? 30 : 400)) + (one_in(3) ? 15 * (below(3) - 1) : 0);

		if (one_in(4)) {
			md.z80_int = 1;
			md.z80_int_end = t + MCLK_LINE;
		} else {
			chip.timer[below(2)] = t;
		}
	}
	if (one_in(4))
		chip.busy = now + below(1400);
	if (one_in(4))
		chip.was = (uint8_t)(below(4));
	if (one_in(4))
		chip.address = (uint16_t)(0x20 + below(12) + (one_in(4) ? 0x100 : 0));
	if (one_in(2)) {			/* a look for a loop is due */
		z80_fast.next = now + below(one_in(2) ? 1 : 3000);
		z80_fast.wait = 1 + below(2000);
	}
}
static void registers(void)
{
	z80_t *c = &md.z80;

	memset(c, 0, sizeof *c);
	c->af = (uint16_t)rnd();
	c->bc = (uint16_t)(one_in(4) ? below(0x300) : address());
	c->de = (uint16_t)address();
	c->hl = (uint16_t)address();
	c->ix = (uint16_t)(address() + below(3) - 1);
	c->iy = (uint16_t)address();
	c->af2 = (uint16_t)rnd();
	c->bc2 = (uint16_t)rnd();
	c->de2 = (uint16_t)address();
	c->hl2 = (uint16_t)address();
	c->sp = (uint16_t)(one_in(4) ? address() : 0x1f00 + below(0x100));
	c->wz = (uint16_t)rnd();
	c->i = (uint8_t)rnd();
	c->r = (uint8_t)rnd();
	c->iff1 = (uint8_t)below(2);
	c->iff2 = one_in(4) ? (uint8_t)below(2) : c->iff1;
	c->im = (uint8_t)(one_in(3) ? below(3) : 1);
	c->ei = one_in(8);
	c->ldair = one_in(8);
	c->q = one_in(2) ? c->f : one_in(20) ? (uint8_t)rnd() : 0;
	c->nmi = one_in(200);
	c->halted = one_in(200);
	c->prefix = one_in(200) ? 0xdd : 0;
	md.z80_bus = md.z80_reset = 0;
}

/* ---------------------------------------------------------------- instructions */

static void instructions(unsigned rounds)
{
	static const uint8_t prefix[5] = { 0, 0xcb, 0xed, 0xdd, 0xfd };
	static const char *const name[7] = { "", "CB", "ED", "DD", "FD", "DD CB d", "FD CB d" };
	for (unsigned i = 0; i < 0x2000; i++)
		md.zram[i] = (uint8_t)rnd();
	for (unsigned k = 0; k < 7; k++)		/* the last two: DD CB and FD CB */
		for (unsigned op = 0; op < 256; op++)
			/* RRD and RLD more often: they matter with the status of a busy FM chip, too */
			for (unsigned r = 0; r < rounds * (k == 2 && (op & 0xf7) == 0x67 ? 50 : 1); r++) {
				unsigned pc = one_in(16) ? 0x1ae0 + below(0x30) : one_in(16) ? 0x1fe0 + below(0x20) :
					      one_in(32) ? address() : below(0x1ff0), at = pc;

				for (unsigned i = 0; i < 8; i++)
					md.zram[below(0x2000)] = (uint8_t)rnd();
				registers();
				events();
				md.z80.pc = (uint16_t)pc;
#define PUT(v) (md.zram[at++ & 0x1fff] = (uint8_t)(v))
				if (one_in(4))
					PUT(0x80 + below(0x40));	/* writes F */
				else if (one_in(4))
					PUT(0x40 + below(8));		/* does not */
				if (k)
					PUT(k < 5 ? prefix[k] : k == 5 ? 0xdd : 0xfd);
				if (k >= 5) {
					PUT(0xcb);
					PUT(rnd());
				}
				PUT(op);
				if (one_in(3)) {			/* its number: a likely address */
					unsigned a = address();

					PUT(a);
					PUT(a >> 8);
				}
				if (one_in(3))
					PUT(one_in(2) ? 0x37 : 0x3f);
#undef PUT
				snprintf(doing, sizeof doing, "instruction %s %02x", name[k], op);
				for (unsigned n = 1 + below(2); n--;)
					slice(md.z80_clock + 1 + (one_in(2) ? 0 : below(700)));
			}
}

/* ---------------------------------------------------------------- programs */

static unsigned at;				/* where the next byte goes */
static unsigned start[512], starts;		/* where instructions begin */
static void put(unsigned v) { md.zram[at++ & 0x1fff] = (uint8_t)v; }
static void put2(unsigned v) { put(v); put(v >> 8); }
static unsigned somewhere(void) { return starts ? start[below(starts)] : 0x40; }
static unsigned cell(void) { return one_in(12) ? address() : 0x1000 + below(24); }	/* few: they are read again */
static const uint8_t cond[4] = { 0x00, 0x08, 0x10, 0x18 };

/* one instruction or two that a waiting loop could have; quiet: nothing that ends the look for one */
static void harmless(int quiet)
{
	static const uint8_t one[] = {
		0x00, 0xb7, 0xa7, 0x07, 0x0f, 0x17, 0x1f, 0x2f, 0x37, 0x3f, 0x08, 0xeb, 0x7f, 0xfb, 0xf3, 0xaf
	};
	static const uint8_t bits[] = {
		0x42, 0x43, 0x44, 0x4a, 0x52, 0x57, 0x5a, 0x62, 0x6a, 0x72, 0x7a, 0x46, 0x56, 0x5e, 0x47
	};

	switch (below(quiet ? 20 : 26)) {
	case 0: put(one[below(sizeof one)]); break;
	case 1: put(0x3a); put2(cell()); break;
	case 2: put(0x7e); break;
	case 3: put(0xe6); put(rnd()); break;
	case 4: put(0xfe); put(rnd()); break;
	case 5: put(0x80 + below(64)); break;
	case 6: put(0xcb); put(0x40 + below(64)); break;
	case 7: put(0x21); put2(cell()); break;
	case 8: put(0x3e + 8 * below(2)); put(rnd()); break;
	case 9: put(0x32); put2(0x1000 + below(24)); break;
	case 10: put(0xc5 + 16 * below(4)); put(0xc1 + 16 * below(4)); break;	/* PUSH POP */
	case 11: put(one_in(2) ? 0xdd : 0xfd); put(0x7e); put(below(16)); break;
	case 12: put(0xdd); put(0xcb); put(below(8)); put(0x46 + 8 * below(8)); break;
	case 13: put(0xed); put(bits[below(sizeof bits)]); break;
	case 14: put(0x06); put(1 + below(one_in(8) ? 255 : 20)); put(0x10); put(0xfe); break;	/* a delay */
	case 15: put(0xd9); put(0xd9); break;
	case 16: put(0x20 + cond[below(4)]); put(0); break;			/* a jump to what follows */
	case 17: put(0xdd); put(0x21); put2(cell()); break;
	case 18: put(0x3a); put2(0x4000 + below(4)); break;			/* the status */
	case 19: put(0x22); put2(0x1000 + below(24)); break;
	case 20: put(0x77); break;
	case 21: put(0x34 + below(2)); break;
	case 22: put(0xed); put(one_in(2) ? 0x5f : 0x4f); break;
	case 23: put(0x03 + 8 * below(8)); break;
	case 24: put(0xcb); put(rnd()); break;
	default: put(0xe3); break;
	}
}
static void waiting(void)
{
	unsigned loop = at, n = below(one_in(3) ? 30 : 5), quiet = !one_in(5);

	if (one_in(8)) {		/* the shortest one, as many drivers have it; HL can point to another place, too */
		static const uint8_t before[] = { 0x00, 0x2c, 0x23, 0x04, 0x37 };

		if (!one_in(6))
			put(0x21), put2(one_in(5) ? address() : 0x4000 + below(4));
		if (one_in(4))
			put(0x3e), put(0x24 + below(5)), put(0x32), put2(0x4000), put(0x3e), put(rnd()), put(0x32), put2(0x4001);
		if (one_in(6))
			put(before[below(sizeof before)]), loop = at;
		loop = one_in(8) ? loop : at;
		put(0xcb), put(0x46 | 8 * below(one_in(3) ? 8 : 2));
		put(one_in(6) ? 0xc2 + 8 * below(8) : 0xca), put2(loop);
		return;
	}
	if (one_in(8)) {		/* two timers: it goes on with the one, and counts the other */
		unsigned bit = 8 * below(2);

		put(0x21), put2(0x4000 + below(4));
		loop = at;
		put(0xcb), put(0x46 | bit);
		n = one_in(3) ? 0 : 1 + below(6);
		put(0x20 + 8 * below(2)), put(n);
		while (n--)
			put(one_in(2) ? 0x00 : 0x04);
		if (one_in(2)) {
			put(0xcb), put(0x46 | (bit ^ 8));
			put(0x28), put(loop - (at + 1));
		} else {
			put(0x3a), put2(0x4000);
			put(0xe6), put(bit ? 1 : 2);
			put(0x28), put(loop - (at + 1));
		}
		return;
	}
	if (one_in(6)) {		/* it asks for the status twice, but looks at the first one only */
		put(0x3a), put2(0x4000 + below(4));
		put(0xe6), put(1 << below(2) | below(2) << 7);
		put(0x20 + 8 * below(2)), put(12);
		put(0x06), put(1 + below(20)), put(0x10), put(0xfe);
		put(0x3a), put2(0x4000 + below(4));
		put(0x3e), put(rnd());
		put(0xb7);
		put(0x18), put(loop - (at + 1));
		return;
	}
	if (one_in(3)) {		/* the usual ones */
		unsigned a = one_in(2) ? 0x4000 + below(4) : 0x1000 + below(24);

		put(0x3a);
		put2(a);
		put(one_in(2) ? 0xb7 : 0xe6);
		if (md.zram[(at - 1) & 0x1fff] == 0xe6)
			put(1 << below(8));
	} else {
		while (n--)
			harmless((int)quiet);
	}
	if (at - loop < 110 && !one_in(3)) {
		put(one_in(2) ? 0x18 : 0x20 + cond[below(4)]);
		put(loop - (at + 1));
	} else {
		put(one_in(2) ? 0xc3 : 0xc2 + 8 * below(8));
		put2(loop);
	}
}
static void program(void)
{
	unsigned end = 0x100 + below(0x500);

	for (unsigned i = 0; i < 0x2000; i++)
		md.zram[i] = one_in(3) ? 0 : (uint8_t)rnd();
	starts = 0;
	for (unsigned i = 0; i < 0x40; i += 8) {	/* restarts and the interrupt */
		static const uint8_t handler[3][8] = {
			{ 0xf5, 0x3a, 0x05, 0x10, 0x3c, 0xf1, 0xfb, 0xc9 }, { 0x08, 0xfb, 0x08, 0xed, 0x4d }, { 0xfb, 0xc9 }
		};

		memcpy(md.zram + i, handler[below(3)], 8);
	}
	at = 0x40;
	while (at < end && starts < 500) {
		unsigned k = below(100);

		start[starts++] = at;
		if (k < 12) {
			waiting();
		} else if (k < 40) {
			harmless(0);
		} else if (k < 46) {
			unsigned pair = 16 * below(3);

			put(0x01 + pair);
			if (one_in(4)) {		/* it goes over the end, and a sum shows it */
				put2(0u - below(2));
				put(0x03 + pair + 8 * below(2));
				put(0x09 + 16 * below(3));
			} else {
				put2(address());
			}
		} else if (k < 49) {
			put(0x31);
			put2(0x1f00 + below(0x100));
		} else if (k < 53) {
			put(0xcd);
			put2(somewhere());
		} else if (k < 55) {
			put(0xc4 + 8 * below(8));
			put2(somewhere());
		} else if (k < 58) {
			put(one_in(2) ? 0xc9 : 0xc0 + 8 * below(8));
		} else if (k < 61) {
			put(0xc2 + 8 * below(8));
			put2(somewhere());
		} else if (k < 63) {
			put(0x32);
			put2(address());
		} else if (k < 65) {		/* registers of the FM chip, and is it busy? */
			for (unsigned i = 1 + below(5); i--;) {
				put(0x3e);
				put(one_in(2) ? 0x20 + below(12) : rnd());
				put(0x32);
				put2(0x4000 + (one_in(4) ? below(4) : i & 1));
				if (one_in(3)) {
					put(0x06);
					put(1 + below(8));
					put(0x10);
					put(0xfe);
				}
				for (unsigned j = below(3); j--;)
					put(0x46), put(0x3a), put2(0x4000 + below(4));
			}
		} else if (k < 66) {		/* how long is it busy?  90 clocks */
			unsigned rest = 86 + below(8) - 15, delay = below(5);

			put(0x3e), put(0x28 + below(4)), put(0x32), put2(0x4000);
			put(0x3a), put2(0x4000 + below(4));
			put(0x32), put2(0x4001 + 2 * below(2));
			if (delay)
				put(0x06), put(delay), put(0x10), put(0xfe), rest -= 13 * delay;
			else
				rest += 2;
			while (rest >= 4) {
				unsigned clocks = rest == 6 || rest == 7 || rest == 10 || rest == 11 ? 6 + (rest & 1) : 4;

				rest -= clocks;
				put(clocks == 4 ? 0x3c : clocks == 6 ? 0x03 : 0x3e);
				if (clocks == 7)
					put(rnd());
			}
			put(0x3a), put2(0x4000 + below(4));
			put(0x47);
		} else if (k < 67) {		/* a word for the FM chip */
			put(0x3e), put(0x28 + below(4)), put(0x32), put2(0x4000);
			put(0x21), put(one_in(2) ? 0x24 + below(4) : 0x20 + below(12)), put(rnd());
			if (one_in(2))
				put(0x3a), put2(0x4000 + below(4));
			put(0x22), put2(0x4000 + 2 * below(2));
			if (one_in(2))
				put(0x3a), put2(0x4000 + below(4));
			if (one_in(2))
				put(0x3e), put(rnd()), put(0x32), put2(0x4001);
			put(0x3a), put2(0x4000 + below(4));
			put(0x47);
		} else if (k < 68) {		/* LDIR and its like */
			put(0x01);
			put2(1 + below(40));
			put(0xed);
			put(0xa0 | below(4) << 3);
		} else if (k < 69) {		/* the bank register, nine times */
			unsigned looks = below(4), known = one_in(2);

			for (unsigned i = looks; i--;)
				put(0x3a), put2(0x8000 | rnd());
			put(0x21);
			put2(0x6000);
			if (known)
				put(0x3e), put(one_in(3) ? 0x1f : below(0x21));
			for (unsigned i = 0; i < 9; i++) {
				put(known && i < 8 ? 0x77 : 0x70 + (one_in(2) || known ? 5 : below(6)));
				if (known)
					put(0x0f);
			}
			for (unsigned i = looks; i--;)
				put(0x3a), put2(0x8000 | (one_in(3) ? 0x7fff - below(0x40) : rnd()));
		} else if (k < 71) {
			put(one_in(2) ? 0xdd : 0xfd);
			put(rnd());
			put(below(16));
		} else if (k < 72) {
			put(0xed);
			put(rnd());
		} else if (k < 73) {
			put(0x76);
		} else if (k < 74) {
			put(0xc7 + 8 * below(8));
		} else if (k < 75) {
			put(rnd());
			put(rnd());
		} else {
			unsigned op = rnd() & 0xff;	/* anything of one byte */

			while (op == 0x76 || op == 0xdd || op == 0xfd || op == 0xed || op == 0xcb ||	/* HALT, prefixes, */
			       (op & 0xc7) == 0xc4 || (op & 0xc7) == 0xc0 || op == 0xc9 || op == 0xe9)	/* CALL, RET, JP (HL) */
				op = rnd() & 0xff;
			put(op);
		}
	}
	put(0xc3);
	put2(0x40);
	if (one_in(3)) {		/* one that runs over the end of the memory */
		static const uint8_t easy[] = { 0x00, 0x3c, 0x04, 0x47, 0x1c, 0x2f, 0x37, 0x3f, 0xaf, 0x80 };

		start[starts++] = 0x1e00 + below(0x1f0);
		for (unsigned i = start[starts - 1]; i < 0x2000; i++)
			md.zram[i] = easy[below(sizeof easy)];
	}
}
static void rows(unsigned rounds)
{
	static const uint8_t one[] = {
		0x00, 0x3c, 0x04, 0x0d, 0x47, 0x78, 0x80, 0xa9, 0xb7, 0x2f, 0x37, 0x3f, 0x07, 0x1f, 0xeb, 0xd9, 0x08, 0x27
	};
	static const uint8_t two[][2] = {
		{ 0xcb, 0x00 }, { 0xcb, 0x7f }, { 0xcb, 0xc1 }, { 0xed, 0x44 }, { 0xed, 0x56 }, { 0xdd, 0x7c }, { 0xfd, 0x24 }
	};

	for (unsigned r = 0; r < rounds; r++) {
		unsigned pc = below(0x1b20), plain = one_in(2);

		snprintf(doing, sizeof doing, "row %u", r);
		for (unsigned i = 0; i < 0x2000; i++)
			md.zram[i] = plain ? 0 : one[below(sizeof one)];
		at = pc + (one_in(4) ? below(1100) : 1016 + below(10));
		for (unsigned i = 1 + below(3); i--;) {
			unsigned k = below(sizeof two / 2);

			put(two[k][0]), put(two[k][1]);
		}
		registers();
		md.z80.pc = (uint16_t)pc;
		md.z80_int = 0;
		dmas = 0;
		z80_fast.next = md.z80_clock + 0x18000;
		slice(md.z80_clock + (one_in(4) ? 1 + below(70000) : 61280 + below(200)));
	}
}
static void looks(unsigned rounds)
{
	for (unsigned r = 0; r < rounds; r++) {
		unsigned pc = below(0x1000), from = seed;

		snprintf(doing, sizeof doing, "look %u (seed %u)", r, from);
		memset(md.zram, 0, sizeof md.zram);
		at = pc;
		waiting();
		put(0x0c), put(0x18), put(pc - (at + 1));	/* INC C, and again */
		registers();
		md.z80.pc = (uint16_t)pc;
		md.z80_int = 0;
		dmas = 0;
		for (unsigned n = 0; n < 4; n++) {
			unsigned first = below(2);
			uint32_t now;

			if (!slice(md.z80_clock + 1 + below(2000)))
				break;
			now = md.z80_clock;
			chip.was = 0;
			chip.busy = now + (one_in(4) ? below(1400) : 0);
			chip.timer[first] = now + below(one_in(3) ? 8000 : 2000);
			chip.timer[!first] = now + below(200000);
			if (one_in(4)) {
				md.z80_int = 1;
				md.z80_int_end = now + MCLK_LINE + below(8000);
			}
			z80_fast.next = now;
			if (!slice(now + 21000 + below(200000)))
				break;
		}
	}
}
static void programs(unsigned rounds, uint32_t most)
{
	for (unsigned r = 0; r < rounds; r++) {
		uint32_t from = seed;

		program();
		registers();
		md.z80.pc = (uint16_t)somewhere();
		for (unsigned n = 0; n < 24; n++) {
			unsigned far = below(20);
			uint32_t to;

			snprintf(doing, sizeof doing, "program %u (seed %u), turn %u", r, (unsigned)from, n);
			events();
			for (unsigned i = below(4); i--;)
				md.zram[0x1000 + below(24)] = one_in(2) ? 0 : (uint8_t)rnd();
			if (one_in(12))
				md.z80.pc = (uint16_t)somewhere();
			if (md.z80.sp < 0x1000 && !one_in(4))
				md.z80.sp = (uint16_t)(0x1f00 + below(0x100));
			to = md.z80_clock + 1 + below(far == 0 ? 900000 : far < 6 ? 150000 : 1u << below(16));
			if (most && one_in(3))
				to = md.z80_clock + 1 + below(most);
			if (one_in(5) && chip.timer[0] - md.z80_clock - 1 < 900000)
				to = chip.timer[0];		/* up to just where a flag comes */
			if (!slice(to))
				break;
		}
	}
}

/* ---------------------------------------------------------------- the lists */

/* registers in the order of REG in z80.py */
static const struct { const char *name; uint8_t at, size; } reg[] = {
#define R(name, field) { name, offsetof(z80_t, field), sizeof(((z80_t *)0)->field) }
	R("pc", pc), R("sp", sp), R("a", a), R("f", f), R("b", b), R("c", c), R("d", d), R("e", e), R("h", h), R("l", l),
	R("af'", af2), R("bc'", bc2), R("de'", de2), R("hl'", hl2), R("ix", ix), R("iy", iy), R("wz", wz), R("i", i),
	R("r", r), R("iff1", iff1), R("iff2", iff2), R("im", im), R("ei", ei), R("p", ldair), R("q", q)
#undef R
};
#define NREG (sizeof reg / sizeof *reg)
static unsigned word(FILE *f)
{
	int l = getc(f), h = getc(f);

	if (h == EOF) {
		printf("a list ends too early\n");
		exit(1);
	}
	return (unsigned)(l | h << 8);
}
static unsigned long listed, listed_near;
static void list(const char *file)
{
	FILE *f = fopen(file, "rb");

	if (!f) {
		printf("%s: cannot be read\n", file);
		exit(1);
	}
	snprintf(doing, sizeof doing, "%s", file);
	for (unsigned cases = word(f); cases--;) {
		uint16_t v[2][NREG], cells[2][64][2];
		unsigned n[2], clocks, near = 1;

		for (unsigned w = 0; w < 2; w++)
			for (unsigned k = 0; k < NREG; k++)
				v[w][k] = (uint16_t)word(f);
		for (unsigned w = 0; w < 2; w++) {
			n[w] = word(f);
			for (unsigned k = 0; k < n[w]; k++) {
				cells[w][k & 63][0] = (uint16_t)word(f);
				cells[w][k & 63][1] = (uint16_t)word(f);
				near &= cells[w][k & 63][0] < 0x2000;
			}
		}
		clocks = word(f);
		for (unsigned k = 4 * word(f); k--;) {
			unsigned x = word(f);

			near &= k % 4 != 2 || x != 3;		/* the kind, IN: here is nothing at the ports */
		}
		memset(&md.z80, 0, sizeof md.z80);
		for (unsigned k = 0; k < NREG; k++)
			memcpy((uint8_t *)&md.z80 + reg[k].at, &v[0][k], reg[k].size);
		for (unsigned k = 0; k < n[0]; k++)
			md.zram[cells[0][k][0] & 0x1fff] = (uint8_t)cells[0][k][1];
		md.z80_int = 0;
		md.z80_bank = 0;
		dmas = 0;
		if (!near)
			md.z80.pc &= 0x1fff;
		{
			uint32_t clock = md.z80_clock;

			slice(clock + 1);
			listed++;
			if (!near)
				continue;
			listed_near++;
			for (unsigned k = 0; k < NREG; k++) {
				uint16_t x = 0;

				memcpy(&x, (uint8_t *)&md.z80 + reg[k].at, reg[k].size);
				if (x != v[1][k]) {
					printf("WRONG: %s: %s is %x, not %x\n", file, reg[k].name, x, v[1][k]);
					wrong++;
				}
			}
			for (unsigned k = 0; k < n[1]; k++)
				if (md.zram[cells[1][k][0]] != cells[1][k][1])
					printf("WRONG: %s: (%04x)\n", file, cells[1][k][0]), wrong++;
			if (md.z80_clock - clock != clocks * MCLK_Z80)
				printf("WRONG: %s: %u clocks\n", file, (unsigned)(md.z80_clock - clock)), wrong++;
		}
	}
	fclose(f);
}

/* ---------------------------------------------------------------- */

#ifdef COUNT
extern uint32_t z80_counts[];
extern const char z80_count_names[];
static void counted(void)
{
	const char *s = z80_count_names;
	unsigned n = 0, none = 0;

	for (; *s; s += strlen(s) + 1, n++) {
		if (getenv("SHOW"))
			printf("%10u %s\n", (unsigned)z80_counts[n], s);
		if (!z80_counts[n])
			printf("NOT REACHED: %s\n", s), none++;
	}
	printf("%u places in the assembly, %u not reached\n", n, none);
	wrong += none;
}
#else
static void counted(void) {}
#endif

int main(int n, char **arg)
{
	unsigned rounds = n > 1 ? (unsigned)atoi(arg[1]) : 20;
	unsigned long s;

	seed = n > 2 ? (uint32_t)atoi(arg[2]) * 0x10001u + 77 : 78;
	for (unsigned i = 0; i < sizeof rom / 2; i++)
		rom[i] = (uint16_t)rnd();
	signal(SIGALRM, late);
	cart.rom = rom;
	cart.size = 0x100000;
	cart.mask = 0xfffff;
	cart.plain = 0x100000 - 0x1234;
	cart.machine = GENESIS;
	genesis_power();
	md.z80_clock = md.clock = 0xffff0000;			/* it runs over soon */
	md.z80_reset = 0;
	instructions(rounds);
	printf("instructions: %lu slices, %lu steps, %lu wrong\n", slices, steps, wrong);
	s = slices;
	if (wrong < 8)
		rows(rounds * 100);
	printf("rows: %lu slices, %lu wrong so far\n", slices - s, wrong);
	s = slices;
	if (wrong < 8)
		looks(rounds * 100);
	printf("looks: %lu slices, %lu wrong so far\n", slices - s, wrong);
	s = slices;
	if (wrong < 8)
		programs(rounds * 100, 0);
	printf("programs: %lu slices, %lu wrong so far\n", slices - s, wrong);
	s = slices;
	if (wrong < 8)
		programs(1 + rounds / 4, 60000000);
	printf("long: %lu slices, %lu wrong so far\n", slices - s, wrong);
	for (int i = 3; i < n && wrong < 20; i++)
		list(arg[i]);
	if (n > 3)
		printf("lists: %lu cases, %lu of them compared with the list itself, %lu wrong so far\n", listed, listed_near, wrong);
	if (n <= 3)
		counted();
	printf("%s: %lu slices, %lu steps\n", wrong ? "WRONG" : "nothing wrong", slices, steps);
	return wrong != 0;
}
