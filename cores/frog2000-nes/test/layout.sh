#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/layout.sh [GAME...]: the order in memory (layout/).  Builds the core with its order.  Each function must still do
# what the compiler wrote (test/same_code.py), and so must the strange ones of test/layout_odd.c, which also runs with
# what the scripts made of it and without.  Then it links tools/pr-run.c with the core in two ways, at a fixed address
# and, as on the console, so that it can lie anywhere, and the player for the console and for qemu.  In all four each
# piece must lie where the order wants it (layout/placed.py).  GAME (without one: what is in build/roms/nes) must
# give the same pictures, sound, memory and state as with the simple version, PICTURES=N of each (300).  Last it plants
# mistakes: each must be found.  Needs the toolchain, for what runs qemu ($QEMU, else the one of tools/pr-qemu.sh), and
# for the player what player/build.sh of $FROG2000 needs.  Three minutes.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
. "$HERE/../common.sh"
HIGH="-static -no-pie -Wl,-Ttext-segment=0x81000000"	# as on the console, where each address has its topmost bit
FAST="CPU=asm PICTURE=fast SOUND=fast" bad=0
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
build_lrc; L=$OUT/cores/lrc.a
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
crt() { "${X}gcc" -print-file-name="$1"; }
link() { # OUT ARCHIVE fixed|anywhere [ORDER]
	o=${4:+-Wl,--section-ordering-file=$4} w="-Wl,--gc-sections,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
	case $3 in
	# shellcheck disable=SC2086
	fixed) "${X}gcc" $HIGH $w $o -o "$1" "$T"/run/*.o "$2" "$L" -lm ;;
	# qemu does not tell such a program where it lies: so it gets an address at which it then lies
	# shellcheck disable=SC2086
	*) "${X}gcc" -nostartfiles -static -Wl,-pie,--no-dynamic-linker,-z,text,-Ttext-segment=0x82000000 $w $o -o "$1" \
		"$S/rcrt1.o" "$S/crti.o" "$(crt crtbeginS.o)" "$T"/run/*.o "$2" "$L" -lm "$(crt crtendS.o)" "$S/crtn.o" ;;
	esac
}
core() { # TREE NAME [VARIABLE=VALUE...]: builds a core, nes-NAME, beside the others of this test
	t=$1 n=$2; shift 2
	env FROG2000="$FROG2000" FROG2000_OUT="$T/out" VARIANT="$n" "$@" \
		sh "$t/cores/frog2000-nes/build.sh" > "$T/$n.log" 2>&1
}
placed() { python3 "$HERE/layout/placed.py" "$@"; }

mkdir "$T/run"
for f in tools/pr-run.c lib/src/frog_coreopts.c; do
	# shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -w '-DPR_CORE="nes"' -I"$LRINC" -I"$FROG2000/lib/include" \
		-c "$FROG2000/$f" -o "$T/run/$(basename "$f" .c).o"
done
TOP=$HERE/../..
# shellcheck disable=SC2086
mkdir "$T/kept"
KEEP="$T/kept" core "$TOP" fast $FAST || { cat "$T/fast.log"; exit 1; }
grep ' have a place' "$T/fast.log"
[ "$(grep -c ' have a place' "$T/fast.log")" = 2 ] || { echo "WRONG: the order of C or that of cpu_mips.py is not there"; bad=1; }
for f in "$T"/kept/*.1.s; do python3 "$HERE/test/same_code.py" "$f" "${f%.1.s}.2.s" || bad=1; done
[ -f "$T/kept/machine.o.1.s" ] || { echo "WRONG: nothing to compare"; bad=1; }
odd() { # LAYOUT OPTIMIZATION: layout_odd.c, as it is ($T/plain) and with the scripts in LAYOUT ($T/odd)
	# shellcheck disable=SC2046
	"${X}gcc" $HIGH $(core_flags O2) "-$2" -w "$HERE/test/layout_odd.c" -o "$T/plain"
	# shellcheck disable=SC2046
	X="$X" KEEP="$T/kept" sh "$1/cc.sh" "$T/odd.o" "$HERE/test/layout_odd.c" $(core_flags O2) "-$2" -w 2> "$T/odd.log" &&
		"${X}gcc" $HIGH "$T/odd.o" -o "$T/odd" 2>> "$T/odd.log" &&
		python3 "$HERE/test/same_code.py" "$T/kept/odd.o.1.s" "$T/kept/odd.o.2.s"
}
for o in O2 O1 Os O3; do
	odd "$HERE/layout" $o || { cat "$T/odd.log"; echo "WRONG: layout_odd.c, $o"; bad=1; }
	[ -x "$QEMU" ] || continue
	a=$("$QEMU" -cpu 24Kc "$T/plain") b=$("$QEMU" -cpu 24Kc "$T/odd") || true
	if [ -n "$a" ] && [ "$a" = "$b" ]; then echo "ok   layout_odd.c, $o: $a"
	else echo "WRONG: layout_odd.c, $o: $a without the scripts, with them $b"; bad=1; fi
done
A=$T/out/cores/nes-fast
link "$T/fixed" "$A.a" fixed "$A.order"
link "$T/anywhere" "$A.a" anywhere "$A.order"
placed "$A.a" "$X" "$T/fixed" "$T/anywhere" || bad=1
player() { # ORDER: the player with the core of this test, as $T/player/...
	env ORDER_FILE="$1" PLAYER_OUT="$T/player" FROG2000_OUT="$OUT" \
		sh "$FROG2000/player/build.sh" quicknes "$A.a" > "$T/player.log" 2>&1
}
PLAYER=
if player "$A.order"; then
	PLAYER=1
	placed "$A.a" "$X" "$T/player/frog2000-quicknes.debug" "$T/player/qemu/frog2000-quicknes" || bad=1
else echo "player: skipped, it does not build here: $(tail -n 1 "$T/player.log")"; fi

if [ -x "$QEMU" ]; then
	core "$TOP" simple || { cat "$T/simple.log"; exit 1; }
	[ ! -f "$T/out/cores/nes-simple.order" ] || { echo "WRONG: the simple version has an order"; bad=1; }
	link "$T/simple" "$T/out/cores/nes-simple.a" fixed
	[ $# != 0 ] || set -- "$FROG2000"/build/roms/nes/*
	N=${PICTURES:-300}
	for g; do
		[ -f "$g" ] || { echo "no game: nothing compared"; continue; }
		for p in simple fixed anywhere; do
			nice "$QEMU" -cpu 24Kc "$T/$p" "$g" --frames="$N" --save=$((N - 1)) 2> /dev/null > "$T/$p.out" ||
				: > "$T/$p.out"
		done
		for p in fixed anywhere; do
			if [ -s "$T/simple.out" ] && cmp "$T/simple.out" "$T/$p.out"; then
				echo "ok   $(basename "$g"), $p: $N pictures as with the simple version"
			else echo "WRONG $(basename "$g"), $p"; bad=1; fi
		done
	done
else echo "games: skipped, no qemu ($QEMU)"; fi

# mistakes: FILE of cores, sed's command, what has to be said
plant() {
	rm -rf "$T/tree"; mkdir -p "$T/tree/cores"
	cp -r "$HERE/../common.sh" "$HERE/../frog2000-snes" "$HERE" "$T/tree/cores/"
	sed -i "$2" "$T/tree/cores/$1"
	if cmp -s "$T/tree/cores/$1" "$HERE/../$1"; then echo "WRONG: nothing planted in $1: $2"; bad=1; return; fi
	# shellcheck disable=SC2086
	if core "$T/tree" planted $FAST; then
		link "$T/planted" "$T/out/cores/nes-planted.a" fixed "$T/out/cores/nes-planted.order" 2>> "$T/planted.log" &&
		placed "$T/out/cores/nes-planted.a" "$X" "$T/planted" >> "$T/planted.log" 2>&1 || true
	fi
	if grep "$3" "$T/planted.log" > "$T/said"; then echo "ok   found: $(head -n 1 "$T/said" | cut -c 1-100)"
	else echo "WRONG: not found: $1, $2"; tail -n 3 "$T/planted.log"; bad=1; fi
}
# a piece ends at a jump that is not always taken, so the program runs on into whatever lies there
plant frog2000-snes/layout/cut.py 's/jump = word\[0\] in ("b", /&"beq", "bne", /' 'order.py: runs on into'
# the functions in C count on $28: here the painter's assembly has something else in it at its end
plant frog2000-nes/painter_mips.S '/^\tjr\t\$31/s/^/\tmove\t$28, $0\n/' 'order.py: painter_mips_S.o changes \$28'
# the table of the processor begins anywhere
plant frog2000-nes/cpu_mips.py 's/% (8 + SLOT)\]/% 4]/' 'FAIL .* not all of'
# what near.py does not know of without the changes in shared.py, and mistakes in the scripts themselves: FILE of cores,
# sed's command, and the function of layout_odd.c in which test/same_code.py has to find something; without it: one of the
# core's
spoil() {
	rm -rf "$T/tree"; mkdir -p "$T/tree"
	cp -r "$HERE/../frog2000-snes" "$HERE" "$T/tree/"
	sed -i "$2" "$T/tree/$1"
	if cmp -s "$T/tree/$1" "$HERE/../$1"; then echo "WRONG: nothing planted in $1: $2"; bad=1; return; fi
	s=$T/tree/frog2000-nes/layout/shared.py
	if [ $# = 3 ]; then files=$T/kept/odd.o.1.s; else files=$(ls "$T"/kept/*.1.s | grep -v /odd); fi
	for f in $files; do
		python3 "$s" near.py < "$f" 2> /dev/null > "$T/3.s" && python3 "$s" cut.py < "$T/3.s" > "$T/spoiled.s" || continue
		python3 "$HERE/test/same_code.py" "$f" "$T/spoiled.s" > "$T/said" 2>&1 || true
		if grep -F "${3:+$3: }" "$T/said" | grep '^DIFFERENT' > "$T/line"; then
			echo "ok   found: $(basename "$f" .o.1.s): $(head -n 1 "$T/line" | cut -c 1-100)"
			return
		fi
	done
	echo "WRONG: not found: $1, $2"; tail -n 3 "$T/said"; bad=1
}
S1=frog2000-nes/layout/shared.py S2=frog2000-snes/layout/near.py S3=frog2000-snes/layout/cut.py
spoil $S1 '/if f.odd or/s/weak/none/' asks_weak
spoil $S1 's/< 99 and not any(/< 99 or any(/' gives_on
spoil $S1 's/len({str(x.args) for x in mine}) == 1 and //' carries
spoil $S1 's/(\[\\\\w\.\]+)/(\\\\w+)/' part.constprop.0
spoil $S1 's/if not self.places:/if False:/' goes
spoil $S2 's/ or p.writes() & j.reads():/:/'
spoil $S2 's/return KEPT | gives/return KEPT/'
spoil $S2 's/return KEPT | self.takes/return KEPT/'
spoil $S2 's/is_ = ("at", was\[1\], was\[2\] + .*/is_ = was/'
spoil $S3 's/ elif s in halves:/ elif 0:/'
# a program that was linked without the order, and one whose last piece of data lies a line further on
if link "$T/without" "$A.a" fixed 2> "$T/said" && placed "$A.a" "$X" "$T/without" > "$T/said" 2>&1; then
	echo "WRONG: a program without the order is as good"; bad=1
