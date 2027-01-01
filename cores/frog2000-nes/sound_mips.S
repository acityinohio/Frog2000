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
 * void sound_late(struct ears *, int32_t clock)
 *
 * From event to event up to this clock.  An event is a turn of the frame counter or a write that waits in the list; before
 * each of them the walk makes the windows up to it.  The walk in turn goes from one change of a channel to the next.
 *
 * Everywhere:
 * at0-at4	when something happens to each channel		stop		now; in the walk: where it ends
 * last, level, sum, clocks, rest, flags	as in struct ears
 * In the walk:
 * share, out, limit, rate	as there			pulses		what they give to a window
 * per_clock	a number, below
 * soon1	the first of both pulses and stop		soon2		the first of noise and samples
 * x		the next of all five				other, v0, v1, at, ra	for a moment
 * At an event:
 * apu		nes.apu		list	the next write		now		behind this clock
 * dirty	something has changed that the channels have to be told
 * t1-t8, v0, v1, at, ra	for a moment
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
#define sum	$5
#define clocks	$6
#define rest	$7
#define flags	$12
/* the walk */
#define share	$4
#define out	$8
#define limit	$9
#define rate	$10
#define per_clock $11
#define pulses	$13
#define soon1	$14
#define soon2	$15
#define x	$24
#define other	$25
/* events */
#define t1	$4
#define apu	$8
#define list	$9
#define now	$10
#define dirty	$11
#define t2	$13
#define t3	$14
#define t4	$15
#define t5	$24
#define t6	$25

#define PER_CLOCK	33555		/* (x >> 9) * this >> 22 is x / E_CLOCK, if x is no longer than a window */

/* on the stack, behind what C may use */
#define SAVED_X		16
#define CLOCK		20		/* where all ends */
#define ENDS		24		/* not 0: this walk goes there */
#define BEFORE		28		/* the four lengths before this clock */
#define DIRTY		32
#define SAVED_AT	40		/* 3 words */
#define SAVED		52		/* 10 words */
#define FRAME		96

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
	.globl	sound_late
	.ent	sound_late
sound_late:
	addiu	sp, sp, -FRAME
	sw	$16, SAVED(sp)
	sw	$17, SAVED + 4(sp)
	sw	$18, SAVED + 8(sp)
	sw	$19, SAVED + 12(sp)
	sw	$20, SAVED + 16(sp)
	sw	$21, SAVED + 20(sp)
	sw	$22, SAVED + 24(sp)
	sw	$23, SAVED + 28(sp)
	sw	$30, SAVED + 32(sp)
	sw	$31, SAVED + 36(sp)
	sw	$5, CLOCK(sp)
	sw	$0, DIRTY(sp)
	move	ears, $4
	/* also behind C that was called for an event */
load:	lw	apu, E_APU(ears)
	lw	at0, E_AT(ears)
	lw	at1, E_AT + 4(ears)
	lw	at2, E_AT + 8(ears)
	lw	at3, E_AT + 12(ears)
	lw	at4, E_AT + 16(ears)
	lw	stop, E_END(ears)
	lw	last, E_LAST(ears)
	lw	level, E_LEVEL(ears)
	lw	sum, E_SUM(ears)
	lw	clocks, E_CLOCKS(ears)
	lw	rest, E_REST(ears)
	lw	flags, E_FLAGS(ears)
	lw	list, E_LIST(ears)
	lw	now, A_NOW(apu)
	b	writes
	lw	dirty, DIRTY(sp)

	/* ---- the walk: C has worked on the windows before x.  What it does not keep is loaded again */
back:	lw	flags, E_FLAGS(ears)
	lw	x, SAVED_X(sp)
	lw	last, E_LAST(ears)
	li	other, 1
	andi	flags, flags, E_NOISE_RUNS | E_TRIANGLE_RUNS
	/* here with other = 0 it begins */
walk:	lw	v0, E_PULSES(ears)
	lw	out, E_OUT(ears)
	lw	limit, E_LIMIT(ears)
	sll	v0, v0, 1
	addu	v0, v0, ears
	lh	pulses, E_PULSE_CURVE(v0)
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
	lw	share, E_SHARE(ears)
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
	/* and so are others, in which nothing happens: v0 + 1 */
	lw	v1, E_WINDOWS(ears)
	bnez	flags, runs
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
	beqz	v0, end_of_slope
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
	bne	x, at3, sample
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

	/* a step of the sample channel */
