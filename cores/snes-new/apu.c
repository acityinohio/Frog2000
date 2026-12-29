/* SPDX-License-Identifier: MIT
 *
 * apu.c: the sound side but for the DSP: the SPC700's memory, ports and timers, its start-up program, and
 * how it keeps pace with the 65816.
 *
 * Sources: Fullsnes: "SNES APU Memory and I/O Map", "SPC700 I/O Ports", "Main CPU Communication Port" (what
 * the start-up program does and which addresses in it games jump to), "Low Level Timings".
 * No source of an emulator was read for it.
 *
 * The sound side runs only when the 65816 looks at it or writes to it, and once in each line; then it
 * catches up.  That can end in the middle of an instruction.  It is then begun again from the start later:
 * the cycles that are already over get back what they read, and write nothing.  So no state is needed inside
 * an instruction, and both sides see each other's ports at the right cycle.
 */
#include <setjmp.h>
#include <string.h>
#include "snes.h"

int16_t snes_sound[SOUND_MOST][2];
unsigned snes_sounds;

static jmp_buf enough;
static uint32_t until;			/* sn.apu.clock may go so far */
static unsigned cycle;			/* of the instruction */

static uint8_t bus(int kind, uint16_t a, uint8_t v);
enum { IDLE, READ, WRITE };
#define SPC_R(a) bus(READ, a, 0)
#define SPC_W(a, v) bus(WRITE, a, v)
#define SPC_IDLE() bus(IDLE, 0, 0)
#include "spc.h"

/* The 64 bytes inside the SPC700 are not ours to give.  This program of our own does the same: it clears
 * the first page, says AA BB, waits for CC and then takes blocks (2141 not 0) or jumps to an address
 * (2141 is 0).  Games also jump to FFC0 (all again) and to FFC9 (from AA BB on), so those two stay. */
static const uint8_t start[64] = {
	/* FFC0 */ 0xe8, 0x00,		/*         mov  a,#0 */
	/* FFC2 */ 0xcd, 0xef,		/*         mov  x,#$ef */
	/* FFC4 */ 0xbd,		/*         mov  sp,x */
	/* FFC5 */ 0xc6,		/* clear:  mov  (x),a */
	/* FFC6 */ 0x1d,		/*         dec  x */
	/* FFC7 */ 0xd0, 0xfc,		/*         bne  clear */
	/* FFC9 */ 0xe8, 0xaa,		/*         mov  a,#$aa */
	/* FFCB */ 0x8d, 0xbb,		/*         mov  y,#$bb */
	/* FFCD */ 0xda, 0xf4,		/*         movw $f4,ya */
	/* FFCF */ 0x78, 0xcc, 0xf4,	/* call:   cmp  $f4,#$cc */
	/* FFD2 */ 0xd0, 0xfb,		/*         bne  call */
	/* FFD4 */ 0xba, 0xf6,		/* order:  movw ya,$f6		the address */
	/* FFD6 */ 0xda, 0x00,		/*         movw $00,ya */
	/* FFD8 */ 0xe4, 0xf4,		/*         mov  a,$f4 */
	/* FFDA */ 0xf8, 0xf5,		/*         mov  x,$f5		a block, or a jump? */
	/* FFDC */ 0xc4, 0xf4,		/*         mov  $f4,a		"understood" */
	/* FFDE */ 0xf0, 0x19,		/*         beq  go */
	/* FFE0 */ 0xeb, 0xf4,		/* first:  mov  y,$f4		byte 0 comes when it says 0 */
	/* FFE2 */ 0xd0, 0xfc,		/*         bne  first */
	/* FFE4 */ 0x7e, 0xf4,		/* next:   cmp  y,$f4 */
	/* FFE6 */ 0xd0, 0x0d,		/*         bne  other */
	/* FFE8 */ 0xe4, 0xf5,		/*         mov  a,$f5 */
	/* FFEA */ 0xcb, 0xf4,		/*         mov  $f4,y */
	/* FFEC */ 0xd7, 0x00,		/*         mov  [$00]+y,a */
	/* FFEE */ 0xfc,		/*         inc  y */
	/* FFEF */ 0xd0, 0xf3,		/*         bne  next */
	/* FFF1 */ 0xab, 0x01,		/*         inc  $01 */
	/* FFF3 */ 0x2f, 0xef,		/*         bra  next */
	/* FFF5 */ 0x10, 0xed,		/* other:  bpl  next		still the byte before */
	/* FFF7 */ 0x2f, 0xdb,		/*         bra  order		a number further ahead: the next order */
	/* FFF9 */ 0x7d,		/* go:     mov  a,x */
	/* FFFA */ 0xfd,		/*         mov  y,a */
	/* FFFB */ 0x1f, 0x00, 0x00,	/*         jmp  [$0000+x] */
	/* FFFE */ 0xc0, 0xff		/* where it begins after a reset */
};

