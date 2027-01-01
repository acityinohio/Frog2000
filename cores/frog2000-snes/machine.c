/* SPDX-License-Identifier: MIT
 *
 * machine.c: time, the bus, interrupts, DMA and HDMA, the registers of the processor's chip.
 *
 * One bus access of the processor follows the other, and time passes with each of them.  What happens
 * at a certain place in a line (interrupts, the pause for the memory, the end of the line) is done as
 * soon as an access has passed that place.  DMA and HDMA take the bus between two instructions.
 *
 * Sources: Fullsnes ("SNES Timings", "SNES DMA Transfers", "SNES PPU Interrupts", "SNES Maths", "SNES
 * Controllers I/O Ports", "SNES Unpredictable Things", "SNES I/O Map"), Super Famicom Development Wiki
 * ("Timing", "DMA and HDMA", "Memory Mapping").  No source of an emulator was read for it.
 *
 * What the descriptions leave open, and how it is done here:
 * - A byte is read or written at the end of its cycle.
 * - A multiplication and a division show the sum and the rest that they have reached when somebody
 *   reads too early.  The descriptions only say: one bit for each cycle.
 * - The automatic reading of the controllers begins at dot 74.5 of its line, always.
 *
 * And what is simpler here than in the console: there DMA and HDMA stop the processor between two cycles, here between two
 * instructions, so they begin up to one instruction later.  The processor loses the same time.  What a program could see
 * of it: a register that it writes in the very instruction in which HDMA comes is written before HDMA and not after it.
 */
#include <stddef.h>
#include <string.h>
#include "chip.h"

#define FAR __attribute__((noinline))	/* rare, or large: not in the middle of what is done in every line */
#ifndef CPU_ASM
snes_t sn;
#endif
void (*snes_trace)(void);

/* the memory map; more than one only for a chip that takes the program away many times in a picture: snes_map_view() */
enum { VIEWS = 4 };
static struct view {
	uint8_t *rd[2048], *wr[2048];		/* 8 KiB each; NULL: registers, or nothing */
	uint16_t mask[2048];			/* a battery memory of 2 or 4 KiB repeats within them */
} views[VIEWS], *view = views;
static uint8_t view_made[VIEWS];
#define rd_page (view->rd)
#define wr_page (view->wr)
#define page_mask (view->mask)
static uint8_t page_clocks[2048];

static uint8_t bus_read(uint32_t a);
static void bus_write(uint32_t a, uint8_t v);
static void bus_idle(void);
#define BUS_R(a) bus_read(a)
#define BUS_W(a, v) bus_write(a, v)
#define BUS_IDLE() bus_idle()
static uint8_t bus_vector(uint32_t a)		/* of an interrupt: a chip may have its own */
{
	uint8_t v = bus_read(a);
	int other = chip && chip->vector ? chip->vector(a) : -1;

	return other < 0 ? v : (sn.mdr = (uint8_t)other);
}
#define BUS_VECTOR(a) bus_vector(a)
static int irq_waits(void) { return sn.irq_flag | sn.chip_irq; }
#include "cpu.h"

/* ---------------------------------------------------------------- the memory map */

static uint8_t chip_asked;		/* the chip has asked for an interrupt or for time, or has changed the map */

static void cpu_map(uint32_t first, uint32_t last), cpu_clocks(void), cpu_view(unsigned n), cpu_new(void), cpu_writes(uint32_t a, uint8_t v);
static void hdma_moved(void);
static void clocks_of_pages(void)
{
	/* the upper half of the banks from 80 on, and the banks from C0 on, can be fast */
	for (uint32_t i = 0; i < 2048; i++)
		page_clocks[i] = i >= 1024 && i & 0x204 && sn.memsel & 1 ? 6 : 8;
}
static void map_pages(uint32_t first, uint32_t last)
{
	for (uint32_t i = first; i <= last; i++) {
		uint32_t a = i << 13;

		rd_page[i] = cart_place(a, 0);
		wr_page[i] = cart_place(a, 1);
		page_mask[i] = 0x1fff;
		if (cart.sram_size && cart.sram_size < 0x2000 && rd_page[i] == sn.sram)
			page_mask[i] = (uint16_t)(cart.sram_size - 1);
	}
}
void snes_map(void)
{
	memset(view_made, 0, sizeof(view_made));
	cpu_new();
	map_pages(0, 2047);
	clocks_of_pages();
	cpu_map(0, 2047);
}
void snes_map_view(unsigned n)
{
	chip_asked = 1;
	hdma_moved();
	view = &views[n];
	cpu_view(n);
	if (!view_made[n]) {
		map_pages(0, 2047);
		cpu_map(0, 2047);
		view_made[n] = 1;
	}
}
void snes_map_part(uint32_t first, uint32_t last)
{
	chip_asked = 1;
	hdma_moved();
	memset(view_made, 0, sizeof(view_made));
	map_pages(first >> 13, last >> 13);
	cpu_map(first >> 13, last >> 13);
}
static unsigned clocks(uint32_t a)	/* of a page without memory of its own */
{
	unsigned o = a & 0xffff;

	if (a & 0x400000 || o >= 0x6000)
		return page_clocks[a >> 13];
	return o >= 0x4000 && o < 0x4200 ? 12 : 6;
}

/* ---------------------------------------------------------------- time */

/* The shortcuts of the fast version, which are here because they need this file: calm lines, and HDMA and DMA with all bytes at
 * once.  The simple one goes without, so that the comparisons of the two (test/programs.sh) test these, too */
#ifdef CPU_ASM
#define FAST 1
#else
#define FAST 0
#endif

enum { H_NMI = 2, H_OVER = 4, H_HDMA_INIT = 24, H_OAM = 40, H_DRAW = 88, H_JOY = 298, H_BLANK = 1096, H_HDMA = 1112 };

static int line_clocks(void) { return sn.length == 0 ? 1364 : sn.length == 1 ? 1360 : 1368; }
static unsigned vblank_line(void) { return sn.reg[0x33] & 4 ? 240 : 225; }
static unsigned last_line(void)
{
	return (cart.pal ? 311 : 261) + ((sn.reg[0x33] & 1) && !sn.field);
}

unsigned snes_dot(void)		/* two dots of a line take 6 clocks, all others 4 */
{
	int h = sn.h;

	if (sn.length == 1 || h < 1292)
		return (unsigned)h / 4;
	if (h < 1298)
		return 323;
	if (h < 1310)
		return (unsigned)(h - 2) / 4;
	if (h < 1316)
		return 327;
	return (unsigned)(h - 4) / 4;
}

static unsigned hdma_active(void) { return sn.hdmaen & ~sn.hdma_over; }	/* a bit for each channel that is not over for this picture */

/* Up to the end of line "calm", and from line 1 or the second one of the blank on, nothing happens but what happens in every
 * line: the pause for the memory, the line is drawn, HDMA.  And what a chip has asked for, which pass_calm() knows, too.
 * 0: not known.  Whatever changes it calls changed(): a new picture, 2133, 4200, 4207-A */
static int calm;
static int32_t behind;			/* while something happens: sn.h has still to go so far until it is where sn.clock is */
static inline int calm_now(void) { return sn.v && sn.v <= calm; }
static FAR void calm_lines(void)
{
	int last = (int)vblank_line() - 1;

	calm = 0;
	if (!FAST || sn.joy_busy | sn.frame_done)	/* it can be done, and a long DMA goes on */
		return;
	if (sn.vblank) {
		if (sn.v <= last + 1 || sn.v == 240)	/* that line can be a shorter one */
			return;
		last = sn.v < 240 ? 239 : (int)last_line() - 1;
	}
	if (sn.irq_h >= 0) {
		if (!(sn.nmitimen & 0x20))
			return;
		if (sn.vtime + (sn.irq_h > 1350) >= sn.v && sn.vtime <= last)	/* so late in a line it can be the next one: see happens() */
			last = sn.vtime - 1;
	}
	calm = last;
}

/* The next clock of this line at which something happens.  Whatever changes what is asked here calls it again, or changed():
 * a new line, 420C.  The fast version can find an earlier one here, and then nothing happens at it; at the end of a picture it
 * is the right one */
static inline int32_t sooner(int32_t t, int32_t at) { return at > sn.h && at < t ? at : t; }
/* of a calm line, behind clock h, without the chip, and without what can come later: owe() */
static inline int32_t usual(int32_t h)
{
	return h < sn.refresh ? sn.refresh : h < H_HDMA && !sn.vblank && hdma_active() ? H_HDMA : 1364;
}
static void plan_chip(void)
{
	int32_t in = (int32_t)(sn.chip_at - sn.clock) + behind;

	sn.next = sooner(sn.next, sn.h + (in < 1 ? 1 : in > 4000 ? 4000 : in));
}
static inline __attribute__((always_inline)) void plan_all(void)	/* not only what this line has: as the simple version does it in every line */
{
	int32_t t = sooner(line_clocks(), sn.refresh);

	if (sn.irq_h >= 0)
		t = sooner(sooner(t, sn.irq_h), sn.irq_h - line_clocks());
	if (!sn.vblank) {
		t = sooner(t, sn.v ? H_DRAW : H_HDMA_INIT);
		if (sn.hdmaen)
			t = sooner(t, H_HDMA);
	}
	if (sn.v == vblank_line())
		t = sooner(sooner(sooner(t, H_NMI), H_OAM), H_JOY);
	sn.next = t;
	if (sn.chip_waits)
		plan_chip();
}
static FAR void plan(void)
{
	if (!calm_now()) {
		plan_all();
		return;
	}
	sn.next = usual(sn.h);
	if (sn.chip_waits)
		plan_chip();
}
static void changed(void)
{
	calm_lines();
	plan();
}

