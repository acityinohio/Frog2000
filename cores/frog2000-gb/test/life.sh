#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/life.sh [LIVES [STEPS [SEED [GAME[=STATE]...]]]]: the whole core through the interface that the player uses, in
# long random lives: games one after the other, states saved and loaded, the button, battery memory and clock, hidden
# pictures, refusals (life.c says how).  Each life is lived four times and has to be the same each time:
# - with the simple version, and with the fast parts as far as they are in C and the compiler's checks for memory and
#   undefined behaviour, on this computer;
# - with all fast parts as build.sh makes them, in qemu ($QEMU, else the one of tools/pr-qemu.sh), where the addresses
#   have their topmost bit as on the console; without it, or without the toolchain, this is skipped and said so;
# - with the simple version and without the detours (a state that is saved and loaded again changes nothing).
# LIVES: 12 if not given, STEPS in each: 100, SEED of the first: 1.  Each life has games that life_games.py makes up, and
# each second one also the free games in build/roms/gb and gbc, if they are there; or the GAMEs that are given, six at
# a time.
# PART=host or qemu: only these.  JOBS=N: so many lives at a time.  NEWCORE=DIR: another folder than cores/frog2000-gb
# (life_mutants.sh).  STOP=255: no further lives behind one that is wrong.  OUT=DIR: where it is built, and where what was
# said of a life that is wrong stays.  One to two minutes.  For hours: test/life.sh 3000 200 1000
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); SRC=${NEWCORE:-$HERE}
T=${OUT:-$HERE/../../build/frog2000-gb}/life; mkdir -p "$T"		# common.sh has its own OUT
T=$(cd "$T" && pwd)
LIVES=${1:-12} STEPS=${2:-100} SEED=${3:-1} PART=${PART:-host qemu}
[ $# -lt 4 ] && set -- || shift 3
. "$HERE/../common.sh"
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -f "$LRINC/libretro.h" ] || { echo "a life of the core: skipped, no libretro.h (build.sh gets it)"; exit 0; }
WRAP=-Wl,--wrap=malloc,--wrap=calloc,--wrap=free,--wrap=cart_write
W="-std=gnu11 -g -Wall -Wextra ${NOWARN--Werror}"
# ---- the free games, or those that are given
: > "$T/files"
[ $# = 0 ] || { printf '%s\n' "$@" > "$T/files"; EACH=1; }
if [ $# = 0 ]; then
	for g in "$FROG2000"/build/roms/gb/*.gb "$FROG2000"/build/roms/gbc/*.gb*; do
		[ ! -f "$g" ] || echo "$g" >> "$T/files"
	done
	[ -s "$T/files" ] || echo "no games in build/roms: only programs that are made up"
fi
# ---- the three programs
host() { # OUT FLAGS PARTS...: for this computer
	o=$1 w=$2 s=""; shift 2
	for f in libretro cart lcd_rgb "$@"; do s="$s $SRC/$f.c"; done
	# shellcheck disable=SC2086
	${CC:-gcc} $W $w $WRAP -I"$SRC" -I"$LRINC" -o "$o" "$SRC/test/life.c" $s -lm
}
rm -f "$T/fast" "$T/asm"
host "$T/simple" -O2 machine lcd sound
case $PART in *host*)
	# (shift-base: gcc says what becomes of a negative number that is shifted to the left)
	host "$T/fast" "-O1 -fsanitize=address,undefined -fno-sanitize=shift-base -fno-sanitize-recover=all" \
		machine_fast cpu_run lcd_fast painter sound_fast ;;
esac
case $PART in *qemu*)
	if [ ! -x "$QEMU" ] || [ ! -x "${X}gcc" ]; then
		echo "the parts in assembly: skipped, no qemu ($QEMU) or no toolchain"
	else
		FROG2000="$FROG2000" FROG2000_OUT="$T/out" NAME=life sh "$SRC/build.sh" > "$T/build.log" 2>&1 ||
			{ tail -n 20 "$T/build.log"; exit 1; }
		ORDER=; [ ! -f "$T/out/cores/life.order" ] || ORDER=-Wl,--section-ordering-file=$T/out/cores/life.order
		# shellcheck disable=SC2046,SC2086
		"${X}gcc" $(core_flags O2) $W -I"$SRC" -I"$LRINC" -static -no-pie -Wl,-Ttext-segment=0x81000000 \
			-Wl,--gc-sections $WRAP $ORDER -o "$T/asm" "$SRC/test/life.c" "$T/out/cores/life.a" -lm
	fi ;;
esac

cat > "$T/one.sh" <<'E'
# one life: its SEED
s=$1 l=$T/$1 bad=0 k=0
mkdir -p "$l.games"; cd "$l.games" || exit 1
set --
if [ -s "$T/files" ] && { [ "$EACH" ] || [ $((s % 2)) = 0 ]; }; then
	n=$(wc -l < "$T/files") made="$((5 * s)) $((5 * s + 1)) $((5 * s))t"
	while IFS= read -r f; do
		[ $(((k + n - s * 5 % n) % n)) -ge 6 ] || set -- "$@" "$f"
		k=$((k + 1))
	done < "$T/files"
else made="$((5 * s)) $((5 * s + 1)) $((5 * s + 2)) $((5 * s + 3)) $((5 * s + 4)) $((5 * s))t"; fi
# shellcheck disable=SC2086
python3 "$SRC/test/life_games.py" . $made || exit 1
for f in $made; do set -- "$@" "$f.gb"; done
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
live simple "$T/simple" "$s" "$STEPS" "$@"
NODETOUR=1 live straight "$T/simple" "$s" "$STEPS" "$@"
grep -v '^~' "$l.simple" > "$l.without"
same straight "$l.without"
if [ -x "$T/fast" ]; then live fast "$T/fast" "$s" "$STEPS" "$@"; same fast "$l.simple"; fi
if [ -x "$T/asm" ]; then live asm setarch -R "$QEMU" -cpu 24Kc "$T/asm" "$s" "$STEPS" "$@"; same asm "$l.simple"; fi
if [ $bad != 0 ]; then
	{ echo "cd $l.games"; printf '%s ' "$T/simple" "$s" "$STEPS"; printf "'%s' " "$@"; echo; } > "$l.again"
	exit "$STOP"
fi
echo "ok   life $s: $(grep -c ' sound ' "$l.simple") pictures, $(grep -c '^~.*detour' "$l.simple") detours"
rm -rf "$l".*
E
export T SRC QEMU STEPS STOP="${STOP:-1}" EACH="${EACH:-}"
seq "$SEED" $((SEED + LIVES - 1)) | xargs -P "${JOBS:-$(nproc)}" -n 1 sh "$T/one.sh" ||
	{ echo "SOMETHING IS WRONG (again: the files $T/*.again)"; exit 1; }
echo "$LIVES lives: all the same"
