@ SPDX-License-Identifier: MIT
@
@ smc.S: Frog2000 gate ROM for self-modifying code in gpSP (docs/design.md §7.2 G8).
@
@ Every frame (after polling for VBlank) it runs the tests below with the
@ frame number F in r11.  Each test copies a small routine from ROM into
@ IWRAM or EWRAM, calls it (so the dynarec translates it into its RAM
@ translation cache), rewrites it with a value derived from F and calls it
@ again.  A dynarec that does not notice the write keeps returning the old
@ value.  Results are drawn in mode 3, so the frame hash covers them:
@   rows 2-9    one 8x8 block per test: green = result as on a GBA, red =
@               not; a white block ends the list (test/romresult.py reads it)
@   row  12     F (raw)
@   rows 16+2i  test i: result, result>>1, expected, expected>>1 (raw words;
@               the >>1 copies make bits 15 and 31 visible)
@ "Expected" is what the GBA does.  The gate does not require green: it
@ requires the same pixels as the baseline core (bit-exactness), and the
@ blocks document where the baseline differs from hardware (e.g. stm onto
@ code, DMA onto code at VBlank).
@
@ Tests (index: what writes over translated code):
@   0  ARM, IWRAM, str (word)                 8  ARM, IWRAM, stmia
@   1  ARM, EWRAM, strh (immediate halfword)  9  ARM, IWRAM, 32 x (str + call)
@   2  Thumb, IWRAM, strh                    10  ARM, EWRAM, Thumb str (from ROM)
@   3  ARM, IWRAM, strb                      11  ARM, IWRAM, DMA3 32-bit at VBlank
@   4  ARM, IWRAM, DMA3 32-bit immediate                 (checked the next frame)
@   5  ARM, EWRAM, DMA3 16-bit immediate     12  Thumb, EWRAM, str over 2 insns
@   6  ARM, IWRAM, str into its own block    13  ARM, IWRAM, swp on data, then str
@      (4 instructions ahead: beyond the     14  ARM, EWRAM, str via the
@      prefetch, so the GBA runs the new         0x02040000 mirror
@      instruction)                          15  ARM, IWRAM, str via the
@   7  ARM, IWRAM, str to addr+2 (a GBA          0x03008000 mirror
@      stores to the aligned word)

	.syntax unified

#ifndef TESTS
#define TESTS 0xFFFF			/* bit n: run test n (bisecting aid) */
#endif

	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	DMA3SAD,  0x040000D4
	.equ	VRAM,     0x06000000
	.equ	ROW,      480			@ bytes per mode-3 row
	.equ	DMA_ON,   0x8000
	.equ	DMA_32,   0x0400
	.equ	DMA_VBL,  0x1000

	.equ	IW,       0x03000000		@ IWRAM test routines, 256 B apart
	.equ	EW,       0x02000000		@ EWRAM test routines
	.equ	SCR,      0x02010000		@ EWRAM scratch (never code)
	.equ	MOV_R0,   0xE3A00000		@ mov r0, #imm8
	.equ	NTESTS,   16

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2000 SMC  "			@ title, 12
	.ascii	"FSMC"				@ game code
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
	@ test 11's routine must exist before the first VBlank DMA check
	ldr	r0, =IW + 0xB00
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	ldr	r0, =IW + 0xB00
	mov	r1, #0x40
	bl	set_imm_arm
frame:
	bl	wait_vblank
	.irp	n, 11, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 13, 14, 15
	.if	(TESTS >> \n) & 1
	.if	\n == 11
	bl	t11_check			@ the DMA armed last frame ran at VBlank
	.else
	bl	t\n
	.endif
	.endif
	.endr
	.if	(TESTS >> 11) & 1
	bl	t11_arm
	.endif
	@ end marker (white block) and the frame number
	mov	r0, #NTESTS
	ldr	r1, =0x7FFF7FFF
	bl	block
	ldr	r0, =VRAM + 12 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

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

@ set_imm_arm: r0 = routine, r1 = imm8: writes "mov r0, #imm8" at r0 (str)
set_imm_arm:
	and	r1, r1, #0xFF
	orr	r1, r1, #MOV_R0 & 0xFF000000
	orr	r1, r1, #MOV_R0 & 0x00FF0000
	str	r1, [r0]
	bx	lr

