#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gates.sh [GATE...]
#   Driver for the release gates of README.md ("Gates and how to rerun
#   them"), in this order unless GATEs are named:
#     dispatch  test/dispcheck.py on the final build's cpu_gen_asm.c (the
#               shipped, non-trace dispatch tails that lockstep never runs);
#               the tree must be the one the archive was built from.  A
#               two-level tree (round 5, gen_asm_tabs) gets
#               test/dispcheck2.py, which also checks the table bytes of
#               the archive
#     cpuship   cpugen.sh with ASM=ship: the generated core exactly as shipped (the lockstep and cpugen
#               builds have CPU_TRACE dispatch tails), on FINAL's tree
#     audit     $FROG2000/tools/audit.sh and test/audit-r2.sh on the device frogbench
#     oddrom    oddrom.sh on FINAL: files with a strange header or size (patch 0037)
#     latelines latelines.sh on FINAL: lines drawn after the end of the picture (patch 0038)
#     hdmaport  hdmaport.sh on FINAL: HDMA to the sound ports while the SPC700 waits (patch 0039)
#     softreset softreset.sh on FINAL: a reset of the sound chip leaves the volumes alone (patch 0040)
#     hash      hashes.sh BASE FINAL, MIN_ROWS=170 compare.sh (MonsterFarmJump: the known new picture of 0027)
#     genhash   gengate.sh hash GENBASE FINAL, MIN_ROWS=118 compare.sh .gen (GENBASE: the original with the repair of 0039,
#               which spcfuzz.py's random DMA and HDMA to the sound ports meets)
#     lock      MIN_ROWS=169 lockstep.sh REF TR 600 (MonsterFarmJump: video only, first in frame 517)
#     genlock   gengate.sh lock REF TR 600 (MIN_ROWS 118 by default)
#     states    determinism.sh, statecheck.sh, sramexec.sh on FINAL
#     gsujit    gsujit.sh gen, rows and icoh (patch 0026; builds its own check variants), and
#               gsujit.sh strict (both heap placements), tabs, mmap, fail and hash STATEREF FINAL on the final build (mutants: gsujit.sh mut, by hand);
#               only for a build that has the translator
#     m7        m7fuzz.sh on FINAL's tree, 200000 spans, seed 23 (patch 0008)
#   Builds are not made here (README "Builds used by the gates").  Names:
#   BASE=snes9x2005-base GENBASE=snes9x2005-portref FINAL=snes9x2005 REF=snes9x2005-fin-ref
#   TR=snes9x2005-fin-tr (env overrides; FINAL=snes9x2005-<variant> checks a
#   variant, e.g. a mutant).  JOBS as the scripts (default 2 here).
#   Prints one "GATE rc=N" line per gate and exits 1 if any gate failed.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
# the one ROM whose picture 0027 changes on purpose (README "What the merge changed"); a REF or BASE without 0027 differs there
KNOWN_ROM=pl/Games/MonsterFarmJump/MonsterFarmJump
BASE=${BASE:-snes9x2005-base}; GENBASE=${GENBASE:-snes9x2005-portref}; FINAL=${FINAL:-snes9x2005}
# gsujit hash saves and loads states: the original with complete states (patch 0006)
STATEREF=${STATEREF:-snes9x2005-ref6}
REF=${REF:-snes9x2005-fin-ref}; TR=${TR:-snes9x2005-fin-tr}
export JOBS=${JOBS:-2}
unset MIN_ROWS
case $FINAL in snes9x2005) DEV=snes9x2005-frog2000 ;; *) DEV=$FINAL ;; esac
T=$HERE/test
g_dispatch() {
	tree=$TREES/$FINAL
	[ -f "$tree/core.a" ] && cmp -s "$tree/core.a" "$OUT/cores/$FINAL.a" ||
		{ echo "dispatch: $tree is not the tree of $OUT/cores/$FINAL.a (rebuild)"; return 2; }
	if grep -q '^"gen_asm_tabs:' "$tree/source/cpu_gen_asm.c"; then
		X=$X python3 -I "$T/dispcheck2.py" "$tree/source/cpu_gen_asm.c" "$OUT/cores/$FINAL.a"
	else
		python3 -I "$T/dispcheck.py" "$tree/source/cpu_gen_asm.c"
	fi
}
g_cpuship() { case $FINAL in snes9x2005) n=- ;; *) n=${FINAL#snes9x2005-} ;; esac; ASM=ship sh "$T/cpugen.sh" "$n"; }
g_audit() {
	"$FROG2000/tools/audit.sh" "$OUT/bench/device/frogbench-$DEV" && sh "$T/audit-r2.sh" "$OUT/bench/device/frogbench-$DEV"
}
g_hash() {
	sh "$T/hashes.sh" "$BASE" "$FINAL" && KNOWN="$KNOWN_ROM 94679c38cf5fec59" MIN_ROWS=170 sh "$T/compare.sh" "$BASE" "$FINAL"
}
g_genhash() {
	sh "$T/gengate.sh" hash "$GENBASE" "$FINAL" && MIN_ROWS=118 sh "$T/compare.sh" "$GENBASE.gen" "$FINAL.gen"
}
g_lock() { KNOWN="$KNOWN_ROM 517" MIN_ROWS=169 sh "$T/lockstep.sh" "$REF" "$TR" 600; }
g_genlock() { sh "$T/gengate.sh" lock "$REF" "$TR" 600; }
g_gsujit() {
	sh "$T/gsujit.sh" gen "$FINAL" && sh "$T/gsujit.sh" rows && sh "$T/gsujit.sh" icoh 20 && sh "$T/gsujit.sh" strict "$FINAL" &&
		sh "$T/gsujit.sh" tabs "$OUT/bench/device/frogbench-$DEV" && sh "$T/gsujit.sh" mmap "$FINAL" && sh "$T/gsujit.sh" fail "$FINAL" && HEAP=1 sh "$T/gsujit.sh" strict "$FINAL" && sh "$T/gsujit.sh" hash "$STATEREF" "$FINAL"
}
g_m7() {
	tree=$TREES/$FINAL
	[ -f "$tree/core.a" ] && cmp -s "$tree/core.a" "$OUT/cores/$FINAL.a" ||
		{ echo "m7: $tree is not the tree of $OUT/cores/$FINAL.a (rebuild)"; return 2; }
	sh "$T/m7fuzz.sh" "$tree" 200000 23
}
g_oddrom() { sh "$T/oddrom.sh" "$FINAL"; }
g_latelines() { sh "$T/latelines.sh" "$FINAL"; }
g_hdmaport() { sh "$T/hdmaport.sh" "$FINAL"; }
g_softreset() { sh "$T/softreset.sh" "$FINAL"; }
g_states() {
	sh "$T/determinism.sh" "$FINAL" && sh "$T/statecheck.sh" "$FINAL" && sh "$T/sramexec.sh" "$FINAL"
}
[ $# -ge 1 ] || set -- dispatch cpuship audit m7 gsujit oddrom latelines hdmaport softreset hash genhash lock genlock states
for g in "$@"; do
	case $g in dispatch|cpuship|audit|m7|gsujit|oddrom|latelines|hdmaport|softreset|hash|genhash|lock|genlock|states) ;; *) echo "gates.sh: unknown gate $g" >&2; exit 2 ;; esac
done
fail=0; res=
for g in "$@"; do
	echo "=== $(date +%T) $g"
	rc=0; "g_$g" || rc=$?
	echo "=== $g rc=$rc"
	res="$res $g=$rc"; [ $rc = 0 ] || fail=1
done
echo "gates:$res -> $([ $fail = 0 ] && echo PASS || echo FAIL)"
exit $fail
