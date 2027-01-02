/* SPDX-License-Identifier: MIT
 *
 * cart.c: what is in a file, where a cartridge shows it, and the boards that most games have.
 *
 * cart_load() reads the file (iNES, NES 2.0, and the older ones with text in the head), makes a copy of program and
 * patterns at round addresses and chooses a board.  The helpers of boards.h (prg8, chr1, mirror ...) put a bank in its
 * place: they set nes_rd, nes_wr, nes_vrd and nes_vwr, which are all that processor and picture chip look at as long
 * as a place is plain memory.  A board keeps in nes.board what was written to it; its maps() makes all places from
 * that, and its write() changes only the places that are others now.
 *
 * Here: 0, 1 (155), 2, 3, 4 (118, 119), 5, 7, 9, 10, 11, 13, 34, 64 (158), 66, 69, 71, 206.  The rest is in boards.c.
 *
 * For whoever wants to know interrupts in advance:
 * - MMC3.  Its state is count, latch, irq_on and the wish to reload (reg[11]).  It changes only with a step; a step is
 *   a rise of A12 behind at least 3 clocks of 0 (a12_rises(); when[0] is the clock in which A12 fell).  The next
 *   interrupt comes with step number (wish or count == 0 ? latch + 1 : count) from now; with the old kind of chip
 *   there is none if count and latch are both 0 and nobody has a wish.  In which dots of a line the steps are:
 *   facts/ppu.md 7.9.  The clock in which the processor sees it is in when[1].
 * - MMC5.  One step a line, with the second access in it (dots 3 and 4), while the picture is on.
 * - RAMBO-1 in its other mode, FME-7: they count clocks.  cart_irq_at() is exact as long as nobody writes.
 *
 * Sources: facts/cartridges.md; "M4.7" and so on in the comments are its numbers.  The save files of the core that was
 * there before, found out by running it with a program of our own (see "the battery").
 * No source of an emulator was read for it.
 *
 * What nobody knows, or what the file does not say, and how it is done here:
 * - A file in the old form does not say how much memory there is at 6000.  Every board has 8 KiB then, the MMC1 32 (if
 *   the patterns are memory) and the MMC5 64, in the form that has room for all real ones (M5.5, mmc1_ram()).
 *   With an MMC3 it is there from the first write on (perhaps_no_ram()).
 * - Which chip of an MMC3 it is: the new kind (M4.13), if the file does not say submapper 4, or 1 for an MMC6.  An MMC6
 *   in an old file shows itself by bit 5 of 8000, which no program for an MMC3 has a reason to set.
 * - A file that is too short: the missing part reads as FF; if the first address of the program is in it, it is
 *   refused.
 * - Conflicts on the bus (2.12) when the file does not say it (O19): only for 3, 13, 34 (BNROM) and 66.
 * - MMC5: the chip without an A.  Its timer, its pins and what it does with 2002, 2005, 4014 and reads of FFFA in the
 *   middle of a picture are left out (M5.25, M5.27, M5.32).  It is told by the picture chip what an access is
 *   for; the real one counts them and has to be right at it (M5.10).
 * - MC-ACC and T9552 are like the MMC3 of Sharp (O4).
 */
#include <stdlib.h>
#include <string.h>
#include "boards.h"

cart_t cart;
uint8_t *nes_more;
uint32_t nes_more_size;
uintptr_t nes_rd[32], nes_wr[32], nes_vrd[16], nes_vwr[16];
uint8_t nes_map_new;
uint8_t nes_vrd_new, nes_exram_seen;

static const board_kind_t *kind;
static void *blocks[4];			/* what malloc() gave for program, patterns, memory and the painter's patterns */
static uint8_t trainer[512];		/* 1.6 */
static bool has_trainer;
static bool ram_told;			/* the file says how much memory there is */

#define R (nes.board.reg)

static uint32_t least(uint32_t a, uint32_t b) { return a < b ? a : b; }

/* ---------------------------------------------------------------- banks */

/* Which of the count banks is number n?  Negative: from the end.  Upper bits without a wire do not count (2.6).  If
 * count is no power of two, there are several chips, the largest first, and the last one repeats (O11) */
static uint32_t bank_of(int n, uint32_t count)
{
	uint32_t at = (uint32_t)n, from = 0, part = 1;

	if (n < 0)
		at = (uint32_t)(n + (int)count) < count ? (uint32_t)(n + (int)count) : 0;
	if (at < count || !count)
		return count ? at : 0;
	while (part < count)
		part <<= 1;
	at &= part - 1;
	while (at >= count) {			/* behind the largest chip: take it away, and look among the others */
		while (part > count)
			part >>= 1;
		at -= part, from += part, count -= part;
		while (part / 2 >= count)
			part >>= 1;
		at &= part - 1;
	}
	return from + at;
}

static inline void piece_is(unsigned i, uintptr_t rd, uintptr_t wr)		/* 2 KiB */
{
	nes_map_new |= (uint8_t)((nes_rd[i] != rd || nes_wr[i] != wr) << (i >> 2));
	nes_rd[i] = rd;
	nes_wr[i] = wr;
}
/* 8 KiB of program at 4 pieces of 2 KiB, beginning with number first */
static void program_at(unsigned first, int bank)
{
	uintptr_t less = (uintptr_t)cart.prg + (bank_of(bank, cart.prg_size >> 13) << 13) - (first << 11);

	for (unsigned i = first; i < first + 4; i++)
		piece_is(i, less, 0);
}

/* 2.20: an old file does not say whether there is memory at 6000, and a game with an MMC3 wants that nobody answers
 * there (M4.26).  So nobody does until something was written: before that, memory without a battery has no sense */
static bool perhaps_no_ram(void)
{
	return cart.mapper == 4 && !ram_told && !cart.battery_size && !nes.board.ram_used;
}

/* 8 KiB of memory; less than that is repeated (2.18) */
static void memory_at(unsigned first, int bank, int readable, int writable)
{
	readable = readable && !(first == 12 && perhaps_no_ram());
	for (unsigned i = 0; i < 4; i++) {
		uintptr_t less = 0;

		if (readable && cart.prg_ram_size >= 0x800)
			less = (uintptr_t)cart.prg_ram - ((first + i) << 11) +
				(bank_of((int)(bank_of(bank, (cart.prg_ram_size + 0x1fff) >> 13) * 4 + i),
				cart.prg_ram_size >> 11) << 11);
		piece_is(first + i, less, writable ? less : 0);
	}
}

void prg8(unsigned place, int bank) { program_at(16 + (place & 3) * 4, bank); }
void prg16(unsigned place, int bank)
{
	program_at(16 + (place & 1) * 8, bank * 2);
	program_at(20 + (place & 1) * 8, bank * 2 + 1);
}
void prg32(int bank)
{
	for (int i = 0; i < 4; i++)
		prg8((unsigned)i, bank * 4 + i);
}
void prg8_ram(unsigned place, int bank, int writable) { memory_at(16 + (place & 3) * 4, bank, 1, writable); }
void ram6000(int bank, int readable, int writable) { memory_at(12, bank, readable, writable); }
void rom6000(int bank) { program_at(12, bank); }

static void pattern_at(unsigned piece, unsigned address, int bank, bool rom)
{
	uint32_t size = rom ? cart.chr_size : cart.chr_ram_size;
	uintptr_t less = (uintptr_t)(rom ? cart.chr : cart.chr_ram) + (bank_of(bank, size >> 10) << 10) - address;

	if (!size)
		less = 0;
	nes_vrd_new |= nes_vrd[piece] != less;
	nes_vrd[piece] = less;
	nes_vwr[piece] = rom ? 0 : less;
}
void chr1(unsigned place, int bank) { pattern_at(place & 7, (place & 7) << 10, bank, cart.chr); }
void chr1_ram(unsigned place, int bank) { pattern_at(place & 7, (place & 7) << 10, bank, false); }
void chr2(unsigned place, int bank)
{
	for (int i = 0; i < 2; i++)
		chr1((place & 3) * 2 + (unsigned)i, bank * 2 + i);
}
void chr4(unsigned place, int bank)
{
	for (int i = 0; i < 4; i++)
		chr1((place & 1) * 4 + (unsigned)i, bank * 4 + i);
}
void chr8(int bank)
{
	for (int i = 0; i < 8; i++)
		chr1((unsigned)i, bank * 8 + i);
}

/* ---------------------------------------------------------------- name tables */

static void table_at(unsigned table, uint8_t *p, bool writable)		/* p: NULL, nobody answers */
{
	table &= 3;
	for (unsigned i = 8 + table; i < 16; i += 4) {			/* 2.10: 3000 is 2000 */
		uintptr_t at = p ? (uintptr_t)p - (i << 10) : 0;

		nes_vrd_new |= nes_vrd[i] != at;
		nes_vrd[i] = at;
		nes_vwr[i] = writable ? at : 0;
	}
}
void chr1_as_names(unsigned table, int bank)
{
	uint8_t *p = cart.chr ? cart.chr : cart.chr_ram;

	table_at(table, p + (bank_of(bank, (cart.chr ? cart.chr_size : cart.chr_ram_size) >> 10) << 10), !cart.chr);
}
void names(unsigned table, unsigned which) { table_at(table, nes.vram + (which & 3) * 0x400, true); }
void mirror(unsigned how)
{
	static const uint8_t which[5][4] = {		/* 2.9 */
		[MIRROR_DOWN] = { 0, 1, 0, 1 }, [MIRROR_ACROSS] = { 0, 0, 1, 1 }, [MIRROR_LOW] = { 0, 0, 0, 0 },
		[MIRROR_HIGH] = { 1, 1, 1, 1 }, [MIRROR_FOUR] = { 0, 1, 2, 3 } };

	nes.board.mirror = (uint8_t)how;
	for (unsigned i = 0; how < 5 && i < 4; i++)
		names(i, which[how][i]);
}

uint8_t cart_byte(uint16_t a)
{
	uintptr_t there = nes_vrd[a >> 10 & 15];

	return there ? *(const uint8_t *)(there + (a & 0x3fff)) : (uint8_t)a;			/* 2.17 */
}

/* ---------------------------------------------------------------- 0, and the boards with one latch */

static uint8_t nobody(uint16_t a, int32_t clock) { (void)a, (void)clock; return nes.cpu.bus; }		/* 2.16 */
static void no_write(uint16_t a, uint8_t v, int32_t clock) { (void)a, (void)v, (void)clock; }

/* M0.1; M0.5: with 48 KiB it is an NROM-368, whose program begins at 4800, 2 KiB behind the start of the file's */
static void nrom_maps(void)
{
	prg16(0, 0);
	prg16(1, -1);
	chr8(0);
	if (cart.prg_size == 0xc000 && cart.mapper == 0) {
		for (unsigned i = 9; i < 32; i++)
			nes_rd[i] = (uintptr_t)cart.prg - 0x4000, nes_wr[i] = 0;
	}
}

