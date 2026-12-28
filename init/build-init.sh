#!/bin/sh
# SPDX-License-Identifier: MIT
#
# init/build-init.sh [OUTPUT] [EXTRA_CFLAGS...]
#
# Builds frog2000-init (PID 1, docs/design.md §3.2) as a static-PIE uClibc-ng
# binary with the frogbench device link recipe, strips it and runs
# tools/audit.sh on it.  Default output:
# $OUT/os/bin/frog2000-init.  Extra arguments are passed to the compiler
# (the mutation test uses this only with a different SRC=).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
REPO=$FROG2000
OUT=${OUT:-$FROG2000/build/out}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=${X:-$TC/bin/mipsel-unknown-linux-uclibc-}
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
L=$TC/lib/gcc/mipsel-unknown-linux-uclibc/16.2.0
SRC=${SRC:-$HERE/frog2000-init.c}
DST=${1:-$OUT/os/bin/frog2000-init}
[ $# -gt 0 ] && shift
mkdir -p "$(dirname "$DST")"
TMP=$DST.tmp.$$
trap 'rm -f "$TMP" "$TMP.o"' EXIT
CFLAGS="-Os -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -ffunction-sections -fdata-sections"
LDFLAGS="-nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text -Wl,--gc-sections"
# shellcheck disable=SC2086
"${X}gcc" $CFLAGS -I"$HERE" "$@" -c "$SRC" -o "$TMP.o"
# shellcheck disable=SC2086
"${X}gcc" $LDFLAGS -o "$TMP" "$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" \
	"$TMP.o" -lc "$L/crtendS.o" "$S/crtn.o"
"${X}strip" --strip-all "$TMP"
"$FROG2000/tools/audit.sh" "$TMP" >/dev/null || { "$FROG2000/tools/audit.sh" "$TMP"; exit 1; }
mv -f "$TMP" "$DST"
echo "frog2000-init: $DST ($(wc -c <"$DST") bytes, audit ok)"
