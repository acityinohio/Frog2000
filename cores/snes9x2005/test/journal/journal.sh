#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/journal/journal.sh: the register journal (patch 0034) against another build, on the random raster programs of journal.py.
#   journal.sh cmp REF TEST [FROM TO]    picture and sound of 300 frames; then frames that are not drawn (4 patterns), a state
#                                        saved in between, loaded by the same build and by the other one; then the --over
#                                        program of the seed, whose pictures end in a DMA that runs on into the next one
#   journal.sh over REF TEST [FROM TO]   only the --over programs, as in cmp
#   journal.sh hdma REF TEST [FROM TO]   the random HDMA screens of hdmafx.py (each plain and --irq); TEST can be an FR_DIFF build
#   journal.sh diff NAME [FROM TO]       NAME: an FR_DIFF build (and FR_FUZZ=1): the fr: and jrn: lines must report nothing bad
#   journal.sh mut REF [NAME...]         every mutant of jrnmut.py (default; and those of ../fr/moremut.py --walk) against REF,
#                                        built from the present series
# REF, TEST, NAME: archives $OUT/cores/NAME.a.  Seeds FROM..TO (1..20), each plain and --full (hi-res, interlace).  ROMs,
# drivers and states go to $OUT/snes/journal and are not for the repository.  Exit 1 on any difference or missed mutant.
#   REF for over and hdma: the unpatched emulator (reference.patch says how), which shares no drawing code with TEST
#   VARIANT=nojrn DEFS="<FROG2000_DEFS> -DFR_NOJOURNAL" NOBENCH=1 ./build.sh       REF: the code before the journal
#   VARIANT=jdiff DEFS="<FROG2000_DEFS without FR_LAY*> -DFR_DIFF [-DFR_FUZZ=1]" NOBENCH=1 ./build.sh
# mut needs a present default build ($OUT/trees/snes9x2005); about half a minute a mutant.
# cmp, over: a core before round 10's retro_run repair (patch 0036) loses lines, in plain programs too (seeds 3, 7, 9, 10,
#   13 and 17 --full; --over: 1): no reference.  A nojrn build of the present series has the repair.
# cmp: patch 0038 (late lines) needs the journal, a nojrn build is without it.  Compare a nojrn build with a TEST built with
#   -DFROGOS_NO_TAIL; against the shipped core 3, 11 and 12 --full differ in lines 224 to 238 (mut builds so by itself).
# hdma 16 --irq and over 15 differ from the unpatched emulator when frames are not drawn (left-over rows; from 0010 to 0016, and from the line engine, 0016).
# cmp: --over --full programs of seeds above 40 can differ (68) or crash (51) in any two builds, see bound.py.
set -eu
HERE=$(cd "$(dirname "$0")/../.." && pwd)
. "$HERE/../common.sh"
QEMU=${QEMU:-$WORK/qemu-user/inst/bin/qemu-mipsel}
J=$HERE/test/journal; D=$OUT/snes/journal; mkdir -p "$D"
[ $# -ge 2 ] || { sed -n '4,28s/^# \{0,1\}//p' "$0"; exit 2; }
drv() { # NAME [SOURCE_TREE]: the driver of an archive
	src=$TREES/snes9x2005
	[ -f "$OUT/cores/$1.a" ] || { echo "no $OUT/cores/$1.a" >&2; exit 2; }
	"${X}gcc" -O2 -EL -march=mips32 -mabi=32 -msoft-float -G0 -mabicalls -fPIC -std=gnu11 -I"$src/libretro-common/include" -c "$J/jrndrv.c" -o "$D/drv-$1.o"
	"${X}g++" -O2 -EL -march=mips32 -mabi=32 -msoft-float -static -no-pie -Wl,--gc-sections -o "$D/drv-$1" "$D/drv-$1.o" "$OUT/cores/$1.a" "$OUT/cores/lrc.a" -lm 2>&1 | grep -v 'non-abicalls' || true
	rm -f "$D/drv-$1.o"; [ -x "$D/drv-$1" ]
}
U=$(printf '%s ' "$(sed -n 's/^FROG2000_DEFS=${FROG2000_DEFS-\(.*\)}$/\1/p' "$HERE/build.sh")" | sed 's/-DFR_LAY[A-Z0-9]*=[0-9]* //g')	# the shipped defines without the engine's pads
rom() { r=$D/j$1$2.sfc; [ -f "$r" ] || python3 -I "$J/journal.py" "$r" --seed "$1" $2; }
go() { d=$1; r=$2; shift 2; printf '%b' "$*" | timeout 600 "$QEMU" -cpu 24Kc "$D/drv-$d" "$r" 2>&1 || echo CRASH; }
plain() { a=$(go "$1" "$3" 'run 300\nhash\n'); [ "$a" = "$(go "$2" "$3" 'run 300\nhash\n')" ] && [ "${a#video}" != "$a" ]; }
clean() { # NAME ROM: an FR_DIFF build reports nothing bad
	o=$(go "$1" "$2" 'run 300\nhash\n')
	echo "$o" | grep -q '^jrn: replays' && ! echo "$o" | grep -q 'BAD\|MISMATCH\|CRASH\|uncaught' &&
		! echo "$o" | sed 's/tile-cache rule [0-9]*//' | grep -q 'bad [a-z]* *[1-9]'
}
undrawn() { # REF TEST ROM
	for q in 55555555 77777777 11111111 b6d3c5a9; do
		for d in "$1" "$2"; do go "$d" "$3" "run 5\nav $q\nrun 150\nhash\nsave $D/$d.st\nav ffffffff\nrun 20\nhash\nload $D/$d.st\nrun 60\nhash\n" > "$D/$d.a"; done
		go "$1" "$3" "load $D/$2.st\nrun 60\nhash\n" > "$D/$1.b"; go "$2" "$3" "load $D/$1.st\nrun 60\nhash\n" > "$D/$2.b"
		[ "$(grep -c video "$D/$1.a")" = 3 ] && cmp -s "$D/$1.a" "$D/$2.a" && cmp -s "$D/$1.b" "$D/$2.b" || return 1
	done
}
over() { # REF TEST SEED K: pictures that end in a DMA into the next one, frames that are not drawn, the whole buffer every frame
	r=$D/j$3$4-over.sfc; [ -f "$r" ] || python3 -I "$J/journal.py" "$r" --seed "$3" --over $4
	c='buf\n'; for q in 55555555 11111111 b6d3c5a9 77777777; do c="${c}av $q\nrun 100\nhash\n"; done
	go "$1" "$r" "$c" > "$D/$1.a"; go "$2" "$r" "$c" > "$D/$2.a"; [ "$(grep -c video "$D/$1.a")" = 4 ] && cmp -s "$D/$1.a" "$D/$2.a"
}
hdma() { # REF TEST SEED K: 200 frames, the last 40 not all drawn; hash every 5 (states: cmp; the unpatched emulator's are not complete)
	r=$D/h$3$4.sfc; [ -f "$r" ] || python3 -I "$J/hdmafx.py" "$r" --seed "$3" $4
	n='run 5\nhash\n'; e=$n$n$n$n$n$n$n$n; c="$e$e$e${e}av b6d3c5a9\n$e"
	go "$1" "$r" "$c" | grep 'video\|CRASH' > "$D/$1.a"; go "$2" "$r" "$c" > "$D/$2.o"; rm -f "$r"; grep 'video\|CRASH' "$D/$2.o" > "$D/$2.a"
	[ "$(grep -c video "$D/$1.a")" = 40 ] && cmp -s "$D/$1.a" "$D/$2.a" && ! grep -q 'BAD\|MISMATCH\|uncaught' "$D/$2.o" &&
		! sed 's/tile-cache rule [0-9]*//' "$D/$2.o" | grep -q 'bad [a-z]* *[1-9]'
}
mode=$1; shift
case $mode in
cmp)
	A=$1; B=$2; f=${3:-1}; t=${4:-20}; ok=0; bad=
	drv "$A"; drv "$B"
	for i in $(seq "$f" "$t"); do for k in "" --full; do
		rom "$i" "$k"
		if plain "$A" "$B" "$r" && undrawn "$A" "$B" "$r" && over "$A" "$B" "$i" "$k"; then ok=$((ok + 1)); else bad="$bad $i$k"; fi
	done; done
	echo "journal cmp $A $B: ok $ok, different:${bad:- none}"; [ -z "$bad" ] && [ $ok -gt 0 ] ;;
