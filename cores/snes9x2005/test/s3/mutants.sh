#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/s3/mutants.sh [PATCH]
#   Mutation check of the patch-0005 gates.  Each mutant is PATCH (default
#   patches/0005-ppu-microopt.patch) with one string changed in one of its
#   added lines, built as VARIANT=s3m-<name> on 0001+0002, and must be
#   caught by its gate:
#     tile  test/s3/tilediff.sh against snes9x2005-s1-no3 (CASES, default
#           3000 per renderer) must report a difference;
#     mix   test/s3/mixhash.sh must give a hash table different from that of
#           snes9x2005-base on at least one mix ROM (same window: FRAMES is
#           read from the base table).
#   Needs snes9x2005-s1-no3 (VARIANT=s1-no3 PATCHES="0001 0002" build.sh)
#   and the base mix table (test/s3/mixhash.sh snes9x2005-base).  ONLY=name
#   runs one mutant.  The mutant builds are deleted afterwards unless
#   KEEP=1.  Prints one line per mutant; exit 1 if any is not caught.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
P=${1:-$HERE/patches/0005-ppu-microopt.patch}
D=$OUT/snes/s3/mut; mkdir -p "$D"
BASE=$OUT/snes/s3/mixhash/snes9x2005-base.txt
[ -f "$BASE" ] || { echo "no $BASE (run test/s3/mixhash.sh snes9x2005-base)" >&2; exit 2; }
[ -f "$OUT/cores/snes9x2005-s1-no3.a" ] || { echo "no snes9x2005-s1-no3 (see header)" >&2; exit 2; }
FR=$(sed -n 's/^# window warmup=0 frames=\([0-9]*\) .*/\1/p' "$BASE")
rc=0

clean() {
	[ "${KEEP:-0}" = 1 ] && return
	rm -rf "$TREES/snes9x2005-s3m-$1" "$TREES/bench-snes9x2005-s3m-$1" \
		"$OUT/cores/snes9x2005-s3m-$1".* "$OUT/bench/qemu/frogbench-snes9x2005-s3m-$1" \
		"$OUT/bench/device/frogbench-snes9x2005-s3m-$1" "$OUT/snes/s3/mixhash/snes9x2005-s3m-$1.d"
}

# mutant NAME GATE FILE OLD NEW [NTH]: in the hunks of FILE, the NTH (default
# first) added line containing OLD gets OLD replaced by NEW.
mutant() {
	n=$1; g=$2
	[ -z "${ONLY:-}" ] || [ "$ONLY" = "$n" ] || return 0
	python3 -I - "$P" "$D/$n.patch" "$3" "$4" "$5" "${6:-1}" <<'EOF' || { echo "mutant $n: no such line"; rc=1; return; }
import sys
src, dst, f, old, new, nth = sys.argv[1:7]
out, cur, done, seen = [], None, False, 0
for ln in open(src).read().split('\n'):
    if ln.startswith('+++ '):
        cur = ln[4:].split('\t')[0]
    elif not done and cur == 'b/source/' + f and ln.startswith('+') and old in ln:
        seen += 1
        if seen == int(nth):
            ln = ln.replace(old, new, 1)
            done = True
    out.append(ln)
if not done:
    sys.exit(1)
open(dst, 'w').write('\n'.join(out))
EOF
	if ! JOBS=${JOBS:-2} VARIANT=s3m-$n PATCHES="0001 0002" EXTRA_PATCHES=$D/$n.patch \
		NOBENCH=$([ "$g" = tile ] && echo 1 || echo 0) \
		"$HERE/build.sh" > "$D/$n.build.log" 2>&1; then
		echo "mutant $n: build failed (see $D/$n.build.log)"; rc=1; clean "$n"; return
	fi
	if [ "$g" = tile ]; then
		if CASES=${CASES:-3000} "$HERE/test/s3/tilediff.sh" snes9x2005-s1-no3 "snes9x2005-s3m-$n" > "$D/$n.out" 2>&1; then
			echo "mutant $n: NOT caught by tilediff"; rc=1
		else
			echo "mutant $n: caught by tilediff ($(grep -c '^DIFF' "$D/$n.out" || true) DIFF lines)"
		fi
	else
		JOBS=${JOBS:-2} FRAMES=$FR "$HERE/test/s3/mixhash.sh" "snes9x2005-s3m-$n" > "$D/$n.out" 2>&1 || true
		if "$HERE/test/compare.sh" "$BASE" "$OUT/snes/s3/mixhash/snes9x2005-s3m-$n.txt" >> "$D/$n.out" 2>&1; then
			echo "mutant $n: NOT caught by mixhash"; rc=1
		else
			echo "mutant $n: caught by mixhash ($(grep -c '^DIFF' "$D/$n.out" || true) DIFF lines, $(grep -c 'FAIL' "$OUT/snes/s3/mixhash/snes9x2005-s3m-$n.txt" || true) FAIL rows)"
		fi
	fi
	clean "$n"
}

