/* SPDX-License-Identifier: MIT
 *
 * chips/fx.c: the Super FX (GSU) of Star Fox and Yoshi's Island: its processor, its caches, its ports and its time.
 *
 * The simple version: one instruction after the other, easy to read, and the measure for a fast one.
 *
 * Time.  The chip runs beside the main processor.  Here it runs ahead of it, for FX_SLICE clocks and on to the next
 * place where it may stop (stop_here(); at most ANYWHERE cycles more), and then waits until the machine has come to the
 * same clock.  What it did in between nobody can see before: while it runs, the main processor has neither the ROM nor
 * the RAM, and what it can ask are the flags in 3030.  STOP counts at the very clock at which the chip has come to it.
 * Only a program that takes the chip a memory away in the middle of its work finds that it has done too much.  It does
 * not gain time by that, because it begins as much later again.  And Star Fox, which does it in each picture, does it
 * always in the same line: before that line the chip runs ahead for a line only, and on to such a place.  A job that is
 * given up with 3030 = 0 has also done up to so much of its work too much; nobody knows when it was given up in the
 * middle of what it writes.
 *
 * Sources: Fullsnes, "SNES Cart GSU-n" (all chapters); SnesLab, "Super FX" and its page for each instruction;
 * docs/snes-lessons.md; US patent 5,724,497, which describes the first chip (when the caches are filled and emptied).
 * No source of an emulator was read for it.  Where they do not agree or say nothing:
 * - BGE is 06 and BLT is 07, LJMP takes the bank from Rn, and the second byte of MOVES names the source (Fullsnes).
 * - The byte behind STOP is not done: R15 is behind it already when the chip is set going again through 3030.
 * - A byte from ROM or RAM takes 3 cycles at 10.7 MHz and 5 at 21.4 MHz, whoever asks for it.  An instruction takes one
 *   for each of its bytes from the cache, and what the tables say beyond that.  SnesLab's tables for code outside of the
 *   cache have a cycle more in MULT, FMULT, LMULT, LDB, LDW, LMS and LM (for code in the RAM two in LM, and three in LDB
 *   and LDW); Fullsnes calls those times badly documented.
 * - Code is done while its line of the cache is filled, as fast as the bytes come.  All 16 come: those in front of the place
 *   to which a jump goes before it goes on there, and the rest of the line before a jump away from it.  Only STOP and a
 *   CACHE that begins elsewhere end it.
 * - R14 written while the byte of the last one is on its way: the ROM is asked anew, and that takes the full time again.
 * - The dots that are collected go to the RAM together, and what reads the RAM after that already sees them.  Where they
 *   go is worked out then, with 3038 as it is then.
 * - R0 to R15, PBR and the cache cannot be written while the chip runs.  Read, they give what is in them.  The flags in
 *   3030 and 3031 are 0 as long as it runs: they are different after each instruction, so nobody can use them.  For the
 *   same reason they cannot be written then; only GO = 0 has an effect.
 * - Z after LMULT is about the upper 16 bits, as after FMULT; the patent says all 32.  DIV2 makes 0 of FFFF alone (Fullsnes,
 *   SnesLab); by the patent it does that of FFFE, too.
 * - A cartridge up to 1 MB says in 303B that it has the first chip, but everything else is as with the later one: the fast
 *   multiplication, the ports again and again, and where the RAM is for the main processor.
 * - The later chip (GSU2) can have more ROM and RAM for the main processor alone.  No game has it, and it is not here.
 */
#include <stddef.h>
#include <string.h>
#include "../chip.h"

#ifndef FX_SLICE
#define FX_SLICE (64 * 1364)		/* clocks: 64 lines */
#endif
#define FAR __attribute__((noinline))	/* rare, or large: not in the middle of what is done for every job */

typedef struct {
	uint16_t r[16];			/* R15: the address of the byte that is fetched next */
	uint16_t at;			/* the address of the byte before: the next instruction, */
	uint8_t pipe;			/* which is here already */
	uint8_t paid;			/* so many bytes are still to come from the memory, and paid for already: pay() */
	uint8_t from, to;		/* what FROM, TO and WITH have chosen; 0 without them */
	uint8_t alt, with;		/* 1: ALT1, 2: ALT2; the flag B */
	uint8_t zero, carry, sign, over;	/* flags, 0 or 1 */
	uint8_t go, irq;		/* 3030.5, 3031.7 */
	uint8_t pbr, rombr, rambr;	/* banks of the program, of the ROM buffer, of the RAM */
	uint8_t scbr, scmr, colr, por, cfgr, clsr;
	uint8_t latch;			/* the lower byte of a register that is being written */
	uint8_t buffer;			/* the byte from ROM that R14 has asked for */
	uint8_t drawn;			/* the dots that are not in the RAM yet: a bit for each, */
	uint16_t where;			/* their y and x / 8, */
	uint32_t dots[2];		/* and their colours: a byte for each bit of them, the lowest first */
	uint16_t last;			/* the last address in RAM, for SBK */
	uint16_t cbr;			/* where the code in the cache begins */
	uint32_t lines;			/* a bit for each 16 bytes that are in the cache */
	uint8_t cache[512];

	uint32_t clock;			/* so far the chip has come: it is ahead of sn.clock while it runs */
	int32_t rom_busy, ram_busy;	/* cycles of the chip until it is ready with the two memories; below 0: since then */
	uint8_t ended;			/* STOP was there, and nobody has seen it yet */
	uint8_t waiting;		/* for a memory that the main processor has */
	uint8_t late;			/* the byte in the pipe is one behind LJMP: from where nothing is asked for any more */
	uint32_t ahead;			/* clocks that it had worked in advance with a memory that was taken away then; or 0, */
	uint16_t taken;			/* and the line in which it was, + 1 */
} fx_t;
_Static_assert(sizeof(fx_t) <= CHIP_MOST && offsetof(snes_t, chip) % 4 == 0, "the state of the chip does not fit");

