#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gengate.sh hash NAME...        hashes.sh over $OUT/snes/genroms.list
# test/gengate.sh lock REF TEST [FRAMES]   lockstep.sh over the same list
#   The hash and lockstep gates of test/hashes.sh / test/lockstep.sh run on
#   the synthetic ROMs of test/genroms.sh (regenerated first) instead of
#   roms.list.  Same windows and checks; outputs go to
#     hash: $OUT/snes/hashes/<NAME>.gen.txt   (compare.sh NAME.gen-tables:
#           test/compare.sh <A>.gen <B>.gen)
#     lock: $OUT/snes/lockstep/REF--TEST-gen/summary.txt  (FRAMES default 600)
#   Exit status as the underlying script.  Both modes also fail when fewer
#   than MIN_ROWS ROMs ran (default GEN_ROMS below, the number genroms.sh
#   writes), so a generator dropped from genroms.sh cannot pass unseen;
#   compare the tables with MIN_ROWS=$GEN_ROMS test/compare.sh.
#   genroms.sh is concurrency-safe, so several gengate runs may share $OUT.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
[ $# -ge 2 ] || { echo "usage: gengate.sh hash NAME... | lock REF TEST [FRAMES]" >&2; exit 2; }
MODE=$1; shift
GEN_ROMS=120
MIN=${MIN_ROWS:-$GEN_ROMS}
RL=$("$HERE/test/genroms.sh")
S=$OUT/snes/gengate; mkdir -p "$S"
case $MODE in
hash)
	sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$RL|g" \
		-e 's|\$OUT/snes/hashes/\$NAME\.d|$OUT/snes/hashes/$NAME.gen.d|' \
		-e 's|T=\$OUT/snes/hashes/\$NAME\.txt|T=$OUT/snes/hashes/$NAME.gen.txt|' \
		"$HERE/test/hashes.sh" > "$S/hashes-gen.$$.sh"
	grep -q 'NAME.gen.txt' "$S/hashes-gen.$$.sh" && grep -q 'NAME.gen.d' "$S/hashes-gen.$$.sh" ||
		{ echo "gengate.sh: hashes.sh changed" >&2; exit 2; }
	trap 'rm -f "$S/hashes-gen.$$.sh"' EXIT
	rc=0; sh "$S/hashes-gen.$$.sh" "$@" || rc=$?
	for n in "$@"; do
		r=$(grep -vc '^#' "$OUT/snes/hashes/$n.gen.txt" 2>/dev/null || true)
		[ "${r:-0}" -ge "$MIN" ] || { echo "TOO FEW ROMS: $n.gen has ${r:-0} rows < MIN_ROWS=$MIN"; rc=1; }
	done
	exit $rc
	;;
lock)
	sed -e "s|^HERE=.*|HERE=$HERE|" -e "s|\$OUT/snes/roms.list|$RL|g" \
		-e 's|D=$OUT/snes/lockstep/$A--$B;|D=$OUT/snes/lockstep/$A--$B-gen;|' \
		"$HERE/test/lockstep.sh" > "$S/lockstep-gen.$$.sh"
	grep -q -- '-gen;' "$S/lockstep-gen.$$.sh" || { echo "gengate.sh: lockstep.sh changed" >&2; exit 2; }
	trap 'rm -f "$S/lockstep-gen.$$.sh"' EXIT
	MIN_ROWS=$MIN sh "$S/lockstep-gen.$$.sh" "$1" "$2" "${3:-600}"
	;;
*) echo "gengate.sh: unknown mode $MODE" >&2; exit 2 ;;
esac
