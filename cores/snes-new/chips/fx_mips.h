/* SPDX-License-Identifier: MIT
 *
 * chips/fx_mips.h: the fast version of the processor in fx.c, which includes it, for the console: it turns the programs of
 * the Super FX into code of the console's processor.  It leaves the same behind as step(), to the last bit and cycle;
 * what is rare it does not know, and leaves to step().  test/fx.sh compares the two.  Nothing of this is in a state.
 *
 * What costs time on the console is above all code that is not in its 16 KiB cache.  So the code is short, and lies in the
 * order in which it was needed first: a way that was never gone is not there.
 *
 * - A block begins where a jump goes to, and has code from there up to the next jump.  Behind that there is only a call to
 *   C (fx_leave); it is replaced by a jump to more code when somebody comes there for the first time.
 * - The registers R0 to R14 stay in registers of the processor, in the upper half: then sums wrap around by themselves, a
 *   sign is a sign, and most instructions of the chip become one.
 * - Flags are worked out when somebody asks.  Until then it is known from which registers they can be (flag_t); if one
 *   of these is about to change, and the flag may still be asked for (live), it goes to the memory first.  At the
 *   beginning of a block all flags that count are there.
 * - Time.  T has the cycles, but for those that are known while the code is made (here.took): they are added later, often
 *   by an instruction that is needed anyway.
 * - Each time the program comes to another 16 bytes, it is asked whether the cache has them.  What a line costs that has to
 *   be filled is paid at once, as in pay(); E says how much of that is still to come.
 * - The slice ends only where stop_here() allows it: behind a jump, or outside of the cache where 16 bytes begin.
 * - The code depends on the ROM, on the bank, and on where the cache begins (CBR): each of these has a name, and a block
 *   belongs to one.  Outside of the cache CBR does not matter; the code there asks each time whether it is still outside.
 *   So all code stays until there is no room any more.
 */
#include <stdlib.h>
#include <sys/mman.h>
#include "fx_places.h"

enum { SITES = 8192, BLOCKS = 4096, MOST = 16, LONGEST = 9,
#ifndef FX_NARROW
	ROOM = 0x3c000, PIECE = 0x4000, NAMES = 250 };
#else					/* for test/fx.sh: all of it is full again and again */
	ROOM = 0x4000, PIECE = 0x2000, NAMES = 7 };
#endif
/* test/cost.py knows the code by the end of this name.  Whole pages, because of mprotect() */
static uint32_t fx_made_code[ROOM / 4] __attribute__((aligned(4096)));

/* Behind the state in sn.chip, so that one register is enough for both.  It counts only while a slice is done */
struct bank {				/* of the ROM */
	const uint8_t *data;
	uint16_t mask;			/* so many addresses in one are different ones */
	uint8_t in, out;		/* its names, if the cache begins at 0 and nothing is unusual; 0: not known now */
};
struct run {
	int32_t t, e;			/* T and E in fx_mips.S */
	int32_t ram_at;			/* times, as t */
	uint32_t s, z, c, v;		/* the flags: bit 31; 0 if it is on; 0 or 1; bit 31 */
	uint32_t to;			/* a jump goes there */
	/* what the registers come to that a program rarely changes: settings() */
	uint32_t key[2], cbr;		/* these it was for */
	uint32_t able;			/* 0: nothing can be done here; 1; 2: only outside of the cache */
	uint8_t *mem;			/* the bank in RAM */
	int32_t rom_at;
	uint32_t mem_mask;
	int32_t byte, word, line, early;	/* cycles for one from memory, for two and 16; and a byte is ahead by 1 << early */
	const uint8_t *data;		/* the bank for R14 */
	uint32_t data_mask;
	uint32_t back, got;
	uint32_t name_in, name_out;	/* the present names, in the upper half */
	const uint8_t *program;
	uint32_t program_mask;
	uint32_t strange;		/* the cache has something in it that is not from the present bank of the ROM */
	uint32_t no_rom;		/* the main processor has it: only what is in the cache can be done */
	uint32_t kind, never;		/* NO_ROM and NO_RAM; both, or a cartridge that cannot be done here */
	uint32_t dither, solid, deep;	/* for PLOT: what 303A and CMODE come to */
	const uint32_t *spread;		/* four bytes for each colour */
	uint32_t ones, depth, shape, screen;
	uint8_t *ram;
	uint32_t ram_mask;
	int32_t mult, fmult;		/* cycles more for these */
	void (*in_c)(unsigned what, uint32_t value);
	const struct bank *banks;
	const struct site *sites;
	const uint16_t *site_at;
	/* Here the code goes on for the next slice, if nothing is different by then.  NULL: that must be asked.  And so many
	 * cycles are not in T there */
	const void *resume;
	int32_t resume_took;
	uint32_t keep[4];
	struct { uint32_t key; const uint32_t *code; } near[NEAR];	/* where jumps have gone that are not known before */
};
#define x (*(struct run *)(void *)(sn.chip + X))
/* In what is done for each job the compiler gets one address for all of it.  Else it makes a new one for nearly every access,
 * and that is a third of the code */
#define RUN_OF(state) ((struct run *)(void *)((char *)(state) + X))
_Static_assert(X % 4 == 0 && sizeof(fx_t) <= X && X + sizeof(struct run) <= CHIP_MOST, "no room behind the state");
#define AT_(type, name, place) _Static_assert(offsetof(type, name) == (place), #name " is elsewhere in fx_places.h");
#define ATX(name, place) AT_(struct run, name, (place) - X)
#ifdef __mips__
ATX(t, X_T) ATX(e, X_E) ATX(key, X_KEY) ATX(cbr, X_CBR) ATX(able, X_ABLE) ATX(banks, X_BANKS) ATX(no_rom, X_NO_ROM)
ATX(ram_at, X_RAM_AT) ATX(mem, X_MEM) ATX(rom_at, X_ROM_AT) ATX(mem_mask, X_MEM_MASK) ATX(byte, X_BYTE)
ATX(word, X_WORD) ATX(line, X_LINE) ATX(early, X_EARLY) ATX(data, X_DATA) ATX(data_mask, X_DATA_MASK) ATX(s, X_S)
ATX(z, X_Z) ATX(c, X_C) ATX(v, X_V) ATX(to, X_TO) ATX(back, X_BACK) ATX(got, X_GOT) ATX(name_in, X_NAME_IN)
ATX(name_out, X_NAME_OUT) ATX(program, X_PROGRAM) ATX(program_mask, X_PROGRAM_MASK) ATX(strange, X_STRANGE)
ATX(dither, X_DITHER) ATX(solid, X_SOLID) ATX(deep, X_DEEP) ATX(spread, X_SPREAD) ATX(ones, X_ONES)
ATX(depth, X_DEPTH) ATX(shape, X_SHAPE) ATX(screen, X_SCREEN) ATX(ram, X_RAM) ATX(ram_mask, X_RAM_MASK)
ATX(mult, X_MULT) ATX(fmult, X_FMULT) ATX(in_c, X_IN_C) ATX(sites, X_SITES) ATX(site_at, X_SITE_AT)
ATX(resume, X_RESUME) ATX(resume_took, X_RESUME_TOOK) ATX(keep, X_KEEP) ATX(near, X_NEAR)
#endif
AT_(fx_t, r, 0) AT_(fx_t, rombr, FX_ROMBR) AT_(fx_t, lines, FX_LINES) AT_(fx_t, last, FX_LAST) AT_(fx_t, cbr, FX_CBR)
AT_(fx_t, colr, FX_COLR) AT_(fx_t, por, FX_POR) AT_(fx_t, buffer, FX_BUFFER) AT_(fx_t, drawn, FX_DRAWN)
AT_(fx_t, where, FX_WHERE) AT_(fx_t, dots, FX_DOTS) AT_(fx_t, cache, FX_CACHE)

/* gives where it was left; fx_go_to: 0: there is no code yet, 1: the slice may be over here */
const uint32_t *fx_enter(const void *code, void *state);
/* these are called by the code only */
void fx_leave(void), fx_rare(void), fx_go_to(void), fx_line(void), fx_line_at(void), fx_outside(void), fx_outside_amid(void),
	fx_outside_at(void), fx_outside_left(void), fx_empty(void), fx_ldw(void), fx_ldb(void), fx_lms(void), fx_sbk(void), fx_sms(void),
	fx_stw(void), fx_stb(void), fx_clear(void), fx_plots(void), fx_ask(void), fx_getb(void), fx_getc(void), fx_color(void), fx_mult(void), fx_umult(void),
	fx_fmult(void), fx_plot(void), fx_apart(void), fx_romb(void), fx_cmode(void);

static struct bank banks[128];
static int ready;			/* can this cartridge be done here? */

/* ---------------------------------------------------------------- what an instruction of the chip is */

enum { DO_nop, DO_move, DO_imm, DO_add, DO_adc, DO_sub, DO_sbc, DO_cmp, DO_and, DO_bic, DO_or, DO_xor, DO_not, DO_lsr, DO_asr, DO_div2,
	DO_ror, DO_rol, DO_swap, DO_sex, DO_lob, DO_hib, DO_merge, DO_mult, DO_umult, DO_fmult, DO_lmult, DO_inc, DO_dec, DO_moves,
	DO_ldw, DO_ldb, DO_lms, DO_stw, DO_stb, DO_sms, DO_sbk, DO_ramb, DO_romb, DO_getc, DO_getb, DO_getbh, DO_getbl, DO_getbs,
	DO_color, DO_cmode, DO_plot, DO_rpix,
	DO_branch, DO_loop, DO_jump, DO_jump_r, DO_cache, DO_stop, DO_slow };	/* a block ends with these */
enum { IS_SZ = 1, IS_C = 2, IS_V = 4, ALL = 7 };
static const uint8_t sets[DO_slow + 1] = {
	[DO_add] = ALL, [DO_adc] = ALL, [DO_sub] = ALL, [DO_sbc] = ALL, [DO_cmp] = ALL, [DO_merge] = ALL,
	[DO_and] = IS_SZ, [DO_bic] = IS_SZ, [DO_or] = IS_SZ, [DO_xor] = IS_SZ, [DO_not] = IS_SZ, [DO_swap] = IS_SZ, [DO_sex] = IS_SZ,
	[DO_lob] = IS_SZ, [DO_hib] = IS_SZ, [DO_mult] = IS_SZ, [DO_umult] = IS_SZ, [DO_inc] = IS_SZ, [DO_dec] = IS_SZ, [DO_rpix] = IS_SZ,
	[DO_loop] = IS_SZ, [DO_lsr] = IS_SZ | IS_C, [DO_asr] = IS_SZ | IS_C, [DO_div2] = IS_SZ | IS_C, [DO_ror] = IS_SZ | IS_C,
	[DO_rol] = IS_SZ | IS_C, [DO_fmult] = IS_SZ | IS_C, [DO_lmult] = IS_SZ | IS_C, [DO_moves] = IS_SZ | IS_V,
};

typedef struct { uint8_t from, to, alt, with; } pre_t;	/* as in fx_t */
static const pre_t nothing;
typedef struct {
	uint8_t op, d, a, b;		/* DO_; registers */
	uint8_t number;			/* instead of b there is v */
	uint8_t keeps;			/* what was chosen stays for the next one: only behind branches */
	uint8_t n, lead;		/* bytes; and of these come before the one that says what it is */
	uint16_t v, at, then;		/* the first byte is at "at", and the second one at "then" */
	uint16_t r15;			/* as this one sees it */
	pre_t first, pre;		/* what was chosen before the first byte, and before that one */
} item_t;

