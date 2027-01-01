/* SPDX-License-Identifier: MIT
 *
 * sound_mips.S: what is hot in sound_fast.c, for the console's processor (MIPS32r1, in order, 16 KiB of cache each for
 * code and data).  sound_fast.c has the same in C, behind #ifdef SOUND_IN_C, and says what it is all about.
 *
 * All of this runs once in a picture, when the caches are full of other things.  So a third of its time is the way of
 * its own instructions into the cache: short code is fast code here, and what is rare lies at the end or is C.
 *
 *   add		a step of a channel: the 16 numbers of the kernel, times its height, go into acc[]
 *   channel	one channel up to a clock: from turn to turn of its wave; if nobody hears it, at once
 *   level	writes, or the sequencer, have changed a channel: how high is it now?
 *   sound_go	the list of writes and events, and the samples
 *   sound_step, sound_write	put something into the list; sound_read looks into it
 *
 * W ($4) is the struct sound_work in all of them, and nobody changes it: also C code is called so that it comes back.
 * Functions in here are called with bal and change only the registers that they name; $16 to $23 belong to sound_go.
 * $28 is used as it comes: the program has one table of addresses for all, so each function in it has the same there.
 *
 * No source of an emulator was read for it.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.text

/* struct sound_work */
#define BIAS	0
#define SUM	4
#define LOUD	8
#define OFF	12
#define ACC	16
#define AMP	352			/* two halves: amp; low */
#define GIVEN	368			/* two halves: level; sides */
#define ROOM	384
#define SND	388
#define OUT	392
#define OUTS	396
#define FASTP	400
#define BASE	404
#define TOP	408
#define FAST	412
#define LIST	416
#define KERNEL	2464
#define ONES	3488
#define MEANS	3552
#define ALWAYS_1 3556
#define PAIRS	3584
#define LEVELS	5632
/* snd_t */
#define S_CLOCK	0
#define S_REG	4
#define S_STEP	0x74
#define S_FAST	0x76
#define S_LATE	0x77
#define S_DUE	0x78
#define S_SWEEP	0x79
#define S_PACE	0x7a
#define S_CHECKS 0x7c
#define S_DEAF	0x7d
#define S_NOISE	0x80
#define S_COUNT	0x82
#define S_READY	0x88
#define S_AHEAD	0x8c
#define S_LEVEL	0xcc
#define S_MEAN	0xd0
/* voice_t, for a pointer to gb.snd + 16 * the channel */
#define NEXT	0x34
#define LOAD	0x38
#define LENGTH	0x3a
#define ON	0x3c
#define FRESH	0x3d
#define PLACE	0x3e
#define HELD	0x3f
#define VOLUME	0x40
#define PACE	0x41
#define STOPPED	0x42

#define MOST	512
#define EVENT	49
#define SEARCHED 64

#define AT	$1
#define Y	$2
#define Z	$3
#define W	$4			/* struct sound_work */

/* ---------------------------------------------------------------- a step: at place X, 1/16384 samples behind acc[0],
 * by D
 *
 * Changes $1 to $3 and $11 to $14 */
#define X	$7
#define D	$8
#define A	$11
#define KP	$12
#define END	$13
#define A1	$14

	.align	4
add:
	srl	A, X, 14
	sll	A, A, 2
	addu	A, A, W
	srl	KP, X, 4
	andi	KP, KP, 0x3e0
	addu	KP, KP, W
	addiu	END, A, 64
1:	lh	Y, KERNEL(KP)
	lh	Z, KERNEL+2(KP)
	lw	AT, ACC(A)
	mul	Y, Y, D
	lw	A1, ACC+4(A)
	mul	Z, Z, D
	addu	AT, AT, Y
	lh	Y, KERNEL+4(KP)
	addu	A1, A1, Z
	lh	Z, KERNEL+6(KP)
	sw	AT, ACC(A)
	mul	Y, Y, D
	sw	A1, ACC+4(A)
	lw	AT, ACC+8(A)
	mul	Z, Z, D
	lw	A1, ACC+12(A)
	addu	AT, AT, Y
	addiu	KP, KP, 8
	addu	A1, A1, Z
	sw	AT, ACC+8(A)
	addiu	A, A, 16
	bne	A, END, 1b
	sw	A1, ACC-4(A)
	jr	$31
	sw	END, LOUD(W)

	.globl	sound_add
	.hidden	sound_add
	.type	sound_add, @function
	.ent	sound_add
sound_add:				/* (struct sound_work *s, uint32_t x, int d) */
	move	X, $5
	b	add
	move	D, $6
	.end	sound_add

/* ---------------------------------------------------------------- channel C up to clock T and with it
 *
 * Changes $1 to $3 and $5 to $15, $24, $25 */
#define C	$5
#define T	$6
#define S	$9			/* gb.snd */
#define V	$10			/* ... and 16 * C */
#define R	$11			/* ... and 5 * C */
#define G	$13			/* W + 4 * C */
#define PITCH	$12			/* 2048 - F */
#define UNIT	$6			/* from step to step: clocks, then 1/16384 samples */
#define LEFT	$15			/* steps behind the first one */
#define WAS	$14			/* the pitch of the step before */
#define RET	$24
#define WHERE	$9			/* the place in the wave behind the first step */

	.globl	sound_channel
	.hidden	sound_channel
	.type	sound_channel, @function
	.ent	sound_channel
sound_channel:				/* (struct sound_work *s, unsigned c, uint32_t t) */
channel:
	lw	S, SND(W)
	addiu	Y, C, -3
	beqz	Y, noise
	sll	G, C, 2
	addu	R, G, C
	addu	R, R, S
	lbu	Y, S_CHECKS(S)
	sll	V, C, 4
	addu	V, V, S
	bnez	Y, first
	addu	G, G, W
	lw	X, NEXT(V)
	lbu	Y, ON(V)
	lbu	Z, S_REG+3(R)
	beqz	Y, out
	subu	LEFT, T, X		/* so much is it behind */
	bltz	LEFT, out
	lbu	PITCH, S_REG+4(R)
	sll	PITCH, PITCH, 8
	nor	PITCH, PITCH, Z
	andi	PITCH, PITCH, 0x7ff
	addiu	PITCH, PITCH, 1
	sll	UNIT, PITCH, 2
	srl	Y, C, 1
	srlv	UNIT, UNIT, Y		/* channel 3: twice, 1 and 2: four times */
	divu	$0, LEFT, UNIT
	lhu	WAS, LOAD(V)
	lbu	WHERE, PLACE(V)		/* S is not needed any more */
	sh	PITCH, LOAD(V)
	sb	$0, FRESH(V)
	lhu	D, AMP(G)
	li	AT, 125
	addiu	WHERE, WHERE, 1
	mflo	LEFT
	addiu	Y, LEFT, 1
	mul	Y, Y, UNIT
	lw	Z, BIAS(W)
	addu	Y, X, Y
	sw	Y, NEXT(V)
	mul	X, X, AT
	addiu	Y, C, -2
	mul	UNIT, UNIT, AT
	beqz	Y, wave
	addu	X, X, Z

