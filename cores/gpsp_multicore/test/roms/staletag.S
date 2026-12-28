@ SPDX-License-Identifier: MIT
@
@ staletag.S: gate ROM (test/hashes.sh), from the G8 verifier's probe
@ test/g8fverify/staletag.S (patches/0006-frog2000-smc-blocks.patch; G8 is
@ off by default, so on the default build this only checks base == G1-G6).
@ The defect it found, fixed in 0006 (mutant g8-revivebounds restores it):
@ frogos_revive checked the "cache full" room BEFORE it widened the code
@ bounds (iwram_code_min/max).  The base translation runs
@ update_pc_limits() for the block's first instruction before its first
@ overflow check, so the flush that follows clears the block's entry tag.
@ If the revived block lies outside the generation's code bounds (here: the
@ first IWRAM block of the generation), G8's flush leaves its entry tag
@ (a tag-table index) in place while ram_block_tag restarts at 0xFFFF.
@ The retry reuses the stale index; a later block X is then handed the same
@ index, and a lookup of the old block returns X's code.
@   gen 1: AE (EWRAM, 2048 adds, bx) and AI (IWRAM, 1952 adds, bx); SMC store
@   gen 2: B (EWRAM, 8000 adds, bx), AE again (revived), AI again (the
@          cache fills while AI is revived / translated)
@   then 40 small EWRAM routines Ck ("mov r0, #100+k; bx lr"), then D
@   (EWRAM: bl AI).  Base: D returns 1952.
@ Row 16: [r0 after AI in gen 2, r0 after D]; row 12: frame counter.
	.syntax unified
	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	AEREG,    0x02020000
	.equ	AIREG,    0x03004000
	.equ	BREG,     0x02010000
	.equ	CREG,     0x02030000
	.equ	DREG,     0x02038000
	.equ	ADDS,     0xE2900001
	.equ	BXLR,     0xE12FFF1E
	.equ	NC,       40

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0
	.ascii	"FROG2000 STALE"
	.ascii	"FSTT"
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
	@ Ck
	ldr	r0, =CREG
	mov	r2, #0
1:	ldr	r1, =0xE3A00064			@ mov r0, #100
	add	r1, r1, r2
	str	r1, [r0], #4
	ldr	r1, =BXLR
	str	r1, [r0], #12
	add	r2, r2, #1
	cmp	r2, #NC
	bne	1b
	@ D
	ldr	r0, =DREG
	ldr	r1, =0xE52DE004			@ push {lr}
	str	r1, [r0], #4
	ldr	r1, =0xE3A00000			@ mov r0, #0
	str	r1, [r0], #4
	ldr	r1, =0xEB3F2FFC			@ bl AIREG (from DREG+8)
	str	r1, [r0], #4
	ldr	r1, =0xE49DE004			@ pop {lr}
	str	r1, [r0], #4
	ldr	r1, =BXLR
	str	r1, [r0]

	@ empty the cache (6000 adds then a store: real flush)
	ldr	r0, =BREG
	ldr	r2, =6000
	bl	gen_adds
	ldr	r12, =BREG
	bl	call
	ldr	r0, =BREG
	ldr	r1, [r0]
	str	r1, [r0]
	@ generation 1
	ldr	r0, =AEREG
	ldr	r2, =2048
	bl	gen_adds
	ldr	r0, =AIREG
	ldr	r2, =1952
	bl	gen_adds
	ldr	r12, =AEREG
	bl	call
	ldr	r12, =AIREG
	bl	call
	ldr	r0, =AEREG			@ SMC flush (kept: ~142 KiB)
	ldr	r1, [r0]
	str	r1, [r0]
	@ generation 2
	ldr	r0, =BREG
	ldr	r2, =8000
	bl	gen_adds
	ldr	r12, =BREG
	bl	call
	ldr	r12, =AEREG
	bl	call
	ldr	r12, =AIREG
	bl	call
	mov	r8, r0
	@ Ck
	mov	r7, #0
	ldr	r12, =CREG
2:	bl	call
	add	r12, r12, #16
	add	r7, r7, #1
	cmp	r7, #NC
	bne	2b
	ldr	r12, =DREG
	bl	call
	mov	r9, r0
	ldr	r1, =VRAM + 16 * ROW
	str	r8, [r1]
	str	r9, [r1, #4]

	mov	r11, #0
frame:
	bl	wait_vblank
	ldr	r0, =VRAM + 12 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

@ call: r12 = routine (r0 = 0 on entry)
call:	push	{lr}
	mov	r0, #0
	mov	lr, pc
	bx	r12
	pop	{lr}
	bx	lr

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
