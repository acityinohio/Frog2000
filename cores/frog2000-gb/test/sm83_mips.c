/* SPDX-License-Identifier: MIT
 *
 * test/sm83_mips.c: the processor in assembly (sm83_mips.py) beside the one in C (cpu_run.c): cpu_run() of fast.h.
 *
 * Both get the same memory, pages and registers, and run the same programs.  The machine behind them is here:
 * fast_read(), fast_write() and fast_ime() write down address, value and L of each access, and answer by a sum of address
 * and time, so both get the same answers.  Now and then they do what the real ones may do: other pages (also where the
 * program is), other bytes in memory, another L.  Each time when cpu_run() comes back, all registers, L, all memory and
 * the list of accesses are compared.  One thing may be different: a byte of which fast_read() has said how long it
 * stays the same (fast.same) need not be asked for again in that time.
 *
 *   sm83_mips ROUNDS [SEED]   single: each operation byte and each behind CB, ROUNDS times, 1 to 6 instructions each
 *                             programs: 64 * ROUNDS times made-up programs: pieces of what games do, and bytes by
 *                             chance; and two loops each time that wait, or seem to
 *   sm83_mips speed NAME      only the one in assembly, for tools that count: some loops as games have them, in
 *                             "pictures" of 70224 clocks: copy, wait, delay, idle, text, sound, sprites
 *
 * With -DCOUNT it counts how often each label of the assembly was reached, and says which were not.
 * test/sm83_mips.sh builds and runs it.  No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../fast.h"
static int runs_here(uint16_t pc);
void simple_run(void);
#define cpu_run simple_run
#define fast_runs runs_here
#include "../cpu_run.c"
#undef cpu_run
#undef fast_runs

gb_t gb __attribute__((aligned(0x1000)));
fast_t fast __attribute__((aligned(16)));

enum { ROM = 0x20000, SRAM = 0x2000, MOST = 4096 };
static uint8_t rom[ROM + 0x1000] __attribute__((aligned(0x1000)));
static uint8_t odd[0x2000 + 0x1000] __attribute__((aligned(0x1000)));	/* work memory that lies at no round address */
#define ODD (odd + 0x34)

static uint64_t seed = 1;
static uint32_t rnd(void)
{
	seed = seed * 6364136223846793005u + 1442695040888963407u;
	return (uint32_t)(seed >> 33);
}
static uint32_t below(uint32_t n) { return rnd() % n; }
static int one_in(uint32_t n) { return !below(n); }
static uint32_t mix(uint32_t a, uint32_t b)
{
	uint32_t h = (a ^ 0x9e3779b9u) * 0x85ebca6bu;

	h = (h ^ h >> 15 ^ b) * 0xc2b2ae35u;
	h ^= h >> 13;
	h *= 0x27d4eb2fu;
	return h ^ h >> 16;
}

/* ---------------------------------------------------------------- the machine behind */

typedef struct { const uint8_t *rd[16]; uint8_t *wr[16]; const uint8_t *code[16], *edge[16]; } pages_t;
enum { MAPS = 8 };
static pages_t maps[MAPS];
static uint32_t salt;			/* of this program: what the machine answers */
static int wild;			/* it changes things, too.  2: as narrow() wants it */
static int64_t epoch;			/* the time is epoch - fast.left: it goes on, whatever becomes of L */

typedef struct { uint16_t a; uint8_t v, kind; int32_t left; uint32_t until; int32_t same; } access_t;
static access_t list[MOST];
static unsigned n_list;
static unsigned long accesses, said, maps_changed, lefts_changed, bytes_changed;

static void note(uint16_t a, uint8_t v, uint8_t kind, int32_t left)
{
	accesses++;
	/* the same as before, and that had said so?  Then it need not be done, and does not count */
	for (unsigned k = kind || n_list > MOST ? 0 : n_list; k-- && !list[k].kind && list[k].same != INT32_MAX; )
		if (list[k].a == a) {
			if (list[k].v == v && left >= list[k].same)
				return;
			break;
		}
	if (n_list < MOST)
		list[n_list] = (access_t){ a, v, kind, left, fast.until, kind ? 0 : fast.same };
	n_list++;
}
static void use(unsigned n)
{
	memcpy(fast.rd, maps[n].rd, sizeof(fast.rd));
	memcpy(fast.wr, maps[n].wr, sizeof(fast.wr));
	memcpy(fast.code, maps[n].code, sizeof(fast.code));
	memcpy(fast.edge, maps[n].edge, sizeof(fast.edge));
	fast.moved = 1;
}
static void happens(uint32_t h)
{
	const int32_t old = fast.left;

	if (!wild)
		return;
	if (wild == 2) {
		use(n_list == 1 ? h >> 8 & (MAPS - 1) : 0);
		if (n_list == 2)
			fast.left += h >> 9 & 15;
		epoch += fast.left - old;
		return;
	}
	if (h % 5 == 0) {
		use(h >> 8 & (MAPS - 1));
		maps_changed++;
	}
	if (h % 7 == 0) {
		fast.left = h >> 19 & 3 ? (int32_t)(h >> 9 & 1023) - 60 : (int32_t)(h >> 9 & 15) - 11;
		fast.until += (h >> 20 & 255) + 1;
		epoch += fast.left - old;
		lefts_changed++;
	}
	if (h % 11 == 0) {			/* a piece of memory is another now */
		for (unsigned i = 0; i < 64; i++)
			gb.wram[(h >> 4 & 0x3fff) + i] = (uint8_t)mix(h, i);
		bytes_changed++;
	}
	/* the page with the program has other bytes */
	if (h % 13 == 0) {
		for (unsigned i = 0; i < 16; i++)
			rom[(h >> 7 & 0x1fef) + i] = (uint8_t)(mix(h, i) & 0x3f);
		memset(fast.own, 0, sizeof(fast.own));
		bytes_changed++;
	}
}
uint8_t fast_read(uint16_t a)
{
	const int32_t left = fast.left;
	const uint32_t t = (uint32_t)(epoch - left);
	uint8_t v;

	if ((a & 3) == 1 || !wild) {		/* quiet: it stays for a while, as those of the picture chip */
		const unsigned s = 5 + (a >> 2 & 7);

		v = (uint8_t)mix(a * 65537u ^ salt, t >> s);
		if (a & 0x40)
			v &= 3;
		if (mix(a, salt) & 3) {		/* else it does not say so */
			fast.same = (int32_t)(epoch - (int64_t)(((uint32_t)(t >> s) + 1) << s)) + 1;
			said++;
		}
		note(a, v, 0, left);
		return v;
	}
	v = (uint8_t)mix(a * 65537u ^ salt, t);
	note(a, v, 0, left);
	happens(mix(v * 257u + a, t ^ salt));
	return v;
}
void fast_write(uint16_t a, uint8_t v)
{
	const int32_t left = fast.left;
	const uint32_t t = (uint32_t)(epoch - left);

	note(a, v, 1, left);
	happens(mix(v * 257u + a, t + salt));
}

