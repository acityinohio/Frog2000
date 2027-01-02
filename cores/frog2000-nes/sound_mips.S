/* SPDX-License-Identifier: MIT
 *
 * sound_mips.S: sound_late() of sound_fast.c, which has the same in C, says how it works and is the one to read first.
 * No source of an emulator was read for it.
 *
 * One function with everything in it that happens in most pictures: from event to event, the walk, noise that runs,
 * the filter, and at the end the new beginning of all times.  Its parts go over into each other by branches and short
 * calls, because they share their registers.  C does what is seldom, through pointers in struct ears (so this needs no
 * gp): a triangle that runs (over_c, tell), noise that begins to be heard again (tell), a write to 4010 and a byte for
 * a sample channel that rests (rare), and the chip in the cartridge (mixed).
 *
 * In here, with the names of sound_fast.c: walk() is "walk" to "leave"; sound_over() "over", "others", "more"; edge()
 * "inside" to "byte"; window_begins() "begins"; running() "runs"; sound_still() "still" and "quiet"; turn(), quarter()
 * and half() "leave" to "writes"; written() "writes" to "special"; pulse_set() "a_pulse" and "anew"; triangle_set()
 * and noise_set() behind them; turn_at() "events"; shift() and rebase() "finished"; sound_filter() "filter".
 *
 * Divisions by the length of a window are multiplications with a number that is rounded up; sound_fast.c has the
 * numbers, and test/sound_fast.c tries the places where they could be wrong.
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
 * uint32_t sound_late(struct ears *, int32_t clock, int32_t off): era
 *
 * From event to event up to this clock.  An event is a turn of the frame counter or a write that waits in the list;
 * before each of them the walk makes the windows up to it.  The walk in turn goes from one change of a channel to the
 * next.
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
#define BEGIN		36		/* the first sample */
#define SAVED_AT	40		/* 3 words */
#define SAVED		52		/* 10 words */
#define LINK		92		/* for filter */
#define EARS		96
#define LEFT		100		/* windows */
#define OFF		104		/* clocks: the picture is so long, if it is over */
#define FRAME		112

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
	sw	$6, OFF(sp)
	sw	$0, DIRTY(sp)
	lw	v0, E_SOUNDS($4)
	lw	v1, E_FIRST($4)
	lw	v0, 0(v0)
	move	ears, $4
	sll	v0, v0, 2
	addu	v1, v1, v0
	sw	v1, E_TO(ears)
	sw	v1, BEGIN(sp)
	/* also behind C that was called for an event */
load:	bal	fetch
	lw	apu, E_APU(ears)
	lw	list, E_LIST(ears)
	lw	now, A_NOW(apu)
	b	writes
	lw	dirty, DIRTY(sp)

	/* ---- the registers of the walk that do not stay as they are: into struct ears, and out of it */
keep:	sw	at0, E_AT(ears)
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
	jr	ra
	sw	flags, E_FLAGS(ears)
fetch:	lw	at0, E_AT(ears)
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
	jr	ra
	lw	flags, E_FLAGS(ears)

	/* ---- the walk.  Here behind something that used its registers */
back:	bal	fetch
	lw	x, SAVED_X(sp)
back2:	li	other, 1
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
	sltu	at, last, x
	beqz	at, begins
	subu	v0, last, x
	b	more
	nop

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
	addiu	out, out, 2
	/* and so are others, in which nothing happens: v0 + 1 */
more:	subu	v0, x, last
	blez	v0, room
	lw	v1, E_WINDOWS(ears)
	bnez	flags, runs
	addiu	v0, v0, -1
	multu	v0, v1
	srl	at, level, 10
	sll	at, at, 1
	addu	at, at, ears
	lh	ra, E_OTHER_CURVE + 2(at)
	mfhi	v0
	lh	at, E_OTHER_CURVE(at)
	srl	v0, v0, 20
	andi	v1, level, 1023
	subu	ra, ra, at
	mul	ra, ra, v1
	subu	v1, limit, out
	srl	v1, v1, 1			/* but at most so many + 1 in this buffer */
	sra	ra, ra, 10
	addu	at, at, ra
	sltiu	ra, v0, E_LONG - 1
	beqz	ra, still
	addu	at, at, pulses
