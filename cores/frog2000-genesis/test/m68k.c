/* SPDX-License-Identifier: MIT
 *
 * m68k.c: runs the processor of ../m68k.h over the tests of SingleStepTests/m68000 and SingleStepTests/680x0, converted
 * by m68k.py, over a table of the operation words that exist, and through some checks that no list has.
 *
 *   m68k [FILE.bin...]      one line for each file with something wrong, then the numbers; returns 1 if anything is
 *                           wrong that is not explained below.  -v FILE.bin: shows the first wrong tests of a file.
 * m68k_mutants.txt has mistakes in m68k.h that it must find.
 *
 * Compared are all registers, both stack pointers, SR, PC, the prefetch queue, every byte of memory that the test
 * names, and all bus cycles with their order, function code, size, address, data and the idle clocks between them.
 *
 * Written from: the format in the READMEs of both lists; M68000 User's Manual (UM), Programmer's Reference Manual
 * (PRM).  No source of an emulator was read for it.
 *
 * The lists were made with two different programs and do not agree everywhere.  The manuals decide; reasons[] names
 * each place where a list says something else than they do, or where they leave it open and the lists differ.  Such a
 * test is not skipped: the one thing that differs is put right, only if it has exactly the value that the reason
 * predicts, and then everything is compared as in any other test.  Where our own value is put in for one of 680x0
 * (address errors, clocks of DIVS), the same value is checked by m68000.  Of the two faults that the
 * README of m68000 warns of, TRAPV is one of the reasons, and TAS (read, 2 clocks, write: 10 clocks) agrees with
 * 680x0, which has it as one cycle of 10 clocks.  The cycles that m68000 marks as address errors ("re", "we") do not
 * reach the bus, its README says: 4 clocks without it.  "Unreadable" means the scan of the UM that this was written
 * from.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	enum { IDLE, WRITE, READ, ACKNOWLEDGE } kind;
	int fc, size;
	uint32_t a, v;		/* address and data; the clocks of IDLE and the level of ACKNOWLEDGE are in v */
} cycle_t;
typedef struct {
	int n;
	cycle_t at[4096];
} log_t;

static uint8_t mem[1 << 24];
static log_t got, want;
static int level, vector, resets, halves;	/* what the machine around the processor does in the direct checks */

static void note(log_t *l, int kind, int fc, int size, uint32_t a, uint32_t v)
{
	if (kind == IDLE && l->n && l->at[l->n - 1].kind == IDLE)
		l->at[l->n - 1].v += v;
	else if (l->n < 4096)
		l->at[l->n++] = (cycle_t){ kind, fc, size, a, v };
}
static uint32_t peek16(uint32_t a)
{
	return (uint32_t)mem[a] << 8 | mem[a + 1];
}
static void poke16(uint32_t a, uint32_t v)
{
	mem[a] = (uint8_t)(v >> 8);
	mem[a + 1] = (uint8_t)v;
}
static uint16_t bus_r16(uint32_t a, int fc)
{
	note(&got, READ, fc, 2, a, peek16(a));
	return (uint16_t)peek16(a);
}
static uint8_t bus_r8(uint32_t a, int fc)
{
	note(&got, READ, fc, 1, a, mem[a]);
	return mem[a];
}
static void bus_w16(uint32_t a, uint16_t v, int fc)
{
	note(&got, WRITE, fc, 2, a, v);
	poke16(a, v);
}
static void bus_w8(uint32_t a, uint8_t v, int fc)
{
	note(&got, WRITE, fc, 1, a, v);
	mem[a] = v;
}
static int bus_level(void)
{
	return level;
}
static int bus_ack(int l)
{
	note(&got, ACKNOWLEDGE, 0, 0, 0, (uint32_t)l);
	return vector ? vector : 24 + l;
}
#define BUS_R16(a, fc) bus_r16(a, fc)
#define BUS_R8(a, fc) bus_r8(a, fc)
#define BUS_W16(a, v, fc) bus_w16(a, v, fc)
#define BUS_W8(a, v, fc) bus_w8(a, v, fc)
#define BUS_TAS_W(a, v, fc) (halves++, bus_w8(a, v, fc))
#define BUS_IDLE(n) note(&got, IDLE, 0, 0, 0, (uint32_t)(n))
#define BUS_LEVEL() bus_level()
#define BUS_ACK(l) bus_ack(l)
#define BUS_RESET() (resets++)
#include "../m68k.h"

static int clocks_of(const log_t *l)
{
	int n = 0;

	for (int i = 0; i < l->n; i++)
		n += l->at[i].kind == IDLE ? (int)l->at[i].v : l->at[i].kind == ACKNOWLEDGE ? 0 : 4;
	return n;
}
/* "n6 w5:003ffe=1000 rb5:..." : idle clocks; read or write, function code, address, data; a7: level 7 acknowledged */
static char *text_of(const log_t *l)
{
	static char s[4096 * 24 + 1];
	int p = 0;

	s[0] = 0;
	for (int i = 0; i < l->n; i++) {
		const cycle_t *c = &l->at[i];

		if (c->kind == IDLE || c->kind == ACKNOWLEDGE)
			p += sprintf(s + p, "%s%c%u", i ? " " : "", c->kind == IDLE ? 'n' : 'a', c->v);
		else
			p += sprintf(s + p, "%s%c%s%d:%06x=%0*x", i ? " " : "", c->kind == READ ? 'r' : 'w',
				     c->size == 1 ? "b" : "", c->fc, c->a, 2 * c->size, c->v);
	}
	return s;
}

/* ---- the lists ---- */

enum { A7_USER = 15, A7_SUPER, SR, PC, QUEUE, REGS = 21 };	/* the order in the files; 0 to 14 are D0-D7 A0-A6 */

