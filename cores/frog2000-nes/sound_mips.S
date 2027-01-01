/* SPDX-License-Identifier: MIT
 *
 * sound_mips.S: the two loops of sound_fast.c in which the time goes: sound_walk() goes from event to event and makes
 * windows, sound_filter() makes samples of windows.  sound_fast.c says what they do and has both in C, too.
 * No source of an emulator was read for it.
 */
#include "sound_mips.h"

	.set	noreorder
	.set	noat
	.set	nomacro
	.text

#define at	$1
#define v0	$2
#define v1	$3
#define sp	$29
#define ra	$31

/* ---------------------------------------------------------------------------------------------------------------------
 * void sound_walk(struct ears *)
 *
 * at0-at4	when something happens to each channel		stop, last	as in struct ears
 * level, sum, clocks, share, out, limit, rate, pulses, flags	as there; pulses: what they give to a window
 * rest		clocks of this window from x on			per_clock	a number, below
 * soon1	the first of both pulses and end		soon2		the first of noise and samples
 * x		the next event
 * v0, v1, at, ra, other	for a moment
 */
#define ears	$30
#define at0	$16
#define at1	$17
#define at2	$18
#define at3	$19
#define at4	$20
#define stop	$21
#define last	$22
#define level	$23
#define share	$4
#define sum	$5
#define clocks	$6
#define rest	$7
#define out	$8
#define limit	$9
#define rate	$10
#define per_clock $11
#define flags	$12
#define pulses	$13
#define soon1	$14
#define soon2	$15
#define x	$24
#define other	$25

#define PER_CLOCK	33555		/* (x >> 9) * this >> 22 is x / E_CLOCK, if x is no longer than a window */
#define SAVED_X		16		/* on the stack */

/* to = the curve at from, with a straight line between two of its points; from is lost */
.macro	curve	to, from, table, t1, t2
	srl	\t1, \from, 10
	sll	\t1, \t1, 1
	addu	\t1, \t1, ears
	lh	\to, \table(\t1)
	lh	\t2, \table + 2(\t1)
	andi	\from, \from, 1023
	subu	\t2, \t2, \to
	mul	\t2, \t2, \from
	sra	\t2, \t2, 10
	addu	\to, \to, \t2
.endm

	.align	4
	.globl	sound_walk
	.ent	sound_walk
sound_walk:
	addiu	sp, sp, -64
	sw	$16, 20(sp)
	sw	$17, 24(sp)
	sw	$18, 28(sp)
	sw	$19, 32(sp)
	sw	$20, 36(sp)
	sw	$21, 40(sp)
	sw	$22, 44(sp)
	sw	$23, 48(sp)
	sw	$30, 52(sp)
	sw	$31, 56(sp)
	move	ears, $4
	lw	at0, E_AT(ears)
	lw	at1, E_AT + 4(ears)
	lw	at2, E_AT + 8(ears)
	lw	at3, E_AT + 12(ears)
	lw	at4, E_AT + 16(ears)
	lw	stop, E_END(ears)
	lw	level, E_LEVEL(ears)
	lw	sum, E_SUM(ears)
	lw	clocks, E_CLOCKS(ears)
	lw	share, E_SHARE(ears)
	lw	flags, E_FLAGS(ears)
	b	1f
	move	other, $0

	/* C has worked on the windows before x.  What it does not keep is loaded again */
back:	lw	flags, E_FLAGS(ears)
	lw	x, SAVED_X(sp)
	li	other, 1
	andi	flags, flags, E_NOISE_RUNS | E_TRIANGLE_RUNS
1:	lw	v0, E_PULSES(ears)
	lw	last, E_LAST(ears)
	lw	out, E_OUT(ears)
	sll	v0, v0, 1
	addu	v0, v0, ears
	lh	pulses, E_PULSE_CURVE(v0)
	lw	limit, E_LIMIT(ears)
	lw	rate, E_RATE(ears)
	ori	per_clock, $0, PER_CLOCK
	sltu	at, at4, at3
	move	soon2, at3
	movn	soon2, at4, at
	sltu	at, at1, at0
	move	soon1, at0
	movn	soon1, at1, at
	sltu	at, stop, soon1
	movn	soon1, stop, at
	beqz	other, next
	nop
	b	begins
	subu	v0, last, x

	/* x lies behind this window: it is over */
	.align	4
over:	bnez	flags, split
	move	other, pulses
