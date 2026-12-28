#!/bin/sh
# SPDX-License-Identifier: MIT
#
# player/test/qcost.sh CORE ROM [PLAYER [FROGBENCH]]
#   Deterministic per-frame CPU cost of the player's bench mode (docs/design.md
#   §6.10: retro_run, present, audio resample, both output hashes) against
#   the headless frogbench of the same core archive, under the HC15xx cache
#   model (tools/qbench.sh: libcache with the L1 geometry; cycles =
#   2.6 insns + 147 D-miss + 25 I-miss, ms at 918 MHz, the usual cost
#   model).  Each side runs twice (WARMUP+FRAMES and WARMUP+0 frames) and
#   the runs are subtracted, so load and warm-up are excluded.  Every run
#   goes through qemu-mipsel-gate (deterministic: empty environment, stepped
#   clock, fixed AT_RANDOM).
#
#   The player is the qemu FROG_HOST build (default
#   $OUT/player/qemu/frog2000-CORE) run with FROG_HOST_COST=1: the software GE
#   stand-in validates and records every blit and stretch but writes no
#   pixels (on the device the GE does that work, not the CPU), and the
#   stand-in's own per-frame hashes are off.  What is counted is the
#   player's CPU work.  FROG_HOST_HANG_S=3600: the hang watchdog's alarm is
#   wall-clock time and the cache model is slow (60 SNES frames can take
#   more than the default 5 s on a loaded host).
#   An old cost model (2.6 / 147 / 25), kept for comparing two builds with
#   earlier tables of the same script.  The figures in the README and in
#   docs/design.md 6.11 / 7.1 are not from here: SNES core and player link use the
#   4-term model of cores/snes9x2005/layout/retrain/run.sh, the screen paths
#   test/qemu/s17_cost.py.
#   Not modelled: the GE's own time (the staging fence
#   waits for it on the device), the kernel's cache-clean ioctl, cache
#   write-backs (the model counts misses only).
#
#   Prints one line:
#     core rom player_{insns,dmiss,imiss,ms} headless_{...} delta_ms
#   and appends it to $QCOST_TSV when set.  WARMUP (default 300), FRAMES
#   (default 600).  The two output hashes of the measured player run are
#   printed too (they must equal the headless ones: test/run.py t_bench).
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
[ $# -ge 2 ] || { echo "usage: qcost.sh CORE ROM [PLAYER [FROGBENCH]]" >&2; exit 2; }
CORE=$1; ROM=$2
OUT=${OUT:-${FROG2000_OUT:-$FROG2000/build/out}}
WORK=${FROG2000_WORK:-$FROG2000/build/in}
PLAYER=${3:-$OUT/player/qemu/frog2000-$CORE}
FB=${4:-$OUT/player/test/frogbench-$CORE}
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
PLUG=${PLUG:-$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
WARMUP=${WARMUP:-300}
FRAMES=${FRAMES:-600}
case $CORE in
gambatte) SYS=gb ;; quicknes) SYS=nes ;; picodrive) SYS=genesis ;;
snes9x2005) SYS=snes ;; gpsp_multicore) SYS=gba ;;
*) echo "qcost.sh: unknown core $CORE" >&2; exit 2 ;;
esac
case $ROM in *.gbc) SYS=gbc ;; esac
for f in "$PLAYER" "$FB" "$QG" "$PLUG" "$ROM"; do
	[ -e "$f" ] || { echo "qcost.sh: missing $f" >&2; exit 1; }
done
PARGS="dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=0"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/sys"

# frogbench's fixed core options (the player answers the same table; values
# may hold blanks, "GBC only")
: > "$T/opts"
[ ! -x "$OUT/player/test/tools" ] || "$OUT/player/test/tools" opts "$CORE" > "$T/opts"

sumrow() { awk '$1=="sum" || ($1=="0" && NF>=7 && !seen) {seen=1; r=$0} END{print r}' "$1"; }

prun() { # frames tag
	(cd "$T" && "$QG" -cpu hc15xx -E FROG_HOST_COST=1 -E FROG_HOST_HANG_S=3600 -plugin "$PLUG,$PARGS" -d plugin \
		-D "$T/p$2.plugin" "$PLAYER" --system="$SYS" --rom="$ROM" --key=game \
		--bench="$1,$WARMUP" > "$T/p$2.out" 2> "$T/p$2.err") ||
		{ echo "qcost.sh: player run failed ($1 frames)" >&2; tail -n 20 "$T/p$2.err" >&2; exit 1; }
}
hrun() { # frames tag
	n=$1; tag=$2
	set -- "$FB" "$ROM" --warmup="$WARMUP" --frames="$n" --system="$T/sys"
	while IFS= read -r kv; do set -- "$@" --opt "$kv"; done < "$T/opts"
	(cd "$T" && "$QG" -cpu hc15xx -plugin "$PLUG,$PARGS" -d plugin -D "$T/h$tag.plugin" \
		"$@" > "$T/h$tag.out" 2> "$T/h$tag.err") ||
		{ echo "qcost.sh: headless run failed ($n frames)" >&2; tail -n 20 "$T/h$tag.err" >&2; exit 1; }
}
prun 0 a; prun "$FRAMES" b; hrun 0 a; hrun "$FRAMES" b

delta() { # a b -> insns dmiss imiss ms
	echo "$(sumrow "$1")|$(sumrow "$2")" | awk -F'|' -v N="$FRAMES" '{
		split($1,x," "); split($2,y," ");
		ins=(y[5]-x[5])/N; dm=(y[3]-x[3])/N; im=(y[6]-x[6])/N;
		printf "%.0f %.1f %.1f %.4f", ins, dm, im, (2.6*ins+147*dm+25*im)/918000 }'
}
P=$(delta "$T/pa.plugin" "$T/pb.plugin")
H=$(delta "$T/ha.plugin" "$T/hb.plugin")
PH=$(grep '^hash=v2' "$T/pb.out" || echo hash=none)
HH=$(grep '^hash=v2' "$T/hb.out" || echo hash=none)
same=no; [ "$PH" = "$HH" ] && same=yes
GEO=$(sed -n 's/.*geometry=\([0-9x]*\).*/\1/p' "$T/pb.out")
SPLIT=$(grep '^player_split' "$T/pb.out" | sed 's/^player_split //; s/ /,/g')
LINE=$(echo "$P $H" | awk -v c="$CORE" -v r="$(basename "$ROM")" -v g="$GEO" -v s="$same" '{
	printf "%s\t%s\t%s\tplayer insns=%s dmiss=%s imiss=%s ms=%s\theadless insns=%s dmiss=%s imiss=%s ms=%s\tdelta_ms=%.4f\thash_equal=%s",
		c, r, g, $1, $2, $3, $4, $5, $6, $7, $8, $4-$8, s }')
echo "$LINE"
echo "  player $PH"
echo "  headless $HH"
[ -z "${QCOST_TSV:-}" ] || printf '%s\t%s\n' "$LINE" "$SPLIT" >> "$QCOST_TSV"
