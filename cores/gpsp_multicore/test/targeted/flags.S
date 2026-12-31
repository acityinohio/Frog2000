@ SPDX-License-Identifier: MIT
@
@ test/targeted/flags.S: are the flags right where gpSP made them with ext or ins?
@
@ The console's processor can give the instruction behind an ext or ins a wrong
@ value (tools/extins.py, issue 128).  gpSP takes the four flags of a new CPSR
@ apart with ext, and it made RRX with an ins.  The hc15xx model has the fault
@ (tools/qemu-hc15xx).  One block for each test (test/romresult.py: green = as
@ on a GBA), then a white one:
@    0-15  MSR CPSR_f with each value of N Z C V, read again by four
@          instructions that have a condition
@   16-19  as test 15, 2, 13 and 0, and MRS reads them
@   20-22  the same write changes the mode, too: all flags, only C, all but C
@   23-25  a return from an exception takes them from the SPSR: the same three
@   26     ADC behind MSR counts the carry
@   27     CMN r14 with an RRX, r14 written just before: a positive and a negative
@          number, so no overflow
@   28     ADDS r14 with an RRX, r14 loaded just before: the same, and the sum
@ All of them again and again, and a block that was red once stays red: on a
@ console a look at it after a minute has seen each test thousands of times.

	.syntax	unified
	.cpu	arm7tdmi

	.equ	REGS,     0x04000000
	.equ	VRAM,     0x06000000
	.equ	ROW,      480
	.equ	SYS,      0x1F
	.equ	IRQ,      0xD2			@ and no interrupts

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2K FLAGS"			@ title, 12
	.ascii	"FFLA"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

@ the four flags, by instructions with a condition: \to = N Z C V in bits 3 to 0
	.macro	seen to
	mov	\to, #0
	orrmi	\to, \to, #8
	orreq	\to, \to, #4
	orrcs	\to, \to, #2
	orrvs	\to, \to, #1
	.endm

main:
	ldr	r0, =REGS
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r0]
	msr	cpsr_fc, #SYS
	mov	r9, #0				@ one bit for each test that was wrong

again:
	mov	r8, #0				@ tests 0 to 15
1:	mov	r0, r8, lsl #28
	msr	cpsr_f, r0
	seen	r1
	mov	r0, r8
	mov	r2, r8
	bl	report
	add	r8, r8, #1
	cmp	r8, #16
	bne	1b

	.macro	mrs_reads index, flags
	mov	r0, #\flags << 28
	msr	cpsr_f, r0
	mrs	r1, cpsr
	and	r1, r1, #0xF0000000
	mov	r0, #\index
	mov	r2, #\flags << 28
	bl	report
	.endm
	mrs_reads 16, 15
	mrs_reads 17, 2
	mrs_reads 18, 13
	mrs_reads 19, 0

	.macro	with_mode index, flags
	mov	r0, #\flags << 28
	orr	r0, r0, #IRQ
	msr	cpsr_fc, r0
	seen	r1
	msr	cpsr_c, #SYS
	mov	r0, #\index
	mov	r2, #\flags
	bl	report
	.endm
	with_mode 20, 15
	with_mode 21, 2
	with_mode 22, 13

	.macro	back index, flags
	msr	cpsr_fc, #IRQ
	mov	r0, #\flags << 28
	orr	r0, r0, #SYS
	msr	spsr_fc, r0
	adr	lr, 1f
	movs	pc, lr
1:	seen	r1
	mov	r0, #\index
	mov	r2, #\flags
	bl	report
	.endm
	back	23, 15
	back	24, 2
	back	25, 13

	mov	r0, #0x20000000			@ test 26
	mov	r3, #40
	msr	cpsr_f, r0
	adc	r1, r3, #1
	mov	r0, #26
	mov	r2, #42
	bl	report

	mov	r5, #4				@ tests 27 and 28: 5 + 80000002h
	cmp	r5, r5				@ sets the carry
	mov	lr, #5
	cmn	lr, r5, rrx
	seen	r1
	mov	r0, #27
	mov	r2, #8
	bl	report
	ldr	r4, =0x03000000
	mov	r6, #5
	str	r6, [r4]
	cmp	r5, r5
	ldr	lr, [r4]
	adds	r6, lr, r5, rrx
	seen	r1
	ldr	r2, =0x80000007
	cmp	r6, r2
	movne	r1, #16
	mov	r0, #28
	mov	r2, #8
	bl	report

	mov	r0, #29
	ldr	r1, =0x7FFF7FFF
	bl	block
	b	again

@ report: r0 = index, r1 = result, r2 = expected
report:
	cmp	r1, r2
	mov	r1, #1
	orrne	r9, r9, r1, lsl r0
	tst	r9, r1, lsl r0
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