sample:	lw	v0, E_SPAN + 16(ears)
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
	li	at, E_LEVEL_SAMPLES
	sb	v0, E_VOLUME(ears)
	b	louder
	mul	at, at, v1

	/* the last bit of a byte: is there another one?  If not, due[] has to say when the timer begins anew */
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
1:	subu	v0, at4, stop
	sra	v0, v0, 9
	lui	at, 0x26e9			/* 1 / 125 */
	ori	at, at, 0x78d5
	mul	v0, v0, at
	lw	at, E_APU(ears)
	lw	ra, E_ERA(ears)
	lw	at, A_NOW(at)
	addu	v0, v0, ra
	addu	v0, v0, at
	sw	v0, E_DUE + 16(ears)
	b	2b
	li	at4, -1

	/* the triangle has come to one of its ends: two steps of the same height, and then the other way */
end_of_slope:
	subu	at, $0, at
	b	next
	sw	at, E_SLOPE(ears)

	/* a window in which a pulse had an edge, or with noise or a triangle that run.  other: what the pulses give to the
	 * next one */
split:	andi	v0, flags, E_TRIANGLE_RUNS
	bnez	v0, in_c
	andi	v0, flags, E_SPLIT_PULSES
	beqz	v0, 1f
	lw	v1, E_PULSES(ears)
	lw	v0, E_PULSE_SUM(ears)
	sll	v1, v1, 1
	addu	v1, v1, ears
	sll	v0, v0, 10
	multu	v0, share
	lh	other, E_PULSE_CURVE(v1)
	mfhi	v0
	curve	pulses, v0, E_PULSE_CURVE, v1, ra
1:	andi	flags, flags, E_NOISE_RUNS
	beqz	flags, others
	lw	rest, E_NOISE(ears)
	/* The noise runs: noise_runs_for() for the clocks of this window that it has not done yet.  rest: the noise, clocks:
	 * how old its step is then, v1: so many steps end before, v0: what the window before had of the first one */
	lw	v0, E_DONE + 4(ears)
	lw	at, E_GONE(ears)
	lw	v1, E_BY + 4(ears)
	addu	clocks, clocks, v0
	subu	clocks, clocks, at
	mul	v1, clocks, v1
	andi	at, rest, 1
	movn	v0, $0, at
	li	ra, 1
	slt	at, clocks, $0
	srl	v1, v1, 16
	movn	v1, $0, at
	lw	at, E_TAP(ears)
	sllv	ra, ra, v1
	addiu	ra, ra, -1
	srlv	at, rest, at
	xor	at, at, rest
	and	at, at, ra
	and	ra, ra, rest
	sll	at, at, 15
	srlv	rest, rest, v1
	srlv	at, at, v1
	addu	ra, ra, ears
	or	rest, rest, at
	lbu	ra, E_ONES(ra)
	lw	at, E_RUNS + 4(ears)
	sw	rest, E_NOISE(ears)
	subu	ra, v1, ra			/* so many of these steps are heard */
	mul	ra, ra, at
	mul	v1, v1, at
	subu	clocks, clocks, v1
	sw	clocks, E_DONE + 4(ears)
	subu	ra, ra, v0
	andi	v1, rest, 1
	lw	at, E_NOISE_WEIGHT(ears)
	movn	clocks, $0, v1
	addu	ra, ra, clocks			/* and the beginning of the one that goes on */
	mul	ra, ra, at
	sw	$0, E_GONE(ears)
	b	others
	addu	sum, sum, ra

	/* ---- The noise runs, and nothing else happens in v0 / rate + 1 windows.  Of the following registers the walk gets
	 * those back that it wants to keep.
	 * done: clocks of the step under way	part: the same if it is heard, else 0	bits: the noise
	 * period, by, weight, tap: as in struct ears, those of the noise		most: clocks of most windows
	 * to_next: where the next window has its first clock, less E_CLOCK		less: what a window adds to it
	 * whole: sum of a window without the noise	usual: its share		final: the place of the last one */
#define most	$6
#define to_next	$7
#define final	$9
#define done	$10
#define part	$11
#define bits	$12
#define period	$14
#define by	$15
#define weight	$24
#define tap	$16
#define less	$17
#define whole	$21
#define usual	$22
	/* x lies a whole number of clocks behind that place, and it is less than one behind the beginning of this window */
