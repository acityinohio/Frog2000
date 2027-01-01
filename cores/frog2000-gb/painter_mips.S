/* SPDX-License-Identifier: MIT
 *
 * painter_mips.S: what painter.c draws with, for the console's processor.  painter.c has the same in C, for other
 * computers, and says what each does and why two dots are found as they are.
 *
 * Small above all: a line of the cache that is not there yet costs as much as 100 instructions, and these run once or a
 * few times for a picture.  What is rare stands behind what is not.  The words of a line are stored in their order: the
 * processor puts stores that follow each other into one line of the cache together.  No instruction here is one that
 * the console does wrong (docs/hardware.md).  No source of an emulator was read for it.
 */
	.set	noreorder
	.set	noat

#define at	$1
#define v0	$2
#define v1	$3
#define a0	$4
#define a1	$5
#define a2	$6
#define a3	$7
#define t0	$8
#define t1	$9
#define t2	$10
#define t3	$11
#define t4	$12
#define t5	$13
#define t6	$14
#define t7	$15
#define s0	$16
#define s1	$17
#define s2	$18
#define t8	$24
#define t9	$25
#define gp	$28
#define sp	$29
#define ra	$31

#define PITCH	336
/* now.  painter.c holds all of these against its own */
#define OBJECT	128
#define COUNT	4132
#define HEIGHT	4134
#define FIRST	4140
#define LINES	4144
#define LINE	4148
#define VRAM	4152
#define CARE	4156
#define OVER	4160
#define MAP	4164
#define MASK	4168
#define TILES	4172
#define OTHER	4176
#define ROW	4180
#define COL	4184
#define X	4188
#define CELLS	4192
#define TO	4196
#define ORDER	4204
#define RUNS	4528
#define TURNED	4816
/* A run of cells that are alike: its tile (14 more: upside down); so many bytes behind the begin of the line the next
 * one begins; its palette, only on the CGB */
#define TILE	0
#define END	4
#define PAIRS	8

	.section .text.painter, "ax", @progbits
.macro begin name
	.align	4
	.globl	\name
	.type	\name, @function
	.ent	\name
\name:
.endm
.macro finish name
	.end	\name
	.size	\name, . - \name
.endm

/* ---------------------------------------------------------------- cells
 *
 * In all of it: a0 now, a1 where the line goes, a2 lines that are left behind this strip, a3 the line of the map.
 * 8(sp): 16 * how many cells, 12(sp): the first one in its row of the map.
 * The list: t0 the cell, t1 where to stop, t2 and t3 as in now.at, t4 its number, t5 its attributes, t6 its tile,
 * t7 as 8(sp), t8 the end of the row of the map, v0 16 * how many are done, v1 the run.
 * The lines: t6 how many are left, t7 the end of the list, t8 twice the row of the tiles.  In a line: v0 where a cell
 * goes, v1 the run, t4 its row, t5 where it ends, t9 its palette (DMG: a0), t0-t3 its 8 dots.
 */

.macro mask_and_look table regs:vararg
	.irp	r, \regs
	andi	\r, \r, 0xc0c
	.endr
	.irp	r, \regs
	addu	\r, \r, \table
	.endr
	.irp	r, \regs
	lw	\r, 0(\r)
	.endr
.endm

/* table: the palette.  last: a register for the last dot of the cell before, if they begin in the middle of a word */
.macro cells name cgb table last run
begin painter_wipe_\name		/* a0 now, a1 the objects, a2 how many, a3 their height */
	addiu	sp, sp, -32
	sw	ra, 28(sp)
	sw	s0, 16(sp)
	sw	s1, 20(sp)
	sw	s2, 24(sp)
	sll	s1, a2, 2
	addu	s1, s1, a1
	move	s0, a1
	move	s2, a3
1:	lw	t0, 0(s0)
	lw	t1, FIRST(a0)
	lw	t2, LINES(a0)
	andi	a1, t0, 255
	subu	a1, a1, t1
	addiu	a1, a1, -16
	addu	a2, a1, s2
	slt	at, t2, a2
	movn	a2, t2, at			/* behind its last line that is seen */
	slt	at, a1, $0
	movn	a1, $0, at			/* the first one */
	subu	a2, a2, a1
	blez	a2, 2f
	addiu	s0, s0, 4
	lw	t1, X(a0)
	lw	t2, CELLS(a0)
	srl	a3, t0, 8
	andi	a3, a3, 255
	subu	a3, a3, t1
	addiu	t0, a3, 7
	srl	t0, t0, 3			/* behind the last cell */
	slt	at, t2, t0
	movn	t0, t2, at
	addiu	a3, a3, -8
	slt	at, a3, $0
	movn	a3, $0, at
	srl	a3, a3, 3			/* the first one */
	bal	painter_cells_\name
	subu	t0, t0, a3
