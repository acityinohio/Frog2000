#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [M68000 [680X0 [Z80]]]: builds the core for this computer and tests each part, with the compiler's checks
# for memory and undefined behaviour.  About a minute without the lists.
#
#   M68000   the folder v1 of github.com/SingleStepTests/m68000
#   680X0    the folder 68000/v1 of github.com/SingleStepTests/680x0 (and its folder map, if it is there)
#   Z80      the folder v1 of github.com/SingleStepTests/z80 (never its folder "generation": that is an emulator)
#
# The lists need python3 and, while they are converted, about 300 MB.  What is not given is skipped, and said so.  The test
# of the cartridges also looks at libretro.c if it finds libretro.h: build.sh gets it, or LRINC names its folder.
# Beside the present core: test/present.sh.  Mistakes that the tests must find: test/mutants.sh.
# The processors in assembly beside those in C, with qemu: test/cpu_mips.sh, test/z80_mips.sh, and for the small machines
# test/z80_small.sh.  The order of the code and the data in memory, with qemu: test/layout.sh.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/genesis-new}; mkdir -p "$OUT/test"
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
CC=${CC:-gcc}; F="-std=gnu11 -g -Wall -Wextra -Werror -I$HERE -I$LRINC"
CHECK="-O1 -fsanitize=address,undefined -fno-sanitize-recover=all"
bad=0

core="$HERE/run.c $HERE/machine.c $HERE/pads.c $HERE/cart.c $HERE/vdp.c $HERE/picture.c $HERE/vdp4.c $HERE/picture4.c
	$HERE/sms.c $HERE/fm.c $HERE/psg.c $HERE/sound.c"
# shellcheck disable=SC2086
$CC $F -O2 -o "$OUT/run" $core -lm || bad=1
# shellcheck disable=SC2086
$CC $F $CHECK -o "$OUT/run-checked" $core -lm || bad=1
for t in m68k z80 fm psg vdp picture machine cart sms; do
	# shellcheck disable=SC2086
	$CC $F $CHECK -o "$OUT/test/$t" "$HERE/test/$t.c" -lm || bad=1
done
# shellcheck disable=SC2086
$CC $F $CHECK -DSIMPLE_PICTURE -o "$OUT/test/sms-simple" "$HERE/test/sms.c" -lm || bad=1
[ "$bad" = 0 ] || { echo "it does not build"; exit 1; }
for t in m68k z80 fm psg vdp machine cart sms sms-simple "picture 20000"; do
	n=${t%% *} a=${t#"$n"}
	# shellcheck disable=SC2086
	if "$OUT/test/$n" $a > "$OUT/test/$n.log" 2>&1; then echo "$n: $(tail -n 1 "$OUT/test/$n.log")"
	else echo "$n: WRONG"; tail -n 20 "$OUT/test/$n.log"; bad=1; fi
done
sh "$HERE/test/vdp_painter.sh" || bad=1		# two parts together, if both are there
PART=host sh "$HERE/test/painter4.sh" || bad=1	# the same for the small machines

lists() {	# TEST LABEL FILES...
	t=$1 label=$2; shift 2
	$CC -std=gnu11 -O2 -w -I"$HERE" -o "$OUT/test/$t-fast" "$HERE/test/$t.c" -lm
	if printf '%s\0' "$@" | xargs -0 -n 64 "$OUT/test/$t-fast" > "$OUT/test/$t-lists.log" 2>&1; then echo "$label: $# files, nothing wrong"
	else echo "$label: WRONG"; tail -n 20 "$OUT/test/$t-lists.log"; bad=1; fi
}
if [ -n "${1:-}" ]; then
	mkdir -p "$OUT/m68000"; python3 "$HERE/test/m68k.py" "$1" "$OUT/m68000"; lists m68k "SingleStepTests/m68000" "$OUT"/m68000/*.bin; rm -r "$OUT/m68000"
else echo "SingleStepTests/m68000: skipped"; fi
if [ -n "${2:-}" ]; then
	mkdir -p "$OUT/680x0"; python3 "$HERE/test/m68k.py" "$2" "$OUT/680x0"
	[ ! -d "$2/../../map" ] || python3 "$HERE/test/m68k.py" "$2/../../map" "$OUT/680x0"
	lists m68k "SingleStepTests/680x0" "$OUT"/680x0/*.bin; rm -r "$OUT/680x0"
else echo "SingleStepTests/680x0: skipped"; fi
if [ -n "${3:-}" ]; then
	mkdir -p "$OUT/z80"; python3 "$HERE/test/z80.py" "$3" "$OUT/z80"; lists z80 "SingleStepTests/z80" "$OUT"/z80/*; rm -r "$OUT/z80"
else echo "SingleStepTests/z80: skipped"; fi
[ "$bad" = 0 ] && echo "all right" || echo "SOMETHING IS WRONG"
exit "$bad"
