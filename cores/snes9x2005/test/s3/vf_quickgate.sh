#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/s3/vf_quickgate.sh NAME...   (verifier's extra gate for patch 0005)
#   Video/audio hashes of frogbench builds on a renderer-heavy ROM set:
#   the 8 mix ROMs of test/s3/mixhash.sh (ppumix seeds 1-8), EXTRA further
#   ppumix seeds (default 9-24; odd seeds --full) and the three homebrew
#   bench ROMs plus a few PeterLemon PPU tests (tile flips, windows, Mode 7,
#   colour math).  Window --warmup=0 --frames=$FRAMES (default 1200).
#   ROMs are generated into $OUT/snes/v3r/roms (scratch, never the repo).
#   Output: $OUT/snes/v3r/qg/<NAME>.txt in test/hashes.sh format; compare
#   two with test/compare.sh PATH_A PATH_B.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
FRAMES=${FRAMES:-1200}
EXTRA=${EXTRA:-$(seq 9 24)}
[ $# -ge 1 ] || { echo "usage: vf_quickgate.sh NAME..." >&2; exit 2; }
R=$OUT/snes/v3r/roms; L=$OUT/snes/v3r/qg.list; mkdir -p "$R" "$OUT/snes/v3r/qg"
: > "$L.tmp"
for s in 1 2 3 4 5 6 7 8 $EXTRA; do
	if [ "$s" -le 4 ] || { [ "$s" -gt 8 ] && [ $((s % 2)) = 0 ]; }; then n=ppumix-$s; f=; else n=ppumix-${s}f; f=--full; fi
	[ -f "$R/$n.sfc" ] || python3 -I "$HERE/test/s3/ppumix.py" "$R/$n.sfc" --seed "$s" $f >/dev/null
	echo "mix/$n $R/$n.sfc" >> "$L.tmp"
done
for k in homebrew/gothicvania homebrew/kannagi_mode7 homebrew/moonbase_m7test \
	pl/PPU/BGMAP/8x8/8BPP/TileFlip/8x8BGMapTileFlip pl/PPU/Window/WindowMultiHDMA/WindowMultiHDMA \
	pl/PPU/Blend/HiColor/HiColor3840/HiColor3840 pl/PPU/Rings/Rings pl/PPU/Mode7/RotZoom/RotZoom \
	pl/PPU/BGMAP/8x8/8BPP/64x64/8x8BGMap8BPP64x64; do
	awk -v k="$k" '$1 == k' "$OUT/snes/roms.list" >> "$L.tmp"
done
mv "$L.tmp" "$L"
rc=0
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; rc=2; continue; }
	W=$OUT/snes/v3r/qg/$NAME.d; rm -rf "$W"; mkdir -p "$W"
	t0=$(date +%s)
	awk -v f="$FRAMES" '{print $1, $2, 0, f}' "$L" |
	QEMU=$QEMU BIN=$BIN W=$W xargs -P"${JOBS:-2}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		timeout "${TIMEOUT:-1200}" "$QEMU" -cpu 24Kc "$BIN" "$1" --warmup="$2" --frames="$3" \
			> "$W/$k.out" 2> "$W/$k.err"; s=$?
		h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
		af=$(sed -n "s/^warmup=.* audio_frames=\([0-9]*\)$/\1/p" "$W/$k.out")
		if [ $s = 0 ] && [ -n "$h" ]; then echo "$0 $h $af ok"
		else echo "$0 - - - FAIL:exit=$s"; fi > "$W/$k.row"'
	T=$OUT/snes/v3r/qg/$NAME.txt
	{
		echo "# snes9x2005 verifier quick gate name=$NAME bin=$BIN"
		echo "# window warmup=0 frames=$FRAMES roms=$(wc -l < "$L") qemu=-cpu24Kc"
		cat "$W"/*.row | LC_ALL=C sort
	} > "$T.tmp" && mv "$T.tmp" "$T"
	n=$(grep -vc '^#' "$T"); bad=$(grep -v '^#' "$T" | grep -vc ' ok$' || true)
	echo "$NAME: $n ROMs, $bad failed, $(( $(date +%s) - t0 )) s -> $T"
	[ "$bad" = 0 ] || { grep -v '^#' "$T" | grep -v ' ok$' >&2; rc=1; }
done
exit $rc