void fast_ime(void)
{
	const int32_t left = fast.left;
	const int ei = gb.cpu.ei;

	note(0, (uint8_t)(gb.cpu.ime | ei << 1), 2, left);
	happens(mix(gb.cpu.ime * 257u + 5, (uint32_t)(epoch - left) - salt));
	gb.cpu.ime = 1;
	gb.cpu.ei = 0;
	if (ei && fast.left < 5)
		epoch += 5 - fast.left, fast.left = 5;
}

/* ---------------------------------------------------------------- both */

static uint8_t peek(uint16_t a)
{
	const fast_t *f = &fast;
	const uint8_t *p = f->code[a >> 12] ? f->code[a >> 12] : f->edge[a >> 12] ? f->edge[a >> 12] : f->rd[a >> 12];

	return p ? p[a] : a >= 0xff80 ? gb.high[a & 0xff] : 0;
}
/* The one in C looks at the page before each instruction.  The one in assembly goes over the end of a page in fast.code
 * without a look, as fast.h says; so what comes of that is not compared if another page follows */
static int over;
static int runs_here(uint16_t pc)
{
	const unsigned n = pc >> 12;

	if (over < 0 && fast.left < 200)
		printf("  %04x %02x af=%04x L=%d\n", pc, fast_runs(pc) ? peek(pc) : 0, gb.cpu.af, fast.left);
	if (fast.code[n] && (pc & 0xfff) > 0xffc && fast.code[(n + 1) & 15] != fast.code[n])
		over = 1;
	return fast_runs(pc);
}

typedef struct {
	uint8_t mem[0xc100];
	sm83_t cpu;
	uint8_t ie;
	fast_t fast;
	int64_t epoch;
	uint8_t rom[0x2000], odd[SRAM];
} all_t;
static all_t before, mine, its;
static access_t my_list[MOST];

