#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/speed.sh [NEW [BASE]]
#   Cost per frame of the frogbench binaries $OUT/bench/qemu/frogbench-NEW
#   (default picodrive-frog2000) and frogbench-BASE (default picodrive-base)
#   on every Genesis ROM (ROMS / ROMDIR as in gate.sh), with
#   picodrive_sound_rate=32000.  Uses tools/qbench.sh (qemu-user,
#   cache plugin set to the SF2000's 32 KiB 2-way 32-byte-line I and D
#   caches; WARMUP frames excluded, FRAMES measured) and prints
#   insns/frame, D and I misses/frame and the device cost model
#     cycles = 2.6 * insns + 147 * Dmiss + 25 * Imiss
#   for both, with NEW's change in percent, and whether the two runs'
#   output hashes (qbench's uninstrumented hash run) agree.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-picodrive-frog2000}
BASE=${2:-picodrive-base}
export QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel} QEMU_CPU=${QEMU_CPU:-24Kc}
export PLUG=${PLUG:-$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
export WARMUP=${WARMUP:-300} FRAMES=${FRAMES:-1200}
ROMDIR=${ROMDIR:-$FROG2000/build/roms/genesis}
if [ -z "${ROMS:-}" ]; then
	ROMS=$(find "$ROMDIR" -maxdepth 1 -type f \( -name '*.bin' -o -name '*.gen' -o -name '*.md' -o -name '*.smd' \) | sort)
fi
T=$(mktemp -d "$OUT/small/pdspeed.XXXXXX")
trap 'rm -rf "$T"' EXIT

echo "speed: warmup=$WARMUP frames=$FRAMES rate=32000 model: cycles = 2.6*insns + 147*Dmiss + 25*Imiss"
for r in $ROMS; do
	b=$(basename "$r"); b=${b%.*}
	for n in "$BASE" "$NEW"; do
		"$FROG2000/tools/qbench.sh" "$OUT/bench/qemu/frogbench-$n" "$r" --opt picodrive_sound_rate=32000 > "$T/$b.$n" &
	done
	wait
	for n in "$BASE" "$NEW"; do
		head -1 "$T/$b.$n" | tr ' ' '\n' | sed -n 's/^\(insns\|dmiss\|imiss\)\/frame=/\1 /p' > "$T/$b.$n.kv"
	done
	hb=$(sed -n 2p "$T/$b.$BASE" | grep -o 'video_hash=[0-9a-f]* audio_hash=[0-9a-f]*' || true)
	hn=$(sed -n 2p "$T/$b.$NEW" | grep -o 'video_hash=[0-9a-f]* audio_hash=[0-9a-f]*' || true)
	vs=$( [ "${hb%% *}" = "${hn%% *}" ] && echo same || echo DIFFERENT )
	awk -v b="$b" -v nb="$BASE" -v nn="$NEW" -v vs="$vs" '
		FNR == 1 { f++ } { v[f, $1] = $2 }
		END {
			for (i = 1; i <= 2; i++) c[i] = 2.6 * v[i, "insns"] + 147 * v[i, "dmiss"] + 25 * v[i, "imiss"]
			printf "%-26s %-16s insns/f=%8d dmiss/f=%5d imiss/f=%5d model_cycles/f=%9.0f\n", b, nb, v[1, "insns"], v[1, "dmiss"], v[1, "imiss"], c[1]
			printf "%-26s %-16s insns/f=%8d dmiss/f=%5d imiss/f=%5d model_cycles/f=%9.0f\n", b, nn, v[2, "insns"], v[2, "dmiss"], v[2, "imiss"], c[2]
			printf "%-26s change: insns %+.1f%%  model cycles %+.1f%%  video hash %s\n", b,
				100 * (v[2, "insns"] / v[1, "insns"] - 1), 100 * (c[2] / c[1] - 1), vs
		}' "$T/$b.$BASE.kv" "$T/$b.$NEW.kv"
done
