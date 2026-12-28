#!/bin/bash
# SPDX-License-Identifier: MIT
# real.sh NAME OFFS: realise a lopt2 plan as an order file and link it.  -> lay/NAME.order, lay/NAME.post, frogbench-snes9x2005-NAME,
# bin/NAME (the placement tables for run.sh); checks that every executed unit is at its planned offset in the device link
. "$(dirname "$0")/env.sh"
N=$1; O=$2; cd "$RT/lay"
[ -x uexec ] || gcc -O2 -o uexec $C/layout/icopt/uexec.c
[ -s exec.txt ] || ./uexec units.txt tr/*.tr > exec.txt
FIRST=$(awk '$6=="*(.text.gen_asm_run)"{print $1}' units.txt)
# .text.zz_sa1post (an unexecuted pad) goes last: its size (FROGOS_SA1_POST) sets the end of the ordered text, i.e. where
# frogbench's main and libstdc++'s cold text land (the fb/sys .text pins; the pad objects cannot move those two)
awk '{if ($6=="*(.text.zz_sa1post)" || $6 ~ /zz_gsujit/) $5=0; print}' units.txt > units-r.txt
python3 -I $C/layout/icopt/realize.py units-r.txt $O exec.txt $FIRST > $N.raw || exit 1
sed -i 's/^}$/  *(.text.zz_sa1post)\n  *(.text.zz_gsujitdata)\n  *(.text.zz_gsujit)\n  *(.text.zz_gsujitpad)\n}/' $N.raw
{ cat ${HDR:-/dev/null}; cat $N.raw; } > $N.order; rm $N.raw
export POST=${POST:-3840}
for try in 1 2 3; do
 bash $D/buildlay.sh $N $RT/lay/$N.order ${PAD:-8168} $PINSF && break
 d=$(grep 'sys  .text' $RT/log/build-$N.log | tail -1 | sed 's/.*= \(0x[0-9a-f]*\), want \(0x[0-9a-f]*\).*/\2 \1/')
 [ -n "$d" ] && [ $try != 3 ] || { echo "$N: pins not met"; exit 1; }
 POST=$(( (POST + ${d% *} - ${d#* } + 8192) % 8192 )); echo "FROGOS_SA1_POST=$POST"
done
echo $POST > $N.post
mkdir -p $RT/bin/$N; cp $OUT/bench/qemu/frogbench-snes9x2005-$N $RT/bin/$N/fbq; cp $OUT/bench/device/frogbench-snes9x2005-$N $RT/bin/$N/fbd
cd $RT/bin/$N && python3 $D/remap.py fbq fbd $RT/bin/$N/dev | tail -1
python3 $D/gotmap.py fbq fbd $RT/bin/$N/dev.got
python3 $D/devcheck.py $RT/lay/$O $RT/bin/$N/fbd