static void keep(all_t *s)
{
	memcpy(s->mem, &gb, sizeof(s->mem));
	s->cpu = gb.cpu;
	s->fast = fast;
	s->epoch = epoch;
	memcpy(s->rom, rom, sizeof(s->rom));
	memcpy(s->odd, ODD, sizeof(s->odd));
}
static void restore(const all_t *s)
{
	memcpy(&gb, s->mem, sizeof(s->mem));
	gb.cpu = s->cpu;
	fast = s->fast;
	epoch = s->epoch;
	memcpy(rom, s->rom, sizeof(s->rom));
	memcpy(ODD, s->odd, sizeof(s->odd));
}
static void show(const char *who, const all_t *s)
{
	const sm83_t *c = &s->cpu;

	printf("  %s: af=%04x bc=%04x de=%04x hl=%04x sp=%04x pc=%04x ime=%d ei=%d halted=%d stopped=%d L=%d until=%u\n",
		who, c->af, c->bc, c->de, c->hl, c->sp, c->pc, c->ime, c->ei, c->halted, s->fast.stopped, s->fast.left,
		s->fast.until);
}
static unsigned long runs, clocks, overs;
static unsigned n_mine;
static int two_runs(void)		/* from before on, one after the other.  Are mine and its the same? */
{
	restore(&before);
	n_list = 0;
	cpu_run();
	keep(&mine);
	n_mine = n_list;
	memcpy(my_list, list, (n_mine < MOST ? n_mine : MOST) * sizeof(list[0]));
	restore(&before);
	n_list = 0;
	over = 0;
	simple_run();
	keep(&its);
	its.fast.same = mine.fast.same;
	its.fast.moved = mine.fast.moved;
	memcpy(its.fast.own, mine.fast.own, sizeof(its.fast.own));
	return n_mine == n_list && !memcmp(my_list, list, (n_mine < MOST ? n_mine : MOST) * sizeof(list[0])) &&
		!memcmp(&mine, &its, sizeof(mine));
}
static int differs(const char *what, unsigned number)
{
	unsigned i, n = n_list < MOST ? n_list : MOST;
	static unsigned shown;

	printf("WRONG: %s %u, run %lu\n", what, number, runs);
	show("before  ", &before);
	restore(&before);
	printf("  bytes at pc:");
	for (i = 0; i < 24; i++)
		printf(" %02x", peek((uint16_t)(before.cpu.pc + i)));
	printf("\n");
	show("assembly", &mine);
	show("C       ", &its);
	for (i = 0; i < sizeof(mine.mem); i++)
		if (mine.mem[i] != its.mem[i]) {
			printf("  memory %04x: %02x, should be %02x\n", i, mine.mem[i], its.mem[i]);
			break;
		}
	for (i = 0; i < n && !memcmp(&list[i], &my_list[i], sizeof(list[i])); i++)
		;
	printf("  access %u of %u, %u:", i, n_mine, n_list);
	if (i < n)
		printf(" %s %04x %02x at L %d, should be %s %04x %02x at L %d (until %u %u, same %d %d)",
			my_list[i].kind ? "write" : "read", my_list[i].a, my_list[i].v, my_list[i].left,
			list[i].kind ? "write" : "read", list[i].a, list[i].v, list[i].left,
			my_list[i].until, list[i].until, my_list[i].same, list[i].same);
	printf("\n");
	/* with how little is it wrong, too? */
	const int32_t all = before.fast.left;
	for (int32_t l = 1; l < all && l < 100000; l++) {
		before.epoch += l - before.fast.left;
		before.fast.left = l;
		if (!two_runs() && !over) {
			printf("  from L = %d on:\n", l);
			show("assembly", &mine);
			show("C       ", &its);
			for (i = n_mine > 6 ? n_mine - 6 : 0; i < n_mine && i < MOST; i++)
				printf("  %s %04x %02x at L %d\n", my_list[i].kind ? "write" : "read", my_list[i].a, my_list[i].v,
					my_list[i].left);
			restore(&before);
			over = -1;
			simple_run();		/* each instruction: runs_here() */
			break;
		}
		if (l == its.fast.left)
			show("the same", &its);
	}
	if (++shown == 5)
		exit(1);
	return 1;
}
/* one cpu_run() of each.  Goes on from where it has come */
static int both(const char *what, unsigned number)
{
	int same;

	runs++;
	keep(&before);
	same = two_runs();
	clocks += (unsigned long)((its.epoch - its.fast.left) - (before.epoch - before.fast.left));
	overs += over;
	if (!over && !same)
		return differs(what, number);
	memcpy(fast.own, mine.fast.own, sizeof(fast.own));	/* its notes go on from run to run */
	return 0;
}

/* ---------------------------------------------------------------- pages by chance, but as fast.h wants them */

/* where the pages can lie: ROM (8 pages in a row, several times), video memory, work memory, and odd */
static void make_maps(void)
{
	for (unsigned m = 0; m < MAPS; m++) {
		pages_t *p = &maps[m];

		memset(p, 0, sizeof(*p));
		for (unsigned n = 0; n < 15; n++) {
			const unsigned a = n << 12, bank = m + below(2);
			uint8_t *r = 0;
			int w = 0;

			if (n < 4)
				r = rom + a;
			else if (n < 8)
				r = rom + (bank % 7 + 1) * 0x4000 + (a - 0x4000);
			else if (n < 10)
				r = gb.vram + (bank & 1) * 0x2000 + (a & 0x1fff), w = 1;
			else if (n < 12)
				r = ODD + (a & 0x1fff), w = 1;
			else
				r = gb.wram + (a & 0x1000 ? (m & 7 ? m & 7 : 1) << 12 : 0), w = 1;
			if (n > 3 && n < 8 && n > 4 && p->rd[n - 1])
				r = (uint8_t *)(uintptr_t)p->rd[n - 1] + a;	/* a bank in one piece */
			if (one_in(n < 8 ? 12 : n < 12 ? 3 : 10))
				continue;
			p->rd[n] = r - a;
			p->wr[n] = w && !one_in(8) ? r - a : 0;
		}
		for (unsigned n = 0; n < 15; n++) {
			const uint8_t *r = p->rd[n];

			if (!r || one_in(20))
				continue;
			if (!((uintptr_t)r & 0xfff) && !one_in(r == p->rd[n + 1] ? 8 : 2))
				p->code[n] = r;
			else
				p->edge[n] = r;
		}
	}
}

