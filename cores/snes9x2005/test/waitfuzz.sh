#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/waitfuzz.sh [FROM TO [NAME]]
#   Random waiting loops (test/waitfuzz.py, seeds FROM..TO, 1 100) for patch 0033: picture and sound of the build NAME (snes9x2005-frog2000,
#   the final one) against ws-ref, the same tree without -DWAIT_SKIP.
#   Env: FRAMES (600), QEMU.  Exit 1 if a ROM differs.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
A=${1:-1}; B=${2:-100}; N=${3:-snes9x2005-frog2000}
T=$OUT/snes/waitfuzz; mkdir -p "$T"; bad=0
D=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh" | sed 's/ -DWAIT_SKIP//')
VARIANT=wf-ref DEFS="$D" ORDER= JOBS=${JOBS:-2} sh "$HERE/build.sh" > "$T/ref.log" 2>&1 || { tail -5 "$T/ref.log"; exit 1; }
run() { timeout 300 "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-$1" "$T/r.sfc" --warmup=0 --frames=${FRAMES:-600} 2>&1 | grep '^hash='; }
for s in $(seq "$A" "$B"); do
	python3 -I "$HERE/test/waitfuzz.py" "$T/r.sfc" "$s"
	r=$(run snes9x2005-wf-ref); f=$(run "$N")
	[ -n "$r" ] && [ "$r" = "$f" ] || { echo "seed $s DIFFERS: $r | $f"; bad=$((bad + 1)); }
done
rm -rf "$T" "$TREES/snes9x2005-wf-ref" "$OUT"/cores/snes9x2005-wf-ref.* "$OUT"/bench/*/frogbench-snes9x2005-wf-ref
[ $bad = 0 ] && echo "waitfuzz: PASS, seeds $A to $B" || { echo "waitfuzz: FAIL, $bad"; exit 1; }
