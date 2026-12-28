#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/r2scan.sh BINARY...
#   MIPS32r2 opcode scan of device binaries, with the names of the functions
#   (tools/audit.sh only says how many).  This disassembles with
#   -m mips:isa32r2 and counts per binary the r2 instructions the HC15xx
#   runs (ext, ins) and those it does not (seb, seh, wsbh, rdhwr, synci
#   trap; rotr/rotrv, which objdump prints as ror/rorv, execute as
#   srl/srlv), listing the functions that
#   contain the latter.  Exit 1 if any forbidden one is found.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
OD=${X}objdump
bad=0
for b in "$@"; do
	"$OD" -d -m mips:isa32r2 "$b" | awk -v b="$b" '
		/^[0-9a-f]+ <.*>:$/ { fn = $2 }
		NF >= 3 && $1 ~ /^[0-9a-f]+:$/ {
			op = $3
			if (op == "ext" || op == "ins") ok[op]++
			else if (op ~ /^(seb|seh|wsbh|rdhwr|synci|rotr|rotrv|ror|rorv)$/) { bad[op]++; where[fn] = 1 }
		}
		END {
			printf "%s: ext=%d ins=%d", b, ok["ext"], ok["ins"]
			n = 0; for (o in bad) { printf " %s=%d", o, bad[o]; n += bad[o] }
			printf " forbidden=%d", n
			if (n) { printf " in"; for (f in where) printf " %s", f }
			printf "\n"
			exit n ? 1 : 0
		}' || bad=1
done
exit $bad