/* an address where something happens: at the edges of pages, of FF80, of FFFF */
static uint16_t address(void)
{
	switch (below(8)) {
	case 0: return (uint16_t)(0xff80 + below(0x80));
	case 1: return (uint16_t)(0xff7c + below(8));
	case 2: return (uint16_t)(0xfffb + below(8));
	case 3: return (uint16_t)((below(16) << 12) - 4 + below(8));
	case 4: return (uint16_t)(0xff00 + below(0x80));
	case 5: return (uint16_t)(0xc000 + below(0x2000));
	case 6: return (uint16_t)((rnd() & 0xff80) + below(6) - 3);
	default: return (uint16_t)rnd();
	}
}
static uint16_t of_ram(void) { return (uint16_t)(0xc000 + below(0x1fe0)); }
static void registers(int calm)
{
	sm83_t *c = &gb.cpu;

	memset(c, 0, sizeof(*c));
	c->af = (uint16_t)(rnd() & 0xfff0);
	c->bc = calm ? of_ram() : address();
	c->de = calm ? of_ram() : address();
	c->hl = calm ? of_ram() : address();
	c->sp = calm ? (uint16_t)(one_in(2) ? 0xfffe - below(40) : of_ram()) : address();
	c->ime = rnd() & 1;
	if (one_in(3))
		c->a = (uint8_t)below(4);
	if (one_in(4))
		c->b = (uint8_t)below(4);
	if (one_in(4))
		c->c = (uint8_t)below(256);
}
static void random_memory(void)
{
	memset(fast.own, 0, sizeof(fast.own));
	static uint8_t pool[0x10000];
	static int there;

	if (!there)
		for (unsigned i = 0; i < sizeof(pool); i++)
			pool[i] = (uint8_t)rnd();
	there = 1;
	memcpy(gb.wram, pool + below(0x8000), 0x8000);
	memcpy(gb.vram, pool + below(0xc000), 0x4000);
	memcpy(gb.high, pool + below(0xff00), 0x100);
	memcpy(ODD, pool + below(0xe000), 0x2000);
	gb.high[0xff] = 0;
}
static void begin(int32_t left)
{
	salt = rnd();
	fast.left = left;
	fast.until = rnd();
	fast.stopped = 0;
	fast.same = 0;
	epoch = left + (rnd() & 0xffff);
	use(below(MAPS));
}

/* ---------------------------------------------------------------- single instructions */

/* puts bytes where the program reads them */
static void poke(uint16_t a, uint8_t v)
{
	const uint8_t *p = fast.code[a >> 12] ? fast.code[a >> 12] : fast.edge[a >> 12];

	if (p)
		((uint8_t *)(uintptr_t)p)[a] = v;
	else if (a >= 0xff80 && a != 0xffff)
		gb.high[a & 0xff] = v;
}
static uint16_t place(void)			/* of a program */
{
	uint16_t a;

	do {
		switch (below(6)) {
		case 0: a = (uint16_t)((below(16) << 12) - 6 + below(8)); break;
		case 1: a = (uint16_t)(0xff80 + below(0x80)); break;
		case 2: a = (uint16_t)(0xfff8 + below(6)); break;
		default: a = (uint16_t)rnd(); break;
		}
	} while (!fast_runs(a));
	return a;
}
static int single(unsigned op, int cb, unsigned rounds)
{
	int bad = 0;

	for (unsigned r = 0; r < rounds; r++) {
		if (!(r & 15)) {
			make_maps();
			random_memory();
		}
		wild = one_in(2);
		begin((int32_t)(one_in(3) ? 1 + below(4) : one_in(2) ? 4 * below(8) - 3 : below(60)));
		registers(one_in(3));
		gb.cpu.pc = place();
		poke(gb.cpu.pc, cb ? 0xcb : (uint8_t)op);
		poke((uint16_t)(gb.cpu.pc + 1), cb ? (uint8_t)op : one_in(3) ? (uint8_t)(0x7e + below(4)) : (uint8_t)rnd());
		poke((uint16_t)(gb.cpu.pc + 2), one_in(2) ? (uint8_t)(0xbf + below(0x41)) : (uint8_t)rnd());
		bad |= both(cb ? "single cb" : "single", op);
	}
	return bad;
}

/* ---------------------------------------------------------------- programs */

static uint8_t *to;			/* where the program grows */
static uint16_t base;
static void b1(unsigned a) { *to++ = (uint8_t)a; }
static void b2(unsigned a, unsigned b) { b1(a); b1(b); }
static void b3(unsigned a, unsigned n) { b1(a); b1(n); b1(n >> 8); }

/* one that changes registers and flags only, but for SP */
static void quiet_one(void)
{
	static const uint8_t ops[] = { 0x04, 0x05, 0x07, 0x09, 0x0c, 0x0d, 0x0f, 0x17, 0x19, 0x1f, 0x27, 0x29, 0x2f, 0x37, 0x39,
		0x3c, 0x3d, 0x3f, 0x00, 0x14, 0x15, 0x1c, 0x1d };

	switch (below(5)) {
	case 0: b1(ops[below(sizeof(ops))]); break;
	case 1: b2(0xcb, (rnd() & 0xf8) | (below(6) == 5 ? 7 : below(4))); break;
	case 2: b2(0xc6 + 8 * below(8), rnd()); break;
	case 3: b1(0x80 + (rnd() & 0x38) + (one_in(4) ? 7 : below(6))); break;
	default: b1(0x40 + 8 * below(4) + below(6)); break;
	}
}
static uint8_t *origin;
static unsigned here(const uint8_t *p) { return (unsigned)(base + (p - origin)); }
static void jump_back(const uint8_t *start, int nz)	/* JR or JP */
{
	const unsigned op = nz ? 0x20 : 0x20 + 8 * below(4);

	if (!one_in(6) && to - start < 120)
		b2(op, (unsigned)(start - to - 2));
	else
		b3(op - 0x20 + 0xc2, here(start));
}

