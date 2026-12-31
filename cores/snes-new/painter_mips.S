/* SPDX-License-Identifier: MIT
 *
 * painter_mips.S: the inner loops of painter.c for the console's processor.  Each has a simple version in C there, and
 * test/painter.c compares the pictures.  From the test piece step1/painter_asm.S; no source of an emulator was read
 * for it.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext */
	.text

#define PITCH 544
/* draw_tiles(p, end, to, k): the pieces from p on, up to end or to the first one that is not made of cells with 4 bits a dot; gives
 * back where it stopped.  k: only the lines from k[0] on, k[1] of them, are drawn, the first one at `to'; k[2]: the looks of what
 * takes no part in the math, k[3] of what does; k[4]: so many bytes from line to line, PITCH but for tiles with holes.
 * Most tiles have no hole.  For those there is code for 8 rows without a loop, and a register has the place in it from which on it
 * does as many rows as are wanted.  A tile of one colour only stores. */
#define PIECE $4
#define END $5
#define ROWS $6
#define TO8 $7			/* where the tile goes, as if there were 8 rows: the first ones are left out */
#define N $1
#define FROM $2
#define ENTRY $3		/* of the rows of a full tile */
#define SRC $8
#define DST $9
#define PA $10
#define DOTS $11
#define STEP $12
#define W $13
#define T0 $14
#define T1 $15
#define C0 $24
#define C1 $25
#define ENTRY1 $16		/* of a tile of one colour */
#define BACK $17		/* TO8 without this is the first row */
#define TILES8 $18		/* the tiles, from such a first row on */
#define FULL $19		/* C_THERE | C_FULL */
#define TILES $20
#define PAIRS $21
#define PAL $22
#define CELL $23
#define MASK $30		/* the tiles that are still to come, bit 0 is the one at CELL */
#define LAST $31		/* the 33rd one is, too */
#define P_MASK 4		/* where these lie in piece_t */
#define P_DOTS 8
#define P_X 12
#define P_AT 14
#define P_ROWS 15
#define P_FROM 16
#define P_LOOK 17
#define P_LAST 18
#define P_SIZE 20

/* a full row of 8 dots, two at a time from the table of pairs; aligned, not aligned, and right to left */
.macro lookup
	sll	T0, T0, 2
	sll	T1, T1, 2
	addu	T0, T0, PA
	addu	T1, T1, PA
	lw	C0, 0(T0)
	lw	C1, 0(T1)
.endm
.macro pairs_even r
	lbu	T0, 4*\r(SRC)
	lbu	T1, 4*\r+1(SRC)
	lookup
	lbu	T0, 4*\r+2(SRC)
	lbu	T1, 4*\r+3(SRC)
	sw	C0, PITCH*\r(TO8)
	sw	C1, PITCH*\r+4(TO8)
	lookup
	sw	C0, PITCH*\r+8(TO8)
	sw	C1, PITCH*\r+12(TO8)
.endm
.macro pairs_odd r to
	lbu	T0, 4*\r(SRC)
	lbu	T1, 4*\r+1(SRC)
	lookup
	lbu	T0, 4*\r+2(SRC)
	lbu	T1, 4*\r+3(SRC)
	swr	C0, PITCH*\r(\to)
	swl	C0, PITCH*\r+3(\to)
	swr	C1, PITCH*\r+4(\to)
	swl	C1, PITCH*\r+7(\to)
	lookup
	swr	C0, PITCH*\r+8(\to)
	swl	C0, PITCH*\r+11(\to)
	swr	C1, PITCH*\r+12(\to)
	swl	C1, PITCH*\r+15(\to)
.endm
.macro turned r o
	sh	\r, \o+2(DST)
	srl	\r, \r, 16
	sh	\r, \o(DST)
.endm
.macro pairs_back
	lbu	T0, 0(SRC)
	lbu	T1, 1(SRC)
	lookup
	lbu	T0, 2(SRC)
	lbu	T1, 3(SRC)
	turned	C0 12
	turned	C1 8
	lookup
	turned	C0 4
	turned	C1 0
.endm
.macro alike_even r
	sw	C0, PITCH*\r(TO8)
	sw	C0, PITCH*\r+4(TO8)
	sw	C0, PITCH*\r+8(TO8)
	sw	C0, PITCH*\r+12(TO8)
.endm
.macro alike_odd r
	sh	C0, PITCH*\r(TO8)
	sw	C0, PITCH*\r+2(TO8)
	sw	C0, PITCH*\r+6(TO8)
	sw	C0, PITCH*\r+10(TO8)
	sh	C0, PITCH*\r+14(TO8)
.endm
.macro one k o
	ext	T0, W, 4*\k, 4
	beqz	T0, 1f
	sll	T0, T0, 1
	addu	T0, T0, PA
	lhu	C0, 0(T0)
	sh	C0, \o(DST)
1:
.endm
.macro holes o0 o1 o2 o3 o4 o5 o6 o7
	and	W, W, DOTS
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
.macro then_next
	bnez	MASK, next_cell
	addiu	TO8, TO8, 16
	b	cells_end
	nop
.endm
.macro rows_holes o0 o1 o2 o3 o4 o5 o6 o7
	lw	C1, 60($29)
	lw	C1, 16(C1)
4:	lw	W, 0(SRC)
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	holes	\o0 \o1 \o2 \o3 \o4 \o5 \o6 \o7
	bnez	N, 4b
	addu	DST, DST, C1
	then_next
