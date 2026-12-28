#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/crossload.sh SAVER LOADER...
#   Save states move between builds of the same state ABI (the player keys
#   a state by core and core_abi, not by build flags).  For every ROM of
#   the determinism set and every save point F in $POINTS, the SAVER
#   archive's statedet writes the state at F and hashes frames F..F+K-1
#   (A); each LOADER archive's statedet loads that state in a fresh process
#   with the gapped buffer layout (statedet GAP=1) and hashes the same
#   window (X).  A row PASSes when X == A on video, audio and RAM (the
#   state hash is not compared: builds may differ in derived-only bytes).
#   ROMs: the list of SAVER's last determinism.sh run.  Needs the statedet
#   binaries of test/determinism.sh ($OUT/snes/tools/statedet-<archive>):
#   run determinism.sh on each archive first.  Env: POINTS ("61 100 300"),
#   K (60), QEMU.
#   Exit 1 on any failed row.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 2 ] || { echo "usage: crossload.sh SAVER LOADER..." >&2; exit 2; }
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
POINTS=${POINTS:-61 100 300}; K=${K:-60}
SAVER=$1; shift
T=$OUT/snes/tools
for a in "$SAVER" "$@"; do
	[ -x "$T/statedet-$a" ] || { echo "no $T/statedet-$a (run test/determinism.sh $a)" >&2; exit 2; }
done
L=$OUT/snes/determinism/$SAVER/roms.list
[ -s "$L" ] || { echo "no $L (run test/determinism.sh $SAVER)" >&2; exit 2; }
S=$(mktemp); trap 'rm -f "$S"' EXIT
bad=0; n=0
while read -r key rom; do
	for F in $POINTS; do
		a=$("$QEMU" -cpu 24Kc "$T/statedet-$SAVER" save "$rom" "$F" "$K" "$S" </dev/null | sed -n 's/^A \(v=[^ ]* a=[^ ]* m=[^ ]*\).*/\1/p')
		for ld in "$@"; do
			x=$("$QEMU" -cpu 24Kc "$T/statedet-$ld" load "$rom" "$F" "$K" "$S" 0 1 </dev/null | sed -n 's/^B \(v=[^ ]* a=[^ ]* m=[^ ]*\).*/\1/p')
			n=$((n + 1))
			if [ -n "$a" ] && [ "$x" = "$a" ]; then r=PASS; else r=FAIL; bad=$((bad + 1)); fi
			echo "$r $key@$F $SAVER -> $ld  A[$a] X[$x]"
		done
	done
done < "$L"
echo "crossload $SAVER -> $*: $n rows, $bad failed"
[ $bad = 0 ]
