#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mixfuzz.sh TREE [CASES] [SEED]
#   Differential fuzz of patch 0021's mixer (test/mixfuzz.c) on the
#   source/soundux.c of a build tree ($TREES/NAME, or a directory), compiled
#   with the shipped flags and run under qemu-user.  With MUT_PATCH set (as
#   test/r5mut.sh does) the patch is applied to a copy of the tree first.
#   Exit 0: no difference; 1: a difference; 2: it could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
T=$1; [ -d "$T" ] || T=$TREES/$1
[ -f "$T/source/soundux.c" ] || { echo "no $T/source/soundux.c" >&2; exit 2; }
D=$(mktemp -d "$OUT/snes/mixfuzz.XXXXXX"); trap 'rm -rf "$D"' EXIT
cp -r "$T/source" "$T/copyright" "$D/"
[ -z "${MUT_PATCH:-}" ] || patch -s -d "$D" -p1 < "$MUT_PATCH" || exit 2
${X}gcc $(core_flags O2) -DSF2000_NOMMU -DLAGFIX -fno-builtin -DFROGOS_MIX_CHECK -DLOAD_FROM_MEMORY -w -I"$D/source" -I"$LRINC" \
	-static -no-pie -o "$D/mixfuzz" "$HERE/test/mixfuzz.c" -lm || exit 2
s=0; "$QEMU" -cpu 24Kc "$D/mixfuzz" "${2:-3000}" "${3:-1}" > "$D/log" 2>&1 || s=$?
grep -v 'calls, 0 diff' "$D/log" | tail -3
[ $s = 0 ] || exit 1
