#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/build.sh CORE [ARCHIVE]: build the Frog2000 player for one
# core (docs/design.md §6).  CORE is gambatte, quicknes, genesis and snes (our own,
# cores/frog2000-genesis and cores/frog2000-snes), gpsp_multicore or pce_fast, as in
# the table of lib/src/frog_sys.c.  ARCHIVE defaults to $OUT/cores/CORE.a, else
# $OUT/cores/CORE-base.a, else a private baseline build (priv-core.sh,
# $OUT/ui-priv).  The core's state ABI comes from the archive's .info
# ("abi=") and is compiled in as -DFROG_CORE_ABI.
#
# Outputs:
#   $OUT/player/frog2000-CORE         device: static PIE for the SF2000 (rcrt1,
#                                   nommu_new allocator via --wrap, mmap and
#                                   mmap64 through content.c's failure
#                                   record via --wrap, ioctl through player.c's
#                                   short wait for the engine (with the old
#                                   Super NES core also syscall: superfx.c), libfrog.a,
#                                   libhcge.a, the core archive, lrc.a),
#                                   stripped and passed through audit.sh
#   $OUT/player/frog2000-CORE.debug   the same link, unstripped
#   $OUT/player/qemu/frog2000-CORE    MIPS -DFROG_HOST, static non-PIE for
#                                   qemu-mipsel: software GE (host/soft_ge.c),
#                                   WAV ALSA, memory framebuffer with PPM
#                                   dumps, virtual clock (host/host_io.c),
#                                   scripted pad and injected ADC (libfrog's
#                                   FROG_HOST stand-ins)
# The qemu build links its own libfrog (lib/build.sh --test-archives) with
# FROG_SD=$OUT/player/fx/sd and FROG_TMP_DIR=$OUT/player/fx/tmp; the tests
# populate those directories.
#
# Environment: OUT (or FROG2000_OUT), TC, FROG2000_WORK.  Idempotent: outputs are
# built in a temporary directory and moved into place.  Fails on any
# compiler or linker warning in the player's sources.
# Test knobs (test/mutations.sh): PLAYER_SRC, a copy of this directory's
# sources to build instead; PLAYER_OUT, the output directory instead of
# $OUT/player (the fixture $OUT/player/fx is shared); PLAYER_DEVICE_ONLY=1
# stops after the device link (an older player source
# whose qemu variant does not fit the current tree); PLAYER_QEMU_ONLY=1
# skips the device build.
# Link knobs (the same as bench/link-frogbench.sh):
#   ORDER_FILE=FILE    ld section-ordering file for the device and qemu links
#                      (-Wl,--section-ordering-file=FILE).  Unset: the
#                      archive's own ordering file, ARCHIVE with .a replaced
#                      by .order, when it exists (the core's I-cache layout,
#                      e.g. $OUT/cores/snes.order; cores/frog2000-snes/
#                      README.md, "The order in memory").  Empty: none.
#   EXTRA_LDFLAGS=...  further flags for both final links (g++ driver
#                      syntax, split on blanks), after the ordering file.
# $D/qemu/frog2000-CORE.build records the ordering file and extra flags used.
set -eu
unset CDPATH   # cd must not print or pick another directory (HERE below)

usage() { echo "usage: build.sh CORE [ARCHIVE]" >&2; exit 2; }
[ $# -ge 1 ] && [ $# -le 2 ] || usage
CORE=$1
ARCHIVE=${2:-}
case $CORE in
gambatte|quicknes|genesis|snes|gpsp_multicore|pce_fast) ;;
*) usage ;;
esac

HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
SRC=${PLAYER_SRC:-$HERE}
REPO=$FROG2000
LIB=$FROG2000/lib
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
LGCC=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
DEPS=${FROG2000_DEPS:-$WORK/deps}
LRINC=$DEPS/libretro-common/include
F2L=$WORK/frog2k-linux
FRONT=$WORK/frog2k-linux-frontend
export OUT TC FROG2000_WORK="$WORK"

[ -x "${X}gcc" ] || { echo "player/build.sh: no MIPS toolchain at $TC" >&2; exit 1; }
[ -f "$LRINC/libretro.h" ] || { echo "player/build.sh: no $LRINC/libretro.h" >&2; exit 1; }

# ---- the core archive and its ABI ----
if [ -z "$ARCHIVE" ]; then
	if [ -f "$OUT/cores/$CORE.a" ]; then
		ARCHIVE=$OUT/cores/$CORE.a
	elif [ -f "$OUT/cores/$CORE-base.a" ]; then
		ARCHIVE=$OUT/cores/$CORE-base.a
	else
		sh "$HERE/priv-core.sh" "$CORE"
		ARCHIVE=$OUT/ui-priv/cores/$CORE-base.a
	fi
