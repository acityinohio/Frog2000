#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/latelines.sh [ARCHIVE]   (default snes9x2005)
# test/latelines.sh mut [NAME...]
#   The lines of a picture that is made higher after its line 224 (patch 0038),
#   in 12 programs of test/s3/ppumix.py --full: 160 frames each must have the
#   picture and sound of the original core.  Links test/snesshot.c with
#   $OUT/cores/ARCHIVE.a, and with the original (frontend patches only) that
#   hands its picture over as 0027 does (test/latelines-ref.patch): without that
#   it shows every other row, and memory behind the buffer, after a frame that
#   switches interlace.  Half a minute, and one more to build the original once.
#   mut: the shipped core with each patch of test/latemut/, and the core without
#   0038 (-DFROGOS_NO_TAIL), must all fail.
#   Exit 0: good; 1: a difference, or a mutant that nothing caught; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
SEEDS="6 17 28 30 39 43 60 78 103 124 135 140" N=160
REF=snes9x2005-lateref
mkdir -p "$OUT/snes"
D=$(mktemp -d "$OUT/snes/latelines.XXXXXX"); trap 'rm -rf "$D"' EXIT

if [ "${1:-}" = mut ]; then
	shift; rc=0
	[ $# -ge 1 ] || set -- none $(cd "$HERE/test/latemut" && ls *.patch | sed 's/\.patch$//')
	DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
	for m in "$@"; do
		V=latemut-$m x= p=$HERE/test/latemut/$m.patch
		[ "$m" != none ] || { x=-DFROGOS_NO_TAIL p=; }
		VARIANT=$V DEFS="$DEFS0 $x" EXTRA_PATCHES=$p ORDER= NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 ||
			{ tail -5 "$D/log" >&2; echo "MUT $m BUILD FAILED"; rc=1; continue; }
		s=0; sh "$0" "snes9x2005-$V" > "$D/log" 2>&1 || s=$?
		case $s in
		1) echo "MUT $m KILLED: $(grep -c DIFF "$D/log") programs" ;;
		0) echo "MUT $m SURVIVED"; rc=1 ;;
		*) echo "MUT $m ERROR: $(tail -1 "$D/log")"; rc=1 ;;
		esac
		rm -rf "$TREES/snes9x2005-$V" "$OUT/cores/snes9x2005-$V".*
	done
	exit $rc
fi

A=${1:-snes9x2005}
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 2; }
[ -x "$QEMU" ] || { echo "no $QEMU (tools/fetch.sh --qemu)" >&2; exit 2; }
[ -f "$OUT/cores/lrc.a" ] || build_lrc
if [ ! -f "$OUT/cores/$REF.a" ] || [ "$HERE/test/latelines-ref.patch" -nt "$OUT/cores/$REF.a" ]; then
	VARIANT=lateref BASE_PATCHES=1 DEFS= EXTRA_PATCHES=$HERE/test/latelines-ref.patch ORDER= NOBENCH=1 \
		sh "$HERE/build.sh" > "$D/log" 2>&1 || { tail -5 "$D/log" >&2; exit 2; }
fi
F="$(core_flags O2)"
${X}gcc $F -std=gnu11 -w -I"$LRINC" -c "$HERE/test/snesshot.c" -o "$D/s.o" || exit 2
for a in "$A" "$REF"; do
	${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$D/$a" "$D/s.o" "$OUT/cores/$a.a" "$OUT/cores/lrc.a" -lm 2> "$D/ld.log" ||
		{ cat "$D/ld.log" >&2; exit 2; }
done
for s in $SEEDS; do
	python3 -B -I "$HERE/test/s3/ppumix.py" "$D/$s.sfc" --seed "$s" --full > /dev/null || exit 2
	for a in "$A" "$REF"; do echo "$a $s"; done
done | QEMU=$QEMU D=$D N=$N xargs -P"${JOBS:-2}" -L1 sh -c '
	timeout 300 "$QEMU" -cpu 24Kc "$D/$0" "$D/$1.sfc" "$N" "$D/x-$0-$1" 999999 2> /dev/null < /dev/null |
		grep "^hash=" > "$D/$1.$0.txt" || true'
n=0 bad=0
for s in $SEEDS; do
	n=$((n + 1)); w=$(cat "$D/$s.$REF.txt") g=$(cat "$D/$s.$A.txt")
	[ -n "$w" ] || { echo "latelines: the original gave no result for seed $s" >&2; exit 2; }
	if [ "$g" = "$w" ]; then echo "seed $s ok"; else echo "seed $s DIFF ${g:-no result}, original $w"; bad=$((bad + 1)); fi
done
# every program has other numbers: equal hashes would mean that the hash does not see them
[ -z "$(cat "$D"/*."$REF".txt | sort | uniq -d)" ] || { echo "latelines: two programs with the same picture" >&2; exit 2; }
echo "latelines: $n programs, $bad different"
[ $bad = 0 ]
