#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/z80_mips_mutants.sh [WORD [ROUNDS]]: the mistakes of z80_mips_mutants.txt, each in a copy of the core;
# z80_mips.sh must find it.  WORD: only those with this in their name.  ROUNDS: how long to look first (3).  JOBS=N: so
# many at a time.  About 10 seconds for each.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; ROUNDS=${2:-3}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
export HERE T ROUNDS
cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$d"; cp "$HERE/test/z80_mips.c" "$d/test"
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
for seed in 1 2 3 4; do			# each time longer: some need a rare moment
	if JOBS=1 NEWCORE=$d OUT=$d/out sh "$HERE/test/z80_mips.sh" $((ROUNDS * seed * seed)) $seed > "$d/log" 2>&1; then
		continue
	fi
	if [ ! -x "$d/out/z80-mips/test" ]; then echo "$name: DOES NOT BUILD"; exit; fi
	if grep -q '^WRONG:' "$d/log" || ! grep -q 'NOT REACHED' "$d/log"; then echo "$name: found"; rm -r "$d"; exit; fi
done
echo "$name: NOT FOUND"; rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
. "$HERE/test/z80_mips_mutants.txt" > "$T/all"
xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
! grep -qv ': found$' "$T/log"
