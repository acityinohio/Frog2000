/* SPDX-License-Identifier: MIT
 *
 * painter_mips.S: the inner loops of painter.c for the console's processor.  Each has a simple version in C there, and
 * test/painter.sh compares the pictures.  No source of an emulator was read for it.
 *
 * A tile has 8 rows of 16 bits: dot 0 is in bits 14-15, dot 7 in bits 0-1.  Two dots of the background are looked up at once:
 * the 4 bits are the number of an entry of 16 bytes, one word (two colours of the screen) for each of the 4 palettes.  All is
 * drawn in groups of 8 dots that lie in one line of the cache each, from top to bottom.
 */
	.set	noreorder
	.set	noat
	.set	nomacro
	.text

#define PITCH 528
#define J_GROUPS 0		/* job_t */
#define J_TO 8
#define J_STRIP 16
#define J_CELLS 20
#define J_BANKS 24
#define J_PAIRS 28
#define J_FROM 32
#define J_ROWS 36
#define J_SHIFT 40
#define J_COLOUR 44
#define J_USES 48
#define S_ATTR 24		/* strip_t */
#define S_TILES 32

#define T $1
#define JOB $4
#define M $5			/* groups that are still to come */
#define I $6			/* the one in work */
#define TO $7			/* where group 0 would be */
#define DST $8			/* one row further than the one in work */
#define END $9			/* DST in the last row */
#define W $10			/* dots of a row */
#define V $11			/* of the last one that was looked up: its colours are still in C0-C3 */
#define C0 $12
#define C1 $13
#define C2 $14
#define C3 $15
#define BACK $24		/* two dots of the colour behind everything */
#define P0 $25			/* pairs of the palettes of dots 0 and 1, 2 and 3, ... */
#define P1 $3
#define P2 $16
#define P3 $17
#define SRC $18			/* rows of the tile */
#define TILES $19
#define ATTR $20
#define BANKS $2
#define PAIRS $22
#define CELLS $23
#define FROM $30		/* bytes of a tile that are left out */
#define HIGH $21		/* bytes from the first row to behind the last one */

/* the lowest bit of M: out of M, its number into I */
.macro	lowest
	subu	T, $0, M
	and	T, T, M
	xor	M, M, T
	clz	I, T
	xori	I, I, 31
.endm

/* Colours of row W from four places in the table of pairs, if it is not the same row as the one before; then the row, and back
 * to \again if it is not the last one.  Empty rows: see empty_row. */
.macro	row again, p0, p1, p2, p3
	beq	W, V, 99f
	 srl	T, W, 8
	move	V, W
	andi	C0, T, 0xf0
	srl	C1, W, 4
	andi	C1, C1, 0xf0
	andi	C2, W, 0xf0
	sll	C3, W, 4
	andi	C3, C3, 0xf0
	addu	C0, C0, \p0
	addu	C1, C1, \p1
	addu	C2, C2, \p2
	addu	C3, C3, \p3
	lw	C0, 0(C0)
	lw	C1, 0(C1)
	lw	C2, 0(C2)
	lw	C3, 0(C3)
99:	sw	C0, 0-PITCH(DST)
	sw	C1, 4-PITCH(DST)
	sw	C2, 8-PITCH(DST)
	bne	DST, END, \again
	 sw	C3, 12-PITCH(DST)
.endm
.macro	empty_row again
	sw	BACK, 0-PITCH(DST)
	sw	BACK, 4-PITCH(DST)
	sw	BACK, 8-PITCH(DST)
	bne	DST, END, \again
	 sw	BACK, 12-PITCH(DST)
.endm