static void piece(void)
{
	static const uint8_t flag[] = { 0xa7, 0xb7, 0xa6, 0xbe };
	const uint8_t *start;
	unsigned i, n;

	switch (below(26)) {
	case 0:						/* copy */
		b3(0x21, address()), b3(0x11, of_ram()), b2(0x06, 1 + below(40));
		start = to;
		b1(0x2a), b1(0x12), b1(0x13), b1(0x05), b2(0x20, (unsigned)(start - to - 2));
		break;
	case 1:						/* fill, up or down, with a pair as counter */
		b3(0x21, of_ram()), b3(0x01, 1 + below(80));
		start = to;
		b2(0x3e, rnd()), b1(one_in(2) ? 0x22 : 0x32), b1(0x0b), b1(0x78), b1(0xb1), b2(0x20, (unsigned)(start - to - 2));
		break;
	case 2:						/* waits for something in memory */
	case 3:
		b3(0x21, of_ram());
		start = to;
		switch (below(7)) {
		case 0: b2(0xf0, 0x80 + below(0x7f)), b1(flag[below(2)]); break;
		case 1: b3(0xfa, of_ram()), b1(flag[below(2)]); break;
		case 2: b2(0xcb, 0x46 | (rnd() & 0x38)); break;
		case 3: b1(0x7e), b2(0xe6, rnd()); break;
		case 4: b1(0x7e), b1(0x47), b1(0x0a), b1(0xb8); break;
		case 5: b2(0xf0, 0x80 + below(0x7f)), b2(0xfe, rnd()); break;
		default: b1(0x7e), b2(0xcb, rnd() & 0x7f), b1(0xa6); break;
		}
		jump_back(start, 0);
		break;
	case 4: case 5: case 6:				/* waits for something of the machine */
		if (one_in(3))
			b3(0x21, 0xff01 + 4 * below(31));
		if (one_in(3))
			b2(0x0e, 1 + 4 * below(31));
		start = to;
		switch (below(9)) {
		case 0: b2(0xcb, 0x46 | (rnd() & 0x38)); break;
		case 1: b1(0x7e); break;
		case 2: b1(0xf2); break;
		case 3: b3(0xfa, 0xff01 + 4 * below(31)); break;
		case 4: b1(0xbe); break;
		case 5: b1(0x46 + 8 * below(6)); break;
		default: b2(0xf0, 1 + 4 * below(31)); break;
		}
		for (n = below(4); n; n--)
			switch (below(7)) {
			case 0: b2(0xe6, one_in(2) ? 1u << below(8) : rnd()); break;
			case 1: b2(0xfe, rnd() & 3); break;
			case 2: b2(0xcb, 0x40 | (rnd() & 0x3f)); break;
			case 3: b1(0xa0 | (rnd() & 0x1f)); break;
			case 4: b1(0x3d - below(2)); break;
			case 5: b1(one_in(2) ? 0x8f : 0x88 | (rnd() & 0x17)); break;	/* ADC, SBC: the round before counts */
			default: quiet_one(); break;
			}
		if (one_in(3)) {			/* two, one behind the other, for the same byte, as games do for the mode */
			const uint8_t *all;

			n = 1 + 4 * below(31);
			b3(0x01, rnd() & 0x3ff);
			all = to;
			for (i = 2; i; i--) {
				start = to;
				b2(0xf0, n);
				if (one_in(2))
					b2(0xe6, 1u << below(8));
				else
					b1(0xa1);
				b2(one_in(2) ? 0x20 : 0x28, (unsigned)(start - to - 2));
			}
			b1(0x05), b2(0x20, (unsigned)(all - to - 2));
			break;
		}
		jump_back(start, 0);
		break;
	case 7:						/* only waits for the time */
		b2(0x3e + (one_in(2) ? 0 : one_in(2) ? -0x38 : -0x30), rnd());
		n = to[-2];
		start = to;
		b1(n - 1), b2(0x20, (unsigned)(start - to - 2));
		break;
	case 22:					/* the same with a pair; some have another order of the two halves */
		i = below(3);
		b3(0x01 + 16 * i, one_in(3) ? below(20) : one_in(2) ? below(800) : rnd());
		start = to;
		for (n = one_in(2) ? 0 : below(8); n; n--)
			b1(one_in(30) ? 0x37 : 0);
		b1(0x0b + 16 * (one_in(20) ? below(3) : i));
		n = below(2);
		b1(0x78 + 2 * (one_in(20) ? below(3) : i) + n), b1(0xb1 + 2 * (one_in(20) ? below(3) : i) - (one_in(20) ? 0 : n));
		b2(one_in(20) ? 0x28 : 0x20, (unsigned)(start - to - 2));
		break;
	case 23:					/* and one with NOPs */
		i = below(3);
		b2(i == 2 ? 0x3e : 0x06 + 8 * i, rnd());
		start = to;
		for (n = below(8); n; n--)
			b1(0);
		b1(i == 2 ? 0x3d : 0x05 + 8 * i), b2(0x20, (unsigned)(start - to - 2));
		break;
	case 24:					/* waits, and does a lot meanwhile that is always the same */
	case 25:
		start = to;
		b2(0x18, 0);
		b1(0xe5), b1(0xf5), b2(0xf0, 0x80 + below(0x7f)), b2(0xe0, 0x80 + below(0x7f)), b1(0xf1), b1(0xe1), b1(0xc9);
		((uint8_t *)(uintptr_t)start)[1] = (uint8_t)(to - start - 2);
		n = here(start + 2);
		if (one_in(2))
			b3(0x01, of_ram()), b3(0x11, of_ram());
		start = to;
		for (i = 1 + below(5); i; i--)
			switch (below(14)) {
			case 0: b3(0xcd, n); break;
			case 1: b2(0x3e, rnd()), b3(0xea, one_in(8) ? address() : of_ram()); break;
			case 2: b1(0xc5), b1(0xd5), b1(0xd1), b1(0xc1); break;
			case 3: b3(0x21, of_ram()), b1(one_in(2) ? 0x22 : 0x32); break;
			case 4: b3(0x21, of_ram()), b2(0xcb, 0x86 + (rnd() & 0x78)); break;
			case 5: b2(0x3e, rnd()), b1(0x12); break;
			case 6: b2(0x3e, rnd()), b1(0x02); break;
			case 7: b2(0x3e, rnd()), b2(0xe0, one_in(8) ? rnd() : 0x80 + below(0x7f)); break;
			case 8: b2(0x0e, 0x80 + below(0x80)), b1(0xe2); break;
			case 9: b1(0xf5), b1(0xf1); break;
			case 10: b3(0x21, of_ram()), b1(0x77); break;
			case 11: b1(0xe5), b2(0x18, 0), b1(0xe1); break;
			default: quiet_one(); break;
			}
		b2(0xf0, 0x80 + below(0x7f)), b1(0xa7);
		jump_back(start, 0);
		break;
	case 8:						/* stops */
		b2(0x18, 0xfe);
		break;
	case 9:						/* a routine */
		start = to;
		b2(0x18, 0);
		i = 1 + below(4);
		while (i--)
			quiet_one();
		b1(one_in(3) ? 0xc0 + 8 * below(4) : one_in(4) ? 0xd9 : 0xc9), b1(0xc9);
		((uint8_t *)(uintptr_t)start)[1] = (uint8_t)(to - start - 2);
		b3(one_in(3) ? 0xc4 + 8 * below(4) : 0xcd, here(start + 2));
		break;
	case 10:					/* the stack */
		n = 1 + below(4);
		for (i = 0; i < n; i++)
			b1(0xc5 + 16 * below(4)), quiet_one();
		for (i = 0; i < n; i++)
			b1(0xc1 + 16 * below(4));
		break;
	case 11:
		b3(0x31, one_in(2) ? 0xfffe - below(60) : address());
		break;
	case 12:
		if (one_in(4))
			b1(0xfb);
		b1(one_in(2) ? 0x33 : one_in(2) ? 0x3b : 0xf9);
		break;
	case 13:
		b2(one_in(2) ? 0xe8 : 0xf8, rnd() & 0x8f);
		break;
	case 14:
		b3(one_in(2) ? 0xea : 0xfa, address());
		break;
	case 15:
		b2(one_in(2) ? 0xe0 : 0xf0, rnd());
		break;
	case 16:					/* DAA behind a sum */
		b1(0x80 + (rnd() & 0x1f)), b1(0x27);
		break;
	case 17:
		b1(0xf5), b1(0xc1), b1(0x79), b1(0xf1);
		break;
	case 18:
		b3(0x21 - 0x10 * below(3), address());
		break;
	case 19:					/* anything that is neither a jump nor the end */
		do
			n = rnd() & 0xff;
		while (n == 0x10 || n == 0x76 || n == 0xd9 || n == 0xe9 || (n & 0xe7) == 0x20 || (n & 0xc7) == 0xc7 ||
			n == 0x18 || (n >= 0xc0 && (n & 7) < 6 && (n & 7) != 1) || (n & 0xf) == 0xd || n == 0x31 || n == 0xf9);
		b1(n);
		if (n == 0xcb)
			b1(rnd());
		break;
	default:
		for (i = 1 + below(5); i; i--)
			quiet_one();
		break;
	}
}
static int program(unsigned number)
{
	int bad = 0;

	make_maps();
	random_memory();
	wild = !one_in(3);
	begin((int32_t)(one_in(3) ? below(300) : one_in(2) ? below(3000) : below(30000)));
	registers(!one_in(4));
	/* a program of pieces in the first 8 KiB, in the work memory, in FF80; the last ones by chance */
	const unsigned where = below(8);
	unsigned size = 0x180;
	base = (uint16_t)(where < 4 ? below(0x1e00) : where < 7 ? 0xc000 + below(0x1e00) : 0xff80 + below(0x20));
	if (where == 7)
		size = 0x50;
	to = origin = where < 4 ? rom + base : where < 7 ? gb.wram + (base - 0xc000) : gb.high + (base & 0xff);
	if (number % 8 == 7)
		for (unsigned i = 0; i < size; i++)
			b1(one_in(3) ? rnd() : below(0xc0));
	while (to - origin < (int)size - 24)
		piece();
	b3(0xc3, base);
	gb.cpu.pc = base;
	if (!fast_runs(gb.cpu.pc))
		gb.cpu.pc = place();
	/* what comes back goes on, as the machine would let it */
	for (unsigned k = 0; k < 24 && !bad && fast.left > 0; k++) {
		bad = both("program", number);
		if (!fast_runs(gb.cpu.pc) && fast.left > 0)
			gb.cpu.pc = one_in(2) && fast_runs(base) ? base : place();
		gb.cpu.halted = gb.cpu.ei = 0;
		fast.stopped = 0;
	}
	return bad;
}

