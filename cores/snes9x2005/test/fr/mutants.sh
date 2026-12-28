#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fr/mutants.sh [ID...]
#   Mutation check of the compositor's exactness harness: each
#   test/fr/mut/ID.py (or, for 0035 and 0036, test/fr/raremut.py and
#   moremut.py with that name) edits
#   copies of the series' source/fr_engine.c, fr_rare.c, fr_draw.h, fr_journal.c,
#   ppu.h, ppu.c, dma.c, gfx.c and m7_span.S (argv[1] is fr_engine.c, the others are
#   beside it; taken from the tree of the FR_DIFF build $TREES/snes9x2005-
#   ${MUTREF:-frdz}, which must be built from the current series; the edit
#   must change something); the mutant is built as VARIANT=frm-ID with -DFR_ENGINE
#   -DFR_M2 -DFR_M7 -DFR_M7M -DFR_SOBJ -DFR_DIFF -DFR_FUZZ=1 (0036: FR_EVFUZZ=4 for FR_FUZZ) and test/fr/frdiff.sh runs it (FRAMES default 120
#   here; FR_MIX default 64; FR_WORKLOADS as there).  A mutant is CAUGHT when frdiff fails (a
#   mismatch, a crash, a run without report) or the build fails.  The
#   mutant binaries and archive are deleted afterwards; the logs stay in
#   $OUT/snes/fr/mut/ID/.  Prints one line per mutant and a total; exit 1
#   if any is MISSED.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
M=$HERE/test/fr/mut
[ $# -ge 1 ] || set -- $(cd "$M" && ls m*.py | sed 's/\.py$//') $(python3 -I "$HERE/test/fr/raremut.py" --list) $(python3 -I "$HERE/test/fr/moremut.py" --list)
export FRAMES=${FRAMES:-120}
export FR_MIX=${FR_MIX:-64}   # m19, m20, m28 need the sequence-fuzz ROMs
DEFS="-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DM7_ASM -DFR_ENGINE -DFR_M2 -DFR_M7 -DFR_M7M -DFR_SOBJ -DFR_DIFF -DFR_FUZZ=1"   # r12: FR_M2, FR_M7, FR_M7M, FR_SOBJ (shipped)
MORE=" $(python3 -I "$HERE/test/fr/moremut.py" --list) "
caught=0; missed=0
for id in "$@"; do
	W=$OUT/snes/fr/mut/$id; rm -rf "$W"; mkdir -p "$W/a/source" "$W/b/source"
	mm=raremut.py; D=$DEFS; case $MORE in *" $id "*) mm=moremut.py; D="${DEFS%-DFR_FUZZ=1}-DFR_EVFUZZ=4" ;; esac
	REF=$TREES/snes9x2005-${MUTREF:-frdz}/source
	for f in fr_engine.c fr_rare.c fr_draw.h fr_journal.c ppu.h ppu.c dma.c gfx.c m7_span.S; do
		cp "$REF/$f" "$W/a/source/$f"; cp "$REF/$f" "$W/b/source/$f"
	done
	{ if [ -f "$M/$id.py" ]; then python3 -I "$M/$id.py" "$W/b/source/fr_engine.c"; else python3 -I "$HERE/test/fr/$mm" "$W/b/source" "$id"; fi; } || { echo "$id: edit failed"; missed=$((missed + 1)); continue; }
	diff -r "$W/a/source" "$W/b/source" > /dev/null && { echo "$id: edit changed nothing"; missed=$((missed + 1)); continue; }
	(cd "$W" && diff -ruN a/source b/source > mut.patch) || true
	if ! (cd "$HERE" && VARIANT=frm-$id ORDER= EXTRA_PATCHES="$W/mut.patch" DEFS="$D" ./build.sh > "$W/build.log" 2>&1); then
		echo "$id: CAUGHT (build fails)"; caught=$((caught + 1)); continue
	fi
	if sh "$HERE/test/fr/frdiff.sh" "frm-$id" "$W/run" > "$W/frdiff.txt" 2>&1; then
		echo "$id: MISSED ($(head -1 "$W/frdiff.txt"))"; missed=$((missed + 1))
	else
		echo "$id: CAUGHT ($(head -2 "$W/frdiff.txt" | tr '\n' ' '))"; caught=$((caught + 1))
	fi
	rm -f "$OUT/bench/qemu/frogbench-snes9x2005-frm-$id" "$OUT/bench/device/frogbench-snes9x2005-frm-$id" "$OUT/cores/snes9x2005-frm-$id".*
	rm -rf "$TREES/snes9x2005-frm-$id" "$W/run"
done
echo "mutants: $caught caught, $missed missed"
[ $missed = 0 ]
