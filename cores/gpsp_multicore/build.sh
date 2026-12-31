#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gpsp_multicore/build.sh: gpSP multicore for Frog2000 (stream GBA).
#
# Contract (cores/common.sh, docs/design.md §7, §7.2):
#   default      $OUT/cores/gpsp_multicore.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-gpsp_multicore-frog2000.
#                Source: tzubertowski/gpsp_multicore @ $REV (frog2k's pin,
#                FE/Makefile:334), frog2k's patches (gpsp-mips-validate,
#                gpsp-mips-pic, FE/Makefile:946-948), then this directory's
#                patches/*.patch in name order.  Feature defines: FROG2000_DEFS
#                (default below).
#   The series (patches/, each header documents its gate):
#     0001-frog2000-no-splash      G1  -DFROGOS_NO_SPLASH (on): no 360-frame
#                                     splash; -DFROGOS_NO_SPLASH_SLICES
#                                     (off: not bit-exact) as upstream gpSP
#     0002-frog2000-stats          G2  frogcore_stats() counters (always;
#                                     output unchanged)
#     0003-frog2000-hc15xx-extins  G3  -DMIPS_HAS_EXT_INS (on): ext/ins in the
#                                     generated code and mips_stub.S
#     0004-frog2000-ibcache        G5  -DFROGOS_IBCACHE (on): indirect
#                                     branches probe a 1024-entry target
#                                     cache before the C block lookup (no
#                                     return-address stack: it cannot cost
#                                     fewer instructions than the probe)
#     0005-frog2000-inline-mem     G6  -DFROGOS_INLINE_MEM (on): loads/stores
#                                     with a trusted region prediction run
#                                     that region's stub body inline, the
#                                     stub call out of line otherwise; ARM
#                                     ROM literal loads folded (not the RTC
#                                     GPIO words: test/targeted.sh)
#     0006-frog2000-smc-blocks     G8  -DFROGOS_SMC_BLOCKS (on by
#                                     default; opt out with G8=0): SMC
#                                     and I/O-alert RAM flushes clear the
#                                     code tags as before but keep the code;
#                                     a block whose guest bytes are
#                                     unchanged is revived at its next
#                                     lookup instead of translated (the RAM
#                                     cache is 192 KiB larger, so a
#                                     generation keeps the base's room).
#                                     Bit-exact with the build without it
#                                     (test/gate.sh; on the SF2000 with 6
#                                     GBA games);
#                                     Golden Sun +60% on the device, other
#                                     games -1..-5% (README.md)
#     0007-frog2000-sound-ring     G9  -DFROGOS_SOUND_RING (on): the sample
#                                     ring keeps its clock while sound is
#                                     off (multicore's SF2000 early return
#                                     in update_gbc_sound stopped it, so
#                                     Voxelburg and every ROM that keeps
#                                     sound off produced no audio at all):
#                                     silence instead of nothing; video
#                                     unchanged (test/g9check.sh)
#     0008-frog2000-merge-runs     P5.1 -DFROGOS_MERGE_RUNS (on since round 4
#                                     perf pass 4): merge_blend and
#                                     merge_brightness reuse the previous
#                                     pixel's output for an equal source
#                                     word (a pure function of it);
#                                     -DFROGOS_MERGE_RUNS_SELFTEST checks
#                                     every repeat and aborts on a
#                                     difference
#     0009-frog2000-bios-read      -DFROGOS_BIOS_READ (on): the word that a
#                                     read of the BIOS from outside gives
#                                     (Super Mario Advance crashed)
#     0010-frog2000-fade-line      -DFROGOS_FADE_LINE (on): a fade does not
#                                     write a line into the picture to read
#                                     it back
#     0011-frog2000-cart-end       -DFROGOS_CART_END (on): a read behind the
#                                     end of the cartridge gives the address,
#                                     not the start of the ROM again
#     0012-frog2000-direct-sound   -DFROGOS_DIRECT_SOUND (on): sampled sound
#                                     at its full level, and tones that start
#                                     with volume 0 run (the fork lost both)
#     0013-frog2000-extins-safe    -DFROGOS_EXTINS_SAFE (on): ext and ins
#                                     only where the console's processor gets
#                                     the instruction behind them right (MSR
#                                     CPSR could lose the carry, ADDS and CMN
#                                     with RRX could set V by mistake).  With
#                                     0003 and without this one
#                                     tools/audit.sh refuses the frogbench:
#                                     NOBENCH=1 then
#   BASELINE=1   $OUT/cores/gpsp_multicore-base.a: frog2k's shipped core
#                (frog2k patches only, no FROG2000_DEFS); frogbench
#                frogbench-gpsp_multicore-base.  CHECK=1 (default for
#                BASELINE) also compares every object with frog2k's own
#                archive FE/build/mufrog/raw/gpsp-multicore.a when present.
#   VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003 0013 ..."] [BASE_PATCHES=1]
#                experiment build $OUT/cores/gpsp_multicore-<name>.a with the
#                Frog2000 series (or only the listed patch-name prefixes; or,
#                with BASE_PATCHES=1, frog2k's patches only) and DEFS
#                (default: FROG2000_DEFS); frogbench frogbench-gpsp_multicore-<name>.
#   TRANSLATOR_OPT="-O2 -fno-jump-tables ..."
#                build cpu_threaded.o (the ARM->MIPS translator) with this
#                optimisation set instead of the Makefile's -O3 (G4 A/B).
#                G4 result: "-O2 -fno-jump-tables -fno-tree-switch-conversion"
#                is bit-exact (test/gate.sh) but not faster under qemu
#                (insns/frame up on every ROM measured, modelled cycles
#                +0.3% on the homebrew), so the default stays -O3.
#   VIDEO_OPT="-O2 ..."
#                build video.o (the renderers) with this optimisation set
#                instead of -O3.  Set for the default build (below), empty
#                for BASELINE and VARIANT.
#   G9REF=1      the G9 reference: frog2k's core + 0007 only (BASE_PATCHES=1,
#                DEFS=-DFROGOS_SOUND_RING): $OUT/cores/gpsp_multicore-g9ref.a,
#                frogbench-gpsp_multicore-g9ref.  test/gate.sh compares every
#                G9 build with it (test/g9check.sh checks it against the base).
#   DSREF=1      the reference for the sound since 0012: g9ref + 0012
#                (DEFS="-DFROGOS_SOUND_RING -DFROGOS_DIRECT_SOUND"):
#                $OUT/cores/gpsp_multicore-dsref.a.  test/gate.sh compares a
#                build with -DFROGOS_DIRECT_SOUND with it, and the picture
#                of it with g9ref.
#   G8=0         the G8 opt-out (the default of an early version): remove
#                -DFROGOS_SMC_BLOCKS from the defines (FROG2000_DEFS or DEFS);
#                builds VARIANT (default nog8): $OUT/cores/gpsp_multicore-nog8.a,
#                frogbench-gpsp_multicore-nog8.  Never changes the default
#                archive.  Byte-identical to the earlier default
#                (cbb3eb9a...).  The patch stays applied: it is inert
#                without the define.
#   G8=1         append -DFROGOS_SMC_BLOCKS to DEFS when it lacks it (for
#                VARIANT/DEFS experiments; the default already has it).
#                Without VARIANT it is the default build.
#   XPATCHES="/path/a.patch ..."
#                experiments only: extra patches applied after the series.
#   NOBENCH=1    skip the frogbench links.
#   CCACHE=0     compile without ccache (default: ccache when installed, cache
#                in $OUT/gba/ccache, base_dir $TREES so every tree shares it;
#                outputs are identical either way).
#
# Flags: exactly frog2k's make invocation (build-sdcard.log:5783): the core
# Makefile with platform=unix STATIC_LINKING=1 HAVE_DYNAREC=1 CPU_ARCH=mips
# MMAP_JIT_CACHE=1 SF2000=1, CFLAGS = MUFROG_CORE_CFLAGS (-Os ...) + include
# dirs + MUFROG_gpsp_multicore_EXTRA_CFLAGS (FE/Makefile:273-282, 940-945).
# Command-line CFLAGS replace the Makefile's own CFLAGS additions; the
# Makefile's rules append OPTIMIZE (-O3 -DNDEBUG) after CFLAGS, so every file
# is -O3.  FROG2000_DEFS/DEFS are appended to CFLAGS (before -O3).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=63dd94953c27bb2664872331bbc7f212a088db4b
URL=https://github.com/tzubertowski/gpsp_multicore.git
SRC=$DEPS/gpsp_multicore
git -C "$SRC" cat-file -e "$REV^{commit}" 2>/dev/null || clone gpsp_multicore "$URL" "$REV"
# frog2k's extra include dir (the core's own libretro-common copy is searched
# first, so this only matters for headers the core lacks): the state of
# libretro-common that the frontend builds its cores with.
FE_LRC_REV=e2e3eccfd245a04771e6a435320b42234c8cc4d7
[ -d "$DEPS/libretro-common/.git" ] || clone libretro-common https://github.com/libretro/libretro-common.git 9e2af2c23ff2595f096e2f591ea49a9bcb65401d
if [ ! -d "$TREES/lrc-$FE_LRC_REV" ]; then
	d=$(mktemp -d "$TREES/lrc.XXXXXX")
	git -C "$DEPS/libretro-common" archive --format=tar "$FE_LRC_REV" include | tar -x -C "$d"
	mv "$d" "$TREES/lrc-$FE_LRC_REV"
