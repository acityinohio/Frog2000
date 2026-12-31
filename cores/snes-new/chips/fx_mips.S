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
	.set	mips32r2		/* only for ext */

/* what is in struct slice, but "to" and what PLOT needs */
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
#define T7 $31
#define FILL $28			/* call saves both */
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

.macro until when			/* WAIT with FILL = 0; PC is behind the instruction */
	subu	T3, PC, \when
	slt	AT, T3, END
	movn	END, T3, AT
.endm
.macro early to				/* left() * MORE: how far the time is ahead, if FILL is not 0 */
	subu	\to, FILL, PC
	slt	AT, \to, $0
	movn	\to, $0, AT
	srl	AT, M2, 4
	addiu	AT, AT, -1
	mul	\to, \to, AT
.endm
.macro real_time			/* PC - END is SO_FAR, up to not_real */
	early	TO
	addu	END, END, TO
.endm
.macro not_real
	subu	END, END, TO
.endm
.macro wait_for when			/* WAIT */
	bnez	FILL, .Learly\@
	 subu	T3, PC, \when
.Lwait\@:
	slt	AT, T3, END
	movn	END, T3, AT
	.subsection 1
.Learly\@:
	early	TO
	b	.Lwait\@
	 subu	T3, T3, TO
	.previous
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
	sw	FILL, X_FILL(SL)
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
	lw	FILL, X_FILL(SL)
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

/* A jump to TO; T1: the ready_t for the byte behind it, which is done, too.  Where only one() can do it: else.
 * It goes on at .Lenter, at once or when it comes to do_landed */
.macro jump_to else
	subu	AT, T1, END			/* is the slice over before that byte? */
	bgez	AT, \else
	 lbu	T2, KIND(PC)
	bnez	FILL, .Lpaid\@
	 sltiu	AT, T2, 2
	beqz	AT, .Lboth\@
.Lon\@:	 nop
	beqz	T2, .Lenter			/* NOP_BEHIND */
	 addiu	PC, T1, U
	lw	AT, 0(T1)			/* SIMPLE_BEHIND */
	lw	T3, 4(T1)
.Lland\@:
	addiu	PC, SL, X_LANDING
	subu	T2, PC, T1
	addu	END, END, T2
	sw	TO, X_TO(SL)
	sw	AT, 0(PC)
	jr	AT
	 sw	T3, 4(PC)
.Lboth\@:					/* does x.both have it? */
	andi	AT, T2, 1			/* SIMPLE_AWAY, OTHER_BEHIND */
	beqz	AT, \else
	 subu	T3, T1, BASE
	srl	T3, T3, 3
	addu	T3, T3, BIAS
	xor	T4, T3, TO
	andi	T4, T4, 63
	sll	T4, T4, 4
	addu	T4, T4, SL
	sll	T3, T3, 16
	lw	AT, X_BOTH(T4)
	or	T3, T3, TO
	lw	T5, X_EPOCH(SL)
	bne	AT, T3, \else
	 lw	AT, X_BOTH + 4(T4)
	addiu	T5, T5, 1
	bne	T5, AT, \else
	 lw	AT, X_BOTH + 8(T4)
	b	.Lland\@
	 lw	T3, X_BOTH + 12(T4)
.Lpaid\@:					/* last_here(), if that byte is in the same 16 */
	subu	T3, T1, BASE
	beqz	AT, \else
	 srl	T3, T3, 3
	addu	T4, T3, BIAS
	addiu	T3, T4, 1
	andi	T3, T3, 0xffff
	beq	T3, TO, \else			/* it goes on as if there were no jump */
	 lhu	T5, FX_CBR(FX)
	subu	T3, FILL, T1
	addiu	T3, T3, -U			/* so many come after it */
	slt	AT, T3, $0
	movn	T3, $0, AT
	subu	T4, T4, T5
	andi	T4, T4, 0xfe00
	bnez	T4, .Lfar\@
	 move	FILL, $0
	b	.Lon\@
	 subu	END, END, T3			/* into the cache all the same */
