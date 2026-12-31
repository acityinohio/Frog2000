/* SPDX-License-Identifier: MIT
 *
 * chips/fx_mips.S: what the code that fx_mips.h makes for the programs of the Super FX has in common: the way in and out,
 * the lines of the cache, the two memories and the dots.  test/fx.sh compares all of it with the simple version in fx.c.
 *
 * Each routine takes A0 and A1, gives V0, and leaves everything alone but AT, V0, V1, A0, A1, HI and LO, and the registers
 * of the chip that it is for.
 */
#include "chips/fx_places.h"
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32

#define AT $1
#define V0 $2
#define V1 $3
#define A0 $4
#define A1 $5
#define RA $31
/* the registers of the chip are in $6 (R0) to $20 (R14), in the upper half; the lower one is 0 */
#define R0 $6
#define R1 $7
#define R2 $8
#define R6 $12
#define R14 $20
#define T $21			/* the time: cycles since the end of the slice, - 1.  Below 0: it goes on */
#define E $22			/* when the last byte that is paid for is there: E - T bytes are still to come, if that is above 0 */
#define W $23			/* fx.lines */
#define RAM_AT $24		/* when the RAM is ready, as T */
#define MEM $25			/* the bank in RAM */
#define ONE $28			/* 10000h */
#define S $30			/* the state, and behind it struct run */

	.section .text.fx_mips, "ax", @progbits

.macro routine name
	.globl	\name
	.type	\name, @function
	.ent	\name
\name:
.endm
.macro done name
	.end	\name
	.size	\name, . - \name
.endm

/* ---------------------------------------------------------------- in and out */

.macro two_back a, b, at			/* two registers to the state */
	srl	AT, \a, 16
	or	AT, AT, \b
	sw	AT, \at(S)
.endm
.macro all_to_state
	two_back $6, $7, 0
	two_back $8, $9, 4
	two_back $10, $11, 8
	two_back $12, $13, 12
	two_back $14, $15, 16
	two_back $16, $17, 20
	two_back $18, $19, 24
	srl	AT, $20, 16
	sh	AT, 28(S)
	sw	T, X_T(S)
	sw	E, X_E(S)
	sw	W, FX_LINES(S)
	sw	RAM_AT, X_RAM_AT(S)
.endm
.macro two a, b, at
	lw	AT, \at(S)
	sll	\a, AT, 16
	and	\b, AT, V1
.endm

/* const void *fx_enter(const void *code, void *state): to code, until something calls fx_leave from there: gives where that was */
	.align	4
	routine	fx_enter
	addiu	$sp, $sp, -64
	sw	$16, 16($sp)
	sw	$17, 20($sp)
	sw	$18, 24($sp)
	sw	$19, 28($sp)
	sw	$20, 32($sp)
	sw	$21, 36($sp)
	sw	$22, 40($sp)
	sw	$23, 44($sp)
	sw	$28, 48($sp)
	sw	$30, 52($sp)
	sw	RA, 56($sp)
	move	S, A1
.Lall_back:					/* and to A0 */
	lui	V1, 0xffff
	two	$6, $7, 0
	two	$8, $9, 4
	two	$10, $11, 8
	two	$12, $13, 12
	two	$14, $15, 16
	two	$16, $17, 20
	two	$18, $19, 24
	lhu	$20, 28(S)
	lw	T, X_T(S)
	sll	$20, $20, 16
	lw	E, X_E(S)
	lw	W, FX_LINES(S)
	lw	RAM_AT, X_RAM_AT(S)
	lw	MEM, X_MEM(S)
	jr	A0
	 lui	ONE, 1
	done	fx_enter

	routine	fx_leave
.Lleave:
	all_to_state
	lw	$16, 16($sp)
	lw	$17, 20($sp)
	lw	$18, 24($sp)
	lw	$19, 28($sp)
	lw	$20, 32($sp)
	lw	$21, 36($sp)
	lw	$22, 40($sp)
	lw	$23, 44($sp)
	lw	$28, 48($sp)
	lw	$30, 52($sp)
	move	V0, RA
	lw	RA, 56($sp)
	jr	RA
	 addiu	$sp, $sp, 64
	done	fx_leave