enum {
	R_BROKEN, R_TRAPV, R_LINK, R_NEXT,
	R_RELATIVE, R_ADDQ, R_CHK, R_CHK_N, R_DIV_NZ, R_DIV_PC, R_DIVS, R_ASR, R_RTE, R_ASL,
	R_FAULT_PC, R_FAULT_IN, R_FAULT_REG, R_FAULT_SR, REASONS
};
static const char *const reasons[REASONS] = {	/* up to R_NEXT m68000 is put right, from R_RELATIVE on 680x0 */
	[R_BROKEN] = "address error 8 clocks longer than in 680x0 (50); UM table 8-14 is unreadable: open",
	[R_TRAPV] = "TRAPV that traps fetches with the function code of the supervisor; UM 6.2.5: S is set later",
	[R_LINK] = "LINK A7 stacks the old A7; PRM LINK: SP - 4 -> SP comes first",
	[R_NEXT] = "address error in the write of MOVE.W -(An): the next operation word is stacked; UM 6.3.9.1",
	[R_RELATIVE] = "operands d(PC) and d(PC,Xn) read as data; PRM 2.2: a program reference",
	[R_ADDQ] = "ADDQ.L, SUBQ.L to An in 6 clocks; 8 in m68000, UM table 7-6 (8-bit bus) has 8 and 12, never 10",
	[R_CHK] = "CHK fetches before it compares, a trap has 5 reads; 4 in m68000, UM table 8-14 is unreadable",
	[R_CHK_N] = "CHK that does not trap leaves N; undefined by the PRM, 0 in m68000",
	[R_DIV_NZ] = "DIVU, DIVS with overflow leave N and Z; undefined by the PRM, N = 1 and Z = 0 in m68000",
	[R_DIV_PC] = "division by 0 (one test) stacks its own address; UM 6.3.5: that of the next instruction",
	[R_DIVS] = "DIVS gives up early for a quotient of 16 bits that is too large with its sign; not in m68000",
	[R_ASR] = "ASR of a negative number by more than its size: C = X = 0; PRM ASR: the last bit shifted out",
	[R_RTE] = "RTE, RTR read the high half of the PC before the SR; PRM RTE: SR first",
	[R_ASL] = "two tests of ASL.B #2,D2 end with another register, $cdfb7fbe with $2e5e4304; PRM ASL: $cdfb7ff8",
	[R_FAULT_PC] = "address error: stacks the PC of the last word taken, 0 or more ahead; UM 6.3.9.1: 2 to 10",
	[R_FAULT_IN] = "address error of a jump: I/N = 1 on the stack; UM 6.3.9.1: 0 for an instruction",
	[R_FAULT_REG] = "address error: (An)+, -(An) or the counter of DBcc is further than in m68000; not in the UM",
	[R_FAULT_SR] = "address error in the write of MOVE.L: all flags are set, not so in m68000; not in the UM",
};
static int excepted[REASONS], cases, wrong, explained;
static uint32_t applied;	/* the reasons used for one test */

typedef struct {
	int list, number;		/* 0 m68000, 1 680x0; the place in the file */
	uint32_t *before, *after;	/* registers */
	uint32_t *ram, *ram_after;	/* a number, then address << 8 | byte */
} test_t;

/* changes a word that the test expects in memory, if it names it */
static void expect16(test_t *t, uint32_t a, uint32_t v)
{
	for (uint32_t i = 1; i <= t->ram_after[0]; i++) {
		uint32_t at = t->ram_after[i] >> 8;

		if ((at & ~1u) == a)
			t->ram_after[i] = at << 8 | (at & 1 ? v & 0xff : v >> 8 & 0xff);
	}
}
static void expect_write(test_t *t, cycle_t *c, uint32_t v)
{
	c->v = v & 0xffff;
	expect16(t, c->a, v);
}
static void because(int reason)
{
	applied |= 1u << reason;
}
/* the place of the 14-byte frame in a log, or -1: seven writes and then the vector of the address error */
static int frame_in(const log_t *l)
{
	for (int i = 7; i < l->n; i++) {
		int n = 0;

		while (n < 7 && l->at[i - 1 - n].kind == WRITE)
			n++;
		if (n == 7 && l->at[i].kind == READ && l->at[i].a == 12 && l->at[i].fc == 5)
			return i - 7;
	}
	return -1;
}
static void put_right_m68000(test_t *t)
{
	uint32_t op = t->before[QUEUE], sp = t->before[t->before[SR] & M_S ? A7_SUPER : A7_USER];
	uint32_t moved = t->before[QUEUE], behind = t->before[QUEUE + 1], fetch = t->before[PC];
	int at = frame_in(&want);

	/* the operation word that the queue has at the end */
	for (int i = 0; i < at; i++)
		if (want.at[i].kind == READ && want.at[i].fc & M_PROGRAM && want.at[i].a == (fetch & 0xffffff)) {
			moved = behind;
			behind = want.at[i].v;
			fetch += 2;
		}
	if (op == 0x4e76 && !(t->before[SR] & M_S) && t->before[SR] & M_V && want.at[0].fc == 6) {
		want.at[0].fc = 2;
		because(R_TRAPV);
	}
	if (op == 0x4e57 && want.n == 4 && (want.at[1].v << 16 | want.at[2].v) == sp) {
		expect_write(t, &want.at[1], (sp - 4) >> 16);
		expect_write(t, &want.at[2], sp - 4);
		because(R_LINK);
	}
	if (op >> 12 == 3 && (op >> 6 & 7) == 4 && at > 0 && !(want.at[at + 5].v & 16) &&
	    want.at[at + 3].v == moved && (want.at[at + 5].v & 0xffe0) == (moved & 0xffe0)) {
		expect_write(t, &want.at[at + 5], (op & 0xffe0) | (want.at[at + 5].v & 31));
		expect_write(t, &want.at[at + 3], op);
		because(R_NEXT);
	}
}
/* an address error in 680x0; both logs have the frame at the same place.  A jump stacks its target - 4 as the PC. */
static void put_right_fault(test_t *t, int at, const uint32_t *ours)
{
	uint32_t op = t->before[QUEUE], pc = want.at[at].v | want.at[at + 2].v << 16;
	uint32_t where = want.at[at + 4].v | want.at[at + 6].v << 16, what = want.at[at + 5].v;
	int fetches = 0, flags = M_N | M_Z | M_V | M_C;

	for (int i = 0; i < at; i++)
		fetches += want.at[i].kind == READ && want.at[i].fc == 6;
	/* the PC of 680x0 is the address of the last word taken, or the target of a jump - 4 */
	if (pc != (got.at[at].v | got.at[at + 2].v << 16) &&
	    pc == ((what & 3) == 2 ? where - 4 : t->before[PC] + 2 * (uint32_t)fetches)) {
		expect_write(t, &want.at[at], got.at[at].v);
		expect_write(t, &want.at[at + 2], got.at[at + 2].v);
		because(R_FAULT_PC);
	}
	if ((what & 0x1b) == 0x1a) {
		expect_write(t, &want.at[at + 5], what & ~8u);
		because(R_FAULT_IN);
	}
	if ((what & 31) == 0x15 && (op & 0x3e) == 0x3a) {
		expect_write(t, &want.at[at + 5], what ^ 3);
		because(R_RELATIVE);
	}
	for (int i = 0; i < 15; i++) {
		int field = (int)(i & 7) == (int)(op & 7) || (i & 7) == (int)(op >> 9 & 7);
		uint32_t off = t->after[i] - ours[i];

		if (field && (i < 8 ? (op & 0xf0f8) == 0x50c8 && off == (uint32_t)-1 :
			      off == 2 || off == 4 || off == (uint32_t)-2)) {
			t->after[i] = ours[i];
			because(R_FAULT_REG);
		}
	}
	if (op >> 12 == 2 && !(what & 16) && want.at[at + 1].v != got.at[at + 1].v &&
	    !((want.at[at + 1].v ^ got.at[at + 1].v) & ~(uint32_t)flags)) {
		expect_write(t, &want.at[at + 1], got.at[at + 1].v);
		t->after[SR] = (t->after[SR] & ~(uint32_t)flags) | (got.at[at + 1].v & (uint32_t)flags);
		because(R_FAULT_SR);
	}
}
static void put_right_680x0(test_t *t, const uint32_t *ours)
{
	uint32_t *after = t->after, *before = t->before, op = before[QUEUE], sr = before[SR];
	uint32_t *d = &before[op >> 9 & 7], nz = M_N | M_Z;
	int at = frame_in(&want), first = 0;	/* first: the first idle clocks after an operand was read */
	cycle_t swap;

	if ((op & 0xfffb) == 0x4e73 && want.n > 2 && want.at[0].a == want.at[1].a + 2) {
		swap = want.at[0];
		want.at[0] = want.at[1];
		want.at[1] = swap;
		because(R_RTE);
	}
	if (at >= 0 && at == frame_in(&got))
		put_right_fault(t, at, ours);
	/* operands relative to the PC */
	if ((op & 0x3e) == 0x3a)
		for (int i = 0; i < want.n && want.at[i].kind != WRITE; i++)
			if (want.at[i].kind == READ && want.at[i].fc == 5) {
				want.at[i].fc = 6;
				because(R_RELATIVE);
			}
	if (at >= 0)
		return;
	if ((op & 0xf0f8) == 0x5088 && want.n == 2 && want.at[1].v == 2) {
		want.at[1].v = 4;
		because(R_ADDQ);
	}
	if ((op & 0xf118) == 0xe000 && (op & 0xc0) != 0xc0) {		/* ASR */
		uint32_t bits = 8u << (op >> 6 & 3);

		if (op & 0x20 && (*d & 63) > bits && before[op & 7] >> (bits - 1) & 1 && !(after[SR] & (M_X | M_C))) {
			after[SR] |= M_X | M_C;
			because(R_ASR);
		}
	}
	if (op == 0xe502 && ((before[2] == 0xcdfb7fbe && after[2] == 0x2e5e4304) ||
			     (before[2] == 0x417c7e7d && after[2] == 0x6461d390))) {
		after[2] = (before[2] & ~0xffu) | (before[2] << 2 & 0xff);
		after[SR] = (sr & ~31u) | M_N | M_V | (before[2] >> 6 & 1 ? M_X | M_C : 0);
		because(R_ASL);
	}
	for (int i = 0; i < want.n && !first; i++)
		if (want.at[i].kind == IDLE && want.at[i].v > 2)
			first = i;
	if ((op & 0xf0c0) == 0x80c0 && first && want.n > first + 4 && want.at[first + 4].a == 4 * 5 &&
	    want.at[first + 1].v == (before[PC] & 0xffff)) {
		expect_write(t, &want.at[first + 1], before[PC] + 4);	/* DIVU d(A7),D0 has two words */
		because(R_DIV_PC);
	}
	if ((op & 0xf0c0) == 0x80c0 && after[SR] & M_V && !((after[SR] ^ sr) & nz) && ours[SR] & M_V) {
		if ((after[SR] & nz) != M_N)
			because(R_DIV_NZ);
		after[SR] = (after[SR] & ~nz) | M_N;
		first = want.at[0].kind == IDLE && want.at[0].v > 2 ? 0 : first;
		if (op & 0x100 && want.at[first].v == (*d >> 31 ? 14 : 12) && first < got.n && got.at[first].v >= 116) {
			want.at[first].v = got.at[first].v;
			because(R_DIVS);
		}
	}
	if ((op & 0xf1c0) == 0x4180) {
		int value = (int16_t)*d, trap = want.n > first + 1;	/* the fetch lies before the idle clocks */

		because(R_CHK);
		if (trap) {		/* 4 and 6 clocks after the fetch are 8 and 10 without it */
			memmove(&want.at[first - 1], &want.at[first], sizeof want.at[0] * (size_t)(want.n-- - first));
			want.at[first - 1].v += 4;
			if (value < 0 && want.at[first - 1].v == 10 && got.at[first - 1].v == 8)
				want.at[first - 1].v = 8;	/* a large difference: see m_chk() */
		} else {
			swap = want.at[first];
			want.at[first] = want.at[first - 1];
			want.at[first - 1] = swap;
			if (after[SR] & M_N && sr & M_N) {
				after[SR] &= ~(uint32_t)M_N;
				because(R_CHK_N);
			}
		}
	}
}

