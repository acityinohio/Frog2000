/* SPDX-License-Identifier: MIT
 *
 * test/both.c [CASES [SEED]]: the fast sound side (sound.c) beside the simple one (apu.c, dsp.c), on programs, samples and
 * settings made up at random: what the 65816 reads at the ports, every sample, and after each picture all memory and
 * registers must be the same.  test/both.sh builds it: this file twice, with SIMPLE for the simple one.
 */
#ifdef SIMPLE
#define sn simple
#define snes_sound simple_sound
#define snes_sounds simple_sounds
#define apu_read simple_read
#define apu_write simple_write
#define apu_power simple_power
#define apu_run simple_run
#define apu_finish simple_finish
#define dsp_power simple_dsp_power
#define dsp_cycle simple_dsp_cycle
#define dsp_read simple_dsp_read
#define dsp_write simple_dsp_write
#include "../dsp.c"
#include "../apu.c"
snes_t simple;
#else
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
static unsigned unmarked;			/* the chip has read something that is not marked: a write there would be noticed too late */
#define CHIP_READS(A, WHAT) (unmarked |= !(place[(A) >> 4 & 4095] & (WHAT)))
#include "../sound.c"

snes_t sn;
cart_t cart;
extern snes_t simple;
extern int16_t simple_sound[SOUND_MOST][2];
extern unsigned simple_sounds;
uint8_t simple_read(unsigned port);
void simple_write(unsigned port, uint8_t v);
void simple_power(void);
void simple_run(void);
void simple_finish(void);

static uint32_t over;				/* when the picture will be */
uint32_t snes_left(void)			/* or less, so that the fast side often may not go far */
{
	uint32_t left = over - sn.clock > 0x7fffffff ? 0 : over - sn.clock, x = sn.clock * 2654435761u;

	return x >> 31 ? left : left < (x >> 16 & 511) ? left : x >> 16 & 511;
}

static uint32_t seed;
static unsigned any(unsigned n)			/* 0 to n - 1 */
{
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return (unsigned)((uint64_t)seed * n >> 32);
}
static int one_in(unsigned n) { return !any(n); }

/* ---------------------------------------------------------------- a sound side made up at random */

static unsigned pc;			/* where the program is written */
static unsigned area[8];		/* addresses that are used often */
static uint8_t *ram;
static int quiet_echo;			/* nobody hears it */
static int over_table, sweep, tables;
static int close_by;				/* the echo writes where the samples are, and these change while they play */
static int pointing;				/* what comes through the ports is a pointer */
static int asking;				/* programs ask again and again whether a voice is silent, or over */
static unsigned block_of[6], blocks[6];		/* where each sample begins, and how many blocks it has */

