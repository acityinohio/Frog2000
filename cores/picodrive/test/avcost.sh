#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/avcost.sh NAME [ROM...]
#   What honouring GET_AUDIO_VIDEO_ENABLE saves: the cost per frame of
#   $OUT/small/pdtest-NAME (test/link.sh NAME) when the frontend answers
#   "render" on every frame (--avall) and when it answers "skip video" on a
#   pattern (AVPATTERNS, default "rrs rss s": every 3rd frame, 2 of 3,
#   all).  qemu-user (QEMU/QEMU_CPU, default $WORK's 24Kc, as speed.sh) with
#   the cache plugin set to the SF2000's caches (as tools/qbench.sh); WARMUP
#   frames (default 300) are subtracted, FRAMES (default 600) measured, no
#   hashing in the callbacks (--nohash).  Prints insns, D/I misses and the
#   device model cycles = 2.6*insns + 147*Dmiss + 25*Imiss per frame, and
#   the change against --avall.  ROMs: default dragons_castle_witch,
#   miniplanets_remix_rev04, sgdk_cube3d from the bench SD card.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
N=${1:?usage: avcost.sh NAME [ROM...]}; shift
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}; QEMU_CPU=${QEMU_CPU:-24Kc}
PLUG=${PLUG:-$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
WARMUP=${WARMUP:-300}; FRAMES=${FRAMES:-600}
AVPATTERNS=${AVPATTERNS:-rrs rss s}
ROMDIR=${ROMDIR:-$FROG2000/build/roms/genesis}
[ $# -gt 0 ] || set -- "$ROMDIR/dragons_castle_witch.bin" "$ROMDIR/miniplanets_remix_rev04.bin" "$ROMDIR/sgdk_cube3d.bin"
BIN=$OUT/small/pdtest-$N
[ -x "$BIN" ] || { echo "no $BIN (test/link.sh $N)" >&2; exit 1; }
PARGS="dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=0"
T=$(mktemp -d "$OUT/small/avcost.XXXXXX")
trap 'rm -rf "$T"' EXIT
# sum row of the cache plugin: core#, daccess, dmiss, drate, iaccess, imiss, irate
sumrow() { awk '$1=="sum" || ($1=="0" && NF>=7 && !seen) {seen=1; r=$0} END{print r}' "$1"; }
cost() { # ROM MODEARG -> "insns dmiss imiss" per frame
	"$QEMU" -cpu "$QEMU_CPU" -plugin "$PLUG,$PARGS" -d plugin -D "$T/a" "$BIN" "$1" --frames="$WARMUP" \
		--nohash --opt picodrive_sound_rate=32000 "$2" >/dev/null 2>&1
	"$QEMU" -cpu "$QEMU_CPU" -plugin "$PLUG,$PARGS" -d plugin -D "$T/b" "$BIN" "$1" --frames=$((WARMUP + FRAMES)) \
		--nohash --opt picodrive_sound_rate=32000 "$2" >/dev/null 2>&1
	printf '%s|%s\n' "$(sumrow "$T/a")" "$(sumrow "$T/b")" | awk -F'|' -v n="$FRAMES" '{
		split($1, x, " "); split($2, y, " ")
		printf "%.0f %.0f %.0f\n", (y[5] - x[5]) / n, (y[3] - x[3]) / n, (y[6] - x[6]) / n }'
}
echo "avcost: $N warmup=$WARMUP frames=$FRAMES rate=32000 qemu -cpu $QEMU_CPU; model cycles = 2.6*insns + 147*Dmiss + 25*Imiss"
for r in "$@"; do
	b=$(basename "$r"); b=${b%.*}
	set -- $(cost "$r" --avall); ai=$1; ad=$2; am=$3
	ac=$(awk -v i="$ai" -v d="$ad" -v m="$am" 'BEGIN { printf "%.0f", 2.6 * i + 147 * d + 25 * m }')
	printf '%-26s %-6s insns/f=%8d dmiss/f=%5d imiss/f=%5d model_cycles/f=%9d\n' "$b" all "$ai" "$ad" "$am" "$ac"
	for p in $AVPATTERNS; do
		set -- $(cost "$r" --avpattern="$p")
		awk -v b="$b" -v p="$p" -v i="$1" -v d="$2" -v m="$3" -v ai="$ai" -v ac="$ac" 'BEGIN {
			c = 2.6 * i + 147 * d + 25 * m
			printf "%-26s %-6s insns/f=%8d dmiss/f=%5d imiss/f=%5d model_cycles/f=%9.0f  vs all: insns %+.1f%% cycles %+.1f%%\n",
				b, p, i, d, m, c, 100 * (i / ai - 1), 100 * (c / ac - 1) }'
	done
done
