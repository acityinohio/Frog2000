#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter.sh [STORIES [FIRST]]: painter.c beside picture.c, on random machines that change (painter.c in this
# folder says how), in as many processes as this computer has processors: first the loops in C, built for this computer
# with the compiler's checks for memory and undefined behaviour; then the same with a count for each line of painter.c,
# all of them must have run (and with few TURNS, so that they begin anew); then the one with painter_mips.S for the
# console's processor.  STORIES is for each process, 1000 if not given (200 in qemu): some 40 seconds.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the last part is skipped.
# JOBS=N: so many processes.  PART=host, lines or mips: only that one.  NEWCORE=DIR: another folder
# (painter_mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-genesis}/painter; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-1000} FIRST=${2:-1} n=${JOBS:-$(nproc)} bad=0
F="-std=gnu11 -Wall -Wextra ${WERROR--Werror} -DFAST_PICTURE -I$SRC"
rm -f "$T"/log.*
each() {	# NAME STORIES COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do
		"$@" "$much" $((FIRST + (i - 1) * much)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"
	done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h "^story\|rror:" "$T/log.$name".* | head -5 || true
	tail -qn 1 "$T/log.$name".* | sed "s/^/$name: /"
}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	${CC:-gcc} $F ${CHECK--g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all} -o "$T/host" \
		"$SRC/test/painter.c" "$SRC/painter.c"
	each "this computer" "$N" "$T/host"
fi
if [ "${PART:-lines}" = lines ]; then
	# two files with the same name: the counts of the second would go where those of the first are
	(cd "$T"; rm -f tested.*
	# shellcheck disable=SC2086
	${CC:-gcc} $F -O1 -c -o test.o "$SRC/test/painter.c"
	# shellcheck disable=SC2086
	${CC:-gcc} $F -O0 -DTURNS=1000 --coverage -c -o tested.o "$SRC/painter.c"
	${CC:-gcc} --coverage -o lines test.o tested.o)
	(cd "$T"; ./lines 2000 "$FIRST" > log.lines) || { cat "$T/log.lines"; bad=1; }
	(cd "$T"; ${GCOV:-gcov} tested.o > /dev/null)
	if grep '#####' "$T/painter.c.gcov"; then echo "these lines of painter.c never ran"; bad=1
	else echo "each line of painter.c ran"; fi
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046,SC2086
		"${X}gcc" $(core_flags O2) $F -DPAINTER_ASM $HIGH -o "$T/mips" "$SRC/test/painter.c" \
			"$SRC/painter.c" "$SRC/painter_mips.S"
		each "the console's processor" $(((N + 4) / 5)) setarch -R "$QEMU" -cpu 24Kc "$T/mips"
	else echo "the painter on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
