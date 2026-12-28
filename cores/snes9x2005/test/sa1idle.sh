#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sa1idle.sh REF NEW [CHECK [MUTANT...]]
#
# Gate for patch 0018 (-DFROGOS_SA1_IDLE, the SA-1 "LDA dp ; BEQ back" loop
# in closed form).  Generates the sa1idle.py ROMs (variants 0-3) into
# $OUT/snes/sa1idle/ and runs each for $FRAMES frames (default 600) from
# power-on under qemu-user:
#   REF     a frogbench binary without the fast path (pass-2 build, ref6, ...)
#   NEW     the build under test: video and audio hashes must equal REF's
#   CHECK   optional: a build with -DFROGOS_SA1_IDLE_CHECK (runs the generic
#           interpreter on a copy at every hit and aborts on a difference):
#           same hashes, both phases hit, "0 differences"
#   MUTANT  optional check builds with a deliberate fault: each must abort
#           (DIFFERENCE), crash or change a hash on at least one variant
# Prints one line per run and "sa1idle: PASS" or "sa1idle: FAIL".
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
T=$HERE/test
[ $# -ge 2 ] || { sed -n '4,18p' "$0"; exit 2; }
REF=$1; NEW=$2; CHK=${3:-}
shift 2; [ $# -gt 0 ] && shift
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
FRAMES=${FRAMES:-600}
D=$OUT/snes/sa1idle; mkdir -p "$D"
fail=0
run() {   # BIN ROM -> "video audio" or "nohash", plus the check line
    timeout 600 "$QEMU" -cpu 24Kc "$1" "$2" --warmup=0 --frames="$FRAMES" 2>&1 |
        grep -o 'video_hash=[0-9a-f]*\|audio_hash=[0-9a-f]*\|sa1idle-check: .*\|DIFFERENCE[^)]*)' |
        tr '\n' ' ' || true
}
hashes() { echo "$1" | grep -o 'video_hash=[0-9a-f]* audio_hash=[0-9a-f]*' || echo nohash; }
for v in 0 1 2 3; do
    python3 "$T/sa1idle.py" "$D/sa1idle-v$v.sfc" --variant "$v" >/dev/null
done
for v in 0 1 2 3; do
    rom=$D/sa1idle-v$v.sfc
    r=$(hashes "$(run "$REF" "$rom")")
    echo "v$v ref $r"; echo "$r" > "$D/ref-v$v"
    [ "$r" != nohash ] || fail=1
    n=$(hashes "$(run "$NEW" "$rom")")
    if [ "$n" = "$r" ]; then echo "v$v new same"; else echo "v$v new DIFF $n"; fail=1; fi
    if [ -n "$CHK" ]; then
        o=$(run "$CHK" "$rom"); c=$(hashes "$o")
        hits=$(echo "$o" | grep -o 'check: [0-9]* phase-A and [0-9]* phase-B hits, 0 differences' || true)
        a=$(echo "$hits" | sed -n 's/check: \([0-9]*\) phase-A.*/\1/p')
        b=$(echo "$hits" | sed -n 's/.* and \([0-9]*\) phase-B.*/\1/p')
        if [ "$c" = "$r" ] && [ "${a:-0}" -gt 0 ] && [ "${b:-0}" -gt 0 ]; then
            echo "v$v check same, $a phase-A and $b phase-B hits, 0 differences"
        else
            echo "v$v check FAIL: $o"; fail=1
        fi
    fi
done
for m in "$@"; do
    killed=no
    for v in 0 1 2 3; do
        o=$(run "$m" "$D/sa1idle-v$v.sfc")
        if echo "$o" | grep -q DIFFERENCE; then killed="v$v $(echo "$o" | grep -o 'DIFFERENCE[^)]*)')"; break; fi
        c=$(hashes "$o")
        if [ "$c" = nohash ]; then killed="v$v no hash (crash)"; break; fi
        if [ "$c" != "$(cat "$D/ref-v$v")" ]; then killed="v$v hash $c"; break; fi
    done
    echo "mutant $(basename "$m"): killed=$killed"
    [ "$killed" != no ] || fail=1
done
if [ $fail = 0 ]; then echo "sa1idle: PASS"; else echo "sa1idle: FAIL"; exit 1; fi
