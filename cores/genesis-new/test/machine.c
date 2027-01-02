/* SPDX-License-Identifier: MIT
 *
 * machine.c: checks ../machine.c and ../pads.c with both processors, and small stand-ins for the cartridge, the
 * picture chip, the sound chips and the other machines.  The stand-ins write down who called them, with what and at
 * which clock.  Returns 1 if anything is wrong.  machine_mutants.txt has mistakes that it must find.
 *
 *   cc -std=gnu11 -O2 -Wall -Wextra -I.. -o machine machine.c && ./machine
 *
 * Written from: facts/machine.md; the number of the fact stands with each check.  "head" means a choice that is
 * written at the head of machine.c or pads.c: such a check only keeps it as it is.
 * No source of an emulator was read for it.
 */
#include <stdio.h>
#include <stdlib.h>
#include "../machine.c"
#include "../pads.c"

/* ---------------------------------------------------------------- the stand-ins */

enum { CART_W = 1, CART_PORT, VDP_R, VDP_W, TAKEN, PSG_W, FM_W, FM_R, FM_POWER, CART_POWER, VDP_POWER, SOUND_POWER,
	SMS, LOADED, LOADED4 };
typedef struct { int what; uint32_t a, v; uint32_t clock, z80; } call_t;
#define CALLS 4096
static call_t call[CALLS];
static unsigned calls;
static uint32_t heard;			/* the clock that the sound was told last */

static void note(int what, uint32_t a, uint32_t v)
{
	if (calls < CALLS)
		call[calls] = (call_t){ what, a, v, md.clock, md.z80_clock };
	calls++;
}
/* the only call since calls was set to 0, or nothing */
static call_t only(void) { return calls == 1 ? call[0] : (call_t){ 0, 0, 0, 0, 0 }; }

cart_t cart;
static uint16_t rom[0x20000];		/* 256 KiB, again and again; words in our order */
enum { GAP = 0x9fe000 };		/* nobody answers in these 4 KiB */
void cart_power(void) { note(CART_POWER, 0, 0); }
uint16_t cart_read(uint32_t a)
{
	if (a >= 0xa00000 || a & 1)
		note(-1, a, 0);			/* md.h does not allow it */
	if (a >> 12 == GAP >> 12)
		return md.open_bus;
	return rom[a >> 1 & 0x1ffff];
}
void cart_write(uint32_t a, uint16_t v, unsigned lanes) { note(CART_W, a | (uint32_t)lanes << 24, v); }
void cart_port(uint32_t a, uint8_t v) { note(CART_PORT, a, v); }
static uint32_t in_banks = 0xffffffff, wire;	/* 512 KiB of program behind cart.plain, and one word there that is none */
const uint16_t *cart_piece(uint32_t a, uint32_t *hole)
{
	*hole = wire;
	return a >> 19 == in_banks >> 19 ? rom : NULL;
}

/* the picture chip: 262 lines (50 pictures a second: 313), 224 shown.  The frame interrupt comes 40 clocks after line 224 begins */
static uint16_t vdp_word;		/* what it reads */
static uint32_t vdp_wait;		/* so much an access takes longer */
static uint32_t vdp_dma;		/* a write to port 4 is a DMA of so many clocks */
static uint8_t flag4, flag6;		/* interrupts that wait */
static uint32_t flag4_at;		/* 0, or when flag4 comes */
static uint16_t opened;			/* md.open_bus when it was asked */
static uint32_t vdp_last;		/* the last clock it was brought to */
void vdp_power(void)
{
	note(VDP_POWER, 0, 0);
	flag4 = flag6 = 0;
	flag4_at = 0;
	md.vdp.line_at = md.clock;
	md.vdp.line = 0;
}
void vdp_to(uint32_t clock)
{
	vdp_last = clock;
	while (md_past(clock, md.vdp.line_at + MCLK_LINE)) {
		md.vdp.line_at += MCLK_LINE;
		md.vdp.line = (uint16_t)((md.vdp.line + 1) % (cart.pal ? 313 : 262));
		md.vdp.event = 0;
		if (md.vdp.line == 224)
			md.vdp.frame_done = 1;
	}
	if (md.vdp.line == 224 && !md.vdp.event && md_past(clock, md.vdp.line_at + 40)) {
		md.vdp.event = 1;
		flag6 = 1;
		md.z80_int = 1;
		md.z80_int_end = md.vdp.line_at + 40 + MCLK_LINE;
	}
	if (flag4_at && md_past(clock, flag4_at)) {
		flag4 = 1;
		flag4_at = 0;
	}
}
uint16_t vdp_read(unsigned port)
{
	opened = md.open_bus;
	note(VDP_R, port, 0);
	md.clock += vdp_wait;
	return vdp_word;
}
void vdp_write(unsigned port, uint16_t v)
{
	note(VDP_W, port, v);
	md.clock += vdp_wait;
	if (port == 4 && vdp_dma) {
		bus_taken(md.clock, md.clock + vdp_dma);
		md.clock += vdp_dma;
		vdp_to(md.clock);
	}
}
void vdp_loaded(void) { note(LOADED, 0, 0); }
void vdp4_loaded(void) { note(LOADED4, 0, 0); }
unsigned vdp_level(void) { return flag6 && md.vdp.reg[1] & 0x20 ? 6 : flag4 && md.vdp.reg[0] & 0x10 ? 4 : 0; }
void vdp_taken(unsigned level)
{
	note(TAKEN, level, 0);
	if (level == 6)
		flag6 = 0;
	if (level == 4)
		flag4 = 0;
}

void sound_psg(uint8_t v, uint32_t now) { note(PSG_W, now, v); }
void sound_fm_reset(uint32_t now) { note(FM_POWER, now, 0); }
void sound_fm(unsigned port, uint8_t v, uint32_t now) { note(FM_W, port, v); heard = now; }
uint8_t sound_fm_read(unsigned port, uint32_t now) { note(FM_R, port, 0); heard = now; return (uint8_t)(0xf0 | port); }
void sound_power(void) { note(SOUND_POWER, 0, 0); }
void sound_to(uint32_t clock) { heard = clock; }
void sms_power(void) { note(SMS, 1, 0); }
void sms_reset(void) { note(SMS, 2, 0); }
void sms_frame(void) { note(SMS, 3, 0); }

/* ---------------------------------------------------------------- checks */

static unsigned checks, wrong, checks_before, wrong_before;
static void check(const char *what, uint32_t got, uint32_t want)
{
	checks++;
	if (got == want)
		return;
	wrong++;
	printf("  %s: %x, not %x: WRONG\n", what, got, want);
}
static void group(const char *name)
{
	printf("%-34s %4u checks, %u wrong\n", name, checks - checks_before, wrong - wrong_before);
	checks_before = checks;
	wrong_before = wrong;
}

static unsigned at_word;
static void org(uint32_t a) { at_word = a >> 1; }
static void words(unsigned n, const uint16_t *v)
{
	while (n--)
		rom[at_word++] = *v++;
}
#define W(...) words(sizeof((uint16_t[]){ __VA_ARGS__ }) / 2, (uint16_t[]){ __VA_ARGS__ })
/* a program for the 68000 at 000200, where it stands after power on; its queue has the first two words already */
static void program(unsigned n, const uint16_t *v)
{
	org(0x200);
	words(n, v);
	md.cpu.next[0] = rom[0x100];
	md.cpu.next[1] = rom[0x101];
}
#define P(...) program(sizeof((uint16_t[]){ __VA_ARGS__ }) / 2, (uint16_t[]){ __VA_ARGS__ })

/* power on with an empty cartridge of NOPs; the program starts at 000200, interrupts at 000300 and 000400 */
static void start(void)
{
	memset(&cart, 0, sizeof(cart));
	for (unsigned i = 0; i < sizeof(rom) / 2; i++)
		rom[i] = 0x4e71;
	org(0);
	W(0x00ff, 0xfe00, 0x0000, 0x0200);
	org(0x70);
	W(0, 0x0300);
	org(0x78);
	W(0, 0x0400);
	vdp_word = 0;
	vdp_wait = vdp_dma = 0;
	md_fine = 0;
	md_trace = md_trace_z80 = NULL;
	md_power();
	calls = 0;
}
static void step(unsigned n)
{
	while (n--) {
		m68k_step(&md.cpu);
		vdp_to(md.clock);
	}
}
/* the Z80 runs, with this program at 0000 */
static void sing(unsigned n, const uint8_t *program)
{
	memcpy(md.zram, program, n);
	md.z80_reset = md.z80_bus = 0;
	md.z80_clock = md.clock;
}
#define Z(...) sing(sizeof((uint8_t[]){ __VA_ARGS__ }), (uint8_t[]){ __VA_ARGS__ })

/* what the 68000 wrote to the Z80's side waits until the Z80 is brought up: md.h */
static void arrive(void) { z80_to(md.clock); }

/* ---- the 68000's side ---- */

