#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter_mutants.sh [WORD [STORIES]]: the mistakes of painter_mutants.txt, each in a copy of the core;
# painter.c in this folder must find it: those in painter_mips.S in qemu, all others on this computer.  WORD: only
# mistakes with this in their name.  STORIES: how long to look, 20000 if not given (a tenth of that in qemu): up to two
# minutes for one that is not found, a few seconds for the others.  JOBS=N: so many at a time.
# Needs the toolchain and qemu for the assembly ($QEMU, else the one of tools/pr-qemu.sh); without them those are
# skipped.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; STORIES=${2:-20000}
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}; CC=${CC:-gcc}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
MIPS="${X}gcc $(core_flags O2)"; export HERE T STORIES QEMU CC MIPS HIGH
cat > "$T/one.sh" <<'Y'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$d"; cp "$HERE/test/painter.c" "$d/test"
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
F="-std=gnu11 -w -DFAST_PICTURE -DTURNS=200 -I$d"
case $file in
*.S)	if [ ! -x "$QEMU" ]; then echo "$name: skipped, no qemu"; exit; fi
	$MIPS $F -DPAINTER_ASM $HIGH -o "$d/t" "$d/test/painter.c" "$d/painter.c" "$d/$file" 2> "$d/log" ||
		{ echo "$name: DOES NOT BUILD"; exit; }
	run="setarch -R $QEMU -cpu 24Kc $d/t $((STORIES / 10))" ;;
*)	$CC $F -O1 -o "$d/t" "$d/test/painter.c" "$d/painter.c" 2> "$d/log" || { echo "$name: DOES NOT BUILD"; exit; }
	run="$d/t $STORIES" ;;
esac
end=0; timeout 600 $run > "$d/log" 2>&1 || end=$?
story=$(grep -m 1 -o '^story [0-9]*' "$d/log") || story="it breaks off"
case $end in
0)	echo "$name: NOT FOUND" ;;
124)	echo "$name: NOT FOUND, 10 minutes were too short" ;;
*)	echo "$name: found ($story)" ;;
esac
rm -r "$d"
Y
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
# shellcheck disable=SC1091
. "$HERE/test/painter_mutants.txt" > "$T/all"
xargs -r -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ': found' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
! grep -qv ': found\|: skipped' "$T/log"