many:	sltu	ra, v1, v0
	movn	v0, v1, ra
	addu	last, last, rate
	mul	v1, v0, rate
	sll	v0, v0, 1
	addu	v0, v0, out
	addu	last, last, v1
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

	/* a window in which a pulse had an edge, or with noise or a triangle that run.  other: what the pulses give to
	 * the next one */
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
	nop
	bal	noise_run
	nop
	lw	limit, E_LIMIT(ears)
	addu	sum, sum, v0
	b	others
	sw	$0, E_GONE(ears)

	/* noise_runs_for(), from E_GONE to clocks: what that adds to the sum of this window is v0 then.
	 * rest: the noise, clocks: how old its step is then, v1: so many steps end before, log1: 2 to this are the
	 * clocks of one.  They are lost, and at */
#define log1	$9
noise_run:
	lw	rest, E_NOISE(ears)
	lw	v0, E_DONE + 4(ears)
	lw	at, E_GONE(ears)
	lw	log1, E_NOISE_LOG(ears)
	addu	clocks, clocks, v0
	subu	clocks, clocks, at
	andi	at, rest, 1
	movn	v0, $0, at			/* the part before had that of the first step, if it is heard */
	slt	at, clocks, $0
	srlv	v1, clocks, log1
	movn	v1, $0, at
	xori	at, v1, 7
	sllv	at, rest, at
	andi	at, at, 127
	addu	at, at, ears
	lbu	at, E_ONES(at)
	subu	at, v1, at			/* so many of these steps are heard */
	sllv	at, at, log1
	subu	v0, at, v0
	sllv	at, v1, log1
	subu	clocks, clocks, at
	lw	at, E_TAP(ears)
	sw	clocks, E_DONE + 4(ears)
	srlv	at, rest, at
	xor	at, at, rest
	sll	at, at, 15
	or	rest, rest, at
	srlv	rest, rest, v1
	andi	rest, rest, 0x7fff
	andi	at, rest, 1
	movn	clocks, $0, at
	lw	at, E_NOISE_WEIGHT(ears)
	addu	v0, v0, clocks			/* and the beginning of the one that goes on */
	sw	rest, E_NOISE(ears)
	jr	ra
	mul	v0, v0, at
#undef log1

	/* ---- The noise runs, and nothing else happens in v0 / rate + 1 windows.  Of the following registers the walk
	 * gets those back that it wants to keep.
	 * done: clocks of the step under way	part: the same if it is heard, else 0	bits: the noise
	 * log: 2 to this are the clocks of a step		below: these clocks, less 1
	 * weight, tap: as in struct ears			most: clocks of most windows
	 * to_next: where the next window has its first clock, less E_CLOCK		less: what a window adds to it
	 * whole: sum of a window without the noise	usual: its share		final: the place of the last one */
#define most	$6
#define to_next	$7
#define final	$9
#define done	$10
#define part	$11
#define bits	$12
#define log	$14
#define below	$15
#define weight	$24
#define tap	$16
#define less	$17
#define whole	$21
#define usual	$22
	/* x lies a whole number of clocks behind that place, and that is less than one behind the beginning of this one */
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
	lw	bits, E_NOISE(ears)
	mfhi	v1
	srl	v1, v1, 20
	sltu	at, ra, v1
	movn	v1, ra, at
	mul	at, v1, rate
	addu	last, last, rate
	sll	v1, v1, 1
	addu	final, out, v1
	addu	last, last, at
	sw	last, E_LAST(ears)
	lw	done, E_DONE + 4(ears)
	lw	most, E_MOST(ears)
	andi	at, bits, 1
	move	part, done
	movn	part, $0, at
	lw	log, E_NOISE_LOG(ears)
	lw	weight, E_NOISE_WEIGHT(ears)
	li	below, 1
	sllv	below, below, log
	addiu	below, below, -1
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
	srlv	v1, v0, log			/* so many steps end in this window */
	and	done, v0, below