static void memory(void)
{
	start();
	cpu_write(0xff1234, 0xabcd, 3, 5);			/* md.h: a word as it is, the byte of a at a ^ 1 */
	check("a word in the work memory", md.ram[0x1234 / 2], 0xabcd);
	check("its upper byte", cpu_read8(0xff1234, 5), 0xab);
	check("its lower byte", cpu_read8(0xff1235, 5), 0xcd);
	cpu_write8(0xff1234, 0x11, 5);
	check("a byte at an even address", md.ram[0x1234 / 2], 0x11cd);
	cpu_write8(0xff1235, 0x22, 5);
	check("a byte at an odd address", md.ram[0x1234 / 2], 0x1122);
	for (uint32_t a = 0xe00000; a < 0x1000000; a += 0x10000)	/* 2.15 */
		check("the work memory again and again", cpu_read(a + 0x1234, 5), 0x1122);
	cpu_write(0xe0fffe, 0x3344, 3, 5);
	check("its last word, written far below", md.ram[0x7fff], 0x3344);
	check("no call for all this", calls, 0);

	rom[0x1000 / 2] = 0xbeef;
	check("the cartridge", cpu_read(0x001000, 6), 0xbeef);
	check("an even byte of it", cpu_read8(0x001000, 5), 0xbe);
	check("an odd byte of it", cpu_read8(0x001001, 5), 0xef);
	rom[0x1ffff] = 0x5a5a;
	check("the cartridge goes up to 9FFFFF", cpu_read(0x9ffffe, 5), 0x5a5a);
	check("only right addresses for cart_read", calls, 0);
	cpu_write(0x9ffffe, 0x1234, 3, 5);
	check("a word to it", only().what == CART_W && only().a == 0x39ffffe && only().v == 0x1234, 1);
	calls = 0;
	cpu_write8(0x200001, 0x56, 5);
	check("a byte to the lower lane", only().what == CART_W && only().a == 0x1200000 && only().v == 0x5656, 1);
	calls = 0;
	cpu_write8(0x200000, 0x57, 5);
	check("a byte to the upper lane", only().what == CART_W && only().a == 0x2200000 && only().v == 0x5757, 1);
	calls = 0;
	cpu_write8(0xa130f1, 3, 5);					/* 9.6, 9.7 */
	check("a register of the cartridge", only().what == CART_PORT && only().a == 0xa130f1 && only().v == 3, 1);
	calls = 0;
	cpu_write(0xa130f0, 0x0102, 3, 5);				/* 9.7 */
	check("a word to it is its lower byte", only().what == CART_PORT && only().a == 0xa130f1 && only().v == 2, 1);
	calls = 0;
	cpu_write8(0xa13000, 9, 5);
	cpu_write8(0xa130ff, 8, 5);
	check("they are A13000 to A130FF", calls == 2 && call[0].a == 0xa13000 && call[1].a == 0xa130ff, 1);
	calls = 0;
	cpu_write8(0xa13100, 9, 5);					/* 2.10 */
	cpu_write8(0xa12fff, 9, 5);
	check("and nothing beside", calls, 0);

	check("DMA from the cartridge", md_word(0x001000), 0xbeef);	/* 2.4 */
	check("DMA from the work memory", md_word(0xff1234), 0x1122);
	check("DMA from the last word", md_word(0xfffffe), 0x3344);
	check("DMA from nowhere", (uint32_t)md_word(0xa00000) << 16 | md_word(0xc00000), 0xffffffff);	/* head */
	group("memory of the 68000");
}

static void open_bus(void)
{
	start();
	/* move.w A12000.l,d0; what is behind it is read: 2.11, 2.12 */
	P(0x3039, 0x00a1, 0x2000, 0x7234, 0x4e71);
	step(1);
	check("a word from nowhere is the next instruction", md.cpu.d[0] & 0xffff, 0x7234);
	start();
	P(0x1039, 0x00b0, 0x0000, 0x1039, 0x00b0, 0x0001, 0x7234);
	step(1);
	check("an even byte of it", md.cpu.d[0] & 0xff, 0x10);
	step(1);
	check("an odd byte of it", md.cpu.d[0] & 0xff, 0x34);
	start();
	P(0x3039, 0x009f, 0xe000, 0x7234, 0x4e71);
	step(1);
	check("the cartridge is told the bus, too", md.cpu.d[0] & 0xffff, 0x7234);
	check("in a DMA it is FFFF", md_word(GAP), 0xffff);		/* head */
	md.open_bus = 0x1234;
	md.z80_bank = GAP >> 15;
	check("and for the Z80", z80_read(0x8000 | (GAP & 0x7fff), 3), 0xff);
	start();
	P(0x3010, 0x7455, 0x4e71);					/* move.w (a0),d0 */
	md.cpu.a[0] = 0xc00004;
	vdp_word = 0x1234;
	step(1);
	check("the picture chip is told the bus", opened, 0x7455);
	check("and gives the word", md.cpu.d[0] & 0xffff, 0x1234);
	start();
	P(0x3010, 0x7455, 0x4e71);
	md.cpu.a[0] = 0xc00010;
	step(1);
	check("the PSG cannot be read: head", md.cpu.d[0] & 0xffff, 0x7455);
	check("and nobody is asked", calls, 0);
	for (uint32_t a = 0xa00000; a < 0xc00000; a += 0x1000) {	/* only registers that are there do something */
		if (a == 0xa10000 || a == 0xa11000)
			continue;
		md.cpu.next[1] = 0x1357;
		calls = 0;
		cpu_write(a + 0x500, 0xffff, 3, 5);
		cpu_write8(a + 0x501, 0xff, 5);
		check("nobody is there", cpu_read(a + 0x500, 5), 0x1357);
		check("nobody hears it", calls, 0);
	}
	cpu_write(0xa11000, 0x0100, 3, 5);				/* 2.14 */
	cpu_write(0xa14000, 0x5345, 3, 5);				/* 7.1 */
	cpu_write(0xa14002, 0x4741, 3, 5);
	cpu_write8(0xa14101, 1, 5);
	check("memory mode and TMSS: nothing", calls, 0);
	group("where nobody answers");
}

static void picture(void)
{
	start();
	vdp_word = 0x1234;
	for (uint32_t a = 0xc00000; a < 0xe00000; a += 0x1fe0)		/* 2.8 */
		for (unsigned p = 0; p < 0x20; p += 2) {
			if ((p & 0x18) == 0x10)
				continue;
			calls = 0;
			check("the picture chip every 32 bytes", cpu_read(a + p, 5), 0x1234);
			check("the port", only().what == VDP_R && only().a == p, 1);
		}
	check("an even byte", cpu_read8(0xc00008, 5), 0x12);
	check("an odd byte", cpu_read8(0xc00009, 5), 0x34);
	calls = 0;
	cpu_write(0xdfffe4, 0x8174, 3, 5);
	check("a word", only().what == VDP_W && only().a == 4 && only().v == 0x8174, 1);
	calls = 0;
	cpu_write8(0xc00001, 0x9a, 5);					/* 2.5 */
	check("a byte is on both halves", only().what == VDP_W && only().a == 0 && only().v == 0x9a9a, 1);
	calls = 0;
	cpu_write8(0xc00000, 0x9b, 5);
	check("an even byte, too", only().what == VDP_W && only().a == 0 && only().v == 0x9b9b, 1);
	for (unsigned p = 0x11; p < 0x18; p += 2) {			/* 10.1, 2.8 */
		calls = 0;
		cpu_write8(0xc00000 + p, (uint8_t)(0x90 + p), 5);
		check("it waits", calls, 0);
		arrive();
		check("the PSG", only().what == PSG_W && only().v == 0x90 + p, 1);
		check("the sound was brought up before", call[0].a, md.clock);
	}
	calls = 0;
	cpu_write(0xc00010, 0x1289, 3, 5);
	arrive();
	check("a word to the PSG is its lower byte", only().what == PSG_W && only().v == 0x89, 1);
	calls = 0;
	cpu_write8(0xc00010, 0x89, 5);
	arrive();
	check("no PSG at an even address", calls, 0);
	cpu_write(0xc0001c, 0x89, 3, 5);
	check("the test register is the picture chip's", only().what == VDP_W && only().a == 0x1c, 1);

	/* the chip is at the clock of the access, and what it takes longer the 68000 waits */
	start();
	P(0x33fc, 0x1111, 0x00c0, 0x0000);				/* move.w #,C00000.l: 5 cycles, 20 clocks */
	vdp_wait = 1000;
	{
		uint32_t before = md.clock;

		vdp_last = 0;
		m68k_step(&md.cpu);
		check("the clock at the write: the fourth cycle", call[0].clock - before, 4 * 4 * 7);
		check("the picture chip was there", vdp_last, call[0].clock);
		check("20 clocks and the wait", md.clock - before, 20 * 7 + 1000);
	}
	start();
	P(0x3010, 0x4e71);						/* move.w (a0),d0 */
	md.cpu.a[0] = 0xc00008;
	vdp_last = 0;
	m68k_step(&md.cpu);
	check("the picture chip was there for a read, too", only().what == VDP_R && vdp_last == call[0].clock, 1);
	group("the picture chip and the PSG");
}

