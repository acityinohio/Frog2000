#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/gate.sh GAME...: the new core as the player sees it, beside the present one (issue 62).
#
#   states and skipped pictures, and every picture, the memories and the loudness beside the present core: games.py
#   how long instructions take, against the tables of the processor: speed.py (its list is in build/snes-new/gate/speed)
#   a battery save through the present core, the new one and the present one again: battery.c
#   the new core built for the console's processor gives the same bytes as built for this computer
#
# The present core is linked from build/out/cores/snes9x2005.a (cores/snes9x2005/build.sh makes it) and run, never read.
# Without it, or without qemu ($QEMU, else tools/fetch.sh's), those parts are skipped, and said so.
# NEWCORE=DIR: another folder than cores/snes-new (mutants.sh).
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd); TOP=$(cd "$HERE/../.." && pwd); SRC=${NEWCORE:-$HERE}
G=${OUT:-$TOP/build/snes-new}/gate; mkdir -p "$G"		# common.sh has its own OUT
OLD=$TOP/build/out/cores
QEMU=${QEMU:-$TOP/build/in/qemu-pr/inst/bin/qemu-mipsel}
. "$TOP/cores/common.sh"
[ -f "$LRINC/libretro.h" ] || { echo "libretro.h is missing: sh cores/snes-new/build.sh gets it"; exit 1; }
I="-I$SRC -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
CORE="$SRC/libretro.c $SRC/machine.c $SRC/cart.c $SRC/ppu_ports.c $SRC/ppu.c $SRC/apu.c $SRC/dsp.c"
HARNESS="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c"
QUIET="-w -DPR_CORE=\"snes-new\""
rm -f "$G/new" "$G/battery-new"
gcc -O2 -flto -DGATE $QUIET $I $W -o "$G/new" $HARNESS $CORE -lm &
gcc -O2 $QUIET $I -o "$G/battery-new" "$HERE/test/battery.c" $CORE -lm &
wait
[ -x "$G/new" ] && [ -x "$G/battery-new" ] || { echo "the new core does not build"; exit 1; }
old="" bad=0
if [ ! -x "$QEMU" ]; then echo "beside the present core, and on the console's processor: skipped, no qemu ($QEMU)"
elif [ ! -f "$OLD/snes9x2005.a" ] || [ ! -f "$OLD/lrc.a" ]; then echo "beside the present core: skipped, $OLD has no snes9x2005.a and lrc.a"
else
	for p in "pr-run $HARNESS" "battery $HERE/test/battery.c"; do (
		set -- $p; name=$1; shift; o=""
		for f; do "${X}gcc" -O2 -w -DPR_CORE='"snes9x2005"' $I -c "$f" -o "$G/$name-$(basename "$f").o"; o="$o $G/$name-$(basename "$f").o"; done
		[ "$name" = pr-run ] || W=""
		"${X}g++" -static -no-pie -Wl,--gc-sections $W -o "$G/$name-old" $o "$OLD/snes9x2005.a" "$OLD/lrc.a" -lm > "$G/link.log" 2>&1
	) & done
	wait
	old="setarch -R $QEMU -cpu 24Kc"
fi
python3 "$HERE/test/games.py" ${old:+--old "$old $G/pr-run-old"} ${FRAMES:+--frames "$FRAMES"} "$G/new" "$@" || bad=1
python3 "$HERE/test/speed.py" ${old:+--old "$old $G/pr-run-old"} "$G/new" > "$G/speed" || bad=1
grep "WRONG\|^speed" "$G/speed"
if [ -n "$old" ]; then
	for k in 2 8 32; do
		python3 -c "import random, sys; random.seed($k); sys.stdout.buffer.write(random.randbytes($k * 1024))" > "$G/save"
		cp "$G/save" "$G/save.0"
		{ $old "$G/battery-old" $k "$G/save" && "$G/battery-new" $k "$G/save" && $old "$G/battery-old" $k "$G/save"; } > /dev/null 2>&1 || { echo "  WRONG battery save, $k KiB: does not run"; bad=1; }
		python3 - "$G/save.0" "$G/save" $k << 'P' || bad=1
import sys
a, b = (open(f, "rb").read() for f in sys.argv[1:3])
n = sum((x + 3) % 256 != y for x, y in zip(a, b)) + abs(len(a) - len(b))
print("  WRONG " if n else "", f"battery save, {sys.argv[3]} KiB, present core, new, present: {n} bytes wrong", sep="")
sys.exit(n != 0)
P
	done
	if [ "$SRC" = "$HERE" ]; then
		# as build.sh compiles it, against the same source on this computer
		"${X}gcc" $(core_flags O2) $QUIET $I $W -static -no-pie -o "$G/new-mips" $HARNESS $CORE -lm
		gcc -O2 $QUIET $I $W -o "$G/new-host" $HARNESS $CORE -lm
		same=0
		for g; do
			$old "$G/new-mips" "$g" --frames="${MIPS_FRAMES:-40}" 2> /dev/null | md5sum > "$G/a"
			"$G/new-host" "$g" --frames="${MIPS_FRAMES:-40}" 2> /dev/null | md5sum > "$G/b"
			if cmp -s "$G/a" "$G/b"; then same=$((same + 1)); else echo "  WRONG on the console's processor: $(basename "$g")"; bad=1; fi
		done
		echo "on the console's processor: $same of $# games give the same bytes"
	fi
fi
exit $bad
