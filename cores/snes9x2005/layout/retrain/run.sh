#!/bin/bash
# SPDX-License-Identifier: MIT
# run.sh KEY TAG QBIN [REMAPPREFIX]: wprof4 cache model on job KEY, FR frames (default 600) after the job's warm-up (WUP=N: another warm-up).
# FRAMES=1: also every frame, and the frames with a cacheflush() (a translator build) -> KEY-TAG.fr (frames.py).
# STACK=N: N bytes more in the environment (another stack offset; matched pairs: same N, same path lengths).
# The heap is where QBIN puts it: a plain frogbench (page aligned, not the console's) or heap.sh's twin (as on the console).  Say which in every table.
# -> prof/res/KEY-TAG.{tot,P.gz,out}.  4-term model: ms = (1.71 insns + 137.2 Imiss + 181 Dload + 63.7 Dstore)/918000.  MODEL numbers only.
. "$(dirname "$0")/env.sh"
plug "$D/wprof4.c"; B=$RT/prof; K=$1; T=$2; BIN=$3; RM=${4:-}
job $K || exit 1; W=${WUP:-$WU}; F=${FR:-600}
A=$(${X}nm "$BIN" | awk '$3=="retro_run"{print $1}'); FA=
[ "${FRAMES:-0}" = 0 ] || FA=,perframe=1,mark=$(${X}nm "$BIN" | awk '$3=="cacheflush"||$3=="_flush_cache"{print $1; exit}')
TD=$B/tmp/$K-$T; mkdir -p $TD $B/res; cd $TD; s=$(date +%s)
eval "nice -n 19 env -i PATH=/usr/bin:/bin PADV=$(printf '%*s' ${STACK:-0} | tr ' ' x) setarch -R \"$QEMU\" -cpu 24Kc -plugin \"$RT/bin/libwprof4.so,arm=$A$FA,skip=$((W+${SK:-0})),n=$F${RM:+,remap=$RM.pc,dremap=$RM.data,gotmap=$RM.got}\" -d plugin -D $TD/raw \"$BIN\" \"$ROM\" --warmup=$W --frames=$((F+${SK:-0})) --nohash $XA" > $B/res/$K-$T.out 2>&1 || { echo "FAIL $K-$T"; tail -3 $B/res/$K-$T.out; }
awk '$1=="tot"' $TD/raw > $B/res/$K-$T.tot
grep -E '^[PED] ' $TD/raw | gzip -1 > $B/res/$K-$T.P.gz
[ -z "$FA" ] || grep -E '^[FM] ' $TD/raw > $B/res/$K-$T.fr
rm -f $TD/raw; cd $B; rm -rf $TD
awk -v k=$K-$T -v n=$F -v s=$(( $(date +%s)-s )) '{printf "%-20s insK %.0f I %.0f IFA %.0f dl %.0f ds %.0f ms %.3f secs %d\n",k,$2/n/1e3,$3/n,$4/n,$5/n,$6/n,(1.71*$2+137.2*$3+181*$5+63.7*$6)/n/918000,s}' $B/res/$K-$T.tot