static void side(void)
{
	uint8_t *z = md.zram;

	start();
	md.cpu.next[1] = 0x1357;
	z[0x10] = 0x77;
	check("in reset without the bus: open bus", cpu_read8(0xa00010, 5), 0x13);	/* 3.15 */
	check("its odd bytes", cpu_read8(0xa00011, 5), 0x57);
	cpu_write8(0xa00010, 0x55, 5);
	check("and nothing is written", z[0x10], 0x77);
	cpu_write8(0xa04000, 0x55, 5);
	arrive();
	check("not to the FM chip either", calls, 0);
	md.z80_bus = 1;
	check("with the bus a byte", cpu_read8(0xa00010, 5), 0x77);			/* 4.6 */
	z[0x11] = 0x88;
	check("an odd one", cpu_read8(0xa00011, 5), 0x88);
	check("a word is the even byte twice", cpu_read(0xa00010, 5), 0x7777);		/* 3.14 */
	cpu_write(0xa00002, 0xbeef, 3, 5);						/* 3.13 */
	check("a word: only the upper byte, and at once if nothing waits", z[2] << 8 | z[3], 0xbe00);
	calls = 0;
	cpu_write8(0xc00011, 0x91, 5);
	cpu_write8(0xa00002, 0xbf, 5);
	check("it comes after what waits", z[2] << 8 | calls, 0xbe00);
	arrive();
	check("then it is there", z[2] << 8 | calls, 0xbf01);
	md.z80_reset = 1;
	cpu_write8(0xa00002, 0xc0, 5);
	check("in reset with the bus", z[2], 0xc0);			/* 3.15 */
	md.z80_reset = 0;
	cpu_write8(0xa00003, 0x12, 5);
	cpu_write8(0xa00004, 0x34, 5);
	arrive();
	check("bytes", z[3] << 8 | z[4], 0x1234);
	cpu_write8(0xa03fff, 0x99, 5);
	check("the memory a second time, and what waits is there for a read", cpu_read8(0xa03fff, 5), 0x99);	/* head */
	check("it is the same memory", z[0x1fff], 0x99);
	for (unsigned a = 0x4000; a < 0x6000; a += 0x7fd) {				/* section 3, head */
		calls = 0;
		cpu_write8(0xa00000 + a, (uint8_t)a, 5);
		arrive();
		check("the FM chip", only().what == FM_W && only().a == (a & 3) && only().v == (a & 0xff), 1);
		check("at the clock of the 68000", heard, md.clock);
		calls = 0;
		check("its status", cpu_read8(0xa00000 + a, 5), 0xf0 | (a & 3));
		check("at the clock of the 68000", heard, md.clock);
	}
	calls = 0;
	cpu_write8(0xa07f11, 0x99, 5);			/* section 3: the 68000 has C00011 for this */
	check("behind it nothing: head", calls << 16 | cpu_read(0xa07f04, 5), 0xffff);
	cpu_write8(0xa08012, 0x9a, 5);						/* 3.23 */
	check("from A08000 on all of it again", cpu_read8(0xa0a012, 5) << 8 | z[0x12], 0x9a9a);
	cpu_write8(0xa0c001, 0x28, 5);
	arrive();
	check("also the FM chip", only().what == FM_W && only().a == 1 && only().v == 0x28, 1);
	check("and the end of it", cpu_read(0xa0ff04, 5), 0xffff);
	/* 3.2: nine bits, A15 first; 3.5: the 68000 may do it, too */
	for (unsigned i = 0; i < 9; i++)
		cpu_write8(0xa06000 + (i & 1 ? 0xff : 0), 0xfe | (0x101 >> i & 1), 5);
	arrive();
	check("the bank register", md.z80_bank, 0x101);
	cpu_write8(0xa06100, 0, 5);
	arrive();
	check("it ends at 60FF", md.z80_bank, 0x101);
	cpu_write8(0xa06000, 1, 5);
	arrive();
	check("one write more moves all", md.z80_bank, 0x180);
	group("the Z80's side for the 68000");
}

static void lines(void)
{
	start();
	md.cpu.next[1] = 0x5aa5;
	check("power on: not granted", cpu_read(0xa11100, 5), 0x5ba5);			/* 4.1, 4.17: bit 8, open bus */
	cpu_write(0xa11100, 0x0100, 3, 5);
	check("granted at once", cpu_read(0xa11100, 5), 0x5aa5);			/* head: also in reset */
	check("as a byte: bit 0", cpu_read8(0xa11100, 5), 0x5a);
	cpu_write(0xa11100, 0xfeff, 3, 5);						/* only bit 8 counts */
	check("given back", md.z80_bus, 0);
	cpu_write8(0xa11100, 1, 5);							/* 2.5, 4.19 */
	check("a byte asks, too", md.z80_bus, 1);
	cpu_write8(0xa11101, 0, 5);
	check("an odd byte does nothing", md.z80_bus, 1);
	cpu_write8(0xa11100, 0xfe, 5);
	check("a byte gives back", md.z80_bus, 0);
	check("A11200 in reset", cpu_read(0xa11200, 5), 0x5aa5);			/* 4.18 */
	cpu_write8(0xa11201, 1, 5);
	check("an odd byte does nothing there either", md.z80_reset, 1);
	cpu_write(0xa11200, 0x0100, 3, 5);
	check("reset let go", md.z80_reset, 0);
	check("A11200 then", cpu_read(0xa11200, 5), 0x5ba5);
	arrive();
	check("the FM chip is left alone", calls, 0);
	md.z80.pc = 0x1234;
	md.z80.i = 5;
	md.zram[7] = 7;
	calls = 0;
	cpu_write8(0xa11200, 0, 5);							/* 4.7, 4.8 */
	check("reset: seen at once", cpu_read(0xa11200, 5) >> 8 & 1, 0);
	{
		uint32_t at = md.clock - 4 * 7;						/* less the look at it */

		arrive();
		check("reset: the FM chip", only().what == FM_POWER && only().a == at, 1);
	}
	check("reset: the Z80", md.z80.pc | md.z80.i, 0);
	check("reset: not its memory", md.zram[7], 7);
	calls = 0;
	md.z80.pc = 1;
	cpu_write8(0xa11200, 0, 5);
	arrive();
	check("once more: nothing new", calls | (md.z80.pc != 1), 0);
	group("A11100 and A11200");
}

/* ---- the Z80 ---- */

/* 4.9 by the 68000, the program INC (HL) and JR back, then the 68000 looks at the memory */
static void loading(void)
{
	uint32_t before;
	uint8_t seen;

	start();
	P(0x33fc, 0x0100, 0x00a1, 0x1100,		/* move.w #0100,A11100.l */
	  0x33fc, 0x0100, 0x00a1, 0x1200,
	  0x13fc, 0x0021, 0x00a0, 0x0000,		/* 21 80 00: ld hl,0080 */
	  0x13fc, 0x0080, 0x00a0, 0x0001,
	  0x13fc, 0x0000, 0x00a0, 0x0002,
	  0x13fc, 0x0034, 0x00a0, 0x0003,		/* inc (hl): 11 clocks */
	  0x13fc, 0x0018, 0x00a0, 0x0004,		/* jr -3: 12 clocks */
	  0x13fc, 0x00fd, 0x00a0, 0x0005,
	  0x33fc, 0x0000, 0x00a1, 0x1200,
	  0x33fc, 0x0000, 0x00a1, 0x1100,
	  0x33fc, 0x0100, 0x00a1, 0x1200);
	step(10);
	arrive();
	check("the program is there", memcmp(md.zram, "\x21\x80\x00\x34\x18\xfd", 6) != 0, 0);
	check("in reset it stands", md.z80.pc, 0);
	check("its clock goes on", md.z80_clock, md.clock);				/* head */
	step(1);
	z80_to(md.clock - 4 * 7);
	before = md.z80_clock;
	check("it starts with the write; one fetch follows", md.clock - before, 4 * 7);
	md.clock += 1000 * 15;
	z80_to(md.clock);
	check("it did 1000 clocks", md.zram[0x80], (1000 - 10 + 22) / 23);
	check("and ended its instruction", md.z80_clock - before - 15000 < 23 * 15, 1);
	seen = md.zram[0x80];
	cpu_write8(0xa11100, 1, 5);
	md.clock += 100000;
	cpu_write8(0xa11100, 0, 5);
	arrive();
	check("without the bus it stands", md.zram[0x80], seen);			/* section 4 */
	md.clock += 23 * 15 * 10;
	cpu_write8(0xa11100, 1, 5);
	before = md.zram[0x80];
	check("nobody asked, so it is behind", before, seen);
	seen = cpu_read8(0xa00080, 5);
	check("it went on, and the 68000 reads it", seen >= before + 9 && seen <= before + 11 && seen == md.zram[0x80], 1);
	group("starting and stopping the Z80");
}

