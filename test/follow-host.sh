#!/bin/sh
# SPDX-License-Identifier: MIT
#
# follow-host.sh: host test of Follow (lib/test/t_follow.c; docs/design.md 6.11):
# the entry and the per-frame hooks of frog_screen.c against a simulated
# stream and panel; every pixel of the refreshes must come from one game
# frame.  About a minute.
#   follow-host.sh [rates|slips|stars]    only the table of rates, the stream's slips, the Star Fox frame times
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
L=$(cd "$(dirname "$0")/../lib" && pwd)
OUT=${FROG2000_OUT:-$FROG2000/build/out}
W=$OUT/test/follow-host
mkdir -p "$W"
gcc -O2 -g -std=gnu11 -Wall -Wextra -Wno-unused-function -Wno-unused-parameter \
	-ffunction-sections -fdata-sections -Wl,--gc-sections -I"$L/include" -I"$L/../player" \
	"$L/test/t_follow.c" "$L/src/frog_follow.c" "$L/src/frog_gscan.c" -lm -o "$W/t_follow"
"$W/t_follow" "$@"
