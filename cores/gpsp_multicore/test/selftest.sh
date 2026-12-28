#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/selftest.sh [all]
#   Checks the GBA gate tooling itself (needs build.sh BASELINE=1 and
#   tools/qemu-hc15xx/build.sh):
#     1. reproducible baseline: test/hashes.sh gpsp_multicore-base, run from
#        an empty cwd with a different host environment (TZ, locale, a large
#        extra variable), equals the recorded test/baseline/
#        gpsp_multicore-base.tsv in every column (hashes, results, status,
#        forbidden counts, icoh classes and stub counts, flush counters) and
#        uses the same ROM files.  The one number left out is the count of
#        the jit-patcher icoh class (column 10): the memop patcher rewrites
#        a jal in place, and how often qemu then sees a stale translated
#        word depends on the memory layout (most likely where the JIT
#        caches land), which moves with the length of the --system/--save
#        run directory path.  On
#        gate/memib the same driver and qemu give 6985767 (the recorded
#        value) under a run dir as long as $OUT/gba/hashes/
#        gpsp_multicore-base, 6985770 under $OUT/gba/selftest/base and
#        6985772 under a path 6 characters longer; repeated runs under one
#        path agree.  gate.sh step 6 does not compare icoh counts for the
#        same reason; the class itself (jit-patcher>TARGET) must match;
#     2. device parity: the base frogbench under qemu-mipsel-gate prints
#        the hashes the SF2000 printed for frog2k's shipped core (identical
#        objects: build.sh BASELINE=1) and the same window
#        (test/baseline/device-base.txt: tigermoth and voxelburg, --warmup=300 --frames=1200), so the pinned
#        clock reproduces the device's splash;
#     3. r2audit positive control: an object holding each instruction the
#        HC15xx cannot execute fails with one finding per instruction; one
#        holding only ext/ins and R1 code passes;
#     4. qcost reproducibility: two test/qcost.sh runs of the base give
#        identical rows, equal to test/baseline/gpsp_multicore-base.cost.tsv.
#        The cost also moves with the lengths of the guest's run directory
#        and of the binary's resolved path; qcost.sh pins both to the
#        lengths of a default-OUT run (QCOST_PATHLEN, QCOST_EXELEN; it
#        copies the binary), so this holds under any FROG2000_OUT and
#        wherever the frogbench binary is.  Step
#        1 runs test/hashes.sh, whose run directory is under $OUT, which is
#        why it leaves out the jit-patcher count;
#     5. with "all": test/mutate.sh (every mutation must fail the gate).
#   Exit 0 iff all pass.  Work files in $OUT/gba/selftest.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/test
. "$HERE/../common.sh"
S=$OUT/gba/selftest; mkdir -p "$S"
exec 9>"$S.lock"
flock -n 9 || { echo "selftest.sh: another selftest is running" >&2; exit 2; }
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
GBAROMS=${GBAROMS:-$FROG2000/build/roms/gba}
rc=0
pass() { echo "PASS $*"; }
fail() { echo "FAIL $*"; rc=1; }

echo "== 1. baseline reproducible (all columns)"
rm -rf "$S/cwd"; mkdir -p "$S/cwd"
big=$(head -c 3000 /dev/zero | tr '\0' x)
(cd "$S/cwd" && env TZ=Pacific/Kiritimati LC_ALL=C SELFTEST_PAD="$big" \
	"$T/hashes.sh" gpsp_multicore-base "$S/base") > "$S/base.log" 2>&1 || true
# column 10 with the jit-patcher count dropped (see above); everything else as is
nocount() { [ -f "$1" ] && gawk -F'\t' -v OFS='\t' '{ $10 = gensub(/(jit-patcher>[^:;]*):[0-9]+/, "\\1", "g", $10); print }' "$1"; }
nocount "$S/base/hashes.tsv" > "$S/base.cmp" || :
nocount "$T/baseline/gpsp_multicore-base.tsv" > "$S/ref.cmp"
if [ -s "$S/base.cmp" ] && cmp -s "$S/base.cmp" "$S/ref.cmp" &&
   cmp -s "$S/base/roms.sha256" "$T/baseline/gpsp_multicore-base.roms.sha256"; then
	pass "$(($(wc -l < "$S/base/hashes.tsv") - 1)) rows equal to the recorded baseline (jit-patcher counts not compared)"
	diff "$T/baseline/gpsp_multicore-base.tsv" "$S/base/hashes.tsv" | grep '^>' | cut -f1,2,10 | sed 's/^> /  info, jit-patcher count differs: /' || true
