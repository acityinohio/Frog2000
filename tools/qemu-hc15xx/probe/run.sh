#!/bin/sh
# SPDX-License-Identifier: MIT
#
# probe/run.sh: validates the hc15xx qemu-user CPU model (and shows how the
# stock 24Kc and 4Km models differ).  Needs build.sh to have run.
#   1. probe (probe.c + insns.S): every listed instruction traps or computes
#      what the model must do; run on hc15xx, 24Kc and 4Km.
#   2. rotr_t.S: rotr executes as srl on hc15xx
#      (00123456), as a rotate on 24Kc (78123456).
#   3. seqs_test.c + seqs_asm.S: the HC15xx idioms
#      (ext/ins sequences replacing wsbh/rotr/seb) run on hc15xx with no
#      mismatch; 4Km cannot run them (SIGILL on ext/ins).
#   4. mixup.c: what the console's processor does behind ext and ins: hc15xx
#      does it in the cases in which the rule of the console says so (+), but
#      for those with a jump between (*); 24Kc never.  The plugin
#      plugins/mixup.c names all of them and four that nobody has measured (?),
#      with the register and how long before it was written, and no other.
#   5. clock.c: -fixed-realtime 0 and QEMU_FIXED_REALTIME=N pin time(),
#      gettimeofday and CLOCK_REALTIME(_COARSE) and leave CLOCK_MONOTONIC
#      running; without them the host clock is seen; -step-clock NS and
#      QEMU_STEP_CLOCK=NS make CLOCK_MONOTONIC start at 1 s and advance NS
#      per read (a 2 ms wait takes 2 ms / NS reads); qemu-mipsel-gate pins
#      0 and steps 1000 ns.
#   6. jit.c under plugins/icoh.c: flushed JIT code gives no violation;
#      unflushed or patched-in-place code gives violations attributed to the
#      writing store (in emit()); a flushed, never executed seb is counted
#      as forbidden_flushed=1, and so is an ext with an instruction behind it
#      that could get a wrong register, also if that one is made and
#      flushed later; count=emit:ADDR counts emit()'s calls
#      (3 stores of code, 4 with the patch or the seb, 5 with the ext).
# Exit status 0 iff every check passes.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
X=$TC/bin/mipsel-unknown-linux-uclibc-
Q=${QEMU_HC15XX:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel}
EXP=$HERE
B=$OUT/qemu-hc15xx/probe; mkdir -p "$B"
CF="-O2 -EL -march=mips32 -mabi=32 -msoft-float -std=c11 -Wall -Wextra"
LF="-static -no-pie"
${X}gcc $CF $LF -o "$B/probe" "$HERE/probe.c" "$HERE/insns.S"
${X}gcc $CF $LF -o "$B/rotr_t" "$EXP/rotr_m.c" "$EXP/rotr_t.S"
${X}gcc $CF $LF -o "$B/seqs_test" "$EXP/seqs_test.c" "$EXP/seqs_asm.S"
${X}gcc $CF $LF -o "$B/mixup" "$HERE/mixup.c"
${X}gcc $CF $LF -o "$B/clock" "$HERE/clock.c"
${X}gcc $CF $LF -o "$B/jit" "$HERE/jit.c"

fail=0
check() { # description command...
	d=$1; shift
	if "$@"; then echo "PASS $d"; else echo "FAIL $d"; fail=1; fi
}
for cpu in hc15xx 24Kc 4Km; do
	"$Q" -cpu "$cpu" "$B/probe" "$cpu" > "$B/probe-$cpu.txt" 2>&1 && r=0 || r=$?
	sed 's/^/  /' "$B/probe-$cpu.txt"
	check "probe $cpu" [ "$r" = 0 ]
done
r=$("$Q" -cpu hc15xx "$B/rotr_t")
check "rotr_t hc15xx: $r" [ "$r" = "rotr(0x12345678,8)=00123456" ]
r=$("$Q" -cpu 24Kc "$B/rotr_t")
check "rotr_t 24Kc: $r" [ "$r" = "rotr(0x12345678,8)=78123456" ]
r=$("$Q" -cpu hc15xx "$B/seqs_test" 2>&1) || true
check "seqs_test hc15xx: $r" [ "$r" = "sequence mismatches: 0" ]
"$Q" -cpu 4Km "$B/seqs_test" >/dev/null 2>&1 && r=ran || r=trapped
check "seqs_test 4Km traps (ext/ins absent): $r" [ "$r" = trapped ]

# 4. the instruction behind an ext or ins
r=$("$Q" -cpu hc15xx "$B/mixup") || r="$r $?"
n=$(grep -c '^[[:space:]]*TRY("+' "$HERE/mixup.c")
check "mixup hc15xx:$r" [ "$(echo "$r" | tr ' ' '\n' | grep -c '^+')$(echo "$r" | sed 's/ +[^ ]*//g')" = "$n ." ]
r=$("$Q" -cpu 24Kc "$B/mixup") || r="$r $?"
check "mixup 24Kc:$r" [ "$r" = " ." ]
"$Q" -cpu 24Kc -plugin "$OUT/qemu-hc15xx/inst/lib/libmixup.so" -d plugin -D "$B/mixup.log" "$B/mixup" >/dev/null || true
sed -n 's/^mixup_at .* reg=\([0-9]*\) since=\([0-9]*\) load=\(.\)$/\1 \2 \3/p' "$B/mixup.log" > "$B/mixup.got"
sed -n 's/^.*);[[:space:]]*\/\/ \([0-9]* [0-9]* [01]\)$/\1/p' "$HERE/mixup.c" > "$B/mixup.want"
r=$(sed -n 's/^mixup .*places=//p' "$B/mixup.log")
n=$(grep -c '^[[:space:]]*TRY("[+*?]' "$HERE/mixup.c")
check "mixup plugin: ${r:-no} places of $n, each the right one" \
	[ "$r $(cksum < "$B/mixup.got")" = "$n $(cksum < "$B/mixup.want")" ]

