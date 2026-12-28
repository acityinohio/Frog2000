@ SPDX-License-Identifier: MIT
@
@ smcstress.S: Frog2000 gate ROM for G8 (SMC flushes as generations: RAM
@ blocks kept across SMC/I-O flushes and revived when their guest bytes are
@ unchanged; docs/design.md §7.2, patches/0006-frog2000-smc-blocks.patch).
@
@ Every frame (after polling for VBlank) it runs the tests below with the
@ frame number F in r11.  Each test copies ARM or Thumb routines from ROM to
@ IWRAM or EWRAM, calls them (translated into the RAM translation cache),
@ rewrites them in loops and calls them again, in the orders that separate
@ a revived block from a fresh translation: unchanged routines called after
@ a flush, stores into revived routines, stores into routines that are not
@ live after a flush (the base does not trap on those), direct-branch chains
@ whose target changed under an unchanged caller, overlapping blocks,
@ blocks across a 32 KiB EWRAM page, IWRAM mirrors with PC-relative code,
@ DMA (immediate, and at VBlank, which the base does not flush) onto code,
@ and churn (many versions per frame, so the RAM cache fills and is
@ reclaimed).  Results are drawn in mode 3, so the frame hash covers them
@ (layout as test/roms/smc.S, read by test/romresult.py):
@   rows 2-9    one 8x8 block per test: green = result as on a GBA, red =
@               not; a white block ends the list
@   row  12     F (raw)
@   rows 16+2i  test i: result, result>>1, expected, expected>>1 (raw)
@ A test's result folds every value it read with r = r * 33 + value; the
@ expected value folds what a GBA returns the same way.  The gate requires
@ the same pixels as the baseline core, not green.
@
@ Test 13 is a timing probe: stores that trap (the block lost its pending
@ cycles: smc_write never returns to it) and stores that do not, in an
@ order where only exact code tags give the base's pattern, then a count of
@ VCOUNT polls until line 200.  Any difference in which stores trap moves
@ the count.  Its block is always green; the count and the fold are drawn.
@
@ Tests (index: routines, what rewrites them):
@   0  IWRAM ARM x4: str; unchanged ones called after the flush, then a
@      store into a revived one
@   1  IWRAM chain A -bl-> B -bl-> C: C rewritten, A and B unchanged
@   2  IWRAM chain: B's return-point block rewritten
@   3  IWRAM 3 insns: flush, then str into the middle insn (no trap)
@   4  IWRAM 3 insns: DMA3 immediate over all three (I/O alert flush)
@   5  IWRAM 3 insns: DMA3 at VBlank onto the middle insn (no flush), read
@      before and after a flush the next frame
@   6  IWRAM overlapping blocks (entries +0 and +8): str into each part
@   7  IWRAM: strh of the high half (mov -> mvn), strb of byte 3, strb of
@      byte 0 after a flush; strh of the high half and strb of byte 2 of
@      insn 1 (add <-> sub) of a revived routine
@   8  EWRAM Thumb x2: strh
@   9  EWRAM routine across 0x02008000: str in the second page, live and
@      not live
@  10  IWRAM PC-relative routine called at 0x0300xxxx and its mirror
@      0x0300xxxx + 0x8000, rewritten through the mirror
@  11  IWRAM: 12 versions per frame (str + call)
@  12  IWRAM: 4 versions per frame (DMA3 immediate + call)
@  13  timing probe (above)
@  14  IWRAM: the block's last insn (a branch) retargeted while not live
@  15  EWRAM Thumb: the last unit (a branch) of a revived block retargeted
@      (live: must trap), then back
@  16  IWRAM: both direct exits (beq X, b Y) of an unchanged block whose
@      targets were rewritten: one revival re-points two exits before the
@      I-cache sync (the icoh step checks that both are cacheflushed)

	.syntax unified

	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	DMA3SAD,  0x040000D4
	.equ	VRAM,     0x06000000
	.equ	ROW,      480			@ bytes per mode-3 row
	.equ	DMA_ON,   0x8000
	.equ	DMA_32,   0x0400
	.equ	DMA_VBL,  0x1000

	.equ	IWS,      0x03001000		@ IWRAM routines
	.equ	R4R,      IWS + 0x000		@ t0: four routines 64 B apart
	.equ	CH1,      IWS + 0x200		@ t1: chain A, B = +0x40, C = +0x80
	.equ	CH2,      IWS + 0x300		@ t2: chain
	.equ	S3,       IWS + 0x400		@ t3
	.equ	D4,       IWS + 0x440		@ t4
	.equ	V5,       IWS + 0x480		@ t5
	.equ	O6,       IWS + 0x500		@ t6
	.equ	U7,       IWS + 0x540		@ t7
	.equ	M10,      IWS + 0x580		@ t10 (mirror: + 0x8000)
	.equ	Q11,      IWS + 0x600		@ t11
	.equ	Q12,      IWS + 0x640		@ t12
	.equ	P0,       IWS + 0x700		@ t13: three routines 64 B apart
	.equ	ZF,       IWS + 0x7C0		@ flush trigger (see trig_flush)
	.equ	L14,      IWS + 0x800		@ t14: L, La = +0x20, Lb = +0x40
	.equ	MX16,     IWS + 0x880		@ t16: M, X = +0x20, Y = +0x40
	.equ	T8,       0x02001000		@ t8: two Thumb routines, + 0x40
	.equ	TL15,     0x02001100		@ t15: L, La = +0x10, Lb = +0x20
	.equ	W9,       0x02007FF8		@ t9: 4 insns across 0x02008000
	.equ	SCR,      0x02010000		@ EWRAM scratch (never code)

	.equ	MOV_R0,   0xE3A00000		@ mov r0, #imm8
	.equ	ADD_R0,   0xE2800000		@ add r0, r0, #imm8
	.equ	ADDPC_R0, 0xE28F0000		@ add r0, pc, #imm8
	.equ	NTESTS,   17

	@ r7 = r7 * 33 + r0 (result fold)
	.macro	MIXA
	add	r7, r7, r7, lsl #5
	add	r7, r7, r0
	.endm
	@ r8 = r8 * 33 + \reg (expected fold)
	.macro	MIXE	reg
	add	r8, r8, r8, lsl #5
	add	r8, r8, \reg
	.endm
	@ eight cycles of padding before a store, so a store that traps loses
	@ them (the pending cycles of its block)
	.macro	PAD
	.rept	8
	mov	r0, r0
	.endr
	.endm
	@ \dst = (r11 + \k) & \mask
	.macro	FK	dst, k, mask
	add	\dst, r11, #\k
	and	\dst, \dst, #\mask
	.endm

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2000 SMCST"			@ title, 12
	.ascii	"FSMS"				@ game code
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
	mov	r11, #0
	ldr	r0, =ZF
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	ldr	r0, =V5				@ t5's routine exists before the
	ldr	r1, =tpl_add3			@ first VBlank DMA check
	mov	r2, #3
	bl	copy_words
