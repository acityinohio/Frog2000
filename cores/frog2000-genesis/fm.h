/* SPDX-License-Identifier: MIT
 *
 * fm.h: what can change in the FM sound chip (YM2612, and its later version in one chip with others), md.fm.  fm.c is
 * the only part that uses it; md.h includes it.
 *
 * Written from: facts/fm.md.  The numbers in brackets are the facts there.
 * No source of an emulator was read for it.
 *
 * Everything that belongs to one channel is in its fm_channel_t.  What the channels share is behind them; the head of
 * fm.c says how it reaches them.
 */
#ifndef FM_H
#define FM_H
#include <stdint.h>

/* one of the four operators of a channel: 20 bytes */
typedef struct {
	uint32_t phase;			/* 20 bits are one turn of the sine */
	int16_t out;			/* what it gave last: 14 bits with the sign */
	uint16_t level;			/* the envelope, 10 bits: 0 is loud, 0x3ff silent (61) */
	uint8_t state;			/* of the envelope: FM_ATTACK ... */
	uint8_t key;			/* 1: on by $28 */
	uint8_t on;			/* the key as the last sample saw it, CSM counted in (111) */
	uint8_t turned;			/* SSG-EG: upside down, against bit 2 of its register (121) */
	uint8_t reg[7];			/* $30, $40, ... $90 as they were written: FM_MUL ... */
	uint8_t pad;
} fm_op_t;

enum { FM_ATTACK, FM_DECAY, FM_SUSTAIN, FM_RELEASE };
enum { FM_MUL, FM_TL, FM_AR, FM_DR, FM_SR, FM_RR, FM_SSG };	/* and what else is in the same byte: section 4 */

/* a channel: 88 bytes */
typedef struct {
	fm_op_t op[4];			/* S1, S2, S3, S4 */
	int16_t before;			/* what S1 gave before op[0].out: for the feedback (104) */
	uint16_t pitch;			/* block (3 bits) and F (11 bits), as $A4 and $A0 have them */
	uint8_t connect;		/* $B0: FB, ALG */
	uint8_t sides;			/* $B4: L, R, AMS, PMS */
	uint8_t pad[2];
} fm_channel_t;

typedef struct {
	fm_channel_t channel[6];

	/* reaches the channels */
	uint16_t ticks;			/* the counter of all envelopes (112) */
	uint8_t third;			/* it goes on in every third sample */
	uint8_t lfo;			/* $22 */
	uint8_t lfo_step;		/* 128 are one turn */
	uint8_t lfo_count;		/* samples since the last step */
	uint8_t mode;			/* $27: channel 3, timers */
	uint8_t csm;			/* timer A ran over in the sample before: key on for this one (111) */
	uint16_t pitch3[3];		/* $A8, $A9, $AA: S3, S1, S2 of channel 3 (109) */
	uint8_t dac, dac_on;		/* $2A, $2B */

	/* does not */
	uint32_t busy;			/* md.clock when the last write is taken in */
	uint16_t address;		/* of the register that data goes to; bit 8: the upper half (98) */
	uint8_t held, held3;		/* $A4 and $AC wait for $A0 and $A8 (108) */
	uint16_t a, b;			/* what the timers start from: $24 and $25, $26 */
	uint16_t a_count, b_count;
	uint8_t sixteenth;		/* timer B goes on in every sixteenth sample */
	uint8_t flags;			/* bit 0: timer A ran over, bit 1: timer B */
	uint8_t pad[2];
} fm_t;
#endif
