/* SPDX-License-Identifier: MIT
 *
 * sound_mips.S: the inner loops of sound.c for the console's processor.  Each has a simple version in C there, and
 * test/both.c compares what is heard.
 */
#define MANY 128			/* sound.c has the same */
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext */
	.text

/* sound_voice(at, step, level, volumes, sum, many, from, by): a voice with one level, so many samples.  at is where it is in
 * from[], 1000h for each; from lies at a multiple of 16 * MANY, by at one of 2048, so their places are only put together. */
#define AT $4
#define STEP $5
#define LEVEL $6
#define LEFT $7
#define RIGHT $8
#define SUM $9
#define END $10
#define FROM $11
#define BY $12
#define A0 $2
#define A1 $3
#define A2 $13
#define A3 $14
#define B0 $15
#define B1 $24
#define B2 $25
#define B3 $1

/* the sum of the four, and then its place in the sums.  loud: 1 if it can turn over */
.macro sample loud=0
	srl	A3, AT, 1
	srl	B3, AT, 11
	andi	A3, A3, 0xff << 3	/* which four numbers */
	andi	B3, B3, 0x3ff << 1	/* which four samples */
	addu	A3, A3, BY
	addu	B3, B3, FROM
	lh	A0, 0(A3)
	lh	B0, 0(B3)
	lh	A1, 2(A3)
	lh	B1, 2(B3)
	lh	A2, 4(A3)
	lh	B2, 4(B3)
	mul	A0, A0, B0
	lh	A3, 6(A3)
	mul	A1, A1, B1
	lh	B3, 6(B3)
	mul	A2, A2, B2
	addu	AT, AT, STEP
	mul	A3, A3, B3
	sra	A0, A0, 10
	sra	A1, A1, 10
	addu	A0, A0, A1
	sra	A2, A2, 10
	addu	A0, A0, A2
	sra	A3, A3, 10
	.if	\loud			/* after three it turns over, and with the last one it is cut off */
	sll	A0, A0, 16
	sra	A0, A0, 16
	.endif
	addu	A0, A0, A3
	.if	\loud
	sra	A1, A0, 15
	sra	A2, A0, 31
	bne	A1, A2, 3f
	.endif
	sra	A0, A0, 1
2:	mul	A0, A0, LEVEL
	lw	A3, 0(SUM)
	addiu	SUM, SUM, 4
	sra	A0, A0, 11
	mul	A1, A0, LEFT
	mul	A2, A0, RIGHT		/* it is 1024 times as much: the upper half is what counts */
.endm
.macro begin
	lb	LEFT, 0($7)
	lw	SUM, 16($29)
	lw	END, 20($29)
	sll	RIGHT, RIGHT, 10
	sll	END, END, 2
	lw	FROM, 24($29)
	addu	END, END, SUM
	lw	BY, 28($29)
.endm

	.section .text.sound_voice, "ax", @progbits
	.globl	sound_voice
	.align	4
	.ent	sound_voice
sound_voice:
	lb	RIGHT, 1($7)
	begin
1:	sample
	sra	A1, A1, 6
	srl	A2, A2, 16
	sll	A2, A2, 16
	addu	A3, A3, A1
	addu	A3, A3, A2
	bne	SUM, END, 1b
	sw	A3, -4(SUM)
	jr	$31
	nop
	.end	sound_voice

/* the same into both sums; the other one lies MANY samples further */
	.section .text.sound_voice_twice, "ax", @progbits
	.globl	sound_voice_twice
	.align	4
	.ent	sound_voice_twice
sound_voice_twice:
	lb	RIGHT, 1($7)
	begin
1:	sample
	lw	B0, 4*MANY-4(SUM)
	sra	A1, A1, 6
	srl	A2, A2, 16
	sll	A2, A2, 16
	addu	A1, A1, A2
	addu	A3, A3, A1
	addu	B0, B0, A1
	sw	A3, -4(SUM)
	bne	SUM, END, 1b
	sw	B0, 4*MANY-4(SUM)
	jr	$31
	nop
	.end	sound_voice_twice

/* one that can be too loud, or make the sum too loud, or gets lower by the same with each sample */
#define LESS $16
	.section .text.sound_voice_loud, "ax", @progbits
	.globl	sound_voice_loud
	.align	4
	.ent	sound_voice_loud
sound_voice_loud:
	lb	RIGHT, 1($7)
	begin
	sw	LESS, 0($29)			/* the four words there are ours */
	lw	LESS, 32($29)
1:	sample	1
	andi	B0, A3, 0xffff
	srl	B1, A3, 16
	sra	A1, A1, 6
	sra	A2, A2, 16
	addu	A1, A1, B0
	addu	A2, A2, B1
	or	B0, A1, A2
	srl	B0, B0, 16
	bnez	B0, 4f				/* one of them turned over */
	subu	LEVEL, LEVEL, LESS