/* channels 1 and 2: each wave is high from one place on for so many steps: 7: 1, 7: 2, 5: 4, 1: 6 */
#define HIGH	$11			/* R: so many */
#define FROM	$25
	lbu	AT, S_REG+1(R)
	li	FROM, 0x1577
	li	HIGH, 0x6421
	srl	AT, AT, 6
	sll	AT, AT, 2
	srlv	FROM, FROM, AT
	srlv	HIGH, HIGH, AT
	andi	HIGH, HIGH, 7
	addu	Y, WHERE, LEFT		/* the place behind the last step */
	andi	Y, Y, 7
	sb	Y, PLACE(V)
	subu	Y, Y, FROM
	andi	Y, Y, 7
	sltu	Y, Y, HIGH
	beqz	D, out
	sb	Y, HELD(V)
	sltiu	AT, PITCH, 9
	bnez	AT, mean
	sltiu	Z, WAS, 9		/* was it so before? */
	/* The first step: from what is given to how it is now.  Mostly that is nothing or a turn like the others, but
	 * before it the channel may have been so fast that it had its mean, or the wave is new */
	lhu	Z, AMP+2(G)		/* what it gives as long as the wave is low */
	mul	Y, Y, D
	lh	KP, GIVEN(G)
	subu	Y, Z, Y
	sh	Y, GIVEN(G)		/* behind the last step */
	subu	Z, Z, KP
	subu	Y, WHERE, FROM
	andi	Y, Y, 7
	sltu	AT, Y, HIGH		/* is it high now? */
	li	FROM, 8
	subu	$10, FROM, HIGH
	move	C, FROM
	movn	C, HIGH, AT
	subu	$9, C, Y		/* so many steps to the next turn */
	movz	$10, HIGH, AT		/* and from there to the one behind it, and so on, $10 and 8 less it */
	subu	C, $0, D
	movn	C, D, AT		/* the height of the next turn */
	mul	AT, AT, D
	move	RET, $31
	subu	D, Z, AT
	beqz	D, 1f
	subu	LEFT, LEFT, $9
	bal	add
	nop
1:	move	D, C
2:	mul	Y, $9, UNIT
	bltz	LEFT, 3f
	addu	X, X, Y
	move	$9, $10
	subu	$10, FROM, $10
	bal	add
	subu	LEFT, LEFT, $9
	b	2b
	subu	D, $0, D
3:	jr	RET
	nop
#undef FROM

/* channel 3: from sample to sample */
#define NIBBLES	$25
#define GONE	$10			/* by how much its level is lower now than with 0 */
#define TALL	$9			/* amp */
#define PLACE3	$5
wave:
	addu	Y, WHERE, LEFT
	andi	Y, Y, 31
	sb	Y, PLACE(V)
	srl	Y, Y, 1
	addu	Y, Y, R
	lbu	Y, S_REG+32-10(Y)
	beqz	D, out
	sb	Y, HELD(V)
	sltiu	AT, PITCH, 5
	bnez	AT, mean
	sltiu	Z, WAS, 5
	andi	PLACE3, WHERE, 31
	lhu	GONE, AMP+8+2(W)
	lh	Y, GIVEN+8(W)
	move	TALL, D
	move	RET, $31
	subu	GONE, GONE, Y
1:	/* eight samples: of each byte the upper half comes first */
	lw	KP, SND(W)
	srl	Y, PLACE3, 3
	sll	Y, Y, 2
	addu	Y, Y, KP
	lw	NIBBLES, S_REG+32(Y)
	lbu	Z, S_REG+12(KP)
	lui	KP, 0x0f0f
	ori	KP, KP, 0x0f0f
	srl	Y, NIBBLES, 4
	and	Y, Y, KP
	and	NIBBLES, NIBBLES, KP
	sll	NIBBLES, NIBBLES, 4
	or	NIBBLES, NIBBLES, Y
	srl	Z, Z, 5
	andi	Z, Z, 3
	addiu	Z, Z, -1		/* the volume: so many bits of each are lost */
	srlv	NIBBLES, NIBBLES, Z
	srlv	Y, KP, Z
	and	Y, Y, KP		/* in each byte so many bits are left */
	sll	Z, Y, 4
	or	Y, Y, Z
	and	NIBBLES, NIBBLES, Y
	sll	Y, PLACE3, 2
	srlv	NIBBLES, NIBBLES, Y
2:	andi	Y, NIBBLES, 15
	mul	Y, Y, TALL
	srl	NIBBLES, NIBBLES, 4
	subu	D, GONE, Y
	beqz	D, 3f
	addiu	PLACE3, PLACE3, 1
	bal	add
	subu	GONE, GONE, D
3:	beqz	LEFT, 4f
	andi	Y, PLACE3, 7
	addu	X, X, UNIT
	bnez	Y, 2b
	addiu	LEFT, LEFT, -1
	b	1b
	andi	PLACE3, PLACE3, 31
4:	lhu	Y, AMP+8+2(W)
	subu	Y, Y, GONE
	jr	RET
	sh	Y, GIVEN+8(W)

mean:	/* it is so fast now that it has the level of its mean.  Z: it was so before */
	bnez	Z, out
	lw	$25, %call16(sound_mean)($28)
	b	c_code
	move	$6, X
first:	/* the sweep of channel 1 is to be checked */
	lw	$25, %call16(sound_first)($28)
	b	c_code
	nop
out:	jr	$31
	nop

/* ---------------------------------------------------------------- something of channel C has changed at place X
 *
 * Writes how high it is now, and makes a step if it was not.  Changes $1 to $3 and $6 to $15, $24, $25 */
#define PART	$12			/* so much is taken off */
#define SIDE	$14
#define DAC	$15
#define HOW	$24			/* bit 0: whether, for channel 3: how often */
#define TONE	$25			/* not 0: channels 1 to 3 */
	.globl	sound_level
	.hidden	sound_level
	.type	sound_level, @function
sound_level:				/* (struct sound_work *s, unsigned c, uint32_t x) */
	move	X, $6
level:
	lw	S, SND(W)
	sll	G, C, 2
	addu	R, G, C
	addu	R, R, S
	lbu	DAC, S_REG+2(R)
	addu	G, G, W
	lhu	SIDE, GIVEN+2(G)
	sll	V, C, 4
	addu	V, V, S
	addiu	Y, C, -2
	beqz	Y, 3f
	lbu	HOW, HELD(V)
	lbu	PART, VOLUME(V)		/* 0 if it is off */
	lhu	Y, S_NOISE(S)
	addiu	TONE, C, -3
	andi	DAC, DAC, 0xf8
	movz	HOW, Y, TONE
	mul	PART, PART, SIDE
	lhu	Y, LOAD(V)
	beqz	TONE, 1f
	sltiu	Y, Y, 9
	movz	Y, $0, PART
	bnez	Y, rare			/* it is so fast that it has the level of its mean */
1:	sll	PART, PART, 1
	andi	HOW, HOW, 1
