#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/train.sh PLACES SCENE...: looks for places of the core's pieces in memory where they push each other out of
# the caches least, for these scenes, and writes them to PLACES (layout/places.txt is what build.sh takes).  If PLACES
# is there, it goes on from it.  To train again after a change of the code, a quarter of an hour with four processors:
#
#   SECONDS_=600 sh layout/train.sh layout/places.txt DIR/*.st
#
# SCENE: a state NAME.st (the bytes of an S record of tools/pr-run.c), with the path of the game in the file NAME.game
# and, if it is there, the buttons in NAME.pad (--script of pr-run.c).  NAME.KIND.st can take the same two files.
# Nothing of the scenes gets into PLACES, which has only names of pieces and numbers.  A piece that none of them needs
# gets no place any more: so always give it all scenes.  Among them have to be pictures that a game changes line after
# line, as titles do: there the painter goes through its code 200 times in one picture, and with places that know
# nothing of it one took 27 ms instead of 8.  This looks for them:
#
#   WORST=DIR sh layout/train.sh layout/places.txt SCENE...
#
# It trains nothing but plays each scene for PICTURES=N (1500) pictures and puts up to three states into DIR, from
# shortly before the pictures in which the core misses most in the instruction cache, if that is more than MISSES=N
# times (8000).  Here SCENE can also be NAME.boot, the buttons from power on, beside NAME.game.
#
# SECONDS_=N: how long it looks for the code (120), and a quarter of that for the data.  OUTSIDE=N: every Nth scene is
# not trained, only counted at the end, to see what the places are worth for games that they were not made for.
# PICTURES=N: so many of each scene (4), each the 7th after the one before.  PART=N: it looks at every Nth piece of what
# the scenes did (8).  HEAT=N: see place.c of cores/frog2000-snes/layout (2).  JOBS=N: processors (all).  Needs the
# toolchain, qemu with plugins (tools/pr-qemu.sh), python3 with numpy, and up to 20 MiB on the disk for each scene.
set -eu
{	# read as a whole, so that the file can change while it runs
HERE=$(cd "$(dirname "$0")/.." && pwd)
[ $# -ge 2 ] || { sed -n '4,/^set/s/^# *//p' "$0"; exit 2; }
PLACES=$1; shift
. "$HERE/../common.sh"
Q=${QEMU_PREFIX:-$FROG2000/build/in/qemu-pr/inst}
T=$(mktemp -d "$TREES/genesis-new-train.XXXXXX"); trap 'rm -rf "$T" "$OUT"/cores/genesis-new-train.*' EXIT
P=${JOBS:-$(nproc)}
touch "$PLACES"; grep -v '^#' "$PLACES" > "$T/begin" || true
NAME=genesis-new-train PLACES=$T/begin CPU=asm Z80=asm PICTURE=fast SOUND=fast \
	sh "$HERE/build.sh" > "$T/log" 2>&1 || { cat "$T/log"; exit 1; }
A=$OUT/cores/genesis-new-train
build_lrc
for f in tools/pr-run.c lib/src/frog_coreopts.c; do
	# shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -w '-DPR_CORE="genesis-new"' -I"$LRINC" -I"$FROG2000/lib/include" \
		-c "$FROG2000/$f" -o "$T/$(basename "$f" .c).o"
done
"${X}gcc" -static -no-pie -Wl,--gc-sections,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime \
	-Wl,--section-ordering-file="$A.order" -Wl,-Map="$T/map" -o "$T/core" \
	"$T/pr-run.o" "$T/frog_coreopts.o" "$A.a" "$OUT/cores/lrc.a" -lm
"${X}nm" -n -S "$T/core" > "$T/nm"
"${X}readelf" -SW "$A.a" > "$T/elf"
FRAME=$(awk '$NF == "pr_frame" { print $1 }' "$T/nm")
if [ -n "${WORST:-}" ]; then
	# shellcheck disable=SC2046
	gcc -O2 -shared -fPIC -w -I"$Q/include" $(pkg-config --cflags glib-2.0) -o "$T/cost.so" "$FROG2000/tools/pr-cost.c"
	mkdir -p "$WORST"
	printf '%s\0' "$@" | xargs -0 -n 1 -P "$P" \
		python3 "$HERE/layout/worst.py" "$Q/bin/qemu-mipsel" "$T/cost.so" "$T/core" "$FRAME" "$WORST"
	exit
fi
python3 "$HERE/layout/shared.py" place.c > "$T/place.c"
gcc -O2 -pthread -o "$T/place" "$T/place.c" -lm
# shellcheck disable=SC2046
gcc -O2 -shared -fPIC -w -I"$Q/include" $(pkg-config --cflags glib-2.0) -o "$T/trace.so" "$HERE/layout/trace.c"
PICTURES=${PICTURES:-4}
export T Q FRAME PICTURES
cat > "$T/one.sh" << 'S'
name=${2%.st}
[ -f "$name.game" ] || name=${name%.*}
[ ! -f "$name.pad" ] || pad=--script=$name.pad
nice setarch -R "$Q/bin/qemu-mipsel" -cpu 24Kc \
	-plugin "$T/trace.so,frame=$FRAME,pictures=$PICTURES,code=$T/$1.code,data=$T/$1.data" \
	"$T/core" "$(cat "$name.game")" --quiet --frames=$((PICTURES * 7 - 1)) --load="$2" ${pad:+"$pad"} > /dev/null ||
	echo "$2: does not run"
S
n=0
for s; do
	n=$((n + 1)) kind=train
	[ -z "${OUTSIDE:-}" ] || [ $((n % OUTSIDE)) != 0 ] || kind=outside
	printf '%s\0%s\0' "$kind-$n" "$s"
done | xargs -0 -n 2 -P "$P" sh "$T/one.sh"
python3 -B "$HERE/layout/pack.py" pack "$T/map" "$T/nm" "$T/elf" "$T/begin" "$T" > "$T/log"
# KIND SECONDS PART TRACES: what place.c finds for the code (lines) or for the data
look() {
	echo "$1:"
	BEGIN=$T/begin.names PART=$3 HEAT=${HEAT:-2} THREADS=$P \
		"$T/place" "$T/$1.sections" "$2" 1 "$T/found.$1" "$T"/train-*."$4"
	echo "with all of what they did:"
	BEGIN=$T/found.$1 "$T/place" "$T/$1.sections" 0 1 /dev/null "$T"/train-*."$4"
	[ -n "${OUTSIDE:-}" ] || return 0
	echo "scenes that were not trained, before and after:"
	for b in begin.names found.$1; do
		BEGIN=$T/$b "$T/place" "$T/$1.sections" 0 1 /dev/null "$T"/outside-*."$4"
	done
}
look code "${SECONDS_:-120}" "${PART:-8}" lines
look data $((${SECONDS_:-120} / 4)) "${PART:-8}" data
{ grep '^#' "$PLACES" || true
python3 -B "$HERE/layout/pack.py" names "$T" "$T/found.code" "$T/found.data"; } > "$T/places"
cp "$T/places" "$PLACES"
exit; }
