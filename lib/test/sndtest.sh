#!/bin/sh
# SPDX-License-Identifier: MIT
# sndtest.sh: build and run the audio helper unit tests (sndtest.c) on the
# host (gcc, -DFROG_HOST, a fixture SD and tmp directory under a temporary
# directory).  Extra arguments are passed to the compiler (mutations:
# -include a header that redefines something).  Exit 0 when every check
# passes.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
LIB=$(cd "$HERE/.." && pwd)
T=$(mktemp -d "${TMPDIR:-/tmp}/sndtest.XXXXXX")
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/sd/system" "$T/tmp"
${HOSTCC:-gcc} -O1 -g -std=c11 -Wall -Wextra -DFROG_HOST "-DFROG_SD=\"$T/sd\"" \
	"-DFROG_TMP_DIR=\"$T/tmp\"" -I"$LIB/include" -I"$LIB/src" "$@" "$HERE/sndtest.c" \
	"$LIB/src/frog_resample.c" "$LIB/src/frog_tone.c" "$LIB/src/frog_snd.c" "$LIB/src/frog_tick.c" "$LIB/src/frog_log.c" \
	"$LIB/src/frog_soundpick_clip.c" -lm -o "$T/sndtest"
"$T/sndtest"