2:	sh	PART, AMP(G)
4:	mul	PART, PART, HOW
	sll	Y, SIDE, 4
	subu	Y, Y, SIDE
	sh	Y, AMP+2(G)
	subu	Y, Y, PART
	lh	Z, GIVEN(G)
	movz	Y, $0, DAC
	subu	D, Y, Z
	beqz	D, out
	sh	Y, GIVEN(G)
	lbu	Y, S_REG+18(S)
	bnez	TONE, add
	andi	Y, Y, 8
	bnez	Y, add			/* the noise of 7 bits is a tone, too */
	srl	$9, X, 14
	sll	$9, $9, 2
	addu	$9, $9, W
	andi	X, X, 0x3fff
	mul	X, X, D
	lw	Y, ACC+28($9)
	lw	Z, ACC+32($9)
	sll	D, D, 15
	sll	X, X, 1
	subu	D, D, X
	addu	Y, Y, D
	addu	Z, Z, X
	sw	Y, ACC+28($9)
	sw	Z, ACC+32($9)
	jr	$31
	sw	W, LOUD(W)
3:	lbu	DAC, S_REG+10(S)
	lbu	Y, S_REG+12(S)
	lbu	Z, ON(V)
	sll	PART, SIDE, 1
	srl	Y, Y, 5
	andi	Y, Y, 3
	movz	PART, $0, Z
	movz	PART, $0, Y
	lbu	Z, PLACE(V)
	srl	$6, HOW, 4
	andi	Z, Z, 1
	movz	HOW, $6, Z
	andi	HOW, HOW, 15
	addiu	Y, Y, -1
	srlv	HOW, HOW, Y
	addu	Z, W, Y
	lhu	Y, LOAD(V)
	andi	DAC, DAC, 0x80
	sltiu	Y, Y, 5
	movz	Y, $0, PART
	beqz	Y, 2b
	li	TONE, 1
	lbu	HOW, MEANS(Z)		/* it is so fast that it has the level of its mean: twice of that */
	xori	Y, HOW, 255
	beqz	Y, rare			/* the wave has changed */
	sh	PART, AMP(G)
	b	4b
	move	PART, SIDE
rare:	lw	$25, %call16(sound_level_rare)($28)
	b	c_code
	move	$6, X
#undef PART

/* ---------------------------------------------------------------- the noise: channel C = 3 up to clock T; S is set */
#define NR	$7			/* NR43, then the bits of the count that a step takes */
#define MANY	$8			/* counts, then steps */
#define WIDE	$10			/* clocks of a count */
#define COUNT	$11			/* the count, and half a step */
#define HALF	$12
#undef A
#undef PART
#define A	$5			/* the register, turned over: a[k + 15] = a[k] ^ a[k + 1] */
#define XN	$14
#define LAST	$15
#define PER	$24			/* from step to step */
#define TWO	$8			/* 2 * amp */
#define ALL	$12			/* 32768 * amp */
noise:
	lw	XN, NEXT+48(S)
	lbu	Y, ON+48(S)
	lbu	NR, S_REG+18(S)
	beqz	Y, out
	subu	MANY, T, XN
	bltz	MANY, out
	andi	Y, NR, 8
	bnez	Y, seven
	andi	Z, NR, 7
	sll	WIDE, Z, 3
	li	Y, 4
	movz	WIDE, Y, Z
	divu	$0, MANY, WIDE
	sh	Z, LOAD+48(S)
	lhu	COUNT, S_COUNT(S)
	srl	NR, NR, 4
	li	HALF, 1
	sllv	HALF, HALF, NR
	addiu	NR, NR, 1
	lhu	D, AMP+12(W)
	mflo	Z
	addiu	Z, Z, 1
	mul	Y, Z, WIDE
	addu	Z, COUNT, Z
	addu	Y, XN, Y
	sw	Y, NEXT+48(S)
	andi	Y, Z, 0x3fff
	sh	Y, S_COUNT(S)
	/* a step is where the lower bits come to HALF */
	addu	COUNT, COUNT, HALF
	addu	Z, Z, HALF
	srlv	Y, COUNT, NR
	srlv	Z, Z, NR
	sltiu	AT, NR, 15
	beqz	AT, out
	lhu	A, S_NOISE(S)
	xori	A, A, 0x7fff
	bnez	D, heard
	subu	Z, Z, Y			/* so many steps */
#define STEPS	$3
	/* Nobody hears it.  The equation holds with both distances doubled, too, as often as one likes: 15, 60 or 240
	 * steps at once */
1:	srl	Y, A, 1
	xor	Y, Y, A
	sll	AT, Y, 15
	xor	A, A, AT
	sll	AT, Y, 29
	xor	A, A, AT
	sll	AT, Y, 30
	xor	A, A, AT		/* 32 bits of it */
	sltiu	Y, STEPS, 240
	beqz	Y, 2f
	li	AT, 16
	sltiu	Y, STEPS, 60
	beqz	Y, 2f
	li	AT, 4
	sltiu	Y, STEPS, 18
	beqz	Y, 2f
	li	AT, 1
	srlv	A, A, STEPS
	xori	A, A, 0x7fff
	andi	A, A, 0x7fff
	jr	$31
	sh	A, S_NOISE(S)
2:	srlv	Y, A, AT
	xor	A, A, Y
	andi	A, A, 0x7fff
	sll	Y, AT, 4
	subu	Y, Y, AT		/* 15 * AT */
	b	1b
	subu	STEPS, STEPS, Y
seven:
	lw	$25, %call16(sound_noise7)($28)
	b	c_code
	nop

heard:
	sll	HALF, HALF, 1
	nor	Y, COUNT, $0
	addiu	HALF, HALF, -1
	and	Y, Y, HALF		/* counts before the first step */
	mul	Y, Y, WIDE
	sllv	PER, WIDE, NR
	li	Z, 125
	mul	PER, PER, Z
	addu	XN, XN, Y
	mul	XN, XN, Z
	mul	LAST, T, Z
	lw	Y, BIAS(W)
	move	$25, $31
	addu	XN, XN, Y
	addu	LAST, LAST, Y
	sltiu	Y, PER, 48*125+1
	bnez	Y, areas
	addiu	LAST, LAST, 1		/* steps before this place, 1/16384 samples */
	/* one by one.  If it has changed, the two samples around it get their part of that */
singles:
	bal	steps
	lhu	TWO, AMP+12(W)
	lhu	Y, AMP+12(W)
	lhu	Z, AMP+12+2(W)
	xori	A, A, 0x7fff
	sh	A, S_NOISE(S)
	andi	A, A, 1
	mul	Y, Y, A
	subu	Z, Z, Y			/* what it gives now */
	jr	$25
	sh	Z, GIVEN+12(W)

/* the steps before LAST.  TWO: amp */
steps:
	andi	Y, A, 1
	beqz	Y, 1f
	sll	ALL, TWO, 15
	subu	TWO, $0, TWO
	subu	ALL, $0, ALL