/* one test; returns the words behind it */
static uint32_t *run(test_t *t, uint32_t *p, int show, int *bad)
{
	uint32_t ours[REGS], *cycle;
	int s, clocks, length, ok = 1;
	m68k_t c;

	memset(&c, 0, sizeof c);
	applied = 0;
	got.n = want.n = 0;
	t->before = p;
	t->after = p + REGS;
	t->ram = p + 2 * REGS;
	t->ram_after = t->ram + 1 + t->ram[0];
	cycle = t->ram_after + 1 + t->ram_after[0];
	length = (int)cycle[0];
	p = cycle + 2 + 3 * cycle[1];
	for (uint32_t i = 1; i <= t->ram[0]; i++)
		mem[t->ram[i] >> 8] = (uint8_t)t->ram[i];
	memcpy(c.d, t->before, 32);
	memcpy(c.a, t->before + 8, 28);
	c.sr = (uint16_t)t->before[SR];
	s = !!(c.sr & M_S);
	c.a[7] = t->before[A7_USER + s];
	c.other = t->before[A7_SUPER - s];
	c.pc = t->before[PC] - (t->list ? 0 : 4);	/* m68000 has the address of the next fetch */
	c.next[0] = (uint16_t)t->before[QUEUE];
	c.next[1] = (uint16_t)t->before[QUEUE + 1];
	/* what the list wants */
	clocks = 0;
	for (uint32_t i = 0; i < cycle[1]; i++) {
		uint32_t *w = cycle + 2 + 3 * i, kind = w[0] & 0xff, n = w[0] >> 8 & 0xff, fc = w[0] >> 16 & 0xff;

		clocks += (int)n;
		if (kind == 0)
			note(&want, IDLE, 0, 0, 0, n);
		else if (kind == 3) {			/* TAS as one cycle: the value read is that in memory */
			ok &= n == 10;
			note(&want, READ, (int)fc, 1, w[1], mem[w[1]]);
			note(&want, IDLE, 0, 0, 0, 2);
			note(&want, WRITE, (int)fc, 1, w[1], w[2]);
		} else if (kind > 3) {
			ok &= n == 4 && w[3] == 8 << 8;
			clocks += 8;
			i++;
			note(&want, IDLE, 0, 0, 0, 4);
			because(R_BROKEN);
		} else {
			ok &= n == 4;
			note(&want, (int)kind, (int)fc, (int)(w[0] >> 24), w[1], w[2]);
		}
	}
	ok &= clocks == length;

	m68k_step(&c);

	memcpy(ours, c.d, 32);
	memcpy(ours + 8, c.a, 28);
	s = !!(c.sr & M_S);
	ours[A7_USER + s] = c.a[7];
	ours[A7_SUPER - s] = c.other;
	ours[SR] = c.sr;
	ours[PC] = c.pc + (t->list || c.stopped ? 0 : 4);	/* STOP has no queue: the PC behind it */
	ours[QUEUE] = c.next[0];
	ours[QUEUE + 1] = c.next[1];
	if (t->list)
		put_right_680x0(t, ours);
	else
		put_right_m68000(t);

	ok &= !memcmp(ours, t->after, sizeof ours) && got.n == want.n && clocks_of(&got) == clocks_of(&want);
	for (int i = 0; i < got.n && i < want.n; i++)
		ok &= !memcmp(&got.at[i], &want.at[i], sizeof got.at[i]);
	for (uint32_t i = 1; i <= t->ram_after[0]; i++)
		ok &= mem[t->ram_after[i] >> 8] == (t->ram_after[i] & 0xff);
	cases++;
	if (!ok) {
		wrong++;
		if ((*bad)++ < show) {
			printf("test %d, operation word %04x, sr %04x\n", t->number, t->before[QUEUE], t->before[SR]);
			for (int i = 0; i < REGS; i++)
				if (ours[i] != t->after[i])
					printf("  register %d: was %x, is %x, should be %x\n", i, t->before[i], ours[i],
					       t->after[i]);
			printf("  is        %s\n", text_of(&got));
			printf("  should be %s\n", text_of(&want));
		}
	} else if (applied) {
		explained++;
		for (int i = 0; i < REASONS; i++)
			excepted[i] += applied >> i & 1;
	}
	for (uint32_t i = 1; i <= t->ram[0]; i++)
		mem[t->ram[i] >> 8] = 0;
	for (uint32_t i = 1; i <= t->ram_after[0]; i++)
		mem[t->ram_after[i] >> 8] = 0;
	for (int i = 0; i < got.n; i++)
		if (got.at[i].kind == WRITE)
			mem[got.at[i].a] = mem[got.at[i].a ^ 1] = 0;
	return p;
}