static void z80_side(void)
{
	uint32_t t;

	start();
	md.zram[0x1234] = 0x42;
	t = md.z80_clock;
	check("its memory", z80_read(0x1234, 3), 0x42);
	check("three clocks", md.z80_clock - t, 45);
	check("again at 2000", z80_read(0x3234, 4), 0x42);
	check("four for a fetch", md.z80_clock - t, 105);
	z80_write(0x3235, 0x43);
	check("written", md.zram[0x1235], 0x43);
	calls = 0;
	z80_write(0x4002, 0x44);
	check("the FM chip", only().what == FM_W && only().a == 2 && only().v == 0x44, 1);
	check("at the clock of the Z80", heard, md.z80_clock);
	check("its status", z80_read(0x5ffd, 3), 0xf1);
	check("at the clock of the Z80", heard, md.z80_clock);
	calls = 0;
	t = md.z80_clock;
	z80_write(0x7f11, 0x9f);						/* section 3 */
	check("the PSG", only().what == PSG_W && only().v == 0x9f, 1);
	check("at the clock of the Z80", only().a, md.z80_clock);
	check("over the other bus: 3.19", md.z80_clock - t, 45 + 50);
	calls = 0;
	z80_write(0x7f10, 0x9f);
	z80_write(0x7f20, 0x9f);
	z80_write(0x6100, 0x9f);
	check("nothing beside it", calls << 8 | z80_read(0x7f20, 3), 0xff);
	vdp_word = 0x1234;
	check("the picture chip, upper byte", z80_read(0x7f08, 3), 0x12);
	check("lower byte", z80_read(0x7f09, 3), 0x34);
	check("nobody drives the bus: head", opened, 0xffff);
	calls = 0;
	z80_write(0x7f05, 0x81);
	check("written: a byte on both halves", only().what == VDP_W && only().a == 4 && only().v == 0x8181, 1);
	vdp_wait = 700;
	t = md.z80_clock;
	z80_write(0x7f00, 0x81);
	check("the picture chip lets it wait", md.z80_clock - t, 45 + 50 + 700);
	t = md.z80_clock;
	(void)z80_read(0x7f00, 3);
	check("and when it reads", md.z80_clock - t, 45 + 50 + 700);
	vdp_wait = 0;
	t = md.z80_clock;
	check("ports: head", BUS_IN(0x1234), 0xff);
	BUS_OUT(0x1234, 0);
	check("four clocks each", md.z80_clock - t, 2 * 4 * 15);

	/* the window: 3.1, 3.7 */
	rom[0x18000 / 2] = 0x5678;
	md.z80_bank = 0x018000 >> 15;
	t = md.z80_clock;
	check("the window, even", z80_read(0x8000, 3), 0x56);
	check("3.3 clocks more: 3.16", md.z80_clock - t, 45 + 50);
	check("odd", z80_read(0x8001, 3), 0x78);
	rom[0x1fffe / 2] = 0x9abc;
	check("its last byte", z80_read(0xffff, 3), 0xbc);
	calls = 0;
	z80_write(0x8001, 0x12);
	check("written to the cartridge", only().what == CART_W && only().a == 0x1018000 && only().v == 0x1212, 1);
	calls = 0;
	z80_write(0x8002, 0x12);
	check("an even address", only().what == CART_W && only().a == 0x2018002, 1);
	md.z80_bank = 0xff8000 >> 15;						/* 3.18 */
	md.ram[0x8000 / 2] = 0x1111;
	z80_write(0x8000, 0x22);
	check("the work memory is written", md.ram[0x8000 / 2], 0x2211);
	z80_write(0x8001, 0x33);
	check("odd", md.ram[0x8000 / 2], 0x2233);
	check("but not read", z80_read(0x8000, 3), 0xff);
	md.z80_bank = 0xc00000 >> 15;
	calls = 0;
	z80_write(0x8011, 0x9f);
	check("the PSG through the window: head", only().what == PSG_W, 1);
	check("the picture chip through it", z80_read(0x8009, 3), 0x34);
	md.z80_bank = 0xa00000 >> 15;						/* 3.21, head */
	calls = 0;
	z80_write(0x8000, 0x99);
	check("not itself", calls << 8 | z80_read(0x8000, 3) | (uint32_t)(md.zram[0] == 0x99) << 31, 0xff);
	md.z80_bank = 0xa10000 >> 15;
	z80_write(0x9100, 1);
	check("not the registers", md.z80_bus, 0);

	/* 3.17 */
	md.z80_bank = 0;
	t = md.z80_clock;
	bus_taken(t, t + 5000);
	bus_taken(t + 5010, t + 6000);
	bus_taken(t + 9000, t + 9500);
	(void)z80_read(0x1000, 3);
	(void)z80_read(0x4000, 3);
	check("a DMA does not stop it", md.z80_clock - t, 2 * 45);
	(void)z80_read(0x8000, 3);
	check("but at the window it waits", md.z80_clock - t, 5095);
	(void)z80_read(0x8000, 3);
	check("for the next one, too", md.z80_clock - t, 6095);
	(void)z80_read(0x8000, 3);
	check("only as long as it lasts", md.z80_clock - t, 6190);
	md.z80_clock = t + 8995;
	(void)z80_read(0x8000, 3);
	check("not before it begins", md.z80_clock - t, 9090);
	(void)z80_read(0x8000, 3);
	check("the last one", md.z80_clock - t, 9595);
	check("the 68000 is told of the last one", md.bus_end - t, 9500);
	/* the list is full: the Z80 comes up first */
	start();
	Z(0x18, 0xfe);
	for (unsigned i = 0; i < 40; i++)
		bus_taken(md.clock + i * 100, md.clock + i * 100 + 50);
	check("many of them: the Z80 is brought up", md_past(md.z80_clock, md.clock + 3200), 1);
	check("not further", md_past(md.clock + 3600, md.z80_clock), 1);
	/* full, and the Z80 is behind all of them already */
	start();
	Z(0x18, 0xfe);
	for (unsigned i = 0; i < 32; i++)
		bus_taken(md.clock + i * 100, md.clock + i * 100 + 50);
	z80_to(md.clock + 4000);
	t = md.z80_clock;
	bus_taken(t, t + 700);
	(void)z80_read(0x8000, 3);
	check("the next one is the only one", md.z80_clock - t, 700 + 95);
	/* a state is loaded between two pictures: what there was in the time that it goes back does not count any
	 * more */
	start();
	cart.plain = 0xa00000;			/* so the Z80 comes up only when the picture is over */
	P(0x23fc, 0x0000, 0x0000, 0x00c0, 0x0004, 0x60fe);		/* move.l #0,c00004: two DMAs; bra to itself */
	Z(0x18, 0xfe);
	{
		static md_t state;

		memcpy(&state, &md, sizeof md);
		vdp_dma = 3000;
		md_frame();
		check("there was a DMA", md_past(md.bus_end, state.clock + 3000), 1);
		memcpy(&md, &state, sizeof md);
	}
	md.z80_clock += 1000;
	t = md.z80_clock;
	(void)z80_read(0x8000, 3);
	check("no DMA of a time that is not any more", md.z80_clock - t, 95);
	/* the Z80 begins one itself when it is brought up at the end of the picture.  That one is not over then */
	start();
	cart.plain = 0xa00000;
	P(0x60fe);
	Z(0x32, 0x04, 0x7f, 0x18, 0xfe);						/* ld (7f04),a; jr to itself */
	{
		static md_t before, state;
		uint32_t rest;

		memcpy(&before, &md, sizeof md);
		vdp_dma = 3000;
		md_frame();
		memcpy(&state, &md, sizeof md);
		rest = md.bus_end - md.z80_clock;
		check("a DMA of the Z80 at the end", rest > 1000 && rest <= 3000, 1);
		(void)z80_read(0x8000, 3);
		check("it waits for it", md.z80_clock - state.z80_clock, rest + 95);
		vdp_dma = 0;
		md_frame();
		memcpy(&md, &state, sizeof md);
		md_loaded();
		(void)z80_read(0x8000, 3);
		check("behind a loaded state, too", md.z80_clock - state.z80_clock, rest + 95);
		memcpy(&md, &before, sizeof md);
		md_loaded();
		md.z80_clock = t = state.z80_clock + 10;
		(void)z80_read(0x8000, 3);
		check("but not behind one from before it", md.z80_clock - t, 95);
		/* it lasts until behind the next picture: that one is still to be drawn */
		memcpy(&md, &before, sizeof md);
		md_loaded();
		vdp_dma = 300 * MCLK_LINE;
		md_frame();
		check("the next picture is not over", md.vdp.frame_done, 0);
	}
	group("the Z80's own view");
}

