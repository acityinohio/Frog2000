	.set noreorder
	.set mips32r2
	.globl f
f:	jr $ra
	rotr $v0, $a0, 8