others:	multu	sum, share
	addu	last, last, rate
	mfhi	v0
	curve	at, v0, E_OTHER_CURVE, v1, ra
	addu	at, at, pulses
	move	pulses, other
	sh	at, 0(out)
	subu	v0, x, last
	blez	v0, room
	addiu	out, out, 2
	/* and so are the next v0 + 1, in which nothing happens */
	lw	v1, E_WINDOWS(ears)
	addiu	v0, v0, -1
	addu	last, last, rate
	multu	v0, v1
	srl	at, level, 10
	sll	at, at, 1
	mfhi	v0
	addu	at, at, ears
	lh	ra, E_OTHER_CURVE + 2(at)
	srl	v0, v0, 20
	lh	at, E_OTHER_CURVE(at)
	mul	v1, v0, rate
	subu	ra, ra, at
	addu	last, last, v1
	andi	v1, level, 1023
	mul	ra, ra, v1
	sltiu	v1, v0, E_LONG - 1
	sra	ra, ra, 10
	addu	at, at, ra
	beqz	v1, still
	addu	at, at, pulses
	sll	v0, v0, 1
	addu	v0, v0, out
1:	sh	at, 0(out)
	bne	out, v0, 1b
	addiu	out, out, 2
room:	sltu	v1, out, limit
	beqz	v1, full
	subu	v0, last, x

	/* the window with x in it: window_begins() */
begins:	srl	rest, v0, 9
	mul	rest, rest, per_clock
	ori	v1, $0, E_CLOCK
	lw	clocks, E_MOST(ears)
	srl	rest, rest, 22
	mul	v1, v1, rest
	lw	at, E_LESSER(ears)
	lw	share, E_OVER(ears)
	subu	v1, v1, v0
	slt	v1, v1, at
	lw	at, E_OVER + 4(ears)
	subu	clocks, clocks, v1
	mul	sum, level, clocks
	movn	share, at, v1
	addiu	rest, rest, 1

	/* what happens at x?  A step of the triangle */
inside:	bne	x, at2, rarer
	lw	v0, E_TRIANGLE(ears)
	lw	v1, E_SPAN + 8(ears)
	lw	at, E_SLOPE(ears)
	addiu	v0, v0, 1
	andi	v0, v0, 31
	sw	v0, E_TRIANGLE(ears)
	andi	v0, v0, 15
	beqz	v0, turn
	addu	at2, at2, v1
	/* it gets louder by at */
louder:	mul	v1, at, rest
	addu	level, level, at
	addu	sum, sum, v1
	/* what comes next? */
next:	sltu	v0, at2, soon1
	move	x, soon1
	movn	x, at2, v0
	sltu	v0, soon2, x
	movn	x, soon2, v0
	sltu	v0, last, x
	bnez	v0, over
	subu	v0, last, x
	srl	v0, v0, 9
	mul	rest, v0, per_clock
	srl	rest, rest, 22
	b	inside
	addiu	rest, rest, 1

rarer:	bne	x, soon2, rarest
	lw	v1, E_SPAN + 12(ears)
	bne	x, at3, samples
	lw	v0, E_NOISE(ears)
	/* a step of the noise.  In half of them nothing is heard */
	lw	at, E_TAP(ears)
	addu	at3, at3, v1
	srl	v1, v0, 1
	srlv	at, v0, at
	xor	at, at, v0
	sll	at, at, 14
	andi	at, at, 0x4000
	or	at, at, v1
	sw	at, E_NOISE(ears)
	sltu	at, at4, at3
	move	soon2, at3
	movn	soon2, at4, at
	xor	v1, v1, v0
	andi	v1, v1, 1
	beqz	v1, next
	lw	ra, E_NOISE_WEIGHT(ears)
	andi	v0, v0, 1
	subu	at, $0, ra
	b	louder
	movn	at, ra, v0

	/* a step of the sample channel */
samples:
	lw	v0, E_SPAN + 16(ears)
	lbu	v1, E_SHIFT(ears)
	lbu	ra, E_BITS(ears)
	lbu	other, E_SILENT(ears)
	addu	at4, at4, v0
	srl	v0, v1, 1
	sb	v0, E_SHIFT(ears)
	addiu	ra, ra, -1
	sw	x, E_STEPPED(ears)
	beqz	ra, byte
	sb	ra, E_BITS(ears)
2:	sltu	at, at4, at3
	move	soon2, at3
	movn	soon2, at4, at
	bnez	other, next
	lbu	v0, E_VOLUME(ears)
	andi	v1, v1, 1
	sll	v1, v1, 2
	addiu	v1, v1, -2
	addu	v0, v0, v1
	sltiu	at, v0, 128
	beqz	at, next
	li	at, E_SAMPLES
	sb	v0, E_VOLUME(ears)
	b	louder
	mul	at, at, v1

	/* an edge of a pulse.  v1: ears or ears + 4 */
rarest:	beq	x, at0, 1f
	move	v1, ears
	bne	x, at1, leave
	addiu	v1, ears, 4
