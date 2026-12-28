#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/hashes.sh NAME...
#   Video/audio hash table of frogbench builds over every ROM of
#   $OUT/snes/roms.list (test/roms.sh), under qemu-user, JOBS (3) at a time.
#   NAME is an archive name as build.sh writes it (snes9x2005,
#   snes9x2005-base, snes9x2005-<variant>) or a frogbench name
#   (snes9x2005-frog2000); the binary is $OUT/bench/qemu/frogbench-<bench name>.
#   Window: --warmup=$WARMUP --frames=$FRAMES (defaults 0 and 1200; the hash
#   covers every frame of the window), except keys matching LONG_RX (default
#   CPUTest/SPC700/) which run LONG_FRAMES (default 2400) frames: the
#   PeterLemon CPUTest/CPU and GSU tests have drawn their result screens by
#   frame 300, the CPUTest/SPC700 ones keep printing results until about
#   frame 1800 (see test/shots.sh).  Extra row "ref/gothicvania@300+1200",
#   the research window whose reference hash is 435ba16cda6b4ac7 /
#   8fd4c693d1d10492.
#   Output: $OUT/snes/hashes/<NAME>.txt, one row per ROM:
#     KEY VIDEO_HASH AUDIO_HASH AUDIO_FRAMES STATUS     (STATUS ok|FAIL:<why>)
#   plus a "# window ..." header that compare.sh checks.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
WARMUP=${WARMUP:-0}; FRAMES=${FRAMES:-1200}
LONG_RX=${LONG_RX-CPUTest/SPC700/}; LONG_FRAMES=${LONG_FRAMES:-2400}
[ $# -ge 1 ] || { echo "usage: hashes.sh NAME..." >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
mkdir -p "$OUT/snes/hashes"
GOTH=$(awk '$1=="homebrew/gothicvania" {print $2}' "$OUT/snes/roms.list")
rc=0
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; rc=2; continue; }
	W=$OUT/snes/hashes/$NAME.d; rm -rf "$W"; mkdir -p "$W"
	t0=$(date +%s)
	{
		awk -v w="$WARMUP" -v f="$FRAMES" -v lr="$LONG_RX" -v lf="$LONG_FRAMES" \
			'{print $1, $2, w, (lr != "" && $1 ~ lr) ? lf : f}' "$OUT/snes/roms.list"
		[ -n "$GOTH" ] && echo "ref/gothicvania@300+1200 $GOTH 300 1200"
	} | QEMU=$QEMU BIN=$BIN W=$W xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		timeout "${TIMEOUT:-900}" "$QEMU" -cpu 24Kc "$BIN" "$1" --warmup="$2" --frames="$3" \
			> "$W/$k.out" 2> "$W/$k.err"; s=$?
		h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
		af=$(sed -n "s/^warmup=.* audio_frames=\([0-9]*\)$/\1/p" "$W/$k.out")
		if [ $s = 0 ] && [ -n "$h" ]; then echo "$0 $h $af ok"
		else echo "$0 - - - FAIL:exit=$s"; fi > "$W/$k.row"'
	T=$OUT/snes/hashes/$NAME.txt
	{
		echo "# snes9x2005 hashes name=$NAME bin=$BIN"
		echo "# window warmup=$WARMUP frames=$FRAMES long=$LONG_RX:$LONG_FRAMES qemu=-cpu24Kc input=frogbench-script"
		cat "$W"/*.row | LC_ALL=C sort
	} > "$T.tmp" && mv "$T.tmp" "$T"
	n=$(grep -vc '^#' "$T"); bad=$(grep -v '^#' "$T" | grep -vc ' ok$' || true)
	echo "$NAME: $n ROMs, $bad failed, $(( $(date +%s) - t0 )) s -> $T"
	[ "$bad" = 0 ] || { grep -v '^#' "$T" | grep -v ' ok$' >&2; rc=1; }
done
exit $rc
