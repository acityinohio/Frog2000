#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/pce_fast/build.sh: Beetle PCE Fast (PC Engine, TurboGrafx-16) for Frog2000.
#
# A candidate, measured for the issue "Add PC Engine / TurboGrafx-16": no
# player, launcher or card uses it yet.  README.md in this directory has the numbers.
#
# Contract (cores/common.sh):
#   default      $OUT/cores/pce_fast.a + .info + .flags; frogbench
#                $OUT/bench/{qemu,device}/frogbench-pce_fast-frog2000.
#                Source: pinned beetle-pce-fast-libretro, then this
#                directory's patches/*.patch in name order.  Defines:
#                FROG2000_DEFS (default: all that the patches have).
#                The processor (huc6280.c) is compiled with -Os: with -O2 its
#                main function is 42 KB, 2.6 times the instruction cache.
#   BASELINE=1   $OUT/cores/pce_fast-base.a: -O2 and without our defines, for
#                comparisons; frogbench frogbench-pce_fast-base.
#   VARIANT=name [DEFS="-D..."] [OPT=O2|O3|Os] [CPU_OPT=...] [EXTRA_PATCHES="/abs/x.patch ..."]
#                experiment build $OUT/cores/pce_fast-<name>.a; frogbench
#                frogbench-pce_fast-<name>.
#   NOBENCH=1    skip the frogbench links.
#
# Only HuCards are meant: compressed CD images (CHD) and real CD drives are
# left out.  The rest of the CD code is still linked in, but never runs.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
. "$HERE/../common.sh"

REV=2e08e70fdb558ad865b738d48ffab5b03c4716e7
clone pce_fast https://github.com/libretro/beetle-pce-fast-libretro.git "$REV"
SRC=$DEPS/pce_fast

OPT=${OPT:-O2}
FROG2000_DEFS=${FROG2000_DEFS--DFROGOS_LAZY_TILES -DFROGOS_MIX_RUNS -DFROGOS_DIRECT_MEM -DFROGOS_SPRITES -DFROGOS_AV_ENABLE -DFROGOS_SF2_PAD}
CPU_OPT=${CPU_OPT:-Os}
EXTRA=
if [ "${BASELINE:-0}" = 1 ]; then
	NAME=pce_fast-base; BENCH=$NAME; DEFS_USED=; CPU_OPT=$OPT
elif [ -n "${VARIANT:-}" ]; then
	case $VARIANT in *[!A-Za-z0-9._-]*|base|frog2000) echo "bad VARIANT name '$VARIANT'" >&2; exit 2 ;; esac
	NAME=pce_fast-$VARIANT; BENCH=$NAME; DEFS_USED=${DEFS-$FROG2000_DEFS}
	EXTRA=${EXTRA_PATCHES:-}
else
	NAME=pce_fast; BENCH=pce_fast-frog2000; DEFS_USED=$FROG2000_DEFS
fi

TREE=$TREES/$NAME
rm -rf "$TREE"; mkdir -p "$TREE"
git -C "$SRC" archive --format=tar "$REV" | tar -x -C "$TREE"
APPLIED=
for p in "$HERE"/patches/*.patch $EXTRA; do
	[ -f "$p" ] || continue
	patch -s -d "$TREE" -p1 < "$p"; APPLIED="$APPLIED,$(basename "$p" .patch)"
done
APPLIED=${APPLIED#,}

LATE="$(core_flags "$OPT") $DEFS_USED"
# the compiler, with another level for one file
cat > "$TREE/frog-gcc" <<W
#!/bin/sh
case " \$* " in *huc6280.c\ *) LATE_FLAGS="\$LATE_FLAGS -$CPU_OPT" ;; esac
exec "$WRAP/gcc" "\$@"
W
chmod +x "$TREE/frog-gcc"
# GIT_VERSION is fixed: the tree is not a git checkout
LATE_FLAGS=$LATE make -s -C "$TREE" platform=unix STATIC_LINKING=1 GIT_VERSION='" 2e08e70"' \
	HAVE_CHD=0 HAVE_CDROM=0 FRONTEND_SUPPORTS_RGB565=1 \
	CC="$TREE/frog-gcc" CXX="$WRAP/g++" AR="${X}ar" TARGET="$TREE/core.a" -j"${JOBS:-4}" \
	>"$TREE/build.log" 2>&1 || { tail -40 "$TREE/build.log" >&2; exit 1; }

cp "$TREE/core.a" "$OUT/cores/$NAME.a.tmp" && mv "$OUT/cores/$NAME.a.tmp" "$OUT/cores/$NAME.a"
printf 'core=pce_fast abi=1 rate=44100 opt=-%s,cpu-%s patches=%s name=Beetle-PCE-Fast version=2e08e70 channels=stereo defs=%s\n' \
	"$OPT" "$CPU_OPT" "$APPLIED" "$(echo $DEFS_USED | tr ' ' ',')" > "$OUT/cores/$NAME.info"
printf '%s\n' "$LATE" > "$OUT/cores/$NAME.flags"
echo "$NAME: $(stat -c %s "$OUT/cores/$NAME.a") bytes; $(cat "$OUT/cores/$NAME.info")"

[ "${NOBENCH:-0}" = 1 ] && exit 0
flock "$OUT/cores/.lrc-link.lock" "$FROG2000/bench/link-frogbench.sh" "$NAME" "$BENCH"