.endm
.macro eight name to
	\name	0 \to
	\name	1 \to
	\name	2 \to
	\name	3 \to
	\name	4 \to
	\name	5 \to
	\name	6 \to
	\name	7 \to
.endm

	.section .text.draw_tiles,"ax",@progbits	/* each loop can lie anywhere: see layout/ */
	.p2align 4
	.globl	draw_tiles
	.type	draw_tiles, @function
draw_tiles:					/* its address is in $25, as in every function that can lie anywhere */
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
	sw	$25, 40($29)
	sw	$6, 56($29)
	sw	$7, 60($29)
	li	FULL, 17
	beq	PIECE, END, tiles_end
next_piece:
	lbu	T0, P_LOOK(PIECE)
	lw	T1, 60($29)
	lbu	N, P_AT(PIECE)
	andi	W, T0, 15
	sltiu	C0, W, 8
	beqz	C0, tiles_end			/* the kinds from EIGHT on are not for here */
	lbu	ROWS, P_ROWS(PIECE)
	lw	C0, 0(T1)
	lw	C1, 4(T1)
	lbu	FROM, P_FROM(PIECE)
	addu	ROWS, ROWS, N
	addu	C1, C1, C0
	slt	STEP, C1, ROWS
	movn	ROWS, C1, STEP			/* its end, or that of these lines */
	subu	N, N, C0
	slt	STEP, N, $0
	subu	SRC, FROM, N
	movn	FROM, SRC, STEP			/* it began before them */
	movn	N, $0, STEP
	subu	ROWS, ROWS, C0
	subu	ROWS, ROWS, N
	blez	ROWS, piece_end
	andi	T0, T0, 16
	srl	T0, T0, 2
	addu	T1, T1, T0
	lw	T1, 8(T1)
	sll	T0, W, 2
	sll	W, W, 3
	addu	T0, T0, W
	addu	T1, T1, T0			/* look_t */
	lw	TILES, 0(T1)
	lw	PAIRS, 4(T1)
	lw	PAL, 8(T1)
	lh	T1, P_X(PIECE)
	lw	TO8, 56($29)
	lw	W, 60($29)
	sll	T1, T1, 1
	lw	W, 16(W)
	mul	T0, N, W
	addu	TO8, TO8, T0
	addu	TO8, TO8, T1
	lw	CELL, 0(PIECE)
	lw	MASK, P_MASK(PIECE)
	lw	DOTS, P_DOTS(PIECE)
	lbu	LAST, P_LAST(PIECE)
	sw	TO8, 44($29)			/* for the 33rd tile */
	addiu	T0, ROWS, -8
	addu	T1, FROM, T0
	sll	T1, T1, 2
	addu	TILES8, TILES, T1
	sll	T1, T0, 9
	sll	T0, T0, 5
	addu	BACK, T0, T1
	andi	W, TO8, 2
	addu	TO8, TO8, BACK
	sll	FROM, FROM, 2
	lw	C1, 40($29)
	sll	T1, ROWS, 4			/* 80 or 96 bytes for a row, and 16 or 20 */
	sll	N, ROWS, 6
	bnez	W, 1f
	addu	N, N, T1
	addiu	ENTRY, C1, even_end - draw_tiles
	addiu	ENTRY1, C1, alike_end - draw_tiles
	subu	ENTRY, ENTRY, N
	b	next_cell
	subu	ENTRY1, ENTRY1, T1
1:	addu	N, N, T1
	sll	T0, ROWS, 2
	addu	T1, T1, T0
	addiu	ENTRY, C1, odd_end - draw_tiles
	addiu	ENTRY1, C1, alike_odd_end - draw_tiles
	subu	ENTRY, ENTRY, N
	subu	ENTRY1, ENTRY1, T1
next_cell:
	andi	T0, MASK, 1
	beqz	T0, no_cell
	srl	MASK, MASK, 1
a_cell:	lw	W, 0(CELL)
	addiu	CELL, CELL, 4
	andi	T0, W, 31
	andi	PA, W, 0x7c00
	srl	SRC, W, 15
	bne	T0, FULL, cell_other
	addu	PA, PA, PAIRS
	jr	ENTRY
	addu	SRC, SRC, TILES8

	eight	pairs_even
even_end:
	bnez	MASK, next_cell
	addiu	TO8, TO8, 16
cells_end:
	beqz	LAST, piece_end
	lw	CELL, 0(PIECE)
	lw	TO8, 44($29)
	li	LAST, 0
	li	MASK, 0
	addiu	CELL, CELL, 32 * 4
	addu	TO8, TO8, BACK
	b	a_cell
	addiu	TO8, TO8, 32 * 16
piece_end:
	addiu	PIECE, PIECE, P_SIZE
	bne	PIECE, END, next_piece
	nop
tiles_end:
	move	$2, PIECE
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
	jr	$31
	addiu	$29, $29, 48

no_cell:					/* MASK has bit 0 at the tile after CELL now */
	beqz	MASK, cells_end
	subu	T0, $0, MASK
	and	T0, T0, MASK
	clz	T0, T0
	subu	T0, $0, T0
	addiu	T0, T0, 31			/* so many bits are 0 */
	srlv	MASK, MASK, T0
	addiu	T0, T0, 1
	sll	T1, T0, 2
	addu	CELL, CELL, T1
	sll	T1, T0, 4
	addu	TO8, TO8, T1
	b	a_cell
	srl	MASK, MASK, 1

