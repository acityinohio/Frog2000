/* SPDX-License-Identifier: MIT
 *
 * machine.c: what holds the parts together: the bus of the processor with its registers, both DMA units, the pads, the
 * interrupt lines, power, reset and the picture as a unit of time.
 *
 * The simple version goes clock by clock.  bus_read() and bus_write() are one clock each: first the DMA units may take
 * clocks in front of a read, then the access itself, then end_of_clock(): every part does what happens up to the next
 * access, and the processor is told what its interrupt lines were.  cpu.h calls them.
 *
 * What a fast version can share stands in front of that and takes the number of the clock: registers, pads, dma().
 *
 * The chip has two data buses.  The outer one goes to the cartridge and everybody else: nes.cpu.bus.  The inner one,
 * nes.cpu.inner, is the same but for two things: what $4015 gives stays inside, and the bytes of samples go past it.
 * Where nobody drives a line, it keeps what was on it last.  (facts/cpu.md 16; "Internal Data Bus" in AccuracyCoin)
 *
 * The chip also has two address buses: the one of the processor proper, which keeps its address while a DMA stops it,
 * and the outer one.  Registers of the sound part and the pads are chosen by bits 15-5 of the first and bits 4-0 of the
 * second (14.5).  So a DMA can hit them, and it does in games: that is how button presses get lost.
 *
 * Sources: facts/cpu.md sections 9 to 17, whose numbers stand in the code; the texts in the source of AccuracyCoin
 * (MIT, a test program for the console), for the two data buses, the strobe and the runs of reads at the pads.
 * No source of an emulator was read for it.
 *
 * What nobody knows, and how it is done here:
 * - Which phase the DMA units and the picture have at power on is chance (2.5, 2.6).  Here clock 0 is a get clock.
 * - Memory at power on: all 0, one of the patterns that were seen on consoles.
 * - How PAL consoles keep registers out of a DMA (14.8, 19.5): here they see only the read that counts.
 * - A DMC DMA that reads from the address of a pad: the sample gets the byte of the cartridge, the bus keeps the five
 *   low bits of the pad and the three high ones of the cartridge.  The second is measured, the first is not (19.11).
 * - This is an NES-001 (19.16): a pad sees reads that follow each other without a gap as one.
 */
#include <string.h>
#include "nes.h"

#ifndef CPU_ASM
nes_t nes;				/* in the fast version it stands behind the maps of the assembly: cpu_mips.h */
#endif
void (*nes_trace)(void);

/* ---------------------------------------------------------------- the two kinds of clocks */

/* DMA units read in get clocks and write in put clocks (1.4, 10.4) */
static inline bool is_get(int32_t clock)
{
	return !((clock + nes.cpu.odd) & 1);
}

/* ---------------------------------------------------------------- the pads (facts 17, 14.3) */

/* Which clock lines of the ports are low: in this clock, in the one before.  Bit 0: 4016, bit 1: 4017.  A line that
 * stays low from one clock to the next is one pulse for the pad: it gives the same bit again.  It is not part of the
 * state: a picture begins with both lines high, whatever the last instruction did */
static uint8_t pad_bit[2];			/* what each pad gave at the beginning of its pulse */
#ifdef CPU_ASM					/* cpu_mips.h does the same seldom, and wants to know what each access changed */
static uint8_t pad_read(unsigned port, int32_t clock);
static void pads_strobe(uint8_t v, int32_t clock);
static void touched(uint16_t a, uint16_t held, bool write, int32_t clock);
static void plan_apu(int32_t clock);
#else
static inline void touched(uint16_t a, uint16_t held, bool write, int32_t clock) { (void)a, (void)held, (void)write, (void)clock; }
static inline void plan_apu(int32_t clock) { (void)clock; }
static uint8_t pads_low, pads_were_low;

static void pads_strobe(uint8_t v, int32_t clock)
{
	(void)clock;
	nes.cpu.strobe = v;
}
static uint8_t pad_read(unsigned port, int32_t clock)
{
	(void)clock;
	if (!(pads_were_low >> port & 1)) {
		if (nes.cpu.strobe_line) {
			pad_bit[port] = nes.cpu.pressed[port] & 1;		/* 17.3: always A, and nothing moves */
		} else {
			pad_bit[port] = nes.cpu.shift[port] & 1;
			nes.cpu.shift[port] = (uint8_t)(nes.cpu.shift[port] >> 1 | 0x80);	/* 17.4: then ones */
		}
	}
	pads_low |= (uint8_t)(1 << port);
	return pad_bit[port];
}

/* At the end of a get clock the line of the strobe takes what is in the register.  A strobe of one clock (DEC $4016)
 * can pass unseen: "Controller Strobing" in AccuracyCoin.  While it is 1 the pads take in their buttons all the time */
