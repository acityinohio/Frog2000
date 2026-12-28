#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/run.sh: build and run the libfrog unit tests
#   1. natively (x86-64, FROG_HOST), and
#   2. under qemu-mipsel -cpu 24Kc (MIPS FROG_HOST build, linked as the
#      device programs are: static PIE, rcrt1), which also runs the
#      asynchronous A/B writer's MIPS code (clone trampoline + inline
#      syscalls) under qemu-user.
# The tests use their own archives (build.sh --test-archives) whose
# FROG_SD / FROG_TMP_DIR point into $OUT/lib/test, so launcher fixtures
# under $OUT/ui-test are never touched.  Every test binary is linked with
# --wrap on the open entry points: an fd opened without O_CLOEXEC fails
# the run.
#
#   run.sh [test-name-prefix]      exit 0 only if both runs pass
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
WORK=${FROG2000_WORK:-$FROG2000/build/in}
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
QEMU=${QEMU_MIPSEL:-$WORK/qemu-user/inst/bin/qemu-mipsel}
HOSTCC=${HOSTCC:-gcc}
FILTER=${1:-}
export OUT TC FROG2000_WORK="$WORK"

T=$OUT/lib/test
mkdir -p "$T/host" "$T/mips" "$T/sd" "$T/tmp"
"$LIB/build.sh" --test-archives "$T/arch" "$T/sd" "$T/tmp"

DEV_FLAGS="-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC \
-fomit-frame-pointer -fno-strict-aliasing -ffunction-sections -fdata-sections"
CFL="-std=c11 -Wall -Wextra -DFROG_HOST -I$LIB/include -I$LIB/src -I$HERE -I$LIB/third_party/stb"
TSRC="$HERE/test_main.c $HERE/fixtures.c $HERE/wrap.c $HERE/t_misc.c $HERE/t_ab.c $HERE/t_zip.c \
$HERE/t_sys.c $HERE/t_pad.c $HERE/t_batt.c $HERE/t_draw.c $HERE/t_image.c $HERE/t_title.c"
WRAP_COMMON="-Wl,--wrap=open -Wl,--wrap=open64 -Wl,--wrap=openat"

# native
# shellcheck disable=SC2086
$HOSTCC -O1 -g $CFL -include "$T/arch/host/frog_host_config.h" $TSRC \
	"$T/arch/host/libfrog.a" -lm $WRAP_COMMON -Wl,--wrap=__open_2 -Wl,--wrap=__open64_2 \
	-o "$T/host/frog-tests" 2> "$T/host/build.log" || { cat "$T/host/build.log" >&2; exit 1; }
if grep -q "warning:" "$T/host/build.log"; then cat "$T/host/build.log" >&2; exit 1; fi

# MIPS: the device compile flags; linked -static -no-pie as every qemu-user
# build of the project is (bench/link-frogbench.sh): static-PIE
# binaries (rcrt1) do not start under qemu-user (even a hello world
# faults), they are for the device only.
# shellcheck disable=SC2086
${X}gcc $DEV_FLAGS $CFL -include "$T/arch/mipshost/frog_host_config.h" \
	-static -no-pie -Wl,--gc-sections $TSRC "$T/arch/mipshost/libfrog.a" -lm \
	$WRAP_COMMON -o "$T/mips/frog-tests" 2> "$T/mips/build.log" ||
	{ cat "$T/mips/build.log" >&2; exit 1; }
if grep -v "linking abicalls files with non-abicalls files" "$T/mips/build.log" | grep -q "warning:"; then
	cat "$T/mips/build.log" >&2
	exit 1
fi

rc=0
echo "== native x86-64"
"$T/host/frog-tests" $FILTER > "$T/host/run.log" 2>&1 || rc=1
cat "$T/host/run.log"
echo "== qemu-mipsel -cpu 24Kc"
"$QEMU" -cpu 24Kc "$T/mips/frog-tests" $FILTER > "$T/mips/run.log" 2>&1 || rc=1
cat "$T/mips/run.log"
if [ $rc = 0 ]; then echo "run.sh: PASS (native and qemu-mipsel)"; else echo "run.sh: FAIL"; fi
exit $rc
