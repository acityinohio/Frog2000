#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/vfy/extra.sh hash BASE FINAL | lock REF TEST [FRAMES]
#   Integration verifier's extra stimulus: fresh seeds of the existing
#   generators that no gate uses (fuzzrom.py seeds 9-24, cputorture.py seeds
#   5-12) and the speed-hack opcode ROM test/speedhack.py (since added to
#   genroms.sh as gen/speedhack), generated into $OUT/snes/vfy/roms (list:
#   $OUT/snes/vfy/extra.list),
#   then the hash gate (hashes.sh + compare.sh, tables NAME.vfy) or the
#   lockstep gate (lockstep.sh, $OUT/snes/lockstep/REF--TEST-vfy) over them.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
G=$OUT/snes/vfy/roms; mkdir -p "$G"
RL=$OUT/snes/vfy/extra.list; RT=$RL.tmp.$$; : > "$RT"
for s in $(seq 9 24); do python3 -I "$HERE/test/fuzzrom.py" $s "$G/fuzz-$s.sfc" > /dev/null; echo "vfy/fuzz-$s $G/fuzz-$s.sfc" >> "$RT"; done
for s in 5 6 7 8 9 10 11 12; do python3 -I "$HERE/test/cputorture.py" "$G/cputorture-s$s.sfc" --seed $s > /dev/null; echo "vfy/cputorture-s$s $G/cputorture-s$s.sfc" >> "$RT"; done
python3 -I "$HERE/test/speedhack.py" "$G/speedhack.sfc" > /dev/null; echo "vfy/speedhack $G/speedhack.sfc" >> "$RT"
mv "$RT" "$RL"
S=$OUT/snes/vfy; MODE=$1; shift
case $MODE in
hash)
	sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$RL|g" \
		-e 's|\$OUT/snes/hashes/\$NAME\.d|$OUT/snes/hashes/$NAME.vfy.d|' \
		-e 's|T=\$OUT/snes/hashes/\$NAME\.txt|T=$OUT/snes/hashes/$NAME.vfy.txt|' \
		"$HERE/test/hashes.sh" > "$S/hashes-vfy.$$.sh"
	grep -q 'NAME.vfy.txt' "$S/hashes-vfy.$$.sh" || { echo "hashes.sh changed" >&2; exit 2; }
	trap 'rm -f "$S/hashes-vfy.$$.sh"' EXIT
	sh "$S/hashes-vfy.$$.sh" "$@"
	MIN_ROWS=25 sh "$HERE/test/compare.sh" "$1.vfy" "$2.vfy"
	;;
lock)
	sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$RL|g" \
		-e 's|D=$OUT/snes/lockstep/$A--$B;|D=$OUT/snes/lockstep/$A--$B-vfy;|' \
		"$HERE/test/lockstep.sh" > "$S/lockstep-vfy.$$.sh"
	grep -q -- '-vfy;' "$S/lockstep-vfy.$$.sh" || { echo "lockstep.sh changed" >&2; exit 2; }
	trap 'rm -f "$S/lockstep-vfy.$$.sh"' EXIT
	sh "$S/lockstep-vfy.$$.sh" "$1" "$2" "${3:-600}"
	;;
*) echo "usage: extra.sh hash BASE FINAL | lock REF TEST [FRAMES]" >&2; exit 2 ;;
esac