.Lfar\@:
	srl	T4, M2, 4
	addiu	T4, T4, -1
	mul	T3, T3, T4
	b	.Lon\@
	 addu	END, END, T3
.endm
/* The struct made for the 16 bytes at address at: to is its e.  If they are not there: else */
.macro made_at at, to, else
	lw	T4, X_PROGRAM_MASK(SL)
	lw	AT, X_PROGRAM_FROM(SL)
	and	T4, \at, T4
	addu	T4, T4, AT
	srl	\to, T4, 4
	srl	AT, T4, 16
	xor	\to, \to, AT
	andi	\to, \to, 4095
	sll	AT, \to, 7
	sll	\to, \to, 8
	addu	\to, \to, AT
	lw	AT, X_MADE(SL)
	addu	\to, \to, AT
	lw	AT, 0(\to)
	bne	AT, T4, \else
	 addiu	\to, \to, 32
.endm

.Ldo_loop:
	lhu	T0, 2 * 12(FX)
	lhu	TO, 2 * 13(FX)
	addiu	T1, PC, U
	addiu	T0, T0, -1
	beqz	T0, .Lloop_over
	 andi	RES, T0, 0xffff
	sh	RES, 2 * 12(FX)
	jump_to	.Lloop_c
.Lloop_over:
	lw	AT, U(PC)
	sh	$0, 2 * 12(FX)
	jr	AT
	 addiu	PC, PC, U
.Lloop_c:
	addiu	RES, RES, 1
	b	.Lhere
	 sh	RES, 2 * 12(FX)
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
.Ljump:	jump_to	.Lhere
.Ldo_landed:
	lw	TO, X_TO(SL)
/* the code goes on at TO */
.Lenter:
	lhu	T0, FX_CBR(FX)
	ext	T1, TO, 4, 5
	sll	T1, T1, 2
	subu	T0, TO, T0
	andi	T0, T0, 0xfe00
	bnez	T0, .Lenter_far
	 addu	T1, T1, SL
	lw	T5, X_LINE(T1)
	andi	T0, TO, 15
	beqz	T5, .Lenter_new
	 move	FILL, $0
.Lgo_to:					/* T5: the ready_ts for the 16 bytes, T0: which of them */
	sll	T2, T0, 3
	addu	T2, T2, T5
	lw	AT, 0(T2)
	subu	BIAS, TO, T0
	subu	T3, T2, PC
	addu	END, END, T3
	move	BASE, T5
	jr	AT
	 move	PC, T2
.Lenter_new:
	bal	.Lfill
	 nop
	beqz	T5, .Lenter_c
	 nop
	beqz	FILL, .Lgo_to
	 nop
	b	.Lgo_to
	 addu	FILL, FILL, T5
.Ldo_line_end:
	addiu	TO, BIAS, 16
	b	.Lenter
	 andi	TO, TO, 0xffff
.Ldo_crossed:
	subu	T1, PC, BASE
	srl	T1, T1, 3
	sltu	AT, PC, FILL
	addu	TO, BIAS, T1
	beqz	AT, .Lenter
	 andi	TO, TO, 0xffff
	lhu	T3, FX_CBR(FX)			/* go_on() */
	andi	T0, TO, 15
	subu	T2, TO, T0
	subu	T3, TO, T3
	andi	T3, T3, 0xfe00
	bnez	T3, .Lcrossed_far
	 ext	T1, TO, 4, 5
	sll	T1, T1, 2
	addu	T1, T1, SL
	lw	T5, X_LINE(T1)
	bnez	T5, .Lcrossed_on
	 nop
	b	.Lcrossed_c
	 nop
.Lcrossed_far:
	made_at	T2, T5, .Lcrossed_c
.Lcrossed_on:
	b	.Lgo_to
	 addiu	FILL, T5, 16 * U
