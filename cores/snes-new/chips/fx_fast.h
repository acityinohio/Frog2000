/* SPDX-License-Identifier: MIT
 *
 * chips/fx_fast.h: the fast version of the processor in fx.c, which includes it.  It leaves the same behind, to the last
 * bit and cycle; what is rare it does not know, and leaves to step().
 *
 * - The code in the cache, and what was done lately outside of it, is made ready once: for each byte there is a ready_t,
 *   which says what begins there.  WITH, FROM, TO and ALT are one thing with the instruction behind them.  What is not
 *   in the cache yet, or is unknown here, is SLOW.
 * - A cycle is as long as a ready_t: a byte from the cache takes a cycle, so the place in the code tells the time.
 *   pc - end is the time; at 0 the slice is over.
 */
typedef struct {
	const void *go;
	union {
		struct { uint8_t d, a, b, step; };	/* places of registers in fx.r; bytes to the next ready_t */
		struct { uint8_t d_, kind; int16_t v; };	/* for a jump, kind: what comes behind it */
	};
} ready_t;
enum { U = sizeof(ready_t) };
enum { NOP_BEHIND, SIMPLE_BEHIND, OTHER_BEHIND };

#define CODES(X) X(slow) X(nop) X(add) X(add14) X(adc) X(addi) X(sub) X(sub14) X(sbc) X(subi) X(cmp) X(and) X(bic) X(andi) \
	X(or) X(xor) X(merge) X(mult) X(umult) X(multi) X(umulti) X(fmult) X(lmult) X(inc) X(inc14) X(dec) X(move) X(move14) \
	X(moves) X(lsr) X(rol) X(asr) X(ror) X(swap) X(not) X(sex) X(lob) X(hib) X(stw) X(stb) X(sbk) X(ldw) X(ldb) X(lms) X(sms) \
	X(imm) X(imm14) X(getb) X(getbh) X(getbl) X(getbs) X(getc) X(color) X(plot) \
	X(bra) X(bge) X(blt) X(bne) X(beq) X(bpl) X(bmi) X(bcc) X(bcs) X(bvc) X(bvs) X(loop) X(jump) X(jmp) X(landed) X(line_end)
#define X(name) DO_##name,
enum { CODES(X) DO_MOST };
#undef X
static const void *const *go_to;	/* where each of them is done */

enum { MADE = 512 };
static struct made {
	uint32_t from;			/* the 16 bytes that begin so far into the ROM, + 1 */
	uint16_t cross;			/* a bit for each place whose instruction, or what is done behind it, ends in the next 16 */
	ready_t e[17], full[16];	/* e: these are SLOW; full: as if the next 16 were there, too */
} made[MADE];
static ready_t ready[512 + 1], landing[2];	/* for the cache; for the instruction behind a jump */
static uint8_t strange;			/* the cache has something in it that is not from the present bank of the ROM */

