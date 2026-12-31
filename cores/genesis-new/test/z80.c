/* SPDX-License-Identifier: MIT
 *
 * z80.c [LIST.bin...]: checks ../z80.h.  First the lists of SingleStepTests/z80, as z80.py converts them: all
 * registers, memory, the number of clocks, and every access with its clock, address and value.  Then direct checks for
 * what no list has: interrupts, HALT, NMI, reset, rows of prefixes, the empty places of ED, the last round of block
 * instructions, 16-bit sums that are 0, words over the end of memory, all rows of the table of DAA.
 * Returns 1 if anything is wrong.  z80_mutants.txt has mistakes that it must find.
 *
 *   python3 z80.py V1-DIRECTORY LISTS
 *   cc -std=gnu11 -O2 -Wall -Wextra -o z80 z80.c
 *   ./z80 with all files of LISTS
 *
 * Written from: the lists, and for the direct checks Zilog's manual UM0080 ("UM") and Sean Young's The Undocumented Z80
 * Documented 0.4 ("Undoc").  The expected values are worked out by hand; the source stands with each.
 * No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - The address on the bus in clocks without an access is in the lists, but z80.h does not tell it, so it is not
 *   compared.  It never says anything new: it is always the one that was there before (after a fetch I and R).
 * - A fetch and a read look the same in a list if I and R happen to be the address (90 accesses).  Then both kinds are
 *   right.  R shows it all the same, because only a fetch counts it.
 * - What z80.h decided by itself (see its head) is marked "open" below: such a check only keeps it as it is.
 */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the bus: 64 KiB, and a log of all accesses.  The kinds are those of z80.py ---- */
enum { M1, READ, WRITE, IN, OUT, EITHER };
typedef struct { unsigned clock, kind, address, value; } access_t;
#define LOGMAX 64
static uint8_t mem[0x10000];
static access_t seen[LOGMAX];
static unsigned nseen, now;	/* clocks since the log was emptied */
static uint8_t inputs[LOGMAX];	/* what the ports give, one after the other */
static unsigned ninputs;
static int irq;			/* the line */
static uint8_t vector;		/* what the device puts on the bus */
static unsigned acks, ack_clock;
static unsigned wide;		/* accesses with more than 16 bits of address or 8 of data */

/* at: the clock of the access in which the lists have its pins */
static void note(unsigned kind, unsigned at, unsigned a, unsigned v, unsigned clocks)
{
	wide += a > 0xffff || v > 0xff;
	if (nseen < LOGMAX)
		seen[nseen] = (access_t){ now + at, kind, a, v };
	nseen++;
	now += clocks;
}
static uint8_t bus_read(unsigned kind, unsigned a, unsigned clocks)
{
	uint8_t v = mem[a & 0xffff];

	note(kind, 1, a, v, clocks);
	return v;
}
static void bus_write(unsigned a, unsigned v)
{
	mem[a & 0xffff] = (uint8_t)v;
	note(WRITE, 1, a, v, 3);
}
static uint8_t bus_in(unsigned a)
{
	uint8_t v = ninputs < LOGMAX ? inputs[ninputs] : 0;

	ninputs++;
	note(IN, 2, a, v, 4);
	return v;
}
static uint8_t bus_ack(void)
{
	acks++;
	ack_clock = now;
	return vector;
}
#define BUS_M1(a) bus_read(M1, a, 4)
#define BUS_R(a) bus_read(READ, a, 3)
#define BUS_W(a, v) bus_write(a, v)
#define BUS_IN(a) bus_in(a)
#define BUS_OUT(a, v) note(OUT, 2, a, v, 4)
#define BUS_IDLE(n) (now += (n))
#define BUS_INT() irq
#define BUS_ACK() bus_ack()
#include "../z80.h"

/* ---- the lists ---- */
/* registers in the order of REG in z80.py */
static const struct { const char *name; unsigned at, size; } reg[] = {
#define R(name, field) { name, offsetof(z80_t, field), sizeof(((z80_t *)0)->field) }
	R("pc", pc), R("sp", sp), R("a", a), R("f", f), R("b", b), R("c", c), R("d", d), R("e", e), R("h", h),
	R("l", l), R("af'", af2), R("bc'", bc2), R("de'", de2), R("hl'", hl2), R("ix", ix), R("iy", iy), R("wz", wz),
	R("i", i), R("r", r),
	R("iff1", iff1), R("iff2", iff2), R("im", im), R("ei", ei), R("p", ldair), R("q", q)
#undef R
};
#define NREG (sizeof reg / sizeof *reg)
static unsigned get(const z80_t *c, unsigned n)
{
	uint16_t v = 0;		/* z80.h runs on little-endian processors only */

	memcpy(&v, (const char *)c + reg[n].at, reg[n].size);
	return v;
}
static void set(z80_t *c, unsigned n, uint16_t v)
{
	memcpy((char *)c + reg[n].at, &v, reg[n].size);
}

static const char *filename;
static unsigned word(FILE *f)
{
	int l = getc(f), h = getc(f);

	if (h == EOF) {
		printf("%s: ends too early\n", filename);
		exit(1);
	}
	return (unsigned)(l | h << 8);
}
static unsigned count(FILE *f, unsigned max)
{
	unsigned n = word(f);

	if (n > max) {
		printf("%s: not a list, or a longer case than this program knows\n", filename);
		exit(1);
	}
	return n;
}
static const char *name(unsigned kind)
{
	static const char *const n[] = { "fetch", "read", "write", "in", "out", "fetch or read" };

	return n[kind];
}

