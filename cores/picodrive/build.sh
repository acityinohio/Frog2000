#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/build.sh: PicoDrive (Genesis / Mega Drive) for
# Frog2000 (stream SMALL).
#
# Contract (cores/common.sh, docs/design.md §7, §7.3):
#   default      $OUT/cores/picodrive.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-picodrive-frog2000.
#                Source: pinned picodrive (with its submodules), then the
#                frog2k frontend patch ($FRONT/patches/mufrog/
#                picodrive-no-chd.patch), then this directory's
#                patches/*.patch in name order.  Defines: FROG2000_DEFS
#                (default below: every Frog2000 change that passed its gate).
#   BASELINE=1   $OUT/cores/picodrive-base.a: the shipped-equivalent build
#                (frontend patch only, frontend flags, no Frog2000 defines);
#                frogbench frogbench-picodrive-base.
#   VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003 ..."] [BASE_PATCHES=1]
#                experiment build $OUT/cores/picodrive-<name>.a with the
#                Frog2000 series (or only the listed patch-name prefixes; or,
#                with BASE_PATCHES=1, the frontend patch only) and DEFS
#                (default: FROG2000_DEFS); frogbench frogbench-picodrive-<name>.
#                EXTRA_PATCHES="/abs/x.patch ..." applies scratch patches
#                after the series (experiments and mutation checks only).
#   Z80_OPT="-Os"
#                build cz80.o (the Z80) with this optimisation instead of
#                -O3: the same instructions run, but its one big function is
#                24.7 KB instead of 29.5, and the I-cache has 16.  Set for the
#                default build (below), empty for BASELINE and VARIANT.
#   NOBENCH=1    skip the frogbench links.
#
# Frog2000 defines (each change is behind its own define; with every define
# off the patched tree compiles to the baseline core, object for object):
#   -DFROGOS_MONO_FM     PicoIn.opt without POPT_EN_STEREO: FM, DAC and
#                        PSG are mixed into one mono buffer, the YM2612 and
#                        DAC pan bits folded in as (L+R)/2, and the libretro
#                        side duplicates it to L=R for the frontend (0001;
#                        docs/design.md §7.3).  Off: upstream stereo.
#   -DFROGOS_FAST_FINAL  FinalizeLine555 (accurate renderer, the default)
#                        converts 4 pixels per step: one word load, a
#                        group equal to the previous one re-stores the two
#                        output words with no lookup, a new group uses ins
#                        (HighPal 512-byte aligned, so &pal[i] is one ins)
#                        and two word stores; the dirtyPal test is inline
#                        (0002).  Bit-exact.  ins is MIPS32r2, which the
#                        HC15xx implements; validated on the hc15xx qemu
#                        model (tools/qemu-hc15xx), where the other
#                        r2 instructions trap.  Other alignments: h_copy.
#   -DFROGOS_AV_ENABLE   retro_run asks RETRO_ENVIRONMENT_GET_AUDIO_VIDEO_
#                        ENABLE; when the frontend clears bit 0 (video) the
#                        frame is emulated and its sound produced as usual
#                        and the core presents video_cb(NULL) (0003).  On
#                        the MD the renderer keeps its bookkeeping (sprite
#                        parse, line events, palette and BG-colour DMA) and
#                        does only the pixel work a later frame can show:
#                        x 256..319 of H40 lines in an H40 frame (a later
#                        mid-frame H40->H32 switch leaves them unwritten)
#                        and rows 223..239 of a V30 frame (a later V30->V28
#                        switch leaves 224..239 unwritten), so every drawn
#                        frame is identical to an every-frame run; and
#                        DrawLayer's VSRAM scratch store (column vscroll)
#                        on lines it does not draw, so the savestate after
#                        every frame is too (test/mkcolscroll.py).  Saving
#                        per no-draw frame: test/avcost.sh.
#                        SMS/32X/CD/Pico frames are drawn and not shown.
#                        PicoDrive's own skipFrame is not used: it skips the
#                        bookkeeping and the next drawn frame can differ
#                        (test/mutations/skipframe.patch, caught by gate E).
#                        -DFROGOS_AV_SELFTEST (test builds only,
#                        test/selftest.sh) checks the right-edge renderer
#                        against the full one on every drawn H40 line.
#   -DFROGOS_MONO_PSG    the mono mix of a Game Gear's tones is (L+R)/2 of
#                        the stereo output (0004): upstream's mono plays every
#                        tone at full level, whatever side the game chose.
#                        Genesis and Master System: no change.  The function
#                        keeps its size, so no other one moves.
#   -DFROGOS_FAST_SYNC   a game that writes to the VDP while the picture is
#                        drawn (NBA Jam: 3800 writes per frame) made
#                        ParseSprites go over all sprites again for every
#                        line, and called PicoVideoSync for every write.
#                        Now the sprites of the last parse are used until
#                        something can have changed them, and a write to a
#                        line that is drawn already costs no call (0005).
#                        Bit-exact; test/mkspritesync.py.
#   Tried and not kept (bit-exact, but below the 3% modelled-cycles bar of
#   the stream; see the Frog2000 PicoDrive report): an opaque-tile fast path
#   in DrawTile (-2.1% on dcw, -0.6% on mp) and a register-cached
#   YM2612 chan_render loop (0 instructions, -0.3% cycles on Sonic).
#   further entries: see the patch headers and FROG2000_DEFS below.
#
# Flags: exactly the frog2k frontend's mufrog build of this core
# ($FRONT/Makefile:273-282 MUFROG_CORE_CFLAGS, :411-420 the picodrive
# extras, :2909-2955 the make call; build-sdcard.log:6292).  CFLAGS is a
# make command-line variable there, so Makefile.libretro's own
# "CFLAGS += ..." (its -O3 -DNDEBUG, -DUSE_LIBRETRO_VFS, -DFAMEC_NO_GOTOS,
# its -I lines) are all overridden; the effective level is -O3 (the last -O),
# and <libretro.h> and friends come from the frontend's libretro-common
# include tree (e2e3eccf, extracted read-only from $DEPS/libretro-common).
# This differs from frogbench's buildcore.sh pic-O3 (environment CFLAGS,
# so the Makefile's additions apply); BASELINE=1 follows the frontend, and
# CHECK_SHIPPED=1 compares its objects with the frontend's archive.
# Both builds use the same flags, so base-vs-new isolates the patches.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=f0d4a0118a9733a1f10bce5a4ac772c474f9300d
SRC=$DEPS/picodrive
if [ ! -d "$SRC/.git" ] && [ ! -f "$SRC/.git" ]; then
	clone picodrive https://github.com/libretro/picodrive.git "$REV"
	git -C "$SRC" submodule update -q --init --recursive
