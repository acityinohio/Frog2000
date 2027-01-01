#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/frog2000-gb/build.sh: our own core for Game Boy and Game Boy Color, for the console's processor (issue 172).
# It is not on the card yet: cores/build.sh does not call this script.  The core that is on the card is cores/gambatte.
#
# Contract (cores/common.sh): $OUT/cores/gb.a, .info and .flags.  To try it in the player on a computer:
#
#   PLAYER_OUT=DIR PLAYER_QEMU_ONLY=1 sh player/build.sh gambatte build/out/cores/gb.a
#
# KIND=simple builds the simple version, the judge.  For comparisons single parts of the fast one can be taken from there:
# CPU=c (cpu_run.c), PICTURE=c (test/lcd_slow.c with lcd.c), SOUND=c (sound.c).  DEFS="-D..." adds defines, NAME=... gives
# the archive another name.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
NAME=${NAME:-gb}
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
F="$(core_flags O2) ${DEFS:-}"
KIND=${KIND:-fast} CPU=${CPU:-asm} PICTURE=${PICTURE:-asm} SOUND=${SOUND:-asm}
C="cart lcd_rgb libretro" S=""
if [ "$KIND" = simple ]; then
	C="$C machine lcd sound" CPU=c PICTURE=c SOUND=c
else
	C="$C machine_fast"
	case $CPU in
	asm) python3 "$HERE/sm83_mips.py" > "$T/sm83_mips.S"; S="$T/sm83_mips.S" ;;
	c) C="$C cpu_run" ;;
	*) echo "CPU=$CPU: asm or c"; exit 1 ;;
	esac
	case $PICTURE in
	asm) C="$C lcd_fast painter" S="$S $HERE/painter_mips.S" ;;
	c) C="$C test/lcd_slow" ;;
	*) echo "PICTURE=$PICTURE: asm or c"; exit 1 ;;
	esac
	case $SOUND in
	asm) C="$C sound_fast" S="$S $HERE/sound_mips.S" ;;
	c) C="$C sound" ;;
	*) echo "SOUND=$SOUND: asm or c"; exit 1 ;;
	esac
fi
for f in $C; do
	# shellcheck disable=SC2086
	"${X}gcc" $F -std=gnu11 -Wall -Wextra -Werror -I"$HERE" -I"$LRINC" -c "$HERE/$f.c" -o "$T/$(basename "$f").o"
done
for f in $S; do
	# shellcheck disable=SC2086
	"${X}gcc" $F -I"$HERE" -c "$f" -o "$T/$(basename "$f" .S).o"
done
# the console's processor does "ins" and "ext" wrong at times (docs/hardware.md, "Processor")
python3 "$HERE/../frog2000-snes/check_ins.py" "$T"/*.o || { echo "these can go wrong on the console"; exit 1; }
"${X}ar" rcs "$T/core.a" "$T"/*.o
mv -f "$T/core.a" "$OUT/cores/$NAME.a"
ABI=$(sed -n 's/^#define STATE_VERSION \([0-9]*\)u.*/\1/p' "$HERE/libretro.c")
# 1000 and up: a state of the core before this one is never taken for one of this core
printf 'core=gb abi=%s rate=32000 opt=-O2 patches=none kind=%s cpu=%s picture=%s sound=%s defs=%s\n' "$((1000 + ABI))" \
	"$KIND" "$CPU" "$PICTURE" "$SOUND" "$(echo "${DEFS:-}" | tr ' ' ',')" \
	> "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"