/* one case; say: print the first difference of each sort.  Returns 1 if there is any */
static int one_case(FILE *f, unsigned number, int say)
{
	uint16_t before[NREG], after[NREG];
	access_t want[LOGMAX], cell[2][LOGMAX];
	unsigned n[2], clocks, nwant, k0, bad = 0;
	z80_t c;

	memset(&c, 0, sizeof c);
	for (unsigned k = 0; k < NREG; k++)
		before[k] = (uint16_t)word(f);
	for (unsigned k = 0; k < NREG; k++)
		after[k] = (uint16_t)word(f);
	for (int w = 0; w < 2; w++) {
		n[w] = count(f, LOGMAX);
		for (unsigned k = 0; k < n[w]; k++) {
			cell[w][k].address = word(f);
			cell[w][k].value = word(f);
		}
	}
	clocks = word(f);
	nwant = count(f, LOGMAX);
	ninputs = nseen = now = 0;
	for (unsigned k = 0; k < nwant; k++) {
		want[k].clock = word(f);
		want[k].kind = word(f);
		want[k].address = word(f);
		want[k].value = word(f);
		if (want[k].kind == IN)
			inputs[ninputs++] = (uint8_t)want[k].value;
	}
	ninputs = 0;

	for (unsigned k = 0; k < NREG; k++)
		set(&c, k, before[k]);
	for (unsigned k = 0; k < n[0]; k++)
		mem[cell[0][k].address] = (uint8_t)cell[0][k].value;
	z80_step(&c);

#define WRONG(...) \
	do { \
		if (say) \
			printf("%s #%u: ", filename, number), printf(__VA_ARGS__), printf("\n"); \
		bad = 1; \
	} while (0)
	for (unsigned k = 0; k < NREG; k++)
		if (get(&c, k) != after[k])
			WRONG("%s is %x, not %x", reg[k].name, get(&c, k), after[k]);
	for (unsigned k = 0; k < n[1]; k++)
		if (mem[cell[1][k].address] != cell[1][k].value)
			WRONG("(%04x) is %02x, not %02x", cell[1][k].address, mem[cell[1][k].address],
			      cell[1][k].value);
	/* nothing is left behind, and only HALT halts (UM, "HALT"), with DD or FD too */
	k0 = nwant && (want[0].value == 0xdd || want[0].value == 0xfd);
	if (c.halted != (nwant == k0 + 1 && want[k0].value == 0x76) || c.nmi || c.prefix)
		WRONG("halted %u, nmi %u, prefix %u", c.halted, c.nmi, c.prefix);
	if (now != clocks)
		WRONG("%u clocks, not %u", now, clocks);
	if (nseen != nwant)
		WRONG("%u accesses, not %u", nseen, nwant);
	for (unsigned k = 0; k < nseen && k < nwant; k++) {
		const access_t *s = &seen[k], *w = &want[k];

		if (s->clock != w->clock || s->address != w->address || s->value != w->value ||
		    (s->kind != w->kind && !(w->kind == EITHER && s->kind <= READ))) {
			WRONG("access %u is %s %04x %02x in clock %u, not %s %04x %02x in clock %u", k,
			      name(s->kind), s->address, s->value, s->clock,
			      name(w->kind), w->address, w->value, w->clock);
			break;
		}
	}
	for (int w = 0; w < 2; w++)
		for (unsigned k = 0; k < n[w]; k++)
			mem[cell[w][k].address] = 0;
	for (unsigned k = 0; k < nseen && k < LOGMAX; k++)
		mem[seen[k].address] = 0;
	return (int)bad;
}

static int lists(int n, char **file)
{
	unsigned long cases = 0, wrong = 0;
	int badfiles = 0;

	for (int i = 0; i < n; i++) {
		FILE *f = fopen(file[i], "rb");
		unsigned here = 0, bad = 0;

		filename = file[i];
		if (!f) {
			printf("%s: cannot be read\n", filename);
			return 1;
		}
		here = word(f);
		for (unsigned k = 0; k < here; k++)
			bad += (unsigned)one_case(f, k, bad == 0);
		if (getc(f) != EOF) {
			printf("%s: more in it than its cases\n", filename);
			return 1;
		}
		fclose(f);
		if (bad) {
			printf("%s: %u of %u wrong\n", filename, bad, here);
			badfiles++;
		}
		cases += here;
		wrong += bad;
	}
	if (n)
		printf("lists: %d files, %lu cases, %lu wrong in %d files\n", n, cases, wrong, badfiles);
	else
		printf("lists: none given, NOT run\n");
	return wrong != 0;
}

/* ---- direct checks ---- */
static unsigned checks, failed;
static z80_t z;

static void check(const char *what, unsigned got, unsigned want)
{
	checks++;
	if (got == want)
		return;
	failed++;
	printf("wrong: %s: %x, not %x\n", what, got, want);
}
/* a machine with nothing in memory (NOPs), the program at 1000h, the stack at 8000h */
static void start(const char *program, unsigned bytes)
{
	memset(mem, 0, sizeof mem);
	memset(&z, 0, sizeof z);
	memcpy(mem + 0x1000, program, bytes);
	z.pc = 0x1000;
	z.sp = 0x8000;
	irq = 0;
	vector = 0xff;
	acks = nseen = now = 0;
}
#define START(s) start(s, sizeof s - 1)
/* one step; gives its clocks */
static unsigned step(void)
{
	nseen = now = 0;
	z80_step(&z);
	return now;
}
static unsigned word_at(unsigned a)
{
	return mem[a] | (unsigned)mem[a + 1] << 8;
}