/* void in_c(unsigned what, unsigned value): what is rare, in C.  It finds the registers in struct run */
	routine	fx_rare				/* A0: which one it is */
	sw	RA, X_BACK(S)
	all_to_state
	lw	$25, X_IN_C(S)
	jalr	$25
	 nop
	b	.Lall_back
	 lw	A0, X_BACK(S)
	done	fx_rare

/* Behind a jump to an address that was not known before: it is in X_TO */
	.align	4
	routine	fx_go_to
	lw	A0, X_TO(S)
	lhu	V0, FX_CBR(S)
	lw	V1, X_NAME_IN(S)
	subu	V0, A0, V0
	andi	V0, V0, 0xffff
	sltiu	V0, V0, 512
	bnez	V0, 1f
	 srl	AT, A0, 8
	lw	V1, X_NAME_OUT(S)
1:	xor	AT, AT, A0
	andi	AT, AT, NEAR - 1
	sll	AT, AT, 3
	addu	AT, AT, S
	lw	A1, X_NEAR(AT)
	or	V1, V1, A0
	bne	A1, V1, .Lfar
	 lw	A1, X_NEAR + 4(AT)
	beqz	V0, .Lgo_outside
	 srl	AT, A0, 4
	srlv	AT, W, AT
	andi	AT, AT, 1
	beqz	AT, 1f
	 nop
	jr	A1
	 nop
1:	lw	V0, X_NO_ROM(S)
	bnez	V0, .Lleave			/* C sees that the chip has to wait */
	 li	RA, 1
	bal	.Lfill_at
	 sw	A1, X_BACK(S)
	lw	A1, X_BACK(S)
	jr	A1
	 nop
.Lgo_outside:
	subu	V1, E, T
	blez	V1, 1f				/* in the middle of 16 bytes that are paid for? */
	 andi	AT, A0, 15
	jr	A1
	 nop
1:	bnez	AT, 1f
	 addiu	V0, T, 1
	bgez	V0, .Lleave			/* here the slice may end */
	 li	RA, 1
1:	bal	.Loutside_at
	 sw	A1, X_BACK(S)
	lw	A1, X_BACK(S)
	jr	A1
	 nop
.Lfar:	b	.Lleave
	 move	RA, $0
	done	fx_go_to

/* ---------------------------------------------------------------- the lines of the cache, and code outside of it: pay() */

/* A line that is not in the cache.  A0: its address, and in the lowest four bits the cycles that T does not have yet */
	.align	4
	routine	fx_line
	andi	V0, A0, 15
	addu	T, T, V0
	lw	V1, X_ROM_AT(S)
	srl	A1, A0, 4
	slt	AT, T, V1
	movn	T, V1, AT
	li	AT, 1
	sllv	AT, AT, A1
	or	W, W, AT
	sw	T, X_ROM_AT(S)
	lw	AT, X_LINE(S)
	addu	E, T, AT			/* all 16 have come */
	subu	T, E, V0
	addiu	T, T, -16
.Lcopy:	lw	V1, X_PROGRAM_MASK(S)
	srl	A0, A0, 4
	sll	A0, A0, 4
	lw	A1, X_PROGRAM(S)
	and	V1, A0, V1
	addu	A1, A1, V1
	andi	A0, A0, 0x1f0
	addu	A0, A0, S
	lw	V0, 0(A1)
	lw	V1, 4(A1)
	lw	AT, 8(A1)
	lw	A1, 12(A1)
	sw	V0, FX_CACHE(A0)
	sw	V1, FX_CACHE + 4(A0)
	sw	AT, FX_CACHE + 8(A0)
	jr	RA
	 sw	A1, FX_CACHE + 12(A0)
	done	fx_line
/* The same behind a jump to A0, somewhere in the line; T is right */
	routine	fx_line_at
.Lfill_at:
	lw	V1, X_ROM_AT(S)
	srl	A1, A0, 4
	slt	AT, T, V1
	movn	T, V1, AT
	li	AT, 1
	sllv	AT, AT, A1
	or	W, W, AT
	sw	T, X_ROM_AT(S)
	lw	AT, X_LINE(S)
	andi	V0, A0, 15			/* those in front of it come first */
	addu	E, T, AT
	addu	T, E, V0
	b	.Lcopy
	 addiu	T, T, -16
	done	fx_line_at

.macro in_the_window where			/* the cache may be for this address now */
	lhu	V1, FX_CBR(S)
	subu	AT, A0, V1
	andi	AT, AT, 0xffff
	sltiu	AT, AT, 512
	bnez	AT, \where
