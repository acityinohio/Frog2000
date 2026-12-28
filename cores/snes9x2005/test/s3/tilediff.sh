#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/s3/tilediff.sh [BASE [NEW]] -- differential test of the tile renderers
#   (and of the run renderer S3DrawTile16Run when NEW has it)
#   Builds tilediff.c against the tile.o of the core tree BASE (default
#   snes9x2005-s1-no3: 0001+0002, original renderers, symbols renamed o_*)
#   and of NEW (default snes9x2005-s3: 0001+0002+0005, renamed n_*), links
#   them with BASE's core.a for the globals and runs it under qemu-mipsel.
#   Trees: VARIANT=s1-no3 PATCHES="0001 0002" build.sh and
#   VARIANT=s3 PATCHES="0001 0002 0005" NOBENCH=1 build.sh.
#   CASES (per renderer, default 20000) and SEED are passed through.
#   Exit status: that of tilediff (0 = identical on every case).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
BASE=${1:-snes9x2005-s1-no3}; NEW=${2:-snes9x2005-s3}
TB=$TREES/$BASE; TN=$TREES/$NEW
for t in "$TB" "$TN"; do
	[ -f "$t/source/tile.o" ] && [ -f "$t/core.a" ] || { echo "no $t (run build.sh)" >&2; exit 2; }
done
D=$OUT/snes/tilediff/$BASE--$NEW; mkdir -p "$D"
F="$(core_flags O2)"
for v in o:$TB n:$TN; do
	p=${v%%:*}; t=${v#*:}
	${X}nm --defined-only "$t/source/tile.o" | awk -v p="$p" '$2 ~ /^[TtWw]$/ {print $3, p "_" $3}' > "$D/$p.syms"
	${X}objcopy --redefine-syms="$D/$p.syms" "$t/source/tile.o" "$D/${p}_tile.o"
done
${X}gcc $F -std=c11 -Wall -Wextra -Werror -I"$TB/source" -I"$LRINC" -c "$HERE/test/s3/tilediff.c" -o "$D/tilediff.o"
${X}g++ $F -static -no-pie -Wl,--gc-sections -o "$D/tilediff" "$D/tilediff.o" "$D/o_tile.o" "$D/n_tile.o" \
	"$TB/core.a" "$OUT/cores/lrc.a" -lm 2>&1 | grep -v 'linking abicalls files with non-abicalls' || true
"$QEMU" -cpu 24Kc "$D/tilediff" "${CASES:-20000}" "${SEED:-0x9e3779b9}"