5:	andi	A1, A1, 0xffff
	sll	A2, A2, 16
	or	A1, A1, A2
	bne	SUM, END, 1b
	sw	A1, -4(SUM)
	jr	$31
	lw	LESS, 0($29)
3:	ori	A0, $0, 0x3fff
	b	2b
	xor	A0, A0, A2
4:	srl	B0, A1, 16			/* below 0: 0, above FFFFh: that */
	sra	B1, A1, 31
	nor	B1, B1, $0
	movn	A1, B1, B0
	srl	B0, A2, 16
	sra	B1, A2, 31
	nor	B1, B1, $0
	b	5b
	movn	A2, B1, B0
	.end	sound_voice_loud

/* ---------------------------------------------------------------- echo and volume */

/* the block mixer of sound.c.  Before its sums are the last samples that the filter got, and each one that it gets goes to the
 * place of the sum of the voices that is not needed any more */
#define RING_	(32 + 8*MANY)
#define DRY_	(32 + 8*MANY + 4)
#define WET_	(32 + 8*MANY + 8)
#define END_	(32 + 8*MANY + 12)
#define TO_	(32 + 8*MANY + 16)
#define BACK_	(32 + 8*MANY + 20)
#define MAIN_	(32 + 8*MANY + 24)
#define ECHO_	(32 + 8*MANY + 32)
#define BY_	(32 + 8*MANY + 40)
#define AHEAD_	(32 + 8*MANY + 72)			/* 32 bytes for each side; the last word is what the filter gave last */

#define DRY	$5
#define WET	$6
#define RING	$7
#define TO	$8
#define LAST	$9
#define BACK	$10
#define MAIN	$11
#define MAIN1	$12
#define ECHO	$13
#define ECHO1	$14
#define FILTER	$15
#define T	$2
#define U	$3
#define W	$1
#define GOT	$24
#define GOT1	$25

/* what the filter gave, \got, into the echo; T is what it got.  A sum lies 32768 higher than it is */
.macro into_echo side, got
	lhu	U, 2*\side(WET)
	lhu	W, 2*\side(DRY)
	sh	T, 2*\side(DRY)
	mul	T, \got, BACK
	sra	T, T, 7
	addu	U, U, T
	srl	T, U, 16
	srl	U, U, 1
	bnez	T, 8\side\()f
	sll	U, U, 1
1\side:	xori	U, U, 0x8000
	sh	U, 2*\side(RING)
.endm
/* and what is heard: this and the voices.  One instruction must come behind it, then heard_end */
.macro heard side, got, main, echo
	addiu	W, W, -32768
	mul	W, W, \main
	mul	T, \got, \echo
	sra	W, W, 7
	sra	T, T, 7
	addu	W, W, T
	sll	T, W, 16
	sra	T, T, 16
	bne	T, W, 9\side\()f
.endm
.macro cut_off side
8\side:	sra	U, U, 31		/* 0 or 65534 */
	nor	U, U, $0
	b	1\side\()b
	sll	U, U, 1
9\side:	sra	W, W, 31
	b	2\side\()b
	xori	W, W, 0x7fff
.endm

/* sound_mix_first(mixer): from mixer.dry to mixer.end, both sides; of the filter only the oldest sample counts */
.macro first side, got
	lh	T, 2*\side(RING)
	lh	\got, 2*\side-28(DRY)
	sra	T, T, 1
	mul	\got, \got, FILTER
	sra	\got, \got, 7
	sll	\got, \got, 1
	into_echo \side, \got
.endm
	.section .text.sound_mix_first, "ax", @progbits
	.globl	sound_mix_first
	.align	4
	.ent	sound_mix_first
sound_mix_first:
	lw	DRY, DRY_($4)
	lw	WET, WET_($4)
	lw	RING, RING_($4)
	lw	TO, TO_($4)
	lw	LAST, END_($4)
	lw	BACK, BACK_($4)
	lw	MAIN, MAIN_($4)
	lw	MAIN1, MAIN_+4($4)
	lw	ECHO, ECHO_($4)
	lw	ECHO1, ECHO_+4($4)
	lw	FILTER, BY_($4)
3:	first	0, GOT
	heard	0, GOT, MAIN, ECHO
	addiu	TO, TO, 4
20:	sh	W, -4(TO)
	first	1, GOT1
	heard	1, GOT1, MAIN1, ECHO1
	addiu	DRY, DRY, 4