2:	bne	s0, s1, 1b
	lw	ra, 28(sp)
	lw	s0, 16(sp)
	lw	s1, 20(sp)
	lw	s2, 24(sp)
	jr	ra
	addiu	sp, sp, 32
finish painter_wipe_\name

begin painter_\name			/* a0 now, a1 from, a2 lines, a3 a, 16(sp) cells */
	lw	t0, 16(sp)
painter_cells_\name:			/* the same, but t0 cells.  Leaves a0 and s0-s2 as they are */
	li	t1, PITCH
	mul	t1, a1, t1
	lw	t2, TO(a0)
	lw	t3, COL(a0)
	lw	t4, ROW(a0)
	sll	t0, t0, 4
	addu	t2, t2, t1
	addu	t3, t3, a3
	sll	t5, a3, 4
	andi	t3, t3, 31
	addu	a3, a1, t4
	addu	a1, t2, t5
	sw	t0, 8(sp)
	sw	t3, 12(sp)

	/* a strip: first its list */
1:	lw	t1, MASK(a0)
	lw	t0, MAP(a0)
	sll	at, a3, 2
	and	at, at, t1
	lw	t1, 12(sp)
	lw	t7, 8(sp)
	lw	t2, OTHER(a0)
	lw	t3, TILES(a0)
	addu	t0, t0, at
	addiu	t8, t0, 32
	addu	t0, t0, t1
	addiu	v1, a0, RUNS
	move	v0, $0
2:	subu	t1, t7, v0			/* up to the end of the row of the map, or behind it from its begin on */
	srl	t1, t1, 4
	addu	t1, t1, t0
	sltu	at, t8, t1
	movn	t1, t8, at
3:	lbu	t4, 0(t0)
	.if	\cgb
	lbu	t5, 0x2000(t0)
	.endif
	addiu	t0, t0, 1
4:	beq	t0, t1, 5f
	addiu	v0, v0, 16
	.if	\cgb
	lbu	t6, 0(t0)
	lbu	at, 0x2000(t0)
	bne	t6, t4, 5f
	nop
	beq	at, t5, 4b
	.else
	lbu	t5, 0(t0)
	beq	t5, t4, 4b
	.endif
	addiu	t0, t0, 1
	addiu	t0, t0, -1
5:	xor	t6, t4, t2
	sll	t6, t6, 4
	addu	t6, t6, t3
	.if	\cgb
	andi	at, t5, 8			/* the other bank */
	sll	at, at, 10
	addu	t6, t6, at
	andi	t9, t5, 7
	sll	t9, t9, 4
	addu	t9, t9, a0
	sw	t9, PAIRS(v1)
	andi	at, t5, 0xe0
	bnez	at, 60f
	.endif
	sw	v0, END(v1)
6:	sw	t6, TILE(v1)
	bne	t0, t1, 3b
	addiu	v1, v1, \run
	bne	v0, t7, 2b
	addiu	t0, t0, -32

	/* its lines */
	andi	t8, a3, 7
	li	t6, 8
	subu	t6, t6, t8
	sltu	at, a2, t6
	movn	t6, a2, at
	lw	at, X(a0)
	subu	a2, a2, t6
	addu	a3, a3, t6
	sll	t8, t8, 1
	andi	at, at, 1
	bnez	at, 20f
	move	t7, v1
10:	addiu	v1, a0, RUNS
	move	v0, a1
	lw	t4, TILE(v1)
11:	lw	t5, END(v1)
	.if	\cgb
	lw	t9, PAIRS(v1)
	.endif
	xor	t4, t4, t8
	lhu	t4, 0(t4)
	addu	t5, t5, a1
	addiu	v1, v1, \run
	srl	t0, t4, 4
	srl	t1, t4, 2
	move	t2, t4
	sll	t3, t4, 2
	mask_and_look \table t0 t1 t2 t3
12:	sw	t0, 0(v0)
	sw	t1, 4(v0)
	sw	t2, 8(v0)
	addiu	v0, v0, 16
	bne	v0, t5, 12b
	sw	t3, -4(v0)
	bne	v1, t7, 11b
	lw	t4, TILE(v1)
	addiu	t6, t6, -1
	addiu	a1, a1, PITCH
	bnez	t6, 10b
	addiu	t8, t8, 2
13:	bnez	a2, 1b
	nop
	jr	ra
	nop

	/* each cell begins at the second dot of a word.  First this dot alone */
20:	.if	\cgb
	sw	a3, 4(sp)
	.endif
21:	addiu	v1, a0, RUNS
	lw	t4, TILE(v1)
	.if	\cgb
	lw	t9, PAIRS(v1)
	.endif
	move	v0, a1
	xor	t4, t4, t8
	lhu	t4, 0(t4)
	srl	at, t4, 5
	andi	at, at, 0x404
	addu	t0, at, \table
	lhu	t0, 2(t0)
	b	23f
	sh	t0, 2(v0)
