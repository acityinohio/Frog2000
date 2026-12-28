#!/bin/bash
# SPDX-License-Identifier: MIT
# order.sh UNITS OFFS TRACE...: the order file (standard output) for the offsets OFFS that lopt2 found.
# Runs in $RT/lay.  Sections that run in the traces and those of pin.txt go to their offsets; the gaps are filled with
# sections that do not run (icopt/realize.py: exact).  Without traces: exec.txt as it is there.
. "$(dirname "$0")/../retrain/env.sh"
N=$C/layout/round9; I=$C/layout/icopt; U=$1; O=$2; shift 2; cd "$RT/lay" || exit 1
[ $# = 0 ] || { [ -x uexec ] || gcc -O2 -o uexec $I/uexec.c; ./uexec $U "$@" > exec.txt; }
awk 'NR==FNR{p["*(.text."$1")"]=1;next} $5==1&&($6 in p){print $1,0}' $N/pin.txt $U | cat exec.txt - | awk '!s[$1]++' > exec2.txt
LAST='zz_sa1post|zz_gsujit|frogcore_'       # stay behind the placed sections, in this order
awk -v l="$LAST" '$6 ~ l{$5=0}{print}' $U > units-r.txt
{ sed -n '1,/\*\/$/p' $C/layout/snes9x2005.order
  python3 -I $I/realize.py units-r.txt $O exec2.txt $(awk '$6=="*(.text.gen_asm_run)"{print $1}' $U) | sed '$d'
  for s in zz_sa1post zz_gsujitdata zz_gsujit zz_gsujitpad frogcore_frame frogcore_session; do echo "  *(.text.$s)"; done; echo '}'; }
