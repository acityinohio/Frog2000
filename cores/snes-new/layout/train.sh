#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/train.sh PLACES GAME...: looks for places of the core's functions in memory, for these games, and writes them
# to PLACES (layout/places.txt is what build.sh takes).  If PLACES is there, it goes on from it.  Two pictures of each game
# count for each number in AT ("1300 2400"): so many others come before, with the buttons of SCRIPT (see tools/pr-run.c).
#
# SECONDS_=N: how long it looks (120), in as many processes as this computer has processors, each with other random
# numbers; the best one counts.  MORE=FILE: more scenes, a line "AT SCRIPT GAME" for each (SCRIPT: a file, or -), for
# what the pictures of AT do not show: a game that loads its sounds, for example.  PART=N: it looks at every Nth piece
# of what the games did (128), up to eight times as often for a slow game.  CHECK="GAME..." (one a line): games that
# only are counted at the end, to see what the places are worth for games they were not made for.  Needs the toolchain
# and qemu with plugins (tools/pr-qemu.sh).
set -eu
HERE=$(cd "$(dirname "$0")" && pwd); SRC=$(dirname "$HERE"); TOP=$(cd "$SRC/../.." && pwd)
[ $# -ge 2 ] || { sed -n '4,15s/^# *//p' "$0"; exit 2; }
PLACES=$1; shift
T=${OUT:-$TOP/build/snes-new}/layout; mkdir -p "$T"		# common.sh has its own OUT
. "$TOP/cores/common.sh"
Q=${QEMU_PREFIX:-$TOP/build/in/qemu-pr/inst}
AT=${AT:-1300 2400}
I="-I$SRC -I$T -I$LRINC -I$TOP/lib/include"; W="-Wl,--wrap=time,--wrap=gettimeofday,--wrap=clock_gettime"
RUN="$TOP/tools/pr-run.c $TOP/lib/src/frog_coreopts.c"
C="$SRC/libretro.c $SRC/machine.c $SRC/cart.c $SRC/ppu_ports.c $SRC/painter.c $SRC/sound.c"
for f in "$SRC"/chips/*.c; do [ ! -f "$f" ] || C="$C $f"; done
rm -rf "$T/o" "$T/t"; mkdir -p "$T/o" "$T/t"
[ -f "$PLACES" ] && BEGIN=$PLACES || BEGIN=
python3 "$SRC/cpu_mips.py" "$T/cpu_mips_regs.h" $BEGIN > "$T/cpu_mips.S"
# the same code as build.sh, and the core for this computer, which gets to picture AT faster
F="$(core_flags O2) -w -DPR_CORE=\"snes-new\" -DCPU_ASM -DPAINTER -DPAINTER_ASM -DFAST_SOUND -DSOUND_ASM $I"
for f in $C "$SRC/round.c"; do X=$X sh "$HERE/cc.sh" "$T/o/$(basename "$f" .c).o" "$f" $F & done
for f in "$SRC"/chips/*.S; do [ ! -f "$f" ] || "${X}gcc" $F -c "$f" -o "$T/o/$(basename "$f" .S)_S.o" & done
for f in "$SRC/painter_mips.S" "$SRC/sound_mips.S" "$SRC/spc_mips.S" "$T/cpu_mips.S" $RUN; do "${X}gcc" $F -c "$f" -o "$T/o/$(basename "$f" | sed 's/\.[cS]$//').o" & done
gcc -O2 -w '-DPR_CORE="snes-new"' -DPAINTER -DFAST_SOUND $I $W -o "$T/fast-forward" $RUN $C -lm &
gcc -O2 -o "$T/place" "$HERE/place.c" -lm &
# shellcheck disable=SC2046
gcc -O2 -shared -fPIC -w -I"$Q/include" $(pkg-config --cflags glib-2.0) -o "$T/lines.so" "$HERE/lines.c" &
wait
python3 "$HERE/order.py" "${BEGIN:-/dev/null}" "${X}readelf" "$T"/o/*.o > "$T/order"
"${X}gcc" -static -no-pie $W -Wl,--section-ordering-file="$T/order" -Wl,-Map="$T/map" -o "$T/core" "$T"/o/*.o -lm
"${X}nm" -n -S "$T/core" > "$T/nm"
# shellcheck disable=SC2046
python3 - "$T/map" "$T/nm" $(for f in "$SRC"/chips/*.c; do [ ! -f "$f" ] || basename "$f" .c; done) > "$T/sections" << 'P'		# ADDRESS SIZE NAME of the functions of the core, and of the others
import re, sys
text = open(sys.argv[1]).read()
rows = []
for m in re.finditer(r"^ (\.text\S*)\s+0x(\w+)\s+0x(\w+)\s+\S*/(\w+)\.o$", text[text.index("Linker script and memory map"):], re.M):
    if m[4] in "libretro machine cart ppu_ports round painter sound painter_mips sound_mips spc_mips".split() + sys.argv[3:] and int(m[3], 16):
        rows.append((int(m[2], 16), int(m[3], 16), m[4] + ":" + m[1]))
for l in open(sys.argv[2]):                             # the pieces of the 65816 have a size
    p = l.split()
    if p[-1] == "cpu_mips_tables": tables = int(p[0], 16)
    if p[-1] == "cpu_mips_end": last = int(p[0], 16)
for l in open(sys.argv[2]):
    p = l.split()
    if len(p) == 4 and p[2] in "tT" and tables <= int(p[0], 16) < last:
        rows.append((int(p[0], 16), int(p[1], 16), "cpu_mips:" + p[3]))
        continue
    if len(p) == 4 and p[2] in "tT" and not any(a <= int(p[0], 16) < a + n for a, n, _ in rows if _[:6] != "other:"):
        rows.append((int(p[0], 16), int(p[1], 16), "other:" + p[3]))
for r in sorted(rows): print("%x %x %s" % r)
P
cat > "$T/one.sh" << 'S'
n=$(printf '%s' "$2 $SCRIPT" | md5sum | cut -c1-12)
for AT in $AT; do
"$T/fast-forward" "$2" --frames=$((AT + 1)) --save="$AT" ${SCRIPT:+--script="$SCRIPT"} 2> /dev/null | python3 -c "
import struct, sys
p, i = sys.stdin.buffer.read(), 0
while i + 16 <= len(p):
    _, k, _, n = struct.unpack_from('<4I', p, i)
    if k == ord('S'): open(sys.argv[1], 'wb').write(p[i + 16:i + 16 + n])
    i += 16 + n" "$T/t/$n-$AT.state"
[ -f "$T/t/$n-$AT.state" ] || { echo "$(basename "$2"): does not run"; exit 0; }
setarch -R "$Q/bin/qemu-mipsel" -cpu 24Kc -plugin "$T/lines.so,frame=$FRAME,$TABLES,out=$T/t/$1-$n-$AT.lines" "$T/core" "$2" --quiet --frames=13 --load="$T/t/$n-$AT.state" > /dev/null
rm "$T/t/$n-$AT.state"
done
S
cat > "$T/more.sh" << 'S'
read -r AT SCRIPT GAME << L
$1
L
[ "$SCRIPT" != - ] || SCRIPT=
export AT SCRIPT; exec sh "$T/one.sh" train "$GAME"
S
FRAME=$(awk '$NF == "pr_frame" { print $1 }' "$T/nm"); TABLES=$(awk '$NF == "cpu_mips_tables" { a = $1 } $NF == "_end" { print "tables=" a ",end=" $1 }' "$T/nm"); export T Q AT FRAME TABLES SCRIPT="${SCRIPT:-}"
P=$(nproc)
printf '%s\n' "$@" | tr '\n' '\0' | xargs -0 -P "$P" -I{} sh "$T/one.sh" train {}
[ -z "${MORE:-}" ] || tr '\n' '\0' < "$MORE" | xargs -0 -P "$P" -I{} sh "$T/more.sh" {}
[ -z "${CHECK:-}" ] || printf '%s\n' "$CHECK" | tr '\n' '\0' | xargs -0 -P "$P" -I{} sh "$T/one.sh" check {}
rm -f "$T/begin"; [ ! -f "$PLACES" ] || grep -v '^#' "$PLACES" > "$T/begin"
for i in $(seq "$P"); do
	(PART=${PART:-128} BEGIN=$T/begin "$T/place" "$T/sections" "${SECONDS_:-120}" "$i" "$T/places.$i" "$T"/t/train-*.lines 2> "$T/log.$i"
	 BEGIN=$T/places.$i "$T/place" "$T/sections" 0 1 /dev/null "$T"/t/train-*.lines 2> "$T/all.$i") &
done
wait
best=$(for i in $(seq "$P"); do echo "$(sed -n 's/^.*square: //p' "$T/all.$i") $i"; done | sort -n | head -1 | cut -d' ' -f2)
cat "$T/log.$best"
echo "with all of the traces:"
for i in $(seq "$P"); do cat "$T/all.$i"; done
{ grep '^#' "$PLACES" 2> /dev/null || true; sort "$T/places.$best"; } > "$T/places"
if [ -n "${CHECK:-}" ]; then
	echo "games that were not trained:"
	BEGIN=$T/places.$best "$T/place" "$T/sections" 0 1 /dev/null "$T"/t/check-*.lines
fi
mv "$T/places" "$PLACES"