counted:
	xori	at, v1, 7
	sllv	at, bits, at
	andi	at, at, 127
	addu	at, at, ears
	lbu	v0, E_ONES(at)
	srlv	at, bits, tap
	xor	at, at, bits
	sll	at, at, 15
	or	bits, bits, at
	srlv	bits, bits, v1
	andi	bits, bits, 0x7fff
	subu	v0, v1, v0			/* and so many of them are heard */
	sllv	v0, v0, log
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

	sw	done, E_DONE + 4(ears)
	sw	bits, E_NOISE(ears)
	lw	limit, E_LIMIT(ears)
	lw	last, E_LAST(ears)
	lw	x, SAVED_X(sp)
	lw	at0, SAVED_AT(sp)
	lw	at1, SAVED_AT + 4(sp)
	li	flags, E_NOISE_RUNS
	sltu	v0, out, limit
	beqz	v0, full
	lw	stop, SAVED_AT + 8(sp)
	b	back2
	sw	out, E_OUT(ears)

shorter:
	lw	share, E_OVER + 4(ears)		/* a clock less than most: as if the step was younger by it */
	ori	at, $0, E_CLOCK
	subu	sum, sum, level
	addiu	done, done, -1
	b	steps
	subu	to_next, to_next, at
none:	move	done, v0			/* the timer still counts a longer period */
	b	counted
	move	v1, $0
#undef most
#undef to_next
#undef final
#undef done
#undef part
#undef bits
#undef log
#undef below
#undef weight
#undef tap
#undef less
#undef whole
#undef usual

	/* ---- the buffer is full: the filter, and then from the beginning */
full:	sw	x, SAVED_X(sp)
	bal	keep
	sw	out, E_OUT(ears)
	bal	filter
	nop
	lw	v1, E_FROM(ears)
	lw	out, E_OUT(ears)
	lhu	v0, 0(v1)			/* perhaps a window without a partner */
	lw	at, E_START(ears)
	sw	v1, E_BEFORE(ears)
	subu	out, out, v1
	sh	v0, 0(at)
	addu	out, out, at
	sw	at, E_FROM(ears)
	sw	out, E_DRY(ears)
	b	back
	sw	out, E_OUT(ears)

	/* ---- the next v0 + 1 windows are all at, and that is long: sound_still().  First so many that there are only
	 * such windows in the filter: 19, or 20 for an even number in the buffer */
still:	lbu	ra, E_HEARD(ears)
	bnez	ra, many
	sw	x, SAVED_X(sp)
	addu	last, last, rate
	mul	v1, v0, rate
	sh	at, E_OLD(ears)
	sw	$0, E_BEFORE(ears)
	bal	keep
	addu	last, last, v1
	lw	v1, E_FROM(ears)
	subu	v1, out, v1
	andi	v1, v1, 2
	xori	v1, v1, 2
	srl	ra, v1, 1
	subu	v0, v0, ra
	addiu	v0, v0, 1 - 19
	sw	v0, LEFT(sp)
	addu	v1, v1, out
	addiu	v1, v1, 2 * 19 - 2
1:	sh	at, 0(out)
	bne	out, v1, 1b
	addiu	out, out, 2
	b	quiet
	sw	out, E_OUT(ears)

	/* ---- a triangle that runs is for C */
in_c:	sw	x, SAVED_X(sp)
	sw	share, E_SHARE(ears)
	bal	keep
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
	sb	v1, A_PERIOD + 1(at)
	sll	t1, t3, 2
	bal	timer_now
	addu	t1, t1, ears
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
	addiu	at, t5, -0x11
	bnez	at, 1f
	addiu	at, t5, -0x15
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
	/* 4015: lengths_off() */
1:	bnez	at, 3f
	addiu	at, t5, -0x17
	sb	v0, 0x15(apu)
	li	dirty, 1
	li	t3, 3
1:	srlv	at, v0, t3
	andi	at, at, 1
	bnez	at, 2f
	addu	t4, apu, t3
	sb	$0, A_LENGTH(t4)
2:	bnez	t3, 1b
	addiu	t3, t3, -1
	b	writes
	nop
	/* 4017: counter_written() */