@ mov_imm: r0 = imm8 -> r0 = "mov r0, #imm8"
mov_imm:
	and	r0, r0, #0xFF
	orr	r0, r0, #MOV_R0 & 0xFF000000
	orr	r0, r0, #MOV_R0 & 0x00FF0000
	bx	lr

@ call: r12 = routine (bit 0 set for Thumb); returns its r0
call:
	bx	r12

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

@ ---- ARM routines, copied to RAM --------------------------------------

	.balign	4
tpl_ret:					@ returns an 8-bit constant
	mov	r0, #0
	bx	lr
tpl_self:					@ test 6: r1 = insn, r2 = &slot
	str	r1, [r2]
	mov	r0, r0
	mov	r0, r0
	mov	r0, r0
tpl_self_slot:
	mov	r0, #0
	bx	lr

	.thumb
	.balign	4
tpl_thumb_ret:
	movs	r0, #0
	bx	lr
	.thumb_func
thumb_store:					@ test 10: str r1, [r2] in Thumb
	str	r1, [r2]
	bx	lr
	.arm
	.balign	4

@ ---- tests (r11 = frame number; each preserves r4-r11) -----------------

@ common shape: copy tpl_ret to r4, call, patch with r5 by method, call
t0:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x000
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	and	r5, r11, #0xFF
	mov	r0, r4
	mov	r1, r5
	bl	set_imm_arm			@ str word
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #0
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t1:	push	{r4-r11, lr}
	ldr	r4, =EW + 0x100
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0x11
	and	r5, r5, #0xFF
	strh	r5, [r4]			@ low half of "mov r0, #imm8" is imm8
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #1
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t2:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x100
	mov	r0, r4
	ldr	r1, =tpl_thumb_ret
	mov	r2, #1
	bl	copy_words
	orr	r12, r4, #1
	bl	call
	add	r5, r11, #0x22
	and	r5, r5, #0xFF
	orr	r0, r5, #0x2000			@ movs r0, #imm8
	strh	r0, [r4]
	orr	r12, r4, #1
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #2
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t3:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x200
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	mov	r5, r11, lsl #1
	add	r5, r5, #0x33
	and	r5, r5, #0xFF
	strb	r5, [r4]
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #3
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ DMA3 immediate: new routine built in scratch, DMA'd over the translated one
t4:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x300
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0x44
	and	r5, r5, #0xFF
	ldr	r6, =SCR
	mov	r0, r6
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r0, r6
	mov	r1, r5
	bl	set_imm_arm
	ldr	r0, =DMA3SAD
	ldr	r1, =2 | ((DMA_ON | DMA_32) << 16)
	str	r6, [r0]
	str	r4, [r0, #4]
	str	r1, [r0, #8]
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #4
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t5:	push	{r4-r11, lr}
	ldr	r4, =EW + 0x200
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	mov	r5, r11, lsr #1
	add	r5, r5, #0x55
	and	r5, r5, #0xFF
	ldr	r6, =SCR + 0x20
	mov	r0, r6
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r0, r6
	mov	r1, r5
	bl	set_imm_arm
	ldr	r0, =DMA3SAD
	ldr	r1, =4 | (DMA_ON << 16)		@ 4 halfwords
	str	r6, [r0]
	str	r4, [r0, #4]
	str	r1, [r0, #8]
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #5
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t6:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x400
	mov	r0, r4
	ldr	r1, =tpl_self
	mov	r2, #6
	bl	copy_words
	ldr	r0, =0x66
	bl	mov_imm
	mov	r1, r0				@ first call writes the same value
	add	r2, r4, #tpl_self_slot - tpl_self
	mov	r12, r4
	bl	call
	add	r5, r11, #0x66
	and	r5, r5, #0x7F
	mov	r0, r5
	bl	mov_imm
	mov	r1, r0
	add	r2, r4, #tpl_self_slot - tpl_self
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #6
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t7:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x500
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0x77
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	str	r0, [r4, #2]			@ misaligned
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #7
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t8:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x600
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0x88
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	ldr	r1, =tpl_ret + 4
	ldr	r1, [r1]			@ bx lr
	stmia	r4, {r0, r1}
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #8
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ 32 rewrites + calls of one routine per frame; result = sum
t9:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x700
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r6, #0				@ sum
	mov	r7, r11				@ value
	mov	r8, #32
1:	mov	r0, r4
	mov	r1, r7
	bl	set_imm_arm
	mov	r12, r4
	bl	call
	add	r6, r6, r0
	add	r7, r7, #7
	subs	r8, r8, #1
	bne	1b
	mov	r5, #0				@ expected, without SMC
	mov	r7, r11
	mov	r8, #32
2:	and	r0, r7, #0xFF
	add	r5, r5, r0
	add	r7, r7, #7
	subs	r8, r8, #1
	bne	2b
	mov	r1, r6
	mov	r2, r5
	mov	r0, #9
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t10:	push	{r4-r11, lr}
	ldr	r4, =EW + 0x300
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0xAA
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	mov	r1, r0
	mov	r2, r4
	ldr	r12, =thumb_store
	orr	r12, r12, #1
	bl	call
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #10
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ test 11: at the end of frame F, DMA3 is armed to copy a routine returning
@ ((F & 0x3F) | 0x40) over IW+0xB00 at the next VBlank; the routine was
@ called just before, so the DMA lands on translated code.
t11_arm:
	push	{r4-r11, lr}
	ldr	r4, =IW + 0xB00
	mov	r12, r4
	bl	call
	ldr	r6, =SCR + 0x40
	mov	r0, r6
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	and	r1, r11, #0x3F
	orr	r1, r1, #0x40
	mov	r0, r6
	bl	set_imm_arm
	ldr	r0, =DMA3SAD
	ldr	r1, =2 | ((DMA_ON | DMA_32 | DMA_VBL) << 16)
	str	r6, [r0]
	str	r4, [r0, #4]
	str	r1, [r0, #8]
	pop	{r4-r11, lr}
	bx	lr

t11_check:
	push	{r4-r11, lr}
	ldr	r12, =IW + 0xB00
	bl	call
	mov	r1, r0
	sub	r2, r11, #1
	and	r2, r2, #0x3F
	orr	r2, r2, #0x40
	cmp	r11, #0
	moveq	r2, #0x40			@ frame 0: the initial routine
	mov	r0, #11
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t12:	push	{r4-r11, lr}
	ldr	r4, =EW + 0x400
	mov	r0, r4
	ldr	r1, =tpl_thumb_ret
	mov	r2, #1
	bl	copy_words
	orr	r12, r4, #1
	bl	call
	add	r5, r11, #0xCC
	and	r5, r5, #0xFF
	orr	r0, r5, #0x2000			@ movs r0, #imm8
	orr	r0, r0, #0x47000000		@ bx lr (0x4770) in the high half
	orr	r0, r0, #0x00700000
	str	r0, [r4]
	orr	r12, r4, #1
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #12
	bl	report
	pop	{r4-r11, lr}
	bx	lr

@ swp onto translated code resets the baseline DRC (gpSP multicore ends up
@ in the BIOS; its interpreter handles it), so swp is used on data here and
@ the routine is rewritten with str.  result = call | (old word & 0xFF) << 8
t13:	push	{r4-r11, lr}
	ldr	r4, =IW + 0x900
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0xDD
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	mov	r1, r0
	ldr	r2, =SCR + 0x80
	swp	r6, r1, [r2]			@ r6 = last frame's word (0 at first)
	str	r1, [r4]
	mov	r12, r4
	bl	call
	and	r6, r6, #0xFF
	orr	r1, r0, r6, lsl #8
	sub	r2, r5, #1			@ last frame's imm8
	and	r2, r2, #0xFF
	cmp	r11, #0
	moveq	r2, #0
	orr	r2, r5, r2, lsl #8
	mov	r0, #13
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t14:	push	{r4-r11, lr}
	ldr	r4, =EW + 0x500
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0xEE
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	add	r1, r4, #0x40000		@ mirror
	str	r0, [r1]
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #14
	bl	report
	pop	{r4-r11, lr}
	bx	lr

t15:	push	{r4-r11, lr}
	ldr	r4, =IW + 0xA00
	mov	r0, r4
	ldr	r1, =tpl_ret
	mov	r2, #2
	bl	copy_words
	mov	r12, r4
	bl	call
	add	r5, r11, #0x5A
	and	r5, r5, #0xFF
	mov	r0, r5
	bl	mov_imm
	add	r1, r4, #0x8000			@ mirror
	str	r0, [r1]
	mov	r12, r4
	bl	call
	mov	r1, r0
	mov	r2, r5
	mov	r0, #15
	bl	report
	pop	{r4-r11, lr}
	bx	lr

	.ltorg
