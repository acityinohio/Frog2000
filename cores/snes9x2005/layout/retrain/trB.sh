#!/bin/bash
# SPDX-License-Identifier: MIT
# trB.sh: second training set: 12 frames in the first 600 of each play state (frames 21, 71, ..., 571) on lay/bin0 -> lay/tr/KEYB.tr
. "$(dirname "$0")/env.sh"
plug "$C/layout/icopt/tbtrace.c"; A=$(${X}nm "$RT/lay/bin0" | awk '$3=="retro_run"{print $1}'); mkdir -p "$RT/lay/tmpB"; cd "$RT/lay/tmpB"
for K in play-L21 play-L24 play-L27 play-L30 poweron-L23; do job $K || exit 1
 eval "nice -n 19 env -i setarch -R $QEMU -cpu 24Kc -plugin \"$RT/bin/libtbtrace.so,frame_pc=$A,start=$((WU+20)),n=1,period=50,total=580,out=$RT/lay/tr/${K}B.tr\" $RT/lay/bin0 \"$ROM\" --warmup=$WU --frames=600 --nohash $XA" > /dev/null 2>&1
done
python3 -I "$D/jitrange.py" "$RT"/lay/tr/*B.tr > /dev/null
