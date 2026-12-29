#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/cc.sh OUT.o IN.c FLAGS...: compiles a file of the core, with its functions cut into pieces (cut.py) that order.py
# can put anywhere.  ${X}gcc is the compiler, as in cores/common.sh.
set -eu
OUT=$1 IN=$2; shift 2
"${X}gcc" "$@" -ffunction-sections -falign-functions=16 -S "$IN" -o "$OUT.1.s"
python3 "$(dirname "$0")/cut.py" < "$OUT.1.s" > "$OUT.2.s"
"${X}gcc" "$@" -c "$OUT.2.s" -o "$OUT"
rm -f "$OUT.1.s" "$OUT.2.s"