cell_other:
	andi	T1, W, 8
	beqz	T1, cell_loop
	addu	SRC, SRC, TILES
	lbu	W, 0(SRC)			/* one colour, so any row will do, upside down, too */
	sll	W, W, 2
	addu	PA, PA, W
	jr	ENTRY1
	lw	C0, 0(PA)
	eight	alike_even
alike_end:
	then_next
	eight	alike_odd
alike_odd_end:
	then_next
	eight	pairs_odd TO8
odd_end:
	then_next

	.section .text.draw_tiles.loop,"ax",@progbits
	.p2align 2
cell_loop:
	andi	T1, W, 4
	beqz	T1, 1f
	subu	DST, TO8, BACK
	addiu	SRC, SRC, 28			/* upside down */
	subu	SRC, SRC, FROM
	b	2f
	li	STEP, -4
1:	addu	SRC, SRC, FROM
	li	STEP, 4
2:	andi	T0, W, 1
	andi	T1, W, 2
	beqz	T0, cell_holes
	move	N, ROWS
	bnez	T1, cell_full_back
	nop
2:	pairs_odd 0 DST
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	bnez	N, 2b
	addiu	DST, DST, PITCH
	then_next
	.section .text.draw_tiles.back,"ax",@progbits
	.p2align 2
cell_full_back:
	pairs_back
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	bnez	N, cell_full_back
	addiu	DST, DST, PITCH
	then_next
	.section .text.draw_tiles.holes,"ax",@progbits
	.p2align 2
cell_holes:
	srl	PA, W, 5
	andi	PA, PA, 0x3e0
	bnez	T1, cell_holes_back
	addu	PA, PA, PAL
	rows_holes 0 2 4 6 8 10 12 14
	.section .text.draw_tiles.holes_back,"ax",@progbits
	.p2align 2
cell_holes_back:
	rows_holes 14 12 10 8 6 4 2 0
#undef N
#undef FROM
#undef TILES
#undef PAL
#undef CELL
#undef MASK
#undef LAST

/* draw_cells8(cells, mask, rows, to, from, look, dots, last): some of the 33 tiles that lie side by side, 8 bits a dot, two words
 * a row; the first one is line `from' of the tiles */
#define CELL $4
#define MASK $5
#define N $16
#define FROM $17
#define TILES $18
#define PAL $19
#define DOTS2 $2		/* 8 bits for each of the 4 dots at the right; those at the left in DOTS */
#define W2 $3
.macro full8 o0 o1 o2 o3
	sll	T0, W, 1
	srl	T1, W, 7
	andi	T0, T0, 0x1fe
	andi	T1, T1, 0x1fe
	addu	T0, T0, PA
	addu	T1, T1, PA
	lhu	C0, 0(T0)
	lhu	C1, 0(T1)
	srl	T0, W, 15
	srl	T1, W, 23
	andi	T0, T0, 0x1fe
	andi	T1, T1, 0x1fe
	addu	T0, T0, PA
	addu	T1, T1, PA
	sh	C0, \o0(DST)
	lhu	C0, 0(T0)
	sh	C1, \o1(DST)
	lhu	C1, 0(T1)
	sh	C0, \o2(DST)
	sh	C1, \o3(DST)
.endm
.macro one8 k o
	ext	T0, W, 8*\k, 8
	beqz	T0, 1f
	sll	T0, T0, 1
	addu	T0, T0, PA
	lhu	C0, 0(T0)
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
	lw	W2, 4(SRC)
	addu	SRC, SRC, STEP
	addiu	N, N, -1
	.ifc \name,holes8
	and	W, W, DOTS
	and	W2, W2, DOTS2
	.endif
	\name	\o0 \o1 \o2 \o3
	move	W, W2
	\name	\o4 \o5 \o6 \o7
	bnez	N, 5b
	addiu	DST, DST, PITCH
	bnez	MASK, next_cell8
	addiu	TO8, TO8, 16
	b	cells8_end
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
	.section .text.draw_cells8,"ax",@progbits
	.p2align 4
	.globl	draw_cells8
	.type	draw_cells8, @function
draw_cells8:
	addiu	$29, $29, -16
	sw	$4, 16($29)
	sw	$7, 28($29)
	sw	$16, 0($29)
	sw	$17, 4($29)
	sw	$18, 8($29)
	sw	$19, 12($29)
	lw	T1, 36($29)			/* look */
	lw	DOTS2, 40($29)
	lw	FROM, 32($29)
	lw	TILES, 0(T1)
	lw	PAL, 8(T1)
	lui	$1, 0x00ff
	ori	$1, $1, 0x00ff
	andi	DOTS, DOTS2, 0xffff
	srl	DOTS2, DOTS2, 16
	widen	DOTS DOTS
	widen	DOTS2 DOTS2
	sll	FROM, FROM, 3
next_cell8:
	andi	T0, MASK, 1
	beqz	T0, no_cell8
	srl	MASK, MASK, 1
a_cell8:
	lw	C0, 0(CELL)
	addiu	CELL, CELL, 4
	move	N, ROWS
	move	DST, TO8
	srl	SRC, C0, 15
	addu	SRC, SRC, TILES
	andi	PA, C0, 0x1c00
	srl	PA, PA, 1
	andi	T0, C0, 4
	beqz	T0, 1f
	addu	PA, PA, PAL
	addiu	SRC, SRC, 56
	subu	SRC, SRC, FROM
	b	2f
	li	STEP, -8
