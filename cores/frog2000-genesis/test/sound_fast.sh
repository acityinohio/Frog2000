#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sound_fast.sh [CASES [SEED]]: sound_fast.c beside fm.c, psg.c and sound.c, on random writes and reads
# (sound_fast.c in this folder says how), in as many processes as this computer has processors: first its form in C,
# built for this computer with the compiler's checks for memory and undefined behaviour, then the one with
# sound_mips.S for the console's processor.  CASES is for each process, 1000 if not given: some 20 seconds.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the second part is skipped.
# JOBS=N: so many processes.  PART=host or mips: only that one.  NEWCORE=DIR: another folder (sound_fast_mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-genesis}/sound-fast; mkdir -p "$T"	# common.sh has its own OUT
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-1000} n=${JOBS:-$(nproc)} bad=0
F="-std=gnu11 -Wall -Wextra ${WERROR--Werror} -Wno-unused-function -I$SRC"
rm -f "$T"/log.*
build() {	# NAME MORE COMPILER...: the file twice, as the simple version and as the fast one with the test
	name=$1 more=$2; shift 2
	# shellcheck disable=SC2086
	"$@" $F -DSIMPLE -c "$SRC/test/sound_fast.c" -o "$T/$name.o"
	# shellcheck disable=SC2086
	"$@" $F -o "$T/$name" "$SRC/test/sound_fast.c" "$T/$name.o" $more -lm
}
each() {	# NAME COMMAND...
	name=$1 pids=""; shift
	for i in $(seq "$n"); do
		"$@" "$N" $((SEED * 1000003 + i * 100000)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"
	done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h "WRONG\|error:" "$T/log.$name".* | head -5 || true
	tail -qn 2 "$T/log.$name".* | sed "s/^/$name: /"
}
SEED=${2:-1}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	build host "" ${CC:-gcc} ${CHECK--g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all}
	each "this computer" "$T/host"
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046
		build mips "-DSOUND_ASM $SRC/sound_mips.S" "${X}gcc" $(core_flags O2) $HIGH
		each "the console's processor" setarch -R "$QEMU" -cpu 24Kc "$T/mips"
	else echo "the fast sound side on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
