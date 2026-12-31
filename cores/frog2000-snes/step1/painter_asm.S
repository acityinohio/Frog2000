/* SPDX-License-Identifier: MIT
 *
 * painter_asm.S: the inner loops of painter.h.  Each has a simple version in C there (c_...), and
 * paint.c compares the pictures.  Written for this test; no source of an emulator was read for it.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext and ins, which the console has */
	.text

#define PITCH 512
/* draw_items(items, n, rows, to, from): $4 item, $5 its end, $6 rows, $7 where the block lies, 16($29) the first row of the
 * tile; 4 bits a pixel */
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

/* a full row of 8 pixels, two at a time from the table of pairs; aligned, not aligned, and right to left */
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
item_full_odd:
	rows_of	pairs_odd
item_full_back:
	rows_of	pairs_back
item_holes:
	bnez	T1, item_holes_back
	nop
	rows_holes 0 2 4 6 8 10 12 14
item_holes_back:
	rows_holes 14 12 10 8 6 4 2 0
	.size	draw_items, .-draw_items

/* draw_items8: 8 bits a pixel, two words a row */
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
.macro widen to from		/* 4 bits for each of 4 pixels -> 8 bits */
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
item8_full_back:
	body8	full8 14 12 10 8 6 4 2 0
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
item8_holes_back:
	body8	holes8 14 12 10 8 6 4 2 0
	.size	draw_items8, .-draw_items8

/* m7_line(to, x, y, k): k has step of x, step of y, map, pixels, palette, number of pixels (a multiple of 4) */
.macro m7px o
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
	addu	$6, $6, $11
	ins	$14, $9, 1, 8
	lhu	$9, 0($14)
	sh	$9, \o($4)
.endm
	.p2align 4
	.globl	m7_line
	.type	m7_line, @function
m7_line:
	lw	$10, 0($7)
	lw	$11, 4($7)
	lw	$12, 8($7)
	lw	$13, 12($7)
	lw	$14, 16($7)
	lw	$15, 20($7)
1:	m7px	0
	m7px	2
	m7px	4
	m7px	6
	addiu	$15, $15, -4
	bnez	$15, 1b
	addiu	$4, $4, 8
	jr	$31
	nop
	.size	m7_line, .-m7_line

/* the same where a step to the right does not change y: no rotation */
.macro m7fl o
	srl	$8, $5, 25
	ins	$12, $8, 0, 7
	lbu	$8, 0($12)
	ext	$9, $5, 22, 3
	addu	$5, $5, $10
	ins	$9, $8, 6, 8
	addu	$9, $9, $13
	lbu	$9, 0($9)
	ins	$14, $9, 1, 8
	lhu	$9, 0($14)
	sh	$9, \o($4)
.endm
	.p2align 4
	.globl	m7_line_flat
	.type	m7_line_flat, @function
m7_line_flat:
	lw	$10, 0($7)
	lw	$12, 8($7)
	lw	$13, 12($7)
	lw	$14, 16($7)
	lw	$15, 20($7)
	srl	$8, $6, 25
	sll	$8, $8, 7
	addu	$12, $12, $8
	ext	$8, $6, 22, 3
	sll	$8, $8, 3
	addu	$13, $13, $8
1:	m7fl	0
	m7fl	2
	m7fl	4
	m7fl	6
	addiu	$15, $15, -4
	bnez	$15, 1b
	addiu	$4, $4, 8
	jr	$31
	nop
	.size	m7_line_flat, .-m7_line_flat

/* mix_add(main, sub, to, pairs): main + sub where main has its flag (bit 5), two pixels at a time */
	.p2align 4
	.globl	mix_add
	.type	mix_add, @function
mix_add:
	lui	$8, 0x0020
	ori	$8, $8, 0x0020		/* the flags */
	lui	$9, 0x0841
	ori	$9, $9, 0x0841		/* the lowest bit of each colour */
	lui	$10, 0x8410
	ori	$10, $10, 0x8410	/* the highest */
	nor	$11, $8, $0
