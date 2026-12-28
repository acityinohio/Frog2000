#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/snes9x2005/build.sh: Snes9x 2005 for Frog2000 (stream SNES).
#
# Contract (cores/common.sh, docs/design.md §7):
#   default      $OUT/cores/snes9x2005.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-snes9x2005-frog2000.
#                Source: pinned snes9x2005, then the frog2k frontend patches
#                ($FRONT/patches/snes9x2005/*.patch), then this directory's
#                patches/*.patch in name order.  Defines: FROG2000_DEFS
#                (default "-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DM7_ASM", the
#                shipped set; README.md).  I-cache layout: the ld
#                --section-ordering-file layout/snes9x2005.order is copied
#                to $OUT/cores/snes9x2005.order and both frogbench links
#                use it (ORDER= overrides, ORDER= empty disables).
#   BASELINE=1   $OUT/cores/snes9x2005-base.a: the reference build, frontend
#                patches only, same flags, no FROG2000_DEFS; frogbench
#                frogbench-snes9x2005-base.
#   VARIANT=name [DEFS="-D..."] [PATCHES="0001 0003 ..."] [BASE_PATCHES=1]
#                experiment build $OUT/cores/snes9x2005-<name>.a with the
#                Frog2000 series (or only the listed patch-name prefixes; or,
#                with BASE_PATCHES=1, the frontend patches only) and DEFS
#                (default: FROG2000_DEFS); frogbench frogbench-snes9x2005-<name>.
#                EXTRA_PATCHES="/abs/x.patch ..." applies scratch patches after
#                the series (experiments and mutation checks; VARIANT only).
#                ORDER=FILE links its frogbench with that section-ordering
#                file (copied to $OUT/cores/snes9x2005-<name>.order); the
#                default for a VARIANT is no ordering file.
#   NOBENCH=1    skip the frogbench links.
#   RUNG=L0|L1|L2  another step of round 5's ladder than the shipped one
#                (README "The ladder"; for measurements and research):
#                L0 = patches 0019..0025 with round 4's one-level 65816 core,
#                L1 = L0 + the two-level 65816 core (and 0027),
#                L2 = L1 + the Super FX block translator (0026).
#                The shipped step is SHIPPED_RUNG below: its patches, defines
#                and layout are this file's and the usual ones.  The others
#                take theirs from layout/rungs/<RUNG>/ (rung.sh; order file and placement if they have their own).  A plain ./build.sh
#                builds the shipped step and nothing of the others.
#
# Flags: core_flags O2 (common.sh) + -DSF2000_NOMMU -DLAGFIX -fno-builtin,
# appended last through the $WRAP compilers, with the Makefile's own
# platform=unix set (-fno-builtin -fno-exceptions, -O2 -DNDEBUG -DLAGFIX
# -DLOAD_FROM_MEMORY): the flags of the shipped frog2k core
# (build-sdcard.log:3264) and of frogbench's buildcore.sh pic-O2.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=b60356971fc9caae02cd0853676dced886a08be7
SRC=$DEPS/snes9x2005
[ -d "$SRC/.git" ] || clone snes9x2005 https://github.com/libretro/snes9x2005.git "$REV"