/* UxROM (M2), CNROM (M3), AxROM (M7), Color Dreams (M11), CPROM (M13), GNROM (M66).  reg[0]: what was written last */
static void uxrom_maps(void) { prg16(0, R[0]); prg16(1, -1); chr8(0); }
static void uxrom_write(uint16_t a, uint8_t v, int32_t clock)
{
	(void)clock;
	if (a >= 0x8000 && v != R[0])
		prg16(0, R[0] = v);
}

static void cnrom_maps(void) { prg16(0, 0); prg16(1, -1); chr8(R[0]); }
static void cnrom_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000 && v != R[0]) {
		ppu_to(clock);
		chr8(R[0] = v);
	}
}

static void axrom_maps(void) { prg32(R[0] & 15); chr8(0); mirror(R[0] & 16 ? MIRROR_HIGH : MIRROR_LOW); }
static void axrom_write(uint16_t a, uint8_t v, int32_t clock)
{
	uint8_t other = v ^ R[0];

	if (a < 0x8000)
		return;
	R[0] = v;
	if (other & 15)
		prg32(v & 15);			/* M7.2: bit 3 */
	if (other & 16) {
		ppu_to(clock);
		mirror(v & 16 ? MIRROR_HIGH : MIRROR_LOW);
	}
}

static void dreams_maps(void) { prg32(R[0] & 3); chr8(R[0] >> 4); }
static void gnrom_maps(void) { prg32(R[0] >> 4); chr8(R[0] & 15); }			/* M66.2 */
static void cprom_maps(void) { prg32(0); chr4(0, 0); chr4(1, R[0] & 3); }
static void latch_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x8000 && v != R[0]) {
		ppu_to(clock);
		R[0] = v;
		kind->maps();
	}
}

/* 34 (M34): two boards.  BNROM: reg[0] the bank of the program.  NINA-001: reg[0-2]: what was written to 7FFD-7FFF */
static bool is_nina(void)
{
	return cart.submapper == 1 || (cart.submapper != 2 && cart.chr && cart.chr_size > 0x2000);
}
static void m34_maps(void)
{
	if (!is_nina()) {
		prg32(R[0]);
		chr8(0);
		return;
	}
	prg32(R[0] & 1);
	chr4(0, R[1] & 15);
	chr4(1, R[2] & 15);
	nes_wr[15] = 0;				/* M34.2: the memory gets it too */
}
static void m34_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (!is_nina()) {
		if (a >= 0x8000)
			prg32(R[0] = v);
	} else if (a >= 0x7800 && a < 0x8000) {
		if (nes_rd[15])
			*(uint8_t *)(nes_rd[15] + a) = v;
		if (a >= 0x7ffd) {
			ppu_to(clock);
			R[a - 0x7ffd] = v;
			m34_maps();
		}
	}
}

/* 71 (M71).  reg[0]: bank, reg[1]: 1 + bit 4 of 9000, once that was written: only Fire Hawk does */
static void m71_maps(void)
{
	prg16(0, R[0] & 15);
	prg16(1, -1);
	chr8(0);
	if (R[1])
		mirror(R[1] & 16 ? MIRROR_HIGH : MIRROR_LOW);
}
static void m71_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0xc000) {
		prg16(0, (R[0] = v) & 15);
	} else if (a >= 0x9000 && a < 0xa000) {
		ppu_to(clock);
		mirror((R[1] = (v & 16) | 1) & 16 ? MIRROR_HIGH : MIRROR_LOW);
	}
}

/* 206 (M206).  reg[0-7]: the numbers, reg[8]: which of them comes next */
static void m206_maps(void)
{
	if (cart.submapper == 1) {
		prg32(0);			/* M206.2 */
	} else {
		prg8(0, R[6]);
		prg8(1, R[7]);
		prg16(1, -1);
	}
	chr2(0, R[0] >> 1);
	chr2(1, R[1] >> 1);
	for (unsigned i = 0; i < 4; i++)
		chr1(4 + i, R[2 + i]);
}
static void m206_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a < 0x8000 || a >= 0xa000)
		return;
	if (!(a & 1)) {
		R[8] = v & 7;
		return;
	}
	if (R[8] < 6)
		ppu_to(clock);
	R[R[8] & 7] = v & 0x3f;
	m206_maps();
}
static void m206_power(void)
{
	static const uint8_t at_first[8] = { 0, 2, 4, 5, 6, 7, 0, 1 };

	memcpy(R, at_first, 8);
}

/* ---------------------------------------------------------------- 1, 155: MMC1 */

/* reg[0-3]: control, both CHR registers, PRG.  reg[4], reg[5]: the shift register and how many bits it has.  reg[6]:
 * this board has more than 8 KiB at 6000 (see mmc1_ram()).  when[0]: the clock of the last write */
enum { M1_CONTROL, M1_CHR, M1_CHR1, M1_PRG, M1_BITS, M1_N, M1_LARGE };

/* M1.11: the bits of a CHR register that switch something else than patterns */
static uint8_t mmc1_others(void)
{
	bool small = !cart.chr || cart.chr_size <= 0x2000;
	uint8_t bits = cart.prg_size > 0x40000 ? 0x10 : 0;

	if (cart.prg_ram_size > 0x4000)
		return small ? bits | 0x1c : bits;
	if (cart.prg_ram_size > 0x2000)
		return bits | (small ? 8 : 0x10);
	return small && cart.prg_ram_size ? 0x10 : bits;
}

/* Which 8 KiB are at 6000 with the CHR register chr?  -1: none.
 * M1.15: if only one of two chips has the battery it is the second (SxROM), and the battery memory lies in front.
 * An old file does not say which board it is.  Then there are 32 KiB, switched as on the SXROM; a SOROM, which has no
 * bit 2, finds its two chips in banks 0 and 2, and an SNROM stays in bank 0.  Bit 4 turns the memory of an SNROM off
 * (M1.14), but not that of the larger boards, so it does not count any more once bits 3-2 were used */
static int mmc1_ram(uint8_t chr)
{
	bool small = !cart.chr || cart.chr_size <= 0x2000;

	if (!cart.prg_ram_size || (R[M1_PRG] & 0x10 && cart.mapper != 155))
		return -1;
	if (cart.prg_ram_size > 0x4000) {
		if (!ram_told && !R[M1_LARGE] && chr & 0x10 && cart.prg_size <= 0x40000)
			return -1;
		return small ? chr >> 2 & 3 : 0;
	}
	if (cart.prg_ram_size > 0x2000) {
		int bank = small ? chr >> 3 & 1 : chr >> 4 & 1;

		return cart.battery_size == 0x2000 ? !bank : bank;
	}
	return small && chr & 0x10 && cart.prg_size <= 0x40000 ? -1 : 0;
}

/* Which 16 KiB are at 8000 (place 0) and C000 (1)?  M1.7, M1.9, M1.13 */
static int mmc1_program(unsigned place, uint8_t chr)
{
	int half = cart.prg_size > 0x40000 ? chr & 0x10 : 0, bank = R[M1_PRG] & 15, last = 15, first = 0;

	if (cart.submapper == 5)
		return (int)place;			/* M1.16 */
	if (cart.mapper == 155 && R[M1_PRG] & 0x10)
		first = bank & 8, last = first | 7;
	switch (R[M1_CONTROL] >> 2 & 3) {
	case 2: return half | (place ? bank : first);
	case 3: return half | (place ? last : bank);
	default: return half | (bank & 14) | (int)place;
	}
}

/* M1.12: with 4 KiB of patterns in each half both registers can differ in a bit that switches something else.  Then
 * the picture chip switches it while it reads.  No game does that; here nothing is in the tables then, and each access
 * asks */
static bool mmc1_torn(void)
{
	return R[M1_CONTROL] & 0x10 && (R[M1_CHR] ^ R[M1_CHR1]) & mmc1_others();
}
static uint8_t mmc1_chr_now(int32_t clock)
{
	return ppu_address(clock) & 0x1000 ? R[M1_CHR1] : R[M1_CHR];
}

static void mmc1_prg(void)
{
	int ram = mmc1_ram(R[M1_CHR]);

	if ((cart.torn = mmc1_torn())) {
		memset(nes_rd + 12, 0, 20 * sizeof nes_rd[0]);
		memset(nes_wr + 12, 0, 20 * sizeof nes_wr[0]);
		nes_map_new |= 0xf8;
		return;
	}
	ram6000(ram, ram >= 0, ram >= 0);
	prg16(0, mmc1_program(0, R[M1_CHR]));
	prg16(1, mmc1_program(1, R[M1_CHR]));
}
static void mmc1_chr(void)
{
	if (R[M1_CONTROL] & 0x10) {
		chr4(0, R[M1_CHR]);
		chr4(1, R[M1_CHR1]);
	} else {
		chr8(R[M1_CHR] >> 1);
	}
}
static void mmc1_mirror(void)
{
	static const uint8_t how[4] = { MIRROR_LOW, MIRROR_HIGH, MIRROR_DOWN, MIRROR_ACROSS };

	if (cart.submapper != 7)			/* M1.17 */
		mirror(how[R[M1_CONTROL] & 3]);
}
static void mmc1_maps(void) { mmc1_prg(); mmc1_chr(); mmc1_mirror(); }
static void mmc1_power(void) { R[M1_CONTROL] = 0x0c; }			/* M1.10 */

static void mmc1_set(unsigned reg, uint8_t v, int32_t clock)
{
	uint8_t other = v ^ R[reg];

	if (!other)
		return;
	if (reg != M1_PRG)
		ppu_to(clock);
	R[reg] = v;
	if (reg == M1_CHR || reg == M1_CHR1) {
		if (!ram_told && !R[M1_LARGE] && v & 0x0c && (!cart.chr || cart.chr_size <= 0x2000)) {
			R[M1_LARGE] = 1;
			other = 0xff;
		}
		mmc1_chr();
		if (other & mmc1_others())
			mmc1_prg();
	} else if (reg == M1_PRG) {
		unsigned mode = R[M1_CONTROL] >> 2 & 3;

		if (other & 0x10 || cart.mapper == 155 || cart.torn) {
			mmc1_prg();
		} else {					/* the usual case, some hundred times a picture */
			if (mode != 2)
				prg16(0, mmc1_program(0, R[M1_CHR]));
			if (mode != 3)
				prg16(1, mmc1_program(1, R[M1_CHR]));
		}
	} else {
		if (other & 3)
			mmc1_mirror();
		if (other & 0x10)
			mmc1_chr();
		if (other & 0x1c)
			mmc1_prg();
	}
}

