#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpu_mips.sh [INSTRUCTIONS [SEED]]: the 65816 in assembly beside the one in C, instruction by instruction
# (cpu_mips.c says how), in as many processes as this computer has processors.  INSTRUCTIONS is for each of them,
# 60,000 if not given.  Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu it is skipped.
# JOBS=N: so many processes.  NEWCORE=DIR: another folder than cores/frog2000-snes (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-snes}/cpu-mips; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "$QEMU" ] || { echo "instructions of the 65816 in assembly: skipped, no qemu ($QEMU)"; exit 0; }
python3 "$SRC/cpu_mips.py" "$T/cpu_mips_regs.h" > "$T/cpu_mips.S"
# shellcheck disable=SC2046
"${X}gcc" $(core_flags O2) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -DCPU_ASM -DNO_PICTURE -static -no-pie -I"$T" \
	-o "$T/test" "$SRC/test/cpu_mips.c" "$SRC/cart.c" "$SRC/ppu_ports.c" "$SRC/ppu.c" "$SRC/apu.c" "$SRC/dsp.c" "$SRC/round.c" "$T/cpu_mips.S" -lm
n=${JOBS:-$(nproc)} pids="" bad=0
for i in $(seq "$n"); do
	setarch -R "$QEMU" -cpu 24Kc "$T/test" "${1:-60000}" $((${2:-1} + i - 1)) > "$T/log.$i" 2>&1 & pids="$pids $!"
done
for p in $pids; do wait "$p" || bad=1; done
grep -h WRONG -A 3 "$T"/log.* | head -20 || true
tail -qn 1 "$T"/log.*
exit $bad
