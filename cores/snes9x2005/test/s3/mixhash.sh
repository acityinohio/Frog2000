#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/s3/mixhash.sh NAME...
#   Video/audio hashes of frogbench builds on the generated PPU mix ROMs
#   (test/s3/ppumix.py: seeds 1-4 plain, 5-8 --full), the renderer gate of
#   patch 0005 next to test/hashes.sh.  ROMs are generated on first use into
#   $OUT/snes/s3/roms/ (list: $OUT/snes/s3/mix.list).  NAME as for
#   test/hashes.sh; window --warmup=0 --frames=$FRAMES (default 1200: every
#   one of the 128 variants is shown 9 times).
#   Output: $OUT/snes/s3/mixhash/<NAME>.txt in the format of test/hashes.sh
#   (compare two with test/compare.sh PATH_A PATH_B).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
FRAMES=${FRAMES:-1200}
[ $# -ge 1 ] || { echo "usage: mixhash.sh NAME..." >&2; exit 2; }
R=$OUT/snes/s3/roms; L=$OUT/snes/s3/mix.list; mkdir -p "$R" "$OUT/snes/s3/mixhash"
: > "$L.tmp"
for s in 1 2 3 4 5 6 7 8; do
	if [ "$s" -le 4 ]; then n=ppumix-$s; f=; else n=ppumix-${s}f; f=--full; fi
	[ -f "$R/$n.sfc" ] || python3 -I "$HERE/test/s3/ppumix.py" "$R/$n.sfc" --seed "$s" $f >/dev/null
	echo "mix/$n $R/$n.sfc" >> "$L.tmp"
done
mv "$L.tmp" "$L"
rc=0
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; rc=2; continue; }
	W=$OUT/snes/s3/mixhash/$NAME.d; rm -rf "$W"; mkdir -p "$W"
	t0=$(date +%s)
	awk -v f="$FRAMES" '{print $1, $2, 0, f}' "$L" |
	QEMU=$QEMU BIN=$BIN W=$W xargs -P"${JOBS:-2}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		timeout "${TIMEOUT:-900}" "$QEMU" -cpu 24Kc "$BIN" "$1" --warmup="$2" --frames="$3" \
			> "$W/$k.out" 2> "$W/$k.err"; s=$?
		h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
		af=$(sed -n "s/^warmup=.* audio_frames=\([0-9]*\)$/\1/p" "$W/$k.out")
		if [ $s = 0 ] && [ -n "$h" ]; then echo "$0 $h $af ok"
		else echo "$0 - - - FAIL:exit=$s"; fi > "$W/$k.row"'
	T=$OUT/snes/s3/mixhash/$NAME.txt
	{
		echo "# snes9x2005 PPU mix hashes name=$NAME bin=$BIN"
		echo "# window warmup=0 frames=$FRAMES roms=ppumix seeds 1-8 qemu=-cpu24Kc"
		cat "$W"/*.row | LC_ALL=C sort
	} > "$T.tmp" && mv "$T.tmp" "$T"
	n=$(grep -vc '^#' "$T"); bad=$(grep -v '^#' "$T" | grep -vc ' ok$' || true)
	echo "$NAME: $n ROMs, $bad failed, $(( $(date +%s) - t0 )) s -> $T"
	[ "$bad" = 0 ] || { grep -v '^#' "$T" | grep -v ' ok$' >&2; rc=1; }
done
exit $rc
