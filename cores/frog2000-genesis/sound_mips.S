/* SPDX-License-Identifier: MIT
 *
 * sound_mips.S: the inner loops of sound_fast.c for the console's processor.  Each has a simple version in C there,
 * and test/sound_fast.sh runs both beside fm.c, psg.c and sound.c.
 *
 * sound_run() calculates samples of one channel.  One turn of a loop is one sample, all four operators: everything it
 * needs is in registers, but for the two tables and the sum.  There is a loop for each algorithm and each set of
 * operators that are silent, made by the macros below; only the few that a game uses come into the instruction cache,
 * about 240 bytes each.  At the end of a loop sound_event moves the envelopes on, or ends the function.
 *
 * An operator:
 *	place = (phase >> 9) + (modulation without its lowest bit): 11 bits, even
 *	loss = t.sine[] at the lower 10 bits of it
 *	out = the word at power[operator] + loss; and below 0, if bit 10 of the place is 1
 *	phase += step
 *
 * sound_mix() and sound_noise() put the FM channels and the PSG together.
 *
 * Registers are named below, for sound_run() and for the other two apart.  $1 to $3 are for a moment only.
 * No source of an emulator was read for it.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.text

#define W	$4			/* struct work */
#define P1	$5			/* phases */
#define P2	$6
#define P3	$7
#define P4	$8
#define S1	$9			/* what they move on by */
#define S2	$10
#define S3	$11
#define S4	$12
#define A1	$13			/* power[] with the attenuation */
#define A2	$14
#define A3	$15
#define A4	$24
#define O1	$16			/* what they gave last */
#define O2	$17
#define O3	$18
#define O4	$19
#define B1	$20			/* and S1 before that */
#define TO	$21			/* the sum */
#define END	$22			/* as far as nothing changes */
#define SINE	$23
#define EVEN	$25			/* -2 */
#define TURN	$30			/* 9 - feedback */
#define MASK	$31			/* -2, without feedback 0 */
#define TWICE	$28
#define T	$2
#define U	$3
#define X	$1

/* where sound_fast.c keeps them */
#define PHASE	0
#define STEP	16
#define POWER	32
#define OUT	48
#define BEFORE	64
#define TOS	68
#define STOPS	72
#define TURNS	76
#define MASKS	80
#define TWICES	84
#define SINES	88
#define CODE	92
#define WHEN	96			/* one word for each operator */
#define ENV	112			/* 28 bytes for each */
#define E_TURN	0
#define E_GAPS	4
#define E_TWICE	8
#define E_INC	12
#define E_LIMIT	16
#define E_UNIT	20
#define E_BASE	24

/* The loop for an algorithm and the operators that are silent (bit 0: S1).  by2, by3, by4: what changes the phase of
 * S2, S3, S4; heard: what is heard; both without the silent ones.  S3 takes what S1 and S2 gave in the sample before,
 * S4 what S2 gave then: so S3 and S1 come first, side by side, then S4 and S2.  A silent operator has given 0 before,
 * and is left out. */
.macro way name, off, by2, by3, by4, heard
	.align	2
