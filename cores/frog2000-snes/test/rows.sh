#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/rows.sh [PROGRAM...]: our own test programs in our core and in snes9x2005, the one before it, N pictures each
# (FRAMES=N, 300 if not given): whether both show the same one after another, however fast they are.  rows.py says how it
# compares.
#
# Without a PROGRAM: all that every core must show (EVERY in rows.py).  docs/snes-lessons.md, "Our own test programs", says how
# to get the files.  Two scripts in cores/snes9x2005/ make them: whoever works on our core only runs those two and does not
# open them.
#
# Needs snes9x2005.a in build/out/cores ($FROG2000_OUT/cores), which only "sh cores/snes9x2005/build.sh" makes (run, never
# read), lrc.a there, qemu ($QEMU, else the one of tools/pr-qemu.sh) and the programs; without them it is skipped, and says so.
# NEWCORE=DIR: another folder than cores/frog2000-snes.
# MUTANTS=1 test/rows.sh [WORD]: changes in a copy of our core instead, those with WORD in their name: rows.py must find
# each mistake, and must not complain when the chip or the processor is only slower.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
R=${OUT:-$TOP/build/frog2000-snes}/rows; mkdir -p "$R"		# common.sh has its own OUT
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
CORES=$OUT/cores FREE=$TOP/build/ext/snes-free/gen MADE=$OUT/snes/genroms
[ -x "$QEMU" ] || { echo "our own programs: skipped, no qemu ($QEMU)"; exit 0; }
[ -f "$CORES/snes9x2005.a" ] && [ -f "$CORES/lrc.a" ] || { echo "our own programs: skipped, $CORES has no snes9x2005.a and lrc.a"; exit 0; }
[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/frog2000-snes/build.sh gets it"; exit 1; }
I="-I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
HARNESS="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c"
new() {		# FOLDER PROGRAM: brightness and mode 7 like snes9x2005 (-DGATE), as test/gate.sh does it
	c=""; for f in "$1"/chips/*.c; do [ ! -f "$f" ] || c="$c $f"; done
	# shellcheck disable=SC2086
	gcc -O2 -w -DGATE '-DPR_CORE="snes"' -I"$1" $I $W,--wrap=ppu_write -o "$2" $HARNESS "$HERE/test/rows.c" "$1/libretro.c" \
		"$1/machine.c" "$1/cart.c" "$1/ppu_ports.c" "$1/ppu.c" "$1/apu.c" "$1/dsp.c" $c -lm
}
rm -f "$R/new" "$R/old"
new "$SRC" "$R/new" &
(
	for f in $HARNESS; do "${X}gcc" -O2 -w '-DPR_CORE="snes9x2005"' $I -c "$f" -o "$R/$(basename "$f").o"; done
	# shellcheck disable=SC2086
	"${X}g++" -static -no-pie -Wl,--gc-sections $W -o "$R/old" "$R/pr-run.c.o" "$R/frog_coreopts.c.o" "$CORES/snes9x2005.a" "$CORES/lrc.a" -lm > "$R/link.log" 2>&1
) &
wait
[ -x "$R/new" ] && [ -x "$R/old" ] || { echo "does not build"; exit 1; }
OLD="setarch -R '$QEMU' -cpu 24Kc '$R/old'"		# rows.py takes it apart like a shell
if [ -n "${MUTANTS:-}" ]; then
	D=$(mktemp -d); trap 'rm -rf "$D"' EXIT; n=0; all=0; ONLY=${1:-}
	one() {		# RESULT NAME PROGRAM FILE SED-COMMAND
		mkdir -p "$D/$2"; cp "$SRC"/*.c "$SRC"/*.h "$D/$2"; [ ! -d "$SRC/chips" ] || cp -r "$SRC/chips" "$D/$2"
		sed -i "$5" "$D/$2/$4"
		if cmp -s "$SRC/$4" "$D/$2/$4"; then echo "$2: the change was not made"; return 1; fi
		new "$D/$2" "$D/$2/new" || { echo "$2: does not build"; return 1; }
		r=0; python3 "$HERE/test/rows.py" --frames 120 "'$D/$2/new'" "$OLD" "$3" > "$D/$2/log" 2>&1 || r=$?
		if [ $r = 0 ] && ! grep -q ": 0 of 1 wrong" "$D/$2/log"; then echo "$2: does not run"; return 1; fi
		if [ $r = 1 ] && ! grep -q WRONG "$D/$2/log"; then echo "$2: does not run"; return 1; fi
		case $1$r in
		found0) echo "$2: NOT FOUND"; return 1 ;;
		same1) echo "$2: is right, but $(grep -m 1 WRONG "$D/$2/log" | cut -c3-110)"; return 1 ;;
		found1) echo "$2: found ($(grep -m 1 WRONG "$D/$2/log" | cut -c9-110))" ;;
		same0)
			python3 "$HERE/test/rows.py" --frames 120 "'$R/new'" "$OLD" "$3" > "$D/$2/right" 2>&1 || true
			if cmp -s "$D/$2/log" "$D/$2/right"; then echo "$2: is not slower"; return 1; fi
			echo "$2: only slower, and that is no mistake" ;;
		*) echo "$2: does not run ($r)"; return 1 ;;
		esac
	}
	try() {
		case $2 in *"$ONLY"*) ;; *) return 0 ;; esac
		[ -f "$3" ] || { echo "$2: skipped, $3 is not there"; return 0; }
		{ one "$@" || touch "$D/bad"; } & all=$((all + 1)); n=$((n + 1)); if [ $n -ge "$(nproc)" ]; then wait; n=0; fi
	}
	STOP='s/^	sn.frame_done = 0;$/	static int k; if (++k > WHEN) return; sn.frame_done = 0;/'
	SLOW='s/sn.clock += 40;/sn.clock += 240;/; s/^			n += 40;/			n += 240;/'	# the refresh in each line
	try found rows-one-digit-of-a-product "$MADE/dsp1state.sfc" chips/dsp1.c 's/mul(m\[i\]\[2\], in\[2\]));/mul(m[i][2], in[2]) + !(in[2] \& 7));/'
	try found rows-one-digit-of-a-sine "$FREE/c-race1.sfc" chips/dsp1.c 's/\* 32768 + 1e-6);$/* 32768 + .5);/'
	try found rows-road-one-line-lower "$FREE/c-race2.sfc" ppu.c 's/no_fraction(m\[1\] \* y)/no_fraction(m[1] * (y + 1))/'
	try found rows-pictures-stop "$FREE/c-run1.sfc" machine.c "$(echo "$STOP" | sed 's/WHEN/60/')"
	try found rows-pictures-stop-late "$FREE/c-run2.sfc" machine.c "$(echo "$STOP" | sed 's/WHEN/96/')"
	try found rows-colours-stop-late "$MADE/dsp1state.sfc" machine.c "$(echo "$STOP" | sed 's/WHEN/96/')"
	try found rows-crash "$FREE/c-field1.sfc" machine.c "$(echo "$STOP" | sed 's/WHEN) return/60) __builtin_trap()/')"
	try found rows-not-taken "$MADE/sramexec.sfc" libretro.c 's/^	if (!g || !g->data/	if (g || !g->data/'
	try found rows-black "$FREE/c-cave1.sfc" ppu_ports.c 's/^	sn.reg\[r\] = v;$/	sn.reg[r] = r ? v : 0x80;/'
	try found rows-first-pictures "$FREE/c-cave2.sfc" libretro.c 's/^	video(screen,/	static int k; if (++k > 10 \&\& k < 16) memset(screen, 0x50 + k, sizeof(screen)); video(screen,/'
	try found rows-colours-exchanged "$MADE/dsp1state.sfc" ppu_ports.c 's/if (v \& 0x20 << i)/if (v \& 0x80 >> i)/'
	try found rows-one-colour-left-out "$MADE/sramexec.sfc" machine.c 's/^		ppu_write(port, v);$/		static int k; if (port != 0x32 || ++k != 99) ppu_write(port, v);/'
	try found rows-another-colour-late "$MADE/sramexec.sfc" machine.c 's/^		ppu_write(port, v);$/		static int k; if (port == 0x32 \&\& ++k > 400) v ^= 4; ppu_write(port, v);/'
	try found rows-one-digit-of-a-fraction "$FREE/gsu-alu.sfc" chips/fx.c 's/^			v = (uint16_t)(p >> 16);/			v = (uint16_t)((p + 0x8000) >> 16);/'
	try found rows-dots-one-further "$FREE/c-spin1.sfc" chips/fx.c 's/bit = 0x80 >> (x \& 7);/bit = 0x80 >> (x + 1 \& 7);/'
	try found rows-polygons-without-rows-that-go-on "$FREE/c-poly2.sfc" chips/fx.c 's/(\*plane(at, p) \& ~fx.drawn) | //'
	try same rows-a-slow-super-fx "$MADE/gsustate.sfc" chips/fx.c 's/? 5 : 3/? 8 : 6/'
	try same rows-a-slow-super-fx-with-polygons "$FREE/c-poly2.sfc" chips/fx.c 's/? 5 : 3/? 15 : 9/'
	try same rows-a-slow-chip "$MADE/dsp1state.sfc" chips/dsp1.c 's/cycles \* 723u/cycles * 4000u/'
	try same rows-a-slow-chip-in-a-race "$FREE/c-race1.sfc" chips/dsp1.c 's/cycles \* 723u/cycles * 2000u/'
	try same rows-a-slow-processor "$FREE/c-cave1.sfc" machine.c "$SLOW"
	try same rows-a-slow-processor-in-a-sum "$MADE/sramexec.sfc" machine.c "$SLOW"
	wait
	[ ! -f "$D/bad" ] || exit 1
	[ $all != 0 ] || { echo "rows.py: no change was tried"; exit 1; }
	echo "rows.py: $all changes of our core, all judged right"
	exit 0
fi
python3 "$HERE/test/rows.py" --frames "${FRAMES:-300}" "'$R/new'" "$OLD" "$@"
