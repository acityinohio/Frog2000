#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/mutate.sh [NAME...]
#   Shows that the gates catch the faults they are meant to catch.  For each
#   test/mutations/NAME.patch (default: all) it copies the built Frog2000 tree
#   $TREES/picodrive (../build.sh first), applies the mutation, rebuilds
#   incrementally with the same flags into $OUT/cores/picodrive-mut-NAME.a
#   and runs test/gate.sh on it for FRAMES (default 600) frames on ROMS
#   (default: the FM pan cartridge for "panblind", test/mkvidedge.py's
#   cartridge for avright/avrows/avclip, every ROM otherwise).
#   A mutation passes the check when gate.sh FAILS; the script prints
#   "caught" or "MISSED" per mutation and exits 1 if any was missed.
#     video     FinalizeLine555 fast path: wrong LSB in repeated groups
#               -> gate V must fail
#     panblind  mono FM mix ignores YM2612 pan (PicoDrive's own mono)
#               -> gate A must fail on the pan cartridge
#     avskip    video-off frames skip emulation instead of rendering
#               -> gate E must fail
#     skipframe video-off frames use PicoDrive's own skipFrame on the MD
#               (no renderer bookkeeping) -> gate E must fail
#     avright   no-draw frames leave x 256..319 of H40 lines unrendered (the
#               first version of 0003) -> gate E must fail on videdge
#     avrows    no-draw frames leave rows 223..239 of V30 frames unrendered
#               -> gate E must fail on videdge
#     avclip    the no-draw right-edge pass draws plane B from x 264, not
#               x 248 -> gate E must fail on videdge (test/selftest.sh too)
#     avvsram   no-draw lines leave out DrawLayer's VSRAM scratch store
#               (column vscroll) -> gate E's state check must fail on
#               test/mkcolscroll.py's cartridge
#     ggpan     the mono mix ignores the sides of the Game Gear's tones
#               (PicoDrive's own mono) -> gate A must fail on the Game Gear
#               cartridge of test/mksmsrom.py
#   and for 0005, gate V must fail on test/mkspritesync.py's cartridge when
#   the sprites of the last parse are used again after:
#     spritebit16  a write to the table with address bit 16 set
#     spritedma    a DMA or VRAM copy         spritefill  a VRAM fill
#     spritereg5   another sprite table       spriteh40   H40 <-> H32
#     sprite128k   a write in 128K mode       spriteframe the vblank
#   or when
#     spritebank   the second bank of HighPreSpr is not filled
#     spritelimit  the last line of a sprite is left out
#     syncline     a write to a line that is not drawn yet does not draw it
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
SRC_TREE=$TREES/picodrive
[ -f "$SRC_TREE/core.a" ] && [ -f "$OUT/cores/picodrive.flags" ] ||
	{ echo "mutate: build the Frog2000 core first (../build.sh)" >&2; exit 1; }
NAMES=${*:-$(cd "$HERE/test/mutations" && ls *.patch | sed 's/\.patch$//')}
missed=0
for n in $NAMES; do
	M=$TREES/picodrive-mut-$n
	rm -rf "$M"; cp -a "$SRC_TREE" "$M"
	patch -s -d "$M/src" -p1 < "$HERE/test/mutations/$n.patch"
	# Makefile.libretro tracks no header dependencies: rebuild every .c
	# that includes a header the mutation changes
	for h in $(sed -n 's#^+++ b/\([^	]*\.h\).*#\1#p' "$HERE/test/mutations/$n.patch"); do
		grep -rlF --include='*.c' "$(basename "$h")" "$M/src" | xargs -r touch
	done
	CF=$(sed "s#$SRC_TREE#$M#g" "$OUT/cores/picodrive.flags")
	make -C "$M/src" -f Makefile.libretro platform=unix STATIC_LINKING=1 STATIC_LINKING_LINK=1 fpic=-fPIC \
		TARGET="$M/core.a" CC="${X}gcc" CXX="${X}g++" AR="${X}ar" CFLAGS="$CF" CXXFLAGS="$CF" \
		PLATFORM_TREMOR=1 NO_CD_MEDIA=1 -j"${JOBS:-2}" > "$M/build.log" 2>&1 ||
		{ tail -20 "$M/build.log" >&2; exit 1; }
	cp "$M/core.a" "$OUT/cores/picodrive-mut-$n.a"
	case $n in
	panblind) R=${ROMS:-$OUT/small/pdgate/fmpan.bin}
		python3 -I "$HERE/test/mkfmrom.py" "$OUT/small/pdgate/fmpan.bin" >/dev/null ;;
	ggpan) R=${ROMS:-$OUT/small/pdgate/gamegear.gg}
		mkdir -p "$OUT/small/pdgate"
		python3 -I "$HERE/test/mksmsrom.py" "$OUT/small/pdgate/gamegear.gg" >/dev/null ;;
	avright|avrows|avclip) R=${ROMS:-$OUT/small/pdgate/videdge.bin}
		mkdir -p "$OUT/small/pdgate"
		python3 -I "$HERE/test/mkvidedge.py" "$OUT/small/pdgate/videdge.bin" >/dev/null ;;
	avvsram) R=${ROMS:-$OUT/small/pdgate/colscroll.bin}
		mkdir -p "$OUT/small/pdgate"
		python3 -I "$HERE/test/mkcolscroll.py" "$OUT/small/pdgate/colscroll.bin" >/dev/null ;;
	sprite*|syncline) R=${ROMS:-$OUT/small/pdgate/spritesync.bin}
		mkdir -p "$OUT/small/pdgate"
		python3 -I "$HERE/test/mkspritesync.py" "$OUT/small/pdgate/spritesync.bin" >/dev/null ;;
	*) R=${ROMS:-} ;;
	esac
	log=$OUT/small/pdgate/mutate-$n.log
	mkdir -p "$OUT/small/pdgate"
	if ROMS="$R" FRAMES=${FRAMES:-600} "$HERE/test/gate.sh" "picodrive-mut-$n" picodrive-base > "$log" 2>&1; then
		echo "MISSED $n: gate.sh passed (log $log)"; missed=1
	else
		echo "caught $n: $(grep -c '^FAIL' "$log") failing checks, first: $(grep -m1 '^FAIL' "$log" | cut -c1-150)"
	fi
done
exit $missed
