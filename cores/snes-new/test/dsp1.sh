#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/dsp1.sh [COUNT [SEED]]: the DSP-1, chips/dsp1.c.
#
#   by itself, on this computer: ports, places, times, states, and the sums of its answers (dsp1.c)
#   COUNT random questions (40000 if not given) asked again by a program for the 65816 (dsp1.py): in the present core, which is
#   run and not read; and in the new core, as build.sh makes it for the console's processor, and the simple one here
#
# Without qemu ($QEMU, else tools/fetch.sh's) or without the archives in build/out/cores, those parts are skipped, and said so.
# LONG=1: the questions behind the sums, some 300000, too, in the present core.
# MUTANTS=1: small mistakes in a copy of chips/dsp1.c instead; dsp1.c must find each of them.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd)
T=${OUT:-$TOP/build/snes-new}/dsp1; mkdir -p "$T"		# common.sh has its own OUT
CC=${CC:-gcc}; REST="$HERE/machine.c $HERE/cart.c $HERE/ppu_ports.c $HERE/ppu.c $HERE/apu.c $HERE/dsp.c"
if [ -n "${MUTANTS:-}" ]; then
	D=$(mktemp -d); trap 'rm -rf "$D"' EXIT; n=0; all=0
	mkdir -p "$D/o"
	for f in $REST; do $CC -O1 -w -c "$f" -o "$D/o/$(basename "$f" .c).o" & done; $CC -O1 -w -I"$HERE/test" -c "$HERE/test/dsp1.c" -o "$D/o/test.o" & wait
	one() {		# NAME SED-COMMAND
		mkdir -p "$D/$1/chips"; cp "$HERE"/*.h "$D/$1"
		sed "$2" "$HERE/chips/dsp1.c" > "$D/$1/chips/dsp1.c"
		if cmp -s "$HERE/chips/dsp1.c" "$D/$1/chips/dsp1.c"; then echo "$1: the mistake was not made"; return 1; fi
		$CC -O1 -w -o "$D/$1/t" "$D/$1/chips/dsp1.c" "$D"/o/*.o -lm || { echo "$1: does not build"; return 1; }
		if timeout 60 "$D/$1/t" > "$D/$1/log" 2>&1; then echo "$1: NOT FOUND"; return 1; fi
		echo "$1: found ($(grep -m 1 WRONG "$D/$1/log" | cut -c3-90))"
	}
	try() { { one "$@" || touch "$D/bad"; } & all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$(nproc)" ]; then wait; n=0; fi; }
	try sine-is-rounded 's/\* 32768 + 1e-6);$/* 32768 + .5);/'
	try roots-are-rounded 's/root\[low\[i\]\]--;/;/'
	try one-step-of-newton 's/nearer(nearer(\(.*\), c), c)/nearer(\1, c)/'
	try length-like-the-dsp-1b 's/e == 4 ? (t >> 16) \* 16 : h >> 16/h >> 16/'
	try no-limit-of-16-bits 's/v > 32767 ? 32767 : v;$/v;/'
	try the-angle-is-not-held 's/14516, 14519,/14517, 14519,/'
	try horizon-without-the-cube 's/25736 + mul(t, mul(t, 5292))/25736/'
	try road-with-the-other-cosine 's/ground(v, 7, w->cos_low2/ground(v, 7, w->cos_low/'
	try target-like-the-present-core 's/w->cy + mul(h, w->sin_a)/w->cy - mul(h, w->sin_a)/'
	try project-shift-by-one 's/ - (by == 1 \&\& p\[i\] > 0)//'
	try project-shift-by-twelve 's/by == 12 ?/by == 99 ?/'
	try third-matrix-is-the-second 's/D->m\[c >> 4 == 3 ? 0 : c >> 4\]/D->m[c >> 4 == 3 ? 0 : c >> 4 \& 1]/'
	try turned-the-other-way 's/mul(b, c) - mul(a, s)/mul(b, c) + mul(a, s)/'
	try always-ready 's/^\tD->busy = 1;/\t;/'
	try half-as-fast 's/723u/1446u/'
	try no-80-at-the-end 's/D->dr = 0x80;/;/'
	try waits-a-little-too-long 's/left < clocks ? left : clocks/left < clocks ? left + 1 : clocks/'
	try waits-for-what-is-over 's/ || these->is != now)/)/'
	try time-of-the-whole-at-the-end 's/takes(KIND(c).wait\[D->at\]);/takes(D->at + 1 < in ? 0 : 433);/'
	try no-time-after-the-command 's/takes(AFTER_COMMAND);/;/'
	try no-time-after-an-answer 's/takes(KIND(c).wait\[in + D->at\]);/;/'
	try lines-end-at-once 's/takes(AFTER_LINES);/;/'
	try high-byte-first 's/D->half \* 8u/8u - D->half * 8u/'
	try lines-never-end 's/ || written) {/) {/'
	try next-line-is-the-same 's/D->in\[0\]++;/;/'
	try commands-above-3f 's/D->dr \& 0xc0/D->dr \& 0x80/'
	try status-without-its-halves 's/ | D->half << 4//'
	try chip-over-the-battery-memory 's/cart.sram_size ? 0x20 : 0x30) \&\& o >= 0x6000/0x30) \&\& o >= 0x6000/'
	try two-megabytes-like-one 's/cart.size > 0x100000/0/'
	try takes-every-dsp 's/strstr(cart.title, "3000")/0/'
	try reset-forgets 's/(void)reset;/memset(D, 0, sizeof(*D));/'
	try any-state 's/d->at < KIND(d->command).in/1/'
	try the-clock-goes-round 's/(int32_t)(until - D->ready) >= 0/0/'
	wait
	if [ -e "$D/bad" ]; then echo "$all mistakes, not all found"; exit 1; fi
	echo "$all mistakes, all found"; exit 0
fi
. "$TOP/cores/common.sh"
OLD=$TOP/build/out/cores; bad=0
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}; RUN="setarch -R $QEMU -cpu 24Kc"
F="-O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined"
rm -f "$T"/ask-* "$T/test"
# shellcheck disable=SC2086
$CC $F -o "$T/test" "$HERE/test/dsp1.c" "$HERE/chips/dsp1.c" $REST -lm &
if [ -f "$LRINC/libretro.h" ]; then
	# shellcheck disable=SC2086
	$CC -O2 -w -I"$HERE" -I"$LRINC" -o "$T/ask-simple" "$HERE/test/dsp1_ask.c" "$HERE/libretro.c" "$HERE/chips/dsp1.c" $REST -lm &
	if [ -x "$QEMU" ] && [ -f "$OLD/lrc.a" ]; then
		"${X}gcc" -O2 -w -I"$LRINC" -c "$HERE/test/dsp1_ask.c" -o "$T/ask.o"
		for c in snes9x2005 snes-new; do
			[ ! -f "$OLD/$c.a" ] || "${X}g++" -static -no-pie -Wl,--gc-sections -o "$T/ask-$c" "$T/ask.o" "$OLD/$c.a" "$OLD/lrc.a" -lm > "$T/link-$c.log" 2>&1 &
		done
	fi
fi
wait
[ -x "$T/test" ] || { echo "does not build"; exit 1; }
"$T/test" || bad=1
"$T/test" ask "${2:-1}" "${1:-40000}" > "$T/questions"
"$T/test" sums > "$T/sums" 2> "$T/sums.txt"
ask() {		# NAME PROGRAM RUNNER...
	name=$1; p=$2; shift 2
	if [ ! -x "$p" ]; then echo "$name: skipped, needs qemu, libretro.h and the archives in build/out/cores"; return 0; fi
	for f in questions ${SUMS:-}; do
		echo "$name: $(python3 "$HERE/test/dsp1.py" ${PRESENT:+--present} "$* $p" "$T/$f")" > "$T/log"; cat "$T/log"
		grep -q ", 0 answers not the same" "$T/log" || bad=1
	done
}
ask "the simple core on this computer" "$T/ask-simple"
ask "the new core on the console's processor" "$T/ask-snes-new" $RUN
PRESENT=1 SUMS=${LONG:+sums} ask "the present core" "$T/ask-snes9x2005" $RUN
exit $bad
