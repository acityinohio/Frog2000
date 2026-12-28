#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fr/frdiff.sh NAME [OUTDIR]
#   Exactness run of the line compositor (patch 0016, source/fr_engine.c):
#   NAME is a build.sh variant made with -DFR_ENGINE -DFR_DIFF (and, for the
#   register fuzzer, -DFR_FUZZ=1), e.g.
#     VARIANT=frdiff DEFS="$FROG2000_DEFS -DFR_ENGINE -DFR_DIFF -DFR_FUZZ=1" ./build.sh
#   Every range the compositor covers is drawn by both engines from the same
#   state (alternating order) and compared: screen rows, PPU, IPPU, GFX, the
#   tile-cache flags; the fuzzer adds trials on randomised registers against
#   a nested reference render.  ROMs: $OUT/snes/roms.list (test/roms.sh),
#   $OUT/snes/genroms.list (test/genroms.sh, regenerated) and, if set,
#   FR_WORKLOADS, a file of "KEY WARMUP FRAMES PAD STATE ROM" rows (PAD and
#   STATE "-" for none; private games and save states stay out of the repo).
#   FR_MIX=N adds N generated PPU mix ROMs (test/s3/ppumix.py seeds 1..N,
#   the even ones --full: hi-res, interlace, modes 5/6 too), made on first
#   use in $OUT/snes/fr/mix/: every frame a new random register set-up
#   (modes 0-7, windows, colour math, mosaic, scrolls), HDMA rewriting
#   colour math, windows, layers and BG1 scroll on random line runs, and
#   DMA of new VRAM, CGRAM and OAM data (the plan's H4 sequence fuzz,
#   through the emulator's own register writes and flushes).
#   FRAMES (default 300) per ROM unless the row says; JOBS (default 4).
#   Prints one summary line; exit 1 on any mismatch, crash or run without a
#   diff report.  With -DFR_SOBJ (r12) every S9xSetupOBJ call also runs the
#   fast path and the original on the same OAM and compares the results
#   (and a fuzzed OAM per call with FR_FUZZ); any difference fails.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
N=$1; OD=${2:-$OUT/snes/fr/$N.d}; F=${FRAMES:-300}
BIN=$OUT/bench/qemu/frogbench-snes9x2005-$N
[ -x "$BIN" ] || { echo "no $BIN (build the variant)" >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || sh "$HERE/test/roms.sh" > /dev/null
sh "$HERE/test/genroms.sh" > /dev/null
rm -rf "$OD"; mkdir -p "$OD"
{
	cat "$OUT/snes/roms.list" "$OUT/snes/genroms.list" | while read -r key rom; do
		echo "$QEMU -cpu 24Kc $BIN $rom --warmup=0 --frames=$F > $OD/$(echo "$key" | tr / _).txt 2>&1"
	done
	if [ -n "${FR_MIX:-}" ]; then
		mkdir -p "$OUT/snes/fr/mix"
		i=1
		while [ $i -le "$FR_MIX" ]; do
			f=; [ $((i % 2)) = 0 ] && f=--full
			r=$OUT/snes/fr/mix/ppumix-$i.sfc
			[ -f "$r" ] || python3 -I "$HERE/test/s3/ppumix.py" "$r" --seed "$i" $f > /dev/null
			echo "$QEMU -cpu 24Kc $BIN $r --warmup=0 --frames=$F > $OD/mix_$i.txt 2>&1"
			i=$((i + 1))
		done
	fi
	[ -n "${FR_WORKLOADS:-}" ] && grep -v '^#' "$FR_WORKLOADS" | while read -r key skip n pad st rom; do
		ex=; [ "$pad" = - ] || ex="--pad=$pad"; [ "$st" = - ] || ex="$ex --state=$st"
		echo "$QEMU -cpu 24Kc $BIN $rom --warmup=$skip --frames=$n $ex > $OD/w_$key.txt 2>&1"
	done
	true
} > "$OD/.cmds"
xargs -P"${JOBS:-4}" -d '\n' -n1 sh -c < "$OD/.cmds" || true
runs=$(ls "$OD"/*.txt | wc -l)
sum=$(grep -h 'diff bands' "$OD"/*.txt | awk '{b+=$4; l+=$6; bb+=$11; st+=$17+$21} END {print b+0, l+0, bb+0, st+0}')
fz=$(grep -h 'fuzz trials' "$OD"/*.txt | awk '{t+=$4; r+=$8} END {print t+0, r+0}')
crash=$(grep -l 'Segmentation\|uncaught\|Aborted' "$OD"/*.txt | wc -l)
norep=$(grep -L 'diff bands' "$OD"/*.txt | wc -l)
# r12: builds with -DFR_SOBJ also check the S9xSetupOBJ fast path against the original (and on fuzzed OAM)
sob=$(grep -h 'SetupOBJ checks' "$OD"/*.txt | awk '{n+=$5; f+=substr($7, 1, length($7) - 2); b+=$NF} END {print n+0, f+0, b+0}')
# 0036: ranges drawn in one go over the journal against the same ranges one by one (FR_EVFUZZ: and random journals)
more=$(grep -h '^more: tried' "$OD"/*.txt | awk '{b+=$NF} END {print b+0}'); jour=$(grep -h '^more: random' "$OD"/*.txt | awk '{n+=$NF} END {print n+0}')
set -- $sum $fz $sob
echo "frdiff $N: $runs runs; $1 ranges ($2 lines) compared, bad ranges $3, bad state or tile-cache rule $4; fuzz $5 trials, $6 compared; SetupOBJ checks $7 (fuzz $8), bad $9; over the journal: bad $more, random journals $jour; crashes $crash, runs without report $norep"
grep -h -m1 MISMATCH "$OD"/*.txt | head -3
[ "$3" = 0 ] && [ "$4" = 0 ] && [ "$9" = 0 ] && [ "$more" = 0 ] && [ "$crash" = 0 ] && [ "$norep" = 0 ]
