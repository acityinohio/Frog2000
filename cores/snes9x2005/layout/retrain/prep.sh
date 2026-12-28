#!/bin/bash
# SPDX-License-Identifier: MIT
# prep.sh NAME DEVBIN: units, device offsets and traces for lopt2 (steps 1-3 of layout/icopt/mkicorder.sh, with the scratch tree).
# -> lay/{bin0,units.txt,dev.off,tr/*.tr}.  Traces: 12 single frames per workload spread over the measured run.
. "$(dirname "$0")/env.sh"
set -eu
NAME=$1; DEVBIN=$2; I=$C/layout/icopt; W=$RT/lay; A=$OUT/cores/$NAME.a
plug $I/tbtrace.c; F="$(core_flags O2)"
build_lrc > /dev/null
${X}gcc $F -std=c11 -I"$LRINC" -I"$FROG2000/lib/include" -DFROGBENCH_CORE_ID="\"snes9x2005\"" -c "$FROG2000/bench/frogbench.c" -o "$W/frogbench.o"
${X}g++ $F -std=c++17 -c "$FROG2000/player/oom.cpp" -o "$W/oom.o"
${X}gcc -O2 -c "$I/nommusim.c" -o "$W/nommusim.o"; ${X}g++ -O2 -c "$I/nommusimxx.cpp" -o "$W/nommusimxx.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,-Map="$W/bin0.map" -Wl,--section-ordering-file=${A%.a}.order -o "$W/bin0" \
	"$W/frogbench.o" "$W/oom.o" "$W/nommusimxx.o" "$W/nommusim.o" "$A" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm \
	-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free 2>&1 | grep -v 'non-abicalls' || true
CORE=snes9x2005 X=$X python3 -I $I/units.py $W/bin0.map $A $FROG2000/tools/layout/mapunits.py > $W/units-core.txt
python3 -I $FROG2000/tools/layout/mapunits.py $W/bin0.map > $W/units0.txt
[ "${MODE:-}" = links ] && exit 0
A0=$(${X}nm $W/bin0 | awk '$3=="retro_run"{print $1}')
one() { K=$1; job $K || exit 1
 T=$W/tmp-$K; mkdir -p $T; cd $T; per=$((F/12))
 eval "nice -n 19 env -i setarch -R $QEMU -cpu 24Kc -plugin \"$RT/bin/libtbtrace.so,frame_pc=$A0,start=$((WU+per/3)),n=1,period=$per,total=$((F-per/3)),out=$W/tr/$K.tr\" $W/bin0 \"$ROM\" --warmup=$WU --frames=$F --nohash $XA" > /dev/null 2>&1
 cd $W; rmdir $T; ls -l tr/$K.tr | awk '{print $5,$9}'; }
export -f one job; export W A0
printf '%s\n' $KEYS13 | xargs -P${J:-1} -I{} bash -c 'one {}'
# the translator's code buffer: traced pcs above the binary, 8 KiB aligned by the translator itself (same offsets on the device)
R=$(python3 -I $D/jitrange.py $W/tr/*.tr); echo "jit range: ${R:-none}"
if [ -n "$R" ]; then export JIT=1 JITLO=${R% *} JITHI=${R#* }; fi
X=$X python3 -I $I/fixed.py $W/units-core.txt $W/units0.txt $W/bin0 $W/fixed.off $DEVBIN > $W/units.txt
# the translator's text is not moved: it follows .text.zz_sa1post, whose size puts its end (mod 8 KiB) on the pinned sys .text
python3 -I $D/jitfix.py $W/units.txt $W/fixed.off $DEVBIN
