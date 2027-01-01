/* SPDX-License-Identifier: MIT
 *
 * cpu.c [LISTS | XX.bin...]: checks ../cpu.h.  With the lists of SingleStepTests/65x02 (nes6502/v1) as cpu.py turns
 * them: a folder, or single files.  There each case is one instruction: all registers and every access in its order,
 * address, byte and kind; the memory before and after follows from the accesses (cpu.py checks that).
 *
 * Without them: what no list has, and a sum over cases made up here (below).
 * - when an instruction looks at the interrupt lines: for each of the 256 codes, and for each clock of it, an IRQ that
 *   is there only in that clock, and an edge of the NMI;
 * - the sequence of BRK, IRQ and NMI, and who gets it when an NMI comes in its middle; reset; a processor that stopped;
 * - clocks of a DMA inside an instruction: the odd stores, and interrupts in its last clock;
 * - addition and subtraction for all values, against the meaning of the flags and not against the formula of cpu.h;
 * - a sum over registers and accesses of 64 made-up cases for each code.  The numbers in sums[] were written down when
 *   all lists were right.  They say nothing new, they find a mistake where the lists are not at hand.
 * Returns 1 if anything is wrong.  cpu_mutants.txt has mistakes that it must find, all of them without the lists.
 *
 *   python3 cpu.py V1-DIRECTORY LISTS
 *   cc -std=gnu11 -O2 -Wall -Wextra -o cpu cpu.c
 *   ./cpu LISTS
 *
 * Written from: the lists and their README; facts/cpu.md, whose numbers stand with the checks.  No source of an
 * emulator was read for it.
 */
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../nes.h"

nes_t nes;

/* ---- the bus: 64 KiB, a log of all accesses, interrupt lines that are written down for each clock before ---- */
#define MOST 64
typedef struct { uint16_t a; uint8_t v, write; } access_t;
static uint8_t mem[0x10000];
static access_t seen[MOST];
static unsigned accesses;
static bool irq_at[MOST], nmi_at[MOST];		/* [k]: in clock k, the first is 1 */
static unsigned hold_in, hold_for;		/* so many clocks of a DMA stand in front of access number hold_in */
static void cpu_lines(bool nmi_edge, bool irq);

static void clock_over(void)
{
	nes.clk++;
	cpu_lines(nes.clk < MOST && nmi_at[nes.clk], nes.clk < MOST && irq_at[nes.clk]);
}
static void note(uint16_t a, uint8_t v, uint8_t write)
{
	if (accesses < MOST)
		seen[accesses] = (access_t){ a, v, write };
	accesses++;
}
uint8_t bus_read(uint16_t a)
{
	if (accesses + 1 == hold_in)
		for (unsigned k = 0; k < hold_for; k++)
			clock_over();
	note(a, mem[a], 0);
	clock_over();
	return mem[a];
}
void bus_write(uint16_t a, uint8_t v)
{
	mem[a] = v;
	note(a, v, 1);
	clock_over();
}
#include "../cpu.h"

/* ---- reports ---- */
static unsigned checks, wrong;
static void check(bool right, const char *what, unsigned code, unsigned number)
{
	checks++;
	if (right)
		return;
	if (wrong++ < 20)
		printf("wrong: %s, code %02x, %u\n", what, code, number);
}

static void fresh(void)
{
	accesses = 0;
	nes.clk = 0;
	hold_in = hold_for = 0;
	memset(irq_at, 0, sizeof irq_at);
	memset(nmi_at, 0, sizeof nmi_at);
}
static void start(unsigned pc, unsigned p)
{
	fresh();
	memset(&nes.cpu, 0, sizeof nes.cpu);
	nes.cpu.pc = (uint16_t)pc;
	nes.cpu.p = (uint8_t)(p & ~(FLAG_B | FLAG_U));
	nes.cpu.s = 0xf0;
}
static bool jams(unsigned code) { return (code & 0x1f) == 0x12 || (code & 0x9f) == 0x02; }