\name:
	/* S3 and S1 */
	.ifeq	\off & 4
	.if	\by3 == 1
	and	O3, O1, EVEN
	.elseif	\by3 == 2
	and	O3, O2, EVEN
	.elseif	\by3 == 3
	addu	O3, O1, O2
	and	O3, O3, EVEN
	.endif
	.endif
	.ifeq	\off & 1
	addu	T, O1, B1
	move	B1, O1
	srav	T, T, TURN
	.endif
	.ifeq	\off & 4
	.if	\by3
	srl	U, P3, 9
	addu	O3, O3, U
	.else
	srl	O3, P3, 9
	.endif
	.endif
	.ifeq	\off & 1
	and	T, T, MASK
	srl	X, P1, 9
	.endif
	.ifeq	\off & 4
	andi	U, O3, 0x400
	andi	O3, O3, 0x3fe
	addu	O3, O3, SINE
	.endif
	.ifeq	\off & 1
	addu	T, T, X
	andi	X, T, 0x400
	andi	T, T, 0x3fe
	.endif
	.ifeq	\off & 4
	lhu	O3, 0(O3)
	addu	P3, P3, S3
	.endif
	.ifeq	\off & 1
	addu	T, T, SINE
	lhu	O1, 0(T)
	.endif
	.ifeq	\off & 4
	addu	O3, O3, A3
	.endif
	.ifeq	\off & 1
	addu	P1, P1, S1
	.endif
	.ifeq	\off & 4
	lh	O3, 0(O3)
	.endif
	.ifeq	\off & 1
	addu	O1, O1, A1
	lh	O1, 0(O1)
	.endif
	.ifeq	\off & 4
	subu	T, $0, O3
	movn	O3, T, U
	.endif
	.ifeq	\off & 1
	subu	T, $0, O1
	movn	O1, T, X
	.endif
	/* S4 and S2 */
	.ifeq	\off & 8
	.if	\by4
	srl	U, P4, 9
	.else
	srl	O4, P4, 9
	.endif
	.endif
	.ifeq	\off & 2
	.if	\by2
	srl	X, P2, 9
	.endif
	.endif
	.ifeq	\off & 8
	.if	\by4 == 1
	and	O4, O1, EVEN
	.elseif	\by4 == 2
	and	O4, O2, EVEN
	.elseif	\by4 == 4
	and	O4, O3, EVEN
	.elseif	\by4 == 5
	addu	O4, O3, O1
	and	O4, O4, EVEN
	.elseif	\by4 == 6
	addu	O4, O3, O2
	and	O4, O4, EVEN
	.endif
	.endif
	.ifeq	\off & 2
	.if	\by2
	.if	(\by4 == 1) & ((\off & 8) == 0)
	addu	O2, O4, X
	.else
	and	O2, O1, EVEN
	addu	O2, O2, X
	.endif
	.else
	srl	O2, P2, 9
	.endif
	.endif
	.ifeq	\off & 8
	.if	\by4
	addu	O4, O4, U
	.endif
	andi	U, O4, 0x400
	andi	O4, O4, 0x3fe
	.endif
	.ifeq	\off & 2
	andi	X, O2, 0x400
	andi	O2, O2, 0x3fe
	.endif
	.ifeq	\off & 8
	addu	O4, O4, SINE
	lhu	O4, 0(O4)
	.endif
	.ifeq	\off & 2
	addu	O2, O2, SINE
	lhu	O2, 0(O2)
	.endif
	.ifeq	\off & 8
	addu	P4, P4, S4
	addu	O4, O4, A4
	.endif
	.ifeq	\off & 2
	addu	P2, P2, S2
	.endif
	.ifeq	\off & 8
	lh	O4, 0(O4)
	.endif
	.ifeq	\off & 2
	addu	O2, O2, A2
	lh	O2, 0(O2)
	.endif
	.ifeq	\off & 8
	subu	T, $0, O4
	movn	O4, T, U
	.endif
	.ifeq	\off & 2
	subu	T, $0, O2
	movn	O2, T, X
	.endif
	/* what is heard: 9 bits of each, the sum again cut to 9 bits */
	lh	U, 0(TO)
	addiu	TO, TO, 2
	.set	many, 0
	.if	\heard & 8
	sra	T, O4, 5
	.set	many, many + 1
	.endif
	.if	\heard & 4
	.if	many
	sra	X, O3, 5
	addu	T, T, X
	.else
	sra	T, O3, 5
	.endif
	.set	many, many + 1
	.endif
	.if	\heard & 2
	.if	many
	sra	X, O2, 5
	addu	T, T, X
	.else
	sra	T, O2, 5
	.endif
	.set	many, many + 1
	.endif
	.if	\heard & 1
	.if	many
	sra	X, O1, 5
	addu	T, T, X
	.else
	sra	T, O1, 5
	.endif
	.set	many, many + 1
	.endif
	.if	many > 1
	addiu	X, T, 256
	sltiu	X, X, 512
	beqz	X, 8f
	sllv	T, T, TWICE
	addu	U, U, T
9:	bne	TO, END, \name
	sh	U, -2(TO)
	b	sound_event
	lw	END, STOPS(W)
8:	sra	T, T, 31			/* too loud: 255 or -256 */
	xori	T, T, 255
	sllv	T, T, TWICE
	b	9b
	addu	U, U, T
	.else
	sllv	T, T, TWICE
	addu	U, U, T
	bne	TO, END, \name
	sh	U, -2(TO)
	b	sound_event
	lw	END, STOPS(W)
	.endif
