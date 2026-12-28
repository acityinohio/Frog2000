#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout-gate.sh: where the five built device players put their core in the
# caches (docs/design.md 6.11 "Cache layout").
#   SNES    layout-player.sh against LAYOUT_REF_SNES (default
#           test/layout/snes9x2005.ref, the link the core was measured in; a
#           player/frog2000-snes9x2005.debug works too).  Everything must be in
#           place modulo 8 KiB; only .sbss may differ (two words of the core
#           that no pad reaches: they stand before the pads)
#   others  main()'s stack frame only: MAIN_FRAME bytes (default 1072)
# PLAYERS (default $OUT/player) holds the links with symbols; with
# FROG2000_PLAYER_DIR set, each must be the unstripped twin of the player
# there.
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
P=${PLAYERS:-$OUT/player}
RS=${LAYOUT_REF_SNES:-$HERE/layout/snes9x2005.ref}
MAIN_FRAME=${MAIN_FRAME:-1072}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
printf '# layout reference\nframe %s\n' "$MAIN_FRAME" > "$T/frame.ref"
rc=0
for c in gambatte quicknes picodrive snes9x2005 gpsp_multicore pce_fast; do
	new=$P/frog2000-$c.debug
	if [ $c = snes9x2005 ]; then ref=$RS m=; else ref=$T/frame.ref m=-m; fi
	[ -f "$new" ] || { echo "FAIL $c: no $new"; rc=1; continue; }
	if [ -n "${FROG2000_PLAYER_DIR:-}" ]; then
		"$TC/bin/mipsel-unknown-linux-uclibc-strip" --strip-all -o "$T/s" "$new"
		cmp -s "$T/s" "$FROG2000_PLAYER_DIR/frog2000-$c" ||
			{ echo "FAIL $c: $new is not the player of $FROG2000_PLAYER_DIR"; rc=1; }
	fi
	r=0
	sh "$HERE/layout-player.sh" $m -a "$OUT/cores/$c.a" "$ref" "$new" > "$T/log" || r=$?
	if [ $r = 1 ] && [ $c = snes9x2005 ] && ! grep '^FAIL' "$T/log" | grep -qv '^FAIL snes9x2005: \.sbss: '; then
		sed 's/^FAIL snes9x2005: \.sbss/known snes9x2005: .sbss/' "$T/log"
	else
		cat "$T/log"
		[ $r = 0 ] || rc=1
	fi
done
[ $rc = 0 ] && echo "layout-gate: PASS" || echo "layout-gate: FAIL (SNES: run test/pad-player.sh on the final link)"
exit $rc
