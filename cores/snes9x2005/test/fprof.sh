#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fprof.sh NAME...
#   Per-function cost model of frogbench builds under qemu-user: executed
#   instructions (tools/plugins/liballblocks.so, attributed to the ELF symbol
#   that contains each translated block) and HC15xx L1 misses
#   (contrib/plugins/libcache.so, the caches of tools/costmodel.sh,
#   attributed per instruction address), in one qemu run.  As insns.sh, two
#   runs --warmup=W --frames=0 and --warmup=W --frames=N are subtracted so
#   ROM load and warm-up are excluded; every figure is per frame.
#   Device estimate per function: the cycles of tools/costmodel.sh.
#   ROMS=regex selects keys of $OUT/snes/roms.list, or of ROMLIST=FILE in
#   the same "KEY PATH" format (default: the homebrew
#   ROMs); windows as insns.sh (WARMUP/FRAMES override).
#   Output: $OUT/snes/fprof/<NAME>/<key>.txt
#     FUNCTION INSNS/F DMISS/F IMISS/F CYCLES/F   (sorted by cycles; "TOTAL" row)
#   With two or more NAMEs: $OUT/snes/fprof/<first>--<other>.txt, per ROM the
#   totals and the per-function rows whose modelled cycles differ, with the
#   ratio other/first (FUNCTIONS=regex limits the rows, default all).
#   REUSE=1 keeps the existing tables of a NAME (with the same ROMS) instead
#   of running it again, e.g. to compare a new build with a measured base.
#   CACHE=0 runs without the cache plugin (about 10x faster; the miss
#   columns are 0, so CYCLES is the instructions' part): a quick screen of which
#   functions a ROM runs.  Tables then go to $OUT/snes/fprof-insn/.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
. "$FROG2000/tools/costmodel.sh"
PB=$FROG2000/tools/plugins/liballblocks.so
PC="$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so,$COST_CACHE,limit=100000000"
FP=$OUT/snes/fprof
if [ "${CACHE:-1}" = 0 ]; then PC=; FP=$OUT/snes/fprof-insn; fi
RX=${ROMS:-^homebrew/}
[ $# -ge 1 ] || { echo "usage: fprof.sh NAME..." >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
LIST=${ROMLIST:-$OUT/snes/roms.list}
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
for NAME in "$@"; do
	case $NAME in snes9x2005) BN=snes9x2005-frog2000 ;; *) BN=$NAME ;; esac
	BIN=$OUT/bench/qemu/frogbench-$BN
	[ -x "$BIN" ] || { echo "no $BIN (run build.sh)" >&2; exit 2; }
	D=$FP/$NAME; mkdir -p "$D"
	if [ "${REUSE:-0}" = 1 ] && [ -n "$(ls "$D"/*.txt 2>/dev/null)" ]; then
		echo "$NAME: reusing $(ls "$D"/*.txt | wc -l) tables in $D"; continue
	fi
	SYMS=$D/.syms; ${X}nm -n --defined-only "$BIN" | awk '$2 ~ /^[tTwW]$/ {print $1, $3}' > "$SYMS"
	t0=$(date +%s)
	grep -E "^[^ ]*($RX)" "$LIST" | while read -r k r; do
		echo "$k $r $(window "$k")"
	done | QEMU=$QEMU BIN=$BIN PB=$PB PC=$PC D=$D SYMS=$SYMS xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _); w=$2; n=$3
		for f in 0 "$n"; do
			"$QEMU" -cpu 24Kc -plugin "$PB,inline=on" ${PC:+-plugin "$PC"} -d plugin -D "$D/$k.$f.plug" \
				"$BIN" "$1" --warmup="$w" --frames=$f --nohash > "$D/$k.$f.out" 2>&1 ||
				{ echo "$0 FAIL" >&2; exit 0; }
		done
		gawk -v N="$n" -v K="$0" -v W="$w" "
			function fn(pc,   lo, hi, mid) { lo = 1; hi = ns
				while (lo < hi) { mid = int((lo + hi + 1) / 2); if (sa[mid] <= pc) lo = mid; else hi = mid - 1 }
				return sn[lo] }
			FILENAME == ENVIRON[\"SYMS\"] { ns++; sa[ns] = strtonum(\"0x\" \$1); sn[ns] = \$2; next }
			FNR == 1 { run++; sign = (run == 1) ? -1 : 1; mode = \"\" }
			/^pc, tcount, icount, ecount/ { mode = \"b\"; next }
			/^address, data misses/ { mode = \"d\"; next }
			/^address, fetch misses/ { mode = \"i\"; next }
			/^address, L2 misses/ { mode = \"\"; next }
			mode == \"b\" && /^0x/ { split(\$0, a, /, */); f = fn(strtonum(a[1])); ins[f] += sign * a[3] * a[4]; next }
			(mode == \"d\" || mode == \"i\") && /^0x/ {
				split(\$0, a, /, */); split(a[1], b, / /); f = fn(strtonum(b[1]))
				if (mode == \"d\") dm[f] += sign * a[2]; else im[f] += sign * a[2]; seen[f] = 1; next }
			END {
				for (f in ins) seen[f] = 1
				printf \"# %s warmup=%d frames=%d  per frame: insns dmiss imiss cycles (%s)\n\", K, W, N, ENVIRON[\"COST_TEXT\"]
				for (f in seen) { c = ENVIRON[\"COST_I\"] * ins[f] + ENVIRON[\"COST_D\"] * dm[f] + ENVIRON[\"COST_M\"] * im[f]
					ti += ins[f]; td += dm[f]; tm += im[f]
					if (ins[f] != 0 || dm[f] != 0 || im[f] != 0)
						printf \"%s %.1f %.2f %.2f %.1f\n\", f, ins[f] / N, dm[f] / N, im[f] / N, c / N | \"sort -k5,5gr\" }
				close(\"sort -k5,5gr\")
				printf \"TOTAL %.1f %.2f %.2f %.1f\n\", ti / N, td / N, tm / N, (ENVIRON[\"COST_I\"] * ti + ENVIRON[\"COST_D\"] * td + ENVIRON[\"COST_M\"] * tm) / N
			}" "$SYMS" "$D/$k.0.plug" "$D/$k.$n.plug" > "$D/$k.txt"
		rm -f "$D/$k".*.plug "$D/$k".*.out'
	echo "$NAME: $(ls "$D"/*.txt 2>/dev/null | wc -l) tables, $(( $(date +%s) - t0 )) s -> $D"
done
if [ $# -ge 2 ]; then
	A=$1; shift
	for B in "$@"; do
		C=$FP/$A--$B.txt
		{
			echo "# per ROM: function cycles/frame $A -> $B (ratio), insns/frame and D-misses/frame; FUNCTIONS=${FUNCTIONS:-.}"
			for fa in "$FP/$A"/*.txt; do
				fb=$FP/$B/$(basename "$fa")
				[ -f "$fb" ] || continue
				echo "## $(head -1 "$fa" | cut -d' ' -f2-3) / $(head -1 "$fb" | cut -d' ' -f3)"
				awk -v RX="${FUNCTIONS:-.}" '
					FNR == 1 { f++; next }
					f == 1 { ia[$1] = $2; da[$1] = $3; ca[$1] = $5; k[$1] = 1; next }
					{ ib[$1] = $2; db[$1] = $3; cb[$1] = $5; k[$1] = 1 }
					END {
						for (n in k) {
							if (n != "TOTAL" && (n !~ RX || ca[n] == cb[n])) continue
							r = (ca[n] > 0) ? cb[n] / ca[n] : 0
							printf "%-34s cyc %12.0f -> %12.0f (%7.4f) d %10.0f  ins %11.0f -> %11.0f  dmiss %8.1f -> %8.1f\n",
								n, ca[n], cb[n], r, cb[n] - ca[n], ia[n], ib[n], da[n], db[n]
						}
					}' "$fa" "$fb" | sort -k9,9g
			done
		} > "$C"
		echo "-> $C"
	done
fi
