#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/painter.sh [STORIES [FIRST]]   painter.c beside a plain painter (test/painter.c says how), in as many processes
#                                     as this computer has processors: first with the inner loops in C, built for this
#                                     computer with the compiler's checks for memory and undefined behaviour; then the
#                                     same with a count for each line of painter.c, all of them must have run; then with
#                                     the loops of painter_mips.S for the console's processor, in qemu.
#                                     STORIES: for each process, 200 if not given (a quarter of it in qemu)
# test/painter.sh mutants [WORD]      the mistakes of painter_mutants.txt (those with WORD in the name), each in a copy:
#                                     the test must find it.  First once without a mistake
#
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu that part is skipped.
# JOBS=N: so many processes.  PART=host, lines or mips: only that one.  NEWCORE=DIR: another folder than
# cores/frog2000-gb.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
n=${JOBS:-$(nproc)}
W="-std=gnu11 -Wall -Wextra -Werror ${NOWARN:-} -I$SRC"
build() {	# host|lines|mips DIR: DIR/test
	mkdir -p "$2"
	case $1 in
	# shellcheck disable=SC2046
	mips) "${X}gcc" $(core_flags O2) -std=gnu11 -I"$SRC" -Dgb_shown=judge_shown -c -o "$2/judge.o" "$SRC/lcd.c" ;;
	*) ${CC:-gcc} -O2 -std=gnu11 -I"$SRC" -Dgb_shown=judge_shown -c -o "$2/judge.o" "$SRC/lcd.c" ;;
	esac
	case $1 in
	# shellcheck disable=SC2086
	host) ${CC:-gcc} -g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all $W -o "$2/test" "$SRC/test/painter.c" "$2/judge.o" ;;
	# shellcheck disable=SC2086
	lines) (cd "$2" && ${CC:-gcc} -O0 --coverage $W -o test "$SRC/test/painter.c" judge.o) ;;
	# shellcheck disable=SC2046,SC2086
	mips) "${X}gcc" $(core_flags O2) $W $HIGH -o "$2/test" "$SRC/test/painter.c" "$SRC/painter_mips.S" "$2/judge.o" ;;
	esac
}
[ "${1:-}" != build ] || { build "$2" "$3"; exit; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if [ "${1:-}" = mutants ]; then
	ONLY=${2:-}; export HERE T QEMU
	cat > "$T/one.sh" <<'E'
name=$1 file=$2 change=$3 kind=$4 d=$T/$1 run=""
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$d"; cp "$HERE/test/painter.c" "$d/test"
if [ $kind = mips ]; then
	run="$QEMU -cpu 24Kc"
	[ -x "$QEMU" ] || { echo "$name: skipped, no qemu"; exit; }
fi
sed -i "$change" "$d/$file"
if [ "$name" != no-mistake ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
if ! NOWARN=-w NEWCORE=$d sh "$HERE/test/painter.sh" build $kind "$d/o" > "$d/log" 2>&1; then
	echo "$name: DOES NOT BUILD"; exit
fi
for much in 10 30 150; do		# each time longer: some need a rare moment
	# shellcheck disable=SC2086
	nice timeout 300 $run "$d/o/test" $much $((much * 7)) > "$d/log" 2>&1 || { echo "$name: found"; rm -r "$d"; exit; }
done
case $name in
no-mistake) echo "without a mistake ($kind): nothing is wrong" ;;
*) echo "$name: NOT FOUND" ;;
esac
rm -r "$d"
E
	try() {		# NAME FILE CHANGE [mips]: this one in qemu, as the loops in C do not mind it
		case $2 in *.S) set -- "$1" "$2" "$3" mips ;; esac
		case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0%s\0' "$1" "$2" "$3" "${4:-host}" ;; esac
	}
	# shellcheck disable=SC1091
	. "$HERE/test/painter_mutants.txt" > "$T/all"
	for k in host mips; do
		tr '\0' '\n' < "$T/all" | grep -qx $k || continue
		sh "$T/one.sh" no-mistake painter.c '' $k | grep '^without\|skipped' ||
			{ echo "the test fails without a mistake, too"; exit 1; }
	done
	xargs -0 -n 4 -P "$n" sh "$T/one.sh" < "$T/all" | tee "$T/log"
	echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
	! grep -qv ': found$\|: skipped' "$T/log"
	exit
fi
N=${1:-200} FIRST=${2:-1} bad=0
each() {	# NAME STORIES COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do
		"$@" "$much" $((FIRST + (i - 1) * much)) > "$T/log.$i" 2>&1 & pids="$pids $!"
	done
	for p in $pids; do wait "$p" || bad=1; done
	for i in $(seq "$n"); do sed "s/^/$name: /" "$T/log.$i" | head -12; done
}
if [ "${PART:-host}" = host ]; then
	build host "$T/host"
	each "this computer" "$N" "$T/host/test"
fi
if [ "${PART:-lines}" = lines ]; then
	build lines "$T/lines"
	(cd "$T/lines" && ./test "$N" "$FIRST" > log) || { cat "$T/lines/log"; bad=1; }
	(cd "$T/lines" && ${GCOV:-gcov} -p ./*.gcda > /dev/null)
	counts=$(grep -l 'void paint_loaded(void) {' "$T/lines/"*.gcov)	# and not those of test/painter.c
	if grep '#####' "$counts"; then echo "these lines of painter.c never ran"; bad=1
	else echo "each line of painter.c ran"; fi
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		build mips "$T/mips"
		each "the console's processor" $(((N + 3) / 4)) setarch -R "$QEMU" -cpu 24Kc "$T/mips/test"
	else echo "the painter on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
