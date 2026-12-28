#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/peak.sh: headroom probe for the mono blipper
# (0001).  The mono blipper's int32 output buffer holds out_L + out_R, so it
# has half the headroom of one stereo blipper.  This rebuilds blipper.c of
# a built tree with a probe (max |output_buffer[s]| seen by the read
# functions), links it into gbdump, runs each ROM and prints the peak.
#
#   peak.sh [ARCHIVE [FRAMES]]   (default gambatte, 1500; ROMS as gates.sh,
#                                 newline-separated; default: bench GB/GBC)
# Output per ROM: "peak=<max |out|> of 2^31 (<percent>)"; for a stereo
# (baseline) archive the peak is per channel.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
A=${1:-gambatte}; FRAMES=${2:-1500}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
BENCHROMS=$FROG2000/build/roms
ROMS=${ROMS:-$(ls "$BENCHROMS"/gb/* "$BENCHROMS"/gbc/*)}
SM=$OUT/small; P=$SM/peak-$A; rm -rf "${P:?}"; mkdir -p "$P"
B=$TREES/$A/libgambatte/libretro/blipper.c
# probe: after every integrator step, record |out[s]| (int64: no overflow).
sed -e 's#^\(\( *\)sum += (out\[s\] >> [12]) - (sum >> 9);\)#\1\n\2{ long long v_ = out[s]; if (v_ < 0) v_ = -v_; if (v_ > frog_peak) frog_peak = v_; }#' \
	"$B" > "$P/blipper.c"
cat >> "$P/blipper.c" <<'EOF'
#include <stdio.h>
static void frog_peak_print(void) { fprintf(stderr, "peak=%lld\n", frog_peak); }
static void __attribute__((constructor)) frog_peak_init(void) { atexit(frog_peak_print); }
EOF
sed -i 's#^\#include "blipper.h"#&\nstatic long long frog_peak;#' "$P/blipper.c"
[ "$(grep -c 'frog_peak = v_' "$P/blipper.c")" -ge 1 ] || { echo "probe not inserted" >&2; exit 1; }
DEFS=$(tr ' ' '\n' < "$OUT/cores/$A.flags" | grep '^-DFROG2000_' | tr '\n' ' ' || true)
${X}gcc $(core_flags O2) $DEFS -std=gnu11 -I"$TREES/$A/libgambatte/libretro" -c "$P/blipper.c" -o "$P/blipper.o"
${X}gcc $(core_flags O2) -std=c11 -I"$LRINC" -c "$HERE/test/gbdump.c" -o "$P/gbdump.o"
# the probe object defines every symbol of the archive's blipper.o, so that
# member is not pulled
${X}g++ $(core_flags O2) -static -no-pie -o "$P/gbdump" "$P/gbdump.o" "$P/blipper.o" \
	"$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>&1 | grep -v 'non-abicalls' || true
printf '%s\n' "$ROMS" | while IFS= read -r rom; do
	[ -n "$rom" ] || continue
	pk=$("$QEMU" -cpu 24Kc "$P/gbdump" "$rom" --frames="$FRAMES" 2>&1 >/dev/null | sed -n 's/^peak=//p')
	awk -v p="$pk" -v r="${rom##*/}" 'BEGIN { printf "%s peak=%s of 2^31 (%.2f%%)\n", r, p, 100 * p / 2147483648 }'
done
