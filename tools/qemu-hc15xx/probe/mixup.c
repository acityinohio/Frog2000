// SPDX-License-Identifier: MIT
//
// probe/mixup.c: the console's processor can give the instruction right behind
// an ext or ins the result of that ext or ins (0x55 here) in place of another
// register (0x1111; in most cases that is $8, and the ext writes $2: the number
// comes from bits 11 to 15 of the ext or ins and the lowest bit of the 2).
// Prints the cases in which that happens; the ones marked with + are those in
// which the rule says so that was measured on the console (tools/extins.py),
// those with * too, but there a jump stands between, and the hc15xx model does
// not see it; plugins/mixup.c does.  It names those with ? as well, which nobody
// has measured.  Behind all these stands what that one has to say
// (run.sh compares it): the register, how many instructions before the ext or
// ins it was written, and 1 for a load.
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
		N4 code "nop; .set pop" : "+r"(r) : "r"(a), "r"(p) \
		: "$1", "$2", "$3", "$7", "$8", "$10", "hi", "lo", "memory"); \
	if (r == (wrong)) printf(" %s", name); else if (r != (right)) { printf(" %s=%x?", name, r); bad = 1; } \
} while (0)

int main(void)
{
	int bad = 0;
	TRY("+1-before", 0x1111, 0x55, "li $8, 0x1111; " EXT SEE);	// 8 1 0
	TRY("+2-before", 0x1111, 0x55, "li $8, 0x1111; nop; " EXT SEE);	// 8 2 0
	TRY("3-before", 0x1111, 0x55, "li $8, 0x1111; nop; nop; " EXT SEE);
	TRY("+ins", 0x1111, 0xab, "li $8, 0x1111; nop; " INS SEE);	// 8 2 0
	TRY("+loaded", 0x1111, 0x55, "lw $8, 0($5); " N4 EXT SEE);	// 8 5 1
	TRY("loaded-and-used", 0x1111, 0x55, "lw $8, 0($5); move $3, $8; nop; nop; " EXT SEE);
	TRY("+shifted", 0x2222, 0xaa, "li $8, 0x1111; " EXT "sll $9, $8, 1; ");	// 8 1 0
	TRY("+two-ext", 1, 0, "li $8, 0x1111; " EXT "ext $9, $8, 12, 1; ");	// 8 1 0
	TRY("+odd-target", 0x1111, 0x55, "li $9, 0x1111; ext $3, $4, 0, 9; addu $9, $0, $9; ");	// 9 1 0
	TRY("odd-target-even-register", 0x1111, 0x55, "li $8, 0x1111; ext $3, $4, 0, 9; " SEE);
	TRY("+odd-length", 0x1111, 0x55, "li $8, 0x1111; ext $2, $4, 0, 10; " SEE);	// 8 1 0
	TRY("+one-bit", 1, 0, "li $1, 0x60000000; ext $3, $1, 30, 1; ext $9, $1, 29, 1; ");	// 1 1 0
	TRY("+branch", 0x1111, 0x2222, "li $3, 0x55; li $9, 0x1111; li $8, 0x1111; nop; nop; nop; li $8, 0x1111; " EXT
		"beq $3, $8, 1f; nop; b 2f; nop; 1: li $9, 0x2222; 2: ");	// 8 1 0
	TRY("+multiplied", 0x3333, 0xff, "li $3, 3; li $8, 0x1111; " EXT "mul $9, $3, $8; ");	// 8 1 0
	TRY("+stored", 0x1111, 0x55, "addiu $sp, $sp, -8; li $8, 0x1111; " EXT "sw $8, 0($sp); lw $9, 0($sp); addiu $sp, $sp, 8; ");	// 8 1 0
	TRY("+loaded-long-before", 0x1111, 0x55, "lw $8, 0($5); " N4 N4 N4 N4 N4 EXT SEE);	// 8 21 1
	TRY("+bltz", 0x1111, 0x2222, "li $9, 0x1111; li $8, -1; " EXT "bltz $8, 1f; nop; li $9, 0x2222; 1: ");	// 8 1 0
	TRY("+jr", 0x1111, 0x2222, "la $2, 2f; srl $10, $2, 8; la $8, 1f; ins $2, $10, 8, 1; jr $8; li $9, 0x1111; "
		"2: li $9, 0x2222; 1: ");	// 8 1 0
	TRY("used-just-before", 0x1111, 0x55, "lw $8, 0($5); move $3, $8; " EXT SEE);
	TRY("loaded-then-written", 0x1111, 0x55, "lw $8, 0($5); li $8, 0x1111; nop; nop; " EXT SEE);
	TRY("both-read", 0x1166, 0xaa, "li $8, 0x1111; " EXT "addu $9, $8, $2; ");
	TRY("one-later", 0x1111, 0x55, "li $8, 0x1111; " EXT "nop; " SEE);
	TRY("other-register", 0x1111, 0x55, "move $3, $8; li $8, 0x1111; ext $2, $4, 0, 11; " SEE);
	TRY("inserted-into", 0x1110, 0x54, "li $8, 0x1111; " EXT "ins $8, $0, 0, 1; move $9, $8; ");
	TRY("put-into-the-target", 0x1111, 0x55, "li $8, 0x1111; " EXT "ins $2, $8, 0, 16; move $9, $2; ");
	TRY("target-is-the-address", 0x1111, 0, "addiu $sp, $sp, -8; sw $0, 0($sp); move $2, $sp; li $8, 0x1111; "
		"ins $2, $sp, 0, 9; sw $8, 0($2); lw $9, 0($sp); addiu $sp, $sp, 8; ");
	TRY("address", 0x2222, 0, "addiu $8, $5, 4; " EXT "lw $9, 0($8); ");
	TRY("*loaded-before-a-jump", 0x1111, 0x55, "lw $8, 0($5); b 1f; nop; nop; 1: " EXT SEE);	// 8 3 1
	TRY("*written-in-a-slot", 0x1111, 0x55, "b 1f; li $8, 0x1111; nop; 1: " EXT SEE);	// 8 1 0
	TRY("*ext-in-a-slot", 0x1111, 0x55, "li $8, 0x1111; b 1f; " EXT "nop; 1: " SEE);	// 8 2 0
	TRY("*used-in-a-slot-that-did-not-run", 0x1111, 0x55, "lw $8, 0($5); nop; nop; beql $4, $0, 1f; move $3, $8; " EXT SEE "1: ");	// 8 4 1
	TRY("*written-in-a-likely-slot", 0x1111, 0x55, "beql $4, $4, 1f; li $8, 0x1111; nop; 1: " EXT SEE);	// 8 1 0
	TRY("?kept-by-movn", 0x1111, 0x55, "li $8, 0x1111; " EXT "movn $8, $4, $0; move $9, $8; ");	// 8 1 0
	TRY("?mixed-in-by-lwr", 0x1111, 0x55, "lwl $8, 3($5); " EXT "lwr $8, 0($5); move $9, $8; ");	// 8 1 1
	TRY("?behind-a-system-call", 0x1111, 0x55, "li $2, 4020; li $8, 0x1111; syscall; nop; nop; nop; " EXT SEE);	// 8 4 1
	TRY("?loaded-and-movn-did-nothing", 0x1111, 0x55, "lw $8, 0($5); movn $8, $4, $0; nop; nop; " EXT SEE);	// 8 4 1
	TRY("written-in-a-slot-that-did-not-run", 0x3333, 0x55, "beql $4, $0, 1f; li $8, 0x1111; " EXT SEE "1: ");
	TRY("used-before-a-jump", 0x1111, 0x55, "lw $8, 0($5); move $3, $8; b 1f; nop; nop; 1: " EXT SEE);
	puts(" .");
	return bad;
}
