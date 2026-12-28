#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/r2audit.sh FILE...
#   Static check of MIPS objects, archives or executables for instructions
#   the HC15xx cannot execute, decoding every word as MIPS32 R2
#   (objdump -m mips:isa32r2).  Also takes objects and archives and knows
#   more instructions than tools/audit.sh.
#   Fails on: seb seh wsbh ror(v)/rotr(v) synci rdhwr di ei jr.hb jalr.hb
#   rdpgpr wrpgpr, any FPU instruction (the ABI is soft-float), and any
#   ".word" in an executable section (an encoding objdump cannot decode as
#   R2 is not an instruction the HC15xx runs, e.g. a DSP-ASE SPECIAL3).
#   ext/ins are allowed (the HC15xx has them) and counted.
#   Prints "r2audit ok|FAIL FILE insns=N ext=N ins=N bad=N" and, on
#   failure, the offending lines (first 20).  A missing file, or one in
#   which objdump decodes no instruction, fails.  Exit 0 iff every FILE is
#   clean.  test/selftest.sh checks it on an object holding each forbidden
#   instruction.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
rc=0
[ $# -gt 0 ] || { echo "usage: r2audit.sh FILE..." >&2; exit 2; }
for f in "$@"; do
	if [ ! -f "$f" ]; then echo "r2audit FAIL $f: no such file"; rc=1; continue; fi
	out=$(${X}objdump -d -m mips:isa32r2 "$f" 2>&1 | awk '
		/^[ ]*[0-9a-f]+:\t/ {
			n = split($0, p, "\t"); m = p[3]; sub(/ .*/, "", m); insns++
			if (m == "ext") ext++
			else if (m == "ins") ins++
			if (m ~ /^(seb|seh|wsbh|ror|rorv|rotr|rotrv|synci|rdhwr|di|ei|jr\.hb|jalr\.hb|rdpgpr|wrpgpr|\.word)$/ ||
			    m ~ /^(lwc1|swc1|ldc1|sdc1|lwxc1|swxc1|ldxc1|sdxc1|mfc1|mtc1|mfhc1|mthc1|cfc1|ctc1|bc1[ft]l?)$/ ||
			    m ~ /\.(s|d|w|l|ps)$/) {
				bad++
				if (shown < 20) { shown++; lines = lines "  " $0 "\n" }
			}
		}
		END { if (!insns) bad++
			printf "insns=%d ext=%d ins=%d bad=%d\n%s", insns, ext, ins, bad, lines }')
	head=$(echo "$out" | head -1)
	case $head in
	*" bad=0") echo "r2audit ok   $f $head" ;;
	*) echo "r2audit FAIL $f $head"; echo "$out" | tail -n +2; rc=1 ;;
	esac
done
exit $rc
