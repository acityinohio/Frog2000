#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/priv-core.sh CORE: a private baseline core archive for the
# player, used only while nobody has made $OUT/cores/CORE.a or
# $OUT/cores/CORE-base.a yet.
#
# cores/CORE/build.sh or, for a core of our own, cores/frog2000-CORE/build.sh
# is run with FROG2000_OUT=$OUT/ui-priv BASELINE=1 (its outputs land under
# ui-priv).
#
# Output: $OUT/ui-priv/cores/CORE-base.a and CORE-base.info (+ .flags).
# Idempotent: an existing archive is kept unless FORCE=1.
set -eu
CORE=$1
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
OUT0=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
PRIV=$OUT0/ui-priv
A=$PRIV/cores/$CORE-base.a
if [ -f "$A" ] && [ -f "${A%.a}.info" ] && [ "${FORCE:-0}" != 1 ]; then
	echo "priv-core: $A (kept)"
	exit 0
fi
D=$FROG2000/cores/frog2000-$CORE
[ -d "$D" ] || D=$FROG2000/cores/$CORE
[ -f "$D/build.sh" ] || { echo "priv-core: no recipe for $CORE" >&2; exit 2; }
FROG2000_OUT=$PRIV BASELINE=1 NOBENCH=1 sh "$D/build.sh"
[ -f "$A" ] || { echo "priv-core: $D/build.sh did not make $A" >&2; exit 1; }