.Lcrossed_c:
	b	.Lcall
	 li	$4, DO_crossed
.Lenter_far:					/* outside of the cache: the rest of the 16 bytes is paid for */
	andi	T0, TO, 15
	subu	T3, PC, END
	slt	AT, T3, $0
	or	AT, AT, T0
	beqz	AT, .Lenter_c			/* the slice is over */
	 subu	T2, TO, T0
	made_at	T2, T5, .Lenter_c
	until	ROM_AT
	subu	ROM_AT, PC, END
	li	AT, 16
	subu	AT, AT, T0
	srl	T3, M2, 1
	addiu	T3, T3, -U
	mul	T3, T3, AT
	addiu	FILL, T5, 16 * U
	b	.Lgo_to
	 subu	END, END, T3
.Lfill:						/* line_at(TO).  T0: TO & 15, T1: SL + 4 * line; T5: the ready_ts, 0: C has to do it, */
	lw	AT, X_STRANGE(SL)		/* and nothing has changed; FILL: 16 * U if they had to be loaded, else 0 */
	lw	T6, FX_LINES(FX)
	bnez	AT, .Lfill_c
	 subu	T2, TO, T0
	beqz	T6, .Lfill_c			/* the slice may be over here */
	 nop
	made_at	T2, T5, .Lfill_c
	ext	T3, TO, 4, 5
	li	BIAS, 1				/* it is free here */
	sllv	BIAS, BIAS, T3
	and	AT, T6, BIAS
	move	FILL, $0
	bnez	AT, .Lfilled
	 or	T6, T6, BIAS
	until	ROM_AT
	subu	ROM_AT, PC, END
	sll	T3, M2, 3			/* 16 bytes, but the cycles of those from TO on are not in it */
	subu	END, END, T3
	addiu	END, END, 16 * U
	sll	AT, T0, 3
	subu	END, END, AT
	lw	T3, X_PROGRAM_MASK(SL)
	lw	AT, X_PROGRAM(SL)
	and	T3, T2, T3
	addu	T3, T3, AT
	ext	T4, TO, 4, 5
	sll	T4, T4, 4
	addu	T4, T4, FX
	lw	AT, 0(T3)
	lw	BIAS, 4(T3)
	sw	T6, FX_LINES(FX)
	sw	AT, FX_CACHE(T4)
	sw	BIAS, FX_CACHE + 4(T4)
	lw	AT, 8(T3)
	lw	BIAS, 12(T3)
	li	FILL, 16 * U
	sw	AT, FX_CACHE + 8(T4)
	sw	BIAS, FX_CACHE + 12(T4)
.Lfilled:
	lhu	AT, FX_CBR(FX)
	ext	T4, TO, 4, 5
	addiu	T4, T4, 1
	srlv	T4, T6, T4			/* is the next line there? */
	subu	T3, T2, AT
	andi	T3, T3, 0xffff			/* so far from the beginning */
	sltiu	AT, T3, 31 * 16
	and	T4, T4, AT			/* bit 0 */
	beqz	T4, .Lfilled_e
	 addiu	T2, T2, -16
	addiu	T5, T5, 17 * U			/* full */
.Lfilled_e:
	ext	T2, T2, 4, 5
	beqz	T3, .Lfill_over
	 sw	T5, X_LINE(T1)
	sll	T2, T2, 2
	addu	T2, T2, SL
	lw	T4, X_LINE(T2)
	beqz	T4, .Lfill_over			/* the one before is not known */
	 andi	AT, T4, 8
	bnez	AT, .Lfill_over			/* it is full */
	 addiu	T4, T4, 17 * U
	jr	$31
	 sw	T4, X_LINE(T2)
.Lfill_c:
	move	T5, $0
.Lfill_over:
	jr	$31
	 nop
