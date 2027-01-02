#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/z80_small_mutants.sh [WORD [ROUNDS]]: the mistakes of z80_small_mutants.txt, each in a copy of the core;
# z80_small.sh must find it.  WORD: only those with this in their name.  ROUNDS: how long to look first (1).  JOBS=N: so
# many at a time.  About 10 seconds for each.  Needs the toolchain and qemu.
# First the same without a mistake: that one must not be found.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; ROUNDS=${2:-1}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
export HERE T ROUNDS
cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$d"; cp "$HERE/test/z80_small.c" "$d/test"
sed -i "$change" "$d/$file"
if [ "$name" != "no-mistake" ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
for seed in 1 2 3 4; do			# each time longer: some need a rare moment
	if JOBS=1 NEWCORE=$d OUT=$d/out sh "$HERE/test/z80_small.sh" $((ROUNDS * seed * seed)) $seed > "$d/log" 2>&1; then
		continue
	fi
	if [ ! -x "$d/out/z80-small/test" ]; then echo "$name: DOES NOT BUILD"; exit; fi
	# a place that was not reached is no proof
	if grep -q '^WRONG:' "$d/log" || ! grep -q 'NOT REACHED' "$d/log"; then echo "$name: found"; rm -r "$d"; exit; fi
done
if [ "$name" = "no-mistake" ]; then echo "without a mistake: nothing is wrong"; else echo "$name: NOT FOUND"; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
# shellcheck disable=SC1091
. "$HERE/test/z80_small_mutants.txt" > "$T/all"
sh "$T/one.sh" no-mistake z80_small.py '' | grep '^without' || { echo "the test fails without a mistake, too"; exit 1; }
xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
! grep -qv ': found$' "$T/log"