/* ---- the lists ---- */
static unsigned files, cases, unlike;
static void registers(const uint8_t *r)
{
	memset(&nes.cpu, 0, sizeof nes.cpu);
	nes.cpu.pc = (uint16_t)(r[0] | r[1] << 8);
	nes.cpu.s = r[2];
	nes.cpu.a = r[3];
	nes.cpu.x = r[4];
	nes.cpu.y = r[5];
	nes.cpu.p = r[6] & ~(FLAG_B | FLAG_U);
}
static void list(const char *name)
{
	FILE *f = fopen(name, "rb");
	static uint8_t data[4 << 20];
	size_t size, at = 0;
	unsigned bad = 0, n = 0;

	if (!f) {
		perror(name);
		exit(1);
	}
	size = fread(data, 1, sizeof data, f);
	fclose(f);
	for (; at + 17 <= size; n++) {
		const uint8_t *before = data + at, *after = before + 7, *clocks = before + 17;
		unsigned count = before[14], writes = before[15] | before[16] << 8;
		cpu_t got, want;
		bool good;

		fresh();
		for (unsigned k = count; k--; )		/* the first read of an address says what was there */
			if (!(writes >> k & 1))
				mem[clocks[3 * k] | clocks[3 * k + 1] << 8] = clocks[3 * k + 2];
		registers(after);
		want = nes.cpu;
		if (clocks[2] == 0xab) {			/* LXA: the lists have K = EE, the console FF (cpu.md 19.6) */
			want.a = want.x = clocks[5];
			want.p = (uint8_t)((want.p & ~(FLAG_N | FLAG_Z)) | (clocks[5] & 0x80) | (clocks[5] ? 0 : FLAG_Z));
		}
		registers(before);
		do
			cpu_step();
		while (nes.cpu.jammed && accesses < count);
		got = nes.cpu;
		good = accesses == count && got.pc == want.pc && got.s == want.s && got.a == want.a &&
			got.x == want.x && got.y == want.y && got.p == want.p;
		for (unsigned k = 0; k < count && good; k++)
			good = seen[k].a == (clocks[3 * k] | clocks[3 * k + 1] << 8) &&
				seen[k].v == clocks[3 * k + 2] && seen[k].write == (writes >> k & 1);
		if (!good && !bad++)
			printf("%s: case %u is the first that is not right\n", name, n);
		at += 17 + 3 * count;
	}
	if (at != size || !n) {
		printf("%s: not a list\n", name);
		exit(1);
	}
	files++;
	cases += n;
	unlike += bad;
	if (bad)
		printf("%s: %u of %u cases are not right\n", name, bad, n);
}
static void lists(const char *name)
{
	DIR *d = opendir(name);
	char path[4096];

	if (!d) {
		list(name);
		return;
	}
	for (struct dirent *e; (e = readdir(d)); )
		if (strlen(e->d_name) == 6 && !strcmp(e->d_name + 2, ".bin")) {
			snprintf(path, sizeof path, "%s/%s", name, e->d_name);
			list(path);
		}
	closedir(d);
}

/* ---- interrupts: when does it look? ---- */
/* One instruction at 0300, whose operand is 04 10, with registers that let no address lie in the program or at a
 * vector.  way: for branches, 0 not taken, 1 taken, 2 taken into another page; else crossing a page or not */
static void program(unsigned code, unsigned way, unsigned p)
{
	static const uint8_t flag_of[4] = { FLAG_N, FLAG_V, FLAG_C, FLAG_Z };

	memset(mem, 0xea, sizeof mem);
	mem[0x0300] = (uint8_t)code;
	mem[0x0301] = way == 2 && (code & 0x1f) == 0x10 ? 0x80 : 0x04;
	mem[0x0302] = 0x10;
	mem[0x0004] = 0xf0;			/* the pointer of (d),Y */
	mem[0x0005] = 0x10;
	mem[0xfffa] = 0x00; mem[0xfffb] = 0x90;
	mem[0xfffc] = 0x00; mem[0xfffd] = 0xa0;
	mem[0xfffe] = 0x00; mem[0xffff] = 0xb0;
	if ((code & 0x1f) == 0x10) {
		unsigned f = flag_of[code >> 6];
		bool if_set = code & 0x20;

		p = (if_set == (way > 0)) ? p | f : p & ~f;
	}
	start(0x0300, p);
	nes.cpu.a = 0x5a;
	nes.cpu.x = nes.cpu.y = way ? 0xff : 0x01;
	memset(mem + 0x1f0, p & FLAG_I, 16);	/* what PLP and RTI pull: the same I */
}

