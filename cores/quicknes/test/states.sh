#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/states.sh [--mutants]: a save state goes on as the game would have, and
# older states load as before (patch 0007), under qemu-user.
#
#   Builds the shipped core's twin without FROGOS_STATES (quicknes-nostates,
#   what older cards have), links tools/pr-run.c with both and runs
#   states.py: eight cartridges made there, among them mapper 30 and boards
#   with four screens, and the games of ROMS.
#
#   ROMS=FILE    also "KEY PATH" lines (as test/roms.sh writes them)
#   --mutants    also every test/mutations/state-*.patch: the check must fail
#   QEMU, JOBS   as for gate.sh
#
# Run ../build.sh first.  Output: $OUT/small/quicknes/states/.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
command -v "$QEMU" > /dev/null || { echo "states.sh: no $QEMU (tools/fetch.sh --qemu, or set QEMU)" >&2; exit 1; }
[ -f "$OUT/cores/quicknes.a" ] || { echo "states.sh: run ../build.sh first" >&2; exit 1; }
D=$OUT/small/quicknes/states; mkdir -p "$D"
build_lrc

link() { # ARCHIVE: tools/pr-run.c with it
	for f in tools/pr-run.c lib/src/frog_coreopts.c; do
		${X}gcc $(core_flags O2) -DPR_CORE='"quicknes"' -I"$FROG2000/lib/include" \
			-I"$DEPS/libretro-common/include" -c "$FROG2000/$f" -o "$D/$1-$(basename "$f" .c).o"
	done
	${X}g++ $(core_flags O2) -static -no-pie -Wl,--gc-sections \
		-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime -o "$D/$1" \
		"$D/$1-pr-run.o" "$D/$1-frog_coreopts.o" "$OUT/cores/$1.a" "$OUT/cores/lrc.a" -lm 2>&1 |
		grep -v 'linking abicalls files with non-abicalls' || true
	test -x "$D/$1"
}
check() { # ARCHIVE [ROMS]
	python3 -I "$HERE/test/states.py" --qemu="$QEMU" --jobs="${JOBS:-$(nproc)}" ${2:+--roms="$2"} "$D/$1" "$D/quicknes-nostates"
}

VARIANT=nostates DEFS=-DFROGOS_AUDIO_32K NOBENCH=1 "$HERE/build.sh" > "$D/build.log"
rm -f "$D/quicknes" "$D/quicknes-nostates"
link quicknes; link quicknes-nostates
check quicknes "${ROMS:-}"
[ "${1:-}" = --mutants ] || exit 0

missed=0
for p in "$HERE"/test/mutations/state-*.patch; do
	n=$(basename "$p" .patch)
	rm -f "$D/quicknes-$n"
	VARIANT=$n EXTRA_PATCHES=$p NOBENCH=1 "$HERE/build.sh" >> "$D/build.log"
	link "quicknes-$n"
	if check "quicknes-$n" > "$D/$n.log" 2>&1; then
		echo "MISSED $n"; missed=1
	elif grep -q '^FAIL ' "$D/$n.log"; then
		echo "caught $n: $(grep -c '^FAIL ' "$D/$n.log") x, first: $(grep -m1 '^FAIL ' "$D/$n.log")"
	else
		echo "BROKEN $n: no verdict"; tail -5 "$D/$n.log"; missed=1
	fi
done
exit $missed