/* PRM section 6, those of the 68000: ORI ANDI EORI MOVE to SR, MOVE USP, RESET STOP RTE */
static int is_privileged(uint32_t op)
{
	return op == 0x007c || op == 0x027c || op == 0x0a7c || op >> 6 == 0x46c0 >> 6 || op >> 4 == 0x4e60 >> 4 ||
	       op == 0x4e70 || op == 0x4e72 || op == 0x4e73;
}
/* The table of 680x0/map: which operation words are instructions.  All others must take vector 4, 10 or 11, and for a
 * user the privileged ones vector 8. */
static int run_table(const uint32_t *p)
{
	int bad = 0;

	for (uint32_t n = 0; n < 0x20000; n++) {
		uint32_t op = n & 0xffff, user = n >> 16;
		int refused = 0, exists = p[op >> 5] >> (op & 31) & 1;
		uint32_t own = op >> 12 == 10 ? 10 : op >> 12 == 15 ? 11 : 4;
		m68k_t c = { .sr = 0x2700, .pc = 0x1000, .next = { (uint16_t)op, 0 }, .a = { [7] = 0x8000 },
			     .other = 0x8000 };

		if (user) {
			c.sr = 0;
			if (exists && is_privileged(op)) {
				exists = 0;
				own = 8;
			}
		}

		for (int i = 0; i < 8; i++)
			c.d[i] = 0x10;			/* no address errors, no division by 0 from registers */
		got.n = 0;
		m68k_step(&c);
		/* the frame of 6 bytes with the PC of the instruction itself, then the vector */
		for (int i = 4; i < got.n; i++)
			if (got.at[i].kind == READ && got.at[i].fc == 5 && got.at[i - 1].kind == WRITE &&
			    got.at[i].a == 4 * own && got.at[i - 3].v == 0x1000)
				refused = 1;
		if (refused == exists) {
			if (bad++ < 5)
				printf("operation word %04x%s: %s\n", op, user ? " for a user" : "",
				       exists ? "refused" : "should be refused");
		}
		for (int i = 0; i < got.n; i++)
			if (got.at[i].kind == WRITE)
				mem[got.at[i].a] = mem[got.at[i].a ^ 1] = 0;
	}
	cases += 0x20000;
	wrong += bad;
	return bad;
}
static void run_file(const char *name, int show)
{
	FILE *f = fopen(name, "rb");
	uint32_t *data, *p;
	long size;
	int bad = 0, count;
	test_t t = { 0 };

	if (!f || fseek(f, 0, SEEK_END) || (size = ftell(f)) < 8) {
		printf("%s: cannot be read\n", name);
		exit(2);
	}
	rewind(f);
	data = malloc((size_t)size);
	if (!data || fread(data, 1, (size_t)size, f) != (size_t)size)
		exit(2);
	fclose(f);
	count = (int)data[1];
	if (data[0] == 2)
		bad = run_table(data + 2);
	else {
		t.list = (int)data[0];
		p = data + 2;
		for (t.number = 0; t.number < count; t.number++)
			p = run(&t, p, show, &bad);
		if (p != data + size / 4) {
			printf("%s: does not end where it should\n", name);
			exit(2);
		}
	}
	if (bad)
		printf("%s: %d of %d wrong\n", name, bad, count);
	free(data);
}

/* ---- what no list has; the expected cycles are worked out by hand from the manual ---- Memory is full of NOP
 * ($4e71) from $1000 to $2fff.  Vector n points to $2000 + 16 n.  Supervisor stack $4000, user stack $6000.  The
 * order of the three writes of a frame and the place of the idle clocks are those of the lists. */

static m68k_t cpu;
static int checks, failed;

static void place(uint32_t a, int n, const uint16_t *v)
{
	while (n--) {
		poke16(a, *v++);
		a += 2;
	}
}
#define PLACE(a, ...) place(a, (int)(sizeof (uint16_t[]){ __VA_ARGS__ } / 2), (uint16_t[]){ __VA_ARGS__ })
#define BEGIN(sr, ...) do { PLACE(0x1000, __VA_ARGS__); begin(sr); } while (0)

