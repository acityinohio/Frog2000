#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/quicknes/build.sh: QuickNES for Frog2000 (stream SMALL).
#
# Contract (cores/common.sh, docs/design.md §7, §7.3):
#   default      $OUT/cores/quicknes.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-quicknes-frog2000.
#                Source: pinned QuickNES_Core, then the frog2k frontend patch
#                ($FRONT/patches/quicknes/0001-mips-alignment.patch), then this
#                directory's patches/*.patch in name order.  Defines:
#                FROG2000_DEFS (default "-DFROGOS_AUDIO_32K -DFROGOS_STATES").
#   BASELINE=1   $OUT/cores/quicknes-base.a: the shipped-equivalent build
#                (frontend patch only, -O2, no FROG2000_DEFS); frogbench
#                frogbench-quicknes-base.
#   VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003 ..."] [BASE_PATCHES=1]
#                experiment build $OUT/cores/quicknes-<name>.a with the Frog2000
#                series (or only the listed patch-name prefixes; or, with
#                BASE_PATCHES=1, the frontend patch only) and DEFS (default:
#                FROG2000_DEFS); frogbench frogbench-quicknes-<name>.
#                EXTRA_PATCHES="/abs/x.patch ..." applies more patches after
#                the series (the mutants of test/states.sh).
#   NOBENCH=1    skip the frogbench links.
#
# Flags: core_flags O2 (common.sh) appended last through the $WRAP compilers,
# plus the frog2k/buildcore.sh defines -DSF2000 -DNO_UNALIGNED_ACCESS
# -DFRONTEND_SUPPORTS_RGB565 and C++ -fno-exceptions -fno-rtti, with the
# Makefile's platform=unix set (-O2 -DNDEBUG -fPIC -D__LIBRETRO__): the flags
# of the shipped frog2k core (build-sdcard.log:2717-2721) and of frogbench's
# buildcore.sh quicknes pic-O2.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=7848e1ac22b1c69d056ae4cb57710651ff1dd169
SRC=$DEPS/quicknes
[ -d "$SRC/.git" ] || clone quicknes https://github.com/libretro/QuickNES_Core.git "$REV"

FROG2000_DEFS=${FROG2000_DEFS--DFROGOS_AUDIO_32K -DFROGOS_STATES}
SERIES=frog2000; EXTRA=
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=quicknes-base; BENCH=quicknes-base; DEFS_USED=; SERIES=none
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=quicknes-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	[ "${BASE_PATCHES:-0}" = 1 ] && SERIES=none
	EXTRA=${EXTRA_PATCHES:-}
else
	NAME=quicknes; BENCH=quicknes-frog2000; DEFS_USED=$FROG2000_DEFS
fi

# The Frog2000 patch series, in name order (optionally filtered by prefix).
PLIST=
if [ "$SERIES" = frog2000 ]; then
	for p in "$HERE"/patches/*.patch; do
		[ -f "$p" ] || continue
		b=$(basename "$p")
		if [ -n "${PATCHES:-}" ]; then
			keep=0
			for k in $PATCHES; do case $b in "$k"*) keep=1 ;; esac; done
			[ $keep = 1 ] || continue
		fi
		PLIST="$PLIST $p"
	done
fi

# Fresh tree from the pinned commit (git archive: never touches $SRC's
# checkout; libretro-common is vendored in this repository, not a submodule).
TREE=$TREES/$NAME
rm -rf "$TREE"; mkdir -p "$TREE"
git -C "$SRC" archive --format=tar "$REV" | tar -x -C "$TREE"
APPLIED=
for p in "$FRONT"/patches/quicknes/*.patch; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,fe:$(basename "$p" .patch)"
done
for p in $PLIST $EXTRA; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,$(basename "$p" .patch)"
done
APPLIED=${APPLIED#,}

F="$(core_flags O2) -DSF2000 -DNO_UNALIGNED_ACCESS -DFRONTEND_SUPPORTS_RGB565"
LATE="$(core_flags O2) $DEFS_USED"
# GIT_VERSION is fixed (the tree is not a git checkout), quoted so that the
# leading space survives as in a git checkout: library_version
# "1.0-WIP 7848e1a" (gambatte/build.sh does the same).
LATE_FLAGS=$LATE CFLAGS="$F" CXXFLAGS="$F -fno-exceptions -fno-rtti" \
	make -s -C "$TREE" platform=unix STATIC_LINKING=1 GIT_VERSION='" 7848e1a"' \
	CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$TREE/core.a" -j"${JOBS:-4}" \
	>"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }
# Our own code must build without warnings (docs/design.md §10); upstream's are not
# ours.  Every Frog2000 hunk lives in a function or block marked "frog2000".
if grep -A3 -E 'warning:' "$TREE/build.log" | grep -qi 'frog2000'; then
	grep -A3 -E 'warning:' "$TREE/build.log" | grep -i -B3 'frog2000' >&2
	echo "warnings in Frog2000 sources" >&2; exit 1
fi

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
# abi: QuickNES states are its tagged Nes_State chunks (Nes_File).  1 = the
# upstream layout; FROGOS_STATES (0007) keeps it: it fills what was empty or
# wrong, and older states still load.
STATE_ABI=1
# rate: 32000 only when the define is set and a patch in the tree reads it.
RATE=44100
case " $DEFS_USED " in *" -DFROGOS_AUDIO_32K "*)
	if grep -q FROGOS_AUDIO_32K "$TREE/libretro/libretro.cpp"; then RATE=32000; fi ;;
esac
# Contract fields first (common.sh), then the same extra fields as
# gambatte/picodrive: name/version as retro_get_system_info reports them,
# channel layout (QuickNES synthesises mono and duplicates it to L=R unless
# quicknes_audio_eq is "stereo panning", which Frog2000 does not set), the
# defines and notes (comma-separated, no spaces).
NOTES=fixed-options-design-6.9,audio-stereo-only-with-stereo-panning-option
[ "$RATE" = 32000 ] && NOTES="$NOTES,32k-blip-matched-to-44k-highpass-and-delay"
printf 'core=quicknes abi=%s rate=%s opt=-O2 patches=%s name=QuickNES version=1.0-WIP-7848e1a channels=mono-dup defs=%s notes=%s\n' \
	"$STATE_ABI" "$RATE" "$APPLIED" "$(echo $DEFS_USED | tr ' ' ',')" "$NOTES" > "$OUT/cores/$NAME.info"
printf '%s\n' "$LATE" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

[ "${NOBENCH:-0}" = 1 ] && exit 0
# frogbench links: bench/link-frogbench.sh (stream BENCH) links this
# archive with bench/frogbench.c and libfrog into
# $OUT/bench/{qemu,device}/frogbench-$BENCH and runs audit.sh on the device
# binary.  One lock for every core (same file in gambatte, quicknes and
# picodrive): lrc.a and libfrog.a are built on first use.
flock "$OUT/cores/.lrc-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
