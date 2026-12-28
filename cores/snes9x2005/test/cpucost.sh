#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpucost.sh NAME...
#   Host (MIPS) instructions per emulated 65816 instruction of frogbench
#   builds under qemu-user
#   ("the cpu bucket divided by the number of Op* handler calls").
#   Per ROM two runs --warmup=W --frames=0 and --warmup=W --frames=N with the
#   tools/plugins/liballblocks.so (inline); every translated block is
#   attributed to the ELF symbol that contains it and the difference / N is
#   the cost per frame.  Buckets (research profcat2.py, plus the generated
#   core's own symbols):
#     cpu     Op*, S9xMainLoop*, gen_*, GA_* (cpu_gen_asm.c), CPUShutdown, S9xGet/SetByte/Word,
#             S9xGetMemPointer, S9xSetPCBase, S9xOpcode_IRQ/NMI, ADC/SBC
#             helpers, addressing helpers, S9xDoHBlankProcessing*
#     hblank  S9xDoHBlankProcessing* alone (per line, not per instruction)
#     io      S9xGetPPU/SetPPU/GetCPU/SetCPU (register handlers)
#   The 65816 instruction count of the same frames (W..W+N-1) comes from a
#   -DCPU_TRACE build run with SNES_TRACE (TRACE=name, default
#   snes9x2005-trace-ref; cached in $OUT/snes/cpucost/count/).
#   ROMS=regex selects keys of $OUT/snes/roms.list (default homebrew and
#   gsu/ ROMs); windows as insns.sh (WARMUP/FRAMES override).
#   Output: $OUT/snes/cpucost/<NAME>.txt
#     KEY W N TOTAL/F CPU/F HBLANK/F IO/F INSN65/F CPU/INSN (CPU-HBLANK)/INSN
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PB=$FROG2000/tools/plugins/liballblocks.so
RX=${ROMS:-^(homebrew|gsu)/}
TRACE=${TRACE:-snes9x2005-trace-ref}
[ $# -ge 1 ] || { echo "usage: cpucost.sh NAME..." >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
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
CD=$OUT/snes/cpucost/count; mkdir -p "$CD"
TB=$OUT/bench/qemu/frogbench-$TRACE
# 65816 instructions per frame over W..W+N-1 (one traced run per ROM and window)
grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | while read -r k r; do
	set -- $(window "$k"); w=$1; n=$2
	c=$CD/$(echo "$k" | tr / _).$w.$n
	[ -s "$c" ] || echo "$k $r $w $n $c"
done | QEMU=$QEMU TB=$TB xargs -r -P"${JOBS:-3}" -L1 sh -c '
	[ -x "$TB" ] || { echo "no $TB" >&2; exit 1; }
	SNES_TRACE=$4.dig "$QEMU" -cpu 24Kc "$TB" "$1" --warmup=0 --frames=$(($2 + $3)) --nohash > /dev/null 2>&1 ||
		{ echo "$0: traced run failed" >&2; exit 1; }
	awk -v W=$2 -v N=$3 "/^F / { for (i = 2; i <= NF; i++) { split(\$i, x, \"=\"); v[x[1]] = x[2] }
		if (v[\"frame\"] >= W && v[\"frame\"] < W + N) { ci += v[\"cpu_insns\"]; it += v[\"cpu_ints\"]; m++ } }
		END { if (m != N) exit 1; printf \"%.1f %.2f\n\", ci / N, it / N }" $4.dig > $4.tmp && mv $4.tmp $4
	rm -f $4.dig'
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; exit 2; }
	D=$OUT/snes/cpucost/$NAME.d; rm -rf "$D"; mkdir -p "$D"
	SYMS=$D/.syms; ${X}nm -n --defined-only "$BIN" | awk '$2 ~ /^[tTwW]$/ {print $1, $3}' > "$SYMS"
	t0=$(date +%s)
	grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | while read -r k r; do
		echo "$k $r $(window "$k")"
	done | QEMU=$QEMU BIN=$BIN PB=$PB D=$D SYMS=$SYMS CD=$CD xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _); w=$2; n=$3
		for f in 0 "$n"; do
			"$QEMU" -cpu 24Kc -plugin "$PB,inline=on" -d plugin -D "$D/$k.$f.plug" \
				"$BIN" "$1" --warmup="$w" --frames=$f --nohash > "$D/$k.$f.out" 2>&1 ||
				{ echo "$0 FAIL" >&2; exit 0; }
		done
		gawk -v N="$n" -v K="$0" -v W="$w" -v C="$(cat "$CD/$k.$w.$n")" "
			function fn(pc,   lo, hi, mid) { lo = 1; hi = ns
				while (lo < hi) { mid = int((lo + hi + 1) / 2); if (sa[mid] <= pc) lo = mid; else hi = mid - 1 }
				return sn[lo] }
			function cat(n) {
				if (n ~ /^S9xDoHBlank/) return \"hblank\"
				if (n ~ /^(S9xGetPPU|S9xSetPPU|S9xGetCPU|S9xSetCPU)\$/) return \"io\"
				if (n ~ /^Op/ || n ~ /^S9xMainLoop/ || n ~ /^gen_/ || n ~ /^GA_/ || n ~ /Indirect|Direct|Absolute|Immediate|Stack|Relative/ ||
				    n ~ /^(CPUShutdown|S9xGetByte|S9xGetWord|S9xSetByte|S9xSetWord|S9xGetMemPointer|S9xSetPCBase|S9xOpcode_IRQ|S9xOpcode_NMI|ADC16|SBC16|ADC8|SBC8)\$/) return \"cpu\"
				return \"other\" }
			FILENAME == ENVIRON[\"SYMS\"] { ns++; sa[ns] = strtonum(\"0x\" \$1); sn[ns] = \$2; next }
			FNR == 1 { run++; sign = (run == 1) ? -1 : 1; mode = \"\" }
			/^pc, tcount, icount, ecount/ { mode = \"b\"; next }
			mode == \"b\" && /^0x/ { split(\$0, a, /, */); f = fn(strtonum(a[1])); v = sign * a[3] * a[4]
				tot += v; b[cat(f)] += v; fi[f] += v; next }
			END {
				split(C, c, \" \"); cpu = b[\"cpu\"] + b[\"hblank\"]
				printf \"%s %d %d %.0f %.0f %.0f %.0f %.1f %.1f %.1f\n\", K, W, N, tot / N, cpu / N, b[\"hblank\"] / N,
					b[\"io\"] / N, c[1], cpu / N / c[1], b[\"cpu\"] / N / c[1] > (ENVIRON[\"D\"] \"/\" K2 \".row\")
				for (f in fi) if (fi[f] != 0) printf \"%s %.1f %s\n\", f, fi[f] / N, cat(f) | \"sort -k2,2gr > \" ENVIRON[\"D\"] \"/\" K2 \".fn\"
			}" K2="$k" "$SYMS" "$D/$k.0.plug" "$D/$k.$n.plug"
		rm -f "$D/$k".*.plug "$D/$k".*.out'
	{
		echo "# $NAME: KEY W N TOTAL/F CPU/F HBLANK/F IO/F INSN65/F CPU/INSN (CPU-HBLANK)/INSN  (MIPS insns, liballblocks, qemu -cpu 24Kc)"
		cat "$D"/*.row 2>/dev/null | LC_ALL=C sort
	} > "$OUT/snes/cpucost/$NAME.txt"
	echo "$NAME: $(cat "$D"/*.row 2>/dev/null | wc -l) ROMs, $(( $(date +%s) - t0 )) s -> $OUT/snes/cpucost/$NAME.txt"
done
