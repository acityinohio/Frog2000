/* SPDX-License-Identifier: MIT
 *
 * cx4_mips.h: a part of cx4.c.  It turns the programs of the Cx4 into code of the console's processor.
 *
 * In the wire frames of Mega Man X2 the chip does about 143,000 cycles for a picture, too many to look at each instruction
 * (26 ms, from the model).  So a page of the program, 256 instructions, is translated when the chip first comes to it, as
 * far as it can be reached from there.  What is rare or strange is left out: then compiled code gives back control, and
 * cx4.c does that instruction.  So cx4.c says what is right, and test/cx4.c compares the two.  Nothing of this is in a
 * state.
 *
 * How the code looks:
 * - The registers of the chip stay in registers of the processor (HOME...), 8 bits further left than their number: so sums
 *   wrap around by themselves, and the upper bit is the sign.  The product stays in HI and LO.  RAM is not shifted.
 * - "mov A,R1; add A,A,R2; mov R3,A" becomes one addition.  For that the translator knows where A is, and where the last
 *   result is, which is also the flags N and Z: a and z.  At a place that somebody jumps to, all is at home.
 * - A flag, or A, is only worked out if somebody can see it: alive().
 * - Time.  Cycles are counted in advance and taken off "left" at the next jump.
 * - A jump to a smaller address, to another page or a return looks whether the time is over.  cx4.c looks there and nowhere
 *   else, so both stop at the same place.
 * - The own memory: B points to the byte at "base".  Compiled code runs only with base up to B00, so that 256 bytes from
 *   there are always memory.
 */
#include <sys/mman.h>

enum { ROOM = 0x10000, PAGES = 24 };	/* bytes of code; pages of which something is known */
enum { X0 = 1, X1, X2, X3, A, NZ, C, V = 24, LEFT, RAM = 28, S = 30, B };	/* X: for a moment.  C: 1 if there is no carry.  S: me */
#define HOME(r) ((r) + 8u)			/* 8-23: t0-t7, s0-s7 */
#define OF(member) ((unsigned)offsetof(cx4_t, member))
enum { RARE, GO_ON, FAR_AWAY, PAUSE, END };		/* why compiled code stops */

typedef struct {
	uint32_t file, number;		/* where the page lies in the file, and what the program calls it */
	uint32_t from[8];		/* where somebody has come in: a bit for each instruction */
	uint32_t *at;			/* the code for each instruction, or no_code.  NULL: not translated */
} page_t;
static page_t pages[PAGES];
static unsigned page_count;
/* test/cost.py knows the code by the end of this name.  Whole pages, because of mprotect() */
static uint32_t cx4_made_code[ROOM / 4] __attribute__((aligned(4096)));
static uint32_t *room, *out, *first, *no_code, *leave, *come_back, *turn_page, *time_over;
static uint64_t (*enter)(const uint32_t *code, int32_t left, cx4_t *c);
static unsigned byte_took;		/* the wait states that the code was made for */
/* what compiled code looks at besides the state */
static struct {
	uint32_t bank;			/* 32 KiB of the busses, and where they are */
	const uint8_t *place;
	uint32_t page[2], *at[2];	/* the two pages that the chip holds: number and code */
} seen __attribute__((aligned(32)));	/* one high_half() for all of it: no 32 KiB may end within */

/* ---------------------------------------------------------------- instructions of the processor */

static void put_word(uint32_t v) { *out++ = v; }
static void op_i(unsigned op, unsigned t, unsigned s, unsigned i) { put_word(op << 26 | s << 21 | t << 16 | (i & 0xffff)); }
static void op_r(unsigned f, unsigned d, unsigned s, unsigned t) { put_word(s << 21 | t << 16 | d << 11 | f); }
static void op_s(unsigned f, unsigned d, unsigned t, unsigned by) { put_word(t << 16 | d << 11 | by << 6 | f); }
enum { SLL = 0, SRL = 2, SRA = 3, SLLV = 4, SRLV = 6, SRAV = 7, JR = 8, MOVZ = 10, MFHI = 16, MTHI, MFLO, MTLO, MULT = 24, ADDU = 33,
	SUBU = 35, AND, OR, XOR, NOR, SLTU = 43 };
enum { BLTZ_ = 0, BEQ = 4, BNE, BLEZ, BGTZ, ADDIU = 9, SLTIU = 11, ANDI, ORI, XORI, LUI, BEQL = 20, BNEL, LW = 35, LBU, LHU, SB = 40, SH, SW = 43 };
static void ext(unsigned t, unsigned s, unsigned at, unsigned n) { put_word(31u << 26 | s << 21 | t << 16 | (n - 1) << 11 | at << 6); }
static void move(unsigned d, unsigned s) { if (d != s) op_r(OR, d, s, 0); }
static void load(unsigned d, uint32_t v)
{
	if (v < 0x10000)
		op_i(ORI, d, 0, v);
	else if (v >= 0xffff8000)
		op_i(ADDIU, d, 0, v);
	else {
		op_i(LUI, d, 0, v >> 16);
		if (v & 0xffff)
			op_i(ORI, d, d, v);
	}
}
static void go_to(const uint32_t *there) { op_i(BEQ, 0, 0, (unsigned)(there - out - 1)); }	/* 128 KiB far at most */
static uint32_t *branch(unsigned op, unsigned s, unsigned t) { op_i(op, t, s, 0); return out - 1; }	/* here() says where to */
static void here(uint32_t *from) { *from |= (unsigned)(out - from - 1) & 0xffff; }

