#!/bin/sh
# SPDX-License-Identifier: MIT
#
# audit.sh ELF...
# Device-safety audit for SF2000 Linux SD executables, mirroring the
# frog2k-linux rootfs ELF audit plus an HC15xx instruction check:
#   - ELF type DYN (static PIE), no PT_INTERP;
#   - only R_MIPS_NONE / R_MIPS_REL32 dynamic relocations;
#   - none of the r2 instructions that trap or misbehave on HC15xx
#     (seb, seh, wsbh, synci, rotr, rotrv, which objdump prints as ror and
#     rorv; rdhwr is reported, as it relies on kernel emulation).  Read as
#     release 2: in a program marked mips32 objdump prints them as .word;
#   - no place where the HC15xx can take the result of an ext or ins for
#     another register (tools/extins.py).
# tools/audit-test.sh shows that it sees them.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
TCB=${TCB:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc/bin/mipsel-unknown-linux-uclibc-}
rc=0
for f in "$@"; do
	type=$("${TCB}readelf" -h "$f" | awk '/Type:/ {print $2; exit}')
	[ "$type" = DYN ] || { echo "FAIL $f: ELF type $type"; rc=1; continue; }
	if "${TCB}readelf" -l "$f" | grep -q INTERP; then echo "FAIL $f: PT_INTERP"; rc=1; continue; fi
	if ! "${TCB}readelf" -rW "$f" | awk '/R_MIPS_/ { if ($2 !~ /^0000000[03]$/ || ($3 != "R_MIPS_NONE" && $3 != "R_MIPS_REL32")) bad=1 } END {exit bad}'; then
		echo "FAIL $f: unsupported relocation"; rc=1; continue
	fi
	bad=$("${TCB}objdump" -d -m mips:isa32r2 --no-show-raw-insn "$f" | awk '$2 ~ /^(seb|seh|wsbh|ror|rorv|rotr|rotrv|synci)$/' | wc -l)
	rdhwr=$("${TCB}objdump" -d --no-show-raw-insn "$f" | awk '$2 == "rdhwr"' | wc -l)
	[ "$bad" -eq 0 ] || { echo "FAIL $f: $bad forbidden r2 instructions"; rc=1; continue; }
	x=0; mix=$(python3 "$FROG2000/tools/extins.py" "$f" 2>&1) || x=$?
	case $x:$mix in
	0:*) ;;
	1:*" can give the next instruction "*) echo "$mix"; echo "FAIL $f: a register can go wrong behind an ext or ins"; rc=1; continue ;;
	*) echo "$mix"; echo "FAIL $f: tools/extins.py did not work ($x)"; rc=1; continue ;;
	esac
	echo "ok   $f (rdhwr sites: $rdhwr)"
done
exit $rc
