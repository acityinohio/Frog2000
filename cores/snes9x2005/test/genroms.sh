#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/genroms.sh: generates the synthetic stimulus ROMs the streams wrote
# (all MIT generators in this directory) into $OUT/snes/genroms/ and writes
# their list, "KEY PATH" per line, to $OUT/snes/genroms.list (prints it).
# They cover what the 169 ROMs of roms.sh miss (INFRA/S5/S4 reviews):
#   gen/cputorture-sN  cputorture.py seeds 1-4: 93+ opcodes, 16-bit decimal
#                      ADC/SBC, emulation mode, MVN/MVP, WAI+NMI/IRQ, BRK/COP
#   gen/fuzz-N         fuzzrom.py seeds 1-8: random code over 242 opcodes
#   gen/rtotest        rtotest.py: $213E range/time-over reads
#   gen/sa1lock-vN     sa1lock.py 0-3: SA-1 with both speed hacks (ARWE)
#   gen/dmaedge-vN     dmaedge.py 0-2: $420B DMA that ends a frame
#   gen/spcsync-vN     spcsync.py 0-7,16-23: SPC700 catch-up sync probes
#   gen/spcfuzz-sNvV   spcfuzz.py seeds 1-6 x variants 0-3, seeds 1-3 x 4-5
#   gen/<kind>         mkstaterom.py dsp1state dsp1raster gsustate gsuslice
#                      gsuprefix gsustale spckeyon, mksramexec.py sramexec
#                      (save-state ROMs)
#   gen/speedhack      speedhack.py: the $42/$DB speed-hack opcodes Snes9x
#                      patches into SMW, Yoshi's Island and SMAS+W (memmap.c)
#   gen/flushdefer-vN  flushdefer.py 0-5: window writes deferred by patch 0009,
#                      then VRAM/OAM/$2133/DMA/$213E/$2138 mid-frame
#   gen/fixedcolour-vN fixedcolour.py 0-4: per-line $2132 by HDMA (patches 0010,
#                      0029; 4: $2138 reads inside the sprite lines)
#   gen/opttest-vN     opttest.py 0-3: offset-per-tile modes 2/4 (patch 0011)
#   gen/winseg-vN      winseg.py 0-2: used-window moves queued (patch 0012)
#   gen/vramdma-vN     vramdma.py 0-3: general DMA to VRAM (patches 0013, 0020)
#   gen/waitloop-vN    waitloop.py 0-22: waiting loops and what ends them (patch
#                      0033)
# 120 ROMs (GEN_ROMS in gengate.sh).  Deterministic: the same generators give
# the same bytes.  Not in the repo.
#
# Safe to run concurrently (gengate.sh runs it every time): generation is
# serialised by flock on $OUT/snes/genroms.lock, goes to a private
# directory, and a ROM or the list is only replaced (atomic rename) when
# its bytes changed, so a reader never sees a partial file and ROMs already
# open by a running gate keep their contents.  Nothing is regenerated when
# the generators, this script and python3 are unchanged since the last run
# and the ROMs still match their recorded md5 (FORCE=1 regenerates anyway).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
G=$OUT/snes/genroms; mkdir -p "$G"
LIST=$OUT/snes/genroms.list
T=$HERE/test
GENS="cputorture.py fuzzrom.py rtotest.py sa1lock.py dmaedge.py spcsync.py spcfuzz.py mkstaterom.py mksramexec.py speedhack.py flushdefer.py fixedcolour.py opttest.py winseg.py vramdma.py waitloop.py"
exec 8> "$OUT/snes/genroms.lock"
flock 8
STAMP=$({ python3 -I -c 'import sys; print(sys.version)'; cat "$T/genroms.sh"
	for g in $GENS; do cat "$T/$g"; done; } | md5sum | cut -c1-32)
if [ "${FORCE:-0}" != 1 ] && [ -f "$LIST" ] && [ -f "$G/.manifest" ] &&
   [ "$(cat "$G/.stamp" 2>/dev/null)" = "$STAMP" ] &&
   (cd "$G" && md5sum -c --quiet --status .manifest); then
	echo "$LIST"; exit 0
fi
W=$(mktemp -d "$G/.tmp.XXXXXX"); trap 'rm -rf "$W"' EXIT
L=$W/genroms.list; : > "$L"
py() { python3 -I "$@" > /dev/null; }
add() { echo "gen/$1 $G/$1.sfc" >> "$L"; }
for s in 1 2 3 4; do py "$T/cputorture.py" "$W/cputorture-s$s.sfc" --seed $s; add cputorture-s$s; done
for s in 1 2 3 4 5 6 7 8; do py "$T/fuzzrom.py" $s "$W/fuzz-$s.sfc"; add fuzz-$s; done
py "$T/rtotest.py" "$W/rtotest.sfc"; add rtotest
for v in 0 1 2 3; do py "$T/sa1lock.py" "$W/sa1lock-v$v.sfc" --variant $v; add sa1lock-v$v; done
for v in 0 1 2; do py "$T/dmaedge.py" "$W/dmaedge-v$v.sfc" --variant $v; add dmaedge-v$v; done
for v in 0 1 2 3 4 5 6 7 16 17 18 19 20 21 22 23; do
	py "$T/spcsync.py" "$W/spcsync-v$v.sfc" --variant $v; add spcsync-v$v
done
for s in 1 2 3 4 5 6; do for v in 0 1 2 3; do
	py "$T/spcfuzz.py" "$W/spcfuzz-s${s}v$v.sfc" $s --variant $v; add spcfuzz-s${s}v$v
done; done
for s in 1 2 3; do for v in 4 5; do
	py "$T/spcfuzz.py" "$W/spcfuzz-s${s}v$v.sfc" $s --variant $v; add spcfuzz-s${s}v$v
done; done
for k in dsp1state dsp1raster gsustate gsuslice gsuprefix gsustale spckeyon; do py "$T/mkstaterom.py" $k "$W/$k.sfc"; add $k; done
py "$T/mksramexec.py" "$W/sramexec.sfc"; add sramexec
py "$T/speedhack.py" "$W/speedhack.sfc"; add speedhack
for v in 0 1 2 3 4 5; do py "$T/flushdefer.py" "$W/flushdefer-v$v.sfc" --variant $v; add flushdefer-v$v; done
for v in 0 1 2 3 4; do py "$T/fixedcolour.py" "$W/fixedcolour-v$v.sfc" --variant $v; add fixedcolour-v$v; done
for v in 0 1 2 3; do py "$T/opttest.py" "$W/opttest-v$v.sfc" --variant $v; add opttest-v$v; done
for v in 0 1 2; do py "$T/winseg.py" "$W/winseg-v$v.sfc" --variant $v; add winseg-v$v; done
for v in 0 1 2 3; do py "$T/vramdma.py" "$W/vramdma-v$v.sfc" --variant $v; add vramdma-v$v; done
for v in 0 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16 17 18 19 20 21 22; do py "$T/waitloop.py" "$W/waitloop-v$v.sfc" --variant $v; add waitloop-v$v; done
# Install: rename only what changed (same file system, so rename is atomic).
for f in "$W"/*.sfc; do
	b=${f##*/}
	cmp -s "$f" "$G/$b" || mv -f "$f" "$G/$b"
done
(cd "$G" && sed 's|^gen/\([^ ]*\) .*|\1.sfc|' "$L" | xargs md5sum) > "$W/manifest"
mv -f "$W/manifest" "$G/.manifest"
cmp -s "$L" "$LIST" || mv -f "$L" "$LIST"
echo "$STAMP" > "$W/stamp"; mv -f "$W/stamp" "$G/.stamp"
echo "$LIST"
