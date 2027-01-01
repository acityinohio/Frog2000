#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/cc.sh OUT.o IN FLAGS...: compiles a file of the core for a program with an order.  A file in C gets shorter
# ways to its functions and small variables (near.py) and is cut into pieces (cut.py), as cc.sh of
# cores/frog2000-snes does it.  cpu_mips.S and z80_mips.S, which their scripts wrote, get their pieces where PLACES
# has them (block.py).  All files of a program go through it or none.  ${X}gcc is the compiler, as in
# cores/common.sh.  KEEP=FOLDER keeps what the compiler wrote, NAME.1.s, and what came of it, NAME.2.s, for
# test/same_code.py.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd) OUT=$1 IN=$2; shift 2
case $IN in
*.S)	n=$(basename "$IN" .S)
	python3 "$HERE/block.py" "$n" "$PLACES" < "$IN" > "$OUT.2.S"
	"${X}gcc" "$@" -c "$OUT.2.S" -o "$OUT"
	rm -f "$OUT.2.S" ;;
*)	"${X}gcc" "$@" -ffunction-sections -falign-functions=4 -S "$IN" -o "$OUT.1.s"
	python3 "$HERE/shared.py" near.py < "$OUT.1.s" > "$OUT.3.s"
	python3 "$HERE/shared.py" cut.py < "$OUT.3.s" > "$OUT.2.s"
	"${X}gcc" "$@" -c "$OUT.2.s" -o "$OUT"
	[ -z "${KEEP:-}" ] || cp "$OUT.1.s" "$OUT.2.s" "$KEEP"
	rm -f "$OUT".[123].s ;;
esac
