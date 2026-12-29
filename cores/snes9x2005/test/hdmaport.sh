#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/hdmaport.sh [ARCHIVE]   (default snes9x2005)
# test/hdmaport.sh mut [NAME...]
#   HDMA to the sound ports while the SPC700 waits (patch 0039).  The six variants
#   of test/hdmaport.py, 100 frames each: 0, 1, 2 and 5 must end green (every byte
#   arrived), and all must have the picture and sound of the original core with only
#   this repair (test/hdmaport-ref.patch).  If N-Warp Daisakusen is there
#   (layout/free/fetch.sh), its first 600 frames must be equal too, and there
#   must be sound in at least 400 of them.  Links test/snesshot.c with
#   $OUT/cores/ARCHIVE.a and with the original.  Half a minute, and one more to
#   build the original once.
#   mut: the shipped core with each patch of test/portmut/, and the core without
#   0039 (-DFROGOS_NO_HDMA_WAKE), must all fail.
#   Exit 0: good; 1: a difference, or a mutant that nothing caught; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
NWARP=${NWARP-$FROG2000/build/ext/snes-free/nwarpdaisakusen.smc}
REF=snes9x2005-portref
mkdir -p "$OUT/snes"
D=$(mktemp -d "$OUT/snes/hdmaport.XXXXXX"); trap 'rm -rf "$D"' EXIT

if [ "${1:-}" = mut ]; then
	shift; rc=0
	[ $# -ge 1 ] || set -- none $(cd "$HERE/test/portmut" && ls *.patch | sed 's/\.patch$//')
	DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
	for m in "$@"; do
		V=portmut-$m x= p=$HERE/test/portmut/$m.patch
		[ "$m" != none ] || { x=-DFROGOS_NO_HDMA_WAKE p=; }
		VARIANT=$V DEFS="$DEFS0 $x" EXTRA_PATCHES=$p ORDER= NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 ||
			{ tail -5 "$D/log" >&2; echo "MUT $m BUILD FAILED"; rc=1; continue; }
		s=0; NWARP= sh "$0" "snes9x2005-$V" > "$D/log" 2>&1 || s=$?
		case $s in
		1) echo "MUT $m KILLED:" $(sed -n 's/^\(variant [0-9]\) BAD.*/\1/p' "$D/log") ;;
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
if [ ! -f "$OUT/cores/$REF.a" ] || [ "$HERE/test/hdmaport-ref.patch" -nt "$OUT/cores/$REF.a" ]; then
	VARIANT=portref BASE_PATCHES=1 DEFS= EXTRA_PATCHES=$HERE/test/hdmaport-ref.patch ORDER= NOBENCH=1 \
		sh "$HERE/build.sh" > "$D/log" 2>&1 || { tail -5 "$D/log" >&2; exit 2; }
fi
F="$(core_flags O2)"
${X}gcc $F -std=gnu11 -w -I"$LRINC" -c "$HERE/test/snesshot.c" -o "$D/s.o" || exit 2
for a in "$A" "$REF"; do
	${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$D/$a" "$D/s.o" "$OUT/cores/$a.a" "$OUT/cores/lrc.a" -lm 2> "$D/ld.log" ||
		{ cat "$D/ld.log" >&2; exit 2; }
done
for v in 0 1 2 3 4 5; do python3 -B -I "$HERE/test/hdmaport.py" "$D/$v.sfc" --variant $v || exit 2; done
[ -z "$NWARP" ] || [ ! -f "$NWARP" ] || cp "$NWARP" "$D/n.sfc"
for a in "$A" "$REF"; do
	for v in 0 1 2 3 4 5; do echo "$a $v 100"; done
	[ ! -f "$D/n.sfc" ] || echo "$a n 600"
done | QEMU=$QEMU D=$D xargs -P"${JOBS:-2}" -L1 sh -c '
	SNES_LOUD=1 timeout 300 "$QEMU" -cpu 24Kc "$D/$0" "$D/$1.sfc" "$2" "$D/x-$0-$1" 2> /dev/null < /dev/null |
		grep -E "^(hash|loud)=" > "$D/$1.$0.txt" || true'
bad=0
for v in 0 1 2 3 4 5; do
	w=$(cat "$D/$v.$REF.txt") g=$(cat "$D/$v.$A.txt") e=
	[ -n "$w" ] || { echo "hdmaport: the original gave no result for variant $v" >&2; exit 2; }
	case $v in 3|4) ;; *)
		for a in "$A" "$REF"; do
			c=$(tail -c 3 "$D/x-$a-$v-99.ppm" 2> /dev/null | od -An -tu1 | tr -s ' ')
			[ "$c" = " 0 250 0" ] || e="$e colour$c in $a;"
		done ;;
	esac
	[ "$g" = "$w" ] || e="$e not the picture and sound of $REF"
	if [ -z "$e" ]; then echo "variant $v ok"; else echo "variant $v BAD$e"; bad=$((bad + 1)); fi
done
if [ -f "$D/n.sfc" ]; then
	w=$(cat "$D/n.$REF.txt") g=$(cat "$D/n.$A.txt") l=$(sed -n 's/^loud=//p' "$D/n.$A.txt")
	if [ -n "$w" ] && [ "$g" = "$w" ] && [ "${l:-0}" -ge 400 ]; then echo "N-Warp Daisakusen ok, sound in $l of 600 frames"
	else echo "N-Warp Daisakusen BAD, sound in ${l:-0} of 600 frames"; bad=$((bad + 1)); fi
else echo "N-Warp Daisakusen SKIP (layout/free/fetch.sh)"; fi
echo "hdmaport: $bad bad"
[ $bad = 0 ]
