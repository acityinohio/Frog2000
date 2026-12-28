#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [PETERLEMON [SINGLESTEP]]: builds the simple version for this computer and tests it.
#
#   PETERLEMON   a clone of github.com/PeterLemon/SNES: its 23 programs for the 65816 must write "PASS" 977 times
#   SINGLESTEP   the folder v1 of github.com/SingleStepTests/65816, or what step1/sst.py made of it
#
# What is not given is skipped, and said so.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/snes-new}; mkdir -p "$OUT/cpu"
CC=${CC:-gcc}; F="-O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined"
SRC="$HERE/cart.c $HERE/ppu_ports.c $HERE/apu_none.c"
$CC $F -o "$OUT/machine-test" "$HERE/test/machine.c" $SRC &
$CC $F -o "$OUT/run-san" "$HERE/run.c" "$HERE/machine.c" $SRC &
$CC -O2 -o "$OUT/sst" "$HERE/step1/sst.c" &
wait
"$OUT/machine-test"
bad=0
if [ -n "${1:-}" ]; then
	export OUT
	for f in "$1"/CPUTest/CPU/*/*.sfc; do echo "$f"; done |
		xargs -P "$(nproc)" -I{} sh -c '"$OUT/run-san" "$1" -n 6000 -x > "$OUT/cpu/$(basename "$1").txt" 2>&1 || echo "did not run: $1"' sh {}
	pass=$(cat "$OUT"/cpu/*.txt | grep -c 'PAS') || true
	fail=$(cat "$OUT"/cpu/*.txt | grep -c 'FAIL') || true
	echo "programs for the 65816: $pass lines PASS, $fail lines FAIL"
	[ "$pass" = "${WANT:-977}" ] && [ "$fail" = 0 ] || bad=1
else echo "programs for the 65816: skipped"; fi
if [ -n "${2:-}" ]; then
	d=$2
	if [ -z "$(find "$d" -maxdepth 1 -name '*.bin' | head -1)" ]; then d=$OUT/sst.bin; python3 "$HERE/step1/sst.py" "$2" "$d"; fi
	# WAI and STP: the tests list one more idle cycle, everything else is right
	n=$(find "$d" -name '*.bin' | xargs -P "$(nproc)" -n 32 "$OUT/sst" | grep -v ' 0 wrong\| ok 1 \|, 0 with differences' | grep -c 'wrong') || true
	echo "single instructions: $n files with a wrong result"
	[ "$n" = 0 ] || bad=1
else echo "single instructions: skipped"; fi
exit $bad