1:	sll	TWO, TWO, 1
	sw	W, LOUD(W)
	sltu	Y, XN, LAST
	beqz	Y, 4f
	srl	Y, A, 1
2:	xor	Z, Y, A
	andi	Z, Z, 1
	beqz	Z, 3f
	sll	Z, Z, 14
	srl	$11, XN, 14
	sll	$11, $11, 2
	addu	$11, $11, W
	andi	$6, XN, 0x3fff
	mul	$6, $6, TWO
	lw	$7, ACC+28($11)
	lw	$10, ACC+32($11)
	subu	AT, ALL, $6
	addu	$7, $7, AT
	addu	$10, $10, $6
	sw	$7, ACC+28($11)
	sw	$10, ACC+32($11)
	subu	TWO, $0, TWO
	subu	ALL, $0, ALL
3:	addu	XN, XN, PER
	or	A, Y, Z
	sltu	Y, XN, LAST
	bnez	Y, 2b
	srl	Y, A, 1
4:	jr	$31
	nop

/* Several steps in a sample.  The change of a sample is the change of the area under the bits in it, and the bits can
 * be counted, six at a time.  Single steps up to the first whole sample; whole samples; single steps in the last one.
 * From TIMES on areas are multiplied with the height already */
#define TO	$11			/* the sample: W + 4 * its number; and the one behind the last */
#define STOP	$6
#define EACH	$10
#define K	$12
#define PAST	$13
#define REST	$7
#define TIMES	$8			/* PER */
#define PART	$9
#define BEFORE	$14
#define MANY_	AT			/* not 0: there can be more than 12 in a sample */
areas:
	addiu	Y, XN, 16383
	srl	Y, Y, 14
	srl	Z, LAST, 14
	sltu	Z, Y, Z
	beqz	Z, singles
	move	PAST, LAST
	sll	LAST, Y, 14
	bal	steps
	lhu	TWO, AMP+12(W)
	lhu	TWO, AMP+12(W)
	li	REST, 16384
	divu	$0, REST, PER
	srl	STOP, PAST, 14
	sll	STOP, STOP, 2
	addu	STOP, STOP, W
	srl	TO, LAST, 12
	addu	TO, TO, W
	subu	Y, XN, LAST
	move	LAST, PAST
	subu	PAST, PER, Y		/* so much of the bit that goes out now is over: 1 to PER */
	sll	TWO, TWO, 1
	mflo	EACH			/* before any mul: that one may leave anything in LO */
	mul	PAST, PAST, TWO
	mul	Y, EACH, PER
	sltiu	MANY_, EACH, 12
	xori	MANY_, MANY_, 1
	subu	REST, REST, Y		/* a sample has EACH steps, and this is over */
	mul	REST, REST, TWO
	andi	PART, A, 1
	sll	BEFORE, PART, 14
	mul	BEFORE, BEFORE, TWO	/* the area in the sample before */
	mul	PART, PART, PAST
	mul	TIMES, TWO, PER
1:	addu	PAST, PAST, REST
	sltu	Z, TIMES, PAST
	addu	K, EACH, Z		/* so many steps */
	subu	Y, PAST, TIMES
	movn	PAST, Y, Z
	srl	Y, A, 1
	xor	Y, Y, A
	sll	Y, Y, 15
	xor	A, A, Y			/* 29 bits of it */
	bnez	MANY_, 3f
	subu	Z, $0, K
2:	sllv	Y, A, Z			/* the bits that go out, at the top */
	srl	Z, Y, 26
	addu	Z, Z, W
	srl	Y, Y, 20
	andi	Y, Y, 63
	lbu	Z, ONES(Z)
	addu	Y, Y, W
	lbu	Y, ONES(Y)
	srlv	A, A, K
	andi	A, A, 0x7fff
	addu	Y, Y, Z			/* so many of them are 1 */
	mul	Y, Y, TIMES
	andi	Z, A, 1
	lw	K, ACC+28(TO)
	subu	Y, Y, PART
	mul	PART, Z, PAST
	addiu	TO, TO, 4
	addu	Y, Y, PART		/* the area */
	subu	Z, Y, BEFORE
	addu	K, K, Z
	sw	K, ACC+28-4(TO)
	bne	TO, STOP, 1b
	move	BEFORE, Y
	lhu	TWO, AMP+12(W)
	andi	Y, A, 1
	sll	TWO, TWO, 1
	sll	Y, Y, 14
	mul	Y, Y, TWO
	divu	$0, PAST, TWO
	lw	K, ACC+28(TO)
	lw	S, SND(W)
	subu	Y, Y, BEFORE
	addu	K, K, Y
	sw	K, ACC+28(TO)
	subu	XN, TO, W
	sll	XN, XN, 12
	mflo	Y
	addu	XN, XN, PER
	b	singles
	subu	XN, XN, Y
3:	/* the fastest noise, 16 or 17 steps: 3 more bits, and those behind the first 12 are counted here */
	sll	Y, Y, 14
	xor	A, A, Y
	sll	Y, Y, 1
	xor	A, A, Y
	sllv	Y, A, Z
	srl	Y, Y, 14
	andi	Y, Y, 63
	addu	Y, Y, W
	lbu	Y, ONES(Y)
	nop
	mul	Y, Y, TIMES
	b	2b
	subu	PART, PART, Y
	.end	sound_channel

/* ---------------------------------------------------------------- the list, and samples
 *
 * sound_go(struct sound_work *s, uint32_t t, int end), and sound_to(uint32_t t), which is that with end = 1 */
#undef A
#undef R
#undef V
#undef S
#undef T
#undef MANY
#define S	$16			/* gb.snd */
#define NOW	$17			/* the clock of what is done */
#define DONE	$18			/* what channels go on to before it */
#define HERE	$19			/* the place of NOW, 1/16384 samples behind acc[0] */
#define NTH	$20			/* a channel */
#define ALWAYS	$21			/* not 0: silent channels, too */
#define QP	$22			/* the list, and its end */
#define QE	$23
/* for a write */
#define VALUE	$18
#define N	$20			/* the register */
#define CH	$21			/* its channel; 0 again behind it */

#define FRAME	64
#define MINE	52			/* return address of a subroutine */
#define THEN	56			/* NOW */

	.globl	sound_to
	.type	sound_to, @function
	.ent	sound_to
sound_to:				/* (uint32_t t) */
	move	$5, $4
	lw	W, %got(sound_w)($28)
	li	$6, 1
	lw	Z, FASTP(W)
	lw	Y, FAST(W)
	lbu	Z, 0(Z)
	bne	Y, Z, to_slow
go:	/* ($4: W, $5: t, $6: end) */
	addiu	$sp, $sp, -FRAME
	sw	$31, 48($sp)
	sw	$16, 16($sp)
	sw	$17, 20($sp)
	sw	$18, 24($sp)
	sw	$19, 28($sp)
	sw	$20, 32($sp)
	sw	$21, 36($sp)
	sw	$22, 40($sp)
	sw	$23, 44($sp)
	sw	$5, FRAME+4($sp)
	sw	$6, FRAME+8($sp)
	lw	S, SND(W)
	lw	QE, TOP(W)
	addiu	QP, W, LIST+4*MOST
	sw	QP, TOP(W)
