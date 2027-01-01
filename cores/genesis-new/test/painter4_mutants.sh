#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter4_mutants.sh [WORD [ROUNDS]]: the mistakes of painter4_mutants.txt, each in a copy of the core; painter4.sh
# must find it: those in painter4_mips.S in qemu, all others on this computer.  WORD: only mistakes with this in their
# name.  ROUNDS: how long to look, 1500 if not given: up to a minute for one that is not found, a few seconds for the
# others.  JOBS=N: so many at a time.
# Needs the toolchain and qemu for the assembly ($QEMU, else the one of tools/pr-qemu.sh); without them those are
# skipped.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; ROUNDS=${2:-1500}
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
export HERE T ROUNDS QEMU
cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$d"; cp "$HERE/test/painter4.c" "$d/test"
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
part=host rounds=$ROUNDS
case $file in *.S)
	if [ ! -x "$QEMU" ]; then echo "$name: skipped, no qemu"; exit; fi
	part=mips ;;
esac
if PART=$part JOBS=1 WERROR= NEWCORE=$d OUT=$d/out timeout 300 sh "$HERE/test/painter4.sh" "$rounds" > "$d/log" 2>&1; then
	echo "$name: NOT FOUND"
elif [ ! -x "$d/out/painter4/$part" ]; then echo "$name: DOES NOT BUILD"
else echo "$name: found ($(grep -m 1 -o '^round [0-9]*' "$d/log" || echo "the compiler's checks"))"; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
# shellcheck disable=SC1091
. "$HERE/test/painter4_mutants.txt" > "$T/all"
xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ': found' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
! grep -qv ': found\|: skipped' "$T/log"