fi
[ "$(git -C "$SRC" rev-parse HEAD)" = "$REV" ] || { echo "picodrive: $SRC is not at $REV" >&2; exit 1; }
# libretro-common as the frontend's mufrog builds see it ($FRONT/Makefile:378).
FE_LRC_REV=e2e3eccfd245a04771e6a435320b42234c8cc4d7

FROG2000_DEFS=${FROG2000_DEFS--DFROGOS_MONO_FM -DFROGOS_FAST_FINAL -DFROGOS_AV_ENABLE -DFROGOS_MONO_PSG -DFROGOS_FAST_SYNC}
SERIES=frog2000
EXTRA=
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=picodrive-base; BENCH=picodrive-base; DEFS_USED=; SERIES=none
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=picodrive-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	[ "${BASE_PATCHES:-0}" = 1 ] && SERIES=none
	EXTRA=${EXTRA_PATCHES:-}
else
	NAME=picodrive; BENCH=picodrive-frog2000; DEFS_USED=$FROG2000_DEFS
fi

# The Frog2000 patch series, in name order (optionally filtered by prefix).
PLIST=
[ -d "$DEPS/libretro-common/.git" ] || clone libretro-common https://github.com/libretro/libretro-common.git 9e2af2c23ff2595f096e2f591ea49a9bcb65401d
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

