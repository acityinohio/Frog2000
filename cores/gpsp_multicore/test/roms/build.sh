#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/roms/build.sh [OUTDIR]
#   Builds the Frog2000 GBA gate ROMs from source (no ROM is kept in the
#   repository): every test/roms/*.S, plus the generated drcfuzz-*.S
#   (test/roms/gen_drcfuzz.py), assembled with clang's integrated ARM
#   assembler (armv4t, ARM7TDMI), linked at 0x08000000 with ld.lld
#   (gba.ld), converted with llvm-objcopy and finished by mkrom.py.
#   Output: OUTDIR/<name>.gba (default $OUT/gba/roms).  Prints the paths.
#   Deterministic: the same sources give byte-identical ROMs.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
D=${1:-$OUT/gba/roms}
CLANG=${CLANG:-clang}
LLD=${LLD:-ld.lld}
OBJCOPY=${OBJCOPY:-llvm-objcopy}
mkdir -p "$D"
T=$(mktemp -d "$D/.build.XXXXXX"); trap 'rm -rf "$T"' EXIT
srcs=$(ls "$HERE"/*.S)
if [ -f "$HERE/gen_drcfuzz.py" ]; then
	for v in arm thumb; do
		python3 -I "$HERE/gen_drcfuzz.py" "$v" > "$T/drcfuzz-$v.S"
		srcs="$srcs $T/drcfuzz-$v.S"
	done
fi
for s in $srcs; do
	n=$(basename "$s" .S)
	"$CLANG" --target=armv4t-none-eabi -mcpu=arm7tdmi -c "$s" -o "$T/$n.o"
	"$LLD" -T "$HERE/gba.ld" -o "$T/$n.elf" "$T/$n.o"
	"$OBJCOPY" -O binary "$T/$n.elf" "$T/$n.bin"
	python3 -I "$HERE/mkrom.py" "$T/$n.bin" "$T/$n.gba"
	mv -f "$T/$n.gba" "$D/$n.gba"
	echo "$D/$n.gba"
done
