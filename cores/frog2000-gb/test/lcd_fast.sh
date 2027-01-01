#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/lcd_fast.sh [PICTURES [SEED]]  lcd_fast.c beside lcd.c (test/lcd_fast.c says how), in as many processes as this
#                                     computer has processors, with the compiler's checks for memory and undefined
#                                     behaviour; then the same with a count for each line of lcd_fast.c: those that never
#                                     ran are printed.  PICTURES: for each process, 400 if not given.  STATES="FILE...":
#                                     states (run.c -o RUN:FILE), for real video memory
# test/lcd_fast.sh mutants [WORD]     the mistakes of lcd_fast_mutants.txt (those with WORD in the name), each in a copy:
#                                     the test must find it.  First once without a mistake
#
# JOBS=N: so many processes.  PART=host or lines: only that one.  NEWCORE=DIR: another folder than this one.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}; n=${JOBS:-$(nproc)}
build() {	# host|lines|quick DIR: DIR/test
	mkdir -p "$2"
	case $1 in
	host) o="-g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror" ;;
	lines) o="-O0 --coverage" ;;
	quick) o="-O1 -w" ;;
	esac
	(	# lcd.c is in there twice: as the judge, and as a part of lcd_fast.c
		cd "$2"
		for f in "judge -DJUDGE test/lcd_fast.c" "fast -DFAST test/lcd_fast.c" "painter -DFAST painter.c" "rgb -DFAST lcd_rgb.c"; do
			# shellcheck disable=SC2086
			set -- $f
			# shellcheck disable=SC2086
			${CC:-gcc} -std=gnu11 $o -DPLAIN_COLOURS -I"$SRC" "$2" -c -o "$1.o" "$SRC/$3"
		done
		# shellcheck disable=SC2086
		${CC:-gcc} $o -o test judge.o fast.o painter.o rgb.o
	)
}
[ "${1:-}" != build ] || { build "$2" "$3"; exit; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if [ "${1:-}" = mutants ]; then
	ONLY=${2:-}; export HERE T
	cat > "$T/one.sh" <<'E'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$d"; cp "$HERE/test/lcd_fast.c" "$d/test"
sed -i "$change" "$d/$file"
if [ "$name" != no-mistake ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
if ! NEWCORE=$d sh "$HERE/test/lcd_fast.sh" build quick "$d/o" > "$d/log" 2>&1; then echo "$name: DOES NOT BUILD"; exit; fi
for much in 60 300 1500 4000; do	# each time longer: some need a rare moment
	nice timeout 900 "$d/o/test" -n $much -s $((much * 7)) > "$d/log" 2>&1 && continue
	if [ $? = 124 ] && [ "$name" != no-mistake ]; then echo "$name: NOT READY IN TIME"; else echo "$name: found"; fi
	rm -r "$d"; exit
done
case $name in
no-mistake) echo "without a mistake: nothing is wrong" ;;
*) echo "$name: NOT FOUND" ;;
esac
rm -r "$d"
E
	try() {		# NAME FILE CHANGE
		case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac
	}
	# shellcheck disable=SC1091
	. "$HERE/test/lcd_fast_mutants.txt" > "$T/all"
	sh "$T/one.sh" no-mistake lcd_fast.c '' | grep '^without' || { echo "the test fails without a mistake, too"; exit 1; }
	xargs -0 -n 3 -P "$n" sh "$T/one.sh" < "$T/all" | tee "$T/log"
	echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
	! grep -qv ': found$' "$T/log"
	exit
fi
N=${1:-400} FIRST=${2:-1} bad=0 states=
for s in ${STATES:-}; do states="$states -l $s"; done
for part in ${PART:-host lines}; do
	build "$part" "$T/$part"; pids=
	for i in $(seq "$n"); do
		# shellcheck disable=SC2086
		"$T/$part/test" -v -n "$N" -s $((FIRST + i * 100000)) $states > "$T/log.$i" 2>&1 & pids="$pids $!"
	done
	i=0
	for p in $pids; do
		i=$((i + 1))
		wait "$p" || { bad=1; cat "$T/log.$i"; }
	done
	[ "$part" != host ] || [ $bad = 1 ] || cat "$T/log.1"
	[ "$part" != lines ] || (cd "$T/lines"; gcov -p fast.o > /dev/null 2>&1; echo "these lines did not run:"
		grep '#####' ./*'#lcd_fast.c.gcov' | grep -v 'test#' | sed 's/^.*#####: *//')
done
[ $bad = 1 ] || echo "lcd_fast: $((n * N)) pictures, all the same"
exit $bad