/* An instruction with two accesses when L is over, or nearly: with the first one the pages are others, with the second one
 * they are the old ones again, and there is a bit more of L */
static int narrow(unsigned number)
{
	static const uint8_t ops[] = { 0xc5, 0xd5, 0xe5, 0xf5, 0xcd, 0xc7, 0xff, 0xc1, 0xc9, 0x08, 0x34, 0x35, 0xcb };
	const uint8_t op = ops[below(sizeof(ops))];

	make_maps();
	random_memory();
	wild = 2;
	begin((int32_t)(1 + below(16)));
	use(0);
	registers(0);
	gb.cpu.pc = place();
	poke(gb.cpu.pc, op);
	poke((uint16_t)(gb.cpu.pc + 1), op == 0xcb ? 0xc6 : (uint8_t)rnd());
	poke((uint16_t)(gb.cpu.pc + 2), (uint8_t)rnd());
	return both("narrow", number);
}

/* A loop that seems to wait, but the first round writes what ends it, or changes what another one does.  The assembly
 * looks for such loops from the first instruction on if there was one at this place before: it has a note of that */
static int look(unsigned number)
{
	const unsigned in_rom = one_in(2), bit = 1u << below(8);

	make_maps();
	random_memory();
	wild = 0;
	begin((int32_t)(1100 + below(4000)));
	registers(1);
	base = (uint16_t)(in_rom ? 0x100 + below(0x1000) : 0xc000 + below(0x1000));
	to = origin = in_rom ? rom + base : gb.wram + (base - 0xc000);
	gb.cpu.hl = (uint16_t)(0xd000 + below(0x1000));
	gb.cpu.de = one_in(2) ? gb.cpu.hl : (uint16_t)(0xd000 + below(0x1000));
	if (one_in(2))
		gb.cpu.bc = gb.cpu.hl;
	gb.cpu.sp = (uint16_t)(one_in(2) ? gb.cpu.hl : 0xd100 + below(0xe00));
	b1(0x7e);
	for (unsigned n = 1 + below(2); n; n--)
		switch (below(9)) {
		case 0: case 1: b2(0xcb, 0x86 | (rnd() & 0x78)); break;
		case 2: b2(0xee, bit), b1(0x77); break;
		case 3: b1(0x12); break;
		case 4: b1(0x02); break;
		case 5: b1(0xea), b1(gb.cpu.hl), b1(gb.cpu.hl >> 8); break;
		case 6: b1(0xe5), b1(0xe1); break;
		case 7: b1(0xf5), b1(0xf1); break;
		default: b1(0x7e); break;
		}
	b2(0xe6, bit), b2(one_in(2) ? 0x20 : 0x28, (unsigned)(origin - to - 2));
	b1(0x76);
	gb.cpu.af = (uint16_t)(one_in(2) ? 0x00a0 : bit << 8 | 0x20);		/* as they are behind the first round */
	gb.cpu.pc = base;
	if (!fast_runs(base))
		return 0;
	fast.own[3] = base;
	return both("look", number);
}