# r10: 0016's line compositor on; FR_LAYPAD pads its code to whole L1 ways
# (layout/snes9x2005.order places it after S9xUpdateScreenRange; re-run
# test/fr/matched.sh for N after any change to fr_engine.c).  r11: mode 2
# (FR_M2) on, and FR_LAYPRE=3072 bytes before the engine's code.  r12:
# mode 7 (FR_M7, FR_M7M) and the S9xSetupOBJ fast path (FR_SOBJ) on,
# FR_LAYPRE=3028 and FR_LAYM7=128 (README "Results of the r12 build").  r13:
# FR_LAYPRE=2904 (S9xUpdateScreenRange 124 bytes larger with fr_fill16;
# README "Results of the r13 build").  Round 4 pass 3: FROGOS_SA1_IDLE (0018,
# the SA-1 "LDA dp ; BEQ" polling loop in closed form; test/sa1idle.sh).
# Round 5: GEN_ASM_PAD and FROGOS_SA1_POST belong to the retrained order file (layout/snes9x2005.order) and to
# gen/place65816.txt (inside patch 0004); they change together (README "I-cache layout").
SHIPPED_RUNG=L2
SHIPPED_SKIP=
RUNG=${RUNG:-$SHIPPED_RUNG}
DEFS_GIVEN=${FROG2000_DEFS+1}
FROG2000_DEFS=${FROG2000_DEFS--DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DM7_ASM -DFR_ENGINE -DFR_M2 -DFR_M7 -DFR_M7M -DFR_SOBJ -DFR_LAYPRE=2904 -DFR_LAYM7=128 -DFR_LAYPAD=5088 -DGEN_ASM_PAD=3016 -DWAIT_SKIP -DFROGOS_SA1_IDLE -DFROGOS_SPC_ASM -DFROGOS_SA1_PAD=232 -DFROGOS_SA1_POST=2496 -DGSU_JIT -DGSU_RUN_SIZE=14496 -DGSU_JIT_PAD=7028 -DGSU_JIT_DPAD=832 -DGSU_JIT_MAXI=96}
DEF_ORDER=$HERE/layout/snes9x2005.order
SKIP=$SHIPPED_SKIP; P0004=
if [ "$RUNG" != "$SHIPPED_RUNG" ]; then
	RD=$HERE/layout/rungs/$RUNG
	[ -f "$RD/rung.sh" ] || { echo "no RUNG '$RUNG' ($RD/rung.sh)" >&2; exit 2; }
	SHIPPED_DEFS=$FROG2000_DEFS; . "$RD/rung.sh"
	[ -n "$DEFS_GIVEN" ] || FROG2000_DEFS=$RUNG_DEFS
	SKIP=$RUNG_SKIP; [ ! -f "$RD/snes9x2005.order" ] || DEF_ORDER=$RD/snes9x2005.order
	# its 65816 core: the shipped patch 0004, or one generated for it
	if [ "$RUNG_TWO" = 0 ]; then
		P0004=$OUT/cores/.0004-$RUNG.patch; TWO=0 sh "$HERE/gen/mkpatch.sh" "$P0004" >/dev/null 2>&1
	elif [ -f "$RD/place65816.txt" ] && ! cmp -s "$RD/place65816.txt" "$HERE/gen/place65816.txt"; then
		P0004=$OUT/cores/.0004-$RUNG.patch; PLACE=$RD/place65816.txt sh "$HERE/gen/mkpatch.sh" "$P0004" >/dev/null 2>&1
	fi
	[ -z "$P0004" ] || [ -s "$P0004" ] || { echo "RUNG $RUNG: gen/mkpatch.sh failed" >&2; exit 1; }
fi
SERIES=frog2000
EXTRA=
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=snes9x2005-base; BENCH=snes9x2005-base; DEFS_USED=; SERIES=none; ORD=
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=snes9x2005-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	[ "${BASE_PATCHES:-0}" = 1 ] && SERIES=none
	EXTRA=${EXTRA_PATCHES:-}
	ORD=${ORDER:-}
else
	NAME=snes9x2005; BENCH=snes9x2005-frog2000; DEFS_USED=$FROG2000_DEFS
	ORD=${ORDER-$DEF_ORDER}
fi
[ -z "$ORD" ] || [ -f "$ORD" ] || { echo "no ordering file $ORD" >&2; exit 2; }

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
		keep=1
		for k in $SKIP; do case $b in "$k"*) keep=0 ;; esac; done
		[ $keep = 1 ] || continue
		case $b in 0004-*) [ -z "$P0004" ] || p=$P0004 ;; esac
		PLIST="$PLIST $p"
	done
fi