next:
	beq	QP, QE, last
	lw	Y, -4(QP)
	lw	Z, BASE(W)
	addiu	QP, QP, -4
	srl	NOW, Y, 14
	addu	NOW, NOW, Z
	lbu	Z, S_DUE(S)
	bnez	Z, due
	li	ALWAYS, 0
early:
	li	AT, 125
	mul	HERE, NOW, AT
	lw	Z, BIAS(W)
	srl	N, Y, 8
	andi	N, N, 63
	addu	HERE, HERE, Z
	srl	Z, HERE, 20
	bnez	Z, gap
	addiu	N, N, -1
	lw	Z, S_CLOCK(S)
	xori	AT, N, EVENT-1
	bnez	AT, write
	sw	NOW, S_CLOCK(S)

/* An event of the sequencer.  It comes before the timers of this clock, if nobody was there at it already */
	subu	Z, NOW, Z
	sltu	Z, $0, Z
	bal	settle
	subu	DONE, NOW, Z
	lbu	Y, S_FAST(S)
	lbu	Z, S_LATE(S)
	and	Y, Y, Z
	bnez	Y, next
	sb	Y, S_DUE(S)
	bal	events
	nop
	b	next
	nop

/* what happens in it: at clock NOW, place HERE */
#define V	$7			/* S + 16 * the channel */
#define R	$8			/* S + 5 * the channel */
#define STEP	$9
#define OVER	$10
#define AFTER	$11
events:
	lbu	STEP, S_STEP(S)
	sw	$31, MINE($sp)
	move	V, S
	addiu	Y, STEP, 1
	andi	Y, Y, 7
	sb	Y, S_STEP(S)
	move	R, S
	andi	Y, STEP, 1
	bnez	Y, 4f
	addiu	OVER, S, 64
	/* the even ones: the lengths */
1:	lbu	Y, S_REG+4(R)
	lhu	Z, LENGTH(V)
	andi	Y, Y, 0x40
	beqz	Y, 2f
	addiu	R, R, 5
	beqz	Z, 2f
	addiu	Z, Z, -1
	beqz	Z, ends
	sh	Z, LENGTH(V)
2:
lengths:
	addiu	V, V, 16
	bne	V, OVER, 1b
	andi	Y, STEP, 2
	/* the events 2 and 6: the sweep */
	lbu	Z, ON(S)
	beqz	Y, 3f
	lbu	Y, S_PACE(S)
	beqz	Z, 3f
	lbu	Z, S_DEAF(S)
	addiu	Y, Y, -1
	beqz	Y, sweeps
	nop
	bnez	Z, sweeps
	nop
	sb	Y, S_PACE(S)
3:
happened:
	lw	$31, MINE($sp)
	jr	$31
	nop
	/* the odd ones: the volumes, which count in event 7 */
4:	xori	STEP, STEP, 7
	sltiu	STEP, STEP, 1
	addiu	AFTER, S, 32
5:	lbu	Y, ON(V)
	lbu	Z, STOPPED(V)
	beqz	Y, 6f
	lbu	Y, PACE(V)
	bnez	Z, 6f
	sltu	Z, $0, Y
	and	Z, Z, STEP
	subu	Y, Y, Z
	lbu	Z, S_REG+2(R)
	bnez	Y, 6f
	sb	Y, PACE(V)
	andi	Z, Z, 7
	bnez	Z, moves
	subu	NTH, V, S
6:	addiu	V, V, 16
	beq	V, AFTER, 6b		/* channel 3 has no volume of this kind */
	addiu	R, R, 5
	bne	V, OVER, 5b
	nop
	b	3b
	nop

/* The volume of a channel moves, or has come to its end */
moves:
	srl	$5, NTH, 4
	bal	channel
	move	$6, DONE
	srl	$5, NTH, 4
	sll	R, $5, 2
	addu	R, R, $5
	addu	R, R, S
	addu	V, S, NTH
	lbu	Y, ON(V)
	lbu	Z, S_REG+2(R)
	beqz	Y, 1f			/* the sweep was too high meanwhile */
	lbu	Y, VOLUME(V)
	srl	$6, Z, 2
	andi	$6, $6, 2
	addiu	$6, $6, -1		/* 1: up; -1: down */
	addu	Y, Y, $6
	srl	$6, Y, 4
	andi	$6, $6, 1
	bnez	$6, 1f			/* it was at the end */
	sb	$6, STOPPED(V)
	andi	Z, Z, 7
	sb	Y, VOLUME(V)
	sb	Z, PACE(V)
	bal	level
	move	X, HERE
1:	srl	R, NTH, 4
	sll	Y, R, 2
	addu	R, R, Y
	addu	R, R, S
	addu	V, S, NTH
	lbu	STEP, S_STEP(S)
	addiu	OVER, S, 64
	addiu	AFTER, S, 32
	b	6b
	sltiu	STEP, STEP, 1

/* A write.  Here is what comes often: a pitch, without a trigger and not just when the timer is loaded; the volume of
 * channel 3; the same as before in it, in NR50 and in NR51.  Else: sound_put().  Y: what the list says; N: the
 * register */
#undef V
#undef R
#define V	$10
#define REGN	$15			/* S + N */
write:
	addu	REGN, S, N
	lbu	Z, S_REG(REGN)
	andi	VALUE, Y, 255
	sltiu	AT, N, 20
	beqz	AT, 2f
	xor	Y, Z, VALUE		/* 0: as before */
	xori	Z, N, 12
	or	Z, Z, Y
	beqz	Z, next
	li	Z, 13
	mul	C, N, Z
	srl	C, C, 6			/* N / 5 */
	move	CH, C
	bal	channel
	move	$6, NOW
	li	Y, 0x4210
	srlv	Y, Y, N			/* bit 0: it is an NRx4; bit 1: an NRx3; of channels 1 to 3 */
	andi	Z, Y, 1
	sll	V, CH, 4
	addu	V, V, S
	bnez	Z, 4f
	addu	REGN, S, N
	andi	Y, Y, 2
	bnez	Y, 3f
	xori	Y, N, 12
	bnez	Y, put
	nop
	sb	VALUE, S_REG(REGN)
changed:
	move	C, CH
	bal	level
	move	X, HERE
	b	next
	nop
2:	sltiu	Z, N, 22
	beqz	Z, put_more
	nop
	bnez	Y, put_more
	nop
	b	next
	nop
put:	lw	$25, %call16(sound_put)($28)
	move	$5, N
	move	$6, VALUE
	bal	c_code
	move	$7, NOW
	b	changed
	nop
4:	lbu	Z, S_REG(REGN)		/* a trigger, or the length counts from now on? */
	nor	Z, Z, $0
	andi	Z, Z, 0x40
	ori	Z, Z, 0x80
	and	Z, Z, VALUE
	bnez	Z, put
