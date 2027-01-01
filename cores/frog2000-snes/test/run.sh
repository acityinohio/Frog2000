#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [PETERLEMON [SINGLESTEP [SINGLESTEP-SPC]]]: builds the simple version for this computer and tests it,
# and the fast painter and the fast sound beside the simple ones; and the SA-1 (sa1.sh; SA1=N: with so many programs).
#
#   PETERLEMON   a clone of github.com/PeterLemon/SNES: its 23 programs for the 65816 must write "PASS" 977 times,
#                its 7 programs for the SPC700 70 times, and its picture programs must look like the author's PNGs
#   SINGLESTEP   the folder v1 of github.com/SingleStepTests/65816, or what step1/sst.py made of it
#   SINGLESTEP-SPC   the folder v1 of github.com/SingleStepTests/spc700
#
# What is not given is skipped, and said so.  With games, and beside snes9x2005, the core before this one: test/gate.sh, and
# for the chip DSP-1 test/dsp1.sh, which runs here, too.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/frog2000-snes}; mkdir -p "$OUT/cpu" "$OUT/spc"
CC=${CC:-gcc}; F="-O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all"
SRC="$HERE/cart.c $HERE/ppu_ports.c $HERE/ppu.c $HERE/apu.c $HERE/dsp.c"
$CC $F -o "$OUT/machine-test" "$HERE/test/machine.c" $SRC -lm &
$CC $F -o "$OUT/run-san" "$HERE/run.c" "$HERE/machine.c" $SRC -lm &
$CC -O2 -flto -o "$OUT/run" "$HERE/run.c" "$HERE/machine.c" $SRC -lm &
$CC -O2 -flto -DNO_PICTURE -o "$OUT/run-dark" "$HERE/run.c" "$HERE/machine.c" $SRC -lm &	# draws nothing
$CC $F -o "$OUT/picture-test" "$HERE/test/picture.c" $SRC -lm &
$CC $F -fno-strict-aliasing -DPAINTER -I"$HERE" -o "$OUT/painter-test" "$HERE/test/painter.c" "$HERE/painter.c" "$HERE/ppu_ports.c" &
$CC $F -fno-strict-aliasing -DPAINTER -I"$HERE" -o "$OUT/pictures-test" "$HERE/test/pictures.c" "$HERE/painter.c" "$HERE/ppu_ports.c" &
$CC $F -o "$OUT/sound-test" "$HERE/test/sound.c" -lm &
{ $CC $F -fno-sanitize=shift -DSIMPLE -c "$HERE/test/both.c" -o "$OUT/both-simple.o" &&
	$CC $F -DFAST_SOUND -o "$OUT/both-test" "$HERE/test/both.c" "$OUT/both-simple.o" -lm; } &
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
if [ -f "$LRINC/libretro.h" ]; then
	$CC $F -I"$LRINC" -o "$OUT/interface-test" "$HERE/test/interface.c" "$HERE/machine.c" $SRC -lm &
	$CC $F -DCHIP_TEST -I"$LRINC" -o "$OUT/chips-test" "$HERE/test/chips.c" "$HERE/test/chip.c" $SRC -lm &
	$CC $F -DNAMES -o "$OUT/chips-names" "$HERE/test/chips.c" "$HERE/cart.c" &
	$CC $F -DFAST_SOUND -I"$LRINC" -o "$OUT/interface-fast" "$HERE/test/interface.c" "$HERE/machine.c" "$HERE/cart.c" "$HERE/ppu_ports.c" \
		"$HERE/ppu.c" "$HERE/sound.c" -lm &