static void mmc1_write(uint16_t a, uint8_t v, int32_t clock)
{
	bool behind = nes.board.when[0] == clock - 1;
	int ram;

	if (a < 0x8000) {
		if (a >= 0x6000 && cart.torn && (ram = mmc1_ram(mmc1_chr_now(clock))) >= 0)
			cart.prg_ram[bank_of(ram, cart.prg_ram_size >> 13) << 13 | (a & 0x1fff)] = v;
		return;
	}
	nes.board.when[0] = clock;
	if (v & 0x80) {					/* M1.3 */
		R[M1_BITS] = R[M1_N] = 0;
		mmc1_set(M1_CONTROL, R[M1_CONTROL] | 0x0c, clock);
	} else if (!behind) {				/* M1.5 */
		R[M1_BITS] |= (uint8_t)((v & 1) << (R[M1_N] & 7));
		if (++R[M1_N] >= 5) {			/* M1.4 */
			v = R[M1_BITS] & 31;
			R[M1_BITS] = R[M1_N] = 0;
			mmc1_set(a >> 13 & 3, v, clock);
		}
	}
}
static uint8_t mmc1_read(uint16_t a, int32_t clock)
{
	uint8_t chr;
	int ram;

	if (a < 0x6000 || !cart.torn)
		return nes.cpu.bus;
	chr = mmc1_chr_now(clock);
	if (a >= 0x8000)
		return cart.prg[bank_of(mmc1_program(a >> 14 & 1, chr) * 2 + (a >> 13 & 1), cart.prg_size >> 13) << 13 |
			(a & 0x1fff)];
	ram = mmc1_ram(chr);
	return ram < 0 ? nes.cpu.bus : cart.prg_ram[bank_of(ram, cart.prg_ram_size >> 13) << 13 | (a & 0x1fff)];
}

/* ---------------------------------------------------------------- what counts the lines: A12 of the picture chip */

/* M4.7: A12 rises, and it was 0 while M2 fell at least three times; M2 falls at the end of each access.  when[0]: the
 * last access before A12 fell, NEVER while it is 1 */
bool a12_rises(uint16_t a, int32_t dot)
{
	int32_t fell = nes.board.when[0], now;

	if ((fell == NEVER) == !!(a & 0x1000))
		return false;
	now = ppu_clock_of(dot);
	nes.board.when[0] = a & 0x1000 ? NEVER : now;
	return a & 0x1000 && now - fell >= 3;
}

/* The interrupt line changes in this dot: the first clock in which the processor sees it.  It looks behind the first
 * dot of its clock, as for the NMI (facts/ppu.md 6.2); mmc3_test_2 4 measures it to the dot */
static int32_t seen_in(int32_t dot) { return ppu_clock_of(dot - 1) + 1; }

/* An interrupt line that gets active at a time which is known: when[1] */
static void line_to(int32_t clock)
{
	if (nes.board.when[1] < clock) {
		nes.board.when[1] = NEVER;
		nes.board.irq = 1;
	}
}

/* ---------------------------------------------------------------- 4, 118, 119: MMC3, MMC6 */

/* reg[0-7]: R0-R7.  reg[8]: select, reg[9]: A000, reg[10]: A001, reg[11]: C001 was written, the next step loads the
 * latch.  reg[12]: it is an MMC6 (the file says it, or it was seen: mmc3_select()) */
enum { M3_SELECT = 8, M3_MIRROR, M3_RAM, M3_WISH, M3_IS6 };

void mmc3_power(void)
{
	static const uint8_t at_first[8] = { 0, 2, 4, 5, 6, 7, 0, 1 };	/* M4.6: the first 8 KiB of patterns */

	memcpy(R, at_first, 8);
	R[M3_IS6] = cart.mapper == 4 && cart.submapper == 1;
	R[M3_RAM] = R[M3_IS6] ? 0 : 0x80;				/* O16 */
	nes.board.when[0] = 0;
}

int mmc3_prg(unsigned place)			/* M4.3 */
{
	if (place == 1)
		return R[7];
	if (place == 3)
		return -1;
	return !place == !(R[M3_SELECT] & 0x40) ? R[6] : -2;
}
unsigned mmc3_chr(unsigned place)		/* M4.4 */
{
	if (R[M3_SELECT] & 0x80)
		place ^= 4;
	return place & 4 ? R[2 + (place & 3)] : (R[place >> 1 & 1] & 0xfeu) | (place & 1);
}
bool mmc3_ram_writable(void) { return (R[M3_RAM] & 0xc0) == 0x80; }

static void mmc3_ram(void)			/* M4.2, M4.23: the memory of an MMC6 has halves of 512 bytes */
{
	if (R[M3_IS6])
		ram6000(0, 0, 0);
	else
		ram6000(0, R[M3_RAM] & 0x80, mmc3_ram_writable());
}
static void mmc3_patterns(unsigned from, unsigned to)
{
	for (unsigned i = from; i < to; i++) {
		unsigned bank = mmc3_chr(i);

		if (cart.mapper == 119 && bank & 0x40) {			/* M119.1 */
			chr1_ram(i, bank & 7);
		} else if (cart.mapper == 118) {			/* M118.2 */
			chr1(i, bank & 0x7f);
			if (i < 4)
				names(i, bank >> 7);
		} else {
			chr1(i, (int)bank);
		}
	}
}
static void mmc3_mirror(void)
{
	if (cart.mapper != 118 && cart.mirror != MIRROR_FOUR && (cart.mapper != 4 || cart.submapper != 2))
		mirror(R[M3_MIRROR] & 1 ? MIRROR_ACROSS : MIRROR_DOWN);
}
void mmc3_maps_in(unsigned prg_and, unsigned prg_or, unsigned chr_and, unsigned chr_or)
{
	for (unsigned i = 0; i < 4; i++)
		prg8(i, (int)(((unsigned)mmc3_prg(i) & prg_and) | prg_or));
	for (unsigned i = 0; i < 8; i++)
		chr1(i, (int)((mmc3_chr(i) & chr_and) | chr_or));
	mmc3_ram();
	mmc3_mirror();
}
static void mmc3_maps(void)
{
	for (unsigned i = 0; i < 4; i++)
		prg8(i, mmc3_prg(i));
	mmc3_patterns(0, 8);
	mmc3_ram();
	mmc3_mirror();
}

static void mmc3_select(uint8_t v, int32_t clock)
{
	uint8_t other = v ^ R[M3_SELECT];

	if (other & 0x80)
		ppu_maps(clock);
	R[M3_SELECT] = v;
	if (v & 0x20 && !R[M3_IS6] && cart.mapper == 4 && cart.battery_size && !ram_told) {
		R[M3_IS6] = 1;
		R[M3_RAM] = 0;				/* what A001 got before did not count */
	}
	if (R[M3_IS6] && !(v & 0x20))
		R[M3_RAM] = 0;
	if (kind->maps != mmc3_maps) {
		cart_maps();
		return;
	}
	if (other & 0x40)
		prg8(0, mmc3_prg(0)), prg8(2, mmc3_prg(2));
	if (other & 0x80)
		mmc3_patterns(0, 8);
	if (other & 0x20)
		mmc3_ram();
}
static void mmc3_value(uint8_t v, int32_t clock)
{
	unsigned reg = R[M3_SELECT] & 7, at = reg < 2 ? reg * 2 : reg + 2;

	if (v == R[reg])
		return;
	if (reg < 6)
		ppu_maps(clock);
	R[reg] = v;
	if (kind->maps != mmc3_maps)
		cart_maps();
	else if (reg < 6)
		mmc3_patterns(at ^ (R[M3_SELECT] >> 5 & 4), (at ^ (R[M3_SELECT] >> 5 & 4)) + (reg < 2 ? 2 : 1));
	else if (reg == 7)
		prg8(1, v);
	else
		prg8(R[M3_SELECT] & 0x40 ? 2 : 0, v);
}

/* the 1 KiB in an MMC6: where is the byte for address a?  -1: nowhere (M4.23).  It lies where 7000 is in the save file
 * of the former core */
static int mmc6_at(uint16_t a, bool write)
{
	unsigned high = a >> 9 & 1, may = high ? 0x80 : 0x20;

	if (a < 0x7000 || a >= 0x8000 || !(R[M3_RAM] & may) || (write && !(R[M3_RAM] & may >> 1)) ||
			cart.prg_ram_size < 0x2000)
		return -1;
	return 0x1000 | (a & 0x3ff);
}
static uint8_t mmc3_read(uint16_t a, int32_t clock)
{
	int at;

	(void)clock;
	if (!R[M3_IS6] || a < 0x7000 || a >= 0x8000 || !(R[M3_RAM] & 0xa0))
		return nes.cpu.bus;
	return (at = mmc6_at(a, false)) < 0 ? 0 : cart.prg_ram[at];
}

void mmc3_write(uint16_t a, uint8_t v, int32_t clock)
{
	int at;

	switch (a & 0xe001) {
	case 0x8000: mmc3_select(v, clock); break;
	case 0x8001: mmc3_value(v, clock); break;
	case 0xa000:
		if (v == R[M3_MIRROR])
			break;
		ppu_maps(clock);
		R[M3_MIRROR] = v;
		if (kind->maps == mmc3_maps)
			mmc3_mirror();
		else
			cart_maps();
		break;
	case 0xa001:
		if (v == R[M3_RAM])
			break;
		R[M3_RAM] = R[M3_IS6] && !(R[M3_SELECT] & 0x20) ? 0 : v;
		if (kind->maps == mmc3_maps)
			mmc3_ram();
		else
			cart_maps();
		break;
	case 0xc000:						/* M4.15 */
		ppu_to(clock);
		nes.board.latch = v;
		break;
	case 0xc001:						/* M4.17 */
		ppu_to(clock);
		nes.board.count = 0;
		R[M3_WISH] = 1;
		break;
	case 0xe000:						/* M4.16 */
		ppu_to(clock);
		nes.board.irq_on = nes.board.irq = 0;
		nes.board.when[1] = NEVER;
		break;
	case 0xe001:
		ppu_to(clock);
		nes.board.irq_on = 1;
		break;
	default:
		if (R[M3_IS6] && (at = mmc6_at(a, true)) >= 0)
			cart.prg_ram[at] = v;
	}
}

/* What n steps make of count (M4.12): it goes down, and behind 0 comes the latch; wished: the first step begins at 0.
 * The answer is false if the last step found it at 0 and left it there */