#define fx (*(fx_t *)(void *)sn.chip)
#define RAM_MASK (cart.sram_size - 1)
/* the same address, but the compiler keeps it, and does not put it together for each access */
static inline fx_t *the_state(void)
{
	fx_t *f = &fx;

	__asm__("" : "+r"(f));
	return f;
}

enum { DEPTH = 3, HEIGHT = 0x24, RAN = 8, RON = 16 };			/* 303A */
enum { CLEAR = 1, DITHER = 2, HIGH = 4, FREEZE = 8, OBJ = 16 };	/* CMODE */

/* ---------------------------------------------------------------- memory and time */

static void line_new(void), lines_gone(void);		/* for the fast version */

static int32_t now, rom_free, ram_free;		/* cycles since work() began */
static int jumped;				/* the last instruction has written R15 */

static int32_t later(int32_t a, int32_t b) { return a > b ? a : b; }
static int32_t a_byte(void) { return fx.clsr & 1 ? 5 : 3; }

/* Code from the ROM or the RAM is paid for up to the end of its 16 bytes at once.  Nobody can see the difference, but the
 * fast version has less to do.  So "now" is ahead by this; the two others are not */
static int32_t early(void) { return fx.paid * (a_byte() - 1); }
static int32_t so_far(void) { return now - early(); }
static void hold(int32_t until) { now += later(until - so_far(), 0); }		/* nothing goes on until then */

/* where a byte of the cartridge lies for both sides; NULL: no ROM */
static const uint8_t *rom(unsigned bank, unsigned a)
{
	uint32_t o;

	bank &= 0x7f;
	if (bank >= 0x60)
		return NULL;
	o = bank < 0x40 ? bank << 15 | (a & 0x7fff) : (bank & 31) << 16 | a;
	return cart_rom(o);
}
static uint8_t *ram(uint32_t a) { return sn.sram + (a & RAM_MASK); }

static uint8_t code(uint16_t a)
{
	const uint8_t *p = rom(fx.pbr, a);

	if (p)
		return *p;
	return (fx.pbr & 0x7e) == 0x70 ? *ram((fx.pbr & 1u) << 16 | a) : 0;
}
static int in_ram(void) { return (fx.pbr & 0x7f) >= 0x60; }		/* the program */
static int inside(uint16_t a) { return (uint16_t)(a - fx.cbr) < 512; }
static int is_there(uint16_t a) { return inside(a) && fx.lines >> (a >> 4 & 31) & 1; }

/* the time for the byte at fx.at */
static void pay(void)
{
	unsigned line = fx.at >> 4 & 31, place = fx.at & 15;

	if (!fx.late && !fx.paid && !is_there(fx.at)) {
		hold(in_ram() ? ram_free : rom_free);
		*(in_ram() ? &ram_free : &rom_free) = so_far();
		fx.paid = (uint8_t)(16 - place);
		now += early();
		if (inside(fx.at)) {
			now += (int32_t)place * a_byte();		/* what is in front of it in the line */
			for (unsigned k = 0; k < 16; k++)
				fx.cache[line << 4 | k] = code((uint16_t)((fx.at & 0xfff0) | k));
			fx.lines |= 1u << line;
			line_new();
		}
	}
	fx.paid -= fx.paid && !fx.late;
	fx.late = 0;
	now++;
}
static void give_back(void)			/* the rest will not come */
{
	now -= early();
	fx.paid = 0;
}
static void leave(void)				/* a jump away from the byte at fx.at, which was the last one here */
{
	if (inside(fx.at))
		now += fx.paid;			/* the rest comes all the same */
	else
		now -= early();
	fx.paid = 0;
}
static uint8_t there(uint16_t a) { return is_there(a) ? fx.cache[a & 511] : code(a); }
static void look_ahead(void)
{
	fx.at = fx.r[15];
	fx.pipe = there(fx.at);
}
static uint8_t fetch(void)
{
	uint8_t v = fx.pipe;

	pay();
	if (fx.r[15] != (uint16_t)(fx.at + 1))		/* it goes on elsewhere */
		leave();
	look_ahead();
	return v;
}

/* R14 was written: the byte is on its way */
static void ask_rom(void)
{
	const uint8_t *p = rom(fx.rombr, fx.r[14]);

	fx.buffer = p ? *p : 0;
	rom_free = so_far() + a_byte();
	if (fx.paid && !in_ram())		/* the next byte of the program has to wait for the ROM */
		hold(rom_free);
}
static uint8_t from_rom(void)
{
	hold(rom_free);
	return fx.buffer;
}
/* something goes to the RAM, while the program goes on, if it is not in the RAM, too */
static void to_ram(int32_t cycles)
{
	hold(ram_free);
	ram_free = so_far() + cycles;
	if (fx.paid && in_ram())
		hold(ram_free);
}

