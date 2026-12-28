#!/bin/sh
# SPDX-License-Identifier: MIT
#
# launcher/build.sh: build frog2000-launcher (docs/design.md §5).
#
# Outputs:
#   $OUT/launcher/frog2000-launcher        device: static PIE for the SF2000
#                                        (rcrt1, nommu_new allocator via
#                                        --wrap, libfrog.a + libhcge.a),
#                                        stripped, passed through audit.sh
#   $OUT/launcher/frog2000-launcher.debug  the same link, unstripped
#   $OUT/launcher/host/frog2000-launcher   x86-64 -DFROG_HOST: the screenshot
#                                        renderer and scripted-input test
#                                        runner (launcher/hostio.c)
#   $OUT/launcher/mipshost/frog2000-launcher  MIPS -DFROG_HOST, static, for
#                                        qemu-mipsel runs of the same tests
#   $OUT/launcher/mipshost/packbench     art-pack decode / ROM-CRC costs
#                                        (test/packbench.c, tools/qbench.sh)
#   $OUT/launcher/host/standin           the stand-in player (test/standin.c)
#   $OUT/launcher/guest/standin          the same stand-in as a device program
#                                        (static PIE), for test/qemu_launcher.py
# Host builds use their own libfrog archives (lib/build.sh --test-archives)
# with FROG_SD=$OUT/launcher/fx/sd (a symlink the tests point at a fixture
# tree) and FROG_TMP_DIR=$OUT/launcher/fx/tmp.
#
# Needs $OUT/lib/libfrog.a and libhcge.a (lib/build.sh); builds them
# when missing.  Environment: OUT (or FROG2000_OUT), TC, FROG2000_WORK, HOSTCC.
# Idempotent: every output is rebuilt in a temporary directory and moved
# into place.  Fails on any compiler warning in our files.
# FROG2000_LAUNCHER_SED=EXPR launcher/build.sh OUTPUT (test/mutations.sh
# only) builds a device mutant: the sed expression is applied to a copy of
# main.c (it must change it), only the device launcher is built, to OUTPUT
# (required; never $OUT/launcher/frog2000-launcher), and nothing else in
# $OUT/launcher is touched.
set -eu

HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
REPO=$FROG2000
LIB=$FROG2000/lib
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
LGCC=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
HOSTCC=${HOSTCC:-gcc}
export OUT TC FROG2000_WORK="$WORK"

[ -x "${X}gcc" ] || { echo "launcher/build.sh: no MIPS toolchain at $TC" >&2; exit 1; }

D=$OUT/launcher
FX=$D/fx
mkdir -p "$D" "$FX/tmp"

SRCS="main.c games.c art.c ui.c icons.c uidat.c ident.c"
WARN="-std=c11 -Wall -Wextra"

# libfrog: build it when missing or older than any of its sources.
if [ ! -f "$OUT/lib/libfrog.a" ] || [ ! -f "$OUT/lib/libhcge.a" ] || [ ! -f "$OUT/lib/frog.cflags" ] ||
	[ -n "$(find "$LIB/src" "$LIB/include" "$LIB/build.sh" "$LIB/tools" -newer "$OUT/lib/libfrog.a" 2>/dev/null | head -n 1)" ]; then
	"$LIB/build.sh"
fi

T=$(mktemp -d "$D/build.XXXXXX")
trap 'rm -rf "$T"' EXIT

