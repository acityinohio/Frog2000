#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/icopt/train.sh CORE SCENES ORDER_OUT
#   Makes the order of a core (gpsp_multicore, picodrive) in the two caches from
#   scenes of games: the functions, and with DATA=1 the data in .bss too.
#   SCENES: lines "ROM<tab>STATE<tab>SCRIPT<tab>WEIGHT" (STATE: what
#   tools/pr-run.c --save wrote; SCRIPT: its buttons).  Needs $OUT/cores/CORE.a
#   and the player of the same archive ($OUT/player/frog2000-CORE.debug).
#   1. links tools/pr-run.c with the core and its present order;
#   2. traces the executed blocks of 2 frames of each scene (frames 31 and 71);
#   3. lopt2.c looks for the offset (mod 8 KiB,
#      one way of the cache) of every function, SECS seconds long, so that the
#      weighted misses per frame of all scenes get fewer.  Fixed in this:
#      what is not of the core (where the player has it now) and, for
#      gpsp_multicore, the stubs (mips_stub.o, at 0x1d00) and the translated
#      code (at 0, the kernel gives it whole powers of two);
#   4. padorder.py writes the order.  Its offsets hold in every link.
#   5. DATA=1: links again with that order, writes down the data accesses of 2
#      frames of each scene (dtrace.c); dopt.c looks for the offset of every
#      section of .bss, dorder.py adds them to the order.
#   Env: SECS (2400; 0: keep the functions of START), SEED (1), DATA (0),
#   OMP_NUM_THREADS (3), W (work directory, $OUT/order/CORE: keeps the traces),
#   START (an order to start from: only what is in it with an offset; default
#   the present one).
set -eu
I=$(cd "$(dirname "$0")" && pwd)
. "$I/../../../common.sh"
C=$1; SCENES=$2; ORDER_OUT=$3
W=${W:-$OUT/order/$C}; mkdir -p "$W/tr"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
A=$OUT/cores/$C.a; P=$OUT/player/frog2000-$C.debug
for f in "$A" "$P" "$SCENES"; do [ -f "$f" ] || { echo "train.sh: no $f" >&2; exit 2; }; done

gcc -O2 -shared -fPIC -I"$(dirname "$QEMU")/../include" $(pkg-config --cflags glib-2.0) -o "$W/tbtrace.so" "$I/tbtrace.c"
gcc -O3 -march=native -fopenmp -o "$W/lopt2" "$I/lopt2.c" -lm
gcc -O2 -o "$W/uexec" "$I/uexec.c"
gcc -O2 -shared -fPIC -I"$(dirname "$QEMU")/../include" $(pkg-config --cflags glib-2.0) -o "$W/dtrace.so" "$I/dtrace.c"
gcc -O3 -march=native -fopenmp -o "$W/dopt" "$I/dopt.c"

