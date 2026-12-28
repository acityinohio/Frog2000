#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/fr/matched.sh NAME REFSIM ["EXTRADEFS"]
#   Matched-layout cost build of the compositor (README, r9): the shipped
#   I-cache order with the engine's sections (.text.fr_*, then the
#   .text.zz_frpad pad of -DFR_LAYPAD) placed right after
#   S9xUpdateScreenRange, the pad sized (3 tries) so that every function
#   after it keeps its address mod 8192 against REFSIM (the simlink binary
#   of the build without the engine, layout/icopt/simlink.sh); fr_g is one
#   16 KiB object (all of the engine's state, r10), so .bss keeps its sets too.  Then laycheck.py.  Builds
#   VARIANT=NAME (FROG2000 defs + -DFR_ENGINE + EXTRADEFS) and the simlink
#   binary $OUT/snes/fr/sim-NAME for the cost model (layout/icopt).
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
N=$1; REF=$2; D=${3:-}
mkdir -p "$OUT/snes/fr"; ORD=$OUT/snes/fr/$N.order
if grep -q 'zz_frpad' "$HERE/layout/snes9x2005.order"; then   # r10: the shipped order has them
	cp "$HERE/layout/snes9x2005.order" "$ORD"
else
	sed 's#^  \*(.text.S9xUpdateScreenRange)$#&\n  *(.text.fr_*)\n  *(.text.zz_frpad)#' "$HERE/layout/snes9x2005.order" > "$ORD"
fi
ref=$(${X}nm "$REF" | awk '$3=="Apu8B"{print $1}')   # first r8 function after the renderer
P=64
for it in 1 2 3; do
	(cd "$HERE" && VARIANT=$N ORDER=$ORD DEFS="-DGSU_ASM -DCPU_GEN_ASM -DSPC_CATCHUP -DM7_ASM -DFR_ENGINE $D -DFR_LAYPAD=$P" ./build.sh > "$OUT/snes/fr/$N.build.log" 2>&1)
	TMPDIR=${TMPDIR:-/tmp} sh "$HERE/layout/icopt/simlink.sh" "$OUT/cores/snes9x2005-$N.a" "$OUT/snes/fr/sim-$N" "$ORD" > /dev/null
	a=$(${X}nm "$OUT/snes/fr/sim-$N" | awk '$3=="Apu8B"{print $1}')
	d=$(( (0x$a - 0x$ref) % 8192 ))
	[ $d -eq 0 ] && break
	P=$(( P + 8192 - d )); [ $P -ge 8192 ] && P=$((P - 8192))
done
echo "matched: $N pad $P shift $(( 0x$a - 0x$ref ))"
python3 -I "$HERE/test/fr/laycheck.py" "$REF" "$OUT/snes/fr/sim-$N" 3