.endm

/* Operator i, whose envelope makes a step in the sample at TO: its power[] moves on, and it gets the sample of its
 * next step.  Both are left as they are, and the whole function ends, if the step comes to the limit.  rises: an
 * attack, which has 0 as the limit; it ends when the level comes to 0, or if there is no base. */
.macro due i, power
	.set	env, ENV + 28 * \i
	lw	T, env+E_TURN(W)
	lw	U, env+E_TWICE(W)
	lw	X, env+E_INC(W)
	srlv	U, U, T
	andi	U, U, 1
	sllv	X, X, U
	lw	U, env+E_LIMIT(W)
	addu	X, X, \power
	sltu	U, X, U
	beqz	U, .Lrises\i
	lw	U, env+E_GAPS(W)
.Lstep\i:
	move	\power, X
	addiu	T, T, 1
	srlv	U, U, T
	andi	U, U, 1				/* 1: no step at the next turn, but at the one behind it */
	addu	T, T, U
	sw	T, env+E_TURN(W)
	lw	X, env+E_UNIT(W)
	lw	T, WHEN+4*\i(W)
	sllv	X, X, U
	addu	T, T, X
	sw	T, WHEN+4*\i(W)
	lw	U, CODE(W)
	b	5b + \i * 16
	sltu	X, T, END
.endm

.macro rises i, power
	.set	env, ENV + 28 * \i
.Lrises\i:
	lw	U, env+E_BASE(W)
	subu	X, X, \power			/* n times 8 */
	beqz	U, sound_end
	subu	T, \power, U			/* the level + 1, times 8 */
	mul	X, X, T
	addiu	X, X, 1023			/* n / 16 of it, not cut but made larger */
	srl	X, X, 10
	sll	X, X, 3
	subu	X, \power, X
	addiu	U, U, 8
	beq	X, U, sound_end
	lw	T, env+E_TURN(W)
	b	.Lstep\i
	lw	U, env+E_GAPS(W)
.endm

/* sound_run(work): from .to to .stop, or to a step of an envelope that is not for here.  sound_fast.c has it in C */
	.section .text.sound_run, "ax", @progbits
	.globl	sound_run
	.globl	sound_code
	.align	4
	.type	sound_run, @function
	.ent	sound_run
sound_run:
sound_code:
	addiu	$29, $29, -48
	sw	$16, 0($29)
	sw	$17, 4($29)
	sw	$18, 8($29)
	sw	$19, 12($29)
	sw	$20, 16($29)
	sw	$21, 20($29)
	sw	$22, 24($29)
	sw	$23, 28($29)
	sw	$30, 32($29)
	sw	$31, 36($29)
	sw	$28, 40($29)			/* C counts on it: layout/near.py */
	lw	P1, PHASE(W)
	lw	P2, PHASE+4(W)
	lw	P3, PHASE+8(W)
	lw	P4, PHASE+12(W)
	lw	S1, STEP(W)
	lw	S2, STEP+4(W)
	lw	S3, STEP+8(W)
	lw	S4, STEP+12(W)
	lw	A1, POWER(W)
	lw	A2, POWER+4(W)
	lw	A3, POWER+8(W)
	lw	A4, POWER+12(W)
	lw	O1, OUT(W)
	lw	O2, OUT+4(W)
	lw	O3, OUT+8(W)
	lw	O4, OUT+12(W)
	lw	B1, BEFORE(W)
	lw	TO, TOS(W)
	lw	END, STOPS(W)
	lw	TURN, TURNS(W)
	lw	MASK, MASKS(W)
	lw	TWICE, TWICES(W)
	lw	SINE, SINES(W)
	addiu	EVEN, $0, -2
	/* TO has come to END: is that the stop?  Else the envelopes that are due, and how far it goes on without one */
sound_event:
	beq	TO, END, sound_end		/* END is the stop here */
	lw	T, WHEN(W)
	lw	U, CODE(W)
	beq	T, TO, 1f
	sltu	X, T, END
	.align	4
5:	movn	END, T, X
	lw	T, WHEN+4(W)
	beq	T, TO, 2f
	sltu	X, T, END
	movn	END, T, X
	lw	T, WHEN+8(W)
	beq	T, TO, 3f
	sltu	X, T, END
	movn	END, T, X
	lw	T, WHEN+12(W)
	beq	T, TO, 4f
	sltu	X, T, END
	jr	U
	movn	END, T, X