static uint16_t load(uint16_t a, int word)
{
	uint32_t bank = (uint32_t)fx.rambr << 16;

	hold(ram_free);
	now += a_byte() * (word ? 2 : 1);
	ram_free = so_far();
	fx.last = a;
	return (uint16_t)(*ram(bank | a) | (word ? *ram(bank | (a ^ 1u)) << 8 : 0));
}
static void store(uint16_t a, uint16_t v, int word)
{
	uint32_t bank = (uint32_t)fx.rambr << 16;

	to_ram(a_byte() * (word ? 2 : 1));
	fx.last = a;
	*ram(bank | a) = (uint8_t)v;
	if (word)
		*ram(bank | (a ^ 1u)) = (uint8_t)(v >> 8);
}

/* ---------------------------------------------------------------- dots */

static unsigned planes(void) { return (fx.scmr & DEPTH) == 0 ? 2 : (fx.scmr & DEPTH) == 3 ? 8 : 4; }

/* the first byte of the row of eight dots with this one in it */
static uint32_t row(unsigned x, unsigned y)
{
	unsigned h = fx.por & OBJ ? HEIGHT : fx.scmr & HEIGHT, tile;

	switch (h) {
	case 0: tile = (x >> 3) * 16 + (y >> 3); break;
	case 4: tile = (x >> 3) * 20 + (y >> 3); break;
	case 0x20: tile = (x >> 3) * 24 + (y >> 3); break;
	default: tile = (y >> 7) << 9 | (x >> 7) << 8 | (y >> 3 & 15) << 4 | (x >> 3 & 15); break;
	}
	return fx.scbr * 1024u + tile * planes() * 8 + (y & 7) * 2;
}
/* the depth may be another one: dots that are waiting lose the planes that are not there now */
static void depth_new(void)
{
	if (planes() < 8)
		fx.dots[1] = 0;
	if (planes() < 4)
		fx.dots[0] &= 0xffff;
}
static uint8_t *plane(uint32_t at, unsigned p) { return ram(at + (p >> 1) * 16 + (p & 1)); }

/* what was collected goes to the RAM; rows with gaps are read before */
static void dots_out(void)
{
	unsigned n = planes();
	uint32_t at = row((fx.where & 31) << 3, fx.where >> 8);

	if (!fx.drawn)
		return;
	to_ram((int32_t)n * a_byte() * (fx.drawn == 255 ? 1 : 2));
	for (unsigned p = 0; p < n; p++)
		*plane(at, p) = (uint8_t)((*plane(at, p) & ~fx.drawn) | (fx.dots[p >> 2] >> (p & 3) * 8 & 255));
	fx.drawn = 0;
	fx.dots[0] = fx.dots[1] = 0;
}
static void plot(void)
{
	unsigned x = fx.r[1] & 255, y = fx.r[2] & 255, n = planes(), c = fx.colr, bit = 0x80 >> (x & 7);

	fx.r[1]++;
	if (fx.por & DITHER && n != 8 && (x ^ y) & 1)
		c >>= 4;
	if (!(fx.por & CLEAR) && !(c & (n == 2 ? 3 : n == 4 || fx.por & FREEZE ? 15 : 255)))
		return;
	if (fx.where != (y << 8 | x >> 3))
		dots_out();
	fx.where = (uint16_t)(y << 8 | x >> 3);
	for (unsigned p = 0; p < n; p++) {
		uint32_t in = (uint32_t)bit << (p & 3) * 8;

		fx.dots[p >> 2] = (fx.dots[p >> 2] & ~in) | (c >> p & 1 ? in : 0);
	}
	fx.drawn |= (uint8_t)bit;
	if (fx.drawn == 255)
		dots_out();
}
static uint16_t dot(void)
{
	unsigned x = fx.r[1] & 255, y = fx.r[2] & 255, v = 0, n = planes();
	uint32_t at = row(x, y);

	dots_out();
	hold(ram_free);
	now += (int32_t)n * a_byte();
	ram_free = so_far();
	for (unsigned p = 0; p < n; p++)
		v |= (*plane(at, p) >> (7 - (x & 7)) & 1u) << p;
	return (uint16_t)v;
}
static void colour(uint8_t v)
{
	if (fx.por & HIGH)
		v = (uint8_t)((v & 0xf0) | v >> 4);
	fx.colr = fx.por & FREEZE ? (uint8_t)((fx.colr & 0xf0) | (v & 15)) : v;
}

/* ---------------------------------------------------------------- the processor */

static void cache_at(uint16_t a)	/* empty, and for the code from here on */
{
	lines_gone();
	fx.lines = 0;
	fx.cbr = a & 0xfff0;
}

