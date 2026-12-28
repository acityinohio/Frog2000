#!/bin/bash
# SPDX-License-Identifier: MIT
# measure.sh PLAYER.debug [PLAYER.debug ...]: two or more links of the player with the SAME $OUT/cores/snes9x2005.a and different orders:
# instruction cache misses a frame over 300 frames of every scene of $JOBS_TSV, and what the difference to the first link is in
# milliseconds (MODEL, 137.2 cycles a miss at 918 MHz).  About 3 s a scene for all links together.  Pad the links first, or the
# difference has the place of the core as a whole in it.  KEYS="a b": only these scenes.  RT/measure.txt keeps the table.
. "$(dirname "$0")/env.sh"; set -eu
[ $# -ge 1 ] && [ $# -le 8 ] || { echo "usage: measure.sh PLAYER.debug [PLAYER.debug ...]" >&2; exit 2; }
plug "$FD/imulti.c"; mkdir -p "$RT/im"; bash "$D/heap.sh" snes9x2005 "$1" im > "$RT/log/im.log" 2>&1 || { tail -3 "$RT/log/im.log" >&2; exit 1; }
B=$RT/bin/im/fbq; M=; i=0
for p in "$@"; do python3 "$D/remap.py" "$B" "$p" "$RT/im/$i" > "$RT/log/im.log" 2>&1; M=$M,map=$RT/im/$i.pc; i=$((i+1)); done
A=$(${X}nm "$B" | awk '$3=="retro_run"{print $1}'); cd "$RT/im"
for k in ${KEYS:-$(cut -f1 "$JOBS_TSV")}; do
	job "$k" || { echo "measure.sh: no scene $k" >&2; continue; }
	eval "nice -n 19 env -i PATH=/usr/bin:/bin setarch -R \"$QEMU\" -cpu 24Kc -plugin \"$RT/bin/libimulti.so,arm=$A,skip=$WU,n=300$M\" -d plugin -D raw \"$B\" \"$ROM\" --warmup=$WU --frames=300 --nohash $XA" > run.log 2>&1 || { echo "FAIL $k" >&2; continue; }
	awk -v k="$k" '$1=="F"{n++;for(i=4;i<=NF;i++)s[i]+=$i} END{printf "%-14s",k;for(i=4;i<=NF;i++)printf " %7.0f",s[i]/n;for(i=5;i<=NF;i++)printf " %+7.3f",(s[i]-s[4])/n*137.2/918000;print ""}' raw
done | tee "$RT/measure.txt"
awk '{n++;for(i=2;i<=NF;i++)s[i]+=$i} END{printf "%-14s","mean";for(i=2;i<=NF;i++)printf(s[i]/n>50?" %7.0f":" %+7.3f",s[i]/n);print ""}' "$RT/measure.txt" | tee -a "$RT/measure.txt"