1:	andi	v0, flags, E_SPLIT_PULSES
	bnez	v0, 1f
	lw	at, E_PULSES(ears)
	mul	v0, at, clocks
	ori	flags, flags, E_SPLIT_PULSES
	sw	v0, E_PULSE_SUM(ears)
1:	lw	v0, E_JUMP(v1)
	lw	ra, E_PULSE_SUM(ears)
	addu	at, at, v0
	sw	at, E_PULSES(ears)
	subu	at, $0, v0
	sw	at, E_JUMP(v1)
	mul	v0, v0, rest
	lw	at, E_BOTH(v1)
	addu	ra, ra, v0
	sw	ra, E_PULSE_SUM(ears)
	lw	v0, E_WAIT(v1)
	subu	ra, v1, ears
	subu	at, at, v0
	sw	at, E_WAIT(v1)
	addu	v0, v0, x
	movz	at0, v0, ra
	movn	at1, v0, ra
	sltu	at, at1, at0
	move	soon1, at0
	movn	soon1, at1, at
	sltu	at, stop, soon1
	b	next
	movn	soon1, stop, at

	/* the triangle has come to one of its ends: two steps of the same height, and then the other way */
turn:	subu	at, $0, at
	b	next
	sw	at, E_SLOPE(ears)

	/* the last bit of a byte: is there another one? */
byte:	lbu	v0, E_FULL(ears)
	li	at, 8
	sb	at, E_BITS(ears)
	sb	$0, E_FULL(ears)
	sltiu	at, v0, 1
	beqz	v0, 1f
	sb	at, E_SILENT(ears)
	lbu	at, E_BUFFER(ears)
	b	2b
	sb	at, E_SHIFT(ears)
1:	sw	at4, E_RESTED(ears)
	b	2b
	li	at4, -1

	/* a window in which a pulse had an edge: other is what the pulses give to the next one */
split:	andi	v0, flags, E_NOISE_RUNS | E_TRIANGLE_RUNS
	bnez	v0, runs
	lw	v1, E_PULSES(ears)
	lw	v0, E_PULSE_SUM(ears)
	sll	v1, v1, 1
	addu	v1, v1, ears
	sll	v0, v0, 10
	multu	v0, share
	lh	other, E_PULSE_CURVE(v1)
	mfhi	v0
	curve	pulses, v0, E_PULSE_CURVE, v1, ra
	b	others
	move	flags, $0

	/* what C does */
full:	sw	x, SAVED_X(sp)
	sw	last, E_LAST(ears)
	lw	$25, E_FLUSH(ears)
	jalr	$25
	sw	out, E_OUT(ears)
	b	back
	nop
still:	sw	x, SAVED_X(sp)
	sw	last, E_LAST(ears)
	sw	out, E_OUT(ears)
	addiu	$5, v0, 1
	lw	$25, E_STILL(ears)
	jalr	$25
	move	$4, at
	b	back
	nop
runs:	sw	x, SAVED_X(sp)
	sw	last, E_LAST(ears)
	sw	level, E_LEVEL(ears)
	sw	sum, E_SUM(ears)
	sw	clocks, E_CLOCKS(ears)
	sw	share, E_SHARE(ears)
	sw	flags, E_FLAGS(ears)
	sw	out, E_OUT(ears)
	lw	$25, E_OVER_C(ears)
	jalr	$25
	move	$4, x
	b	back
	nop

	/* x is the end */
leave:	sw	at0, E_AT(ears)
	sw	at1, E_AT + 4(ears)
	sw	at2, E_AT + 8(ears)
	sw	at3, E_AT + 12(ears)
	sw	at4, E_AT + 16(ears)
	sw	last, E_LAST(ears)
	sw	level, E_LEVEL(ears)
	sw	sum, E_SUM(ears)
	sw	flags, E_FLAGS(ears)
	sw	clocks, E_CLOCKS(ears)
	sw	rest, E_REST(ears)
	sw	share, E_SHARE(ears)
	sw	out, E_OUT(ears)
	lw	$16, 20(sp)
	lw	$17, 24(sp)
	lw	$18, 28(sp)
	lw	$19, 32(sp)
	lw	$20, 36(sp)
	lw	$21, 40(sp)
	lw	$22, 44(sp)
	lw	$23, 48(sp)
	lw	$30, 52(sp)
	lw	$31, 56(sp)
	jr	ra
	addiu	sp, sp, 64
	.end	sound_walk

#undef ears
#undef stop
#undef out
#undef x