runs:	addu	at, v0, rate
	srl	ra, at, 9
	lui	v1, 0x1062
	ori	v1, v1, 0x4dd3			/* 2^35 / 125 */
	multu	ra, v1
	ori	v1, $0, E_CLOCK
	sw	x, SAVED_X(sp)
	sw	at0, SAVED_AT(sp)
	mfhi	ra
	srl	ra, ra, 3
	mul	ra, ra, v1
	subu	to_next, at, ra
	subu	to_next, to_next, v1
	/* no more windows than there is room for: v1 + 1 */
	lw	at, E_WINDOWS(ears)
	subu	ra, limit, out
	multu	v0, at
	srl	ra, ra, 1
	sw	at1, SAVED_AT + 4(sp)
	sw	stop, SAVED_AT + 8(sp)
	mfhi	v1
	srl	v1, v1, 20
	sltu	at, ra, v1
	movn	v1, ra, at
	mul	at, v1, rate
	sll	v1, v1, 1
	addu	final, out, v1
	addu	last, last, at
	sw	last, E_LAST(ears)
	lw	bits, E_NOISE(ears)
	lw	done, E_DONE + 4(ears)
	lw	most, E_MOST(ears)
	andi	at, bits, 1
	move	part, done
	movn	part, $0, at
	lw	period, E_RUNS + 4(ears)
	lw	by, E_BY + 4(ears)
	lw	weight, E_NOISE_WEIGHT(ears)
	lw	tap, E_TAP(ears)
	lw	less, E_LESS(ears)
	lw	usual, E_OVER(ears)
	mul	whole, level, most

	/* as in noise_runs_for() and window_begins() */
fresh:	addu	to_next, to_next, less
	bgez	to_next, shorter
	move	sum, whole
	move	share, usual
steps:	addu	v0, done, most
	bltz	v0, none
	mul	v1, v0, by
	srl	v1, v1, 16			/* so many steps end in this window */
counted:
	mul	at, v1, period
	li	ra, 1
	sllv	ra, ra, v1
	addiu	ra, ra, -1
	subu	done, v0, at
	and	v0, bits, ra
	addu	v0, v0, ears
	lbu	v0, E_ONES(v0)
	srlv	at, bits, tap
	xor	at, at, bits
	subu	v0, v1, v0			/* and so many of them are heard */
	mul	v0, v0, period
	and	at, at, ra
	sll	at, at, 15
	srlv	at, at, v1
	srlv	bits, bits, v1
	or	bits, bits, at
	subu	v0, v0, part			/* but not what the first one had in the window before */
	andi	at, bits, 1
	move	part, done
	movn	part, $0, at
	addu	v0, v0, part			/* and the beginning of the one that goes on */
	mul	v0, v0, weight
	addu	sum, sum, v0
	multu	sum, share
	mfhi	v0
	curve	at, v0, E_OTHER_CURVE, v1, ra
	addu	at, at, pulses
	sh	at, 0(out)
	bne	out, final, fresh
	addiu	out, out, 2

	lw	last, E_LAST(ears)
	sw	done, E_DONE + 4(ears)
	lw	rate, E_RATE(ears)			/* where done was */
	lw	x, SAVED_X(sp)
	lw	at0, SAVED_AT(sp)
	addu	last, last, rate
	lw	at1, SAVED_AT + 4(sp)
	lw	stop, SAVED_AT + 8(sp)
	sw	bits, E_NOISE(ears)
	sltu	v0, last, x
	beqz	v0, 1f
	lw	limit, E_LIMIT(ears)
	/* there was no room for more: the filter, and then on */
	sw	last, E_LAST(ears)
	lw	$25, E_FLUSH(ears)
	jalr	$25
	sw	out, E_OUT(ears)
	lw	v0, E_PULSES(ears)
	lw	out, E_OUT(ears)
	lw	limit, E_LIMIT(ears)
	sll	v0, v0, 1
	addu	v0, v0, ears
	lh	pulses, E_PULSE_CURVE(v0)
	lw	x, SAVED_X(sp)
	lw	rate, E_RATE(ears)
	subu	v0, x, last
	b	runs
	addiu	v0, v0, -1