.endm
/* 16 bytes outside of the cache.  A0 as for fx_line.  Here the slice may end */
	.align	4
	routine	fx_outside
	andi	V0, A0, 15
	addu	AT, T, V0
	addiu	AT, AT, 1
	bgez	AT, .Lleave
	 nop
.Loutside:
	in_the_window .Lleave
	 lw	V1, X_ROM_AT(S)
	addu	T, T, V0
	slt	AT, T, V1
	movn	T, V1, AT
	sw	T, X_ROM_AT(S)
	lw	AT, X_LINE(S)
	addu	E, T, AT
	subu	T, E, V0
	jr	RA
	 addiu	T, T, -16
	done	fx_outside
/* In the middle of an instruction: here it may not, unless the time is over since long: ANYWHERE */
	routine	fx_outside_amid
	slti	AT, T, 2048
	bnez	AT, .Loutside
	 andi	V0, A0, 15
	b	.Lleave
	 nop
	done	fx_outside_amid
/* behind a jump to A0, not the first of its 16 bytes */
	routine	fx_outside_at
	in_the_window .Lleave
	 nop
.Loutside_at:
	lw	V1, X_ROM_AT(S)
	andi	V0, A0, 15
	slt	AT, T, V1
	movn	T, V1, AT
	addiu	V0, V0, -16			/* - so many are to come */
	lw	AT, X_BYTE(S)
	sw	T, X_ROM_AT(S)
	mul	AT, AT, V0
	subu	E, T, AT
	jr	RA
	 addu	T, E, V0
	done	fx_outside_at

/* the time is ahead by so much: MORE for each byte that is still to come.  \left > 0 */
.macro early to, left
	lw	AT, X_EARLY(S)
	sllv	\to, \left, AT
.endm
/* a jump away from there: the rest does not come */
	routine	fx_outside_left
	subu	V1, E, T
	blez	V1, 1f
	 nop
	early	AT, V1
	subu	T, T, AT
	move	E, T
1:	jr	RA
	 nop
	done	fx_outside_left

/* Is A0 outside of the cache? */
	routine	fx_apart
	in_the_window .Lleave
	 nop
	jr	RA
	 nop
	done	fx_apart

/* CACHE.  A0: where it begins from now on, A1: X_NAME_IN for that */
	routine	fx_empty
	lhu	AT, FX_CBR(S)
	beq	AT, A0, 3f
	 subu	V1, E, T
	blez	V1, 2f
	 nop
	early	AT, V1
	subu	T, T, AT
	move	E, T
2:	sh	A0, FX_CBR(S)
	sw	A0, X_CBR(S)
	sw	A1, X_NAME_IN(S)
	move	W, $0
	sw	$0, X_STRANGE(S)
	li	AT, 1
	sw	AT, X_ABLE(S)
1:	bnez	W, 4f
	 addiu	AT, T, 1
	bgez	AT, .Lleave
	 nop
4:	jr	RA
	 nop
3:	lw	AT, X_STRANGE(S)		/* it stays as it is */
	beqz	AT, 1b
	 nop
	b	.Lleave
	 nop
	done	fx_empty

/* ---------------------------------------------------------------- RAM */

/* A0 is an address in the lower half: makes a place of it, and AT is 1 if it is an odd one */
.macro place
	sh	A0, FX_LAST(S)
	lw	V1, X_MEM_MASK(S)
	andi	AT, A0, 1
	and	A0, A0, V1
.endm
/* hold(ram_free), and then so many bytes come */
.macro comes how, early
	subu	V1, E, T
	bgtz	V1, \early
	 slt	AT, T, RAM_AT
	movn	T, RAM_AT, AT
	lw	AT, \how(S)
	addu	T, T, AT
	move	RAM_AT, T
.endm
.macro comes_early how, back
	early	AT, V1
	subu	V1, T, AT			/* so_far() */
	slt	AT, V1, RAM_AT
	movz	RAM_AT, V1, AT
	lw	AT, \how(S)
	addu	RAM_AT, RAM_AT, AT
	subu	AT, RAM_AT, V1
	addu	T, T, AT
	b	\back
	 addu	E, E, AT