/* what begins at b, if n bytes are known */
static ready_t make(const uint8_t *b, unsigned n)
{
	const ready_t slow = { .go = go_to[DO_slow] };
	unsigned from = 0, to = 0, alt = 0, with = 0, k = 0, op, x, what = DO_slow;
	ready_t e = slow;

	for (;; k++) {
		if (k >= n)
			return slow;
		op = b[k];
		x = op & 15;
		if (op >> 4 == 1 && !with)
			to = x;
		else if (op >> 4 == 2) {
			from = to = x;
			with = 1;
		} else if (op >> 4 == 11 && !with)
			from = x;
		else if (op >= 0x3d && op <= 0x3f)
			alt |= op - 0x3c;
		else
			break;
	}
	e.d = (uint8_t)(to * 2);
	e.a = (uint8_t)(from * 2);
	e.b = (uint8_t)(x * 2);
	e.step = (uint8_t)((k + 1) * U);
	switch (op >> 4) {
	case 0:
		if (x >= 5) {
			if (k || n < 3)
				return slow;
			what = DO_bra + x - 5;
			e.v = (int8_t)b[1];
			k = 2;
			goto jump;
		}
		what = x == 1 ? DO_nop : x == 3 ? DO_lsr : x == 4 ? DO_rol : DO_slow;
		if (x == 1 && k)
			return slow;
		break;
	case 1:
		what = DO_move;
		e.d = e.b;
		break;
	case 3:
		if (x < 12)
			what = alt & 1 ? DO_stb : DO_stw;
		else if (!k) {
			what = DO_loop;
			k = 1;
			goto jump;
		}
		break;
	case 4:
		if (x < 12)
			what = alt & 1 ? DO_ldb : DO_ldw;
		else if (x == 12)
			what = alt & 1 ? DO_slow : DO_plot;
		else
			what = x == 13 ? DO_swap : x == 15 ? DO_not : alt & 1 ? DO_slow : DO_color;
		break;
	case 5:
		what = alt & 2 ? alt & 1 ? DO_slow : DO_addi : alt & 1 ? DO_adc : DO_add;
		break;
	case 6: what = alt == 0 ? DO_sub : alt == 1 ? DO_sbc : alt == 2 ? DO_subi : DO_cmp; break;
	case 7: what = !x ? DO_merge : alt == 0 ? DO_and : alt == 1 ? DO_bic : alt == 2 ? DO_andi : DO_slow; break;
	case 8: what = alt == 0 ? DO_mult : alt == 1 ? DO_umult : alt == 2 ? DO_multi : DO_umulti; break;
	case 9:
		if (!x)
			what = DO_sbk;
		else if (x == 5)
			what = DO_sex;
		else if (x == 6)
			what = alt & 1 ? DO_slow : DO_asr;
		else if (x == 7)
			what = DO_ror;
		else if (x == 14)
			what = DO_lob;
		else if (x == 15)
			what = alt & 1 ? DO_lmult : DO_fmult;
		else if (x >= 8 && !k) {
			what = DO_jmp;
			k = 1;
			goto jump;
		}
		if (x == 15 && to == 4)
			return slow;
		break;
	case 10:
		if (k + 2 > n)
			return slow;
		what = alt & 1 ? DO_lms : alt ? DO_sms : DO_imm;
		e.d = (uint8_t)(x * 2);
		e.v = alt ? b[k + 1] * 2 : (int8_t)b[k + 1];
		e.a = (uint8_t)((k + 2) * U);
		if (from | to | with)
			return slow;
		break;
	case 11: what = DO_moves; e.a = e.b; break;
	case 12: what = !x ? DO_hib : alt == 0 ? DO_or : alt == 1 ? DO_xor : DO_slow; break;
	case 13:
		if (x < 15) {
			what = k ? DO_slow : DO_inc;
			e.d = e.b;
		} else
			what = alt & 2 ? DO_slow : DO_getc;
		break;
	case 14:
		if (x < 15) {
			what = k ? DO_slow : DO_dec;
			e.d = e.b;
		} else
			what = alt == 0 ? DO_getb : alt == 1 ? DO_getbh : alt == 2 ? DO_getbl : DO_getbs;
		break;
	default:
		if (k + 3 > n || from | to | with)
			return slow;
		what = alt & 1 ? DO_lms : alt ? DO_sms : DO_imm;
		e.d = (uint8_t)(x * 2);
		e.v = (int16_t)(b[k + 1] | b[k + 2] << 8);
		e.a = (uint8_t)((k + 3) * U);
		if (what == DO_imm && x == 15) {
			what = DO_jump;
			k = 3;
			goto jump;
		}
	}
	/* R14 asks the ROM, and R15 jumps */
	if (e.d == 30 && what != DO_cmp && what != DO_nop && what != DO_color && what != DO_getc && what != DO_plot && what != DO_stw && what != DO_stb && what != DO_sbk)
		return slow;
	if (e.d == 28)
		switch (what) {
		case DO_add: what = DO_add14; break;
		case DO_sub: what = DO_sub14; break;
		case DO_inc: what = DO_inc14; break;
		case DO_move: what = DO_move14; break;
		case DO_imm: what = DO_imm14; break;
		case DO_sms: case DO_cmp: case DO_nop: case DO_color: case DO_getc: case DO_plot: case DO_stw: case DO_stb: case DO_sbk: break;
		default: return slow;
		}
	/* R15 is not kept up to date */
	if (what == DO_sms ? e.d == 30 : what != DO_lms && what != DO_imm && what != DO_imm14 && what != DO_inc && what != DO_inc14 && what != DO_dec) {
		if (from == 15 || (e.b == 30 && what != DO_addi && what != DO_subi && what != DO_andi && what != DO_multi && what != DO_umulti && op != 0x4f && op != 0x9f && op != 0xdf && op != 0xef))
			return slow;
	}
	e.go = go_to[what];
	return e;

jump:	/* behind it comes one byte that is done in any case */
	if (k >= n)
		return slow;
	x = b[k];
	e.go = go_to[what];
	if (x == 1)
		e.kind = NOP_BEHIND;
	else {
		ready_t next = make(b + k, 1);

		e.kind = next.go == go_to[DO_slow] || x == 0x3c ? OTHER_BEHIND : SIMPLE_BEHIND;
	}
	e.d_ = (uint8_t)((op & 15) * 2);
	return e;
}
static struct made *made_at(const uint8_t *p)
{
	uint32_t from = (uint32_t)(p - cart.rom) + 1;
	struct made *m = &made[(from >> 4) % MADE];

