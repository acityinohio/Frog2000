/* SPDX-License-Identifier: MIT
 *
 * painter4_mips.S: the inner loops of painter4.c for the console's processor.  painter4.c has the same in C, for other
 * computers, and says what they do.
 *
 * A row of a pattern is a word, its left dots in the lowest byte.  A table has two dots of the screen for each byte.
 * So 8 dots are four times: get a byte, times 4, plus the table, get, store.  Lines of the picture are PITCH bytes
 * apart.  No instruction here is one that the console does wrong (docs/hardware.md).  No source of an emulator was read
 * for it.
 */
	.set	noreorder
	.set	noat

#define zero	$0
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
#define t6	$14
#define t7	$15
#define t8	$24
#define t9	$25
#define ra	$31

#define PITCH	672
#define RUN	12			/* of a run_t: the pattern, the table, bytes of the screen */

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

/* Cells beside each other, line by line: a0 where the first one goes, a1 the runs, a2 their end, a3 how many rows, and
 * 256 times the first one.  In the loops: t8 4 for each row above this one, t7 the next run, t9 where a cell goes, t6
 * where the run ends, v0 the pattern and v1 the table of the run, t0-t3 its 8 dots */
.macro cells name
\name:	move	t7, a1
	move	t9, a0
	lw	v0, 0(t7)
2:	lw	v1, 4(t7)
	lw	t6, 8(t7)
	xor	v0, v0, t8			/* upside down: it has 28 more */
	lbu	t0, 0(v0)
	lbu	t1, 1(v0)
	lbu	t2, 2(v0)
	lbu	t3, 3(v0)
	sll	t0, t0, 2
	sll	t1, t1, 2
	sll	t2, t2, 2
	sll	t3, t3, 2
	addu	t0, t0, v1
	addu	t1, t1, v1
	addu	t2, t2, v1
	addu	t3, t3, v1
	lw	t0, 0(t0)
	lw	t1, 0(t1)
	lw	t2, 0(t2)
	lw	t3, 0(t3)
	addu	t6, t6, t9
	addiu	t7, t7, RUN
3:
	.if	\name == 5			/* an odd dot: words lie across */
	swr	t0, 0(t9)
	swl	t0, 3(t9)
	swr	t1, 4(t9)
	swl	t1, 7(t9)
	swr	t2, 8(t9)
	swl	t2, 11(t9)
	swr	t3, 12(t9)
	addiu	t9, t9, 16
	bne	t9, t6, 3b
	swl	t3, -1(t9)
	.else
	sw	t0, 0(t9)
	sw	t1, 4(t9)
	sw	t2, 8(t9)
	addiu	t9, t9, 16
	bne	t9, t6, 3b
	sw	t3, -4(t9)
	.endif
	bne	t7, a2, 2b
	lw	v0, 0(t7)			/* behind the last one: of no use */
	addiu	a3, a3, -1
	addiu	a0, a0, PITCH
	bnez	a3, \name\()b
	addiu	t8, t8, 4
	jr	ra
	nop
.endm
begin painter4_cells
	srl	t8, a3, 8
	sll	t8, t8, 2
	andi	t0, a0, 2
	beqz	t0, 6f
	andi	a3, a3, 0xff
	cells	5
	cells	6
finish painter4_cells

/* Rows of a sprite: a0 where it goes, a1 its rows, a2 the table, a3 how many.  In the loop: v0 the row, t0 t1 a dot */
.macro one dot next bits shift by at
	beqz	\dot, 1f
	andi	\next, v0, \bits		/* the dot behind it */
	\shift	\dot, \dot, \by
	addu	\dot, \dot, a2
	lhu	\dot, 0(\dot)
	sh	\dot, \at(a0)
1:
.endm
begin painter4_sprite
2:	lw	v0, 0(a1)
	addiu	a1, a1, 4
	beqz	v0, 9f
	andi	t0, v0, 0x000f
	one	t0 t1 0x00f0 sll 2 0
	one	t1 t0 0x0f00 srl 2 2
	one	t0 t1 0xf000 srl 6 4
	one	t1 t0 0 srl 10 6
	srl	v0, v0, 16
	andi	t0, v0, 0x000f
	one	t0 t1 0x00f0 sll 2 8
	one	t1 t0 0x0f00 srl 2 10
	one	t0 t1 0xf000 srl 6 12
	one	t1 t0 0 srl 10 14
9:	addiu	a3, a3, -1
	bnez	a3, 2b
	addiu	a0, a0, PITCH
	jr	ra
	nop
finish painter4_sprite