#define FRAME 56
.macro	enter
	addiu	$29, $29, -FRAME
	sw	$16, 12($29)
	sw	$17, 16($29)
	sw	$18, 20($29)
	sw	$19, 24($29)
	sw	$20, 28($29)
	sw	$21, 32($29)
	sw	$22, 36($29)
	sw	$23, 40($29)
	sw	$30, 44($29)
	sw	$31, 48($29)
	lw	T, J_ROWS(JOB)
	lw	FROM, J_FROM(JOB)
	lw	PAIRS, J_PAIRS(JOB)
	sll	HIGH, T, 9			/* x 528 */
	sll	T, T, 4
	addu	HIGH, HIGH, T
	sll	FROM, FROM, 1
	lw	BACK, 0(PAIRS)
	lw	M, J_GROUPS(JOB)
	lw	TO, J_TO(JOB)
.endm
.macro	leave
	lw	$16, 12($29)
	lw	$17, 16($29)
	lw	$18, 20($29)
	lw	$19, 24($29)
	lw	$20, 28($29)
	lw	$21, 32($29)
	lw	$22, 36($29)
	lw	$23, 40($29)
	lw	$30, 44($29)
	lw	$31, 48($29)
	jr	$31
	 addiu	$29, $29, FRAME
.endm

/* -------------------------------------------------------------- void paint_groups(const job_t *): each group is one tile.  Many
 * tiles are the same in all rows, and often there are many of them side by side: for these there is a way of its own */
#define USES $16		/* uses_at() in painter.c: + address / 16 */
#define LAST $17		/* C0-C3 are of this palette */
#define EVEN $31		/* the bit for "all rows are the same", or 0 if it is not about 8 rows */
	.globl	paint_groups
	.type	paint_groups, @function
	.ent	paint_groups
paint_groups:
	enter
	lw	P1, J_STRIP(JOB)		/* P1: not 0 in the first half of the ring */
	lw	BANKS, J_BANKS(JOB)
	lw	CELLS, J_CELLS(JOB)
	lw	ATTR, S_ATTR(P1)
	lw	USES, J_USES(JOB)
	lw	T, J_ROWS(JOB)
	move	LAST, $0
	andi	EVEN, T, 8
	sll	EVEN, EVEN, 1
	beqz	M, 8f
	 addiu	TILES, P1, S_TILES
1:	lowest
	bnez	CELLS, 6f
	 sll	DST, I, 4
	addu	SRC, TILES, I			/* its tile, palette, bank */
	lbu	SRC, 0(SRC)
	andi	P0, I, 30
	srlv	P0, ATTR, P0
	srl	T, SRC, 4
	andi	T, T, 0x0c
	addu	T, T, BANKS
	lw	T, 0(T)
	andi	P0, P0, 3
	sll	SRC, SRC, 4
	addu	SRC, SRC, T
5:	srl	T, SRC, 4
	addu	T, T, USES
	lbu	T, 0(T)
	sll	P0, P0, 2
	addu	P0, P0, PAIRS
	addu	DST, DST, TO
	and	T, T, EVEN
	bnez	T, 4f
	 addu	END, DST, HIGH
	addu	SRC, SRC, FROM
	move	LAST, $0
	move	V, $0
2:	lhu	W, 0(SRC)
	addiu	SRC, SRC, 2
	beqz	W, 3f
	 addiu	DST, DST, PITCH
	row	2b, P0, P0, P0, P0
	bnez	M, 1b
	 nop
	b	8f
	 nop
3:	empty_row 2b
	bnez	M, 1b
	 nop
	b	8f
	 nop
4:	lhu	W, 0(SRC)			/* all rows are the same */
	bne	P0, LAST, 10f
	 srl	T, W, 8
	beq	W, V, 11f			/* as those of the group before */
	 nop
10:	move	LAST, P0
	move	V, W
	andi	C0, T, 0xf0
	srl	C1, W, 4
	andi	C1, C1, 0xf0
	andi	C2, W, 0xf0
	sll	C3, W, 4
	andi	C3, C3, 0xf0
	addu	C0, C0, P0
	addu	C1, C1, P0
	addu	C2, C2, P0
	addu	C3, C3, P0
	lw	C0, 0(C0)
	lw	C1, 0(C1)
	lw	C2, 0(C2)
	lw	C3, 0(C3)
