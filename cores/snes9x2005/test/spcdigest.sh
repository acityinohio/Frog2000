#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/spcdigest.sh [build] [ROM_REGEX]
#   Non-trace check of the SPC700 catch-up (patch 0007, -DSPC_CATCHUP).
#   The lockstep (test/lockstep.sh) needs -DCPU_TRACE builds, in which the
#   generated asm core dispatches through its shared fetch path; the
#   inline dispatch tails of the non-trace asm build (each records its own
#   lockstep target) only run in non-trace builds.  test/spcdigest.patch
#   (-DSPC_DIGEST) folds the SPC700 state (cycles, PC, registers, flags,
#   APUExecuting, WaitCounter, ports, timers) into a digest at every 65816
#   access to $2140-$217F, after the sync, and the state plus the 64 KiB
#   SPC700 RAM into a second digest at every frame end; frogbench prints
#   both (core_stats).  Builds, all with the full patch series plus that
#   patch ("build" rebuilds them):
#     dg-ref   -DGSU_ASM                                 (original lockstep)
#     dg-asm   -DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP
#     dg-gen   -DGSU_ASM -DCPU_GEN -DSPC_CATCHUP
#     dg-c     -DGSU_ASM -DSPC_CATCHUP
#     dg-def   the shipped FROG2000_DEFS (0025's asm replay runs only here and
#              in the shipped build: CPU_TRACE builds use the C loops)
#   (BUILDS="ref def" limits the set; ref is needed)
#   and runs each on every ROM of $OUT/snes/roms.list matching ROM_REGEX
#   (default all) with test/hashes.sh's windows (1200 frames, 2400 for
#   CPUTest/SPC700).  A ROM passes when the catch-up builds print the
#   reference's digests and frame/audio hashes.  Output
#   $OUT/snes/spcdigest/{<build>.txt,summary.txt}; exit 1 on any difference.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
D=$OUT/snes/spcdigest; mkdir -p "$D"
BUILDS=${BUILDS:-ref asm gen c def}
DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
if [ "${1:-}" = build ]; then
	shift
	for b in $BUILDS; do
		case $b in
		ref) d="-DGSU_ASM -DSPC_DIGEST" ;;
		asm) d="-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DSPC_DIGEST" ;;
		gen) d="-DGSU_ASM -DCPU_GEN -DSPC_CATCHUP -DSPC_DIGEST" ;;
		c)   d="-DGSU_ASM -DSPC_CATCHUP -DSPC_DIGEST" ;;
		def) d="$DEFS0 -DSPC_DIGEST" ;;
		esac
		VARIANT=dg-$b DEFS="$d" EXTRA_PATCHES="$HERE/test/spcdigest.patch" \
			sh "$HERE/build.sh" > "$D/build-$b.log" 2>&1 || { tail "$D/build-$b.log" >&2; exit 1; }
	done
fi
RX=${1:-.}
[ -f "$OUT/snes/roms.list" ] || "$HERE/test/roms.sh" >/dev/null
for b in $BUILDS; do
	BIN=$OUT/bench/qemu/frogbench-snes9x2005-dg-$b
	[ -x "$BIN" ] || { echo "no $BIN (spcdigest.sh build)" >&2; exit 2; }
	W=$D/$b.d; rm -rf "$W"; mkdir -p "$W"
	grep -E "^[^ ]*($RX)" "$OUT/snes/roms.list" | awk '{print $1, $2, ($1 ~ /CPUTest\/SPC700\//) ? 2400 : 1200}' |
	QEMU=$QEMU BIN=$BIN W=$W xargs -P"${JOBS:-3}" -L1 sh -c '
		k=$(echo "$0" | tr / _)
		"$QEMU" -cpu 24Kc "$BIN" "$1" --warmup=0 --frames="$2" > "$W/$k.out" 2>&1
		h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
		s=$(sed -n "s/^core_stats //p" "$W/$k.out")
		echo "$0 ${h:-- -} ${s:-no-stats}" > "$W/$k.row"'
	cat "$W"/*.row | LC_ALL=C sort > "$D/$b.txt"
done
awk 'FNR == 1 { f++ } f == 1 { r[$1] = $0; next } { n[FILENAME]++; if (r[$1] != $0) { d[FILENAME]++; if (!(FILENAME in first)) first[FILENAME] = $1 } }
	END { for (k in n) printf "%s: %d ROMs, %d differ from dg-ref%s\n", k, n[k], d[k], (k in first) ? " (first " first[k] ")" : "" }' \
	$(for b in ref $(echo "$BUILDS" | tr ' ' '\n' | grep -v '^ref$'); do echo "$D/$b.txt"; done) | sort | tee "$D/summary.txt"
bad=$(grep -c 'no-stats\| - - ' "$D/ref.txt" || true)
[ "$bad" = 0 ] || { echo "dg-ref: $bad ROMs without digest or hash" | tee -a "$D/summary.txt"; exit 1; }
! grep -qv ' 0 differ' "$D/summary.txt"