/* HALT in mode 1 with interrupts on; at 0038 it counts at 0100 */
static void interrupts(void)
{
	uint32_t begin;

	start();
	Z(0x31, 0x00, 0x20, 0xed, 0x56, 0xfb, 0x76, 0x18, 0xfd);		/* ld sp,2000; im 1; ei; halt; jr -3 */
	memcpy(md.zram + 0x38, "\x21\x00\x01\x34\xfb\xc9", 6);			/* ld hl,0100; inc (hl); ei; ret */
	md.clock += 4000;
	z80_to(md.clock);
	check("it halts", md.z80.halted, 1);
	md.z80_int = 1;
	begin = md.z80_clock + 300;
	md.z80_int_end = begin + MCLK_LINE;
	z80_to(begin - 1);							/* 4.12: the line is not on yet */
	check("not before its time", md.zram[0x100] | (uint32_t)md_past(md.z80_clock, begin) << 8, 0x100);
	z80_to(begin + 200);
	check("taken at its own clock", md.zram[0x100] | md.z80.halted, md.zram[0x100]);
	z80_to(begin + 1500);
	check("once", md.zram[0x100] >= 1, 1);
	z80_to(begin + MCLK_LINE + 600);
	check("again as long as the line is on", md.zram[0x100] >= 3 && md.zram[0x100] <= 5, 1);	/* 4.13 */
	check("then it is off", md.z80_int, 0);
	md.zram[0x100] = 0;
	z80_to(md.z80_clock + 100000);
	check("and stays off", md.zram[0x100], 0);

	/* the Z80 is brought up a line late: it has to see all of it, and not what is behind it */
	begin = md.z80_clock + 1000;
	md.z80_int = 1;
	md.z80_int_end = begin + MCLK_LINE;
	z80_to(begin + 5 * MCLK_LINE);
	check("late, but the same", md.zram[0x100] >= 3 && md.zram[0x100] <= 5, 1);

	/* the bus taken away for longer than the line is on: lost (4.3) */
	md.zram[0x100] = 0;
	begin = md.z80_clock;
	md.z80_int = 1;
	md.z80_int_end = begin + MCLK_LINE;
	md.z80_bus = 1;
	z80_to(begin + MCLK_LINE);
	md.z80_bus = 0;
	z80_to(begin + 3 * MCLK_LINE);
	check("lost while the bus was away", md.zram[0x100] | md.z80_int, 0);
	/* 4.23: the byte is FF; mode 2 reads its address at I * 256 + FF */
	md.z80.im = 2;
	md.z80.i = 0x02;
	md.zram[0x2ff] = 0x38;
	md.zram[0x300] = 0;
	md.z80_int = 1;
	md.z80_int_end = md.z80_clock + 2 * 15 + MCLK_LINE;
	z80_to(md.z80_clock + 1500);
	check("mode 2", md.zram[0x100] >= 1, 1);
	group("the interrupt of the Z80");
}

/* ---- the 68000's interrupts and time ---- */

static void levels(void)
{
	start();
	P(0x46fc, 0x2300, 0x4e71, 0x4e71);					/* move #2300,sr */
	step(2);
	flag4 = 1;
	step(1);
	check("switched off in the picture chip", md.cpu.pc & 0xffff00, 0x200);
	md.vdp.reg[0] = 0x10;
	calls = 0;
	step(1);
	check("level 4: its routine", md.cpu.pc, 0x300);			/* section 12: vector 70 */
	check("the picture chip hears it", only().what == TAKEN && only().a == 4, 1);
	check("the mask", md.cpu.sr & 0x700, 0x400);
	flag4 = 1;
	step(1);
	check("not again", md.cpu.pc, 0x302);					/* 12.1 */
	flag6 = 1;
	md.vdp.reg[1] = 0x20;
	calls = 0;
	step(1);
	check("level 6 comes through", md.cpu.pc, 0x400);
	check("the picture chip hears that, too", only().what == TAKEN && only().a == 6, 1);
	check("level 4 waits", flag4, 1);

	/* 12.2, 12.7: the frame interrupt comes while the 68000 already takes the other one */
	start();
	P(0x46fc, 0x2300, 0x4e71, 0x4e71);
	step(1);
	md.vdp.reg[0] = 0x10;
	md.vdp.reg[1] = 0x20;
	flag4 = 1;
	md.vdp.line = 224;
	md.vdp.event = 0;
	md.vdp.line_at = md.clock + 5 * 7 - 40;		/* it comes within the first clocks of the exception */
	calls = 0;
	m68k_step(&md.cpu);
	check("the line routine runs", md.cpu.pc, 0x300);
	check("the frame interrupt is forgotten", flag6 << 1 | flag4, 1);
	group("interrupts of the 68000");
}

static uint32_t traced[8], traces, traced_z80;
static void trace(void) { if (traces < 8) traced[traces] = md.cpu.pc; traces++; }
static void trace_z80(void) { traced_z80++; }

static void time(void)
{
	uint32_t before, work, frame;
	static md_t copy;

	start();
	check("reset takes 40 clocks", md.clock, 40 * 7);			/* m68k.h */
	P(0x60fe);								/* bra.s to itself: 10 clocks */
	md_frame();								/* to the start of line 224 */
	check("the picture ends", md.vdp.line, 224);
	check("and is taken back", md.vdp.frame_done, 0);
	/* 1.9: of 488 4/7 clocks 480 4/7 are left, so 125,910 in a picture */
	md.cpu.d[7] = 0;
	org(0x500);
	W(0x5287, 0x60fc);							/* addq.l #1,d7: 8; bra.s: 10 */
	P(0x4ef9, 0, 0x0500);							/* jmp 500.l */
	before = md.clock;
	md_frame();
	frame = md.clock - before;
	work = md.cpu.d[7] * 18;
	check("a picture has 262 lines", (frame + 200) / MCLK_LINE, 262);
	check("the work of a picture", work > 125910 - 40 && work < 125910 + 40, 1);
	check("the Z80 is there, too", md.z80_clock, md.clock);
	check("and the sound", heard, md.clock);

	/* a DMA over 100 lines: the 68000 loses nothing for them */
	start();
	P(0x33fc, 0, 0x00c0, 0x0004, 0x60fe);
	vdp_dma = 100 * MCLK_LINE + 100;
	before = md.clock;
	md_frame();
	/* it ends in line 100; lines 101 to 224 cost 8 clocks each, and what is left are whole bras of 10 clocks */
	check("no loss in a DMA", (md.clock - before - 20 * 7 - vdp_dma - 124 * 56) % 70, 0);
	check("its end", md.bus_end - before, 16 * 7 + vdp_dma);
	/* md.bus_end does not get old: head of md.h */
	vdp_dma = 0;
	for (unsigned i = 0; i < 3; i++)
		md_frame();
	check("the end of an old DMA is moved on", md.clock - md.bus_end < 2 * 262 * MCLK_LINE, 1);
	check("and has passed", md_past(md.z80_clock, md.bus_end), 1);

	/* when the Z80 runs: a tight loop that counts lines apart */
	start();
	P(0x60fe);
	Z(0x18, 0xfe);								/* jr to itself */
	md_trace = trace;
	md_trace_z80 = trace_z80;
	traces = traced_z80 = 0;
	md_frame();
	md_trace = md_trace_z80 = NULL;
	check("a trace for each instruction", traces >= 224 * 3364 / 70 - 5 && traces <= 224 * 3364 / 70 + 5, 1);
	check("before it", traced[0], 0x200);
	check("and for the Z80", traced_z80 >= 224 * 19 - 2 && traced_z80 <= 224 * 19 + 2, 1);

	/* not md_fine: only when the picture is over.  The loop writes the clock down in the stand-in of the FM chip.
	 * In each line if the window shows more than the program (cart.plain) */
	for (unsigned fine = 0; fine < 6; fine++) {
		uint32_t most = 0;

		start();
		P(0x60fe);
		Z(0x32, 0x00, 0x40, 0x18, 0xfb);				/* ld (4000),a; jr: 25 clocks */
		md_fine = fine == 1;
		cart.plain = 0x108000;
		md.z80_bank = fine == 2 ? 0x20 : fine > 2 ? 0x21 : 0;
		in_banks = fine > 3 ? 0x100000 : 0xffffffff;		/* 4 and 5: there is only the program all the same */
		wire = fine == 5 ? 0x10fffe : 0x110000;			/* 5: but for a word of an EEPROM */
		calls = 0;
		md_frame();
		for (unsigned i = 0; i < calls && i < CALLS; i++)
			if (call[i].clock - call[i].z80 < 0x80000000 && call[i].clock - call[i].z80 > most)
				most = call[i].clock - call[i].z80;
		check("how far it may be behind", fine == 1 ? most < 500 :
		      fine == 3 || fine == 5 ? most > 3000 && most < MCLK_LINE + 200 : most > 220 * MCLK_LINE, 1);
	}
	md_fine = 0;

	/* a copy of md is all there is: the same goes on from it */
	start();
	P(0x5287, 0x60fc);
	Z(0x34, 0x18, 0xfd);
	md_frame();
	memcpy(&copy, &md, sizeof(md));
	md_frame();
	work = md.cpu.d[7] ^ md.clock ^ md.zram[md.z80.hl & 0x1fff] << 8 ^ md.z80_clock;
	memcpy(&md, &copy, sizeof(md));
	md_frame();
	check("a state goes on in the same way",
	      md.cpu.d[7] ^ md.clock ^ md.zram[md.z80.hl & 0x1fff] << 8 ^ md.z80_clock, work);

	/* over the end of the clock */
	start();
	P(0x60fe);
	Z(0x18, 0xfe);
	md.clock = md.z80_clock = md.vdp.line_at = md.bus_end = 0xffff0000;
	md_frame();
	md_frame();
	check("the clock runs over", md.vdp.line << 16 | (md.clock - 0xffff0000) / MCLK_LINE, 224 << 16 | (262 + 224));
	group("time");
}