.endm
.macro goes how, early
	subu	V1, E, T
	bgtz	V1, \early
	 slt	AT, T, RAM_AT
	movn	T, RAM_AT, AT
	lw	AT, \how(S)
	addu	RAM_AT, T, AT
.endm
.macro goes_early how, back
	early	AT, V1
	subu	V1, T, AT
	slt	AT, V1, RAM_AT
	movz	RAM_AT, V1, AT
	subu	AT, RAM_AT, V1
	addu	T, T, AT
	addu	E, E, AT
	lw	AT, \how(S)
	b	\back
	 addu	RAM_AT, RAM_AT, AT
.endm
/* A0: the address in the upper half */
	.align	4
	routine	fx_ldw
	comes	X_WORD, 2f
1:	srl	A0, A0, 16
.Lword:	place
	bnez	AT, 3f
	 addu	A0, A0, MEM
	lhu	V0, 0(A0)
	jr	RA
	 sll	V0, V0, 16
3:	lbu	V0, 0(A0)
	lbu	V1, -1(A0)
	sll	V0, V0, 16
	sll	V1, V1, 24
	jr	RA
	 or	V0, V0, V1
2:	comes_early X_WORD, 1b
	done	fx_ldw
	.align	4
	routine	fx_ldb
	comes	X_BYTE, 2f
1:	srl	A0, A0, 16
	place
	addu	A0, A0, MEM
	addiu	T, T, 1
	addiu	E, E, 1
	lbu	V0, 0(A0)
	jr	RA
	 sll	V0, V0, 16
2:	comes_early X_BYTE, 1b
	done	fx_ldb
/* LMS and LM.  A0: the address, in the lower half */
	routine	fx_lms
	comes	X_WORD, 2f
1:	addiu	T, T, 1
	b	.Lword
	 addiu	E, E, 1
2:	comes_early X_WORD, 1b
	done	fx_lms
/* A1: what goes there */
	routine	fx_sbk
	lhu	A0, FX_LAST(S)
	done	fx_sbk
	routine	fx_sms
	b	.Lstw
	 sll	A0, A0, 16
	done	fx_sms
	.align	4
	routine	fx_stw
.Lstw:	goes	X_WORD, 2f
1:	srl	A0, A0, 16
	place
	srl	A1, A1, 16
	bnez	AT, 3f
	 addu	A0, A0, MEM
	jr	RA
	 sh	A1, 0(A0)
3:	sb	A1, 0(A0)
	srl	A1, A1, 8
	jr	RA
	 sb	A1, -1(A0)
2:	goes_early X_WORD, 1b
	done	fx_stw
	.align	4
	routine	fx_stb
	goes	X_BYTE, 2f
1:	srl	A0, A0, 16
	place
	addu	A0, A0, MEM
	srl	A1, A1, 16
	jr	RA
	 sb	A1, 0(A0)
2:	goes_early X_BYTE, 1b
	done	fx_stb

/* STW (Rn), INC Rn, LOOP, INC Rn, with R13 here: the games clear their picture with that.  All rounds but the last ones at
 * once, as far as the slice goes: the RAM takes more time than the instructions.  A0: Rn, V0: the same behind it */
	routine	fx_clear
	srl	V1, $18, 16			/* R12 */
	sltiu	AT, V1, 3
	subu	A1, E, T
	bnez	AT, 9f				/* 0: that would be 65536 */
	 move	V0, A0
	bgtz	A1, 9f
	 addiu	A1, T, 1
	slt	AT, A1, RAM_AT
	movn	A1, RAM_AT, AT			/* then the first word can go there, */
	addiu	A0, A1, 8 + 1			/* and at 8 cycles before the end of the slice none any more */
	subu	A0, $0, A0
	blez	A0, 9f
	 lw	AT, X_WORD(S)
	divu	$0, A0, AT
	addiu	V1, V1, -2
	mflo	A0
	slt	AT, A0, V1
	movz	A0, V1, AT			/* so many */
	beqz	A0, 9f
	 lw	AT, X_WORD(S)
	sll	V1, A0, 16
	subu	$18, $18, V1
	mul	V1, A0, AT
	addu	RAM_AT, A1, V1
	subu	T, RAM_AT, AT
	addiu	T, T, 3
	sw	RA, X_BACK(S)
	lw	RA, X_MEM_MASK(S)
	srl	AT, V0, 16
	sll	V1, A0, 17
	addu	V0, V0, V1
	srl	A1, R0, 16
	andi	V1, AT, 1
	bnez	V1, 2f
	 nop