	if (m->from == from)
		return m;
	m->from = from;
	m->cross = 0;
	for (unsigned i = 0; i < 16; i++) {
		/* a bank of 32 KiB does not go on in the next one */
		m->e[i] = m->full[i] = make(p + i, 16 - i);
		if (m->e[i].go == go_to[DO_slow] && (from & 0x7ff0) != 0x7ff0) {
			m->full[i] = make(p + i, 32 - i);
			if (m->full[i].go != go_to[DO_slow])
				m->cross |= (uint16_t)(1u << i);
		}
	}
	m->e[16].go = go_to[DO_line_end];
	return m;
}
/* the instructions that end in the line behind this one */
static void cross(unsigned line, int there)
{
	const struct made *m = made_at(rom(fx.pbr, (uint16_t)(fx.cbr + ((line - (fx.cbr >> 4)) & 31) * 16)));

	for (unsigned c = m->cross, i = 0; c; c >>= 1, i++)
		if (c & 1)
			ready[(((line - (fx.cbr >> 4)) & 31) << 4) + i] = there ? m->full[i] : m->e[i];
}
/* a line of the cache was filled */
static void line_new(unsigned line)
{
	unsigned at = (line - (fx.cbr >> 4)) & 31;		/* fx.cbr is where ready[] begins */
	const uint8_t *p = rom(fx.pbr, (uint16_t)(fx.cbr + at * 16));

	if (strange || !p) {
		strange = 1;
		return;
	}
	memcpy(ready + at * 16, made_at(p)->e, 16 * U);
	if (at < 31 && fx.lines >> ((line + 1) & 31) & 1)
		cross(line, 1);
	if (at > 0 && fx.lines >> ((line - 1) & 31) & 1)
		cross((line - 1) & 31, 1);
}
static void lines_gone(void)
{
	for (unsigned l = 0; l < 32; l++)
		if (fx.lines >> ((l + (fx.cbr >> 4)) & 31) & 1)
			for (unsigned i = 0; i < 16; i++)
				ready[l * 16 + i].go = go_to[DO_slow];
	strange = 0;
}
/* the state is another one */
static void all_new(void)
{
	uint32_t lines = fx.lines;

	for (unsigned i = 0; i <= 512; i++)
		ready[i].go = go_to[i < 512 ? DO_slow : DO_line_end];
	strange = 0;
	for (fx.lines = 0; lines; lines &= lines - 1) {
		unsigned line = (unsigned)__builtin_ctz(lines), at = (line - (fx.cbr >> 4)) & 31;
		const uint8_t *p = rom(fx.pbr, (uint16_t)(fx.cbr + at * 16));

		fx.lines |= 1u << line;
		if (!p || memcmp(p, fx.cache + line * 16, 16))
			strange = 1;
		line_new(line);
	}
}

