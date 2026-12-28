#!/bin/sh
# SPDX-License-Identifier: MIT
#
# tools/plugins/build.sh [OUTDIR]
#   Builds the qemu-user TCG plugins in this directory against the qemu
#   source tree of $FROG2000_WORK/qemu-user (the qemu-mipsel the profiling
#   scripts run):
#     OUTDIR/liballblocks.so  allblocks.c: executed instructions per
#                             translated block (cores/snes9x2005/layout/
#                             mkorder.sh, test/{cpucost,fprof,genprof}.sh,
#                             cores/picodrive/test/pdprof.sh)
#     OUTDIR/libitrace.so     itrace.c: the executed block sequence, for
#                             offline I-cache layout studies
#   OUTDIR defaults to this directory, where the scripts look for them.
#   The .c files are GPL-2.0-or-later (QEMU plugin API); this script is MIT.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/../.." && pwd)}
unset CDPATH
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=${FROG2000_WORK:-$FROG2000/build/in}
QINC=${QEMU_PLUGIN_INC:-$WORK/qemu-user/qemu-10.2.2/include/qemu}
D=${1:-$HERE}
[ -f "$QINC/qemu-plugin.h" ] || { echo "plugins/build.sh: no $QINC/qemu-plugin.h" >&2; exit 1; }
mkdir -p "$D"
for p in allblocks itrace; do
	# shellcheck disable=SC2046
	gcc -O2 -shared -fPIC -I"$QINC" $(pkg-config --cflags glib-2.0) "$HERE/$p.c" \
		-o "$D/lib$p.so.tmp" $(pkg-config --libs glib-2.0)
	mv -f "$D/lib$p.so.tmp" "$D/lib$p.so"
	echo "plugins/build.sh: $D/lib$p.so"
done