/* 3.16: what the 68000 loses by the Z80's way over its bus, and when: head of machine.c */
/* time that no instruction took, where in a line it began */
static uint32_t jumps, jump_from[2], untold, last_trace;
static void trace_jump(void)
{
	uint32_t took = md.clock - last_trace, from = (last_trace + MCLK_LINE - md.vdp.line_at) % MCLK_LINE;

	untold += vdp_last != md.clock;
	if (took > 10 * 7 + 56) {				/* the longest instruction here, and 1.9 */
		jumps++;
		from = from < MCLK_LINE / 2 ? from + MCLK_LINE : from;
		jump_from[0] = from < jump_from[0] ? from : jump_from[0];
		jump_from[1] = from > jump_from[1] ? from : jump_from[1];
	}
	last_trace = md.clock;
}
static void stolen(void)
{
	static const struct { uint16_t to; int what; unsigned price; } place[] = {
		{ 0x8000, CART_W, 77 }, { 0xffff, CART_W, 77 }, { 0x7f11, PSG_W, 77 }, { 0x7f00, VDP_W, 77 },
		{ 0x4000, FM_W, 0 }, { 0x8000, CART_W, 77 },			/* the last with 50 pictures a second */
	};
	static md_t slices;
	uint32_t before, rest, asked;

	for (unsigned i = 0; i < 6; i++) {
		const unsigned lines = i == 5 ? 313 : 262;

		start();
		cart.pal = i == 5;
		md_power();
		org(0x500);
		W(0x5287, 0x60fc);						/* addq.l #1,d7: 8; bra.s: 10 */
		P(0x4ef9, 0, 0x0500);						/* jmp 500.l */
		/* ld (to),a: 13; jr: 12 */
		Z(0x32, (uint8_t)place[i].to, (uint8_t)(place[i].to >> 8), 0x18, 0xfb);
		md_frame();
		calls = 0;
		md_frame();
		asked = calls;							/* in one picture, which the next one pays */
		md.cpu.d[7] = 0;
		md_trace = trace_jump;
		last_trace = before = md.clock;
		calls = jumps = untold = jump_from[1] = 0;
		jump_from[0] = 2 * MCLK_LINE;
		md_frame();
		md_trace = NULL;
		check("the Z80 did that", calls > 2000 && calls < CALLS && call[9].what == place[i].what, 1);
		rest = md.clock - before - lines * 56 - md.cpu.d[7] * 18 * 7;	/* a picture less 1.9 and the work */
		check("11 clocks for each access of the picture before",
			rest + lines / 2 + 126 - asked * place[i].price < 2 * (lines / 2 + 126), 1);
		check("once in a line", place[i].price ? jumps >= lines - 2 && jumps <= lines : !jumps, 1);
		if (place[i].price)			/* behind the first instruction that ends in it */
			check("at its start", jump_from[0] >= MCLK_LINE - 70 && jump_from[1] < MCLK_LINE, 1);
		check("the picture chip hears of it at once", untold, 0);
	}
	cart.pal = 0;
	/* md_fine changes when the Z80 runs, not what comes out: md.h */
	for (unsigned fine = 0; fine < 2; fine++) {
		start();
		/* addq.l #1,d7; move.w d7,A11100.l; bra.s */
		P(0x5287, 0x33c7, 0x00a1, 0x1100, 0x60f6);
		Z(0x3a, 0x00, 0x80, 0x34, 0x18, 0xfa);				/* ld a,(8000); inc (hl); jr */
		md.z80.hl = 0x100;
		md_fine = (uint8_t)fine;
		for (unsigned i = 0; i < 3; i++)
			md_frame();
		if (!fine)
			memcpy(&slices, &md, sizeof(md));
	}
	md_fine = 0;
	check("md_fine gives the same", memcmp(&slices, &md, sizeof(md)), 0);
	check("and the Z80 did something", md.zram[0x100] != 0, 1);
	/* what is not paid yet is in the state */
	start();
	P(0x5287, 0x60fc);
	Z(0x3a, 0x00, 0x80, 0x18, 0xfb);
	md_frame();
	memcpy(&slices, &md, sizeof(md));
	md_frame();
	rest = md.cpu.d[7] ^ md.clock ^ md.z80_clock;
	z80_to(md.clock + 3000);
	memcpy(&md, &slices, sizeof(md));
	md_frame();
	check("a state holds what is not paid yet", md.cpu.d[7] ^ md.clock ^ md.z80_clock, rest);
	group("what the Z80 costs the 68000");
}

/* The list of what waits (md.h) must not be seen.  Both sides do something by chance; for w = 0 the Z80 is brought up
 * at once behind each access of the 68000 */
static uint32_t chance;
static unsigned below(unsigned n)
{
	chance = chance * 1103515245u + 12345;
	return (chance >> 8) % n;
}
static void waiting(void)
{
	static md_t once;
	static call_t first[CALLS];
	static const char *const what[] = { "the same state", "the same calls" };
	unsigned most = 0, differ[2] = { 0, 0 }, reads = 0, n[2];

	for (unsigned round = 0; round < 300; round++) {
		uint32_t sum[2] = { 0, 0 };

		for (unsigned w = 0; w < 2; w++) {
			start();
			cart.plain = 0xa00000;
			chance = round;
			md.z80_bank = round & 0xff;
			/* ld hl,0100; inc (hl); ld a,(hl); ld (7f11),a; ld (4001),a; ld a,(8000); add a,(hl); inc l; inc hl; dec l; jr 3 */
			Z(0x21, 0x00, 0x01, 0x34, 0x7e, 0x32, 0x11, 0x7f, 0x32, 0x01, 0x40, 0x3a, 0x00, 0x80, 0x86, 0x2c,
			  0x7e, 0x77, 0x18, 0xef);
			for (unsigned i = 0; i < 200; i++) {
				unsigned k = below(20), v = below(256);

				md.clock += below(round & 1 ? 100 : 3000);
				if (k < 3)
					cpu_write8(0xa11100, (uint8_t)v, 5);
				else if (k == 3)
					cpu_write8(0xa11200, (uint8_t)(below(4) != 0), 5);
				else if (k < 10)
					cpu_write8(0xa00100 + below(8), (uint8_t)v, 5);
				else if (k < 12)
					cpu_write8(0xa04000 + below(4), (uint8_t)v, 5);
				else if (k < 14)
					cpu_write8(0xa06000, 0, 5);
				else if (k < 17)
					cpu_write8(0xc00011, (uint8_t)v, 5);
				else if (k == 17)
					sum[w] += cpu_read8(0xa11100, 5) & 1;
				else if (below(round % 20 + 1) == 0)
					sum[w] = sum[w] * 5 + cpu_read8(0xa00100 + below(8), 5), reads++;
				if (!w)
					arrive();
				most = later.n > most ? later.n : most;
			}
			vdp_to(md.clock);
			arrive();
			md.open_bus = 0;		/* as at the end of a picture: each access sets its own */
			check("nothing waits then", later.n, 0);
			check("this was all plain", md.z80_near, 0);
			n[w] = calls;
			for (unsigned i = 0; i < calls && i < CALLS; i++)	/* what it is about, not when it was done */
				call[i].clock = call[i].z80 = 0;
			if (!w) {
				memcpy(&once, &md, sizeof md);
				memcpy(first, call, sizeof first);
			}
		}
		differ[0] += memcmp(&once, &md, sizeof md) != 0 || sum[0] != sum[1];
		differ[1] += n[0] != n[1] || n[0] >= CALLS || memcmp(first, call, n[0] * sizeof *call);
	}
	for (unsigned i = 0; i < 2; i++)
		check(what[i], differ[i], 0);
	check("the list was full", most, LATER - 1);			/* when it is, it is emptied at once */
	check("and the 68000 looked at it", reads > 500, 1);

	/* once the Z80 has reached something else than program and PSG over the other bus, nothing waits: only then the
	 * 68000 could see that the Z80 is late */
	for (unsigned i = 0; i < 9; i++) {
		static const struct { uint16_t to, bank; uint8_t op, near; } place[] = {
			{ 0x8000, 0x000, 0x3a, 0 }, { 0x8000, 0x007, 0x3a, 0 }, { 0x7f11, 0x000, 0x32, 0 },
			{ 0x8000, 0x008, 0x3a, 1 }, { 0x8000, 0x000, 0x32, 1 }, { 0x8000, 0x1fc, 0x32, 1 },
			{ 0x7f08, 0x000, 0x3a, 1 }, { 0x7f00, 0x000, 0x32, 1 }, { 0x7f1c, 0x000, 0x32, 1 },
		};

		start();
		cart.plain = 0x40000;
		Z(place[i].op, (uint8_t)place[i].to, (uint8_t)(place[i].to >> 8), 0x18, 0xfb);
		md.z80_bank = place[i].bank;
		md.clock += 2000;
		arrive();
		check("near or not", md.z80_near, place[i].near);
		md.clock += 2000;
		cpu_write8(0xa11100, 1, 5);
		check("then a write waits, or does not", md_past(md.z80_clock, md.clock), place[i].near);
		check("and the list has it", later.n, !place[i].near);
	}
	group("what waits for the Z80");
}

