#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/g9check.sh [OLD [NEW]]
#   G9 gate (patches/0007-frog2000-sound-ring.patch, docs/design.md §7.2): NEW is OLD
#   plus the sample-ring fix and nothing else.  Defaults: OLD
#   gpsp_multicore-base, NEW gpsp_multicore-g9ref (BASELINE core + 0007:
#     VARIANT=g9ref BASE_PATCHES=1 DEFS=-DFROGOS_SOUND_RING \
#       XPATCHES=$PWD/patches/0007-frog2000-sound-ring.patch ./build.sh).
#   Both must show the same splash (compare G1 builds with
#   test/compare-splash.sh instead: test/gate.sh compares the series with
#   g9ref that way).
#   Per ROM (the homebrew, every jsmolka gba-tests ROM, the Frog2000 gate
#   ROMs; the same set as test/hashes.sh), one gbadrv run of each build on
#   CPU (default hc15xx) through qemu-mipsel-gate, from frame 0 for
#   W+N frames (homebrew: 600+1800, the rest 900: the hashes.sh windows),
#   each in its own empty system/save directory:
#     video   the per-frame video hashes (--trace) are identical, frame by
#             frame, and both runs end the same way (exit status, frames);
#     audio   test/audiosub.py: OLD's stream is NEW's with only all-zero
#             stereo frames removed (NEW = OLD + inserted silence);
#     rate    NEW produced samples at the output rate, from the end of
#             the splash on: (frames - SPLASH) * 22050 / GBA_FPS - 256
#             stereo frames (the 512-sample read-out holdback), within
#             +-RATE_TOL (default 8).  SPLASH default 360 (the base's).
#             Silence that is not there, or that was inserted twice, moves
#             the count; together with the audio check (OLD's stream must
#             fit in NEW) this pins how much silence is inserted.  The base
#             fails it on every ROM that ever has sound off.
#   Writes $OUT/gba/g9check/OLD-vs-NEW/result.tsv; exit 0 iff every ROM
#   passes.  JOBS parallel ROMs (default 2).  A second run on the same
#   OLD-vs-NEW is refused (G9CHECK_WAIT=1: waits for the first instead).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/test
. "$HERE/../common.sh"
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
GBAROMS=${GBAROMS:-$FROG2000/build/roms/gba}
GBATESTS=${GBATESTS:-$FROG2000/build/ext/gba-tests}
GATEROMS=${GATEROMS:-$OUT/gba/roms}
CPU=${CPU:-hc15xx}; SPLASH=${SPLASH:-360}; TMO=${TIMEOUT:-900}

# Internal: one ROM -> one TSV line.
if [ "${1:-}" = --one ]; then
	shift; DO=$1; DN=$2; O=$3; ROM=$4; ID=$5; F=$6
	k=$(echo "$ID" | tr / _)
	q() {	# q DRIVER TAG: one run, exit status
		qd=$(mktemp -d "$O/.run.XXXXXX"); qrc=0
		(cd "$qd" && timeout "$TMO" "$QG" -cpu "$CPU" "$1" "$ROM" --warmup=0 --frames="$F" \
			--system="$qd" --save="$qd" --trace="$O/$k.$2.trace" --audio-raw="$O/$k.$2.raw") \
			> "$O/$k.$2.out" 2>&1 || qrc=$?
		rm -rf "$qd"; return $qrc
	}
	ro=0; rn=0
	q "$DO" old || ro=$?
	q "$DN" new || rn=$?
	lo=$(wc -l < "$O/$k.old.trace"); ln=$(wc -l < "$O/$k.new.trace")
	ok=1
	cut -d' ' -f1,2 "$O/$k.new.trace" > "$O/$k.new.v"
	if cut -d' ' -f1,2 "$O/$k.old.trace" | cmp -s - "$O/$k.new.v" && [ "$ro" = "$rn" ]; then
		v="equal(rc=$ro,frames=$lo)"
	else
		v="DIFF(rc=$ro/$rn,frames=$lo/$ln)"; ok=0
	fi
	a=$(python3 -I "$T/audiosub.py" "$O/$k.old.raw" "$O/$k.new.raw") || ok=0
	ns=$(($(stat -c %s "$O/$k.new.raw") / 4))
	if [ "$rn" = 0 ]; then
		# GBA_FPS = 16777216 / (308 * 228 * 4)
		exp=$(awk -v f="$F" -v s="$SPLASH" 'BEGIN { printf "%d", (f - s) * 22050 * 308 * 228 * 4 / 16777216 - 256 }')
		d=$((ns - exp)); [ $d -lt 0 ] && d=$((-d))
		if [ $d -le "${RATE_TOL:-8}" ]; then r="ok($ns~$exp)"; else r="OFF($ns!~$exp)"; ok=0; fi
	else
		r="-(crash)"
	fi
	printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$ID" "$F" "$v" "$r" "$a" "$([ $ok = 1 ] && echo pass || echo FAIL)"
	rm -f "$O/$k".*
	exit 0
fi

OLD=${1:-gpsp_multicore-base}; NEW=${2:-gpsp_multicore-g9ref}
for n in "$OLD" "$NEW"; do
	[ -f "$OUT/cores/$n.a" ] || { echo "g9check.sh: no $OUT/cores/$n.a (build it first)" >&2; exit 2; }
done
"$T/roms/build.sh" "$GATEROMS" > /dev/null
DO=$("$T/build-driver.sh" "$OLD"); DN=$("$T/build-driver.sh" "$NEW")
O=$OUT/gba/g9check/$OLD-vs-$NEW
mkdir -p "$(dirname "$O")"
exec 8>"$O.lock"
# G9CHECK_WAIT=1 (test/gate.sh): wait for a concurrent run instead of failing
if [ "${G9CHECK_WAIT:-0}" = 1 ]; then flock 8; else
	flock -n 8 || { echo "g9check.sh: another run is using $O" >&2; exit 2; }
fi
rm -rf "$O"; mkdir -p "$O"
jobs=$O/jobs; : > "$jobs"
for r in "$GBAROMS"/*.gba; do echo "$r hb/$(basename "$r" .gba) 2400" >> "$jobs"; done
for r in "$GBATESTS"/*/*.gba; do rel=${r#"$GBATESTS"/}; echo "$r gba-tests/${rel%.gba} 900" >> "$jobs"; done
for r in "$GATEROMS"/*.gba; do echo "$r gate/$(basename "$r" .gba) 900" >> "$jobs"; done
# shellcheck disable=SC2016
xargs -P "${JOBS:-2}" -L 1 sh -c 'exec "$0" --one "$@"' "$T/g9check.sh" "$DO" "$DN" "$O" \
	< "$jobs" > "$O/rows"
{
	printf 'rom\tframes\tvideo\trate\taudio\tverdict\n'
	sort "$O/rows"
} > "$O/result.tsv"
rm -f "$O/rows" "$jobs"
column -t -s "$(printf '\t')" "$O/result.tsv" 2>/dev/null || cat "$O/result.tsv"
n=$(($(wc -l < "$O/result.tsv") - 1)); bad=$(grep -c 'FAIL$' "$O/result.tsv" || true)
echo "$O/result.tsv: $n ROMs, $bad fail"
[ "$n" -gt 0 ] && [ "$bad" = 0 ]
