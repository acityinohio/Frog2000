#!/bin/sh
# SPDX-License-Identifier: MIT
#
# launcher/test/packbench.sh: CPU cost of the launcher's art and
# identification work items under tools/qbench.sh (qemu-user cache
# model of the SF2000, 918 MHz), and the bytes each reads from the card
# (SD read time is not modelled: at the 1.7-6.9 MB/s the research report
# gives for this card interface, 100 KB is 15-60 ms).  Needs the art pack
# build ($OUT/artpack) and launcher/build.sh.  Writes $OUT/launcher/packbench.txt.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/../.." && pwd)
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
A=$OUT/artpack
PB=$OUT/launcher/mipshost/packbench
QB=$FROG2000/tools/qbench.sh
o=$OUT/launcher/packbench.txt.tmp
est() { sed -n 's/.*insns\/frame=\([0-9]*\).*dmiss\/frame=\([0-9-]*\).*est_ms\/frame=\([0-9.]*\).*/insns\/frame=\1 dmiss\/frame=\2 est_ms\/frame=\3/p' | head -n 1; }
{
echo "packbench (launcher/test/packbench.c) under tools/qbench.sh (qemu-user cache model, 918 MHz, miss penalty 60), CPU only (SD read time not modelled)"
echo "art-pack decode, one 144x192 image per frame (frog_pak_decode: pread blob + CRC + inflate + palette):"
for s in gb nes snes genesis sms gg pce; do
	printf '%-8s %s\n' "$s:" "$(WARMUP=20 FRAMES=200 "$QB" "$PB" "$A/art/$s.pak" | est)"
done
echo "ROM CRC, one 32 KiB step (frog_romcrc_file_step, NES rules, 4 MiB+16 file):"
rom=$OUT/launcher/packbench-rom.nes
python3 -c "import sys,random; r=random.Random(1); open(sys.argv[1],'wb').write(b'NES\x1a'+bytes(12)+bytes(r.getrandbits(8) for _ in range(4<<20)))" "$rom"
printf '%-8s %s\n' "crc:" "$(WARMUP=20 FRAMES=200 "$QB" "$PB" "$rom" | est)"
rm -f "$rom"
echo "opening a list (ident_open): tables only (every open), or the whole file CRC-checked (first open after the file changed):"
for s in gb gbc gba nes snes genesis sms gg pce; do
	db=$A/titles/$s.db pak=$A/art/$s.pak
	tb=$(python3 -c "import struct,sys; h=open(sys.argv[1],'rb').read(64); a,b,c=struct.unpack('<3I',h[20:32]); print(8*b+12*c)" "$db")
	ix=$(python3 -c "import struct,sys; h=open(sys.argv[1],'rb').read(64); n,nn,nc,oi,on,oc=struct.unpack('<6I',h[20:44]); print(oc+8*nc-oi)" "$pak")
	printf '%-8s db tables %7d B %s\n' "$s:" "$tb" "$(WARMUP=2 FRAMES=10 "$QB" "$PB" "$db" --openfast | est)"
	printf '%-8s db whole  %7d B %s\n' "" "$(stat -c %s "$db")" "$(WARMUP=2 FRAMES=10 "$QB" "$PB" "$db" --open | est)"
	printf '%-8s pak index %7d B %s\n' "" "$ix" "$(WARMUP=2 FRAMES=10 "$QB" "$PB" "$pak" --open | est)"
done
} > "$o"
mv -f "$o" "$OUT/launcher/packbench.txt"
cat "$OUT/launcher/packbench.txt"