/* ---------------------------------------------------------------- the parts that all pages share */

static unsigned high_half(const void *p) { return ((uint32_t)(uintptr_t)p + 0x8000) >> 16; }
static unsigned low_half(const void *p) { return (uint32_t)(uintptr_t)p & 0xffff; }

/* code never shares a line of the caches with a table */
static void whole_line(void)
{
	while ((uintptr_t)out & 31)
		put_word(0);
}
static void shared(void)
{
	static const struct { uint8_t r; uint8_t at; } plain[] = { { A, OF(a) }, { NZ, OF(nz) } };
	uint32_t *other, *found, *over;

	/* leave: X2: why.  Everything goes back into the state */
	leave = out;
	for (unsigned i = 0; i < 16; i++) {
		op_s(SRL, X0, HOME(i), 8);
		op_i(SW, X0, S, OF(r) + i * 4);
	}
	for (unsigned i = 0; i < 2; i++) {
		op_s(SRL, X0, plain[i].r, 8);
		op_i(SW, X0, S, plain[i].at);
	}
	op_i(XORI, X0, C, 1);
	op_i(SB, X0, S, OF(carry));
	op_s(SRL, X0, V, 31);
	op_i(SB, X0, S, OF(over));
	op_i(SW, RAM, S, OF(ram));
	op_r(MFLO, X0, 0, 0);
	op_s(SRL, X0, X0, 8);
	op_i(SW, X0, S, OF(low));
	op_r(MFHI, X0, 0, 0);
	ext(X0, X0, 0, 24);
	op_i(SW, X0, S, OF(high));
	move(2, LEFT);				/* the result: v0 what is left, v1 = X2 why */
	for (unsigned i = 0; i < 8; i++)
		op_i(LW, 16 + i, 29, i * 4);
	op_i(LW, 28, 29, 32);
	op_i(LW, 30, 29, 36);
	op_i(LW, 31, 29, 40);
	op_r(JR, 0, 31, 0);
	op_i(ADDIU, 29, 29, 48);

	/* enter: a0 code, a1 what is left, a2 the state */
	enter = (uint64_t (*)(const uint32_t *, int32_t, cx4_t *))(uintptr_t)out;
	op_i(ADDIU, 29, 29, (unsigned)-48);
	for (unsigned i = 0; i < 8; i++)
		op_i(SW, 16 + i, 29, i * 4);
	op_i(SW, 28, 29, 32);
	op_i(SW, 30, 29, 36);
	op_i(SW, 31, 29, 40);
	move(S, 6);
	move(LEFT, 5);
	for (unsigned i = 0; i < 16; i++) {
		op_i(LW, HOME(i), S, OF(r) + i * 4);
		op_s(SLL, HOME(i), HOME(i), 8);
	}
	op_i(LW, X0, S, OF(low));
	op_i(LW, X1, S, OF(high));
	op_s(SLL, X0, X0, 8);
	op_r(MTLO, 0, X0, 0);
	op_r(MTHI, 0, X1, 0);
	for (unsigned i = 0; i < 2; i++) {
		op_i(LW, plain[i].r, S, plain[i].at);
		op_s(SLL, plain[i].r, plain[i].r, 8);
	}
	op_i(LBU, C, S, OF(carry));
	op_i(XORI, C, C, 1);
	op_i(LBU, V, S, OF(over));
	op_s(SLL, V, V, 31);
	op_i(LW, RAM, S, OF(ram));
	op_i(LW, B, S, OF(base));
	op_i(ANDI, B, B, 0xfff);
	op_r(JR, 0, X3, 0);
	op_r(ADDU, B, B, S);

	/* no code there yet.  X1: the instruction */
	no_code = out;
	op_i(SB, X1, S, OF(pc));
	go_to(leave);
	load(X2, GO_ON);

	/* return */
	come_back = out;
	op_i(LBU, X0, S, OF(depth));
	op_i(ADDIU, X0, X0, (unsigned)-1);
	op_i(ANDI, X0, X0, 7);
	op_i(SB, X0, S, OF(depth));
	op_s(SLL, X0, X0, 2);
	op_r(ADDU, X0, X0, S);
	op_i(LW, X1, X0, OF(stack));
	ext(X0, X1, 8, 15);
	op_i(ANDI, X1, X1, 0xff);
	/* to page X0, instruction X1, if the chip holds that page */
	turn_page = out;
	op_i(LUI, X2, 0, high_half(&seen));
	op_i(LW, X3, X2, low_half(&seen.page[0]));
	other = branch(BNE, X3, X0);
	move(X3, 0);
	found = branch(BEQ, 0, 0);
	op_i(LW, X2, X2, low_half(&seen.at[0]));
	here(other);
	op_i(LW, X3, X2, low_half(&seen.page[1]));
	other = branch(BNE, X3, X0);
	load(X3, 1);
	op_i(LW, X2, X2, low_half(&seen.at[1]));
	here(found);
	op_i(SB, X3, S, OF(now));
	over = branch(BLEZ, LEFT, 0);
	op_i(SH, X0, S, OF(page));
	op_s(SLL, X3, X1, 2);
	op_r(ADDU, X3, X3, X2);
	op_i(LW, X3, X3, 0);
	op_r(JR, 0, X3, 0);
	put_word(0);
	here(other);
	op_i(SB, X1, S, OF(pc));
	op_i(SH, X0, S, OF(page));
	go_to(leave);
	load(X2, FAR_AWAY);

	/* the time is over; X1: the instruction */
	here(over);
	time_over = out;
	op_i(SB, X1, S, OF(pc));
	go_to(leave);
	load(X2, PAUSE);
	whole_line();
	first = out;
}