static void put(unsigned v) { ram[pc++ & 0xffff] = (uint8_t)v; }
static void put_place(void)		/* two bytes: an address */
{
	unsigned a = one_in(6) ? any(65536) : area[any(8)] + any(24);

	if (one_in(8))
		a = 0xf0 + any(16);
	put(a);
	put(a >> 8);
}
static unsigned zero_page(void) { return one_in(4) ? 0xf0 + any(16) : one_in(3) ? any(256) : 0x20 + any(8); }
static int length(unsigned op)		/* bytes of an instruction */
{
	switch (op) {
	case 0x5f: case 0x3f: case 0x1f: case 0x0e: case 0x4e: case 0x8f: case 0xfa: case 0x2e: case 0xde: case 0x6e:
	case 0x1e: case 0x5e: case 0xe9: case 0xc9: case 0xec: case 0xcc: return 3;
	case 0x4f: case 0x2f: case 0xfe: case 0x3e: case 0x7e: case 0xad: case 0xcd: case 0x8d: case 0xf8: case 0xd8: case 0xf9:
	case 0xd9: case 0xeb: case 0xcb: case 0xfb: case 0xdb: return 2;
	}
	switch (op & 0x1f) {
	case 0x02: case 0x12: case 0x04: case 0x07: case 0x08: case 0x0b: case 0x10: case 0x14: case 0x17: case 0x1a: case 0x1b: return 2;
	case 0x03: case 0x13: case 0x05: case 0x09: case 0x0a: case 0x0c: case 0x15: case 0x16: case 0x18: return 3;
	}
	return 1;
}
static void set_dsp(unsigned reg, unsigned v)
{
	put(0x8f);
	put(v);
	put(0xf3);
	(void)reg;
}
static unsigned dsp_value(unsigned reg)
{
	switch (reg & 15) {
	case 0x2: return one_in(4) ? 0 : any(256);		/* round pitches: so a voice comes to a block exactly */
	case 0x4: return any(6);
	case 0x3: return any(one_in(4) ? 256 : 24);
	case 0xc:
		if (reg == FLG)
			return ((one_in(12) ? any(256) : any(32)) & ~0x20u) | (one_in(4) ? 0x20 : 0);
		if (reg == EVOLL || reg == EVOLL + 16)
			return quiet_echo ? 0 : any(256);
		if (reg == KOFF)
			return one_in(2) ? 0 : any(256) & any(256);
		break;
	case 0xd:
		if (reg == EDL)
			return one_in(8) ? any(16) : any(2);
		if (reg == ESA)
			return one_in(4) ? any(256) : area[any(8)] >> 8;
		if (reg == EFB)
			return one_in(3) ? 0 : any(256);
		if (reg == DIR)
			return area[0] >> 8;
		if (reg == EON && one_in(4))
			return 0;
		if (reg == PMON || reg == NON)
			return one_in(2) ? 0 : any(256) & any(256);
		break;
	}
	return any(256);
}
static void piece(unsigned begin)	/* some instructions */
{
	unsigned at = pc, op, n, r, q;

	switch (sweep ? 13 : close_by && !one_in(4) ? 24 : asking && !one_in(3) ? 25 : tables && one_in(2) ? 23 : pointing && one_in(2) ? 20 : any(24)) {
	case 0:					/* waits for a timer */
		n = 0xfd + any(3);
		if (one_in(2)) {
			put(0xeb); put(n); put(0xf0); put(0xfc);
		} else {
			put(0xe4); put(n);
			for (r = any(3); r; r--)
				put(r == 2 ? 0xed : 0);		/* the carry is another one each time */
			put(0xf0); put(at - pc - 1);
		}
		break;
	case 1:					/* waits for a port to change */
		if (one_in(3)) {			/* or takes two ports at once, again and again */
			put(0xba); put(0xf4 + any(3));
			put(0xda); put(0x20 + 2 * any(4));
			put(0xfe); put(0xfa);
			break;
		}
		put(0xe4); put(0xf4 + any(4));
		put(0x64); put(one_in(2) ? 0xf4 + any(4) : 0x20 + any(8));
		put(0xf0); put(at - pc - 1);
		break;
	case 2:					/* a timer or a port, and a call each time */
		put(0x3f); put(area[7]); put(area[7] >> 8);
		put(0xe4); put(0xf4 + any(12));
		put(0xf0); put(at - pc - 1);
		break;
	case 3: case 4:				/* the sound chip */
		for (n = 1 + any(4); n; n--) {
			r = one_in(3) ? 0x0c + any(8) * 16 + any(2) : any(8) * 16 + any(8);
			if (one_in(4))
				r = one_in(2) ? KON : EDL - 0x10 * any(6);
			else if (one_in(10))
				r = any(8) * 16 + FIR;
			put(0x8f); put(r); put(0xf2);
			set_dsp(r, dsp_value(r));
		}
		break;
	case 5:					/* asks it */
		put(0x8f); put(any(8) * 16 + 8 + any(2)); put(0xf2);
		if (one_in(3)) {
			put(0x8f); put(ENDX); put(0xf2);
		}
		if (one_in(3))				/* and writes there: the chip takes it back in the next sample */
			set_dsp(ENVX, any(2) * 255);
		put(0xe4); put(0xf3); put(0xc4); put(0x20 + any(8));
		break;
	case 6:					/* a loop that counts */
		put(0x8d); put(1 + any(40));
		put(0xf6); put_place();
		put(0xd6); put_place();
		if (one_in(2)) {
			put(0xfe); put(0xf8);
		} else {
			put(0xdc); put(0xd0); put(0xf7);
		}
		break;
	case 7:					/* timers */
		put(0x8f); put(one_in(3) ? any(256) : 1 + any(12)); put(0xfa + any(3));
		put(0x8f); put(any(8) | (one_in(8) ? any(4) << 4 : 0) | (one_in(20) ? 0x80 : 0)); put(0xf1);
		break;
	case 16:				/* calls and jumps by a table */
		switch (any(3)) {
		case 0: put(any(16) << 4 | 1); break;
		case 1: put(0x4f); put(0x80 + 8 * any(4)); break;
		default:
			n = any(4);
			put(0xcd); put(n);
			n = pc + 3 - n;
			put(0x1f); put(n); put(n >> 8);
			n = pc + 2;
			put(n); put(n >> 8);
		}
		break;
	case 17:				/* the echo begins to write at another place, which is read */
		n = area[any(8)] >> 8;
		put(0x8f); put(FLG); put(0xf2);
		set_dsp(FLG, 0x20);
		put(0x8f); put(ESA); put(0xf2);
		set_dsp(ESA, n);
		put(0xcd); put(1 + any(60));		/* wait */
		put(0x1d); put(0xd0); put(0xfd);
		put(0x8f); put(FLG); put(0xf2);
		set_dsp(FLG, any(32));
		put(0xcd); put(1 + any(60));
		put(0xe5); put(any(4)); put(n);		/* the same place again and again */
		put(0xc4); put(0x20 + any(8));
		put(0x1d); put(0xd0); put(0xf8);
		break;
	case 18:				/* a voice gets another sample, or a sample begins somewhere else now, and something writes there */
		n = any(6);
		r = (area[0] & 0xff00) + n * 4 + (one_in(3) ? 3 : 1);
		q = any(8);
		if (!one_in(3)) {
			put(0x8f); put(q * 16 + SRCN); put(0xf2);
			set_dsp(SRCN, n);
		}
		n = one_in(2) ? area[any(8)] >> 8 : ram[r & 0xffff];
		put(0xe8); put(n);
		put(0xc5); put(r); put(r >> 8);
		if (!one_in(4)) {
			put(0x8f); put(KON); put(0xf2);
			set_dsp(KON, any(256) | 1u << q);
		}
		put(0xcd); put(1 + any(255));
		put(0x7d);
		put(0xd5); put(any(256)); put(n);
		put(0x1d); put(0xd0); put(0xf9);
		break;
	case 22:				/* a voice gets a sample only for a moment, then it plays faster, and something writes there */
		n = any(6);
		q = any(8);
		put(0x8f); put(q * 16 + PITCHH); put(0xf2);
		set_dsp(PITCHH, one_in(2) ? 0 : any(8));
		if (!one_in(4)) {			/* all marks are made anew after this */
			put(0x8f); put(EDL); put(0xf2);
			set_dsp(EDL, any(16));
		}
		put(0x8f); put(q * 16 + SRCN); put(0xf2);
		set_dsp(SRCN, n);
		if (!one_in(4)) {
			put(0x8f); put(KON); put(0xf2);
			set_dsp(KON, 1u << q);
		}
		put(0xcd); put(1 + any(80));
		put(0x1d); put(0xd0); put(0xfd);
		put(0x8f); put(q * 16 + SRCN); put(0xf2);
		set_dsp(SRCN, any(6));
		r = one_in(4) ? PMON : q * 16 + PITCHH;
		put(0x8f); put(r); put(0xf2);
		set_dsp(r, r == PMON ? 255 : any(64));
		for (r = any(3); r; r--) {
			put(0xcd); put(1 + any(255));
			put(0x1d); put(0xd0); put(0xfd);
		}
		r = (area[0] & 0xff00) + n * 4 + (one_in(4) ? 2 : 0);
		r = ram[r & 0xffff] + ram[(r + 1) & 0xffff] * 256u + any(256);
		put(0xcd); put(0);
		put(0xd5); put(r); put(r >> 8);
		put(0x3d); put(0xd0); put(0xfa);
		break;
	case 23:				/* a note begins, then its sample begins somewhere else, and something writes over the old one */
		q = any(8);
		if (one_in(3)) {			/* or it is slow; then its first block becomes the last one, and it is played faster */
			op = any(2);			/* and perhaps that comes too late: it is in the next one already */
			for (r = n = any(6 - 5 * op); r < 6; r++)
				if (blocks[r] > blocks[n])
					n = r;
			put(0x8f); put(q * 16 + SRCN); put(0xf2);
			set_dsp(SRCN, n);
			put(0x8f); put(q * 16 + PITCHH); put(0xf2);
			set_dsp(PITCHH, op ? 12 + any(12) : any(2));
			put(0x8f); put(KON); put(0xf2);
			set_dsp(KON, 1u << q);
			put(0x8d); put(op ? 110 + any(80) : 40 + any(60));
			put(0xfe); put(0xfe);
			put(0xe8); put(ram[block_of[n] & 0xffff] | 1);
			put(0xc5); put(block_of[n]); put(block_of[n] >> 8);
			put(0x8f); put(q * 16 + PITCHH); put(0xf2);
			set_dsp(PITCHH, (op ? 40 : 16) + any(24));
			if (op) {
				put(0xcd); put(any(256));
				put(0x1d); put(0xd0); put(0xfd);
			}
			break;
		}
		n = (area[0] & 0xff00) + any(6) * 4 + 1;
		r = ram[n & 0xffff];
		put(0x8f); put(q * 16 + SRCN); put(0xf2);
		set_dsp(SRCN, n >> 2 & 63);
		put(0x8f); put(KON); put(0xf2);
		set_dsp(KON, 1u << q);
		put(0xcd); put(1 + any(20));
		put(0x1d); put(0xd0); put(0xfd);
		put(0xe8); put(area[any(8)] >> 8);
		put(0xc5); put(n); put(n >> 8);
		put(0xe8); put(any(256));
		put(0xcd); put(1 + any(30));
		put(0xd5); put(any(256)); put(r + any(2));
		put(0x1d); put(0xd0); put(0xfa);
		put(0xe8); put(r);			/* and back */
		put(0xc5); put(n); put(n >> 8);
		break;
	case 24:				/* a sample changes: a block of it, its number, its loop, or how fast it is played */
		n = any(6);
		q = any(8);
		r = (area[0] & 0xff00) + n * 4 + 2;
		switch (any(8)) {
		case 0: case 1: case 2:			/* is this block the last one?  Also in one that the echo has written */
			r = block_of[n] + 9 * any(blocks[n] + 1);
			put(0xe8); put((any(16) & 12) | any(4) | any(13) << 4);
			put(0xc5); put(r); put(r >> 8);
			break;
		case 3:
			put(0x8f); put(q * 16 + SRCN); put(0xf2);
			set_dsp(SRCN, n);
			break;
		case 4:
			q = any(6);
			q = block_of[q] + 9 * any(blocks[q]);
			put(0x8f); put(q); put(0x20);
			put(0x8f); put(q >> 8); put(0x21);
			put(0xba); put(0x20);
			put(0xc5); put(r); put(r >> 8);
			put(0xcc); put(r + 1); put((r + 1) >> 8);
			break;
		case 5:
			put(0x8f); put(q * 16 + PITCHH); put(0xf2);
			set_dsp(PITCHH, any(one_in(3) ? 64 : 8));
			break;
		case 6:
			put(0x8f); put(KON); put(0xf2);
			set_dsp(KON, 1u << q | (any(256) & any(256)));
			break;
		default:				/* some bytes of it */
			r = block_of[n] + any(blocks[n] * 9) - any(8);
			put(0xcd); put(1 + any(20));
			put(0x7d);
			put(0xd5); put(r); put(r >> 8);
			put(0x1d); put(0xd0); put(0xf9);
		}
		if (!one_in(3)) {			/* some samples later */
			put(0x8d); put(1 + any(one_in(4) ? 255 : 20));
			put(0xfe); put(0xfe);
		}
		break;
	case 25:				/* asks the sound chip a hundred times for the same, and adds it all up */
		n = any(6);
		q = any(8);
		for (r = any(4); r; r--) {		/* the note ends, begins, or gets louder or softer in some way */
			unsigned some = 1u << q | (any(256) & any(256) & any(256));

			op = one_in(10) ? FLG : one_in(8) ? PMON : one_in(4) ? KOFF : one_in(3) ? KON :
			     q * 16 + (one_in(8) ? SRCN : one_in(4) ? PITCHL + any(2) : ADSR1 + any(3));
			put(0x8f); put(op); put(0xf2);
			set_dsp(op, op == FLG ? (sn.dsp.reg[FLG] & 0x20) | any(32) | (one_in(2) ? 0x80 : 0) :
				    op == PMON && one_in(3) ? 0 : op == PMON || op == KOFF || op == KON ? some :
				    (op & 15) == SRCN ? n : (op & 15) == PITCHH ? any(24) : any(256));
		}
		if (one_in(4)) {
			put(0x8f); put(KOFF); put(0xf2);
			set_dsp(KOFF, 0);
		}
		put(0x8f); put(one_in(3) ? ENDX : q * 16 + (one_in(8) ? OUTX : ENVX)); put(0xf2);
		if (one_in(8))
			set_dsp(ENVX, any(256));
		put(0xcd); put(20 + any(236));
		at = pc;
		put(0xe4); put(0xf3);
		put(0x84); put(0x20);
		put(0xc4); put(0x20);
		for (r = any(3) * any(4); r; r--)
			put(0);
		if (one_in(3)) {			/* and changes a sample now and then */
			r = block_of[n] + 9 * any(blocks[n] + 1);
			put(0xd5); put(r); put(r >> 8);
		}
		put(0x1d); put(0xd0); put(at - pc - 1);
		break;
	case 20:				/* the ports are a pointer and count, as in the loader of a game */
		if (one_in(3)) {			/* they lead to a timer, unless one of them changes before both are read */
			put(0xe4); put(0xf4);
			put(0x48); put(0xff);
			put(0x60);
			put(0x88); put(0xfe + any(3));
			put(0xfd);
			put(any(8) << 5 | 0x17); put(0xf4);
			put(0x2f); put(at - pc - 1);
			break;
		}
		if (one_in(6)) {			/* one of two ports lets it out, and may change while it looks at the other one */
			put(0x78); put(any(4)); put(0xf4 + any(4));
			put(0xf0); put(4);
			put(0x64); put(0xf4 + any(4));
			put(0x2f); put(at - pc - 1);
			break;
		}
		if (one_in(12)) {			/* says two things in turn, for ever */
			n = 0xf4 + any(4);
			put(0x8f); put(any(256)); put(n);
			put(0x8f); put(any(256)); put(n);
			put(0x2f); put(at - pc - 1);
			break;
		}
		n = one_in(3) ? 0xf3 + any(6) : 0xf4 + 2 * any(3);
		q = any(2);
		put(0xcd); put(any(3));
		r = one_in(2) ? 6 : any(8);			/* mostly the store */
		put(r << 5 | (q ? 0x17 : 0x07)); put(n);
		if (one_in(2)) {
			put(0x6e); put(0xf4 + any(6)); put(0);
		}
		put(0xfc);
		put(0x2f); put(at - pc - 1);
		break;
	case 21:				/* half a pointer is in the echo, and leads to the ports */
		put(0x8f); put(EDL); put(0xf2);
		set_dsp(EDL, 0);
		put(0x8f); put(ESA); put(0xf2);
		set_dsp(ESA, 0);
		put(0x8f); put(FLG); put(0xf2);
		set_dsp(FLG, 0);
		put(0x8f); put(0); put(4);
		n = pc;
		put(0xcd); put(0);
		put(one_in(2) ? 0xe7 : 0xc7); put(3);
		put(0xc4); put(0x20 + any(8));
		put(0x2f); put(n - pc - 1);
		break;
	case 19:				/* says many things in a short time */
		put(0xcd); put(20 + any(100));
		put(0xd8); put(0xf4 + any(4));
		put(0x1d); put(0xd0); put(0xfb);
		break;
	case 15:				/* the same byte again and again, perhaps over the echo */
		n = area[any(8)] & 0xff00;
		put(0xc5); put(any(8)); put(n >> 8);
		put(0x2f); put(at - pc - 1);
		break;
	case 13:				/* writes all over the memory */
		n = pc;
		put(0xd7); put(0x20);
		put(0xab); put(0x21);
		put(0xfc);
		if (sweep || one_in(3)) {
			put(0x2f); put(n - pc - 1);
		}
		break;
	case 14:				/* asks at the end of a loop, and leaves at its beginning */
		put(one_in(2) ? 0xd0 : 0xf0); put(4);
		put(one_in(2) ? 0x64 : 0xe4); put(0xf4 + any(12));
		put(0x2f); put(at - pc - 1);
		break;
	case 8:					/* the ports */
		put(0xc4 + (one_in(2) ? 0x07 : 0)); put(0xf4 + any(4));
		put(one_in(2) ? 0xda : 0xba); put(0xf3 + any(4));
		break;
	default:
		for (n = 1 + any(8); n; n--) {
			do
				op = any(256);
			while (op == 0xef || op == 0xff || op == 0x0f || (op & 0x0f) == 1 || op == 0x7f || op == 0x6f || op == 0x1f || op == 0x4f ||
			       (op == 0xbd && !one_in(20)));
			if (one_in(12))
				op = 0x0a | any(8) << 5;
			if ((op & 0x1f) == 0x10 || op == 0x2f || op == 0xfe) {
				put(op); put(any(4)); continue;
			}
			if (op == 0x5f || op == 0x3f) {
				put(0x3f); put(area[7]); put(area[7] >> 8); continue;
			}
			put(op);
			switch (length(op)) {
			case 2: put(zero_page()); break;
			case 3:
				if ((op & 0x0f) == 3 || op == 0x2e || op == 0xde || op == 0x6e) {
					put(zero_page()); put(any(4));
				} else if (op == 0x8f || (op & 0x1f) == 0x18) {
					put(any(256)); put(zero_page());
				} else if ((op & 0x1f) == 0x09 || op == 0xfa) {
					put(zero_page()); put(zero_page());
				} else if ((op & 0x1f) == 0x0a && one_in(3)) {	/* a bit of a port or a timer */
					put(0xf0 + any(16)); put(any(8) << 5);
				} else
					put_place();
			}
		}
	}
	(void)begin;
}
static void make(void)
{
	unsigned begin;

	memset(&sn, 0, sizeof(sn));
	ram = sn.apu.ram;
	cart.pal = (uint8_t)one_in(4);
	sn.clock = one_in(4) ? 0u - any(1000000) : any(0xffffffff);
	apu_power();
	for (int i = 0; i < 8; i++)
		area[i] = one_in(6) ? any(8) * 256 + any(256) : one_in(12) ? 0xfe00 + any(512) : 0x200 + any(0xfc00);
	for (int i = 0; i < 65536; i++)
		ram[i] = (uint8_t)any(256);
	quiet_echo = one_in(3);
	close_by = one_in(5);
	asking = one_in(5);
	/* samples: 6 of them; blocks that end are rare enough */
	for (unsigned i = 0; i < 6; i++) {
		unsigned entry = (area[0] & 0xff00) + i * 4, at = one_in(8) ? area[any(8)] : any(65536), n = 1 + any(one_in(8) ? 400 : one_in(3) ? 40 : 6);
		unsigned loop, extreme = one_in(8), byte = 0x77;

		if (close_by) {				/* short ones, near each other or at the end of the memory: often one block that goes round */
			n = 1 + any(one_in(4) ? 60 : 4);
			at = one_in(6) ? 0xfff7 + 9 - n * 9 + any(3) * (n > 1) : (area[1] & 0xff00) + any(one_in(3) ? 4200 : 600) - 20;
		}
		loop = one_in(8) ? any(65536) : at + any(n) * 9;
		block_of[i] = at;
		blocks[i] = n;
		for (unsigned k = 0; k < n; k++) {
			ram[(at + k * 9) & 0xffff] = (uint8_t)((any(256) & 0xfc) % 0xd0 | (k == n - 1 ? one_in(6) ? 1 : 3 : 0));
			if (extreme) {			/* as loud as it can be, for a while */
				ram[(at + k * 9) & 0xffff] = (uint8_t)((ram[(at + k * 9) & 0xffff] & 15) | 0xc0);
				if (one_in(4))
					byte = byte == 0x77 ? 0x88 : 0x77;
				for (unsigned j = 1; j < 9; j++)
					ram[(at + k * 9 + j) & 0xffff] = (uint8_t)byte;
			}
		}
		ram[entry & 0xffff] = (uint8_t)at;
		ram[(entry + 1) & 0xffff] = (uint8_t)(at >> 8);
		ram[(entry + 2) & 0xffff] = (uint8_t)loop;
		ram[(entry + 3) & 0xffff] = (uint8_t)(loop >> 8);
	}
	for (unsigned i = 0; i < 128; i++)
		sn.dsp.reg[i] = (uint8_t)dsp_value(i);
	for (unsigned i = one_in(3) ? 0 : 8; i < 8; i++)	/* voices that stand still */
		if (one_in(3))
			sn.dsp.reg[i * 16 + PITCHL] = sn.dsp.reg[i * 16 + PITCHH] = 0;
	for (unsigned i = one_in(2) ? 8 : any(4); i < 8; i++)	/* a filter with few numbers */
		sn.dsp.reg[i * 16 + FIR] = 0;
	if (close_by) {					/* the echo is there, too */
		sn.dsp.reg[ESA] = (uint8_t)(area[1] >> 8);
		sn.dsp.reg[EDL] = (uint8_t)any(3);
		sn.dsp.reg[FLG] &= 0x1f;
	}
	over_table = !close_by && one_in(12);
	if (over_table) {				/* the echo writes over the table of the samples */
		for (int i = 0; i < 8; i++)
			sn.dsp.reg[i * 16 + SRCN] = (uint8_t)any(2);
		sn.dsp.reg[ESA] = (uint8_t)(area[0] >> 8);
		sn.dsp.reg[FLG] &= 0x1f;
		sn.dsp.reg[EDL] = 0;
	}
	sn.dsp.kon = sn.dsp.reg[KON];
	sn.dsp.half = (uint8_t)any(2);
	sn.dsp.tick = (uint16_t)any(30720);
	sn.dsp.noise = (int16_t)(any(32768) - 16384);
	sn.dsp.esa = sn.dsp.reg[ESA];
	sn.dsp.echo_size = (uint16_t)((close_by ? sn.dsp.reg[EDL] : any(3)) * 512);
	sn.dsp.echo_at = (uint16_t)any(sn.dsp.echo_size + 1u);
	sn.dsp.fir_at = (uint8_t)any(8);
	for (int i = 0; i < 16; i++)
		sn.dsp.fir[i >> 3][i & 7] = (int16_t)(any(32768) - 16384);
	for (int i = 0; i < 8; i++) {
		voice_t *v = &sn.dsp.v[i];

		v->block = (uint16_t)(one_in(8) ? any(65536) : word((area[0] & 0xff00) + any(6) * 4));
		v->part = (uint8_t)any(4);
		v->phase = (uint8_t)any(4);
		v->start = (uint8_t)(one_in(4) ? any(6) : 0);
		v->at = (uint16_t)any(0x4000);
		v->level = v->bent = (int16_t)(one_in(3) ? 0 : any(0x800));
		v->out = (int16_t)(any(32768) - 16384);
		for (int k = 0; k < 8; k++)
			v->s[k] = (int16_t)(any(32768) - 16384);
	}
	/* a place that is called, then the program: some pieces, and round again */
	pc = area[7];
	for (unsigned i = any(3); i; i--) {
		put(one_in(2) ? 0x3d : 0xe4 + 7 * any(2));
		if (ram[(pc - 1) & 0xffff] != 0x3d)
			put(zero_page());
	}
	put(0x6f);
	for (unsigned i = 0; i < 32; i++)		/* for the calls by a table, and those to FF.. */
		ram[0xffc0 + i] = (uint8_t)(area[7] >> 8 * (i & 1));
	for (unsigned i = 0; i < 4; i++) {
		ram[0xff80 + 8 * i] = 0x3d;
		ram[0xff81 + 8 * i] = 0x6f;
	}
	pc = begin = one_in(10) ? 0xff00 + any(256) : one_in(10) ? any(256) : area[6];
	sweep = one_in(over_table ? 2 : 20);
	tables = one_in(8);
	pointing = one_in(12);
	for (unsigned i = 1 + any(one_in(3) ? 30 : 6); i; i--)
		piece(begin);
	put(0x5f);
	put(begin);
	put(begin >> 8);
	sn.apu.clock = one_in(6) ? 0u - any(40000) : any(0xffffffff);
	sn.apu.rest = any(2128137);
	sn.apu.control = (uint8_t)(any(8) | (one_in(10) ? 0x80 : 0));
	for (int i = 0; i < 3; i++) {
		sn.apu.div[i] = (uint8_t)(one_in(3) ? any(256) : any(8));
		sn.apu.count[i] = (uint8_t)any(sn.apu.div[i] + 1u);
		sn.apu.timer[i] = (uint8_t)any(16);
	}
	for (int i = 0; i < 4; i++) {
		sn.apu.in[i] = (uint8_t)any(256);
		sn.apu.out[i] = (uint8_t)any(256);
	}
	sn.apu.dsp_at = (uint8_t)any(256);
	sn.apu.cpu.pc = (uint16_t)(one_in(20) && sn.apu.control & 0x80 ? 0xffc0 : begin);
	sn.apu.cpu.a = (uint8_t)any(256);
	sn.apu.cpu.x = (uint8_t)any(256);
	sn.apu.cpu.y = (uint8_t)any(256);
	sn.apu.cpu.s = (uint8_t)any(256);
	sn.apu.cpu.p = (uint8_t)(any(256) & ~(one_in(3) ? 0u : (unsigned)SP));
	sn.apu.cpu.stopped = (uint8_t)one_in(100);
	/* the samples come behind each other from here on */
	for (int i = 0; i < 2; i++)
		sn.dsp.heard[i] = (int)(any(65536) - 32768) & ~1;
}

