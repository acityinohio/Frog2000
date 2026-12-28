#!/bin/sh
# SPDX-License-Identifier: MIT
# test/fr/pairops.sh [FR_ENGINE.C]: host check of fr_op2 (0029, two pixels in one word) against fr_op on both halves:
# all pairs of field values at every field position, random other bits (36.9 million cases, seconds).  The function is
# taken from the patched source (default: the tree of the last ./build.sh).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd); . "$HERE/../common.sh"
SRC=${1:-$TREES/snes9x2005/source/fr_engine.c}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
awk '/^#define FR_PH /{print} /^static FR_AI uint32_t fr_op2\(/{p=1} p{print} p&&/^}/{exit}' "$SRC" > "$T/op2.inc"
grep -q FR_PH "$T/op2.inc" && grep -q 'fr_op2(uint32_t op' "$T/op2.inc"
cc -O2 -w -I"$T" -o "$T/pairops" "$HERE/test/fr/pairops.c"
"$T/pairops"