static const uint8_t *text;		/* the bank of the program */
static uint32_t text_mask;
static unsigned byte_at(unsigned a) { return text[a & text_mask]; }
static unsigned place_of(const item_t *i, unsigned k) { return (uint16_t)(k ? i->then + k - 1 : i->at); }
/* one that comes before another one; 0: it is something else */
static int chooses(pre_t *p, unsigned op)
{
	unsigned r = op & 15;

	if (op >> 4 == 1 && !p->with)
		p->to = (uint8_t)r;
	else if (op >> 4 == 2) {
		p->from = p->to = (uint8_t)r;
		p->with = 1;
	} else if (op >> 4 == 11 && !p->with)
		p->from = (uint8_t)r;
	else if (op >= 0x3d && op <= 0x3f)
		p->alt |= (uint8_t)(op - 0x3c);
	else
		return 0;
	return 1;
}
static pre_t chosen(const item_t *i, unsigned k)	/* before byte k */
{
	pre_t p = i->first;

	for (unsigned j = 0; j < k; j++)
		chooses(&p, byte_at(place_of(i, j)));
	return p;
}

/* The instruction whose first byte is at "at", and the others from "then" on, with what was chosen before */
static item_t what_is(unsigned at, unsigned then, pre_t p)
{
	item_t i = { .at = (uint16_t)at, .then = (uint16_t)then, .first = p }, slow;
	unsigned op, r, alt, here_is, k = 0;

	i.op = DO_slow;
	i.n = 1;
	slow = i;
	while (chooses(&p, op = byte_at(place_of(&i, k))))
		if (++k > LONGEST - 3)
			return slow;
	i.lead = (uint8_t)k;
	i.pre = p;
	i.n = (uint8_t)(k + 1);
	r = op & 15;
	alt = p.alt;
	i.d = p.to;
	i.a = p.from;
	i.b = i.v = (uint8_t)r;
	i.r15 = here_is = place_of(&i, k + 1);
#define NEXT byte_at(place_of(&i, i.n++))
	switch (op >> 4) {
	case 0:
		i.op = r == 0 ? DO_stop : r == 1 ? DO_nop : r == 2 ? DO_cache : r == 3 ? DO_lsr : r == 4 ? DO_rol : r == 5 ? DO_jump : DO_branch;
		if (r >= 5) {
			unsigned by = NEXT;

			i.v = (uint16_t)(place_of(&i, i.n) + (unsigned)(int8_t)by);
			i.keeps = 1;
		}
		break;
	case 1:
		i.op = DO_move;
		i.d = (uint8_t)r;
		break;
	case 3:
		i.op = r < 12 ? alt & 1 ? DO_stb : DO_stw : DO_loop;
		break;
	case 4:
		i.op = r < 12 ? alt & 1 ? DO_ldb : DO_ldw : r == 12 ? alt & 1 ? DO_rpix : DO_plot : r == 13 ? DO_swap : r == 15 ? DO_not :
		       alt & 1 ? DO_cmode : DO_color;
		break;
	case 5:
		i.op = alt & 1 ? DO_adc : DO_add;
		i.number = alt >> 1;
		break;
	case 6:
		i.op = alt == 3 ? DO_cmp : alt == 1 ? DO_sbc : DO_sub;
		i.number = alt == 2;
		break;
	case 7:
		i.op = !r ? DO_merge : alt & 1 ? DO_bic : DO_and;
		i.number = r && alt >> 1;
		break;
	case 8:
		i.op = alt & 1 ? DO_umult : DO_mult;
		i.number = alt >> 1;
		break;
	case 9:
		i.op = r == 0 ? DO_sbk : r < 5 ? DO_imm : r == 5 ? DO_sex : r == 6 ? alt & 1 ? DO_div2 : DO_asr : r == 7 ? DO_ror :
		       r < 14 ? DO_jump_r : r == 14 ? DO_lob : alt & 1 ? DO_lmult : DO_fmult;
		if (i.op == DO_imm) {				/* LINK */
			i.d = 11;
			i.v = (uint16_t)(here_is + r);
		} else if (i.op == DO_jump_r) {
			if (alt & 1)
				return slow;
			i.a = (uint8_t)r;
		} else if (r == 15 && i.d == 4)
			return slow;
		break;
	case 10:
	case 15:
		i.d = (uint8_t)r;
		i.v = (uint8_t)NEXT;
		if (op >= 0xf0)
			i.v |= (uint16_t)(NEXT << 8);
		else
			i.v = alt ? (uint16_t)(i.v * 2) : (uint16_t)(int8_t)i.v;
		i.op = alt & 1 ? DO_lms : alt ? DO_sms : DO_imm;
		if (i.op == DO_sms) {
			i.a = i.d;
			if (i.a == 15)
				return slow;
		}
		if (i.op == DO_imm && r == 15)
			i.op = DO_jump;
		break;
	case 11:
		i.op = DO_moves;
		i.a = (uint8_t)r;
		break;
	case 12:
		i.op = !r ? DO_hib : alt & 1 ? DO_xor : DO_or;
		i.number = r && alt >> 1;
		break;
	default:
		if (r < 15) {
			i.op = op < 0xe0 ? DO_inc : DO_dec;
			i.d = (uint8_t)r;
		} else if (op == 0xdf)
			i.op = alt == 2 ? DO_ramb : alt == 3 ? DO_romb : DO_getc;
		else
			i.op = DO_getb + alt;
		break;
	}
#undef NEXT
	/* R15 as a value */
	if (i.op == DO_move && i.a == 15 && i.d != 15) {
		i.op = DO_imm;
		i.v = i.r15;
	}
	if (i.b == 15 && !i.number && ((i.op >= DO_add && i.op <= DO_xor) || i.op == DO_mult || i.op == DO_umult)) {
		i.number = 1;
		i.v = i.r15;
	}
	if (i.a == 15 && (i.op == DO_cmp || i.op == DO_adc || i.op == DO_sbc || (i.op >= DO_lsr && i.op <= DO_rol) ||
			  i.op == DO_moves || i.op == DO_move || i.op == DO_getbh || i.op == DO_getbl || (i.op == DO_sub && !i.number && i.d == i.b)))
		return slow;
	if (i.op == DO_move && i.d == 15)
		i.op = DO_jump_r;
	return i;
}
static int asks_carry(const item_t *i) { return i->op == DO_adc || i->op == DO_sbc || i->op == DO_ror || i->op == DO_rol; }
/* does it write a register that the program has chosen? */
static int writes(const item_t *i)
{
	return (i->op >= DO_move && i->op <= DO_lms && i->op != DO_cmp) || (i->op >= DO_getb && i->op <= DO_getbs) || i->op == DO_rpix;
}
static int into(const item_t *i, unsigned r) { return i->d == r && writes(i); }

/* ---------------------------------------------------------------- where the code is for */

enum { IN_CACHE = 1, NO_ROM = 2, NO_RAM = 4 };	/* the last two: the main processor has it, and code that needs it is left */
static uint32_t names[NAMES];		/* CBR, 16 bits, kind and bank, 8 bits each.  0: none */
static unsigned name_count, name;	/* the present one, and what it says */
static unsigned in_cache, no_rom, no_ram, window, bank;

static unsigned name_for(unsigned of_bank, unsigned kind, unsigned cbr)
{
	static uint8_t guess[32];		/* the last one that was like it */
	uint32_t is = of_bank | kind << 8 | (kind & IN_CACHE ? cbr << 16 : 0);
	unsigned h = (is >> 20 ^ is) & 31, i = guess[h];

	if (i && i <= name_count && names[i] == is)
		return i;
	for (i = 1; i <= name_count && names[i] != is; i++)
		;
	if (i == NAMES)
		return 0;
	if (i > name_count)
		names[++name_count] = is;
	guess[h] = (uint8_t)i;
	return i;
}
static void use_name(unsigned n)
{
	name = n;
	in_cache = names[n] >> 8 & IN_CACHE;
	no_rom = names[n] >> 8 & NO_ROM;
	no_ram = names[n] >> 8 & NO_RAM;
	window = names[n] >> 16;
	bank = names[n] & 0xff;
	text = banks[bank].data;
	text_mask = banks[bank].mask;
}
/* Does it need a memory that the chip does not have?  Some do without at times: step() knows more.  STOP asks for one byte more */
static int not_now(const item_t *i)
{
	return (no_rom && ((i->op >= DO_getc && i->op <= DO_getbs) || i->op == DO_cache || i->op == DO_stop)) ||
	       (no_ram && ((i->op >= DO_ldw && i->op <= DO_sbk) || (i->op >= DO_cmode && i->op <= DO_rpix)));
}
/* Then not even its first byte may be paid for */
static int not_now_at(unsigned a)
{
	item_t i = what_is(a, a + 1, nothing);

	return !i.lead && not_now(&i);
}
static int within(unsigned a) { return in_cache && (uint16_t)(a - window) < 512; }

/* Where blocks begin: a bit for each byte of the ROM.  It is known before the code is made, so that a loop does not find itself
 * in the middle of a block */
static uint8_t *begins, *looked;
static uint32_t bit_of(unsigned a) { return (uint32_t)(text - cart.rom) + (a & text_mask); }
static int is_begin(unsigned a) { return begins[bit_of(a) >> 3] >> (bit_of(a) & 7) & 1; }
static void set_begin(unsigned a) { begins[bit_of(a) >> 3] |= (uint8_t)(1u << (bit_of(a) & 7)); }
/* A jump: the byte at "at" still comes, and if it is the beginning of an instruction, its rest is at the target */
static void goes_to(unsigned at, unsigned to, pre_t p)
{
	item_t i = what_is(at, to, p);

	set_begin((uint16_t)(to + i.n - 1u));
}
static void look(unsigned at)
{
	unsigned far = at;

	for (unsigned n = 0; n < 200; n++) {
		uint32_t bit = bit_of(at);
		item_t i;

		if (looked[bit >> 3] >> (bit & 7) & 1)
			return;
		looked[bit >> 3] |= (uint8_t)(1u << (bit & 7));
		i = what_is(at, at + 1, nothing);
		at = (uint16_t)(at + i.n);
		if (i.op == DO_branch || i.op == DO_jump) {
			goes_to(at, i.v, i.keeps ? i.pre : nothing);
			if (i.v > far && i.v < at + 512u)
				far = i.v;
		} else if (i.op == DO_imm && i.d == 13)
			set_begin(i.v);
		if (at > far && (i.op == DO_jump || i.op == DO_jump_r || i.op == DO_stop || into(&i, 15)))
			return;
	}
}

/* ---------------------------------------------------------------- instructions of the console's processor */

enum { AT = 1, V0, V1, A0, A1, HOME, T = 21, E, W, RAM_AT, MEM, ONE = 28, S = 30, RA };		/* as in fx_mips.S */
enum { SLL = 0, SRL = 2, SRA = 3, MOVZ = 10, MOVN = 11, ADDU = 33, SUBU = 35, AND, OR, XOR, NOR, SLT = 42, SLTU };
enum { BEQ = 4, BNE, ADDIU = 9, SLTIU = 11, ANDI, ORI, XORI, LUI, LW = 35, LHU = 37, SW = 43 };
#define IN_X(member) ((unsigned)(X + offsetof(struct run, member)))

