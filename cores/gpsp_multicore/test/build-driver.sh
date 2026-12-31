#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/build-driver.sh NAME [ARCHIVE]
#   Links test/gbadrv.c (qemu-user test driver: frame dumps, per-frame
#   traces, splash-aware hashing) against $OUT/cores/NAME.a, or ARCHIVE, and
#   $OUT/cores/lrc.a, like link-frogbench.sh's qemu binary.
#   Output: $OUT/gba/drv/gbadrv-NAME (rebuilt only when an input is newer).
set -eu
NAME=$1
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=${2:-$OUT/cores/$NAME.a}
[ -f "$A" ] || { echo "no $A: run cores/gpsp_multicore/build.sh first" >&2; exit 1; }
D=$OUT/gba/drv; mkdir -p "$D"
B=$D/gbadrv-$NAME
if [ -x "$B" ] && [ "$B" -nt "$A" ] && [ "$B" -nt "$HERE/test/gbadrv.c" ] &&
   [ "$B" -nt "$HERE/../../tools/qemu-hc15xx/plugins/extins.h" ]; then
	echo "$B"; exit 0
fi
LOCK=$OUT/cores/.gpsp_multicore-link.lock
exec 9>"$LOCK"; flock 9; build_lrc; exec 9>&-
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/gbadrv.c" -o "$B.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$B.tmp" "$B.o" "$A" "$OUT/cores/lrc.a" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
rm -f "$B.o"; mv -f "$B.tmp" "$B"
echo "$B"
