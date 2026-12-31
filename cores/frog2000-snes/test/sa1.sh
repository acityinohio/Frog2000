#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sa1.sh [PROGRAMS [SEED]]: the SA-1.
#
#   on this computer: sa1.c, what the descriptions and the photos of real cartridges say
#   PROGRAMS random cartridges (sa1_programs.py), 60 if not given: programs for both processors, 100 pictures each.  In the
#   middle a state is loaded (back.c), then 20 pictures more from another one in a new core; in every fourth the reset button
#   is pressed.  The fast core on the console's processor gives every picture, the sound, the memories and the state like the
#   simple one here
#
# The second part needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without them it is skipped, and
# said so.  With the game: test/gate.sh.
# JOBS=N: so many processes.  PART=host or programs: only that one.  NEWCORE=DIR: another folder than cores/frog2000-snes
# (sa1_mutants.sh).  SIMPLE=FILE: this simple core, OBJ=DIR: these objects for all of the fast one but the chip, both built
# before.  FIRST=1: stop after the first difference.  CFLAGS: instead of the checks of the compiler.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
R=${OUT:-$TOP/build/frog2000-snes}/sa1; mkdir -p "$R"		# common.sh has its own OUT
bad=0
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	(cd "$SRC" && ${CC:-gcc} ${CFLAGS:--O1 -g -Wall -Wextra ${WERROR--Werror} -Wno-unused-function -fsanitize=address,undefined} -o "$R/host" \
		test/sa1.c chips/sa1.c cart.c ppu_ports.c ppu.c apu.c dsp.c -lm)
	timeout 100 "$R/host" || bad=1
fi
[ "${PART:-programs}" = programs ] || exit $bad
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
if [ ! -x "$QEMU" ] || ! command -v "${X}gcc" > /dev/null; then
	echo "random programs for the SA-1: skipped, no qemu ($QEMU) or no toolchain"; exit $bad
fi
[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/frog2000-snes/build.sh gets it"; exit 1; }
I="-I. -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime,--wrap=retro_run"
RUN="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c $HERE/test/back.c"
F="$(core_flags O2) -w -DPR_CORE=\"snes\" -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM"
if [ -z "${SIMPLE:-}" ]; then
	SIMPLE=$R/simple; rm -f "$SIMPLE"
	# shellcheck disable=SC2086
	(cd "$HERE" && gcc -O2 -w '-DPR_CORE="snes"' $I $W -o "$SIMPLE" $RUN libretro.c machine.c cart.c ppu_ports.c ppu.c apu.c dsp.c chips/sa1.c -lm) &
fi
if [ -z "${OBJ:-}" ]; then
	OBJ=$R/o; mkdir -p "$OBJ"
	python3 "$SRC/cpu_mips.py" "$R/cpu_mips_regs.h" > "$R/cpu_mips.S"
	for f in $RUN libretro.c machine.c cart.c ppu_ports.c round.c painter.c sound.c painter_mips.S sound_mips.S spc_mips.S "$R/cpu_mips.S"; do
		o=$(basename "$f"); rm -f "$OBJ/${o%.*}.o"
		# shellcheck disable=SC2086
		(cd "$SRC" && "${X}gcc" $F $I -I"$R" -c "$f" -o "$OBJ/${o%.*}.o") &
	done
fi
wait
rm -f "$R/fast"
# shellcheck disable=SC2086
(cd "$SRC" && "${X}gcc" $F $I -I"$OBJ/.." -static -no-pie $W -o "$R/fast" chips/sa1.c "$OBJ"/*.o -lm)
[ -x "$SIMPLE" ] && [ -x "$R/fast" ] || { echo "does not build"; exit 1; }
cat > "$R/one.sh" << 'S'
[ -z "${FIRST:-}" ] || [ ! -s "$R/log" ] || exit 0
python3 "$HERE/test/sa1_programs.py" "$1" "$R/$1.sfc" || exit 1
P=$1
both() {	# ARGUMENTS: both versions with them
	a=0; timeout 60 "$SIMPLE" "$R/$P.sfc" "$@" > "$R/$P.simple" 2>&1 || a=$?
	b=0; timeout 60 setarch -R "$QEMU" -cpu 24Kc "$R/fast" "$R/$P.sfc" "$@" > "$R/$P.fast" 2>&1 || b=$?
	if [ "$a$b" != 00 ]; then echo "  WRONG program $P: the simple version stops with $a, the fast one with $b"
	elif ! cmp -s "$R/$P.simple" "$R/$P.fast"; then echo "  WRONG program $P: not the same ($(cmp "$R/$P.simple" "$R/$P.fast" 2>&1 | sed 's/.*: *//; s/.* differ/differ/'))"; fi
}
if [ $((P % 4)) = 0 ]; then r=--reset=15; else r=; fi	# the reset button
BACK=30:70 both --frames=100 --save=60 $r
# the state of the simple version, for both
python3 -c '
import struct, sys
d, i = open(sys.argv[1], "rb").read(), 0
while i + 16 <= len(d):
    kind, n = d[i + 4], struct.unpack_from("<I", d, i + 12)[0]
    if kind == 83: open(sys.argv[2], "wb").write(d[i + 16:i + 16 + n])	# S
    i += 16 + n
' "$R/$P.simple" "$R/$P.state"
if [ -s "$R/$P.state" ]; then both --frames=20 --load="$R/$P.state"; else echo "  WRONG program $P: no state"; fi
rm -f "$R/$P.simple" "$R/$P.fast" "$R/$P.sfc" "$R/$P.state"
S
FIRST=${FIRST:-}; export HERE R QEMU SIMPLE FIRST
n=${1:-60}; from=${2:-1}
seq "$from" $((from + n - 1)) | xargs -P "${JOBS:-$(nproc)}" -I{} sh "$R/one.sh" {} > "$R/log"
sort "$R/log" | head -20
wrong=$(grep -c . "$R/log" || true)
echo "$n random programs for the SA-1, 100 pictures each, the fast core and the simple one: $([ "$wrong" = 0 ] && echo "all the same" || echo "$wrong NOT the same")"
[ "$wrong" = 0 ] || bad=1
exit $bad
