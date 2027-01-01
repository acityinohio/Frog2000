#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout-gate.sh: what decides how often the parts of the six built device
# players push each other out of the caches (docs/design.md 6.11 "Cache layout").
#   all     main()'s stack frame: MAIN_FRAME bytes (default 1072)
#   snes, genesis
#           the functions of the core (genesis: and its data) lie where the
#           order that its build.sh made wants them (layout/placed.py of
#           cores/frog2000-snes and of cores/frog2000-genesis)
# PLAYERS (default $OUT/player) holds the links with symbols; with
# FROG2000_PLAYER_DIR set, each must be the unstripped twin of the player
# there.
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
P=${PLAYERS:-$OUT/player}
MAIN_FRAME=${MAIN_FRAME:-1072}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
printf '# layout reference\nframe %s\n' "$MAIN_FRAME" > "$T/frame.ref"
rc=0
for c in gambatte quicknes genesis snes gpsp_multicore pce_fast; do
	new=$P/frog2000-$c.debug
	[ -f "$new" ] || { echo "FAIL $c: no $new"; rc=1; continue; }
	if [ -n "${FROG2000_PLAYER_DIR:-}" ]; then
		"${X}strip" --strip-all -o "$T/s" "$new"
		cmp -s "$T/s" "$FROG2000_PLAYER_DIR/frog2000-$c" ||
			{ echo "FAIL $c: $new is not the player of $FROG2000_PLAYER_DIR"; rc=1; }
	fi
	sh "$HERE/layout-player.sh" -m -a "$OUT/cores/$c.a" "$T/frame.ref" "$new" || rc=1
done
python3 "$FROG2000/cores/frog2000-snes/layout/placed.py" "$OUT/cores/snes.a" "${X}nm" "$P/frog2000-snes.debug" || rc=1
python3 "$FROG2000/cores/frog2000-genesis/layout/placed.py" "$OUT/cores/genesis.a" "$X" "$P/frog2000-genesis.debug" || rc=1
[ $rc = 0 ] && echo "layout-gate: PASS" || echo "layout-gate: FAIL"
exit $rc