1:	lw	$2, 0($4)
	lw	$3, 0($5)
	addiu	$4, $4, 4
	and	$3, $3, $11
	beqz	$3, 5f			/* nothing to add */
	and	$12, $2, $8
	beqz	$12, 5f			/* no math here */
	and	$2, $2, $11
	xor	$13, $2, $3
	and	$14, $2, $3
	and	$15, $13, $9		/* the lowest bits of the sums */
	xor	$13, $13, $15
	srl	$13, $13, 1
	addu	$14, $14, $13		/* half the sums */
	and	$13, $14, $10		/* too large */
	xor	$14, $14, $13
	sll	$14, $14, 1
	or	$14, $14, $15
	srl	$15, $13, 4
	or	$14, $14, $13
	subu	$13, $13, $15
	bne	$12, $8, 6f
	or	$14, $14, $13
4:	addiu	$7, $7, -1
	addiu	$5, $5, 4
	sw	$14, 0($6)
	bnez	$7, 1b
	addiu	$6, $6, 4
	jr	$31
	nop
5:	and	$2, $2, $11
	addiu	$7, $7, -1
	addiu	$5, $5, 4
	sw	$2, 0($6)
	bnez	$7, 1b
	addiu	$6, $6, 4
	jr	$31
	nop
6:	srl	$12, $12, 5		/* one of the two: take the sum there, the main screen in the other */
	sll	$13, $12, 16
	subu	$12, $13, $12
	xor	$14, $14, $2
	and	$14, $14, $12
	b	4b
	xor	$14, $14, $2
	.size	mix_add, .-mix_add

/* mix_add_all(main, sub, to, pairs): the same where everything of the main screen takes part */
.macro sum2 o
	lw	$2, \o($4)
	lw	$3, \o($5)
	and	$3, $3, $11
	xor	$13, $2, $3		/* already the sum if one of them is 0 */
	beqz	$3, 3f			/* nothing to add */
	nop
	beqz	$2, 3f			/* or nothing to add to */
	and	$14, $2, $3
	and	$15, $13, $9
	xor	$13, $13, $15
	srl	$13, $13, 1
	addu	$14, $14, $13
	and	$13, $14, $10
	xor	$14, $14, $13
	sll	$14, $14, 1
	or	$14, $14, $15
	srl	$15, $13, 4
	or	$14, $14, $13
	subu	$13, $13, $15
	or	$13, $14, $13
3:	sw	$13, \o($6)
.endm
	.p2align 4
	.globl	mix_add_all
	.type	mix_add_all, @function
mix_add_all:
	lui	$9, 0x0841
	ori	$9, $9, 0x0841
	lui	$10, 0x8410
	ori	$10, $10, 0x8410
	lui	$11, 0xffdf
	ori	$11, $11, 0xffdf
1:	sum2	0
	sum2	4
	sum2	8
	sum2	12
	addiu	$7, $7, -4
	addiu	$4, $4, 16
	addiu	$6, $6, 16
	bnez	$7, 1b
	addiu	$5, $5, 16
	jr	$31
	nop
	.size	mix_add_all, .-mix_add_all

/* colours(cgram, to, steps, n): red, green and blue looked up; steps lies at a multiple of 64 */
	.p2align 4
	.globl	colours
	.type	colours, @function
colours:
	addiu	$8, $6, 64
	addiu	$9, $6, 128
1:	lhu	$2, 0($4)
	addiu	$4, $4, 2
	ins	$6, $2, 1, 5
	srl	$2, $2, 5
	lhu	$10, 0($6)
	ins	$8, $2, 1, 5
	srl	$2, $2, 5
	lhu	$11, 0($8)
	ins	$9, $2, 1, 5
	lhu	$12, 0($9)
	or	$10, $10, $11
	addiu	$7, $7, -1
	or	$10, $10, $12
	sh	$10, 0($5)
	bnez	$7, 1b
	addiu	$5, $5, 2
	jr	$31
	nop
	.size	colours, .-colours
