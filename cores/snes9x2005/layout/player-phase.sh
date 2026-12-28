#!/bin/sh
# SPDX-License-Identifier: MIT
#
# layout/player-phase.sh DIR [TEXT [RODATA]]: the device SNES player with the
# core's text at the cache phase the shipped core was measured at.
#
# The I- and D-caches repeat every 8 KiB.  In the plain player link the text
# of the shipped core (L2) sits 544 bytes later than that of L1, and there a
# line of the 65816 tables meets the hottest SA-1 state line in one D-cache
# set (README "The player link").  TEXT bytes in front of the ordered
# functions (default 7648 = 8192 - 544) put the text back; RODATA bytes
# (default 544) in front of the read-only data make the two add up to 8 KiB, so
# that nothing behind the text changes its phase.  Same means as
# test/pad-player.sh: a pad object and a linker script in the
# archive's place; no file of the player changes.
#
#   DIR  gets pad.S, pad.o, snes9x2005.{a,info,order} and the link,
#        DIR/player/frog2000-snes9x2005 and .debug
#   needs $OUT/cores/snes9x2005.{a,info,order} (./build.sh)
#
# The link is a REFERENCE ("OLD") for test/pad-player.sh, which pads
# the final player link until the core sits where OLD has it.  The two
# numbers fit the player and libfrog they were measured with; after a change
# of those use pad-player.sh with the kept OLD, not this script.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
D=$1 TEXT=${2:-7648} RODATA=${3:-544}
. "$HERE/../common.sh"
C=snes9x2005
mkdir -p "$D"; D=$(cd "$D" && pwd)
A=$(readlink -f "$OUT/cores/$C.a")
cp -f "$OUT/cores/$C.info" "$D/$C.info"
awk '!p && /^\.text[ \t]*:[ \t]*\{/ { print; print "  *(.text.frogpad0)"; p = 1; next } { print }
     END { exit !p }' "$OUT/cores/$C.order" > "$D/$C.order"
{
	echo ".section .text.frogpad0,\"ax\",@progbits; .globl frogpad0; frogpad0: .space $TEXT"
	echo ".section .rodata.frogpad,\"a\",@progbits; .globl frogpad2; frogpad2: .space $RODATA"
} > "$D/pad.S"
"${X}gcc" -c -march=mips32 -mabi=32 -msoft-float -mabicalls -fPIC "$D/pad.S" -o "$D/pad.o"
echo "EXTERN(frogpad0 frogpad2) INPUT($D/pad.o $A)" > "$D/$C.a"
OUT=$OUT PLAYER_OUT=$D/player PLAYER_DEVICE_ONLY=1 sh "$FROG2000/player/build.sh" "$C" "$D/$C.a"
