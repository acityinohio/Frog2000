#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/icopt/mkicorder.sh NAME GAMES ORDER_OUT
#   I-cache layout for the SF2000's L1 I-cache (16 KiB, 2-way, 16-byte lines,
#   fitted to device timings; see README.md "Device cost model").  NAME is a built
#   core archive $OUT/cores/NAME.a (any layout; its .order, if present, is
#   used for the traced link).  GAMES: lines "KEY ROM WEIGHT [START TOTAL [ARGS...]]";
#   ARGS are extra frogbench options for that game's trace, e.g. a gameplay
#   save state and input script: --state=PATH --pad=SPEC (no blanks inside).
#   Steps:
#   1. qemu frogbench link of NAME with the NOMMU allocator stand-in
#      (nommusim.c: device-like heap address bits) and a link map;
#   2. units.py: the movable .text input sections (core archive);
#   3. tbtrace.so: per game, the executed translation blocks of 10 windows
#      of 6 frames spread over frames START+1..START+TOTAL (default 600 and
#      1800: frames 601-606, 781-786, ... 2221-2226); give the window of the
#      game's benchmark (homebrew: 120 480, frogbench's warm-up and frames),
#      so that the traces are the frames the layout is measured on;
#   4. lopt: hill-climbing over unit offsets (address mod 8192) on the
#      traces, objective = sum of WEIGHT x simulated I-misses per frame,
#      one run per seed in SEEDS, the best on the full traces wins;
#   5. realize.py: an ld --section-ordering-file that puts gen_asm_run
#      (32-byte aligned) first and every executed core section at its
#      offset, filling gaps with unexecuted core sections (exact sums);
#   6. relinks with it and checks every executed section's offset (lcheck.py).
#   Env: SEEDS ("11 12"), ITERS (5000), STRIDE (4), W (work dir,
#   $OUT/snes/icopt/NAME).  Traces need about 0.3 GB per game.
#   Other cores (round 4): CORE=gpsp_multicore|gambatte|picodrive (archive
#   base name, default snes9x2005); FIRST=PATTERN the unit placed first
#   (default *(.text.gen_asm_run) for snes9x2005, else the executed unit
#   with the largest alignment and the most instructions); DEVBIN=the
#   device frogbench of the same archive and pins: the units that do not
#   move start at their device offsets (fixed.py), so the movable ones are
#   optimised against where the device link really puts frogbench, libfrog
#   and libc; JIT=1: pcs above the binary are the core's mmap'd JIT buffer,
#   fixed at offset 0 mod 8 KiB as on the device (fixed.py).  With DEVBIN
#   or JIT the offsets are absolute: the order's header names FIRST's
#   offset, which the device pins must hold (bench/layout/NAME.pins).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
NAME=$1; GAMES=$2; ORDER_OUT=$3
CORE=${CORE:-snes9x2005}
I=$HERE/layout/icopt
W=${W:-$OUT/snes/icopt/$NAME}; mkdir -p "$W"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
QI=$(dirname "$QEMU")/../include
A=$OUT/cores/$NAME.a
[ -f "$A" ] || { echo "no $A" >&2; exit 2; }
GC="gcc -O2 -shared -fPIC -I$QI $(pkg-config --cflags glib-2.0)"
$GC -o "$W/libtbtrace.so" "$I/tbtrace.c"
$GC -o "$W/libicprof.so" "$I/icprof.c"
gcc -O2 -o "$W/lopt" "$I/lopt.c" -lm
gcc -O2 -o "$W/uexec" "$I/uexec.c"