static void set(unsigned n, uint16_t v)
{
	fx.r[n] = v;
	if (n == 14)
		ask_rom();
	else if (n == 15)
		jumped = 1;		/* one more is done before the jump */
}
static void sign_zero(uint16_t v)
{
	fx.sign = v >> 15;
	fx.zero = !v;
}
static void result(uint16_t v)
{
	sign_zero(v);
	set(fx.to, v);
}
static void sum(unsigned a, unsigned b, unsigned c, int keep)	/* a + b + c; a difference has b turned round */
{
	unsigned v = a + b + c;

	fx.carry = (uint8_t)(v >> 16);
	fx.over = (uint8_t)((~(a ^ b) & (a ^ v)) >> 15 & 1);
	if (keep)
		result((uint16_t)v);
	else
		sign_zero((uint16_t)v);
}
static uint8_t more(void)		/* the next byte of the instruction */
{
	fx.r[15]++;
	return fetch();
}
static uint16_t more2(void)
{
	uint16_t v = more();

	return (uint16_t)(v | more() << 8);
}
static int branch(unsigned op)
{
	switch (op) {
	case 0x05: return 1;
	case 0x06: return fx.sign == fx.over;
	case 0x07: return fx.sign != fx.over;
	case 0x08: return !fx.zero;
	case 0x09: return fx.zero;
	case 0x0a: return !fx.sign;
	case 0x0b: return fx.sign;
	case 0x0c: return !fx.carry;
	case 0x0d: return fx.carry;
	case 0x0e: return !fx.over;
	default: return fx.over;
	}
}

static void step(void)
{
	unsigned op = fetch(), n = op & 15, alt = fx.alt, prefix = 0;
	uint16_t s, v;
	int32_t p;

	jumped = 0;
	s = fx.r[fx.from];		/* R15 is the address of the next instruction, also here */
	switch (op >> 4) {
	case 0:
		if (n >= 5) {						/* BRA BGE BLT BNE BEQ BPL BMI BCC BCS BVC BVS */
			int8_t to = (int8_t)more();

			if (branch(op))
				set(15, (uint16_t)(fx.r[15] + to));
			prefix = 1;			/* the only instructions that leave them as they are */
		} else if (n == 0) {					/* STOP */
			fx.ended = 1;
			give_back();
		} else if (n == 2) {					/* CACHE */
			if (fx.cbr != (fx.r[15] & 0xfff0)) {
				give_back();
				cache_at(fx.r[15]);
			}
		} else if (n == 3) {					/* LSR */
			fx.carry = s & 1;
			result(s >> 1);
		} else if (n == 4) {					/* ROL */
			v = (uint16_t)(s << 1 | fx.carry);
			fx.carry = s >> 15;
			result(v);
		}
		break;
	case 1:
		if (fx.with)						/* MOVE */
			set(n, s);
		else {							/* TO */
			fx.to = (uint8_t)n;
			prefix = 1;
		}
		break;
	case 2:								/* WITH */
		fx.from = fx.to = (uint8_t)n;
		fx.with = 1;
		prefix = 1;
		break;
	case 3:
		if (n < 12)						/* STW STB */
			store(fx.r[n], s, !(alt & 1));
		else if (n == 12) {					/* LOOP */
			sign_zero(--fx.r[12]);
			if (!fx.zero)
				set(15, fx.r[13]);
		} else {						/* ALT1 ALT2 ALT3 */
			fx.alt |= (uint8_t)(n - 12);
			prefix = 1;
		}
		break;
	case 4:
		if (n < 12) {						/* LDW LDB */
			v = load(fx.r[n], !(alt & 1));
			now += alt & 1;
			set(fx.to, v);
		} else if (n == 12) {
			if (alt & 1)					/* RPIX */
				result(dot());
			else						/* PLOT */
				plot();
		} else if (n == 13)					/* SWAP */
			result((uint16_t)(s << 8 | s >> 8));
		else if (n == 15)					/* NOT */
			result((uint16_t)~s);
		else if (alt & 1) {					/* CMODE */
			if ((fx.por ^ s) & OBJ)
				dots_out();
			fx.por = s & 31;
		} else							/* COLOR */
			colour((uint8_t)s);
		break;
	case 5:								/* ADD ADC */
		sum(s, alt & 2 ? n : fx.r[n], alt & 1 ? fx.carry : 0, 1);
		break;
	case 6:								/* SUB SBC CMP */
		sum(s, (uint16_t)~(alt == 2 ? n : fx.r[n]), alt == 1 ? fx.carry : 1, alt != 3);
		break;
	case 7:
		if (n) {						/* AND BIC */
			v = alt & 2 ? (uint16_t)n : fx.r[n];
			result(alt & 1 ? s & (uint16_t)~v : s & v);
		} else {						/* MERGE */
			v = (uint16_t)((fx.r[7] & 0xff00) | fx.r[8] >> 8);
			set(fx.to, v);
			fx.sign = (v & 0x8080) != 0;
			fx.over = (v & 0xc0c0) != 0;
			fx.carry = (v & 0xe0e0) != 0;
			fx.zero = (v & 0xf0f0) != 0;
		}
		break;
	case 8:								/* MULT UMULT */
		v = alt & 2 ? (uint16_t)n : fx.r[n];
		if (!(fx.cfgr & 0x20))
			now++;
		result(alt & 1 ? (uint16_t)((s & 255) * (v & 255)) : (uint16_t)((int8_t)s * (int8_t)v));
		break;
	case 9:
		if (n == 0)						/* SBK */
			store(fx.last, s, 1);
		else if (n < 5)						/* LINK */
			fx.r[11] = (uint16_t)(fx.r[15] + n);
		else if (n == 5)					/* SEX */
			result((uint16_t)(int8_t)s);
		else if (n == 6) {					/* ASR DIV2 */
			fx.carry = s & 1;
			result(alt & 1 && s == 0xffff ? 0 : (uint16_t)((int16_t)s >> 1));
		} else if (n == 7) {					/* ROR */
			v = (uint16_t)(s >> 1 | fx.carry << 15);
			fx.carry = s & 1;
			result(v);
		} else if (n < 14) {					/* JMP LJMP */
			if (alt & 1) {
				pay();				/* the byte behind it is here already */
				now--;
				leave();
				fx.late = 1;
				fx.pbr = (uint8_t)fx.r[n];
				cache_at(s);
				set(15, s);
			} else
				set(15, fx.r[n]);
		} else if (n == 14) {					/* LOB */
			result(s & 255);
			fx.sign = s >> 7 & 1;
		} else {						/* FMULT LMULT */
			p = (int16_t)s * (int16_t)fx.r[6];
			now += fx.cfgr & 0x20 ? 3 : 7;
			fx.carry = p >> 15 & 1;
			v = (uint16_t)(p >> 16);
			sign_zero(v);
			if (alt & 1)
				fx.r[4] = (uint16_t)p;
			if (alt & 1 || fx.to != 4)
				set(fx.to, v);
		}
		break;
	case 10:
		if (alt & 1) {						/* LMS */
			v = load((uint16_t)(more() * 2), 1);
			now++;
			set(n, v);
		} else if (alt)						/* SMS */
			{ v = (uint16_t)(more() * 2); store(v, fx.r[n], 1); }
		else							/* IBT */
			set(n, (uint16_t)(int8_t)more());
		break;
	case 11:
		if (fx.with) {						/* MOVES */
			v = fx.r[n];
			sign_zero(v);
			fx.over = v >> 7 & 1;
			set(fx.to, v);
		} else {						/* FROM */
			fx.from = (uint8_t)n;
			prefix = 1;
		}
		break;
	case 12:
		if (n) {						/* OR XOR */
			v = alt & 2 ? (uint16_t)n : fx.r[n];
			result(alt & 1 ? s ^ v : s | v);
		} else {						/* HIB */
			result(s >> 8);
			fx.sign = s >> 15;
		}
		break;
	case 13:
		if (n < 15) {						/* INC */
			v = (uint16_t)(fx.r[n] + 1);
			sign_zero(v);
			set(n, v);
		} else if (alt == 2) {					/* RAMB */
			hold(ram_free);
			fx.rambr = s & 1;
		} else if (alt == 3) {					/* ROMB */
			hold(rom_free);
			fx.rombr = (uint8_t)s;
		} else							/* GETC */
			colour(from_rom());
		break;
	case 14:
		if (n < 15) {						/* DEC */
			v = (uint16_t)(fx.r[n] - 1);
			sign_zero(v);
			set(n, v);
			break;
		}
		v = from_rom();						/* GETB GETBH GETBL GETBS */
		set(fx.to, alt == 0 ? v : alt == 1 ? (uint16_t)(v << 8 | (s & 255)) : alt == 2 ? (uint16_t)((s & 0xff00) | v) : (uint16_t)(int8_t)v);
		break;
	default:
		v = more2();
		if (alt & 1) {						/* LM */
			v = load(v, 1);
			now++;
			set(n, v);
		} else if (alt)						/* SM */
			store(v, fx.r[n], 1);
		else							/* IWT */
			set(n, v);
		break;
	}
	if (!jumped)
		fx.r[15]++;
	if (!prefix)
		fx.from = fx.to = fx.alt = fx.with = 0;
}

