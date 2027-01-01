#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/ins.sh: check_ins.py must find the places in which the console's processor can do "ins" and "ext" wrong, and no
# others.  Each line: how many it has to find, and a piece of code.  Needs the toolchain.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
n=0 bad=0
while IFS='|' read -r want code; do
	[ -n "$want" ] || continue
	printf '.set noreorder\n.set noat\n.text\nf: %s\n nop\n nop\ng: addu $2,$8,$8\n jr $31\n nop\n' "$code" > "$T/a.s"
	"${X}as" -march=mips32r2 -o "$T/a.o" "$T/a.s"
	got=$(python3 "$HERE/check_ins.py" "$T/a.o" | grep -c .) || true
	n=$((n + 1))
	[ "$got" = "$want" ] || { echo "  WRONG: $got in place of $want: $code"; bad=$((bad + 1)); }
done << 'C'
1| ins $2,$3,1,8; nop
1| ext $2,$3,0,9; addu $4,$8,$5
1| ext $2,$3,0,9; addu $4,$5,$8
0| ext $2,$3,0,9; addu $8,$4,$5
0| ext $2,$3,0,9; addu $4,$9,$5
1| ext $3,$3,0,9; addu $4,$9,$5
0| ext $3,$3,0,9; addu $4,$8,$5
1| ext $3,$3,0,10; addu $4,$9,$5
1| ext $2,$3,0,10; addu $4,$8,$5
1| ext $2,$3,4,9; sll $4,$8,2
0| ext $2,$3,4,9; sll $8,$4,2
0| ext $8,$3,0,9; addu $4,$8,$5
0| ext $2,$3,0,2; addu $4,$0,$5
0| ext $2,$3,0,1; addu $4,$0,$5
1| ext $2,$3,0,9; sw $8,0($5)
1| ext $2,$3,0,9; lw $4,0($8)
0| ext $2,$3,0,9; lw $8,0($4)
1| ext $2,$3,0,9; bne $4,$8,g; nop
1| ext $2,$3,0,9; mul $4,$8,$5
1| ext $2,$3,0,9; ext $4,$8,0,9
0| ext $2,$3,0,9; nop; addu $4,$8,$5
1| bnez $4,g; ext $2,$3,0,9; nop
1| bnez $4,f; ext $2,$3,0,9; addu $4,$8,$5
0| bnez $4,f; ext $2,$3,0,9; nop
1| jr $31; ext $2,$3,0,9; nop
0| jr $31; ext $8,$3,0,9; nop
1| jal elsewhere; ext $2,$3,0,9; nop
C
echo "check_ins.py: $n pieces of code, $bad wrong"
[ "$bad" = 0 ]
