#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/qbench.sh BINARY ROM [frogbench args...]
#
# Deterministic cost of N frames of a frogbench binary under qemu-user with
# a cache model of the SF2000's HC15xx L1 caches (CP0 Config1 0x00d96c9e:
# I and D 32 KiB each, 2-way, 32-byte lines).  Two runs are subtracted so
# ROM load and warm-up are excluded.  Prints:
#   insns dmiss imiss est_cycles est_ms_per_frame hashes
# est_cycles = insns + MISS_PENALTY * (dmiss + imiss); MISS_PENALTY is a
# placeholder until calibrated against wall-clock numbers from the device.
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
MISS_PENALTY=${MISS_PENALTY:-60}
MHZ=${MHZ:-918}
CPU=${QEMU_CPU:-4Km}
PARGS="dcachesize=32768,dassoc=2,dblksize=32,icachesize=32768,iassoc=2,iblksize=32,evict=lru,limit=${LIMIT:-0}"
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
echo "$a|$b" | awk -F'|' -v P="$MISS_PENALTY" -v N="$FRAMES" -v MHZ="$MHZ" '{
	split($1,x," "); split($2,y," ");
	ins=y[5]-x[5]; dm=y[3]-x[3]; im=y[6]-x[6]; da=y[2]-x[2];
	cyc=ins+P*(dm+im);
	printf "frames=%d insns/frame=%.0f dacc/frame=%.0f dmiss/frame=%.0f imiss/frame=%.0f est_cycles/frame=%.0f est_ms/frame=%.3f est_fps=%.1f\n",
		N, ins/N, da/N, dm/N, im/N, cyc/N, cyc/N/(MHZ*1000), N*MHZ*1e6/cyc }'
grep -E '^(core|hash=|geometry|rom)' "$tmp/c.out" | tr '\n' ' '; echo
if [ "${LIMIT:-0}" != 0 ]; then
	sed -n '/address, data misses/,$p' "$tmp/b.plugin"
fi
