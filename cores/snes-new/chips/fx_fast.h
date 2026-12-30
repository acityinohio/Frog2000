/* SPDX-License-Identifier: MIT
 *
 * chips/fx_fast.h: the fast version of the processor in fx.c, which includes it.  It leaves the same behind, to the last
 * bit and cycle; what is rare it does not know, and leaves to step().
 *
 * - 16 bytes of the ROM are made ready once and kept: for each byte there is a ready_t, which says what begins there.
 *   WITH, FROM, TO and ALT are one thing with the instruction behind them.
 * - A cycle is as long as a ready_t: a byte takes a cycle, so the place in the code tells the time.  pc - end is the
 *   time; at 0 the slice is over.  What takes longer moves "end".  From x.fill to pc is what is still to come from the
 *   memory, and paid for: where nothing of that is left, which is nearly always, x.fill is NULL.
 * - fx_mips.S does what is there often; it uses the same tables, and calls one() for the rest.
 */
#include <stdlib.h>
#include "fx_codes.h"

typedef struct {
	uint32_t go;			/* which DO_ it is; or where it is done in fx_mips.S */
	union {
		struct { uint8_t d, a, b, step; };	/* places of registers in fx.r; bytes to the next ready_t */
		struct { uint8_t d_, kind; int16_t v; };	/* with a number.  A jump: what comes behind it, and where to */
	};
} ready_t;
enum { U = sizeof(ready_t), LONGEST_ONE = 10 };
_Static_assert(sizeof(ready_t) == 8, "fx_mips.S counts on it");

#define X(name) DO_##name,
enum { CODES(X) DO_MOST };
#undef X
#ifdef FX_MIPS
extern const uint32_t fx_places[DO_MOST];
struct slice;
void fx_mips(struct slice *x, fx_t *state, int (*one)(unsigned what));
#define GO(what) fx_places[what]
#else
#define GO(what) (uint32_t)(what)
#endif

enum { BOTH = 64, MADE = 4096 };			/* Yoshi's Island makes 113 anew in a picture with 1024, and 2 with 4096 */
_Static_assert(MADE >= 0x10000 / 16, "code of one bank would push out other code of it, and x.line would still point there");
static struct made {			/* 1.5 MiB, only with such a cartridge */
	uint32_t from;			/* the 16 bytes that begin so far into the ROM, + 1 */
	uint8_t real[28];		/* for DO_then: what it is apart from R14 and R15 */
	ready_t e[17];			/* what needs the next 16 bytes is DO_cross; the last one is DO_line_end */
	ready_t full[16 + LONGEST_ONE + 1];	/* as if they were there; the last ones are DO_crossed */
} *made;
_Static_assert(sizeof(struct made) == 384 && offsetof(struct made, e) == 32 && offsetof(struct made, full) == 32 + 136, "fx_mips.S counts on it");
static uint32_t high_mask;		/* for addresses in a bank from 40h on; 0: the ROM is of a size that is not known here */

static struct bank { const uint8_t *data; uint32_t mask; } banks[128];	/* of the ROM; so many addresses in one are different ones */

/* the slice that is being done; fx_mips.S has most of it in registers, and knows this by its places */
static struct slice {
	ready_t *pc, *base;		/* base: the one for the first of the present 16 bytes, */
	uint8_t *end;
	uint32_t bias;			/* which has this address */
	uint32_t res, cy;		/* flags: S is bit 15 or 17 of res, Z is on when the lower 16 bits are 0; C is bit 0 */
	uint32_t va, vb, vr;		/* V is on when bit 15 of vr is another one than in va and vb */
	int32_t rom_at, ram_at, m;	/* times: when they are free; how long a byte from there takes */
	const uint8_t *data;		/* the bank for R14 */
	uint32_t data_mask;
	uint8_t *mem;			/* the bank in RAM */
	uint32_t mem_mask;
	ready_t *fill;			/* the bytes up to here are paid for as in pay(), like fx.paid; NULL: all are there */
	uint32_t to;			/* behind a jump: where to */
	uint32_t dither, solid;		/* for PLOT: what 303A and CMODE come to */
	const uint8_t *spread;		/* four bytes for each colour */
	uint32_t deep;			/* 256 colours */
	ready_t *line[32];		/* for the lines of the cache; NULL: not there, or not known here */
	ready_t landing[LONGEST_ONE + 1];	/* for the instruction behind a jump; the last ones are DO_landed */
	ready_t asked[LONGEST_ONE + 1];	/* for one that writes R14; the last ones are DO_asked */
	struct made *made;
	uint32_t program_from, program_mask;	/* the bank of the program, as in struct made */
	uint32_t depth, shape, screen;		/* for the rows of dots */
	uint8_t *ram;
	uint32_t ram_mask;
	const uint8_t *program;
	const uint32_t *places;			/* fx_places */
	ready_t *asker;				/* where pc was before asked[] */
	const struct bank *banks;
	uint32_t strange;			/* the cache has something in it that is not from the present bank of the ROM */
	uint32_t epoch;				/* the tags in both[] begin here, since the cache was emptied */
	struct { uint32_t key, tag; ready_t e; } both[BOTH];	/* what begins behind a jump and ends where it goes to */
	int32_t cycles;
} x;
#ifdef FX_MIPS
#define AT(type, name, place) _Static_assert(offsetof(type, name) == place, #name " is elsewhere in fx_codes.h");
AT(struct slice, pc, X_PC) AT(struct slice, base, X_BASE) AT(struct slice, end, X_END) AT(struct slice, bias, X_BIAS)
AT(struct slice, res, X_RES) AT(struct slice, cy, X_CY) AT(struct slice, va, X_VA) AT(struct slice, vb, X_VB) AT(struct slice, vr, X_VR)
AT(struct slice, rom_at, X_ROM_AT) AT(struct slice, ram_at, X_RAM_AT) AT(struct slice, m, X_M) AT(struct slice, data, X_DATA)
AT(struct slice, data_mask, X_DATA_MASK) AT(struct slice, mem, X_MEM) AT(struct slice, mem_mask, X_MEM_MASK) AT(struct slice, fill, X_FILL)
AT(struct slice, to, X_TO) AT(struct slice, dither, X_DITHER) AT(struct slice, solid, X_SOLID) AT(struct slice, spread, X_SPREAD)
AT(struct slice, deep, X_DEEP) AT(struct slice, line, X_LINE) AT(struct slice, landing, X_LANDING)
AT(struct slice, asked, X_ASKED) AT(struct slice, both, X_BOTH) AT(struct slice, made, X_MADE) AT(struct slice, program_from, X_PROGRAM_FROM)
AT(struct slice, program_mask, X_PROGRAM_MASK) AT(struct slice, depth, X_DEPTH) AT(struct slice, shape, X_SHAPE) AT(struct slice, screen, X_SCREEN)
AT(struct slice, ram, X_RAM) AT(struct slice, ram_mask, X_RAM_MASK) AT(struct slice, program, X_PROGRAM) AT(struct slice, places, X_PLACES)
AT(struct slice, asker, X_ASKER) AT(struct slice, banks, X_BANKS) AT(struct slice, strange, X_STRANGE) AT(struct slice, epoch, X_EPOCH) AT(fx_t, rombr, FX_ROMBR) AT(fx_t, lines, FX_LINES) AT(fx_t, cache, FX_CACHE)
AT(fx_t, r, 0) AT(fx_t, colr, FX_COLR) AT(fx_t, por, FX_POR) AT(fx_t, cfgr, FX_CFGR) AT(fx_t, buffer, FX_BUFFER) AT(fx_t, drawn, FX_DRAWN)
AT(fx_t, where, FX_WHERE) AT(fx_t, dots, FX_DOTS) AT(fx_t, last, FX_LAST) AT(fx_t, cbr, FX_CBR)
#endif