.Ldo_cross:					/* the instruction ends in the next 16 bytes */
	lhu	T3, FX_CBR(FX)
	addiu	TO, BIAS, 16
	subu	T4, BIAS, T3
	subu	T2, TO, T3
	andi	T2, T2, 0xfe00
	bnez	T2, .Lcross_far
	 andi	TO, TO, 0xffff
	andi	T4, T4, 0xfe00
	bnez	T4, .Lcross_c			/* it runs into the cache */
	 ext	T1, TO, 4, 5
	sll	T1, T1, 2
	addu	T1, T1, SL
	lw	T5, X_LINE(T1)
	bnez	T5, .Lcross_ready
	 lbu	AT, D(PC)
	bnez	AT, .Lcross_c
	 move	T0, $0
	sw	PC, X_ASKER(SL)
	bal	.Lfill
	 addiu	PC, BASE, 16 * U
	lw	PC, X_ASKER(SL)
	addiu	BIAS, TO, -16
	beqz	T5, .Lcross_c
	 andi	BIAS, BIAS, 0xffff
	beqz	FILL, .Lcross_near
	 nop
	b	.Lcross_over
	 addiu	FILL, BASE, (17 + 32) * U
.Lcross_ready:
	beqz	FILL, .Lcross_over
	 nop
	bnez	AT, .Lcross_c
	 nop
.Lcross_near:
	move	FILL, $0
.Lcross_over:
	lw	AT, 17 * U(PC)
	addiu	END, END, 17 * U
	addiu	BASE, BASE, 17 * U
	jr	AT
	 addiu	PC, PC, 17 * U
.Lcross_far:					/* outside of the cache, or it runs out of it */
	lbu	T0, D(PC)
	addiu	T1, BASE, 16 * U
	subu	T2, T1, END			/* is the slice over? */
	bnez	T0, .Lcross_c
	 subu	T3, T1, ROM_AT			/* as until, but for the end of these 16 */
	bgez	T2, .Lcross_c
	 slt	AT, T3, END
	movn	END, T3, AT
	subu	ROM_AT, T1, END
	sll	T3, M2, 3
	subu	END, END, T3
	addiu	FILL, BASE, (17 + 32) * U
	b	.Lcross_over
	 addiu	END, END, 16 * U
.Lcross_c:
	b	.Lcall
	 li	$4, DO_cross
.Lenter_c:
	sw	TO, X_TO(SL)
	b	.Lcall
	 li	$4, DO_enter
.Lhere:	b	.Lcall				/* not for what is in x.landing */
	 li	$4, DO_here
.Ldo_link:
	lbu	T1, A(PC)
	subu	T0, PC, BASE
	srl	T0, T0, 3
	addu	T0, T0, T1
	addu	T0, T0, BIAS
	sh	T0, 2 * 11(FX)
	behind
	next
	 nop
.Ldo_landed_more:
	bnez	FILL, .Lcall
	 li	$4, DO_landed_more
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
.Ldo_div2:
	one_value T0, lh
	andi	CY, T0, 1
	sra	RES, T0, 1
	addiu	T0, T0, 1
	movz	RES, $0, T0			/* -1 becomes 0 */
	andi	RES, RES, 0xffff
	result
.Ldo_merge:
	lbu	T0, 2 * 7 + 1(FX)
	lbu	T1, 2 * 8 + 1(FX)
	lbu	T2, D(PC)
	behind
	or	T3, T0, T1			/* the flags ask for bits that are in one of them */
	sll	T0, T0, 8
	or	T1, T1, T0
	addu	T2, T2, FX
	sh	T1, 0(T2)
	andi	RES, T3, 0xf0
	sltiu	RES, RES, 1
	andi	AT, T3, 0x80
	sll	T0, AT, 10			/* 0x20000 */
	movn	RES, T0, AT
	andi	CY, T3, 0xe0
	sltu	CY, $0, CY
	move	VA, $0
	move	VB, $0
	andi	VR, T3, 0xc0
	sltu	VR, $0, VR
	next
	 sll	VR, VR, 15