1:	sltu	v0, out, limit
	beqz	v0, full
	nop
	sw	last, E_LAST(ears)
	b	back
	sw	out, E_OUT(ears)

shorter:
	lw	share, E_OVER + 4(ears)		/* a clock less than most: as if the step was younger by it */
	ori	at, $0, E_CLOCK
	subu	sum, sum, level
	addiu	done, done, -1
	b	steps
	subu	to_next, to_next, at
none:	b	counted				/* the timer still counts a longer period */
	move	v1, $0
#undef most
#undef to_next
#undef final
#undef done
#undef part
#undef bits
#undef period
#undef by
#undef weight
#undef tap
#undef less
#undef whole
#undef usual

	/* ---- what C does */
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
	lw	$25, E_STILL(ears)
	addiu	$5, v0, 1
	jalr	$25
	move	$4, at
	b	back
	nop
in_c:	sw	x, SAVED_X(sp)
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

	/* ---- the walk has come to its end: an event, or nothing more to do */
	.align	4
leave:	lw	v0, ENDS(sp)
	sw	out, E_OUT(ears)
	bnez	v0, finished
	sw	share, E_SHARE(ears)
	lw	apu, E_APU(ears)
	lw	list, E_LIST(ears)
	lwl	v0, A_LENGTH + 3(apu)
	lw	now, A_NOW(apu)
	lwr	v0, A_LENGTH(apu)
	lw	v1, A_SEQ_RESET(apu)
	lw	t1, E_TURN(ears)
	sw	v0, BEFORE(sp)
	beq	v1, now, restart
	lw	v0, A_SEQ_FROM(apu)
	lhu	t2, 0(t1)
	move	dirty, $0
	addu	v0, v0, t2
	slt	v0, v0, now
	beqz	v0, writes
	lhu	t2, 2(t1)
	/* turn(): the frame counter does what is in t2 */
	lbu	v0, A_SEQ_STEP(apu)
	addiu	t1, t1, 4
	andi	v1, t2, E_END_OF_TURN
	beqz	v1, 1f
	addiu	v0, v0, 1
	move	v0, $0
	addiu	t1, t1, -20
	sw	now, A_SEQ_FROM(apu)
1:	sb	v0, A_SEQ_STEP(apu)
turned:	andi	v0, t2, E_QUARTER
	beqz	v0, writes
	sw	t1, E_TURN(ears)

	/* quarter(): three envelopes, the linear counter */
	li	dirty, 1
	move	t3, apu
	bal	envelope
	move	t4, apu
	addiu	t3, apu, 1
	bal	envelope
	addiu	t4, apu, 4
	addiu	t3, apu, 3
	bal	envelope
	addiu	t4, apu, 12
	lbu	v0, A_START + 2(apu)
	lbu	at, 8(apu)
	lbu	v1, A_VOLUME + 2(apu)
	bnez	v0, 1f
	andi	t5, at, 0x7f
	sltu	v0, $0, v1
	subu	t5, v1, v0
1:	andi	at, at, 0x80
	bnez	at, 1f
	sb	t5, A_VOLUME + 2(apu)
	sb	$0, A_START + 2(apu)
1:	andi	v0, t2, E_HALF
	beqz	v0, writes
	li	t3, 3

	/* half(): the lengths count, if bit 5 (triangle: 7) of the first register does not say no */
1:	addu	t4, apu, t3
	sll	v0, t3, 2
	addu	v0, v0, apu
	lbu	v1, A_LENGTH(t4)
	lbu	v0, 0(v0)
	xori	at, t3, 2
	sltiu	at, at, 1
	sll	at, at, 1
	srlv	v0, v0, at
	andi	v0, v0, 0x20
	sltu	at, $0, v1
	movn	at, $0, v0
	subu	v1, v1, at
	sb	v1, A_LENGTH(t4)
	bnez	t3, 1b
	addiu	t3, t3, -1
	/* and the sweeps */
	li	t3, 1
1:	bal	target
	addu	t4, apu, t3
	lbu	t5, A_SWEEP(t4)
	lbu	t6, A_SWEEP_NEW(t4)
	andi	v0, t1, 0x80
	movz	at, $0, v0
	andi	v0, t1, 7
	movz	at, $0, v0
	movn	at, $0, t5
	beqz	at, 2f
	sll	v0, t3, 1
	addu	v0, v0, apu
	sh	v1, A_PERIOD(v0)