3:	bnez	at, 2f
	lbu	at, A_ODD(apu)
	sb	v0, 0x17(apu)
	addiu	v0, now, 2
	addu	at, at, v0
	andi	at, at, 1
	lw	v1, A_SEQ_RESET(apu)
	addu	v0, v0, at
	srl	at, v1, 28
	bnez	at, 1f				/* NEVER */
	li	at, 1
	beq	v0, v1, writes
	nop
	b	writes
	sb	at, A_SEQ_AGAIN(apu)
1:	b	writes
	sw	v0, A_SEQ_RESET(apu)
	/* a byte of a sample, if the channel plays */
2:	li	at, E_BYTE
	bne	t5, at, 1f
	addiu	at, at4, 1
	beqz	at, 2f
	li	at, 1
	sb	v0, E_BUFFER(ears)
	b	writes
	sb	at, E_FULL(ears)
1:	sltiu	at, t5, 0x12
	bnez	at, 2f
	addu	at, apu, t5
	b	writes				/* 4012, 4013 */
	sb	v0, 0(at)
	/* C does 4010, and a byte for a channel that rests */
2:	li	dirty, 1
	lw	$25, E_RARE(ears)
	b	in_c_2
	move	$4, v0

	/* ---- what the channels have to be told.  First the pulses: t3 */
told_by_c:
	lw	$25, E_TELL(ears)
	move	dirty, $0
in_c_2:	sw	dirty, DIRTY(sp)
	bal	keep
	sw	list, E_LIST(ears)
	jalr	$25
	nop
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

	/* the triangle: triangle_set().  C does it if it runs by itself, before or then.
	 * v0: its new key, v1: the old one; t3: it was going; t4: it goes; t5: its new period */
	lbu	v0, 0x0b(apu)
	lbu	v1, 0x0a(apu)
	lbu	t4, A_LENGTH + 2(apu)
	andi	v0, v0, 7
	lbu	at, A_VOLUME + 2(apu)
	sll	v0, v0, 8
	or	v0, v0, v1
	movz	at, $0, t4
	sltu	t4, $0, at
	addiu	t5, v0, 1
	sll	at, t4, 12
	or	v0, t5, at
	lw	v1, E_KEY + 8(ears)
	addiu	t1, ears, 8
	beq	v0, v1, the_noise
	srl	t3, v1, 12
	andi	at, v1, 0xfff
	sltiu	at, at, E_TRIANGLE_RUNS_TO + 1
	and	at, at, t3
	bnez	at, told_by_c
	sltiu	at, t5, E_TRIANGLE_RUNS_TO + 1
	and	at, at, t4
	bnez	at, told_by_c
	ori	t6, $0, E_CLOCK
	beqz	t3, 2f
	sw	v0, E_KEY + 8(ears)
	bnez	t4, 3f
	subu	at, at2, stop			/* it stops.  clocks_of(): when its timer begins anew */
	lw	t2, E_ERA(ears)
	lui	v1, 0x26e9
	ori	v1, v1, 0x78d5
	sra	at, at, 9
	mul	at, at, v1
	addu	t2, t2, now
	addu	t2, t2, at
	sw	t2, E_DUE + 8(ears)
	b	4f
	li	at2, -1
2:	bal	timer_now			/* it rested */
	nop
	beqz	t4, 4f
	lw	v1, E_ERA(ears)
	subu	t2, t2, now
	subu	t2, t2, v1
	mul	t2, t2, t6
	lw	at, E_TRIANGLE(ears)
	li	v1, -E_LEVEL_TRIANGLE
	sltiu	at, at, 16
	li	v0, E_LEVEL_TRIANGLE
	movz	v1, v0, at
	addu	at2, t2, stop
	sw	v1, E_SLOPE(ears)
3:	mul	at, t6, t5
	sw	at, E_SPAN + 8(ears)
4:	sw	t5, E_PERIOD + 8(ears)

	/* the noise: noise_set().  C does it if it rested, or if the triangle runs.
	 * v0: its new key, v1: the old one; t1: its new volume, t2: clocks until its timer begins anew; t3: what it is
	 * heard with now; t4: this clock */