/* ---------------------------------------------------------------- what can be reached, and what can be seen */

enum { IN_A = 1, IN_NZ = 2, IN_C = 4, IN_V = 8, ALL = 15 };
enum { REACHED = 1, ENTRY = 2 };
static uint16_t text[256];
static uint8_t mark[256], alive[257];		/* alive: what is still asked for when this instruction begins */

static int is_skip(unsigned op) { return op >> 10 == 0x09 && known(op); }
static int is_mul(unsigned kind) { return (kind & ~1u) == 0x26; }
/* what an instruction sets, and what it asks for itself */
static unsigned sets(unsigned op)
{
	unsigned kind = op >> 10, k = op >> 8 & 3;

	if (kind >= 0x12 && kind <= 0x15)
		return IN_NZ | IN_C | IN_V;
	if (kind >= 0x20 && kind <= 0x25)
		return ALL;
	if (kind == 0x16 || (kind >= 0x28 && kind <= 0x37))
		return IN_A | IN_NZ;
	return ((kind == 0x18 || kind == 0x19) && !k) || kind == 0x3c || (op & 0xfcff) == 0xe000 ? IN_A : 0;
}
static unsigned asks(unsigned op)
{
	static const uint8_t flag[4] = { IN_V, IN_C, IN_NZ, IN_NZ }, jump[8] = { 0, 0, 0, IN_NZ, IN_C, IN_NZ, IN_V, 0 };
	unsigned kind = op >> 10, k = op >> 8 & 3;

	if (kind == 0x09)
		return flag[k];
	if (kind < 0x10)
		return jump[kind & 7];
	if ((kind >= 0x12 && kind <= 0x16) || (kind >= 0x20 && kind <= 0x37) || kind == 0x3c || (kind == 0x38 && !k))
		return IN_A;
	return !(kind & 1) && !(op & 0xff) ? IN_A : 0;
}
static unsigned at_target(unsigned pc, unsigned op)	/* a jump there may be the end of the time: then all can be seen */
{
	return op & 0x200 || (op & 0xff) <= pc ? ALL : alive[op & 0xff];
}
static void look_who_asks(void)
{
	int again;

	memset(alive, 0, 256);
	alive[256] = ALL;
	do {
		again = 0;
		for (unsigned pc = 256; pc--;) {
			unsigned op = text[pc], kind = op >> 10, v = alive[pc + 1];

			if (kind == 0x0f || kind == 0x3f)
				v = ALL;
			else if (kind == 0x02 || kind == 0x0a)
				v = at_target(pc, op);
			else if ((kind > 0x02 && kind < 0x07) || (kind > 0x0a && kind < 0x0f))
				v |= at_target(pc, op);
			else if (kind == 0x09)
				v |= pc < 255 ? alive[pc + 2] : ALL;
			v = known(op) ? (v & ~sets(op)) | asks(op) : ALL;
			again |= v != alive[pc];
			alive[pc] = (uint8_t)v;
		}
	} while (again);
}
/* "skip; jmp" is one jump for the opposite, if nobody comes in between */
static int skips_jump(unsigned pc) { return pc < 254 && is_skip(text[pc]) && text[pc + 1] >> 8 == 0x08 && !(mark[pc + 1] & ENTRY); }
/* The last instruction of a page goes on into the next page: that is for cx4.c */
static int left_out(unsigned pc)
{
	unsigned op = text[pc], kind = op >> 10;

	return !known(op) || (pc == 255 && kind != 0x02 && kind != 0x0a && kind != 0x0f && kind != 0x3f) || (pc == 254 && kind == 0x09) ||
	       (kind == 0x3c && (op & 0xf0) != 0x60);
}
static void reach(unsigned pc, unsigned how) { mark[pc] |= (uint8_t)how; }
static void look_how_far(const page_t *p)
{
	int again;

	for (unsigned pc = 0; pc < 256; pc++)
		mark[pc] = p->from[pc >> 5] >> (pc & 31) & 1 ? REACHED | ENTRY : 0;
	do {
		uint8_t before[256];

		memcpy(before, mark, 256);
		for (unsigned pc = 0; pc < 256; pc++) {
			unsigned op = text[pc], kind = op >> 10;

			if (!(mark[pc] & REACHED) || left_out(pc))
				continue;
			if (((kind >= 0x02 && kind < 0x07) || (kind >= 0x0a && kind < 0x0f)) && !(op & 0x200))
				reach(op & 0xff, REACHED | ENTRY);
			if (kind >= 0x0a && kind < 0x0f && pc < 255)
				reach(pc + 1, REACHED | ENTRY);
			if (kind == 0x09)
				reach(pc + 2, skips_jump(pc) ? REACHED : REACHED | ENTRY);
			if (kind != 0x02 && kind != 0x0a && kind != 0x0f && kind != 0x3f)
				reach(pc + 1, REACHED);
		}
		again = memcmp(before, mark, 256) != 0;
	} while (again);
}