2:	srl	v1, t1, 4
	andi	v1, v1, 7
	addiu	v0, t5, -1
	movz	v0, v1, t5
	movn	v0, v1, t6
	sb	$0, A_SWEEP_NEW(t4)
	sb	v0, A_SWEEP(t4)
	bnez	t3, 1b
	addiu	t3, t3, -1

	/* written(): what the program wrote in this clock */
writes:	lw	v0, 0(list)
	srl	v1, v0, 13
	addiu	v1, v1, 1
	bne	v1, now, settle
	srl	t5, v0, 8
	andi	t5, t5, 31			/* the register */
	sltiu	at, t5, 16
	beqz	at, special
	addiu	list, list, 4
	addu	at, apu, t5
	sb	v0, 0(at)
	andi	v0, v0, 0xff
	srl	t3, t5, 2			/* its channel */
	andi	t5, t5, 3
	li	dirty, 1
	addiu	v1, t5, -3
	beqz	v1, begun
	addu	t4, apu, t3
	sltiu	at, t3, 2
	beqz	at, writes
	addiu	v1, t5, -1
	bltz	v1, writes
	addu	at, t4, t3
	beqz	v1, 1f
	nop
	b	writes				/* 4002, 4006: the lower 8 bits of the period */
	sb	v0, A_PERIOD(at)
1:	b	writes				/* 4001, 4005: the sweep */
	sb	dirty, A_SWEEP_NEW(t4)

	/* 4003, 4007, 400B, 400F */
begun:	sltiu	at, t3, 2
	beqz	at, 1f
	andi	v1, v0, 7
	addu	at, t4, t3
	bal	pulse_now
	sb	v1, A_PERIOD + 1(at)
	sb	$0, A_STEP(t4)
	li	at, -1
	sw	at, E_KEY(t1)
1:	sb	dirty, A_START(t4)
	lbu	v1, 0x15(apu)
	srlv	v1, v1, t3
	andi	v1, v1, 1
	beqz	v1, writes
	lbu	v1, A_LENGTH(t4)
	addu	at, sp, t3
	lbu	at, BEFORE(at)
	bne	at, v1, writes
	lw	at, E_LENGTHS(ears)
	srl	v0, v0, 3
	addu	at, at, v0
	lbu	v1, 0(at)
	b	writes
	sb	v1, A_LENGTH(t4)

	/* 4011, and a byte of a sample if the channel plays; C does the others */
special:
	li	at, 0x11
	bne	t5, at, 1f
	li	at, E_BYTE
	sb	v0, 0x11(apu)
	lbu	v1, E_VOLUME(ears)
	andi	v0, v0, 0x7f
	sb	v0, E_VOLUME(ears)
	subu	v0, v0, v1
	li	at, E_LEVEL_SAMPLES
	mul	v0, v0, at
	addu	level, level, v0
	mul	v0, v0, rest
	b	writes
	addu	sum, sum, v0
1:	bne	t5, at, 1f
	addiu	at, at4, 1
	beqz	at, 1f
	li	at, 1
	sb	v0, E_BUFFER(ears)
	b	writes
	sb	at, E_FULL(ears)
1:	li	dirty, 1
	lw	$25, E_RARE(ears)
	b	in_c_2
	move	$4, v0

	/* ---- what the channels have to be told.  First the pulses: t3 */
told_by_c:
	lw	$25, E_TELL(ears)
	move	dirty, $0
in_c_2:	sw	at0, E_AT(ears)
	sw	at1, E_AT + 4(ears)
	sw	at2, E_AT + 8(ears)
	sw	at3, E_AT + 12(ears)
	sw	at4, E_AT + 16(ears)
	sw	stop, E_END(ears)
	sw	last, E_LAST(ears)
	sw	level, E_LEVEL(ears)
	sw	sum, E_SUM(ears)
	sw	clocks, E_CLOCKS(ears)
	sw	rest, E_REST(ears)
	sw	flags, E_FLAGS(ears)
	sw	dirty, DIRTY(sp)
	jalr	$25
	sw	list, E_LIST(ears)
	b	load
	nop

settle:	beqz	dirty, events
	li	t3, 0