# 5. fixed guest wall clock, stepped monotonic clock
W0="time=0 gettimeofday=0.000000 realtime=0 coarse=0 monotonic_ok=1"
r=$("$Q" -cpu hc15xx -fixed-realtime 0 "$B/clock" | head -1)
check "clock -fixed-realtime 0: $r" [ "$r" = "$W0" ]
r=$(QEMU_FIXED_REALTIME=1796990400 "$Q" -cpu 24Kc "$B/clock" | head -1)
check "clock QEMU_FIXED_REALTIME=1796990400: $r" [ "$r" = \
	"time=1796990400 gettimeofday=1796990400.000000 realtime=1796990400 coarse=1796990400 monotonic_ok=1" ]
r=$("$Q" -cpu hc15xx "$B/clock" | head -1); now=$(date +%s)
t=$(echo "$r" | sed -n 's/^time=\([0-9]*\) .*/\1/p')
ok=0; [ "${t:-0}" -ge $((now - 5)) ] && [ "${t:-0}" -le "$now" ] && ok=1
check "clock unpinned follows the host: $r" [ $ok = 1 ]
r=$("$Q" -cpu hc15xx -step-clock 1000 "$B/clock" | tail -1)
check "clock -step-clock 1000: $r" [ "$r" = "mono0=1.000000000 mono1=1.002000000 reads=2000" ]
r=$(QEMU_STEP_CLOCK=250000 "$Q" -cpu 24Kc "$B/clock" | tail -1)
check "clock QEMU_STEP_CLOCK=250000: $r" [ "$r" = "mono0=1.000000000 mono1=1.002000000 reads=8" ]
r=$("$Q" -cpu hc15xx "$B/clock" | tail -1)
case $r in "mono0=1.000000000 "*) ok=0 ;; mono0=*) ok=1 ;; *) ok=0 ;; esac
check "clock unstepped follows the host: $r" [ $ok = 1 ]
r=$("$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate" -cpu hc15xx "$B/clock" | tr '\n' ' ')
check "clock via qemu-mipsel-gate: $r" \
	[ "$r" = "$W0 mono0=1.000000000 mono1=1.002000000 reads=2000 " ]

# 6. icoh plugin
P=$OUT/qemu-hc15xx/inst/lib/libicoh.so
emit=$(${X}nm "$B/jit" | awk '$3 == "emit" { print $1 }')
for mode in flush noflush patch forbidden mixup mixuplate; do
	"$Q" -cpu hc15xx -plugin "$P,count=emit:0x$emit" -d plugin -D "$B/jit-$mode.icoh" \
		"$B/jit" "$mode" > "$B/jit-$mode.out"
	sum=$(sed -n 's/^icoh //p' "$B/jit-$mode.icoh")
	ne=$(sed -n 's/^icoh_count emit=//p' "$B/jit-$mode.icoh")
	v=$(echo "$sum" | sed -n 's/.*violations=\([0-9]*\).*/\1/p')
	f=$(echo "$sum" | sed -n 's/.*forbidden_flushed=\([0-9]*\).*/\1/p')
	# every writer must be a store inside emit() (within 64 bytes of it)
	wbad=$(awk -v e=$((0x$emit)) '/^icoh_writer/ { split($2, a, "="); p = strtonum("0x" a[2]);
		if (p < e || p >= e + 64) n++ } END { print n + 0 }' "$B/jit-$mode.icoh")
	ret=$(cat "$B/jit-$mode.out")
	ok=0
	case $mode in
	flush) [ "$v" = 0 ] && [ "$f" = 0 ] && [ "$ne" = 3 ] && ok=1 ;;
	noflush) [ "${v:-0}" -ge 1 ] && [ "$wbad" = 0 ] && [ "$f" = 0 ] && [ "$ne" = 3 ] && ok=1 ;;
	patch) [ "${v:-0}" -ge 1 ] && [ "$wbad" = 0 ] && [ "$ret" = "jit patch ret=42,7" ] &&
		[ "$ne" = 4 ] && ok=1 ;;
	forbidden) [ "$v" = 0 ] && [ "$f" = 1 ] && grep -q '^icoh_forbidden seb ' "$B/jit-$mode.icoh" &&
		[ "$ne" = 4 ] && ok=1 ;;
	mixup|mixuplate) [ "$v" = 0 ] && [ "$f" = 1 ] && grep -q '^icoh_forbidden mixup ' "$B/jit-$mode.icoh" &&
		[ "$ne" = 5 ] && ok=1 ;;
	esac
	check "icoh $mode: $ret; $sum; emit calls=$ne; writers outside emit()=$wbad" [ $ok = 1 ]
done
exit $fail