over|hdma)
	A=$1; B=$2; f=${3:-1}; t=${4:-20}; ok=0; bad=
	drv "$A"; drv "$B"; [ $mode = over ] && ks='- --full' || ks='- --irq'
	for i in $(seq "$f" "$t"); do for k in $ks; do
		[ "$k" = - ] && kk= || kk=$k
		if $mode "$A" "$B" "$i" "$kk"; then ok=$((ok + 1)); else bad="$bad $i$kk"; fi
	done; done
	echo "journal $mode $A $B: ok $ok, different:${bad:- none}"; [ -z "$bad" ] && [ $ok -gt 0 ] ;;
diff)
	A=$1; f=${2:-1}; t=${3:-20}; ok=0; bad=
	drv "$A"
	for i in $(seq "$f" "$t"); do for k in "" --full; do
		rom "$i" "$k"; if clean "$A" "$r"; then ok=$((ok + 1)); else bad="$bad $i$k"; fi
	done; done
	rom 1 --late; if clean "$A" "$r"; then ok=$((ok + 1)); else bad="$bad 1--late"; fi
	echo "journal diff $A: ok $ok, bad:${bad:- none}"; [ -z "$bad" ] && [ $ok -gt 1 ] ;;
mut)
	A=$1; shift; [ $# -gt 0 ] || set -- $(python3 -I "$J/jrnmut.py" --list) $(python3 -I "$HERE/test/fr/moremut.py" --walk)
	drv "$A"; missed=0; T=$D/mut; S=$TREES/snes9x2005/source
	[ -f "$S/fr_journal.c" ] || { echo "build the core first ($S)" >&2; exit 2; }
	mutant() { # [NAME]: the patch of a mutant (or of none), with the reads of S9xDoDMA bounded (bound.py)
		rm -rf "$T"; mkdir -p "$T/a/source" "$T/b/source"
		for x in fr_journal.c fr_engine.c fr_draw.h gfx.c ppu.c ppu.h dma.c memmap.c; do cp "$S/$x" "$T/a/source/"; cp "$S/$x" "$T/b/source/"; done
		[ $# = 0 ] || case " $(python3 -I "$J/jrnmut.py" --list | tr '\n' ' ') " in
			*" $1 "*) python3 -I "$J/jrnmut.py" "$T/b/source" "$1" ;;
			*) python3 -I "$HERE/test/fr/moremut.py" "$T/b/source" "$1" ;;
		esac
		python3 -I "$J/bound.py" "$T/b/source"; (cd "$T" && diff -ruN a/source b/source > m.patch) || true
	}
	mutant; VARIANT=jrnb ORDER= NOBENCH=1 DEFS="$U -DFROGOS_NO_TAIL" EXTRA_PATCHES="$T/m.patch" "$HERE/build.sh" > "$D/jrnb.log" 2>&1 || { echo "no build, see $D/jrnb.log" >&2; exit 2; }
	drv snes9x2005-jrnb
	for m in "$@"; do
		mutant "$m"
		VARIANT=jrnm ORDER= NOBENCH=1 DEFS="$U -DFROGOS_NO_TAIL" EXTRA_PATCHES="$T/m.patch" "$HERE/build.sh" > "$T/log" 2>&1 || { echo "$m: no build"; missed=$((missed + 1)); continue; }
		drv snes9x2005-jrnm; by=
		for i in $(seq 1 "${SEEDS:-40}"); do for k in "" --full; do
			rom "$i" "$k"; plain "$A" snes9x2005-jrnm "$r" || { by="$i$k"; break 2; }
		done; done
		[ -n "$by" ] || for i in 1 2 3 4; do for k in "" --full; do rom "$i" "$k"; undrawn "$A" snes9x2005-jrnm "$r" || { by="undrawn $i$k"; break 2; }; done; done
		[ -n "$by" ] || for i in $(seq 1 40); do for k in "" --full; do over snes9x2005-jrnb snes9x2005-jrnm "$i" "$k" || { by="overrun $i$k"; break 2; }; done; done
		if [ -z "$by" ]; then # the digest
			VARIANT=jrnm ORDER= NOBENCH=1 DEFS="$U -DFR_DIFF" EXTRA_PATCHES="$T/m.patch" "$HERE/build.sh" > "$T/log" 2>&1; drv snes9x2005-jrnm
			for i in 1 2 3; do for k in --late "" --full; do rom "$i" "$k"; clean snes9x2005-jrnm "$r" || { by="digest $i$k"; break 2; }; done; done
		fi
		echo "$m: ${by:-MISSED}"; [ -n "$by" ] || missed=$((missed + 1))
	done
	rm -rf "$T" "$TREES/snes9x2005-jrnm" "$TREES/snes9x2005-jrnb" "$OUT/cores/snes9x2005-jrnm".* "$OUT/cores/snes9x2005-jrnb".*
	[ $missed = 0 ] ;;
*) echo "journal.sh: unknown mode $mode" >&2; exit 2 ;;
esac