/* ---------------------------------------------------------------- side by side */

static int differ(const char *what, const void *a, const void *b, unsigned n)
{
	const uint8_t *x = a, *y = b;

	for (unsigned i = 0; i < n; i++)
		if (x[i] != y[i]) {
			printf("WRONG %s: byte %u (%x) is %02x, should be %02x\n", what, i, i, x[i], y[i]);
			return 1;
		}
	return 0;
}
#define DIFFER(FIELD) differ(#FIELD, &sn.FIELD, &simple.FIELD, sizeof(sn.FIELD))
static int compare(void)
{
	return differ("memory", sn.apu.ram, simple.apu.ram, 65536) | DIFFER(apu.clock) | DIFFER(apu.cpu) | DIFFER(apu.cycle) | DIFFER(apu.got) |
	       DIFFER(apu.in) | DIFFER(apu.out) | DIFFER(apu.count) | DIFFER(apu.timer) | differ("the rest of the SPC700's side", &sn.apu, &simple.apu, sizeof(apu_t)) |
	       DIFFER(dsp.reg) | DIFFER(dsp.v) | DIFFER(dsp.fir) | DIFFER(dsp.sum) | DIFFER(dsp.echo) | DIFFER(dsp.heard) | differ("the rest of the sound chip", &sn.dsp, &simple.dsp, sizeof(dsp_t)) |
	       (snes_sounds != simple_sounds) | differ("the sound", snes_sound, simple_sound, snes_sounds * 4);
}
/* a sound side that is silent, with a program at 400h that is still to be written */
static void empty(unsigned first)
{
	memset(&sn, 0, sizeof(sn));
	cart.pal = 0;
	apu_power();
	simple_power();
	ram = sn.apu.ram;
	seed = first * 2654435761u | 1;
	for (int i = 0; i < 65536; i++)
		ram[i] = (uint8_t)any(256);
	memset(sn.dsp.reg, 0, 128);
	sn.dsp.reg[FLG] = 0x20;
	sn.apu.control = 0;
	sn.apu.cpu.pc = pc = 0x400;
	sn.apu.cpu.s = 0xef;
	sn.apu.clock = 32000;
}
static void begin_both(void)
{
	simple = sn;
	snes_sounds = simple_sounds = 0;
	apu_new();
}
static int picture_of(uint32_t cycles)	/* so long; the 65816 asks once, at its begin */
{
	over = sn.clock + (uint32_t)(((uint64_t)cycles * 2147727 + 102399) / 102400);
	simple.clock = sn.clock += 6;
	if (apu_read(0) != simple_read(0))
		printf("WRONG port\n");
	simple.clock = sn.clock = over;
	apu_run();
	simple_run();
	apu_finish();
	simple_finish();
	return differ("the sound", snes_sound, simple_sound, snes_sounds * 4);
}
/* A note has begun, and a moment later the table says that its sample begins somewhere else.  The picture ends so soon after
 * it that the chip has not looked there yet, and all marks are made anew then.  After that something writes over the sample,
 * long after the chip has read it, but the chip only comes to it at the end of the next picture. */
