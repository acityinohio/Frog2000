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
 * What costs most here is not the work but the way: the console's cache holds 16 KiB of code, and what is needed after some
 * thousand other instructions has to come from the memory again.  So what comes in every line, or some hundred times in a
 * picture, has a short straight way of its own, and all else is far from it: cpu_late() for HDMA, get() and put() for the
 * ports.  And what nobody can notice before a certain moment is left until then: the moments of a chip that does not
 * interrupt the program, and lines in which HDMA only counts, which the assembly does alone.
 *
 * Many games wait most of the time, in loops of a few instructions.  When it is certain that the next rounds of a loop
 * will be the same as this one until something happens, they are over at once: wait().  In the same way math_ahead() ends a
 * multiplication or division whose result nobody asks for too early.  test/programs.sh compares all of this, and test/sa1.sh
 * with a chip that runs ahead.
 *
 * DMA and HDMA come between two instructions.  So before HDMA the assembly needs no care: it runs until the clock of HDMA has
 * passed, and cpu_late() does HDMA and lets it go on, without taking the registers out of theirs.
 *
 * Three known differences: a program that runs on over the end of one memory into another one without a jump, at 1FFF,
 * 7FFF or FFFF: the assembly reads on in the first one.  A JSR (a,X) whose stack lies over its own last byte: the
 * assembly has read that byte before it writes to the stack.  And a jump to where no memory answers: the simple version
 * reads the last byte that was on the bus there, but the assembly does not leave that one behind.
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
static void cpu_c(void), cpu_late(void), cpu_free(void), put(uint32_t a, uint8_t v);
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
	st.f_late = (uint32_t)(uintptr_t)cpu_late;
	st.f_free = (uint32_t)(uintptr_t)cpu_free;
	st.time = (uint32_t)(uintptr_t)longest_of;
	st.hard = NEAR;
	cpu_longest(longest_of);
	return 1;
}
uint32_t cpu_tables(void) { return tables; }
static uint16_t guard;			/* pages of the work RAM in which HDMA will find its bytes: see foresee() */
static uint32_t place(const uint8_t *p, unsigned i)
{
	uint32_t a = (uint32_t)(uintptr_t)p;

	/* memory is told from the rest by the upper bit, which all addresses of the console have */
	return p && page_mask[i] == 0x1fff && !(a & 0x1fff) && a >> 31 ? a | page_clocks[i] : 0;
}
enum { GUARDS = 0x7e0000 >> 13 };
static void math_forget(void), loops_forget(void);
static uint8_t new_map;			/* the program may lie somewhere else now: st.pc must be made anew */
static void cpu_map(uint32_t first, uint32_t last)
{
	new_map = 1;
	math_forget();
	first &= ~3u;
	last |= 3;
	for (unsigned i = first; i <= last; i++) {
		map[i] = place(rd_page[i], i);
		map[i + 2048] = i - GUARDS < 16 && guard >> (i - GUARDS) & 1 ? 0 : place(wr_page[i], i);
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
	math_forget();
}
static void cpu_clocks(void)			/* only they have changed */
{
	math_forget();
	loops_forget();
	for (unsigned i = 1024; i < 2048; i++) {
		if (map[i])
			map[i] = (map[i] & ~15u) | page_clocks[i];
		if (map[i + 2048])
			map[i + 2048] = (map[i + 2048] & ~15u) | page_clocks[i];
	}
}

/* ---------------------------------------------------------------- time */

/* The lines of this picture, or more if it is in one behind them: interlace can go off in line 262, which only that has */
static int32_t all_lines(void) { return 1 + (sn.v > (int)last_line() ? sn.v : (int32_t)last_line()); }
/* clocks for the processor (without the pause for the memory) until line v, clock h; rather some too few */
static int32_t until(int v, int h)
{
	int lines = v - sn.v;

	if (lines < 0 || (!lines && h <= sn.h))
		lines += all_lines();
	return lines * 1364 + h - sn.h - 40 * (lines + (h >= 532) - (sn.h >= sn.refresh)) - 8;
}
/* Can the chip in the cartridge interrupt the program at the moment that it has asked for?  If not, nobody notices the
 * moment before he asks the chip: then it may come after some more instructions, or lines */
static int chip_asks(void) { return sn.chip_waits && (!chip->asks || chip->asks()); }
static int32_t chip_in(void)		/* until then; rather some too few */
{
	int32_t in = (int32_t)(sn.chip_at - sn.clock), at = sn.h + in;

	return in < 8 ? 0 : in - 8 - 40 * ((at >= 532 ? (at - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh));
}
/* The next event of those that the program must not run past.  After an interrupt has come it sees it with the last cycle of an
 * instruction: so that instruction is done alone, by once().  The same with the end of the picture */
static FAR int32_t hard_in(int irq)
{
	int end = (int)vblank_line();
	int32_t n;

	if (sn.frame_done)			/* an instruction with a long DMA can end well after the start of line 225 */
		return 0;
	if (sn.v == end && sn.h <= H_NMI)	/* also when 2133 has made this line the first one of the blank after it began */
		return 0;
	n = sn.v < end ? until(end, 0) : sn.vblank ? 1 << 28 : until(sn.v + 1, 0);
	if (irq && chip_asks())
		n = least(n, chip_in());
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
/* clocks for the processor until the next line comes to HDMA */
static int32_t to_hdma(void)
{
	return sn.h < H_HDMA ? H_HDMA - sn.h - (sn.h < sn.refresh ? 40 : 0) : 1364 - sn.h + H_HDMA - 40;
}
/* HDMA, and its beginning in line 0, come between two instructions, whenever that is.  Perhaps some clocks too few */
static int32_t soft_in(void)
{
	if (sn.vblank) {
		int lines = all_lines() - sn.v, late = sn.h >= sn.refresh;

		return sn.v < vblank_line() ? 1 << 28 : 1324 * lines - (sn.v <= 240 ? 4 : 0) + 40 * late - sn.h + H_HDMA_INIT;
	}
	if (!sn.v && sn.h < H_HDMA_INIT)
		return H_HDMA_INIT - sn.h;
	return hdma_active() ? to_hdma() : 1 << 28;
}
static int32_t quiet(int irq) { return least(soft_in(), hard_in(irq)); }	/* and before that nothing happens */

/* ---------------------------------------------------------------- the registers, here and there */

/* irq: are interrupts allowed? */
static int nothing_waits_but_math(int irq)
{
	return !(bus_wanted() | sn.nmi_edge | sn.nmi_seen | sn.irq_seen | (irq && irq_waits()));
}
static int nothing_waits(int irq) { return !sn.math_left && nothing_waits_but_math(irq); }
static int calm_here(void) { return calm_now() && sn.v < calm; }	/* and in the next line, too */
static int allowed(void) { return !(st.ifl & FI); }
static uint8_t chip_hard;		/* the chip may interrupt the program: its moment must not come too late */
/* HDMA that is still to come stops the processor for a time that its tables tell, and nobody sees its bytes before he asks a
 * port or the picture is over.  So the assembly takes only the time, line after line, and the bytes come when sn goes there:
 * pass_calm().  For that nobody may write to them, or to the tables, before.  In ROM they are safe.  The work RAM from 2000 on
 * is guarded: its map says that C has to write to these pages, and put() looks whether it is one of these places.  Only
 * another entry of a table makes another time.  Before a byte changes that is only for a port, HDMA of the lines until now
 * comes, and the list stays: spoils().  The first 8 KiB cannot be guarded, as the assembly goes there without a map: HDMA
 * that finds something there comes at its time. */
enum { BYTES, ENTRIES, MIXED };
static struct { uint32_t from, size; uint8_t what, lane; } kept[16];	/* places in the work RAM */
static unsigned keeps;
static uint8_t entry_at[8][LINES * 5 / 8 + 2];	/* MIXED: a bit for each byte of the table of this lane, 1 where an entry begins */
static uint8_t spoilt;			/* so often it was in vain in this picture */
static void guard_pages(unsigned on)
{
	on &= ~(unsigned)guard;
	guard = (uint16_t)(guard | on);
	for (unsigned i = 0; on; i++, on >>= 1)
		if (on & 1)
			for (unsigned n = 0; n < VIEWS; n++)
				((uint32_t *)(void *)(uintptr_t)(tables + 0x40000 + n * 0x4000))[2048 + GUARDS + i] = 0;
}
static void unforeseen(void)
{
	pay();
	hdma.known = hdma.all = hdma.slots = hdma.waits = 0;
	keeps = 0;
}
static FAR void guard_none(void)
{
	unsigned was = guard;

	guard = 0;
	unforeseen();
	for (unsigned i = 0; i < 16; i++)
		if (was >> i & 1)
			for (unsigned n = 0; n < VIEWS; n++)
				((uint32_t *)(void *)(uintptr_t)(tables + 0x40000 + n * 0x4000))[2048 + GUARDS + i] = place(sn.wram + i * 0x2000, GUARDS + i);
}
/* somebody writes to a page that is guarded: is it a place that HDMA still needs? */
static int needed(uint32_t at)
{
	for (unsigned i = 0; i < keeps; i++)
		if (at - kept[i].from < kept[i].size)
			return 1;
	return 0;
}
/* so many bytes from there on, up or down, are none of these; bytes: or only for a port */
static uint32_t unneeded(uint32_t at, int up, int bytes)
{
	uint32_t n = 8192;

	for (unsigned i = 0; i < keeps; i++) {
		uint32_t to = up ? kept[i].from - at : at + 1 - kept[i].from - kept[i].size;

		if (bytes && kept[i].what == BYTES)
			continue;
		if (at - kept[i].from < kept[i].size)
			return 0;
		n = to < n ? to : n;
	}
	return n;
}
/* a place that HDMA still needs is about to change, and sn is up to date.  1: the list is void */
static FAR int spoils(uint32_t at)
{
	pay();
	for (unsigned i = 0; i < keeps; i++) {
		uint32_t k = at - kept[i].from;

		if (k < kept[i].size && (kept[i].what == ENTRIES || (kept[i].what == MIXED && entry_at[kept[i].lane][k >> 3] >> (k & 7) & 1))) {
			spoilt++;
			hdma.skip = 1;
			unforeseen();
			return 1;
		}
	}
	return 0;
}
/* C itself writes there, not the assembly */
static void cpu_writes(uint32_t a, uint8_t v)
{
	a -= 0x7e0000;
	if (guard && a < sizeof(sn.wram) && sn.wram[a] != v && needed(a))
		spoils(a);
}
/* what is at p stays as it is, or is guarded */
static int safe(const uint8_t *p)
{
	uint32_t at = (uint32_t)(p - sn.wram);

	return at - 0x2000 < sizeof(sn.wram) - 0x2000 || at >= sizeof(sn.wram) + sizeof(sn.sram) + sizeof(sn.chip);
}
static unsigned keep(const uint8_t *from, const uint8_t *to, unsigned what, unsigned lane)
{
	uint32_t at = (uint32_t)(from - sn.wram), size = (uint32_t)(to - from);

	if (at >= sizeof(sn.wram) || !size)
		return 0;
	kept[keeps].from = at;
	kept[keeps].what = (uint8_t)what;
	kept[keeps].lane = (uint8_t)lane;
	kept[keeps++].size = size;
	return (2u << ((at + size - 1) >> 13)) - (1u << (at >> 13));
}
/* waits: the program does nothing but wait for an interrupt.  Then nobody writes, and all memory is safe until look_ahead() comes again */
static FAR void foresee(int32_t n, int waits)
{
	uint8_t *takes = hdma_takes;
	struct head *head = hdma_heads;
	int32_t later = -1;			/* the last line in which a lane behind this one is at work */
	unsigned pages = 0;

	unforeseen();
	hdma.skip = 8;
	n = least(n, LINES);
	if (spoilt > 8 || !hdma_ready())
		return;
	hdma_even();
	hdma.at = hdma.slots = 0;
	memset(takes, 2 + hdma.n, (size_t)n);
	for (struct lane *l = hdma_lane + hdma.n; l-- > hdma_lane; ) {
		const uint8_t *table = l->table, *data = l->bank == STANDS ? table : l->data, *low = NULL, *high = NULL;
		unsigned lines = l->lines, transfer = l->transfer, bytes = l->bytes;
		int fixed = waits || safe(table), both = fixed && l->bank == STANDS;
		uint8_t *entries = both ? memset(entry_at[l - hdma_lane], 0, sizeof(entry_at[0])) : NULL;
		int32_t over = LINES;

		l->from = NEVER;
		l->head = l->look = fixed ? NULL : head;
		for (int32_t i = 0;;) {			/* an entry, or what is left of it */
			int32_t end = i + ((lines - 1) & 0x7f), k = i + !transfer, to = lines > 0x80 ? end : i;

			if (k <= to && k < n) {
				const uint8_t *from = data;
				int is_safe = waits || safe(data), slot = l->from != NEVER;

				data += (uint32_t)(to - k + 1) * bytes;
				if (is_safe) {
					if ((uint32_t)(from - sn.wram) < sizeof(sn.wram)) {	/* others can be in the ROM */
						low = !low || from < low ? from : low;
						high = data > high ? data : high;
					}
				} else if (!slot && (hdma.slots == SLOTS || (uint32_t)(from - sn.wram) >= 0x2000))
					n = k;
				else if (!slot) {
					slot = 1;
					l->from = (uint8_t)k;
					l->slot = (uint8_t)hdma.slots++;
					for (int32_t c = 0; c < n; c++)
						hdma_seen[c][l->slot] = 0;
				}
				if (l->sets) {			/* only as long as it writes the same to 2133 */
					n = is_safe ? n : k;
					for (int32_t c = k; c <= to && c < n; c++)
						n = from[(uint32_t)(c - k) * bytes + l->sets - 1] == sn.reg[0x33] ? n : c;
				}
				to = least(to, n - 1);
				for (; k <= to; k++, from += bytes) {
					takes[k] = (uint8_t)(takes[k] + bytes);
					if (slot)
						hdma_seen[k][l->slot] = (uint32_t)(uintptr_t)from;
				}
			}
			if (end >= n)
				break;
			if (l->bank == STANDS)		/* the next one is read in the last line of this one */
				table = data;
			lines = table[0];
			if ((uint32_t)(l->end - table) < 8 + (l->bank == STANDS ? hdma_need(lines, bytes) : 0) ||
			    head >= hdma_heads + HEADS - 8) {
				n = end;
				break;
			}
			if (both)
				entries[(table - l->table) >> 3] |= (uint8_t)(1 << ((table - l->table) & 7));
			if (!fixed) {
				*head++ = (struct head){ table, (uint8_t)end, { table[0], table[1], table[2] } };
				takes[end] |= LOOK;
			}
			if (!lines) {			/* it ends: see hdma_ends() */
				if (l->bank != STANDS)
					takes[end] = (uint8_t)(takes[end] + (later < end ? 1 : 2));
				data = table += 3;
				over = end;
				while (++end < n)
					takes[end]--;
				break;
			}
			if (l->bank == STANDS)
				data = ++table;
			else {
				data = in_one(l->bank | table[1] | (uint32_t)table[2] << 8, hdma_need(lines, bytes));
				if (!data) {
					n = end;
					break;
				}
				takes[end] = (uint8_t)(takes[end] + 2);
				table += 3;
			}
			transfer = 1;
			i = end + 1;
		}
		later = later < over ? over : later;
		if (!fixed)
			(head++)->p = NULL;
		if (l->bank != STANDS && low)
			pages |= keep(low, high, l->sets ? ENTRIES : BYTES, 0);
		if (fixed)
			pages |= keep(l->table, both ? data : table, both && !l->sets ? MIXED : ENTRIES, (unsigned)(l - hdma_lane));
	}
	n = least(n, later + 1);
	if (n < 2 || (hdma.moves && sn.chip_waits)) {	/* the chip can take something away */
		hdma.slots = 0;
		return;
	}
	if (!waits)
		guard_pages(pages & ~1u);
	hdma.waits = (uint8_t)waits;
	hdma.known = hdma.all = n;
	hdma.skip = 0;
}
/* How long may the assembly run?  Until HDMA has just begun, if nothing that it must not run past comes soon after that: then
 * st.near is below 0, and it leaves as soon as st.cy is.  Or until something comes that must not fall into an instruction:
 * then st.cy is LONGEST less than there is time, and from there on it asks for each instruction whether there is time for that
 * one.  If the pauses of the next lines are known, the assembly takes them by itself, st.counts of them; and if something comes
 * before the pause after them that it must not run past, it goes over to the second way with the last one: st.then */
static int32_t counts, then;		/* what st.counts and st.then were when sn was up to date */
static uint8_t last;			/* once(): the clocks of the last cycle of an instruction that is done alone, 0: not now */
static uint8_t waits;			/* the program does nothing but wait for an interrupt */
static void count(int32_t n, int32_t more)
{
	st.counts = (uint32_t)(counts = n);
	st.then = (uint32_t)(then = more);
}
enum { PAUSE = 600 };				/* of HDMA: rather more than eight channels with four bytes and a new entry each */
/* The pauses of so many lines at most, and nothing hard comes in one of them */
static FAR void count_lines(int32_t lines, int32_t soft, int32_t hard)
{
	int32_t n, next;

	if (!hdma.known) {
		if (hdma.skip && !waits)
			hdma.skip--;
		else if (lines > 2)
			foresee(lines, waits);
	}
	n = least(least(hdma.known, lines), (hard - soft - PAUSE + 1324) / 1324);
	if (n <= 0)
		return;
	next = soft + 1324 * n;
	count(n, hard <= next + 2 * LONGEST ? least(next, hard) - LONGEST - next + 1 : 0);
	st.takes = (uint32_t)(uintptr_t)(hdma_takes + (hdma.all - hdma.known));
	st.seen = hdma.slots ? (uint32_t)(uintptr_t)hdma_seen[hdma.all - hdma.known] : 0;
	st.slots = (uint32_t)hdma.slots;
}
static FAR void look_ahead(int irq)
{
	st.near = NEAR;
	last = 0;
	count(0, 0);
	chip_hard = irq && chip_asks();
	if (waits | hdma.waits)
		unforeseen();
	if (guard && (sn.vblank || !hdma_active()))
		guard_none();
	if (!nothing_waits(irq))
		left = -LONGEST;
	else {
		int32_t soft = soft_in(), hard = hard_in(irq);

		if (hard > soft + 2 * LONGEST && !ONE_BY_ONE) {
			int lines = sn.vblank || !hdma_active() || !calm_now() ? 0 : calm - sn.v + (sn.h < H_HDMA);

			left = soft - 1;
			st.near = ~0u;
			if (lines > 0)
				count_lines(lines, soft, hard);
		} else
			left = least(soft, hard) - LONGEST;
	}
	st.base = sn.clock + (uint32_t)left;
	st.cy = (uint32_t)left;
}
static int time_for(unsigned op) { return (int32_t)st.near < 0 || left + NEAR >= longest_of[op]; }
static void from_raw(ref_t *c) { raw_get(&st, c); }
static void speed(uint32_t clocks) { raw_speed(&st, clocks); }
static void to_raw(void)
{
	raw_put(&st, &sn.cpu, map, (uint32_t)(uintptr_t)sn.wram, tables);
	new_map = 0;
}
/* the assembly has counted some lines of HDMA: gives their clocks */
static FAR int32_t counted(void)
{
	int32_t n = counts - (int32_t)st.counts, more = then - (int32_t)st.then;

	counts = (int32_t)st.counts;
	then = (int32_t)st.then;
	hdma_counted = n;
	return 1324 * n + more;
}
/* The assembly has come to st.cy: the machine goes there, too */
static FAR void catch_up(void)
{
	int32_t n = left - (int32_t)st.cy;

	left = (int32_t)st.cy;
	if (counts != (int32_t)st.counts)
		n += counted();
	if (left < 0)				/* HDMA is due before this instruction is over: here in sn, not in the assembly */
		count(0, 0);
	if (sn.h + n < sn.next && !sn.joy_busy) {
		sn.clock += (uint32_t)n;
		sn.h += n;
	} else
		pass_long(n);
}
/* the assembly shall leave before the next instruction, with all registers: cpu_c() */
static FAR void leave(void)
{
	catch_up();
	st.near = NEAR;
	count(0, 0);
	left = -100 * LONGEST;
	st.cy = (uint32_t)left;
}
/* A chip that takes memory away and gives it back mostly does not touch the one that the program lies in */
static int still_there(void)
{
	uint32_t e = map[(st.pb << 16 | ((st.pc - st.pcb) & 0xffff)) >> 13];

	return !((e ^ st.pc) & ~8191u) && e & CODE && (e & 15) == st.spd ? !(new_map = 0) : 0;
}
/* the clocks of the cycle that the next instruction begins with: a chip may have put other memory there just now, or taken it away */
static FAR unsigned next_speed(void)
{
	uint32_t a = st.pb << 16 | ((st.pc - st.pcb) & 0xffff);

	return rd_page[a >> 13] ? page_clocks[a >> 13] : clocks(a);
}
static inline unsigned speed_now(void) { return new_map || !st.pcb ? next_speed() : st.spd; }
/* The chip has asked for something, or something else has */
static FAR void again(void)
{
	catch_up();
	chip_asked = 0;
	if (new_map && !still_there())
		leave();
	else
		look_ahead(allowed());
}

/* ---------------------------------------------------------------- between two instructions */

/* the program goes on there.  0: not in the assembly */
static int go_to(uint32_t at)
{
	uint32_t e = map[at >> 13];

	st.pb = at >> 16;
	if (!(e & CODE)) {			/* the assembly looks at the byte at st.pc before it leaves: any one that is there */
		st.pc = tables + (at & 0xffff);
		st.pcb = 0;
		return 0;
	}
	st.pc = (e & ~8191u) | (at & 8191);
	st.pcb = st.pc - (at & 0xffff);
	st.jb = at & 0x8000 ? st.pcb : 0;
	if ((e & 15) != st.spd)
		speed(e & 15);
	return 1;
}
/* the look at the interrupts before the last cycle of an instruction: cycle() */
static void look(int irq)
{
	sn.nmi_seen = sn.nmi_edge;
	sn.irq_seen = irq && irq_waits();
}
static uint8_t vector(uint32_t a)
{
	int other = chip && chip->vector ? chip->vector(a) : -1;

	return other < 0 ? rd_page[7][a & page_mask[7]] : (uint8_t)other;
}
/* the interrupt that was seen begins, as in ref_interrupt().  0: C goes on, cycle by cycle, if a multiplication or division does, too */
static FAR int enter(void)
{
	uint8_t *s = (uint8_t *)(uintptr_t)st.sp;
	uint32_t from = (uint16_t)st.sp, pc = st.pc - st.pcb, a = sn.nmi_seen ? 0xffea : 0xffee, at;

	if (sn.math_left || from < 8 || from > 0x1fff || !st.pcb || (new_map && !still_there()) || (!rd_page[7] && !(chip && chip->vector && chip->vector(a) >= 0)))
		return 0;
	if (sn.nmi_seen)
		sn.nmi_seen = sn.nmi_edge = 0;
	s[0] = (uint8_t)st.pb;
	s[-1] = (uint8_t)(pc >> 8);
	s[-2] = (uint8_t)pc;
	s[-3] = raw_flags(&st);
	st.sp -= 4;
	st.ifl = FI;
	pass_long((int32_t)st.spd + 6 + 4 * 8 + page_clocks[7]);
	at = vector(a);
	look(0);
	pass(page_clocks[7]);
	return go_to(at | (uint32_t)(sn.mdr = vector(a + 1)) << 8);
}
/* What the last cycle of the instruction at st.pc is */
enum { NO, IDLE, FETCH, STACK, DP, DPX, DPY, SREL, ABS, ABSX, ABSY, LONG, LONGX, BRANCH, OUT = 16, BOTH = 32 };
static const uint8_t last_of[256] = {
#define ROW(o, k) \
	[o + 0x05] = DP | k, [o + 0x09] = FETCH, [o + 0x0d] = ABS | k, [o + 0x0f] = LONG | k, [o + 0x15] = DPX | k, \
	[o + 0x19] = ABSY | k, [o + 0x1d] = ABSX | k, [o + 0x1f] = LONGX | k, [o + 0x03] = SREL | k
	ROW(0x00, 0), ROW(0x20, 0), ROW(0x40, 0), ROW(0x60, 0), ROW(0x80, OUT), ROW(0xa0, 0), ROW(0xc0, 0), ROW(0xe0, 0),
#define TWICE(o) [o] = DP | BOTH, [o + 0x08] = ABS | BOTH, [o + 0x10] = DPX | BOTH, [o + 0x18] = ABSX | BOTH
	TWICE(0x06), TWICE(0x26), TWICE(0x46), TWICE(0x66), TWICE(0xc6), TWICE(0xe6),
	[0x04] = DP | BOTH, [0x14] = DP | BOTH, [0x0c] = ABS | BOTH, [0x1c] = ABS | BOTH,
	[0x64] = DP | OUT, [0x74] = DPX | OUT, [0x9c] = ABS | OUT, [0x9e] = ABSX | OUT,
	[0x84] = DP | OUT, [0x86] = DP | OUT, [0x8c] = ABS | OUT, [0x8e] = ABS | OUT, [0x94] = DPX | OUT, [0x96] = DPY | OUT,
	[0x24] = DP, [0x34] = DPX, [0x2c] = ABS, [0x3c] = ABSX,
	[0xa0] = FETCH, [0xa2] = FETCH, [0xa4] = DP, [0xa6] = DP, [0xac] = ABS, [0xae] = ABS, [0xb4] = DPX, [0xb6] = DPY,
	[0xbc] = ABSX, [0xbe] = ABSY, [0xc0] = FETCH, [0xc4] = DP, [0xcc] = ABS, [0xe0] = FETCH, [0xe4] = DP, [0xec] = ABS,
	[0x10] = BRANCH, [0x30] = BRANCH, [0x50] = BRANCH, [0x70] = BRANCH, [0x90] = BRANCH, [0xb0] = BRANCH, [0xd0] = BRANCH,
	[0xf0] = BRANCH, [0x80] = IDLE, [0x82] = IDLE, [0x4c] = FETCH, [0x5c] = FETCH,
	[0x20] = STACK, [0x22] = STACK, [0x60] = IDLE, [0x6b] = STACK,
	[0x18] = IDLE, [0x38] = IDLE, [0xb8] = IDLE, [0xd8] = IDLE, [0x78] = IDLE, [0xc2] = IDLE, [0xe2] = IDLE, [0xea] = IDLE,
	[0xeb] = IDLE, [0x0a] = IDLE, [0x1a] = IDLE, [0x2a] = IDLE, [0x3a] = IDLE, [0x4a] = IDLE, [0x6a] = IDLE, [0x88] = IDLE,
	[0xc8] = IDLE, [0xca] = IDLE, [0xe8] = IDLE, [0x8a] = IDLE, [0x98] = IDLE, [0x9a] = IDLE, [0xa8] = IDLE, [0xaa] = IDLE,
	[0xba] = IDLE, [0x9b] = IDLE, [0xbb] = IDLE, [0x1b] = IDLE, [0x3b] = IDLE, [0x5b] = IDLE, [0x7b] = IDLE,
	[0x48] = STACK, [0x5a] = STACK, [0xda] = STACK, [0x08] = STACK, [0x0b] = STACK, [0x8b] = STACK, [0x4b] = STACK,
	[0x68] = STACK, [0x7a] = STACK, [0xfa] = STACK, [0xab] = STACK, [0x2b] = STACK, [0xf4] = STACK, [0x62] = STACK
#undef ROW
#undef TWICE
};
/* its clocks, 0: not known */
static FAR unsigned last_cycle(void)
{
	const uint8_t *pc = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = pc[0], how = last_of[o], here = pc[1] | (unsigned)pc[2] << 8, on;
	uint32_t a = 0, r, w;

	switch (how & 15) {
	case NO: return 0;
	case IDLE: return (o & 0xdf) == 0xc2 && here & 0x0c ? 0 : 6;	/* REP or SEP of more than the usual flags */
	case FETCH: return st.spd;
	case STACK: return 8;
	case BRANCH:
		on = o >> 6 == 0 ? st.nz >> 31 : o >> 6 == 1 ? st.vf >> 31 : o >> 6 == 2 ? st.cf : (!st.nz || st.nz & 1);
		return on == (o >> 5 & 1) ? 6 : st.spd;
	case DP: a = (st.d + pc[1]) & 0xffff; break;
	case DPX: a = (st.d + pc[1] + st.x) & 0xffff; break;
	case DPY: a = (st.d + pc[1] + st.y) & 0xffff; break;
	case SREL: a = (st.sp + pc[1]) & 0xffff; break;
	case ABS: a = st.db + here; break;
	case ABSX: a = st.db + here + st.x; break;
	case ABSY: a = st.db + here + st.y; break;
	case LONG: a = here | (uint32_t)pc[3] << 16; break;
	case LONGX: a = (here | (uint32_t)pc[3] << 16) + st.x; break;
	}
	r = map[a >> 13 & 2047];
	w = map[(a >> 13 & 2047) + 2048];
	if ((a & 0x1fff) == 0x1fff || (how & BOTH && !(r && w)))
		return 0;
	r = how & OUT ? w : r;
	if (chip && r && (a & 0xfe0000) != 0x7e0000 && (a & 0x40e000) && chip_asks() && (int32_t)(sn.chip_at - sn.clock) <= LONGEST)
		return 0;			/* the chip may change what is there before that cycle */
	return r ? r & 15 : clocks(a);			/* a port: C takes the look, too, before() */
}
/* The next event comes while the instruction at st.pc runs, or may do so.  The assembly does this one and leaves:
 * cpu_late() then takes the look that comes before the last cycle.  0: C has to do it */
/* the last instruction of a picture leaves its last byte on the bus, for the state */
static int last_of_all(void) { return !sn.vblank && sn.h > 1100 && (sn.v == vblank_line() - 1 || sn.v >= last_line()); }
static uint8_t was_allowed;		/* were interrupts allowed before? */
enum { LOOKED = 255 };			/* what "last" is when the look was taken already */
static FAR int once(void)
{
	unsigned clocks;

	if (ONE_BY_ONE || sn.math_left || last_of_all() || !(clocks = last_cycle()))
		return 0;
	last = (uint8_t)clocks;
	was_allowed = (uint8_t)allowed();
	st.near = ~0u;
	count(0, 0);
	st.cy = 0;
	left = 0;
	return 1;
}
static FAR void before(void)		/* that cycle, in which this instruction asks a port, or writes there */
{
	last = LOOKED;
	catch_up();
	look(was_allowed);
}
static FAR void once_over(void)
{
	uint32_t clocks = last;

	last = 0;
	if (clocks == LOOKED) {
		catch_up();
		return;
	}
	st.cy += clocks;
	catch_up();
	look(was_allowed);
	st.cy -= clocks;
	catch_up();
}
/* sn is up to date, and an instruction is over: DMA, interrupts.  0: C goes on, or the picture is over */
static FAR int go_on(void)
{
	do {
		if (sn.frame_done)
			return 0;
		while (bus_wanted()) {			/* HDMA can come just when DMA is over */
			others(speed_now());
			if (sn.frame_done)
				return 0;
		}
	} while (sn.nmi_seen | sn.irq_seen && enter());
	if (sn.nmi_seen | sn.irq_seen || !st.pcb || (new_map && !still_there()))
		return 0;
	chip_asked = 0;
	look_ahead(allowed());
	return time_for(*(const uint8_t *)(uintptr_t)st.pc) || once();
}

/* ---------------------------------------------------------------- loops that only wait */

/* A program that waits asks the same place again and again.  Its loop is read once, by learn(), and kept: the clocks of a round,
 * where in it the instructions begin, and for each place that it asks what the answer has to be so that it goes on.  As
 * long as the answers are like that, wait() goes over many rounds at once, also with HDMA in them; and at last it asks itself, so
 * that the program finds the answer that ends the loop at its first question, and at the right clock. */
enum { LOOP_MOST = 8, PLACES = 3 };
enum { MEMORY, THE_CHIP, SOUND, BLANK, NMI };		/* whom it asks: NMI is 4210, which stays as it is until line 225 */
enum { AS_IT_IS, A_IS_MASK, A_IS_VALUE, BY_A = 2 };
struct loop {
	uint32_t key, t, db, d;		/* the instruction that asks, or the complement of one that comes next; the modes and the speed */
	const uint32_t *code;		/* the program, if it can change */
	uint32_t was[6];
	uint32_t size;			/* bytes to be looked at */
	uint8_t n, asks;		/* instructions in a round, 0: no such loop; whom */
	uint8_t me, places, conds, bits;	/* the place that the instruction asks; those of 4212 that it looks at; BY_A: and those in A */
	int16_t round, start;		/* clocks; after so many it is where a round is like the next one */
	int16_t at[LOOP_MOST + 1];	/* where the instructions begin that come after the question */
	struct { uint32_t a; const uint8_t *p; uint8_t wide; } place[PLACES];
	struct { uint16_t flip, mask; uint8_t place, how, zero; } cond[4];
};
static struct loop loops[160], odd;	/* odd: what cpu_round() has found, which knows all instructions, but takes much longer */
static struct { uint16_t at; uint8_t later; } no_loop[128];	/* places where none was found; after so many times odd_loop() may try */
static uint8_t *odd_here;		/* it shall be tried before the next instruction; the times until then for this place */
static uint8_t not_yet;			/* so many lines later the assembly shall ask again whether the program waits: idles() */
static uint32_t asked;			/* the last instruction that asked a port */
static uint32_t wai_at;			/* the last WAI that the assembly has left to C */
static struct dry_chip chip_said;	/* a place is 0 if there is none: 00:0000 is never the chip's */

static void loops_forget(void) { memset(loops, 0, sizeof(loops)); }
static void cpu_new(void)			/* a state was loaded, or there is another cartridge, perhaps without a chip */
{
	loops_forget();
	memset(no_loop, 0, sizeof(no_loop));
	memset(&chip_said, 0, sizeof(chip_said));
	wai_at = asked = 0;
	odd_here = NULL;
	guard = 0;
}
/* those of a question, and behind them the others: their key is a complement, and so no address of the console */
static struct loop *loop_at(uint32_t key)
{
	uint32_t k = key ^ key >> 7 ^ (st.db >> 16) * 5 ^ st.d >> 7;

	return &loops[key >> 31 ? k & 127 : 128 + (k & 31)];
}
static int is_loop(const struct loop *l, uint32_t key) { return l->key == key && l->t == (st.t | st.spd) && l->db == st.db && l->d == st.d; }
/* in the direct page 16 bits stay in bank 0; the assembly goes on into bank 1, where the same WRAM is */
static uint32_t second(uint32_t a) { return (a + 1) & 0xffffff; }
/* an address where only a chip in the cartridge can answer */
static int the_chips(uint32_t a)
{
	return chip && !rd_page[a >> 13] && (a & 0x400000 || !((a & 0xff00) == 0x2100 || (a & 0xfc00) == 0x4000));
}

/* an instruction of a loop: what it takes and what it changes, and whether it can leave the loop */
enum { RA = 1, RX = 2, RY = 4, RNZ = 8, RV = 16, RC = 32 };
struct step { uint8_t reads, writes, leaves, clocks; };
/* From this instruction on: does a round set all that it changes before it takes it, or leaves the loop?  Then it makes no
 * difference how many rounds there were before */
static int clean(const struct step *s, unsigned n, unsigned from)
{
	unsigned old = 0;

	for (unsigned i = 0; i < n; i++)
		old |= s[i].writes;
	for (unsigned i = 0; i < n && old; i++) {
		const struct step *is = &s[(from + i) % n];

		if (is->reads & old || is->leaves)
			return 0;
		old &= ~(unsigned)is->writes;
	}
	return 1;
}
/* bytes of those instructions that learn() knows, else 0.  narrow: A has 8 bits */
static unsigned length(unsigned o, unsigned narrow)
{
	switch (o) {
	case 0xea: return 1;
	case 0xa5: case 0xa6: case 0xa4: case 0x24: case 0xc5: return 2;
	case 0x10: case 0x30: case 0x50: case 0x70: case 0xd0: case 0xf0: return 2;
	case 0x29: case 0x89: case 0xa9: case 0xc9: return narrow ? 2 : 3;
	case 0xad: case 0xae: case 0xac: case 0x2c: case 0xcd: return 3;
	case 0xaf: case 0xcf: return 4;
	default: return 0;
	}
}
/* is op a branch back, or a jump, to an instruction that is not behind me and not far? */
static const uint8_t *goes_back(const uint8_t *op, const uint8_t *me)
{
	const uint8_t *to;

	if ((op[0] & 0x1f) == 0x10 || op[0] == 0x80)
		to = op + 2 + (int8_t)op[1];
	else if (op[0] == 0x4c)
		to = (const uint8_t *)(uintptr_t)(st.pcb + op[1] + ((uint32_t)op[2] << 8));
	else
		return NULL;
	return to <= me && me - to < 20 ? to : NULL;
}
/* The loop around the instruction at st.pc.  question: this one has just asked something; else it comes next, and only
 * loops that ask nothing but memory count */
static FAR void learn(struct loop *l, uint32_t key, int question)
{
	enum { INPUT = 9, NUMBER, UNKNOWN };
	const uint8_t *pc = (const uint8_t *)(uintptr_t)st.pc, *op = pc, *from = NULL;
	unsigned modes = st.t >> CPU_STRIDE, narrow = modes & 2, n, me = 0, last, i;
	unsigned a_from = INPUT, a_mask = 0, a_is = 0;		/* A: a place & a_mask, or a number, or what it was before the loop */
	unsigned zero = UNKNOWN, flip = 0, zmask = 0, how = AS_IT_IS, minus = UNKNOWN, top = 0, over = UNKNOWN, over_top = 0;	/* the flags, too */
	unsigned writes = 0, input = 0;
	struct step s[LOOP_MOST];

	memset(l, 0, sizeof(*l));
	l->key = key;
	l->t = st.t | st.spd;
	l->db = st.db;
	l->d = st.d;
	l->me = PLACES;
	for (i = 0; i < LOOP_MOST && !(from = goes_back(op, pc)); i++) {
		unsigned size = length(op[0], narrow);

		if (!size)
			return;
		op += size;
	}
	if (!from || op + 3 - from > 21 || ((uintptr_t)from ^ (uintptr_t)(op + 3)) & ~8191u)
		return;
	if ((uintptr_t)(from - cart.rom) >= cart.size) {	/* a program in RAM can be another one the next time */
		l->code = (const uint32_t *)((uintptr_t)from & ~(uintptr_t)3);
		l->size = ((uintptr_t)op + 3 - (uintptr_t)l->code + 3) & ~3u;
		memcpy(l->was, l->code, l->size);
	}
	last = 0;
	for (n = 0, op = from; !last; n++) {
		unsigned o = op[0], size = length(o, narrow), acc, wide, number = op[1] | (narrow ? 0 : (unsigned)op[2] << 8), full = narrow ? 0xff : 0xffff;
		struct step *is = &s[n];
		uint32_t a;

		if (n == LOOP_MOST)
			return;
		if (op == pc)
			me = n + 1;
		if (op > pc && !me)
			return;
		*is = (struct step){ 0, 0, 0, (uint8_t)(size * st.spd) };
		if (o == 0x80 || o == 0x4c || (o & 0x1f) == 0x10) {
			unsigned who, set = o >> 5 & 1, mask = o >= 0xd0 ? zmask : o >= 0x50 ? over_top : top;

			last = goes_back(op, pc) == from;
			is->clocks = (uint8_t)(o == 0x4c ? 3 * st.spd : 2 * st.spd + (last ? 6 : 0));
			if (o == 0x80 || o == 0x4c) {
				if (!last)
					return;
				size = 2;
			} else {
				who = o >= 0xd0 ? zero : o >= 0x90 ? UNKNOWN : o >= 0x50 ? over : minus;
				if (who >= PLACES || l->conds == 4 || (!last && (int8_t)op[1] < 0) || (l->asks == NMI && mask != 0x80))
					return;
				l->cond[l->conds].place = (uint8_t)who;
				l->cond[l->conds].how = (uint8_t)(o >= 0xd0 ? how : AS_IT_IS);
				l->cond[l->conds].flip = (uint16_t)(o >= 0xd0 ? flip : 0);
				l->cond[l->conds].mask = (uint16_t)mask;
				l->cond[l->conds++].zero = (uint8_t)((set == last) == (o >= 0xd0));
				is->reads = o >= 0x50 && o < 0x90 ? RV : RNZ;
				is->leaves = 1;
			}
			op += size;
			continue;
		}
		op += size;
		if (o == 0xea) {
			is->clocks = (uint8_t)(st.spd + 6);
			continue;
		}
		if (o == 0xa9) {
			is->writes = RA | RNZ;
			a_from = NUMBER;
			a_is = number;
			zero = minus = UNKNOWN;
			continue;
		}
		if (o == 0x29 || o == 0x89 || o == 0xc9) {
			is->reads = RA;
			is->writes = o == 0x29 ? RA | RNZ : o == 0xc9 ? RNZ | RC : RNZ;
			if (a_from >= PLACES)
				return;
			zero = a_from;
			how = AS_IT_IS;
			flip = o == 0xc9 ? number : 0;
			zmask = o == 0xc9 ? a_mask : a_mask & number;
			if (flip & ~zmask)
				return;
			if (o == 0x29) {
				a_mask = zmask;
				minus = zero;
				top = zmask & (full + 1) >> 1;
				if (!top)
					minus = UNKNOWN;
			} else if (o == 0xc9)
				minus = UNKNOWN;
			continue;
		}
		/* it asks a place */
		op -= size;
		if (l->places == PLACES)
			return;
		acc = o == 0xa5 || o == 0xad || o == 0xaf || o == 0x24 || o == 0x2c || o == 0xc5 || o == 0xcd || o == 0xcf;
		wide = !(modes & (acc ? 2 : 1));
		full = wide ? 0xffff : 0xff;
		i = l->places++;
		if (size == 2) {
			a = (st.d + op[1]) & 0xffff;
			is->clocks = (uint8_t)(is->clocks + st.pen);
		} else
			a = op[1] | (uint32_t)op[2] << 8 | (size == 4 ? (uint32_t)op[3] << 16 : st.db);
		op += size;
		is->clocks = (uint8_t)(is->clocks + ((rd_page[a >> 13] ? page_clocks[a >> 13] : clocks(a)) << wide));
		if (question && me == n + 1)
			l->me = (uint8_t)i;
		l->place[i].a = a;
		l->place[i].wide = (uint8_t)wide;
		if ((a & 0x1fff) == 0x1fff && wide)
			return;
		if (rd_page[a >> 13]) {
			if (page_mask[a >> 13] != 0x1fff)
				return;
			l->place[i].p = rd_page[a >> 13] + (a & 0x1fff);
			if (chip && (uint32_t)(l->place[i].p - sn.wram) >= sizeof(sn.wram))	/* it can change there, or go away */
				return;
		} else {
			unsigned whom = (a & 0x40ffc0) == 0x2140 ? SOUND : (a & 0x40ffff) == 0x4212 ? BLANK : (a & 0x40ffff) == 0x4210 ? NMI :
				the_chips(a) && chip->silent ? THE_CHIP : MEMORY;

			/* two questions: only what a chip said to the other one is known here */
			if (whom == MEMORY || (l->asks && (l->asks != whom || whom != THE_CHIP)) || (wide && (whom >= BLANK || (a & 0xffff) == 0x217f)))
				return;
			l->asks = (uint8_t)whom;
		}
		if (o == 0x24 || o == 0x2c || o == 0xc5 || o == 0xcd || o == 0xcf) {
			is->reads = RA;
			is->writes = o & 1 ? RNZ | RC : RNZ | RV;
			zero = a_from == INPUT || a_from == NUMBER ? i : UNKNOWN;
			zmask = full;
			flip = 0;
			how = AS_IT_IS;
			if (a_from == INPUT)
				how = o & 1 ? A_IS_VALUE : A_IS_MASK;
			else if (o & 1)
				flip = a_is;
			else
				zmask = a_is & full;
			input |= a_from == INPUT;
			minus = over = o & 1 ? UNKNOWN : i;
			top = (full + 1) >> 1;
			over_top = top >> 1;
			continue;
		}
		if (acc) {
			a_from = i;
			a_mask = full;
		}
		is->writes = (uint8_t)((acc ? RA : (o & 7) == 6 ? RX : RY) | RNZ);
		zero = minus = i;
		flip = 0;
		how = AS_IT_IS;
		zmask = full;
		top = (full + 1) >> 1;
	}
	if (!me-- || (question ? !l->asks || l->me == PLACES : l->asks))
		return;
	for (i = 0; i < n; i++)
		writes |= s[i].writes;
	if (input && writes & RA)		/* it is another A in the next round */
		return;
	for (i = 0; !clean(s, n, (me + i) % n); i++) {
		if (i + 1 == n || question)
			return;
		l->start = (int16_t)(l->start + s[(me + i) % n].clocks);
	}
	if (i)
		return;
	for (i = 0; i < n; i++) {
		l->at[i] = l->round;
		l->round = (int16_t)(l->round + s[(me + (unsigned)question + i) % n].clocks);
	}
	l->at[n] = l->round;
	for (i = 0; i < l->conds; i++)
		l->bits |= (uint8_t)(l->places > 1 || l->cond[i].how == A_IS_VALUE ? 0xc1 : l->cond[i].how == A_IS_MASK ? BY_A : l->cond[i].mask);
	l->n = (uint8_t)n;
}
static inline int other_words(const uint32_t *was, const uint32_t *now, unsigned n)
{
	for (; n; n--)
		if (*was++ != *now++)
			return 1;
	return 0;
}
static int changed_code(const struct loop *l) { return l->code && other_words(l->was, l->code, l->size >> 2); }
/* what the chip said there the last time; -1: not known */
static int32_t chip_said_at(uint32_t a)
{
	for (unsigned k = 0; k < 4; k++)
		if (chip_said.said[k].a == a)
			return chip_said.said[k].is;
	return -1;
}
static void remember(uint32_t a, uint32_t v)
{
	unsigned k = 0;

	while (k < 4 && chip_said.said[k].a != a)
		k++;
	chip_said.said[k < 4 ? k : chip_said.last++ & 3] = (chip_byte_t){ a, (uint8_t)v };
}
/* What does place i of the loop say, when the one that was asked last says v?  -1: not known */
static inline int32_t answer(const struct loop *l, unsigned i, uint32_t v)
{
	const uint8_t *p = l->place[i].p;
	int32_t low, high = 0;

	if (i == l->me)
		return (int32_t)v;
	if (p)
		return p[0] | (l->place[i].wide ? p[1] << 8 : 0);
	if (l->asks != THE_CHIP || (low = chip_said_at(l->place[i].a)) < 0 || (l->place[i].wide && (high = chip_said_at(second(l->place[i].a))) < 0))
		return -1;
	return low | high << 8;
}
/* Does the loop go on then? */
static int holds(const struct loop *l, uint32_t v)
{
	for (unsigned i = 0; i < l->conds; i++) {
		uint32_t mask = l->cond[i].mask, flip = l->cond[i].flip;
		int32_t is = answer(l, l->cond[i].place, v);

		if (l->cond[i].how == A_IS_MASK)
			mask &= st.a;
		else if (l->cond[i].how == A_IS_VALUE)
			flip = st.a;
		if (is < 0 || ((((uint32_t)is ^ flip) & mask) == 0) != l->cond[i].zero)
			return 0;
	}
	return 1;
}
/* what it asks the chip for, and gets each time.  0: not all is known */
static int from_chip(const struct loop *l, uint32_t v)
{
	unsigned n = 0;

	if (l == &odd)				/* cpu_round() has said it */
		return 1;
	for (unsigned i = 0; i < l->places; i++) {
		int32_t is = answer(l, i, v);

		if (l->place[i].p)
			continue;
		for (unsigned k = 0; k <= l->place[i].wide; k++) {
			if (is < 0 || n == 4)
				return 0;
			chip_said.used[n++] = (chip_byte_t){ (l->place[i].a + k) & 0xffffff, (uint8_t)(is >> 8 * k) };
		}
	}
	chip_said.n = n;
	return 1;
}
/* so long these bits of 4212 stay as they are, in lines that are like each other */
static int32_t blank_stays(int32_t most, unsigned bits)
{
	int32_t n = sn.vblank ? least(most, until(0, 0)) : most;

	if (bits & 0x40)
		n = sn.h < H_OVER ? until(sn.v, H_OVER) : sn.h < H_BLANK ? until(sn.v, H_BLANK) : until(sn.v + 1, H_OVER);
	if (!(bits & 1))
		return n;
	if (sn.joy_busy)
		n = least(n, sn.joy_end - 40);		/* perhaps the pause for the memory comes in this time */
	else if (sn.nmitimen & 1 && sn.v == vblank_line() && sn.h < H_JOY)
		n = least(n, until(sn.v, H_JOY));
	return n;
}
/* For how many clocks from now on, up to most, will all answers surely be v, or what else goes with it?  In that time nothing else
 * happens but HDMA */
static int32_t stays(const struct loop *l, uint32_t v, int32_t most, unsigned bits)
{
	if (most <= 0)
		return 0;
	switch (l->asks) {
	case THE_CHIP: return !from_chip(l, v) ? 0 : least(most, (int32_t)chip->silent(chip_said.used, chip_said.n, (uint32_t)most) - 1);
	case SOUND:				/* counts from the last question, and runs ahead: nobody may say anything to it now */
		apu_read(0);
		if (l != &odd && l->place[l->me].wide && ((unsigned)apu_read(l->place[l->me].a & 3) ^ v) & 0xff)
			return 0;		/* it has changed since then: the second byte came a cycle later */
		return least(most, (int32_t)apu_silent((uint32_t)most));
	case BLANK: return least(most, blank_stays(most, bits));
	case NMI: return v & 0x80 ? 0 : most;	/* the question has taken it back */
	default: return most;
	}
}
/* how many of these clocks the processor has: not those of the pauses for the memory */
static int32_t ours(int32_t n)
{
	int32_t end = sn.h + n;

	return n - 40 * ((end >= 532 ? (end - 532) / 1360 + 1 : 0) - (sn.h >= sn.refresh));
}
/* Goes over whole rounds, for so many clocks.  The pauses of HDMA that is foreseen come between their instructions, as in the
 * assembly */
static void rounds(const struct loop *l, int32_t room)
{
	const int32_t round = l->round;
	int32_t cy = (int32_t)st.cy;

	for (;;) {
		int32_t n = least(cy, room), pause;
		unsigned i = 1;

		n = n < round ? 0 : n - n % round;
		cy -= n;
		room -= n;
		if (!st.counts || !l->n || room < round || (*(uint8_t *)(uintptr_t)st.takes & LOOK && !hdma_as_read((uint8_t *)(uintptr_t)st.takes)))
			break;
		while (l->at[i] <= cy)
			i++;
		pause = *(const uint8_t *)(uintptr_t)st.takes * 8 - (int32_t)((st.base - (uint32_t)(cy - l->at[i])) & 7);
		pause += (int32_t)st.spd - pause % (int32_t)st.spd;
		if (room < round + pause)
			break;
		if (st.seen) {
			uint32_t *seen = (uint32_t *)(uintptr_t)st.seen;

			for (i = 0; i < st.slots; i++)
				if (seen[i])
					memcpy(&seen[i], (const uint8_t *)(uintptr_t)seen[i], 4);
			st.seen += sizeof(hdma_seen[0]);
		}
		st.takes++;
		st.counts--;
		st.base += 1324;
		cy += 1324 - round - pause;
		room -= round + pause;
		if (!st.counts && st.then) {
			cy += (int32_t)st.then;
			st.base += st.then;
			st.then = 0;
			st.near = NEAR;
		}
	}
	st.cy = (uint32_t)cy;
}
/* The assembly is behind the question, which was answered with v, or before the next instruction.  As many rounds as will surely
 * be like this one are over at once, up to what st.cy and st.counts allow: it goes on in the last one, and asks again itself */
static FAR void wait(const struct loop *l, uint32_t v)
{
	int32_t most, same;

	if (ONE_BY_ONE || !holds(l, v))
		return;
	if (l->asks == MEMORY && l->n && calm_here() && !sn.vblank && hdma_active() && (int32_t)st.near < 0 && !then && counts + 2 < calm - sn.v) {
		catch_up();			/* then HDMA can be foreseen, whatever memory it is in */
		waits = 1;
		look_ahead(allowed());
		waits = 0;
	}
	most = (int32_t)st.cy + (l->n ? 1364 * (int32_t)st.counts + (int32_t)st.then : 0);
	/* the chip can put off its moment, if it is told how far it may go */
	if (l->asks == THE_CHIP && chip_hard && !chip->firm && calm_here() && nothing_waits(allowed()))
		most = !sn.vblank && hdma_active() && !snes_hdma_apart(calm - sn.v) ? sn.hdma_due ? 0 : to_hdma() : (calm - sn.v) * 1364 - sn.h;
	if (most < l->round)
		return;
	same = ours(stays(l, v, most, (l->bits & BY_A ? l->bits | st.a : l->bits) & 0xc1));
	if (l->asks == BLANK)			/* its other bits change: it has to ask once more before anybody sees A */
		same -= l->round;
	if (chip_asked)
		again();
	if (same >= l->round && (int32_t)st.cy >= 0)
		rounds(l, same);
}
/* What is not known yet about the instruction at st.pc.  NULL: it is in no loop that learn() knows */
static FAR struct loop *new_loop(uint32_t key, int question)
{
	struct loop is, *l;
	uint32_t at = st.pc;
	unsigned k = (at ^ at >> 5 ^ at >> 9 ^ (unsigned)question << 6) & 127;

	if (no_loop[k].at == (uint16_t)at) {
		if (!no_loop[k].later--)
			odd_here = &no_loop[k].later;
		return NULL;
	}
	learn(&is, key, question);
	if (!is.n && !is.start) {
		no_loop[k].at = (uint16_t)at;
		no_loop[k].later = 8;
		return NULL;
	}
	l = loop_at(key);
	*l = is;
	return l;
}
/* an instruction that may be in a loop has asked at a, and got v */
static FAR uint32_t question(struct loop *l, uint32_t a, unsigned n, uint32_t v)
{
	if (!is_loop(l, st.pc) || changed_code(l))
		l = new_loop(st.pc, 1);
	if ((!l || (l->asks == THE_CHIP && l->places > 1)) && the_chips(a))
		for (unsigned i = 0; i < n; i++)
			remember((a + i) & 0xffffff, v >> 8 * i);
	if (l) {
		if (l->places > 1)		/* the next question may be about another one of them, so ask me, too */
			asked = st.pc + 31;
		wait(l, v);
		return v;
	}
	if (odd_here)
		leave();
	return v;
}
/* the program was near this place a line ago: does it wait for something in memory?  If not, st.later says in how many lines the
 * assembly shall ask again if it is there */
static FAR void idles(void)
{
	struct loop *l = loop_at(~st.pc);
	uint32_t cy = st.cy, lines = st.counts;

	if ((!is_loop(l, ~st.pc) || changed_code(l)) && !(l = new_loop(~st.pc, 0))) {
		if (odd_here) {
			leave();
			return;
		}
	} else if (l->n)
		wait(l, 0);
	else if ((int32_t)st.cy > l->start) {		/* it is in the middle of a round: on to where the next one is as this one */
		left += l->start - 1 - (int32_t)st.cy;
		st.near = ~0u;
		count(0, 0);
		st.cy = (uint32_t)(l->start - 1);
	}
	not_yet = st.cy != cy || st.counts != lines ? 0 : (uint8_t)least(2 * not_yet + 1, 31);
	st.later = not_yet;
}
/* All registers are in c, and up to date: does cpu_round() say that this is a loop that only waits?  Then it goes on in it */
static FAR int odd_loop(const ref_t *c)
{
	const struct pages pages = { rd_page, wr_page, page_mask, page_clocks };
	int32_t round;

	apu_read(0);				/* its ports are what they are now, not at the last question */
	round = cpu_round(c, &pages, &chip_said);
	if (!round || (cpu_rounds.sound && chip_said.n) || round > 32000)
		return 0;
	memset(&odd, 0, sizeof(odd));
	odd.round = (int16_t)round;
	odd.asks = chip_said.n ? THE_CHIP : cpu_rounds.sound ? SOUND : MEMORY;
	if (chip_said.n && !chip->silent)
		return 0;
	if (cpu_rounds.n <= LOOP_MOST && round < 700) {
		for (unsigned i = 0; i < cpu_rounds.n; i++) {
			if (cpu_rounds.begins[i] != st.spd)
				break;
			odd.at[i + 1] = (int16_t)(odd.at[i] + cpu_rounds.step[i]);
			odd.n = (uint8_t)(i + 1 == cpu_rounds.n ? cpu_rounds.n : 0);
		}
	}
	wait(&odd, 0);
	return 1;
}
/* could this be such a loop?  A branch back is near */
static int looks(void)
{
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;

	if (last || !st.pcb)
		return 0;
	for (unsigned i = 0; i < 6; i++)
		if (((op[i] & 0x1f) == 0x10 || op[i] == 0x80) && op[i + 1] >= 0xf0 && op[i + 1] < 0xfe)
			return 1;
	return 0;
}

/* ---------------------------------------------------------------- moves of a block */

/* MVN and MVP from plain memory, or from a chip that waits: many bytes at once, or as many as a chip takes before something
 * else comes.  0: C has to do it */
static FAR int block_move(const uint8_t *op)
{
	int up = op[0] == 0x54, alone = !time_for(op[0]), each;	/* alone: something comes in the time of this byte */
	uint32_t src = map[(uint32_t)op[2] << 3 | (st.x & 0xffff) >> 13], dst = map[2048 + ((uint32_t)op[1] << 3 | (st.y & 0xffff) >> 13)];
	uint32_t a = st.t >> CPU_STRIDE & 2 ? st.a | st.b : st.a, x = st.x, y = st.y, n = a + 1, bank = (uint32_t)op[1] << 16;
	uint32_t code = st.pc & ~8191u, end = (st.pc + 2) & ~8191u;
	const uint8_t *from = (const uint8_t *)(uintptr_t)((src & ~8191u) + (x & 8191));
	uint8_t *to;
	unsigned step = up ? 1 : 0xffff;

	if (st.t >> CPU_STRIDE & 1 || (alone && last_of_all()) ||
	    (map[(st.pb << 16 | ((st.pc - st.pcb + 2) & 0xffff)) >> 13] & ~8191u) != end)
		return 0;
	n = (uint32_t)least((int32_t)n, up ? 8192 - (int32_t)(x & 8191) : (int32_t)(x & 8191) + 1);
	n = (uint32_t)least((int32_t)n, up ? 8192 - (int32_t)(y & 8191) : (int32_t)(y & 8191) + 1);
	if (!dst && guard && (bank & 0xfe0000) == 0x7e0000) {
		uint32_t at = (bank | y) & 0x1ffff, most = unneeded(at, up, 0);

		if (!most && (most = unneeded(at, up, 1)) != 0) {
			catch_up();
			pay();
		}
		if (!most) {
			spoilt++;
			guard_none();
			look_ahead(allowed());
			return 1;
		}
		n = (uint32_t)least((int32_t)n, (int32_t)most);
		dst = place(sn.wram + (at & ~8191u), (bank | y) >> 13);
	}
	if ((dst & ~8191u) == code || (dst & ~8191u) == end)	/* over itself */
		return 0;
	if (!src) {
		src = (uint32_t)op[2] << 16 | x;
		if (alone || !dst || !the_chips(src) || !chip->still)
			return 0;
		catch_up();
		if (!(from = chip->still(up ? src : src + 1 - n, n)))
			return 0;
		from += up ? 0 : n - 1;
		src = clocks(src);
	}
	if (dst) {
		int32_t time = (int32_t)st.cy;

		each = (int)(3 * st.spd + (src & 15) + (dst & 15) + 12);
		n = (uint32_t)least((int32_t)n, (int32_t)st.near < 0 ? time / each + 1 : (time + NEAR) / each);
		if (alone) {
			n = 1;
			chip_asked = 1;
			st.cy -= (uint32_t)each - 6;
			catch_up();
			look(allowed());
			st.cy -= 6;
		} else
			st.cy -= n * (uint32_t)each;
		to = (uint8_t *)(uintptr_t)((dst & ~8191u) + (y & 8191));
		x = up ? x + n : x - n;
		y = up ? y + n : y - n;
		a -= n;
		if (up)
			while (n--)
				*to++ = *from++;
		else
			while (n--)
				*to-- = *from--;
	} else {
		if (!the_chips(bank | y))
			return 0;
		chip_asked = 0;
		do {
			st.cy -= 3 * st.spd + (src & 15);
			put(bank | y, *from);
			chip_asked |= (uint8_t)alone;
			from += up ? 1 : -1;
			x = (x + step) & 0xffff;
			y = (y + step) & 0xffff;
			a = (a - 1) & 0xffff;
			if (chip_asked) {		/* the look before the last cycle can see its interrupt already */
				st.cy -= 6;
				catch_up();
				look(allowed());
				st.cy -= 6;
				if (a == 0xffff)
					break;
				catch_up();		/* mostly it only wants to run at another time */
				if (sn.frame_done | sn.nmi_seen | sn.irq_seen | new_map || bus_wanted())
					break;
				alone = chip_asked = 0;
				look_ahead(allowed());
			} else
				st.cy -= 12;
		} while (a != 0xffff && --n && the_chips(bank | y) &&
			 ((int32_t)st.near < 0 ? (int32_t)st.cy >= 0 : (int32_t)st.cy + NEAR >= longest_of[op[0]]));
	}
	st.x = x & 0xffff;
	st.y = y & 0xffff;
	if (st.t >> CPU_STRIDE & 2) {
		st.a = a & 0xff;
		st.b = a & 0xff00;
	} else
		st.a = a & 0xffff;
	st.db = bank;
	if ((a & 0xffff) == 0xffff)
		st.pc += 3;
	return 1;
}

/* ---------------------------------------------------------------- what the assembly calls */

/* RTI, as in ref_step().  0: C has to do it */
static FAR int back(void)
{
	const uint8_t *s = (const uint8_t *)(uintptr_t)st.sp;
	uint32_t a = st.t >> CPU_STRIDE & 2 ? st.a | st.b : st.a, p = s[1];

	if ((uint16_t)st.sp > 0x1ffb || p & FD)
		return 0;
	st.sp += 4;
	st.a = p & FM ? a & 0xff : a;
	st.b = a & 0xff00;
	if (p & FX) {
		st.x &= 0xff;
		st.y &= 0xff;
	}
	st.nz = (p & FN ? 1u << 31 : 0) | (p & FZ ? 1 : 2);
	st.vf = p & FV ? 1u << 31 : 0;
	st.cf = p & FC;
	st.ifl = p & FI;
	st.t = (st.t & ~(3u << CPU_STRIDE)) | (p >> 4 & 3) << CPU_STRIDE;
	pass_long((int32_t)st.spd + 2 * 6 + 3 * 8);
	look(allowed());
	pass(8);
	sn.mdr = s[4];				/* perhaps it is the last instruction of the picture */
	go_to((uint32_t)s[4] << 16 | (uint32_t)s[3] << 8 | s[2]);
	return 1;
}
/* can the assembly do what comes next for this processor, if it has the time? */
static int fits(const ref_t *c)
{
	return !(c->e | c->waiting | c->stopped | (c->p & FD) | sn.math_left) && c->s >= 0x20 && c->s <= 0x1fff &&
	       map[((uint32_t)c->pb << 16 | c->pc) >> 13] & CODE;
}
/* Instructions in C, at least one, until the assembly can go on.  0: the picture is over */
static FAR int by_hand(void)
{
	if (hdma.waits)
		unforeseen();
	do {
		do {
			if (sn.cpu.waiting && !irq_waits() && nothing_waits(0)) {	/* WAI: many cycles at once */
				int32_t n = quiet(1) - 1;

				if (n >= 6)
					pass_long(n - n % 6);
			}
			step();
			if (sn.frame_done)
				return 0;
		} while (!fits(&sn.cpu));
		to_raw();
		if (go_on())
			return 1;
		from_raw(&sn.cpu);
	} while (!sn.frame_done);
	return 0;
}
/* WAI, and an interrupt is there that is not allowed: it goes on at once, and perhaps does so all the time */
static int idle_wai(void)
{
	uint32_t was = wai_at;

	wai_at = st.pc;
	if (st.pc != was || !irq_waits())
		return 0;
	from_raw(&sn.cpu);
	return odd_loop(&sn.cpu);
}
/* something happens soon, or the next instruction is rare */
static FAR void cpu_c(void)
{
	uint8_t *try = odd_here;
	uint32_t was = st.was;

	if (last && !st.pcb)				/* it has jumped to where the assembly cannot go */
		once_over();
	last = 0;
	catch_up();
	odd_here = NULL;
	st.was = st.pc;
	if (st.pcb && !new_map && !(st.ifl & FD) && !sn.frame_done) {
		const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
		int o = sn.math_left || bus_wanted() ? -1 : op[0];

		if (try && o >= 0) {
			from_raw(&sn.cpu);
			look_ahead(allowed());
			if (nothing_waits(allowed()) && odd_loop(&sn.cpu))
				*try = 1;
			catch_up();
			o = -1;
		}
		if (o == 0x40 && back()) {
			if (go_on()) {
				if (looks())
					idles();
				return;
			}
		} else if (o == 0x58) {			/* CLI: after the look */
			pass_long((int32_t)st.spd);
			look(allowed());
			pass(6);
			sn.mdr = 0x58;
			st.ifl &= ~(uint32_t)FI;
			st.pc++;
			if (go_on())
				return;
		} else if ((o == 0x54 || o == 0x44) && block_move(op)) {
			if (!chip_asked)
				return;
			catch_up();
			if (go_on())
				return;
		} else {
			if (o == 0xcb && time_for(0xcb) && idle_wai())
				catch_up();
			else if ((o < 0 || !time_for((unsigned)o)) && go_on()) {
				if (st.pc - was + 9 < 18 && !last)
					idles();
				return;
			}
		}
	}
	from_raw(&sn.cpu);
	st.stop = sn.frame_done || !by_hand();
	if (!st.stop && looks())
		idles();
}
/* interrupts are allowed again */
static void cpu_free(void) { again(); }
/* The clock of HDMA has passed in one of the usual lines, or an instruction is over that was done alone */
static void cpu_late(void)
{
	uint32_t was = st.was;
	int32_t n;

	if (st.counts && *(uint8_t *)(uintptr_t)st.takes & LOOK && hdma_as_read((uint8_t *)(uintptr_t)st.takes))
		return;
	if (last) {
		once_over();
		if (!go_on())
			leave();
		return;
	}
	catch_up();
	st.was = st.pc;
	if (sn.hdma_due && (n = hdma_now(speed_now())) != 0) {
		if (chip_asked | chip_hard | (sn.v >= calm) | !hdma.skip || !hdma.n) {
			pass(n);
			again();
		} else {			/* the time of HDMA passes together with that of the next instructions */
			hdma.skip--;
			left = to_hdma() - 1;
			st.cy = (uint32_t)(left - n);
			count(0, 0);
		}
	} else if (!go_on()) {
		leave();
		return;
	}
	if (st.pc - was + 9 < 18 && !last)
		idles();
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

/* One byte of an access to something that is no plain memory.  The assembly runs only as long as nothing waits, not even a
 * product, so this does what bus_read() does in less code.  open: the byte that was on the bus before, or -1: the last one of the instruction */
static uint32_t get(uint32_t a, int open)
{
	unsigned o = a & 0xffff;
	int v;

	if (a & 0x400000 || o >= 0x4400 || (o < 0x4000 && (o & 0xff00) != 0x2100)) {
		const uint8_t *p = rd_page[a >> 13];

		st.cy -= p ? page_clocks[a >> 13] : clocks(a);
		catch_up();
		if (p)
			return p[a & page_mask[a >> 13]];
		sn.mdr = (uint8_t)(open >= 0 ? open : last_byte(a));	/* a clock chip gives only a part of the byte */
		v = chip_read(a);
		return (uint32_t)(v >= 0 ? v : sn.mdr);
	}
	st.cy -= o >= 0x4000 && o < 0x4200 ? 12 : 6;
	/* Nobody needs the clock for these, so sn need not be up to date: a product, and 2134-6 */
	if ((o & 0xfffc) == 0x4214)
		return cpu_reg_read(o);
	if (o >= 0x2134 && o < 0x2137) {
		if (hdma.n) {			/* but HDMA can bring the numbers */
			catch_up();
			pay();
		}
		return (uint32_t)ppu_read(o & 0x3f);
	}
	catch_up();
	if ((o & 0xffc0) == 0x2140)
		return apu_read(o & 3);
	sn.mdr = (uint8_t)(open >= 0 ? open : last_byte(a));
	return o & 0x4000 ? cpu_reg_read(o) : b_read(o & 0xff);
}
/* The chip has asked for something in the middle of an instruction that also writes: the look before its last cycle can see it */
static FAR void again_between(void)
{
	if (last_of[*(const uint8_t *)(uintptr_t)st.pc] & BOTH)
		look(allowed());
	again();
}
static uint32_t cpu_in(uint32_t a)
{
	struct loop *l = loop_at(st.pc);
	uint32_t v;

	if (last)
		before();
	v = get(a &= 0xffffff, -1);
	if (!last) {
		if (chip_asked)
			again_between();
		if (l->key == st.pc || asked - st.pc < 32) {
			asked = st.pc;
			v = question(l, a, 1, v);
		} else
			asked = st.pc;
	}
	none[a & 0x1fff] = (uint8_t)v;
	return (uint32_t)(uintptr_t)none;	/* and no clocks: they are counted already */
}
static uint32_t cpu_in2(uint32_t a)
{
	struct loop *l;
	uint32_t v;

	if ((a & 0x40fffd) == 0x4214 && !last) {	/* the result of a calculation: some games ask for it hundreds of times */
		v = a & 2 ? sn.product : sn.quotient;
		st.cy -= 12;
		none[a & 0x1fff] = (uint8_t)v;
		none[(a & 0x1fff) + 1] = (uint8_t)(v >> 8);
		return (uint32_t)(uintptr_t)none;
	}
	l = loop_at(st.pc);
	v = get(a &= 0xffffff, -1);
	if (last)
		before();
	else if (chip_asked)
		look(allowed());		/* the last cycle comes now: an interrupt can be seen before it */
	v |= get(second(a), (int)v) << 8;
	if (!last) {
		if (chip_asked)
			again_between();
		if (l->key == st.pc || asked - st.pc < 32) {
			asked = st.pc;
			v = question(l, a, 2, v);
		} else
			asked = st.pc;
	}
	none[a & 0x1fff] = (uint8_t)v;
	none[(a & 0x1fff) + 1] = (uint8_t)(v >> 8);
	return (uint32_t)(uintptr_t)none;
}
enum { MOVED = 8 };
/* What is known about the instructions behind one that begins a multiplication or a division: see math_path().  Games do that in
 * the same few places again and again, so it is kept, and with it what it hangs on */
struct path {
	uint32_t pc, t, at;
	int32_t time;			/* their clocks, or -1 */
	const uint32_t *code;		/* the program, if it can change, and what it was */
	uint32_t was[6];
	struct { uint32_t low, size; } x, y;	/* the numbers in X and Y with which they stay in the same memory, or at the same port */
};
static struct path paths[16], *path_now;
static const uint8_t *path_low, *path_high;	/* the bytes of the program that were looked at */
static uint8_t path_pushes;			/* a PHA is among them */
/* May an instruction write there while a product is not ready, and nobody can know it by that?  4202 to 4206, numbers for the next
 * one, which begins from nothing; or plain memory, but not near the program, which would be another one then */
static int harmless(uint32_t a, unsigned more)
{
	uint32_t e = map[(a >> 13 & 2047) + 2048];

	if ((a & 0x40fff8) == 0x4200)
		return (a & 7) >= 2 && (a & 7) + more <= 6;
	if ((a & 0xfe0000) == 0x7e0000)			/* HDMA may have something there: see guard */
		e = (uint32_t)(uintptr_t)sn.wram + (a & 0x1e000);
	return e && (e ^ st.pc) & ~8191u && (a & 0x1fff) + more <= 0x1fff;
}
/* an address with an index, X or Y */
static uint32_t with_index(uint32_t a, int is_y, unsigned more)
{
	uint32_t i = is_y ? st.y : st.x, low, high, *low_now = is_y ? &path_now->y.low : &path_now->x.low, *size = is_y ? &path_now->y.size : &path_now->x.size;

	a += i;
	low = i < (a & 0x1fff) ? 0 : i - (a & 0x1fff);
	high = least((int32_t)(i + 0x1fff - more - (a & 0x1fff)), (int32_t)(*low_now + *size));
	if ((a & 0x40e000) == 0x4000)			/* each port is something else */
		low = high = i;
	*low_now = low > *low_now ? low : *low_now;
	*size = high - *low_now;
	return a;
}
/* How many cycles has the instruction at op, if it is a simple one that does not jump, only reads plain memory, and only
 * writes where that is harmless; else 0.  Rather one too few, and rather too much time, which it adds to *time.
 * modes: the number of its table; MOVED: X or Y are no longer what they are in st */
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
	case 0x86: case 0x84: case 0xbc: case 0xbe: case 0x8e: case 0x8c:
		wide = !(modes & 1);
		break;
	case 0x09: case 0x29: case 0x49: case 0x69: case 0x89: case 0xa9: case 0xc9: case 0xe9:
	case 0x05: case 0x25: case 0x45: case 0x65: case 0xa5: case 0xc5: case 0xe5: case 0x24: case 0x85: case 0x64:
	case 0x0d: case 0x2d: case 0x4d: case 0x6d: case 0xad: case 0xcd: case 0xed: case 0x2c: case 0x8d: case 0x9c:
	case 0x1d: case 0x3d: case 0x5d: case 0x7d: case 0xbd: case 0xdd: case 0xfd:
	case 0x19: case 0x39: case 0x59: case 0x79: case 0xb9: case 0xd9: case 0xf9: case 0x99: case 0x9d: case 0x9e:
		wide = !(modes & 2);
		break;
	case 0x48: case 0x68:					/* PHA PLA */
		path_pushes |= o == 0x48;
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
		uint32_t a = st.db + op[1] + ((uint32_t)op[2] << 8), e = map[a >> 13 & 2047], more = 0;
		int indexed = o & 0x10;

		if (o == 0x8d || o == 0x8e || o == 0x8c || o == 0x9c) {
			if (!harmless(a, wide))
				return 0;
			*time += (int)(3 * s + (8u << wide));
			return (int)(4 + wide);
		}
		if (o == 0x99 || o == 0x9d || o == 0x9e) {
			if (modes & MOVED || !harmless(with_index(a, o == 0x99, wide), wide))
				return 0;
			*time += (int)(3 * s + 6 + (8u << wide));
			return (int)(5 + wide);
		}
		if (indexed) {
			if (modes & 1)
				more = 255;
			else if (modes & MOVED)
				return 0;
			else {
				a = with_index(a, (o & 0x1f) == 0x19 || o == 0xbe, 1);
				e = map[a >> 13 & 2047];
			}
			if (!map[(a + more) >> 13 & 2047])
				return 0;
			e |= map[(a + more) >> 13 & 2047];		/* 6 or 8 clocks: 14, if both */
			*time += 6;
		}
		if (!e || !map[a >> 13 & 2047] || (a & 0x1fff) == 0x1fff)
			return 0;
		clocks = 3 * s + ((e & 15) << wide);
		*time += (int)clocks;
		return (int)(4 + wide + (indexed && !(modes & 1)));
	}
	if (o == 0x85 || o == 0x86 || o == 0x84 || o == 0x64 ? !harmless((st.d + op[1]) & 0xffff, wide) : modes & 4)
		return 0;					/* 4: the direct page lies somewhere else; some games put it over these ports */
	*time += (int)(2 * s + st.pen + (8u << wide));
	return (int)(3 + (st.pen != 0) + wide);
}
/* The instruction at st.pc has begun a multiplication or a division, which goes on by one bit in each cycle.  If only
 * simple instructions follow until it is over, nobody sees that it is over at once.  Gives their clocks, or -1.  taken: does a
 * branch jump?  *branches: so many were there */
static int32_t math_path(int left, int taken, int *branches)
{
	static const uint8_t bytes[16] = { 1, 0, 2, 0, 2, 2, 2, 0, 1, 2, 1, 1, 3, 3, 3, 0 };	/* of what cycles() knows */
	static const uint8_t moves[] = { 0xaa, 0xa8, 0xe8, 0xc8, 0xca, 0x88, 0x9b, 0xbb, 0xa2, 0xa0, 0xa6, 0xa4, 0xae, 0xac, 0xbc, 0xbe };	/* X or Y */
	const uint8_t *op = (const uint8_t *)(uintptr_t)st.pc;
	unsigned o = op[0], modes = st.t >> CPU_STRIDE & 7, at = st.pc - st.pcb;
	int count = 0, time = 0;

	if ((st.pc & 0x1fff) >= 0x1fc0)
		return -1;
	if ((o & 0xfc) == 0x8c || o == 0x9c)			/* STY STA STX STZ with 16 bits, STA with 24 */
		op += o == 0x8f ? 4 : 3;
	else if (o == 0x84 || o == 0x85 || o == 0x86 || o == 0x64)	/* and in the direct page */
		op += 2;
	else
		return -1;
	while (count < left) {
		int k;

		o = op[0];
		path_low = op < path_low ? op : path_low;
		path_high = op + 4 > path_high ? op + 4 : path_high;
		/* any instruction can ask, or write to somebody, in its third cycle, those with a longer address in the fourth or fifth */
		if (count + ((o & 0xc) != 0xc ? 3 : (o & 3) != 3 ? 4 : 5) >= left)
			break;
		if (o == 0x6b || o == 0x60) {		/* RTL RTS: and then another one, which needs three, too */
			if (count + 6 + 3 < left)
				return -1;
			time += (int)st.spd + 40;
			break;
		}
		if (o == 0xc2 || o == 0xe2) {		/* REP SEP */
			if (op[1] & 0x0c)
				return -1;
			modes = o == 0xe2 ? modes | (op[1] >> 4 & 3) | MOVED : modes & ~(op[1] >> 4 & 3u);
			count += 3;
			time += (int)st.c2 + 6;
			op += 2;
		} else if ((k = cycles(op, modes, &time))) {
			count += k;
			if (memchr(moves, (int)o, sizeof(moves)))
				modes |= MOVED;
			op += (o & 0x1f) == 9 || o == 0xa2 || o == 0xa0 || o == 0xe0 || o == 0xc0 ?
				3 - (modes >> ((o & 0x1f) == 9) & 1) : (o & 0x1f) == 0x19 ? 3 : bytes[o & 15];
		} else if (o == 0x80 || (o & 0x1f) == 0x10) {	/* a branch */
			if (o != 0x80 && (*branches)++)
				return -1;
			k = o == 0x80 || taken;
			count += 2 + k;
			time += (int)(2 * st.spd) + 6 * k;
			op += 2 + (k ? (int8_t)op[1] : 0);
		} else if (o == 0x4c && ((op[1] | (unsigned)op[2] << 8) ^ at) < 0x8000 && at >= 0x8000) {
			count += 3;
			time += (int)(3 * st.spd);
			op = (const uint8_t *)(uintptr_t)(st.pcb + (op[1] | (uint32_t)op[2] << 8));
		} else
			return -1;
		if (((uint32_t)(uintptr_t)op & 0x1fff) >= 0x1ff8 || (((uint32_t)(uintptr_t)op - st.pcb) ^ at) & 0x8000)
			return -1;			/* perhaps the end of this memory */
	}
	return time;
}
/* looks at them, and fills m; else its time is good */
static FAR void new_path(struct path *m, int left)
{
	int branches = 0;
	int32_t other;

	path_now = m;
	path_low = path_high = (const uint8_t *)(uintptr_t)st.pc;
	m->x.low = m->y.low = 0;
	m->x.size = m->y.size = 0xffff;
	path_pushes = 0;
	m->time = math_path(left, 0, &branches);
	if (m->time >= 0 && branches) {
		branches = 0;
		other = math_path(left, 1, &branches);
		m->time = other < 0 || other > m->time ? other : m->time;
	}
	m->pc = st.pc;
	m->t = st.t;
	m->at = st.db | st.d | st.spd << 24;
	m->code = NULL;
	if (st.pc - (uint32_t)(uintptr_t)cart.rom >= cart.size) {
		m->code = (const uint32_t *)(uintptr_t)(st.pc & ~3u);
		memcpy(m->was, m->code, sizeof(m->was));
		if (path_pushes || path_low < (const uint8_t *)(uintptr_t)st.pc || path_high > (const uint8_t *)m->code + sizeof(m->was))
			m->time = -1;		/* PHA can write there, or not all of it would be compared */
	}
}
static inline int is_path(const struct path *m)
{
	return m->pc == st.pc && m->t == st.t && m->at == (st.db | st.d | st.spd << 24) && st.x - m->x.low <= m->x.size && st.y - m->y.low <= m->y.size &&
	       !(m->code && other_words(m->was, m->code, sizeof(m->was) / 4));
}
/* does HDMA copy the results, when it comes next? */
static FAR int hdma_asks(void)
{
	for (unsigned c = 0, on = hdma.n ? 0 : sn.hdmaen; on; c++, on >>= 1) {	/* hdma.n: all its bytes lie in plain memory */
		const dma_t *d = &sn.dma[c];
		int there = d->param & 0x40;

		if (on & 1 && !((there ? d->ibank : d->bank) & 0x40) && (uint16_t)(0x4217 - (there ? d->count : d->table)) < 8)
			return 1;
	}
	return 0;
}
/* Nobody notices that a calculation is over at once if nothing happens in the time that it takes, or only HDMA, which pauses the processor */
static FAR int unnoticed(int32_t time)
{
	if (!nothing_waits_but_math(allowed()))
		return 0;
	time += LONGEST;
	if (sn.hdmaen && soft_in() <= time) {
		if (hdma_asks())
			return 0;
		time += PAUSE;
	}
	return (calm_here() && !chip_asks()) || hard_in(1) > time;
}
static FAR void math_ahead(void)
{
	struct path m;

	new_path(&m, sn.math_left);
	if (m.time >= 0 && !ONE_BY_ONE && unnoticed(m.time))
		while (sn.math_left)
			math_cycle();
}
static void math_forget(void)
{
	for (unsigned i = 0; i < 16; i++)
		paths[i].pc = 0;
}
/* 4203 or 4206 is written, by an instruction that writes nothing after it.  0: put() has to do it */
static int math(unsigned o, uint8_t v)
{
	struct path *m = &paths[(st.pc ^ st.pc >> 4) & 15];
	int32_t time;

	if (sn.math_left || ONE_BY_ONE)
		return 0;
	if (!is_path(m))
		new_path(m, o == 0x4203 ? 8 : 16);
	if ((time = m->time) < 0)
		return 0;
	/* look_ahead() has left that much room.  More pauses than one that are known: then nothing comes but HDMA, from plain memory */
	if ((int32_t)st.cy + ((int32_t)st.near < 0 ? 0 : NEAR) - 6 <= time + LONGEST && (int32_t)st.counts < 2) {
		catch_up();
		if (!unnoticed(time))
			return 0;
	}
	st.cy -= 6;
	sn.math_b = v;				/* as in cpu_reg_write(), and it is over */
	if (o == 0x4203) {
		sn.math_div = 0;
		sn.math_a = sn.wrmpya;
		sn.quotient = v;
		sn.product = (uint16_t)(sn.math_a * v);
		return 1;
	}
	sn.math_div = 1;
	sn.quotient = v ? sn.dividend / v : 0xffff;
	sn.product = v ? sn.dividend % v : sn.dividend;
	return 1;
}
/* 4202 to 4206: numbers to be multiplied or divided.  0: put() has to do it */
static FAR int numbers(uint32_t a, uint32_t v, int wide)
{
	unsigned o = a & 0xffff;

	if (o == 0x4204 && wide) {
		st.cy -= 12;
		sn.dividend = (uint16_t)v;
		return 1;
	}
	if (o == 0x4202) {
		st.cy -= 6;
		sn.wrmpya = (uint8_t)v;
		if (!wide || math(0x4203, (uint8_t)(v >> 8)))
			return 1;
		st.cy += 6;
		return 0;
	}
	if (o != 0x4206 ? o != 0x4203 : wide && v >> 8 != (sn.htime & 0xff))	/* 4207: nothing happens if that is there already */
		return 0;
	if (!math(o, (uint8_t)v))
		return 0;
	if (wide) {				/* the other byte goes to 4204, or 4207, in the first cycle of those that it takes */
		st.cy -= 6;
		if (o == 0x4203)
			sn.dividend = (uint16_t)((sn.dividend & 0xff00) | v >> 8);
	}
	return 1;
}
static int in_wram(uint32_t a) { return (a & 0xfe0000) == 0x7e0000 && guard; }
/* Most of the rest goes to a page of the work RAM where HDMA will find something, but not here.  0: put() has to do it */
static FAR int beside(uint32_t a, uint32_t v, unsigned n)
{
	uint32_t at = a & 0x1ffff;

	if (at == 0x1ffff)
		return 0;
	for (unsigned i = 0; i < keeps; i++)
		if (at + n - 1 - kept[i].from < kept[i].size + n - 1)
			return 0;
	st.cy -= 8 * n;
	sn.wram[at] = (uint8_t)v;
	if (n > 1)
		sn.wram[at + 1] = (uint8_t)(v >> 8);
	return 1;
}
/* The registers of a chip that rests: some games write a hundred of them in a picture.  0: put() has to do it, also if HDMA is
 * due before that, which could read them */
static inline int at_rest(uint32_t a, uint32_t v, unsigned n)
{
	if ((a & 0x40f000) != 0x3000 || !chip || !chip->at_rest || (int32_t)(st.cy - 6 * n) < 0 || !chip->at_rest(a, v, n))
		return 0;
	st.cy -= 6 * n;
	return 1;
}
/* something that changes what comes next was written */
static FAR void rare_out(uint32_t a, uint8_t v)
{
	unsigned o = a & 0xffff;

	sn.cpu.p = (uint8_t)st.ifl;			/* for the look at the interrupts */
	bus_write(a, v);
	if (sn.math_left)
		math_ahead();
	if (o == 0x420d)
		speed(page_clocks[(st.pb << 16 | ((st.pc - st.pcb) & 0xffff)) >> 13]);
	chip_asked = 1;
}
static void put(uint32_t a, uint8_t v)
{
	unsigned o = a & 0xffff;

	if (a & 0x400000 || o >= 0x4400 || (o < 0x4000 && (o & 0xff00) != 0x2100)) {
		uint8_t *p = wr_page[a >> 13];

		st.cy -= p ? page_clocks[a >> 13] : clocks(a);
		if (guard && (a & 0xfe0000) == 0x7e0000) {
			a &= 0x1ffff;
			if (sn.wram[a] != v && needed(a)) {
				catch_up();
				chip_asked |= (uint8_t)spoils(a);	/* for again() */
			}
			sn.wram[a] = v;
			return;
		}
		catch_up();
		if (p) {
			p[a & page_mask[a >> 13]] = v;
			return;
		}
		chip_write(a, v);
		if (!chip_hard && allowed() && chip_asks())
			chip_asked = 1;
		return;
	}
	if ((o >= 0x4200 && o != 0x4202 && o != 0x4204 && o != 0x4205 && o < 0x4300) || o == 0x2133 || sn.math_left) {
		catch_up();
		left -= (int32_t)clocks(a);
		st.cy = (uint32_t)left;
		rare_out(a, v);
		return;
	}
	st.cy -= o >= 0x4000 && o < 0x4200 ? 12 : 6;
	if (o >= 0x4300) {
		if (!sn.vblank && hdma_active() && hdma_minds(o, v)) {
			catch_up();
			hdma_settle();
			chip_asked = 1;
		}
		cpu_reg_write(o, v);
		return;
	}
	if (o >= 0x4200) {			/* a number to be multiplied or divided */
		cpu_reg_write(o, v);
		return;
	}
	if (o < 0x2180 || o >= 0x2184)		/* else the work RAM: it does not look at the clock */
		catch_up();
	else if (o == 0x2180 && guard && sn.wram[sn.wmadd] != v && needed(sn.wmadd)) {
		catch_up();
		chip_asked |= (uint8_t)spoils(sn.wmadd);
	}
	if (o < 0x2134) {
		pay();
		ppu_write(o & 0x3f, v);
	}
	else if (o < 0x4000)
		b_write(o & 0xff, v);
	else
		cpu_reg_write(o, v);
}
/* The other byte of 16 bits.  If the first one has asked for something: the look before this cycle can see an interrupt */
static void put_too(uint32_t a, uint8_t v)
{
	if (chip_asked) {
		catch_up();
		left -= (int32_t)clocks(a);
		st.cy = (uint32_t)left;
		rare_out(a, v);
	} else
		put(a, v);
}
static uint32_t written(void)			/* the last cycle of the instruction is over, and so DMA comes now */
{
	if (chip_asked && !last) {
		if (sn.dma_on) {
			catch_up();
			others(speed_now());
		}
		again();
	}
	return (uint32_t)(uintptr_t)none;
}
static uint32_t cpu_out(uint32_t a, uint32_t v)
{
	if (last)
		before();
	if ((a & 0x40fff8) == 0x4200 ? numbers(a, v, 0) : at_rest(a, v, 1) || (in_wram(a) && beside(a, v, 1)))
		return (uint32_t)(uintptr_t)none;
	put(a & 0xffffff, (uint8_t)v);
	return written();
}
static uint32_t cpu_out2(uint32_t a, uint32_t v)
{
	if (!last && ((a & 0x40fff8) == 0x4200 ? numbers(a, v, 1) : at_rest(a, v, 2) || (in_wram(a) && beside(a, v, 2))))
		return (uint32_t)(uintptr_t)none;
	put(a &= 0xffffff, (uint8_t)v);
	if (last)
		before();
	put_too(second(a), (uint8_t)(v >> 8));
	return written();
}
static uint32_t cpu_down2(uint32_t a, uint32_t v)	/* the high byte first */
{
	if (!last && in_wram(a) && beside(a, v, 2))
		return (uint32_t)(uintptr_t)none;
	put(second(a & 0xffffff), (uint8_t)(v >> 8));
	if (last)
		before();
	put_too(a & 0xffffff, (uint8_t)v);
	return written();
}

static void cpu_frame(void)
{
	odd_here = NULL;
	last = spoilt = 0;
	st.later = not_yet = 0;
	hdma.skip = 0;
	chip_asked = 0;
	if (fits(&sn.cpu)) {
		to_raw();
		if (!go_on())
			leave();
	} else if (!by_hand())
		return;
	st.stop = 0;
	if (looks())
		idles();
	((void (*)(struct cpu_mips *))(uintptr_t)(tables + (uint32_t)(cpu_mips_run - cpu_mips_tables)))(&st);
}
