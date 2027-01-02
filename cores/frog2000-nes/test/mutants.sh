#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh [PART [WORD]]: small mistakes in a copy of the source; the test of the part must find each of them.
# The mistakes stand in test/PART_mutants.txt, the test is test/PART.c (or test/PART.sh, if a part needs more than a
# compiler: it gets the folder of the copy as its argument, and ends with 3 if that does not build).  PART: one of these
# names; all of them if it is not given.
# Those of the whole core (life_mutants.txt) have a script of their own: life_mutants.sh.
# WORD: only mistakes with this in their name.
#
# A test may take files that are not in the repository (test/run.sh says which): what is in the variable PART_ARGS, in
# capitals, is given to it, as test/run.sh does it.  JOBS=N: so many at once, 2 if it is not given.  LIMIT=S: a test
# that runs longer than S seconds has found the mistake (a program that waits for ever).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
CC=${CC:-gcc}; ONLY=${2:-}; LIMIT=${LIMIT:-60}; export HERE T CC LRINC LIMIT
PARTS=${1:-$(cd "$HERE/test" && ls ./*_mutants.txt | sed 's/^..//;s/_mutants.txt$//' | grep -v '^life$')}

cat > "$T/one.sh" <<'X'
part=$1 name=$2 file=$3 change=$4
d=$T/$part-$name; mkdir -p "$d/test"
cp "$HERE"/*.[chS] "$HERE"/*.py "$d"; cp "$HERE"/test/*.[ch] "$d/test"; cp "$HERE/test/$part.sh" "$d/test" 2> /dev/null || true
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$part $name: THE MISTAKE WAS NOT MADE"; rm -r "$d"; exit; fi
eval "args=\${$(echo "$part" | tr a-z A-Z)_ARGS:-}"
if [ -f "$d/test/$part.sh" ]; then
	# shellcheck disable=SC2086
	WARN=-w timeout "$LIMIT" sh "$d/test/$part.sh" "$d" $args > /dev/null 2>&1 && c=0 || c=$?
	case $c in 0) echo "$part $name: NOT FOUND" ;; 3) echo "$part $name: DOES NOT BUILD" ;; *) echo "$part $name: found" ;; esac
elif ! $CC -std=gnu11 -O1 -w -I"$d" -I"$LRINC" -o "$d/t" "$d/test/$part.c" -lm 2> "$d/log"; then
	echo "$part $name: DOES NOT BUILD"
# shellcheck disable=SC2086
elif timeout "$LIMIT" "$d/t" $args > /dev/null 2>&1; then echo "$part $name: NOT FOUND"
else echo "$part $name: found"; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0%s\0' "$PART" "$1" "$2" "$3" ;; esac; }
for PART in $PARTS; do
	# shellcheck disable=SC1090
	. "$HERE/test/${PART}_mutants.txt"
done > "$T/all"
xargs -0 -n 4 -P "${JOBS:-2}" sh "$T/one.sh" < "$T/all" > "$T/log"
grep -v ': found$' "$T/log" | sort || true
for PART in $PARTS; do
	echo "$PART: $(grep -c "^$PART .*: found$" "$T/log" || true) of $(grep -c "^$PART " "$T/log" || true) mistakes found"
done
! grep -q 'NOT FOUND\|NOT MADE\|NOT BUILD' "$T/log"
