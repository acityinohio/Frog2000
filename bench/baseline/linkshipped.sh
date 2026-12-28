#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/baseline/linkshipped.sh CORE
#   Links frogbench (baseline/frogbench.c) against a core archive exactly as
#   frog2k-linux-frontend compiled it for the SD card
#   (build/mufrog/raw/CORE.a, e.g. gpsp-multicore), so the shipped build can
#   be benchmarked unchanged.  The recipe of the GBA baseline
#   frogbench-gpsp-multicore-shipped (README.md here); the repository-root
#   linkshipped.sh of the harness before Frog2000, with only its
#   paths changed.  BASELINE_ROOT, FROG2000_WORK and FROG2000_DEPS as for
#   buildcore.sh.
#   Output: $B/out/frogbench-CORE-shipped (qemu-user) and
#   $B/out/device/frogbench-CORE-shipped (static PIE for the device).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
CORE=$1
unset CDPATH
HERE=$(cd "$(dirname "$0")" && pwd)            # bench/baseline
B=${BASELINE_ROOT:-$FROG2000/build/baseline}; mkdir -p "$B"; B=$(cd "$B" && pwd)
WORK=${FROG2000_WORK:-$FROG2000/build/in}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
FRONT=$WORK/frog2k-linux-frontend
A=$FRONT/build/mufrog/raw/$CORE.a
[ -f "$A" ] || { echo "no $A: build the frontend SD card first" >&2; exit 1; }
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
L=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
T=$B/trees/shipped-$CORE
# libretro-common helpers the cores expect from the frontend (built by
# buildcore.sh for its pic-Os variant).
LRC=$B/trees/lrc-pic-Os/lrc.a
[ -f "$LRC" ] || { echo "no $LRC: run $HERE/buildcore.sh gambatte pic-Os first" >&2; exit 1; }
N=frogbench-$CORE-shipped
mkdir -p "$T" "$B/out/device"
F="-Os -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC"
LRINC=$(dirname "$(find "${FROG2000_DEPS:-$WORK/deps}/libretro-common/include" -name libretro.h | head -1)")
${X}gcc $F -std=c11 -I"$LRINC" -c "$HERE/frogbench.c" -o "$T/frogbench.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$B/out/$N" "$T/frogbench.o" "$A" "$LRC" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
test -x "$B/out/$N"
${X}g++ -Os -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
	-c "$FRONT/src/nommu_new.cpp" -o "$T/nommu_new.o"
${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	-o "$B/out/device/$N" "$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" \
	"$T/frogbench.o" "$T/nommu_new.o" "$A" "$LRC" -lm \
	-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free \
	"$L/crtendS.o" "$S/crtn.o"
"$HERE/../../tools/audit.sh" "$B/out/device/$N"
