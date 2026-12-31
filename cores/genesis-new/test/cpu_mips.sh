#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpu_mips.sh build OUT [DIR]     builds test/cpu_mips.c with the core in DIR (this one) as the program OUT, for the console's processor
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
build() {	# OUT DIR
	out=$1 dir=$2
	d=$(mktemp -d); trap 'rm -rf "$d"' EXIT
	F="-O2 -EL -march=mips32 -msoft-float -G0 -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -I$dir -I$d"
	python3 "$dir/cpu_mips.py" "$d/cpu_mips_regs.h" > "$d/cpu_mips.S" 2> /dev/null
	# shellcheck disable=SC2086
	"${X}gcc" $F -c "$d/cpu_mips.S" -o "$d/asm.o"
	mkdir "$d/simple" "$d/fast"
	for f in cart fm pads picture picture4 psg sms sound vdp vdp4; do
		# shellcheck disable=SC2086
		"${X}gcc" $F -c "$dir/$f.c" -o "$d/fast/$f.o"
	done
	cp "$d"/fast/*.o "$d/simple"
	# shellcheck disable=SC2086
	"${X}gcc" $F -DSIMPLE -c "$dir/test/cpu_mips.c" -o "$d/simple/machine.o"
	# shellcheck disable=SC2086
	"${X}gcc" $F -DCPU_ASM -c "$dir/test/cpu_mips.c" -o "$d/fast/machine.o"
	"${X}ld" -r -o "$d/simple.o" "$d"/simple/*.o
	"${X}nm" --defined-only -g "$d/simple.o" | sed 's/.* //; s/.*/& s_&/' > "$d/names"
	printf 'md_rgb s_md_rgb\n' >> "$d/names"
	"${X}objcopy" --redefine-syms="$d/names" "$d/simple.o"
	"${X}gcc" -static -o "$out" "$d"/fast/*.o "$d/asm.o" "$d/simple.o" -Wl,--defsym=s_md_rgb=md_rgb -lm
}
case ${1:-} in
build) build "$2" "${3:-$HERE}" ;;
*) echo "see the head of this file"; exit 2 ;;
esac