/* A loop that waits for the machine, twice.  What the assembly knows about it from the first time is not to be used if it
 * has another byte in it then; and it must be true for what the flags were before, too */
static int again(unsigned number)
{
	const int in_rom = one_in(2);
	int bad = 0;

	make_maps();
	random_memory();
	wild = 0;
	base = (uint16_t)(in_rom ? 0x100 + below(0x1000) : 0xc000 + below(0x1000));
	to = origin = in_rom ? rom + base : gb.wram + (base - 0xc000);
	b2(0xf0, 1 + 4 * below(31)), b1(in_rom && one_in(2) ? 0x8f : 0xa7), b2(0x20 + 8 * below(2), 0xfb), b1(0x76);
	for (unsigned k = 0; k < 3; k++) {
		begin((int32_t)(1000 + below(2000)));
		registers(1);
		gb.cpu.pc = base;
		if (fast_runs(base))
			bad |= both("again", number);
		if (!in_rom)
			origin[2] = (uint8_t)(0x04 + 8 * below(6));	/* INC of a register that counts the rounds */
	}
	return bad;
}

/* ---------------------------------------------------------------- speed */

void pr_frame(void);
__attribute__((noinline)) void pr_frame(void) { __asm__ volatile(""); }	/* the tools count from one to the next */

