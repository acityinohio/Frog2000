#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/objfuzz.sh TREE [FRAMES] [KEY_REGEX]
#   Patch 0023's skipped S9xSetupOBJ against the original: builds the series
#   with the shipped defines plus -DFR_DIFF -DFR_FUZZ=1 (and MUT_PATCH, if
#   set) and runs ROMs with sprites.  Every call compares the fast path with
#   the original on the game's OAM, on a random OAM, and on eight copies of
#   that with one field changed (or only fields that S9xSetupOBJ does not
#   read).  TREE is accepted for r5mut.sh and not used: the source comes from
#   the series.  Exit 0: no difference; 1: a difference; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
N=${2:-120}; RX=${3:-gen/fixedcolour-v0|gen/flushdefer-v0|homebrew/}
D=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
V=objfuzz; L=$OUT/snes/objfuzz.log; mkdir -p "$OUT/snes"
VARIANT=$V DEFS="$D -DFR_DIFF -DFR_FUZZ=1" EXTRA_PATCHES="${MUT_PATCH:-}" ORDER= sh "$HERE/build.sh" > "$L" 2>&1 || { tail -3 "$L" >&2; exit 2; }
B=$OUT/bench/qemu/frogbench-snes9x2005-$V; : > "$L"
grep -hE "^[^ ]*($RX)" "$OUT/snes/genroms.list" "$OUT/snes/roms.list" | while read -r k r; do
	"$QEMU" -cpu 24Kc "$B" "$r" --warmup=0 --frames="$N" 2>&1 | grep -a 'SetupOBJ checks' | sed "s|^|$k |" >> "$L" || echo "$k no report" >> "$L"
done
[ -s "$L" ] || exit 2
awk '{for (i = 1; i <= NF; i++) if ($i == "checks") n += $(i + 1); if ($NF != 0) {bad++; w = w " " $1}} END {printf "objfuzz: %d checks, %d ROMs with differences%s\n", n, bad, w; exit bad ? 1 : 0}' "$L"
