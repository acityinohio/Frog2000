#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/qcost.sh NAME [ROM...]
#   Deterministic per-frame cost of a gpSP multicore build under qemu-user
#   (hc15xx model) with the HC15xx L1 cache model: runs the repository's
#   tools/qbench.sh (two instrumented runs subtracted, so load and warm-up are
#   excluded; a third run prints the hashes) on frogbench-NAME and appends
#   one row per ROM to $OUT/gba/cost/NAME.tsv:
#     rom warmup frames insns/frame dmiss/frame imiss/frame est_cycles est_ms hashes
#   est_cycles = 2.6*insns + 147*dmiss + 25*imiss (the cost model of docs/hardware.md);
#   est_ms at 918 MHz.  WARMUP (default 600: past the 360-frame splash) and
#   FRAMES (default 1800).  ROMs default to the homebrew (tigermoth, voxelburg).
#
#   Reproducible to the instruction and the cache miss: every qemu run goes
#   through qemu-mipsel-gate (empty guest environment, guest wall clock 0,
#   stepped monotonic clock, fixed AT_RANDOM: before this the guest stack
#   moved with the host environment and the splash drew the host date,
#   about 1% noise in dmiss, and frogbench's sort of its host-timed frame
#   times added about 0.03% noise in insns), the binary
#   and ROM are reached through fixed paths (RUN/frogbench and
#   RUN/rom/<name>, so the guest argv, and with it the stack layout, is the
#   same for every build), and each run has its own empty cwd, system and
#   save directory (RUN/d: no .sav from the previous run, nothing in
#   /tmp/frogbench).  Two runs of the same build give identical rows
#   (test/selftest.sh checks this).
#
#   The guest sees two host paths whose length moves the cost (the stack
#   layout, and with it D-misses, shifts with them), so qcost pins both,
#   whatever OUT, FB and TMPDIR are:
#   - RUN, in argv and --system/--save and as the cwd: a fresh directory of
#     exactly QCOST_PATHLEN characters (default 63, the length of the
#     default $OUT/gba/cost/run that qcost used before), made under
#     ${TMPDIR:-/tmp} (resolved with pwd -P) and padded with 'r'.
#   - the binary's resolved path, which qemu-user puts on the guest stack
#     (it resolves RUN/frogbench): the binary is copied, not linked, to a
#     path of exactly QCOST_EXELEN characters (default: the length of the
#     default FB under the default OUT, $OUT/bench/qemu/frogbench-$BN with
#     OUT=build/out; 91 for
#     gpsp_multicore-base, 93 for gpsp_multicore), and RUN/frogbench is a
#     link to that copy.
#   So every row recorded under the default OUT with the default FB
#   reproduces exactly under any other OUT, FB location or TMPDIR (checked
#   with test/baseline/gpsp_multicore-base.cost.tsv from a private
#   OUT and a private 107-character FB, and the shipped build's W600 rows
#   behind README.md's Cost table, $OUT/gba/g9/cost/hb-w600-gpsp_multicore.tsv,
#   from a private copy of the binary).  Before this,
#   voxelburg dmiss of the base was 5997 with a private OUT's run
#   directory and 5988 with a private OUT's binary, against 5990.  Rows
#   recorded earlier under a non-default OUT or with an FB
#   outside the default path may differ slightly in dmiss.  Because the
#   default length follows the build's name, rows of two builds whose
#   names differ in length carry a few misses of this effect; set the
#   same QCOST_EXELEN for both to level it.  The ROM is opened through
#   RUN/rom/<name>; its own location does not reach the guest.
#   Rows are appended under $OUT/gba/cost/.lock, so runs into one TSV are
#   serialised.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NAME=$1; shift
case $NAME in gpsp_multicore) BN=gpsp_multicore-frog2000 ;; *) BN=$NAME ;; esac
FBB=${FB:-$OUT/bench/qemu/frogbench-$BN}
# the default OUT of ../common.sh, for the default QCOST_EXELEN (see above)
QCOST_DEFOUT=$FROG2000/build/out
GBAROMS=${GBAROMS:-$FROG2000/build/roms/gba}
[ $# -gt 0 ] || set -- "$GBAROMS"/*.gba
[ -x "$FBB" ] || { echo "no $FBB" >&2; exit 1; }
export WARMUP=${WARMUP:-600} FRAMES=${FRAMES:-1800}
QG=${QEMU_GATE:-$OUT/qemu-hc15xx/inst/bin/qemu-mipsel-gate}
export QEMU_CPU=${QEMU_CPU:-hc15xx}
export PLUG=${PLUG:-$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
C=$OUT/gba/cost
mkdir -p "$C"
TSV=${COST_TSV:-$C/$NAME.tsv}
exec 8>"$C/.lock"
flock 8
# the run directory and the binary at fixed path lengths (see above)
L=${QCOST_PATHLEN:-63}
LE=${QCOST_EXELEN:-$((${#QCOST_DEFOUT} + ${#BN} + 22))}
RB=$(mktemp -d "${TMPDIR:-/tmp}/qcost.XXXXXX")
trap 'rm -rf "$RB"' EXIT
RB=$(cd "$RB" && pwd -P)
pad=$((L - ${#RB} - 1))
[ "$pad" -ge 1 ] || { echo "qcost.sh: $RB is too long for a $L-character run directory (set TMPDIR)" >&2; exit 1; }
RUN=$RB/$(printf '%*s' "$pad" '' | tr ' ' r)
[ "${#RUN}" -eq "$L" ] || { echo "qcost.sh: run directory length ${#RUN}, want $L" >&2; exit 1; }
padE=$((LE - ${#RB} - 3))
[ "$padE" -ge 1 ] || { echo "qcost.sh: $RB is too long for a $LE-character binary path (set TMPDIR)" >&2; exit 1; }
mkdir -p "$RUN/rom" "$RB/x"
EXE=$RB/x/$(printf '%*s' "$padE" '' | tr ' ' f)
[ "${#EXE}" -eq "$LE" ] || { echo "qcost.sh: binary path length ${#EXE}, want $LE" >&2; exit 1; }
cp "$FBB" "$EXE"; chmod 755 "$EXE"
ln -s "$EXE" "$RUN/frogbench"
# qbench.sh runs "$QEMU" -cpu ... BINARY ROM ARGS; this wrapper gives each
# run a fresh empty directory as cwd, system and save dir.
cat > "$RUN/qemu" <<W
#!/bin/sh
rm -rf "$RUN/d"; mkdir "$RUN/d"; cd "$RUN/d" || exit 1
exec "$QG" "\$@" --system="$RUN/d" --save="$RUN/d"
W
chmod +x "$RUN/qemu"
export QEMU=$RUN/qemu
[ -f "$TSV" ] || printf 'rom\tcpu\twarmup\tframes\tinsns\tdmiss\timiss\test_cycles\test_ms\thashes\n' > "$TSV"
for r in "$@"; do
	rm -f "$RUN/rom/"*; ln -s "$(realpath "$r")" "$RUN/rom/$(basename "$r")"
	o=$("$FROG2000/tools/qbench.sh" "$RUN/frogbench" "$RUN/rom/$(basename "$r")")
	echo "$o" | awk -v rom="$(basename "$r" .gba)" -v cpu="$QEMU_CPU" -v w="$WARMUP" -v f="$FRAMES" '
		/insns\/frame=/ { for (i=1; i<=NF; i++) { split($i, kv, "="); v[kv[1]]=kv[2] } }
		/^core=/ { h=$0; sub(/.*hash=v2 /, "", h); sub(/ *$/, "", h) }
		END { c=2.6*v["insns/frame"]+147*v["dmiss/frame"]+25*v["imiss/frame"]
			printf "%s\t%s\t%s\t%s\t%d\t%d\t%d\t%d\t%.3f\t%s\n", rom, cpu, w, f,
				v["insns/frame"], v["dmiss/frame"], v["imiss/frame"], c, c/918000, h }' | tee -a "$TSV"
done
