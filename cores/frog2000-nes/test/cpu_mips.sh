#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpu_mips.sh [DIR [CASES [SEED]]]   random instructions by the processor in C and by the one in assembly
#                                         (test/cpu_mips.c says how), with the sources in DIR.  CASES: 400000
#
# The assembly needs the console's toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without them the test is
# skipped.  test/mutants.sh cpu_mips plants mistakes in it.  A long run with another SEED is worth it after changes.
set -eu
DIR=${1:-$(cd "$(dirname "$0")/.." && pwd)}
. "${HERE:-$DIR}/../common.sh" > /dev/null
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "${X}gcc" ] && [ -x "$QEMU" ] || { echo "skipped: no toolchain or no qemu"; exit 0; }
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
F="-O2 -EL -march=mips32 -msoft-float -mno-abicalls -G0"
python3 "$DIR/cpu_mips.py" "$W/cpu_mips_regs.h" > "$W/cpu_mips.S"
# the addresses are as high as on the console, where each has its topmost bit
# shellcheck disable=SC2086
"${X}gcc" $F -std=gnu11 -Wall -Wextra -Werror -static -no-pie -Wl,-Ttext-segment=0x81000000 -I"$W" -o "$W/t" \
	"$DIR/test/cpu_mips.c" "$W/cpu_mips.S" 2>&1 | { grep -v abicalls || true; }
nice "$QEMU" -cpu 24Kc "$W/t" "${2:-400000}" "${3:-1}"
