#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/sound_fast.sh [CASES [SEED]]   sound_fast.c beside sound.c (test/sound_fast.c says how), in as many processes as
#                                     this computer has processors: first with its loops in C, built for this computer
#                                     with the compiler's checks for memory and undefined behaviour; then the same with
#                                     a count for each line of sound_fast.c, all of them must have run; then with
#                                     sound_mips.S for the console's processor, in qemu, and there, too, each of its
#                                     instructions must have run, and none may want a HI or LO that a mul has spoiled.
#                                     CASES: for each process, 1000 if not given
# test/sound_fast.sh lists FILE...    the same with lists of what games asked, here and for the console's processor.  A tap
#                                     in the functions of sound.c can write them: struct asked in test/sound_fast.c,
#                                     and power or load at the begin.  None of a game goes into the repository
# test/sound_fast.sh mutants [WORD]   the mistakes of sound_fast_mutants.txt (those with WORD in the name), each in a
#                                     copy: the test must find it.  First once without a mistake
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
twice() {	# MORE COMPILER...: the file as the simple version, and as the fast one with the test
	more=$1; shift
	# shellcheck disable=SC2086
	"$@" $W -DSIMPLE -c -o simple.o "$SRC/test/sound_fast.c"
	# shellcheck disable=SC2086
	"$@" $W -o test "$SRC/test/sound_fast.c" simple.o $more
}
build() {	# host|lines|mips DIR: DIR/test
	mkdir -p "$2"
	(cd "$2" && case $1 in
	# shellcheck disable=SC2086
	host) twice "" ${CC:-gcc} ${CHECK--g -O1 -fsanitize=address,undefined -fno-sanitize-recover=all} ;;
	lines) twice "" "${CC:-gcc}" -O0 --coverage ;;
	# shellcheck disable=SC2046
	mips)
		"${X}gcc" $(core_flags O2) -c -o sound_mips.o "$SRC/sound_mips.S"
		twice sound_mips.o "${X}gcc" $(core_flags O2) $HIGH ;;
	esac)
}
[ "${1:-}" != build ] || { build "$2" "$3"; exit; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
if [ "${1:-}" = mutants ]; then
	ONLY=${2:-}; export HERE T QEMU
	cat > "$T/one.sh" <<'E'
name=$1 file=$2 change=$3 d=$T/$1 kind=host run="" first=300
mkdir -p "$d/test"; cp "$HERE"/*.c "$HERE"/*.h "$HERE"/*.S "$d"; cp "$HERE/test/sound_fast.c" "$d/test"
case $file$4 in *.S | *mips)
	kind=mips run="$QEMU -cpu 24Kc" first=60
	[ -x "$QEMU" ] || { echo "$name: skipped, no qemu"; exit; } ;;
esac
sed -i "$change" "$d/$file"
case $name in no-mistake*) ;; *)
	if cmp -s "$d/$file" "$HERE/$file"; then echo "$name: THE MISTAKE WAS NOT MADE"; exit; fi ;;
esac
if ! CHECK="-O1" NOWARN=-w NEWCORE=$d sh "$HERE/test/sound_fast.sh" build $kind "$d/o" > "$d/log" 2>&1; then
	echo "$name: DOES NOT BUILD"; exit
fi
for more in 1 4 16; do			# each time longer: some need a rare moment
	# shellcheck disable=SC2086
	timeout 200 $run "$d/o/test" $((first * more)) $((more * 1000)) > "$d/log" 2>&1 || {
		echo "$name: found, $(grep -m 1 WRONG "$d/log" | sed 's/^WRONG //' | cut -c1-90 || true)"; rm -r "$d"; exit; }
done
case $name in
no-mistake*) echo "without a mistake ($file): nothing is wrong" ;;
*) echo "$name: NOT FOUND" ;;
esac
rm -r "$d"
E
	try() { case $1 in *"$ONLY"*) printf '%s\0%s\0%s\0%s\0' "$1" "$2" "$3" "${4:-}" ;; esac; }
	# shellcheck disable=SC1091
	. "$HERE/test/sound_fast_mutants.txt" > "$T/all"
	for f in sound_fast.c sound_mips.S; do
		sh "$T/one.sh" "no-mistake-$f" $f '' '' | grep '^without\|skipped' ||
			{ echo "the test fails without a mistake, too"; exit 1; }
	done
	xargs -0 -n 4 -P "$n" sh "$T/one.sh" < "$T/all" | tee "$T/log"
	echo "$(grep -c ': found' "$T/log" || true) of $(wc -l < "$T/log") mistakes found"
	! grep -qv ': found\|: skipped' "$T/log"
	exit
fi
if [ "${1:-}" = lists ]; then
	shift; bad=0
	build host "$T/host"; "$T/host/test" -l "$@" || bad=1
	[ ! -x "$QEMU" ] || { build mips "$T/mips"; setarch -R "$QEMU" -cpu 24Kc "$T/mips/test" -l "$@" || bad=1; }
	exit $bad
fi
N=${1:-1000} SEED=${2:-1} bad=0
each() {	# NAME CASES COMMAND...
	name=$1 much=$2 pids=""; shift 2
	for i in $(seq "$n"); do
		"$@" "$much" $((SEED + (i - 1) * much)) > "$T/log.$i" 2>&1 & pids="$pids $!"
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
	(cd "$T/lines" && ./test "$N" "$SEED" > log) || { cat "$T/lines/log"; bad=1; }
	(cd "$T/lines" && ${GCOV:-gcov} -o . test-sound_fast.gcda > /dev/null)
	if grep '#####' "$T/lines/sound_fast.c.gcov"; then echo "these lines of sound_fast.c never ran"; bad=1
	else echo "each line of sound_fast.c ran"; fi
fi
if [ "${PART:-mips}" = mips ]; then
	if [ -x "$QEMU" ]; then
		build mips "$T/mips"
		each "the console's processor" $(((N + 3) / 4)) setarch -R "$QEMU" -cpu 24Kc "$T/mips/test"
		cd "$T/mips"
		# MIPS32: mul with three registers may leave anything in HI and LO.  qemu does not show that
		"${X}objdump" -d sound_mips.o | awk '/>:$/ { near = $2; at = "" } $3 ~ /^(div|mult)u?$/ { at = "" }
			$3 == "mul" { at = $1 }
			$3 ~ /^mf(hi|lo)$/ && at != "" { print near, $0, "  but mul at", at; bad = 1 } END { exit bad }' || bad=1
		# once more, and qemu writes down what it translates: each piece when it is to run
		setarch -R "$QEMU" -cpu 24Kc -d in_asm -D log ./test $(((N + 3) / 4)) "$SEED" > /dev/null || bad=1
		at=$((0x$("${X}nm" test | sed -n 's/ T sound_to$//p') - 0x$("${X}nm" sound_mips.o | sed -n 's/ T sound_to$//p')))
		end=$((at + 0x$("${X}size" -A -x sound_mips.o | sed -n 's/^\.text *0x\([0-9a-f]*\).*/\1/p')))
		sed -n 's/^0x\([0-9a-f]*\): .*/\1/p' log | sort -u > ran
		"${X}objdump" -d --start-address=$at --stop-address=$end test | awk 'NR == FNR { ran[$1]; next }
			/>:$/ { near = $2 } /^[0-9a-f]+:\t/ { sub(":", "", $1); all++
			if (!($1 in ran) && $3 != "nop") { print near, $0; bad = 1 } }
			END { print (bad ? "these of the" : "each of the"), all, "instructions of sound_mips.S",
				bad ? "never ran" : "ran"; exit bad }' ran - || bad=1
	else echo "the sound on the console's processor: skipped, no qemu ($QEMU)"; fi
fi
exit $bad
