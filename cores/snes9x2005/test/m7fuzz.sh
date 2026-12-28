#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/m7fuzz.sh [TREE] [CASES] [SEED]
#   Differential test of the Mode 7 asm span loops (patch 0008, -DM7_ASM):
#   builds test/m7fuzz.c with m7_span.S and the M7 code extracted from the
#   patched gfx.c/gfx.h of TREE (a directory, or a name under $OUT/trees;
#   default $OUT/trees/snes9x2005), runs it
#   under qemu-user for CASES random spans (default 200000).
#   Output: $OUT/snes/m7fuzz/<tree>.txt; exit 1 on any mismatch.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
TREE=${1:-$OUT/trees/snes9x2005}; N=${2:-200000}; SEED=${3:-1}
case $TREE in */*) ;; *) TREE=$OUT/trees/$TREE ;; esac
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
S=$TREE/source
W=$OUT/snes/m7fuzz/$(basename "$TREE").d; rm -rf "$W"; mkdir -p "$W"
{
	awk '/^static INLINE uint16_t COLOR_ADD\(/,/^}/' "$S/gfx.h"
	awk '/^#define CLIP_10_BIT_SIGNED/{p=1} p{print; if ($0 !~ /\\$/) exit}' "$S/gfx.c"
	awk '/^#define M7_LOOPS\(/{p=1} p{print; if ($0 !~ /\\$/) exit}' "$S/gfx.c"
	awk '/^struct m7span$/{p=1} p{print} p && /^#endif/{exit}' "$S/gfx.c"
} > "$W/m7fuzz_ext.h"
grep -q 'm7_span_run' "$W/m7fuzz_ext.h" || { echo "no m7_span_run in $S/gfx.c (patch 0008 not applied?)" >&2; exit 2; }
${X}gcc -O2 -march=mips32 -msoft-float -static -DM7_ASM -I"$W" -o "$W/m7fuzz" \
	"$HERE/test/m7fuzz.c" "$S/m7_span.S"
"$QEMU" -cpu 24Kc "$W/m7fuzz" "$N" "$SEED" | tee "$W/out.txt"
mkdir -p "$OUT/snes/m7fuzz"; cp "$W/out.txt" "$OUT/snes/m7fuzz/$(basename "$TREE").txt"
grep -q 'mismatches=0$' "$W/out.txt"
