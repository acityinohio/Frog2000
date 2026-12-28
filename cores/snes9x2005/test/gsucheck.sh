#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gsucheck.sh [NAME] [FRAMES] [KEY_REGEX]
#   In-emulator check of the generated Super FX core (patch 0002): runs the
#   frogbench build NAME (default snes9x2005-gsucheck, built with
#     VARIANT=gsucheck DEFS=-DGSU_CHECK ./build.sh            (asm core)
#     VARIANT=gsucheck-cg DEFS="-DGSU_CHECK -DGSU_CHECK_CG" ./build.sh)
#   on every GSU ROM of $OUT/snes/roms.list (KEY_REGEX, default
#   ^(gsu/|pl/CHIP/GSU/)) for FRAMES frames (default 600).  Every GSU session
#   runs both the C interpreter and the generated core from the same
#   snapshot and compares registers, return value and all GSU RAM; the
#   build prints "gsucheck sessions=N instructions=M mismatches=K" at exit.
#   Output: $OUT/snes/gsucheck/<NAME>.txt, one row per ROM:
#     KEY SESSIONS INSTRUCTIONS MISMATCHES STATUS   (ok | nogsu | FAIL:<why>)
#   Exit 1 if any ROM mismatches or fails, or no ROM ran a GSU session.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NAME=${1:-snes9x2005-gsucheck}; N=${2:-600}; RX=${3:-^(gsu/|pl/CHIP/GSU/)}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
BIN=$OUT/bench/qemu/frogbench-$NAME
[ -x "$BIN" ] || { echo "no $BIN (build it with build.sh, see above)" >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
W=$OUT/snes/gsucheck/$NAME.d; rm -rf "$W"; mkdir -p "$W"
t0=$(date +%s)
grep -E "$RX" "$OUT/snes/roms.list" |
	QEMU=$QEMU BIN=$BIN W=$W N=$N xargs -P"${JOBS:-3}" -L1 sh -c '
	k=$(echo "$0" | tr / _)
	timeout "${TIMEOUT:-1800}" "$QEMU" -cpu 24Kc "$BIN" "$1" --warmup=0 --frames="$N" \
		> "$W/$k.out" 2> "$W/$k.err"; s=$?
	l=$(grep "^gsucheck sessions=" "$W/$k.err" | tail -1)
	set -- $(echo "$l" | sed "s/[a-z_]*=//g")
	if [ $s != 0 ] || [ $# != 4 ]; then echo "$0 - - - FAIL:exit=$s"
	elif [ "$4" != 0 ]; then echo "$0 $2 $3 $4 FAIL:mismatch"
	elif [ "$2" = 0 ]; then echo "$0 0 0 0 nogsu"
	else echo "$0 $2 $3 $4 ok"; fi > "$W/$k.row"'
T=$OUT/snes/gsucheck/$NAME.txt
{
	echo "# gsucheck name=$NAME bin=$BIN frames=$N"
	echo "# key sessions instructions mismatches status"
	cat "$W"/*.row | LC_ALL=C sort
} > "$T"
rows=$(grep -vc '^#' "$T"); ok=$(grep -c ' ok$' "$T" || true)
bad=$(grep -c ' FAIL:' "$T" || true); nogsu=$(grep -c ' nogsu$' "$T" || true)
ins=$(awk '!/^#/ && $5 == "ok" { s += $3 } END { printf "%.0f", s }' "$T")
echo "gsucheck $NAME: $rows ROMs, $ok ok ($ins GSU instructions compared), $nogsu without GSU sessions, $bad failed, $(( $(date +%s) - t0 )) s -> $T"
[ "$bad" = 0 ] && [ "$ok" -gt 0 ] || { grep ' FAIL:' "$T" >&2 || true; exit 1; }
