/* SPDX-License-Identifier: MIT
 *
 * cpu_mips.h: puts the fast 65816 (made by cpu_mips.py) into the machine.  machine.c includes it when CPU_ASM is set.
 *
 * The assembly only does what needs nothing but plain memory, and only while nothing happens that the processor could
 * notice (quiet()).  Everything else is done by the C version, cycle by cycle, so both give the same bytes.  The state
 * is in sn all the same: the registers are taken out of sn.cpu and put back.  Time is counted in one register and goes
 * into sn whenever C gets to see it (catch_up()): lines are drawn and sound is made later than in the C version, but
 * before anything could change what they are made from.
 *
 * Many games wait most of the time, in loops of a few instructions.  When it is certain that the next rounds of a loop
 * will be the same as this one until something happens, they are over at once: spin() for a place in memory, waits()
 * for a port of the sound processor, the flag of the picture's end or a chip, idle_wai() for WAI, and hdma_waits() for all
 * of these but WAI while HDMA comes in every line.  In the same way math_ahead() ends a multiplication or division whose result
 * nobody asks for too early.  test/programs.sh compares all of this, and test/sa1.sh with a chip that runs ahead.
 *
 * DMA and HDMA come between two instructions.  So before HDMA the assembly needs no care: it runs until the clock of HDMA has
 * passed, and cpu_c() does HDMA and lets it go on, without taking the registers out of st.  This happens in every line.
 *
 * Two known differences: a program that runs on over the end of one memory into another one without a jump, at 1FFF,
 * 7FFF or FFFF: the assembly reads on in the first one.  And a JSR (a,X) whose stack lies over its own last byte: the
 * assembly has read that byte before it writes to the stack.
 *
 * No source of an emulator was read for it.
 */
#include <stdlib.h>
#include <sys/mman.h>
#include "round.h"
#include "cpu_raw.h"

#ifndef LONGEST
#define LONGEST 85		/* more clocks than any instruction of the assembly takes */
#define NEAR LONGEST		/* so long before something happens it looks at each instruction */
#define ONE_BY_ONE 0		/* a test wants it to leave after each one */
#endif
extern char cpu_mips_tables[], cpu_mips_run[], cpu_mips_end[];
snes_t *snes_block;
static struct cpu_mips st;
static uint32_t *map;		/* 2048 pages to read, 2048 to write: place | CODE | clocks, or 0: ask C.  One for each view */
static uint8_t *none;		/* where the assembly finds what C read, and may write */
static uint32_t tables;
static int32_t left;		/* what st.cy was when sn was up to date: see look_ahead() */
static uint8_t longest_of[256];	/* clocks that an instruction can take */

/* ---------------------------------------------------------------- memory */

/* the assembly wants its tables, the map and WRAM at round addresses, and the system gives none */
static uint32_t cpu_in(uint32_t), cpu_in2(uint32_t), cpu_out(uint32_t, uint32_t), cpu_out2(uint32_t, uint32_t), cpu_down2(uint32_t, uint32_t);
static void cpu_c(void);
int snes_place(void)
{
	enum { ROUND = 0x40000, WRAM = 2 * ROUND, ALL = WRAM + sizeof(sn.wram) + sizeof(sn.sram) + sizeof(sn.chip) };
	size_t code = (size_t)(cpu_mips_end - cpu_mips_tables);
	uint8_t *p;

	_Static_assert(offsetof(snes_t, wram) % 4 == 0 && offsetof(snes_t, sram) == offsetof(snes_t, wram) + sizeof(sn.wram),
		       "the place of WRAM in the state");
	_Static_assert(offsetof(snes_t, wram) + VIEWS * 0x4000 + 0x4000 <= ROUND, "sn and the maps do not fit below WRAM");
	if (snes_block)
		return 1;
	if (code > ROUND || !(p = malloc(ALL + ROUND)))
		return 0;
	p = (uint8_t *)(((uintptr_t)p + ROUND - 1) & ~(uintptr_t)(ROUND - 1));
	mprotect(p, ROUND, PROT_READ | PROT_WRITE | PROT_EXEC);	/* only qemu needs that; the console has no such thing */
	memcpy(p, cpu_mips_tables, code);
	__builtin___clear_cache((char *)p, (char *)p + code);
	tables = (uint32_t)(uintptr_t)p;
	map = (uint32_t *)(void *)(p + ROUND);
	none = p + ROUND + VIEWS * 0x4000;
	snes_block = (snes_t *)(void *)(p + WRAM - offsetof(snes_t, wram));
	st.f_rd8 = (uint32_t)(uintptr_t)cpu_in;
	st.f_rd16 = (uint32_t)(uintptr_t)cpu_in2;
	st.f_wr8 = (uint32_t)(uintptr_t)cpu_out;
	st.f_wr16 = (uint32_t)(uintptr_t)cpu_out2;
	st.f_wd16 = (uint32_t)(uintptr_t)cpu_down2;
	st.f_out = (uint32_t)(uintptr_t)cpu_c;
	st.time = (uint32_t)(uintptr_t)longest_of;
	cpu_longest(longest_of);
	return 1;
}
uint32_t cpu_tables(void) { return tables; }
static uint32_t place(const uint8_t *p, unsigned i)
{
	uint32_t a = (uint32_t)(uintptr_t)p;

	/* memory is told from the rest by the upper bit, which all addresses of the console have */
	return p && page_mask[i] == 0x1fff && !(a & 0x1fff) && a >> 31 ? a | page_clocks[i] : 0;
}
static uint8_t new_map;			/* the program may lie somewhere else now: st.pc must be made anew */
static void nothing_said(void);
static void cpu_map(uint32_t first, uint32_t last)
{
	new_map = 1;
	if (last - first == 2047)
		nothing_said();			/* perhaps another cartridge, without a chip */
	first &= ~3u;
	last |= 3;
	for (unsigned i = first; i <= last; i++) {
		map[i] = place(rd_page[i], i);
		map[i + 2048] = place(wr_page[i], i);
	}
	for (unsigned i = first; i <= last; i += 4) {
		if (map[i] && map[i + 1] == map[i] + 0x2000 && map[i + 2] == map[i] + 0x4000 && map[i + 3] == map[i] + 0x6000)
			for (unsigned k = 0; k < 4; k++)
				map[i + k] |= CODE;
		else if (!(i & 0x204) && map[i])	/* the 8 KiB of WRAM in banks 00-3F and 80-BF */
			map[i] |= CODE;
	}
}