build_lrc > /dev/null
F="$(core_flags O2) -I$FROG2000/lib/include -I$LRINC -DPR_CORE=\"$C\""
${X}gcc $F -c "$FROG2000/tools/pr-run.c" -o "$W/pr-run.o"
${X}gcc $F -c "$FROG2000/lib/src/frog_coreopts.c" -o "$W/coreopts.o"
${X}gcc -O2 -c "$I/nommusim.c" -o "$W/nommusim.o"
${X}g++ -O2 -c "$I/nommusimxx.cpp" -o "$W/nommusimxx.o"
WRAP=; for f in malloc calloc realloc free time gettimeofday clock_gettime; do WRAP=$WRAP,--wrap=$f; done
O=${A%.a}.order; [ -f "$O" ] || O=
link() { # ORDER OUT
	${X}g++ -static -no-pie -Wl,--gc-sections "-Wl$WRAP" -Wl,-Map="$2.map" ${1:+"-Wl,--section-ordering-file=$1"} \
		"$W/pr-run.o" "$W/coreopts.o" "$W/nommusim.o" "$W/nommusimxx.o" "$A" "$OUT/cores/lrc.a" -lm -o "$2" 2>&1 |
		grep -v 'non-abicalls' || true
	[ -s "$2" ]
}
link "$O" "$W/run.new"; mv "$W/run.new.map" "$W/run.map"
cmp -s "$W/run.new" "$W/run" 2>/dev/null || rm -f "$W"/tr/*
mv "$W/run.new" "$W/run"

# the traces
FR=$(${X}nm "$W/run" | awk '$3 == "pr_frame" { print $1 }')
T=; D=
TAB=$(printf '\t')
trace() { # PLUGIN,ARGS RUN OUT  (rom, st, pad: the scene)
	[ -s "$3" ] || {
		setarch -R env -i "$QEMU" -cpu 24Kc -plugin "$1,out=$3.new" \
			"$2" "$rom" --quiet --frames=80 --script="$pad" --load="$st" > /dev/null 2>&1 < /dev/null ||
			{ echo "train.sh: $3 does not run" >&2; exit 1; }
		mv "$3.new" "$3"
	}
}
while IFS=$TAB read -r rom st pad w; do
	case $rom in ''|'#'*) continue ;; esac
	k=$(basename "$st" .st | tr -c 'A-Za-z0-9.\n-' _)
	trace "$W/tbtrace.so,frame_pc=$FR,start=30,n=1,period=40,total=80" "$W/run" "$W/tr/$k.tr"
	T="$T $W/tr/$k.tr:2:$w:0"
done < "$SCENES"

# what can move, and where the rest is
export CORE=$C X
python3 -I "$I/units.py" "$W/run.map" "$A" "$FROG2000/tools/layout/mapunits.py" > "$W/units-core.txt"
python3 -I "$FROG2000/tools/layout/mapunits.py" "$W/run.map" > "$W/units0.txt"
if [ "$C" = gpsp_multicore ]; then
# the core's two caches are the first thing on the heap
JITLO=$(${X}nm "$W/run" | awk '$3 == "_end" { printf "%x", int((strtonum("0x" $1) + 4095) / 4096) * 4096 }')
JITHI=$(printf '%x' $((0x$JITLO + 0x290000)))
export JIT=1 JITLO JITHI
FIRST='*gpsp_multicore*.a:mips_stub.o(.text)'
else FIRST=; fi
python3 -I "$I/fixed.py" "$W/units-core.txt" "$W/units0.txt" "$W/run" "$W/fixed.off" "$P" > "$W/units.txt"
N=$(awk -v p="$FIRST" '$6 == p { print $1 }' "$W/units.txt")
awk -v n="$N" '$1 == n { $5 = 0 } { print }' "$W/units.txt" > "$W/units-s.txt"
{	awk -v n="$N" '$1 != n' "$W/fixed.off"
	awk 'NR == FNR { if ($0 ~ /ALIGN\(8192\)/) { match($0, /0x[0-9a-f]+/); o = substr($0, RSTART + 2, RLENGTH - 2) }
			else { if (o != "") at[$1] = o; o = "" } next }
		$5 == 1 && ($6 in at) { print $1, at[$6] }' "${START:-${O:-/dev/null}}" "$W/units-s.txt"
	[ -z "$N" ] || echo "$N 1d00"
} > "$W/start.off"
"$W/uexec" "$W/units.txt" $(echo "$T" | sed 's/:[^ ]*//g') > "$W/exec.txt"

OFFIN="$W/start.off" OMP_NUM_THREADS=${OMP_NUM_THREADS:-3} nice "$W/lopt2" "$W/units-s.txt" "$W/new.off" "${SECS:-2400}" "${SEED:-1}" $T 2> "$W/lopt2.log"
grep -E '^(start|final)' "$W/lopt2.log" | cut -c1-24
{
	echo "/* $C: the order in the SF2000's L1 caches (16 KiB, 2-way, 16-byte lines):"
	echo "   layout/icopt/train.sh on $(grep -vc '^#' "$SCENES") scenes, ${SECS:-2400} s.  The statements before the sections"
	echo "   put each of them at its address mod 8 KiB in every link.  Pass to ld as"
	echo "   --section-ordering-file; patterns that match nothing are ignored. */"
	python3 -I "$I/padorder.py" "$W/units.txt" "$W/new.off" "$W/exec.txt" "$FIRST"
} > "$ORDER_OUT"

[ "${DATA:-0}" = 1 ] || exit 0
link "$ORDER_OUT" "$W/drun"
FR=$(${X}nm "$W/drun" | awk '$3 == "pr_frame" { print $1 }')
mkdir -p "$W/dtr"; rm -f "$W"/dtr/*
while IFS=$TAB read -r rom st pad w; do
	case $rom in ''|'#'*) continue ;; esac
	k=$W/dtr/$(basename "$st" .st | tr -c 'A-Za-z0-9.\n-' _)
	trace "$W/dtrace.so,frame_pc=$FR,start=40,n=1,period=30,total=80" "$W/drun" "$k"
	D="$D $k:$w"
done < "$SCENES"
python3 -I "$I/dorder.py" units "$A" "$W/drun" "$W/drun.map" "$P" "$W/data" "$W"/dtr/*
OMP_NUM_THREADS=${OMP_NUM_THREADS:-3} nice "$W/dopt" "$W/data.lines" "$W/data.units" "$W/data.off" 6 $D
python3 -I "$I/dorder.py" order "$A" "$W/drun.map" "$W/data" > "$W/data.order"
cat "$W/data.order" >> "$ORDER_OUT"
