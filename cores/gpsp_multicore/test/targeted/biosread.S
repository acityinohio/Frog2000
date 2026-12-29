@ SPDX-License-Identifier: MIT
@
@ test/targeted/biosread.S: what a read of the BIOS gives a program outside it.
@
@ The BIOS cannot be read from outside: a load gives the last word that the
@ BIOS fetched (GBATEK, "Reading from BIOS Memory").  Nine tests, one block
@ each (test/romresult.py: green = as on a GBA), then a white block:
@   0  after the start                          [0DCh+8] = E129F000
@   1  after a SWI (Div, which gpSP does itself) [188h+8] = E3A02004
@   2  in an interrupt handler                  [134h+8] = E25EF004
@   3  after an interrupt                       [13Ch+8] = E55EC002
@   4  after an interrupt whose handler makes a SWI (Super Mario Advance)
@   5  after a SWI that an interrupt interrupts (VBlankIntrWait)
@   6  as 3, a byte at 401h
@   7  as 3, a halfword at 402h
@   8  after a SWI that the BIOS does (Sqrt)

	.syntax	unified
	.cpu	arm7tdmi

	.equ	REGS,     0x04000000
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	VECTOR,   0x03007FFC
	.equ	SEEN,     0x03000000		@ interrupts so far
	.equ	INSIDE,   0x03000004		@ the read in the handler
	.equ	MODE,     0x03000008		@ 1: the handler makes a SWI

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2K BIOSR"			@ title, 12
	.ascii	"FBIO"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

main:
	mov	r10, #0x400
	ldr	r11, [r10]			@ test 0, before any interrupt
	ldr	r0, =REGS
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r0]
	ldr	r0, =VECTOR
	ldr	r1, =handler
	str	r1, [r0]
	mov	r1, #0
	ldr	r0, =MODE
	str	r1, [r0]
	ldr	r0, =REGS
	mov	r1, #8				@ DISPSTAT: interrupt at VBlank
	strh	r1, [r0, #4]
	add	r0, r0, #0x200
	mov	r1, #1
	strh	r1, [r0]			@ IE
	str	r1, [r0, #8]			@ IME

	mov	r0, #0
	mov	r1, r11
	ldr	r2, =0xE129F000
	bl	report

	mov	r0, #100			@ test 1
	mov	r1, #7
	swi	0x060000			@ Div
	ldr	r1, [r10]
	mov	r0, #1
	ldr	r2, =0xE3A02004
	bl	report

	bl	interrupt			@ tests 2, 3, 6, 7
	ldr	r4, [r10]
	ldrb	r5, [r10, #1]
	ldrh	r6, [r10, #2]
	ldr	r1, =INSIDE
	ldr	r1, [r1]
	mov	r0, #2
	ldr	r2, =0xE25EF004
	bl	report
	mov	r0, #3
	mov	r1, r4
	ldr	r2, =0xE55EC002
	bl	report

	ldr	r0, =MODE			@ test 4
	mov	r1, #1
	str	r1, [r0]
	bl	interrupt
	ldr	r1, [r10]
	mov	r0, #4
	ldr	r2, =0xE55EC002
	bl	report

	ldr	r0, =MODE			@ test 5
	mov	r1, #0
	str	r1, [r0]
	swi	0x050000			@ VBlankIntrWait
	ldr	r1, [r10]
	mov	r0, #5
	ldr	r2, =0xE3A02004
	bl	report

	mov	r0, #6
	mov	r1, r5
	mov	r2, #0xC0
	bl	report
	mov	r0, #7
	mov	r1, r6
	ldr	r2, =0xE55E
	bl	report

	mov	r0, #100
	swi	0x080000			@ Sqrt
	ldr	r1, [r10]
	mov	r0, #8
	ldr	r2, =0xE3A02004
	bl	report

	mov	r0, #9
	ldr	r1, =0x7FFF7FFF
	bl	block
1:	b	1b

@ interrupt: waits, without the BIOS, until one more interrupt has been handled
interrupt:
	ldr	r0, =SEEN
	ldr	r1, [r0]
1:	ldr	r2, [r0]
	cmp	r1, r2
	beq	1b
	bx	lr

@ handler: called by the BIOS; reads the BIOS, takes the interrupt
handler:
	mov	r2, #0x400
	ldr	r3, [r2]
	ldr	r1, =INSIDE
	str	r3, [r1]
	push	{r4, lr}
	ldr	r0, =MODE
	ldr	r0, [r0]
	cmp	r0, #0
	beq	1f
	mov	r0, #100
	swi	0x080000			@ Sqrt
1:	ldr	r0, =REGS + 0x200
	mov	r1, #1
	strh	r1, [r0, #2]			@ IF
	ldr	r0, =0x03007FF8			@ what VBlankIntrWait waits for
	ldrh	r2, [r0]
	orr	r2, r2, r1
	strh	r2, [r0]
	ldr	r0, =SEEN
	ldr	r1, [r0]
	add	r1, r1, #1
	str	r1, [r0]
	pop	{r4, lr}
	bx	lr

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