fi
FE_LRINC=$TREES/lrc-$FE_LRC_REV/include
SYSINC=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/include

# -DFROGOS_SMC_BLOCKS (G8) last: the same define order as the earlier G8=1
# builds, so this archive is byte-identical to the gpsp_multicore-g8.a that
# the SF2000 benchmarked (535eb0a5...); without -DFROGOS_MERGE_RUNS (round 4,
# perf pass 4, appended after it) the archive is still that one.
FROG2000_DEFS=${FROG2000_DEFS-"-DFROGOS_NO_SPLASH -DMIPS_HAS_EXT_INS -DFROGOS_IBCACHE -DFROGOS_INLINE_MEM -DFROGOS_SOUND_RING -DFROGOS_SMC_BLOCKS -DFROGOS_MERGE_RUNS -DFROGOS_BIOS_READ -DFROGOS_FADE_LINE -DFROGOS_CART_END -DFROGOS_DIRECT_SOUND -DFROGOS_EXTINS_SAFE"}
# nog8 DEFS: the defines without -DFROGOS_SMC_BLOCKS (G8=0)
nog8() { r=; for d in $1; do [ "$d" = -DFROGOS_SMC_BLOCKS ] || r="$r${r:+ }$d"; done; printf '%s' "$r"; }
if [ "${G9REF:-0}" = 1 ]; then
	[ "${BASELINE:-0}" != 1 ] && [ -z "${G8-}" ] && [ -z "${VARIANT:-}" ] && [ -z "${XPATCHES:-}" ] ||
		{ echo "G9REF=1 is not allowed with BASELINE, G8, VARIANT or XPATCHES" >&2; exit 2; }
	VARIANT=g9ref; BASE_PATCHES=1; DEFS=-DFROGOS_SOUND_RING
	XPATCHES=$HERE/patches/0007-frog2000-sound-ring.patch
