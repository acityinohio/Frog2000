#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/r5mut.sh REF [NAME...]
#   Mutants of the round-5 patches (0019..): each test/r5mut/NAME.patch is
#   applied on top of the full series, built with the shipped FROG2000_DEFS
#   (plus the patch's "DEFS:" line, if any) and run on the ROMs of
#   test/genroms.sh and test/roms.sh whose key matches the patch's "RX:"
#   line.  KILLED when a video or audio hash (or the audio frame count)
#   differs from the hash tables of REF ($OUT/snes/hashes/REF.txt and
#   REF.gen.txt, from test/hashes.sh and test/gengate.sh hash) or a run
#   fails.  "RUN: SCRIPT ARGS" instead of RX runs test/SCRIPT ARGS with
#   MUT_PATCH=<the patch> set and TREE replaced by $MUT_TREE (default: the
#   shipped build's tree); KILLED when it exits 1.
#   Prints one line per mutant; output $OUT/snes/r5mut/summary.txt; exit 1
#   if any survives.  KEEP=1 keeps the builds.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ $# -ge 1 ] || { echo "usage: r5mut.sh REF [NAME...]" >&2; exit 2; }
REF=$1; shift
H=$OUT/snes/hashes
[ -f "$H/$REF.txt" ] && [ -f "$H/$REF.gen.txt" ] || { echo "no hash tables of $REF" >&2; exit 2; }
[ $# -ge 1 ] || set -- $(cd "$HERE/test/r5mut" && ls *.patch | sed 's/\.patch$//')
DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
D=$OUT/snes/r5mut; mkdir -p "$D"; : > "$D/summary.txt"; rc=0
sh "$HERE/test/genroms.sh" >/dev/null
# MonsterFarmJump: its picture depends on what follows the screen buffer in
# memory (README "Results of round 5"), so it can neither kill nor pass a mutant
cat "$OUT/snes/genroms.list" "$OUT/snes/roms.list" | grep -v MonsterFarmJump > "$D/all.list"
grep -hv '^#' "$H/$REF.txt" "$H/$REF.gen.txt" > "$D/ref.txt"
for m in "$@"; do
	P=$HERE/test/r5mut/$m.patch
	RX=$(sed -n 's/^RX: //p' "$P"); XD=$(sed -n 's/^DEFS: //p' "$P"); RUN=$(sed -n 's/^RUN: //p' "$P")
	N=snes9x2005-r5m-$m; r=SURVIVED; n=0; why=
	if [ -n "$RUN" ]; then
		s=0; (cd "$HERE" && MUT_PATCH=$P MUT_NAME=$m sh test/$(echo "$RUN" | sed "s#TREE#${MUT_TREE:-$TREES/snes9x2005}#")) > "$D/$m.log" 2>&1 || s=$?
		why=$(tail -1 "$D/$m.log" | cut -c1-120)
		case $s in 0) ;; 1) r=KILLED ;; *) r="ERROR rc=$s" ;; esac
	else
		VARIANT=r5m-$m DEFS="$DEFS0 $XD" EXTRA_PATCHES=$P ORDER= sh "$HERE/build.sh" > "$D/$m.log" 2>&1 ||
			{ echo "MUT $m BUILD FAILED" | tee -a "$D/summary.txt"; rc=1; continue; }
		grep -E "^[^ ]*($RX)" "$D/all.list" > "$D/$m.list" || true
		while read -r k rom; do
			n=$((n + 1)); f=1200; case $k in *CPUTest/SPC700/*) f=2400 ;; esac
			timeout "${TIMEOUT:-300}" "$QEMU" -cpu 24Kc "$OUT/bench/qemu/frogbench-$N" "$rom" --warmup=0 --frames=$f > "$D/$m.out" 2>/dev/null < /dev/null && s=0 || s=$?
			h=$(sed -n 's/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p' "$D/$m.out")
			af=$(sed -n 's/^warmup=.* audio_frames=\([0-9]*\)$/\1/p' "$D/$m.out")
			want=$(awk -v k="$k" '$1==k {print $2, $3, $4}' "$D/ref.txt")
			[ $s != 124 ] || { r="ERROR timeout, not judged"; why=$k; break; }
			[ -n "$want" ] || { r="ERROR no reference row for $k"; break; }
			[ "$h $af" = "$want" ] || { r=KILLED; why="$k: ${h:-no hash, exit $s}"; break; }
		done < "$D/$m.list"
		rm -f "$D/$m.out" "$D/$m.list"
		[ "${KEEP:-0}" = 1 ] || rm -rf "$TREES/$N" "$OUT/cores/$N".* "$OUT/bench/qemu/frogbench-$N" "$OUT/bench/device/frogbench-$N"
	fi
	[ "$r" = KILLED ] || rc=1
	echo "MUT $m $r ($n ROMs run) $why" | tee -a "$D/summary.txt"
done
exit $rc