/* the Z80 is brought up before the 68000 reads what it can change */
static void order(void)
{
	static const struct { uint32_t a; uint8_t bus, first; } place[] = {
		{ 0xa00080, 1, 1 }, { 0xa04000, 1, 1 }, { 0xa00080, 0, 0 }, { 0xa11100, 0, 0 }, { 0xa11200, 0, 0 }, { 0xa10003, 0, 0 }
	};

	for (unsigned i = 0; i < 6; i++) {
		uint32_t from;

		start();
		Z(0x18, 0xfe);
		from = md.z80_clock;
		md.clock += 2000;
		cpu_write8(0xa11100, place[i].bus, 5);
		(void)cpu_read8(place[i].a, 5);
		check("the Z80 first, if it matters", md_past(md.z80_clock, md.clock), place[i].first);
		check("else it is where it was", md.z80_clock == from, !place[i].first);
	}
	/* the picture chip before it: it has the interrupt */
	start();
	cpu_write8(0xa11100, 1, 5);
	vdp_last = 0;
	(void)cpu_read8(0xa00080, 5);
	check("the picture chip before the Z80", vdp_last, md.clock);
	/* while it stands and nothing waits it does not have to come up again */
	vdp_last = 0;
	(void)cpu_read8(0xa00081, 5);
	check("nor the picture chip for a second look", vdp_last, 0);
	/* another piece of the cartridge: until then the Z80 reads what was there */
	start();
	Z(0x18, 0xfe);
	md.clock += 2000;
	calls = 0;
	cpu_write8(0xa130f1, 1, 5);
	check("the Z80 before the cartridge changes", only().what == CART_PORT && md_past(only().z80, only().clock), 1);
	/* the PSG hears both in the right order */
	start();
	Z(0x3e, 0x9f, 0x32, 0x11, 0x7f, 0x18, 0xfe);					/* ld a,9f; ld (7f11),a */
	md.clock += 2000;
	calls = 0;
	cpu_write8(0xc00011, 0xbf, 5);
	arrive();
	check("the PSG: first the Z80", calls == 2 && call[0].v == 0x9f && call[1].v == 0xbf, 1);
	/* the Z80 writes to the picture chip, and that wants it brought up (md.h: before a DMA) */
	start();
	Z(0x32, 0x04, 0x7f, 0x18, 0xfe);
	vdp_dma = 100;
	z80_to(md.clock + 2000);
	check("z80_to() out of the Z80 itself does nothing", md.z80.pc, 3);
	vdp_dma = 0;
	/* a DMA in the middle of a line: the Z80 is behind, and does not wait too early */
	start();
	P(0x33fc, 0, 0x00c0, 0x0004);
	Z(0x3a, 0x00, 0x80, 0x34, 0x18, 0xfd);						/* ld a,(8000); inc (hl); jr */
	md.z80.hl = 0x100;
	vdp_dma = 10000;
	md.clock += 2000;
	m68k_step(&md.cpu);
	z80_to(md.clock - 5000);
	check("it was over the window before the DMA", md.zram[0x100] >= 1 && !md_past(md.z80_clock, md.bus_end), 1);
	group("who comes first");
}

static void others(void)
{
	start();
	P(0x4af9, 0x00ff, 0x0000);							/* tas FF0000.l: 20 clocks */
	md.ram[0] = 0x1234;
	{
		uint32_t before = md.clock;

		step(1);
		check("TAS does not write", md.ram[0], 0x1234);				/* 2.13 */
		check("and takes its time", md.clock - before, 22 * 7);			/* PRM: 10 more than TST */
	}
	start();
	P(0x4e70);									/* reset */
	step(1);
	check("RESET reaches nobody: head", calls | !md.z80_reset, 0);
	start();
	md.cpu.halted = 1;
	md_frame();
	check("a halted 68000 does not stop time", md.vdp.line, 224);			/* head */
	group("other instructions");
}

static void power(void)
{
	unsigned what = 0;

	memset(&md, 0xa5, sizeof(md));
	start();								/* power on without the calls */
	memset(&md, 0xa5, sizeof(md));
	calls = 0;
	md_power();
	for (unsigned i = 0; i < calls; i++)
		what |= 1u << call[i].what;
	check("all parts are switched on", what, 1u << CART_POWER | 1u << VDP_POWER | 1u << SOUND_POWER);
	check("the 68000: 11.1", (uint32_t)md.cpu.pc << 16 | md.cpu.sr, 0x2002700);
	check("its stack", md.cpu.a[7], 0xfffe00);
	check("the Z80 in reset, the bus not taken: 4.6", md.z80_reset << 1 | md.z80_bus, 2);
	check("the Z80 itself", (uint32_t)md.z80.sp << 16 | md.z80.pc, 0xffff0000);
	what = 0;
	for (unsigned i = 0; i < 0x8000; i++)
		what |= md.ram[i] | md.vram[i] | md.zram[i & 0x1fff];
	check("the memories are 0: 11.9", what | md.z80_bank, 0);
	check("not the battery memory", md.sram[0] << 8 | md.sram[SRAM_MOST - 1], 0xa5a5);

	start();
	Z(0x18, 0xfe);
	md_frame();
	md.ram[5] = 0x1234;
	md.vram[5] = 0x2345;
	md.zram[5] = 0x34;
	md.z80_bank = 0x56;
	md.vdp.reg[1] = 0x74;
	md.cpu.d[3] = 0x12345678;
	cpu_write8(0xa10009, 0x40, 5);
	md.z80_bus = 1;
	md.cpu.halted = 1;
	calls = 0;
	what = md.clock;
	md_reset();
	check("the button: the FM chip, not picture chip and PSG: 11.8", only().what == FM_POWER, 1);
	check("the 68000", (uint32_t)md.cpu.pc << 16 | md.cpu.sr, 0x2002700);
	check("its registers stay: 11.1", md.cpu.d[3], 0x12345678);
	check("the Z80 in reset, the bus given back", md.z80_reset << 1 | md.z80_bus, 2);
	check("its program counter", md.z80.pc, 0);
	check("the memories stay: 11.5", md.ram[5] == 0x1234 && md.vram[5] == 0x2345 && md.zram[5] == 0x34, 1);
	check("the picture chip stays: 11.4", md.vdp.reg[1], 0x74);
	check("the ports stay: 6.20", md.pad[0].control, 0x40);
	check("the bank register: head", md.z80_bank, 0x56);
	check("time goes on", md.clock - what, 40 * 7);
	calls = 0;
	cart.machine = GAME_GEAR;
	md_power();
	md_reset();
	md_frame();
	check("the small machines", calls == 3 && call[0].a == 1 && call[1].a == 2 && call[2].a == 3, 1);
	group("power on and the button");
}

/* ---- the controllers ---- */

static uint8_t th(unsigned v)			/* writes TH and reads port 1 at once */
{
	cpu_write8(0xa10003, (uint8_t)(v ? 0x40 : 0), 5);
	return cpu_read8(0xa10003, 5);
}

static void pads(void)
{
	static const uint16_t both[] = { PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_B, PAD_C, PAD_A, PAD_START };
	/* the table of 6.6: what each button alone gives with TH = 1 and TH = 0 */
	static const uint8_t high[] = { 0x7e, 0x7d, 0x7b, 0x77, 0x6f, 0x5f, 0x7f, 0x7f };
	static const uint8_t low[] = { 0x32, 0x31, 0x33, 0x33, 0x33, 0x33, 0x23, 0x13 };

	/* 5.2 */
	for (unsigned i = 0; i < 4; i++) {
		static const uint8_t want[4] = { 0x20, 0xa0, 0x60, 0xe0 };

		start();
		cart.overseas = i & 1;
		cart.pal = i >> 1;
		check("the version", cpu_read8(0xa10001, 5), want[i]);
	}
	check("on both halves, and again from A10020 on: 2.9",
	      (uint32_t)cpu_read(0xa10020, 5) << 16 | cpu_read(0xa100e0, 5), 0xe0e0e0e0);
	md.cpu.next[1] = 0x1357;
	check("up to A100FF", cpu_read(0xa10100, 5), 0x1357);
	cpu_write8(0xa10001, 0, 5);
	check("it cannot be written", cpu_read8(0xa10001, 5), 0xe0);

	start();
	check("data and control at the start: head", cpu_read8(0xa10009, 5) << 8 | md.pad[0].data, 0);
	check("nothing pressed, TH an input: 6.13", cpu_read8(0xa10003, 5), 0x7f);
	cpu_write8(0xa10009, 0x40, 5);
	check("the control register", cpu_read8(0xa10009, 5), 0x40);
	check("of port 1 only", cpu_read8(0xa1000b, 5) << 8 | cpu_read8(0xa1000d, 5), 0);
	for (unsigned i = 0; i < 8; i++) {
		md.pressed[0] = both[i];
		check("a button, TH = 1", th(1), high[i]);
		check("a button, TH = 0", th(0), low[i]);
	}
	md.pressed[0] = 0;
	md.pressed[1] = PAD_UP | PAD_START;
	cpu_write(0xa1000a, 0x0040, 3, 5);				/* 6.1: a word counts by its lower byte */
	check("the second pad, TH = 0", cpu_read8(0xa10005, 5), 0x12);
	cpu_write8(0xa10005, 0x40, 5);
	check("the second pad, TH = 1", cpu_read8(0xa10005, 5), 0x7e);
	check("the first one does not notice", th(1), 0x7f);
	cpu_write8(0xa1000d, 0x40, 5);
	cpu_write8(0xa10007, 0, 5);
	check("port 3 is empty: 6.4", cpu_read8(0xa10007, 5), 0x3f);
	cpu_write8(0xa10002, 0, 5);						/* only the lower byte of a word */
	check("an even byte is not written", cpu_read8(0xa10003, 5), 0x7f);
	/* 6.8 */
	md.pressed[0] = PAD_UP | PAD_DOWN | PAD_LEFT;
	check("up and down together: neither", th(1), 0x7b);
	md.pressed[0] = PAD_LEFT | PAD_RIGHT | PAD_DOWN;
	check("left and right, too", th(1), 0x7d);
	/* 6.12 */
	md.pressed[0] = 0;
	cpu_write8(0xa10009, 0x43, 5);
	cpu_write8(0xa10003, 0xc1, 5);
	check("outputs read back, and bit 7", cpu_read8(0xa10003, 5), 0xfd);
	cpu_write8(0xa10009, 0, 5);
	check("inputs do not", cpu_read8(0xa10003, 5), 0xff);
	cpu_write8(0xa10003, 0, 5);
	md.pressed[0] = PAD_C;
	check("an input TH is 1 whatever was written: 6.13", cpu_read8(0xa10003, 5), 0x5f);

	/* the serial registers: section 6 */
	start();
	check("send at the start: head",
	      cpu_read8(0xa1000f, 5) << 16 | cpu_read8(0xa10015, 5) << 8 | cpu_read8(0xa1001b, 5), 0xffffff);
	for (unsigned i = 0; i < 3; i++) {
		cpu_write8(0xa1000f + 6 * i, (uint8_t)(0x11 + i), 5);
		cpu_write8(0xa10011 + 6 * i, 0x99, 5);
		cpu_write8(0xa10013 + 6 * i, (uint8_t)(0x4f + 0x40 * i), 5);
	}
	for (unsigned i = 0; i < 3; i++) {
		check("send", cpu_read8(0xa1000f + 6 * i, 5), 0x11 + i);
		check("receive: nothing", cpu_read8(0xa10011 + 6 * i, 5), 0);
		check("serial control: no error, nothing there, all sent",
		      cpu_read8(0xa10013 + 6 * i, 5), 0x48 + 0x40 * i);
		check("the other registers stay", cpu_read8(0xa10009 + 2 * i, 5) | md.pad[i].data, 0);
	}
	group("ports and three buttons");
}