/* only the usual here? */
static int usual(void)
{
	return !strange && (fx.scmr & (RON | RAN)) == (RON | RAN) && (fx.pbr & 0x7f) < 0x60 && (fx.rombr & 0x7f) < 0x60 &&
	       ((fx.rombr & 0x7f) < 0x40 || !(cart.size & 0xffff));
}
/* behind a prefix or a jump, or with something paid for that is not used? */
static int between(void)
{
	return fx.from | fx.to | fx.alt | fx.with || fx.r[15] != (uint16_t)(fx.at + 1) || fx.pipe != there(fx.at) ||
	       (fx.paid && !(paid_here() && (fx.at & 15) == 16 - fx.paid));
}
/* step() until the fast version can go on; 1: the slice is over */
static __attribute__((noinline)) int slowly(int32_t cycles)
{
	do {
		step();
		if (fx.ended || (now >= cycles && stop_here()))
			return 1;
	} while (between() || !usual());
	return 0;
}

static uint8_t spread_low[16][4] __attribute__((aligned(4)));	/* a byte for each bit of a colour, in its lowest bit */
static uint32_t spread(unsigned c) { return *(const uint32_t *)(const void *)spread_low[c & 15]; }

#define R(x) (*(uint16_t *)(void *)((uint8_t *)fx.r + (x)))
#define NEXT goto *pc->go
#define ON_BY(n) do { pc += (n); NEXT; } while (0)
#define ON do { pc = (ready_t *)(void *)((uint8_t *)pc + pc->step); NEXT; } while (0)
/* "is" stays at the instruction, and pc goes behind it: for all that looks at the time */
#define BEHIND do { is = pc; pc = (ready_t *)(void *)((uint8_t *)pc + is->step); } while (0)
#define BEHIND_V do { is = pc; pc = (ready_t *)(void *)((uint8_t *)pc + is->kind); } while (0)
#define TIME ((uint8_t *)pc - end)
#define WAIT(until) do { intptr_t t_ = (until) - TIME; if (t_ > 0) end -= t_; } while (0)
/* flags: S is bit 15 or 17 of res, Z is on when the lower 16 bits are 0; V comes from the last sum */
#define SIGN (res & 0x28000)
#define ZERO (!(res & 0xffff))
#define OVER ((va ^ vr) & (vb ^ vr) & 0x8000)

