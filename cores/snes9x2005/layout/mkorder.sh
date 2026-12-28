#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/mkorder.sh NAME [BUDGET...]
#   Trains the I-cache layout of the frogbench build NAME (an archive name as
#   build.sh writes it, built WITHOUT an ordering file, e.g.
#   VARIANT=fin0 ORDER= ./build.sh -> snes9x2005-fin0) with
#   tools/mkorder.py, from qemu-user profiles over every ROM of $OUT/snes/roms.list.
#   1. relinks $OUT/bench/qemu/frogbench-NAME with a link map (the qemu link
#      of build.sh's link_bench; the result must equal the binary, by nm) and
#      lists its movable input sections (tools/layout/mapunits.py);
#   2. runs every ROM twice under qemu with
#      tools/plugins/liballblocks.so
#      (--warmup=W --frames=0 and --frames=N, insns.sh windows) and turns the
#      difference into a mkorder.py job (layout/orderprof.py), weighted by
#      ROM group (WEIGHTS below: the three homebrew games carry about half);
#   3. runs mkorder.py SYMS BUDGET for each BUDGET (default 24576) and writes
#      $OUT/snes/layout/NAME/order.BUDGET (patterns as ld expects them).
#   PIN_AFTER="pattern ..." appends input-section patterns after mkorder's
#   hot set (e.g. "*(.text.gen_asm_run)": the 65816 asm core is one
#   224,576-byte section, too large for any budget, whose first bytes hold its
#   hottest handlers in gen/order65816.txt order).
#   REUSE=1 keeps existing profiles.  JOBS (3).
#   Install a chosen order with: cp $OUT/snes/layout/NAME/order.B layout/snes9x2005.order
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NAME=$1; shift
[ $# -ge 1 ] || set -- 24576
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PB=$FROG2000/tools/plugins/liballblocks.so
BIN=$OUT/bench/qemu/frogbench-$NAME
A=$OUT/cores/$NAME.a
[ -x "$BIN" ] && [ -f "$A" ] || { echo "no $BIN / $A" >&2; exit 2; }
[ ! -f "$OUT/cores/$NAME.order" ] || { echo "$NAME was linked with an ordering file; train on an unordered build" >&2; exit 2; }
D=$OUT/snes/layout/$NAME; mkdir -p "$D/prof"
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null

# 1. relink with a map, check it is the same binary, list the units
F="$(core_flags O2)"
${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -I"$FROG2000/lib/include" \
	-DFROGBENCH_CORE_ID="\"snes9x2005\"" -c "$FROG2000/bench/frogbench.c" -o "$D/frogbench.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,-Map="$D/link.map" -o "$D/bin" \
	"$D/frogbench.o" "$A" "$OUT/cores/lrc.a" "${LIBFROG:-$OUT/lib/libfrog.a}" -lm 2>&1 |
	grep -v 'linking abicalls files with non-abicalls' || true
${X}nm -n "$D/bin" > "$D/nm.a"; ${X}nm -n "$BIN" > "$D/nm.b"
cmp -s "$D/nm.a" "$D/nm.b" || { echo "relink differs from $BIN" >&2; exit 1; }
python3 -I "$FROG2000/tools/layout/mapunits.py" "$D/link.map" > "$D/units"
python3 -I "$HERE/layout/orderprof.py" syms "$D/units" "$D/syms" "$D/pats"

# 2. profiles
window() { # insns.sh windows
	case $1 in
	homebrew/*) echo "300 300" ;;
	gsu/gsu_alu|gsu/gsu_plot) echo "30 120" ;;
	gsu/*mix*) echo "10 60" ;;
	pl/CHIP/GSU/*) echo "60 60" ;;
	*) echo "300 120" ;;
	esac
}
group() { # KEY -> group of WEIGHTS
	case $1 in
	homebrew/*) echo hb ;;
	gsu/*) echo gsu ;;
	pl/CHIP/*) echo chip ;;
	pl/PPU/*|pl/Plot*) echo ppu ;;
	pl/SPC700/*|pl/CPUTest/SPC700/*|pl/MSU/*) echo snd ;;
	*) echo misc ;;
	esac
}
# total weight per group, shared equally by its ROMs
WEIGHTS=${WEIGHTS:-"hb=18 gsu=4 chip=2 ppu=6 snd=4 misc=3"}
if [ "${REUSE:-0}" != 1 ] || [ -z "$(ls "$D/prof" 2>/dev/null)" ]; then
	rm -f "$D/prof"/*
	while read -r k r; do echo "$k $r $(window "$k")"; done < "$OUT/snes/roms.list" |
	QEMU=$QEMU BIN=$BIN PB=$PB D=$D xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		for f in 0 "$3"; do
			"$QEMU" -cpu 24Kc -plugin "$PB,inline=on" -d plugin -D "$D/prof/$k.$f.blk" \
				"$BIN" "$1" --warmup="$2" --frames=$f --nohash > /dev/null 2>&1 ||
				{ echo "$0 FAIL" >&2; exit 0; }
		done
		mv "$D/prof/$k.$3.blk" "$D/prof/$k.N.blk"'
fi
: > "$D/jobs.txt"
for g in hb gsu chip ppu snd misc; do
	n=0
	while read -r k r; do [ "$(group "$k")" = $g ] && n=$((n + 1)); done < "$OUT/snes/roms.list"
	tw=$(echo " $WEIGHTS " | sed -n "s/.* $g=\([0-9.]*\) .*/\1/p")
	[ $n = 0 ] || [ -z "$tw" ] && continue
	while read -r k r; do
		[ "$(group "$k")" = $g ] || continue
		kk=$(echo "$k" | tr / _)
		w=$(awk -v t="$tw" -v n="$n" 'BEGIN { printf "%.6f", t / n }')
		python3 -I "$HERE/layout/orderprof.py" prof "$D/syms" "$k" "$w" \
			"$D/prof/$kk.0.blk" "$D/prof/$kk.N.blk" > "$D/prof/$kk.res"
		echo "$k $g $w" >> "$D/jobs.txt"
	done < "$OUT/snes/roms.list"
done
echo "$(wc -l < "$D/jobs.txt") jobs ($WEIGHTS)"

# 3. orders
for B in "$@"; do
	python3 -I "$FROG2000/tools/mkorder.py" "$D/syms" "$B" "$D"/prof/*.res 2> "$D/mkorder.$B.log" > "$D/raw.$B"
	{
		echo "/* snes9x2005 I-cache layout: mkorder.py budget $B on $NAME;"
		echo "   qemu instruction profiles, $(wc -l < "$D/jobs.txt") ROMs, weights $WEIGHTS"
		echo "   (cores/snes9x2005/layout/mkorder.sh).  Pass to ld as"
		echo "   --section-ordering-file; patterns that match nothing are ignored. */"
		python3 -I "$HERE/layout/orderprof.py" post "$D/pats" < "$D/raw.$B" |
		if [ -n "${PIN_AFTER:-}" ]; then
			awk -v pins="$PIN_AFTER" '/^}/ { n = split(pins, p, " "); for (i = 1; i <= n; i++) print "  " p[i] "  /* pinned */" } { print }'
		else cat; fi
	} > "$D/order.$B"
	echo "order.$B: $(grep -c '^  ' "$D/order.$B") sections, $(cat "$D/mkorder.$B.log")"
done
