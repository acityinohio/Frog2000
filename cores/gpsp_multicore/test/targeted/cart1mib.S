@ SPDX-License-Identifier: MIT
@
@ test/targeted/cart1mib.S: a 1 MiB cartridge is found again behind its end.
@
@ The NES Classics look for that, and it is the one size that gpSP goes on
@ repeating with patch 0011.  One block for each test (test/romresult.py:
@ green = the ROM's own game code, 0ACh), then a white block:
@   0  1 MiB on       1  31 MiB on       2  1 MiB on, through 0C000000h
@ The ROM ends in the last 32 KiB of its 1 MiB, which mkrom.py fills up.

	.syntax	unified
	.cpu	arm7tdmi

	.equ	REGS,     0x04000000
	.equ	VRAM,     0x06000000
	.equ	ROW,      480

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2K CART1"			@ title, 12
	.ascii	"FC1M"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

main:
	ldr	r0, =REGS
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r0]
	ldr	r4, =0x081000AC			@ test 0
	ldr	r1, [r4]
	mov	r0, #0
	ldr	r2, =0x4D314346
	bl	report
	ldr	r4, =0x09F000AC			@ test 1
	ldr	r1, [r4]
	mov	r0, #1
	ldr	r2, =0x4D314346
	bl	report
	ldr	r4, =0x0C1000AC			@ test 2
	ldr	r1, [r4]
	mov	r0, #2
	ldr	r2, =0x4D314346
	bl	report

	mov	r0, #3
	ldr	r1, =0x7FFF7FFF
	bl	block
1:	b	1b

@ report: r0 = index, r1 = result, r2 = expected
report:
	cmp	r1, r2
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

	.org	0xF8004