/* ---------------------------------------------------------------- the translation */

typedef struct {
	uint32_t *from;			/* the jump that goes here */
	enum { NEAR_BY, TAKEN, GIVE_UP } what;
	uint8_t pc, a, z;
	int took;
} later_t;
static later_t later[1024];
static unsigned laters;
static uint32_t *made[256];		/* the code for each instruction */
static unsigned a, z;			/* where A is, and the last result */
static int took;			/* cycles since "left" was right */
static int comes;			/* and when the byte from outside is there; 0: it is */
static int runs;			/* the last instruction can go on to the next one */
static unsigned keep;			/* of A and NZ: what is asked for behind this instruction, and not set by it */
static uint32_t name;			/* of the page */

static void after(uint32_t *from, int what, unsigned pc)
{
	later[laters++] = (later_t){ from, what, (uint8_t)pc, (uint8_t)a, (uint8_t)z, took };
}
static void go_home(unsigned what)
{
	if (z != NZ && (what & IN_NZ || (z == A && a != A)))	/* also when A comes back to where the last result is */
		move(NZ, z), z = NZ;
	if (what & IN_A && a != A)
		move(A, a), a = A;
}
static void clock(void)
{
	if (took)
		op_i(ADDIU, LEFT, LEFT, (unsigned)-took);
	took = 0;
}
static void free_reg(unsigned r)	/* it is written now; A or NZ may still be in it */
{
	int back = a == r && r != A && keep & IN_A;	/* then A is written, too */

	if ((z == r || (back && z == A)) && z != NZ && keep & IN_NZ)
		move(NZ, z), z = NZ;
	if (back)
		move(A, r), a = A;
}
/* Where a new A goes: to a register at once if the next instruction puts it there; that one is done then */
static unsigned new_a(unsigned *pc)
{
	unsigned d = A;

	if (*pc < 254 && (text[*pc + 1] & 0xfff0) == 0xe060 && !(mark[*pc + 1] & ENTRY)) {
		d = HOME(text[++*pc] & 15);
		took++;
	}
	free_reg(d);
	return d;
}
static unsigned value(unsigned o, unsigned t)	/* a name that can be read, 8 bits to the left; t: if a register is needed for it */
{
	if (o >= 0x60 && o < 0x70)
		return HOME(o - 0x60);
	switch (o) {
	case 0x00: return a;
	case 0x01: op_r(MFHI, t, 0, 0); op_s(SLL, t, t, 8); return t;
	case 0x02: op_r(MFLO, t, 0, 0); return t;
	case 0x03: op_i(LW, t, S, OF(ext)); break;
	case 0x08: op_i(LW, t, S, OF(rom)); break;
	case 0x0c: op_s(SLL, t, RAM, 8); return t;
	case 0x13: op_i(LW, t, S, OF(from)); break;
	case 0x1c: op_i(LW, t, S, OF(base)); break;
	case 0x28: op_i(LHU, t, S, OF(next)); break;
	case 0x50: return 0;
	default: load(t, constant[o - 0x50] << 8); return t;
	}
	op_s(SLL, t, t, 8);
	return t;
}
static void write_name(unsigned o, unsigned v, unsigned pc)
{
	if (o >= 0x60 && o < 0x70) {
		if (HOME(o - 0x60) != v) {
			free_reg(HOME(o - 0x60));
			move(HOME(o - 0x60), v);
		}
		return;
	}
	switch (o) {
	case 0x00:
		if (v != a) {
			free_reg(A);
			move(A, v);
			a = A;
		}
		return;
	/* the processor may forget one half of a product when the other is written: so it is read before, and written, too */
	case 0x01: op_s(SRA, X0, v, 8); op_r(MFLO, X1, 0, 0); op_r(MTHI, 0, X0, 0); op_r(MTLO, 0, X1, 0); return;
	case 0x02: op_r(MFHI, X1, 0, 0); op_r(MTLO, 0, v, 0); op_r(MTHI, 0, X1, 0); return;
	case 0x0c: op_s(SRL, RAM, v, 8); return;
	case 0x28: ext(X0, v, 8, 15); op_i(SH, X0, S, OF(next)); return;
	}
	op_s(SRL, X0, v, 8);
	op_i(SW, X0, S, o == 0x03 ? OF(ext) : o == 0x08 ? OF(rom) : o == 0x13 ? OF(from) : OF(base));
	if (o == 0x1c) {
		op_i(ANDI, X0, X0, 0xfff);
		op_i(SLTIU, X1, X0, 0xb01);
		after(branch(BEQ, X1, 0), GIVE_UP, pc + 1);
		op_r(ADDU, B, X0, S);
	}
}