3:	lbu	Y, ON(V)
	lbu	Z, FRESH(V)
	beqz	Y, 5f
	lhu	Y, LOAD(V)
	bnez	Z, 5f
	lw	Z, NEXT(V)
	srl	$6, CH, 1
	li	$5, 2
	subu	$5, $5, $6		/* 1 for channel 3, else 2 */
	sllv	Y, Y, $5
	subu	Z, Z, Y			/* here it was loaded */
	subu	Z, NOW, Z
	srlv	Z, Z, $5
	beqz	Z, put
5:	nop
	b	next
	sb	VALUE, S_REG(REGN)

/* Everything that can be heard, or everything (ALWAYS), up to clock DONE, and the samples before place HERE, which
 * comes nearer by that */
settle:
	sw	$31, MINE($sp)
	li	NTH, 3
1:	sll	Y, NTH, 2
	addu	Y, Y, W
	lhu	Y, AMP(Y)
	or	Y, Y, ALWAYS
	beqz	Y, 2f
	move	$5, NTH
	bal	channel
	move	$6, DONE
2:	bgtz	NTH, 1b
	addiu	NTH, NTH, -1

#define MANY	$5
#define P	$6
#define Q	$7
#undef V
#define V	$8			/* the sum */
#define B	$9
#define M	$10
#define C45	$11
#define C3	$12
#define PE	$13
	lw	Z, BIAS(W)
	srl	MANY, HERE, 14
	sll	Y, MANY, 14
	beqz	MANY, 9f
	subu	Z, Z, Y
	andi	HERE, HERE, 0x3fff
	sw	Z, BIAS(W)
	lw	Z, OUTS(W)
	lw	Y, ROOM(W)
	lw	Q, 0(Z)
	lw	B, LOUD(W)
	addu	M, Q, MANY
	sltu	Y, Y, M
	bnez	Y, odd
	sll	Q, Q, 1
	sw	M, 0(Z)
	lw	Z, OUT(W)
	lw	V, SUM(W)
	beqz	B, hush
	addu	Q, Q, Z
2:	xori	Y, B, 1
	sltu	Y, $0, Y
	sltiu	Z, MANY, 16
	or	Y, Y, Z			/* 0 if the past is over behind these samples */
	sw	Y, LOUD(W)
	sll	PE, MANY, 2
	andi	Y, MANY, 1
	move	P, W
	li	C45, 45
	li	C3, 3
	beqz	Y, 3f
	addu	PE, PE, W
	/* an odd number: into the middle of the loop */
	addiu	P, P, -4
	lw	B, ACC+4(P)
	b	4f
	addiu	Q, Q, 2
3:	lw	Y, ACC(P)
	lw	B, ACC+4(P)
	addiu	Q, Q, 4
	addu	V, V, Y
	sra	M, V, 7
	mul	M, M, C45
	mul	Z, V, C3
	sra	M, M, 6
	subu	V, V, M			/* the high-pass */
	sra	Z, Z, 13
	sh	Z, -4(Q)
4:	addu	V, V, B
	sra	M, V, 7
	mul	M, M, C45
	mul	Z, V, C3
	sw	$0, ACC(P)
	sra	M, M, 6
	sw	$0, ACC+4(P)
	subu	V, V, M
	sra	Z, Z, 13
	addiu	P, P, 8
	bne	P, PE, 3b
	sh	Z, -2(Q)
	sw	V, SUM(W)
	/* the 16 changes behind them go to the front */
front:
	move	Q, W
	addiu	PE, W, 64
5:	lw	Y, ACC(P)
	lw	Z, ACC+4(P)
	lw	B, ACC+8(P)
	lw	M, ACC+12(P)
	sw	$0, ACC(P)
	sw	$0, ACC+4(P)
	sw	$0, ACC+8(P)
	sw	$0, ACC+12(P)
	sw	Y, ACC(Q)
	sw	Z, ACC+4(Q)
	sw	B, ACC+8(Q)
	sw	M, ACC+12(Q)
	addiu	Q, Q, 16
	bne	Q, PE, 5b
	addiu	P, P, 16
9:	lw	$31, MINE($sp)
	jr	$31
	nop
/* acc[] is all 0.  If the sum is as good as 0, too, so are the samples */
hush:
	sltiu	Y, V, 256
	beqz	Y, 2b
	sll	PE, MANY, 1
	addu	PE, PE, Q
6:	addiu	Q, Q, 2
	bne	Q, PE, 6b
	sh	$0, -2(Q)
	b	9b
	nop

last:
	lw	Y, FRAME+8($sp)
	lw	NOW, FRAME+4($sp)
	beqz	Y, leave
	lbu	Z, S_DUE(S)
	bnez	Z, due_last
	li	ALWAYS, 1
final:
	li	AT, 125
	mul	HERE, NOW, AT
	lw	Z, BIAS(W)
	addu	HERE, HERE, Z
	srl	Z, HERE, 20
	bnez	Z, gap
	nop
	bal	settle
	move	DONE, NOW
	/* what is not in gb.snd yet */
	move	P, W
	move	Q, S
	addiu	PE, W, 64
	lw	V, OFF(W)
1:	lw	Y, ACC(P)
	lw	Z, ACC+4(P)
	addiu	P, P, 8
	sw	Y, S_AHEAD(Q)
	subu	V, V, Y
	sw	Z, S_AHEAD+4(Q)
	subu	V, V, Z
	bne	P, PE, 1b
	addiu	Q, Q, 8
	lh	Y, GIVEN(W)
	lh	Z, GIVEN+4(W)
	lh	B, GIVEN+8(W)
	lh	M, GIVEN+12(W)
	addu	Y, Y, Z
	addu	B, B, M
	addu	Y, Y, B
	sll	Y, Y, 15
	lw	Z, SUM(W)
	addu	V, V, Y
	sw	V, S_LEVEL(S)
	subu	V, V, Z
	sw	V, S_MEAN(S)
	lbu	Y, S_DEAF(S)
	lw	Z, S_READY(S)
	sw	NOW, S_CLOCK(S)
	beqz	Y, leave
	sw	NOW, BASE(W)
	subu	Z, NOW, Z
	bltz	Z, leave
	nop
	sb	$0, S_DEAF(S)
	sw	$0, S_READY(S)
leave:
	lw	$31, 48($sp)
	lw	$16, 16($sp)
	lw	$17, 20($sp)
	lw	$18, 24($sp)
	lw	$19, 28($sp)
	lw	$20, 32($sp)
	lw	$21, 36($sp)
	lw	$22, 40($sp)
	lw	$23, 44($sp)
	jr	$31
	addiu	$sp, $sp, FRAME

/* ---------------------------------------------------------------- what is rare in them */

to_slow:
	addiu	$sp, $sp, FRAME
	lw	$25, %call16(sound_to_slow)($28)
	jr	$25
	move	$4, $5
	.end	sound_to

	.globl	sound_go
	.hidden	sound_go
	.type	sound_go, @function
	.ent	sound_go
sound_go:				/* (struct sound_work *s, uint32_t t, int end) */
	b	go
	nop