void snes_chip_at(uint32_t clock)
{
	sn.chip_at = clock;
	sn.chip_waits = chip_asked = 1;
	if (FAST)
		plan_chip();
	else
		plan();
}
void snes_chip_never(void)
{
	sn.chip_waits = 0;
	if (!FAST)
		plan();
}

static void irq_plan(void)
{
	if (!(sn.nmitimen & 0x30))
		sn.irq_h = -1;
	else
		sn.irq_h = (int16_t)(!(sn.nmitimen & 0x10) || !sn.htime ? 10 : sn.htime > 339 ? -1 : 14 + 4 * sn.htime);	/* there is no dot 340 */
	changed();
}

static void nmi_line(int was)	/* the processor sees the moment when flag and permission come together */
{
	int now = sn.nmi_flag && sn.nmitimen & 0x80;

	if (now && !was)
		sn.nmi_edge = 1;
}

static void joypads_read(void)
{
	sn.joy_end = 0;
	sn.joy_busy = 0;
	for (int i = 0; i < 2; i++) {			/* the third and the fourth are not there */
		sn.joy[i] = sn.joy_in[i];
		sn.joy_shift[i] = 0xffff;
	}
}

/* The picture is over when line 225 begins, or 240; this one may already be in part over, and lines have 1360 clocks at least */
uint32_t snes_left(void)
{
	int lines = sn.vblank ? (cart.pal ? 312 : 262) - sn.v + 225 : 225 - sn.v;

	return lines > 1 && !sn.frame_done ? (uint32_t)(lines - 1) * 1360 : 0;	/* it is done, but the instruction is not */
}

static FAR void new_line(void)
{
	int len = line_clocks();

	/* not too seldom, and before the picture is over */
	if (!(sn.v & 15) || sn.v == vblank_line() - 1 || sn.v >= last_line() || sn.frame_done) {
		sn.clock -= (uint32_t)behind;		/* up to the end of the line, however long the step is */
		apu_run();
		sn.clock += (uint32_t)behind;
	}
	sn.h -= len;
	/* the pause for the memory: a multiple of 8 clocks after the last one, as near to clock 536 as can be */
	sn.refresh = 532 + ((sn.refresh - len - 532) & 7);
	if (sn.v >= last_line()) {		/* above it if interlace went off just now */
		if (!sn.vblank)			/* 2133.2 changed so that neither line 225 nor line 240 was the end */
			sn.frame_done = 1;
		sn.v = 0;
		sn.field ^= 1;
		sn.vblank = 0;
		sn.nmi_flag = 0;
		ppu_finish();
		sn.obj_over = 0;
	} else
		sn.v++;
	sn.length = 0;
	if (!cart.pal && !(sn.reg[0x33] & 1) && sn.field && sn.v == 240)
		sn.length = 1;
	if (cart.pal && sn.reg[0x33] & 1 && sn.field && sn.v == 311)
		sn.length = 2;
	if (sn.v == vblank_line() && !sn.vblank) {
		sn.vblank = 1;
		sn.frame_done = 1;
	}
}

static void happens(int32_t t)
{
	if (t == H_NMI && sn.v == vblank_line()) {
		int was = sn.nmi_flag && sn.nmitimen & 0x80;

		sn.nmi_flag = 1;
		nmi_line(was);
	}
	if (t == H_HDMA_INIT && sn.v == 0)
		sn.hdma_init_due = 1;
	if (t == H_OAM && sn.v == vblank_line())
		ppu_vblank();
	/* dot 22: the first one that is seen.  Below 239 there is nothing, also when 2133.2 went off too late for line 225 */
	if (t == H_DRAW && sn.v && sn.v < 240 && !sn.vblank)
		ppu_line();
	if (t == H_JOY && sn.v == vblank_line() && sn.nmitimen & 1) {
		sn.joy_busy = 1;
		sn.joy_end = 4224 - behind;
	}
	if (t == H_HDMA && !sn.vblank)
		sn.hdma_due = (uint8_t)hdma_active();
	if (sn.irq_h >= 0) {
		int len = line_clocks(), v = -1;

		if (t == sn.irq_h && sn.irq_h < len)
			v = sn.v;
		else if (sn.irq_h >= len && t == sn.irq_h - len)	/* so late in a line that it is the next one already */
			v = sn.v ? sn.v - 1 : (int)last_line();
		if (v >= 0 && (!(sn.nmitimen & 0x20) || v == sn.vtime))
			sn.irq_flag = 1;
	}
}
static void chip_runs(void)		/* it sees the clock that it has asked for, and sn.h and sn.v are those of this clock */
{
	int32_t over = behind;

	sn.chip_waits = 0;
	if (!chip || !chip->run)
		return;
	sn.clock -= (uint32_t)over;
	behind = 0;
	chip->run(sn.clock);
	sn.clock += (uint32_t)over;
	behind = over;
}
static void chip_happens(void)		/* also at the very clock at which a line ends */
{
	if (sn.chip_waits && (int32_t)(sn.clock - (uint32_t)behind - sn.chip_at) >= 0)
		chip_runs();
}

static FAR void pass_far(int32_t n);
static inline void pass(int32_t n)
{
	if (sn.h + n < sn.next && !sn.joy_busy) {	/* nearly always: nothing happens */
		sn.clock += (uint32_t)n;
		sn.h += n;
	} else
		pass_far(n);
}
/* Nobody sees at once that a line is drawn, and that HDMA has brought its bytes: only who asks or tells the picture chip something,
 * and who changes what HDMA takes.  So in calm lines they come when somebody calls pay(), or behind the last one: many lines in one
 * go, which costs much less than to come here in each of them. */
static int paid;			/* up to here all is done: 2 * line, or 1 more if it is drawn, or 2 with its HDMA */
static inline void hdma_only_bytes(void), hdma_foreseen(void);
static inline int owe(void) { return 2 * sn.v + (sn.h >= H_DRAW) + (sn.h >= H_HDMA); }
static FAR void pay_up_to(int to)
{
	int v = sn.v;

	while (paid < to) {
		int at = paid++;

		sn.v = (uint16_t)(at >> 1);
		if (!(at & 1)) {
			if (at)				/* line 0 is not seen */
				ppu_line();
		} else if (hdma_active())
			hdma_only_bytes();
	}
	sn.v = (uint16_t)v;
}
static inline void pay(void)
{
	if (FAST && !sn.vblank && paid < owe())
		pay_up_to(owe());
}

/* here something happens that a copy to the picture chip must not go past */
static inline int32_t next_seen(void) { return sn.h < H_DRAW && !sn.vblank && sn.next > H_DRAW ? H_DRAW : sn.next; }
/* The same for bytes that a chip gives.  It can change them as soon as it goes on, so they have to come in the pieces of the simple
 * version: that one stops also at what other lines have, and no more at a moment that the chip has taken back */
static FAR int32_t next_asked(void)
{
	if (FAST && sn.next > sn.h)
		plan_all();
	return next_seen();
}