static bool steps_down(unsigned n, bool wished, int32_t latch)
{
	uint32_t count = wished ? 0 : (uint32_t)nes.board.count;

	if (n <= count) {
		nes.board.count = (int32_t)(count - n);
		return true;
	}
	n = (n - count - 1) % ((uint32_t)latch + 1);
	nes.board.count = latch - (int32_t)n;
	return latch || wished;
}
static bool mmc3_old(void) { return cart.submapper == 4 || R[M3_IS6]; }		/* M4.23 */
/* A12 has risen n times, the last time in this dot; if the interrupt comes with one of them, it is the last one */
void mmc3_steps(unsigned n, int32_t dot)
{
	bool change = steps_down(n, R[M3_WISH], nes.board.latch);

	R[M3_WISH] = 0;
	/* M4.13: the old kind wants a change to 0 */
	if (nes.board.count == 0 && nes.board.irq_on && (change || !mmc3_old()) && !nes.board.irq &&
			nes.board.when[1] == NEVER)
		nes.board.when[1] = seen_in(dot);
}
unsigned mmc3_left(void)
{
	if (!nes.board.irq_on || nes.board.irq || nes.board.when[1] != NEVER)
		return 0;
	if (nes.board.count && !R[M3_WISH])
		return (unsigned)nes.board.count;
	return nes.board.latch || R[M3_WISH] || !mmc3_old() ? (unsigned)nes.board.latch + 1 : 0;
}
uint8_t mmc3_look(uint16_t a, unsigned kind_of, int32_t dot)
{
	(void)kind_of;
	if (a12_rises(a, dot))
		mmc3_steps(1, dot);
	return cart_byte(a);
}
void mmc3_to(int32_t clock) { line_to(clock); }
int32_t mmc3_irq_at(void) { return nes.board.when[1]; }

/* ---------------------------------------------------------------- 64, 158: RAMBO-1 */

/* reg[0-9], reg[15]: the numbers.  reg[16]: select, reg[17]: A000, reg[18]: C001 bit 0, reg[19]: C001 was written.
 * when[1]: the clock in which its interrupt line gets active, when[2]: the next step if it counts clocks */
enum { TENGEN_SELECT = 16, TENGEN_MIRROR, TENGEN_CLOCKS, TENGEN_WISH };

static void rambo_power(void)
{
	static const uint8_t at_first[16] = { 0, 2, 4, 5, 6, 7, 0, 1, 1, 3, 0, 0, 0, 0, 0, 2 };		/* M64.4 */

	memcpy(R, at_first, 16);
	nes.board.when[0] = 0;
}
static void rambo_program(void)					/* M64.2 */
{
	unsigned other = R[TENGEN_SELECT] & 0x40;

	prg8(0, R[other ? 15 : 6]);
	prg8(1, R[7]);
	prg8(2, R[other ? 6 : 15]);
	prg8(3, -1);
}
static void rambo_maps(void)
{
	uint8_t select = R[TENGEN_SELECT];

	rambo_program();
	for (unsigned i = 0; i < 8; i++) {			/* M64.3 */
		unsigned at = select & 0x80 ? i ^ 4 : i, bank;

		if (at & 4)
			bank = R[2 + (at & 3)];
		else if (select & 0x20)
			bank = R[(at >> 1) + (at & 1 ? 8 : 0)];
		else
			bank = (R[at >> 1] & 0xfeu) | (at & 1);
		chr1(i, cart.mapper == 158 ? bank & 0x7f : bank);
		if (cart.mapper == 158 && i < 4)
			names(i, bank >> 7);			/* M64.9 */
	}
	if (cart.mapper != 158)
		mirror(R[TENGEN_MIRROR] & 1 ? MIRROR_ACROSS : MIRROR_DOWN);
}

static void rambo_step(int32_t active)				/* M64.7; active: when the line follows */
{
	if (R[TENGEN_WISH])
		nes.board.count = nes.board.latch ? nes.board.latch | 1 : 0;
	else if (nes.board.count == 0)
		nes.board.count = nes.board.latch;
	else
		nes.board.count--;
	R[TENGEN_WISH] = 0;
	if (nes.board.count == 0 && nes.board.irq_on && !nes.board.irq && nes.board.when[1] == NEVER)
		nes.board.when[1] = active;
}
static void rambo_to(int32_t clock)
{
	while (nes.board.when[2] < clock) {			/* M64.6 */
		rambo_step(nes.board.when[2] + 1);
		nes.board.when[2] += 4;
	}
	line_to(clock);
}
static int32_t rambo_irq_at(void)
{
	int32_t steps = R[TENGEN_WISH] ? (nes.board.latch ? nes.board.latch | 1 : 0) + 1 :
		nes.board.count ? nes.board.count : nes.board.latch + 1;

	if (nes.board.when[1] != NEVER || nes.board.when[2] == NEVER || !nes.board.irq_on || nes.board.irq)
		return nes.board.when[1];
	return nes.board.when[2] + 4 * (steps - 1) + 1;
}
/* as mmc3_steps() and mmc3_left() */
static void rambo_steps(unsigned n, int32_t dot)
{
	if (R[TENGEN_CLOCKS])
		return;
	if (n > 1) {						/* all but the last one */
		bool wished = R[TENGEN_WISH];

		R[TENGEN_WISH] = 0;
		if (wished)
			nes.board.count = nes.board.latch ? nes.board.latch | 1 : 0;
		steps_down(n - 1 - wished, false, nes.board.latch);
	}
	rambo_step(seen_in(dot) + 2);				/* M64.5: M2 falls twice more */
}
static unsigned rambo_left(void)
{
	if (R[TENGEN_CLOCKS] || !nes.board.irq_on || nes.board.irq || nes.board.when[1] != NEVER)
		return 0;
	if (R[TENGEN_WISH])
		return (nes.board.latch ? (unsigned)nes.board.latch | 1 : 0) + 1;
	return nes.board.count ? (unsigned)nes.board.count : (unsigned)nes.board.latch + 1;
}
static uint8_t rambo_look(uint16_t a, unsigned kind_of, int32_t dot)
{
	(void)kind_of;
	if (a12_rises(a, dot))
		rambo_steps(1, dot);
	return cart_byte(a);
}
static void rambo_write(uint16_t a, uint8_t v, int32_t clock)
{
	static const uint8_t place[4] = { TENGEN_SELECT, 0, TENGEN_MIRROR, 0 };
	unsigned reg;

	if (a < 0x8000)
		return;
	if (a < 0xc000) {
		reg = a & 1 ? R[TENGEN_SELECT] & 15u : place[a >> 12 & 2];
		if (R[reg] == v || (a & 0xe001) == 0xa001)
			return;
		if (reg == 6 || reg == 7 || reg == 15) {	/* only the program */
			R[reg] = v;
			rambo_program();
		} else if (reg == TENGEN_SELECT && !((R[reg] ^ v) & 0xe0)) {
			R[reg] = v;				/* only which number comes next */
		} else {
			ppu_maps(clock);
			R[reg] = v;
			rambo_maps();
		}
		return;
	}
	ppu_to(clock);
	rambo_to(clock + 1);					/* the clock of the write itself is an old one */
	switch (a & 0xe001) {
	case 0xc000: nes.board.latch = v; break;
	case 0xc001:
		R[TENGEN_CLOCKS] = v & 1;
		R[TENGEN_WISH] = 1;
		nes.board.count = 0;
		nes.board.when[2] = v & 1 ? clock + 4 : NEVER;
		break;
	case 0xe000:
		nes.board.irq_on = nes.board.irq = 0;
		nes.board.when[1] = NEVER;
		break;
	case 0xe001: nes.board.irq_on = 1; break;
	}
}

/* ---------------------------------------------------------------- 9, 10: MMC2, MMC4 */

/* reg[0]: A000, reg[1-4]: B000, C000, D000, E000, reg[5]: F000, reg[6], reg[7]: the latches, 0 for FD and 1 for FE */
static void mmc2_patterns(unsigned half) { chr4(half, R[1 + half * 2 + (R[6 + half] & 1)] & 31); }
static void mmc2_program(void)
{
	if (cart.mapper == 10) {				/* M10.1 */
		prg16(0, R[0] & 15);
		prg16(1, -1);
	} else {						/* M9.1 */
		prg8(0, R[0] & 15);
		prg8(1, -3);
		prg16(1, -1);
	}
}
static void mmc2_maps(void)
{
	mmc2_program();
	mmc2_patterns(0);
	mmc2_patterns(1);
	mirror(R[5] & 1 ? MIRROR_ACROSS : MIRROR_DOWN);
}
static void mmc2_power(void) { R[6] = R[7] = 1; }		/* M9.5 */
static const uint8_t *piece_of(int bank)			/* 1 KiB of the patterns */
{
	uint32_t size = cart.chr ? cart.chr_size : cart.chr_ram_size;

	return (cart.chr ? cart.chr : cart.chr_ram) + (bank_of(bank, size >> 10) << 10);
}
static bool mmc2_sets(unsigned which, const uint8_t *chr[8])
{
	for (unsigned i = 0; i < 8; i++)
		chr[i] = piece_of((R[i < 4 ? 1 + (which & 1) : 3 + (which >> 1)] & 31) * 4 + (int)(i & 3));
	return true;
}
static void mmc2_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = (a >> 12) - 10u;

	if (a < 0xa000)
		return;
	if (reg) {
		ppu_to(clock);
		nes_vrd_new = 1;			/* the one for the other latch counts, too: mmc2_sets() */
	}
	R[reg] = v;
	if (!reg)
		mmc2_program();
	else if (reg < 5)
		mmc2_patterns((reg - 1) / 2);
	else
		mirror(v & 1 ? MIRROR_ACROSS : MIRROR_DOWN);
}
static uint8_t mmc2_look(uint16_t a, unsigned kind_of, int32_t dot)
{
	uint8_t v = cart_byte(a);				/* M9.3: first the byte, then the latch */
	unsigned half = a >> 12 & 1, row = a & 0xff8;

	(void)dot;
	if (kind_of != LOOK_IDLE && a < 0x2000 && (row == 0xfd8 || row == 0xfe8) &&	/* M9.2 */
			(half || cart.mapper == 10 || !(a & 7)) && R[6 + half] != (row == 0xfe8)) {
		R[6 + half] = row == 0xfe8;
		mmc2_patterns(half);
	}
	return v;
}

/* ---------------------------------------------------------------- 69: FME-7, 5A, 5B */