/* Does the next instruction need a memory that belongs to the main processor now? */
static int blocked(void)
{
	unsigned op = fx.pipe, n = op & 15, need = 0;

	for (unsigned i = 0; i < 3; i++) {
		uint16_t a = i ? (uint16_t)(fx.r[15] + i - 1) : fx.at;

		if (i ? i < fx.paid || !is_there(a) : !fx.late && (fx.paid || !is_there(a)))
			need |= in_ram() ? RAN : RON;
		/* How many bytes come after the first one?  STOP asks for the next one, too (Fullsnes) */
		if (i + 1 >= (!op || (op >> 4 == 0 && n >= 5) || op >> 4 == 10 ? 2u : op >> 4 == 15 ? 3u : 1u))
			break;
	}
	if (op == 0xef || (op == 0xdf && fx.alt < 2))
		need |= RON;
	if (((op >> 4 == 3 || op >> 4 == 4) && n < 12) || op == 0x4c || op == 0x90 || ((op >> 4 == 10 || op >> 4 == 15) && fx.alt) ||
	    (op == 0x4e && fx.alt & 1 && fx.drawn && (fx.por ^ fx.r[fx.from]) & OBJ))
		need |= RAN;
	return (need & ~fx.scmr) != 0;
}

/* May the work be interrupted here?  Behind a jump, where the cache was emptied, or where 16 bytes begin that are not in it */
static int stop_here(void) { return jumped || (inside(fx.at) ? !fx.lines : !(fx.at & 15)); }
/* But a program in which this never comes, because it never jumps and always goes over the end of 16 bytes in the middle
 * of an instruction, stops anywhere after so many cycles more.  In the cache alone nothing lasts as long: 511 bytes without
 * a jump take 23,784 cycles at most (PLOT, RPIX and so on, with 256 colours and in new lines), and 24,437 with the 15 bytes
 * before the cache and a RAM that is still busy */
