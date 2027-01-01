#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/life_mutants.sh [WORD [LIVES]]: the mistakes of life_mutants.txt, each in a copy of the core; life.sh must find
# it.  WORD: only those with this in their name.  LIVES: in so many at most (40).  JOBS=N: so many mistakes at a time.
# Half a minute to some minutes for each.  CPU=, PICTURE=, SOUND= as for build.sh: which parts are the fast ones.
# A mistake in what only the assembly uses is looked for in qemu, any other one on this computer.
# First the same without a mistake: that one must not be found.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); ONLY=${1:-}; LIVES=${2:-40}
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
. "$HERE/../common.sh"
export HERE T LIVES FROG2000
cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 d=$T/tree/$1/cores/frog2000-nes
mkdir -p "$d"; for f in "$HERE"/*.[chS] "$HERE"/*.py "$HERE/build.sh" "$HERE/layout" "$HERE/test"; do [ ! -e "$f" ] || cp -r "$f" "$d"; done
cp -r "$HERE/../common.sh" "$HERE/../frog2000-snes" "$d/.."
sed -i "$change" "$d/$file"
if [ "$name" != no-mistake ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
case $name in no-mistake) part=${PART:-host qemu} ;; asm-*) part=qemu ;; *) part=host ;; esac
[ "$name" != no-mistake ] || LIVES=6
if PART=$part JOBS=1 STOP=255 NEWCORE=$d OUT=$d/out sh "$HERE/test/life.sh" "$LIVES" > "$d/log" 2>&1; then
	if grep -q skipped "$d/log"; then echo "$name: $(grep -m 1 skipped "$d/log")"
	elif [ "$name" = no-mistake ]; then echo "without a mistake: nothing is wrong"
	else echo "$name: NOT FOUND"; fi
elif grep -q '^WRONG: life' "$d/log"; then echo "$name: found"
else echo "$name: DOES NOT BUILD"; tail -n 5 "$d/log"; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
# shellcheck disable=SC1091
. "$HERE/test/life_mutants.txt" > "$T/all"
sh "$T/one.sh" no-mistake machine.c '' | grep '^without' || { echo "the test fails without a mistake, too"; exit 1; }
xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
! grep -qv ': found$' "$T/log"