# tile.c / gfx.h (renderers, run renderer): tilediff
mutant plain-depth  tile tile.c '(GFX.Z1 * 0x01010101u) | S3_H' '((GFX.Z1 - 1u) * 0x01010101u) | S3_H'
mutant math-depth   tile tile.c '((GFX.Z1 - 1u) * 0x01010101u) | S3_H' '(GFX.Z1 * 0x01010101u) | S3_H'
mutant hflip-lane   tile tile.c 'S3_PX(p, FLIP, 1)' 'S3_PX(p, FLIP, 2)'
mutant full-nonzero tile tile.c 's3_nonzero(p) == S3_H' '1'
mutant math-range   tile tile.c 'GFX.Z1 - 1u < 0x80u, DrawTile16Add_full' 'GFX.Z1 - 1u < 0xffu, DrawTile16Add_full'
mutant conv-skip    tile tile.c 'if (Buffered == 0 || !(ZOK) ||' 'if (!(ZOK) ||'
mutant fixed-op     tile tile.c 'sp[i] = OP_FIXED(c, fixed);' 'sp[i] = OP_SUB(c, fixed);'
mutant sub12-guard  tile gfx.h '(g - (g >> 5)))' '(g - (g >> 4)))'
mutant run-mask     tile tile.c 'TileNumber = (Base + (Tile & 0x3ff)) & Mask;' 'TileNumber = (Base + (Tile & 0x3ff)) & 0x3ff;'
mutant run-conv     tile tile.c 'if (Buffered1 == 0 || z [d] >= 0x80 || Direct)' 'if (z [d] >= 0x80 || Direct)'
mutant run-prio     tile tile.c 'd = (Tile >> 13) & 1;' 'd = (Tile >> 12) & 1;'
mutant run-depth    tile tile.c 'z [d] >= 0x80' 'z [d] >= 0x81'
# gfx.c (callers, backdrop, fills, Mode 7): mix ROM hashes.  Not listed,
# as no output can show them (equivalent mutants): the GFX.Z1/Z2 store
# after the middle loops (every renderer call and every Mode 7 pixel sets
# GFX.Z1 before reading it, so that store only keeps the GFX state that of
# the original), the TileStep of half-width output ('? 4 : 8' -> '? 8 : 8';
# IPPU.HalfWidthPixels is always false in this build), the sf_never_blank
# fallback of sf_blank_setup (TileAddress is NameBase << 1, a multiple of
# 0x2000, so always aligned) and the guard of the colour-math backdrop
# passes (their callers never pass a reversed span).
mutant m8-blank     mix gfx.c 'if ((MAP) [IDX(Tile)] != BLANK_TILE)' 'if ((MAP) [IDX(Tile)] == 0)'
mutant m8-depth     mix gfx.c 'GFX.Z1 = GFX.Z2 = depths [(Tile & 0x2000) >> 13];' 'GFX.Z1 = GFX.Z2 = depths [0];'
mutant m8-switch    mix gfx.c 'if (Quot == 32)' 'if (Quot == 33)'
mutant run-switch   mix gfx.c 'if (Quot == 32)' 'if (Quot == 33)' 2
mutant run-lines    mix gfx.c 'Run.LineCount = Lines;' 'Run.LineCount = 1;'
mutant m16-parity   mix gfx.c '(((Tile >> 14) ^ Quot) & 1)' '(Quot & 1)'
mutant m16-step     mix gfx.c 't += Quot & 1;' 't += (Quot + 1) & 1;'
mutant idx-linear   mix gfx.c 'SF_IDX_LINEAR(T) ((T) & 0x3ff)' 'SF_IDX_LINEAR(T) ((T) & 0x1ff)'
mutant idx-wrap     mix gfx.c '+ BlankBase) & BlankMask)' '+ BlankBase) & 0x3ff)'
mutant wrap-flag    mix gfx.c 'bt->Wrap = bt->Base + 0x3ff > bt->Mask;' 'bt->Wrap = false;'
mutant edge-blank   mix gfx.c '& bt->Mask] == BLANK_TILE;' '& bt->Mask] != 0;'
mutant edge-depth   mix gfx.c 'GFX.Z1 = GFX.Z2 = depths [(Tile & 0x2000) >> 13];' 'GFX.Z1 = GFX.Z2 = depths [0];' 3
mutant m7-prio      mix gfx.c '? M7Depth1 : M7Depth0' '? M7Depth0 : M7Depth1'
mutant bd-delta     mix gfx.c 'p [(i) + delta]' 'p [(i) + delta + 1]'
mutant bd-haszero   mix gfx.c '& ~(w) & 0x80808080u)' '& ~(w) & 0x00808080u)'
mutant bd-skip      mix gfx.c 'if (SF_HASZERO(sf_ld32(d)))' 'if (SF_HASZERO(sf_ld32(d)) & 0)'
mutant bd-fixed     mix gfx.c 'p [3] = back_fixed;' 'p [3] = (uint16_t) back;'
mutant bd-fill-lane mix gfx.c 'if (d [3] == 0)' 'if (d [2] == 0)'
mutant bd-guard     mix gfx.c 'if (e <= d)' 'if (0)' 2
mutant fill32       mix gfx.c 'p [0] = p [1] = p [2] = p [3] = v;' 'p [0] = p [1] = p [2] = v;'
exit $rc
