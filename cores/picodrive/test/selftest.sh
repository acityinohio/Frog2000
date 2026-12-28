#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/picodrive/test/selftest.sh
#   Differential check of 0003's no-draw renderer.  Builds the Frog2000 core
#   with -DFROGOS_AV_SELFTEST added (../build.sh VARIANT=${VARIANT:-avst}
#   NOBENCH=1; EXTRA_PATCHES is passed on, for the mutation check), links
#   pdtest against it (test/link.sh) and runs every ROM (ROMS, or ROMDIR and
#   EXTDIR plus the generated cartridges, as gate.sh) for FRAMES frames
#   (default 1500) with picodrive_sound_rate=32000.  On every drawn H40 line
#   of an H40 frame that build first renders x 256..319 the way a no-draw
#   frame does (frogos_DrawDisplayRight + frogos_finalize_right), then the
#   line in full as usual, and counts lines whose 64 output pixels differ.
#   Prints "lines=N bad=M" per ROM; exit 0 iff no line differs and some
#   lines were checked.  JOBS ROMs (default 2) run at once.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
V=${VARIANT:-avst}
FRAMES=${FRAMES:-1500}
QEMU=${QEMU:-}
if [ -z "$QEMU" ] && [ -x "$OUT/qemu-hc15xx/inst/bin/qemu-mipsel" ]; then
	QEMU=$OUT/qemu-hc15xx/inst/bin/qemu-mipsel; QEMU_CPU=${QEMU_CPU:-hc15xx}
fi
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
QEMU_CPU=${QEMU_CPU:-24Kc}
ROMDIR=${ROMDIR:-$FROG2000/build/roms/genesis}
EXTDIR=${EXTDIR:-${FROG2000_EXT:-$FROG2000/build/ext}/md/roms}
W=$OUT/small/pdselftest
mkdir -p "$W"

VARIANT=$V DEFS="-DFROGOS_MONO_FM -DFROGOS_FAST_FINAL -DFROGOS_AV_ENABLE -DFROGOS_AV_SELFTEST" \
	NOBENCH=1 "$HERE/build.sh" > "$W/build-$V.log" 2>&1 || { tail -20 "$W/build-$V.log" >&2; exit 1; }
"$HERE/test/link.sh" "picodrive-$V" > /dev/null
if [ -z "${ROMS:-}" ]; then
	ROMS=$(for d in "$ROMDIR" "$EXTDIR"; do [ -d "$d" ] && find "$d" -maxdepth 1 -type f \( -name '*.bin' -o -name '*.gen' -o -name '*.md' -o -name '*.smd' \); done | sort)
	for g in mkfmrom:fmpan mkfmclip:fmclip mkvidedge:videdge mkstaticrom:static mkcolscroll:colscroll; do
		python3 -I "$HERE/test/${g%%:*}.py" "$W/${g#*:}.bin" > /dev/null
		ROMS="$ROMS $W/${g#*:}.bin"
	done
fi
echo "selftest: picodrive-$V frames=$FRAMES qemu=$QEMU -cpu $QEMU_CPU roms=$(echo $ROMS | wc -w)"
# shellcheck disable=SC2086
printf '%s\n' $ROMS | xargs -P "${JOBS:-2}" -I{} sh -c '
	r=$1; b=$(basename "$r"); b=${b%.*}
	"$2" -cpu "$3" "$4" "$r" --frames="$5" --opt picodrive_sound_rate=32000 --nohash \
		> /dev/null 2> "$6/$b.err" || echo "run failed" >> "$6/$b.err"
	echo "$b $(grep -m1 "frogos_selftest: lines=" "$6/$b.err" | sed "s/^frogos_selftest: //") $(grep -m1 "run failed" "$6/$b.err" || true)" > "$6/$b.st"
' sh {} "$QEMU" "$QEMU_CPU" "$OUT/small/pdtest-picodrive-$V" "$FRAMES" "$W"
fail=0; total=0
for r in $ROMS; do
	b=$(basename "$r"); b=${b%.*}
	l=$(cat "$W/$b.st" 2>/dev/null || echo "$b no result")
	echo "$l"
	case $l in *" bad=0"*) ;; *) fail=1 ;; esac
	n=$(echo "$l" | sed -n 's/.* lines=\([0-9]*\).*/\1/p'); total=$((total + ${n:-0}))
	grep -m3 "differs" "$W/$b.err" 2>/dev/null | sed 's/^/  /' || true
done
[ "$total" -gt 0 ] || fail=1
if [ $fail = 0 ]; then echo "SELFTEST PASS ($total lines)"; else echo "SELFTEST FAIL ($total lines)"; fi
exit $fail