static void reset(void)
{
	START("");
	memset(&z, 0x55, sizeof z);
	z80_reset(&z);
	/* UM, pin RESET: "resets the interrupt enable flip-flop, clears the Program Counter and registers I and R, and
	 * sets the interrupt status to Mode 0" */
	check("reset: PC", z.pc, 0);
	check("reset: I", z.i, 0);
	check("reset: R", z.r, 0);
	check("reset: IFF1", z.iff1, 0);
	check("reset: IFF2", z.iff2, 0);
	check("reset: mode", z.im, 0);
	/* Undoc 2.4: AF and SP are always FFFF after a reset, the others are not defined */
	check("reset: AF", z.af, 0xffff);
	check("reset: SP", z.sp, 0xffff);
	check("reset: nothing is left", z.halted | z.ei | z.ldair | z.nmi | z.prefix, 0);
	check("reset: WZ and Q (open)", z.wz | z.q | z.lastq, 0);
	z.hl = z.ix = z.iy = 0;
	mem[0] = 0x2e;		/* LD L,55h: neither HALT nor half an instruction from before */
	mem[1] = 0x55;
	check("reset: first instruction", step(), 7);
	check("reset: LD L is not LD IYL", z.hl, 0x55);
	check("reset: PC after it", z.pc, 2);
}

static void modes(void)
{
	/* mode 1.  UM, "Mode 1": a restart at 0038h, two clocks more than the 11 of RST = 13 (also Undoc 6.2) */
	START("");
	z.im = z.iff1 = z.iff2 = irq = 1;
	z.pc = 0x1234;
	vector = 0xc7;		/* RST 0: must not matter in mode 1 (Undoc 5.2) */
	check("mode 1: clocks", step(), 13);
	check("mode 1: PC", z.pc, 0x38);
	check("mode 1: SP", z.sp, 0x7ffe);
	check("mode 1: pushed", word_at(0x7ffe), 0x1234);
	check("mode 1: IFF1", z.iff1, 0);	/* UM, "Interrupt Enable/Disable": both are reset */
	check("mode 1: IFF2", z.iff2, 0);
	check("mode 1: R", z.r, 1);		/* Undoc 6.1: "increases the R by one" */
	check("mode 1: acknowledged once", acks, 1);
	check("mode 1: before its clocks, as z80.h says", ack_clock, 0);
	check("mode 1: WZ as after RST (open)", z.wz, 0x38);
	/* 7 clocks for the acknowledge (UM, Figure 9: M1 with two waits; RST has 5), then high byte, then low */
	check("mode 1: accesses", nseen, 2);
	check("mode 1: clock of the first push", seen[0].clock, 7 + 1);
	check("mode 1: address of the first push", seen[0].address, 0x7fff);
	check("mode 1: clock of the second push", seen[1].clock, 10 + 1);
	/* the line is still low, but IFF1 is off now */
	check("mode 1: not taken twice", step(), 4);
	check("mode 1: PC goes on", z.pc, 0x39);

	/* mode 2.  UM, "Mode 2": 19 clocks, 7 + 6 + 6; the table's address is I and the byte from the device */
	START("");
	z.im = 2;
	z.iff1 = z.iff2 = irq = 1;
	z.pc = 0xabcd;
	z.i = 0x20;
	vector = 0x40;
	mem[0x2040] = 0x78;
	mem[0x2041] = 0x56;
	check("mode 2: clocks", step(), 19);
	check("mode 2: PC", z.pc, 0x5678);
	check("mode 2: pushed", word_at(0x7ffe), 0xabcd);
	check("mode 2: both off", z.iff1 | z.iff2, 0);
	check("mode 2: R", z.r, 1);
	check("mode 2: WZ as after CALL (open)", z.wz, 0x5678);
	check("mode 2: accesses", nseen, 4);
	check("mode 2: pushes first", seen[2].address, 0x2040);
	check("mode 2: clock of the table", seen[2].clock, 7 + 6 + 1);
	/* an odd byte: UM says the lowest bit must be 0, Undoc 5.2 has just I * 256 + byte.  So FF reads 20FF, 2100 */
	z.iff1 = 1;
	vector = 0xff;
	mem[0x20ff] = 0x21;
	mem[0x2100] = 0x43;
	step();
	check("mode 2: table over the end of a page", z.pc, 0x4321);
	z.iff1 = 1;
	z.i = 0xff;		/* and there are only 16 address lines: FFFF, 0000 */
	mem[0xffff] = 0x65;
	mem[0] = 0x87;
	step();
	check("mode 2: table over the end of memory", z.pc, 0x8765);

	/* mode 0: the byte is an instruction, two clocks more than usual (UM, "Mode 0"); Undoc 6.2: 13 with a RST */
	START("");
	z.iff1 = z.iff2 = irq = 1;
	check("mode 0, FF: clocks", step(), 13);
	check("mode 0, FF: PC", z.pc, 0x38);
	z.iff1 = 1;
	vector = 0xd7;
	check("mode 0, RST 10h: clocks", step(), 13);
	check("mode 0, RST 10h: PC", z.pc, 0x10);
	check("mode 0, RST 10h: pushed", word_at(0x7ffc), 0x38);
	z.iff1 = 1;
	vector = 0x3c;		/* INC A: 4 + 2 clocks, PC does not move */
	check("mode 0, INC A: clocks", step(), 6);
	check("mode 0, INC A: PC", z.pc, 0x10);
	check("mode 0, INC A: A", z.a, 1);
	/* UM, "Mode 0": "a 3-byte call"; "IM 0": the bytes after the first by "a normal memory read".  17 + 2 clocks */
	START("\x34\x12");
	z.iff1 = z.iff2 = irq = 1;
	vector = 0xcd;
	check("mode 0, CALL: clocks", step(), 19);
	check("mode 0, CALL: PC", z.pc, 0x1234);
	check("mode 0, CALL: first operand read", seen[0].kind == READ && seen[0].address == 0x1000, 1);

	/* Undoc 6.1: accepting an interrupt counts R by one, and "bit 7 of the register is never changed by this" */
	for (int mode = 0; mode < 4; mode++) {
		START("");
		z.im = (uint8_t)(mode & 3);
		z.iff1 = irq = mode < 3;
		z.r = 0xff;
		if (mode == 3)
			z80_nmi(&z);
		step();
		check("interrupts: R from FF is 80 (the last is NMI)", z.r, 0x80);
	}

	/* open: Q is 0 after an interrupt, as after RST.  CP 28h sets the flags 3 and 5 and Q; SCF then keeps them */
	START("\xfe\x28");
	mem[0x38] = 0x37;
	z.im = z.iff1 = 1;
	step();
	irq = 1;
	step();
	step();
	check("interrupt and SCF (open): bits 3 and 5", z.f & 0x28, 0x28);

	/* a level: a request that goes away while IFF1 is off is lost (Undoc 5.2: "the interrupt line has a state") */
	START("\0\0\0");
	z.im = irq = 1;
	check("IFF1 off: not taken", step(), 4);
	irq = 0;
	z.iff1 = z.iff2 = 1;
	check("line high again: not taken", step(), 4);
	irq = 1;
	check("line low: taken", step(), 13);
}