11:	addiu	DST, DST, 2*PITCH
	sw	C0, 0-2*PITCH(DST)
	sw	C1, 4-2*PITCH(DST)
	sw	C2, 8-2*PITCH(DST)
	sw	C3, 12-2*PITCH(DST)
	sw	C0, 0-PITCH(DST)
	sw	C1, 4-PITCH(DST)
	sw	C2, 8-PITCH(DST)
	bne	DST, END, 11b
	 sw	C3, 12-PITCH(DST)
	bnez	M, 1b
	 nop
8:	beqz	P1, 9f				/* the other half of the ring */
	 lw	M, J_GROUPS+4(JOB)
	lw	TO, J_TO+4(JOB)
	lw	ATTR, S_ATTR+4(P1)
	addiu	TILES, TILES, 32
	beqz	CELLS, 7f
	 move	P1, $0
	addiu	CELLS, CELLS, 128
7:	bnez	M, 1b
	 nop
9:	leave
6:	sll	T, I, 2				/* a cell: where the tile lies, and the palette in bits 0-1 */
	addu	T, T, CELLS
	lw	SRC, 0(T)
	nop
	andi	P0, SRC, 3
	xor	SRC, SRC, P0
	b	5b
	 addu	SRC, SRC, BANKS
	.end	paint_groups
	.size	paint_groups, .-paint_groups


/* -------------------------------------------------------------- void paint_mixed(const job_t *): the first J_SHIFT dots (1-7)
 * of each group belong to the tile before it */
#define SA $18			/* rows of the tile before */
#define SB $19			/* and of the other one */
#define LEFT $20		/* so many bits they have to go */
#define RIGHT $2
#define NEXT $23		/* the tile that was looked up last: its rows, the pairs of its palette */
#define PALS $30
#define HALF $6			/* 0, or 32 in the second half of the ring */
#define MIX C1
#define F_FROM 0		/* in the frame */
#define F_ENTRY 4		/* where the code for groups with two palettes begins */
#define F_PLACE 8		/* the place in the ring of NEXT */
	.globl	paint_mixed
	.type	paint_mixed, @function
	.ent	paint_mixed
paint_mixed:
	enter
	sw	FROM, F_FROM($29)
	bal	1f				/* $31 = here: the program can lie anywhere */
	 lw	T, J_SHIFT(JOB)
here:
1:	addiu	V, $31, mixes-here
	sll	C0, T, 2			/* odd: mixes + 4 x shift - 4, even: mixes + 28 + 2 x shift */
	addiu	C0, C0, -4
	sll	RIGHT, T, 1
	addiu	C1, RIGHT, 28
	andi	T, T, 1
	movz	C0, C1, T
	addu	V, V, C0
	sw	V, F_ENTRY($29)
	li	LEFT, 16
	subu	LEFT, LEFT, RIGHT
	li	T, -1
	sw	T, F_PLACE($29)
	beqz	M, 8f
	 move	HALF, $0
1:	subu	T, $0, M
	and	T, T, M
	xor	M, M, T
	clz	C3, T
	xori	C3, C3, 31
	sll	DST, C3, 4
	addu	DST, DST, TO
	addu	C3, C3, HALF
	lw	T, F_PLACE($29)
	addiu	C0, C3, -1
	andi	C0, C0, 63
	beq	C0, T, 2f			/* the tile before is known already */
	 sw	C3, F_PLACE($29)
	bal	look_up
	 nop
2:	move	SA, NEXT
	move	P0, PALS
	bal	look_up
	 move	C0, C3
	move	SB, NEXT
	move	P3, PALS
	addu	END, DST, HIGH
	move	V, $0
	move	P1, P0
	beq	P0, P3, 4f
	 move	P2, P0
	lw	T, F_ENTRY($29)			/* two palettes, and one pair may have a dot of each */
	subu	MIX, P3, P0
	andi	MIX, MIX, 12
	sll	MIX, MIX, 6
	jr	T
	 addu	MIX, MIX, P0
