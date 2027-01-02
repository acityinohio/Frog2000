/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.c [CASES [SEED]]: the same random instructions by cpu.h and by the assembly (cpu_mips.py).  Runs on the
 * console's processor, or in qemu: cpu_mips.sh.
 *
 * Each case: new registers, one to four instructions somewhere, 64 KiB of memory of which some pages are no plain memory, and
 * a moment at which the time is over.  Then the registers, the clock, all memory and every access to the other pages must be
 * the same.  Operands are often made so that an address lies at the end of a page or an index crosses it.  The program has
 * its codes from a list in which the official ones are more frequent.
 *
 * A known difference, which is left out here: a program that runs without a jump over the end of a piece of memory into another
 * one that lies elsewhere.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../nes.h"
#include "cpu_mips_regs.h"

static struct { uint32_t rd[257], wr[257]; struct cpu_mips st; uint8_t room[CPU_BEFORE - 2056 - sizeof(struct cpu_mips)]; nes_t n; } all __attribute__((aligned(2048)));
#define nes all.n
#include "../cpu.h"
extern char cpu_mips_tables[], cpu_mips_end[];
void cpu_mips_run(nes_t *);

static uint8_t *slow, *fast;		/* 64 KiB each, and a second copy of each page elsewhere */
static uint8_t plain[256];		/* bit 0: may be read there, bit 1: written */
static uint8_t where[256];		/* and into which page it is written: on some boards not the one that is read there */
static uint8_t whence[256];		/* which page is read there */
#define READS(a) ((unsigned)whence[(a) >> 8 & 255] << 8 | ((a) & 255))
/* does the page behind p lie behind it in our memory, too? */
static int goes_on(unsigned p) { return p < 255 && all.rd[p] && all.rd[p + 1] == all.rd[p] + 256; }
typedef struct { uint32_t clk, a, v; } access_t;
static access_t log1[64], log2[64];
static unsigned n1, n2, n_wrote;
static uint16_t wrote[64];			/* by the simple one */
static uint32_t end_clk;
static uint32_t rnd_ = 1;
static uint32_t rnd(void) { rnd_ ^= rnd_ << 13; rnd_ ^= rnd_ >> 17; rnd_ ^= rnd_ << 5; return rnd_; }

/* ---- the simple one.  Only the last access of an instruction at a page that is no memory is compared: the assembly leaves
 * those with others before it to C */
static uint8_t device(uint32_t a, uint32_t clk) { return (uint8_t)((a * 77 + clk * 13) >> 3); }
uint8_t bus_read(uint16_t a)
{
	uint8_t v = slow[READS(a)];

	if (!(plain[a >> 8] & 1)) {
		v = device(a, (uint32_t)nes.clk);
		log1[n1++ & 63] = (access_t){ (uint32_t)nes.clk, a, 0x100 };
	}
	nes.clk++;
	cpu_lines(0, 0);
	return v;
}
void bus_write(uint16_t a, uint8_t v)
{
	if (plain[a >> 8] & 2) {
		slow[where[a >> 8] << 8 | (a & 255)] = v;
		wrote[n_wrote++ & 63] = (uint16_t)(where[a >> 8] << 8 | (a & 255));
	} else
		log1[n1++ & 63] = (access_t){ (uint32_t)nes.clk, a, v };
	nes.clk++;
	cpu_lines(0, 0);
}

/* ---- the fast one */
static uint8_t *at_page(unsigned p) { return fast + 0x100 * p; }
static uint32_t in(uint32_t a, uint32_t pc)
{
	uint32_t clk = end_clk - all.st.cy - 1;

	(void)pc;
	a &= 0xffff;
	if (plain[a >> 8] & 1)		/* behind FFFF */
		return a < 0x800 ? nes.ram[a] : fast[READS(a)];
	log2[n2++ & 63] = (access_t){ clk, a, 0x100 };
	return device(a, clk);
}
static uint32_t out(uint32_t a, uint32_t v, uint32_t pc)
{
	(void)pc;
	a &= 0xffff;
	if (plain[a >> 8] & 2)
		*(a < 0x800 ? nes.ram + a : fast + (where[a >> 8] << 8 | (a & 255))) = (uint8_t)v;
	else
		log2[n2++ & 63] = (access_t){ end_clk - all.st.cy - 1, a, v & 0xff };
	return 0;
}
static uint32_t waits(uint32_t pc) { (void)pc; return 0; }
static void from_asm(unsigned why)
{
	struct cpu_mips *s = &all.st;
	cpu_t *c = &nes.cpu;

	c->pc = (uint16_t)(s->pc - s->pcb);
	c->a = (uint8_t)s->a; c->x = (uint8_t)s->x; c->y = (uint8_t)s->y; c->s = (uint8_t)s->s;
	if ((s->a | s->x | s->y | s->s) >> 8 || s->cf > 1) {
		printf("a register is too large: %x %x %x %x %x\n", s->a, s->x, s->y, s->s, s->cf);
		exit(1);
	}
	c->p = (uint8_t)(s->di | s->cf | (s->vf >> 1 & 64) | (s->nz >> 31 << 7) | (!s->nz || why == 3 ? 2 : 0));
}
static unsigned why_;
static void c_(unsigned why)
{
	from_asm(why);
	why_ = why;
	all.st.stop = 1;
}
static int to_asm(void)
{
	struct cpu_mips *s = &all.st;
	const cpu_t *c = &nes.cpu;

	if ((c->p & 0x82) == 0x82 || !all.rd[c->pc >> 8])
		return 0;
	s->pc = all.rd[c->pc >> 8] + (c->pc & 255);
	s->pcb = s->pc - c->pc;
	s->a = c->a; s->x = c->x; s->y = c->y; s->s = c->s;
	s->nz = (c->p & 0x80u) << 24 | (c->p & 2 ? 0 : 1);
	s->cf = c->p & 1;
	s->vf = (c->p & 64u) << 1;
	s->di = c->p & 12;
	s->stop = 0;
	return 1;
}

