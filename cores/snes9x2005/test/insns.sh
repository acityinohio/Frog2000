#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/insns.sh NAME...
#   qemu-user instruction-count baseline of frogbench builds (NAME as in
#   hashes.sh) on the ROMs of $OUT/snes/roms.list.  For each ROM two runs,
#   --warmup=W --frames=0 and --warmup=W --frames=N, both --nohash; the
#   difference / N is the cost per frame of the core alone (load, warm-up and
#   output hashing excluded), as in tools/qbench.sh.
#   PLUGIN=insn (default)  tests/tcg/plugins/libinsn.so inline counter, every
#                          ROM (ROMS=regex to filter).
#   PLUGIN=cache           contrib/plugins/libcache.so with the HC15xx L1
#                          (I and D 32 KiB, 2-way, 32 B lines, LRU) on the
#                          homebrew and gsu/ ROMs by default; adds D/I misses
#                          and the device estimate
#                          cycles = 2.6*insns + 147*Dmiss + 25*Imiss.
#   Windows W+N unless WARMUP/FRAMES are set: the research windows homebrew
#   300+300, gsu_alu/gsu_plot 30+120, gsu mixes 10+60; pl/CHIP/GSU demos
#   60+60 (they draw continuously from the start and are the slowest ROMs);
#   every other ROM 300+120 (the PeterLemon tests are on their result
#   screen by frame 300).
#   Output: $OUT/snes/insns/<NAME>.<PLUGIN>.txt
#     KEY WARMUP FRAMES INSNS/FRAME [DACC/F DMISS/F IMISS/F CYCLES/F]
#   and, with two or more NAMEs, $OUT/snes/insns/<first>--<other>.<PLUGIN>.txt
#   with the per-ROM ratio other/first of insns (and cycles).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PLUGIN=${PLUGIN:-insn}
case $PLUGIN in
insn)  PL="$WORK/qemu-user/qemu-10.2.2/build/tests/tcg/plugins/libinsn.so,inline=on"
       RX=${ROMS:-.} ;;
cache) PL="$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so,dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=0"
       RX=${ROMS:-^(homebrew|gsu)/} ;;
*) echo "PLUGIN must be insn or cache" >&2; exit 2 ;;
esac
[ $# -ge 1 ] || { echo "usage: insns.sh NAME..." >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
mkdir -p "$OUT/snes/insns"
window() { # KEY -> "W N"
	if [ -n "${WARMUP:-}${FRAMES:-}" ]; then
		echo "${WARMUP:-300} ${FRAMES:-300}"; return
	fi
	case $1 in
	homebrew/*) echo "300 300" ;;
	gsu/gsu_alu|gsu/gsu_plot) echo "30 120" ;;
	gsu/*mix*) echo "10 60" ;;
	pl/CHIP/GSU/*) echo "60 60" ;;
	*) echo "300 120" ;;
	esac
}
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; exit 2; }
	W=$OUT/snes/insns/$NAME.$PLUGIN.d; rm -rf "$W"; mkdir -p "$W"
	t0=$(date +%s)
	grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | while read -r k r; do
		echo "$k $r $(window "$k")"
	done | QEMU=$QEMU BIN=$BIN PL=$PL W=$W PLUGIN=$PLUGIN xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		for f in 0 "$3"; do
			"$QEMU" -cpu 24Kc -plugin "$PL" -d plugin -D "$W/$k.$f.plug" "$BIN" "$1" \
				--warmup="$2" --frames=$f --nohash > "$W/$k.$f.out" 2>&1 || { echo "$0 FAIL" > "$W/$k.row"; exit 0; }
		done
		if [ "$PLUGIN" = insn ]; then
			a=$(sed -n "s/^total insns: //p" "$W/$k.0.plug"); b=$(sed -n "s/^total insns: //p" "$W/$k.$3.plug")
			echo "$0 $2 $3 $(echo "$a $b $3" | awk "{printf \"%.0f\", (\$2-\$1)/\$3}")" > "$W/$k.row"
		else
			a=$(awk "\$1==\"0\" && NF>=7 {print; exit}" "$W/$k.0.plug"); b=$(awk "\$1==\"0\" && NF>=7 {print; exit}" "$W/$k.$3.plug")
			echo "$a|$b" | awk -F"|" -v k="$0" -v w="$2" -v n="$3" "{
				split(\$1,x,\" \"); split(\$2,y,\" \");
				i=(y[5]-x[5])/n; da=(y[2]-x[2])/n; dm=(y[3]-x[3])/n; im=(y[6]-x[6])/n;
				printf \"%s %d %d %.0f %.0f %.0f %.0f %.0f\n\", k, w, n, i, da, dm, im, 2.6*i+147*dm+25*im }" > "$W/$k.row"
		fi
		rm -f "$W/$k".*.plug'
	T=$OUT/snes/insns/$NAME.$PLUGIN.txt
	{
		if [ "$PLUGIN" = insn ]; then echo "# key warmup frames insns/frame  (libinsn inline, qemu -cpu 24Kc, $BIN)"
		else echo "# key warmup frames insns/frame dacc/frame dmiss/frame imiss/frame cycles/frame  (libcache HC15xx L1; cycles=2.6*insns+147*Dmiss+25*Imiss; $BIN)"; fi
		cat "$W"/*.row | LC_ALL=C sort
	} > "$T"
	echo "$NAME: $(grep -vc '^#' "$T") ROMs ($(grep -c FAIL "$T" || true) failed), $(( $(date +%s) - t0 )) s -> $T"
done
if [ $# -ge 2 ]; then
	A=$1; shift
	for B in "$@"; do
		C=$OUT/snes/insns/$A--$B.$PLUGIN.txt
		awk -v A="$A" -v B="$B" -v P="$PLUGIN" '
			FNR == 1 { f++ } /^#/ { next }
			f == 1 { ia[$1] = $4; ca[$1] = $8; next }
			($1 in ia) && ia[$1] > 0 {
				if (P == "insn") printf "%-60s %12.0f %12.0f %7.4f\n", $1, ia[$1], $4, $4 / ia[$1]
				else printf "%-60s %12.0f %12.0f %7.4f %12.0f %12.0f %7.4f\n", $1, ia[$1], $4, $4 / ia[$1], ca[$1], $8, $8 / ca[$1]
			}' "$OUT/snes/insns/$A.$PLUGIN.txt" "$OUT/snes/insns/$B.$PLUGIN.txt" > "$C.tmp"
		{
			if [ "$PLUGIN" = insn ]; then echo "# key insns/frame:$A $B ratio"
			else echo "# key insns/frame:$A $B ratio cycles/frame:$A $B ratio"; fi
			cat "$C.tmp"
		} > "$C"; rm -f "$C.tmp"
		echo "-> $C"
	done
fi