static const struct { const char *name; uint8_t code[64]; } loops[] = {	/* they lie at 0100 */
	/* LD HL,4000  LD DE,C000  LD BC,1000 / LD A,(HL+)  LD (DE),A  INC DE  DEC BC  LD A,B  OR C  JR NZ / JR to the start */
	{ "copy", { 0x21, 0, 0x40, 0x11, 0, 0xc0, 0x01, 0, 0x10, 0x2a, 0x12, 0x13, 0x0b, 0x78, 0xb1, 0x20, 0xf8,
		0x18, 0xed } },
	/* LD A,(FF90)  AND A  JR Z back */
	{ "wait", { 0xf0, 0x90, 0xa7, 0x28, 0xfb, 0x18, 0xf9 } },
	/* LD BC,2000 / DEC BC  LD A,B  OR C  JR NZ / JR to the start */
	{ "delay", { 0x01, 0, 0x20, 0x0b, 0x78, 0xb1, 0x20, 0xfb, 0x18, 0xf6 } },
	/* CALL 0130  LDH A,(90)  AND A  JR Z back; there: PUSH HL  PUSH BC  XOR A  LDH (91),A  POP BC  POP HL  RET */
	{ "idle", { 0xcd, 0x30, 1, 0xf0, 0x90, 0xa7, 0x28, 0xf8, 0x18, 0xf6,
		[0x30] = 0xe5, 0xc5, 0xaf, 0xe0, 0x91, 0xc1, 0xe1, 0xc9 } },
	/* text: LD HL,4000  LD DE,C100  LD B,20 / LD A,(HL+)  CP 7F  JR Z,+7  ADD A,20  LD (DE),A  INC E  CALL 0130  DEC B
	 * JR NZ */
	{ "text", { 0x21, 0, 0x40, 0x11, 0, 0xc1, 0x06, 0x20, 0x2a, 0xfe, 0x7f, 0x28, 0x07, 0xc6, 0x20, 0x12, 0x1c,
		0xcd, 0x30, 1, 0x05, 0x20, 0xf1, 0x18, 0xe7, [0x30] = 0xe5, 0xd5, 0xd1, 0xe1, 0xc9 } },
	/* a sound driver: for 4 channels of 16 bytes at C200: counts down, looks up, writes back */
	{ "sound", { 0x21, 0, 0xc2, 0x06, 0x04, 0xe5, 0x7e, 0xa7, 0x28, 0x03, 0x35, 0x20, 0x10, 0x23, 0x5e, 0x23, 0x56, 0x1a,
		0x13, 0x72, 0x2b, 0x73, 0x2b, 0xe6, 0x1f, 0x3c, 0x77, 0xcb, 0x37, 0xe1, 0x7d, 0xc6, 0x10, 0x6f, 0x05, 0x20, 0xe0,
		0x18, 0xd9 } },
	/* sprites: 40 of 4 bytes at C300: y and x with a speed, a look whether they are on the screen */
	{ "sprites", { 0x21, 0, 0xc3, 0x0e, 0x28, 0xf0, 0x91, 0x86, 0xfe, 0xa0, 0x38, 0x01, 0xaf, 0x22, 0x47, 0xf0, 0x92, 0x86,
		0x22, 0x80, 0x23, 0x7e, 0xee, 0x20, 0x22, 0x0d, 0x20, 0xe9, 0x18, 0xe2 } },
};
static int speed(const char *name)
{
	for (unsigned i = 0; i < sizeof(loops) / sizeof(loops[0]); i++) {
		if (strcmp(name, loops[i].name))
			continue;
		make_maps();
		random_memory();
		for (unsigned n = 0; n < 15; n++) {
			uint8_t *const lies = n < 8 ? rom : n < 10 ? gb.vram : n < 12 ? odd : gb.wram;
			uint8_t *const r = (uint8_t *)((uintptr_t)lies - (n < 8 ? 0 : n < 10 ? 0x8000 : n < 12 ? 0xa000 : 0xc000));

			fast.rd[n] = fast.code[n] = r;
			fast.wr[n] = n < 8 ? 0 : r;
			fast.edge[n] = 0;
		}
		memcpy(rom + 0x100, loops[i].code, sizeof(loops[i].code));
		memset(gb.high, 0, sizeof(gb.high));
		registers(1);
		gb.cpu.pc = 0x100;
		gb.cpu.sp = 0xdff0;
		for (unsigned f = 0; f < 20; f++) {
			pr_frame();
			fast.left = 70224;
			cpu_run();
		}
		pr_frame();
		return 0;
	}
	return 1;
}

#ifdef COUNT
extern uint32_t sm83_counts[];
extern const char sm83_names[];
static int not_reached(void)
{
	const char *s = sm83_names;
	int n = 0;

	for (unsigned i = 0; *s; i++, s += strlen(s) + 1)
		if (!sm83_counts[i])
			printf("NOT REACHED: %s\n", s), n++;
		else if (getenv("SHOW"))
			printf("%10u %s\n", sm83_counts[i], s);
	return n;
}
#else
static int not_reached(void) { return 0; }
#endif

int main(int argc, char **argv)
{
	const unsigned rounds = argc > 1 ? (unsigned)atoi(argv[1]) : 20;
	int bad = 0;

	if (argc > 2 && !strcmp(argv[1], "speed"))
		return speed(argv[2]);
	if (argc > 2)
		seed = (uint64_t)atoi(argv[2]) * 1000003u + 12345;
	for (unsigned op = 0; op < 256; op++) {
		bad |= single(op, 0, rounds);
		bad |= single(op, 1, rounds);
	}
	for (unsigned i = 0; i < rounds * 64 && !bad; i++)
		bad |= program(i) | look(i) | again(i) | narrow(i);
	if (!bad)
		bad = not_reached() != 0;
	printf("%s: %lu runs, %lu clocks, %lu accesses (%lu with fast.same), other pages %lu, L %lu, bytes %lu times; "
		"%lu not compared\n", bad ? "SOMETHING IS WRONG" : "all the same", runs, clocks, accesses, said, maps_changed,
		lefts_changed, bytes_changed, overs);
	return bad;
}
