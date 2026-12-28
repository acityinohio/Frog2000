#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/spcfuzz.sh lock REF TEST [FRAMES]
# test/spcfuzz.sh hash A B [FRAMES]
#   Verifier's targeted gate for the SPC700 catch-up (patch 0007): the
#   test/spcfuzz.py ROMs (SEEDS, default "1 2 3 4 5 6", x VARIANTS, default
#   "0 1 2 3":
#   random port traffic, DMA/HDMA to and from the ports, WAI, CPU idle
#   loops, SPC700 timers, SLEEP, STOP), written to $OUT/snes/spcfuzz/ (not
#   in the repository).
#   lock: test/lockstep.sh REF TEST on them (FRAMES default 600; -DCPU_TRACE
#         builds; the SPC700 state is compared at every port access);
#         results in $OUT/snes/lockstep/REF--TEST-spcfuzz/summary.txt.
#   hash: frogbench video/audio hashes of frogbench-A and frogbench-B over
#         FRAMES (default 1200) frames from frame 0; prints every
#         difference; $OUT/snes/spcfuzz/hash-A--B.txt.
#   Exit 1 unless every ROM passes.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 3 ] || { echo "usage: spcfuzz.sh lock|hash A B [FRAMES]" >&2; exit 2; }
MODE=$1; A=$2; B=$3
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
R=$OUT/snes/spcfuzz; mkdir -p "$R"
RL=$R/roms.$$.list   # per run: several runs may share $R
: > "$RL"
for s in ${SEEDS:-1 2 3 4 5 6}; do
	for v in ${VARIANTS:-0 1 2 3}; do
		python3 -I "$HERE/test/spcfuzz.py" "$R/f${s}v$v.sfc.$$" "$s" --variant $v
		mv -f "$R/f${s}v$v.sfc.$$" "$R/f${s}v$v.sfc"
		echo "spcfuzz/s${s}v$v $R/f${s}v$v.sfc" >> "$RL"
	done
done
trap 'rm -f "$RL"' EXIT
case $MODE in
lock)
	sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$RL|g" \
		-e 's|D=$OUT/snes/lockstep/$A--$B;|D=$OUT/snes/lockstep/$A--$B-spcfuzz;|' \
		"$HERE/test/lockstep.sh" > "$R/lockstep-spcfuzz.$$.sh"
	grep -q -- '-spcfuzz;' "$R/lockstep-spcfuzz.$$.sh" || { echo "spcfuzz.sh: lockstep.sh changed" >&2; exit 2; }
	sh "$R/lockstep-spcfuzz.$$.sh" "$A" "$B" "${4:-600}"
	;;
hash)
	N=${4:-1200}
	W=$R/hash-$A--$B.d; rm -rf "$W"; mkdir -p "$W"
	for n in "$A" "$B"; do
		[ -x "$OUT/bench/qemu/frogbench-$n" ] || { echo "no frogbench-$n" >&2; exit 2; }
	done
	awk '{print $1, $2}' "$RL" | QEMU=$QEMU OB=$OUT/bench/qemu A=$A B=$B W=$W N=$N \
		xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		for n in "$A" "$B"; do
			"$QEMU" -cpu 24Kc "$OB/frogbench-$n" "$1" --warmup=0 --frames="$N" > "$W/$k.$n.out" 2>&1
			h=$(sed -n "s/^hash=v2 \(.*\)$/\1/p" "$W/$k.$n.out")
			echo "${h:-FAIL}"
		done > "$W/$k.h"
		if [ "$(sed -n 1p "$W/$k.h")" = "$(sed -n 2p "$W/$k.h")" ] && ! grep -q FAIL "$W/$k.h"; then
			echo "$0 SAME $(sed -n 1p "$W/$k.h")"
		else
			echo "$0 DIFF $(tr "\n" " " < "$W/$k.h")"
		fi > "$W/$k.row"'
	cat "$W"/*.row | LC_ALL=C sort > "$R/hash-$A--$B.txt"
	n=$(wc -l < "$R/hash-$A--$B.txt"); d=$(grep -vc ' SAME ' "$R/hash-$A--$B.txt" || true)
	grep -v ' SAME ' "$R/hash-$A--$B.txt" || true
	echo "spcfuzz hash $A $B: $n ROMs, $d differ -> $R/hash-$A--$B.txt"
	[ "$d" = 0 ]
	;;
*) echo "spcfuzz.sh: bad mode $MODE" >&2; exit 2 ;;
esac
