#!/bin/bash
# SPDX-License-Identifier: MIT
# heap.sh ARCHIVE DEVBIN TAG: bin/TAG = the cost-model twin of $OUT/cores/ARCHIVE.a with the heap where the console puts it
# (layout/icopt/simlink.sh: every block on its power of two, user pointer +16), remapped to the text, data and GOT of the device
# link DEVBIN (unstripped: the player's .debug or a device frogbench).  Then: run.sh KEY TAG $RT/bin/TAG/fbq $RT/bin/TAG/dev
# The plain twin (player.sh, mkq.sh) maps static data to the device's addresses too, but leaves the heap (work RAM, VRAM, tile
# caches, ROM) at uClibc's: page aligned, pointer +8, and the core's own heap offsets (patch 0022, HO_*) then do nothing useful.  Two links can
# differ by 0.2 model ms on one twin and by nothing on the other: measure both, and believe this one for the console.
. "$(dirname "$0")/env.sh"
A=$1 P=$(readlink -f "$2") T=$3
mkdir -p "$RT/bin/$T"; cd "$RT/bin/$T"
nice -n 19 sh "$C/layout/icopt/simlink.sh" "$A" "$PWD/fbq" && rm -f fbq.map
python3 "$D/remap.py" fbq "$P" "$PWD/dev" | tail -2; python3 "$D/gotmap.py" fbq "$P" "$PWD/dev.got"