static void looks(void)
{
	for (unsigned code = 0; code < 256; code++)
		for (unsigned way = 0; way < 3; way++) {
			bool branch = (code & 0x1f) == 0x10;
			unsigned n, last;

			if (jams(code) || (way == 2 && !branch))
				continue;
			program(code, way, 0);
			cpu_step();
			n = accesses;
			last = code == 0 ? 0 : branch ? (way == 2 ? 3 : 1) : n - 1;	/* 9.4, 9.5 */
			check(nes.cpu.take == TAKE_NOTHING && !nes.cpu.nmi_late, "quiet lines", code, way);
			for (unsigned k = 1; k <= n; k++) {
				bool sees = last && (k == last || (branch && k == 1));

				program(code, way, 0);			/* an IRQ in clock k alone: 9.3 */
				irq_at[k] = true;
				cpu_step();
				check(nes.cpu.take == (sees ? TAKE_IRQ : TAKE_NOTHING), "IRQ in one clock", code, k);
				if (code != 0x28 && code != 0x40 && code != 0x58) {
					program(code, way, FLAG_I);
					memset(irq_at, 1, sizeof irq_at);
					cpu_step();
					check(nes.cpu.take == TAKE_NOTHING, "IRQ with I = 1", code, k);
				}
				program(code, way, FLAG_I);		/* an edge in clock k: 9.2 */
				nmi_at[k] = true;
				cpu_step();
				check(nes.cpu.take == (k <= last ? TAKE_NMI : TAKE_NOTHING), "NMI", code, k);
				check(code == 0 || nes.cpu.nmi_late == (k > last), "NMI too late", code, k);
				program(code, way, 0);			/* both: 9.9 */
				nmi_at[k] = irq_at[k] = true;
				cpu_step();
				check(nes.cpu.take == (k <= last ? TAKE_NMI : TAKE_NOTHING), "NMI and IRQ", code, k);
			}
		}

	/* an NMI that came too late is taken behind the next instruction, and only once */
	program(0xea, 0, FLAG_I);
	nmi_at[2] = true;
	cpu_step();
	check(nes.cpu.take == TAKE_NOTHING && nes.cpu.nmi_late, "NMI in the last clock", 0xea, 0);
	cpu_step();
	check(nes.cpu.take == TAKE_NMI && !nes.cpu.nmi_late, "NMI after the next instruction", 0xea, 1);
	cpu_step();
	check(nes.cpu.pc == 0x9000 && nes.cpu.take == TAKE_NOTHING && !nes.cpu.nmi_late, "NMI taken", 0xea, 2);
	cpu_step();
	check(nes.cpu.take == TAKE_NOTHING, "one edge, one NMI", 0xea, 3);

	/* I changes behind the look of CLI, SEI, PLP and before that of RTI: 9.5, 9.6 */
	static const struct { uint8_t code, before, pulled, take, after; } change[] = {
		{ 0x58, FLAG_I, 0, TAKE_NOTHING, 0 }, { 0x78, 0, 0, TAKE_IRQ, FLAG_I },
		{ 0x28, FLAG_I, 0, TAKE_NOTHING, 0 }, { 0x28, 0, FLAG_I, TAKE_IRQ, FLAG_I },
		{ 0x40, FLAG_I, 0, TAKE_IRQ, 0 }, { 0x40, 0, FLAG_I, TAKE_NOTHING, FLAG_I } };
	for (unsigned k = 0; k < sizeof change / sizeof *change; k++) {
		program(change[k].code, 0, change[k].before);
		memset(mem + 0x1f0, change[k].pulled, 16);
		memset(irq_at, 1, sizeof irq_at);
		cpu_step();
		check(nes.cpu.take == change[k].take, "I changes", change[k].code, k);
		check((nes.cpu.p & FLAG_I) == change[k].after, "I behind it", change[k].code, k);
		if (change[k].take == TAKE_NOTHING && !change[k].after) {	/* then behind the next one */
			cpu_step();
			check(nes.cpu.take == TAKE_IRQ, "the instruction after it", change[k].code, k);
		}
	}

	/* clocks of a DMA in front of the last access: the look is at the last one of them (19.2) */
	program(0xad, 0, 0);
	hold_in = 4;
	hold_for = 4;
	irq_at[7] = true;
	cpu_step();
	check(nes.clk == 8 && nes.cpu.take == TAKE_IRQ, "IRQ in the last clock of a DMA", 0xad, 0);
	program(0xad, 0, 0);
	hold_in = 4;
	hold_for = 4;
	irq_at[3] = irq_at[8] = true;
	cpu_step();
	check(nes.cpu.take == TAKE_NOTHING, "IRQ only before and behind a DMA", 0xad, 0);
}

