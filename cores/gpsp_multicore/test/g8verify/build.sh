#!/bin/sh
# SPDX-License-Identifier: MIT
# test/g8verify/build.sh OUTDIR NAME [CPPFLAGS...]: builds smcfill.S as
# OUTDIR/NAME.gba (same tools and layout as test/roms/build.sh).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); R=$HERE/../roms
D=$1; N=$2; shift 2; mkdir -p "$D"
T=$(mktemp -d "$D/.b.XXXXXX"); trap 'rm -rf "$T"' EXIT
clang --target=armv4t-none-eabi -mcpu=arm7tdmi "$@" -c "$HERE/smcfill.S" -o "$T/o.o"
ld.lld -T "$R/gba.ld" -o "$T/o.elf" "$T/o.o"
llvm-objcopy -O binary "$T/o.elf" "$T/o.bin"
python3 -I "$R/mkrom.py" "$T/o.bin" "$D/$N.gba"
echo "$D/$N.gba"