the_noise:
	lbu	v0, 0x0e(apu)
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
	andi	t3, v1, 15
	beqz	t3, told_by_c
	andi	at, flags, E_TRIANGLE_RUNS
	bnez	at, told_by_c			/* E_GONE is for both */
	lw	t4, E_ERA(ears)
	sw	v0, E_KEY + 12(ears)
	andi	at, flags, E_NOISE_RUNS
	beqz	at, 1f
	addu	t4, t4, now
	/* it runs: what it has done up to here */
	sw	clocks, E_CLOCKS(ears)
	sw	rest, E_REST(ears)
	sw	list, E_LIST(ears)
	subu	clocks, clocks, rest
	bal	noise_run
	move	t5, clocks
	addu	sum, sum, v0
	sw	t5, E_GONE(ears)
	lw	t2, E_PERIOD + 12(ears)
	lw	at, E_DONE + 4(ears)
	lw	clocks, E_CLOCKS(ears)
	lw	rest, E_REST(ears)
	lw	list, E_LIST(ears)
	subu	t2, t2, at
	b	2f
	move	t3, $0
1:	lw	at, E_NOISE(ears)
	lw	t3, E_NOISE_WEIGHT(ears)
	andi	at, at, 1
	movn	t3, $0, at
	subu	t2, at3, stop
	lui	at, 0x26e9
	ori	at, at, 0x78d5
	sra	t2, t2, 9
	mul	t2, t2, at
	/* and now as it is told */
2:	lbu	v0, 0x0e(apu)
	lw	t5, E_NOISE_CLOCKS(ears)
	andi	v1, v0, 15
	sll	v1, v1, 1
	addu	t5, t5, v1
	lhu	t5, 0(t5)
	andi	v0, v0, 0x80
	li	at, 1
	li	v1, 6
	movn	at, v1, v0
	sw	at, E_TAP(ears)
	sw	t5, E_PERIOD + 12(ears)
	li	v1, E_LEVEL_NOISE
	mul	v0, t1, v1			/* its new weight */
	li	at3, -1
	li	at, ~E_NOISE_RUNS
	and	flags, flags, at
	beqz	t1, 4f
	sw	v0, E_NOISE_WEIGHT(ears)
	addiu	at, t5, -1
	and	at, at, t5
	sltiu	v1, t5, E_NOISE_RUNS_TO + 1
	movn	v1, $0, at
	beqz	v1, 3f
	ori	at, $0, E_CLOCK
	/* it runs from now on */
	clz	v1, t5
	xori	v1, v1, 31
	sw	v1, E_NOISE_LOG(ears)
	subu	at, t5, t2
	sw	at, E_DONE + 4(ears)
	subu	at, clocks, rest
	sw	at, E_GONE(ears)
	ori	flags, flags, E_NOISE_RUNS
	b	5f
	move	v0, $0
3:	mul	v1, t5, at
	mul	at3, t2, at
	sw	v1, E_SPAN + 12(ears)
	lw	v1, E_NOISE(ears)
	addu	at3, at3, stop
	andi	v1, v1, 1
	b	5f
	movn	v0, $0, v1
4:	addu	t2, t2, t4			/* it rests, v0 is 0 */
	sw	t2, E_DUE + 12(ears)
5:	subu	v0, v0, t3			/* others_get() */
	addu	level, level, v0
	mul	v0, v0, rest
	addu	sum, sum, v0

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
	bal	timer_now
	lbu	t5, A_STEP(t4)
	addu	t5, t5, v1
	andi	t5, t5, 7
	sb	t5, A_STEP(t4)
	lbu	t5, E_KEY(t1)
	srl	t5, t5, 4			/* its form */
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

	/* timer_now() of a channel that is not in the walk, t1: ears + 4 times its number.  Gives t2 = due[] and v1: how
	 * often its timer began anew.  at is lost */
timer_now:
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
	jr	ra
	sw	t2, E_DUE(t1)
1:	jr	ra
	move	v1, $0