static inline void pads_end_of_clock(int32_t clock)
{
	pads_were_low = pads_low;
	pads_low = 0;
	if (!is_get(clock))
		return;
	if (nes.cpu.strobe_line | nes.cpu.strobe)
		memcpy(nes.cpu.shift, nes.cpu.pressed, 2);
	nes.cpu.strobe_line = nes.cpu.strobe;
}
#endif

/* ---------------------------------------------------------------- one access, without its clock (facts 15, 16) */

enum { BY_PROCESSOR, BY_SPRITES, BY_SAMPLES };

/* is there plain memory, which does nothing when it is read? */
static inline bool is_memory(uint16_t a)
{
	return a < 0x2000 || (a >= 0x4020 && nes_rd[a >> 11]);
}

/* a: the address on the outer bus; held: the one of the processor.  The answer is what the processor or the DMA unit
 * gets */
static uint8_t read_at(uint16_t a, uint16_t held, unsigned who, int32_t clock)
{
	uint8_t v = nes.cpu.bus, inside, outside;
	uintptr_t there = 0;

	if (a < 0x2000)
		v = nes.ram[a & 0x7ff];
	else if (a < 0x4000)
		v = ppu_read(a & 7, clock);
	else if (a >= 0x4020)
		v = (there = nes_rd[a >> 11]) ? *(const uint8_t *)(there + a) : cart_read(a, clock);
	inside = outside = v;
	if ((held & 0xffe0) == 0x4000 && (who == BY_PROCESSOR || nes.region != PAL))
		switch (a & 0x1f) {
		case 0x15:
			inside = (uint8_t)((apu_read(clock) & ~0x20) | (nes.cpu.inner & 0x20));		/* 15.3 */
			break;
		case 0x16:
		case 0x17:
			inside = v = (uint8_t)((v & 0xe0) | pad_read(a & 1, clock));	/* 17.6 */
			break;
		}
	nes.cpu.bus = v;
	if ((a >= 0x2000 && !there) || (held & 0xffe0) == 0x4000)		/* not where only memory was read */
		touched(a, held, false, clock);
	if (who == BY_SAMPLES)
		return outside;						/* 19.11 */
	nes.cpu.inner = inside;
	return inside;
}

static void write_at(uint16_t a, uint8_t v, int32_t clock)
{
	uintptr_t there;

	nes.cpu.bus = nes.cpu.inner = v;
	if (a < 0x2000) {
		nes.ram[a & 0x7ff] = v;
	} else if (a < 0x4000) {
		ppu_write(a & 7, v, clock);
	} else if (a >= 0x4020) {
		if ((there = nes_wr[a >> 11])) {
			*(uint8_t *)(there + a) = v;
			return;
		}
		cart_write(a, v, clock);
	} else if (a == 0x4014) {
		nes.cpu.sprite_page = v;				/* 11.5: the last one counts */
		nes.cpu.sprite_dma = 1;
	} else if (a == 0x4016) {
		pads_strobe(v & 1, clock);
	} else if (a < 0x4018) {
		apu_write(a & 0x1f, v, clock);
	}
	if (a >= 0x2000)
		touched(a, a, true, clock);
}

/* ---------------------------------------------------------------- the DMA units (facts 10 to 14) */

static void end_of_clock(void);

/* does the unit of the samples try to stop the processor in this clock, or has it done so already? */
static inline bool samples_want(int32_t clock)
{
	return nes.apu.dmc_want && clock >= nes.apu.dmc_when;
}
static inline bool dma_wants(int32_t clock)
{
	return nes.cpu.sprite_dma || samples_want(clock);
}

/* The processor wants to read from a, and at least one unit stops it.  Each round is one clock.  Both units count for
 * themselves (13.1): the first clock of each is its halt; the one of the samples has another one in which it does
 * nothing.  Then each waits for its kind of clock.  In a clock that no unit uses, the processor repeats its read */
static void dma(uint16_t a)
{
	unsigned sprites = nes.cpu.sprite_dma ? 0 : 512;	/* accesses that are done: read, write, read ... */
	int32_t first = nes.clk, samples = NEVER;			/* their halt clocks */
	uint8_t byte = 0;

	nes.cpu.sprite_dma = 0;
	while (sprites < 512 || samples_want(nes.clk)) {
		int32_t clock = nes.clk;
		bool get = is_get(clock);

		if (!samples_want(clock)) {
			samples = NEVER;
		} else if (nes.apu.dmc_want == 3) {			/* 12.6: one clock, and that is all */
			nes.apu.dmc_want = 0;
			nes.apu.dmc_when = NEVER;
			plan_apu(clock - 1);
		} else if (samples == NEVER) {
			samples = clock;
		}
		if (get && clock >= samples + 2) {
			apu_dmc_byte(read_at(0x8000 | nes.apu.dmc_at, a, BY_SAMPLES, clock), clock);
			plan_apu(clock);
			samples = NEVER;				/* another one at once begins with its halt */
		} else if (get && sprites < 512 && clock > first) {
			byte = read_at((uint16_t)(nes.cpu.sprite_page << 8 | sprites / 2), a, BY_SPRITES, clock);
			sprites++;
		} else if (sprites & 1) {			/* always a put clock: the one behind its read */
			write_at(0x2004, byte, clock);
			sprites++;
		} else if (nes.region != PAL || is_memory(a)) {		/* 14.8 */
			read_at(a, a, BY_PROCESSOR, clock);
		}
		end_of_clock();
	}
}