/* ---------------------------------------------------------------- making the code ready */

static unsigned made_what;		/* which DO_ make() has made, without R14 and R15 */

/* What begins at b, if n bytes are known.  i: how far b is from the beginning of the 16 */
static ready_t make(const uint8_t *b, unsigned n, unsigned i)
{
	const ready_t slow = { .go = GO(DO_slow) };
	ready_t e;
	const ready_t nop = { .go = GO(DO_nop) };	/* FROM and the like before something that does not care */
	unsigned from = 0, to = 0, alt = 0, with = 0, k = 0, op, x4, what = DO_slow, target, source;

	made_what = DO_slow;
	for (;; k++) {
		if (k >= n || k + 3 > LONGEST_ONE)
			return slow;
		op = b[k];
		x4 = op & 15;
		if (op >> 4 == 1 && !with)
			to = x4;
		else if (op >> 4 == 2) {
			from = to = x4;
			with = 1;
		} else if (op >> 4 == 11 && !with)
			from = x4;
		else if (op >= 0x3d && op <= 0x3f)
			alt |= op - 0x3c;
		else
			break;
	}
	target = to;				/* which register is written; 0 also for none */
	source = from == 15 || x4 == 15;	/* is R15 asked for? */
	e.d = (uint8_t)(to * 2);
	e.a = (uint8_t)(from * 2);
	e.b = (uint8_t)(x4 * 2);
	e.step = (uint8_t)((k + 1) * U);
	switch (op >> 4) {
	case 0:
		if (x4 >= 5) {
			if (n < k + 2)
				return slow;
			what = DO_bra + x4 - 5;
			e.v = (int16_t)(i + k + 2 + (unsigned)(int8_t)b[k + 1]);
			if (!k) {
				k = 2;
				goto jump;
			}
			e.d_ = (uint8_t)k;
			e.kind = (uint8_t)what;
			e.go = GO(made_what = DO_branch);
			return e;
		}
		if (x4 < 3 && k)
			goto nothing;
		if (x4 < 3)
			target = source = 0;
		what = x4 == 0 ? DO_stop : x4 == 1 ? DO_nop : x4 == 2 ? DO_cache : x4 == 3 ? DO_lsr : DO_rol;
		break;
	case 1:
		what = DO_move;
		target = x4;
		e.d = e.b;
		source = from == 15;
		if (target == 15 && k == 1 && !source) {
			what = DO_jmp15;
			x4 = from;
			k = 2;
			goto jump;
		}
		break;
	case 3:
		if (x4 < 12) {
			what = alt & 1 ? DO_stb : DO_stw;
			target = 0;
		} else if (!k) {
			what = DO_loop;
			k = 1;
			goto jump;
		} else
			goto nothing;
		break;
	case 4:
		if (x4 < 12)
			what = alt & 1 ? DO_ldb : DO_ldw;
		else {
			source = from == 15 && x4 != 12;
			what = x4 == 12 ? (alt & 1 ? DO_rpix : DO_plot) : x4 == 13 ? DO_swap : x4 == 15 ? DO_not : alt & 1 ? DO_cmode : DO_color;
			if (!(x4 & 1) && what != DO_rpix)
				target = 0;
		}
		break;
	case 5: what = DO_add + alt; break;
	case 6:
		what = DO_sub + alt;
		if (alt == 3)
			target = 0;
		break;
	case 7: what = !x4 ? DO_merge : DO_and + alt; break;
	case 8: what = DO_mult + alt; break;
	case 9:
		source = from == 15;
		if (!x4) {
			what = DO_sbk;
			target = 0;
		} else if (x4 < 5) {
			what = DO_link;
			e.a = (uint8_t)(k + 1 + x4);
			target = source = 0;
		} else if (x4 == 5)
			what = DO_sex;
		else if (x4 == 6)
			what = alt & 1 ? DO_div2 : DO_asr;
		else if (x4 == 7)
			what = DO_ror;
		else if (x4 == 14)
			what = DO_lob;
		else if (x4 == 15) {
			what = alt & 1 ? DO_lmult : DO_fmult;
			if (to == 4)
				return slow;
		} else {
			if (alt & 1)
				return slow;
			if (k > 1)
				goto nothing;
			what = k ? DO_jmp15 : DO_jmp;
			k++;
			goto jump;
		}
		break;
	case 10:
	case 15:
		if (k + (op < 0xf0 ? 2 : 3) > n)
			return slow;
		what = alt & 1 ? DO_lms : alt ? DO_sms : DO_imm;
		e.v = op >= 0xf0 ? (int16_t)(b[k + 1] | b[k + 2] << 8) : alt ? (int16_t)(b[k + 1] * 2) : (int8_t)b[k + 1];
		k += op < 0xf0 ? 2 : 3;
		if (op == 0xff && !alt && k == 3) {
			what = DO_jump;
			goto jump;
		}
		e.d_ = (uint8_t)(x4 * 2);
		e.kind = (uint8_t)(k * U);
		if (what == DO_sms && x4 == 15)
			return slow;
		target = what == DO_sms ? 0 : x4;
		source = 0;
		break;
	case 11: what = DO_moves; e.a = e.b; source = x4 == 15; break;
	case 12: what = !x4 ? DO_hib : DO_or + alt; break;
	default:
		if (x4 < 15) {
			if (k)
				goto nothing;
			what = op < 0xe0 ? DO_inc : DO_dec;
			e.d = e.b;
			target = x4;
			source = 0;
		} else if (op == 0xdf) {
			what = alt == 2 ? DO_ramb : alt == 3 ? DO_romb : DO_getc;
			target = 0;
			source = alt > 1 && from == 15;
		} else {
			what = DO_getb + alt;
			source = from == 15 && (alt == 1 || alt == 2);
		}
		break;
	}
	if (from != 15 && (what == DO_addi || what == DO_adci || what == DO_subi || what == DO_andi || what == DO_bici || what == DO_ori ||
			   what == DO_xori || what == DO_multi || what == DO_umulti))
		source = 0;			/* that is a number and not a register */
	made_what = what;
	if (target == 15)
		what = DO_then15;
	else if (target == 14)
		what = source ? DO_then14 : what == DO_inc ? DO_inc14 : what == DO_dec ? DO_dec14 : what == DO_move ? DO_move14 :
		       what == DO_imm ? DO_imm14 : DO_into14;
	else if (source)
		what = DO_then;
	e.go = GO(what);
	return e;

nothing:
	made_what = DO_nop;
	return nop;

jump:	/* of k bytes; behind them comes one that is done in any case */
	e.d_ = (uint8_t)(x4 * 2);
	e.go = GO(what);
	e.kind = BEYOND;
	if (k < n) {
		e.kind = OTHER_BEHIND;
		if (b[k] <= 2 && b[k])
			e.kind = b[k] == 1 ? NOP_BEHIND : CACHE_BEHIND;
		else if (make(b + k, 1, 0).go == GO(made_what) && made_what && made_what < DO_then)
			e.kind = i + k < 16 ? SIMPLE_BEHIND : SIMPLE_AWAY;
	}
	made_what = what;
	return e;
}
/* the instruction that make() has just made: can it be done elsewhere, too? */
static int anywhere(ready_t e)
{
	return made_what != DO_slow && made_what < DO_then && e.go != GO(DO_then) && e.go != GO(DO_then14) && e.go != GO(DO_into14) && e.go != GO(DO_then15);
}

