#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/mutants.sh [PART [WORD]]: small mistakes in a copy of the source; the test of the part must find each of them.
# The mistakes stand in test/PART_mutants.txt.  PART: machine, lcd, sound or cart; all of them if it is not given.
# WORD: only mistakes with this in their name.  test/PART.c builds alone: it includes the files it tests.
# machine: with both machines; see below.  A mistake in the fast one that the small programs cannot find has a fourth word
# that begins with "fuzz": then test/fuzz.py compares it with the simple one, with the options that follow.  fuzz-picture:
# the fast one with lcd_fast.c, else with test/lcd_slow.c.  picture: the small programs, with lcd_fast.c.
# A mistake that its test cannot find, but the free test programs do, has a fourth word, the name of such a program as
# test/suites.py prints it: then that one is run (TESTS=FOLDER as in test/run.sh; without it: "needs the programs").
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
LRINC=${LRINC:-$HERE/../../build/in/deps/libretro-common/include}
CC=${CC:-gcc}; ONLY=${2:-}; TESTS=${TESTS:-}; export HERE T CC LRINC TESTS
SIMPLE="run.c machine.c lcd.c lcd_rgb.c sound.c cart.c"; export SIMPLE
FAST="run.c machine_fast.c cpu_run.c test/lcd_slow.c lcd_rgb.c sound.c cart.c"; export FAST
PICTURE="run.c machine_fast.c cpu_run.c lcd_fast.c painter.c lcd_rgb.c sound.c cart.c"; export PICTURE

cat > "$T/one.sh" <<'X'
part=$1 name=$2 file=$3 change=$4 program=$5
d=$T/$part-$name; mkdir -p "$d/test"
cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE/test/"*.c "$d/test"
sed -i "$change" "$d/$file"
if cmp -s "$d/$file" "$HERE/$file"; then echo "$part $name: THE MISTAKE WAS NOT MADE"; rm -r "$d"; exit; fi
build() { (cd "$d" && $CC -std=gnu11 -O1 -w -DPLAIN_COLOURS -I. -o "$@" -lm) 2> /dev/null || { echo "$part $name: DOES NOT BUILD"; rm -r "$d"; exit; }; }
case $part:$program in
*:fuzz*)
	# shellcheck disable=SC2086
	build s $SIMPLE
	case $program in fuzz-picture*) FAST=$PICTURE ;; esac
	# shellcheck disable=SC2086
	build f $FAST
	eval "set -- ${program#* }"			# an option can have blanks in it: -with "-R 3"
	if JOBS=1 python3 "$HERE/test/fuzz.py" "$d/s" "$d/f" -first "$@" > /dev/null; then echo "$part $name: NOT FOUND"; else echo "$part $name: found"; fi
	rm -r "$d"; exit ;;
machine: | machine:picture)
	[ "$file" = machine.c ] && files=$SIMPLE || files=$FAST
	[ -z "$program" ] || files=$PICTURE
	# shellcheck disable=SC2086
	build t test/machine.c ${files#run.c }
	if FIRST=1 timeout 300 "$d/t" > /dev/null 2>&1; then echo "$part $name: NOT FOUND"; else echo "$part $name: found"; fi
	rm -r "$d"; exit ;;
esac
if [ -n "$program" ]; then
	[ -n "$TESTS" ] || { echo "$part $name: needs the programs"; rm -r "$d"; exit; }
	(cd "$d" && $CC -std=gnu11 -O2 -w -DPLAIN_COLOURS -I. -o run $SIMPLE -lm) 2> /dev/null || { echo "$part $name: DOES NOT BUILD"; rm -r "$d"; exit; }
	if JOBS=1 python3 "$HERE/test/suites.py" "$d/run" "$TESTS" -only "$program" > "$d/log"; then echo "$part $name: NOT FOUND"; else echo "$part $name: found"; fi
	rm -r "$d"; exit
fi
if ! $CC -std=gnu11 -O1 -w -I"$d" -I"$LRINC" -o "$d/t" "$d/test/$part.c" -lm 2> /dev/null; then echo "$part $name: DOES NOT BUILD"; rm -r "$d"; exit; fi
if timeout 120 "$d/t" > /dev/null 2>&1; then echo "$part $name: NOT FOUND"; else echo "$part $name: found"; fi
rm -r "$d"
X
try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0%s\0%s\0' "$PART" "$1" "$2" "$3" "${4:-}" ;; esac; }
for PART in ${1:-machine lcd sound cart}; do
	# shellcheck disable=SC1090
	. "$HERE/test/${PART}_mutants.txt"
done > "$T/all"
xargs -0 -n 5 -P "${JOBS:-$(nproc)}" sh "$T/one.sh" < "$T/all" > "$T/log"
grep -v ': found$' "$T/log" | sort || true
for PART in ${1:-machine lcd sound cart}; do
	echo "$PART: $(grep -c "^$PART .*: found$" "$T/log" || true) of $(grep -c "^$PART " "$T/log" || true) mistakes found"
done
! grep -q 'NOT FOUND\|NOT MADE\|NOT BUILD' "$T/log"
