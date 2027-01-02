#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter.sh [FOLDER [FILMS [FIRST]]]: test/painter.c, which draws random films with ../painter.c and dot by dot.
# FOLDER: where the sources are, if they are not those of this test (test/mutants.sh).  FILMS: so many, 1000 if it is
# not given.
#
#   1. on this computer, painter.c with its inner loops in C and the compiler's checks for memory and undefined
#      behaviour, half of the films.  Each line of painter.c must have been used in them (gcov)
#   2. with painter_mips.S, in qemu, a fifth of the films.  Each of its instructions must have been used.  Needs the
#      toolchain and qemu (QEMU, else the one of tools/pr-qemu.sh); without them it is skipped, and said so
#
# For test/mutants.sh (it sets LIMIT) only the dots are looked at, in all films, without the compiler's checks; a copy that cannot be
# built counts as a mistake that was not found.  Returns 1 if anything is wrong.
set -eu
H=$(cd "${1:-$(dirname "$0")/..}" && pwd) N=${2:-1000} FIRST=${3:-0} CC=${CC:-gcc}
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
F="-std=gnu11 -Wall -Wextra -Werror -fno-strict-aliasing -DFAST_PICTURE -I$H"
cd "$T"
# shellcheck disable=SC2086
if [ "${LIMIT:-}" ]; then
	F="$F -w"
	$CC $F -O2 -o films "$H/test/painter.c" || exit 0
	./films "$N" "$FIRST"
else
	$CC $F -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all --coverage -o films "$H/test/painter.c"
	./films $((N / 2 + 1)) "$FIRST"
	if [ "$CC" = gcc ] && [ "$N" -ge 1000 ]; then
		gcov ./*.gcda > /dev/null 2>&1
		if grep '#####:' painter.c.gcov; then echo "these lines of painter.c were never used"; exit 1; fi
		echo "each line of painter.c was used"
	fi
fi

QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel} HERE=$FROG2000/cores/frog2000-nes
[ -f "$H/painter_mips.S" ] || exit 0
[ -x "$QEMU" ] && [ -f "$FROG2000/cores/common.sh" ] || { echo "the assembly: skipped, no qemu ($QEMU)"; exit 0; }
export FROG2000
# shellcheck disable=SC1091
. "$FROG2000/cores/common.sh" > /dev/null
[ -x "$(command -v "${X}gcc")" ] || { echo "the assembly: skipped, no toolchain"; exit 0; }
# shellcheck disable=SC2046,SC2086
"${X}gcc" $(core_flags O2) $F -DPAINTER_ASM -static -no-pie -Wl,-Ttext-segment=0x81000000 -o films_mips \
	"$H/test/painter.c" "$H/painter_mips.S" 2> log || { cat log; [ "${LIMIT:-}" ]; exit; }
"${X}nm" -S films_mips > names
from=$(awk '$4 == "paint_groups" { print $1 }' names) last=$(awk '$4 == "paint_sprite" { print $1, $2 }' names)
"$QEMU" -cpu 24Kc -d in_asm -D used -dfilter "0x$from+0x1000" ./films_mips $((N / 5 + 1)) "$FIRST"
[ "$N" -ge 1000 ] && [ -z "${LIMIT:-}" ] || exit 0
# what qemu has translated was used: it goes from one jump to the next
"${X}objdump" -d --no-show-raw-insn films_mips | python3 -I -c '
import re, sys
at = lambda s: int(s, 16)
first, last, size = (at(x) for x in sys.argv[1:])
used = {at(l[2:10]) for l in open("used") if l.startswith("0x")}
lost = [l for l in sys.stdin if (m := re.match("([0-9a-f]{8}):\t(?!nop)", l))
	and first <= at(m[1]) < last + size and at(m[1]) not in used]
sys.stdout.writelines(lost)
print("these instructions were never used" if lost else "each instruction of painter_mips.S was used")
sys.exit(bool(lost))' "$from" $last
