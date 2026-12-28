#!/bin/bash
# SPDX-License-Identifier: MIT
# parts.sh PLAYER.debug: where a frame of $OUT/cores/snes9x2005.a goes (65816, picture, sound ...): instructions and cache misses of every
# part over 300 frames of every scene of $JOBS_TSV, and which misses are there only because another part pushed the line out.  MODEL
# numbers.  After scenes.sh and padlink.sh.  (301 frames are run: what the benchmark prints at its end is not counted.)  About 9 s a scene; J=N: N at once (3).  KEYS="a b": only these scenes.  With games of your
# own: a table as ../retrain/env.sh describes it, in JOBS_TSV.  RT/parts.txt keeps the tables.
. "$(dirname "$0")/env.sh"; set -eu
[ $# = 1 ] && [ -f "$1" ] || { echo "usage: parts.sh PLAYER.debug" >&2; exit 2; }
plug "$FD/wparts.c"; export FD RT PB=$RT/bin/parts; mkdir -p "$PB" "$RT/log"
bash "$D/heap.sh" snes9x2005 "$1" parts > "$RT/log/parts.log" 2>&1 || { tail -3 "$RT/log/parts.log" >&2; exit 1; }
sh "$C/layout/icopt/simlink.sh" snes9x2005 "$PB/again" >> "$RT/log/parts.log"      # heap.sh keeps no map
cmp "$PB/again" "$PB/fbq"; python3 -I "$FD/parts.py" map "$PB/again.map" "$PB/fbq" "${X}nm" "$PB/parts.map"
export ARM=$(${X}nm "$PB/fbq" | awk '$3=="retro_run"{print $1}')
one() {
	. "$FD/env.sh"; job "$1" || { echo "parts.sh: no scene $1" >&2; return; }
	mkdir -p "$RT/parts/$1"; cd "$RT/parts/$1"; rm -f raw
	eval "nice -n 19 env -i PATH=/usr/bin:/bin setarch -R \"$QEMU\" -cpu 24Kc -plugin \"$RT/bin/libwparts.so,arm=$ARM,skip=$WU,n=300,map=$PB/parts.map,remap=$PB/dev.pc,dremap=$PB/dev.data,gotmap=$PB/dev.got\" -d plugin -D raw \"$PB/fbq\" \"$ROM\" --warmup=$WU --frames=301 --nohash $XA" > run.log 2>&1 || { echo "FAIL $1" >&2; rm -f raw; }
}
export -f one; rm -rf "${RT:?}/parts"
for k in ${KEYS:-$(cut -f1 "$JOBS_TSV")}; do echo "$k"; done | xargs -P"${J:-3}" -I{} bash -c 'one {}'
if [ -n "${KEYS:-}" ]; then T=$RT/parts.jobs; for k in $KEYS; do echo "$k"; done > "$T"; else T=$JOBS_TSV; fi
python3 -I "$FD/parts.py" table "$RT/parts" "$T" | tee "$RT/parts.txt"
