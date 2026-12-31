#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/frog2000-snes/build.sh: frog2000-snes, our own Super NES core, for the console's processor.  Its id is "snes":
# the program on the card is always called frog2000-ID.
#
# Contract (cores/common.sh): $OUT/cores/snes.a, .info, .flags and .order, the order of the functions in memory
# (layout/), which player/build.sh takes when it lies beside the archive.  Then links the benchmark program
# frogbench-snes-frog2000, unless NOBENCH=1.
#
# VARIANT=NAME: snes-NAME.a, and frogbench-snes-NAME.  BASELINE=1: snes-base.a, for scripts that ask every core for one;
# it is the same core, there is no original.  DEFS="-D..." adds defines.  CPU=c: the 65816 of cpu.h instead of the one in
# assembly.  PICTURE=c: the simple painter of ppu.c instead of painter.c.  SOUND=c: the simple sound of apu.c and
# dsp.c instead of sound.c.  Pictures, sound and states are the same.  Only with all three fast ones there is an order,
# and only they may take the place of the card's core: the others need a VARIANT.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
if [ "${BASELINE:-0}" = 1 ]; then NAME=snes-base BENCH=snes-base
elif [ -n "${VARIANT:-}" ]; then NAME=snes-$VARIANT BENCH=$NAME
else NAME=snes BENCH=snes-frog2000; fi
case $NAME:${CPU:-asm}${PICTURE:-fast}${SOUND:-fast} in
snes:asmfastfast | snes-*) ;;
*) echo "CPU=c, PICTURE=c and SOUND=c need VARIANT=NAME: this is the core of the card"; exit 1 ;;
esac
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
CPU=${CPU:-asm}
case $CPU in
asm)
	DEFS="-DCPU_ASM${DEFS:+ $DEFS}"
	python3 "$HERE/cpu_mips.py" "$T/cpu_mips_regs.h" "$HERE/layout/places.txt" > "$T/cpu_mips.S"; R=round
	# shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -c "$T/cpu_mips.S" -o "$T/cpu_mips.o" ;;
c) R="" ;;
*) echo "CPU=$CPU: asm or c"; exit 1 ;;
esac
PICTURE=${PICTURE:-fast}
case $PICTURE in
fast)
	DEFS="${DEFS:+$DEFS }-DPAINTER -DPAINTER_ASM"; P=painter
	# shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -c "$HERE/painter_mips.S" -o "$T/painter_mips.o" ;;
c) P=ppu ;;
*) echo "PICTURE=$PICTURE: fast or c"; exit 1 ;;
esac
SOUND=${SOUND:-fast}
case $SOUND in
fast)
	DEFS="${DEFS:+$DEFS }-DFAST_SOUND -DSOUND_ASM"; S=sound
	# shellcheck disable=SC2046
	for f in sound_mips spc_mips; do "${X}gcc" $(core_flags O2) -c "$HERE/$f.S" -o "$T/$f.o"; done ;;
c) S="apu dsp" ;;
*) echo "SOUND=$SOUND: fast or c"; exit 1 ;;
esac
F="$(core_flags O2) ${DEFS:-}"
# the special chips of the cartridges (chip.h): all C and assembly in chips/ is in the core, and cart.c asks for each chip
# by name: a name that it could do without would leave the file in the archive
CHIPS=$(cat "$HERE"/chips/*.c 2> /dev/null | sed -n 's/^const chip_t chip_\([a-z0-9]*\) = {.*/CHIP(\1)/p' | tr '\n' ' ')
[ -z "$CHIPS" ] || F="$F -DCHIPS=$(echo "$CHIPS" | tr -d ' ')"
for f in "$HERE"/chips/*.S; do
	# shellcheck disable=SC2046
	[ ! -f "$f" ] || "${X}gcc" $(core_flags O2) -I"$HERE" -c "$f" -o "$T/$(basename "$f" .S)_S.o"
done
for f in libretro machine cart ppu_ports $R $P $S $(cd "$HERE" && ls chips/*.c 2> /dev/null); do
	f=${f%.c}
	# shellcheck disable=SC2086
	X=$X sh "$HERE/layout/cc.sh" "$T/${f#chips/}.o" "$HERE/$f.c" $F -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -I"$HERE" -I"$T" -I"$LRINC"
done
n=$("${X}nm" "$T/cart.o" | grep -c ' U chip_') || true
[ "$n" = "$(echo "$CHIPS" | wc -w)" ] || { echo "cart.c does not ask for these chips: $CHIPS"; exit 1; }
# the console's processor does "ins" and "ext" wrong at times (README, "Two instructions that the console does wrong")
python3 "$HERE/check_ins.py" "$T"/*.o || { echo "these can go wrong on the console"; exit 1; }
"${X}ar" rcs "$T/core.a" "$T"/*.o
# without the order the program would only be slower, and nobody would see why: so it goes only when there is none
if [ "$CPU$PICTURE$SOUND" != asmfastfast ]; then
	rm -f "$OUT/cores/$NAME.order"
else
	python3 "$HERE/layout/order.py" "$HERE/layout/places.txt" "${X}readelf" "$T"/*.o > "$T/order"
	mv -f "$T/order" "$OUT/cores/$NAME.order"
fi
mv -f "$T/core.a" "$OUT/cores/$NAME.a"
ABI=$(sed -n 's/^#define STATE_VERSION \([0-9]*\)u.*/\1/p' "$HERE/libretro.c")
# 1000 and up: a state of snes9x2005, the core before this one, is never taken for one of this core
printf 'core=snes abi=%s rate=32000 opt=-O2 patches=none cpu=%s picture=%s sound=%s defs=%s\n' "$((1000 + ABI))" "$CPU" "$PICTURE" "$SOUND" "$(echo "${DEFS:-}" | tr ' ' ',')" \
	> "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

[ "${NOBENCH:-0}" = 1 ] && exit 0
flock "$OUT/cores/.snes-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
