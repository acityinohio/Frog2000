#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/waitskip.sh [MUTANT...]
#   Mutation gate of patch 0033 (-DWAIT_SKIP, frogos_wait.c): each mutant is
#   one deliberate mistake, built into frogbench (VARIANT=ws-mN, the shipped
#   defines + -DWS_MUT=N, or asm65816.ASM_MUTATIONS' ws_iflag), and must
#   change the picture or the sound of at least one of the waiting-loop ROMs
#   (test/waitloop.py --variant 0..22) against ws-ref, the same tree built
#   without -DWAIT_SKIP.
#   The unchanged build (mutant 0) must equal the reference on all of them.
#   Mutants:
#     1  one of the bytes that the loop reads is not compared
#     2  the D register is not compared      3  nor the DB register
#     4  the replay runs one event too far   5  an NMI or an IRQ does not
#        end the replay
#     6  the sound target one off            7  the NMI flag in $4210 not seen
#     8  an HDMA channel turned to other registers under the same mask missed
#     9  code in WRAM is not compared
#     iflag  CLI, PLP, RTI, REP do not look at an IRQ that waits
#   A mutant that the hashes do not see is built again with -DWS_CHECK, where
#   every replay is run a second time by the interpreter and compared (cycles,
#   registers, WRAM, SPC700 targets): 6 is one of those, the SPC700 catches up
#   with a later target anyway.
#   Env: FRAMES (600), QEMU.  Exit 1 if a mutant survives or mutant 0 differs.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ $# -ge 1 ] || set -- 0 1 2 3 4 5 6 7 8 9 iflag
T=$OUT/snes/waitskip; mkdir -p "$T"
D=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
for v in 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22; do python3 -I "$HERE/test/waitloop.py" "$T/$v.sfc" --variant $v; done
ROMS="0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22"
bld() {	# bld NAME DEFS [0004 PATCH]
	if [ $# -gt 2 ]; then
		EP=$3; for q in "$HERE"/patches/000[5-9]*.patch "$HERE"/patches/00[1-9][0-9]*.patch; do EP="$EP $q"; done
		VARIANT=$1 DEFS="$2" PATCHES="0001 0002 0003" EXTRA_PATCHES="$EP" ORDER= JOBS=${JOBS:-2} sh "$HERE/build.sh"
	else
		VARIANT=$1 DEFS="$2" ORDER= JOBS=${JOBS:-2} sh "$HERE/build.sh"
	fi > "$T/$1.log" 2>&1 || { echo "$1: BUILD FAILED"; tail -5 "$T/$1.log"; exit 1; }
}
run() {	# run NAME: one line per ROM, the hash of the frames
	for v in $ROMS; do
		echo "$v $(timeout 300 "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-snes9x2005-$1" "$T/$v.sfc" --warmup=0 --frames=${FRAMES:-600} 2>&1 | grep '^hash=')"
	done > "$T/$1.txt"
}
bld ws-ref "$(echo "$D" | sed 's/ -DWAIT_SKIP//')"; run ws-ref
[ "$(grep -c 'video_hash=' "$T/ws-ref.txt")" = 23 ] || { echo "the reference did not run"; exit 1; }
look() { run ws-m$1; d=$(diff "$T/ws-ref.txt" "$T/ws-m$1.txt" | sed -n 's/^> \([0-9]*\) .*/\1/p' | tr '\n' ' '); }
bad=0
for m in "$@"; do
	case $m in
	iflag) ASM_MUT=ws_iflag sh "$HERE/gen/mkpatch.sh" "$T/0004-iflag.patch" > /dev/null; bld ws-m$m "$D" "$T/0004-iflag.patch" ;;
	*) bld ws-m$m "$D -DWS_MUT=$m" ;;
	esac
	look $m; by=
	if [ -z "$d" ] && [ $m != 0 ] && [ $m != iflag ]; then
		bld ws-m$m "$D -DWS_MUT=$m -DWS_CHECK"; look $m; by=" (WS_CHECK)"
	fi
	if [ $m = 0 ]; then
		[ -z "$d" ] && echo "unchanged: equal on 23 ROMs" || { echo "unchanged: DIFFERS on $d"; bad=1; }
	else
		[ -n "$d" ] && echo "mutant $m: CAUGHT by $d$by" || { echo "mutant $m: SURVIVED"; bad=1; }
	fi
	rm -f "$OUT"/cores/snes9x2005-ws-m$m.* "$OUT"/bench/*/frogbench-snes9x2005-ws-m$m; rm -rf "$TREES/snes9x2005-ws-m$m"
done
exit $bad