put_more:	/* the wave memory, or what all channels have together */
	lw	$25, %call16(sound_put_more)($28)
	move	$5, N
	move	$6, VALUE
	bal	c_code
	move	$7, NOW
	b	next
	nop

odd:	/* no room for so many samples, or they may have to be cut */
	lw	$25, %call16(sound_slow)($28)
	sw	MANY, THEN($sp)
	bal	c_code
	nop
	lw	P, THEN($sp)
	sll	P, P, 2
	b	front
	addu	P, P, W

#undef V
#define V	$7
#define R	$8
ends:	/* the length of a channel is over */
	lw	$25, %call16(sound_ends)($28)
	subu	NTH, V, S
	srl	$5, NTH, 4
	move	$6, NOW
	bal	c_code
	move	$7, DONE
	srl	R, NTH, 4
	addiu	R, R, 1
	sll	Y, R, 2
	addu	R, R, Y
	addu	R, R, S
	addu	V, S, NTH
	lbu	STEP, S_STEP(S)		/* one more than it was, and bit 1 is the same */
	b	lengths
	addiu	OVER, S, 64

sweeps:	/* the sweep of channel 1 moves; or it is off, and only its timer begins anew */
	lbu	AT, S_SWEEP(S)
	lbu	Y, S_REG(S)
	or	AT, AT, Z
	bnez	AT, 1f
	srl	Y, Y, 4
	andi	Y, Y, 7
	li	Z, 8
	movz	Y, Z, Y
	b	happened
	sb	Y, S_PACE(S)
1:	lw	$25, %call16(sound_sweeps)($28)
	move	$5, NOW
	bal	c_code
	move	$6, DONE
	b	happened
	nop

due:	/* an event is late, and comes before what is done at NOW if that is another event, or at another clock [4.9] */
	srl	Z, Y, 8
	andi	Z, Z, 63
	xori	Z, Z, EVENT
	beqz	Z, 1f
	lw	Z, S_CLOCK(S)
	beq	Z, NOW, early
	nop
1:	bal	late
	nop
	b	early
	lw	Y, 0(QP)
due_last:
	lw	Z, S_CLOCK(S)
	beq	Z, NOW, final
	nop
	bal	late
	nop
	b	final
	nop
late:
	sw	$31, FRAME($sp)
	sw	NOW, THEN($sp)
	lw	NOW, S_CLOCK(S)
	sb	$0, S_DUE(S)
	li	AT, 125
	mul	HERE, NOW, AT
	lw	Z, BIAS(W)
	move	DONE, NOW
	bal	events
	addu	HERE, HERE, Z
	lw	$31, FRAME($sp)
	jr	$31
	lw	NOW, THEN($sp)

gap:	/* nobody has come for more than 64 samples: 63 of them first */
	lui	Y, 0xf
	ori	Y, Y, 0xc000
	subu	Y, HERE, Y
	li	Z, 125
	divu	$0, Y, Z
	mflo	Y			/* so many clocks before NOW */
	subu	DONE, NOW, Y
	mul	Y, Y, Z
	addiu	DONE, DONE, -1
	bal	settle
	subu	HERE, HERE, Y
	bnez	ALWAYS, final
	nop
	b	early
	lw	Y, 0(QP)
	.end	sound_go

/* C code, $25, so that W, $28 and $31 stay */
c_code:
	addiu	$sp, $sp, -32
	sw	$31, 28($sp)
	sw	$28, 24($sp)
	sw	W, 20($sp)
	jalr	$25
	nop
	lw	$31, 28($sp)
	lw	$28, 24($sp)
	lw	W, 20($sp)
	jr	$31
	addiu	$sp, $sp, 32

/* ---------------------------------------------------------------- what the machine calls: it goes into the list
 *
 * The list grows down, to FAST: the entry behind the last one is written there.  So the next one comes here with a FAST
 * that is not that of the machine, as when the speed has changed, and goes the slow way */

	.align	4
	.globl	sound_step
	.type	sound_step, @function
	.ent	sound_step
sound_step:				/* (uint32_t now) */
	lw	$7, %got(sound_w)($28)
	lw	$8, FASTP($7)
	lw	$9, FAST($7)
	lw	$10, BASE($7)
	lbu	$8, 0($8)
	lw	$11, TOP($7)
	subu	$10, $4, $10
	bne	$8, $9, 1f
	srl	$8, $10, 18
	bnez	$8, 1f
	sll	$10, $10, 14
	ori	$10, $10, EVENT << 8
	sw	$10, -4($11)
	addiu	$11, $11, -4
	jr	$31
	sw	$11, TOP($7)
1:	lw	$25, %call16(sound_step_slow)($28)
	jr	$25
	nop
	.end	sound_step

	.align	4
	.globl	sound_write
	.type	sound_write, @function
	.ent	sound_write
sound_write:				/* (uint16_t a, uint8_t v, uint32_t now) */
	lw	$7, %got(sound_w)($28)
	andi	$3, $4, 0xff
	addiu	$3, $3, -0x0f		/* the register, and 1 more: so no entry is 0 or 1 */
	lw	$8, FASTP($7)
	lw	$9, FAST($7)
	lw	$10, BASE($7)
	lbu	$8, 0($8)
	lw	$11, TOP($7)
	xori	$2, $3, 23
	bne	$8, $9, 1f
	subu	$10, $6, $10
	beqz	$2, 2f			/* NR52 */
	srl	$8, $10, 18
	bnez	$8, 1f
	sll	$10, $10, 14
	sll	$3, $3, 8
	or	$10, $10, $3
	or	$10, $10, $5
	sw	$10, -4($11)
	addiu	$11, $11, -4
	jr	$31
	sw	$11, TOP($7)
2:	sltiu	$8, $5, 0x80		/* it is on already; or switched off now */
	bnez	$8, 1f
	nop
	jr	$31
1:	lw	$25, %call16(sound_write_slow)($28)
	jr	$25
	nop
	.end	sound_write

/* The register was written last where it is found first.  Else it is as in gb.snd */
	.align	4
	.globl	sound_read
	.type	sound_read, @function
	.ent	sound_read
sound_read:				/* (uint16_t a, uint32_t now) */
	lw	$7, %got(sound_w)($28)
	andi	$3, $4, 0xff
	addiu	$3, $3, -0x0f
	lw	$8, TOP($7)
	addiu	$9, $7, LIST+4*MOST
	subu	$10, $9, $8
	sltiu	$10, $10, 4*SEARCHED+1	/* not if the list is long */
	sltiu	$11, $3, 23		/* nor NR52, and what is behind it */
	and	$10, $10, $11
	beqz	$10, 3f
	addu	$10, $7, $3
	beq	$8, $9, 2f
	lbu	$10, ALWAYS_1($10)
1:	lw	$2, 0($8)
	addiu	$8, $8, 4
	srl	$11, $2, 8
	andi	$11, $11, 63
	beq	$11, $3, 4f
	or	$2, $2, $10
	bne	$8, $9, 1b
