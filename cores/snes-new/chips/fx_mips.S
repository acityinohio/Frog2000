/* SPDX-License-Identifier: MIT
 *
 * chips/fx_mips.S: the loop of the fast Super FX for the console's processor: what one() in fx_fast.h does, for what is
 * there often.  The rest is done by one().  test/fx.sh compares both with the simple version.  Written from
 * fx_fast.h; no source of an emulator was read for it.
 */
#include "chips/fx_codes.h"
	.set	noreorder
	.set	noat
	.set	nomacro
	.set	mips32r2		/* only for ext and ins, which the console has */

/* what is in struct slice, but near, to and what PLOT needs */
#define PC $16
#define END $17
#define FX $18				/* fx_t, which begins with the registers R0 to R15 */
#define RES $19
#define CY $20
#define VA $21
#define VB $22
#define VR $23
#define ROM_AT $24
#define RAM_AT $25
#define SL $30			/* struct slice */
#define BIAS $2
#define BASE $5
#define M2 $6				/* twice m */
#define MEM $3
#define MEM_MASK $7
#define SIGN $15			/* the bits of res that say S */

#define T0 $8
#define T1 $9
#define T2 $10
#define T3 $11
#define T4 $12
#define T5 $13
#define T6 $14
#define TO $4
#define AT $1

#define U 8				/* bytes of a ready_t; a cycle */
#define D 4				/* places in it */
#define A 5
#define B 6
#define STEP 7
#define KIND 5
#define V 6

#define X(name) .set DO_##name, n; .set n, n + 1;
	.set	n, 0
	CODES(X)
#undef X

/* ---------------------------------------------------------------- pieces */

.macro until when			/* WAIT; PC is behind the instruction */
	subu	T3, PC, \when
	slt	AT, T3, END
	movn	END, T3, AT
.endm
.macro behind				/* PC is behind the instruction */
	lbu	T3, STEP(PC)
	addu	PC, PC, T3
.endm
.macro next				/* and in the delay slot what is left to do */
	lw	AT, 0(PC)
	jr	AT
.endm
.macro one_value to, load=lhu, more=0	/* the register a; T2: where the result goes */
	lbu	\to, A(PC)
	lbu	T2, D(PC)
	lbu	T3, STEP(PC)
	addu	\to, \to, FX
	\load	\to, \more(\to)
	addu	T2, T2, FX
	addu	PC, PC, T3
.endm
.macro two_values p, q, load=lhu
	lbu	\p, A(PC)
	lbu	\q, B(PC)
	lbu	T2, D(PC)
	lbu	T3, STEP(PC)
	addu	\p, \p, FX
	addu	\q, \q, FX
	\load	\p, 0(\p)
	\load	\q, 0(\q)
	addu	T2, T2, FX
	addu	PC, PC, T3
.endm
.macro a_number p, q, load=lhu		/* q: 0 to 15 */
	lbu	\p, A(PC)
	lbu	\q, B(PC)
	lbu	T2, D(PC)
	lbu	T3, STEP(PC)
	addu	\p, \p, FX
	\load	\p, 0(\p)
	srl	\q, \q, 1
	addu	T2, T2, FX
	addu	PC, PC, T3
.endm
.macro result				/* RES is it */
	next
	 sh	RES, 0(T2)
.endm
.macro sum second, not, carry, where=result
	\second	VA, VB
	lw	AT, 0(PC)
.if \not
	xori	VB, VB, 0xffff
.endif
	addu	VR, VA, VB
.ifc \carry, 1
	addiu	VR, VR, 1
.endif
.ifc \carry, c
	addu	VR, VR, CY
.endif
	srl	CY, VR, 16
.ifc \where, result
	move	RES, VR
	jr	AT
	 sh	VR, 0(T2)
.else
	jr	AT
	 move	RES, VR
.endif
.endm
.macro act what, second=two_values, not=0
	\second	T0, T1
.if \not
	xori	T1, T1, 0xffff
.endif
	\what	RES, T0, T1
	result
.endm
.macro taken_if branch, value		/* a jump of 2 bytes */
	\branch	\value, .Ltaken
	 lh	T0, V(PC)
	lw	AT, 2 * U(PC)
	jr	AT
	 addiu	PC, PC, 2 * U
.endm

	.section .text.fx_mips, "ax", @progbits
	.align	4
	.globl	fx_mips
	.type	fx_mips, @function
	.ent	fx_mips
