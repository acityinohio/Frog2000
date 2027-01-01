#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/layout.sh [GAME...]: the order in memory (layout/).  Builds the core with its order and links tools/pr-run.c with
# it in two ways, at a fixed address and, as on the console, so that it can lie anywhere.  In both each piece must lie
# where the order wants it (layout/placed.py), and GAME (without one: what is in build/roms/genesis) must give the same
# pictures, sound, memory and state as with the simple version, PICTURES=N of each (300).  Then it plants mistakes: each
# must be found.  Needs the toolchain and, for the games, qemu ($QEMU, else the one of tools/pr-qemu.sh).  A minute.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
. "$HERE/../common.sh"
FAST="CPU=asm Z80=asm PICTURE=fast SOUND=fast" bad=0
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
build_lrc; L=$OUT/cores/lrc.a
S=$TC/mipsel-unknown-linux-uclibc/sysroot/usr/lib
crt() { "${X}gcc" -print-file-name="$1"; }
link() { # OUT ARCHIVE fixed|anywhere [ORDER]
	o=${4:+-Wl,--section-ordering-file=$4} w="-Wl,--gc-sections,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
	case $3 in
	# shellcheck disable=SC2086
	fixed) "${X}gcc" -static -no-pie $w $o -o "$1" "$T"/run/*.o "$2" "$L" -lm ;;
	# qemu does not tell such a program where it lies: so it gets an address at which it then lies
	# shellcheck disable=SC2086
	*) "${X}gcc" -nostartfiles -static -Wl,-pie,--no-dynamic-linker,-z,text,-Ttext-segment=0x10000000 $w $o -o "$1" \
		"$S/rcrt1.o" "$S/crti.o" "$(crt crtbeginS.o)" "$T"/run/*.o "$2" "$L" -lm "$(crt crtendS.o)" "$S/crtn.o" ;;
	esac
}
core() { # TREE NAME [VARIABLE=VALUE...]: builds a core beside the others of this test
	t=$1 n=$2; shift 2
	env FROG2000="$FROG2000" FROG2000_OUT="$T/out" NAME="$n" "$@" \
		sh "$t/cores/genesis-new/build.sh" > "$T/$n.log" 2>&1
}
placed() { python3 "$HERE/layout/placed.py" "$@"; }

mkdir "$T/run"
for f in tools/pr-run.c lib/src/frog_coreopts.c; do
	# shellcheck disable=SC2046
	"${X}gcc" $(core_flags O2) -w '-DPR_CORE="genesis-new"' -I"$LRINC" -I"$FROG2000/lib/include" \
		-c "$FROG2000/$f" -o "$T/run/$(basename "$f" .c).o"
done
TOP=$HERE/../..
# shellcheck disable=SC2086
core "$TOP" fast $FAST || { cat "$T/fast.log"; exit 1; }
grep ' have a place' "$T/fast.log"
A=$T/out/cores/fast
link "$T/fixed" "$A.a" fixed "$A.order"
link "$T/anywhere" "$A.a" anywhere "$A.order"
placed "$A.a" "$X" "$T/fixed" "$T/anywhere" || bad=1

if [ -x "$QEMU" ]; then
	core "$TOP" simple || { cat "$T/simple.log"; exit 1; }
	[ ! -f "$T/out/cores/simple.order" ] || { echo "WRONG: the simple version has an order"; bad=1; }
	link "$T/simple" "$T/out/cores/simple.a" fixed
	[ $# != 0 ] || set -- "$FROG2000"/build/roms/genesis/*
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
		link "$T/planted" "$T/out/cores/planted.a" fixed "$T/out/cores/planted.order" 2>> "$T/planted.log" &&
		placed "$T/out/cores/planted.a" "$X" "$T/planted" >> "$T/planted.log" 2>&1 || true
	fi
	if grep "$3" "$T/planted.log" > "$T/said"; then echo "ok   found: $(head -n 1 "$T/said" | cut -c 1-100)"
	else echo "WRONG: not found: $1, $2"; tail -n 3 "$T/planted.log"; bad=1; fi
}
# a piece ends at a jump that is not always taken, so the program runs on into whatever lies there
plant frog2000-snes/layout/cut.py 's/jump = word\[0\] in ("b", /&"beq", "bne", /' 'order.py: runs on into'
plant genesis-new/layout/block.py 's/jump = 2 if jump == 1 else 1 if re.match(r"\\t(b|/&beq|/' 'block.py: .* runs on into'
# the functions in C count on $28: here the sound's assembly has something else in it at its end
plant genesis-new/sound_mips.S '/lw.*\$28, 40(\$29)/d' 'order.py: sound_mips_S.o changes \$28'
# the blocks of the processors begin anywhere
plant genesis-new/layout/block.py 's/p2align 13/p2align 6/' 'FAIL .* not all of'
# a program that was linked without the order, and one whose last piece of data lies a line further on
if link "$T/without" "$A.a" fixed 2> "$T/said" && placed "$A.a" "$X" "$T/without" > "$T/said" 2>&1; then
	echo "WRONG: a program without the order is as good"; bad=1
else echo "ok   found: $(grep -m 1 'FAIL\|truncated' "$T/said" | sed 's/.*relocation/relocation/' | cut -c 1-100)"; fi
awk 'NR == FNR { if (/frog_order_bss \+/) n = NR; next } FNR == n { sub(";", " + 16;") } { print }' \
	"$A.order" "$A.order" > "$T/other.order"
link "$T/other" "$A.a" fixed "$T/other.order"
if placed "$A.a" "$X" "$T/other" > "$T/said" 2>&1; then echo "WRONG: placed.py found nothing"; bad=1
else echo "ok   found: $(cut -c 1-100 "$T/said")"; fi
exit $bad
