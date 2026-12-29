#!/bin/sh
# SPDX-License-Identifier: MIT
#
# console.sh [OUT]: builds the two test pieces as programs for a console: OUT/snes-step1-65816 and
# OUT/snes-step1-picture (build/snes-step1/console if not given), and the same for qemu-mipsel in OUT/obj.  README.md says how to run them.
# Needs the toolchain (tools/fetch.sh).  Linked as bench/build.sh links its own programs.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../../.." && pwd)
OUT=${1:-$TOP/build/snes-step1/console}
TC=${TC:-$TOP/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
L=$(dirname "$("${X}gcc" -print-libgcc-file-name)")
FLAGS="-O2 -EL -march=mips32 -mtune=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -fomit-frame-pointer \
-fno-strict-aliasing -DCONSOLE -D_GNU_SOURCE"

mkdir -p "$OUT/obj"
python3 "$HERE/gen65816.py" "$OUT/obj/cpu65816.h" > "$OUT/obj/cpu65816.S"
for job in "65816 $HERE/play.c $OUT/obj/cpu65816.S" "picture $HERE/paint.c $HERE/painter_asm.S"; do
	# shellcheck disable=SC2086
	set -- $job
	# shellcheck disable=SC2086
	"${X}gcc" $FLAGS -I"$OUT/obj" -I"$HERE" -c "$2" -o "$OUT/obj/$1.o"
	# shellcheck disable=SC2086
	"${X}gcc" $FLAGS -I"$OUT/obj" -I"$HERE" -c "$3" -o "$OUT/obj/$1-asm.o"
	"${X}gcc" -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text \
		"$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" "$OUT/obj/$1.o" "$OUT/obj/$1-asm.o" -lc \
		"$L/crtendS.o" "$S/crtn.o" -o "$OUT/snes-step1-$1"
	"$TOP/tools/audit.sh" "$OUT/snes-step1-$1"
	# shellcheck disable=SC2086
	# the same objects for qemu-mipsel, which cannot start the program above
	"${X}gcc" $FLAGS -static -no-pie "$OUT/obj/$1.o" "$OUT/obj/$1-asm.o" -o "$OUT/obj/$1"
done
# shellcheck disable=SC2086
"${X}gcc" $FLAGS -Wall -Wextra -c "$HERE/cache.c" -o "$OUT/obj/cache.o"
"${X}gcc" -nostartfiles -static -Wl,-pie -Wl,--no-dynamic-linker -Wl,-z,text \
	"$S/rcrt1.o" "$S/crti.o" "$L/crtbeginS.o" "$OUT/obj/cache.o" -lc "$L/crtendS.o" "$S/crtn.o" -o "$OUT/snes-step1-cache"
"$TOP/tools/audit.sh" "$OUT/snes-step1-cache"