static void cpu_view(unsigned n)
{
	map = (uint32_t *)(void *)(uintptr_t)(tables + 0x40000 + n * 0x4000);
	st.mr = (uint32_t)(uintptr_t)map;
	new_map = 1;
}
static void cpu_clocks(void)			/* only they have changed */
{
	for (unsigned i = 1024; i < 2048; i++) {
		if (map[i])
			map[i] = (map[i] & ~15u) | page_clocks[i];
		if (map[i + 2048])
			map[i + 2048] = (map[i + 2048] & ~15u) | page_clocks[i];
	}
}

/* ---------------------------------------------------------------- time */

/* clocks for the processor (without the pause for the memory) until line v, clock h; rather some too few */
static int32_t until(int v, int h)
{
	int lines = v - sn.v;

	if (lines < 0 || (!lines && h <= sn.h))
		lines += (int)last_line() + 1;
	return lines * 1364 + h - sn.h - 40 * (lines + (h >= 532) - (sn.h >= sn.refresh)) - 8;
}
static int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }

/* how long nothing happens that the processor could notice without asking a register; the_chip: its moment counts */
static int32_t quiet_but(int irq, int the_chip)
{
	int end = (int)vblank_line();
	int32_t n;

	if (sn.frame_done)			/* an instruction with a long DMA can end well after the start of line 225 */
		return 0;
	if (sn.v == end && sn.h <= H_NMI)	/* also when 2133 has made this line the first one of the blank after it began */
		return 0;
	if (!sn.vblank) {
		if (!sn.v && sn.h <= H_HDMA_INIT)
			return 0;
		n = sn.v < end ? until(end, 0) : until(sn.v + 1, 0);
		if (sn.hdmaen && hdma_active())
			n = least(n, until(sn.v + (sn.h >= H_HDMA), H_HDMA));
	} else {
		n = until(0, 0);
		if (sn.v < end)			/* 2133.2 was set since: it begins once more */
			n = least(n, until(end, 0));
	}
	if (sn.chip_waits && the_chip) {
		int32_t in = (int32_t)(sn.chip_at - sn.clock), at = sn.h + in;

		if (in < 8)
			return 0;
		n = least(n, in - 8 - 40 * ((at >= 532 ? (at - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh)));
	}
	if (irq && sn.irq_h >= 0 && !sn.irq_flag) {
		int h = sn.irq_h, v = sn.v;

		if (h > 1350)			/* at the end of the line or in the next one */
			return 0;
		if (sn.nmitimen & 0x20)
			v = sn.vtime;
		else if (sn.h >= h + 8)
			v++;
		if (v == sn.v && sn.h < h + 8 && sn.h >= h - 8)
			return 0;
		n = least(n, until(v, h));
	}
	return n;
}
static int32_t quiet(int irq) { return quiet_but(irq, 1); }
static void catch_up(int32_t n)
{
	for (; n > 0; n -= 1200)
		pass(least(n, 1200));
}
/* clocks for the processor until the next line comes to HDMA */
static int32_t to_hdma(void)
{
	return sn.h < H_HDMA ? H_HDMA - sn.h - (sn.h < sn.refresh ? 40 : 0) : 1364 - sn.h + H_HDMA - 40;
}

/* ---------------------------------------------------------------- the registers, here and there */

static int nothing_waits_but_math(void)
{
	return !(bus_wanted() | sn.nmi_edge | sn.nmi_seen | sn.irq_seen) &&
	       !(irq_waits() && !(sn.cpu.p & FI));
}
static int nothing_waits(void) { return !sn.math_left && nothing_waits_but_math(); }
static int calm_here(void) { return calm_now() && sn.v < calm; }	/* and in the next line, too */
/* How long may the assembly run?  Until HDMA has just begun, if nothing else can happen in this line and the next: then st.near
 * is below 0, and it leaves as soon as st.cy is.  Or until something comes that must not fall into an instruction: then st.cy
 * is LONGEST less than there is time, and from there on it asks for each instruction whether there is time for that one */
static FAR void look_ahead(int irq)
{
	int free = nothing_waits();

	if (free && calm_here() && hdma_active() && !ONE_BY_ONE) {
		left = to_hdma() - 1;
		st.near = ~0u;
	} else {
		left = (free ? quiet(irq) : 0) - LONGEST;
		st.near = NEAR;
	}
}
static int time_for(unsigned op) { return (int32_t)st.near < 0 || left + NEAR >= longest_of[op]; }
static FAR int may_run(void)
{
	const ref_t *c = &sn.cpu;
	uint32_t at = (uint32_t)c->pb << 16 | c->pc;

	if (c->e | c->waiting | c->stopped | (c->p & FD) || c->s < 0x20 || c->s > 0x1fff || !(map[at >> 13] & CODE) ||
	    !nothing_waits())
		return 0;
	look_ahead(!(c->p & FI));
	return time_for(rd_page[at >> 13][at & 8191]);
}
/* the same for the next instruction when the registers are in st, and left has the time */
static int may_go_on(void) { return time_for(*(const uint8_t *)(uintptr_t)st.pc); }
static void from_raw(ref_t *c) { raw_get(&st, c); }
static void speed(uint32_t clocks) { raw_speed(&st, clocks); }
static void to_raw(void)
{
	raw_put(&st, &sn.cpu, map, (uint32_t)(uintptr_t)sn.wram, tables);
	st.cy = (uint32_t)left;
	new_map = 0;
}

/* ---------------------------------------------------------------- loops that only wait */

static uint8_t waited;			/* a loop that only waits was the last thing that spin() or waits() saw; BLANK: it asks 4212 */
static struct {
	uint32_t pc;			/* the last instruction that asked a port */
	int again, not_now;		/* how often this was at the same place or before the last one; rounds without a try */
	uint32_t bad, known;		/* fewer of them if it is not near this one; an instruction in a loop that waited the last time */
} asked;
static uint32_t wai_at;			/* the last WAI that the assembly has left to C */

static struct dry_chip chip_said;	/* a place is 0 if there is none: 00:0000 is never the chip's */
static void nothing_said(void)
{
	memset(&asked, 0, sizeof(asked));
	memset(&chip_said, 0, sizeof(chip_said));
	wai_at = 0;
}
enum { SOUND = 1, THE_CHIP = 2, BLANK = 4 };
/* so long 4212 stays as it is */
static int32_t blank_stays(void)
{
	int32_t n = sn.h < H_OVER ? until(sn.v, H_OVER) : sn.h < H_BLANK ? until(sn.v, H_BLANK) : until(sn.v + 1, H_OVER);

	if (sn.joy_busy)
		n = least(n, sn.joy_end - 40);		/* perhaps the pause for the memory comes in this time */
	else if (sn.nmitimen & 1 && sn.v == vblank_line() && sn.h < H_JOY)
		n = least(n, until(sn.v, H_JOY));
	return n;
}
/* A round takes so many clocks: how many rounds, in clocks, until something can be different?  whose: whom it asks.
 * sn is up to date, and st.cy may be another one afterwards: a chip can put off its moment */
static FAR int32_t rounds(int32_t round, int whose)
{
	int32_t most, n = 1 << 30;

	if (whose & THE_CHIP && chip_said.n) {
		int allowed = !(sn.cpu.p & FI);

		/* the chip must not be ahead when somebody else ends the loop: the sound processor, or an interrupt that comes now */
		if (!nothing_waits() || (whose & SOUND && cpu_rounds.sound))
			return 0;
		n = least(quiet_but(allowed, 0), n);
		n = n < round ? 0 : (int32_t)chip->silent(chip_said.used, chip_said.n, (uint32_t)n) - 1;
		look_ahead(allowed);
		st.cy = (uint32_t)left;
	}
	most = (int32_t)st.cy;
	if (most < round || n < round)
		return 0;
	/* this last: it runs ahead for so long, and nobody may say anything to it in that time */
	if (whose & SOUND && (cpu_rounds.sound || !(whose & THE_CHIP)))	/* with both, it is what cpu_round() has seen */
		n = least(n, (int32_t)apu_silent((uint32_t)least(most, n)));
	if (whose & BLANK)
		most = least(most, blank_stays());
	if (whose & (SOUND | THE_CHIP)) {		/* that is time with the pauses for the memory; they are at clock 532 or later */
		int32_t end = sn.h + n;

		most = least(most, n - 40 * ((end >= 532 ? (end - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh)));
	}
	return most < round ? 0 : most - most % round;
}
/* cpu_round(), and the ports of the sound processor are what they are now, not at the last question */
static int32_t round_now(const ref_t *c)
{
	const struct pages pages = { rd_page, wr_page, page_mask, page_clocks };

	apu_read(0);
	return cpu_round(c, &pages, &chip_said);
}
static int32_t round_blank(const ref_t *c, ref_t *after)
{
	const struct pages pages = { rd_page, wr_page, page_mask, page_clocks };

	return sn.joy_busy ? 0 : cpu_round_blank(c, &pages, &chip_said, cpu_reg_read(0x4212), after);
}
/* in the direct page 16 bits stay in bank 0; the assembly goes on into bank 1, where the same WRAM is */
static uint32_t second(uint32_t a) { return (a + 1) & 0xffffff; }
/* The instruction at st.pc has asked the port at a, or the chip, and got this.  If the program does nothing but ask again
 * and again, many rounds are over at once. */
static FAR void waits(uint32_t a, unsigned n, const uint8_t *got)
{
	int sound = (a & 0x40ffc0) == 0x2140, blank = (a & 0x40ffff) == 0x4212, the_chip = !sound && !blank && (a & 0x40ffff) != 0x4210;
	int32_t round, over = 0;

	if (n == 2 && ((!sound && !blank && !the_chip) || (sound && (a & 0xffff) == 0x217f)))
		asked.again = 0;			/* 4211 comes with 4210, the flag of the timer; and 2180 with 217F, which goes on by itself */
	else if (sound ? got[0] != sn.apu.out[a & 3] : blank ? (got[0] ^ cpu_reg_read(0x4212)) & 0xc1 : !the_chip && got[0] & 0x80)
		asked.again = 0;			/* it will be another value the next time: 4210 has lost its flag now */
	else if ((n == 1 || clocks(a) == clocks(second(a))) && (round = (int32_t)raw_round(&st, (const uint8_t *)(uintptr_t)st.pc, got[0] | (n == 2 ? (uint32_t)got[1] << 8 : 0), clocks(a))) != 0) {
		for (chip_said.n = 0, cpu_rounds.sound = 0; the_chip && chip_said.n < n; chip_said.n++)
			chip_said.used[chip_said.n] = (chip_byte_t){ a + chip_said.n, got[chip_said.n] };
		over = rounds(round, the_chip ? THE_CHIP : blank ? BLANK : sound);
	} else if (st.pc > asked.pc)
		;
	else if (blank) {
		if (++asked.again >= 4)
			waited = BLANK;			/* perhaps: hdma_waits() finds out */
	} else if (asked.not_now > 0)
		asked.not_now -= st.pc - asked.bad < 64 ? 1 : 30;
	else if (++asked.again >= 4 || st.pc == asked.known) {
		ref_t c = { 0 };

		from_raw(&c);
		round = round_now(&c);
		if (round)
			over = rounds(round, SOUND | THE_CHIP);
		else {
			asked.not_now = 60;
			asked.bad = st.pc - 32;
		}
		asked.known = over ? st.pc : 0;
		asked.again = 0;
	}
	st.cy -= (uint32_t)over;
	if (over)
		waited = blank ? BLANK : 1;
	asked.pc = st.pc;
}
/* instructions in C, at least one, until the assembly can go on or the picture is over */
static FAR void c_steps(void)
{
	do {
		if (sn.cpu.waiting && !irq_waits() && nothing_waits()) {	/* WAI: many cycles at once */
			int32_t n;

			if (calm_here() && hdma_active()) {
				n = to_hdma() + 5;
				pass(n - n % 6);
				others(next_clocks());
				continue;
			}
			n = quiet(1) - 1;

			if (n >= 6)
				catch_up(n - n % 6);
		}
		step();
	} while (!sn.frame_done && !may_run());
}
/* an address where only a chip in the cartridge can answer */
static int the_chips(uint32_t a)
{
	return chip && !rd_page[a >> 13] && (a & 0x400000 || !((a & 0xff00) == 0x2100 || (a & 0xfc00) == 0x4000));
}
/* MVN and MVP between plain memory: many bytes at once; or one of them from there to a chip.  Gives 0 if there is nothing to do for it */
static FAR int block_move(void)
{
	ref_t *c = &sn.cpu;
	uint32_t at = (uint32_t)c->pb << 16 | c->pc, code = map[at >> 13] & ~8191u, src, dst, n;
	const uint8_t *op = (const uint8_t *)(uintptr_t)(code + (at & 8191)), *from;
	uint8_t *to;
	int up = op[0] == 0x54, each;

	if ((!up && op[0] != 0x44) || c->p & FX || (at & 8191) > 8189)
		return 0;
	src = map[(uint32_t)op[2] << 3 | c->x >> 13];
	dst = map[2048 + ((uint32_t)op[1] << 3 | c->y >> 13)];
	if (src && !dst && the_chips((uint32_t)op[1] << 16 | c->y)) {	/* a byte for the chip, which may ask for an interrupt at once */
		catch_up((int32_t)(3 * (map[at >> 13] & 15) + (src & 15)));
		bus_write((uint32_t)op[1] << 16 | c->y, ((const uint8_t *)(uintptr_t)(src & ~8191u))[c->x & 8191]);
		bus_idle();
		bus_idle();
		chip_asked = 0;
		c->db = op[1];
		c->x = (uint16_t)(up ? c->x + 1 : c->x - 1);
		c->y = (uint16_t)(up ? c->y + 1 : c->y - 1);
		if (!c->a--)
			c->pc = (uint16_t)(c->pc + 3);
		return 1;
	}
	if (!src || !dst || (dst & ~8191u) == code)
		return 0;
	each = (int)(3 * (map[at >> 13] & 15) + (src & 15) + (dst & 15) + 12);
	n = (uint32_t)least(c->a + 1, left / each + ((int32_t)st.near < 0));	/* HDMA has time until the last one is over */
	n = (uint32_t)least((int32_t)n, up ? 8192 - (c->x & 8191) : (c->x & 8191) + 1);
	n = (uint32_t)least((int32_t)n, up ? 8192 - (c->y & 8191) : (c->y & 8191) + 1);
	if (!n)
		return 0;
	from = (const uint8_t *)(uintptr_t)(src & ~8191u) + (c->x & 8191);
	to = (uint8_t *)(uintptr_t)(dst & ~8191u) + (c->y & 8191);
	catch_up((int32_t)n * each);
	c->db = op[1];
	c->x = (uint16_t)(up ? c->x + n : c->x - n);
	c->y = (uint16_t)(up ? c->y + n : c->y - n);
	c->a = (uint16_t)(c->a - n);
	if (c->a == 0xffff)
		c->pc = (uint16_t)(c->pc + 3);
	if (up)
		while (n--)
			*to++ = *from++;
	else
		while (n--)
			*to-- = *from--;
	return 1;
}
/* WAI, and an interrupt is there that is not allowed: it goes on at once, and perhaps does so all the time */
static FAR int idle_wai(void)
{
	uint32_t at = (uint32_t)sn.cpu.pb << 16 | sn.cpu.pc, was = wai_at;
	int32_t round;

	wai_at = at;
	if (at != was || !irq_waits() || !rd_page[at >> 13] || rd_page[at >> 13][at & 8191] != 0xcb || !(round = round_now(&sn.cpu)))
		return 0;
	look_ahead(!(sn.cpu.p & FI));		/* may_run() does not say it for every program */
	st.cy = (uint32_t)left;
	catch_up(rounds(round, SOUND | THE_CHIP));
	return 1;
}
static FAR void spin(void)
{
	uint32_t was = st.cy;

	raw_spin(&st, map);
	if (st.cy != was)
		waited = 1;
}

/* How many cycles has the instruction at op, if it is a simple one that does not jump, only reads plain memory, and only
 * writes to the stack and the direct page; else 0.  modes: the number of its table.  Adds its clocks to *time */
static int cycles(const uint8_t *op, unsigned modes, int *time)
{
	unsigned s = st.spd, wide, o = op[0], clocks;

	switch (o) {
	case 0x18: case 0x38: case 0xb8: case 0xea: case 0xaa: case 0xa8: case 0x8a: case 0x98: case 0xe8: case 0xc8: case 0xca: case 0x88:
	case 0x0a: case 0x4a: case 0x1a: case 0x3a: case 0x9b: case 0xbb:
		*time += (int)s + 6;
		return 2;
	case 0xeb:
		*time += (int)s + 12;
		return 3;
	case 0xa2: case 0xa0: case 0xe0: case 0xc0: case 0xa6: case 0xa4: case 0xe4: case 0xc4: case 0xae: case 0xac: case 0xec: case 0xcc:
	case 0x86: case 0x84:
		wide = !(modes & 1);
		break;
	case 0x09: case 0x29: case 0x49: case 0x69: case 0x89: case 0xa9: case 0xc9: case 0xe9:
	case 0x05: case 0x25: case 0x45: case 0x65: case 0xa5: case 0xc5: case 0xe5: case 0x24: case 0x85: case 0x64:
	case 0x0d: case 0x2d: case 0x4d: case 0x6d: case 0xad: case 0xcd: case 0xed: case 0x2c:
		wide = !(modes & 2);
		break;
	case 0x48: case 0x68:					/* PHA PLA */
		wide = !(modes & 2);
		*time += (int)(s + (o & 0x20 ? 12 : 6) + (8u << wide));
		return (int)((o & 0x20 ? 4 : 3) + wide);
	default:
		return 0;
	}
	if ((o & 0x1f) == 9 || (o & 0x1f) == 0 || (o & 0x1f) == 2) {	/* # */
		*time += (int)((2 + wide) * s);
		return (int)(2 + wide);
	}
	if (o & 8) {						/* 16 bits of address */
		uint32_t a = st.db + op[1] + ((uint32_t)op[2] << 8), e = map[a >> 13 & 2047];

		if (!e || (a & 0x1fff) == 0x1fff)
			return 0;
		clocks = 3 * s + ((e & 15) << wide);
		*time += (int)clocks;
		return (int)(4 + wide);
	}
	if (modes & 4)						/* the direct page */
		return 0;
	*time += (int)(2 * s + st.pen + (8u << wide));
	return (int)(3 + (st.pen != 0) + wide);
}
/* Does HDMA only write to the picture chip, but not to 2133?  Then nothing of it can end a loop that waits, or the picture */
static int hdma_harmless(void)
{
	unsigned on = hdma_active();

	for (const dma_t *d = sn.dma; on; on >>= 1, d++)
		if (on & 1 && (d->param & 0x80 || d->port + offset[d->param & 7][3] > 0x32))
			return 0;
	return 1;
}

/* The program only waits, and HDMA comes in every line.  All lines until something else can happen are done here: of each of
 * them HDMA, and what the machine does by itself.  The registers are the same after each round of the loop, or those that the
 * last answer of 4212 leaves, and nobody writes what the loop reads.  Gives 0 if nothing was done, or if the next instruction
 * is not for the assembly */
static FAR int hdma_waits(void)
{
	static uint8_t not_now, in_vain;	/* so often it is not tried near this place: the last times it brought nothing */
	static uint32_t bad;
	const struct round *r = &cpu_rounds;
	int lines = (int)vblank_line() - 3 - sn.v, done = 0;
	int32_t round, most;
	uint32_t end;
	ref_t c = { 0 }, behind;
	int blank = waited == BLANK;

	waited = 0;
	sn.cpu.p = (uint8_t)((sn.cpu.p & ~FI) | (st.ifl & FI));
	if (st.pc - bad >= 64)
		not_now = in_vain = 0;
	bad = st.pc - 32;
	if (not_now) {
		not_now--;
		return 0;
	}
	if (sn.nmitimen & 0x30) {
		if (!(sn.nmitimen & 0x20) || (!sn.v && sn.irq_h > 1350))	/* in each line, or that of the last one: see quiet_but() */
			return 0;
		if (sn.vtime + 1 >= sn.v)
			lines = least(lines, sn.vtime - 3 - sn.v);
	}
	if (sn.vblank || (!sn.v && sn.h <= H_HDMA_INIT) || lines < 1 || !nothing_waits() || !hdma_harmless())
		return 0;
	not_now = ++in_vain > 2 && !chip_said.n ? 30 : 0;
	from_raw(&c);
	round = blank ? round_blank(&c, &behind) : round_now(&c);
	/* not too long: HDMA would come once more in the same round.  And with the sound processor and the chip nobody may have gone
	 * on in advance: so it asks only one of the two */
	if (!round || round > 700 || !r->n || (r->sound && chip_said.n) || (chip_said.n && !snes_hdma_apart(lines)))
		return 0;
	most = lines * 1364;
	if (chip_said.n)
		most = least(most, (int32_t)chip->silent(chip_said.used, chip_said.n, (uint32_t)most));
	if (sn.chip_waits)
		most = least(most, (int32_t)(sn.chip_at - sn.clock));
	if (r->sound && most > 0)		/* this last, as in rounds() */
		most = least(most, (int32_t)apu_silent((uint32_t)most));
	/* the round that HDMA comes into and one more must be over by then: a pause for the memory, eight channels and some more */
	for (end = sn.clock + (uint32_t)most; hdma_active(); done = 1) {
		int32_t n = to_hdma(), some = 0, over = n % round;

		if ((int32_t)(end - sn.clock) < n + 2 * round + 640)
			break;
		unsigned i = 0;
		while (some < over)
			some += r->step[i++];
		pass(n - over + some);
		others(r->begins[i < r->n ? i : 0]);	/* the instruction behind HDMA can lie in memory of another speed */
		if (some)
			pass(round - some);
	}
	if (!done)
		return 0;
	in_vain = 0;
	if (blank) {				/* the next round makes them right if the last answer was another one; until then nobody looks */
		sn.cpu = behind;
		to_raw();
	} else if (r->sound)
		apu_read(0);			/* rounds() counts from the last question */
	look_ahead(!(st.ifl & FI));
	st.cy = (uint32_t)left;
	st.cy -= (uint32_t)rounds(round, blank ? BLANK : SOUND | THE_CHIP);
	if (!may_go_on())
		return 0;
	waited = blank ? BLANK : 1;
	return 1;
}

/* something has come into a loop that only waits for the chip, and is over.  Does the loop still wait? */
static void goes_on_waiting(void)
{
	int32_t round = left < 0 ? 0 : round_now(&sn.cpu);

	if (round && (round = rounds(round, SOUND | THE_CHIP)) != 0) {
		st.cy -= (uint32_t)round;
		waited = 1;
	}
}

/* ---------------------------------------------------------------- what the assembly calls */

/* sn has the time, and nothing_waits() knows whether interrupts are allowed: PLP, REP and SEP change that in assembly */
static void before(void)
{
	catch_up(left - (int32_t)st.cy);
	sn.cpu.p = (uint8_t)((sn.cpu.p & ~FI) | (st.ifl & FI));
}

/* something happens soon, or the next instruction is rare */
static FAR void cpu_c_far(void)
{
	int moved = 0, was = waited;

	before();
	asked.pc = 0;
	if (bus_wanted() && st.pcb && !new_map) {	/* DMA, or HDMA that is not as simple as in nearly every line */
		others(st.spd);
		if (!(st.ifl & FD) && !new_map && !sn.frame_done) {
			look_ahead(!(st.ifl & FI));
			st.cy = (uint32_t)left;
			if (waited && hdma_waits())
				return;
			if (may_go_on()) {
				spin();
				return;
			}
		}
	}
	from_raw(&sn.cpu);
	while (may_run() && block_move())
		moved = 1;
	if (!moved && left >= 0 && !sn.frame_done)
		idle_wai();
	if (!sn.frame_done && (!moved || !may_run()))
		c_steps();
	st.stop = sn.frame_done;
	if (!st.stop) {
		to_raw();
		spin();
		if (was && !waited && !moved && chip_said.n)
			goes_on_waiting();
	}
}
/* HDMA, which comes in every line of most games: what cpu_c_far() would do, in as little code as possible, because this is
 * what the instruction cache has to take in for each line.  Gives 0 if it is not as simple as that */
static int hdma_comes(void)
{
	static uint32_t pc;			/* where the program was in the line before */
	int32_t n = left - (int32_t)st.cy, time;

	left = (int32_t)st.cy;
	sn.clock += (uint32_t)n;
	pass_calm(n);				/* these lines are calm, or st.near would not be below 0 */
	plan_calm();
	time = (int32_t)(8 - (sn.clock & 7));
	if (!sn.hdma_due || !(n = hdma_simple(sn.hdma_due, time)))
		return 0;
	sn.hdma_due = 0;
	n += time;				/* as in others() */
	n += (int32_t)(st.spd - (unsigned)n % st.spd);
	sn.clock += (uint32_t)n;
	pass_calm(n);
	plan_calm();
	if (sn.v >= calm || !hdma_active())
		return 0;
	left = to_hdma() - 1;
	st.cy = (uint32_t)left;
	asked.pc = 0;
	if (waited && hdma_waits())
		return 1;
	if (st.pc - pc + 9 < 18)		/* perhaps it waits */
		spin();
	pc = st.pc;
	return 1;
}
static void cpu_c(void)
{
	if ((int32_t)(st.near & st.cy) >= 0 || !st.pcb || st.ifl & FD || irq_waits() || !hdma_comes())
		cpu_c_far();
}
static int touches(uint32_t o, unsigned n, unsigned from, unsigned to) { return o <= to && o + n > from; }
static void after(uint32_t a, unsigned n, int changed)
{
	left = (int32_t)st.cy;
	if (new_map) {
		left = -LONGEST;
		st.near = NEAR;
	} else if (changed | chip_asked)	/* perhaps something will happen earlier now, or waits already */
		look_ahead(!(st.ifl & FI));
	else
		for (; n--; a++)
			left -= (int32_t)(rd_page[a >> 13 & 2047] || wr_page[a >> 13 & 2047] ? page_clocks[a >> 13 & 2047] : clocks(a & 0xffffff));
	chip_asked = 0;
	st.cy = (uint32_t)left;
}
/* the byte that was on the bus before: the last one of the instruction, or of the pointer */
static uint8_t last_byte(uint32_t a)
{
	const uint8_t *pc = (const uint8_t *)(uintptr_t)st.pc;

	switch (pc[0] & 31) {
	case 0x0c: case 0x0d: case 0x0e: case 0x19: case 0x1c: case 0x1d: case 0x1e: return pc[2];
	case 0x0f: case 0x1f: return pc[3];
	case 0x04: case 0x05: case 0x06: case 0x14: case 0x15: case 0x16: return pc[1];
	case 0x07: return (uint8_t)(a >> 16);
	case 0x17: return (uint8_t)((a - st.y) >> 16);
	case 0x11: case 0x13: return (uint8_t)((a - st.db - st.y) >> 8);
	default: return (uint8_t)((a - st.db) >> 8);	/* 01 12 */
	}
}
/* A cycle that asks a port of the sound processor or writes to it: what bus_read(), bus_write() and after() do, in less
 * code.  While a game loads its sounds that is all it does, and the cache is too small for it.  Nothing else waits here,
 * not even a product: the assembly runs only as long as that is certain. */
static int sound_port(uint32_t a, unsigned n)
{
	if ((a & 0x40ffc0) != 0x2140 || n != 1)
		return 0;
	pass(6);
	left = (int32_t)st.cy - 6;
	st.cy = (uint32_t)left;
	return 1;
}
/* Ports that do not look at the clock and change nothing that has one: 2180-3, 4202, 4204-5, 43xx to write, 2134-6 and 4214-7
 * to read (nothing is multiplied while the assembly runs).  So sn need not be up to date for them, and they only take time */
static int timeless_out(uint32_t a)
{
	return (a & 0x40fffc) == 0x2180 || (a & 0x40ff80) == 0x4300 || (a & 0x40fffe) == 0x4204 || (a & 0x40ffff) == 0x4202;
}
static int timeless_in(uint32_t a)
{
	return (a & 0x40fffc) == 0x4214 || ((a & 0x40fffc) == 0x2134 && (a & 3) != 3);
}
static void put_port(uint32_t a, uint8_t v)
{
	sn.mdr = v;
	if (a & 0x4000)
		cpu_reg_write(a & 0xffff, v);
	else
		b_write(a & 0xff, v);
}
static uint8_t get_port(uint32_t a) { return sn.mdr = a & 0x4000 ? cpu_reg_read(a & 0xffff) : (uint8_t)ppu_read(a & 0x3f); }
/* an access to something that is no plain memory, or 16 bits in two pages */
static uint32_t in(uint32_t a, unsigned n)
{
	uint32_t to = a & 0x1fff;

	if (timeless_in(a) && (n == 1 || timeless_in(a + 1))) {
		none[to] = get_port(a);
		if (n == 2)
			none[to + 1] = get_port(a + 1);
		st.cy -= 6 * n;
		return (uint32_t)(uintptr_t)none;
	}
	before();
	if (sound_port(a, n)) {
		sn.mdr = none[to] = apu_read(a & 3);
		waits(a, 1, none + to);
		return (uint32_t)(uintptr_t)none;
	}
	sn.mdr = last_byte(a);
	a &= 0xffffff;
	none[to] = bus_read(a);
	if (n == 2)
		none[to + 1] = bus_read(second(a));
	after(a, n, touches(a & 0xffff, n, 0x4210, 0x4211));
	if (the_chips(a) && chip->silent) {
		for (unsigned i = 0; i < n; i++) {
			unsigned k = 0;

			while (k < 4 && chip_said.said[k].a != a + i)
				k++;
			chip_said.said[k < 4 ? k : chip_said.last++ & 3] = (chip_byte_t){ a + i, none[to + i] };
		}
		if (!new_map)
			waits(a, n, none + to);
	} else if (!(a & 0x400000) && ((a & 0xffc0) == 0x2140 || (a & 0xffff) == 0x4210 || (a & 0xffff) == 0x4212))
		waits(a, n, none + to);
	return (uint32_t)(uintptr_t)none;	/* and no clocks: they are counted already */
}
/* The instruction at st.pc has begun a multiplication or a division, which goes on by one bit in each cycle.  If only
 * simple instructions follow until it is over, and nothing happens in that time, nobody sees that it is over at once. */
static FAR void math_ahead(void)
{
	static const uint8_t bytes[16] = { 1, 0, 2, 0, 2, 2, 2, 0, 1, 2, 1, 1, 3, 3, 3, 0 };	/* of what cycles() knows */
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = op[0], modes = st.t >> CPU_STRIDE;
	int count = 0, time = 0;

	if (((o & 0xfc) != 0x8c && o != 0x9c) || (st.pc & 0x1fff) >= 0x1fc0)	/* STY STA STX STZ with 16 bits, STA with 24 */
		return;
	op += o == 0x8f ? 4 : 3;
	while (count < sn.math_left) {
		int k;

		o = op[0];
		if (o == 0xc2 || o == 0xe2) {		/* REP SEP */
			if (op[1] & 0x0c)
				return;
			modes = o == 0xe2 ? modes | (op[1] >> 4 & 3) : modes & ~(op[1] >> 4 & 3u);
			count += 3;
			time += (int)st.c2 + 6;
			op += 2;
		} else if ((k = cycles(op, modes, &time))) {
			count += k;
			op += (o & 0x1f) == 9 || o == 0xa2 || o == 0xa0 || o == 0xe0 || o == 0xc0 ?
				3 - (modes >> ((o & 0x1f) == 9) & 1) : bytes[o & 15];
		} else {				/* perhaps the one that asks: its fourth cycle does that */
			if ((o & 0x1c) != 0x0c || (o & 3) == 3 || o == 0x4c || o == 0x6c || count + 4 < sn.math_left)
				return;
			break;
		}
	}
	if (nothing_waits_but_math() && ((!ONE_BY_ONE && calm_here()) || quiet(1) > time + LONGEST))	/* HDMA does not look at it */
		while (sn.math_left)
			math_cycle();
}
static uint32_t out(uint32_t a, uint32_t v, unsigned n, int down)
{
	a &= 0xffffff;
	asked.pc = 0;
	if (timeless_out(a) && (n == 1 || timeless_out(a + 1))) {
		if (down)
			put_port(a + 1, (uint8_t)(v >> 8));
		put_port(a, (uint8_t)v);
		if (n == 2 && !down)
			put_port(a + 1, (uint8_t)(v >> 8));
		st.cy -= 6 * n;
		return (uint32_t)(uintptr_t)none;
	}
	before();
	if (sound_port(a, n)) {
		sn.mdr = (uint8_t)v;
		apu_write(a & 3, (uint8_t)v);
		return (uint32_t)(uintptr_t)none;
	}
	if ((a & 0x40ffc0) == 0x2100 && !down && (a & 63) + n <= 0x33) {	/* the picture chip without 2133, in the same way */
		pass(6);
		ppu_write(a & 63, sn.mdr = (uint8_t)v);
		left = (int32_t)st.cy - 6;
		if (n == 2) {
			pass(6);
			ppu_write((a & 63) + 1, sn.mdr = (uint8_t)(v >> 8));
			left -= 6;
		}
		st.cy = (uint32_t)left;
		return (uint32_t)(uintptr_t)none;
	}
	if (down)
		bus_write(second(a), (uint8_t)(v >> 8));
	bus_write(a, (uint8_t)v);
	if (n == 2 && !down)
		bus_write(second(a), (uint8_t)(v >> 8));
	if (sn.math_left)
		math_ahead();
	after(a, n, touches(a & 0xffff, n, 0x4200, 0x4200) || touches(a & 0xffff, n, 0x4203, 0x4203) || touches(a & 0xffff, n, 0x4206, 0x420c) ||
		    touches(a & 0xffff, n, 0x2133, 0x2133));
	if (touches(a & 0xffff, n, 0x420d, 0x420d))
		speed(page_clocks[(st.pb << 16 | ((st.pc - st.pcb) & 0xffff)) >> 13]);
	return (uint32_t)(uintptr_t)none;
}
static uint32_t cpu_in(uint32_t a) { return in(a, 1); }
static uint32_t cpu_in2(uint32_t a) { return in(a, 2); }
static uint32_t cpu_out(uint32_t a, uint32_t v) { return out(a, v, 1, 0); }
static uint32_t cpu_out2(uint32_t a, uint32_t v) { return out(a, v, 2, 0); }
static uint32_t cpu_down2(uint32_t a, uint32_t v) { return out(a, v, 2, 1); }

static void cpu_frame(void)
{
	if (!may_run())
		c_steps();
	if (sn.frame_done)
		return;
	asked.pc = 0;
	st.stop = 0;
	to_raw();
	spin();
	((void (*)(struct cpu_mips *))(uintptr_t)(tables + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
}
