@ SPDX-License-Identifier: MIT
@
@ memib.S: Frog2000 gate ROM for the gpSP DRC's memory access paths and
@ indirect branches (docs/design.md §7.2 G5, G6).  No expected values: the gate
@ compares every frame's hash with the baseline core (bit-exactness), so
@ this ROM only has to run every case and show every result on screen.
@
@ Every frame F (r11) it refills scratch memory with an F-derived pattern,
@ then runs the parts below, folding each result into r9
@ (r9 = r2 + (r9 ror 27)) and writing r9 and r9 >> 1 after each step to
@ the screen (mode 3 from row 4 on; the >> 1 copy makes bits 15 and 31
@ visible).  r9 restarts at F every frame.
@
@ Loads (G6): a load kernel runs 24 loads of every kind from a base r0
@ (ARM: LDR at offsets 0/4/-4/0x7C and misaligned +1/+2/+3, LDRH aligned and
@ misaligned, LDRSH aligned and misaligned, LDRB, LDRSB, register offsets,
@ scaled register offset, post-index, pre-index with writeback, rd = rn, a
@ PC-relative literal; Thumb: LDR/LDRH/LDRB immediate, LDR/LDRH/LDRSH/
@ LDRSB/LDRB register offset aligned and misaligned, SP-relative, PC-
@ relative literal).  The DRC predicts a site's region from the registers
@ at translation time, so there is one copy of the kernel per base, each
@ called first with "its" base and then with every other base: every
@ region is predicted somewhere and every site also runs with every other
@ region (the out-of-line path).  22 bases: EWRAM and two mirrors, IWRAM
@ and two mirrors, I/O (two), palette and its mirror, VRAM, its last-32K
@ mirror and two 128K mirrors and the frame buffer, OAM and its mirror,
@ ROM at 0x08/0x0A/0x0C, BIOS (read-protected), open bus.  Kernel sets:
@ ARM from ROM, EWRAM, IWRAM; Thumb from ROM, EWRAM, IWRAM.
@
@ Stores (G6): a store kernel (ARM and Thumb: STR/STRH/STRB, aligned and
@ misaligned, register offsets, negative offset, post-index, pre-index
@ with writeback, rd = rn, STR PC, SP-relative) per base, the same way, over
@ 15 bases: EWRAM, IWRAM, palette, VRAM, OAM (with mirrors) and ROM
@ (ignored).  Byte stores to VRAM, OAM and palette are halfword stores
@ on the GBA bus.  Then a load kernel reads every store window back.
@
@ Indirect branches (G5): ADD PC jump table (16 targets, 40 jumps); BX
@ through a table of ARM and Thumb functions in ROM, EWRAM and IWRAM,
@ called from an ARM site and from a Thumb site (BX r12 via a Thumb
@ trampoline), with two EWRAM pairs at addresses 4 KiB apart (the same
@ cache slot); LDR PC from a table; LDM {.., pc} returns; Thumb POP {pc},
@ MOV pc, lr and BX lr returns between Thumb functions (ROM, EWRAM,
@ IWRAM); one RAM word that is a Thumb routine at X|1 and a skipped ARM
@ instruction at X (the same address entered in both states, alternately);
@ BX to an ARM address with bit 1 set; a RAM routine rewritten (STRB from
@ ARM, STRH from Thumb, EWRAM and IWRAM) between calls through the same
@ BX sites.

	.syntax unified

	.equ	DISPCNT,  0x04000000
	.equ	VCOUNT,   0x04000006
	.equ	VRAM,     0x06000000
	.equ	ROW,      480			@ bytes per mode-3 row

	.equ	NLB,      22			@ load bases
	.equ	NSB,      15			@ store bases
	.equ	SLOT,     0x100			@ bytes per kernel copy in RAM

	@ RAM code
	.equ	EW_LK,    0x02000000		@ ARM load kernels   (NLB slots)
	.equ	EW_LKT,   0x02002000		@ Thumb load kernels (NLB slots)
	.equ	EW_SK,    0x02004000		@ ARM store kernels  (NSB slots)
	.equ	EW_SKT,   0x02005000		@ Thumb store kernels (NSB slots)
	.equ	EWA0,     0x02010000		@ fa, ft copies (EWA1 = EWA0 + 4 KiB:
	.equ	EWA1,     0x02011000		@  same G5 cache slot)
	.equ	EWT0,     0x02010100
	.equ	EWT1,     0x02011100
	.equ	EWN,      0x02012000		@ Thumb nest
	.equ	EWL,      0x02012100		@ ARM LDM return
	.equ	EWOV,     0x02013000		@ ARM/Thumb overlay word
	.equ	EWSMC,    0x02014000		@ rewritten routine
	.equ	IW_LK,    0x03000000
	.equ	IW_LKT,   0x03001800
	.equ	IWA,      0x03003000
	.equ	IWT,      0x03003100
	.equ	IWN,      0x03003200
	.equ	IWSMC,    0x03003400
	@ RAM data (filled every frame)
	.equ	EW_DAT,   0x02020000
	.equ	IW_DAT,   0x03004000

	.section .text.start, "ax"
	.arm
	.global	_start