enum { ANYWHERE = 32768 };
enum { LONG_AGO = 1 << 20 };		/* so long is a memory free at most: no more is known of it */

#ifdef CPU_ASM
#define FX_MIPS
#endif
#ifdef FX_MIPS
#include "fx_mips.h"
#else
#define FAST(left) 0			/* 1: the slice is over; 0: the next instruction is for one() */
static void starts(void) { fx.pipe = there(fx.at); }
static void line_new(void) { }
static void lines_gone(void) { }
static void all_new(void) { }
static void fast_begin(void) { }
static void strange(void) { }
static void bank_new(unsigned v) { (void)v; }
#endif

/* One instruction.  *left: so many cycles there are; 1: the work may be interrupted now, and it has to be */
static FAR int one(int32_t *left)
{
	int over = 1;

	now = early();
	rom_free = fx.rom_busy;
	ram_free = fx.ram_busy;
	if ((fx.scmr & (RON | RAN)) != (RON | RAN) && blocked())
		fx.waiting = 1;
	else {
		step();
		over = now >= *left && (stop_here() || now >= *left + ANYWHERE);
	}
	now -= early();
	fx.rom_busy = later(rom_free - now, -LONG_AGO);
	fx.ram_busy = later(ram_free - now, -LONG_AGO);
	*left -= now;
	return over;
}
/* Runs for so many cycles, and gives how many it were */
static int32_t work(int32_t cycles)
{
	int32_t left = cycles;

	while (!fx.ended && !FAST(&left) && !one(&left))
		;
	return cycles - left;
}

/* ---------------------------------------------------------------- beside the main processor */

/* the memories that the main processor does not see now, as in 303A */
static unsigned closed(void) { return fx.go ? fx.scmr & (RON | RAN) : 0; }
static void go(unsigned run, uint8_t scmr)
{
	fx_t *f = the_state();
	unsigned was = f->go ? f->scmr & (RON | RAN) : 0, is = run ? scmr & (RON | RAN) : 0;

	f->go = (uint8_t)run;
	f->scmr = scmr;
	if (is != was)
		snes_map_view(is / RAN);
}
static void irq(void) { sn.chip_irq = fx.irq && !(fx.cfgr & 0x80); }

/* So many clocks may the chip run ahead from fx.clock on, if it had waited for a memory */
static FAR int32_t room(void)
{
	int32_t picture = (cart.pal ? 312 : 262) * 1364, there;

	/* the beginning of that line is so far away; or it was, and the memory is not taken yet */
	there = (fx.taken - 1 - sn.v) * 1364 - sn.h - (int32_t)(fx.clock - sn.clock);
	there = (there % picture + picture) % picture;
	return there < 1364 || there > picture - 4 * 1364 ? 1364 : there < FX_SLICE ? there : FX_SLICE;
}
static unsigned brisk;	/* the chip is 1 << brisk times as fast as in the original, see begin(): so many of its clocks are one of the machine */
/* ahead for another slice */
static void slice(void)
{
	fx_t *f = the_state();
	int slow = !(f->clsr & 1);

	f->clock += (((uint32_t)work((f->taken ? room() : FX_SLICE) << brisk >> slow) << slow) + (1u << brisk) - 1) >> brisk;
	f->ahead = 0;
	if (f->waiting)
		snes_chip_never();
	else
		snes_chip_at(f->clock);
}
static void start(void)
{
	fx_t *f = the_state();

	go(1, f->scmr);
	f->clock = sn.clock;
	f->waiting = f->paid = f->late = 0;
	f->rom_busy = f->ram_busy = 0;
	f->at = f->r[15]++;
	starts();
	slice();
}
/* The memories that it has used in what it has done in advance */
static unsigned used(void)
{
	int32_t ahead = fx.ahead ? (int32_t)fx.ahead : (int32_t)(fx.clock - sn.clock), a_cycle = fx.clsr & 1 ? 1 : 2;

	if (ahead <= 0)
		return 0;
	ahead <<= brisk;
	return (ahead + fx.rom_busy * a_cycle > 0 ? RON : 0) | (ahead + fx.ram_busy * a_cycle > 0 ? RAN : 0);
}
/* 303A has changed: the memories come and go */
static void give(uint8_t scmr)
{
	go(fx.go, scmr);
	depth_new();
	if (!fx.go)
		return;
	/* What it has done in advance with a memory that is gone now has to wait until that comes back.  If only the next
	 * instruction needs it, the chip waits from its own clock on */
	if (used() & ~scmr) {
		if (!fx.ahead) {
			fx.ahead = fx.clock - sn.clock;
			fx.taken = sn.v + 1;
			fx.clock = sn.clock;
		}
	} else {
		fx.clock += fx.ahead;
		fx.ahead = 0;
	}
	if (fx.waiting && !fx.late)
		fx.pipe = there(fx.at);			/* it may have been read before the program was there */
	fx.waiting = fx.ahead || (!fx.ended && blocked());
	if (fx.waiting)
		snes_chip_never();
	else
		snes_chip_at(fx.clock);
}
static int asks(void) { return !(fx.cfgr & 0x80); }	/* may STOP interrupt the main processor? */
/* the main processor has come to where the chip is */
static void run(uint32_t until)
{
	fx_t *f = the_state();

	if (!f->go)
		return;
	while (!f->waiting) {
		if ((int32_t)(until - f->clock) < 0)
			return;
		if (f->ended) {
			f->ended = 0;
			f->irq = 1;
			irq();
			go(0, f->scmr);
			return;
		}
		slice();
	}
	if ((int32_t)(until - f->clock) > 0)
		f->clock = until;		/* or it would seem to be in the future after 100 seconds */
}

