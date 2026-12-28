#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh [--mutants]: the patches of this core change nothing that a game can see, under qemu-user.
#
#   Builds the untouched core (BASELINE=1) and the one with our patches, and compares picture, sound, memory and states
#   of the programs that carts.py makes: 1500 frames with each of two scripts of buttons, and 300 after a state.  The one
#   with the switch of Street Fighter II is compared with a build that has only the patch for its six buttons.
#   Then every program again with frames left out that nobody would see: nothing else may change.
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

core() { python3 "$HERE/test/core.py" "$@"; }
A=$OUT/cores/pce_fast

# compare ARCHIVE [--short]: 0 the same, 1 not, 2 no verdict
compare() {
	new=$1; shift
	code=0
	# ROMS is a list on purpose
	# shellcheck disable=SC2086
	core same "$@" "$A-base.a" "$new" "$D/carts/tiles.pce" "$D/carts/sprites.pce" "$D/carts/banks.pce" "$D/carts/populous.pce" ${ROMS:-} || code=$?
	[ $code = 0 ] && { core same "$@" "$A-six.a" "$new" "$D/carts/sf2.pce" || code=$?; }
	# shellcheck disable=SC2086
	[ $code = 0 ] && { core skip "$@" "$new" "$D"/carts/*.pce ${ROMS:-} || code=$?; }
	return $code
}

BASELINE=1 NOBENCH=1 "$HERE/build.sh" > "$D/build.log"
VARIANT=six DEFS=-DFROGOS_SF2_PAD CPU_OPT=O2 NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
python3 -I "$HERE/test/carts.py" "$D/carts"
compare "$A.a"
code=0
core same --short "$A-base.a" "$A-six.a" "$D/carts/sf2.pce" > "$D/six.log" 2>&1 || code=$?
[ $code = 1 ] || { echo "gate.sh: the pad with six buttons is like the one with two" >&2; exit 1; }
[ "${1:-}" = --mutants ] || exit 0

missed=0
ROMS=
for n in ${MUTANTS:-$(cd "$HERE/test/mutations" && ls ./*.patch)}; do
	n=$(basename "$n" .patch)
	VARIANT=$n EXTRA_PATCHES=$HERE/test/mutations/$n.patch NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
	code=0
	compare "$A-$n.a" --short > "$D/$n.log" 2>&1 || code=$?
	case $code in
	0) echo "MISSED $n"; missed=1 ;;
	1) echo "caught $n: $(grep -v ': same$' "$D/$n.log" | sed 's/ .*//; s/\.pce$//' | sort -u | tr '\n' ' ')" ;;
	*) echo "BROKEN $n: no verdict"; tail -5 "$D/$n.log"; missed=1 ;;
	esac
done
exit $missed
