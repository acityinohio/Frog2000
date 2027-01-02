#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/genesis-new/build.sh: the new core for Genesis, Master System and Game Gear, for the console's processor (issue
# 40).  It is not on the card: cores/build.sh does not call this script, only test/layout.sh and layout/train.sh do.
# The core that is on the card is cores/picodrive.
#
# Contract (cores/common.sh): $OUT/cores/genesis-new.a, .info and .flags.  To try it in the player on a computer:
#
#   PLAYER_OUT=DIR PLAYER_QEMU_ONLY=1 sh player/build.sh picodrive build/out/cores/genesis-new.a
#
# DEFS="-D..." adds defines, NAME=... gives the archive another name.  Each part has a simple version in C, the
# yardstick, and a fast one: CPU=asm the 68000 (cpu_mips.py, cpu_mips.h), Z80=asm the Z80 (z80_mips.py, z80_mips.h; in
# the small machines z80_small.py, z80_small.h), PICTURE=fast painter.c for picture.c and painter4.c for picture4.c,
# SOUND=fast sound_fast.c for fm.c, psg.c and sound.c.  Pictures, sound and states are the same in each mixture.
#
# With all four fast parts it also writes $OUT/cores/genesis-new.order: where each piece of the code and each block of
# data lies in the finished program, so that they push each other out of the caches least (layout/).  player/build.sh
# takes that file by itself; without it the program does not link.  PLACES=FILE: another list than layout/places.txt.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
NAME=${NAME:-genesis-new}
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
CPU=${CPU:-c} Z80=${Z80:-c} PICTURE=${PICTURE:-c} SOUND=${SOUND:-c}
files="cart libretro machine pads sms vdp vdp4"
defs=${DEFS:-}
ORDER=; [ "$CPU$Z80$PICTURE$SOUND" != asmasmfastfast ] || ORDER=1
export X PLACES="${PLACES:-$HERE/layout/places.txt}"
asm() { # shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -c "$1" -o "$T/$(basename "$1" .S)_S.o"; }
made() { # shellcheck disable=SC2046
	if [ "$ORDER" ]; then sh "$HERE/layout/cc.sh" "$T/$(basename "$1" .S)_S.o" "$1" $(core_flags O2)
	else asm "$1"; fi; }
case $CPU in
asm) defs="$defs -DCPU_ASM"; python3 "$HERE/cpu_mips.py" "$T/cpu_mips_regs.h" > "$T/cpu_mips.S"; made "$T/cpu_mips.S" ;;
c) ;;
*) echo "CPU=$CPU: asm or c"; exit 1 ;;
esac
case $Z80 in
asm) defs="$defs -DZ80_ASM"
	for f in z80_mips z80_small; do python3 "$HERE/$f.py" "$T/${f}_regs.h" > "$T/$f.S"; made "$T/$f.S"; done ;;
c) ;;
*) echo "Z80=$Z80: asm or c"; exit 1 ;;
esac
case $PICTURE in
fast) defs="$defs -DFAST_PICTURE -DPAINTER_ASM"; files="$files painter painter4"
	asm "$HERE/painter_mips.S"; asm "$HERE/painter4_mips.S" ;;
c) files="$files picture picture4" ;;
*) echo "PICTURE=$PICTURE: fast or c"; exit 1 ;;
esac
case $SOUND in
fast) defs="$defs -DFAST_SOUND -DSOUND_ASM"; files="$files sound_fast"; asm "$HERE/sound_mips.S" ;;
c) files="$files fm psg sound" ;;
*) echo "SOUND=$SOUND: fast or c"; exit 1 ;;
esac
F="$(core_flags O2) $defs${ORDER:+ -DPLACED}"
for f in $files; do
	set -- -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -I"$HERE" -I"$T" -I"$LRINC"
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
# 1000 and up: a state of the core on the card is never taken for one of this core
printf 'core=genesis-new abi=%s rate=53267 opt=-O2 patches=none cpu=%s z80=%s picture=%s sound=%s defs=%s\n' "$((1000 + ABI))" "$CPU" "$Z80" "$PICTURE" "$SOUND" \
	"$(echo "${DEFS:-}" | tr ' ' ',')" \
	> "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"