#define to	$6
#define off	$6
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
	bal	keep
	sw	at, E_STEPPED(ears)
	bal	filter
	nop
	lw	v0, BEGIN(sp)
	lw	v1, E_EVEN(ears)
	lw	at, E_FIRST(ears)
	subu	v0, to, v0			/* 4 bytes for each new sample */
	addu	v1, v1, v0
	sw	v1, E_EVEN(ears)
	subu	at, to, at
	srl	at, at, 2
	sltiu	v0, at, E_SOUND_MOST + 1
	li	v1, E_SOUND_MOST		/* nobody took them: what does not fit any more is lost */
	movz	at, v1, v0
	lw	v0, E_SOUNDS(ears)
	sw	at, 0(v0)
	/* rebase(), and the same for the other half: all times count from the end of the picture.  The list is empty */
	lw	off, OFF(sp)
	lw	apu, E_APU(ears)
	lw	t2, CLOCK(sp)
	lw	t3, A_SEQ_FROM(apu)
	lw	t4, A_SEQ_RESET(apu)
	subu	t2, t2, off
	subu	t3, t3, off
	srl	at, t4, 28			/* NEVER? */
	subu	v0, t4, off
	movz	t4, v0, at
	sw	t2, A_NOW(apu)
	sw	t3, A_SEQ_FROM(apu)
	sw	t4, A_SEQ_RESET(apu)
	lw	t2, A_DMC_WHEN(apu)
	lw	t3, A_DMC_UNTIL(apu)
	subu	v0, t2, off
	slt	at, v0, $0
	movn	v0, $0, at
	srl	at, t2, 28
	movz	t2, v0, at
	subu	t3, t3, off
	slt	at, t3, $0
	movn	t3, $0, at
	sw	t2, A_DMC_WHEN(apu)
	sw	t3, A_DMC_UNTIL(apu)
	lw	v1, E_SOON(ears)
	lw	t4, E_CLEAR(ears)
	lw	t2, 0(v1)
	lw	t3, 4(v1)
	subu	v0, t2, off
	srl	at, t2, 28
	movz	t2, v0, at
	sw	t2, 0(v1)			/* next, irq; -1 stays, too */
	subu	v0, t3, off
	srl	at, t3, 28
	movz	t3, v0, at
	sw	t3, 4(v1)
	lw	t2, 8(v1)
	subu	v0, t4, off
	srl	at, t4, 28
	movz	t4, v0, at
	sw	t4, E_CLEAR(ears)
	subu	v0, t2, off
	srl	at, t2, 28
	movz	t2, v0, at
	sw	t2, 8(v1)			/* dma */
	lw	t2, E_TAKE(ears)
	lw	t3, E_BIT(ears)
	lw	v0, E_ERA(ears)
	subu	t2, t2, off
	subu	t3, t3, off
	addu	v0, v0, off
	sw	t2, E_TAKE(ears)
	sw	t3, E_BIT(ears)
	sw	v0, E_ERA(ears)
	addiu	at, ears, E_THE_LIST
	sw	at, E_LIST(ears)
	sw	at, E_LIST_END(ears)
	sh	$0, E_RIGHT(ears)
leaves:	lw	$16, SAVED(sp)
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

#undef stop
#undef x

	/* ---- filter: samples of all windows from E_FROM to E_OUT, but for a last one without a partner.
	 * 19 taps, the other way round: each window adds its share to the next samples.  l1 to l9 are what the next
	 * nine have already.  Every second window only counts in the middle, for one sample.  All registers are in use
	 * but for gp, sp, k0 and k1.
	 * x: the window, later its share with the greatest number	m0-m3: its other shares
	 * low, high: the low pass and the high pass			c0-c4, fade, bass, loud: numbers
	 * Behind it ears is there again, and still right are to, low, high, fade, bass and loud */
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
#define low	$7
#define high	$3
#define x	$2
#define m0	$1
#define m1	$25
#define m2	$4
#define m3	$31

with_chip:
	lw	$25, E_MIXED(ears)
	jalr	$25
	nop
	b	1f
	nop
filter:	lbu	v0, E_HEARD(ears)
	bnez	v0, with_chip
	sw	ra, LINK(sp)