static uint32_t *out, *cold;		/* here goes the next one; what nobody comes to twice goes behind the rest, downwards */
static uint32_t *middle;		/* of the room */
static uint32_t *loose;			/* what stands before this must stay where it is */

static void put_word(uint32_t v) { *out++ = v; }
static void op_i(unsigned op, unsigned t, unsigned s, unsigned i) { put_word(op << 26 | s << 21 | t << 16 | (i & 0xffff)); }
static void op_r(unsigned f, unsigned d, unsigned s, unsigned t) { put_word(s << 21 | t << 16 | d << 11 | f); }
static void op_s(unsigned f, unsigned d, unsigned t, unsigned by) { put_word(t << 16 | d << 11 | by << 6 | f); }
static void nop(void) { put_word(0); }
static void move(unsigned d, unsigned s) { if (d != s) op_r(OR, d, s, 0); }
static void high(unsigned d, unsigned v) { op_i(LUI, d, 0, v); }
static unsigned home(unsigned r) { return r == 15 ? V0 : HOME + r; }	/* R15: a jump, and the result is where it goes to */
static uint32_t jump_word(unsigned op, const void *to) { return op << 26 | ((uint32_t)(uintptr_t)to >> 2 & 0x3ffffff); }
enum { J = 2, JAL = 3 };
static uint32_t *aim(uint32_t *from, const uint32_t *to)	/* a branch.  NULL: too far */
{
	int32_t by = (int32_t)(to - from) - 1;

	if (by < -32768 || by > 32767)
		return NULL;
	*from = (*from & 0xffff0000) | (by & 0xffff);
	return from;
}
static uint32_t to_leave, to_line, to_line_at;	/* a branch reaches only what is near, so there are jumps to these in the middle */
static void call_if_not_below_0(unsigned r, uint32_t to)	/* the next one is done in any case */
{
	out++;
	out[-1] = 1u << 26 | r << 21 | 17u << 16;
	aim(out - 1, middle + to);
}

/* ---------------------------------------------------------------- what is known at the place that the code is made for */

/* where a flag comes from: registers of the chip, or the number v for b.  For S and Z: */
enum { KEPT,				/* it is in struct run */
	NOBODY,				/* no matter */
	VALUE,				/* a */
	LOWER,				/* the same, but S is bit 7 */
	DIFFERENCE,			/* a - b, for all of them */
	MERGED,				/* MERGE has made a, also for all */
	/* for C */
	BELOW,				/* a < b */
	TAKEN_OFF,			/* a is what was left, and b was taken off; also for V */
	BIT,				/* bit v of a; also for V */
	FIXED,				/* v */
	/* for V */
	SUM };				/* a is the sum, and b was added */
typedef struct { uint32_t kind : 5, number : 1, a : 4, b : 4, v : 16; } flag_t;
enum { SZ, C, V };
static struct here {
	flag_t f[3];
	int32_t took;			/* cycles that T does not have yet */
	uint32_t known;			/* lines that are there for sure */
	int paid;			/* the next byte is the first of 16 outside of the cache, which are paid for already */
} here;

static void sync(void)
{
	if (here.took)
		op_i(ADDIU, T, T, (unsigned)here.took);
	here.took = 0;
}
static uint32_t helper(void (*f)(void)) { return jump_word(JAL, (const void *)(uintptr_t)f); }
/* to a part in fx_mips.S, with the right time.  The last instruction may go behind the call, if nobody jumps in between */
static void call(void (*f)(void))
{
	if (here.took) {
		put_word(helper(f));
		sync();
	} else if (out > loose) {
		uint32_t last = *--out;

		put_word(helper(f));
		put_word(last);
	} else {
		put_word(helper(f));
		nop();
	}
	loose = out;
}

/* Where the code is left, and what C has to do there.  The number of it stands at the place in "sites" */
enum { AGAIN,				/* the next instruction is at "at"; it may be time to stop */
	STOPPED,			/* the slice is over, right behind a jump */
	SLOWLY,				/* for step() */
	SLOWLY_BEHIND,			/* the same behind a jump, if the slice is not over */
	ENDED,				/* STOP was there */
	GO_ON, JUMPED, LOOPED,		/* there is no code yet: from "at" on; from the target of a jump on; behind LOOP; */
	CHOOSE,				/* for this target of a jump that can go to many */
	DONE };				/* nobody comes here any more */
typedef struct site {			/* the first 16 bytes are what work() looks at */
	uint8_t why, name, paid, asked;
	pre_t pre;
	uint16_t at, to;		/* to: R15 */
	uint8_t dynamic;		/* the target: 1: is in x.to, 2: is R13 */
	int8_t took;
	uint8_t plain;			/* all flags are in struct run */
	uint8_t twice;			/* the instruction behind the call is part of what follows, too */
	uint32_t known;
	flag_t f[3];
	uint32_t *from;			/* the branch that goes here */
} site_t;
static site_t *sites;
static uint16_t *site_at;		/* for each instruction that a call comes back to */
static unsigned site_count;

static site_t *site(const uint32_t *call, unsigned why, unsigned at, unsigned to, pre_t p)
{
	site_t *s = &sites[++site_count];

	site_at[call + 2 - fx_made_code] = (uint16_t)site_count;
	*s = (site_t){ .why = (uint8_t)why, .name = (uint8_t)name, .took = (int8_t)here.took, .pre = p, .at = (uint16_t)at, .to = (uint16_t)to,
		       .known = here.known, .paid = (uint8_t)here.paid };
	memcpy(s->f, here.f, sizeof(s->f));
	s->plain = here.f[SZ].kind == KEPT && here.f[C].kind == KEPT && here.f[V].kind == KEPT;
	return s;
}
static site_t *leave_here(unsigned why, unsigned at, unsigned to, pre_t p)
{
	site_t *s = site(out, why, at, to, p);

	put_word(helper(fx_leave));
	nop();
	loose = out;
	return s;
}
/* the branch "from" goes to C */
static site_t *leave_there(uint32_t *from, unsigned why, unsigned at, unsigned to, pre_t p)
{
	site_t *s;

	cold -= 2;
	cold[0] = helper(fx_leave);
	cold[1] = 0;
	aim(from, cold);
	s = site(cold, why, at, to, p);
	s->from = from;
	return s;
}

/* ---------------------------------------------------------------- flags */

static void number_to(unsigned t, flag_t f)	/* gives the register for b */
{
	high(t, f.v);
}
static unsigned second(flag_t f, unsigned t)
{
	if (!f.number)
		return home(f.b);
	number_to(t, f);
	return t;
}
/* How to ask for it: the register is 0 or not; below 0; or two are the same */
typedef struct { uint8_t how, a, b, on; } test_t;
enum { SAME, BELOW_0 };
static test_t is_same(unsigned a, unsigned b, unsigned on) { return (test_t){ SAME, (uint8_t)a, (uint8_t)b, (uint8_t)on }; }
static test_t is_below_0(unsigned a) { return (test_t){ BELOW_0, (uint8_t)a, 0, 1 }; }
static test_t of_merged(unsigned mask, unsigned a)
{
	high(AT, mask);
	op_r(AND, AT, AT, home(a));
	return is_same(AT, 0, 0);
}
static test_t zero(void)
{
	flag_t f = here.f[SZ];

	switch (f.kind) {
	case VALUE:
	case LOWER: return is_same(home(f.a), 0, 1);
	case DIFFERENCE: return is_same(home(f.a), second(f, AT), 1);
	case MERGED: return of_merged(0xf0f0, f.a);
	default:
		op_i(LW, AT, S, IN_X(z));
		return is_same(AT, 0, 1);
	}
}
static unsigned sign_to(unsigned t)		/* bit 31 of the register that it gives */
{
	flag_t f = here.f[SZ];

	switch (f.kind) {
	case VALUE: return home(f.a);
	case LOWER: op_s(SLL, t, home(f.a), 8); break;
	case DIFFERENCE: op_r(SUBU, t, home(f.a), second(f, t)); break;
	case MERGED:
		high(t, 0x8080);
		op_r(AND, t, t, home(f.a));
		op_r(SLTU, t, 0, t);
		op_s(SLL, t, t, 31);
		break;
	default: op_i(LW, t, S, IN_X(s));
	}
	return t;
}
static test_t carry(void)
{
	flag_t f = here.f[C];

	switch (f.kind) {
	case BELOW:
		op_r(SLTU, AT, home(f.a), second(f, AT));
		return is_same(AT, 0, 0);
	case DIFFERENCE:
		op_r(SLTU, AT, home(f.a), second(f, AT));
		return is_same(AT, 0, 1);
	case TAKEN_OFF:					/* it was too much if the rest is above - b */
		op_r(NOR, AT, home(f.b), 0);
		op_r(SLTU, AT, AT, home(f.a));
		return is_same(AT, 0, 1);
	case BIT:
		op_s(SLL, AT, home(f.a), 31 - f.v);
		return is_below_0(AT);
	case MERGED: return of_merged(0xe0e0, f.a);
	case FIXED:
		op_i(ORI, AT, 0, f.v);
		return is_same(AT, 0, 0);
	default:
		op_i(LW, AT, S, IN_X(c));
		return is_same(AT, 0, 0);
	}
}
static void carry_to_at(void)			/* 0 or 1 */
{
	flag_t f = here.f[C];
	test_t t;

	if (f.kind == BIT) {
		op_s(SRL, AT, home(f.a), f.v);
		if (f.v != 31)
			op_i(ANDI, AT, AT, 1);
		return;
	}
	t = carry();
	if (t.on)
		op_i(f.kind == DIFFERENCE || f.kind == TAKEN_OFF ? XORI : SLTIU, AT, AT, 1);
	else if (f.kind == MERGED)
		op_r(SLTU, AT, 0, AT);
}
static void over_to_at(void)			/* bit 31.  V0 and V1 are used, too */
{
	flag_t f = here.f[V];
	unsigned b;

	switch (f.kind) {
	case SUM:					/* both had another sign */
		b = second(f, V1);
		op_r(SUBU, AT, home(f.a), b);
		op_r(XOR, AT, AT, home(f.a));
		op_r(XOR, V0, b, home(f.a));
		op_r(AND, AT, AT, V0);
		break;
	case TAKEN_OFF:
		b = second(f, V1);
		op_r(ADDU, AT, home(f.a), b);
		op_r(XOR, V0, AT, home(f.a));		/* that can be V0 */
		op_r(XOR, AT, AT, b);
		op_r(AND, AT, AT, V0);
		break;
	case DIFFERENCE:
		b = second(f, V1);
		op_r(SUBU, AT, home(f.a), b);
		op_r(XOR, AT, AT, home(f.a));
		op_r(XOR, V0, b, home(f.a));
		op_r(AND, AT, AT, V0);
		break;
	case BIT: op_s(SLL, AT, home(f.a), 31 - f.v); break;
	case MERGED:
		of_merged(0xc0c0, f.a);
		op_r(SLTU, AT, 0, AT);
		op_s(SLL, AT, AT, 31);
		break;
	case FIXED: high(AT, f.v << 15); break;
	default: op_i(LW, AT, S, IN_X(v));
	}
}
static void keep(unsigned which)
{
	flag_t f = here.f[which];
	unsigned r;

	if (f.kind == KEPT)
		return;
	if (which == SZ) {
		r = sign_to(AT);
		op_i(SW, r, S, IN_X(s));
		if (f.kind == MERGED) {			/* S and Z can both be on */
			of_merged(0xf0f0, f.a);
			op_i(SLTIU, AT, AT, 1);
			r = AT;
		}
		op_i(SW, r, S, IN_X(z));
	} else if (which == C) {
		carry_to_at();
		op_i(SW, AT, S, IN_X(c));
	} else {
		over_to_at();
		op_i(SW, AT, S, IN_X(v));
	}
	here.f[which] = (flag_t){ .kind = KEPT };
}
static void keep_all(unsigned which)
{
	for (unsigned f = 0; f < 3; f++)
		if (which >> f & 1)
			keep(f);
}
static int depends(flag_t f, unsigned r)
{
	switch (f.kind) {
	case KEPT: case NOBODY: case FIXED: return 0;
	case VALUE: case LOWER: case MERGED: case BIT: return f.a == r;
	default: return f.a == r || (!f.number && f.b == r);
	}
}
/* The register r will be another one: what is still asked for of the flags goes to the memory */
static void changes(unsigned r, unsigned live)
{
	for (unsigned f = 0; f < 3; f++)
		if (depends(here.f[f], r)) {
			if (live >> f & 1)
				keep(f);
			else
				here.f[f] = (flag_t){ .kind = NOBODY };
		}
}
static flag_t of_value(unsigned a) { return (flag_t){ .kind = VALUE, .a = a }; }

