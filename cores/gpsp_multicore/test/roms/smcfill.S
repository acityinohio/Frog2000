@ SPDX-License-Identifier: MIT
@
@ smcfill.S: Frog2000 gate ROM for G8 (patches/0006-frog2000-smc-blocks.patch):
@ the RAM translation cache's room per generation.
@
@ An SMC flush with G8 keeps the translated code (for revival).  That code
@ must not take room from the generation that follows: the base starts each
@ generation with an empty cache, and a "cache full" flush in the middle of
@ a generation clears the code tags of the blocks already run, which
@ changes which later stores trap (a trapping store loses its block's
@ pending cycles), so the guest timing.  Each phase below translates
@ straight-line EWRAM code (2048-instruction blocks of "adds r0, r0, #1",
@ about 35.5 bytes of MIPS each with G6; the cache holds about 11000),
@ triggers one SMC flush with a same-value store onto live code, runs a
@ second generation, then from the start of VBlank stores a word onto
@ itself through the IWRAM routine R and counts VCOUNT polls until line
@ 200.  The count shows whether that store trapped.
@   phase 1  A = 5200 insns, flush, B = 6000 new ones; R stores onto B's
@            first word (live: traps on the base)  (the G8 verifier's
@            probe, test/g8verify/smcfill.S)
@   phase 2  A = 5300, flush, B = 10600 (kept code just under G8's keep
@            limit, the second generation near the cache's size); as 1
@   phase 3  A = 4000, flush, A again (revived) then B = 8000: the cache
@            fills in the middle of B, as on the base (which translates A
@            again); R stores onto A's first word (its tag was cleared by
@            that flush: no trap).  Fails if a revived block is not counted
@            against the generation's room.
@   phase 4  A = 4000, flush, B = 8000, R run (storing to scratch RAM, so
@            it is live before the cache fills), then A again: the cache
@            fills while A is revived (the base: while it is translated
@            again); R stores onto B's first word (tag cleared: no trap).
@            Fails if a revival does not check the room.
@ Every phase first empties the cache: 6000 insns at B are run and stored
@ onto (with G8 an SMC flush with more than half the base cache's size of
@ code drops it).
@ Drawn in mode 3: row 16 + 2 * phase: the poll count and the sum of the
@ second generation (raw words); row 12: the frame number.  The gate
@ requires the same pixels as the baseline core.

	.syntax unified

	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	AREG,     0x02000000		@ first generation's code
	.equ	BREG,     0x02010000		@ second generation's code
	.equ	RREG,     0x03000000		@ the probe routine R
	.equ	SCRATCH,  0x0203F000		@ never code
	.equ	ADDS,     0xE2900001		@ adds r0, r0, #1
	.equ	BXLR,     0xE12FFF1E
	.equ	NOP,      0xE1A00000		@ mov r0, r0
	.equ	STR12,    0xE5821000		@ str r1, [r2]
	.equ	PADN,     200

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2000 SMCFL"			@ title, 12
	.ascii	"FSMF"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

main:
	ldr	r0, =DISPCNT
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r0]
	@ R: PADN nops, str r1, [r2], bx lr
	ldr	r0, =RREG
	ldr	r1, =NOP
	ldr	r2, =PADN
1:	str	r1, [r0], #4
	subs	r2, r2, #1
	bne	1b
	ldr	r1, =STR12
	str	r1, [r0], #4
	ldr	r1, =BXLR
	str	r1, [r0]

	@ phase 1
	ldr	r4, =5200
	ldr	r5, =6000
	mov	r6, #0				@ A is not run again
	ldr	r9, =BREG			@ probe target
	mov	r10, #0
	bl	phase
	@ phase 2
	ldr	r4, =5300
	ldr	r5, =10600
	mov	r6, #0
	ldr	r9, =BREG
	mov	r10, #1
	bl	phase
	@ phase 3
	ldr	r4, =4000
	ldr	r5, =8000
	mov	r6, #1				@ A again, before B
	ldr	r9, =AREG
	mov	r10, #2
	bl	phase
	@ phase 4
	ldr	r4, =4000
	ldr	r5, =8000
	mov	r6, #2				@ A again, after B
	ldr	r9, =BREG
	mov	r10, #3
	bl	phase

	mov	r11, #0
frame:
	bl	wait_vblank
	ldr	r0, =VRAM + 12 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

	.ltorg

@ phase: r4 = A's size, r5 = B's, r6 = 1 / 2 to run A again before / after
@ B, r9 = probe target, r10 = phase
phase:	push	{lr}
	ldr	r0, =BREG			@ empty the cache
	ldr	r2, =6000
	bl	gen_adds
	ldr	r12, =BREG
	mov	r0, #0
	mov	lr, pc
	bx	r12
	ldr	r0, =BREG
	ldr	r1, [r0]
	str	r1, [r0]
	ldr	r0, =AREG			@ generation 1
	mov	r2, r4
	bl	gen_adds
	ldr	r12, =AREG
	mov	r0, #0
	mov	lr, pc
	bx	r12
	ldr	r0, =AREG			@ one SMC flush (same value)
	ldr	r1, [r0]
	str	r1, [r0]
	cmp	r6, #1
	bne	1f
	ldr	r12, =AREG			@ A again (revived)
	mov	r0, #0
	mov	lr, pc
	bx	r12
1:	ldr	r0, =BREG			@ generation 2
	mov	r2, r5
	bl	gen_adds
	ldr	r12, =BREG
	mov	r0, #0
	mov	lr, pc
	bx	r12
	mov	r8, r0
	cmp	r6, #2
	bne	1f
	ldr	r2, =SCRATCH			@ R live before A's revival
	mov	r1, #0
	ldr	r12, =RREG
	mov	lr, pc
	bx	r12
	ldr	r12, =AREG			@ A again (revived)
	mov	r0, #0
	mov	lr, pc
	bx	r12
	add	r8, r8, r0
1:
	bl	wait_vblank			@ the probe
	mov	r2, r9
	ldr	r1, [r2]
	ldr	r12, =RREG
	mov	lr, pc
	bx	r12
	ldr	r0, =VCOUNT
	mov	r3, #0
2:	ldrh	r1, [r0]
	add	r3, r3, #1
	cmp	r1, #200
	bne	2b
	ldr	r1, =VRAM + 16 * ROW
	mov	r2, #2 * ROW
	mla	r1, r10, r2, r1
	str	r3, [r1]
	str	r8, [r1, #4]
	pop	{lr}
	bx	lr

@ gen_adds: r0 = dst, r2 = count: count adds, then bx lr
gen_adds:
	ldr	r1, =ADDS
1:	str	r1, [r0], #4
	subs	r2, r2, #1
	bne	1b
	ldr	r1, =BXLR
	str	r1, [r0]
	bx	lr

wait_vblank:
	ldr	r0, =VCOUNT
1:	ldrh	r1, [r0]
	cmp	r1, #160
	beq	1b
2:	ldrh	r1, [r0]
	cmp	r1, #160
	bne	2b
	bx	lr

	.ltorg