else echo "ok   found: $(grep -m 1 'FAIL\|truncated' "$T/said" | sed 's/.*relocation/relocation/' | cut -c 1-100)"; fi
awk 'NR == FNR { if (/frog_order_bss \+/) n = NR; next } FNR == n { sub(";", " + 16;") } { print }' \
	"$A.order" "$A.order" > "$T/other.order"
link "$T/other" "$A.a" fixed "$T/other.order"
if placed "$A.a" "$X" "$T/other" > "$T/said" 2>&1; then echo "WRONG: placed.py found nothing"; bad=1
else echo "ok   found: $(cut -c 1-100 "$T/said")"; fi
# the same in the player
if [ "$PLAYER" ]; then
	player "$T/other.order"
	for p in frog2000-quicknes.debug qemu/frog2000-quicknes; do
		if placed "$A.a" "$X" "$T/player/$p" > "$T/said" 2>&1; then echo "WRONG: placed.py found nothing in $p"; bad=1
		else echo "ok   found: $(sed "s,$T/,," "$T/said" | cut -c 1-100)"; fi
	done
fi
# the order of another archive: one piece has another name there
cp "$A.a" "$T/third.a"; sed '/cpu_wait/{s/cpu_wait/cpu_waits/;:a;n;ba}' "$A.order" > "$T/third.order"
if placed "$T/third.a" "$X" "$T/fixed" > "$T/said" 2>&1; then echo "WRONG: another order is as good"; bad=1
else echo "ok   found: $(sed "s,$T/,," "$T/said" | cut -c 1-100)"; fi
exit $bad
