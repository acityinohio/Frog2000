#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sound_fast_mutants.sh [WORD]: small mistakes in a copy of sound_fast.c and sound_mips.S; test/sound_fast.sh must
# find each of them.  The mistakes stand in test/sound_fast_mutants.txt.  Those in sound_mips.S need the toolchain and
# qemu; without them they are left out.  WORD: only mistakes with this in their name.  JOBS=N: so many at a time.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
ONLY=${1:-}; export HERE T

cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 part=host cases=${CASES:-1500}
[ "$file" = sound_fast.c ] || { part=mips; cases=400; }
d=$T/$name; mkdir -p "$d/test"
cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$d"; cp "$HERE/test/sound_fast.c" "$d/test"
[ -z "$change" ] || sed -i "$change" "$d/$file"
if [ -n "$change" ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
ok=0
WERROR="" CHECK="-O1 -w" NEWCORE=$d OUT=$d PART=$part JOBS=1 \
	timeout 100 sh "$HERE/test/sound_fast.sh" "$cases" > "$d/log" 2>&1 || ok=$?
if grep -q ": skipped, no qemu" "$d/log"; then echo "$name: left out, no qemu or no toolchain"
elif grep -q "[Ee]rror:" "$d/log"; then echo "$name: DOES NOT BUILD"
elif [ -z "$change" ]; then [ $ok = 0 ] || echo "$name: THERE IS A MISTAKE ALREADY"
elif [ $ok = 0 ]; then echo "$name: NOT FOUND"
else echo "$name: found ($( (grep -m 1 WRONG "$d/log" || echo "it stops with $ok") | sed 's/^WRONG //' | cut -c1-90))"
fi
rm -rf "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
{
	printf '%s\0%s\0%s\0' none sound_fast.c "" none-mips sound_mips.S ""
	. "$HERE/test/sound_fast_mutants.txt"
} > "$T/all"
xargs -0 -n 3 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" | tee "$T/log"
echo "$(grep -c ": found" "$T/log" || true) of $(($(tr '\0' '\n' < "$T/all" | wc -l) / 3 - 2)) mistakes found"
! grep -q ': [A-Z][A-Z]' "$T/log"
