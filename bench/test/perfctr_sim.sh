#!/bin/sh
# SPDX-License-Identifier: MIT
#
# bench/test/perfctr_sim.sh: perfctr.c (device frogbench only) against
# a simulated CP0 under qemu-user.  It checks:
#   1. off by default: frog_perf_start(0) without FROGBENCH_PERF=1 makes no
#      CP0 access at all, and the job runs on;
#   2. FROGBENCH_PERF=1 or --cfgmirror turns it on (cp0 line, 10 frames,
#      the Config mirror applied and restored);
#   3. whichever kind of CP0 access (mfc0/mtc0 of one register and select)
#      the CPU refuses, the probe meets it first, under the trap guard: the
#      job prints "cp0 unavailable (trap at probe step N", exits 0, and no
#      report, sweep or counter follows.  ("pref 30" is the real instruction
#      under qemu-user and cannot be made to trap here.)
# Exit 0 when all pass.  Work files in $OUT/bench/test/perfctr-sim (deleted
# on success).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
BENCH=$(cd "$HERE/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
QEMU=${FROG2000_QEMU_USER:-$FROG2000/build/in/qemu-user/inst/bin/qemu-mipsel}
W=$OUT/bench/test/perfctr-sim
rm -rf "$W"; mkdir -p "$W"
${X}gcc -O2 -EL -march=mips32 -mabi=32 -msoft-float -std=c11 -Wall -Wextra -DPERFCTR_SIM \
	-static -no-pie "${PERFCTR_SRC:-$BENCH/perfctr.c}" "$HERE/perfctr_sim.c" -o "$W/sim" 2> "$W/cc.log" ||
	{ cat "$W/cc.log"; exit 1; }
if grep -v "linking abicalls" "$W/cc.log" | grep -q "warning:"; then cat "$W/cc.log"; exit 1; fi
fail=0
ok() { echo "  ok   $1"; }
bad() { echo "  FAIL $1"; fail=1; }
run() { # NAME ENV MODE [TRAP_AT]
	n=$1; e=$2; shift 2
	if env $e "$QEMU" -cpu 24Kc "$W/sim" "$@" > "$W/$n.out" 2>&1; then rc=0; else rc=$?; fi
	echo "$rc" > "$W/$n.rc"
}
# 1. default off
run off "FROGBENCH_PERF=" 0
if [ "$(cat "$W/off.rc")" = 0 ] && grep -q "^sim cp0_accesses=0 " "$W/off.out" && ! grep -q "^cp0" "$W/off.out"; then
	ok "default: no CP0 access, no report"
else bad "default: $(tr '\n' ' ' < "$W/off.out")"; fi
run off0 "FROGBENCH_PERF=0" 0
grep -q "^sim cp0_accesses=0 " "$W/off0.out" && ok "FROGBENCH_PERF=0: off" || bad "FROGBENCH_PERF=0: $(tail -n 1 "$W/off0.out")"
# 2. on
run on "FROGBENCH_PERF=1" 0
if grep -q "^cp0 prid=0x00019300 config0=0x80000483 config1=0x80d96c9e config2=0x80000000 config3=0x00000000 config7=0x12345678" "$W/on.out" &&
   grep -q "^perf_window frames=10 " "$W/on.out" && grep -q "^pref30 " "$W/on.out" && grep -q "^pcsweep kernel=imiss" "$W/on.out"; then
	ok "FROGBENCH_PERF=1: report, sweep, pref30, 10 frames"
else bad "FROGBENCH_PERF=1: $(head -c 400 "$W/on.out")"; fi
run mirror "FROGBENCH_PERF=" 1
if grep -q "^cfg_mirror applied config0=0x80000483 stock=0x86230483 restored=1" "$W/mirror.out" &&
   grep -q "cfg_after=0x80000483 cfg_writes=2$" "$W/mirror.out"; then
	ok "--cfgmirror: on without FROGBENCH_PERF, mirror applied and restored"
else bad "--cfgmirror: $(tail -n 2 "$W/mirror.out" | tr '\n' ' ')"; fi
# 3. every kind of CP0 access a full run uses, made to trap every time
kinds=$(sed -n 's/^sim kinds=//p' "$W/on.out" | tr ',' ' ')
nk=0
f0=$fail
for k in $kinds; do
	nk=$((nk + 1))
	run "trap-$k" "FROGBENCH_PERF=1" 0 "$k"
	if [ "$(cat "$W/trap-$k.rc")" != 0 ]; then
		bad "$k traps: the job died (rc $(cat "$W/trap-$k.rc")): $(tail -n 1 "$W/trap-$k.out")"
	elif ! grep -q "^cp0 unavailable (trap at probe step" "$W/trap-$k.out"; then
		bad "$k traps: not caught by the probe: $(head -n 1 "$W/trap-$k.out")"
	elif grep -q "^perf_\|^pcsweep\|^pref30" "$W/trap-$k.out"; then
		bad "$k traps: perfctr ran on after the trap"
	fi
done
if [ "$nk" -ge 12 ] && [ "$fail" = "$f0" ]; then ok "each of the $nk kinds of CP0 access ($kinds) is met first under the guard: when it traps, the job runs on"
elif [ "$nk" -lt 12 ]; then bad "only $nk kinds of CP0 access seen in a full run"; fi
if [ "$fail" = 0 ]; then echo "perfctr_sim: PASS"; rm -rf "$W"; else echo "perfctr_sim: FAIL (work files in $W)"; fi
exit $fail