/* ---------------------------------------------------------------- ports and memory map */

static int is_rom(uint32_t a) { return a & 0x400000 ? (a >> 16 & 0x7f) < 0x60 : (a & 0x8000) != 0; }

static uint8_t *place(uint32_t a, int write)
{
	unsigned bank = a >> 16, o = a & 0xffff;

	if (bank == 0x7e || bank == 0x7f || (!(bank & 0x40) && o < 0x6000))
		return AS_USUAL;
	bank &= 0x7f;
	if (is_rom(a))
		return write || closed() & RON ? NULL : (uint8_t *)(uintptr_t)rom(bank, o);
	if (closed() & RAN)
		return NULL;
	if (bank == 0x70 || bank == 0x71)
		return ram((bank & 1) << 16 | o);
	return bank < 0x40 ? ram(o & 0x1fff) : NULL;
}

/* the ports of the later chip, which are there again and again; -1: none, from 200h on: the cache */
static int port(uint32_t a)
{
	unsigned o = a & 0xffff;

	if (a & 0x400000 || o < 0x3000 || o >= 0x3500)
		return -1;
	if (o >= 0x3100 && o < 0x3300)
		return (int)(0x200 + o - 0x3100);
	o &= 63;
	return (int)(o >= 32 && o < 48 ? o + 16 : o);
}
/* 3030 and 3031 */
static int status(unsigned high)
{
	int v;

	if (!high)
		return fx.go ? 0x20 : fx.zero << 1 | fx.carry << 2 | fx.sign << 3 | fx.over << 4;
	v = (fx.go ? 0 : fx.alt | fx.with << 4) | fx.irq << 7;
	if (fx.irq) {
		fx.irq = 0;
		irq();
	}
	return v;
}
static int read(uint32_t a)
{
	fx_t *f = the_state();
	int o;

	if (f->go) {
		/* the games ask for STOP all the time, and before the chip is there nobody has to run it for that */
		if ((a & 0x40fffe) == 0x3030 && !f->irq && (int32_t)(sn.clock - f->clock) < 0)
			return a & 1 ? 0 : 0x20;
		run(sn.clock);				/* STOP may be at this very clock */
	}
	o = port(a);
	if (o < 0) {
		/* STOP came in this cycle, and gave the memory back */
		const uint8_t *p = place(a & ~0x1fffu, 0);

		if (p && p != AS_USUAL)
			return p[a & 0x1fff];
		if (!is_rom(a) || !(closed() & RON))
			return -1;
		/* the chip has the ROM: here are the addresses of the interrupts, in the work RAM */
		return a & 1 ? 1 : (a & 15) == 4 ? 4 : (a & 15) == 10 ? 8 : (a & 15) == 14 ? 12 : 0;
	}
	if (o >= 0x200)
		return fx.cache[o - 0x200];
	if (o < 0x20)
		return f->r[o >> 1] >> (o & 1 ? 8 : 0) & 255;
	switch (o) {
	case 0x30:
	case 0x31: return status(o & 1);
	case 0x34: return fx.pbr;
	case 0x36: return fx.rombr;
	case 0x3b: return cart.size > 0x100000 ? 4 : 1;
	case 0x3c: return fx.rambr;
	case 0x3e: return fx.cbr & 255;
	case 0x3f: return fx.cbr >> 8;
	default: return 0;
	}
}
static void write(uint32_t a, uint8_t v)
{
	int o = port(a);

	if (fx.go)
		run(sn.clock);				/* as in read() */
	if (o < 0) {
		uint8_t *p = place(a & ~0x1fffu, 1);

		if (p && p != AS_USUAL)
			p[a & 0x1fff] = v;
		return;
	}
	if (fx.go && (o < 0x30 || o == 0x34 || o >= 0x200))
		return;
	if (o >= 0x200) {
		fx.cache[o -= 0x200] = v;
		if ((o & 15) == 15)
			fx.lines |= 1u << (o >> 4);
		strange();
		return;
	}
	if (o < 0x20) {
		if (!(o & 1)) {
			fx.latch = v;
			return;
		}
		now = rom_free = fx.paid = 0;
		set((unsigned)o >> 1, (uint16_t)(v << 8 | fx.latch));
		if (o == 0x1d)
			fx.rom_busy = rom_free;
		if (o == 0x1f)
			start();
		return;
	}
	switch (o) {
	case 0x30:
		if (fx.go && v & 0x20)
			break;
		fx.zero = v >> 1 & 1;
		fx.carry = v >> 2 & 1;
		fx.sign = v >> 3 & 1;
		fx.over = v >> 4 & 1;
		if (v & 0x20) {
			start();
			break;
		}
		fx.ended = fx.waiting = 0;		/* a job that was not over never will be */
		fx.ahead = 0;
		fx.from = fx.to = fx.alt = fx.with = 0;
		cache_at(0);
		go(0, fx.scmr);
		if (sn.chip_waits)
			snes_chip_never();
		break;
	case 0x33: break;				/* BRAMR: for a memory that no game has */
	case 0x34:
		bank_new(v);
		fx.pbr = v;
		break;
	case 0x37:
		fx.cfgr = v;
		irq();
		break;
	case 0x38: fx.scbr = v; break;
	case 0x39: fx.clsr = v; break;
	case 0x3a: give(v); break;
	}
}
/* Before a job the games write some of the registers.  While the chip rests it does not matter when that is, but for what
 * makes it go, and for the interrupt */
