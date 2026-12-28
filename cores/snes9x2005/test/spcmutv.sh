#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/spcmutv.sh [NAME...]
#   Verifier's copy of test/spcmut.sh for the extra mutants of
#   test/spcmutv.py (default: all), with a test/spcfuzz.sh lockstep stage
#   after the spcsync one; builds snes9x2005-spcv-<name> on base trees
#   snes9x2005-spcvb-<base>; results in $OUT/snes/spcmutv/summary.txt.
#   Each mutant must be caught.
#   lockstep mutants: a -DCPU_TRACE build (base ta / tc / tg below) is
#     compared with REF (default snes9x2005-y7ref: patches 0003 0007,
#     -DCPU_TRACE, i.e. the original per-instruction SPC700 lockstep, plus
#     the SPC700 state recorded at every port access) by test/lockstep.sh on
#     the ROMs matching RX (default: the SPC700 tests, homebrew, gsu_alu),
#     then by test/spclock.sh (the spcsync.py probe ROMs), then on every
#     ROM; killed at the first DIFF.
#   digest mutants: a non-trace build with test/spcdigest.patch (base dg)
#     runs the ROMs matching HRX (default: homebrew and the SPC700 tests)
#     with the windows of test/hashes.sh; its SPC700 state digests (every
#     port access, every frame end) and frame/audio hashes are compared
#     with test/spcdigest.sh's dg-ref table ($OUT/snes/spcdigest/ref.txt:
#     the original lockstep); killed on any difference.
#   Builds snes9x2005-spcv-<name> (EXTRA_PATCHES = the mutation patch in
#   $OUT/snes/spcmut/), and once per base the tree snes9x2005-spcvb-<base>
#   the mutation is made from.  Prints "MUT name KILLED|SURVIVED ..." and
#   writes $OUT/snes/spcmut/summary.txt; exit 1 if any mutant survives.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
REF=${REF:-snes9x2005-v8ref}
RX=${RX:-pl/SPC700/|homebrew/|gsu/gsu_alu}
HRX=${HRX:-^(homebrew|pl/SPC700)/}
M=$OUT/snes/spcmutv; mkdir -p "$M"
LS=$OUT/snes/lockstep
NAMES=${*:-$(python3 -I "$HERE/test/spcmutv.py" list)}

cfg() { # BASE -> PATCHES|DEFS
	case $1 in
	ta)  echo "0001 0002 0003 0004 0007|-DGSU_ASM -DCPU_TRACE -DCPU_GEN_ASM -DSPC_CATCHUP" ;;
	tc)  echo "0003 0007|-DCPU_TRACE -DSPC_CATCHUP" ;;
	tg)  echo "0003 0004 0007|-DCPU_TRACE -DCPU_GEN -DSPC_CATCHUP" ;;
	dg)  echo "0001 0002 0003 0004 0005 0006 0007|-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DSPC_DIGEST" ;;
	*)   echo "spcmut.sh: bad base $1" >&2; exit 2 ;;
	esac
}
xp() { # BASE -> the test patches under the mutation
	[ "$1" != dg ] || echo "$HERE/test/spcdigest.patch"
}

