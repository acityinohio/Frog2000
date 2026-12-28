#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/icopt/wp.sh BIN ROM SKIP N [PERPC_OUT]
#   The windowed device cost model behind README.md "Results of the r4/r5
#   build" -> "Speed (device-calibrated model)": runs the qemu frogbench BIN
#   (linked as in mkicorder.sh step 1: NOMMU allocator stand-in nommusim.c,
#   static, the core's .order) on ROM with the wprof.so plugin (L1 I/D
#   16 KiB 2-way 16 B LRU, caches simulated from the start, counted only in
#   frames SKIP+1..SKIP+N) and prints per frame
#     insns=... imiss=... dmiss=... ms=...
#   with ms = (2.00 insns + 158.51 I-misses + 53.36 D-misses) / 918 MHz (the
#   SNES coefficients of "Device cost model").  The r4/r5 tables use
#   SKIP=600 N=1800 for games, 120 480 for homebrew, --nohash.
#   PERPC_OUT: per-pc "pc exec imiss dmiss" per frame (sorted).
#   Env: QEMU (qemu-mipsel with plugin support, as mkicorder.sh), W (work
#   dir for the plugin build, $OUT/snes/icopt/wp), EXTRA (more frogbench args).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
BIN=$1; ROM=$2; SKIP=$3; N=$4; O=${5:-}
I=$HERE/layout/icopt
W=${W:-$OUT/snes/icopt/wp}; mkdir -p "$W"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
QI=$(dirname "$QEMU")/../include
[ -s "$W/libwprof.so" ] && [ "$W/libwprof.so" -nt "$I/wprof.c" ] ||
	gcc -O2 -shared -fPIC -I"$QI" $(pkg-config --cflags glib-2.0) -o "$W/libwprof.so" "$I/wprof.c"
A=$(${X}nm "$BIN" | awk '$3=="retro_run"{print $1}')
t=$(mktemp "$W/wp.XXXXXX")
pc=0; [ -n "$O" ] && pc=1
"$QEMU" -cpu 24Kc -plugin "$W/libwprof.so,arm=$A,skip=$SKIP,n=$N,pc=$pc" -d plugin -D "$t" \
	"$BIN" "$ROM" --warmup="$SKIP" --frames="$N" --nohash ${EXTRA:-} > "$t.o" 2>&1 ||
	{ echo FAIL; tail -3 "$t.o"; rm -f "$t" "$t.o"; exit 1; }
awk -v N="$N" '$1=="tot"{printf "insns=%.0f imiss=%.1f dmiss=%.1f ms=%.3f frames=%d\n", $2/N, $3/N, $4/N, (2*$2+158.51*$3+53.36*$4)/N/918e3, $5}' "$t"
[ -z "$O" ] || awk -v N="$N" 'NF==4{printf "%s %.2f %.3f %.3f\n", $1, $2/N, $3/N, $4/N}' "$t" | sort > "$O"
rm -f "$t" "$t.o"