static int32_t hdma_counted;		/* the pauses for HDMA in so many of the next lines are over already: cpu_mips.h */
/* n clocks of calm lines; sn.clock has them already.  Gives back those that are left when the lines are not calm any more */
static FAR int32_t pass_calm(int32_t n)
{
	enum { FAR_OFF = 1 << 30 };
	int32_t from = sn.h, to = from + n, chip_is = FAR_OFF;	/* the last one: where the chip wants to run */
	int stops = !sn.vblank && hdma_active();

	/* a clock is as far from the end as in sn.clock, also in the pause for the memory and in another line */
	if (sn.chip_waits && (chip_is = to + (int32_t)(sn.chip_at - sn.clock)) <= from)
		chip_is = from + 1;
	for (;;) {
		int32_t at = from < sn.refresh ? sn.refresh : stops && from < H_HDMA ? H_HDMA : 1364;

		if (chip_is < at) {			/* what happens at the same clock comes first */
			if (to < chip_is)
				break;
			from = sn.h = chip_is;
			behind = to - from;
			chip_runs();
			behind = 0;
			chip_is = FAR_OFF;
			if (sn.chip_waits && (chip_is = to + (int32_t)(sn.chip_at - sn.clock)) <= from)
				chip_is = from + 1;
			continue;
		}
		if (to < at)
			break;
		from = at;
		if (at == sn.refresh) {
			sn.clock += 40;
			to += 40;
		} else if (at == H_HDMA) {
			if (hdma_counted) {
				hdma_counted--;
				hdma_foreseen();
			} else {				/* it comes now, or behind this instruction */
				pay_up_to(2 * sn.v + 1);
				paid = 2 * sn.v + 2;
				sn.hdma_due = (uint8_t)hdma_active();
			}
		} else {
			from = 0;
			to -= 1364;
			chip_is -= 1364;
			if (sn.v >= calm) {
				sn.h = 1364;
				if (!sn.vblank)
					pay_up_to(2 * sn.v + 2);
				behind = to;
				new_line();
				behind = 0;
				return to;
			}
			sn.refresh = 532 + ((sn.refresh - 1364 - 532) & 7);	/* new_line() for all of them but the last one */
			sn.v++;
		}
	}
	sn.h = to;
	return 0;
}
static FAR void pass_far(int32_t n)
{
	sn.clock += (uint32_t)n;
	if (sn.joy_busy && (sn.joy_end -= n) <= 0)	/* no calm line then */
		joypads_read();
	for (;;) {
		if (calm_now()) {
			behind = n = pass_calm(n);
			if (calm_now()) {
				sn.next = usual(sn.h);
				if (sn.chip_waits)
					plan_chip();
				return;
			}
		} else {
			int32_t step = sn.next - sn.h;

			if (!n)
				break;
			pay();
			if (step > n)
				step = n;
			sn.h += step;
			n -= step;
			if (sn.h != sn.next)
				break;
			if (sn.h == sn.refresh) {
				sn.clock += 40;
				n += 40;
				if (sn.joy_busy)
					sn.joy_end -= 40;
			}
			behind = n;
			if (sn.h == line_clocks())
				new_line();
			else
				happens(sn.h);
		}
		paid = owe();
		chip_happens();
		changed();
	}
	behind = 0;
}

static void pass_long(int32_t n)
{
	if (calm_now())
		pass(n);
	else
		for (; n > 0; n -= 1200)
			pass(n < 1200 ? n : 1200);
}

/* ---------------------------------------------------------------- DMA */

static int no_a_bus(uint32_t a)		/* what the A side of a copy cannot reach */
{
	unsigned o = a & 0xffff;

	if (a & 0x400000)
		return 0;
	return (o >= 0x2100 && o < 0x2200) || (o >= 0x4000 && o < 0x4210) || (o >= 0x4300 && o < 0x4380);
}
static int cpu_register(uint32_t a) { return !(a & 0x400000) && (a & 0xfc00) == 0x4000; }
static uint8_t b_read(unsigned port);
static void b_write(unsigned port, uint8_t v);
static uint8_t cpu_reg_read(unsigned o);
static void cpu_reg_write(unsigned o, uint8_t v);

/* what a chip gives for a byte that is no plain memory; -1: nobody answers */
static int chip_read(uint32_t a)
{
	uint8_t was = sn.chip_irq;
	int v = chip ? chip->read(a) : -1;

	chip_asked |= was != sn.chip_irq;
	return v;
}
static void chip_write(uint32_t a, uint8_t v)
{
	uint8_t was = sn.chip_irq;

	if (chip)
		chip->write(a, v);
	chip_asked |= was != sn.chip_irq;
}

