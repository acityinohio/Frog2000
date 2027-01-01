#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [LISTS [PROGRAMS]]: builds the core for this computer and tests each part, with the compiler's checks for
# memory and undefined behaviour, and the fast parts beside the simple ones; those in assembly in qemu.  A few minutes.
#
#   LISTS     the folder v1 of github.com/SingleStepTests/sm83: every instruction of the processor
#   PROGRAMS  a folder with the free test programs; test/suites.py says which, and how they lie there
#
# What is not given is skipped, and said so; so is what needs qemu or the toolchain if they are not there
# (tools/pr-qemu.sh, tools/fetch.sh).  JOBS=N: so many processes.  Mistakes that the tests must find: test/mutants.sh, and
# "mutants" behind the four scripts for the fast parts, test/life_mutants.sh.  Two versions of the whole core:
# test/fuzz.py, and test/life.sh through libretro.c.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/frog2000-gb}; mkdir -p "$OUT/test"
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
CC=${CC:-gcc}; F="-std=gnu11 -g -Wall -Wextra -Werror -I$HERE -I$LRINC"
CHECK="-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
bad=0
cd "$HERE"

simple="machine.c lcd.c lcd_rgb.c sound.c cart.c"
fast="machine_fast.c cpu_run.c lcd_fast.c painter.c lcd_rgb.c sound_fast.c cart.c"
lazy="machine_fast.c cpu_run.c test/lcd_slow.c lcd_rgb.c sound.c cart.c"	# the fast machine alone
build() { n=$1; shift; $CC $F "$@" -o "$OUT/$n" -lm || bad=1; }	# shellcheck disable=SC2086
# shellcheck disable=SC2086
{
	build run -O2 -DPLAIN_COLOURS run.c $simple
	build run-fast -O2 -DPLAIN_COLOURS run.c $fast
	build test/machine $CHECK test/machine.c $simple
	build test/machine-fast $CHECK test/machine.c $lazy
	build test/lcd $CHECK test/lcd.c
	build test/sound $CHECK test/sound.c
	build test/cart $CHECK test/cart.c
	[ ! -f "$LRINC/libretro.h" ] || build test/cart_file $CHECK test/cart_file.c libretro.c $simple
	build test/cpu -O2 -Wno-error test/cpu.c
}
[ "$bad" = 0 ] || { echo "it does not build"; exit 1; }

says() {	# NAME COMMAND...: its last line, or all of the end if it is wrong
	n=$1; shift
	if "$@" > "$OUT/test/$n.log" 2>&1; then echo "$n: $(tail -n 1 "$OUT/test/$n.log" | sed "s/^[a-z0-9_]*: //")"
	else echo "$n: WRONG"; tail -n 20 "$OUT/test/$n.log"; bad=1; fi
}
for t in machine machine-fast lcd sound cart; do says "$t" "$OUT/test/$t"; done
if [ -x "$OUT/test/cart_file" ]; then says cart_file "$OUT/test/cart_file"; else echo "cart_file: skipped, no libretro.h"; fi
for t in lcd_fast painter sound_fast sm83_mips; do says "$t.sh" sh "test/$t.sh"; done
says fuzz python3 test/fuzz.py "$OUT/run" "$OUT/run-fast" -n 200 -frames 10
says life.sh sh test/life.sh

if [ -n "${1:-}" ]; then
	python3 test/cpu.py "$1" "$OUT/test/sm83.bin"; says "SingleStepTests/sm83" "$OUT/test/cpu" "$OUT/test/sm83.bin"
else echo "SingleStepTests/sm83: skipped"; fi
if [ -n "${2:-}" ]; then
	cat test/known-*.txt > "$OUT/test/known.txt"
	for v in run run-fast; do says "programs-$v" python3 test/suites.py "$OUT/$v" "$2" -list "$OUT/test/known.txt"; cat "$OUT/test/programs-$v.log"; done
	rtc=$2/rtc3test/rtc3test.gb; [ ! -f "$rtc" ] || says rtc3test python3 test/rtc3.py "$OUT/run-fast" "$rtc"
else echo "test programs: skipped"; fi
[ "$bad" = 0 ] && echo "all right" || echo "SOMETHING IS WRONG"
exit "$bad"