/* ---------------------------------------------------------------- one instruction */

static unsigned number_or(const item_t *i, unsigned t)	/* the second value */
{
	if (!i->number)
		return home(i->b);
	high(t, i->v);
	return t;
}
static void to_low_half(unsigned d, unsigned s, unsigned f, unsigned by)	/* 16 bits, shifted, and 0 behind them */
{
	op_s(f, AT, s, 16 + by);
	op_s(SLL, d, AT, 16);
}
/* ADC and SBC: the sum of three.  C and V go to the memory, if they are asked for */
static void sum_of_three(const item_t *i, unsigned live)
{
	unsigned d = home(i->d), a = home(i->a), b, minus = i->op == DO_sbc;

	carry_to_at();
	if (minus)
		op_i(XORI, AT, AT, 1);
	op_s(SLL, AT, AT, 16);
	b = number_or(i, A1);
	if (!(live & (IS_C | IS_V))) {
		op_r(minus ? SUBU : ADDU, AT, a, AT);
		op_r(minus ? SUBU : ADDU, d, AT, b);
		return;
	}
	op_r(minus ? SUBU : ADDU, V0, a, b);
	if (minus)
		op_r(SLTU, V1, a, b);
	else
		op_r(SLTU, V1, V0, b);
	op_r(minus ? SUBU : ADDU, A0, V0, AT);
	if (minus)
		op_r(SLTU, AT, V0, AT);
	else
		op_r(SLTU, AT, A0, AT);
	op_r(OR, AT, AT, V1);
	if (minus)
		op_i(XORI, AT, AT, 1);
	op_i(SW, AT, S, IN_X(c));
	op_r(XOR, AT, a, A0);
	op_r(XOR, V0, b, minus ? a : A0);
	op_r(AND, AT, AT, V0);
	op_i(SW, AT, S, IN_X(v));
	move(d, A0);
}
static void rare(unsigned what, unsigned value, void (*how)(void))
{
	if (value)
		move(A1, value);
	op_i(ORI, A0, 0, what);
	call(how);
}

/* The code for it; its bytes are paid for.  live: the flags that somebody can ask for after it.  R15 as a result is in V0 */
static void work_of(const item_t *i, unsigned live)
{
	unsigned d = home(i->d), a = home(i->a), b;
	flag_t was = here.f[C];
	int from_15 = i->a == 15 && ((i->op >= DO_add && i->op <= DO_hib) || (i->op >= DO_mult && i->op <= DO_lmult) ||
				     (i->op >= DO_stw && i->op <= DO_romb) || i->op == DO_color || i->op == DO_cmode);

	if (writes(i))
		changes(i->d, live & ~sets[i->op] & ALL);
	if (asks_carry(i))
		here.f[C] = was;
	if (from_15)
		high(a = V1, i->r15);
	switch (i->op) {
	case DO_nop: break;
	case DO_move: move(d, a); break;
	case DO_imm: high(d, i->v); break;

	case DO_add:
		if (!i->number && i->d == i->a && i->d == i->b) {	/* what it was is gone then */
			if (live & IS_C) {
				op_s(SRL, AT, a, 31);
				op_i(SW, AT, S, IN_X(c));
			}
			if (live & IS_V) {
				op_s(SLL, AT, a, 1);
				op_r(XOR, AT, AT, a);
				op_i(SW, AT, S, IN_X(v));
			}
			op_s(SLL, d, a, 1);
			here.f[C] = here.f[V] = (flag_t){ .kind = KEPT };
		} else {
			unsigned other = i->d == i->b ? i->a : i->b;

			op_r(ADDU, d, a, i->number && i->v == 1 ? ONE : number_or(i, AT));
			here.f[C] = (flag_t){ .kind = BELOW, .a = i->d, .b = other, .number = i->number, .v = i->v };
			if (from_15 && !i->number) {
				here.f[C].number = 1;
				here.f[C].v = i->r15;
			}
			here.f[V] = here.f[C];
			here.f[V].kind = SUM;
		}
		here.f[SZ] = of_value(i->d);
		break;
	case DO_sub:
	case DO_cmp:
		was = (flag_t){ .kind = DIFFERENCE, .a = i->a, .b = i->b, .number = i->number, .v = i->v };
		here.f[SZ] = here.f[C] = here.f[V] = was;
		if (i->op == DO_cmp)
			break;
		if (!i->number && i->d == i->b) {
			if (i->a == i->b) {
				here.f[C] = (flag_t){ .kind = FIXED, .v = 1 };
				here.f[V] = (flag_t){ .kind = FIXED };
			} else {
				keep_all(live & (IS_C | IS_V));
				for (unsigned f = C; f <= V; f++)
					if (here.f[f].kind != KEPT)
						here.f[f] = (flag_t){ .kind = NOBODY };
			}
		} else if (i->d == i->a || from_15) {
			here.f[V].a = i->d;
			here.f[V].kind = TAKEN_OFF;
			if (i->number)				/* a number is known: it was too much if the rest is not below - b */
				here.f[C] = i->v ? (flag_t){ .kind = BELOW, .a = i->d, .number = 1, .v = (uint16_t)-i->v } :
						   (flag_t){ .kind = FIXED, .v = 1 };
			else
				here.f[C] = here.f[V];
		}
		if (i->number && i->v == 1)
			op_r(SUBU, d, a, ONE);
		else if (i->number) {
			high(AT, (uint16_t)-i->v);
			op_r(ADDU, d, a, AT);
		} else
			op_r(SUBU, d, a, home(i->b));
		here.f[SZ] = of_value(i->d);
		break;
	case DO_adc:
	case DO_sbc:
		sum_of_three(i, live);
		here.f[C] = here.f[V] = (flag_t){ .kind = KEPT };
		here.f[SZ] = of_value(i->d);
		break;

	case DO_and:
	case DO_or:
	case DO_xor:
		op_r(i->op == DO_and ? AND : i->op == DO_or ? OR : XOR, d, a, number_or(i, AT));
		here.f[SZ] = of_value(i->d);
		break;
	case DO_bic:
		if (i->number)
			high(AT, (uint16_t)~i->v);
		else
			op_r(NOR, AT, home(i->b), 0);
		op_r(AND, d, a, AT);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_not:
		op_r(SUBU, AT, 0, a);
		op_r(SUBU, d, AT, ONE);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_lsr:
	case DO_asr:
	case DO_div2:
	case DO_ror:
	case DO_rol:
		b = i->op == DO_rol ? 31 : 16;			/* this bit goes to C */
		if (i->op == DO_ror || i->op == DO_rol) {
			carry_to_at();
			op_s(SLL, V0, AT, i->op == DO_ror ? 31 : 16);
		}
		here.f[C] = (flag_t){ .kind = BIT, .a = i->a, .v = b };
		if (i->d == i->a && live & IS_C)
			keep(C);
		if (i->op == DO_rol)
			op_s(SLL, AT, a, 1);
		if (i->op == DO_ror)
			to_low_half(AT, a, SRL, 1);
		if (i->op == DO_ror || i->op == DO_rol)
			op_r(OR, d, AT, V0);
		else if (i->op != DO_div2)
			to_low_half(d, a, i->op == DO_lsr ? SRL : SRA, 1);
		else {						/* - 1 becomes 0 */
			high(V0, 0xffff);
			op_r(XOR, V0, V0, a);
			to_low_half(AT, a, SRA, 1);
			op_r(MOVZ, AT, 0, V0);
			move(d, AT);
		}
		here.f[SZ] = of_value(i->d);
		break;
	case DO_swap:
		op_s(SRL, AT, a, 24);
		op_s(SLL, AT, AT, 16);
		op_s(SLL, d, a, 8);
		op_r(OR, d, d, AT);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_sex:
	case DO_lob:
		op_s(SLL, AT, a, 8);
		op_s(i->op == DO_sex ? SRA : SRL, d, AT, 8);
		here.f[SZ] = (flag_t){ .kind = i->op == DO_sex ? VALUE : LOWER, .a = i->d };
		break;
	case DO_hib:
		to_low_half(d, a, SRL, 8);
		here.f[SZ] = (flag_t){ .kind = LOWER, .a = i->d };
		break;
	case DO_merge:
		op_s(SRL, V0, home(7), 24);
		op_s(SLL, V0, V0, 24);
		to_low_half(AT, home(8), SRL, 8);
		op_r(OR, d, AT, V0);
		here.f[SZ] = here.f[C] = here.f[V] = (flag_t){ .kind = MERGED, .a = i->d };
		break;

	case DO_mult:
	case DO_umult:
		move(A0, a);
		move(A1, number_or(i, A1));
		call(i->op == DO_mult ? fx_mult : fx_umult);
		move(d, V0);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_fmult:
	case DO_lmult:
		if (i->op == DO_lmult)
			changes(4, live & IS_V);
		move(A0, a);
		call(fx_fmult);
		here.f[C] = (flag_t){ .kind = KEPT };
		if (i->op == DO_lmult)
			op_s(SLL, home(4), V0, 16);
		to_low_half(d, V0, SRL, 0);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_inc:
	case DO_dec:
		op_r(i->op == DO_inc ? ADDU : SUBU, d, d, ONE);
		here.f[SZ] = of_value(i->d);
		break;
	case DO_moves:
		move(d, a);
		here.f[SZ] = of_value(i->d);
		here.f[V] = (flag_t){ .kind = BIT, .a = i->d, .v = 23 };
		break;

	case DO_ldw:
	case DO_ldb:
		move(A0, home(i->b));
		call(i->op == DO_ldw ? fx_ldw : fx_ldb);
		move(d, V0);
		break;
	case DO_lms:
		op_i(ORI, A0, 0, i->v);
		call(fx_lms);
		move(d, V0);
		break;
	case DO_stw:
	case DO_stb:
		move(A0, home(i->b));
		move(A1, a);
		call(i->op == DO_stw ? fx_stw : fx_stb);
		break;
	case DO_sms:
		op_i(ORI, A0, 0, i->v);
		move(A1, a);
		call(fx_sms);
		break;
	case DO_sbk:
		move(A1, a);
		call(fx_sbk);
		break;

	case DO_getc: call(fx_getc); break;
	case DO_getb:
	case DO_getbs:
		call(fx_getb);
		if (i->op == DO_getbs) {
			op_s(SLL, V0, V0, 8);
			op_s(SRA, d, V0, 8);
		} else
			move(d, V0);
		break;
	case DO_getbh:
		call(fx_getb);
		op_s(SLL, V0, V0, 8);
		op_s(SLL, AT, a, 8);
		op_s(SRL, AT, AT, 8);
		op_r(OR, d, AT, V0);
		break;
	case DO_getbl:
		call(fx_getb);
		to_low_half(AT, a, SRL, 8);
		op_s(SLL, AT, AT, 8);
		op_r(OR, d, AT, V0);
		break;
	case DO_color:
		move(A0, a);
		call(fx_color);
		break;
	case DO_plot:
		changes(1, live);
		call(fx_plot);
		break;
	case DO_rpix:
		rare(DO_rpix, 0, fx_rare);
		op_i(LW, d, S, IN_X(got));
		here.f[SZ] = of_value(i->d);
		break;
	case DO_romb:
		move(A0, a);
		call(fx_romb);
		break;
	case DO_cmode: rare(DO_cmode, a, fx_cmode); break;
	default: rare(DO_ramb, a, fx_rare);
	}
	if (into(i, 14))
		call(fx_ask);
}
/* the console's side of that */
static void settings(void);
static void in_c(unsigned what, uint32_t value)
{
	int32_t before = now = x.t, more = x.e - x.t;

	fx.paid = (uint8_t)(more > 0 ? more : 0);
	rom_free = x.rom_at;
	ram_free = x.ram_at;
	value >>= 16;
	if (what == DO_rpix)
		x.got = (uint32_t)dot() << 16;
	else if (what == DO_cmode) {
		if ((fx.por ^ value) & OBJ)
			dots_out();
		fx.por = value & 31;
	} else {
		hold(ram_free);
		fx.rambr = value & 1;
	}
	if (what != DO_rpix)
		settings();
	x.t = now;
	x.e += now - before;
	x.rom_at = rom_free;
	x.ram_at = ram_free;
	fx.paid = 0;
}