static void six(void)
{
	/* 6.9: A, right, X, Mode are down.  Steps 1 to 8 of the table, then step 1 again (6.17) */
	static const uint8_t want[] = { 0x77, 0x23, 0x77, 0x23, 0x77, 0x20, 0x73, 0x2f, 0x77, 0x23 };
	const uint32_t rest_time = 53693175 / 1000 * 3 / 2;			/* head: 1.5 ms */

	start();
	cart.six_buttons = 1;
	cpu_write8(0xa10009, 0x40, 5);
	cpu_write8(0xa10003, 0x40, 5);
	md.clock += MCLK_NTSC / 60;
	md.pressed[0] = PAD_A | PAD_RIGHT | PAD_X | PAD_MODE;
	for (unsigned i = 0; i < 10; i++)
		check("a step of the pad", th(!(i & 1)), want[i]);
	/* bits 3-0 of step 7 one by one: mode X Y Z */
	for (unsigned i = 0; i < 4; i++) {
		static const uint16_t button[4] = { PAD_Z, PAD_Y, PAD_X, PAD_MODE };

		md.clock += MCLK_NTSC / 60;
		md.pressed[0] = button[i] | PAD_B;
		for (unsigned k = 1; k < 7; k++)
			(void)th(!(k & 1));
		check("step 7", th(1), 0x6f & ~(1u << i));
	}
	/* a read does not count, the same value again neither */
	md.clock += MCLK_NTSC / 60;
	md.pressed[0] = 0;
	(void)th(1);
	for (unsigned i = 0; i < 10; i++)
		(void)th(0);
	check("only changes count", th(0), 0x33);
	/* the time out: 6.14 */
	(void)th(1);
	(void)th(0);
	(void)th(1);
	check("step 6 of a pad with six", th(0), 0x30);
	md.clock += rest_time - 28 * 3;
	check("still there a little before 1.5 ms", cpu_read8(0xa10003, 5), 0x30);
	md.clock += 28 * 4;
	check("then it is step 2: 6.16", cpu_read8(0xa10003, 5), 0x33);
	(void)th(1);
	check("and goes on from there", th(0), 0x33);
	(void)th(1);
	check("to step 6", th(0), 0x30);
	(void)th(1);
	md.clock += rest_time + 28;
	check("with TH = 1 it is step 1", th(1), 0x7f);
	(void)th(0);
	(void)th(1);
	check("and step 4", th(0), 0x33);
	/* every change begins the time again */
	(void)th(1);
	md.clock += MCLK_NTSC / 60;
	for (unsigned i = 0; i < 4; i++) {
		md.clock += rest_time * 2 / 3;
		(void)th(i & 1);
	}
	md.clock += rest_time * 2 / 3;
	check("slowly, but in time", th(0), 0x30);
	/* TH also changes when it becomes an output or an input */
	md.clock += MCLK_NTSC / 60;
	cpu_write8(0xa10003, 0, 5);
	cpu_write8(0xa10009, 0, 5);
	md.clock += MCLK_NTSC / 60;
	for (unsigned i = 0; i < 2; i++) {
		cpu_write8(0xa10009, 0x40, 5);
		cpu_write8(0xa10009, 0, 5);
	}
	cpu_write8(0xa10009, 0x40, 5);
	check("by the control register", cpu_read8(0xa10003, 5), 0x30);
	/* a pad with three buttons has none of it */
	cart.six_buttons = 0;
	check("three buttons, the third time", cpu_read8(0xa10003, 5), 0x33);
	md.pressed[0] = PAD_X | PAD_MODE;
	check("and no X", th(1), 0x7f);
	/* very long without a look at the pad: the clock runs over */
	cart.six_buttons = 1;
	md.pressed[0] = 0;
	md.clock += MCLK_NTSC / 60;
	(void)th(1);
	for (unsigned i = 1; i < 6; i++)
		(void)th(!(i & 1));
	check("step 6 again", cpu_read8(0xa10003, 5), 0x30);
	for (unsigned i = 0; i < 64; i++) {		/* 80 seconds, until the clock is where it was */
		pads_frame();
		md.clock += 1u << 26;
	}
	check("long ago is not a moment ago", cpu_read8(0xa10003, 5), 0x33);
	group("six buttons");
}

/* ---- states ---- */

static void fits(void)
{
	static uint8_t raw[sizeof(md_t) + 1];

	start();
	md_frame();
	check("a good one", md_fits(&md), 1);
	memcpy(raw + 1, &md, offsetof(md_t, sram));
	memset(raw + 1 + offsetof(md_t, sram), 0xff, SRAM_MOST);
	check("at an odd address, without battery memory", md_fits(raw + 1), 1);
#define BAD(field, v) do { __typeof__(md.field) old = md.field; md.field = v; check(#field " = " #v, md_fits(&md), 0); \
		md.field = old; } while (0)
	BAD(z80_bank, 0x200);
	BAD(vdp.line, 313);
	BAD(vdp.lines, 241);
	BAD(vdp.fifo_at, 4);
	BAD(vdp.fifo_n, 5);
	BAD(psg.chosen, 8);
	BAD(psg.volume[0], 16);
	BAD(psg.volume[1], 16);
	BAD(psg.volume[2], 16);
	BAD(psg.volume[3], 16);
	BAD(psg.now, -1);
	BAD(psg.now, 0x10000);
	BAD(psg.steady, -0x20000000);
	BAD(psg.steady, 0x20000000);
	BAD(fm.channel[0].pitch, 0x4000);
	BAD(fm.channel[5].pitch, 0x4000);
	BAD(fm.channel[0].op[3].state, FM_RELEASE + 1);
	BAD(fm.channel[5].op[0].state, FM_RELEASE + 1);
	BAD(fm.channel[5].op[3].level, 0x400);
	BAD(fm.pitch3[0], 0x4000);
	BAD(fm.pitch3[1], 0x4000);
	BAD(fm.pitch3[2], 0x4000);
	BAD(fm.lfo_step, 128);
	BAD(fm.address, 0x200);
	BAD(fm.a, 0x400);
	BAD(fm.b, 0x100);
	BAD(z80_clock, md.clock - 0x40000000);
	BAD(bus_end, md.clock + 0x40000000);
	BAD(sound_clock, md.clock + 0x40000000);
	BAD(psg_clock, md.sound_clock - 1);
	BAD(psg_clock, md.sound_clock + MCLK_PSG);
	BAD(vdp.line_at, md.clock - 0x40000000);
	check("a good one again", md_fits(&md), 1);
	md.sound_clock = md.psg_clock = md.clock;
	md.z80_clock = md.clock + 0x40000000;
	cart.machine = MASTER_SYSTEM;			/* it has no second processor, and its clock stands at 0 */
	check("the clock of the Z80 beside a 68000 does not matter there", md_fits(&md), 1);
	calls = 0;
	md_loaded();
	check("the small picture chip is told of a state", only().what == LOADED4, 1);
	cart.machine = GENESIS;
	calls = 0;
	md_loaded();
	check("the large one, too", only().what == LOADED, 1);
	group("states");
}

int main(void)
{
	check("slices, as it comes: md.h", md_fine, 0);
	memory();
	open_bus();
	picture();
	side();
	lines();
	loading();
	z80_side();
	interrupts();
	levels();
	time();
	stolen();
	waiting();
	order();
	others();
	power();
	pads();
	six();
	fits();
	printf("%u checks, %u wrong\n", checks, wrong);
	return wrong != 0;
}