1:	and	V1, AT, RA
	addu	V1, V1, MEM
	addiu	A0, A0, -1
	sh	A1, 0(V1)
	bnez	A0, 1b
	 addiu	AT, AT, 2
	lw	RA, X_BACK(S)
9:	jr	RA
	 nop
2:	and	V1, AT, RA
	addu	V1, V1, MEM
	addiu	A0, A0, -1
	sb	A1, 0(V1)
	addiu	AT, AT, 2
	srl	RA, A1, 8
	sb	RA, -1(V1)
	bnez	A0, 2b
	 lw	RA, X_MEM_MASK(S)
	lw	RA, X_BACK(S)
	jr	RA
	 nop
	done	fx_clear

/* ---------------------------------------------------------------- ROM */

/* R14 was written: ask_rom() */
	.align	4
	routine	fx_ask
	lw	V0, X_DATA_MASK(S)
	srl	AT, R14, 16
	lw	V1, X_DATA(S)
	and	V0, V0, AT
	addu	V0, V0, V1
	lbu	V0, 0(V0)
	subu	V1, E, T
	lw	AT, X_BYTE(S)
	sb	V0, FX_BUFFER(S)
	bgtz	V1, 1f
	 addu	A0, T, AT
	jr	RA
	 sw	A0, X_ROM_AT(S)
1:	early	V0, V1
	subu	A0, A0, V0
	sw	A0, X_ROM_AT(S)
	lw	AT, X_BYTE(S)
	addu	T, T, AT			/* the next byte of the program has to wait for it */
	jr	RA
	 addu	E, E, AT
	done	fx_ask
.macro wait_rom
	lw	V0, X_ROM_AT(S)
	subu	V1, E, T
	bgtz	V1, 2f
	 slt	AT, T, V0
	movn	T, V0, AT
.endm
.macro wait_rom_early
2:	early	AT, V1
	subu	AT, T, AT
	subu	AT, V0, AT
	blez	AT, 1b
	 nop
	addu	T, T, AT
	b	1b
	 addu	E, E, AT
.endm
	.align	4
	routine	fx_getb				/* the byte, in the upper half */
	wait_rom
1:	lbu	V0, FX_BUFFER(S)
	jr	RA
	 sll	V0, V0, 16
	wait_rom_early
	done	fx_getb
	routine	fx_getc
	wait_rom
1:	lbu	V1, FX_POR(S)
	lbu	A0, FX_BUFFER(S)
	andi	V1, V1, 12
	bnez	V1, .Lcolour
	 nop
	jr	RA
	 sb	A0, FX_COLR(S)
	wait_rom_early
	done	fx_getc
	routine	fx_romb				/* A0: the bank, in the upper half */
	wait_rom
1:	srl	A0, A0, 16
	sb	A0, FX_ROMBR(S)
	sb	A0, X_KEY + 1(S)		/* key_0() */
	andi	A0, A0, 0x7f
	lw	V1, X_BANKS(S)
	sll	A0, A0, 3
	addu	V1, V1, A0
	lw	V0, 0(V1)
	lhu	V1, 4(V1)
	sw	V0, X_DATA(S)
	jr	RA
	 sw	V1, X_DATA_MASK(S)
	wait_rom_early
	done	fx_romb
	routine	fx_color			/* A0: a register */
	lbu	V1, FX_POR(S)
	srl	A0, A0, 16
	andi	V1, V1, 12
	bnez	V1, .Lcolour
	 nop
	jr	RA
	 sb	A0, FX_COLR(S)
.Lcolour:					/* colour() */
	andi	AT, V1, 4
	beqz	AT, 1f
	 andi	A0, A0, 255
	andi	V0, A0, 0xf0
	srl	A0, A0, 4
	or	A0, A0, V0
1:	andi	AT, V1, 8
	beqz	AT, 1f
	 lbu	V0, FX_COLR(S)
	andi	A0, A0, 15
	andi	V0, V0, 0xf0
	or	A0, A0, V0
1:	jr	RA
	 sb	A0, FX_COLR(S)
	done	fx_color

/* ---------------------------------------------------------------- multiplication */

.macro longer how
	lw	AT, \how(S)
	addu	T, T, AT
	addu	E, E, AT