/* ---- the sequence: 9.7, 9.8, 4.2 ---- */
static void expect(const char *what, const access_t *want, unsigned n)
{
	check(accesses == n, what, 0, 100 + accesses);
	for (unsigned k = 0; k < n && k < accesses; k++)
		check(seen[k].a == want[k].a && seen[k].write == want[k].write &&
			(!want[k].write || seen[k].v == want[k].v), what, 0, k + 1);
}

static void sequences(void)
{
	enum { BRK, IRQ, NMI };

	for (unsigned who = BRK; who <= NMI; who++)
		for (unsigned k = 0; k <= 7; k++) {		/* an edge of the NMI in clock k; 0: none */
			bool first = who == NMI || (k >= 1 && k <= 4);
			unsigned to = first ? 0xfffa : 0xfffe;
			access_t want[7] = { { 0x0300, 0, 0 }, { who == BRK ? 0x0301 : 0x0300, 0, 0 },
				{ 0x1f0, 0x03, 1 }, { 0x1ef, who == BRK ? 0x02 : 0x00, 1 },
				{ 0x1ee, who == BRK ? 0xfb : 0xeb, 1 },
				{ (uint16_t)to, 0, 0 }, { (uint16_t)(to + 1), 0, 0 } };
			bool left = k > 4;

			program(0, 0, 0xcb);
			nes.cpu.take = who == IRQ ? TAKE_IRQ : who == NMI ? TAKE_NMI : TAKE_NOTHING;
			if (k)
				nmi_at[k] = true;
			memset(irq_at, 1, sizeof irq_at);
			cpu_step();
			expect(who == BRK ? "BRK" : who == IRQ ? "IRQ" : "NMI", want, 7);
			check(nes.cpu.p == (0xcb | FLAG_I) && nes.cpu.s == 0xed && nes.cpu.a == 0x5a,
				"registers behind it", who, k);
			check(nes.cpu.pc == (first ? 0x9000 : 0xb000), "where it goes", who, k);
			check(nes.cpu.take == TAKE_NOTHING && nes.cpu.nmi_late == left, "what is left", who, k);
			cpu_step();
			check(nes.cpu.take == (left ? TAKE_NMI : TAKE_NOTHING), "behind the first instruction", who, k);
		}
	program(0xea, 0, 0);				/* an NMI that came late has the sequence of an IRQ */
	nes.cpu.take = TAKE_IRQ;
	nes.cpu.nmi_late = 1;
	cpu_step();
	check(nes.cpu.pc == 0x9000 && !nes.cpu.nmi_late, "a late NMI and an IRQ", 1, 0);

	program(0x02, 0, 0xcb);				/* stopped: no interrupt, one clock each time */
	memset(irq_at, 1, sizeof irq_at);
	memset(nmi_at, 1, sizeof nmi_at);
	cpu_step();
	check(nes.cpu.jammed && nes.cpu.take == TAKE_NOTHING && accesses == 5, "stopped", 2, 0);
	for (unsigned k = 0; k < 9; k++)
		cpu_step();
	check(accesses == 14 && seen[13].a == 0xffff && nes.cpu.pc == 0x0301, "stopped for ever", 2, 1);

	static const access_t quiet[7] = { { 0x301, 0, 0 }, { 0x301, 0, 0 }, { 0x101, 0, 0 }, { 0x100, 0, 0 },
		{ 0x1ff, 0, 0 }, { 0xfffc, 0, 0 }, { 0xfffd, 0, 0 } };
	fresh();
	nes.cpu.s = 1;
	nes.cpu.x = 0x77;
	nes.cpu.take = TAKE_RESET;
	nes.cpu.nmi_late = 1;
	cpu_step();
	expect("reset", quiet, 7);
	check(!nes.cpu.jammed && nes.cpu.pc == 0xa000 && nes.cpu.s == 0xfe && nes.cpu.p == (0xcb | FLAG_I) &&
		nes.cpu.a == 0x5a && nes.cpu.x == 0x77 && !nes.cpu.nmi_late && !nes.cpu.take,
		"registers behind a reset", 0, 0);
}

