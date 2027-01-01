#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/life.sh [LIVES [STEPS [SEED [GAME[=STATE]...]]]]: the whole core through the interface that the player uses, in
# long random lives: games one after the other, states saved and loaded, resets, battery memory, hidden pictures,
# refusals (life.c says how).  Each life is lived four times and has to be the same each time:
# - with the simple version, and with the fast parts as far as they are in C and the compiler's checks for memory and
#   undefined behaviour, on this computer;
# - with all fast parts and their order in memory as build.sh makes them, in qemu ($QEMU, else the one of
#   tools/pr-qemu.sh); without it, or without the toolchain, this is skipped and said so;
# - with the simple version and without the detours (a state that is saved and loaded again changes nothing).
# LIVES: 12 if not given, STEPS in each: 60, SEED of the first: 1.  Without a GAME every second life has five programs
# that life.c makes up, and the others the games in build/roms/nes and four made up ones; if there are none, all have
# the made up ones.
# PART=host or qemu: only these.  JOBS=N: so many lives at a time.  NEWCORE=DIR: another folder than cores/frog2000-nes
# (life_mutants.sh).  STOP=255: no further lives behind one that is wrong.  OUT=DIR: where it is built.  SHORT=1: 4 lives
# with 40 steps, as test/run.sh wants it.  One to three minutes.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-nes}/life; mkdir -p "$T"		# common.sh has its own OUT
LIVES=12 STEPS=60; [ -z "${SHORT:-}" ] || LIVES=4 STEPS=40
LIVES=${1:-$LIVES} STEPS=${2:-$STEPS} SEED=${3:-1} PART=${PART:-host qemu}
[ $# -lt 4 ] && set -- || shift 3
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -f "$LRINC/libretro.h" ] || { echo "a life of the core: skipped, no libretro.h (build.sh gets it)"; exit 0; }
CC=${CC:-gcc}
both="libretro machine cart boards cartsound colours"
host() { # OUT WORDS PARTS...: for this computer
	o=$1 w=$2 s=""; shift 2
	for f in $both "$@"; do s="$s $SRC/$f.c"; done
	# shellcheck disable=SC2086
	$CC -std=gnu11 -g -Wall -Wextra -Werror $w -I"$SRC" -I"$LRINC" -o "$o" "$SRC/test/life.c" $s -lm
}
host "$T/simple" -O2 ppu apu
case $PART in *host*)
	host "$T/fast" "-O1 -fsanitize=address,undefined -fno-sanitize-recover=all -DFAST_PICTURE -DFAST_SOUND" \
		lines painter sound_fast ;;
esac
rm -f "$T/asm"
case $PART in *qemu*)
	if [ ! -x "$QEMU" ] || [ ! -x "${X}gcc" ]; then
		echo "the parts in assembly: skipped, no qemu ($QEMU) or no toolchain"
	else
		FROG2000="$FROG2000" FROG2000_OUT="$T/out" VARIANT=life NOBENCH=1 CPU="${CPU:-asm}" PICTURE="${PICTURE:-fast}" SOUND="${SOUND:-fast}" \
			sh "$SRC/build.sh" > "$T/build.log" 2>&1 || { tail -n 20 "$T/build.log"; exit 1; }
		order=""; [ ! -f "$T/out/cores/nes-life.order" ] || order="-Wl,--section-ordering-file=$T/out/cores/nes-life.order"
		# shellcheck disable=SC2046,SC2086
		"${X}gcc" $(core_flags O2) -std=gnu11 -Wall -Wextra -Werror -I"$SRC" -I"$LRINC" -static -no-pie \
			-Wl,-Ttext-segment=0x81000000,--gc-sections $order -o "$T/asm" "$SRC/test/life.c" \
			"$T/out/cores/nes-life.a" -lm 2>&1 | { grep -v abicalls || true; }
	fi ;;
esac

cat > "$T/one.sh" <<'E'
# one life: SEED STEPS GAMES...
s=$1 l=$T/$1 bad=0
live() { # NAME PROGRAM...: says whether it ended well
	n=$1; shift
	timeout 900 nice "$@" > "$l.$n" 2> "$l.$n.err" && return
	echo "WRONG: life $s, $n: $(grep -m 1 'WRONG' "$l.$n" || tail -n 1 "$l.$n")" \
		"$(grep -m 1 'ERROR\|error\|ignal' "$l.$n.err")"
	bad=1
}
same() { # NAME FILE: beside the simple one
	cmp -s "$2" "$l.$1" && return
	echo "WRONG: life $s, $1 is another one than simple:"
	diff "$2" "$l.$1" | head -n 4
	bad=1
}
live simple "$T/simple" "$@"
NODETOUR=1 live straight "$T/simple" "$@"
grep -v '^~' "$l.simple" > "$l.without"
same straight "$l.without"
if [ -x "$T/fast" ]; then live fast "$T/fast" "$@"; same fast "$l.simple"; fi
if [ -x "$T/asm" ]; then live asm setarch -R "$QEMU" -cpu 24Kc "$T/asm" "$@"; same asm "$l.simple"; fi
[ $bad != 0 ] ||
	echo "ok   life $s: $(grep -c ' sound ' "$l.simple") pictures, $(grep -c '^~.*detour' "$l.simple") detours"
[ $bad = 0 ] || exit "${STOP:-1}"
rm -f "$l".*
E
case $PART in *host*) ;; *) rm -f "$T/fast" ;; esac
export T QEMU STOP="${STOP:-1}"
free=""
if [ $# = 0 ]; then
	for g in "$FROG2000"/build/roms/nes/*; do
		case $g in *' '*) ;; *.nes) [ ! -f "$g" ] || free="$free $g" ;; esac
	done
	[ "$free" ] || echo "no games in build/roms: only programs that are made up"
fi
for i in $(seq "$SEED" $((SEED + LIVES - 1))); do
	if [ "$free" ] && [ $((i % 2)) = 0 ]; then
		echo "$i $STEPS$free made:$((5 * i)) made:$((5 * i + 1)) made:$((5 * i + 3)) made:$((5 * i + 4))"
	else echo "$i $STEPS${*:+ $*}"; fi		# a space at the end would join two lines
done | xargs -P "${JOBS:-$(nproc)}" -L 1 sh "$T/one.sh" || { echo "SOMETHING IS WRONG"; exit 1; }
echo "$LIVES lives: all the same"
