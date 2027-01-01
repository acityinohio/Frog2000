#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/dsp1.sh [COUNT [SEED]]: the DSP-1, chips/dsp1.c.
#
#   by itself, on this computer: ports, places, times, states, and the sums of its answers (dsp1.c)
#   COUNT random questions (40000 if not given) asked again by a program for the 65816 (dsp1.py): in the simple core here, in
#   the fast one as build.sh makes it for the console's processor, and in snes9x2005, the core before this one, which is run
#   and not read
#
# The last two need qemu ($QEMU, else the one of tools/pr-qemu.sh), and lrc.a and the core in build/out/cores
# ($FROG2000_OUT/cores): snes.a, and snes9x2005.a, which only "sh cores/snes9x2005/build.sh" makes.  What is not there is
# skipped, and said so.  LONG=1: the questions behind the sums, some 220000, too, in snes9x2005.
# MUTANTS=1 test/dsp1.sh [WORD]: small mistakes in a copy of chips/dsp1.c instead, those with WORD in their name; dsp1.c must find
# each of them.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd)
T=${OUT:-$TOP/build/frog2000-snes}/dsp1; mkdir -p "$T"		# common.sh has its own OUT
CC=${CC:-gcc}; REST="$HERE/machine.c $HERE/cart.c $HERE/ppu_ports.c $HERE/ppu.c $HERE/apu.c $HERE/dsp.c"
if [ -n "${MUTANTS:-}" ]; then
	D=$(mktemp -d); trap 'rm -rf "$D"' EXIT; n=0; all=0; ONLY=${1:-}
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
	try() { case $1 in *"$ONLY"*) ;; *) return 0 ;; esac; { one "$@" || touch "$D/bad"; } & all=$((all + 1)); n=$((n + 1)); if [ $n -ge "${JOBS:-$(nproc)}" ]; then wait; n=0; fi; }
	$CC -O1 -w -o "$D/right" "$HERE/chips/dsp1.c" "$D"/o/*.o -lm && "$D/right" > "$D/log" || { echo "DSP-1: wrong without any mistake"; cat "$D/log"; exit 1; }
	try dsp1-sine-is-rounded 's/\* 32768 + 1e-6);$/* 32768 + .5);/'
	try dsp1-roots-are-rounded 's/root\[low\[i\]\]--;/;/'
	try dsp1-one-step-of-newton 's/nearer(nearer(\(.*\), c), c)/nearer(\1, c)/'
	try dsp1-length-like-the-dsp-1b 's/e == 4 ? (t >> 16) \* 16 : //'
	try dsp1-no-limit-of-16-bits 's/if (up > 32767)$/if (0)/'
	try dsp1-the-angle-is-not-held 's/14516, 14519,/14517, 14519,/'
	try dsp1-horizon-without-the-cube 's/25736 + mul(t, mul(t, 5292))/25736/'
	try dsp1-road-with-the-other-cosine 's/ground(v, 7, w->cos_low2/ground(v, 7, w->cos_low/'
	try dsp1-a-point-beside-the-eye 's/beside = !d;/beside = 0;/'
	try dsp1-reset-in-the-middle 's/D->busy = D->half = 0;/D->busy = 0;/'
	try dsp1-over-the-work-memory 's/0x608000, 0x208000/0x600000, 0x200000/'
	try dsp1-two-times-exchanged 's/12, 3, 37, 2, 4/12, 37, 3, 2, 4/'
	try dsp1-not-every-sd-is-another-chip 's/ \&\& strstr(cart.title, "GX")//'
	try dsp1-target-like-snes9x2005 's/w->cy + mul(h, w->sin_a)/w->cy - mul(h, w->sin_a)/'
	try dsp1-project-shift-by-one 's/ - (by == 1 \&\& p\[i\] > 0)//'
	try dsp1-project-shift-by-twelve 's/by == 12 ?/by == 99 ?/'
	try dsp1-third-matrix-is-the-second 's/c >> 4 == 3 ? 0 : c >> 4\]/c >> 4 == 3 ? 0 : c >> 4 \& 1]/'
	try dsp1-turned-the-other-way 's/mul(b, c) - mul(a, s)/mul(b, c) + mul(a, s)/'
	try dsp1-always-ready 's/^\tD->busy = 1;/\t;/'
	try dsp1-half-as-fast 's/723u/1446u/'
	try dsp1-no-80-at-the-end 's/D->dr = 0x80;/;/'
	try dsp1-waits-a-little-too-long 's/return D->busy ? left : clocks;/return D->busy ? left + 1 : clocks;/'
	try dsp1-waits-for-what-is-over 's/ || these->is != now)/)/'
	try dsp1-time-of-the-whole-at-the-end 's/takes(k->wait\[at\]);/takes(at + 1 < k->in ? 0 : 1224);/'
	try dsp1-no-time-after-the-command 's/takes(AFTER_COMMAND);/;/'
	try dsp1-no-time-after-an-answer 's/takes(k->wait\[k->in + at++\]);/at++;/'
	try dsp1-lines-end-at-once 's/takes(AFTER_LINES);/;/'
	try dsp1-high-byte-first 's/ + d->half;\t/ + !d->half;\t/'
	try dsp1-lines-never-end 's/ || written) {/) {/'
	try dsp1-next-line-is-the-same 's/D->in\[0\]++;/;/'
	try dsp1-commands-above-3f 's/D->dr \& 0xc0/D->dr \& 0x80/'
	try dsp1-status-without-its-halves 's/ | d->half << 4//'
	try dsp1-chip-over-the-battery-memory 's/LOROM ? !cart.sram_size :/LOROM ? 1 :/'
	try dsp1-two-megabytes-like-one 's/cart.size > 0x100000/0/'
	try dsp1-takes-every-dsp 's/strstr(cart.title, "3000")/0/'
	try dsp1-reset-forgets 's/(void)reset;/memset(D, 0, sizeof(*D));/'
	try dsp1-any-state 's/d->at < KIND(d->command).in/1/'
	try dsp1-the-clock-goes-round 's/(int32_t)(until - D->ready) >= 0/0/'
	try dsp1-cosine-goes-over 's/across < -32768 ? -32767 : across/across/'
	try dsp1-sine-without-its-sign 's/a < 0 ? -up : up/up/'
	try dsp1-place-too-far-down 's/by - e > 15 ? 0 : v >> -e/v >> (-e > 31 ? 31 : -e)/'
	try dsp1-place-too-far-up 's/v < 0 ? -32767 : v ? 32767 : 0/v * (1 << (e \& 15))/'
	try dsp1-commands-exchanged 's/to_object, line, in_front/line, to_object, in_front/'
	try dsp1-chip-in-the-registers 's/0x100000, 0xc0e000/0x100000, 0xc08000/; s/0x006000, 0x1000 },\t.* HiROM without/0x000000, 0x1000 },\t\/* HiROM without/'
	try dsp1-chip-only-below-20 's/0x100000, 0xc0e000/0x000000, 0x60e000/'
	try dsp1-chip-in-all-of-60 's/0x708000, 0x600000/0x608000, 0x600000/'
	try dsp1-an-answer-is-no-end-of-the-wait 's/^\td->busy = 0;$/\t;/'
	wait
	if [ -e "$D/bad" ]; then echo "DSP-1: not all of $all mistakes were found"; exit 1; fi
	[ $all = 0 ] || echo "DSP-1: all $all mistakes found"
	exit 0
fi
. "$TOP/cores/common.sh"
CORES=$OUT/cores; bad=0
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}; RUN="setarch -R $QEMU -cpu 24Kc"
F="-O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all"
rm -f "$T"/ask-* "$T/test"
# shellcheck disable=SC2086
$CC $F -o "$T/test" "$HERE/test/dsp1.c" "$HERE/chips/dsp1.c" $REST -lm &
if [ -f "$LRINC/libretro.h" ]; then
	touch "$T/ask-simple.wanted"
	# shellcheck disable=SC2086
	$CC -O2 -w -I"$HERE" -I"$LRINC" -o "$T/ask-simple" "$HERE/test/dsp1_ask.c" "$HERE/libretro.c" "$HERE/chips/dsp1.c" $REST -lm &
	if [ -x "$QEMU" ] && [ -f "$CORES/lrc.a" ]; then
		"${X}gcc" -O2 -w -I"$LRINC" -c "$HERE/test/dsp1_ask.c" -o "$T/ask.o"
		for c in snes snes9x2005; do
			[ -f "$CORES/$c.a" ] || continue
			touch "$T/ask-$c.wanted"
			"${X}g++" -static -no-pie -Wl,--gc-sections -o "$T/ask-$c" "$T/ask.o" "$CORES/$c.a" "$CORES/lrc.a" -lm > "$T/link-$c.log" 2>&1 &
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
	if [ ! -x "$p" ]; then
		if [ -e "$p.wanted" ]; then echo "$name: does not build"; bad=1
		else echo "$name: skipped, needs qemu, libretro.h, and ${p##*/ask-}.a and lrc.a in $CORES"; fi
		return 0
	fi
	for f in questions ${SUMS:-}; do
		echo "$name: $(python3 "$HERE/test/dsp1.py" ${BEFORE:+--old} "$T/$f" "$@" "$p")" > "$T/log"; cat "$T/log"
		grep -q ": [1-9][0-9]* questions, 0 answers not the same" "$T/log" || bad=1
	done
}
ask "the simple core on this computer" "$T/ask-simple"
ask "the fast core on the console's processor" "$T/ask-snes" $RUN
BEFORE=1 SUMS=${LONG:+sums} ask "beside snes9x2005" "$T/ask-snes9x2005" $RUN
exit $bad