static int table_is_noted(unsigned wait)
{
	unsigned from;

	empty(1);
	ram[0x3005] = 0x40;				/* sample 1 begins at 4000h, where nothing ends */
	ram[0x3004] = 0;
	for (int i = 0; i < 256; i += 9)
		ram[0x4000 + i] = 0xa0;
	sn.dsp.reg[DIR] = 0x30;
	sn.dsp.reg[SRCN] = 1;
	sn.dsp.reg[PITCHH] = 0x10;
	sn.dsp.reg[GAIN] = sn.dsp.reg[VOLL] = sn.dsp.reg[VOLR] = sn.dsp.reg[MVOLL] = sn.dsp.reg[MVOLL + 16] = 0x7f;
	put(0x8f); put(KON); put(0xf2);
	set_dsp(KON, 1);
	put(0xe8); put(0x50);				/* 12 cycles so far */
	for (unsigned i = 0; i < wait; i++)
		put(0);
	put(0xc5); put(0x05); put(0x30);
	from = pc;
	put(0xcd); put(0);
	put(0xd5); put(0); put(0x40);
	put(0x1d); put(0xd0); put(0xfa);
	put(0x2f); put(from - pc - 1);
	begin_both();
	pictures = 15;					/* now they are due */
	if (picture_of(12 + 2 * wait + 5 + 1) | picture_of(8000))
		return 1;
	apu_state();
	return compare();
}
/* A loop that comes round some times and does nothing, and then once changes something that is neither memory nor in A, X, Y or
 * a flag for a branch; only the next round finds that.  what: F8, which is memory, but what lies behind it can be something
 * else, if the echo wrote there, and the loop writes just that; or flag I, by EI or from the stack */
