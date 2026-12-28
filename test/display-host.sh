#!/bin/sh
# SPDX-License-Identifier: MIT
#
# display-host.sh: host tests of the screen code's arithmetic
# (lib/test/t_screen.c; docs/design.md 6.11): Count calibration, the guard's tick
# ratios, the scan-line fit (synthetic panels and the console's own six
# surveys), and a card that carries an earlier round's screen files.  The
# screen sources are compiled here with FROG_HOST and a private FROG_SD, the
# rest of the library comes from the host archive ($OUT/lib/host).
#   display-host.sh [extra CFLAGS...]
# Exit 0 when every check passes.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
FROG2000=$(cd "$HERE/.." && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
W=${DISPLAY_HOST_DIR:-$OUT/test/display-host}
rm -rf "${W:?}"
mkdir -p "$W/sd/system"
cat > "$W/cfg.h" <<EOF
#define FROG_SD "$W/sd"
#define FROG_TMP_DIR "$W/tmp"
EOF
L=$FROG2000/lib
gcc -std=c11 -O1 -g -Wall -Wextra -Werror -DFROG_HOST -include "$W/cfg.h" "$@" \
	-I"$L/include" -I"$L/src" -I"$L/test" \
	"$L/test/t_screen.c" "$L/src/frog_screen.c" "$L/src/frog_follow.c" "$L/src/frog_gscan.c" "$L/src/frog_panel.c" \
	"$L/src/frog_log.c" "$L/src/frog_snd.c" "$OUT/lib/host/libfrog.a" -lm -o "$W/t_screen"
for seed in 0 1 2 3; do
	rm -rf "${W:?}/sd"; mkdir -p "$W/sd/system"
	T_SCREEN_SEED=$seed "$W/t_screen"
done
