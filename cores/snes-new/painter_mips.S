/* SPDX-License-Identifier: MIT
 *
 * painter_mips.S: the inner loops of painter.c for the console's processor.  Each has a simple version in C there, and
 * test/painter.c compares the pictures.  From the test piece step1/painter_asm.S; no source of an emulator was read
 * for it.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext and ins, which the console has */
	.text

#define PITCH 512
/* draw_items(items, n, rows, to, from): $4 item, $5 its end, $6 rows, $7 where the block lies, 16($29) the first row of the
 * tile; 4 bits a dot */
#define IT $4
#define END $5
#define ROWS $6
#define N $16
#define TO $7
#define FROM $17
#define SRC $8
#define DST $9
#define PA $10
#define MASK $11
#define STEP $12
#define W $13
#define T0 $14
#define T1 $15
#define C0 $24
#define C1 $25
#define PB $2
#define T2 $3

/* a full row of 8 dots, two at a time from the table of pairs; aligned, not aligned, and right to left */
.macro lookup
	ins	PA, W, 2, 8
	srl	T0, W, 8
	lw	C0, 0(PA)
	ins	PB, T0, 2, 8
	srl	T1, W, 16
	lw	C1, 0(PB)
	ins	PA, T1, 2, 8
	srl	T0, W, 24
.endm
.macro pairs_even
	lookup
	sw	C0, 0(DST)
	lw	C0, 0(PA)
	ins	PB, T0, 2, 8
	sw	C1, 4(DST)
	lw	C1, 0(PB)
	sw	C0, 8(DST)
	sw	C1, 12(DST)
.endm
.macro pairs_odd
	lookup
	swr	C0, 0(DST)
	swl	C0, 3(DST)
	lw	C0, 0(PA)
	ins	PB, T0, 2, 8
	swr	C1, 4(DST)
	swl	C1, 7(DST)
	lw	C1, 0(PB)
	swr	C0, 8(DST)
	swl	C0, 11(DST)
	swr	C1, 12(DST)
	swl	C1, 15(DST)
.endm
.macro turned r o
	sh	\r, \o+2(DST)
	srl	\r, \r, 16
	sh	\r, \o(DST)
.endm
.macro pairs_back
	lookup
	turned	C0 12
	lw	C0, 0(PA)
	ins	PB, T0, 2, 8
	turned	C1 8
	lw	C1, 0(PB)
	turned	C0 4
	turned	C1 0
.endm
.macro one k o
	ext	T0, W, 4*\k, 4
	beqz	T0, 1f
	ins	PA, T0, 1, 4
	lhu	C0, 0(PA)
	sh	C0, \o(DST)
1:
.endm
.macro holes o0 o1 o2 o3 o4 o5 o6 o7
	and	W, W, MASK
	sll	T1, W, 16
	beqz	T1, 2f
	srl	T1, W, 16
	one	0 \o0
	one	1 \o1
	one	2 \o2
	one	3 \o3
2:	beqz	T1, 3f
	nop
	one	4 \o4
	one	5 \o5
	one	6 \o6
	one	7 \o7
3:
.endm
.macro rows_of name
1:	lw	W, 0(SRC)
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	\name
	bnez	N, 1b
	addiu	DST, DST, PITCH
	bne	IT, END, next_item
	lw	SRC, 0(IT)
	b	items_end
	nop
.endm
.macro rows_holes o0 o1 o2 o3 o4 o5 o6 o7
4:	lw	W, 0(SRC)
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	holes	\o0 \o1 \o2 \o3 \o4 \o5 \o6 \o7
	bnez	N, 4b
	addiu	DST, DST, PITCH
	bne	IT, END, next_item
	lw	SRC, 0(IT)
	b	items_end
	nop
.endm

	.section .text.draw_items,"ax",@progbits	/* each loop can lie anywhere: see layout/ */
	.p2align 4
items_end:
	lw	$16, 0($29)
	lw	$17, 4($29)
	jr	$31
	addiu	$29, $29, 8
	.globl	draw_items
	.type	draw_items, @function
draw_items:
	addiu	$29, $29, -8
	sw	$16, 0($29)
	sw	$17, 4($29)
	lw	FROM, 24($29)
	sll	FROM, FROM, 2
	sll	$5, $5, 4
	addu	END, IT, $5
	lw	SRC, 0(IT)
next_item:
	lw	PA, 8(IT)
	lw	DST, 4(IT)
	lw	MASK, 12(IT)
	addiu	IT, IT, 16
	move	N, ROWS
	addu	DST, DST, TO
	andi	T0, PA, 4
	beqz	T0, 1f
	li	STEP, 4
	li	STEP, -4		/* upside down */
	subu	SRC, SRC, FROM
	subu	SRC, SRC, FROM