static int hidden_change(unsigned what, unsigned rounds)
{
	empty(2);
	ram[0xf8] = 0x55;
	sn.apu.aux[0] = 0;
	ram[0x1ef] = sn.apu.cpu.a = SZ | SC;
	ram[0x1f0] = ram[0x20] = SI | SZ | SC;
	put(0x8d); put(rounds);
	put(0xad); put(0);				/* 402: cmp y,#0 */
	put(0xf0); put(4);				/*      beq 40a */
	put(0xdc);					/*      dec y */
	put(0x5f); put(2); put(4);			/*      jmp 402 */
	if (!what) {
		put(0xf8); put(0xf8);			/* 40a: mov x,$f8 */
		put(0xd0); put(6);			/*      bne out */
		put(0x8f); put(0x55); put(0xf8);	/*      mov $f8,#$55 */
	} else {
		put(0x0d); put(0xae);			/* 40a: push psw, pop a */
		put(0x2e); put(0x20); put(2);		/*      cbne $20,go */
		put(0x2f); put(what == 1 ? 4 : 5);	/*      bra out */
		if (what == 1)
			put(0xa0);			/* go:  ei */
		else {
			put(0x8e); put(0x0d);		/* go:  pop psw, push psw */
		}
	}
	put(0x5f); put(2); put(4);			/*      jmp 402 */
	put(0x8f); put(0x77); put(0xf4);		/* out: here it says so */
	put(0x2f); put(0xfe);
	begin_both();
	if (picture_of(20000))
		return 1;
	apu_state();
	return compare();
}
/* The 65816 asks a port again and again until it changes, or for some time: rounds() of cpu_mips.h.  Then it writes nothing. */
static int waits_for(unsigned port)
{
	uint32_t end = sn.clock + any(over - sn.clock), round = 20 + any(60);
	uint8_t was[4], first = apu_read(port);

	while ((int32_t)(end - sn.clock) > 0) {
		uint32_t n = apu_silent(end - sn.clock);

		memcpy(was, simple.apu.out, 4);
		simple.clock = sn.clock += n - n % round;
		simple_run();
		if (n % round < n && memcmp(was, simple.apu.out, 4)) {
			printf("WRONG: the ports did not stay the same for %u clocks\n", n);
			return 1;
		}
		simple.clock = sn.clock += round;
		if (apu_read(port) != simple_read(port)) {
			printf("WRONG port %u at cycle %u, after a time without a look\n", port, simple.apu.clock);
			return 1;
		}
		if (simple.apu.out[port] != first)
			break;
	}
	return 0;
}
static int one_case(void)
{
	int pictures = one_in(8) ? 40 : 3;

	make();
	simple = sn;
	snes_sounds = simple_sounds = 0;
	apu_new();
	for (int picture = 0; picture < pictures; picture++) {
		unsigned busy = one_in(3) ? 60 : one_in(2) ? 1364 : one_in(3) ? 60000 : 20000;

		over = sn.clock + any(pictures > 3 ? 8000 : busy == 60 ? 60000 : busy * 40);
		for (;;) {
			unsigned port = any(4), v = one_in(3) ? any(256) : any(4), a, b;

			sn.clock += 6 + any(one_in(8) ? 12 : busy);
			simple.clock = sn.clock;
			if ((int32_t)(sn.clock - over) >= 0) {
				apu_run();
				simple_run();
				break;
			}
			switch (any(busy == 60 ? 12 : 3)) {
			case 0: apu_run(); simple_run(); break;
			case 1:
				if (one_in(3)) {	/* sometimes many of them, and nobody reads in between */
					for (unsigned k = one_in(16) ? any(24) : 0; ; k--) {
						if (one_in(3))
							v = simple.apu.out[port];
						apu_write(port, (uint8_t)v);
						simple_write(port, (uint8_t)v);
						if (!k || (int32_t)(sn.clock + 100 - over) >= 0)
							break;
						port = any(4);
						v = any(256);
						simple.clock = sn.clock += 6 + any(90);
					}
					break;
				}
				/* fall through */
			default:
				a = apu_read(port);
				b = simple_read(port);
				if (a != b) {
					printf("WRONG port %u at cycle %u: %02x, should be %02x\n", port, simple.apu.clock, a, b);
					return 1;
				}
				if (one_in(busy == 60 ? 60 : 6) && waits_for(port))
					return 1;
			}
		}
		apu_finish();
		simple_finish();
		if (known.reg && (int32_t)(heard - known.until) > 1) {
			printf("WRONG: an answer that is over will be given again 2^31 cycles later\n");
			return 1;
		}
		if (unmarked) {
			printf("WRONG: the sound chip has read what was not marked\n");
			unmarked = 0;
			return 1;
		}
		if (one_in(3) && picture < pictures - 1) {	/* only what is heard; the rest may not be there yet */
			if ((snes_sounds != simple_sounds) | differ("the sound", snes_sound, simple_sound, snes_sounds * 4))
				return 1;
			snes_sounds = simple_sounds = 0;
			continue;
		}
		apu_state();
		if (compare())
			return 1;
		snes_sounds = simple_sounds = 0;
		if (one_in(4)) {			/* a state comes back */
			memset(place, 0, sizeof(place));
			apu_new();
		}
	}
	return 0;
}
/* The echo stops writing for some samples and writes again, which the program says on the edge of a sample: once from each of
 * the 32 cycles.  Nobody hears the echo, but it goes back into itself through a filter of eight numbers */