1:	addu	SRC, SRC, FROM
	li	STEP, 8
2:	andi	T0, C0, 1
	beqz	T0, cell8_holes
	andi	T1, C0, 2
	bnez	T1, cell8_full_back
	nop
	body8	full8 0 2 4 6 8 10 12 14
no_cell8:
	beqz	MASK, cells8_end
	nop
	addiu	CELL, CELL, 4
	b	next_cell8
	addiu	TO8, TO8, 16
cells8_end:
	lw	T0, 44($29)			/* the 33rd? */
	beqz	T0, 1f
	lw	CELL, 16($29)
	lw	TO8, 28($29)
	sw	$0, 44($29)
	li	MASK, 0
	addiu	CELL, CELL, 32 * 4
	b	a_cell8
	addiu	TO8, TO8, 32 * 16
1:	lw	$16, 0($29)
	lw	$17, 4($29)
	lw	$18, 8($29)
	lw	$19, 12($29)
	jr	$31
	addiu	$29, $29, 16
	.section .text.draw_cells8.back,"ax",@progbits
	.p2align 2
cell8_full_back:
	body8	full8 14 12 10 8 6 4 2 0
	.section .text.draw_cells8.holes,"ax",@progbits
	.p2align 2
cell8_holes:
	bnez	T1, cell8_holes_back
	nop
	body8	holes8 0 2 4 6 8 10 12 14
	.section .text.draw_cells8.holes_back,"ax",@progbits
	.p2align 2
cell8_holes_back:
	body8	holes8 14 12 10 8 6 4 2 0
#undef TILES
#undef PAL

/* m7_line(to, x, y, k): k has step of x, step of y, map, dots, palette, how many dots (a multiple of 4).  over: the dots
 * that are 0 are left out */
.macro m7px o over
	srl	$8, $6, 25		/* 7 bits of the row, 7 of the column */
	srl	$9, $5, 25
	sll	$8, $8, 7
	or	$8, $8, $9
	addu	$8, $8, $12
	lbu	$8, 0($8)
	ext	$9, $5, 22, 3
	srl	$3, $6, 19
	andi	$3, $3, 0x38
	sll	$8, $8, 6
	or	$9, $9, $3
	addu	$8, $8, $13
	addu	$9, $9, $8
	lbu	$9, 0($9)
	addu	$5, $5, $10
	.if \over
	beqz	$9, 2f
	addu	$6, $6, $11
	.else
	addu	$6, $6, $11
	.endif
	sll	$9, $9, 1
	addu	$9, $9, $14
	lhu	$9, 0($9)
	sh	$9, \o($4)
2:
.endm
/* the same where a step to the right does not change y: no rotation */
.macro m7fl o over
	srl	$8, $5, 25
	addu	$8, $8, $12
	lbu	$8, 0($8)
	ext	$9, $5, 22, 3
	.if !\over
	addu	$5, $5, $10
	.endif
	sll	$8, $8, 6
	addu	$9, $9, $13
	addu	$9, $9, $8
	lbu	$9, 0($9)
	.if \over
	beqz	$9, 2f
	addu	$5, $5, $10
	.endif
	sll	$9, $9, 1
	addu	$9, $9, $14
	lhu	$9, 0($9)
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
	m7loop	m7_line_far m7px 0
	m7loop	m7_line_flat_far m7fl 0
	m7loop	m7_over m7px 1
	m7loop	m7_over_flat m7fl 1

.macro both reg value
	lui	\reg, \value
	ori	\reg, \reg, \value
.endm
/* m7_line and m7_line_flat when a step is short, as in most lines of most games: then a tile is good for several dots, and
 * the map is asked only when the next one comes.  What is computed for a dot stands beside the end of the one before it: no
 * number is needed right after it was loaded. */
#define TILE $10
#define MAP $12
#define PIX $13
#define PAL $14
#define LAST $15		/* where the line ends */
#define POS $8			/* place in the tile, y << 16 | x, each with 3 bits before the point and 8 behind it */
#define MOVE $9			/* one step */
#define ROOM $11		/* F800F800: the bits of POS that are set when the tile ends */
#define AT_X $5			/* x with 8 bits behind the point; only the number of the tile counts */
#define ROW $6			/* row of the map */
#define NEXT_X $2		/* the size of a tile, with the sign of the step */
#define NEXT_Y $3
#define AT $25
#define V $24
.macro near_dot k o		/* o: where the dot before this one goes, or no number: there is none */
	and	$7, POS, ROOM
	bnez	$7, .Lm7_next\k
	srl	AT, POS, 24
.Lm7_here\k:
	ext	$1, POS, 8, 3
	sll	AT, AT, 3
	.ifnb \o
	sll	V, V, 1
	addu	$1, $1, TILE
	addu	V, V, PAL
	addu	AT, AT, $1
	lhu	V, 0(V)
	addu	POS, POS, MOVE
	sh	V, \o($4)
	.else
	addu	$1, $1, TILE
	addu	POS, POS, MOVE
	addu	AT, AT, $1
	.endif
	lbu	V, 0(AT)
.endm
.macro near_next k		/* a step of less than a tile: the next one in each direction is enough */
.Lm7_next\k:
	andi	$7, POS, 0xf800
	beqz	$7, 1f
	nop
	subu	POS, POS, NEXT_X
	addu	AT_X, AT_X, NEXT_X
