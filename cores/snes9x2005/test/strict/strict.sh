#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/strict/strict.sh [-v] [REGEX]   do our test programs only what a Super NES allows?
# test/strict/strict.sh mut [NAME...]
#   Builds Snes9x 2005 (the original, none of our patches) with the checker of
#   strict.c, makes every Super NES program that our generators make (REGEX:
#   only those whose name matches), runs each for FRAMES frames (default 150)
#   and compares what the checker reports with strict.txt.  A program that is
#   not in strict.txt must break no rule; one that is there must break exactly
#   the rules of the first line that names it.  -v: also where, at which
#   address.  With FRAMES below 150 some rules may not be broken yet; only what
#   is new counts then.  The programs are all that genroms.sh, scene.py and
#   mkrom.py make, and those of the player's test and of the generators of single
#   tests (of the random ones some seeds: strict.py, programs()).  Those of
#   oddrom.py are left out: the original core cannot load most of them.
#   A program that keeps to the descriptions runs a second time, on a slower
#   machine (STRICT_PACE in strict.c): it has to show the same pictures there,
#   each for longer.
#   mut: programs with a planted mistake (strict.py): the checker must report
#   each one with the rule that it breaks.
#   Two minutes with JOBS=4 (default), and half a minute for the first build.
#   Exit 0: good; 1: a rule broken or not found; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ -x "$QEMU" ] || { echo "no $QEMU (tools/fetch.sh --qemu)" >&2; exit 2; }
T=$HERE/test/strict; B=$OUT/bench/qemu/frogbench-snes9x2005-strict
mkdir -p "$OUT/snes"
D=$(mktemp -d "$OUT/snes/strict.XXXXXX"); trap 'rm -rf "$D"' EXIT
{
	cat "$T/hooks.patch"
	for f in strict.c strict.h; do diff -u --label /dev/null --label "b/source/$f" /dev/null "$T/$f" || true; done
} > "$D/strict.patch"
P=$OUT/snes/strict.patch
FRAMES=${FRAMES:-150}
case $FRAMES in *[!0-9]*|0*|?) FRAMES=0;; esac
[ "$FRAMES" -ge 60 ] || { echo "FRAMES: a number, 60 or more" >&2; exit 2; }
if [ ! -x "$B" ] || ! cmp -s "$D/strict.patch" "$P"; then
	rm -f "$P"	# a build that stops halfway may leave a new program behind
	VARIANT=strict BASE_PATCHES=1 DEFS= ORDER= EXTRA_PATCHES="$D/strict.patch" sh "$HERE/build.sh" > "$D/log" 2>&1 ||
		{ tail -5 "$D/log" >&2; exit 2; }
	cp "$D/strict.patch" "$P"
fi
JOBS=${JOBS:-4} FRAMES=$FRAMES QEMU=$QEMU BENCH=$B python3 -B -I "$T/strict.py" "$D" "$@"