/* ---- the odd stores with a DMA in clock `hold_in`: 8.9 ---- */
static void odd_stores(void)
{
	static const struct { uint8_t code, dummy, x, y, v; } store[] = {
		{ 0x9c, 4, 0x01, 0xff, 0xff }, { 0x9e, 4, 0xff, 0x01, 0xff }, { 0x9f, 4, 0x3f, 0x01, 0x1a },
		{ 0x9b, 4, 0x3f, 0x01, 0x1a }, { 0x93, 5, 0x3f, 0x01, 0x1a } };

	for (unsigned k = 0; k < sizeof store / sizeof *store; k++)
		for (unsigned at = 0; at <= store[k].dummy; at++) {
			program(store[k].code, 0, 0);
			nes.cpu.x = store[k].x;
			nes.cpu.y = store[k].y;
			hold_in = at;
			hold_for = 3;
			cpu_step();
			check(seen[accesses - 1].write && seen[accesses - 1].v ==
				(at == store[k].dummy ? store[k].v : store[k].v & 0x11), "odd store", store[k].code, at);
			check(seen[accesses - 1].a == (store[k].code == 0x93 ? 0x10f1 : 0x1005),
				"where it goes", store[k].code, at);
		}
	program(0x9e, 1, 0);				/* over a page: 10F0 + 20, the high byte is X and 11 */
	mem[0x0301] = 0xf0;
	nes.cpu.x = 0x3e;
	nes.cpu.y = 0x20;
	hold_in = 4;
	hold_for = 3;
	cpu_step();
	check(seen[4].a == 0x1010 && seen[4].v == 0x3e, "over a page with a DMA", 0x9e, 0);
}

/* ---- addition and subtraction: 5.2 ---- */
static void sums_and_differences(void)
{
	for (unsigned code = 0x69; code <= 0xe9; code += 0x80)
		for (unsigned k = 0; k < 1 << 18; k++) {
			unsigned a = k & 255, m = k >> 8 & 255, c = k >> 16 & 1, d = k >> 17;
			int with = code == 0x69 ? (int8_t)a + (int8_t)m + (int)c : (int8_t)a - (int8_t)m - 1 + (int)c;
			int plain = code == 0x69 ? (int)(a + m + c) : (int)a - (int)m - 1 + (int)c;
			unsigned want = d * FLAG_D | (with < -128 || with > 127) * FLAG_V |
				((plain & 0xff) == 0) * FLAG_Z | (plain & 0x80) | (code == 0x69 ? plain > 255 : plain >= 0);

			start(0x0300, c | d * FLAG_D);
			mem[0x0300] = (uint8_t)code;
			mem[0x0301] = (uint8_t)m;
			nes.cpu.a = (uint8_t)a;
			cpu_step();
			check(nes.cpu.a == (plain & 0xff) && nes.cpu.p == want, code == 0x69 ? "ADC" : "SBC", code, k);
		}
}