1:	and	$7, POS, ROOM
	beqz	$7, 2f
	sra	$1, NEXT_Y, 27		/* 1 or -1 */
	subu	POS, POS, NEXT_Y
	addu	ROW, ROW, $1
2:	ext	$7, AT_X, 11, 7
	andi	$1, ROW, 0x7f
	sll	$1, $1, 7
	addu	$7, $7, MAP
	addu	$7, $7, $1
	lbu	TILE, 0($7)
	srl	AT, POS, 24
	sll	TILE, TILE, 6
	b	.Lm7_here\k
	addu	TILE, TILE, PIX
.endm
.macro last_dot
	sll	V, V, 1
	addu	V, V, PAL
	lhu	V, 0(V)
	jr	$31
	sh	V, -2($4)
.endm
	.section .text.m7_line,"ax",@progbits
	.p2align 4
	.globl	m7_line
	.type	m7_line, @function
m7_line:
	lw	$10, 0($7)
	lw	$11, 4($7)
	lw	MAP, 8($7)
	sra	$8, $10, 14
	sra	$2, $10, 31
	sra	$9, $11, 14
	sra	$3, $11, 31
	xor	$24, $8, $2
	xor	$25, $9, $3
	subu	$24, $24, $2
	subu	$25, $25, $3
	addu	$24, $24, $25
	sltiu	$24, $24, 512
	lw	PIX, 12($7)
	lw	PAL, 16($7)
	beqz	$24, m7_line_far	/* two dots or more */
	lw	LAST, 20($7)
	sll	$9, $11, 2
	sll	NEXT_X, $2, 12
	addu	MOVE, $9, $8
	sll	NEXT_Y, $3, 28
	lui	$24, 0x0800
	addiu	NEXT_X, NEXT_X, 2048
	addu	NEXT_Y, NEXT_Y, $24
	ext	$24, $6, 14, 11
	ext	POS, $5, 14, 11
	srl	AT_X, $5, 14
	sll	$24, $24, 16
	srl	ROW, $6, 25
	or	POS, POS, $24
	both	ROOM 0xf800
	ext	$7, AT_X, 11, 7
	sll	$24, ROW, 7
	sll	LAST, LAST, 1
	addu	$7, $7, $24
	addu	$7, $7, MAP
	addu	LAST, LAST, $4
	lbu	TILE, 0($7)
	nop
	sll	TILE, TILE, 6
	addu	TILE, TILE, PIX
	near_dot 0
1:	near_dot 1 0
	near_dot 2 2
	near_dot 3 4
	addiu	$4, $4, 8
	beq	$4, LAST, 2f
	nop
	near_dot 4, -2
	b	1b
	nop
2:	last_dot
	.section .text.m7_line.next,"ax",@progbits
	.p2align 2
	near_next 1
	near_next 2
	near_next 3
	near_next 4
	near_next 0

/* no rotation: one row of the tiles, and POS has only x, at bit 20: bit 31 is set when the tile ends */
.macro flat_dot k o
	bltz	POS, .Lm7_flat\k
	srl	AT, POS, 28
.Lm7_there\k:
	.ifnb \o
	sll	V, V, 1
	addu	AT, AT, TILE
	addu	V, V, PAL
	lhu	V, 0(V)
	addu	POS, POS, MOVE
	sh	V, \o($4)
	.else
	addu	AT, AT, TILE
	addu	POS, POS, MOVE
	.endif
	lbu	V, 0(AT)
.endm
.macro flat_next k
.Lm7_flat\k:
	addu	AT_X, AT_X, NEXT_X
	sll	POS, POS, 1
	andi	$1, AT_X, 0x7f
	srl	POS, POS, 1
	addu	$1, $1, MAP
	lbu	TILE, 0($1)
	srl	AT, POS, 28
	sll	TILE, TILE, 6
	b	.Lm7_there\k
	addu	TILE, TILE, PIX
.endm
	.section .text.m7_line_flat,"ax",@progbits
	.p2align 4
	.globl	m7_line_flat
	.type	m7_line_flat, @function
m7_line_flat:
	lw	$10, 0($7)
	lw	MAP, 8($7)
	lw	PIX, 12($7)
	sra	$2, $10, 31
	xor	$24, $10, $2
	lw	PAL, 16($7)
	srl	$24, $24, 14+10
	bnez	$24, m7_line_flat_far	/* four dots or more */
	lw	LAST, 20($7)
	ori	NEXT_X, $2, 1
	sll	MOVE, $10, 6
	srl	$24, $6, 25
	sll	POS, $5, 7
	sll	$24, $24, 7
	srl	POS, POS, 1
	addu	MAP, MAP, $24
	srl	AT_X, $5, 25
	ext	$24, $6, 22, 3
	addu	$1, MAP, AT_X
	sll	$24, $24, 3
	lbu	TILE, 0($1)
	addu	PIX, PIX, $24
	sll	LAST, LAST, 1
	sll	TILE, TILE, 6
	addu	LAST, LAST, $4
	addu	TILE, TILE, PIX
	flat_dot 0
1:	flat_dot 1 0
	flat_dot 2 2
	flat_dot 3 4
	addiu	$4, $4, 8
	beq	$4, LAST, 2f
	nop
	flat_dot 4, -2
	b	1b
	nop
