# SPDX-License-Identifier: MIT
#
# One leaf function per probed instruction (o32, a0/a1 in, v0 out).  Each is
# assembled as mips32r2 so the R2 encodings are emitted; probe.c runs them
# under a SIGILL handler and checks traps and results.
	.set	noreorder
	.set	mips32r2
	.text
	.macro	leaf name
	.globl	\name
	.type	\name, @function
	.ent	\name
\name:
	.endm
	.macro	endleaf name
	.end	\name
	.size	\name, . - \name
	.endm

	leaf	p_ext			# v0 = bits 4..11 of a0
	ext	$v0, $a0, 4, 8
	jr	$ra
	nop
	endleaf	p_ext

	leaf	p_ins			# v0 = a0 with bits 8..19 replaced by a1
	move	$v0, $a0
	ins	$v0, $a1, 8, 12
	jr	$ra
	nop
	endleaf	p_ins

	leaf	p_rotr			# v0 = a0 rotr 8 (hc15xx: srl 8)
	rotr	$v0, $a0, 8
	jr	$ra
	nop
	endleaf	p_rotr

	leaf	p_rotrv			# v0 = a0 rotrv a1 (hc15xx: srlv)
	rotrv	$v0, $a0, $a1
	jr	$ra
	nop
	endleaf	p_rotrv

	leaf	p_seb
	seb	$v0, $a0
	jr	$ra
	nop
	endleaf	p_seb

	leaf	p_seh
	seh	$v0, $a0
	jr	$ra
	nop
	endleaf	p_seh

	leaf	p_wsbh
	wsbh	$v0, $a0
	jr	$ra
	nop
	endleaf	p_wsbh

	leaf	p_rdhwr29		# user-local (TLS) register
	rdhwr	$v0, $29
	jr	$ra
	nop
	endleaf	p_rdhwr29

	leaf	p_rdhwr1		# SYNCI_Step
	rdhwr	$v0, $1
	jr	$ra
	nop
	endleaf	p_rdhwr1

	leaf	p_synci
	synci	0($a0)
	jr	$ra
	move	$v0, $zero
	endleaf	p_synci

	leaf	p_jrhb			# jr.hb (R2 hazard-barrier hint)
	move	$v0, $zero
	jr.hb	$ra
	nop
	endleaf	p_jrhb

	# R1 instructions that must keep working on hc15xx.
	leaf	p_clz
	clz	$v0, $a0
	jr	$ra
	nop
	endleaf	p_clz

	leaf	p_movn			# v0 = a1 ? a0 : 7
	li	$v0, 7
	movn	$v0, $a0, $a1
	jr	$ra
	nop
	endleaf	p_movn

	leaf	p_mul
	mul	$v0, $a0, $a1
	jr	$ra
	nop
	endleaf	p_mul

	leaf	p_madd			# v0 = lo of (a0*a1 + 5)
	li	$t0, 5
	mtlo	$t0
	mthi	$zero
	madd	$a0, $a1
	mflo	$v0
	jr	$ra
	nop
	endleaf	p_madd

	leaf	p_srl			# reference: plain srl / srlv
	srl	$v0, $a0, 8
	jr	$ra
	nop
	endleaf	p_srl