/* reg[0-15]: the values of the 16 commands, reg[16]: which comes next.  count: the 16 bits before clock now */
static void fme7_6000(void)					/* M69.1, M69.3 */
{
	bool no_switch = cart.prg_ram_size <= 0x800 || cart.prg_ram_size == 0x8000 || cart.prg_ram_size == 0x80000;
	bool on = R[8] & 0x80 || no_switch;

	if (R[8] & 0x40)
		ram6000(R[8] & 63, on, on);
	else
		rom6000(R[8] & 63);
}
static void fme7_mirror(void)
{
	static const uint8_t how[4] = { MIRROR_DOWN, MIRROR_ACROSS, MIRROR_LOW, MIRROR_HIGH };

	mirror(how[R[12] & 3]);
}
static void fme7_maps(void)
{
	fme7_6000();
	for (unsigned i = 0; i < 3; i++)
		prg8(i, R[9 + i] & 63);
	prg8(3, -1);
	for (unsigned i = 0; i < 8; i++)
		chr1(i, R[i]);
	fme7_mirror();
}
static void fme7_power(void)				/* not told: like the other boards, so that all is somewhere */
{
	for (uint8_t i = 0; i < 8; i++)
		R[i] = i;
	R[8] = 0x40;
	R[10] = 1;
	R[11] = 0xfe;
}
static void fme7_to(int32_t clock)				/* M69.4 */
{
	if (clock <= nes.board.now)
		return;
	if (R[13] & 0x80) {
		nes.board.count -= clock - nes.board.now;
		if (nes.board.count < 0 && R[13] & 1)		/* O6 */
			nes.board.irq = 1;
		nes.board.count &= 0xffff;
	}
	nes.board.now = clock;
}
static int32_t fme7_irq_at(void)
{
	return (R[13] & 0x81) == 0x81 && !nes.board.irq ? nes.board.now + nes.board.count : NEVER;
}
static void fme7_write(uint16_t a, uint8_t v, int32_t clock)
{
	unsigned reg = R[16] & 15;

	if (a >= 0xc000) {
		chip_to(clock);
		sunsoft5b_write(a >> 13 & 1, v);
		return;
	}
	if (a < 0xa000) {
		if (a >= 0x8000)
			R[16] = v & 15;
		return;
	}
	if (reg < 8 || reg == 12)
		ppu_to(clock);
	if (reg > 12)
		fme7_to(clock + 1);			/* the clock of the write itself still counts as before */
	R[reg] = v;
	if (reg < 8)
		chr1(reg, v);
	else if (reg == 8)
		fme7_6000();
	else if (reg < 12)
		prg8(reg - 9, v & 63);
	else if (reg == 12)
		fme7_mirror();
	else if (reg == 13)
		nes.board.irq = 0;
	else if (reg == 14)
		nes.board.count = (nes.board.count & 0xff00) | v;
	else
		nes.board.count = (nes.board.count & 0xff) | v << 8;
}

/* ---------------------------------------------------------------- 5: MMC5 */

/* reg[0-7]: 5100-5107, reg[8-12]: 5113-5117, reg[13]: 5130, reg[16-22]: 5200-5206.  bank[0-11]: 5120-512B with the two
 * bits of 5130, reg[14]: 1 if the last of them was 5128-512B.  reg[31]: 5010 bit 0.
 * The lines: reg[24] in the picture, count: the number of the line, reg[25] pending, bank[12]: the address that the
 * picture chip read last, reg[26]: how often in a row, when[0]: the clock before M2 rose behind its last read, when[1]:
 * the clock in which the interrupt line gets active.
 * The tiles of a line: reg[27]: how many tile numbers were read, reg[28]: the line in the split part, reg[29]: what the
 * extended memory has for the tile under way, reg[30]: bits 1-0 its palette, bit 7: it is in the split part */
enum { M5_PRG_MODE, M5_CHR_MODE, M5_KEY1, M5_KEY2, M5_EXRAM, M5_NAMES, M5_FILL, M5_FILL_COLOUR,
	M5_RAM, M5_PRG, M5_UPPER = 13, M5_SET_B, M5_SPLIT = 16, M5_SPLIT_Y, M5_SPLIT_BANK, M5_LINE, M5_IRQ, M5_A, M5_B,
	M5_IN = 24, M5_PENDING, M5_SAME, M5_TILES, M5_Y, M5_EXTRA, M5_COLOUR, M5_LISTENS };
enum { IN_SPLIT = 0x80 };
#define M5_LAST (nes.board.bank[12])

static bool mmc5_writable(void) { return (R[M5_KEY1] & 3) == 2 && (R[M5_KEY2] & 3) == 1; }		/* M5.6 */

/* M5.5: which 8 KiB of memory has a number?  -1: none */
static int mmc5_ram(unsigned n)
{
	switch (cart.prg_ram_size >> 13) {
	case 0: return cart.prg_ram_size && !(n & 4) ? 0 : -1;
	case 1: return n & 4 ? -1 : 0;
	case 2: return n >> 2 & 1;
	case 4: return n & 4 ? -1 : (int)(n & 3);
	case 8: return n & 7;
	default: return n & 15;
	}
}

/* M5.3: what is at 8000 + 2000 * place?  Program: its bank, and *ram = false */
static const uint8_t mmc5_reg[4][4] = { { 4, 4, 4, 4 }, { 2, 2, 4, 4 }, { 2, 2, 3, 4 }, { 1, 2, 3, 4 } };	/* 5113 + this */
static int mmc5_window(unsigned place, bool *ram)
{
	static const uint8_t low[4][4] = { { 3, 3, 3, 3 }, { 1, 1, 1, 1 }, { 1, 1, 0, 0 }, { 0, 0, 0, 0 } };
	unsigned mode = R[M5_PRG_MODE] & 3, r = mmc5_reg[mode][place], n = R[M5_RAM + r];

	*ram = r < 4 && !(n & 0x80);
	n = (n & 0x7f & ~(unsigned)low[mode][place]) | (place & low[mode][place]);
	return *ram ? mmc5_ram(n) : (int)n;
}
enum { ALL = 99 };
static void mmc5_program(unsigned which)			/* what register 5113 + which changes, or ALL */
{
	int bank;
	bool ram;

	if (!which || which == ALL) {
		bank = mmc5_ram(R[M5_RAM]);
		ram6000(bank, bank >= 0, mmc5_writable());
	}
	for (unsigned i = 0; i < 4; i++) {
		if (which != ALL && mmc5_reg[R[M5_PRG_MODE] & 3][i] != which)
			continue;
		bank = mmc5_window(i, &ram);
		if (!ram)
			prg8(i, bank);
		else
			memory_at(16 + i * 4, bank, bank >= 0, mmc5_writable());
	}
	if (R[M5_LISTENS] & 1) {			/* S4.5: the converter takes what is read from 8000-BFFF */
		memset(nes_rd + 16, 0, 8 * sizeof nes_rd[0]);
		nes_map_new |= 0x30;
	}
}

/* M5.7, M5.8: the number of the 1 KiB of patterns for address a, with set A or set B */
static int mmc5_bank(unsigned set_b, uint16_t a)
{
	const uint16_t *bank = nes.board.bank + (set_b ? 8 : 0);
	unsigned k = a >> 10 & 7, at = set_b ? k & 3 : k;

	switch (R[M5_CHR_MODE] & 3) {
	case 0: return bank[set_b ? 3 : 7] * 8 + (int)k;
	case 1: return bank[at | 3] * 4 + (int)(k & 3);
	case 2: return bank[at | 1] * 2 + (int)(k & 1);
	default: return bank[at];
	}
}
static uint8_t mmc5_pattern(int bank, uint16_t a) { return piece_of(bank)[a & 0x3ff]; }		/* outside of the tables */
static bool mmc5_sets(unsigned which, const uint8_t *chr[8])
{
	for (unsigned i = 0; i < 8; i++)
		chr[i] = piece_of(mmc5_bank(which, (uint16_t)(i << 10)));
	return (R[M5_EXRAM] & 3) != 1 && !(R[M5_SPLIT] & 0x80 && !(R[M5_EXRAM] & 2));	/* each tile has its own then */
}
static void mmc5_patterns(unsigned which)	/* what register 5120 + which changes, or ALL.  Set A is in the tables */
{
	static const uint8_t with[4] = { 7, 3, 1, 0 };

	nes_vrd_new = 1;					/* set B counts, too */
	for (unsigned i = 0; i < 8; i++)
		if (which == ALL || (i | with[R[M5_CHR_MODE] & 3]) == which)
			chr1(i, mmc5_bank(0, (uint16_t)(i << 10)));
}
static uint8_t pages[2][0x400];			/* all 0; and M5.13: the same tile and colours everywhere */
static void mmc5_fill(void)
{
	for (unsigned i = 0; i < 0x400; i++)
		ppu_store(pages[1] + i, i < 0x3c0 ? R[M5_FILL] : (R[M5_FILL_COLOUR] & 3) * 0x55);
}
static void mmc5_names(void)			/* M5.12, M5.14 */
{
	nes_vrd_new = 1;					/* and the mode of the exram: mmc5_sets() */
	for (unsigned i = 0; i < 4; i++) {
		unsigned from = R[M5_NAMES] >> i * 2 & 3;

		if (from < 2)
			names(i, from);
		else if (from == 2 && (R[M5_EXRAM] & 3) < 2)
			table_at(i, nes.board.exram, true);
		else
			table_at(i, pages[from == 3], false);
	}
}
static void mmc5_maps(void) { mmc5_program(ALL); mmc5_patterns(ALL); mmc5_fill(); mmc5_names(); }

static void mmc5_reset(void)					/* M5.2, M5.30, S4.7 */
{
	R[M5_PRG_MODE] = 3;
	R[M5_KEY1] = 1;
	R[M5_KEY2] = 2;
	R[M5_EXRAM] = 3;
	R[M5_RAM + 4] = 0xff;
	R[M5_UPPER] = R[M5_SPLIT] = R[M5_SPLIT_Y] = R[M5_IRQ] = 0;
	(void)mmc5_sound_read(0x10);
	nes.board.irq = 0;
}
static void mmc5_power(void)
{
	mmc5_reset();
	nes.board.mirror = MIRROR_OWN;
	R[M5_CHR_MODE] = 3;					/* not told */
	memset(R + M5_PRG, 0xff, 3);				/* M5.4 [E] */
	for (unsigned i = 0; i < 12; i++)
		nes.board.bank[i] = (uint16_t)(i & 7);
}

/* M5.25.  M2 rises in each clock.  The first time behind a read the chip sees that there was one; then three times
 * without one end the picture.  It is all over then, also the addresses that were the same (M5.20) */
static void mmc5_idle(int32_t clock)
{
	if (clock - nes.board.when[0] > 3) {
		R[M5_IN] = R[M5_PENDING] = R[M5_SAME] = 0;
		nes.board.when[1] = NEVER;
	}
}
static void mmc5_to(int32_t clock)
{
	if (R[M5_IN] | R[M5_SAME] || nes.board.when[1] != NEVER)
		ppu_to(clock);						/* it may be behind, and has read something since when[0] */
	mmc5_idle(clock);
	nes.board.irq = mmc5_sound_irq() ||				/* M5.23 */
		(R[M5_PENDING] && R[M5_IRQ] & 0x80 && nes.board.when[1] < clock);
}
static int32_t mmc5_irq_at(void)			/* as far as it is known: no more than a line in advance */
{
	return R[M5_PENDING] && R[M5_IRQ] & 0x80 && !nes.board.irq ? nes.board.when[1] : NEVER;
}

static void mmc5_line(int32_t dot)				/* M5.21 */
{
	if (!R[M5_IN]) {
		R[M5_IN] = 1;
		R[M5_PENDING] = 0;
		nes.board.count = 0;
	} else if (++nes.board.count == R[M5_LINE]) {
		R[M5_PENDING] = 1;
		nes.board.when[1] = seen_in(dot + 1);		/* /RD falls in the second dot of an access */
	}
}

