#!/bin/sh
# SPDX-License-Identifier: MIT
#
# link.sh NAME: $OUT/small/pdtest-NAME, the gate driver (pdtest.c) linked
# statically for qemu-user against $OUT/cores/NAME.a (NAME = picodrive,
# picodrive-base, picodrive-<variant>), like frogbench's qemu binary.
# DRIVER=fmdiff links test/fmdiff.c instead, as $OUT/small/fmdiff-NAME.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
N=$1
D=${DRIVER:-pdtest}
case $D in pdtest|fmdiff) ;; *) echo "link.sh: unknown DRIVER '$D'" >&2; exit 2 ;; esac
A=$OUT/cores/$N.a
[ -f "$A" ] || { echo "no $A" >&2; exit 1; }
build_lrc
mkdir -p "$OUT/small"
T=$(mktemp -d "$OUT/small/link.XXXXXX")
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -Werror -I"$LRINC" -c "$HERE/test/$D.c" -o "$T/$D.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$T/$D" "$T/$D.o" "$A" "$OUT/cores/lrc.a" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
mv -f "$T/$D" "$OUT/small/$D-$N"; rm -rf "$T"
echo "$OUT/small/$D-$N"