2:	last_dot
	.section .text.m7_line_flat.next,"ax",@progbits
	.p2align 2
	flat_next 1
	flat_next 2
	flat_next 3
	flat_next 4
	flat_next 0

/* mix_dots(main, second, to, k): red 11-15, green 6-10, bit 5 the mark, blue 0-4; k: how many dots (a multiple of 8),
 * what to do (0 a + b, 1 half of it, 2 a - b, 3 half of it, 4 only a), the tables of the brightness or 0, how many rows.  With 0 and
 * 2 second has no marks.
 *
 * First the frequent ones: 0, 1, 2 and 4 at full brightness.  They do four dots at once, because most of the time these are
 * alike in their marks.  Two dots are added in one register.  When a colour becomes more than 31, a bit is carried into
 * the next one; that is looked for, and then the four dots are added in another way. */
#define MAIN $4
#define SECOND $5
#define OUT $6
#define STOP $7
#define P0 $8			/* two dots of the main screen, and the next two */
#define P1 $9
#define Q0 $10			/* of the second screen */
#define Q1 $11
#define S0 $12			/* the sums */
#define S1 $13
#define X0 $14
#define X1 $15
#define V0 $24
#define V1 $25
#define U0 $2
#define U1 $3
#define MARKS $1		/* 0020 */
#define OTHERS $16		/* FFDF */
#define CARRY $17		/* 0820, 0821: the bits that blue, green and red are carried into */
#define HALVES $18		/* 7BCF: halves of the colours */
#define TOPS $19		/* 8410: the highest bit of each */
#define LOWS $20		/* 0841: the lowest */

/* dots with their marks -> the picture, where green has 6 bits, the lowest like the highest */
.macro put s u o
	srl	\u, \s, 5
	nor	\u, \u, OTHERS		/* the mark, where green is less than 16 */
	xor	\s, \s, \u
	sw	\s, \o(OUT)
.endm
/* p + q, both without marks -> s, and 31 where it is more */
.macro add_most p q s
	xor	X0, \p, \q
	and	\s, \p, \q
	srl	U0, X0, 1
	and	X0, X0, LOWS
	and	U0, U0, HALVES
	addu	\s, \s, U0		/* half of the sum */
	and	U0, \s, TOPS		/* more than 31? */
	xor	\s, \s, U0
	sll	\s, \s, 1
	or	\s, \s, X0
	srl	X0, U0, 4
	or	\s, \s, U0
	subu	X0, U0, X0
	or	\s, \s, X0
.endm
/* the sum of four dots, S0 is there already; minus: a - b is 31 - (31 - a + b), and P is 31 - a */
.macro add_four minus o over
	xor	X0, P0, Q0
	addu	S1, P1, Q1
	xor	X0, X0, S0
	xor	X1, P1, Q1
	sltu	V0, S0, P0
	xor	X1, X1, S1
	sltu	V1, S1, P1
	or	X0, X0, X1
	or	V0, V0, V1
	and	X0, X0, CARRY
	or	X0, X0, V0
	.if \minus
	bnez	X0, \over
	nor	S0, S0, $0
	nor	S1, S1, $0
	srl	U0, S0, 5
	.else
	bnez	X0, \over
	srl	U0, S0, 5
	.endif
	srl	U1, S1, 5
	nor	U0, U0, OTHERS
	nor	U1, U1, OTHERS
	xor	S0, S0, U0
	xor	S1, S1, U1
	sw	S0, \o(OUT)
	sw	S1, \o+4(OUT)
.endm
/* the same when a colour is more than 31 */
.macro add_over minus o back
	.if !\minus
	xor	P0, P0, MARKS
	xor	P1, P1, MARKS
	.endif
	add_most P0 Q0 S0
	add_most P1 Q1 S1
	.if \minus
	nor	S0, S0, $0
	nor	S1, S1, $0
	.else
	or	S0, S0, MARKS
	or	S1, S1, MARKS
	.endif
	put	S0 U0 \o
	srl	U1, S1, 5
	nor	U1, U1, OTHERS
	xor	S1, S1, U1
	b	\back
	sw	S1, \o+4(OUT)
.endm
.macro four_of_main o back
	srl	U0, P0, 5
	srl	U1, P1, 5
	and	U0, U0, MARKS
	and	U1, U1, MARKS
	or	P0, P0, U0
	or	P1, P1, U1
	sw	P0, \o(OUT)
	b	\back
	sw	P1, \o+4(OUT)
.endm
/* the four dots differ in their marks */
.macro one_by_one some o back
	bal	\some
	nop
	sw	S0, \o(OUT)
	move	P0, P1
	bal	\some
	move	Q0, Q1
	b	\back
	sw	S0, \o+4(OUT)
.endm
/* two dots of P0 and Q0, each as its marks say -> S0 */
.macro some_dots2 name minus half
	.section .text.\name,"ax",@progbits
	.p2align 2
