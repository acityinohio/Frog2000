#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/guard.sh ARCHIVE [FRAMES] [KEY_REGEX]
#   Heap bounds of the core: links test/snesshot.c with $OUT/cores/ARCHIVE.a
#   and test/guard.c and runs ROMs three times from power-on: guard bytes and
#   malloc'ed blocks zero, guard bytes $A5, malloc'ed blocks $5A.  Fails when
#   a guard byte changed (a write outside a block), or when a hash differs
#   between the runs (a read outside a block, or of bytes nobody wrote).
#   With MUT_PATCH set (test/r5mut.sh) the shipped series plus that patch is
#   built first and its archive is used.
#   Default: the generated ROMs, the homebrew games, MonsterFarmJump (it switches
#   interlace in frame 517), two ROMs of ppufuzz.py (seed 5 shows lines it never
#   drew) and sramtop.py (128 KiB of battery RAM), 600 frames.  After the
#   last frame all battery RAM the core reports is written, as a frontend does.
#   Seeds such as 11 and 21 are left out: upstream's hires background code
#   (DrawBackground of gfx.c, "SC1 - VRAM > 0x10000" counted in 16-bit units) reads
#   up to 320 bytes past VRAM there, in the card's core as well.
#   Exit 0: clean; 1: a fault; 2: it could not run.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
A=$1; N=${2:-600}; RX=${3:-^gen/|^homebrew/|MonsterFarmJump|^ppufuzz/|^sramtop}
if [ -n "${MUT_PATCH:-}" ]; then
	DEFS0=$(sed -n 's/^FROG2000_DEFS=\${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")
	VARIANT=guard-mut DEFS="$DEFS0" EXTRA_PATCHES=$MUT_PATCH ORDER= NOBENCH=1 sh "$HERE/build.sh" >/dev/null 2>&1 || exit 2
	A=snes9x2005-guard-mut
fi
[ -f "$OUT/cores/$A.a" ] || { echo "no $OUT/cores/$A.a" >&2; exit 2; }
[ -f "$OUT/snes/roms.list" ] || sh "$HERE/test/roms.sh" >/dev/null
sh "$HERE/test/genroms.sh" >/dev/null
[ -f "$OUT/cores/lrc.a" ] || build_lrc
D=$(mktemp -d "$OUT/snes/guard.XXXXXX"); trap 'rm -rf "$D"' EXIT
F="$(core_flags O2)"
${X}gcc $F -std=gnu11 -w -I"$LRINC" -c "$HERE/test/snesshot.c" -o "$D/s.o" || exit 2
${X}gcc $F -std=gnu11 -Wall -c "$HERE/test/guard.c" -o "$D/g.o" || exit 2
${X}g++ $F -static -no-pie -Wl,--gc-sections,--wrap=malloc,--wrap=calloc,--wrap=free -o "$D/b" "$D/g.o" "$D/s.o" "$OUT/cores/$A.a" "$OUT/cores/lrc.a" -lm 2>"$D/ld.log" || { cat "$D/ld.log" >&2; exit 2; }
for s in 1 5; do python3 -B -I "$HERE/test/ppufuzz.py" $s "$D/v$s.sfc"; echo "ppufuzz/$s $D/v$s.sfc" >> "$D/v.list"; done
python3 -B -I "$HERE/test/sramtop.py" "$D/sramtop.sfc"; echo "sramtop $D/sramtop.sfc" >> "$D/v.list"
cat "$D/v.list" "$OUT/snes/genroms.list" "$OUT/snes/roms.list" | grep -E "$RX" > "$D/list"
n=0; bad=0
while read -r k rom; do
	n=$((n + 1)); w=; r=ok
	for e in "GB=0 FB=0" "GB=165 FB=0" "GB=0 FB=90"; do
		h=$(env $e SNES_SAVERAM=1 timeout 900 "$QEMU" -cpu 24Kc "$D/b" "$rom" "$N" "$D/x" 999999 2>/dev/null </dev/null | grep -a '^hash=\|^guard:' | tr '\n' ' ') || true
		case $h in *"blocks clean"*hash=*|*hash=*"blocks clean"*) ;; *) r="FAIL ($e) ${h:-no output}"; break ;; esac
		[ -z "$w" ] || [ "$h" = "$w" ] || { r="DIFF ($e) $h, was $w"; break; }
		w=$h
	done
	[ "$r" = ok ] || { bad=$((bad + 1)); echo "$k $r"; }
done < "$D/list"
[ "$n" -gt 0 ] || { echo "guard: no ROM matches $RX" >&2; exit 2; }
echo "guard: $n ROMs, $bad with a fault"
[ $bad = 0 ] || exit 1
