#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh [--mutants]: the patches of this core change nothing that a game can see, under qemu-user.
#
#   Builds the untouched core (BASELINE=1) and the one with our patches, and compares picture, sound, memory and states
#   of the programs that carts.py makes: 1500 frames with each of two scripts of buttons, and 300 after a state.
#
#   ROMS="FILE ..."   these games too
#   --mutants         also every mutations/*.patch, a mistake in one of our patches: the comparison must fail.  400 frames
#                     with one script are enough for that; MUTANTS="NAME ..." takes only these.
#
# Needs tools/pr-qemu.sh once.  Output: $OUT/small/pce_fast/.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
D=$OUT/small/pce_fast; mkdir -p "$D"

same() { python3 "$HERE/test/core.py" same "$@"; }

BASELINE=1 NOBENCH=1 "$HERE/build.sh" > "$D/build.log"
NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
python3 -I "$HERE/test/carts.py" "$D/carts"
# ROMS is a list on purpose
# shellcheck disable=SC2086
same "$OUT/cores/pce_fast-base.a" "$OUT/cores/pce_fast.a" "$D"/carts/*.pce ${ROMS:-}
[ "${1:-}" = --mutants ] || exit 0

missed=0
for n in ${MUTANTS:-$(cd "$HERE/test/mutations" && ls ./*.patch)}; do
	n=$(basename "$n" .patch)
	VARIANT=$n EXTRA_PATCHES=$HERE/test/mutations/$n.patch NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
	code=0
	same --short "$OUT/cores/pce_fast-base.a" "$OUT/cores/pce_fast-$n.a" "$D"/carts/*.pce > "$D/$n.log" 2>&1 || code=$?
	case $code in
	0) echo "MISSED $n"; missed=1 ;;
	1) echo "caught $n: $(grep -v ': same$' "$D/$n.log" | sed 's/ .*//; s/\.pce$//' | sort -u | tr '\n' ' ')" ;;
	*) echo "BROKEN $n: no verdict"; tail -5 "$D/$n.log"; missed=1 ;;
	esac
done
exit $missed
