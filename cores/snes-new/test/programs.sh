#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/programs.sh [PROGRAMS [SEED]]: random small programs (programs.py says what they do), 100 pictures each, by the fast
# core on the console's processor and by the simple one: every picture, the sound, the memories and a state must be the same.
# 60 PROGRAMS if not given.  From SEED 5001 on they wait for the picture's end, which HDMA moves just before it;
# from 7001 on they ask 4212 in long loops, from 9001 on they do more things that few games do.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu it is skipped.
# JOBS=N: so many processes.  NEWCORE=DIR: another folder than cores/snes-new for the fast one (mutants.sh);
# SIMPLE=FILE: this simple one, built before.  FIRST=1: stop after the first difference.
# CHIP=1: the cartridges have the chip of test/chip.c, and the programs use it (chip.h).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
P=${OUT:-$TOP/build/snes-new}/programs; mkdir -p "$P"		# common.sh has its own OUT
. "$TOP/cores/common.sh"
if [ -n "${CHIP:-}" ]; then CHIP=chip; C="-DCHIP_TEST $HERE/test/chip.c"; else CHIP="" C=""; fi
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "$QEMU" ] || { echo "random programs: skipped, no qemu ($QEMU)"; exit 0; }
[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/snes-new/build.sh gets it"; exit 1; }
I="-I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
RUN="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c"
if [ -z "${SIMPLE:-}" ]; then
	SIMPLE=$P/simple; rm -f "$SIMPLE"
	(cd "$HERE" && gcc -O2 -w '-DPR_CORE="snes-new"' -I. $I $W -o "$SIMPLE" $RUN $C libretro.c machine.c cart.c ppu_ports.c ppu.c apu.c dsp.c -lm) &
fi
python3 "$SRC/cpu_mips.py" "$P/cpu_mips_regs.h" > "$P/cpu_mips.S"
rm -f "$P/fast"
# shellcheck disable=SC2046
(cd "$SRC" && "${X}gcc" $(core_flags O2) -w '-DPR_CORE="snes-new"' -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM -static -no-pie -I. -I"$P" $I $W -o "$P/fast" \
	$RUN $C libretro.c machine.c cart.c ppu_ports.c round.c painter.c sound.c painter_mips.S sound_mips.S spc_mips.S "$P/cpu_mips.S" -lm)
wait
[ -x "$SIMPLE" ] && [ -x "$P/fast" ] || { echo "does not build"; exit 1; }
cat > "$P/one.sh" << 'S'
[ -z "${FIRST:-}" ] || [ ! -s "$P/log" ] || exit 0
python3 "$HERE/test/programs.py" "$1" "$P/$1.sfc" $CHIP || exit 1
timeout 60 "$SIMPLE" "$P/$1.sfc" --frames=100 --save=99 > "$P/$1.simple" 2>&1
timeout 60 setarch -R "$QEMU" -cpu 24Kc "$P/fast" "$P/$1.sfc" --frames=100 --save=99 > "$P/$1.fast" 2>&1
if [ "$(wc -c < "$P/$1.simple")" -lt 1000000 ]; then echo "  WRONG program $1: the simple version does not run it"
elif ! cmp -s "$P/$1.simple" "$P/$1.fast"; then echo "  WRONG program $1: not the same ($(cmp "$P/$1.simple" "$P/$1.fast" 2>&1 | sed 's/.*: *//; s/.* differ/differ/'))"; fi
rm -f "$P/$1.simple" "$P/$1.fast" "$P/$1.sfc"
S
FIRST=${FIRST:-}; export HERE P QEMU SIMPLE FIRST CHIP
n=${1:-60}; from=${2:-1}
seq "$from" $((from + n - 1)) | xargs -P "${JOBS:-$(nproc)}" -I{} sh "$P/one.sh" {} > "$P/log"
sort "$P/log" | head -20
bad=$(grep -c . "$P/log" || true)
echo "$n random programs, 100 pictures each, the fast core and the simple one: $([ "$bad" = 0 ] && echo "all the same" || echo "$bad NOT the same")"
[ "$bad" = 0 ]
