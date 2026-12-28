@ SPDX-License-Identifier: MIT
@
@ smcfill.S: G8 verifier probe (patches/0006-frog2000-smc-blocks.patch).
@ Kept code (an SMC flush that does not drop the translated code) takes
@ RAM-cache room that the base core frees at every SMC flush.  This ROM
@ translates NA ARM instructions of EWRAM code (generation 1), triggers one
@ SMC flush with a same-value store, then translates NB other instructions
@ (generation 2).  The base fits generation 2 in its empty cache; with G8
@ the kept generation-1 code makes the cache overflow in the middle of
@ generation 2 (ram_flush_full), which clears the code tags of the blocks
@ already run.  A store into the first word of generation 2 then traps on
@ the base (the store's block loses its pending cycles) and not with G8.
@ A VCOUNT poll count after the store is drawn in mode 3 (row 2), so the
@ frame hash shows any difference.
@ Build: test/g8verify/build.sh [OUTDIR] (NA/NB: -DNA=... -DNB=...).

	.syntax unified
#ifndef NA
#define NA 12000
#endif
#ifndef NB
#define NB 14000
#endif
#ifndef PADN
#define PADN 200
#endif
	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	AREG,     0x02000000
	.equ	BREG,     0x02020000
	.equ	RREG,     0x03000000
	.equ	ADDS,     0xE2900001		@ adds r0, r0, #1
	.equ	BXLR,     0xE12FFF1E
	.equ	NOP,      0xE1A00000		@ mov r0, r0
	.equ	STR12,    0xE5821000		@ str r1, [r2]

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0
	.ascii	"FROG2000 SMCFL"
	.ascii	"FSMF"
	.ascii	"FR"
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0
	.byte	0
	.hword	0

main:
	ldr	r0, =DISPCNT
	ldr	r1, =0x0403
	strh	r1, [r0]
	@ generation 1: NA adds at AREG, run
	ldr	r0, =AREG
	ldr	r2, =NA
	bl	gen_adds
	ldr	r12, =AREG
	mov	r0, #0
	mov	lr, pc
	bx	r12
	ldr	r1, =VRAM + 4 * ROW
	str	r0, [r1]
	@ the store routine R (IWRAM): PADN nops, str r1, [r2], bx lr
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
	@ one SMC flush: a same-value store onto live code
	ldr	r0, =AREG
	ldr	r1, [r0]
	str	r1, [r0]
	@ generation 2: NB adds at BREG, run
	ldr	r0, =BREG
	ldr	r2, =NB
	bl	gen_adds
	ldr	r12, =BREG
	mov	r0, #0
	mov	lr, pc
	bx	r12
	ldr	r1, =VRAM + 6 * ROW
	str	r0, [r1]
	@ probe: from the start of VBlank, R stores BREG[0] onto itself, then
	@ count VCOUNT polls until line 200
	bl	wait_vblank
	ldr	r2, =BREG
	ldr	r1, [r2]
	ldr	r12, =RREG
	mov	lr, pc
	bx	r12
	ldr	r0, =VCOUNT
	mov	r4, #0
2:	ldrh	r1, [r0]
	add	r4, r4, #1
	cmp	r1, #200
	bne	2b
	ldr	r1, =VRAM + 2 * ROW
	str	r4, [r1]
	ldr	r4, =0x7FFF7FFF
	str	r4, [r1, #4]
	mov	r11, #0
frame:
	bl	wait_vblank
	ldr	r0, =VRAM + 12 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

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