/* x + y or p - q into d, with the flags that somebody asks for.  number: q or y is this number, not a register */
static void sum(int minus, unsigned d, unsigned p, unsigned q, int number, unsigned asked)
{
	unsigned t = d;

	if (number >= 0 && (asked & IN_V || number > (minus ? 0x8000 : 0x7fff) || (asked & IN_C && minus && number > 0x7fff))) {
		load(X1, (unsigned)number);
		q = X1;
		number = -1;
	}
	if (minus && asked & IN_C) {
		if (number >= 0)
			op_i(SLTIU, C, p, (unsigned)number);
		else
			op_r(SLTU, C, p, q);
	}
	if ((asked & IN_V || (asked & IN_C && !minus)) && (d == p || d == q))
		t = X2;
	if (number >= 0)
		op_i(ADDIU, t, p, (unsigned)(minus ? -number : number));
	else
		op_r(minus ? SUBU : ADDU, t, p, q);
	if (!minus && asked & IN_C) {
		op_r(SLTU, C, t, p);
		op_i(XORI, C, C, 1);
	}
	if (asked & IN_V) {
		op_r(XOR, X3, p, minus ? q : t);
		op_r(XOR, V, minus ? p : q, t);
		op_r(AND, V, V, X3);
	}
	move(d, t);
}
static void compare(unsigned p, unsigned q, int number, unsigned asked)
{
	if (number < 0 && !q) {				/* with 0: nothing to do for N and Z */
		if (asked & IN_C)
			move(C, 0);
		if (asked & IN_V)
			move(V, 0);
		if (p && p < A && asked & IN_NZ)
			move(NZ, p), p = NZ;
		z = p;
		return;
	}
	if (asked)
		sum(1, asked & IN_NZ ? NZ : X2, p, q, number, asked);
	z = NZ;
}
static void shift_by(unsigned way, unsigned d, unsigned x, unsigned n)	/* 0 right, 1 with the sign, 2 around, 3 left */
{
	if (!n || (n == 24 && way == 2))
		move(d, x);
	else if (way == 3)
		op_s(SLL, d, x, n);
	else if (n == 24 && way == 0)
		move(d, 0);
	else {
		if (way == 2)
			op_s(SLL, X1, x, 24 - n);
		op_s(way == 1 ? SRA : SRL, d, x, way == 1 && n == 24 ? 31 : n + 8);
		op_s(SLL, d, d, 8);
		if (way == 2)
			op_r(OR, d, d, X1);
	}
}
static void shift_by_register(unsigned way, unsigned d, unsigned x, unsigned y)
{
	ext(X1, y, 8, 5);
	op_i(SLTIU, X2, X1, 25);
	op_r(MOVZ, X1, 0, X2);
	if (way == 3) {
		op_r(SLLV, d, X1, x);
		return;
	}
	if (way == 2) {
		load(X3, 24);
		op_r(SUBU, X3, X3, X1);
		op_r(SLLV, X3, X3, x);
	}
	op_r(way == 1 ? SRAV : SRLV, d, X1, x);
	op_s(SRL, d, d, 8);			/* no ins: docs/hardware.md, "Processor" */
	op_s(SLL, d, d, 8);
	if (way == 2)
		op_r(OR, d, d, X3);
}

static void remember(unsigned pc)	/* where a call comes back to */
{
	op_i(LBU, X0, S, OF(depth));
	load(X2, (name << 8) + pc + 1);
	op_s(SLL, X1, X0, 2);
	op_r(ADDU, X1, X1, S);
	op_i(SW, X2, X1, OF(stack));
	op_i(ADDIU, X0, X0, 1);
	op_i(ANDI, X0, X0, 7);
	op_i(SB, X0, S, OF(depth));
}
static void taken(unsigned pc)		/* the jump or call there, when all is at home and the time is right */
{
	unsigned op = text[pc], o = op & 0xff;

	if (op >> 10 >= 0x0a)
		remember(pc);
	if (op & 0x200) {
		op_i(LHU, X0, S, OF(next));
		go_to(turn_page);
		load(X1, o);
	} else if (o > pc) {
		after(branch(BEQ, 0, 0), NEAR_BY, o);
		put_word(0);
	} else {
		after(branch(BGTZ, LEFT, 0), NEAR_BY, o);
		load(X1, o);
		go_to(time_over);
		put_word(0);
	}
}
/* a jump that is taken if a flag (0 V, 1 C, 2 Z, 3 N) is on (or off); its delay slot counts only then */
static uint32_t *jump_if(unsigned flag, int on)
{
	if (flag == 1)
		return branch(on ? BEQL : BNEL, C, 0);
	if (flag == 2)
		return branch(on ? BEQL : BNEL, z, 0);
	return branch(1, flag ? z : V, on ? 2 : 3);
}
/* cx4.c goes on with this instruction */
static void give_up(unsigned at)
{
	go_home(alive[at]);
	clock();
	load(X1, at);
	op_i(SB, X1, S, OF(pc));
	go_to(leave);
	load(X2, RARE);
}
/* The byte from outside takes some cycles.  Is it certain how many of them "wait" has to wait? */
static int certain(unsigned pc)
{
	for (unsigned n = byte_took - 1; n && ++pc < 256; n--) {	/* n: cycles that are left when this instruction begins */
		unsigned kind = text[pc] >> 10;

		/* after a write to "base" (1c) cx4.c may have to go on, and would not know of the byte */
		if (mark[pc] & ENTRY || kind == 0x09 || left_out(pc) || (text[pc] & 0xfcff) == 0xe01c)
			return 0;
		if (kind == 0x07 || kind == 0x3f)
			return 1;
		if (kind && kind < 0x10 && n > 4)	/* a jump has 3 cycles, and "wait" itself 1: then the byte is there */
			return 0;
		if (kind == 0x02 || kind == 0x0a || kind == 0x0f)
			return 1;
	}
	return pc < 256;
}