static void enable(void)
{
	/* UM, "EI": during EI and the following instruction maskable interrupts are disabled */
	START("\xfb\x3c\x3c");
	z.im = irq = 1;
	check("EI: clocks", step(), 4);
	check("EI: IFF1", z.iff1, 1);
	check("EI: IFF2", z.iff2, 1);
	check("EI: the next instruction comes first", step(), 4);
	check("EI: it was done", z.a, 1);
	check("EI: then the interrupt", step(), 13);
	check("EI: pushed", word_at(0x7ffe), 0x1002);

	/* Undoc 5.5: none in a row of EI */
	START("\xfb\xfb\xfb\0");
	z.im = irq = 1;
	for (int k = 0; k < 4; k++)
		check("EI EI EI NOP: not taken", step(), 4);
	check("EI EI EI NOP: then taken", step(), 13);
	check("EI EI EI NOP: pushed", word_at(0x7ffe), 0x1004);

	/* DI right behind EI: the flip-flops are off again before anybody looked */
	START("\xfb\xf3\0\0");
	z.im = irq = 1;
	for (int k = 0; k < 4; k++)
		check("EI DI: never taken", step(), 4);

	/* UM, "Interrupt Enable/Disable": the return is completed before the next interrupt.  RET 10 clocks, RETI 14 */
	START("\xfb\xc9");
	z.im = irq = 1;
	z.sp = 0x7ffe;
	mem[0x7fff] = 0x23;
	step();
	check("EI RET: clocks of RET", step(), 10);
	check("EI RET: SP is back", z.sp, 0x8000);
	check("EI RET: then the interrupt", step(), 13);
	check("EI RET: pushed", word_at(0x7ffe), 0x2300);

	/* a prefix behind EI belongs to the next instruction (Undoc 5.5) */
	START("\xfb\xdd\x23");
	z.im = irq = 1;
	step();
	check("EI INC IX: clocks", step(), 10);
	check("EI INC IX: done", z.ix, 1);
	check("EI INC IX: then the interrupt", step(), 13);
}

static void nmi(void)
{
	/* Undoc 6.2: 11 clocks; UM, "Nonmaskable Interrupt Response": a fetch that is ignored, a restart at 0066h */
	START("");
	z.pc = 0x1234;
	z80_nmi(&z);
	check("NMI, IFF1 off: clocks", step(), 11);
	check("NMI: PC", z.pc, 0x66);
	check("NMI: pushed", word_at(0x7ffe), 0x1234);
	check("NMI: R", z.r, 1);
	check("NMI: WZ as after CALL (open)", z.wz, 0x66);
	check("NMI: accesses", nseen, 3);
	check("NMI: fetches at PC", seen[0].address, 0x1234);
	check("NMI: clock of the first push", seen[1].clock, 5 + 1);
	check("NMI: an edge, taken once", step(), 4);

	/* UM, Table 1: IFF1 off, IFF2 as it was; Undoc 5: comes before a maskable one */
	START("\0");
	mem[0x66] = 0xed;	/* RETN */
	mem[0x67] = 0x45;
	z.im = z.iff1 = z.iff2 = irq = 1;
	z80_nmi(&z);
	check("NMI and interrupt: NMI first", step(), 11);
	check("NMI: IFF1", z.iff1, 0);
	check("NMI: IFF2", z.iff2, 1);
	check("NMI: the other one has to wait", step(), 14);	/* so this is RETN: 14 clocks (UM) */
	check("RETN: PC", z.pc, 0x1000);
	check("RETN: IFF1 from IFF2", z.iff1, 1);
	check("RETN: now the other one", step(), 13);
	check("RETN: and it pushes the same address", word_at(0x7ffe), 0x1000);

	/* interrupts were off: RETN leaves them off (UM, "RETN") */
	START("\0");
	mem[0x66] = 0xed;
	mem[0x67] = 0x45;
	irq = 1;
	z80_nmi(&z);
	step();
	step();
	check("RETN with IFF2 off: IFF1", z.iff1, 0);
	check("RETN with IFF2 off: goes on", step(), 4);

	/* Undoc 5.3: a second NMI in the first one leaves IFF2 set; and RETI brings IFF1 back too */
	START("\0");
	mem[0x66] = 0xed;
	mem[0x67] = 0x4d;	/* RETI */
	z.iff1 = z.iff2 = 1;
	z80_nmi(&z);
	step();
	z80_nmi(&z);
	check("NMI in NMI: clocks", step(), 11);
	check("NMI in NMI: IFF2", z.iff2, 1);
	check("RETI: clocks", step(), 14);
	check("RETI: IFF1 from IFF2", z.iff1, 1);

	/* open: directly after EI.  UM speaks of maskable interrupts only and says an NMI is always accepted */
	START("\xfb\0");
	step();
	z80_nmi(&z);
	check("EI, NMI (open): taken at once", step(), 11);
	check("EI, NMI (open): IFF1", z.iff1, 0);
}

