#!/bin/bash
# SPDX-License-Identifier: MIT
# trace.sh ARCHIVE_NAME PLAYER.debug "KEY:START:FRAMES:PERIOD:TOTAL ...": units and traces for lopt2 in $RT/lay (../retrain/env.sh:
# RT, JOBS_TSV; J jobs at once).  $OUT/cores/ARCHIVE_NAME.{a,order} must be the core linked in PLAYER.debug.  SKIPTR=1: units only.
. "$(dirname "$0")/../retrain/env.sh"
set -eu
NAME=$1; DEVBIN=$2; I=$C/layout/icopt; V=$RT/lay; A=$OUT/cores/$NAME.a; mkdir -p $V/tr
plug $I/tbtrace.c; F="$(core_flags O2)"
${X}gcc $F -std=c11 -I"$LRINC" -I"$FROG2000/lib/include" -DFROGBENCH_CORE_ID="\"snes9x2005\"" -c "$FROG2000/bench/frogbench.c" -o "$V/frogbench.o"
${X}g++ $F -std=c++17 -c "$FROG2000/player/oom.cpp" -o "$V/oom.o"
${X}gcc -O2 -c "$I/nommusim.c" -o "$V/nommusim.o"; ${X}g++ -O2 -c "$I/nommusimxx.cpp" -o "$V/nommusimxx.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,-Map="$V/bin0.map" -Wl,--section-ordering-file=${A%.a}.order -o "$V/bin0" \
	"$V/frogbench.o" "$V/oom.o" "$V/nommusimxx.o" "$V/nommusim.o" "$A" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm \
	-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free 2>&1 | grep -v 'non-abicalls' || true
CORE=snes9x2005 X=$X python3 -I $I/units.py $V/bin0.map $A $FROG2000/tools/layout/mapunits.py > $V/units-core.txt
python3 -I $FROG2000/tools/layout/mapunits.py $V/bin0.map > $V/units0.txt
A0=$(${X}nm $V/bin0 | awk '$3=="retro_run"{print $1}'); export V A0
one() { IFS=: read K ST NN PE TO < <(echo $1); job $K; T=$V/tmp-$K; mkdir -p $T; cd $T
 eval "nice -n 19 env -i setarch -R $QEMU -cpu 24Kc -plugin \"$RT/bin/libtbtrace.so,frame_pc=$A0,start=$((WU+ST)),n=$NN,period=$PE,total=$TO,out=$V/tr/$K.tr\" $V/bin0 \"$ROM\" --warmup=$WU --frames=$((ST+TO)) --nohash $XA" > /dev/null 2>&1
 cd $V; rmdir $T; ls -l tr/$K.tr | awk '{print $5,$9}'; }
export -f one job
[ "${SKIPTR:-0}" = 1 ] || printf '%s\n' $3 | xargs -P${J:-2} -I{} bash -c 'one {}'
R=$(python3 -I $D/jitrange.py $V/tr/*.tr); echo "jit range: ${R:-none}"
if [ -n "$R" ]; then export JIT=1 JITLO=${R% *} JITHI=${R#* }; fi
X=$X python3 -I $I/fixed.py $V/units-core.txt $V/units0.txt $V/bin0 $V/fixed.off $DEVBIN > $V/units.txt
RTX=$X python3 -I $D/jitfix.py $V/units.txt $V/fixed.off $DEVBIN