21:	addiu	WET, WET, 4
	addiu	RING, RING, 4
	bne	DRY, LAST, 3b
	sh	W, -2(TO)
	sw	GOT, AHEAD_+28($4)
	jr	$31
	sw	GOT1, AHEAD_+60($4)
	cut_off 0
	cut_off 1
	.end	sound_mix_first

/* sound_mix_all(mixer, side): one side, the whole filter.  N0 is the sum for the next sample without that one, N6 is the
 * sum for the seventh one, of which only the first part is there: so a sample is needed once, and no old one */
#undef MAIN1
#undef ECHO1
#undef FILTER
#undef GOT1
#define C0	$12
#define C1	$14
#define C2	$15
#define C3	$25
#define C4	$16
#define C5	$17
#define C6	$18
#define C7	$19
#define N0	$20
#define N1	$21
#define N2	$22
#define N3	$23
#define N4	$28
#define N5	$30
#define N6	$31
.macro tap to, next, number
	mul	U, T, \number
	sra	U, U, 6
	addu	\to, \next, U
.endm
	.section .text.sound_mix_all, "ax", @progbits
	.globl	sound_mix_all
	.align	4
	.ent	sound_mix_all
sound_mix_all:
	addiu	$29, $29, -48
	sw	$16, 0($29)
	sw	$17, 4($29)
	sw	$18, 8($29)
	sw	$19, 12($29)
	sw	$20, 16($29)
	sw	$21, 20($29)
	sw	$22, 24($29)
	sw	$23, 28($29)
	sw	$28, 32($29)
	sw	$30, 36($29)
	sw	$31, 40($29)
	sll	T, $5, 1
	sll	U, $5, 2
	addu	$1, $4, U
	lw	MAIN, MAIN_($1)
	lw	ECHO, ECHO_($1)
	lw	WET, WET_($4)
	lw	RING, RING_($4)
	lw	TO, TO_($4)
	lw	LAST, END_($4)
	addu	WET, WET, T
	addu	RING, RING, T
	addu	TO, TO, T
	addu	LAST, LAST, T
	lw	BACK, BACK_($4)
	lw	C0, BY_($4)
	lw	C1, BY_+4($4)
	lw	C2, BY_+8($4)
	lw	C3, BY_+12($4)
	lw	C4, BY_+16($4)
	lw	C5, BY_+20($4)
	lw	C6, BY_+24($4)
	lw	C7, BY_+28($4)
	lw	DRY, DRY_($4)
	sll	$1, U, 3
	addu	$4, $4, $1
	addu	DRY, DRY, T
	lw	N0, AHEAD_($4)
	lw	N1, AHEAD_+4($4)
	lw	N2, AHEAD_+8($4)
	lw	N3, AHEAD_+12($4)
	lw	N4, AHEAD_+16($4)
	lw	N5, AHEAD_+20($4)
	lw	N6, AHEAD_+24($4)
3:	lh	T, 0(RING)
	sll	N0, N0, 16
	sra	T, T, 1
	mul	U, T, C7
	sra	N0, N0, 16
	sra	U, U, 6
	addu	GOT, N0, U
	sll	W, GOT, 16
	sra	W, W, 16
	bne	W, GOT, 5f
	mul	U, T, C6
4:	sra	U, U, 6
	addu	N0, N1, U
	tap	N1, N2, C5
	tap	N2, N3, C4
	tap	N3, N4, C3
	tap	N4, N5, C2
	tap	N5, N6, C1
	mul	N6, T, C0
	sra	GOT, GOT, 1
	sll	GOT, GOT, 1
	sra	N6, N6, 6
	into_echo 0, GOT
	heard	0, GOT, MAIN, ECHO
	addiu	TO, TO, 4
20:	addiu	DRY, DRY, 4
	addiu	WET, WET, 4
	addiu	RING, RING, 4
	bne	DRY, LAST, 3b
	sh	W, -4(TO)
	sw	N0, AHEAD_($4)
	sw	N1, AHEAD_+4($4)
	sw	N2, AHEAD_+8($4)
	sw	N3, AHEAD_+12($4)
	sw	N4, AHEAD_+16($4)
	sw	N5, AHEAD_+20($4)
	sw	N6, AHEAD_+24($4)
	sw	GOT, AHEAD_+28($4)
	lw	$16, 0($29)
	lw	$17, 4($29)
	lw	$18, 8($29)
	lw	$19, 12($29)
	lw	$20, 16($29)
	lw	$21, 20($29)
	lw	$22, 24($29)
	lw	$23, 28($29)
	lw	$28, 32($29)
	lw	$30, 36($29)
	lw	$31, 40($29)
	jr	$31
	addiu	$29, $29, 48
5:	sra	GOT, GOT, 31
	b	4b
	xori	GOT, GOT, 0x7fff
	cut_off 0
	.end	sound_mix_all