.endm
	routine	fx_mult
	sll	A0, A0, 8
	sll	A1, A1, 8
	mult	A0, A1
	longer	X_MULT
	jr	RA
	 mfhi	V0
	done	fx_mult
	routine	fx_umult
	sll	A0, A0, 8
	sll	A1, A1, 8
	multu	A0, A1
	longer	X_MULT
	jr	RA
	 mfhi	V0
	done	fx_umult
	routine	fx_fmult			/* gives all 32 bits, and C goes to X_C */
	mult	A0, R6
	longer	X_FMULT
	mfhi	V0
	srl	AT, V0, 15
	andi	AT, AT, 1
	jr	RA
	 sw	AT, X_C(S)
	done	fx_fmult

/* ---------------------------------------------------------------- dots */

/* CMODE.  A0 and A1 as for fx_rare, for the bit that says how the tiles lie */
	routine	fx_cmode
	srl	V0, A1, 16
	lbu	V1, FX_POR(S)
	andi	V0, V0, 31
	xor	V1, V1, V0
	andi	V1, V1, 16
	bnez	V1, fx_rare
	 lw	V1, X_DEPTH(S)
	sb	V0, FX_POR(S)
	sb	V0, X_KEY + 5(S)		/* key_1() */
	andi	AT, V0, 2
	xori	A0, V1, 8
	movz	AT, $0, A0			/* not with 256 colours */
	srl	AT, AT, 1
	sw	AT, X_DITHER(S)
	andi	AT, V0, 8
	or	A0, A0, AT
	li	AT, 15
	li	A1, 255
	movz	AT, A1, A0			/* of the colour so many bits count */
	sltiu	V1, V1, 4
	li	A1, 3
	movn	AT, A1, V1
	andi	V0, V0, 1
	sll	V0, V0, 8
	or	AT, AT, V0
	jr	RA
	 sw	AT, X_SOLID(S)
	done	fx_cmode
	.align	4
	routine	fx_plot
	srl	A0, R1, 16
	lbu	V0, FX_COLR(S)
	lw	V1, X_DITHER(S)
	addu	R1, R1, ONE
	beqz	V1, 1f
	 srl	A1, R2, 16
	xor	AT, A0, A1
	and	AT, AT, V1
	beqz	AT, 1f
	 nop
	srl	V0, V0, 4			/* the other colour */
1:	lw	V1, X_SOLID(S)
	ori	AT, V0, 256
	and	AT, AT, V1
	beqz	AT, 9f
	 andi	A0, A0, 255
	andi	A1, A1, 255
	sll	A1, A1, 8
	srl	AT, A0, 3
	or	A1, A1, AT
	lhu	AT, FX_WHERE(S)
	bne	AT, A1, .Lother_row
	 nor	A0, A0, $0
.Lthis_row:
	lw	V1, X_SPREAD(S)
	andi	A0, A0, 7
	andi	AT, V0, 15
	sll	AT, AT, 2
	addu	V1, V1, AT
	lw	V1, 0(V1)			/* its bits, for the dot on the right */
	lw	AT, X_ONES(S)
	lw	A1, FX_DOTS(S)
	sllv	V1, V1, A0
	sllv	AT, AT, A0
	nor	AT, AT, $0
	and	A1, A1, AT
	or	A1, A1, V1
	lw	V1, X_DEEP(S)
	bnez	V1, 5f
	 sw	A1, FX_DOTS(S)
4:	li	AT, 1
	lbu	V1, FX_DRAWN(S)
	sllv	AT, AT, A0
	or	V1, V1, AT
	li	AT, 255
	beq	V1, AT, .Lrow
	 sb	V1, FX_DRAWN(S)
9:	jr	RA
	 nop
5:	lw	V1, X_SPREAD(S)			/* 256 colours: the other four bits */
	srl	V0, V0, 4
	sll	V0, V0, 2
	addu	V1, V1, V0
	lw	V1, 0(V1)
	lw	A1, FX_DOTS + 4(S)
	sllv	V1, V1, A0
	and	A1, A1, AT
	or	A1, A1, V1
	b	4b
	 sw	A1, FX_DOTS + 4(S)
