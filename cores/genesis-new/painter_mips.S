/* SPDX-License-Identifier: MIT
 *
 * painter_mips.S: the inner loops of painter.c for the console's processor.  painter.c has the same in C, for other computers,
 * and says what they do.
 *
 * A pattern has 4 bytes for each row; in memory the dots 0 1 are in byte 1, 2 3 in byte 0, 4 5 in byte 3, 6 7 in byte 2.  A
 * table has two dots of the screen for each byte.  So 8 dots are four times: get a byte, times 4, plus the table, get, store.
 * Lines of the picture are PITCH bytes apart.  No instruction here is one that the console does wrong (docs/hardware.md).
 * No source of an emulator was read for it.
 */
	.set	noreorder
	.set	noat

#define zero	$0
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
#define t8	$24
#define t9	$25
#define s0	$16
#define s1	$17
#define s2	$18
#define sp	$29
#define ra	$31

#define PITCH	672

.macro begin name
	.section .text.\name, "ax", @progbits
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

/* t0-t3: the 8 dots of row \r of the pattern at \from, by the table \two */
.macro eight r from two
	lbu	t0, 4*\r+1(\from)
	lbu	t1, 4*\r(\from)
	lbu	t2, 4*\r+3(\from)
	lbu	t3, 4*\r+2(\from)
	sll	t0, t0, 2
	sll	t1, t1, 2
	sll	t2, t2, 2
	sll	t3, t3, 2
	addu	t0, t0, \two
	addu	t1, t1, \two
	addu	t2, t2, \two
	addu	t3, t3, \two
	lw	t0, 0(t0)
	lw	t1, 0(t1)
	lw	t2, 0(t2)
	lw	t3, 0(t3)
.endm

.macro store_round to a b c d
	sw	\a, 0(\to)
	sw	\b, 4(\to)
	sw	\c, 8(\to)
	sw	\d, 12(\to)
.endm
.macro store_odd to a b c d
	swr	\a, 0(\to)
	swl	\a, 3(\to)
	swr	\b, 4(\to)
	swl	\b, 7(\to)
	swr	\c, 8(\to)
	swl	\c, 11(\to)
	swr	\d, 12(\to)
	swl	\d, 15(\to)
.endm

/* ---------------------------------------------------------------- the cells of a strip that begin at a round address
 *
 * a0 a job_t of painter.c, a1 a2 the cells, the left one on top.  In the loop:
 *	a0 where cell 0 goes, a1 the names, a2 the column of the first cell of the mask v0, a3 the next mask, v1 columns - 1
 *	t4 what of a name chooses the pattern, t5 what is set in it, t6 the patterns as they are in VRAM, t7 those that are
 *	turned, t8 the tables, t9 where the cell goes, s0 its pattern, s1 its table, s2 where the loop for its rows begins
 */
.macro open_job
	addiu	sp, sp, -16
	sw	s0, 0(sp)
	sw	s1, 4(sp)
	sw	s2, 8(sp)
	sw	ra, 12(sp)
	move	v0, a1
	move	a3, a2
	lw	t0, 36(a0)			/* rows */
	lw	a1, 4(a0)
	lw	a2, 8(a0)
	lw	v1, 12(a0)
	lw	t4, 16(a0)
	lw	t5, 20(a0)
	lw	t6, 24(a0)
	lw	t7, 28(a0)
	lw	t8, 32(a0)
	lw	a0, 0(a0)
	li	t1, 8
	subu	t0, t1, t0			/* so many rows are left out at the start of the loop */
	sll	t1, t0, 7			/* and the cell begins that much higher: 672 is 512 + 128 + 32 */
	sll	t2, t0, 9
	addu	t1, t1, t2
	sll	t2, t0, 5
	addu	t1, t1, t2
	subu	a0, a0, t1
.endm
.macro next_cell
	clz	t0, v0
	lui	t1, 0x8000
	srlv	t1, t1, t0
	xor	v0, v0, t1			/* this one is done */
	addu	t1, a2, t0			/* its column */
	and	t1, t1, v1
	sll	t1, t1, 1
	addu	t1, t1, a1
	lhu	t2, 0(t1)			/* its name */
	sll	t0, t0, 4
	addu	t9, a0, t0
	and	t0, t2, t4
	or	t0, t0, t5			/* its pattern */
	sll	t0, t0, 5
	srl	s1, t2, 3
	andi	s1, s1, 0xc00
	addu	s1, s1, t8			/* its table */
	andi	t2, t2, 0x1800
	move	s0, t6
	movn	s0, t7, t2
	addu	s0, s0, t0
.endm
.macro close_job cell
	bnez	v0, \cell
	nop
	move	v0, a3				/* the cells from 32 on */
	move	a3, zero
	addiu	a2, a2, 32
	bnez	v0, \cell
	addiu	a0, a0, 32 * 16
	lw	s0, 0(sp)
	lw	s1, 4(sp)
	lw	s2, 8(sp)
	lw	ra, 12(sp)
	jr	ra
	addiu	sp, sp, 16
.endm

/* cells without holes */
begin painter_cells
	open_job
	sll	t1, t0, 2
	subu	t6, t6, t1
	subu	t7, t7, t1
	sll	t1, t0, 4			/* a row is 20 instructions */
	sll	t2, t0, 6
	addu	t1, t1, t2
	bal	1f
	addiu	s2, t1, 3f - 1f
