#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter4.sh [ROUNDS [FIRST]]: vdp4.c with painter4.c beside the same vdp4.c with picture4.c (painter4.c in this
# folder says how), in as many processes as this computer has processors: first the loops in C, built for this computer
# with the compiler's checks for memory and undefined behaviour; then the same with a count for each line of painter4.c,
# all of them must have run; then the one with painter4_mips.S for the console's processor.  ROUNDS is for each process,
# 400 if not given (80 in qemu): some 40 seconds.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the last part is skipped.
# JOBS=N: so many processes.  PART=host, lines or mips: only that one.  NEWCORE=DIR: another folder
# (painter4_mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-genesis}/painter4; mkdir -p "$T"
N=${1:-400} FIRST=${2:-1} n=${JOBS:-$(nproc)} bad=0
F="-std=gnu11 -Wall -Wextra ${WERROR--Werror} -I$SRC"
turns=-DTURNS=64						# its counter begins anew every few pictures
names=""
for i in md md_picture md_width md_lines md_blind vdp4_power vdp4_to vdp4_read vdp4_write vdp4_interrupt vdp4_latch \
	vdp4_loaded vdp4_stop vdp4_quiet vdp4_draws picture4_line; do names="$names -D$i=plain_$i"; done
rm -f "$T"/log.*
build() {	# NAME COMPILER-AND-FLAGS...: what all three are made of, but for painter4
	o=$T/$1; shift
	"$@" $F $names -c -o "$o.plain_vdp4.o" "$SRC/vdp4.c"
	"$@" $F $names -c -o "$o.plain_picture4.o" "$SRC/picture4.c"
	"$@" $F -DFAST_PICTURE -c -o "$o.vdp4.o" "$SRC/vdp4.c"
	"$@" $F -DFAST_PICTURE -c -o "$o.test.o" "$SRC/test/painter4.c"
}
each() {	# NAME ROUNDS COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do
		"$@" "$much" $((FIRST + (i - 1) * much)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"
	done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h "^round\|rror:" "$T/log.$name".* | head -5 || true
	tail -qn 1 "$T/log.$name".* | sed "s/^/$name: /"
}
if [ "${PART:-host}" = host ]; then
	check=${CHECK--g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all}
	# shellcheck disable=SC2086
	{ build host ${CC:-gcc} $check
	${CC:-gcc} $check $F $turns -DFAST_PICTURE -o "$T/host" "$T"/host.*.o "$SRC/painter4.c"; }
	each "this computer" "$N" "$T/host"
fi
if [ "${PART:-lines}" = lines ]; then
	# shellcheck disable=SC2086
	(cd "$T"; rm -f tested.*; build lines ${CC:-gcc} -O1
	${CC:-gcc} $F $turns -DFAST_PICTURE -O0 --coverage -c -o tested.o "$SRC/painter4.c"
	${CC:-gcc} --coverage -o lines lines.*.o tested.o)
	(cd "$T"; ./lines 300 "$FIRST" > log.lines) || { cat "$T/log.lines"; bad=1; }
	(cd "$T"; ${GCOV:-gcov} tested.o > /dev/null)
	if grep '#####' "$T/painter4.c.gcov"; then echo "these lines of painter4.c never ran"; bad=1
	else echo "each line of painter4.c ran"; fi
fi
if [ "${PART:-mips}" = mips ]; then
	. "$HERE/../common.sh"
	HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
	QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046,SC2086
		{ build mips "${X}gcc" $(core_flags O2)
		"${X}gcc" $(core_flags O2) $F $turns -DFAST_PICTURE -DPAINTER_ASM $HIGH -o "$T/mips" "$T"/mips.*.o \
			"$SRC/painter4.c" "$SRC/painter4_mips.S"; }
		each "the console's processor" $(((N + 4) / 5)) setarch -R "$QEMU" -cpu 24Kc "$T/mips"
	else echo "the painter of the small machines on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
