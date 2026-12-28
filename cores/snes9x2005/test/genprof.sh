#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/genprof.sh NAME [KEY_REGEX]
#   Per-handler instruction profile (test/genprof.py) of a frogbench build
#   of the generated 65816 core that carries -g line info (e.g.
#   VARIANT=gen-g DEFS="-DGSU_ASM -DCPU_GEN -g" ./build.sh; -g does not
#   change the code), on the ROMs of $OUT/snes/roms.list matching KEY_REGEX
#   (default homebrew and gsu_alu), windows as insns.sh.
#   Output: $OUT/snes/genprof/NAME/<key>.txt
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PB=$FROG2000/tools/plugins/liballblocks.so
NAME=$1; RX=${2:-^(homebrew/|gsu/gsu_alu)}
BIN=$OUT/bench/qemu/frogbench-$NAME
SRC=$TREES/$NAME/source/cpu_gen.c
[ -x "$BIN" ] && [ -f "$SRC" ] || { echo "no $BIN or $SRC" >&2; exit 2; }
window() {
	if [ -n "${WARMUP:-}${FRAMES:-}" ]; then echo "${WARMUP:-300} ${FRAMES:-300}"; return; fi
	case $1 in
	homebrew/*) echo "300 300" ;;
	gsu/gsu_alu|gsu/gsu_plot) echo "30 120" ;;
	gsu/*mix*) echo "10 60" ;;
	pl/CHIP/GSU/*) echo "60 60" ;;
	*) echo "300 120" ;;
	esac
}
D=$OUT/snes/genprof/$NAME; mkdir -p "$D"
grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | while read -r k r; do echo "$k $r $(window "$k")"; done |
QEMU=$QEMU BIN=$BIN PB=$PB D=$D SRC=$SRC PY="$HERE/test/genprof.py" xargs -P"${JOBS:-2}" -L1 sh -c '
	k=$(echo "$0" | tr / _)
	for f in 0 "$3"; do
		"$QEMU" -cpu 24Kc -plugin "$PB,inline=on" -d plugin -D "$D/$k.$f.plug" \
			"$BIN" "$1" --warmup="$2" --frames=$f --nohash > /dev/null 2>&1 || { echo "$0 FAIL" >&2; exit 0; }
	done
	python3 -I "$PY" --bin "$BIN" --src "$SRC" --frames "$3" "$D/$k.0.plug" "$D/$k.$3.plug" > "$D/$k.txt"
	rm -f "$D/$k".*.plug
	echo "$0: $(head -1 "$D/$k.txt")"'