mixes:	b	6f				/* 1 */
	 move	P0, MIX
	b	7f				/* 3 */
	 move	P1, MIX
	b	4f				/* 5 */
	 move	P2, MIX
	b	4f				/* 7 */
	 move	P3, MIX
6:	move	P1, P3				/* 2 */
7:	move	P2, P3				/* 4 */
4:	lhu	T, 0(SA)			/* 6 */
	lhu	W, 0(SB)
	addiu	SA, SA, 2
	addiu	SB, SB, 2
	sllv	T, T, LEFT
	srlv	W, W, RIGHT
	or	W, W, T
	andi	W, W, 0xffff
	beqz	W, 3f
	 addiu	DST, DST, PITCH
	row	4b, P0, P1, P2, P3
	bnez	M, 1b
	 nop
	b	8f
	 nop
3:	empty_row 4b
	bnez	M, 1b
	 nop
8:	bnez	HALF, 9f
	 lw	M, J_GROUPS+4(JOB)
	lw	TO, J_TO+4(JOB)
	bnez	M, 1b
	 li	HALF, 32
9:	leave

look_up:					/* C0: a place in the ring.  Changes C0-C2 and T */
	lw	C1, J_CELLS(JOB)
	lw	C2, J_BANKS(JOB)
	bnez	C1, 1f
	 lw	T, J_STRIP(JOB)
	srl	C1, C0, 5
	addu	NEXT, T, C0
	lbu	NEXT, S_TILES(NEXT)
	sll	C1, C1, 2
	addu	T, T, C1
	lw	PALS, S_ATTR(T)
	andi	T, C0, 30
	srlv	PALS, PALS, T
	srl	T, NEXT, 4
	andi	T, T, 0x0c
	addu	T, T, C2
	lw	T, 0(T)
	andi	PALS, PALS, 3
	sll	NEXT, NEXT, 4
	addu	NEXT, NEXT, T
2:	lw	T, F_FROM($29)
	sll	PALS, PALS, 2
	addu	PALS, PALS, PAIRS
	jr	$31
	 addu	NEXT, NEXT, T
1:	sll	C0, C0, 2
	addu	C1, C1, C0
	lw	NEXT, 0(C1)
	nop
	andi	PALS, NEXT, 3
	xor	NEXT, NEXT, PALS
	b	2b
	 addu	NEXT, NEXT, C2
	.end	paint_mixed
	.size	paint_mixed, .-paint_mixed

/* -------------------------------------------------------------- void fill_groups(const job_t *): one colour */
	.globl	fill_groups
	.type	fill_groups, @function
	.ent	fill_groups
fill_groups:
	lw	T, J_ROWS(JOB)
	lw	C0, J_COLOUR(JOB)
	sll	C1, T, 9
	sll	T, T, 4
	addu	C1, C1, T
	addiu	C2, JOB, 8
1:	lw	M, J_GROUPS(JOB)
	lw	TO, J_TO(JOB)
	beqz	M, 3f
	 addiu	JOB, JOB, 4
4:	lowest
	sll	DST, I, 4
	addu	DST, DST, TO
	addu	END, DST, C1
2:	addiu	DST, DST, PITCH
	sw	C0, 0-PITCH(DST)
	sw	C0, 4-PITCH(DST)
	sw	C0, 8-PITCH(DST)
	bne	DST, END, 2b
	 sw	C0, 12-PITCH(DST)
	bnez	M, 4b
	 nop
3:	bne	JOB, C2, 1b
	 nop
	jr	$31
	 nop
	.end	fill_groups
	.size	fill_groups, .-fill_groups