static const char *bad(const cpu_t *a, const cpu_t *b, int32_t clk1, int32_t clk2, int all_of_it)
{
	if (a->pc != b->pc) return "PC";
	if (a->a != b->a) return "A";
	if (a->x != b->x) return "X";
	if (a->y != b->y) return "Y";
	if (a->s != b->s) return "S";
	if (a->p != b->p) return "P";
	if (clk1 != clk2) return "the clock";
	for (unsigned i = 0; i < n_wrote; i++)
		if (slow[wrote[i]] != fast[wrote[i]]) return "memory";
	if (all_of_it && memcmp(slow, fast, 0x10000)) return "memory (perhaps some cases ago)";
	if (n1 != n2 || memcmp(log1, log2, n1 * sizeof(log1[0]))) return "the accesses";
	return NULL;
}

int main(int argc, char **argv)
{
	unsigned long cases = argc > 1 ? strtoul(argv[1], NULL, 0) : 200000, in_asm = 0, in_c = 0, left_out = 0, by[4] = { 0 };
	static unsigned long asm_of[256], c_of[256];
	static uint8_t official[256];
	static const char *const codes = "00 01 05 06 08 09 0a 0d 0e 10 11 15 16 18 19 1d 1e 20 21 24 25 26 28 29 2a 2c 2d 2e 30 31 35 36 38 39 3d 3e 40 41 45 46 48 49 4a 4c 4d 4e 50 51 "
		"55 56 58 59 5d 5e 60 61 65 66 68 69 6a 6c 6d 6e 70 71 75 76 78 79 7d 7e 81 84 85 86 88 8a 8c 8d 8e 90 91 94 95 96 98 99 9a 9d a0 a1 a2 a4 a5 a6 a8 a9 aa ac ad ae b0 b1 "
		"b4 b5 b6 b8 b9 ba bc bd be c0 c1 c4 c5 c6 c8 c9 ca cc cd ce d0 d1 d5 d6 d8 d9 dd de e0 e1 e4 e5 e6 e8 e9 ea ec ed ee f0 f1 f5 f6 f8 f9 fd fe ";
	unsigned n_official = 0;
	uint8_t *block = malloc(0x10000 * 2 + 0x20000);

	if (argc > 2)
		rnd_ = (uint32_t)strtoul(argv[2], NULL, 0) * 2654435761u | 1;
	for (const char *p = codes; *p; p += 3)
		official[n_official++] = (uint8_t)strtoul(p, NULL, 16);
	slow = (uint8_t *)(((uintptr_t)block + 0xffff) & ~(uintptr_t)0xffff);
	fast = slow + 0x10000;
	if (!((uintptr_t)fast >> 31)) {
		puts("the memory lies below 80000000: the assembly cannot tell it from none");
		return 1;
	}
	all.st.tab = (uint32_t)(uintptr_t)cpu_mips_tables;
	all.st.f_in = (uint32_t)(uintptr_t)in;
	all.st.f_out = (uint32_t)(uintptr_t)out;
	all.st.f_c = (uint32_t)(uintptr_t)c_;
	all.st.f_wait = (uint32_t)(uintptr_t)waits;
	all.st.odd = 0x6000 >> 6;
	for (unsigned i = 0; i < 0x10000; i++)
		slow[i] = fast[i] = (uint8_t)rnd();
	for (unsigned long k = 0; k < cases; k++) {
		unsigned pc, count = 1 + rnd() % 4;
		cpu_t start, c1;
		int32_t clk1;
		const char *what;
		int in_stack;

		if (!(k & 63))			/* 0 to 7: the work RAM, as in the console; the others by chance */
			for (unsigned p = 0; p < 256; p++) {
				plain[p] = p < 8 ? 3 : (rnd() & 7) ? (rnd() & 1 ? 3 : 1) : rnd() & 1 ? 2 : 0;
				if (plain[p] == 2 || p == 0x3f || p == 0x40)	/* registers */
					plain[p] = 0;
				where[p] = (uint8_t)(p < 0x60 || (rnd() & 7) ? p : 0x60 + rnd() % 0xa0);
				whence[p] = (uint8_t)(p < 0x60 || (rnd() & 3) ? p : 0x60 + rnd() % 0xa0);
				all.rd[p] = plain[p] & 1 ? (uint32_t)(uintptr_t)(p < 8 ? nes.ram + 256 * p : at_page(whence[p])) : 0;
				all.wr[p] = plain[p] & 2 ? (uint32_t)(uintptr_t)(p < 8 ? nes.ram + 256 * p : at_page(where[p])) : 0;
			}
		do {
			pc = rnd() & 0xffff;
			if (!(rnd() & 7))
				pc = (pc & 0xff00) | 0xfc | (rnd() & 3);
		} while (!(plain[pc >> 8] & 1) || ((pc & 255) > 0xf0 && !goes_on(pc >> 8)));
		in_stack = !(rnd() & 63);
		if (in_stack)
			pc = 0x100 + rnd() % 0xf0;
		for (unsigned i = 0; i < 16; i++) {
			uint8_t v = (uint8_t)rnd();

			if (i == 0 || !(rnd() & 1))
				v = rnd() & 31 ? official[rnd() % n_official] : v;
			else if (!(rnd() & 3))
				v = (uint8_t)(0xfc + (rnd() & 7));
			slow[READS(pc + i)] = fast[READS(pc + i)] = v;
		}
		if ((slow[READS(pc)] == 0x9d || slow[READS(pc)] == 0x99) && !(rnd() & 3)) {		/* to 4000-401F, or just beside */
			unsigned a = 0x3f00 + rnd() % 0x130;

			slow[READS(pc + 1)] = fast[READS(pc + 1)] = (uint8_t)a;
			slow[READS(pc + 2)] = fast[READS(pc + 2)] = (uint8_t)(a >> 8);
		}
		memset(&nes.cpu, 0, sizeof(nes.cpu));
		nes.cpu.a = (uint8_t)rnd(); nes.cpu.x = (uint8_t)rnd(); nes.cpu.y = (uint8_t)rnd(); nes.cpu.s = (uint8_t)rnd();
		if (!(rnd() & 7)) nes.cpu.s = (uint8_t)(0xfd + (rnd() & 7));
		if (in_stack) nes.cpu.s = (uint8_t)(pc + rnd() % 10);		/* it may write over itself */
		if (!(rnd() & 7)) nes.cpu.a = 0;
		nes.cpu.p = (uint8_t)(rnd() & 0xcf);
		if ((nes.cpu.p & 0x82) == 0x82)
			nes.cpu.p &= 0x7d;
		nes.cpu.pc = (uint16_t)pc;
		start = nes.cpu;
		memcpy(nes.ram, fast, 0x800);
		nes.clk = 0;
		n1 = n2 = n_wrote = 0;
		end_clk = rnd() % 10 + (count - 1) * 3 + 1;
		clk1 = 0;
		/* the assembly first */
		{
			unsigned done = 0;
			int32_t clk2 = 0;
			cpu_t c2;

			int32_t upto = 0;
			int runs_over = 0, branched = 0, touched = 0, changed_i = 0;

			if (to_asm()) {
				all.st.cy = end_clk;
				cpu_mips_run(&nes);
				clk2 = (int32_t)(end_clk - all.st.cy);
				by[why_]++;
				if (why_ == 0 || why_ == 2 || why_ == 3)
					done = 1;
			}
			c2 = nes.cpu;
			upto = clk2;
			memcpy(fast, nes.ram, 0x800);
			/* and now the simple one, as many clocks */
			nes.cpu = start;
			nes.clk = 0;
			while (nes.clk < upto) {
				uint16_t from = nes.cpu.pc;
				unsigned had = n1;
				uint8_t code = slow[READS(from)];
				unsigned needs = code == 0x60 || code == 0x40 ? 0 : code == 0x4c || code == 0x6c || code == 0x20 ? 2 : 3;
				int32_t began = nes.clk;
				uint8_t had_p = nes.cpu.p;

				if (((from & 255) + needs) >> 8 && !goes_on(from >> 8))
					runs_over = 1;
				cpu_step();
				/* taken, and in its page: that one looks at the interrupts earlier */
				branched = (code & 0x1f) == 0x10 && nes.clk - began == 3;
				/* an instruction that reads on its way where registers notice it is for C.  Nobody does in 4000-4013,
				 * and behind 6000 only what all.st.odd says.  The byte behind a program at the end of a page can only
				 * be that of 2000, and that changes nothing */
				for (unsigned i = had; i < n1; i++)
					touched |= log1[i].clk != (uint32_t)nes.clk - 1 && log1[i].a < 0x6000 && log1[i].a - 0x4000 > 0x13 &&
						log1[i].a != from + 1u;
				changed_i |= (had_p ^ nes.cpu.p) & FLAG_I;	/* then the interrupts are to be looked at */
				asm_of[code]++;
				in_asm++;
				/* what was read on the way at a page that is no memory: only the last access counts */
				if (n1 > had + 1) {
					log1[had & 63] = log1[(n1 - 1) & 63];
					n1 = had + 1;
				}
				if (n1 > had && log1[had].clk != (uint32_t)nes.clk - 1)
					n1 = had;
				if (!(plain[from >> 8] & 1))
					runs_over = 1;
			}
			c1 = nes.cpu;
			clk1 = nes.clk;
			if (runs_over) {
				left_out++;
				memcpy(fast, slow, 0x10000);
				continue;
			}
			/* a JSR that hits itself is for C, which writes there what the assembly has written there already */
			if (!done && slow[READS(c2.pc)] == 0x20)
				slow[0x100 + c2.s] = fast[0x100 + c2.s] = (uint8_t)((c2.pc + 2) >> 8);
			/* when the time is over: after an instruction that reached it, and not before */
			what = bad(&c1, &c2, clk1, clk2, !(k & 127));
			if (!what && done && why_ != 3 && clk2 < (int32_t)end_clk)
				what = "stopped too early";
			if (!what && (why_ == 0 || why_ == 2) && done && branched != (why_ == 2))
				what = "a branch and none are not told apart";
			if (!what && touched)
				what = "a register was read on the way";
			if (!what && changed_i)
				what = "I is another one";
			if (!what && !done) {
				c_of[slow[READS(c2.pc)]]++;
				in_c++;
				if (clk2 >= (int32_t)end_clk && clk2)
					what = "stopped too late";
			}
			if (what) {
				printf("case %lu: WRONG: %s.  At %04x, why %u, until %u\n", k, what, pc, why_, end_clk);
				printf("  began   A %02x X %02x Y %02x S %02x P %02x:", start.a, start.x, start.y, start.s, start.p);
				for (unsigned i = 0; i < 14; i++)
					printf(" %02x", slow[READS(pc + i)]);
				printf("\n  simple  PC %04x A %02x X %02x Y %02x S %02x P %02x clock %d\n", c1.pc, c1.a, c1.x, c1.y, c1.s, c1.p, clk1);
				printf("  fast    PC %04x A %02x X %02x Y %02x S %02x P %02x clock %d\n", c2.pc, c2.a, c2.x, c2.y, c2.s, c2.p, clk2);
				for (unsigned i = 0; i < 0x10000; i++)
					if (slow[i] != fast[i]) {
						printf("  %04x: %02x %02x\n", i, slow[i], fast[i]);
						break;
					}
				for (unsigned i = 0; i < n1 || i < n2; i++)
					printf("  %u %04x %03x    %u %04x %03x\n", i < n1 ? log1[i].clk : 0, i < n1 ? log1[i].a : 0, i < n1 ? log1[i].v : 0,
					       i < n2 ? log2[i].clk : 0, i < n2 ? log2[i].a : 0, i < n2 ? log2[i].v : 0);
				return 1;
			}
		}
	}
	printf("cpu_mips: %lu cases right, %lu left out; %lu instructions in assembly, %lu times C was asked for one\n", cases - left_out, left_out, in_asm, in_c);
	printf("  ended: time %lu, rare %lu, branch %lu, N and Z %lu\n", by[0], by[1], by[2], by[3]);
	if (getenv("CODES"))
		for (unsigned i = 0; i < 256; i++)
			printf("%02x %6lu %6lu%s", i, asm_of[i], c_of[i], i % 4 == 3 ? "\n" : "   ");
	for (unsigned i = 0; i < n_official; i++)
		if (!asm_of[official[i]] && official[i] && official[i] != 0x40 && official[i] != 0x58 && official[i] != 0x78 && official[i] != 0xf8 && cases > 100000) {
			printf("WRONG: the assembly never did %02x\n", official[i]);
			return 1;
		}
	return 0;
}