1:	addu	SRC, SRC, FROM
	andi	T0, PA, 1
	andi	T1, PA, 2
	ins	PA, $0, 0, 5
	beqz	T0, item_holes
	move	PB, PA
	bnez	T1, item_full_back
	nop
	andi	T0, DST, 2
	bnez	T0, item_full_odd
	nop
	rows_of	pairs_even
	.section .text.draw_items.odd,"ax",@progbits
	.p2align 2
item_full_odd:
	rows_of	pairs_odd
	.section .text.draw_items.back,"ax",@progbits
	.p2align 2
item_full_back:
	rows_of	pairs_back
	.section .text.draw_items.holes,"ax",@progbits
	.p2align 2
item_holes:
	bnez	T1, item_holes_back
	nop
	rows_holes 0 2 4 6 8 10 12 14
	.section .text.draw_items.holes_back,"ax",@progbits
	.p2align 2
item_holes_back:
	rows_holes 14 12 10 8 6 4 2 0

/* draw_items8: 8 bits a dot, two words a row */
.macro full8 o0 o1 o2 o3
	ins	PA, W, 1, 8
	srl	T0, W, 8
	lhu	C0, 0(PA)
	ins	PB, T0, 1, 8
	srl	T1, W, 16
	lhu	C1, 0(PB)
	sh	C0, \o0(DST)
	ins	PA, T1, 1, 8
	srl	T0, W, 24
	lhu	C0, 0(PA)
	sh	C1, \o1(DST)
	ins	PB, T0, 1, 8
	lhu	C1, 0(PB)
	sh	C0, \o2(DST)
	sh	C1, \o3(DST)
.endm
.macro one8 k o
	ext	T0, W, 8*\k, 8
	beqz	T0, 1f
	ins	PA, T0, 1, 8
	lhu	C0, 0(PA)
	sh	C0, \o(DST)
1:
.endm
.macro holes8 o0 o1 o2 o3
	beqz	W, 2f
	nop
	one8	0 \o0
	one8	1 \o1
	one8	2 \o2
	one8	3 \o3
2:
.endm
.macro body8 name o0 o1 o2 o3 o4 o5 o6 o7
5:	lw	W, 0(SRC)
	lw	T2, 4(SRC)
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	.ifc \name,holes8
	and	W, W, MASK
	and	T2, T2, C1
	.endif
	\name	\o0 \o1 \o2 \o3
	move	W, T2
	\name	\o4 \o5 \o6 \o7
	bnez	N, 5b
	addiu	DST, DST, PITCH
	bne	IT, END, next_item8
	lw	SRC, 0(IT)
	b	items_end
	nop
.endm
.macro widen to from		/* 4 bits for each of 4 dots -> 8 bits */
	sll	T0, \from, 8
	or	\to, \from, T0
	and	\to, \to, $1
	sll	T0, \to, 4
	or	\to, \to, T0
	lui	T0, 0x0f0f
	ori	T0, T0, 0x0f0f
	and	\to, \to, T0
	sll	T0, \to, 4
	or	\to, \to, T0
.endm
	.section .text.draw_items8,"ax",@progbits
	.p2align 4
	.globl	draw_items8
	.type	draw_items8, @function
draw_items8:
	addiu	$29, $29, -8
	sw	$16, 0($29)
	sw	$17, 4($29)
	lw	FROM, 24($29)
	sll	FROM, FROM, 3
	sll	$5, $5, 4
	addu	END, IT, $5
	lw	SRC, 0(IT)
next_item8:
	lw	PA, 8(IT)
	lw	DST, 4(IT)
	lw	MASK, 12(IT)
	addiu	IT, IT, 16
	move	N, ROWS
	addu	DST, DST, TO
	andi	T0, PA, 4
	beqz	T0, 1f
	li	STEP, 8
	li	STEP, -8
	subu	SRC, SRC, FROM
	subu	SRC, SRC, FROM
1:	addu	SRC, SRC, FROM
	andi	T2, PA, 1
	andi	T1, PA, 2
	ins	PA, $0, 0, 5
	beqz	T2, item8_holes
	move	PB, PA
	bnez	T1, item8_full_back
	nop
	body8	full8 0 2 4 6 8 10 12 14
	.section .text.draw_items8.back,"ax",@progbits
	.p2align 2
item8_full_back:
	body8	full8 14 12 10 8 6 4 2 0
	.section .text.draw_items8.holes,"ax",@progbits
	.p2align 2
item8_holes:
	lui	$1, 0x00ff
	ori	$1, $1, 0x00ff
	srl	C1, MASK, 16
	andi	MASK, MASK, 0xffff
	widen	MASK MASK
	widen	C1 C1
	bnez	T1, item8_holes_back
	nop
	body8	holes8 0 2 4 6 8 10 12 14
	.section .text.draw_items8.holes_back,"ax",@progbits
	.p2align 2
