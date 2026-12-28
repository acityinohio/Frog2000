#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/stgate.sh [NEW [REF]]: is every byte of a save state set,
# and do old and new states load?  About a minute, under qemu-user; needs no
# game files (mksnd.py's program in cartridges of several types).
#
#   NEW, REF   archives in $OUT/cores (default gambatte, gambatte-base; build
#              both with build.sh first)
#   mutants:   stmut.sh
# The checks are in stgate.py.  Exit 0 iff all pass.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-gambatte}; REF=${2:-gambatte-base}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
command -v "$QEMU" > /dev/null || { echo "stgate.sh: no $QEMU (tools/fetch.sh --qemu, or set QEMU)" >&2; exit 2; }
D=$OUT/small/stgate-$NEW; rm -rf "${D:?}"; mkdir -p "$D"
build_lrc
${X}gcc $(core_flags O2) -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/sst.c" -o "$D/sst.o"
for a in new:$NEW ref:$REF; do
	${X}g++ $(core_flags O2) -static -no-pie -Wl,--gc-sections -Wl,--wrap=time -o "$D/sst-${a%%:*}" "$D/sst.o" \
		"$OUT/cores/${a#*:}.a" "$OUT/cores/lrc.a" -lm 2>&1 |
		grep -v 'linking abicalls files with non-abicalls' || true
	test -x "$D/sst-${a%%:*}"
done
echo "stgate: $NEW against $REF"
python3 -I "$HERE/test/stgate.py" "$QEMU" "$D"
