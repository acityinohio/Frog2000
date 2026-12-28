#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/oddrom.sh [ARCHIVE]   (default snes9x2005)
# test/oddrom.sh mut [NAME...]
#   Game files with a strange header or size (test/oddrom.py, patch 0037): none
#   may crash the core or make it write outside its memory.  Links
#   test/snesshot.c with $OUT/cores/ARCHIVE.a and test/guard.c, and runs every
#   file twice with other bytes around and in the heap blocks.  A file with a
#   NAME.want.sfc must give the picture and sound of that ordinary file, the
#   others must be refused.  Half a minute.
#   mut: the shipped core with each patch of test/oddmut/, and the core without
#   0037 (-DFROGOS_NO_LOAD_CHECKS), must all fail.
#   Exit 0: good; 1: a fault, or a mutant that nothing caught; 2: could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
N=40
mkdir -p "$OUT/snes"
D=$(mktemp -d "$OUT/snes/oddrom.XXXXXX"); trap 'rm -rf "$D"' EXIT

if [ "${1:-}" = mut ]; then
	shift; rc=0
	[ $# -ge 1 ] || set -- none $(cd "$HERE/test/oddmut" && ls *.patch | sed 's/\.patch$//')
	DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
	for m in "$@"; do
		V=oddmut-$m x= p=$HERE/test/oddmut/$m.patch
		[ "$m" != none ] || { x=-DFROGOS_NO_LOAD_CHECKS p=; }
		VARIANT=$V DEFS="$DEFS0 $x" EXTRA_PATCHES=$p ORDER= NOBENCH=1 sh "$HERE/build.sh" > "$D/log" 2>&1 ||
			{ tail -5 "$D/log" >&2; echo "MUT $m BUILD FAILED"; rc=1; continue; }
		s=0; sh "$0" "snes9x2005-$V" > "$D/log" 2>&1 || s=$?
		case $s in
		1) echo "MUT $m KILLED: $(grep -c FAIL "$D/log") files, $(grep -m1 FAIL "$D/log" | cut -c1-90)" ;;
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
F="$(core_flags O2)"
${X}gcc $F -std=gnu11 -w -I"$LRINC" -c "$HERE/test/snesshot.c" -o "$D/s.o" || exit 2
${X}gcc $F -std=gnu11 -Wall -c "$HERE/test/guard.c" -o "$D/g.o" || exit 2
${X}g++ $F -static -no-pie -Wl,--gc-sections,--wrap=malloc,--wrap=calloc,--wrap=free -o "$D/b" "$D/g.o" "$D/s.o" "$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2> "$D/ld.log" || { cat "$D/ld.log" >&2; exit 2; }
python3 -B -I "$HERE/test/oddrom.py" "$D" > "$D/names" || exit 2

run() { # FILE GB FB: the hash line, "refused", or what went wrong
	s=0; GB=$2 FB=$3 timeout 120 "$QEMU" -cpu 24Kc "$D/b" "$1" $N "$D/x" 999999 > "$D/out" 2> "$D/err" < /dev/null || s=$?
	if ! grep -q '^guard: .* blocks clean$' "$D/out"; then echo "crashed or wrote outside a block (exit $s)"
	elif [ $s = 0 ]; then grep '^hash=' "$D/out" || echo "no hash"
	elif [ $s = 1 ] && grep -q '^retro_load_game failed$' "$D/err"; then echo refused
	else echo "exit $s"; fi
}
n=0 bad=0; : > "$D/wants"
while read -r k; do
	n=$((n + 1)); want=refused
	if [ -f "$D/$k.want.sfc" ]; then
		want=$(run "$D/$k.want.sfc" 0 0); echo "$want" >> "$D/wants"
		case $want in hash=*) ;; *) echo "oddrom: the ordinary file of $k: $want" >&2; exit 2 ;; esac
	fi
	r=ok
	for e in "0 0" "165 90"; do
		got=$(run "$D/$k.sfc" $e)
		[ "$got" = "$want" ] || { r="FAIL $got, wanted $want"; break; }
	done
	[ "$r" = ok ] || bad=$((bad + 1))
	echo "$k $r"
done < "$D/names"
# every program has other numbers: equal hashes would mean that the hash does not see them
[ -z "$(sort "$D/wants" | uniq -d)" ] || { echo "oddrom: two programs with the same picture" >&2; exit 2; }
echo "oddrom: $n files, $bad with a fault"
[ $n -gt 0 ] && [ $bad = 0 ]
