#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/lines.sh [FOLDER [CASES [FIRST]]]: makes test/lines.c with lines.c, ppu.c and the boards, and runs it.  FOLDER: where the sources
# are, if they are not those of this test (test/mutants.sh).  SAN=1: with the compiler's checks for memory and undefined
# behaviour.  Returns 1 if anything is wrong, and 3 if it does not build.
# shellcheck disable=SC2086
set -eu
H=${1:-$(cd "$(dirname "$0")/.." && pwd)}; CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
F="-std=gnu11 -O2 -g ${WARN--Wall -Wextra} -I$H ${CFLAGS:-}"
if [ "${SAN:-}" ]; then F="$F -O1 -fsanitize=address,undefined -fno-sanitize-recover=all"; fi
# ppu.c with other names, so that both are in one program
R=
for n in ppu_power ppu_reset ppu_to ppu_address ppu_maps ppu_read ppu_write ppu_nmi ppu_rebase ppu_loaded ppu_nmi_at ppu_over_at ppu_irq_at ppu_flags_at ppu_sprites \
		ppu_fits ppu_store ppu_clock_of nes_picture nes_blind; do R="$R -D$n=ref_$n"; done
SIDE="-Dppu_to=side_to -Dppu_address=side_address -Dppu_maps=side_maps -Dppu_store=side_store"	# what the boards call
b() { "$@" || exit 3; }
b $CC $F $R -c -o "$T/ppu.o" "$H/ppu.c"
b $CC $F -DLINES_COUNT -c -o "$T/lines.o" "$H/lines.c"
b $CC $F $SIDE -c -o "$T/cart.o" "$H/cart.c"
b $CC $F $SIDE -c -o "$T/boards.o" "$H/boards.c"
b $CC $F -c -o "$T/sound.o" "$H/cartsound.c"
b $CC $F -DPLAIN_CHECKS -c -o "$T/painter.o" "$H/test/painter_plain.c"
b $CC $F -o "$T/lines" "$H/test/lines.c" "$T"/*.o -lm
if [ "${KEEP:-}" ]; then cp "$T/lines" "$KEEP"; exit; fi
"$T/lines" "${2:-2000}" "${3:-0}"