fx_mips:
	addiu	$29, $29, -64
	sw	$31, 60($29)
	sw	$30, 56($29)
	sw	$16, 24($29)
	sw	$17, 28($29)
	sw	$18, 32($29)
	sw	$19, 36($29)
	sw	$20, 40($29)
	sw	$21, 44($29)
	sw	$22, 48($29)
	sw	$23, 52($29)
	sw	$28, 16($29)
	move	SL, $4
	move	FX, $5
	sw	$6, 20($29)			/* one() */
	lui	SIGN, 2
	b	.Lload
	 ori	SIGN, SIGN, 0x8000

/* one($4) does it.  Not much is worth keeping in registers over that: x has it all */
.Lcall:	sw	PC, X_PC(SL)
	sw	BASE, X_BASE(SL)
	sw	END, X_END(SL)
	sw	BIAS, X_BIAS(SL)
	sw	RES, X_RES(SL)
	sw	CY, X_CY(SL)
	sw	VA, X_VA(SL)
	sw	VB, X_VB(SL)
	sw	VR, X_VR(SL)
	sw	RAM_AT, X_RAM_AT(SL)
	lw	$25, 20($29)
	nop
	jalr	$25
	 sw	ROM_AT, X_ROM_AT(SL)
	bnez	$2, .Lover
	 lw	$28, 16($29)
	lui	SIGN, 2
	ori	SIGN, SIGN, 0x8000
.Lload:	lw	PC, X_PC(SL)
	lw	M2, X_M(SL)
	lw	END, X_END(SL)
	lw	BASE, X_BASE(SL)
	lw	BIAS, X_BIAS(SL)
	lw	RES, X_RES(SL)
	lw	CY, X_CY(SL)
	lw	VA, X_VA(SL)
	lw	VB, X_VB(SL)
	lw	VR, X_VR(SL)
	lw	AT, 0(PC)
	lw	ROM_AT, X_ROM_AT(SL)
	lw	RAM_AT, X_RAM_AT(SL)
	lw	MEM, X_MEM(SL)
	sll	M2, M2, 1
	jr	AT
	 lw	MEM_MASK, X_MEM_MASK(SL)
.Lover:	lw	$31, 60($29)
	lw	$30, 56($29)
	lw	$16, 24($29)
	lw	$17, 28($29)
	lw	$18, 32($29)
	lw	$19, 36($29)
	lw	$20, 40($29)
	lw	$21, 44($29)
	lw	$22, 48($29)
	lw	$23, 52($29)
	jr	$31
	 addiu	$29, $29, 64

/* ---------------------------------------------------------------- from place to place */

.Ldo_loop:
	lhu	T0, 2 * 12(FX)
	lhu	TO, 2 * 13(FX)
	addiu	T1, PC, U
	addiu	T0, T0, -1
	beqz	T0, .Lloop_over
	 subu	AT, T1, END
	bgez	AT, .Lhere
	 lw	T3, X_NEAR(SL)
	lbu	T2, KIND(PC)
	beqz	T3, .Lhere
	 sltiu	AT, T2, 2
	beqz	AT, .Lhere
	 andi	T0, T0, 0xffff
	sh	T0, 2 * 12(FX)
	b	.Ljumps
	 move	RES, T0
.Lloop_over:
	lw	AT, U(PC)
	move	RES, $0
	sh	$0, 2 * 12(FX)
	jr	AT
	 addiu	PC, PC, U
.Ldo_bne:	andi	AT, RES, 0xffff
	taken_if bnez, AT
.Ldo_beq:	andi	AT, RES, 0xffff
	taken_if beqz, AT
.Ldo_bpl:	and	AT, RES, SIGN
	taken_if beqz, AT
.Ldo_bmi:	and	AT, RES, SIGN
	taken_if bnez, AT
.Ldo_bcc:	taken_if beqz, CY
.Ldo_bcs:	taken_if bnez, CY
.Ldo_bra:	lh	T0, V(PC)
.Ltaken:	addu	TO, BIAS, T0
	andi	TO, TO, 0xffff
	addiu	T1, PC, 2 * U
/* a jump to TO; T1: the ready_t for the byte behind it */
.Ljump:	subu	AT, T1, END			/* is the slice over before that byte? */
	bgez	AT, .Lhere
	 lw	T3, X_NEAR(SL)
	lbu	T2, KIND(PC)
	beqz	T3, .Lhere
	 sltiu	AT, T2, 2
	beqz	AT, .Lhere
