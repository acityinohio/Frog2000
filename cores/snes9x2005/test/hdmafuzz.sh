#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/hdmafuzz.sh TREE [CASES] [SEED]
#   Differential fuzz of patch 0024's S9xDoHDMA (test/hdmafuzz.c) on the
#   source/dma.c of a build tree ($TREES/NAME, or a directory), compiled
#   with the shipped flags and run under qemu-user.  With MUT_PATCH set (as
#   test/r5mut.sh does) the patch is applied to a copy of the tree first.
#   Exit 0: no difference; 1: a difference; 2: it could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
T=$1; [ -d "$T" ] || T=$TREES/$1
[ -f "$T/source/dma.c" ] || { echo "no $T/source/dma.c" >&2; exit 2; }
D=$(mktemp -d "$OUT/snes/hdmafuzz.XXXXXX"); trap 'rm -rf "$D"' EXIT
cp -r "$T/source" "$T/copyright" "$D/"
[ -z "${MUT_PATCH:-}" ] || patch -s -d "$D" -p1 < "$MUT_PATCH" || exit 2
${X}gcc $(core_flags O2) -DSF2000_NOMMU -DLAGFIX -fno-builtin -DCPU_TRACE -DLOAD_FROM_MEMORY -w -I"$D/source" -I"$LRINC" \
	-static -no-pie -o "$D/hdmafuzz" "$HERE/test/hdmafuzz.c" "$D/source/globals.c" "$D/source/data.c" -Wl,--gc-sections,--unresolved-symbols=ignore-all -lm || exit 2
s=0; "$QEMU" -cpu 24Kc "$D/hdmafuzz" "${2:-20000}" "${3:-1}" > "$D/log" 2>&1 || s=$?
tail -3 "$D/log"
[ $s = 0 ] || exit 1
