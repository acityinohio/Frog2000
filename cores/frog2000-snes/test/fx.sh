#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fx.sh [PROGRAMS [FIRST]]: the Super FX.  fx.c says how.
#
#   on this computer: the simple version of chips/fx.c with the compiler's checks, what is known of it and random programs
#   on the console's processor: random programs in the simple version, and in the fast one, which makes code of the console
#   out of them (chips/fx_mips.h); and once more with little room for that code and short slices (NARROW): there it is
#   full, and made anew, again and again, and there are many more places where a slice begins and ends
#
# In as many processes as this computer has processors.  PROGRAMS is for each process, 300 if not given.
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without them the second part is skipped.
# PETERLEMON=DIR, a clone of github.com/PeterLemon/SNES: its 58 programs for the chip, too, with both versions (fx.py).
# JOBS=N: so many processes.  PART=host, mips or narrow: only that one.  For fx_mutants.sh: NEWCORE=DIR: another folder than
# cores/frog2000-snes; KEPT=DIR: the objects that are there are not built again.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-snes}/fx; mkdir -p "$T"		# common.sh has its own OUT
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
N=${1:-300} FIRST=${2:-0} n=${JOBS:-$(nproc)} bad=0
[ "$N" -ge 1 ] && [ "$n" -ge 1 ] || { echo "how many programs, and in how many processes?"; exit 1; }
case ${PART:-host} in host | mips | narrow) ;; *) echo "PART is host, mips or narrow"; exit 1 ;; esac
F="-Wall -Wextra ${WERROR--Werror} -Wno-unused-function -I$SRC"
rm -f "$T"/log.*
build() {	# NAME HOW-THE-FAST-ONE-IS-MADE ASSEMBLY COMPILER...: both versions, and the test
	name=$1 how=$2 asm=$3 pids=; shift 3
	rm -f "$T/$name"
	part() {	# WHICH FILE FLAGS...
		o=$T/$name-$1.o c=$2; shift 2
		if [ -n "${KEPT:-}" ] && [ -f "$KEPT/${o##*/}" ]; then cp "$KEPT/${o##*/}" "$o"; else "$@" -c "$SRC/$c" -o "$o" & pids="$pids $!"; fi
	}
	# shellcheck disable=SC2086
	part simple chips/fx.c "$@" $F -Dchip_fx=fx_simple
	# shellcheck disable=SC2086
	part fast chips/fx.c "$@" $F $how -Dchip_fx=fx_fast
	# shellcheck disable=SC2086
	part test test/fx.c "$@" $F
	for p in $pids; do wait "$p" || { echo "$name: does not build"; exit 1; }; done
	# shellcheck disable=SC2086
	"$@" $F -o "$T/$name" "$T/$name-test.o" "$T/$name-simple.o" "$T/$name-fast.o" $asm || { echo "$name: does not build"; exit 1; }
}
each() {	# WHERE NAME COMMAND...
	where=$1 name=$2 pids=""; shift 2
	for i in $(seq "$n"); do
		[ "$i$name" = 1narrow ] || [ "$i" != 1 ] || lengths=lengths		# they are the same in each process
		"$@" "$N" $((FIRST + (i - 1) * 1000000)) ${lengths:-} > "$T/log.$name.$i" 2>&1 & pids="$pids $!"; lengths=
	done
	for p in $pids; do wait "$p" || bad=1; done
	grep -hv "^random programs\|, 0 wrong$" "$T/log.$name".* | head -${LINES_:-40} || true
	echo "$where: random programs for the Super FX, simple and fast: $n x $N, $(tail -qn 1 "$T/log.$name".* | grep -c ' 0 with a difference') of $n without a difference"
}
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	build host "" "" ${CC:-gcc} -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined
	each "this computer" host "$T/host"
fi
MADE="-DFX_MIPS -include $SRC/test/fx_made.h"
for part in mips narrow; do
	[ "${PART:-$part}" = $part ] || continue
	[ -x "$QEMU" ] && command -v "${X}gcc" > /dev/null || { echo "the Super FX on the console's processor: skipped, no qemu ($QEMU) or no toolchain"; break; }
	[ $part = mips ] && short="" || { short="-DFX_SLICE=700"; MADE="$MADE -DFX_NARROW"; }
	# shellcheck disable=SC2046,SC2086
	build $part "$MADE" "$SRC/chips/fx_mips.S" "${X}gcc" $(core_flags O2) $short -static -no-pie
	each "the console's processor, $part" $part setarch -R "$QEMU" -cpu 24Kc "$T/$part"
done
if [ -n "${PETERLEMON:-}" ]; then
	if python3 -c 'import numpy, PIL' 2> /dev/null; then
		ALL="run.c machine.c cart.c ppu_ports.c ppu.c apu.c dsp.c chips/fx.c"
		(cd "$SRC" && ${CC:-gcc} -O2 -w '-DCHIPS=CHIP(fx)' -I. -o "$T/run-simple" $ALL -lm)
		echo "the simple version:"; python3 "$HERE/test/fx.py" "$T/run-simple" "$PETERLEMON" || bad=1
		if [ -x "$QEMU" ]; then
			(cd "$SRC" && "${X}gcc" $(core_flags O2) -w '-DCHIPS=CHIP(fx)' -DFX_MIPS -I. -static -no-pie -o "$T/run-mips" $ALL chips/fx_mips.S -lm)
			printf '#!/bin/sh\nexec "%s" -cpu 24Kc "%s" "$@"\n' "$QEMU" "$T/run-mips" > "$T/run-fast"; chmod +x "$T/run-fast"
			echo "the fast version:"; python3 "$HERE/test/fx.py" "$T/run-fast" "$PETERLEMON" || bad=1
		fi
	else echo "programs of PeterLemon/SNES for the Super FX: skipped, python3 has no numpy or no PIL"; fi
fi
exit $bad
