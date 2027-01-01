#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter.sh [PICTURES [SEED]]: the fast painter beside the simple one, on random pictures (painter.c says how) and
# on twice as many that change as those of a game do (pictures.c), in as many processes as this computer has processors:
# first built for this computer, with 20 times as many, then for the console's processor with the inner loops in assembly.
# PICTURES is for each process there, 60 if not given.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the second part is skipped.
# JOBS=N: so many processes.  PART=host or mips: only that one.  FIRST=1: stop after the first difference.  NEWCORE=DIR: another
# folder (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-snes}/painter; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-60} n=${JOBS:-$(nproc)} bad=0
F="-Wall -Wextra ${WERROR--Werror} -Wno-unused-function -fno-strict-aliasing -DPAINTER -I$SRC"
S="$SRC/test/painter.c $SRC/painter.c $SRC/ppu_ports.c"
S2="$SRC/test/pictures.c $SRC/painter.c $SRC/ppu_ports.c"
rm -f "$T"/log.*
each() {	# NAME PICTURES COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do "$@" "$much" $((${SEED:-1} + i - 1)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"; done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h WRONG "$T/log.$name".* | head -5 || true
	tail -qn 1 "$T/log.$name".* | sed "s/^/$name: /"
}
SEED=${2:-1}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	${CC:-gcc} -O2 $F -o "$T/host" $S
	# shellcheck disable=SC2086
	${CC:-gcc} -O2 $F -o "$T/host2" $S2
	each "this computer" $((N * 20)) "$T/host"
	each "this computer, as games do it" $((N * 40)) "$T/host2"
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046,SC2086
		"${X}gcc" $(core_flags O2) $F -DPAINTER_ASM -static -no-pie -o "$T/mips" $S "$SRC/painter_mips.S"
		# shellcheck disable=SC2046,SC2086
		"${X}gcc" $(core_flags O2) $F -DPAINTER_ASM -static -no-pie -o "$T/mips2" $S2 "$SRC/painter_mips.S"
		each "the console's processor" "$N" setarch -R "$QEMU" -cpu 24Kc "$T/mips"
		each "the console's processor, as games do it" $((N * 2)) setarch -R "$QEMU" -cpu 24Kc "$T/mips2"
	else echo "the fast painter on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
