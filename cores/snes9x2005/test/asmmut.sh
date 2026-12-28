#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/asmmut.sh [MUTANT...]
#   Mutation gate of the asm 65816 core (cpu_gen_asm.c, -DCPU_GEN_ASM).
#   MUTANT is bN (gen_65816.py --mut N: a handler-body mutation, which the
#   asm back end compiles too) or an asm back-end mutation name
#   (gen_65816.py --asm-mut, asm65816.ASM_MUTATIONS); default: b1..b4 and
#   every asm mutation.  Per mutant: gen/mkpatch.sh writes
#   $OUT/snes/mut/0004-am-<m>.patch, build.sh builds the trace variant
#   am-<m> (patches 0003, 0017 (gen_asm's MEM offsets assume its layout) +
#   that patch, -DCPU_TRACE -DCPU_GEN_ASM), then
#     1. test/cpugen.sh am-<m> with ASM=1 (step + loop harness, seed 1);
#     2. if the harness passes, test/lockstep.sh snes9x2005-trace-ref
#        snes9x2005-am-<m> over LOCK_FRAMES (300) frames on the ROMs
#        matching LOCK_RX (default: homebrew, gsu and PeterLemon CPUTest).
#   The two-level core of round 5 (gen/mkpatch.sh's default) is mutated,
#   the one-level core of round 4 with TWO=0; for the two-level core
#   the default list adds asm65816.TWO_MUTATIONS but two_tail (the
#   shipped tail is not in the trace build: test/dispcheck2.py's mutant).
#   ws_* are test/waitskip.sh's (-DWAIT_SKIP).
#   ship_b0 (test/shipmut.py) changes the shipped form of a tail only, which the
#   traced builds do not contain: test/cpugen.sh ASM=ship must see it (tree
#   snes9x2005-$SHIPTREE, default the final build's).
#   A mutant is KILLED when either reports a difference (or the mutant
#   crashes); a gate that fails without one (a missing binary, a compile
#   error) is NO VERDICT and counts as a survivor.  Output: one line per mutant and
#   $OUT/snes/mut/asmmut.txt; exit 1 if any mutant survives.
#   Known survivors: irq_norb, sa1_noexec (equivalent), irq_nosa1 (state no ROM reaches); sa1_noflags and
#   sa1_twice need the hash of an SA-1 game, irq_noflag and irq_noevent the hash gate (README "Gates").
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 1 ] || set -- b1 b2 b3 b4 $(python3 -B -c "import sys; sys.path.insert(0, '$HERE/gen'); import os, asm65816; print(' '.join([m for m in asm65816.ASM_MUTATIONS if m[:3] != 'ws_'] + ([m for m in asm65816.TWO_MUTATIONS if m != 'two_tail'] + ['ship_b0'] if os.environ.get('TWO', '1') != '0' else [])))")
M=$OUT/snes/mut; mkdir -p "$M"
LOCK_FRAMES=${LOCK_FRAMES:-300}; LOCK_RX=${LOCK_RX:-^(homebrew|gsu|pl/CPUTest/CPU)/}
R=$M/asmmut.txt; : > "$R"
surv=0
for m in "$@"; do
	if [ $m = ship_b0 ]; then	# in the shipped form of a dispatch tail only
		python3 -B "$HERE/test/shipmut.py" "$TREES/snes9x2005${SHIPTREE:+-$SHIPTREE}/source/cpu_gen_asm.c" "$M/ship_b0.c"
		r=0; GENC=$M/ship_b0.c ASM=ship sh "$HERE/test/cpugen.sh" "${SHIPTREE:--}" > "$M/am-$m.cpugen.log" 2>&1 || r=$?
		if [ $r -gt 128 ] || { [ $r != 0 ] && grep -q '^loop: .* differing' "$M/am-$m.cpugen.log"; }; then
			echo "$m: KILLED by cpugen ASM=ship (rc=$r): $(tail -1 "$M/am-$m.cpugen.log")" | tee -a "$R"
		else
			echo "$m: SURVIVED (rc=$r)" | tee -a "$R"; surv=1
		fi
		continue
	fi
	P=$M/0004-am-$m.patch
	case $m in
	b*) MUT=${m#b} sh "$HERE/gen/mkpatch.sh" "$P" > /dev/null ;;
	*) ASM_MUT=$m sh "$HERE/gen/mkpatch.sh" "$P" > /dev/null ;;
	esac
	# the masked-IRQ and SA-1 fast paths are compiled with -DSPC_CATCHUP only: those mutants need the whole
	# series in the fin-tr form, the original C core of the same series as reference, and all ROMs
	PP="0003 0017"; EP=$P; DD="-DCPU_TRACE -DCPU_GEN_ASM"; REF=snes9x2005-trace-ref; RX=$LOCK_RX; FR=$LOCK_FRAMES
	case $m in irq_*|sa1_*)
		PP="0001 0002 0003"; REF=snes9x2005-fin-ref; RX=${LOCK_RX_FAST:-.}; FR=600
		DD="-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DFROGOS_SA1_IDLE -DCPU_TRACE"
		for q in "$HERE"/patches/000[5-9]*.patch "$HERE"/patches/00[12]*.patch; do EP="$EP $q"; done ;;
	esac
	VARIANT=am-$m PATCHES="$PP" EXTRA_PATCHES="$EP" DEFS="$DD" ORDER= \
		sh "$HERE/build.sh" > "$M/am-$m.build.log" 2>&1 || { echo "$m: BUILD FAILED" | tee -a "$R"; surv=1; continue; }
	if ASM=1 sh "$HERE/test/cpugen.sh" am-$m > "$M/am-$m.cpugen.log" 2>&1; then
		LS=$OUT/snes/lockstep/$REF--snes9x2005-am-$m/summary.txt; rm -f "$LS"
		if sh "$HERE/test/lockstep.sh" $REF snes9x2005-am-$m "$FR" "$RX" \
				> "$M/am-$m.lockstep.log" 2>&1; then
			echo "$m: SURVIVED (cpugen and lockstep pass)" | tee -a "$R"; surv=1
		elif [ -s "$LS" ] && grep -q ' DIFF ' "$LS"; then
			echo "$m: KILLED by lockstep ($(grep -c ' DIFF ' "$LS") of $(wc -l < "$LS") ROMs): $(grep ' DIFF ' "$LS" | head -1 | cut -c1-200)" | tee -a "$R"
		else
			echo "$m: NO VERDICT, lockstep did not run: $(tail -1 "$M/am-$m.lockstep.log")" | tee -a "$R"; surv=1
		fi
	else
		why=$(grep -E 'DIFF|[1-9][0-9]* differing|Segmentation|signal' "$M/am-$m.cpugen.log" | head -1 | tr '\n' ' ')
		if [ -n "$why" ]; then
			echo "$m: KILLED by cpugen: $why" | tee -a "$R"
		else
			echo "$m: NO VERDICT, cpugen failed without a difference: $(tail -1 "$M/am-$m.cpugen.log")" | tee -a "$R"; surv=1
		fi
	fi
done
exit $surv