static void copy_byte(const dma_t *d, uint32_t a, unsigned port)
{
	const uint8_t *q;
	int other;
	uint8_t *p, v;
	int wram = (a & 0xfe0000) == 0x7e0000 || (!(a & 0x400000) && (a & 0xffff) < 0x2000);

	if (d->param & 0x80) {
		v = port == 0x80 && wram ? sn.mdr : b_read(port);
		if ((p = wr_page[a >> 13]) != NULL)
			p[a & page_mask[a >> 13]] = v;
		else if (!no_a_bus(a) && !cpu_register(a))
			chip_write(a, v);
	} else {
		if (chip && chip->dma && (q = chip->dma((unsigned)(d - sn.dma), a, 1)) != NULL)
			v = *q;
		else if ((p = rd_page[a >> 13]) != NULL)
			v = p[a & page_mask[a >> 13]];
		else if (no_a_bus(a))
			v = sn.mdr;
		else if (!cpu_register(a) || (a & 0xffff) >= 0x4220)
			v = (other = chip_read(a)) < 0 ? sn.mdr : (uint8_t)other;
		else
			v = cpu_reg_read(a & 0xffff);
		if (!(port == 0x80 && wram))
			b_write(port, v);
	}
	sn.mdr = v;
}
static const uint8_t unit[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
static const uint8_t offset[8][4] = {
	{ 0, 0, 0, 0 }, { 0, 1, 0, 1 }, { 0, 0, 0, 0 }, { 0, 0, 1, 1 }, { 0, 1, 2, 3 }, { 0, 1, 0, 1 }, { 0, 0, 0, 0 }, { 0, 0, 1, 1 }
};

static uint8_t table_byte(dma_t *d)
{
	uint32_t a = (uint32_t)d->bank << 16 | d->table++;
	const uint8_t *p = rd_page[a >> 13];
	int other;

	pass(8);
	if (p)
		sn.mdr = p[a & page_mask[a >> 13]];
	else if (!no_a_bus(a) && !cpu_register(a) && (other = chip_read(a)) >= 0)
		sn.mdr = (uint8_t)other;
	return sn.mdr;
}
/* the next entry of the table: its count, and in indirect mode the address of its data */
static void next_entry(dma_t *d, int last)
{
	d->lines = table_byte(d);
	if (d->param & 0x40) {
		if (!d->lines && last)		/* the last channel saves itself a byte at the end of its table */
			d->count = (uint16_t)(table_byte(d) << 8);
		else {
			d->count = table_byte(d);
			d->count |= (uint16_t)(table_byte(d) << 8);
		}
	}
	if (!d->lines)
		sn.hdma_over |= (uint8_t)(1 << (d - sn.dma));
	d->transfer = 1;
}
static FAR void hdma_forget(void);
static FAR void hdma_init(void)
{
	hdma_forget();
	sn.hdma_init_due = 0;
	sn.hdma_over = 0;
	for (int i = 0; i < 8; i++)	/* a channel that is switched on later begins with a transfer if others were on already */
		sn.dma[i].transfer = sn.hdmaen != 0;
	if (!sn.hdmaen)
		return;
	pass(8);
	for (int i = 0; i < 8; i++)
		if (sn.hdmaen & 1 << i) {
			dma_t *d = &sn.dma[i];

			sn.dma_on &= (uint8_t)~(1 << i);
			d->table = d->a;
			next_entry(d, 0);
		}
}
static const uint8_t *plain(uint32_t a)		/* memory that holds the next 8 bytes, too; NULL: it is not that simple */
{
	const uint8_t *p = rd_page[a >> 13];

	return p && (a & 0x1fff) <= 0x1ff8 && page_mask[a >> 13] == 0x1fff ? p + (a & 0x1fff) : NULL;
}
/* what ppu_write() does with the bytes that HDMA has for one channel and line, in as little code as possible */
static inline void hdma_bytes(unsigned port, unsigned mode, const uint8_t *p)
{
	int n = mode & 2 ? 1 + (mode & 1) : unit[mode];
	unsigned new;				/* not 0: the port has another value now */

	do {
		if (mode & 2) {
			unsigned both = p[0] | (unsigned)p[1] << 8, scroll = port - 0x0d, m7 = port < 0x21 ? port - 0x1b : 8;

			new = 0;
			if (scroll < 8) {		/* these ports take two bytes, one after the other: here they come together */
				new = sn.scroll[scroll] ^ both;
				sn.scroll[scroll] = (uint16_t)both;
				sn.scroll_old = p[1];
				if (scroll < 2)
					m7 = scroll + 6;
			}
			if (m7 < 8) {
				int was = sn.m7[m7];

				sn.m7[m7] = m7 < 4 ? (int16_t)both : (int16_t)((int16_t)(uint16_t)(both << 3) >> 3);
				sn.m7_old = p[1];
				new |= (unsigned)(was ^ sn.m7[m7]);
			} else if (scroll >= 8) {
				ppu_write(port, p[0]);
				ppu_write(port, p[1]);
				p += 2;
				port++;
				continue;
			}
			p++;
		} else if (port - 0x05 >= 8 && port - 0x23 >= 15) {	/* the others of 00-32 only keep what was written */
			ppu_write(port++, *p++);
			continue;
		} else
			new = sn.reg[port] ^ *p;
#ifdef PAINTER
		if (new)			/* many tables say the same for line after line */
			painter_touched[port >> 5] |= 1u << (port & 31);
#else
		(void)new;
#endif
		sn.reg[port++] = *p++;
	} while (--n);
}
/* HDMA of a line if it is as nearly always: from plain memory to the picture chip, and over before the next line is drawn or
 * anything else happens.  So the bytes can come at once, and their time after them.  A chip can give its bytes in one piece, too, if it
 * does not go on in this time.  Gives the time, 8 clocks to begin and 8 for each byte or count; before: what passes before that.
 * 0: it is not that simple, and nothing was done */
static FAR int32_t hdma_simple(unsigned on, int32_t before)
{
	const uint8_t *table[8], *data[8], *other;
	int32_t time = 8;
	dma_t *d = sn.dma;
	int asks = chip && chip->dma && !chip->as_placed, whole = chip && chip->whole, chips = 0;	/* chips: it gives some of the bytes */

	for (unsigned left = on, i = 0; left; left >>= 1, i++, d++) {
		uint32_t from = (uint32_t)d->ibank << 16 | d->count;

		if (!(left & 1))
			continue;
		if (!(table[i] = plain((uint32_t)d->bank << 16 | d->table)))
			return 0;
		time += d->param & 0x40 && !((d->lines - 1) & 0x7f) ? 24 : 8;
		if (!d->transfer)
			continue;
		if (d->param & 0x80 || d->port + offset[d->param & 7][3] > 0x32)
			return 0;
		data[i] = d->param & 0x40 ? plain(from) : table[i];
		if (!data[i]) {
			if (!whole || !(data[i] = chip->dma(i, from, unit[d->param & 7])))
				return 0;
			chips = 1;
		}
		time += 8 * unit[d->param & 7];
	}
	if (sn.h + time + before + 8 >= (chips ? next_asked() : sn.h >= H_DRAW && calm_now() && sn.v < calm ? 1364 + H_DRAW : next_seen()))
		return 0;
	sn.mdr = 0;
	d = sn.dma;
	for (unsigned left = on, i = 0; left; left >>= 1, i++, d++) {
		const uint8_t *p = table[i];

		if (!(left & 1))
			continue;
		if (d->transfer) {
			unsigned mode = d->param & 7, n = unit[mode];
			const uint8_t *from = data[i];

			if (asks && (other = chip->dma(i, d->param & 0x40 ? (uint32_t)d->ibank << 16 | d->count : (uint32_t)d->bank << 16 | d->table, n)) != NULL)
				from = other;
			if (d->param & 0x40)
				d->count = (uint16_t)(d->count + n);
			else {
				d->table = (uint16_t)(d->table + n);
				p += n;
			}
			if (mode != 5)
				hdma_bytes(d->port, mode, from);
			else
				for (n = 0; n < 4; n++)
					ppu_write(d->port + (n & 1), from[n]);
		}
		d->transfer = --d->lines >> 7;
		if (!(d->lines & 0x7f)) {		/* the next entry, as in next_entry() */
			d->lines = *p;
			d->table++;
			d->transfer = 1;
			if (!*p)
				sn.hdma_over |= (uint8_t)(1 << i);
			if (d->param & 0x40) {
				d->count = (uint16_t)(p[1] | p[2] << 8);
				d->table = (uint16_t)(d->table + 2);
				if (!*p && left == 1) {
					d->count = (uint16_t)(p[1] << 8);
					d->table--;
					time -= 8;
				}
			}
		}
	}
	return time;
}
/* Nearly always a channel finds its table and its bytes in plain memory, in one piece.  Then the fast version has it here, ready
 * to go on: where the next bytes are, and what the picture chip does with each of them.  sn.dma does not know of the lines
 * since then before hdma_settle() */
enum { KEPT, SCROLL, MODE7, OTHER };
struct piece { uint8_t what, port, place, at; };	/* a byte, or two for the same port */
struct lane {
	const uint8_t *table, *end;	/* the next entry, or bytes that stand in the table; the end of this memory */
	const uint8_t *data;		/* the next bytes, if the entries only say where they are */
	uint32_t table_is, data_is;	/* so much more is an address of the console than one of ours */
	uint32_t bank;			/* of the data; STANDS: they stand in the table */
	uint8_t lines, transfer;	/* as in sn.dma */
	uint8_t bytes, pieces;		/* in a line */
	struct piece piece[4];
	uint8_t channel, slot, from;	/* slot: where in a line of seen[] its bytes are, from that line of the list on; NEVER: nowhere */
	uint8_t sets;			/* so many bytes, and the last one of them goes to 2133; 0: none does */
	struct head *head, *look;	/* foresee(): what the next entry says, for hdma_lanes(), and for hdma_as_read() */
};
struct head {				/* of an entry in memory that nobody guards */
	const uint8_t *p;		/* where it is, NULL: there are no more */
	uint8_t line, is[3];
};
enum { STANDS = 1, LINES = 224, NEVER = 255, SLOTS = 4, HEADS = 72, LOOK = 0x80 };
static struct {
	int32_t n;			/* lanes; 0: it is not ready */
	int32_t rests, passed;		/* in so many of the next lines it only counts; and so many are over, but not in lane[] yet */
	int32_t known, skip;		/* foresee() in cpu_mips.h: so many of the next pauses are known; so many lines until it tries again */
	int32_t all, at, slots;		/* they were so many; the bytes of so many of these have come; so many columns of seen[] are used */
	const uint32_t *log;		/* the line of seen[] when they come behind their time, or NULL */
	int32_t longest;		/* clocks for a line, at most */
	uint8_t on;			/* the channels, a bit for each */
	uint8_t moves;			/* not all of it is in the work RAM */
	uint8_t waits;			/* they are only known as long as the program does nothing but wait */
	uint8_t sets;			/* a lane writes to 2133, which says how many lines there are.  Here it writes what is there already */
	uint8_t fails;			/* so many lines until hdma_make() is worth another try */
	uint8_t apart;			/* nothing of it can be in a chip or in the RAM of the cartridge: snes_hdma_apart() */
} hdma;
/* apart from it, so that it is small: layout/near.py */
static struct lane hdma_lane[8];
static uint8_t hdma_takes[LINES];	/* the pauses of these lines, 8 clocks each; LOOK: at first hdma_as_read() */
static uint32_t hdma_seen[LINES][SLOTS];	/* where some of the bytes are, or 0; behind the time of a line the four bytes from there on */
#ifdef CPU_ASM
static struct head hdma_heads[HEADS];
#endif
static void hdma_even(void)
{
	for (struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++)
		l->lines = (uint8_t)(l->lines - hdma.passed);
	hdma.passed = 0;
}
static FAR void hdma_settled(void)
{
	hdma_even();
	for (const struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++) {
		dma_t *d = &sn.dma[l->channel];

		d->table = (uint16_t)((uint32_t)(uintptr_t)l->table + l->table_is);
		if (l->bank != STANDS)
			d->count = (uint16_t)((uint32_t)(uintptr_t)l->data + l->data_is);
		d->lines = l->lines;
		d->transfer = l->transfer;
	}
}
static void hdma_settle(void)
{
	pay();
	hdma_settled();
}
/* Does HDMA that is at work find something else if this goes to 43xx?  Not if it is there already, nor where the table for the
 * next picture begins: many games write all that in each picture */
static FAR int hdma_minds(unsigned o, uint8_t v)
{
	const dma_t *d = &sn.dma[o >> 4 & 7];

	if (!(sn.hdmaen >> (o >> 4 & 7) & 1))
		return 0;
	switch (o & 15) {
	case 0: return d->param != v;
	case 1: return d->port != v;
	case 2: case 3: case 11: case 15: return 0;
	case 4: return d->bank != v;
	case 7: return d->ibank != v;
	default: return 1;
	}
}
static FAR void hdma_forget(void)	/* somebody writes to sn.dma, or 420C */
{
	hdma_settle();
	hdma.n = hdma.rests = hdma.known = 0;
}
/* So many bytes from a on, in one piece; or NULL.  A chip can take away what is not work RAM, see hdma_moved(), and one that
 * gives a piece as it was when the piece began does that there, too */
static const uint8_t *in_one(uint32_t a, uint32_t bytes)
{
	const uint8_t *p = rd_page[a >> 13];

	if (!p || page_mask[a >> 13] != 0x1fff)
		return NULL;
	if (chip && (a & 0xfe0000) != 0x7e0000 && (a & 0x40ffff) >= 0x2000) {
		if (chip->dma)
			return NULL;
		hdma.moves = 1;
		hdma.apart = 0;
	}
	if ((a & 0x1fff) + bytes > 0x2000 &&
	    ((a & 0xffff) + bytes > 0x10000 || rd_page[(a >> 13) + 1] != p + 0x2000 || page_mask[(a >> 13) + 1] != 0x1fff))
		return NULL;
	return p + (a & 0x1fff);
}
static void hdma_moved(void)		/* the map is another one */
{
	if (hdma.moves && (hdma.n || paid < owe()))
		hdma_forget();
}
/* An entry of so many lines: the bytes that it needs */
static unsigned hdma_need(unsigned lines, unsigned bytes) { return lines > 0x80 ? (lines & 0x7f) * bytes : bytes; }
static FAR int hdma_make(void)
{
	unsigned on = hdma_active();
	struct lane *l = hdma_lane;
	dma_t *d = sn.dma;

	hdma.on = (uint8_t)on;
	hdma.moves = hdma.sets = 0;
	hdma.apart = 1;
	hdma.fails = 16;			/* if it ends too soon */
	hdma.rests = hdma.passed = hdma.known = hdma.all = hdma.slots = 0;
	hdma.longest = 8;
	for (unsigned c = 0; on; on >>= 1, c++, d++) {
		unsigned mode = d->param & 7, bytes = unit[mode], need = d->transfer || d->lines > 0x80 ? hdma_need(d->lines, bytes) : 0, n = 0;
		uint32_t a = (uint32_t)d->bank << 16 | d->table;

		if (!(on & 1))
			continue;
		if (d->param & 0x80 || d->port + offset[mode][3] > 0x3f || !d->lines)	/* none left: 255 more come after this one */
			return 0;
		l->channel = (uint8_t)c;
		l->from = NEVER;
		l->head = NULL;
		l->bank = STANDS;
		if (d->param & 0x40) {
			l->bank = (uint32_t)d->ibank << 16;
			if (!(l->data = in_one(l->bank | d->count, need)))
				return 0;
			l->data_is = d->count - (uint32_t)(uintptr_t)l->data;
			hdma.apart &= (d->ibank | 1) == 0x7f;
			need = 0;
			hdma.longest += 16;
		}
		if (!(l->table = in_one(a, need + 3)))
			return 0;
		l->table_is = d->table - (uint32_t)(uintptr_t)l->table;
		l->end = l->table + (0x2000 - (a & 0x1fff));
		if ((a & 0xffff) < 0xe000 && rd_page[(a >> 13) + 1] == l->end && page_mask[(a >> 13) + 1] == 0x1fff)
			l->end += 0x2000;
		l->lines = d->lines;
		l->transfer = d->transfer;
		l->bytes = (uint8_t)bytes;
		l->sets = 0;
		for (unsigned i = 0; i < bytes; i++) {
			unsigned port = d->port + offset[mode][i];
			struct piece *is = &l->piece[n];

			if (port == 0x33) {
				if (l->sets)
					return 0;
				l->sets = (uint8_t)(i + 1);
				hdma.sets = 1;
				hdma.apart = 0;
				continue;
			}
			n++;
			*is = (struct piece){ OTHER, (uint8_t)port, 0, (uint8_t)i };
			if (i + 1 < bytes && offset[mode][i + 1] == offset[mode][i] && port - 0x0d < 0x14 && (port < 0x15 || port > 0x1a)) {
				is->what = port < 0x15 ? SCROLL : MODE7;	/* both bytes for the same port */
				is->place = (uint8_t)(port < 0x15 ? port - 0x0d : port - 0x1b);
				i++;
			} else if (port - 0x05 < 8 || port - 0x23 < 15)
				is->what = KEPT;
		}
		l->pieces = (uint8_t)n;
		hdma.longest += (int32_t)(8 + 8 * bytes);
		l++;
	}
	hdma.fails = 0;
	return hdma.n = (int32_t)(l - hdma_lane);
}
/* the same, but not in each line if it is not that simple */
static inline int hdma_ready(void)
{
	if (hdma.n)
		return 1;
	return hdma.fails ? hdma.fails--, 0 : hdma_make();
}
/* Will the next line write something else to 2133? */
static FAR int hdma_turns(void)
{
	for (const struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++)
		if (l->sets && l->transfer && (l->bank == STANDS ? l->table : l->data)[l->sets - 1] != sn.reg[0x33])
			return 1;
	return 0;
}
/* as ppu_write() */
static inline void hdma_piece(const struct piece *is, const uint8_t *p)
{
	unsigned port = is->port, v = p[0], both, was = 0, m7;

	if (is->what == OTHER) {
		ppu_write(port, (uint8_t)v);
		return;
	}
	if (is->what == KEPT) {
		if (sn.reg[port] == v)
			return;
		sn.reg[port] = (uint8_t)v;
	} else {
		both = v | (unsigned)p[1] << 8;
		m7 = is->place;
		sn.reg[port] = p[1];
		if (is->what == SCROLL) {
			sn.scroll_old = p[1];
			was = sn.scroll[m7] ^ both;
			sn.scroll[m7] = (uint16_t)both;
			m7 += 6;
		}
		if (m7 < 8) {
			int16_t v7 = m7 < 4 ? (int16_t)both : (int16_t)((int16_t)(uint16_t)(both << 3) >> 3);

			sn.m7_old = p[1];
			was |= (unsigned)(sn.m7[m7] ^ v7);
			sn.m7[m7] = v7;
		}
		if (!was)
			return;
	}
#ifdef PAINTER
	painter_touched[port >> 5] |= 1u << (port & 31);
#endif
}
/* The table of this lane is at its end, and is: the 0, and two bytes behind it, which are for nothing.  The last channel saves
 * itself one of them */
static FAR int32_t hdma_ends(struct lane *l, const uint8_t *is, int last)
{
	sn.hdma_over |= (uint8_t)(1 << l->channel);
	if (l->bank == STANDS)
		return 0;
	l->data = NULL;
	l->data_is = last ? (uint32_t)is[1] << 8 : is[1] | (uint32_t)is[2] << 8;
	return last ? 8 : 16;
}
static FAR void hdma_fewer(void)	/* without the lanes that are at the end of their tables */
{
	struct lane *to = hdma_lane;

	hdma_settled();
	for (const struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++)
		if (!(sn.hdma_over >> l->channel & 1))
			*to++ = *l;
	hdma.n = (int32_t)(to - hdma_lane);
	hdma.on = (uint8_t)hdma_active();
}
static FAR void hdma_rests(void)	/* for how many lines, after one without a byte, will there be none? */
{
	int32_t n = 127;

	for (const struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++)
		if (((l->lines - 1) & 0x7f) < n)
			n = (l->lines - 1) & 0x7f;
	hdma.rests = n;
}
/* one line of all lanes: gives its clocks */
static FAR int32_t hdma_lanes(void)
{
	int32_t time = 8;
	unsigned any = 0, forget = 0, ends = 0;

	if (hdma.passed)
		hdma_even();
	for (struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++) {
		unsigned lines = l->lines - 1u, transfer = lines >> 7 & 1;
		const uint8_t *p = l->table;

		time += 8;
		if (l->transfer) {
			const uint8_t *from = p;
			const struct piece *is = l->piece, *last = is + l->pieces;

			if (l->bank == STANDS)
				p += l->bytes;
			else {
				from = l->data;
				l->data = from + l->bytes;
			}
			if (hdma.log && hdma.at > l->from)
				from = (const uint8_t *)&hdma.log[l->slot];
			time += 8 * l->bytes;
			for (; is < last; is++)
				hdma_piece(is, from + is->at);
		}
		if (!(lines & 0x7f)) {			/* the next entry, as in next_entry() */
			const uint8_t *is = p;

			if (l->head && hdma.at <= hdma.all && l->head->p == p)
				is = l->head++->is;	/* behind its time: something else may be there now */
			p++;
			lines = is[0];
			transfer = 1;
			if (!lines) {
				int32_t more = hdma_ends(l, is, l + 1 == end);

				time += more;
				p += more >> 3;
				ends = 1;
			} else if (l->bank == STANDS)
				forget |= (unsigned)(l->end - p) < hdma_need(lines, l->bytes) + 3;
			else {
				unsigned a = is[1] | (unsigned)is[2] << 8;

				p += 2;
				time += 16;
				l->data = in_one(l->bank | a, hdma_need(lines, l->bytes));
				l->data_is = a - (uint32_t)(uintptr_t)l->data;
				forget |= !l->data | (l->end - p < 3);
			}
		}
		any |= l->transfer = (uint8_t)transfer;
		l->lines = (uint8_t)lines;
		l->table = p;
	}
	if (forget) {
		hdma_settled();
		hdma.n = hdma.rests = hdma.known = 0;
	} else if (ends)
		hdma_fewer();
	else if (!any)
		hdma_rests();
	return time;
}
static inline int32_t hdma_next(void)
{
	hdma.at++;
	if (!hdma.rests)
		return hdma_lanes();
	hdma.rests--;
	hdma.passed++;
	return 8 + 8 * hdma.n;
}
static inline void hdma_foreseen(void) { if (hdma.known) hdma.known--; }
static inline void hdma_only_bytes(void)
{
	if (hdma.n || hdma_make()) {
		hdma.log = hdma.slots ? hdma_seen[hdma.at] : NULL;
		hdma_next();
		hdma.log = NULL;
	}
}
/* A line of the list comes in which entries begin that nobody guards.  Do they still say what they said when the list was made? */
static FAR int hdma_as_read(uint8_t *takes)
{
	unsigned line = (unsigned)(takes - hdma_takes);

	for (struct lane *l = hdma_lane, *end = l + hdma.n; l < end; l++) {
		const struct head *h = l->look;

		if (!h || h->line != line || !h->p)
			continue;
		if (h->p[0] != h->is[0] || (l->bank != STANDS && (h->p[1] != h->is[1] || h->p[2] != h->is[2])))
			return 0;
		l->look++;
	}
	*takes &= (uint8_t)~LOOK;
	return 1;
}
/* The HDMA that is due, if it is a usual one: gives the clocks until the processor goes on, whose next cycle takes so many.
 * They are not over yet, but all bytes are there: nobody looks at them before the pause behind the last line, or before the
 * next line is drawn.  0: it is not that simple, and nothing was done */
static FAR int32_t hdma_now(unsigned cycle)
{
	int32_t wait = (int32_t)(8 - (sn.clock & 7)), time = 1364;

	if (hdma_ready() && hdma.on == sn.hdma_due && sn.h >= H_HDMA) {
		uint8_t *takes = hdma_takes + (hdma.all - hdma.known);

		if (hdma.known && *takes & LOOK && !hdma_as_read(takes))
			hdma.known = hdma.all = hdma.slots = 0;		/* all lines before this one are paid */
		time = hdma.known ? 8 * *takes : hdma.longest;
	}
	if (sn.h + wait + time + 8 < 1364 + H_OAM && !(hdma.sets && hdma_turns())) {
		hdma_foreseen();
		time = hdma_next();
	} else {
		hdma_forget();
		if ((time = hdma_simple(sn.hdma_due, wait)) == 0)
			return 0;
	}
	sn.mdr = 0;
	sn.hdma_due = 0;
	time += wait;
	return time + (int32_t)(cycle - (unsigned)time % cycle);
}
/* A chip that has memory for DMA gives a whole piece as it is when the piece begins (dma in chip.h), and changes that memory while
 * it is copied.  So with such a chip the simple version takes the same pieces */
static inline int pieces(void) { return FAST || (chip && chip->dma); }
static FAR void hdma_line(void)
{
	unsigned on = sn.hdma_due;
	int32_t time;

	pay();
	sn.hdma_due = 0;
	sn.dma_on &= (uint8_t)~on;		/* before a chip is asked: so it knows that it is not DMA */
	if (pieces() && (time = hdma_simple(on, 0)) != 0) {
		pass(time);
		return;
	}
	pass(8);
	for (unsigned left = on, i = 0; left; left >>= 1, i++) {
		dma_t *d = &sn.dma[i];

		if (left & 1 && d->transfer)
			for (int k = 0; k < unit[d->param & 7]; k++) {
				uint32_t a = d->param & 0x40 ? (uint32_t)d->ibank << 16 | d->count++ : (uint32_t)d->bank << 16 | d->table++;

				pass(8);
				copy_byte(d, a, (uint8_t)(d->port + offset[d->param & 7][k]));
			}
	}
	for (unsigned left = on, i = 0; left; left >>= 1, i++) {
		dma_t *d = &sn.dma[i];

		if (!(left & 1))
			continue;
		d->lines--;
		d->transfer = d->lines >> 7;
		if (!(d->lines & 0x7f))
			next_entry(d, left == 1);
		else
			pass(8);
	}
	sn.mdr = 0;				/* and not the last byte: only a copy from an empty address could ever see it */
}
/* Is there plain memory at a and the next bytes?  apart: only the ROM or the work RAM, which nobody changes while the program
 * waits for a chip or the sound processor */
static int hdma_from(uint32_t a, unsigned more, int apart)
{
	const uint8_t *p = rd_page[a >> 13];

	return p && !(apart && ((uintptr_t)(p - sn.sram) < sizeof(sn.sram) || (uintptr_t)(p - sn.chip) < sizeof(sn.chip))) &&
	       ((a & 0x1fff) + more < 0x2000 || hdma_from((a & 0xff0000) | ((a + more) & 0xffff), 0, apart));
}
static uint8_t table_at(uint32_t bank, unsigned o)
{
	uint32_t a = bank | (o & 0xffff);

	return rd_page[a >> 13][a & page_mask[a >> 13]];
}
int snes_hdma_apart(int lines)
{
	unsigned on = hdma_active();

	if (hdma.n && (hdma.apart || lines <= hdma.known))
		return 1;
	hdma_settle();
	for (const dma_t *d = sn.dma; on; on >>= 1, d++) {
		uint32_t bank = (uint32_t)d->bank << 16, ibank = (uint32_t)d->ibank << 16;
		unsigned table = d->table, from = d->count, entry = d->lines, transfer = d->transfer, size = d->param & 0x40 ? 3 : 1;
		int left = lines;

		if (!(on & 1))
			continue;
		if (d->param & 0x80 || d->port + offset[d->param & 7][3] > 0x32)
			return 0;
		if (hdma_from(bank | table, 225 * 5, 1) && (size == 1 || (ibank & 0xfe0000) == 0x7e0000))	/* whatever it takes */
			continue;
		for (;;) {
			unsigned n = ((entry - 1) & 0x7f) + 1, bytes = (transfer + ((entry - 1) & 0x80 ? n - 1 : 0)) * unit[d->param & 7];

			if (size == 1 ? !hdma_from(bank | table, bytes + 1, 1) : !hdma_from(bank | table, 3, 1) || !hdma_from(ibank | from, bytes, 1))
				return 0;
			table = (table + (size == 1 ? bytes : 0)) & 0xffff;
			if ((left -= (int)n) < 0 || !(entry = table_at(bank, table)))
				break;
			if (size == 3)
				from = table_at(bank, table + 1) | (unsigned)table_at(bank, table + 2) << 8;
			table = (table + size) & 0xffff;
			transfer = 1;
		}
	}
	return 1;
}
static void hdma_if_due(void)
{
	if (sn.hdma_init_due)
		hdma_init();
	if (sn.hdma_due)
		hdma_line();
}
/* While nothing is drawn and no HDMA comes, all that happens in a line is without meaning for a copy: many lines at once.  Gives
 * the clocks for them, rather some too few; 0: not so */
static inline int32_t least(int32_t a, int32_t b) { return a < b ? a : b; }
static int32_t dma_lines(void)
{
	int32_t room, chip_in = (int32_t)(sn.chip_at - sn.clock) - 8;

	if (!FAST || (sn.vblank ? sn.v == vblank_line() && sn.h < H_OAM : !(sn.reg[0] & 0x80 && calm_now()) || hdma_active()))
		return 0;
	room = 1300 * ((sn.vblank ? (int)last_line() : calm) - sn.v);
	if (sn.chip_waits && chip_in < room)
		room = chip_in;
	return room > 0 ? room : 0;
}
/* the bytes of a copy from plain memory to the picture chip, or from its memories to the work RAM, up to the next thing that
 * happens, in one go; k: how many came before.  Gives back how many */
static unsigned dma_simple(dma_t *d, unsigned k)
{
	uint32_t a = (uint32_t)d->bank << 16 | d->a, in = a & 0x1fff;
	int back = d->param >> 7, step = d->param & 8 ? 0 : d->param & 0x10 ? -1 : 1, by, room, wram = (a & 0xfe0000) == 0x7e0000 || (!(a & 0x400000) && (a & 0xffff) < 0x2000), asks;
	const uint8_t *p = back ? wr_page[a >> 13] : rd_page[a >> 13], *o = offset[d->param & 7], *other;
	unsigned n = d->count ? d->count : 0x10000, i = 0;
	int32_t lines;			/* clocks until something happens that a copy can notice, also some lines away */

	pay();
	if (back ? !FAST || step <= 0 || !wram || d->port < 0x39 || d->port + o[3] > 0x3b : d->port + o[3] > 0x32 && (d->port != 0x80 || o[3] || wram))
		return 0;
	if (p ? page_mask[a >> 13] != 0x1fff : !chip || !chip->dma || no_a_bus(a) || cpu_register(a))
		return 0;
	asks = !back && chip && chip->dma && !(p && chip->as_placed);
	/* a chip takes no memory away in this time, nor writes to it.  2100 would end the time without a picture, and which 2106 the
	 * mosaic goes by is a matter of the line */
	lines = asks || (d->port < 7 && (d->port != 4 || o[3])) ? 0 : dma_lines();
	room = (int)(lines ? lines : (asks ? next_asked() : next_seen()) - sn.h - 1) / 8;
	if (!lines && sn.joy_busy)		/* the automatic reading must not be over before that.  The simple version takes byte after byte */
		room = FAST && !(asks && !chip->still) ? (int)least(room, (sn.joy_end - 1) / 8) : 0;
	if (room <= 0)
		return 0;
	if (n > (unsigned)room)
		n = (unsigned)room;
	if (step > 0 && n > 0x2000 - in)
		n = 0x2000 - in;
	if (step < 0 && n > in + 1)
		n = in + 1;
	by = step;
	other = NULL;
	if (asks)
		other = !sn.joy_busy ? chip->dma((unsigned)(d - sn.dma), a, n) : step > 0 ? chip->still(a, n) : NULL;
	if (other) {
		p = other;
		by = 1;
	} else if (p && !(asks && sn.joy_busy))	/* there nobody has asked whether the chip gives others */
		p += in;
	else
		return 0;
	if (back)
		for (; i < n; i++)
			((uint8_t *)(uintptr_t)p)[i] = (uint8_t)ppu_read((unsigned)d->port + o[(k + i) & 3]);
	else if (FAST && by > 0 && d->port != 0x80 && !o[2] && (!o[1] || d->port == 0x18)) {
		if (k & 1)			/* the piece before this one has ended in the middle of a word */
			ppu_write((unsigned)d->port + o[1], p[i++]);
		i += o[1] ? ppu_words(p + i, n - i) : ppu_bytes(d->port, p + i, n - i);
	}
	p += i * by;
	if (d->port == 0x80)
		for (; i < n; i++, p += by) {
			sn.wram[sn.wmadd] = *p;
			sn.wmadd = (sn.wmadd + 1) & 0x1ffff;
		}
	for (; i < n; i++, p += by)
		ppu_write((unsigned)d->port + o[(k + i) & 3], *p);
	sn.mdr = p[-by];
	if (lines)
		pass_long((int32_t)(8 * n));
	else {
		sn.clock += 8 * n;
		sn.h += (int32_t)(8 * n);
		if (sn.joy_busy)
			sn.joy_end -= (int32_t)(8 * n);
	}
	d->a = (uint16_t)(d->a + step * (int)n);
	d->count = (uint16_t)(d->count - n);
	return n;
}
static FAR void dma_run(void)
{
	pass(8);
	for (int i = 0; i < 8; i++) {
		dma_t *d = &sn.dma[i];
		unsigned k = 0, n;

		if (!(sn.dma_on & 1 << i))
			continue;
		pass(8);
		do {
			hdma_if_due();
			if (!(sn.dma_on & 1 << i))	/* HDMA took the channel */
				break;
			if (pieces() && (n = dma_simple(d, k)) != 0) {
				k += n;
				continue;
			}
			pass(8);
			copy_byte(d, (uint32_t)d->bank << 16 | d->a, (uint8_t)(d->port + offset[d->param & 7][k++ & 3]));
			if (!(d->param & 8))
				d->a = (uint16_t)(d->a + (d->param & 0x10 ? -1 : 1));
			d->count--;
		} while (d->count);
		sn.dma_on &= (uint8_t)~(1 << i);
	}
}
static int bus_wanted(void) { return sn.dma_on | sn.hdma_due | sn.hdma_init_due; }
/* Between two instructions, and somebody else wants the bus.  They begin at a multiple of 8 clocks, and the processor goes on
 * after a multiple of its next cycle, which takes so many clocks */
static FAR void others(unsigned cycle)
{
	uint32_t from = sn.clock;
	int32_t time, wait = (int32_t)(8 - (from & 7));

	pay();
	if (FAST && sn.hdma_due && !(sn.dma_on | sn.hdma_init_due) && (time = hdma_now(cycle)) != 0) {	/* the usual one */
		pass(time);
		return;
	}
	hdma_forget();
	if (sn.hdma_init_due && !sn.hdmaen)
		hdma_init();			/* that takes no time */
	if (!bus_wanted())
		return;
	if (!FAST && pieces() && !(sn.dma_on | sn.hdma_init_due) && (time = hdma_simple(sn.hdma_due, wait)) != 0) {
		sn.hdma_due = 0;
		time += wait;
		pass(time + (int32_t)(cycle - (unsigned)time % cycle));
		return;
	}
	pass(wait);
	sn.mdr = 0;				/* what the instruction before has left there: the fast processor does not know it */
	hdma_if_due();
	if (sn.dma_on)
		dma_run();
	hdma_if_due();
	pass((int32_t)(cycle - (sn.clock - from) % cycle));
}

/* ---------------------------------------------------------------- the registers of the processor's chip */

/* one bit for each cycle of the processor */
static void math_cycle(void)
{
	sn.math_left--;
	if (sn.math_div) {
		uint32_t part = (uint32_t)sn.math_b << sn.math_left;

		if (sn.product >= part) {
			sn.product = (uint16_t)(sn.product - part);
			sn.quotient |= (uint16_t)(1u << sn.math_left);
		}
	} else
		sn.product = (uint16_t)((sn.math_a & ((1u << (8 - sn.math_left)) - 1)) * sn.math_b);
}

static uint8_t joypad_bit(int port)
{
	uint16_t *s = &sn.joy_shift[port];
	uint8_t v;

	/* the second wire of each port, bit 1, is for more than two players: nothing there gives 0, and some games look */
	if (sn.joy_strobe)
		return (uint8_t)(sn.joy_in[port] >> 15);
	v = (uint8_t)(*s >> 15);
	*s = (uint16_t)(*s << 1 | 1);			/* ones after the 16th */
	return v;
}

static uint8_t cpu_reg_read(unsigned o)
{
	uint8_t v;

	if (o >= 0x4300 && o < 0x4380) {
		const dma_t *d = &sn.dma[o >> 4 & 7];

		hdma_settle();
		switch (o & 15) {
		case 0: return d->param;
		case 1: return d->port;
		case 2: return (uint8_t)d->a;
		case 3: return (uint8_t)(d->a >> 8);
		case 4: return d->bank;
		case 5: return (uint8_t)d->count;
		case 6: return (uint8_t)(d->count >> 8);
		case 7: return d->ibank;
		case 8: return (uint8_t)d->table;
		case 9: return (uint8_t)(d->table >> 8);
		case 10: return d->lines;
		case 11: case 15: return d->unused;
		default: return sn.mdr;
		}
	}
	switch (o) {
	case 0x4016: return (uint8_t)((sn.mdr & 0xfc) | joypad_bit(0));
	case 0x4017: return (uint8_t)((sn.mdr & 0xe0) | 0x1c | joypad_bit(1));
	case 0x4210:
		v = (uint8_t)(sn.nmi_flag << 7 | (sn.mdr & 0x70) | 2);
		sn.nmi_flag = 0;
		return v;
	case 0x4211:
		v = (uint8_t)(sn.irq_flag << 7 | (sn.mdr & 0x7f));
		sn.irq_flag = 0;
		return v;
	case 0x4212:
		return (uint8_t)(sn.vblank << 7 | (sn.h >= H_BLANK || sn.h < H_OVER) << 6 | (sn.mdr & 0x3e) | sn.joy_busy);
	case 0x4213: return sn.wrio;
	case 0x4214: return (uint8_t)sn.quotient;
	case 0x4215: return (uint8_t)(sn.quotient >> 8);
	case 0x4216: return (uint8_t)sn.product;
	case 0x4217: return (uint8_t)(sn.product >> 8);
	}
	if (o >= 0x4218 && o < 0x4220)
		return (uint8_t)(sn.joy[(o - 0x4218) >> 1] >> (o & 1 ? 8 : 0));
	return sn.mdr;
}

static void cpu_reg_write(unsigned o, uint8_t v)
{
	int was = sn.nmi_flag && sn.nmitimen & 0x80;

	if (o >= 0x4300 && o < 0x4380) {
		dma_t *d = &sn.dma[o >> 4 & 7];

		if (hdma_minds(o, v))
			hdma_forget();
		switch (o & 15) {
		case 0: d->param = v; break;
		case 1: d->port = v; break;
		case 2: d->a = (uint16_t)((d->a & 0xff00) | v); break;
		case 3: d->a = (uint16_t)((d->a & 0xff) | v << 8); break;
		case 4: d->bank = v; break;
		case 5: d->count = (uint16_t)((d->count & 0xff00) | v); break;
		case 6: d->count = (uint16_t)((d->count & 0xff) | v << 8); break;
		case 7: d->ibank = v; break;
		case 8: d->table = (uint16_t)((d->table & 0xff00) | v); break;
		case 9: d->table = (uint16_t)((d->table & 0xff) | v << 8); break;
		case 10: d->lines = v; break;
		case 11: case 15: d->unused = v; break;
		}
		return;
	}
	switch (o) {
	case 0x4016:
		if (sn.joy_strobe && !(v & 1))
			for (int i = 0; i < 2; i++)
				sn.joy_shift[i] = sn.joy_in[i];
		sn.joy_strobe = v & 1;
		break;
	case 0x4200:
		sn.nmitimen = v;
		if (!(v & 0x30))
			sn.irq_flag = 0;
		nmi_line(was);
		irq_plan();
		break;
	case 0x4201:
		if (sn.wrio & 0x80 && !(v & 0x80))
			ppu_latch();
		sn.wrio = v;
		break;
	case 0x4202: sn.wrmpya = v; break;
	case 0x4203:
		sn.math_a = sn.wrmpya;
		sn.math_b = v;
		sn.math_div = 0;
		sn.math_left = 8;
		sn.quotient = v;
		sn.product = 0;
		break;
	case 0x4204: sn.dividend = (uint16_t)((sn.dividend & 0xff00) | v); break;
	case 0x4205: sn.dividend = (uint16_t)((sn.dividend & 0xff) | v << 8); break;
	case 0x4206:
		sn.math_b = v;
		sn.math_div = 1;
		sn.math_left = 16;
		sn.quotient = 0;
		sn.product = sn.dividend;
		break;
	case 0x4207: sn.htime = (uint16_t)((sn.htime & 0x100) | v); irq_plan(); break;
	case 0x4208: sn.htime = (uint16_t)((sn.htime & 0xff) | (v & 1) << 8); irq_plan(); break;
	case 0x4209: sn.vtime = (uint16_t)((sn.vtime & 0x100) | v); changed(); break;
	case 0x420a: sn.vtime = (uint16_t)((sn.vtime & 0xff) | (v & 1) << 8); changed(); break;
	case 0x420b: sn.dma_on = v; break;
	case 0x420c:			/* who is on when a line comes to clock 1112 has HDMA in it */
		hdma_forget();
		sn.hdmaen = v;
		plan();
		break;
	case 0x420d:
		if ((sn.memsel ^ v) & 1) {
			sn.memsel = v & 1;
			memset(view_made, 0, sizeof(view_made));
			clocks_of_pages();
			cpu_clocks();
		}
		break;
	}
}

/* ---------------------------------------------------------------- the two busses */

static uint8_t b_read(unsigned port)
{
	int v = -1;

	if (port < 0x40) {
		pay();
		v = ppu_read(port);
	}
	else if (port < 0x80)
		v = apu_read(port & 3);
	else if (port == 0x80) {
		v = sn.wram[sn.wmadd];
		sn.wmadd = (sn.wmadd + 1) & 0x1ffff;
	}
	return v < 0 ? sn.mdr : (uint8_t)v;
}
static void b_write(unsigned port, uint8_t v)
{
	if (port < 0x40) {
		pay();
		ppu_write(port, v);
		if (port == 0x33) {
			if (hdma.sets)
				hdma_forget();
			changed();
		}
	} else if (port < 0x80)
		apu_write(port & 3, v);
	else if (port == 0x80) {
		sn.wram[sn.wmadd] = v;
		sn.wmadd = (sn.wmadd + 1) & 0x1ffff;
	} else if (port == 0x81)
		sn.wmadd = (sn.wmadd & 0x1ff00) | v;
	else if (port == 0x82)
		sn.wmadd = (sn.wmadd & 0x100ff) | (uint32_t)v << 8;
	else if (port == 0x83)
		sn.wmadd = (sn.wmadd & 0xffff) | (uint32_t)(v & 1) << 16;
}

/* every cycle begins here: the last look at the interrupts counts, so it is the one before the last cycle */
static void cycle(unsigned n)
{
	sn.nmi_seen = sn.nmi_edge;
	sn.irq_seen = irq_waits() && !(sn.cpu.p & FI);
	if (sn.math_left)
		math_cycle();
	pass((int32_t)n);
}
static uint8_t bus_read(uint32_t a)
{
	const uint8_t *p = rd_page[a >> 13];
	unsigned o = a & 0xffff;
	int other;

	if (p) {
		cycle(page_clocks[a >> 13]);
		return sn.mdr = p[a & page_mask[a >> 13]];
	}
	cycle(clocks(a));
	if (!(a & 0x400000)) {
		if (o >= 0x2100 && o < 0x2200)
			return sn.mdr = b_read(o & 0xff);
		if (o >= 0x4000 && o < 0x4400)
			return sn.mdr = cpu_reg_read(o);
	}
	if ((other = chip_read(a)) >= 0)
		sn.mdr = (uint8_t)other;
	return sn.mdr;
}
static void bus_write(uint32_t a, uint8_t v)
{
	uint8_t *p = wr_page[a >> 13];
	unsigned o = a & 0xffff;

	cycle(p ? page_clocks[a >> 13] : clocks(a));
	sn.mdr = v;
	if (p) {
		cpu_writes(a, v);
		p[a & page_mask[a >> 13]] = v;
	} else if (!(a & 0x400000) && o >= 0x2100 && o < 0x2200) {
		if (o == 0x2180)
			cpu_writes(0x7e0000 | sn.wmadd, v);
		b_write(o & 0xff, v);
	}
	else if (!(a & 0x400000) && o >= 0x4000 && o < 0x4400)
		cpu_reg_write(o, v);
	else
		chip_write(a, v);
}
static void bus_idle(void) { cycle(6); }

/* ---------------------------------------------------------------- running */

static unsigned next_clocks(void)		/* of the cycle that an instruction begins with */
{
	uint32_t a = (uint32_t)sn.cpu.pb << 16 | sn.cpu.pc;

	return rd_page[a >> 13] ? page_clocks[a >> 13] : clocks(a);
}
static FAR void step(void)
{
	ref_t *c = &sn.cpu;

	while (bus_wanted()) {			/* HDMA can come just when DMA is over */
		others(next_clocks());
		if (sn.frame_done)
			return;
	}

	if (c->stopped) {
		cycle(6);
		return;
	}
	if (c->waiting) {
		if (!sn.nmi_edge && !irq_waits()) {
			cycle(6);
			return;
		}
		c->waiting = 0;
		cycle(6);
		cycle(6);
	}
	if (sn.nmi_seen) {
		sn.nmi_seen = sn.nmi_edge = 0;
		ref_interrupt(c, 1);
		return;
	}
	if (sn.irq_seen) {
		sn.irq_seen = 0;
		ref_interrupt(c, 0);
		return;
	}
	if (snes_trace)
		snes_trace();
	ref_step(c);
}

#ifdef CPU_ASM
#include "cpu_mips.h"
#else
static void cpu_map(uint32_t first, uint32_t last) { (void)first; (void)last; }
static void cpu_clocks(void) { }
static void cpu_view(unsigned n) { (void)n; }
static void cpu_new(void) { }
static void cpu_writes(uint32_t a, uint8_t v) { (void)a; (void)v; }
static void cpu_frame(void) { }
#endif

void snes_frame(void)
{
	sn.frame_done = 0;
	paid = owe();			/* a state may have been loaded */
	changed();
	if (!snes_trace)
		cpu_frame();		/* the fast processor, if there is one */
	while (!sn.frame_done)
		step();
	ppu_finish();
	apu_finish();
	if (chip && chip->run)
		chip->run(sn.clock);
	if (FAST) {				/* the state is as the simple version leaves it */
		hdma_forget();
		plan();
	}
}

/* everything but the memories; those of the sound side begin anew, too */
static void start(int reset)
{
	ref_t *c = &sn.cpu;

	hdma.n = hdma.known = 0;
	memset(&sn, 0, offsetof(snes_t, oam));
	sn.wrio = 0xff;
	sn.wrmpya = 0xff;
	sn.math_b = 0xff;
	sn.dividend = 0xffff;
	sn.htime = sn.vtime = 0x1ff;
	memset(sn.dma, 0xff, sizeof(sn.dma));
	for (int i = 0; i < 8; i++)
		sn.dma[i].transfer = 0;
	sn.irq_h = -1;
	sn.refresh = 538;
	ppu_power();
	apu_power();
	if (chip)
		chip->power(reset);
	snes_map();
	changed();
	c->e = 1;
	c->p = FM | FX | FI;
	c->s = 0x1ff;
	/* the reset is an interrupt that writes nothing */
	bus_read(0);
	bus_idle();
	for (int i = 0; i < 3; i++) {
		bus_read(c->s);
		c->s = (uint16_t)(0x100 | ((c->s - 1) & 0xff));
	}
	c->pc = bus_read(0xfffc);
	c->pc |= (uint16_t)(bus_read(0xfffd) << 8);
}
void snes_power(void)
{
	memset(&sn, 0, sizeof(sn));
	memset(sn.wram, 0x55, sizeof(sn.wram));
	start(0);
}
void snes_reset(void) { start(1); }

/* ---------------------------------------------------------------- states */

static int outside(int64_t x, int64_t low, int64_t high) { return x < low || x > high; }

/* Could this be a copy of sn?  Only what would lead outside of a table, or into a loop without an end; the rest
 * cannot harm, and the player's file has a checksum. */
int snes_fits(const void *state, const void *chip_state)
{
	const uint8_t *from = state;
	snes_t *no = NULL;		/* only for the sizes */
	int bad = 0;

#define IN(field, low, high) do { \
	__typeof__(no->field) is_; \
	memcpy(&is_, from + offsetof(snes_t, field), sizeof(is_)); \
	bad |= outside(is_, low, high); \
} while (0)
	uint32_t clock, seen;

	memcpy(&clock, from + offsetof(snes_t, clock), 4);
	memcpy(&seen, from + offsetof(snes_t, apu.seen), 4);
	if (clock - seen > 100000)		/* the sound side is never further behind than some lines */
		return 0;
	IN(apu.rest, 0, 2147727);
	IN(v, 0, 312);
	IN(length, 0, 2);
	IN(field, 0, 1);
	IN(h, 0, 1368);
	IN(next, 0, 1368);
	IN(refresh, 0, 1368);
	IN(irq_h, -1, 2800);
	IN(joy_end, -4300, 4300);
	IN(chip_waits, 0, chip != NULL);	/* the fast processor asks the chip then */
	IN(math_left, 0, 16);
	IN(wmadd, 0, 0x1ffff);
	IN(cg_addr, 0, 0x1ff);
	IN(oam_addr, 0, 0x3ff);
	IN(oam_reload, 0, 0x1ff);
	IN(mosaic_from, 0, 312);
	IN(mosaic_size, 0, 16);
	IN(apu.cycle, 0, 16);
	IN(dsp.fir_at, 0, 7);
	IN(dsp.echo_at, 0, 0x1e00);
	IN(dsp.echo_size, 0, 0x1e00);
	for (unsigned i = 0; i < 8; i++) {
		IN(dsp.v[i].part, 0, 3);
		IN(dsp.v[i].at, 0, 0x3fff);
		IN(dsp.v[i].start, 0, 5);
		IN(dsp.v[i].level, 0, 0x7ff);
	}
#undef IN
	return !bad && !(chip && chip->fits && !chip->fits(chip_state));
}
