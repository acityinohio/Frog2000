#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sm83_mips.sh [ROUNDS [SEED]]   the processor in assembly beside the one in C (sm83_mips.c says how), twice: as
#                                     it goes into the core, and with counters (then it must have come to each label);
#                                     in as many processes as this computer has processors, each with its own seed.
#                                     Before that the C beside itself on this computer, with gcc's sanitizers.
#                                     ROUNDS: 100 if not given
# test/sm83_mips.sh mutants [WORD]    the mistakes of sm83_mips_mutants.txt (those with WORD in the name), each in a
#                                     copy: the test must find it.  First once without a mistake
# test/sm83_mips.sh build DIR [COUNT] only builds the test, as DIR/test
#
# Needs the toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without qemu it is skipped.  JOBS=N: so many
# processes.  NEWCORE=DIR: another folder than cores/frog2000-gb.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
build() {	# DIR [COUNT]
	mkdir -p "$1"
	COUNT=${2:+1} python3 "$SRC/sm83_mips.py" > "$1/sm83_mips.S" 2> /dev/null
	# shellcheck disable=SC2046,SC2086
	"${X}gcc" $(core_flags O2) -std=gnu11 -Wall -Wextra -Werror ${2:+-DCOUNT} ${NOWARN:-} $HIGH -I"$SRC" -o "$1/test" \
		"$SRC/test/sm83_mips.c" "$1/sm83_mips.S"
}
[ "${1:-}" != build ] || { build "$2" "${3:-}"; exit; }
[ -x "$QEMU" ] || { echo "the processor in assembly: skipped, no qemu ($QEMU)"; exit 0; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
n=${JOBS:-$(nproc)}
if [ "${1:-}" = mutants ]; then
	ONLY=${2:-}; export HERE T QEMU
	cat > "$T/one.sh" <<'X'
name=$1 file=$2 change=$3 d=$T/$1
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.py "$d"; cp "$HERE/test/sm83_mips.c" "$d/test"
sed -i "$change" "$d/$file"
if [ "$name" != no-mistake ] && cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi
NOWARN=-w NEWCORE=$d sh "$HERE/test/sm83_mips.sh" build "$d/o" > "$d/log" 2>&1 ||
	{ echo "$name: DOES NOT BUILD"; exit; }
for seed in 1 2 3 4; do			# each time longer: some need a rare moment
	nice timeout $((60 * seed)) "$QEMU" -cpu 24Kc "$d/o/test" $((40 * seed * seed)) $seed > "$d/log" 2>&1 ||
		{ echo "$name: found"; rm -r "$d"; exit; }
done
if [ "$name" = no-mistake ]; then echo "without a mistake: nothing is wrong"; else echo "$name: NOT FOUND"; fi
rm -r "$d"
X
	try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0' "$1" "$2" "$3" ;; esac; }
	# shellcheck disable=SC1091
	. "$HERE/test/sm83_mips_mutants.txt" > "$T/all"
	sh "$T/one.sh" no-mistake sm83_mips.py '' | grep '^without' ||
		{ echo "the test fails without a mistake, too"; exit 1; }
	xargs -0 -n 3 -P "$n" sh "$T/one.sh" < "$T/all" | tee "$T/log"
	echo "$(grep -c ': found$' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
	! grep -qv ': found$' "$T/log"
	exit
fi
gcc -std=gnu11 -g -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$SRC" \
	-o "$T/host" "$SRC/test/sm83_mips.c" "$SRC/cpu_run.c"
nice "$T/host" $((${1:-100} / 10 + 1)) "${2:-1}"
build "$T/plain"; build "$T/count" COUNT
pids="" bad=0
for i in $(seq "$n"); do
	for k in plain count; do
		nice setarch -R "$QEMU" -cpu 24Kc "$T/$k/test" "${1:-100}" $((${2:-1} + i - 1)) > "$T/log.$k.$i" 2>&1 &
		pids="$pids $!"
	done
done
for p in $pids; do wait "$p" || bad=1; done
grep -h 'WRONG\|NOT REACHED' -A 8 "$T"/log.* | head -${LINES_SHOWN:-40} || true
tail -qn 1 "$T"/log.*
exit $bad
