#!/bin/bash
# SPDX-License-Identifier: MIT
# opt3.sh OUT START SECONDS SEED UNITS: lopt2 on both training sets (lay/tr/KEY.tr and KEYB.tr, trB.sh), with the weights below; the
# misses of the round-4 card build on the same frames (plan/base.txt, baseB.txt) are the caps
. "$(dirname "$0")/env.sh"
cd "$RT/lay"
A=$(cat base.txt baseB.txt | awk -v f=${CAPF:-0.98} 'BEGIN{split("play-L21 .5 play-L21B .5 play-L24 .6 play-L24B .6 play-L27 .5 play-L27B .5 play-L30 .4 play-L30B .4 poweron-L14 0.2 poweron-L17 0.25 poweron-L20 0.25 poweron-L23 0.15 poweron-L23B 0.15 poweron-L26 0.25 poweron-L29 0.25 homebrew-L37 0.2 homebrew-L40 0.2 homebrew-L43 0.2",a," "); for(i=1;i in a;i+=2) w[a[i]]=a[i+1]} {printf "tr/%s.tr:12:%s:%.0f ", $1, w[$1], $2*f}')
OFFIN=$2 nice -n 19 ./lopt2 $5 $1 $3 $4 $A > ${1%.off}.log 2>&1
