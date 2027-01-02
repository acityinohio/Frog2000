#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/test/build-frogbench.sh CORE: the headless reference for the
# player's bench-mode hash.  Links the baseline frogbench.c
# (bench/baseline/frogbench.c, the pre-Frog2000 host) against the
# very archive (and lrc.a) the qemu player was built with (read from
# $OUT/player/qemu/frog2000-CORE.build), with the frogbench core flag set
# (cores/common.sh core_flags O2), static for qemu-mipsel:
#   $OUT/player/test/frogbench-CORE
set -eu
[ $# -eq 1 ] || { echo "usage: build-frogbench.sh CORE" >&2; exit 2; }
CORE=$1
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/../.." && pwd)
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
LRINC=${FROG2000_DEPS:-$WORK/deps}/libretro-common/include
B=$OUT/player/qemu/frog2000-$CORE.build
[ -f "$B" ] || { echo "build-frogbench.sh: no $B (run player/build.sh $CORE)" >&2; exit 1; }
ARCHIVE=$(sed -n 's/.* archive=\([^ ]*\).*/\1/p' "$B")
[ -f "$ARCHIVE" ] || { echo "build-frogbench.sh: no archive $ARCHIVE" >&2; exit 1; }
# a core that comes with an order of its pieces in memory does not link without it, as in player/build.sh
ORD=${ARCHIVE%.a}.order; [ -f "$ORD" ] || ORD=
# cores/common.sh core_flags O2 (copied: sourcing it creates directories).
F="-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC \
-fomit-frame-pointer -ffast-math -fno-strict-aliasing -ffunction-sections -fdata-sections"
T=$(mktemp -d "$OUT/player/test/fb-$CORE.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir -p "$OUT/player/test"
# shellcheck disable=SC2086
${X}gcc $F -std=c11 -I"$LRINC" -c "$FROG2000/bench/baseline/frogbench.c" -o "$T/frogbench.o"
# shellcheck disable=SC2086
${X}g++ $F -static -no-pie -Wl,--gc-sections ${ORD:+-Wl,--section-ordering-file="$ORD"} -o "$T/frogbench-$CORE" \
	"$T/frogbench.o" "$ARCHIVE" "$OUT/cores/lrc.a" -lm 2> "$T/link.log" ||
	{ cat "$T/link.log" >&2; exit 1; }
grep -v 'linking abicalls files with non-abicalls' "$T/link.log" >&2 || true
mv -f "$T/frogbench-$CORE" "$OUT/player/test/frogbench-$CORE"
echo "build-frogbench.sh: $OUT/player/test/frogbench-$CORE (archive $ARCHIVE)"
