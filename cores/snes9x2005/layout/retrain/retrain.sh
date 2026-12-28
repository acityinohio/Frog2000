#!/bin/bash
# SPDX-License-Identifier: MIT
# retrain.sh NAME SECONDS [SEED]: I-cache layout for a changed core (this directory's core), starting from the plan in plan/.
# Leaves gen/place65816.txt, patch 0004, $RT/lay/NAME.{order,pad,post} and the linked build snes9x2005-NAME;
# install.py NAME "how" then makes it the default of build.sh.  About 12 minutes + SECONDS.  One process at a time.  Settings: env.sh.
. "$(dirname "$0")/env.sh"
set -e; N=$1; SEC=$2; SEED=${3:-1}; cd "$RT"; [ -s "$JOBS_TSV" ] || { echo "no $JOBS_TSV (env.sh)" >&2; exit 2; }; [ -s "$DEVREF" ] || { echo "no $DEVREF" >&2; exit 2; }
if [ -d lay ]; then rm -rf lay.old; mv lay lay.old; fi; mkdir -p lay/tr
gcc -O3 -march=native -o lay/lopt2 "$C/layout/icopt/lopt2.c" -lm; gcc -O2 -o lay/uexec "$C/layout/icopt/uexec.c"
cp "$D/plan/base.txt" "$D/plan/baseB.txt" lay/
(cd "$C" && PLACE= sh gen/mkpatch.sh | tail -1)            # traced link: the 65816 routines without gaps
bash "$D/buildlay.sh" trace-$N "$C/layout/snes9x2005.order" 8168 ""     # (unpinned)
bash "$D/prep.sh" snes9x2005-trace-$N "$DEVREF"
bash "$D/trB.sh"
sed '/\*(\.text\.gen_asm_run)$/s/^\([^ ]* [^ ]* [^ ]* [^ ]*\) 1 /\1 0 /' lay/units.txt > lay/units-l.txt
python3 "$D/mkstart.py" > lay/start.off
python3 "$D/mksplit.py" lay/units-l.txt lay/start.off lay/units-sp.txt lay/start-sp.off
python3 "$D/restart.py" "$D/plan/units-sp.txt" "$D/plan/plan.off" lay/units-sp.txt lay/start-sp.off lay/$N-start.off
T0=${T0:-6} bash "$D/opt3.sh" $N.off $N-start.off $SEC $SEED units-sp.txt; tail -1 lay/$N.log
bash "$D/mkq.sh" $N $N.off 5000