/* For lines.c: many lines at once, all that mmc5_look() makes of them if sprites and background go on without a break
 * and no tile is in the split part.  Dot 1 of the pre-render line comes next, and dot is nes.ppu.dots there */
bool cart_lines_begin(int32_t dot)
{
	mmc5_idle(ppu_clock_of(dot + 1));
	if (R[M5_IN] | R[M5_SAME] || R[M5_TILES] > 200)
		return false;
	R[M5_TILES] += 32;
	return true;
}
unsigned cart_line_tiles(void) { return R[M5_TILES]; }	/* not 0 before dot 257 of a line: cart_lines() can go on */
bool cart_lines_on(void) { return R[M5_IN] && R[M5_IRQ] & 0x80 && R[M5_LINE]; }
/* What happens in dot 257 of the line before line u has the number 2u (M5.17), what happens in dot 3 of line u has 2u
 * + 1 (M5.21).  These from .. to - 1 are over; dot belongs to number 1 */
void cart_lines(int from, int to, int32_t dot)
{
	R[M5_COLOUR] = 0;
	while (from < to) {
		int n = (to - from) / 2, line = from >> 1, k = R[M5_LINE] - nes.board.count;

		if (R[M5_IN] && n && R[M5_Y] < 240) {		/* as many of both */
			if (k > 0 && k <= n) {
				R[M5_PENDING] = 1;
				nes.board.when[1] = seen_in(dot + 341 * (line + k - 1) + 1);
			}
			nes.board.count += n;
			R[M5_Y] = (uint8_t)((R[M5_Y] + n) % 240);
			from += 2 * n;
		} else if (from++ & 1) {
			mmc5_line(dot + 341 * line);
		} else {
			R[M5_Y] = !R[M5_IN] ? R[M5_SPLIT_Y] : R[M5_Y] == 239 ? 0 : R[M5_Y] + 1;
		}
	}
}
static unsigned mmc5_left(void)
{
	int n = R[M5_IN] ? R[M5_LINE] - nes.board.count : R[M5_LINE] ? R[M5_LINE] + 1 : 0;

	return R[M5_IRQ] & 0x80 && !R[M5_PENDING] && n > 0 ? (unsigned)n : 0;
}
/* The last address that was read is a, for the same_th time; tiles: how many tile numbers were read since dot 257 */
void cart_line_is(unsigned tiles, uint16_t a, unsigned same, int32_t dot)
{
	R[M5_TILES] = (uint8_t)tiles;
	M5_LAST = a;
	R[M5_SAME] = (uint8_t)same;
	nes.board.when[0] = ppu_clock_of(dot + 2);
}

/* A tile number of the background is read: is it in the split part (M5.16)?  What has the extended memory (M5.15)? */
static void mmc5_tile(uint16_t a)
{
	unsigned tile = R[M5_TILES]++, split = R[M5_SPLIT], mode = R[M5_EXRAM] & 3;

	R[M5_COLOUR] = 0;
	if (split & 0x80 && mode < 2 && (tile < (split & 31)) == !(split & 0x40)) {		/* M5.17 */
		unsigned y = R[M5_Y], x = tile & 31;

		R[M5_EXTRA] = nes.board.exram[(y & 0xf8) << 2 | x];
		R[M5_COLOUR] = (uint8_t)(IN_SPLIT |
			(nes.board.exram[0x3c0 | (y >> 2 & 0x38) | x >> 2] >> ((y >> 2 & 4) | (x & 2)) & 3));
	} else if (mode == 1) {
		R[M5_EXTRA] = nes.board.exram[a & 0x3ff];
		R[M5_COLOUR] = R[M5_EXTRA] >> 6;
	}
}

static uint8_t mmc5_look(uint16_t a, unsigned kind_of, int32_t dot)
{
	bool tall = nes.ppu.ctrl & 0x20, on = nes.ppu.mask & 0x18, extra = (R[M5_EXRAM] & 3) == 1;	/* M5.9 */

	if (kind_of == LOOK_IDLE)
		return cart_byte(a);
	a &= 0x3fff;
	/* M2 rises in the second dot of a clock, and /RD is low in the second dot of an access */
	mmc5_idle(ppu_clock_of(dot + 1));
	nes.board.when[0] = ppu_clock_of(dot + 2);
	if (R[M5_SAME] == 3)						/* M5.20 */
		mmc5_line(dot);
	R[M5_SAME] = (a & 0x3000) != 0x2000 ? 0 : a == M5_LAST && R[M5_SAME] && R[M5_SAME] < 3 ? R[M5_SAME] + 1 : 1;
	M5_LAST = a;

	if (kind_of == LOOK_SPRITE_TILE && R[M5_TILES]) {	/* the line is over; M5.17: the next one */
		R[M5_TILES] = 0;
		R[M5_Y] = !R[M5_IN] ? R[M5_SPLIT_Y] : R[M5_Y] == 239 ? 0 : R[M5_Y] + 1;
	}
	if (kind_of == LOOK_TILE) {
		mmc5_tile(a);
		if (R[M5_COLOUR] & IN_SPLIT)
			return R[M5_EXTRA];
	} else if (kind_of == LOOK_ATTR && (R[M5_COLOUR] & IN_SPLIT || extra)) {
		return (R[M5_COLOUR] & 3) * 0x55;
	} else if (kind_of == LOOK_LOW || kind_of == LOOK_HIGH) {
		if (R[M5_COLOUR] & IN_SPLIT)					/* M5.18 */
			return mmc5_pattern(R[M5_SPLIT_BANK] * 4 + (a >> 10 & 3), a);
		if (extra)
			return mmc5_pattern(((R[M5_UPPER] & 3) << 6 | (R[M5_EXTRA] & 63)) * 4 + (a >> 10 & 3), a);
		if (tall && on)
			return mmc5_pattern(mmc5_bank(1, a), a);
	}
	if (a < 0x2000)							/* M5.9, O15 */
		return kind_of == LOOK_2007 && tall && R[M5_SET_B] ? mmc5_pattern(mmc5_bank(1, a), a) : cart_byte(a);
	return cart_byte(a);
}

static uint8_t mmc5_read(uint16_t a, int32_t clock)
{
	uint8_t v;

	if (a >= 0x8000 && a < 0xc000 && R[M5_LISTENS] & 1) {
		bool ram;
		int bank = mmc5_window(a >> 13 & 1, &ram);

		if (ram && bank < 0)
			v = nes.cpu.bus;
		else if (ram)
			v = cart.prg_ram[(bank_of(bank, (cart.prg_ram_size + 0x1fff) >> 13) << 13 | (a & 0x1fff)) %
				cart.prg_ram_size];
		else
			v = cart.prg[bank_of(bank, cart.prg_size >> 13) << 13 | (a & 0x1fff)];
		chip_to(clock);
		mmc5_sound_seen(v);
		return v;
	}
	if (a >= 0x5c00 && a < 0x6000)					/* M5.14 */
		return (R[M5_EXRAM] & 3) > 1 ? nes.board.exram[a & 0x3ff] : nes.cpu.bus;
	switch (a) {
	case 0x5010:
	case 0x5015:
		chip_to(clock);
		v = mmc5_sound_read(a & 31);
		mmc5_to(clock);
		return v;
	case 0x5204:							/* M5.2, M5.24 */
		ppu_to(clock);
		mmc5_to(clock);
		v = (uint8_t)((R[M5_PENDING] ? 0x80 : 0) | (R[M5_IN] ? 0x40 : 0));
		R[M5_PENDING] = 0;
		mmc5_to(clock);
		return v;
	case 0x5205: return (uint8_t)(R[M5_A] * R[M5_B]);
	case 0x5206: return (uint8_t)(R[M5_A] * R[M5_B] >> 8);
	}
	return nes.cpu.bus;
}

static void mmc5_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x6000 || a < 0x5000)
		return;
	if (a >= 0x5c00) {						/* M5.14 */
		unsigned mode = R[M5_EXRAM] & 3;

		if (mode == 3)
			return;
		if (mode < 2 || nes_exram_seen)
			ppu_to(clock);
		if (mode < 2) {
			mmc5_to(clock);
			if (!R[M5_IN])
				v = 0;
		}
		if (mode < 2 || nes_exram_seen)
			ppu_store(&nes.board.exram[a & 0x3ff], v);
		nes.board.exram[a & 0x3ff] = v;
	} else if (a < 0x5016) {
		chip_to(clock);
		mmc5_sound_write(a & 31, v);
		mmc5_to(clock);
		if (a == 0x5010 && (v ^ R[M5_LISTENS]) & 1) {
			R[M5_LISTENS] = v & 1;
			mmc5_program(ALL);
		}
	} else if (a >= 0x5100 && a < 0x5108) {
		if (R[a & 7] == v)
			return;
		if (a == 0x5101 || a > 0x5103)
			ppu_to(clock);
		R[a & 7] = v;
		if (a == 0x5101)
			mmc5_patterns(ALL);
		else if (a < 0x5104)
			mmc5_program(ALL);
		else if (a < 0x5106)
			mmc5_names();
		else
			mmc5_fill();
	} else if (a >= 0x5113 && a < 0x5118) {
		if (R[M5_RAM + a - 0x5113] == v)
			return;
		R[M5_RAM + a - 0x5113] = v;
		mmc5_program(a - 0x5113);
	} else if (a >= 0x5120 && a < 0x512c) {
		unsigned bank = (R[M5_UPPER] & 3) << 8 | v;

		if (nes.board.bank[a & 15] == bank && R[M5_SET_B] == (a >= 0x5128))
			return;
		ppu_to(clock);
		nes.board.bank[a & 15] = (uint16_t)bank;
		R[M5_SET_B] = a >= 0x5128;
		mmc5_patterns(a & 15);
	} else if (a == 0x5130) {
		ppu_to(clock);
		R[M5_UPPER] = v;
	} else if (a >= 0x5200 && a < 0x5207) {
		ppu_to(clock);
		mmc5_to(clock);
		if (a == 0x5204 && v & ~R[M5_IRQ] & 0x80)
			nes.board.when[1] = clock + 1;			/* M5.23 */
		R[M5_SPLIT + a - 0x5200] = v;
		if (a == 0x5200)
			nes_vrd_new = 1;
		mmc5_to(clock + 1);
	}
}

/* ---------------------------------------------------------------- the list */