.Ljumps:	 nop
	beqz	T2, .Lenter			/* NOP_BEHIND */
	 addiu	PC, T1, U
	lw	AT, 0(T1)			/* SIMPLE_BEHIND */
	lw	T3, 4(T1)
	addiu	PC, SL, X_LANDING
	subu	T2, PC, T1
	addu	END, END, T2
	sw	TO, X_TO(SL)
	sw	AT, 0(PC)
	jr	AT
	 sw	T3, 4(PC)
.Ldo_landed:
	lw	TO, X_TO(SL)
/* the code goes on at TO, in the cache or not */
.Lenter:	lhu	T0, FX_CBR(FX)
	ext	T1, TO, 4, 5
	sll	T1, T1, 2
	subu	T0, TO, T0
	andi	T0, T0, 0xfe00
	bnez	T0, .Lenter_c
	 addu	T1, T1, SL
	lw	T1, X_LINE(T1)
	andi	T0, TO, 15
	beqz	T1, .Lenter_c
	 sll	T2, T0, 3
	addu	T2, T2, T1
	lw	AT, 0(T2)
	subu	BIAS, TO, T0
	subu	T3, T2, PC
	addu	END, END, T3
	move	BASE, T1
	sw	SL, X_NEAR(SL)
	jr	AT
	 move	PC, T2
.Ldo_line_end:
	lw	T0, X_NEAR(SL)
	addiu	TO, BIAS, 16
	bnez	T0, .Lenter
	 andi	TO, TO, 0xffff
	b	.Lcall
	 li	$4, DO_line_end
.Ldo_crossed:
	lw	T0, X_NEAR(SL)
	subu	T1, PC, BASE
	srl	T1, T1, 3
	addu	TO, BIAS, T1
	bnez	T0, .Lenter
	 andi	TO, TO, 0xffff
	b	.Lcall
	 li	$4, DO_crossed
.Lenter_c:
	sw	TO, X_TO(SL)
	b	.Lcall
	 li	$4, DO_enter
.Lhere:	b	.Lcall				/* not for what is in x.landing */
	 li	$4, DO_here
.Ldo_landed_more:
	lw	TO, X_TO(SL)
	addiu	T0, SL, X_LANDING + U
	subu	T0, PC, T0
	srl	T0, T0, 3
	addu	TO, TO, T0
	b	.Lenter
	 andi	TO, TO, 0xffff
.macro compare_signs			/* AT: S is not V */
	xor	AT, VA, VR
	xor	T1, VB, VR
	and	AT, AT, T1
	ext	AT, AT, 15, 1
	and	T1, RES, SIGN
	sltu	T1, $0, T1
	xor	AT, AT, T1
.endm
.Ldo_bge:	compare_signs
	taken_if beqz, AT
.Ldo_blt:	compare_signs
	taken_if bnez, AT
.Ldo_bvc:	xor	AT, VA, VR
	xor	T1, VB, VR
	and	AT, AT, T1
	ext	AT, AT, 15, 1
	taken_if beqz, AT
.Ldo_bvs:	xor	AT, VA, VR
	xor	T1, VB, VR
	and	AT, AT, T1
	ext	AT, AT, 15, 1
	taken_if bnez, AT
.Ldo_jump:
	lhu	TO, V(PC)
	b	.Ljump
	 addiu	T1, PC, 3 * U
.Ldo_jmp:	lbu	T0, D(PC)
	addiu	T1, PC, U
	addu	T0, T0, FX
	b	.Ljump
	 lhu	TO, 0(T0)
.Ldo_jmp15:
	lbu	T0, D(PC)
	addiu	T1, PC, 2 * U
	addu	T0, T0, FX
	b	.Ljump
	 lhu	TO, 0(T0)

/* ---------------------------------------------------------------- numbers */

.Ldo_nop:	lw	AT, U(PC)
	jr	AT
	 addiu	PC, PC, U
.Ldo_inc:	lbu	T0, D(PC)
	lw	AT, U(PC)
	addu	T0, T0, FX
	lhu	RES, 0(T0)
	addiu	PC, PC, U
	addiu	RES, RES, 1
	jr	AT
	 sh	RES, 0(T0)
.Ldo_dec:	lbu	T0, D(PC)
	lw	AT, U(PC)
	addu	T0, T0, FX
	lhu	RES, 0(T0)
	addiu	PC, PC, U
	addiu	RES, RES, -1
	jr	AT
	 sh	RES, 0(T0)