frame:
	bl	wait_vblank
	bl	t5_check			@ the DMA armed last frame ran at VBlank
	bl	t13
	bl	t0
	bl	t1
	bl	t2
	bl	t3
	bl	t4
	bl	t6
	bl	t7
	bl	t8
	bl	t9
	bl	t10
	bl	t11
	bl	t12
	bl	t14
	bl	t15
	bl	t16
	bl	t5_arm
	mov	r0, #NTESTS			@ end marker (white block)
	ldr	r1, =0x7FFF7FFF
	bl	block
	ldr	r0, =VRAM + 12 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

	.ltorg

@ ---- helpers (ARM; clobber r0-r3, r12) ----------------------------------

wait_vblank:
	ldr	r0, =VCOUNT
1:	ldrh	r1, [r0]
	cmp	r1, #160
	beq	1b
2:	ldrh	r1, [r0]
	cmp	r1, #160
	bne	2b
	bx	lr

@ copy_words: r0 = dst, r1 = src, r2 = count (words)
copy_words:
1:	ldr	r3, [r1], #4
	str	r3, [r0], #4
	subs	r2, r2, #1
	bne	1b
	bx	lr

@ set_op: r0 = address, r1 = imm8, r2 = opcode with imm8 = 0: str there
set_op:
	and	r1, r1, #0xFF
	orr	r1, r1, r2
	str	r1, [r0]
	bx	lr

@ call: r12 = routine (bit 0 set for Thumb); returns its r0
call:
	bx	r12

@ trig_flush: a store onto live code with its own value (an SMC flush)
trig_flush:
	push	{lr}
	ldr	r12, =ZF
	bl	call
	ldr	r0, =ZF
	ldr	r1, =MOV_R0
	str	r1, [r0]
	pop	{lr}
	bx	lr