a_pulse:
	bal	target
	addu	t4, apu, t3
	sll	v1, t3, 2
	addu	t1, v1, ears
	addu	v1, v1, apu
	lbu	t5, 0(v1)
	lbu	t6, A_VOLUME(t4)
	lbu	v1, A_LENGTH(t4)
	andi	t2, t5, 0x10
	andi	ra, t5, 15
	movn	t6, ra, t2
	movz	t6, $0, at
	movz	t6, $0, v1			/* its volume, or 0 if it is not heard */
	srl	t5, t5, 6			/* its form */
	sll	v1, t5, 4
	sll	v0, v0, 8
	or	v0, v0, v1
	or	v0, v0, t6
	lw	v1, E_KEY(t1)
	beq	v1, v0, 3f
	xor	at, v1, v0
	sw	v0, E_KEY(t1)
	sltiu	at, at, 16
	andi	v1, v1, 15
	movz	at, $0, v1
	movz	at, $0, t6
	beqz	at, anew
	lw	v0, E_JUMP(t1)
	/* only the volume is another one */
	slt	v1, v0, $0			/* it is high now: louder by t2 */
	addu	t2, t6, v0
	movz	t2, $0, v1
	subu	at, $0, t6
	movz	at, t6, v1
	sw	at, E_JUMP(t1)
pulses_by:				/* both together get louder by t2 */
	beqz	t2, 3f
	andi	v0, flags, E_SPLIT_PULSES
	lw	v1, E_PULSES(ears)
	bnez	v0, 1f
	lw	at, E_PULSE_SUM(ears)
	mul	at, v1, clocks
	ori	flags, flags, E_SPLIT_PULSES
1:	addu	v1, v1, t2
	mul	v0, t2, rest
	sw	v1, E_PULSES(ears)
	addu	at, at, v0
	sw	at, E_PULSE_SUM(ears)
3:	beqz	t3, a_pulse
	li	t3, 1

	/* the triangle.  Here only if it goes on with another period, and runs neither before nor then */
	lbu	v0, 0x0b(apu)
	lbu	v1, 0x0a(apu)
	lbu	t1, A_LENGTH + 2(apu)
	andi	v0, v0, 7
	lbu	at, A_VOLUME + 2(apu)
	sll	v0, v0, 8
	or	v0, v0, v1
	movz	at, $0, t1
	sltu	at, $0, at
	sll	at, at, 12
	addiu	v0, v0, 1
	or	v0, v0, at
	lw	v1, E_KEY + 8(ears)
	beq	v0, v1, 1f
	addiu	t1, v0, -(0x1000 + E_TRIANGLE_RUNS_TO + 1)
	addiu	t2, v1, -(0x1000 + E_TRIANGLE_RUNS_TO + 1)
	sltiu	t1, t1, 0x1000
	sltiu	t2, t2, 0x1000
	and	t1, t1, t2
	beqz	t1, told_by_c
	andi	v1, v0, 0xfff
	ori	at, $0, E_CLOCK
	sw	v0, E_KEY + 8(ears)
	mul	at, at, v1
	sw	v1, E_PERIOD + 8(ears)
	sw	at, E_SPAN + 8(ears)

	/* the noise.  Here only if nothing but its volume is another one, and it does not run */
1:	lbu	v0, 0x0e(apu)
	lbu	v1, 0x0c(apu)
	lbu	t1, A_VOLUME + 3(apu)
	lbu	t2, A_LENGTH + 3(apu)
	andi	t3, v1, 0x10
	andi	v1, v1, 15
	movn	t1, v1, t3
	movz	t1, $0, t2
	andi	v0, v0, 0x8f
	sll	v0, v0, 4
	or	v0, v0, t1
	lw	v1, E_KEY + 12(ears)
	beq	v0, v1, events
	xor	at, v0, v1
	sltiu	at, at, 16
	andi	t2, v1, 15
	movz	at, $0, t2
	movz	at, $0, t1
	andi	t2, flags, E_NOISE_RUNS
	movn	at, $0, t2
	beqz	at, told_by_c
	subu	v1, v0, v1
	sw	v0, E_KEY + 12(ears)
	li	at, E_LEVEL_NOISE
	mul	t1, t1, at
	lw	v0, E_NOISE(ears)
	andi	v0, v0, 1
	sw	t1, E_NOISE_WEIGHT(ears)
	bnez	v0, events
	mul	v1, v1, at
	addu	level, level, v1
	mul	v1, v1, rest
	addu	sum, sum, v1

	/* ---- the next event: turn_at(), or a write, or the end */