static uint8_t port_read(unsigned r)
{
	uint8_t v = 0;

	switch (r) {
	case 0x2: return sn.apu.dsp_at;
	case 0x3: return dsp_read(sn.apu.dsp_at & 0x7f);
	case 0x4: case 0x5: case 0x6: case 0x7: return sn.apu.in[r - 4];
	case 0x8: case 0x9: return sn.apu.aux[r - 8];
	case 0xd: case 0xe: case 0xf:
		v = sn.apu.timer[r - 0xd];
		sn.apu.timer[r - 0xd] = 0;
		return v;
	}
	return v;			/* the others can only be written */
}
static void port_write(unsigned r, uint8_t v)
{
	switch (r) {
	case 0x1:
		for (int i = 0; i < 3; i++)
			if (v & ~sn.apu.control & 1 << i)
				sn.apu.count[i] = sn.apu.timer[i] = 0;
		if (v & 0x10)
			sn.apu.in[0] = sn.apu.in[1] = 0;
		if (v & 0x20)
			sn.apu.in[2] = sn.apu.in[3] = 0;
		sn.apu.control = v;
		break;
	case 0x2: sn.apu.dsp_at = v; break;
	case 0x3:
		if (sn.apu.dsp_at < 0x80)
			dsp_write(sn.apu.dsp_at, v);
		break;
	case 0x4: case 0x5: case 0x6: case 0x7: sn.apu.out[r - 4] = v; break;
	case 0x8: case 0x9: sn.apu.aux[r - 8] = v; break;
	case 0xa: case 0xb: case 0xc: sn.apu.div[r - 0xa] = v; break;
	}
}

/* how many cycles have passed for the SPC700 since the last time */
static uint32_t passed(void)
{
	/* 1,024,000 cycles a second beside 21,477,270 clocks (PAL: 21,281,370) */
	uint32_t clocks = cart.pal ? 2128137 : 2147727, d = sn.clock - sn.apu.seen, t, n;

	sn.apu.seen = sn.clock;
	if (d < 41000) {		/* the usual case, without a division of 64 bits */
		t = d * 102400 + sn.apu.rest;
		n = t / clocks;
		sn.apu.rest = t - n * clocks;
	} else {
		uint64_t l = (uint64_t)d * 102400 + sn.apu.rest;

		n = (uint32_t)(l / clocks);
		sn.apu.rest = (uint32_t)(l % clocks);
	}
	return n;
}

#ifndef FAST_SOUND			/* sound.c has another way to do the same */
/* 64,000 times a second, timer 2; 8,000 times, the other two */
static void timer(int i)
{
	if (!(sn.apu.control & 1 << i))
		return;
	if (++sn.apu.count[i] == sn.apu.div[i]) {	/* 0 stands for 256 */
		sn.apu.count[i] = 0;
		sn.apu.timer[i] = (sn.apu.timer[i] + 1) & 15;
	}
}

/* one cycle of the SPC700 */
static uint8_t bus(int kind, uint16_t a, uint8_t v)
{
	uint8_t got = 0;

	if (cycle < sn.apu.cycle)			/* over since the last time */
		return sn.apu.got[cycle++];
	if (sn.apu.clock == until)
		longjmp(enough, 1);
	dsp_cycle();
	if ((sn.apu.clock & 15) == 1) {
		timer(2);
		if ((sn.apu.clock & 127) == 1) {
			timer(0);
			timer(1);
		}
	}
	sn.apu.clock++;
	if (kind == READ) {
		if (a >= 0xffc0 && sn.apu.control & 0x80)
			got = start[a - 0xffc0];
		else if (a >= 0xf0 && a < 0x100)
			got = port_read(a & 15);
		else
			got = sn.apu.ram[a];
	} else if (kind == WRITE) {
		sn.apu.ram[a] = v;			/* also under the ports and the start-up program */
		if (a >= 0xf0 && a < 0x100)
			port_write(a & 15, v);
	}
	sn.apu.got[sn.apu.cycle++] = got;
	cycle++;
	return got;
}

static void run_to(uint32_t clock)
{
	until = clock;
	if (setjmp(enough))
		return;
	for (;;) {
		spc_t c = sn.apu.cpu;

		cycle = 0;
		spc_step(&c);
		sn.apu.cpu = c;
		sn.apu.cycle = 0;
	}
}
void apu_run(void) { run_to(sn.apu.clock + passed()); }
void apu_finish(void)
{
	memset(sn.apu.got + sn.apu.cycle, 0, sizeof(sn.apu.got) - sn.apu.cycle);	/* what is over leaves no trace */
}
uint8_t apu_read(unsigned port)
{
	apu_run();
	return sn.apu.out[port];
}
void apu_write(unsigned port, uint8_t v)
{
	apu_run();
	sn.apu.in[port] = v;
}
#endif

void apu_power(void)
{
	memset(&sn.apu, 0, sizeof(sn.apu));
	for (unsigned i = 0; i < sizeof(sn.apu.ram); i++)
		sn.apu.ram[i] = i & 32 ? 0xff : 0;	/* what most consoles have in it */
	sn.apu.control = 0x80;
	sn.apu.dsp_at = 0xff;
	sn.apu.aux[0] = sn.apu.aux[1] = 0xff;
	sn.apu.div[0] = sn.apu.div[1] = sn.apu.div[2] = 0xff;
	sn.apu.cpu.pc = 0xffc0;
	sn.apu.cpu.p = 2;
	sn.apu.seen = sn.clock;
	dsp_power();
	apu_new();
	snes_sounds = 0;
}
