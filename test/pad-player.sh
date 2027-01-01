#!/bin/sh
# SPDX-License-Identifier: MIT
#
# pad-player.sh OLD PLAYER_BUILD.SH CORE PADDIR: relink the device player
# with pad bytes right before the core archive, until test/layout-player.sh
# finds the core where OLD has it.
#
# Only for the Super NES core before ours, cores/snes9x2005, which no card has any more: nothing calls this,
# and it goes when that core does.  frog2000-snes says itself where its functions lie (its .order file).
#
# Run LAST, on the final SNES player link; rerun after any change of player,
# libfrog or core.  The pad fits one link only: a pad from another build puts
# the core somewhere else than wanted, and nothing but the gate tells.
#   OLD              the reference: test/layout/CORE.ref, or a link
#                    player/frog2000-CORE.debug
#   PLAYER_BUILD.SH  player/build.sh of the tree to link; it is not
#                    changed: PADDIR/CORE.a, a linker script that names the
#                    pad object and the core archive, takes the archive's place
#   PADDIR           gets CORE.a, CORE.info, CORE.order, pad*.S and pad*.o; the
#                    final link is  build.sh CORE PADDIR/CORE.a
#   MEMSET=N         also put the C library's memset at N modulo 8 KiB, N a
#                    multiple of 16 (SNES: 6208, where the reference has it),
#                    with a pad behind the core archive.
#                    The gate looks at the core's symbols only: without this
#                    the C library floats with the player's size, and its
#                    memset can land on the renderer (0.1 ms a frame).
# OUT (or FROG2000_OUT) as for the build.  Exit 0: in place; 1: not after 16
# links.
set -eu
FROG2000=${FROG2000:-$(cd "$(dirname "$0")/.." && pwd)}
HERE=$(cd "$(dirname "$0")" && pwd)
GATE=${LAYOUT_PLAYER:-$HERE/layout-player.sh}
TC=${TC:-$FROG2000/build/in/toolchain/mipsel-unknown-linux-uclibc}
OLD=$1 BUILD=$2 CORE=$3 D=$4
OUT=${OUT:-${FROG2000_OUT:?}}
export OUT
[ $((${MEMSET:-0} % 16)) = 0 ] || { echo "pad-player.sh: MEMSET must be a multiple of 16" >&2; exit 1; }
mkdir -p "$D"; D=$(cd "$D" && pwd)
A=$(readlink -f "$OUT/cores/$CORE.a")
cp -f "$OUT/cores/$CORE.info" "$D/$CORE.info"
rm -f "$D/$CORE.order"
[ ! -f "$OUT/cores/$CORE.order" ] || # the pad leads the ordered functions
	awk '!p && /^\.text[ \t]*:[ \t]*\{/ { print; print "  *(.text.frogpad0)"; p = 1; next } { print }
	     END { exit !p }' "$OUT/cores/$CORE.order" > "$D/$CORE.order"
echo "EXTERN(frogpad0 frogpad1 frogpad2 frogpad3 frogpad4 frogpad5 frogpad6 frogpad7) INPUT($D/pad.o $A $D/pad2.o)" > "$D/$CORE.a"
text0=0 text1=0 text2=0 rodata=0 relro=0 data=0 sbss=0 bss=0
pad() { # NUMBER SECTION FLAGS TYPE BYTES
	echo ".section $2,\"$3\",@$4; .globl frogpad$1; frogpad$1:"
	[ "$5" = 0 ] || echo "	.space $5"
}
# by SECTION, many SECTION: the most frequent shift of the core's symbols in
# it, and of how many
by() { sed -n "s/^FAIL $CORE: \\.$1: .* by +\([0-9]*\) (\([0-9]*\)).*/\1/p" "$D/gate.log"; }
many() { sed -n "s/^FAIL $CORE: \\.$1: .* by +[0-9]* (\([0-9]*\)).*/\1/p" "$D/gate.log"; }
memset() { "$TC/bin/mipsel-unknown-linux-uclibc-nm" "$1" | awk '$3 == "memset" { print $1; exit }'; }
back() { echo $((($1 + 8192 - $2) % 8192)); }
for i in 1 2 3 4 5 6 7 8 9 10 11 12 13 14 15 16; do
	{
		pad 0 .text.frogpad0 ax progbits $text0
		pad 1 .text.frogpad1 ax progbits $text1
		pad 2 .rodata.frogpad a progbits $rodata
		pad 3 .data.rel.ro.frogpad aw progbits $relro
		pad 4 .data.frogpad aw progbits $data
		pad 5 .bss.frogpad aw nobits $bss
		pad 6 .sbss.frogpad aw nobits $sbss
	} > "$D/pad.S"
	"$TC/bin/mipsel-unknown-linux-uclibc-gcc" -c -march=mips32 -mabi=32 -msoft-float -mabicalls \
		-fPIC "$D/pad.S" -o "$D/pad.o"
	pad 7 .text.frogpad7 ax progbits $text2 > "$D/pad2.S"
	"$TC/bin/mipsel-unknown-linux-uclibc-gcc" -c -march=mips32 -mabi=32 -msoft-float -mabicalls \
		-fPIC "$D/pad2.S" -o "$D/pad2.o"
	PLAYER_DEVICE_ONLY=1 sh "$BUILD" "$CORE" "$D/$CORE.a" > "$D/build.log" 2>&1 ||
		{ cat "$D/build.log" >&2; exit 1; }
	st=0
	NEW=${PLAYER_OUT:-$OUT/player}/frog2000-$CORE.debug
	sh "$GATE" -a "$A" "$OLD" "$NEW" > "$D/gate.log" || st=$?
	p="text $text0+$text1+$text2 rodata $rodata relro $relro data $data sbss $sbss bss $bss"
	off=0
	[ -z "${MEMSET:-}" ] || off=$(back $((0x$(memset "$NEW") % 8192)) "$MEMSET")
	[ $st$off != 00 ] || { echo "pad-player.sh: $CORE in place after $i links, pad bytes: $p"; exit 0; }
	[ $st -le 1 ] || { cat "$D/gate.log" >&2; exit 1; }
	[ -z "${PAD_VERBOSE:-}" ] || { echo "$p"; grep FAIL "$D/gate.log"; }
	# the first section that moved: a pad there moves all that follow
	if [ "$(many text)" ]; then
		if [ -f "$D/$CORE.order" ] && [ "$(many text)" -gt 200 ]; then
			text0=$(back $text0 "$(by text)")
		else
			text1=$(back $text1 "$(by text)")
		fi
	elif [ $off != 0 ]; then text2=$(back $text2 $off) # the core's code is in place: now what is behind it
	elif [ "$(by rodata)" ]; then rodata=$(back $rodata "$(by rodata)")
	elif [ "$(by 'data\.rel\.ro')" ]; then relro=$(back $relro "$(by 'data\.rel\.ro')")
	elif [ "$(by data)" ]; then data=$(back $data "$(by data)")
	elif [ "$(by sbss)" ]; then sbss=$(back $sbss "$(by sbss)")
	elif [ "$(by bss)" ]; then bss=$(back $bss "$(by bss)")
	else break; fi # only main's frame or the image end: no pad helps
done
cat "$D/gate.log"
exit 1
