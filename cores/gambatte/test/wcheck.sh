#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/wcheck.sh: docs/design.md §10 warning check for the
# Frog2000 patches.  Upstream gambatte is not -Wall -Wextra clean, so this
# recompiles every file the Frog2000 series touches with -Wall -Wextra in a
# copy of the baseline tree and of the Frog2000 tree and reports warnings
# that the Frog2000 tree has and the baseline has not (compared per file by
# message, line numbers stripped, with multiplicity).
#
#   wcheck.sh [NEW [REF]]   (defaults gambatte, gambatte-base; both must
#                            have been built by build.sh first)
# Exit 0 iff the Frog2000 tree adds no warning.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-gambatte}; REF=${2:-gambatte-base}
FILES=$(sed -n 's#^+++ [^/]*/\([^	 ]*\).*#\1#p' "$HERE"/patches/*.patch | grep -E '\.(c|cpp)$' | sort -u)
W=$OUT/small/wcheck; rm -rf "${W:?}"; mkdir -p "$W"

run() { # TREE DEFS -> $W/<tree>.warn
	t=$1; defs=$2; c=$W/$t
	cp -a "$TREES/$t" "$c"
	for f in $FILES; do [ -f "$c/$f" ] && touch "$c/$f"; done
	LATE_FLAGS="$(core_flags O2) $defs -Wall -Wextra" CFLAGS="$(core_flags O2)" \
		CXXFLAGS="$(core_flags O2) -fno-exceptions -fno-rtti" \
		make -s -C "$c" -f Makefile.libretro platform=unix STATIC_LINKING=1 \
		VIDEO_RGB565=1 HAVE_NETWORK=0 GIT_VERSION='" 9b3b5e3"' \
		CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$c/core.a" -j"${JOBS:-4}" \
		> "$W/$t.log" 2>&1
	grep 'warning:' "$W/$t.log" | sed "s#^$c/##; s#^\([^:]*\):[0-9]*:[0-9]*:#\1:#" | sort > "$W/$t.warn" || true
}
run "$REF" ""
run "$NEW" "$(cat "$OUT/cores/$NEW.flags" | tr ' ' '\n' | grep '^-DFROG2000_' | tr '\n' ' ')"
comm -13 "$W/$REF.warn" "$W/$NEW.warn" > "$W/added.warn"
echo "files: $(echo $FILES | wc -w); warnings: $REF $(wc -l < "$W/$REF.warn"), $NEW $(wc -l < "$W/$NEW.warn"), added $(wc -l < "$W/added.warn")"
cat "$W/added.warn"
rm -rf "${W:?}/$REF" "${W:?}/$NEW"
[ ! -s "$W/added.warn" ]
