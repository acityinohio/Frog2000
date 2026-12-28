# SPDX-License-Identifier: MIT
# layout/retrain/env.sh: sourced (bash) by the scripts here.
#   RT      work directory, default $OUT/snes/retrain (about 1 GB of traces while it runs)
#   JOBS    table of the training and measuring workloads, one per line, tab separated:
#           KEY  -  -  ROM  WARMUP  FRAMES  ARGS(or -)  TITLE      (e.g. --state=... --pad=...)
#           KEYs: play-L21 L24 L27 L30, poweron-L14 ... L29, homebrew-L37 L40 L43 (weights in opt3.sh)
#   DEVREF  a device frogbench whose bench pins are met (where frogbench, libfrog and libc sit); default the final one
D=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd); C=$(cd "$D/../.." && pwd)
_t=${TC-}; HERE=$C; unset TC; . "$C/../common.sh"; set +eu
export X RTX=$X FROG2000_OUT=$OUT RT=${RT:-$OUT/snes/retrain} FROG2000 D C OUT WORK
JOBS_TSV=${JOBS_TSV:-$RT/jobs.tsv}; export JOBS_TSV; DEVREF=${DEVREF:-$OUT/bench/device/frogbench-snes9x2005-frog2000}
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}; export QEMU; mkdir -p "$RT/lay/tr" "$RT/bin" "$RT/prof/res" "$RT/log"
PINSF=${PINSF:-$FROG2000/bench/layout/snes9x2005-frog2000.pins}; export PINSF
KEYS13="play-L27 play-L21 play-L24 play-L30 poweron-L20 poweron-L26 poweron-L23 poweron-L29 poweron-L17 poweron-L14 homebrew-L37 homebrew-L40 homebrew-L43"
job() { IFS=$'\t' read -r k _b _b0 ROM WU F XA N < <(awk -F'\t' -v k="$1" '$1==k' "$JOBS_TSV"); [ "$XA" = - ] && XA=; [ -n "$ROM" ]; }
plug() { # NAME.c -> $RT/bin/libNAME.so
	[ "$RT/bin/lib$(basename "$1" .c).so" -nt "$1" ] || gcc -O2 -shared -fPIC -I"$(dirname "$QEMU")/../include" $(pkg-config --cflags glib-2.0) -o "$RT/bin/lib$(basename "$1" .c).so" "$1"; }
defs() { sed -n 's/^FROG2000_DEFS=${FROG2000_DEFS-\(.*\)}$/\1/p' "$C/build.sh"; }
