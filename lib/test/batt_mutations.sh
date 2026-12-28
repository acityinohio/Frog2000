#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/batt_mutations.sh: deliberate breaks of the frog_batt
# start-up (frog_batt.h "Start-up"), each in a private copy of lib
# under $OUT/lib/batt-mut/<name>/lib, tested by that copy's run.sh t_batt
# (native and qemu-mipsel).  Caught = run.sh fails AND the owner test is
# among the failures.  The real tree is never modified.
#   cold_as_warm      the ADC is always taken as warm (no discard window, no
#                     start-up period): the device behaviour (t_batt_coldboot)
#   no_discard        a cold enable discards no conversion (t_batt_coldboot)
#   no_min_time       the start-up may end before 2 s (t_batt_coldboot)
#   no_fast_follow    the display does not follow a step during the start-up
#                     (t_batt_coldboot)
#   seed_in_startup   frog_batt_seed() passes the unsettled value on
#                     (t_batt_init)
#   no_plausible      no plausibility floor for the init value (t_batt_coldboot)
#   no_warm_low_carry a warm start does not carry a LOW run over: LOW flickers
#                     on a return from the player (t_batt_handover)
#   no_end_latch      the start-up's end does not complete a LOW run
#                     (t_batt_coldboot)
#   no_jump           no correction after the start-up (t_batt_coldboot)
#   no_cap            the start-up never ends on its 10 s cap (t_batt_coldboot)
#   warm_noise_startup a warm start whose polls do not agree (ADC noise)
#                     enters the start-up (no LOW carry-over, level forced
#                     OK): the verifier's finding (t_batt_noise)
#   startup_noplaus   an implausible start-up value is shown as a value, not
#                     UNKNOWN (t_batt_coldboot)
#   end_implausible   the 10 s cap adopts an implausible value (t_batt_coldboot)
#   min_end_noplaus   the start-up may end at 2 s on an implausible value
#                     (t_batt_coldboot)
#   jump_up_only      the post-start-up correction only goes up (t_batt_coldboot)
#   end_no_mean       the start-up ends on the shown value (one median), not
#                     the mean since the last step (t_batt_noise)
#   sum_outliers      glitches count in the start-up's mean (t_batt_coldboot)
#   no_step_reset     a step does not restart the stable count: the start-up
#                     may end right after wrong values (t_batt_coldboot)
#   no_trend          the start-up ends at 2 s on samples that still rise (a
#                     gradual settle latches CRITICAL at a full battery;
#                     t_batt_ramp)
#   end_no_recent     after a gradual settle the end takes the mean since the
#                     last step, which began low (t_batt_ramp)
#   boot_not_cold     frog_batt_init_boot() trusts the registers: a running
#                     ADC at the boot's first start is taken as warm
#                     (t_batt_ramp)
#   no_low_min_time   a start-up at LOW or worse may end at 2 s: wrong low
#                     values steady for 4 s latch red (t_batt_coldboot)
#   low_trend_loose   a value at LOW or worse ends on the 1.5 LSB trend rule:
#                     a slow settle latches LOW/CRITICAL (t_batt_ramp)
#   low_shown_ok      the start-up shows an unconfirmed LOW-or-worse value as
#                     an empty white icon, not "?" (t_batt_coldboot)
# Verdict: $OUT/lib/batt-mut/summary.txt ("batt mutations: N/24 caught").
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}

HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
export TC="${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}" FROG2000_WORK="${FROG2000_WORK:-$FROG2000/build/in}"
M=$OUT/lib/batt-mut
NAMES=""
mkdir -p "$M"

# mutate NAME OWNER_TEST: OLD and NEW come from the environment.
mutate() {
	name=$1 owner=$2
	NAMES="$NAMES $name"
	d=$M/$name
	rm -rf "$d"
	mkdir -p "$d/out"
	cp -a "$LIB" "$d/lib"
	echo "$owner" > "$d/owner"
	python3 -I -c '
import os, sys
p, old, new = sys.argv[1], os.environ["OLD"], os.environ["NEW"]
s = open(p).read()
if s.count(old) != 1:
    sys.exit("mutation anchor not found exactly once in " + p)
open(p, "w").write(s.replace(old, new))
' "$d/lib/src/frog_batt.c" || { echo 2 > "$d/rc"; return; }
	diff -u "$LIB/src/frog_batt.c" "$d/lib/src/frog_batt.c" > "$d/mutation.diff"
	( OUT=$d/out "$d/lib/test/run.sh" t_batt > "$d/run.log" 2>&1; echo $? > "$d/rc" ) &
}

OLD='	b->cold = !adc_running();' NEW='	b->cold = 0 && !adc_running();' \
	mutate cold_as_warm t_batt_coldboot
OLD='		if (b->cold && frog_now_us() - t0 < INIT_COLD_DISCARD_US) {' \
NEW='		if (0 && b->cold && frog_now_us() - t0 < INIT_COLD_DISCARD_US) {' \
	mutate no_discard t_batt_coldboot
OLD='#define STARTUP_MIN_US 2000000u' NEW='#define STARTUP_MIN_US 1u' \
	mutate no_min_time t_batt_coldboot
OLD='	if (!b->shown || dist(fast, b->shown) >= STARTUP_STEP_LSB) {' \
NEW='	if (!b->shown) {' \
	mutate no_fast_follow t_batt_coldboot
