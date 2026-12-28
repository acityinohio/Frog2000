#!/bin/bash
# SPDX-License-Identifier: MIT
# buildlay.sh NAME ORDERFILE PAD [PINS]: archive and frogbench links of the shipped series with GEN_ASM_PAD=PAD and an order file
. "$(dirname "$0")/env.sh"
V=$(defs | sed "s/GEN_ASM_PAD=[0-9]*/GEN_ASM_PAD=$3/; s/FROGOS_SA1_POST=[0-9]*/FROGOS_SA1_POST=${POST:-3840}/")
JOBS=1 VARIANT=$1 DEFS="$V" ORDER=$2 PINS=${4-$PINSF} nice -n 19 sh "$C/build.sh" > "$RT/log/build-$1.log" 2>&1; rc=$?
echo "build $1 rc=$rc"; grep -o "pins.*met.*" "$RT/log/build-$1.log" | tail -1; exit $rc