2:	lw	$2, SND($7)
	addu	$2, $2, $3
	lbu	$2, S_REG-1($2)
	nop
	or	$2, $2, $10
4:	jr	$31
	andi	$2, $2, 0xff
3:	lw	$25, %call16(sound_read_slow)($28)
	jr	$25
	nop
	.end	sound_read

/* ---------------------------------------------------------------- the noise of 7 bits while it is very fast
 *
 * uint32_t sound_tone(struct sound_work *s, uint32_t a, uint32_t x, uint32_t per, uint32_t n): n whole samples; a: 7
 * bits of the register, turned over, the one that goes out first at the top; x: the place of the next step; per: from
 * one to the next; it gives back a behind them.
 *
 * It is a tone, and wants the fine kernel, with up to 12 changes in a sample.  They go up and down in turn and are
 * all of the same height.  So the numbers of the kernel are only added and subtracted, two in a register (PAIRS), and
 * multiplied once, when nothing more comes to them.
 * P0 to P7 are the 16 places from an even sample on; two samples later they move down by one register.  The odd sample
 * begins at the second half of P0 and has a table for that; its last place is behind P7: it comes with the first one
 * into PQ.
 * A half can be negative, and then the other one is 1 less; but it has to fit into 16 bits when it is taken out.  The
 * highest for all periods up to 48 * 125 (TONE), from all places and bits on, is 32113; with 56 * 125 it would be too
 * much.  test/sound_fast.c counts that */
#undef A
#undef X
#undef PER
#undef D
#undef K
#undef EACH
#undef TO
#undef N
#undef C
#undef P
#define A	$5			/* 4 * the bits */
#define X	$6			/* the next step in this sample */
#define PER	$7
#define CHANGES	$2			/* the top: a step at X is one; and so on */
#define KP_	$3			/* W + 32 * the line of the kernel */
#define Y_	$24
#define NEXT_	$16			/* the first step in the next sample */
#define D	$17
#define FAR	$18			/* EACH * PER, less a sample */
#define TO	$19			/* W + 4 * the sample */
#define N_	$20
#define EACH	$21			/* so many steps are in each sample, or one more */
#define PQ	$22
#define BITS_	$25			/* 32 of them from A on */
#define P0	$8
#define P1	$9
#define P2	$10
#define P3	$11
#define P4	$12
#define P5	$13
#define P6	$14
#define P7	$15

/* a change, and then the one behind it */
.macro	change	op, table, p
	sllv	CHANGES, CHANGES, KP_
	mul	KP_, KP_, PER
	sll	CHANGES, CHANGES, 1
	addu	X, X, KP_		/* its place */
	srl	KP_, X, 4
	andi	KP_, KP_, 0x3e0
	addu	KP_, KP_, W
	lw	AT, \table(KP_)
	lw	Y_, \table+4(KP_)
	addu	X, X, PER
	\op	\p, \p, AT
	lw	AT, \table+8(KP_)
	\op	P1, P1, Y_
	lw	Y_, \table+12(KP_)
	\op	P2, P2, AT
	lw	AT, \table+16(KP_)
	\op	P3, P3, Y_
	lw	Y_, \table+20(KP_)
	\op	P4, P4, AT
	lw	AT, \table+24(KP_)
	\op	P5, P5, Y_
	lw	Y_, \table+28(KP_)
	\op	P6, P6, AT
	clz	KP_, CHANGES
.endm
/* a sample */
.macro	sample	table, p
	addu	BITS_, A, W
	lw	BITS_, LEVELS(BITS_)
	addu	Z, NEXT_, FAR
	sra	Y_, Z, 31
	subu	A, Y_, EACH		/* less so many steps are in it */
	and	Y_, Y_, PER
	move	X, NEXT_
	addu	NEXT_, Z, Y_
	sll	CHANGES, BITS_, 1
	xor	CHANGES, CHANGES, BITS_
	srlv	CHANGES, CHANGES, A
	sllv	CHANGES, CHANGES, A	/* only those of this sample */
	addiu	A, A, 32-7-2
	srlv	A, BITS_, A
	beqz	CHANGES, 3f
	andi	A, A, 0x1fc
	bltz	BITS_, 2f		/* it is 1, and the first change goes down */
	clz	KP_, CHANGES
1:	change	addu, \table, \p
	beqz	CHANGES, 3f
	addu	P7, P7, Y_
2:	change	subu, \table, \p
	bnez	CHANGES, 1b
	subu	P7, P7, Y_
3:
.endm

	.globl	sound_tone
	.hidden	sound_tone
	.type	sound_tone, @function
	.ent	sound_tone
sound_tone:
	addiu	$sp, $sp, -32
	sw	$16, 4($sp)
	sw	$17, 8($sp)
	sw	$18, 12($sp)
	sw	$19, 16($sp)
	sw	$20, 20($sp)
	sw	$21, 24($sp)
	sw	$22, 28($sp)
	lw	N_, 32+16($sp)
	li	FAR, 16384
	divu	$0, FAR, PER
	lhu	D, AMP+12(W)
	srl	TO, X, 14
	sll	TO, TO, 2
	addu	TO, TO, W
	andi	NEXT_, X, 0x3fff
	sll	A, A, 2
	sw	W, LOUD(W)
	mflo	EACH
	mul	Y, EACH, PER
	li	P0, 0
	li	P1, 0
	li	P2, 0
	subu	FAR, Y, FAR
	li	P3, 0
	li	P4, 0
	li	P5, 0
	li	P6, 0
	li	P7, 0
5:	blez	N_, 6f			/* only what is in the registers */
	li	PQ, 0
	sample	PAIRS, P0
	li	AT, 1
	beq	N_, AT, 6f
	nop
	sample	PAIRS+1024, PQ
6:	sll	Z, PQ, 16
	sra	Z, Z, 16
	subu	PQ, PQ, Z
	addu	P0, P0, PQ
	sll	Y, P0, 16
	sra	Y, Y, 16
	subu	P0, P0, Y
	lw	AT, ACC(TO)
	sra	P0, P0, 16
	mul	Y, Y, D
	lw	Y_, ACC+4(TO)
	mul	P0, P0, D
	addiu	N_, N_, -2
	addu	AT, AT, Y
	sw	AT, ACC(TO)
	addu	Y_, Y_, P0
	sw	Y_, ACC+4(TO)
	move	P0, P1
	move	P1, P2
	move	P2, P3
	move	P3, P4
	move	P4, P5
	move	P5, P6
	move	P6, P7
	move	P7, Z
	slti	AT, N_, -15		/* and the 16 places behind the last one */
	beqz	AT, 5b
	addiu	TO, TO, 8
	srl	$2, A, 2
	lw	$16, 4($sp)
	lw	$17, 8($sp)
	lw	$18, 12($sp)
	lw	$19, 16($sp)
	lw	$20, 20($sp)
	lw	$21, 24($sp)
	lw	$22, 28($sp)
	jr	$31
	addiu	$sp, $sp, 32
	.end	sound_tone
