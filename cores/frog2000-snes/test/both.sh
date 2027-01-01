#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/both.sh [CASES [SEED]]: the fast sound side beside the simple one, on random programs (both.c says how), in as many
# processes as this computer has processors: first built for this computer, with 10 times as many cases, then for the
# console's processor, with sound_mips.S and spc_mips.S.  CASES is for each process there, 600 if not given.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu the second part is skipped.
# JOBS=N: so many processes.  PART=host or mips: only that one.  NEWCORE=DIR: another folder (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-snes}/both; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-600} n=${JOBS:-$(nproc)} bad=0
F="-Wall -Wextra ${WERROR--Werror} -Wno-unused-function -fno-strict-aliasing -I$SRC"
rm -f "$T"/log.*
build() {	# NAME MORE COMPILER...: the file twice, as the simple side and as the other one with the test, and what it needs
	name=$1 more=$2; shift 2
	"$@" $F -DSIMPLE -c "$SRC/test/both.c" -o "$T/$name.o"
	"$@" $F -DFAST_SOUND -o "$T/$name" "$SRC/test/both.c" "$T/$name.o" $more -lm
}
each() {	# NAME CASES COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do "$@" "$much" $((${SEED:-1} * 1000003 + i * 100000)) > "$T/log.$name.$i" 2>&1 & pids="$pids $!"; done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h WRONG "$T/log.$name".* | head -5 || true
	tail -qn 1 "$T/log.$name".* | sed "s/^/$name: /"
}
SEED=${2:-1}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	build host "" ${CC:-gcc} -O2
	each "this computer" $((N * 10)) "$T/host"
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		# shellcheck disable=SC2046
		build mips "-DSOUND_ASM $SRC/sound_mips.S $SRC/spc_mips.S" "${X}gcc" $(core_flags O2) -static -no-pie
		each "the console's processor" "$N" setarch -R "$QEMU" -cpu 24Kc "$T/mips"
	else echo "the fast sound side on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
