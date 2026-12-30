@ SPDX-License-Identifier: MIT
@
@ test/targeted/dsound.S: how loud the sound is (patch 0012).
@
@ Eight parts of 60 frames; test/soundlevel.py listens to them:
@   0  sampled sound: always 64, at 16384 samples a second
@   1  sampled sound: 64, 64, -64, -64 and so on, at 2048 samples a second
@   2  as 1, at half volume, left only
@   3  as 1, right only
@   4  square channel 1, a tone that fades in from volume 0
@   5  square channel 2, the same
@   6  noise channel, the same
@   7  nothing: the three channels start with volume 0, no fade and a length
@      of 1/256 second
@ Then a block for each of the three channels of part 7 (test/romresult.py:
@ green = its bit in SOUNDCNT_X is 0, the tone has ended) and a white one.

	.syntax	unified
	.cpu	arm7tdmi

	.equ	REGS,     0x04000000
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	BUF,      0x03000000

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2K DSOUN"			@ title, 12
	.ascii	"FDSO"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

main:
	ldr	r10, =REGS
	add	r11, r10, #0x100		@ the timers
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r10]
	mov	r1, #0x80
	strh	r1, [r10, #0x84]		@ SOUNDCNT_X: on

	ldr	r0, =0x40404040			@ part 0
	ldr	r1, =0x0B04			@ A 100%, left and right, timer 0, empty
	ldr	r2, =65536 - 1024
	bl	sampled
	ldr	r0, =0xC0C04040			@ part 1
	ldr	r1, =0x0B04
	ldr	r2, =65536 - 8192
	bl	sampled
	ldr	r0, =0xC0C04040			@ part 2
	ldr	r1, =0x0A00
	ldr	r2, =65536 - 8192
	bl	sampled
	ldr	r0, =0xC0C04040			@ part 3
	ldr	r1, =0x0904
	ldr	r2, =65536 - 8192
	bl	sampled

	mov	r1, #0
	strh	r1, [r10, #0xC6]		@ DMA 1 off
	strh	r1, [r11, #2]		@ timer 0 off
	ldr	r1, =0x0802			@ SOUNDCNT_H: A empty and off, tones 100%
	strh	r1, [r10, #0x82]
	ldr	r1, =0xBB77			@ SOUNDCNT_L: channels 1, 2, 4, full
	strh	r1, [r10, #0x80]

	mov	r1, #0				@ part 4
	strh	r1, [r10, #0x60]		@ no sweep
	ldr	r1, =0x0980			@ half duty, volume 0, up, step 1
	strh	r1, [r10, #0x62]
	ldr	r1, =0x8000 + 1750
	strh	r1, [r10, #0x64]
	bl	wait60
	mov	r1, #0
	strh	r1, [r10, #0x62]
	ldr	r1, =0x0980			@ part 5
	strh	r1, [r10, #0x68]
	ldr	r1, =0x8000 + 1750
	strh	r1, [r10, #0x6C]
	bl	wait60
	mov	r1, #0
	strh	r1, [r10, #0x68]
	ldr	r1, =0x0900			@ part 6
	strh	r1, [r10, #0x78]
	ldr	r1, =0x8022
	strh	r1, [r10, #0x7C]
	bl	wait60

	mov	r1, #0x80			@ part 7: off and on again
	mov	r2, #0
	strh	r2, [r10, #0x84]
	strh	r1, [r10, #0x84]
	ldr	r1, =0xBB77
	strh	r1, [r10, #0x80]
	mov	r1, #0xBF			@ volume 0, length 1/256 s
	strh	r1, [r10, #0x62]
	strh	r1, [r10, #0x68]
	mov	r1, #0x3F
	strh	r1, [r10, #0x78]
	ldr	r1, =0xC000 + 1750		@ start, with the length
	strh	r1, [r10, #0x64]
	strh	r1, [r10, #0x6C]
	ldr	r1, =0xC022
	strh	r1, [r10, #0x7C]
	bl	wait60

	ldrh	r5, [r10, #0x84]
	and	r1, r5, #1
	mov	r0, #0
	bl	report
	and	r1, r5, #2
	mov	r0, #1
	bl	report
	and	r1, r5, #8
	mov	r0, #2
	bl	report
	mov	r0, #3
	ldr	r1, =0x7FFF7FFF
	bl	block
1:	b	1b

@ sampled: r0 = four samples, again and again; r1 = SOUNDCNT_H; r2 = timer.
@ Then 60 frames.
sampled:
	mov	r3, #0
	strh	r3, [r10, #0xC6]
	strh	r3, [r11, #2]
	ldr	r3, =BUF
	str	r0, [r3]
	strh	r1, [r10, #0x82]
	str	r3, [r10, #0xBC]		@ DMA 1: from BUF, always the same word
	ldr	r3, =REGS + 0xA0
	str	r0, [r3]			@ FIFO A
	str	r0, [r3]
	str	r3, [r10, #0xC0]
	ldr	r3, =0xB740			@ on, FIFO, 32 bit, again; from, to fixed
	strh	r3, [r10, #0xC6]
	strh	r2, [r11]
	mov	r3, #0x80
	strh	r3, [r11, #2]
@ wait60: 60 frames, on the line counter
wait60:
	mov	r3, #60
1:	ldrh	r2, [r10, #6]
	cmp	r2, #160
	bne	1b
2:	ldrh	r2, [r10, #6]
	cmp	r2, #160
	beq	2b
	subs	r3, r3, #1
	bne	1b
	bx	lr

@ report: r0 = index, r1 = result, 0 expected
report:
	cmp	r1, #0
	ldreq	r1, =0x03E003E0			@ green
	ldrne	r1, =0x001F001F			@ red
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

	.ltorg