OLD='	return b->valid && !b->startup ? b->filt_q8 : 0;' NEW='	return b->valid ? b->filt_q8 : 0;' \
	mutate seed_in_startup t_batt_init
OLD='#define PLAUSIBLE_MIN_RAW 150' NEW='#define PLAUSIBLE_MIN_RAW 1' \
	mutate no_plausible t_batt_coldboot
OLD='			 * LOW run carries over on a return from the player */
			if (percent_of(b->filt_q8) <= LOW_PCT)' \
NEW='			 * LOW run carries over on a return from the player */
			if (0)' \
	mutate no_warm_low_carry t_batt_handover
OLD='	b->low_count = percent_of(b->filt_q8) <= LOW_PCT ? LOW_SAMPLES - 1 : 0;
	update_display(b, now_us, 1);
}' NEW='	b->low_count = 0;
	update_display(b, now_us, 1);
}' \
	mutate no_end_latch t_batt_coldboot
OLD='#define JUMP_LSB 8' NEW='#define JUMP_LSB 200' \
	mutate no_jump t_batt_coldboot
OLD='	if (now_us - b->startup_t0_us >= STARTUP_MAX_US) {' NEW='	if (0) {' \
	mutate no_cap t_batt_coldboot
OLD='		if (!b->cold && b->valid) {' \
NEW='		if (!b->cold && b->valid && b->n_acked <= INIT_WINDOW) {' \
	mutate warm_noise_startup t_batt_noise
OLD='	b->valid = plausible(raw);' NEW='	b->valid = 1;' \
	mutate startup_noplaus t_batt_coldboot
OLD='	if (!plausible((int)((v + 128) >> 8))) {' NEW='	if (0) {' \
	mutate end_implausible t_batt_coldboot
OLD='		    plausible((int)((v + 128) >> 8)) &&' \
NEW='		    1 &&' \
	mutate min_end_noplaus t_batt_coldboot
OLD='		    dist(med << 8, (int)b->filt_q8) >= JUMP_LSB << 8) {' \
NEW='		    (med << 8) - (int)b->filt_q8 >= JUMP_LSB << 8) {' \
	mutate jump_up_only t_batt_coldboot
OLD='	if (!b->sum_n)
		return' NEW='	if (1)
		return' \
	mutate end_no_mean t_batt_noise
OLD='		if (dist(raw, b->shown) < STARTUP_STEP_LSB) {
			b->sum += raw;' NEW='		if (1) {
			b->sum += raw;' \
	mutate sum_outliers t_batt_coldboot
OLD='	b->low_count = 0;
	b->stable = 0;
}' NEW='	b->low_count = 0;
}' \
	mutate no_step_reset t_batt_coldboot
OLD='		    !ring_trending(b, low ? STARTUP_TREND_LOW_HALF_LSB : STARTUP_TREND_HALF_LSB))' \
NEW='		    (ring_trending(b, 3) || 1))' \
	mutate no_trend t_batt_ramp
OLD='		    !ring_trending(b, low ? STARTUP_TREND_LOW_HALF_LSB : STARTUP_TREND_HALF_LSB))' \
NEW='		    !ring_trending(b, STARTUP_TREND_HALF_LSB))' \
	mutate low_trend_loose t_batt_ramp
OLD='		if ((rv > v ? rv - v : v - rv) > 384u)' NEW='		if (0)' \
	mutate end_no_recent t_batt_ramp
OLD='	if (boot)
		b->cold = 1;' NEW='	(void)boot;' \
	mutate boot_not_cold t_batt_ramp
OLD='#define STARTUP_LOW_MIN_US 5000000u' NEW='#define STARTUP_LOW_MIN_US 2000000u' \
	mutate no_low_min_time t_batt_coldboot
OLD='	b->level = b->valid && b->percent > LOW_PCT ? FROG_BATT_OK : FROG_BATT_UNKNOWN;' \
NEW='	b->level = b->valid ? FROG_BATT_OK : FROG_BATT_UNKNOWN;' \
	mutate low_shown_ok t_batt_coldboot
wait

caught=0 n=0
: > "$M/summary.txt.tmp"
for name in $NAMES; do
	d=$M/$name
	n=$((n + 1))
	rc=$(cat "$d/rc" 2>/dev/null || echo "?")
	owner=$(cat "$d/owner")
	fails=$(grep -hE "^FAIL t_[a-z0-9_]+$" "$d/run.log" 2>/dev/null | sort | uniq -c | tr -s ' ' | tr '\n' ';')
	if [ "$rc" != 0 ] && [ "$rc" != 2 ] && grep -q "^FAIL $owner\$" "$d/run.log"; then
		v=CAUGHT
		caught=$((caught + 1))
	else
		v=MISSED
	fi
	{
		echo "$v $name (run.sh rc=$rc, owner $owner; failing tests:$fails)"
		sed 's/^/    /' "$d/mutation.diff" 2>/dev/null
		grep -hE "^FAIL $owner .*:[0-9]+: " "$d/run.log" 2>/dev/null | head -3 | sed 's/^/    | /'
	} >> "$M/summary.txt.tmp"
done
echo "batt mutations: $caught/$n caught" >> "$M/summary.txt.tmp"
mv -f "$M/summary.txt.tmp" "$M/summary.txt"
cat "$M/summary.txt"
[ "$caught" = "$n" ]
