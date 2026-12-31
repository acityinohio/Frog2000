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

static void cpu_map(uint32_t first, uint32_t last), cpu_clocks(void), cpu_view(unsigned n);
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
	map_pages(0, 2047);
	clocks_of_pages();
	cpu_map(0, 2047);
}
void snes_map_view(unsigned n)
{
	chip_asked = 1;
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

/* Up to the end of line "calm", and from line 1 on, nothing happens but what happens in every line: the pause for the memory,
 * the line is drawn, HDMA.  0: not known.  Whatever changes it calls changed(): a new picture, 2133, 4200, 4207-A, a chip */
static int calm;
static int32_t behind;			/* while something happens: sn.h has still to go so far until it is where sn.clock is */
static inline int calm_now(void) { return sn.v && sn.v <= calm; }
static FAR void calm_lines(void)
{
	int last = (int)vblank_line() - 1;

	calm = 0;
	if (!FAST || sn.vblank | sn.joy_busy | sn.frame_done)	/* it can be done, and a long DMA goes on */
		return;
	if (sn.irq_h >= 0) {
		if (!(sn.nmitimen & 0x20))
			return;
		if (sn.vtime + (sn.irq_h > 1350) >= sn.v && sn.vtime <= last)	/* so late in a line it can be the next one: see happens() */
			last = sn.vtime - 1;
	}
	if (sn.chip_waits) {
		int32_t in = (int32_t)(sn.chip_at - sn.clock) + behind + sn.h;

		if (in < 2 * 1364)
			return;
		if (in < 256 * 1364 && in / 1364 - 1 + sn.v < last)
			last = in / 1364 - 1 + sn.v;
	}
	calm = last;
}

/* The next clock of this line at which something happens.  Whatever changes what is asked here calls it again, or changed():
 * a new line, 420C. */
static inline int32_t sooner(int32_t t, int32_t at) { return at > sn.h && at < t ? at : t; }
static void plan_calm(void) { sn.next = sn.h < H_DRAW ? H_DRAW : sn.h < sn.refresh ? sn.refresh : sn.h < H_HDMA && sn.hdmaen ? H_HDMA : 1364; }
static FAR void plan(void)
{
	int32_t t;

	if (calm_now()) {
		plan_calm();
		return;
	}
	t = sooner(line_clocks(), sn.refresh);
	if (sn.chip_waits) {
		int32_t in = (int32_t)(sn.chip_at - sn.clock) + behind;

		t = sooner(t, sn.h + (in < 1 ? 1 : in > 4000 ? 4000 : in));
	}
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
	changed();
}
void snes_chip_never(void)
{
	sn.chip_waits = 0;
	changed();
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
static void chip_happens(void)		/* also at the very clock at which a line ends */
{
	if (sn.chip_waits && (int32_t)(sn.clock - (uint32_t)behind - sn.chip_at) >= 0) {
		sn.chip_waits = 0;
		if (chip && chip->run)
			chip->run(sn.clock - (uint32_t)behind);
	}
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
/* n clocks of calm lines; sn.clock has them already.  Gives back those that are left when the lines are not calm any more */
static FAR int32_t pass_calm(int32_t n)
{
	int32_t from = sn.h, to = from + n;

	for (;;) {
		if (from < H_DRAW) {
			if (to < H_DRAW)
				break;
			ppu_line();
		}
		if (from < sn.refresh) {
			if (to < sn.refresh)
				break;
			sn.clock += 40;
			to += 40;
		}
		if (from < H_HDMA) {
			if (to < H_HDMA)
				break;
			sn.hdma_due = (uint8_t)hdma_active();
		}
		if (to < 1364)
			break;
		from = 0;
		to -= 1364;
		if (sn.v & 15 && sn.v < calm) {		/* new_line() for nearly all of them */
			sn.refresh = 532 + ((sn.refresh - 1364 - 532) & 7);
			sn.v++;
			continue;
		}
		sn.h = 1364;
		behind = to;
		new_line();
		behind = 0;
		if (sn.v > calm)
			return to;
	}
	sn.h = to;
	return 0;
}
static FAR void pass_far(int32_t n)
{
	sn.clock += (uint32_t)n;
	if (calm_now()) {
		behind = n = pass_calm(n);
		if (calm_now()) {
			plan_calm();
			return;
		}
		chip_happens();
		changed();
	} else if (sn.joy_busy && (sn.joy_end -= n) <= 0)
		joypads_read();
	while (n) {
		int32_t step = sn.next - sn.h;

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
		chip_happens();
		changed();
	}
	behind = 0;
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
static FAR void hdma_init(void)
{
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

	do {
		if (mode & 2) {
			unsigned both = p[0] | (unsigned)p[1] << 8, scroll = port - 0x0d, m7 = port < 0x21 ? port - 0x1b : 8;

			if (scroll < 8) {		/* these ports take two bytes, one after the other: here they come together */
				sn.scroll[scroll] = (uint16_t)both;
				sn.scroll_old = p[1];
				if (scroll < 2)
					m7 = scroll + 6;
			}
			if (m7 < 8) {
				sn.m7[m7] = m7 < 4 ? (int16_t)both : (int16_t)((int16_t)(uint16_t)(both << 3) >> 3);
				sn.m7_old = p[1];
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
		}
#ifdef PAINTER
		if (mode & 2 || sn.reg[port] != *p)
			painter_touched[port >> 5] |= 1u << (port & 31);
#endif
		sn.reg[port++] = *p++;
	} while (--n);
}
/* HDMA of a line if it is as nearly always: from plain memory to the picture chip, and over before the next line is drawn or
 * anything else happens.  So the bytes can come at once, and their time after them.  Gives the time, 8 clocks to begin and 8
 * for each byte or count; before: what passes before that.  0: it is not that simple, and nothing was done */
static FAR int32_t hdma_simple(unsigned on, int32_t before)
{
	const uint8_t *table[8], *data[8], *other;
	int32_t time = 8;
	dma_t *d = sn.dma;
	int asks = chip && chip->dma;

	for (unsigned left = on, i = 0; left; left >>= 1, i++, d++) {
		if (!(left & 1))
			continue;
		if (!(table[i] = plain((uint32_t)d->bank << 16 | d->table)))
			return 0;
		time += d->param & 0x40 && !((d->lines - 1) & 0x7f) ? 24 : 8;
		if (!d->transfer)
			continue;
		if (d->param & 0x80 || d->port + offset[d->param & 7][3] > 0x32)
			return 0;
		data[i] = d->param & 0x40 ? plain((uint32_t)d->ibank << 16 | d->count) : table[i];
		if (!data[i])
			return 0;
		time += 8 * unit[d->param & 7];
	}
	if (sn.h + time + before + 8 >= (sn.h >= H_DRAW && calm_now() && sn.v < calm ? 1364 + H_DRAW : sn.next))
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
/* A chip that has memory for DMA gives a whole piece as it is when the piece begins (dma in chip.h), and changes that memory while
 * it is copied.  So with such a chip the simple version takes the same pieces */
static inline int pieces(void) { return FAST || (chip && chip->dma); }
static FAR void hdma_line(void)
{
	unsigned on = sn.hdma_due;
	int32_t time;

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

	for (const dma_t *d = sn.dma; on; on >>= 1, d++) {
		uint32_t bank = (uint32_t)d->bank << 16, ibank = (uint32_t)d->ibank << 16;
		unsigned table = d->table, from = d->count, entry = d->lines, transfer = d->transfer, size = d->param & 0x40 ? 3 : 1;
		int left = lines;

		if (!(on & 1))
			continue;
		if (d->param & 0x80 || d->port + offset[d->param & 7][3] > 0x32)
			return 0;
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
/* the bytes of a copy from plain memory to the picture chip up to the next thing that happens, in one go; k: how many came
 * before.  Gives back how many */
static unsigned dma_simple(dma_t *d, unsigned k)
{
	uint32_t a = (uint32_t)d->bank << 16 | d->a, in = a & 0x1fff;
	const uint8_t *p = rd_page[a >> 13], *o = offset[d->param & 7];
	int step = d->param & 8 ? 0 : d->param & 0x10 ? -1 : 1, room = (int)(sn.next - sn.h - 1) / 8, by;
	const uint8_t *other;
	unsigned n = d->count ? d->count : 0x10000, i = 0;

	if (d->param & 0x80 || (d->port + o[3] > 0x32 && (d->port != 0x80 || o[3] || (a & 0xfe0000) == 0x7e0000 || (!(a & 0x400000) && (a & 0xffff) < 0x2000))) ||
	    sn.joy_busy || room <= 0)
		return 0;
	if (p ? page_mask[a >> 13] != 0x1fff : !chip || !chip->dma || no_a_bus(a) || cpu_register(a))
		return 0;
	if (n > (unsigned)room)
		n = (unsigned)room;
	if (step > 0 && n > 0x2000 - in)
		n = 0x2000 - in;
	if (step < 0 && n > in + 1)
		n = in + 1;
	by = step;
	if (chip && chip->dma && (other = chip->dma((unsigned)(d - sn.dma), a, n)) != NULL) {
		p = other;
		by = 1;
	} else if (p)
		p += in;
	else
		return 0;
	if (d->port == 0x18 && (d->param & 7) == 1 && by > 0 && !(k & 1))
		i = ppu_words(p, n);
	p += i * by;
	if (d->port == 0x80)
		for (; i < n; i++, p += by) {
			sn.wram[sn.wmadd] = *p;
			sn.wmadd = (sn.wmadd + 1) & 0x1ffff;
		}
	for (; i < n; i++, p += by)
		ppu_write((unsigned)d->port + o[(k + i) & 3], *p);
	sn.mdr = p[-by];
	sn.clock += 8 * n;
	sn.h += (int32_t)(8 * n);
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

	if (sn.hdma_init_due && !sn.hdmaen)
		hdma_init();			/* that takes no time */
	if (!bus_wanted())
		return;
	if (pieces() && !(sn.dma_on | sn.hdma_init_due) && (time = hdma_simple(sn.hdma_due, wait)) != 0) {	/* the usual one */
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

	if (port < 0x40)
		v = ppu_read(port);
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
		ppu_write(port, v);
		if (port == 0x33)
			changed();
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
	if (p)
		p[a & page_mask[a >> 13]] = v;
	else if (!(a & 0x400000) && o >= 0x2100 && o < 0x2200)
		b_write(o & 0xff, v);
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
static void cpu_frame(void) { }
#endif

void snes_frame(void)
{
	sn.frame_done = 0;
	changed();			/* a state may have been loaded */
	if (!snes_trace)
		cpu_frame();		/* the fast processor, if there is one */
	while (!sn.frame_done)
		step();
	ppu_finish();
	apu_finish();
	if (chip && chip->run)
		chip->run(sn.clock);
}

/* everything but the memories; those of the sound side begin anew, too */
static void start(int reset)
{
	ref_t *c = &sn.cpu;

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
