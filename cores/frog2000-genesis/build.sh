#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/frog2000-genesis/build.sh: frog2000-genesis, our own core for Genesis, Master System and Game Gear, for the
# console's processor.  Its id is "genesis": the program on the card is always called frog2000-ID.
#
# Contract (cores/common.sh): $OUT/cores/genesis.a, .info, .flags and .order: where each piece of the code and each block
# of data lies in the finished program, so that they push each other out of the caches least (layout/).  player/build.sh
# takes that file when it lies beside the archive; without it the program does not link.  Then links the benchmark
# program frogbench-genesis-frog2000, unless NOBENCH=1.
#
# VARIANT=NAME: genesis-NAME.a, and frogbench-genesis-NAME.  BASELINE=1: genesis-base.a, for scripts that ask every core
# for one; it is the same core, there is no original.  DEFS="-D..." adds defines, PLACES=FILE takes another list than
# layout/places.txt.  Each part has a fast version, which is built, and a simple one in C, the yardstick.  CPU=c: the
# 68000 of m68k.h instead of cpu_mips.py and cpu_mips.h.  Z80=c: the Z80 of z80.h instead of z80_mips.py and z80_mips.h,
# and in the small machines of z80_small.py and z80_small.h.  PICTURE=c: picture.c and picture4.c instead of painter.c
# and painter4.c.  SOUND=c: fm.c, psg.c and sound.c instead of sound_fast.c.  Pictures, sound and states are the same in
# each mixture.  Only with all four fast ones there is an order, and only they may take the place of the card's core: the
# others need a VARIANT.  The simple version, as the tests of the benchmark want it:
#
#   VARIANT=ref1 CPU=c Z80=c PICTURE=c SOUND=c NOBENCH=1 sh cores/frog2000-genesis/build.sh
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"
if [ "${BASELINE:-0}" = 1 ]; then NAME=genesis-base BENCH=genesis-base
elif [ -n "${VARIANT:-}" ]; then NAME=genesis-$VARIANT BENCH=$NAME
else NAME=genesis BENCH=genesis-frog2000; fi
CPU=${CPU:-asm} Z80=${Z80:-asm} PICTURE=${PICTURE:-fast} SOUND=${SOUND:-fast}
ORDER=; [ "$CPU$Z80$PICTURE$SOUND" != asmasmfastfast ] || ORDER=1
[ "$ORDER" ] || [ "$NAME" != genesis ] ||
	{ echo "CPU=c, Z80=c, PICTURE=c and SOUND=c need VARIANT=NAME: this is the core of the card"; exit 1; }
[ -f "$LRINC/libretro.h" ] || clone libretro-common https://github.com/libretro/libretro-common.git \
	9e2af2c23ff2595f096e2f591ea49a9bcb65401d
T=$(mktemp -d "$TREES/$NAME.XXXXXX")
trap 'rm -rf "$T"' EXIT
files="cart libretro machine pads sms vdp vdp4"
defs=${DEFS:-}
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
# 1000 and up: a state of PicoDrive, the core before this one, is never taken for one of this core
printf 'core=genesis abi=%s rate=53267 opt=-O2 patches=none cpu=%s z80=%s picture=%s sound=%s defs=%s\n' "$((1000 + ABI))" "$CPU" "$Z80" "$PICTURE" "$SOUND" \
	"$(echo "${DEFS:-}" | tr ' ' ',')" \
	> "$OUT/cores/$NAME.info"
printf '%s\n' "$F" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

[ "${NOBENCH:-0}" = 1 ] && exit 0
flock "$OUT/cores/.genesis-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