.Lother_row:					/* first the old one goes to the RAM */
	lbu	V1, FX_DRAWN(S)
	beqz	V1, .Lthis_row
	 sh	A1, FX_WHERE(S)
	sh	AT, FX_WHERE(S)
	sw	RA, X_BACK(S)
	sw	V0, X_KEEP(S)
	sw	A0, X_KEEP + 4(S)
	bal	.Lrow
	 sw	A1, X_KEEP + 8(S)
	lw	RA, X_BACK(S)
	lw	V0, X_KEEP(S)
	lw	A0, X_KEEP + 4(S)
	lw	A1, X_KEEP + 8(S)
	b	.Lthis_row
	 sh	A1, FX_WHERE(S)
	done	fx_plot
/* LOOP, PLOT, with R13 here: a surface is filled with that.  All rounds but the last one, as far as the slice goes, for each
 * eight dots at once.  A round takes two cycles, and more where dots go to the RAM: before the first one, if it is in
 * another eight than those before, and behind the last one.  So the first of eight does not begin where the slice could end
 * before the last of them does.  In X_KEEP: the four bytes if all eight dots are drawn; where; which dots; how many */
	.align	4
	routine	fx_plots
	lw	AT, X_DEEP(S)
	lbu	V0, FX_COLR(S)
	lw	V1, X_SOLID(S)
	bnez	AT, .Lone_by_one
	 ori	AT, V0, 256
	and	AT, AT, V1
	beqz	AT, .Lone_by_one		/* these dots are not drawn */
	 subu	A0, E, T
	bgtz	A0, .Lone_by_one
	 lw	A1, X_SPREAD(S)
	andi	AT, V0, 15
	sll	AT, AT, 2
	addu	AT, A1, AT
	lw	AT, 0(AT)
	sll	A0, AT, 8
	subu	A0, A0, AT			/* 255 for each 1 */
	lw	AT, X_DITHER(S)
	beqz	AT, 1f
	 srl	V0, V0, 4
	ori	AT, V0, 256			/* every second dot has the other colour */
	and	AT, AT, V1
	beqz	AT, .Lone_by_one
	 sll	V0, V0, 2
	addu	AT, A1, V0
	lw	AT, 0(AT)
	sll	A1, AT, 8
	subu	A1, A1, AT
	xor	A1, A1, A0
	lui	AT, 0x5555
	ori	AT, AT, 0x5555
	srl	V0, R2, 16
	andi	V0, V0, 1
	sllv	AT, AT, V0
	and	A1, A1, AT
	xor	A0, A0, A1
1:	sw	A0, X_KEEP(S)
	sw	RA, X_BACK(S)
.Leight:
	slti	AT, T, -20
	slti	V0, RAM_AT, -20
	and	AT, AT, V0
	beqz	AT, 9f
	 srl	V1, $18, 16			/* R12 */
	addiu	V1, V1, -1			/* 0: that would be 65536 */
	blez	V1, 9f
	 srl	A0, R1, 16
	andi	A0, A0, 255
	andi	V0, A0, 7
	li	AT, 8
	subu	AT, AT, V0
	slt	A1, AT, V1
	movn	V1, AT, A1			/* so many */
	li	AT, 255
	srlv	A1, AT, V0
	addu	V0, V0, V1
	srlv	AT, AT, V0
	xor	A1, A1, AT			/* these */
	srl	A0, A0, 3
	srl	AT, R2, 16
	andi	AT, AT, 255
	sll	AT, AT, 8
	or	A0, A0, AT
	lhu	AT, FX_WHERE(S)
	lbu	V0, FX_DRAWN(S)
	beq	AT, A0, 1f
	 and	AT, V0, A1
	beqz	V0, 2f
	 sw	A0, X_KEEP + 4(S)
	sw	A1, X_KEEP + 8(S)		/* first the old ones go to the RAM */
	sw	V1, X_KEEP + 12(S)
	bal	.Lrow
	 addiu	T, T, 2
	lw	A0, X_KEEP + 4(S)
	lw	A1, X_KEEP + 8(S)
	lw	V1, X_KEEP + 12(S)
	addiu	T, T, -2
	move	V0, $0
2:	sh	A0, FX_WHERE(S)
	move	AT, $0