SRCDIR=$HERE
MUT=${FROG2000_LAUNCHER_SED:-}
if [ -n "$MUT" ]; then
	if [ $# -eq 0 ] || [ "$1" = "$D/frog2000-launcher" ]; then
		echo "launcher/build.sh: a mutant needs its own OUTPUT" >&2
		exit 1
	fi
	SRCDIR=$T/msrc
	mkdir -p "$SRCDIR"
	cp "$HERE"/*.c "$HERE"/*.h "$SRCDIR/"
	sed -i "$MUT" "$SRCDIR/main.c"
	if cmp -s "$HERE/main.c" "$SRCDIR/main.c"; then
		echo "launcher/build.sh: FROG2000_LAUNCHER_SED did not change main.c" >&2
		exit 1
	fi
fi

# cc_all CC FLAGS OBJDIR SRC...: compile, fail on any warning.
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
			echo "launcher/build.sh: compiler output for $s (warnings are errors)" >&2
			exit 1
		fi
	done
}

# ---- device ----
DEVF=$(cat "$OUT/lib/frog.cflags")
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEVF $WARN -I$SRCDIR" "$T/dev" $(for s in $SRCS; do echo "$SRCDIR/$s"; done)
${X}g++ -O2 -march=mips32 -mabi=32 -msoft-float -fPIC -mabicalls -std=c++17 \
	-c "$WORK/frog2k-linux-frontend/src/nommu_new.cpp" -o "$T/dev/nommu_new.o"
${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T"/dev/*.o \
	"$OUT/lib/libfrog.a" "$OUT/lib/libhcge.a" -lm \
	-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
	"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/frog2000-launcher.debug" 2> "$T/link.log" ||
	{ cat "$T/link.log" >&2; exit 1; }
if grep -v 'linking abicalls files with non-abicalls' "$T/link.log" | grep -q .; then
	cat "$T/link.log" >&2
	echo "launcher/build.sh: linker warnings" >&2
	exit 1
fi
${X}strip --strip-all -o "$T/frog2000-launcher" "$T/frog2000-launcher.debug"
"$FROG2000/tools/audit.sh" "$T/frog2000-launcher" "$T/frog2000-launcher.debug"
if [ -n "$MUT" ]; then
	mkdir -p "$(dirname "$1")"
	mv -f "$T/frog2000-launcher" "$1"
	echo "launcher/build.sh: mutant $MUT -> $1 ($(wc -c < "$1") bytes)"
	exit 0
fi
mv -f "$T/frog2000-launcher.debug" "$D/frog2000-launcher.debug"
mv -f "$T/frog2000-launcher" "$D/frog2000-launcher"
echo "launcher/build.sh: device -> $D/frog2000-launcher ($(wc -c < "$D/frog2000-launcher") bytes)"

# ---- the stand-in player as a guest program (QEMU system tests,
# test/qemu_launcher.py): linked exactly like the device programs ----
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEVF $WARN" "$T/guest" "$HERE/test/standin.c"
${X}g++ -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections \
	"$S/rcrt1.o" "$S/crti.o" "$LGCC/crtbeginS.o" "$T/guest/standin.o" "$T/dev/nommu_new.o" \
	-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free \
	"$LGCC/crtendS.o" "$S/crtn.o" -o "$T/guest/standin" 2> "$T/glink.log" ||
	{ cat "$T/glink.log" >&2; exit 1; }
${X}strip --strip-all "$T/guest/standin"
"$FROG2000/tools/audit.sh" "$T/guest/standin" > "$T/gaudit.log" 2>&1 || { cat "$T/gaudit.log" >&2; exit 1; }
mkdir -p "$D/guest"
mv -f "$T/guest/standin" "$D/guest/standin"

# ---- host archives with the fixture SD ----
"$LIB/build.sh" --test-archives "$FX/lib" "$FX/sd" "$FX/tmp" > "$T/libtest.log" 2>&1 ||
	{ cat "$T/libtest.log" >&2; exit 1; }

# heap accounting and presentation accounting of the test runner (hostio.c)
WRAPS="-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free"
WRAPS="$WRAPS -Wl,--wrap=frog_fb_open,--wrap=frog_fb_close,--wrap=frog_fb_present"
WRAPS="$WRAPS -Wl,--wrap=frog_fb_present_rows,--wrap=frog_backlight"
HSRCS="$(for s in $SRCS hostio.c; do echo "$HERE/$s"; done)"

# ---- host (x86-64) ----
# shellcheck disable=SC2086
cc_all "$HOSTCC" "-O2 -g $WARN $(cat "$FX/lib/host/frog.cflags") -I$HERE -I$LIB/third_party/stb" \
	"$T/host" $HSRCS
mkdir -p "$D/host"
$HOSTCC -o "$T/host/frog2000-launcher" "$T"/host/*.o "$FX/lib/host/libfrog.a" -lm $WRAPS
# shellcheck disable=SC2086
cc_all "$HOSTCC" "-O2 -g $WARN" "$T/host" "$HERE/test/standin.c"
$HOSTCC -o "$T/host/standin" "$T/host/standin.o"
mv -f "$T/host/frog2000-launcher" "$D/host/frog2000-launcher"
mv -f "$T/host/standin" "$D/host/standin"
echo "launcher/build.sh: host -> $D/host/frog2000-launcher"

# ---- mipshost (MIPS FROG_HOST, static, qemu-mipsel) ----
DEV_NOINC=$(sed 's/ -I[^ ]*//g' "$OUT/lib/frog.cflags")
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEV_NOINC $WARN $(cat "$FX/lib/mipshost/frog.cflags") -I$HERE -I$LIB/third_party/stb" \
	"$T/mipshost" $HSRCS
mkdir -p "$D/mipshost"
${X}gcc -static -no-pie -Wl,--gc-sections -o "$T/mipshost/frog2000-launcher" "$T"/mipshost/*.o \
	"$FX/lib/mipshost/libfrog.a" -lm $WRAPS 2> "$T/mlink.log" || { cat "$T/mlink.log" >&2; exit 1; }
mv -f "$T/mipshost/frog2000-launcher" "$D/mipshost/frog2000-launcher"
echo "launcher/build.sh: mipshost -> $D/mipshost/frog2000-launcher"
# packbench: art-pack decode and ROM-CRC step costs for tools/qbench.sh
# shellcheck disable=SC2086
cc_all "${X}gcc" "$DEV_NOINC $WARN $(cat "$FX/lib/mipshost/frog.cflags")" "$T/pb" "$HERE/test/packbench.c"
${X}gcc -static -no-pie -Wl,--gc-sections -o "$T/pb/packbench" "$T/pb/packbench.o" \
	"$FX/lib/mipshost/libfrog.a" -lm
mv -f "$T/pb/packbench" "$D/mipshost/packbench"
