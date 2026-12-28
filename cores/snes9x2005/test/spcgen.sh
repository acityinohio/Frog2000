#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/spcgen.sh TREE [CASES] [SEED] [OPCODE]
#   Differential fuzz of patch 0025's asm SPC700 replay (test/spcgen.c) on
#   the source/spc_asm.S of a build tree ($TREES/NAME, or a directory), compiled
#   with the shipped flags and run under qemu-user.  With MUT_PATCH set (as
#   test/r5mut.sh does) the patch is applied to a copy of the tree first.
#   Exit 0: no difference; 1: a difference; 2: it could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
T=$1; [ -d "$T" ] || T=$TREES/$1
[ -f "$T/source/spc_asm.S" ] || { echo "no $T/source/spc_asm.S" >&2; exit 2; }
D=$(mktemp -d "$OUT/snes/spcgen.XXXXXX"); trap 'rm -rf "$D"' EXIT
cp -r "$T/source" "$T/copyright" "$D/"
[ -z "${MUT_PATCH:-}" ] || patch -s -d "$D" -p1 < "$MUT_PATCH" || exit 2
${X}gcc $(core_flags O2) -DSF2000_NOMMU -DLAGFIX -fno-builtin -DSPC_CATCHUP -DFROGOS_SPC_ASM -DLOAD_FROM_MEMORY -w -I"$D/source" -I"$LRINC" \
	-static -no-pie -o "$D/spcgen" "$HERE/test/spcgen.c" "$HERE/test/spcgen_ref.c" "$D/source/spc_catchup.c" "$D/source/spc_asm.S" "$D/source/spc700.c" "$D/source/globals.c" "$D/source/data.c" -Wl,--gc-sections,--unresolved-symbols=ignore-all -lm || exit 2
s=0; "$QEMU" -cpu 24Kc "$D/spcgen" "${2:-20000}" "${3:-1}" ${4:-} > "$D/log" 2>&1 || s=$?
tail -3 "$D/log"
[ $s = 0 ] || exit 1
