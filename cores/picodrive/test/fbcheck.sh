#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/fbcheck.sh [NEW [BASE]]
#   The video gate with the real frogbench binaries: runs
#   $OUT/bench/qemu/frogbench-NEW (default picodrive-frog2000) and
#   frogbench-BASE (default picodrive-base) under qemu-user (QEMU/QEMU_CPU,
#   default $WORK's 24Kc, the CPU those binaries are built for) for FRAMES
#   frames (default 1200, --warmup=0) on every ROM (ROMS, or ROMDIR and
#   EXTDIR plus the generated cartridges, as gate.sh), once with
#   "--opt picodrive_sound_rate=32000" and once with "--frog2000" (the Frog2000
#   player's fixed option table, docs/design.md §6.9), and compares frogbench's
#   video_hash.  The audio hashes differ by design (mono FM); gate.sh's A
#   gate compares the audio.  Prints one line per ROM and mode; exit 0 iff
#   every video_hash matches.  JOBS runs at once (default 2).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-picodrive-frog2000}
BASE=${2:-picodrive-base}
FRAMES=${FRAMES:-1200}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}; QEMU_CPU=${QEMU_CPU:-24Kc}
ROMDIR=${ROMDIR:-$FROG2000/build/roms/genesis}
EXTDIR=${EXTDIR:-${FROG2000_EXT:-$FROG2000/build/ext}/md/roms}
W=$OUT/small/pdfb
mkdir -p "$W"
if [ -z "${ROMS:-}" ]; then
	ROMS=$(for d in "$ROMDIR" "$EXTDIR"; do [ -d "$d" ] && find "$d" -maxdepth 1 -type f \( -name '*.bin' -o -name '*.gen' -o -name '*.md' -o -name '*.smd' \); done | sort)
	for g in mkfmrom:fmpan mkfmclip:fmclip mkvidedge:videdge mkstaticrom:static mkcolscroll:colscroll; do
		python3 -I "$HERE/test/${g%%:*}.py" "$W/${g#*:}.bin" > /dev/null
		ROMS="$ROMS $W/${g#*:}.bin"
	done
fi
echo "fbcheck: $NEW vs $BASE frames=$FRAMES qemu -cpu $QEMU_CPU roms=$(echo $ROMS | wc -w)"
# one job per ROM, mode and binary
for r in $ROMS; do
	b=$(basename "$r"); b=${b%.*}
	for m in opt frog2000; do
		for n in "$BASE" "$NEW"; do
			echo "$r $b $m $n"
		done
	done
done | xargs -P "${JOBS:-2}" -L1 sh -c '
	# fixed arguments first, then xargs appends the job line: ROM NAME MODE BIN
	q=$0; cpu=$1; bin=$2; frames=$3; w=$4; r=$5; b=$6; m=$7; n=$8
	if [ "$m" = opt ]; then a="--opt picodrive_sound_rate=32000"; else a=--frog2000; fi
	rm -f "$w/$b.$m.$n.out"
	"$q" -cpu "$cpu" "$bin/frogbench-$n" "$r" --warmup=0 --frames="$frames" $a > "$w/$b.$m.$n.out" 2>&1 ||
		echo "run failed" >> "$w/$b.$m.$n.out"
' "$QEMU" "$QEMU_CPU" "$OUT/bench/qemu" "$FRAMES" "$W"
fail=0
for r in $ROMS; do
	b=$(basename "$r"); b=${b%.*}
	for m in opt frog2000; do
		vb=$(sed -n 's/.*video_hash=\([0-9a-f]*\).*/\1/p' "$W/$b.$m.$BASE.out")
		vn=$(sed -n 's/.*video_hash=\([0-9a-f]*\).*/\1/p' "$W/$b.$m.$NEW.out")
		if [ -n "$vb" ] && [ "$vb" = "$vn" ]; then
			echo "PASS $b ($m): video_hash=$vn both"
		else
			echo "FAIL $b ($m): video_hash base=${vb:-none} new=${vn:-none} $(grep -h 'run failed' "$W/$b.$m.$BASE.out" "$W/$b.$m.$NEW.out" | head -1)"
			fail=1
		fi
	done
done
if [ $fail = 0 ]; then echo "FBCHECK PASS"; else echo "FBCHECK FAIL"; fi
exit $fail