/* one instruction; gives the last one that was done */
static unsigned one(unsigned pc)
{
	unsigned op = text[pc], kind = op >> 10, k = op >> 8 & 3, o = op & 0xff, asked = alive[pc + 1], x, y = 0, d;
	int number = kind & 1 ? (int)(o << 8) : -1;

	took++;
	runs = 1;
	keep = asked & ~sets(op);
	if (kind < 0x10) {		/* jumps */
		static const uint8_t flag[7] = { 0, 0, 0, 2, 1, 3, 0 };

		switch (kind) {
		case 0x00: return pc;
		case 0x02: case 0x0a:
			took += 2;
			runs = 0;
			go_home(at_target(pc, op));
			if (kind == 0x02 && !(op & 0x200) && o > pc) {
				after(branch(BEQ, 0, 0), NEAR_BY, o);
				op_i(ADDIU, LEFT, LEFT, (unsigned)-took);
				took = 0;
			} else {
				clock();
				taken(pc);
			}
			return pc;
		case 0x07:
			took = took > comes ? took : comes;
			return pc;
		case 0x09:
			if (skips_jump(pc)) {
				unsigned to = text[pc + 1] & 0xff;

				go_home(at_target(pc + 1, text[pc + 1]));
				after(jump_if(k, !(o & 1)), to > pc + 1 ? NEAR_BY : TAKEN, to > pc + 1 ? to : pc + 1);
				op_i(ADDIU, LEFT, LEFT, (unsigned)-(took + 3));
				took++;
				return pc + 1;
			}
			go_home(alive[pc + 2]);
			after(jump_if(k, o & 1), NEAR_BY, pc + 2);
			op_i(ADDIU, LEFT, LEFT, (unsigned)-(took + 1));
			return pc;
		case 0x0f:
			took += 2;
			runs = 0;
			go_home(ALL);
			go_to(come_back);
			op_i(ADDIU, LEFT, LEFT, (unsigned)-took);
			took = 0;
			return pc;
		}
		go_home(at_target(pc, op));
		after(jump_if(flag[kind & 7], 1), kind < 0x07 && !(op & 0x200) && o > pc ? NEAR_BY : TAKEN, kind < 0x07 && !(op & 0x200) && o > pc ? o : pc);
		op_i(ADDIU, LEFT, LEFT, (unsigned)-(took + 2));
		return pc;
	}
	switch (kind) {
	case 0x10:
		op_i(LW, X0, S, OF(from));
		op_i(ADDIU, X0, X0, 1);
		ext(X0, X0, 0, 24);
		op_i(SW, X0, S, OF(from));
		return pc;
	case 0x18:
		if (op == 0x612e) {
			op_i(LW, X0, S, OF(from));
			op_i(LUI, X1, 0, high_half(&seen));
			op_i(LW, X2, X1, low_half(&seen.bank));
			op_s(SRL, X3, X0, 15);
			took--;
			after(branch(BNE, X2, X3), GIVE_UP, pc);
			took++;
			op_i(LW, X1, X1, low_half(&seen.place));
			op_i(ANDI, X0, X0, 0x7fff);
			op_r(ADDU, X0, X0, X1);
			op_i(LBU, X0, X0, 0);
			op_i(SW, X0, S, OF(ext));
			comes = took - 1 + (int)byte_took;
			return pc;
		}
		/* fall through */
	case 0x19:
		if (k) {
			if (number >= 0)
				load(y = X1, (unsigned)number);
			else
				y = value(o, X1);
			write_name(k == 1 ? 0x03 : k == 2 ? 0x13 : 0x28, y, pc);
			return pc;
		}
		if (number == 0 || (number < 0 && (o >= 0x60 || !o || o == 0x50))) {	/* it is in a register already */
			a = number == 0 ? 0 : value(o, 0);
			return pc;
		}
		d = new_a(&pc);
		if (number > 0)
			load(d, (unsigned)number);
		else
			value(o, d);
		a = d;
		return pc;
	case 0x1a: case 0x1b: case 0x3a: case 0x3b:
		x = B;
		if (number < 0) {
			ext(X0, value(o, X1), 8, 12);
			x = X0;
			o = 0;
		}
		if (kind < 0x20) {
			if (x == X0)
				op_r(ADDU, X0, X0, S);
			op_i(LBU, X0, x, OF(mem) + o);
			if (k)
				op_s(SLL, X0, X0, k * 8);
			if (k == 2)
				ext(RAM, RAM, 0, 16);
			else {
				op_r(XOR, X0, X0, RAM);
				op_i(ANDI, X0, X0, k ? 0xff00 : 0xff);
			}
			op_r(XOR, RAM, RAM, X0);
			return pc;
		}
		y = RAM;
		if (k)
			op_s(SRL, y = X2, RAM, k * 8);
		if (x == X0) {			/* there is nothing at C00-FFF */
			uint32_t *no;

			op_i(SLTIU, X1, X0, sizeof(me.mem));
			no = branch(BEQ, X1, 0);
			op_r(ADDU, X0, X0, S);
			op_i(SB, y, X0, OF(mem));
			here(no);
		} else
			op_i(SB, y, x, OF(mem) + o);
		return pc;
	case 0x1c:
		ext(X0, value(o, X1), 8, 10);
		op_s(SLL, X0, X0, 2);
		op_i(LUI, X1, 0, high_half(table));
		op_r(ADDU, X0, X0, X1);
		op_i(LW, X0, X0, low_half(table));
		op_i(SW, X0, S, OF(rom));
		return pc;
	case 0x1d:
		load(X0, table[op & 0x3ff]);
		op_i(SW, X0, S, OF(rom));
		return pc;
	case 0x1e: case 0x1f:
		if (number >= 0)
			load(X1, o);
		else
			op_s(SRL, X1, value(o, X1), 8);
		if (k)
			op_i(ANDI, X1, X1, 0x7f);
		op_i(SB, X1, S, OF(next) + k);
		return pc;
	case 0x38:
		if (k) {
			op_i(LW, X3, S, OF(ext));
			op_s(SLL, X3, X3, 8);
		}
		write_name(o, k ? X3 : a, pc);
		return pc;
	case 0x3c:
		y = HOME(o & 15);
		move(X0, a);
		keep &= ~(unsigned)IN_A;
		free_reg(A);
		move(A, y);
		free_reg(y);
		move(y, X0);
		a = A;
		return pc;
	case 0x3f:
		runs = 0;
		go_home(ALL);
		clock();
		load(X1, (pc + 1) & 0xff);
		op_i(SB, X1, S, OF(pc));
		go_to(leave);
		load(X2, END);
		return pc;
	}
	/* sums, logic and shifts: x is A, by 1, 8 or 16 bits further left if k says so */
	x = a;
	if (k && x && kind != 0x16) {
		op_s(SLL, X0, a, k == 1 ? 1 : k == 2 ? 8 : 16);
		x = X0;
	}
	if (number < 0 && kind != 0x16)
		y = value(o, X1);
	else if (number == 0)
		number = -1;			/* register 0 will do */
	if (kind >= 0x12 && kind <= 0x15) {
		if (kind >= 0x14)
			compare(x, y, number, asked & sets(op));
		else {
			if (number >= 0)
				load(y = X1, (unsigned)number);
			compare(y, x, -1, asked & sets(op));
		}
		return pc;
	}
	if (is_mul(kind)) {
		if (number >= 0)
			load(y = X1, (unsigned)number);
		op_s(SRA, X0, x, 8);
		op_r(MULT, 0, X0, y);
		return pc;
	}
	d = new_a(&pc);
	asked = alive[pc + 1];
	switch (kind) {
	case 0x16:
		op_s(SLL, d, x, k == 1 ? 16 : 8);
		op_s(SRA, d, d, k == 1 ? 16 : 8);
		break;
	case 0x20: case 0x21: sum(0, d, x, y, number, asked); break;
	case 0x22: case 0x23:
		if (number >= 0)
			load(y = X1, (unsigned)number);
		sum(1, d, y, x, -1, asked);
		break;
	case 0x24: case 0x25: sum(1, d, x, y, number, asked); break;
	case 0x28: case 0x29:
		if (number >= 0)
			op_i(XORI, d, x, (unsigned)number);
		else
			op_r(XOR, d, x, y);
		load(X0, 0xffffff00);
		op_r(XOR, d, d, X0);
		break;
	case 0x2a: case 0x2b: case 0x2c: case 0x2d: case 0x2e: case 0x2f: {
		static const uint8_t with[3][2] = { { XOR, XORI }, { AND, ANDI }, { OR, ORI } };

		if (number >= 0)
			op_i(with[(kind - 0x2a) >> 1][1], d, x, (unsigned)number);
		else
			op_r(with[(kind - 0x2a) >> 1][0], d, x, y);
		break;
	}
	default:
		if (kind & 1)
			shift_by((kind >> 1 & 3), d, x, shift(o));
		else
			shift_by_register((kind >> 1 & 3), d, x, y);
	}
	a = z = d;
	return pc;
}