const board_kind_t cart_common[] = {
	{ .mapper = 0, .maps = nrom_maps, .write = no_write },
	{ .mapper = 1, .power = mmc1_power, .maps = mmc1_maps, .write = mmc1_write, .read = mmc1_read },
	{ .mapper = 155, .power = mmc1_power, .maps = mmc1_maps, .write = mmc1_write, .read = mmc1_read },
	{ .mapper = 2, .maps = uxrom_maps, .write = uxrom_write },
	{ .mapper = 3, .maps = cnrom_maps, .write = cnrom_write, .conflicts = 1 },
	{ .mapper = 4, .power = mmc3_power, .maps = mmc3_maps, .write = mmc3_write, .read = mmc3_read, .to = mmc3_to,
		.irq_at = mmc3_irq_at, .look = mmc3_look, .steps = mmc3_steps, .left = mmc3_left, .watch = WATCH_A12, .calm = 0x8000, .calm_end = 0xc000 },
	{ .mapper = 118, .power = mmc3_power, .maps = mmc3_maps, .write = mmc3_write, .read = mmc3_read, .to = mmc3_to,
		.irq_at = mmc3_irq_at, .look = mmc3_look, .steps = mmc3_steps, .left = mmc3_left, .watch = WATCH_A12, .calm = 0x8000, .calm_end = 0xc000 },
	{ .mapper = 119, .power = mmc3_power, .maps = mmc3_maps, .write = mmc3_write, .read = mmc3_read, .to = mmc3_to,
		.irq_at = mmc3_irq_at, .look = mmc3_look, .steps = mmc3_steps, .left = mmc3_left, .watch = WATCH_A12, .calm = 0x8000, .calm_end = 0xc000,
		.chr_ram = 0x2000 },
	{ .mapper = 5, .power = mmc5_power, .maps = mmc5_maps, .write = mmc5_write, .read = mmc5_read, .to = mmc5_to,
		.irq_at = mmc5_irq_at, .look = mmc5_look, .left = mmc5_left, .sets = mmc5_sets, .sound = mmc5_sound,
		.sound_rests = mmc5_sound_rests, .watch = WATCH_ALL, .calm = 0x5100, .calm_end = 0x5200, .prg_ram = 0x10000, .reset = mmc5_reset },
	{ .mapper = 7, .maps = axrom_maps, .write = axrom_write },
	{ .mapper = 9, .power = mmc2_power, .maps = mmc2_maps, .write = mmc2_write, .look = mmc2_look, .sets = mmc2_sets,
		.watch = WATCH_TILES },
	{ .mapper = 10, .power = mmc2_power, .maps = mmc2_maps, .write = mmc2_write, .look = mmc2_look, .sets = mmc2_sets,
		.watch = WATCH_TILES },
	{ .mapper = 11, .maps = dreams_maps, .write = latch_write },
	{ .mapper = 13, .maps = cprom_maps, .write = latch_write, .conflicts = 1, .chr_ram = 0x4000 },
	{ .mapper = 34, .maps = m34_maps, .write = m34_write, .conflicts = 1 },
	{ .mapper = 64, .power = rambo_power, .maps = rambo_maps, .write = rambo_write, .to = rambo_to,
		.irq_at = rambo_irq_at, .look = rambo_look, .steps = rambo_steps, .left = rambo_left,
		.late = 2, .watch = WATCH_A12 },
	{ .mapper = 158, .power = rambo_power, .maps = rambo_maps, .write = rambo_write, .to = rambo_to,
		.irq_at = rambo_irq_at, .look = rambo_look, .steps = rambo_steps, .left = rambo_left,
		.late = 2, .watch = WATCH_A12 },
	{ .mapper = 66, .maps = gnrom_maps, .write = latch_write, .conflicts = 1 },
	{ .mapper = 69, .power = fme7_power, .maps = fme7_maps, .write = fme7_write, .to = fme7_to,
		.irq_at = fme7_irq_at, .sound = sunsoft5b_sound },
	{ .mapper = 71, .maps = m71_maps, .write = m71_write },
	{ .mapper = 206, .power = m206_power, .maps = m206_maps, .write = m206_write },
	{ .maps = NULL }
};

/* ---------------------------------------------------------------- the head of a file */

typedef struct {
	bool new_form;					/* NES 2.0 */
	uint8_t region, flags;				/* flags: byte 6 */
	uint8_t conflicts;				/* byte 10 of the old form */
	bool ram_told, no_ram;
	uint16_t mapper;
	uint8_t submapper;
	uint64_t prg, chr;				/* bytes */
	uint32_t ram, kept_ram, chr_ram;		/* kept_ram: with a battery */
} head_t;

static uint64_t rom_bytes(uint8_t low, uint8_t high, uint32_t unit)		/* 1.14 */
{
	if (high < 15)
		return (uint64_t)(high << 8 | low) * unit;
	return low >> 2 > 40 ? UINT64_MAX / 4 : (uint64_t)((low & 3) * 2 + 1) << (low >> 2);
}
static uint32_t ram_bytes(unsigned shift) { return shift & 15 ? 64u << (shift & 15) : 0; }	/* 1.15 */

static void read_head(head_t *h, const uint8_t *f, uint32_t size)
{
	bool nothing_behind = !(f[12] | f[13] | f[14] | f[15]);

	memset(h, 0, sizeof *h);
	h->flags = f[6];
	h->mapper = f[6] >> 4;
	h->prg = f[4] * 0x4000u;
	h->chr = f[5] * 0x2000u;
	h->region = NTSC;
	if ((f[7] & 0x0c) == 8) {			/* 1.9; the second condition: a file that was cut short */
		uint64_t prg = rom_bytes(f[4], f[9] & 15, 0x4000), chr = rom_bytes(f[5], f[9] >> 4, 0x2000);

		h->new_form = (prg < size && prg + chr + 16 + (f[6] & 4 ? 512 : 0) <= size) ||
			(!f[9] && f[12] < 4 && f[14] < 4 && f[15] < 0x60);
		if (h->new_form) {				/* 1.13 */
			h->mapper |= (uint16_t)((f[7] & 0xf0) | (f[8] & 15) << 8);
			h->submapper = f[8] >> 4;
			h->prg = prg;
			h->chr = chr;
			h->ram_told = true;
			h->ram = ram_bytes(f[10] & 15);
			h->kept_ram = ram_bytes(f[10] >> 4);
			h->chr_ram = ram_bytes(f[11] & 15) + ram_bytes(f[11] >> 4);
			h->region = (f[12] & 3) == 1 ? PAL : (f[12] & 3) == 3 ? DENDY : NTSC;
		}
	} else if (!(f[7] & 0x0c) && nothing_behind) {	/* 1.2.  Anything else: text, and only 4 bits of number (1.7) */
		h->mapper |= f[7] & 0xf0;
		h->ram_told = f[8] && f[8] <= 16;
		h->ram = h->ram_told ? f[8] * 0x2000u : 0;
		h->region = f[9] == 1 || (!f[9] && (f[10] & 3) == 2) ? PAL : NTSC;
		h->no_ram = f[10] & 0x10;
		h->conflicts = f[10] >> 5 & 1;
	}
}

static uint32_t crc32_of(const uint8_t *p, uint32_t n)
{
	uint32_t table[16], c = 0xffffffff;

	for (uint32_t i = 0; i < 16; i++) {
		table[i] = i;
		for (int k = 0; k < 4; k++)
			table[i] = table[i] >> 1 ^ (table[i] & 1 ? 0xedb88320 : 0);
	}
	while (n--) {
		c ^= *p++;
		c = c >> 4 ^ table[c & 15];
		c = c >> 4 ^ table[c & 15];
	}
	return ~c;
}

/* ---------------------------------------------------------------- load and unload */

/* size bytes that begin at a multiple of 8 KiB */
static uint8_t *block(unsigned which, uint32_t size)
{
	blocks[which] = malloc((size_t)size + 0x1fff);
	return blocks[which] ? (uint8_t *)(((uintptr_t)blocks[which] + 0x1fff) & ~(uintptr_t)0x1fff) : NULL;
}

/* Copies a ROM of size bytes, of which the file has only the first there.  Less than 8 KiB is repeated, what is missing
 * behind a larger one reads as FF.  The answer is its size in the block */
static uint32_t whole(uint32_t size) { return (size + 0x1fff) & ~0x1fffu; }
static void copy_rom(uint8_t *to, const uint8_t *from, uint32_t size, uint32_t there)
{
	uint32_t all = whole(size), part = 0x400;

	memset(to, 0xff, all);
	memcpy(to, from, there);
	while (part < size)
		part <<= 1;
	for (uint32_t i = part; i < all && size < 0x2000; i++)
		to[i] = to[i & (part - 1)];
}

/* The battery.  The former core offers 8 KiB for every game with a battery, whatever the board and whatever the head
 * says about memory; byte 0 is the one at 6000, and bytes that nobody has written are FF.  The bits of the MMC1 that
 * switch memory do nothing there, so all banks are the same 8 KiB; an MMC6 has its bytes at 1000-13FF; with the MMC5
 * there is no memory at 6000 at all, so its file has only FF.  Hence: old files have the first 8 KiB, as there.  With
 * the MMC5 it is 32 KiB, as no game could save before, and boards with 32 KiB and a battery exist (M5.5) */
static void memories(const head_t *h)
{
	bool battery = h->flags & 2;

	ram_told = h->ram_told;
	cart.prg_ram_size = h->new_form ? h->ram + h->kept_ram : h->no_ram ? 0 : h->ram_told ? h->ram :
		kind->prg_ram ? kind->prg_ram : 0x2000;
	if (cart.mapper == 1 && !h->ram_told && !h->no_ram && (!cart.chr_size || cart.chr_size == 0x2000))
		cart.prg_ram_size = 0x8000;			/* mmc1_ram() */
	cart.battery_size = 0;
	if (h->new_form) {
		cart.battery_size = h->kept_ram;
		if (battery && !h->kept_ram && !h->ram && kind->prg_ram)	/* 1.17: a memory in a chip, or nobody said */
			cart.battery_size = cart.prg_ram_size = kind->prg_ram;
	} else if (battery) {
		if (!h->ram_told && cart.mapper == 5)
			cart.battery_size = 0x8000;
		else if (!h->ram_told || (cart.mapper == 1 && cart.prg_ram_size == 0x4000))		/* M1.15 */
			cart.battery_size = least(cart.prg_ram_size, 0x2000);
		else
			cart.battery_size = cart.prg_ram_size;
	}
	if (cart.mapper == 4 && cart.submapper == 1)		/* M4.23: in 8 KiB, as in the save file */
		cart.battery_size = cart.prg_ram_size = 0x2000;
	if (has_trainer && cart.prg_ram_size < 0x2000)		/* 1.6 */
		cart.prg_ram_size = 0x2000;
	if (cart.prg_ram_size && cart.prg_ram_size < 0x800 && !(kind->prg_ram && kind->prg_ram < 0x800))
		cart.prg_ram_size = 0x800;			/* nobody has seen one; nes_rd has no smaller pieces */
	cart.chr_ram_size = h->chr_ram ? h->chr_ram : kind->chr_ram ? kind->chr_ram : cart.chr_size ? 0 : 0x2000;
	cart.chr_ram_size = (cart.chr_ram_size + 0x3ff) & ~0x3ffu;
}