\name:
	and	V1, P0, MARKS
	xor	P0, P0, V1
	.if \half
	and	X1, Q0, MARKS
	xor	Q0, Q0, X1
	.endif
	.if \minus
	nor	S1, P0, MARKS
	add_most S1 Q0 S0
	nor	S0, S0, MARKS
	.else
	add_most P0 Q0 S0
	.endif
	.if \half
	xor	U0, P0, Q0
	and	U1, P0, Q0
	srl	U0, U0, 1
	srl	X1, X1, 5
	and	U0, U0, HALVES
	addu	U1, U1, U0
	sll	U0, X1, 16
	xor	U1, U1, S0
	subu	X1, U0, X1		/* FFFF where it is halved */
	and	U1, U1, X1
	xor	S0, S0, U1
	.endif
	srl	V1, V1, 5
	sll	U0, V1, 16
	xor	S0, S0, P0
	subu	V1, U0, V1		/* FFFF where a dot takes part */
	and	S0, S0, V1
	xor	S0, S0, P0
	srl	U0, S0, 5
	and	U0, U0, MARKS
	jr	$31
	or	S0, S0, U0
.endm
.macro more_dots name
	addiu	MAIN, MAIN, 16
	addiu	SECOND, SECOND, 16
	bne	MAIN, STOP, \name
	addiu	OUT, OUT, 16
	b	mix_end
	nop
.endm
.macro load_four o
	lw	P0, \o(MAIN)
	lw	P1, \o+4(MAIN)
	lw	Q0, \o(SECOND)
	and	U0, P0, P1
	lw	Q1, \o+4(SECOND)
.endm
/* a + b and a - b */
.macro sum_of name minus
	.section .text.\name,"ax",@progbits
	.p2align 4
\name:
	.irp	o, 0, 8
	load_four \o
	and	U0, U0, MARKS
	.if \minus
	nor	P1, P1, $0
	bne	U0, MARKS, .L\name\()_part\o
	nor	P0, P0, $0
	addu	S0, P0, Q0
	.else
	bne	U0, MARKS, .L\name\()_part\o
	addu	S0, P0, Q0
	.endif
	add_four \minus \o .L\name\()_over\o
.L\name\()_back\o:
	.endr
	more_dots \name
	.section .text.\name\().over,"ax",@progbits
	.p2align 2
	.irp	o, 0, 8
.L\name\()_over\o:
	add_over \minus \o .L\name\()_back\o
	.endr
	.section .text.\name\().part,"ax",@progbits
	.p2align 2
	.irp	o, 0, 8
.L\name\()_part\o:
	.if \minus
	nor	P0, P0, $0
	nor	P1, P1, $0
	.endif
	or	U0, P0, P1
	and	U0, U0, MARKS
	bnez	U0, 1f
	nop
	four_of_main \o .L\name\()_back\o
1:	one_by_one \name\()_some \o .L\name\()_back\o
	.endr
	some_dots2 \name\()_some \minus 0
.endm

	.section .text.mix_dots,"ax",@progbits
	.p2align 4
mix_end:
	lw	X0, 24($29)
	lw	$7, 28($29)
	addiu	X0, X0, -1
	beqz	X0, 1f
	sw	X0, 24($29)
	lw	X0, 0($7)		/* the next row */
	lw	X1, 4($7)
	lw	V0, 8($7)
	sll	X0, X0, 1
	subu	MAIN, MAIN, X0
	subu	SECOND, SECOND, X0
	subu	OUT, OUT, X0
	addiu	MAIN, MAIN, PITCH
	addiu	SECOND, SECOND, PITCH
	b	mix_row
	addiu	OUT, OUT, 512
1:	lw	$31, 12($29)
	lw	$16, 0($29)
	lw	$17, 4($29)
	lw	$18, 8($29)
	lw	$19, 16($29)
	lw	$20, 20($29)
	jr	$31
	addiu	$29, $29, 32
	.globl	mix_dots
	.type	mix_dots, @function
mix_dots:
	addiu	$29, $29, -32
	lw	X0, 12($7)		/* rows */
	lw	X1, 4($7)		/* what to do */
	lw	V0, 8($7)		/* the tables */
	sw	X0, 24($29)
	lw	X0, 0($7)		/* how many */
	sw	$7, 28($29)
	sw	$16, 0($29)
	sw	$17, 4($29)
	sw	$18, 8($29)
	sw	$31, 12($29)
	sw	$19, 16($29)
	sw	$20, 20($29)
	sll	X0, X0, 1
mix_row:
	addu	STOP, MAIN, X0
	xori	U0, X1, 3
	bnez	V0, mix_seldom
	addiu	U1, X1, -1
	beqz	U0, mix_seldom
	both	MARKS 0x20
	nor	OTHERS, MARKS, $0
	lui	CARRY, 0x0821
	ori	CARRY, CARRY, 0x0820
	both	HALVES 0x7bcf
	both	TOPS 0x8410
	both	LOWS 0x0841
	beqz	X1, mix_add
	addiu	U0, X1, -2
	beqz	U1, mix_addh
	nop
	beqz	U0, mix_sub
	nop
	b	mix_a
	nop
	.size	mix_dots, .-mix_dots

	sum_of	mix_add 0
	sum_of	mix_sub 1

/* half of a + b; of the second screen only what it draws has marks, and only that is halved */
	.section .text.mix_addh,"ax",@progbits
	.p2align 4
mix_addh:
	.irp	o, 0, 8
	load_four \o
	and	U1, Q0, Q1
	and	U1, U1, MARKS
	and	U0, U0, U1
	bne	U0, MARKS, .Lmix_addh_part\o
	xor	X0, P0, Q0
	and	S0, P0, Q0
	srl	X0, X0, 1
	xor	X1, P1, Q1
	and	X0, X0, HALVES
	srl	X1, X1, 1
	addu	S0, S0, X0
	and	X1, X1, HALVES
	and	S1, P1, Q1
	srl	U0, S0, 5
	addu	S1, S1, X1
	nor	U0, U0, OTHERS
	srl	U1, S1, 5
	xor	S0, S0, U0
	nor	U1, U1, OTHERS
	sw	S0, \o(OUT)
	xor	S1, S1, U1
	sw	S1, \o+4(OUT)