static void halt(void)
{
	/* UM, "HALT Exit": NOPs until an interrupt, each a normal M1 */
	START("\x76\x3c");
	z.im = irq = 1;
	check("HALT: clocks", step(), 4);
	for (int k = 0; k < 3; k++)
		check("HALT: 4 clocks each, IFF1 off", step(), 4);
	check("HALT: nothing done", z.a, 0);
	check("HALT: R goes on", z.r, 4);
	check("HALT: one fetch each", nseen, 1);
	check("HALT: a fetch, behind it (open)", seen[0].kind == M1 ? seen[0].address : 0, 0x1001);
	z.iff1 = z.iff2 = 1;
	check("HALT: interrupt", step(), 13);
	check("HALT: goes on behind it", word_at(0x7ffe), 0x1001);	/* Undoc 5.4 */
	check("HALT: over", step(), 4);
	check("HALT: over, PC moves", z.pc, 0x39);

	/* EI HALT, the usual way to wait: the interrupt is there already.  EI holds it back for the HALT, no longer */
	START("\xfb\x76\0");
	z.im = irq = 1;
	step();
	check("EI HALT: HALT is done", step(), 4);
	check("EI HALT: then the interrupt", step(), 13);
	check("EI HALT: pushed", word_at(0x7ffe), 0x1002);

	START("\x76\0");
	step();
	step();
	z80_nmi(&z);
	check("HALT: NMI", step(), 11);
	check("HALT: NMI pushes the next address", word_at(0x7ffe), 0x1001);
	check("HALT: NMI ends it", step(), 4);
	check("HALT: NMI ends it, PC moves", z.pc, 0x67);
}

static void refresh(void)
{
	/* Undoc 6.1.  Without a prefix 1; ED, CB, DD, FD 2; DD CB d op 2; bit 7 stays */
	START("\0" "\xcb\0" "\xed\x44" "\xdd\x23" "\xfd\xcb\0\x46");
	step();
	check("R: NOP", z.r, 1);
	step();
	check("R: CB", z.r, 3);
	step();
	check("R: ED", z.r, 5);
	step();
	check("R: DD", z.r, 7);
	step();
	check("R: FD CB", z.r, 9);
	START("\0\0");
	z.r = 0x7f;
	step();
	check("R: 7F becomes 00", z.r, 0);
	z.r = 0xff;
	step();
	check("R: FF becomes 80", z.r, 0x80);
	/* "LD A,R and LD R,A access the R register after it is increased" */
	START("\xed\x4f\xed\x5f");
	z.a = 0x10;
	check("LD R,A: clocks", step(), 9);		/* UM */
	check("LD R,A", z.r, 0x10);
	check("LD A,R: clocks", step(), 9);
	check("LD A,R: two fetches later", z.a, 0x12);
	/* LDIR of 3 bytes: 21 + 21 + 16 clocks (UM), and R by 2 each round */
	START("\xed\xb0");
	z.bc = 3;
	z.hl = 0x2000;
	z.de = 0x3000;
	check("LDIR: clocks", step() + step() + step(), 21 + 21 + 16);
	check("LDIR: R", z.r, 6);
	check("LDIR: done", z.pc, 0x1002);
}

/* UM, LD A,I and LD A,R: P is IFF2, but "if an interrupt occurs during execution of this instruction" it is 0 */
static void parity(void)
{
	for (int k = 0; k < 2; k++) {
		const char *what = k ? "LD A,R" : "LD A,I", *program = k ? "\xed\x5f\0" : "\xed\x57\0";

		start(program, 3);
		z.im = z.iff1 = z.iff2 = 1;
		step();
		check(what, z.f & 4, 4);
		step();
		check("... and a NOP: P stays", z.f & 4, 4);
		irq = 1;
		check("... interrupt after the NOP", step(), 13);
		check("... P stays then too", z.f & 4, 4);

		start(program, 3);
		z.im = z.iff1 = z.iff2 = 1;
		step();
		irq = 1;
		check("... interrupt at once", step(), 13);
		check("... P is 0", z.f & 4, 0);
		check("... the other flags stay", z.f, (z.a & 0xa8) | (z.a ? 0 : 0x40));

		start(program, 3);
		z.iff1 = z.iff2 = 1;
		step();
		z80_nmi(&z);
		step();
		check("... NMI at once (open): P stays", z.f & 4, 4);
	}
}