item8_holes_back:
	body8	holes8 14 12 10 8 6 4 2 0

/* m7_line(to, x, y, k): k has step of x, step of y, map, dots, palette, how many dots (a multiple of 4).  over: the dots
 * that are 0 are left out */
.macro m7px o over
	srl	$8, $6, 18		/* 7 bits of the row, 7 to be replaced */
	srl	$9, $5, 25
	ins	$8, $9, 0, 7
	addu	$8, $8, $12
	lbu	$8, 0($8)
	ext	$9, $5, 22, 3
	srl	$3, $6, 22
	ins	$9, $3, 3, 3
	ins	$9, $8, 6, 8
	addu	$9, $9, $13
	lbu	$9, 0($9)
	addu	$5, $5, $10
	.if \over
	beqz	$9, 2f
	addu	$6, $6, $11
	.else
	addu	$6, $6, $11
	.endif
	ins	$14, $9, 1, 8
	lhu	$9, 0($14)
	sh	$9, \o($4)
2:
.endm
/* the same where a step to the right does not change y: no rotation */
.macro m7fl o over
	srl	$8, $5, 25
	ins	$12, $8, 0, 7
	lbu	$8, 0($12)
	ext	$9, $5, 22, 3
	.if !\over
	addu	$5, $5, $10
	.endif
	ins	$9, $8, 6, 8
	addu	$9, $9, $13
	lbu	$9, 0($9)
	.if \over
	beqz	$9, 2f
	addu	$5, $5, $10
	.endif
	ins	$14, $9, 1, 8
	lhu	$9, 0($14)
	sh	$9, \o($4)
2:
.endm
.macro m7loop name dot over
	.section .text.\name,"ax",@progbits
	.p2align 4
	.globl	\name
	.type	\name, @function
\name:
	lw	$10, 0($7)
	lw	$11, 4($7)
	lw	$12, 8($7)
	lw	$13, 12($7)
	lw	$14, 16($7)
	lw	$15, 20($7)
	.ifc \dot,m7fl
	srl	$8, $6, 25
	sll	$8, $8, 7
	addu	$12, $12, $8
	ext	$8, $6, 22, 3
	sll	$8, $8, 3
	addu	$13, $13, $8
	.endif
1:	\dot	0 \over
	\dot	2 \over
	\dot	4 \over
	\dot	6 \over
	addiu	$15, $15, -4
	bnez	$15, 1b
	addiu	$4, $4, 8
	jr	$31
	nop
	.size	\name, .-\name
.endm
	m7loop	m7_line m7px 0
	m7loop	m7_line_flat m7fl 0
	m7loop	m7_over m7px 1
	m7loop	m7_over_flat m7fl 1

/* mix_dots(main, second, to, k): two dots at a time, red 11-15, green 6-10, bit 5 the mark, blue 0-4; k: how many dots (a
 * multiple of 4), what to do (0 a + b, 1 half of it, 2 a - b, 3 half of it, 4 only a), the tables of the brightness or 0 */
#define MAIN $4
#define SECOND $5
#define OUT $6
#define STOP $7
#define P $8
#define Q $9
#define X $10
#define M $11
#define U $12
#define F $13
#define ALL $14			/* FFDF: the colours without the mark */
#define HALF $15		/* 7BCF: halves of them */
#define TOPS $24		/* 8410: the highest bit of each */
#define LOWS $25		/* 0841: the lowest */
#define MARKS $2
#define BRIGHT $3		/* red and green */
#define BLUE $1
/* P and Q without marks -> M; Q and U are lost, and P with minus */
.macro add_up minus half
	.if \minus
	xor	P, P, ALL
	.endif
	xor	X, P, Q
	and	M, P, Q
	srl	U, X, 1
	and	U, U, HALF
	addu	M, M, U			/* half of the sum */
	.if \minus || !\half
	and	U, M, TOPS		/* more than 31? */
	beqz	U, 3f
	and	X, X, LOWS
	xor	M, M, U
	srl	Q, U, 4
	subu	Q, U, Q
	or	U, U, Q
3:	sll	M, M, 1
	or	M, M, X
	or	M, M, U
	.if \minus
	xor	M, M, ALL
	.if \half
	srl	M, M, 1
	and	M, M, HALF
	.endif
	.endif
	.endif
.endm
/* M -> the picture */
.macro show dimmed o
	.if \dimmed
	srl	P, M, 6
	ins	BRIGHT, P, 1, 10
	ins	BLUE, M, 1, 5
	lhu	P, 0(BRIGHT)
	srl	X, M, 22
	lhu	Q, 0(BLUE)
	ins	BRIGHT, X, 1, 10
	srl	U, M, 16
	or	P, P, Q
	lhu	X, 0(BRIGHT)
	ins	BLUE, U, 1, 5
	lhu	Q, 0(BLUE)
	or	X, X, Q
	ins	P, X, 16, 16
	sw	P, \o(OUT)
	.else
	srl	U, M, 5
	and	U, U, MARKS		/* green has 6 bits */
	or	M, M, U
	sw	M, \o(OUT)
	.endif