22:	.if	\cgb				/* then the last one of a cell and the first one of the next */
	lw	t9, PAIRS(v1)
	.endif
	xor	t4, t4, t8
	lhu	t4, 0(t4)
	srl	at, t4, 5
	andi	at, at, 0x404
	.if	\cgb
	addu	t0, at, t9
	lhu	t0, 2(t0)
	lhu	\last, 0(\last)
	sh	t0, 2(v0)
	sh	\last, 0(v0)
	.else
	or	t0, at, \last
	addu	t0, t0, \table
	lw	t0, 0(t0)
	sw	t0, 0(v0)
	.endif
23:	lw	t5, END(v1)
	addiu	v1, v1, \run
	addu	t5, t5, a1
	srl	t1, t4, 3
	srl	t2, t4, 1
	sll	t3, t4, 1
	mask_and_look \table t1 t2 t3
	sll	\last, t4, 3
	andi	\last, \last, 0x808
	sw	t1, 4(v0)
	sw	t2, 8(v0)
	addiu	v0, v0, 16
	beq	v0, t5, 25f
	sw	t3, -4(v0)
	or	t0, at, \last
	addu	t0, t0, \table
	lw	t0, 0(t0)
24:	sw	t0, 0(v0)
	sw	t1, 4(v0)
	sw	t2, 8(v0)
	addiu	v0, v0, 16
	bne	v0, t5, 24b
	sw	t3, -4(v0)
25:	.if	\cgb
	addu	\last, \last, t9
	.endif
	bne	v1, t7, 22b
	lw	t4, TILE(v1)
	.if	\cgb == 0
	addu	\last, \last, \table
	.endif
	lhu	\last, 0(\last)
	addiu	t6, t6, -1
	sh	\last, 0(v0)
	addiu	a1, a1, PITCH
	bnez	t6, 21b
	addiu	t8, t8, 2
	b	13b
	.if	\cgb
	lw	a3, 4(sp)
	.else
	nop
	.endif

	.if	\cgb
	/* a cell that is in front of objects, mirrored or upside down */
60:	sll	at, t5, 24
	bgez	at, 61f
	srl	t9, a3, 3
	li	at, 1
	sllv	at, at, t9
	lw	t9, OVER(a0)
	or	at, at, t9
	sw	at, OVER(a0)
61:	andi	at, t5, 0x20
	beqz	at, 63f
	andi	at, t5, 0x40
	addiu	sp, sp, -24			/* a mirrored copy of the tile, in a place of its own */
	sw	t0, 0(sp)
	sw	t1, 4(sp)
	sw	t2, 8(sp)
	sw	t3, 12(sp)
	sw	t8, 16(sp)
	lui	t0, 0x0f0f
	ori	t0, t0, 0x0f0f
	sll	t1, t0, 2
	xor	t1, t1, t0			/* 33333333 */
	sll	t2, t1, 1
	xor	t2, t2, t1			/* 55555555 */
	addu	t9, a0, v0
	addiu	t8, t9, 16
62:	lw	t3, 0(t6)
	addiu	t6, t6, 4
	srl	at, t3, 4
	and	at, at, t0
	and	t3, t3, t0
	sll	t3, t3, 4
	or	t3, t3, at
	srl	at, t3, 2
	and	at, at, t1
	and	t3, t3, t1
	sll	t3, t3, 2
	or	t3, t3, at
	srl	at, t3, 1
	and	at, at, t2
	and	t3, t3, t2
	sll	t3, t3, 1
	or	t3, t3, at
	addiu	t9, t9, 4
	bne	t9, t8, 62b
	sw	t3, TURNED - 20(t9)
	addiu	t6, t8, TURNED - 32
	lw	t0, 0(sp)
	lw	t1, 4(sp)
	lw	t2, 8(sp)
	lw	t3, 12(sp)
	lw	t8, 16(sp)
	addiu	sp, sp, 24
	andi	at, t5, 0x40
63:	beqz	at, 6b
	nop
	b	6b
	addiu	t6, t6, 14
	.endif
finish painter_\name
.endm

	cells	dmg 0 a0 t9 8
	cells	cgb 1 t9 a3 12

/* ---------------------------------------------------------------- objects
 *
 * a0 now, a1 how many lines, a2 the object, a3 the first in order[], t8 Y of one in the first line, t9 their height.
 * Of an object: t0 as in order[], t1 its line, t2 the same, if that is less than 0, t3 rows, t4 where it goes, t5 the
 * row, t6 its palette, t7 how far to the next row.  Of a row: v0 its bits, v1 and at a dot and the next one.
 */
