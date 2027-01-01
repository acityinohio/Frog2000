#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/priv-core.sh CORE: a private baseline core archive for the
# player stream, used only while the owning stream has not yet produced
# $OUT/cores/CORE.a or $OUT/cores/CORE-base.a.
#
#   If cores/CORE/build.sh or, for a core of our own, cores/frog2000-CORE/build.sh
#   exists it is run with
#   FROG2000_OUT=$OUT/ui-priv BASELINE=1 (its outputs land under ui-priv).
#   Otherwise the baseline buildcore.sh recipe
#   (bench/baseline/buildcore.sh) for CORE (pic-O<n>
#   flags, the frog2k frontend patches) is replayed here, writing only
#   under $OUT/ui-priv: the pinned $WORK/deps checkout is copied, never
#   modified.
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
if [ -f "$D/build.sh" ]; then
	FROG2000_OUT=$PRIV BASELINE=1 NOBENCH=1 sh "$D/build.sh"
	[ -f "$A" ] || { echo "priv-core: $D/build.sh did not make $A" >&2; exit 1; }
	exit 0
fi

# common.sh with OUT redirected to the private tree (it creates $OUT/cores,
# $OUT/trees and the compiler wrappers there).
FROG2000_OUT=$PRIV
export FROG2000_OUT
HERE_SAVE=$HERE
HERE=$FROG2000/cores/x
. "$FROG2000/cores/common.sh"
HERE=$HERE_SAVE
mkdir -p "$OUT/cores" "$TREES"

case $CORE in
picodrive)
	# buildcore.sh picodrive pic-O3 (the frog2k mufrog picodrive is -O3).
	REV=f0d4a0118a9733a1f10bce5a4ac772c474f9300d
	SRC=$DEPS/picodrive
	[ -d "$SRC/.git" ] || { echo "priv-core: no $SRC checkout" >&2; exit 1; }
	[ "$(git -C "$SRC" rev-parse HEAD)" = "$REV" ] ||
		{ echo "priv-core: $SRC is not at the pin $REV" >&2; exit 1; }
	[ -f "$SRC/cpu/cyclone/Cyclone.h" ] || [ -d "$SRC/platform/libpicofe/.git" ] || [ -f "$SRC/platform/libpicofe/input.h" ] ||
		{ echo "priv-core: $SRC submodules missing" >&2; exit 1; }
	T=$TREES/picodrive-base
	rm -rf "$T"
	cp -r "$SRC" "$T"
	patch -s -d "$T" -p1 < "$FRONT/patches/mufrog/picodrive-no-chd.patch"
	OPT=O3
	F="$(core_flags $OPT) -D_GNU_SOURCE -include$TC/mipsel-unknown-linux-uclibc/sysroot/usr/include/wchar.h -include$FRONT/src/mufrog_picodrive_config.h -DDR_MP3_NO_STDIO"
	LATE_FLAGS="$(core_flags $OPT)" CFLAGS="$F" make -s -C "$T" -f Makefile.libretro platform=unix \
		STATIC_LINKING=1 STATIC_LINKING_LINK=1 NO_CD_MEDIA=1 \
		CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$T/core.a" -j2 >"$T/build.log" 2>&1 ||
		{ tail -30 "$T/build.log" >&2; exit 1; }
	cp -f "$T/core.a" "$A.tmp"
	mv -f "$A.tmp" "$A"
	printf '%s\n' "$F" > "${A%.a}.flags"
	# abi: PicoDrive's own save-state layout has no version number the
	# player can read; 1 is the first Frog2000 container layout for it.
	echo "core=picodrive abi=1 rate=44100 opt=-$OPT patches=fe:picodrive-no-chd source=priv-core.sh(buildcore.sh pic-$OPT)" > "${A%.a}.info"
	;;
*)
	echo "priv-core: no private recipe for $CORE" >&2
	exit 2 ;;
esac
echo "priv-core: $A"
