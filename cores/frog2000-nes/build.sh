#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/frog2000-nes/build.sh: frog2000-nes, our own NES core, for the console's processor.  Its id is "nes": the program
# on the card is always called frog2000-ID.  It is not on the card yet: cores/build.sh does not call this script.
#
# Contract (cores/common.sh): $OUT/cores/nes.a, .info and .flags.
#
# VARIANT=NAME: nes-NAME.a.  BASELINE=1: nes-base.a, for scripts that ask every core for one; it is the same core, there
# is no original.  DEFS="-D..." adds defines.  Each part has a simple version in C, the yardstick, and a fast one:
#
#   CPU=asm        cpu_mips.py writes the processor in assembly, cpu_mips.h puts it into machine.c     CPU=c      cpu.h
#   PICTURE=fast   lines.c, painter.c and painter_mips.S on top of ppu.c (-DFAST_PICTURE)               PICTURE=c  ppu.c
#   SOUND=fast     sound_fast.c and sound_mips.S on top of apu.c (-DFAST_SOUND)                         SOUND=c    apu.c
#
# Pictures, sound and states are the same in each mixture, to the byte.  The fast ones are not written yet, so c is what
# you get if you say nothing.
#
# With all three fast parts it also writes $OUT/cores/nes.order: where each piece of the code and each block of data lies
# in the finished program, so that they push each other out of the caches least (layout/).  player/build.sh takes that
# file by itself; without it the program does not link.  PLACES=FILE: another list than layout/places.txt.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
if [ "${BASELINE:-0}" = 1 ]; then NAME=nes-base
elif [ -n "${VARIANT:-}" ]; then NAME=nes-$VARIANT
else NAME=nes; fi
CPU=${CPU:-c} PICTURE=${PICTURE:-c} SOUND=${SOUND:-c}
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
files="libretro machine cart boards cartsound colours ppu apu"
defs=${DEFS:-}
there() { for f; do [ -f "$HERE/$f" ] || { echo "$NAME: $f is not written yet"; exit 1; }; done; }
ORDER=; [ "$CPU$PICTURE$SOUND" != asmfastfast ] || ORDER=1
export X PLACES="${PLACES:-$HERE/layout/places.txt}"
asm() { # shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -I"$HERE" -I"$T" -c "$1" -o "$T/$(basename "$1" .S)_S.o"; }
case $CPU in
asm) there cpu_mips.py cpu_mips.h; defs="$defs -DCPU_ASM"
	python3 "$HERE/cpu_mips.py" "$T/cpu_mips_regs.h" ${ORDER:+"$PLACES"} > "$T/cpu_mips.S"; asm "$T/cpu_mips.S" ;;
c) ;;
*) echo "CPU=$CPU: asm or c"; exit 1 ;;
esac
case $PICTURE in
fast) there lines.c painter.c painter_mips.S; defs="$defs -DFAST_PICTURE -DPAINTER_ASM"
	files="$files lines painter"; asm "$HERE/painter_mips.S" ;;
c) ;;
*) echo "PICTURE=$PICTURE: fast or c"; exit 1 ;;
esac
case $SOUND in
fast) there sound_fast.c sound_mips.S; defs="$defs -DFAST_SOUND -DSOUND_ASM"
	files="$files sound_fast"; asm "$HERE/sound_mips.S" ;;
c) ;;
*) echo "SOUND=$SOUND: fast or c"; exit 1 ;;
esac
F="$(core_flags O2) $defs"
for f in $files; do
	set -- -std=gnu11 -Wall -Wextra -Werror -I"$HERE" -I"$T" -I"$LRINC"
	# shellcheck disable=SC2086
	if [ "$ORDER" ]; then sh "$HERE/layout/cc.sh" "$T/$f.o" "$HERE/$f.c" $F "$@"
	else "${X}gcc" $F "$@" -c "$HERE/$f.c" -o "$T/$f.o"; fi
done
# the console's processor does "ins" and "ext" wrong at times (docs/hardware.md, "Processor")
python3 "$HERE/../frog2000-snes/check_ins.py" "$T"/*.o || { echo "these can go wrong on the console"; exit 1; }
"${X}ar" rcs "$T/core.a" "$T"/*.o
if [ "$ORDER" ]; then
	python3 "$HERE/layout/shared.py" order.py "$PLACES" "${X}readelf" "$T"/*.o > "$T/order"
	python3 "$HERE/layout/data.py" "$PLACES" "${X}readelf" "$T"/*.o >> "$T/order"
	mv -f "$T/order" "$OUT/cores/$NAME.order"
else
	rm -f "$OUT/cores/$NAME.order"
fi
mv -f "$T/core.a" "$OUT/cores/$NAME.a"
ABI=$(sed -n 's/^#define STATE_VERSION \([0-9]*\)u.*/\1/p' "$HERE/libretro.c")
# 1000 and up: a state of the core before this one is never taken for one of this core
printf 'core=nes abi=%s rate=32000 opt=-O2 patches=none cpu=%s picture=%s sound=%s defs=%s\n' "$((1000 + ABI))" "$CPU" "$PICTURE" \
	"$SOUND" "$(echo "${DEFS:-}" | tr ' ' ',')" > "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"
