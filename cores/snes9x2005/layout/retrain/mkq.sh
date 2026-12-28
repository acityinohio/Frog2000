#!/bin/bash
# SPDX-License-Identifier: MIT
# mkq.sh NAME SPOFFS [MINX]: split plan -> gen/place65816.txt -> patch 0004 -> real link NAME
. "$(dirname "$0")/env.sh"
N=$1; O=$2; M=${3:-3000}; cd "$RT/lay"
./uexec units-sp.txt tr/*.tr > exec-sp.txt
# routines with fewer than MINX executed instructions fill gaps; raise MINX until the tables' 32 KiB reach is met
for M in $M 10000 20000 40000 none; do [ $M != none ] || exit 1
 nice -n 19 python3 -I $C/layout/icopt/gaplace.py units-sp.txt $O $C/gen/place65816.txt exec-sp.txt $M 1 ${TRIES:-8000} && break; done
(cd $C && sh gen/mkpatch.sh 2>&1 | tail -1)
python3 - $O $N <<'P'
import sys
A=[l.split() for l in open('units-l.txt')]; B=[l.split() for l in open('units-sp.txt')]; o={l.split()[0]:l.split()[1] for l in open(sys.argv[1])}; b={(u[1],u[5]):o[u[0]] for u in B}
with open(sys.argv[2]+'w.off','w') as f:
    for u in A: f.write('%s %s\n'%(u[0],b[(u[1],u[5]) if u[5]!='*(.text.gen_asm_run)' else (u[1],'gen_asm_shared')]))
P
cd "$RT"; G=$(awk '!/^#/{s+=$2}END{print s}' $C/gen/place65816.txt); PAD=$(( (8168 - G + 81920) % 8192 )); echo $PAD > lay/$N.pad; PAD=$PAD bash $D/real.sh $N ${N}w.off || exit 1
python3 $D/gacheck.py lay/units-sp.txt lay/$O bin/$N/fbd $M lay/exec-sp.txt | tail -3; echo "GEN_ASM_PAD=$PAD POST=$(cat lay/$N.post)"