# Fresh tree from the pinned commit (git archive: never touches $SRC's checkout).
TREE=$TREES/$NAME
rm -rf "$TREE"; mkdir -p "$TREE"
git -C "$SRC" archive --format=tar "$REV" | tar -x -C "$TREE"
APPLIED=
for p in "$FRONT"/patches/snes9x2005/*.patch; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,fe:$(basename "$p" .patch)"
done
for p in $PLIST; do
	patch -s -d "$TREE" -p1 < "$p"; b=$(basename "$p" .patch); APPLIED="$APPLIED,${b#.}"
done
for p in $EXTRA; do
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,extra:$(basename "$p" .patch)"
done
APPLIED=${APPLIED#,}

# GIT_VERSION: the Makefile would put the commit of the repository around $TREE into the core, and
# the md5 sum in tools/build-card.sh would fit no build but one outside a checkout.
LATE="$(core_flags O2) -DSF2000_NOMMU -DLAGFIX -fno-builtin $DEFS_USED"
LATE_FLAGS=$LATE CFLAGS="$(core_flags O2) -DSF2000_NOMMU" \
	make -s -C "$TREE" platform=unix STATIC_LINKING=1 \
	CC="$WRAP/gcc" CXX="$WRAP/g++" AR="${X}ar" fpic= GIT_VERSION='" unknown"' TARGET="$TREE/core.a" -j"${JOBS:-4}" \
	>"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }
# Our own files must build without warnings (docs/design.md §10); upstream's are not ours.
if grep -E 'warning:' "$TREE/build.log" | grep -Eq 'frog2000_|cpu_trace|apu_trace|cpu_gen'; then
	grep -E 'warning:' "$TREE/build.log" | grep -E 'frog2000_|cpu_trace|apu_trace|cpu_gen' >&2
	echo "warnings in Frog2000 sources" >&2; exit 1
fi

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
# abi: the state format.  1 = upstream's raw struct images; patch 0006
# (complete save states) defines FROGOS_STATE_ABI in libretro.c (docs/design.md §7.1).
STATE_ABI=$(sed -n 's/^#define FROGOS_STATE_ABI \([0-9][0-9]*\).*/\1/p' "$TREE/libretro.c")
STATE_ABI=${STATE_ABI:-1}
printf 'core=snes9x2005 abi=%s rate=32040 opt=-O2 patches=%s\n' "$STATE_ABI" "$APPLIED" > "$OUT/cores/$NAME.info"
printf '%s\n' "$LATE" > "$OUT/cores/$NAME.flags"
# The I-cache layout travels with the archive: consumers (frogbench below,
# the player) add -Wl,--section-ordering-file=$OUT/cores/$NAME.order when
# that file exists.  It only moves input sections; a stale one from an
# earlier build of the same name is removed.
rm -f "$OUT/cores/$NAME.order"
[ -z "$ORD" ] || cp "$ORD" "$OUT/cores/$NAME.order"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info"); defs='$DEFS_USED'"

[ "${NOBENCH:-0}" = 1 ] && exit 0
# frogbench links: bench/link-frogbench.sh (the BENCH stream's
# recipe: bench/frogbench.c, libfrog, nommu_new, --wrap, audit) with
# ORDER_FILE set to this build's ordering file, or empty for none, so both
# the qemu and the device link get -Wl,--section-ordering-file exactly when
# the archive carries a layout.  This replaced a private copy of the recipe
# (link_bench) once link-frogbench.sh took ORDER_FILE: its binaries are
# byte-identical to link_bench's, ordered (qemu 103e2396..., device
# c862df82...) and unordered (9471d55a..., 9719c95d...).  ORDER_CHECK=1 is
# still accepted and changes nothing.
LOCK=$OUT/cores/.snes9x2005-link.lock   # build_lrc is not safe to run twice at once
ORDER_FILE=${ORD:+$OUT/cores/$NAME.order} flock "$LOCK" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
