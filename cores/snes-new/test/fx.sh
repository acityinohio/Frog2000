#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fx.sh [PROGRAMS [FIRST]]: random programs for the Super FX in the simple and in the fast version of chips/fx.c (fx.c
# says how), in as many processes as this computer has processors: first built for this computer with the compiler's
# checks, then for the console's processor, with the loop in assembly.  PROGRAMS is for each process, 300 if not given.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the second part is skipped.
# PETERLEMON=DIR, a clone of github.com/PeterLemon/SNES: its 58 programs for the chip, too, with both versions (fx.py).
# JOBS=N: so many processes.  PART=host or mips: only that one.  NEWCORE=DIR: another folder than cores/snes-new (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/snes-new}/fx; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-300} FIRST=${2:-0} n=${JOBS:-$(nproc)} bad=0
[ "$N" -ge 1 ] && [ "$n" -ge 1 ] || { echo "how many programs, and in how many processes?"; exit 1; }
case ${PART:-host} in host | mips) ;; *) echo "PART is host or mips"; exit 1 ;; esac
F="-Wall -Wextra ${WERROR--Werror} -Wno-unused-function -I$SRC"
rm -f "$T"/log.*
build() {	# NAME HOW-THE-FAST-ONE-IS-MADE ASSEMBLY COMPILER...: both versions, and the test
	name=$1 how=$2 asm=$3; shift 3
	rm -f "$T/$name"
	"$@" $F -Dchip_fx=fx_simple -c "$SRC/chips/fx.c" -o "$T/$name-simple.o" & a=$!
	"$@" $F "$how" -Dchip_fx=fx_fast -c "$SRC/chips/fx.c" -o "$T/$name-fast.o" & b=$!
	wait $a && wait $b || { echo "$name: does not build"; exit 1; }
	"$@" $F -o "$T/$name" "$SRC/test/fx.c" "$T/$name-simple.o" "$T/$name-fast.o" $asm || { echo "$name: does not build"; exit 1; }
}
each() {	# WHERE NAME COMMAND...
	where=$1 name=$2 pids=""; shift 2
	for i in $(seq "$n"); do "$@" "$N" $((FIRST + (i - 1) * 1000000)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"; done
	for p in $pids; do wait "$p" || bad=1; done
	grep -hv "^random programs\|, 0 wrong$" "$T/log.$name".* | head -${LINES_:-40} || true
	echo "$where: random programs for the Super FX, simple and fast: $n x $N, $(tail -qn 1 "$T/log.$name".* | grep -c ' 0 with a difference') of $n without a difference"
}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	build host -DFX_FAST "" ${CC:-gcc} -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined
	each "this computer" host "$T/host"
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046
		build mips -DFX_MIPS "$SRC/chips/fx_mips.S" "${X}gcc" $(core_flags O2) -static -no-pie
		each "the console's processor" mips setarch -R "$QEMU" -cpu 24Kc "$T/mips"
	else echo "the Super FX on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
if [ -n "${PETERLEMON:-}" ]; then
	if python3 -c 'import numpy, PIL' 2> /dev/null; then
		for v in simple fast; do
			[ $v = simple ] && D="" || D=-DFX_FAST
			(cd "$SRC" && ${CC:-gcc} -O2 -w $D '-DCHIPS=CHIP(fx)' -I. -o "$T/run-$v" run.c machine.c cart.c ppu_ports.c ppu.c apu.c dsp.c chips/fx.c -lm)
			echo "the $v version:"; python3 "$HERE/test/fx.py" "$T/run-$v" "$PETERLEMON" || bad=1
		done
	else echo "programs of PeterLemon/SNES for the Super FX: skipped, python3 has no numpy or no PIL"; fi
fi
exit $bad
