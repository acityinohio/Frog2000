#!/bin/bash
# SPDX-License-Identifier: MIT
# scenes.sh: runs every program of scenes.tsv to its scene ($OUT/cores/snes9x2005.a under qemu, about 2 minutes) and leaves the
# states ($FREE/st), the table of jobs for the scripts of ../retrain ($JOBS_TSV) and a picture of all scenes, $FREE/scenes.png:
# look at it, a black or broken scene trains nothing.  After fetch.sh.  J=N: N at once (2).
. "$(dirname "$0")/env.sh"; set -eu; mkdir -p "$FREE/st"; F="$(core_flags O2)"
[ -f "$OUT/lib/libfrog.a" ] && [ -f "$OUT/cores/snes9x2005.a" ] || { echo "scenes.sh: build lib and the core first (tools/build-card.sh --no-fetch lib cores)" >&2; exit 2; }
build_lrc > /dev/null
${X}gcc $F -std=gnu11 -Wall -Wextra -I"$LRINC" -I"$FROG2000/lib/include" -c "$FD/freestate.c" -o "$RT/freestate.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$RT/freestate" "$RT/freestate.o" "$OUT/cores/snes9x2005.a" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm 2>&1 | grep -v 'non-abicalls' || true
python3 -I "$FD/jobs.py" "$FD/scenes.tsv" "$FREE" "$FREE/run.lst" > "$JOBS_TSV"
xargs -P"${J:-2}" -L1 bash -c 'nice -n 19 "$QEMU" -cpu 24Kc "$RT/freestate" "$FREE/$1" $2 "$3" "$FREE/st/$0.sta" "$FREE/st/$0.ppm" || echo "FAIL $0"' < "$FREE/run.lst"
python3 -I "$FD/jobs.py" --sheet "$FREE"
echo "scenes.sh: $(ls "$FREE"/st/*.sta | wc -l) of $(wc -l < "$JOBS_TSV") scenes; $JOBS_TSV"
