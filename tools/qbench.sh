#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/qbench.sh BINARY ROM [frogbench args...]
#
# Deterministic cost of N frames of a frogbench binary under qemu-user with
# the caches and costs of tools/costmodel.sh (fitted to a console).  Two runs
# are subtracted so ROM load and warm-up are excluded.  Prints:
#   insns dmiss imiss est_cycles est_ms_per_frame hashes
# It is a model: the binary for qemu has its functions at other places than
# the one for the console, and a few places decide about 0.3 ms a frame.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
BIN=$1; ROM=$2; shift 2
# WORK holds the qemu-user build (qemu-user/inst, qemu-user/qemu-10.2.2), as
# for cores/common.sh; QEMU and PLUG override the two paths.
WORK=${FROG2000_WORK:-$FROG2000/build/in}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
PLUG=${PLUG:-$WORK/qemu-user/qemu-10.2.2/build/contrib/plugins/libcache.so}
WARMUP=${WARMUP:-300}
FRAMES=${FRAMES:-600}
. "$FROG2000/tools/costmodel.sh"
CPU=${QEMU_CPU:-24Kc}		# 4Km stops at the ext and ins of PicoDrive and gpSP
PARGS="$COST_CACHE,limit=${LIMIT:-0}"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

run() { # frames outfile [frogbench args...]
	f=$1; o=$2; shift 2
	"$QEMU" -cpu "$CPU" -plugin "$PLUG,$PARGS" -d plugin -D "$o.plugin" \
		"$BIN" "$ROM" --warmup="$WARMUP" --frames="$f" "$@" >"$o.out" 2>"$o.err" || {
		echo "run failed ($f frames):" >&2; tail -20 "$o.err" >&2; exit 1; }
}
# sum row: core#, daccess, dmiss, drate, iaccess, imiss, irate
sumrow() { awk '$1=="sum" || ($1=="0" && NF>=7 && !seen) {seen=1; r=$0} END{print r}' "$1.plugin"; }

# Cost runs skip output hashing so only the core is counted; a third,
# uninstrumented run produces the output hashes (the bit-exactness oracle).
run 0 "$tmp/a" --nohash "$@"
run "$FRAMES" "$tmp/b" --nohash "$@"
"$QEMU" -cpu "$CPU" "$BIN" "$ROM" --warmup="$WARMUP" --frames="$FRAMES" "$@" >"$tmp/c.out" 2>"$tmp/c.err" || {
	echo "hash run failed:" >&2; tail -20 "$tmp/c.err" >&2; exit 1; }
a=$(sumrow "$tmp/a"); b=$(sumrow "$tmp/b")
[ -n "$a" ] && [ -n "$b" ] || { echo "no cache report" >&2; cat "$tmp/b.plugin" >&2; exit 1; }
echo "$a|$b" | awk -F'|' -v N="$FRAMES" -v MHZ="$COST_MHZ" '{
	split($1,x," "); split($2,y," ");
	ins=y[5]-x[5]; dm=y[3]-x[3]; im=y[6]-x[6]; da=y[2]-x[2];
	cyc=ENVIRON["COST_I"] * ins + ENVIRON["COST_D"] * dm + ENVIRON["COST_M"] * im;
	printf "frames=%d insns/frame=%.0f dacc/frame=%.0f dmiss/frame=%.0f imiss/frame=%.0f est_cycles/frame=%.0f est_ms/frame=%.3f est_fps=%.1f\n",
		N, ins/N, da/N, dm/N, im/N, cyc/N, cyc/N/(MHZ*1000), N*MHZ*1e6/cyc }'
grep -E '^(core|hash=|geometry|rom)' "$tmp/c.out" | tr '\n' ' '; echo
if [ "${LIMIT:-0}" != 0 ]; then
	sed -n '/address, data misses/,$p' "$tmp/b.plugin"
fi