/* -------------------------------------------------------------- void paint_sprite(uint16_t *to, const half_t *tile,
 * const uint16_t *colours, uint32_t rows, uint32_t keep, uint32_t way): 8 rows of a sprite, pair after pair from the last dot
 * on, until the rest of the row is clear.  For each of the 16 pairs there is a piece of code of 16 bytes. */
#undef TO
#undef W
#undef T
#define T $1
#define TO $4
#define TILE $5
#define COLOURS $6
#define ROWS $7
#define KEEP $2
#define WAY $3
#define W $8
#define D $9			/* where the next pair goes */
#define STEP $10		/* from a pair to the next one that is drawn */
#define DOWN $11		/* from a row of the tile to the next one that is drawn */
#define CODE $12
#define A $13			/* colours 1 to 3 */
#define B $14
#define C $15
#define ROW $24			/* the pair at which a row begins */
#define X $25
	.globl	paint_sprite
	.type	paint_sprite, @function
	.ent	paint_sprite
paint_sprite:
	addiu	$29, $29, -24			/* room for a tile */
	sw	$31, 20($29)
	bal	1f
	 li	STEP, -4
here2:
1:	addiu	CODE, $31, pairs-here2
	lw	$31, 20($29)
	lw	WAY, 24+20($29)
	lw	KEEP, 24+16($29)
	lhu	A, 2(COLOURS)
	lhu	B, 4(COLOURS)
	lhu	C, 6(COLOURS)
	andi	T, WAY, 0x40
	beqz	T, 3f
	 addiu	ROW, TO, 12
	li	STEP, 4				/* right to left: the other way, and the dots of each pair change places */
	move	ROW, TO
	lui	X, 0x3333
	ori	X, X, 0x3333
	addiu	D, $29, 16
	move	DOWN, $29
2:	lw	W, 0(TILE)
	addiu	TILE, TILE, 4
	addiu	DOWN, DOWN, 4
	srl	T, W, 2
	and	T, T, X
	and	W, W, X
	sll	W, W, 2
	or	W, W, T
	bne	DOWN, D, 2b
	 sw	W, -4(DOWN)
	move	TILE, $29
	srl	T, KEEP, 2
	and	T, T, X
	and	KEEP, KEEP, X
	sll	KEEP, KEEP, 2
	or	KEEP, KEEP, T
3:	andi	WAY, WAY, 0x80			/* upside down */
	li	DOWN, 2
	li	X, -2
	movn	DOWN, X, WAY
	addiu	X, TILE, 14
	movn	TILE, X, WAY
4:	andi	T, ROWS, 1
	beqz	T, 6f
	 srl	ROWS, ROWS, 1
	lhu	W, 0(TILE)
	move	D, ROW
	and	W, W, KEEP
	beqz	W, 6f
	 sll	T, W, 4
5:	andi	T, T, 0xf0
	addu	T, T, CODE
	jr	T
	 srl	W, W, 4
7:	bnez	W, 5b
	 sll	T, W, 4
6:	addu	TILE, TILE, DOWN
	bnez	ROWS, 4b
	 addiu	ROW, ROW, PITCH
	jr	$31
	 addiu	$29, $29, 24
	.align	4
.macro	pair first, second
	sh	\first, 0(D)
	sh	\second, 2(D)
	b	7b
	 addu	D, D, STEP
.endm
.macro	one which, at
	sh	\which, \at(D)
	b	7b
	 addu	D, D, STEP
	nop
.endm
pairs:	b	7b
	 addu	D, D, STEP
	nop
	nop
	one	A, 2
	one	B, 2
	one	C, 2
	one	A, 0
	pair	A, A
	pair	A, B
	pair	A, C
	one	B, 0
	pair	B, A
	pair	B, B
	pair	B, C
	one	C, 0
	pair	C, A
	pair	C, B
	pair	C, C
	.end	paint_sprite
	.size	paint_sprite, .-paint_sprite