static int translate(page_t *p)		/* 0: no room */
{
	const uint32_t *end = room + ROOM / 4 - 1100;	/* the last instruction and what comes later, see below */
	const uint8_t *code = cart_rom(p->file);
	uint32_t **at = (uint32_t **)(void *)out, *begin = out;

	for (unsigned i = 0; i < 256; i++)
		text[i] = (uint16_t)(code[i * 2] | code[i * 2 + 1] << 8);
	look_who_asks();
	look_how_far(p);
	name = p->number;
	laters = 0;
	runs = 0;
	out += 256;
	for (unsigned pc = 0; pc < 256; pc++) {
		if (!(mark[pc] & REACHED)) {
			runs = 0;
			continue;
		}
		if (out + laters * 16 > end)
			return 0;
		if (mark[pc] & ENTRY) {
			if (runs) {
				go_home(alive[pc]);
				clock();
			}
			runs = 0;
		}
		if (!runs) {
			a = A;
			z = NZ;
			took = comes = 0;
		}
		made[pc] = out;
		if (left_out(pc) || (text[pc] == 0x612e && !certain(pc))) {
			give_up(pc);
			runs = 0;
			continue;
		}
		pc = one(pc);
	}
	for (unsigned i = 0; i < laters; i++) {		/* the list gets longer meanwhile */
		later_t l = later[i];

		if (out + (laters - i) * 16 > end + 1000)
			return 0;
		if (l.what == NEAR_BY)
			continue;
		here(l.from);
		a = l.a;
		z = l.z;
		took = l.took;
		if (l.what == TAKEN) {
			took = 0;		/* the jump has done that */
			taken(l.pc);
		} else
			give_up(l.pc);
	}
	for (unsigned i = 0; i < laters; i++)
		if (later[i].what == NEAR_BY)
			*later[i].from |= (unsigned)(made[later[i].pc] - later[i].from - 1) & 0xffff;
	for (unsigned pc = 0; pc < 256; pc++)
		at[pc] = mark[pc] & ENTRY ? made[pc] : no_code;
	p->at = (uint32_t *)(void *)at;
	whole_line();
	__builtin___clear_cache((char *)(begin + 256), (char *)out);	/* the table is no code */
	return 1;
}

