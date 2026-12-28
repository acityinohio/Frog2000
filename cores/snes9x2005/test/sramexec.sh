#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sramexec.sh ARCHIVE
#   Verifier's layout test for save states.  test/mksramexec.py builds a
#   HiROM ROM that runs its main loop from SRAM ($30:6000), where Snes9x
#   keeps CPU.PCBase = Memory.SRAM - 0x6000 (below the SRAM buffer).  For
#   each save point F the state is loaded into a fresh core instance twice:
#   with the saving process's buffer layout (L) and with a different one
#   (Lgap: test/vfstate.c built with -DVF_WRAP, every allocation >= 64 KiB is
#   preceded by a 4 KiB filler, so RAM and SRAM are no longer adjacent, as
#   on the device where each allocation is its own NOMMU mapping).  Both must
#   equal the never-saved run (P) on video and RAM (audio is not compared:
#   the ROM is silent, and upstream's format loses the audio-sample
#   accumulator).  Exit 1 on any difference.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
build_lrc
T=$OUT/snes/tools; mkdir -p "$T" "$OUT/snes/roms"
B=$T/vfstate-wrap-$A
F="$(core_flags O2)"
${X}gcc $F -DVF_WRAP -std=c11 -Wall -Wextra -Werror -I"$LRINC" -c "$HERE/test/vfstate.c" -o "$B.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=calloc -o "$B" "$B.o" \
	"$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>&1 | grep -v 'linking abicalls files with non-abicalls' || true
R=$OUT/snes/roms/sramexec.sfc
python3 -I "$HERE/test/mksramexec.py" "$R"
S=$(mktemp); trap 'rm -f "$S"' EXIT
bad=0
for F in ${POINTS:-60 61 100 200}; do
	"$QEMU" -cpu 24Kc "$B" savef "$R" "$F" "$S"
	p=$("$QEMU" -cpu 24Kc "$B" pure "$R" "$F" 20 | sed 's/ a=[^ ]*//; s/^P //')
	l=$("$QEMU" -cpu 24Kc "$B" loadat "$R" "$F" 20 "$S" | sed 's/ a=[^ ]*//; s/^L //')
	g=$(VF_GAP=1 "$QEMU" -cpu 24Kc "$B" loadat "$R" "$F" 20 "$S" | sed 's/ a=[^ ]*//; s/^L //')
	r=PASS; { [ "$l" = "$p" ] && [ "$g" = "$p" ]; } || { r=FAIL; bad=$((bad + 1)); }
	echo "$r F=$F pure[$p] load[$l] load-other-layout[$g]"
done
echo "sramexec $A: $bad failed"
[ $bad = 0 ]