_start:
	b	main
	.fill	156, 1, 0			@ logo (gpSP boots the game directly)
	.ascii	"FROG2000 MEMIB"			@ title, 12
	.ascii	"FMIB"				@ game code
	.ascii	"FR"				@ maker
	.byte	0x96, 0, 0
	.fill	7, 1, 0
	.byte	0				@ version
	.byte	0				@ complement: set by mkrom.py
	.hword	0

.macro	ACC
	add	r9, r2, r9, ror #27
.endm

.macro	OUT
	str	r9, [r10], #4
	mov	r0, r9, lsr #1
	str	r0, [r10], #4
.endm

main:
	ldr	r0, =DISPCNT
	ldr	r1, =0x0403			@ mode 3, BG2 (no OBJ)
	strh	r1, [r0]
	bl	install
	mov	r11, #0
frame:
	bl	wait_vblank
	mov	r9, r11
	ldr	r10, =VRAM + 4 * ROW
	bl	fill
	ldr	r4, =tab_lk_rom
	bl	sweep_ld
	ldr	r4, =tab_lk_ew
	bl	sweep_ld
	ldr	r4, =tab_lk_iw
	bl	sweep_ld
	ldr	r4, =tab_lkt_rom
	bl	sweep_ld
	ldr	r4, =tab_lkt_ew
	bl	sweep_ld
	ldr	r4, =tab_lkt_iw
	bl	sweep_ld
	ldr	r4, =tab_sk_rom
	bl	sweep_st
	ldr	r4, =tab_sk_ew
	bl	sweep_st
	ldr	r4, =tab_skt_rom
	bl	sweep_st
	ldr	r4, =tab_skt_ew
	bl	sweep_st
	bl	readback
	bl	g5
	@ the frame number, on row 2
	ldr	r0, =VRAM + 2 * ROW
	str	r11, [r0]
	add	r11, r11, #1
	b	frame

@ ---- helpers (ARM) ------------------------------------------------------

wait_vblank:
	ldr	r0, =VCOUNT
1:	ldrh	r1, [r0]
	cmp	r1, #160
	beq	1b
2:	ldrh	r1, [r0]
	cmp	r1, #160
	bne	2b
	bx	lr

@ copy_words: r0 = dst, r1 = src, r2 = count (words); clobbers r0-r3
copy_words:
1:	ldr	r3, [r1], #4
	str	r3, [r0], #4
	subs	r2, r2, #1
	bne	1b
	bx	lr

@ copy_n: r0 = first dst, r1 = src, r2 = words, r3 = copies (SLOT apart)
copy_n:
	push	{r4-r7, lr}
	mov	r4, r0
	mov	r5, r1
	mov	r6, r2
	mov	r7, r3
1:	mov	r0, r4
	mov	r1, r5
	mov	r2, r6
	bl	copy_words
	add	r4, r4, #SLOT
	subs	r7, r7, #1
	bne	1b
	pop	{r4-r7, lr}
	bx	lr