static void prefixes(void)
{
	unsigned clocks = 0;

	/* Undoc 3.7: FD DD 00 21 00 10 is NOP NOP NOP LD HL,1000h */
	START("\xfd\xdd\0\x21\0\x10");
	while (z.pc != 0x1006)
		clocks += step();
	check("FD DD 00 21: HL", z.hl, 0x1000);
	check("FD DD 00 21: IX and IY", z.ix | z.iy, 0);
	check("FD DD 00 21: clocks", clocks, 3 * 4 + 10);

	/* the last one counts, and nothing comes between, not even with the line low all the time (Undoc 5.5) */
	START("\xdd\xfd\xdd\xdd\xfd\x21\x34\x12");
	z.im = z.iff1 = z.iff2 = irq = 1;
	z.r = 0x10;
	irq = 0;
	clocks = step();
	irq = 1;
	z80_nmi(&z);		/* "I imagine the same holds for NMI" */
	while (z.pc >= 0x1000 && z.pc < 0x1008)
		clocks += step();
	check("DD FD DD DD FD 21: IY", z.iy, 0x1234);
	check("DD FD DD DD FD 21: HL and IX", z.hl | z.ix, 0);
	check("DD FD DD DD FD 21: clocks", clocks, 4 * 4 + 14);
	check("DD FD DD DD FD 21: R", z.r, 0x16);
	z.nmi = 0;
	check("DD FD DD DD FD 21: then the interrupt", step(), 13);
	check("DD FD DD DD FD 21: pushed", word_at(0x7ffe), 0x1008);

	/* a memory full of prefixes: every step comes back, and none lets an interrupt in */
	START("");
	memset(mem, 0xdd, sizeof mem);
	z.im = z.iff1 = z.iff2 = 1;
	step();
	irq = 1;
	clocks = 0;
	for (int k = 0; k < 100000; k++) {
		unsigned n = step();

		clocks = n > clocks ? n : clocks;
	}
	check("nothing but DD: longest step", clocks, 4);
	check("nothing but DD: no interrupt", z.sp, 0x8000);

	/* before ED a DD does nothing (Undoc 3.2: "except ... the ED prefixed instructions that use HL"): ADC HL,HL */
	START("\xdd\xed\x6a");
	z.hl = 0x1111;
	z.ix = 0x4444;
	check("DD ED 6A: clocks", step(), 4 + 15);
	check("DD ED 6A: HL", z.hl, 0x2222);
	check("DD ED 6A: IX", z.ix, 0x4444);
	check("DD ED 6A: R", z.r, 3);
}

/* Undoc 3.4 and 6.2: whatever is not in the table is two NOPs, 8 clocks, R by 2 */
static void holes(void)
{
	unsigned found = 0;

	for (unsigned op = 0; op < 256; op++) {
		z80_t was;

		if ((op >= 0x40 && op < 0x80 && op != 0x77 && op != 0x7f) || (op >= 0xa0 && op < 0xc0 && (op & 7) < 4))
			continue;
		found++;
		START("\xed");
		mem[0x1001] = (uint8_t)op;
		memset(&z, 0x5a, sizeof z);
		z.iff1 = z.iff2 = z.im = z.halted = z.ei = z.ldair = z.q = z.lastq = z.nmi = z.prefix = 0;
		z.pc = 0x1000;
		was = z;
		if (step() != 8 || nseen != 2)
			check("ED hole: clocks or accesses", op, 256);
		was.pc = 0x1002;
		was.r = 0x5c;
		if (memcmp(&z, &was, sizeof z))
			check("ED hole: changes something", op, 256);
	}
	/* 40 to 7F are 64, of which 77 and 7F are NOPs; the block instructions are 16 */
	check("ED holes", found, 256 - 64 + 2 - 16);
}

/* a repeated instruction goes back to itself, so an interrupt comes after each round (Undoc 4.5 and 5.5) */
static void block(void)
{
	START("\xed\xb0\0");
	z.im = z.iff1 = z.iff2 = 1;
	z.bc = 2;
	z.hl = 0x2000;
	z.de = 0x3000;
	mem[0x2000] = 0x11;
	mem[0x2001] = 0x22;
	mem[0x38] = 0xc9;	/* RET */
	check("LDIR: first round", step(), 21);
	irq = 1;
	check("LDIR: interrupt", step(), 13);
	check("LDIR: pushes its own address", word_at(0x7ffe), 0x1000);
	check("LDIR: one byte done", word_at(0x3000), 0x0011);
	step();
	check("LDIR: last round", step(), 16);
	check("LDIR: all done", word_at(0x3000), 0x2211);
	check("LDIR: goes on", z.pc, 0x1002);
}

/* The last round, BC from 1 to 0, is in no list.  Values from the examples of UM (LDI, LDIR, LDDR, CPI, CPIR) and its
 * rule "P/V is set if BC - 1 is not 0; otherwise, it is reset"; 21 clocks for a round that is repeated, 16 for the
 * last one.  The bits 3 and 5 are the bits 3 and 1 of A + byte or of A - byte - H (Undoc 4.2) */
