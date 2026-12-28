#!/bin/sh
# SPDX-License-Identifier: MIT
#
# cores/gambatte/test/xgates.sh: extra Gambatte gates (verifier),
# beside gates.sh, under qemu-user.
#
#   xgates.sh [NEW [REF]]   archives in $OUT/cores (default gambatte,
#                           gambatte-base; build both with build.sh first)
#
#   1. colour: cctest.cpp dumps gbcToRgb32() for all 65536 inputs under 15
#      colour settings (accurate/fast correction, 5 brightness values, dark
#      filter 0..50, memo fill then scrambled re-read); NEW must equal REF.
#   2. sound stress: mksnd.py ROMs (all four channels hard-panned at full
#      NR50, DC-settled simultaneous full-volume jumps; DMG and CGB) through
#      gbdump: video hash equal and the mono gate (monocmp).
#   3. states: on the bench ROMs, a state saved at frame 600 by each build
#      has the same fields (stcmp.py; uninitialised-stack and wall-clock RTC
#      fields excepted, as between two REF runs); REF's state loaded into NEW
#      and REF runs on with the same video and the mono gate; a
#      snap/restore/save/reset/load sequence in one process likewise.
#   4. long (LONG=1): 32000 frames (past the 2^31-cycle counter reset) on
#      tobu, tobudx, ucity: video hash equal and the mono gate.
# Results: $OUT/small/xgates-NEW-vs-REF.txt; exit 0 iff all pass.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../../.." && pwd)}
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
NEW=${1:-gambatte}; REF=${2:-gambatte-base}
QEMU="${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel} -cpu 24Kc"
BENCHROMS=$FROG2000/build/roms
X1=$OUT/small/xgates; rm -rf "${X1:?}"; mkdir -p "$X1"
RES=$OUT/small/xgates-$NEW-vs-$REF.txt; : > "$RES"
F="$(core_flags O2)"
build_lrc
gcc -O2 -std=c11 -Wall -Wextra -o "$X1/monocmp" "$HERE/test/monocmp.c"
${X}gcc $F -std=c11 -Wall -Wextra -I"$LRINC" -c "$HERE/test/sst.c" -o "$X1/sst.o"
${X}g++ $F -DVIDEO_RGB565 -fno-exceptions -fno-rtti -Wall -Wextra \
	-I"$TREES/$REF/libgambatte/include" -I"$TREES/$REF/common" \
	-c "$HERE/test/cctest.cpp" -o "$X1/cctest.o"
for a in "$NEW" "$REF"; do
	for t in sst cctest; do
		${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$X1/$t-$a" "$X1/$t.o" \
			"$OUT/cores/$a.a" "$OUT/cores/lrc.a" -lm 2>&1 |
			grep -v 'linking abicalls files with non-abicalls' || true
		test -x "$X1/$t-$a"
	done
done
fail=0
note() { echo "$*" | tee -a "$RES"; case $* in *FAIL*) fail=1 ;; esac; }
vh() { sed -n 's/^hash=v2 video_hash=\([0-9a-f]*\).*/\1/p' "$1"; }
same() { [ -n "$(vh "$1")" ] && [ "$(vh "$1")" = "$(vh "$2")" ] && echo same || echo FAIL; }
mono() { "$X1/monocmp" "$1" "$2" | tr '\n' ' ' | sed 's/hist.*\(PASS\|FAIL\)/\1/'; }
set -- --opt gambatte_gb_colorization=disabled --opt "gambatte_gbc_color_correction=GBC only" \
	--opt gambatte_gb_bootloader=disabled

# 1. colour
$QEMU "$X1/cctest-$REF" "$X1/cc.ref" > /dev/null
$QEMU "$X1/cctest-$NEW" "$X1/cc.new" > /dev/null
note "colour: gbcToRgb32 x65536 x15 settings: $(cmp -s "$X1/cc.ref" "$X1/cc.new" && echo identical || echo FAIL) ($(stat -c %s "$X1/cc.new") bytes)"

# 2. sound stress ROMs
python3 -I "$HERE/test/mksnd.py" "$X1/sndclip.gb"
python3 -I "$HERE/test/mksnd.py" "$X1/sndclip-cgb.gbc" cgb
for r in sndclip.gb sndclip-cgb.gbc; do
	for a in "$REF" "$NEW"; do
		$QEMU "$X1/sst-$a" "$X1/$r" "$@" "audio:$X1/s.$a.raw" run:1500 > "$X1/s.$a.out"
	done
	note "stress $r: video $(same "$X1/s.$REF.out" "$X1/s.$NEW.out") audio $(mono "$X1/s.$REF.raw" "$X1/s.$NEW.raw")"
done

# 3. states
for rom in "$BENCHROMS"/gb/*.gb "$BENCHROMS"/gbc/*; do
	b=$(basename "$rom")
	for a in "$REF" "$NEW"; do
		$QEMU "$X1/sst-$a" "$rom" "$@" run:600 "save:$X1/$b.$a.st" > /dev/null
	done
	$QEMU "$X1/sst-$REF" "$rom" "$@" run:600 "save:$X1/$b.ref2.st" > /dev/null
	note "state $(python3 -I "$HERE/test/stcmp.py" "$b" "$X1/$b.$REF.st" "$X1/$b.$NEW.st" "$X1/$b.ref2.st" || true)"
	for a in "$REF" "$NEW"; do
		$QEMU "$X1/sst-$a" "$rom" "$@" run:1 "load:$X1/$b.$REF.st" hashreset \
			"audio:$X1/l.$a.raw" run:900 > "$X1/l.$a.out"
		$QEMU "$X1/sst-$a" "$rom" "$@" "audio:$X1/q.$a.raw" run:1100 snap run:200 restore \
			run:300 "save:$X1/q.$a.st" reset run:420 "load:$X1/q.$a.st" run:300 > "$X1/q.$a.out"
	done
	note "state $b: REF state into NEW: video $(same "$X1/l.$REF.out" "$X1/l.$NEW.out") audio $(mono "$X1/l.$REF.raw" "$X1/l.$NEW.raw")"
	note "state $b: snap/restore/save/reset/load: video $(same "$X1/q.$REF.out" "$X1/q.$NEW.out") audio $(mono "$X1/q.$REF.raw" "$X1/q.$NEW.raw")"
done

# 4. long runs
if [ "${LONG:-0}" = 1 ]; then
	for rom in "$BENCHROMS"/gb/tobu.gb "$BENCHROMS"/gbc/tobudx.gb "$BENCHROMS"/gbc/ucity.gbc; do
		for a in "$REF" "$NEW"; do
			$QEMU "$X1/sst-$a" "$rom" "$@" "audio:$X1/g.$a.raw" run:32000 > "$X1/g.$a.out"
		done
		note "long $(basename "$rom") 32000 frames: video $(same "$X1/g.$REF.out" "$X1/g.$NEW.out") audio $(mono "$X1/g.$REF.raw" "$X1/g.$NEW.raw")"
		rm -f "$X1"/g.*.raw
	done
fi
rm -f "$X1"/*.raw
echo "xgates $NEW vs $REF: $([ $fail = 0 ] && echo PASS || echo FAIL) ($RES)"
[ $fail = 0 ]