.endm
.macro two_dots minus half dimmed o part back
	lw	P, \o(MAIN)
	lw	Q, \o(SECOND)
	and	F, P, MARKS
	.if \half
	and	U, Q, MARKS
	and	X, F, U
	.else
	move	X, F
	.endif
	and	Q, Q, ALL
	bne	X, MARKS, \part
	and	P, P, ALL
	add_up	\minus \half
\back:
	show	\dimmed \o
.endm
/* not both dots take part, or not both are halved */
.macro some_dots minus half back
	beqz	F, \back
	move	M, P
	move	$16, P
	move	$17, Q
	.if \half
	srl	U, U, 5
	sll	$18, U, 16
	subu	$18, $18, U		/* FFFF where it is halved */
	.endif
	srl	F, F, 5
	sll	U, F, 16
	subu	F, U, F
	add_up	\minus 0
	.if \half
	.if \minus
	srl	U, M, 1
	and	U, U, HALF
	.else
	xor	X, $16, $17
	srl	X, X, 1
	and	X, X, HALF
	and	U, $16, $17
	addu	U, U, X
	.endif
	xor	U, U, M
	and	U, U, $18
	xor	M, M, U
	.endif
	xor	M, M, $16
	and	M, M, F
	b	\back
	xor	M, M, $16
.endm
.macro mixer name minus half dimmed
	.section .text.\name,"ax",@progbits
	.p2align 4
\name:
	two_dots \minus \half \dimmed 0 .L\name\()_p0 .L\name\()_b0
	two_dots \minus \half \dimmed 4 .L\name\()_p1 .L\name\()_b1
	addiu	MAIN, MAIN, 8
	addiu	SECOND, SECOND, 8
	bne	MAIN, STOP, \name
	addiu	OUT, OUT, 8
	b	mix_end
	nop
	.section .text.\name\().some,"ax",@progbits
	.p2align 2
.L\name\()_p0:
	some_dots \minus \half .L\name\()_b0
.L\name\()_p1:
	some_dots \minus \half .L\name\()_b1
.endm
.macro only_a name dimmed
	.section .text.\name,"ax",@progbits
	.p2align 4
\name:
	lw	M, 0(MAIN)
	addiu	MAIN, MAIN, 4
	and	M, M, ALL
	show	\dimmed 0
	bne	MAIN, STOP, \name
	addiu	OUT, OUT, 4
	b	mix_end
	nop
.endm
.macro both reg value
	li	\reg, \value
	ins	\reg, \reg, 16, 16
.endm
	.section .text.mix_dots,"ax",@progbits
	.p2align 4
mix_end:
	lw	$16, 0($29)
	lw	$17, 4($29)
	lw	$18, 8($29)
	jr	$31
	addiu	$29, $29, 16
	.globl	mix_dots
	.type	mix_dots, @function
mix_dots:
	addiu	$29, $29, -16
	sw	$16, 0($29)
	sw	$17, 4($29)
	sw	$18, 8($29)
	lw	U, 4($7)
	lw	BRIGHT, 8($7)
	lw	X, 0($7)
	sll	X, X, 1
	addu	STOP, MAIN, X
	both	ALL 0xffdf
	both	HALF 0x7bcf
	both	TOPS 0x8410
	both	LOWS 0x0841
	both	MARKS 0x20
	beqz	BRIGHT, 5f
	addiu	BLUE, BRIGHT, 2048
	beqz	U, mix_add_d
	addiu	U, U, -1
	beqz	U, mix_addh_d
	addiu	U, U, -1
	beqz	U, mix_sub_d
	addiu	U, U, -1
	beqz	U, mix_subh_d
	nop
	b	mix_a_d
	nop
5:	beqz	U, mix_add
	addiu	U, U, -1
	beqz	U, mix_addh
	addiu	U, U, -1
	beqz	U, mix_sub
	addiu	U, U, -1
	beqz	U, mix_subh
	nop
	b	mix_a
	nop
	.size	mix_dots, .-mix_dots
	only_a	mix_a 0
	only_a	mix_a_d 1
	mixer	mix_add 0 0 0
	mixer	mix_addh 0 1 0
	mixer	mix_sub 1 0 0
	mixer	mix_subh 1 1 0
	mixer	mix_add_d 0 0 1
	mixer	mix_addh_d 0 1 1
	mixer	mix_sub_d 1 0 1
	mixer	mix_subh_d 1 1 1
