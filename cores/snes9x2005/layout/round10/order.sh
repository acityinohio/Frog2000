#!/bin/bash
# SPDX-License-Identifier: MIT
# order.sh UNITS OFFS EXEC [BYTES]: the order file (standard output) for the offsets OFFS that lopt2 found.  EXEC: section patterns, one a
# line: what runs in any scene.  Those go to their offsets; the gaps are filled with sections that do not run (icopt/realize.py: exact).
# BYTES (1776) of sections that do not run stand behind the translator (behind.py).  The head comment is the present order file's.
set -eu
D=$(cd "$(dirname "$0")" && pwd); C=$(cd "$D/../.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
LAST='zz_sa1post|zz_gsujit|frogcore_'       # stay behind the placed sections, in this order
awk -v l="$LAST" '$6 ~ l{$5=0}{print}' "$1" > "$T/u"
awk 'NR==FNR{p[$1]=1;next} $5==1&&($6 in p){print $1,0}' "$3" "$T/u" > "$T/x"
sed -n '1,/\*\/$/p' "$C/layout/snes9x2005.order"
python3 -I "$C/layout/icopt/realize.py" "$T/u" "$2" "$T/x" $(awk '$6=="*(.text.gen_asm_run)"{print $1}' "$T/u") > "$T/o"
python3 -I "$D/behind.py" "$T/u" "$T/x" "${4:-1776}" < "$T/o" > "$T/p"
sed '/^BEHIND$/,$d' "$T/p"
for s in zz_sa1post zz_gsujitdata zz_gsujit zz_gsujitpad frogcore_frame frogcore_session; do echo "  *(.text.$s)"; done
sed '1,/^BEHIND$/d' "$T/p"; echo '}'
