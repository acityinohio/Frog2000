#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/s3/vf_mutants.sh [NAME...]   (verifier's own mutants of patch 0005)
#   Each mutant is patches/0005-ppu-microopt.patch with one string changed
#   in one added line (as test/s3/mutants.sh), built as VARIANT=v3m-<name>
#   on 0001+0002, and run through its gate:
#     tile  test/s3/tilediff.sh snes9x2005-v3r-b snes9x2005-v3m-<name>
#           (CASES, default 3000) must report a difference;
#     qg    the ROMs of test/s3/vf_quickgate.sh at the window of its
#           reference table $OUT/snes/v3r/qg/$REF.txt (default REF
#           snes9x2005-v3r-orig) must give a different row somewhere; stops
#           at the first difference;
#     qgctl control: a comment-only change, which must match on every ROM
#           (shows the qg gate has no false positives).
#   Needs: VARIANT=v3r-b PATCHES="0001 0002" build.sh (for tile) and
#   test/s3/vf_quickgate.sh $REF (for qg).  Mutant builds are deleted
#   afterwards unless KEEP=1.  Exit 1 if any mutant is not caught.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
P=$HERE/patches/0005-ppu-microopt.patch
D=$OUT/snes/v3r/mut; mkdir -p "$D"
REF=$OUT/snes/v3r/qg/${REF:-snes9x2005-v3r-orig}.txt
LIST=$OUT/snes/v3r/qg.list
FR=$(sed -n 's/^# window warmup=0 frames=\([0-9]*\) .*/\1/p' "$REF")
rc=0

clean() {
	[ "${KEEP:-0}" = 1 ] && return
	rm -rf "$TREES/snes9x2005-v3m-$1" "$TREES/bench-snes9x2005-v3m-$1" \
		"$OUT/cores/snes9x2005-v3m-$1".* "$OUT/bench/qemu/frogbench-snes9x2005-v3m-$1" \
		"$OUT/bench/device/frogbench-snes9x2005-v3m-$1"
}

mutant() { # NAME GATE FILE OLD NEW [NTH]
	n=$1; g=$2
	if [ $# -gt 0 ] && [ -n "${ONLY:-}" ]; then
		case " $ONLY " in *" $n "*) ;; *) return 0 ;; esac
	fi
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
	diff "$P" "$D/$n.patch" | grep '^>' | head -1 | sed "s/^/mutant $n: /"
	if ! JOBS=${JOBS:-2} VARIANT=v3m-$n PATCHES="0001 0002" EXTRA_PATCHES=$D/$n.patch \
		NOBENCH=$([ "$g" = tile ] && echo 1 || echo 0) \
		"$HERE/build.sh" > "$D/$n.build.log" 2>&1; then
		echo "mutant $n: build failed (see $D/$n.build.log)"; rc=1; clean "$n"; return
	fi
	if [ "$g" = tile ]; then
		if CASES=${CASES:-3000} "$HERE/test/s3/tilediff.sh" snes9x2005-v3r-b "snes9x2005-v3m-$n" > "$D/$n.out" 2>&1; then
			echo "mutant $n: NOT caught by tilediff"; rc=1
		else
			echo "mutant $n: caught by tilediff ($(grep -c '^DIFF' "$D/$n.out" || true) DIFF lines)"
		fi
	else
		W=$D/$n.qg; rm -rf "$W"; mkdir -p "$W"
		BIN=$OUT/bench/qemu/frogbench-snes9x2005-v3m-$n
		awk -v f="$FR" '{print $1, $2, 0, f}' "$LIST" |
		QEMU=$QEMU BIN=$BIN W=$W REF=$REF xargs -P"${JOBS:-2}" -L1 sh -c '
			[ -e "$W/caught" ] && exit 0
			k=$(echo "$0" | tr / _)
			timeout "${TIMEOUT:-1200}" "$QEMU" -cpu 24Kc "$BIN" "$1" --warmup="$2" --frames="$3" \
				> "$W/$k.out" 2> "$W/$k.err"; s=$?
			h=$(sed -n "s/^hash=v2 video_hash=\([0-9a-f]*\) audio_hash=\([0-9a-f]*\)$/\1 \2/p" "$W/$k.out")
			af=$(sed -n "s/^warmup=.* audio_frames=\([0-9]*\)$/\1/p" "$W/$k.out")
			if [ $s = 0 ] && [ -n "$h" ]; then row="$0 $h $af ok"; else row="$0 - - - FAIL:exit=$s"; fi
			if ! grep -qxF "$row" "$REF"; then echo "$row" >> "$W/caught"; fi
			echo "$row" > "$W/$k.row"'
		if [ "$g" = qgctl ]; then
			# control: a comment-only change must match the reference everywhere
			if [ -e "$W/caught" ]; then
				echo "control $n: FALSE POSITIVE: $(head -1 "$W/caught")"; rc=1
			else
				echo "control $n: identical on all $(ls "$W"/*.row | wc -l) ROMs (as expected)"
			fi
		elif [ -e "$W/caught" ]; then
			echo "mutant $n: caught by quick gate after $(ls "$W"/*.row | wc -l) ROMs: $(head -1 "$W/caught")"
		else
			echo "mutant $n: NOT caught by quick gate ($(ls "$W"/*.row | wc -l) ROMs)"; rc=1
		fi
	fi
	clean "$n"
}

mutant run-endswitch qg   gfx.c 'if (Quot == 32)' 'if (Quot == 32 && C > 0)' 2
mutant m16-endswitch qg   gfx.c '      if (Quot == 64)' '      if (Quot == 64 && C > 0)'
mutant bd-oddfixed   qg   gfx.c 'if (ws == 0x01010101u)' 'if ((ws & 0x01010101u) == 0x01010101u)'
mutant m7-depth1     qg   gfx.c 'const uint8_t M7Depth1 = Mode7Depths [1];' 'const uint8_t M7Depth1 = Mode7Depths [0];'
mutant math-hflip    tile tile.c 'q1 = s3_rev(*(uint32_t*) bp);' 'q1 = s3_rev(*(uint32_t*) (bp + 4));'
mutant run-direct    tile tile.c '|| z [d] >= 0x80 || Direct)' '|| z [d] >= 0x80)'
mutant control-noop  qgctl gfx.c '/* SF2000: hoisted */' '/* SF2000: hoisted (verifier no-op) */'
mutant run-direct-qg qg   tile.c '|| z [d] >= 0x80 || Direct)' '|| z [d] >= 0x80)'
exit $rc