/* STW (Rn), INC Rn, LOOP, INC Rn: this is how the games clear their picture, with 13,000 instructions in Star Fox */
static int is_clear(const uint8_t *p) { return p[0] > 0x30 && p[0] < 0x3c && p[1] == p[0] + 0xa0 && p[2] == 0x3c && p[3] == p[1]; }

static struct made *made_at(const uint8_t *p)
{
	uint32_t from = (uint32_t)(p - cart.rom) + 1;
	struct made *m = &made[(from >> 4 ^ from >> 16) % MADE];

	if (m->from == from)
		return m;
	m->from = from;
	for (unsigned i = 0; i < 16; i++) {
		int beyond;

		m->full[i] = m->e[i] = make(p + i, 16 - i, i);
		m->real[i] = (uint8_t)made_what;
		beyond = made_what >= DO_bra && m->e[i].kind == BEYOND;
		/* a bank of 32 KiB does not go on in the next one */
		if ((made_what == DO_slow || beyond) && (from & 0x7ff0) != 0x7ff0) {
			m->full[i] = make(p + i, 32 - i, i);
			m->real[i] = (uint8_t)made_what;
			if (made_what != DO_slow && !beyond) {
				m->e[i].go = GO(DO_cross);
				m->e[i].d = m->full[i].go == GO(DO_then15) || made_what >= DO_branch || made_what == DO_nop;	/* not in fx_mips.S */
			}
		}
	}
	for (unsigned i = 0; i < 13; i++)
		if (is_clear(p + i))
			m->e[i].go = m->full[i].go = GO(DO_clear);
	m->e[16].go = GO(DO_line_end);
	for (unsigned i = 16; i < 16 + LONGEST_ONE; i++)
		m->full[i].go = GO(DO_crossed);
	return m;
}
/* the one with this e */
static struct made *made_with(const ready_t *e) { return (struct made *)(void *)((uint8_t *)(uintptr_t)e - offsetof(struct made, e)); }

/* ---------------------------------------------------------------- the cache */

static void lines_gone(void)
{
	memset(x.line, 0, sizeof(x.line));
	x.epoch += 8;
	if (!x.epoch) {
		memset(x.both, 0, sizeof(x.both));
		x.epoch = 8;
	}
	x.strange = 0;
}
static void strange(void)
{
	lines_gone();
	x.strange = 1;
}
static void line_new(void)
{
	if ((fx.pbr & 0x7f) >= 0x60 && !x.strange)
		strange();
}
/* the state is another one */
static void all_new(void)
{
	lines_gone();
	for (unsigned line = 0; line < 32; line++)
		if (fx.lines >> line & 1) {
			const uint8_t *p = rom(fx.pbr, (uint16_t)(fx.cbr + ((line - (fx.cbr >> 4)) & 31) * 16));

			if (!p || memcmp(p, fx.cache + line * 16, 16))
				x.strange = 1;
		}
}
/* only the usual here? */
static int usual(void) { return (fx.scmr & (RON | RAN)) == (RON | RAN) && !in_ram() && high_mask; }

/* behind a prefix or a jump, or with a byte that is not there any more? */
static int between(void)
{
	return fx.from | fx.to | fx.alt | fx.with | fx.late || fx.r[15] != (uint16_t)(fx.at + 1) || fx.pipe != there(fx.at);
}
static int not_here(void) { return between() || !usual() || (x.strange && inside(fx.at)); }
/* step() until the fast version can go on; 1: the slice is over.  An eighth of the way to ANYWHERE it does not go on any
 * more: from the end of the slice on each DO_cross comes here but for those in the cache, and that takes less than the rest */
static int slowly(int32_t cycles)
{
	do {
		step();
		if (fx.ended || (now >= cycles && (stop_here() || now >= cycles + ANYWHERE)))
			return 1;
	} while (not_here() || now >= cycles + ANYWHERE / 8);
	return 0;
}

/* ---------------------------------------------------------------- between the state and x */

static uint8_t spread_low[2][16][4] __attribute__((aligned(4)));	/* a byte for each bit of a colour, in its lowest bit; for 4 colours */
static uint32_t spread(unsigned c) { return ((const uint32_t *)(const void *)x.spread)[c & 15]; }

#define TIME ((int32_t)((uint8_t *)x.pc - x.end))
#define MORE (x.m - U)					/* what a byte from outside of the cache takes more */
static int32_t left(void) { return x.fill > x.pc ? (int32_t)(x.fill - x.pc) : 0; }	/* so many bytes are still to come */
#define SO_FAR (TIME - left() * MORE)			/* so_far() */
#define WAIT(until) do { int32_t t_ = (until) - SO_FAR; if (t_ > 0) x.end -= t_; } while (0)
#define SIGN (x.res & 0x28000)
#define ZERO (!(x.res & 0xffff))
#define OVER ((x.va ^ x.vr) & (x.vb ^ x.vr) & 0x8000)
#define R(place) (*(uint16_t *)(void *)((uint8_t *)fx.r + (place)))

