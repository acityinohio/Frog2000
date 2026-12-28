#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/targeted.sh [NAME]
#   Targeted checks for cases no gate ROM (test/roms) covers.  Each builds
#   a ROM from test/targeted/*.S (as test/roms/build.sh does, into
#   $OUT/gba/targeted), compares NAME (default gpsp_multicore) with the
#   baseline core splash-aware (test/compare-splash.sh, hc15xx; NAME must
#   equal gpsp_multicore-base), and builds and runs the matching mutation
#   (VARIANT=tmut-<name>, the Frog2000 series + test/targeted/<mutation>.patch,
#   default FROG2000_DEFS), which must differ.  REUSE=1 skips a mutant build
#   whose archive is newer than its patch.  Exit 0 iff every check holds.
#     rtcfold   G6: ARM literal loads from the RTC GPIO words of the ROM
#               buffer are not folded (mutation g6-foldrtc).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
NAME=${1:-gpsp_multicore}
D=$OUT/gba/targeted; mkdir -p "$D"
W=${W:-10}; N=${N:-120}
rc=0
for t in rtcfold:g6-foldrtc; do
	rom=${t%%:*}; mut=${t#*:}
	T=$(mktemp -d "$D/.build.XXXXXX")
	clang --target=armv4t-none-eabi -mcpu=arm7tdmi -c "$HERE/targeted/$rom.S" -o "$T/$rom.o"
	ld.lld -T "$HERE/roms/gba.ld" -o "$T/$rom.elf" "$T/$rom.o"
	llvm-objcopy -O binary "$T/$rom.elf" "$T/$rom.bin"
	python3 -I "$HERE/roms/mkrom.py" "$T/$rom.bin" "$D/$rom.gba"; rm -rf "$T"
	a=$OUT/cores/gpsp_multicore-tmut-$mut.a
	if [ "${REUSE:-0}" = 1 ] && [ "$a" -nt "$HERE/targeted/$mut.patch" ]; then :; else
		VARIANT=tmut-$mut XPATCHES="$HERE/targeted/$mut.patch" "$HERE/../build.sh" > "$D/$mut.build.log" 2>&1 ||
			{ echo "$rom: mutant build failed ($D/$mut.build.log)"; rc=1; continue; }
	fi
	if ROMS="$D/$rom.gba" "$HERE/compare-splash.sh" gpsp_multicore-base "$NAME" "$W" "$N" > "$D/$rom.$NAME.log" 2>&1; then
		echo "$rom: $NAME equals the baseline"
	else
		echo "$rom: $NAME DIFFERS from the baseline ($D/$rom.$NAME.log)"; rc=1
	fi
	if ROMS="$D/$rom.gba" "$HERE/compare-splash.sh" gpsp_multicore-base "gpsp_multicore-tmut-$mut" "$W" "$N" > "$D/$rom.$mut.log" 2>&1; then
		echo "$rom: mutation $mut SURVIVED"; rc=1
	else
		echo "$rom: mutation $mut caught ($(grep "^$rom:" "$D/$rom.$mut.log"))"
	fi
done
[ $rc = 0 ] && echo "TARGETED PASS $NAME" || echo "TARGETED FAIL $NAME"
exit $rc