.Ldo_imm:	lbu	T0, D(PC)
	lbu	T1, KIND(PC)
	lhu	T2, V(PC)
	addu	T0, T0, FX
	addu	PC, PC, T1
	next
	 sh	T2, 0(T0)
.Ldo_move:
	one_value T0
	next
	 sh	T0, 0(T2)
.Ldo_moves:
	one_value RES
	move	VA, $0
	move	VB, $0
	sll	VR, RES, 8
	result
.Ldo_add:	sum	two_values, 0, 0
.Ldo_sub:	sum	two_values, 1, 1
.Ldo_cmp:	sum	two_values, 1, 1, nowhere
.Ldo_addi:
	sum	a_number, 0, 0
.Ldo_subi:
	sum	a_number, 1, 1
.Ldo_adc:	sum	two_values, 0, c
.Ldo_sbc:	sum	two_values, 1, c
.Ldo_adci:
	sum	a_number, 0, c
.Ldo_and:	act	and
.Ldo_andi:
	act	and, a_number
.Ldo_bic:	act	and, two_values, 1
.Ldo_bici:
	act	and, a_number, 1
.Ldo_or:	act	or
.Ldo_ori:	act	or, a_number
.Ldo_xor:	act	xor
.Ldo_xori:
	act	xor, a_number
.Ldo_not:	one_value RES
	xori	RES, RES, 0xffff
	result
.Ldo_swap:
	lbu	T0, A(PC)
	lbu	T2, D(PC)
	addu	T0, T0, FX
	addu	T2, T2, FX
	lbu	RES, 1(T0)
	lbu	T0, 0(T0)
	behind
	ins	RES, T0, 8, 8
	result
.Ldo_sex:	one_value RES, lb
	andi	RES, RES, 0xffff
	result
.Ldo_lob:	one_value RES, lb
	andi	T0, RES, 255
	next
	 sh	T0, 0(T2)
.Ldo_hib:	one_value RES, lb, 1
	andi	T0, RES, 255
	next
	 sh	T0, 0(T2)
.Ldo_lsr:	one_value T0
	andi	CY, T0, 1
	srl	RES, T0, 1
	result
.Ldo_asr:	one_value T0, lh
	andi	CY, T0, 1
	sra	RES, T0, 1
	andi	RES, RES, 0xffff
	result
.Ldo_ror:	one_value T0
	srl	RES, T0, 1
	ins	RES, CY, 15, 1
	andi	CY, T0, 1
	result
.Ldo_rol:	one_value T0
	sll	RES, T0, 1
	or	RES, RES, CY
	srl	CY, RES, 16
	result
.macro times signed, second
	\second	T0, T1
	lbu	T3, FX_CFGR(FX)
.if \signed
	sll	T0, T0, 24
	sra	T0, T0, 24
	sll	T1, T1, 24
	sra	T1, T1, 24
.else
	andi	T0, T0, 255
	andi	T1, T1, 255
.endif
	mul	RES, T0, T1
	andi	T3, T3, 0x20			/* 32: the fast one; else it takes a cycle more */
	srl	T3, T3, 2
	addiu	T3, T3, -U
	addu	END, END, T3
	andi	RES, RES, 0xffff
	result
.endm
.Ldo_mult:
	times	1, two_values
.Ldo_multi:
	times	1, a_number
.Ldo_umult:
	times	0, two_values
.Ldo_umulti:
	times	0, a_number
.Ldo_lmult:
	one_value T0, lh
	lh	T1, 2 * 6(FX)
	mul	T1, T0, T1
	b	.Lfraction
	 sh	T1, 2 * 4(FX)
.Ldo_fmult:
	one_value T0, lh
	lh	T1, 2 * 6(FX)
	mul	T1, T0, T1
.Lfraction:
	lbu	T3, FX_CFGR(FX)
	ext	CY, T1, 15, 1
	andi	T3, T3, 0x20			/* 4 cycles less, if it is the fast one */
	addiu	T3, T3, -7 * U
	addu	END, END, T3
	srl	RES, T1, 16
	result

/* ---------------------------------------------------------------- RAM */