else
	diff "$S/ref.cmp" "$S/base.cmp" | head -20 || true
	fail "fresh base run differs from test/baseline/gpsp_multicore-base.tsv (log $S/base.log)"
fi
[ -z "$(ls -A "$S/cwd")" ] && pass "nothing written to the cwd" || fail "files left in the cwd: $(ls -A "$S/cwd")"

echo "== 2. device parity"
DEV=$T/baseline/device-base.txt
for k in tigermoth-20210617-jamedition voxelburg_jam; do
	# the job that ran frog2k's shipped core (= gpsp_multicore-base) on it
	want=$(sed -n "s/^$k //p" "$DEV")
	d=$S/dev-$k; rm -rf "$d"; mkdir -p "$d"
	got=$(cd "$d" && "$QG" -cpu hc15xx "$OUT/bench/qemu/frogbench-gpsp_multicore-base" "$GBAROMS/$k.gba" \
		--warmup=300 --frames=1200 --system="$d" --save="$d" 2>/dev/null | sed -n 's/^hash=v2 //p')
	rm -rf "$d"
	if [ -n "$want" ] && [ "$got" = "$want" ]; then pass "$k: $got"
	else fail "$k: qemu '$got', device '$want'"; fi
done

echo "== 3. r2audit positive control"
cat > "$S/bad.S" <<'E'
	.set noreorder
	.text
f:	seb $2, $4
	seh $2, $4
	wsbh $2, $4
	rotr $2, $4, 8
	rotrv $2, $4, $5
	synci 0($4)
	rdhwr $3, $29
	di
	ei
	jr.hb $31
	add.s $f0, $f2, $f4
	lwc1 $f0, 0($4)
	.word 0x7c000003
	ext $2, $4, 3, 5
	ins $2, $4, 3, 5
	jr $31
	nop
E
printf '\t.set noreorder\n\t.text\ng:\text $2, $4, 3, 5\n\tins $2, $4, 3, 5\n\tsrl $2, $4, 8\n\tjr $31\n\tnop\n' > "$S/good.S"
"${X}gcc" -c -mips32r2 -mhard-float -EL "$S/bad.S" -o "$S/bad.o"
"${X}gcc" -c -mips32r2 -msoft-float -EL "$S/good.S" -o "$S/good.o"
o=$("$T/r2audit.sh" "$S/bad.o" || true); echo "$o" | head -1
case $o in *"ext=1 ins=1 bad=13"*) pass "r2audit finds all 13" ;; *) fail "r2audit on bad.o: $o" ;; esac
"$T/r2audit.sh" "$S/good.o" && pass "r2audit accepts ext/ins" || fail "r2audit rejects good.o"

echo "== 4. qcost reproducible"
rm -f "$S/cost1.tsv" "$S/cost2.tsv"
COST_TSV=$S/cost1.tsv "$T/qcost.sh" gpsp_multicore-base > /dev/null
COST_TSV=$S/cost2.tsv "$T/qcost.sh" gpsp_multicore-base > /dev/null
if cmp -s "$S/cost1.tsv" "$S/cost2.tsv"; then pass "two qcost runs identical"; cat "$S/cost1.tsv"
else diff "$S/cost1.tsv" "$S/cost2.tsv" || true; fail "qcost runs differ"; fi
if [ -f "$T/baseline/gpsp_multicore-base.cost.tsv" ]; then
	cmp -s "$S/cost1.tsv" "$T/baseline/gpsp_multicore-base.cost.tsv" &&
		pass "qcost equals test/baseline/gpsp_multicore-base.cost.tsv" ||
		fail "qcost differs from test/baseline/gpsp_multicore-base.cost.tsv"
fi

if [ "${1:-}" = all ]; then
	echo "== 5. mutations"
	"$T/mutate.sh" || rc=1
fi
[ $rc = 0 ] && echo "SELFTEST PASS" || echo "SELFTEST FAIL"
exit $rc