link() { # ORDERFILE BIN MAP
	OF=${1:+-Wl,--section-ordering-file=$1}
	${X}g++ $F -static -no-pie -Wl,--gc-sections -Wl,-Map="$3" ${OF:+"$OF"} -o "$2" \
		"$W/frogbench.o" "$W/oom.o" "$W/nommusimxx.o" "$W/nommusim.o" "$A" "$OUT/cores/lrc.a" "$OUT/lib/libfrog.a" -lm \
		-Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc -Wl,--wrap=free 2>&1 | grep -v 'non-abicalls' || true
}
build_lrc >/dev/null
F="$(core_flags O2)"
${X}gcc $F -std=c11 -I"$LRINC" -I"$FROG2000/lib/include" -DFROGBENCH_CORE_ID="\"$CORE\"" -c "$FROG2000/bench/frogbench.c" -o "$W/frogbench.o"
${X}g++ $F -std=c++17 -c "$FROG2000/player/oom.cpp" -o "$W/oom.o"
${X}gcc -O2 -c "$I/nommusim.c" -o "$W/nommusim.o"
${X}g++ -O2 -c "$I/nommusimxx.cpp" -o "$W/nommusimxx.o"
O0=${A%.a}.order; [ -f "$O0" ] || O0=
link "$O0" "$W/bin0" "$W/bin0.map"
# cached traces are only valid for the bin0 they were taken on (the traced
# link uses the archive's own .order when there is one): drop them if it changed
S0=$(sha256sum < "$W/bin0" | cut -c1-64)
[ "$(cat "$W/bin0.sha" 2>/dev/null)" = "$S0" ] || { rm -f "$W"/*.tr; echo "$S0" > "$W/bin0.sha"; }
CORE=$CORE X=$X python3 -I "$I/units.py" "$W/bin0.map" "$A" "$FROG2000/tools/layout/mapunits.py" > "$W/units.txt"
python3 -I "$FROG2000/tools/layout/mapunits.py" "$W/bin0.map" > "$W/units0.txt"

RR=$(nm "$W/bin0" | awk '$3=="retro_run"{print $1}')
TR=
while read -r k r w st tot ex; do
	case $k in ''|'#'*) continue ;; esac
	kk=$(echo "$k" | tr / _)
	st=${st:-600}; tot=${tot:-1800}
	[ -s "$W/$kk.tr" ] || "$QEMU" -cpu 24Kc -plugin "$W/libtbtrace.so,frame_pc=$RR,start=$st,n=6,period=$((tot / 10)),total=$tot,out=$W/$kk.tr" \
		"$W/bin0" "$r" --warmup=$st --frames=$tot --nohash ${ex:-} > /dev/null 2>&1
	TR="$TR $W/$kk.tr:$w:${STRIDE:-4}"
done < "$GAMES"
OFFIN=
if [ -n "${DEVBIN:-}" ] || [ "${JIT:-0}" = 1 ]; then
	if [ "${JIT:-0}" = 1 ]; then
		END=$(awk 'END{printf "%x", strtonum("0x"$2)+strtonum("0x"$3)}' "$W/units.txt")
		set -- $(python3 -I -c 'import sys,numpy as n
e=int(sys.argv[1],16); lo=hi=None
for f in sys.argv[2:]:
    p=n.fromfile(f,dtype=n.uint32)[0::2]; p=p[p>=e+0x10000]
    if p.size: lo=p.min() if lo is None else min(lo,p.min()); hi=p.max() if hi is None else max(hi,p.max())
print("%x %x"%(int(lo)&~4095,(int(hi)+4096)&~4095))' "$END" $(echo "$TR" | sed 's/:[^ ]*//g'))
		export JITLO=$1 JITHI=$2
	fi
	mv "$W/units.txt" "$W/units-core.txt"
	X=$X python3 -I "$I/fixed.py" "$W/units-core.txt" "$W/units0.txt" "$W/bin0" "$W/fixed.off" "${DEVBIN:--}" > "$W/units.txt"
	OFFIN=$W/fixed.off
fi
"$W/uexec" "$W/units.txt" $(echo "$TR" | sed 's/:[^ ]*//g') > "$W/exec.txt"

best=; bestc=
for s in ${SEEDS:-11 12}; do
	OFFIN=$OFFIN FULL0=1 "$W/lopt" "$W/units.txt" "$W/off.$s" "${ITERS:-5000}" "$s" $TR > "$W/lopt.$s.log" 2>&1 &
done
wait
for s in ${SEEDS:-11 12}; do
	c=$(awk -v t="$TR" 'BEGIN{n=split(t,a," "); for(i=1;i<=n;i++){split(a[i],b,":"); w[i-1]=b[2]}} /^full game/{s+=w[$3]*$5} END{printf "%.0f", s}' "$W/lopt.$s.log")
	echo "seed $s weighted full misses/frame $c"
	if [ -z "$bestc" ] || [ "$c" -lt "$bestc" ]; then best=$s; bestc=$c; fi
done
if [ -n "${FIRST:-}" ] || [ "$CORE" = snes9x2005 ]; then
	FIRST=$(awk -v p="${FIRST:-*(.text.gen_asm_run)}" '$6==p{print $1}' "$W/units.txt")
else
	FIRST=$(awk 'NR==FNR{x[$1]=$2; next} ($1 in x) && $5==1 && $6 !~ /^\*libc/ {print $4, x[$1], $1}' "$W/exec.txt" "$W/units.txt" | sort -k1,1nr -k2,2nr | awk 'NR==1{print $3}')
fi
[ -n "$FIRST" ] || { echo "mkicorder.sh: no FIRST unit" >&2; exit 2; }
python3 -I "$I/realize.py" "$W/units.txt" "$W/off.$best" "$W/exec.txt" "$FIRST" > "$W/raw.order"
{
	echo "/* $CORE I-cache layout for the SF2000 L1 (16 KiB 2-way 16 B lines):"
	echo "   layout/icopt/mkicorder.sh on $NAME, seed $best of ${SEEDS:-11 12}, ${ITERS:-5000} iterations;"
	echo "   games: $(awk '!/^#/ && NF{printf "%s=%s ", $1, $3}' "$GAMES")"
	[ -z "$OFFIN" ] || echo "   absolute offsets (DEVBIN/JIT): first unit $(awk -v f="$FIRST" '$1==f{print $6}' "$W/units.txt") at 0x$(awk -v f="$FIRST" '$1==f{print $2}' "$W/off.$best") mod 8192 in the device link"
	echo "   Pass to ld as --section-ordering-file; patterns that match nothing are ignored. */"
	cat "$W/raw.order"
} > "$ORDER_OUT"
link "$ORDER_OUT" "$W/bin1" "$W/bin1.map"
python3 -I "$FROG2000/tools/layout/mapunits.py" "$W/bin1.map" > "$W/units1.txt"
python3 -I "$I/lcheck.py" "$W/units0.txt" "$W/units.txt" "$W/off.$best" "$W/exec.txt" "$W/units1.txt" "$FIRST"