/* ---------------------------------------------------------------- bytes, blocks and jumps */

/* Code is left where byte k of the instruction would come.  If it is not the one of a prefix, or the one behind them, the whole
 * instruction is done again */
static site_t *leave_at_byte(const item_t *i, unsigned k)
{
	site_t *s;

	if (k <= i->lead)
		return site(out, AGAIN, place_of(i, k), place_of(i, k) + 1u, chosen(i, k));
	s = site(out, SLOWLY, place_of(i, i->lead), place_of(i, i->lead + 1u), i->pre);
	s->took = (int8_t)(s->took - (int)(k - i->lead));
	return s;
}
/* Byte k of the instruction is paid for.  behind: it is the first one behind a jump */
static void byte_comes(const item_t *i, unsigned k, int behind)
{
	unsigned a = place_of(i, k), line = a >> 4 & 31;

	if ((here.took < 0 || here.took > 15 || a & 15) && (within(a) ? !(here.known >> line & 1) : behind || !(a & 15)))
		sync();
	if (within(a)) {
		if (!(here.known >> line & 1)) {
			op_s(SLL, AT, W, 31 - line);
			if (no_rom) {
				leave_at_byte(i, k)->why = SLOWLY;
				call_if_not_below_0(AT, to_leave);
				nop();
			} else {
				call_if_not_below_0(AT, a & 15 ? to_line_at : to_line);
				op_i(ORI, A0, 0, a & 15 ? a : a | (unsigned)here.took);
			}
			loose = out;
		}
		here.known |= 1u << line;
	} else if (here.paid)
		;
	else if (!(a & 15) || behind) {
		leave_at_byte(i, k);
		put_word(helper(a & 15 ? fx_outside_at : k <= i->lead ? fx_outside : fx_outside_amid));
		op_i(ORI, A0, 0, a & 15 ? a : a | (unsigned)here.took);
		loose = out;
	}
	here.paid = 0;
	here.took++;
}

static struct { uint32_t key; uint32_t *code; uint32_t live; } blocks[BLOCKS];
static unsigned block_count;
static unsigned find(unsigned a)
{
	uint32_t key = name << 16 | a;
	unsigned i = (key ^ key >> 11) % BLOCKS;

	while (blocks[i].key && blocks[i].key != key)
		i = (i + 1) % BLOCKS;
	return i;
}

/* Code outside of the cache goes on in it.  Where that begins now, it most likely always will: then fx_go_to finds the way */
static int leads_in(unsigned a) { return !in_cache && inside((uint16_t)a); }
/* where 16 bytes begin: outside of the cache the slice can end, and without the ROM the line may be missing */
static int can_leave(unsigned a) { return no_rom || !within(a); }
/* the flags that are asked for from a on before they are set.  All of them can be seen where the code is left */
static unsigned asked(unsigned a)
{
	unsigned open = ALL, live = 0, b = find(a);

	if (can_leave(a))				/* a jump can come here, too: then it is asked for the 16 bytes there */
		return ALL;
	if (blocks[b].key)
		return blocks[b].live;
	for (unsigned n = 0; n < 40 && open; n++) {
		item_t i = what_is(a, a + 1, nothing);

		if (i.op >= DO_branch || not_now(&i))
			break;
		for (unsigned k = 0; k < i.n; k++)
			if (!within(a + k))
				return live | open;
		if (asks_carry(&i))
			live |= open & IS_C;
		open &= ~(unsigned)sets[i.op];
		if (into(&i, 15))
			break;
		a = (uint16_t)(a + i.n);
	}
	return live | open;
}
static unsigned asked_there(unsigned a)		/* the same, if a may be behind the end of the cache */
{
	unsigned me = name, other = in_cache && !within(a) ? name_for(bank, no_ram, 0) : name, live;

	if (!other || leads_in(a) || (no_rom && !within(a)))
		return ALL;
	use_name(other);
	live = asked(a);
	use_name(me);
	return live;
}
/* the block that begins at a, which is here: all that counts is where everybody finds it */
static void begin_block(unsigned a, unsigned live)
{
	unsigned b = find(a);

	blocks[b].key = name << 16 | a;
	blocks[b].code = out;
	blocks[b].live = live;
	block_count++;
	for (unsigned f = 0; f < 3; f++)
		here.f[f] = (flag_t){ .kind = live >> f & 1 ? KEPT : NOBODY };
	here.known = within(a) ? 1u << (a >> 4 & 31) : 0;
	here.paid = !within(a) && !(a & 15);
	loose = out;
}
static void jump_there(const uint32_t *to)
{
	uint32_t last = out > loose ? *--out : 0;

	put_word(jump_word(J, to));
	put_word(last);
	loose = out;
}
/* The next instruction is at a.  1: its code is still to be made, and follows here */
static int goes_on_at(unsigned a, int behind)
{
	unsigned live, b;
	item_t i = { .at = (uint16_t)a };

	if (in_cache && !within(a)) {			/* there the cache is no matter */
		unsigned n = no_rom ? 0 : name_for(bank, no_ram, 0);

		if (!n) {
			leave_here(SLOWLY, a, a + 1, nothing);
			return 0;
		}
		use_name(n);
	}
	if (not_now_at(a)) {
		leave_here(SLOWLY, a, a + 1, nothing);
		return 0;
	}
	if (leads_in(a)) {
		keep_all(ALL);
		op_i(ORI, AT, 0, a);
		op_i(SW, AT, S, IN_X(to));
		sync();
		jump_there((const uint32_t *)(uintptr_t)fx_go_to);
		return 0;
	}
	live = asked(a);
	keep_all(live);
	if (within(a) ? !(here.known >> (a >> 4 & 31) & 1) : behind || !(a & 15)) {
		byte_comes(&i, 0, behind);
		here.took--;				/* but the byte itself comes there */
	}
	sync();
	b = find(a);
	if (!blocks[b].key) {
		begin_block(a, live);
		return 1;
	}
	jump_there(blocks[b].code);
	return 0;
}

/* the condition of a branch, 6 to 15.  Gives the branch, which is still to be aimed; it is taken if the condition is as "yes" says */
static uint32_t *branch_if(unsigned op, int yes)
{
	test_t t;
	flag_t s = here.f[SZ], v = here.f[V];

	yes = yes == (int)(op & 1);			/* the odd ones: BLT BEQ BMI BCS BVS */
	switch (op | 1) {
	case 7:
		if (s.kind == DIFFERENCE && v.kind == DIFFERENCE && s.a == v.a && s.b == v.b && s.number == v.number && s.v == v.v) {
			op_r(SLT, AT, home(s.a), second(s, AT));
			t = is_same(AT, 0, 0);
		} else if (s.kind == VALUE && v.kind == TAKEN_OFF && s.a == v.a && !v.number) {
			op_r(ADDU, AT, home(v.a), home(v.b));
			op_r(SLT, AT, AT, home(v.b));
			t = is_same(AT, 0, 0);
		} else {
			unsigned r;

			over_to_at();
			r = sign_to(V0);
			op_r(XOR, AT, AT, r);
			t = is_below_0(AT);
		}
		break;
	case 9: t = zero(); break;
	case 11: t = is_below_0(sign_to(AT)); break;
	case 13: t = carry(); break;
	default:
		over_to_at();
		t = is_below_0(AT);
	}
	if (t.how == BELOW_0)
		put_word(1u << 26 | (uint32_t)t.a << 21 | (yes ? 0u : 1u) << 16);
	else
		op_i(yes == t.on ? BEQ : BNE, t.b, t.a, 0);
	return out - 1;
}
static uint32_t opposite(uint32_t branch) { return branch ^ (branch >> 26 == 1 ? 1u << 16 : 1u << 26); }

/* CACHE, and the next instruction is at a: the slice may end there if the cache is empty now.  1: as in goes_on_at() */
static int empties(unsigned a)
{
	unsigned n = name_for(bank, IN_CACHE | no_ram, a & 0xfff0);

	op_i(ORI, A0, 0, a & 0xfff0);
	sync();
	site(out, AGAIN, a, a + 1, nothing);
	put_word(helper(fx_empty));
	high(A1, n);
	loose = out;
	use_name(n);
	here.known = 0;
	return goes_on_at(a, 1);
}

/* LOOP.  Its bytes have come, and at is the one behind it, which can be paid for with it, but not where 16 bytes begin */
static void loops(unsigned at)
{
	int l = (at & 15) != 0;
	uint32_t *from;

	changes(12, ALL & ~IS_SZ);
	op_r(SUBU, home(12), home(12), ONE);
	here.f[SZ] = of_value(12);
	op_i(BEQ, 0, home(12), 0);
	from = out - 1;
	here.took += l;
	if (here.took)
		sync();
	else
		nop();
	here.took = -l;
	leave_there(from, GO_ON, at, at + 1, nothing);
	leave_here(LOOPED, at, 0, nothing)->dynamic = 2;
}
static int fits_in(unsigned n) { return cold - out > (int)n && site_count + 60 < SITES && block_count + 4 < BLOCKS * 3 / 4; }
/* A jump is done, but for the byte behind it at j->at.  1: the code goes on at *next; -1: that byte was one more jump, and now
 * that is in *j */