/* into the state: the instruction at a is next */
static void put(uint32_t a, unsigned paid)
{
	now = x.cycles + TIME / U;
	rom_free = x.cycles + x.rom_at / U;
	ram_free = x.cycles + x.ram_at / U;
	fx.sign = SIGN != 0;
	fx.zero = ZERO;
	fx.carry = (uint8_t)x.cy;
	fx.over = OVER != 0;
	fx.at = (uint16_t)a;
	fx.r[15] = (uint16_t)(a + 1);
	fx.pipe = x.strange ? there(fx.at) : code(fx.at);
	fx.paid = (uint8_t)paid;
}
static void pixels(void)
{
	x.depth = planes();
	x.deep = x.depth == 8;
	x.spread = spread_low[x.depth == 2][0];
	x.dither = x.depth != 8 && fx.por & DITHER ? 1 : 0;
	x.solid = 256u * !!(fx.por & CLEAR) + (x.depth == 2 ? 3 : x.depth == 4 || fx.por & FREEZE ? 15 : 255);
	x.shape = fx.por & OBJ || (fx.scmr & HEIGHT) == HEIGHT ? 0 : fx.scmr & 0x20 ? 24 : fx.scmr & 4 ? 20 : 16;
}
static void move_to(ready_t *to)		/* another place for the same time */
{
	x.end += (uint8_t *)to - (uint8_t *)x.pc;
	x.pc = to;
}
/* The line of the cache with address a has to be there, and x.line for it.  1: it had to be filled, and all of it is paid
 * for; x.fill is still to be set */
static int line_at(uint32_t a)
{
	unsigned line = a >> 4 & 31, n = (uint16_t)(a - fx.cbr) >> 4, last = (line - 1) & 31;
	int filled = !(fx.lines >> line & 1);
	struct made *m;

	if (filled) {
		WAIT(x.rom_at);
		x.rom_at = TIME;
		x.end -= 16 * MORE + (int32_t)(a & 15) * U;
		memcpy(fx.cache + line * 16, x.program + (a & 0xfff0 & x.program_mask), 16);
		fx.lines |= 1u << line;
	}
	if (x.line[line])
		return filled;
	m = made_at(x.program + (a & 0xfff0 & x.program_mask));
	x.line[line] = n < 31 && is_there((uint16_t)(a + 16)) ? m->full : m->e;
	if (n > 0 && x.line[last])
		x.line[last] = made_at(x.program + ((a - 16) & 0xfff0 & x.program_mask))->full;
	return filled;
}
/* the code goes on at a, in 16 bytes that are there or paid for */
static void go_to(uint32_t a, int paid)
{
	x.bias = a & 0xfff0;
	x.base = inside((uint16_t)a) ? x.line[a >> 4 & 31] : made_at(x.program + (x.bias & x.program_mask))->e;
	move_to(x.base + (a & 15));
	x.fill = paid ? x.base + 16 : NULL;
}
static void go_on(uint32_t a)			/* they are paid for, and not all have come */
{
	if (inside((uint16_t)a))
		line_at(a);			/* for x.line */
	go_to(a & 0xffff, 1);
}
static int resume(void);
/* the code goes on at a; 1: the slice is over */
static int enter(uint32_t a)
{
	a &= 0xffff;
	if (TIME >= 0 && (inside((uint16_t)a) ? !fx.lines : !(a & 15))) {
		put(a, 0);
		return 1;
	}
	if (!inside((uint16_t)a)) {
		WAIT(x.rom_at);
		x.rom_at = TIME;
		x.end -= (int32_t)(16 - (a & 15)) * MORE;
		go_to(a, 1);
	} else if (!x.strange)
		go_to(a, line_at(a));
	else {
		put(a, 0);
		return slowly(x.cycles) || resume();
	}
	return 0;
}
/* from the state */
static int resume(void)
{
	x.res = fx.sign ? fx.zero ? 0x20000 : 0x8000 : !fx.zero;
	x.cy = fx.carry;
	x.va = x.vb = 0;
	x.vr = (uint32_t)fx.over << 15;
	x.m = a_byte() * U;
	x.rom_at = (rom_free - x.cycles) * U;
	x.ram_at = (ram_free - x.cycles) * U;
	x.data = banks[fx.rombr & 0x7f].data;
	x.data_mask = banks[fx.rombr & 0x7f].mask;
	x.program = banks[fx.pbr & 0x7f].data;
	x.program_from = (uint32_t)(x.program - cart.rom) + 1;
	x.screen = fx.scbr * 1024u;
	x.ram = ram(0);
	x.ram_mask = RAM_MASK;
	x.program_mask = banks[fx.pbr & 0x7f].mask;
	x.mem = ram((uint32_t)fx.rambr << 16);
	x.mem_mask = RAM_MASK & 0xffff;
	pixels();
	x.pc = x.landing;
	x.end = (uint8_t *)x.pc - (now - x.cycles) * U;
	x.fill = NULL;
	if (!fx.paid)
		return enter(fx.at);
	go_on(fx.at);
	return 0;
}

/* ---------------------------------------------------------------- jumps and dots */

static void ask(void);
static int one(unsigned what);
static uint32_t here(void) { return x.bias + (uint32_t)(x.pc - x.base); }
/* step() does it */
static int slow(void)
{
	uint32_t a = here();

	put(a, (unsigned)left());
	return slowly(x.cycles) || resume();
}
static uint8_t program(uint32_t a) { return x.program[a & x.program_mask]; }
static unsigned into14;			/* x.landing[0] is this DO_, and then R14 is to be looked at; 0: nothing of that */
static int is_into14(ready_t e)
{
	into14 = e.go == GO(DO_into14) ? made_what : 0;
	return into14 != 0;
}
/* what is in x.landing is next, and R14 cannot wait until fx_mips.S has it */
static int land(void)
{
	unsigned what = into14;

	if (!what)
		return 0;
	into14 = 0;
	one(what);
	ask();
	return one(x.pc - x.landing == 1 ? DO_landed : DO_landed_more);
}
/* b has n bytes; more are in the cache from address a on.  1: x.landing has what they are */
static int put_together(uint8_t *b, unsigned n, uint32_t a, uint32_t key, unsigned tag)
{
	unsigned i = (key >> 16 ^ key) % BOTH;

	tag += x.epoch;
	if (x.both[i].key != key || x.both[i].tag != tag) {
		for (; n < LONGEST_ONE && is_there(a); a++)
			b[n++] = fx.cache[a & 511];
		x.both[i].tag = 0;
		x.landing[0] = x.both[i].e = make(b, n, 0);
		if (!anywhere(x.landing[0]))
			return is_into14(x.landing[0]);
		x.both[i].key = key;
		x.both[i].tag = tag;
	}
	x.landing[0] = x.both[i].e;
	return 1;
}
/* what is done behind a jump, if it is one byte */
static int one_byte(uint32_t a, ready_t *e)
{
	uint8_t b = program(a);

	*e = make(&b, 1, 0);
	return anywhere(*e);
}
/* The first byte is at a, and the rest where a jump goes to, which is not in the cache yet, or outside.  Gives how many
 * bytes there are; 0: not here */