static void last_round(void)
{
	static const struct {
		const char *name;
		uint8_t op, a;
		uint16_t hl, de, bc, hl2, de2, bc2;	/* before and after */
		unsigned rounds, clocks, f;		/* f: with C 0 before */
	} t[] = {
		{ "LDI", 0xa0, 0, 0x1111, 0x2222, 1, 0x1112, 0x2223, 0, 1, 16, 0x08 },
		{ "LDI, BC 2", 0xa0, 0, 0x1111, 0x2222, 2, 0x1112, 0x2223, 1, 1, 16, 0x0c },
		{ "LDI, BC 0101", 0xa0, 0, 0x1111, 0x2222, 0x101, 0x1112, 0x2223, 0x100, 1, 16, 0x0c },
		{ "LDD", 0xa8, 0, 0x1111, 0x2222, 1, 0x1110, 0x2221, 0, 1, 16, 0x08 },
		{ "LDIR", 0xb0, 0, 0x1111, 0x2222, 3, 0x1114, 0x2225, 0, 3, 58, 0 },
		{ "LDDR", 0xb8, 0, 0x1114, 0x2225, 3, 0x1111, 0x2222, 0, 3, 58, 0x20 },
		{ "CPI, equal", 0xa1, 0x88, 0x1111, 0, 1, 0x1112, 0, 0, 1, 16, 0x42 },
		{ "CPD, not equal", 0xa9, 0, 0x1111, 0, 1, 0x1110, 0, 0, 1, 16, 0x32 },
		{ "CPIR, found", 0xb1, 0xa5, 0x1111, 0, 7, 0x1114, 0, 4, 3, 58, 0x46 },
		{ "CPIR, found in the last", 0xb1, 0xa5, 0x1111, 0, 3, 0x1114, 0, 0, 3, 58, 0x42 },
		{ "CPIR, not found", 0xb1, 0x11, 0x1111, 0, 3, 0x1114, 0, 0, 3, 58, 0x3a },
		{ "CPDR, found", 0xb9, 0x88, 0x1113, 0, 7, 0x1110, 0, 4, 3, 58, 0x46 },
		{ "CPDR, not found", 0xb9, 0x11, 0x1113, 0, 2, 0x1111, 0, 0, 2, 37, 0xba },
	};

	for (unsigned n = 0; n < 2 * sizeof t / sizeof *t; n++) {
		unsigned clocks = 0, rounds = 0, k = n / 2;

		START("\xed");
		mem[0x1001] = t[k].op;
		memcpy(mem + 0x1111, "\x88\x36\xa5", 3);
		z.a = t[k].a;
		z.f = n & 1;		/* "C is not affected" */
		z.hl = t[k].hl;
		z.de = t[k].de;
		z.bc = t[k].bc;
		while (z.pc != 0x1002 && rounds++ < 9)
			clocks += step();
		check(t[k].name, z.hl, t[k].hl2);
		check("... DE", z.de, t[k].de2);
		check("... BC", z.bc, t[k].bc2);
		check("... rounds", rounds, t[k].rounds);
		check("... clocks", clocks, t[k].clocks);
		check("... F", z.f, t[k].f | (n & 1));
	}
	/* 0 before it means 65536 rounds (UM, LDIR) */
	START("\xed\xb0");
	step();
	check("LDIR, BC 0: goes on", z.pc, 0x1000);
	check("LDIR, BC 0: BC", z.bc, 0xffff);
}

/* UM, ADC HL,ss and SBC HL,ss: "Z is set if result is 0".  In the lists only SBC HL,HL has such a result.  The rest of
 * F: S is bit 15, H and C are the carries out of the bits 11 and 15, P is the overflow, N is set by SBC */
static void zero16(void)
{
	static const struct { const char *name; uint8_t op; uint16_t hl, bc; uint8_t carry, f; uint16_t sum; } t[] = {
		{ "ADC HL: FFFF + 0 + 1", 0x4a, 0xffff, 0, 1, 0x51, 0 },
		{ "ADC HL: 8000 + 8000", 0x4a, 0x8000, 0x8000, 0, 0x45, 0 },
		{ "ADC HL: 0 + 0", 0x4a, 0, 0, 0, 0x40, 0 },
		{ "ADC HL: FFFF + 2", 0x4a, 0xffff, 2, 0, 0x11, 1 },
		{ "ADC HL: FF + 1", 0x4a, 0xff, 1, 0, 0, 0x100 },
		{ "SBC HL: 1234 - 1233 - 1", 0x42, 0x1234, 0x1233, 1, 0x42, 0 },
		{ "SBC HL: 0 - FFFF - 1", 0x42, 0, 0xffff, 1, 0x53, 0 },
		{ "SBC HL: 1234 - 1233", 0x42, 0x1234, 0x1233, 0, 0x02, 1 },
	};

	for (unsigned k = 0; k < sizeof t / sizeof *t; k++) {
		START("\xed");
		mem[0x1001] = t[k].op;
		z.hl = t[k].hl;
		z.bc = t[k].bc;
		z.f = t[k].carry;
		check("ADC HL and SBC HL: clocks", step(), 15);
		check(t[k].name, z.hl, t[k].sum);
		check("... F", z.f, t[k].f);
	}
}

