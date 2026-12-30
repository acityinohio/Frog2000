@ SPDX-License-Identifier: MIT
@
@ test/targeted/cartend.S: what a read behind the end of the cartridge gives.
@
@ Nothing answers there and the bus still holds the address: every halfword is
@ its own address halved (GBATEK, "GBA Unpredictable Things").  This ROM is
@ 32 KiB, so its end is 08008000h.  One block for each test
@ (test/romresult.py: green = as on a GBA), then a white block.
@ Region 0D000000h is not here: gpSP answers there as an EEPROM would.
@   0  the first halfword behind the end
@   1  the next word
@   2  a byte
@   3  a halfword with its sign
@   4  a word that is not aligned (turned by a byte)
@   5  the fourth page
@   6  the last word of the 32 MiB
@   7  the same through 0A000000h
@   8  the same through 0C000000h
@   9  inside the ROM: its game code
@   10 the same through 0A000000h
@   11 the same through 0C000000h
@   12 two words with one LDM
@   13 two words with DMA 3: the second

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
	.ascii	"FROG2K CARTE"			@ title, 12
	.ascii	"FCEN"				@ game code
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
	ldr	r4, =0x08008000			@ test 0
	ldrh	r1, [r4]
	mov	r0, #0
	ldr	r2, =0x00004000
	bl	report
	ldr	r4, =0x08008004			@ test 1
	ldr	r1, [r4]
	mov	r0, #1
	ldr	r2, =0x40034002
	bl	report
	ldr	r4, =0x08012347			@ test 2
	ldrb	r1, [r4]
	mov	r0, #2
	ldr	r2, =0x00000091
	bl	report
	ldr	r4, =0x08012344			@ test 3
	ldrsh	r1, [r4]
	mov	r0, #3
	ldr	r2, =0xFFFF91A2
	bl	report
	ldr	r4, =0x08012345			@ test 4
	ldr	r1, [r4]
	mov	r0, #4
	ldr	r2, =0xA291A391
	bl	report
	ldr	r4, =0x08019000			@ test 5
	ldr	r1, [r4]
	mov	r0, #5
	ldr	r2, =0xC801C800
	bl	report
	ldr	r4, =0x09FFFFFC			@ test 6
	ldr	r1, [r4]
	mov	r0, #6
	ldr	r2, =0xFFFFFFFE
	bl	report
	ldr	r4, =0x0A012344			@ test 7
	ldr	r1, [r4]
	mov	r0, #7
	ldr	r2, =0x91A391A2
	bl	report
	ldr	r4, =0x0C012344			@ test 8
	ldr	r1, [r4]
	mov	r0, #8
	ldr	r2, =0x91A391A2
	bl	report
	ldr	r4, =0x080000AC			@ test 9
	ldr	r1, [r4]
	mov	r0, #9
	ldr	r2, =0x4E454346
	bl	report
	ldr	r4, =0x0A0000AC			@ test 10
	ldr	r1, [r4]
	mov	r0, #10
	ldr	r2, =0x4E454346
	bl	report
	ldr	r4, =0x0C0000AC			@ test 11
	ldr	r1, [r4]
	mov	r0, #11
	ldr	r2, =0x4E454346
	bl	report
	ldr	r4, =0x08012344			@ test 12
	ldmia	r4, {r1, r5}
	eor	r1, r1, r5
	mov	r0, #12
	ldr	r2, =0x91A391A2 ^ 0x91A591A4
	bl	report
	ldr	r4, =REGS + 0xD4		@ test 13
	ldr	r1, =0x08010000
	str	r1, [r4]
	ldr	r1, =BUF
	str	r1, [r4, #4]
	ldr	r2, =0x84000002			@ now, 2 words
	str	r2, [r4, #8]
	ldr	r1, [r1, #4]
	mov	r0, #13
	ldr	r2, =0x80038002
	bl	report

	mov	r0, #14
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
