# Hand-written replacements for MIPS32r2 instructions the HC15xx lacks or breaks.
	.set noreorder
	.set mips32r2
	.text
	.globl be16_bytes_asm, swap16_asm, bswap32_asm, ror8_asm, rorv_asm, sext8_asm, sext16_asm
be16_bytes_asm:			# a0 = byte pointer (any alignment) -> p[0]<<8 | p[1]
	lbu	$v0, 1($a0)
	lbu	$t0, 0($a0)
	jr	$ra
	ins	$v0, $t0, 8, 8		# 3 instructions
swap16_asm:			# a0 = 16-bit value (zero-extended) -> byte-swapped
	srl	$v0, $a0, 8
	jr	$ra
	ins	$v0, $a0, 8, 8		# 2 instructions
bswap32_asm:
	srl	$v0, $a0, 24		# b3 -> byte 0
	ext	$t0, $a0, 16, 8
	ins	$v0, $t0, 8, 8		# b2 -> byte 1
	ext	$t0, $a0, 8, 8
	ins	$v0, $t0, 16, 8		# b1 -> byte 2
	jr	$ra
	ins	$v0, $a0, 24, 8		# b0 -> byte 3: 6 instructions
ror8_asm:
	srl	$t0, $a0, 8
	sll	$v0, $a0, 24
	jr	$ra
	or	$v0, $v0, $t0		# 3 instructions
rorv_asm:			# a0 = x, a1 = n (any value; uses n mod 32)
	srlv	$t0, $a0, $a1
	subu	$t1, $zero, $a1
	sllv	$t1, $a0, $t1
	jr	$ra
	or	$v0, $t0, $t1		# 4 instructions, correct for n mod 32 == 0
sext8_asm:
	sll	$v0, $a0, 24
	jr	$ra
	sra	$v0, $v0, 24		# 2 instructions
sext16_asm:
	sll	$v0, $a0, 16
	jr	$ra
	sra	$v0, $v0, 16