static unsigned apart(uint32_t a, ready_t *e)
{
	uint8_t b[LONGEST_ONE] = { program(a) };
	unsigned n;

	for (unsigned i = 1; i < LONGEST_ONE; i++)
		b[i] = program(x.to + i - 1);
	*e = make(b, LONGEST_ONE, 0);
	if (!anywhere(*e) && !is_into14(*e))
		return 0;
	n = (made_what == DO_imm || made_what == DO_lms || made_what == DO_sms ? e->kind : e->step) / U;
	/* all of them in the same 16 bytes, and far from the end of the slice */
	if ((x.to & 15) + n - 1 <= 16 && TIME + 160 * U < 0 && !(x.strange && inside((uint16_t)x.to)))
		return n;
	into14 = 0;
	return 0;
}
/* The byte at pc, with address a, is the last one here, because it is behind a jump: its time, but for one cycle, and leave() */
static void last_here(uint32_t a)
{
	int in = inside((uint16_t)a);

	if (!left()) {
		x.fill = NULL;
		if (in && line_at(a))
			x.fill = x.pc + 16 - (a & 15);
		else if (!in) {
			WAIT(x.rom_at);
			x.rom_at = TIME;
			x.end -= MORE;
		}
	}
	if (x.fill)
		x.end += (left() - 1) * (in ? -U : MORE);
	x.fill = NULL;
}
/* the jump at pc is of n bytes, and goes to x.to */
static int jump(unsigned n)
{
	uint32_t a = (uint16_t)(here() + n);			/* of the byte behind it */
	unsigned kind = x.pc->kind, bytes = 0;
	int loop = x.pc->go == GO(DO_loop), near = inside((uint16_t)here()), beyond = kind == BEYOND;

	if (TIME + (int32_t)n * U >= 0)				/* the slice is over between them */
		return slow();
	x.to &= 0xffff;
	if (x.to == ((a + 1) & 0xffff)) {			/* it goes on as if there were no jump */
		if (loop)
			x.res = --fx.r[12];
		x.pc += n;
		return 0;
	}
	if (beyond) {
		if ((!near && inside((uint16_t)a)) || x.base[16].go != GO(DO_line_end))
			return slow();				/* it runs into the cache; or the end of a bank */
		if (inside((uint16_t)a))
			kind = made_with(x.base)->full[16 - n].kind;
	}
	if (kind == CACHE_BEHIND && x.strange && inside((uint16_t)x.to))
		return slow();					/* the byte there still comes from the old line */
	if (kind == OTHER_BEHIND || kind == BEYOND || kind == SIMPLE_AWAY) {
		uint8_t b[LONGEST_ONE] = { program(a) };

		if (!(near && kind != BEYOND && put_together(b, 1, x.to, a << 16 | x.to, 1)) && !one_byte(a, &x.landing[0])) {
			bytes = apart(a, &x.landing[0]);
			if (!bytes)
				return slow();
		}
	} else if (kind == SIMPLE_BEHIND)
		x.landing[0] = x.pc[n];
	/* from here on it will be done */
	if (loop)
		x.res = --fx.r[12];
	x.pc += n;
	if (x.fill || beyond)
		last_here(a);
	if (kind == NOP_BEHIND || kind == CACHE_BEHIND) {
		x.pc++;
		if (kind == CACHE_BEHIND && fx.cbr != (x.to & 0xfff0))
			cache_at((uint16_t)x.to);
		return enter(x.to);
	}
	move_to(x.landing);
	if (bytes > 1) {					/* its second one is the first one there */
		x.pc++;
		enter(x.to);
		if (x.fill)
			x.fill = x.landing + 17 - (x.to & 15);
		move_to(x.landing);
		x.end += U;
	}
	return land();
}

/* dots_out() */
static void row_out(void)
{
	uint32_t bx = fx.where & 31, y = fx.where >> 8, d = fx.drawn * 0x101u;
	uint32_t tile = x.shape ? bx * x.shape + (y >> 3) : (y >> 7) << 9 | (bx >> 4) << 8 | (y >> 3 & 15) << 4 | (bx & 15);
	uint16_t *q = (uint16_t *)(void *)ram(fx.scbr * 1024u + tile * x.depth * 8 + (y & 7) * 2);

	WAIT(x.ram_at);
	x.ram_at = SO_FAR + (int32_t)x.depth * x.m * (d == 0xffff ? 1 : 2);
#define ROW(i, v) q[i] = (uint16_t)((q[i] & ~d) | ((v) & 0xffff))
	ROW(0, fx.dots[0]);
	if (x.depth > 2)
		ROW(8, fx.dots[0] >> 16);
	if (x.depth > 4) {
		ROW(16, fx.dots[1]);
		ROW(24, fx.dots[1] >> 16);
		fx.dots[1] = 0;
	}
	fx.dots[0] = 0;
	fx.drawn = 0;
}

/* ---------------------------------------------------------------- one ready_t */

/* R14 was written */
static void ask(void)
{
	fx.buffer = x.data[fx.r[14] & x.data_mask];
	x.rom_at = SO_FAR + x.m;
	if (left())
		x.end -= x.m;
}
/* which DO_ would it be if it had nothing to do with R14 and R15? */
static unsigned real(void) { return made_with(x.base[16].go == GO(DO_line_end) ? x.base : x.base - 17)->real[x.pc - x.base]; }
static int holds(unsigned what)			/* the condition of a branch */
{
	switch (what) {
	case DO_bra: return 1;
	case DO_bge: return !SIGN == !OVER;
	case DO_blt: return !SIGN != !OVER;
	case DO_bne: return !ZERO;
	case DO_beq: return ZERO;
	case DO_bpl: return !SIGN;
	case DO_bmi: return SIGN != 0;
	case DO_bcc: return !x.cy;
	case DO_bcs: return x.cy != 0;
	case DO_bvc: return !OVER;
	default: return OVER != 0;
	}
}

