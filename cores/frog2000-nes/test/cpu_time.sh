#!/bin/sh
# SPDX-License-Identifier: MIT
#
# test/cpu_time.sh [DIR [CASES [SEED]]]   programs made by chance that do things at awkward moments (test/cpu_time.c says how):
# the simple version on this computer and the one with the processor in assembly (cpu_mips.py, cpu_mips.h) and the other fast
# parts in qemu have to print the same, a sum of the state behind each picture.  DIR: the sources.  CASES: 600, and 200 for
# test/mutants.sh (which sets LIMIT)
#
# The assembly needs the console's toolchain and qemu ($QEMU, else the one of tools/pr-qemu.sh); without them the test is
# skipped.  PICTURE=c, SOUND=c: these parts are the simple ones.  OUT=DIR: the programs and what they print stay there.
# KEEP=DIR: what is compiled of parts that do not change, and what the simple one has printed, stays there for the next time.
# What to do when it finds something: test/cpu_time.sh with the SEED and OUT=DIR, then DIR/simple 0 SEED CASE, with SAVE=FILE
# to have the cartridge and DUMP=PICTURE to have the state.
set -eu
DIR=${1:-$(cd "$(dirname "$0")/.." && pwd)}
CASES=${2:-$([ -n "${LIMIT:-}" ] && echo 200 || echo 600)} SEED=${3:-1} PICTURE=${PICTURE:-fast} SOUND=${SOUND:-fast} W=${OUT:-}
. "${HERE:-$DIR}/../common.sh" > /dev/null		# it has its own OUT
QEMU=${QEMU:-$FROG2000/build/in/qemu-pr/inst/bin/qemu-mipsel}
[ -x "${X}gcc" ] && [ -x "$QEMU" ] || { echo "skipped: no toolchain or no qemu"; exit 0; }
[ "$W" ] || { W=$(mktemp -d); trap 'rm -rf "$W"' EXIT; }
mkdir -p "$W/o" "$W/o.simple"
both="machine cart boards cartsound colours"
fast=$both defs="-DCPU_ASM ${DEFS:-}" S=""
if [ "$PICTURE" = fast ]; then fast="$fast lines painter" defs="$defs -DFAST_PICTURE -DPAINTER_ASM" S="painter_mips"; else fast="$fast ppu"; fi
if [ "$SOUND" = fast ]; then fast="$fast sound_fast" defs="$defs -DFAST_SOUND -DSOUND_ASM" S="$S sound_mips"; else fast="$fast apu"; fi
W1="-std=gnu11 -Wall -Wextra -Werror -I$DIR"
F="-O2 -EL -march=mips32 -msoft-float -mno-abicalls -G0 -fno-strict-aliasing $defs"
# compiles $1 to $2 with the command $3; if nothing of it has changed since the last time, it is there.  $4: what it does not take in
part() {
	key=$( (echo "$3" | sed "s,$DIR,,g;s,$W,,g"; cat "$W/cpu_mips_regs.h" "$DIR/$1" \
		$(ls "$DIR"/*.h "$DIR"/apu.c "$DIR"/ppu.c "$DIR"/test/cpu_time.c | grep -v "$4")) | md5sum | cut -c1-32)
	if [ -n "${KEEP:-}" ] && [ -f "$KEEP/$key" ]; then cp "$KEEP/$key" "$2"; return; fi
	# shellcheck disable=SC2086
	$3 -c "$DIR/$1" -o "$2"
	[ -z "${KEEP:-}" ] || { mkdir -p "$KEEP"; cp "$2" "$KEEP/$key.$$"; mv "$KEEP/$key.$$" "$KEEP/$key"; }
}
python3 "$DIR/cpu_mips.py" "$W/cpu_mips_regs.h" > "$W/cpu_mips.S"
for f in $both ppu apu test/cpu_time; do part "$f.c" "$W/o.simple/$(basename $f).o" "${CC:-gcc} -O2 $W1" cpu_mips; done
"${CC:-gcc}" -o "$W/simple" "$W"/o.simple/*.o
for f in $fast test/cpu_time; do
	no=cpu_mips; [ "$f" != machine ] || no=nothing
	part "$f.c" "$W/o/$(basename $f).o" "${X}gcc $F $W1 -I$W" $no
done
for f in $S; do part "$f.S" "$W/o/${f}_S.o" "${X}gcc $F -I$DIR" cpu_mips; done
# shellcheck disable=SC2086
"${X}gcc" $F -c "$W/cpu_mips.S" -o "$W/o/cpu_mips_S.o"
"${X}gcc" -EL -static -no-pie -Wl,-Ttext-segment=0x81000000 -o "$W/fast" "$W"/o/*.o 2>&1 | { grep -v abicalls || true; }
was=${KEEP:-$W}/$(cat "$W"/o.simple/*.o | md5sum | cut -c1-32).$CASES.$SEED		# and what the simple one has printed
if [ ! -f "$was" ]; then
	nice "$W/simple" "$CASES" "$SEED" > "$was.$$"
	mv "$was.$$" "$was"
fi
cp "$was" "$W/simple.txt"
nice "$QEMU" -cpu 24Kc "$W/fast" "$CASES" "$SEED" > "$W/fast.txt" 2> "$W/fast.err" || { tail -n 3 "$W/fast.err"; echo "WRONG: it did not come to its end"; exit 1; }
if cmp -s "$W/simple.txt" "$W/fast.txt"; then
	echo "cpu_time: $CASES programs, $(wc -l < "$W/simple.txt") pictures: all the same"
	exit 0
fi
# the first picture of each case that is another one
diff "$W/simple.txt" "$W/fast.txt" | sed -n 's/^< //p' | awk '{ split($1, a, "."); if (!(a[2] in was)) { was[a[2]] = 1; n++; if (n <= 12) print "  " $0 } } END { print n " cases differ" }'
echo "WRONG: simple and fast are not the same"
exit 1
