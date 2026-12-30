#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/vf3sweep.sh ARCHIVE [ROM_KEY_REGEX]
#   Verifier's dense save-point sweep (state ABI 3).  Where determinism.sh
#   saves at three frames, this saves at every frame of $RANGES for the ROMs
#   whose state is hardest to capture (GSU sessions that span frames, FROM/
#   TO/WITH prefixes, code running in GSU RAM / SRAM, DSP-1, deferred SPC700
#   key-ons), K frames each, and loads every state in a fresh process with
#   the gapped buffer layout (statedet GAP=1).  A row passes when the loaded
#   window equals the saving run's window on video, audio, RAM and state.
#   Needs $OUT/snes/tools/statedet-ARCHIVE (run test/determinism.sh first).
#   Env: RANGES (default "55-75 95-105 295-302"), K (default 20), JOBS (3).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1; RX=${2:-.}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
RANGES=${RANGES:-55-75 95-105 295-302}; K=${K:-20}
B=$OUT/snes/tools/statedet-$A
[ -x "$B" ] || { echo "no $B (run test/determinism.sh $A)" >&2; exit 2; }
D=$OUT/snes/vf3sweep/$A; rm -rf "$D"; mkdir -p "$D"
{
	grep -E '^gsu/(gsu_plot|sfmix) ' "$OUT/snes/roms.list"
	for r in gsuslice gsuprefix gsustate gsustale dsp1state dsp1raster spckeyon sramexec; do echo "gen/$r $OUT/snes/roms/$r.sfc"; done
} | grep -E "^[^ ]*($RX)" > "$D/roms.list"
while read -r key rom; do
	for r in $RANGES; do
		f=${r%-*}; l=${r#*-}
		while [ "$f" -le "$l" ]; do echo "$key $rom $f"; f=$((f + 1)); done
	done
done < "$D/roms.list" |
	QEMU=$QEMU B=$B D=$D K=$K xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)@$2; s=$D/$k.state
		a=$("$QEMU" -cpu 24Kc "$B" save "$1" "$2" "$K" "$s" | sed -n "s/^A //p")
		g=$("$QEMU" -cpu 24Kc "$B" load "$1" "$2" "$K" "$s" 0 1 | sed -n "s/^B //p")
		rm -f "$s"
		if [ -n "$a" ] && [ "$a" = "$g" ]; then echo "PASS $k"; else echo "FAIL $k A[$a] Bg[$g]"; fi > "$D/$k.row"'
cat "$D"/*.row | LC_ALL=C sort -t@ -k1,1 -k2n > "$D/summary.txt"
n=$(wc -l < "$D/summary.txt"); bad=$(grep -c '^FAIL' "$D/summary.txt" || true)
grep '^FAIL' "$D/summary.txt" || true
echo "vf3sweep $A: $n rows, $bad failed"
[ "$bad" = 0 ]