static int echo_rests(unsigned phase)
{
	unsigned begin = 0x400;

	memset(&sn, 0, sizeof(sn));
	apu_power();
	ram = sn.apu.ram;
	cart.pal = 0;
	seed = 12345 + phase;
	for (int i = 0; i < 65536; i++)
		ram[i] = (uint8_t)any(256);
	pc = begin;
	put(0x8f); put(FLG); put(0xf2);
	begin = pc;
	for (int i = 0; i < 2; i++) {
		set_dsp(FLG, i ? 0 : 0x20);
		put(0xcd); put(20); put(0x1d); put(0xd0); put(0xfd);
		if (!i) {
			put(0xe4); put(0x10);
		}
	}
	put(0x5f); put(begin); put(begin >> 8);
	memset(sn.dsp.reg, 0, 128);
	for (int i = 0; i < 8; i++)
		sn.dsp.reg[i * 16 + FIR] = (uint8_t)(20 + i);
	sn.dsp.reg[EDL] = 1;
	sn.dsp.reg[ESA] = sn.dsp.esa = 0x80;
	sn.dsp.reg[EFB] = 0x40;
	sn.dsp.reg[MVOLL] = sn.dsp.reg[MVOLL + 16] = 0x7f;
	sn.dsp.echo_size = 512;
	sn.apu.control = 0;
	sn.apu.cpu = (__typeof__(sn.apu.cpu)){ .pc = 0x400, .s = 0xef };
	sn.apu.clock = 32000 + phase;
	simple = sn;
	snes_sounds = simple_sounds = 0;
	apu_new();
	simple.clock = sn.clock += 357366;
	apu_run();
	simple_run();
	apu_finish();
	simple_finish();
	apu_state();
	return compare();
}
static void too_long(int s)
{
	static const char text[] = "WRONG: a case does not end\n";

	(void)s;
	_exit(write(1, text, sizeof(text) - 1) > 0 ? 1 : 2);
}