/* So many rounds of is_clear() with this Rn as can be done until the time "over", but not the last ones: the RAM has to be
 * so slow that it takes more time than the instructions, and it always is.  first: when the first word can go there */
static uint32_t clear(unsigned n, int32_t first, int32_t over, int32_t round)
{
	uint32_t a = fx.r[n], v = fx.r[0], most = over - first > 0 ? (uint32_t)(over - first) / (uint32_t)round : 0;
	uint32_t mask = RAM_MASK & 0xffff;
	uint8_t *mem = ram((uint32_t)fx.rambr << 16);

	if (fx.r[12] < 3)				/* 0: that would be 65536 */
		return 0;
	most = most > fx.r[12] - 2u ? fx.r[12] - 2u : most;
	if (!most)
		return 0;
	for (uint32_t i = most; i; i--, a += 2) {
		mem[a & mask] = (uint8_t)v;
		mem[(a ^ 1) & mask] = (uint8_t)(v >> 8);
	}
	fx.r[n] = (uint16_t)a;
	fx.r[12] = (uint16_t)(fx.r[12] - most);
	return most;
}
/* the same for the simple version, when the chip has only the RAM */
static void ahead(int32_t cycles)
{
	const uint8_t *p = fx.cache + (fx.at & 511);
	int32_t first = later(now + 1, ram_free), round = 2 * a_byte();
	uint32_t n;

	if (between() || fx.paid || !is_there(fx.at) || fx.r[13] != fx.at || (fx.at & 15) > 12 || !is_clear(p))
		return;
	n = clear(p[0] & 15, first, cycles - 8, round);
	if (!n)
		return;
	ram_free = first + (int32_t)n * round;
	now = ram_free - round + 3;
	sign_zero(fx.r[p[0] & 15]);
}

#define BEHIND do { is = x.pc; x.pc = (ready_t *)(void *)((uint8_t *)x.pc + is->step); } while (0)
#define BEHIND_V do { is = x.pc; x.pc = (ready_t *)(void *)((uint8_t *)x.pc + is->kind); } while (0)
#define PLACE(a) x.mem[(a) & x.mem_mask]