@ dma3: r0 = src, r1 = dst, r2 = control (count | flags << 16)
dma3:
	ldr	r3, =DMA3SAD
	str	r0, [r3]
	str	r1, [r3, #4]
	str	r2, [r3, #8]
	bx	lr

@ block: r0 = index, r1 = colour pair: 8x8 block at x = 8 * index, y = 2
block:
	ldr	r2, =VRAM + 2 * ROW
	add	r2, r2, r0, lsl #4
	mov	r3, #8
1:	str	r1, [r2]
	str	r1, [r2, #4]
	str	r1, [r2, #8]
	str	r1, [r2, #12]
	add	r2, r2, #ROW
	subs	r3, r3, #1
	bne	1b
	bx	lr

@ report: r0 = index, r1 = result, r2 = expected
report:
	push	{r4, r5, lr}
	ldr	r3, =VRAM + 16 * ROW
	mov	r4, #2 * ROW
	mla	r12, r0, r4, r3			@ row 16 + 2 * index
	str	r1, [r12]
	mov	r5, r1, lsr #1
	str	r5, [r12, #4]
	str	r2, [r12, #8]
	mov	r5, r2, lsr #1
	str	r5, [r12, #12]
	cmp	r1, r2
	ldreq	r1, =0x03E003E0			@ green
	ldrne	r1, =0x001F001F			@ red
	bl	block
	pop	{r4, r5, lr}
	bx	lr

@ ---- routines, copied to RAM ------------------------------------------

	.balign	4
tpl_ret:					@ returns an 8-bit constant
	mov	r0, #0
	bx	lr
tpl_add3:					@ 1 + an 8-bit constant
	mov	r0, #1
	add	r0, r0, #0
	bx	lr
tpl_ovl:					@ entry +0: 1 + a + b; +8: r0 + b
	mov	r0, #1
	add	r0, r0, #0
	add	r0, r0, #0
	bx	lr
tpl_pcrel:					@ PC + 8 + an 8-bit constant
	add	r0, pc, #0
	bx	lr
	.balign	64
tpl_chain:					@ A: C + 2 + 1
	push	{lr}
	bl	tpl_chain_b
	add	r0, r0, #1
	pop	{lr}
	bx	lr
	.balign	64
tpl_chain_b:					@ B (+0x40): C + 2
	push	{lr}
	bl	tpl_chain_c
	add	r0, r0, #2
	pop	{lr}
	bx	lr
	.balign	64
tpl_chain_c:					@ C (+0x80): an 8-bit constant
	mov	r0, #0
	bx	lr
	@ tpl_chain to here: 0x88 bytes = 34 words (chain_setup)
	.balign	32
tpl_br:						@ L: 0 + La's 5 or Lb's 9
	mov	r0, #0
	b	tpl_br_a
	.balign	32
tpl_br_a:
	add	r0, r0, #5
	bx	lr
	.balign	32
tpl_br_b:
	add	r0, r0, #9
	bx	lr
	@ tpl_br .. tpl_br_b + 8: 0x48 bytes = 18 words (t14)
	.balign	32
tpl_m2:						@ M: r0 == 0 ? X : Y
	cmp	r0, #0
	beq	tpl_m2_x
	b	tpl_m2_y
	.balign	32
tpl_m2_x:					@ X (+0x20): an 8-bit constant
	mov	r0, #0
	bx	lr
	.balign	32
tpl_m2_y:					@ Y (+0x40): an 8-bit constant
	mov	r0, #0
	bx	lr
	@ tpl_m2 .. tpl_m2_y + 8: 0x48 bytes = 18 words (t16)
	.thumb
	.balign	4
tpl_thumb_ret:
	movs	r0, #0
	bx	lr
	.balign	16
tpl_tbr:					@ L: 0 + La's 5 or Lb's 9
	movs	r0, #0
	b	tpl_tbr_a			@ imm11 5; Lb: 13 (^ 8)
	.balign	16
tpl_tbr_a:					@ La (+0x10)
	adds	r0, #5
	bx	lr
	.balign	16
tpl_tbr_b:					@ Lb (+0x20)
	adds	r0, #9
	bx	lr
	@ tpl_tbr .. tpl_tbr_b + 4: 0x24 bytes = 9 words (t15)
	.arm
	.balign	4

@ ---- tests (r11 = frame number; each preserves r4-r11) -----------------

@ t0: four routines; R1 rewritten (flush); all called again (R0, R2, R3
@ unchanged); then a store into R2, which must trap like a fresh block's.
t0:	push	{r4-r11, lr}
	ldr	r4, =R4R
	mov	r7, #0
	mov	r8, #0
	mov	r6, #0
1:	add	r0, r4, r6, lsl #6
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	add	r0, r4, r6, lsl #6
	add	r1, r11, r6
	ldr	r2, =MOV_R0
	bl	set_op
	add	r6, r6, #1
	cmp	r6, #4
	bne	1b
	mov	r6, #0
2:	add	r12, r4, r6, lsl #6
	bl	call
	MIXA
	add	r9, r11, r6
	and	r9, r9, #0xFF
	MIXE	r9
	add	r6, r6, #1
	cmp	r6, #4
	bne	2b
	add	r0, r4, #0x40			@ R1 = F + 0x80
	add	r1, r11, #0x80
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r6, #0
3:	add	r12, r4, r6, lsl #6
	bl	call
	MIXA
	add	r9, r11, r6
	cmp	r6, #1
	addeq	r9, r11, #0x80
	and	r9, r9, #0xFF
	MIXE	r9
	add	r6, r6, #1
	cmp	r6, #4
	bne	3b
	add	r0, r4, #0x80			@ R2 = F + 0x90 (R2 was revived)
	add	r1, r11, #0x90
	ldr	r2, =MOV_R0
	bl	set_op
	add	r12, r4, #0x80
	bl	call
	MIXA
	FK	r9, 0x90, 0xFF
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #0
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ chain: r4 = base, r5 = F-derived C value; copies and sets C, calls A
chain_setup:
	push	{lr}
	mov	r0, r4
	ldr	r1, =tpl_chain
	mov	r2, #34				@ tpl_chain .. tpl_chain_c + 8
	bl	copy_words
	add	r0, r4, #0x80
	mov	r1, r5
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r12, r4
	bl	call
	pop	{lr}
	bx	lr

@ t1: C rewritten; A and B unchanged and revived, B's exit re-pointed
t1:	push	{r4-r11, lr}
	ldr	r4, =CH1
	mov	r7, #0
	mov	r8, #0
	FK	r5, 5, 0xFF
	bl	chain_setup
	MIXA
	add	r9, r5, #3
	MIXE	r9
	add	r0, r4, #0x80			@ C = F + 0x55
	FK	r1, 0x55, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0x55, 0xFF
	add	r9, r9, #3
	MIXE	r9
	add	r0, r4, #0x80			@ again, C revived this time round
	FK	r1, 0x56, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	bl	trig_flush
	mov	r12, r4				@ A, B revived; C stale
	bl	call
	MIXA
	FK	r9, 0x56, 0xFF
	add	r9, r9, #3
	MIXE	r9
	mov	r12, r4				@ all live
	bl	call
	MIXA
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #1
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t2: B's return point (add r0, r0, #2) rewritten to add #k
t2:	push	{r4-r11, lr}
	ldr	r4, =CH2
	mov	r7, #0
	mov	r8, #0
	FK	r5, 7, 0xFF
	bl	chain_setup
	MIXA
	add	r9, r5, #3
	MIXE	r9
	add	r0, r4, #0x48
	FK	r6, 4, 0x3F
	mov	r1, r6
	ldr	r2, =ADD_R0
	bl	set_op
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r5, r6
	add	r9, r9, #1
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #2
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t3: S translated, flush, then its middle insn rewritten while not live
t3:	push	{r4-r11, lr}
	ldr	r4, =S3
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	add	r0, r4, #4
	FK	r1, 0, 0x7F
	ldr	r2, =ADD_R0
	bl	set_op
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0, 0x7F
	add	r9, r9, #1
	MIXE	r9
	bl	trig_flush
	add	r0, r4, #4
	FK	r1, 0x31, 0x7F
	ldr	r2, =ADD_R0
	bl	set_op
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0x31, 0x7F
	add	r9, r9, #1
	MIXE	r9
	ldr	r6, [r4, #8]			@ and the last insn: bx lr -> bx lr
	bl	trig_flush			@ (same bytes: S must be revived)
	str	r6, [r4, #8]
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #3
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t4: DMA3 immediate writes a new version of all three insns
t4:	push	{r4-r11, lr}
	ldr	r4, =D4
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	mov	r12, r4
	bl	call
	MIXA
	mov	r9, #1
	MIXE	r9
	ldr	r6, =SCR + 0x100
	mov	r0, r6
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	add	r0, r6, #4
	FK	r1, 0x13, 0x7F
	ldr	r2, =ADD_R0
	bl	set_op
	mov	r0, r6
	mov	r1, r4
	ldr	r2, =3 | ((DMA_ON | DMA_32) << 16)
	bl	dma3
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0x13, 0x7F
	add	r9, r9, #1
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #4
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t5: arm a VBlank DMA onto V's middle insn (frame F: add #(F & 0x3F))
t5_arm:
	push	{r4-r11, lr}
	ldr	r4, =V5
	mov	r12, r4				@ live when the DMA runs
	bl	call
	ldr	r6, =SCR + 0x140
	FK	r1, 0, 0x3F
	ldr	r2, =ADD_R0
	mov	r0, r6
	bl	set_op
	mov	r0, r6
	add	r1, r4, #4
	ldr	r2, =1 | ((DMA_ON | DMA_32 | DMA_VBL) << 16)
	bl	dma3
	pop	{r4-r11, lr}
	bx	lr

@ t5: V before a flush (the base runs the old code: the DMA did not flush)
@ and after one
t5_check:
	push	{r4-r11, lr}
	mov	r7, #0
	mov	r8, #0
	ldr	r12, =V5
	bl	call
	MIXA
	sub	r9, r11, #1
	and	r9, r9, #0x3F
	cmp	r11, #0
	moveq	r9, #0				@ frame 0: the initial routine
	add	r9, r9, #1
	MIXE	r9
	bl	trig_flush
	ldr	r12, =V5
	bl	call
	MIXA
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #5
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t6: blocks at O and O+8 (O's covers O+8's); O+4 then O+8 rewritten
@ (entry O+8 is called with r0 = 0x100)
t6:	push	{r4-r11, lr}
	ldr	r4, =O6
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_ovl
	mov	r2, #4
	bl	copy_words
	add	r0, r4, #4
	FK	r1, 0, 0x3F			@ a
	ldr	r2, =ADD_R0
	bl	set_op
	add	r0, r4, #8
	FK	r1, 9, 0x3F			@ b
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r5, 0, 0x3F			@ r5 = a, r6 = b
	FK	r6, 9, 0x3F
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r5, r6
	add	r9, r9, #1
	MIXE	r9
	mov	r0, #0x100
	add	r12, r4, #8
	bl	call
	MIXA
	add	r9, r6, #0x100
	MIXE	r9
	add	r0, r4, #4			@ a' : only O's block holds it
	FK	r1, 0x21, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r5, 0x21, 0x3F
	mov	r0, #0x100			@ O+8 revived
	add	r12, r4, #8
	bl	call
	MIXA
	add	r9, r6, #0x100
	MIXE	r9
	mov	r12, r4				@ O stale
	bl	call
	MIXA
	add	r9, r5, r6
	add	r9, r9, #1
	MIXE	r9
	add	r0, r4, #8			@ b' : both blocks hold it
	FK	r1, 0x2A, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r6, 0x2A, 0x3F
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r5, r6
	add	r9, r9, #1
	MIXE	r9
	mov	r0, #0x100
	add	r12, r4, #8
	bl	call
	MIXA
	add	r9, r6, #0x100
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #6
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t7: partial-width stores into revived ARM routines
t7:	push	{r4-r11, lr}
	ldr	r4, =U7
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r0, r4
	FK	r1, 0, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	FK	r5, 0, 0xFF			@ r5 = k
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r5
	bl	trig_flush
	mov	r12, r4				@ revived
	bl	call
	MIXA
	MIXE	r5
	ldr	r0, =0xE3E0			@ high half: mov -> mvn (must trap)
	strh	r0, [r4, #2]
	mov	r12, r4
	bl	call
	MIXA
	mvn	r9, r5
	MIXE	r9
	ldr	r0, =0xE3A0			@ back to mov (live: traps)
	strh	r0, [r4, #2]
	mov	r12, r4				@ stale (newest kept block: mvn)
	bl	call
	MIXA
	MIXE	r5
	bl	trig_flush
	mov	r12, r4				@ revived
	bl	call
	MIXA
	MIXE	r5
	mov	r0, #0xE3			@ byte 3, same value (traps)
	strb	r0, [r4, #3]
	add	r6, r5, #1			@ byte 0 while not live (no trap)
	strb	r6, [r4]
	and	r6, r6, #0xFF
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r6
	@ the same into insn 1 of a revived 3-insn routine (the entry word's
	@ high half is also tagged by the lookup tag; insn 1's is not)
	add	r4, r4, #0x20
	mov	r0, r4
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	add	r0, r4, #4
	FK	r1, 3, 0x7F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r5, 3, 0x7F			@ r5 = k
	mov	r12, r4
	bl	call				@ 1 + k
	MIXA
	add	r9, r5, #1
	MIXE	r9
	bl	trig_flush
	mov	r12, r4				@ revived
	bl	call
	MIXA
	MIXE	r9
	ldr	r0, =0xE240			@ insn 1 high half: add -> sub
	strh	r0, [r4, #6]			@ (must trap)
	mov	r12, r4
	bl	call				@ 1 - k
	MIXA
	rsb	r9, r5, #1
	MIXE	r9
	bl	trig_flush
	mov	r12, r4				@ revived (sub)
	bl	call
	MIXA
	MIXE	r9
	mov	r0, #0x80			@ insn 1 byte 2: sub -> add
	strb	r0, [r4, #6]			@ (must trap)
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r5, #1
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #7
	bl	report
	pop	{r4-r11, lr}
	bx	lr

	.ltorg

@ t8: two Thumb routines in EWRAM
t8:	push	{r4-r11, lr}
	ldr	r4, =T8
	add	r5, r4, #0x40
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_thumb_ret
	mov	r2, #1
	bl	copy_words
	mov	r0, r5
	ldr	r1, =tpl_thumb_ret
	mov	r2, #1
	bl	copy_words
	FK	r0, 0, 0xFF
	orr	r0, r0, #0x2000			@ movs r0, #imm8
	strh	r0, [r4]
	FK	r0, 3, 0xFF
	orr	r0, r0, #0x2000
	strh	r0, [r5]
	orr	r12, r4, #1
	bl	call
	MIXA
	FK	r9, 0, 0xFF
	MIXE	r9
	orr	r12, r5, #1
	bl	call
	MIXA
	FK	r9, 3, 0xFF
	MIXE	r9
	FK	r0, 0x40, 0xFF			@ T0 rewritten (flush)
	orr	r0, r0, #0x2000
	strh	r0, [r4]
	orr	r12, r5, #1			@ T1 revived
	bl	call
	MIXA
	FK	r9, 3, 0xFF
	MIXE	r9
	orr	r12, r4, #1			@ T0 stale
	bl	call
	MIXA
	FK	r9, 0x40, 0xFF
	MIXE	r9
	FK	r0, 0x41, 0xFF			@ store into revived T1 (traps)
	orr	r0, r0, #0x2000
	strh	r0, [r5]
	orr	r12, r5, #1
	bl	call
	MIXA
	FK	r9, 0x41, 0xFF
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #8
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t9: W = 1 + a + b at 0x02007FF8; b's insn is at 0x02008000
t9:	push	{r4-r11, lr}
	ldr	r4, =W9
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_ovl
	mov	r2, #4
	bl	copy_words
	add	r0, r4, #4
	FK	r1, 0, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	add	r0, r4, #8
	FK	r1, 1, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r5, 0, 0x3F
	FK	r6, 1, 0x3F
	add	r9, r5, r6
	add	r9, r9, #1
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r9
	bl	trig_flush
	mov	r12, r4				@ revived across the page
	bl	call
	MIXA
	MIXE	r9
	add	r0, r4, #8			@ second page, live: traps
	FK	r1, 0x22, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r6, 0x22, 0x3F
	add	r9, r5, r6
	add	r9, r9, #1
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r9
	bl	trig_flush
	add	r0, r4, #8			@ second page, not live
	FK	r1, 0x23, 0x3F
	ldr	r2, =ADD_R0
	bl	set_op
	FK	r6, 0x23, 0x3F
	add	r9, r5, r6
	add	r9, r9, #1
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #9
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t10: PC-relative routine at M and at its mirror M + 0x8000.  The base
@ keys code tags by address & 0x7FFF, so whichever was translated first
@ serves both until the next flush (a GBA returns each one's own PC).
t10:	push	{r4-r11, lr}
	ldr	r4, =M10
	add	r5, r4, #0x8000
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_pcrel
	mov	r2, #2
	bl	copy_words
	mov	r0, r4
	FK	r1, 0, 0xFF
	ldr	r2, =ADDPC_R0
	bl	set_op
	FK	r6, 0, 0xFF			@ r6 = k
	mov	r12, r5
	bl	call
	MIXA
	add	r9, r5, #8
	add	r9, r9, r6
	MIXE	r9
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r4, #8
	add	r9, r9, r6
	MIXE	r9
	bl	trig_flush
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r4, #8
	add	r9, r9, r6
	MIXE	r9
	mov	r0, r5				@ rewritten through the mirror
	FK	r1, 0x10, 0xFF
	ldr	r2, =ADDPC_R0
	bl	set_op
	FK	r6, 0x10, 0xFF
	mov	r12, r5
	bl	call
	MIXA
	add	r9, r5, #8
	add	r9, r9, r6
	MIXE	r9
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r4, #8
	add	r9, r9, r6
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #10
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t11: 12 versions per frame
t11:	push	{r4-r11, lr}
	ldr	r4, =Q11
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r5, #12
	mul	r5, r11, r5			@ r5 = 12 * F
	mov	r6, #0
1:	add	r9, r5, r6
	and	r9, r9, #0xFF
	mov	r0, r4
	mov	r1, r9
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r9
	add	r6, r6, #1
	cmp	r6, #12
	bne	1b
	mov	r1, r7
	mov	r2, r8
	mov	r0, #11
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t12: 4 versions per frame, each DMA'd over the routine
t12:	push	{r4-r11, lr}
	ldr	r4, =Q12
	ldr	r5, =SCR + 0x180
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	mov	r0, r5
	ldr	r1, =tpl_add3
	mov	r2, #3
	bl	copy_words
	mov	r6, #0
1:	add	r9, r11, r6
	and	r9, r9, #0x7F
	add	r0, r5, #4
	mov	r1, r9
	ldr	r2, =ADD_R0
	bl	set_op
	mov	r0, r5
	mov	r1, r4
	ldr	r2, =3 | ((DMA_ON | DMA_32) << 16)
	bl	dma3
	mov	r12, r4
	bl	call
	MIXA
	add	r9, r9, #1
	MIXE	r9
	add	r6, r6, #1
	cmp	r6, #4
	bne	1b
	mov	r1, r7
	mov	r2, r8
	mov	r0, #12
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t13: timing probe.  P0, P1, P2 (64 B apart); 24 rounds of: call all;
@ P0 = k (traps: flush); P1 = k + 1 (P1 is not live: no trap); P2 called
@ (revived); P2 word 0 stored with its own value (traps); P2 called
@ (revived); P2 high half stored with its own value (traps); P2 word 0
@ again (not live: no trap); P1, P0 called (both changed).  Then the
@ number of VCOUNT polls until line 200.
t13:	push	{r4-r11, lr}
	ldr	r4, =P0
	mov	r7, #0
	mov	r8, #0
	mov	r6, #0
1:	add	r0, r4, r6, lsl #6
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	add	r6, r6, #1
	cmp	r6, #3
	bne	1b
	mov	r6, #0
2:	mov	r12, r4
	bl	call
	add	r12, r4, #0x40
	bl	call
	add	r12, r4, #0x80
	bl	call
	add	r5, r11, r6			@ r5 = k
	and	r5, r5, #0xFF
	ldr	r2, =MOV_R0
	orr	r1, r5, r2
	PAD
	str	r1, [r4]			@ P0 = k
	add	r1, r5, #1
	and	r1, r1, #0xFF
	orr	r1, r1, r2
	PAD
	str	r1, [r4, #0x40]			@ P1 = k + 1
	add	r12, r4, #0x80
	bl	call
	ldr	r1, [r4, #0x80]
	PAD
	str	r1, [r4, #0x80]
	add	r12, r4, #0x80
	bl	call
	ldrh	r1, [r4, #0x82]
	PAD
	strh	r1, [r4, #0x82]
	ldr	r1, [r4, #0x80]
	PAD
	str	r1, [r4, #0x80]
	add	r12, r4, #0x40
	bl	call
	MIXA
	add	r9, r5, #1
	and	r9, r9, #0xFF
	MIXE	r9
	mov	r12, r4
	bl	call
	MIXA
	MIXE	r5
	add	r6, r6, #1
	cmp	r6, #24
	bne	2b
	ldr	r0, =VCOUNT
	mov	r5, #0
3:	ldrh	r1, [r0]
	add	r5, r5, #1
	cmp	r1, #200
	bne	3b
	ldr	r3, =VRAM + (16 + 2 * 13) * ROW + 16
	str	r7, [r3]			@ the fold, after the report words
	str	r8, [r3, #4]
	mov	r1, r5
	mov	r2, r5
	mov	r0, #13
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t14: L ends with "b La"; after a flush (L not live) it is retargeted to
@ Lb (b imm24 += 8) and back the next time round (a block's last insn
@ must be compared too)
t14:	push	{r4-r11, lr}
	ldr	r4, =L14
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_br
	mov	r2, #18
	bl	copy_words
	mov	r6, #0
1:	mov	r12, r4
	bl	call
	MIXA
	tst	r6, #1
	moveq	r9, #5
	movne	r9, #9
	MIXE	r9
	bl	trig_flush
	ldr	r0, [r4, #4]			@ b La <-> b Lb
	eor	r0, r0, #8
	str	r0, [r4, #4]
	add	r6, r6, #1
	cmp	r6, #4
	bne	1b
	mov	r1, r7
	mov	r2, r8
	mov	r0, #14
	bl	report
	pop	{r4-r11, lr}
	bx	lr

	.ltorg

@ t15: Thumb L (movs; b La) translated, flush, L revived; its last unit
@ retargeted to Lb while L is live (must trap: revival tags every unit),
@ L called; flush, L revived, retargeted back (traps), L called
t15:	push	{r4-r11, lr}
	ldr	r4, =TL15
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_tbr
	mov	r2, #9
	bl	copy_words
	mov	r9, #5
	orr	r12, r4, #1			@ translated
	bl	call
	MIXA
	MIXE	r9
	bl	trig_flush
	orr	r12, r4, #1			@ revived (L and La)
	bl	call
	MIXA
	MIXE	r9
	ldrh	r0, [r4, #2]			@ b La -> b Lb (live: traps)
	eor	r0, r0, #8
	strh	r0, [r4, #2]
	mov	r9, #9
	orr	r12, r4, #1
	bl	call
	MIXA
	MIXE	r9
	bl	trig_flush
	orr	r12, r4, #1			@ revived (L and Lb)
	bl	call
	MIXA
	MIXE	r9
	ldrh	r0, [r4, #2]			@ b Lb -> b La (live: traps)
	eor	r0, r0, #8
	strh	r0, [r4, #2]
	mov	r9, #5
	orr	r12, r4, #1
	bl	call
	MIXA
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #15
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ t16: M (cmp r0, #0; beq X; b Y) called both ways; X and Y rewritten (the
@ store into X traps, Y is then not live); M called with r0 = 1, then 0:
@ M is revived and both its exits re-pointed to the new X and Y in the
@ same lookup
t16:	push	{r4-r11, lr}
	ldr	r4, =MX16
	mov	r7, #0
	mov	r8, #0
	mov	r0, r4
	ldr	r1, =tpl_m2
	mov	r2, #18
	bl	copy_words
	add	r0, r4, #0x20
	FK	r1, 1, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	add	r0, r4, #0x40
	FK	r1, 2, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r0, #0
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 1, 0xFF
	MIXE	r9
	mov	r0, #1
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 2, 0xFF
	MIXE	r9
	add	r0, r4, #0x20			@ X (live: traps)
	FK	r1, 0x31, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	add	r0, r4, #0x40			@ Y (not live)
	FK	r1, 0x32, 0xFF
	ldr	r2, =MOV_R0
	bl	set_op
	mov	r0, #1				@ M revived: X, Y re-pointed
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0x32, 0xFF
	MIXE	r9
	mov	r0, #0
	mov	r12, r4
	bl	call
	MIXA
	FK	r9, 0x31, 0xFF
	MIXE	r9
	mov	r1, r7
	mov	r2, r8
	mov	r0, #16
	bl	report
	pop	{r4-r11, lr}
	bx	lr

	.ltorg