fi
if [ "${DSREF:-0}" = 1 ]; then
	[ "${BASELINE:-0}" != 1 ] && [ "${G9REF:-0}" != 1 ] && [ -z "${G8-}" ] && [ -z "${VARIANT:-}" ] && [ -z "${XPATCHES:-}" ] ||
		{ echo "DSREF=1 is not allowed with BASELINE, G9REF, G8, VARIANT or XPATCHES" >&2; exit 2; }
	VARIANT=dsref; BASE_PATCHES=1; DEFS="-DFROGOS_SOUND_RING -DFROGOS_DIRECT_SOUND"
	XPATCHES="$HERE/patches/0007-frog2000-sound-ring.patch $HERE/patches/0012-frog2000-direct-sound.patch"
fi
SERIES=frog2000; CHECK=${CHECK:-0}
case ${G8-} in
''|1) ;;
0)	[ "${BASELINE:-0}" != 1 ] || { echo "G8=0 is not allowed with BASELINE=1" >&2; exit 2; }
	VARIANT=${VARIANT:-nog8} ;;
*)	echo "G8 must be 0 or 1 (or unset)" >&2; exit 2 ;;
esac
[ "${G8-}" = 1 ] && [ "${BASELINE:-0}" = 1 ] && { echo "G8=1 is not allowed with BASELINE=1" >&2; exit 2; }
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=gpsp_multicore-base; BENCH=$NAME; DEFS_USED=; SERIES=none; CHECK=${CHECK_BASE:-1}
	[ -z "${TRANSLATOR_OPT:-}" ] || { echo "TRANSLATOR_OPT is not allowed with BASELINE=1" >&2; exit 2; }
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=gpsp_multicore-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	[ "${BASE_PATCHES:-0}" = 1 ] && SERIES=none
else
	NAME=gpsp_multicore; BENCH=gpsp_multicore-frog2000; DEFS_USED=$FROG2000_DEFS
