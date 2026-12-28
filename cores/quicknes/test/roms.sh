#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/roms.sh: writes the NES gate ROM list, one "KEY PATH" line per ROM,
# to $OUT/small/quicknes/roms.list and prints its path.  No ROM is copied.
#
#   bench/*   frogbench SD card set (super_tilt_bro_E, thwaite)
#   ntr/...   every .nes in christopherpow/nes-test-roms (git clone into
#             $NES_ROMS_NTR, default build/ext/nes-test-roms),
#             key = path below the clone without .nes
# Env NES_ROMS_BENCH / NES_ROMS_NTR override the directories; a missing
# directory is skipped with a note.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
SCR=$FROG2000/build
BENCH=${NES_ROMS_BENCH:-$SCR/roms/nes}
NTR=${NES_ROMS_NTR:-$SCR/ext/nes-test-roms}
D=$OUT/small/quicknes; mkdir -p "$D"
L=$D/roms.list.tmp; : > "$L"
note() { echo "roms.sh: $*" >&2; }
if [ -d "$BENCH" ]; then
	for f in "$BENCH"/*.nes; do
		[ -f "$f" ] && echo "bench/$(basename "$f" .nes) $f" >> "$L"
	done
else note "no bench ROMs at $BENCH"; fi
if [ -d "$NTR" ]; then
	(cd "$NTR" && find . -iname '*.nes' -type f | sed 's|^\./||' | LC_ALL=C sort) |
	while IFS= read -r r; do
		printf 'ntr/%s %s\n' "$(printf %s "$r" | sed 's/\.[nN][eE][sS]$//' | tr ' ' '_')" "$NTR/$r"
	done >> "$L"
else note "no nes-test-roms at $NTR (git clone https://github.com/christopherpow/nes-test-roms)"; fi
mv -f "$L" "$D/roms.list"
echo "$D/roms.list"
