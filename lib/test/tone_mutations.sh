#!/bin/sh
# SPDX-License-Identifier: MIT
#
# lib/test/tone_mutations.sh: mistakes made on purpose in the change from 32 kHz to the driver's rate
# (frog_resample.h, frog_rs_set_tone), each in a private copy of lib under $OUT/lib/tone-mut/<name>/lib,
# tested by that copy's sndtest.sh.  Caught = it fails with a check of "tone".  The real tree is never modified.
#   place_mirror   the weights of the place on the other side of the middle
#   place_coarse   8 places instead of 128
#   not_rounded    cut off instead of rounded: a constant part of its own
#   no_ends        a loud edge turns over instead of staying at the largest number
#   order          the eight inputs begin one too late: the newest is the oldest
#   room_minus     one output more than there is room for
#   place_lost     each input starts at its own place again: another rate
#   no_seed        a constant input begins with a step
#   held_lost      what the filter for the constant part holds is not kept
#   weight_wrong   one number of the table, 1/160 of the whole
#   not_cleared    the inputs from before are still there after a start
#   always_lines   the table is ignored
# Verdict: $OUT/lib/tone-mut/summary.txt ("tone mutations: N/12 caught").
set -u
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
LIB=$(cd "$(dirname "$0")/.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
M=$OUT/lib/tone-mut
rm -rf "$M"
mkdir -p "$M"
NAMES=""

# mutate NAME FILE: OLD and NEW come from the environment
mutate() {
	NAMES="$NAMES $1"
	mkdir -p "$M/$1"
	cp -a "$LIB" "$M/$1/lib"
	python3 -I -c '
import os, sys
p, old, new = sys.argv[1], os.environ["OLD"], os.environ["NEW"]
s = open(p).read()
if s.count(old) != 1:
    sys.exit("the place of the mutation is not there exactly once in " + p)
open(p, "w").write(s.replace(old, new))
' "$M/$1/lib/src/$2" || { echo 2 > "$M/$1/rc"; return; }
	( sh "$M/$1/lib/test/sndtest.sh" > "$M/$1/run.log" 2>&1; echo $? > "$M/$1/rc" ) &
}

# the copy without a mistake passes
OLD='/* the same as below with a table of weights */' NEW='/* the same as below, with a table of weights */' mutate none frog_resample.c
OLD='r->tone[p >> 9]' NEW='r->tone[127u - (p >> 9)]' mutate place_mirror frog_resample.c
OLD='r->tone[p >> 9]' NEW='r->tone[(p >> 9 & ~15u) + 8u]' mutate place_coarse frog_resample.c
OLD='int32_t t = 8192 + h[0]' NEW='int32_t t = h[0]' mutate not_rounded frog_resample.c
OLD='(int16_t)(t > 32767 ? 32767 : t < -32768 ? -32768 : t)' NEW='(int16_t)t' mutate no_ends frog_resample.c
OLD='h = r->last + r->at; ' NEW='h = r->last + ((r->at + 1u) & 7u); ' mutate order frog_resample.c
OLD='n + (0x10000u - p + step - 1u) / step > cap)' NEW='n + (0x10000u - p + step - 1u) / step > cap + 1u)' mutate room_minus frog_resample.c
OLD='		phase = p - 0x10000u;
	}
	r->phase = phase;
	if (used)' NEW='		phase = 0;
	}
	r->phase = phase;
	if (used)' mutate place_lost frog_resample.c
OLD='		r->dc_x1 = ((int32_t)stereo[0] + (int32_t)stereo[1]) >> 1; /* starts at exact zero */' NEW='' mutate no_seed frog_resample.c
OLD='	*acc = a;' NEW='	*acc = 0;' mutate held_lost frog_resample.c
python3 -I -c '
import re, sys
row = re.findall(r"^\t\{ .* \},$", open(sys.argv[1]).read(), re.M)[20]
v = [int(x) for x in row.strip("\t{ },").split(",")]
v[2] += 100
print(row)
print("\t{ %s }," % ", ".join(map(str, v)))' "$LIB/src/frog_tone.c" > "$M/row"
OLD=$(sed -n 1p "$M/row") NEW=$(sed -n 2p "$M/row") mutate weight_wrong frog_tone.c
OLD='	memset(r->last, 0, sizeof(r->last));' NEW='' mutate not_cleared frog_resample.c
OLD='	if (r->tone)
		return' NEW='	if (r->tone && !r->step)
		return' mutate always_lines frog_resample.c
wait

for name in $NAMES; do
	rc=$(cat "$M/$name/rc" 2>/dev/null)
	first=$(grep -m1 "^FAIL .*\[tone\]" "$M/$name/run.log" 2>/dev/null)
	if [ "$name" = none ]; then
		[ "$rc" = 0 ] || echo "the copy without a mistake fails: $M/none/run.log"
		continue
	fi
	if [ "$rc" = 1 ] && [ -n "$first" ]; then v=CAUGHT; else v=MISSED; fi
	echo "$v $name (rc=$rc): $first" | sed "s,$M/[a-z_]*/lib/,,"
done | tee "$M/list.txt"
n=$(grep -c . "$M/list.txt") caught=$(grep -c "^CAUGHT" "$M/list.txt")
echo "tone mutations: $caught/$n caught" | tee "$M/summary.txt"
[ "$n" = 12 ] && [ "$caught" = 12 ]