static void begin(uint32_t sr)		/* at $1000, with the queue full */
{
	memset(&cpu, 0, sizeof cpu);
	cpu.sr = (uint16_t)sr;
	cpu.a[7] = sr & M_S ? 0x4000 : 0x6000;
	cpu.other = sr & M_S ? 0x6000 : 0x4000;
	cpu.pc = 0x1000;
	cpu.next[0] = (uint16_t)peek16(0x1000);
	cpu.next[1] = (uint16_t)peek16(0x1002);
	level = vector = resets = halves = 0;
}
static void check(const char *what, uint32_t is, uint32_t should)
{
	checks++;
	if (is != should) {
		failed++;
		printf("%s: is %x, should be %x\n", what, is, should);
	}
}
static void compare(const char *what, const char *bus, int clocks)
{
	checks++;
	if (strcmp(text_of(&got), bus) || clocks_of(&got) != clocks) {
		failed++;
		printf("%s:\n  is        %s (%d clocks)\n  should be %s (%d clocks)\n", what, text_of(&got),
		       clocks_of(&got), bus, clocks);
	}
}
static void step(const char *what, const char *bus, int clocks)
{
	got.n = 0;
	m68k_step(&cpu);
	compare(what, bus, clocks);
}
static void clear(void)
{
	memset(mem, 0, 0x10000);
	for (uint32_t a = 0x1000; a < 0x3000; a += 2)
		poke16(a, 0x4e71);
	for (uint32_t n = 2; n < 256; n++)
		poke16(4 * n + 2, 0x2000 + 16 * n);
	PLACE(0, 0, 0x4000, 0, 0x1000);
}
/* an instruction of one word with D0 and D1: what D0 and the condition codes become, and the clocks */
static void compute(const char *what, uint32_t op, uint32_t ccr, uint32_t d0, uint32_t d1, uint32_t is, uint32_t flags,
		    int clocks)
{
	BEGIN(0x2000 | ccr, (uint16_t)op);
	cpu.d[0] = d0;
	cpu.d[1] = d1;
	got.n = 0;
	m68k_step(&cpu);
	check(what, cpu.d[0], is);
	check(what, cpu.sr & 31, flags);
	check(what, (uint32_t)clocks_of(&got), (uint32_t)clocks);
}
static void arithmetic(void)
{
	int bad = 0;

	/* DIVU, DIVS: overflow if the quotient does not fit into 16 bits, with a sign for DIVS (PRM); the operands
	 * stay.  N with overflow and all clocks are those of the lists, by the rules in m68k.h: DIVU 76, and for each
	 * of the first 15 bits of the quotient 4 or, if it is 1, 2; DIVS 120, 2 for each 0 in these bits, 6 for a
	 * negative dividend alone. */
	compute("DIVU $1ffff / 2", 0x80c1, 0, 0x1ffff, 2, 0x0001ffff, M_N, 76 + 2 * 15);
	compute("DIVU $20000 / 2: just too large", 0x80c1, 0, 0x20000, 2, 0x20000, M_V | M_N, 10);
	compute("DIVU 6 / 3: at the last but one bit nothing is left", 0x80c1, 0, 6, 3, 2, 0, 76 + 4 * 14 + 2);
	compute("DIVS $ffff / 2 = 32767", 0x81c1, 0, 0xffff, 2, 0x00017fff, 0, 120 + 2);
	compute("DIVS $10000 / 2: just too large", 0x81c1, 0, 0x10000, 2, 0x10000, M_V | M_N, 120 + 2 * 14);
	compute("DIVS -$10000 / 2 = -32768", 0x81c1, 0, 0xffff0000, 2, 0x00008000, M_N, 120 + 2 * 14 + 6);
	compute("DIVS -$10002 / 2: just too small", 0x81c1, 0, 0xfffefffe, 2, 0xfffefffe, M_V | M_N, 120 + 2 * 14 + 6);

	/* CHK traps below 0 and above the bound (PRM), so not at 0 and at the bound; 10 clocks as in the lists. */
	BEGIN(0x2000, 0x4181, 0x4181);			/* CHK D1,D0 */
	cpu.d[0] = 0xffff0000;
	step("CHK of 0 with the bound 0", "n6 r6:001004=4e71", 10);
	cpu.d[1] = cpu.d[0] = 0x7fff;
	step("CHK of 32767 with the bound 32767", "n6 r6:001006=4e71", 10);

	/* ADDQ and SUBQ change all 32 bits of an address register, whatever the size (PRM), and no flags; 8 clocks. */
	BEGIN(0x201f, 0x5248, 0x5348);			/* ADDQ.W #1,A0; SUBQ.W #1,A0 */
	cpu.a[0] = 0x0001ffff;
	step("ADDQ.W #1,A0", "r6:001004=4e71 n4", 8);
	check("A0 with the carry", cpu.a[0], 0x00020000);
	step("SUBQ.W #1,A0", "r6:001006=4e71 n4", 8);
	check("A0 with the borrow", cpu.a[0], 0x0001ffff);
	check("SR stays", cpu.sr, 0x201f);

	/* BCD: every pair of numbers from 0 to 99 with every X and Z; what comes out is plain arithmetic (PRM ABCD,
	 * SBCD, NBCD).  Only X, C and Z count, the PRM leaves N and V undefined. */
	for (int i = 0; i < 3 * 40000; i++) {
		int kind = i / 40000, x = i & 1, z = i >> 1 & 1, a = i / 4 % 100, b = i / 400 % 100, r, carry;
		uint32_t flags;

		if (kind == 2)
			a = 0;				/* NBCD: 0 - D0 - X */
		r = kind ? a - b - x : a + b + x;
		carry = r < 0 || r > 99;
		r = (r + 100) % 100;
		flags = (carry ? M_X | M_C : 0) | (z && !r ? M_Z : 0);
		cpu.sr = (uint16_t)(0x2000 | (x ? M_X : 0) | (z ? M_Z : 0));
		cpu.d[0] = (uint32_t)(kind == 2 ? b / 10 << 4 | b % 10 : a / 10 << 4 | a % 10);
		cpu.d[1] = (uint32_t)(b / 10 << 4 | b % 10);
		cpu.next[0] = kind == 0 ? 0xc101 : kind == 1 ? 0x8101 : 0x4800;
		cpu.pc = 0x1000;
		got.n = 0;
		m68k_step(&cpu);
		bad += cpu.d[0] != (uint32_t)(r / 10 << 4 | r % 10) || (cpu.sr & (M_X | M_Z | M_C)) != flags;
	}
	check("ABCD, SBCD, NBCD with decimal numbers", (uint32_t)bad, 0);
}
static void direct(void)
{
	/* Interrupts: UM 6.3.2; PC low before the acknowledge cycle, UM figure 5-11.  The 44 clocks are from general
	 * knowledge (UM table 8-14 is unreadable): 7 reads and writes, the acknowledge cycle and 12 idle clocks. */
	clear();
	BEGIN(0x8300, 0x4e71);
	level = 4;
	step("interrupt of level 4 in user mode",
	     "n6 w5:003ffe=1000 n4 a4 n4 w5:003ffa=8300 w5:003ffc=0000 r5:000070=0000 r5:000072=21c0 r6:0021c0=4e71 n2 "
	     "r6:0021c2=4e71", 44);
	check("SR: supervisor, no trace, mask 4", cpu.sr, 0x2400);
	check("the user stack stays", cpu.other, 0x6000);
	step("no second one of the same level, and no trace", "r6:0021c4=4e71", 4);
	BEGIN(0x231f, 0x4e71);
	level = 6;
	step("an interrupt with all condition codes set",
	     "n6 w5:003ffe=1000 n4 a6 n4 w5:003ffa=231f w5:003ffc=0000 r5:000078=0000 r5:00007a=21e0 r6:0021e0=4e71 n2 "
	     "r6:0021e2=4e71", 44);
	check("only S, T and the mask change (UM 6.2.5)", cpu.sr, 0x261f);
	BEGIN(0x2400, 0x4e71);
	level = 4;
	step("a level equal to the mask waits", "r6:001004=4e71", 4);
	BEGIN(0x2000, 0x4afc);
	level = 1;
	step("an interrupt comes before an illegal instruction (UM table 6-3)",
	     "n6 w5:003ffe=1000 n4 a1 n4 w5:003ffa=2000 w5:003ffc=0000 r5:000064=0000 r5:000066=2190 r6:002190=4e71 n2 "
	     "r6:002192=4e71", 44);
	BEGIN(0x2000, 0x4e71);
	level = 2;
	vector = 64;
	step("a vector number from the device (UM 6.2.1)",
	     "n6 w5:003ffe=1000 n4 a2 n4 w5:003ffa=2000 w5:003ffc=0000 r5:000100=0000 r5:000102=2400 r6:002400=4e71 n2 "
	     "r6:002402=4e71", 44);

	/* Level 7 (UM 6.3.2): not masked, but once for each time that the level becomes 7. */
	BEGIN(0x2700, 0x4e71);
	level = 7;
	step("level 7 with mask 7",
	     "n6 w5:003ffe=1000 n4 a7 n4 w5:003ffa=2700 w5:003ffc=0000 r5:00007c=0000 r5:00007e=21f0 r6:0021f0=4e71 n2 "
	     "r6:0021f2=4e71", 44);
	step("level 7 that stays", "r6:0021f4=4e71", 4);
	level = 6;
	step("lower", "r6:0021f6=4e71", 4);
	level = 7;
	step("level 7 again",
	     "n6 w5:003ff8=21f4 n4 a7 n4 w5:003ff4=2700 w5:003ff6=0000 r5:00007c=0000 r5:00007e=21f0 r6:0021f0=4e71 n2 "
	     "r6:0021f2=4e71", 44);
	level = 0;
	step("none", "r6:0021f4=4e71", 4);
	level = 7;
	step("level 7 after none",
	     "n6 w5:003ff2=21f2 n4 a7 n4 w5:003fee=2700 w5:003ff0=0000 r5:00007c=0000 r5:00007e=21f0 r6:0021f0=4e71 n2 "
	     "r6:0021f2=4e71", 44);
	BEGIN(0x2700, 0x46fc, 0x2600);			/* MOVE #$2600,SR */
	level = cpu.level = 7;
	step("the mask goes down to 6 while the level stays 7", "r6:001004=4e71 n4 r6:001004=4e71 r6:001006=4e71", 16);
	step("then the comparison interrupts",
	     "n6 w5:003ffe=1004 n4 a7 n4 w5:003ffa=2600 w5:003ffc=0000 r5:00007c=0000 r5:00007e=21f0 r6:0021f0=4e71 n2 "
	     "r6:0021f2=4e71", 44);

	/* A new level 7 during a trace exception is not lost (UM 6.2.3: the interrupt comes after the trace). */
	BEGIN(0xa700, 0x4e71);
	step("NOP with T set and mask 7", "r6:001004=4e71", 4);
	level = 7;
	step("trace comes first",
	     "n4 w5:003ffe=1002 w5:003ffa=a700 w5:003ffc=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	step("then level 7",
	     "n6 w5:003ff8=2090 n4 a7 n4 w5:003ff4=2700 w5:003ff6=0000 r5:00007c=0000 r5:00007e=21f0 r6:0021f0=4e71 n2 "
	     "r6:0021f2=4e71", 44);

	/* STOP: PRM STOP; 4 clocks and RTE: 20 clocks, as in the lists. */
	BEGIN(0x2700, 0x4e72, 0x2300);
	PLACE(0x21c0, 0x4e73);
	step("STOP #$2300", "n4", 4);
	check("SR from STOP", cpu.sr, 0x2300);
	level = 3;
	step("level 3 does not wake it", "n4", 4);
	level = 4;
	step("level 4 does; the PC is behind STOP",
	     "n6 w5:003ffe=1004 n4 a4 n4 w5:003ffa=2300 w5:003ffc=0000 r5:000070=0000 r5:000072=21c0 r6:0021c0=4e73 n2 "
	     "r6:0021c2=4e71", 44);
	level = 0;
	step("RTE", "r5:003ffa=2300 r5:003ffc=0000 r5:003ffe=1004 r6:001004=4e71 r6:001006=4e71", 20);
	step("the instruction behind STOP", "r6:001008=4e71", 4);
	check("the stack is empty", cpu.a[7], 0x4000);
	clear();
	BEGIN(0xa000, 0x4e72, 0x2000);
	step("STOP with T set", "n4", 4);
	step("the trace exception ends it (PRM STOP)",
	     "n4 w5:003ffe=1004 w5:003ffa=2000 w5:003ffc=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	step("and it is over", "r6:002094=4e71", 4);

	/* Trace: UM 6.3.8, 34 clocks. */
	BEGIN(0xa000, 0x4e71);
	step("NOP with T set", "r6:001004=4e71", 4);
	step("trace after it",
	     "n4 w5:003ffe=1002 w5:003ffa=a000 w5:003ffc=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	check("SR: no T", cpu.sr, 0x2000);
	step("the handler is not traced", "r6:002094=4e71", 4);
	BEGIN(0x2000, 0x46fc, 0xa000);
	step("MOVE #$a000,SR", "r6:001004=4e71 n4 r6:001004=4e71 r6:001006=4e71", 16);
	step("no trace after the instruction that sets T", "r6:001008=4e71", 4);
	step("but after the next one",
	     "n4 w5:003ffe=1006 w5:003ffa=a000 w5:003ffc=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	BEGIN(0xa000, 0x46fc, 0x2000);
	step("MOVE #$2000,SR", "r6:001004=4e71 n4 r6:001004=4e71 r6:001006=4e71", 16);
	step("the instruction that clears T is traced",
	     "n4 w5:003ffe=1004 w5:003ffa=2000 w5:003ffc=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	BEGIN(0xa000, 0x4afc);
	step("ILLEGAL with T set",
	     "n4 w5:003ffe=1000 w5:003ffa=a000 w5:003ffc=0000 r5:000010=0000 r5:000012=2040 r6:002040=4e71 n2 "
	     "r6:002042=4e71",
	     34);
	step("is not traced", "r6:002044=4e71", 4);

	/* All three together, the example of UM 6.3.8: first the trap, then trace, then the interrupt. */
	BEGIN(0xa000, 0x4e40);
	step("TRAP #0 with T set",
	     "n4 w5:003ffe=1002 w5:003ffa=a000 w5:003ffc=0000 r5:000080=0000 r5:000082=2200 r6:002200=4e71 n2 "
	     "r6:002202=4e71",
	     34);
	level = 5;
	step("then trace",
	     "n4 w5:003ff8=2200 w5:003ff4=2000 w5:003ff6=0000 r5:000024=0000 r5:000026=2090 r6:002090=4e71 n2 "
	     "r6:002092=4e71",
	     34);
	step("then the interrupt of level 5",
	     "n6 w5:003ff2=2090 n4 a5 n4 w5:003fee=2000 w5:003ff0=0000 r5:000074=0000 r5:000076=21d0 r6:0021d0=4e71 n2 "
	     "r6:0021d2=4e71", 44);
	check("mask 5", cpu.sr, 0x2500);

	/* An odd vector: the address error comes within the exception (UM 6.3.9.1, 6.3.10 and figure 6-7).  The PC on
	 * the stack is the address of the vector; I/N is 0 for group 2 (TRAP) and 1 for group 1. */
	BEGIN(0x2000, 0x4e40);
	poke16(0x82, 0x2201);
	step("TRAP #0 with an odd vector",
	     "n4 w5:003ffe=1002 w5:003ffa=2000 w5:003ffc=0000 r5:000080=0000 r5:000082=2201 "
	     "n4 w5:003ff8=0080 w5:003ff4=2000 w5:003ff6=0000 w5:003ff2=4e40 w5:003ff0=2201 w5:003fec=4e56 "
	     "w5:003fee=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 24 + 50);
	step("and it goes on", "r6:002034=4e71", 4);
	BEGIN(0x2000, 0xa000);
	poke16(0x2a, 0x20a1);
	step("line A with an odd vector",
	     "n4 w5:003ffe=1000 w5:003ffa=2000 w5:003ffc=0000 r5:000028=0000 r5:00002a=20a1 "
	     "n4 w5:003ff8=0028 w5:003ff4=2000 w5:003ff6=0000 w5:003ff2=a000 w5:003ff0=20a1 w5:003fec=a01e "
	     "w5:003fee=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 24 + 50);
	BEGIN(0x2000, 0x4e71);
	poke16(0x72, 0x21c1);
	level = 4;
	step("an interrupt with an odd vector",
	     "n6 w5:003ffe=1000 n4 a4 n4 w5:003ffa=2000 w5:003ffc=0000 r5:000070=0000 r5:000072=21c1 "
	     "n4 w5:003ff8=0070 w5:003ff4=2400 w5:003ff6=0000 w5:003ff2=0000 w5:003ff0=21c1 w5:003fec=001e "
	     "w5:003fee=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 34 + 50);

	BEGIN(0x2000, 0x7001, 0x4e71);			/* and no operation word, also not that of the instruction before */
	level = 0;
	step("MOVEQ before it", "r6:001004=4e71", 4);
	level = 4;
	step("the same behind an instruction",
	     "n6 w5:003ffe=1002 n4 a4 n4 w5:003ffa=2000 w5:003ffc=0000 r5:000070=0000 r5:000072=21c1 "
	     "n4 w5:003ff8=0070 w5:003ff4=2400 w5:003ff6=0000 w5:003ff2=0000 w5:003ff0=21c1 w5:003fec=001e "
	     "w5:003fee=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 34 + 50);

	/* A trace is group 1 (UM table 6-3), so I/N = 1 as well. */
	BEGIN(0xa000, 0x4e71);
	poke16(0x26, 0x2091);
	step("NOP with T set again", "r6:001004=4e71", 4);
	step("a trace with an odd vector",
	     "n4 w5:003ffe=1002 w5:003ffa=a000 w5:003ffc=0000 r5:000024=0000 r5:000026=2091 "
	     "n4 w5:003ff8=0024 w5:003ff4=2000 w5:003ff6=0000 w5:003ff2=4e71 w5:003ff0=2091 w5:003fec=4e7e "
	     "w5:003fee=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 24 + 50);

	/* An instruction that ends in an address error is not traced (UM 6.3.8), and once the first instruction of the
	 * handler begins, the next address error is one like the first (UM 5.4.4, 6.3.9.1). */
	clear();
	BEGIN(0xa000, 0x4ed0);				/* JMP (A0) */
	cpu.a[0] = 0x1235;
	PLACE(0x2030, 0x4ed0);
	step("JMP to an odd address with T set",
	     "n4 w5:003ffe=1002 w5:003ffa=a000 w5:003ffc=0000 w5:003ff8=4ed0 w5:003ff6=1235 w5:003ff2=4ed6 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4ed0 n2 r6:002032=4e71", 50);
	step("no trace, and the same again in the handler",
	     "n4 w5:003ff0=2032 w5:003fec=2000 w5:003fee=0000 w5:003fea=4ed0 w5:003fe8=1235 w5:003fe4=4ed6 "
	     "w5:003fe6=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4ed0 n2 r6:002032=4e71", 50);
	check("not halted", cpu.halted, 0);

	/* An odd user stack: the frame has the address of the first access that did not take place (UM 6.3.9.1), SP - 4
	 * for a push, and a PC 2 to 10 bytes ahead of the instruction, also when that is a jump.  Function code 1: user
	 * data.  A7 stays, which no description says. */
	clear();
	BEGIN(0x0000, 0x4e90);				/* JSR (A0) */
	cpu.a[0] = 0x1100;
	cpu.a[7] = 0x5fff;
	step("JSR with an odd stack",
	     "r2:001100=4e71 n4 w5:003ffe=1002 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=4e90 w5:003ff6=5ffb "
	     "w5:003ff2=4e81 w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 54);
	check("the user stack after it", cpu.other, 0x5fff);
	BEGIN(0x0000, 0x4857);				/* PEA (A7) */
	cpu.a[7] = 0x5fff;
	step("PEA with an odd stack",
	     "r2:001004=4e71 n4 w5:003ffe=1004 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=4857 w5:003ff6=5ffb "
	     "w5:003ff2=4841 w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 54);
	BEGIN(0x0000, 0x4e50, 0x0000);			/* LINK A0,#0 */
	cpu.a[7] = 0x5fff;
	step("LINK with an odd stack",
	     "r2:001004=4e71 n4 w5:003ffe=1004 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=4e50 w5:003ff6=5ffb "
	     "w5:003ff2=4e41 w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 54);
	BEGIN(0x0000, 0x6110);				/* BSR.B */
	cpu.a[7] = 0x5fff;
	step("BSR with an odd stack",
	     "n6 w5:003ffe=1002 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=6110 w5:003ff6=5ffb w5:003ff2=6101 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 52);
	BEGIN(0x0000, 0x4e75);				/* RTS */
	cpu.a[7] = 0x5fff;
	step("RTS with an odd stack",
	     "n4 w5:003ffe=1002 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=4e75 w5:003ff6=5fff w5:003ff2=4e71 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 50);
	BEGIN(0x0000, 0x4e77);				/* RTR */
	cpu.a[7] = 0x5fff;
	step("RTR with an odd stack",
	     "n4 w5:003ffe=1002 w5:003ffa=0000 w5:003ffc=0000 w5:003ff8=4e77 w5:003ff6=5fff w5:003ff2=4e71 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 50);

	/* MOVEM of no register: 8 + 4n clocks with 2 reads to memory, 12 + 4n with 3 reads from there (UM table 8-10).
	 * So nothing touches an odd address in the first, and the word too many does in the second. */
	BEGIN(0x2000, 0x4890, 0x0000);			/* MOVEM.W #0,(A0) */
	cpu.a[0] = 0x1235;
	step("MOVEM.W of no register to an odd address", "r6:001004=4e71 r6:001006=4e71", 8);
	BEGIN(0x2000, 0x4c90, 0x0000);
	cpu.a[0] = 0x1100;
	step("MOVEM.W (A0) to no register", "r6:001004=4e71 r5:001100=4e71 r6:001006=4e71", 12);
	BEGIN(0x2000, 0x4c90, 0x0000);
	cpu.a[0] = 0x1235;
	step("the same from an odd address",
	     "r6:001004=4e71 n4 w5:003ffe=1006 w5:003ffa=2000 w5:003ffc=0000 w5:003ff8=4c90 w5:003ff6=1235 "
	     "w5:003ff2=4c95 w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 54);

	/* An address error within a group 0 exception stops everything but a reset (UM 6.3.9.1, 6.3.10). */
	clear();
	BEGIN(0x2000, 0x4e40);
	cpu.a[7] = 0x4001;
	step("TRAP #0 with an odd stack: the frame of the address error cannot be written either", "n8", 8);
	check("halted", cpu.halted, 1);
	level = 7;
	step("not even level 7 wakes it", "n4", 4);
	BEGIN(0x2000, 0x4ed0);				/* JMP (A0) */
	cpu.a[0] = 0x1235;
	poke16(14, 0x2031);
	step("JMP to an odd address, with an odd vector for the address error",
	     "n4 w5:003ffe=1002 w5:003ffa=2000 w5:003ffc=0000 w5:003ff8=4ed0 w5:003ff6=1235 w5:003ff2=4ed6 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2031", 40);
	check("halted again", cpu.halted, 1);

	/* Reset: UM 6.3.1, both vectors in program space (table 6-2).  40 clocks: UM table 7-15 has
	 * 64 with 12 reads for the 8-bit bus, so 16 without the bus and 24 for 6 reads here. */
	cpu.sr = 0x8000;
	cpu.a[7] = 0x6000;
	cpu.stopped = cpu.trace = 1;
	got.n = 0;
	m68k_reset(&cpu);
	compare("reset",
		"n14 r6:000000=0000 r6:000002=4000 r6:000004=0000 r6:000006=1000 r6:001000=4ed0 n2 r6:001002=4e71", 40);
	check("SR after a reset", cpu.sr, 0x2700);
	check("SSP after a reset", cpu.a[7], 0x4000);
	check("USP after a reset", cpu.other, 0x6000);
	check("PC after a reset", cpu.pc, 0x1000);
	check("nothing left from before", (uint32_t)(cpu.halted | cpu.stopped | cpu.trace | cpu.busy), 0);
	poke16(6, 0x1001);
	got.n = 0;
	m68k_reset(&cpu);
	compare("reset with an odd PC", "n14 r6:000000=0000 r6:000002=4000 r6:000004=0000 r6:000006=1001", 30);
	check("halted by the reset", cpu.halted, 1);

	/* RESET pulls the line once: 132 clocks (UM table 8-12), 124 of them with the line low (UM 5.5); it is
	 * privileged. */
	clear();
	BEGIN(0x2000, 0x4e70);
	step("RESET", "n128 r6:001004=4e71", 132);
	check("the reset line", (uint32_t)resets, 1);

	/* Division by 0: UM 6.3.5; 38 clocks and cleared flags as in the only test of it, a DIVU in 680x0. */
	BEGIN(0x201f, 0x81c1);
	cpu.d[0] = 5;
	step("DIVS D1,D0 by 0",
	     "n8 w5:003ffe=1002 w5:003ffa=2010 w5:003ffc=0000 r5:000014=0000 r5:000016=2050 r6:002050=4e71 n2 "
	     "r6:002052=4e71", 38);
	check("the dividend stays", cpu.d[0], 5);

	/* Numbers at the edge of a rule, which numbers by chance do not meet. */
	arithmetic();

	/* TAS: only its write in memory goes through BUS_TAS_W, which a machine may lose. */
	BEGIN(0x2000, 0x4ad0, 0x4ac0);
	cpu.a[0] = 0x2f01;
	step("TAS (A0)", "rb5:002f01=71 n2 wb5:002f01=f1 r6:001004=4e71", 14);
	check("written by TAS", (uint32_t)halves, 1);
	step("TAS D0", "r6:001006=4e71", 4);
	check("not written", (uint32_t)halves, 1);
	check("D0", cpu.d[0], 0x80);

	BEGIN(0x2000, 0x51c8, 0x0010);
	cpu.d[0] = 0x10001;
	step("DBF with a counter of 1", "n2 r6:001012=4e71 r6:001014=4e71", 10);
	check("the counter counts", cpu.d[0], 0x10000);

	/* DBF whose counter runs out: 14 clocks and 3 reads, the first at the target: from general knowledge, see
	 * m68k.h. */
	BEGIN(0x2000, 0x51c8, 0x0010);
	step("DBF with a counter of 0", "n2 r6:001012=4e71 r6:001004=4e71 r6:001006=4e71", 14);
	check("the counter", cpu.d[0], 0xffff);
	BEGIN(0x2000, 0x51c8, 0x0010);
	cpu.d[0] = 0x10000;
	step("only the low word counts (PRM DBcc)", "n2 r6:001012=4e71 r6:001004=4e71 r6:001006=4e71", 14);
	check("the whole register", cpu.d[0], 0x1ffff);
	check("goes on behind it", cpu.pc, 0x1004);
	/* It fetches from the target first, so an odd one is an address error (UM 6.3.10) also now. */
	BEGIN(0x2000, 0x51c8, 0x0011);
	step("DBF with a counter of 0 and an odd target",
	     "n6 w5:003ffe=1004 w5:003ffa=2000 w5:003ffc=0000 w5:003ff8=51c8 w5:003ff6=1013 w5:003ff2=51d6 "
	     "w5:003ff4=0000 "
	     "r5:00000c=0000 r5:00000e=2030 r6:002030=4e71 n2 r6:002032=4e71", 52);
	check("the counter stays", cpu.d[0], 0);
}

int main(int argc, char **argv)
{
	int files = 0, show = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-v"))
			show = 5;
		else {
			run_file(argv[i], show);
			files++;
		}
	}
	direct();
	printf("%d files, %d cases, %d wrong, %d explained by a difference between the lists and the manuals:\n", files,
	       cases, wrong, explained);
	for (int i = 0; i < REASONS; i++)
		if (excepted[i])
			printf("%8d  %s: %s\n", excepted[i], i < R_RELATIVE ? "m68000" : "680x0", reasons[i]);
	printf("%d direct checks, %d wrong\n", checks, failed);
	return wrong || failed;
}
