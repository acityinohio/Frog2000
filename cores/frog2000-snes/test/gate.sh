#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh GAME...: the core as the player sees it, with games (issue 62).
#
#   states and skipped pictures: games.py
#   how long instructions take, against the tables of the processor: speed.py (its list is in build/frog2000-snes/gate/speed)
#   a battery save goes through the core three times: battery.c
#   the core built for the console's processor, the fast one (65816 in assembly, painter.c, sound.c) and the simple one
#   (cpu.h, ppu.c, apu.c, dsp.c), gives the same bytes as the simple one built for this computer: every picture, sound,
#   memory and a state.  MIPS_FRAMES=N: so many pictures, 40 if not given.  SCRIPT=FILE: buttons, see tools/pr-run.c
#   beside snes9x2005, the core before this one: every picture, the memories and the loudness (games.py), and the battery save
#   goes through snes9x2005, this one and snes9x2005 again
#
# The last part needs snes9x2005.a in build/out/cores ($FROG2000_OUT/cores), which "sh cores/snes9x2005/build.sh" makes and
# nothing else does, and lrc.a, which tools/build-card.sh makes there; snes9x2005 is run, never read.  Without them it is
# skipped, and said so.  Without qemu ($QEMU, else the one of tools/pr-qemu.sh) the last two are.
# JOBS=N: so many games at once.  NEWCORE=DIR: another folder than cores/frog2000-snes (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
G=${OUT:-$TOP/build/frog2000-snes}/gate; mkdir -p "$G"		# common.sh has its own OUT
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
OLD=$OUT/cores
[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/frog2000-snes/build.sh gets it"; exit 1; }
I="-I$SRC -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
CORE="$SRC/libretro.c $SRC/machine.c $SRC/cart.c $SRC/ppu_ports.c $SRC/ppu.c $SRC/apu.c $SRC/dsp.c"
CHIPS=$(for f in "$SRC"/chips/*.c; do [ ! -f "$f" ] || echo "$f"; done); CORE="$CORE $CHIPS"
HARNESS="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c"
QUIET="-w -DPR_CORE=\"snes\""
rm -f "$G"/new* "$G"/battery-* "$G"/pr-run-*
gcc -O2 -flto -DGATE $QUIET $I $W -o "$G/new" $HARNESS $CORE -lm &
gcc -O2 $QUIET $I -o "$G/battery-new" "$HERE/test/battery.c" $CORE -lm &
wait
[ -x "$G/new" ] && [ -x "$G/battery-new" ] || { echo "the core does not build"; exit 1; }
run="" old="" bad=0
if [ -x "$QEMU" ]; then run="setarch -R $QEMU -cpu 24Kc"; else echo "on the console's processor: skipped, no qemu ($QEMU)"; fi
if [ -z "$run" ] || [ ! -f "$OLD/snes9x2005.a" ] || [ ! -f "$OLD/lrc.a" ]; then
	echo "beside snes9x2005: skipped, needs qemu, and snes9x2005.a and lrc.a in $OLD"
else
	for p in "pr-run $HARNESS" "battery $HERE/test/battery.c"; do (
		set -- $p; name=$1; shift; o=""
		for f; do "${X}gcc" -O2 -w -DPR_CORE='"snes9x2005"' $I -c "$f" -o "$G/$name-$(basename "$f").o"; o="$o $G/$name-$(basename "$f").o"; done
		[ "$name" = pr-run ] || W=""
		"${X}g++" -static -no-pie -Wl,--gc-sections $W -o "$G/$name-old" $o "$OLD/snes9x2005.a" "$OLD/lrc.a" -lm > "$G/link.log" 2>&1
	) & done
	wait
	[ -x "$G/pr-run-old" ] && [ -x "$G/battery-old" ] || { echo "snes9x2005 does not build into the tests"; exit 1; }
	old=$run
fi
python3 "$HERE/test/games.py" ${old:+--old "$old $G/pr-run-old"} ${FRAMES:+--frames "$FRAMES"} "$G/new" "$@" || bad=1
python3 "$HERE/test/speed.py" ${old:+--old "$old $G/pr-run-old"} "$G/new" > "$G/speed" || bad=1
grep "WRONG\|^speed" "$G/speed"
before() { if [ -n "$old" ]; then $old "$G/battery-old" "$@"; else "$G/battery-new" "$@"; fi; }
way="snes9x2005, this core, snes9x2005"; [ -n "$old" ] || way="this core three times"
for k in 2 8 32; do
	python3 -c "import random, sys; random.seed($k); sys.stdout.buffer.write(random.randbytes($k * 1024))" > "$G/save"
	cp "$G/save" "$G/save.0"
	{ before $k "$G/save" && "$G/battery-new" $k "$G/save" && before $k "$G/save"; } > /dev/null 2>&1 || { echo "  WRONG battery save, $k KiB: does not run"; bad=1; }
	python3 - "$G/save.0" "$G/save" $k "$way" << 'P' || bad=1
import sys
a, b = (open(f, "rb").read() for f in sys.argv[1:3])
n = sum((x + 3) % 256 != y for x, y in zip(a, b)) + abs(len(a) - len(b))
print("  WRONG " if n else "", f"battery save, {sys.argv[3]} KiB, {sys.argv[4]}: {n} bytes wrong", sep="")
sys.exit(n != 0)
P
done
if [ -n "$run" ] && [ "$SRC" = "$HERE" ]; then
	# as build.sh compiles it, with the pieces of the code at their places, against the same source on this computer
	python3 "$SRC/cpu_mips.py" "$G/cpu_mips_regs.h" "$SRC/layout/places.txt" > "$G/cpu_mips.S"
	rm -rf "$G/o"; mkdir -p "$G/o"
	F="$(core_flags O2) $QUIET $I -I$G -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM"
	for f in libretro machine cart ppu_ports round painter sound; do X=$X sh "$SRC/layout/cc.sh" "$G/o/$f.o" "$SRC/$f.c" $F & done
	for f in $CHIPS; do X=$X sh "$SRC/layout/cc.sh" "$G/o/$(basename "$f" .c).o" "$f" $F & done
	for f in "$SRC"/chips/*.S; do [ ! -f "$f" ] || "${X}gcc" $F -c "$f" -o "$G/o/$(basename "$f" .S)_S.o" & done
	"${X}gcc" $F -c "$G/cpu_mips.S" -o "$G/o/cpu_mips.o" &
	for f in painter_mips sound_mips spc_mips; do "${X}gcc" $F -c "$SRC/$f.S" -o "$G/o/$f.o" & done
	wait
	python3 "$SRC/layout/order.py" "$SRC/layout/places.txt" "${X}readelf" "$G"/o/*.o > "$G/order"
	"${X}gcc" $(core_flags O2) $QUIET $I $W -static -no-pie -o "$G/new-simple" $HARNESS $CORE -lm &
	"${X}gcc" $F $W -static -no-pie -Wl,--gc-sections,--section-ordering-file="$G/order" -o "$G/new-fast" $HARNESS "$G"/o/*.o -lm &
	gcc -O2 $QUIET $I $W -o "$G/new-host" $HARNESS $CORE -lm &
	wait
	[ -x "$G/new-simple" ] && [ -x "$G/new-fast" ] && [ -x "$G/new-host" ] || { echo "does not build for the console's processor"; exit 1; }
	n=${MIPS_FRAMES:-40}
	cat > "$G/same.sh" << S
g=\$1; a="--frames=$n --save=$((n - 1)) ${SCRIPT:+--script=$SCRIPT}"
sum() {		# NAME COMMAND...
	name=\$1; shift
	{ "\$@" "\$g" \$a 2> "$G/same.err.\$\$" || echo "  WRONG \$(basename "\$g"), \$name: stops with \$?: \$(tail -n 1 "$G/same.err.\$\$")" >&2; } | md5sum
}
h=\$(sum "the simple core on this computer" "$G/new-host")
for p in fast simple; do
	r=\$(sum "the \$p core on the console's processor" $run "$G/new-\$p")
	if [ "\$r" = "\$h" ]; then echo "same \$p"; else echo "  WRONG on the console's processor, the \$p core: \$(basename "\$g")"; fi
done
rm "$G/same.err.\$\$"
S
	for g; do echo "$g"; done | xargs -d '\n' -P "${JOBS:-$(nproc)}" -n 1 sh "$G/same.sh" > "$G/same" 2>&1
	grep WRONG "$G/same" && bad=1
	echo "on the console's processor: $(grep -c 'same fast' "$G/same") of $# games give the same bytes with the fast core, $(grep -c 'same simple' "$G/same") with the simple one"
fi
exit $bad
