#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/audit-r2.sh [ELF...]
#   Default ELF: the shipped device frogbench,
#   $OUT/bench/device/frogbench-snes9x2005-frog2000.  Exits 2 (checks nothing)
#   if an ELF does not exist, so a missing build cannot pass.
#   HC15xx instruction audit beside tools/audit.sh: also rdhwr and words
#   that are no instruction.  gsu_core.S (patch 0002) assembles regions under
#   ".set mips32r2" for ext/ins, so a generator change could put a trapping
#   instruction there unseen.  This script disassembles with
#   -m mips:isa32r2 and fails on seb, seh, wsbh, rotr/rotrv (printed ror/rorv),
#   synci and rdhwr, and on any ".word" left in executable code; ext/ins are
#   only counted: tools/audit.sh looks whether one stands in a bad place.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 1 ] || set -- "$OUT/bench/device/frogbench-snes9x2005-frog2000"
for f in "$@"; do
	[ -f "$f" ] || { echo "audit-r2.sh: no such file: $f" >&2; exit 2; }
done
TCB=${TCB:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-}
rc=0
for f in "$@"; do
	d=$("${TCB}objdump" -d -m mips:isa32r2 --no-show-raw-insn "$f")
	bad=$(echo "$d" | awk '$2 ~ /^(seb|seh|wsbh|ror|rorv|rotr|rotrv|synci|rdhwr)$/ {print $2}' | sort | uniq -c | tr -s ' \n' ' ')
	words=$(echo "$d" | awk '$2 == ".word"' | wc -l)
	extins=$(echo "$d" | awk '$2 == "ext" || $2 == "ins"' | wc -l)
	if [ -n "$bad" ] || [ "$words" -ne 0 ]; then
		echo "FAIL $f: forbidden:${bad:- none} .word-in-text=$words"; rc=1
	else
		echo "ok   $f (ext/ins: $extins)"
	fi
done
exit $rc