/* spc_mips.S multiplies with 2^n / x, rounded up, and does not divide.  Both sides only ever go up: so it is enough to look
 * right before each number where the result changes, and there */
static int divides(uint32_t by, unsigned n, uint32_t x, uint32_t upto)
{
	for (uint64_t at = 0; at <= upto; at += x)
		if (at * by >> n != at / x || (at && (at - 1) * by >> n != (at - 1) / x)) {
			printf("WRONG: %llu / %u with 2^%u\n", (unsigned long long)at, (unsigned)x, n);
			return 1;
		}
	return (uint64_t)upto * by >> n != upto / x;
}
static int divisions(void)
{
	int bad = divides(0x0a3d70a4, 32, 25, 0xfffff) | divides(0xc30c30c4, 36, 21, 0x7fffffff);

	for (cart.pal = 0; cart.pal < 2; cart.pal++) {
		apu_power();
		apu_new();
		bad |= divides(spc.by_clocks, 53, spc.clocks, 0xffffffff);
	}
	cart.pal = 0;
	return bad;
}
int main(int argc, char **argv)
{
	unsigned cases = argc > 1 ? (unsigned)atoi(argv[1]) : 1000, first = argc > 2 ? (unsigned)atoi(argv[2]) : 1, bad = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);		/* what was found is there, too, if somebody stops this */
	signal(SIGALRM, too_long);
	alarm(100);
	if (divisions())
		return 1;
	for (unsigned i = 0; i < 64; i++)
		if (table_is_noted(i) || (i < 48 && hidden_change(i / 16, i & 15))) {
			printf("in the ones that are not random, number %u: WRONG\n", i);
			return 1;
		}
	apu_power();
	simple_power();
	for (unsigned i = 0; i < 32 && !bad; i++)
		if (echo_rests(i)) {
			printf("in the echo that rests, from cycle %u\n", i);
			bad++;
		}
	for (unsigned i = 0; i < cases && bad < 3; i++) {
		alarm(100);				/* a case takes some thousandths of a second */
		seed = (first + i) * 2654435761u | 1;
		for (int k = 0; k < 8; k++)
			any(2);
		if (one_case()) {
			printf("in case %u\n", first + i);
			bad++;
		}
	}
	printf("%u cases from %u: ", cases, first);
	printf(bad ? "%u WRONG\n" : "all the same\n", bad);
	return bad != 0;
}
#endif
