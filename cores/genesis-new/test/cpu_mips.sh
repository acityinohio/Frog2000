#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpu_mips.sh [M68000 [680X0]]   the fast 68000 beside the simple one (test/cpu_mips.c says how): the operation
#                                     words, loops, random programs, the edges of lines, words by chance everywhere
#                                     ("soups"), and the lists of SingleStepTests if their folders are given as for
#                                     test/run.sh.  Some minutes
# test/cpu_mips.sh mutants [WORD]     small mistakes in a copy of the fast one (test/cpu_mips_mutants.txt, or those of
#                                     them with WORD in the name): the test must find each.  Half an hour
# test/cpu_mips.sh build OUT [DIR]    only builds the test as the program OUT, with the fast one of DIR
#
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu it is skipped.  JOBS=N: so many
# processes.  SEED=N: other programs.  SHORT=1: an eighth of it, as test/run.sh wants it.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
F="-O2 -EL -march=mips32 -msoft-float -mno-abicalls -G0 -std=gnu11 -Wall -Wextra -Werror -Wno-unused-function"
OTHERS="cart fm pads picture picture4 psg sms sound vdp vdp4"

one() {		# OUT FLAGS... FILE: one object
	out=$1; shift
	# shellcheck disable=SC2086
	"${X}gcc" $F -o "$out" -c "$@"
}
others() {	# DIR: what is not the 68000, and the simple machine with other names, to $T
	mkdir -p "$T/fast" "$T/simple"
	for f in $OTHERS; do one "$T/fast/$f.o" "$1/$f.c"; done
	one "$T/simple/machine.o" -DSIMPLE "$1/test/cpu_mips.c"
	"${X}ld" -r -o "$T/simple.o" "$T/simple/machine.o" "$T"/fast/*.o
	"${X}nm" --defined-only -g "$T/simple.o" | sed 's/.* //; s/.*/& s_&/' > "$T/names"
	echo md_rgb s_md_rgb >> "$T/names"
	"${X}objcopy" --redefine-syms="$T/names" "$T/simple.o"
}
fast() {	# DIR D OUT: the fast 68000 of DIR in the machine, with the objects of $T and those that lie in D already
	python3 "$1/cpu_mips.py" "$2/cpu_mips_regs.h" > "$2/cpu_mips.S" 2> /dev/null
	one "$2/cpu_mips.o" "$2/cpu_mips.S"
	one "$2/machine.o" -DCPU_ASM -I"$2" "$1/test/cpu_mips.c"
	for f in $OTHERS; do [ -f "$2/$f.o" ] || cp "$T/fast/$f.o" "$2"; done
	"${X}gcc" $HIGH -o "$3" "$2"/*.o "$T/simple.o" -Wl,--defsym=s_md_rgb=md_rgb -lm 2> "$2/link" ||
		{ cat "$2/link"; return 1; }
}
run() { nice "$QEMU" -cpu 24Kc "$@"; }
export QEMU T X F OTHERS HERE
case ${1:-} in
build)
	others "${3:-$HERE}"; mkdir "$T/d"; fast "${3:-$HERE}" "$T/d" "$2"; exit ;;
one)					# NAME FILE SED-COMMAND: from below
	trap - EXIT; rm -r "$T"; T=$ALL d=$ALL/$2 F="$F -w"; mkdir -p "$d/test" "$d/o"
	cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$d"; cp "$HERE/test/cpu_mips.c" "$d/test"
	sed -i "$4" "$d/$3"
	if cmp -s "$d/$3" "$HERE/$3"; then echo "$2: THE MISTAKE WAS NOT MADE"; exit; fi
	case $3 in cpu_mips*) ;; *) one "$d/o/$(basename "$3" .c).o" "$d/$3" ;; esac
	if ! fast "$d" "$d/o" "$d/t" > "$d/log" 2>&1; then echo "$2: DOES NOT BUILD"; exit; fi
	how="NOT FOUND" n=0
	for what in "words 1024 1" "loops 4096 1" "programs 160 1" "edges 2048 1" "soups 160 1" "words 4096 2" \
		    "loops 8192 2" "programs 320 2"; do
		# shellcheck disable=SC2086
		sh "$0" run "$d/t" $what > "$d/log" 2>&1 || { n=$?; how="found, $what"; break; }
	done
	[ $n != 142 ] || how="$how, never ends"	# the alarm
	echo "$2: $how"; rm -r "$d"; exit ;;
run) shift; run "$@"; exit ;;
esac
[ -x "$QEMU" ] || { echo "the fast 68000: skipped, no qemu ($QEMU)"; exit 0; }
if [ "${1:-}" = mutants ]; then
	ONLY=${2:-}; ALL=$T; export ALL
	others "$HERE"
	try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
	# shellcheck disable=SC1091
	. "$HERE/test/cpu_mips_mutants.txt" > "$T/all"
	xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$0" one < "$T/all" | tee "$T/log"
	echo "cpu_mips: $(grep -c ': found' "$T/log" || true) of $(grep -c . "$T/log" || true) mistakes found"
	! grep -q 'NOT FOUND\|NOT MADE\|NOT BUILD' "$T/log"
	exit
fi
others "$HERE"; mkdir "$T/d"; fast "$HERE" "$T/d" "$T/test"
bad=0 s=${SEED:-1} log=$T/log
if [ "${SHORT:-}" ]; then four=0 eight=0 loops=4096 edges=2048 soups=160
else four="0 1 2 3" eight="0 1 2 3 4 5 6 7" loops=8192 edges=4096 soups=320; fi
{
	for i in $four; do echo "words 1024 $((s + i))"; done
	for i in $four; do echo "loops $loops $((s + i))"; done
	for i in $eight; do echo "programs 160 $((s + i))"; done
	for i in $four; do echo "edges $edges $((s + i))"; done
	for i in $four; do echo "soups $soups $((s + i))"; done
	if [ -n "${1:-}" ]; then
		mkdir "$T/m68000"; python3 "$HERE/test/m68k.py" "$1" "$T/m68000" > /dev/null
		find "$T/m68000" -type f | sort | xargs -n 16 echo lists
	fi
	if [ -n "${2:-}" ]; then
		mkdir "$T/680x0"; python3 "$HERE/test/m68k.py" "$2" "$T/680x0" > /dev/null
		find "$T/680x0" -type f | sort | xargs -n 16 echo lists
	fi
} | xargs -L 1 -P "${JOBS:-$(nproc)}" sh "$0" run "$T/test" > "$log" 2>&1 || bad=1
grep 'all the same' "$log" | awk '{ n[$2] += $1 } END { for (i in n) print "the fast 68000: " n[i], i " all the same" }'
awk '/tests of/ { n += $2; f += $6 }
     END { if (n) print "the fast 68000: " n " tests of the lists, " f " by it, all the same" }' "$log"
[ "$bad" = 0 ] || { echo "SOMETHING IS WRONG"; grep -v 'all the same\|tests of' "$log" | head -40; }
exit $bad