static void forget(void)		/* all code; where programs come in stays known */
{
	for (unsigned i = 0; i < page_count; i++)
		pages[i].at = NULL;
	out = first;
}
static page_t *page_of(uint32_t file, uint32_t number)
{
	for (unsigned i = 0; i < page_count; i++)
		if (pages[i].file == file && pages[i].number == number)
			return &pages[i];
	return NULL;
}
/* The code for the instruction that comes next, or NULL.  jumped: the program has jumped there, so it is worth to make some */
static const uint32_t *compiled(int jumped)
{
	uint32_t file = me.held[me.now], other = me.held[me.now ^ 1];
	unsigned bit = 1u << (me.pc & 31);
	page_t *p;

	if (!room || (me.base & 0xfff) > 0xb00)
		return NULL;
	if (byte_took != byte_cycles()) {
		forget();
		byte_took = byte_cycles();
	}
	p = page_of(file, me.page);
	if (!p) {
		if (!jumped)
			return NULL;
		if (page_count == PAGES) {
			forget();
			page_count = 0;
		}
		p = &pages[page_count++];
		*p = (page_t){ .file = file, .number = me.page };
	}
	if (jumped && !(p->at && (uint32_t *)(uintptr_t)p->at[me.pc] != no_code) && !(p->from[me.pc >> 5] & bit)) {
		p->from[me.pc >> 5] |= bit;
		p->at = NULL;
	}
	if (!p->at) {
		if (!jumped)
			return NULL;
		if (!translate(p)) {
			forget();
			if (!translate(p)) {
				room = NULL;		/* cannot happen: 64 KiB are enough for each page */
				return NULL;
			}
		}
	}
	if ((uint32_t *)(uintptr_t)p->at[me.pc] == no_code)
		return NULL;
	seen.page[me.now] = me.page;
	seen.at[me.now] = p->at;
	/* If the main processor has written to the base meanwhile, the way back would lead to another page */
	p = other == file || begins(me.page) != file || (other - begins(0)) % 512 ? NULL : page_of(other, (other - begins(0)) / 512);
	seen.page[me.now ^ 1] = p && p->at ? p->number : ~0u;
	seen.at[me.now ^ 1] = p ? p->at : NULL;
	return (const uint32_t *)(uintptr_t)seen.at[me.now][me.pc];
}
static void make_room(void)
{
	page_count = 0;
	seen.bank = ~0u;
	if (!room) {
		room = cx4_made_code;
		mprotect(room, ROOM, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that; the console has no such thing */
		out = room;
		shared();
		__builtin___clear_cache((char *)room, (char *)first);
	}
	forget();
}
static void saw(uint32_t a)		/* the program reads here: the next bytes will come from the same bank */
{
	if (in_rom(a) && !(cart.size & 0x7fff)) {	/* else 32 KiB may not lie in one piece */
		seen.bank = a >> 15;
		seen.place = cart_rom(in_file(a) & ~0x7fffu);
	}
}