.macro dot this next shift by at
	andi	\this, \this, 0x202
	beqz	\this, 1f
	\shift	\next, v0, \by
	addu	\this, \this, t6
	lhu	\this, OBJECT(\this)
	sh	\this, \at(t4)
1:
.endm
begin painter_objects
	lbu	t0, COUNT(a0)
	lw	t8, FIRST(a0)
	lbu	t9, HEIGHT(a0)
	lw	a1, LINES(a0)
	addiu	a3, a0, ORDER
	sll	t0, t0, 2
	addu	a2, a3, t0
	beqz	t0, 9f
	addiu	t8, t8, 16
2:	lw	t0, -4(a2)
	addiu	a2, a2, -4
	andi	t1, t0, 255
	subu	t1, t1, t8
	addu	t3, t1, t9
	blez	t3, 8f				/* above them */
	slt	at, t1, a1
	beqz	at, 8f				/* below */
	sra	t2, t1, 31
	and	t2, t2, t1
	subu	t1, t1, t2
	slt	at, a1, t3
	movn	t3, a1, at
	subu	t3, t3, t1
	li	at, PITCH
	mul	t4, t1, at
	lw	t5, LINE(a0)
	lw	t6, CARE(a0)
	srl	at, t0, 7
	andi	at, at, 0x1fe
	addu	t4, t4, t5
	addu	t4, t4, at
	or	t6, t6, t0
	bltz	t6, 20f
	lw	t7, VRAM(a0)
	srl	t5, t0, 12
	andi	t5, t5, 0xff0
	srl	at, t0, 14
	andi	at, at, 0x2000
	addu	t5, t5, t7
	addu	t5, t5, at
	sll	at, t2, 1
	subu	t5, t5, at
	sll	at, t0, 1
	bgez	at, 3f
	li	t7, 2
	sll	at, t9, 1			/* upside down: 2 * (height - 1) + 4 * t2 further */
	addu	t5, t5, at
	sll	at, t2, 2
	addu	t5, t5, at
	addiu	t5, t5, -2
	li	t7, -2
3:	srl	t6, t0, 22
	andi	t6, t6, 0x1c
	addu	t6, t6, a0
4:	lhu	v0, 0(t5)
	addiu	t3, t3, -1
	beqz	v0, 7f
	addu	t5, t5, t7
	sll	at, t0, 2
	bltz	at, 10f
	srl	v1, v0, 6
5:	dot	v1 at srl 5 0
	dot	at v1 srl 4 2
	dot	v1 at srl 3 4
	dot	at v1 srl 2 6
	dot	v1 at srl 1 8
	dot	at v1 srl 0 10
	dot	v1 at sll 1 12
	dot	at v1 srl 0 14
7:	bnez	t3, 4b
	addiu	t4, t4, PITCH
8:	bne	a2, a3, 2b
	nop
9:	jr	ra
	nop

10:	srl	at, v0, 4			/* mirrored */
	andi	at, at, 0x0f0f
	andi	v0, v0, 0x0f0f
	sll	v0, v0, 4
	or	v0, v0, at
	srl	at, v0, 2
	andi	at, at, 0x3333
	andi	v0, v0, 0x3333
	sll	v0, v0, 2
	or	v0, v0, at
	srl	at, v0, 1
	andi	at, at, 0x5555
	andi	v0, v0, 0x5555
	sll	v0, v0, 1
	or	v0, v0, at
	b	5b
	srl	v1, v0, 6

20:	addiu	sp, sp, -64			/* not all of its dots are seen */
	sw	ra, 60(sp)
	sw	gp, 56(sp)
	sw	a0, 52(sp)
	sw	a1, 48(sp)
	sw	a2, 44(sp)
	sw	a3, 40(sp)
	sw	t0, 36(sp)
	sw	t3, 32(sp)
	sw	t4, 28(sp)
	sw	t8, 24(sp)
	sw	t9, 20(sp)
	subu	a0, a2, a3
	lw	t9, %call16(painter_rows)(gp)
	srl	a0, a0, 2
	addu	a1, t1, t8
	addiu	a1, a1, -16
	subu	a2, $0, t2
	jalr	t9
	move	a3, t3
	move	t5, v0
	lw	ra, 60(sp)
	lw	gp, 56(sp)
	lw	a0, 52(sp)
	lw	a1, 48(sp)
	lw	a2, 44(sp)
	lw	a3, 40(sp)
	lw	t0, 36(sp)
	lw	t3, 32(sp)
	lw	t4, 28(sp)
	lw	t8, 24(sp)
	lw	t9, 20(sp)
	addiu	sp, sp, 64
	sll	t0, t0, 4			/* its palette is all that counts now */
	srl	t0, t0, 4
	b	3b
	li	t7, 2
finish painter_objects