/* ---- made-up cases ---- */
static uint32_t state;
static unsigned made_up(void)
{
	state = state * 1664525 + 1013904223;
	return state >> 24;
}
static uint32_t mix(uint32_t h, uint32_t v)
{
	h = (h ^ v) * 16777619u;
	return h ^ h >> 15;
}
static uint32_t sum_of(unsigned code)
{
	uint32_t h = 2166136261u;

	state = code + 1;
	for (unsigned k = 0; k < sizeof mem; k++)
		mem[k] = (uint8_t)made_up();
	for (unsigned n = 0; n < 64; n++) {
		unsigned low = made_up();

		start(made_up() << 8 | low, made_up());
		nes.cpu.a = (uint8_t)made_up();
		nes.cpu.x = (uint8_t)made_up();
		nes.cpu.y = (uint8_t)made_up();
		nes.cpu.s = (uint8_t)made_up();
		mem[nes.cpu.pc] = (uint8_t)code;
		do
			cpu_step();
		while (nes.cpu.jammed && accesses < 11);
		for (unsigned k = 0; k < accesses; k++)
			h = mix(h, seen[k].a | (uint32_t)seen[k].v << 16 | (uint32_t)seen[k].write << 24);
		h = mix(h, nes.cpu.pc | (uint32_t)nes.cpu.s << 16 | (uint32_t)nes.cpu.p << 24);
		h = mix(h, nes.cpu.a | (uint32_t)nes.cpu.x << 8 | (uint32_t)nes.cpu.y << 16);
	}
	return h;
}
static const uint32_t sums[256] = {
	0xa5ff3550, 0xb9e62b81, 0x8759a2e6, 0x38e0b9ae, 0xff9bd744, 0x3ad8cb94, 0xc2acb234, 0xe880ffcb,
	0x23478907, 0x4d76f1f9, 0x373c49b0, 0x9a639245, 0x92fc58ca, 0x29903a10, 0x0ff6f72f, 0x2dc02b96,
	0x0b83135b, 0x70951caa, 0x41ec5906, 0x06121440, 0x2aecd647, 0xf0e48be8, 0x61801c7e, 0xc3b37d67,
	0xdb156925, 0x9c39536e, 0x6778f36d, 0x8889442c, 0x1074af1e, 0xf057af03, 0x6114ee3d, 0xb161bf50,
	0x5bbe8577, 0x78cf64ea, 0x01d6caf1, 0xf25f42a1, 0x455ff0d1, 0x6d41e944, 0xd91749f5, 0x65425233,
	0x707ce7e8, 0x6230c444, 0xf9a278f4, 0xa9c3094a, 0xa30f6e5b, 0x3e2e7d68, 0xe8d651ac, 0xad689709,
	0xd6b413d8, 0x26d80446, 0x188f18af, 0x0611280a, 0x8a8d64b1, 0x5776058e, 0xb9931603, 0x3ffe0107,
	0x65c2d74e, 0x106add9e, 0x1b08be42, 0x1b963b86, 0x1bac4370, 0x31719cec, 0xcad17d65, 0x8aab9da2,
	0x05ecedd5, 0xad4f05b9, 0x598bf4ce, 0x39c737c4, 0x40dc6c14, 0x385e3cad, 0xe43d6dea, 0x94d2247d,
	0x9bbcda80, 0x67625553, 0xfa3cb0b4, 0x52e96a76, 0x45e31504, 0xddbea832, 0xa057d2a7, 0xfdb8cfd4,
	0x2be324fa, 0xa0c90813, 0x39122adc, 0x307f42e1, 0x195135d2, 0xb5c60438, 0x274bee95, 0x325c5eeb,
	0x7b15f0b5, 0x1b8b6e27, 0x25eb78a4, 0xd38d4986, 0x6e8f71aa, 0xda9cb47c, 0xb930065a, 0x664afcfe,
	0x64ccdeda, 0x2500f356, 0x08efc77c, 0x3ef3f126, 0xf9a7a76e, 0x066256b8, 0x7d208268, 0xe021df67,
	0x358ea653, 0x76a92b11, 0x0c16e565, 0xe735913e, 0xe28d7884, 0x8e3c5dbf, 0x5ca841eb, 0x5cd6b7fe,
	0x3a788830, 0x3a2efabe, 0x87847f28, 0xca77dea4, 0x439b8fd1, 0x47525c97, 0x62070f85, 0x9eb966b0,
	0x2b939cca, 0xa9388a48, 0x1517886c, 0x84e94f85, 0xd345d707, 0x4bc14c9f, 0x1383b912, 0xb42b3a16,
	0x43dfcf73, 0xd6171fef, 0x672e94eb, 0xf136fbf1, 0x3f139d18, 0x1a96a1aa, 0xf9da5d3c, 0xf509dcba,
	0x7f6d3274, 0x1638222b, 0x95984f58, 0x5205310f, 0x1da1d688, 0x1aab21d1, 0xd36fed01, 0x14d16d65,
	0x4bcf755d, 0x8ce016bf, 0x566e3a57, 0x4b635d49, 0xa9c380a3, 0xdbdc5066, 0x9a0e31c4, 0xcd8b8a6e,
	0x122f27ef, 0x637f2d81, 0x0cc49eab, 0xe437c301, 0xcd60f778, 0xb73dfeaf, 0x8877bbef, 0xcb8856f4,
	0xe159810f, 0x1e8cf13f, 0x7d21e11c, 0xa0c18e30, 0x02602883, 0x4a5f826f, 0xedaa8e52, 0xea4b60d2,
	0x06b58f75, 0x465b74f8, 0x34addd86, 0x09faff83, 0x714f4a3f, 0xa473f1d8, 0x68018f60, 0x0bca5364,
	0x3beb2494, 0x01024a93, 0x973e3989, 0x51e0e567, 0x2b770ee9, 0x351cbc4f, 0x04bbf968, 0x0149f2de,
	0x25d5aca7, 0x7685b8b9, 0x486a7155, 0xba9f1a8a, 0x1c49d28e, 0xa18db565, 0xf989be51, 0xdf2de1a7,
	0x48a476e0, 0x615a8fda, 0x4b9844c9, 0x9f186139, 0x1d04da12, 0x96cd8874, 0x03bdd3e3, 0xcc23d2c1,
	0x99e665fd, 0x34b24f4d, 0xf597bb29, 0x5947ff18, 0x1f7466da, 0x56a4d490, 0x4c003e6f, 0xe8be2519,
	0x8653b472, 0x91bca3a9, 0x3b2bc95a, 0x139071ea, 0xd33dd239, 0xd3af1938, 0xac6fc893, 0xfe755c4f,
	0x2d90a10b, 0x57621e0f, 0x1a317944, 0xd8d74cae, 0xd2cc39bf, 0x32a05cdd, 0x98714658, 0xe0abaeac,
	0x0da20b9c, 0xf1fe40ff, 0x6f9dcb4d, 0xe97bc382, 0xef3216a4, 0x4611de4d, 0x7b4e7a29, 0x86144785,
	0x7ce940ad, 0x66824101, 0x45bfb75a, 0xacc51be2, 0x397895fa, 0x391e9e56, 0x19ca3151, 0x45b78833,
	0xa4f1c9f5, 0x2a7c25c9, 0x5e2d205b, 0xe3097a33, 0x17527c20, 0xd28c226d, 0xb2aab6ad, 0xde60d8e7,
	0x655c4962, 0x331d5404, 0x0fe07d18, 0x2262feb7, 0x93e0165c, 0x38b2a22a, 0x54413874, 0xf2e0ee79,
};

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--sums")) {	/* makes the table above: only when all lists are right */
		for (unsigned code = 0; code < 256; code++)
			printf("0x%08x,%c", (unsigned)sum_of(code), code % 8 == 7 ? '\n' : ' ');
		return 0;
	}
	for (int k = 1; k < argc; k++)
		lists(argv[k]);
	if (argc > 1)
		printf("lists: %u files, %u cases, %u not right\n", files, cases, unlike);
	looks();
	sequences();
	odd_stores();
	sums_and_differences();
	for (unsigned code = 0; code < 256; code++)
		check(sum_of(code) == sums[code], "sum of made-up cases", code, 0);
	printf("%u checks without lists, %u wrong\n", checks, wrong);
	return wrong || unlike;
}
