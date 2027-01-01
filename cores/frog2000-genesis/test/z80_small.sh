#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/z80_small.sh [ROUNDS [SEED [LISTS]]]: the Z80 of the small machines in assembly beside the one in C (z80_small.c
# says how), in as many processes as this computer has processors, each with its own seed.  ROUNDS: so often each
# instruction, and fifty times as many programs; 20 if not given.  LISTS: a folder of SingleStepTests/z80 as z80.py
# converts it, and only these.  Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu it
# is skipped.  JOBS=N: so many processes.  NEWCORE=DIR: another folder than cores/frog2000-genesis (z80_small_mutants.sh).
# OUT=DIR: where it is built.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-genesis}/z80-small; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "$QEMU" ] || { echo "the Z80 of the small machines in assembly: skipped, no qemu ($QEMU)"; exit 0; }
COUNT=1 python3 "$SRC/z80_small.py" "$T/z80_small_regs.h" > "$T/z80_small.S"
# shellcheck disable=SC2046
"${X}gcc" $(core_flags O2) -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function -DZ80_ASM -DCOUNT $HIGH -I"$T" \
	-o "$T/test" "$SRC/test/z80_small.c" "$T/z80_small.S"
n=${JOBS:-$(nproc)} pids="" bad=0
rm -f "$T"/log.*
if [ -n "${3:-}" ]; then
	find "$3" -name '*.bin' | sort > "$T/lists"
	split -n "l/$n" -a 1 --numeric-suffixes=1 "$T/lists" "$T/lists."
fi
for i in $(seq "$n"); do
	# shellcheck disable=SC2046
	nice setarch -R "$QEMU" -cpu 24Kc "$T/test" "${1:-20}" $((${2:-1} + i - 1)) \
		$([ -z "${3:-}" ] || cat "$T/lists.$i") > "$T/log.$i" 2>&1 &
	pids="$pids $!"
done
for p in $pids; do wait "$p" || bad=1; done
grep -h 'WRONG\|NOT REACHED' -A 8 "$T"/log.* | head -${LINES_SHOWN:-40} || true
tail -qn 3 "$T"/log.*
exit $bad