: > "$M/summary.txt.new"
rc=0
for n in $NAMES; do
	set -- $(python3 -I "$HERE/test/spcmutv.py" info "$n"); base=$1 kind=$2
	c=$(cfg "$base"); P=${c%%|*}; D=${c#*|}
	if [ ! -f "$TREES/snes9x2005-spcvb-$base/source/spc_catchup.c" ]; then
		VARIANT=spcvb-$base PATCHES="$P" DEFS="$D" EXTRA_PATCHES="$(xp "$base")" NOBENCH=1 sh "$HERE/build.sh" > "$M/build-spcvb-$base.log" 2>&1
	fi
	python3 -I "$HERE/test/spcmutv.py" make "$n" "$TREES/snes9x2005-spcvb-$base" "$M/$n.patch"
	VARIANT=spcv-$n PATCHES="$P" DEFS="$D" EXTRA_PATCHES="$(xp "$base") $M/$n.patch" \
		sh "$HERE/build.sh" > "$M/build-$n.log" 2>&1 || { echo "MUT $n BUILD-FAILED" | tee -a "$M/summary.txt.new"; rc=1; continue; }
	T=snes9x2005-spcv-$n
	res=SURVIVED; how=
	if [ "$kind" = lockstep ]; then
		for stage in subset spcsync spcfuzz all; do
			# (every stage before "all" runs, to show what each one catches;
			# "all" only for a mutant the first three miss)
			[ $stage = all ] && [ $res = KILLED ] && break
			case $stage in
			subset)  sh "$HERE/test/lockstep.sh" "$REF" "$T" 600 "$RX" > "$M/ls-$n-$stage.log" 2>&1 && ok=1 || ok=0
			         f=$LS/$REF--$T/summary.txt ;;
			spcsync) sh "$HERE/test/spclock.sh" "$REF" "$T" 300 > "$M/ls-$n-$stage.log" 2>&1 && ok=1 || ok=0
			         f=$LS/$REF--$T-spcsync/summary.txt ;;
			spcfuzz) sh "$HERE/test/spcfuzz.sh" lock "$REF" "$T" 900 > "$M/ls-$n-$stage.log" 2>&1 && ok=1 || ok=0
			         f=$LS/$REF--$T-spcfuzz/summary.txt ;;
			all)     sh "$HERE/test/lockstep.sh" "$REF" "$T" 600 > "$M/ls-$n-$stage.log" 2>&1 && ok=1 || ok=0
			         f=$LS/$REF--$T/summary.txt ;;
			esac
			if [ $ok = 0 ]; then
				res=KILLED
				how="$how [lockstep/$stage: $(grep -vc ' PASS ' "$f") of $(wc -l < "$f") ROMs differ; first: $(grep -v ' PASS ' "$f" | head -1 | cut -c1-160)]"
			else
				how="$how [lockstep/$stage: 0 of $(wc -l < "$f")]"
			fi
		done
	else
		DR=$OUT/snes/spcdigest/ref.txt
		[ -s "$DR" ] || { echo "no $DR (test/spcdigest.sh build)" >&2; exit 2; }
		W=$M/d-$n; rm -rf "$W"; mkdir -p "$W"
		grep -E "$HRX" "$OUT/snes/roms.list" | awk '{print $1, $2, ($1 ~ /CPUTest\/SPC700\//) ? 2400 : 1200}' |
		QEMU=$QEMU BIN=$OUT/bench/qemu/frogbench-$T W=$W xargs -P"${JOBS:-3}" -L1 sh -c '
			k=$(echo "$0" | tr / _)
			"$QEMU" -cpu 24Kc "$BIN" "$1" --warmup=0 --frames="$2" > "$W/$k.out" 2>&1
			h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
			s=$(sed -n "s/^core_stats //p" "$W/$k.out")
			echo "$0 ${h:-- -} ${s:-no-stats}" > "$W/$k.row"'
		cat "$W"/*.row | LC_ALL=C sort > "$W/table"
		nd=$(awk 'FNR == NR { r[$1] = $0; next } { n++; if (r[$1] != $0) d++ } END { printf "%d %d", d + 0, n + 0 }' "$DR" "$W/table")
		if [ "${nd% *}" != 0 ]; then res=KILLED; how="by digests: ${nd% *} of ${nd#* } ROMs differ from dg-ref"; fi
		[ "${nd#* }" != 0 ] || { res=NO-ROMS; how="no ROM matched $HRX"; }
	fi
	echo "MUT $n ($base, $kind) $res $how" | tee -a "$M/summary.txt.new"
	[ "$res" = KILLED ] || rc=1
done
mv "$M/summary.txt.new" "$M/summary.txt"
exit $rc