events:	lw	v0, 0(list)
	lw	t1, E_TURN(ears)
	lw	v1, A_SEQ_FROM(apu)
	lhu	t2, 0(t1)
	lw	t3, A_SEQ_RESET(apu)
	srl	v0, v0, 13
	addu	v1, v1, t2
	slt	at, v1, now
	movn	v1, now, at
	addiu	t3, t3, -1
	slt	at, t3, v1
	movn	v1, t3, at
	slt	at, v0, v1
	movn	v1, v0, at
	lw	v0, CLOCK(sp)
	addiu	v1, v1, 1
	sw	list, E_LIST(ears)
	slt	at, v0, v1
	movn	v1, v0, at
	sw	at, ENDS(sp)
	subu	v0, v1, now
	sw	v1, A_NOW(apu)
	ori	at, $0, E_CLOCK
	mul	v0, v0, at
	move	other, $0
	b	walk
	addu	stop, stop, v0

	/* a pulse begins to sound, or ends, or has another period or form.  v0: its old jump */
anew:	slt	v1, v0, $0
	movz	v0, $0, v1			/* louder by v0 */
	bal	pulse_now
	sll	v1, t3, 1
	addu	at, t4, t3
	lhu	at, A_PERIOD(at)
	addiu	at, at, 1
	sll	at, at, 1
	beqz	t6, 2f
	sw	at, E_PERIOD(t1)
	lw	v1, E_ERA(ears)
	subu	t2, t2, now
	subu	t2, t2, v1
	ori	v1, $0, E_CLOCK
	mul	t2, t2, v1
	addu	t2, t2, stop			/* then its timer begins anew */
	mul	at, at, v1			/* and so long a step is */
	sll	t5, t5, 3
	lui	v1, 0x0604			/* so many steps of 8 it is high */
	ori	v1, v1, 0x0201
	srlv	v1, v1, t5
	andi	v1, v1, 7
	mul	v1, v1, at
	lui	ra, 0xf91e			/* waves[] */
	ori	ra, ra, 0x0602
	srlv	ra, ra, t5
	andi	ra, ra, 0xff
	sll	t5, ra, 8
	or	ra, ra, t5
	lbu	t5, A_STEP(t4)
	srlv	ra, ra, t5
	sll	t5, at, 3
	sw	t5, E_BOTH(t1)
	subu	t5, t5, v1
	sw	v1, E_WAIT(t1)			/* it gets high next, for v1 */
	andi	v1, ra, 1
	beqz	v1, 1f
	nop
	nor	ra, ra, $0			/* no, it is, and gets low */
	sw	t5, E_WAIT(t1)
	addu	v0, v0, t6
	subu	t6, $0, t6
1:	sw	t6, E_JUMP(t1)
	subu	t5, $0, ra			/* the first 1 in ra: in how many steps? */
	and	t5, t5, ra
	clz	t5, t5
	li	v1, 30
	subu	t5, v1, t5
	mul	at, at, t5
	addu	at, at, t2
	movz	at0, at, t3
	movn	at1, at, t3
	b	pulses_by
	move	t2, v0
2:	li	at, -1				/* it rests */
	sw	$0, E_JUMP(t1)
	movz	at0, at, t3
	movn	at1, at, t3
	b	pulses_by
	move	t2, v0

	/* a write to 4017 begins to work */
restart:
	lbu	v0, 0x17(apu)
	lbu	v1, A_SEQ_AGAIN(apu)
	sw	now, A_SEQ_FROM(apu)
	sb	$0, A_SEQ_STEP(apu)
	andi	v0, v0, 0x80
	sb	v0, A_SEQ_MODE(apu)
	lw	t1, E_TURNS(ears)
	lui	at, E_NEVER >> 16
	ori	at, at, E_NEVER & 0xffff
	addiu	t2, now, 2
	movn	at, t2, v1
	sw	at, A_SEQ_RESET(apu)
	sb	$0, A_SEQ_AGAIN(apu)
	move	dirty, $0
	beqz	v0, turned
	move	t2, $0
	addiu	t1, t1, 20
	b	turned
	li	t2, E_QUARTER | E_HALF

	/* the envelope in t3, with the register in t4 */