@ install: copy every RAM routine (once; the tests rewrite only EWSMC/IWSMC)
install:
	push	{lr}
	.irp	d, EW_LK, IW_LK
	ldr	r0, =\d
	ldr	r1, =lk_tpl
	ldr	r2, =(lk_tpl_end - lk_tpl) / 4
	mov	r3, #NLB
	bl	copy_n
	.endr
	.irp	d, EW_LKT, IW_LKT
	ldr	r0, =\d
	ldr	r1, =lkt_tpl
	ldr	r2, =(lkt_tpl_end - lkt_tpl) / 4
	mov	r3, #NLB
	bl	copy_n
	.endr
	ldr	r0, =EW_SK
	ldr	r1, =sk_tpl
	ldr	r2, =(sk_tpl_end - sk_tpl) / 4
	mov	r3, #NSB
	bl	copy_n
	ldr	r0, =EW_SKT
	ldr	r1, =skt_tpl
	ldr	r2, =(skt_tpl_end - skt_tpl) / 4
	mov	r3, #NSB
	bl	copy_n
	.irp	d, EWA0, EWA1, IWA
	ldr	r0, =\d
	ldr	r1, =fa_tpl
	ldr	r2, =(fa_tpl_end - fa_tpl) / 4
	bl	copy_words
	.endr
	.irp	d, EWT0, EWT1, IWT
	ldr	r0, =\d
	ldr	r1, =ft_tpl
	ldr	r2, =(ft_tpl_end - ft_tpl) / 4
	bl	copy_words
	.endr
	.irp	d, EWN, IWN
	ldr	r0, =\d
	ldr	r1, =tn_tpl
	ldr	r2, =(tn_tpl_end - tn_tpl) / 4
	bl	copy_words
	.endr
	ldr	r0, =EWL
	ldr	r1, =fl_tpl
	ldr	r2, =(fl_tpl_end - fl_tpl) / 4
	bl	copy_words
	ldr	r0, =EWOV
	ldr	r1, =ov_tpl
	mov	r2, #3
	bl	copy_words
	pop	{lr}
	bx	lr

@ fill: F-derived pattern into every data area (r4-r8 preserved)
fill:
	push	{r4-r6, lr}
	ldr	r0, =0xA5A5A5A5
	eor	r5, r11, r0			@ seed
	ldr	r6, =0x41C64E6D
	ldr	r4, =fill_tab
1:	ldr	r0, [r4], #4			@ area
	cmp	r0, #0
	beq	3f
	mov	r1, #0x400 / 4
2:	mla	r5, r6, r5, r6			@ seed = seed * a + a
	eor	r2, r5, r5, lsr #13
	str	r2, [r0], #4
	subs	r1, r1, #1
	bne	2b
	b	1b
3:	pop	{r4-r6, lr}
	bx	lr

	.balign	4
fill_tab:
	.word	EW_DAT, IW_DAT, 0x05000000, 0x06014000, 0x07000000, 0

@ sweep_ld: r4 = kernel table (NLB entries): kernel k runs on bases
@ k, k+1, ... (mod NLB); r9 is written after every kernel
sweep_ld:
	push	{r4-r8, lr}
	mov	r6, #0
