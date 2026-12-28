#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/build.sh: Gambatte (GB/GBC) for Frog2000 (stream SMALL).
#
# Contract (cores/common.sh, docs/design.md §7, §7.3):
#   default      $OUT/cores/gambatte.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-gambatte-frog2000.
#                Source: pinned gambatte-libretro, then the frog2k frontend
#                patches ($FRONT/patches/gambatte/*.patch), then this
#                directory's patches/*.patch in name order.  Defines:
#                FROG2000_DEFS (default below: every Frog2000 change that
#                passed its gate and the 3% bar; see the list).
#   BASELINE=1   $OUT/cores/gambatte-base.a: the shipped-equivalent build,
#                frontend patch only, same flags, no Frog2000 defines;
#                frogbench frogbench-gambatte-base.
#   VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003 ..."] [BASE_PATCHES=1]
#                experiment build $OUT/cores/gambatte-<name>.a with the
#                Frog2000 series (or only the listed patch-name prefixes; or,
#                with BASE_PATCHES=1, the frontend patch only) and DEFS
#                (default: FROG2000_DEFS); frogbench frogbench-gambatte-<name>.
#   NOBENCH=1    skip the frogbench links.
#
# Frog2000 defines (each change is behind its own define, so it can be turned
# off with DEFS= without dropping the patch):
#   -DFROGOS_MONO_AUDIO   one blipper fed with L+R, read as (L+R)/2 and
#                         duplicated to both channels (0001; docs/design.md §7.3).
#                         Off: upstream stereo.
#   -DFROGOS_FAST_AUDIO   PSG delta buffer fed straight to the blipper, no
#                         prefix sum + rescan (0002; needs MONO_AUDIO).
#   -DFROGOS_CC_MEMO      memoised gbcToRgb32 for the colour-corrected /
#                         dark-filter paths (0003; the "GBC only" accurate
#                         correction otherwise runs 6 soft-float powf per CGB
#                         palette write).
#   -DFROGOS_SPARSE_AUDIO PSG buffer tracked with a dirty bitmap: no 35k-word
#                         memset + zero scan per frame (0004; needs
#                         FAST_AUDIO).
#   -DFROGOS_PPU_COPY     aligned word copies in the BG tile fast paths
#                         (0005; RGB565/ABGR1555 builds).
#   -DFROGOS_LAZY_BGEXP   BG palette expansion rebuilt once before use
#                         instead of on every (byte) palette write (0006).
#                         OFF by default: bit-exact (gated) but measured
#                         below the 3% bar (-0.4% modelled time, README "Speed").
#   -DFROGOS_CC_GAMMA_TAB 32-entry table for the per-channel gamma
#                         expansion of the accurate colour correction (0007).
#   -DFROGOS_CLEAR_STATE  the structure behind a save state begins as zeros,
#                         so no byte of a state is left unset (0008).
# The patches are written so that with every define off the core is the
# baseline source.
#
# Flags: core_flags O2 (common.sh) appended last through the $WRAP
# compilers, with Makefile.libretro's platform=unix set (-O2 -DNDEBUG
# -fno-exceptions -fno-rtti -std=c++98): the shipped frog2k core is
# effectively -O2 (build-sdcard.log:1869, Makefile.libretro:655) and this is
# frogbench buildcore.sh's pic-O2.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=9b3b5e3cc18ec92f460d37dd551eaf90c55bfcea
SRC=$DEPS/gambatte
[ -d "$SRC/.git" ] || clone gambatte https://github.com/libretro/gambatte-libretro.git "$REV"

FROG2000_DEFS=${FROG2000_DEFS--DFROGOS_MONO_AUDIO -DFROGOS_FAST_AUDIO -DFROGOS_CC_MEMO -DFROGOS_SPARSE_AUDIO -DFROGOS_PPU_COPY -DFROGOS_CC_GAMMA_TAB -DFROGOS_CLEAR_STATE}
SERIES=frog2000
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=gambatte-base; BENCH=gambatte-base; DEFS_USED=; SERIES=none
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=gambatte-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	[ "${BASE_PATCHES:-0}" = 1 ] && SERIES=none
else
	NAME=gambatte; BENCH=gambatte-frog2000; DEFS_USED=$FROG2000_DEFS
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