# Fresh tree: the checkout with its submodules, without .git, exactly as the
# frontend copies it (tar --exclude=.git; FE/Makefile:2909-2917).  Reading
# only: $SRC is never modified.
TREE=$TREES/$NAME
S=$TREE/src
APPLIED=fe:picodrive-no-chd
for p in $PLIST; do APPLIED="$APPLIED,$(basename "$p" .patch)"; done
for p in $EXTRA; do APPLIED="$APPLIED,extra:$(basename "$p" .patch)"; done
SYSROOT=$TC/mipsel-unknown-linux-uclibc/sysroot
# FE/Makefile:273-282 (MUFROG_CORE_CFLAGS), then the per-core include list
# of the make call (:2933-2941), MUFROG_CORE_INCLUDES (:283-285) and
# MUFROG_picodrive_EXTRA_CFLAGS (:411-414).
CF="-EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -Os \
-fomit-frame-pointer -ffunction-sections -fdata-sections -fno-unwind-tables \
-fno-asynchronous-unwind-tables -ffast-math -D_GNU_SOURCE -D__LIBRETRO__ \
-Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=implicit-int \
-I$S -I$S/src -I$S/emu -I$S/libretro -I$S/libretro/libretro-common/include \
-I$S/platform/common/tremor -I$S/zlib -I$SYSROOT/usr/include -I$TREE/lrc/include \
-include$SYSROOT/usr/include/wchar.h -include$FRONT/src/mufrog_picodrive_config.h \
-DDR_MP3_NO_STDIO -DUSE_TREMOR -DEMU_F68K -D_USE_CZ80 -DDRC_SH2 -O3"
CF_ALL="$CF${DEFS_USED:+ $DEFS_USED}"
# The Z80 for size.  Z80_OPT= builds it with -O3 like the rest, as BASELINE
# and VARIANT do.
if [ "${BASELINE:-0}" = 1 ] || [ -n "${VARIANT:-}" ]; then Z80_OPT=${Z80_OPT:-}
else Z80_OPT=${Z80_OPT--Os}; fi
# A tree is reused only when it was built from exactly these inputs (the
# stamp covers the pin, every patch's bytes and the flags); otherwise it is
# rebuilt from scratch.  FORCE=1 always rebuilds.
STAMP=$( { echo "$REV $FE_LRC_REV $CF_ALL${Z80_OPT:+ cz80.o: $Z80_OPT}"; cat "$FRONT/patches/mufrog/picodrive-no-chd.patch" \
	$PLIST $EXTRA; } | md5sum | cut -c1-32)
if [ "${FORCE:-0}" != 1 ] && [ -f "$TREE/core.a" ] && [ "$(cat "$TREE/.stamp" 2>/dev/null)" = "$STAMP" ]; then
	echo "$NAME: tree up to date ($STAMP)"
