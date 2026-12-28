#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/shots.sh ARCHIVE FRAMES[,F2,...] [KEY_REGEX]
#   Screenshots for checking that the gate frame counts reach the tests'
#   result screens.  Links test/snesshot.c against $OUT/cores/ARCHIVE.a,
#   runs every ROM of $OUT/snes/roms.list (filtered by KEY_REGEX) under
#   qemu-user for max(FRAMES)+1 frames and writes the listed frames as PNG to
#   $OUT/snes/shots/ARCHIVE/<key>-<frame>.png plus one contact sheet per
#   frame, $OUT/snes/shots/ARCHIVE/sheet-<frame>-<n>.png (48 ROMs a sheet).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1; FR=$2; RX=${3:-.}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 1; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
build_lrc
T=$OUT/snes/tools; mkdir -p "$T"
B=$T/snesshot-$A
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/snesshot.c" -o "$B.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$B" "$B.o" "$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
MAX=$(( $(echo "$FR" | tr , '\n' | sort -n | tail -1) + 1 ))	# frames 0..MAX-1 run
S=$OUT/snes/shots/$A; mkdir -p "$S"
grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" |
	QEMU=$QEMU B=$B S=$S MAX=$MAX FR=$FR xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		"$QEMU" -cpu 24Kc "$B" "$1" "$MAX" "$S/$k" "$FR" > "$S/$k.txt" 2>&1 || echo "FAIL $0"'
python3 -I - "$S" "$FR" <<'PY'
import sys, os, glob
from PIL import Image, ImageDraw
d, frames = sys.argv[1], [int(x) for x in sys.argv[2].split(',')]
for ppm in sorted(glob.glob(os.path.join(d, '*.ppm'))):
    Image.open(ppm).save(ppm[:-4] + '.png'); os.remove(ppm)
for f in frames:
    shots = sorted(glob.glob(os.path.join(d, '*-%d.png' % f)))
    for s in range(0, len(shots), 48):
        part = shots[s:s + 48]
        cols = 8; rows = (len(part) + cols - 1) // cols
        sheet = Image.new('RGB', (cols * 260, rows * 250), (40, 40, 40))
        dr = ImageDraw.Draw(sheet)
        for i, p in enumerate(part):
            im = Image.open(p).resize((256, 224))
            x, y = (i % cols) * 260, (i // cols) * 250
            sheet.paste(im, (x + 2, y + 2))
            name = os.path.basename(p)[:-len('-%d.png' % f)].split('_')
            dr.text((x + 2, y + 228), '_'.join(name[-2:])[:40], fill=(255, 255, 0))
        sheet.save(os.path.join(d, 'sheet-%d-%d.png' % (f, s // 48)))
PY
ls "$S"/sheet-*.png
