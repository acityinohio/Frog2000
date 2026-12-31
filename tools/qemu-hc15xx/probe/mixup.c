// SPDX-License-Identifier: MIT
//
// probe/mixup.c: the console's processor can give the instruction right behind
// an ext or ins the result of that ext or ins (0x55 here) in place of another
// register (0x1111; in most cases that is $8, and the ext writes $2: the number
// comes from bits 11 to 15 of the ext or ins and the lowest bit of the 2).
// Prints the cases in which that happens; the ones marked with + are those in
// which the rule says so that was measured on the console (tools/extins.py),
// those with * too, but there a jump stands between, and the hc15xx model does
// not see it; plugins/mixup.c does.
#include <stdio.h>

static const unsigned word[2] = { 0x1111, 0x2222 };

#define N4 "nop; nop; nop; nop; "
#define EXT "ext $2, $4, 0, 9; "
#define INS "ins $2, $4, 1, 8; "
#define SEE "addiu $9, $8, 0; "
#define TRY(name, right, wrong, code) do { \
	register unsigned a __asm__("$4") = 0x55; \
	register const unsigned *p __asm__("$5") = word; \
	register unsigned r __asm__("$9") = 0; \
	__asm__ volatile(".set push; .set noreorder; .set noat; .set mips32r2; .align 5; li $2, 1; li $8, 0x3333; " \
		N4 code "nop; .set pop" : "+r"(r) : "r"(a), "r"(p) : "$1", "$2", "$3", "$8", "hi", "lo", "memory"); \
	if (r == (wrong)) printf(" %s", name); else if (r != (right)) { printf(" %s=%x?", name, r); bad = 1; } \
} while (0)

int main(void)
{
	int bad = 0;
	TRY("+1-before", 0x1111, 0x55, "li $8, 0x1111; " EXT SEE);
	TRY("+2-before", 0x1111, 0x55, "li $8, 0x1111; nop; " EXT SEE);
	TRY("3-before", 0x1111, 0x55, "li $8, 0x1111; nop; nop; " EXT SEE);
	TRY("+ins", 0x1111, 0xab, "li $8, 0x1111; nop; " INS SEE);
	TRY("+loaded", 0x1111, 0x55, "lw $8, 0($5); " N4 EXT SEE);
	TRY("loaded-and-used", 0x1111, 0x55, "lw $8, 0($5); move $3, $8; nop; nop; " EXT SEE);
	TRY("+shifted", 0x2222, 0xaa, "li $8, 0x1111; " EXT "sll $9, $8, 1; ");
	TRY("+two-ext", 1, 0, "li $8, 0x1111; " EXT "ext $9, $8, 12, 1; ");
	TRY("+odd-target", 0x1111, 0x55, "li $9, 0x1111; ext $3, $4, 0, 9; addu $9, $0, $9; ");
	TRY("odd-target-even-register", 0x1111, 0x55, "li $8, 0x1111; ext $3, $4, 0, 9; " SEE);
	TRY("+odd-length", 0x1111, 0x55, "li $8, 0x1111; ext $2, $4, 0, 10; " SEE);
	TRY("+one-bit", 1, 0, "li $1, 0x60000000; ext $3, $1, 30, 1; ext $9, $1, 29, 1; ");
	TRY("+branch", 0x1111, 0x2222, "li $3, 0x55; li $9, 0x1111; li $8, 0x1111; nop; nop; nop; li $8, 0x1111; " EXT
		"beq $3, $8, 1f; nop; b 2f; nop; 1: li $9, 0x2222; 2: ");
	TRY("+multiplied", 0x3333, 0xff, "li $3, 3; li $8, 0x1111; " EXT "mul $9, $3, $8; ");
	TRY("+stored", 0x1111, 0x55, "addiu $sp, $sp, -8; li $8, 0x1111; " EXT "sw $8, 0($sp); lw $9, 0($sp); addiu $sp, $sp, 8; ");
	TRY("both-read", 0x1166, 0xaa, "li $8, 0x1111; " EXT "addu $9, $8, $2; ");
	TRY("one-later", 0x1111, 0x55, "li $8, 0x1111; " EXT "nop; " SEE);
	TRY("other-register", 0x1111, 0x55, "move $3, $8; li $8, 0x1111; ext $2, $4, 0, 11; " SEE);
	TRY("inserted-into", 0x1110, 0x54, "li $8, 0x1111; " EXT "ins $8, $0, 0, 1; move $9, $8; ");
	TRY("address", 0x2222, 0, "addiu $8, $5, 4; " EXT "lw $9, 0($8); ");
	TRY("*loaded-before-a-jump", 0x1111, 0x55, "lw $8, 0($5); b 1f; nop; nop; 1: " EXT SEE);
	TRY("*written-in-a-slot", 0x1111, 0x55, "b 1f; li $8, 0x1111; nop; 1: " EXT SEE);
	TRY("*ext-in-a-slot", 0x1111, 0x55, "li $8, 0x1111; b 1f; " EXT "nop; 1: " SEE);
	TRY("used-before-a-jump", 0x1111, 0x55, "lw $8, 0($5); move $3, $8; b 1f; nop; nop; 1: " EXT SEE);
	puts(" .");
	return bad;
}
