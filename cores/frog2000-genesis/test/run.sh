#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/run.sh [M68000 [680X0 [Z80]]]: builds the core for this computer and tests each part of the simple version, with
# the compiler's checks for memory and undefined behaviour; then each fast part beside the simple one.  Some minutes.
#
#   M68000   the folder v1 of github.com/SingleStepTests/m68000
#   680X0    the folder 68000/v1 of github.com/SingleStepTests/680x0 (and its folder map, if it is there)
#   Z80      the folder v1 of github.com/SingleStepTests/z80 (never its folder "generation": that is an emulator)
#
# The lists need python3 and, while they are converted, about 300 MB.  They are for the simple processors; the scripts
# of the fast ones take them, too.  What is not given is skipped, and said so.  The test of the cartridges also looks at
# libretro.c if it finds libretro.h: build.sh gets it, or LRINC names its folder.
#
# The fast parts: vdp_painter.sh, painter.sh, painter4.sh, sound_fast.sh, z80_mips.sh, z80_small.sh and a short form of
# cpu_mips.sh (after a change of the fast 68000 run that one by itself); then a short form of life.sh, the whole core as
# the player uses it.  What is assembly runs in qemu with the toolchain of the console ($QEMU, else the one of
# tools/pr-qemu.sh); without qemu it is skipped, and said so.
# SIMPLE=1: without the fast parts, about a minute.  JOBS=N: so many processes for a fast part.
#
# Not run here: test/layout.sh, the order of the code and the data in memory (it builds the whole core for the console);
# test/present.sh, beside PicoDrive; test/mutants.sh and the *_mutants.sh, mistakes that the tests must find.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-$HERE/../../build/frog2000-genesis}; mkdir -p "$OUT/test"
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
for n in vdp_painter painter painter4 sound_fast z80_mips z80_small cpu_mips life; do
	log=$OUT/test/$n.sh.log
	if [ "${SIMPLE:-}" ]; then echo "$n.sh: skipped"; continue; fi
	if SHORT=1 sh "$HERE/test/$n.sh" > "$log" 2>&1; then
		last=$(grep "wrong\|all the same" "$log" | tail -n 1); [ -z "$last" ] || echo "$n.sh: $last"
		grep skipped "$log" || true
	else echo "$n.sh: WRONG"; tail -n 40 "$log"; bad=1; fi
done

lists() {	# TEST LABEL FILES...
	t=$1 label=$2; shift 2
	$CC -std=gnu11 -O2 -w -I"$HERE" -o "$OUT/test/$t-fast" "$HERE/test/$t.c" -lm
	if printf '%s\0' "$@" | xargs -0 -n 64 "$OUT/test/$t-fast" > "$OUT/test/$t-lists.log" 2>&1; then echo "$label: $# files, nothing wrong"
	else echo "$label: WRONG"; tail -n 20 "$OUT/test/$t-lists.log"; bad=1; fi
}
if [ -n "${1:-}" ]; then
	mkdir -p "$OUT/m68000"; python3 "$HERE/test/m68k.py" "$1" "$OUT/m68000"; lists m68k "SingleStepTests/m68000" "$OUT"/m68000/*.bin; rm -r "$OUT/m68000"
else echo "SingleStepTests/m68000: skipped, not given"; fi
if [ -n "${2:-}" ]; then
	mkdir -p "$OUT/680x0"; python3 "$HERE/test/m68k.py" "$2" "$OUT/680x0"
	[ ! -d "$2/../../map" ] || python3 "$HERE/test/m68k.py" "$2/../../map" "$OUT/680x0"
	lists m68k "SingleStepTests/680x0" "$OUT"/680x0/*.bin; rm -r "$OUT/680x0"
else echo "SingleStepTests/680x0: skipped, not given"; fi
if [ -n "${3:-}" ]; then
	mkdir -p "$OUT/z80"; python3 "$HERE/test/z80.py" "$3" "$OUT/z80"; lists z80 "SingleStepTests/z80" "$OUT"/z80/*; rm -r "$OUT/z80"
else echo "SingleStepTests/z80: skipped, not given"; fi
echo "not run here: all of test/cpu_mips.sh, test/layout.sh, test/present.sh, test/mutants.sh and the other lists of mistakes"
[ "$bad" = 0 ] && echo "all right" || echo "SOMETHING IS WRONG"
exit "$bad"