const char *cart_load(const uint8_t *file, uint32_t size)
{
	static const char text[] = "This game needs a circuit in its cartridge that is not built here yet: number ";
	static char unknown[sizeof text + 4];
	uint32_t at = 16, prg_there, chr_there;
	const uint8_t *vector;
	head_t h;

	cart_unload();
	if (size >= 16 && !memcmp(file, "UNIF", 4))
		return "This is a UNIF file; only files in the iNES form can be played";
	if (size >= 16 && (!memcmp(file, "FDS\x1a", 4) || !memcmp(file, "\x01*NINTENDO-HVC*", 15)))
		return "This is a disk of the Famicom Disk System; only cartridges can be played";
	if (size < 16 || memcmp(file, "NES\x1a", 4))
		return "This is not a file of an NES game";
	read_head(&h, file, size);
	if (h.new_form && (file[7] & 3) == 3 && (file[13] & 15) > 4)
		return "This game is for another kind of console";			/* 1.22 */
	if (!h.prg)
		return "The head of this file says that there is no program in it";
	if (h.prg > 0x4000000 || h.chr > 0x4000000)
		return "The head of this file names a size that no cartridge has";
	has_trainer = h.flags & 4;
	if (has_trainer) {
		if (size < 16 + 512)
			return "The file ends before the program begins";
		memcpy(trainer, file + 16, 512);
		at += 512;
	}
	if (at >= size)
		return "The file ends before the program begins";
	for (kind = cart_common; kind->maps && kind->mapper != h.mapper; kind++)
		;
	if (!kind->maps)
		for (kind = board_rare; kind->maps && kind->mapper != h.mapper; kind++)
			;
	if (!kind->maps) {
		char *to = unknown + sizeof text - 1;

		memcpy(unknown, text, sizeof text);

		for (unsigned part = 1000; part; part /= 10)
			if (h.mapper >= part || part == 1)
				*to++ = (char)('0' + h.mapper / part % 10);
		*to = 0;
		kind = NULL;
		return unknown;
	}

	cart.mapper = h.mapper;
	cart.submapper = h.submapper;
	cart.region = h.region;
	cart.mirror = h.flags & 8 ? MIRROR_FOUR : h.flags & 1 ? MIRROR_DOWN : MIRROR_ACROSS;		/* 1.3, 1.5 */
	cart.wires = h.flags & 9;
	cart.watch = kind->watch;
	cart.counts = kind->to != NULL;
	cart.calm = kind->calm;
	cart.calm_end = kind->calm_end;
	cart.steps = kind->steps != NULL;
	cart.sound = kind->sound != NULL;
	cart.crc = crc32_of(file + 16, size - 16);
	cart.prg_size = whole((uint32_t)h.prg);
	cart.chr_size = whole((uint32_t)h.chr);
	memories(&h);
	cart.conflicts = kind->conflicts || h.conflicts;
	if (h.new_form && (cart.submapper == 1 || cart.submapper == 2) && (cart.mapper == 2 || cart.mapper == 3 ||
			cart.mapper == 7 || cart.mapper == 11 || cart.mapper == 30))		/* 2.15 */
		cart.conflicts = cart.submapper == 2;

	nes_more_size = whole(cart.prg_ram_size) + whole(cart.chr_ram_size);
	cart.prg = block(0, cart.prg_size);
	cart.chr = cart.chr_size ? block(1, cart.chr_size) : NULL;
	nes_more = nes_more_size ? block(2, nes_more_size) : NULL;
#ifdef FAST_PICTURE
	cart.tiles = block(3, (cart.chr_size + cart.chr_ram_size) / 16 * 17);
	if (!cart.tiles) {
		cart_unload();
		return "There is not enough memory for this game";
	}
#endif
	if (!cart.prg || (cart.chr_size && !cart.chr) || (nes_more_size && !nes_more)) {
		cart_unload();
		return "There is not enough memory for this game";
	}
	if (cart.mapper == 34 && is_nina())
		cart.conflicts = 0;
	prg_there = least((uint32_t)h.prg, size - at);
	copy_rom(cart.prg, file + at, (uint32_t)h.prg, prg_there);
	at += prg_there;
	chr_there = least((uint32_t)h.chr, size - at);
	if (cart.chr)
		copy_rom(cart.chr, file + at, (uint32_t)h.chr, chr_there);
	cart.prg_ram = cart.prg_ram_size ? nes_more : NULL;
	cart.chr_ram = cart.chr_ram_size ? nes_more + whole(cart.prg_ram_size) : NULL;
	if (nes_more)
		memset(nes_more, 0xff, nes_more_size);
	if (has_trainer && cart.battery_size > 0x1000)
		memcpy(cart.prg_ram + 0x1000, trainer, least(512, cart.battery_size - 0x1000));

	cart_power();
	if (prg_there < h.prg) {				/* O10 */
		vector = nes_rd[31] ? (const uint8_t *)(nes_rd[31] + 0xfffc) : cart.prg;
		if (vector >= cart.prg + prg_there && vector < cart.prg + cart.prg_size) {
			cart_unload();
			return "The file is cut off: the part in which the program begins is missing";
		}
	}
	return NULL;
}

void cart_unload(void)
{
	for (unsigned i = 0; i < 4; i++)
		free(blocks[i]), blocks[i] = NULL;
	memset(&cart, 0, sizeof cart);
	memset(nes_rd, 0, sizeof nes_rd);
	memset(nes_wr, 0, sizeof nes_wr);
	memset(nes_vrd, 0, sizeof nes_vrd);
	memset(nes_vwr, 0, sizeof nes_vwr);
	nes_more = NULL;
	nes_more_size = 0;
	kind = NULL;
	has_trainer = false;
}

/* ---------------------------------------------------------------- what nes.h asks */

void cart_maps(void)
{
	uintptr_t before[16];
	uint8_t known = nes_vrd_new;

	memcpy(before, nes_vrd, sizeof before);
	memset(nes_rd, 0, sizeof nes_rd);
	memset(nes_wr, 0, sizeof nes_wr);
	memset(nes_vrd, 0, sizeof nes_vrd);
	memset(nes_vwr, 0, sizeof nes_vwr);
	nes_map_new = 0xff;				/* boards may write into them by themselves then */
	nes_vrd_new = 1;
	if (!kind)
		return;
	for (unsigned i = 0; i < 4; i++)
		nes_rd[i] = nes_wr[i] = (uintptr_t)nes.ram - (i << 11);
	ram6000(0, 1, 1);
	mirror(nes.board.mirror);
	kind->maps();
	nes_vrd_new = known || kind->sets || memcmp(before, nes_vrd, sizeof before);
}

void cart_power(void)
{
	memset(&nes.board, 0, sizeof nes.board);
	for (unsigned i = 0; i < 4; i++)
		nes.board.when[i] = NEVER;
	if (!kind)
		return;
	nes.board.mirror = cart.mirror;
	if (cart.prg_ram)
		memset(cart.prg_ram + cart.battery_size, 0xff, whole(cart.prg_ram_size) - cart.battery_size);
	if (cart.chr_ram)
		memset(cart.chr_ram, 0, whole(cart.chr_ram_size));
	if (has_trainer && cart.battery_size <= 0x1000)
		memcpy(cart.prg_ram + 0x1000, trainer, 512);
	if (kind->power)
		kind->power();
	cart_maps();
}

void cart_reset(void)
{
	if (kind && kind->reset) {
		kind->reset();
		cart_maps();
	}
}

uint8_t cart_read(uint16_t a, int32_t clock) { return (kind->read ? kind->read : nobody)(a, clock); }

void cart_write(uint16_t a, uint8_t v, int32_t clock)
{
	if (a >= 0x6000 && a < 0x8000 && perhaps_no_ram()) {
		nes.board.ram_used = 1;
		cart_maps();
		if (nes_wr[a >> 11]) {
			*(uint8_t *)(nes_wr[a >> 11] + a) = v;
			return;
		}
		nes.board.ram_used = 0;			/* it is switched off now */
		cart_maps();
	}
	if (cart.conflicts && a >= 0x8000)			/* 2.12 */
		v &= nes_rd[a >> 11] ? *(const uint8_t *)(nes_rd[a >> 11] + a) : 0xff;
	kind->write(a, v, clock);
}

void cart_to(int32_t clock)
{
	if (kind->to)
		kind->to(clock);
}
void cart_steps(unsigned n, int32_t dot) { kind->steps(n, dot); }
unsigned cart_steps_left(void) { return kind->left ? kind->left() : 0; }
int32_t cart_step_seen(int32_t dot) { return seen_in(dot) + kind->late; }
bool cart_sets(unsigned which, const uint8_t *chr[8]) { return kind->sets(which, chr); }
unsigned cart_latches(void) { return (R[6] & 1) | (R[7] & 1) << 1; }
void cart_latches_are(unsigned latches)
{
	R[6] = latches & 1;
	R[7] = latches >> 1 & 1;
	mmc2_patterns(0);
	mmc2_patterns(1);
}
int32_t cart_irq_at(void) { return kind->irq_at ? kind->irq_at() : NEVER; }

/* A time that is long over stays long over: it must not run away while a game runs for hours */
enum { LONG_AGO = -1000000 };
static int32_t earlier(int32_t when, int32_t clocks)
{
	return when == NEVER ? NEVER : when - clocks < LONG_AGO ? LONG_AGO : when - clocks;
}
void cart_rebase(int32_t clocks)
{
	for (unsigned i = 0; i < 4; i++)
		nes.board.when[i] = earlier(nes.board.when[i], clocks);
	nes.board.now = earlier(nes.board.now, clocks);
}

bool cart_fits(const board_t *b)
{
	bool good = b->now >= LONG_AGO && b->now <= NEVER && b->count > -0x1000000 && b->count < 0x1000000 &&
		b->latch > -0x1000000 && b->latch < 0x1000000;

	for (unsigned i = 0; i < 4; i++)
		good = good && b->when[i] >= LONG_AGO && b->when[i] <= NEVER;
	/* 8 bits that count lines; with others steps_down() could divide by 0, and nothing could be foreseen */
	if (cart.steps)
		good = good && !((b->count | b->latch) & ~255) && (b->when[0] <= 0 || b->when[0] == NEVER);
	if (kind && kind->maps == rambo_maps)
		good = good && (b->when[2] == NEVER) == !b->reg[TENGEN_CLOCKS];
	if (kind && kind->maps == mmc2_maps)
		good = good && b->reg[6] < 2 && b->reg[7] < 2;
	return good;
}

uint8_t cart_look(uint16_t a, unsigned kind_of, int32_t dot)
{
	return kind->look ? kind->look(a, kind_of, dot) : cart_byte(a);
}
void cart_look_write(uint16_t a, uint8_t v, int32_t dot) { (void)a, (void)v, (void)dot; }	/* nobody is there */

int32_t cart_sound(unsigned clocks) { return kind->sound ? kind->sound(clocks) : 0; }
bool cart_sound_rests(void) { return kind->sound_rests && kind->sound_rests(); }
