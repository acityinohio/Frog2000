#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/spclock.sh REF TEST [FRAMES]
#   test/lockstep.sh REF TEST on the SPC700 catch-up probe ROMs of
#   test/spcsync.py (variants 0-7: port write, variable delay, then DMA /
#   WAI / port read / nothing; 16-23: 1-byte DMA probe) instead of
#   $OUT/snes/roms.list, FRAMES (default 300) frames each.  They hit the
#   sync points of patch 0007 (-DSPC_CATCHUP) that the gate ROMs miss: a
#   mutant without dma.c's sync diverges only on 16-23, one without the
#   idle-loop sync on all of them.  ROMs and list in $OUT/snes/spcsync/
#   (not in the repository); results in
#   $OUT/snes/lockstep/REF--TEST-spcsync/summary.txt; exit 1 unless every
#   ROM passes.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 2 ] || { echo "usage: spclock.sh REF TEST [FRAMES]" >&2; exit 2; }
R=$OUT/snes/spcsync; mkdir -p "$R"
: > "$R/roms.list"
for v in 0 1 2 3 4 5 6 7 16 17 18 19 20 21 22 23; do
	python3 "$HERE/test/spcsync.py" "$R/spcsync$v.sfc" --variant $v > /dev/null
	echo "spcsync/v$v $R/spcsync$v.sfc" >> "$R/roms.list"
done
# lockstep.sh reads $OUT/snes/roms.list: run a copy that reads ours
sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$R/roms.list|g" \
	-e 's|D=$OUT/snes/lockstep/$A--$B;|D=$OUT/snes/lockstep/$A--$B-spcsync;|' \
	"$HERE/test/lockstep.sh" > "$R/lockstep-spcsync.sh"
grep -q -- '-spcsync;' "$R/lockstep-spcsync.sh" || { echo "spclock.sh: lockstep.sh changed" >&2; exit 2; }
sh "$R/lockstep-spcsync.sh" "$1" "$2" "${3:-300}"
