#!/bin/sh
# SPDX-License-Identifier: MIT
# test/g8fverify/build.sh OUTDIR SRC.S: builds SRC.S as OUTDIR/<name>.gba
# (same tools and layout as test/roms/build.sh).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); R=$HERE/../roms
D=$1; S=$2; N=$(basename "$S" .S); mkdir -p "$D"
T=$(mktemp -d "$D/.b.XXXXXX"); trap 'rm -rf "$T"' EXIT
clang --target=armv4t-none-eabi -mcpu=arm7tdmi -c "$S" -o "$T/o.o"
ld.lld -T "$R/gba.ld" -o "$T/o.elf" "$T/o.o"
llvm-objcopy -O binary "$T/o.elf" "$T/o.bin"
python3 -I "$R/mkrom.py" "$T/o.bin" "$D/$N.gba"
echo "$D/$N.gba"
