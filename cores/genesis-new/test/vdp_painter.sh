#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/vdp_painter.sh [ROUNDS [SEED]]: vdp.c with painter.c beside the same vdp.c with picture.c (vdp_painter.c in this
# folder says how), with the compiler's checks for memory and undefined behaviour.  200 rounds if not given: some 20
# seconds.  The second one has its own names.  Without painter.c it is skipped.
# NEWCORE=DIR: another folder with the source.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
[ -f "$SRC/painter.c" ] || { echo "vdp.c with the painter: skipped, no painter.c"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
CC=${CC:-gcc}; F="-std=gnu11 -Wall -Wextra ${WERROR--Werror} ${CHECK--g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all} -I$SRC"
names=""
for n in md md_word md_picture md_width md_lines md_blind vdp_power vdp_to vdp_read vdp_write vdp_level vdp_taken vdp_stop \
	vdp_same vdp_loaded vdp_news picture_line z80_to bus_taken; do names="$names -D$n=plain_$n"; done
# shellcheck disable=SC2086
{
	$CC $F $names -c -o "$T/plain_vdp.o" "$SRC/vdp.c"
	$CC $F $names -c -o "$T/plain_picture.o" "$SRC/picture.c"
	$CC $F -DFAST_PICTURE -o "$T/t" "$HERE/test/vdp_painter.c" "$SRC/vdp.c" "$SRC/painter.c" "$T/plain_vdp.o" "$T/plain_picture.o"
}
printf 'vdp.c with the painter: '; "$T/t" "${1:-200}" "${2:-1}"