1:	ldr	r12, [r4, r6, lsl #2]
	mov	r8, #0
2:	add	r0, r6, r8
	cmp	r0, #NLB
	subge	r0, r0, #NLB
	ldr	r1, =ld_bases
	ldr	r0, [r1, r0, lsl #2]
	mov	lr, pc
	bx	r12
	add	r8, r8, #1
	cmp	r8, #NLB
	bne	2b
	OUT
	add	r6, r6, #1
	cmp	r6, #NLB
	bne	1b
	pop	{r4-r8, lr}
	bx	lr

@ sweep_st: as sweep_ld over the store bases; r1 = value
sweep_st:
	push	{r4-r8, lr}
	mov	r6, #0
1:	ldr	r12, [r4, r6, lsl #2]
	mov	r8, #0
2:	add	r0, r6, r8
	cmp	r0, #NSB
	subge	r0, r0, #NSB
	ldr	r1, =st_bases
	ldr	r0, [r1, r0, lsl #2]
	ldr	r1, =0x01000193
	mul	r2, r1, r11
	add	r1, r2, r6, lsl #8
	eor	r1, r1, r8, lsl #24
	eor	r1, r1, r4
	mov	lr, pc
	bx	r12
	add	r8, r8, #1
	cmp	r8, #NSB
	bne	2b
	OUT
	add	r6, r6, #1
	cmp	r6, #NSB
	bne	1b
	pop	{r4-r8, lr}
	bx	lr

@ readback: every store window (base - 32) through lk_rb
readback:
	push	{r4-r6, lr}
	mov	r6, #0
	ldr	r4, =st_bases
1:	ldr	r0, [r4, r6, lsl #2]
	sub	r0, r0, #32
	bl	lk_rb
	OUT
	add	r6, r6, #1
	cmp	r6, #NSB
	bne	1b
	pop	{r4-r6, lr}
	bx	lr

	.balign	4
ld_bases:
	.word	0x02020100, 0x02060104, 0x02FE0108	@ EWRAM, mirrors
	.word	0x03004100, 0x0300C104, 0x03FFC108	@ IWRAM, mirrors
	.word	0x04000000, 0x04000100			@ I/O
	.word	0x05000100, 0x05000504			@ palette, mirror
	.word	0x06014100, 0x0601C104			@ VRAM, last-32K mirror
	.word	0x06034108, 0x0603C10C			@ VRAM 128K mirrors
	.word	0x06000F00				@ VRAM frame buffer
	.word	0x07000100, 0x07000504			@ OAM, mirror
	.word	0x08000100, 0x0A000104, 0x0C000108	@ ROM, mirrors
	.word	0x00000100				@ BIOS (protected)
	.word	0x01000100				@ open bus
st_bases:
	.word	0x02020200, 0x02060260, 0x02FE02C0	@ EWRAM, mirrors
	.word	0x03004200, 0x0300C260, 0x03FFC2C0	@ IWRAM, mirrors
	.word	0x05000200, 0x05000660			@ palette, mirror
	.word	0x06014200, 0x0601C260			@ VRAM, last-32K mirror
	.word	0x060342C0, 0x0603C320			@ VRAM 128K mirrors
	.word	0x07000200, 0x07000660			@ OAM, mirror
	.word	0x08000200				@ ROM (ignored)

	.ltorg

@ ---- kernels -------------------------------------------------------------
@ load: r0 = base; clobbers r0-r3, r7; folds into r9
@ store: r0 = base, r1 = value; stores into [base - 20, base + 64)

.macro	LK
	ldr	r2, [r0]
	ACC
	ldr	r2, [r0, #4]
	ACC
	ldr	r2, [r0, #-4]
	ACC
	ldr	r2, [r0, #0x7C]
	ACC
	ldr	r2, [r0, #1]
	ACC
	ldr	r2, [r0, #2]
	ACC
	ldr	r2, [r0, #3]
	ACC
	ldrh	r2, [r0, #2]
	ACC
	ldrh	r2, [r0, #5]
	ACC
	ldrsh	r2, [r0, #6]
	ACC
	ldrsh	r2, [r0, #7]
	ACC
	ldrb	r2, [r0, #3]
	ACC
	ldrsb	r2, [r0, #7]
	ACC
	ldrsb	r2, [r0, #2]
	ACC
	mov	r1, #8
	ldr	r2, [r0, r1]
	ACC
	ldr	r2, [r0, -r1]
	ACC
	ldrh	r2, [r0, r1]
	ACC
	ldrsb	r2, [r0, r1]
	ACC
	ldr	r2, [r0, r1, lsl #2]
	ACC
	mov	r3, r0
	ldr	r2, [r3], #4
	ACC
	ldr	r2, [r3, #4]!
	ACC
	ldrb	r2, [r3], #1
	ACC
	add	r9, r9, r3
	ldr	r3, [r3, #8]			@ rd = rn
	add	r9, r9, r3
	ldr	r2, 1f				@ PC-relative literal
	ACC
	bx	lr
	.balign	4
1:	.word	0x89ABCDEF
.endm

.macro	TACC
	movs	r3, #27
	rors	r7, r7, r3
	adds	r7, r7, r2
.endm

.macro	LKT
	mov	r7, r9
	ldr	r2, [r0, #4]
	TACC
	ldr	r2, [r0, #0x7C]
	TACC
	ldrh	r2, [r0, #2]
	TACC
	ldrh	r2, [r0, #0x3E]
	TACC
	ldrb	r2, [r0, #3]
	TACC
	ldrb	r2, [r0, #31]
	TACC
	movs	r1, #5
	ldrh	r2, [r0, r1]
	TACC
	ldrsh	r2, [r0, r1]
	TACC
	ldrsb	r2, [r0, r1]
	TACC
	ldr	r2, [r0, r1]
	TACC
	movs	r1, #6
	ldrsh	r2, [r0, r1]
	TACC
	ldr	r2, [r0, r1]
	TACC
	ldrb	r2, [r0, r1]
	TACC
	movs	r1, #0x20
	ldr	r2, [r0, r1]
	TACC
	push	{r0, r1}
	ldr	r2, [sp, #4]
	TACC
	pop	{r0, r1}
	ldr	r0, [r0, #8]			@ rd = rn
	adds	r7, r7, r0
	ldr	r2, 1f				@ PC-relative literal
	TACC
	mov	r9, r7
	bx	lr
	.balign	4
1:	.word	0x13579BDF
.endm

.macro	SK
	str	r1, [r0]
	str	r1, [r0, #5]			@ stores to base + 4
	mov	r2, r1, ror #8
	strh	r2, [r0, #8]
	strh	r2, [r0, #11]			@ base + 10
	strb	r1, [r0, #13]
	strb	r2, [r0, #14]
	mov	r3, #16
	str	r2, [r0, r3]
	mov	r3, #20
	strh	r1, [r0, r3]
	strb	r2, [r0, -r3]
	mov	r3, r0
	str	r1, [r3], #24
	strb	r2, [r3, #3]!
	add	r9, r9, r3
	mov	r3, r0
	str	r3, [r3, #36]			@ rd = rn
	str	pc, [r0, #60]			@ PC + 12
	bx	lr
.endm

.macro	SKT
	str	r1, [r0, #40]
	strh	r1, [r0, #44]
	strb	r1, [r0, #31]
	movs	r3, #49
	strb	r1, [r0, r3]
	strh	r1, [r0, r3]			@ base + 48
	movs	r3, #53
	str	r1, [r0, r3]			@ base + 52
	str	r0, [r0, #56]			@ rd = rn
	push	{r1}
	ldr	r2, [sp]
	str	r0, [sp]
	pop	{r1}
	adds	r1, r1, r2
	str	r1, [r0, #32]
	bx	lr
.endm

	.balign	4
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
lk_rom_\n:
	LK
	.endr
lk_rb:
	LK
lk_tpl:
	LK
lk_tpl_end:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
sk_rom_\n:
	SK
	.endr
sk_tpl:
	SK
sk_tpl_end:

	.thumb
	.balign	4
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
lkt_rom_\n:
	LKT
	.endr
	.balign	4
lkt_tpl:
	LKT
	.balign	4
lkt_tpl_end:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	.balign	4
skt_rom_\n:
	SKT
	.endr
	.balign	4
skt_tpl:
	SKT
	.balign	4
skt_tpl_end:
	.arm
	.balign	4


tab_lk_rom:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	lk_rom_\n
	.endr
tab_lk_ew:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	EW_LK + \n * SLOT
	.endr
tab_lk_iw:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	IW_LK + \n * SLOT
	.endr
tab_lkt_rom:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	lkt_rom_\n + 1
	.endr
tab_lkt_ew:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	EW_LKT + \n * SLOT + 1
	.endr
tab_lkt_iw:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21
	.word	IW_LKT + \n * SLOT + 1
	.endr
tab_sk_rom:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	.word	sk_rom_\n
	.endr
tab_sk_ew:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	.word	EW_SK + \n * SLOT
	.endr
tab_skt_rom:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	.word	skt_rom_\n + 1
	.endr
tab_skt_ew:
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14
	.word	EW_SKT + \n * SLOT + 1
	.endr

@ ---- G5: indirect branches ----------------------------------------------
@ functions: r0 = argument, result in r2 (depends on where the copy runs)

	.balign	4
fa_tpl:						@ ARM
	add	r2, r0, pc
	eor	r2, r2, r2, lsl #5
	bx	lr
fa_tpl_end:
fl_tpl:						@ ARM, returns with LDM
	push	{r4, lr}
	add	r4, r0, pc
	add	r2, r4, #7
	pop	{r4, pc}
fl_tpl_end:
ov_tpl:						@ Thumb at X|1, ARM at X
	.word	0x47702042			@ T: movs r0, #0x42; bx lr
						@ A: ldrbmi (skipped: N clear)
	mov	r0, #0x33
	bx	lr

	.thumb
	.balign	4
ft_tpl:						@ Thumb
	mov	r2, pc
	adds	r2, r2, r0
	lsls	r3, r2, #3
	eors	r2, r2, r3
	bx	lr
	.balign	4
ft_tpl_end:
tn_tpl:						@ Thumb nest: POP pc, MOV pc, BX lr
	push	{r4, lr}
	movs	r4, r0
	bl	tn_a
	adds	r4, r4, r2
	bl	tn_b
	adds	r4, r4, r2
	bl	tn_c
	adds	r2, r4, r2
	pop	{r4}
	pop	{r3}
	bx	r3
tn_a:	push	{lr}
	mov	r2, pc
	adds	r2, r2, r4
	pop	{pc}
tn_b:	lsls	r2, r4, #1
	mov	pc, lr
tn_c:	adds	r2, r4, #5
	bx	lr
	.balign	4
tn_tpl_end:
tcall:						@ Thumb BX site: calls r12, returns r2
	push	{lr}
	bl	tvia
	pop	{r3}
	bx	r3
tvia:	bx	r12
tstrh:						@ strh r1, [r0] from Thumb
	strh	r1, [r0]
	bx	lr
	.arm
	.balign	4
astrb:						@ strb r1, [r0] from ARM
	strb	r1, [r0]
	bx	lr

g5:
	push	{r4-r8, lr}
	@ (a) ADD PC jump table
	mov	r5, #0
1:	eor	r1, r5, r11
	and	r1, r1, #15
	add	pc, pc, r1, lsl #2
	nop
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
	b	jt\n
	.endr
	.irp	n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15
jt\n:	mov	r2, #(\n * 13 + 1)
	b	2f
	.endr
2:	ACC
	add	r5, r5, #1
	cmp	r5, #40
	bne	1b
	OUT
	@ (b) BX from an ARM site and from a Thumb site
	mov	r5, #0
3:	mov	r0, r5
	add	r0, r0, r0, lsl #2
	add	r0, r0, r11
	and	r0, r0, #7
	ldr	r1, =fp_tab
	ldr	r12, [r1, r0, lsl #2]
	mov	r0, r5
	mov	lr, pc
	bx	r12
	ACC
	ldr	r1, =fp_tab
	eor	r0, r5, #5
	and	r0, r0, #7
	ldr	r12, [r1, r0, lsl #2]
	mov	r0, r5
	ldr	r3, =tcall + 1
	mov	lr, pc
	bx	r3
	ACC
	add	r5, r5, #1
	cmp	r5, #32
	bne	3b
	OUT
	@ (c) LDR PC from a table, LDM returns
	mov	r5, #0
4:	and	r1, r5, #3
	mov	r0, r5
	ldr	r4, =fpa_tab
	mov	lr, pc
	ldr	pc, [r4, r1, lsl #2]
	ACC
	add	r5, r5, #1
	cmp	r5, #12
	bne	4b
	OUT
	@ (d) Thumb nests in ROM, EWRAM, IWRAM
	.irp	t, tn_rom+1, EWN+1, IWN+1
	mov	r0, r11
	ldr	r12, =\t
	mov	lr, pc
	bx	r12
	ACC
	.endr
	OUT
	@ (e) one address entered as ARM and as Thumb, alternately
	mov	r5, #0
5:	ldr	r12, =EWOV
	tst	r5, #1
	orrne	r12, r12, #1
	movs	r0, #1				@ N clear for the ARM entry
	mov	lr, pc
	bx	r12
	add	r9, r0, r9, ror #27
	add	r5, r5, #1
	cmp	r5, #6
	bne	5b
	OUT
	@ (f) BX to an ARM address with bit 1 set (enters at the next word)
	.irp	t, fa_rom-2, EWA0-2
	mov	r0, r11
	ldr	r12, =\t
	mov	lr, pc
	bx	r12
	ACC
	.endr
	OUT
	@ (g) RAM routine rewritten between calls through the same BX sites
	.irp	a, EWSMC, IWSMC
	ldr	r4, =\a
	ldr	r0, =0xE3A00011			@ mov r0, #0x11
	ldr	r1, =0xE12FFF1E			@ bx lr
	stmia	r4, {r0, r1}
	mov	r12, r4
	mov	lr, pc
	bx	r12				@ ARM site
	add	r9, r0, r9, ror #27
	and	r1, r11, #0xFF
	mov	r0, r4
	ldr	r3, =astrb			@ ARM STRB onto translated code
	mov	lr, pc
	bx	r3
	mov	r12, r4
	mov	lr, pc
	bx	r12
	add	r9, r0, r9, ror #27
	mov	r12, r4
	ldr	r3, =tcall + 1			@ Thumb site
	mov	lr, pc
	bx	r3
	add	r9, r0, r9, ror #27
	add	r1, r11, #0x40
	and	r1, r1, #0xFF
	mov	r0, r4
	ldr	r3, =tstrh + 1			@ Thumb STRH onto translated code
	mov	lr, pc
	bx	r3
	mov	r12, r4
	ldr	r3, =tcall + 1
	mov	lr, pc
	bx	r3
	add	r9, r0, r9, ror #27
	mov	r12, r4
	mov	lr, pc
	bx	r12
	add	r9, r0, r9, ror #27
	.endr
	OUT
	pop	{r4-r8, lr}
	bx	lr

	.balign	4
fa_rom:						@ ROM copies of the functions
	add	r2, r0, pc
	eor	r2, r2, r2, lsl #5
	bx	lr
fl_rom:
	push	{r4, lr}
	add	r4, r0, pc
	add	r2, r4, #7
	pop	{r4, pc}
	.thumb
	.balign	4
ft_rom:
	mov	r2, pc
	adds	r2, r2, r0
	lsls	r3, r2, #3
	eors	r2, r2, r3
	bx	lr
	.balign	4
tn_rom:
	push	{r4, lr}
	movs	r4, r0
	bl	tnr_a
	adds	r4, r4, r2
	bl	tnr_b
	adds	r4, r4, r2
	bl	tnr_c
	adds	r2, r4, r2
	pop	{r4}
	pop	{r3}
	bx	r3
tnr_a:	push	{lr}
	mov	r2, pc
	adds	r2, r2, r4
	pop	{pc}
tnr_b:	lsls	r2, r4, #1
	mov	pc, lr
tnr_c:	adds	r2, r4, #5
	bx	lr
	.arm
	.balign	4
fp_tab:						@ BX targets (bit 0: Thumb)
	.word	fa_rom, EWA0, EWA1, IWA
	.word	ft_rom + 1, EWT0 + 1, EWT1 + 1, IWT + 1
fpa_tab:					@ LDR PC targets (ARM)
	.word	fa_rom, EWA1, fl_rom, EWL

	.ltorg
