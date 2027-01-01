#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh [PART [WORD]]: small mistakes in a copy of the source; the test of the part must find each of them.
# The mistakes stand in test/PART_mutants.txt.  PART: m68k, z80, fm, psg, vdp, picture, machine, cart or sms; all of
# them if it is not given.  WORD: only mistakes with this in their name.  Those in libretro.c (cart) need libretro.h:
# see run.sh.  The fast parts have their own: cpu_mips.sh mutants, painter_mutants.sh, painter4_mutants.sh,
# sound_fast_mutants.sh, z80_mips_mutants.sh and z80_small_mutants.sh; so has the whole core: life_mutants.sh.
#
# The mistakes in the two processors that only the lists of SingleStepTests can find need the lists as test/run.sh
# converts them: M68000=DIR, X680X0=DIR and Z80=DIR.  Without them those are counted as "need the lists", not as found.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
CC=${CC:-gcc}; ONLY=${2:-}; export HERE T CC LRINC

cat > "$T/one.sh" <<'X'
part=$1 name=$2 file=$3 change=$4
d=$T/$part-$name; mkdir -p "$d/test"
cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE/test/$part"*.[ch] "$d/test"
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$part $name: THE MISTAKE WAS NOT MADE"; rm -r "$d"; exit; fi
arg=""; [ "$part" != picture ] || arg=20000
ways=-w; [ "$part" != sms ] || ways="-w -DSIMPLE_PICTURE"		# with painter4.c and with picture4.c
for way in $ways; do
	if ! $CC -std=gnu11 -O1 -w "$way" -I"$d" -I"$LRINC" -o "$d/t" "$d/test/$part.c" -lm 2> /dev/null; then
		echo "$part $name: DOES NOT BUILD"; rm -r "$d"; exit; fi
	if ! timeout 120 "$d/t" $arg > /dev/null 2>&1; then echo "$part $name: found"; rm -r "$d"; exit; fi
done
case $part in m68k) lists="${M68000:-} ${X680X0:-}" ;; z80) lists=${Z80:-} ;; *) lists="" ;; esac
if [ -n "${lists# }" ]; then
	# shellcheck disable=SC2086
	if find $lists -type f -print0 | xargs -0 -n 64 "$d/t" > /dev/null 2>&1; then echo "$part $name: NOT FOUND"; else echo "$part $name: found"; fi
else case $part in m68k|z80) echo "$part $name: needs the lists" ;; *) echo "$part $name: NOT FOUND" ;; esac; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0%s\0' "$PART" "$1" "$2" "$3" ;; esac; }
for PART in ${1:-m68k z80 fm psg vdp picture machine cart sms}; do
	# shellcheck disable=SC1090
	. "$HERE/test/${PART}_mutants.txt"
done > "$T/all"
xargs -0 -n 4 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" > "$T/log"
grep -v ': found$' "$T/log" | sort || true
for PART in ${1:-m68k z80 fm psg vdp picture machine cart sms}; do
	echo "$PART: $(grep -c "^$PART .*: found$" "$T/log" || true) of $(grep -c "^$PART " "$T/log" || true) mistakes found"
done
! grep -q 'NOT FOUND\|NOT MADE\|NOT BUILD' "$T/log"