envelope:
	lbu	v0, A_START(t3)
	lbu	v1, 0(t4)
	lbu	at, A_DIVIDER(t3)
	lbu	t5, A_VOLUME(t3)
	bnez	v0, 2f
	andi	t6, v1, 15
	bnez	at, 1f
	addiu	at, at, -1
	move	at, t6
	bnez	t5, 1f
	addiu	t5, t5, -1
	sll	t5, v1, 26			/* it begins anew if bit 5 says so */
	sra	t5, t5, 31
	andi	t5, t5, 15
1:	sb	at, A_DIVIDER(t3)
	jr	ra
	sb	t5, A_VOLUME(t3)
2:	move	at, t6
	li	t5, 15
	b	1b
	sb	$0, A_START(t3)

	/* target() of the pulse t3: v1; its period: v0; its register: t1; at: not 0 if it can be heard with that */
target:	sll	v0, t3, 1
	addu	v0, v0, apu
	sll	v1, t3, 2
	addu	v1, v1, apu
	lhu	v0, A_PERIOD(v0)
	lbu	t1, 1(v1)
	andi	v1, t1, 7
	srlv	v1, v0, v1
	andi	at, t1, 8
	beqz	at, 1f
	sltiu	at, t3, 1
	addu	at, at, v1
	subu	at, v0, at
	slt	v1, at, $0
	movn	at, $0, v1
	subu	v1, at, v0
1:	addu	v1, v1, v0
	sltiu	at, v1, 0x800
	sltiu	t5, v0, 8
	jr	ra
	movn	at, $0, t5

	/* pulse_now() of the pulse t3, which has t4 = apu + t3.  Gives t1 = ears + 4 t3, t2 = due[]; at, v1 are lost */
pulse_now:
	sll	t1, t3, 2
	addu	t1, t1, ears
	lw	v1, E_ERA(ears)
	lw	t2, E_DUE(t1)
	addu	v1, v1, now
	subu	v1, v1, t2
	bltz	v1, 1f
	lw	at, E_PERIOD(t1)
	divu	$0, v1, at
	mflo	v1
	addiu	v1, v1, 1
	mul	at, at, v1
	addu	t2, t2, at
	sw	t2, E_DUE(t1)
	lbu	at, A_STEP(t4)
	addu	at, at, v1
	andi	at, at, 7
	sb	at, A_STEP(t4)
1:	jr	ra
	nop

	/* ---- all is done up to CLOCK.  Times count from the beginning of the window under way again: shift() */
finished:
	addiu	v0, last, 1
	subu	v0, v0, rate
	addiu	v1, at0, 1
	subu	at, at0, v0
	movn	at0, at, v1
	addiu	v1, at1, 1
	subu	at, at1, v0
	movn	at1, at, v1
	addiu	v1, at2, 1
	subu	at, at2, v0
	movn	at2, at, v1
	addiu	v1, at3, 1
	subu	at, at3, v0
	movn	at3, at, v1
	addiu	v1, at4, 1
	subu	at, at4, v0
	movn	at4, at, v1
	subu	stop, stop, v0
	subu	last, last, v0
	li	at, -1
	sw	at, E_STEPPED(ears)
	sw	at0, E_AT(ears)
	sw	at1, E_AT + 4(ears)
	sw	at2, E_AT + 8(ears)
	sw	at3, E_AT + 12(ears)
	sw	at4, E_AT + 16(ears)
	sw	stop, E_END(ears)
	sw	last, E_LAST(ears)
	sw	level, E_LEVEL(ears)
	sw	sum, E_SUM(ears)
	sw	clocks, E_CLOCKS(ears)
	sw	rest, E_REST(ears)
	sw	flags, E_FLAGS(ears)
	lw	$16, SAVED(sp)
	lw	$17, SAVED + 4(sp)
	lw	$18, SAVED + 8(sp)
	lw	$19, SAVED + 12(sp)
	lw	$20, SAVED + 16(sp)
	lw	$21, SAVED + 20(sp)
	lw	$22, SAVED + 24(sp)
	lw	$23, SAVED + 28(sp)
	lw	$30, SAVED + 32(sp)
	lw	$31, SAVED + 36(sp)
	jr	ra
	addiu	sp, sp, FRAME
	.end	sound_late

#undef stop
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