1:	addu	s2, s2, ra
	beqz	v0, 9f
	nop
2:	next_cell
	jr	s2
	nop
3:
	.irp	r, 0, 1, 2, 3, 4, 5, 6, 7
	eight	\r s0 s1
	sw	t0, PITCH*\r(t9)
	sw	t1, PITCH*\r+4(t9)
	sw	t2, PITCH*\r+8(t9)
	sw	t3, PITCH*\r+12(t9)
	.endr
9:	close_job 2b
finish painter_cells

/* cells of one colour */
begin painter_filled
	open_job
	sll	t1, t0, 4			/* a row is 4 instructions */
	bal	1f
	addiu	s2, t1, 3f - 1f
1:	addu	s2, s2, ra
	beqz	v0, 9f
	nop
2:	next_cell
	lbu	t0, 0(s0)
	sll	t0, t0, 2
	addu	t0, t0, s1
	jr	s2
	lw	t0, 0(t0)
3:
	.irp	r, 0, 1, 2, 3, 4, 5, 6, 7
	sw	t0, PITCH*\r(t9)
	sw	t0, PITCH*\r+4(t9)
	sw	t0, PITCH*\r+8(t9)
	sw	t0, PITCH*\r+12(t9)
	.endr
9:	close_job 2b
finish painter_filled

/* ---------------------------------------------------------------- cells beside each other, line by line
 *
 * a0 where the first one goes, a1 a place_t of painter.c for each, a2 how many, a3 rows, and above them the first one.  In the loop:
 *	t4 the end of the list, t5 4 for each row of a pattern above this one, t7 the place, t9 where it goes, v0 its pattern, v1 its
 *	table
 */
.macro open_places
	sll	t4, a2, 3
	addu	t4, a1, t4
	srl	t5, a3, 8
	sll	t5, t5, 2
	andi	a3, a3, 15
.endm
.macro row_of name store
\name:	move	t7, a1
	move	t9, a0
1:	lw	v0, 0(t7)
	lw	v1, 4(t7)
	beqz	v1, 3f
	addiu	t7, t7, 8
	addu	v0, v0, t5
	eight	0 v0 v1
	\store	t9 t0 t1 t2 t3
	bne	t7, t4, 1b
	addiu	t9, t9, 16
2:	addiu	a3, a3, -1
	addiu	a0, a0, PITCH
	bnez	a3, \name\()b
	addiu	t5, t5, 4
	jr	ra
	nop
3:	\store	t9 v0 v0 v0 v0			/* one colour */
	bne	t7, t4, 1b
	addiu	t9, t9, 16
	b	2b
	nop
.endm
begin painter_row
	andi	t0, a0, 2
	open_places
	beqz	t0, 5f
	nop
	row_of	4 store_odd
	row_of	5 store_round
finish painter_row

/* The same for cells with holes, but none has one colour: t0 t1 a dot, a2 the row, t8 0x11111111, t6 0x88888888.  Half a row is in the
 * lower 16 bits of a2, the left dot on top
 */
.macro one dot next bits shift by at
	beqz	\dot, 1f
	andi	\next, a2, \bits		/* the dot behind it */
	\shift	\dot, \dot, \by
	addu	\dot, \dot, v1
	lhu	\dot, 2(\dot)
	sh	\dot, \at(t9)
1:
.endm
begin painter_holes
	open_places
	lui	t8, 0x1111
	ori	t8, t8, 0x1111
	sll	t6, t8, 3
6:	move	t7, a1
	move	t9, a0
2:	lw	v0, 0(t7)
	lw	v1, 4(t7)
	addu	v0, v0, t5
	lw	a2, 0(v0)
	addiu	t7, t7, 8
	beqz	a2, 9f				/* nothing in this row */
	subu	t0, a2, t8
	nor	t1, a2, zero
	and	t0, t0, t1
	and	t0, t0, t6
	bnez	t0, 4f
	andi	t0, a2, 0xf000
	eight	0 v0 v1				/* no hole in this row */
	andi	a2, a0, 2
	bnez	a2, 3f
	nop
	store_round t9 t0 t1 t2 t3
	b	8f
	nop
3:	store_odd t9 t0 t1 t2 t3
8:	bne	t7, t4, 2b
	addiu	t9, t9, 16
	b	5f
	addiu	a3, a3, -1
4:	one	t0 t1 0x0f00 srl 10 0
	one	t1 t0 0x00f0 srl 6 2
	one	t0 t1 0x000f srl 2 4
	one	t1 t0 0 sll 2 6
	srl	a2, a2, 16
	andi	t0, a2, 0xf000
	one	t0 t1 0x0f00 srl 10 8
	one	t1 t0 0x00f0 srl 6 10
	one	t0 t1 0x000f srl 2 12
	one	t1 t0 0 sll 2 14
9:	bne	t7, t4, 2b
	addiu	t9, t9, 16
	addiu	a3, a3, -1
5:	addiu	a0, a0, PITCH
	bnez	a3, 6b
	addiu	t5, t5, 4
	jr	ra
	nop
finish painter_holes