1:	due	0, A1
2:	due	1, A2
3:	due	2, A3
4:	due	3, A4
	rises	0, A1
	rises	1, A2
	rises	2, A3
	rises	3, A4

sound_end:
	sw	P1, PHASE(W)
	sw	P2, PHASE+4(W)
	sw	P3, PHASE+8(W)
	sw	P4, PHASE+12(W)
	sw	A1, POWER(W)
	sw	A2, POWER+4(W)
	sw	A3, POWER+8(W)
	sw	A4, POWER+12(W)
	sw	O1, OUT(W)
	sw	O2, OUT+4(W)
	sw	O3, OUT+8(W)
	sw	O4, OUT+12(W)
	sw	B1, BEFORE(W)
	sw	TO, TOS(W)
	lw	$16, 0($29)
	lw	$17, 4($29)
	lw	$18, 8($29)
	lw	$19, 12($29)
	lw	$20, 16($29)
	lw	$21, 20($29)
	lw	$22, 24($29)
	lw	$23, 28($29)
	lw	$30, 32($29)
	lw	$31, 36($29)
	lw	$28, 40($29)
	jr	$31
	addiu	$29, $29, 48

/* nothing but the envelopes */
.Lskip:	move	TO, END
	b	sound_event
	lw	END, STOPS(W)

/* S1 alone; only with feedback */
.Lfirst:
	addu	T, O1, B1
	move	B1, O1
	srav	T, T, TURN
	srl	U, P1, 9
	and	T, T, EVEN
	addu	T, T, U
	andi	U, T, 0x400
	andi	T, T, 0x3fe
	addu	T, T, SINE
	lhu	O1, 0(T)
	addiu	TO, TO, 2
	addu	O1, O1, A1
	lh	O1, 0(O1)
	addu	P1, P1, S1
	subu	T, $0, O1
	bne	TO, END, .Lfirst
	movn	O1, T, U
	b	sound_event
	lw	END, STOPS(W)

/* all loops of an algorithm: for each set of silent operators that leaves something to hear */
.macro algorithm n, by2, by3, by4, heard
	.irp	off, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
	.if	\heard & ~\off
	way	.Lway\n\()_\off, \off, (\by2 & ~\off), (\by3 & ~\off), (\by4 & ~\off), (\heard & ~\off)
	.endif
	.endr
.endm
	algorithm 0, 1, 2, 4, 8
	algorithm 1, 0, 3, 4, 8
	algorithm 2, 0, 2, 5, 8
	algorithm 3, 1, 0, 6, 8
	algorithm 4, 1, 0, 4, 10
	algorithm 5, 1, 1, 1, 14
	algorithm 6, 1, 0, 0, 14
	algorithm 7, 0, 0, 0, 15
	.end	sound_run
	.size	sound_run, . - sound_run

	.section .rodata.sound_loops, "a", @progbits
	.globl	sound_loops
	.align	2
	.type	sound_loops, @object
sound_loops:
.macro places n, heard
	.irp	off, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
	.if	\heard & ~\off
	.half	.Lway\n\()_\off - sound_code
	.else
	.half	sound_end - sound_code		/* there is none */
	.endif
	.endr
.endm
	places	0, 8
	places	1, 8
	places	2, 8
	places	3, 8
	places	4, 10
	places	5, 14
	places	6, 14
	places	7, 15
	.half	.Lskip - sound_code, .Lfirst - sound_code
	.size	sound_loops, . - sound_loops

/* The sum of both chips, one sample after the other.  v = 16 x the FM channels + psg - steady / 1024; steady += v;
 * and v, cut to 16 bits, twice */
#define FROM	$8
#define MIXED	$9
#define STEADY	$10
#define V	$11
#define HALF	$12
#define M_FROM	0
#define M_TO	4
#define M_STEADY 8
#define M_HALF	12
#define M_PIECES 16
#define M_SHIFT	20
#define M_TAP	24
#define M_PART	28

/* v is too large for 16 bits: 0x7fff or -0x8000, in both halves of U and T */
.macro	most
	sra	U, V, 31
	xori	U, U, 0x7fff
	sll	U, U, 16
	b	3b
	srl	T, U, 16
.endm