/* The address bus has 16 lines (UM, pin A15-A0) and the pairs 16 bits, so behind FFFF comes 0000 */
static void round_the_end(void)
{
	START("\x2a\xff\xff");	/* LD HL,(FFFF) */
	mem[0xffff] = 0x34;
	mem[0] = 0x12;
	step();
	check("LD HL,(FFFF)", z.hl, 0x1234);
	check("LD HL,(FFFF): second address", seen[4].address, 0);

	START("\xe3");			/* EX (SP),HL */
	z.sp = 0xffff;
	z.hl = 0x5678;
	mem[0xffff] = 0x34;
	mem[0] = 0x12;
	step();
	check("EX (SP),HL at FFFF: HL", z.hl, 0x1234);
	check("EX (SP),HL at FFFF: low byte", mem[0xffff], 0x78);
	check("EX (SP),HL at FFFF: high byte", mem[0], 0x56);
	check("EX (SP),HL at FFFF: SP", z.sp, 0xffff);

	START("\xe5\xf1");		/* PUSH HL, POP AF */
	z.sp = 1;
	z.hl = 0x5678;
	step();
	check("PUSH with SP 1: high byte", mem[0], 0x56);
	check("PUSH with SP 1: low byte", mem[0xffff], 0x78);
	check("PUSH with SP 1: SP", z.sp, 0xffff);
	step();
	check("POP with SP FFFF", z.af, 0x5678);
	check("POP with SP FFFF: SP", z.sp, 1);

	START("");			/* an instruction over the end: LD BC,1234h at FFFE */
	memcpy(mem + 0xfffe, "\x01\x34", 2);
	mem[0] = 0x12;
	z.pc = 0xfffe;
	step();
	check("LD BC,nn at FFFE", z.bc, 0x1234);
	check("LD BC,nn at FFFE: PC", z.pc, 1);

	START("\xdd\x7e\xfe\xfd\x77\x01");	/* LD A,(IX-2)  LD (IY+1),A */
	z.ix = 1;
	z.iy = 0xffff;
	mem[0xffff] = 0x99;
	step();
	step();
	check("LD A,(IX-2) with IX 1", z.a, 0x99);
	check("LD (IY+1),A with IY FFFF", mem[0], 0x99);

	START("");
	mem[0] = 0x18;			/* JR back over 0000: 0002 - 4 */
	mem[1] = 0xfc;
	z.pc = 0;
	step();
	check("JR over the beginning", z.pc, 0xfffe);
}

/* UM, "DAA": after ADD, ADC, SUB or SBC of two numbers in BCD, A is the right number in BCD and C its carry */
static void decimal(void)
{
	unsigned bad = 0;
#define BCD(n) (uint8_t)((n) / 10 % 10 << 4 | (n) % 10)

	for (unsigned k = 0; k < 100 * 100 * 4; k++) {
		int a = (int)(k % 100), b = (int)(k / 100 % 100), carry = (int)(k / 10000 & 1), sub = k >= 20000;
		int want = sub ? a - b - carry : a + b + carry, out = want < 0 || want > 99;

		START("\x88\x27");
		mem[0x1000] = sub ? 0x98 : 0x88;	/* SBC A,B or ADC A,B; then DAA */
		z.a = BCD(a);
		z.b = BCD(b);
		z.f = (uint8_t)carry;
		step();
		step();
		bad += z.a != BCD(want + 100) || (z.f & 1) != out;
	}
	check("DAA: wrong sums and differences of 40000", bad, 0);
}

/* UM, "DAA", all rows of the table: N and C before, the upper digit, H, the lower digit, the number added, C after.
 * S, Z and P are those of A and N stays (UM); the bits 3 and 5 are those of A (Undoc 2.3).  H is not in the table:
 * only the lists have it */
static void table(void)
{
	static const struct { uint8_t n, c, high0, high1, h, low0, low1, add, after; } row[] = {
		{ 0, 0, 0x0, 0x9, 0, 0x0, 0x9, 0x00, 0 }, { 0, 0, 0x0, 0x8, 0, 0xa, 0xf, 0x06, 0 },
		{ 0, 0, 0x0, 0x9, 1, 0x0, 0x3, 0x06, 0 }, { 0, 0, 0xa, 0xf, 0, 0x0, 0x9, 0x60, 1 },
		{ 0, 0, 0x9, 0xf, 0, 0xa, 0xf, 0x66, 1 }, { 0, 0, 0xa, 0xf, 1, 0x0, 0x3, 0x66, 1 },
		{ 0, 1, 0x0, 0x2, 0, 0x0, 0x9, 0x60, 1 }, { 0, 1, 0x0, 0x2, 0, 0xa, 0xf, 0x66, 1 },
		{ 0, 1, 0x0, 0x3, 1, 0x0, 0x3, 0x66, 1 }, { 1, 0, 0x0, 0x9, 0, 0x0, 0x9, 0x00, 0 },
		{ 1, 0, 0x0, 0x8, 1, 0x6, 0xf, 0xfa, 0 }, { 1, 1, 0x7, 0xf, 0, 0x0, 0x9, 0xa0, 1 },
		{ 1, 1, 0x6, 0x7, 1, 0x6, 0xf, 0x9a, 1 },
	};
	unsigned bad = 0, all = 0;

	for (unsigned k = 0; k < sizeof row / sizeof *row; k++)
		for (unsigned a = row[k].high0 << 4; a < (row[k].high1 + 1u) << 4; a++) {
			unsigned r = (a + row[k].add) & 0xff, ones = 0;

			if ((a & 15) < row[k].low0 || (a & 15) > row[k].low1)
				continue;
			START("\x27");
			z.a = (uint8_t)a;
			z.f = (uint8_t)(row[k].n << 1 | row[k].h << 4 | row[k].c);
			step();
			for (unsigned b = 0; b < 8; b++)
				ones += r >> b & 1;
			all++;
			bad += z.a != r || (z.f & 0xef) != ((r & 0xa8) | (r ? 0 : 0x40) | (ones & 1 ? 0 : 4) |
							    row[k].n << 1 | row[k].after);
		}
	check("DAA: values in the table", all, 684);
	check("DAA: wrong values of the table", bad, 0);
}

int main(int n, char **v)
{
	int bad = lists(n - 1, v + 1);

	reset();
	modes();
	enable();
	nmi();
	halt();
	refresh();
	parity();
	prefixes();
	holes();
	block();
	last_round();
	zero16();
	round_the_end();
	decimal();
	table();
	check("bus: addresses of 16 bits, values of 8", wide, 0);	/* in the lists too */
	printf("direct checks: %u, %u wrong\n", checks, failed);
	return bad || failed;
}