.Lmix_addh_back\o:
	.endr
	more_dots mix_addh
	.section .text.mix_addh.part,"ax",@progbits
	.p2align 2
	.irp	o, 0, 8
.Lmix_addh_part\o:
	or	U0, P0, P1
	and	U0, U0, MARKS
	beqz	U0, 1f
	nor	U1, Q0, Q1
	and	U0, P0, P1
	and	U0, U0, U1
	and	U0, U0, MARKS
	bne	U0, MARKS, 2f
	addu	S0, P0, Q0
	add_four 0 \o .Lmix_addh_over\o		/* all take part, and none is halved */
	b	.Lmix_addh_back\o
	nop
1:	four_of_main \o .Lmix_addh_back\o
2:	one_by_one mix_addh_some \o .Lmix_addh_back\o
	.endr
	.section .text.mix_addh.over,"ax",@progbits
	.p2align 2
	.irp	o, 0, 8
.Lmix_addh_over\o:
	add_over 0 \o .Lmix_addh_back\o
	.endr
	some_dots2 mix_addh_some 0 1

/* only the main screen */
	.section .text.mix_a,"ax",@progbits
	.p2align 4
mix_a:
	lw	P0, 0(MAIN)
	lw	P1, 4(MAIN)
	lw	Q0, 8(MAIN)
	lw	Q1, 12(MAIN)
	addiu	MAIN, MAIN, 16
	.irp	r, P0, P1, Q0, Q1
	srl	U0, \r, 5
	and	\r, \r, OTHERS
	and	U0, U0, MARKS
	or	\r, \r, U0
	.endr
	sw	P0, 0(OUT)
	sw	P1, 4(OUT)
	sw	Q0, 8(OUT)
	sw	Q1, 12(OUT)
	bne	MAIN, STOP, mix_a
	addiu	OUT, OUT, 16
	b	mix_end
	nop

/* what is seldom: another brightness, and half of a - b */
#define P $8
#define Q $9
#define X $10
#define M $11
#define U $12
#define F $13
#define ALL $14			/* FFDF: the colours without the mark */
#define HALF $15		/* 7BCF: halves of them */
#define TOPS_ $24		/* 8410: the highest bit of each */
#define LOWS_ $25		/* 0841: the lowest */
#define MARKS_ $2
#define BRIGHT $3		/* red and green */
#define BLUE $1
#define P_WAS $19		/* the two dots before these, and what came out: often they are the same again */
#define Q_WAS $20
#define SHOWN $31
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
	and	U, M, TOPS_		/* more than 31? */
	beqz	U, 3f
	and	X, X, LOWS_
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
	srl	P, M, 5
	andi	Q, M, 31
	andi	P, P, 0x7fe
	sll	Q, Q, 1
	addu	P, P, BRIGHT
	addu	Q, Q, BLUE
	lhu	P, 0(P)
	lhu	Q, 0(Q)
	srl	X, M, 21
	srl	U, M, 15
	andi	X, X, 0x7fe
	andi	U, U, 0x3e
	addu	X, X, BRIGHT
	addu	U, U, BLUE
	lhu	X, 0(X)
	lhu	U, 0(U)
	or	P, P, Q
	or	X, X, U
	sll	X, X, 16
	or	SHOWN, P, X
	.else
	srl	U, M, 5
	and	U, U, MARKS_		/* green has 6 bits */
	or	SHOWN, M, U
	.endif
2:	sw	SHOWN, \o(OUT)
.endm
.macro two_dots minus half dimmed o part back
	lw	P, \o(MAIN)
	lw	Q, \o(SECOND)
	bne	P, P_WAS, 1f
	move	P_WAS, P
	beq	Q, Q_WAS, 2f
1:	move	Q_WAS, Q
	and	F, P, MARKS_
	.if \half
	and	U, Q, MARKS_
	and	X, F, U
	.else
	move	X, F
	.endif
	and	Q, Q, ALL
	bne	X, MARKS_, \part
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
	lw	P, 0(MAIN)
	addiu	MAIN, MAIN, 4
	beq	P, P_WAS, 2f
	move	P_WAS, P
	and	M, P, ALL
	show	\dimmed 0
	bne	MAIN, STOP, \name
	addiu	OUT, OUT, 4
	b	mix_end
	nop
.endm
	.section .text.mix_seldom,"ax",@progbits
	.p2align 4
mix_seldom:
	move	BRIGHT, $24
	move	U, $15
	both	ALL 0xffdf
	both	HALF 0x7bcf
	both	TOPS_ 0x8410
	both	LOWS_ 0x0841
	both	MARKS_ 0x20
	lw	P_WAS, 0(MAIN)
	nor	P_WAS, P_WAS, $0	/* so the first ones are new */
	beqz	BRIGHT, mix_subh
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
	only_a	mix_a_d 1
	mixer	mix_subh 1 1 0
	mixer	mix_add_d 0 0 1
	mixer	mix_addh_d 0 1 1
	mixer	mix_sub_d 1 0 1
	mixer	mix_subh_d 1 1 1