/* The picture is over, and every part is there already.  Nobody can know what is on the buses now if the next byte of
 * the program comes from memory: so nothing is */
static void picture_over(void)
{
	int32_t clocks = nes.clk;

	if (is_memory(nes.cpu.pc))
		nes.cpu.bus = nes.cpu.inner = 0;
	ppu_rebase(clocks);
	apu_rebase(clocks);
	cart_rebase(clocks);
	nes.cpu.odd = (nes.cpu.odd + clocks) & 1;
	nes.clk = 0;
}

#ifdef CPU_ASM
#include "cpu_mips.h"
#else
/* ---------------------------------------------------------------- clock by clock: what a fast version replaces */

static bool nmi_level;				/* the line in the last clock; made again when a picture begins */

#include "cpu.h"

static void end_of_clock(void)
{
	int32_t clock = nes.clk++;
	bool level;

	pads_end_of_clock(clock);
	ppu_to(clock + 1);
	apu_to(clock + 1);
	cart_to(clock + 1);
	level = ppu_nmi(clock);
	cpu_lines(level && !nmi_level, nes.apu.seq_irq || nes.apu.dmc_irq || nes.board.irq);	/* 9.2, 9.10 */
	nmi_level = level;
}

uint8_t bus_read(uint16_t a)
{
	uint8_t v;

	if (dma_wants(nes.clk))
		dma(a);
	v = read_at(a, a, BY_PROCESSOR, nes.clk);
	end_of_clock();
	return v;
}

void bus_write(uint16_t a, uint8_t v)
{
	if (nes.apu.dmc_want == 3 && samples_want(nes.clk)) {		/* 12.6: it does not wait for the next read */
		nes.apu.dmc_want = 0;
		nes.apu.dmc_when = NEVER;
	}
	write_at(a, v, nes.clk);
	end_of_clock();
}

void nes_frame(void)
{
	pads_low = pads_were_low = 0;
	nmi_level = ppu_nmi(nes.clk - 1);
	while (!nes.ppu.over) {
		if (nes_trace)
			nes_trace();
		cpu_step();
	}
	picture_over();
}
static void cpu_ready(void) { }
#endif

/* ---------------------------------------------------------------- power, reset, states */

/* The processor comes up with S = 0 and everything else 0, and the sequence of the reset makes S = FD and I = 1 of it
 * (4.1, 4.2); it is the first thing in the first picture */
void nes_power(void)
{
	memset(&nes, 0, sizeof nes);
	nes.region = cart.region;
	for (unsigned i = 0; i < sizeof nes.ram; i++)
		nes.ram[i] = i & 4 ? 0xff : 0;		/* facts/cpu.md 4.5 */
	nes.cpu.take = TAKE_RESET;
	nes.apu.dmc_when = NEVER;
	cart_power();
	cart_maps();
	ppu_power();
	apu_power();
	cpu_ready();
}

void nes_reset(void)
{
	nes.cpu.take = TAKE_RESET;
	nes.cpu.sprite_dma = 0;
	cart_reset();
	ppu_reset();
	apu_reset();
}

void nes_saving(void) { apu_saving(); }

void nes_loaded(void)
{
	cart_maps();
	ppu_loaded();
	apu_loaded();
	cpu_ready();
}

bool nes_fits(const nes_t *n)
{
	const cpu_t *c = &n->cpu;

	return n->region == nes.region && n->clk == 0 && !(c->p & (FLAG_B | FLAG_U)) && c->take <= TAKE_RESET &&
		c->nmi_late <= 1 && c->jammed <= 1 && c->odd <= 1 && c->sprite_dma <= 1 && c->strobe <= 1 &&
		c->strobe_line <= 1 && ppu_fits(&n->ppu) && apu_fits(&n->apu) && cart_fits(&n->board);
}

uint8_t nes_peek(uint16_t a)
{
	if (a < 0x2000)
		return nes.ram[a & 0x7ff];
	return is_memory(a) ? *(const uint8_t *)(nes_rd[a >> 11] + a) : 0;
}
