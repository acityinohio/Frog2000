#!/bin/bash
# SPDX-License-Identifier: MIT
# player.sh NAME TAG: device SNES player of build NAME's archive and order -> $OUT/pl-NAME, and bin/TAG: the qemu frogbench NAME at the player's placement
. "$(dirname "$0")/env.sh"
N=$1; T=$2; cd "$FROG2000/player"
PLAYER_OUT=$OUT/pl-$N ORDER_FILE=${ORDER_FILE:-$OUT/cores/snes9x2005-$N.order} nice -n 19 sh ./build.sh snes9x2005 "$OUT/cores/snes9x2005-$N.a" > "$RT/log/pl-$N.log" 2>&1 || { tail -5 "$RT/log/pl-$N.log"; exit 1; }
mkdir -p "$RT/bin/$T"; cd "$RT/bin/$T"; cp "$OUT/bench/qemu/frogbench-snes9x2005-$N" fbq; P=$OUT/pl-$N/frog2000-snes9x2005; [ -f "$P.debug" ] && P=$P.debug
python3 "$D/remap.py" fbq "$P" "$PWD/dev" | tail -2; python3 "$D/gotmap.py" fbq "$P" "$PWD/dev.got"
