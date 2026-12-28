@ SPDX-License-Identifier: MIT
@
@ rtcfold.S: targeted test ROM for Frog2000 G6 (test/targeted.sh).  gpSP
@ keeps the cartridge GPIO/RTC registers in the ROM buffer itself: every
@ halfword store to 0x080000C4/C6/C8 goes to write_rtc, which rewrites
@ ROM bytes 0xC4-0xC9 (write_rtc_register; load_gamepak_page restores them
@ when page 0 is paged in).  A load from those bytes must therefore read
@ the buffer at run time.  G6 folds ARM "ldr rd, [pc, #imm]" in ROM code
@ to the word it reads at translation time, except at offsets 0xC4 and
@ 0xC8; this ROM has such a load at 0x080000C0 (literal at 0xC8), calls it,
@ stores a new value to 0x080000C8, calls it again through the same
@ (already translated) block, and paints both results over the whole
@ mode-3 screen, a different value every frame.  No expected values: the
@ baseline core's frames are the reference.
	.syntax unified
	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2000 RTCFL"			@ title, 12
	.ascii	"FRTC"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0
@ 0x080000C0
rtcfn:	ldr	r0, [pc, #0]			@ the word at 0xC8
	bx	lr				@ 0xC4 (never written)
	.word	0x7C1F03E0			@ 0xC8: GPIO control, 0xCA
main:
	mov	r0, #0x04000000
	ldr	r1, =0x0403			@ mode 3, BG2
	strh	r1, [r0]
	mov	r8, #0
frame:
	bl	rtcfn
	mov	r4, r0
	ldr	r2, =0x080000C8
	add	r3, r8, #0x001F			@ a new value every frame
	strh	r3, [r2]			@ write_rtc(0xC8): ROM[0xC8] = r3
	bl	rtcfn
	mov	r5, r0
	ldr	r6, =0x06000000
	mov	r7, #0
1:	str	r4, [r6], #4
	str	r5, [r6], #4
	add	r7, r7, #1
	cmp	r7, #2400			@ 240 x 160 x 2 bytes
	bne	1b
	ldr	r0, =0x04000006			@ VCOUNT: wait for the next VBlank
2:	ldrh	r1, [r0]
	cmp	r1, #160
	bne	2b
3:	ldrh	r1, [r0]
	cmp	r1, #160
	beq	3b
	add	r8, r8, #0x20
	b	frame
	.pool