.Ldo_swap:
	lbu	T0, A(PC)
	lbu	T2, D(PC)
	addu	T0, T0, FX
	addu	T2, T2, FX
	lbu	RES, 1(T0)
	lbu	T0, 0(T0)
	behind
	sll	T0, T0, 8
	or	RES, RES, T0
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
	sll	CY, CY, 15
	or	RES, RES, CY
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

.Ldo_clear:
	lhu	T0, 2 * 12(FX)
	subu	T2, PC, BASE
	sltiu	T0, T0, 3
	sltiu	T2, T2, 16 * U
	beqz	T2, .Ldo_stw			/* behind a jump */
	 or	T0, T0, FILL
	beqz	T0, .Lcall
	 li	$4, DO_clear
.Ldo_stw:	lbu	T0, B(PC)
	lbu	T1, A(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	addu	PC, PC, T2
/* the register at FX + T1 goes to address T0 */
.Lstore:	addu	T1, T1, FX
	bnez	FILL, .Lstore_early
	 lhu	T1, 0(T1)
	until	RAM_AT
	subu	RAM_AT, PC, END
.Lstore_it:
	addu	RAM_AT, RAM_AT, M2
	sh	T0, FX_LAST(FX)
	and	T2, T0, MEM_MASK
	andi	AT, T0, 1
	bnez	AT, .Lstore_odd
	 addu	T2, T2, MEM
	next
	 sh	T1, 0(T2)
.Lstore_early:
	real_time
	until	RAM_AT
	subu	RAM_AT, PC, END
	b	.Lstore_it
	 not_real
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
	bnez	FILL, .Lstb_early
	 lbu	T1, 0(T1)
	until	RAM_AT
	subu	RAM_AT, PC, END
.Lstb_it:
	srl	AT, M2, 1
	addu	RAM_AT, RAM_AT, AT
	sh	T0, FX_LAST(FX)
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	next
	 sb	T1, 0(T2)
.Lstb_early:
	real_time
	until	RAM_AT
	subu	RAM_AT, PC, END
	b	.Lstb_it
	 not_real
.macro load_time time			/* RAM_AT: when the RAM was asked last */
	until	RAM_AT
	subu	END, END, \time
	subu	RAM_AT, PC, END
.endm
.Ldo_lms:	lbu	T4, D(PC)
	lbu	T2, KIND(PC)
	lhu	T0, V(PC)
	bnez	FILL, .Llms_early
	 addu	PC, PC, T2
	load_time M2
	b	.Lload_word
	 addiu	END, END, -U
.Llms_early:
	real_time
	load_time M2
	not_real
	b	.Lload_word
	 addiu	END, END, -U
.Lldw_early:
	real_time
	load_time M2
	b	.Lload_word
	 not_real
.Ldo_ldw:	lbu	T0, B(PC)
	lbu	T4, D(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	bnez	FILL, .Lldw_early
	 addu	PC, PC, T2
	load_time M2
.Lload_word:
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	sh	T0, FX_LAST(FX)
	andi	AT, T0, 1
	bnez	AT, .Lload_odd
	 addu	T4, T4, FX
	lhu	T1, 0(T2)
	next
	 sh	T1, 0(T4)
.Lload_odd:
	lbu	T0, -1(T2)
	lbu	T1, 0(T2)
	sll	T0, T0, 8
	or	T1, T1, T0
	next
	 sh	T1, 0(T4)
.Ldo_ldb:	lbu	T0, B(PC)
	lbu	T4, D(PC)
	lbu	T2, STEP(PC)
	addu	T0, T0, FX
	lhu	T0, 0(T0)
	srl	T1, M2, 1
	bnez	FILL, .Lldb_early
	 addu	PC, PC, T2
	load_time T1
.Lldb_it:
	and	T2, T0, MEM_MASK
	addu	T2, T2, MEM
	sh	T0, FX_LAST(FX)
	lbu	T1, 0(T2)
	addu	T4, T4, FX
	addiu	END, END, -U
	next
	 sh	T1, 0(T4)
.Lldb_early:
	real_time
	load_time T1
	b	.Lldb_it
	 not_real

/* ---------------------------------------------------------------- ROM */

.macro real					/* AT: what it is apart from R14 and R15; T0: its place in the 16 bytes */
	andi	T1, BASE, 8			/* is BASE an e or a full?  17 * 8 is between them */
	sll	T2, T1, 4
	addu	T1, T1, T2
	subu	T1, BASE, T1
	subu	T0, PC, BASE
	srl	T0, T0, 3
	addu	T1, T1, T0
	lbu	T1, -28(T1)			/* real */
	lw	T2, X_PLACES(SL)
	sll	T1, T1, 2
	addu	T1, T1, T2
	lw	AT, 0(T1)
.endm
.Ldo_then:					/* something else that asks for R15 */
	real
	lbu	T1, STEP(PC)
	addu	T0, T0, BIAS
	srl	T1, T1, 3
	addu	T0, T0, T1
	jr	AT
	 sh	T0, 2 * 15(FX)
.Ldo_into14:					/* something else that writes R14 */
	bnez	FILL, .Lcall
	 li	$4, DO_into14
	real
	lw	T2, 4(PC)
	addiu	T3, SL, X_ASKED
	subu	T4, T3, PC
	addu	END, END, T4
	sw	PC, X_ASKER(SL)
	move	PC, T3
	jr	AT
	 sw	T2, 4(T3)
.Ldo_asked:					/* it is done, and pc so far behind x.asked as it was long */
	lw	T0, X_ASKER(SL)
	addiu	T1, SL, X_ASKED
	subu	T0, T0, T1
	addu	PC, PC, T0
	addu	END, END, T0
	b	.Lask
	 lhu	T0, 2 * 14(FX)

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
	bnez	FILL, .Lask_early
	 addu	ROM_AT, ROM_AT, T1
	next
	 sb	T0, FX_BUFFER(FX)
.Lask_early:
	early	TO
	subu	ROM_AT, ROM_AT, TO
	sltu	AT, PC, FILL
	movz	T1, $0, AT
	subu	END, END, T1			/* the next byte of the program has to wait for it */
	next
	 sb	T0, FX_BUFFER(FX)
.Ldo_romb:
	one_value T0, lbu
	wait_for ROM_AT
	lw	T1, X_BANKS(SL)
	sb	T0, FX_ROMBR(FX)
	andi	T0, T0, 0x7f
	sll	T0, T0, 3
	addu	T1, T1, T0
	lw	T0, 0(T1)
	lw	T1, 4(T1)
	sw	T0, X_DATA(SL)
	next
	 sw	T1, X_DATA_MASK(SL)
.Ldo_getb:
	lbu	T2, D(PC)
	behind
	addu	T2, T2, FX
	wait_for ROM_AT
	lbu	T0, FX_BUFFER(FX)
	next
	 sh	T0, 0(T2)
.Ldo_getbs:
	lbu	T2, D(PC)
	behind
	addu	T2, T2, FX
	wait_for ROM_AT
	lb	T0, FX_BUFFER(FX)
	next
	 sh	T0, 0(T2)
.Ldo_getbh:
	one_value T0, lbu
	wait_for ROM_AT
	lbu	T1, FX_BUFFER(FX)
	sll	T1, T1, 8
	or	T0, T0, T1
	next
	 sh	T0, 0(T2)
.Ldo_getbl:
	one_value T0
	wait_for ROM_AT
	lbu	T1, FX_BUFFER(FX)
	srl	T0, T0, 8
	sll	T0, T0, 8
	or	T0, T0, T1
	next
	 sh	T0, 0(T2)

/* ---------------------------------------------------------------- dots */

.Ldo_getc:
	lbu	T0, FX_POR(FX)
	andi	T0, T0, 4 | 8
	bnez	T0, .Lcall
	 li	$4, DO_getc
	behind
	wait_for ROM_AT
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
	sll	AT, T1, 8
	or	T3, T3, AT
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
	bal	.Lrow_out
	 nop
	next
	 nop
.Lplot_c:					/* another row: first the old one, and then all again */
	lbu	T3, STEP(PC)
	sh	T4, FX_WHERE(FX)
	move	T6, PC
	bal	.Lrow_out
	 addu	PC, PC, T3
	b	.Ldo_plot
	 move	PC, T6
/* row_out(); PC is behind the instruction.  T6 stays */
.Lrow_out:
	lhu	T0, FX_WHERE(FX)
	lw	T1, X_SHAPE(SL)
	andi	T2, T0, 31			/* x / 8 */
	srl	T0, T0, 8			/* y */
	srl	T3, T0, 3
	beqz	T1, .Lrow_obj
	 lw	T4, X_DEPTH(SL)
	mul	T2, T2, T1
	addu	T2, T2, T3			/* the tile */
.Lrow_at:
	mul	T2, T2, T4
	lw	T1, X_SCREEN(SL)
	andi	T0, T0, 7
	sll	T0, T0, 1
	sll	T2, T2, 3
	addu	T2, T2, T0
	lw	T3, X_RAM_MASK(SL)
	addu	T2, T2, T1
	lw	T1, X_RAM(SL)
	bnez	FILL, .Lrow_early
	 and	T2, T2, T3
	until	RAM_AT
	subu	RAM_AT, PC, END
.Lrow_it:
	lbu	T5, FX_DRAWN(FX)
	lw	T0, FX_DOTS(FX)
	addu	T2, T2, T1
	mul	T3, T4, M2
	sb	$0, FX_DRAWN(FX)
	sw	$0, FX_DOTS(FX)
	li	AT, 255
	bne	T5, AT, .Lrow_part
	 sltiu	T4, T4, 4
	srl	T3, T3, 1
	addu	RAM_AT, RAM_AT, T3
	sh	T0, 0(T2)
	bnez	T4, .Lrow_done
	 srl	T0, T0, 16
	lw	T1, X_DEEP(SL)
	beqz	T1, .Lrow_done
	 sh	T0, 16(T2)
	lw	T0, FX_DOTS + 4(FX)
	sw	$0, FX_DOTS + 4(FX)
	sh	T0, 32(T2)
	srl	T0, T0, 16
	jr	$31
	 sh	T0, 48(T2)
.Lrow_done:
	jr	$31
	 nop
.Lrow_early:
	real_time
	until	RAM_AT
	subu	RAM_AT, PC, END
	b	.Lrow_it
	 not_real
.macro row_part at				/* the dots that were not drawn stay */
	lhu	AT, \at(T2)
	and	AT, AT, T5
	or	AT, AT, T0
	sh	AT, \at(T2)
.endm
.Lrow_part:
	addu	RAM_AT, RAM_AT, T3
	sll	AT, T5, 8
	or	T5, T5, AT
	nor	T5, T5, $0
	row_part 0
	bnez	T4, .Lrow_done
	 srl	T0, T0, 16
	row_part 16
	lw	T1, X_DEEP(SL)
	beqz	T1, .Lrow_done
	 lw	T0, FX_DOTS + 4(FX)
	sw	$0, FX_DOTS + 4(FX)
	row_part 32
	srl	T0, T0, 16
	row_part 48
	jr	$31
	 nop
.Lrow_obj:					/* the tiles lie as for sprites */
	andi	T3, T3, 15
	sll	T3, T3, 4
	srl	T1, T0, 7
	sll	T1, T1, 9
	or	T3, T3, T1
	srl	T1, T2, 4
	sll	T1, T1, 8
	or	T3, T3, T1
	andi	T2, T2, 15
	b	.Lrow_at
	 or	T2, T2, T3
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
	rare	cmode
	rare	rpix
	rare	ramb
	rare	then14
	rare	then15
	rare	cache
	rare	stop
	rare	branch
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