static int at_rest(uint32_t a, uint32_t v, unsigned n)
{
	fx_t *f = the_state();
	unsigned o = a & 0xffff, end = o + n;

	if (f->go || sn.chip_waits || end > 0x3040 || (o < 0x3020 && end > 0x301f) || (o <= 0x3037 && end > 0x3037) || (o == 0x3030 && v & 0x20))
		return 0;
	/* what comes for each job, as in write() */
	if (end <= 0x301c && n == 2 && !(o & 1)) {	/* R0 to R13 */
		f->latch = (uint8_t)v;
		f->r[(o & 31) >> 1] = (uint16_t)v;
		f->paid = 0;
	} else if (o == 0x3034 && n == 1) {
		bank_new(v);
		f->pbr = (uint8_t)v;
	} else if (o == 0x3038 && n == 1)
		f->scbr = (uint8_t)v;
	else if (o == 0x303a) {
		f->scmr = (uint8_t)v;
		depth_new();
	} else
		for (; n--; a++, v >>= 8)
			write(a, (uint8_t)v);
	return 1;
}
/* Is it this byte now?  And 3031 forgets the interrupt */
static FAR int stays(const chip_byte_t *it)
{
	int o = port(it->a);

	return o >= 0x30 && o < 0x200 && !(o == 0x31 && fx.irq) && read(it->a) == it->is;
}
/* Loops that wait for STOP: nothing changes until the chip goes on, or stops.  Slices are never done from here: at the end
 * of a picture the chip would be further than beside a processor that does not ask */
static uint32_t silent(const chip_byte_t *these, unsigned n, uint32_t clocks)
{
	const fx_t *f = the_state();
	int32_t until = (int32_t)(f->clock - sn.clock);
	int still = !f->go || f->waiting;

	if (!still && until <= 0)
		return 0;
	for (; n; n--, these++)
		if (still || (these->a & 0x40fffe) != 0x3030 || f->irq ? !stays(these) : these->is != (these->a & 1 ? 0 : 0x20))
			return 0;
	return still || until > (int32_t)clocks ? clocks : (uint32_t)until;
}

/* ---------------------------------------------------------------- the cartridge and states */

static int begin(void)
{
	const uint8_t *h = cart.header;

	/* the size of the RAM is in the longer header (Fullsnes); without one it is 32 KiB, but Star Fox 2 needs 64 */
	cart.sram_size = h[0x1a] == 0x33 && h[-3] > 2 && h[-3] < 8 ? 1024u << h[-3] : memcmp(h, "STAR FOX 2", 10) ? 0x8000 : 0x10000;
	/* Only Star Fox, called Starwing in Europe, is not as on a Super NES, and on purpose: its chip is eight times as fast.  In
	 * snes9x2005, the core before this one, the chip takes no time, and the owner of this project decided for that pace.  README.md has the numbers.
	 * The two spaces keep out Star Fox 2, which is another game (but an early version of it is called STAR FOX, too) */
	brisk = memcmp(h, "STAR FOX  ", 10) && memcmp(h, "STARWING  ", 10) && memcmp(h, "STAR WING ", 10) ? 0 : 3;
	fast_begin();
	return 1;
}
static void power(int reset)
{
	(void)reset;
	memset(&fx, 0, sizeof(fx));
	all_new();
}
static void loaded(void)
{
	/* no slice is as long as that: a state with nonsense in it, which would be worked off for minutes */
	if (fx.go && (uint32_t)(fx.clock - sn.clock) + (1u << 20) > 1u << 21)
		fx.clock = sn.clock;
	depth_new();
	all_new();
	jumped = 1;		/* or not: nobody knows */
}
static int fits(const void *state)
{
	const fx_t *s = state;

	return s->from < 16 && s->to < 16 && s->alt < 4 && s->with < 2 && s->zero < 2 && s->carry < 2 && s->sign < 2 && s->over < 2 &&
	       s->go < 2 && s->irq < 2 && s->ended < 2 && s->waiting < 2 && s->late < 2 && s->rambr < 2 && s->por < 32 &&
	       !(s->cbr & 15) && (!s->paid || s->paid == 16 - (s->at & 15)) && s->rom_busy >= -LONG_AGO && s->rom_busy < 100 &&
	       s->ram_busy >= -LONG_AGO && s->ram_busy < 100 && s->ahead < 1u << 20 && s->taken <= 313;
}

const chip_t chip_fx = {
	.name = "Super FX", .state = sizeof(fx_t), .begin = begin, .power = power, .read = read, .write = write, .run = run,
	.place = place, .at_rest = at_rest, .silent = silent, .firm = 1, .asks = asks, .fits = fits, .loaded = loaded,
};
