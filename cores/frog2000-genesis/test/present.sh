#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/present.sh [PART ...]: this core beside the present one, part by part: sound, vdp, picture, machine, cart, sms;
# all of them if none is given.  The present core is only run, as a black box, and is no judge: each script says which
# differences are known and which fact speaks for this core.  Some minutes.  Returns 1 if there is a difference that
# nobody explained.
#
#   WORK=DIR      where the programs lie that are built here; build/genesis-new if it is not given
#   PRESENT=FILE  tools/pr-run.c with the present core.  If it is not given: $WORK/present, which is built from
#                 build/out/cores/picodrive.a if it is not there yet (cores/build.sh picodrive makes that)
#
# It takes what present.py needs, for sound python3-scipy, for machine and sms z80asm.  Whole games are compared with
# test/present_games.py, which wants a folder with scenes and the games.
set -eu
TESTS=$(cd "$(dirname "$0")" && pwd)
HERE=$(dirname "$TESTS"); TOP=$(cd "$HERE/../.." && pwd)
WORK=${WORK:-$TOP/build/genesis-new}; mkdir -p "$WORK"
if [ -z "${PRESENT:-}" ]; then
	PRESENT=$WORK/present
	[ -x "$PRESENT" ] || (			# in a shell of its own: common.sh has another WORK
		. "$HERE/../common.sh"
		T=$PRESENT.new; mkdir -p "$T"
		[ -f "$OUT/cores/picodrive.a" ] || { echo "$OUT/cores/picodrive.a is not there: cores/build.sh picodrive"; exit 2; }
		[ -f "$OUT/cores/lrc.a" ] || build_lrc
		for f in tools/pr-run lib/src/frog_coreopts; do
			"${X}gcc" -O2 -w -DPR_CORE='"picodrive"' -I"$LRINC" -I"$TOP/lib/include" -c "$TOP/$f.c" -o "$T/$(basename $f).o"
		done
		"${X}g++" -static -no-pie -Wl,--gc-sections,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime \
			-o "$T/run" "$T/pr-run.o" "$T/frog_coreopts.o" "$OUT/cores/picodrive.a" "$OUT/cores/lrc.a" -lm
		mv "$T/run" "$PRESENT"; rm -r "$T"
	) || exit 2
fi
export WORK PRESENT
[ -x "$PRESENT" ] || { echo "PRESENT=$PRESENT is not there"; exit 2; }
bad=0
[ $# -gt 0 ] || set -- sound vdp picture machine cart sms
for part; do
	[ -f "$TESTS/present_$part.py" ] || { echo "$part: no such part"; exit 2; }
	if python3 "$TESTS/present_$part.py" > "$WORK/present_$part.log" 2>&1; then echo "$part: $(tail -n 1 "$WORK/present_$part.log")"
	else echo "$part: WRONG, see $WORK/present_$part.log"; tail -n 20 "$WORK/present_$part.log"; bad=1; fi
done
exit "$bad"