/* 1: the slice is over */
static int one(unsigned what)
{
	const ready_t *is = x.pc;
	uint32_t a, i, v;

	switch (what) {

	/* ------------------------------------------------ from place to place */

	case DO_line_end:			/* the next 16 bytes */
		return enter(here());
	case DO_crossed:			/* the same, if they are not paid for */
		if (!left())
			return enter(here());
		go_on(here());
		return 0;
	case DO_landed_more:			/* what stood behind the jump is done, with what it needed, */
		if (left()) {
			go_on(x.to + (uint32_t)(x.pc - x.landing) - 1);
			return 0;
		}
		/* fall through */
	case DO_landed:				/* or without */
		return enter(x.to + (uint32_t)(x.pc - x.landing) - 1);
	case DO_enter:
		return enter(x.to);
	case DO_here:				/* what does the program want? */
		return one(real());
	case DO_row:
		row_out();
		return 0;
	case DO_cross:				/* the instruction ends in the next 16 bytes */
		{
			struct made *m = made_with(x.base);
			int near = inside((uint16_t)x.bias), next = inside((uint16_t)(x.bias + 16)), filled = 1;
			unsigned kind;

			i = (uint32_t)(x.pc - x.base);
			a = (uint16_t)(x.bias + 16);
			v = m->real[i];
			kind = m->full[i].kind;
			/* if the next 16 bytes are paid for here, nothing may leave the instruction to slow() any more */
			if (!(near && next && fx.lines >> (a >> 4 & 31) & 1 && !x.fill) &&
			    ((!near && next) || TIME + (int32_t)(16 - i) * U >= 0 || m->full[i].go == GO(DO_then15) || v == DO_nop || v == DO_branch ||
			     (v >= DO_bra && (kind == OTHER_BEHIND || (kind == CACHE_BEHIND && x.strange) || TIME + 128 * U >= 0))))
				return slow();
			x.pc += 16 - i;
			if (next)
				filled = line_at(a);
			else {
				WAIT(x.rom_at);
				x.rom_at = TIME;
				x.end -= 16 * MORE;
			}
			x.pc -= 16 - i;
			x.base = m->full;
			move_to(x.base + i);
			x.fill = filled ? x.base + 32 : NULL;
		}
		return 0;
	case DO_cache:
		a = (uint16_t)(here() + 1);
		x.pc++;
		if (fx.cbr == (a & 0xfff0))
			return 0;
		x.end += left() * MORE;
		x.fill = NULL;
		cache_at((uint16_t)a);
		return enter(a);
	case DO_stop:
		a = here() + 1;
		x.pc++;
		x.end += left() * MORE;
		put(a, 0);
		fx.ended = 1;
		return 1;
	case DO_link:
		fx.r[11] = (uint16_t)(here() + is->a);
		BEHIND;
		return 0;
	case DO_into14:				/* R14 is written */
		one(real());
		ask();
		return 0;
	case DO_then:				/* R15 is asked for or written, or both */
	case DO_then14:
	case DO_then15:
		v = real();
		a = (uint16_t)(here() + (v == DO_imm || v == DO_lms ? is->kind : is->step) / U);
		if (what == DO_then15 && (TIME + 320 * U >= 0 || !one_byte(a, &x.landing[0]) || (!inside((uint16_t)here()) && inside((uint16_t)a))))
			return slow();
		fx.r[15] = (uint16_t)a;
		one(v);
		if (what == DO_then14)
			ask();
		if (what == DO_then15) {
			x.to = fx.r[15];
			if (x.to == ((a + 1) & 0xffff))
				return 0;
			last_here(a);
			move_to(x.landing);
		}
		return 0;

	/* ------------------------------------------------ jumps */

	case DO_branch:				/* with something before it that is for the next instruction */
		{
			unsigned k = is->d_;
			int yes = holds(is->kind), near = inside((uint16_t)here());
			uint8_t b[2 * LONGEST_ONE];

			i = (uint16_t)(x.bias + (uint32_t)is->v);
			a = (uint16_t)here();
			v = (uint16_t)(a + k + 2);
			if ((near ? !is_there((uint16_t)v) : (a & 15) + k + 2 > 15) || (x.fill && (!yes || i == ((v + 1) & 0xffff))))
				return slow();
			if (yes && TIME + (int32_t)(k + 2) * U >= 0)
				return slow();
			for (unsigned j = 0; j < k; j++)
				b[j] = program(a + j);
			b[k] = program(v);
			if (yes ? !put_together(b, k + 1, i, a << 16 | i, 2) : !put_together(b, k, v, a << 16 | v, 3))
				return slow();
			if (x.landing[0].go == GO(DO_nop)) {		/* what comes does not care for it */
				if (!yes) {
					x.pc += k + 2;
					return 0;
				}
				if (!put_together(b + k, 1, i, a << 16 | i, 4))
					return slow();
				x.pc += k;
				k = 0;
			}
			x.to = (yes ? i : v + 1) - k;
			x.pc += k + 2;
			if (x.fill)
				last_here(v);
			x.pc -= k;				/* they are done again */
			move_to(x.landing);
		}
		return land();
	case DO_bra: case DO_bge: case DO_blt: case DO_bne: case DO_beq: case DO_bpl: case DO_bmi: case DO_bcc: case DO_bcs: case DO_bvc: case DO_bvs:
		x.to = x.bias + (uint32_t)is->v;
		if (holds(what))
			return jump(2);
		x.pc += 2;
		return 0;
	case DO_jump:
		x.to = (uint16_t)is->v;
		return jump(3);
	case DO_jmp:
	case DO_jmp15:
		x.to = R(is->d_);
		return jump(what == DO_jmp ? 1 : 2);
	case DO_loop:
		x.to = fx.r[13];
		if (fx.r[12] != 1)
			return jump(1);
		x.res = fx.r[12] = 0;
		x.pc++;
		return 0;

	/* ------------------------------------------------ numbers */

	case DO_nop:
		x.pc++;
		return 0;
#define SUM(name, second, c) case DO_##name: x.va = R(is->a); x.vb = second; x.res = x.vr = x.va + x.vb + (c); x.cy = x.res >> 16;
#define KEEP R(is->d) = (uint16_t)x.res; BEHIND; return 0;
	SUM(add, R(is->b), 0) KEEP
	SUM(adc, R(is->b), x.cy) KEEP
	SUM(addi, is->b >> 1, 0) KEEP
	SUM(adci, is->b >> 1, x.cy) KEEP
	SUM(sub, R(is->b) ^ 0xffffu, 1) KEEP
	SUM(sbc, R(is->b) ^ 0xffffu, x.cy) KEEP
	SUM(subi, (is->b >> 1) ^ 0xffffu, 1) KEEP
	SUM(cmp, R(is->b) ^ 0xffffu, 1) BEHIND; return 0;
#define ACT(name, value) case DO_##name: x.res = value; KEEP
	ACT(and, R(is->a) & R(is->b))
	ACT(bic, R(is->a) & (R(is->b) ^ 0xffffu))
	ACT(andi, R(is->a) & (uint32_t)(is->b >> 1))
	ACT(bici, R(is->a) & ~(uint32_t)(is->b >> 1))
	ACT(or, R(is->a) | R(is->b))
	ACT(xor, R(is->a) ^ R(is->b))
	ACT(ori, R(is->a) | (uint32_t)(is->b >> 1))
	ACT(xori, R(is->a) ^ (uint32_t)(is->b >> 1))
	ACT(not, R(is->a) ^ 0xffffu)
	ACT(swap, (uint16_t)(R(is->a) << 8 | R(is->a) >> 8))
	ACT(sex, (uint16_t)(int8_t)R(is->a))
	case DO_lob:
	case DO_hib:
		v = R(is->a);
		x.res = (uint32_t)(int8_t)(what == DO_lob ? v : v >> 8);
		R(is->d) = x.res & 255;
		BEHIND;
		return 0;
	case DO_lsr:
	case DO_asr:
	case DO_div2:
	case DO_ror:
		v = R(is->a);
		x.res = v >> 1 | (what == DO_ror ? x.cy << 15 : what == DO_lsr ? 0 : v & 0x8000);
		x.cy = v & 1;
		if (what == DO_div2 && v == 0xffff)
			x.res = 0;
		KEEP
	case DO_rol:
		x.res = (uint32_t)R(is->a) << 1 | x.cy;
		x.cy = x.res >> 16;
		KEEP
	case DO_inc:
	case DO_inc14:
	case DO_dec:
	case DO_dec14:
		x.res = R(is->d) + (what == DO_inc || what == DO_inc14 ? 1u : 0xffffu);
		R(is->d) = (uint16_t)x.res;
		x.pc++;
		if (what == DO_inc14 || what == DO_dec14)
			ask();
		return 0;
	case DO_move:
	case DO_move14:
		R(is->d) = R(is->a);
		BEHIND;
		if (what == DO_move14)
			ask();
		return 0;
	case DO_moves:
		x.res = R(is->a);
		x.va = x.vb = 0;
		x.vr = x.res << 8;
		KEEP
	case DO_merge:
		v = (fx.r[7] & 0xff00u) | fx.r[8] >> 8;
		R(is->d) = (uint16_t)v;
		x.va = x.vb = 0;
		x.vr = v & 0xc0c0 ? 0x8000 : 0;
		x.cy = (v & 0xe0e0) != 0;
		x.res = v & 0x8080 ? 0x20000 : !(v & 0xf0f0);
		BEHIND;
		return 0;
	case DO_mult:
	case DO_multi:
	case DO_umult:
	case DO_umulti:
		v = what == DO_mult || what == DO_umult ? R(is->b) : is->b >> 1u;
		x.res = (uint16_t)(what == DO_mult || what == DO_multi ? (uint32_t)((int8_t)R(is->a) * (int8_t)v) : (R(is->a) & 255u) * (v & 255));
		if (!(fx.cfgr & 0x20))
			x.end -= U;
		KEEP
	case DO_lmult:
	case DO_fmult:
		v = (uint32_t)((int16_t)R(is->a) * (int16_t)fx.r[6]);
		x.cy = v >> 15 & 1;
		x.res = v >> 16;
		if (what == DO_lmult)
			fx.r[4] = (uint16_t)v;
		x.end -= fx.cfgr & 0x20 ? 3 * U : 7 * U;
		KEEP
	case DO_imm:
	case DO_imm14:
		R(is->d_) = (uint16_t)is->v;
		BEHIND_V;
		if (what == DO_imm14)
			ask();
		return 0;

	/* ------------------------------------------------ RAM */

	case DO_clear:
		if (!x.fill && (uintptr_t)x.pc - (uintptr_t)x.base < 16 * U && fx.r[13] == here()) {
			int32_t first = later(TIME + U, x.ram_at);

			i = clear(is->b / 2, first, -8 * U, 2 * x.m);
			if (i) {
				x.ram_at = first + (int32_t)i * 2 * x.m;
				x.end = (uint8_t *)x.pc - (x.ram_at - 2 * x.m + 3 * U);
				x.res = R(is->b);
			}
		}
		what = DO_stw;
		/* fall through */
	case DO_stw:
	case DO_sbk:
	case DO_sms:
		a = what == DO_stw ? R(is->b) : what == DO_sbk ? fx.last : (uint16_t)is->v;
		v = R(what == DO_sms ? is->d_ : is->a);
		x.pc = (ready_t *)(void *)((uint8_t *)x.pc + (what == DO_sms ? is->kind : is->step));
		WAIT(x.ram_at);
		x.ram_at = SO_FAR + 2 * x.m;
		fx.last = (uint16_t)a;
		PLACE(a) = (uint8_t)v;
		PLACE(a ^ 1) = (uint8_t)(v >> 8);
		return 0;
	case DO_stb:
		a = R(is->b);
		BEHIND;
		WAIT(x.ram_at);
		x.ram_at = SO_FAR + x.m;
		fx.last = (uint16_t)a;
		PLACE(a) = (uint8_t)R(is->a);
		return 0;
	case DO_ldw:
		a = R(is->b);
		BEHIND;
		WAIT(x.ram_at);
		x.end -= 2 * x.m;
		x.ram_at = SO_FAR;
		fx.last = (uint16_t)a;
		R(is->d) = (uint16_t)(PLACE(a) | PLACE(a ^ 1) << 8);
		return 0;
	case DO_ldb:
		a = R(is->b);
		BEHIND;
		WAIT(x.ram_at);
		x.end -= x.m;
		x.ram_at = SO_FAR;
		x.end -= U;
		fx.last = (uint16_t)a;
		R(is->d) = PLACE(a);
		return 0;
	case DO_lms:
		a = (uint16_t)is->v;
		BEHIND_V;
		WAIT(x.ram_at);
		x.end -= 2 * x.m;
		x.ram_at = SO_FAR;
		x.end -= U;
		fx.last = (uint16_t)a;
		R(is->d_) = (uint16_t)(PLACE(a) | PLACE(a ^ 1) << 8);
		return 0;
	case DO_ramb:
		BEHIND;
		WAIT(x.ram_at);
		fx.rambr = R(is->a) & 1;
		x.mem = ram((uint32_t)fx.rambr << 16);
		return 0;

	/* ------------------------------------------------ ROM */

	case DO_getb:
	case DO_getbh:
	case DO_getbl:
	case DO_getbs:
		BEHIND;
		WAIT(x.rom_at);
		v = fx.buffer;
		R(is->d) = (uint16_t)(what == DO_getb ? v : what == DO_getbs ? (uint32_t)(int8_t)v :
				      what == DO_getbh ? v << 8 | (R(is->a) & 255) : (R(is->a) & 0xff00u) | v);
		return 0;
	case DO_getc:
		BEHIND;
		WAIT(x.rom_at);
		colour(fx.buffer);
		return 0;
	case DO_romb:
		BEHIND;
		WAIT(x.rom_at);
		fx.rombr = (uint8_t)R(is->a);
		x.data = banks[fx.rombr & 0x7f].data;
		x.data_mask = banks[fx.rombr & 0x7f].mask;
		return 0;

	/* ------------------------------------------------ dots */

	case DO_color:
		colour((uint8_t)R(is->a));
		BEHIND;
		return 0;
	case DO_cmode:
		BEHIND;
		if ((fx.por ^ R(is->a)) & OBJ && fx.drawn)
			row_out();
		fx.por = R(is->a) & 31;
		pixels();
		return 0;
	case DO_plot:
		{
			uint32_t at = fx.r[1] & 255u, y = fx.r[2] & 255u, c = fx.colr, where = y << 8 | at >> 3;

			BEHIND;
			fx.r[1]++;
			if ((at ^ y) & x.dither)
				c >>= 4;
			if (!((c | 256) & x.solid))
				return 0;
			if (fx.where != where) {
				if (fx.drawn)
					row_out();
				fx.where = (uint16_t)where;
			}
			at = ~at & 7;
			fx.dots[0] = (fx.dots[0] & ~(0x01010101u << at)) | spread(c) << at;
			if (x.depth == 8)
				fx.dots[1] = (fx.dots[1] & ~(0x01010101u << at)) | spread(c >> 4) << at;
			fx.drawn |= (uint8_t)(1u << at);
			if (fx.drawn == 255)
				row_out();
		}
		return 0;
	case DO_rpix:
		BEHIND;
		now = TIME / U;
		fx.paid = (uint8_t)left();
		ram_free = x.ram_at / U;
		x.res = dot();
		x.end -= now * U - TIME;
		x.ram_at = ram_free * U;
		R(is->d) = (uint16_t)x.res;
		return 0;
	default:
		return slow();
	}
}