fi
$CC -O2 -o "$OUT/sst" "$HERE/step1/sst.c" &
$CC -O2 -o "$OUT/spc-sst" "$HERE/test/spc.c" &
wait
bad=0
"$OUT/machine-test" || bad=1
"$OUT/sound-test" || bad=1
"$OUT/picture-test" || bad=1
"$OUT/painter-test" 300 || bad=1
"$OUT/pictures-test" 60 || bad=1
"$OUT/both-test" 1000 || bad=1
OUT=$OUT sh "$HERE/test/dsp1.sh" 8000 || bad=1
if [ -d "$HERE/../../build/in/toolchain" ]; then sh "$HERE/test/ins.sh" || bad=1; else echo "check_ins.py: skipped, no toolchain"; fi
if [ -f "$LRINC/libretro.h" ]; then { "$OUT/interface-test" && "$OUT/interface-fast" && "$OUT/chips-names" && "$OUT/chips-test"; } || bad=1
else echo "interface: skipped, no libretro.h in $LRINC (sh cores/frog2000-snes/build.sh gets it)"; fi
PART=$([ -f "$LRINC/libretro.h" ] || echo host) sh "$HERE/test/sa1.sh" "${SA1:-60}" || bad=1	# the SA-1, half of it on the console's processor
if [ -n "${1:-}" ]; then
	export OUT
	# with the compiler's checks only a little: they make each stop of the sound side slow
	for f in "$1"/CPUTest/*/ADC/*.sfc; do echo "$f"; done |
		xargs -P 2 -I{} sh -c '"$OUT/run-san" "$1" -n 100 > /dev/null || { echo "the compiler found something: $1"; exit 1; }' sh {} || bad=1
	for f in "$1"/CPUTest/CPU/*/*.sfc; do echo "$f"; done |
		xargs -P "$(nproc)" -I{} sh -c '"$OUT/run-dark" "$1" -n 6000 -x > "$OUT/cpu/$(basename "$1").txt" 2>&1 || echo "did not run: $1"' sh {}
	pass=$(cat "$OUT"/cpu/*.txt | grep -c 'PAS') || true
	fail=$(cat "$OUT"/cpu/*.txt | grep -c 'FAIL') || true
	echo "programs for the 65816: $pass lines PASS, $fail lines FAIL"
	[ "$pass" = "${WANT:-977}" ] && [ "$fail" = 0 ] || bad=1
	for f in "$1"/CPUTest/SPC700/*/*.sfc; do echo "$f"; done |
		xargs -P "$(nproc)" -I{} sh -c '"$OUT/run-dark" "$1" -n 600 -x > "$OUT/spc/$(basename "$1").txt" 2>&1 || echo "did not run: $1"' sh {}
	pass=$(cat "$OUT"/spc/*.txt | grep -c 'PASS') || true
	fail=$(cat "$OUT"/spc/*.txt | grep -c 'FAIL') || true
	echo "programs for the SPC700: $pass lines PASS, $fail lines FAIL"
	[ "$pass" = 70 ] && [ "$fail" = 0 ] || bad=1
	if python3 -c 'import numpy, PIL' 2> /dev/null; then python3 "$HERE/test/pictures.py" "$OUT/run" "$1" || bad=1
	else echo "pictures of PeterLemon/SNES: skipped, python3 has no numpy or no PIL"; fi
else echo "programs for both processors and pictures: skipped, not given"; fi
if [ -n "${2:-}" ]; then
	d=$2
	if [ -z "$(find "$d" -maxdepth 1 -name '*.bin' | head -1)" ]; then d=$OUT/sst.bin; python3 "$HERE/step1/sst.py" "$2" "$d"; fi
	# WAI and STP: the tests list one more idle cycle, everything else is right
	n=$(find "$d" -name '*.bin' | xargs -P "$(nproc)" -n 32 "$OUT/sst" | grep -v ' 0 wrong\| ok 1 \|, 0 with differences' | grep -c 'wrong') || true
	echo "single instructions of the 65816: $n files with a wrong result"
	[ "$n" = 0 ] || bad=1
else echo "single instructions of the 65816: skipped, not given"; fi
if [ -n "${3:-}" ]; then
	n=$(find "$3" -name '*.json' | xargs -P "$(nproc)" -n 16 "$OUT/spc-sst" | tee "$OUT/spc.txt" | wc -l) || true
	echo "single instructions of the SPC700: $(find "$3" -name '*.json' | wc -l) files, $n with a wrong result or other cycles"
	[ "$n" = 0 ] || { cat "$OUT/spc.txt"; bad=1; }
else echo "single instructions of the SPC700: skipped, not given"; fi
exit $bad