1:	lw	from, E_FROM(ears)
	lw	stop, E_OUT(ears)
	lw	to, E_TO(ears)
	subu	v0, stop, from
	andi	v0, v0, 2
	subu	stop, stop, v0
	beq	from, stop, 4f
	lw	ra, LINK(sp)
	sw	ears, EARS(sp)
	sw	stop, E_FROM(ears)
	lw	low, E_FILTER(ears)
	lw	high, E_FILTER + 4(ears)
	lw	l1, E_LATER(ears)
	lw	l2, E_LATER + 4(ears)
	lw	l3, E_LATER + 8(ears)
	lw	l4, E_LATER + 12(ears)
	lw	l5, E_LATER + 16(ears)
	lw	l6, E_LATER + 20(ears)
	lw	l7, E_LATER + 24(ears)
	lw	l8, E_LATER + 28(ears)
	li	c0, 243
	li	c1, -637
	li	c2, 1353
	li	c3, -3016
	li	c4, 10249
	li	fade, E_FADE
	li	bass, E_BASS
	li	loud, E_LOUD
	lw	l9, E_LATER + 32(ears)		/* that was ears */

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

	lw	$4, EARS(sp)
	lw	ra, LINK(sp)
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
	jr	ra
	move	ears, $4
4:	jr	ra
	nop

	/* too loud: 32767 or -32768 */
3:	sra	x, x, 31
	xori	x, x, 0x7fff
	b	2b
	sh	x, 0(to)

	/* ---- the filters while nothing changes in front of them, for LEFT windows, but for a last one without a
	 * partner.  both: twice the level, which is what the first filter gives; stop: the last sample; slow: high >> 14 */
#define both	$8
#define slow	$9
quiet:	bal	filter
	nop
	lw	v0, LEFT(sp)
	lh	both, E_OLD(ears)
	srl	stop, v0, 1
	sll	stop, stop, 2
	addu	stop, stop, to
	sll	both, both, 1
1:	sra	v0, low, 13
	subu	v0, both, v0
	mul	at, v0, fade
	sra	slow, high, 14
	bnez	v0, 2f
	addu	low, low, at
	subu	at, both, slow			/* the low pass has come to its end, and it gets no louder: */
	addiu	at, at, 16384
	srl	at, at, 15
	beqz	at, 4f
2:	sra	v0, low, 13
	subu	v0, v0, slow
	mul	at, v0, bass
	mul	v0, v0, loud
	addu	high, high, at
	addiu	v0, v0, 128
	sra	v0, v0, 8
	sll	at, v0, 16
	sra	at, at, 16
	bne	at, v0, 7f
	sh	v0, 0(to)
3:	sh	v0, 2(to)
	addiu	to, to, 4
	bne	to, stop, 1b
	nop
	b	6f
	sw	low, E_FILTER(ears)
	/* only the high pass moves, and it only comes nearer */
4:	subu	v0, both, slow
	beqz	v0, 5f
	mul	at, v0, bass
	mul	v0, v0, loud
	addu	high, high, at
	sra	slow, high, 14
	addiu	v0, v0, 128
	sra	v0, v0, 8
	sh	v0, 0(to)
	sh	v0, 2(to)
	addiu	to, to, 4
	bne	to, stop, 4b
	sw	low, E_FILTER(ears)
	b	6f
	nop
	/* and now nothing does.  This may write up to 3 samples too many: others will come there */
5:	sw	$0, 0(to)
	sw	$0, 4(to)
	sw	$0, 8(to)
	sw	$0, 12(to)
	addiu	to, to, 16
	sltu	at, to, stop
	bnez	at, 5b
	sw	low, E_FILTER(ears)
6:	sw	high, E_FILTER + 4(ears)
	sw	stop, E_TO(ears)
	lw	v0, E_START(ears)
	lw	v1, LEFT(sp)
	lhu	at, E_OLD(ears)
	sw	v0, E_FROM(ears)
	andi	v1, v1, 1
	sll	v1, v1, 1
	sh	at, 0(v0)
	addu	v0, v0, v1
	b	back
	sw	v0, E_OUT(ears)
7:	sra	v0, v0, 31
	xori	v0, v0, 0x7fff
	b	3b
	sh	v0, 0(to)
	.end	sound_late

/* void sound_filter(struct ears *, const int16_t *end): the filter for C; where the end is it knows itself */
	.globl	sound_filter
	.ent	sound_filter
sound_filter:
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
	bal	filter
	move	ears, $4
	b	leaves
	nop
	.end	sound_filter