1:	bnez	AT, 9f				/* one of them waits already: then all eight can be there before the last one */
	 sll	AT, V1, 16
	addu	R1, R1, AT
	subu	$18, $18, AT
	sll	V1, V1, 1
	addu	T, T, V1
	lw	AT, X_ONES(S)
	lw	V1, X_KEEP(S)
	mul	AT, AT, A1
	or	V0, V0, A1
	lw	A1, FX_DOTS(S)
	xor	V1, V1, A1
	and	V1, V1, AT
	xor	V1, V1, A1
	sw	V1, FX_DOTS(S)
	li	AT, 255
	bne	V0, AT, .Leight
	 sb	V0, FX_DRAWN(S)
	bal	.Lrow
	 nop
	b	.Leight
	 nop
9:	lw	RA, X_BACK(S)
.Lone_by_one:
	jr	RA
	 nop
	done	fx_plots
/* dots_out(), with dots */
	.align	4
	routine	fx_row
.Lrow:	lhu	V0, FX_WHERE(S)
	lw	V1, X_SHAPE(S)
	andi	A0, V0, 31			/* x / 8 */
	srl	V0, V0, 8			/* y */
	srl	A1, V0, 3
	beqz	V1, .Lrow_obj
	 andi	V0, V0, 7
	mul	A0, A0, V1
	addu	A0, A0, A1			/* the tile */
.Lrow_at:
	lw	V1, X_DEPTH(S)
	lw	AT, X_SCREEN(S)
	mul	A0, A0, V1
	sll	V0, V0, 1
	addu	AT, AT, V0
	lw	A1, X_RAM_MASK(S)
	sll	A0, A0, 3
	addu	A0, A0, AT
	and	A0, A0, A1
	lw	AT, X_RAM(S)
	subu	V1, E, T
	bgtz	V1, .Lrow_early
	 addu	A0, A0, AT
	slt	AT, T, RAM_AT
	movn	T, RAM_AT, AT
	move	RAM_AT, T
.Lrow_it:
	lbu	V0, FX_DRAWN(S)
	lw	A1, X_DEPTH(S)
	lw	V1, X_BYTE(S)
	sb	$0, FX_DRAWN(S)
	li	AT, 255
	bne	V0, AT, .Lrow_part
	 mul	V1, V1, A1
	addu	RAM_AT, RAM_AT, V1
	lw	V0, FX_DOTS(S)
	sltiu	AT, A1, 4
	sw	$0, FX_DOTS(S)
	bnez	AT, 9f
	 sh	V0, 0(A0)
	srl	V0, V0, 16
	sltiu	AT, A1, 8
	bnez	AT, 9f
	 sh	V0, 16(A0)
	lw	V0, FX_DOTS + 4(S)
	sw	$0, FX_DOTS + 4(S)
	sh	V0, 32(A0)
	srl	V0, V0, 16
	sh	V0, 48(A0)
9:	jr	RA
	 nop
.Lrow_early:
	early	AT, V1
	subu	V1, T, AT
	slt	AT, V1, RAM_AT
	movz	RAM_AT, V1, AT
	subu	AT, RAM_AT, V1
	addu	T, T, AT
	b	.Lrow_it
	 addu	E, E, AT
.macro row_part at				/* the dots that were not drawn stay */
	lhu	AT, \at(A0)
	and	AT, AT, V0
	or	AT, AT, V1
	sh	AT, \at(A0)
.endm
.Lrow_part:
	sll	V1, V1, 1
	addu	RAM_AT, RAM_AT, V1
	sll	AT, V0, 8
	or	V0, V0, AT
	nor	V0, V0, $0
	lw	V1, FX_DOTS(S)
	sw	$0, FX_DOTS(S)
	row_part 0
	sltiu	AT, A1, 4
	bnez	AT, 9b
	 srl	V1, V1, 16
	row_part 16
	sltiu	AT, A1, 8
	bnez	AT, 9b
	 lw	V1, FX_DOTS + 4(S)
	sw	$0, FX_DOTS + 4(S)
	row_part 32
	srl	V1, V1, 16
	row_part 48
	jr	RA
	 nop
.Lrow_obj:					/* the tiles lie as for sprites */
	andi	V1, A1, 15
	sll	V1, V1, 4
	srl	A1, A1, 4
	sll	A1, A1, 9
	or	V1, V1, A1
	srl	A1, A0, 4
	sll	A1, A1, 8
	or	V1, V1, A1
	andi	A0, A0, 15
	b	.Lrow_at
	 or	A0, A0, V1
	done	fx_row