fi
if [ "${G8-}" = 0 ]; then
	DEFS_USED=$(nog8 "$DEFS_USED")
elif [ "${G8-}" = 1 ]; then
	case " $DEFS_USED " in *" -DFROGOS_SMC_BLOCKS "*) ;; *) DEFS_USED="${DEFS_USED:+$DEFS_USED }-DFROGOS_SMC_BLOCKS" ;; esac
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

TREE=$TREES/$NAME
rm -rf "$TREE"; mkdir -p "$TREE"
git -C "$SRC" archive --format=tar "$REV" | tar -x -C "$TREE"
APPLIED=
for p in gpsp-mips-validate gpsp-mips-pic; do
	patch -s -d "$TREE" -p1 < "$FRONT/patches/mufrog/$p.patch"; APPLIED="$APPLIED,fe:$p"
done
for p in $PLIST; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,$(basename "$p" .patch)"
done
for p in ${XPATCHES:-}; do
	[ -n "${VARIANT:-}" ] && [ "${BASELINE:-0}" != 1 ] || { echo "XPATCHES needs VARIANT=name" >&2; exit 2; }
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,x:$(basename "$p" .patch)"
done
APPLIED=${APPLIED#,}

# frog2k's MUFROG_CORE_CFLAGS + include dirs + MUFROG_gpsp_multicore_EXTRA_CFLAGS.
MUFROG="-EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -Os \
-fomit-frame-pointer -ffunction-sections -fdata-sections -fno-unwind-tables \
-fno-asynchronous-unwind-tables -ffast-math -D_GNU_SOURCE -D__LIBRETRO__ \
-Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=implicit-int"
INCS="-I$TREE -I$TREE/src -I$TREE/emu -I$TREE/libretro -I$TREE/libretro/libretro-common/include \
-I$TREE/platform/common/tremor -I$TREE/zlib -I$SYSINC -I$FE_LRINC"
EXTRA="-DSF2000 -DMMAP_JIT_CACHE -DHAVE_DYNAREC -DMIPS_ARCH -DGPSP_DYNAREC_SAFE_SMC_PATCH \
-DGPSP_DYNAREC_SAFE_FALLBACK -DGPSP_ROM_BUFFER_MMAP -DSMALL_TRANSLATION_CACHE -DROM_BUFFER_SIZE=16 \
-DFRONTEND_SUPPORTS_RGB565 -DSF2000_OPTIMIZATION_LEVEL=2"
CF="$MUFROG $INCS $EXTRA${DEFS_USED:+ $DEFS_USED}"
CCW=
if [ "${CCACHE:-1}" != 0 ] && command -v ccache >/dev/null 2>&1; then
	CCW="ccache "
	export CCACHE_DIR=$OUT/gba/ccache CCACHE_BASEDIR=$TREES CCACHE_NOHASHDIR=1
	mkdir -p "$CCACHE_DIR"
fi
mk() {
	make -C "$TREE" -f Makefile platform=unix STATIC_LINKING=1 STATIC_LINKING_LINK=1 fpic=-fPIC \
		TARGET="$TREE/core.a" CC="$CCW${X}gcc" CXX="$CCW${X}g++" AR="${X}ar" \
		CFLAGS="$CF" CXXFLAGS="$CF " HAVE_DYNAREC=1 CPU_ARCH=mips MMAP_JIT_CACHE=1 SF2000=1 "$@"
}
# The 360-frame splash (main.c) draws a date: time() when the clock reads
# after 1971, else __DATE__.  The SF2000 has no RTC and boots at 1970, and
# the gates pin the guest clock to 0 (qemu-mipsel-gate -fixed-realtime 0),
# so on the device and in every gate the splash shows __DATE__ and it is
# part of the video hash: pin it to the day frog2k built the shipped core
# so it does not depend on the build day.  (A qemu run with the
# host clock would draw the host's date instead: that is why the gates pin
# the clock, not this.)
export SOURCE_DATE_EPOCH=${SOURCE_DATE_EPOCH:-1796861160}
OPT=-O3
# The renderers for size: with -O3 they push each other, the stubs and the
# translated code out of the 16 KiB I-cache (README.md "Slow scenes").
# VIDEO_OPT= builds them with -O3 like the rest, as BASELINE and VARIANT do.
if [ "${BASELINE:-0}" = 1 ] || [ -n "${VARIANT:-}" ]; then VIDEO_OPT=${VIDEO_OPT:-}
else VIDEO_OPT=${VIDEO_OPT--O2 -ftree-partial-pre -fgcse-after-reload -fsplit-paths}; fi
{
	if [ -n "${TRANSLATOR_OPT:-}" ]; then
		mk cpu_threaded.o OPTIMIZE="$TRANSLATOR_OPT -DNDEBUG"
		OPT="-O3 (cpu_threaded.o: $TRANSLATOR_OPT)"
	fi
	if [ -n "$VIDEO_OPT" ]; then
		mk video.o OPTIMIZE="$VIDEO_OPT -DNDEBUG"
		OPT="$OPT (video.o: $VIDEO_OPT)"
	fi
	mk -j"${JOBS:-4}"
} >"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }
# Our own files must build without warnings (docs/design.md §10); upstream's are not ours.
if grep -E 'warning:' "$TREE/build.log" | grep -q 'frog2000_'; then
	grep -E 'warning:' "$TREE/build.log" | grep 'frog2000_' >&2
	echo "warnings in Frog2000 sources" >&2; exit 1
fi

# Equivalence with frog2k's shipped archive: same members, byte-identical.
FEA=$FRONT/build/mufrog/raw/gpsp-multicore.a
if [ "$CHECK" = 1 ] && [ -f "$FEA" ]; then
	C=$TREE/check; rm -rf "$C"; mkdir -p "$C/fe" "$C/us"
	(cd "$C/fe" && ${X}ar x "$FEA") && (cd "$C/us" && ${X}ar x "$TREE/core.a")
	if diff -r "$C/fe" "$C/us" >/dev/null; then
		echo "$NAME: all $(ls "$C/us" | wc -l) objects byte-identical to $FEA"
	else
		diff -rq "$C/fe" "$C/us" >&2 || true
		echo "$NAME: objects differ from frog2k's $FEA" >&2; exit 1
	fi
fi

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv -f "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
# abi: gpSP states carry GBA_STATE_VERSION (savestate.h); the .info abi is
# that value, so a layout change in the series shows up here.
STATE_ABI=$(sed -n 's/^#define GBA_STATE_VERSION[[:space:]]*\(0x[0-9A-Fa-f]*\).*/\1/p' "$TREE/savestate.h")
RATE=$(awk '/^#define GBA_SOUND_FREQUENCY/ {r=$3} END {gsub(/[()]/,"",r); print r}' "$TREE/sound.h")
printf 'core=gpsp_multicore abi=%s rate=%s opt=%s patches=%s\n' "$STATE_ABI" "$RATE" "$OPT" "$APPLIED" > "$OUT/cores/$NAME.info"
printf '%s\n' "$CF" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info"); defs='$DEFS_USED'"

# The I-cache layout travels with the archive (round 4, performance pass 1):
# the default build installs layout/gpsp_multicore.order as $OUT/cores/$NAME.order,
# which link-frogbench.sh and player/build.sh pass to ld as
# --section-ordering-file (it only moves input sections: same code).  The
# order is absolute against the device link (frogbench's
# bench/layout/gpsp_multicore-frog2000.pins holds its first unit's offset); see README
# "I-cache order".  ORDER=FILE uses another order, ORDER= none; BASELINE and
# VARIANT builds have none unless ORDER is given.
if [ -n "${ORDER+set}" ]; then ORD=$ORDER
elif [ "$NAME" = gpsp_multicore ]; then ORD=$HERE/layout/gpsp_multicore.order
else ORD=; fi
rm -f "$OUT/cores/$NAME.order"
[ -z "$ORD" ] || cp "$ORD" "$OUT/cores/$NAME.order"

[ "${NOBENCH:-0}" = 1 ] && exit 0
# frogbench links (bench/link-frogbench.sh: qemu + device binaries,
# audited).  build_lrc inside it is not safe to run twice at once.
flock "$OUT/cores/.gpsp_multicore-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