enum { TO_THERE, TO_R13, TO_ANYWHERE };		/* the target is known; if it is still R13; it is in x.to */
struct jump { unsigned at, to; pre_t p; int how; };
static int behind_one(struct jump *j, unsigned *next)
{
	const unsigned at = j->at, to = j->to;
	const pre_t p = j->p;
	const int how = j->how;
	item_t i = what_is(at, to, p);
	int far = how == TO_ANYWHERE || (uint16_t)(at + 1) != to, near = within(at), fast;
	/* its beginning is here, and the rest there, outside of the cache: once the first byte has come there is no way back */
	int apart = !i.lead && i.n > 1 && !within(to), empty = 0;
	/* A branch to LOOP with a prefix behind it: that is for the way that is not taken, where it means something.  So it is in
	 * the program that draws the map of Star Fox, 500 times in a picture */
	int loop = i.op == DO_loop && i.lead && how == TO_THERE && fits_in(300);
	unsigned live;
	site_t *s;

	/* The same with each of the targets that come, if the target counts for what is done: it has the rest of the instruction, or
	 * it is R15 as a value */
	if (how == TO_ANYWHERE && (i.n > 1 || i.a == 15 || i.v != what_is(at, to + 1, p).v)) {
		leave_here(CHOOSE, at, 0, p)->dynamic = 1;
		return 0;
	}
	if (i.op == DO_cache && !i.lead && how != TO_ANYWHERE) {
		if (near && window == (to & 0xfff0))
			i.op = DO_nop;
		else
			empty = name_for(bank, IN_CACHE | no_ram, to & 0xfff0) != 0;
	}
	if (not_now(&i) || (no_rom && (i.n > 1 || !near || !within(to) || !(here.known >> (at >> 4 & 31) & 1)))) {
		i.op = DO_slow;
		empty = loop = 0;
	}
	if ((i.op >= DO_branch && i.op != DO_jump && !loop && !empty && (i.op != DO_jump_r || i.n == 1 || !fits_in(300))) ||
	    into(&i, 15) || (apart && (to & 15) + i.n - 1 > 16)) {
		s = leave_here(SLOWLY_BEHIND, at, to, p);
		s->dynamic = how == TO_R13 ? 2 : how == TO_ANYWHERE;
		return 0;
	}
	if (empty && !in_cache) {			/* the byte at "to" can be there from another bank, and comes before that is over */
		op_i(LW, AT, S, IN_X(strange));
		op_i(BNE, AT, 0, 0);
		nop();
		s = leave_there(out - 2, SLOWLY_BEHIND, at, to, p);
		s->dynamic = how == TO_R13 ? 2 : 0;
		loose = out;
	}
	/* here the slice may end */
	fast = here.took == -1 && near && far && !apart && how != TO_ANYWHERE;		/* one instruction does two things */
	if (here.took != -1)
		op_i(ADDIU, AT, T, (unsigned)here.took + 1);
	s = site(out, STOPPED, at, to, p);
	s->dynamic = how == TO_R13 ? 2 : how == TO_ANYWHERE;
	s->twice = (uint8_t)fast;
	call_if_not_below_0(here.took == -1 ? T : AT, to_leave);
	if (how == TO_R13) {
		uint32_t *other;

		high(AT, to);
		op_i(BNE, AT, home(13), 0);
		other = out - 1;
		if (!fast)
			nop();
		s = leave_there(other, SLOWLY_BEHIND, at, to, p);
		s->dynamic = 2;
	} else if (how == TO_ANYWHERE) {
		uint32_t *other;

		op_i(LW, AT, S, IN_X(to));
		op_i(ORI, V0, 0, (uint16_t)(at + 1));
		op_i(BEQ, V0, AT, 0);
		other = out - 1;
		nop();
		s = leave_there(other, SLOWLY_BEHIND, at, to, p);
		s->dynamic = 1;
	} else if (!fast)
		nop();
	loose = out;
	if (apart) {
		sync();
		site(out, SLOWLY_BEHIND, at, to, p);
		put_word(helper(fx_apart));
		op_i(ORI, A0, 0, to);
		loose = out;
	}
	/* the byte, and leave() */
	byte_comes(&i, 0, 0);
	if (!near && !(at & 15)) {			/* the jump is done already if the code is left there */
		s = &sites[site_count];
		s->why = SLOWLY_BEHIND;
		s->to = (uint16_t)to;
		s->pre = p;
		s->dynamic = how == TO_R13 ? 2 : how == TO_ANYWHERE;
	}
	if (far) {
		sync();
		if (near) {
			op_r(SLT, AT, T, E);
			op_r(MOVN, T, E, AT);
		} else
			call(fx_outside_left);
		loose = out;
	}
	for (unsigned k = 1; k < i.n; k++)
		byte_comes(&i, k, k == 1 && far);
	*next = (uint16_t)(to + i.n - 1u);
	if (i.op == DO_jump) {				/* a table of addresses: the one that is chosen stands behind IWT R15 */
		*j = (struct jump){ *next, i.v, i.keeps ? i.pre : nothing, TO_THERE };
		if (fits_in(300))
			return -1;
		sync();					/* they can go round in a circle, too */
		leave_here(JUMPED, j->at, j->to, j->p);
		return 0;
	}
	if (i.op == DO_jump_r) {
		op_s(SRL, AT, home(i.a), 16);
		op_i(SW, AT, S, IN_X(to));
		*j = (struct jump){ *next, 0, nothing, TO_ANYWHERE };
		return -1;
	}
	if (loop) {
		loops(*next);
		return 0;
	}
	if (empty)
		return empties(*next);
	if (how == TO_ANYWHERE)
		live = ALL;
	else
		live = asked_there(*next);
	work_of(&i, live);
	if (how == TO_ANYWHERE) {
		keep_all(ALL);
		sync();
		jump_there((const uint32_t *)(uintptr_t)fx_go_to);
		return 0;
	}
	return goes_on_at(*next, i.n == 1 && far);
}
static int behind_jump(unsigned at, unsigned to, pre_t p, int how, unsigned *next)
{
	struct jump j = { at, to, p, how };
	int goes_on;

	do
		goes_on = behind_one(&j, next);
	while (goes_on < 0);
	return goes_on;
}

/* STW (Rn), INC Rn, LOOP, INC Rn: this is how the games clear their picture, with 13,000 instructions in Star Fox */
static int is_clear(unsigned a)
{
	unsigned op = byte_at(a);

	return (a & 15) <= 12 && op > 0x30 && op < 0x3c && byte_at(a + 1) == op + 0xa0 &&
		byte_at(a + 2) == 0x3c && byte_at(a + 3) == op + 0xa0;
}
/* LOOP, PLOT: and this is how they fill a surface, up to 20,000 dots in a picture */
static int is_plots(unsigned a) { return (a & 15) <= 14 && byte_at(a) == 0x3c && byte_at(a + 1) == 0x4c; }

/* The code from a on, where everything is as "here" says, until somebody has to come by first */
static void code_from(unsigned a, pre_t p, int begin)
{
	for (;;) {
		item_t item[MOST], *last;
		uint8_t live[MOST];
		unsigned n = 0, at = a, next, l;
		int goes_on = 0, near = within(a);
		uint32_t *from;

		look(a);
		if (!fits_in(40 * MOST + 80)) {			/* in another piece */
			leave_here(GO_ON, a, a + 1, p);
			return;
		}
		if (begin && near && !no_ram && (is_clear(a) || is_plots(a))) {	/* and R13 is here: else LOOP would not come back */
			unsigned r = byte_at(a) & 15;
			uint32_t *skip;

			high(AT, a);
			op_i(BNE, AT, home(13), 0);
			skip = out - 1;
			if (is_plots(a)) {
				nop();
				put_word(helper(fx_plots));
				nop();
			} else {
				move(A0, home(r));
				put_word(helper(fx_clear));
				nop();
				move(home(r), V0);
			}
			aim(skip, out);
			loose = out;
		}
		do {						/* what comes, up to where it ends */
			item_t *i = &item[n];
			int ends;

			*i = what_is(at, at + 1, p);
			if (i->op == DO_cache && near && window == (((unsigned)at + i->n) & 0xfff0))
				i->op = DO_nop;
			/* it is left before its bytes are paid for, so it must be known here if there is a name for what follows */
			if (not_now(i) || (i->op == DO_cache && !name_for(bank, IN_CACHE | no_ram, (at + i->n) & 0xfff0)))
				i->op = DO_slow;
			ends = i->op >= DO_branch || into(i, 15);
			n++;
			at = (uint16_t)(at + i->n);
			p = nothing;
			if (ends)
				break;
			goes_on = is_begin(at) || within(at) != near || n == MOST || (near && is_plots(at));
		} while (!goes_on);
		if (goes_on)
			set_begin(at);
		last = &item[n - 1];
		/* who asks for the flags? */
		l = goes_on ? asked_there(at) : ALL;
		for (unsigned j = n; j--;) {
			const item_t *i = &item[j];

			live[j] = (uint8_t)l;
			l &= ~(unsigned)sets[i->op];
			if (asks_carry(i))
				l |= IS_C;
			if (i->op >= DO_branch)
				l = ALL;
			for (unsigned k = 0; k < i->n; k++)
				if (!((i->at + k) & 15) && can_leave(i->at + k))
					l = ALL;
		}
		for (unsigned j = 0; j < n; j++) {
			const item_t *i = &item[j];

			if (i->op == DO_slow) {
				leave_here(SLOWLY, i->at, i->at + 1u, i->first);
				return;
			}
			for (unsigned k = 0; k < i->n; k++)
				byte_comes(i, k, 0);
			if (i->op < DO_branch)
				work_of(i, live[j]);
		}
		if (goes_on) {
			if (!goes_on_at(at, 0))
				return;
			a = at;
			begin = 1;
			continue;
		}
		l = (at & 15) != 0;				/* the byte behind a jump can be paid for with it */
		switch (last->op) {
		case DO_stop:
			keep_all(ALL);
			sync();
			leave_here(ENDED, at, at + 1, nothing);
			return;
		case DO_cache:
			next = at;
			if (!empties(at))
				return;
			break;
		case DO_branch:
			if (last->v <= last->at && within(last->v) == near) {	/* a loop, most likely */
				from = branch_if(byte_at(place_of(last, last->lead)) & 15, 0);
				here.took += (int)l;
				if (here.took)
					sync();
				else
					nop();
				here.took = -(int)l;
				loose = out;
				leave_there(from, GO_ON, at, at + 1, last->pre);
				if (!behind_jump(at, last->v, last->pre, TO_THERE, &next))
					return;
				break;
			}
			from = branch_if(byte_at(place_of(last, last->lead)) & 15, 1);
			here.took += (int)l;
			if (here.took)
				sync();
			else
				nop();
			here.took = -(int)l;
			leave_there(from, JUMPED, at, last->v, last->pre);
			leave_here(GO_ON, at, at + 1, last->pre);
			return;
		case DO_loop:
			loops(at);
			return;
		case DO_jump:
			here.took += (int)l;
			sync();
			here.took = -(int)l;
			if (!behind_jump(at, last->v, last->keeps ? last->pre : nothing, TO_THERE, &next))
				return;
			break;
		default:					/* the target is in a register, or was worked out: then it is in V0 */
			op_s(SRL, AT, last->op == DO_jump_r ? home(last->a) : V0, 16);
			op_i(SW, AT, S, IN_X(to));
			if (last->op != DO_jump_r)
				for (unsigned f = 0; f < 3; f++)	/* V is the last one: it needs V0 */
					if (depends(here.f[f], 15))
						keep(f);
			here.took += (int)l;
			sync();
			here.took = -(int)l;
			behind_jump(at, 0, nothing, TO_ANYWHERE, &next);
			return;
		}
		a = next;
		p = nothing;
		begin = 1;
	}
}