# Fresh tree from the pinned commit (git archive: never touches $SRC's checkout).
TREE=$TREES/$NAME
rm -rf "${TREE:?}"; mkdir -p "$TREE"
git -C "$SRC" archive --format=tar "$REV" | tar -x -C "$TREE"
APPLIED=
for p in "$FRONT"/patches/gambatte/*.patch; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,fe:$(basename "$p" .patch)"
done
for p in $PLIST; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,$(basename "$p" .patch)"
done
APPLIED=${APPLIED#,}

LATE="$(core_flags O2) $DEFS_USED"
# GIT_VERSION as a git checkout of $REV gives it (library_version string only).
LATE_FLAGS=$LATE CFLAGS="$(core_flags O2)" CXXFLAGS="$(core_flags O2) -fno-exceptions -fno-rtti" \
	make -s -C "$TREE" -f Makefile.libretro platform=unix STATIC_LINKING=1 \
	VIDEO_RGB565=1 HAVE_NETWORK=0 GIT_VERSION='" 9b3b5e3"' \
	CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$TREE/core.a" -j"${JOBS:-4}" \
	>"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }
# Our own code must build without warnings (docs/design.md §10).  Upstream builds
# warning-free with these flags, so any warning at all is ours.  (The
# -Wall -Wextra comparison against the baseline is test/wcheck.sh.)
if grep -q 'warning:' "$TREE/build.log"; then
	grep 'warning:' "$TREE/build.log" >&2
	echo "warnings in the build" >&2; exit 1
fi

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
# abi: the Gambatte state layout (statesaver.cpp).  None of the Frog2000
# changes alter it (0008 only gives a value to bytes that had none);
# blipper/PSG buffers are not in states.
STATE_ABI=1
# rate: blipper output = 2097152 Hz PSG rate / 64 decimation (libretro.cpp:138).
RATE=32768
case " $DEFS_USED " in *" -DFROGOS_MONO_AUDIO "*) CH=mono-dup ;; *) CH=stereo ;; esac
# Contract fields first (common.sh), then: name/version as
# retro_get_system_info reports them, channel layout, defines, and notes
# (comma-separated, no spaces) for the player and the bench tables.
NOTES=psg-2097152Hz-sinc-blipper
case $CH in mono-dup) NOTES="$NOTES,mono-half-L-plus-R-on-both" ;; esac
NOTES="$NOTES,fixed-options-design-6.9,cc-resampler-stays-stereo"
printf 'core=gambatte abi=%s rate=%s opt=-O2 patches=%s name=Gambatte version=v0.5.0-9b3b5e3 channels=%s defs=%s notes=%s\n' \
	"$STATE_ABI" "$RATE" "${APPLIED:-none}" "$CH" "$(echo $DEFS_USED | tr ' ' ',')" "$NOTES" > "$OUT/cores/$NAME.info"
printf '%s\n' "$LATE" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

# The I-cache layout travels with the archive (round 4, performance pass 1):
# the default build installs layout/gambatte.order as $OUT/cores/$NAME.order,
# which link-frogbench.sh and player/build.sh pass to ld as
# --section-ordering-file (it only moves input sections: same code).  The
# order is absolute against the device link (frogbench's
# bench/layout/gambatte-frog2000.pins holds its first unit's offset); see README
# "I-cache order".  ORDER=FILE uses another order, ORDER= none; BASELINE and
# VARIANT builds have none unless ORDER is given.
if [ -n "${ORDER+set}" ]; then ORD=$ORDER
elif [ "$NAME" = gambatte ]; then ORD=$HERE/layout/gambatte.order
else ORD=; fi
rm -f "$OUT/cores/$NAME.order"
[ -z "$ORD" ] || cp "$ORD" "$OUT/cores/$NAME.order"

[ "${NOBENCH:-0}" = 1 ] && exit 0
# frogbench links: bench/link-frogbench.sh (stream BENCH) links this
# archive with bench/frogbench.c and libfrog into
# $OUT/bench/{qemu,device}/frogbench-$BENCH and runs audit.sh on the device
# binary.  One lock for every core (same file in gambatte, quicknes and
# picodrive): lrc.a and libfrog.a are built on first use.
flock "$OUT/cores/.lrc-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