/* ---------------------------------------------------------------------------------------------------------------------
 * void sound_filter(struct ears *, const int16_t *end)
 *
 * The filter of 19 taps the other way round: each window adds its share to the next samples.  l1 to l9 are what the next
 * nine have already.  Every second window only counts in the middle, for one sample.  All registers are in use but for
 * gp, sp, k0 and k1.
 * x: the window, later its share with the greatest number	m0-m3: its other shares
 * low, high: the low pass and the high pass			c0-c4, fade, bass, loud: numbers
 */
#define l1	$16
#define l2	$17
#define l3	$18
#define l4	$19
#define l5	$20
#define l6	$21
#define l7	$22
#define l8	$23
#define l9	$30
#define c0	$8
#define c1	$9
#define c2	$10
#define c3	$11
#define c4	$12
#define fade	$13
#define bass	$14
#define loud	$15
#define from	$24
#define stop	$5
#define to	$6
#define low	$7
#define high	$3
#define x	$2
#define m0	$1
#define m1	$25
#define m2	$4
#define m3	$31

	.align	4
	.globl	sound_filter
	.ent	sound_filter
sound_filter:
	lw	from, E_FROM($4)
	beq	from, stop, 4f
	nop
	addiu	sp, sp, -48
	sw	$16, 0(sp)
	sw	$17, 4(sp)
	sw	$18, 8(sp)
	sw	$19, 12(sp)
	sw	$20, 16(sp)
	sw	$21, 20(sp)
	sw	$22, 24(sp)
	sw	$23, 28(sp)
	sw	$30, 32(sp)
	sw	$31, 36(sp)
	sw	$4, 40(sp)
	sw	stop, E_FROM($4)
	lw	to, E_TO($4)
	lw	low, E_FILTER($4)
	lw	high, E_FILTER + 4($4)
	lw	l1, E_LATER($4)
	lw	l2, E_LATER + 4($4)
	lw	l3, E_LATER + 8($4)
	lw	l4, E_LATER + 12($4)
	lw	l5, E_LATER + 16($4)
	lw	l6, E_LATER + 20($4)
	lw	l7, E_LATER + 24($4)
	lw	l8, E_LATER + 28($4)
	lw	l9, E_LATER + 32($4)
	li	c0, 243
	li	c1, -637
	li	c2, 1353
	li	c3, -3016
	li	c4, 10249
	li	fade, E_FADE
	li	bass, E_BASS
	li	loud, E_LOUD

	.align	4
1:	lh	x, 2(from)
	sra	m2, low, 13
	mul	m0, x, c0
	mul	m1, x, c1
	addu	l1, l1, m0		/* the sample; then the low pass */
	sra	l1, l1, 14
	subu	l1, l1, m2
	mul	l1, l1, fade
	mul	m2, x, c2
	mul	m3, x, c3
	mul	x, x, c4
	addu	low, low, l1
	addu	l1, l2, m1		/* the next nine */
	addu	l2, l3, m2
	addu	l3, l4, m3
	addu	l4, l5, x
	lh	l5, 0(from)
	addiu	from, from, 4
	sll	l5, l5, 14
	addu	l4, l4, l5
	addu	l5, l6, x
	addu	l6, l7, m3
	addu	l7, l8, m2
	addu	l8, l9, m1
	move	l9, m0
	sra	x, low, 13		/* the high pass */
	sra	m0, high, 14
	subu	x, x, m0
	mul	m0, x, bass
	mul	x, x, loud
	addu	high, high, m0
	addiu	x, x, 128
	sra	x, x, 8
	sll	m0, x, 16
	sra	m0, m0, 16
	bne	m0, x, 3f
	sh	x, 0(to)
2:	sh	x, 2(to)
	bne	from, stop, 1b
	addiu	to, to, 4

	lw	$4, 40(sp)
	lw	$31, 36(sp)
	sw	to, E_TO($4)
	sw	low, E_FILTER($4)
	sw	high, E_FILTER + 4($4)
	sw	l1, E_LATER($4)
	sw	l2, E_LATER + 4($4)
	sw	l3, E_LATER + 8($4)
	sw	l4, E_LATER + 12($4)
	sw	l5, E_LATER + 16($4)
	sw	l6, E_LATER + 20($4)
	sw	l7, E_LATER + 24($4)
	sw	l8, E_LATER + 28($4)
	sw	l9, E_LATER + 32($4)
	lw	$16, 0(sp)
	lw	$17, 4(sp)
	lw	$18, 8(sp)
	lw	$19, 12(sp)
	lw	$20, 16(sp)
	lw	$21, 20(sp)
	lw	$22, 24(sp)
	lw	$23, 28(sp)
	lw	$30, 32(sp)
	jr	$31
	addiu	sp, sp, 48
4:	jr	$31
	nop

	/* too loud: 32767 or -32768 */
3:	sra	x, x, 31
	xori	x, x, 0x7fff
	b	2b
	sh	x, 0(to)
	.end	sound_filter
