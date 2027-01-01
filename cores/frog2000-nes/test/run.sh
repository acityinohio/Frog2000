#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [PART...]: builds the core for this computer and tests each part of the simple version, with the compiler's
# checks for memory and undefined behaviour; then the test programs of programs.txt.  Without PART: all of it.  A PART is
# the name of a test here (cpu for cpu.c and so on), or "programs".
#
# Each test/*.c is a program of its own that prints what it found and returns 1 if something is wrong.  What needs more
# than a compiler has a test/NAME.sh beside it, which is run instead: it gets the folder of the core as its argument.
#
# Not in the repository, and skipped if it is not there; what was skipped is said at the end:
#   NES6502=DIR   the folder nes6502/v1 of github.com/SingleStepTests/65x02: 10,000 tests for each operation code
#   ROMS=DIR      nes-test-roms (tools/fetch.sh --tests puts it into build/ext)
#   COIN=FILE     AccuracyCoin.nes, from github.com/100thCoin/AccuracyCoin
# JOBS=N: so many test programs at once, 3.
#
# test/mutants.sh is not run here: small mistakes that the tests must find.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/frog2000-nes}; mkdir -p "$OUT/test"
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
ROMS=${ROMS:-$HERE/../../build/ext/nes-test-roms}
CC=${CC:-gcc}; F="-std=gnu11 -g -Wall -Wextra -Werror -I$HERE -I$LRINC"
CHECK="-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
export HERE OUT CC LRINC NES6502="${NES6502:-}"
bad=0 skipped=""
wanted() { [ -z "$parts" ] && return 0; case " $parts " in *" $1 "*) return 0 ;; *) return 1 ;; esac; }
parts=$*

# shellcheck disable=SC2086
if wanted programs; then
	core=""; for f in run machine cart boards cartsound colours ppu apu; do core="$core $HERE/$f.c"; done
	$CC $F -O3 -o "$OUT/run" $core -lm || { echo "run: DOES NOT BUILD"; bad=1; }
	$CC $F $CHECK -o "$OUT/run-checked" $core -lm || { echo "run-checked: DOES NOT BUILD"; bad=1; }
fi
for f in "$HERE"/test/*.c; do
	n=$(basename "$f" .c); wanted "$n" || continue
	log=$OUT/test/$n.log
	[ "$n" != painter_plain ] || continue			# a painter for lines.sh
	case $n in *_mips) [ -f "$HERE/test/$n.sh" ] || { skipped="$skipped $n (no $n.sh)"; continue; } ;; esac
	if [ -f "$HERE/test/$n.sh" ]; then
		sh "$HERE/test/$n.sh" "$HERE" > "$log" 2>&1 && good=1 || good=0
	else
		# shellcheck disable=SC2086
		{ $CC $F $CHECK -o "$OUT/test/$n" "$f" -lm && "$OUT/test/$n"; } > "$log" 2>&1 && good=1 || good=0
	fi
	if [ "$good" = 1 ]; then echo "$n: $(tail -n 1 "$log")"
	else echo "$n: WRONG"; tail -n 20 "$log"; bad=1; fi
done
if wanted cpu && [ -n "$NES6502" ]; then		# 256 files of 5 MB: converted first, then without the checks, for speed
	mkdir -p "$OUT/nes6502"
	# shellcheck disable=SC2086
	if python3 "$HERE/test/cpu.py" "$NES6502" "$OUT/nes6502" > "$OUT/test/cpu-lists.log" 2>&1 &&
		$CC $F -O2 -o "$OUT/test/cpu-fast" "$HERE/test/cpu.c" -lm &&
		"$OUT/test/cpu-fast" "$OUT"/nes6502/*.bin >> "$OUT/test/cpu-lists.log" 2>&1; then
		echo "SingleStepTests: $(grep '^lists:' "$OUT/test/cpu-lists.log")"
	else echo "SingleStepTests: WRONG"; tail -n 20 "$OUT/test/cpu-lists.log"; bad=1; fi
	rm -r "$OUT/nes6502"
fi
if wanted programs && [ -x "$OUT/run" ]; then
	if [ -d "$ROMS" ]; then
		python3 "$HERE/test/programs.py" "$OUT/run" --roms="$ROMS" --coin="${COIN:-}" --jobs="${JOBS:-3}" || bad=1
		# one of each kind of board with the compiler's checks: what reads beside its memory is found here
		python3 "$HERE/test/programs.py" "$OUT/run-checked" --roms="$ROMS" --jobs="${JOBS:-3}" mmc5test m22chr 1-clocking \
			cpu_dummy_reads mmc1_a12 240pee fceuxd test28 oam3 > "$OUT/test/checked.log" 2>&1 || {
			if grep -q "AddressSanitizer\|runtime error\|never ended" "$OUT/test/checked.log"; then
				echo "with the compiler's checks: WRONG"; cat "$OUT/test/checked.log"; bad=1; fi; }
	else skipped="$skipped programs.py (no nes-test-roms)"; fi
	[ -n "${COIN:-}" ] || skipped="$skipped AccuracyCoin"
fi
! wanted cpu || [ -n "$NES6502" ] || skipped="$skipped SingleStepTests"
[ -z "$skipped" ] || echo "skipped:$skipped"
[ "$bad" = 0 ] && echo "all right" || echo "SOMETHING IS WRONG"
exit "$bad"
