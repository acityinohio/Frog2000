#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpucycles.sh NAME...
#   Modelled 65816 time of frogbench builds: the cpu bucket of cpucost.sh
#   (run it first for the same NAMEs and ROMS; its per-symbol instruction
#   counts $OUT/snes/cpucost/NAME.d/*.fn are reused) plus the D- and I-cache
#   misses of the same symbols, from qemu's contrib/plugins/libcache.so with
#   the HC15xx L1 (I and D 32 KiB, 2-way, 32 B lines, LRU) and every missing
#   instruction listed (limit=1000000), attributed to the ELF symbol (local
#   ones included: the asm core's GA_* handlers) that contains it.  Per ROM
#   two runs --warmup=W --frames=0 / --frames=N, the difference / N per frame;
#   device estimate cycles = 2.6*insns + 147*Dmiss + 25*Imiss (insns.sh).
#   ROMS=regex as cpucost.sh (default homebrew and gsu/), windows as insns.sh.
#   Output: $OUT/snes/cpucycles/<NAME>.txt
#     KEY CPU_INSN/F CPU_DMISS/F CPU_IMISS/F CPU_CYC/F TOTAL_CYC/F
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PL="$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so,dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=1000000"
RX=${ROMS:-^(homebrew|gsu)/}
[ $# -ge 1 ] || { echo "usage: cpucycles.sh NAME..." >&2; exit 2; }
window() { # KEY -> "W N" (insns.sh windows)
	if [ -n "${WARMUP:-}${FRAMES:-}" ]; then echo "${WARMUP:-300} ${FRAMES:-300}"; return; fi
	case $1 in
	homebrew/*) echo "300 300" ;;
	gsu/gsu_alu|gsu/gsu_plot) echo "30 120" ;;
	gsu/*mix*) echo "10 60" ;;
	pl/CHIP/GSU/*) echo "60 60" ;;
	*) echo "300 120" ;;
	esac
}
mkdir -p "$OUT/snes/cpucycles"
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	CC=$OUT/snes/cpucost/$NAME.d
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; exit 2; }
	[ -d "$CC" ] || { echo "no $CC (run cpucost.sh $NAME first)" >&2; exit 2; }
	D=$OUT/snes/cpucycles/$NAME.d; rm -rf "$D"; mkdir -p "$D"
	${X}nm -n --defined-only "$BIN" | awk '$2 ~ /^[tTwW]$/ {print $1, $3}' > "$D/.syms"
	grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | while read -r k r; do
		echo "$k $r $(window "$k")"
	done | QEMU=$QEMU BIN=$BIN PL=$PL D=$D CC=$CC PY="$HERE/test/cpucycles.py" xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		[ -f "$CC/$k.fn" ] || { echo "$0: no $CC/$k.fn" >&2; exit 0; }
		for f in 0 "$3"; do
			"$QEMU" -cpu 24Kc -plugin "$PL" -d plugin -D "$D/$k.$f.plug" "$BIN" "$1" \
				--warmup="$2" --frames=$f --nohash > /dev/null 2>&1 || { echo "$0 FAIL" >&2; exit 0; }
		done
		python3 -I "$PY" "$0" "$3" "$D/.syms" "$CC/$k.fn" "$D/$k.0.plug" "$D/$k.$3.plug" > "$D/$k.row"
		rm -f "$D/$k".*.plug'
	{
		echo "# $NAME: KEY CPU_INSN/F CPU_DMISS/F CPU_IMISS/F CPU_CYC/F TOTAL_CYC/F  (cpu bucket of cpucost.sh; libcache HC15xx L1; 2.6*i+147*dm+25*im)"
		cat "$D"/*.row 2>/dev/null | LC_ALL=C sort
	} > "$OUT/snes/cpucycles/$NAME.txt"
	echo "$NAME: $(cat "$D"/*.row 2>/dev/null | wc -l) ROMs -> $OUT/snes/cpucycles/$NAME.txt"
done