/* ---------------------------------------------------------------- room for the code */

static unsigned piece;

static void open_piece(unsigned n)
{
	piece = n;
	out = &fx_made_code[n * (PIECE / 4)];
	cold = out + PIECE / 4;
	if (out == middle)
		out += 6;				/* behind the three jumps there */
	loose = out;
}
/* The code where the last slice ended is not to be gone on with; but the beginning of a job stays one */
static void not_there(void)
{
	if (x.resume != (const void *)(uintptr_t)fx_go_to)
		x.resume = NULL;
}
static void forget(void)			/* all code */
{
	not_there();
	open_piece(0);
	site_count = block_count = 0;
	memset(blocks, 0, sizeof(blocks));
	memset(x.near, 0, sizeof(x.near));
}
static void forget_names(void)
{
	name_count = 0;
	for (unsigned i = 0; i < 128; i++)
		banks[i].in = 0;
	forget();
}
static int make_room(void)			/* 0: all code is gone */
{
	if (!fits_in(1000) && piece < ROOM / PIECE - 1)
		open_piece(piece + 1);
	if (fits_in(1000))
		return 1;
	forget();
	return 0;
}
static void to_code(const uint32_t *from, const uint32_t *to) { __builtin___clear_cache((char *)(uintptr_t)from, (char *)(uintptr_t)to); }
static void jump_from(uint32_t *stub, const uint32_t *to)
{
	stub[0] = jump_word(J, to);
	stub[1] = 0;
	to_code(stub, stub + 2);
}

/* The code from "at" on */
static void goes_on_from(unsigned at, pre_t p)
{
	if (p.from | p.to | p.alt | p.with || (within(at) == within(at - 1) && !is_begin(at)))
		code_from(at, p, 0);
	else if (goes_on_at(at, 0))
		code_from(at, p, 1);
}
/* Somebody comes by here for the first time.  Gives the code; NULL: all code is gone, and that place with it */
static const uint32_t *more_code(site_t *s, uint32_t *stub)
{
	uint32_t *begin, *was_cold, *from = s->from;
	unsigned next, to;

	if (!make_room())
		return NULL;
	use_name(s->name);
	memcpy(here.f, s->f, sizeof(here.f));
	here.took = s->took;
	here.known = s->known;
	here.paid = s->paid;
	if (out == stub + 2)
		out = stub;				/* it takes the place of the call */
	else if (s->why == JUMPED && out == from + 4 && sites[site_at[from + 4 - fx_made_code]].why == GO_ON) {
		/* The way that is gone first goes straight on, and the other one gets the call at the end */
		site_t *other = &sites[site_at[from + 4 - fx_made_code]];

		site_at[stub + 2 - fx_made_code] = site_at[from + 4 - fx_made_code];
		other->from = from;
		*from = opposite(*from);
		out = from + 2;
		from = NULL;
	}
	begin = loose = out;
	was_cold = cold;
	to = s->why == LOOPED ? fx.r[13] : s->to;
	if (s->why == CHOOSE) {
		unsigned at = s->at;
		pre_t p = s->pre;

		to = x.to;
		op_i(LW, AT, S, IN_X(to));
		op_i(ORI, V0, 0, to);
		op_i(BNE, V0, AT, 0);
		nop();
		loose = out;
		leave_there(out - 2, CHOOSE, at, 0, p)->dynamic = 1;
		if (behind_jump(at, to, p, TO_THERE, &next))
			code_from(next, nothing, 1);
	} else if (s->why != GO_ON) {
		if (behind_jump(s->at, to, s->pre, s->why == LOOPED ? TO_R13 : TO_THERE, &next))
			code_from(next, nothing, 1);
	} else {
		unsigned b = find(s->at);

		if (blocks[b].key && blocks[b].code == stub) {	/* a block that had no room but for this call: it is here now */
			blocks[b].code = begin;
			code_from(s->at, nothing, 1);
		} else
			goes_on_from(s->at, s->pre);
	}
	s->why = DONE;					/* nobody comes here any more */
	to_code(begin == stub || !s->from || begin != s->from + 2 ? begin : begin - 2, out);
	to_code(cold, was_cold);
	if (begin != stub && begin != s->from + 2)
		jump_from(stub, begin);
	if (from && aim(from, begin))
		to_code(from, from + 1);
	return begin;
}
/* The call at s was for a byte outside of the cache, and now it is inside, because of where the cache begins now.  That will come
 * again: from now on it asks for this beginning first, and has the code for it */
static void way_in(site_t *s, uint32_t *there)
{
	uint32_t *begin, *was_cold, *outside;
	unsigned n = x.name_in >> 16;

	if (s->asked == 4 || there[0] == helper(fx_empty) || !fits_in(600))
		return;
	s->asked++;
	use_name(n);
	memcpy(here.f, s->f, sizeof(here.f));
	here.took = s->took;
	here.known = 0;
	here.paid = 0;
	begin = loose = out;
	was_cold = cold;
	op_i(LW, AT, S, IN_X(name_in));
	high(V0, n);
	op_i(BNE, V0, AT, 0);
	outside = out - 1;
	nop();
	loose = out;
	goes_on_from(s->at, s->pre);
	aim(outside, out);
	put_word((there[0] & 0x3ffffff) | (uint32_t)J << 26);
	nop();
	loose = out;
	there[0] = jump_word(JAL, begin);
	to_code(begin, out);
	to_code(cold, was_cold);
	to_code(there, there + 1);
}
/* the code for a jump to a, which was not known before, for fx_go_to.  0: it was not found or made, and all other code is gone */
static int new_way(unsigned a)
{
	unsigned b, inside_ = (unsigned)inside((uint16_t)a), i = (a ^ a >> 8) & (NEAR - 1);
	uint32_t n = inside_ ? x.name_in : x.name_out;

	use_name(n >> 16);
	if (not_now_at(a))
		return 0;
	b = find(a);
	if (!blocks[b].key) {
		uint32_t *begin, *was_cold;

		if (!make_room())
			return 0;
		b = find(a);
		begin = out;
		was_cold = cold;
		here.took = 0;
		begin_block(a, asked(a));
		code_from(a, nothing, 1);
		to_code(begin, out);
		to_code(cold, was_cold);
	}
	x.near[i].key = n | a;
	x.near[i].code = blocks[b].code;
	return 1;
}

/* ---------------------------------------------------------------- the state and struct run */

/* What is in the cache.  Other games write PBR for each job, and find the lines of the one before the last again */
static unsigned lines_from;		/* if x.strange: they are all from this bank; 0xff: nobody knows */
static void lines_gone(void) { x.strange = 0; x.cbr = ~0u; }		/* no CBR is like that: settings() */
static void strange(void) { x.strange = 1; x.cbr = ~0u; lines_from = 0xff; }
static void line_new(void)
{
	if (x.strange || in_ram())
		strange();
}
static void bank_new(unsigned v)		/* PBR will be v */
{
	if (!fx.lines)
		lines_gone();
	else {
		if (!x.strange)
			lines_from = fx.pbr & 0x7f;
		x.strange = lines_from != (v & 0x7f);
	}
}
static uint32_t four(const uint8_t *p)
{
	uint32_t v;

	memcpy(&v, __builtin_assume_aligned(p, 4), 4);
	return v;
}
static void starts(void)			/* at fx.at */
{
	x.to = fx.at;
	x.resume = (const void *)(uintptr_t)fx_go_to;
	x.resume_took = 0;
	if (fx.ended | four(&fx.from)) {	/* in a strange state: nothing is done now, or a prefix is there: that is for one() */
		x.resume = NULL;
		fx.pipe = there(fx.at);
	}
}
static void all_new(void)			/* the state is another one */
{
	memset(&x, 0, sizeof(x));
	x.key[1] = x.cbr = ~0u;			/* the registers never are like that */
	x.ram = ram(0);
	x.ram_mask = RAM_MASK;
	x.mem_mask = RAM_MASK & 0xffff;
	x.ones = 0x01010101;
	x.in_c = in_c;
	x.banks = banks;
	x.sites = sites;
	x.site_at = site_at;
	for (unsigned line = 0; line < 32; line++)
		if (fx.lines >> line & 1) {
			const uint8_t *p = rom(fx.pbr, (uint16_t)(fx.cbr + ((line - (fx.cbr >> 4)) & 31) * 16));

			if (!p || memcmp(p, fx.cache + line * 16, 16))
				strange();
		}
}

/* Four registers at once: which bank of the program, of the ROM, of the RAM, and where the picture is; and all others that count,
 * with one that does not */
_Static_assert(offsetof(fx_t, pbr) % 2 == 0 && offsetof(fx_t, rombr) == offsetof(fx_t, pbr) + 1 && offsetof(fx_t, rambr) == offsetof(fx_t, pbr) + 2 &&
	       offsetof(fx_t, scbr) == offsetof(fx_t, pbr) + 3 && offsetof(fx_t, por) % 4 == 0 && offsetof(fx_t, cfgr) == offsetof(fx_t, por) + 1 &&
	       offsetof(fx_t, clsr) == offsetof(fx_t, por) + 2 && offsetof(fx_t, from) % 4 == 0 && offsetof(fx_t, with) == offsetof(fx_t, from) + 3,
	       "fx_t is not as it is read here, and in fx_mips.S");
static uint32_t two(const uint8_t *p)
{
	uint16_t v;

	memcpy(&v, __builtin_assume_aligned(p, 2), 2);
	return v;
}
#define KEY_0(f) (two(&(f)->pbr) | two(&(f)->rambr) << 16)
#define KEY_1(f) (four(&(f)->por) << 8 | (f)->scmr)