fi
[ -f "$ARCHIVE" ] || { echo "player/build.sh: no archive $ARCHIVE" >&2; exit 1; }
INFO=${ARCHIVE%.a}.info
[ -f "$INFO" ] || INFO=$OUT/cores/$CORE.info
[ -f "$INFO" ] || { echo "player/build.sh: no .info for $ARCHIVE" >&2; exit 1; }
ABI=$(sed -n '1s/.*[ ]abi=\([^ ]*\).*/\1/p' "$INFO")
case $ABI in
''|*[!0-9a-fA-Fx]*) echo "player/build.sh: no abi= in $INFO" >&2; exit 1 ;;
esac
# the archive's section-ordering file (only moves input sections)
if [ -n "${ORDER_FILE+set}" ]; then ORD=$ORDER_FILE; else ORD=${ARCHIVE%.a}.order; [ -f "$ORD" ] || ORD=; fi
if [ -n "$ORD" ]; then
	[ -f "$ORD" ] || { echo "player/build.sh: no ordering file $ORD" >&2; exit 1; }
	ORD=$(cd "$(dirname "$ORD")" && pwd)/$(basename "$ORD")
fi
OF=${ORD:+-Wl,--section-ordering-file=$ORD}
XLD=${EXTRA_LDFLAGS:-}
LRC=$OUT/cores/lrc.a
[ -f "$LRC" ] || { echo "player/build.sh: no $LRC (cores build_lrc)" >&2; exit 1; }

D=${PLAYER_OUT:-$OUT/player}
FX=$OUT/player/fx
mkdir -p "$D/qemu" "$FX/sd" "$FX/tmp"

# libfrog: build it when missing or older than any of its sources.
if [ ! -f "$OUT/lib/libfrog.a" ] || [ ! -f "$OUT/lib/libhcge.a" ] || [ ! -f "$OUT/lib/frog.cflags" ] ||
	[ -n "$(find "$LIB/src" "$LIB/include" "$LIB/build.sh" "$LIB/tools" -newer "$OUT/lib/libfrog.a" 2>/dev/null | head -n 1)" ]; then
	JOBS=2 "$LIB/build.sh"
fi
# The qemu build's libfrog (fixture SD and tmp paths), likewise.
if [ ! -f "$FX/lib/mipshost/libfrog.a" ] || [ ! -f "$FX/lib/mipshost/frog.cflags" ] ||
	[ -n "$(find "$LIB/src" "$LIB/include" "$LIB/build.sh" "$LIB/tools" -newer "$FX/lib/mipshost/libfrog.a" 2>/dev/null | head -n 1)" ]; then
	mkdir -p "$FX/lib"
	JOBS=2 "$LIB/build.sh" --test-archives "$FX/lib" "$FX/sd" "$FX/tmp" > "$D/libtest.log" 2>&1 ||
		{ cat "$D/libtest.log" >&2; exit 1; }
fi

T=$(mktemp -d "$D/build-$CORE.XXXXXX")
trap 'rm -rf "$T"' EXIT

# cc_all CC FLAGS OBJDIR SRC...: compile, fail on any compiler output.
cc_all() {
	cc=$1 flags=$2 od=$3
	shift 3
	mkdir -p "$od"
	for s in "$@"; do
		o=$od/$(basename "${s%.c}").o
		# shellcheck disable=SC2086
		$cc $flags -c "$s" -o "$o" 2> "$o.log" || { cat "$o.log" >&2; exit 1; }
		if [ -s "$o.log" ]; then
			cat "$o.log" >&2
			echo "player/build.sh: compiler output for $s (warnings are errors)" >&2
			exit 1
		fi
	done
}

# link_check LOG: fail on linker output other than the toolchain's known
# abicalls note.
link_check() {
	if grep -v 'linking abicalls files with non-abicalls' "$1" | grep -q .; then
		cat "$1" >&2
		echo "player/build.sh: linker warnings" >&2
		exit 1
	fi
}

# The frontend builds every file with -D_POSIX_C_SOURCE=200809L.
WARN="-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra"
INCS="-I$SRC -I$LRINC -I$F2L/ge -I$F2L/audio -I$F2L/include"
DEFS="-DFROG_CORE_ABI=$ABI -DFROG_CORE_ID=\"$CORE\""
SFX= SFXLD=
# The Super NES core that the first card had, only to compare with: player/build.sh snes $OUT/cores/snes9x2005.a.
# It brings the crash latch of its Super FX translator (superfx.h).
if grep -q '^core=snes9x2005 ' "$INFO"; then
	DEFS="$DEFS -DFROG_SUPERFX"
	SFX=$SRC/superfx.c SFXLD=-Wl,--wrap=syscall
