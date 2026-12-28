#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/icopt/simlink.sh ARCHIVE BIN [ORDER]
#   The cost-model link of mkicorder.sh step 1 on its own: the qemu
#   frogbench (bench/frogbench.c, static, non-PIE) of
#   $OUT/cores/ARCHIVE.a (or a path to a .a) with the NOMMU allocator
#   stand-in (nommusim.c: device-like heap address bits) and the archive's
#   ordering file (ORDER; default: ARCHIVE with .a replaced by .order when it
#   exists; empty: none), plus BIN.map.  wp.sh runs BIN.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
A=$1; BIN=$2
case $A in *.a) ;; *) A=$OUT/cores/$A.a ;; esac
[ -f "$A" ] || { echo "no $A" >&2; exit 2; }
if [ $# -ge 3 ]; then ORD=$3; else ORD=${A%.a}.order; [ -f "$ORD" ] || ORD=; fi
I=$HERE/layout/icopt
W=$(mktemp -d "${TMPDIR:-/tmp}/simlink.XXXXXX")
trap 'rm -rf "$W"' EXIT
build_lrc >/dev/null
F="$(core_flags O2)"
${X}gcc $F -std=c11 -I"$LRINC" -I"$FROG2000/lib/include" -DFROGBENCH_CORE_ID="\"snes9x2005\"" -c "$FROG2000/bench/frogbench.c" -o "$W/frogbench.o"
${X}g++ $F -std=c++17 -c "$FROG2000/player/oom.cpp" -o "$W/oom.o"
${X}gcc -O2 -c "$I/nommusim.c" -o "$W/nommusim.o"
${X}g++ -O2 -c "$I/nommusimxx.cpp" -o "$W/nommusimxx.o"
OF=${ORD:+-Wl,--section-ordering-file=$ORD}
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,-Map="$BIN.map" ${OF:+"$OF"} -o "$BIN" \
	"$W/frogbench.o" "$W/oom.o" "$W/nommusimxx.o" "$W/nommusim.o" "$A" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm \
	-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free 2>&1 | grep -v 'non-abicalls' || true
[ -x "$BIN" ] && echo "$BIN: $(stat -c %s "$BIN") bytes, order=${ORD:-none}"