/* sound_mix(mix, n, psg, first): n samples with one value of the PSG, but another one for the first of them */
#define PSG	$6
#define FIRST	$7
	.section .text.sound_mix, "ax", @progbits
	.globl	sound_mix
	.align	4
	.type	sound_mix, @function
	.ent	sound_mix
sound_mix:
	lw	FROM, M_FROM($4)
	lw	HALF, M_HALF($4)
	lw	MIXED, M_TO($4)
	lh	V, 0(FROM)
	lw	STEADY, M_STEADY($4)
	sll	$5, $5, 1
	sll	V, V, 4
	srav	FIRST, FIRST, HALF
	addu	$5, $5, FROM
	srav	PSG, PSG, HALF
	b	2f
	addu	V, V, FIRST
1:	lh	V, 0(FROM)
	addiu	MIXED, MIXED, 4
	sll	V, V, 4
	addu	V, V, PSG
2:	sra	T, STEADY, 10
	subu	V, V, T
	sll	U, V, 16
	sra	T, U, 16
	addu	STEADY, STEADY, V
	addiu	FROM, FROM, 2
	bne	T, V, 4f
	srl	T, U, 16
3:	or	U, U, T
	bne	FROM, $5, 1b
	sw	U, 0(MIXED)
	addiu	MIXED, MIXED, 4
	sw	FROM, M_FROM($4)
	sw	MIXED, M_TO($4)
	jr	$31
	sw	STEADY, M_STEADY($4)
4:	most
	.end	sound_mix
	.size	sound_mix, . - sound_mix

/* sound_noise(mix, n, tones, pieces): n samples with the noise, when it shifts each 10 units, 2 or 3 times in a
 * sample.  pieces[left][the lowest bits of the register] says how much of the sample is up */
#define TONES	$6
#define PIECES	$7
#define AT	$13			/* in pieces[] */
#define NOISE	$14			/* the register */
#define TAP	$15
#define LAST	$24
	.section .text.sound_noise, "ax", @progbits
	.globl	sound_noise
	.align	4
	.type	sound_noise, @function
	.ent	sound_noise
sound_noise:
	lw	FROM, M_FROM($4)
	lw	MIXED, M_TO($4)
	lw	STEADY, M_STEADY($4)
	lw	HALF, M_HALF($4)
	lw	AT, M_PIECES($4)
	lw	NOISE, M_SHIFT($4)
	lw	TAP, M_TAP($4)
	sll	$5, $5, 1
	addu	$5, $5, FROM
	beq	AT, PIECES, 6f			/* in the first of them a shift is due */
	addiu	LAST, PIECES, 80
1:	andi	T, NOISE, 7
2:	addu	T, T, AT
	lbu	T, 0(T)
	lh	V, 0(FROM)
	addu	T, T, $4
	lw	T, M_PART(T)
	sll	V, V, 4
	addiu	FROM, FROM, 2
	addu	T, T, TONES
	srav	T, T, HALF
	addu	V, V, T
	sra	T, STEADY, 10
	subu	V, V, T
	addu	STEADY, STEADY, V
	srlv	T, NOISE, TAP			/* two shifts at once */
	xor	T, T, NOISE
	andi	T, T, 3
	sll	T, T, 14
	srl	NOISE, NOISE, 2
	or	NOISE, NOISE, T
	sll	U, V, 16
	sra	T, U, 16
	addiu	AT, AT, 8
	bne	T, V, 4f
	srl	T, U, 16
3:	or	U, U, T
	beq	AT, LAST, 5f
	addiu	MIXED, MIXED, 4
	bne	FROM, $5, 1b
	sw	U, -4(MIXED)
7:	sw	FROM, M_FROM($4)
	sw	MIXED, M_TO($4)
	sw	STEADY, M_STEADY($4)
	sw	AT, M_PIECES($4)
	jr	$31
	sw	NOISE, M_SHIFT($4)
4:	most
5:	sw	U, -4(MIXED)
	beq	FROM, $5, 7b
	move	AT, PIECES
6:	srlv	T, NOISE, TAP			/* and the third */
	xor	T, T, NOISE
	andi	T, T, 1
	sll	T, T, 15
	srl	NOISE, NOISE, 1
	or	NOISE, NOISE, T
	b	2b
	andi	T, NOISE, 7
	.end	sound_noise
	.size	sound_noise, . - sound_noise