fi
# PicoDrive, which the first card had for Genesis, Master System and Game Gear, likewise: player/build.sh genesis
# $OUT/cores/picodrive.a.  It gets its own fixed options (lib/src/frog_coreopts.c).
if grep -q '^core=picodrive ' "$INFO"; then DEFS="$DEFS -DFROG_CORE_OPTS=\"picodrive\""; fi
SRCS="$SRC/player.c $SRC/chord.c $SRC/padmap.c $SRC/badge.c $SRC/pausemenu.c \
$SRC/saves.c $SRC/statepic.c $SRC/content.c $SRC/sf2000_pacer.c $SRC/tearcheck.c $SFX"
# The frontend's audio and platform modules, built with the frontend's flags.
FSRCS="$F2L/audio/hc15xx_resampler.c $F2L/platform/hc15xx_retained.c"
FWARN="-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra"

# ---- device ----
if [ "${PLAYER_QEMU_ONLY:-0}" != 1 ]; then
	DEVF=$(cat "$OUT/lib/frog.cflags")
	# shellcheck disable=SC2086
	cc_all "${X}gcc" "$DEVF $WARN $INCS $DEFS" "$T/dev" $SRCS
	# shellcheck disable=SC2086
	cc_all "${X}gcc" "$DEVF $FWARN -I$F2L/audio -I$F2L/include" "$T/dev" $FSRCS
	${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
		-c "$FRONT/src/nommu_new.cpp" -o "$T/dev/nommu_new.o"
	${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 -Wall -Wextra \
		-c "$SRC/oom.cpp" -o "$T/dev/oom.o"
	# shellcheck disable=SC2086
	${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections ${OF:+"$OF"} $XLD \
		"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T"/dev/*.o \
		"$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" "$ARCHIVE" "$LRC" -lm \
		-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
		-Wl,--wrap=mmap,--wrap=mmap64,--wrap=ioctl $SFXLD \
		"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/frog2000-$CORE.debug" 2> "$T/link.log" ||
		{ cat "$T/link.log" >&2; exit 1; }
	link_check "$T/link.log"
	${X}strip --strip-all -o "$T/frog2000-$CORE" "$T/frog2000-$CORE.debug"
	"$FROG2000/tools/audit.sh" "$T/frog2000-$CORE" "$T/frog2000-$CORE.debug"
	mv -f "$T/frog2000-$CORE.debug" "$D/frog2000-$CORE.debug"
	mv -f "$T/frog2000-$CORE" "$D/frog2000-$CORE"
	echo "player/build.sh: device -> $D/frog2000-$CORE ($(wc -c < "$D/frog2000-$CORE") bytes, abi=$ABI, archive=$ARCHIVE${ORD:+, order=$ORD}${XLD:+, ldflags=$XLD})"
fi

[ "${PLAYER_DEVICE_ONLY:-0}" != 1 ] || exit 0

# ---- qemu (MIPS FROG_HOST, static, qemu-mipsel) ----
DEV_NOINC=$(sed 's/ -I[^ ]*//g' "$OUT/lib/frog.cflags")
HOSTF=$(cat "$FX/lib/mipshost/frog.cflags")
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEV_NOINC $WARN $HOSTF $INCS $DEFS" "$T/qemu" $SRCS \
	"$SRC/host/host_io.c" "$SRC/host/soft_ge.c"
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEV_NOINC $FWARN -I$F2L/audio -I$F2L/include" "$T/qemu" $FSRCS
${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -std=c++17 -Wall -Wextra \
	-c "$SRC/oom.cpp" -o "$T/qemu/oom.o"
# shellcheck disable=SC2086
${X}g++ -static -no-pie -Wl,--gc-sections ${OF:+"$OF"} $XLD -o "$T/qemu/frog2000-$CORE" "$T"/qemu/*.o \
	"$FX/lib/mipshost/libfrog.a" "$ARCHIVE" "$LRC" -lm -Wl,--wrap=mmap,--wrap=mmap64 $SFXLD 2> "$T/qlink.log" ||
	{ cat "$T/qlink.log" >&2; exit 1; }
link_check "$T/qlink.log"
mv -f "$T/qemu/frog2000-$CORE" "$D/qemu/frog2000-$CORE"
# one line of key=value words (test/run.py core_abi): blanks in the extra
# flags are written as commas
printf 'core=%s abi=%s archive=%s%s%s\n' "$CORE" "$ABI" "$ARCHIVE" "${ORD:+ order=$ORD}" \
	"${XLD:+ ldflags=$(printf %s "$XLD" | tr ' \t' ',,')}" > "$D/qemu/frog2000-$CORE.build"
echo "player/build.sh: qemu -> $D/qemu/frog2000-$CORE"
