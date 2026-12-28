#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cliphash.sh ARCHIVE_A ARCHIVE_B FRAMES KEY_REGEX
#   For a ROM whose video hash differs between two builds only because the
#   frontend was told to read below the core's picture buffer (one frame with
#   pitch 2048 and height 448 when a game leaves interlace mode mid-frame:
#   pl/Games/MonsterFarmJump, frame 517): runs test/snesshot.c with SNES_CLIP
#   on both archives ($OUT/cores/NAME.a) and compares the hashes of the rows
#   inside the buffer, and the audio hashes.  Exit 0: equal.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
export SNES_CLIP=1
for a in "$1" "$2"; do
	rm -rf "$OUT/snes/shots/$a"
	sh "$HERE/test/shots.sh" "$a" "$3" "$4" >/dev/null 2>&1 || true
	grep -ah 'clip:\|video_hash=' "$OUT/snes/shots/$a"/*.txt > "$OUT/snes/shots/$a.clip" || { echo "$a: no output" >&2; exit 2; }
	echo "== $a"; cat "$OUT/snes/shots/$a.clip"
done
cmp -s "$OUT/snes/shots/$1.clip" "$OUT/snes/shots/$2.clip" && echo "cliphash: equal -> PASS" || { echo "cliphash: DIFFERENT -> FAIL"; exit 1; }