else
rm -rf "${TREE:?}"; mkdir -p "$S" "$TREE/lrc"
tar -C "$SRC" --exclude=.git -cf - . | tar -C "$S" -xf -
git -C "$DEPS/libretro-common" archive --format=tar "$FE_LRC_REV" include | tar -x -C "$TREE/lrc"
patch -s -d "$S" -p1 < "$FRONT/patches/mufrog/picodrive-no-chd.patch"
for p in $PLIST $EXTRA; do patch -s -d "$S" -p1 < "$p"; done
mk() { # CFLAGS [make arguments]
	F=$1; shift
	make -C "$S" -f Makefile.libretro platform=unix STATIC_LINKING=1 STATIC_LINKING_LINK=1 fpic=-fPIC \
		TARGET="$TREE/core.a" CC="${X}gcc" CXX="${X}g++" AR="${X}ar" \
		CFLAGS="$F" CXXFLAGS="$F" PLATFORM_TREMOR=1 NO_CD_MEDIA=1 "$@"
}
{
	[ -z "$Z80_OPT" ] || mk "$CF_ALL $Z80_OPT" cpu/cz80/cz80.o
	mk "$CF_ALL" -j"${JOBS:-2}"
} >"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }
# Our own code must build without warnings (docs/design.md §10); upstream's are not
# ours.  A warning is ours when the source line gcc quotes under it is one
# that a Frog2000 patch adds (lines of 6+ characters, preprocessor lines
# aside, so a bare "}" or "#endif" cannot match an upstream warning).
if { for p in $PLIST $EXTRA; do sed -n 's/\r$//; /^+++ /d; s/^+//p' "$p"; done
     echo '@@frog2000-end-of-added@@'; tr -d '\r' < "$TREE/build.log"; } | awk '
	!body && $0 == "@@frog2000-end-of-added@@" { body = 1; next }
	!body { t = $0; gsub(/^[ \t]+|[ \t]+$/, "", t)
		if (length(t) >= 6 && t !~ /^#/) added[t] = 1; next }
	/: warning: / { w = $0
		if ((getline q) > 0 && q ~ /^ *[0-9]+ \| /) {
			c = q; sub(/^ *[0-9]+ \| /, "", c); gsub(/^[ \t]+|[ \t]+$/, "", c)
			if (c in added) { print w; print q; n++ } } }
	END { exit n ? 0 : 1 }' >&2; then
	echo "warnings in Frog2000 sources" >&2; exit 1
fi
echo "$STAMP" > "$TREE/.stamp"
fi

if [ "${CHECK_SHIPPED:-0}" = 1 ]; then
	# Same objects as the frog2k frontend's raw archive?  Compares the
	# disassembly and data of every member (paths in strings aside).
	"$HERE/test/cmpshipped.sh" "$TREE/core.a" "$FRONT/build/mufrog/raw/picodrive.a"
fi

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
# abi: PicoDrive's state format (pico/state.c chunks).  None of the Frog2000
# changes touch serialised state, so 1 = the upstream layout.
STATE_ABI=1
# rate: the Frog2000 player answers picodrive_sound_rate=32000 (docs/design.md §6.9);
# the core itself defaults to 44100 (libretro.c SND_RATE_DEFAULT).
RATE=32000
case " $DEFS_USED " in *" -DFROGOS_MONO_FM "*) CH=mono-dup ;; *) CH=stereo ;; esac
NOTES=rate-from-option-picodrive_sound_rate,renderer-accurate-RGB565
case " $DEFS_USED " in *" -DFROGOS_AV_ENABLE "*) NOTES="$NOTES,honours-GET_AUDIO_VIDEO_ENABLE-bit0" ;; esac
printf 'core=picodrive abi=%s rate=%s opt=%s patches=%s name=PicoDrive version=2.05-sf2000 channels=%s defs=%s notes=%s\n' \
	"$STATE_ABI" "$RATE" "-O3${Z80_OPT:+,cz80.o:$Z80_OPT}" "$APPLIED" "$CH" "$(echo $DEFS_USED | tr ' ' ',')" "$NOTES" > "$OUT/cores/$NAME.info"
printf '%s\n' "$CF_ALL" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

# The I-cache layout travels with the archive: the default build installs
# layout/picodrive.order as $OUT/cores/$NAME.order, which link-frogbench.sh and
# player/build.sh pass to ld as --section-ordering-file (it only moves input
# sections: same code).  Its offsets hold in every link; see README "I-cache
# order".  ORDER=FILE uses another order, ORDER= none; BASELINE and VARIANT
# builds have none unless ORDER is given.
if [ -n "${ORDER+set}" ]; then ORD=$ORDER
elif [ "$NAME" = picodrive ]; then ORD=$HERE/layout/picodrive.order
else ORD=; fi
rm -f "$OUT/cores/$NAME.order"
[ -z "$ORD" ] || [ ! -f "$ORD" ] || cp "$ORD" "$OUT/cores/$NAME.order"

[ "${NOBENCH:-0}" = 1 ] && exit 0
# frogbench links: bench/link-frogbench.sh (stream BENCH) links this
# archive with bench/frogbench.c and libfrog into
# $OUT/bench/{qemu,device}/frogbench-$BENCH and runs audit.sh on the device
# binary.  One lock for every core (same file in gambatte, quicknes and
# picodrive): lrc.a and libfrog.a are built on first use.
flock "$OUT/cores/.lrc-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
# Names the functions that have r2 instructions the HC15xx does not run.
"$HERE/test/r2scan.sh" "$OUT/bench/device/frogbench-$BENCH"
