#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/determinism.sh ARCHIVE [KEY_REGEX]
#   Save-state determinism gate (docs/design.md §7.1).  Links test/statedet.c against
#   $OUT/cores/ARCHIVE.a and, under qemu-user, for every ROM of the
#   determinism set and every save point F in $POINTS:
#     A  run frames 0..F-1, save state S, run F..F+K-1        (uninterrupted)
#     C  load S into that same (dirty) instance, run F..F+K-1
#     B  fresh process: load S, run F..F+K-1
#     B' fresh process with the heap and mmap area moved by $SHIFT bytes
#     Bg fresh process whose core buffers sit at other distances from each
#        other (statedet.c GAP: fillers of varying size between them, as on
#        the device, where each allocation is its own NOMMU mapping)
#   Each run hashes the K-frame window: video, audio, RAM after the window
#   (SRAM incl. GSU RAM, WRAM, VRAM) and the serialised state after it.
#   A ROM/F row PASSes when A == B == B' == Bg == C on all four hashes,
#   retro_serialize_size() is the same at load, at F and after the window,
#   and (with STRICT=1, the default) serialising right after each fresh load
#   gives S back byte for byte.
#   Output: $OUT/snes/determinism/ARCHIVE/{<key>@F.txt,summary.txt}; exit 1
#   if any row fails.
# The determinism set: the GSU ROMs gsu_alu, gsu_plot, sfmix, yomix, the
# homebrew ROMs, and the generated ROMs of test/mkstaterom.py
# ($OUT/snes/roms/{dsp1state,gsustate,gsuslice}.sfc: a DSP-1 ROM (dsp1raster:
# with the raster command, too), a GSU ROM
# whose output depends on state kept across GSU jobs, and the same
# with Snes9x's sliced GSU timing, so frames end inside GSU jobs;
# gsuprefix: sliced jobs of FROM/TO/WITH-prefixed arithmetic, so frames
# end between a prefix and its operation; gsustale: what this core alone
# keeps between two GSU jobs) and test/mksramexec.py's sramexec (HiROM,
# main loop in SRAM at $30:6000), where CPU.PCBase = SRAM - 0x6000.
# spckeyon: SPC700 key-ons deferred across frames (S9xSetAPUDSP's KeyOn and
# KeyOnPrev masks).
# Extended runs: EXTRA_RX adds every ROM of roms.list whose key matches it
# (e.g. EXTRA_RX=pl/SPC700/ for echo and noise, EXTRA_RX=. for all of them).
# Env: POINTS (default "61 100 300"; at 100 gsuslice is inside a GSU session), K (default 120), SHIFT (default 0x123450),
#      STRICT (1), JOBS (3), EXTRA_RX, QEMU.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1; RX=${2:-.}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
POINTS=${POINTS:-61 100 300}; K=${K:-120}; SHIFT=${SHIFT:-0x123450}; STRICT=${STRICT:-1}
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 1; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
mkdir -p "$OUT/snes/roms"
for r in dsp1state dsp1raster gsustate gsuslice gsuprefix gsustale spckeyon; do
	[ -f "$OUT/snes/roms/$r.sfc" ] && [ "$OUT/snes/roms/$r.sfc" -nt "$HERE/test/mkstaterom.py" ] ||
		python3 -I "$HERE/test/mkstaterom.py" "$r" "$OUT/snes/roms/$r.sfc" >/dev/null
done
python3 -I "$HERE/test/mksramexec.py" "$OUT/snes/roms/sramexec.sfc"
build_lrc
T=$OUT/snes/tools; mkdir -p "$T"
B=$T/statedet-$A
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -Werror -I"$LRINC" -c "$HERE/test/statedet.c" -o "$B.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,--wrap=malloc -Wl,--wrap=calloc -o "$B" "$B.o" \
	"$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
test -x "$B"

