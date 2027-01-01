#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/cc.sh OUT.o IN.c FLAGS...: compiles a file of the core for a program with an order.  It gets shorter
# ways to its functions and small variables (near.py) and is cut into pieces (cut.py), as cc.sh of
# cores/frog2000-snes does it.  cpu_mips.py puts the pieces of the processor where PLACES has them by itself.
# All files of a program go through it or none.  ${X}gcc is the compiler, as in cores/common.sh.  KEEP=FOLDER keeps what the compiler wrote, NAME.1.s, and what came of it, NAME.2.s, for
# test/same_code.py.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd) OUT=$1 IN=$2; shift 2
"${X}gcc" "$@" -ffunction-sections -falign-functions=4 -S "$IN" -o "$OUT.1.s"
python3 "$HERE/shared.py" near.py < "$OUT.1.s" > "$OUT.3.s"
python3 "$HERE/shared.py" cut.py < "$OUT.3.s" > "$OUT.2.s"
"${X}gcc" "$@" -c "$OUT.2.s" -o "$OUT"
[ -z "${KEEP:-}" ] || cp "$OUT.1.s" "$OUT.2.s" "$KEEP"
rm -f "$OUT".[123].s
