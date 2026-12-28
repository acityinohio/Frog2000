#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/stmut.sh [NAME...]
#   Shows that stgate.sh catches the faults it is there for.  For each
#   test/mutations/NAME.patch (default: all) it copies the built tree
#   $TREES/gambatte (../build.sh first), applies the mutation, rebuilds what
#   changed into $OUT/cores/gambatte-mut-NAME.a and runs stgate.sh on it.
#   Prints "caught" or "MISSED" for each; exits 1 if any was missed.
#     nosave     saveState does not clear the structure    -> "set" must fail
#     dmgonly    it clears only the entry dmgpal           -> "set" must fail
#     noinit     the start of a game does not clear it     -> "set" must fail (HuC3)
#     nopalette  a Game Boy Color state loses its palette  -> "same" must fail
#     entry      an entry is left out instead of cleared   -> "same" must fail
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
SRC_TREE=$TREES/gambatte
[ -f "$SRC_TREE/core.a" ] && [ -f "$OUT/cores/gambatte.flags" ] ||
	{ echo "stmut: build the core first (../build.sh)" >&2; exit 1; }
NAMES=${*:-$(cd "$HERE/test/mutations" && ls *.patch | sed 's/\.patch$//')}
missed=0
for n in $NAMES; do
	case $n in nopalette|entry) want='^FAIL.* same:' ;; *) want='^FAIL.* set:' ;; esac
	M=$TREES/gambatte-mut-$n
	rm -rf "$M"; cp -a "$SRC_TREE" "$M"
	patch -s -d "$M" -p1 < "$HERE/test/mutations/$n.patch"
	LATE_FLAGS=$(cat "$OUT/cores/gambatte.flags") CFLAGS="$(core_flags O2)" \
		CXXFLAGS="$(core_flags O2) -fno-exceptions -fno-rtti" \
		make -s -C "$M" -f Makefile.libretro platform=unix STATIC_LINKING=1 \
		VIDEO_RGB565=1 HAVE_NETWORK=0 GIT_VERSION='" 9b3b5e3"' \
		CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$M/core.a" -j"${JOBS:-4}" \
		> "$M/build.log" 2>&1 || { tail -20 "$M/build.log" >&2; exit 1; }
	! cmp -s "$M/core.a" "$SRC_TREE/core.a" || { echo "stmut: $n changed nothing" >&2; exit 1; }
	cp "$M/core.a" "$OUT/cores/gambatte-mut-$n.a"
	log=$OUT/small/stmut-$n.log
	if sh "$HERE/test/stgate.sh" "gambatte-mut-$n" > "$log" 2>&1; then
		echo "MISSED $n: stgate.sh passed ($log)"; missed=1
	elif grep -q "$want" "$log"; then
		echo "caught $n: $(grep -c '^FAIL' "$log") lines, first: $(grep -m1 "$want" "$log")"
	else
		echo "MISSED $n: stgate.sh failed for another reason ($log)"; missed=1
	fi
	rm -rf "$M"
done
exit $missed
