#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cx4.sh [CASES [SEED]]: the Cx4.  cx4.c says how.
#
#   on this computer: what the descriptions say, and 10 times CASES random programs beside the small interpreter
#   on the console's processor: the same, and CASES random programs in the translated and in the simple version, by as
#   many processes as this computer has processors
#   and a small program of our own (cx4.py), 200 pictures: the fast core on the console's processor gives every picture,
#   the sound, the memories and a state like the simple one on this computer
#
# CASES is for each process, 1000 if not given.  The last two parts need the toolchain and qemu ($QEMU, else the one of
# tools/pr-qemu.sh); without them they are skipped, and said so.  If tools/qemu-hc15xx is built, both are done once more on
# its model of the console's processor, and its plugin looks whether code runs that the cache does not know yet, or has an
# instruction that the console lacks.  With the two games: test/gate.sh and test/games.py.
# JOBS=N: so many processes.  PART=host, mips or program: only that one.  NEWCORE=DIR: another folder than cores/frog2000-snes
# (cx4_mutants.sh).  CFLAGS: instead of the checks of the compiler.
set -eu
case ${PART:-host} in host|mips|program) ;; *) echo "PART is host, mips or program"; exit 1 ;; esac
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
R=${OUT:-$TOP/build/frog2000-snes}/cx4; mkdir -p "$R"		# common.sh has its own OUT
N=${1:-1000} SEED=${2:-1} n=${JOBS:-$(nproc)} bad=0
F="-Wall -Wextra ${WERROR--Werror} -Wno-unused-function -Wno-missing-field-initializers -I$SRC"
SMALL="-DSMALL=\"$TOP/cores/snes9x2005/test/cx4/hg51b.h\""
if [ "${PART:-host}" = host ]; then
	# shellcheck disable=SC2086
	${CC:-gcc} ${CFLAGS:--O1 -g -fsanitize=address,undefined} $F "$SMALL" -o "$R/host" "$SRC/test/cx4.c" -lm
	"$R/host" "$N" "$SEED" || bad=1
fi
[ "${PART:-mips}" != host ] || exit $bad
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
if [ ! -x "$QEMU" ] || ! command -v "${X}gcc" > /dev/null; then
	echo "the Cx4 on the console's processor: skipped, no qemu ($QEMU) or no toolchain"; exit $bad
fi
HC=$OUT/qemu-hc15xx/inst
as_console() {						# LOG COMMAND...: on the model of the console's processor, see above
	l=$1; shift; rm -f "$l"
	timeout 300 setarch -R "$HC/bin/qemu-mipsel" -cpu hc15xx -plugin "$HC/lib/libicoh.so" -d plugin -D "$l" "$@" || return 1
	grep -q "^icoh flushes=[1-9].* violations=0 .*forbidden_flushed=0$" "$l" || { echo "WRONG: code that the console could not run" >&2; head -5 "$l" >&2; return 1; }
}
[ -f "$HC/lib/libicoh.so" ] || { HC=; echo "the model of the console's own processor: skipped, tools/qemu-hc15xx is not built"; }
if [ "${PART:-mips}" = mips ]; then
	# shellcheck disable=SC2046,SC2086
	"${X}gcc" $(core_flags O2) $F -DSIMPLE -c "$SRC/test/cx4.c" -o "$R/simple.o"
	# shellcheck disable=SC2046,SC2086
	"${X}gcc" $(core_flags O2) $F "$SMALL" -DCPU_ASM -static -no-pie -o "$R/mips" "$SRC/test/cx4.c" "$R/simple.o" -lm
	pids=""; rm -f "$R"/log.*
	for i in $(seq "$n"); do
		setarch -R "$QEMU" -cpu 24Kc "$R/mips" "$N" $((SEED * 1000003 + i * 100000)) > "$R/log.$i" 2>&1 & pids="$pids $!"
	done
	for p in $pids; do wait "$p" || bad=1; done
	grep -h -A 12 WRONG "$R"/log.* | head -40 || true
	good=$(cat "$R"/log.* 2> /dev/null | grep -c "^Cx4: all right" || true)
	[ "$n" -gt 0 ] && [ "$good" = "$n" ] || bad=1		# one that stops says nothing
	if [ -n "$HC" ]; then as_console "$R/icoh" "$R/mips" $((N / 10 + 1)) "$SEED" > "$R/log.hc" 2>&1 || { bad=1; tail -7 "$R/log.hc"; }; fi
	echo "on the console's processor, $good of $n times: $(tail -qn 2 "$R"/log.1 2> /dev/null | tr '\n' ' ')"
fi
if [ "${PART:-program}" = program ]; then
	[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/frog2000-snes/build.sh gets it"; exit 1; }
	python3 "$HERE/test/cx4.py" "$R/cx4.sfc"
	I="-I. -I$R -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
	RUN="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c libretro.c machine.c cart.c ppu_ports.c chips/cx4.c"
	rm -f "$R/simple" "$R/fast"
	python3 "$SRC/cpu_mips.py" "$R/cpu_mips_regs.h" > "$R/cpu_mips.S"
	# shellcheck disable=SC2086
	(cd "$SRC" && gcc -O2 -w '-DPR_CORE="snes"' $I $W -o "$R/simple" $RUN ppu.c apu.c dsp.c -lm) &
	# shellcheck disable=SC2046,SC2086
	(cd "$SRC" && "${X}gcc" $(core_flags O2) -w '-DPR_CORE="snes"' -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM -static -no-pie \
		$I $W -o "$R/fast" $RUN round.c painter.c sound.c painter_mips.S sound_mips.S spc_mips.S "$R/cpu_mips.S" -lm)
	wait
	"$R/simple" "$R/cx4.sfc" --frames=200 --save=199 > "$R/of.simple" 2>&1 || true
	timeout 100 setarch -R "$QEMU" -cpu 24Kc "$R/fast" "$R/cx4.sfc" --frames=200 --save=199 > "$R/of.fast" 2>&1 || true
	if [ "$(wc -c < "$R/of.simple")" -lt 1000000 ]; then echo "WRONG: the simple core does not run the program"; bad=1
	elif cmp "$R/of.simple" "$R/of.fast"; then echo "a program with 200 pictures: the same on the console's processor"
	else echo "WRONG: a program with 200 pictures is not the same"; bad=1; fi
	if [ -n "$HC" ]; then
		as_console "$R/icoh" "$R/fast" "$R/cx4.sfc" --frames=200 --save=199 > "$R/of.fast" 2> "$R/log.hc" || { bad=1; tail -7 "$R/log.hc"; }
		cmp "$R/of.simple" "$R/of.fast" || { echo "WRONG: and not on the model of it"; bad=1; }
	fi
	rm -f "$R/of.simple" "$R/of.fast"
fi
exit $bad