.Ldo_stw:	lbu	T0, B(PC)
	lbu	T1, A(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T2
/* the register at FX + T1 goes to address T0 */
.Lstore:	addu	T1, T1, FX
	lhu	T1, 0(T1)
	until	RAM_AT
	subu	RAM_AT, PC, END
	addu	RAM_AT, RAM_AT, M2
	sh	T0, FX_LAST(FX)
	and	T2, T0, MEM_MASK
	andi	AT, T0, 1
	bnez	AT, .Lstore_odd
	 addu	T2, T2, MEM
	next
	 sh	T1, 0(T2)
.Lstore_odd:
	srl	T0, T1, 8
	sb	T1, 0(T2)
	next
	 sb	T0, -1(T2)
.Ldo_sms:	lbu	T1, D(PC)
	lbu	T2, KIND(PC)
	lhu	T0, V(PC)
	b	.Lstore
	 addu	PC, PC, T2
.Ldo_sbk:	lbu	T1, A(PC)
	lbu	T2, STEP(PC)
	lhu	T0, FX_LAST(FX)
	b	.Lstore
	 addu	PC, PC, T2
.Ldo_stb:	lbu	T0, B(PC)
	lbu	T1, A(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T2
	addu	T1, T1, FX
	lbu	T1, 0(T1)
	until	RAM_AT
	subu	RAM_AT, PC, END
	srl	AT, M2, 1
	addu	RAM_AT, RAM_AT, AT
	sh	T0, FX_LAST(FX)
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	next
	 sb	T1, 0(T2)
.Ldo_lms:	lbu	T4, D(PC)
	lbu	T2, KIND(PC)
	lhu	T0, V(PC)
	addu	PC, PC, T2
	until	RAM_AT
	b	.Lload_word
	 addiu	END, END, -U
.Ldo_ldw:	lbu	T0, B(PC)
	lbu	T4, D(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T2
	until	RAM_AT
.Lload_word:
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	sh	T0, FX_LAST(FX)
	andi	AT, T0, 1
	addu	T4, T4, FX
	bnez	AT, .Lload_odd
	 subu	END, END, M2
	lhu	T1, 0(T2)
	next
	 sh	T1, 0(T4)
.Lload_odd:
	lbu	T0, -1(T2)
	lbu	T1, 0(T2)
	ins	T1, T0, 8, 8
	next
	 sh	T1, 0(T4)
.Ldo_ldb:	lbu	T0, B(PC)
	lbu	T4, D(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T2
	until	RAM_AT
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	sh	T0, FX_LAST(FX)
	srl	AT, M2, 1
	subu	END, END, AT
	lbu	T1, 0(T2)
	addu	T4, T4, FX
	addiu	END, END, -U
	next
	 sh	T1, 0(T4)

/* ---------------------------------------------------------------- ROM */

.Ldo_inc14:
	lhu	RES, 2 * 14(FX)
	addiu	PC, PC, U
	addiu	RES, RES, 1
	b	.Lask
	 andi	T0, RES, 0xffff
.Ldo_dec14:
	lhu	RES, 2 * 14(FX)
	addiu	PC, PC, U
	addiu	RES, RES, -1
	b	.Lask
	 andi	T0, RES, 0xffff
.Ldo_imm14:
	lbu	T1, KIND(PC)
	lhu	T0, V(PC)
	b	.Lask
	 addu	PC, PC, T1
.Ldo_move14:
	lbu	T0, A(PC)
	lbu	T1, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T1
.Lask:	sh	T0, 2 * 14(FX)			/* R14 is T0 */
	lw	T1, X_DATA_MASK(SL)
	lw	T2, X_DATA(SL)
	and	T0, T0, T1
	addu	T0, T0, T2
	lbu	T0, 0(T0)
	srl	T1, M2, 1
	subu	ROM_AT, PC, END
	lw	T2, X_NEAR(SL)
	addu	ROM_AT, ROM_AT, T1
	movn	T1, $0, T2			/* outside of the cache the next byte has to wait for it */
	subu	END, END, T1
	next
	 sb	T0, FX_BUFFER(FX)
.Ldo_getb:
	lbu	T2, D(PC)
	behind
	addu	T2, T2, FX
	until	ROM_AT
	lbu	T0, FX_BUFFER(FX)
	next
	 sh	T0, 0(T2)
.Ldo_getbs:
	lbu	T2, D(PC)
	behind
	addu	T2, T2, FX
	until	ROM_AT
	lb	T0, FX_BUFFER(FX)
	next
	 sh	T0, 0(T2)
.Ldo_getbh:
	one_value T0, lbu
	until	ROM_AT
	lbu	T1, FX_BUFFER(FX)
	ins	T0, T1, 8, 8
	next
	 sh	T0, 0(T2)
.Ldo_getbl:
	one_value T0
	until	ROM_AT
	lbu	T1, FX_BUFFER(FX)
	ins	T0, T1, 0, 8
	next
	 sh	T0, 0(T2)

/* ---------------------------------------------------------------- dots */

.Ldo_getc:
	lbu	T0, FX_POR(FX)
	andi	T0, T0, 4 | 8
	bnez	T0, .Lcall
	 li	$4, DO_getc
	behind
	until	ROM_AT
	lbu	T0, FX_BUFFER(FX)
	next
	 sb	T0, FX_COLR(FX)
.Ldo_color:
	lbu	T0, FX_POR(FX)
	lbu	T1, A(PC)
	andi	T0, T0, 4 | 8
	addu	T1, T1, FX
	bnez	T0, .Lcall
	 li	$4, DO_color
	lbu	T0, 0(T1)
	behind
	next
	 sb	T0, FX_COLR(FX)
.Ldo_plot:
	lbu	T0, 2 * 1(FX)
	lbu	T1, 2 * 2(FX)
	lbu	T2, FX_COLR(FX)
	lw	T4, X_DITHER(SL)
	lw	T5, X_SOLID(SL)
	xor	T3, T0, T1
	and	T3, T3, T4
	srl	T4, T2, 4
	movn	T2, T4, T3			/* the other colour */
	ori	T3, T2, 256
	and	T3, T3, T5
	beqz	T3, .Lplot_nothing
	 srl	T3, T0, 3
	lhu	T4, FX_WHERE(FX)
	ins	T3, T1, 8, 8
	beq	T3, T4, .Lplot_here
	 lbu	T5, FX_DRAWN(FX)
	bnez	T5, .Lplot_c
	 sh	T3, FX_WHERE(FX)
.Lplot_here:
	lw	T3, X_SPREAD(SL)
	andi	T4, T2, 15
	sll	T4, T4, 2
	addu	T4, T4, T3
	lw	T4, 0(T4)			/* its bits, for the dot on the right */
	lw	T1, FX_DOTS(FX)
	nor	T0, T0, $0
	andi	T0, T0, 7
	lui	AT, 0x0101
	ori	AT, AT, 0x0101
	sllv	AT, AT, T0
	sllv	T4, T4, T0
	lw	T6, X_DEEP(SL)
	nor	AT, AT, $0
	and	T1, T1, AT
	or	T1, T1, T4
	beqz	T6, .Lplot_drawn
	 sw	T1, FX_DOTS(FX)
	srl	T4, T2, 4
	sll	T4, T4, 2
	addu	T4, T4, T3
	lw	T4, 0(T4)
	lw	T1, FX_DOTS + 4(FX)
	sllv	T4, T4, T0
	and	T1, T1, AT
	or	T1, T1, T4
	sw	T1, FX_DOTS + 4(FX)
.Lplot_drawn:
	li	T1, 1
	sllv	T1, T1, T0
	or	T5, T5, T1
	lhu	T0, 2 * 1(FX)
	sb	T5, FX_DRAWN(FX)
	lbu	T3, STEP(PC)
	addiu	T0, T0, 1
	sh	T0, 2 * 1(FX)
	li	AT, 255
	beq	T5, AT, .Lplot_row
	 addu	PC, PC, T3
	next
	 nop
.Lplot_row:
	b	.Lcall
	 li	$4, DO_row
.Lplot_c:	sh	T4, FX_WHERE(FX)
	b	.Lcall
	 li	$4, DO_plot
.Lplot_nothing:
	lhu	T0, 2 * 1(FX)
	behind
	addiu	T0, T0, 1
	next
	 sh	T0, 2 * 1(FX)

/* ---------------------------------------------------------------- what one() does */

.macro rare name
.Ldo_\name:
	b	.Lcall
	 li	$4, DO_\name
.endm
	rare	slow
	rare	merge
	rare	div2
	rare	cmode
	rare	romb
	rare	ramb
	rare	then
	rare	then14
	rare	then15
	rare	link
	rare	cache
	rare	stop
	rare	branch
	rare	cross
	rare	enter
	rare	here
	rare	row
	.end	fx_mips
	.size	fx_mips, . - fx_mips

	.section .data.rel.ro.fx_places, "aw", @progbits
	.align	2
	.globl	fx_places
	.type	fx_places, @object
fx_places:
#define X(name) .word .Ldo_##name;
	CODES(X)
	.size	fx_places, . - fx_places