D=$OUT/snes/determinism/$A; rm -rf "$D"; mkdir -p "$D"
L=$D/roms.list
{
	{
		grep -E '^(gsu/(gsu_alu|gsu_plot|sfmix|yomix)|homebrew/[^ ]*) ' "$OUT/snes/roms.list"
		[ -z "${EXTRA_RX:-}" ] || grep -E "^[^ ]*(${EXTRA_RX})" "$OUT/snes/roms.list"
	} | awk '!seen[$1]++'
	echo "gen/dsp1state $OUT/snes/roms/dsp1state.sfc"
	echo "gen/dsp1raster $OUT/snes/roms/dsp1raster.sfc"
	echo "gen/gsustate $OUT/snes/roms/gsustate.sfc"
	echo "gen/gsuslice $OUT/snes/roms/gsuslice.sfc"
	echo "gen/gsuprefix $OUT/snes/roms/gsuprefix.sfc"
	echo "gen/gsustale $OUT/snes/roms/gsustale.sfc"
	echo "gen/sramexec $OUT/snes/roms/sramexec.sfc"
	echo "gen/spckeyon $OUT/snes/roms/spckeyon.sfc"
} | grep -E "^[^ ]*($RX)" > "$L" || true
[ -s "$L" ] || { echo "no ROM matches '$RX'" >&2; exit 1; }
while read -r key rom; do
	for p in $POINTS; do echo "$key $rom $p"; done
done < "$L" |
	QEMU=$QEMU B=$B D=$D K=$K SHIFT=$SHIFT xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)@$2; o=$D/$k.txt; s=$D/$k.state
		{
			"$QEMU" -cpu 24Kc "$B" save "$1" "$2" "$K" "$s" || echo "ERROR save rc=$?"
			"$QEMU" -cpu 24Kc "$B" load "$1" "$2" "$K" "$s" 0 || echo "ERROR load rc=$?"
			"$QEMU" -cpu 24Kc "$B" load "$1" "$2" "$K" "$s" "$SHIFT" | sed "s/^B /Bs /; s/^roundtrip/roundtrip_shift/; s/^size load/size_shift load/" ||
				echo "ERROR load-shift rc=$?"
			"$QEMU" -cpu 24Kc "$B" load "$1" "$2" "$K" "$s" 0 1 | sed "s/^B /Bg /; s/^roundtrip/roundtrip_gap/; s/^size load/size_gap load/" ||
				echo "ERROR load-gap rc=$?"
		} > "$o" 2>&1
		rm -f "$s"'

python3 -I - "$D" "$STRICT" "$A" <<'PY'
import sys, os, glob, re
d, strict, arch = sys.argv[1], sys.argv[2] == '1', sys.argv[3]
rows, bad = [], 0
for f in sorted(glob.glob(os.path.join(d, '*@*.txt'))):
    key = os.path.basename(f)[:-4]
    t = open(f).read()
    h = {m.group(1): m.group(2) for m in re.finditer(r'^(A|Bs|Bg|B|C) (v=\S+ a=\S+ m=\S+ s=\S+)$', t, re.M)}
    why = []
    if 'ERROR' in t or len(h) != 5:
        why.append('run error')
    else:
        names = ('v', 'a', 'm', 's')
        ref = dict(kv.split('=') for kv in h['A'].split())
        for tag in ('B', 'Bs', 'Bg', 'C'):
            got = dict(kv.split('=') for kv in h[tag].split())
            diff = [n for n in names if got[n] != ref[n]]
            if diff:
                why.append('%s!=A(%s)' % (tag, ','.join(diff)))
    if not re.search(r'^size load=\d+ F=\d+ end=\d+ const$', t, re.M):
        why.append('size changes')
    if re.search(r'DIFFERENT', t):
        why.append('file size != serialize_size')
    rt = re.findall(r'^(roundtrip\S*) (same|DIFF.*)$', t, re.M)
    rtbad = [a + ':' + b for a, b in rt if b != 'same']
    if strict and (len(rt) != 3 or rtbad):
        why.append('roundtrip ' + (' '.join(rtbad) or 'missing'))
    sz = re.search(r'^size load=(\d+)', t, re.M)
    rows.append('%-4s %-34s size=%s %s' % ('FAIL' if why else 'PASS', key, sz.group(1) if sz else '?',
                                           '; '.join(why) + ('' if strict or not rtbad else ' [roundtrip: %s]' % ' '.join(rtbad))))
    bad += bool(why)
out = '\n'.join(rows) + '\n%s: %d rows, %d failed\n' % (arch, len(rows), bad)
open(os.path.join(d, 'summary.txt'), 'w').write(out)
sys.stdout.write(out)
sys.exit(1 if bad else 0)
PY