static __attribute__((noinline)) void fast(int32_t cycles)
{
#define X(name) &&do_##name,
	static const void *const places[] = { CODES(X) };
#undef X
	ready_t *pc, *is, *base, *to = landing;
	uint8_t *end;			/* pc - end: time until the end of the slice, below 0 */
	uint32_t res, cy, va, vb, vr;
	intptr_t rom_at, ram_at, m;	/* when they are free; m: a byte from there */
	uint32_t bias, near;		/* the address of the code at base; how far ready[] can be used */
	const uint8_t *data;
	uint8_t *mem;
	uint32_t data_mask, mem_mask, a;
	uint32_t dither, solid, depth, shape;
	const void *back;

	if (cycles < 0) {
		go_to = places;
		return;
	}
	goto resume;

	/* ------------------------------------------------ in and out */

do_slow:
	a = bias + (uint32_t)(pc - base);
	fx.at = (uint16_t)a;
	fx.r[15] = (uint16_t)(a + 1);
	fx.pipe = code(fx.at);
	fx.paid = near ? 0 : (uint8_t)(16 - (a & 15));
	back = &&go_slowly;
	goto put;
go_slowly:
	if (slowly(cycles))
		return;
resume:
	res = fx.sign ? fx.zero ? 0x20000 : 0x8000 : !fx.zero;
	cy = fx.carry;
	va = vb = 0;
	vr = (uint32_t)fx.over << 15;
	m = (intptr_t)a_byte() * U;
	rom_at = ((intptr_t)rom_free - cycles) * U;
	ram_at = ((intptr_t)ram_free - cycles) * U;
	data = rom(fx.rombr, 0);
	data_mask = (fx.rombr & 0x7f) < 0x40 ? 0x7fff : 0xffff;
	mem = ram((uint32_t)fx.rambr << 16);
	mem_mask = RAM_MASK & 0xffff;
	depth = planes();
	dither = depth != 8 && fx.por & DITHER ? 1 : 0;
	solid = 256u * !!(fx.por & CLEAR) + (depth == 2 ? 3 : depth == 4 || fx.por & FREEZE ? 15 : 255);
	shape = fx.por & OBJ || (fx.scmr & HEIGHT) == HEIGHT ? 0 : fx.scmr & 0x20 ? 24 : fx.scmr & 4 ? 20 : 16;
	a = fx.at;
	pc = landing;
	end = (uint8_t *)pc - ((intptr_t)now - cycles) * U;
	if (!fx.paid)
		goto enter;
	goto uncached;

do_line_end:					/* the next 16 bytes outside of the cache */
	a = (uint16_t)(bias + (uint32_t)(pc - base));
enter:						/* the code goes on at a */
	near = 512 * U;
	base = ready;
	bias = fx.cbr;
	if ((uint16_t)(a - bias) >= 512) {
		if (!(a & 15) && TIME >= 0) {
			fx.at = (uint16_t)a;
			fx.r[15] = (uint16_t)(a + 1);
			fx.pipe = code(fx.at);
			fx.paid = 0;
			back = &&over;
			goto put;
		}
		WAIT(rom_at);
		end -= (intptr_t)(16 - (a & 15)) * (m - U);
uncached:
		near = 0;
		bias = a & 0xfff0;
		base = made_at(rom(fx.pbr, bias))->e;
	}
	to = base + (uint16_t)(a - bias);
	end += (uint8_t *)to - (uint8_t *)pc;
	pc = to;
	NEXT;
put:
	now = cycles + (int32_t)(TIME / U);
	rom_free = cycles + (int32_t)(rom_at / U);
	ram_free = cycles + (int32_t)(ram_at / U);
	fx.sign = SIGN != 0;
	fx.zero = ZERO;
	fx.carry = (uint8_t)cy;
	fx.over = OVER != 0;
	goto *back;
over:
	return;

	/* ------------------------------------------------ jumps */

#define BRANCH(name, yes) do_##name: if (yes) { to = pc + 2 + pc->v; a = 2; goto jump; } ON_BY(2);
	BRANCH(bra, 1)
	BRANCH(bge, !SIGN == !OVER)
	BRANCH(blt, !SIGN != !OVER)
	BRANCH(bne, !ZERO)
	BRANCH(beq, ZERO)
	BRANCH(bpl, !SIGN)
	BRANCH(bmi, SIGN)
	BRANCH(bcc, !cy)
	BRANCH(bcs, cy)
	BRANCH(bvc, !OVER)
	BRANCH(bvs, OVER)
do_jump:
	to = base + (uint16_t)((uint32_t)pc->v - bias);
	a = 3;
	goto jump;
do_jmp:
	to = base + (uint16_t)(R(pc->d_) - bias);
	a = 1;
	goto jump;
do_loop:
	res = fx.r[12] - 1u;
	fx.r[12] = (uint16_t)res;
	if (ZERO)
		ON_BY(1);
	to = base + (uint16_t)(fx.r[13] - bias);
	a = 1;
jump:						/* to "to"; the instruction has a bytes */
	if ((uintptr_t)to - (uintptr_t)ready >= near)
		goto far;
	if ((uint8_t *)(pc + a) >= end || pc->kind == OTHER_BEHIND)
		goto undone;
	pc += a;
	if (pc->go == &&do_nop) {
		end += (to - (pc + 1)) * U;
		pc = to;
		NEXT;
	}
	landing[1].v = 0;
land:						/* the instruction behind it first */
	landing[0] = *pc;
	end += (uint8_t *)landing - (uint8_t *)pc;
	pc = landing;
	NEXT;
far:						/* from outside of the cache, or to there */
	if (pc->kind == OTHER_BEHIND || TIME + (intptr_t)a * U - (near ? 0 : (15 - (pc - base) - (intptr_t)a) * (m - U)) >= 0)
		goto undone;
	if (!near)				/* what was paid for, and is not used */
		end += (15 - (pc - base) - (intptr_t)a) * (m - U);
	pc += a;
	landing[1].v = 1;
	goto land;
do_landed:
	if (pc->v) {
		a = (uint16_t)(bias + (uint32_t)(to - base));
		goto enter;
	}
	end += (uint8_t *)to - (uint8_t *)pc;
	pc = to;
	NEXT;
undone:						/* step() does it, or the slice is over behind it */
	if (pc->go == &&do_loop)
		fx.r[12]++;
	goto do_slow;

	/* ------------------------------------------------ numbers */

do_nop:
	ON_BY(1);
#define SUM(name, second, c) do_##name: va = R(pc->a); vb = second; res = vr = va + vb + (c); cy = res >> 16;
#define KEEP R(pc->d) = (uint16_t)res; ON;
	SUM(add, R(pc->b), 0) KEEP
	SUM(adc, R(pc->b), cy) KEEP
	SUM(addi, pc->b >> 1, 0) KEEP
	SUM(sub, R(pc->b) ^ 0xffffu, 1) KEEP
	SUM(sbc, R(pc->b) ^ 0xffffu, cy) KEEP
	SUM(subi, (pc->b >> 1) ^ 0xffffu, 1) KEEP
	SUM(cmp, R(pc->b) ^ 0xffffu, 1) ON;
#define ACT(name, value) do_##name: res = value; KEEP
	ACT(and, R(pc->a) & R(pc->b))
	ACT(bic, R(pc->a) & (R(pc->b) ^ 0xffffu))
	ACT(andi, R(pc->a) & (uint32_t)pc->b >> 1)
	ACT(or, R(pc->a) | R(pc->b))
	ACT(xor, R(pc->a) ^ R(pc->b))
	ACT(not, R(pc->a) ^ 0xffffu)
	ACT(swap, (uint16_t)(R(pc->a) << 8 | R(pc->a) >> 8))
	ACT(sex, (uint16_t)(int8_t)R(pc->a))
do_lob:
	res = (uint32_t)(int8_t)R(pc->a);
	goto low;
do_hib:
	res = (uint32_t)((int16_t)R(pc->a) >> 8);
low:
	R(pc->d) = res & 255;
	ON;
do_asr:
	res = (uint32_t)(int16_t)R(pc->a);
	goto right;
do_ror:
	res = R(pc->a) | cy << 16;
	goto right;
do_lsr:
	res = R(pc->a);
right:
	cy = res & 1;
	res = (uint16_t)(res >> 1);
	KEEP
do_rol:
	res = (uint32_t)R(pc->a) << 1 | cy;
	cy = res >> 16;
	KEEP
do_inc:
	res = R(pc->d) + 1u;
	R(pc->d) = (uint16_t)res;
	ON_BY(1);
do_dec:
	res = R(pc->d) + 0xffffu;
	R(pc->d) = (uint16_t)res;
	ON_BY(1);
do_move:
	R(pc->d) = R(pc->a);
	ON;
do_moves:
	res = R(pc->a);
	va = vb = 0;
	vr = res << 8;
	KEEP
do_merge:
	res = (fx.r[7] & 0xff00u) | fx.r[8] >> 8;
	R(pc->d) = (uint16_t)res;
	va = vb = 0;
	vr = res & 0xc0c0 ? 0x8000 : 0;
	cy = (res & 0xe0e0) != 0;
	res = res & 0x8080 ? 0x20000 : !(res & 0xf0f0);
	ON;
do_mult:
	res = (uint16_t)((int8_t)R(pc->a) * (int8_t)R(pc->b));
	goto product;
do_umult:
	res = (R(pc->a) & 255u) * (R(pc->b) & 255u);
	goto product;
do_multi:
	res = (uint16_t)((int8_t)R(pc->a) * (pc->b >> 1));
	goto product;
do_umulti:
	res = (R(pc->a) & 255u) * (pc->b >> 1);
product:
	if (!(fx.cfgr & 0x20))
		end -= U;
	KEEP
do_lmult:
do_fmult:
	{
		int32_t p = (int16_t)R(pc->a) * (int16_t)fx.r[6];

		cy = (uint32_t)p >> 15 & 1;
		res = (uint32_t)p >> 16;
		if (pc->go == &&do_lmult)
			fx.r[4] = (uint16_t)p;
		end -= fx.cfgr & 0x20 ? 3 * U : 7 * U;
	}
	KEEP
do_imm:
	R(pc->d_) = (uint16_t)pc->v;
	pc = (ready_t *)(void *)((uint8_t *)pc + pc->kind);
	NEXT;

	/* ------------------------------------------------ RAM */

#define PLACE(a) mem[(a) & mem_mask]
#define PUT_WORD(v) do { uint32_t v_ = (v); PLACE(a) = (uint8_t)v_; PLACE(a ^ 1) = (uint8_t)(v_ >> 8); } while (0)
do_stw:
	BEHIND;
	a = R(is->b);
	goto word_out;
do_sbk:
	BEHIND;
	a = fx.last;
word_out:
	WAIT(ram_at);
	ram_at = TIME + 2 * m;
	fx.last = (uint16_t)a;
	PUT_WORD(R(is->a));
	NEXT;
do_sms:
	BEHIND_V;
	a = (uint16_t)is->v;
	WAIT(ram_at);
	ram_at = TIME + 2 * m;
	fx.last = (uint16_t)a;
	PUT_WORD(R(is->d_));
	NEXT;
do_stb:
	BEHIND;
	a = R(is->b);
	WAIT(ram_at);
	ram_at = TIME + m;
	fx.last = (uint16_t)a;
	PLACE(a) = (uint8_t)R(is->a);
	NEXT;
do_ldw:
	BEHIND;
	a = R(is->b);
	WAIT(ram_at);
	end -= 2 * m;
	fx.last = (uint16_t)a;
	R(is->d) = (uint16_t)(PLACE(a) | PLACE(a ^ 1) << 8);
	NEXT;
do_ldb:
	BEHIND;
	a = R(is->b);
	WAIT(ram_at);
	end -= m + U;
	fx.last = (uint16_t)a;
	R(is->d) = PLACE(a);
	NEXT;
do_lms:
	BEHIND_V;
	a = (uint16_t)is->v;
	WAIT(ram_at);
	end -= 2 * m + U;
	fx.last = (uint16_t)a;
	R(is->d_) = (uint16_t)(PLACE(a) | PLACE(a ^ 1) << 8);
	NEXT;

	/* ------------------------------------------------ ROM */

do_inc14:
	res = fx.r[14] + 1u;
	fx.r[14] = (uint16_t)res;
	pc += 1;
	goto ask;
	SUM(add14, R(pc->b), 0) goto keep14;
	SUM(sub14, R(pc->b) ^ 0xffffu, 1)
keep14:
	fx.r[14] = (uint16_t)res;
	BEHIND;
	goto ask;
do_move14:
	BEHIND;
	fx.r[14] = R(is->a);
	goto ask;
do_imm14:
	BEHIND_V;
	fx.r[14] = (uint16_t)is->v;
ask:
	fx.buffer = data[fx.r[14] & data_mask];
	rom_at = TIME + m;
	if (!near)
		end -= m;
	NEXT;
do_getb:
	BEHIND;
	WAIT(rom_at);
	R(is->d) = fx.buffer;
	NEXT;
do_getbh:
	BEHIND;
	WAIT(rom_at);
	R(is->d) = (uint16_t)(fx.buffer << 8 | (R(is->a) & 255));
	NEXT;
do_getbl:
	BEHIND;
	WAIT(rom_at);
	R(is->d) = (R(is->a) & 0xff00) | fx.buffer;
	NEXT;
do_getbs:
	BEHIND;
	WAIT(rom_at);
	R(is->d) = (uint16_t)(int8_t)fx.buffer;
	NEXT;

	/* ------------------------------------------------ dots */

do_getc:
	BEHIND;
	WAIT(rom_at);
	colour(fx.buffer);
	NEXT;
do_color:
	colour((uint8_t)R(pc->a));
	ON;
do_plot:
	{
		uint32_t x = fx.r[1], y = fx.r[2] & 255u, c = fx.colr;

		BEHIND;
		fx.r[1] = (uint16_t)(x + 1);
		x &= 255;
		if ((x ^ y) & dither)
			c >>= 4;
		if (!((c | 256) & solid))
			NEXT;
		if (fx.where != (y << 8 | x >> 3)) {
			back = &&other_row;
			if (fx.drawn)
				goto dots;
other_row:
			x = (uint16_t)(fx.r[1] - 1) & 255u;
			y = fx.r[2] & 255u;
			c = fx.colr;
			if ((x ^ y) & dither)
				c >>= 4;
			fx.where = (uint16_t)(y << 8 | x >> 3);
		}
		x = ~x & 7;
		fx.dots[0] = (fx.dots[0] & ~(0x01010101u << x)) | spread(depth == 2 ? c & 3 : c) << x;
		if (depth == 8)
			fx.dots[1] = (fx.dots[1] & ~(0x01010101u << x)) | spread(c >> 4) << x;
		fx.drawn |= (uint8_t)(1u << x);
		if (fx.drawn != 255)
			NEXT;
		back = &&next;
	}
dots:						/* dots_out() */
	{
		uint32_t x = fx.where & 31, y = fx.where >> 8, d = fx.drawn * 0x101u;
		uint32_t tile = shape ? x * shape + (y >> 3) : (y >> 7) << 9 | (x >> 4) << 8 | (y >> 3 & 15) << 4 | (x & 15);
		uint16_t *q = (uint16_t *)(void *)ram(fx.scbr * 1024u + tile * depth * 8 + (y & 7) * 2);

		WAIT(ram_at);
		ram_at = TIME + (intptr_t)depth * m * (d == 0xffff ? 1 : 2);
#define ROW(i, v) q[i] = (uint16_t)((q[i] & ~d) | ((v) & 0xffff))
		ROW(0, fx.dots[0]);
		if (depth > 2)
			ROW(8, fx.dots[0] >> 16);
		if (depth > 4) {
			ROW(16, fx.dots[1]);
			ROW(24, fx.dots[1] >> 16);
			fx.dots[1] = 0;
		}
		fx.dots[0] = 0;
		fx.drawn = 0;
	}
	goto *back;
next:
	NEXT;
}

static void fast_begin(void)
{
	for (unsigned c = 0; c < 16; c++)
		for (unsigned p = 0; p < 4; p++)
			spread_low[c][p] = c >> p & 1;
	memset(made, 0, sizeof(made));
	fast(-1);
	landing[1].go = go_to[DO_landed];
	all_new();
}
/* the slice; 0: only the simple version can do it */
static int fast_work(int32_t cycles)
{
	if (fx.ended || !usual())
		return 0;
	if (!(between() && slowly(cycles)))
		fast(cycles);
	return 1;
}
#define FAST(cycles) fast_work(cycles)
