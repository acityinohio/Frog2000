#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/roms.sh: writes the SNES gate ROM list, one "KEY PATH" line per ROM,
# to $OUT/snes/roms.list (and prints its path).  No ROM is copied into the
# repository; generated GSU ROMs are written to $OUT/snes/roms/.
#
#   homebrew/*      frogbench SD card set (gothicvania, kannagi, moonbase)
#   pl/...          every PeterLemon SNES ROM (CPUTest/CPU: 23, CPUTest/SPC700:
#                   7, CHIP/GSU: 58, PPU: 47, others: 29), key = path below plsnes
#   gsu/gsu_alu, gsu/gsu_plot      Super FX cost ROMs (gen/gsu/roms/mkrom.py makes them)
# Env: SNES_ROMS_HOMEBREW, SNES_ROMS_PL, SNES_ROMS_GSU override
# the source directories.  A missing source fails the script (exit 1, no
# list written) unless ALLOW_MISSING=1, which skips it with a note.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
SCR=$FROG2000/build
HB=${SNES_ROMS_HOMEBREW:-$SCR/roms/snes}
PL=${SNES_ROMS_PL:-$SCR/ext/plsnes}
D=$OUT/snes; mkdir -p "$D/roms"
GSU=${SNES_ROMS_GSU:-$D/roms}
[ "$GSU" != "$D/roms" ] || [ "$GSU/gsu_plot.sfc" -nt "$HERE/gen/gsu/roms/mkrom.py" ] || (cd "$D/roms" && python3 -I "$HERE/gen/gsu/roms/mkrom.py")
L=$D/roms.list.tmp; : > "$L"

MISSING=0
note() { echo "roms.sh: $*" >&2; MISSING=1; }
if [ -d "$HB" ]; then
	for f in "$HB"/*.sfc "$HB"/*.smc; do
		[ -f "$f" ] && echo "homebrew/$(basename "$f" | sed 's/\.[^.]*$//') $f" >> "$L"
	done
else note "no homebrew ROMs at $HB"; fi
if [ -d "$PL" ]; then
	(cd "$PL" && find . \( -name '*.sfc' -o -name '*.smc' \) | sed 's|^\./||' | LC_ALL=C sort) |
	while read -r r; do echo "pl/$(echo "$r" | sed 's/\.[^.]*$//') $PL/$r"; done >> "$L"
else note "no PeterLemon ROMs at $PL (git clone https://github.com/PeterLemon/SNES)"; fi
for n in gsu_alu gsu_plot; do
	if [ -f "$GSU/$n.sfc" ]; then echo "gsu/$n $GSU/$n.sfc" >> "$L"; else note "missing $GSU/$n.sfc"; fi
done
if [ $MISSING = 1 ] && [ "${ALLOW_MISSING:-0}" != 1 ]; then
	rm -f "$L"; echo "roms.sh: sources missing (ALLOW_MISSING=1 to skip them)" >&2; exit 1
fi
mv "$L" "$D/roms.list"
echo "$D/roms.list"