static uint8_t spread_low[2][16][4] __attribute__((aligned(4)));	/* a byte for each bit of a colour, in its lowest bit; for 4 colours */
/* What the registers of the pixels and of the speed come to.  The games hardly ever change them */
static FAR void seldom(void)
{
	x.key[1] = KEY_1(&fx);
	x.byte = a_byte();
	x.word = 2 * x.byte;
	x.line = 16 * x.byte;
	x.early = x.byte == 5 ? 2 : 1;
	x.mult = fx.cfgr & 0x20 ? 0 : 1;
	x.fmult = fx.cfgr & 0x20 ? 3 : 7;
	x.depth = planes();
	x.deep = x.depth == 8;
	x.spread = (const uint32_t *)(const void *)spread_low[x.depth == 2][0];
	x.dither = x.depth != 8 && fx.por & DITHER ? 1 : 0;
	x.solid = 256u * !!(fx.por & CLEAR) + (x.depth == 2 ? 3 : x.depth == 4 || fx.por & FREEZE ? 15 : 255);
	x.shape = fx.por & OBJ || (fx.scmr & HEIGHT) == HEIGHT ? 0 : fx.scmr & 0x20 ? 24 : fx.scmr & 4 ? 20 : 16;
	x.kind = (fx.scmr & RON ? 0 : NO_ROM) | (fx.scmr & RAN ? 0 : NO_RAM);
	x.no_rom = x.kind & NO_ROM;
	x.never = !ready || x.kind == (NO_ROM | NO_RAM);
}
static FAR void names_new(void)
{
	unsigned in = 0, outside = 0;

	x.able = x.never || in_ram() || (x.strange && x.no_rom) ? 0 : 1 + x.strange;
	if (!x.able)
		return;
	while (!(in = name_for(fx.pbr & 0x7f, IN_CACHE | x.kind, fx.cbr)) || !(outside = name_for(fx.pbr & 0x7f, x.kind, 0)))
		forget_names();				/* there are so many only if a program does it on purpose */
	/* these are no names: nobody finds a way to there then */
	x.name_in = x.strange ? 0xffffu << 16 : in << 16;
	x.name_out = x.no_rom ? 0xfffeu << 16 : outside << 16;
	if (!(x.kind | x.strange | fx.cbr)) {
		banks[fx.pbr & 0x7f].in = (uint8_t)in;
		banks[fx.pbr & 0x7f].out = (uint8_t)outside;
	}
}
/* and the banks, and where the cache begins: these are different for each job */
static void settings(void)
{
	fx_t *f = the_state();
	struct run *r = RUN_OF(f);
	const struct bank *program = &r->banks[f->pbr & 0x7f], *data = &r->banks[f->rombr & 0x7f];

	if (r->key[1] != KEY_1(f))
		seldom();
	r->key[0] = KEY_0(f);
	r->cbr = f->cbr;
	r->mem = r->ram + ((uint32_t)f->rambr << 16 & r->ram_mask);
	r->screen = f->scbr * 1024u;
	r->data = data->data;
	r->data_mask = data->mask;
	r->program = program->data;
	r->program_mask = program->mask;
	if (r->kind | r->strange | r->cbr | !program->in)
		names_new();
	else {
		r->able = 1;
		r->name_in = (uint32_t)program->in << 16;
		r->name_out = (uint32_t)program->out << 16;
	}
}
/* behind a prefix or a jump, or with a byte that is not there any more? */
static int between(void)
{
	return four(&fx.from) || fx.late || fx.r[15] != (uint16_t)(fx.at + 1) || fx.pipe != there(fx.at);
}

/* S and Z, C, and V are not all in struct run where the code was left */
static FAR void flags_back(const flag_t *f)
{
	uint32_t a = (uint32_t)fx.r[f->a % 15] << 16, b = f->number ? (uint32_t)f->v << 16 : (uint32_t)fx.r[f->b % 15] << 16, v;

	switch (f->kind) {				/* S and Z */
	case DIFFERENCE: a -= b;	/* fall through */
	case VALUE:
		fx.sign = a >> 31;
		fx.zero = !a;
		break;
	case LOWER:
		fx.sign = a >> 23 & 1;
		fx.zero = !a;
		break;
	case MERGED:
		fx.sign = (a & 0x80800000) != 0;
		fx.zero = (a & 0xf0f00000) != 0;
	}
	f++;
	a = (uint32_t)fx.r[f->a % 15] << 16;
	b = f->number ? (uint32_t)f->v << 16 : (uint32_t)fx.r[f->b % 15] << 16;
	switch (f->kind) {
	case BELOW: fx.carry = a < b; break;
	case DIFFERENCE: fx.carry = a >= b; break;
	case TAKEN_OFF: fx.carry = a + b >= b; break;
	case BIT: fx.carry = a >> f->v & 1; break;
	case MERGED: fx.carry = (a & 0xe0e00000) != 0; break;
	case FIXED: fx.carry = f->v & 1;
	}
	f++;
	a = (uint32_t)fx.r[f->a % 15] << 16;
	b = f->number ? (uint32_t)f->v << 16 : (uint32_t)fx.r[f->b % 15] << 16;
	switch (f->kind) {
	case SUM: fx.over = ((a - b) ^ a) >> 31 & (b ^ a) >> 31; break;
	case TAKEN_OFF: a += b;		/* fall through */
	case DIFFERENCE:
		v = a - b;
		fx.over = (a ^ b) >> 31 & (a ^ v) >> 31;
		break;
	case BIT: fx.over = a >> f->v & 1; break;
	case MERGED: fx.over = (a & 0xc0c00000) != 0; break;
	case FIXED: fx.over = f->v & 1;
	}
}

/* ---------------------------------------------------------------- the slice */

static void fast_begin(void)
{
	static int once;
	uint32_t high = (uintptr_t)cart.rom & 3 ? 0 : cart.size == 0x8000 ? 0x7fff : cart.size & 0xffff ? 0 : 0xffff;

	for (unsigned c = 0; c < 16; c++)
		for (unsigned p = 0; p < 4; p++)
			spread_low[0][c][p] = c >> p & 1, spread_low[1][c][p] = p < 2 ? c >> p & 1 : 0;
	middle = &fx_made_code[ROOM / PIECE / 2 * (PIECE / 4)];
	if (!once) {
		static void (*const to[3])(void) = { fx_leave, fx_line, fx_line_at };

		once = 1;
		mprotect(fx_made_code, ROOM, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that; the console has no such thing */
		for (unsigned i = 0; i < 3; i++) {
			middle[2 * i] = jump_word(J, (const void *)(uintptr_t)to[i]);
			middle[2 * i + 1] = 0;
		}
		to_leave = 0;
		to_line = 2;
		to_line_at = 4;
		to_code(middle, middle + 6);
		sites = calloc(SITES, sizeof(*sites));
		site_at = calloc(ROOM / 4 + 2, sizeof(*site_at));
	}
	free(begins);
	begins = calloc(2, cart.size / 8 + 1);
	looked = begins ? begins + cart.size / 8 + 1 : NULL;
	/* a jump stays within 256 MiB */
	ready = high && begins && sites && site_at && !(((uintptr_t)fx_made_code ^ (uintptr_t)fx_leave) >> 28) &&
		!(((uintptr_t)fx_made_code ^ (uintptr_t)(fx_made_code + ROOM / 4)) >> 28);
	for (unsigned i = 0; i < 128; i++) {
		banks[i].data = i < 0x60 ? rom(i, 0) : (const uint8_t *)"";
		banks[i].mask = i < 0x40 ? 0x7fff : i < 0x60 ? high : 0;
	}
	all_new();
	forget_names();
}
/* The code has come to where there is none yet.  Gives it; or NULL, if it goes on without, and *s says where it is */
static FAR const void *elsewhere(const uint32_t *back, const site_t **s)
{
	static site_t place;

	if ((uintptr_t)back > 1) {
		const void *more;

		place = **s;
		more = more_code(&sites[*s - sites], (uint32_t *)(uintptr_t)(back - 2));
		if (more)
			return more;
		place.why = place.why == GO_ON ? SLOWLY : SLOWLY_BEHIND;
	} else {
		if (!back && !((inside((uint16_t)x.to) ? x.strange : x.no_rom)) && new_way(x.to))
			return (const void *)(uintptr_t)fx_go_to;
		place = (site_t){ .why = AGAIN, .at = (uint16_t)x.to, .to = (uint16_t)(x.to + 1), .plain = 1 };
	}
	*s = &place;
	return NULL;
}
/* The code was left, and not at the end of the slice, or it did not know that.  left: cycles.  1: here it is over */
static FAR int is_over(const site_t *s, const uint32_t *back, int32_t left)
{
	jumped = s->why == SLOWLY_BEHIND;
	if (s->why == AGAIN) {
		if (left <= early() && stop_here())
			return 1;
		if ((uintptr_t)back > 1 && inside(fx.at) && !x.strange && s >= sites && s < sites + SITES)
			way_in(&sites[s - sites], (uint32_t *)(uintptr_t)(back - 2));
		return 0;
	}
	/* where bytes are paid for it was asked before */
	return left <= early() && (jumped || (!fx.paid && stop_here()));
}
/* It is not as it usually is.  Where does the code begin?  NULL: the next instruction is for one() */
static FAR const void *begins_at(const void *code, int32_t t)
{
	const void *to = (const void *)(uintptr_t)fx_go_to;

	x.resume = NULL;
	if (!code || t >= -1) {				/* now the slice may end anywhere where a jump goes to */
		if (code != to && between())
			return NULL;
		if (code != to)
			starts();
		x.resume = NULL;
		code = to;
	}
	/* it will stop anywhere, or soon; or this cannot be done here */
	if (t >= ANYWHERE / 8 || !x.able || (x.able != 1 && inside(fx.at))) {
		fx.pipe = there(fx.at);			/* starts() did not */
		return NULL;
	}
	return code;
}
/* Does as much as it can of so many cycles, and leaves the rest there.  1: the slice is over; 0: the next instruction is for one() */
static int fast(int32_t *cycles)
{
	fx_t *f = the_state();
	struct run *r = RUN_OF(f);
	const void *code;
	const uint32_t *back;
	const site_t *s = NULL;
	int32_t t, paid, end;

	if (r->key[0] != KEY_0(f) || r->key[1] != KEY_1(f) || r->cbr != f->cbr) {
		not_there();
		settings();
	}
	end = *cycles + 1;
	t = (f->paid << r->early) - end;
	code = r->resume;
	if (!code || t >= -1 || r->able != 1) {
		code = begins_at(code, t);
		if (!code)
			return 0;
	}
	r->resume = NULL;
	r->t = t - r->resume_took;
	r->e = t + f->paid;
	r->rom_at = f->rom_busy - end;
	r->ram_at = f->ram_busy - end;
	r->s = (uint32_t)f->sign << 31;
	r->z = !f->zero;
	r->c = f->carry;
	r->v = (uint32_t)f->over << 31;
	do {
		back = fx_enter(code, f);
		if ((uintptr_t)back > 1) {
			s = &r->sites[r->site_at[back - fx_made_code]];
			if (s->why < GO_ON)
				break;
		}
		code = elsewhere(back, &s);
	} while (code);

	t = r->t + s->took;
	paid = r->e - t;
	if (paid < 0)
		paid = 0;
	t -= paid << r->early;
	*cycles = -1 - t;
	f->rom_busy = later(r->rom_at - t, -LONG_AGO);
	f->ram_busy = later(r->ram_at - t, -LONG_AGO);
	f->sign = r->s >> 31;
	f->zero = !r->z;
	f->carry = (uint8_t)r->c;
	f->over = r->v >> 31;
	if (!s->plain)
		flags_back(s->f);
	memcpy(__builtin_assume_aligned(&f->from, 4), &s->pre, 4);
	f->at = s->at;
	f->r[15] = !s->dynamic ? s->to : s->dynamic == 1 ? (uint16_t)r->to : f->r[13];
	f->pipe = r->strange ? there(f->at) : r->program[f->at & r->program_mask];
	f->paid = (uint8_t)paid;
	if (s->why == ENDED) {
		f->paid = 0;
		f->ended = 1;
		return 1;
	}
	if (s->why == STOPPED) {
		r->resume = back - 2 * s->twice;
		r->resume_took = s->took;
		return 1;
	}
	return is_over(s, back, -1 - t);
}
#define FAST(cycles) fast(cycles)