/* ---------------------------------------------------------------- the slice */

static void fast_begin(void)
{
	for (unsigned c = 0; c < 16; c++)
		for (unsigned p = 0; p < 4; p++)
			spread_low[0][c][p] = c >> p & 1, spread_low[1][c][p] = p < 2 ? c >> p & 1 : 0;
	if (!made && (made = calloc(1, sizeof(*made) * MADE + 31)))
		made = (struct made *)(void *)(((uintptr_t)made + 31) & ~(uintptr_t)31);
	if (made)
		memset(made, 0, sizeof(*made) * MADE);
	high_mask = !made || (uintptr_t)cart.rom & 3 ? 0 : cart.size == 0x8000 ? 0x7fff : cart.size & 0xffff ? 0 : 0xffff;
	for (unsigned i = 1; i <= LONGEST_ONE; i++)
		x.landing[i].go = GO(i == 1 ? DO_landed : DO_landed_more), x.asked[i].go = GO(DO_asked);
	for (unsigned i = 0; i < 128; i++) {
		banks[i].data = i < 0x60 ? rom(i, 0) : (const uint8_t *)"";
		banks[i].mask = i < 0x40 ? 0x7fff : i < 0x60 ? high_mask : 0;
	}
	x.banks = banks;
	x.made = made;
#ifdef FX_MIPS
	x.places = fx_places;
#endif
	all_new();
}
/* 0: only the simple version can do it */
static int fast_work(int32_t cycles)
{
	if (fx.ended || (fx.scmr & (RON | RAN)) != (RON | RAN) || !high_mask)
		return 0;
	if (not_here() && slowly(cycles))
		return 1;
	x.cycles = cycles;
	if (!resume())
#ifdef FX_MIPS
		fx_mips(&x, &fx, one);
#else
		while (!one(x.pc->go))
			;
#endif
	return 1;
}
#define FAST(cycles) fast_work(cycles)
#define AHEAD(cycles) ahead(cycles)
