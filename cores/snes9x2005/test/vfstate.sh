#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/vfstate.sh ARCHIVE [KEY_REGEX]
#   Verifier's save-state checks (test/vfstate.c): for every ROM of the
#   determinism set (as test/determinism.sh) and every F in $POINTS, the
#   K-frame window hashes of four runs must be equal:
#     P  pure run, never serialised
#     S  serialise at F, continue (save must not perturb the run)
#     E  serialise + unserialise into the same instance before every frame
#     R  serialise, new core instance, unserialise, before every frame
#   Output: $OUT/snes/vfstate/ARCHIVE/summary.txt; exit 1 on any failure.
#   Env: POINTS (default "61 300"), K (default 30), MODES (default "pure save every fresh"), JOBS (3).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=$1; RX=${2:-.}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
POINTS=${POINTS:-61 300}; K=${K:-30}; MODES=${MODES:-pure save every fresh}
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 1; }
build_lrc
T=$OUT/snes/tools; mkdir -p "$T"
B=$T/vfstate-$A
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -Werror -I"$LRINC" -c "$HERE/test/vfstate.c" -o "$B.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$B" "$B.o" "$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
D=$OUT/snes/vfstate/$A; rm -rf "$D"; mkdir -p "$D"
{
	grep -E '^(gsu/(gsu_alu|gsu_plot|sfmix|yomix)|homebrew/[^ ]*) ' "$OUT/snes/roms.list"
	[ -z "${EXTRA_RX:-}" ] || grep -E "^[^ ]*(${EXTRA_RX})" "$OUT/snes/roms.list"
	for r in dsp1state dsp1raster gsustate gsuslice gsustale; do echo "gen/$r $OUT/snes/roms/$r.sfc"; done
} | awk '!seen[$1]++' | grep -E "^[^ ]*($RX)" > "$D/roms.list"
while read -r key rom; do for p in $POINTS; do for m in $MODES; do echo "$key $rom $p $m"; done; done; done < "$D/roms.list" |
	QEMU=$QEMU B=$B D=$D K=$K xargs -P"${JOBS:-3}" -L1 sh -c '
		o=$D/$(echo "$0" | tr / _)@$2.$3
		"$QEMU" -cpu 24Kc "$B" "$3" "$1" "$2" "$K" > "$o" 2>&1 || echo "ERROR rc=$?" >> "$o"'
python3 -I - "$D" "$A" <<'PY'
import sys, os, glob, re, collections
d, arch = sys.argv[1], sys.argv[2]
rows = collections.defaultdict(dict)
for f in glob.glob(os.path.join(d, '*@*.*')):
    b = os.path.basename(f); key, mode = b.rsplit('.', 1)
    t = open(f).read()
    m = re.search(r'^[A-Z] (v=\S+ a=\S+ m=\S+)$', t, re.M)
    rows[key][mode] = m.group(1) if m and 'ERROR' not in t else 'ERROR'
bad = 0; out = []
for key in sorted(rows):
    r = rows[key]; ref = r.get('pure')
    why = []
    for mode, h in sorted(r.items()):
        if h == 'ERROR': why.append(mode + ':error'); continue
        if ref and ref != 'ERROR' and h != ref:
            a = dict(x.split('=') for x in ref.split()); g = dict(x.split('=') for x in h.split())
            why.append('%s!=pure(%s)' % (mode, ','.join(n for n in 'vam' if a[n] != g[n])))
    bad += bool(why)
    out.append('%s %-40s %s' % ('FAIL' if why else 'PASS', key, '; '.join(why)))
s = '\n'.join(out) + '\n%s: %d rows, %d failed\n' % (arch, len(out), bad)
open(os.path.join(d, 'summary.txt'), 'w').write(s); sys.stdout.write(s)
sys.exit(1 if bad else 0)
PY
