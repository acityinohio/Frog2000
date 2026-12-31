#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/audit-test.sh: does tools/audit.sh see what it should?  Links a small
# program the way frog2000-init is linked, once as it is, once with ext and
# ins, once with each forbidden instruction in it, and with ext and ins in
# places where the console's processor goes wrong and next to such.  Like the generated
# code of the cores, the instruction is assembled under ".set mips32r2" in a
# program marked mips32: a disassembler that believes the mark does not
# know it.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0
try() { # WANT NAME ASM
	printf 'int main(void)\n{\n\t__asm__ volatile(".set push; .set mips32r2; .set noreorder; %s; .set pop" ::: "$2", "$3", "memory");\n\treturn 0;\n}\n' "$3" >"$T/t.c"
	if SRC=$T/t.c FROG2000=$HERE/.. sh "$HERE/../init/build-init.sh" "$T/t" >"$T/log" 2>&1; then got=ok; else got=FAIL; fi
	# a program that did not compile proves nothing
	if [ $got = FAIL ] && ! grep -q -e '^FAIL .* forbidden r2 instructions$' -e '^FAIL .* behind an ext or ins$' "$T/log"; then got=broken; cat "$T/log"; fi
	if [ $got = "$1" ]; then echo "ok   $2: $got"; else echo "FAIL $2: $got, expected $1"; fail=1; fi
}
try ok nothing nop
try ok ext 'ext $2, $3, 4, 8'
try ok ins 'ins $2, $3, 4, 8'
try FAIL seb 'seb $2, $3'
try FAIL seh 'seh $2, $3'
try FAIL wsbh 'wsbh $2, $3'
try FAIL rotr 'rotr $2, $3, 5'
try FAIL rotrv 'rotrv $2, $3, $2'
try FAIL synci 'synci 0($3)'
# $8 is the register that these ext and ins can spoil (tools/extins.py)
try FAIL 'ext, 2 behind' 'or $8, $2, $3; nop; ext $2, $3, 0, 9; addu $3, $8, $0'
try FAIL 'ins, 1 behind' 'or $8, $2, $3; ins $2, $3, 1, 8; sll $3, $8, 1'
try FAIL 'ext behind a load' 'lw $8, 0($3); nop; nop; nop; nop; ext $2, $3, 0, 9; addu $3, $8, $0'
try FAIL 'ext before a jump' 'or $8, $2, $3; b 1f; ext $2, $3, 0, 9; nop; 1: addu $3, $8, $0'
try ok 'ext, 3 behind' 'or $8, $2, $3; nop; nop; ext $2, $3, 0, 9; addu $3, $8, $0'
try ok 'ext, read later' 'or $8, $2, $3; ext $2, $3, 0, 9; nop; addu $3, $8, $0'
try ok 'ext, both read' 'or $8, $2, $3; ext $2, $3, 0, 9; addu $3, $8, $2'
try ok 'ext, other register' 'or $8, $2, $3; ext $2, $3, 0, 11; addu $3, $8, $0'
try ok 'ext behind a used load' 'lw $8, 0($3); addu $9, $8, $0; nop; nop; ext $2, $3, 0, 9; addu $3, $8, $0'
[ $fail = 0 ] && echo "audit-test: PASS" || { echo "audit-test: FAIL"; exit 1; }
